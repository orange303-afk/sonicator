#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include <functional>

namespace sonicator::play {

// Custom recessed pill rail for mode switching (Oneshot | Loop | Slice) or Instrument badge.
class PlaySegmentedBar final : public juce::Component,
                               public juce::SettableTooltipClient
{
public:
    PlaySegmentedBar();

    void setItems(const juce::StringArray& labels);
    void setSelectedIndex(int index, bool notify = false);
    int selectedIndex() const noexcept { return selected; }
    void setReadOnlyBadge(const juce::String& badgeText);
    void clearReadOnlyBadge();

    std::function<void(int)> onSelect;

    void paint(juce::Graphics&) override;
    void mouseDown(const juce::MouseEvent&) override;
    void mouseMove(const juce::MouseEvent&) override;
    void mouseExit(const juce::MouseEvent&) override;

private:
    int indexAt(juce::Point<int> p) const;

    juce::StringArray items { "Oneshot", "Loop", "Slice" };
    juce::String badge;
    int selected = 0;
    int hovered = -1;
};

} // namespace sonicator::play
