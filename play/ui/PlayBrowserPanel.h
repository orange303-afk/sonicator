#pragma once
#include "core/database/Database.h"
#include "core/database/SampleRepository.h"
#include "core/settings/AppSettings.h"
#include "ui/library/FolderIndexRunner.h"
#include "ui/library/LibraryQueryRunner.h"
#include <juce_gui_basics/juce_gui_basics.h>
#include <functional>
#include <memory>
#include <set>
#include <vector>

namespace sonicator::play {

// Left sidebar matching the Studio aesthetic:
// Search + Star filter, Tags/Type/Show filter chips, movable splitters between
// expandable LIBRARIES folder tree, FAVORITES list, and virtualized FILES list.
// Queries are read-only. File stars are written by the processor.
class PlayBrowserPanel final : public juce::Component, private juce::Timer
{
public:
    struct FilterOptions
    {
        bool hideEmpty = true;
        bool hideDuplicates = false;
        bool mergeStereoPairs = true;
        bool showLoops = true;
        bool showOneShots = true;
    };

    PlayBrowserPanel(const juce::File& databaseFile, const juce::File& settingsFile);
    ~PlayBrowserPanel() override;

    void refreshCatalog();
    void stepSample(int delta);
    void setSelectedFilePath(const juce::String& path);
    void setSearchAndFolder(const juce::String& folder, const juce::String& search, bool starredOnly);
    void setFilters(const juce::String& folder, const juce::String& search, bool starredOnly,
                    const std::vector<int64_t>& tagIds, const juce::String& type,
                    const juce::StringArray& categories, const juce::String& categoryLabel);
    void filterByTag(int64_t tagId);
    void setFilterOptions(const FilterOptions& opts);
    FilterOptions filterOptions() const noexcept { return filterOpts; }
    void setFileLimit(int limit);
    int fileLimit() const noexcept { return maxDisplayFiles; }
    void setSplitterFractions(float libFrac, float favFrac);
    void setSectionCollapsed(bool libCollapsed, bool favCollapsed);
    bool isLibrariesCollapsed() const noexcept { return librariesList.isCollapsed(); }
    bool isFavoritesCollapsed() const noexcept { return favoritesList.isCollapsed(); }

    juce::String currentFolder() const { return activeFolder; }
    juce::String currentSearch() const { return searchField.getText(); }
    bool isStarredOnly() const { return starredOnly; }
    const std::vector<int64_t>& activeTagIds() const noexcept { return selectedTagIds; }
    const juce::String& activeType() const noexcept { return selectedType; }
    const juce::StringArray& activeCategories() const noexcept { return selectedCategories; }
    const juce::String& activeCategoryLabel() const noexcept { return selectedCategoryLabel; }
    float libraryFraction() const noexcept { return libFraction; }
    float favoritesFraction() const noexcept { return favFraction; }
    bool catalogIsOpen() const noexcept { return repo != nullptr; }
    juce::String catalogStatus() const { return statusText; }

    // Helpers for automated UI testing
    void openTagsPopover();
    void openTypePopover();
    void openShowPopover();
    void openFileLimitPopover();
    bool toggleFolderExpanded(const juce::String& folderPath);
    bool toggleFavoriteFolderExpanded(const juce::String& folderPath);
    int libraryRowCount() const noexcept { return librariesList.rowCount(); }
    int favoriteRowCount() const noexcept { return favoritesList.rowCount(); }
    juce::Rectangle<int> filesCountRectForTest() const noexcept { return filesList.headerCountBounds().translated(filesList.getX(), filesList.getY()); }
    juce::TextButton& tagsButton() noexcept { return tagsFilterBtn; }
    juce::TextButton& typeButton() noexcept { return typeFilterBtn; }
    juce::TextButton& showButton() noexcept { return showFilterBtn; }
    juce::TextEditor& searchEditor() noexcept { return searchField; }
    juce::TextButton& searchClearButton() noexcept { return searchClearBtn; }
    void populateFilesForTest(const std::vector<std::pair<juce::String, juce::String>>& items);
    int filesScrollOffset() const noexcept { return filesList.scrollOffset(); }
    int fileRowCountForTest() const noexcept { return filesList.rowCount(); }
    juce::String fileBadgeAtForTest(int idx) const { const auto* r = filesList.row(idx); return r != nullptr ? r->badge : juce::String(); }
    juce::Rectangle<int> filesScrollbarBounds() const noexcept { return filesList.scrollbarLaneRect().translated(filesList.getX(), filesList.getY()); }
    juce::Component& filesListComponent() noexcept { return filesList; }
    juce::Component& librariesListComponent() noexcept { return librariesList; }
    juce::Component& favoritesListComponent() noexcept { return favoritesList; }
    void setSearchSyntaxHelpVisible(bool visible);

