#include "MainComponentInternal.h"

namespace sonicator {
using namespace ui_detail;

void MainComponent::showCloudView(bool show)
{
    setCloudMode(show);
}

void MainComponent::setCloudMode(bool show)
{
    if (cloudVisible == show && cloudPanel != nullptr && cloudPanel->isVisible() == show)
    {
        listTab.setToggleState(! show, juce::dontSendNotification);
        cloudTab.setToggleState(show, juce::dontSendNotification);
        return;
    }
    // The result set belongs to the list; the cloud has its own filters and its own empty states.
    // Leaving through the chip keeps the table honest when the list comes back.
    if (show && filter.isSimilarView()) exitSimilarSearch();
    cloudVisible = show;
    if (cloudPanel != nullptr) cloudPanel->setVisible(show);
    library.setVisible(! show);
    if (discBrowser != nullptr) discBrowser->setVisible(! show);
    listTab.setToggleState(! show, juce::dontSendNotification);
    cloudTab.setToggleState(show, juce::dontSendNotification);
    previousPage.setVisible(! show);
    nextPage.setVisible(! show);
    pageSizeBox.setVisible(! show);
    if (show)
    {
        // Never build the first point layer inside the constructor: the graphics backend is not up
        // before the window is shown, and the map waits for the message loop instead.
        if (cloudPanel != nullptr && ! cloudPanel->hasLayout())
            juce::MessageManager::callAsync([safe = juce::Component::SafePointer<MainComponent>(this)]
            {
                if (safe != nullptr) safe->showLastCachedCloudMap();
            });
        updateCloudMatches();
        requestCloudBuild();
    }
    else cloudHoverEnd();
    resized();
    persistCloudMode();
}

void MainComponent::persistCloudMode()
{
    appSettings.cloudView = cloudVisible;
    if (! persistSessionState) return;
    try { settingsStore.update([this](AppSettings& saved) { saved.cloudView = cloudVisible; }); }
    catch (const std::exception& e)
    { status.setText("Cannot save the view mode: " + juce::String::fromUTF8(e.what()), juce::dontSendNotification); }
}

void MainComponent::showLastCachedCloudMap()
{
    if (cloudPanel == nullptr || cloudPanel->hasLayout()) return;
    // The previous map goes on screen before the catalog is read: opening a retagged library no
    // longer starts with "Building the map" over an empty view. The build then checks whether the
    // catalog actually changed and replaces this map only when it did.
    if (auto last = cloud::readNewestCloudLayout(cloud::defaultCloudCacheFolder(), dbPath))
    {
        const auto points = last->points.size();
        cloudPanel->setLayout(std::move(*last));
        cloudPanel->setSelectedSample(selectedSampleId);
        updateCloudMatches();
        juce::Logger::writeToLog("[cloud] showing the last cached map, "
                                 + juce::String((int) points) + " points");
    }
}

void MainComponent::requestCloudBuild()
{
    if (! cloudVisible || cloudBuilder == nullptr) return;
    cloudBuildScheduled = true;
    cloudBuildAtMs = juce::Time::getMillisecondCounter() + 500; // AutoTag and bulk tagging arrive in bursts
}

void MainComponent::pollCloudBuild()
{
    if (cloudBuilder == nullptr || cloudPanel == nullptr) return;
    if (auto layout = cloudBuilder->poll())
    {
        cloudPanel->setLoading(false);
        if (layout->valid())
        {
            cloudPanel->setLayout(std::move(*layout));
            cloudPanel->setSelectedSample(selectedSampleId);
            updateCloudMatches();
        }
        return;
    }
    // A build started by a tag change keeps the previous map on screen; the caption says why it is
    // busy instead of leaving the view looking frozen for the thirty seconds a full catalog takes.
    if (cloudVisible && cloudBuilder->isRunning())
        cloudPanel->setLoading(true, "Building the map...");
    else if (cloudVisible && ! cloudBuildScheduled && ! cloudPanel->hasLayout())
        cloudPanel->setLoading(false); // the build ended without a map: show the empty message
    else if (cloudPanel->hasLayout())
        cloudPanel->setLoading(false); // the build ended and published: drop the caption
}

void MainComponent::updateCloudMatches()
{
    if (cloudPanel == nullptr || ! cloudPanel->hasLayout() || readRepo == nullptr) return;
    const auto& points = cloudPanel->layout().points;
    // The Cloud map follows the chosen tags and the Type filter: both are whole-catalog facts that
    // the map itself is built from. Search text, the folder, paging and the structure toggles stay
    // with the list, because they describe what the table shows rather than what a file is.
    LibraryFilter cloudFilter;
    cloudFilter.includeTags = filter.includeTags;
    cloudFilter.excludeTags = filter.excludeTags;
    cloudFilter.matchAnyTag = filter.matchAnyTag;
    cloudFilter.types = filter.types;
    const bool narrowed = ! cloudFilter.includeTags.empty() || ! cloudFilter.excludeTags.empty()
        || ! cloudFilter.types.empty();
    cloudMatches.clear();
    bool filtered = false;
    if (narrowed)
    {
        try
        {
            std::set<int64_t> keep;
            for (auto id : readRepo->queryIds(cloudFilter)) keep.insert(id);
            cloudMatches.assign(points.size(), false);
            for (size_t i = 0; i < points.size(); ++i)
                cloudMatches[i] = keep.count(points[i].sampleId) > 0;
            filtered = true;
        }
        catch (const std::exception& e)
        {
            // Showing the whole map is the honest answer when the filter cannot be evaluated; it
            // is better than hiding every point behind a failed query.
            cloudMatches.clear();
            status.setText("Cannot apply the filter to the map: " + juce::String::fromUTF8(e.what()),
                           juce::dontSendNotification);
        }
    }
    cloudPanel->setFilter(cloudMatches);
    int matching = 0;
    for (bool match : cloudMatches) matching += match ? 1 : 0;
    cloudPanel->setNotice(filtered && matching == 0 ? "Nothing matches the tags and type filter"
                                                    : juce::String());
    updateCloudCaption();
}

void MainComponent::updateCloudCaption()
{
    if (cloudPanel == nullptr || ! cloudPanel->hasLayout()) return;
    int matching = 0;
    for (bool match : cloudMatches) matching += match ? 1 : 0;
    auto text = juce::String((int) cloudPanel->layout().points.size()) + " tagged files on the map";
    if (! cloudMatches.empty()) text += "  |  " + juce::String(matching) + " matching";
    countLabel.setText(text, juce::dontSendNotification);
}

void MainComponent::cloudActivate(int64_t sampleId)
{
    if (readRepo == nullptr) return;
    auto record = readRepo->findById(sampleId);
    if (! record) return;
    cloudHoverEnd();
    selectSample(*record);
    // The list may be on another page: select the row when it is there, never a different file.
    library.selectSampleById(sampleId);
    if (cloudPanel != nullptr)
    {
        cloudPanel->setSelectedSample(sampleId);
        cloudPanel->focusOnSample(sampleId);
    }
}

void MainComponent::cloudHover(int64_t sampleId)
{
    if (! cloudVisible || readRepo == nullptr || cloudPanel == nullptr) return;
    cloudHoverSample = sampleId;
    const auto generation = ++(*cloudHoverGeneration);
    auto record = readRepo->findById(sampleId);
    if (! record) return;

    juce::StringArray tagNames;
    for (const auto& tag : readRepo->tagsForSample(sampleId)) tagNames.add(tag.name);
    const auto separator = juce::String::fromUTF8("  \xc2\xb7  ");
    auto caption = record->fileName;
    if (! tagNames.isEmpty()) caption += separator + tagNames.joinIntoString(", ");
    caption += separator + juce::String(record->duration, 2) + " s" + separator + record->format;
    const bool playable = record->version >= 1 && record->error.isEmpty();
    if (! playable) caption += separator + "no audio position";
    cloudPanel->setLabel(sampleId, caption);

    const juce::File file(record->filePath);
    if (! playable || ! file.existsAsFile() || engine.isPlaying())
    {
        engine.hover().clear();
        return;
    }
    auto current = cloudHoverGeneration;
    auto safe = juce::Component::SafePointer<MainComponent>(this);
    hoverPool->addJob([safe, current, generation, sampleId, file]
    {
        if (current->load() != generation) return; // the cursor already moved on
        auto clip = HoverAudition::load(file, 10.0);
        if (clip == nullptr) return;
        juce::MessageManager::callAsync([safe, current, generation, sampleId, clip]
        {
            auto* self = safe.getComponent();
            if (self == nullptr) return;
            if (current->load() != generation || self->cloudHoverSample != sampleId) return;
            if (self->engine.isPlaying()) return;
            self->engine.hover().setAudio(clip);
            self->engine.hover().play();
        });
    });
}

void MainComponent::cloudHoverEnd()
{
    ++(*cloudHoverGeneration);
    cloudHoverSample = 0;
    engine.hover().stop();
}

void MainComponent::beginSimilarMode(const juce::String& queryName)
{
    // The reference search spans the whole catalog. Text, tag, Type, tempo, key and structure
    // filters from the previous view would silently narrow it, so they are cleared now that the
    // user has asked for a new search; the folder only decides where they were browsing.
    search.clear();
    pendingSearch.clear();
    filter.text.clear();
    filter.includeTags.clear();
    filter.excludeTags.clear();
    filter.matchAnyTag = false;
    filter.starredOnly = false;
    filter.hideDuplicates = false;
    filter.duplicateHash.clear();
    filter.types.clear();
    filter.categories.clear();
    filter.showLoops = true;
    filter.showOneShots = true;
    filter.bpmMin = filter.bpmMax = 0.0;
    filter.keyTonic = -1;
    filter.keyMode.clear();
    showLoops.setToggleState(true, juce::dontSendNotification);
    showOneShots.setToggleState(true, juce::dontSendNotification);
    updateTypeFilterChip();
    updateCategoryFilterChip();
    filter.similarView = true;
    filter.similarOrdered = true;
    filter.idOrder.clear();
    // The chip names the query file and is also the way back to the whole library. A long file
    // name is shortened here; the tooltip keeps the full one.
    auto shownName = queryName;
    if (shownName.length() > 24)
        shownName = shownName.substring(0, 23) + juce::String::fromUTF8("\xe2\x80\xa6");
    similarChip.setButtonText("Similar: " + shownName);
    similarChip.setTrailingIcon(ActionIcon::close);
    similarChip.setTooltip("Showing sounds similar to " + queryName
                           + ". Click to return to the whole library");
    similarChip.setVisible(true);
    pageOffset = 0;
    status.setText("Finding sounds similar to " + queryName + "...", juce::dontSendNotification);
    reloadLibrary();
}
void MainComponent::startSimilarSearch(const SampleRecord& record)
{
    if (writeRepo == nullptr || record.id <= 0) return;
    if (similarSearch == nullptr)
        similarSearch = std::make_unique<search::SimilarityService>(*writeRepo);
    similarResultGeneration = similarSearch->resultGeneration();
    if (! similarSearch->start(record.id))
    {
        similarQueryId = 0;
        similarQueryName.clear();
        status.setText("Find similar needs a catalogued sound file.", juce::dontSendNotification);
        return;
    }
    similarQueryId = record.id;
    similarQueryName = record.fileName;
    beginSimilarMode(record.fileName);
}
void MainComponent::startSimilarSearchForFile(const juce::File& file)
{
    if (writeRepo == nullptr) return;
    if (similarSearch == nullptr)
        similarSearch = std::make_unique<search::SimilarityService>(*writeRepo);
    similarResultGeneration = similarSearch->resultGeneration();
    if (! similarSearch->startFile(file))
    {
        similarQueryId = 0;
        similarQueryName.clear();
        status.setText("That file cannot be used as a reference: it is missing or its format is "
                       "not decoded here.", juce::dontSendNotification);
        return;
    }
    // An outside reference has no catalog row to restore the selection from; the mode itself is
    // the same, and results are still shown in the main table.
    similarQueryId = 0;
    similarQueryName = file.getFileName();
    beginSimilarMode(file.getFileName());
}
bool MainComponent::findSimilarFor(int64_t sampleId)
{
    if (readRepo == nullptr || sampleId <= 0) return false;
    const auto record = readRepo->findById(sampleId);
    if (! record) return false;
    startSimilarSearch(*record);
    return true;
}
bool MainComponent::findSimilarForFile(const juce::File& file)
{
    if (writeRepo == nullptr || ! file.existsAsFile()) return false;
    if (! FileScanner::isSupportedFormat(file) || FileScanner::isMetadataOnlyFormat(file)) return false;
    startSimilarSearchForFile(file);
    return true;
}
void MainComponent::chooseSimilarQueryFile()
{
    if (embeddedUi)
    {
        status.setText("Find similar runs in the SONICATOR app.", juce::dontSendNotification);
        return;
    }
    chooser = std::make_unique<juce::FileChooser>("Find sounds similar to...");
    chooser->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
        [safe = juce::Component::SafePointer<MainComponent>(this)](const juce::FileChooser& fc)
        {
            const auto file = fc.getResult();
            if (safe != nullptr && file.existsAsFile()) safe->findSimilarForFile(file);
        });
}
void MainComponent::toggleLibraryVectorPass()
{
    if (embeddedUi || writeRepo == nullptr) return;
    if (vectorPass != nullptr && vectorPass->isRunning())
    {
        vectorPass->cancel();
        status.setText("Stopping the library description...", juce::dontSendNotification);
        return;
    }
    startLibraryVectorPass();
}
void MainComponent::startLibraryVectorPass()
{
    if (embeddedUi || writeRepo == nullptr) return;
    auto safe = juce::Component::SafePointer<MainComponent>(this);
    if (! analysisAllows("Describing the library", true,
                         [safe] { if (safe != nullptr) safe->startLibraryVectorPass(); }))
        return;
    int total = 0;
    try { total = writeRepo->countSearchableSamples(); } catch (const std::exception&) {}
    // Reading every file once is hours of disk work on a large library: it starts only when the
    // user asks for it, and the wording says what it costs and that it can be stopped.
    dialogs::showAlert(*this, "Describe the library",
        "Find similar compares sounds the library has described. This reads " + juce::String(total)
            + " files once, in the background. On a large library it can take hours; it can be "
              "stopped at any time and files described so far are kept.",
        { { "Start", 1 }, { "Close", 0 } },
        [safe](int id)
        {
            if (safe == nullptr || id != 1) return;
            if (safe->vectorPass == nullptr)
                safe->vectorPass = std::make_unique<search::LibraryVectorPass>(*safe->writeRepo);
            safe->vectorPass->start();
            safe->status.setText("Describing the library for similar search...",
                                 juce::dontSendNotification);
        });
}
void MainComponent::pollSimilarSearch()
{
    if (similarSearch == nullptr) return;
    std::vector<int64_t> ids;
    auto generation = similarResultGeneration;
    if (similarSearch->takeResult(ids, generation))
    {
        similarResultGeneration = generation;
        if (filter.similarView)
        {
            // A background pass recomputes the ranking whether or not the top of it moved. Reloading
            // the table for an identical list would reset its scroll position and selection every
            // half second while a large library is still being described.
            if (ids == filter.idOrder)
            {
                updateSimilarCaption();
                return;
            }
            // The order flag is not touched here: a user who sorted the results keeps that sort
            // while the background pass keeps adding files to the same set.
            filter.idOrder = std::move(ids);
            if (pageOffset != 0) pageOffset = 0;
            reloadLibrary();
        }
        return;
    }
    // Progress changes without a new ranking; the caption follows it without reloading the table.
    if (filter.similarView) updateSimilarCaption();
}
void MainComponent::clearSimilarMode()
{
    if (similarSearch != nullptr) similarSearch->stop();
    similarQueryId = 0;
    similarQueryName.clear();
    filter.similarView = false;
    filter.similarOrdered = false;
    filter.idOrder.clear();
    similarChip.setVisible(false);
}
void MainComponent::exitSimilarSearch()
{
    if (! filter.isSimilarView()) return;
    clearSimilarMode();
    pageOffset = 0;
    status.setText("Showing all samples", juce::dontSendNotification);
    reloadLibrary();
}
void MainComponent::updateSimilarCaption()
{
    if (! filter.isSimilarView()) return;
    const auto progress = similarSearch != nullptr ? similarSearch->progress()
                                                   : search::SimilarityProgress {};
    juce::String text;
    if (progress.message.isNotEmpty() && ! progress.running)
    {
        text = "Find similar: " + progress.message;
    }
    else
    {
        // A nearest neighbour always exists, a close sound often does not. An empty list says so
        // instead of filling itself with the least unrelated files in the library.
        text = catalogCount == 0
                   ? (progress.running ? juce::String("No close matches yet")
                                       : juce::String("No close matches"))
                   : juce::String(catalogCount)
                         + (catalogCount == 1 ? " sound similar to " : " sounds similar to ")
                         + similarQueryName;
        // The count describes the whole catalog, so a list that is still filling must say so; it
        // never passes the analysed part off as the whole library.
        if (progress.total > 0 && progress.analysed < progress.total)
            text += "  |  " + juce::String(progress.analysed) + " of "
                  + juce::String(progress.total) + " analysed";
        if (progress.failed > 0)
            text += "  |  " + juce::String(progress.failed) + " unreadable";
    }
    if (countLabel.getText() == text) return;
    countLabel.setText(text, juce::dontSendNotification);
    countLabel.setTooltip(text);
}
void MainComponent::setPluginMatchContext(std::function<PluginMatchPreferences()> getPreferences,
                                          std::function<void (const PluginMatchPreferences&)> setPreferences,
                                          std::function<plugin::HostTempoValue()> hostTempo)
{
    PluginMatchContext context;
    context.getPreferences = std::move (getPreferences);
    context.setPreferences = std::move (setPreferences);
    context.hostTempo = std::move (hostTempo);
    context.sourceInfo = [safe = juce::Component::SafePointer<MainComponent>(this)] (
        const juce::File& file, int64_t& sourceSize, int64_t& sourceModified) -> std::optional<MatchSource>
    {
        if (safe == nullptr) return std::nullopt;
        return safe->buildMatchSource (file, sourceSize, sourceModified);
    };
    preview.setPluginMatchContext (std::move (context));
}

