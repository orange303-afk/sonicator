#include "AnalysisMagnitude.h"
#include "AnalysisFft.h"
#include "AcousticFeatures.h"
#include <cmath>
#include <algorithm>
#include <vector>

namespace sonicator {

AcousticSpectrum::AcousticSpectrum(double sampleRate)
{
    const auto boundary = [sampleRate](double hz)
    {
        return std::min(bins, static_cast<int>(std::ceil(hz * size / sampleRate)));
    };
    ends = {boundary(80), boundary(350), boundary(2500), boundary(7000), bins};
}

void AcousticSpectrum::addChannel(const float* magnitudes)
{
    // Accumulate power before mixing channels so opposite polarities cannot cancel.
    int k = 0;
    for (size_t band = 0; band < ends.size(); ++band)
        for (; k < ends[band]; ++k)
        {
            const double value = magnitudes[k];
            energy[band] += value * value;
        }
}

void AcousticSpectrum::finishFrame(const float* sum, float invChannels)
{
    std::array<float, bins> current;
    double squared = 0.0;
    for (size_t k = 0; k < current.size(); ++k)
    {
        current[k] = sum[k] * invChannels;
        squared += static_cast<double>(current[k]) * current[k];
    }
    const double length = std::sqrt(squared);
    const float scale = length > 1e-9 ? static_cast<float>(1.0 / length) : 0.0f;
    double delta = 0.0;
    for (size_t k = 0; k < current.size(); ++k)
    {
        const float value = current[k] * scale;
        const double diff = static_cast<double>(value) - previous[k];
        delta += diff * diff;
        previous[k] = value;
    }
    if (frames++ > 0) flux += std::sqrt(delta);
}

void AcousticSpectrum::apply(AcousticDescriptors& desc) const
{
    double total = 0.0;
    for (double value : energy) total += value;
    for (size_t i = 0; i < energy.size(); ++i)
        desc.subBandEnergy[i] = total > 1e-12 ? energy[i] / total : 0.0;
    desc.spectralFlux = frames > 1 ? flux / (frames - 1) : 0.0;
}

AcousticDescriptors AcousticFeatures::extract(const juce::AudioBuffer<float>& buffer, double sampleRate,
                                              const AcousticSpectrum* spectrum)
{
    if (sampleRate <= 0.0 || buffer.getNumSamples() == 0 || buffer.getNumChannels() == 0)
        return AcousticDescriptors{};

    const int numChannels = buffer.getNumChannels();
    const int numSamples = buffer.getNumSamples();

    // Check for non-finite values and absolute peak across channels
    float peak = 0.0f;
    for (int ch = 0; ch < numChannels; ++ch)
    {
        const float* data = buffer.getReadPointer(ch);
        for (int i = 0; i < numSamples; ++i)
        {
            float val = data[i];
            if (!std::isfinite(val))
                return AcousticDescriptors{};
            float absVal = std::abs(val);
            if (absVal > peak)
                peak = absVal;
        }
    }

    // Silence threshold
    if (peak < 1e-5f)
        return AcousticDescriptors{};

    // Channel RMS & overall buffer RMS
    std::vector<const float*> chPointers(static_cast<size_t>(numChannels));
    std::vector<double> chEnergySum(static_cast<size_t>(numChannels), 0.0);
    double totalEnergySum = 0.0;
    for (int ch = 0; ch < numChannels; ++ch)
    {
        const float* data = buffer.getReadPointer(ch);
        chPointers[static_cast<size_t>(ch)] = data;
        double chSum = 0.0;
        for (int i = 0; i < numSamples; ++i)
        {
            double v = static_cast<double>(data[i]);
            chSum += v * v;
        }
        chEnergySum[static_cast<size_t>(ch)] = chSum;
        totalEnergySum += chSum;
    }

    const float invChannels = 1.0f / static_cast<float>(numChannels);
    const double totalSampleCount = static_cast<double>(numChannels) * static_cast<double>(numSamples);
    const double bufferRms = (totalSampleCount > 0.0) ? std::sqrt(totalEnergySum / totalSampleCount) : 0.0;
    const double totalDuration = static_cast<double>(numSamples) / sampleRate;

    AcousticDescriptors desc;
    desc.crestFactor = (bufferRms > 1e-9) ? (static_cast<double>(peak) / bufferRms) : 0.0;

    // Temporal Centroid: sum(t_i * energy_i) / (sum(energy_i) * totalDuration)
    // Multi-channel energy computed as average sum-of-squares across channels to prevent anti-phase cancellation
    double totalTimeEnergySum = 0.0;
    double weightedTimeEnergy = 0.0;
    for (int i = 0; i < numSamples; ++i)
    {
        double sampleEnergy = 0.0;
        for (int ch = 0; ch < numChannels; ++ch)
        {
            double v = static_cast<double>(chPointers[static_cast<size_t>(ch)][i]);
            sampleEnergy += v * v;
        }
        sampleEnergy *= invChannels;
        double t = static_cast<double>(i) / sampleRate;
        totalTimeEnergySum += sampleEnergy;
        weightedTimeEnergy += t * sampleEnergy;
    }
    if (totalTimeEnergySum > 1e-12 && totalDuration > 0.0)
        desc.temporalCentroid = juce::jlimit(0.0, 1.0, weightedTimeEnergy / (totalTimeEnergySum * totalDuration));
    else
        desc.temporalCentroid = 0.0;

    // Envelope & Attack / Decay calculation
    // Frame size ~2.5 ms, hop ~1.0 ms
    const int frameSize = std::max(16, static_cast<int>(sampleRate * 0.0025));
    const int hopSize = std::max(8, static_cast<int>(sampleRate * 0.0010));

    std::vector<double> frameRms;
    std::vector<double> frameTime;
    const auto frames = 1 + std::max(0, numSamples - frameSize) / hopSize;
    frameRms.reserve((size_t)frames);
    frameTime.reserve((size_t)frames);

    if (numSamples <= frameSize)
    {
        double sumSq = 0.0;
        for (int ch = 0; ch < numChannels; ++ch)
        {
            const float* p = chPointers[static_cast<size_t>(ch)];
            for (int i = 0; i < numSamples; ++i)
            {
                double v = p[i];
                sumSq += v * v;
            }
        }
        frameRms.push_back(std::sqrt(sumSq / (static_cast<double>(numSamples) * numChannels)));
        frameTime.push_back(totalDuration * 0.5);
    }
    else
    {
        for (int start = 0; start + frameSize <= numSamples; start += hopSize)
        {
            double sumSq = 0.0;
            for (int ch = 0; ch < numChannels; ++ch)
            {
                const float* p = chPointers[static_cast<size_t>(ch)] + start;
                for (int i = 0; i < frameSize; ++i)
                {
                    double v = p[i];
                    sumSq += v * v;
                }
            }
            frameRms.push_back(std::sqrt(sumSq / (static_cast<double>(frameSize) * numChannels)));
            frameTime.push_back((static_cast<double>(start) + frameSize * 0.5) / sampleRate);
        }
    }

    if (frameRms.empty())
        return desc;

    int peakFrameIdx = 0;
    double maxRms = 0.0;
    for (size_t i = 0; i < frameRms.size(); ++i)
    {
        if (frameRms[i] > maxRms)
        {
            maxRms = frameRms[i];
            peakFrameIdx = static_cast<int>(i);
        }
    }

    if (maxRms > 1e-9)
    {
        const double peakTime = frameTime[static_cast<size_t>(peakFrameIdx)];
        const double target10 = 0.10 * maxRms;
        const double target90 = 0.90 * maxRms;

        // Attack: 10% to 90% peak RMS preceding peak
        double t10 = 0.0;
        double t90 = peakTime;

        bool found10 = false;
        for (int i = 0; i <= peakFrameIdx; ++i)
        {
            if (frameRms[static_cast<size_t>(i)] >= target10)
            {
                if (i > 0 && frameRms[static_cast<size_t>(i)] > frameRms[static_cast<size_t>(i - 1)])
                {
                    double frac = (target10 - frameRms[static_cast<size_t>(i - 1)])
                                  / (frameRms[static_cast<size_t>(i)] - frameRms[static_cast<size_t>(i - 1)]);
                    t10 = frameTime[static_cast<size_t>(i - 1)]
                          + frac * (frameTime[static_cast<size_t>(i)] - frameTime[static_cast<size_t>(i - 1)]);
                }
                else
                {
                    t10 = (frameRms[0] > 0.0) ? (frameTime[0] * (target10 / frameRms[0])) : frameTime[0];
                }
                found10 = true;
                break;
            }
        }
        if (!found10)
            t10 = 0.0;

        bool found90 = false;
        for (int i = 0; i <= peakFrameIdx; ++i)
        {
            if (frameRms[static_cast<size_t>(i)] >= target90)
            {
                if (i > 0 && frameRms[static_cast<size_t>(i)] > frameRms[static_cast<size_t>(i - 1)])
                {
                    double frac = (target90 - frameRms[static_cast<size_t>(i - 1)])
                                  / (frameRms[static_cast<size_t>(i)] - frameRms[static_cast<size_t>(i - 1)]);
                    t90 = frameTime[static_cast<size_t>(i - 1)]
                          + frac * (frameTime[static_cast<size_t>(i)] - frameTime[static_cast<size_t>(i - 1)]);
                }
                else
                {
                    t90 = frameTime[static_cast<size_t>(i)];
                }
                found90 = true;
                break;
            }
        }
        if (!found90)
            t90 = peakTime;

        double attackDuration = std::max(0.0001, t90 - t10);
        desc.logAttackTime = std::log10(attackDuration);

        // Decay slope: dB/sec decay after peak
        const double targetMinus20Db = maxRms * 0.10; // -20 dB down
        bool reached20DbDown = false;
        double tDecay = peakTime;

        for (size_t i = static_cast<size_t>(peakFrameIdx + 1); i < frameRms.size(); ++i)
        {
            if (frameRms[i] <= targetMinus20Db)
            {
                if (frameRms[i - 1] > frameRms[i])
                {
                    double frac = (frameRms[i - 1] - targetMinus20Db) / (frameRms[i - 1] - frameRms[i]);
                    tDecay = frameTime[i - 1] + frac * (frameTime[i] - frameTime[i - 1]);
                }
                else
                {
                    tDecay = frameTime[i];
                }
                reached20DbDown = true;
                break;
            }
        }

        if (reached20DbDown)
        {
            double dt = tDecay - peakTime;
            desc.decayRate = (dt > 1e-4) ? (20.0 / dt) : 0.0;
        }
        else if (frameRms.size() > static_cast<size_t>(peakFrameIdx + 1))
        {
            double dt = frameTime.back() - peakTime;
            double endRms = std::max(1e-9, frameRms.back());
            double dropDb = 20.0 * std::log10(maxRms / endRms);
            desc.decayRate = (dt > 1e-4 && dropDb > 0.0) ? (dropDb / dt) : 0.0;
        }
        else
        {
            desc.decayRate = 0.0;
        }
    }

    // Zero-crossing rate: sign changes in audio channel 0 divided by duration in seconds
    {
        int zeroCrossings = 0;
        const float* ch0 = buffer.getReadPointer(0);
        for (int i = 1; i < numSamples; ++i)
        {
            if ((ch0[i - 1] >= 0.0f && ch0[i] < 0.0f) || (ch0[i - 1] < 0.0f && ch0[i] >= 0.0f))
            {
                ++zeroCrossings;
            }
        }
        desc.zeroCrossingRate = (totalDuration > 0.0) ? (static_cast<double>(zeroCrossings) / totalDuration) : 0.0;
    }

    if (spectrum)
        spectrum->apply(desc);
    else
    {
        AcousticSpectrum measured(sampleRate);
        constexpr int size = AcousticSpectrum::size;
        const auto& [fft, window] = AnalysisFft::forOrder(AcousticSpectrum::order);
        std::array<float, size * 2> transform;
        std::array<float, AcousticSpectrum::bins> sum;
        for (int offset = 0; AcousticSpectrum::includes(offset, numSamples); offset += AcousticSpectrum::hop)
        {
            const int count = std::min(size, numSamples - offset);
            sum.fill(0.0f);
            for (int ch = 0; ch < numChannels; ++ch)
            {
                transform.fill(0.0f);
                std::copy_n(buffer.getReadPointer(ch) + offset, count, transform.begin());
                window.multiplyWithWindowingTable(transform.data(), size);
                analysisMagnitudes(fft, transform.data());
                measured.addChannel(transform.data());
                for (size_t k = 0; k < sum.size(); ++k) sum[k] += transform[k];
            }
            measured.finishFrame(sum.data(), invChannels);
        }
        measured.apply(desc);
    }

    // Pitch clarity: YIN normalized difference function on representative window
    {
        if (numSamples < 64)
        {
            desc.pitchClarity = 0.0;
        }
        else
        {
            // For YIN / pitch clarity, use channel 0 or the channel with higher RMS
            int bestCh = 0;
            if (numChannels > 1)
            {
                double bestEnergy = chEnergySum[0];
                for (int ch = 1; ch < numChannels; ++ch)
                {
                    if (chEnergySum[static_cast<size_t>(ch)] > bestEnergy)
                    {
                        bestEnergy = chEnergySum[static_cast<size_t>(ch)];
                        bestCh = ch;
                    }
                }
            }

            const int dsFactor = (sampleRate > 24000.0) ? 2 : 1;
            const double effSampleRate = sampleRate / dsFactor;
            const int effNumSamples = numSamples / dsFactor;

            const float* chSource = chPointers[static_cast<size_t>(bestCh)];
            int tauMax = std::max(10, static_cast<int>(effSampleRate / 40.0));
            int tauMin = std::max(2, static_cast<int>(effSampleRate / 2500.0));

            if (tauMax > effNumSamples / 2)
                tauMax = effNumSamples / 2;

            if (tauMax <= tauMin)
                tauMin = std::max(1, tauMax / 2);

            if (tauMax > tauMin)
            {
                constexpr int targetW = 256;
                int W = std::min(targetW, effNumSamples - tauMax);

                int peakSample = 0;
                float peakSignalVal = 0.0f;
                for (int i = 0; i < effNumSamples; ++i)
                {
                    float absVal = std::abs(chSource[i * dsFactor]);
                    if (absVal > peakSignalVal)
                    {
                        peakSignalVal = absVal;
                        peakSample = i;
                    }
                }

                int start = peakSample;
                if (start + W + tauMax > effNumSamples)
                    start = std::max(0, effNumSamples - W - tauMax);

                // Only the representative window and its lagged copies are needed.
                const float* pA = chSource + start * dsFactor;
                std::vector<float> downsampled;
                if (dsFactor > 1)
                {
                    downsampled.resize(static_cast<size_t>(W + tauMax));
                    for (int i = 0; i < W + tauMax; ++i)
                        downsampled[static_cast<size_t>(i)] = pA[i * dsFactor];
                    pA = downsampled.data();
                }
                std::vector<double> d(static_cast<size_t>(tauMax + 1), 0.0);
                // Process independent lags in parallel, preserving sample order within each sum.
                int lag = 1;
                constexpr int lanes = 16;
                for (; lag + lanes - 1 <= tauMax; lag += lanes)
                {
                    std::array<float, lanes> sums {};
                    for (int j = 0; j < W; ++j)
                        for (int lane = 0; lane < lanes; ++lane)
                        {
                            const float diff = pA[j] - pA[j + lag + lane];
                            sums[(size_t)lane] += diff * diff;
                        }
                    std::copy(sums.begin(), sums.end(), d.begin() + lag);
                }
                for (int tau = lag; tau <= tauMax; ++tau)
                {
                    const float* pB = pA + tau;
                    float sumSq = 0.0f;
                    for (int j = 0; j < W; ++j)
                    {
                        float diff = pA[j] - pB[j];
                        sumSq += diff * diff;
                    }
                    d[static_cast<size_t>(tau)] = static_cast<double>(sumSq);
                }

                double runningSum = 0.0;
                double minNormDiff = 1.0;
                for (int tau = 1; tau <= tauMax; ++tau)
                {
                    runningSum += d[static_cast<size_t>(tau)];
                    double normDiff = (runningSum > 1e-9) ? (d[static_cast<size_t>(tau)] * tau / runningSum) : 1.0;
                    if (tau >= tauMin)
                    {
                        if (normDiff < minNormDiff)
                            minNormDiff = normDiff;
                    }
                }

                desc.pitchClarity = juce::jlimit(0.0, 1.0, 1.0 - minNormDiff);
            }
            else
            {
                desc.pitchClarity = 0.0;
            }
        }
    }

    return desc;
}

} // namespace sonicator
