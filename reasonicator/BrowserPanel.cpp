#include "BrowserPanel.h"
#include "AboutPopup.h"
#include "DragOut.h"
#include "ReaperHost.h"
#include "core/settings/AppSettings.h"
#include "core/smart/NameHeuristics.h"
#include "ui/shell/StudioControls.h"
#include "ui/shell/Theme.h"
#include <algorithm>

namespace sonicator::rea
{
namespace
{
constexpr int headerHeight = 32;
constexpr int statusHeight = 18;
constexpr int splitterHeight = 6;
constexpr int transportHeight = 26;
constexpr int volumeHeight = 24;
constexpr int pageSize = 400;
constexpr int catalogTimer = 1;
constexpr int playbackTimer = 2;

juce::String countText(int shown, int total)
{
    if (total <= 0) return {};
    if (shown >= total) return juce::String(total) + " samples";
    return juce::String(shown) + " of " + juce::String(total) + " samples";
}
} // namespace

class MultiDragGhost final : public juce::Component
{
public:
    MultiDragGhost()
    {
        setOpaque(false);
        setInterceptsMouseClicks(false, false);
        setAlwaysOnTop(true);
        addToDesktop(juce::ComponentPeer::windowIsTemporary
                     | juce::ComponentPeer::windowIgnoresMouseClicks
                     | juce::ComponentPeer::windowIgnoresKeyPresses);
        setVisible(true);
    }

    void update(int count, const rea::DropTarget& target, juce::Point<int> screenPos)
    {
        overReaper = target.overReaper;
        title = juce::String(count) + " samples";
        if (overReaper)
            subtitle = target.trackIndex >= 0
                ? ("Drop on Track " + juce::String(target.trackIndex + 1))
                : juce::String("Drop to create track(s)");
        else
            subtitle = "Drag onto a REAPER track";

        const auto titleFont = fonts::font(12.0f, fonts::Weight::semiBold);
        const auto subFont = fonts::font(10.5f);
        const int width = juce::jlimit(165, 250,
                                       juce::jmax(juce::GlyphArrangement::getStringWidthInt(titleFont, title),
                                                  juce::GlyphArrangement::getStringWidthInt(subFont, subtitle))
                                           + 24);
        constexpr int height = 44;
        juce::Point<int> topLeft(screenPos.x + 16, screenPos.y + 18);
        if (const auto* display = juce::Desktop::getInstance().getDisplays().getDisplayForPoint(screenPos))
        {
            const auto area = display->userArea.reduced(4);
            if (topLeft.x + width > area.getRight()) topLeft.x = screenPos.x - width - 12;
            if (topLeft.y + height > area.getBottom()) topLeft.y = screenPos.y - height - 12;
        }
        setBounds(topLeft.x, topLeft.y, width, height);
        repaint();
    }

