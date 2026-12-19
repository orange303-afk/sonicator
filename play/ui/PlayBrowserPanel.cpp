#include "PlayBrowserPanel.h"
#include "core/database/CatalogCompatibility.h"
#include "core/smart/KeyNames.h"
#include "ui/shell/AppFonts.h"
#include "ui/shell/DesignTokens.h"
#include "ui/shell/StudioControls.h"
#include "ui/shell/Theme.h"

namespace sonicator::play {

PlayBrowserPanel::SectionList::SectionList(const juce::String& headerTitle) : title(headerTitle)
{
    setRepaintsOnMouseActivity(true);
}

void PlayBrowserPanel::SectionList::setRows(std::vector<ListRow> nextRows, int selectedIndex)
{
    rows = std::move(nextRows);
    selected = (selectedIndex >= 0 && selectedIndex < (int) rows.size()) ? selectedIndex : -1;
    hovered = -1;
    const int maxScroll = juce::jmax(0, (int) rows.size() * rowH - juce::jmax(0, getHeight() - headerH));
    scrollY = juce::jlimit(0, maxScroll, scrollY);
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
    g.setColour(theme::line);
    g.drawRoundedRectangle(outer.reduced(0.5f), studio::panelRadius, 1.0f);

    g.setFont(fonts::font(10.0f, fonts::Weight::semiBold).withExtraKerningFactor(0.10f));
    g.setColour(theme::muted);
    g.drawText(title.toUpperCase(), 12, 0, getWidth() - 56, headerH, juce::Justification::centredLeft, false);

    g.setFont(fonts::font(10.0f, fonts::Weight::medium));
    g.setColour(theme::muted.withAlpha(0.75f));
    g.drawText(juce::String((int) rows.size()), getWidth() - 48, 0, 36, headerH,
               juce::Justification::centredRight, false);

    g.setColour(theme::line.withAlpha(0.7f));
    g.drawHorizontalLine(headerH - 1, 8.0f, outer.getRight() - 8.0f);

    if (rows.empty())
    {
        g.setFont(fonts::font(11.5f));
        g.setColour(theme::muted.withAlpha(0.7f));
        g.drawText("Empty", 12, headerH, getWidth() - 24, juce::jmax(20, getHeight() - headerH),
                   juce::Justification::centred, false);
        return;
    }

    g.saveState();
    g.reduceClipRegion(1, headerH, getWidth() - 2, juce::jmax(0, getHeight() - headerH - 2));
    for (int i = 0; i < (int) rows.size(); ++i)
    {
        const int y = headerH + i * rowH - scrollY;
        if (y + rowH < headerH || y > getHeight()) continue;
        const auto rect = juce::Rectangle<int>(5, y + 1, getWidth() - 10, rowH - 2).toFloat();
        const bool isSel = (i == selected);
        const bool isHov = (i == hovered);
        if (isSel)
        {
            g.setColour(theme::selection);
            g.fillRoundedRectangle(rect, 6.0f);
        }
        else if (isHov)
        {
            g.setColour(theme::hover.withAlpha(0.65f));
            g.fillRoundedRectangle(rect, 6.0f);
        }

        const auto& r = rows[(size_t) i];
        const float badgeW = r.badge.isNotEmpty() ? 46.0f : 0.0f;
        g.setFont(fonts::font(11.5f, isSel ? fonts::Weight::semiBold : fonts::Weight::regular));
        g.setColour(isSel ? theme::text : theme::text.withAlpha(0.86f));
        g.drawText((r.starred ? juce::String::fromUTF8("\xe2\x98\x85 ") : juce::String()) + r.title,
                   rect.withTrimmedLeft(8.0f).withTrimmedRight(badgeW + 8.0f),
                   juce::Justification::centredLeft, true);

        if (badgeW > 0.0f)
        {
            g.setFont(fonts::font(10.0f, fonts::Weight::medium));
            g.setColour(isSel ? theme::accent : theme::muted);
            g.drawText(r.badge, rect.withTrimmedLeft(rect.getWidth() - badgeW - 6.0f).withTrimmedRight(6.0f),
                       juce::Justification::centredRight, false);
        }
    }

    // Minimalist floating scroll indicator when needed.
    const int contentH = (int) rows.size() * rowH;
    const int viewH = getHeight() - headerH;
    if (contentH > viewH && viewH > 16)
    {
        const float thumbH = juce::jmax(18.0f, (float) viewH * ((float) viewH / (float) contentH));
        const float thumbY = (float) headerH + ((float) scrollY / (float) (contentH - viewH)) * ((float) viewH - thumbH);
        g.setColour(theme::line.brighter(0.35f));
        g.fillRoundedRectangle((float) getWidth() - 5.0f, thumbY + 2.0f, 3.0f, thumbH - 4.0f, 1.5f);
    }
    g.restoreState();
}

void PlayBrowserPanel::SectionList::mouseDown(const juce::MouseEvent& e)
{
    const int idx = rowAt(e.y);
    if (idx < 0) return;
    selected = idx;
    repaint();
    if (onPick != nullptr) onPick(idx);
}

void PlayBrowserPanel::SectionList::mouseMove(const juce::MouseEvent& e)
{
    const int idx = rowAt(e.y);
    if (idx != hovered) { hovered = idx; repaint(); }
}

void PlayBrowserPanel::SectionList::mouseExit(const juce::MouseEvent&)
{
    if (hovered != -1) { hovered = -1; repaint(); }
}

void PlayBrowserPanel::SectionList::mouseWheelMove(const juce::MouseEvent&, const juce::MouseWheelDetails& wheel)
{
    const int maxScroll = juce::jmax(0, (int) rows.size() * rowH - juce::jmax(0, getHeight() - headerH));
    scrollY = juce::jlimit(0, maxScroll, scrollY - juce::roundToInt(wheel.deltaY * 72.0f));
    repaint();
}

PlayBrowserPanel::PlayBrowserPanel(const juce::File& databaseFile, const juce::File& settingsFile)
    : dbFile(databaseFile), settingsPath(settingsFile)
{
    setWantsKeyboardFocus(true);
    settings = SettingsStore(settingsPath).load();

    searchField.setTextToShowWhenEmpty("Search samples...", theme::muted);
    searchField.setFont(fonts::font(12.0f));
    searchField.setIndents(10, 0);
    searchField.setEscapeAndReturnKeysConsumed(false);
    searchField.onTextChange = [this]
    {
        if (onFilterChanged != nullptr) onFilterChanged();
        runQuery();
    };
    addAndMakeVisible(searchField);

    starFilterBtn.setButtonText(juce::String::fromUTF8("\xe2\x98\x85"));
    starFilterBtn.setClickingTogglesState(true);
    starFilterBtn.getProperties().set(studio::properties::chip, 2);
    studio::setCompactChip(starFilterBtn, true);
    starFilterBtn.onClick = [this]
    {
        starredOnly = starFilterBtn.getToggleState();
        if (onFilterChanged != nullptr) onFilterChanged();
        runQuery();
    };
    addAndMakeVisible(starFilterBtn);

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
    std::vector<ListRow> rows;
    rows.push_back({ "All samples", "", "", false });
    int sel = activeFolder.isEmpty() ? 0 : -1;
    for (const auto& root : idx.roots)
    {
        const auto alias = settings.folderAliases.getValue(root, {});
        const auto label = alias.isNotEmpty() ? alias : juce::File(root).getFileName();
        if (root == activeFolder) sel = (int) rows.size();
        rows.push_back({ label.isNotEmpty() ? label : root, "", root, false });
        if (auto it = idx.children.find(root); it != idx.children.end())
        {
            for (const auto& sub : it->second)
            {
                if (sub == activeFolder) sel = (int) rows.size();
                rows.push_back({ "  " + juce::File(sub).getFileName(), "", sub, false });
            }
        }
    }
    librariesList.setRows(std::move(rows), sel);
}

void PlayBrowserPanel::runQuery()
{
    if (queryRunner == nullptr) return;
    LibraryQueryRequest req;
    req.generation = nextQueryGen++;
    req.filter.text = searchField.getText().trim();
    req.filter.folder = activeFolder;
    req.filter.starredOnly = starredOnly;
    req.filter.hideEmpty = true;
    req.filter.sort = LibrarySort::Name;
    req.filter.ascending = true;
    req.pageSize = 500;
    req.pageOffset = 0;

    queryRunner->request(std::move(req), [this](LibraryQueryResult res)
    {
        if (res.error.isNotEmpty())
        {
            statusText = res.error;
            return;
        }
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
    runQuery();
}

void PlayBrowserPanel::paint(juce::Graphics&)
{
    // Sections paint their own rounded surfaces.
}

void PlayBrowserPanel::resized()
{
    auto area = getLocalBounds();
    auto searchRow = area.removeFromTop(28);
    starFilterBtn.setBounds(searchRow.removeFromRight(30));
    searchRow.removeFromRight(6);
    searchField.setBounds(searchRow);

    area.removeFromTop(8);
    const int libH = juce::jlimit(84, 148, area.getHeight() / 5);
    const int favH = juce::jlimit(80, 128, area.getHeight() / 5);
    librariesList.setBounds(area.removeFromTop(libH));
    area.removeFromTop(8);
    favoritesList.setBounds(area.removeFromTop(favH));
    area.removeFromTop(8);
    filesList.setBounds(area);
}

bool PlayBrowserPanel::keyPressed(const juce::KeyPress& key)
{
    if (key == juce::KeyPress::downKey) { stepSample(1); return true; }
    if (key == juce::KeyPress::upKey) { stepSample(-1); return true; }
    return false;
}

} // namespace sonicator::play
