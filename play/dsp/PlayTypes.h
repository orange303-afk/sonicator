#pragma once
#include "core/audio/FormatRegistry.h"
#include "core/sampler/InstrumentArticulation.h"
#include "core/sampler/SamplerTypes.h"
#include <juce_core/juce_core.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <memory>
#include <vector>

namespace sonicator::play {

inline constexpr int maxPlayVoices = 64;
inline constexpr int maxPlaySlices = 64;
inline constexpr int maxEnvelopeNodes = 8;
inline constexpr int maxPlayheadTelemetry = 8;
inline constexpr int waveformOverviewBuckets = 1024;
inline constexpr int maxModSlots = 8;

enum class PlayMode : int
{
    Oneshot = 0,
    Loop = 1,
    Slice = 2,
    Instrument = 3
};

enum class ModSource : int
{
    Off = 0,
    Velocity = 1,
    ModWheel = 2,
    Aftertouch = 3,
    Random = 4,
    Lfo1 = 5,
    Lfo2 = 6,
    SampleAndHold = 7
};

enum class ModTarget : int
{
    Off = 0,
    Pitch = 1,
    Pan = 2,
    Cutoff = 3,
    Resonance = 4,
    SampleStart = 5,
    LoopPos = 6,
    Xfade = 7,
    Gain = 8,
    Lfo1Speed = 9,
    Lfo1Depth = 10,
    Lfo2Speed = 11,
    Lfo2Depth = 12
};
inline constexpr int modTargetCount = 13;

enum class LfoWaveform : int
{
    Sine = 0,
    Triangle = 1,
    SawUp = 2,
    SawDown = 3,
    Square = 4
};

enum class LfoSyncDiv : int
{
    Bar4 = 0,
    Bar2 = 1,
    Bar1 = 2,
    Half = 3,
    Quarter = 4,
    Eighth = 5,
    EighthT = 6,
    Sixteenth = 7,
    SixteenthT = 8,
    ThirtySecond = 9
};

inline double lfoSyncDivBeats(LfoSyncDiv div) noexcept
{
    switch (div)
    {
        case LfoSyncDiv::Bar4:         return 16.0;
        case LfoSyncDiv::Bar2:         return 8.0;
        case LfoSyncDiv::Bar1:         return 4.0;
        case LfoSyncDiv::Half:         return 2.0;
        case LfoSyncDiv::Quarter:      return 1.0;
        case LfoSyncDiv::Eighth:       return 0.5;
        case LfoSyncDiv::EighthT:      return 1.0 / 3.0;
        case LfoSyncDiv::Sixteenth:    return 0.25;
        case LfoSyncDiv::SixteenthT:   return 1.0 / 6.0;
        case LfoSyncDiv::ThirtySecond: return 0.125;
    }
    return 1.0;
}

inline float resolveLfoRateHz(bool sync, float rateHz, LfoSyncDiv div, double hostBpm) noexcept
{
    if (! sync)
        return std::clamp(rateHz, 0.05f, 30.0f);
    const double bpm = std::clamp(std::isfinite(hostBpm) && hostBpm > 0.0 ? hostBpm : 120.0, 20.0, 300.0);
    return (float) std::clamp((bpm / 60.0) / lfoSyncDivBeats(div), 0.02, 40.0);
}

inline bool isModTargetAvailableInMode(ModTarget target, PlayMode mode) noexcept
{
    switch (target)
    {
        case ModTarget::Off:         return true;
        case ModTarget::Pitch:
        case ModTarget::Pan:
        case ModTarget::Cutoff:
        case ModTarget::Resonance:
        case ModTarget::Gain:
        case ModTarget::Lfo1Speed:
        case ModTarget::Lfo1Depth:
        case ModTarget::Lfo2Speed:
        case ModTarget::Lfo2Depth:  return true;
        case ModTarget::SampleStart: return mode == PlayMode::Oneshot;
        case ModTarget::LoopPos:
        case ModTarget::Xfade:       return mode == PlayMode::Loop;
    }
    return false;
}

struct ModSlotParams
{
    ModSource source = ModSource::Off;
    ModTarget target = ModTarget::Off;
    float amount = 0.0f; // -1..+1
};

inline std::array<ModSlotParams, maxModSlots> makeDefaultModSlots() noexcept
{
    std::array<ModSlotParams, maxModSlots> slots {};
    slots[0] = { ModSource::Velocity, ModTarget::Gain, 1.0f };
    return slots;
}

struct LfoParams
{
    LfoWaveform shape = LfoWaveform::Sine;
    bool sync = false;
    float rateHz = 1.5f;
    LfoSyncDiv syncDiv = LfoSyncDiv::Quarter;
    float depth = 1.0f;
    float delaySec = 0.0f;
    float fadeSec = 0.0f;
    float phaseDeg = 0.0f;
    bool retrigger = false;
};

struct ShParams
{
    bool sync = false;
    float rateHz = 4.0f;
    LfoSyncDiv syncDiv = LfoSyncDiv::Eighth;
    float depth = 1.0f;
    float smooth = 0.0f;
    float delaySec = 0.0f;
    bool retrigger = false;
};

enum class LoopDirection : int
{
    Forward = 0,
    PingPong = 1,
    Sustain = 2
};

enum class StartModSource : int
{
    Lfo = 0,
    Velocity = 1,
    ModWheel = 2,
    Aftertouch = 3
};

struct TransientPoint
{
    int64_t frame = 0;
    float strength = 0.0f;
};

struct TransientNoveltyCurve
{
    std::vector<TransientPoint> points;
    float maxStrength = 0.0f;
    float meanStrength = 0.0f;
    int64_t totalFrames = 0;
    int sampleRate = 44100;
};

enum class PlayFilterMode : int
{
    Off = 0,
    LowPass12 = 1,
    LowPass24 = 2,
    HighPass12 = 3,
    BandPass12 = 4
};

// Multi-point breakpoint envelope drawn directly on the waveform. POD fixed-size storage so
// snapshots can be read on the audio thread with zero allocations.
struct EnvelopeNode
{
    float timeNorm = 0.0f;  // 0..1 monotonically non-decreasing
    float level = 1.0f;     // 0..1 linear gain
    float curve = 0.0f;     // -1..+1 tension bend between this node and the next
};

struct EnvelopeCurve
{
    std::array<EnvelopeNode, maxEnvelopeNodes> nodes {};
    int count = 0;