    void paint(juce::Graphics& g) override
    {
        auto bounds = getLocalBounds().toFloat().reduced(0.75f);
        g.setColour(theme::panel.withAlpha(0.95f));
        g.fillRoundedRectangle(bounds, 6.0f);
        g.setColour(overReaper ? theme::accent : theme::line);
        g.drawRoundedRectangle(bounds, 6.0f, 1.25f);

        auto text = getLocalBounds().reduced(10, 6);
        g.setColour(theme::text);
        g.setFont(fonts::font(12.0f, fonts::Weight::semiBold));
        g.drawFittedText(title, text.removeFromTop(17), juce::Justification::centredLeft, 1);
        g.setColour(overReaper ? theme::accent : theme::muted);
        g.setFont(fonts::font(10.5f));
        g.drawFittedText(subtitle, text, juce::Justification::centredLeft, 1);
    }

private:
    bool overReaper = false;
    juce::String title, subtitle;
};

BrowserPanel::BrowserPanel()
{
    const auto settings = SettingsStore(AppSettings::defaultSettingsFile()).load();
    treeHeight = settings.reasonicatorLayout.treeHeight;
    previewHeight = settings.reasonicatorLayout.previewHeight;
    searchHistory = settings.reasonicatorLayout.searchHistory;
    list.setMetadataVisible(settings.reasonicatorLayout.showMetadata);

    search.setTextToShowWhenEmpty("Search the library", theme::muted);
    search.setFont(fonts::font(12.5f));
    search.setJustification(juce::Justification::centredLeft);
    search.setIndents(8, 0);
    search.onTextChange = [this]
    {
        filter.text = search.getText();
        scheduleQuery();
    };
    search.onReturnKey = [this]
    {
        rememberSearch(search.getText());
        scheduleQuery(0);
    };
    addAndMakeVisible(search);

    historyButton.setTooltip("Recent searches");
    historyButton.onClick = [this] { showHistoryMenu(); };
    addAndMakeVisible(historyButton);

    filtersButton.setTooltip("Filter the list");
    filtersButton.onClick = [this] { showFiltersMenu(); };
    addAndMakeVisible(filtersButton);

    helpButton.setTooltip("About SONICATOR");
    helpButton.onClick = [this] { showAboutPopup(helpButton, getWidth(), getHeight()); };
    addAndMakeVisible(helpButton);

    statusLabel.setFont(fonts::font(10.5f));
    statusLabel.setColour(juce::Label::textColourId, theme::muted);
    statusLabel.setJustificationType(juce::Justification::centredLeft);
    addAndMakeVisible(statusLabel);

    tree.setFolderAliases(settings.folderAliases);
    tree.setFavoritesSection(true, settings.favoriteFolders);
    tree.onFolder = [this](juce::String path)
    {
        filter.folder = path;
        filter.starredOnly = false;
        applyFilterChange();
    };
    tree.onFavoritesSelected = [this]
    {
        filter.folder.clear();
        filter.starredOnly = true;
        applyFilterChange();
    };
    addAndMakeVisible(tree);

    treeSplitter.getPreferred = [this] { return juce::jmax(0, tree.getHeight()); };
    treeSplitter.onDragBegin = [this](int current) { dragStartTree = current; };
    treeSplitter.onDrag = [this](int delta)
    {
        treeHeight = juce::jmax(0, dragStartTree + delta);
        layoutBlocks();
    };
    treeSplitter.onCommit = [this] { saveLayout(); };
    // Double-click folds the tree away and brings it back at its remembered height.
    treeSplitter.onReset = [this]
    {
        treeHeight = treeHeight == 0 ? 180 : 0;
        layoutBlocks();
        saveLayout();
    };
    addAndMakeVisible(treeSplitter);

    previewSplitter.getPreferred = [this] { return wave.getHeight() + transportHeight + volumeHeight; };
    previewSplitter.onDragBegin = [this](int current) { dragStartPreview = current; };
    previewSplitter.onDrag = [this](int delta)
    {
        previewHeight = juce::jmax(90, dragStartPreview - delta);
        layoutBlocks();
    };
    previewSplitter.onCommit = [this] { saveLayout(); };
    addAndMakeVisible(previewSplitter);

    list.onCursorChanged = [this](const SampleRecord* sample)
    {
        const auto path = sample != nullptr ? sample->filePath : juce::String();
        if (path == previewPath) return;
        // A different file is a different sound: the previous preview would be a lie.
        rea::previewStop();
        previewPath = path;
        wave.setFile(path);
        if (sample != nullptr)
            nowPlaying.setText(sample->fileName, juce::dontSendNotification);
        if (autoPlay.getToggleState() && isShowing() && sample != nullptr)
            playSelected(0.0);
        updateTransport();
    };
    list.onStarToggled = [this](const std::vector<int64_t>& ids, bool starred)
    {
        if (! catalog.writable())
        {
            statusLabel.setText("The library is read-only; change favorites in SONICATOR.",
                                juce::dontSendNotification);
            return;
        }
        catalog.setStarred(ids, starred);
        list.setStarredInPlace(ids, starred);
        if (filter.starredOnly && ! starred) applyFilterChange();
    };
    list.onAudition = [this] { togglePreview(); };
    list.onInsert = [this](const SampleRecord& sample)
    {
        const auto error = rea::insertAtPlayhead(sample.filePath);
        if (error.isNotEmpty()) statusLabel.setText(error, juce::dontSendNotification);
        else updateStatus();
    };
    list.onDragStarted = [this](const juce::StringArray& paths) { dragOut(paths, &list); };
    list.onMultiDragMove = [this](int count, juce::Point<int> screenPos)
    {
        if (count <= 0)
        {
            dragGhost.reset();
            updateStatus();
            return;
        }
        const auto target = rea::probeDropTarget(screenPos);
        if (dragGhost == nullptr) dragGhost = std::make_unique<MultiDragGhost>();
        dragGhost->update(count, target, screenPos);
        statusLabel.setText(target.overReaper
                                ? (target.trackIndex >= 0
                                       ? "Drop " + juce::String(count) + " samples on Track "
                                             + juce::String(target.trackIndex + 1)
                                       : "Drop " + juce::String(count) + " samples to insert")
                                : "Drag " + juce::String(count) + " samples onto a REAPER track...",
                            juce::dontSendNotification);
    };
    list.onMultiDragFinished = [this](const juce::StringArray& paths, juce::Point<int> screenPos)
    {
        dragGhost.reset();
        const auto target = rea::probeDropTarget(screenPos);
        if (target.overReaper) showMultiInsertDialog(paths, target, screenPos);
    };
    list.onContextMenu = [this](const std::vector<SampleRecord>& rows, juce::Point<int> screenPos)
    {
        showRowContextMenu(rows, screenPos);
    };
    list.onNearEnd = [this]
    {
        if ((int) list.rowCount() >= total) return;
        pageAppend = true;
        requestPage();
    };
    addAndMakeVisible(list);

    playButton.setTooltip("Play the selected sample through REAPER");
    playButton.onClick = [this] { togglePreview(); };
    addAndMakeVisible(playButton);
    stopButton.setTooltip("Stop the preview");
    stopButton.onClick = [this] { rea::previewStop(); updateTransport(); };
    addAndMakeVisible(stopButton);

    autoPlay.setToggleState(settings.reasonicatorLayout.autoPlay, juce::dontSendNotification);
    autoPlay.setTooltip("Automatically play a sample when selected");
    autoPlay.onClick = [this] { saveLayout(); };
    addAndMakeVisible(autoPlay);

    hideEmpty.setToggleState(settings.reasonicatorLayout.hideEmpty, juce::dontSendNotification);
    hideEmpty.setTooltip("Hide silent files and files marked unsupported or invalid by SONICATOR");
    hideEmpty.onClick = [this]
    {
        filter.hideEmpty = hideEmpty.getToggleState();
        saveLayout();
        applyFilterChange();
    };
    addAndMakeVisible(hideEmpty);

    nowPlaying.setFont(fonts::font(11.5f, fonts::Weight::medium));
    nowPlaying.setColour(juce::Label::textColourId, theme::text);
    nowPlaying.setJustificationType(juce::Justification::centredLeft);
    addAndMakeVisible(nowPlaying);

    addAndMakeVisible(wave);

    // A recursive listener: the panel itself never receives a click that lands on a child, and the
    // question "does anything reach JUCE inside the docker" is answered by seeing the child too.
    addMouseListener(this, true);
    previewVolumeLabel.setFont(fonts::font(11.0f));
    previewVolumeLabel.setColour(juce::Label::textColourId, theme::muted);
    addAndMakeVisible(previewVolumeLabel);
    previewVolume.setTitle("Preview volume");
    previewVolume.setRange(-60.0, 0.0, 0.5);
    previewVolume.setTextBoxStyle(juce::Slider::TextBoxRight, true, 64, 18);
    previewVolume.setTextValueSuffix(" dB");
    previewVolume.textFromValueFunction = [](double db)
    {
        return db <= -60.0 ? juce::String("Mute") : juce::String(db, 1) + " dB";
    };
    previewVolume.setDoubleClickReturnValue(true, 0.0);
    previewVolume.setValue(settings.reasonicatorLayout.previewVolumeDb, juce::dontSendNotification);
    rea::setPreviewGain(juce::Decibels::decibelsToGain(previewVolume.getValue(), -60.0));
    previewVolume.onValueChange = [this]
    {
        rea::setPreviewGain(juce::Decibels::decibelsToGain(previewVolume.getValue(), -60.0));
        if (! previewVolume.isMouseButtonDown(true)) saveLayout();
    };
    previewVolume.onDragEnd = [this] { saveLayout(); };
    addAndMakeVisible(previewVolume);

    wave.setDescription("Drag to select a range. Drag the highlighted range into REAPER.");
    wave.onSelectionChanged = [this](selection::Range range)
    {
        if (range.valid() && previewPath.isNotEmpty())
        {
            selectionExporter.prepare(juce::File(previewPath), range.start, range.end);
            statusLabel.setText(selection::formatRange(range), juce::dontSendNotification);
        }
        else
        {
            selectionExporter.cancel();
            updateStatus();
        }
    };
    wave.onAuditionStartChanged = [this](double start)
    {
        if (! autoPlay.getToggleState() || ! isShowing()) return;
        if (! rea::seekPreview(start)) playSelected(start);
        else updateTransport();
    };
    wave.onDragSelection = [this]
    {
        const auto state = selectionExporter.state();
        if (! state.isReady())
        {
            statusLabel.setText(state.status == SelectionExporter::Status::failed
                                    ? state.error : juce::String("Preparing selection. Drag again when ready."),
                                juce::dontSendNotification);
            return;
        }
        // Use a real file drag. A cancelled gesture must never insert anything at the edit cursor.
        juce::DragAndDropContainer::performExternalDragDropOfFiles(
            { state.file.getFullPathName() }, false, &wave);
    };

    openCatalog();
    layoutBlocks();
    updateTransport();
    startTimer(catalogTimer, 1000);
}

BrowserPanel::~BrowserPanel()
{
    dragGhost.reset();
    removeMouseListener(this);
    rea::previewStop();
}

void BrowserPanel::mouseDown(const juce::MouseEvent& event)
{
    if (auto* peer = getPeer(); peer != nullptr && ! peer->isFocused())
        peer->grabFocus();
    const auto* target = event.eventComponent;
    rea::log("click x=" + juce::String(juce::roundToInt(event.position.x))
             + " y=" + juce::String(juce::roundToInt(event.position.y))
             + " on=" + (target != nullptr ? target->getName() : juce::String("<none>"))
             + " type=" + (target != nullptr ? target->getComponentID() : juce::String("<none>"))
             + " modal=" + (juce::Component::getCurrentlyModalComponent() != nullptr ? "yes" : "no")
             + " active=" + (isShowing() ? "shown" : "hidden"));
}

bool BrowserPanel::keyPressed(const juce::KeyPress& key)
{
    rea::log("key " + key.getTextDescription());
    return search.hasKeyboardFocus(true);
}

bool BrowserPanel::keyStateChanged(bool isKeyDown)
{
    juce::ignoreUnused(isKeyDown);
    return hasKeyboardFocus(true);
}

void BrowserPanel::paint(juce::Graphics& g)
{
    g.fillAll(theme::background);
    if (catalog.isReady()) return;

    // A window that cannot open the catalog says why, in the place the list would be. It never
    // offers to create or repair the file: only the application owns the library.
    auto area = getLocalBounds().reduced(18);
    g.setColour(theme::text);
    g.setFont(fonts::font(13.0f, fonts::Weight::semiBold));
    g.drawFittedText("SONICATOR library", area.removeFromTop(24),
                     juce::Justification::centredLeft, 1);
    g.setColour(theme::muted);
    g.setFont(fonts::font(12.0f));
    g.drawFittedText(catalog.message(), area.removeFromTop(juce::jmax(0, getHeight() - 70)),
                     juce::Justification::topLeft, 8);
}

void BrowserPanel::resized()
{
    layoutBlocks();
}

int BrowserPanel::treeLimit() const
{
    return juce::jmax(0, getHeight() - statusHeight - headerHeight - splitterHeight * 2 - 200);
}

void BrowserPanel::layoutBlocks()
{
    const bool ready = catalog.isReady();
    search.setVisible(ready);
    historyButton.setVisible(ready);
    helpButton.setVisible(ready);
    filtersButton.setVisible(ready);
    tree.setVisible(ready);
    treeSplitter.setVisible(ready);
    previewSplitter.setVisible(ready);
    list.setVisible(ready);
    wave.setVisible(ready);
    playButton.setVisible(ready);
    stopButton.setVisible(ready);
    autoPlay.setVisible(ready);
    hideEmpty.setVisible(ready);
    previewVolumeLabel.setVisible(ready);
    previewVolume.setVisible(ready);
    nowPlaying.setVisible(ready);
    statusLabel.setVisible(ready);
    if (! ready) return;

    auto area = getLocalBounds();
    auto header = area.removeFromTop(headerHeight).reduced(6, 4);
    const int buttonWidth = 62;
    const int helpWidth = 24;
    search.setBounds(header.removeFromLeft(
        juce::jmax(80, header.getWidth() - buttonWidth * 2 - helpWidth - 12)));
    header.removeFromLeft(4);
    filtersButton.setBounds(header.removeFromLeft(buttonWidth));
    header.removeFromLeft(4);
    historyButton.setBounds(header.removeFromLeft(juce::jmax(40, header.getWidth() - helpWidth - 4)));
    header.removeFromLeft(4);
    helpButton.setBounds(header.removeFromLeft(helpWidth));

    auto status = area.removeFromTop(statusHeight).reduced(8, 0);
    hideEmpty.setBounds(status.removeFromRight(183));
    statusLabel.setBounds(status);

    // Sacrifice order for a short docker: the folder tree goes first, then the waveform. The list
    // itself keeps at least 96 px, because finding a sample is what the dock exists for.
    const int height = area.getHeight();
    const int room = height - splitterHeight * 2;
    const int listMinimum = 96;
    int treeH = 0, previewH = 0;
    if (treeHeight > 0 && room - listMinimum - 96 >= 60)
        treeH = juce::jmin(treeHeight, juce::jmax(60, room - listMinimum - 96));
    if (previewHeight > 0 && room - treeH - listMinimum >= 74)
        previewH = juce::jmin(previewHeight, juce::jmax(74, room - treeH - listMinimum));
    const int listH = juce::jmax(0, room - treeH - previewH);

    const bool hasPreview = previewH >= 74;
    wave.setVisible(hasPreview);
    playButton.setVisible(hasPreview);
    stopButton.setVisible(hasPreview);
    autoPlay.setVisible(hasPreview);
    previewVolumeLabel.setVisible(hasPreview);
    previewVolume.setVisible(hasPreview);
    nowPlaying.setVisible(hasPreview);

    if (treeH > 0)
    {
        tree.setBounds(area.removeFromTop(treeH));
        tree.setVisible(true);
    }
    else
    {
        tree.setBounds({});
        tree.setVisible(false);
    }
    treeSplitter.setBounds(area.removeFromTop(splitterHeight));
    list.setBounds(area.removeFromTop(listH));
    previewSplitter.setVisible(hasPreview);
    if (! hasPreview) { wave.setBounds({}); return; }
    previewSplitter.setBounds(area.removeFromTop(splitterHeight));

    auto previewArea = area;
    auto transport = previewArea.removeFromTop(transportHeight).reduced(6, 2);
    playButton.setBounds(transport.removeFromLeft(48));
    transport.removeFromLeft(4);
    stopButton.setBounds(transport.removeFromLeft(42));
    transport.removeFromLeft(4);
    autoPlay.setBounds(transport.removeFromLeft(86));
    transport.removeFromLeft(8);
    nowPlaying.setBounds(transport);
    auto volumeRow = previewArea.removeFromBottom(volumeHeight).reduced(6, 1);
    previewVolumeLabel.setBounds(volumeRow.removeFromLeft(53));
    previewVolume.setBounds(volumeRow);
    wave.setBounds(previewArea);
}

void BrowserPanel::focusSearch()
{
    search.grabKeyboardFocus();
    search.selectAll();
}

void BrowserPanel::windowHidden()
{
    dragGhost.reset();
    rea::previewStop();
    updateTransport();
}

void BrowserPanel::openCatalog()
{
    catalog.open();
    filter = {};
    filter.hideEmpty = hideEmpty.getToggleState();
    list.clear();
    wave.clear();
    previewPath.clear();
    nowPlaying.setText({}, juce::dontSendNotification);
    updateStatus();
    if (! catalog.isReady()) { repaint(); return; }
    refreshFolders();
    scheduleQuery(0);
}

void BrowserPanel::refreshFolders()
{
    const auto settings = SettingsStore(AppSettings::defaultSettingsFile()).load();
    tree.setFolderAliases(settings.folderAliases);
    tree.setFavoritesSection(true, settings.favoriteFolders);
    if (auto* repo = catalog.repository())
    {
        FolderIndexRequest inputs;
        inputs.roots = repo->roots();
        inputs.ignored = repo->ignoredPaths();
        inputs.showAllSamples = true;
        juce::Component::SafePointer<BrowserPanel> safe(this);
        catalog.folders()->request(std::move(inputs), [safe](FolderIndex index)
        {
            if (safe == nullptr) return;
            safe->tree.applyIndex(std::move(index), true);
        });
    }
}

void BrowserPanel::scheduleQuery(int delayMs)
{
    queryPending = true;
    if (delayMs <= 0) { queryPending = false; applyFilterChange(); return; }
    juce::Component::SafePointer<BrowserPanel> safe(this);
    juce::Timer::callAfterDelay(delayMs, [safe]
    {
        if (safe == nullptr) return;
        safe->queryPending = false;
        safe->applyFilterChange();
    });
}

void BrowserPanel::applyFilterChange()
{
    pageAppend = false;
    requestedOffset = 0;
    filtersButton.setButtonText(filter.hasTextOrTagFilter() || filter.folder.isNotEmpty()
                                    ? "Filters *" : "Filters");
    refreshRows(true);
}

void BrowserPanel::refreshRows(bool reset)
{
    if (! catalog.isReady()) return;
    if (reset)
    {
        if (pageInFlight)
        {
            refreshAfterPage = true;
            return;
        }
        requestedOffset = 0;
        pageAppend = false;
    }
    requestPage();
}

void BrowserPanel::requestPage()
{
    if (! catalog.isReady()) return;
    if (pageInFlight) return;
    pageInFlight = true;
    const bool append = pageAppend;
    juce::Component::SafePointer<BrowserPanel> safe(this);
    catalog.query(filter, requestedOffset, pageSize, [safe, append](CatalogSource::Page page)
    {
        if (safe == nullptr) return;
        safe->pageInFlight = false;
        if (std::exchange(safe->refreshAfterPage, false))
        {
            safe->refreshRows(true);
            return;
        }
        // An append that raced a filter change is dropped: the panel is already showing a new list.
        if (append && safe->list.rowCount() != safe->requestedOffset) return;
        safe->total = page.total;
        if (append) safe->list.appendRows(std::move(page.samples), std::move(page.smart));
        else safe->list.setRows(std::move(page.samples), std::move(page.smart));
        safe->requestedOffset = safe->list.rowCount();
        safe->updateStatus();
        safe->list.repaint();
    });
}

void BrowserPanel::updateStatus()
{
    if (! catalog.isReady())
    {
        statusLabel.setText({}, juce::dontSendNotification);
        return;
    }
    statusLabel.setText(countText(list.rowCount(), total), juce::dontSendNotification);
}

void BrowserPanel::insertSamplesWithMode(const juce::StringArray& paths, rea::MultiInsertMode mode,
                                         std::optional<rea::DropTarget> target)
{
    const auto error = rea::insertMultiple(paths, mode, target);
    if (error.isNotEmpty()) statusLabel.setText(error, juce::dontSendNotification);
    else updateStatus();
}

void BrowserPanel::showMultiInsertDialog(const juce::StringArray& paths, rea::DropTarget target,
                                         juce::Point<int> dropScreenPos)
{
    juce::Component::SafePointer<BrowserPanel> safe(this);
    auto* window = new juce::AlertWindow("Insert " + juce::String(paths.size()) + " samples",
                                         "How should the selected samples be placed in REAPER?",
                                         juce::MessageBoxIconType::NoIcon);
    window->setLookAndFeel(&getLookAndFeel());
    window->setAlwaysOnTop(true);
    window->addButton("Sequentially", 1, juce::KeyPress(juce::KeyPress::returnKey));
    window->addButton("Separate tracks", 2);
    window->addButton("Cancel", 0, juce::KeyPress(juce::KeyPress::escapeKey));
    auto bounds = window->getBounds();
    if (const auto* display = juce::Desktop::getInstance().getDisplays().getDisplayForPoint(dropScreenPos))
        bounds = bounds.withCentre(dropScreenPos).constrainedWithin(display->userArea.reduced(8));
    else
        bounds = bounds.withCentre(dropScreenPos);
    window->setBounds(bounds);
    window->enterModalState(true, juce::ModalCallbackFunction::create(
        [safe, paths, target](int result)
        {
            if (safe == nullptr || result == 0) return;
            const auto mode = result == 2
                                  ? rea::MultiInsertMode::separateTracks
                                  : rea::MultiInsertMode::sequential;
            safe->insertSamplesWithMode(paths, mode, target);
        }), true);
}

void BrowserPanel::showRowContextMenu(const std::vector<SampleRecord>& rows, juce::Point<int> screenPos)
{
    if (rows.empty()) return;
    juce::StringArray paths;
    std::vector<int64_t> ids;
    bool allStarred = true;
    for (const auto& row : rows)
    {
        ids.push_back(row.id);
        if (! list.isStarred(row.id)) allStarred = false;
        if (! row.isDiscEntry() && juce::File(row.filePath).existsAsFile())
            paths.add(row.filePath);
    }

    juce::PopupMenu menu;
    if (! paths.isEmpty())
    {
        menu.addItem(1, rows.size() > 1 ? "Insert sequentially (one track)"
                                        : "Insert on selected track");
        menu.addItem(2, rows.size() > 1 ? "Insert on separate tracks"
                                        : "Insert on new track");
        menu.addItem(4, "Load to SONICATOR Play");
    }
    if (catalog.writable() && ! ids.empty())
    {
        if (! paths.isEmpty()) menu.addSeparator();
        menu.addItem(3, allStarred ? "Remove from favorites" : "Add to favorites");
    }
    if (menu.getNumItems() == 0) return;

    juce::Component::SafePointer<BrowserPanel> safe(this);
    menu.showMenuAsync(juce::PopupMenu::Options().withTargetScreenArea({ screenPos.x, screenPos.y, 1, 1 }),
                       [safe, paths, ids, allStarred, screenPos](int result)
                       {
                           if (safe == nullptr || result == 0) return;
                           if (result == 1)
                           {
                               safe->insertSamplesWithMode(paths, rea::MultiInsertMode::sequential);
                           }
                           else if (result == 2)
                           {
                               safe->insertSamplesWithMode(paths, rea::MultiInsertMode::separateTracks);
                           }
                           else if (result == 4 && ! paths.isEmpty())
                           {
                               const auto res = rea::loadSampleInSonicatorPlay(paths[0]);
                               if (res.status == rea::LoadInPlayStatus::pluginNotInstalled)
                               {
                                   auto* dlg = new juce::AlertWindow(
                                       "SONICATOR Play not installed",
                                       "SONICATOR Play (VST3/AU) was not found in REAPER.\n"
                                       "Download and install it, then rescan plug-ins in REAPER Preferences.",
                                       juce::MessageBoxIconType::InfoIcon);
                                   dlg->setLookAndFeel(&safe->getLookAndFeel());
                                   dlg->setAlwaysOnTop(true);
                                   dlg->addButton("Download (GitHub)", 1, juce::KeyPress(juce::KeyPress::returnKey));
                                   dlg->addButton("Gumroad", 2);
                                   dlg->addButton("Cancel", 0, juce::KeyPress(juce::KeyPress::escapeKey));
                                   auto b = dlg->getBounds();
                                   if (const auto* disp = juce::Desktop::getInstance().getDisplays().getDisplayForPoint(screenPos))
                                       b = b.withCentre(screenPos).constrainedWithin(disp->userArea.reduced(8));
                                   else
                                       b = b.withCentre(screenPos);
                                   dlg->setBounds(b);
                                   dlg->enterModalState(true, juce::ModalCallbackFunction::create([](int choice)
                                   {
                                       if (choice == 1)
                                           juce::URL("https://github.com/orange303-afk/sonicator/releases/latest").launchInDefaultBrowser();
                                       else if (choice == 2)
                                           juce::URL("https://ilyaorange.gumroad.com").launchInDefaultBrowser();
                                   }), true);
                               }
                               else if (res.status == rea::LoadInPlayStatus::failed && res.message.isNotEmpty())
                               {
                                   safe->statusLabel.setText(res.message, juce::dontSendNotification);
                               }
                               else
                               {
                                   safe->updateStatus();
                               }
                           }
                           else if (result == 3 && safe->catalog.writable())
                           {
                               const bool next = ! allStarred;
                               safe->catalog.setStarred(ids, next);
                               safe->list.setStarredInPlace(ids, next);
                               if (safe->filter.starredOnly && ! next) safe->applyFilterChange();
                           }
                       });
}

void BrowserPanel::rememberSearch(const juce::String& text)
{
    const auto trimmed = text.trim();
    if (trimmed.isEmpty()) return;
    searchHistory.removeString(trimmed);
    searchHistory.insert(0, trimmed);
    while (searchHistory.size() > 20) searchHistory.remove(searchHistory.size() - 1);
    saveLayout();
}

void BrowserPanel::showHistoryMenu()
{
    if (searchHistory.isEmpty())
    {
        statusLabel.setText("No searches yet", juce::dontSendNotification);
        return;
    }
    juce::PopupMenu menu;
    auto history = searchHistory;
    for (int i = 0; i < history.size(); ++i) menu.addItem(i + 1, history[i]);
    menu.addSeparator();
    menu.addItem(1000, "Clear history");
    juce::Component::SafePointer<BrowserPanel> safe(this);
    menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(historyButton),
                       [safe, history](int result)
    {
        if (safe == nullptr || result == 0) return;
        if (result == 1000)
        {
            safe->searchHistory.clear();
            safe->saveLayout();
            return;
        }
        const int index = result - 1;
        if (index < 0 || index >= history.size()) return;
        safe->search.setText(history[index], juce::dontSendNotification);
        safe->filter.text = history[index];
        safe->applyFilterChange();
    });
}

