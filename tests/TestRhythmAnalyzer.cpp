#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>
#include "core/dsp/RhythmAnalyzer.h"
#include <juce_audio_formats/juce_audio_formats.h>
#include <cmath>
#include <iostream>
using namespace sonicator;
namespace {
constexpr double defaultRate = 44100.0;

juce::AudioBuffer<float> makeBuffer(double seconds, double sampleRate, int channels = 1)
{
    juce::AudioBuffer<float> buffer(channels, (int) std::llround(seconds * sampleRate));
    buffer.clear();
    return buffer;
}

void addClick(juce::AudioBuffer<float>& buffer, double sampleRate, double time,
              double amplitude = 0.8, double decay = 0.03, double frequency = 1200.0)
{
    const int start = (int) std::llround(time * sampleRate);
    const int length = (int) std::llround(std::min(2.5, decay * 8.0) * sampleRate);
    for (int i = 0; i < length && start + i < buffer.getNumSamples(); ++i)
    {
        const double t = (double) i / sampleRate;
        const double value = amplitude * std::exp(-t / decay)
                             * std::sin(2.0 * juce::MathConstants<double>::pi * frequency * t);
        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
            buffer.addSample(channel, start + i, (float) value);
    }
}

juce::AudioBuffer<float> clickTrack(double bpm, double seconds, double sampleRate,
                                    double offset = 0.05, double amplitude = 0.8)
{
    auto buffer = makeBuffer(seconds, sampleRate);
    const double interval = 60.0 / bpm;
    for (double time = offset; time < seconds; time += interval)
        addClick(buffer, sampleRate, time, amplitude);
    return buffer;
}

juce::File writeWav(const juce::AudioBuffer<float>& buffer, double sampleRate)
{
    const auto file = juce::File::createTempFile(".wav");
    juce::WavAudioFormat wav;
    std::unique_ptr<juce::FileOutputStream> stream(file.createOutputStream());
    if (stream == nullptr) return {};
    auto* writer = wav.createWriterFor(stream.get(), sampleRate,
                                      (unsigned) buffer.getNumChannels(), 16, {}, 0);
    if (writer == nullptr) return {};
    stream.release();
    writer->writeFromAudioSampleBuffer(buffer, 0, buffer.getNumSamples());
    delete writer;
    return file;
}

juce::AudioBuffer<float> tone(double seconds, double sampleRate, double frequency,
                              double amplitude, double fadeIn = 0.0)
{
    auto buffer = makeBuffer(seconds, sampleRate);
    for (int i = 0; i < buffer.getNumSamples(); ++i)
    {
        const double t = (double) i / sampleRate;
        double envelope = 1.0;
        if (fadeIn > 0 && t < fadeIn) envelope = t / fadeIn;
        const double value = amplitude * envelope
                             * std::sin(2.0 * juce::MathConstants<double>::pi * frequency * t);
        buffer.setSample(0, i, (float) value);
    }
    return buffer;
}
} // namespace

TEST_CASE("Silence is undetermined, not a one-shot", "[rhythm]")
{
    auto buffer = makeBuffer(2.0, defaultRate);
    const auto result = RhythmAnalyzer::analyze(buffer, defaultRate);
    REQUIRE(result.error.isEmpty());
    REQUIRE(result.kind == RhythmKind::Undetermined);
    REQUIRE(result.tempo == RhythmTempo::Unknown);
    REQUIRE_FALSE(result.bpm > 0);
}

TEST_CASE("A sustained tone is neither a one-shot nor a loop", "[rhythm]")
{
    const auto buffer = tone(2.0, defaultRate, 220.0, 0.3, 0.25);
    const auto result = RhythmAnalyzer::analyze(buffer, defaultRate);
    REQUIRE(result.kind == RhythmKind::Undetermined);
    REQUIRE(result.tempo == RhythmTempo::Unknown);
}

TEST_CASE("A single hit is a one-shot", "[rhythm]")
{
    auto buffer = makeBuffer(2.0, defaultRate);
    addClick(buffer, defaultRate, 0.2);
    const auto result = RhythmAnalyzer::analyze(buffer, defaultRate);
    REQUIRE(result.kind == RhythmKind::OneShot);
    REQUIRE(result.tempo == RhythmTempo::Unknown);
    REQUIRE(result.kindConfidence > 0.5);
}

