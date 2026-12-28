#pragma once
#include <juce_dsp/juce_dsp.h>
#include <array>
#include <memory>

namespace sonicator
{
// Offline workers repeatedly use the same transform sizes. Keep plans private to
// each thread, with no audio samples or file-specific state in the cache.
struct AnalysisFft
{
    explicit AnalysisFft(int order)
        : fft(order), window(size_t{1} << order, juce::dsp::WindowingFunction<float>::hann, false) {}

    static const AnalysisFft& forOrder(int order)
    {
        // 1024 through 32768 samples, including the zero-padded pitch transform.
        static thread_local std::array<std::unique_ptr<AnalysisFft>, 6> plans;
        auto& plan = plans.at(static_cast<size_t>(order - 10));
        if (!plan) plan = std::make_unique<AnalysisFft>(order);
        return *plan;
    }

    juce::dsp::FFT fft;
    juce::dsp::WindowingFunction<float> window;
};
}
