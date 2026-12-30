#include "AnalysisMagnitude.h"
#include "AnalysisFft.h"
#include "FeatureExtractorV2.h"
#include "AcousticFeatures.h"
#include "core/ml/AdaptiveClassifier.h"
#include <juce_dsp/juce_dsp.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <vector>

namespace sonicator {
namespace {

constexpr int fftOrder = 11;
constexpr int fftSize = 1 << fftOrder;
constexpr int fftHop = 512;
constexpr double analysisLowHz = 40.0;
constexpr double analysisHighHz = 8000.0;
constexpr int numBins = fftSize / 2 + 1;
constexpr int melFilters = 40;
constexpr int mfccCount = 13;
constexpr int contrastBands = 6;
constexpr int envelopeBands = 4;
constexpr int shapeStats = 9;

constexpr double contrastCentres[contrastBands] = {100.0, 300.0, 800.0, 2000.0, 4000.0, 7000.0};
constexpr double envelopeEdges[envelopeBands + 1] = {0.0, 300.0, 1500.0, 4000.0, 8000.0};
constexpr double earlyShareSeconds = 0.05;

float clamp01(double value)
{
    if (! std::isfinite(value))
        return 0.0f;
    return static_cast<float>(std::clamp(value, 0.0, 1.0));
}

double binToHz(int bin, double sampleRate) { return static_cast<double>(bin) * sampleRate / fftSize; }
int hzToBin(double hz, double sampleRate) { return static_cast<int>(std::lround(hz * fftSize / sampleRate)); }
double melOf(double hz) { return 2595.0 * std::log10(1.0 + hz / 700.0); }
double hzOfMel(double mel) { return 700.0 * (std::pow(10.0, mel / 2595.0) - 1.0); }

struct MelFilter
{
    int low = 0;
    int centre = 0;
    int high = 0;
};

std::vector<MelFilter> makeMelFilters(double sampleRate)
{
    std::vector<MelFilter> filters;
    const double melLow = melOf(analysisLowHz);
    const double melHigh = melOf(std::min(analysisHighHz, sampleRate * 0.5));
    std::vector<int> edges(static_cast<size_t>(melFilters) + 2);
    for (int i = 0; i < melFilters + 2; ++i)
    {
        const double mel = melLow + (melHigh - melLow) * static_cast<double>(i) / (melFilters + 1);
        edges[static_cast<size_t>(i)] = std::clamp(hzToBin(hzOfMel(mel), sampleRate), 0, numBins - 1);
    }
    for (int i = 0; i < melFilters; ++i)
    {
        MelFilter filter { edges[static_cast<size_t>(i)], edges[static_cast<size_t>(i) + 1],
                           edges[static_cast<size_t>(i) + 2] };
        filter.centre = std::clamp(filter.centre, filter.low, filter.high);
        filters.push_back(filter);
    }
    return filters;
}

double mean(const std::vector<double>& values)
{
    if (values.empty()) return 0.0;
    double sum = 0.0;
    for (double value : values) sum += value;
    return sum / static_cast<double>(values.size());
}

double standardDeviation(const std::vector<double>& values)
{
    if (values.size() < 2) return 0.0;
    const double average = mean(values);
    double sum = 0.0;
    for (double value : values) sum += (value - average) * (value - average);
    return std::sqrt(sum / static_cast<double>(values.size()));
}

double pearson(const std::vector<double>& a, const std::vector<double>& b)
{
    const size_t size = std::min(a.size(), b.size());
    if (size < 2) return 0.0;
    double meanA = 0.0, meanB = 0.0;
    for (size_t i = 0; i < size; ++i) { meanA += a[i]; meanB += b[i]; }
    meanA /= static_cast<double>(size);
    meanB /= static_cast<double>(size);
    double covariance = 0.0, varA = 0.0, varB = 0.0;
    for (size_t i = 0; i < size; ++i)
    {
        const double da = a[i] - meanA;
        const double db = b[i] - meanB;
        covariance += da * db;
        varA += da * da;
        varB += db * db;
    }
    if (varA <= 1e-12 || varB <= 1e-12) return 0.0;
    return std::clamp(covariance / std::sqrt(varA * varB), -1.0, 1.0);
}

// Peak of the normalised autocorrelation of a mean-removed envelope, over a lag window in frames.
double periodicity(const std::vector<double>& envelope, double secondsPerFrame, double minLagSeconds,
                   double maxLagSeconds)
{
    if (envelope.size() < 4) return 0.0;
    const double average = mean(envelope);
    std::vector<double> centred(envelope.size());
    for (size_t i = 0; i < envelope.size(); ++i) centred[i] = envelope[i] - average;

    const size_t minLag = std::max<size_t>(1, static_cast<size_t>(minLagSeconds / secondsPerFrame));
    const size_t maxLag = std::min<size_t>(centred.size() / 2, static_cast<size_t>(maxLagSeconds / secondsPerFrame));
    if (maxLag <= minLag) return 0.0;

    double best = 0.0;
    for (size_t lag = minLag; lag <= maxLag; ++lag)
    {
        double covariance = 0.0, energyA = 0.0, energyB = 0.0;
        for (size_t i = 0; i + lag < centred.size(); ++i)
        {
            covariance += centred[i] * centred[i + lag];
            energyA += centred[i] * centred[i];
            energyB += centred[i + lag] * centred[i + lag];
        }
        if (energyA <= 1e-12 || energyB <= 1e-12) continue;
        best = std::max(best, covariance / std::sqrt(energyA * energyB));
    }
    return std::clamp(best, 0.0, 1.0);
}

} // namespace

FeatureVectorV2 FeatureExtractorV2::extract(const juce::AudioBuffer<float>& buffer, double sampleRate,
                                           const std::function<bool()>& cancel)
{
    FeatureVectorV2 out;
    const int numChannels = buffer.getNumChannels();
    const int numSamples = buffer.getNumSamples();
    if (sampleRate <= 0.0 || numChannels <= 0 || numSamples <= 0)
    {
        out.values.assign(static_cast<size_t>(dimensions()), 0.0f);
        return out;
    }

    double peak = 0.0;
    for (int ch = 0; ch < numChannels; ++ch)
    {
        const float* data = buffer.getReadPointer(ch);
        for (int i = 0; i < numSamples; ++i)
        {
            if (! std::isfinite(data[i]))
            {
                out.error = "non-finite sample";
                return out;
            }
            peak = std::max(peak, static_cast<double>(std::abs(data[i])));
        }
    }

    out.values.assign(static_cast<size_t>(dimensions()), 0.0f);
    if (peak < 1e-5)
        return out; // silence: a zero vector, not an error

    // Analysis runs on a peak-normalised copy, so gain cannot change the vector. The band is limited
    // to 8 kHz by the layout below, which is what makes the definition agree across source rates; the
    // schema-1 RMS value still reports the original level, because it is a level by definition.
    const float normalise = static_cast<float>(1.0 / peak);
    const double analysisRate = sampleRate;
    juce::AudioBuffer<float> analysis(numChannels, numSamples);
    for (int ch = 0; ch < numChannels; ++ch)
        juce::FloatVectorOperations::copyWithMultiply(analysis.getWritePointer(ch), buffer.getReadPointer(ch),
                                                      normalise, numSamples);

    const int analysisSamples = analysis.getNumSamples();
    static_assert(fftOrder == AcousticSpectrum::order && AcousticSpectrum::hop % fftHop == 0);
    AcousticSpectrum legacySpectrum(analysisRate);
    double rms = 0.0;
    for (int ch = 0; ch < numChannels; ++ch)
        rms = std::max(rms, static_cast<double>(buffer.getRMSLevel(ch, 0, numSamples)));
    out.values[13] = clamp01(rms * 2.0);

    const auto& [fft, window] = AnalysisFft::forOrder(fftOrder);
    const int binLow = std::max(1, hzToBin(analysisLowHz, analysisRate));
    const int binHigh = std::min(numBins - 1, hzToBin(std::min(analysisHighHz, analysisRate * 0.5), analysisRate));
    if (binHigh - binLow < 8)
    {
        out.error = "analysis band too narrow";
        out.values.assign(static_cast<size_t>(dimensions()), 0.0f);
        return out;
    }

    const int bandBins = binHigh - binLow + 1;
    std::vector<float> mixed(numChannels > 1 ? numBins : 0);
    std::vector<float> scratch(static_cast<size_t>(fftSize) * 2, 0.0f);
    const int frameCount = 1 + (analysisSamples - 1) / fftHop;
    std::vector<float> spectra(static_cast<size_t>(frameCount) * bandBins);
    const auto frameAt = [&](int frame) { return spectra.data() + static_cast<size_t>(frame) * bandBins; };
    std::vector<std::array<double, 5>> bandPowers;
    std::vector<std::array<double, envelopeBands>> bandEnergies;
    std::vector<double> frameEnergy;
    bandPowers.reserve(frameCount);
    bandEnergies.reserve(frameCount);
    frameEnergy.reserve(frameCount);

    // Frequencies and band membership are constant across all frames of this file.
    struct Bin { double hz; int sub, envelope; };
    std::vector<Bin> bins;
    bins.reserve(bandBins);
    for (int k = binLow; k <= binHigh; ++k)
    {
        const double hz = binToHz(k, analysisRate);
        int envelope = 0;
        while (envelope < envelopeBands && hz >= envelopeEdges[envelope + 1]) ++envelope;
        bins.push_back({hz, hz < 80.0 ? 0 : hz < 350.0 ? 1 : hz < 2500.0 ? 2 : hz < 7000.0 ? 3 : 4, envelope});
    }
    double inBandPower = 0.0, fullBandPower = 0.0;

    const float invChannels = 1.0f / static_cast<float>(numChannels);
    for (int offset = 0; offset < analysisSamples; offset += fftHop)
    {
        if (cancel && (offset / fftHop) % 32 == 0 && cancel()) return {{}, "Cancelled"};
        const bool shared = AcousticSpectrum::includes(offset, analysisSamples);
        const int count = std::min(fftSize, analysisSamples - offset);
        std::fill(mixed.begin(), mixed.end(), 0.0f);
        for (int ch = 0; ch < numChannels; ++ch)
        {
            std::fill(scratch.begin() + count, scratch.end(), 0.0f);
            std::copy_n(analysis.getReadPointer(ch) + offset, count, scratch.begin());
            window.multiplyWithWindowingTable(scratch.data(), fftSize);
            analysisMagnitudes(fft, scratch.data());
            if (shared) legacySpectrum.addChannel(scratch.data());
            if (numChannels > 1)
                juce::FloatVectorOperations::add(mixed.data(), scratch.data(), numBins);
        }

        const auto* spectrum = numChannels == 1 ? scratch.data() : mixed.data();
        if (shared) legacySpectrum.finishFrame(spectrum, invChannels);

        auto* band = frameAt(offset / fftHop);
        std::array<double, 5> powers {};
        std::array<double, envelopeBands> energies {};
        for (int k = binLow; k <= binHigh; ++k)
        {
            const float magnitude = spectrum[static_cast<size_t>(k)] * invChannels;
            band[static_cast<size_t>(k - binLow)] = magnitude;
            const double power = static_cast<double>(magnitude) * magnitude;
            // Keep the full precision product for non-power-of-two channel counts.
            const double precise = static_cast<double>(spectrum[k]) * invChannels;
            inBandPower += precise * precise;
            const auto& bin = bins[static_cast<size_t>(k - binLow)];
            powers[static_cast<size_t>(bin.sub)] += power;
            if (bin.envelope < envelopeBands)
                energies[static_cast<size_t>(bin.envelope)] += power;
        }
        double total = 0.0;
        for (double value : energies) total += value;
        for (int k = 1; k < numBins - 1; ++k)
        {
            const double magnitude = static_cast<double>(spectrum[static_cast<size_t>(k)]) * invChannels;
            fullBandPower += magnitude * magnitude;
        }
        bandPowers.push_back(powers);
        bandEnergies.push_back(energies);
        frameEnergy.push_back(std::sqrt(total));
    }

    if (frameCount == 0)
    {
        out.error = "no frames";
        return out;
    }
    const auto legacy = AdaptiveClassifier::extractFeatures(analysis, analysisRate, &legacySpectrum);
    for (int i = 0; i < 13 && i < static_cast<int>(legacy.size()); ++i)
        out.values[static_cast<size_t>(i)] = legacy[static_cast<size_t>(i)];
    out.inBandShare = fullBandPower > 1e-12 ? clamp01(inBandPower / fullBandPower) : 0.0f;

    // Frames below 60 dB of the loudest one describe a tail, dither or padding, not the sound. They
    // are left out of every statistic averaged over frames, so the length of a trailing silence does
    // not change the vector.
    std::vector<bool> keep(static_cast<size_t>(frameCount), true);
    double loudestFrame = 0.0;
    for (double energy : frameEnergy) loudestFrame = std::max(loudestFrame, energy);
    int keptFrames = 0;
    for (int f = 0; f < frameCount; ++f)
    {
        keep[static_cast<size_t>(f)] = frameEnergy[static_cast<size_t>(f)] >= loudestFrame * 1e-3;
        if (keep[static_cast<size_t>(f)]) ++keptFrames;
    }
    if (keptFrames == 0) keep.assign(static_cast<size_t>(frameCount), true);

    // 4..8: five band shares, the top one ending at 8 kHz so every source agrees on its meaning.
    {
        std::array<double, 5> totals {};
        for (const auto& powers : bandPowers)
            for (int b = 0; b < 5; ++b) totals[static_cast<size_t>(b)] += powers[static_cast<size_t>(b)];
        double all = 0.0;
        for (double value : totals) all += value;
        if (all > 1e-12)
            for (int b = 0; b < 5; ++b)
                out.values[static_cast<size_t>(4 + b)] = clamp01(totals[static_cast<size_t>(b)] / all);
    }

    const double secondsPerFrame = static_cast<double>(fftHop) / analysisRate;

    // Share per-bin sums across contrast and MFCC, and per-frame sums across
    // peak share and flux. Each accumulator still visits samples in source order.
    std::vector<double> average(bandBins), averagePower(bandBins), frameSums(frameCount);

    // 14..31: spectral shape, mean and standard deviation over frames.
    {
        std::vector<std::array<double, shapeStats>> perFrame;
        perFrame.reserve(static_cast<size_t>(frameCount));
        const double bandHigh = std::min(analysisHighHz, analysisRate * 0.5);
        for (int frame = 0; frame < frameCount; ++frame)
        {
            if (cancel && frame % 32 == 0 && cancel()) return {{}, "Cancelled"};
            if (! keep[static_cast<size_t>(frame)]) continue;
            const auto* band = frameAt(frame);
            double sum = 0.0, sumFrequency = 0.0;
            for (int i = 0; i < bandBins; ++i)
            {
                const double magnitude = band[static_cast<size_t>(i)];
                sum += magnitude;
                sumFrequency += magnitude * bins[static_cast<size_t>(i)].hz;
                average[(size_t)i] += magnitude;
                averagePower[(size_t)i] += magnitude * magnitude;
            }
            frameSums[(size_t)frame] = sum;
            std::array<double, shapeStats> stats {};
            if (sum <= 1e-12)
            {
                perFrame.push_back(stats);
                continue;
            }
            const double centroid = sumFrequency / sum;
            double second = 0.0, third = 0.0, fourth = 0.0;
            for (int i = 0; i < bandBins; ++i)
            {
                const double magnitude = band[static_cast<size_t>(i)];
                const double delta = bins[static_cast<size_t>(i)].hz - centroid;
                second += magnitude * delta * delta;
                third += magnitude * delta * delta * delta;
                fourth += magnitude * delta * delta * delta * delta;
            }
            const double spread = std::sqrt(second / sum);
            const double skew = spread > 1e-9 ? (third / sum) / (spread * spread * spread) : 0.0;
            const double kurtosis = spread > 1e-9 ? (fourth / sum) / (spread * spread * spread * spread) : 0.0;

            double cumulative = 0.0;
            double rolloff85 = bandHigh, rolloff95 = bandHigh;
            bool found85 = false, found95 = false;
            double squareSum = 0.0, logSum = 0.0, tiltLow = 0.0, tiltHigh = 0.0;
            int tiltLowBins = 0, tiltHighBins = 0;
            for (int i = 0; i < bandBins; ++i)
            {
                const double magnitude = band[static_cast<size_t>(i)];
                cumulative += magnitude;
                if (! found85 && cumulative >= 0.85 * sum) { rolloff85 = bins[static_cast<size_t>(i)].hz; found85 = true; }
                if (! found95 && cumulative >= 0.95 * sum) { rolloff95 = bins[static_cast<size_t>(i)].hz; found95 = true; }
                squareSum += magnitude * magnitude;
                logSum += std::log(magnitude + 1e-9);
                const double hz = bins[static_cast<size_t>(i)].hz;
                if (hz >= 500.0 && hz < 1500.0) { tiltLow += magnitude; ++tiltLowBins; }
                else if (hz >= 3000.0 && hz <= 7000.0) { tiltHigh += magnitude; ++tiltHighBins; }
            }
            const double arithmetic = sum / bandBins;
            const double geometric = std::exp(logSum / bandBins);
            const double flatness = arithmetic > 1e-12 ? geometric / arithmetic : 0.0;

            double entropy = 0.0;
            if (squareSum > 1e-12)
                for (int i = 0; i < bandBins; ++i)
                {
                    const double p = static_cast<double>(band[static_cast<size_t>(i)])
                                     * band[static_cast<size_t>(i)] / squareSum;
                    if (p > 1e-12) entropy -= p * std::log(p);
                }
            // Tilt instead of a regression slope: the dB difference between two bands of the same
            // frame is stable across sample rates, while a fitted slope follows the window leakage.
            const double tiltLowDb = 20.0 * std::log10(tiltLow / std::max(1, tiltLowBins) + 1e-9);
            const double tiltHighDb = 20.0 * std::log10(tiltHigh / std::max(1, tiltHighBins) + 1e-9);

            stats[0] = centroid / bandHigh;
            stats[1] = spread / bandHigh;
            // Soft maps, not clipping: a tonal spectrum has a skewness and a kurtosis far outside
            // any fixed range, and clamping them would make two different sounds look identical.
            stats[2] = 0.5 + 0.5 * skew / (std::abs(skew) + 3.0);
            stats[3] = kurtosis / (kurtosis + 8.0);
            stats[4] = rolloff85 / bandHigh;
            stats[5] = rolloff95 / bandHigh;
            stats[6] = flatness;
            stats[7] = entropy / std::log(static_cast<double>(bandBins));
            stats[8] = 0.5 + (tiltLowDb - tiltHighDb) / 80.0;
            perFrame.push_back(stats);
        }
        for (int s = 0; s < shapeStats; ++s)
        {
            std::vector<double> values;
            values.reserve(perFrame.size());
            for (const auto& stats : perFrame) values.push_back(stats[static_cast<size_t>(s)]);
            out.values[static_cast<size_t>(14 + s)] = clamp01(mean(values));
            out.values[static_cast<size_t>(14 + shapeStats + s)] = clamp01(standardDeviation(values));
        }
    }

    // 32..37: band contrast, peak minus valley in dB over an octave band, averaged over frames.
    {
        for (double& value : average) value /= std::max(1, keptFrames);
        for (int b = 0; b < contrastBands; ++b)
        {
            const double centre = contrastCentres[b];
            const double low = centre / std::sqrt(2.0);
            const double high = centre * std::sqrt(2.0);
            double lowest = std::numeric_limits<double>::infinity(), highest = 0.0;
            for (int i = 0; i < bandBins; ++i)
            {
                const double hz = bins[static_cast<size_t>(i)].hz;
                if (hz < low || hz > high) continue;
                lowest = std::min(lowest, average[(size_t)i]);
                highest = std::max(highest, average[(size_t)i]);
            }
            // log10 is monotonic. Only the two extrema need conversion to dB.
            if (highest > lowest)
            {
                const double highDb = 20.0 * std::log10(highest + 1e-9);
                const double lowDb = 20.0 * std::log10(lowest + 1e-9);
                out.values[static_cast<size_t>(32 + b)] = clamp01((highDb - lowDb) / 60.0);
            }
        }
    }

    // 38..63: MFCC 1..13 from the average power spectrum, mean and standard deviation over frames.
    {
        const auto filters = makeMelFilters(analysisRate);
        for (double& value : averagePower) value /= std::max(1, keptFrames);

        // A filter's weights depend on the sample rate, never on the frame.
        // Keep the original iteration order for both paths and every sum.
        struct WeightedBin { size_t index; double weight; };
        std::vector<WeightedBin> weights;
        weights.reserve((size_t)bandBins * 2 + melFilters * 2);
        std::array<size_t, melFilters + 1> boundaries {};
        for (int f = 0; f < melFilters; ++f)
        {
            const auto& filter = filters[(size_t)f];
            for (int k = std::max(filter.low, binLow); k <= std::min(filter.high, binHigh); ++k)
            {
                const double position = k <= filter.centre
                    ? static_cast<double>(k - filter.low) / std::max(1, filter.centre - filter.low)
                    : static_cast<double>(filter.high - k) / std::max(1, filter.high - filter.centre);
                weights.push_back({(size_t)(k - binLow), std::max(0.0, position)});
            }
            boundaries[(size_t)f + 1] = weights.size();
        }
        const auto logMel = [&](auto powerAt)
        {
            std::array<double, melFilters> result {};
            for (size_t f = 0; f < melFilters; ++f)
            {
                double energy = 1e-12;
                for (auto k = boundaries[f]; k < boundaries[f + 1]; ++k)
                    energy += powerAt(weights[k].index) * weights[k].weight;
                result[f] = std::log(energy);
            }
            return result;
        };
        static const auto cosine = []
        {
            std::array<std::array<double, melFilters>, mfccCount> table {};
            for (int c = 1; c <= mfccCount; ++c)
                for (int f = 0; f < melFilters; ++f)
                    table[(size_t)c - 1][(size_t)f] = std::cos(juce::MathConstants<double>::pi * c * (f + 0.5) / melFilters);
            return table;
        }();
        const auto logEnergies = logMel([&](size_t k) { return averagePower[k]; });
        for (int c = 1; c <= mfccCount; ++c)
        {
            double coefficient = 0.0;
            for (int f = 0; f < melFilters; ++f)
                coefficient += logEnergies[static_cast<size_t>(f)]
                               * cosine[(size_t)c - 1][(size_t)f];
            coefficient *= std::sqrt(2.0 / melFilters);
            out.values[static_cast<size_t>(37 + c)] = clamp01(0.5 + coefficient / 100.0);
        }
        // Per-frame variation of the same coefficients: frames are compared through the mean
        // spectrum, so the standard deviation uses each frame's own log-mel energies.
        std::vector<std::array<double, mfccCount>> perFrame;
        perFrame.reserve((size_t)keptFrames);
        for (int frame = 0; frame < frameCount; ++frame)
        {
            if (cancel && frame % 32 == 0 && cancel()) return {{}, "Cancelled"};
            if (! keep[static_cast<size_t>(frame)]) continue;
            const auto* band = frameAt(frame);
            const auto logFrame = logMel([&](size_t k)
            {
                const double magnitude = band[k];
                return magnitude * magnitude;
            });
            std::array<double, mfccCount> coefficients {};
            for (int c = 1; c <= mfccCount; ++c)
            {
                double value = 0.0;
                for (int f = 0; f < melFilters; ++f)
                    value += logFrame[static_cast<size_t>(f)]
                             * cosine[(size_t)c - 1][(size_t)f];
                coefficients[static_cast<size_t>(c - 1)] = value * std::sqrt(2.0 / melFilters);
            }
            perFrame.push_back(coefficients);
        }
        for (int c = 0; c < mfccCount; ++c)
        {
            std::vector<double> values;
            values.reserve(perFrame.size());
            for (const auto& coefficients : perFrame) values.push_back(coefficients[static_cast<size_t>(c)]);
            out.values[static_cast<size_t>(38 + mfccCount + c)] = clamp01(standardDeviation(values) / 50.0);
        }
    }

    // 64..75: attack, decay and early share for four bands. The last frame is a padded fragment of
    // the buffer, so decay is measured up to the last frame that covers real samples; a band that
    // holds almost none of the energy reports no attack and no decay rather than the shape of noise.
    {
        const int fullFrames = analysisSamples >= fftSize ? (analysisSamples - fftSize) / fftHop + 1 : 1;
        const int lastFull = std::max(0, std::min(frameCount, fullFrames) - 1);
        const double earlyFrames = earlyShareSeconds / secondsPerFrame;

        std::array<double, envelopeBands> bandTotals {};
        for (const auto& energies : bandEnergies)
            for (int b = 0; b < envelopeBands; ++b) bandTotals[static_cast<size_t>(b)] += energies[static_cast<size_t>(b)];
        const double loudestBand = *std::max_element(bandTotals.begin(), bandTotals.end());

        const auto crossing = [](const std::vector<double>& envelope, int peakIndex, double threshold)
        {
            for (int f = 0; f <= peakIndex; ++f)
            {
                const double value = envelope[static_cast<size_t>(f)];
                if (value < threshold) continue;
                if (f == 0) return 0.0;
                const double previous = envelope[static_cast<size_t>(f - 1)];
                const double span = value - previous;
                return span > 1e-12 ? f - 1 + (threshold - previous) / span : static_cast<double>(f);
            }
            return static_cast<double>(peakIndex);
        };

        for (int b = 0; b < envelopeBands; ++b)
        {
            std::vector<double> envelope;
            envelope.reserve(static_cast<size_t>(frameCount));
            for (const auto& energies : bandEnergies)
                envelope.push_back(std::sqrt(energies[static_cast<size_t>(b)]));

            double peakValue = 0.0;
            int peakIndex = 0;
            for (int f = 0; f <= lastFull; ++f)
                if (envelope[static_cast<size_t>(f)] > peakValue)
                {
                    peakValue = envelope[static_cast<size_t>(f)];
                    peakIndex = f;
                }

            const bool hasContent = loudestBand > 1e-12 && bandTotals[static_cast<size_t>(b)] > loudestBand * 1e-3;
            double attack = 0.0;
            if (hasContent && peakValue > 1e-9)
            {
                const double first = crossing(envelope, peakIndex, 0.1 * peakValue);
                const double last = crossing(envelope, peakIndex, 0.9 * peakValue);
                attack = std::max(0.0, last - first) * secondsPerFrame;
            }

            double decay = 0.0;
            if (hasContent && peakValue > 1e-9 && peakIndex < lastFull)
            {
                const double endValue = std::max(1e-9, envelope[static_cast<size_t>(lastFull)]);
                const double dropDb = 20.0 * std::log10(peakValue / endValue);
                const double seconds = static_cast<double>(lastFull - peakIndex) * secondsPerFrame;
                if (seconds > 1e-4 && dropDb > 0.0) decay = dropDb / seconds;
            }

            double total = 0.0, early = 0.0;
            for (int f = 0; f < frameCount; ++f)
            {
                const double value = bandEnergies[static_cast<size_t>(f)][static_cast<size_t>(b)];
                total += value;
                if (static_cast<double>(f) <= earlyFrames) early += value;
            }

            out.values[static_cast<size_t>(64 + b * 3)] = clamp01((std::log10(std::max(1e-4, attack)) + 4.0) / 4.0);
            out.values[static_cast<size_t>(64 + b * 3 + 1)] = clamp01(decay / 500.0);
            out.values[static_cast<size_t>(64 + b * 3 + 2)] = total > 1e-12 ? clamp01(early / total) : 0.0f;
        }
    }

    // 76: share of energy in spectral peaks (a tone concentrates it, noise spreads it out).
    // 77: mean frame-to-frame change of the normalised spectrum, over frames that carry the sound.
    {
        double peakShare = 0.0;
        double flux = 0.0;
        int shareFrames = 0, fluxPairs = 0;

        for (int frame = 0; frame < frameCount; ++frame)
        {
            if (cancel && frame % 32 == 0 && cancel()) return {{}, "Cancelled"};
            const auto* band = frameAt(frame);
            if (!keep[static_cast<size_t>(frame)]) continue;
            const double sum = frameSums[(size_t)frame];
            double peaks = 0.0;
            const double threshold = sum / bandBins * 2.0;
            for (int i = 1; i + 1 < bandBins; ++i)
            {
                const double magnitude = band[static_cast<size_t>(i)];
                if (magnitude > threshold && magnitude >= band[static_cast<size_t>(i - 1)]
                    && magnitude >= band[static_cast<size_t>(i + 1)])
                    peaks += magnitude;
            }
            peakShare += sum > 1e-12 ? peaks / sum : 0.0;
            ++shareFrames;

            if (frame > 0 && keep[static_cast<size_t>(frame - 1)])
            {
                const auto* previous = frameAt(frame - 1);
                const double normPrevious = frameSums[(size_t)frame - 1];
                double difference = 0.0;
                for (int i = 0; i < bandBins; ++i)
                {
                    difference += std::abs(static_cast<double>(band[static_cast<size_t>(i)])
                                            - previous[static_cast<size_t>(i)]);
                }
                if (normPrevious > 1e-12)
                {
                    flux += std::min(2.0, difference / normPrevious);
                    ++fluxPairs;
                }
            }
        }
        out.values[76] = clamp01(shareFrames > 0 ? peakShare / shareFrames : 0.0);
        out.values[77] = clamp01(fluxPairs > 0 ? 2.0 * flux / fluxPairs : 0.0);
    }

    // 78..81: onset density, envelope periodicity, mean onset strength, low-band periodicity.
    {
        std::vector<double> logEnergy(static_cast<size_t>(frameCount), 0.0);
        for (int f = 0; f < frameCount; ++f) logEnergy[static_cast<size_t>(f)] = std::log(frameEnergy[static_cast<size_t>(f)] + 1e-9);
        std::vector<double> delta(static_cast<size_t>(frameCount), 0.0);
        for (int f = 1; f < frameCount; ++f)
            delta[static_cast<size_t>(f)] = std::max(0.0, logEnergy[static_cast<size_t>(f)] - logEnergy[static_cast<size_t>(f - 1)]);

        std::vector<double> interior(delta.begin() + 1, delta.end());
        const double average = mean(interior);
        const double deviation = standardDeviation(interior);
        const double threshold = std::max(0.2, average + 1.5 * deviation);
        int onsets = 0;
        double strength = 0.0;
        for (int f = 1; f < frameCount; ++f)
        {
            const double value = delta[static_cast<size_t>(f)];
            strength += value;
            const double next = f + 1 < frameCount ? delta[static_cast<size_t>(f + 1)] : 0.0;
            const double previous = delta[static_cast<size_t>(f - 1)];
            if (value >= threshold && value >= previous && value >= next) ++onsets;
        }

        const double duration = static_cast<double>(analysisSamples) / analysisRate;
        out.values[78] = clamp01(duration > 0.0 ? onsets / duration / 10.0 : 0.0);
        // Periodicity of the onset strength, not of the envelope itself: a single decaying note has a
        // smooth envelope with a high autocorrelation at short lags, while a loop repeats its onsets.
        out.values[79] = clamp01(periodicity(delta, secondsPerFrame, 0.08, 1.0));
        out.values[80] = clamp01(frameCount > 1 ? strength / (frameCount - 1) / 3.0 : 0.0);

        std::vector<double> lowLog(static_cast<size_t>(frameCount), 0.0);
        for (int f = 0; f < frameCount; ++f) lowLog[static_cast<size_t>(f)] = std::log(std::sqrt(bandEnergies[static_cast<size_t>(f)][0]) + 1e-9);
        std::vector<double> lowDelta(static_cast<size_t>(frameCount), 0.0);
        for (int f = 1; f < frameCount; ++f)
            lowDelta[static_cast<size_t>(f)] = std::max(0.0, lowLog[static_cast<size_t>(f)] - lowLog[static_cast<size_t>(f - 1)]);
        out.values[81] = clamp01(periodicity(lowDelta, secondsPerFrame, 0.08, 1.0));
    }

    // 82..83: stereo width and channel correlation; mono sources get 0 and 1.
    {
        if (numChannels >= 2)
        {
            std::vector<double> left(static_cast<size_t>(numSamples));
            std::vector<double> right(static_cast<size_t>(numSamples));
            double side = 0.0, middle = 0.0;
            for (int i = 0; i < numSamples; ++i)
            {
                const double l = buffer.getSample(0, i);
                const double r = buffer.getSample(1, i);
                left[static_cast<size_t>(i)] = l;
                right[static_cast<size_t>(i)] = r;
                side += (l - r) * (l - r);
                middle += (l + r) * (l + r);
            }
            // side / (side + middle): 0 for mono, 0.5 for uncorrelated channels, 1 for anti-phase,
            // and no division by zero when the channels cancel.
            out.values[82] = side + middle > 1e-12 ? clamp01(side / (side + middle)) : 0.0f;
            out.values[83] = clamp01((pearson(left, right) + 1.0) / 2.0);
        }
        else
        {
            out.values[82] = 0.0f;
            out.values[83] = 1.0f;
        }
    }

    return out;
}

juce::StringArray FeatureExtractorV2::dimensionNames()
{
    juce::StringArray names {
        "attack", "decay", "crest", "temporal_centroid", "band_sub", "band_low", "band_mid",
        "band_high_mid", "band_high", "zcr", "flux", "pitch_clarity", "duration", "rms"
    };
    const char* shape[] = { "centroid", "spread", "skewness", "kurtosis", "rolloff85", "rolloff95",
                            "flatness", "entropy", "slope" };
    for (const char* name : shape) names.add(juce::String("spectral_") + name + "_mean");
    for (const char* name : shape) names.add(juce::String("spectral_") + name + "_std");
    for (double centre : contrastCentres)
        names.add("contrast_" + juce::String(static_cast<int>(centre)));
    for (int c = 1; c <= mfccCount; ++c) names.add("mfcc_" + juce::String(c) + "_mean");
    for (int c = 1; c <= mfccCount; ++c) names.add("mfcc_" + juce::String(c) + "_std");
    for (const char* band : { "low", "mid", "high", "air" })
    {
        names.add(juce::String("envelope_") + band + "_attack");
        names.add(juce::String("envelope_") + band + "_decay");
        names.add(juce::String("envelope_") + band + "_early");
    }
    names.add("harmonic_ratio");
    names.add("percussive_ratio");
    names.add("onset_density");
    names.add("envelope_periodicity");
    names.add("onset_strength");
    names.add("low_band_periodicity");
    names.add("stereo_width");
    names.add("stereo_correlation");
    return names;
}

} // namespace sonicator
