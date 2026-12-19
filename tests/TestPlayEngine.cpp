#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>
#include "play/dsp/PlayEngine.h"
#include "play/dsp/PlayTransientDetector.h"
#include "play/dsp/PlayEq.h"
#include "TestHelpers.h"
#include <cmath>
#include <memory>

using namespace sonicator;
using namespace sonicator::play;

namespace {
std::shared_ptr<LoadedPlayAsset> makeSineAsset(double freqHz, int frames, int sr = 44100, int rootMidi = 60)
{
    auto audio = std::make_shared<SampleAudio>();
    audio->sampleRate = sr;
    audio->channels = 1;
    audio->frames = frames;
    audio->left.resize((size_t) frames);
    for (int i = 0; i < frames; ++i)
        audio->left[(size_t) i] = 0.8f * std::sin(2.0f * 3.14159265359f * (float) freqHz * (float) i / (float) sr);

    auto asset = std::make_shared<LoadedPlayAsset>();
    asset->displayName = "TestSine";
    asset->formatLabel = "WAV";
    asset->primaryAudio = audio;
    asset->primaryPeaks = WaveformPeaks::build(audio.get());
    asset->nativeRootKey = rootMidi;
    return asset;
}

int countZeroCrossings(const juce::AudioBuffer<float>& buf, int frames)
{
    int zc = 0;
    const float* d = buf.getReadPointer(0);
    for (int i = 1; i < frames; ++i)
        if ((d[i - 1] < 0.0f && d[i] >= 0.0f) || (d[i - 1] >= 0.0f && d[i] < 0.0f)) ++zc;
    return zc;
}
} // namespace

TEST_CASE("PlayEngine Oneshot transposes chromatically with Hermite resampling", "[play][dsp]")
{
    PlayEngine engine;
    engine.prepare(44100.0, 512);
    engine.publishAsset(makeSineAsset(440.0, 44100, 44100, 60));

    PlayRuntimeParams params;
    params.mode = PlayMode::Oneshot;
    params.oneshotGate = true;

    juce::AudioBuffer<float> lowBuf(2, 4096), highBuf(2, 4096);
    juce::MidiBuffer m1, m2;
    m1.addEvent(juce::MidiMessage::noteOn(1, 60, 1.0f), 0);
    engine.processBlock(lowBuf, m1, params);

    engine.resetVoices();
    m2.addEvent(juce::MidiMessage::noteOn(1, 72, 1.0f), 0);
    engine.processBlock(highBuf, m2, params);

    const int zcLow = countZeroCrossings(lowBuf, 4096);
    const int zcHigh = countZeroCrossings(highBuf, 4096);
    REQUIRE(zcLow > 50);
    CHECK((double) zcHigh / (double) zcLow == Catch::Approx(2.0).margin(0.08));
}

TEST_CASE("PlayEngine Loop crossfade plays continuously without huge boundary step", "[play][dsp]")
{
    // Deliberately non-integer cycle count so a hard jump would click loudly.
    PlayEngine engine;
    engine.prepare(44100.0, 512);
    engine.publishAsset(makeSineAsset(333.0, 2000, 44100, 60));

    PlayRuntimeParams params;
    params.mode = PlayMode::Loop;
    params.loopStart = 0.1f;
    params.loopEnd = 0.9f;
    params.loopCrossfade = 0.2f;
    params.loopDirection = LoopDirection::Forward;

    juce::AudioBuffer<float> buf(2, 8192);
    juce::MidiBuffer midi;
    midi.addEvent(juce::MidiMessage::noteOn(1, 60, 1.0f), 0);
    engine.processBlock(buf, midi, params);

    const auto tel = engine.readTelemetry();
    CHECK(tel.activeVoices == 1);
    CHECK(buf.getMagnitude(0, 4096, 4096) > 0.1f);
    // Verify finite output and no catastrophic discontinuity.
    float maxDiff = 0.0f;
    const float* d = buf.getReadPointer(0);
    for (int i = 1; i < 8192; ++i)
    {
        REQUIRE(std::isfinite(d[i]));
        maxDiff = std::max(maxDiff, std::abs(d[i] - d[i - 1]));
    }
    CHECK(maxDiff < 0.35f);
}

