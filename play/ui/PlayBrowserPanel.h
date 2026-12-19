#pragma once
#include "core/database/Database.h"
#include "core/database/SampleRepository.h"
#include "core/settings/AppSettings.h"
#include "ui/library/FolderIndexRunner.h"
#include "ui/library/LibraryQueryRunner.h"
#include <juce_gui_basics/juce_gui_basics.h>
#include <functional>
#include <memory>
#include <vector>

namespace sonicator::play {

// Left sidebar matching the Figma sketch:
// Search + Star filter, LIBRARIES tree, FAVORITES list, and fast virtualized FILES list.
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

    juce::String currentFolder() const { return activeFolder; }
    juce::String currentSearch() const { return searchField.getText(); }
    bool isStarredOnly() const { return starredOnly; }
    bool catalogIsOpen() const noexcept { return repo != nullptr; }
    juce::String catalogStatus() const { return statusText; }

    std::function<void(const juce::File&)> onSampleSelected;
    std::function<void()> onFilterChanged;

    void paint(juce::Graphics&) override;
    void resized() override;
    bool keyPressed(const juce::KeyPress&) override;

private:
    struct ListRow { juce::String title; juce::String badge; juce::String path; bool starred = false; };

    class SectionList final : public juce::Component
    {
    public:
        SectionList(const juce::String& headerTitle);
        void setRows(std::vector<ListRow> nextRows, int selectedIndex);
        void setSelectedIndex(int idx);
        int selectedIndex() const noexcept { return selected; }
        int rowCount() const noexcept { return (int) rows.size(); }
        const ListRow* row(int idx) const;
        void ensureVisible(int idx);

        std::function<void(int)> onPick;

        void paint(juce::Graphics&) override;
        void mouseDown(const juce::MouseEvent&) override;
        void mouseMove(const juce::MouseEvent&) override;
        void mouseExit(const juce::MouseEvent&) override;
        void mouseWheelMove(const juce::MouseEvent&, const juce::MouseWheelDetails&) override;

    private:
        int rowAt(int y) const;
        juce::String title;
        std::vector<ListRow> rows;
        int selected = -1;
        int hovered = -1;
        int scrollY = 0;
        static constexpr int headerH = 26;
        static constexpr int rowH = 25;
    };

    void runQuery();
    void applyFolderIndex(const FolderIndex& idx);
    void openReadOnlyCatalog();

    juce::File dbFile;
    juce::File settingsPath;
    AppSettings settings;
    std::unique_ptr<Database> db;
    std::unique_ptr<SampleRepository> repo;
    std::unique_ptr<FolderIndexRunner> folderRunner;
    std::unique_ptr<LibraryQueryRunner> queryRunner;

    juce::TextEditor searchField;
    juce::TextButton starFilterBtn;
    SectionList librariesList { "Libraries" };
    SectionList favoritesList { "Favorites" };
    SectionList filesList { "Files" };

    juce::String activeFolder;
    bool starredOnly = false;
    juce::String selectedFilePath;
    juce::String statusText { "Catalog not found" };
    uint64_t nextQueryGen = 1;
};

} // namespace sonicator::play
