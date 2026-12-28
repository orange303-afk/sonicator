#include "MainComponentInternal.h"
#include "core/database/CatalogVerification.h"

namespace sonicator {
using namespace ui_detail;

void MainComponent::showRelocateDialog()
{
    if (indexer && indexer->progress().running)
    {
        status.setText("Stop indexing before relocating folders.",juce::dontSendNotification);
        return;
    }
    if (! readRepo || ! writeRepo) return;
    if (relocateDialog != nullptr) { relocateDialog->toFront(true); return; }

    const auto missing = missingRoots();
    if (missing.isEmpty())
    {
        dialogs::showAlert(*this, "Relocate folders",
            "All catalog folders are available on this computer.",
            { { "OK", 1 } }, [](int) {}, juce::MessageBoxIconType::InfoIcon);
        return;
    }

    std::vector<RelocateRootInfo> roots;
    roots.reserve((size_t) missing.size());
    for (const auto& root : missing)
    {
        int files = 0;
        try { files = readRepo->countUnderRoot(root); } catch (const std::exception&) {}
        roots.push_back({ root, files });
    }

    auto* panel = new RelocateFoldersPanel(std::move(roots));
    panel->setLookAndFeel(&look);
    panel->onProbe = [read = readRepo.get()](const juce::String& oldRoot, const juce::String& newRoot)
    {
        RelocationProbe probe;
        constexpr int limit = 200;
        int64_t lastId = 0;
        try
        {
            for (;;)
            {
                auto rows = read->pathsAfterId(lastId, 5000);
                if (rows.empty()) break;
                lastId = rows.back().id;
                for (const auto& row : rows)
                {
                    if (row.containerPath.isNotEmpty()) continue; // synthetic path, not a file
                    if (! pathrelocation::isUnder(row.path, oldRoot)) continue;
                    ++probe.sampled;
                    if (juce::File(pathrelocation::remap(row.path, oldRoot, newRoot)).existsAsFile())
                        ++probe.found;
                    if (probe.sampled >= limit) break;
                }
                if (probe.sampled >= limit) break;
            }
        }
        catch (const std::exception&) {}
        return probe;
    };
    panel->onApply = [this](const std::vector<RootRelocation>& relocations) -> juce::String
    {
        if (indexer && indexer->progress().running)
            return "Stop indexing before relocating folders.";
        if (! writeRepo || ! readRepo) return "The catalog is not open.";
        RelocationResult result;
        try
        {
            const auto stamp = juce::Time::getCurrentTime().formatted("%Y%m%d-%H%M%S");
            auto backup = dbPath.getSiblingFile(dbPath.getFileName() + ".relocate-" + stamp + ".sqlite")
                              .getNonexistentSibling();
            writeRepo->backupTo(backup);
            result = writeRepo->relocateRoots(relocations);

            // The transaction has committed. A failure from here on must not be reported as a
            // failed relocation, because every stored path is already relocated.
            juce::String refreshWarning;
            try { writeRepo->refreshDuplicates(); }
            catch (const std::exception& e) { refreshWarning = juce::String::fromUTF8(e.what()); }
            selectedFolder.clear(); selectedSampleId = 0; pageOffset = 0;
            requestFolderTreeRefresh();
            refreshFavorites();
            reloadLibrary();

            juce::String message = "Relocated " + juce::String(result.movedFiles) + " file(s) in "
                + juce::String((int) relocations.size()) + " folder(s).";
            if (result.conflicts > 0)
                message += "  |  " + juce::String(result.conflicts) + " existing path collision(s) merged.";
            message += "  |  Backup: " + backup.getFullPathName();
            if (refreshWarning.isNotEmpty())
                message += "  |  Catalog refresh warning: " + refreshWarning;
            status.setText(message,juce::dontSendNotification);
            status.setTooltip(backup.getFullPathName());
            return {};
        }
        catch (const std::exception& e)
        {
            return "Relocation failed: " + juce::String::fromUTF8(e.what());
        }
    };

    auto* window = new RelocateDialogWindow();
    window->setContentOwned(panel, true);
    window->setLookAndFeel(&look);
    window->setUsingNativeTitleBar(false);
    window->setResizable(false, false);
    window->centreAroundComponent(this, window->getWidth(), window->getHeight());
    relocateDialog = window;
    window->enterModalState(true, nullptr, true);
}
void MainComponent::triggerAdaptiveLearning(const std::vector<int64_t>& ids)
{
    if (ids.empty() || writeRepo == nullptr) return;
    {
        std::lock_guard lock(feedbackMutex);
        if (feedbackStop) return;
        for (const auto id : ids)
            if (id > 0) feedbackPending.insert(id);
        if (feedbackWorkerRunning) return;
        feedbackWorkerRunning = true;
    }
    if (typeFeedbackWorker && typeFeedbackWorker->joinable()) typeFeedbackWorker->join();
    juce::Component::SafePointer<MainComponent> safeContribution(this);
    auto* repo = writeRepo.get();
    typeFeedbackWorker = std::make_unique<std::thread>([this, repo, safeContribution]()
    {
        if (repo != nullptr) runFeedbackWorker(*repo, safeContribution);
    });
}

void MainComponent::scheduleLearningReload()
{
    if (writeRepo == nullptr) return;
    {
        std::lock_guard lock(feedbackMutex);
        if (feedbackStop) return;
        feedbackReloadPending = true;
        if (feedbackWorkerRunning) { feedbackWake.notify_all(); return; }
        feedbackWorkerRunning = true;
    }
    if (typeFeedbackWorker && typeFeedbackWorker->joinable()) typeFeedbackWorker->join();
    auto* repo = writeRepo.get();
    typeFeedbackWorker = std::make_unique<std::thread>([this, repo]()
    {
        if (repo != nullptr) runFeedbackWorker(*repo, {});
    });
}

void MainComponent::runFeedbackWorker(SampleRepository& repo,
                                      juce::Component::SafePointer<MainComponent> safeContribution)
{
    for (;;)
    {
        bool reload = false;
        std::set<int64_t> pending;
        {
            std::unique_lock lock(feedbackMutex);
            feedbackWake.wait(lock, [this]
            {
                return feedbackStop || feedbackReloadPending || ! feedbackPending.empty();
            });
            if (feedbackStop) break;
            reload = feedbackReloadPending;
            feedbackReloadPending = false;
            pending.swap(feedbackPending);
        }
        if (reload)
            AcousticClassifierService::getSharedAdaptiveClassifier().loadFromRepository(repo);
        for (const auto id : pending)
        {
            {
                std::lock_guard lock(feedbackMutex);
                if (feedbackStop) break;
            }
            // One unreadable or vanished sample must not stop the edits behind it.
            try { processFeedbackSample(repo, id); }
            catch (const std::exception& e)
            {
                juce::Logger::writeToLog("feedback row " + juce::String(id) + ": " + e.what());
            }
            catch (...) {}
        }
        if (! pending.empty() && safeContribution != nullptr)
            juce::MessageManager::callAsync([safeContribution]() mutable
            {
                if (safeContribution != nullptr) safeContribution->requestContributionUpload(false);
            });
    }
    {
        std::lock_guard lock(feedbackMutex);
        feedbackWorkerRunning = false;
    }
}

void MainComponent::processFeedbackSample(SampleRepository& repo, int64_t id)
{
    const auto record = repo.findById(id);
    if (! record) return;
    const juce::File f(record->filePath);
    if (! f.existsAsFile()) return;
    // A replaced file must not be learned with the old row's labels: compare the fingerprint around
    // extraction and drop the edit if the audio changed while it ran.
    const auto sizeBefore = f.getSize();
    const auto modifiedBefore = f.getLastModificationTime().toMilliseconds();

    std::vector<float> features, featuresV2;
    int featureSchema = 0;
    if (const auto feedback = repo.feedbackFor(id))
    {
        features = feedback->features;
        featuresV2 = feedback->featuresV2;
        featureSchema = feedback->featureSchema;
    }
    const bool needV1 = features.empty();
    const bool needV2 = featureSchema < 2 || featuresV2.empty();
    AnalysisAudio audio;
    if (needV1 || needV2)
    {
        AnalysisAudioOptions opts;
        opts.maxSeconds = 30.0;
        audio = readAnalysisAudio(f, opts);
        if (needV1 && ! audio.ok()) return;
    }
    if (needV1)
    {
        features = AdaptiveClassifier::extractFeatures(audio.buffer, audio.sampleRate);
        if (features.empty()) return;
    }
    if (needV2 && audio.ok())
    {
        const auto vector = FeatureExtractorV2::extract(audio.buffer, audio.sampleRate);
        if (vector.ok()) featuresV2 = vector.values;
    }
    if (f.getSize() != sizeBefore
        || f.getLastModificationTime().toMilliseconds() != modifiedBefore)
        return;

    const auto sampleTags = repo.tagsForSample(id);
    juce::StringArray allTags;
    for (const auto& t : sampleTags) allTags.add(t.name);
    const auto confirmedTags = repo.confirmedTagNames(id);

    juce::String type;
    bool typeConfirmed = false;
    const auto currentOverrides = repo.smartOverrides(id);
    const auto it = currentOverrides.find(SmartField::Type);
    if (it != currentOverrides.end() && ! it->second.cleared && ! it->second.notApplicable)
    {
        type = it->second.textValue;
        typeConfirmed = type.isNotEmpty();
    }
    else if (const auto res = repo.smartResult(id))
        type = res->type;

    if (allTags.isEmpty() && type.isEmpty() && confirmedTags.isEmpty())
    {
        repo.removeFeedback(id);
        AcousticClassifierService::getSharedAdaptiveClassifier().removePrototype(id);
        return;
    }

    repo.recordFeedback(id, type, allTags, features, SampleRepository::FeedbackOrigin::user);
    if (! featuresV2.empty()) repo.setFeedbackV2(id, featuresV2);
    AcousticClassifierService::getSharedAdaptiveClassifier().updatePrototype(
        id, type, allTags, features, featuresV2, typeConfirmed, confirmedTags, record->fileHash);
}
namespace {
juce::String describeContributionOutcome(const contribute::Uploader::Outcome& outcome, bool attempted)
{
    const auto at = juce::Time::getCurrentTime().formatted("%H:%M");
    if (! attempted)
        return "Sending paused: the toggle, consent or install id is missing.";
    if (outcome.sent)
        return "Sent " + juce::String(outcome.recordCount) + " confirmed record(s) at " + at + ".";
    if (outcome.replacedId)
        return "The intake no longer knows this install; a new id was issued and the data is resent.";
    if (outcome.recordCount == 0 && outcome.status == 0)
        return "Nothing new to send at " + at + ".";
    auto message = outcome.status > 0 ? "Not sent at " + at + " - the intake answered "
                                             + juce::String(outcome.status)
                                      : "Not sent at " + at + " - no connection";
    if (outcome.error.isNotEmpty()) message += ": " + outcome.error.substring(0, 120);
    return message + " Retrying in the background.";
}
} // namespace

bool MainComponent::contributionConsentCurrent() const
{
    return appSettings.contributionConsentVersion >= AppSettings::currentContributionConsentVersion;
}

void MainComponent::startContribution()
{
    if (contributionUploader != nullptr || writeRepo == nullptr) return;
    contribute::Uploader::Source source;
    juce::Component::SafePointer<MainComponent> safe(this);
    source.allowed = [safe]()
    {
        auto* self = safe.getComponent();
        if (self == nullptr) return false;
        const juce::ScopedLock lock(self->contributionLock);
        return self->persistSessionState && ! self->embeddedUi
            && self->appSettings.contributeTrainingData && self->contributionConsentCurrent()
            && self->appSettings.contributionInstallId.isNotEmpty();
    };
    source.installId = [safe]()
    {
        if (safe == nullptr) return juce::String();
        const juce::ScopedLock lock(safe->contributionLock);
        return safe->appSettings.contributionInstallId;
    };
    source.storeInstallId = [safe](const juce::String& id)
    {
        if (safe == nullptr) return;
        {
            const juce::ScopedLock lock(safe->contributionLock);
            safe->appSettings.contributionInstallId = id;
        }
        try { safe->settingsStore.update([&id](AppSettings& saved) { saved.contributionInstallId = id; }); }
        catch (...) {}
    };
    source.endpoint = [safe]()
    {
        if (safe == nullptr) return AppSettings::defaultContributionEndpoint();
        return safe->appSettings.contributionEndpoint.isNotEmpty()
            ? safe->appSettings.contributionEndpoint : AppSettings::defaultContributionEndpoint();
    };
    source.watermark = [safe]()
    {
        if (safe == nullptr || safe->writeRepo == nullptr) return (int64_t) 0;
        try { return safe->writeRepo->contributionWatermark(); } catch (...) { return (int64_t) 0; }
    };
    source.commitWatermark = [safe](int64_t value)
    {
        if (safe == nullptr || safe->writeRepo == nullptr) return;
        try { safe->writeRepo->setContributionWatermark(value); } catch (...) {}
    };
    source.fetch = [safe](int64_t after, int limit)
    {
        if (safe == nullptr || safe->writeRepo == nullptr) return std::vector<contribute::Record>();
        std::vector<contribute::Record> out;
        try
        {
            for (auto& row : safe->writeRepo->contributionRecords(after, limit))
            {
                contribute::Record record;
                record.recordId = row.recordId;
                record.type = row.targetType;
                record.typeConfirmed = row.typeConfirmed;
                record.withdrawn = row.withdrawn;
                record.tags = row.tags;
                record.featureSchema = row.featureSchema >= 2 && row.featuresV2.size() == 84 ? 2 : 1;
                record.features = record.featureSchema == 2 ? row.featuresV2 : row.features;
                record.key = row.key;
                record.bpm = row.bpm;
                record.hasBpm = row.hasBpm;
                record.updatedAt = row.updatedAt;
                out.push_back(std::move(record));
            }
        }
        catch (...) {}
        return out;
    };
    source.vocabulary = [safe]()
    {
        contribute::Vocabulary vocabulary;
        // Only names that ship with the app count as standard. A user's custom type must be
        // reported as custom, even though the repository knows it.
        vocabulary.types = standardSampleTypeNames();
        vocabulary.tags = {};
        if (safe != nullptr && safe->readRepo != nullptr)
        {
            try
            {
                vocabulary.tags = safe->readRepo->builtinTagNames();
            }
            catch (...) {}
        }
        return vocabulary;
    };
    // The intake accepts exactly the three names platformName() can return.
    const auto osName = contribute::platformName();
    contributionUploader = std::make_shared<contribute::Uploader>(
        std::make_unique<contribute::WebTransport>(), std::move(source), version(), osName);
    contributionScheduler = std::make_unique<contribute::Scheduler>(
        *contributionUploader, [safe]()
        {
            auto* self = safe.getComponent();
            return self != nullptr && self->appSettings.contributeTrainingData
                && self->contributionConsentCurrent() && self->appSettings.contributionInstallId.isNotEmpty();
        });
    // The scheduler thread owns no UI: marshal the one-line result to the message thread.
    contributionScheduler->onOutcome = [safe](const contribute::Uploader::Outcome& outcome, bool attempted)
    {
        if (safe == nullptr) return;
        const auto message = describeContributionOutcome(outcome, attempted);
        juce::MessageManager::callAsync([safe, message, attempted]() mutable
        {
            if (safe != nullptr) safe->reportContributionOutcome(message, attempted);
        });
    };
    contributionScheduler->start();
}

void MainComponent::requestContributionUpload(bool force)
{
    // Only the application sends; a plugin shares the catalog and leaves the records for it.
    if (embeddedUi || ! persistSessionState) return;
    if (contributionUploader == nullptr) startContribution();
    if (contributionScheduler == nullptr) return;
    // A tag assignment or a type confirmation arrives in bursts; the intake allows 30 requests an
    // hour from one address, so one request a minute is enough and keeps the page honest.
    const auto now = juce::Time::currentTimeMillis();
    const auto last = contributionRequestedAt.load();
    if (! force && last > 0 && now - last < 60 * 1000) return;
    contributionRequestedAt = now;
    contributionScheduler->requestNow();
}

void MainComponent::reportContributionOutcome(const juce::String& message, bool attempted)
{
    // Nothing is tried while the toggle is off; that is not news for the panel.
    if (! attempted && ! appSettings.contributeTrainingData) return;
    contributionStatus = message;
    juce::Logger::writeToLog("contribution: " + message);
    if (settingsPanel != nullptr)
        settingsPanel->setContributionStatus(message);
}

void MainComponent::askContributionConsent()
{
    if (contributionConsentCurrent()) return;
    const auto message = juce::String(
        "Sonicator can send anonymous training data: the type you set, the tags you assign or accept "
        "from an AutoTag suggestion, tempo and key of a sample, plus 14 acoustic measurements as "
        "plain numbers. Audio, file names, folder names and paths are never sent, and nothing "
        "identifies you or your computer.\n\n"
        "Confirmations you make from now on are included. Tag assignments from older versions are "
        "not uploaded, and rows with unknown origin stay on your computer. You can review the exact "
        "data, stop at any time and delete what was sent in Settings > Library.\n\n"
        "Participate in training data collection?");
    juce::Component::SafePointer<MainComponent> safe(this);
    dialogs::showAlert(*this, "Help train the model", message,
        {{ "Not now", 0 }, { "Participate", 1 }},
        [safe](int result)
        {
            if (safe == nullptr) return;
            const bool accepted = result == 1;
            auto& settings = safe->appSettings;
            settings.contributionConsentVersion = AppSettings::currentContributionConsentVersion;
            settings.contributeTrainingData = accepted;
            if (accepted && settings.contributionInstallId.isEmpty())
                settings.contributionInstallId = contribute::Uploader::makeUuid();
            try
            {
                safe->settingsStore.update([&settings](AppSettings& saved)
                {
                    saved.contributionConsentVersion = settings.contributionConsentVersion;
                    saved.contributeTrainingData = settings.contributeTrainingData;
                    saved.contributionInstallId = settings.contributionInstallId;
                });
            }
            catch (...) {}
            if (safe != nullptr && accepted)
            {
                safe->contributionStatus.clear();
                safe->requestContributionUpload(true);
            }
        });
}

void MainComponent::setContributionEnabledFromPanel(bool wanted,
                                                    juce::Component::SafePointer<SettingsPanel> panel)
{
    if (wanted && ! contributionConsentCurrent())
    {
        askContributionConsent();
        if (panel != nullptr) panel->setContributionEnabled(appSettings.contributeTrainingData);
        return;
    }
    appSettings.contributeTrainingData = wanted;
    if (wanted && appSettings.contributionInstallId.isEmpty())
        appSettings.contributionInstallId = contribute::Uploader::makeUuid();
    try
    {
        settingsStore.update([this](AppSettings& saved)
        {
            saved.contributeTrainingData = appSettings.contributeTrainingData;
            saved.contributionInstallId = appSettings.contributionInstallId;
        });
    }
    catch (...) {}
    if (panel != nullptr) panel->setContributionEnabled(appSettings.contributeTrainingData);
    // Turning the toggle on sends what is already waiting instead of waiting out the daily cycle.
    if (appSettings.contributeTrainingData)
    {
        contributionStatus.clear();
        requestContributionUpload(true);
    }
}

void MainComponent::deleteContributionData(std::function<void(bool, juce::String)> done)
{
    if (contributionUploader == nullptr)
    {
        if (done) done(false, "Contribution is not available.");
        return;
    }
    auto uploader = contributionUploader;
    juce::Component::SafePointer<MainComponent> safe(this);
    juce::Thread::launch([uploader, safe, done]() mutable
    {
        const auto outcome = uploader->deleteMine();
        const bool ok = outcome.sent;
        const auto error = outcome.error;
        juce::MessageManager::callAsync([safe, ok, error, done]() mutable
        {
            if (safe != nullptr && ok)
            {
                {
                    const juce::ScopedLock lock(safe->contributionLock);
                    safe->appSettings.contributeTrainingData = false;
                    safe->appSettings.contributionInstallId =
                        safe->settingsStore.load().contributionInstallId;
                }
                try { safe->settingsStore.update([](AppSettings& saved) { saved.contributeTrainingData = false; }); }
                catch (...) {}
            }
            if (done) done(ok, error);
        });
    });
}

void MainComponent::wireContributionPanel(SettingsPanel& panel)
{
    juce::Component::SafePointer<SettingsPanel> safePanel(&panel);
    panel.setContributionEnabled(appSettings.contributeTrainingData && contributionConsentCurrent());
    panel.setContributionStatus(contributionStatus);
    panel.onContributionToggle = [this, safePanel](bool wanted)
    {
        setContributionEnabledFromPanel(wanted, safePanel);
    };
    panel.onContributionPreview = [this]()
    {
        if (contributionUploader == nullptr) startContribution();
        return contributionUploader != nullptr ? contributionUploader->previewJson() : juce::String("{}");
    };
    panel.onContributionDelete = [this, safePanel](std::function<void(bool, juce::String)> done)
    {
        deleteContributionData([safePanel, done](bool ok, juce::String error)
        {
            if (safePanel != nullptr) safePanel->setContributionEnabled(false);
            if (done) done(ok, error);
        });
    };
}

void MainComponent::applySettings(const AppSettings& next)
{
    // The settings dialog edits theme, scale and language only. Other fields (catalog path,
    // filters, page size, preview toggles, window bounds) belong to their own writers and must
    // not be replaced by a stale copy taken when the dialog opened.
    appSettings.theme = next.theme;
    appSettings.scalePercent = AppSettings::clampScale(next.scalePercent);
    appSettings.language = next.language;
    appSettings.alwaysOverwriteOriginalFiles = next.alwaysOverwriteOriginalFiles;
    if (!embeddedUi) appSettings.confirmPermanentDeletion = next.confirmPermanentDeletion;
    appSettings.overwriteOriginalDisposal = next.overwriteOriginalDisposal;
    appSettings.roundTagMenu = next.roundTagMenu;
    appSettings.soundDesignEnabled = next.soundDesignEnabled;
    // A running or next analysis reads the switch at the moment it publishes: turning the module
    // off stops categories being written without stopping the job that writes metadata.
    if (smart != nullptr) smart->setCategoryInference(appSettings.soundDesignEnabled);
    if (autoTag != nullptr) autoTag->setCategoryTagging(appSettings.soundDesignEnabled);
    appSettings.reduceMotion = next.reduceMotion;
    motion::apply(appSettings.reduceMotion);
    if (cloudPanel != nullptr) cloudPanel->setMotionEnabled(! appSettings.reduceMotion);
    if (!embeddedUi) appSettings.automaticCrashReports = next.automaticCrashReports;
    if (!embeddedUi)
    {
        appSettings.autoSmartAnalysis = next.autoSmartAnalysis;
        appSettings.analysisLoad = next.analysisLoad;
        appSettings.customWorkers = next.customWorkers;
        if (indexer)
        {
            indexer->setWorkerLimit(next.analysisWorkers());
            indexer->prepareSmartAudio(next.autoSmartAnalysis);
        }
        if (smart) smart->setWorkerLimit(next.analysisWorkers());
    }
    const bool cacheChanged = appSettings.spectraLimitGB != next.spectraLimitGB
                           || appSettings.spectraFolder != next.spectraFolder;
    appSettings.spectraLimitGB = next.spectraLimitGB;
    appSettings.spectralCache = next.spectralCache;
    preview.setSpectralCacheEnabled(appSettings.spectralCache);
    // A different spectra folder applies at once to every reader that asks for the default. A
    // running bulk analysis captured the old folder, so it is retired and the next one takes the
    // new location; cached files already written are neither moved nor deleted.
    if (appSettings.spectraFolder != next.spectraFolder)
    {
        appSettings.spectraFolder = next.spectraFolder;
        configureSpectrumCacheFolder(appSettings.spectraFolder);
        if (spectralAnalysis != nullptr)
            spectralAnalysis->setCacheFolder(defaultSpectrumCacheFolder());
    }
    if (cacheChanged && !embeddedUi)
    {
        configureSpectrumCacheLimit(appSettings.spectraLimitGB);
        cacheMaintenance.addJob([] { pruneSpectrumCache(); });
    }
    if (! appSettings.roundTagMenu && roundTagMenu != nullptr)
        roundTagMenu->close();
    applySoundDesignVisibility();
    appSettings.searchHistoryOnClick = next.searchHistoryOnClick;
    search.setHistoryOnClick(appSettings.searchHistoryOnClick);
    search.setTooltip(appSettings.searchHistoryOnClick
        ? "Click for the last 10 searches; hover the magnifier for syntax"
        : "Click to type; the clock button opens the last 10 searches");
    preview.setAlwaysOverwriteOriginalFiles(appSettings.alwaysOverwriteOriginalFiles);
    preview.setOverwriteDisposal(appSettings.overwriteOriginalDisposal);
    refreshTheme();
    // The global scale factor belongs to the whole process: inside a DAW it would resize the
    // host's own windows. The plugin follows the host's scaling instead.
    if (! embeddedUi)
        juce::Desktop::getInstance().setGlobalScaleFactor(
            juce::jlimit(0.75f, 2.0f, appSettings.scalePercent / 100.0f));
    else if (onInterfaceScaleChanged)
        onInterfaceScaleChanged(interfaceScale());
    try
    {
        settingsStore.update([this](AppSettings& saved)
        {
            saved.theme = appSettings.theme;
            saved.scalePercent = appSettings.scalePercent;
            saved.language = appSettings.language;
            saved.alwaysOverwriteOriginalFiles = appSettings.alwaysOverwriteOriginalFiles;
            saved.overwriteOriginalDisposal = appSettings.overwriteOriginalDisposal;
            saved.roundTagMenu = appSettings.roundTagMenu;
            saved.soundDesignEnabled = appSettings.soundDesignEnabled;
            saved.reduceMotion = appSettings.reduceMotion;
            saved.searchHistoryOnClick = appSettings.searchHistoryOnClick;
            if (!embeddedUi)
            {
                saved.automaticCrashReports = appSettings.automaticCrashReports;
                saved.confirmPermanentDeletion = appSettings.confirmPermanentDeletion;
                saved.autoSmartAnalysis = appSettings.autoSmartAnalysis;
                saved.analysisLoad = appSettings.analysisLoad;
                saved.customWorkers = appSettings.customWorkers;
                saved.spectraLimitGB = appSettings.spectraLimitGB;
            }
            saved.spectralCache = appSettings.spectralCache;
            saved.spectraFolder = appSettings.spectraFolder;
        });
    }
    catch (const std::exception& e)
    {
        status.setText("Settings applied but not saved: " + juce::String::fromUTF8(e.what()),juce::dontSendNotification);
    }
}
void MainComponent::showEmbeddedSettings()
{
    if (embeddedSettingsHost != nullptr) { embeddedSettingsHost->toFront(true); return; }
    auto panel = std::make_unique<SettingsPanel>(appSettings,dbPath,indexer && indexer->progress().running);
    if (embeddedUi) panel->hidePermanentDeletionWarning();
    panel->setComponentID("settingsPanel");
    panel->onSettingsChanged = [this](AppSettings next) { applySettings(next); };
    wireContributionPanel(*panel);
    wireCommandSettings(*panel);
    panel->setLookAndFeel(&look);
    panel->setPluginMode(true);
    panel->onClose = [safe = juce::Component::SafePointer<MainComponent>(this)]
    {
        if (safe != nullptr) safe->closeEmbeddedSettings();
    };
    auto overlay = std::make_unique<EmbeddedDialogOverlay>(std::move(panel));
    overlay->setComponentID("settingsOverlay");
    overlay->onDismiss = [safe = juce::Component::SafePointer<MainComponent>(this)]
    {
        if (safe != nullptr) safe->closeEmbeddedSettings();
    };
    addAndMakeVisible(*overlay);
    overlay->setBounds(getLocalBounds());
    embeddedSettingsPanel = dynamic_cast<SettingsPanel*>(overlay->getChildComponent(0));
    embeddedSettingsHost = overlay.get();
    overlay.release()->toFront(true);
}
void MainComponent::closeEmbeddedSettings()
{
    embeddedSettingsPanel = nullptr;
    auto* host = embeddedSettingsHost.getComponent();
    embeddedSettingsHost = nullptr;
    resized();
    if (host == nullptr) return;
    // The close button runs inside its own click callback: delete the overlay after the event
    // finishes dispatching, and only while it is still alive.
    juce::Component::SafePointer<juce::Component> safeHost(host);
    juce::MessageManager::callAsync([safeHost]() mutable
    {
        if (safeHost != nullptr) delete safeHost.getComponent();
    });
}
std::unique_ptr<juce::Component> MainComponent::showEmbeddedDialog(std::unique_ptr<juce::Component> content)
{
    if (! embeddedUi || content == nullptr) return content;
    // One dialog at a time: a second prompt replaces the first instead of stacking on top of it.
    if (embeddedDialogHost != nullptr) closeEmbeddedDialog();
    if (auto* dialog = dynamic_cast<dialogs::EmbeddedDialogContent*>(content.get()))
        dialog->onClose = [safe = juce::Component::SafePointer<MainComponent>(this)]
        {
            if (safe != nullptr) safe->closeEmbeddedDialog();
        };
    content->setLookAndFeel(&look);
    auto overlay = std::make_unique<EmbeddedDialogOverlay>(std::move(content));
    overlay->setComponentID("embeddedDialog");
    overlay->onDismiss = [safe = juce::Component::SafePointer<MainComponent>(this)]
    {
        if (safe != nullptr) safe->closeEmbeddedDialog();
    };
    addAndMakeVisible(*overlay);
    overlay->setBounds(getLocalBounds());
    embeddedDialogHost = overlay.get();
    overlay.release()->toFront(true);
    // An alert has no field of its own, so the overlay takes the keys: Escape dismisses it. A
    // prompt keeps the focus its text field already took.
    if (embeddedDialogHost != nullptr && embeddedDialogHost->isShowing())
    {
        auto* focused = juce::Component::getCurrentlyFocusedComponent();
        if (focused == nullptr || ! embeddedDialogHost->isParentOf(focused))
            embeddedDialogHost->grabKeyboardFocus();
    }
    return nullptr;
}
void MainComponent::closeEmbeddedDialog()
{
    auto* host = embeddedDialogHost.getComponent();
    embeddedDialogHost = nullptr;
    if (host == nullptr) return;
    juce::Component::SafePointer<juce::Component> safeHost(host);
    juce::MessageManager::callAsync([safeHost]() mutable
    {
        if (safeHost != nullptr) delete safeHost.getComponent();
    });
}
void MainComponent::wireCommandSettings(SettingsPanel& panel)
{
    panel.setCommandRegistry(&commands);
    panel.setShortcutProfile(storedShortcutProfile);
    panel.setShortcutDiagnostics(shortcutDiagnostics);
    panel.onSectionChanged = [this](SettingsSection section)
    {
        appSettings.lastSettingsSection = settingsSectionId(section);
        try
        {
            settingsStore.update([section](AppSettings& saved)
            {
                saved.lastSettingsSection = settingsSectionId(section);
            });
        }
        catch (...) {}
    };
    panel.onShortcutProfileChanged = [this](const ShortcutProfile& candidate)
    {
        return saveShortcutProfile(candidate);
    };
    panel.onResetLayout = [this] { resetLayout(); };
    if (!embeddedUi)
        panel.setAudioSettingsFactory([this]()
        {
            return std::unique_ptr<juce::Component>(new juce::AudioDeviceSelectorComponent(
                engine.deviceManager(), 0, 0, 0, 2, true, false, true, false));
        });
}

void MainComponent::showSettings(SettingsSection section)
{
    if (embeddedUi) { showEmbeddedSettings(); return; }
    if (settingsDialog != nullptr)
    {
        if (settingsPanel != nullptr) settingsPanel->selectSection(section);
        settingsDialog->toFront(true);
        return;
    }
    showSettings();
    if (settingsPanel != nullptr) settingsPanel->selectSection(section);
}

void MainComponent::showSettings()
{
    if (embeddedUi) { showEmbeddedSettings(); return; }
    if (settingsDialog != nullptr) { settingsDialog->toFront(true); return; }
    const bool indexing = indexer && indexer->progress().running;
    auto* panel = new SettingsPanel(appSettings,dbPath,indexing);
    panel->setComponentID("settingsPanel");
    panel->onSettingsChanged = [this](AppSettings next) { applySettings(next); };
    panel->onShowAudio = [this] { showAudioSettings(); };
    wireContributionPanel(*panel);
    wireCommandSettings(*panel);
    panel->onBackupRequested = [this](juce::String& error) -> juce::File
    {
        try { return backupCatalog(); }
        catch (const std::exception& e)
        {
            error = juce::String::fromUTF8(e.what());
            return {};
        }
    };
    panel->onRelocateRequested = [this]
    {
        if (settingsDialog != nullptr) settingsDialog->exitModalState(0);
        juce::MessageManager::callAsync([safe = juce::Component::SafePointer<MainComponent>(this)]
        {
            if (safe != nullptr) safe->showRelocateDialog();
        });
    };
    panel->onDatabaseChosen = [this, safePanel = juce::Component::SafePointer<SettingsPanel>(panel)]
        (const juce::File& file, bool moveCurrent)
        {
            juce::String error;
            if (switchCatalog(file,moveCurrent,error))
            {
                if (safePanel != nullptr)
                {
                    safePanel->setDatabaseFile(dbPath);
                    safePanel->setDatabaseStatus(error.isNotEmpty() ? error
                        : moveCurrent ? "Catalog moved." : "Catalog opened.", error.isNotEmpty());
                }
                if (! moveCurrent && ! missingRoots().isEmpty() && settingsDialog != nullptr)
                    settingsDialog->exitModalState(0);
            }
            else if (safePanel != nullptr) safePanel->setDatabaseStatus(error,true);
        };
    panel->setLookAndFeel(&look);
    settingsPanel = panel;
    // The navigation column and each page's own viewport keep the window inside the display, so
    // there is no outer scroll area to nest.
    const auto* display = juce::Desktop::getInstance().getDisplays().getDisplayForRect(getScreenBounds());
    const auto area = display != nullptr ? display->userArea : juce::Rectangle<int>(0, 0, 1280, 800);
    const int width = juce::jmin(940, juce::jmax(700, area.getWidth() - 80));
    const int height = juce::jmin(760, juce::jmax(460, area.getHeight() - 80));
    panel->setSize(width, height);
    auto* window = new SettingsDialogWindow();
    window->setContentOwned(panel, true);
    window->setLookAndFeel(&look);
    window->setUsingNativeTitleBar(false);
    window->setResizable(true, false);
    window->setResizeLimits(700, 460, area.getWidth(), area.getHeight());
    window->centreAroundComponent(this, window->getWidth(), window->getHeight());
    settingsDialog = window;
    window->enterModalState(true, nullptr, true);
}
bool MainComponent::switchCatalog(const juce::File& target, bool moveCurrent, juce::String& error)
{
    error.clear();
    if (folderDeletionWork.valid())
    {
        error = "Wait for the folder removal to finish.";
        return false;
    }
    if (folderGenreWork.valid())
    {
        error = "Wait for folder genre assignment to finish before switching catalogs.";
        return false;
    }
    if (cleanupCatalogWork.valid())
    {
        error = "Wait for the catalog update to finish before switching catalogs.";
        return false;
    }
    if (indexer && indexer->progress().running)
    {
        error = "Stop indexing before switching catalogs.";
        return false;
    }
    if (isSplitRunning() || isExtractRunning() || isNormalizeRunning() || isBatchRunning()
        || (smart && smart->progress().running) || (tagging && tagging->progress().running)
        || (autoTag && autoTag->progress().running))
    {
        error = "Wait for the running job to finish before switching catalogs.";
        return false;
    }
    if (target.getFullPathName().isEmpty())
    {
        error = "Choose a database file.";
        return false;
    }
    if (target.getFullPathName() == dbPath.getFullPathName())
    {
        error = "This catalog is already open.";
        return false;
    }
    const auto hasSidecars = [](const juce::File& file)
    {
        for (const auto* suffix : { "-wal", "-shm", "-journal" })
        {
            const auto sidecar = file.getSiblingFile(file.getFileName() + suffix);
            if (sidecar.exists() || sidecar.isSymbolicLink()) return true;
        }
        return false;
    };
    const auto hasPendingJournal = [&target]
    {
        const auto journal = target.getSiblingFile(target.getFileName() + ".pending-deletions.json");
        if (journal.isSymbolicLink()) return true;
        if (!journal.exists()) return false;
        const auto groups = juce::JSON::parse(journal.loadFileAsString());
        return !groups.isArray() || !groups.getArray()->isEmpty();
    };
    if (moveCurrent && (target.exists() || target.isSymbolicLink() || hasSidecars(target) || hasPendingJournal()))
    {
        error = "A catalog or its journal already exists there. Choose another folder.";
        return false;
    }
    if (! moveCurrent && ! SampleRepository::isCatalog(target))
    {
        error = target.existsAsFile() ? "That file is not a SONICATOR catalog." : "That catalog does not exist.";
        return false;
    }
    if (moveCurrent && !pendingDeletions.empty())
    {
        error = "Undo the pending file deletions or close Sonicator before moving this catalog.";
        return false;
    }
    const bool transfer = moveCurrent && writeRepo != nullptr;
    if (moveCurrent && !transfer && dbPath.exists())
    {
        error = "Cannot move an unreadable catalog.";
        return false;
    }
    // SQLite can checkpoint the WAL on close, changing size and time. Compare the
    // stable volume and file ID portion of the stamp across that close.
    const auto catalogIdentity = [](const juce::File& file)
    {
        return files::deletionStamp(file, false).upToFirstOccurrenceOf("/", false, false);
    };
    const auto sourceId = catalogIdentity(dbPath);
    if (transfer && (sourceId.isEmpty() || !diskDeletionLock))
    {
        error = "Cannot verify the current catalog or another window is using it.";
        return false;
    }
    std::unique_ptr<Database> newWriteDb, newReadDb;
    std::unique_ptr<SampleRepository> newWriteRepo, newReadRepo;
    const auto openTarget = [&]
    {
        const auto mode = moveCurrent ? Database::AccessMode::existing : Database::AccessMode::createOrOpen;
        newWriteDb = std::make_unique<Database>(target, mode);
        newWriteRepo = std::make_unique<SampleRepository>(*newWriteDb);
        if (moveCurrent)
            newWriteRepo->requireCompatibleSchema();
        else
        {
            newWriteRepo->createTables();
            purgeUnsupportedRows(*newWriteRepo);
        }
        newReadDb = std::make_unique<Database>(target, mode);
        newReadRepo = std::make_unique<SampleRepository>(*newReadDb);
    };
    if (!moveCurrent)
    {
        try { openTarget(); }
        catch (const std::exception& e)
        {
            error = "Cannot open the catalog: " + juce::String::fromUTF8(e.what());
            return false;
        }
    }
    if (issuesDialog) { issuesDialog->exitModalState(0); issuesDialog = nullptr; }
    spectralAnalysis.reset();
    retryingIndex = false;
    if (autoTagDialog != nullptr) { autoTagDialog->exitModalState(0); autoTagDialog = nullptr; }
    closeSplitDialog();
    if (splitter) { splitter->cancel(); splitter->waitUntilFinished(-1); splitter.reset(); }
    pendingSplitScan.clear();
    splitScanApproved = false;
    splitWasRunning = false;
    if (autoTag) { autoTag->cancel(); autoTag->waitUntilFinished(-1); autoTag.reset(); }
    if (tagging) { tagging->cancel(); tagging->waitUntilFinished(-1); tagging.reset(); }
    if (smart) { smart->cancel(); smart->waitUntilFinished(-1); smart.reset(); }
    if (indexer) { indexer->cancel(); indexer->waitUntilFinished(-1); indexer.reset(); }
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
    typeFeedbackWorker.reset();
    {
        std::lock_guard lock(feedbackMutex);
        feedbackStop = false;
        feedbackReloadPending = true;
    }
    cancelFeatureV2 = true;
    if (featureV2Worker && featureV2Worker->joinable()) featureV2Worker->join();
    featureV2Worker.reset();
    cancelSymlinkFlags = true;
    if (symlinkFlagWork.valid()) symlinkFlagWork.wait();
    cancelCreatedDates = true;
    if (createdDateWork.valid()) createdDateWork.wait();
    cancelSearchIndex = true;
    if (searchIndexWork.valid()) searchIndexWork.wait();
    cancelEffStructure = true;
    if (effStructureWork.valid()) effStructureWork.wait();
    session.detachCatalog();
    // A description pass and a result set belong to the catalog they were read from.
    if (vectorPass != nullptr) { vectorPass->cancel(); vectorPass->waitUntilFinished(-1); vectorPass.reset(); }
    if (similarSearch != nullptr) { similarSearch->stop(); similarSearch.reset(); }
    similarQueryId = 0;
    similarQueryName.clear();
    filter.similarView = false;
    filter.similarOrdered = false;
    filter.idOrder.clear();
    similarChip.setVisible(false);
    // Take the snapshot after all local writers have stopped. Keep other SQLite writers
    // out until the new catalog is open and its path has been committed to settings.
    const auto previous = dbPath;
    const auto savedPath = target == defaultDatabaseFile() ? juce::String() : target.getFullPathName();
    const auto pathWasSaved = [&]
    {
        const auto json = juce::JSON::parse(settingsStore.file().loadFileAsString());
        return json.hasProperty("database") && json["database"].isString()
            && json["database"].toString() == savedPath;
    };
    juce::String publishedId;
    std::unique_ptr<Database> guard, destinationGuard;
    if (moveCurrent)
    {
        bool settingsWritten = false;
        try
        {
            juce::TemporaryFile staging(target);
            if (transfer)
            {
                guard = std::make_unique<Database>(previous, Database::AccessMode::moveGuard);
                writeRepo->backupTo(staging.getFile());
            }
            else
            {
                Database empty(staging.getFile());
                SampleRepository(empty).createTables();
            }
            const auto stagedId = catalogIdentity(staging.getFile());
            if (stagedId.isEmpty() || !SampleRepository::isCatalog(staging.getFile())
                || hasSidecars(target) || !files::renameWithoutReplacing(staging.getFile(), target))
                throw std::runtime_error("Cannot create the catalog in this folder.");
            publishedId = stagedId;
            destinationGuard = std::make_unique<Database>(target, Database::AccessMode::moveGuard);
            if (transfer) verifyCatalogCopy(*guard, *destinationGuard);
            openTarget();
            LibraryQueryRequest probe;
            probe.pageSize = 1;
            const auto result = executeLibraryQuery(*newReadRepo, probe);
            if (result.error.isNotEmpty())
                throw std::runtime_error("Cannot read the new catalog: " + result.error.toStdString());
            if (hasPendingJournal() || catalogIdentity(target) != publishedId || catalogIdentity(previous) != sourceId)
                throw std::runtime_error("The catalog changed during verification.");
            settingsStore.update([&](AppSettings& saved) { saved.databasePath = savedPath; });
            settingsWritten = true;
            if (!pathWasSaved())
                throw std::runtime_error("Cannot confirm the saved catalog location.");
        }
        catch (const std::exception& e)
        {
            destinationGuard.reset();
            guard.reset();
            error = "Cannot move the catalog: " + juce::String::fromUTF8(e.what());
            newReadRepo.reset(); newWriteRepo.reset();
            newReadDb.reset(); newWriteDb.reset();
            // An unconfirmed settings write may already point to the new file.
            // Keep both copies in that case and continue using the original in memory.
            if (publishedId.isNotEmpty() && (settingsWritten || hasSidecars(target)
                || catalogIdentity(target) != publishedId
                || !target.deleteFile()))
                error += " A copy remains at " + target.getFullPathName();
            if (!readRepo || !writeRepo) return false;
        }
    }
    if (error.isEmpty())
    {
        writeRepo.reset(); readRepo.reset();
        writeDb = std::move(newWriteDb); writeRepo = std::move(newWriteRepo);
        readDb = std::move(newReadDb); readRepo = std::move(newReadRepo);
    }
    session.attachCatalog(*readRepo, error.isEmpty() ? target : previous);
    AcousticClassifierService::getSharedAdaptiveClassifier().loadFromRepository(*readRepo);
    loadShippedGlobalPrototypes();
    {
        // The queue may run again against the new catalog; requests for the old one were dropped.
        std::lock_guard lock(catalogSyncMutex);
        catalogSyncStop = false;
    }
    indexer = std::make_unique<IndexingService>(*writeRepo);
    indexer->setWorkerLimit(appSettings.analysisWorkers());
    indexer->prepareSmartAudio(appSettings.autoSmartAnalysis);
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
    taggingWasRunning = false;
    autoTagPreparing = false;
    autoTagWasRunning = false;
    if (error.isNotEmpty())
    {
        requestFolderTreeRefresh();
        reloadLibrary();
        startContribution();
        return false;
    }
    pendingDeletions.clear();
    diskDeletionLock.reset();
    dbPath = target;
    if (!embeddedUi) loadDiskDeletions();
    appSettings.databasePath = savedPath;
    if (catalogOpenError.isNotEmpty())
    {
        catalogOpenError.clear();
        registerBackgroundJobs();
        for (auto* button : { &addFolder, &rescan, &reanalyze, &newFiles, &smartButton })
            button->setEnabled(!embeddedUi);
    }
    selectedFolder.clear(); selectedSampleId = 0; pageOffset = 0;
    sessionSamplePath.clear(); markSessionStateDirty();
    favorites.clearSelection();
    filter.text.clear(); filter.includeTags.clear(); filter.excludeTags.clear();
    filter.matchAnyTag = false; filter.starredOnly = false;
    filter.hideDuplicates = false; filter.hideEmpty = appSettings.hideEmpty;
    filter.showLoops = appSettings.showLoops; filter.showOneShots = appSettings.showOneShots;
    filter.types.clear();
    updateTypeFilterChip();
    filter.ignoreSymlinks = appSettings.ignoreSymlinks; filter.duplicateHash.clear();
    search.clear(); pendingSearch.clear();
    showAnalysisPlaceholder();
    selectedTags.setTags({});
    if (!transfer)
    {
        destinationGuard.reset();
        writeRepo->refreshDuplicates();
    }
    requestFolderTreeRefresh();
    refreshFavorites();
    reloadLibrary();
    // Only retire the source once the session, services, library and saved path use the copy.
    // Keep the reservation until the last possible moment. SQLite closes its WAL on release.
    if (transfer)
    {
        const bool switched = diskDeletionLock && pendingDeletions.empty() && pathWasSaved()
            && catalogIdentity(dbPath) == publishedId
            && SampleRepository::isCatalog(dbPath);
        guard.reset();
        if (!switched || hasSidecars(previous) || !previous.existsAsFile()
            || catalogIdentity(previous) != sourceId || !previous.deleteFile())
            error = "Previous catalog retained at " + previous.getFullPathName();
    }
    destinationGuard.reset();
    if (filter.ignoreSymlinks && readRepo != nullptr && ! readRepo->symlinkFlagsComplete())
        startSymlinkFlagRefresh();
    juce::String message = "Catalog: " + dbPath.getFullPathName();
    if (error.isNotEmpty()) message += "  |  " + error;
    if (!moveCurrent)
    {
        try { settingsStore.update([this](AppSettings& saved) { saved.databasePath = appSettings.databasePath; }); }
        catch (const std::exception& e)
        {
            message += "  |  settings were not saved: " + juce::String::fromUTF8(e.what());
        }
    }
    status.setText(message,juce::dontSendNotification);
    if (! moveCurrent && ! missingRoots().isEmpty())
    {
        juce::MessageManager::callAsync([safe = juce::Component::SafePointer<MainComponent>(this)]
        {
            if (safe != nullptr) safe->showRelocateDialog();
        });
    }
    // The contribution thread was stopped with the old repositories; the new catalog needs its own.
    startContribution();
    return true;
}
void MainComponent::showAudioSettings()
{
    if (embeddedUi) return; // the host owns the audio and MIDI devices
    if (audioDialog != nullptr) { audioDialog->toFront(true); return; }
    auto* selector = new juce::AudioDeviceSelectorComponent(engine.deviceManager(),0,0,0,2,true,false,true,false);
    selector->setLookAndFeel(&look);
    selector->setSize(460,500);
    juce::DialogWindow::LaunchOptions options;
    options.content.setOwned(selector); options.dialogTitle = "Audio/MIDI Settings";
    options.dialogBackgroundColour = theme::panel; options.escapeKeyTriggersCloseButton = true;
    options.useNativeTitleBar = false; options.resizable = false; audioDialog = options.launchAsync();
    if (audioDialog != nullptr) audioDialog->setLookAndFeel(&look);
}

} // namespace sonicator
