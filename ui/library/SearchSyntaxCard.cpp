#include "SearchSyntaxCard.h"
#include "ui/shell/DesignTokens.h"
#include "ui/shell/Theme.h"

namespace sonicator
{
namespace
{
// Tokens are drawn in the text colour and meanings muted, so a glance finds the token first.
const std::vector<SearchSyntaxCard::Row> reference {
    { "\"rimshot\"", "exact word" },
    { "\"deep house\"", "exact phrase" },
    { "-909", "exclude" },
    { "kick|snare", "either word" },
    { "type:kick", "sample type" },
    { "tag:909", "tag by name" },
    { "key:Am", "key" },
    { "note:C4", "sampler root note" },
    { "genre:house", "genre" },
    { "category:footsteps", "UCS category, subcategory or CatID" },
    { "ext:wav", "format; *.rx2 is a name mask" },
    { "bpm:120-130", "tempo; >128, <90" },
    { "dur:<2", "length in seconds" },
    { "size:>10mb", "file size" },
    { "name:kick", "file name only, no path" },
    { "star:yes", "starred" },
};
} // namespace

SearchSyntaxCard::SearchSyntaxCard()
{
    setComponentID("searchSyntaxHelp");
    setInterceptsMouseClicks(false, false);
    setAccessible(false);
}

const std::vector<SearchSyntaxCard::Row>& SearchSyntaxCard::rows()
{
    return reference;
}

int SearchSyntaxCard::columnsFor(int width)
{
    return width >= 2 * (padding + tokenWidth + 96) + columnGap ? 2 : 1;
}

int SearchSyntaxCard::preferredHeight(int width) const
{
    const auto columns = columnsFor(width);
    const int lines = ((int) reference.size() + columns - 1) / columns;
    return padding * 2 + headerHeight + lines * rowHeight;
}

void SearchSyntaxCard::paint(juce::Graphics& g)
{
    const auto bounds = getLocalBounds().toFloat().reduced(0.5f);
    g.setColour(theme::panel);
    g.fillRoundedRectangle(bounds, studio::panelRadius);
    g.setColour(theme::line);
    g.drawRoundedRectangle(bounds, studio::panelRadius, 1.0f);

    auto content = getLocalBounds().reduced(padding);
    g.setColour(theme::muted);
    g.setFont(studio::sectionFont());
    g.drawText("SEARCH SYNTAX", content.removeFromTop(headerHeight - 8),
               juce::Justification::centredLeft, false);
    content.removeFromTop(8);

    const auto columns = columnsFor(getWidth());
    const int columnWidth = (content.getWidth() - (columns - 1) * columnGap) / columns;
    const int perColumn = ((int) reference.size() + columns - 1) / columns;

    const auto tokenFont = fonts::font(12.5f, fonts::Weight::medium);
    const auto meaningFont = fonts::font(12.0f);
    for (size_t i = 0; i < reference.size(); ++i)
    {
        const auto column = (int) i / perColumn;
        const auto line = (int) i % perColumn;
        auto row = juce::Rectangle<int>(content.getX() + column * (columnWidth + columnGap),
                                        content.getY() + line * rowHeight,
                                        columnWidth, rowHeight);
        auto token = row.removeFromLeft(juce::jmin(tokenWidth, row.getWidth()));
        g.setColour(theme::text);
        g.setFont(tokenFont);
        g.drawText(reference[i].token, token, juce::Justification::centredLeft, true);
        g.setColour(theme::muted);
        g.setFont(meaningFont);
        g.drawText(reference[i].meaning, row, juce::Justification::centredLeft, true);
    }
}
} // namespace sonicator
