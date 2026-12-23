#include "PlayBrowserPanel.h"
#include "core/audio/StereoPair.h"
#include "core/database/CatalogCompatibility.h"
#include "core/database/PathRelocation.h"
#include "core/smart/KeyNames.h"
#include "core/smart/NameHeuristics.h"
#include "ui/shell/ActionIcons.h"
#include "ui/shell/AppFonts.h"
#include "ui/shell/DesignTokens.h"
#include "ui/shell/StudioControls.h"
#include "ui/shell/Theme.h"
#include <algorithm>
#include <cmath>
#include <map>

namespace sonicator::play {
namespace {

constexpr int kSplitterH = 8;
constexpr int kMinLibH = 64;
constexpr int kMinFavH = 64;
constexpr int kMinFilesH = 96;

class TagsFilterPopover final : public juce::Component
{
public:
    TagsFilterPopover(std::vector<Tag> allTags,
                      std::vector<int64_t> activeIds,
                      std::function<void(std::vector<int64_t>)> onChanged)
        : tags(std::move(allTags)), selected(std::move(activeIds)), changed(std::move(onChanged))
    {
        search.setTextToShowWhenEmpty("Filter tags...", theme::muted);
        search.setFont(fonts::font(11.5f));
        search.setIndents(8, 0);
        search.onTextChange = [this] { rebuild(); };
        addAndMakeVisible(search);

        clearBtn.setButtonText("Clear");
        clearBtn.getProperties().set(studio::properties::chip, 2);
        studio::setCompactChip(clearBtn, true);
        clearBtn.onClick = [this]
        {
            selected.clear();
            if (changed != nullptr) changed(selected);
            repaint();
        };
        addAndMakeVisible(clearBtn);
        rebuild();
    }

    void rebuild()
    {
        visible.clear();
        const auto q = search.getText().trim().toLowerCase();
        for (const auto& t : tags)
            if (q.isEmpty() || t.name.toLowerCase().contains(q))
                visible.push_back(t);
        scrollY = 0;
        repaint();
    }

    void paint(juce::Graphics& g) override
    {
        g.setFont(fonts::font(10.0f, fonts::Weight::semiBold).withExtraKerningFactor(0.10f));
        g.setColour(theme::muted);
        g.drawText("FILTER BY TAGS", 12, 8, getWidth() - 78, 22, juce::Justification::centredLeft);

        const int listTop = 70;
        g.setColour(theme::line);
        g.drawHorizontalLine(listTop - 1, 8.0f, (float) getWidth() - 8.0f);

        if (visible.empty())
        {
            g.setFont(fonts::font(11.5f));
            g.setColour(theme::muted);
            g.drawText("No tags found", 12, listTop, getWidth() - 24, getHeight() - listTop, juce::Justification::centred);
            return;
        }

        g.saveState();
        g.reduceClipRegion(0, listTop, getWidth(), juce::jmax(0, getHeight() - listTop - 6));
        for (size_t i = 0; i < visible.size(); ++i)
        {
            const int y = listTop + 4 + (int) i * rowH - scrollY;
            if (y + rowH < listTop || y > getHeight()) continue;
            const auto row = juce::Rectangle<int>(6, y + 1, getWidth() - 12, rowH - 2).toFloat();
            const bool isOn = std::find(selected.begin(), selected.end(), visible[i].id) != selected.end();
            const bool isHov = ((int) i == hovered);
            if (isOn) { g.setColour(theme::selection); g.fillRoundedRectangle(row, 6.0f); }
            else if (isHov) { g.setColour(theme::hover.withAlpha(0.7f)); g.fillRoundedRectangle(row, 6.0f); }

            g.setColour(juce::Colour(visible[i].colour));
            g.fillEllipse(row.getX() + 9.0f, row.getCentreY() - 3.5f, 7.0f, 7.0f);

            g.setFont(fonts::font(11.5f, isOn ? fonts::Weight::semiBold : fonts::Weight::regular));
            g.setColour(isOn ? theme::text : theme::text.withAlpha(0.86f));
            g.drawText(visible[i].name, row.withTrimmedLeft(22.0f).withTrimmedRight(56.0f),
                       juce::Justification::centredLeft, true);

            g.setFont(fonts::font(10.0f));
            g.setColour(isOn ? theme::accent : theme::muted);
            const juce::String right = isOn
                ? juce::String::fromUTF8("\xe2\x9c\x93 ") + juce::String(visible[i].sampleCount)
                : juce::String(visible[i].sampleCount);
            g.drawText(right, row.withTrimmedLeft(row.getWidth() - 52.0f).withTrimmedRight(8.0f),
                       juce::Justification::centredRight, false);
        }
        g.restoreState();
    }

    void resized() override
    {
        clearBtn.setBounds(getWidth() - 58, 8, 46, 22);
        search.setBounds(10, 36, getWidth() - 20, 26);
    }

    void mouseMove(const juce::MouseEvent& e) override
    {
        const int idx = rowAt(e.y);
        if (idx != hovered) { hovered = idx; repaint(); }
    }

    void mouseDown(const juce::MouseEvent& e) override
    {
        const int idx = rowAt(e.y);
        if (idx < 0 || idx >= (int) visible.size()) return;
        const int64_t id = visible[(size_t) idx].id;
        auto it = std::find(selected.begin(), selected.end(), id);
        if (it != selected.end()) selected.erase(it);
        else selected.push_back(id);
        if (changed != nullptr) changed(selected);
        repaint();
    }

    void mouseWheelMove(const juce::MouseEvent&, const juce::MouseWheelDetails& wheel) override
    {
        const int maxScroll = juce::jmax(0, (int) visible.size() * rowH - (getHeight() - 74));
        scrollY = juce::jlimit(0, maxScroll, scrollY - juce::roundToInt(wheel.deltaY * 72.0f));
        repaint();
    }

private:
    int rowAt(int y) const
    {
        if (y < 74) return -1;
        const int idx = (y - 74 + scrollY) / rowH;
        return (idx >= 0 && idx < (int) visible.size()) ? idx : -1;
    }
    static constexpr int rowH = 26;
    std::vector<Tag> tags;
    std::vector<Tag> visible;
    std::vector<int64_t> selected;
    std::function<void(std::vector<int64_t>)> changed;
    juce::TextEditor search;
    juce::TextButton clearBtn;
    int hovered = -1;
    int scrollY = 0;
};

class TypeFilterPopover final : public juce::Component
{
public:
    TypeFilterPopover(juce::StringArray allTypes,
                      juce::String current,
                      std::function<void(juce::String)> onPick)
        : types(std::move(allTypes)), selected(std::move(current)), picked(std::move(onPick))
    {
        search.setTextToShowWhenEmpty("Filter type...", theme::muted);
        search.setFont(fonts::font(11.5f));
        search.setIndents(8, 0);
        search.onTextChange = [this] { rebuild(); };
        addAndMakeVisible(search);
        rebuild();
    }

    void rebuild()
    {
        visible.clear();
        const auto q = search.getText().trim().toLowerCase();
        visible.add("All types");
        for (const auto& t : types)
            if (q.isEmpty() || t.toLowerCase().contains(q))
                visible.add(t);
        scrollY = 0;
        repaint();
    }

    void paint(juce::Graphics& g) override
    {
        g.setFont(fonts::font(10.0f, fonts::Weight::semiBold).withExtraKerningFactor(0.10f));
        g.setColour(theme::muted);
        g.drawText("FILTER BY TYPE", 12, 8, getWidth() - 24, 22, juce::Justification::centredLeft);
        g.setColour(theme::line);
        g.drawHorizontalLine(69, 8.0f, (float) getWidth() - 8.0f);

        g.saveState();
        g.reduceClipRegion(0, 70, getWidth(), juce::jmax(0, getHeight() - 76));
        for (int i = 0; i < visible.size(); ++i)
        {
            const int y = 74 + i * rowH - scrollY;
            if (y + rowH < 70 || y > getHeight()) continue;
            const auto row = juce::Rectangle<int>(6, y + 1, getWidth() - 12, rowH - 2).toFloat();
            const bool isAll = (i == 0);
            const bool isOn = isAll ? selected.isEmpty() : selected.equalsIgnoreCase(visible[i]);
            if (isOn) { g.setColour(theme::selection); g.fillRoundedRectangle(row, 6.0f); }
            else if (i == hovered) { g.setColour(theme::hover.withAlpha(0.7f)); g.fillRoundedRectangle(row, 6.0f); }
            g.setFont(fonts::font(11.5f, isOn ? fonts::Weight::semiBold : fonts::Weight::regular));
            g.setColour(isOn ? theme::text : theme::text.withAlpha(0.86f));
            g.drawText(visible[i], row.withTrimmedLeft(10.0f).withTrimmedRight(10.0f),
                       juce::Justification::centredLeft, true);
        }
        g.restoreState();
    }

