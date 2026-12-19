#pragma once
#include "PlayTypes.h"
#include <algorithm>
#include <cmath>

namespace sonicator::play {

// Cytomic / Andrew Simper Zero-Delay Feedback TPT State Variable Filter.
// Strictly allocation-free, denormal-safe, and stable under rapid cutoff modulation.
class PlayTptFilter
{
public:
    void reset() noexcept
    {
        ic1eqL = ic2eqL = ic1eqR = ic2eqR = 0.0f;
        ic1eq2L = ic2eq2L = ic1eq2R = ic2eq2R = 0.0f;
    }

    void setCoefficients(double sampleRate, float cutoffHz, float resonanceNorm) noexcept
    {
        const float sr = (float) std::max(8000.0, sampleRate);
        const float fc = std::clamp(cutoffHz, 20.0f, sr * 0.45f);
        const float q = 0.7071f + std::clamp(resonanceNorm, 0.0f, 0.96f) * 11.3f;
        const float g = std::tan(3.14159265359f * fc / sr);
        k = 1.0f / q;
        a1 = 1.0f / (1.0f + g * (g + k));
        a2 = g * a1;
        a3 = g * a2;
    }

    inline void processStereo(PlayFilterMode mode, float& left, float& right) noexcept
    {
        if (mode == PlayFilterMode::Off) return;
        processChannel(mode, left, ic1eqL, ic2eqL, ic1eq2L, ic2eq2L);
        processChannel(mode, right, ic1eqR, ic2eqR, ic1eq2R, ic2eq2R);
    }

private:
    float a1 = 1.0f, a2 = 0.0f, a3 = 0.0f, k = 1.4142f;
    float ic1eqL = 0.0f, ic2eqL = 0.0f, ic1eqR = 0.0f, ic2eqR = 0.0f;
    float ic1eq2L = 0.0f, ic2eq2L = 0.0f, ic1eq2R = 0.0f, ic2eq2R = 0.0f;

    inline void processStage(float v0, float& ic1, float& ic2, float& lp, float& bp, float& hp) const noexcept
    {
        const float v3 = v0 - ic2;
        const float v1 = a1 * ic1 + a2 * v3;
        const float v2 = ic2 + a2 * ic1 + a3 * v3;
        ic1 = 2.0f * v1 - ic1;
        ic2 = 2.0f * v2 - ic2;
        if (std::abs(ic1) < 1e-20f) ic1 = 0.0f;
        if (std::abs(ic2) < 1e-20f) ic2 = 0.0f;
        lp = v2;
        bp = v1;
        hp = v0 - k * v1 - v2;
    }

    inline void processChannel(PlayFilterMode mode, float& sample,
                               float& s1, float& s2, float& s3, float& s4) const noexcept
    {
        float lp = 0.0f, bp = 0.0f, hp = 0.0f;
        processStage(sample, s1, s2, lp, bp, hp);
        switch (mode)
        {
            case PlayFilterMode::LowPass12: sample = lp; break;
            case PlayFilterMode::LowPass24:
            {
                float lp2 = 0.0f, bp2 = 0.0f, hp2 = 0.0f;
                processStage(lp, s3, s4, lp2, bp2, hp2);
                sample = lp2;
                break;
            }
            case PlayFilterMode::HighPass12: sample = hp; break;
            case PlayFilterMode::BandPass12: sample = bp; break;
            case PlayFilterMode::Off: break;
        }
        if (! std::isfinite(sample)) sample = 0.0f;
    }
};

} // namespace sonicator::play
