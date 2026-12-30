#include "MainComponentInternal.h"
#include "ScanStatus.h"
#include "ui/settings/AnalysisLoadWarning.h"
#include "ui/preview/PluginMatchControls.h"

namespace sonicator {
using namespace ui_detail;

ActivityDot::ActivityDot()
{
    setTooltip("Background job running");
    startTimerHz(2);
}
void ActivityDot::setActive(bool running)
{
    if (active == running) return;
    active = running;
    lit = true;
    setTooltip(active ? "Background job running" : "Idle");
    repaint();
}
void ActivityDot::timerCallback()
{
    if (! active) return;
    lit = ! lit;
    repaint();
}
void ActivityDot::paint(juce::Graphics& g)
{
    const auto green = juce::Colour(0xff3fb950);
    const auto red = juce::Colour(0xffe5534b);
    auto colour = active ? red : green;
    if (active && ! lit) colour = colour.withAlpha(0.25f);
    g.setColour(colour);
    g.fillEllipse(getLocalBounds().toFloat());
}
FavoritesSplitter::FavoritesSplitter()
{
    setMouseCursor(juce::MouseCursor::UpDownResizeCursor);
    setWantsKeyboardFocus(false);
    setMouseClickGrabsKeyboardFocus(false);
}
void FavoritesSplitter::paint(juce::Graphics& g)
{
    g.setColour(theme::isDark ? theme::line : theme::selection);
    const auto area = getLocalBounds().reduced(6, 3).toFloat();
    g.fillRoundedRectangle(area, 2.0f);
    if (isMouseOver())
    {
        g.setColour(theme::accent.withAlpha(0.9f));
        g.fillRoundedRectangle(area.withSizeKeepingCentre(area.getWidth(), 2.0f), 1.0f);
    }
}
void FavoritesSplitter::mouseDown(const juce::MouseEvent&)
{
    dragStartHeight = getHeight != nullptr ? getHeight() : 0;
}
void FavoritesSplitter::mouseDrag(const juce::MouseEvent& e)
{
    if (setHeight != nullptr)
        setHeight(dragStartHeight - e.getDistanceFromDragStartY());
}
void FavoritesSplitter::mouseUp(const juce::MouseEvent&)
{
    if (onRelease != nullptr) onRelease();
}
void FavoritesSplitter::mouseEnter(const juce::MouseEvent&) { repaint(); }
void FavoritesSplitter::mouseExit(const juce::MouseEvent&) { repaint(); }
juce::File MainComponent::defaultDatabaseFile()
{
    return defaultCatalogFile();
}
juce::File MainComponent::settingsFile() const
{
    return settingsStore.file();
}

void MainComponent::persistLayout()
{
    layoutPreferences.favoritesHeight = favoritePanelHeight;
    const auto layout = layoutPreferences;
    const int favoritesHeight = favoritePanelHeight;
    try
    {
        settingsStore.update([this, layout, favoritesHeight](AppSettings& saved)
        {
            if (embeddedUi) saved.pluginLayout = layout;
            else saved.standaloneLayout = layout;
            // The legacy field is what older builds read; keep both in step.
            saved.favoritesPanelHeight = favoritesHeight;
        });
    }
    catch (const std::exception& e)
    {
        status.setText("Panel size not saved: " + juce::String::fromUTF8(e.what()), juce::dontSendNotification);
        return;
    }
    if (embeddedUi) appSettings.pluginLayout = layout;
    else appSettings.standaloneLayout = layout;
}

void MainComponent::resetPanelSize(const juce::String& panelId)
{
    const auto defaults = defaultPanelLayout(getWidth());
    if (panelId == "folders") layoutPreferences.foldersWidth = defaults.foldersWidth;
    else if (panelId == "analysis") layoutPreferences.analysisWidth = defaults.analysisWidth;
    else if (panelId == "preview") layoutPreferences.previewHeight = defaults.previewHeight;
    resized();
    persistLayout();
}

void MainComponent::resetLayout()
{
    const auto defaults = defaultPanelLayout(getWidth());
    layoutPreferences = defaults;
    favoritePanelHeight = defaults.favoritesHeight;
    resized();
    persistLayout();
}

namespace
{
juce::String commandCategoryFor(CommandScope scope)
{
    switch (scope)
    {
        case CommandScope::waveform: return "Waveform edit";
        case CommandScope::library: return "Library";
        case CommandScope::folders: return "Folders";
        case CommandScope::discBrowser: return "Container";
        case CommandScope::settings: return "Settings";
        case CommandScope::app:
        default: return "Application";
    }
}
}

void MainComponent::registerCommands()
{
    commands.clear();
    auto addCommand = [this](CommandSpec spec, std::function<CommandState()> state,
                             std::function<void()> run)
    {
        commands.add(std::move(spec), std::move(state), std::move(run));
    };

    // Waveform commands keep the ids and defaults from the single EditCommands table.
    for (const auto& legacy : editCommandTable())
    {
        CommandSpec spec;
        spec.id = editCommandId(legacy.action);
        spec.name = legacy.label;
        spec.description = "Waveform editor: " + juce::String(legacy.label);
        spec.scope = legacy.context == CommandContext::library ? CommandScope::library : CommandScope::waveform;
        spec.category = commandCategoryFor(spec.scope);
        spec.legacyMenuId = legacy.id;
        if (legacy.shortcut.isValid()) spec.defaults.push_back(legacy.shortcut);
        if (legacy.alternateShortcut.isValid()) spec.defaults.push_back(legacy.alternateShortcut);
        spec.destructive = legacy.action == EditAction::normalize || legacy.action == EditAction::trimSilence
            || legacy.action == EditAction::deleteRegion || legacy.action == EditAction::save
            || legacy.action == EditAction::normalizeSelected;
        const auto action = legacy.action;
        auto state = [this, action]() -> CommandState
        {
            if (action == EditAction::normalizeSelected)
            {
                if (embeddedUi)
                    return CommandState::unavailable("Normalize selection runs in the SONICATOR app");
                return (! library.getSelectedSamples().empty() && ! isNormalizeRunning())
                    ? CommandState::ready()
                    : CommandState::unavailable("Select one or more ordinary files");
            }
            return preview.sourceIsEditable() ? CommandState::ready()
                                              : CommandState::unavailable("No editable audio in the preview");
        };
        auto run = [this, action]()
        {
            if (action == EditAction::normalizeSelected)
            {
                const auto selected = library.getSelectedSamples();
                if (! selected.empty()) startNormalizeSelected(selected);
                return;
            }
            preview.applyEditCommand(action);
        };
        addCommand(std::move(spec), std::move(state), std::move(run));
    }

    if (!embeddedUi)
    {
        CommandSpec remove;
        remove.id = "library.deleteFromDisk";
        remove.name = "Move to trash";
        remove.description = "Delete selected files with Undo until Sonicator closes";
        remove.category = "Library";
        remove.scope = CommandScope::library;
        remove.defaults = { juce::KeyPress(juce::KeyPress::backspaceKey) };
#if !JUCE_MAC
        remove.defaults.insert(remove.defaults.begin(), juce::KeyPress(juce::KeyPress::deleteKey));
#endif
        remove.destructive = true;
        auto deletionState = [this]
        {
            return !library.isVisible() || !library.hasKeyboardFocus(true)
                    || diskDeletionCandidates(library.getSelectedSamples()).empty()
                ? CommandState::unavailable("Select one or more files that can be deleted")
                : CommandState::ready();
        };
        addCommand(std::move(remove), deletionState,
                   [this] { const auto rows = library.getSelectedSamples(); deleteFilesFromDisk(rows, freezeDiskDeletion(rows)); });

        CommandSpec permanent;
        permanent.id = "library.deletePermanently";
        permanent.name = "Delete completely";
        permanent.description = "Permanently delete selected files";
        permanent.category = "Library";
        permanent.scope = CommandScope::library;
#if JUCE_MAC
        const auto permanentKey = juce::KeyPress::backspaceKey;
#else
        const auto permanentKey = juce::KeyPress::deleteKey;
#endif
        permanent.defaults = { juce::KeyPress(permanentKey, juce::ModifierKeys::shiftModifier, 0) };
        permanent.destructive = true;
        addCommand(std::move(permanent), std::move(deletionState),
                   [this] { const auto rows = library.getSelectedSamples(); deleteFilesPermanently(rows, freezeDiskDeletion(rows)); });

        CommandSpec undo;
        undo.id = "library.undoDeleteFromDisk";
        undo.name = "Undo file deletion";
        undo.description = "Restore the last deleted batch to its original location";
        undo.category = "Library";
        undo.scope = CommandScope::library;
        undo.defaults = { juce::KeyPress('z', juce::ModifierKeys::commandModifier, 0) };
        addCommand(std::move(undo), [this]
        {
            return library.isVisible() && library.hasKeyboardFocus(true)
                && std::any_of(pendingDeletions.begin(), pendingDeletions.end(),
                               [this](const auto& batch) { return batch.catalog == dbPath; })
                ? CommandState::ready() : CommandState::unavailable("No file deletion to undo");
        }, [this] { undoDiskDeletion(); });
    }

    // Transport. These were handled in PreviewPanel::keyPressed before; now the same ids drive
    // the buttons, the keys and the Hotkeys page.
    auto addTransport = [this, &addCommand](juce::String id, juce::String name, std::vector<juce::KeyPress> defaults,
                                            std::function<void()> run)
    {
        CommandSpec spec;
        spec.id = std::move(id);
        spec.name = name;
        spec.description = "Preview transport";
        // Transport keys worked from anywhere in the window before, so they stay application
        // scoped; the router already keeps text fields and dialogs out.
        spec.scope = CommandScope::app;
        spec.category = "Preview";
        spec.defaults = std::move(defaults);
        addCommand(std::move(spec), [] { return CommandState::ready(); }, std::move(run));
    };
    addTransport("preview.playPause", "Play / pause",
                 { juce::KeyPress(juce::KeyPress::spaceKey) }, [this] { preview.playPause(); });
    addTransport("preview.stop", "Stop", {}, [this] { preview.stopPlayback(); });
    addTransport("preview.seekBack", "Seek back one second",
                 { juce::KeyPress(juce::KeyPress::leftKey) }, [this] { preview.seekBy(-1.0); });
    addTransport("preview.seekForward", "Seek forward one second",
                 { juce::KeyPress(juce::KeyPress::rightKey) }, [this] { preview.seekBy(1.0); });
    addTransport("preview.clearSelection", "Clear selection / stop",
                 { juce::KeyPress(juce::KeyPress::escapeKey) }, [this] { preview.stopAndClearSelection(); });
    {
        // The card keeps every gesture in both modes; this only swaps what is drawn.
        CommandSpec spec;
        spec.id = "preview.toggleSpectrum";
        spec.name = "Waveform / spectrum view";
        spec.description = "Switch the preview card between the waveform and a spectrogram";
        spec.scope = CommandScope::waveform;
        spec.category = "Preview";
        spec.defaults = { juce::KeyPress('v') };
        addCommand(std::move(spec),
                   [this]() -> CommandState
                   {
                       return preview.waveformLength() > 0
                           ? CommandState::ready()
                           : CommandState::unavailable("No source in the preview");
                   },
                   [this] { preview.toggleSpectrumView(); });
    }

    {
        CommandSpec spec;
        spec.id = "preview.toggleSnapToZero";
        spec.name = "Snap selection to zero crossings";
        spec.description = "Land a dragged range edge on the nearest zero crossing so the cut does not click";
        spec.scope = CommandScope::waveform;
        spec.category = "Preview";
        spec.defaults = { juce::KeyPress('z') };
        addCommand(std::move(spec), [] { return CommandState::ready(); },
                   [this] { preview.toggleSnapToZeroCrossing(); });
    }
    {
        CommandSpec spec;
        spec.id = "app.settings";
        spec.name = "Settings";
        spec.description = "Open Settings on the last used page";
        spec.scope = CommandScope::app;
        spec.category = "Application";
        spec.defaults = { juce::KeyPress(',', juce::ModifierKeys::commandModifier, 0) };
        addCommand(std::move(spec), [] { return CommandState::ready(); }, [this] { showSettings(); });
    }
    {
        CommandSpec spec;
        spec.id = "app.settings.hotkeys";
        spec.name = "Settings - Hotkeys";
        spec.description = "Opens Settings on the Hotkeys page";
        spec.scope = CommandScope::app;
        spec.category = "Application";
        addCommand(std::move(spec), [] { return CommandState::ready(); },
                   [this] { showSettings(SettingsSection::hotkeys); });
    }
    {
        CommandSpec spec;
        spec.id = "app.focusSearch";
        spec.name = "Focus search";
        spec.description = "Move the keyboard focus to the library search field";
        spec.scope = CommandScope::app;
        spec.category = "Application";
        spec.defaults = { juce::KeyPress('f', juce::ModifierKeys::commandModifier, 0) };
        addCommand(std::move(spec), [] { return CommandState::ready(); },
                   [this] { search.grabKeyboardFocus(); });
    }
    {
        CommandSpec spec;
        spec.id = "library.batchProcess";
        spec.name = "Batch Processing...";
        spec.description = "Converts and processes a snapshot of the selected files";
        spec.scope = CommandScope::library;
        spec.category = "Library";
        auto state = [this]() -> CommandState
        {
            if (embeddedUi)
                return CommandState::unavailable("Batch Processing runs in the SONICATOR app");
            if (library.getSelectedSamples().empty())
                return CommandState::unavailable("Select one or more files");
            if (isBatchRunning())
                return CommandState::unavailable("Batch Processing is running");
            if (isSplitRunning() || isExtractRunning() || isNormalizeRunning())
                return CommandState::unavailable("Wait for the running job");
            return CommandState::ready();
        };
        addCommand(std::move(spec), std::move(state), [this]
        {
            batch::SourceSelection selection;
            selection.kind = batch::SourceSelection::Kind::rows;
            for (const auto& record : library.getSelectedSamples()) selection.rows.push_back(record.id);
            openBatchProcessing(selection);
        });
    }
    {
        CommandSpec spec;
        spec.id = "folders.batchProcess";
        spec.name = "Batch Processing folder...";
        spec.description = "Converts and processes every catalogued file below the selected folder";
        spec.scope = CommandScope::folders;
        spec.category = "Folders";
        auto state = [this]() -> CommandState
        {
            if (embeddedUi)
                return CommandState::unavailable("Batch Processing runs in the SONICATOR app");
            if (selectedFolder.isEmpty())
                return CommandState::unavailable("Select a catalogued folder");
            if (isBatchRunning())
                return CommandState::unavailable("Batch Processing is running");
            if (isSplitRunning() || isExtractRunning() || isNormalizeRunning())
                return CommandState::unavailable("Wait for the running job");
            return CommandState::ready();
        };
        addCommand(std::move(spec), std::move(state), [this]
        {
            batch::SourceSelection selection;
            selection.kind = batch::SourceSelection::Kind::folder;
            selection.folder = selectedFolder;
            openBatchProcessing(selection);
        });
    }

    {
        CommandSpec spec;
        spec.id = "library.addLastTag";
        spec.name = "Assign last used tag";
        spec.description = "Applies the last tag you assigned in this catalog to the selection";
        spec.scope = CommandScope::library;
        spec.category = "Tags";
        spec.defaults = { juce::KeyPress('t', juce::ModifierKeys::commandModifier
                                               | juce::ModifierKeys::shiftModifier, 0) };
        auto state = [this]() -> CommandState
        {
            if (library.getSelectedSamples().empty())
                return CommandState::unavailable("Select one or more files");
            if (readRepo == nullptr || readRepo->recentTags().empty())
                return CommandState::unavailable("No tag has been applied yet");
            return CommandState::ready();
        };
        auto run = [this]()
        {
            if (readRepo == nullptr) return;
            const auto recent = readRepo->recentTags();
            if (recent.empty()) return;
            std::vector<int64_t> ids;
            for (const auto& sample : library.getSelectedSamples()) ids.push_back(sample.id);
            if (ids.empty()) return;
            const auto added = assignTagAndRemember(ids, recent.front().id);
            status.setText("Tag " + recent.front().name + (added > 0 ? " added to " + juce::String(added)
                                                                  : juce::String(" already present")),
                           juce::dontSendNotification);
        };
        addCommand(std::move(spec), std::move(state), std::move(run));
    }

    {
        CommandSpec spec;
        spec.id = "layout.reset";
        spec.name = "Reset panel layout";
        spec.description = "Restores the folder width, analysis width, preview height and favorites height";
        spec.scope = CommandScope::app;
        spec.category = "Workspace";
        addCommand(std::move(spec), [] { return CommandState::ready(); }, [this] { resetLayout(); });
    }
    const std::array<std::pair<juce::String, juce::String>, 3> panelResets { {
        { "folders", "Reset folder panel width" }, { "analysis", "Reset analysis panel width" },
        { "preview", "Reset preview height" } } };
    for (const auto& reset : panelResets)
    {
        CommandSpec spec;
        spec.id = "layout.reset." + reset.first;
        spec.name = reset.second;
        spec.description = "Restores one panel size to its default";
        spec.scope = CommandScope::app;
        spec.category = "Workspace";
        const auto panelId = reset.first;
        addCommand(std::move(spec), [] { return CommandState::ready(); },
                   [this, panelId] { resetPanelSize(panelId); });
    }

    {
        CommandSpec spec;
        spec.id = "library.roundTagMenu";
        spec.name = "Round tag menu";
        spec.description = "Opens the radial tag menu for the selected files";
        spec.scope = CommandScope::library;
        spec.category = "Tags";
        spec.defaults = { juce::KeyPress('t', juce::ModifierKeys::commandModifier, 0) };
        auto state = [this]() -> CommandState
        {
            if (! appSettings.roundTagMenu)
                return CommandState::unavailable("Turn on Round tag menu in Settings");
            if (library.getSelectedSamples().empty())
                return CommandState::unavailable("Select one or more files");
            return CommandState::ready();
        };
        addCommand(std::move(spec), std::move(state),
                   [this] { showRoundTagMenuAt(commandAnchor(false), false); });
    }
    {
        CommandSpec spec;
        spec.id = "folders.roundTagMenu";
        spec.name = "Round tag menu for the folder";
        spec.description = "Opens the radial tag menu for every catalogued file below the selected folder";
        spec.scope = CommandScope::folders;
        spec.category = "Tags";
        spec.defaults = { juce::KeyPress('t', juce::ModifierKeys::commandModifier, 0) };
        auto state = [this]() -> CommandState
        {
            if (! appSettings.roundTagMenu)
                return CommandState::unavailable("Turn on Round tag menu in Settings");
            if (selectedFolder.isEmpty())
                return CommandState::unavailable("Select a catalogued folder");
            return CommandState::ready();
        };
        addCommand(std::move(spec), std::move(state),
                   [this] { showRoundTagMenuAt(commandAnchor(true), true); });
    }

    reapplyShortcutProfile();
    preview.menuShortcuts = MenuShortcuts(commands, shortcutProfile);
    preview.onCommandKey = [this](const juce::KeyPress& key) { return dispatchCommandKey(key); };
}

static ShortcutProfile& platformShortcuts(AppSettings& settings)
{
   #if JUCE_WINDOWS
    return settings.shortcuts.windows;
   #else
    return settings.shortcuts.mac;
   #endif
}

void MainComponent::reapplyShortcutProfile()
{
    shortcutDiagnostics.clear();
    storedShortcutProfile = platformShortcuts(appSettings);
    shortcutProfile = sanitizedProfile(commands, storedShortcutProfile, &shortcutDiagnostics);
    commandRouter = std::make_unique<CommandRouter>(commands, [this] { return shortcutProfile; });
}

bool MainComponent::saveShortcutProfile(const ShortcutProfile& candidate)
{
    try
    {
        settingsStore.update([&candidate](AppSettings& saved)
        {
            platformShortcuts(saved) = candidate;
        });
    }
    catch (const std::exception& e)
    {
        status.setText("Shortcut not saved: " + juce::String::fromUTF8(e.what()), juce::dontSendNotification);
        return false;
    }
    platformShortcuts(appSettings) = candidate;
    reapplyShortcutProfile();
    if (settingsPanel != nullptr) settingsPanel->setShortcutDiagnostics(shortcutDiagnostics);
    if (embeddedSettingsPanel != nullptr) embeddedSettingsPanel->setShortcutDiagnostics(shortcutDiagnostics);
    return true;
}

CommandFocus MainComponent::commandFocus() const
{
    CommandFocus focus;
    focus.modal = juce::Component::getCurrentlyModalComponent() != nullptr
        || embeddedSettingsHost != nullptr;
    const auto* focused = juce::Component::getCurrentlyFocusedComponent();
    if (focused != nullptr && dynamic_cast<const juce::TextEditor*>(focused) != nullptr)
        focus.textInput = true;
    if (focused != nullptr && (focused == &preview || preview.isParentOf(focused)))
        focus.panel = CommandScope::waveform;
    else if (focused != nullptr && (focused == &folders || folders.isParentOf(focused)
                                    || focused == &favorites || favorites.isParentOf(focused)))
        focus.panel = CommandScope::folders;
    else
        focus.panel = CommandScope::library;
    return focus;
}

bool MainComponent::dispatchCommandKey(const juce::KeyPress& key)
{
    if (commandRouter == nullptr) return false;
    return commandRouter->dispatch(key, commandFocus());
}
MainComponent::MainComponent(const juce::File& databaseFile,bool openDevice,AppSettings initialSettings,
                             juce::File settingsFile,AudioEngine* hostEngine,bool embeddedUiMode,
                             EmbeddedSession sessionState)
    : dbPath(databaseFile), appSettings(std::move(initialSettings)),
      settingsStore(settingsFile != juce::File() ? std::move(settingsFile) : AppSettings::nextUiSettingsFile()),
      ownedEngine(openDevice && hostEngine == nullptr),
      engine(hostEngine != nullptr ? *hostEngine : ownedEngine),
      embeddedUi(embeddedUiMode),
      embeddedSession(std::move(sessionState)),
      preview(engine,dbPath.getParentDirectory().getChildFile("cache"))
{
    theme::apply(appSettings.theme);
    motion::apply(appSettings.reduceMotion);
    // Before any preview asks for a cached spectrum: the user may keep the cache off the system
    // disk, and every reader resolves the folder through this one setting.
    configureSpectrumCacheFolder(appSettings.spectraFolder);
    configureSpectrumCacheLimit(appSettings.spectraLimitGB);
    // A save interrupted between its two renames leaves the previous file beside its path; finish
    // or undo that before anything reads the library.
    if (const auto recovered = edit::recoverInterruptedReplacement(); recovered.isNotEmpty())
        juce::Logger::writeToLog(recovered);
    // The same for a duplicate link replacement that stopped between its staging rename and link.
    if (const auto notes = files::DuplicateCleanupService::recoverInterrupted(
            files::DuplicateCleanupService::defaultJournalFile());
        ! notes.isEmpty())
        juce::Logger::writeToLog(notes.joinIntoString("; "));
    // A DAW project owns its own session; only the standalone application may write the shared
    // settings file, register system packs or contact the contribution endpoint.
    persistSessionState = ! embeddedUi && juce::JUCEApplicationBase::getInstance() != nullptr;
    setLookAndFeel(&look); look.refreshColours(); setWantsKeyboardFocus(true);
    roundTagMenu = std::make_unique<RoundTagMenu>();
    roundTagMenu->setComponentID("roundTagMenu");
    addChildComponent(*roundTagMenu);
    roundTagMenu->setAlwaysOnTop(true);
    searchSyntaxHelp = std::make_unique<SearchSyntaxCard>();
    addChildComponent(*searchSyntaxHelp);
    logoWordmark = juce::ImageFileFormat::loadFrom(BinaryData::logosilver_png, BinaryData::logosilver_pngSize);
    for (auto* c : std::array<juce::Component*,39>{&preview,&library,&search,&addFolder,&rescan,&reanalyze,&newFiles,&smartButton,
         &pause,&cancel,&settings,&tagFilter,&starredButton,&typeFilter,&categoryFilter,&hideEmpty,&showLoops,&showOneShots,&ignoreSymlinks,&clearFilters,&editTags,&previousPage,&nextPage,&pageSizeBox,&heading,&subtitle,
         &libraryHeading,&rootsLabel,&status,&activityDot,&countLabel,&analysisHeading,&analysisCard,&keyBpm,&tagsLabel,
         &selectedTags,&analysisViewport,&stageLabel,&selectionStatus})
        if (c != nullptr) addAndMakeVisible(c);
    // Find similar puts its result set in this table, so the mode needs one visible way out that
    // also says what the list is: the chip carries the query file's name.
    similarChip.setComponentID("similarChip");
    similarChip.setTooltip("Showing sounds similar to this file. Click to return to the whole library");
    similarChip.onClick = [this]
    {
        exitSimilarSearch();
        if (isShowing()) library.focusForNavigation();
    };
    addChildComponent(similarChip);
    heading.setText("SONICATOR",juce::dontSendNotification);
    heading.setFont(fonts::font(24, fonts::Weight::bold));
    subtitle.setText("INTELLIGENT SAMPLE EXPLORER",juce::dontSendNotification);
    subtitle.setFont(fonts::font(11)); subtitle.setColour(juce::Label::textColourId,theme::muted);
    brandedLogo = logoWordmark.isValid();
    heading.setVisible(! brandedLogo); subtitle.setVisible(! brandedLogo);
    libraryHeading.setText("LIBRARY",juce::dontSendNotification);
    libraryHeading.setColour(juce::Label::textColourId,theme::muted);
    rootsLabel.setText("Add your sample folders.\nOriginal files stay untouched.",juce::dontSendNotification);
    rootsLabel.setJustificationType(juce::Justification::topLeft);
    rootsLabel.setColour(juce::Label::textColourId,theme::muted); rootsLabel.setFont(fonts::font(12));
    analysisHeading.setText("Sample Analysis",juce::dontSendNotification);
    analysisHeading.setFont(fonts::font(17, fonts::Weight::bold));
    // The hero block's x2 and /2 are a correction of what is showing, not a dialog: a click
    // writes the manual BPM straight away. Its Tap BPM chip writes the tempo of the taps.
    keyBpm.onScaleBpm = [this](double factor) { scaleSelectedBpm(factor); };
    keyBpm.onTapTempo = [this](double bpm) { tapBpmForSelection(bpm); };
    keyBpm.onSetBpm = [this](double bpm) { setSelectedBpm(bpm); };
    showAnalysisPlaceholder();
    analysisViewport.setViewedComponent(&analysisCard,false);
    analysisViewport.setScrollBarsShown(true,false);
    addChildComponent(preview.containerSourceList());
    preview.onSourcesChanged = [this] { resized(); };
    stageLabel.setText("SMART METADATA\n\nType, BPM and Key are in the\nlibrary columns. Smart metadata\nanalyzes new or changed files.",juce::dontSendNotification);
    stageLabel.setFont(fonts::font(11)); stageLabel.setColour(juce::Label::textColourId,theme::muted);
    stageLabel.setJustificationType(juce::Justification::topLeft);
    status.setFont(fonts::font(12)); status.setColour(juce::Label::textColourId,theme::muted);
    countLabel.setFont(fonts::font(12));
    tagsLabel.setText("TAGS",juce::dontSendNotification);
    tagsLabel.setFont(fonts::font(11)); tagsLabel.setColour(juce::Label::textColourId,theme::muted);
    search.setTextToShowWhenEmpty("Search: kick -909, tag:909, type:pad, ext:wav",theme::muted);
    search.setJustification(juce::Justification::centredLeft);
    // A click types; the history has its own control next to Clear unless the preference asks for
    // the earlier click-to-open behaviour.
    search.setHistoryOnClick(appSettings.searchHistoryOnClick);
    search.setHistoryAvailable(! appSettings.searchHistory.isEmpty());
    search.onTextChanged = [this]
    {
        pendingSearch = search.getText();
        lastSearchChange = juce::Time::getMillisecondCounter();
    };
    search.onReturnKey = [this]
    {
        pendingSearch = search.getText();
        // A text search is a new query over the whole catalog, not a narrowing of a result set.
        clearSimilarMode();
        filter.text = pendingSearch.trim(); pageOffset = 0; reloadLibrary();
        recordSearchHistory(filter.text);
    };
    search.setTooltip(appSettings.searchHistoryOnClick
        ? "Click for the last 10 searches; hover the magnifier for syntax"
        : "Click to type; the clock button opens the last 10 searches");
    search.onHistoryRequest = [this] { showSearchHistory(); };
    search.onEscapeKey = [this]
    {
        search.clear(); pendingSearch.clear(); filter.text.clear(); clearSimilarMode();
        pageOffset = 0; reloadLibrary();
    };
    search.onClear = search.onEscapeKey;
    // The magnifier is the field's rest area: pausing on it explains the syntax, and any use of the
    // field takes the card away again.
    search.onSyntaxHelp = [this] { showSearchSyntaxHelp(); };
    search.onSyntaxHelpHide = [this] { hideSearchSyntaxHelp(); };
    search.onFocusLost = [this]
    {
        recordSearchHistory(search.getText().trim());
        hideSearchSyntaxHelp();
    };
    search.setComponentID("search");
    selectedTags.setComponentID("selectedTags");
    preview.setComponentID("preview");
    library.setComponentID("library"); status.setComponentID("importStatus"); analysisCard.setComponentID("analysisDetails");
    addChildComponent(issuesButton);
    issuesButton.setComponentID("scanIssues");
    issuesButton.onClick = [this] { showScanIssues(); };
    addChildComponent(scanProgressBar);
    scanProgressBar.setComponentID("indexingProgress");
    scanProgressBar.setTitle("Library scan progress");
    scanProgressBar.setPercentageDisplay(false);
    scanProgressBar.setInterceptsMouseClicks(false, false);
    selectionStatus.setComponentID("selectionStatus");
    selectionStatus.setFont(fonts::font(11));
    selectionStatus.setColour(juce::Label::textColourId,theme::muted);
    selectionStatus.setJustificationType(juce::Justification::centredLeft);
    selectionStatus.setText("No sample selected",juce::dontSendNotification);
    library.onSelected = [this](const SampleRecord& r) { selectSample(r); };
    library.onSelectionChanged = [this] { refreshMatchBatch(false); };
    addAndMakeVisible(listTab); addAndMakeVisible(cloudTab);
    listTab.onClick = [this] { setCloudMode(false); };
    cloudTab.onClick = [this] { setCloudMode(true); };
    cloudPanel = std::make_unique<cloud::CloudView>();
    cloudPanel->setComponentID("cloudView");
    cloudPanel->setMotionEnabled(! appSettings.reduceMotion);
    addChildComponent(*cloudPanel);
    cloudPanel->onActivate = [this](int64_t id) { cloudActivate(id); };
    cloudPanel->onHover = [this](int64_t id) { cloudHover(id); };
    cloudPanel->onHoverEnd = [this] { cloudHoverEnd(); };
    cloudPanel->onDragOut = [this](int64_t sampleId, juce::Component* source)
    {
        if (readRepo == nullptr) return false;
        auto record = readRepo->findById(sampleId);
        if (! record) return false;
        if (beginMatchedDrag({ *record }, source)) return true;
        juce::StringArray files;
        files.add(record->filePath);
        return ExternalFileDrag::start(files, source);
    };
    cloudPanel->onContextMenu = [this](int64_t sampleId, juce::Point<int> screenPosition)
    {
        if (readRepo == nullptr) return;
        auto record = readRepo->findById(sampleId);
        if (! record) return;
        showSampleContextMenu({ *record }, *record, screenPosition);
    };
    cloudBuilder = std::make_unique<cloud::CloudBuildService>();
    hoverPool = std::make_unique<juce::ThreadPool>(1); // one decode at a time; stale ones are skipped
    cloudTagSnapshot = readRepo != nullptr ? readRepo->tags() : std::vector<Tag> {};
    library.onTagAltClicked = [this](int64_t sampleId, int64_t tagId)
    {
        std::vector<int64_t> ids { sampleId };
        if (library.isRowSelected(library.getSelectedRow()))
        {
            ids.clear();
            for (const auto& sample : library.getSelectedSamples()) ids.push_back(sample.id);
        }
        removeTagFromSamples(ids, tagId);
    };
    selectedTags.onTagClicked = [this](const Tag& tag, const juce::ModifierKeys& mods)
    {
        if (! mods.isAltDown()) return;
        std::vector<int64_t> ids;
        for (const auto& sample : library.getSelectedSamples()) ids.push_back(sample.id);
        if (ids.empty() && selectedSampleId > 0) ids.push_back(selectedSampleId);
        removeTagFromSamples(ids, tag.id);
    };
    library.onStarClicked = [this](const SampleRecord& r)
    {
        if (writeRepo == nullptr) return;
        const bool next = ! r.starred;
        writeRepo->setStarred({ r.id }, next);
        status.setText(next ? "Starred " + r.fileName
                            : "Removed " + r.fileName + " from favorites",
                        juce::dontSendNotification);
        if (filter.starredOnly)
        {
            reloadLibrary();
            return;
        }
        library.setStarredInPlace({ r.id }, next);
        if (selectedSampleId == r.id && readRepo != nullptr)
            if (auto selected = readRepo->findById(selectedSampleId))
                updateSelectionStatus(*selected);
    };
    library.onCommandKey = [this](const juce::KeyPress& key) { return dispatchCommandKey(key); };
    library.onOpen = [this](const SampleRecord& r) { openDiscImage(r); };
    library.onDragMessage = [this](const juce::String& message) { status.setText(message,juce::dontSendNotification); };
    library.onMatchedDrag = [this](const std::vector<SampleRecord>& records, juce::Component* source)
    {
        return beginMatchedDrag(records, source);
    };
    library.onContextMenu = [this](const std::vector<SampleRecord>& selection, const SampleRecord& lead, juce::Point<int> position)
    {
        showSampleContextMenu(selection, lead, position);
    };
    library.onSortChanged = [this](int column, bool ascending)
    {
        // Inside a result set a header click re-orders the same files; it must not throw the
        // results away. The similarity order comes back with the next search.
        filter.similarOrdered = false;
        switch (column)
        {
            case 2: filter.sort = LibrarySort::Format; break;
            case 3: filter.sort = LibrarySort::Duration; break;
            case 4: filter.sort = LibrarySort::Rate; break;
            case 5: filter.sort = LibrarySort::Channels; break;
            case 6: filter.sort = LibrarySort::Status; break;
            case 14: filter.sort = LibrarySort::Size; break;
            case 15: filter.sort = LibrarySort::Created; break;
            case 10: filter.sort = LibrarySort::Type; break;
            case 11: filter.sort = LibrarySort::Bpm; break;
            case 12: filter.sort = LibrarySort::Key; break;
            case 13: filter.sort = LibrarySort::Genre; break;
            case 16: filter.sort = LibrarySort::Category; break;
            default: filter.sort = LibrarySort::Name; break;
        }
        filter.ascending = ascending; pageOffset = 0; reloadLibraryInteractive();
    };
    addAndMakeVisible(folders); rootsLabel.setVisible(false);
    folders.setComponentID("folderTree");
    folders.setFolderAliases(appSettings.folderAliases);
    addAndMakeVisible(favoritesLabel); addAndMakeVisible(favorites); addAndMakeVisible(favoritesSplitter);
    favorites.setFolderAliases(appSettings.folderAliases);
    favoritesLabel.setText("FAVORITES",juce::dontSendNotification);
    favoritesLabel.setFont(fonts::font(11)); favoritesLabel.setColour(juce::Label::textColourId,theme::muted);
    favoritesLabel.setComponentID("favoritesLabel"); favorites.setComponentID("favoritesTree");
    favoritesSplitter.setComponentID("favoritesSplitter");
    favoritesLabel.setVisible(false); favorites.setVisible(false); favoritesSplitter.setVisible(false);
    addAndMakeVisible(collectionsLabel);
    addAndMakeVisible(saveCollection);
    addAndMakeVisible(collections);
    collectionsLabel.setText("COLLECTIONS", juce::dontSendNotification);
    collectionsLabel.setFont(fonts::font(11));
    collectionsLabel.setColour(juce::Label::textColourId, theme::muted);
    collectionsLabel.setComponentID("collectionsLabel");
    saveCollection.setComponentID("saveCollection");
    saveCollection.setTooltip("Save the current search and filters as a collection");
    saveCollection.onClick = [this] { promptSaveSmartCollection(); };
    collections.onSelect = [this](int64_t id) { applySmartCollection(id); };
    collections.onContextMenu = [this](int64_t id, juce::Point<int> screenPosition)
    {
        showCollectionContextMenu(id, screenPosition);
    };
    collectionsLabel.setVisible(false);
    saveCollection.setVisible(false);
    collections.setVisible(false);
    favoritePanelHeight = embeddedUi ? appSettings.pluginLayout.favoritesHeight
                                    : appSettings.favoritesPanelHeight;
    favoritesSplitter.getHeight = [this] { return favoritePanelHeight; };
    favoritesSplitter.setHeight = [this](int height)
    {
        favoritePanelHeight = juce::jlimit(60, 2000, height);
        resized();
    };
    layoutPreferences = embeddedUi ? appSettings.pluginLayout : appSettings.standaloneLayout;
    layoutPreferences.previewHeight = layoutPreferences.previewHeight > 0 ? layoutPreferences.previewHeight
                                                                          : minPreviewHeight;
    layoutPreferences.favoritesHeight = favoritePanelHeight;
    for (auto* divider : { &foldersDivider, &analysisDivider, &previewDivider })
        addAndMakeVisible(divider);
    foldersDivider.setComponentID("foldersDivider");
    analysisDivider.setComponentID("analysisDivider");
    previewDivider.setComponentID("previewDivider");
    foldersDivider.getPreferred = [this] { return layoutBounds.folders.getWidth(); };
    foldersDivider.onDragBegin = [this](int base) { dragBaseFolders = base; };
    foldersDivider.onDrag = [this](int delta)
    {
        layoutPreferences.foldersWidth = juce::jmax(minFoldersWidth, dragBaseFolders + delta);
        resized();
    };
    foldersDivider.onCommit = [this] { persistLayout(); };
    foldersDivider.onReset = [this] { resetPanelSize("folders"); };
    analysisDivider.getPreferred = [this] { return layoutBounds.analysis.getWidth(); };
    analysisDivider.onDragBegin = [this](int base) { dragBaseAnalysis = base; };
    analysisDivider.onDrag = [this](int delta)
    {
        // Dragging the right handle left makes the analysis panel wider.
        layoutPreferences.analysisWidth = juce::jmax(minAnalysisWidth, dragBaseAnalysis - delta);
        resized();
    };
    analysisDivider.onCommit = [this] { persistLayout(); };
    analysisDivider.onReset = [this] { resetPanelSize("analysis"); };
    previewDivider.getPreferred = [this] { return layoutBounds.preview.getHeight(); };
    previewDivider.onDragBegin = [this](int base) { dragBasePreview = base; };
    previewDivider.onDrag = [this](int delta)
    {
        // Dragging the top edge up makes the preview taller.
        layoutPreferences.previewHeight = juce::jmax(minPreviewHeight, dragBasePreview - delta);
        resized();
    };
    previewDivider.onCommit = [this] { persistLayout(); };
    previewDivider.onReset = [this] { resetPanelSize("preview"); };
    favoritesSplitter.onRelease = [this]
    {
        persistLayout();
    };
    folders.onFolder = [this](juce::String path)
    {
        favorites.clearSelection();
        if (juce::File::isAbsolutePath(path) && juce::File(path).hasFileExtension("iso;bin;mdx;cue;akai;img"))
        {
            SampleRecord image;
            image.filePath = path;
            image.format = juce::File(path).getFileExtension().substring(1).toUpperCase();
            openDiscImage(image);
            return;
        }
        if (discBrowser) { discBrowser->closeImage(); discBrowser->setVisible(false); }
        // The folder tree re-selects the restored folder on its own after a background index
        // arrives. That is not a folder change and must not drop the project's sample.
        if (path == selectedFolder) return;
        // A folder is a new scope over the whole catalog; a result set belongs to the previous one.
        clearSimilarMode();
        selectedFolder = std::move(path); pageOffset = 0;
        sessionSamplePath.clear(); markSessionStateDirty();
        reloadLibraryInteractive();
    };
    folders.onDiscFolder = [this](const juce::String& image, DiscEntryId directory)
    {
        if (! discBrowser || ! discBrowser->canReuseImage(juce::File(image)))
        {
            SampleRecord record;
            record.filePath = image;
            record.format = juce::File(image).getFileExtension().substring(1).toUpperCase();
            openDiscImage(record);
        }
        if (discBrowser)
        {
            discBrowser->setVisible(true);
            discBrowser->showDirectory(directory);
        }
    };
    folders.onContextMenu = [this](const juce::String& path, bool allSamples, juce::Point<int> position)
    {
        showFolderContextMenu(path, allSamples, position);
    };
    favorites.onFolder = [this](juce::String path)
    {
        if (path.isEmpty()) return;
        // As above: a programmatic re-selection of the folder already shown keeps the sample and
        // the tree selection.
        if (path == selectedFolder) return;
        if (discBrowser) { discBrowser->closeImage(); discBrowser->setVisible(false); }
        folders.clearSelection();
        clearSimilarMode();
        selectedFolder = std::move(path); pageOffset = 0;
        sessionSamplePath.clear(); markSessionStateDirty();
        reloadLibraryInteractive();
    };
    favorites.onContextMenu = [this](const juce::String& path, bool, juce::Point<int> position)
    {
        showFavoriteContextMenu(path, position);
    };
    addFolder.onClick = [this] { chooseFolder(); };
    rescan.onClick = [this] { requestScan(false); };
    newFiles.onClick = [this] { scanRoots(false, true); };
    newFiles.setButtonText("Rescan and analyze new files");
    reanalyze.onClick = [this] { requestScan(true); };
    smartButton.onClick = [this]
    {
        if (! smart || ! readRepo) return;
        if (isSplitRunning())
        {
            status.setText("Wait for Split to finish.",juce::dontSendNotification);
            return;
        }
        if (indexer && indexer->progress().running)
        {
            status.setText("Wait for the library scan to finish before smart analysis.",juce::dontSendNotification);
            return;
        }
        if (smart->progress().running)
        {
            status.setText("Smart metadata analysis is already running.", juce::dontSendNotification);
            return;
        }
        if (! smart->start())
            status.setText("Smart metadata analysis could not start.",juce::dontSendNotification);
        else smartWasRunning = true;
    };
    smartButton.setTooltip("Read Type / BPM / Key metadata for missing or changed files in the background");
    addAndMakeVisible(libraryMenu);
    libraryMenu.setComponentID("libraryMenu");
    libraryMenu.setTrailingIcon(ActionIcon::chevronDown);
    libraryMenu.setWantsKeyboardFocus(false);
    libraryMenu.setMouseClickGrabsKeyboardFocus(false);
    for (auto* c : { &addFolder, &rescan, &newFiles, &reanalyze, &smartButton }) c->setVisible(false);
    libraryHeading.setVisible(false);
    libraryMenu.onClick = [this]
    {
        juce::PopupMenu menu;
        menu.setLookAndFeel(&look);
        // Keep every item clickable even while a background job runs. The actions report what to
        // wait for instead of leaving the whole menu grey and apparently broken.
        if (embeddedUi)
        {
            menu.addSectionHeader("Scanning and file processing run in the SONICATOR app");
        }
        else
        {
            menu.addItem(1, "Add folder...");
            menu.addItem(2, "Rescan");
            menu.addItem(3, "Rescan and analyze new files");
            menu.addSeparator();
            menu.addItem(4, "Reanalyze all");
            menu.addItem(5, "Smart metadata");
            menu.addSeparator();
        }
        menu.addItem(14, "Save current as collection...", ! filter.isSimilarView());
        menu.addSeparator();
        menu.addItem(6, "Show ignored", true, filter.showIgnored);
        menu.addItem(8, "Ignore symlinks", true, filter.ignoreSymlinks);
        menu.addItem(9, "Show loops", true, filter.showLoops);
        menu.addItem(10, "Show one-shots", true, filter.showOneShots);
        if (! embeddedUi)
        {
            menu.addSeparator();
            menu.addItem(7, "Find duplicates...");
            menu.addItem(12, "Find similar to file...");
            menu.addItem(13, vectorPass != nullptr && vectorPass->isRunning()
                                  ? "Stop describing library for similar search"
                                  : "Describe library for similar search...");
        }
        // The results view has a chip of its own; this is the same way out when a narrow window
        // has no room for chips.
        if (filter.isSimilarView())
        {
            menu.addSeparator();
            menu.addItem(11, "Show all samples");
        }
        menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&libraryMenu),
            [safe = juce::Component::SafePointer<MainComponent>(this)](int result)
            {
                if (! safe) return;
                switch (result)
                {
                    case 1: safe->chooseFolder(); break;
                    case 2: safe->requestScan(false); break;
                    case 3: safe->scanRoots(false, true); break;
                    case 4: safe->requestScan(true); break;
                    case 5: safe->smartButton.onClick(); break;
                    case 7: safe->openDuplicateCleanup(); break;
                    case 11: safe->exitSimilarSearch(); break;
                    case 12: safe->chooseSimilarQueryFile(); break;
                    case 13: safe->toggleLibraryVectorPass(); break;
                    case 14: safe->promptSaveSmartCollection(); break;
                    case 8: safe->setIgnoreSymlinks(! safe->filter.ignoreSymlinks); break;
                    case 9:
                        safe->filter.showLoops = ! safe->filter.showLoops;
                        safe->showLoops.setToggleState(safe->filter.showLoops, juce::dontSendNotification);
                        safe->persistStructureFilters();
                        safe->pageOffset = 0;
                        safe->reloadLibrary();
                        break;
                    case 10:
                        safe->filter.showOneShots = ! safe->filter.showOneShots;
                        safe->showOneShots.setToggleState(safe->filter.showOneShots, juce::dontSendNotification);
                        safe->persistStructureFilters();
                        safe->pageOffset = 0;
                        safe->reloadLibrary();
                        break;
                    case 6:
                        if (safe->readRepo == nullptr) break;
                        safe->filter.showIgnored = ! safe->filter.showIgnored;
                        safe->persistShowIgnored();
                        safe->pageOffset = 0;
                        safe->ensureSelectedFolderVisible();
                        safe->reloadLibrary();
                        safe->requestFolderTreeRefresh();
                        safe->refreshFavorites();
                        break;
                    default: break;
                }
            });
    };
    addChildComponent(scanLoad);
    scanLoad.setComponentID("scanLoad");
    scanLoad.setTooltip("Active workers / limit. Change the analysis load now.");
    scanLoad.onClick = [this]
    {
        juce::PopupMenu menu;
        menu.setLookAndFeel(&getLookAndFeel());
        menu.addItem(1, "Eco (1)");
        menu.addItem(2, "Balanced (2)");
        menu.addItem(3, "Performance (4)");
        menu.addColouredItem((int) AppSettings::Load::Unlimited,
                             "Unlimited (" + juce::String(availableAnalysisWorkers()) + ")",
                             theme::danger, true, appSettings.analysisLoad == AppSettings::Load::Unlimited);
        juce::PopupMenu custom;
        for (int n = 1; n <= 8; ++n)
            custom.addItem(10 + n, juce::String(n), true,
                           appSettings.analysisLoad == AppSettings::Load::Custom && appSettings.customWorkers == n);
        menu.addSubMenu("Custom", custom);
        menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&scanLoad),
            [safe = juce::Component::SafePointer<MainComponent>(this)](int choice)
            {
                if (!safe || choice == 0) return;
                if (choice == (int) AppSettings::Load::Unlimited)
                {
                    if (safe->appSettings.analysisLoad == AppSettings::Load::Unlimited) return;
                    analysisLoadUi::confirmUnlimited(*safe, [safe]
                    {
                        if (!safe) return;
                        auto confirmed = safe->appSettings;
                        confirmed.analysisLoad = AppSettings::Load::Unlimited;
                        safe->applySettings(confirmed);
                    });
                    return;
                }
                auto next = safe->appSettings;
                next.analysisLoad = choice > 10 ? AppSettings::Load::Custom : static_cast<AppSettings::Load>(choice);
                if (choice > 10) next.customWorkers = choice - 10;
                safe->applySettings(next);
            });
    };
    pause.onClick = [this]
    {
        // Pause and Cancel act on whichever background job is running.
        if (indexer && indexer->progress().running)
            indexer->setPaused(! indexer->progress().paused);
        else if (smart && smart->progress().running)
            smart->setPaused(! smart->progress().paused);
    };
    cancel.onClick = [this]
    {
        if (fullScanRunning()) jobs.cancelPipeline();
        if (spectralAnalysis && spectralAnalysis->isRunning()) { spectralAnalysis->cancel(); return; }
        if (splitter && splitter->progress().running) splitter->cancel();
        else if (indexer && indexer->progress().running) indexer->cancel();
        else if (smart && smart->progress().running) smart->cancel();
        else if (tagging && tagging->progress().running) tagging->cancel();
        else if (autoTag && autoTag->progress().running) autoTag->cancel();
        else if (normalizer && normalizer->progress().running) normalizer->cancel();
        else if (vectorPass != nullptr && vectorPass->isRunning()) vectorPass->cancel();
    };
    settings.onClick = [this] { showSettings(); };
    tagFilter.onClick = [this] { showTagFilterMenu(); };
    starredButton.onClick = [this]
    {
        filter.starredOnly = ! filter.starredOnly; pageOffset = 0; reloadLibraryInteractive();
    };
    hideEmpty.setComponentID("hideEmpty");
    filter.hideEmpty = appSettings.hideEmpty;
    filter.showIgnored = appSettings.showIgnored;
    hideEmpty.setToggleState(filter.hideEmpty,juce::dontSendNotification);
    hideEmpty.setTooltip("Hide empty and unsupported files: silence below -60 dBFS, or a format this build cannot read");
    hideEmpty.onClick = [this]
    {
        filter.hideEmpty = hideEmpty.getToggleState();
        persistHideEmpty(); pageOffset = 0; reloadLibraryInteractive();
    };
    ignoreSymlinks.setComponentID("ignoreSymlinks");
    filter.ignoreSymlinks = appSettings.ignoreSymlinks;
    ignoreSymlinks.setToggleState(filter.ignoreSymlinks, juce::dontSendNotification);
    ignoreSymlinks.setTooltip("Hide files whose path is a symbolic link, such as copies replaced "
                              "by links in duplicate cleanup");
    ignoreSymlinks.onClick = [this] { setIgnoreSymlinks(ignoreSymlinks.getToggleState()); };
    showLoops.setComponentID("showLoops");
    filter.showLoops = appSettings.showLoops;
    showLoops.setToggleState(filter.showLoops, juce::dontSendNotification);
    showLoops.setTooltip("Show files the analysis confirmed as loops. With Show one-shots off, "
                         "only loops remain");
    showLoops.onClick = [this]
    {
        filter.showLoops = showLoops.getToggleState();
        persistStructureFilters(); pageOffset = 0; reloadLibraryInteractive();
    };
    showOneShots.setComponentID("showOneShots");
    filter.showOneShots = appSettings.showOneShots;
    showOneShots.setToggleState(filter.showOneShots, juce::dontSendNotification);
    showOneShots.setTooltip("Show files the analysis confirmed as one-shots. With Show loops off, "
                            "only one-shots remain");
    showOneShots.onClick = [this]
    {
        filter.showOneShots = showOneShots.getToggleState();
        persistStructureFilters(); pageOffset = 0; reloadLibraryInteractive();
    };
    typeFilter.setComponentID("typeFilter");
    typeFilter.setTooltip("Show one sample type, such as snare. Combines with tags, search and the "
                          "other filters");
    typeFilter.onClick = [this] { showTypeFilterMenu(); };
    updateTypeFilterChip();
    categoryFilter.setComponentID("categoryFilter");
    categoryFilter.setTooltip("Show one UCS category, such as FOLEY / Footsteps. Part of the Sound "
                              "Design module; combines with tags, search and the other filters");
    categoryFilter.onClick = [this] { showCategoryFilterMenu(); };
    updateCategoryFilterChip();
    applySoundDesignVisibility();
    clearFilters.onClick = [this]
    {
        search.clear(); pendingSearch.clear();
        filter.text.clear(); filter.includeTags.clear(); filter.excludeTags.clear();
        filter.matchAnyTag = false; filter.starredOnly = false;
        filter.hideDuplicates = false; filter.hideEmpty = false; filter.duplicateHash.clear();
        filter.types.clear();
        filter.categories.clear();
        filter.showLoops = true; filter.showOneShots = true;
        showLoops.setToggleState(true, juce::dontSendNotification);
        showOneShots.setToggleState(true, juce::dontSendNotification);
        updateTypeFilterChip();
        updateCategoryFilterChip();
        persistHideEmpty();
        persistStructureFilters();
        clearSimilarMode();
        pageOffset = 0;
        setIgnoreSymlinks(false);
    };
    editTags.onClick = [this] { showEditTagsMenu(); };
    pageSize = appSettings.pageSize;
    pageSizeBox.setComponentID("pageSize");
    pageSizeBox.addItem("100",100); pageSizeBox.addItem("1 000",1000);
    pageSizeBox.addItem("10 000",10000); pageSizeBox.addItem("All",1000000);
    pageSizeBox.setSelectedId(pageSize == 0 ? 1000000 : pageSize,juce::dontSendNotification);
    pageSizeBox.setTooltip("Rows shown on one page");
    pageSizeBox.onChange = [this]
    {
        const auto selected = pageSizeBox.getSelectedId();
        pageSize = selected == 1000000 ? 0 : selected;
        pageOffset = 0;
        try { settingsStore.update([this](AppSettings& saved) { saved.pageSize = pageSize; }); } catch (...) {}
        reloadLibraryInteractive();
        if (isShowing()) library.focusForNavigation();
    };
    previousPage.onClick = [this] { pageOffset = juce::jmax(0,pageOffset-pageSize); reloadLibraryInteractive(); };
    nextPage.onClick = [this] { pageOffset += pageSize; reloadLibraryInteractive(); };
    preview.onFileSavedInPlace = [this](const juce::File& target, int64_t sampleId)
    { startCatalogSync(target, sampleId, false); };
    preview.onCopySaved = [this](const juce::File& copy, int64_t templateId)
    { startCatalogSync(copy, templateId, true); };
    preview.onAction = [this] { if (isShowing()) library.focusForNavigation(); };
    preview.onSettingsChanged = [this] { persistPreviewSettings(); };
    preview.applyPersistedSettings(appSettings);
    for (auto* button : std::array<juce::Button*,21>{&scanLoad,&issuesButton,&addFolder,&rescan,&reanalyze,&newFiles,&smartButton,&pause,&cancel,&settings,
          &tagFilter,&starredButton,&typeFilter,&categoryFilter,&hideEmpty,&showLoops,&showOneShots,&clearFilters,&editTags,&previousPage,&nextPage})
    {
        button->setWantsKeyboardFocus(false); button->setMouseClickGrabsKeyboardFocus(false);
        if (button == &addFolder || button == &settings || button == &issuesButton) continue; // Modal dialogs must retain their own focus.
        auto action = button->onClick;
        button->onClick = [this,action] { if (action) action(); if (isShowing()) library.focusForNavigation(); };
    }
    // The result-set chip is a toolbar button too: it must never take focus from the table.
    similarChip.setWantsKeyboardFocus(false);
    similarChip.setMouseClickGrabsKeyboardFocus(false);
    editTags.setEnabled(false);
    clearFilters.setEnabled(false);
    // Lay out before the first tree build: JUCE sizes a TreeView's scrollable content when items
    // are created, so a tree populated while it is still 0x0 keeps truncating its rows.
    setSize(1280,800);
    try
    {
        writeDb = std::make_unique<Database>(dbPath); writeRepo = std::make_unique<SampleRepository>(*writeDb);
        // Only the application owns the catalog's schema. A plug-in checks the version and
        // refuses to touch a catalog written by another build, so opening it in a DAW can never
        // make the library unreadable to the application.
        if (embeddedUi)
            writeRepo->requireCompatibleSchema();
        else
            writeRepo->createTables();
        if (! embeddedUi && ! writeRepo->unsupportedPurgeComplete())
        {
            // Formats this build no longer indexes leave the catalog; the files stay on disk.
            if (purgeUnsupportedRows(*writeRepo) > 0)
                writeRepo->refreshDuplicates();
            writeRepo->markUnsupportedPurgeComplete();
        }
        readDb = std::make_unique<Database>(dbPath); readRepo = std::make_unique<SampleRepository>(*readDb);
        // The module can only show its column on a catalog this build has upgraded: the columns are
        // additive, so a catalog written by an older build (or opened by the plug-in before the
        // application ran) does not have them yet.
        applySoundDesignVisibility();
        if (! persistSessionState)
        {
            AcousticClassifierService::getSharedAdaptiveClassifier().loadFromRepository(*readRepo);
            loadShippedGlobalPrototypes();
        }
        session.attachCatalog(*readRepo, dbPath);
        registerBackgroundJobs();
        // A catalog written before the flag existed needs one pass before the view can hide links.
        if (! embeddedUi && filter.ignoreSymlinks && ! readRepo->symlinkFlagsComplete())
            startSymlinkFlagRefresh();
        indexer = std::make_unique<IndexingService>(*writeRepo);
        indexer->setWorkerLimit(appSettings.analysisWorkers());
        indexer->prepareSmartAudio(appSettings.autoSmartAnalysis);
        // Only a real application startup may register the user's system pack folders.
        if (persistSessionState)
        {
            const auto reasonPacks=juce::File::getSpecialLocation(juce::File::userHomeDirectory)
                .getChildFile("Library/Application Support/Propellerhead Software/Packs");
            const auto abletonPacks=juce::File::getSpecialLocation(juce::File::userMusicDirectory)
                .getChildFile("Ableton/Factory Packs");
            juce::StringArray packRoots;
            if (registerReasonPacks(*writeRepo,settingsStore,reasonPacks))
                packRoots.add(reasonPacks.getFullPathName());
            if (registerAbletonPacks(*writeRepo,settingsStore,abletonPacks))
                packRoots.add(abletonPacks.getFullPathName());
            if (! packRoots.isEmpty() && indexer->start(packRoots)) wasRunning=true;
            const auto saved=settingsStore.load();
            appSettings.reasonPacksAdded=saved.reasonPacksAdded;
            appSettings.abletonPacksAdded=saved.abletonPacksAdded;
        }
        smart = std::make_unique<SmartAnalysisService>(*writeRepo, appSettings.analysisWorkers());
        smart->setCategoryInference(appSettings.soundDesignEnabled);
        tagging = std::make_unique<TaggingService>(*writeRepo);
        tagging->onTagsChanged = [safe = juce::Component::SafePointer<MainComponent>(this)](std::vector<int64_t> ids)
        {
            juce::MessageManager::callAsync([safe, ids = std::move(ids)]
            {
                if (safe != nullptr) safe->triggerAdaptiveLearning(ids);
            });
        };
        autoTag = std::make_unique<AutoTagService>(*writeRepo);
        autoTag->setCategoryTagging(appSettings.soundDesignEnabled);
        splitter = std::make_unique<SplitService>();
        extractor = std::make_unique<ExtractService>();
        normalizer = std::make_unique<NormalizeService>();
        refreshFavorites();   // the favorites panel follows its visibility at once; its content
                              // arrives with the background build
        // A plugin restores its own project, never the application's last session.
        const auto initialFolder = embeddedUi ? embeddedSession.lastFolder : appSettings.lastFolder;
        const auto initialSample = embeddedUi ? embeddedSession.lastSamplePath
                                              : appSettings.lastSamplePath;
        applySessionSelection(initialFolder, initialSample);
        sessionDirty = false;
        status.setText(pendingInitialLoadStatus
            ? "Loading library..."
            : (catalogCount > 0 ? juce::String(catalogCount) + " samples loaded"
                                : "Ready. Add a folder to begin."),
            juce::dontSendNotification);
    }
    catch (const std::exception& e)
    {
        catalogOpenError = juce::String::fromUTF8(e.what());
        status.setText("Database error: " + catalogOpenError, juce::dontSendNotification);
    }
    const auto missing = missingRoots();
    if (! missing.isEmpty())
    {
        status.setText(juce::String(missing.size())
            + " catalog folder(s) not found on this computer. Settings > Relocate folders...",
            juce::dontSendNotification);
        status.setTooltip(missing.joinIntoString("\n"));
    }
    else if (engine.error().isNotEmpty())
    {
        status.setText("Audio device: " + engine.error(),juce::dontSendNotification);
    }
    pause.setEnabled(false); cancel.setEnabled(false);
    // A plugin browses the shared library; scanning, analysis and file processing stay in the
    // application, so two processes never run long writes against one catalog.
    addFolder.setEnabled(indexer != nullptr && ! embeddedUi);
    rescan.setEnabled(indexer != nullptr && ! embeddedUi);
    reanalyze.setEnabled(indexer != nullptr && ! embeddedUi);
    newFiles.setEnabled(indexer != nullptr && ! embeddedUi);
    smartButton.setEnabled(indexer != nullptr && ! embeddedUi);
    if (embeddedUi)
        for (auto* button : { &addFolder, &rescan, &reanalyze, &newFiles, &smartButton })
            button->setTooltip("Scanning and file processing run in the SONICATOR app");
    sendLookAndFeelChange();
    addKeyListener(&enterKeyListener);
    startTimerHz(10);
    if (writeRepo != nullptr && ! embeddedUi)
        featureV2Worker = std::make_unique<std::thread>([this, repo = writeRepo.get()]
        {
            if (persistSessionState)
            {
                loadShippedGlobalPrototypes();
                AcousticClassifierService::getSharedAdaptiveClassifier().loadFromRepository(*repo);
            }
            backfillFeatureV2(*repo, [this] { return cancelFeatureV2.load(); });
            if (! cancelFeatureV2.load())
                AcousticClassifierService::getSharedAdaptiveClassifier().loadFromRepository(*repo);
        });
    juce::Desktop::getInstance().addDarkModeSettingListener(this);
    if (!embeddedUi) loadDiskDeletions();
    registerCommands();
    if (persistSessionState && ! embeddedUi)
    {
        startContribution();
        if (! contributionConsentCurrent())
        {
            juce::Component::SafePointer<MainComponent> safe(this);
            juce::MessageManager::callAsync([safe]() mutable
            {
                if (safe != nullptr) safe->askContributionConsent();
            });
        }
    }
    // From here on every selection change is the user's, and may be stored in the project.
    sessionLive = true;
    if (appSettings.cloudView) setCloudMode(true);
    if (persistSessionState && ! embeddedUi)
    {
        // One check per launch, off the message thread. A failed or equal release stays silent.
        juce::Component::SafePointer<MainComponent> safe(this);
        juce::Timer::callAfterDelay(3000, [safe]
        {
            if (safe == nullptr) return;
            juce::Thread::launch([safe]
            {
                const auto release = updates::checkForUpdate(version());
                juce::MessageManager::callAsync([safe, release]
                {
                    if (safe == nullptr || release.error.isNotEmpty() || ! release.published
                        || ! release.newer) return;
                    presentUpdateDialog(safe, release, 20);
                });
            });
        });
    }
}
MainComponent::~MainComponent()
{
    // Let an active file replacement finish before tearing down the pool.
    cacheMaintenance.removeAllJobs(true, -1);
    if (issuesDialog) { issuesDialog->setLookAndFeel(nullptr); issuesDialog->exitModalState(0); }
    juce::PopupMenu::dismissAllActiveMenus();
    if (persistSessionState) saveSessionState();
    removeKeyListener(&enterKeyListener);
    juce::Desktop::getInstance().removeDarkModeSettingListener(this);
    stopTimer(); chooser.reset(); relocateDialog.deleteAndZero();
    engine.hover().stop(); // the plug-in's engine outlives this editor: never leave it sounding
    cancelSymlinkFlags = true;
    if (symlinkFlagWork.valid()) symlinkFlagWork.wait();
    cancelCreatedDates = true;
    if (createdDateWork.valid()) createdDateWork.wait();
    cancelSearchIndex = true;
    if (searchIndexWork.valid()) searchIndexWork.wait();
    cancelEffStructure = true;
    if (effStructureWork.valid()) effStructureWork.wait();
    session.detachCatalog();
    if (cleanupCatalogWork.valid()) cleanupCatalogWork.wait();
    if (folderGenreWork.valid()) folderGenreWork.wait();
    if (folderDeletionWork.valid()) folderDeletionWork.wait();
    folderDeletionProgress.deleteAndZero();
    if (cloudBuilder) cloudBuilder.reset(); // stops and waits for the layout worker
    if (hoverPool) { hoverPool->removeAllJobs(true, -1); hoverPool.reset(); }
    ++(*cloudHoverGeneration);
    embeddedSettingsPanel = nullptr;
    embeddedSettingsHost.deleteAndZero();
    embeddedDialogHost.deleteAndZero();
    settingsDialog.deleteAndZero(); audioDialog.deleteAndZero();
    // The duplicate window auditions through this component's preview; close it while that still
    // exists, so its destructor can restore the preview instead of touching a dying one.
    if (duplicateDialog != nullptr)
    {
        // Detach first: the window may be deleted after this destructor body, when the preview is
        // already gone. Nothing it reports may reach a half-destroyed component.
        if (auto* content = dynamic_cast<DuplicateCleanupDialog*>(
                duplicateDialog->getContentComponent()))
        {
            content->onAudition = nullptr;
            content->onStopAudition = nullptr;
            content->onFinished = nullptr;
            content->onCancel = nullptr;
            content->onRun = nullptr;
        }
        duplicateDialog->exitModalState(0);
        duplicateDialog = nullptr;
    }
    if (splitDialog != nullptr)
    {
        splitDialog->setLookAndFeel(nullptr);
        closeSplitDialog();
    }
    if (extractDialog != nullptr)
    {
        extractDialog->setLookAndFeel(nullptr);
        closeExtractDialog();
    }
    if (splitter) { splitter->cancel(); splitter->waitUntilFinished(-1); }
    if (extractor) { extractor->cancel(); extractor->waitUntilFinished(-1); }
    if (normalizer) { normalizer->cancel(); normalizer->waitUntilFinished(-1); }
    if (contributionScheduler != nullptr)
    {
        contributionScheduler->stop();
        contributionScheduler.reset();
    }
    contributionUploader.reset();
    {
        std::lock_guard lock(feedbackMutex);
        feedbackStop = true;
        feedbackWake.notify_all();
    }
    {
        std::lock_guard lock(catalogSyncMutex);
        catalogSyncStop = true;
    }
    if (catalogSyncWorker && catalogSyncWorker->joinable()) catalogSyncWorker->join();
    catalogSyncRequests.clear();
    if (typeFeedbackWorker && typeFeedbackWorker->joinable()) typeFeedbackWorker->join();
    cancelFeatureV2 = true;
    if (featureV2Worker && featureV2Worker->joinable()) featureV2Worker->join();
    if (vectorPass != nullptr) { vectorPass->cancel(); vectorPass->waitUntilFinished(-1); vectorPass.reset(); }
    if (similarSearch != nullptr) { similarSearch->stop(); similarSearch.reset(); }
    smart.reset(); indexer.reset(); tagging.reset(); autoTag.reset(); splitter.reset(); extractor.reset();
    normalizer.reset();
    finishDiskDeletions();
    setLookAndFeel(nullptr);
}
bool MainComponent::contains(const std::vector<int64_t>& values, int64_t id)
{
    return std::find(values.begin(), values.end(), id) != values.end();
}
void MainComponent::toggle(std::vector<int64_t>& values, int64_t id)
{
    const auto found = std::find(values.begin(), values.end(), id);
    if (found == values.end()) values.push_back(id); else values.erase(found);
}
void MainComponent::searchLibrary(const juce::String& text)
{
    pendingSearch = text;
    filter.text = text.trim();
    lastSearchChange = juce::Time::getMillisecondCounter();
    pageOffset = 0;
    reloadLibrary();
}
void MainComponent::recordSearchHistory(const juce::String& text)
{
    if (text.isEmpty()) return;
    if (! appSettings.searchHistory.contains(text))
    {
        appSettings.searchHistory.insert(0, text);
        while (appSettings.searchHistory.size() > 10) appSettings.searchHistory.remove(appSettings.searchHistory.size() - 1);
        try { settingsStore.update([this](AppSettings& saved) { saved.searchHistory = appSettings.searchHistory; }); } catch (...) {}
        search.setHistoryAvailable(true);
    }
}
void MainComponent::showSearchHistory()
{
    juce::PopupMenu menu;
    menu.setLookAndFeel(&look);
    const auto history = appSettings.searchHistory;
    if (history.isEmpty()) return;
    for (int i = 0; i < history.size(); ++i) menu.addItem(i + 1, history[i]);
    menu.addSeparator(); menu.addItem(100, "Clear history");
    juce::Component::SafePointer<MainComponent> safe(this);
    menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&search),
        [safe, history](int result)
        {
            if (safe == nullptr) return;
            if (result == 100)
            {
                safe->appSettings.searchHistory.clear();
                try { safe->settingsStore.update([](AppSettings& saved) { saved.searchHistory.clear(); }); } catch (...) {}
                if (safe->isShowing()) safe->search.grabKeyboardFocus();
                return;
            }
            if (result <= 0 || result > history.size())
            {
                if (safe->isShowing()) safe->search.grabKeyboardFocus();
                return;
            }
            safe->search.setText(history[result - 1], true);
            safe->searchLibrary(history[result - 1]);
            if (safe->isShowing()) safe->search.grabKeyboardFocus();
        });
}
void MainComponent::showSearchSyntaxHelp()
{
    // A popup over the field would hide the very text being explained, and the history menu opens on
    // the same control, so one of them wins: the menu closes the card.
    if (searchSyntaxHelp == nullptr) return;
    if (auto* active = juce::Component::getCurrentlyModalComponent(); active != nullptr) return;
    const auto bounds = search.getBounds();
    const int width = juce::jmax(320, juce::jmin(bounds.getWidth(), 560));
    searchSyntaxHelp->setBounds(bounds.getX(), bounds.getBottom() + studio::spacingTight,
                                width, searchSyntaxHelp->preferredHeight(width));
    searchSyntaxHelp->setVisible(true);
    searchSyntaxHelp->toFront(false);
    search.setSyntaxHelpVisible(true);
}
void MainComponent::hideSearchSyntaxHelp()
{
    if (searchSyntaxHelp == nullptr) return;
    searchSyntaxHelp->setVisible(false);
    search.setSyntaxHelpVisible(false);
}
void MainComponent::persistPreviewSettings()
{
    appSettings.midiPreview = preview.midiPreviewEnabled();
    appSettings.skipSilence = preview.skipSilenceEnabled();
    appSettings.snapToZeroCrossing = preview.snapToZeroCrossing();
    appSettings.autoPreview = preview.autoPreviewEnabled();
    appSettings.loopPreview = preview.loopEnabled();
    appSettings.rexGate = preview.rexGateEnabled();
    appSettings.spectrumView = preview.spectrumViewEnabled();
    appSettings.spectrumLogScale = preview.spectrumLogScale();
    try
    {
        settingsStore.update([this](AppSettings& saved)
        {
            saved.midiPreview = appSettings.midiPreview;
            saved.skipSilence = appSettings.skipSilence;
            saved.snapToZeroCrossing = appSettings.snapToZeroCrossing;
            saved.autoPreview = appSettings.autoPreview;
            saved.loopPreview = appSettings.loopPreview;
            saved.rexGate = appSettings.rexGate;
            saved.spectrumView = appSettings.spectrumView;
            saved.spectrumLogScale = appSettings.spectrumLogScale;
        });
    }
    catch (const std::exception& e)
    { status.setText("Cannot save preview settings: " + juce::String::fromUTF8(e.what()), juce::dontSendNotification); }
}