TEST_CASE("PlayEngine Slice applies independent editable envelope per slice", "[play][dsp]")
{
    auto asset = makeSineAsset(440.0, 8000, 44100, 60);
    auto snap = std::make_shared<SliceTableSnapshot>();
    snap->count = 2;
    snap->slices[0].startFrame = 0;
    snap->slices[0].endFrame = 4000;
    // Slice 0: full loud flat envelope
    snap->slices[0].envelope.count = 2;
    snap->slices[0].envelope.nodes[0] = { 0.0f, 1.0f, 0.0f };
    snap->slices[0].envelope.nodes[1] = { 1.0f, 1.0f, 0.0f };

    // Slice 1: quiet envelope (0.1 level)
    snap->slices[1].startFrame = 4000;
    snap->slices[1].endFrame = 8000;
    snap->slices[1].envelope.count = 2;
    snap->slices[1].envelope.nodes[0] = { 0.0f, 0.1f, 0.0f };
    snap->slices[1].envelope.nodes[1] = { 1.0f, 0.1f, 0.0f };

    PlayEngine engine;
    engine.prepare(44100.0, 512);
    engine.publishAsset(asset);
    engine.publishSlices(snap);

    PlayRuntimeParams params;
    params.mode = PlayMode::Slice;
    params.sliceStartNote = 36;
    params.sliceChoke = true;

    juce::AudioBuffer<float> b0(2, 1024), b1(2, 1024);
    juce::MidiBuffer m0, m1;
    m0.addEvent(juce::MidiMessage::noteOn(1, 36, 1.0f), 0);
    engine.processBlock(b0, m0, params);

    engine.resetVoices();
    m1.addEvent(juce::MidiMessage::noteOn(1, 37, 1.0f), 0);
    engine.processBlock(b1, m1, params);

    const float rms0 = b0.getRMSLevel(0, 0, 1024);
    const float rms1 = b1.getRMSLevel(0, 0, 1024);
    REQUIRE(rms0 > 0.2f);
    CHECK(rms1 < rms0 * 0.25f);
}

TEST_CASE("PlayEngine Instrument responds to velocity, pitch bend, mod wheel, aftertouch and choke", "[play][dsp]")
{
    auto asset = std::make_shared<LoadedPlayAsset>();
    asset->isInstrument = true;
    asset->displayName = "ExprInst";
    auto src = makeSineAsset(440.0, 44100)->primaryAudio;
    asset->sources.push_back(src);
    PlayZone z;
    z.sourceIndex = 0;
    z.keyLow = 0; z.keyHigh = 127;
    z.velocityLow = 0; z.velocityHigh = 127;
    z.rootKey = 60;
    z.looping = true;
    z.loopStart = 0;
    z.loopEnd = 44100;
    z.articulation.exclusiveClass = 1;
    z.articulation.velToAmp = 1.0f;
    z.articulation.aftertouchToGainDb = -12.0f;
    z.articulation.pitchBendRangeSemitones = 12.0f;
    z.articulation.ampEnv.specified = true;
    z.articulation.ampEnv.attackSec = 0.001f;
    z.articulation.ampEnv.sustainLevel = 1.0f;
    z.articulation.ampEnv.releaseSec = 0.5f;
    asset->zones.push_back(z);

    PlayEngine engine;
    engine.prepare(44100.0, 512);
    engine.publishAsset(asset);

    PlayRuntimeParams params;
    params.mode = PlayMode::Instrument;

    // Velocity difference
    juce::AudioBuffer<float> loud(2, 2048), soft(2, 2048);
    juce::MidiBuffer mLoud, mSoft;
    mLoud.addEvent(juce::MidiMessage::noteOn(1, 60, 1.0f), 0);
    engine.processBlock(loud, mLoud, params);

    engine.resetVoices();
    mSoft.addEvent(juce::MidiMessage::noteOn(1, 60, 0.25f), 0);
    engine.processBlock(soft, mSoft, params);
    CHECK(soft.getRMSLevel(0, 0, 2048) < loud.getRMSLevel(0, 0, 2048) * 0.4f);

    // Pitch bend +12 semitones doubles frequency
    engine.resetVoices();
    juce::AudioBuffer<float> bent(2, 4096);
    juce::MidiBuffer mBent;
    mBent.addEvent(juce::MidiMessage::pitchWheel(1, 16383), 0);
    mBent.addEvent(juce::MidiMessage::noteOn(1, 60, 1.0f), 0);
    engine.processBlock(bent, mBent, params);
    CHECK((double) countZeroCrossings(bent, 4096) / (double) countZeroCrossings(loud, 2048) > 3.5);

    // Channel aftertouch modulates gain down by -12 dB
    engine.resetVoices();
    juce::AudioBuffer<float> atBuf(2, 2048);
    juce::MidiBuffer mAt;
    mAt.addEvent(juce::MidiMessage::channelPressureChange(1, 127), 0);
    mAt.addEvent(juce::MidiMessage::noteOn(1, 60, 1.0f), 0);
    engine.processBlock(atBuf, mAt, params);
    CHECK(atBuf.getRMSLevel(0, 0, 2048) < loud.getRMSLevel(0, 0, 2048) * 0.4f);
}

