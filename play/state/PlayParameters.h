#pragma once
#include "play/dsp/PlayTypes.h"
#include <juce_audio_processors/juce_audio_processors.h>
#include <cmath>
#include <memory>

namespace sonicator::play::params {

inline constexpr const char* mode = "mode";
inline constexpr const char* volumeDb = "volumeDb";
inline constexpr const char* pan = "pan";
inline constexpr const char* tuneSemitones = "tuneSemitones";
inline constexpr const char* fineCents = "fineCents";
inline constexpr const char* rootNoteOverride = "rootNoteOverride";

inline constexpr const char* filterMode = "filterMode";
inline constexpr const char* filterCutoff = "filterCutoff";
inline constexpr const char* filterResonance = "filterResonance";

inline constexpr const char* velSens = "velSens";
inline constexpr const char* aftertouchDepth = "aftertouchDepth";
inline constexpr const char* modWheelDepth = "modWheelDepth";
inline constexpr const char* pitchBendRange = "pitchBendRange";

// Oneshot
inline constexpr const char* startPos = "startPos";
inline constexpr const char* endPos = "endPos";
inline constexpr const char* startRand = "startRand";
inline constexpr const char* startModDepth = "startModDepth";
inline constexpr const char* startModSource = "startModSource";
inline constexpr const char* startModRate = "startModRate";
inline constexpr const char* oneshotGate = "oneshotGate";

// Key-gated Amp ADSR (Oneshot & Loop)
inline constexpr const char* ampAttack = "ampAttack";
inline constexpr const char* ampDecay = "ampDecay";
inline constexpr const char* ampSustain = "ampSustain";
inline constexpr const char* ampRelease = "ampRelease";

// Loop (FL-style crossfade)
inline constexpr const char* loopStart = "loopStart";
inline constexpr const char* loopEnd = "loopEnd";
inline constexpr const char* loopCrossfade = "loopCrossfade";
inline constexpr const char* loopDirection = "loopDirection";
inline constexpr const char* loopSnapZero = "loopSnapZero";

// Slice
inline constexpr const char* sliceSensitivity = "sliceSensitivity";
inline constexpr const char* sliceStartNote = "sliceStartNote";
inline constexpr const char* sliceChoke = "sliceChoke";
inline constexpr const char* sliceGate = "sliceGate";
inline constexpr const char* sliceContinuous = "sliceContinuous";

// Instrument macro overrides (non-destructive)
inline constexpr const char* instAttack = "instAttack";
inline constexpr const char* instDecay = "instDecay";
inline constexpr const char* instSustain = "instSustain";
inline constexpr const char* instRelease = "instRelease";
inline constexpr const char* instCutoff = "instCutoff";
inline constexpr const char* instResonance = "instResonance";

// Master EQ (Low Cut + 3-band + High Cut)
inline constexpr const char* eqEnabled = "eqEnabled";
inline constexpr const char* eqLowCutHz = "eqLowCutHz";
inline constexpr const char* eqLowDb = "eqLowDb";
inline constexpr const char* eqMidFreq = "eqMidFreq";
inline constexpr const char* eqMidDb = "eqMidDb";
inline constexpr const char* eqHighDb = "eqHighDb";
inline constexpr const char* eqHighCutHz = "eqHighCutHz";

// Polyphony / Legato / Glide
inline constexpr const char* polyMode = "polyMode";
inline constexpr const char* legato = "legato";
inline constexpr const char* glideMs = "glideMs";

inline juce::AudioProcessorValueTreeState::ParameterLayout createLayout()
{
    using P = juce::ParameterID;
    std::vector<std::unique_ptr<juce::RangedAudioParameter>> list;

    auto logRange = [](float lo, float hi, float skew)
    {
        return juce::NormalisableRange<float>(lo, hi, 0.0f, skew);
    };

    list.push_back(std::make_unique<juce::AudioParameterChoice>(
        P { mode, 1 }, "Mode", juce::StringArray { "Oneshot", "Loop", "Slice", "Instrument" }, 0));

    list.push_back(std::make_unique<juce::AudioParameterFloat>(
        P { volumeDb, 1 }, "Volume", juce::NormalisableRange<float>(-48.0f, 12.0f, 0.1f), 0.0f,
        juce::AudioParameterFloatAttributes().withLabel("dB")));
    list.push_back(std::make_unique<juce::AudioParameterFloat>(
        P { pan, 1 }, "Pan", juce::NormalisableRange<float>(-1.0f, 1.0f, 0.01f), 0.0f));
    list.push_back(std::make_unique<juce::AudioParameterFloat>(
        P { tuneSemitones, 1 }, "Tune", juce::NormalisableRange<float>(-24.0f, 24.0f, 1.0f), 0.0f,
        juce::AudioParameterFloatAttributes().withLabel("st")));
    list.push_back(std::make_unique<juce::AudioParameterFloat>(
        P { fineCents, 1 }, "Fine", juce::NormalisableRange<float>(-100.0f, 100.0f, 0.5f), 0.0f,
        juce::AudioParameterFloatAttributes().withLabel("ct")));
    list.push_back(std::make_unique<juce::AudioParameterInt>(
        P { rootNoteOverride, 1 }, "Root Note", -1, 127, -1));

    list.push_back(std::make_unique<juce::AudioParameterChoice>(
        P { filterMode, 1 }, "Filter Mode",
        juce::StringArray { "Off", "LP12", "LP24", "HP12", "BP12" }, 0));
    list.push_back(std::make_unique<juce::AudioParameterFloat>(
        P { filterCutoff, 1 }, "Cutoff", logRange(20.0f, 20000.0f, 0.25f), 20000.0f,
        juce::AudioParameterFloatAttributes().withLabel("Hz")));
    list.push_back(std::make_unique<juce::AudioParameterFloat>(
        P { filterResonance, 1 }, "Resonance", juce::NormalisableRange<float>(0.0f, 0.95f, 0.005f), 0.0f));

    list.push_back(std::make_unique<juce::AudioParameterFloat>(
        P { velSens, 1 }, "Velocity Sens", juce::NormalisableRange<float>(0.0f, 1.0f, 0.01f), 1.0f));
    list.push_back(std::make_unique<juce::AudioParameterFloat>(
        P { aftertouchDepth, 1 }, "Aftertouch", juce::NormalisableRange<float>(0.0f, 1.0f, 0.01f), 1.0f));
    list.push_back(std::make_unique<juce::AudioParameterFloat>(
        P { modWheelDepth, 1 }, "Mod Wheel", juce::NormalisableRange<float>(0.0f, 1.0f, 0.01f), 1.0f));
    list.push_back(std::make_unique<juce::AudioParameterFloat>(
        P { pitchBendRange, 1 }, "Bend Range", juce::NormalisableRange<float>(1.0f, 24.0f, 1.0f), 2.0f,
        juce::AudioParameterFloatAttributes().withLabel("st")));

    list.push_back(std::make_unique<juce::AudioParameterFloat>(
        P { startPos, 1 }, "Start", juce::NormalisableRange<float>(0.0f, 0.95f, 0.001f), 0.0f));
    list.push_back(std::make_unique<juce::AudioParameterFloat>(
        P { endPos, 1 }, "End", juce::NormalisableRange<float>(0.05f, 1.0f, 0.001f), 1.0f));
    list.push_back(std::make_unique<juce::AudioParameterFloat>(
        P { startRand, 1 }, "Start Rand", juce::NormalisableRange<float>(0.0f, 1.0f, 0.01f), 0.0f));
    list.push_back(std::make_unique<juce::AudioParameterFloat>(
        P { startModDepth, 1 }, "Start Mod", juce::NormalisableRange<float>(-1.0f, 1.0f, 0.01f), 0.0f));
    list.push_back(std::make_unique<juce::AudioParameterChoice>(
        P { startModSource, 1 }, "Start Mod Src",
        juce::StringArray { "LFO", "Velocity", "Mod Wheel", "Aftertouch" }, 0));
    list.push_back(std::make_unique<juce::AudioParameterFloat>(
        P { startModRate, 1 }, "Start LFO", logRange(0.05f, 10.0f, 0.35f), 0.5f,
        juce::AudioParameterFloatAttributes().withLabel("Hz")));
    list.push_back(std::make_unique<juce::AudioParameterBool>(
        P { oneshotGate, 1 }, "Oneshot Gate", true));

    list.push_back(std::make_unique<juce::AudioParameterFloat>(
        P { ampAttack, 1 }, "Attack", logRange(0.0005f, 5.0f, 0.25f), 0.002f,
        juce::AudioParameterFloatAttributes().withLabel("s")));
    list.push_back(std::make_unique<juce::AudioParameterFloat>(
        P { ampDecay, 1 }, "Decay", logRange(0.005f, 5.0f, 0.25f), 0.25f,
        juce::AudioParameterFloatAttributes().withLabel("s")));
    list.push_back(std::make_unique<juce::AudioParameterFloat>(
        P { ampSustain, 1 }, "Sustain", juce::NormalisableRange<float>(0.0f, 1.0f, 0.01f), 1.0f));
    list.push_back(std::make_unique<juce::AudioParameterFloat>(
        P { ampRelease, 1 }, "Release", logRange(0.005f, 8.0f, 0.25f), 0.15f,
        juce::AudioParameterFloatAttributes().withLabel("s")));

    list.push_back(std::make_unique<juce::AudioParameterFloat>(
        P { loopStart, 1 }, "Loop Start", juce::NormalisableRange<float>(0.0f, 0.95f, 0.001f), 0.0f));
    list.push_back(std::make_unique<juce::AudioParameterFloat>(
        P { loopEnd, 1 }, "Loop End", juce::NormalisableRange<float>(0.05f, 1.0f, 0.001f), 1.0f));
    list.push_back(std::make_unique<juce::AudioParameterFloat>(
        P { loopCrossfade, 1 }, "Crossfade", juce::NormalisableRange<float>(0.0f, 0.5f, 0.005f), 0.08f));
    list.push_back(std::make_unique<juce::AudioParameterChoice>(
        P { loopDirection, 1 }, "Loop Direction",
        juce::StringArray { "Forward", "Ping-Pong", "Sustain" }, 0));
    list.push_back(std::make_unique<juce::AudioParameterBool>(
        P { loopSnapZero, 1 }, "Loop Zero Snap", true));

    list.push_back(std::make_unique<juce::AudioParameterFloat>(
        P { sliceSensitivity, 1 }, "Slice Sens", juce::NormalisableRange<float>(0.0f, 100.0f, 1.0f), 55.0f));
    list.push_back(std::make_unique<juce::AudioParameterInt>(
        P { sliceStartNote, 1 }, "Slice Start Note", 24, 60, 36));
    list.push_back(std::make_unique<juce::AudioParameterBool>(
        P { sliceChoke, 1 }, "Slice Choke", true));
    list.push_back(std::make_unique<juce::AudioParameterBool>(
        P { sliceGate, 1 }, "Slice Gate", true));
    list.push_back(std::make_unique<juce::AudioParameterBool>(
        P { sliceContinuous, 1 }, "Continuous Play", false));

    list.push_back(std::make_unique<juce::AudioParameterFloat>(
        P { instAttack, 1 }, "Inst Attack", juce::NormalisableRange<float>(-1.0f, 1.0f, 0.01f), 0.0f));
    list.push_back(std::make_unique<juce::AudioParameterFloat>(
        P { instDecay, 1 }, "Inst Decay", juce::NormalisableRange<float>(-1.0f, 1.0f, 0.01f), 0.0f));
    list.push_back(std::make_unique<juce::AudioParameterFloat>(
        P { instSustain, 1 }, "Inst Sustain", juce::NormalisableRange<float>(-1.0f, 1.0f, 0.01f), 0.0f));
    list.push_back(std::make_unique<juce::AudioParameterFloat>(
        P { instRelease, 1 }, "Inst Release", juce::NormalisableRange<float>(-1.0f, 1.0f, 0.01f), 0.0f));
    list.push_back(std::make_unique<juce::AudioParameterFloat>(
        P { instCutoff, 1 }, "Inst Cutoff", juce::NormalisableRange<float>(-1.0f, 1.0f, 0.01f), 0.0f));
    list.push_back(std::make_unique<juce::AudioParameterFloat>(
        P { instResonance, 1 }, "Inst Reso", juce::NormalisableRange<float>(-1.0f, 1.0f, 0.01f), 0.0f));

    list.push_back(std::make_unique<juce::AudioParameterBool>(
        P { eqEnabled, 1 }, "EQ Enabled", false));
    list.push_back(std::make_unique<juce::AudioParameterFloat>(
        P { eqLowCutHz, 1 }, "EQ Low Cut", logRange(20.0f, 500.0f, 0.3f), 20.0f,
        juce::AudioParameterFloatAttributes().withLabel("Hz")));
    list.push_back(std::make_unique<juce::AudioParameterFloat>(
        P { eqLowDb, 1 }, "EQ Low", juce::NormalisableRange<float>(-12.0f, 12.0f, 0.1f), 0.0f,
        juce::AudioParameterFloatAttributes().withLabel("dB")));
    list.push_back(std::make_unique<juce::AudioParameterFloat>(
        P { eqMidFreq, 1 }, "EQ Mid Freq", logRange(200.0f, 6000.0f, 0.3f), 1200.0f,
        juce::AudioParameterFloatAttributes().withLabel("Hz")));
    list.push_back(std::make_unique<juce::AudioParameterFloat>(
        P { eqMidDb, 1 }, "EQ Mid", juce::NormalisableRange<float>(-12.0f, 12.0f, 0.1f), 0.0f,
        juce::AudioParameterFloatAttributes().withLabel("dB")));
    list.push_back(std::make_unique<juce::AudioParameterFloat>(
        P { eqHighDb, 1 }, "EQ High", juce::NormalisableRange<float>(-12.0f, 12.0f, 0.1f), 0.0f,
        juce::AudioParameterFloatAttributes().withLabel("dB")));
    list.push_back(std::make_unique<juce::AudioParameterFloat>(
        P { eqHighCutHz, 1 }, "EQ High Cut", logRange(1500.0f, 20000.0f, 0.35f), 20000.0f,
        juce::AudioParameterFloatAttributes().withLabel("Hz")));

    list.push_back(std::make_unique<juce::AudioParameterChoice>(
        P { polyMode, 1 }, "Polyphony", juce::StringArray { "Poly", "Mono" }, 0));
    list.push_back(std::make_unique<juce::AudioParameterBool>(
        P { legato, 1 }, "Legato", false));
    list.push_back(std::make_unique<juce::AudioParameterFloat>(
        P { glideMs, 1 }, "Glide", logRange(0.0f, 500.0f, 0.35f), 0.0f,
        juce::AudioParameterFloatAttributes().withLabel("ms")));

    return { list.begin(), list.end() };
}

struct CachedAtomics
{
    std::atomic<float>* mode = nullptr;
    std::atomic<float>* volumeDb = nullptr;
    std::atomic<float>* pan = nullptr;
    std::atomic<float>* tuneSemitones = nullptr;
    std::atomic<float>* fineCents = nullptr;
    std::atomic<float>* rootNoteOverride = nullptr;
    std::atomic<float>* filterMode = nullptr;
    std::atomic<float>* filterCutoff = nullptr;
    std::atomic<float>* filterResonance = nullptr;
    std::atomic<float>* velSens = nullptr;
    std::atomic<float>* aftertouchDepth = nullptr;
    std::atomic<float>* modWheelDepth = nullptr;
    std::atomic<float>* pitchBendRange = nullptr;
    std::atomic<float>* startPos = nullptr;
    std::atomic<float>* endPos = nullptr;
    std::atomic<float>* startRand = nullptr;
    std::atomic<float>* startModDepth = nullptr;
    std::atomic<float>* startModSource = nullptr;
    std::atomic<float>* startModRate = nullptr;
    std::atomic<float>* oneshotGate = nullptr;
    std::atomic<float>* ampAttack = nullptr;
    std::atomic<float>* ampDecay = nullptr;
    std::atomic<float>* ampSustain = nullptr;
    std::atomic<float>* ampRelease = nullptr;
    std::atomic<float>* loopStart = nullptr;
    std::atomic<float>* loopEnd = nullptr;
    std::atomic<float>* loopCrossfade = nullptr;
    std::atomic<float>* loopDirection = nullptr;
    std::atomic<float>* loopSnapZero = nullptr;
    std::atomic<float>* sliceStartNote = nullptr;
    std::atomic<float>* sliceChoke = nullptr;
    std::atomic<float>* sliceGate = nullptr;
    std::atomic<float>* sliceContinuous = nullptr;
    std::atomic<float>* instAttack = nullptr;
    std::atomic<float>* instDecay = nullptr;
    std::atomic<float>* instSustain = nullptr;
    std::atomic<float>* instRelease = nullptr;
    std::atomic<float>* instCutoff = nullptr;
    std::atomic<float>* instResonance = nullptr;
    std::atomic<float>* eqEnabled = nullptr;
    std::atomic<float>* eqLowCutHz = nullptr;
    std::atomic<float>* eqLowDb = nullptr;
    std::atomic<float>* eqMidFreq = nullptr;
    std::atomic<float>* eqMidDb = nullptr;
    std::atomic<float>* eqHighDb = nullptr;
    std::atomic<float>* eqHighCutHz = nullptr;
    std::atomic<float>* polyMode = nullptr;
    std::atomic<float>* legato = nullptr;
    std::atomic<float>* glideMs = nullptr;

