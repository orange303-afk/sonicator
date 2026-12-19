#include "PlayBrowserPanel.h"
#include "core/database/CatalogCompatibility.h"
#include "core/smart/KeyNames.h"
#include "core/smart/NameHeuristics.h"
#include "core/ucs/UcsCatalog.h"
#include "ui/shell/AppFonts.h"
#include "ui/shell/DesignTokens.h"
#include "ui/shell/StudioControls.h"
#include "ui/shell/Theme.h"
#include <algorithm>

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

class CategoryFilterPopover final : public juce::Component
{
public:
    CategoryFilterPopover(juce::StringArray activeIds,
                          std::function<void(juce::StringArray ids, juce::String label)> onPick)
        : selectedIds(std::move(activeIds)), picked(std::move(onPick))
    {
        search.setTextToShowWhenEmpty("Search UCS category...", theme::muted);
        search.setFont(fonts::font(11.5f));
        search.setIndents(8, 0);
        search.onTextChange = [this] { rebuild(); };
        addAndMakeVisible(search);

        backBtn.setButtonText(juce::String::fromUTF8("\xe2\x80\xb9 Back"));
        backBtn.getProperties().set(studio::properties::chip, 2);
        studio::setCompactChip(backBtn, true);
        backBtn.onClick = [this] { activeCategory.clear(); rebuild(); };
        addChildComponent(backBtn);

        rebuild();
    }

    void rebuild()
    {
        rows.clear();
        const auto q = search.getText().trim().toLowerCase();
        const auto& catalog = ucs::Catalog::get();
        backBtn.setVisible(q.isEmpty() && activeCategory.isNotEmpty());

        if (q.isNotEmpty())
        {
            for (const auto& e : catalog.entries())
            {
                const auto label = e.category + " / " + e.subCategory;
                if (label.toLowerCase().contains(q) || e.catId.toLowerCase().contains(q))
                    rows.push_back({ label, e.catId, false, false });
            }
        }
        else if (activeCategory.isEmpty())
        {
            rows.push_back({ "All categories", "", false, true });
            for (const auto& cat : catalog.categories())
                rows.push_back({ cat, cat, true, false });
        }
        else
        {
            rows.push_back({ "All " + activeCategory, "__ALL_CAT__", false, false });
            for (const auto& e : catalog.inCategory(activeCategory))
                rows.push_back({ e.subCategory, e.catId, false, false });
        }
        scrollY = 0;
        repaint();
    }

    void paint(juce::Graphics& g) override
    {
        g.setFont(fonts::font(10.0f, fonts::Weight::semiBold).withExtraKerningFactor(0.10f));
        g.setColour(theme::muted);
        const auto hdr = activeCategory.isNotEmpty() && search.getText().isEmpty()
            ? activeCategory.toUpperCase() : juce::String("UCS CATEGORIES");
        g.drawText(hdr, 12, 8, getWidth() - 80, 22, juce::Justification::centredLeft);
        g.setColour(theme::line);
        g.drawHorizontalLine(69, 8.0f, (float) getWidth() - 8.0f);

        g.saveState();
        g.reduceClipRegion(0, 70, getWidth(), juce::jmax(0, getHeight() - 76));
        for (size_t i = 0; i < rows.size(); ++i)
        {
            const int y = 74 + (int) i * rowH - scrollY;
            if (y + rowH < 70 || y > getHeight()) continue;
            const auto row = juce::Rectangle<int>(6, y + 1, getWidth() - 12, rowH - 2).toFloat();
            const auto& it = rows[i];
            const bool isOn = it.isClear ? selectedIds.isEmpty()
                            : (! it.isGroup && selectedIds.size() == 1 && selectedIds[0] == it.id);
            if (isOn) { g.setColour(theme::selection); g.fillRoundedRectangle(row, 6.0f); }
            else if ((int) i == hovered) { g.setColour(theme::hover.withAlpha(0.7f)); g.fillRoundedRectangle(row, 6.0f); }
            g.setFont(fonts::font(11.5f, isOn ? fonts::Weight::semiBold : fonts::Weight::regular));
            g.setColour(isOn ? theme::text : theme::text.withAlpha(0.86f));
            g.drawText(it.label, row.withTrimmedLeft(10.0f).withTrimmedRight(it.isGroup ? 22.0f : 10.0f),
                       juce::Justification::centredLeft, true);
            if (it.isGroup)
            {
                g.setColour(theme::muted);
                g.drawText(juce::String::fromUTF8("\xe2\x80\xba"),
                           row.withTrimmedLeft(row.getWidth() - 20.0f), juce::Justification::centred);
            }
        }
        g.restoreState();
    }

