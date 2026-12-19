#pragma once
#include "PlayEq.h"
#include "PlayStereoWidener.h"
#include "PlayTptFilter.h"
#include "PlayTypes.h"
#include <juce_audio_basics/juce_audio_basics.h>
#include <array>
#include <atomic>
#include <memory>

namespace sonicator::play {

// Real-time-safe, allocation-free, lock-free 64-voice expressive sampler engine.
// Supports Oneshot, FL-style crossfade Loop, Slice (per-slice editable envelope), and full
// Instrument articulation (SF2/SFZ/EXS/NKI/KRZ/AKP/SXT/XPM).
class PlayEngine
{
public:
    PlayEngine();
    ~PlayEngine();

    void prepare(double sampleRate, int maxBlockSize);
    void release();
    void resetVoices() noexcept;

    // Message-thread publication: swaps atomically and retires previous shared_ptr off-thread.
    void publishAsset(std::shared_ptr<const LoadedPlayAsset> asset);
    void publishSlices(std::shared_ptr<const SliceTableSnapshot> slices);
    void clearAsset();
    void drainRetired(bool forceAll = false);

    // Injects an immediate audition note from the UI thread (bounded lock-free ring).
    void queueUiNoteOn(int note, float velocity) noexcept;
    void queueUiNoteOff(int note) noexcept;
    void queueAllNotesOff() noexcept;

    void setRandomSeed(uint32_t seed) noexcept
    {
        rngState = seed != 0 ? seed : 0x6d2b79f5u;
        shRngState = (seed ^ 0x9e3779b9u) != 0 ? (seed ^ 0x9e3779b9u) : 0x9e3779b9u;
    }

    // Lock-free A440 reference tone toggle (mixed smoothly post-master gain).
    void setRefToneEnabled(bool on) noexcept { refToneEnabled.store(on, std::memory_order_release); }
    bool isRefToneEnabled() const noexcept { return refToneEnabled.load(std::memory_order_acquire); }

    // Audio-thread entry point. Zero allocations, zero locks, zero file/SQLite access.
    void processBlock(juce::AudioBuffer<float>& output,
                      juce::MidiBuffer& midiMessages,
                      const PlayRuntimeParams& params) noexcept;

    PlayTelemetrySnapshot readTelemetry() const noexcept;

    // Live EQ FFT analyzer access (message thread).
    void setEqAnalyzerObserving(bool on) noexcept { eq.setObserving(on); }
    void updateEqSpectrum() noexcept { eq.updateSpectrum(); }
    void readEqSpectrum(std::array<float, PlayEq::spectrumBinCount>& out, bool postEq) const noexcept
    {
        eq.getSpectrum(out, postEq);
    }

private:
    struct Voice
    {
        bool active = false;
        bool releasing = false;
        bool sustained = false;
        bool isInstrument = false;
        bool isSlice = false;
        bool sliceContinuous = false;
        bool isLooping = false;
        bool hasLooped = false;
        bool pingPong = false;
        bool sustainLoop = false;
        bool directionReverse = false;
        bool gate = true;
        int note = 0;
        int baseNote = 60;
        int sliceIndex = -1;
        int exclusiveClass = 0;
        uint64_t age = 0;

        const SampleAudio* audio = nullptr;
        const LoadedPlayAsset* assetOwner = nullptr;
        int64_t startFrame = 0;
        int64_t endFrame = 0;
        int64_t loopStart = 0;
        int64_t loopEnd = 0;
        int64_t cachedRawLoopStart = -1;
        int64_t cachedRawLoopEnd = -1;
        int64_t snappedLoopStart = 0;
        int64_t snappedLoopEnd = 0;
        bool cachedLoopSnap = false;
        double position = 0.0;
        double baseIncrement = 1.0;
        double targetNoteOffsetSemitones = 0.0;
        double currentNoteOffsetSemitones = 0.0;
        double tuningCents = 0.0;
        double elapsedSec = 0.0;
        int64_t framesPlayed = 0;