    void bind(juce::AudioProcessorValueTreeState& apvts) noexcept
    {
        mode = apvts.getRawParameterValue(params::mode);
        volumeDb = apvts.getRawParameterValue(params::volumeDb);
        pan = apvts.getRawParameterValue(params::pan);
        tuneSemitones = apvts.getRawParameterValue(params::tuneSemitones);
        fineCents = apvts.getRawParameterValue(params::fineCents);
        rootNoteOverride = apvts.getRawParameterValue(params::rootNoteOverride);
        filterMode = apvts.getRawParameterValue(params::filterMode);
        filterCutoff = apvts.getRawParameterValue(params::filterCutoff);
        filterResonance = apvts.getRawParameterValue(params::filterResonance);
        velSens = apvts.getRawParameterValue(params::velSens);
        aftertouchDepth = apvts.getRawParameterValue(params::aftertouchDepth);
        modWheelDepth = apvts.getRawParameterValue(params::modWheelDepth);
        pitchBendRange = apvts.getRawParameterValue(params::pitchBendRange);
        startPos = apvts.getRawParameterValue(params::startPos);
        endPos = apvts.getRawParameterValue(params::endPos);
        startRand = apvts.getRawParameterValue(params::startRand);
        startModDepth = apvts.getRawParameterValue(params::startModDepth);
        startModSource = apvts.getRawParameterValue(params::startModSource);
        startModRate = apvts.getRawParameterValue(params::startModRate);
        oneshotGate = apvts.getRawParameterValue(params::oneshotGate);
        ampAttack = apvts.getRawParameterValue(params::ampAttack);
        ampDecay = apvts.getRawParameterValue(params::ampDecay);
        ampSustain = apvts.getRawParameterValue(params::ampSustain);
        ampRelease = apvts.getRawParameterValue(params::ampRelease);
        loopStart = apvts.getRawParameterValue(params::loopStart);
        loopEnd = apvts.getRawParameterValue(params::loopEnd);
        loopCrossfade = apvts.getRawParameterValue(params::loopCrossfade);
        loopDirection = apvts.getRawParameterValue(params::loopDirection);
        loopSnapZero = apvts.getRawParameterValue(params::loopSnapZero);
        sliceStartNote = apvts.getRawParameterValue(params::sliceStartNote);
        sliceChoke = apvts.getRawParameterValue(params::sliceChoke);
        sliceGate = apvts.getRawParameterValue(params::sliceGate);
        sliceContinuous = apvts.getRawParameterValue(params::sliceContinuous);
        instAttack = apvts.getRawParameterValue(params::instAttack);
        instDecay = apvts.getRawParameterValue(params::instDecay);
        instSustain = apvts.getRawParameterValue(params::instSustain);
        instRelease = apvts.getRawParameterValue(params::instRelease);
        instCutoff = apvts.getRawParameterValue(params::instCutoff);
        instResonance = apvts.getRawParameterValue(params::instResonance);
        eqEnabled = apvts.getRawParameterValue(params::eqEnabled);
        eqLowCutHz = apvts.getRawParameterValue(params::eqLowCutHz);
        eqLowDb = apvts.getRawParameterValue(params::eqLowDb);
        eqMidFreq = apvts.getRawParameterValue(params::eqMidFreq);
        eqMidDb = apvts.getRawParameterValue(params::eqMidDb);
        eqHighDb = apvts.getRawParameterValue(params::eqHighDb);
        eqHighCutHz = apvts.getRawParameterValue(params::eqHighCutHz);
        polyMode = apvts.getRawParameterValue(params::polyMode);
        legato = apvts.getRawParameterValue(params::legato);
        glideMs = apvts.getRawParameterValue(params::glideMs);
    }