    void resized() override
    {
        backBtn.setBounds(getWidth() - 64, 8, 52, 22);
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
        if (idx < 0 || idx >= (int) rows.size()) return;
        const auto& it = rows[(size_t) idx];
        if (it.isClear)
        {
            if (picked != nullptr) picked({}, {});
        }
        else if (it.isGroup)
        {
            activeCategory = it.id;
            rebuild();
        }
        else if (it.id == "__ALL_CAT__")
        {
            juce::StringArray ids;
            for (const auto& entry : ucs::Catalog::get().inCategory(activeCategory))
                ids.add(entry.catId);
            if (picked != nullptr) picked(std::move(ids), activeCategory);
        }
        else
        {
            if (picked != nullptr) picked(juce::StringArray { it.id }, it.label);
        }
    }

    void mouseWheelMove(const juce::MouseEvent&, const juce::MouseWheelDetails& wheel) override
    {
        const int maxScroll = juce::jmax(0, (int) rows.size() * rowH - (getHeight() - 74));
        scrollY = juce::jlimit(0, maxScroll, scrollY - juce::roundToInt(wheel.deltaY * 72.0f));
        repaint();
    }

private:
    struct Item { juce::String label; juce::String id; bool isGroup = false; bool isClear = false; };
    int rowAt(int y) const
    {
        if (y < 74) return -1;
        const int idx = (y - 74 + scrollY) / rowH;
        return (idx >= 0 && idx < (int) rows.size()) ? idx : -1;
    }
    static constexpr int rowH = 26;
    juce::StringArray selectedIds;
    std::function<void(juce::StringArray, juce::String)> picked;
    juce::String activeCategory;
    std::vector<Item> rows;
    juce::TextEditor search;
    juce::TextButton backBtn;
    int hovered = -1;
    int scrollY = 0;
};

} // namespace