    void resized() override { search.setBounds(10, 36, getWidth() - 20, 26); }
    void mouseMove(const juce::MouseEvent& e) override
    {
        const int idx = rowAt(e.y);
        if (idx != hovered) { hovered = idx; repaint(); }
    }
    void mouseDown(const juce::MouseEvent& e) override
    {
        const int idx = rowAt(e.y);
        if (idx < 0 || idx >= visible.size()) return;
        if (picked != nullptr) picked(idx == 0 ? juce::String() : visible[idx]);
    }
    void mouseWheelMove(const juce::MouseEvent&, const juce::MouseWheelDetails& wheel) override
    {
        const int maxScroll = juce::jmax(0, visible.size() * rowH - (getHeight() - 74));
        scrollY = juce::jlimit(0, maxScroll, scrollY - juce::roundToInt(wheel.deltaY * 72.0f));
        repaint();
    }

private:
    int rowAt(int y) const
    {
        if (y < 74) return -1;
        const int idx = (y - 74 + scrollY) / rowH;
        return (idx >= 0 && idx < visible.size()) ? idx : -1;
    }
    static constexpr int rowH = 26;
    juce::StringArray types, visible;
    juce::String selected;
    std::function<void(juce::String)> picked;
    juce::TextEditor search;
    int hovered = -1;
    int scrollY = 0;
};

class FileLimitPopover final : public juce::Component
{
public:
    FileLimitPopover(int currentLimit, std::function<void(int)> onPickLimit)
        : activeLimit(currentLimit), onPick(std::move(onPickLimit))
    {
        setRepaintsOnMouseActivity(true);
    }

    void paint(juce::Graphics& g) override
    {
        g.setFont(fonts::font(10.0f, fonts::Weight::semiBold).withExtraKerningFactor(0.10f));
        g.setColour(theme::muted);
        g.drawText("MAX FILES", 12, 6, getWidth() - 24, 20, juce::Justification::centredLeft, false);

        g.setColour(theme::line.withAlpha(0.75f));
        g.drawHorizontalLine(28, 10.0f, (float) getWidth() - 10.0f);

        for (int i = 0; i < optionCount; ++i)
        {
            const auto row = rowBounds(i).toFloat();
            const bool isCur = (options[i].value == activeLimit);
            const bool isHov = (i == hovered);
            if (isCur)
            {
                g.setColour(theme::selection);
                g.fillRoundedRectangle(row, 5.0f);
            }
            else if (isHov)
            {
                g.setColour(theme::hover.withAlpha(0.75f));
                g.fillRoundedRectangle(row, 5.0f);
            }

            if (isCur)
            {
                g.setColour(theme::accent);
                g.fillEllipse(row.getX() + 9.0f, row.getCentreY() - 2.5f, 5.0f, 5.0f);
            }

            g.setFont(fonts::font(11.5f, isCur ? fonts::Weight::semiBold : fonts::Weight::regular));
            g.setColour(isCur ? theme::accent : (isHov ? theme::text : theme::text.withAlpha(0.88f)));
            g.drawText(juce::String::fromUTF8(options[i].label), row.withTrimmedLeft(20.0f).withTrimmedRight(8.0f),
                       juce::Justification::centredLeft, false);
        }
    }

    void mouseMove(const juce::MouseEvent& e) override
    {
        const int idx = rowAt(e.y);
        if (idx != hovered) { hovered = idx; repaint(); }
    }

    void mouseExit(const juce::MouseEvent&) override
    {
        if (hovered != -1) { hovered = -1; repaint(); }
    }

    void mouseDown(const juce::MouseEvent& e) override
    {
        const int idx = rowAt(e.y);
        if (idx >= 0 && idx < optionCount && onPick != nullptr)
            onPick(options[idx].value);
    }

private:
    struct Option { int value; const char* label; };
    static constexpr int optionCount = 5;
    static constexpr Option options[optionCount] = {
        { 100, "100" },
        { 500, "500" },
        { 1000, "1000" },
        { 5000, "5000" },
        { 0, "\xe2\x88\x9e  (All)" }
    };
    static constexpr int listTop = 34;
    static constexpr int rowH = 26;

    juce::Rectangle<int> rowBounds(int idx) const noexcept
    {
        return { 6, listTop + idx * rowH, getWidth() - 12, rowH - 2 };
    }

    int rowAt(int y) const noexcept
    {
        if (y < listTop) return -1;
        const int idx = (y - listTop) / rowH;
        return (idx >= 0 && idx < optionCount) ? idx : -1;
    }

    int activeLimit = 500;
    std::function<void(int)> onPick;
    int hovered = -1;
};

class ShowFilterPopover final : public juce::Component
{
public:
    ShowFilterPopover(PlayBrowserPanel::FilterOptions initialOpts,
                      std::function<void(const PlayBrowserPanel::FilterOptions&)> onOptsChanged)
        : opts(initialOpts),
          optsChanged(std::move(onOptsChanged))
    {
        resetBtn.setButtonText("Reset");
        resetBtn.getProperties().set(studio::properties::chip, 2);
        studio::setCompactChip(resetBtn, true);
        resetBtn.onClick = [this]
        {
            opts = {};
            if (optsChanged != nullptr) optsChanged(opts);
            updateResetVisibility();
            repaint();
        };
        addChildComponent(resetBtn);
        updateResetVisibility();
    }

    bool optionValue(int idx) const noexcept
    {
        switch (idx)
        {
            case 0: return opts.hideEmpty;
            case 1: return opts.hideDuplicates;
            case 2: return opts.mergeStereoPairs;
            case 3: return opts.showLoops;
            case 4: return opts.showOneShots;
            default: return false;
        }
    }

    void toggleOption(int idx)
    {
        switch (idx)
        {
            case 0: opts.hideEmpty = ! opts.hideEmpty; break;
            case 1: opts.hideDuplicates = ! opts.hideDuplicates; break;
            case 2: opts.mergeStereoPairs = ! opts.mergeStereoPairs; break;
            case 3: opts.showLoops = ! opts.showLoops; break;
            case 4: opts.showOneShots = ! opts.showOneShots; break;
            default: return;
        }
        updateResetVisibility();
        if (optsChanged != nullptr) optsChanged(opts);
        repaint();
    }

    void updateResetVisibility()
    {
        const bool nonDefault = ! opts.hideEmpty || opts.hideDuplicates || ! opts.mergeStereoPairs
                             || ! opts.showLoops || ! opts.showOneShots;
        resetBtn.setVisible(nonDefault);
    }

