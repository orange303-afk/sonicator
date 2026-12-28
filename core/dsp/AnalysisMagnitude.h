#pragma once
#include <juce_dsp/juce_dsp.h>
#if JUCE_WINDOWS && defined(_M_X64) && !defined(_M_ARM64EC) \
    && !JUCE_DSP_USE_INTEL_MKL && !JUCE_DSP_USE_STATIC_FFTW && !JUCE_DSP_USE_SHARED_FFTW \
    && !_IPP_SEQUENTIAL_STATIC && !_IPP_SEQUENTIAL_DYNAMIC && !_IPP_PARALLEL_STATIC && !_IPP_PARALLEL_DYNAMIC
#define SONICATOR_USE_MAGNITUDE_SSE2 1
#include <emmintrin.h>
#include <array>
#include <complex>

namespace sonicator::detail
{
// Four interleaved subtransforms run in parallel in the SSE2 lanes.
// Use the same radix order as the JUCE fallback so existing descriptors stay valid.
template<int order>
class MagnitudePlan
{
    static constexpr int n = 1 << order;
    static constexpr int laneSize = n / 4;
    static constexpr int first = order % 2 == 0 ? 4 : 2;
    static constexpr int groups = laneSize / first;
    struct Block { __m128 re, im; };
    struct Root { float re, im; };
    std::array<Root, n> roots;
    std::array<int, groups> offsets;

    static Block rotate(Block v, __m128 c, __m128 s) noexcept
    {
        return {_mm_sub_ps(_mm_mul_ps(v.re, c), _mm_mul_ps(v.im, s)),
                _mm_add_ps(_mm_mul_ps(v.re, s), _mm_mul_ps(v.im, c))};
    }

    static void combine(Block& a, Block& b, Block& c, Block& d) noexcept
    {
        const Block evenSum {_mm_add_ps(a.re,c.re), _mm_add_ps(a.im,c.im)};
        const Block evenDiff {_mm_sub_ps(a.re,c.re), _mm_sub_ps(a.im,c.im)};
        const Block oddSum {_mm_add_ps(b.re,d.re), _mm_add_ps(b.im,d.im)};
        const Block oddDiff {_mm_sub_ps(b.re,d.re), _mm_sub_ps(b.im,d.im)};
        a = {_mm_add_ps(evenSum.re,oddSum.re), _mm_add_ps(evenSum.im,oddSum.im)};
        b = {_mm_add_ps(evenDiff.re,oddDiff.im), _mm_sub_ps(evenDiff.im,oddDiff.re)};
        c = {_mm_sub_ps(evenSum.re,oddSum.re), _mm_sub_ps(evenSum.im,oddSum.im)};
        d = {_mm_sub_ps(evenDiff.re,oddDiff.im), _mm_add_ps(evenDiff.im,oddDiff.re)};
    }

public:
    MagnitudePlan()
    {
        for (int i = 0; i < laneSize; ++i)
        {
            const double angle = -juce::MathConstants<double>::twoPi * i / n;
            const auto x = (float)std::cos(angle), y = (float)std::sin(angle);
            roots[i] = {x, y};
            roots[i + laneSize] = {y, -x};
        }
        roots[n/2] = {-1, 0};
        for (int i = n/2 + 1; i < n; ++i)
            roots[i] = {roots[n-i].re, -roots[n-i].im};
        // Reverse the base-four digits for the iterative radix-four stages.
        for (int i = 0; i < groups; ++i)
        {
            int reversed = 0;
            for (int digit = 1; digit < groups; digit *= 4)
                reversed = 4 * reversed + (i / digit) % 4;
            offsets[i] = 4 * reversed;
        }
    }

    static void run(float* data) noexcept
    {
        static const MagnitudePlan plan;
        plan.transform(data);
    }

private:
    void transform(float* data) const noexcept
    {
        Block work[laneSize];
        for (int i = 0; i < groups; ++i)
        {
            const auto* src = data + offsets[i];
            auto* g = work + first*i;
            if constexpr (first == 2)
            {
                const auto a = _mm_loadu_ps(src);
                const auto b = _mm_loadu_ps(src + n/2);
                g[0] = {_mm_add_ps(a,b), _mm_setzero_ps()};
                g[1] = {_mm_sub_ps(a,b), _mm_setzero_ps()};
            }
            else
            {
                for (int j = 0; j < 4; ++j)
                    g[j] = {_mm_loadu_ps(src + laneSize*j), _mm_setzero_ps()};
                combine(g[0], g[1], g[2], g[3]);
            }
        }
        for (int width = first * 4; width <= laneSize; width *= 4)
        {
            const int quarter = width / 4;
            for (int base = 0; base < laneSize; base += width)
                for (int k = 0; k < quarter; ++k)
                {
                    auto* group = work + base + k;
                    for (int j = 1; j <= 3; ++j)
                    {
                        const auto root = roots[k * (n / width) * j];
                        auto& v = group[j * quarter];
                        v = rotate(v, _mm_set1_ps(root.re), _mm_set1_ps(root.im));
                    }
                    combine(group[0], group[quarter], group[2*quarter], group[3*quarter]);
                }
        }
        // Transpose the four subtransforms for the final stage. Only bins 0..N/2 are read.
        for (int k = 0; k < laneSize; k += 4)
        {
            auto* g = work + k;
            _MM_TRANSPOSE4_PS(g[0].re, g[1].re, g[2].re, g[3].re);
            _MM_TRANSPOSE4_PS(g[0].im, g[1].im, g[2].im, g[3].im);
            for (int j = 1; j <= 3; ++j)
            {
                const auto* t = roots.data() + k*j;
                g[j] = rotate(g[j], _mm_setr_ps(t[0].re,t[j].re,t[2*j].re,t[3*j].re),
                                    _mm_setr_ps(t[0].im,t[j].im,t[2*j].im,t[3*j].im));
            }
            combine(g[0], g[1], g[2], g[3]);
            for (int j = 0; j < 2; ++j)
            {
                float re[4], im[4];
                _mm_storeu_ps(re, g[j].re);
                _mm_storeu_ps(im, g[j].im);
                for (int i = 0; i < 4; ++i)
                    data[laneSize*j+k+i] = std::abs(std::complex<float>(re[i], im[i]));
            }
            if (k == 0) data[n/2] = std::abs(_mm_cvtss_f32(g[2].re));
        }
    }
};
}
#endif

namespace sonicator
{
// Input is windowed. Only the non-negative magnitudes are part of this contract.
inline void analysisMagnitudes(const juce::dsp::FFT& fft, float* data)
{
   #if defined(SONICATOR_USE_MAGNITUDE_SSE2)
    switch (fft.getSize())
    {
        case 1024: return detail::MagnitudePlan<10>::run(data);
        case 2048: return detail::MagnitudePlan<11>::run(data);
        case 4096: return detail::MagnitudePlan<12>::run(data);
        case 8192: return detail::MagnitudePlan<13>::run(data);
        default: break;
    }
   #endif
    fft.performFrequencyOnlyForwardTransform(data, true);
}
}

#undef SONICATOR_USE_MAGNITUDE_SSE2
