#pragma once
#include <algorithm>
#include <array>
#include <cmath>

namespace sonicator::play {

// Allocation-free, real-time stereo widener with bass-mono crossover and 3-stage
// all-pass decorrelation. Widens true stereo samples and creates mono-compatible
// stereo width from mono material (added purely to the Side channel).
class PlayStereoWidener
{
public:
    void prepare(double sampleRate) noexcept
    {
        sr = std::max(8000.0, sampleRate);
        hpCoeff = (float) (1.0 - std::exp(-6.28318530717958647692 * 150.0 / sr));
        smoothCoeff = (float) (1.0 - std::exp(-1.0 / (sr * 0.015)));
        envCoeff = (float) (1.0 - std::exp(-1.0 / (sr * 0.030)));

        // Mutually prime short delay lengths (~1.7 ms, ~3.9 ms, ~7.1 ms) scaled by sample rate.
        const double msDelays[kStages] = { 1.73, 3.89, 7.11 };
        for (int s = 0; s < kStages; ++s)
        {
            const int len = std::clamp((int) std::llround(sr * msDelays[s] * 0.001), 8, kBufSize - 8);
            delayLen[(size_t) s] = len;
        }
        reset();
    }

    void reset() noexcept
    {
        for (auto& b : bufs) b.fill(0.0f);
        writePos.fill(0);
        midLo = 0.0f;
        sideLo = 0.0f;
        midEnv = 0.0f;
        sideEnv = 0.0f;
        smoothWidth = 0.0f;
    }

    void processSample(float& l, float& r, float targetWidth) noexcept
    {
        const float tgt = std::clamp(std::isfinite(targetWidth) ? targetWidth : 0.0f, 0.0f, 1.0f);
        smoothWidth += (tgt - smoothWidth) * smoothCoeff;
        if (smoothWidth <= 1e-5f && tgt <= 1e-5f)
            return;

        const float w = smoothWidth;
        const float mid = 0.5f * (l + r);
        const float side = 0.5f * (l - r);

        midEnv += (std::abs(mid) - midEnv) * envCoeff;
        sideEnv += (std::abs(side) - sideEnv) * envCoeff;

        // 1-pole bass-mono split (~150 Hz) so sub frequencies stay tight and centered.
        midLo += hpCoeff * (mid - midLo);
        const float midHi = mid - midLo;
        sideLo += hpCoeff * (side - sideLo);
        const float sideHi = side - sideLo;

        // 3 cascaded all-pass stages create flat-magnitude phase decorrelation for mono->stereo.
        static constexpr float kGains[kStages] = { 0.55f, -0.52f, 0.48f };
        float diff = midHi;
        for (int s = 0; s < kStages; ++s)
        {
            auto& buf = bufs[(size_t) s];
            int wp = writePos[(size_t) s];
            const int len = delayLen[(size_t) s];
            int rp = wp - len;
            if (rp < 0) rp += kBufSize;
            const float delayed = buf[(size_t) rp];
            const float g = kGains[s];
            const float y = -g * diff + delayed;
            buf[(size_t) wp] = diff + g * y;
            if (++wp >= kBufSize) wp = 0;
            writePos[(size_t) s] = wp;
            diff = y;
        }

        const float stereoRatio = std::clamp(sideEnv / (midEnv + 1e-4f), 0.0f, 1.0f);
        const float wideSide = sideLo + sideHi * (1.0f + 1.15f * w);
        const float synthWeight = (1.0f - 0.65f * stereoRatio) * 0.58f * w;
        const float outSide = wideSide + synthWeight * diff;
        const float outMid = mid * (1.0f - 0.08f * w);

        l = outMid + outSide;
        r = outMid - outSide;
    }

private:
    static constexpr int kStages = 3;
    static constexpr int kBufSize = 2048;

    double sr = 44100.0;
    float hpCoeff = 0.02f;
    float smoothCoeff = 0.002f;
    float envCoeff = 0.001f;
    std::array<int, kStages> delayLen { 76, 172, 314 };
    std::array<std::array<float, kBufSize>, kStages> bufs {};
    std::array<int, kStages> writePos {};
    float midLo = 0.0f;
    float sideLo = 0.0f;
    float midEnv = 0.0f;
    float sideEnv = 0.0f;
    float smoothWidth = 0.0f;
};

} // namespace sonicator::play
