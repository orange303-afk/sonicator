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
// Search + Star filter, Tags/Type/Category filter chips, movable splitters between
// expandable LIBRARIES folder tree, FAVORITES list, and virtualized FILES list.
// Strictly read-only against Sonicator's live SQLite catalog.
class PlayBrowserPanel final : public juce::Component
{
public:
    PlayBrowserPanel(const juce::File& databaseFile, const juce::File& settingsFile);
    ~PlayBrowserPanel() override;

    void refreshCatalog();
    void stepSample(int delta);
    void setSelectedFilePath(const juce::String& path);
    void setSearchAndFolder(const juce::String& folder, const juce::String& search, bool starredOnly);
    void setFilters(const juce::String& folder, const juce::String& search, bool starredOnly,
                    const std::vector<int64_t>& tagIds, const juce::String& type,
                    const juce::StringArray& categories, const juce::String& categoryLabel);
    void setSplitterFractions(float libFrac, float favFrac);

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
    void openCategoryPopover();
    bool toggleFolderExpanded(const juce::String& folderPath);
    int libraryRowCount() const noexcept { return librariesList.rowCount(); }
    juce::TextButton& tagsButton() noexcept { return tagsFilterBtn; }
    juce::TextButton& typeButton() noexcept { return typeFilterBtn; }
    juce::TextButton& categoryButton() noexcept { return categoryFilterBtn; }
    juce::TextEditor& searchEditor() noexcept { return searchField; }
    juce::TextButton& searchClearButton() noexcept { return searchClearBtn; }
    void populateFilesForTest(const std::vector<std::pair<juce::String, juce::String>>& items);
    int filesScrollOffset() const noexcept { return filesList.scrollOffset(); }
    juce::Rectangle<int> filesScrollbarBounds() const noexcept { return filesList.scrollbarLaneRect().translated(filesList.getX(), filesList.getY()); }
    juce::Component& filesListComponent() noexcept { return filesList; }

    std::function<void(const juce::File&)> onSampleSelected;
    std::function<void()> onFilterChanged;
    std::function<void(float libFrac, float favFrac)> onLayoutChanged;
    std::function<void(std::unique_ptr<juce::Component>, juce::Rectangle<int> screenAnchor, int w, int h)> onShowPopover;
    std::function<void()> onDismissPopover;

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
    };

    class SectionList final : public juce::Component
    {
    public:
        explicit SectionList(const juce::String& headerTitle);
        void setRows(std::vector<ListRow> nextRows, int selectedIndex, bool preserveScroll = false);
        void setSelectedIndex(int idx);
        int selectedIndex() const noexcept { return selected; }
        int rowCount() const noexcept { return (int) rows.size(); }
        const ListRow* row(int idx) const;
        void ensureVisible(int idx);
        int scrollOffset() const noexcept { return scrollY; }
        juce::Rectangle<int> scrollbarLaneRect() const noexcept;

        std::function<void(int)> onPick;
        std::function<void(int)> onToggleExpand;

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
        int scrollDragStartY = 0;
        int scrollDragStartVal = 0;
        static constexpr int headerH = 26;
        static constexpr int rowH = 25;
        static constexpr int scrollbarLaneW = 12;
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
    void applyFolderIndex(const FolderIndex& idx);
    void rebuildLibraryRows(bool preserveScroll);
    void appendFolderRows(std::vector<ListRow>& rows, const juce::String& path, int depth, int& sel);
    void expandAncestorsOf(const juce::String& path);
    void updateFilterChips();
    void updateSearchClearVisibility();
    void openReadOnlyCatalog();
    int splitterAt(juce::Point<int> p) const noexcept;

    juce::File dbFile;
    juce::File settingsPath;
    AppSettings settings;
    std::unique_ptr<Database> db;
    std::unique_ptr<SampleRepository> repo;
    std::unique_ptr<FolderIndexRunner> folderRunner;
    std::unique_ptr<LibraryQueryRunner> queryRunner;

    juce::TextEditor searchField;
    juce::TextButton searchClearBtn;
    juce::TextButton starFilterBtn;
    FilterChipButton tagsFilterBtn;
    FilterChipButton typeFilterBtn;
    FilterChipButton categoryFilterBtn;

    SectionList librariesList { "Libraries" };
    SectionList favoritesList { "Favorites" };
    SectionList filesList { "Files" };

    FolderIndex cachedFolderIndex;
    std::set<juce::String> expandedFolders;
    std::vector<Tag> cachedTags;
    juce::StringArray cachedTypes;
    bool hasUcsColumns = false;

    juce::String activeFolder;
    bool starredOnly = false;
    std::vector<int64_t> selectedTagIds;
    juce::String selectedType;
    juce::StringArray selectedCategories;
    juce::String selectedCategoryLabel;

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
