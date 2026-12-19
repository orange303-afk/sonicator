#pragma once
#include <algorithm>
#include <array>
#include <cmath>

namespace sonicator::play {

// Lightweight 3-band stereo biquad EQ (Low Shelf 120 Hz, Mid Bell 200-6000 Hz, High Shelf 6 kHz).
// Designed from SampleDicerPro's SlotEqEngine pattern with analytic curve evaluation for the UI.
class PlayEq
{
public:
    struct Params
    {
        bool enabled = false;
        float lowDb = 0.0f;      // -12..+12
        float midFreq = 1200.0f; // 200..6000
        float midDb = 0.0f;      // -12..+12
        float highDb = 0.0f;     // -12..+12
        bool operator==(const Params& o) const noexcept
        {
            return enabled == o.enabled
                && std::abs(lowDb - o.lowDb) < 1e-4f
                && std::abs(midFreq - o.midFreq) < 1e-2f
                && std::abs(midDb - o.midDb) < 1e-4f
                && std::abs(highDb - o.highDb) < 1e-4f;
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
    }

    void setParams(const Params& next) noexcept
    {
        if (next == params) return;
        params = next;
        updateCoeffs();
    }

    inline void processSample(float& left, float& right) noexcept
    {
        if (! params.enabled) return;
        for (size_t b = 0; b < 3; ++b)
        {
            left = states[b][0].process(left, coeffs[b]);
            right = states[b][1].process(right, coeffs[b]);
        }
    }

    static float magnitudeDbAt(float freqHz, float sampleRate, const Params& p) noexcept
    {
        if (! p.enabled) return 0.0f;
        const float srSafe = std::max(8000.0f, sampleRate);
        const auto c0 = makeLowShelf(120.0f, 0.7071f, p.lowDb, srSafe);
        const auto c1 = makePeaking(std::clamp(p.midFreq, 200.0f, 6000.0f), 1.0f, p.midDb, srSafe);
        const auto c2 = makeHighShelf(6000.0f, 0.7071f, p.highDb, srSafe);
        return c0.magnitudeDb(freqHz, srSafe) + c1.magnitudeDb(freqHz, srSafe) + c2.magnitudeDb(freqHz, srSafe);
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

    void updateCoeffs() noexcept
    {
        const float srF = (float) sr;
        coeffs[0] = makeLowShelf(120.0f, 0.7071f, params.lowDb, srF);
        coeffs[1] = makePeaking(std::clamp(params.midFreq, 200.0f, 6000.0f), 1.0f, params.midDb, srF);
        coeffs[2] = makeHighShelf(6000.0f, 0.7071f, params.highDb, srF);
    }

    double sr = 44100.0;
    Params params;
    std::array<Coeffs, 3> coeffs;
    std::array<std::array<State, 2>, 3> states;
};

} // namespace sonicator::play