void MainComponent::persistHideEmpty()
{
    appSettings.hideEmpty = filter.hideEmpty;
    try { settingsStore.update([this](AppSettings& saved) { saved.hideEmpty = filter.hideEmpty; }); }
    catch (const std::exception& e)
    { status.setText("Cannot save Hide empty: " + juce::String::fromUTF8(e.what()), juce::dontSendNotification); }
}
void MainComponent::persistShowIgnored()
{
    appSettings.showIgnored = filter.showIgnored;
    try { settingsStore.update([this](AppSettings& saved) { saved.showIgnored = filter.showIgnored; }); }
    catch (const std::exception& e)
    { status.setText("Cannot save Show ignored: " + juce::String::fromUTF8(e.what()), juce::dontSendNotification); }
}
void MainComponent::persistStructureFilters()
{
    appSettings.showLoops = filter.showLoops;
    appSettings.showOneShots = filter.showOneShots;
    try
    {
        settingsStore.update([this](AppSettings& saved)
        {
            saved.showLoops = filter.showLoops;
            saved.showOneShots = filter.showOneShots;
        });
    }
    catch (const std::exception& e)
    { status.setText("Cannot save the structure filters: " + juce::String::fromUTF8(e.what()),
                     juce::dontSendNotification); }
}
void MainComponent::updateTypeFilterChip()
{
    typeFilter.setButtonText(filter.types.empty() ? juce::String("Type")
                                                  : "Type: " + filter.types.front());
    typeFilter.setToggleState(! filter.types.empty(), juce::dontSendNotification);
    // The chip measures its own text, so a longer "Type: Percussion" needs the bar laid out again.
    resized();
}
void MainComponent::clearTypeFilter()
{
    if (filter.types.empty()) return;
    filter.types.clear();
    updateTypeFilterChip();
    pageOffset = 0;
    reloadLibrary();
}
bool MainComponent::soundDesignEnabled() const
{
    // The columns are additive and are created by the application's own catalog open. A catalog
    // written by an older build, or opened read-only by the plug-in before the application ran,
    // has no such columns, and a sort or filter would fail on it: the module stays hidden there.
    if (readRepo == nullptr) return false;
    return modules::isEnabled(appSettings, modules::soundDesignId) && readRepo->hasUcsColumns();
}
void MainComponent::applySoundDesignVisibility()
{
    const bool on = soundDesignEnabled();
    const bool changed = on != soundDesignVisible;
    soundDesignVisible = on;
    // The stored categories stay in the catalog either way: switching the module off hides the
    // column, the chip and the row command and drops the active category filter so the table does
    // not keep narrowing by a control the user can no longer see. Every other condition stays.
    if (! on) filter.categories.clear();
    library.setCategoryColumnVisible(on);
    categoryFilter.setVisible(on);
    updateCategoryFilterChip();
    if (! changed) return;
    resized();
    // Turning it on fills the column from the catalog; turning it off drops the labels with the
    // filter. Either way the list is re-read once, through a query that matches what is on screen.
    // During construction the indexer does not exist yet; the first real load then already runs
    // with the module state in place.
    if (readRepo != nullptr && indexer != nullptr)
    {
        pageOffset = 0;
        reloadLibrary();
    }
}
void MainComponent::updateCategoryFilterChip()
{
    juce::String text("Category");
    if (! filter.categories.empty())
    {
        const auto& catalog = ucs::Catalog::get();
        // One category reads as its own name; a resolved set (a whole category or a search) counts.
        text = filter.categories.size() == 1 ? "Category: " + catalog.label(filter.categories.front())
                                             : "Category: " + juce::String((int) filter.categories.size());
        if (text.length() > 34) text = text.substring(0, 33) + juce::String::fromUTF8("\xe2\x80\xa6");
    }
    categoryFilter.setButtonText(text);
    categoryFilter.setToggleState(! filter.categories.empty(), juce::dontSendNotification);
    resized();
}
void MainComponent::clearCategoryFilter()
{
    if (filter.categories.empty()) return;
    filter.categories.clear();
    updateCategoryFilterChip();
    pageOffset = 0;
    reloadLibraryInteractive();
}
MainComponent::UcsImportPlan MainComponent::planUcsImport(const std::vector<SampleRecord>& records) const
{
    UcsImportPlan plan;
    if (readRepo == nullptr || records.empty()) return plan;
    std::vector<int64_t> ids;
    ids.reserve(records.size());
    for (const auto& record : records) ids.push_back(record.id);
    std::map<int64_t, int> sources;
    std::map<int64_t, juce::String> current;
    try
    {
        sources = readRepo->ucsSources(ids);
        current = readRepo->ucsCategories(ids);
    }
    catch (const std::exception&) { return plan; }
    for (const auto& record : records)
    {
        const auto sourceIt = sources.find(record.id);
        const int source = sourceIt == sources.end() ? 0 : sourceIt->second;
        // Embedded tags and manual decisions outrank the file name.
        if (source == (int) SampleRepository::UcsSource::embedded
            || source == (int) SampleRepository::UcsSource::manual
            || source == (int) SampleRepository::UcsSource::manualClear)
        {
            ++plan.manualKept;
            continue;
        }
        const auto catId = ucs::Catalog::catIdFromFileName(record.fileName);
        if (catId.isEmpty()) { ++plan.noCatId; continue; }
        const auto currentIt = current.find(record.id);
        if (currentIt != current.end() && currentIt->second == catId) continue; // already imported
        plan.pairs.push_back({ record.id, catId });
        ++plan.fromName;
    }
    return plan;
}
void MainComponent::importUcsFromNames(const std::vector<SampleRecord>& records)
{
    if (! soundDesignEnabled() || writeRepo == nullptr) return;
    const auto plan = planUcsImport(records);
    juce::String message;
    message << "The UCS CatID in a file name is read from its first field, and only when the "
            << "category table knows it.\n\n"
            << "Files whose name gives a category: " << plan.fromName << "\n"
            << "Kept manual decisions and embedded tags: " << plan.manualKept << "\n"
            << "No UCS name: " << plan.noCatId << "\n\n"
            << "Original files and their names are not changed. Repeating this is safe.";
    if (plan.pairs.empty())
    {
        status.setText(plan.manualKept > 0 ? "Every matching file is already classified by hand"
                                           : "No file name carries a known UCS category",
                       juce::dontSendNotification);
        return;
    }
    dialogs::showAlert(*this, "Import UCS categories", message,
        { { "Import", 1 }, { "Cancel", 0 } },
        [safe = juce::Component::SafePointer<MainComponent>(this), pairs = plan.pairs,
         catalogPath = dbPath](int choice)
        {
            if (safe == nullptr || choice != 1 || safe->dbPath != catalogPath
                || safe->writeRepo == nullptr)
                return;
            try
            {
                const auto outcome = safe->writeRepo->setUcsCategoryPairs(
                    pairs, SampleRepository::UcsSource::fileName);
                safe->reloadLibrary();
                safe->status.setText("Imported a UCS category into " + juce::String(outcome.changed)
                                         + " sample(s), " + juce::String(outcome.skipped)
                                         + " left as they were",
                                     juce::dontSendNotification);
            }
            catch (const std::exception& e)
            {
                safe->status.setText("Import failed: " + juce::String::fromUTF8(e.what()),
                                     juce::dontSendNotification);
            }
        });
}
void MainComponent::importUcsFromFolder(const juce::String& folder)
{
    if (! soundDesignEnabled() || readRepo == nullptr) return;
    std::vector<SampleRecord> records;
    try { records = readRepo->pageInFolder(folder, 1000000); }
    catch (const std::exception& e)
    {
        status.setText("Cannot read the folder: " + juce::String::fromUTF8(e.what()),
                       juce::dontSendNotification);
        return;
    }
    importUcsFromNames(records);
}
bool MainComponent::isFolderVisible(const juce::String& path) const
{
    if (readRepo == nullptr) return false;
    if (filter.showIgnored) return true;
    try { return ! isPathIgnored(path, readRepo->ignoredPaths()); }
    catch (...) { return true; }
}
void MainComponent::ensureSelectedFolderVisible()
{
    if (selectedFolder.isEmpty() || isFolderVisible(selectedFolder)) return;
    selectedFolder.clear();
    filter.folder.clear();
    folders.clearSelection();
    appSettings.lastFolder.clear();
    // The embedded window's selection belongs to the DAW project; the application's own last
    // folder in the shared settings file must survive.
    if (embeddedUi) return;
    try { settingsStore.update([](AppSettings& saved) { saved.lastFolder.clear(); }); } catch (...) {}
}
void MainComponent::setTagFilters(std::vector<int64_t> include, std::vector<int64_t> exclude, bool matchAny)
{
    filter.includeTags = std::move(include);
    filter.excludeTags = std::move(exclude);
    filter.matchAnyTag = matchAny;
    pageOffset = 0;
    reloadLibrary();
}
void MainComponent::chooseFolder()
{
    if (embeddedUi)
    {
        status.setText("Adding folders runs in the SONICATOR app.", juce::dontSendNotification);
        return;
    }
    chooser = std::make_unique<juce::FileChooser>("Choose a sample folder");
    chooser->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories,
        [safe = juce::Component::SafePointer<MainComponent>(this)](const juce::FileChooser& fc)
        {
            auto folder = fc.getResult();
            if (safe && folder.isDirectory()) safe->beginImport(folder);
        });
}
void MainComponent::beginImport(const juce::File& folder)
{
    if (embeddedUi)
    {
        status.setText("Adding folders runs in the SONICATOR app.", juce::dontSendNotification);
        return;
    }
    if (isSplitRunning())
    {
        status.setText("Wait for Split to finish.", juce::dontSendNotification);
        return;
    }
    if (indexer == nullptr) return;
    if (indexer->progress().running)
    {
        status.setText("Wait for the library scan to finish before adding a folder.",
                       juce::dontSendNotification);
        return;
    }
    try
    {
        // Adding a folder is an explicit request: a previous Remove or Ignore of this folder or
        // any ancestor no longer keeps the chosen subtree out of the scan.
        writeRepo->unignoreCoveringFolders(folder.getFullPathName());
        writeRepo->addRoot(folder.getFullPathName()); requestFolderTreeRefresh(); refreshFavorites();
        if (indexer->start({folder.getFullPathName()})) { wasRunning = true; reloadLibrary(); }
    }
    catch (const std::exception& e) { status.setText(juce::String::fromUTF8(e.what()),juce::dontSendNotification); }
}
bool MainComponent::removeFolderFromLibrary(const juce::String& path)
{
    if (readRepo == nullptr || writeRepo == nullptr) return false;
    const auto target = canonicalFolderPath(path);
    if (target.isEmpty()) return false;
    if (folderDeletionWork.valid() || cleanupCatalogWork.valid() || folderGenreWork.valid() || isSplitRunning() || (indexer != nullptr && indexer->progress().running)
        || (smart != nullptr && smart->progress().running)
        || (tagging != nullptr && tagging->progress().running)
        || (autoTag != nullptr && autoTag->progress().running))
    {
        status.setText("Wait for background work to finish before removing a folder.", juce::dontSendNotification);
        return false;
    }
    try
    {
        startFolderRemoval(juce::File(target), {});
        return true;
    }
    catch (const std::exception& e)
    {
        status.setText("Could not remove the folder: " + juce::String::fromUTF8(e.what()), juce::dontSendNotification);
        return false;
    }
}
void MainComponent::applyFolderRemoval(const juce::String& target, const FolderRemoval& removal)
{
    auto favorites = appSettings.favoriteFolders;
    bool favoritesChanged = false;
    for (int i = favorites.size(); --i >= 0;)
    {
        const auto favorite = canonicalFolderPath(favorites[i]);
        if (favorite == target || juce::File(favorite).isAChildOf(juce::File(target)))
        { favorites.remove(i); favoritesChanged = true; }
    }
    if (favoritesChanged)
    {
        settingsStore.update([&favorites](AppSettings& saved) { saved.favoriteFolders = favorites; });
        appSettings.favoriteFolders = favorites;
    }
    auto aliases = appSettings.folderAliases;
    bool aliasesChanged = false;
    const auto aliasKeys = aliases.getAllKeys();
    for (int i = aliases.size(); --i >= 0;)
    {
        const auto aliasPath = canonicalFolderPath(aliasKeys[i]);
        if (aliasPath != target && ! juce::File(aliasPath).isAChildOf(juce::File(target))) continue;
        aliases.remove(i);
        aliasesChanged = true;
    }
    if (aliasesChanged)
    {
        settingsStore.update([&aliases](AppSettings& saved) { saved.folderAliases = aliases; });
        appSettings.folderAliases = aliases;
        folders.setFolderAliases(aliases);
        this->favorites.setFolderAliases(aliases);
    }
    if (! selectedFolder.isEmpty()
        && (canonicalFolderPath(selectedFolder) == target
            || juce::File(selectedFolder).isAChildOf(juce::File(target))))
    {
        selectedFolder.clear();
        filter.folder.clear();
    }
    if (! appSettings.lastFolder.isEmpty()
        && (canonicalFolderPath(appSettings.lastFolder) == target
            || juce::File(appSettings.lastFolder).isAChildOf(juce::File(target))))
    {
        appSettings.lastFolder.clear();
        settingsStore.update([](AppSettings& saved) { saved.lastFolder.clear(); });
    }
    if (! sessionSamplePath.isEmpty()
        && (sessionSamplePath == target || juce::File(sessionSamplePath).isAChildOf(juce::File(target))))
    {
        selectedSampleId = 0;
        sessionSamplePath.clear();
        markSessionStateDirty();
    }
    reloadLibrary();
    requestFolderTreeRefresh();
    refreshFavorites();
    ensureSelectedFolderVisible();
    status.setText("Removed " + juce::String(removal.rowsRemoved) + " catalogued file(s) from " + target
        + ". Files on disk are unchanged."
        + (removal.wasRoot ? " The folder is no longer a library root."
                           : juce::String())
        + " It stays out of scanning until you add it again.",
        juce::dontSendNotification);
}

