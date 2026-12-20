#pragma once
#include "play/dsp/PlayTypes.h"
#include <juce_audio_processors/juce_audio_processors.h>
#include <array>
#include <cmath>
#include <memory>

namespace sonicator::play::params {

inline constexpr const char* mode = "mode";
inline constexpr const char* volumeDb = "volumeDb";
inline constexpr const char* pan = "pan";
inline constexpr const char* stereoWidth = "stereoWidth";
inline constexpr const char* softClip = "softClip";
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
inline constexpr const char* oneshotFadeIn = "oneshotFadeIn";
inline constexpr const char* oneshotFadeOut = "oneshotFadeOut";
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

// Modulation Matrix (8 slots)
inline constexpr std::array<const char*, maxModSlots> modSlotSrc = {
    "modSlot0Src", "modSlot1Src", "modSlot2Src", "modSlot3Src",
    "modSlot4Src", "modSlot5Src", "modSlot6Src", "modSlot7Src"
};
inline constexpr std::array<const char*, maxModSlots> modSlotDst = {
    "modSlot0Dst", "modSlot1Dst", "modSlot2Dst", "modSlot3Dst",
    "modSlot4Dst", "modSlot5Dst", "modSlot6Dst", "modSlot7Dst"
};
inline constexpr std::array<const char*, maxModSlots> modSlotAmt = {
    "modSlot0Amt", "modSlot1Amt", "modSlot2Amt", "modSlot3Amt",
    "modSlot4Amt", "modSlot5Amt", "modSlot6Amt", "modSlot7Amt"
};

// LFO 1
inline constexpr const char* lfo1Shape = "lfo1Shape";
inline constexpr const char* lfo1Sync = "lfo1Sync";
inline constexpr const char* lfo1Rate = "lfo1Rate";
inline constexpr const char* lfo1SyncDiv = "lfo1SyncDiv";
inline constexpr const char* lfo1Depth = "lfo1Depth";
inline constexpr const char* lfo1Delay = "lfo1Delay";
inline constexpr const char* lfo1Fade = "lfo1Fade";
inline constexpr const char* lfo1Phase = "lfo1Phase";
inline constexpr const char* lfo1Retrig = "lfo1Retrig";

// LFO 2
inline constexpr const char* lfo2Shape = "lfo2Shape";
inline constexpr const char* lfo2Sync = "lfo2Sync";
inline constexpr const char* lfo2Rate = "lfo2Rate";
inline constexpr const char* lfo2SyncDiv = "lfo2SyncDiv";
inline constexpr const char* lfo2Depth = "lfo2Depth";
inline constexpr const char* lfo2Delay = "lfo2Delay";
inline constexpr const char* lfo2Fade = "lfo2Fade";
inline constexpr const char* lfo2Phase = "lfo2Phase";
inline constexpr const char* lfo2Retrig = "lfo2Retrig";

// Sample & Hold
inline constexpr const char* shSync = "shSync";
inline constexpr const char* shRate = "shRate";
inline constexpr const char* shSyncDiv = "shSyncDiv";
inline constexpr const char* shDepth = "shDepth";
inline constexpr const char* shSmooth = "shSmooth";
inline constexpr const char* shDelay = "shDelay";
inline constexpr const char* shRetrig = "shRetrig";

inline juce::StringArray modSourceChoices()
{
    return { "Off", "Velocity", "Modwheel", "Aftertouch", "Random", "LFO 1", "LFO 2", "S&H" };
}

inline juce::StringArray modTargetChoices()
{
    return { "Off", "Pitch", "Pan", "Cutoff", "Resonance", "Sample Start", "Loop Position", "Xfade", "Gain",
             "LFO 1 Speed", "LFO 1 Depth", "LFO 2 Speed", "LFO 2 Depth" };
}

inline juce::StringArray lfoShapeChoices()
{
    return { "Sine", "Triangle", "Saw Up", "Saw Down", "Square" };
}

inline juce::StringArray lfoSyncDivChoices()
{
    return { "4/1", "2/1", "1/1", "1/2", "1/4", "1/8", "1/8T", "1/16", "1/16T", "1/32" };
}

inline juce::AudioProcessorValueTreeState::ParameterLayout createLayout()
{
    using P = juce::ParameterID;
    std::vector<std::unique_ptr<juce::RangedAudioParameter>> list;

    auto logRange = [](float lo, float hi, float skew)
    {
        return juce::NormalisableRange<float>(lo, hi, 0.0f, skew);
    };

    auto percentString = [](float v, int)
    {
        return juce::String(juce::roundToInt(v * 100.0f)) + "%";
    };
    auto signedPercentString = [](float v, int)
    {
        const int pct = juce::roundToInt(v * 100.0f);
        return (pct > 0 ? "+" : "") + juce::String(pct) + "%";
    };
    auto freqString = [](float hz, int)
    {
        if (hz >= 1000.0f) return juce::String(hz / 1000.0f, 2) + " kHz";
        return juce::String(juce::roundToInt(hz)) + " Hz";
    };
    auto panString = [](float v, int)
    {
        const int p = juce::roundToInt(v * 100.0f);
        if (p == 0) return juce::String("C");
        return p < 0 ? ("L" + juce::String(-p)) : ("R" + juce::String(p));
    };
    auto signedUnit = [](const char* unit)
    {
        return [unit](float v, int)
        {
            const int r = juce::roundToInt(v);
            return (r > 0 ? "+" : "") + juce::String(r) + " " + unit;
        };
    };

    list.push_back(std::make_unique<juce::AudioParameterChoice>(
        P { mode, 1 }, "Mode", juce::StringArray { "Oneshot", "Loop", "Slice", "Instrument" }, 0));

    list.push_back(std::make_unique<juce::AudioParameterFloat>(
        P { volumeDb, 1 }, "Output Volume", juce::NormalisableRange<float>(-48.0f, 12.0f, 0.1f), 0.0f,
        juce::AudioParameterFloatAttributes().withLabel("dB")));
    list.push_back(std::make_unique<juce::AudioParameterFloat>(
        P { pan, 1 }, "Output Pan", juce::NormalisableRange<float>(-1.0f, 1.0f, 0.01f), 0.0f,
        juce::AudioParameterFloatAttributes().withStringFromValueFunction(panString)));
    list.push_back(std::make_unique<juce::AudioParameterFloat>(
        P { stereoWidth, 1 }, "Stereo Width", juce::NormalisableRange<float>(0.0f, 1.0f, 0.01f), 0.0f,
        juce::AudioParameterFloatAttributes().withStringFromValueFunction(percentString)));
    list.push_back(std::make_unique<juce::AudioParameterBool>(
        P { softClip, 1 }, "Output Soft Clip", true));
    list.push_back(std::make_unique<juce::AudioParameterFloat>(
        P { tuneSemitones, 1 }, "Pitch", juce::NormalisableRange<float>(-24.0f, 24.0f, 1.0f), 0.0f,
        juce::AudioParameterFloatAttributes().withStringFromValueFunction(signedUnit("st"))));
    list.push_back(std::make_unique<juce::AudioParameterFloat>(
        P { fineCents, 1 }, "Pitch Fine", juce::NormalisableRange<float>(-100.0f, 100.0f, 0.5f), 0.0f,
        juce::AudioParameterFloatAttributes().withStringFromValueFunction(signedUnit("ct"))));
    list.push_back(std::make_unique<juce::AudioParameterInt>(
        P { rootNoteOverride, 1 }, "Root Note", -1, 127, -1));

    list.push_back(std::make_unique<juce::AudioParameterChoice>(
        P { filterMode, 1 }, "Filter Mode",
        juce::StringArray { "Off", "LP12", "LP24", "HP12", "BP12" }, 1));
    list.push_back(std::make_unique<juce::AudioParameterFloat>(
        P { filterCutoff, 1 }, "Filter Cutoff", logRange(20.0f, 20000.0f, 0.25f), 20000.0f,
        juce::AudioParameterFloatAttributes().withStringFromValueFunction(freqString)));
    list.push_back(std::make_unique<juce::AudioParameterFloat>(
        P { filterResonance, 1 }, "Filter Resonance", juce::NormalisableRange<float>(0.0f, 0.95f, 0.005f), 0.0f,
        juce::AudioParameterFloatAttributes().withStringFromValueFunction(percentString)));

    // The host must know that these controls and the modulation matrix update each other.
    list.push_back(std::make_unique<juce::AudioParameterFloat>(
        P { velSens, 1 }, "Velocity Sensitivity", juce::NormalisableRange<float>(0.0f, 1.0f, 0.01f), 1.0f,
        juce::AudioParameterFloatAttributes().withMeta(true).withStringFromValueFunction(percentString)));
    list.push_back(std::make_unique<juce::AudioParameterFloat>(
        P { aftertouchDepth, 1 }, "Aftertouch Depth", juce::NormalisableRange<float>(0.0f, 1.0f, 0.01f), 1.0f,
        juce::AudioParameterFloatAttributes().withStringFromValueFunction(percentString)));
    list.push_back(std::make_unique<juce::AudioParameterFloat>(
        P { modWheelDepth, 1 }, "Mod Wheel Depth", juce::NormalisableRange<float>(0.0f, 1.0f, 0.01f), 1.0f,
        juce::AudioParameterFloatAttributes().withStringFromValueFunction(percentString)));
    list.push_back(std::make_unique<juce::AudioParameterFloat>(
        P { pitchBendRange, 1 }, "Pitch Bend Range", juce::NormalisableRange<float>(1.0f, 24.0f, 1.0f), 2.0f,
        juce::AudioParameterFloatAttributes().withStringFromValueFunction([](float v, int) {
            return juce::String::fromUTF8("\xc2\xb1") + juce::String(juce::roundToInt(v)) + " st";
        })));

    list.push_back(std::make_unique<juce::AudioParameterFloat>(
        P { startPos, 1 }, "Sample Start", juce::NormalisableRange<float>(0.0f, 0.95f, 0.001f), 0.0f,
        juce::AudioParameterFloatAttributes().withStringFromValueFunction(percentString)));
    list.push_back(std::make_unique<juce::AudioParameterFloat>(
        P { endPos, 1 }, "Sample End", juce::NormalisableRange<float>(0.05f, 1.0f, 0.001f), 1.0f,
        juce::AudioParameterFloatAttributes().withStringFromValueFunction(percentString)));
    list.push_back(std::make_unique<juce::AudioParameterFloat>(
        P { startRand, 1 }, "Start Random", juce::NormalisableRange<float>(0.0f, 1.0f, 0.01f), 0.0f,
        juce::AudioParameterFloatAttributes().withMeta(true).withStringFromValueFunction(percentString)));
    list.push_back(std::make_unique<juce::AudioParameterFloat>(
        P { oneshotFadeIn, 1 }, "Oneshot Fade In", juce::NormalisableRange<float>(0.0f, 0.5f, 0.005f), 0.0f,
        juce::AudioParameterFloatAttributes().withStringFromValueFunction(percentString)));
    list.push_back(std::make_unique<juce::AudioParameterFloat>(
        P { oneshotFadeOut, 1 }, "Oneshot Fade Out", juce::NormalisableRange<float>(0.0f, 0.5f, 0.005f), 0.0f,
        juce::AudioParameterFloatAttributes().withStringFromValueFunction(percentString)));
    list.push_back(std::make_unique<juce::AudioParameterFloat>(
        P { startModDepth, 1 }, "Start Mod (Legacy)", juce::NormalisableRange<float>(-1.0f, 1.0f, 0.01f), 0.0f,
        juce::AudioParameterFloatAttributes().withAutomatable(false)));
    list.push_back(std::make_unique<juce::AudioParameterChoice>(
        P { startModSource, 1 }, "Start Mod Source (Legacy)",
        juce::StringArray { "LFO", "Velocity", "Mod Wheel", "Aftertouch" }, 0,
        juce::AudioParameterChoiceAttributes().withAutomatable(false)));
    list.push_back(std::make_unique<juce::AudioParameterFloat>(
        P { startModRate, 1 }, "Start LFO Rate (Legacy)", logRange(0.05f, 10.0f, 0.35f), 0.5f,
        juce::AudioParameterFloatAttributes().withLabel("Hz").withAutomatable(false)));
    list.push_back(std::make_unique<juce::AudioParameterBool>(
        P { oneshotGate, 1 }, "Oneshot Gate", true));

    list.push_back(std::make_unique<juce::AudioParameterFloat>(
        P { ampAttack, 1 }, "Amp Attack", logRange(0.0005f, 5.0f, 0.25f), 0.002f,
        juce::AudioParameterFloatAttributes().withLabel("s")));
    list.push_back(std::make_unique<juce::AudioParameterFloat>(
        P { ampDecay, 1 }, "Amp Decay", logRange(0.005f, 5.0f, 0.25f), 0.25f,
        juce::AudioParameterFloatAttributes().withLabel("s")));
    list.push_back(std::make_unique<juce::AudioParameterFloat>(
        P { ampSustain, 1 }, "Amp Sustain", juce::NormalisableRange<float>(0.0f, 1.0f, 0.01f), 1.0f,
        juce::AudioParameterFloatAttributes().withStringFromValueFunction(percentString)));
    list.push_back(std::make_unique<juce::AudioParameterFloat>(
        P { ampRelease, 1 }, "Amp Release", logRange(0.005f, 8.0f, 0.25f), 0.15f,
        juce::AudioParameterFloatAttributes().withLabel("s")));

    list.push_back(std::make_unique<juce::AudioParameterFloat>(
        P { loopStart, 1 }, "Loop Start", juce::NormalisableRange<float>(0.0f, 0.95f, 0.001f), 0.0f,
        juce::AudioParameterFloatAttributes().withStringFromValueFunction(percentString)));
    list.push_back(std::make_unique<juce::AudioParameterFloat>(
        P { loopEnd, 1 }, "Loop End", juce::NormalisableRange<float>(0.05f, 1.0f, 0.001f), 1.0f,
        juce::AudioParameterFloatAttributes().withStringFromValueFunction(percentString)));
    list.push_back(std::make_unique<juce::AudioParameterFloat>(
        P { loopCrossfade, 1 }, "Loop Crossfade", juce::NormalisableRange<float>(0.0f, 0.5f, 0.005f), 0.08f,
        juce::AudioParameterFloatAttributes().withStringFromValueFunction(percentString)));
    list.push_back(std::make_unique<juce::AudioParameterChoice>(
        P { loopDirection, 1 }, "Loop Direction",
        juce::StringArray { "Forward", "Ping-Pong", "Sustain" }, 0));
    list.push_back(std::make_unique<juce::AudioParameterBool>(
        P { loopSnapZero, 1 }, "Loop Zero Snap", true));

    list.push_back(std::make_unique<juce::AudioParameterFloat>(
        P { sliceSensitivity, 1 }, "Slice Sensitivity", juce::NormalisableRange<float>(0.0f, 100.0f, 1.0f), 55.0f,
        juce::AudioParameterFloatAttributes().withLabel("%")));
    list.push_back(std::make_unique<juce::AudioParameterInt>(
        P { sliceStartNote, 1 }, "Slice Start Note", 24, 60, 36));
    list.push_back(std::make_unique<juce::AudioParameterBool>(
        P { sliceChoke, 1 }, "Slice Choke", true));
    list.push_back(std::make_unique<juce::AudioParameterBool>(
        P { sliceGate, 1 }, "Slice Gate", true));
    list.push_back(std::make_unique<juce::AudioParameterBool>(
        P { sliceContinuous, 1 }, "Continuous Play", false));

    list.push_back(std::make_unique<juce::AudioParameterFloat>(
        P { instAttack, 1 }, "Instrument Attack", juce::NormalisableRange<float>(-1.0f, 1.0f, 0.01f), 0.0f,
        juce::AudioParameterFloatAttributes().withStringFromValueFunction(signedPercentString)));
    list.push_back(std::make_unique<juce::AudioParameterFloat>(
        P { instDecay, 1 }, "Instrument Decay", juce::NormalisableRange<float>(-1.0f, 1.0f, 0.01f), 0.0f,
        juce::AudioParameterFloatAttributes().withStringFromValueFunction(signedPercentString)));
    list.push_back(std::make_unique<juce::AudioParameterFloat>(
        P { instSustain, 1 }, "Instrument Sustain", juce::NormalisableRange<float>(-1.0f, 1.0f, 0.01f), 0.0f,
        juce::AudioParameterFloatAttributes().withStringFromValueFunction(signedPercentString)));
    list.push_back(std::make_unique<juce::AudioParameterFloat>(
        P { instRelease, 1 }, "Instrument Release", juce::NormalisableRange<float>(-1.0f, 1.0f, 0.01f), 0.0f,
        juce::AudioParameterFloatAttributes().withStringFromValueFunction(signedPercentString)));
    list.push_back(std::make_unique<juce::AudioParameterFloat>(
        P { instCutoff, 1 }, "Instrument Cutoff", juce::NormalisableRange<float>(-1.0f, 1.0f, 0.01f), 0.0f,
        juce::AudioParameterFloatAttributes().withStringFromValueFunction(signedPercentString)));
    list.push_back(std::make_unique<juce::AudioParameterFloat>(
        P { instResonance, 1 }, "Instrument Resonance", juce::NormalisableRange<float>(-1.0f, 1.0f, 0.01f), 0.0f,
        juce::AudioParameterFloatAttributes().withStringFromValueFunction(signedPercentString)));

    list.push_back(std::make_unique<juce::AudioParameterBool>(
        P { eqEnabled, 1 }, "EQ Enabled", false));
    list.push_back(std::make_unique<juce::AudioParameterFloat>(
        P { eqLowCutHz, 1 }, "EQ Low Cut", logRange(20.0f, 500.0f, 0.3f), 20.0f,
        juce::AudioParameterFloatAttributes().withStringFromValueFunction(freqString)));
    list.push_back(std::make_unique<juce::AudioParameterFloat>(
        P { eqLowDb, 1 }, "EQ Low Gain", juce::NormalisableRange<float>(-12.0f, 12.0f, 0.1f), 0.0f,
        juce::AudioParameterFloatAttributes().withLabel("dB")));
    list.push_back(std::make_unique<juce::AudioParameterFloat>(
        P { eqMidFreq, 1 }, "EQ Mid Freq", logRange(200.0f, 6000.0f, 0.3f), 1200.0f,
        juce::AudioParameterFloatAttributes().withStringFromValueFunction(freqString)));
    list.push_back(std::make_unique<juce::AudioParameterFloat>(
        P { eqMidDb, 1 }, "EQ Mid Gain", juce::NormalisableRange<float>(-12.0f, 12.0f, 0.1f), 0.0f,
        juce::AudioParameterFloatAttributes().withLabel("dB")));
    list.push_back(std::make_unique<juce::AudioParameterFloat>(
        P { eqHighDb, 1 }, "EQ High Gain", juce::NormalisableRange<float>(-12.0f, 12.0f, 0.1f), 0.0f,
        juce::AudioParameterFloatAttributes().withLabel("dB")));
    list.push_back(std::make_unique<juce::AudioParameterFloat>(
        P { eqHighCutHz, 1 }, "EQ High Cut", logRange(1500.0f, 20000.0f, 0.35f), 20000.0f,
        juce::AudioParameterFloatAttributes().withStringFromValueFunction(freqString)));

    list.push_back(std::make_unique<juce::AudioParameterChoice>(
        P { polyMode, 1 }, "Voicing", juce::StringArray { "Poly", "Mono" }, 0));
    list.push_back(std::make_unique<juce::AudioParameterBool>(
        P { legato, 1 }, "Legato", false));
    list.push_back(std::make_unique<juce::AudioParameterFloat>(
        P { glideMs, 1 }, "Glide Time", logRange(0.0f, 500.0f, 0.35f), 0.0f,
        juce::AudioParameterFloatAttributes().withLabel("ms")));

    // Modulation Matrix (8 slots; default: Slot 0 = Velocity -> Gain +100%, others Off)
    const auto srcChoices = modSourceChoices();
    const auto dstChoices = modTargetChoices();
    for (int i = 0; i < maxModSlots; ++i)
    {
        const int defSrc = (i == 0) ? (int) ModSource::Velocity : (int) ModSource::Off;
        const int defDst = (i == 0) ? (int) ModTarget::Gain : (int) ModTarget::Off;
        const float defAmt = (i == 0) ? 1.0f : 0.0f;
        const juce::String idxLabel = juce::String(i + 1);
        list.push_back(std::make_unique<juce::AudioParameterChoice>(
            P { modSlotSrc[(size_t) i], 1 }, "Mod " + idxLabel + " Source", srcChoices, defSrc,
            juce::AudioParameterChoiceAttributes().withMeta(true)));
        list.push_back(std::make_unique<juce::AudioParameterChoice>(
            P { modSlotDst[(size_t) i], 1 }, "Mod " + idxLabel + " Target", dstChoices, defDst,
            juce::AudioParameterChoiceAttributes().withMeta(true)));
        list.push_back(std::make_unique<juce::AudioParameterFloat>(
            P { modSlotAmt[(size_t) i], 1 }, "Mod " + idxLabel + " Amount",
            juce::NormalisableRange<float>(-1.0f, 1.0f, 0.01f), defAmt,
            juce::AudioParameterFloatAttributes().withMeta(true).withStringFromValueFunction(signedPercentString)));
    }

    const auto shapeChoices = lfoShapeChoices();
    const auto divChoices = lfoSyncDivChoices();

    // LFO 1
    list.push_back(std::make_unique<juce::AudioParameterChoice>(
        P { lfo1Shape, 1 }, "LFO 1 Shape", shapeChoices, (int) LfoWaveform::Sine));
    list.push_back(std::make_unique<juce::AudioParameterBool>(
        P { lfo1Sync, 1 }, "LFO 1 Sync", false));
    list.push_back(std::make_unique<juce::AudioParameterFloat>(
        P { lfo1Rate, 1 }, "LFO 1 Rate", logRange(0.05f, 30.0f, 0.28f), 1.5f,
        juce::AudioParameterFloatAttributes().withLabel("Hz")));
    list.push_back(std::make_unique<juce::AudioParameterChoice>(
        P { lfo1SyncDiv, 1 }, "LFO 1 Div", divChoices, (int) LfoSyncDiv::Quarter));
    list.push_back(std::make_unique<juce::AudioParameterFloat>(
        P { lfo1Depth, 1 }, "LFO 1 Depth", juce::NormalisableRange<float>(0.0f, 1.0f, 0.01f), 1.0f,
        juce::AudioParameterFloatAttributes().withStringFromValueFunction(percentString)));
    list.push_back(std::make_unique<juce::AudioParameterFloat>(
        P { lfo1Delay, 1 }, "LFO 1 Delay", logRange(0.0f, 5.0f, 0.30f), 0.0f,
        juce::AudioParameterFloatAttributes().withLabel("s")));
    list.push_back(std::make_unique<juce::AudioParameterFloat>(
        P { lfo1Fade, 1 }, "LFO 1 Fade", logRange(0.0f, 5.0f, 0.30f), 0.0f,
        juce::AudioParameterFloatAttributes().withLabel("s")));
    list.push_back(std::make_unique<juce::AudioParameterFloat>(
        P { lfo1Phase, 1 }, "LFO 1 Phase", juce::NormalisableRange<float>(0.0f, 360.0f, 1.0f), 0.0f,
        juce::AudioParameterFloatAttributes().withLabel("deg")));
    list.push_back(std::make_unique<juce::AudioParameterBool>(
        P { lfo1Retrig, 1 }, "LFO 1 Retrig", false));

    // LFO 2
    list.push_back(std::make_unique<juce::AudioParameterChoice>(
        P { lfo2Shape, 1 }, "LFO 2 Shape", shapeChoices, (int) LfoWaveform::Triangle));
    list.push_back(std::make_unique<juce::AudioParameterBool>(
        P { lfo2Sync, 1 }, "LFO 2 Sync", false));
    list.push_back(std::make_unique<juce::AudioParameterFloat>(
        P { lfo2Rate, 1 }, "LFO 2 Rate", logRange(0.05f, 30.0f, 0.28f), 4.0f,
        juce::AudioParameterFloatAttributes().withLabel("Hz")));
    list.push_back(std::make_unique<juce::AudioParameterChoice>(
        P { lfo2SyncDiv, 1 }, "LFO 2 Div", divChoices, (int) LfoSyncDiv::Eighth));
    list.push_back(std::make_unique<juce::AudioParameterFloat>(
        P { lfo2Depth, 1 }, "LFO 2 Depth", juce::NormalisableRange<float>(0.0f, 1.0f, 0.01f), 1.0f,
        juce::AudioParameterFloatAttributes().withStringFromValueFunction(percentString)));
    list.push_back(std::make_unique<juce::AudioParameterFloat>(
        P { lfo2Delay, 1 }, "LFO 2 Delay", logRange(0.0f, 5.0f, 0.30f), 0.0f,
        juce::AudioParameterFloatAttributes().withLabel("s")));
    list.push_back(std::make_unique<juce::AudioParameterFloat>(
        P { lfo2Fade, 1 }, "LFO 2 Fade", logRange(0.0f, 5.0f, 0.30f), 0.0f,
        juce::AudioParameterFloatAttributes().withLabel("s")));
    list.push_back(std::make_unique<juce::AudioParameterFloat>(
        P { lfo2Phase, 1 }, "LFO 2 Phase", juce::NormalisableRange<float>(0.0f, 360.0f, 1.0f), 0.0f,
        juce::AudioParameterFloatAttributes().withLabel("deg")));
    list.push_back(std::make_unique<juce::AudioParameterBool>(
        P { lfo2Retrig, 1 }, "LFO 2 Retrig", false));

    // Sample & Hold
    list.push_back(std::make_unique<juce::AudioParameterBool>(
        P { shSync, 1 }, "S&H Sync", false));
    list.push_back(std::make_unique<juce::AudioParameterFloat>(
        P { shRate, 1 }, "S&H Rate", logRange(0.05f, 30.0f, 0.28f), 4.0f,
        juce::AudioParameterFloatAttributes().withLabel("Hz")));
    list.push_back(std::make_unique<juce::AudioParameterChoice>(
        P { shSyncDiv, 1 }, "S&H Div", divChoices, (int) LfoSyncDiv::Eighth));
    list.push_back(std::make_unique<juce::AudioParameterFloat>(
        P { shDepth, 1 }, "S&H Depth", juce::NormalisableRange<float>(0.0f, 1.0f, 0.01f), 1.0f,
        juce::AudioParameterFloatAttributes().withStringFromValueFunction(percentString)));
    list.push_back(std::make_unique<juce::AudioParameterFloat>(
        P { shSmooth, 1 }, "S&H Smooth", juce::NormalisableRange<float>(0.0f, 1.0f, 0.01f), 0.0f,
        juce::AudioParameterFloatAttributes().withStringFromValueFunction(percentString)));
    list.push_back(std::make_unique<juce::AudioParameterFloat>(
        P { shDelay, 1 }, "S&H Delay", logRange(0.0f, 5.0f, 0.30f), 0.0f,
        juce::AudioParameterFloatAttributes().withLabel("s")));
    list.push_back(std::make_unique<juce::AudioParameterBool>(
        P { shRetrig, 1 }, "S&H Retrig", false));

    return { list.begin(), list.end() };
}

struct CachedAtomics
{
    std::atomic<float>* mode = nullptr;
    std::atomic<float>* volumeDb = nullptr;
    std::atomic<float>* pan = nullptr;
    std::atomic<float>* stereoWidth = nullptr;
    std::atomic<float>* softClip = nullptr;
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
    std::atomic<float>* oneshotFadeIn = nullptr;
    std::atomic<float>* oneshotFadeOut = nullptr;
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

