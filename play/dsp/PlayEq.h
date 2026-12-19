#pragma once
#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_dsp/juce_dsp.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>

namespace sonicator::play {

// Lightweight 3-band stereo biquad EQ (Low Shelf 120 Hz, Mid Bell 200-6000 Hz, High Shelf 6 kHz).
// Designed from SampleDicerPro's SlotEqEngine pattern with analytic curve evaluation for the UI.
class PlayEq
{
public:
    static constexpr int spectrumBinCount = 192;
    static constexpr int fftOrder = 12; // 4096-point FFT for smooth low-frequency resolution
    static constexpr int fftSize = 1 << fftOrder;
    static constexpr int fifoSize = 8192;
    static_assert((fifoSize & (fifoSize - 1)) == 0, "fifoSize must be a power of 2");

    struct Params
    {
        bool enabled = false;
        float lowCutHz = 20.0f;    // 20..500 (<=20.5 = off)
        float lowDb = 0.0f;        // -12..+12
        float midFreq = 1200.0f;   // 200..6000
        float midDb = 0.0f;        // -12..+12
        float highDb = 0.0f;       // -12..+12
        float highCutHz = 20000.0f;// 1500..20000 (>=19800 = off)
        bool operator==(const Params& o) const noexcept
        {
            return enabled == o.enabled
                && std::abs(lowCutHz - o.lowCutHz) < 1e-1f
                && std::abs(lowDb - o.lowDb) < 1e-4f
                && std::abs(midFreq - o.midFreq) < 1e-2f
                && std::abs(midDb - o.midDb) < 1e-4f
                && std::abs(highDb - o.highDb) < 1e-4f
                && std::abs(highCutHz - o.highCutHz) < 1e-1f;
        }
    };

    void prepare(double sampleRate) noexcept
    {
        sr = std::max(8000.0, sampleRate);
        reset();
        updateCoeffs();
    }

    void reset() noexcept
    {
        for (auto& band : states)
            for (auto& ch : band)
                ch.reset();
        preWriteCount.store(0, std::memory_order_relaxed);
        postWriteCount.store(0, std::memory_order_relaxed);
        preFifo.fill(0.0f);
        postFifo.fill(0.0f);
        preSpectrumBins.fill(0.0f);
        postSpectrumBins.fill(0.0f);
    }

    void setParams(const Params& next) noexcept
    {
        if (next == params) return;
        params = next;
        updateCoeffs();
    }

    void setObserving(bool on) noexcept
    {
        observing.store(on, std::memory_order_release);
    }

    inline void processSample(float& left, float& right) noexcept
    {
        const bool obs = observing.load(std::memory_order_relaxed);
        if (obs)
        {
            const uint32_t idx = preWriteCount.load(std::memory_order_relaxed);
            preFifo[idx & (fifoSize - 1)] = 0.5f * (left + right);
            preWriteCount.store(idx + 1, std::memory_order_release);
        }

        if (params.enabled)
        {
            for (size_t b = 0; b < 5; ++b)
            {
                left = states[b][0].process(left, coeffs[b]);
                right = states[b][1].process(right, coeffs[b]);
            }
        }

        if (obs)
        {
            const uint32_t idx = postWriteCount.load(std::memory_order_relaxed);
            postFifo[idx & (fifoSize - 1)] = 0.5f * (left + right);
            postWriteCount.store(idx + 1, std::memory_order_release);
        }
    }

