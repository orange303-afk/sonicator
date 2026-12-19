#pragma once
#include "play/dsp/PlayTypes.h"
#include <juce_gui_basics/juce_gui_basics.h>
#include <functional>
#include <memory>

namespace sonicator::play {

// Bottom-right context card (matching the Figma sketch):
// - Instrument mode: Programs & Samples/Zones selector (SF2/KRZ/EXS/SFZ/NKI/AKP/SXT/XPM).
// - Tracker mode: Embedded sample slots selector.
// - Single sample mode: Catalog metadata (Key/Pitch/BPM/Type) + live MIDI expression meters.
class PlayContextPanel final : public juce::Component
{
public:
    PlayContextPanel();

    void setAsset(std::shared_ptr<const LoadedPlayAsset> asset);
    void setTelemetry(const PlayTelemetrySnapshot& tel);

    std::function<void(int programIndex)> onSelectProgram;
    std::function<void(int sampleIndex)> onSelectInstrumentSample;
    std::function<void(int slotIndex)> onSelectTrackerSlot;

    void paint(juce::Graphics&) override;
    void mouseDown(const juce::MouseEvent&) override;
    void mouseMove(const juce::MouseEvent&) override;
    void mouseExit(const juce::MouseEvent&) override;
    void mouseWheelMove(const juce::MouseEvent&, const juce::MouseWheelDetails&) override;

private:
    enum class Tab { Samples = 0, Programs = 1 };

    bool showingList() const noexcept;
    const std::vector<PlaySubItem>& activeItems() const;
    int selectedItemIndex() const;
    int rowAt(int y) const;
    void paintExpressionAndMeta(juce::Graphics&, juce::Rectangle<float>);

    std::shared_ptr<const LoadedPlayAsset> asset;
    PlayTelemetrySnapshot telemetry;
    Tab tab = Tab::Samples;
    int scrollY = 0;
    int hoveredRow = -1;
    static constexpr int headerH = 26;
    static constexpr int rowH = 24;
    juce::Rectangle<int> samplesTabRect, programsTabRect;
};

} // namespace sonicator::play