    static EnvelopeCurve makeDefaultOneshot() noexcept
    {
        EnvelopeCurve c;
        c.count = 4;
        c.nodes[0] = { 0.000f, 0.00f, 0.0f };
        c.nodes[1] = { 0.008f, 1.00f, 0.0f };
        c.nodes[2] = { 0.720f, 1.00f, 0.0f };
        c.nodes[3] = { 1.000f, 0.00f, 0.0f };
        return c;
    }

    static EnvelopeCurve makeDefaultLoop() noexcept
    {
        EnvelopeCurve c;
        c.count = 4;
        c.nodes[0] = { 0.000f, 0.00f, 0.0f };
        c.nodes[1] = { 0.020f, 1.00f, 0.0f };
        c.nodes[2] = { 0.850f, 0.90f, 0.0f };
        c.nodes[3] = { 1.000f, 0.00f, 0.0f };
        return c;
    }

    static EnvelopeCurve makeDefaultSlice() noexcept
    {
        EnvelopeCurve c;
        c.count = 4;
        c.nodes[0] = { 0.000f, 0.00f, 0.0f };
        c.nodes[1] = { 0.006f, 1.00f, 0.0f };
        c.nodes[2] = { 0.800f, 0.95f, 0.0f };
        c.nodes[3] = { 1.000f, 0.00f, 0.0f };
        return c;
    }

    void sanitise() noexcept
    {
        count = std::clamp(count, 2, maxEnvelopeNodes);
        for (int i = 0; i < count; ++i)
        {
            auto& n = nodes[(size_t) i];
            n.timeNorm = std::isfinite(n.timeNorm) ? std::clamp(n.timeNorm, 0.0f, 1.0f) : 0.0f;
            n.level = std::isfinite(n.level) ? std::clamp(n.level, 0.0f, 1.0f) : 0.0f;
            n.curve = std::isfinite(n.curve) ? std::clamp(n.curve, -1.0f, 1.0f) : 0.0f;
            if (i > 0 && n.timeNorm < nodes[(size_t) (i - 1)].timeNorm)
                n.timeNorm = nodes[(size_t) (i - 1)].timeNorm;
        }
        nodes[0].timeNorm = 0.0f;
        nodes[(size_t) (count - 1)].timeNorm = 1.0f;
    }

