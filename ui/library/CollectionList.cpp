#include "CollectionList.h"
#include "ui/shell/StudioControls.h"
#include "ui/shell/Theme.h"
#include <algorithm>
namespace sonicator {
namespace {
constexpr int rowHeight = 22;
constexpr int maximumRows = 4;
}
CollectionList::CollectionList()
{
    setComponentID("collectionsList");
    list.setComponentID("collectionsListBox");
    list.setModel(this);
    list.setRowHeight(rowHeight);
    list.setMultipleSelectionEnabled(false);
    list.setOutlineThickness(0);
    list.setMouseCursor(juce::MouseCursor::PointingHandCursor);
    addAndMakeVisible(list);
    applyColours();
}
void CollectionList::applyColours()
{
    list.setColour(juce::ListBox::backgroundColourId, theme::panel);
    list.setColour(juce::ListBox::outlineColourId, juce::Colours::transparentBlack);
    list.setColour(juce::ListBox::textColourId, theme::text);
}
void CollectionList::setEntries(std::vector<Entry> next)
{
    const bool same = next.size() == entries.size()
        && std::equal(next.begin(), next.end(), entries.begin(),
                      [](const Entry& a, const Entry& b)
                      {
                          return a.id == b.id && a.name == b.name;
                      });
    if (same) return;
    entries = std::move(next);
    list.updateContent();
    list.repaint();
    resized();
}
int CollectionList::preferredHeight() const
{
    if (entries.empty()) return 0;
    return rowHeight * juce::jmin((int) entries.size(), maximumRows) + 2;
}
void CollectionList::resized()
{
    list.setBounds(getLocalBounds());
}
int CollectionList::getNumRows()
{
    return (int) entries.size();
}
juce::String CollectionList::nameAt(int row) const
{
    return row >= 0 && row < (int) entries.size() ? entries[(size_t) row].name : juce::String();
}
int64_t CollectionList::idAt(int row) const
{
    return row >= 0 && row < (int) entries.size() ? entries[(size_t) row].id : 0;
}
void CollectionList::paintListBoxItem(int rowNumber, juce::Graphics& g, int width, int height,
                                      bool rowIsSelected)
{
    if (rowNumber < 0 || rowNumber >= (int) entries.size()) return;
    // A small folder-like mark keeps the rows readable as saved views rather than tags. It is a
    // painted glyph, so the list needs no images and follows the theme.
    g.fillAll(rowIsSelected ? theme::selection : theme::panel);
    auto area = juce::Rectangle<int>(10, 0, juce::jmax(0, width - 14), height);
    g.setColour(theme::accent.withAlpha(rowIsSelected ? 0.95f : 0.65f));
    auto mark = juce::Rectangle<float>(7.0f, (height - 7) * 0.5f, 7.0f, 7.0f);
    g.fillRoundedRectangle(mark, 1.5f);
    area.removeFromLeft(12);
    g.setColour(theme::text);
    g.setFont(studio::controlFont());
    g.drawFittedText(entries[(size_t) rowNumber].name, area, juce::Justification::centredLeft, 1);
}
void CollectionList::listBoxItemClicked(int row, const juce::MouseEvent& event)
{
    const auto id = idAt(row);
    if (id <= 0) return;
    if (event.mods.isPopupMenu())
    {
        if (onContextMenu) onContextMenu(id, event.getScreenPosition());
        return;
    }
    if (onSelect) onSelect(id);
}
void CollectionList::returnKeyPressed(int row)
{
    const auto id = idAt(row);
    if (id > 0 && onSelect) onSelect(id);
}
void CollectionList::lookAndFeelChanged()
{
    applyColours();
    list.repaint();
}
} // namespace sonicator
