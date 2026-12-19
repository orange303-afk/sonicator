#pragma once
#include "PlayTypes.h"
#include "core/dsp/ZeroCrossing.h"
#include <algorithm>
#include <cmath>
#include <vector>

namespace sonicator::play {

// Snaps targetFrame to the nearest zero crossing within +/- radiusFrames (mono average).
inline int64_t snapToNearestZeroCrossing(const SampleAudio& audio,
                                         int64_t targetFrame,
                                         int64_t radiusFrames) noexcept
{
    if (audio.frames <= 1) return 0;
    const int64_t frames = audio.frames;
    const int64_t clamped = std::clamp<int64_t>(targetFrame, 0, frames - 1);
    if (radiusFrames <= 0) return clamped;
    const bool stereo = audio.channels > 1 && ! audio.right.empty();
    auto mono = [&](int64_t f) noexcept
    {
        return stereo ? 0.5f * (audio.left[(size_t) f] + audio.right[(size_t) f])
                      : audio.left[(size_t) f];
    };

    const int64_t lo = std::max<int64_t>(0, clamped - radiusFrames);
    const int64_t hi = std::min<int64_t>(frames - 1, clamped + radiusFrames);
    int64_t best = clamped;
    int64_t bestDist = radiusFrames + 1;
    float prev = mono(lo);
    for (int64_t i = lo + 1; i <= hi; ++i)
    {
        const float cur = mono(i);
        if ((prev <= 0.0f && cur > 0.0f) || (prev >= 0.0f && cur < 0.0f))
        {
            const int64_t d = std::abs(i - clamped);
            if (d < bestDist)
            {
                bestDist = d;
                best = i;
            }
        }
        prev = cur;
    }
    return best;
}

// Finds the first non-silent frame and backs off slightly (<= 1 ms) to a preceding zero crossing
// so attack transients are never clipped.
inline int64_t findFirstNonSilentFrame(const SampleAudio& audio, float threshold = 0.001f) noexcept
{
    if (audio.frames <= 2) return 0;
    const bool stereo = audio.channels > 1 && ! audio.right.empty();
    int64_t first = 0;
    for (; first < audio.frames; ++first)
    {
        float peak = std::abs(audio.left[(size_t) first]);
        if (stereo) peak = std::max(peak, std::abs(audio.right[(size_t) first]));
        if (peak >= threshold) break;
    }
    if (first <= 0 || first >= audio.frames - 2) return 0;

    const int64_t lookBack = std::min<int64_t>(first, std::max<int64_t>(16, (int64_t) std::max(1, audio.sampleRate) / 1000));
    const int64_t lo = first - lookBack;
    auto mono = [&](int64_t f) noexcept
    {
        return stereo ? 0.5f * (audio.left[(size_t) f] + audio.right[(size_t) f])
                      : audio.left[(size_t) f];
    };
    float prev = mono(first);
    int64_t quietest = lo;
    float quietestAbs = std::abs(mono(lo));
    for (int64_t i = first - 1; i >= lo; --i)
    {
        const float cur = mono(i);
        const float ac = std::abs(cur);
        if (ac < quietestAbs) { quietestAbs = ac; quietest = i; }
        if ((prev <= 0.0f && cur > 0.0f) || (prev >= 0.0f && cur < 0.0f))
            return i;
        prev = cur;
    }
    return quietest;
}

// Precomputes the transient novelty curve once per loaded sample so changing slice sensitivity
// recalculates slice markers instantaneously (<0.1 ms).
inline TransientNoveltyCurve buildTransientNovelty(const SampleAudio& audio)
{
    TransientNoveltyCurve curve;
    curve.totalFrames = audio.frames;
    curve.sampleRate = audio.sampleRate;
    if (audio.frames < 1024 || audio.sampleRate <= 0)
        return curve;

    const int64_t frames = audio.frames;
    const double sr = (double) audio.sampleRate;
    const bool stereo = audio.channels > 1 && ! audio.right.empty();
    const int64_t hop = std::max<int64_t>(32, frames / 8192);
    const int64_t window = std::max<int64_t>(hop * 2, (int64_t) std::llround(sr * 0.004));
    if (frames <= window + hop) return curve;

    curve.points.reserve((size_t) std::max<int64_t>(0, (frames - window) / hop));
    auto mono = [&](int64_t f) noexcept
    {
        return stereo ? 0.5f * (audio.left[(size_t) f] + audio.right[(size_t) f])
                      : audio.left[(size_t) f];
    };

    float slowEnergy = 0.0f;
    float maxS = 0.0f;
    float sumS = 0.0f;
    for (int64_t frame = 0; frame + window < frames; frame += hop)
    {
        float energy = 0.0f;
        int samples = 0;
        for (int64_t off = 1; off < window; off += 4)
        {
            energy += std::abs(mono(frame + off) - mono(frame + off - 1));
            ++samples;
        }
        energy /= (float) std::max(1, samples);
        slowEnergy += (energy - slowEnergy) * 0.035f;
        const float novelty = std::max(0.0f, energy - slowEnergy * 1.08f);
        curve.points.push_back({ frame, novelty });
        maxS = std::max(maxS, novelty);
        sumS += novelty;
    }
    curve.maxStrength = maxS;
    if (! curve.points.empty())
        curve.meanStrength = sumS / (float) curve.points.size();
    return curve;
}

inline std::vector<int64_t> selectSliceStartsFromNovelty(const SampleAudio& audio,
                                                         const TransientNoveltyCurve& curve,
                                                         float sensitivityPercent,
                                                         int64_t firstNonSilentFrame,
                                                         int maximumSlices = maxPlaySlices)
{
    std::vector<int64_t> starts;
    if (audio.frames <= 0 || audio.sampleRate <= 0 || maximumSlices <= 0)
        return starts;

    const int64_t frames = audio.frames;
    const int64_t start0 = std::clamp<int64_t>(firstNonSilentFrame, 0, std::max<int64_t>(0, frames - 2));
    starts.push_back(start0);
    if (frames < 1024 || maximumSlices == 1 || curve.points.size() < 3)
        return starts;

    const double sr = (double) audio.sampleRate;
    // Higher sensitivity => lower threshold => more slices.
    const float threshNorm = 1.0f - std::clamp(sensitivityPercent, 0.0f, 100.0f) * 0.01f;
    const float cutoff = std::max(curve.meanStrength * (1.2f + threshNorm * 4.8f),
                                  curve.maxStrength * (0.04f + threshNorm * 0.68f));
    const int64_t minDistance = (int64_t) std::llround(sr * 0.030);

    struct Candidate { int64_t frame; float strength; };
    std::vector<Candidate> candidates;
    for (size_t i = 1; i + 1 < curve.points.size(); ++i)
    {
        const auto& p = curve.points[i];
        if (p.frame < start0 + minDistance) continue;
        if (p.strength >= cutoff
            && p.strength >= curve.points[i - 1].strength
            && p.strength > curve.points[i + 1].strength)
            candidates.push_back({ p.frame, p.strength });
    }
    std::sort(candidates.begin(), candidates.end(), [](const auto& a, const auto& b) {
        return a.strength > b.strength;
    });

    const int64_t snapRadius = std::max<int64_t>(16, (int64_t) std::llround(sr * 0.004));
    for (const auto& c : candidates)
    {
        if ((int) starts.size() >= maximumSlices) break;
        const int64_t snapped = snapToNearestZeroCrossing(audio, c.frame, snapRadius);
        bool tooClose = false;
        for (int64_t s : starts)
        {
            if (std::abs(s - snapped) < minDistance) { tooClose = true; break; }
        }
        if (! tooClose && snapped > start0 && snapped < frames - 32)
            starts.push_back(snapped);
    }

    std::sort(starts.begin(), starts.end());
    starts.erase(std::unique(starts.begin(), starts.end()), starts.end());
    return starts;
}

// Convenience wrapper that computes silence skip, novelty curve, and slice starts.
inline std::vector<int64_t> detectSliceStarts(const SampleAudio& audio,
                                              float sensitivityPercent,
                                              int maximumSlices = maxPlaySlices)
{
    const int64_t first = findFirstNonSilentFrame(audio);
    const auto curve = buildTransientNovelty(audio);
    return selectSliceStartsFromNovelty(audio, curve, sensitivityPercent, first, maximumSlices);
}

inline std::vector<SliceRegion> buildSliceRegions(int64_t totalFrames,
                                                  const std::vector<int64_t>& rawStarts,
                                                  const std::vector<EnvelopeCurve>* existingEnvs = nullptr)
{
    std::vector<SliceRegion> regions;
    if (totalFrames <= 0) return regions;
    std::vector<int64_t> starts = rawStarts;
    if (starts.empty()) starts.push_back(0);
    std::sort(starts.begin(), starts.end());
    starts.erase(std::unique(starts.begin(), starts.end()), starts.end());
    if ((int) starts.size() > maxPlaySlices) starts.resize((size_t) maxPlaySlices);

    regions.reserve(starts.size());
    for (size_t i = 0; i < starts.size(); ++i)
    {
        const int64_t s = std::clamp<int64_t>(starts[i], 0, totalFrames - 1);
        const int64_t e = (i + 1 < starts.size())
            ? std::clamp<int64_t>(starts[i + 1], s + 1, totalFrames)
            : totalFrames;
        if (e <= s) continue;
        SliceRegion r;
        r.startFrame = s;
        r.endFrame = e;
        if (existingEnvs != nullptr && i < existingEnvs->size())
            r.envelope = (*existingEnvs)[i];
        else
            r.envelope = EnvelopeCurve::makeDefaultSlice();
        r.envelope.sanitise();
        regions.push_back(r);
    }
    return regions;
}

} // namespace sonicator::play