void MainComponent::requestScan(bool reanalyzeAll)
{
    if (embeddedUi)
    {
        status.setText("Scanning runs in the SONICATOR app.", juce::dontSendNotification);
        return;
    }
    if (isSplitRunning())
    {
        status.setText("Wait for Split to finish.", juce::dontSendNotification);
        return;
    }
    if (! indexer || ! readRepo) return;
    if (indexer->progress().running)
    {
        status.setText("Wait for the library scan to finish before starting another scan.",
                       juce::dontSendNotification);
        return;
    }
    juce::StringArray roots;
    try { roots = readRepo->roots(); }
    catch (const std::exception& e) { status.setText(juce::String::fromUTF8(e.what()),juce::dontSendNotification); return; }
    if (roots.isEmpty()) { status.setText("Add a folder first.",juce::dontSendNotification); return; }
    const auto safe = juce::Component::SafePointer<MainComponent>(this);
    if (! reanalyzeAll)
    {
        dialogs::showAlert(*this, "Rescan library",
            "Walk every registered folder and analyze files that are new, changed or previously failed. "
            "Unchanged analyzed files are skipped.\n\nA large library can take a long time.",
            { { "Rescan", 1 }, { "Cancel", 0 } },
            [safe](int choice) { if (safe != nullptr && choice == 1) safe->scanRoots(false); },
            juce::MessageBoxIconType::QuestionIcon);
        return;
    }
    dialogs::showAlert(*this, "Reanalyze all",
        "Recompute the measured features of every file in the catalog, including files that have not changed. "
        "\n\nOn a large library this can take a long time. Completed results are saved if you cancel.",
        { { "Reanalyze", 1 }, { "Cancel", 0 } },
        [safe](int choice) { if (safe != nullptr && choice == 1) safe->scanRoots(true); },
        juce::MessageBoxIconType::WarningIcon);
}
void MainComponent::scanRoots(bool force, bool newOnly)
{
    if (embeddedUi)
    {
        status.setText("Scanning runs in the SONICATOR app.", juce::dontSendNotification);
        return;
    }
    if (isSplitRunning())
    {
        status.setText("Wait for Split to finish.", juce::dontSendNotification);
        return;
    }
    if (! indexer) return;
    if (indexer->progress().running)
    {
        status.setText("Wait for the library scan to finish before starting another scan.",
                       juce::dontSendNotification);
        return;
    }
    try
    {
        auto roots = readRepo->roots();
        if (roots.isEmpty()) { status.setText("Add a folder first.",juce::dontSendNotification); return; }
        const bool started = newOnly ? indexer->startNewOnly(roots) : indexer->start(roots,force);
        if (started) { wasRunning = true; reloadLibrary(); }
    }
    catch (const std::exception& e) { status.setText(juce::String::fromUTF8(e.what()),juce::dontSendNotification); }
}
juce::File MainComponent::backupCatalog()
{
    auto* repo = writeRepo != nullptr ? writeRepo.get() : readRepo.get();
    if (repo == nullptr) throw std::runtime_error("Database is not open");
    auto folder = dbPath.getParentDirectory().getChildFile("backups");
    const auto stamp = juce::Time::getCurrentTime().formatted("%Y%m%d-%H%M%S");
    auto target = folder.getChildFile("sonicator-" + stamp + ".sqlite").getNonexistentSibling();
    repo->backupTo(target);
    status.setText("Backup saved: " + target.getFullPathName(),juce::dontSendNotification);
    status.setTooltip(target.getFullPathName());
    return target;
}
juce::StringArray MainComponent::missingRoots() const
{
    juce::StringArray out;
    if (! readRepo) return out;
    try
    {
        for (const auto& root : readRepo->roots())
            if (! juce::File(root).isDirectory()) out.add(root);
    }
    catch (const std::exception&) {}
    return out;
}
bool MainComponent::refreshIfCatalogChanged()
{
    if (! readRepo) return false;
    if (pageSize == 0 && indexer != nullptr && indexer->progress().running) return false;
    try { if (readRepo->count() == totalCatalogCount) return false; }
    catch (const std::exception&) { return false; }
    reloadLibrary();
    return true;
}
void MainComponent::reloadLibrary()
{
    if (! readRepo) return;
    if (roundTagMenu != nullptr) roundTagMenu->close();
    if (discBrowser) discBrowser->setHideEmpty(filter.hideEmpty);
    try
    {
        ensureSelectedFolderVisible();
        applyLibraryQueryResult(session.runSyncQuery(*readRepo, soundDesignEnabled(), selectedSampleId));
    }
    catch (const std::exception& e) { status.setText(juce::String::fromUTF8(e.what()),juce::dontSendNotification); }
}
void MainComponent::reloadLibraryInteractive()
{
    if (persistSessionState && session.hasAsyncQueryRunner())
        requestAsyncLibraryQuery();
    else
        reloadLibrary();
}
void MainComponent::requestAsyncLibraryQuery()
{
    if (! readRepo) return;
    if (! session.hasAsyncQueryRunner())
    {
        reloadLibrary();
        return;
    }
    if (roundTagMenu != nullptr) roundTagMenu->close();
    if (discBrowser) discBrowser->setHideEmpty(filter.hideEmpty);
    ensureSelectedFolderVisible();
    juce::Component::SafePointer<MainComponent> safe(this);
    session.requestAsyncQuery(*readRepo, soundDesignEnabled(), selectedSampleId,
        [safe](LibraryQueryResult result)
        {
            if (safe != nullptr)
            {
                safe->activeLibraryQuery = 0;
                safe->applyLibraryQueryResult(std::move(result));
            }
        });
    activeLibraryQuery = libraryQueryGeneration;
}
void MainComponent::applyLibraryQueryResult(LibraryQueryResult&& result)
{
    if (result.error.isNotEmpty())
    {
        status.setText(result.error, juce::dontSendNotification);
        return;
    }
    totalCatalogCount = result.totalCatalogCount;
    library.setIgnoredPaths(result.ignoredPaths);
    pageOffset = result.pageOffset;
    catalogCount = result.catalogCount;
    int shown = 0;
    if (result.pageSize == 0)
    {
        shown = catalogCount;
        library.setVirtualSamples(std::move(result.virtualIds), [this](const std::vector<int64_t>& pageIds)
        {
            FileListPanel::LoadedRows loaded;
            if (readRepo != nullptr)
            {
                loaded.records = readRepo->recordsByIds(pageIds);
                loaded.tags = readRepo->tagsForSamples(pageIds);
                loaded.duplicates = readRepo->duplicateCounts(pageIds);
                loaded.smart = readRepo->smartDisplays(pageIds);
                loaded.stereoPairs = readRepo->stereoPairPartners(pageIds);
                if (soundDesignEnabled())
                    for (const auto& [sampleId, catId] : readRepo->ucsCategories(pageIds))
                        loaded.ucs[sampleId] = ucs::Catalog::get().label(catId);
            }
            return loaded;
        });
        countLabel.setText(juce::String(catalogCount) + (filter.hasTextOrTagFilter() ? " matching" : " samples")
            + "  |  all on one page",juce::dontSendNotification);
        previousPage.setEnabled(false); nextPage.setEnabled(false);
    }
    else
    {
        shown = (int) result.pageSamples.size();
        library.setSamples(std::move(result.pageSamples), true);
        library.setRowTags(std::move(result.rowTags));
        library.setDuplicateCounts(std::move(result.duplicateCounts));
        library.setSmartDisplays(std::move(result.smartDisplays));
        library.setStereoPairs(std::move(result.stereoPairs));
        if (soundDesignEnabled())
        {
            std::map<int64_t, juce::String> labels;
            for (const auto& [sampleId, catId] : result.ucsCategories)
                labels[sampleId] = ucs::Catalog::get().label(catId);
            library.setUcsCategoryLabels(std::move(labels));
        }
        else library.setUcsCategoryLabels({});
        juce::String text = juce::String(catalogCount) + (filter.hasTextOrTagFilter() ? " matching" : " samples")
            + "  |  " + juce::String(shown) + " on page " + juce::String(pageOffset / result.pageSize + 1);
        if (filter.matchAnyTag && ! filter.includeTags.empty()) text += "  |  any tag";
        countLabel.setText(text, juce::dontSendNotification);
        previousPage.setEnabled(pageOffset > 0); nextPage.setEnabled(pageOffset + result.pageSize < catalogCount);
    }
    // The results view replaces the ordinary count with "N similar to <file>", including how
    // much of the catalog the background pass has described so far. Leaving the mode must also
    // drop the tooltip that caption installed.
    countLabel.setTooltip({});
    if (filter.similarView) updateSimilarCaption();
    allTags = std::move(result.allTags);
    updateTagControls();
    refreshSmartCollections();
    rootsLabel.setText(result.roots.isEmpty() ? "No sample folders yet.\n\nOriginal files stay untouched."
        : "FOLDERS\n\n" + result.roots.joinIntoString("\n\n"), juce::dontSendNotification);
    updateSelectedTags();
    if (result.selectedSample && result.selectedSample->id == selectedSampleId)
    {
        updateSelectionStatus(*result.selectedSample);
        if (pendingAnalysisSelection == selectedSampleId && result.selectedSample->version != pendingAnalysisVersion)
        {
            pendingAnalysisSelection = 0;
            refreshAnalysis(analysisFor(*result.selectedSample));
        }
    }
    else if (selectedSampleId <= 0)
        selectionStatus.setText("No sample selected", juce::dontSendNotification);
    (void) shown;
    if (pendingInitialLoadStatus)
    {
        pendingInitialLoadStatus = false;
        const bool busy = (indexer != nullptr && indexer->progress().running)
            || (smart != nullptr && smart->progress().running);
        if (! busy && missingRoots().isEmpty() && engine.error().isEmpty())
        {
            status.setText(catalogCount > 0
                ? juce::String(catalogCount) + " samples loaded"
                : "Ready. Add a folder to begin.", juce::dontSendNotification);
        }
    }
    if (pendingRestoreSamplePath.isNotEmpty())
    {
        auto toRestore = std::move(pendingRestoreSamplePath);
        pendingRestoreSamplePath.clear();
        const juce::ScopedValueSetter<bool> restoring(restoringSession, true);
        restoreSampleSelection(toRestore);
    }
    if (cloudVisible)
        updateCloudMatches();
}
void MainComponent::updateTagControls()
{
    const auto active = (int) (filter.includeTags.size() + filter.excludeTags.size());
    tagFilter.setButtonText(active > 0 ? "Tags (" + juce::String(active) + ")" : "Tags");
    tagFilter.setToggleState(active > 0 || filter.matchAnyTag, juce::dontSendNotification);
    starredButton.setToggleState(filter.starredOnly,juce::dontSendNotification);
    hideEmpty.setToggleState(filter.hideEmpty,juce::dontSendNotification);
    showLoops.setToggleState(filter.showLoops, juce::dontSendNotification);
    showOneShots.setToggleState(filter.showOneShots, juce::dontSendNotification);
    ignoreSymlinks.setToggleState(filter.ignoreSymlinks,juce::dontSendNotification);
    clearFilters.setEnabled(filter.hasTextOrTagFilter());
    similarChip.setVisible(filter.isSimilarView());
    // Chips measure their own text, and "Tags (2)" is wider than "Tags".
    resized();
}
void MainComponent::updateSelectionStatus(const SampleRecord& r)
{
    if (r.version == pendingAnalysisVersion) pendingAnalysisSelection = r.id;
    juce::String text = r.filePath;
    if (readRepo != nullptr)
    {
        SmartDisplay d;
        try { d = readRepo->smartDisplays({ r.id })[r.id]; } catch (...) {}
        auto field = [&d](int column)
        {
            juce::String value;
            if (column == 13)
            {
                value = d.structure.isNotEmpty()
                            ? d.structure
                            : (d.pipelineState == SmartPipelineState::NotAnalyzed ? "--" : "?");
                if (d.structureOverride == OverrideState::Value) value += " (manual)";
                else if (d.structureOverride == OverrideState::Unknown) value = "manual: unknown";
                else if (d.structureOverride == OverrideState::NotApplicable) value = "manual: n/a";
                if (d.structureState == SmartState::Conflicting) value += " (conflict)";
                else if (d.structureState == SmartState::Ambiguous) value += " (ambiguous)";
            }
            else if (column == 10)
            {
                value = d.type.isNotEmpty() ? d.type : (d.pipelineState == SmartPipelineState::NotAnalyzed ? "--" : "?");
                if (d.typeOverride == OverrideState::Value) value += " (manual)";
                else if (d.typeOverride == OverrideState::Unknown) value = "manual: unknown";
                else if (d.typeOverride == OverrideState::NotApplicable) value = "manual: n/a";
                if (d.typeState == SmartState::Conflicting) value += " (conflict)";
                else if (d.typeState == SmartState::Ambiguous) value += " (ambiguous)";
            }
            else if (column == 11)
            {
                value = d.hasBpm ? (std::abs(d.bpm - std::round(d.bpm)) < 0.05
                                        ? juce::String((int) std::round(d.bpm))
                                        : juce::String(d.bpm, 1))
                                 : (d.bpmState == SmartState::NotApplicable
                                    || d.bpmState == SmartState::Unsupported)
                                       ? juce::String("n/a")
                                       : (d.pipelineState == SmartPipelineState::NotAnalyzed ? "--" : "?");
                if (d.bpmOverride == OverrideState::Value) value += " (manual)";
                else if (d.bpmOverride == OverrideState::Unknown) value = "manual: unknown";
                else if (d.bpmOverride == OverrideState::NotApplicable) value = "manual: n/a";
                if (d.bpmState == SmartState::Conflicting) value += " (conflict)";
                else if (d.bpmState == SmartState::Ambiguous) value += " (ambiguous)";
            }
            else
            {
                value = d.key.isNotEmpty() ? d.key
                        : (d.keyState == SmartState::NotApplicable
                           || d.keyState == SmartState::Unsupported)
                              ? juce::String("n/a")
                              : (d.pipelineState == SmartPipelineState::NotAnalyzed ? "--" : "?");
                if (d.keyOverride == OverrideState::Value) value += " (manual)";
                else if (d.keyOverride == OverrideState::Unknown) value = "manual: unknown";
                else if (d.keyOverride == OverrideState::NotApplicable) value = "manual: n/a";
                if (d.keyState == SmartState::Conflicting) value += " (conflict)";
                else if (d.keyState == SmartState::Ambiguous) value += " (ambiguous)";
            }
            if (d.pipelineState == SmartPipelineState::Stale) value += " (stale)";
            if (d.pipelineState == SmartPipelineState::Error) value += " (error)";
            return value;
        };
        text += "   |   Type: " + field(10) + "   Structure: " + field(13)
              + "   BPM: " + field(11) + "   Key: " + field(12)
              + "   Pitch: " + pitchDisplayText(d);
        if (const auto tags = readRepo->tagsForSample(r.id); ! tags.empty())
        {
            juce::StringArray names;
            for (const auto& tag : tags) names.add(tag.name);
            text += "   |   Tags: " + names.joinIntoString(", ");
        }
    }
    text += "   |   " + r.format
          + (r.sampleRate > 0 ? "  " + juce::String(r.sampleRate / 1000.0, 1) + " kHz" : juce::String())
          + (r.numChannels > 0 ? "  " + juce::String(r.numChannels) + " ch" : juce::String())
          + (r.bitsPerSample > 0 ? "  " + juce::String(r.bitsPerSample) + "-bit" : juce::String())
          + (r.duration > 0 ? "  " + juce::String(r.duration, 2) + " s" : juce::String());
    if (r.starred) text += "   |   Starred";
    if (r.missing) text += "   |   FILE MISSING";
    if (r.error.isNotEmpty()) text += "   |   " + r.error;
    selectionStatus.setText(text, juce::dontSendNotification);
    selectionStatus.setTooltip(r.filePath);
}
void MainComponent::updateSelectedTags()
{
    if (selectedSampleId <= 0 || ! readRepo)
    {
        selectedTags.setTags({});
        editTags.setEnabled(false);
        return;
    }
    selectedTags.setTags(readRepo->tagsForSample(selectedSampleId));
    editTags.setEnabled(true);
    resized();
}
void MainComponent::removeTagFromSamples(const std::vector<int64_t>& sampleIds, int64_t tagId)
{
    if (writeRepo == nullptr || sampleIds.empty() || tagId <= 0) return;
    const auto visible = writeRepo->visibleIds(sampleIds);
    if (visible.empty()) return;
    writeRepo->recordTagEvidence(visible, tagId, false);
    triggerAdaptiveLearning(visible);
    status.setText("Tag removed from " + juce::String(visible.size()) + " sample(s)",
                   juce::dontSendNotification);
    reloadLibrary();
}
void MainComponent::startCatalogSync(const juce::File& file, int64_t sampleId, bool isCopy)
{
    if (writeRepo == nullptr) return;
    status.setText(isCopy ? "Adding the copy to the catalog..." : "Updating the catalog...",
                   juce::dontSendNotification);
    enqueueCatalogSync(file, sampleId, isCopy);
}