    float evaluate(float t) const noexcept
    {
        if (count <= 0) return 1.0f;
        if (count == 1) return nodes[0].level;
        const float tc = std::clamp(t, 0.0f, 1.0f);
        if (tc <= nodes[0].timeNorm) return nodes[0].level;
        if (tc >= nodes[(size_t) (count - 1)].timeNorm) return nodes[(size_t) (count - 1)].level;
        for (int i = 0; i + 1 < count; ++i)
        {
            const auto& a = nodes[(size_t) i];
            const auto& b = nodes[(size_t) (i + 1)];
            if (tc <= b.timeNorm)
            {
                const float span = b.timeNorm - a.timeNorm;
                if (span <= 1e-6f) return b.level;
                float u = (tc - a.timeNorm) / span;
                if (std::abs(a.curve) > 1e-4f)
                {
                    const float exp = std::pow(2.0f, a.curve * 2.0f);
                    u = std::pow(std::clamp(u, 0.0f, 1.0f), exp);
                }
                return a.level + (b.level - a.level) * u;
            }
        }
        return nodes[(size_t) (count - 1)].level;
    }
};

struct OneshotMseg
{
    bool enabled = false;
    ModTarget target = ModTarget::Pitch;
    float depth = 1.0f;
    EnvelopeCurve curve = [] {
        EnvelopeCurve c;
        c.count = 2;
        c.nodes[0] = {0, 0.5f, 0};
        c.nodes[1] = {1, 0.5f, 0};
        return c;
    }();

    void validate() noexcept
    {
        const auto id = (int)target;
        if (id < (int)ModTarget::Pitch || id >= modTargetCount ||
            target == ModTarget::LoopPos || target == ModTarget::Xfade || target == ModTarget::SampleStart ||
            !std::isfinite(depth) || curve.count < 2 || curve.count > maxEnvelopeNodes)
        {
            *this = OneshotMseg{};
            return;
        }
        depth = std::clamp(depth, -1.0f, 1.0f);
        curve.sanitise();
    }

    float modulation(ModTarget destination, float value) const noexcept
    {
        return enabled && target == destination ? value : 0.0f;
    }
};

struct SliceRegion
{
    int64_t startFrame = 0;
    int64_t endFrame = 0;
    EnvelopeCurve envelope = EnvelopeCurve::makeDefaultSlice();
};

// Immutable slice table published atomically to the audio thread.
struct SliceTableSnapshot
{
    std::array<SliceRegion, maxPlaySlices> slices {};
    int count = 0;
    OneshotMseg mseg;
    EnvelopeCurve singleSampleEnvelope = EnvelopeCurve::makeDefaultOneshot();
};

struct PlayZone
{
    int sourceIndex = -1;
    int keyLow = 0, keyHigh = 127;
    int velocityLow = 0, velocityHigh = 127;
    int rootKey = 60;
    double tuningCents = 0.0;
    double attenuationDb = 0.0;
    double pan = 0.0;
    int64_t startFrame = 0;
    int64_t endFrame = 0;
    int64_t loopStart = 0;
    int64_t loopEnd = 0;
    bool looping = false;
    bool oneShot = false;
    InstrumentArticulation articulation;
};

struct PlaySubItem
{
    int index = 0;
    juce::String name;
    juce::String detail;    // e.g. "C2–F3" or "44.1k · 1.2s" or "Bank 128"
    bool isProgram = false; // true = SF2/KRZ program (reloads bank preset), false = zone/slot
    int keyLow = 0;
    int keyHigh = 127;
    int sourceIndex = -1;
};

struct PlayCatalogMeta
{
    struct TagChip
    {
        int64_t id = 0;
        juce::String name;
        uint32_t colour = 0xffd97706u;
    };