        float velocity = 1.0f;
        float zoneGain = 1.0f;
        float zonePan = 0.0f;
        float polyAftertouch = 0.0f;
        float microFadeIn = 0.0f;
        float releaseGain = 1.0f;
        float releaseStep = 0.0f;

        // Custom curve (for Oneshot/Loop/Slice)
        EnvelopeCurve customEnv;

        // Instrument articulation & AHDSR states
        InstrumentArticulation artic;
        enum class EnvStage { Delay, Attack, Hold, Decay, Sustain, Release, Done };
        EnvStage ampStage = EnvStage::Done;
        double ampStageTime = 0.0;
        float ampLevel = 0.0f;
        float ampReleaseStart = 0.0f;

        EnvStage modStage = EnvStage::Done;
        double modStageTime = 0.0;
        float modLevel = 0.0f;
        float modReleaseStart = 0.0f;

        double vibPhase = 0.0;
        double modPhase = 0.0;
        bool chokeFade = false;

        // Per-voice modulator & matrix state
        float randUnipolar = 0.0f;
        float randBipolar = 0.0f;
        double lfo1Phase = 0.0;
        double lfo2Phase = 0.0;
        double shPhase = 0.0;
        float shHeld = 0.0f;
        float shSlewed = 0.0f;

        float modPitchSemis = 0.0f;
        float modPan = 0.0f;
        float modCutoffCents = 0.0f;
        float modResonance = 0.0f;
        float modLoopPos = 0.0f;
        float modXfade = 0.0f;
        float modVelGainAmt = 1.0f;
        float modGainMult = 1.0f;
        float modLfo1Speed = 0.0f;
        float modLfo1Depth = 0.0f;
        float modLfo2Speed = 0.0f;
        float modLfo2Depth = 0.0f;
        bool hasVoiceLfo1SpeedMod = false;
        bool hasVoiceLfo2SpeedMod = false;

        PlayTptFilter filter;
    };

    struct UiMidiEvent
    {
        uint8_t type = 0; // 1 = noteOn, 2 = noteOff, 3 = allOff
        uint8_t note = 0;
        float velocity = 0.0f;
    };

    // Bounded retirement queue so audio thread never destroys shared_ptr.
    // Entries are tagged with the audio block epoch and retirement timestamp so a superseded
    // asset/slice table is only destroyed after at least one full audio block completed post-swap
    // (or after 250 ms when the host is stopped / unprepared).
    template <typename T>
    struct RetiredEntry
    {
        std::shared_ptr<const T> ptr;
        uint64_t epoch = 0;
        juce::uint32 retiredAtMs = 0;
    };

    static constexpr int retireCap = 64;
    std::array<RetiredEntry<LoadedPlayAsset>, retireCap> retiredAssets {};
    std::array<RetiredEntry<SliceTableSnapshot>, retireCap> retiredSlices {};
    int retiredAssetCount = 0;
    int retiredSliceCount = 0;
    juce::CriticalSection publishLock;

    std::atomic<uint64_t> audioBlockEpoch { 0 };
    const LoadedPlayAsset* lastRenderedAsset = nullptr;

    std::atomic<const LoadedPlayAsset*> activeAsset { nullptr };
    std::shared_ptr<const LoadedPlayAsset> ownedAsset;

    std::atomic<const SliceTableSnapshot*> activeSlices { nullptr };
    std::shared_ptr<const SliceTableSnapshot> ownedSlices;

    static constexpr int uiQueueCap = 64;
    std::array<UiMidiEvent, uiQueueCap> uiQueue {};
    std::atomic<int> uiWrite { 0 };
    std::atomic<int> uiRead { 0 };

    std::array<Voice, maxPlayVoices> voices {};
    std::array<float, 128> polyAftertouchState {};
    double outputRate = 44100.0;
    uint64_t ageCounter = 0;
    uint32_t rngState = 0x6d2b79f5u;
    uint32_t shRngState = 0x9e3779b9u;