void MainComponent::enqueueCatalogSync(const juce::File& file, int64_t sampleId, bool isCopy)
{
    auto* repo = writeRepo.get();
    if (repo == nullptr) return;
    {
        std::lock_guard lock(catalogSyncMutex);
        if (catalogSyncStop) return;
        catalogSyncRequests.push_back({ file, sampleId, isCopy });
        // A running drain loop takes the new request on its next round; nothing to start.
        if (catalogSyncQueued) return;
        catalogSyncQueued = true;
    }
    // The previous worker has already drained and is only posting its final message, so this join
    // is short. Long reanalysis never happens while the message thread waits here.
    if (catalogSyncWorker && catalogSyncWorker->joinable()) catalogSyncWorker->join();
    auto safe = juce::Component::SafePointer<MainComponent>(this);
    catalogSyncWorker = std::make_unique<std::thread>([this, repo, safe]()
    {
        runCatalogSyncQueue(*repo, safe);
    });
}

void MainComponent::runCatalogSyncQueue(SampleRepository& repo,
                                        juce::Component::SafePointer<MainComponent> safe)
{
    bool reload = false;
    juce::StringArray messages;
    for (;;)
    {
        std::vector<CatalogSyncRequest> batch;
        {
            std::lock_guard lock(catalogSyncMutex);
            if (catalogSyncStop)
            {
                catalogSyncRequests.clear();
                catalogSyncQueued = false;
                break;
            }
            batch.swap(catalogSyncRequests);
            if (batch.empty())
            {
                catalogSyncQueued = false;
                break;
            }
        }
        for (const auto& request : batch)
        {
            try
            {
                const auto result = request.isCopy
                    ? addCatalogCopy(repo, request.file, request.sampleId)
                    : refreshCatalogFile(repo, request.file);
                if (result.ok)
                {
                    messages.add((request.isCopy ? "Added to the catalog: " : "Catalog updated: ")
                                 + request.file.getFileName());
                    reload = true;
                }
                else
                    messages.add(result.error);
            }
            catch (const std::exception& error)
            {
                messages.add(juce::String::fromUTF8(error.what()));
            }
        }
    }
    juce::MessageManager::callAsync([safe, messages, reload]()
    {
        if (safe == nullptr) return;
        if (! messages.isEmpty())
        {
            auto text = messages.joinIntoString("  |  ");
            if (messages.size() > 3)
                text = messages[0] + "  |  " + messages[1] + "  |  " + messages[2]
                    + "  (+" + juce::String(messages.size() - 3) + " more)";
            safe->status.setText(text, juce::dontSendNotification);
            safe->status.setTooltip(messages.joinIntoString("\n"));
        }
        if (reload) safe->reloadLibrary();
    });
}