void BrowserPanel::showFiltersMenu()
{
    juce::PopupMenu menu;
    const bool anyFilter = filter.hasTextOrTagFilter() || filter.folder.isNotEmpty();
    menu.addItem(1, "Clear filters", anyFilter, anyFilter);
    menu.addSeparator();
    menu.addItem(2, "Only starred", true, filter.starredOnly);

    juce::PopupMenu structure;
    const bool bothStructure = filter.showLoops && filter.showOneShots;
    structure.addItem(10, "Loops and one-shots", true, bothStructure);
    structure.addItem(11, "Loops only", true, filter.showLoops && ! filter.showOneShots);
    structure.addItem(12, "One-shots only", true, ! filter.showLoops && filter.showOneShots);
    menu.addSubMenu("Program", structure);

    auto types = standardSampleTypeNames();
    for (const auto& custom : catalog.repository() != nullptr
                                  ? catalog.repository()->customTypes() : std::vector<juce::String>())
        if (! types.contains(custom)) types.add(custom);
    juce::PopupMenu typeMenu;
    for (int i = 0; i < types.size(); ++i)
        typeMenu.addItem(1000 + i, types[i], true,
                         std::find(filter.types.begin(), filter.types.end(), types[i]) != filter.types.end());
    menu.addSubMenu("Type", typeMenu);

    const auto tags = catalog.tags();
    juce::PopupMenu tagMenu;
    for (int i = 0; i < (int) tags.size(); ++i)
        tagMenu.addItem(2000 + i, tags[(size_t) i].name, true,
                        std::find(filter.includeTags.begin(), filter.includeTags.end(),
                                  tags[(size_t) i].id) != filter.includeTags.end());
    menu.addSubMenu("Tag", tagMenu);

    juce::PopupMenu bpmMenu;
    bpmMenu.addItem(30, "Any tempo", true, filter.bpmMin <= 0.0 && filter.bpmMax <= 0.0);
    const std::pair<const char*, std::pair<double, double>> ranges[] = {
        { "Under 90 BPM", { 0.0, 89.99 } },
        { "90-119 BPM", { 90.0, 119.99 } },
        { "120-139 BPM", { 120.0, 139.99 } },
        { "140-179 BPM", { 140.0, 179.99 } },
        { "180 BPM and up", { 180.0, 0.0 } },
    };
    for (int i = 0; i < 5; ++i)
        bpmMenu.addItem(31 + i, ranges[i].first, true,
                        filter.bpmMin == ranges[i].second.first && filter.bpmMax == ranges[i].second.second);
    menu.addSubMenu("Tempo", bpmMenu);

    juce::PopupMenu keyMenu;
    keyMenu.addItem(39, "Any key", true, filter.keyTonic < 0);
    const char* notes[] = { "C", "C#/Db", "D", "D#/Eb", "E", "F", "F#/Gb", "G", "G#/Ab", "A", "A#/Bb", "B" };
    for (int i = 0; i < 12; ++i) keyMenu.addItem(40 + i, notes[i], true, filter.keyTonic == i);
    juce::PopupMenu modeMenu;
    modeMenu.addItem(60, "Any mode", true, filter.keyMode.isEmpty());
    modeMenu.addItem(61, "Major", true, filter.keyMode.equalsIgnoreCase("major"));
    modeMenu.addItem(62, "Minor", true, filter.keyMode.equalsIgnoreCase("minor"));
    keyMenu.addSubMenu("Mode", modeMenu);
    menu.addSubMenu("Key", keyMenu);
    menu.addSeparator();
    menu.addItem(3, "Show metadata", true, list.isMetadataVisible());

    juce::Component::SafePointer<BrowserPanel> safe(this);
    menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(filtersButton),
                       [safe, types, tags, ranges](int result)
    {
        if (safe == nullptr || result == 0) return;
        if (result == 3)
        {
            safe->list.setMetadataVisible(! safe->list.isMetadataVisible());
            safe->saveLayout();
            return;
        }
        auto& f = safe->filter;
        if (result == 1)
        {
            f = LibraryFilter();
            f.hideEmpty = safe->hideEmpty.getToggleState();
        }
        else if (result == 2) { f.starredOnly = ! f.starredOnly; }
        else if (result == 10) { f.showLoops = f.showOneShots = true; }
        else if (result == 11) { f.showLoops = true; f.showOneShots = false; }
        else if (result == 12) { f.showLoops = false; f.showOneShots = true; }
        else if (result >= 1000 && result < 2000)
        {
            const int index = result - 1000;
            if (index >= 0 && index < types.size())
            {
                const auto& type = types[index];
                const auto found = std::find(f.types.begin(), f.types.end(), type);
                if (found != f.types.end()) f.types.erase(found);
                else f.types.push_back(type);
            }
        }
        else if (result >= 2000 && result < 3000)
        {
            const int index = result - 2000;
            if (index >= 0 && index < (int) tags.size())
            {
                const auto id = tags[(size_t) index].id;
                const auto found = std::find(f.includeTags.begin(), f.includeTags.end(), id);
                if (found != f.includeTags.end()) f.includeTags.erase(found);
                else f.includeTags.push_back(id);
            }
        }
        else if (result == 30) { f.bpmMin = f.bpmMax = 0.0; }
        else if (result >= 31 && result <= 35)
        {
            const int index = result - 31;
            f.bpmMin = ranges[index].second.first;
            f.bpmMax = ranges[index].second.second;
        }
        else if (result == 39) { f.keyTonic = -1; }
        else if (result >= 40 && result <= 51) { f.keyTonic = result - 40; }
        else if (result == 60) { f.keyMode = {}; }
        else if (result == 61) { f.keyMode = "major"; }
        else if (result == 62) { f.keyMode = "minor"; }
        safe->applyFilterChange();
    });
}

