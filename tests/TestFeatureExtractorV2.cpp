#include "core/dsp/AnalysisMagnitude.h"
#include <juce_cryptography/juce_cryptography.h>
#include <cstdio>
#include "core/dsp/FeatureExtractorV2.h"
#include <juce_dsp/juce_dsp.h>
#include "core/ml/AdaptiveClassifier.h"
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <cmath>
#include <limits>
#include <set>
#include <random>

using namespace sonicator;

namespace
{
juce::AudioBuffer<float> makeSine(double sampleRate, double frequency, double seconds, float gain = 0.5f)
{
    const int samples = static_cast<int>(sampleRate * seconds);
    juce::AudioBuffer<float> buffer(1, samples);
    buffer.clear();
    for (int i = 0; i < samples; ++i)
        buffer.setSample(0, i, gain * std::sin(static_cast<float>(2.0 * juce::MathConstants<double>::pi * frequency
                                                                  * static_cast<double>(i) / sampleRate)));
    return buffer;
}

juce::AudioBuffer<float> makeNoise(double sampleRate, double seconds, float gain = 0.3f)
{
    const int samples = static_cast<int>(sampleRate * seconds);
    juce::AudioBuffer<float> buffer(1, samples);
    std::mt19937 rng(1234);
    std::uniform_real_distribution<float> dist(-1.0f, 1.0f);
    for (int i = 0; i < samples; ++i)
        buffer.setSample(0, i, gain * dist(rng));
    return buffer;
}

juce::AudioBuffer<float> makeSweep(double sampleRate, double seconds, double fromHz, double toHz)
{
    const int samples = static_cast<int>(sampleRate * seconds);
    juce::AudioBuffer<float> buffer(1, samples);
    double phase = 0.0;
    for (int i = 0; i < samples; ++i)
    {
        const double t = static_cast<double>(i) / static_cast<double>(samples);
        const double frequency = fromHz + (toHz - fromHz) * t;
        phase += 2.0 * juce::MathConstants<double>::pi * frequency / sampleRate;
        buffer.setSample(0, i, 0.5f * std::sin(static_cast<float>(phase)));
    }
    return buffer;
}

juce::AudioBuffer<float> makeDecayingNote(double sampleRate, double seconds, double frequency)
{
    const int samples = static_cast<int>(sampleRate * seconds);
    juce::AudioBuffer<float> buffer(1, samples);
    for (int i = 0; i < samples; ++i)
    {
        const double t = static_cast<double>(i) / sampleRate;
        const double envelope = std::exp(-t * 6.0);
        buffer.setSample(0, i, static_cast<float>(0.5 * envelope
            * std::sin(2.0 * juce::MathConstants<double>::pi * frequency * t)));
    }
    return buffer;
}

juce::AudioBuffer<float> makeHat(double sampleRate, double fromHz, double toHz, double seconds)
{
    // Noise through a state-variable band-pass, so the energy sits between fromHz and toHz.
    const int samples = static_cast<int>(sampleRate * seconds);
    juce::AudioBuffer<float> buffer(1, samples);
    std::mt19937 rng(99);
    std::normal_distribution<double> dist(0.0, 1.0);
    const double centre = std::sqrt(fromHz * toHz);
    const double q = std::max(0.7, centre / std::max(1.0, toHz - fromHz));
    const double omega = 2.0 * juce::MathConstants<double>::pi * centre / sampleRate;
    const double damp = 1.0 / q;
    double low = 0.0, band = 0.0, peak = 0.0;
    for (int i = 0; i < samples; ++i)
    {
        const double high = dist(rng) - low - damp * band;
        band += omega * high;
        low += omega * band;
        buffer.setSample(0, i, static_cast<float>(band));
        peak = std::max(peak, std::abs(band));
    }
    if (peak > 0.0) buffer.applyGain(static_cast<float>(0.5 / peak));
    return buffer;
}

juce::AudioBuffer<float> makePulseTrain(double sampleRate, double rateHz, double seconds, double toneHz)
{
    const int samples = static_cast<int>(sampleRate * seconds);
    const int period = static_cast<int>(sampleRate / rateHz);
    const int pulse = static_cast<int>(sampleRate * 0.025);
    juce::AudioBuffer<float> buffer(1, samples);
    buffer.clear();
    for (int i = 0; i < samples; ++i)
    {
        const int phase = i % period;
        if (phase < pulse)
        {
            const float env = std::sin(static_cast<float>(juce::MathConstants<double>::pi) * static_cast<float>(phase)
                                       / static_cast<float>(pulse));
            buffer.setSample(0, i, 0.5f * env
                                       * std::sin(static_cast<float>(2.0 * juce::MathConstants<double>::pi * toneHz
                                                                     * static_cast<double>(i) / sampleRate)));
        }
    }
    return buffer;
}
} // namespace