TEST_CASE("A hit with a long reverb tail stays a one-shot", "[rhythm]")
{
    auto buffer = makeBuffer(2.6, defaultRate);
    addClick(buffer, defaultRate, 0.1, 0.8, 0.35);
    const auto result = RhythmAnalyzer::analyze(buffer, defaultRate);
    INFO("explanation: " << result.explanation << " onsets=" << result.onsetCount
                         << " active=" << result.activeSeconds);
    REQUIRE(result.kind == RhythmKind::OneShot);
}

TEST_CASE("A four-on-the-floor loop yields its tempo", "[rhythm]")
{
    const auto buffer = clickTrack(120.0, 5.0, defaultRate);
    const auto result = RhythmAnalyzer::analyze(buffer, defaultRate);
    REQUIRE(result.kind == RhythmKind::RhythmicLoop);
    REQUIRE(result.tempo == RhythmTempo::Determined);
    REQUIRE(result.bpm == Catch::Approx(120.0).epsilon(0.01));
    REQUIRE(result.bpmConfidence > 0.4);
}

TEST_CASE("Tempi across the working range are detected", "[rhythm]")
{
    for (double bpm : { 90.0, 128.0, 140.0, 174.0 })
    {
        INFO("bpm " << bpm);
        const auto buffer = clickTrack(bpm, 6.0, defaultRate);
        const auto result = RhythmAnalyzer::analyze(buffer, defaultRate);
        REQUIRE(result.kind == RhythmKind::RhythmicLoop);
        REQUIRE(result.tempo == RhythmTempo::Determined);
        REQUIRE(result.bpm == Catch::Approx(bpm).epsilon(0.01));
    }
}

TEST_CASE("An accented bar does not halve the tempo", "[rhythm]")
{
    auto buffer = makeBuffer(6.0, defaultRate);
    const double interval = 60.0 / 120.0;
    int beat = 0;
    for (double time = 0.05; time < 6.0; time += interval, ++beat)
        addClick(buffer, defaultRate, time, beat % 4 == 0 ? 0.9 : 0.35);
    const auto result = RhythmAnalyzer::analyze(buffer, defaultRate);
    REQUIRE(result.kind == RhythmKind::RhythmicLoop);
    REQUIRE(result.tempo == RhythmTempo::Determined);
    REQUIRE(result.bpm == Catch::Approx(120.0).epsilon(0.01));
}

TEST_CASE("Eighth-note hats report the slower of an out-of-range double", "[rhythm]")
{
    auto buffer = makeBuffer(5.0, defaultRate);
    const double interval = 60.0 / 130.0 / 2.0;
    for (double time = 0.05; time < 5.0; time += interval)
        addClick(buffer, defaultRate, time, 0.6);
    const auto result = RhythmAnalyzer::analyze(buffer, defaultRate);
    REQUIRE(result.kind == RhythmKind::RhythmicLoop);
    REQUIRE(result.bpm == Catch::Approx(130.0).epsilon(0.01));
}

TEST_CASE("Anti-phase stereo keeps its rhythm", "[rhythm]")
{
    const auto mono = clickTrack(120.0, 5.0, defaultRate);
    juce::AudioBuffer<float> stereo(2, mono.getNumSamples());
    stereo.copyFrom(0, 0, mono, 0, 0, mono.getNumSamples());
    stereo.copyFrom(1, 0, mono, 0, 0, mono.getNumSamples());
    stereo.applyGain(1, 0, mono.getNumSamples(), -1.0f);
    const auto result = RhythmAnalyzer::analyze(stereo, defaultRate);
    REQUIRE(result.kind == RhythmKind::RhythmicLoop);
    REQUIRE(result.bpm == Catch::Approx(120.0).epsilon(0.01));
}

TEST_CASE("Leading silence does not break the tempo", "[rhythm]")
{
    const auto buffer = clickTrack(100.0, 6.0, defaultRate, 1.5);
    const auto result = RhythmAnalyzer::analyze(buffer, defaultRate);
    REQUIRE(result.kind == RhythmKind::RhythmicLoop);
    REQUIRE(result.bpm == Catch::Approx(100.0).epsilon(0.01));
}

TEST_CASE("Quiet material is still analysed", "[rhythm]")
{
    const auto buffer = clickTrack(120.0, 5.0, defaultRate, 0.05, 0.02);
    const auto result = RhythmAnalyzer::analyze(buffer, defaultRate);
    REQUIRE(result.kind == RhythmKind::RhythmicLoop);
    REQUIRE(result.bpm == Catch::Approx(120.0).epsilon(0.01));
}