    void paint(juce::Graphics& g) override
    {
        g.setFont(fonts::font(10.0f, fonts::Weight::semiBold).withExtraKerningFactor(0.10f));
        g.setColour(theme::muted);
        g.drawText("SHOW", 12, 8, getWidth() - 78, 22, juce::Justification::centredLeft);

        g.setColour(theme::line.withAlpha(0.7f));
        g.drawHorizontalLine(checkTop - 2, 8.0f, (float) getWidth() - 8.0f);

        static const char* checkLabels[checkCount] = {
            "Hide empty",
            "Hide duplicates",
            "Merge stereo pairs",
            "Show loops",
            "Show one-shots"
        };

        for (int i = 0; i < checkCount; ++i)
        {
            const int y = checkTop + i * checkRowH;
            const auto row = juce::Rectangle<int>(6, y + 1, getWidth() - 12, checkRowH - 2).toFloat();
            const bool isOn = optionValue(i);
            if (i == hoveredCheck)
            {
                g.setColour(theme::hover.withAlpha(0.7f));
                g.fillRoundedRectangle(row, 6.0f);
            }

            const auto box = juce::Rectangle<float>(row.getX() + 8.0f, row.getCentreY() - 7.0f, 14.0f, 14.0f);
            g.setColour(isOn ? theme::accent : theme::table);
            g.fillRoundedRectangle(box, 3.5f);
            g.setColour(isOn ? theme::accent : theme::line.brighter(theme::isDark ? 0.25f : -0.10f));
            g.drawRoundedRectangle(box.reduced(0.5f), 3.5f, 1.0f);
            if (isOn)
            {
                juce::Path tick;
                tick.startNewSubPath(box.getX() + 3.2f, box.getCentreY() + 0.2f);
                tick.lineTo(box.getX() + 6.0f, box.getBottom() - 3.6f);
                tick.lineTo(box.getRight() - 3.0f, box.getY() + 3.8f);
                g.setColour(theme::isDark ? juce::Colour(0xff111318) : juce::Colours::white);
                g.strokePath(tick, juce::PathStrokeType(1.75f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            }

            g.setFont(fonts::font(11.5f, isOn ? fonts::Weight::medium : fonts::Weight::regular));
            g.setColour(isOn ? theme::text : theme::text.withAlpha(0.82f));
            g.drawText(checkLabels[i], row.withTrimmedLeft(30.0f).withTrimmedRight(8.0f),
                       juce::Justification::centredLeft, true);
        }
    }

    void resized() override
    {
        resetBtn.setBounds(getWidth() - 62, 8, 50, 22);
    }

    void mouseMove(const juce::MouseEvent& e) override
    {
        const int nextCheck = checkAt(e.y);
        if (nextCheck != hoveredCheck)
        {
            hoveredCheck = nextCheck;
            repaint();
        }
    }

    void mouseExit(const juce::MouseEvent&) override
    {
        if (hoveredCheck != -1)
        {
            hoveredCheck = -1;
            repaint();
        }
    }

    void mouseDown(const juce::MouseEvent& e) override
    {
        const int ck = checkAt(e.y);
        if (ck >= 0)
            toggleOption(ck);
    }

private:
    static constexpr int checkCount = 5;
    static constexpr int checkTop = 36;
    static constexpr int checkRowH = 26;

    int checkAt(int y) const
    {
        if (y < checkTop || y >= checkTop + checkCount * checkRowH) return -1;
        return (y - checkTop) / checkRowH;
    }

    PlayBrowserPanel::FilterOptions opts;
    std::function<void(const PlayBrowserPanel::FilterOptions&)> optsChanged;
    juce::TextButton resetBtn;
    int hoveredCheck = -1;
};

} // namespace

PlayBrowserPanel::SectionList::SectionList(const juce::String& headerTitle) : title(headerTitle)
{
    setRepaintsOnMouseActivity(true);
}

void PlayBrowserPanel::SectionList::setCollapsible(bool canCollapse) noexcept
{
    if (collapsible != canCollapse)
    {
        collapsible = canCollapse;
        repaint();
    }
}

void PlayBrowserPanel::SectionList::setCollapsed(bool isCollapsed) noexcept
{
    if (collapsed != isCollapsed)
    {
        collapsed = isCollapsed;
        hovered = -1;
        scrollbarHovered = false;
        draggingScrollbar = false;
        repaint();
    }
}

PlayBrowserPanel::PlaySearchField::PlaySearchField()
{
    setBorder(juce::BorderSize<int>(0, magnifierWidth, 0, 24));
    setIndents(2, 0);
}

void PlayBrowserPanel::PlaySearchField::hideSyntaxHelp()
{
    stopTimer();
    hoverWaiting = false;
    if (! syntaxHelpVisible) return;
    syntaxHelpVisible = false;
    if (onSyntaxHelpHide != nullptr) onSyntaxHelpHide();
}

void PlayBrowserPanel::PlaySearchField::paintOverChildren(juce::Graphics& g)
{
    juce::TextEditor::paintOverChildren(g);
    g.setColour(theme::muted);
    drawActionIcon(g, ActionIcon::search,
                   juce::Rectangle<float>(7.0f, (float) getHeight() * 0.5f - 6.5f, 13.0f, 13.0f),
                   1.4f);
}

void PlayBrowserPanel::PlaySearchField::mouseDown(const juce::MouseEvent& event)
{
    juce::TextEditor::mouseDown(event);
    hideSyntaxHelp();
}

void PlayBrowserPanel::PlaySearchField::mouseMove(const juce::MouseEvent& event)
{
    juce::TextEditor::mouseMove(event);
    if (event.x >= 0 && event.x < magnifierWidth)
    {
        if (! hoverWaiting && ! syntaxHelpVisible)
        {
            hoverWaiting = true;
            startTimer(syntaxHelpDelayMs);
        }
    }
    else
    {
        if (hoverWaiting)
        {
            stopTimer();
            hoverWaiting = false;
        }
        hideSyntaxHelp();
    }
}

void PlayBrowserPanel::PlaySearchField::mouseExit(const juce::MouseEvent& event)
{
    juce::TextEditor::mouseExit(event);
    hideSyntaxHelp();
}

bool PlayBrowserPanel::PlaySearchField::keyPressed(const juce::KeyPress& key)
{
    if (key == juce::KeyPress::F1Key && onSyntaxHelp != nullptr)
    {
        if (! syntaxHelpVisible) onSyntaxHelp();
        return true;
    }
    if (key == juce::KeyPress::escapeKey) hideSyntaxHelp();
    return juce::TextEditor::keyPressed(key);
}

void PlayBrowserPanel::PlaySearchField::timerCallback()
{
    stopTimer();
    hoverWaiting = false;
    if (syntaxHelpVisible || onSyntaxHelp == nullptr) return;
    onSyntaxHelp();
}

void PlayBrowserPanel::SectionList::setRows(std::vector<ListRow> nextRows, int selectedIndex, bool preserveScroll)
{
    rows = std::move(nextRows);
    selected = (selectedIndex >= 0 && selectedIndex < (int) rows.size()) ? selectedIndex : -1;
    hovered = -1;
    const int maxScroll = juce::jmax(0, (int) rows.size() * rowH - juce::jmax(0, getHeight() - headerH));
    scrollY = preserveScroll ? juce::jlimit(0, maxScroll, scrollY) : 0;
    repaint();
}

void PlayBrowserPanel::SectionList::setSelectedIndex(int idx)
{
    selected = (idx >= 0 && idx < (int) rows.size()) ? idx : -1;
    ensureVisible(selected);
    repaint();
}

const PlayBrowserPanel::ListRow* PlayBrowserPanel::SectionList::row(int idx) const
{
    return (idx >= 0 && idx < (int) rows.size()) ? &rows[(size_t) idx] : nullptr;
}

void PlayBrowserPanel::SectionList::ensureVisible(int idx)
{
    if (idx < 0 || idx >= (int) rows.size()) return;
    const int viewH = juce::jmax(rowH, getHeight() - headerH);
    const int top = idx * rowH;
    const int bot = top + rowH;
    if (top < scrollY) scrollY = top;
    else if (bot > scrollY + viewH) scrollY = bot - viewH;
}

int PlayBrowserPanel::SectionList::maxScrollY() const noexcept
{
    return juce::jmax(0, (int) rows.size() * rowH - juce::jmax(0, getHeight() - headerH));
}

bool PlayBrowserPanel::SectionList::hasScrollbar() const noexcept
{
    return (int) rows.size() * rowH > juce::jmax(0, getHeight() - headerH) && getHeight() - headerH > 16;
}

juce::Rectangle<int> PlayBrowserPanel::SectionList::scrollbarLaneRect() const noexcept
{
    return { getWidth() - scrollbarLaneW - 1, headerH, scrollbarLaneW, juce::jmax(0, getHeight() - headerH - 1) };
}

juce::Rectangle<float> PlayBrowserPanel::SectionList::scrollbarThumbRect() const noexcept
{
    const auto lane = scrollbarLaneRect().toFloat();
    const int contentH = (int) rows.size() * rowH;
    const float viewH = lane.getHeight();
    if (contentH <= (int) viewH || viewH < 16.0f) return {};
    const float thumbH = juce::jlimit(26.0f, viewH, viewH * (viewH / (float) contentH));
    const float maxScroll = (float) juce::jmax(1, contentH - (int) viewH);
    const float travel = juce::jmax(0.0f, viewH - thumbH);
    const float thumbY = lane.getY() + ((float) scrollY / maxScroll) * travel;
    return { lane.getCentreX() - 4.0f, thumbY + 1.0f, 8.0f, juce::jmax(24.0f, thumbH - 2.0f) };
}

void PlayBrowserPanel::SectionList::resized()
{
    scrollY = juce::jlimit(0, maxScrollY(), scrollY);
}

int PlayBrowserPanel::SectionList::rowAt(int y) const
{
    if (y < headerH) return -1;
    const int idx = (y - headerH + scrollY) / rowH;
    return (idx >= 0 && idx < (int) rows.size()) ? idx : -1;
}

void PlayBrowserPanel::SectionList::setHeaderCountText(const juce::String& text)
{
    if (headerCountOverride != text)
    {
        headerCountOverride = text;
        repaint();
    }
}

void PlayBrowserPanel::SectionList::paint(juce::Graphics& g)
{
    const auto outer = getLocalBounds().toFloat();
    g.setColour(theme::panel);
    g.fillRoundedRectangle(outer, studio::panelRadius);

    int titleX = 12;
    if (collapsible)
    {
        const float cx = 12.0f;
        const float cy = (float) headerH * 0.5f;
        juce::Path chev;
        if (collapsed)
        {
            chev.startNewSubPath(cx - 2.0f, cy - 3.5f);
            chev.lineTo(cx + 2.0f, cy);
            chev.lineTo(cx - 2.0f, cy + 3.5f);
        }
        else
        {
            chev.startNewSubPath(cx - 3.5f, cy - 2.0f);
            chev.lineTo(cx, cy + 2.0f);
            chev.lineTo(cx + 3.5f, cy - 2.0f);
        }
        g.setColour(chevronHovered ? theme::accent : theme::muted.withAlpha(0.85f));
        g.strokePath(chev, juce::PathStrokeType(1.35f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        titleX = 22;
    }

    const auto countText = headerCountOverride.isNotEmpty() ? headerCountOverride : juce::String((int) rows.size());
    int titleRightPad = 44;
    if (onHeaderCountClick != nullptr)
    {
        const auto countFont = fonts::font(9.5f, fonts::Weight::semiBold);
        const float txtW = juce::GlyphArrangement::getStringWidth(countFont, countText);
        const int pillW = juce::jlimit(36, 98, juce::roundToInt(txtW) + 20);
        headerCountRect = { getWidth() - pillW - 8, (headerH - 18) / 2, pillW, 18 };
        const auto pill = headerCountRect.toFloat();
        g.setColour(headerCountHovered ? theme::hover : theme::raised);
        g.fillRoundedRectangle(pill, 4.5f);
        g.setColour(headerCountHovered ? theme::accent : theme::line.withAlpha(0.85f));
        g.drawRoundedRectangle(pill.reduced(0.5f), 4.5f, headerCountHovered ? 1.0f : 0.8f);

        g.setFont(countFont);
        g.setColour(headerCountHovered ? theme::text : theme::muted.brighter(0.25f));
        g.drawText(countText, pill.withTrimmedLeft(5.0f).withTrimmedRight(13.0f),
                   juce::Justification::centred, false);

        const float cx = pill.getRight() - 7.5f;
        const float cy = pill.getCentreY();
        juce::Path chev;
        chev.startNewSubPath(cx - 2.6f, cy - 1.3f);
        chev.lineTo(cx, cy + 1.5f);
        chev.lineTo(cx + 2.6f, cy - 1.3f);
        g.setColour(headerCountHovered ? theme::accent : theme::muted);
        g.strokePath(chev, juce::PathStrokeType(1.2f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        titleRightPad = getWidth() - headerCountRect.getX() + 4;
    }
    else
    {
        headerCountRect = {};
        g.setFont(fonts::font(10.0f, fonts::Weight::medium));
        g.setColour(theme::muted.withAlpha(0.75f));
        g.drawText(countText, getWidth() - 48, 0, 36, headerH,
                   juce::Justification::centredRight, false);
    }

    g.setFont(fonts::font(10.0f, fonts::Weight::semiBold).withExtraKerningFactor(0.10f));
    g.setColour(theme::muted);
    g.drawText(title.toUpperCase(), titleX, 0, juce::jmax(10, getWidth() - titleX - titleRightPad), headerH,
               juce::Justification::centredLeft, false);

    if (collapsed)
    {
        g.setColour(theme::line);
        g.drawRoundedRectangle(outer.reduced(0.5f), studio::panelRadius, 1.0f);
        return;
    }

    g.setColour(theme::line.withAlpha(0.7f));
    g.drawHorizontalLine(headerH - 1, 1.0f, outer.getRight() - 1.0f);

    const bool showBar = hasScrollbar();
    const int bodyW = getWidth() - 2;
    const int bodyH = juce::jmax(0, getHeight() - headerH - 2);
    const int listW = bodyW - (showBar ? scrollbarLaneW : 0);

    g.saveState();
    g.reduceClipRegion(1, headerH, bodyW, bodyH);
    g.setColour(theme::table);
    g.fillRect(1, headerH, bodyW, bodyH);

    if (rows.empty())
    {
        g.setFont(fonts::font(11.5f));
        g.setColour(theme::muted.withAlpha(0.7f));
        g.drawText("Empty", 12, headerH, getWidth() - 24, juce::jmax(20, bodyH),
                   juce::Justification::centred, false);
        g.restoreState();
        g.setColour(theme::line);
        g.drawRoundedRectangle(outer.reduced(0.5f), studio::panelRadius, 1.0f);
        return;
    }

    for (int i = 0; i < (int) rows.size(); ++i)
    {
        const int y = headerH + i * rowH - scrollY;
        if (y + rowH < headerH || y > getHeight()) continue;

        // Alternating Sonicator zebra stripes matching FileListPanel (theme::table / theme::rowAlternate)
        g.setColour((i & 1) ? theme::rowAlternate : theme::table);
        g.fillRect(1, y, listW, rowH);

        const auto rect = juce::Rectangle<int>(4, y + 1, juce::jmax(10, listW - 6), rowH - 2).toFloat();
        const bool isSel = (i == selected);
        const bool isHov = (i == hovered);
        if (isSel)
        {
            g.setColour(theme::selection);
            g.fillRoundedRectangle(rect, 5.0f);
        }
        else if (isHov)
        {
            g.setColour(theme::hover.withAlpha(0.72f));
            g.fillRoundedRectangle(rect, 5.0f);
        }

        const auto& r = rows[(size_t) i];
        const float indent = (float) r.depth * 14.0f;
        const float chevronSpace = (r.hasChildren || r.depth > 0) ? 16.0f : 0.0f;
        if (r.hasChildren)
        {
            const float cx = rect.getX() + indent + 8.0f;
            const float cy = rect.getCentreY();
            juce::Path chev;
            if (r.expanded)
            {
                chev.startNewSubPath(cx - 3.5f, cy - 2.0f);
                chev.lineTo(cx, cy + 2.0f);
                chev.lineTo(cx + 3.5f, cy - 2.0f);
            }
            else
            {
                chev.startNewSubPath(cx - 2.0f, cy - 3.5f);
                chev.lineTo(cx + 2.0f, cy);
                chev.lineTo(cx - 2.0f, cy + 3.5f);
            }
            g.setColour(isSel ? theme::accent : theme::muted);
            g.strokePath(chev, juce::PathStrokeType(1.4f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }

        const float badgeW = r.badge.isNotEmpty() ? 42.0f : 0.0f;
        g.setFont(fonts::font(11.5f, isSel ? fonts::Weight::semiBold : fonts::Weight::regular));
        g.setColour(isSel ? theme::text : theme::text.withAlpha(0.88f));
        if (r.sampleId > 0)
            g.drawText(juce::String::charToString(r.starred ? 0x2605 : 0x2606),
                       rect.withWidth(23), juce::Justification::centred, false);
        g.drawText(r.title,
                   rect.withTrimmedLeft((r.sampleId > 0 ? 25.0f : 6.0f) + indent + chevronSpace).withTrimmedRight(badgeW + 6.0f),
                   juce::Justification::centredLeft, true);

        if (badgeW > 0.0f)
        {
            g.setFont(fonts::font(10.0f, fonts::Weight::medium));
            g.setColour(isSel ? theme::accent : theme::muted);
            g.drawText(r.badge, rect.withTrimmedLeft(rect.getWidth() - badgeW - 4.0f).withTrimmedRight(5.0f),
                       juce::Justification::centredRight, false);
        }
    }

    // Working 12px interactive scrollbar matching SonicatorLookAndFeel::drawScrollbar
    if (showBar)
    {
        const auto lane = scrollbarLaneRect().toFloat();
        g.setColour(theme::panel.withAlpha(0.65f));
        g.fillRect(lane);
        g.setColour(theme::line.withAlpha(0.45f));
        g.drawVerticalLine(juce::roundToInt(lane.getX()), lane.getY(), lane.getBottom());

        const auto thumb = scrollbarThumbRect();
        const auto thumbCol = draggingScrollbar ? theme::accent
                            : (scrollbarHovered ? theme::muted.withAlpha(0.88f)
                                                : theme::muted.withAlpha(0.52f));
        g.setColour(thumbCol);
        g.fillRoundedRectangle(thumb, 4.0f);
    }
    g.restoreState();

    g.setColour(theme::line);
    g.drawRoundedRectangle(outer.reduced(0.5f), studio::panelRadius, 1.0f);
}

void PlayBrowserPanel::SectionList::mouseDown(const juce::MouseEvent& e)
{
    if (onHeaderCountClick != nullptr && headerCountRect.contains(e.getPosition()))
    {
        onHeaderCountClick(localAreaToGlobal(headerCountRect));
        return;
    }
    if (collapsible && e.y >= 0 && e.y < headerH && e.x >= 0 && e.x < 26)
    {
        if (e.getNumberOfClicks() == 1 && onToggleCollapsed != nullptr)
            onToggleCollapsed();
        return;
    }
    if (collapsed) return;
    if (hasScrollbar() && scrollbarLaneRect().contains(e.getPosition()))
    {
        const auto thumb = scrollbarThumbRect();
        if (! thumb.contains(e.position))
        {
            const auto lane = scrollbarLaneRect().toFloat();
            const float travel = juce::jmax(1.0f, lane.getHeight() - thumb.getHeight());
            const float frac = std::clamp((e.position.y - lane.getY() - thumb.getHeight() * 0.5f) / travel, 0.0f, 1.0f);
            scrollY = juce::jlimit(0, maxScrollY(), juce::roundToInt(frac * (float) maxScrollY()));
        }
        draggingScrollbar = true;
        scrollDragStartY = e.y;
        scrollDragStartVal = scrollY;
        repaint();
        return;
    }

    const int idx = rowAt(e.y);
    if (idx < 0) return;
    const auto& r = rows[(size_t) idx];
    if (r.sampleId > 0 && e.x >= 2 && e.x < 26 && onStar && e.mods.isLeftButtonDown())
    {
        if (e.getNumberOfClicks() == 1) onStar(r.sampleId, !r.starred);
        return;
    }
    if (r.hasChildren && onToggleExpand != nullptr)
    {
        const float chevStart = 4.0f + (float) r.depth * 14.0f;
        if ((float) e.x >= chevStart - 2.0f && (float) e.x <= chevStart + 18.0f)
        {
            onToggleExpand(idx);
            return;
        }
    }
    selected = idx;
    repaint();
    if (onPick != nullptr) onPick(idx);
}

void PlayBrowserPanel::SectionList::mouseDrag(const juce::MouseEvent& e)
{
    if (! draggingScrollbar) return;
    const auto lane = scrollbarLaneRect().toFloat();
    const auto thumb = scrollbarThumbRect();
    const float travel = juce::jmax(1.0f, lane.getHeight() - thumb.getHeight());
    const int maxS = maxScrollY();
    const int dy = e.y - scrollDragStartY;
    scrollY = juce::jlimit(0, maxS, scrollDragStartVal + juce::roundToInt(((float) dy / travel) * (float) maxS));
    repaint();
}

void PlayBrowserPanel::SectionList::mouseUp(const juce::MouseEvent&)
{
    if (draggingScrollbar)
    {
        draggingScrollbar = false;
        repaint();
    }
}

void PlayBrowserPanel::SectionList::mouseDoubleClick(const juce::MouseEvent& e)
{
    if (collapsible && e.y >= 0 && e.y < headerH)
    {
        if (e.x >= 26 && onToggleCollapsed != nullptr)
            onToggleCollapsed();
        return;
    }
    if (collapsed) return;
    if (hasScrollbar() && scrollbarLaneRect().contains(e.getPosition())) return;
    const int idx = rowAt(e.y);
    if (idx < 0) return;
    if (rows[(size_t) idx].hasChildren && onToggleExpand != nullptr)
        onToggleExpand(idx);
}

void PlayBrowserPanel::SectionList::mouseMove(const juce::MouseEvent& e)
{
    const bool overChev = collapsible && e.y >= 0 && e.y < headerH && e.x >= 0 && e.x < 26;
    const bool overCount = onHeaderCountClick != nullptr && headerCountRect.contains(e.getPosition());
    const bool overBar = ! collapsed && hasScrollbar() && scrollbarLaneRect().contains(e.getPosition());
    const int idx = (collapsed || overBar || overCount) ? -1 : rowAt(e.y);
    if (overChev != chevronHovered || overCount != headerCountHovered)
    {
        chevronHovered = overChev;
        headerCountHovered = overCount;
        setMouseCursor((chevronHovered || headerCountHovered)
                           ? juce::MouseCursor::PointingHandCursor
                           : juce::MouseCursor::NormalCursor);
        repaint();
    }
    if (idx != hovered || overBar != scrollbarHovered)
    {
        hovered = idx;
        scrollbarHovered = overBar;
        repaint();
    }
}

void PlayBrowserPanel::SectionList::mouseExit(const juce::MouseEvent&)
{
    if (hovered != -1 || scrollbarHovered || chevronHovered || headerCountHovered)
    {
        hovered = -1;
        scrollbarHovered = false;
        if (chevronHovered || headerCountHovered)
        {
            chevronHovered = false;
            headerCountHovered = false;
            setMouseCursor(juce::MouseCursor::NormalCursor);
        }
        repaint();
    }
}

void PlayBrowserPanel::SectionList::mouseWheelMove(const juce::MouseEvent&, const juce::MouseWheelDetails& wheel)
{
    if (collapsed) return;
    const int maxScroll = maxScrollY();
    scrollY = juce::jlimit(0, maxScroll, scrollY - juce::roundToInt(wheel.deltaY * 72.0f));
    repaint();
}

PlayBrowserPanel::PlayBrowserPanel(const juce::File& databaseFile, const juce::File& settingsFile)
    : dbFile(databaseFile), settingsPath(settingsFile)
{
    setWantsKeyboardFocus(true);
    setRepaintsOnMouseActivity(true);
    settings = SettingsStore(settingsPath).load();

    searchField.setTextToShowWhenEmpty("Search samples...", theme::muted);
    searchField.setFont(fonts::font(12.0f));
    searchField.setJustification(juce::Justification::centredLeft);
    searchField.setEscapeAndReturnKeysConsumed(false);
    searchField.setTooltip("Search syntax: \"phrase\", -exclude, a|b, type:, tag:, genre:, key:, note:, category:, bpm:, dur:, star:yes (hover icon or F1)");
    searchField.onSyntaxHelp = [this]
    {
        if (onShowSearchSyntaxHelp != nullptr) onShowSearchSyntaxHelp();
    };
    searchField.onSyntaxHelpHide = [this]
    {
        if (onHideSearchSyntaxHelp != nullptr) onHideSearchSyntaxHelp();
    };
    searchField.onTextChange = [this]
    {
        searchField.hideSyntaxHelp();
        updateSearchClearVisibility();
        if (onFilterChanged != nullptr) onFilterChanged();
        runQuery();
    };
    addAndMakeVisible(searchField);

    searchClearBtn.setButtonText(juce::String::charToString(0x00d7));
    searchClearBtn.setTooltip("Clear search filter");
    searchClearBtn.setWantsKeyboardFocus(false);
    searchClearBtn.setMouseClickGrabsKeyboardFocus(false);
    searchClearBtn.setColour(juce::TextButton::buttonColourId, juce::Colours::transparentBlack);
    searchClearBtn.setColour(juce::TextButton::buttonOnColourId, juce::Colours::transparentBlack);
    searchClearBtn.setColour(juce::TextButton::textColourOffId, theme::muted);
    searchClearBtn.setColour(juce::TextButton::textColourOnId, theme::text);
    searchClearBtn.setMouseCursor(juce::MouseCursor::PointingHandCursor);
    searchClearBtn.onClick = [this]
    {
        if (searchField.isEmpty()) return;
        searchField.clear();
        updateSearchClearVisibility();
        if (onFilterChanged != nullptr) onFilterChanged();
        runQuery();
    };
    searchClearBtn.setVisible(false);
    addAndMakeVisible(searchClearBtn);

    starFilterBtn.setButtonText(juce::String::fromUTF8("\xe2\x98\x85"));
    starFilterBtn.setTooltip("Show only starred samples");
    starFilterBtn.setClickingTogglesState(true);
    starFilterBtn.setWantsKeyboardFocus(false);
    starFilterBtn.setMouseClickGrabsKeyboardFocus(false);
    starFilterBtn.getProperties().set(studio::properties::chip, 2);
    studio::setCompactChip(starFilterBtn, true);
    starFilterBtn.onClick = [this]
    {
        starredOnly = starFilterBtn.getToggleState();
        if (onFilterChanged != nullptr) onFilterChanged();
        runQuery();
    };
    addAndMakeVisible(starFilterBtn);

    for (auto* b : { &tagsFilterBtn, &typeFilterBtn, &showFilterBtn })
    {
        b->getProperties().set(studio::properties::chip, 2);
        studio::setCompactChip(*b, true);
        b->setWantsKeyboardFocus(false);
        b->setMouseClickGrabsKeyboardFocus(false);
        addAndMakeVisible(*b);
    }
    tagsFilterBtn.setButtonText("Tags");
    tagsFilterBtn.setTooltip("Filter by tags (right-click to clear)");
    tagsFilterBtn.onClick = [this] { openTagsPopover(); };
    tagsFilterBtn.onRightClick = [this]
    {
        if (selectedTagIds.empty()) return;
        selectedTagIds.clear();
        updateFilterChips();
        if (onFilterChanged != nullptr) onFilterChanged();
        runQuery();
    };
    typeFilterBtn.setButtonText("Type");
    typeFilterBtn.setTooltip("Filter by sample type (right-click to clear)");
    typeFilterBtn.onClick = [this] { openTypePopover(); };
    typeFilterBtn.onRightClick = [this]
    {
        if (selectedType.isEmpty()) return;
        selectedType.clear();
        updateFilterChips();
        if (onFilterChanged != nullptr) onFilterChanged();
        runQuery();
    };
    showFilterBtn.setButtonText("Show");
    showFilterBtn.setTooltip("Library visibility filters: hide empty, hide duplicates, merge stereo pairs, loops/one-shots (right-click resets)");
    showFilterBtn.onClick = [this] { openShowPopover(); };
    showFilterBtn.onRightClick = [this]
    {
        filterOpts = {};
        updateFilterChips();
        if (onFilterOptionsChanged != nullptr) onFilterOptionsChanged(filterOpts);
        runQuery();
    };

    librariesList.onPick = [this](int idx)
    {
        if (const auto* r = librariesList.row(idx))
        {
            activeFolder = r->path;
            activeFromFavorites = false;
            favoritesList.setSelectedIndex(-1);
            if (onFilterChanged != nullptr) onFilterChanged();
            runQuery();
        }
    };
    librariesList.onToggleExpand = [this](int idx)
    {
        if (const auto* r = librariesList.row(idx); r != nullptr && r->path.isNotEmpty())
            toggleFolderExpanded(r->path);
    };
    favoritesList.onPick = [this](int idx)
    {
        if (const auto* r = favoritesList.row(idx))
        {
            activeFromFavorites = true;
            if (r->path == "__starred__")
            {
                activeFolder.clear();
                starredOnly = true;
                starFilterBtn.setToggleState(true, juce::dontSendNotification);
            }
            else
            {
                activeFolder = r->path;
                starredOnly = false;
                starFilterBtn.setToggleState(false, juce::dontSendNotification);
            }
            librariesList.setSelectedIndex(-1);
            if (onFilterChanged != nullptr) onFilterChanged();
            runQuery();
        }
    };
    favoritesList.onToggleExpand = [this](int idx)
    {
        if (const auto* r = favoritesList.row(idx); r != nullptr && r->path.isNotEmpty() && r->path != "__starred__")
            toggleFavoriteFolderExpanded(r->path);
    };
    filesList.onHeaderCountClick = [this](juce::Rectangle<int> anchor)
    {
        openFileLimitPopoverAt(anchor);
    };
    filesList.onStar = [this](int64_t id, bool starred)
    {
        if (!onSetStarred) return;
        auto safe = juce::Component::SafePointer<PlayBrowserPanel>(this);
        onSetStarred(id, starred, [safe](juce::String error)
        {
            if (!safe) return;
            if (error.isEmpty()) safe->runQuery();
            else { safe->statusText = "Could not change favorite: " + error; safe->filesList.setTooltip(safe->statusText); }
        });
    };
    filesList.onPick = [this](int idx)
    {
        if (const auto* r = filesList.row(idx); r != nullptr && r->path.isNotEmpty())
        {
            selectedFilePath = r->path;
            if (onSampleSelected != nullptr) onSampleSelected(juce::File(r->path));
        }
    };

    librariesList.setCollapsible(true);
    librariesList.onToggleCollapsed = [this]
    {
        librariesList.setCollapsed(! librariesList.isCollapsed());
        resized();
        repaint();
        if (onLayoutChanged != nullptr)
            onLayoutChanged(libFraction, favFraction, librariesList.isCollapsed(), favoritesList.isCollapsed());
    };
    favoritesList.setCollapsible(true);
    favoritesList.onToggleCollapsed = [this]
    {
        favoritesList.setCollapsed(! favoritesList.isCollapsed());
        resized();
        repaint();
        if (onLayoutChanged != nullptr)
            onLayoutChanged(libFraction, favFraction, librariesList.isCollapsed(), favoritesList.isCollapsed());
    };
    addAndMakeVisible(librariesList);
    addAndMakeVisible(favoritesList);
    addAndMakeVisible(filesList);

    openReadOnlyCatalog();
    refreshCatalog();
    updateFilterChips();
    updateFilesHeaderCount();
}

PlayBrowserPanel::~PlayBrowserPanel()
{
    stopTimer();
    folderRunner.reset();
    queryRunner.reset();
    repo.reset();
    db.reset();
}

void PlayBrowserPanel::openReadOnlyCatalog()
{
    cachedTypes = standardSampleTypeNames();
    if (! dbFile.existsAsFile())
    {
        statusText = juce::String::fromUTF8("Catalog missing \xe2\x80\x94 open Sonicator to index folders");
        return;
    }
    const auto compat = inspectCatalog(dbFile);
    if (! compat.readable())
    {
        statusText = compat.message;
        return;
    }
    try
    {
        db = std::make_unique<Database>(dbFile, Database::AccessMode::readOnly);
        repo = std::make_unique<SampleRepository>(*db);
        repo->requireCompatibleSchema();
        cachedTags = repo->tags();
        for (const auto& t : repo->customTypes()) cachedTypes.addIfNotAlreadyThere(t);
        hasUcsColumns = false;
        folderRunner = std::make_unique<FolderIndexRunner>(dbFile);
        queryRunner = std::make_unique<LibraryQueryRunner>(dbFile);
        startTimer(1000);
        statusText = "Catalog ready";
    }
    catch (const std::exception& e)
    {
        repo.reset();
        db.reset();
        statusText = juce::String::fromUTF8(e.what());
    }
    showFilterBtn.setEnabled(true);
}

void PlayBrowserPanel::timerCallback()
{
    if (!queryRunner || !isShowing()) return;
    const auto version = queryRunner->dataVersion();
    if (version < 0 || version == observedVersion) return;
    const bool hadVersion = observedVersion >= 0;
    observedVersion = version;
    if (hadVersion) runQuery();
}

void PlayBrowserPanel::refreshCatalog()
{
    settings = SettingsStore(settingsPath).load();
    rebuildFavoriteRows(true);

    if (repo == nullptr || folderRunner == nullptr)
    {
        librariesList.setRows({ { "All samples", "", "", false } }, 0);
        return;
    }

    FolderIndexRequest req;
    req.roots = repo->roots();
    req.ignored = repo->ignoredPaths();
    req.showAllSamples = true;
    folderRunner->request(std::move(req), [this, safe = juce::Component::SafePointer<PlayBrowserPanel>(this)](FolderIndex idx)
    {
        if (!safe) return;
        applyFolderIndex(idx);
    });
    runQuery();
}

void PlayBrowserPanel::applyFolderIndex(const FolderIndex& idx)
{
    cachedFolderIndex = idx;
    if (activeFolder.isNotEmpty())
        expandAncestorsOf(activeFolder);
    rebuildLibraryRows(true);
    rebuildFavoriteRows(true);
}

const std::set<juce::String>* PlayBrowserPanel::findFolderChildren(const juce::String& path) const
{
    const auto norm = pathrelocation::toNative(pathrelocation::trimTrailingSeparators(path));
    if (auto it = cachedFolderIndex.children.find(norm); it != cachedFolderIndex.children.end())
        return &it->second;
    for (const auto& [k, v] : cachedFolderIndex.children)
        if (k.equalsIgnoreCase(norm))
            return &v;
    return nullptr;
}

void PlayBrowserPanel::expandAncestorsOf(const juce::String& path)
{
    if (path.isEmpty()) return;
    juce::File f(path);
    for (int guard = 0; guard < 16; ++guard)
    {
        const auto parent = f.getParentDirectory();
        if (parent == f || parent.getFullPathName().isEmpty()) break;
        const auto pPath = pathrelocation::toNative(pathrelocation::trimTrailingSeparators(parent.getFullPathName()));
        if (findFolderChildren(pPath) != nullptr)
            expandedFolders.insert(pPath);
        f = parent;
    }
}

void PlayBrowserPanel::appendFolderRows(std::vector<ListRow>& rows, const juce::String& path, int depth, int& sel,
                                        const std::set<juce::String>& expandedSet, bool trackSelection)
{
    if (depth > 12) return;
    const auto norm = pathrelocation::toNative(pathrelocation::trimTrailingSeparators(path));
    const auto alias = settings.folderAliases.getValue(path, settings.folderAliases.getValue(norm, {}));
    const auto label = (depth == 0 && alias.isNotEmpty()) ? alias : juce::File(norm).getFileName();
    const auto* kids = findFolderChildren(norm);
    const bool hasKids = (kids != nullptr && ! kids->empty());
    const bool exp = hasKids && (expandedSet.count(norm) > 0);
    if (trackSelection && (norm == activeFolder || path == activeFolder))
        sel = (int) rows.size();
    rows.push_back({ label.isNotEmpty() ? label : norm, "", norm, false, depth, hasKids, exp });
    if (exp)
    {
        for (const auto& sub : *kids)
            appendFolderRows(rows, sub, depth + 1, sel, expandedSet, trackSelection);
    }
}

void PlayBrowserPanel::rebuildLibraryRows(bool preserveScroll)
{
    std::vector<ListRow> rows;
    rows.push_back({ "All samples", "", "", false, 0, false, false });
    int sel = (! activeFromFavorites && activeFolder.isEmpty()) ? 0 : -1;
    for (const auto& root : cachedFolderIndex.roots)
        appendFolderRows(rows, root, 0, sel, expandedFolders, ! activeFromFavorites);
    librariesList.setRows(std::move(rows), sel, preserveScroll);
}

void PlayBrowserPanel::rebuildFavoriteRows(bool preserveScroll)
{
    std::vector<ListRow> favRows;
    int sel = (activeFromFavorites && starredOnly) ? 0 : -1;
    favRows.push_back({ "Starred samples", juce::String::fromUTF8("\xe2\x98\x85"), "__starred__", false, 0, false, false });
    for (const auto& folder : settings.favoriteFolders)
        appendFolderRows(favRows, folder, 0, sel, expandedFavoriteFolders, activeFromFavorites && ! starredOnly);
    favoritesList.setRows(std::move(favRows), sel, preserveScroll);
}

bool PlayBrowserPanel::toggleFolderExpanded(const juce::String& folderPath)
{
    if (folderPath.isEmpty()) return false;
    const auto norm = pathrelocation::toNative(pathrelocation::trimTrailingSeparators(folderPath));
    const auto* kids = findFolderChildren(norm);
    if (kids == nullptr || kids->empty()) return false;
    if (expandedFolders.count(norm) > 0)
        expandedFolders.erase(norm);
    else
        expandedFolders.insert(norm);
    rebuildLibraryRows(true);
    return true;
}

bool PlayBrowserPanel::toggleFavoriteFolderExpanded(const juce::String& folderPath)
{
    if (folderPath.isEmpty() || folderPath == "__starred__") return false;
    const auto norm = pathrelocation::toNative(pathrelocation::trimTrailingSeparators(folderPath));
    const auto* kids = findFolderChildren(norm);
    if (kids == nullptr || kids->empty()) return false;
    if (expandedFavoriteFolders.count(norm) > 0)
        expandedFavoriteFolders.erase(norm);
    else
        expandedFavoriteFolders.insert(norm);
    rebuildFavoriteRows(true);
    return true;
}

void PlayBrowserPanel::updateFilterChips()
{
    if (selectedTagIds.empty())
    {
        tagsFilterBtn.setButtonText("Tags");
        tagsFilterBtn.setToggleState(false, juce::dontSendNotification);
    }
    else
    {
        tagsFilterBtn.setButtonText("Tags (" + juce::String((int) selectedTagIds.size()) + ")");
        tagsFilterBtn.setToggleState(true, juce::dontSendNotification);
    }

    if (selectedType.isEmpty())
    {
        typeFilterBtn.setButtonText("Type");
        typeFilterBtn.setToggleState(false, juce::dontSendNotification);
    }
    else
    {
        typeFilterBtn.setButtonText(selectedType);
        typeFilterBtn.setToggleState(true, juce::dontSendNotification);
    }

    const bool optsNonDefault = ! filterOpts.hideEmpty || filterOpts.hideDuplicates
                               || ! filterOpts.mergeStereoPairs || ! filterOpts.showLoops
                               || ! filterOpts.showOneShots;
    showFilterBtn.setButtonText("Show");
    showFilterBtn.setToggleState(optsNonDefault, juce::dontSendNotification);
}

void PlayBrowserPanel::openTagsPopover()
{
    if (onShowPopover == nullptr) return;
    auto content = std::make_unique<TagsFilterPopover>(
        cachedTags, selectedTagIds,
        [this](std::vector<int64_t> nextIds)
        {
            selectedTagIds = std::move(nextIds);
            updateFilterChips();
            if (onFilterChanged != nullptr) onFilterChanged();
            runQuery();
        });
    onShowPopover(std::move(content), tagsFilterBtn.getScreenBounds(), 260, 320);
}

void PlayBrowserPanel::openTypePopover()
{
    if (onShowPopover == nullptr) return;
    auto content = std::make_unique<TypeFilterPopover>(
        cachedTypes, selectedType,
        [this](juce::String nextType)
        {
            selectedType = std::move(nextType);
            updateFilterChips();
            if (onFilterChanged != nullptr) onFilterChanged();
            runQuery();
            if (onDismissPopover != nullptr) onDismissPopover();
        });
    onShowPopover(std::move(content), typeFilterBtn.getScreenBounds(), 220, 300);
}

void PlayBrowserPanel::openShowPopover()
{
    if (onShowPopover == nullptr) return;
    auto content = std::make_unique<ShowFilterPopover>(
        filterOpts,
        [this](const FilterOptions& nextOpts)
        {
            filterOpts = nextOpts;
            updateFilterChips();
            if (onFilterOptionsChanged != nullptr) onFilterOptionsChanged(filterOpts);
            runQuery();
        });
    onShowPopover(std::move(content), showFilterBtn.getScreenBounds(), 236, 182);
}

void PlayBrowserPanel::openFileLimitPopover()
{
    openFileLimitPopoverAt(filesList.localAreaToGlobal(filesList.headerCountBounds()));
}

void PlayBrowserPanel::openFileLimitPopoverAt(juce::Rectangle<int> screenAnchor)
{
    if (onShowPopover == nullptr) return;
    auto content = std::make_unique<FileLimitPopover>(
        maxDisplayFiles,
        [this](int nextLimit)
        {
            setFileLimit(nextLimit);
            if (onFileLimitChanged != nullptr) onFileLimitChanged(maxDisplayFiles);
            if (onDismissPopover != nullptr) onDismissPopover();
        });
    onShowPopover(std::move(content), screenAnchor, 148, 170);
}

void PlayBrowserPanel::updateFilesHeaderCount()
{
    const auto limitText = maxDisplayFiles <= 0
        ? juce::String::fromUTF8("\xe2\x88\x9e")
        : juce::String(maxDisplayFiles);
    filesList.setHeaderCountText(juce::String(filesList.rowCount()) + " / " + limitText);
    filesList.setTooltip("Click the file count to change display limit (100 / 500 / 1000 / 5000 / All)");
}

void PlayBrowserPanel::setFileLimit(int limit)
{
    const int sanitised = (limit <= 0) ? 0
        : ((limit == 100 || limit == 500 || limit == 1000 || limit == 5000) ? limit : 500);
    if (maxDisplayFiles == sanitised)
    {
        updateFilesHeaderCount();
        return;
    }
    maxDisplayFiles = sanitised;
    updateFilesHeaderCount();
    runQuery();
}

void PlayBrowserPanel::runQuery()
{
    if (queryRunner == nullptr) return;
    LibraryQueryRequest req;
    req.generation = nextQueryGen++;
    req.filter.text = searchField.getText().trim();
    req.filter.folder = activeFolder;
    req.filter.starredOnly = starredOnly;
    req.filter.includeTags = selectedTagIds;
    if (selectedType.isNotEmpty())
        req.filter.types = { selectedType };
    req.filter.hideEmpty = filterOpts.hideEmpty;
    req.filter.hideDuplicates = filterOpts.hideDuplicates;
    req.filter.mergeStereoPairs = filterOpts.mergeStereoPairs;
    req.filter.showLoops = filterOpts.showLoops;
    req.filter.showOneShots = filterOpts.showOneShots;
    req.filter.sort = LibrarySort::Name;
    req.filter.ascending = true;
    req.includeUcs = false;
    req.includeRowMeta = false;
    req.pageSize = (maxDisplayFiles <= 0) ? -1 : maxDisplayFiles;
    req.pageOffset = 0;

    queryRunner->request(std::move(req), [this, safe = juce::Component::SafePointer<PlayBrowserPanel>(this)](LibraryQueryResult res)
    {
        if (!safe || res.generation + 1 != nextQueryGen) return;
        if (res.error.isNotEmpty())
        {
            statusText = res.error;
            return;
        }
        if (! res.allTags.empty())
            cachedTags = res.allTags;

        std::set<int64_t> hiddenRightIds;
        std::set<int64_t> foldedLeftIds;
        if (filterOpts.mergeStereoPairs)
        {
            struct PairCandidate
            {
                int64_t id = 0;
                int side = 0;
                juce::String baseLower;
                juce::String seqPrefixLower;
                int seqNumber = -1;
                double duration = 0.0;
                bool paired = false;
            };
            std::map<juce::String, std::vector<PairCandidate>> groups;
            for (const auto& s : res.pageSamples)
            {
                if (res.stereoPairs.count(s.id) > 0) continue;
                if (s.numChannels != 1 || s.duration <= 0.0 || s.sampleRate <= 0.0) continue;
                if (s.containerPath.isNotEmpty()) continue;
                const auto parsed = parseStereoName(s.fileName);
                if (parsed.side == 0 || parsed.base.isEmpty()) continue;
                const auto folder = juce::File(s.filePath).getParentDirectory().getFullPathName().toLowerCase();
                const auto ext = s.fileName.fromLastOccurrenceOf(".", true, false).toLowerCase();
                const auto groupKey = folder + "\n" + ext + "\n" + juce::String(juce::roundToInt(s.sampleRate));
                groups[groupKey].push_back({ s.id, parsed.side, parsed.base.toLowerCase(),
                                             parsed.seqPrefix.toLowerCase(), parsed.seqNumber, s.duration, false });
            }
            for (auto& [key, group] : groups)
            {
                if (group.size() < 2) continue;
                // Pass 1: exact same base (O(N log N) via map)
                std::multimap<juce::String, size_t> rightByBase;
                for (size_t j = 0; j < group.size(); ++j)
                    if (group[j].side == 1)
                        rightByBase.emplace(group[j].baseLower, j);
                for (size_t i = 0; i < group.size(); ++i)
                {
                    if (group[i].paired || group[i].side != -1) continue;
                    auto range = rightByBase.equal_range(group[i].baseLower);
                    for (auto it = range.first; it != range.second; ++it)
                    {
                        const size_t j = it->second;
                        if (group[j].paired) continue;
                        if (std::abs(group[i].duration - group[j].duration) >= 0.001) continue;
                        group[i].paired = true;
                        group[j].paired = true;
                        foldedLeftIds.insert(group[i].id);
                        hiddenRightIds.insert(group[j].id);
                        break;
                    }
                }
                // Pass 2: consecutive numbered mono stems (e.g. "80 3312 04L.wav" / "80 3312 05R.wav")
                std::multimap<std::pair<juce::String, int>, size_t> rightBySeq;
                for (size_t j = 0; j < group.size(); ++j)
                    if (! group[j].paired && group[j].side == 1 && group[j].seqNumber >= 0)
                        rightBySeq.emplace(std::make_pair(group[j].seqPrefixLower, group[j].seqNumber), j);
                for (size_t i = 0; i < group.size(); ++i)
                {
                    if (group[i].paired || group[i].side != -1 || group[i].seqNumber < 0) continue;
                    auto range = rightBySeq.equal_range(std::make_pair(group[i].seqPrefixLower, group[i].seqNumber + 1));
                    for (auto it = range.first; it != range.second; ++it)
                    {
                        const size_t j = it->second;
                        if (group[j].paired) continue;
                        if (std::abs(group[i].duration - group[j].duration) >= 0.001) continue;
                        group[i].paired = true;
                        group[j].paired = true;
                        foldedLeftIds.insert(group[i].id);
                        hiddenRightIds.insert(group[j].id);
                        break;
                    }
                }
            }
        }

        std::vector<ListRow> rows;
        rows.reserve(res.pageSamples.size());
        int sel = -1;
        for (size_t i = 0; i < res.pageSamples.size(); ++i)
        {
            const auto& s = res.pageSamples[i];
            if (hiddenRightIds.count(s.id) > 0) continue;
            if (s.filePath == selectedFilePath) sel = (int) rows.size();
            juce::String badge = s.format;
            if (filterOpts.mergeStereoPairs && (res.stereoPairs.count(s.id) > 0 || foldedLeftIds.count(s.id) > 0))
                badge = "L+R";
            rows.push_back({ s.fileName, badge, s.filePath, s.starred, 0, false, false, s.id });
        }
        filesList.setRows(std::move(rows), sel, true);
        updateFilesHeaderCount();
        statusText = juce::String(res.catalogCount) + " samples in view";
    });
}

void PlayBrowserPanel::stepSample(int delta)
{
    const int n = filesList.rowCount();
    if (n <= 0) return;
    int next = filesList.selectedIndex() + delta;
    if (next < 0) next = n - 1;
    else if (next >= n) next = 0;
    filesList.setSelectedIndex(next);
    if (const auto* r = filesList.row(next); r != nullptr && r->path.isNotEmpty())
    {
        selectedFilePath = r->path;
        if (onSampleSelected != nullptr) onSampleSelected(juce::File(r->path));
    }
}

void PlayBrowserPanel::setSelectedFilePath(const juce::String& path)
{
    selectedFilePath = path;
    for (int i = 0; i < filesList.rowCount(); ++i)
    {
        if (const auto* r = filesList.row(i); r != nullptr && r->path == path)
        {
            filesList.setSelectedIndex(i);
            return;
        }
    }
}

void PlayBrowserPanel::setSearchAndFolder(const juce::String& folder, const juce::String& search, bool starred)
{
    activeFolder = folder;
    starredOnly = starred;
    starFilterBtn.setToggleState(starred, juce::dontSendNotification);
    searchField.setText(search, juce::dontSendNotification);
    updateSearchClearVisibility();
    if (activeFolder.isNotEmpty()) expandAncestorsOf(activeFolder);
    rebuildLibraryRows(true);
    runQuery();
}

void PlayBrowserPanel::setFilters(const juce::String& folder, const juce::String& search, bool starred,
                                  const std::vector<int64_t>& tagIds, const juce::String& type,
                                  const juce::StringArray& categories, const juce::String& categoryLabel)
{
    activeFolder = folder;
    starredOnly = starred;
    selectedTagIds = tagIds;
    selectedType = type;
    selectedCategories = categories;
    selectedCategoryLabel = categoryLabel;
    starFilterBtn.setToggleState(starred, juce::dontSendNotification);
    searchField.setText(search, juce::dontSendNotification);
    updateSearchClearVisibility();
    updateFilterChips();
    if (activeFolder.isNotEmpty()) expandAncestorsOf(activeFolder);
    rebuildLibraryRows(true);
    runQuery();
}

void PlayBrowserPanel::filterByTag(int64_t tagId)
{
    if (tagId <= 0) return;
    activeFolder.clear();
    activeFromFavorites = false;
    starredOnly = false;
    selectedType.clear();
    selectedCategories.clear();
    selectedCategoryLabel.clear();
    selectedTagIds = { tagId };
    starFilterBtn.setToggleState(false, juce::dontSendNotification);
    searchField.setText({}, juce::dontSendNotification);
    updateSearchClearVisibility();
    favoritesList.setSelectedIndex(-1);
    if (librariesList.rowCount() > 0)
        librariesList.setSelectedIndex(0);
    updateFilterChips();
    if (onFilterChanged != nullptr) onFilterChanged();
    runQuery();
}

void PlayBrowserPanel::updateSearchClearVisibility()
{
    const bool hasText = searchField.getText().isNotEmpty();
    searchClearBtn.setVisible(hasText);
    searchClearBtn.setColour(juce::TextButton::textColourOffId, theme::muted);
    searchClearBtn.setColour(juce::TextButton::textColourOnId, theme::text);
}

void PlayBrowserPanel::populateFilesForTest(const std::vector<std::pair<juce::String, juce::String>>& items)
{
    std::vector<ListRow> rows;
    rows.reserve(items.size());
    for (const auto& [name, badge] : items)
        rows.push_back({ name, badge, {}, false });
    filesList.setRows(std::move(rows), -1);
    updateFilesHeaderCount();
}

void PlayBrowserPanel::setFilterOptions(const FilterOptions& opts)
{
    filterOpts = opts;
    updateFilterChips();
    runQuery();
}

void PlayBrowserPanel::setSectionCollapsed(bool libCollapsed, bool favCollapsed)
{
    librariesList.setCollapsed(libCollapsed);
    favoritesList.setCollapsed(favCollapsed);
    resized();
    repaint();
}

void PlayBrowserPanel::setSearchSyntaxHelpVisible(bool visible)
{
    searchField.setSyntaxHelpVisible(visible);
}

void PlayBrowserPanel::setSplitterFractions(float libFrac, float favFrac)
{
    libFraction = std::clamp(libFrac, 0.10f, 0.70f);
    favFraction = std::clamp(favFrac, 0.10f, 0.70f);
    resized();
    repaint();
}

int PlayBrowserPanel::splitterAt(juce::Point<int> p) const noexcept
{
    if (splitter1Rect.contains(p)) return 1;
    if (splitter2Rect.contains(p)) return 2;
    return 0;
}

void PlayBrowserPanel::paint(juce::Graphics& g)
{
    auto drawHandle = [&](const juce::Rectangle<int>& r, int id)
    {
        if (r.isEmpty()) return;
        const bool hot = (hoveredSplitter == id || draggingSplitter == id);
        g.setColour(hot ? theme::accent : theme::line.brighter(theme::isDark ? 0.25f : -0.10f));
        const float hw = hot ? 48.0f : 32.0f;
        g.fillRoundedRectangle((float) r.getCentreX() - hw * 0.5f, (float) r.getCentreY() - 1.0f, hw, 2.0f, 1.0f);
    };
    drawHandle(splitter1Rect, 1);
    drawHandle(splitter2Rect, 2);
}

void PlayBrowserPanel::resized()
{
    auto area = getLocalBounds();
    auto searchRow = area.removeFromTop(28);
    starFilterBtn.setBounds(searchRow.removeFromRight(30));
    searchRow.removeFromRight(6);
    searchField.setBounds(searchRow);
    searchClearBtn.setBounds(searchRow.getRight() - 24, searchRow.getY() + 3, 22, 22);
    searchClearBtn.toFront(false);

    area.removeFromTop(6);
    auto chipRow = area.removeFromTop(24);
    const int gap = 5;
    const int cw = juce::jmax(32, (chipRow.getWidth() - gap * 2) / 3);
    tagsFilterBtn.setBounds(chipRow.removeFromLeft(cw));
    chipRow.removeFromLeft(gap);
    typeFilterBtn.setBounds(chipRow.removeFromLeft(cw));
    chipRow.removeFromLeft(gap);
    showFilterBtn.setBounds(chipRow);

    area.removeFromTop(8);
    const bool libCol = librariesList.isCollapsed();
    const bool favCol = favoritesList.isCollapsed();
    const int gap1 = libCol ? 4 : kSplitterH;
    const int gap2 = favCol ? 4 : kSplitterH;
    const int collapsedH = SectionList::headerHeightPx;

    int libH = collapsedH;
    int favH = collapsedH;
    const int availH = juce::jmax(1, area.getHeight() - gap1 - gap2);

    if (! libCol && ! favCol)
    {
        const int workH = juce::jmax(kMinLibH + kMinFavH + kMinFilesH, availH);
        libH = juce::jlimit(kMinLibH, juce::jmax(kMinLibH, workH - kMinFavH - kMinFilesH),
                            juce::roundToInt(libFraction * (float) workH));
        favH = juce::jlimit(kMinFavH, juce::jmax(kMinFavH, workH - libH - kMinFilesH),
                            juce::roundToInt(favFraction * (float) workH));
    }
    else if (! libCol && favCol)
    {
        const int maxLib = juce::jmax(kMinLibH, availH - collapsedH - kMinFilesH);
        libH = juce::jlimit(kMinLibH, maxLib, juce::roundToInt(libFraction * (float) availH));
        favH = collapsedH;
    }
    else if (libCol && ! favCol)
    {
        libH = collapsedH;
        const int maxFav = juce::jmax(kMinFavH, availH - collapsedH - kMinFilesH);
        favH = juce::jlimit(kMinFavH, maxFav, juce::roundToInt(favFraction * (float) availH));
    }

    librariesList.setBounds(area.removeFromTop(libH));
    if (libCol)
    {
        splitter1Rect = {};
        area.removeFromTop(gap1);
    }
    else
    {
        splitter1Rect = area.removeFromTop(gap1);
    }
    favoritesList.setBounds(area.removeFromTop(favH));
    if (favCol)
    {
        splitter2Rect = {};
        area.removeFromTop(gap2);
    }
    else
    {
        splitter2Rect = area.removeFromTop(gap2);
    }
    filesList.setBounds(area);
}

void PlayBrowserPanel::mouseMove(const juce::MouseEvent& e)
{
    const int s = splitterAt(e.getPosition());
    if (s != hoveredSplitter)
    {
        hoveredSplitter = s;
        setMouseCursor(s != 0 ? juce::MouseCursor::UpDownResizeCursor : juce::MouseCursor::NormalCursor);
        repaint();
    }
}

void PlayBrowserPanel::mouseExit(const juce::MouseEvent&)
{
    if (draggingSplitter == 0 && hoveredSplitter != 0)
    {
        hoveredSplitter = 0;
        setMouseCursor(juce::MouseCursor::NormalCursor);
        repaint();
    }
}

void PlayBrowserPanel::mouseDown(const juce::MouseEvent& e)
{
    const int s = splitterAt(e.getPosition());
    if (s != 0)
    {
        draggingSplitter = s;
        dragStartY = e.y;
        dragStartLibH = librariesList.getHeight();
        dragStartFavH = favoritesList.getHeight();
        dragAvailH = juce::jmax(kMinLibH + kMinFavH + kMinFilesH,
                                librariesList.getHeight() + favoritesList.getHeight() + filesList.getHeight());
        setMouseCursor(juce::MouseCursor::UpDownResizeCursor);
        repaint();
    }
}

void PlayBrowserPanel::mouseDrag(const juce::MouseEvent& e)
{
    if (draggingSplitter == 0) return;
    const int dy = e.y - dragStartY;
    const bool libCol = librariesList.isCollapsed();
    const bool favCol = favoritesList.isCollapsed();
    int libH = dragStartLibH;
    int favH = dragStartFavH;
    if (draggingSplitter == 1 && ! libCol)
    {
        if (favCol)
        {
            const int maxLib = juce::jmax(kMinLibH, dragAvailH - SectionList::headerHeightPx - kMinFilesH);
            libH = juce::jlimit(kMinLibH, maxLib, dragStartLibH + dy);
            libFraction = std::clamp((float) libH / (float) dragAvailH, 0.10f, 0.70f);
        }
        else
        {
            const int maxLib = juce::jmax(kMinLibH, dragStartLibH + dragStartFavH - kMinFavH);
            libH = juce::jlimit(kMinLibH, maxLib, dragStartLibH + dy);
            favH = (dragStartLibH + dragStartFavH) - libH;
            libFraction = std::clamp((float) libH / (float) dragAvailH, 0.10f, 0.70f);
            favFraction = std::clamp((float) favH / (float) dragAvailH, 0.10f, 0.70f);
        }
    }
    else if (draggingSplitter == 2 && ! favCol)
    {
        const int maxFav = juce::jmax(kMinFavH, dragAvailH - libH - kMinFilesH);
        favH = juce::jlimit(kMinFavH, maxFav, dragStartFavH + dy);
        favFraction = std::clamp((float) favH / (float) dragAvailH, 0.10f, 0.70f);
    }
    if (onLayoutChanged != nullptr)
        onLayoutChanged(libFraction, favFraction, libCol, favCol);
    resized();
    repaint();
}

void PlayBrowserPanel::mouseUp(const juce::MouseEvent& e)
{
    if (draggingSplitter != 0)
    {
        draggingSplitter = 0;
        hoveredSplitter = splitterAt(e.getPosition());
        setMouseCursor(hoveredSplitter != 0 ? juce::MouseCursor::UpDownResizeCursor : juce::MouseCursor::NormalCursor);
        repaint();
    }
}

bool PlayBrowserPanel::keyPressed(const juce::KeyPress& key)
{
    if (key == juce::KeyPress::downKey) { stepSample(1); return true; }
    if (key == juce::KeyPress::upKey) { stepSample(-1); return true; }
    return false;
}

} // namespace sonicator::play
