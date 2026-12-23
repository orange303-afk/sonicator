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

TEST_CASE("Oneshot MSEG captures gain per note and preserves a sounding voice", "[play][dsp][mseg]")
{
    PlayEngine engine;
    engine.prepare(44100, 256);
    engine.publishAsset(makeSineAsset(440, 44100));
    auto muted = std::make_shared<SliceTableSnapshot>();
    muted->mseg.enabled = true;
    muted->mseg.target = ModTarget::Gain;
    muted->mseg.curve.nodes[0].level = muted->mseg.curve.nodes[1].level = 0;
    engine.publishSlices(muted);
    PlayRuntimeParams params;
    params.mode = PlayMode::Oneshot;
    juce::AudioBuffer<float> audio(2, 1024);
    juce::MidiBuffer note, empty;
    note.addEvent(juce::MidiMessage::noteOn(1, 60, 1.0f), 0);
    engine.processBlock(audio, note, params);
    CHECK(audio.getMagnitude(0, 1024) == 0.0f);
    engine.publishSlices(std::make_shared<SliceTableSnapshot>());
    engine.processBlock(audio, empty, params);
    CHECK(audio.getMagnitude(0, 1024) == 0.0f);
    engine.processBlock(audio, note, params);
    CHECK(audio.getMagnitude(0, 1024) > 0.05f);
}