    std::function<void(const juce::File&)> onSampleSelected;
    std::function<void()> onFilterChanged;
    std::function<void(const FilterOptions&)> onFilterOptionsChanged;
    std::function<void(int limit)> onFileLimitChanged;
    std::function<void(float libFrac, float favFrac, bool libCollapsed, bool favCollapsed)> onLayoutChanged;
    std::function<void()> onShowSearchSyntaxHelp;
    std::function<void()> onHideSearchSyntaxHelp;
    std::function<void(std::unique_ptr<juce::Component>, juce::Rectangle<int> screenAnchor, int w, int h)> onShowPopover;
    std::function<void()> onDismissPopover;

    std::function<void(int64_t, bool, std::function<void(juce::String)>)> onSetStarred;
    void paint(juce::Graphics&) override;
    void resized() override;
    void mouseMove(const juce::MouseEvent&) override;
    void mouseExit(const juce::MouseEvent&) override;
    void mouseDown(const juce::MouseEvent&) override;
    void mouseDrag(const juce::MouseEvent&) override;
    void mouseUp(const juce::MouseEvent&) override;
    bool keyPressed(const juce::KeyPress&) override;

private:
    struct ListRow
    {
        juce::String title;
        juce::String badge;
        juce::String path;
        bool starred = false;
        int depth = 0;
        bool hasChildren = false;
        bool expanded = false;
        int64_t sampleId = 0;
    };

    class SectionList final : public juce::Component,
                              public juce::SettableTooltipClient
    {
    public:
        static constexpr int headerHeightPx = 26;

        explicit SectionList(const juce::String& headerTitle);
        void setRows(std::vector<ListRow> nextRows, int selectedIndex, bool preserveScroll = false);
        void setSelectedIndex(int idx);
        int selectedIndex() const noexcept { return selected; }
        int rowCount() const noexcept { return (int) rows.size(); }
        const ListRow* row(int idx) const;
        void ensureVisible(int idx);
        int scrollOffset() const noexcept { return scrollY; }
        juce::Rectangle<int> scrollbarLaneRect() const noexcept;
        void setCollapsible(bool canCollapse) noexcept;
        void setCollapsed(bool isCollapsed) noexcept;
        bool isCollapsed() const noexcept { return collapsed; }
        void setHeaderCountText(const juce::String& text);
        juce::Rectangle<int> headerCountBounds() const noexcept { return headerCountRect; }

        std::function<void(int64_t, bool)> onStar;
        std::function<void(int)> onPick;
        std::function<void(int)> onToggleExpand;
        std::function<void()> onToggleCollapsed;
        std::function<void(juce::Rectangle<int> screenAnchor)> onHeaderCountClick;

        void paint(juce::Graphics&) override;
        void resized() override;
        void mouseDown(const juce::MouseEvent&) override;
        void mouseDoubleClick(const juce::MouseEvent&) override;
        void mouseDrag(const juce::MouseEvent&) override;
        void mouseUp(const juce::MouseEvent&) override;
        void mouseMove(const juce::MouseEvent&) override;
        void mouseExit(const juce::MouseEvent&) override;
        void mouseWheelMove(const juce::MouseEvent&, const juce::MouseWheelDetails&) override;

    private:
        int rowAt(int y) const;
        int maxScrollY() const noexcept;
        bool hasScrollbar() const noexcept;
        juce::Rectangle<float> scrollbarThumbRect() const noexcept;
        juce::String title;
        std::vector<ListRow> rows;
        int selected = -1;
        int hovered = -1;
        int scrollY = 0;
        bool scrollbarHovered = false;
        bool draggingScrollbar = false;
        bool collapsible = false;
        bool collapsed = false;
        bool chevronHovered = false;
        juce::String headerCountOverride;
        juce::Rectangle<int> headerCountRect;
        bool headerCountHovered = false;
        int scrollDragStartY = 0;
        int scrollDragStartVal = 0;
        static constexpr int headerH = headerHeightPx;
        static constexpr int rowH = 25;
        static constexpr int scrollbarLaneW = 12;
    };