TEST_CASE("Analysis checkpoints never alter or publish partial feature vectors", "[features][analysis-load]")
{
    const auto audio = makeSine(48000, 440.0, 2.0);
    const auto reference = FeatureExtractorV2::extract(audio, 48000);
    int checks = 0;
    const auto paced = FeatureExtractorV2::extract(audio, 48000, [&] { ++checks; return false; });
    REQUIRE(reference.ok());
    REQUIRE(checks > 4);
    CHECK(paced.values == reference.values);
    CHECK(paced.inBandShare == reference.inBandShare);
    const int last = checks;
    for (int stop : {1, last / 2, last})
    {
        checks = 0;
        const auto result = FeatureExtractorV2::extract(audio, 48000, [&] { return ++checks == stop; });
        CHECK_FALSE(result.ok());
        CHECK(result.error == "Cancelled");
        CHECK(result.values.empty());
    }
}

TEST_CASE("FeatureExtractorV2 layout is fixed and declared", "[dsp][features]")
{
    REQUIRE(FeatureExtractorV2::dimensions() == 84);
    REQUIRE(FeatureExtractorV2::dimensionNames().size() == 84);
    REQUIRE(FeatureExtractorV2::dimensionNames()[0] == "attack");
    REQUIRE(FeatureExtractorV2::dimensionNames()[83] == "stereo_correlation");
}

TEST_CASE("FeatureExtractorV2 keeps the schema-1 block below 7 kHz", "[dsp][features]")
{
    const auto buffer = makeSine(44100.0, 1000.0, 0.5);
    const auto vector = FeatureExtractorV2::extract(buffer, 44100.0);
    REQUIRE(vector.ok());
    REQUIRE(vector.values.size() == static_cast<size_t>(FeatureExtractorV2::dimensions()));

    const auto legacy = AdaptiveClassifier::extractFeatures(buffer, 44100.0);
    REQUIRE(legacy.size() == 14);
    for (int i = 0; i < 13; ++i)
        REQUIRE(vector.values[static_cast<size_t>(i)]
                == Catch::Approx(legacy[static_cast<size_t>(i)]).margin(0.02));

    for (float value : vector.values)
        REQUIRE((value >= 0.0f && value <= 1.0f));
}

TEST_CASE("FeatureExtractorV2 separates bright noise from a low sine", "[dsp][features]")
{
    const auto sine = FeatureExtractorV2::extract(makeSine(44100.0, 200.0, 0.5), 44100.0);
    const auto noisy = FeatureExtractorV2::extract(makeNoise(44100.0, 0.5), 44100.0);
    REQUIRE(sine.values[14] < 0.2f);                          // centroid, mean
    REQUIRE(noisy.values[14] > sine.values[14] + 0.2f);
    REQUIRE(noisy.values[20] > sine.values[20]);              // flatness, mean
    REQUIRE(std::abs(noisy.values[38] - 0.5f) < 0.2f);        // MFCC c1 near the neutral centre
    REQUIRE(std::abs(sine.values[38] - 0.5f) > 0.2f);
}

TEST_CASE("FeatureExtractorV2 contrast follows a rising spectrum", "[dsp][features]")
{
    const auto low = FeatureExtractorV2::extract(makeSine(44100.0, 100.0, 0.5), 44100.0);
    const auto high = FeatureExtractorV2::extract(makeSine(44100.0, 5000.0, 0.5), 44100.0);
    REQUIRE(high.values[37] > low.values[37]);
    REQUIRE(low.values[32] > high.values[32]);
}

TEST_CASE("FeatureExtractorV2 sees a pulse train as periodic onsets", "[dsp][features]")
{
    const auto pulses = FeatureExtractorV2::extract(makePulseTrain(44100.0, 4.0, 2.0, 1000.0), 44100.0);
    REQUIRE(pulses.values[78] > 0.25f); // onset density, 4 per second over a 10 per second scale
    REQUIRE(pulses.values[79] > 0.3f);  // envelope periodicity

    const auto pad = FeatureExtractorV2::extract(makeSine(44100.0, 440.0, 2.0), 44100.0);
    REQUIRE(pad.values[78] < 0.1f);
    REQUIRE(pad.values[79] < pulses.values[79]);
}