    // Message-thread FFT refresh (never called on the audio thread).
    void updateSpectrum() noexcept
    {
        if (! observing.load(std::memory_order_relaxed)) return;

        auto compute = [this](const std::array<float, fifoSize>& fifo,
                              uint32_t writeCount,
                              std::array<float, fftSize * 2>& work,
                              std::array<float, spectrumBinCount>& outBins) noexcept
        {
            if (writeCount < (uint32_t) (fftSize / 4))
            {
                for (float& v : outBins) v *= 0.84f;
                return;
            }
            const uint32_t start = writeCount >= (uint32_t) fftSize ? writeCount - (uint32_t) fftSize : 0u;
            for (int i = 0; i < fftSize; ++i)
                work[(size_t) i] = fifo[(start + (uint32_t) i) & (fifoSize - 1)];
            std::fill(work.begin() + fftSize, work.end(), 0.0f);

            fftWindow.multiplyWithWindowingTable(work.data(), fftSize);
            fft.performFrequencyOnlyForwardTransform(work.data());

            constexpr float minHz = 20.0f;
            constexpr float maxHz = 20000.0f;
            const float srF = (float) sr;
            const float binHz = srF / (float) fftSize;
            const float normFactor = 2.0f / (float) fftSize;
            const float logSpan = std::log(maxHz / minHz);
            const int maxBin = fftSize / 2 - 1;

            std::array<float, spectrumBinCount> rawBins {};
            for (size_t i = 0; i < (size_t) spectrumBinCount; ++i)
            {
                const float t0 = (float) i / (float) spectrumBinCount;
                const float t1 = (float) (i + 1) / (float) spectrumBinCount;
                const float tC = (float) i / (float) (spectrumBinCount - 1);
                const float fLo = minHz * std::exp(t0 * logSpan);
                const float fHi = minHz * std::exp(t1 * logSpan);
                const float fCenter = minHz * std::exp(tC * logSpan);
                const float bLoF = fLo / binHz;
                const float bHiF = fHi / binHz;

                float mag = 0.0f;
                if ((bHiF - bLoF) < 1.5f)
                {
                    // Fractional linear interpolation eliminates low-frequency staircase plateaus.
                    const float bC = std::clamp(fCenter / binHz, 1.0f, (float) maxBin - 0.001f);
                    const int i0 = std::clamp((int) std::floor(bC), 1, maxBin);
                    const int i1 = std::min(maxBin, i0 + 1);
                    const float frac = bC - (float) i0;
                    mag = work[(size_t) i0] + (work[(size_t) i1] - work[(size_t) i0]) * frac;
                }
                else
                {
                    const int bLo = std::clamp((int) std::floor(bLoF), 1, maxBin);
                    const int bHi = std::clamp((int) std::ceil(bHiF), bLo, maxBin);
                    float maxMag = 0.0f;
                    float sumSq = 0.0f;
                    int cnt = 0;
                    for (int b = bLo; b <= bHi; ++b)
                    {
                        const float v = work[(size_t) b];
                        maxMag = std::max(maxMag, v);
                        sumSq += v * v;
                        ++cnt;
                    }
                    const float rmsMag = cnt > 0 ? std::sqrt(sumSq / (float) cnt) : maxMag;
                    mag = 0.65f * maxMag + 0.35f * rmsMag;
                }

                const float scaled = mag * normFactor;
                const float db = juce::Decibels::gainToDecibels(scaled, -72.0f);
                rawBins[i] = std::clamp((db + 60.0f) / 60.0f, 0.0f, 1.0f);
            }

            // Gentle 3-tap spatial smoothing keeps high-resolution analyzer fluid without jagged spikes.
            for (size_t i = 0; i < (size_t) spectrumBinCount; ++i)
            {
                const float prev = rawBins[i > 0 ? i - 1 : 0];
                const float cur = rawBins[i];
                const float next = rawBins[i + 1 < (size_t) spectrumBinCount ? i + 1 : i];
                const float norm = 0.22f * prev + 0.56f * cur + 0.22f * next;
                outBins[i] = norm > outBins[i]
                    ? (outBins[i] * 0.42f + norm * 0.58f)
                    : (outBins[i] * 0.84f + norm * 0.16f);
            }
        };

        const uint32_t preW = preWriteCount.load(std::memory_order_acquire);
        const uint32_t postW = postWriteCount.load(std::memory_order_acquire);
        compute(preFifo, preW, fftWork, preSpectrumBins);
        compute(postFifo, postW, fftWork, postSpectrumBins);
    }

    void getSpectrum(std::array<float, spectrumBinCount>& out, bool postEq) const noexcept
    {
        out = postEq ? postSpectrumBins : preSpectrumBins;
    }