void MainComponent::setBpmForRows(const std::vector<int64_t>& ids, double bpm)
{
    if (writeRepo == nullptr || ids.empty()) return;
    bpm = juce::jlimit(manualBpmMin, manualBpmMax, bpm);
    SmartOverride value;
    value.numericValue = bpm;
    try
    {
        for (const auto id : ids) writeRepo->setSmartOverride(id, SmartField::Bpm, value);
        writeRepo->touchFeedback(ids);
    }
    catch (const std::exception& error)
    {
        status.setText(juce::String::fromUTF8(error.what()), juce::dontSendNotification);
        return;
    }
    reloadLibrary();
    refreshAnalysisAfterBpmChange(ids);
    status.setText("BPM " + juce::String(bpm, bpm == std::round(bpm) ? 0 : 1)
        + " set for " + juce::String((int) ids.size()) + " sample(s)", juce::dontSendNotification);
}

void MainComponent::clearBpmForRows(const std::vector<int64_t>& ids)
{
    if (writeRepo == nullptr || ids.empty()) return;
    int cleared = 0;
    try
    {
        for (const auto id : ids)
        {
            const auto displays = writeRepo->smartDisplays({ id });
            const auto found = displays.find(id);
            if (found == displays.end() || found->second.bpmOverride != OverrideState::Value) continue;
            writeRepo->clearSmartOverride(id, SmartField::Bpm);
            ++cleared;
        }
        if (cleared == 0) return;
        writeRepo->touchFeedback(ids);
    }
    catch (const std::exception& error)
    {
        status.setText(juce::String::fromUTF8(error.what()), juce::dontSendNotification);
        return;
    }
    reloadLibrary();
    refreshAnalysisAfterBpmChange(ids);
    status.setText("Manual BPM cleared for " + juce::String(cleared) + " sample(s)",
                   juce::dontSendNotification);
}