    std::array<std::atomic<float>*, maxModSlots> modSrc {};
    std::array<std::atomic<float>*, maxModSlots> modDst {};
    std::array<std::atomic<float>*, maxModSlots> modAmt {};

    std::atomic<float>* lfo1Shape = nullptr;
    std::atomic<float>* lfo1Sync = nullptr;
    std::atomic<float>* lfo1Rate = nullptr;
    std::atomic<float>* lfo1SyncDiv = nullptr;
    std::atomic<float>* lfo1Depth = nullptr;
    std::atomic<float>* lfo1Delay = nullptr;
    std::atomic<float>* lfo1Fade = nullptr;
    std::atomic<float>* lfo1Phase = nullptr;
    std::atomic<float>* lfo1Retrig = nullptr;

    std::atomic<float>* lfo2Shape = nullptr;
    std::atomic<float>* lfo2Sync = nullptr;
    std::atomic<float>* lfo2Rate = nullptr;
    std::atomic<float>* lfo2SyncDiv = nullptr;
    std::atomic<float>* lfo2Depth = nullptr;
    std::atomic<float>* lfo2Delay = nullptr;
    std::atomic<float>* lfo2Fade = nullptr;
    std::atomic<float>* lfo2Phase = nullptr;
    std::atomic<float>* lfo2Retrig = nullptr;