    static float magnitudeDbAt(float freqHz, float sampleRate, const Params& p) noexcept
    {
        if (! p.enabled) return 0.0f;
        const float srSafe = std::max(8000.0f, sampleRate);
        float total = 0.0f;
        if (p.lowCutHz > 20.5f)
            total += makeHighPass(std::clamp(p.lowCutHz, 20.0f, 500.0f), 0.7071f, srSafe).magnitudeDb(freqHz, srSafe);
        total += makeLowShelf(120.0f, 0.7071f, p.lowDb, srSafe).magnitudeDb(freqHz, srSafe);
        total += makePeaking(std::clamp(p.midFreq, 200.0f, 6000.0f), 1.0f, p.midDb, srSafe).magnitudeDb(freqHz, srSafe);
        total += makeHighShelf(6000.0f, 0.7071f, p.highDb, srSafe).magnitudeDb(freqHz, srSafe);
        if (p.highCutHz < 19800.0f)
            total += makeLowPass(std::clamp(p.highCutHz, 1500.0f, 20000.0f), 0.7071f, srSafe).magnitudeDb(freqHz, srSafe);
        return total;
    }

private:
    struct Coeffs
    {
        float b0 = 1.0f, b1 = 0.0f, b2 = 0.0f, a1 = 0.0f, a2 = 0.0f;
        float magnitudeDb(float freqHz, float sampleRate) const noexcept
        {
            const float w = 2.0f * 3.14159265359f * freqHz / sampleRate;
            const float cw = std::cos(w), sw = std::sin(w);
            const float c2w = std::cos(2.0f * w), s2w = std::sin(2.0f * w);
            const float nr = b0 + b1 * cw + b2 * c2w;
            const float ni = -(b1 * sw + b2 * s2w);
            const float dr = 1.0f + a1 * cw + a2 * c2w;
            const float di = -(a1 * sw + a2 * s2w);
            const float num = nr * nr + ni * ni;
            const float den = std::max(1e-18f, dr * dr + di * di);
            return 10.0f * std::log10(std::max(1e-12f, num / den));
        }
    };

    struct State
    {
        float z1 = 0.0f, z2 = 0.0f;
        void reset() noexcept { z1 = z2 = 0.0f; }
        inline float process(float x, const Coeffs& c) noexcept
        {
            float y = c.b0 * x + z1;
            z1 = c.b1 * x - c.a1 * y + z2;
            z2 = c.b2 * x - c.a2 * y;
            if (std::abs(z1) < 1e-20f) z1 = 0.0f;
            if (std::abs(z2) < 1e-20f) z2 = 0.0f;
            return y;
        }
    };

    static Coeffs makeLowShelf(float freq, float q, float gainDb, float sr) noexcept
    {
        const float A = std::pow(10.0f, std::clamp(gainDb, -18.0f, 18.0f) / 40.0f);
        const float w0 = 2.0f * 3.14159265359f * std::clamp(freq, 20.0f, sr * 0.45f) / sr;
        const float cw = std::cos(w0), sw = std::sin(w0);
        const float alpha = sw / (2.0f * q);
        const float sa = 2.0f * std::sqrt(A) * alpha;
        const float a0 = (A + 1.0f) + (A - 1.0f) * cw + sa;
        const float inv = 1.0f / std::max(1e-9f, a0);
        return {
            (A * ((A + 1.0f) - (A - 1.0f) * cw + sa)) * inv,
            (2.0f * A * ((A - 1.0f) - (A + 1.0f) * cw)) * inv,
            (A * ((A + 1.0f) - (A - 1.0f) * cw - sa)) * inv,
            (-2.0f * ((A - 1.0f) + (A + 1.0f) * cw)) * inv,
            ((A + 1.0f) + (A - 1.0f) * cw - sa) * inv
        };
    }

    static Coeffs makeHighShelf(float freq, float q, float gainDb, float sr) noexcept
    {
        const float A = std::pow(10.0f, std::clamp(gainDb, -18.0f, 18.0f) / 40.0f);
        const float w0 = 2.0f * 3.14159265359f * std::clamp(freq, 20.0f, sr * 0.45f) / sr;
        const float cw = std::cos(w0), sw = std::sin(w0);
        const float alpha = sw / (2.0f * q);
        const float sa = 2.0f * std::sqrt(A) * alpha;
        const float a0 = (A + 1.0f) - (A - 1.0f) * cw + sa;
        const float inv = 1.0f / std::max(1e-9f, a0);
        return {
            (A * ((A + 1.0f) + (A - 1.0f) * cw + sa)) * inv,
            (-2.0f * A * ((A - 1.0f) + (A + 1.0f) * cw)) * inv,
            (A * ((A + 1.0f) + (A - 1.0f) * cw - sa)) * inv,
            (2.0f * ((A - 1.0f) - (A + 1.0f) * cw)) * inv,
            ((A + 1.0f) - (A - 1.0f) * cw - sa) * inv
        };
    }