    class PlaySearchField final : public juce::TextEditor, private juce::Timer
    {
    public:
        PlaySearchField();
        std::function<void()> onSyntaxHelp;
        std::function<void()> onSyntaxHelpHide;
        void setSyntaxHelpVisible(bool on) noexcept { syntaxHelpVisible = on; }
        void hideSyntaxHelp();
        void paintOverChildren(juce::Graphics&) override;
        void mouseDown(const juce::MouseEvent&) override;
        void mouseMove(const juce::MouseEvent&) override;
        void mouseExit(const juce::MouseEvent&) override;
        bool keyPressed(const juce::KeyPress&) override;

    private:
        void timerCallback() override;
        static constexpr int magnifierWidth = 26;
        static constexpr int syntaxHelpDelayMs = 420;
        bool hoverWaiting = false;
        bool syntaxHelpVisible = false;
    };

    class FilterChipButton final : public juce::TextButton
    {
    public:
        std::function<void()> onRightClick;
        void mouseDown(const juce::MouseEvent& e) override
        {
            if (e.mods.isPopupMenu() && onRightClick != nullptr)
            {
                onRightClick();
                return;
            }
            juce::TextButton::mouseDown(e);
        }
    };

    void runQuery();
    void openFileLimitPopoverAt(juce::Rectangle<int> screenAnchor);
    void applyFolderIndex(const FolderIndex& idx);
    void rebuildLibraryRows(bool preserveScroll);
    void rebuildFavoriteRows(bool preserveScroll);
    void updateFilesHeaderCount();
    const std::set<juce::String>* findFolderChildren(const juce::String& path) const;
    void appendFolderRows(std::vector<ListRow>& rows, const juce::String& path, int depth, int& sel,
                          const std::set<juce::String>& expandedSet, bool trackSelection);
    void expandAncestorsOf(const juce::String& path);
    void updateFilterChips();
    void updateSearchClearVisibility();
    void openReadOnlyCatalog();
    void timerCallback() override;
    int64_t observedVersion = -1;
    int splitterAt(juce::Point<int> p) const noexcept;

    juce::File dbFile;
    juce::File settingsPath;
    AppSettings settings;
    std::unique_ptr<Database> db;
    std::unique_ptr<SampleRepository> repo;
    std::unique_ptr<FolderIndexRunner> folderRunner;
    std::unique_ptr<LibraryQueryRunner> queryRunner;

    PlaySearchField searchField;
    juce::TextButton searchClearBtn;
    juce::TextButton starFilterBtn;
    FilterChipButton tagsFilterBtn;
    FilterChipButton typeFilterBtn;
    FilterChipButton showFilterBtn;

    SectionList librariesList { "Libraries" };
    SectionList favoritesList { "Favorites" };
    SectionList filesList { "Files" };

    FolderIndex cachedFolderIndex;
    std::set<juce::String> expandedFolders;
    std::set<juce::String> expandedFavoriteFolders;
    bool activeFromFavorites = false;
    std::vector<Tag> cachedTags;
    juce::StringArray cachedTypes;
    bool hasUcsColumns = false;

    juce::String activeFolder;
    bool starredOnly = false;
    std::vector<int64_t> selectedTagIds;
    juce::String selectedType;
    juce::StringArray selectedCategories;
    juce::String selectedCategoryLabel;
    FilterOptions filterOpts;
    int maxDisplayFiles = 500;

    float libFraction = 0.28f;
    float favFraction = 0.22f;
    juce::Rectangle<int> splitter1Rect, splitter2Rect;
    int hoveredSplitter = 0;  // 0=none, 1=lib/fav, 2=fav/files
    int draggingSplitter = 0;
    int dragStartY = 0;
    int dragStartLibH = 0;
    int dragStartFavH = 0;
    int dragAvailH = 1;

    juce::String selectedFilePath;
    juce::String statusText { "Catalog not found" };
    uint64_t nextQueryGen = 1;
};

} // namespace sonicator::play