    PlayRuntimeParams snapshot() const noexcept
    {
        auto load = [](std::atomic<float>* p, float fallback) noexcept
        {
            return p != nullptr ? p->load(std::memory_order_relaxed) : fallback;
        };
        PlayRuntimeParams r;
        r.mode = (PlayMode) std::clamp((int) std::lround(load(mode, 0.0f)), 0, 3);
        const float db = load(volumeDb, 0.0f);
        r.volumeLinear = db <= -47.9f ? 0.0f : std::pow(10.0f, db / 20.0f);
        r.pan = load(pan, 0.0f);
        r.tuneSemitones = load(tuneSemitones, 0.0f);
        r.fineCents = load(fineCents, 0.0f);
        r.rootNoteOverride = (int) std::lround(load(rootNoteOverride, -1.0f));
        r.filterMode = (PlayFilterMode) std::clamp((int) std::lround(load(filterMode, 0.0f)), 0, 4);
        r.filterCutoffHz = load(filterCutoff, 20000.0f);
        r.filterResonance = load(filterResonance, 0.0f);
        r.velSens = load(velSens, 1.0f);
        r.aftertouchDepth = load(aftertouchDepth, 1.0f);
        r.modWheelDepth = load(modWheelDepth, 1.0f);
        r.pitchBendRange = load(pitchBendRange, 2.0f);
        r.startPos = load(startPos, 0.0f);
        r.endPos = load(endPos, 1.0f);
        r.startRand = load(startRand, 0.0f);
        r.startModDepth = load(startModDepth, 0.0f);
        r.startModSource = (StartModSource) std::clamp((int) std::lround(load(startModSource, 0.0f)), 0, 3);
        r.startModRateHz = load(startModRate, 0.5f);
        r.oneshotGate = load(oneshotGate, 1.0f) >= 0.5f;
        r.ampAttackSec = load(ampAttack, 0.002f);
        r.ampDecaySec = load(ampDecay, 0.25f);
        r.ampSustain = load(ampSustain, 1.0f);
        r.ampReleaseSec = load(ampRelease, 0.15f);
        r.loopStart = load(loopStart, 0.0f);
        r.loopEnd = load(loopEnd, 1.0f);
        r.loopCrossfade = load(loopCrossfade, 0.08f);
        r.loopDirection = (LoopDirection) std::clamp((int) std::lround(load(loopDirection, 0.0f)), 0, 2);
        r.loopSnapZero = load(loopSnapZero, 1.0f) >= 0.5f;
        r.sliceStartNote = std::clamp((int) std::lround(load(sliceStartNote, 36.0f)), 24, 60);
        r.sliceChoke = load(sliceChoke, 1.0f) >= 0.5f;
        r.sliceGate = load(sliceGate, 1.0f) >= 0.5f;
        r.sliceContinuous = load(sliceContinuous, 0.0f) >= 0.5f;
        r.instAttack = load(instAttack, 0.0f);
        r.instDecay = load(instDecay, 0.0f);
        r.instSustain = load(instSustain, 0.0f);
        r.instRelease = load(instRelease, 0.0f);
        r.instCutoff = load(instCutoff, 0.0f);
        r.instResonance = load(instResonance, 0.0f);
        r.eqEnabled = load(eqEnabled, 0.0f) >= 0.5f;
        r.eqLowCutHz = load(eqLowCutHz, 20.0f);
        r.eqLowDb = load(eqLowDb, 0.0f);
        r.eqMidFreq = load(eqMidFreq, 1200.0f);
        r.eqMidDb = load(eqMidDb, 0.0f);
        r.eqHighDb = load(eqHighDb, 0.0f);
        r.eqHighCutHz = load(eqHighCutHz, 20000.0f);
        r.monoMode = load(polyMode, 0.0f) >= 0.5f;
        r.legato = load(legato, 0.0f) >= 0.5f;
        r.glideMs = load(glideMs, 0.0f);
        return r;
    }
};

} // namespace sonicator::play::params