    static Coeffs makePeaking(float freq, float q, float gainDb, float sr) noexcept
    {
        const float A = std::pow(10.0f, std::clamp(gainDb, -18.0f, 18.0f) / 40.0f);
        const float w0 = 2.0f * 3.14159265359f * std::clamp(freq, 20.0f, sr * 0.45f) / sr;
        const float cw = std::cos(w0), sw = std::sin(w0);
        const float alpha = sw / (2.0f * q);
        const float a0 = 1.0f + alpha / A;
        const float inv = 1.0f / std::max(1e-9f, a0);
        return {
            (1.0f + alpha * A) * inv,
            (-2.0f * cw) * inv,
            (1.0f - alpha * A) * inv,
            (-2.0f * cw) * inv,
            (1.0f - alpha / A) * inv
        };
    }

    static Coeffs makeHighPass(float freq, float q, float sr) noexcept
    {
        const float w0 = 2.0f * 3.14159265359f * std::clamp(freq, 20.0f, sr * 0.45f) / sr;
        const float cw = std::cos(w0), sw = std::sin(w0);
        const float alpha = sw / (2.0f * q);
        const float a0 = 1.0f + alpha;
        const float inv = 1.0f / std::max(1e-9f, a0);
        return {
            ((1.0f + cw) * 0.5f) * inv,
            (-(1.0f + cw)) * inv,
            ((1.0f + cw) * 0.5f) * inv,
            (-2.0f * cw) * inv,
            (1.0f - alpha) * inv
        };
    }

    static Coeffs makeLowPass(float freq, float q, float sr) noexcept
    {
        const float w0 = 2.0f * 3.14159265359f * std::clamp(freq, 20.0f, sr * 0.45f) / sr;
        const float cw = std::cos(w0), sw = std::sin(w0);
        const float alpha = sw / (2.0f * q);
        const float a0 = 1.0f + alpha;
        const float inv = 1.0f / std::max(1e-9f, a0);
        return {
            ((1.0f - cw) * 0.5f) * inv,
            (1.0f - cw) * inv,
            ((1.0f - cw) * 0.5f) * inv,
            (-2.0f * cw) * inv,
            (1.0f - alpha) * inv
        };
    }

    void updateCoeffs() noexcept
    {
        const float srF = (float) sr;
        coeffs[0] = (params.lowCutHz > 20.5f)
            ? makeHighPass(std::clamp(params.lowCutHz, 20.0f, 500.0f), 0.7071f, srF)
            : Coeffs {};
        coeffs[1] = makeLowShelf(120.0f, 0.7071f, params.lowDb, srF);
        coeffs[2] = makePeaking(std::clamp(params.midFreq, 200.0f, 6000.0f), 1.0f, params.midDb, srF);
        coeffs[3] = makeHighShelf(6000.0f, 0.7071f, params.highDb, srF);
        coeffs[4] = (params.highCutHz < 19800.0f)
            ? makeLowPass(std::clamp(params.highCutHz, 1500.0f, 20000.0f), 0.7071f, srF)
            : Coeffs {};
    }

    double sr = 44100.0;
    Params params;
    std::array<Coeffs, 5> coeffs;
    std::array<std::array<State, 2>, 5> states;

    std::atomic<bool> observing { false };
    std::array<float, fifoSize> preFifo {};
    std::array<float, fifoSize> postFifo {};
    std::atomic<uint32_t> preWriteCount { 0 };
    std::atomic<uint32_t> postWriteCount { 0 };
    juce::dsp::FFT fft { fftOrder };
    juce::dsp::WindowingFunction<float> fftWindow { fftSize, juce::dsp::WindowingFunction<float>::hann };
    std::array<float, fftSize * 2> fftWork {};
    std::array<float, spectrumBinCount> preSpectrumBins {};
    std::array<float, spectrumBinCount> postSpectrumBins {};
};

} // namespace sonicator::play