void BrowserPanel::togglePreview()
{
    if (rea::previewIsPlaying())
    {
        rea::previewStop();
        updateTransport();
        return;
    }
    playSelected(wave.selectionStart());
}

void BrowserPanel::playSelected(double start)
{
    const auto* sample = list.cursorSample();
    if (sample == nullptr || sample->filePath.isEmpty())
    {
        statusLabel.setText("Select a sample first", juce::dontSendNotification);
        return;
    }
    if (! juce::File(sample->filePath).existsAsFile())
    {
        statusLabel.setText("That file is not on disk", juce::dontSendNotification);
        return;
    }
    if (! rea::previewStart(sample->filePath, start))
        statusLabel.setText("REAPER cannot play this file", juce::dontSendNotification);
    updateTransport();
}

void BrowserPanel::updateTransport()
{
    const auto position = rea::previewPosition();
    const bool playing = position.has_value();
    wave.setPlayhead(position);
    if (playing && ! isTimerRunning(playbackTimer)) startTimer(playbackTimer, 33);
    else if (! playing) stopTimer(playbackTimer);
    const bool hasSample = list.cursorSample() != nullptr;
    if (! hasSample) nowPlaying.setText("No sample selected", juce::dontSendNotification);
    playButton.setEnabled(! playing && hasSample);
    stopButton.setEnabled(playing);
    playButton.setButtonText(playing ? "Playing" : "Play");
}

