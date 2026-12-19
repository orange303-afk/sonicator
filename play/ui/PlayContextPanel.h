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
class PlayContextPanel final : public juce::Component,
                               public juce::SettableTooltipClient
{
public:
    PlayContextPanel();

    void setAsset(std::shared_ptr<const LoadedPlayAsset> asset);
    void setTelemetry(const PlayTelemetrySnapshot& tel);

    std::function<void(int programIndex)> onSelectProgram;
    std::function<void(int sampleIndex)> onSelectInstrumentSample;
    std::function<void(int slotIndex)> onSelectTrackerSlot;
    std::function<void(int64_t tagId)> onTagClicked;

    juce::Rectangle<float> tagPillBoundsForTest() const noexcept { return tagPillRect; }

    void paint(juce::Graphics&) override;
    void resized() override;
    void mouseDown(const juce::MouseEvent&) override;
    void mouseDrag(const juce::MouseEvent&) override;
    void mouseUp(const juce::MouseEvent&) override;
    void mouseMove(const juce::MouseEvent&) override;
    void mouseExit(const juce::MouseEvent&) override;
    void mouseWheelMove(const juce::MouseEvent&, const juce::MouseWheelDetails&) override;

private:
    enum class Tab { Samples = 0, Programs = 1 };

    bool showingList() const noexcept;
    const std::vector<PlaySubItem>& activeItems() const;
    int selectedItemIndex() const;
    int rowAt(int y) const;
    int maxScrollY() const noexcept;
    bool hasScrollbar() const noexcept;
    juce::Rectangle<int> scrollbarLaneRect() const noexcept;
    juce::Rectangle<float> scrollbarThumbRect() const noexcept;
    void paintExpressionCard(juce::Graphics&, juce::Rectangle<float>);
    void paintSampleInfoCard(juce::Graphics&, juce::Rectangle<float>);
    void updateInfoTooltip();

    std::shared_ptr<const LoadedPlayAsset> asset;
    PlayTelemetrySnapshot telemetry;
    Tab tab = Tab::Samples;
    int scrollY = 0;
    int hoveredRow = -1;
    bool scrollbarHovered = false;
    bool draggingScrollbar = false;
    int scrollDragStartY = 0;
    int scrollDragStartVal = 0;
    static constexpr int headerH = 26;
    static constexpr int rowH = 24;
    static constexpr int scrollbarLaneW = 12;
    juce::Rectangle<int> samplesTabRect, programsTabRect;
    juce::Rectangle<float> tagPillRect;
    int64_t tagPillId = 0;
    bool tagPillHovered = false;
};

} // namespace sonicator::play
