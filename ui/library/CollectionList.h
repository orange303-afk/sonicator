#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include <functional>
#include <vector>
namespace sonicator {
// The saved-query list in the sidebar. It is a shortcut list, not a second library: a click
// applies the stored filter to the main table, and the row menu renames or deletes it.
class CollectionList final : public juce::Component,
                             private juce::ListBoxModel
{
public:
    struct Entry
    {
        int64_t id = 0;
        juce::String name;
    };
    CollectionList();
    void setEntries(std::vector<Entry> entries);
    int count() const { return (int) entries.size(); }
    // The height the sidebar needs for up to four rows; the list scrolls beyond that.
    int preferredHeight() const;
    void resized() override;
    void lookAndFeelChanged() override;
    std::function<void(int64_t)> onSelect;
    std::function<void(int64_t, juce::Point<int>)> onContextMenu;
private:
    int getNumRows() override;
    void paintListBoxItem(int rowNumber, juce::Graphics&, int width, int height,
                          bool rowIsSelected) override;
    void listBoxItemClicked(int row, const juce::MouseEvent&) override;
    void returnKeyPressed(int row) override;
    juce::String nameAt(int row) const;
    int64_t idAt(int row) const;
    void applyColours();
    juce::ListBox list;
    std::vector<Entry> entries;
};
} // namespace sonicator