void BrowserPanel::saveLayout()
{
    const auto tree = treeHeight, preview = previewHeight;
    const auto history = searchHistory;
    const bool autoplayEnabled = autoPlay.getToggleState();
    const bool hideEmptyEnabled = hideEmpty.getToggleState();
    const auto volumeDb = previewVolume.getValue();
    const auto showMetadata = list.isMetadataVisible();
    SettingsStore(AppSettings::defaultSettingsFile()).update([=](AppSettings& s)
    {
        s.reasonicatorLayout.treeHeight = juce::jlimit(0, 4000, tree);
        s.reasonicatorLayout.previewHeight = juce::jlimit(90, 4000, preview);
        s.reasonicatorLayout.searchHistory = history;
        s.reasonicatorLayout.autoPlay = autoplayEnabled;
        s.reasonicatorLayout.hideEmpty = hideEmptyEnabled;
        s.reasonicatorLayout.previewVolumeDb = volumeDb;
        s.reasonicatorLayout.showMetadata = showMetadata;
    });
}

void BrowserPanel::timerCallback(int timerId)
{
    if (timerId == playbackTimer)
    {
        // The arrangement has the room: starting playback in REAPER ends the audition here.
        if (rea::transportIsPlaying() && rea::previewIsPlaying()) rea::previewStop();
        updateTransport();
        return;
    }
    if (! catalog.isReady()) return;
    // Never start a second ask while one is still running: a page query on a large catalog takes
    // as long as it takes, and stacking them only delays the answer that will be shown.
    if (pageInFlight) return;
    // Another window (the application) committed: show the library as it is now.
    if (catalog.catalogChanged())
    {
        refreshFolders();
        refreshRows(false);
    }
}
} // namespace sonicator::rea
