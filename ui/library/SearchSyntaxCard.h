#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include <vector>

namespace sonicator
{
// The reference a person gets by resting the pointer on the search field's magnifier. It is a
// painted card, not a menu: it never takes focus, never takes a click, and it lists only what
// parseSearchTerms actually reads, so a hint can never promise a syntax the query does not have.
class SearchSyntaxCard final : public juce::Component
{
public:
    struct Row
    {
        juce::String token;
        juce::String meaning;
    };

    SearchSyntaxCard();

    // Every example the card shows, in the order it draws them. One row per printed line.
    static const std::vector<Row>& rows();
    // Two columns when the field is wide enough to hold them without wrapping a meaning.
    static int columnsFor(int width);
    int preferredHeight(int width) const;

    void paint(juce::Graphics&) override;
    // A pass-through surface: the library behind the card keeps every click and every hover.
    bool hitTest(int, int) override { return false; }

private:
    static constexpr int padding = 14;
    static constexpr int rowHeight = 21;
    static constexpr int headerHeight = 30;
    static constexpr int columnGap = 18;
    static constexpr int tokenWidth = 126;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(SearchSyntaxCard)
};
} // namespace sonicator