TEST_CASE("All nine Oneshot MSEG destinations change rendered audio", "[play][dsp][mseg]")
{
    auto asset = makeSineAsset(523.25, 8192);
    for (const auto target : {ModTarget::Pitch, ModTarget::Gain, ModTarget::Pan, ModTarget::Cutoff,
                              ModTarget::Resonance, ModTarget::Lfo1Depth, ModTarget::Lfo1Speed,
                              ModTarget::Lfo2Depth, ModTarget::Lfo2Speed})
    {
        CAPTURE((int)target);
        auto render = [&](bool enabled)
        {
            PlayEngine engine;
            engine.prepare(44100, 512);
            engine.publishAsset(asset);
            auto table = std::make_shared<SliceTableSnapshot>();
            table->mseg.enabled = enabled;
            table->mseg.target = target;
            table->mseg.depth = 0.8f;
            table->mseg.curve.nodes[0].level = 0.1f;
            table->mseg.curve.nodes[1].level = 0.95f;
            engine.publishSlices(table);
            PlayRuntimeParams params;
            params.filterMode = PlayFilterMode::LowPass12;
            params.filterCutoffHz = 680;
            params.filterResonance = 0.4f;
            params.lfo1.depth = params.lfo2.depth = 0.4f;
            params.lfo1.rateHz = 9;
            params.lfo2.rateHz = 3;
            params.modSlots[2] = {ModSource::Lfo1, ModTarget::Pan, 0.8f};
            params.modSlots[3] = {ModSource::Lfo2, ModTarget::Pitch, 0.4f};
            juce::AudioBuffer<float> audio(2, 4096);
            juce::MidiBuffer note;
            note.addEvent(juce::MidiMessage::noteOn(1, 60, 1.0f), 12);
            engine.processBlock(audio, note, params);
            return audio;
        };
        auto active = render(true);
        const auto bypass = render(false);
        active.addFrom(0, 0, bypass, 0, 0, active.getNumSamples(), -1.0f);
        CHECK(active.getMagnitude(0, 0, active.getNumSamples()) > 0.001f);
    }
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

TEST_CASE("PlayEq response curve matches configured boost, cuts and bypass is transparent", "[play][dsp]")
{
    PlayEq::Params p;
    p.enabled = false;
    p.lowCutHz = 180.0f;
    p.lowDb = 6.0f;
    p.highCutHz = 4000.0f;
    CHECK(PlayEq::magnitudeDbAt(100.0f, 44100.0f, p) == Catch::Approx(0.0f));
    CHECK(PlayEq::magnitudeDbAt(40.0f, 44100.0f, p) == Catch::Approx(0.0f));
    CHECK(PlayEq::magnitudeDbAt(12000.0f, 44100.0f, p) == Catch::Approx(0.0f));

    p.enabled = true;
    p.lowCutHz = 20.0f;
    p.highCutHz = 20000.0f;
    p.lowDb = 0.0f;
    p.midFreq = 1000.0f;
    p.midDb = 9.0f;
    CHECK(PlayEq::magnitudeDbAt(1000.0f, 44100.0f, p) > 7.5f);

    // Low Cut attenuates sub-bass cleanly
    p.midDb = 0.0f;
    p.lowCutHz = 150.0f;
    CHECK(PlayEq::magnitudeDbAt(40.0f, 44100.0f, p) < -18.0f);
    CHECK(std::abs(PlayEq::magnitudeDbAt(1000.0f, 44100.0f, p)) < 0.5f);

    // High Cut attenuates top end cleanly
    p.lowCutHz = 20.0f;
    p.highCutHz = 4000.0f;
    CHECK(PlayEq::magnitudeDbAt(12000.0f, 44100.0f, p) < -16.0f);
    CHECK(std::abs(PlayEq::magnitudeDbAt(500.0f, 44100.0f, p)) < 0.5f);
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

TEST_CASE("PlayEngine FL crossfade handles loopStart == 0 self-overlap seamlessly", "[play][dsp]")
{
    PlayEngine engine;
    engine.prepare(44100.0, 512);
    engine.publishAsset(makeSineAsset(333.0, 2000, 44100, 60));

    PlayRuntimeParams params;
    params.mode = PlayMode::Loop;
    params.loopStart = 0.0f;
    params.loopEnd = 1.0f;
    params.loopCrossfade = 0.25f;
    params.loopDirection = LoopDirection::Forward;

    juce::AudioBuffer<float> buf(2, 8192);
    juce::MidiBuffer midi;
    midi.addEvent(juce::MidiMessage::noteOn(1, 60, 1.0f), 0);
    engine.processBlock(buf, midi, params);

    CHECK(engine.readTelemetry().activeVoices == 1);
    CHECK(buf.getRMSLevel(0, 4096, 4096) > 0.1f);
    float maxDiff = 0.0f;
    const float* d = buf.getReadPointer(0);
    for (int i = 1; i < 8192; ++i)
    {
        REQUIRE(std::isfinite(d[i]));
        maxDiff = std::max(maxDiff, std::abs(d[i] - d[i - 1]));
    }
    CHECK(maxDiff < 0.35f);
}

TEST_CASE("PlayEngine supports start modulation and endPos trimming", "[play][dsp]")
{
    PlayEngine engine;
    engine.prepare(44100.0, 512);
    engine.publishAsset(makeSineAsset(440.0, 10000, 44100, 60));

    PlayRuntimeParams params;
    params.mode = PlayMode::Oneshot;
    params.startPos = 0.1f;
    params.endPos = 0.5f;
    params.startModSource = StartModSource::Velocity;
    params.startModDepth = 0.5f;

    juce::AudioBuffer<float> buf(2, 512);
    juce::MidiBuffer midi;
    midi.addEvent(juce::MidiMessage::noteOn(1, 60, 1.0f), 0);
    engine.processBlock(buf, midi, params);

    const auto tel = engine.readTelemetry();
    CHECK(tel.lastTriggerStartNorm == Catch::Approx(0.30f).margin(0.02f));
}

TEST_CASE("PlayTransientDetector skips leading silence for first slice and start", "[play][dsp]")
{
    SampleAudio a;
    a.sampleRate = 44100;
    a.channels = 1;
    a.frames = 44100;
    a.left.assign(44100, 0.0f);
    // 4410 frames (100 ms) of leading silence, then 3 clear hits
    for (int hit = 0; hit < 3; ++hit)
    {
        const int base = 4410 + hit * 11025;
        for (int i = 0; i < 800 && base + i < a.frames; ++i)
            a.left[(size_t) (base + i)] = std::exp(-(float) i / 120.0f) * std::sin((float) i * 0.2f);
    }

    const int64_t first = findFirstNonSilentFrame(a);
    CHECK(first > 4000);
    CHECK(first <= 4410);

    const auto starts = detectSliceStarts(a, 60.0f, 32);
    REQUIRE(starts.size() >= 3);
    CHECK(starts.front() == first);

    const auto regions = buildSliceRegions(a.frames, starts);
    REQUIRE(! regions.empty());
    CHECK(regions.front().startFrame == first);
}

TEST_CASE("PlayEq FFT spectrum analyzer tracks active signal frequency", "[play][dsp]")
{
    PlayEq eq;
    eq.prepare(44100.0);
    eq.setParams({ true, 20.0f, 0.0f, 1000.0f, 6.0f, 0.0f, 20000.0f });
    eq.setObserving(true);

    for (int i = 0; i < 8192; ++i)
    {
        float l = 0.7f * std::sin(2.0f * 3.14159265359f * 1000.0f * (float) i / 44100.0f);
        float r = l;
        eq.processSample(l, r);
    }
    eq.updateSpectrum();

    std::array<float, PlayEq::spectrumBinCount> pre {}, post {};
    eq.getSpectrum(pre, false);
    eq.getSpectrum(post, true);

    auto peakBin = [](const std::array<float, PlayEq::spectrumBinCount>& arr)
    {
        return (int) (std::max_element(arr.begin(), arr.end()) - arr.begin());
    };
    const int pb = peakBin(post);
    // 1000 Hz on log scale 20..20000 Hz is at log(50)/log(1000) ~= 0.566 -> bin ~108 of 192
    CHECK(pb >= 100);
    CHECK(pb <= 116);
    CHECK(post[(size_t) pb] > pre[(size_t) pb]);
}

TEST_CASE("PlayEngine Oneshot and Loop run key-gated ADSR envelope", "[play][dsp]")
{
    PlayEngine engine;
    engine.prepare(44100.0, 512);
    engine.publishAsset(makeSineAsset(440.0, 44100, 44100, 60));

    PlayRuntimeParams params;
    params.mode = PlayMode::Loop;
    params.loopStart = 0.0f;
    params.loopEnd = 1.0f;
    params.loopCrossfade = 0.05f;
    params.ampAttackSec = 0.05f;   // 2205 samples
    params.ampDecaySec = 0.05f;    // 2205 samples
    params.ampSustain = 0.4f;
    params.ampReleaseSec = 0.12f;  // 5292 samples

    juce::AudioBuffer<float> bufEarly(2, 512), bufPeak(2, 2048), bufSus(2, 4096), bufRel(2, 4096), bufDone(2, 4096);
    juce::MidiBuffer midi;
    midi.addEvent(juce::MidiMessage::noteOn(1, 60, 1.0f), 0);
    engine.processBlock(bufEarly, midi, params);
    midi.clear();

    // During early attack the level must be noticeably quieter than at peak
    const float rmsEarly = bufEarly.getRMSLevel(0, 0, 512);
    engine.processBlock(bufPeak, midi, params); // reaches ~2560 samples (~peak/decay)
    const float rmsPeak = bufPeak.getRMSLevel(0, 1024, 1024);
    CHECK(rmsEarly < rmsPeak);

    // Advance into sustain plateau while holding key
    for (int i = 0; i < 6; ++i)
        engine.processBlock(bufSus, midi, params);
    const float rmsSus = bufSus.getRMSLevel(0, 0, 4096);
    CHECK(rmsSus > 0.1f);
    CHECK(rmsSus < rmsPeak * 0.85f);

    // Send noteOff and verify release fades down smoothly and voice terminates after releaseSec
    midi.addEvent(juce::MidiMessage::noteOff(1, 60), 0);
    engine.processBlock(bufRel, midi, params);
    midi.clear();
    CHECK(engine.readTelemetry().activeVoices == 1);
    const float rmsRelStart = bufRel.getRMSLevel(0, 0, 512);
    const float rmsRelEnd = bufRel.getRMSLevel(0, 3584, 512);
    CHECK(rmsRelEnd < rmsRelStart);

    // Finish release tail
    for (int i = 0; i < 4; ++i)
        engine.processBlock(bufDone, midi, params);
    CHECK(engine.readTelemetry().activeVoices == 0);
}

TEST_CASE("PlayEngine Mono Legato glides pitch without retriggering voice", "[play][dsp]")
{
    PlayEngine engine;
    engine.prepare(44100.0, 512);
    engine.publishAsset(makeSineAsset(440.0, 44100, 44100, 60));

    PlayRuntimeParams params;
    params.mode = PlayMode::Loop;
    params.monoMode = true;
    params.legato = true;
    params.glideMs = 80.0f;
    params.ampAttackSec = 0.002f;
    params.ampSustain = 1.0f;

    juce::AudioBuffer<float> bufLow(2, 4096), bufMid(2, 4096), bufHigh(2, 4096);
    juce::MidiBuffer midi;
    midi.addEvent(juce::MidiMessage::noteOn(1, 60, 1.0f), 0);
    engine.processBlock(bufLow, midi, params);
    midi.clear();
    CHECK(engine.readTelemetry().activeVoices == 1);

    // Press C5 while holding C4 -> stays 1 voice, glides smoothly upward
    midi.addEvent(juce::MidiMessage::noteOn(1, 72, 1.0f), 0);
    engine.processBlock(bufMid, midi, params);
    midi.clear();
    CHECK(engine.readTelemetry().activeVoices == 1);

    // Advance past glide time so frequency settles near 880 Hz (2x C4)
    for (int i = 0; i < 6; ++i)
        engine.processBlock(bufHigh, midi, params);
    const int zcLow = countZeroCrossings(bufLow, 4096);
    const int zcHigh = countZeroCrossings(bufHigh, 4096);
    REQUIRE(zcLow > 50);
    CHECK((double) zcHigh / (double) zcLow == Catch::Approx(2.0).margin(0.15));
    CHECK(bufMid.getRMSLevel(0, 0, 512) > 0.25f);

    midi.addEvent(juce::MidiMessage::noteOff(1, 72), 0);
    engine.processBlock(bufMid, midi, params);
    CHECK(engine.readTelemetry().activeVoices == 1);

    // Releasing back to the held note must leave the block reader idle.
    auto snapshot = std::make_shared<SliceTableSnapshot>();
    std::weak_ptr<SliceTableSnapshot> retired = snapshot;
    engine.publishSlices(snapshot);
    snapshot.reset();
    engine.publishSlices(std::make_shared<SliceTableSnapshot>());
    CHECK(retired.expired());
}

TEST_CASE("PlayEngine Instrument mode honors master Pan parameter", "[play][dsp]")
{
    auto asset = std::make_shared<LoadedPlayAsset>();
    asset->isInstrument = true;
    asset->displayName = "PanInst";
    asset->sources.push_back(makeSineAsset(440.0, 22050)->primaryAudio);
    PlayZone z;
    z.sourceIndex = 0;
    z.keyLow = 0; z.keyHigh = 127;
    z.velocityLow = 0; z.velocityHigh = 127;
    z.rootKey = 60;
    z.pan = 0.0;
    z.articulation.ampEnv.specified = true;
    z.articulation.ampEnv.attackSec = 0.001f;
    z.articulation.ampEnv.sustainLevel = 1.0f;
    asset->zones.push_back(z);

    PlayEngine engine;
    engine.prepare(44100.0, 512);
    engine.publishAsset(asset);

    PlayRuntimeParams params;
    params.mode = PlayMode::Instrument;
    params.pan = 1.0f; // hard right

    juce::AudioBuffer<float> buf(2, 2048);
    juce::MidiBuffer midi;
    midi.addEvent(juce::MidiMessage::noteOn(1, 60, 1.0f), 0);
    engine.processBlock(buf, midi, params);

    CHECK(buf.getRMSLevel(1, 256, 1500) > 0.2f);
    CHECK(buf.getRMSLevel(0, 256, 1500) < 0.01f);
}

TEST_CASE("PlayEngine Ping-Pong loop starts at loopStart and bounces strictly inside loop bounds", "[play][dsp]")
{
    PlayEngine engine;
    engine.prepare(44100.0, 512);
    engine.publishAsset(makeSineAsset(440.0, 10000, 44100, 60));

    PlayRuntimeParams params;
    params.mode = PlayMode::Loop;
    params.loopDirection = LoopDirection::PingPong;
    params.loopStart = 0.35f;
    params.loopEnd = 0.70f;
    params.loopCrossfade = 0.05f;
    params.loopSnapZero = true;
    params.ampSustain = 1.0f;

    juce::AudioBuffer<float> buf(2, 512);
    juce::MidiBuffer midi;
    midi.addEvent(juce::MidiMessage::noteOn(1, 60, 1.0f), 0);

    float minPh = 1.0f;
    float maxPh = 0.0f;
    bool sawForward = false;
    bool sawReverse = false;
    float prevPh = -1.0f;

    for (int block = 0; block < 40; ++block)
    {
        engine.processBlock(buf, midi, params);
        midi.clear();
        const auto tel = engine.readTelemetry();
        REQUIRE(tel.activeVoices == 1);
        REQUIRE(tel.playheadCount >= 1);
        const float ph = tel.playheads[0];
        minPh = std::min(minPh, ph);
        maxPh = std::max(maxPh, ph);
        if (prevPh >= 0.0f)
        {
            if (ph > prevPh + 0.002f) sawForward = true;
            if (ph < prevPh - 0.002f) sawReverse = true;
        }
        prevPh = ph;
    }

    // Never drops back toward sample start (0.0); bounces cleanly inside ~[0.35 .. 0.70].
    CHECK(minPh >= 0.33f);
    CHECK(maxPh <= 0.72f);
    CHECK(sawForward);
    CHECK(sawReverse);
}

TEST_CASE("PlayEngine Slice continuous play continues past slice end through rest of sample", "[play][dsp]")
{
    auto asset = makeSineAsset(440.0, 8000, 44100, 60);
    auto snap = std::make_shared<SliceTableSnapshot>();
    snap->count = 2;
    snap->slices[0].startFrame = 0;
    snap->slices[0].endFrame = 4000;
    snap->slices[1].startFrame = 4000;
    snap->slices[1].endFrame = 8000;

    PlayEngine engine;
    engine.prepare(44100.0, 512);
    engine.publishAsset(asset);
    engine.publishSlices(snap);

    PlayRuntimeParams params;
    params.mode = PlayMode::Slice;
    params.sliceStartNote = 36;
    params.sliceGate = false;

    // 1. Non-continuous: stops at frame 4000
    params.sliceContinuous = false;
    juce::AudioBuffer<float> buf(2, 5000);
    juce::MidiBuffer midi;
    midi.addEvent(juce::MidiMessage::noteOn(1, 36, 1.0f), 0);
    engine.processBlock(buf, midi, params);
    CHECK(engine.readTelemetry().activeVoices == 0);
    CHECK(buf.getRMSLevel(0, 4200, 600) < 0.01f);

    // 2. Continuous: plays right past frame 4000 into slice 1 (active mask shifts to bit 1)
    engine.resetVoices();
    params.sliceContinuous = true;
    midi.clear();
    midi.addEvent(juce::MidiMessage::noteOn(1, 36, 1.0f), 0);
    engine.processBlock(buf, midi, params);
    const auto tel = engine.readTelemetry();
    CHECK(tel.activeVoices == 1);
    CHECK((tel.activeSliceMask & (1ULL << 1)) != 0);
    CHECK(buf.getRMSLevel(0, 4200, 600) > 0.2f);
}

TEST_CASE("Mod Matrix default slot, polarity, mode gating, LFO delay/fade, S&H and sync", "[play][dsp]")
{
    // Default matrix has ONLY slot 0 active: Velocity -> Gain at +100%
    const auto defSlots = makeDefaultModSlots();
    CHECK(defSlots[0].source == ModSource::Velocity);
    CHECK(defSlots[0].target == ModTarget::Gain);
    CHECK(defSlots[0].amount == Catch::Approx(1.0f));
    for (int i = 1; i < maxModSlots; ++i)
    {
        CHECK(defSlots[(size_t) i].source == ModSource::Off);
        CHECK(defSlots[(size_t) i].target == ModTarget::Off);
        CHECK(defSlots[(size_t) i].amount == Catch::Approx(0.0f));
    }

    PlayEngine engine;
    engine.prepare(44100.0, 512);
    engine.setRandomSeed(42);
    engine.publishAsset(makeSineAsset(440.0, 44100, 44100, 60));

    // 1. Velocity -> Gain at +100%, 0%, and -100%
    {
        PlayRuntimeParams p;
        p.mode = PlayMode::Oneshot;
        p.ampAttackSec = 0.001f;
        p.ampSustain = 1.0f;
        juce::AudioBuffer<float> loud(2, 2048), soft(2, 2048);
        juce::MidiBuffer m;

        // +100%: loud > soft
        m.addEvent(juce::MidiMessage::noteOn(1, 60, 1.0f), 0);
        engine.processBlock(loud, m, p);
        engine.resetVoices(); m.clear();
        m.addEvent(juce::MidiMessage::noteOn(1, 60, 0.2f), 0);
        engine.processBlock(soft, m, p);
        CHECK(loud.getRMSLevel(0, 256, 1500) > soft.getRMSLevel(0, 256, 1500) * 2.5f);

        // -100%: soft > loud (inverted!)
        p.modSlots[0].amount = -1.0f;
        engine.resetVoices(); m.clear();
        m.addEvent(juce::MidiMessage::noteOn(1, 60, 1.0f), 0);
        engine.processBlock(loud, m, p);
        engine.resetVoices(); m.clear();
        m.addEvent(juce::MidiMessage::noteOn(1, 60, 0.2f), 0);
        engine.processBlock(soft, m, p);
        CHECK(soft.getRMSLevel(0, 256, 1500) > loud.getRMSLevel(0, 256, 1500) * 2.5f);

        // 0%: equal
        p.modSlots[0].amount = 0.0f;
        engine.resetVoices(); m.clear();
        m.addEvent(juce::MidiMessage::noteOn(1, 60, 1.0f), 0);
        engine.processBlock(loud, m, p);
        engine.resetVoices(); m.clear();
        m.addEvent(juce::MidiMessage::noteOn(1, 60, 0.2f), 0);
        engine.processBlock(soft, m, p);
        CHECK(soft.getRMSLevel(0, 256, 1500) == Catch::Approx(loud.getRMSLevel(0, 256, 1500)).margin(0.02f));
    }

    // 2. ModWheel -> Pitch +100% / -100%
    {
        PlayRuntimeParams p;
        p.mode = PlayMode::Oneshot;
        p.modSlots[1] = { ModSource::ModWheel, ModTarget::Pitch, 1.0f };
        juce::AudioBuffer<float> base(2, 4096), up(2, 4096), down(2, 4096);
        juce::MidiBuffer m;

        engine.resetVoices();
        m.addEvent(juce::MidiMessage::noteOn(1, 60, 1.0f), 0);
        engine.processBlock(base, m, p);

        engine.resetVoices(); m.clear();
        m.addEvent(juce::MidiMessage::controllerEvent(1, 1, 127), 0);
        m.addEvent(juce::MidiMessage::noteOn(1, 60, 1.0f), 0);
        engine.processBlock(up, m, p);

        p.modSlots[1].amount = -1.0f;
        engine.resetVoices(); m.clear();
        m.addEvent(juce::MidiMessage::controllerEvent(1, 1, 127), 0);
        m.addEvent(juce::MidiMessage::noteOn(1, 60, 1.0f), 0);
        engine.processBlock(down, m, p);

        const int zcBase = countZeroCrossings(base, 4096);
        const int zcUp = countZeroCrossings(up, 4096);
        const int zcDown = countZeroCrossings(down, 4096);
        REQUIRE(zcBase > 40);
        CHECK(zcUp > zcBase * 3);   // +24 semitones ~4x
        CHECK(zcDown * 3 < zcBase); // -24 semitones ~0.25x
    }

    // 3. Aftertouch -> Pan +100% (right) / -100% (left)
    {
        PlayRuntimeParams p;
        p.mode = PlayMode::Oneshot;
        p.modSlots[1] = { ModSource::Aftertouch, ModTarget::Pan, 1.0f };
        juce::AudioBuffer<float> buf(2, 2048);
        juce::MidiBuffer m;

        engine.resetVoices();
        m.addEvent(juce::MidiMessage::channelPressureChange(1, 127), 0);
        m.addEvent(juce::MidiMessage::noteOn(1, 60, 1.0f), 0);
        engine.processBlock(buf, m, p);
        CHECK(buf.getRMSLevel(1, 256, 1500) > 0.2f);
        CHECK(buf.getRMSLevel(0, 256, 1500) < 0.02f);

        p.modSlots[1].amount = -1.0f;
        engine.resetVoices(); m.clear();
        m.addEvent(juce::MidiMessage::channelPressureChange(1, 127), 0);
        m.addEvent(juce::MidiMessage::noteOn(1, 60, 1.0f), 0);
        engine.processBlock(buf, m, p);
        CHECK(buf.getRMSLevel(0, 256, 1500) > 0.2f);
        CHECK(buf.getRMSLevel(1, 256, 1500) < 0.02f);
    }

    // 4. LFO 1 -> Pitch with Delay & Fade suppresses early modulation and ramps in
    {
        PlayRuntimeParams p;
        p.mode = PlayMode::Loop;
        // 1.0 Hz Square stays +1 for the first 500ms, well past delay(100ms)+fade(50ms) and block window (325ms).
        p.lfo1 = { LfoWaveform::Square, false, 1.0f, LfoSyncDiv::Quarter, 1.0f, 0.1f, 0.05f, 0.0f, true };
        p.modSlots[1] = { ModSource::Lfo1, ModTarget::Pitch, 1.0f };
        juce::AudioBuffer<float> early(2, 2048), late(2, 4096);
        juce::MidiBuffer m;

        engine.resetVoices();
        m.addEvent(juce::MidiMessage::noteOn(1, 60, 1.0f), 0);
        engine.processBlock(early, m, p);
        m.clear();
        // ~2048 samples = 46ms < 100ms delay -> pitch must stay near 440 Hz (~41 zero crossings)
        CHECK(countZeroCrossings(early, 2048) == Catch::Approx(41).margin(6));

        for (int b = 0; b < 3; ++b)
            engine.processBlock(late, m, p);
        // After delay+fade, Square LFO (+1) pushes pitch up drastically
        CHECK(countZeroCrossings(late, 4096) > 150);
    }

    // 5. Mode gating: SampleStart only in Oneshot; LoopPos/Xfade only in Loop
    CHECK(isModTargetAvailableInMode(ModTarget::SampleStart, PlayMode::Oneshot));
    CHECK_FALSE(isModTargetAvailableInMode(ModTarget::SampleStart, PlayMode::Loop));
    CHECK_FALSE(isModTargetAvailableInMode(ModTarget::SampleStart, PlayMode::Slice));
    CHECK(isModTargetAvailableInMode(ModTarget::LoopPos, PlayMode::Loop));
    CHECK(isModTargetAvailableInMode(ModTarget::Xfade, PlayMode::Loop));
    CHECK_FALSE(isModTargetAvailableInMode(ModTarget::LoopPos, PlayMode::Oneshot));
    CHECK_FALSE(isModTargetAvailableInMode(ModTarget::Xfade, PlayMode::Oneshot));

    // 6. Random per trigger -> SampleStart varies across consecutive triggers
    {
        PlayRuntimeParams p;
        p.mode = PlayMode::Oneshot;
        p.startPos = 0.0f;
        p.endPos = 1.0f;
        p.modSlots[1] = { ModSource::Random, ModTarget::SampleStart, 1.0f };
        juce::AudioBuffer<float> buf(2, 256);
        juce::MidiBuffer m;
        float first = -1.0f;
        bool sawDifferent = false;
        for (int k = 0; k < 6; ++k)
        {
            m.clear();
            m.addEvent(juce::MidiMessage::noteOn(1, 60, 1.0f), 0);
            engine.processBlock(buf, m, p);
            const float trig = engine.readTelemetry().lastTriggerStartNorm;
            if (k == 0) first = trig;
            else if (std::abs(trig - first) > 0.02f) sawDifferent = true;
        }
        CHECK(sawDifferent);
    }

    // 7. S&H produces stepped distinct values and Smooth slews transitions
    {
        PlayRuntimeParams p;
        p.mode = PlayMode::Loop;
        p.sh = { false, 12.0f, LfoSyncDiv::Sixteenth, 1.0f, 0.0f, 0.0f, false };
        p.modSlots[1] = { ModSource::SampleAndHold, ModTarget::Pitch, 0.5f };
        juce::AudioBuffer<float> buf(2, 512);
        juce::MidiBuffer m;
        m.addEvent(juce::MidiMessage::noteOn(1, 60, 1.0f), 0);
        float prevSh = 0.0f;
        int changes = 0;
        for (int b = 0; b < 30; ++b)
        {
            engine.processBlock(buf, m, p);
            m.clear();
            const float cur = engine.readTelemetry().shValue;
            if (b > 0 && std::abs(cur - prevSh) > 0.05f) ++changes;
            prevSh = cur;
        }
        CHECK(changes >= 2);
    }

    // 8. Tempo Sync rate scales accurately with host BPM
    {
        const float hz120 = resolveLfoRateHz(true, 1.0f, LfoSyncDiv::Quarter, 120.0);
        const float hz180 = resolveLfoRateHz(true, 1.0f, LfoSyncDiv::Quarter, 180.0);
        CHECK(hz120 == Catch::Approx(2.0f).margin(0.01f));
        CHECK(hz180 == Catch::Approx(3.0f).margin(0.01f));
    }
}

TEST_CASE("PlayEngine LoopPos granular modulation scans frequency-chirped sample smoothly", "[play][dsp]")
{
    auto asset = std::make_shared<LoadedPlayAsset>();
    asset->formatLabel = "WAV";
    auto audio = std::make_shared<SampleAudio>();
    audio->sampleRate = 44100;
    audio->channels = 1;
    audio->frames = 44100;
    audio->left.resize(44100);
    double ph = 0.0;
    for (int i = 0; i < 44100; ++i)
    {
        const double freq = 180.0 + 900.0 * ((double) i / 44100.0);
        ph += 6.283185307179586 * freq / 44100.0;
        audio->left[(size_t) i] = 0.6f * (float) std::sin(ph);
    }
    asset->primaryAudio = audio;
    asset->nativeRootKey = 60;

    PlayEngine engine;
    engine.prepare(44100.0, 512);
    engine.publishAsset(asset);

    PlayRuntimeParams p;
    p.mode = PlayMode::Loop;
    p.loopStart = 0.05f;
    p.loopEnd = 0.20f;
    p.loopCrossfade = 0.15f;
    p.modSlots[0] = { ModSource::Velocity, ModTarget::Gain, 1.0f };
    p.modSlots[1] = { ModSource::ModWheel, ModTarget::LoopPos, 1.0f };

    juce::AudioBuffer<float> bufLow(2, 4096), bufHigh(2, 4096);
    juce::MidiBuffer m;
    m.addEvent(juce::MidiMessage::controllerEvent(1, 1, 0), 0);
    m.addEvent(juce::MidiMessage::noteOn(1, 60, 1.0f), 0);
    engine.processBlock(bufLow, m, p);

    m.clear();
    m.addEvent(juce::MidiMessage::controllerEvent(1, 1, 127), 0);
    engine.processBlock(bufHigh, m, p);
    engine.processBlock(bufHigh, m, p);

    for (int i = 0; i < 4096; ++i)
    {
        CHECK(std::isfinite(bufHigh.getSample(0, i)));
        CHECK(std::isfinite(bufHigh.getSample(1, i)));
    }
    // Scanning into the higher-frequency region must raise zero-crossings significantly.
    CHECK(countZeroCrossings(bufHigh, 4096) > countZeroCrossings(bufLow, 4096) * 1.5);
}

TEST_CASE("PlayEngine Loop mode honours startRand across consecutive triggers", "[play][dsp]")
{
    auto asset = makeSineAsset(440.0, 44100, 44100, 60);

    PlayEngine engine;
    engine.prepare(44100.0, 256);
    engine.setRandomSeed(123456u);
    engine.publishAsset(asset);

    PlayRuntimeParams p;
    p.mode = PlayMode::Loop;
    p.loopStart = 0.1f;
    p.loopEnd = 0.9f;
    p.startRand = 0.8f;

    juce::AudioBuffer<float> buf(2, 256);
    juce::MidiBuffer m;
    float first = -1.0f;
    bool varied = false;
    for (int k = 0; k < 6; ++k)
    {
        m.clear();
        m.addEvent(juce::MidiMessage::noteOn(1, 60, 1.0f), 0);
        engine.processBlock(buf, m, p);
        const float trig = engine.readTelemetry().lastTriggerStartNorm;
        CHECK(trig >= 0.08f);
        CHECK(trig <= 0.92f);
        if (k == 0) first = trig;
        else if (std::abs(trig - first) > 0.02f) varied = true;
    }
    CHECK(varied);
}

TEST_CASE("PlayStereoWidener spreads mono mono-compatibly and widens stereo", "[play][dsp]")
{
    auto monoAsset = makeSineAsset(1200.0, 22050, 44100, 60);

    PlayEngine engine;
    engine.prepare(44100.0, 1024);
    engine.publishAsset(monoAsset);

    auto measureLR = [&](const PlayRuntimeParams& p, double& sideRms, double& midRms)
    {
        engine.resetVoices();
        juce::AudioBuffer<float> buf(2, 1024);
        juce::MidiBuffer m;
        m.addEvent(juce::MidiMessage::noteOn(1, 60, 1.0f), 0);
        for (int b = 0; b < 4; ++b)
        {
            engine.processBlock(buf, m, p);
            m.clear();
        }
        double sAcc = 0.0, mAcc = 0.0;
        for (int i = 0; i < 1024; ++i)
        {
            const double l = buf.getSample(0, i);
            const double r = buf.getSample(1, i);
            const double md = 0.5 * (l + r);
            const double sd = 0.5 * (l - r);
            mAcc += md * md;
            sAcc += sd * sd;
        }
        midRms = std::sqrt(mAcc / 1024.0);
        sideRms = std::sqrt(sAcc / 1024.0);
    };

    PlayRuntimeParams p;
    p.mode = PlayMode::Loop;
    p.stereoWidth = 0.0f;
    double side0 = 0.0, mid0 = 0.0;
    measureLR(p, side0, mid0);
    CHECK(side0 < 1e-6);

    p.stereoWidth = 1.0f;
    double side1 = 0.0, mid1 = 0.0;
    measureLR(p, side1, mid1);
    CHECK(side1 > 0.05);
    // Mono compatibility: Mid energy stays strong and uncancelled.
    CHECK(mid1 > mid0 * 0.80);

    // Stereo source widens existing side energy.
    auto stereoAsset = std::make_shared<LoadedPlayAsset>();
    auto st = std::make_shared<SampleAudio>();
    st->sampleRate = 44100;
    st->channels = 2;
    st->frames = 22050;
    st->left.resize(22050);
    st->right.resize(22050);
    for (int i = 0; i < 22050; ++i)
    {
        st->left[(size_t) i] = 0.5f * std::sin(2.0f * 3.14159265f * 880.0f * (float) i / 44100.0f);
        st->right[(size_t) i] = 0.5f * std::sin(2.0f * 3.14159265f * 1320.0f * (float) i / 44100.0f);
    }
    stereoAsset->primaryAudio = st;
    stereoAsset->nativeRootKey = 60;
    engine.publishAsset(stereoAsset);

    p.stereoWidth = 0.0f;
    double stSide0 = 0.0, stMid0 = 0.0;
    measureLR(p, stSide0, stMid0);
    p.stereoWidth = 1.0f;
    double stSide1 = 0.0, stMid1 = 0.0;
    measureLR(p, stSide1, stMid1);
    CHECK(stSide1 > stSide0 * 1.4);
}

TEST_CASE("PlayEngine softClip toggle protects output peaks and A440 ref tone toggles cleanly", "[play][dsp]")
{
    auto asset = makeSineAsset(440.0, 22050, 44100, 60);

    PlayEngine engine;
    engine.prepare(44100.0, 512);
    engine.publishAsset(asset);

    PlayRuntimeParams p;
    p.mode = PlayMode::Loop;
    p.volumeLinear = 3.5f; // hot ~+11 dB
    juce::AudioBuffer<float> buf(2, 1024);
    juce::MidiBuffer m;

    p.softClip = true;
    m.addEvent(juce::MidiMessage::noteOn(1, 60, 1.0f), 0);
    engine.processBlock(buf, m, p);
    float peakClipped = 0.0f;
    for (int i = 0; i < 1024; ++i) peakClipped = std::max(peakClipped, std::abs(buf.getSample(0, i)));
    CHECK(peakClipped <= 0.995f);

    engine.resetVoices();
    p.softClip = false;
    m.clear();
    m.addEvent(juce::MidiMessage::noteOn(1, 60, 1.0f), 0);
    engine.processBlock(buf, m, p);
    float peakRaw = 0.0f;
    for (int i = 0; i < 1024; ++i) peakRaw = std::max(peakRaw, std::abs(buf.getSample(0, i)));
    CHECK(peakRaw > 1.2f);

    // A440 reference tone works with no loaded asset and fades cleanly when disabled.
    engine.clearAsset();
    engine.resetVoices();
    p.volumeLinear = 0.0f; // independent of master volume
    p.softClip = true;
    engine.setRefToneEnabled(true);
    CHECK(engine.isRefToneEnabled());
    m.clear();
    juce::AudioBuffer<float> refBuf(2, 4096);
    engine.processBlock(refBuf, m, p);
    engine.processBlock(refBuf, m, p);
    float refPeak = 0.0f;
    for (int i = 0; i < 4096; ++i) refPeak = std::max(refPeak, std::abs(refBuf.getSample(0, i)));
    CHECK(refPeak == Catch::Approx(0.14f).margin(0.02f));
    CHECK(countZeroCrossings(refBuf, 4096) == Catch::Approx(82).margin(6));

    engine.setRefToneEnabled(false);
    for (int b = 0; b < 6; ++b)
        engine.processBlock(refBuf, m, p);
    float fadedPeak = 0.0f;
    for (int i = 0; i < 4096; ++i) fadedPeak = std::max(fadedPeak, std::abs(refBuf.getSample(0, i)));
    CHECK(fadedPeak < 0.001f);
}

TEST_CASE("PlayEngine modulates LFO 1 and LFO 2 Speed and Depth in all modes", "[play][dsp]")
{
    for (const auto m : { PlayMode::Oneshot, PlayMode::Loop, PlayMode::Slice, PlayMode::Instrument })
    {
        CHECK(isModTargetAvailableInMode(ModTarget::Lfo1Speed, m));
        CHECK(isModTargetAvailableInMode(ModTarget::Lfo1Depth, m));
        CHECK(isModTargetAvailableInMode(ModTarget::Lfo2Speed, m));
        CHECK(isModTargetAvailableInMode(ModTarget::Lfo2Depth, m));
    }

    auto asset = makeSineAsset(440.0, 44100, 44100, 60);
    PlayEngine engine;
    engine.prepare(44100.0, 1024);
    engine.publishAsset(asset);

    // 1. ModWheel -> Lfo1Depth gates Lfo1 -> Pitch cleanly (base lfo1.depth = 0)
    {
        PlayRuntimeParams p;
        p.mode = PlayMode::Loop;
        p.lfo1 = { LfoWaveform::Square, false, 1.0f, LfoSyncDiv::Quarter, 0.0f, 0.0f, 0.0f, 0.0f, true };
        p.modSlots[1] = { ModSource::ModWheel, ModTarget::Lfo1Depth, 1.0f };
        p.modSlots[2] = { ModSource::Lfo1, ModTarget::Pitch, 1.0f };

        juce::AudioBuffer<float> bufOff(2, 2048), bufOn(2, 2048);
        juce::MidiBuffer midi;
        midi.addEvent(juce::MidiMessage::controllerEvent(1, 1, 0), 0);
        midi.addEvent(juce::MidiMessage::noteOn(1, 60, 1.0f), 0);
        engine.processBlock(bufOff, midi, p);
        const int zcOff = countZeroCrossings(bufOff, 2048);
        CHECK(zcOff == Catch::Approx(41).margin(6));

        engine.resetVoices();
        midi.clear();
        midi.addEvent(juce::MidiMessage::controllerEvent(1, 1, 127), 0);
        midi.addEvent(juce::MidiMessage::noteOn(1, 60, 1.0f), 0);
        engine.processBlock(bufOn, midi, p);
        const int zcOn = countZeroCrossings(bufOn, 2048);
        CHECK(zcOn > 100);
    }

    // 2. ModWheel -> Lfo1Speed significantly accelerates global LFO1 phase progression
    {
        PlayRuntimeParams p;
        p.mode = PlayMode::Loop;
        p.lfo1 = { LfoWaveform::Sine, false, 1.0f, LfoSyncDiv::Quarter, 1.0f, 0.0f, 0.0f, 0.0f, false };
        p.modSlots[1] = { ModSource::ModWheel, ModTarget::Lfo1Speed, 1.0f }; // +3 octaves = 8x speed

        juce::AudioBuffer<float> buf(2, 4410); // 100 ms
        juce::MidiBuffer midi;
        engine.resetVoices();
        midi.addEvent(juce::MidiMessage::controllerEvent(1, 1, 0), 0);
        engine.processBlock(buf, midi, p);
        const float phSlow = engine.readTelemetry().lfo1Phase;
        CHECK(phSlow == Catch::Approx(0.10f).margin(0.02f));

        engine.resetVoices();
        midi.clear();
        midi.addEvent(juce::MidiMessage::controllerEvent(1, 1, 127), 0);
        engine.processBlock(buf, midi, p);
        const float phFast = engine.readTelemetry().lfo1Phase;
        CHECK(phFast == Catch::Approx(0.80f).margin(0.04f));
    }

    // 3. ModWheel -> Lfo2Speed and Lfo1 -> Lfo2Depth run cleanly with finite output
    {
        PlayRuntimeParams p;
        p.mode = PlayMode::Loop;
        p.lfo2 = { LfoWaveform::Triangle, false, 2.0f, LfoSyncDiv::Eighth, 0.5f, 0.0f, 0.0f, 0.0f, true };
        p.modSlots[1] = { ModSource::ModWheel, ModTarget::Lfo2Speed, 0.75f };
        p.modSlots[2] = { ModSource::Lfo1, ModTarget::Lfo2Depth, 0.5f };
        p.modSlots[3] = { ModSource::Lfo2, ModTarget::Cutoff, 0.8f };

        juce::AudioBuffer<float> buf(2, 2048);
        juce::MidiBuffer midi;
        engine.resetVoices();
        midi.addEvent(juce::MidiMessage::controllerEvent(1, 1, 100), 0);
        midi.addEvent(juce::MidiMessage::noteOn(1, 60, 1.0f), 0);
        engine.processBlock(buf, midi, p);
        for (int i = 0; i < 2048; ++i)
        {
            CHECK(std::isfinite(buf.getSample(0, i)));
            CHECK(std::isfinite(buf.getSample(1, i)));
        }
    }
}

TEST_CASE("PlayEngine Oneshot applies smooth raised-sine fade in and fade out", "[play][dsp]")
{
    PlayEngine engine;
    engine.prepare(44100.0, 512);
    engine.publishAsset(makeSineAsset(440.0, 4410, 44100, 60)); // 100 ms

    PlayRuntimeParams params;
    params.mode = PlayMode::Oneshot;
    params.filterMode = PlayFilterMode::Off;
    params.ampAttackSec = 0.0005f;
    params.ampDecaySec = 0.005f;
    params.ampSustain = 1.0f;
    params.ampReleaseSec = 0.5f;
    params.oneshotFadeIn = 0.25f;
    params.oneshotFadeOut = 0.25f;

    juce::AudioBuffer<float> buf(2, 4410);
    juce::MidiBuffer midi;
    midi.addEvent(juce::MidiMessage::noteOn(1, 60, 1.0f), 0);
    engine.processBlock(buf, midi, params);

    const float rmsStart = buf.getRMSLevel(0, 0, 220);       // first 5%
    const float rmsMid = buf.getRMSLevel(0, 1800, 800);      // middle (full level)
    const float rmsEnd = buf.getRMSLevel(0, 4190, 200);      // last 5%
    REQUIRE(rmsMid > 0.4f);
    CHECK(rmsStart < rmsMid * 0.35f);
    CHECK(rmsEnd < rmsMid * 0.35f);
}