    bool fromCatalog = false;
    int detectedRootMidi = -1;      // -1 = unknown
    double detectedPitchCents = 0.0;
    double detectedBpm = 0.0;
    bool hasBpm = false;
    juce::String detectedKey;
    juce::String detectedType;
    juce::String detectedStructure;
    juce::String detectedGenre;
    bool starred = false;

    int sampleRate = 0;
    int channels = 0;
    int bitDepth = 0;
    double durationSec = 0.0;
    double peakDb = -100.0;
    double rmsDb = -100.0;
    bool hasPeakRms = false;
    double spectralCentroid = 0.0;
    double spectralRolloff = 0.0;
    double spectralFlatness = 0.0;
    std::vector<TagChip> tags;
};

struct WaveformPeaks
{
    std::vector<float> minPeaks;
    std::vector<float> maxPeaks;
    int64_t totalFrames = 0;

    static WaveformPeaks build(const SampleAudio* audio, int buckets = waveformOverviewBuckets)
    {
        WaveformPeaks out;
        if (audio == nullptr || audio->frames <= 0 || buckets <= 0) return out;
        out.totalFrames = audio->frames;
        const int count = (int) std::min<int64_t>(buckets, audio->frames);
        out.minPeaks.assign((size_t) count, 0.0f);
        out.maxPeaks.assign((size_t) count, 0.0f);
        const bool stereo = audio->channels > 1 && ! audio->right.empty();
        for (int b = 0; b < count; ++b)
        {
            const int64_t f0 = (int64_t) ((double) b * (double) audio->frames / (double) count);
            const int64_t f1 = std::max(f0 + 1, (int64_t) ((double) (b + 1) * (double) audio->frames / (double) count));
            const int64_t step = std::max<int64_t>(1, (f1 - f0) / 256);
            float mn = 1.0f, mx = -1.0f;
            for (int64_t f = f0; f < std::min(f1, audio->frames); f += step)
            {
                const float s = stereo
                    ? 0.5f * (audio->left[(size_t) f] + audio->right[(size_t) f])
                    : audio->left[(size_t) f];
                if (s < mn) mn = s;
                if (s > mx) mx = s;
            }
            if (mn > mx) { mn = 0.0f; mx = 0.0f; }
            out.minPeaks[(size_t) b] = std::clamp(mn, -1.0f, 1.0f);
            out.maxPeaks[(size_t) b] = std::clamp(mx, -1.0f, 1.0f);
        }
        return out;
    }
};

// Fully decoded, immutable asset handed to PlayEngine. Never mutated after publication.
struct LoadedPlayAsset
{
    uint64_t generation = 0;
    juce::File file;
    juce::String displayName;
    juce::String formatLabel;
    FormatKind kind = FormatKind::Unknown;

    bool isInstrument = false;
    bool isTrackerModule = false;
    int subProgramIndex = 0;   // active program for SF2/KRZ, or active slot for tracker
    int selectedSourceIndex = 0;

    PlayCatalogMeta meta;

    // Single-sample / tracker-slot / REX2 audio (also points to previewed source for instruments).
    SampleAudioPtr primaryAudio;
    WaveformPeaks primaryPeaks;
    int nativeRootKey = 60;
    bool hasNativeLoop = false;
    int64_t nativeLoopStart = 0;
    int64_t nativeLoopEnd = 0;
    std::vector<int64_t> nativeSliceStarts;
    double nativeBpm = 0.0;
    int64_t firstNonSilentFrame = 0;
    TransientNoveltyCurve transientNovelty;

    // Instrument sources & zones.
    std::vector<SampleAudioPtr> sources;
    std::vector<WaveformPeaks> sourcePeaks;
    std::vector<PlayZone> zones;

    // Context list items (programs for SF2/KRZ, samples/zones for instruments, slots for trackers).
    std::vector<PlaySubItem> programs;
    std::vector<PlaySubItem> samples;

    juce::StringArray warnings;