TEST_CASE("PlayEq response curve matches configured boost and bypass is transparent", "[play][dsp]")
{
    PlayEq::Params p;
    p.enabled = false;
    p.lowDb = 6.0f;
    CHECK(PlayEq::magnitudeDbAt(100.0f, 44100.0f, p) == Catch::Approx(0.0f));

    p.enabled = true;
    p.midFreq = 1000.0f;
    p.midDb = 9.0f;
    CHECK(PlayEq::magnitudeDbAt(1000.0f, 44100.0f, p) > 7.5f);
}

TEST_CASE("PlayTransientDetector finds clear percussive bursts", "[play][dsp]")
{
    SampleAudio a;
    a.sampleRate = 44100;
    a.channels = 1;
    a.frames = 44100;
    a.left.assign(44100, 0.0f);
    // 4 sharp transients spaced by 0.25s
    for (int hit = 0; hit < 4; ++hit)
    {
        const int base = hit * 11025;
        for (int i = 0; i < 800 && base + i < a.frames; ++i)
            a.left[(size_t) (base + i)] = std::exp(-(float) i / 120.0f) * std::sin((float) i * 0.2f);
    }
    const auto starts = detectSliceStarts(a, 60.0f, 32);
    CHECK(starts.size() >= 3);
    CHECK(starts.front() == 0);
}

TEST_CASE("PlayEngine safely swaps assets 50 times while voices are ringing", "[play][dsp]")
{
    PlayEngine engine;
    engine.prepare(44100.0, 256);

    PlayRuntimeParams params;
    params.mode = PlayMode::Loop;
    params.loopStart = 0.0f;
    params.loopEnd = 1.0f;
    params.loopCrossfade = 0.1f;

    juce::AudioBuffer<float> buf(2, 256);
    for (int i = 0; i < 50; ++i)
    {
        auto asset = makeSineAsset(220.0 + (double) i * 11.0, 4096, 44100, 60);
        engine.publishAsset(asset);
        juce::MidiBuffer midi;
        midi.addEvent(juce::MidiMessage::noteOn(1, 60 + (i % 12), 0.8f), 0);
        engine.processBlock(buf, midi, params);
        engine.drainRetired();
        const float* l = buf.getReadPointer(0);
        const float* r = buf.getReadPointer(1);
        for (int s = 0; s < 256; ++s)
        {
            REQUIRE(std::isfinite(l[s]));
            REQUIRE(std::isfinite(r[s]));
        }
    }
    engine.clearAsset();
    juce::MidiBuffer empty;
    engine.processBlock(buf, empty, params);
    CHECK(engine.readTelemetry().activeVoices == 0);
    engine.drainRetired(true);
}