    float pitchBend = 0.0f;         // -1..+1
    float modWheel = 0.0f;          // 0..1
    float channelAftertouch = 0.0f; // 0..1
    bool sustainPedal = false;
    int lastMonoNote = -1;
    static constexpr int monoNoteStackCap = 32;
    std::array<int, monoNoteStackCap> monoHeldNotes {};
    int monoHeldCount = 0;
    double startLfoPhase = 0.0;
    float lastModStartNorm = 0.0f;

    // Global LFO 1 / LFO 2 / S&H modulator state (free-running unless Retrig is enabled)
    double lfo1GlobalPhase = 0.0;
    double lfo2GlobalPhase = 0.0;
    double shGlobalPhase = 0.0;
    float shGlobalHeld = 0.0f;
    float shGlobalSlewed = 0.0f;
    float lastLfo1Val = 0.0f;
    float lastLfo2Val = 0.0f;
    float lastShVal = 0.0f;

    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothGain;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothPan;
    PlayEq eq;
    PlayStereoWidener widener;

    std::atomic<bool> refToneEnabled { false };
    double refTonePhase = 0.0;
    float refToneGain = 0.0f;

    // Lock-free telemetry atomics
    std::atomic<float> telPeakL { 0.0f };
    std::atomic<float> telPeakR { 0.0f };
    std::atomic<int> telVoices { 0 };
    std::atomic<int> telLastNote { -1 };
    std::atomic<float> telLastVel { 0.0f };
    std::atomic<float> telPitchBend { 0.0f };
    std::atomic<float> telModWheel { 0.0f };
    std::atomic<float> telAftertouch { 0.0f };
    std::atomic<uint64_t> telSliceMask { 0 };
    std::array<std::atomic<float>, maxPlayheadTelemetry> telPlayheads {};
    std::atomic<int> telPlayheadCount { 0 };
    std::atomic<float> telModStartNorm { 0.0f };
    std::atomic<float> telLastTriggerStartNorm { -1.0f };
    std::atomic<float> telLfo1Phase { 0.0f };
    std::atomic<float> telLfo1Value { 0.0f };
    std::atomic<float> telLfo2Phase { 0.0f };
    std::atomic<float> telLfo2Value { 0.0f };
    std::atomic<float> telShValue { 0.0f };
    std::atomic<float> telHostBpm { 120.0f };

    float computeStartModNorm(const PlayRuntimeParams& params, float velocity, float polyAt,
                              float randUnipolar, bool includeRandom,
                              bool* outUsedMatrixRandom = nullptr) const noexcept;
    void advanceModulatorsGlobal(const PlayRuntimeParams& params, double dt) noexcept;
    void evaluateVoiceModMatrix(Voice& v, const PlayRuntimeParams& params) const noexcept;

    float nextRandom01() noexcept;
    float nextShRandomBipolar() noexcept;
    void pushMonoNote(int note) noexcept;
    void removeMonoNote(int note) noexcept;
    int allocateVoice() noexcept;
    void handleMidi(const juce::MidiMessage& msg, const LoadedPlayAsset* asset,
                    const SliceTableSnapshot* slices, const PlayRuntimeParams& params) noexcept;
    void triggerNoteOn(int note, float velocity, const LoadedPlayAsset* asset,
                       const SliceTableSnapshot* slices, const PlayRuntimeParams& params) noexcept;
    void triggerNoteOff(int note, const PlayRuntimeParams& params) noexcept;
    void releaseVoice(Voice& v, bool fastChoke) noexcept;
    void chokeGroup(int group) noexcept;
    void renderSliceOfBlock(juce::AudioBuffer<float>& out, int start, int count,
                            const LoadedPlayAsset* asset, const PlayRuntimeParams& params) noexcept;
    static void readHermiteStereo(const SampleAudio& audio, double pos, int64_t lo, int64_t hi,
                                  float& outL, float& outR) noexcept;
    static float advanceAhdsr(Voice::EnvStage& stage, double& stageTime, float& level,
                              float releaseStart, const AhdsrEnvelope& env, double dt) noexcept;
    static float velocityToGain(float vel01, float sens) noexcept;
};

} // namespace sonicator::play