void MainComponent::applyPluginMatchPreferences(const PluginMatchPreferences& preferences)
{
    preview.applyPluginMatchPreferences (preferences);
}

bool MainComponent::matchControlsVisible() const
{
    return preview.matchControlsVisible();
}

bool MainComponent::beginMatchedDrag(const std::vector<SampleRecord>& records,
                                     juce::Component* source)
{
    // No context means the standalone window: the existing drag path is not touched at all.
    if (! preview.matchControlsVisible()) return false;
    const auto prefs = preview.matchPanel()->preferences();
    const bool matchOn = prefs.matchBpm || prefs.matchScale;
    if (! matchOn) return false;
    const bool sameSource = records.size() == 1
        && juce::File(records.front().filePath) == preview.loadedFilePath();
    const auto decision = resolveMatchedDrag(matchOn, (int) records.size(), sameSource,
                                              preview.matchedPreviewIsCurrent(),
                                              preview.matchedPreviewFile(),
                                              preview.matchDragBlockMessage());
    if (decision.startsDrag())
    {
        juce::StringArray files;
        files.add(decision.file.getFullPathName());
        ExternalFileDrag::start(files, source);
        return true;
    }
    status.setText(decision.message, juce::dontSendNotification);
    return true;
}

std::optional<MatchSource> MainComponent::buildMatchSource(const juce::File& file,
                                                           int64_t& sourceSize,
                                                           int64_t& sourceModified)
{
    if (readRepo == nullptr || ! file.existsAsFile()) return std::nullopt;
    const auto record = readRepo->findByPath (file.getFullPathName());
    if (! record.has_value()) return std::nullopt;

    juce::AudioFormatManager formats;
    registerSonicatorFormats (formats);
    std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (file));
    // Sampler banks, tracker modules, disc entries and REX containers have no single ordinary
    // reader here; they are refused explicitly instead of matching only their first part.
    if (reader == nullptr || reader->numChannels < 1 || reader->numChannels > 2
        || reader->lengthInSamples <= 0 || reader->sampleRate <= 0.0)
        return std::nullopt;

    SmartResult result;
    if (const auto stored = readRepo->smartResult (record->id)) result = *stored;
    const auto identity = "catalog:" + juce::String (record->id) + ":" + file.getFullPathName();
    auto source = sourceFromSmartResult (result, identity, 0, reader->lengthInSamples,
                                         reader->sampleRate, (int) reader->numChannels);
    sourceSize = file.getSize();
    sourceModified = file.getLastModificationTime().toMilliseconds();
    return source;
}


} // namespace sonicator