TEST_CASE("FeatureExtractorV2 keeps mono stereo features at their defaults", "[dsp][features]")
{
    const auto vector = FeatureExtractorV2::extract(makeSine(44100.0, 440.0, 0.5), 44100.0);
    REQUIRE(vector.values[82] == Catch::Approx(0.0f));
    REQUIRE(vector.values[83] == Catch::Approx(1.0f));
}

TEST_CASE("FeatureExtractorV2 separates a tonal pad from a noise burst by harmonic ratio", "[dsp][features]")
{
    const auto pad = FeatureExtractorV2::extract(makeSine(44100.0, 440.0, 1.0), 44100.0);
    const auto burst = FeatureExtractorV2::extract(makeNoise(44100.0, 1.0), 44100.0);
    REQUIRE(pad.values[76] > burst.values[76] + 0.2f);
    REQUIRE(burst.values[77] > pad.values[77] + 0.1f);
}

TEST_CASE("FeatureExtractorV2 is gain invariant within 12 dB", "[dsp][features]")
{
    const auto quiet = FeatureExtractorV2::extract(makeSine(44100.0, 440.0, 0.5, 0.1f), 44100.0);
    const auto loud = FeatureExtractorV2::extract(makeSine(44100.0, 440.0, 0.5, 0.4f), 44100.0);
    for (size_t i = 0; i < quiet.values.size(); ++i)
        if (i != 13) // the schema-1 RMS value is a level by definition
            REQUIRE(quiet.values[i] == Catch::Approx(loud.values[i]).margin(0.02));
}

TEST_CASE("FeatureExtractorV2 is sample-rate invariant inside the analysis band", "[dsp][features]")
{
    // A sweep passes through every band, so contrast and entropy are averages over the signal rather
    // than the leakage pattern of a single tone, which is what makes the comparison meaningful.
    const auto low = FeatureExtractorV2::extract(makeSweep(16000.0, 0.5, 100.0, 6000.0), 16000.0);
    const auto high = FeatureExtractorV2::extract(makeSweep(48000.0, 0.5, 100.0, 6000.0), 48000.0);
    // The definitions and the band agree; the residual comes from the analysis bin width (7.8 Hz at
    // 16 kHz, 21.5 Hz at 48 kHz) and the frame duration (32 ms against 11.6 ms). Skewness and
    // kurtosis of a narrow spectral peak (16, 17, 25, 26) are third and fourth moments of that peak
    // and follow the bin width, so they are left out and recorded as resolution-bound in the header.
    const std::set<int> resolutionBound { 16, 17, 25, 26 };
    double totalDifference = 0.0, worstDifference = 0.0;
    int compared = 0;
    for (size_t i = 0; i < low.values.size(); ++i)
    {
        if (i == 13 || resolutionBound.count(static_cast<int>(i)) > 0) continue;
        const double difference = std::abs(static_cast<double>(low.values[i]) - static_cast<double>(high.values[i]));
        CAPTURE(i, FeatureExtractorV2::dimensionNames()[static_cast<int>(i)], difference);
        totalDifference += difference;
        worstDifference = std::max(worstDifference, difference);
        ++compared;
    }
    // A mean bound rather than a per-dimension one: the sweep crosses each band in turn, so a band
    // contrast measured on a moving narrowband peak can differ by 0.5 between rates even though the
    // vector as a whole describes the same sound.
    REQUIRE(compared > 70);
    REQUIRE(totalDifference / compared <= 0.06);
    REQUIRE(worstDifference < 1.0);
}

TEST_CASE("FeatureExtractorV2 reports a non-finite buffer instead of NaN", "[dsp][features]")
{
    auto buffer = makeSine(44100.0, 440.0, 0.1);
    buffer.setSample(0, 10, std::numeric_limits<float>::quiet_NaN());
    const auto vector = FeatureExtractorV2::extract(buffer, 44100.0);
    REQUIRE_FALSE(vector.ok());
    REQUIRE(vector.error.isNotEmpty());
}

TEST_CASE("FeatureExtractorV2 treats silence as a zero vector", "[dsp][features]")
{
    juce::AudioBuffer<float> silence(2, 4410);
    silence.clear();
    const auto vector = FeatureExtractorV2::extract(silence, 44100.0);
    REQUIRE(vector.ok());
    for (float value : vector.values) REQUIRE(value == 0.0f);
}

