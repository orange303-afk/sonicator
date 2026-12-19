#include "PlayEngine.h"
#include "PlayTransientDetector.h"
#include <algorithm>
#include <cmath>

namespace sonicator::play {
namespace {
constexpr double kTwoPi = 6.28318530717958647692;
constexpr float kHalfPi = 1.57079632679489661923f;

inline float hermite4(float y0, float y1, float y2, float y3, float t) noexcept
{
    const float c0 = y1;
    const float c1 = 0.5f * (y2 - y0);
    const float c2 = y0 - 2.5f * y1 + 2.0f * y2 - 0.5f * y3;
    const float c3 = 0.5f * (y3 - y0) + 1.5f * (y1 - y2);
    return ((c3 * t + c2) * t + c1) * t + c0;
}

inline float softLimit(float x) noexcept
{
    if (! std::isfinite(x)) return 0.0f;
    const float a = std::abs(x);
    if (a <= 0.98f) return x;
    return std::copysign(0.98f + 0.02f * std::tanh((a - 0.98f) * 20.0f), x);
}

inline AhdsrEnvelope applyMacroEnv(const AhdsrEnvelope& base, const PlayRuntimeParams& p) noexcept
{
    AhdsrEnvelope out = base;
    out.attackSec = std::clamp(base.attackSec * std::pow(2.0f, p.instAttack * 4.0f) + std::max(0.0f, p.instAttack) * 0.25f,
                               0.0005f, 30.0f);
    out.decaySec = std::clamp(base.decaySec * std::pow(2.0f, p.instDecay * 4.0f) + std::max(0.0f, p.instDecay) * 0.4f,
                              0.0f, 30.0f);
    out.sustainLevel = std::clamp(base.sustainLevel + p.instSustain * 0.9f, 0.0f, 1.0f);
    out.releaseSec = std::clamp(base.releaseSec * std::pow(2.0f, p.instRelease * 4.0f) + std::max(0.0f, p.instRelease) * 0.8f,
                                0.004f, 30.0f);
    return out;
}
} // namespace

PlayEngine::PlayEngine()
{
    for (auto& a : telPlayheads) a.store(0.0f, std::memory_order_relaxed);
    ownedSlices = std::make_shared<SliceTableSnapshot>();
    activeSlices.store(ownedSlices.get(), std::memory_order_release);
}

PlayEngine::~PlayEngine()
{
    activeAsset.store(nullptr, std::memory_order_release);
    activeSlices.store(nullptr, std::memory_order_release);
    drainRetired(true);
}

void PlayEngine::prepare(double sampleRate, int)
{
    outputRate = std::max(8000.0, sampleRate);
    smoothGain.reset(outputRate, 0.015);
    smoothPan.reset(outputRate, 0.015);
    smoothGain.setCurrentAndTargetValue(1.0f);
    smoothPan.setCurrentAndTargetValue(0.0f);
    eq.prepare(outputRate);
    resetVoices();
}

void PlayEngine::release()
{
    resetVoices();
}

void PlayEngine::resetVoices() noexcept
{
    for (auto& v : voices)
    {
        v.active = false;
        v.releasing = false;
        v.sustained = false;
        v.audio = nullptr;
        v.assetOwner = nullptr;
        v.filter.reset();
    }
    lastRenderedAsset = nullptr;
    polyAftertouchState.fill(0.0f);
    sustainPedal = false;
    pitchBend = 0.0f;
    modWheel = 0.0f;
    channelAftertouch = 0.0f;
    lastMonoNote = -1;
    monoHeldCount = 0;
    startLfoPhase = 0.0;
    lastModStartNorm = 0.0f;
    telLastTriggerStartNorm.store(-1.0f, std::memory_order_relaxed);
    eq.reset();
}

void PlayEngine::publishAsset(std::shared_ptr<const LoadedPlayAsset> asset)
{
    const juce::ScopedLock sl(publishLock);
    auto previous = std::move(ownedAsset);
    ownedAsset = std::move(asset);
    activeAsset.store(ownedAsset.get(), std::memory_order_release);
    if (previous != nullptr)
    {
        const uint64_t epoch = audioBlockEpoch.load(std::memory_order_acquire);
        const juce::uint32 nowMs = juce::Time::getMillisecondCounter();
        if (retiredAssetCount < retireCap)
        {
            retiredAssets[(size_t) retiredAssetCount++] = { std::move(previous), epoch, nowMs };
        }
        else
        {
            // Queue full: replace oldest entry after checking we won't starve the audio thread.
            retiredAssets[0] = { std::move(previous), epoch, nowMs };
        }
    }
}

void PlayEngine::publishSlices(std::shared_ptr<const SliceTableSnapshot> slices)
{
    const juce::ScopedLock sl(publishLock);
    auto previous = std::move(ownedSlices);
    ownedSlices = std::move(slices);
    activeSlices.store(ownedSlices.get(), std::memory_order_release);
    if (previous != nullptr)
    {
        const uint64_t epoch = audioBlockEpoch.load(std::memory_order_acquire);
        const juce::uint32 nowMs = juce::Time::getMillisecondCounter();
        if (retiredSliceCount < retireCap)
        {
            retiredSlices[(size_t) retiredSliceCount++] = { std::move(previous), epoch, nowMs };
        }
        else
        {
            retiredSlices[0] = { std::move(previous), epoch, nowMs };
        }
    }
}

void PlayEngine::clearAsset()
{
    publishAsset(nullptr);
}

void PlayEngine::drainRetired(bool forceAll)
{
    const juce::ScopedLock sl(publishLock);
    const uint64_t currentEpoch = audioBlockEpoch.load(std::memory_order_acquire);
    const juce::uint32 nowMs = juce::Time::getMillisecondCounter();
    auto ready = [forceAll, currentEpoch, nowMs](uint64_t entryEpoch, juce::uint32 retiredAtMs) noexcept
    {
        if (forceAll) return true;
        if (currentEpoch > entryEpoch) return true;
        return (juce::uint32) (nowMs - retiredAtMs) >= 250u;
    };

    int writeA = 0;
    for (int i = 0; i < retiredAssetCount; ++i)
    {
        auto& entry = retiredAssets[(size_t) i];
        if (entry.ptr == nullptr || ready(entry.epoch, entry.retiredAtMs))
            entry.ptr.reset();
        else
            retiredAssets[(size_t) writeA++] = std::move(entry);
    }
    retiredAssetCount = writeA;

    int writeS = 0;
    for (int i = 0; i < retiredSliceCount; ++i)
    {
        auto& entry = retiredSlices[(size_t) i];
        if (entry.ptr == nullptr || ready(entry.epoch, entry.retiredAtMs))
            entry.ptr.reset();
        else
            retiredSlices[(size_t) writeS++] = std::move(entry);
    }
    retiredSliceCount = writeS;
}

void PlayEngine::queueUiNoteOn(int note, float velocity) noexcept
{
    const int w = uiWrite.load(std::memory_order_relaxed);
    const int next = (w + 1) % uiQueueCap;
    if (next == uiRead.load(std::memory_order_acquire)) return;
    uiQueue[(size_t) w] = { 1, (uint8_t) std::clamp(note, 0, 127), std::clamp(velocity, 0.0f, 1.0f) };
    uiWrite.store(next, std::memory_order_release);
}

void PlayEngine::queueUiNoteOff(int note) noexcept
{
    const int w = uiWrite.load(std::memory_order_relaxed);
    const int next = (w + 1) % uiQueueCap;
    if (next == uiRead.load(std::memory_order_acquire)) return;
    uiQueue[(size_t) w] = { 2, (uint8_t) std::clamp(note, 0, 127), 0.0f };
    uiWrite.store(next, std::memory_order_release);
}

void PlayEngine::queueAllNotesOff() noexcept
{
    const int w = uiWrite.load(std::memory_order_relaxed);
    const int next = (w + 1) % uiQueueCap;
    if (next == uiRead.load(std::memory_order_acquire)) return;
    uiQueue[(size_t) w] = { 3, 0, 0.0f };
    uiWrite.store(next, std::memory_order_release);
}

float PlayEngine::nextRandom01() noexcept
{
    uint32_t x = rngState;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    rngState = x;
    return (float) (x & 0x00ffffffu) / (float) 0x01000000u;
}

void PlayEngine::pushMonoNote(int note) noexcept
{
    removeMonoNote(note);
    if (monoHeldCount < monoNoteStackCap)
        monoHeldNotes[(size_t) monoHeldCount++] = note;
    else
    {
        for (int i = 1; i < monoNoteStackCap; ++i)
            monoHeldNotes[(size_t) (i - 1)] = monoHeldNotes[(size_t) i];
        monoHeldNotes[(size_t) (monoNoteStackCap - 1)] = note;
    }
}

void PlayEngine::removeMonoNote(int note) noexcept
{
    int w = 0;
    for (int i = 0; i < monoHeldCount; ++i)
    {
        if (monoHeldNotes[(size_t) i] != note)
            monoHeldNotes[(size_t) w++] = monoHeldNotes[(size_t) i];
    }
    monoHeldCount = w;
}

float PlayEngine::computeStartModNorm(const PlayRuntimeParams& params, float velocity, float polyAt) const noexcept
{
    const float baseStart = std::clamp(params.startPos, 0.0f, 0.95f);
    const float endNorm = std::clamp(std::max(baseStart + 0.01f, params.endPos), 0.05f, 1.0f);
    const float span = std::max(0.0f, endNorm - baseStart);
    float modVal = 0.0f;
    switch (params.startModSource)
    {
        case StartModSource::Lfo:
            modVal = (float) std::sin(kTwoPi * startLfoPhase) * params.startModDepth * 0.5f * span;
            break;
        case StartModSource::Velocity:
            modVal = std::clamp(velocity, 0.0f, 1.0f) * params.startModDepth * span;
            break;
        case StartModSource::ModWheel:
            modVal = modWheel * params.startModDepth * span;
            break;
        case StartModSource::Aftertouch:
            modVal = std::max(channelAftertouch, std::clamp(polyAt, 0.0f, 1.0f)) * params.startModDepth * span;
            break;
    }
    return std::clamp(baseStart + modVal, 0.0f, std::max(0.0f, endNorm - 0.005f));
}

float PlayEngine::velocityToGain(float vel01, float sens) noexcept
{
    const float v = std::clamp(vel01, 0.0f, 1.0f);
    const float s = std::clamp(sens, 0.0f, 1.0f);
    // Musical square-ish curve blended toward 1.0 as sensitivity decreases.
    const float dynamic = 0.08f + 0.92f * std::pow(v, 1.6f);
    return (1.0f - s) + s * dynamic;
}

int PlayEngine::allocateVoice() noexcept
{
    int oldest = 0;
    uint64_t oldestAge = UINT64_MAX;
    for (int i = 0; i < maxPlayVoices; ++i)
    {
        if (! voices[(size_t) i].active) return i;
        if (voices[(size_t) i].age < oldestAge)
        {
            oldestAge = voices[(size_t) i].age;
            oldest = i;
        }
    }
    return oldest;
}

void PlayEngine::chokeGroup(int group) noexcept
{
    if (group <= 0) return;
    for (auto& v : voices)
    {
        if (v.active && ! v.chokeFade && v.exclusiveClass == group)
            releaseVoice(v, true);
    }
}

void PlayEngine::releaseVoice(Voice& v, bool fastChoke) noexcept
{
    if (! v.active) return;
    if (fastChoke)
    {
        v.chokeFade = true;
        v.releasing = true;
        const float frames = std::max(16.0f, (float) (outputRate * 0.003));
        v.releaseStep = v.releaseGain / frames;
        return;
    }
    if (v.isInstrument || ! v.isSlice)
    {
        if (v.ampStage != Voice::EnvStage::Release && v.ampStage != Voice::EnvStage::Done)
        {
            v.ampStage = Voice::EnvStage::Release;
            v.ampStageTime = 0.0;
            v.ampReleaseStart = v.ampLevel;
        }
        if (v.isInstrument && v.modStage != Voice::EnvStage::Release && v.modStage != Voice::EnvStage::Done)
        {
            v.modStage = Voice::EnvStage::Release;
            v.modStageTime = 0.0;
            v.modReleaseStart = v.modLevel;
        }
        v.releasing = true;
        if (v.sustainLoop) v.isLooping = false;
    }
    else
    {
        v.releasing = true;
        const float relFrames = std::max(32.0f, (float) (outputRate * 0.025));
        v.releaseStep = v.releaseGain / relFrames;
        if (v.sustainLoop) v.isLooping = false;
    }
}

void PlayEngine::triggerNoteOn(int note, float velocity, const LoadedPlayAsset* asset,
                               const SliceTableSnapshot* slices,
                               const PlayRuntimeParams& params) noexcept
{
    if (asset == nullptr) return;
    const float vel01 = std::clamp(velocity, 0.0f, 1.0f);
    if (vel01 <= 0.0f) { triggerNoteOff(note, params); return; }

    telLastNote.store(note, std::memory_order_relaxed);
    telLastVel.store(vel01, std::memory_order_relaxed);

    const bool useInstrument = asset->isInstrument && ! asset->zones.empty();
    if (useInstrument)
    {
        pushMonoNote(note);
        if (params.monoMode && params.legato)
        {
            bool slidAny = false;
            for (auto& existing : voices)
            {
                if (existing.active && existing.isInstrument && ! existing.releasing && ! existing.chokeFade)
                {
                    existing.note = note;
                    existing.targetNoteOffsetSemitones = (double) (note - existing.baseNote);
                    if (params.glideMs <= 0.5f)
                        existing.currentNoteOffsetSemitones = existing.targetNoteOffsetSemitones;
                    slidAny = true;
                }
            }
            if (slidAny)
            {
                lastMonoNote = note;
                return;
            }
        }
        if (params.monoMode)
        {
            for (auto& existing : voices)
                if (existing.active && ! existing.chokeFade)
                    releaseVoice(existing, true);
        }

        const int prevMonoNote = lastMonoNote;
        const int velMidi = std::clamp((int) std::lround(vel01 * 127.0f), 1, 127);
        for (const auto& zone : asset->zones)
        {
            if (note < zone.keyLow || note > zone.keyHigh) continue;
            if (velMidi < zone.velocityLow || velMidi > zone.velocityHigh) continue;
            if (zone.sourceIndex < 0 || zone.sourceIndex >= (int) asset->sources.size()) continue;
            const SampleAudio* src = asset->sources[(size_t) zone.sourceIndex].get();
            if (src == nullptr || src->frames <= 0) continue;

            if (zone.articulation.exclusiveClass > 0)
                chokeGroup(zone.articulation.exclusiveClass);

            const int idx = allocateVoice();
            Voice& v = voices[(size_t) idx];
            v = Voice {};
            v.active = true;
            v.isInstrument = true;
            v.audio = src;
            v.assetOwner = asset;
            v.note = note;
            v.baseNote = note;
            v.age = ++ageCounter;
            v.exclusiveClass = zone.articulation.exclusiveClass;
            v.velocity = vel01;
            v.polyAftertouch = polyAftertouchState[(size_t) note];
            v.startFrame = std::clamp<int64_t>(zone.startFrame, 0, src->frames - 1);
            v.endFrame = zone.endFrame > v.startFrame ? std::min(zone.endFrame, src->frames) : src->frames;
            v.position = (double) v.startFrame;
            v.loopStart = std::clamp<int64_t>(zone.loopStart, v.startFrame, v.endFrame);
            v.loopEnd = std::clamp<int64_t>(zone.loopEnd, v.startFrame, v.endFrame);
            v.isLooping = zone.looping && v.loopEnd > v.loopStart;
            v.sustainLoop = v.isLooping && zone.articulation.loopMode == ZoneLoopMode::Sustain;
            v.gate = ! zone.oneShot;
            v.tuningCents = zone.tuningCents;
            v.targetNoteOffsetSemitones = 0.0;
            v.currentNoteOffsetSemitones = (params.monoMode && params.glideMs > 0.5f && prevMonoNote >= 0)
                ? (double) (prevMonoNote - note)
                : 0.0;
            const double semis = ((double) (note - zone.rootKey) * (double) zone.articulation.scaleTuningCents) * 0.01;
            v.baseIncrement = (double) src->sampleRate / outputRate
                            * std::pow(2.0, (semis + zone.tuningCents * 0.01) / 12.0);
            v.zoneGain = std::pow(10.0f, (float) (-zone.attenuationDb) / 20.0f);
            v.zonePan = std::clamp((float) zone.pan, -1.0f, 1.0f);
            v.artic = zone.articulation;
            v.ampStage = Voice::EnvStage::Delay;
            v.ampStageTime = 0.0;
            v.ampLevel = 0.0f;
            v.modStage = Voice::EnvStage::Delay;
            v.modStageTime = 0.0;
            v.modLevel = 0.0f;
            v.filter.reset();
        }
        lastMonoNote = note;
        return;
    }

    const SampleAudio* src = asset->primaryAudio.get();
    if (src == nullptr || src->frames <= 0) return;

    if (params.mode != PlayMode::Slice)
    {
        pushMonoNote(note);
        if (params.monoMode && params.legato)
        {
            const int root = asset->effectiveRootMidi(params.rootNoteOverride);
            for (auto& existing : voices)
            {
                if (existing.active && ! existing.isInstrument && ! existing.isSlice
                    && ! existing.releasing && ! existing.chokeFade)
                {
                    existing.note = note;
                    existing.targetNoteOffsetSemitones = (double) (note - root);
                    if (params.glideMs <= 0.5f)
                        existing.currentNoteOffsetSemitones = existing.targetNoteOffsetSemitones;
                    lastMonoNote = note;
                    return;
                }
            }
        }
    }

    if (params.monoMode)
    {
        for (auto& existing : voices)
            if (existing.active && ! existing.chokeFade)
                releaseVoice(existing, true);
    }

    if (params.mode == PlayMode::Slice && slices != nullptr && slices->count > 0)
    {
        const int sliceIdx = note - params.sliceStartNote;
        if (sliceIdx < 0 || sliceIdx >= slices->count) return;
        const auto& sl = slices->slices[(size_t) sliceIdx];
        if (sl.endFrame <= sl.startFrame || sl.startFrame >= src->frames) return;

        if (params.sliceChoke)
        {
            for (auto& existing : voices)
                if (existing.active && existing.isSlice && ! existing.chokeFade)
                    releaseVoice(existing, true);
        }

        const int idx = allocateVoice();
        Voice& v = voices[(size_t) idx];
        v = Voice {};
        v.active = true;
        v.isSlice = true;
        v.sliceContinuous = params.sliceContinuous;
        v.audio = src;
        v.assetOwner = asset;
        v.note = note;
        v.sliceIndex = sliceIdx;
        v.age = ++ageCounter;
        v.startFrame = std::clamp<int64_t>(sl.startFrame, 0, src->frames - 1);
        v.endFrame = params.sliceContinuous
            ? src->frames
            : std::clamp<int64_t>(sl.endFrame, v.startFrame + 1, src->frames);
        v.position = (double) v.startFrame;
        v.velocity = vel01;
        v.polyAftertouch = polyAftertouchState[(size_t) note];
        v.gate = params.sliceGate;
        v.baseIncrement = (double) src->sampleRate / outputRate;
        v.customEnv = sl.envelope;
        v.customEnv.sanitise();
        v.filter.reset();
        return;
    }

    // Oneshot or Loop (FL-style crossfade)
    const int idx = allocateVoice();
    Voice& v = voices[(size_t) idx];
    v = Voice {};
    v.active = true;
    v.audio = src;
    v.assetOwner = asset;
    v.note = note;
    v.baseNote = note;
    v.age = ++ageCounter;
    v.velocity = vel01;
    v.polyAftertouch = polyAftertouchState[(size_t) note];
    v.gate = (params.mode == PlayMode::Loop) ? true : params.oneshotGate;
    v.customEnv = slices != nullptr ? slices->singleSampleEnvelope : EnvelopeCurve::makeDefaultOneshot();
    v.customEnv.sanitise();
    v.ampStage = Voice::EnvStage::Attack;
    v.ampStageTime = 0.0;
    v.ampLevel = 0.0f;
    v.ampReleaseStart = 0.0f;

    const int root = asset->effectiveRootMidi(params.rootNoteOverride);
    v.currentNoteOffsetSemitones = (double) (note - root);
    v.targetNoteOffsetSemitones = v.currentNoteOffsetSemitones;
    if (params.monoMode && params.glideMs > 0.5f && lastMonoNote >= 0)
        v.currentNoteOffsetSemitones = (double) (lastMonoNote - root);
    lastMonoNote = note;
    v.baseIncrement = (double) src->sampleRate / outputRate;

    if (params.mode == PlayMode::Loop)
    {
        const int64_t rawLs = std::clamp<int64_t>((int64_t) std::llround((double) params.loopStart * (double) src->frames),
                                                  0, std::max<int64_t>(0, src->frames - 2));
        const int64_t rawLe = std::clamp<int64_t>((int64_t) std::llround((double) params.loopEnd * (double) src->frames),
                                                  rawLs + 2, src->frames);
        int64_t ls = rawLs;
        int64_t le = rawLe;
        if (params.loopSnapZero && src->frames > 4)
        {
            const int64_t snapRadius = std::max<int64_t>(16, (int64_t) std::llround((double) src->sampleRate * 0.005));
            ls = std::clamp<int64_t>(snapToNearestZeroCrossing(*src, ls, snapRadius), 0, std::max<int64_t>(0, src->frames - 2));
            le = std::clamp<int64_t>(snapToNearestZeroCrossing(*src, le, snapRadius), std::min(src->frames, ls + 2), src->frames);
        }

        int64_t initStart = ls;
        if (params.loopDirection == LoopDirection::Sustain)
        {
            const float modStartNorm = computeStartModNorm(params, vel01, polyAftertouchState[(size_t) note]);
            initStart = std::clamp<int64_t>((int64_t) std::llround((double) modStartNorm * (double) src->frames),
                                            0, std::max<int64_t>(0, le - 2));
            if (initStart > ls) initStart = ls;
        }
        else if (params.startRand > 0.001f)
        {
            const int64_t avail = std::max<int64_t>(0, le - 2 - ls);
            const int64_t jitter = (int64_t) std::llround((double) nextRandom01() * (double) params.startRand * (double) avail);
            initStart = std::clamp<int64_t>(ls + jitter, ls, std::max<int64_t>(ls, le - 2));
        }

        v.startFrame = initStart;
        v.endFrame = src->frames;
        v.loopStart = ls;
        v.loopEnd = le;
        v.cachedRawLoopStart = rawLs;
        v.cachedRawLoopEnd = rawLe;
        v.snappedLoopStart = ls;
        v.snappedLoopEnd = le;
        v.cachedLoopSnap = params.loopSnapZero;
        v.position = (double) initStart;
        v.directionReverse = false;
        v.isLooping = le > ls + 1;
        v.hasLooped = false;
        v.pingPong = params.loopDirection == LoopDirection::PingPong;
        v.sustainLoop = params.loopDirection == LoopDirection::Sustain;
        telLastTriggerStartNorm.store((float) ((double) initStart / std::max(1.0, (double) src->frames)),
                                      std::memory_order_relaxed);
    }
    else
    {
        const int64_t endFrame = std::clamp<int64_t>((int64_t) std::llround((double) params.endPos * (double) src->frames),
                                                     2, src->frames);
        const float modStartNorm = computeStartModNorm(params, vel01, polyAftertouchState[(size_t) note]);
        int64_t start = std::clamp<int64_t>((int64_t) std::llround((double) modStartNorm * (double) src->frames),
                                            0, std::max<int64_t>(0, endFrame - 2));
        if (params.startRand > 0.001f)
        {
            const int64_t avail = std::max<int64_t>(0, endFrame - 2 - start);
            const int64_t jitter = (int64_t) std::llround((double) nextRandom01() * (double) params.startRand * (double) avail);
            start = std::clamp<int64_t>(start + jitter, 0, std::max<int64_t>(0, endFrame - 2));
        }
        v.startFrame = start;
        v.endFrame = endFrame;
        v.position = (double) start;
        telLastTriggerStartNorm.store((float) ((double) start / std::max(1.0, (double) src->frames)),
                                      std::memory_order_relaxed);
    }
    v.filter.reset();
}

void PlayEngine::triggerNoteOff(int note, const PlayRuntimeParams& params) noexcept
{
    removeMonoNote(note);

    if (params.monoMode && params.legato && monoHeldCount > 0 && ! sustainPedal)
    {
        const int fallbackNote = monoHeldNotes[(size_t) (monoHeldCount - 1)];
        const LoadedPlayAsset* asset = activeAsset.load(std::memory_order_acquire);
        const int root = asset != nullptr ? asset->effectiveRootMidi(params.rootNoteOverride) : 60;
        bool slidAny = false;
        for (auto& v : voices)
        {
            if (! v.active || v.note != note || v.releasing || v.chokeFade || v.isSlice) continue;
            v.note = fallbackNote;
            if (v.isInstrument)
                v.targetNoteOffsetSemitones = (double) (fallbackNote - v.baseNote);
            else
                v.targetNoteOffsetSemitones = (double) (fallbackNote - root);
            if (params.glideMs <= 0.5f)
                v.currentNoteOffsetSemitones = v.targetNoteOffsetSemitones;
            slidAny = true;
        }
        if (slidAny)
        {
            lastMonoNote = fallbackNote;
            return;
        }
    }

    for (auto& v : voices)
    {
        if (! v.active || v.note != note) continue;
        if (! v.gate) continue;
        if (sustainPedal) { v.sustained = true; continue; }
        releaseVoice(v, false);
    }
}

void PlayEngine::handleMidi(const juce::MidiMessage& msg, const LoadedPlayAsset* asset,
                            const SliceTableSnapshot* slices, const PlayRuntimeParams& params) noexcept
{
    if (msg.isNoteOn())
    {
        triggerNoteOn(msg.getNoteNumber(), msg.getFloatVelocity(), asset, slices, params);
    }
    else if (msg.isNoteOff())
    {
        triggerNoteOff(msg.getNoteNumber(), params);
    }
    else if (msg.isPitchWheel())
    {
        pitchBend = std::clamp(((float) msg.getPitchWheelValue() - 8192.0f) / 8192.0f, -1.0f, 1.0f);
    }
    else if (msg.isChannelPressure())
    {
        channelAftertouch = std::clamp((float) msg.getChannelPressureValue() / 127.0f, 0.0f, 1.0f);
    }
    else if (msg.isAftertouch())
    {
        const int n = std::clamp(msg.getNoteNumber(), 0, 127);
        const float val = std::clamp((float) msg.getAfterTouchValue() / 127.0f, 0.0f, 1.0f);
        polyAftertouchState[(size_t) n] = val;
        for (auto& v : voices)
            if (v.active && v.note == n) v.polyAftertouch = val;
    }
    else if (msg.isController())
    {
        const int cc = msg.getControllerNumber();
        const float val = std::clamp((float) msg.getControllerValue() / 127.0f, 0.0f, 1.0f);
        if (cc == 1)
            modWheel = val;
        else if (cc == 64)
        {
            const bool down = msg.getControllerValue() >= 64;
            if (sustainPedal && ! down)
            {
                for (auto& v : voices)
                    if (v.active && v.sustained) { v.sustained = false; releaseVoice(v, false); }
            }
            sustainPedal = down;
        }
        else if (cc == 120 || cc == 123)
        {
            for (auto& v : voices)
                if (v.active) releaseVoice(v, cc == 120);
        }
    }
    else if (msg.isAllNotesOff() || msg.isAllSoundOff())
    {
        for (auto& v : voices)
            if (v.active) releaseVoice(v, msg.isAllSoundOff());
    }
}

void PlayEngine::readHermiteStereo(const SampleAudio& audio, double pos, int64_t lo, int64_t hi,
                                   float& outL, float& outR) noexcept
{
    if (audio.frames <= 0 || hi <= lo) { outL = outR = 0.0f; return; }
    const double clamped = std::clamp(pos, (double) lo, (double) (hi - 1));
    const int64_t i1 = (int64_t) std::floor(clamped);
    const float frac = (float) (clamped - (double) i1);
    const int64_t i0 = std::max(lo, i1 - 1);
    const int64_t i2 = std::min(hi - 1, i1 + 1);
    const int64_t i3 = std::min(hi - 1, i1 + 2);

    outL = hermite4(audio.left[(size_t) i0], audio.left[(size_t) i1],
                    audio.left[(size_t) i2], audio.left[(size_t) i3], frac);
    if (audio.channels > 1 && ! audio.right.empty())
        outR = hermite4(audio.right[(size_t) i0], audio.right[(size_t) i1],
                        audio.right[(size_t) i2], audio.right[(size_t) i3], frac);
    else
        outR = outL;
}

float PlayEngine::advanceAhdsr(Voice::EnvStage& stage, double& stageTime, float& level,
                               float releaseStart, const AhdsrEnvelope& env, double dt) noexcept
{
    stageTime += dt;
    switch (stage)
    {
        case Voice::EnvStage::Delay:
            level = 0.0f;
            if (stageTime >= (double) env.delaySec) { stage = Voice::EnvStage::Attack; stageTime = 0.0; }
            break;
        case Voice::EnvStage::Attack:
            if (env.attackSec <= 0.0005f) { level = 1.0f; stage = Voice::EnvStage::Hold; stageTime = 0.0; }
            else
            {
                level = (float) std::min(1.0, stageTime / (double) env.attackSec);
                if (stageTime >= (double) env.attackSec) { level = 1.0f; stage = Voice::EnvStage::Hold; stageTime = 0.0; }
            }
            break;
        case Voice::EnvStage::Hold:
            level = 1.0f;
            if (stageTime >= (double) env.holdSec) { stage = Voice::EnvStage::Decay; stageTime = 0.0; }
            break;
        case Voice::EnvStage::Decay:
            if (env.decaySec <= 0.0005f) { level = env.sustainLevel; stage = Voice::EnvStage::Sustain; stageTime = 0.0; }
            else
            {
                const float t = (float) std::min(1.0, stageTime / (double) env.decaySec);
                const float inv = 1.0f - t;
                level = env.sustainLevel + (1.0f - env.sustainLevel) * (inv * inv);
                if (t >= 1.0f) { level = env.sustainLevel; stage = Voice::EnvStage::Sustain; stageTime = 0.0; }
            }
            break;
        case Voice::EnvStage::Sustain:
            level = env.sustainLevel;
            break;
        case Voice::EnvStage::Release:
        {
            const float rel = std::max(0.003f, env.releaseSec);
            const float t = (float) std::min(1.0, stageTime / (double) rel);
            level = releaseStart * (1.0f - t) * (1.0f - t);
            if (t >= 1.0f || level < 0.0001f) { level = 0.0f; stage = Voice::EnvStage::Done; }
            break;
        }
        case Voice::EnvStage::Done:
            level = 0.0f;
            break;
    }
    return level;
}

void PlayEngine::renderSliceOfBlock(juce::AudioBuffer<float>& out, int start, int count,
                                    const LoadedPlayAsset* asset,
                                    const PlayRuntimeParams& params) noexcept
{
    if (count <= 0) return;
    const int numCh = out.getNumChannels();
    float* outL = out.getWritePointer(0, start);
    float* outR = numCh > 1 ? out.getWritePointer(1, start) : nullptr;
    const double dt = 1.0 / outputRate;
    const float microFadeStep = 1.0f / std::max(8.0f, (float) (outputRate * 0.002));
    const float globalTuneSemis = params.tuneSemitones + params.fineCents * 0.01f;
    const float glideCoeff = (params.glideMs > 0.5f)
                                 ? (float) (1.0 - std::exp(-1.0 / (outputRate * (params.glideMs * 0.001))))
                                 : 1.0f;

    const bool assetMatches = (asset != nullptr);
    const int controlDiv = 16;

    for (int i = 0; i < count; ++i)
    {
        startLfoPhase += (double) std::clamp(params.startModRateHz, 0.05f, 10.0f) * dt;
        if (startLfoPhase >= 1.0) startLfoPhase -= std::floor(startLfoPhase);

        float mixL = 0.0f, mixR = 0.0f;
        const bool updateControl = (i % controlDiv == 0);

        for (auto& v : voices)
        {
            if (! v.active || v.audio == nullptr || v.assetOwner != asset || ! assetMatches) continue;
            const auto& audio = *v.audio;
            const float exprAt = std::max(channelAftertouch, v.polyAftertouch) * params.aftertouchDepth;
            const float exprMw = modWheel * params.modWheelDepth;

            if (v.isInstrument)
            {
                const auto ampEnv = applyMacroEnv(v.artic.ampEnv, params);
                const float amp = advanceAhdsr(v.ampStage, v.ampStageTime, v.ampLevel,
                                               v.ampReleaseStart, ampEnv, dt);
                const float modE = advanceAhdsr(v.modStage, v.modStageTime, v.modLevel,
                                                v.modReleaseStart, v.artic.modEnv, dt);
                if (v.ampStage == Voice::EnvStage::Done) { v.active = false; continue; }

                v.elapsedSec += dt;
                float vibVal = 0.0f, modLfoVal = 0.0f;
                if (v.elapsedSec >= (double) v.artic.vibLfoDelaySec)
                {
                    v.vibPhase += (double) v.artic.vibLfoFreqHz * dt;
                    if (v.vibPhase >= 1.0) v.vibPhase -= 1.0;
                    vibVal = (float) std::sin(kTwoPi * v.vibPhase);
                }
                if (v.elapsedSec >= (double) v.artic.modLfoDelaySec)
                {
                    v.modPhase += (double) v.artic.modLfoFreqHz * dt;
                    if (v.modPhase >= 1.0) v.modPhase -= 1.0;
                    modLfoVal = (float) std::sin(kTwoPi * v.modPhase);
                }

                if (params.monoMode)
                    v.currentNoteOffsetSemitones += (v.targetNoteOffsetSemitones - v.currentNoteOffsetSemitones) * glideCoeff;

                const float vibCents = vibVal * (v.artic.vibLfoToPitchCents
                                                 + exprMw * v.artic.modWheelToVibCents
                                                 + exprAt * v.artic.aftertouchToVibCents);
                const float pitchCents = (float) pitchBend * v.artic.pitchBendRangeSemitones * 100.0f
                                       + globalTuneSemis * 100.0f
                                       + (float) v.currentNoteOffsetSemitones * 100.0f
                                       + modE * v.artic.modEnvToPitchCents
                                       + modLfoVal * v.artic.modLfoToPitchCents
                                       + vibCents;
                const double inc = v.baseIncrement * std::pow(2.0, (double) pitchCents / 1200.0);

                float sL = 0.0f, sR = 0.0f;
                readHermiteStereo(audio, v.position, v.startFrame, v.endFrame, sL, sR);

                if (updateControl)
                {
                    const bool filterOn = (v.artic.filterMode != FilterMode::Off)
                                       || std::abs(params.instCutoff) > 0.01f
                                       || params.filterMode != PlayFilterMode::Off;
                    if (filterOn)
                    {
                        float cutHz = v.artic.filterCutoffHz;
                        const float cutCents = params.instCutoff * 4800.0f
                                             + modE * v.artic.modEnvToFilterCents
                                             + modLfoVal * v.artic.modLfoToFilterCents
                                             + (1.0f - v.velocity) * v.artic.velToFilterCents
                                             + exprMw * v.artic.modWheelToFilterCents
                                             + exprAt * v.artic.aftertouchToFilterCents
                                             + (float) (v.note - 60) * 100.0f * v.artic.filterKeyTrack;
                        cutHz = std::clamp(cutHz * std::pow(2.0f, cutCents / 1200.0f), 25.0f, 19500.0f);
                        const float res = std::clamp(v.artic.filterResonance + params.instResonance * 0.6f, 0.0f, 0.94f);
                        v.filter.setCoefficients(outputRate, cutHz, res);
                    }
                }
                const PlayFilterMode fMode = (v.artic.filterMode == FilterMode::HighPass) ? PlayFilterMode::HighPass12
                                           : (v.artic.filterMode == FilterMode::BandPass) ? PlayFilterMode::BandPass12
                                           : ((v.artic.filterMode == FilterMode::LowPass || std::abs(params.instCutoff) > 0.01f)
                                                  ? PlayFilterMode::LowPass12 : PlayFilterMode::Off);
                if (fMode != PlayFilterMode::Off)
                    v.filter.processStereo(fMode, sL, sR);

                const float lfoVolDb = modLfoVal * v.artic.modLfoToVolumeDb + exprAt * v.artic.aftertouchToGainDb;
                const float lfoGain = std::abs(lfoVolDb) > 0.001f ? std::pow(10.0f, lfoVolDb / 20.0f) : 1.0f;
                const float velGain = velocityToGain(v.velocity, v.artic.velToAmp * params.velSens);
                float g = amp * velGain * v.zoneGain * lfoGain * v.releaseGain;
                if (v.chokeFade)
                {
                    v.releaseGain -= v.releaseStep;
                    if (v.releaseGain <= 0.0001f) { v.active = false; continue; }
                }

                const float pan = std::clamp(v.zonePan + params.pan, -1.0f, 1.0f);
                const float panAngle = (pan + 1.0f) * 0.5f * kHalfPi;
                mixL += sL * g * std::cos(panAngle);
                mixR += sR * g * std::sin(panAngle);

                v.position += inc;
                if (v.isLooping && v.loopEnd > v.loopStart + 1)
                {
                    const double loopLen = (double) (v.loopEnd - v.loopStart);
                    if (v.position >= (double) v.loopEnd)
                        v.position = (double) v.loopStart + std::fmod(v.position - (double) v.loopStart, loopLen);
                }
                else if (v.position >= (double) v.endFrame - 1.0)
                {
                    v.active = false;
                }
                continue;
            }

            // Single-sample modes: Oneshot / FL-Crossfade Loop / Slice
            if (v.microFadeIn < 1.0f) v.microFadeIn = std::min(1.0f, v.microFadeIn + microFadeStep);
            if (params.monoMode && ! v.isSlice)
                v.currentNoteOffsetSemitones += (v.targetNoteOffsetSemitones - v.currentNoteOffsetSemitones) * glideCoeff;

            v.elapsedSec += dt;
            float vibVal = 0.0f;
            if (exprMw > 0.001f || exprAt > 0.001f)
            {
                v.vibPhase += 5.2 * dt;
                if (v.vibPhase >= 1.0) v.vibPhase -= 1.0;
                vibVal = (float) std::sin(kTwoPi * v.vibPhase);
            }
            const float exprVibCents = vibVal * (exprMw * 45.0f + exprAt * 30.0f);
            const double semis = (v.isSlice ? 0.0 : v.currentNoteOffsetSemitones)
                               + (double) globalTuneSemis
                               + (double) (pitchBend * params.pitchBendRange)
                               + (double) exprVibCents * 0.01;
            const double inc = v.baseIncrement * std::pow(2.0, semis / 12.0);

            float sL = 0.0f, sR = 0.0f;
            int64_t liveLoopStart = v.loopStart;
            int64_t liveLoopEnd = v.loopEnd;
            int64_t liveXfade = 0;
            bool selfOverlapXfade = false;
            if (v.isLooping)
            {
                const int64_t rawLs = std::clamp<int64_t>(
                    (int64_t) std::llround((double) params.loopStart * (double) audio.frames),
                    0, std::max<int64_t>(0, audio.frames - 2));
                const int64_t rawLe = std::clamp<int64_t>(
                    (int64_t) std::llround((double) params.loopEnd * (double) audio.frames),
                    rawLs + 2, audio.frames);
                if (rawLs != v.cachedRawLoopStart || rawLe != v.cachedRawLoopEnd || params.loopSnapZero != v.cachedLoopSnap)
                {
                    int64_t sLs = rawLs;
                    int64_t sLe = rawLe;
                    if (params.loopSnapZero && audio.frames > 4)
                    {
                        const int64_t snapRadius = std::max<int64_t>(16, (int64_t) std::llround((double) audio.sampleRate * 0.005));
                        sLs = std::clamp<int64_t>(snapToNearestZeroCrossing(audio, sLs, snapRadius), 0, std::max<int64_t>(0, audio.frames - 2));
                        sLe = std::clamp<int64_t>(snapToNearestZeroCrossing(audio, sLe, snapRadius), std::min(audio.frames, sLs + 2), audio.frames);
                    }
                    v.cachedRawLoopStart = rawLs;
                    v.cachedRawLoopEnd = rawLe;
                    v.snappedLoopStart = sLs;
                    v.snappedLoopEnd = sLe;
                    v.cachedLoopSnap = params.loopSnapZero;
                }
                liveLoopStart = v.snappedLoopStart;
                liveLoopEnd = v.snappedLoopEnd;
                v.loopStart = liveLoopStart;
                v.loopEnd = liveLoopEnd;
                v.pingPong = params.loopDirection == LoopDirection::PingPong;
                v.sustainLoop = params.loopDirection == LoopDirection::Sustain;
            }
            if (v.isLooping && liveLoopEnd > liveLoopStart + 1)
            {
                const int64_t loopLen = liveLoopEnd - liveLoopStart;
                liveXfade = std::clamp<int64_t>(
                    (int64_t) std::llround((double) params.loopCrossfade * (double) loopLen),
                    0, loopLen / 2);
                selfOverlapXfade = (! v.pingPong && liveXfade > 8 && liveLoopStart < liveXfade);
                readHermiteStereo(audio, v.position, 0, audio.frames, sL, sR);

                // FL-Studio equal-power crossfade near loopEnd
                if (! v.pingPong && liveXfade > 8 && v.position >= (double) (liveLoopEnd - liveXfade))
                {
                    const double xfadeOffset = v.position - (double) (liveLoopEnd - liveXfade);
                    const float t = std::clamp((float) (xfadeOffset / (double) liveXfade), 0.0f, 1.0f);
                    // Case A: pre-loop lead-in exists (loopStart >= xfade).
                    // Case B: self-overlap at loopStart (loopStart < xfade, e.g. loopStart == 0).
                    const double leadPos = selfOverlapXfade
                        ? (double) liveLoopStart + xfadeOffset
                        : (double) (liveLoopStart - liveXfade) + xfadeOffset;
                    float xL = 0.0f, xR = 0.0f;
                    readHermiteStereo(audio, leadPos, 0, audio.frames, xL, xR);
                    const float wOut = std::cos(t * kHalfPi);
                    const float wIn = std::sin(t * kHalfPi);
                    sL = sL * wOut + xL * wIn;
                    sR = sR * wOut + xR * wIn;
                }
                else if (v.pingPong && liveXfade > 8)
                {
                    const int64_t turnFade = std::min<int64_t>(liveXfade, std::max<int64_t>(16, (int64_t) (outputRate * 0.004)));
                    if (! v.directionReverse && v.position >= (double) (liveLoopEnd - turnFade))
                    {
                        const double dist = v.position - (double) (liveLoopEnd - turnFade);
                        const float t = std::clamp((float) (dist / (double) turnFade), 0.0f, 1.0f);
                        const double mirrorPos = (double) liveLoopEnd - 1.0 - dist;
                        float xL = 0.0f, xR = 0.0f;
                        readHermiteStereo(audio, mirrorPos, 0, audio.frames, xL, xR);
                        sL = sL * std::cos(t * kHalfPi) + xL * std::sin(t * kHalfPi);
                        sR = sR * std::cos(t * kHalfPi) + xR * std::sin(t * kHalfPi);
                    }
                    else if (v.directionReverse && v.hasLooped && v.position <= (double) (liveLoopStart + turnFade))
                    {
                        const double dist = (double) (liveLoopStart + turnFade) - v.position;
                        const float t = std::clamp((float) (dist / (double) turnFade), 0.0f, 1.0f);
                        const double mirrorPos = (double) liveLoopStart + dist;
                        float xL = 0.0f, xR = 0.0f;
                        readHermiteStereo(audio, mirrorPos, 0, audio.frames, xL, xR);
                        sL = sL * std::cos(t * kHalfPi) + xL * std::sin(t * kHalfPi);
                        sR = sR * std::cos(t * kHalfPi) + xR * std::sin(t * kHalfPi);
                    }
                }
            }
            else
            {
                readHermiteStereo(audio, v.position, v.startFrame, v.endFrame, sL, sR);
            }

            if (updateControl && params.filterMode != PlayFilterMode::Off)
            {
                const float cutMod = exprAt * 2400.0f + exprMw * 1200.0f;
                const float cutHz = std::clamp(params.filterCutoffHz * std::pow(2.0f, cutMod / 1200.0f), 25.0f, 19500.0f);
                v.filter.setCoefficients(outputRate, cutHz, params.filterResonance);
            }
            if (params.filterMode != PlayFilterMode::Off)
                v.filter.processStereo(params.filterMode, sL, sR);

            // Key-gated ADSR for Oneshot & Loop; per-slice editable breakpoint curve for Slice
            float envGain = 1.0f;
            if (v.isSlice)
            {
                if (v.sliceContinuous)
                {
                    envGain = 1.0f;
                }
                else
                {
                    const double span = std::max(1.0, (double) (v.endFrame - v.startFrame));
                    const float envPos = (float) std::clamp((v.position - (double) v.startFrame) / span, 0.0, 1.0);
                    envGain = v.customEnv.evaluate(envPos);
                }
            }
            else
            {
                AhdsrEnvelope ampEnv;
                ampEnv.specified = true;
                ampEnv.delaySec = 0.0f;
                ampEnv.holdSec = 0.0f;
                ampEnv.attackSec = params.ampAttackSec;
                ampEnv.decaySec = params.ampDecaySec;
                ampEnv.sustainLevel = params.ampSustain;
                ampEnv.releaseSec = params.ampReleaseSec;
                envGain = advanceAhdsr(v.ampStage, v.ampStageTime, v.ampLevel,
                                       v.ampReleaseStart, ampEnv, dt);
                if (v.ampStage == Voice::EnvStage::Done) { v.active = false; continue; }
            }

            const float velGain = velocityToGain(v.velocity, params.velSens);
            const float g = envGain * velGain * v.microFadeIn * v.releaseGain;
            const float panAngle = (std::clamp(params.pan, -1.0f, 1.0f) + 1.0f) * 0.5f * kHalfPi;
            mixL += sL * g * std::cos(panAngle);
            mixR += sR * g * std::sin(panAngle);

            if (v.chokeFade || (v.isSlice && v.releasing))
            {
                v.releaseGain -= v.releaseStep;
                if (v.releaseGain <= 0.0001f) { v.active = false; continue; }
            }

            if (v.isLooping && liveLoopEnd > liveLoopStart + 1)
            {
                if (v.pingPong)
                {
                    const double lo = (double) liveLoopStart;
                    const double hi = (double) std::max<int64_t>(liveLoopStart + 1, liveLoopEnd - 1);
                    // Clamp into live loop bounds immediately if the loop was moved past the playhead.
                    if (v.position < lo)
                    {
                        v.position = lo;
                        v.directionReverse = false;
                    }
                    else if (v.position > hi)
                    {
                        v.position = hi;
                        v.directionReverse = true;
                    }

                    v.position += v.directionReverse ? -inc : inc;
                    if (v.position >= hi)
                    {
                        v.position = std::max(lo, hi - (v.position - hi));
                        v.directionReverse = true;
                        v.hasLooped = true;
                    }
                    else if (v.position <= lo)
                    {
                        v.position = std::min(hi, lo + (lo - v.position));
                        v.directionReverse = false;
                        v.hasLooped = true;
                    }
                }
                else
                {
                    v.position += inc;
                    if (v.position >= (double) liveLoopEnd)
                    {
                        const double over = v.position - (double) liveLoopEnd;
                        if (selfOverlapXfade)
                        {
                            const int64_t wrapBase = liveLoopStart + liveXfade;
                            const double effLen = std::max(2.0, (double) (liveLoopEnd - wrapBase));
                            v.position = (double) wrapBase + std::fmod(over, effLen);
                        }
                        else
                        {
                            const double loopLen = (double) (liveLoopEnd - liveLoopStart);
                            v.position = (double) liveLoopStart + std::fmod(over, loopLen);
                        }
                        v.hasLooped = true;
                    }
                }
            }
            else
            {
                v.position += inc;
                if (v.position >= (double) v.endFrame - 1.0)
                    v.active = false;
            }
        }

        eq.processSample(mixL, mixR);
        const float masterG = smoothGain.getNextValue();
        mixL = softLimit(mixL * masterG);
        mixR = softLimit(mixR * masterG);
        outL[i] += mixL;
        if (outR != nullptr) outR[i] += mixR;
    }
}

void PlayEngine::processBlock(juce::AudioBuffer<float>& output,
                              juce::MidiBuffer& midiMessages,
                              const PlayRuntimeParams& params) noexcept
{
    const int numSamples = output.getNumSamples();
    output.clear();
    if (numSamples <= 0) return;

    const LoadedPlayAsset* asset = activeAsset.load(std::memory_order_acquire);
    const SliceTableSnapshot* slices = activeSlices.load(std::memory_order_acquire);

    if (asset != lastRenderedAsset)
    {
        for (auto& v : voices)
        {
            if (v.active && v.assetOwner != asset)
            {
                v.active = false;
                v.audio = nullptr;
                v.assetOwner = nullptr;
                v.filter.reset();
            }
        }
        lastRenderedAsset = asset;
    }

    smoothGain.setTargetValue(std::clamp(params.volumeLinear, 0.0f, 4.0f));
    eq.setParams({ params.eqEnabled, params.eqLowCutHz, params.eqLowDb, params.eqMidFreq, params.eqMidDb, params.eqHighDb, params.eqHighCutHz });

    // Drain bounded UI audition MIDI events at sample 0.
    while (true)
    {
        const int r = uiRead.load(std::memory_order_relaxed);
        if (r == uiWrite.load(std::memory_order_acquire)) break;
        const UiMidiEvent ev = uiQueue[(size_t) r];
        uiRead.store((r + 1) % uiQueueCap, std::memory_order_release);
        if (ev.type == 1) triggerNoteOn(ev.note, ev.velocity, asset, slices, params);
        else if (ev.type == 2) triggerNoteOff(ev.note, params);
        else if (ev.type == 3)
        {
            for (auto& v : voices)
                if (v.active) releaseVoice(v, true);
        }
    }

    int cursor = 0;
    for (const auto metadata : midiMessages)
    {
        const int pos = std::clamp(metadata.samplePosition, 0, numSamples);
        if (pos > cursor)
        {
            renderSliceOfBlock(output, cursor, pos - cursor, asset, params);
            cursor = pos;
        }
        handleMidi(metadata.getMessage(), asset, slices, params);
    }
    if (cursor < numSamples)
        renderSliceOfBlock(output, cursor, numSamples - cursor, asset, params);

    // Update lock-free telemetry.
    float pL = 0.0f, pR = 0.0f;
    const float* rL = output.getReadPointer(0);
    const float* rR = output.getNumChannels() > 1 ? output.getReadPointer(1) : rL;
    for (int i = 0; i < numSamples; ++i)
    {
        pL = std::max(pL, std::abs(rL[i]));
        pR = std::max(pR, std::abs(rR[i]));
    }
    telPeakL.store(std::isfinite(pL) ? pL : 0.0f, std::memory_order_relaxed);
    telPeakR.store(std::isfinite(pR) ? pR : 0.0f, std::memory_order_relaxed);

    int activeCount = 0;
    int phCount = 0;
    uint64_t sliceMask = 0;
    for (const auto& v : voices)
    {
        if (! v.active) continue;
        ++activeCount;
        if (v.isSlice && slices != nullptr && v.sliceContinuous)
        {
            for (int si = 0; si < slices->count && si < 64; ++si)
            {
                const auto& sl = slices->slices[(size_t) si];
                if ((int64_t) v.position >= sl.startFrame && (int64_t) v.position < sl.endFrame)
                {
                    sliceMask |= (1ULL << si);
                    break;
                }
            }
        }
        else if (v.isSlice && v.sliceIndex >= 0 && v.sliceIndex < 64)
            sliceMask |= (1ULL << v.sliceIndex);
        if (phCount < maxPlayheadTelemetry && v.audio != nullptr && v.audio->frames > 0)
        {
            const float norm = (float) std::clamp(v.position / (double) v.audio->frames, 0.0, 1.0);
            telPlayheads[(size_t) phCount].store(norm, std::memory_order_relaxed);
            ++phCount;
        }
    }
    telVoices.store(activeCount, std::memory_order_relaxed);
    telPlayheadCount.store(phCount, std::memory_order_relaxed);
    telSliceMask.store(sliceMask, std::memory_order_relaxed);
    telPitchBend.store(pitchBend, std::memory_order_relaxed);
    telModWheel.store(modWheel, std::memory_order_relaxed);
    telAftertouch.store(channelAftertouch, std::memory_order_relaxed);
    telModStartNorm.store(computeStartModNorm(params, telLastVel.load(std::memory_order_relaxed), channelAftertouch),
                          std::memory_order_relaxed);
    audioBlockEpoch.fetch_add(1, std::memory_order_release);
}

PlayTelemetrySnapshot PlayEngine::readTelemetry() const noexcept
{
    PlayTelemetrySnapshot s;
    s.peakL = telPeakL.load(std::memory_order_relaxed);
    s.peakR = telPeakR.load(std::memory_order_relaxed);
    s.activeVoices = telVoices.load(std::memory_order_relaxed);
    s.lastNote = telLastNote.load(std::memory_order_relaxed);
    s.lastVelocity = telLastVel.load(std::memory_order_relaxed);
    s.pitchBend = telPitchBend.load(std::memory_order_relaxed);
    s.modWheel = telModWheel.load(std::memory_order_relaxed);
    s.aftertouch = telAftertouch.load(std::memory_order_relaxed);
    s.activeSliceMask = telSliceMask.load(std::memory_order_relaxed);
    s.playheadCount = std::clamp(telPlayheadCount.load(std::memory_order_relaxed), 0, maxPlayheadTelemetry);
    for (int i = 0; i < s.playheadCount; ++i)
        s.playheads[(size_t) i] = telPlayheads[(size_t) i].load(std::memory_order_relaxed);
    s.modStartNorm = telModStartNorm.load(std::memory_order_relaxed);
    s.lastTriggerStartNorm = telLastTriggerStartNorm.load(std::memory_order_relaxed);
    return s;
}

} // namespace sonicator::play