void MainComponent::refreshAnalysisAfterBpmChange(const std::vector<int64_t>& changed)
{
    // The table reloads itself, but the hero block and the card keep the tempo they were given:
    // a correction has to show up in the panel without reselecting the row.
    if (readRepo == nullptr || selectedSampleId <= 0) return;
    if (std::find(changed.begin(), changed.end(), selectedSampleId) == changed.end()) return;
    if (auto selected = readRepo->findById(selectedSampleId)) refreshAnalysis(analysisFor(*selected));
}

void MainComponent::scaleSelectedBpm(double factor)
{
    if (readRepo == nullptr || writeRepo == nullptr || selectedSampleId <= 0) return;
    if (factor <= 0.0 || library.getSelectedRowCount() != 1) return;
    const auto displays = readRepo->smartDisplays({ selectedSampleId });
    const auto found = displays.find(selectedSampleId);
    if (found == displays.end() || ! found->second.hasBpm) return;
    const double next = found->second.bpm * factor;
    if (next < manualBpmMin || next > manualBpmMax)
    {
        // The chips are disabled for this case; this only guards a stale panel frame.
        status.setText("BPM " + juce::String(next, next == std::round(next) ? 0 : 1)
            + " is outside " + juce::String(manualBpmMin, 0) + " to "
            + juce::String(manualBpmMax, 0), juce::dontSendNotification);
        return;
    }
    // Two decimals keep the doubled or halved value of a fractional detection tidy in the catalog.
    setBpmForRows({ selectedSampleId }, std::round(next * 100.0) / 100.0);
}

void MainComponent::tapBpmForSelection(double bpm)
{
    if (writeRepo == nullptr || selectedSampleId <= 0) return;
    if (library.getSelectedRowCount() != 1 || ! (bpm > 0.0)) return;
    // Every tap of a sequence lands here, so the number in the panel follows the clicks; the store
    // clamps a tempo outside the manual range the same way Set BPM does.
    setBpmForRows({ selectedSampleId }, std::round(bpm * 100.0) / 100.0);
}

void MainComponent::setSelectedBpm(double bpm)
{
    if (writeRepo == nullptr || selectedSampleId <= 0) return;
    if (library.getSelectedRowCount() != 1) return;
    if (! (bpm >= manualBpmMin && bpm <= manualBpmMax)) return;
    setBpmForRows({ selectedSampleId }, std::round(bpm * 100.0) / 100.0);
}

void MainComponent::prepareForQuit(std::function<void(bool)> done)
{
    if (folderDeletionWork.valid())
    {
        done(false);
        return;
    }
    preview.withUnsavedEditsConfirmed(std::move(done));
}

void MainComponent::selectSample(const SampleRecord& r)
{
    if (preview.hasUnsavedEdits())
    {
        pendingSample = r;
        const auto editingId = selectedSampleId;
        auto safe = juce::Component::SafePointer<MainComponent>(this);
        preview.withUnsavedEditsConfirmed([safe, editingId](bool proceed)
        {
            if (safe == nullptr) return;
            if (! proceed)
            {
                if (editingId != 0) safe->library.selectSampleById(editingId);
                safe->pendingSample.reset();
                return;
            }
            auto next = safe->pendingSample;
            safe->pendingSample.reset();
            if (next.has_value()) safe->loadSelectedSample(*next);
        });
        return;
    }
    loadSelectedSample(r);
}
void MainComponent::refreshAnalysis(AnalysisContent content)
{
    keyBpm.setValues(content.key, content.bpm, content.bpmCanDouble, content.bpmCanHalve);
    analysisCard.setContent(std::move(content));
    resized();   // the card's height inside the viewport follows its content
}

void MainComponent::showAnalysisPlaceholder()
{
    keyBpm.setValues({}, {});
    analysisCard.showPlaceholder("Select a sample to inspect its measured audio features.");
    resized();
}

AnalysisContent MainComponent::analysisFor(const SampleRecord& r) const
{
    auto dbfs = [](double v) { return v > 0 ? juce::String(juce::Decibels::gainToDecibels(v),1) + " dBFS" : "-inf dBFS"; };
    AnalysisContent card;
    card.title = r.fileName;
    if (r.version == pendingAnalysisVersion)
    {
        card.meta = r.format + "  |  Analysis pending";
        card.notes.push_back("Preview is available while measurements are pending.");
        return card;
    }
    card.meta = r.format + " В· " + juce::String(r.numChannels) + " ch В· "
        + (r.sampleRate > 0 ? juce::String(r.sampleRate / 1000, 1) + " kHz" : juce::String("unknown rate"))
        + " В· " + (r.bitsPerSample > 0 ? juce::String(r.bitsPerSample) + " bit" : juce::String("unknown depth"));
    card.stats.push_back({ formatLengthText(r.duration), "Length" });
    card.stats.push_back({ r.sampleRate > 0 ? juce::String(r.sampleRate/1000,1) + " kHz" : juce::String("N/A"), "Rate" });
    card.stats.push_back({ r.bitsPerSample > 0 ? juce::String(r.bitsPerSample) : juce::String("N/A"), "Bit depth" });
    card.stats.push_back({ dbfs(r.peakLevel), "Peak" });
    card.stats.push_back({ dbfs(r.rmsLevel), "RMS" });
    card.stats.push_back({ juce::String(r.spectralCentroid,0) + " Hz", "Centroid" });
    card.stats.push_back({ juce::String(r.spectralRolloff,0) + " Hz", "Rolloff" });
    card.stats.push_back({ juce::String(r.spectralFlatness,4), "Flatness" });
    if (r.isDiscEntry())
    {
        card.notes.push_back("Inside image " + juce::File(r.containerPath).getFileName());
        card.notes.push_back("Entry " + r.discPath);
        card.notes.push_back("Decoded on demand; the image is never extracted.");
    }
    if (readRepo != nullptr)
    {
        // Where a genre came from decides how much a person should trust it, so the card names
        // the source next to the value.
        const auto displays = readRepo->smartDisplays({ r.id });
        const auto found = displays.find(r.id);
        // Key and BPM are the two values a person looks for first: they go big above the tiles.
        if (found != displays.end())
        {
            const auto& d = found->second;
            card.key = d.key.isNotEmpty() ? d.key
                     : d.keyState == SmartState::NotApplicable ? juce::String("n/a")
                                                               : juce::String("--");
            // The hero always has a tempo field to aim at: a file without one reads "n/a" and the
            // double-click there is how it gains one.
            card.bpm = d.hasBpm ? juce::String(d.bpm, d.bpm >= 100.0 ? 0 : 1) : juce::String("n/a");
            // A correction that would leave the manual tempo range is offered disabled, so a
            // click can never store a different number than the one it showed.
            card.bpmCanDouble = d.hasBpm && d.bpm * 2.0 <= manualBpmMax;
            card.bpmCanHalve = d.hasBpm && d.bpm * 0.5 >= manualBpmMin;
        }
        else
        {
            card.key = "--";
            card.bpm = "n/a";
        }
        if (found != displays.end() && found->second.genre.isNotEmpty())
        {
            const auto& d = found->second;
            const auto source = d.genreOverride == OverrideState::Value ? juce::String("manual")
                : d.genreState == SmartState::Ambiguous ? juce::String("ambiguous")
                : juce::String("automatic");
            card.stats.push_back({ d.genre, "Genre В· " + source });
        }
        else if (found != displays.end() && found->second.genreOverride == OverrideState::Unknown)
            card.stats.push_back({ "unknown", "Genre В· manual" });
    }
    if (r.missing) card.notes.push_back("File is missing");
    if (r.error.isNotEmpty()) card.notes.push_back(r.error);
    if (readRepo != nullptr)
    {
        if (const auto duplicate = readRepo->duplicateInfo(r.id))
        {
            card.stats.push_back({ juce::String::charToString(0x00d7) + juce::String(duplicate->groupSize),
                                   "Duplicates" });
            if (duplicate->representativeId != r.id)
            {
                card.notes.push_back("Shown copy is not the catalog representative.");
                card.notes.push_back("Representative: " + duplicate->representativePath);
            }
            for (const auto& copy : readRepo->duplicateMembers(r.id))
                if (copy.id != r.id)
                    card.notes.push_back(copy.filePath + (copy.missing ? juce::String("  (missing)") : juce::String()));
        }
    }
    card.tooltip = r.filePath;
    return card;
}

void MainComponent::loadSelectedSample(const SampleRecord& r)
{
    if (cloudPanel != nullptr && cloudVisible)
    {
        cloudPanel->setSelectedSample(r.id);
        cloudHoverEnd();
    }
    const int selectedRows = library.getSelectedRowCount();
    if (selectedRows > 1)
    {
        // A batch is a library operation, not an audition: no single waveform or sound should
        // look as if it belonged to the whole selection.
        selectedSampleId = 0;
        preview.editingSampleId = 0;
        sessionSamplePath.clear();
        markSessionStateDirty();
        preview.clearSource();
        // The selection still has a useful answer: every tag on any selected file, once.
        std::vector<int64_t> ids;
        for (const auto& sample : library.getSelectedSamples()) ids.push_back(sample.id);
        std::map<int64_t, Tag> unique;
        if (readRepo != nullptr)
            for (const auto& [sampleId, tags] : readRepo->tagsForSamples(ids))
                for (const auto& tag : tags) unique[tag.id] = tag;
        std::vector<Tag> unionTags;
        for (const auto& [id, tag] : unique) { juce::ignoreUnused(id); unionTags.push_back(tag); }
        std::sort(unionTags.begin(), unionTags.end(),
                  [](const Tag& a, const Tag& b) { return a.name.compareIgnoreCase(b.name) < 0; });
        selectedTags.setTags(unionTags);
        editTags.setEnabled(false); // editing a batch would need its own menu; display only
        AnalysisContent card;
        card.title = juce::String(ids.size()) + " samples selected";
        card.meta = juce::String(unionTags.size()) + " unique tags on the selection";
        card.notes = { unionTags.empty()
                           ? juce::String("Tags apply to the whole selection.")
                           : juce::String("Alt+click a tag to remove it from every selected file.") };
        refreshAnalysis(std::move(card));
        selectionStatus.setText(juce::String(selectedRows) + " samples selected",
                                juce::dontSendNotification);
        selectionStatus.setTooltip({});
        return;
    }
    selectedSampleId = r.id;
    preview.editingSampleId = r.id;
    sessionSamplePath = r.filePath;
    markSessionStateDirty();
    refreshAnalysis(analysisFor(r));
    updateSelectionStatus(r);
    updateSelectedTags();
    if (r.isDiscEntry())
    {
        ensureDiscBrowser();
        DiscEntryId parent, entry;
        parent.value = (uint64_t) r.discParent.getLargeIntValue();
        entry.value = (uint64_t) r.discEntry.getLargeIntValue();
        status.setText("Loading " + r.fileName + " from "
            + juce::File(r.containerPath).getFileName() + "...", juce::dontSendNotification);
        discBrowser->previewEntry(juce::File(r.containerPath), parent, entry, r.fileName);
        return;
    }
    if (isDiscImageFormat(r.format))
    {
        // A metadata-only image never leaves the previous source audible under a new label.
        preview.clearDiscSource();
        status.setText(r.error.isNotEmpty() ? r.error
            : "Double-click the image to browse partitions, folders and samples", juce::dontSendNotification);
        return;
    }
    if (! preview.loadFile(juce::File(r.filePath))) status.setText(engine.error(),juce::dontSendNotification);
}
void MainComponent::clearSampleSelection()
{
    auto safe = juce::Component::SafePointer<MainComponent>(this);
    preview.withUnsavedEditsConfirmed([safe](bool proceed)
    {
        if (safe != nullptr && proceed) safe->clearSampleSelectionNow();
    });
}
void MainComponent::clearSampleSelectionNow()
{
    library.selectRows({});
    selectedSampleId = 0;
    preview.editingSampleId = 0;
    sessionSamplePath.clear();
    markSessionStateDirty();
    preview.clearSource();
    updateSelectedTags();
    showAnalysisPlaceholder();
    analysisCard.setTooltip({});
    selectionStatus.setText("No sample selected", juce::dontSendNotification);
    selectionStatus.setTooltip({});
}

bool MainComponent::EnterKeyListener::keyPressed(const juce::KeyPress& key, juce::Component*)
{
    return key.getKeyCode() == juce::KeyPress::returnKey && owner.openSelectedDiscIfAny();
}

bool MainComponent::openSelectedDiscIfAny()
{
    if (discBrowser != nullptr && discBrowser->isVisible()) return false;
    const auto selected = library.getSelectedSamples();
    if (selected.empty()) return false;
    if (! selected[0].isDiscEntry() && ! isDiscImageFormat(selected[0].format)) return false;
    openDiscImage(selected[0]);
    return true;
}

bool MainComponent::keyPressed(const juce::KeyPress& key)
{
    // Every bound command resolves through one router, so a menu hint and the working key can
    // never disagree. Text fields, dialogs and the shortcut recorder are excluded inside it.
    if (dispatchCommandKey(key)) return true;
    // Enter opens the selected container wherever focus is; ordinary rows keep their normal
    // transport keys. This also drives the session-restored row without a mouse click.
    if (key.getKeyCode() == juce::KeyPress::returnKey && openSelectedDiscIfAny()) return true;
    // Every bound key is resolved by the router above; the preview only sees keys the router did
    // not consume, so a removed or rebound shortcut can never fall back to its old default.
    return preview.keyPressed(key);
}

