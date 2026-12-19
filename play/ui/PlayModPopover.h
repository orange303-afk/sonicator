#pragma once
#include "play/dsp/PlayEngine.h"
#include "play/dsp/PlayTypes.h"
#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>
#include <array>
#include <functional>
#include <memory>

namespace sonicator::play {

// Studio 8-slot Modulation Matrix popover anchored above the bottom deck (same overlay host as EQ).
// Features mode-aware target availability (dimming inactive targets), bipolar -100%..+100% drag bars
// with fine adjustment and inline numeric entry, LINK badges for bidirectional deck/settings controls,
// and an embedded styled source/target picker sub-overlay.
class PlayModPopover final : public juce::Component,
                             private juce::Timer
{
public:
    static constexpr int preferredWidth = 548;
    static constexpr int preferredHeight = 382;

    PlayModPopover(juce::AudioProcessorValueTreeState& apvts,
                   PlayEngine& engine,
                   std::function<void()> onOpenLfo = {});
    ~PlayModPopover() override;

    // Public helpers for automated tests.
    int slotRowCount() const noexcept { return maxModSlots; }
    bool isTargetAvailableInCurrentMode(ModTarget target) const noexcept;
    bool isSlotTargetInactiveInUi(int slotIndex) const noexcept;
    void openTargetPickerForSlot(int slotIndex);
    void closePicker();
    bool isPickerOpen() const noexcept { return pickerSlot >= 0; }

    void paint(juce::Graphics&) override;
    void resized() override;
    void mouseDown(const juce::MouseEvent&) override;
    void mouseDrag(const juce::MouseEvent&) override;
    void mouseUp(const juce::MouseEvent&) override;
    void mouseMove(const juce::MouseEvent&) override;
    void mouseExit(const juce::MouseEvent&) override;
    void mouseDoubleClick(const juce::MouseEvent&) override;
    void mouseWheelMove(const juce::MouseEvent&, const juce::MouseWheelDetails&) override;
    bool keyPressed(const juce::KeyPress&) override;

private:
    struct SlotRowRects
    {
        juce::Rectangle<float> row;
        juce::Rectangle<float> srcPill;
        juce::Rectangle<float> dstPill;
        juce::Rectangle<float> amtBar;
        juce::Rectangle<float> valText;
        juce::Rectangle<float> clearBtn;
    };

    void timerCallback() override;
    PlayMode currentMode() const noexcept;
    int readChoice(const char* id, int fallback) const noexcept;
    float readFloat(const char* id, float fallback) const noexcept;
    void setChoice(const char* id, int value);
    void setAmountRaw(int slot, float value);
    void beginAmountGesture(int slot);
    void dragAmountGesture(int slot, float value);
    void endAmountGesture(int slot);
    void showInlineAmountEditor(int slot);
    void commitInlineAmountEditor();
    void dismissInlineAmountEditor();
    void openPicker(int slot, bool isTarget);
    void layoutRows();
    bool isSlotLinked(int slot) const noexcept;
    static juce::String modeLabel(PlayMode m);
    static juce::String sourceLabel(ModSource s, bool shortForm = false);
    static juce::String targetLabel(ModTarget t, bool shortForm = false);
    static juce::String targetModeRequirement(ModTarget t);

    juce::AudioProcessorValueTreeState& state;
    PlayEngine& playEngine;
    std::function<void()> openLfoCallback;

    std::array<std::unique_ptr<juce::ParameterAttachment>, maxModSlots> amtAttachments;
    std::array<SlotRowRects, maxModSlots> rowRects;

    juce::TextButton lfoBtn { "LFO" };
    juce::TextButton resetBtn { "Reset" };

    PlayMode cachedMode = PlayMode::Oneshot;
    PlayTelemetrySnapshot lastTel;

    int dragAmtSlot = -1;
    bool amtGestureActive = false;
    int hoverSlot = -1;
    int hoverPart = 0; // 0=none, 1=src, 2=dst, 3=amt, 4=clear

    // Embedded picker sub-overlay inside PlayModPopover
    class PickerOverlay;
    std::unique_ptr<PickerOverlay> picker;
    int pickerSlot = -1;
    bool pickerIsTarget = false;

    std::unique_ptr<juce::TextEditor> inlineEditor;
    int inlineEditorSlot = -1;
};

} // namespace sonicator::play
