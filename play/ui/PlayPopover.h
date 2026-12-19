#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include <functional>
#include <memory>

namespace sonicator::play {

// Embedded floating popover host inside PlayEditor: replaces ALL default JUCE PopupMenus,
// ComboBox dropdowns, and DialogWindows with styled in-window Studio cards.
class PlayPopoverOverlay final : public juce::Component
{
public:
    PlayPopoverOverlay();

    void show(std::unique_ptr<juce::Component> content,
              juce::Rectangle<int> anchorBounds,
              int desiredWidth,
              int desiredHeight,
              bool centered = false);
    void dismiss();
    bool isShowingContent() const noexcept { return body != nullptr; }

    std::function<void()> onDismissed;

    void paint(juce::Graphics&) override;
    void resized() override;
    void mouseDown(const juce::MouseEvent&) override;
    bool keyPressed(const juce::KeyPress&) override;

private:
    std::unique_ptr<juce::Component> body;
    juce::Rectangle<int> cardBounds;
    juce::Rectangle<int> anchor;
    int reqW = 260, reqH = 220;
    bool centreMode = false;
};

// Custom keyboard-navigable option list used inside PlayPopoverOverlay (zero juce::PopupMenu).
class PlayPickerList final : public juce::Component
{
public:
    PlayPickerList(const juce::String& titleText,
                   const juce::StringArray& optionLabels,
                   int selectedIdx,
                   std::function<void(int)> onPick);

    void paint(juce::Graphics&) override;
    void mouseMove(const juce::MouseEvent&) override;
    void mouseExit(const juce::MouseEvent&) override;
    void mouseDown(const juce::MouseEvent&) override;
    void mouseWheelMove(const juce::MouseEvent&, const juce::MouseWheelDetails&) override;
    bool keyPressed(const juce::KeyPress&) override;

private:
    int rowAt(int y) const;

    juce::String title;
    juce::StringArray options;
    int selected = -1;
    int hovered = -1;
    int scrollY = 0;
    static constexpr int headerH = 30;
    static constexpr int rowH = 28;
    std::function<void(int)> callback;
};

} // namespace sonicator::play
