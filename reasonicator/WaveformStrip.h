#pragma once
#include "ui/waveform/WaveformSelection.h"
#include "ui/waveform/WaveformView.h"
#include <optional>
#include <vector>

namespace sonicator::rea
{
class WaveformStrip final : public juce::Component, private juce::Thread, private juce::AsyncUpdater
{
public:
    WaveformStrip();
    ~WaveformStrip() override;

    void setFile(const juce::String& path);
    void clear();
    void paint(juce::Graphics&) override;
    void mouseDown(const juce::MouseEvent&) override;
    void mouseDrag(const juce::MouseEvent&) override;
    void mouseUp(const juce::MouseEvent&) override;
    void mouseWheelMove(const juce::MouseEvent&, const juce::MouseWheelDetails&) override;
    void setPlayhead(std::optional<double>);
    double selectionStart() const { return selected.valid() ? selected.start : 0.0; }

    std::function<void(selection::Range)> onSelectionChanged;
    std::function<void(double)> onAuditionStartChanged;
    std::function<void()> onDragSelection;

private:
    struct Peaks
    {
        std::vector<juce::Range<float>> levels;
        double lengthSeconds = 0.0;
        juce::String error;
    };
    Peaks readPeaks(const juce::File&, int requestGeneration);
    void run() override;
    void handleAsyncUpdate() override;
    double timeAt(float x) const;
    void setSelection(selection::Range);

    juce::String requested;
    Peaks peaks;
    std::optional<Peaks> completed;
    juce::CriticalSection lock;
    bool hasRequest = false, loading = false;
    std::atomic<int> generation { 0 };
    enum class Gesture { none, select, moveSelection, dragSelection };
    Gesture gesture = Gesture::none;
    selection::Range selected;
    selection::Range startRange;
    waveview::View view;
    std::optional<double> playhead, auditionStart;
    double anchorTime = 0.0;
};
} // namespace sonicator::rea