TEST_CASE("FeatureExtractorV2 separates a decaying note from a loop by onset periodicity", "[dsp][features]")
{
    const auto note = FeatureExtractorV2::extract(makeDecayingNote(44100.0, 2.0, 300.0), 44100.0);
    const auto loop = FeatureExtractorV2::extract(makePulseTrain(44100.0, 4.0, 2.0, 1000.0), 44100.0);
    REQUIRE(note.values[79] < 0.5f);
    REQUIRE(loop.values[79] > note.values[79] + 0.2f);
}

TEST_CASE("FeatureExtractorV2 ignores the length of the tail after a hit", "[dsp][features]")
{
    juce::AudioBuffer<float> hit(1, static_cast<int>(44100 * 0.3));
    {
        const auto source = FeatureExtractorV2::extract(makeDecayingNote(44100.0, 0.3, 200.0), 44100.0);
        REQUIRE(source.ok());
    }
    const auto shortHit = makeDecayingNote(44100.0, 0.3, 200.0);

    juce::AudioBuffer<float> padded(1, static_cast<int>(44100 * 3.0));
    padded.clear();
    padded.copyFrom(0, 0, shortHit, 0, 0, shortHit.getNumSamples());

    const auto a = FeatureExtractorV2::extract(shortHit, 44100.0);
    const auto b = FeatureExtractorV2::extract(padded, 44100.0);
    double total = 0.0;
    for (size_t i = 0; i < a.values.size(); ++i)
        if (i != 12 && i != 13) // duration and level are meant to differ
            total += std::abs(static_cast<double>(a.values[i]) - static_cast<double>(b.values[i]));
    REQUIRE(total / static_cast<double>(a.values.size()) < 0.02);
}

TEST_CASE("FeatureExtractorV2 reports the in-band share of the sound", "[dsp][features]")
{
    const auto hat = FeatureExtractorV2::extract(makeHat(44100.0, 5000.0, 7500.0, 0.5), 44100.0);
    REQUIRE(hat.inBandShare > 0.5f);
    REQUIRE(hat.values[14] > 0.5f); // bright: the centroid sits high

    const auto aboveBand = FeatureExtractorV2::extract(makeHat(44100.0, 9000.0, 15000.0, 0.5), 44100.0);
    REQUIRE(aboveBand.inBandShare < 0.2f);
}

TEST_CASE("FeatureExtractorV2 keeps anti-phase stereo wide and uncorrelated", "[dsp][features]")
{
    const auto mono = makeSine(44100.0, 440.0, 0.5);
    juce::AudioBuffer<float> antiPhase(2, mono.getNumSamples());
    antiPhase.copyFrom(0, 0, mono, 0, 0, mono.getNumSamples());
    juce::FloatVectorOperations::multiply(antiPhase.getWritePointer(1), mono.getReadPointer(0), -1.0f, mono.getNumSamples());

    const auto vector = FeatureExtractorV2::extract(antiPhase, 44100.0);
    REQUIRE(vector.values[82] == Catch::Approx(1.0f).margin(0.01));
    REQUIRE(vector.values[83] == Catch::Approx(0.0f).margin(0.02)); // perfectly negative correlation
}

TEST_CASE("FeatureExtractorV2 survives clips shorter than one analysis frame", "[dsp][features]")
{
    for (int samples : { 100, 882 })
    {
        juce::AudioBuffer<float> tiny(2, samples);
        for (int i = 0; i < samples; ++i)
            for (int ch = 0; ch < 2; ++ch)
                tiny.setSample(ch, i, 0.4f * std::sin(static_cast<float>(i) * 0.1f + static_cast<float>(ch)));
        const auto vector = FeatureExtractorV2::extract(tiny, 44100.0);
        REQUIRE(vector.ok());
        REQUIRE(vector.values.size() == 84);
        for (float value : vector.values) REQUIRE((value >= 0.0f && value <= 1.0f));
    }
}

TEST_CASE("FeatureExtractorV2 is deterministic", "[dsp][features]")
{
    const auto buffer = makeHat(44100.0, 2000.0, 6000.0, 0.5);
    const auto first = FeatureExtractorV2::extract(buffer, 44100.0);
    const auto second = FeatureExtractorV2::extract(buffer, 44100.0);
    REQUIRE(first.values == second.values);
    REQUIRE(first.inBandShare == second.inBandShare);
}