    std::atomic<float>* shSync = nullptr;
    std::atomic<float>* shRate = nullptr;
    std::atomic<float>* shSyncDiv = nullptr;
    std::atomic<float>* shDepth = nullptr;
    std::atomic<float>* shSmooth = nullptr;
    std::atomic<float>* shDelay = nullptr;
    std::atomic<float>* shRetrig = nullptr;

    void bind(juce::AudioProcessorValueTreeState& apvts) noexcept
    {
        mode = apvts.getRawParameterValue(params::mode);
        volumeDb = apvts.getRawParameterValue(params::volumeDb);
        pan = apvts.getRawParameterValue(params::pan);
        stereoWidth = apvts.getRawParameterValue(params::stereoWidth);
        softClip = apvts.getRawParameterValue(params::softClip);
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
        oneshotFadeIn = apvts.getRawParameterValue(params::oneshotFadeIn);
        oneshotFadeOut = apvts.getRawParameterValue(params::oneshotFadeOut);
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

        for (int i = 0; i < maxModSlots; ++i)
        {
            modSrc[(size_t) i] = apvts.getRawParameterValue(params::modSlotSrc[(size_t) i]);
            modDst[(size_t) i] = apvts.getRawParameterValue(params::modSlotDst[(size_t) i]);
            modAmt[(size_t) i] = apvts.getRawParameterValue(params::modSlotAmt[(size_t) i]);
        }
        lfo1Shape = apvts.getRawParameterValue(params::lfo1Shape);
        lfo1Sync = apvts.getRawParameterValue(params::lfo1Sync);
        lfo1Rate = apvts.getRawParameterValue(params::lfo1Rate);
        lfo1SyncDiv = apvts.getRawParameterValue(params::lfo1SyncDiv);
        lfo1Depth = apvts.getRawParameterValue(params::lfo1Depth);
        lfo1Delay = apvts.getRawParameterValue(params::lfo1Delay);
        lfo1Fade = apvts.getRawParameterValue(params::lfo1Fade);
        lfo1Phase = apvts.getRawParameterValue(params::lfo1Phase);
        lfo1Retrig = apvts.getRawParameterValue(params::lfo1Retrig);

        lfo2Shape = apvts.getRawParameterValue(params::lfo2Shape);
        lfo2Sync = apvts.getRawParameterValue(params::lfo2Sync);
        lfo2Rate = apvts.getRawParameterValue(params::lfo2Rate);
        lfo2SyncDiv = apvts.getRawParameterValue(params::lfo2SyncDiv);
        lfo2Depth = apvts.getRawParameterValue(params::lfo2Depth);
        lfo2Delay = apvts.getRawParameterValue(params::lfo2Delay);
        lfo2Fade = apvts.getRawParameterValue(params::lfo2Fade);
        lfo2Phase = apvts.getRawParameterValue(params::lfo2Phase);
        lfo2Retrig = apvts.getRawParameterValue(params::lfo2Retrig);

        shSync = apvts.getRawParameterValue(params::shSync);
        shRate = apvts.getRawParameterValue(params::shRate);
        shSyncDiv = apvts.getRawParameterValue(params::shSyncDiv);
        shDepth = apvts.getRawParameterValue(params::shDepth);
        shSmooth = apvts.getRawParameterValue(params::shSmooth);
        shDelay = apvts.getRawParameterValue(params::shDelay);
        shRetrig = apvts.getRawParameterValue(params::shRetrig);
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
        r.stereoWidth = std::clamp(load(stereoWidth, 0.0f), 0.0f, 1.0f);
        r.softClip = load(softClip, 1.0f) >= 0.5f;
        r.tuneSemitones = load(tuneSemitones, 0.0f);
        r.fineCents = load(fineCents, 0.0f);
        r.rootNoteOverride = (int) std::lround(load(rootNoteOverride, -1.0f));
        r.filterMode = (PlayFilterMode) std::clamp((int) std::lround(load(filterMode, 1.0f)), 0, 4);
        r.filterCutoffHz = load(filterCutoff, 20000.0f);
        r.filterResonance = load(filterResonance, 0.0f);
        r.velSens = load(velSens, 1.0f);
        r.aftertouchDepth = load(aftertouchDepth, 1.0f);
        r.modWheelDepth = load(modWheelDepth, 1.0f);
        r.pitchBendRange = load(pitchBendRange, 2.0f);
        r.startPos = load(startPos, 0.0f);
        r.endPos = load(endPos, 1.0f);
        r.startRand = load(startRand, 0.0f);
        r.oneshotFadeIn = std::clamp(load(oneshotFadeIn, 0.0f), 0.0f, 0.5f);
        r.oneshotFadeOut = std::clamp(load(oneshotFadeOut, 0.0f), 0.0f, 0.5f);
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

        for (int i = 0; i < maxModSlots; ++i)
        {
            const int defSrc = (i == 0) ? (int) ModSource::Velocity : 0;
            const int defDst = (i == 0) ? (int) ModTarget::Gain : 0;
            const float defAmt = (i == 0) ? 1.0f : 0.0f;
            r.modSlots[(size_t) i].source = (ModSource) std::clamp((int) std::lround(load(modSrc[(size_t) i], (float) defSrc)), 0, 7);
            r.modSlots[(size_t) i].target = (ModTarget) std::clamp((int) std::lround(load(modDst[(size_t) i], (float) defDst)), 0, modTargetCount - 1);
            r.modSlots[(size_t) i].amount = std::clamp(load(modAmt[(size_t) i], defAmt), -1.0f, 1.0f);
        }

        r.lfo1.shape = (LfoWaveform) std::clamp((int) std::lround(load(lfo1Shape, 0.0f)), 0, 4);
        r.lfo1.sync = load(lfo1Sync, 0.0f) >= 0.5f;
        r.lfo1.rateHz = load(lfo1Rate, 1.5f);
        r.lfo1.syncDiv = (LfoSyncDiv) std::clamp((int) std::lround(load(lfo1SyncDiv, 4.0f)), 0, 9);
        r.lfo1.depth = load(lfo1Depth, 1.0f);
        r.lfo1.delaySec = load(lfo1Delay, 0.0f);
        r.lfo1.fadeSec = load(lfo1Fade, 0.0f);
        r.lfo1.phaseDeg = load(lfo1Phase, 0.0f);
        r.lfo1.retrigger = load(lfo1Retrig, 0.0f) >= 0.5f;

        r.lfo2.shape = (LfoWaveform) std::clamp((int) std::lround(load(lfo2Shape, 1.0f)), 0, 4);
        r.lfo2.sync = load(lfo2Sync, 0.0f) >= 0.5f;
        r.lfo2.rateHz = load(lfo2Rate, 4.0f);
        r.lfo2.syncDiv = (LfoSyncDiv) std::clamp((int) std::lround(load(lfo2SyncDiv, 5.0f)), 0, 9);
        r.lfo2.depth = load(lfo2Depth, 1.0f);
        r.lfo2.delaySec = load(lfo2Delay, 0.0f);
        r.lfo2.fadeSec = load(lfo2Fade, 0.0f);
        r.lfo2.phaseDeg = load(lfo2Phase, 0.0f);
        r.lfo2.retrigger = load(lfo2Retrig, 0.0f) >= 0.5f;

        r.sh.sync = load(shSync, 0.0f) >= 0.5f;
        r.sh.rateHz = load(shRate, 4.0f);
        r.sh.syncDiv = (LfoSyncDiv) std::clamp((int) std::lround(load(shSyncDiv, 5.0f)), 0, 9);
        r.sh.depth = load(shDepth, 1.0f);
        r.sh.smooth = load(shSmooth, 0.0f);
        r.sh.delaySec = load(shDelay, 0.0f);
        r.sh.retrigger = load(shRetrig, 0.0f) >= 0.5f;
        return r;
    }
};

} // namespace sonicator::play::params