TEST_CASE("Two isolated hits are not a loop", "[rhythm]")
{
    auto buffer = makeBuffer(1.2, defaultRate);
    addClick(buffer, defaultRate, 0.1);
    addClick(buffer, defaultRate, 0.6);
    const auto result = RhythmAnalyzer::analyze(buffer, defaultRate);
    REQUIRE(result.kind != RhythmKind::RhythmicLoop);
    REQUIRE(result.tempo == RhythmTempo::Unknown);
}

TEST_CASE("A very short file is undetermined", "[rhythm]")
{
    auto buffer = makeBuffer(0.05, defaultRate);
    addClick(buffer, defaultRate, 0.0);
    const auto result = RhythmAnalyzer::analyze(buffer, defaultRate);
    REQUIRE(result.kind == RhythmKind::Undetermined);
    REQUIRE(result.tempo == RhythmTempo::Unknown);
}

TEST_CASE("White noise is not a loop", "[rhythm]")
{
    auto buffer = makeBuffer(3.0, defaultRate);
    uint32_t state = 12345u;
    for (int i = 0; i < buffer.getNumSamples(); ++i)
    {
        state = state * 1664525u + 1013904223u;
        const float value = ((float) (state >> 8) / 8388608.0f - 1.0f) * 0.2f;
        buffer.setSample(0, i, value);
    }
    const auto result = RhythmAnalyzer::analyze(buffer, defaultRate);
    REQUIRE(result.kind != RhythmKind::RhythmicLoop);
    REQUIRE(result.tempo == RhythmTempo::Unknown);
}

TEST_CASE("The same loop at different rates gives the same tempo", "[rhythm]")
{
    for (double rate : { 22050.0, 48000.0 })
    {
        INFO("rate " << rate);
        const auto buffer = clickTrack(128.0, 5.0, rate);
        const auto result = RhythmAnalyzer::analyze(buffer, rate);
        REQUIRE(result.kind == RhythmKind::RhythmicLoop);
        REQUIRE(result.bpm == Catch::Approx(128.0).epsilon(0.01));
    }
}

TEST_CASE("A loop is read from a WAV file", "[rhythm]")
{
    const auto buffer = clickTrack(120.0, 4.0, defaultRate);
    const auto file = writeWav(buffer, defaultRate);
    REQUIRE(file != juce::File());
    const auto result = RhythmAnalyzer::analyzeFile(file);
    file.deleteFile();
    REQUIRE(result.error.isEmpty());
    REQUIRE(result.kind == RhythmKind::RhythmicLoop);
    REQUIRE(result.bpm == Catch::Approx(120.0).epsilon(0.01));
}

TEST_CASE("A non-audio file reports an error, not a tempo", "[rhythm]")
{
    const auto file = juce::File::createTempFile(".wav");
    file.replaceWithText("this is not audio");
    const auto result = RhythmAnalyzer::analyzeFile(file);
    file.deleteFile();
    REQUIRE(result.error.isNotEmpty());
    REQUIRE_FALSE(result.bpm > 0);
}

TEST_CASE("Rhythm analysis timing on this machine", "[.][rhythm][bench]")
{
    for (double seconds : { 1.0, 5.0, 30.0, 60.0 })
    {
        const auto buffer = clickTrack(128.0, seconds, defaultRate);
        const auto start = juce::Time::getMillisecondCounterHiRes();
        const auto result = RhythmAnalyzer::analyze(buffer, defaultRate);
        const auto elapsed = juce::Time::getMillisecondCounterHiRes() - start;
        std::cout << "audio_seconds=" << seconds << " analysis_ms=" << elapsed
                  << " bpm=" << result.bpm << " kind=" << (int) result.kind
                  << " onsets=" << result.onsetCount << std::endl;
        if (seconds >= 5.0) REQUIRE(result.kind == RhythmKind::RhythmicLoop);
    }
}