PlayBrowserPanel::SectionList::SectionList(const juce::String& headerTitle) : title(headerTitle)
{
    setRepaintsOnMouseActivity(true);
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

void PlayBrowserPanel::SectionList::paint(juce::Graphics& g)
{
    const auto outer = getLocalBounds().toFloat();
    g.setColour(theme::panel);
    g.fillRoundedRectangle(outer, studio::panelRadius);

    g.setFont(fonts::font(10.0f, fonts::Weight::semiBold).withExtraKerningFactor(0.10f));
    g.setColour(theme::muted);
    g.drawText(title.toUpperCase(), 12, 0, getWidth() - 56, headerH, juce::Justification::centredLeft, false);

    g.setFont(fonts::font(10.0f, fonts::Weight::medium));
    g.setColour(theme::muted.withAlpha(0.75f));
    g.drawText(juce::String((int) rows.size()), getWidth() - 48, 0, 36, headerH,
               juce::Justification::centredRight, false);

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
        g.drawText((r.starred ? juce::String::fromUTF8("\xe2\x98\x85 ") : juce::String()) + r.title,
                   rect.withTrimmedLeft(6.0f + indent + chevronSpace).withTrimmedRight(badgeW + 6.0f),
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
    if (hasScrollbar() && scrollbarLaneRect().contains(e.getPosition())) return;
    const int idx = rowAt(e.y);
    if (idx < 0) return;
    if (rows[(size_t) idx].hasChildren && onToggleExpand != nullptr)
        onToggleExpand(idx);
}

void PlayBrowserPanel::SectionList::mouseMove(const juce::MouseEvent& e)
{
    const bool overBar = hasScrollbar() && scrollbarLaneRect().contains(e.getPosition());
    const int idx = overBar ? -1 : rowAt(e.y);
    if (idx != hovered || overBar != scrollbarHovered)
    {
        hovered = idx;
        scrollbarHovered = overBar;
        repaint();
    }
}

void PlayBrowserPanel::SectionList::mouseExit(const juce::MouseEvent&)
{
    if (hovered != -1 || scrollbarHovered)
    {
        hovered = -1;
        scrollbarHovered = false;
        repaint();
    }
}

void PlayBrowserPanel::SectionList::mouseWheelMove(const juce::MouseEvent&, const juce::MouseWheelDetails& wheel)
{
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
    searchField.setBorder(juce::BorderSize<int>(0, 8, 0, 24));
    searchField.setIndents(2, 0);
    searchField.setEscapeAndReturnKeysConsumed(false);
    searchField.setTooltip("Search samples by name, format, tag, key, BPM, type or category");
    searchField.onTextChange = [this]
    {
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

    for (auto* b : { &tagsFilterBtn, &typeFilterBtn, &categoryFilterBtn })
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
    categoryFilterBtn.setButtonText("Cat");
    categoryFilterBtn.setTooltip("Filter by UCS category (right-click to clear)");
    categoryFilterBtn.onClick = [this] { openCategoryPopover(); };
    categoryFilterBtn.onRightClick = [this]
    {
        if (selectedCategories.isEmpty()) return;
        selectedCategories.clear();
        selectedCategoryLabel.clear();
        updateFilterChips();
        if (onFilterChanged != nullptr) onFilterChanged();
        runQuery();
    };

    librariesList.onPick = [this](int idx)
    {
        if (const auto* r = librariesList.row(idx))
        {
            activeFolder = r->path;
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
    filesList.onPick = [this](int idx)
    {
        if (const auto* r = filesList.row(idx); r != nullptr && r->path.isNotEmpty())
        {
            selectedFilePath = r->path;
            if (onSampleSelected != nullptr) onSampleSelected(juce::File(r->path));
        }
    };

    addAndMakeVisible(librariesList);
    addAndMakeVisible(favoritesList);
    addAndMakeVisible(filesList);

    openReadOnlyCatalog();
    refreshCatalog();
    updateFilterChips();
}

PlayBrowserPanel::~PlayBrowserPanel()
{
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
        hasUcsColumns = repo->hasUcsColumns();
        folderRunner = std::make_unique<FolderIndexRunner>(dbFile);
        queryRunner = std::make_unique<LibraryQueryRunner>(dbFile);
        statusText = "Catalog ready (read-only)";
    }
    catch (const std::exception& e)
    {
        repo.reset();
        db.reset();
        statusText = juce::String::fromUTF8(e.what());
    }
    categoryFilterBtn.setEnabled(hasUcsColumns);
}

void PlayBrowserPanel::refreshCatalog()
{
    settings = SettingsStore(settingsPath).load();

    std::vector<ListRow> favRows;
    favRows.push_back({ "Starred samples", juce::String::fromUTF8("\xe2\x98\x85"), "__starred__", false });
    for (const auto& folder : settings.favoriteFolders)
    {
        const auto name = juce::File(folder).getFileName();
        favRows.push_back({ name.isNotEmpty() ? name : folder, "", folder, false });
    }
    favoritesList.setRows(std::move(favRows), -1);

    if (repo == nullptr || folderRunner == nullptr)
    {
        librariesList.setRows({ { "All samples", "", "", false } }, 0);
        return;
    }

    FolderIndexRequest req;
    req.roots = repo->roots();
    req.ignored = repo->ignoredPaths();
    req.showAllSamples = true;
    folderRunner->request(std::move(req), [this](FolderIndex idx)
    {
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
}

void PlayBrowserPanel::expandAncestorsOf(const juce::String& path)
{
    if (path.isEmpty()) return;
    juce::File f(path);
    for (int guard = 0; guard < 16; ++guard)
    {
        const auto parent = f.getParentDirectory();
        if (parent == f || parent.getFullPathName().isEmpty()) break;
        const auto pPath = parent.getFullPathName();
        if (cachedFolderIndex.children.count(pPath) > 0)
            expandedFolders.insert(pPath);
        f = parent;
    }
}

void PlayBrowserPanel::appendFolderRows(std::vector<ListRow>& rows, const juce::String& path, int depth, int& sel)
{
    if (depth > 12) return;
    const auto alias = settings.folderAliases.getValue(path, {});
    const auto label = (depth == 0 && alias.isNotEmpty()) ? alias : juce::File(path).getFileName();
    auto it = cachedFolderIndex.children.find(path);
    const bool hasKids = (it != cachedFolderIndex.children.end() && ! it->second.empty());
    const bool exp = hasKids && (expandedFolders.count(path) > 0);
    if (path == activeFolder) sel = (int) rows.size();
    rows.push_back({ label.isNotEmpty() ? label : path, "", path, false, depth, hasKids, exp });
    if (exp)
    {
        for (const auto& sub : it->second)
            appendFolderRows(rows, sub, depth + 1, sel);
    }
}

void PlayBrowserPanel::rebuildLibraryRows(bool preserveScroll)
{
    std::vector<ListRow> rows;
    rows.push_back({ "All samples", "", "", false, 0, false, false });
    int sel = activeFolder.isEmpty() ? 0 : -1;
    for (const auto& root : cachedFolderIndex.roots)
        appendFolderRows(rows, root, 0, sel);
    librariesList.setRows(std::move(rows), sel, preserveScroll);
}

bool PlayBrowserPanel::toggleFolderExpanded(const juce::String& folderPath)
{
    if (folderPath.isEmpty()) return false;
    auto it = cachedFolderIndex.children.find(folderPath);
    if (it == cachedFolderIndex.children.end() || it->second.empty()) return false;
    if (expandedFolders.count(folderPath) > 0)
        expandedFolders.erase(folderPath);
    else
        expandedFolders.insert(folderPath);
    rebuildLibraryRows(true);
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

    if (selectedCategories.isEmpty())
    {
        categoryFilterBtn.setButtonText("Cat");
        categoryFilterBtn.setToggleState(false, juce::dontSendNotification);
    }
    else
    {
        juce::String lbl = selectedCategoryLabel.isNotEmpty()
            ? selectedCategoryLabel : selectedCategories[0];
        if (lbl.length() > 10) lbl = lbl.substring(0, 9) + juce::String::fromUTF8("\xe2\x80\xa6");
        categoryFilterBtn.setButtonText(lbl);
        categoryFilterBtn.setToggleState(true, juce::dontSendNotification);
    }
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

void PlayBrowserPanel::openCategoryPopover()
{
    if (! hasUcsColumns || onShowPopover == nullptr) return;
    auto content = std::make_unique<CategoryFilterPopover>(
        selectedCategories,
        [this](juce::StringArray ids, juce::String label)
        {
            selectedCategories = std::move(ids);
            selectedCategoryLabel = std::move(label);
            updateFilterChips();
            if (onFilterChanged != nullptr) onFilterChanged();
            runQuery();
            if (onDismissPopover != nullptr) onDismissPopover();
        });
    onShowPopover(std::move(content), categoryFilterBtn.getScreenBounds(), 260, 340);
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
    if (hasUcsColumns && ! selectedCategories.isEmpty())
        req.filter.categories.assign(selectedCategories.begin(), selectedCategories.end());
    req.filter.hideEmpty = true;
    req.filter.sort = LibrarySort::Name;
    req.filter.ascending = true;
    req.includeUcs = hasUcsColumns;
    req.pageSize = 500;
    req.pageOffset = 0;

    queryRunner->request(std::move(req), [this](LibraryQueryResult res)
    {
        if (res.error.isNotEmpty())
        {
            statusText = res.error;
            return;
        }
        if (! res.allTags.empty())
            cachedTags = res.allTags;

        std::vector<ListRow> rows;
        rows.reserve(res.pageSamples.size());
        int sel = -1;
        for (size_t i = 0; i < res.pageSamples.size(); ++i)
        {
            const auto& s = res.pageSamples[i];
            if (s.filePath == selectedFilePath) sel = (int) i;
            juce::String badge = s.format;
            if (auto it = res.smartDisplays.find(s.id); it != res.smartDisplays.end())
            {
                if (it->second.hasPitch && it->second.pitchMidi >= 0)
                    badge = midiNoteName(it->second.pitchMidi);
                else if (it->second.hasBpm && it->second.bpm > 0.0)
                    badge = juce::String(juce::roundToInt(it->second.bpm));
            }
            rows.push_back({ s.fileName, badge, s.filePath, s.starred });
        }
        filesList.setRows(std::move(rows), sel);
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
    categoryFilterBtn.setBounds(chipRow);

    area.removeFromTop(8);
    const int availH = juce::jmax(kMinLibH + kMinFavH + kMinFilesH, area.getHeight() - kSplitterH * 2);
    int libH = juce::jlimit(kMinLibH, juce::jmax(kMinLibH, availH - kMinFavH - kMinFilesH),
                            juce::roundToInt(libFraction * (float) availH));
    int favH = juce::jlimit(kMinFavH, juce::jmax(kMinFavH, availH - libH - kMinFilesH),
                            juce::roundToInt(favFraction * (float) availH));

    librariesList.setBounds(area.removeFromTop(libH));
    splitter1Rect = area.removeFromTop(kSplitterH);
    favoritesList.setBounds(area.removeFromTop(favH));
    splitter2Rect = area.removeFromTop(kSplitterH);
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
    int libH = dragStartLibH;
    int favH = dragStartFavH;
    if (draggingSplitter == 1)
    {
        const int maxLib = juce::jmax(kMinLibH, dragStartLibH + dragStartFavH - kMinFavH);
        libH = juce::jlimit(kMinLibH, maxLib, dragStartLibH + dy);
        favH = (dragStartLibH + dragStartFavH) - libH;
    }
    else if (draggingSplitter == 2)
    {
        const int maxFav = juce::jmax(kMinFavH, dragAvailH - libH - kMinFilesH);
        favH = juce::jlimit(kMinFavH, maxFav, dragStartFavH + dy);
    }
    libFraction = std::clamp((float) libH / (float) dragAvailH, 0.10f, 0.70f);
    favFraction = std::clamp((float) favH / (float) dragAvailH, 0.10f, 0.70f);
    if (onLayoutChanged != nullptr) onLayoutChanged(libFraction, favFraction);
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
