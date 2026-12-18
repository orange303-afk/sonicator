#pragma once
#include "CatalogSource.h"
#include "ReaperHost.h"
#include "SampleList.h"
#include "WaveformStrip.h"
#include "core/database/LibraryQuery.h"
#include "core/export/ExternalFileDrag.h"
#include "core/export/SelectionExporter.h"
#include "ui/library/FolderTree.h"
#include "ui/shell/PanelSplitter.h"
#include <juce_gui_basics/juce_gui_basics.h>

namespace sonicator::rea
{
class MultiDragGhost;

// The docked browser: search, filters, folders, the compact list and the selected sample's
// waveform. Everything the application owns as a job (scan, tag, convert, edit) stays there; this
// panel reads one catalog and hands files to REAPER.
class BrowserPanel final : public juce::Component, private juce::MultiTimer
{
public:
    BrowserPanel();
    ~BrowserPanel() override;

    void paint(juce::Graphics&) override;
    void resized() override;
    // Diagnostics for a dock that swallows input: with REASONICATOR_LOG set, every click and key that
    // reaches JUCE is recorded with the component and position it landed on.
    void mouseDown(const juce::MouseEvent&) override;
    bool keyPressed(const juce::KeyPress&) override;
    bool keyStateChanged(bool isKeyDown) override;
    void focusSearch();
    // Called when the window is hidden: preview audio must not outlive the visible panel.
    void windowHidden();

private:
    void openCatalog();
    void refreshFolders();
    void refreshRows(bool reset);
    void requestPage();
    void scheduleQuery(int delayMs = 250);
    void applyFilterChange();
    void showFiltersMenu();
    void showHistoryMenu();
    void rememberSearch(const juce::String& text);
    void togglePreview();
    void playSelected(double start);
    void updateTransport();
    void updateStatus();
    void insertSamplesWithMode(const juce::StringArray& paths, rea::MultiInsertMode mode,
                               std::optional<rea::DropTarget> target = std::nullopt);
    void showMultiInsertDialog(const juce::StringArray& paths, rea::DropTarget target,
                               juce::Point<int> dropScreenPos);
    void showRowContextMenu(const std::vector<SampleRecord>& rows, juce::Point<int> screenPos);
    void saveLayout();
    void timerCallback(int timerId) override;
    void layoutBlocks();
    int treeLimit() const;

    CatalogSource catalog;
    juce::TextEditor search;
    juce::TextButton historyButton { "History" }, filtersButton { "Filters" };
    juce::TextButton helpButton { "?" };
    juce::TextButton playButton { "Play" }, stopButton { "Stop" };
    juce::ToggleButton autoPlay { "Auto Play" };
    juce::ToggleButton hideEmpty { "Hide empty and unsupported" };
    juce::Label previewVolumeLabel { {}, "Volume" };
    juce::Slider previewVolume { juce::Slider::LinearHorizontal, juce::Slider::TextBoxRight };
    juce::Label statusLabel, nowPlaying;
    FolderTree tree;
    PanelSplitter treeSplitter { PanelSplitter::Axis::rows, "reasonicator-tree" };
    PanelSplitter previewSplitter { PanelSplitter::Axis::rows, "reasonicator-preview" };
    SampleList list;
    WaveformStrip wave;
    SelectionExporter selectionExporter { ExternalFileDrag::dragCacheFolder().getChildFile("reasonicator") };

    LibraryFilter filter;
    int total = 0;
    int requestedOffset = 0;
    bool queryPending = false;
    bool pageInFlight = false;
    bool refreshAfterPage = false;
    bool pageAppend = false;
    bool layoutLoaded = false;
    int treeHeight = 180, previewHeight = 180;
    int dragStartTree = 180, dragStartPreview = 180;
    juce::StringArray searchHistory;
    juce::String previewPath;
    std::unique_ptr<MultiDragGhost> dragGhost;
};
} // namespace sonicator::rea
