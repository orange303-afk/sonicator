#include "PlayEngine.h"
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
    if (v.isInstrument)
    {
        if (v.ampStage != Voice::EnvStage::Release && v.ampStage != Voice::EnvStage::Done)
        {
            v.ampStage = Voice::EnvStage::Release;
            v.ampStageTime = 0.0;
            v.ampReleaseStart = v.ampLevel;
        }
        if (v.modStage != Voice::EnvStage::Release && v.modStage != Voice::EnvStage::Done)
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
        return;
    }

    const SampleAudio* src = asset->primaryAudio.get();
    if (src == nullptr || src->frames <= 0) return;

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
        v.audio = src;
        v.assetOwner = asset;
        v.note = note;
        v.sliceIndex = sliceIdx;
        v.age = ++ageCounter;
        v.startFrame = std::clamp<int64_t>(sl.startFrame, 0, src->frames - 1);
        v.endFrame = std::clamp<int64_t>(sl.endFrame, v.startFrame + 1, src->frames);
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
    v.age = ++ageCounter;
    v.velocity = vel01;
    v.polyAftertouch = polyAftertouchState[(size_t) note];
    v.gate = (params.mode == PlayMode::Loop) ? true : params.oneshotGate;
    v.customEnv = slices != nullptr ? slices->singleSampleEnvelope : EnvelopeCurve::makeDefaultOneshot();
    v.customEnv.sanitise();

    const int root = asset->effectiveRootMidi(params.rootNoteOverride);
    v.currentNoteOffsetSemitones = (double) (note - root);
    v.targetNoteOffsetSemitones = v.currentNoteOffsetSemitones;
    if (params.monoMode && params.glideMs > 0.5f && lastMonoNote >= 0)
        v.currentNoteOffsetSemitones = (double) (lastMonoNote - root);
    lastMonoNote = note;
    v.baseIncrement = (double) src->sampleRate / outputRate;

    if (params.mode == PlayMode::Loop)
    {
        const int64_t ls = std::clamp<int64_t>((int64_t) std::llround((double) params.loopStart * (double) src->frames),
                                               0, std::max<int64_t>(0, src->frames - 2));
        const int64_t le = std::clamp<int64_t>((int64_t) std::llround((double) params.loopEnd * (double) src->frames),
                                               ls + 2, src->frames);
        v.startFrame = ls;
        v.endFrame = src->frames;
        v.loopStart = ls;
        v.loopEnd = le;
        v.position = (double) ls;
        v.isLooping = le > ls + 1;
        v.pingPong = params.loopDirection == LoopDirection::PingPong;
        v.sustainLoop = params.loopDirection == LoopDirection::Sustain;
    }
    else
    {
        int64_t start = std::clamp<int64_t>((int64_t) std::llround((double) params.startPos * (double) src->frames),
                                            0, std::max<int64_t>(0, src->frames - 2));
        if (params.startRand > 0.001f)
        {
            const int64_t avail = std::max<int64_t>(0, src->frames - 1 - start);
            const int64_t jitter = (int64_t) std::llround((double) nextRandom01() * (double) params.startRand * 0.5 * (double) avail);
            start = std::clamp<int64_t>(start + jitter, 0, src->frames - 2);
        }
        v.startFrame = start;
        v.endFrame = src->frames;
        v.position = (double) start;
    }
    v.filter.reset();
}

void PlayEngine::triggerNoteOff(int note, const PlayRuntimeParams&) noexcept
{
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
                level = 1.0f + (env.sustainLevel - 1.0f) * t;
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

                const float vibCents = vibVal * (v.artic.vibLfoToPitchCents
                                                 + exprMw * v.artic.modWheelToVibCents
                                                 + exprAt * v.artic.aftertouchToVibCents);
                const float pitchCents = (float) pitchBend * v.artic.pitchBendRangeSemitones * 100.0f
                                       + globalTuneSemis * 100.0f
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
            if (v.isLooping && v.loopEnd > v.loopStart + 1)
            {
                const int64_t loopLen = v.loopEnd - v.loopStart;
                const int64_t xfade = std::clamp<int64_t>(
                    (int64_t) std::llround((double) params.loopCrossfade * (double) loopLen),
                    0, loopLen / 2);
                readHermiteStereo(audio, v.position, 0, audio.frames, sL, sR);

                // FL-style equal-power crossfade near loopEnd
                if (! v.pingPong && xfade > 8 && v.position >= (double) (v.loopEnd - xfade))
                {
                    const float t = std::clamp((float) ((v.position - (double) (v.loopEnd - xfade)) / (double) xfade), 0.0f, 1.0f);
                    double leadPos = (double) v.loopStart - (double) xfade + (v.position - (double) (v.loopEnd - xfade));
                    if (leadPos < 0.0) leadPos += (double) loopLen;
                    float xL = 0.0f, xR = 0.0f;
                    readHermiteStereo(audio, leadPos, 0, audio.frames, xL, xR);
                    const float wOut = std::cos(t * kHalfPi);
                    const float wIn = std::sin(t * kHalfPi);
                    sL = sL * wOut + xL * wIn;
                    sR = sR * wOut + xR * wIn;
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

            // Evaluate direct-drawn envelope
            const double span = std::max(1.0, (double) ((v.isLooping ? v.loopEnd : v.endFrame) - v.startFrame));
            float envPos = (float) std::clamp((v.position - (double) v.startFrame) / span, 0.0, 1.0);
            if (v.isLooping)
                envPos = (float) std::clamp(v.elapsedSec / std::max(0.25, span / std::max(1.0, (double) audio.sampleRate)), 0.0, 0.85);
            const float envGain = v.customEnv.evaluate(envPos);

            const float velGain = velocityToGain(v.velocity, params.velSens);
            const float g = envGain * velGain * v.microFadeIn * v.releaseGain;
            const float panAngle = (std::clamp(params.pan, -1.0f, 1.0f) + 1.0f) * 0.5f * kHalfPi;
            mixL += sL * g * std::cos(panAngle);
            mixR += sR * g * std::sin(panAngle);

            if (v.releasing)
            {
                v.releaseGain -= v.releaseStep;
                if (v.releaseGain <= 0.0001f) { v.active = false; continue; }
            }

            if (v.isLooping && v.loopEnd > v.loopStart + 1)
            {
                if (v.pingPong)
                {
                    v.position += v.directionReverse ? -inc : inc;
                    if (v.position >= (double) (v.loopEnd - 1))
                    {
                        v.position = (double) (v.loopEnd - 1);
                        v.directionReverse = true;
                    }
                    else if (v.position <= (double) v.loopStart)
                    {
                        v.position = (double) v.loopStart;
                        v.directionReverse = false;
                    }
                }
                else
                {
                    v.position += inc;
                    const double loopLen = (double) (v.loopEnd - v.loopStart);
                    if (v.position >= (double) v.loopEnd)
                        v.position = (double) v.loopStart + std::fmod(v.position - (double) v.loopStart, loopLen);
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
    eq.setParams({ params.eqEnabled, params.eqLowDb, params.eqMidFreq, params.eqMidDb, params.eqHighDb });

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
        if (v.isSlice && v.sliceIndex >= 0 && v.sliceIndex < 64)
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
    return s;
}

} // namespace sonicator::play