TEST_CASE("Measure and fingerprint all 84 dimensions on long and short inputs", "[.][feature-speed]")
{
    for (double rate : { 16000.0, 44100.0, 96000.0 })
        for (const int seconds : {1, 12})
        {
            juce::AudioBuffer<float> data(2, (int)rate * seconds);
            juce::Random random(1234);
            for (int ch = 0; ch < 2; ++ch)
                for (int i = 0; i < data.getNumSamples(); ++i)
                    data.setSample(ch, i, 0.3f * random.nextFloat() + 0.4f * std::sin(i * (ch ? 0.012f : 0.07f)));
            const auto begin = juce::Time::getMillisecondCounterHiRes();
            juce::String key;
            for (int repeat = 0; repeat < 3; ++repeat)
            {
                const auto vector = FeatureExtractorV2::extract(data, rate);
                REQUIRE(vector.ok());
                const auto digest = juce::SHA256(vector.values.data(), vector.values.size() * sizeof(float)).toHexString();
                if (repeat) REQUIRE(digest == key);
                key = digest;
            }
            std::printf("%.0f Hz %ds %.2f ms %s\n", rate, seconds,
                        (juce::Time::getMillisecondCounterHiRes() - begin) / 3.0, key.toRawUTF8());
        }
}

TEST_CASE("Spectral analysis isolates successive files and partial frames", "[dsp][features]")
{
    juce::AudioBuffer<float> signal(1, 8193);
    signal.clear();
    signal.setSample(0, 257, 0.75f);
    signal.setSample(0, 8192, -0.5f);
    const auto first = FeatureExtractorV2::extract(signal, 16000);
    REQUIRE(first.ok());
    REQUIRE(first.values.size() == 84);
    REQUIRE(FeatureExtractorV2::extract(makeNoise(96000, 0.1), 96000).ok());
    const auto again = FeatureExtractorV2::extract(signal, 16000);
    REQUIRE(again.ok());
    CHECK(again.values == first.values);
    CHECK(again.inBandShare == first.inBandShare);
}

TEST_CASE("Shared FFT frames preserve schema-1 flux at hop and tail boundaries", "[dsp][features]")
{
    for (const int samples : {1, 511, 2047, 2048, 2049, 3071, 3072, 3073, 4096, 5071})
    {
        CAPTURE(samples);
        juce::AudioBuffer<float> data(2, samples);
        for (int i = 0; i < samples; ++i)
        {
            const float value = 0.6f * std::sin(i * (i < 2048 ? 0.03f : 0.72f));
            data.setSample(0, i, value);
            data.setSample(1, i, -value);
        }
        // Unit peak makes the standalone and shared analysis inputs identical.
        data.setSample(0, 0, 1.0f);
        data.setSample(1, 0, -1.0f);
        const auto reference = AdaptiveClassifier::extractFeatures(data, 44100);
        const auto shared = FeatureExtractorV2::extract(data, 44100);
        REQUIRE(reference.size() == 14);
        REQUIRE(shared.ok());
        REQUIRE(shared.values.size() == 84);
        CHECK(shared.values[10] == reference[10]);
        if (samples < 3072) CHECK(reference[10] == 0.0f);
        else CHECK(reference[10] > 0.0f);
    }
}

TEST_CASE("Offline magnitudes agree with the JUCE transform in every non-negative bin", "[features][magnitudes]")
{
    std::mt19937 rng(217);
    std::uniform_real_distribution<float> sample(-1, 1);
    for (int order : {10, 11, 12, 13})
    {
        juce::dsp::FFT fft(order);
        const int n = 1 << order;
        for (int run = 0; run < 40; ++run)
        {
            std::vector<float> input(2*n);
            for (int i = 0; i < n; ++i)
                input[i] = run == 0 ? 0.0f : run == 1 ? 1.0f : run == 2 ? (i & 1 ? 1.0f : -1.0f)
                         : run == 3 ? (i == 513 ? 1.0f : 0.0f) : std::ldexp(sample(rng), run - 28);
            auto reference = input;
            fft.performFrequencyOnlyForwardTransform(reference.data(), true);
            analysisMagnitudes(fft, input.data());
            CAPTURE(order, run);
            REQUIRE(std::equal(input.begin(), input.begin() + n/2 + 1, reference.begin()));
        }
    }
}