    int effectiveRootMidi(int overrideMidi) const noexcept
    {
        if (overrideMidi >= 0 && overrideMidi <= 127) return overrideMidi;
        if (meta.detectedRootMidi >= 0 && meta.detectedRootMidi <= 127) return meta.detectedRootMidi;
        if (nativeRootKey >= 0 && nativeRootKey <= 127) return nativeRootKey;
        return 60;
    }
};

struct PlayRuntimeParams
{
    PlayMode mode = PlayMode::Oneshot;
    float volumeLinear = 1.0f;
    float pan = 0.0f;
    float stereoWidth = 0.0f;
    bool softClip = true;
    float tuneSemitones = 0.0f;
    float fineCents = 0.0f;
    int rootNoteOverride = -1;

    PlayFilterMode filterMode = PlayFilterMode::Off;
    float filterCutoffHz = 20000.0f;
    float filterResonance = 0.0f;

    float velSens = 1.0f;
    float aftertouchDepth = 1.0f;
    float modWheelDepth = 1.0f;
    float pitchBendRange = 2.0f;

    // Oneshot
    float startPos = 0.0f;
    float endPos = 1.0f;
    float startRand = 0.0f;
    float oneshotFadeIn = 0.0f;
    float oneshotFadeOut = 0.0f;
    float startModDepth = 0.0f;
    StartModSource startModSource = StartModSource::Lfo;
    float startModRateHz = 0.5f;
    bool oneshotGate = true;

    // Key-gated amp ADSR (Oneshot & Loop)
    float ampAttackSec = 0.002f;
    float ampDecaySec = 0.25f;
    float ampSustain = 1.0f;
    float ampReleaseSec = 0.15f;

    // Loop (FL-style crossfade)
    float loopStart = 0.0f;
    float loopEnd = 1.0f;
    float loopCrossfade = 0.08f; // fraction of loop length (0..0.5)
    LoopDirection loopDirection = LoopDirection::Forward;
    bool loopSnapZero = true;

    // Slice
    int sliceStartNote = 36;
    bool sliceChoke = true;
    bool sliceGate = true;
    bool sliceContinuous = false;

    // Instrument non-destructive macro offsets (-1..+1)
    float instAttack = 0.0f;
    float instDecay = 0.0f;
    float instSustain = 0.0f;
    float instRelease = 0.0f;
    float instCutoff = 0.0f;
    float instResonance = 0.0f;

    // EQ
    bool eqEnabled = false;
    float eqLowCutHz = 20.0f;
    float eqLowDb = 0.0f;
    float eqMidFreq = 1200.0f;
    float eqMidDb = 0.0f;
    float eqHighDb = 0.0f;
    float eqHighCutHz = 20000.0f;

    // Poly / Legato / Glide
    bool monoMode = false;
    bool legato = false;
    float glideMs = 0.0f;

    // Host tempo & Modulators / Modulation Matrix
    double hostBpm = 120.0;
    LfoParams lfo1 { LfoWaveform::Sine, false, 1.5f, LfoSyncDiv::Quarter, 1.0f, 0.0f, 0.0f, 0.0f, false };
    LfoParams lfo2 { LfoWaveform::Triangle, false, 4.0f, LfoSyncDiv::Eighth, 1.0f, 0.0f, 0.0f, 0.0f, false };
    ShParams sh {};
    std::array<ModSlotParams, maxModSlots> modSlots = makeDefaultModSlots();

    // Optional UI audition hint
    int selectedSlice = 0;
};

struct PlayTelemetrySnapshot
{
    float peakL = 0.0f;
    float peakR = 0.0f;
    int activeVoices = 0;
    int lastNote = -1;
    float lastVelocity = 0.0f;
    float pitchBend = 0.0f;     // -1..+1
    float modWheel = 0.0f;      // 0..1
    float aftertouch = 0.0f;    // 0..1
    uint64_t activeSliceMask = 0;
    std::array<float, maxPlayheadTelemetry> playheads {};
    int playheadCount = 0;
    float modStartNorm = 0.0f;
    float lastTriggerStartNorm = -1.0f;
    float lfo1Phase = 0.0f;
    float lfo1Value = 0.0f;
    float lfo2Phase = 0.0f;
    float lfo2Value = 0.0f;
    float shValue = 0.0f;
    float hostBpm = 120.0f;
};

} // namespace sonicator::play