TEST_CASE("The file reader honours the decoded-memory cap", "[rhythm]")
{
    const auto buffer = clickTrack(120.0, 4.0, defaultRate);
    const auto file = writeWav(buffer, defaultRate);
    REQUIRE(file != juce::File());
    RhythmOptions options;
    options.maxDecodedBytes = (int64_t) (defaultRate * 4.0 * 2.0); // two mono seconds
    const auto result = RhythmAnalyzer::analyzeFile(file, options);
    file.deleteFile();
    REQUIRE(result.error.isEmpty());
    REQUIRE(result.durationSeconds == Catch::Approx(2.0).margin(0.01));
    REQUIRE(result.explanation.contains("first 2 s analysed"));
}

TEST_CASE("An out-of-range double is folded into the library range", "[rhythm]")
{
    // Eighth notes at 120 BPM: the onset grid itself is 240 BPM, which no sample library uses as
    // the headline tempo. The reported value must be the conventional octave.
    const auto buffer = clickTrack(240.0, 4.0, defaultRate);
    const auto result = RhythmAnalyzer::analyze(buffer, defaultRate);
    REQUIRE(result.kind == RhythmKind::RhythmicLoop);
    REQUIRE(result.tempo == RhythmTempo::Determined);
    REQUIRE(result.bpm == Catch::Approx(120.0).epsilon(0.01));
}

TEST_CASE("Rhythm shares only matching raw spectra including silent gaps and partial tails", "[rhythm][smart]")
{
    std::optional<AcousticSpectrum> shared;
    for (int length : {511, 2048, 3071, 3072, 44117})
    {
        CAPTURE(length);
        juce::AudioBuffer<float> data(2, length);
        data.clear();
        for (int i = 0; i < length; ++i)
        {
            if (i > 1200 && i < length - 1200) continue;
            const float value = 0.4f * std::sin(i * (i < 1200 ? 0.07f : 0.21f));
            data.setSample(0, i, value);
            if (i >= 1200) data.setSample(1, i, -value);
        }
        const auto rhythm = RhythmAnalyzer::analyze(data, defaultRate, {}, {}, &shared);
        REQUIRE(rhythm.error.isEmpty());
        REQUIRE(shared.has_value());
        const auto reference = AcousticFeatures::extract(data, defaultRate);
        const auto reused = AcousticFeatures::extract(data, defaultRate, &*shared);
        CHECK(reused.subBandEnergy == reference.subBandEnergy);
        CHECK(reused.spectralFlux == reference.spectralFlux);
        if (length == 44117) CHECK(rhythm.onsetCount >= 2);
    }
    const auto otherRate = clickTrack(120, 4, 48000);
    const auto result = RhythmAnalyzer::analyze(otherRate, 48000, {}, {}, &shared);
    CHECK(result.error.isEmpty());
    CHECK_FALSE(shared.has_value());
}

TEST_CASE("A cancelled rhythm pass never exposes partial acoustic features", "[rhythm][smart]")
{
    const auto signal = clickTrack(120, 2, defaultRate);
    std::optional<AcousticSpectrum> shared;
    int calls = 0;
    const auto result = RhythmAnalyzer::analyze(signal, defaultRate, {}, [&] { return ++calls == 5; }, &shared);
    CHECK(result.error == "Cancelled");
    CHECK_FALSE(shared.has_value());
}

TEST_CASE("Mono flux matches the power average of identical channels", "[rhythm][flux]")
{
    for (double rate : {22050.0, 44100.0, 48000.0, 96000.0})
    {
        const auto mono = clickTrack(123.0, 4.5, rate, 0.21, 0.37);
        const auto reference = RhythmAnalyzer::analyze(mono, rate);
        REQUIRE(reference.onsetCount >= 6);
        REQUIRE(reference.gridStrength > 0.0);
        for (int channels : {2, 3})
        {
            CAPTURE(rate, channels);
            juce::AudioBuffer<float> copies(channels, mono.getNumSamples());
            for (int ch = 0; ch < channels; ++ch)
                copies.copyFrom(ch, 0, mono, 0, 0, mono.getNumSamples());
            const auto result = RhythmAnalyzer::analyze(copies, rate);
            CHECK(result.onsetCount == reference.onsetCount);
            CHECK(result.kind == reference.kind);
            CHECK(result.tempo == reference.tempo);
            CHECK(result.bpm == reference.bpm);
            CHECK(result.alternatives == reference.alternatives);
            CHECK(result.gridStrength == reference.gridStrength);
            CHECK(result.gridCoverage == reference.gridCoverage);
            CHECK(result.gridFill == reference.gridFill);
        }
    }
}