void MainComponent::ensureDiscBrowser()
{
    if (discBrowser) return;
    discBrowser = std::make_unique<DiscBrowserPanel>();
    discBrowser->onSelectionBegin = [this] { engine.stop(); };
    discBrowser->onImageError = [this](const juce::File& image, const juce::String& error)
    {
        folders.setDiscError(image.getFullPathName(), true);
        status.setText(error, juce::dontSendNotification);
    };
    discBrowser->onTreeReady = [this](const juce::File& image, DiscEntryId root, const std::vector<DiscEntry>& entries)
    {
        folders.setDiscFolders(image.getFullPathName(), root, entries);
    };
    discBrowser->onError = [this](const juce::String& message)
    {
        status.setText(message, juce::dontSendNotification);
    };
    discBrowser->onExit = [this]
    {
        if (discBrowser != nullptr) { discBrowser->closeImage(); discBrowser->setVisible(false); }
        library.focusForNavigation();
    };
    discBrowser->onSampleSelected = [this](const juce::File& container, const juce::String& stem,
                                           SampleAudioPtr audio)
    {
        if (! discBrowser || discBrowser->openedImage() != container) return;
        if (! discBrowser->isVisible())
        {
            // A hidden preview belongs to the library selection. Ignore a decode that finished
            // after the user selected another row (ordinary file, image or different entry).
            const auto current = selectedSampleId > 0 && readRepo != nullptr
                ? readRepo->findById(selectedSampleId) : std::nullopt;
            if (! current || ! current->isDiscEntry() || current->containerPath != container.getFullPathName()
                || current->fileName != stem) return;
        }
        if (! preview.loadDiscSample(container, stem, std::move(audio), false, 0, 0, false, true))
            status.setText(engine.error(), juce::dontSendNotification);
        else
            status.setText("Inside " + container.getFileName() + "  В·  " + stem, juce::dontSendNotification);
    };
    addChildComponent(*discBrowser);
}
void MainComponent::openDiscImage(const SampleRecord& r)
{
    auto safe = juce::Component::SafePointer<MainComponent>(this);
    const auto record = r;
    preview.withUnsavedEditsConfirmed([safe, record](bool proceed)
    {
        if (safe != nullptr && proceed) safe->openDiscImageNow(record);
    });
}
void MainComponent::openDiscImageNow(const SampleRecord& r)
{
    if (r.isDiscEntry())
    {
        DiscEntryId parent, entry;
        parent.value = (uint64_t) r.discParent.getLargeIntValue();
        entry.value = (uint64_t) r.discEntry.getLargeIntValue();
        ensureDiscBrowser();
        discBrowser->setBounds(library.getBounds());
        discBrowser->setHideEmpty(filter.hideEmpty);
        discBrowser->setVisible(true);
        discBrowser->toFront(true);
        discBrowser->previewEntry(juce::File(r.containerPath), parent, entry, r.fileName);
        return;
    }
    if (! isDiscImageFormat(r.format)) return;
    if (isIncompatible(r.compatibility))
    {
        status.setText(r.error.isNotEmpty() ? r.error : "This image is not supported", juce::dontSendNotification);
        return;
    }
    ensureDiscBrowser();
    discBrowser->setBounds(library.getBounds());
    discBrowser->setHideEmpty(filter.hideEmpty);
    discBrowser->setVisible(true);
    discBrowser->toFront(true);
    if (discBrowser->canReuseImage(juce::File(r.filePath)))
    {
        discBrowser->refreshFolderTree();
        discBrowser->showDirectory({});
        return;
    }
    discBrowser->open(juce::File(r.filePath));
}
void MainComponent::markSessionStateDirty()
{
    if (restoringSession || ! sessionLive) return;
    sessionDirty = true;
    // The plugin stores the same two values in the DAW project instead of settings.json.
    if (embeddedSession.onChanged != nullptr)
        embeddedSession.onChanged(selectedFolder, sessionSamplePath);
}
void MainComponent::flushSessionState()
{
    saveSessionState();
}
void MainComponent::applySessionSelection(const juce::String& folder, const juce::String& sample)
{
    if (readRepo == nullptr) return;
    // Restoring a project is not a user edit: no selection callback and no dirty session while it
    // runs, exactly as when the window opens with the same values.
    const juce::ScopedValueSetter<bool> restoring(restoringSession, true);
    selectedFolder.clear();
    if (folder.isNotEmpty()
        && juce::File(folder).isDirectory()
        && readRepo->countInFolder(folder) > 0)
        selectedFolder = folder;
    pendingTreeSelection = selectedFolder;
    requestFolderTreeRefresh();
    if (persistSessionState && session.hasAsyncQueryRunner() && ! embeddedUi)
    {
        pendingInitialLoadStatus = true;
        pendingRestoreSamplePath = sample;
        requestAsyncLibraryQuery();
        return;
    }
    pendingInitialLoadStatus = false;
    pendingRestoreSamplePath.clear();
    reloadLibrary();
    restoreSampleSelection(sample);
}
void MainComponent::restoreSampleSelection(const juce::String& sample)
{
    if (readRepo == nullptr || sample.isEmpty()) return;
    const auto record = readRepo->findByPath(sample);
    if (! record.has_value()) return;
    const bool inScope = selectedFolder.isEmpty()
        || juce::File(record->filePath).isAChildOf(juce::File(selectedFolder));
    if (! inScope || ! library.selectSampleById(record->id)) return;
    selectedSampleId = record->id;
    sessionSamplePath = record->filePath;
    updateSelectionStatus(*record);
    updateSelectedTags();
    // The restored sample is shown by the preview; the analysis card must match it.
    refreshAnalysis(analysisFor(*record));
    if (record->isDiscEntry())
    {
        preview.clearDiscSource();
        status.setText("Inside " + juce::File(record->containerPath).getFileName()
            + "  В·  " + record->discPath + ". Press Enter to open the image.",
            juce::dontSendNotification);
    }
    else if (isDiscImageFormat(record->format))
    {
        preview.clearDiscSource();
        status.setText("Double-click the image or press Enter to browse its contents",
                      juce::dontSendNotification);
    }
    // Restored projects never start playback: a host opening a session must stay silent.
    else preview.loadFile(juce::File(record->filePath), false);
}
void MainComponent::saveSessionState()
{
    if (! sessionDirty) return;
    // An embedded window's session belongs to the DAW project, not to the application's file.
    if (embeddedUi) return;
    try
    {
        settingsStore.update([this](AppSettings& saved)
        {
            saved.lastFolder = selectedFolder;
            saved.lastSamplePath = sessionSamplePath;
        });
        sessionDirty = false;
        lastSessionSaveMs = juce::Time::getMillisecondCounter();
    }
    catch (const std::exception& e)
    {
        status.setText("Session state was not saved: " + juce::String::fromUTF8(e.what()),
            juce::dontSendNotification);
    }
}
void MainComponent::requestFolderTreeRefresh()
{
    if (readRepo == nullptr) return;
    FolderIndexRequest request;
    request.roots = readRepo->roots();
    request.ignored = readRepo->ignoredPaths();
    request.revealIgnored = filter.showIgnored;
    request.showAllSamples = true;
    juce::Component::SafePointer<MainComponent> safe(this);
    session.requestFolderIndex(*readRepo, request, [safe](FolderIndex index)
    {
        if (safe != nullptr) safe->applyFolderIndex(std::move(index));
    });
}
void MainComponent::applyFolderIndex(FolderIndex index)
{
    lastFolderIndex = std::move(index);
    folders.applyIndex(lastFolderIndex, true);
    applyFavoritesIndex();
    if (pendingTreeSelection.isNotEmpty())
    {
        folders.selectPath(pendingTreeSelection);
        pendingTreeSelection.clear();
    }
    resized();
}
void MainComponent::applyFavoritesIndex()
{
    const bool hasFavorites = ! appSettings.favoriteFolders.isEmpty();
    if (hasFavorites)
        favorites.applyIndex(folderIndexUnderRoots(lastFolderIndex, appSettings.favoriteFolders), false);
    else
        favorites.applyIndex({}, false);
    favoritesLabel.setVisible(hasFavorites);
    favorites.setVisible(hasFavorites);
    favoritesSplitter.setVisible(hasFavorites);
    if (! hasFavorites) favorites.clearSelection();
}
void MainComponent::refreshFavorites()
{
    if (readRepo == nullptr) return;
    // The folder structure comes from the last background build; changing favorites only picks a
    // different subtree out of it, so this stays instant.
    applyFavoritesIndex();
    resized();
}
bool MainComponent::isFavoriteFolder(const juce::String& path) const
{
    const auto target = canonicalFolderPath(path);
    if (target.isEmpty()) return false;
    for (const auto& favorite : appSettings.favoriteFolders)
        if (canonicalFolderPath(favorite) == target) return true;
    return false;
}
bool MainComponent::isUnderFavoriteFolder(const juce::String& path) const
{
    const juce::File target(canonicalFolderPath(path));
    if (target.getFullPathName().isEmpty()) return false;
    for (const auto& favorite : appSettings.favoriteFolders)
    {
        const juce::File root(canonicalFolderPath(favorite));
        if (target != root && target.isAChildOf(root)) return true;
    }
    return false;
}
void MainComponent::toggleFavoriteFolder(const juce::String& path)
{
    const auto target = canonicalFolderPath(path);
    if (target.isEmpty()) return;
    auto next = appSettings.favoriteFolders;
    bool removed = false;
    for (int i = next.size(); --i >= 0;)
        if (canonicalFolderPath(next[i]) == target) { next.remove(i); removed = true; }
    if (! removed)
    {
        if (isUnderFavoriteFolder(target))
        {
            status.setText("This folder is already visible inside a favorite.",juce::dontSendNotification);
            return;
        }
        // A parent favorite contains the whole subtree; drop roots that would duplicate it.
        for (int i = next.size(); --i >= 0;)
            if (juce::File(canonicalFolderPath(next[i])).isAChildOf(juce::File(target)))
                next.remove(i);
        next.add(target);
    }
    try
    {
        settingsStore.update([&next](AppSettings& saved) { saved.favoriteFolders = next; });
        appSettings.favoriteFolders = next;
        refreshFavorites();
        status.setText(removed ? "Removed from favorites: " + target
                               : "Added to favorites: " + target,juce::dontSendNotification);
    }
    catch (const std::exception& e)
    {
        status.setText("Could not save favorites: " + juce::String::fromUTF8(e.what()),juce::dontSendNotification);
    }
}
bool MainComponent::isDiscDropTarget(const juce::StringArray& files)
{
    for (const auto& path : files)
        if (isDiscExtractSource(juce::File(path))) return true;
    return false;
}
bool MainComponent::isInterestedInFileDrag(const juce::StringArray& files)
{
    if (isDiscDropTarget(files)) return true;
    // One audio file dropped on the window is a reference to search with. A catalog cannot be
    // written by a plug-in, so the cache would have nowhere to go there.
    if (embeddedUi || writeRepo == nullptr || files.size() != 1) return false;
    const juce::File file(files[0]);
    return file.existsAsFile() && FileScanner::isSupportedFormat(file)
        && ! FileScanner::isMetadataOnlyFormat(file) && ! isDiscExtractSource(file);
}
void MainComponent::fileDragEnter(const juce::StringArray& files, int, int)
{
    if (! isInterestedInFileDrag(files) || isDiscDropTarget(files)) return;
    status.setText("Drop to find sounds similar to " + juce::File(files[0]).getFileName(),
                   juce::dontSendNotification);
}
void MainComponent::fileDragExit(const juce::StringArray&)
{
    // The hint must not outlive the gesture: an abandoned drag leaves the status line empty, the
    // way it was before the file came over the window.
    if (status.getText().startsWith("Drop to find sounds similar"))
        status.setText({}, juce::dontSendNotification);
}
void MainComponent::filesDropped(const juce::StringArray& files, int, int)
{
    std::vector<juce::File> images;
    std::set<juce::String> seen;
    for (const auto& path : files)
    {
        const juce::File file(path);
        if (! isDiscExtractSource(file)) continue;
        if (seen.insert(file.getFullPathName()).second) images.push_back(file);
    }
    if (! images.empty())
    {
        startExtract(images);
        return;
    }
    if (files.size() == 1 && isInterestedInFileDrag(files))
        findSimilarForFile(juce::File(files[0]));
}
void MainComponent::timerCallback()
{
    finishFolderDeletion();
    if (folderDeletionWork.valid()) return;
    engine.servicePendingHostActions();
    const auto nowMs = juce::Time::getMillisecondCounter();
    if (readRepo && isShowing() && (int32_t)(nowMs - nextExternalCatalogCheck) >= 0)
    {
        nextExternalCatalogCheck = nowMs + 1500;
        const auto version = session.observedDataVersion();
        const bool changed = observedCatalogVersion >= 0 && version >= 0 && version != observedCatalogVersion;
        observedCatalogVersion = version;
        if (changed && (!indexer || !indexer->progress().running) && (!smart || !smart->progress().running))
            reloadLibraryInteractive();
    }
    pollMatchBatch();
    pollSimilarSearch();
    pollCloudBuild();
    if (cloudVisible && cloudPanel != nullptr && cloudBuilder != nullptr)
    {
        const auto now = juce::Time::getMillisecondCounter();
        if (cloudBuildScheduled && (int32_t) (now - cloudBuildAtMs) >= 0)
        {
            cloudBuildScheduled = false;
            if (! cloudBuilder->isRunning()) cloudBuilder->startCatalog(dbPath);
        }
        // Tag edits arrive from menus, AutoTag jobs and background services; the tag table carries
        // their count and colour, so one cheap poll catches every path without hooking each one.
        if (! cloudBuilder->isRunning() && ! cloudBuildScheduled && readRepo != nullptr)
        {
            auto tags = readRepo->tags();
            bool changed = tags.size() != cloudTagSnapshot.size();
            if (! changed)
                for (size_t i = 0; i < tags.size(); ++i)
                {
                    const auto& a = tags[i];
                    const auto& b = cloudTagSnapshot[i];
                    if (a.id != b.id || a.colour != b.colour || a.sampleCount != b.sampleCount || a.name != b.name)
                    {
                        changed = true;
                        break;
                    }
                }
            if (changed)
            {
                cloudTagSnapshot = std::move(tags);
                requestCloudBuild();
            }
        }
        if (engine.isPlaying() && engine.hover().isPlaying()) engine.hover().stop();
    }
    // The catalog's busy state changes while Settings is open; the page must follow it instead
    // of keeping the snapshot taken when the window was created.
    if (settingsPanel != nullptr) settingsPanel->setBusyState(indexer && indexer->progress().running);
    if (embeddedSettingsPanel != nullptr)
        embeddedSettingsPanel->setBusyState(indexer && indexer->progress().running);
    if (settingsDialog == nullptr) settingsPanel = nullptr;
    if (! indexer) return;
    const auto p = indexer->progress();
    const auto s = smart ? smart->progress() : SmartProgress {};
    const bool spectraRunning = spectralAnalysis && spectralAnalysis->isRunning();
    const bool showLoad = !embeddedUi && (p.running || s.running);
    if (showLoad)
    {
        const auto active = p.running ? p.activeWorkers : s.activeWorkers;
        const auto limit = p.running ? p.workers : appSettings.analysisWorkers();
        const bool unlimited = appSettings.analysisLoad == AppSettings::Load::Unlimited;
        if ((bool)scanLoad.getProperties().getWithDefault("riskWarning", false) != unlimited)
        {
            scanLoad.getProperties().set("riskWarning", unlimited);
            scanLoad.setTooltip(unlimited ? analysisLoadUi::warning : "Active workers / limit. Change the analysis load now.");
            scanLoad.repaint();
        }
        scanLoad.setButtonText("Load " + juce::String(active) + "/" + juce::String(limit));
        scanLoad.setEnabled(settingsPanel == nullptr && embeddedSettingsPanel == nullptr);
    }
    if (scanLoad.isVisible() != showLoad)
    {
        scanLoad.setVisible(showLoad);
        resized();
    }
    const bool showProgress = p.running || s.running || spectraRunning;
    if (showProgress)
    {
        const auto fraction = spectraRunning ? scanstatus::fraction(spectralAnalysis->progress())
            : p.running ? scanstatus::fraction(p) : scanstatus::fraction(s);
        scanProgressValue = fraction < 0 && (p.paused || s.paused || motion::reduced) ? 0.0 : fraction;
    }
    if (scanProgressBar.isVisible() != showProgress)
    {
        scanProgressBar.setVisible(showProgress);
        resized();
    }
    const auto tg = tagging ? tagging->progress() : TaggingProgress {};
    const auto at = autoTag ? autoTag->progress() : AutoTagProgress {};
    const auto sp = splitter ? splitter->progress() : SplitProgress {};
    const auto ep = extractor ? extractor->progress() : ExtractProgress {};
    const auto np = normalizer ? normalizer->progress() : NormalizeProgress {};
    const bool smartRunning = s.running;
    const bool taggingRunning = tg.running;
    const bool autoTagRunning = at.running;
    const bool splitRunning = sp.running;
    const bool extractRunning = ep.running;
    const bool normalizeRunning = np.running;
    const bool genreRunning = folderGenreWork.valid();
    const bool batchRunning = isBatchRunning();
    const bool previewRunning = batchPreview != nullptr && batchPreview->isRunning();
    const bool describeRunning = vectorPass != nullptr && vectorPass->isRunning();
    const auto snap = jobs.busySnapshot();
    const bool busy = snap.anyBusy || fullScanRunning();
    activityDot.setActive(busy);
    pause.setEnabled(! snap.splitRunning && snap.anyPausable);
    cancel.setEnabled(! snap.batchRunning && busy && ! snap.folderGenreRunning);
    addFolder.setEnabled(! busy && ! embeddedUi); rescan.setEnabled(! busy && ! embeddedUi);
    reanalyze.setEnabled(! busy && ! embeddedUi); newFiles.setEnabled(! busy && ! embeddedUi);
    smartButton.setEnabled(! busy && ! embeddedUi);
    pause.setButtonText(snap.analysisPaused ? "Resume" : "Pause");
    // The whole-library description reports here; an explicit job's line replaces it below, which
    // is the more urgent information while both run.
    if (describeRunning)
    {
        const auto vp = vectorPass->progress();
        juce::String text = "Describing library for similar search  |  " + juce::String(vp.processed)
            + "/" + juce::String(vp.total);
        if (vp.etaSeconds > 0)
        {
            const auto eta = vp.etaSeconds >= 3600
                ? juce::String(vp.etaSeconds / 3600) + " h "
                      + juce::String((vp.etaSeconds % 3600) / 60) + " min"
                : juce::String(juce::jmax(1, vp.etaSeconds / 60)) + " min";
            text += "  |  about " + eta + " left";
        }
        if (vp.failed > 0) text += "  |  unreadable " + juce::String(vp.failed);
        status.setText(text, juce::dontSendNotification);
        status.setTooltip(text);
    }
    else if (describeWasRunning)
    {
        const auto vp = vectorPass != nullptr ? vectorPass->progress()
                                              : search::LibraryVectorProgress {};
        status.setText(vp.cancelled ? "Library description stopped. Described files are kept."
                                    : "The library is described for Find similar.",
                       juce::dontSendNotification);
        status.setTooltip({});
    }
    describeWasRunning = describeRunning;
    if (splitRunning || splitWasRunning)
    {
        if (splitRunning && splitContent != nullptr)
            splitContent->setProgress(sp, (juce::Time::getMillisecondCounter() - splitStartMs) / 1000.0);
        status.setText("Splitting " + juce::String(sp.processed) + "/" + juce::String(sp.total)
            + (sp.current.isNotEmpty() ? "  |  " + sp.current : juce::String()),
            juce::dontSendNotification);
        status.setTooltip(status.getText());
    }
    else if (extractRunning || extractWasRunning)
    {
        if (extractRunning && extractContent != nullptr)
            extractContent->setProgress(ep,
                (juce::Time::getMillisecondCounter() - extractStartMs) / 1000.0);
        status.setText("Extracting " + juce::String(ep.processedFiles) + "/"
            + juce::String(ep.totalFiles) + " file(s)  |  "
            + juce::String(ep.written) + " sample(s)"
            + (ep.current.isNotEmpty() ? "  |  " + ep.current : juce::String()),
            juce::dontSendNotification);
        status.setTooltip(status.getText());
    }
    else if (normalizeRunning || normalizeWasRunning)
    {
        status.setText("Normalizing " + juce::String(np.processed) + "/" + juce::String(np.total)
            + " file(s) to -0.1 dBFS"
            + (np.current.isNotEmpty() ? "  |  " + np.current : juce::String()),
            juce::dontSendNotification);
        status.setTooltip(status.getText());
    }
    else if (taggingRunning || taggingWasRunning)
    {
        juce::String stage;
        switch (tg.stage)
        {
            case TaggingStage::Preparing: stage = "Preparing"; break;
            case TaggingStage::Applying: stage = "Applying"; break;
            case TaggingStage::Complete: stage = "Complete"; break;
            case TaggingStage::Cancelled: stage = "Cancelled"; break;
            case TaggingStage::Failed: stage = "Failed"; break;
            case TaggingStage::Idle: break;
        }
        status.setText(tg.operation + (stage.isNotEmpty() ? "  |  " + stage : juce::String())
            + (tg.total > 0 ? "  " + juce::String(tg.processed) + "/" + juce::String(tg.total) : juce::String())
            + (tg.clearing ? "  removed " : "  applied ") + juce::String(tg.applied)
            + "  errors " + juce::String(tg.errors)
            + (tg.running && tg.current.isNotEmpty() ? "  |  " + tg.current : juce::String())
            + (tg.running ? juce::String() : "  |  " + tg.message), juce::dontSendNotification);
        status.setTooltip(status.getText());
    }
    else if (autoTagRunning || autoTagWasRunning)
    {
        status.setText(at.message
            + (at.total > 0 ? "  " + juce::String(at.processed) + "/" + juce::String(at.total) : juce::String())
            + "  proposals " + juce::String(at.proposals) + "  applied " + juce::String(at.applied)
            + "  skipped " + juce::String(at.skipped) + "  errors " + juce::String(at.errors),
            juce::dontSendNotification);
        status.setTooltip(status.getText());
    }
    else if (p.running || wasRunning)
    {
        auto line = scanstatus::index(p);
        if (fullScanRunning()) line.title = "1/2   " + line.title;
        scanstatus::show(status, line);
    }
    else if (smartRunning || smartWasRunning || autoMetadataStarted)
    {
        if (autoMetadataStarted && !smartRunning)
            scanstatus::show(status, scanstatus::summary(p, s, s.stage == SmartStage::Failed, s.cancelled, {}));
        else
        {
            auto line = scanstatus::metadata(s);
            if (fullScanRunning()) line.title = "2/2   " + line.title;
            scanstatus::show(status, line);
        }
    }
    if (batchService != nullptr && batchContent != nullptr)
    {
        const auto bp = batchService->progress();
        batchContent->setProgress(bp);
        if (bp.running)
            status.setText("Batch Processing  |  " + bp.phase
                + (bp.current.isNotEmpty() ? "  |  " + bp.current : juce::String())
                + "  " + juce::String(bp.outputsDone) + "/" + juce::String(bp.outputsTotal),
                juce::dontSendNotification);
        if (batchWasRunning && ! bp.running)
        {
            const auto report = batchService->results();
            batchContent->showReport(report);
            batchWasRunning = false;
            status.setText("Batch Processing finished: " + juce::String(report.completed)
                + " completed, " + juce::String(report.failed) + " failed, "
                + juce::String(report.skipped) + " skipped", juce::dontSendNotification);
            if (report.completed > 0) requestFolderTreeRefresh();
        }
    }
    if (batchPreview != nullptr && batchPreviewWasRunning && ! batchPreview->isRunning())
    {
        const auto previewResult = batchPreview->takeResult();
        batchPreviewWasRunning = false;
        batchPreview.reset();
        const bool discard = pendingPreviewStop || batchClosePending;
        if (! discard && batchContent != nullptr) batchContent->setPreviewReady(previewResult, false);
        if (discard)
        {
            preview.stopPlayback();
            if (batchPreviewAuditioned && batchPreviewRestore.existsAsFile())
            {
                preview.loadFile(batchPreviewRestore, false);
                batchPreviewAuditioned = false;
            }
            pendingPreviewStop = false;
        }
        if (batchPreviewFolder != juce::File())
        {
            batchPreviewFolder.deleteRecursively();
            batchPreviewFolder = juce::File();
        }
        if (pendingBatchLaunch)
        {
            auto request = pendingBatchRequest;
            pendingBatchLaunch = false;
            launchBatch(std::move(request));
        }
    }
    if (batchClosePending && ! isBatchRunning()
        && (batchPreview == nullptr || ! batchPreview->isRunning()))
        closeBatchDialog();
    if (p.running)
    {
        const auto now = juce::Time::getMillisecondCounter();
        indexer->prioritizeFolder(selectedFolder);
        // A pending row becomes playable/searchable before it has measurements.
        // Its final update changes no counts. Refresh both transitions, without
        // replacing an outstanding search on a large catalog.
        if (!scanTreeRefreshed && p.published > 0 && p.stage == IndexingStage::Analyzing)
        {
            requestFolderTreeRefresh();
            scanTreeRefreshed = true;
        }
        const bool first = lastScanPublished == 0 && p.published > 0;
        const int finished = p.analyzed + p.failed;
        if ((first || now - lastRefreshMs >= (pageSize == 0 ? 3000u : 1500u))
            && (p.published != lastScanPublished || finished != lastScanAnalyzed)
            && (activeLibraryQuery == 0 || activeLibraryQuery != libraryQueryGeneration)
            && pendingSearch.trim() == filter.text && (!roundTagMenu || !roundTagMenu->isOpen()))
        {
            lastRefreshMs = now;
            lastScanPublished = p.published;
            lastScanAnalyzed = finished;
            reloadLibraryInteractive();
        }
    }
    if (p.running || !smartRunning) autoMetadataStarted = false;
    if (wasRunning && ! p.running)
    {
        scanTreeRefreshed = false;
        lastScanPublished = lastScanAnalyzed = 0;
        reloadLibrary(); requestFolderTreeRefresh(); refreshFavorites();
        // New or changed audio invalidates its smart result; rebuild metadata in the background.
        if (appSettings.autoSmartAnalysis && !retryingIndex && !fullScanRunning() && !p.cancelled && !p.fatalError && smart && !smart->progress().running)
            autoMetadataStarted = smart->start(indexer->takeSmartAudio());
        else if (!fullScanRunning() && indexer)
            indexer->takeSmartAudio();
        retryingIndex = false;
    }
    wasRunning = p.running;
    if (smartWasRunning && ! smartRunning) reloadLibrary();
    smartWasRunning = smartRunning || autoMetadataStarted;
    pollSpectralAnalysis();
    // Advance only after the footer has observed the finished stage. Otherwise a
    // worker finishing mid-tick can overwrite the combined summary on the next tick.
    if (!p.running && !smartRunning) pollFullScan();
    pollScanIssues();
    if (taggingWasRunning && ! taggingRunning) reloadLibrary();
    taggingWasRunning = taggingRunning;
    if (autoTagPreparing && autoTagWasRunning && ! autoTagRunning)
    {
        autoTagPreparing = false;
        AutoTagResult result;
        if (autoTag != nullptr && autoTag->takeResult(result))
        {
            if (result.proposals.empty())
                status.setText(result.message + "  checked " + juce::String(result.checked)
                    + "  no evidence " + juce::String(result.noEvidence), juce::dontSendNotification);
            else
                showAutoTagDialog(std::move(result));
        }
        else
            status.setText(at.message, juce::dontSendNotification);
    }
    autoTagWasRunning = autoTagRunning;
    if (splitWasRunning && ! splitRunning) finishSplit();
    splitWasRunning = splitRunning;
    if (extractWasRunning && ! extractRunning) finishExtract();
    extractWasRunning = extractRunning;
    if (normalizeWasRunning && ! normalizeRunning) finishNormalize();
    normalizeWasRunning = normalizeRunning;
    if (!fullScanRunning() && ! pendingSplitScan.isEmpty() && splitScanApproved && indexer && ! indexer->progress().running
        && ! (smart && smart->progress().running)
        && ! (tagging && tagging->progress().running)
        && ! (autoTag && autoTag->progress().running)
        && ! isSplitRunning())
    {
        const auto folders = pendingSplitScan;
        pendingSplitScan.clear();
        if (indexer->startFoldersNewOnly(folders))
        {
            wasRunning = true;
            status.setText("Indexing split parts", juce::dontSendNotification);
        }
        else
        {
            pendingSplitScan = folders;
        }
    }
    if (!fullScanRunning() && ! pendingExtractScan.isEmpty() && ! isExtractRunning() && indexer != nullptr
        && ! indexer->progress().running && ! (smart && smart->progress().running)
        && ! (tagging && tagging->progress().running)
        && ! (autoTag && autoTag->progress().running) && ! isSplitRunning())
    {
        const auto folders = pendingExtractScan;
        pendingExtractScan.clear();
        const auto roots = readRepo != nullptr ? readRepo->roots() : juce::StringArray();
        const auto plan = planExtractFollowUp(folders, roots);
        bool rootsChanged = false;
        if (writeRepo != nullptr)
            for (const auto& root : plan.newRoots)
            {
                writeRepo->addRoot(root);
                rootsChanged = true;
            }
        if (rootsChanged) reloadLibrary();
        if (indexer->startFoldersNewOnly(plan.scanFolders))
        {
            // The standard pass after indexing also runs smart analysis over the new files.
            status.setText("Indexing extracted samples", juce::dontSendNotification);
            wasRunning = true;
        }
        else
        {
            pendingExtractScan.addArray(folders);
        }
    }
    const auto now = juce::Time::getMillisecondCounter();
    if (persistSessionState && sessionDirty && now - lastSessionSaveMs >= 500) saveSessionState();
    if (pendingSearch.trim() != filter.text && now - lastSearchChange >= 250)
    {
        filter.text = pendingSearch.trim();
        pageOffset = 0;
        requestAsyncLibraryQuery();
    }
    finishFolderGenre();
    finishSymlinkFlagRefresh();
    finishCleanupCatalogUpdate();
    // One pass per catalog reads the filesystem creation time of rows written before the column
    // existed. It waits for the indexer, which writes its own dates, so the two never stat the
    // same files at once.
    // Check job state before taking any catalog lock on the message thread.
    // The scan writer may hold the mutex for an entire analysis batch.
    const bool indexIdle = !indexer || !indexer->progress().running;
    const bool maintenanceIdle = indexIdle && (!smart || !smart->progress().running)
        && !folderGenreWork.valid() && !cleanupCatalogWork.valid();
    if (indexIdle && readRepo != nullptr && !createdDateWork.valid()
        && !folderGenreWork.valid() && !cleanupCatalogWork.valid() && !readRepo->createdDatesComplete())
        startCreatedDateRefresh();
    finishCreatedDateRefresh();
    if (maintenanceIdle && !embeddedUi && writeRepo != nullptr && !searchIndexWork.valid()
        && !writeRepo->searchIndexComplete())
        startSearchIndexRefresh();
    finishSearchIndexRefresh();
    if (maintenanceIdle && !embeddedUi && writeRepo != nullptr && !effStructureWork.valid()
        && !writeRepo->effStructureComplete())
        startEffStructureRefresh();
    finishEffStructureRefresh();
}
void MainComponent::lookAndFeelChanged()
{
    const bool showBrand = brandedLogo && theme::isDark;
    heading.setVisible(! showBrand); subtitle.setVisible(! showBrand);
    subtitle.setColour(juce::Label::textColourId,theme::muted);
    libraryHeading.setColour(juce::Label::textColourId,theme::muted);
    rootsLabel.setColour(juce::Label::textColourId,theme::muted);
    favoritesLabel.setColour(juce::Label::textColourId,theme::muted);
    collectionsLabel.setColour(juce::Label::textColourId,theme::muted);
    collections.lookAndFeelChanged();
    favoritesSplitter.repaint();
    status.setColour(juce::Label::textColourId,theme::muted);
    tagsLabel.setColour(juce::Label::textColourId,theme::muted);
    stageLabel.setColour(juce::Label::textColourId,theme::muted);
    search.setTextToShowWhenEmpty("Search: kick -909, tag:909, type:pad, ext:wav",theme::muted);
    search.setJustification(juce::Justification::centredLeft);
    search.setIndents(10, 0);
    repaint();
}
void MainComponent::darkModeSettingChanged()
{
    if (appSettings.theme == ThemeMode::System) refreshTheme();
}
void MainComponent::refreshTheme()
{
    theme::apply(appSettings.theme);
    look.refreshColours();
    sendLookAndFeelChange();
    repaint();
}
void MainComponent::paint(juce::Graphics& g)
{
    g.fillAll(theme::background);
    g.setColour(theme::panel);
    g.fillRoundedRectangle(sidebarBounds.toFloat(), 10.0f);
    g.fillRoundedRectangle(analysisBounds.toFloat(), 10.0f);
    g.setColour(theme::line); g.drawHorizontalLine(headerBounds.getBottom(),0,(float) getWidth());
    if (! filterSeparatorBounds.isEmpty())
        g.fillRect(filterSeparatorBounds);
    if (logoWordmark.isValid() && theme::isDark)
        g.drawImage(logoWordmark,
                    juce::Rectangle<float>((float) studio::spacingWide,
                                           (float) headerBounds.getY() + 6.0f,
                                           (float) studio::brandingWidth - 8.0f,
                                           (float) studio::headerHeight - 12.0f),
                    juce::RectanglePlacement::onlyReduceInSize | juce::RectanglePlacement::centred);
}
void MainComponent::resized()
{
    const auto currentBounds = getLocalBounds();
    const bool windowResized = (currentBounds != lastResizedBounds);
    lastResizedBounds = currentBounds;
    const auto previousSearchBounds = search.getBounds();
    if (roundTagMenu != nullptr)
    {
        roundTagMenu->setBounds(getLocalBounds());
        roundTagMenu->close();
    }
    if (embeddedSettingsHost != nullptr)
        embeddedSettingsHost->setBounds(getLocalBounds());
    if (embeddedDialogHost != nullptr)
        embeddedDialogHost->setBounds(getLocalBounds());
    auto r = getLocalBounds(); headerBounds = r.removeFromTop(studio::headerHeight);
    auto header = headerBounds.reduced(studio::spacingWide, 14);
    auto branding = header.removeFromLeft(studio::brandingWidth);
    header.removeFromLeft(studio::spacing);
    heading.setBounds(branding.removeFromTop(30)); subtitle.setBounds(branding);
    settings.setBounds(header.removeFromRight(92)
                             .withSizeKeepingCentre(92, studio::controlHeight));
    header.removeFromRight(studio::spacingWide);
    search.setBounds(header.withSizeKeepingCentre(header.getWidth(), 32));
    // Only a real geometry change invalidates the syntax card's anchor; internal relayouts from
    // async query/chip refreshes leave the field in place and must not flicker or close it.
    if (windowResized || search.getBounds() != previousSearchBounds)
        hideSearchSyntaxHelp();
    selectionStatus.setBounds(r.removeFromBottom(24).reduced(12,1));
    // One model decides the split; the dividers only edit its preference. Effective sizes are
    // recomputed here, so shrinking the window never writes a smaller value back to settings.
    auto effectiveLayout = layoutPreferences;
    if (embeddedUi)
    {
        constexpr int transportHeight = 30 + studio::circleButtonSize + PluginMatchControls::preferredHeight
            + 2 * studio::chipSmallHeight + 4 * studio::spacingTight + 2 * studio::spacing;
        effectiveLayout.previewHeight = juce::jmax(effectiveLayout.previewHeight, transportHeight);
    }
    layoutBounds = computePanelLayout(r, effectiveLayout);
    const int previewHeight = juce::jlimit(0, juce::jmax(0, r.getHeight() - 40), layoutBounds.preview.getHeight());
    preview.setBounds(r.removeFromBottom(previewHeight));
    previewDivider.setVisible(previewHeight > 0 && r.getHeight() > panelDividerThickness);
    previewDivider.setBounds(r.removeFromBottom(previewDivider.isVisible() ? panelDividerThickness : 0));
    auto footer = r.removeFromBottom(42).reduced(12,5);
    cancel.setBounds(footer.removeFromRight(70)); footer.removeFromRight(6);
    pause.setBounds(footer.removeFromRight(70)); footer.removeFromRight(6);
    if (scanLoad.isVisible())
    {
        scanLoad.setBounds(footer.removeFromRight(availableAnalysisWorkers() >= 100 ? 124 : 96));
        footer.removeFromRight(6);
    }
    if (issuesButton.isVisible())
    {
        issuesButton.setBounds(footer.removeFromRight(114));
        footer.removeFromRight(6);
    }
    activityDot.setBounds(footer.removeFromLeft(12).withSizeKeepingCentre(8, 8));
    footer.removeFromLeft(6);
    if (scanProgressBar.isVisible())
    {
        scanProgressBar.setBounds(footer.removeFromBottom(5));
        footer.removeFromBottom(2);
    }
    status.setBounds(footer);
    sidebarBounds = r.removeFromLeft(layoutBounds.folders.getWidth());
    layoutBounds.folders = sidebarBounds;
    foldersDivider.setVisible(r.getWidth() > panelDividerThickness * 4);
    foldersDivider.setBounds(r.removeFromLeft(foldersDivider.isVisible() ? panelDividerThickness : 0));
    foldersDivider.setColour(juce::ResizableWindow::backgroundColourId, theme::background);
    analysisBounds = r.removeFromRight(layoutBounds.analysis.getWidth());
    layoutBounds.analysis = analysisBounds;
    analysisDivider.setVisible(r.getWidth() > panelDividerThickness * 4);
    analysisDivider.setBounds(r.removeFromRight(analysisDivider.isVisible() ? panelDividerThickness : 0));
    layoutBounds.library = r;
    layoutBounds.preview = preview.getBounds();
    auto sidebar = sidebarBounds.reduced(14,16);
    libraryMenu.setBounds(sidebar.removeFromTop(40)); sidebar.removeFromTop(16);
    if (collectionsLabel.isVisible())
    {
        auto collectionsHeader = sidebar.removeFromTop(22);
        saveCollection.setBounds(collectionsHeader.removeFromRight(46)
                                     .withSizeKeepingCentre(46, 22));
        collectionsHeader.removeFromRight(6);
        collectionsLabel.setBounds(collectionsHeader);
        if (collections.isVisible())
        {
            collections.setBounds(sidebar.removeFromTop(collections.preferredHeight()));
            sidebar.removeFromTop(8);
        }
        else collections.setBounds({});
    }
    else
    {
        collectionsLabel.setBounds({});
        saveCollection.setBounds({});
        collections.setBounds({});
    }
    if (favorites.isVisible() && ! appSettings.favoriteFolders.isEmpty())
    {
        const int maxHeight = juce::jmax(80, sidebar.getHeight() - 24);
        favoritePanelHeight = juce::jlimit(60, maxHeight, favoritePanelHeight);
        auto area = sidebar.removeFromBottom(favoritePanelHeight);
        favoritesSplitter.setVisible(true);
        favoritesSplitter.setBounds(sidebar.removeFromBottom(10));
        favoritesLabel.setBounds(area.removeFromTop(18));
        favorites.setBounds(area);
    }
    else favoritesSplitter.setVisible(false);
    folders.setBounds(sidebar);
    auto analysis = analysisBounds.reduced(16,16);
    analysisHeading.setBounds(analysis.removeFromTop(30)); analysis.removeFromTop(8);
    editTags.setBounds(analysis.removeFromTop(30)); analysis.removeFromTop(10);
    tagsLabel.setBounds(analysis.removeFromTop(16)); analysis.removeFromTop(4);
    selectedTags.setBounds(analysis.removeFromTop(selectedTags.getPreferredHeight(analysis.getWidth(), 2)));
    analysis.removeFromTop(8);
    const int metadataHeight = getHeight() < 700 ? 58 : 90;
    auto& sources = preview.containerSourceList();
    if (sources.isVisible())
    {
        const int sourceHeight = juce::jmin(220, juce::jmax(70, (analysis.getHeight() - metadataHeight) / 2));
        sources.setBounds(analysis.removeFromBottom(sourceHeight));
        analysis.removeFromBottom(10);
    }
    stageLabel.setBounds(analysis.removeFromBottom(metadataHeight));
    // The hero block uses the free space between the tags and SMART METADATA.
    if (keyBpm.isVisible())
    {
        analysis.removeFromBottom(studio::spacingTight);
        keyBpm.setBounds(analysis.removeFromBottom(KeyBpmBlock::preferredHeight()));
    }
    analysisViewport.setBounds(analysis);
    const int cardWidth = juce::jmax(1, analysis.getWidth() - 14);
    // The card owns the whole column, so the area under its last row is its own surface rather than
    // a hole the parent has to repaint.
    analysisCard.setBounds(0, 0, cardWidth,
                           juce::jmax(analysisViewport.getHeight(),
                                      analysisCard.preferredHeight(cardWidth)));
    auto list = r.reduced(14,14); auto bar = list.removeFromTop(32);
    listTab.setBounds(bar.removeFromLeft(58).withSizeKeepingCentre(58, studio::chipSmallHeight));
    bar.removeFromLeft(studio::spacingTight);
    cloudTab.setBounds(bar.removeFromLeft(66).withSizeKeepingCentre(66, studio::chipSmallHeight));
    bar.removeFromLeft(studio::spacing);
    pageSizeBox.setBounds(bar.removeFromRight(92).withSizeKeepingCentre(92, studio::controlHeight));
    bar.removeFromRight(studio::spacingTight);
    nextPage.setBounds(bar.removeFromRight(studio::iconButtonSize));
    bar.removeFromRight(studio::spacingUnit);
    previousPage.setBounds(bar.removeFromRight(studio::iconButtonSize));
    countLabel.setBounds(bar);
    list.removeFromTop(4);
    // Chips measure themselves from their text, so "Tags (2)" and the page count never clip.
    auto chipWidth = [](const juce::Button& button, int extra)
    {
        return juce::jmax(studio::chipMinWidth,
                          juce::GlyphArrangement::getStringWidthInt(studio::controlFont(),
                                                                    button.getButtonText())
                              + 2 * studio::spacing + extra);
    };
    auto chipNeeds = [&chipWidth](const juce::Button& chip, int extra)
    {
        return chipWidth(chip, extra) + studio::spacingTight;
    };
    const int clearNeeds = studio::spacingUnit + 1 + studio::spacingTight + chipWidth(clearFilters, 0);
    // Clear filters is also in the LIBRARY menu, so it is the last control to give up its place.
    // The link chip yields before it; at a narrow width both stay reachable through that menu.
    const int linkNeeds = chipNeeds(ignoreSymlinks, 24);
    const int contentNeeds = chipNeeds(tagFilter, 0) + chipNeeds(starredButton, 0)
                           + chipNeeds(typeFilter, 0)
                           + (categoryFilter.isVisible() ? chipNeeds(categoryFilter, 0) : 0)
                           + (similarChip.isVisible() ? chipNeeds(similarChip, 24) : 0);
    const int visibilityNeeds = chipNeeds(hideEmpty, 24) + chipNeeds(showLoops, 24)
                              + chipNeeds(showOneShots, 24);
    // One row when the whole set fits. Otherwise the visibility filters (Hide empty, the structure
    // pair) move to a second row instead of a chip being clipped to nothing: a filter a user cannot
    // see is a filter they will report as broken.
    const bool oneRow = contentNeeds + visibilityNeeds + clearNeeds + linkNeeds <= list.getWidth();
    auto filterBar = list.removeFromTop(oneRow ? studio::chipHeight
                                               : studio::chipHeight * 2 + studio::spacingTight);
    auto placeChip = [&chipWidth](juce::Rectangle<int>& bar, juce::Button& chip, int extra)
    {
        chip.setBounds(bar.removeFromLeft(chipWidth(chip, extra)));
        bar.removeFromLeft(studio::spacingTight);
    };
    auto secondRow = oneRow ? juce::Rectangle<int>()
                            : filterBar.removeFromBottom(studio::chipHeight);
    if (! oneRow) filterBar.removeFromBottom(studio::spacingTight);
    auto contentRow = filterBar;
    // The results mode comes first: it is the reason the list looks the way it does, and clicking
    // it leaves the mode.
    if (similarChip.isVisible()) placeChip(contentRow, similarChip, 24);
    placeChip(contentRow, tagFilter, 0);
    placeChip(contentRow, starredButton, 0);
    placeChip(contentRow, typeFilter, 0);
    if (categoryFilter.isVisible()) placeChip(contentRow, categoryFilter, 0);
    if (oneRow)
    {
        placeChip(contentRow, hideEmpty, 24);
        placeChip(contentRow, showLoops, 24);
        placeChip(contentRow, showOneShots, 24);
    }
    else
    {
        auto visibilityRow = secondRow;
        placeChip(visibilityRow, hideEmpty, 24);
        placeChip(visibilityRow, showLoops, 24);
        placeChip(visibilityRow, showOneShots, 24);
    }
    filterSeparatorBounds = {};
    ignoreSymlinks.setVisible(contentRow.getWidth() >= linkNeeds + clearNeeds);
    if (ignoreSymlinks.isVisible()) placeChip(contentRow, ignoreSymlinks, 24);
    clearFilters.setVisible(contentRow.getWidth() >= clearNeeds);
    if (clearFilters.isVisible())
    {
        contentRow.removeFromLeft(studio::spacingUnit);
        filterSeparatorBounds = contentRow.removeFromLeft(1).withSizeKeepingCentre(1, 20);
        contentRow.removeFromLeft(1 + studio::spacingTight);
        placeChip(contentRow, clearFilters, 0);
    }
    list.removeFromTop(8); library.setBounds(list);
    if (discBrowser != nullptr) discBrowser->setBounds(library.getBounds());
    if (cloudPanel != nullptr) cloudPanel->setBounds(library.getBounds());

    // A moved panel leaves a strip of its old surface behind. Repainting the window whenever the
    // split changed draws over it, so a splitter drag or a live window resize cannot leave torn
    // dark strips at the panel edges, even while a scan keeps the message loop busy.
    std::vector<juce::Rectangle<int>> panelRects;
    juce::Component* panels[] { &folders, &favorites, &favoritesSplitter, &library, &preview,
                                &foldersDivider, &analysisDivider, &previewDivider };
    for (auto* panel : panels) panelRects.push_back(panel->getBounds());
    if (panelRects != lastPanelRects)
    {
        lastPanelRects = std::move(panelRects);
        repaint();
    }
}


} // namespace sonicator
