#pragma once
#include "PlayTypes.h"
#include "core/dsp/ZeroCrossing.h"
#include <algorithm>
#include <cmath>
#include <vector>

namespace sonicator::play {

// Bounded transient detector (adapted from Loop Dicer's TransientDetector) with zero-crossing snap.
// Always runs off the audio thread.
inline std::vector<int64_t> detectSliceStarts(const SampleAudio& audio,
                                              float sensitivityPercent,
                                              int maximumSlices = maxPlaySlices)
{
    std::vector<int64_t> starts;
    if (audio.frames <= 0 || audio.sampleRate <= 0 || maximumSlices <= 0)
        return starts;

    starts.push_back(0);
    if (audio.frames < 1024 || maximumSlices == 1)
        return starts;

    const int64_t frames = audio.frames;
    const double sr = (double) audio.sampleRate;
    const bool stereo = audio.channels > 1 && ! audio.right.empty();
    const int64_t hop = std::max<int64_t>(32, frames / 8192);
    const int64_t window = std::max<int64_t>(hop * 2, (int64_t) std::llround(sr * 0.004));
    if (frames <= window + hop) return starts;

    struct Point { int64_t frame; float strength; };
    std::vector<Point> points;
    points.reserve((size_t) std::max<int64_t>(0, (frames - window) / hop));

    auto mono = [&](int64_t f) noexcept
    {
        return stereo ? 0.5f * (audio.left[(size_t) f] + audio.right[(size_t) f])
                      : audio.left[(size_t) f];
    };

    float slowEnergy = 0.0f;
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
        points.push_back({ frame, novelty });
    }
    if (points.size() < 3) return starts;

    float maxStrength = 0.0f;
    float meanStrength = 0.0f;
    for (const auto& p : points)
    {
        maxStrength = std::max(maxStrength, p.strength);
        meanStrength += p.strength;
    }
    meanStrength /= (float) points.size();

    // Higher sensitivity => lower threshold => more slices.
    const float threshNorm = 1.0f - std::clamp(sensitivityPercent, 0.0f, 100.0f) * 0.01f;
    const float cutoff = std::max(meanStrength * (1.2f + threshNorm * 4.8f),
                                  maxStrength * (0.04f + threshNorm * 0.68f));
    const int64_t minDistance = (int64_t) std::llround(sr * 0.030);

    struct Candidate { int64_t frame; float strength; };
    std::vector<Candidate> candidates;
    for (size_t i = 1; i + 1 < points.size(); ++i)
    {
        const auto& p = points[i];
        if (p.frame < minDistance) continue;
        if (p.strength >= cutoff && p.strength >= points[i - 1].strength && p.strength > points[i + 1].strength)
            candidates.push_back({ p.frame, p.strength });
    }
    std::sort(candidates.begin(), candidates.end(), [](const auto& a, const auto& b) {
        return a.strength > b.strength;
    });

    const int64_t snapRadius = std::max<int64_t>(16, (int64_t) std::llround(sr * 0.004));
    auto snapZero = [&](int64_t target) -> int64_t
    {
        const int64_t lo = std::max<int64_t>(0, target - snapRadius);
        const int64_t hi = std::min<int64_t>(frames - 1, target + snapRadius);
        int64_t best = target;
        int64_t bestDist = snapRadius + 1;
        float prev = mono(lo);
        for (int64_t i = lo + 1; i <= hi; ++i)
        {
            const float cur = mono(i);
            if ((prev <= 0.0f && cur > 0.0f) || (prev >= 0.0f && cur < 0.0f))
            {
                const int64_t d = std::abs(i - target);
                if (d < bestDist)
                {
                    bestDist = d;
                    best = i;
                }
            }
            prev = cur;
        }
        return best;
    };

    for (const auto& c : candidates)
    {
        if ((int) starts.size() >= maximumSlices) break;
        const int64_t snapped = snapZero(c.frame);
        bool tooClose = false;
        for (int64_t s : starts)
        {
            if (std::abs(s - snapped) < minDistance) { tooClose = true; break; }
        }
        if (! tooClose && snapped > 0 && snapped < frames - 32)
            starts.push_back(snapped);
    }

    std::sort(starts.begin(), starts.end());
    starts.erase(std::unique(starts.begin(), starts.end()), starts.end());
    return starts;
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
    if (starts.front() > 0) starts.insert(starts.begin(), 0);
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
