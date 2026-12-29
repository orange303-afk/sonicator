#include "MainComponentInternal.h"
#include "ScanStatus.h"
#include "ScanIssuesPanel.h"
#include "core/diagnostics/Diagnostics.h"


namespace sonicator {
using namespace ui_detail;

void MainComponent::resetTagsSelected(const std::vector<int64_t>& sampleIds)
{
    if (isSplitRunning())
    {
        status.setText("Wait for Split to finish.", juce::dontSendNotification);
        return;
    }
    if (readRepo == nullptr || sampleIds.empty()) return;
    if (autoTagDialog != nullptr)
    {
        status.setText("Close the AutoTag review before resetting tags.",juce::dontSendNotification);
        return;
    }
    std::vector<int64_t> visible;
    try { visible = readRepo->visibleIds(sampleIds); }
    catch (const std::exception& e) { status.setText(juce::String::fromUTF8(e.what()),juce::dontSendNotification); return; }
    if (visible.empty()) { status.setText("The selected files are ignored.",juce::dontSendNotification); return; }
    int tagged = 0;
    try { tagged = readRepo->countTaggedSamples(visible); }
    catch (const std::exception& e) { status.setText(juce::String::fromUTF8(e.what()),juce::dontSendNotification); return; }
    if (tagged == 0)
    {
        status.setText("The selected files have no tags to reset.",juce::dontSendNotification);
        return;
    }
    dialogs::showAlert(*this, "Reset tags",
        "Remove all tag assignments from " + juce::String(visible.size())
            + " selected file(s)?\n\n" + juce::String(tagged)
            + " file(s) currently have tags.\n\nTag definitions, stars, smart overrides and original files are kept.",
        { { "Reset", 1 }, { "Cancel", 0 } },
        [safe = juce::Component::SafePointer<MainComponent>(this), visible](int choice)
        {
            if (safe == nullptr || choice != 1 || safe->tagging == nullptr) return;
            if (safe->autoTag != nullptr && safe->autoTag->progress().running)
            {
                safe->status.setText("Wait for AutoTag to finish before resetting tags.",juce::dontSendNotification);
                return;
            }
            if (safe->tagging->startResetSelected(visible))
                safe->status.setText("Removing tags from selected files",juce::dontSendNotification);
            else
                safe->status.setText("Tag reset could not start.",juce::dontSendNotification);
        }, juce::MessageBoxIconType::WarningIcon);
}
void MainComponent::resetTagsFolder(const juce::String& path, int catalogued)
{
    if (isSplitRunning())
    {
        status.setText("Wait for Split to finish.", juce::dontSendNotification);
        return;
    }
    if (readRepo == nullptr || path.isEmpty()) return;
    if (autoTagDialog != nullptr)
    {
        status.setText("Close the AutoTag review before resetting tags.",juce::dontSendNotification);
        return;
    }
    int tagged = 0;
    try { tagged = readRepo->countTaggedInFolder(path); }
    catch (const std::exception& e) { status.setText(juce::String::fromUTF8(e.what()),juce::dontSendNotification); return; }
    if (tagged == 0)
    {
        status.setText("This folder has no tagged files to reset.",juce::dontSendNotification);
        return;
    }
    dialogs::showAlert(*this, "Reset tags in folder",
        "Folder:\n" + path
            + "\n\nIncludes every subfolder."
            + "\nCatalogued files: " + juce::String(catalogued)
            + "\nTagged files: " + juce::String(tagged)
            + "\n\nTag definitions, stars, smart overrides and original files are kept.",
        { { "Reset", 1 }, { "Cancel", 0 } },
        [safe = juce::Component::SafePointer<MainComponent>(this), path](int choice)
        {
            if (safe == nullptr || choice != 1 || safe->tagging == nullptr) return;
            if (safe->autoTag != nullptr && safe->autoTag->progress().running)
            {
                safe->status.setText("Wait for AutoTag to finish before resetting tags.",juce::dontSendNotification);
                return;
            }
            if (safe->tagging->startResetFolder(path))
                safe->status.setText("Removing tags from " + path,juce::dontSendNotification);
            else
                safe->status.setText("Tag reset could not start.",juce::dontSendNotification);
        }, juce::MessageBoxIconType::WarningIcon);
}
void MainComponent::startAutoTagSelected(const std::vector<int64_t>& sampleIds)
{
    if (isSplitRunning())
    {
        status.setText("Wait for Split to finish.", juce::dontSendNotification);
        return;
    }
    if (autoTag == nullptr || sampleIds.empty()) return;
    std::vector<int64_t> visible;
    try { visible = readRepo == nullptr ? sampleIds : readRepo->visibleIds(sampleIds); }
    catch (const std::exception& e) { status.setText(juce::String::fromUTF8(e.what()), juce::dontSendNotification); return; }
    if (visible.empty()) { status.setText("The selected files are ignored.", juce::dontSendNotification); return; }
    if (autoTagDialog != nullptr)
    {
        autoTagDialog->toFront(true);
        status.setText("Close the open AutoTag review before preparing another.", juce::dontSendNotification);
        return;
    }
    if (autoTag->progress().running || (tagging && tagging->progress().running))
    {
        status.setText("Another bulk tagging operation is already running.", juce::dontSendNotification);
        return;
    }
    if (! analysisAllows("AutoTag", false,
            [safe = juce::Component::SafePointer<MainComponent>(this), sampleIds]
            { if (safe != nullptr) safe->startAutoTagSelected(sampleIds); }))
        return;
    if (autoTag->startSelected(visible))
    {
        autoTagPreparing = true;
        autoTagWasRunning = true;
        status.setText("Preparing AutoTag proposals for " + juce::String(visible.size())
            + " selected file(s)", juce::dontSendNotification);
    }
    else
        status.setText("AutoTag could not start.", juce::dontSendNotification);
}
void MainComponent::startAutoTagFolder(const juce::String& folder)
{
    if (isSplitRunning())
    {
        status.setText("Wait for Split to finish.", juce::dontSendNotification);
        return;
    }
    if (autoTag == nullptr || folder.isEmpty()) return;
    if (autoTagDialog != nullptr)
    {
        autoTagDialog->toFront(true);
        status.setText("Close the open AutoTag review before preparing another.", juce::dontSendNotification);
        return;
    }
    if (autoTag->progress().running || (tagging && tagging->progress().running))
    {
        status.setText("Another bulk tagging operation is already running.", juce::dontSendNotification);
        return;
    }
    if (! analysisAllows("AutoTag", false,
            [safe = juce::Component::SafePointer<MainComponent>(this), folder]
            { if (safe != nullptr) safe->startAutoTagFolder(folder); }))
        return;
    if (autoTag->startFolder(folder))
    {
        autoTagPreparing = true;
        autoTagWasRunning = true;
        status.setText("Preparing AutoTag proposals for " + folder, juce::dontSendNotification);
    }
    else
        status.setText("AutoTag could not start.", juce::dontSendNotification);
}
void MainComponent::showAutoTagDialog(AutoTagResult result)
{
    if (autoTagDialog != nullptr || autoTag == nullptr) return;
    auto* dialog = new AutoTagDialog(std::move(result), *autoTag,
        [safe = juce::Component::SafePointer<MainComponent>(this)]
        {
            if (safe == nullptr) return;
            safe->reloadLibrary();
            safe->requestContributionUpload(false);
        },
        [safe = juce::Component::SafePointer<MainComponent>(this)](const juce::File& file)
        {
            if (safe == nullptr) return;
            if (safe->preview.loadFile(file, true) && ! safe->preview.transportPlaying())
                safe->preview.playPause();
        },
        [safe = juce::Component::SafePointer<MainComponent>(this)]
        {
            if (safe != nullptr) safe->preview.stopPlayback();
        },
        [this]() -> std::vector<Tag>
        {
            try { return readRepo != nullptr ? readRepo->rankedTags(31) : std::vector<Tag>(); }
            catch (...) { return {}; }
        }(),
        [this]() -> std::vector<Tag>
        {
            try { return readRepo != nullptr ? readRepo->tags() : std::vector<Tag>(); }
            catch (...) { return {}; }
        }());
    juce::DialogWindow::LaunchOptions options;
    options.content.setOwned(dialog);
    options.dialogTitle = "AutoTag proposals";
    options.dialogBackgroundColour = theme::background;
    options.escapeKeyTriggersCloseButton = true;
    options.useNativeTitleBar = false;
    options.resizable = true;
    autoTagDialog = options.launchAsync();
    if (autoTagDialog != nullptr) autoTagDialog->setLookAndFeel(&look);
}

void MainComponent::openBatchProcessing(const batch::SourceSelection& selection)
{
    if (readRepo == nullptr) return;
    if (isBatchRunning())
    {
        status.setText("Batch Processing is already running.", juce::dontSendNotification);
        return;
    }
    if (batchContent != nullptr)
    {
        if (batchDialog != nullptr) batchDialog->toFront(true);
        return;
    }
    if (isSplitRunning() || isExtractRunning() || isNormalizeRunning()
        || (tagging && tagging->progress().running) || (autoTag && autoTag->progress().running)
        || (indexer && indexer->progress().running) || (smart && smart->progress().running))
    {
        status.setText("Wait for the running job to finish before Batch Processing.",
                       juce::dontSendNotification);
        return;
    }
    batch::Request request;
    request.sources = selection;
    if (preview.hasUnsavedEdits() && selection.kind == batch::SourceSelection::Kind::rows)
    {
        const auto unsaved = preview.loadedFilePath();
        for (const auto id : selection.rows)
        {
            const auto record = readRepo->findById(id);
            if (record.has_value() && juce::File(record->filePath) == unsaved)
                request.sources.unsavedEditedRows.push_back(id);
        }
    }
    batch::PreflightResult prepared;
    try { prepared = batch::prepareBatch(*readRepo, request, {}); }
    catch (const std::exception& error)
    {
        status.setText("Batch preflight failed: " + juce::String::fromUTF8(error.what()),
                       juce::dontSendNotification);
        return;
    }
    if (! prepared.ok || prepared.batch.sources.empty())
    {
        juce::String message = "No file can be batch processed.";
        int shown = 0;
        for (const auto& issue : prepared.issues)
        {
            if (issue.warning || shown >= 6) continue;
            message += "\n\n" + issue.message;
            if (issue.path.isNotEmpty()) message += "\n" + issue.path;
            ++shown;
        }
        if (shown == 0) message += "\n\n" + juce::String("The selection has no supported audio file.");
        dialogs::showAlert(*this, "Batch Processing", message, { { "OK", 1 } }, nullptr,
                           juce::MessageBoxIconType::InfoIcon);
        return;
    }

    auto* dialog = new batch::BatchProcessingDialog(prepared.batch,
                                                    batch::BatchPresetStore::defaultFileFor(settingsStore));
    dialog->onStart = [safe = juce::Component::SafePointer<MainComponent>(this)]
    {
        if (safe != nullptr) safe->startBatchProcessing();
    };
    dialog->onCancelJob = [safe = juce::Component::SafePointer<MainComponent>(this)]
    {
        if (safe != nullptr && safe->batchService != nullptr) safe->batchService->cancel();
    };
    dialog->onClose = [safe = juce::Component::SafePointer<MainComponent>(this)]
    {
        if (safe != nullptr) safe->closeBatchDialog();
    };
    dialog->onPreparePreview = [safe = juce::Component::SafePointer<MainComponent>(this)](
        batch::SourceSnapshot snapshot, batch::Recipe recipe, int generation)
    {
        if (safe != nullptr) safe->startBatchPreview(snapshot, recipe, generation);
    };
    dialog->onPlayPreview = [safe = juce::Component::SafePointer<MainComponent>(this)](
        juce::File file, bool processed)
    {
        if (safe != nullptr) safe->auditionBatchPreview(file, processed);
    };
    dialog->onStopPreview = [safe = juce::Component::SafePointer<MainComponent>(this)]
    {
        if (safe != nullptr) safe->stopBatchPreview();
    };
    dialog->onOpenOutputFolder = [safe = juce::Component::SafePointer<MainComponent>(this)]
    {
        if (safe == nullptr) return;
        if (safe->batchContent != nullptr)
            for (const auto& output : safe->batchContent->report().outputs)
                if (output.state == batch::OutputState::completed && output.target.existsAsFile())
                {
                    juce::Process::openDocument(output.target.getParentDirectory().getFullPathName(), {});
                    return;
                }
        if (safe->batchService != nullptr)
            for (const auto& output : safe->batchService->results().outputs)
                if (output.state == batch::OutputState::completed)
                {
                    juce::Process::openDocument(output.target.getParentDirectory().getFullPathName(), {});
                    return;
                }
        safe->status.setText("No output folder yet.", juce::dontSendNotification);
    };
    dialog->onExportReport = [safe = juce::Component::SafePointer<MainComponent>(this)]
    {
        if (safe == nullptr || safe->batchContent == nullptr) return;
        auto* safeDialog = safe->batchContent.getComponent();
        auto* chooser = new juce::FileChooser("Export batch report",
            juce::File::getSpecialLocation(juce::File::userDocumentsDirectory)
                .getChildFile("batch-report.json"), "*.json", true);
        const auto report = safe->batchContent->report();
        chooser->launchAsync(juce::FileBrowserComponent::saveMode
                                 | juce::FileBrowserComponent::canSelectFiles,
            [chooser, report](const juce::FileChooser& chosen)
            {
                const auto file = chosen.getResult();
                if (file != juce::File())
                    file.replaceWithText(batch::BatchService::reportToJson(report), false, false, "\n");
                delete chooser;
            });
        juce::ignoreUnused(safeDialog);
    };
    dialog->onScanNewFiles = [safe = juce::Component::SafePointer<MainComponent>(this)]
    {
        if (safe == nullptr || safe->indexer == nullptr || safe->batchContent == nullptr) return;
        if (safe->isBatchRunning() || safe->indexer->progress().running) return;
        juce::StringArray folders;
        for (const auto& output : safe->batchContent->report().outputs)
            if (output.state == batch::OutputState::completed)
                folders.addIfNotAlreadyThere(output.target.getParentDirectory().getFullPathName());
        if (! folders.isEmpty() && safe->indexer->startFoldersNewOnly(folders))
            safe->status.setText("Scanning new batch outputs", juce::dontSendNotification);
        else
            safe->status.setText("The new outputs cannot be scanned now.", juce::dontSendNotification);
    };
    batchContent = dialog;
    auto* window = new BatchDialogWindow();
    window->setLookAndFeel(&look);
    window->setUsingNativeTitleBar(false);
    window->setResizable(true, true);
    window->setContentOwned(dialog, true);
    const auto* display = juce::Desktop::getInstance().getDisplays().getDisplayForRect(getScreenBounds());
    const auto workArea = display != nullptr ? display->userArea : juce::Rectangle<int>(0, 0, 1280, 800);
    window->setResizeLimits(juce::jmin(540, workArea.getWidth()),
                            juce::jmin(360, workArea.getHeight()),
                            workArea.getWidth(), workArea.getHeight());
    window->setSize(juce::jmin(window->getWidth(), workArea.getWidth()),
                    juce::jmin(window->getHeight(), workArea.getHeight()));
    window->centreAroundComponent(this, window->getWidth(), window->getHeight());
    window->onClose = [safe = juce::Component::SafePointer<MainComponent>(this)]
    {
        if (safe != nullptr) safe->closeBatchDialog();
    };
    batchDialog = window;
    batchClosePending = false;
    window->enterModalState(true, nullptr, true);
}

void MainComponent::startBatchProcessing()
{
    if (batchContent == nullptr || readRepo == nullptr || isBatchRunning()) return;
    batch::Request request;
    request.sources = batchContent->selection();
    request.recipe = batchContent->currentRecipe();
    request.conflicts = batchContent->conflictPolicy();
    request.destination = batchContent->destination();
    if (request.conflicts == batch::ConflictPolicy::replaceOutput)
    {
        batch::PreflightResult check;
        try { check = batch::replanBatch(batchContent->prepared(), request, {}); }
        catch (const std::exception& error)
        {
            batchContent->setPreviewStatus("Batch preflight failed: "
                + juce::String::fromUTF8(error.what()));
            return;
        }
        int replacements = 0;
        for (const auto& issue : check.issues)
            if (issue.code == batch::ErrorCode::replacement_not_confirmed) ++replacements;
        if (replacements > 0)
        {
            auto captured = request;
            juce::AlertWindow::showOkCancelBox(juce::MessageBoxIconType::QuestionIcon,
                "Replace existing outputs",
                juce::String(replacements)
                    + " existing output file(s) will be replaced. A file that changed since "
                      "preflight is refused, never overwritten.\n\nReplace them?",
                "Replace", "Cancel", this,
                juce::ModalCallbackFunction::create(
                    [safe = juce::Component::SafePointer<MainComponent>(this), captured](int choice) mutable
                    {
                        if (safe == nullptr || choice == 0) return;
                        captured.replacementConfirmed = true;
                        safe->launchBatch(std::move(captured));
                    }));
            return;
        }
    }
    request.replacementConfirmed = true;
    launchBatch(std::move(request));
}

void MainComponent::launchBatch(batch::Request request)
{
    if (batchContent == nullptr || isBatchRunning()) return;
    if (batchPreview != nullptr && batchPreview->isRunning())
    {
        // Start never blocks the message thread on the preview worker: cancel it and let the
        // timer launch the job once that thread has stopped.
        batchPreview->cancel();
        pendingBatchRequest = std::move(request);
        pendingBatchLaunch = true;
        batchContent->setPreviewStatus("Stopping the preview before Start...");
        return;
    }
    batch::PreflightResult prepared;
    try { prepared = batch::replanBatch(batchContent->prepared(), request, {}); }
    catch (const std::exception& error)
    {
        batchContent->setPreviewStatus("Batch preflight failed: "
            + juce::String::fromUTF8(error.what()));
        return;
    }
    if (! prepared.ok)
    {
        juce::String message;
        for (const auto& issue : prepared.issues)
            if (! issue.warning) message += (message.isEmpty() ? "" : "\n") + issue.message;
        batchContent->setPreviewStatus(message.isEmpty() ? "The request is not valid" : message);
        return;
    }
    batchService = std::make_unique<batch::BatchService>();
    const auto reportFolder = settingsStore.file().getParentDirectory().getChildFile("batch-reports");
    if (! batchService->start(prepared.batch, reportFolder))
    {
        batchService.reset();
        batchContent->setPreviewStatus("The batch job could not start.");
        return;
    }
    batchWasRunning = true;
    batchContent->setRunning(true);
    status.setText("Batch Processing started", juce::dontSendNotification);
}

void MainComponent::startBatchPreview(const batch::SourceSnapshot& snapshot,
                                      const batch::Recipe& recipe, int generation)
{
    if (batchContent == nullptr || isBatchRunning()) return;
    if (preview.hasUnsavedEdits())
    {
        batchContent->setPreviewStatus("Save or discard the editor changes before auditioning.");
        return;
    }
    if (batchPreview != nullptr && batchPreview->isRunning())
    {
        batchContent->setPreviewStatus("A preview is still running; stop it first.");
        return;
    }
    if (batchPreview != nullptr) batchPreview.reset();
    if (batchPreviewFolder != juce::File()) batchPreviewFolder.deleteRecursively();
    if (! batchPreviewRestore.existsAsFile() && preview.loadedFilePath().existsAsFile())
        batchPreviewRestore = preview.loadedFilePath();
    batchPreview = std::make_unique<batch::BatchPreviewService>();
    batchPreviewFolder = settingsStore.file().getParentDirectory().getChildFile("batch-preview");
    if (! batchPreview->start(snapshot, recipe, generation, batchPreviewFolder))
    {
        batchPreview.reset();
        batchContent->setPreviewStatus("Only one preview can run at a time.");
        return;
    }
    batchPreviewWasRunning = true;
    batchContent->setPreviewStatus("Analyzing the whole source...");
}

void MainComponent::auditionBatchPreview(const juce::File& file, bool processed)
{
    if (! file.existsAsFile()) return;
    if (preview.hasUnsavedEdits()) return;
    preview.loadFile(file, true);
    batchPreviewAuditioned = true;
    if (batchContent != nullptr)
        batchContent->setPreviewStatus(processed ? "Playing processed preview"
                                                 : "Playing original preview");
}

void MainComponent::stopBatchPreview()
{
    if (batchPreview != nullptr && batchPreview->isRunning())
    {
        batchPreview->cancel();
        pendingPreviewStop = true;
        return;
    }
    preview.stopPlayback();
    if (batchPreviewAuditioned && batchPreviewRestore.existsAsFile())
    {
        preview.loadFile(batchPreviewRestore, false);
        batchPreviewAuditioned = false;
    }
    if (batchPreview != nullptr)
    {
        const auto result = batchPreview->takeResult();
        juce::ignoreUnused(result);
        batchPreview.reset();
    }
    if (batchPreviewFolder != juce::File())
    {
        batchPreviewFolder.deleteRecursively();
        batchPreviewFolder = juce::File();
    }
    pendingPreviewStop = false;
}

void MainComponent::closeBatchDialog()
{
    if (isBatchRunning())
    {
        if (batchService != nullptr) batchService->cancel();
        batchClosePending = true;
    }
    if (batchPreview != nullptr && batchPreview->isRunning())
    {
        batchPreview->cancel();
        pendingPreviewStop = true;
        batchClosePending = true;
        return;
    }
    stopBatchPreview();
    if (isBatchRunning() || batchClosePending)
    {
        batchClosePending = true;
        return;
    }
    if (batchDialog != nullptr)
    {
        batchDialog->exitModalState(0);
        batchDialog = nullptr;
    }
    batchContent = nullptr;
    batchService.reset();
    batchClosePending = false;
}

void MainComponent::startSplit(const std::vector<juce::File>& files)
{
    if (files.empty() || splitter == nullptr) return;
    if (isBatchRunning())
    {
        status.setText("Wait for Batch Processing to finish.", juce::dontSendNotification);
        return;
    }
    if (isSplitRunning())
    {
        status.setText("Split is already running.", juce::dontSendNotification);
        return;
    }
    // Split only reads the sources and writes new parts; its catalog follow-up waits for an idle
    // indexer, so a paused scan or analysis is enough.
    if (! analysisAllows("Split by silence", true,
            [safe = juce::Component::SafePointer<MainComponent>(this), files]
            { if (safe != nullptr) safe->startSplit(files); }))
        return;
    if ((tagging && tagging->progress().running) || (autoTag && autoTag->progress().running)
        || isExtractRunning() || isNormalizeRunning())
    {
        status.setText("Wait for the running job to finish before splitting.", juce::dontSendNotification);
        return;
    }
    if (splitContent != nullptr)
    {
        if (splitDialog != nullptr) splitDialog->toFront(true);
        return;
    }
    auto* dialog = new SplitDialog(files, appSettings,
        [safe = juce::Component::SafePointer<MainComponent>(this), files](SplitOptions options) -> bool
        {
            if (safe == nullptr || safe->splitter == nullptr) return false;
            safe->activeSplitOptions = options;
            safe->appSettings.splitThresholdDb = options.silence.thresholdDb;
            safe->appSettings.splitMinSilenceMs = (int) options.silence.minSilenceMs;
            safe->appSettings.splitMinPartMs = (int) options.silence.minPartMs;
            safe->appSettings.splitSameFolder = options.sameFolder;
            safe->appSettings.splitMoveToTrash = options.moveToTrash;
            safe->appSettings.splitNormalize = options.normalize;
            try
            {
                safe->settingsStore.update([options](AppSettings& saved)
                {
                    saved.splitNormalize = options.normalize;
                    saved.splitThresholdDb = options.silence.thresholdDb;
                    saved.splitMinSilenceMs = (int) options.silence.minSilenceMs;
                    saved.splitMinPartMs = (int) options.silence.minPartMs;
                    saved.splitSameFolder = options.sameFolder;
                    saved.splitMoveToTrash = options.moveToTrash;
                });
            }
            catch (const std::exception&)
            {
            }
            if (! safe->splitter->start(files, options)) return false;
            safe->splitStartMs = juce::Time::getMillisecondCounter();
            safe->splitWasRunning = true;
            // The batch replaces the source selection; leaving its row selected would keep the
            // old waveform visible and the preview audible under the progress report.
            safe->clearSampleSelection();
            safe->status.setText("Splitting " + juce::String((int) files.size()) + " file(s)",
                                 juce::dontSendNotification);
            return true;
        });
    dialog->onCancel = [safe = juce::Component::SafePointer<MainComponent>(this)]
    {
        if (safe != nullptr && safe->splitter != nullptr) safe->splitter->cancel();
    };
    dialog->onOk = [safe = juce::Component::SafePointer<MainComponent>(this)]
    {
        if (safe == nullptr) return;
        if (! safe->pendingSplitScan.isEmpty())
        {
            const auto folders = safe->pendingSplitScan;
            safe->pendingSplitScan.clear();
            safe->requestSplitScan(folders);
        }
    };
    splitContent = dialog;
    auto* window = new SplitDialogWindow();
    window->setLookAndFeel(&look);
    window->setUsingNativeTitleBar(false);
    window->setResizable(false, false);
    window->setContentOwned(dialog, true);
    window->centreAroundComponent(this, window->getWidth(), window->getHeight());
    window->onClose = [safe = juce::Component::SafePointer<MainComponent>(this)]
    {
        if (safe != nullptr) safe->requestCloseSplit();
    };
    splitDialog = window;
    window->enterModalState(true, nullptr, true);
}
void MainComponent::requestSplitScan(const juce::StringArray& folders)
{
    if (folders.isEmpty()) return;
    splitScanApproved = true;
    if (indexer != nullptr && ! indexer->progress().running && ! isSplitRunning())
    {
        if (indexer->startFoldersNewOnly(folders))
        {
            wasRunning = true;
            status.setText("Scanning split parts", juce::dontSendNotification);
            return;
        }
    }
    pendingSplitScan = folders;
}
void MainComponent::closeSplitDialog()
{
    if (splitDialog != nullptr)
    {
        splitDialog->exitModalState(0);
        splitDialog = nullptr;
    }
    splitContent = nullptr;
}
void MainComponent::requestCloseSplit()
{
    if (splitContent == nullptr)
    {
        closeSplitDialog();
        return;
    }
    if (splitContent->isRunning())
    {
        if (splitter != nullptr) splitter->cancel();
        return;
    }
    if (splitContent->isFinished() && splitContent->onOk) splitContent->onOk();
    closeSplitDialog();
}
void MainComponent::startExtract(const std::vector<juce::File>& files,
                                 const std::vector<DiscExtractJob>& discJobs)
{
    const auto routing = routeExtractSources(files, discJobs);
    if ((routing.embedded.empty() && routing.jobs.empty()) || extractor == nullptr) return;
    if (isExtractRunning())
    {
        status.setText("Extract is already running.", juce::dontSendNotification);
        return;
    }
    if (! analysisAllows("Extract samples", true,
            [safe = juce::Component::SafePointer<MainComponent>(this), files, discJobs]
            { if (safe != nullptr) safe->startExtract(files, discJobs); }))
        return;
    if ((tagging && tagging->progress().running) || (autoTag && autoTag->progress().running)
        || isSplitRunning() || isNormalizeRunning())
    {
        status.setText("Wait for the running job to finish before extracting.",
                       juce::dontSendNotification);
        return;
    }
    if (extractContent != nullptr)
    {
        if (extractDialog != nullptr) extractDialog->toFront(true);
        return;
    }
    // The dialog names every image and bank in the batch; entry jobs contribute their image.
    auto dialogSources = routing.embedded;
    for (const auto& job : routing.jobs)
    {
        bool known = false;
        for (const auto& existing : dialogSources)
            if (existing == job.image) { known = true; break; }
        if (! known) dialogSources.push_back(job.image);
    }
    auto* dialog = new ExtractDialog(dialogSources, appSettings,
        [safe = juce::Component::SafePointer<MainComponent>(this), embedded = routing.embedded,
         jobs = routing.jobs](ExtractOptions options) -> bool
        {
            if (safe == nullptr || safe->extractor == nullptr) return false;
            safe->appSettings.extractSameFolder = options.sameFolder;
            safe->appSettings.extractNormalize = options.normalize;
            safe->appSettings.extractTuneToSong = options.tuneToSong;
            if (! options.sameFolder && options.outputFolder.isDirectory())
                safe->appSettings.extractOutputFolder = options.outputFolder.getFullPathName();
            try
            {
                safe->settingsStore.update([options](AppSettings& saved)
                {
                    saved.extractSameFolder = options.sameFolder;
                    saved.extractNormalize = options.normalize;
                    saved.extractTuneToSong = options.tuneToSong;
                    if (! options.sameFolder && options.outputFolder.isDirectory())
                        saved.extractOutputFolder = options.outputFolder.getFullPathName();
                });
            }
            catch (const std::exception&)
            {
            }
            if (! embedded.empty())
            {
                if (! safe->extractor->start(embedded, options)) return false;
                // A mixed selection finishes the banks first; finishExtract starts the disc batch.
                safe->pendingDiscExtract = jobs;
                safe->pendingDiscOptions = options;
            }
            else if (! jobs.empty() && ! safe->extractor->startDisc(jobs, options)) return false;
            safe->extractStartMs = juce::Time::getMillisecondCounter();
            safe->extractWasRunning = true;
            safe->status.setText("Extracting samples from "
                + juce::String((int) (embedded.size() + jobs.size())) + " source(s)",
                juce::dontSendNotification);
            return true;
        });
    dialog->onCancel = [safe = juce::Component::SafePointer<MainComponent>(this)]
    {
        if (safe != nullptr && safe->extractor != nullptr) safe->extractor->cancel();
    };
    extractContent = dialog;
    auto* window = new ExtractDialogWindow();
    window->setLookAndFeel(&look);
    window->setUsingNativeTitleBar(false);
    window->setResizable(false, false);
    window->setContentOwned(dialog, true);
    window->centreAroundComponent(this, window->getWidth(), window->getHeight());
    window->onClose = [safe = juce::Component::SafePointer<MainComponent>(this)]
    {
        if (safe != nullptr) safe->requestCloseExtract();
    };
    extractDialog = window;
    window->enterModalState(true, nullptr, true);
}
void MainComponent::finishExtract()
{
    if (extractor == nullptr) return;
    if (! pendingDiscExtract.empty())
    {
        const auto jobs = std::move(pendingDiscExtract);
        pendingDiscExtract.clear();
        if (extractor->progress().cancelled)
        {
            juce::StringArray skipped;
            for (const auto& job : jobs) skipped.add(job.image.getFileName());
            pendingExtractProblems.add("Cancelled before the images were read: "
                                       + skipped.joinIntoString(", "));
        }
        else if (extractor->startDisc(jobs, pendingDiscOptions))
        {
            // Keep the bank phase's report; the disc phase appends its own.
            pendingExtractSummary = status.getText();
            extractStartMs = juce::Time::getMillisecondCounter();
            extractWasRunning = true;
            status.setText("Extracting samples from " + juce::String((int) jobs.size())
                + " image(s)", juce::dontSendNotification);
            return;
        }
    }
    const auto results = extractor->results();
    const auto progress = extractor->progress();
    int filesDone = 0, filesFailed = 0;
    juce::StringArray details;
    for (const auto& result : results)
    {
        if (result.state == ExtractFileState::extracted) ++filesDone;
        else ++filesFailed;
        if (result.state == ExtractFileState::failed && result.error.isNotEmpty())
            details.add(result.source.getFileName() + ": " + result.error);
        for (const auto& problem : result.problems)
            details.add(result.source.getFileName() + ": " + problem);
    }
    details.addArray(pendingExtractProblems);
    pendingExtractProblems.clear();
    if (filesFailed == 0 && details.isEmpty())
        details.add("No problems.");
    juce::String summary = "Extracted " + juce::String(progress.written) + " sample(s) from "
        + juce::String(filesDone) + " of " + juce::String((int) results.size()) + " file(s).";
    summary << "\nSkipped " << juce::String(progress.skippedEmpty) << " empty and "
            << juce::String(progress.skippedSilent) << " silent.";
    if (progress.skippedUnsupported > 0)
        summary << "  " << juce::String(progress.skippedUnsupported) << " unsupported file(s) skipped.";
    if (progress.failed > 0)
        summary << "  " << juce::String(progress.failed) << " problem(s), see details.";
    if (progress.cancelled)
        summary << "\nCancelled; finished samples were kept.";
    juce::StringArray outputFolders;
    for (const auto& result : results)
        if (result.written > 0 && result.folder.isDirectory()
            && (result.state == ExtractFileState::extracted
                || result.state == ExtractFileState::cancelled)
            && ! outputFolders.contains(result.folder.getFullPathName()))
            outputFolders.add(result.folder.getFullPathName());
    pendingExtractScan.addArray(outputFolders);
    if (pendingExtractSummary.isNotEmpty())
    {
        summary = pendingExtractSummary + "\n" + summary;
        pendingExtractSummary.clear();
    }
    status.setText(summary.replace("\n", " "), juce::dontSendNotification);
    status.setTooltip(details.joinIntoString("\n"));
    if (extractContent != nullptr)
        extractContent->showFinished(summary, details.joinIntoString("\n"),
            progress.cancelled ? progress.fraction : 1.0);
}
void MainComponent::closeExtractDialog()
{
    if (extractDialog != nullptr)
    {
        extractDialog->exitModalState(0);
        extractDialog = nullptr;
    }
    extractContent = nullptr;
}
void MainComponent::requestCloseExtract()
{
    if (extractContent == nullptr)
    {
        closeExtractDialog();
        return;
    }
    if (extractContent->isRunning())
    {
        if (extractor != nullptr) extractor->cancel();
        return;
    }
    closeExtractDialog();
}
void MainComponent::finishSplit()
{
    if (splitter == nullptr || readRepo == nullptr) return;
    const auto results = splitter->results();
    const auto progress = splitter->progress();
    const bool batchCancelled = progress.cancelled;
    int splitCount = 0, partCount = 0, failedCount = 0, skippedCount = 0;
    int noSplitCount = 0, cancelledCount = 0, droppedCount = 0;
    juce::StringArray outputFolders, problems;
    std::vector<SplitFileResult> deletable;
    for (const auto& result : results)
    {
        partCount += (int) result.parts.size();
        for (const auto& part : result.parts)
        {
            const auto folder = part.getParentDirectory().getFullPathName();
            if (! outputFolders.contains(folder)) outputFolders.add(folder);
        }
        switch (result.state)
        {
            case SplitFileState::split: ++splitCount; break;
            case SplitFileState::failed: ++failedCount; break;
            case SplitFileState::skipped: ++skippedCount; break;
            case SplitFileState::noSplit: ++noSplitCount; break;
            case SplitFileState::cancelled: ++cancelledCount; break;
        }
        if (result.discardedShortParts > 0)
        {
            ++droppedCount;
            problems.add(result.source.getFileName() + ": "
                + juce::String(result.discardedShortParts) + " short fragment(s) dropped");
        }
        if (result.state != SplitFileState::split)
            problems.add(result.source.getFileName()
                + (result.error.isNotEmpty() ? ": " + result.error : juce::String()));
        if (deletionAllowed(result, batchCancelled)) deletable.push_back(result);
    }

    juce::StringArray moved, moveFailed;
    if (activeSplitOptions.moveToTrash && ! batchCancelled)
    {
        for (const auto& result : deletable)
        {
            const auto source = result.source;
            if (! source.existsAsFile())
            {
                moveFailed.add(source.getFileName());
                continue;
            }
            const auto sidecars = splitSidecarPaths(source);
            if (! source.moveToTrash())
            {
                moveFailed.add(source.getFileName());
                continue;
            }
            moved.add(source.getFullPathName());
            for (const auto& sidecarPath : sidecars)
            {
                juce::File sidecar(sidecarPath);
                if (sidecar.existsAsFile() && ! sidecar.moveToTrash())
                    moveFailed.add(sidecar.getFileName());
            }
        }
        if (! moved.isEmpty())
        {
            try
            {
                writeRepo->removeByPaths(moved);
                writeRepo->refreshDuplicates();
                reloadLibrary();
                requestFolderTreeRefresh();
                refreshFavorites();
            }
            catch (const std::exception& e)
            {
                problems.add(juce::String::fromUTF8(e.what()));
            }
        }
        if (! moveFailed.isEmpty())
            problems.add("Could not move to Trash: " + moveFailed.joinIntoString(", "));
    }

    juce::String summary = "Split: " + juce::String(splitCount) + " file(s), "
        + juce::String(partCount) + " part(s)";
    if (failedCount > 0) summary += "  |  failed " + juce::String(failedCount);
    if (skippedCount > 0) summary += "  |  skipped " + juce::String(skippedCount);
    if (noSplitCount > 0) summary += "  |  no silence " + juce::String(noSplitCount);
    if (cancelledCount > 0) summary += "  |  cancelled " + juce::String(cancelledCount);
    if (droppedCount > 0) summary += "  |  dropped fragments " + juce::String(droppedCount);
    if (batchCancelled) summary += "  |  cancelled";
    if (! moved.isEmpty()) summary += "  |  moved to Trash " + juce::String(moved.size());
    status.setText(summary, juce::dontSendNotification);
    status.setTooltip(summary + (problems.isEmpty() ? juce::String()
                                                    : "\n" + problems.joinIntoString("\n")));
    // The new parts must reach the catalog even when the summary dialog is still open: otherwise
    // the list looks unchanged until the user leaves and re-enters the folder. The scan runs in
    // the background; requestSplitScan leaves it pending while another job owns the indexer.
    pendingSplitScan = outputFolders;
    splitScanApproved = false;
    if (! outputFolders.isEmpty())
    {
        // A split supersedes a queued extract scan; its sources may have just been moved away.
        pendingExtractScan.clear();
        pendingDiscExtract.clear();
        pendingExtractSummary.clear();
        pendingExtractProblems.clear();
        requestSplitScan(outputFolders);
    }
    if (splitContent != nullptr)
    {
        const double fraction = progress.total > 0
            ? juce::jlimit(0.0, 1.0, (double) progress.processed / (double) progress.total) : 1.0;
        splitContent->showFinished(summary + (problems.isEmpty() ? juce::String()
                                                                 : "\n\n" + problems.joinIntoString("\n")),
                                   fraction);
    }
    // Parts written before this point may already be indexed; show them without waiting for the
    // scan to finish.
    reloadLibrary();
}
void MainComponent::setGenreForFolder(const juce::String& path, const juce::String& genre,
                                       bool replaceManual)
{
    const auto name = genre.trim();
    if (path.isEmpty() || name.isEmpty() || writeRepo == nullptr) return;
    if (! normalizeJobIdle() || isNormalizeRunning())
    {
        status.setText("Wait for the current catalog operation to finish before setting genre.",
                       juce::dontSendNotification);
        return;
    }
    try
    {
        folderGenrePath = path;
        folderGenreName = name;
        folderGenreReplacement = replaceManual;
        folderGenreWork = std::async(std::launch::async,
            [repo = writeRepo.get(), path, name, replaceManual]
            {
                return repo->setGenreInFolder(path, name, replaceManual);
            });
        status.setText("Setting genre to " + name + " in " + path, juce::dontSendNotification);
    }
    catch (const std::exception& e)
    {
        status.setText("Could not set folder genre: " + juce::String::fromUTF8(e.what()),
                       juce::dontSendNotification);
    }
}
void MainComponent::finishFolderGenre()
{
    if (! folderGenreWork.valid()
        || folderGenreWork.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
    try
    {
        const auto result = folderGenreWork.get();
        if (result.conflicts > 0 && ! folderGenreReplacement)
        {
            const auto path = folderGenrePath;
            const auto name = folderGenreName;
            dialogs::showAlert(*this, "Replace manual genres?",
                "Folder:\n" + path + "\n\nIncludes every subfolder."
                    + "\nCatalogued files: " + juce::String(result.total)
                    + "\nDifferent manual genres (including Unknown): " + juce::String(result.conflicts)
                    + "\n\nSet genre to " + name + " for these files?"
                    + "\nNo changes have been made. Original audio files are not changed.",
                { { "Replace", 1 }, { "Cancel", 0 } },
                [safe = juce::Component::SafePointer<MainComponent>(this), catalogPath = dbPath, path, name](int choice)
                {
                    if (safe != nullptr && safe->dbPath == catalogPath && choice == 1)
                        safe->setGenreForFolder(path, name, true);
                }, juce::MessageBoxIconType::WarningIcon);
            return;
        }
        reloadLibrary();
        status.setText("Genre set to " + folderGenreName + " for " + juce::String(result.assigned)
            + " sample(s) in folder and subfolders (" + juce::String(result.total) + " catalogued).",
            juce::dontSendNotification);
    }
    catch (const std::exception& e)
    {
        status.setText("Could not set folder genre: " + juce::String::fromUTF8(e.what()),
                       juce::dontSendNotification);
    }
}
void MainComponent::setIgnoreSymlinks(const bool enabled)
{
    filter.ignoreSymlinks = enabled;
    ignoreSymlinks.setToggleState(enabled, juce::dontSendNotification);
    appSettings.ignoreSymlinks = enabled;
    try
    {
        settingsStore.update([enabled](AppSettings& saved) { saved.ignoreSymlinks = enabled; });
    }
    catch (...) {}
    pageOffset = 0;
    // Older catalogs have no per-row flag yet; the one-time pass fills it before the view reloads.
    if (enabled && readRepo != nullptr && ! readRepo->symlinkFlagsComplete())
        startSymlinkFlagRefresh();
    else
        reloadLibraryInteractive();
}
void MainComponent::startSymlinkFlagRefresh()
{
    if (readRepo == nullptr || symlinkFlagWork.valid()) return;
    cancelSymlinkFlags = false;
    status.setText("Checking symbolic links...", juce::dontSendNotification);
    status.setTooltip({});
    // The future is joined (and cancelled) in the destructor, so the repository cannot outlive it.
    symlinkFlagWork = std::async(std::launch::async, [this, repo = readRepo.get()]
    {
        return repo->refreshSymlinkFlags([this] { return cancelSymlinkFlags.load(); });
    });
}
void MainComponent::startCreatedDateRefresh()
{
    if (readRepo == nullptr || createdDateWork.valid()) return;
    cancelCreatedDates = false;
    // Silent on purpose: the status line belongs to the job the user started, and this pass can
    // begin while one is finishing. The activity dot reports it with every other background job.
    createdDateWork = std::async(std::launch::async, [this, repo = readRepo.get()]
    {
        return repo->refreshCreatedDates([this] { return cancelCreatedDates.load(); });
    });
}
void MainComponent::finishCreatedDateRefresh()
{
    if (! createdDateWork.valid()
        || createdDateWork.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
        return;
    const bool complete = createdDateWork.get();
    // The dates are already in the catalog; one reload shows them in the CREATED column.
    if (complete) { pageOffset = 0; reloadLibrary(); }
}
void MainComponent::startSearchIndexRefresh()
{
    if (embeddedUi || writeRepo == nullptr || searchIndexWork.valid()) return;
    cancelSearchIndex = false;
    searchIndexWork = std::async(std::launch::async, [this, repo = writeRepo.get()]
    {
        return repo->refreshSearchIndex([this] { return cancelSearchIndex.load(); });
    });
}
void MainComponent::finishSearchIndexRefresh()
{
    if (! searchIndexWork.valid()
        || searchIndexWork.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
        return;
    (void) searchIndexWork.get();
}
void MainComponent::startEffStructureRefresh()
{
    if (embeddedUi || writeRepo == nullptr || effStructureWork.valid()) return;
    cancelEffStructure = false;
    effStructureWork = std::async(std::launch::async, [this, repo = writeRepo.get()]
    {
        return repo->refreshEffStructure([this] { return cancelEffStructure.load(); });
    });
}
void MainComponent::finishEffStructureRefresh()
{
    if (! effStructureWork.valid()
        || effStructureWork.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
        return;
    (void) effStructureWork.get();
}
void MainComponent::finishSymlinkFlagRefresh()
{
    if (! symlinkFlagWork.valid()
        || symlinkFlagWork.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
        return;
    const bool complete = symlinkFlagWork.get();
    status.setText(complete ? "Symbolic links checked"
                            : "Symbolic link check stopped before it finished",
                   juce::dontSendNotification);
    pageOffset = 0;
    reloadLibrary();
}
std::vector<SampleRecord> MainComponent::normalizeCandidates(
    const std::vector<SampleRecord>& selection)
{
    std::vector<SampleRecord> records;
    if (readRepo == nullptr) return records;
    std::vector<IgnoredPath> ignoredPaths;
    try { ignoredPaths = readRepo->ignoredPaths(); } catch (...) {}
    for (const auto& record : selection)
    {
        const juce::File file(record.filePath);
        if (! file.existsAsFile()) continue;
        if (isPathIgnored(record.filePath, ignoredPaths)) continue;
        if (normalizeSkipReason(file).isNotEmpty()) continue;
        // The open editor owns a file with unsaved changes: rewriting it from the library would
        // silently throw those edits away.
        if (preview.hasUnsavedEditsFor(file)) continue;
        records.push_back(record);
    }
    return records;
}

void MainComponent::startNormalizeSelected(const std::vector<SampleRecord>& selection)
{
    if (normalizer == nullptr) return;
    if (isBatchRunning())
    {
        status.setText("Wait for Batch Processing to finish.", juce::dontSendNotification);
        return;
    }
    if (isNormalizeRunning())
    {
        status.setText("Normalize is already running.", juce::dontSendNotification);
        return;
    }
    // Normalize rewrites files a paused scan may hold open, so only a finished or cancelled
    // analysis lets it start.
    if (! analysisAllows("Normalize", false,
            [safe = juce::Component::SafePointer<MainComponent>(this), selection]
            { if (safe != nullptr) safe->startNormalizeSelected(selection); }))
        return;
    // Cancel acts on whichever job is running; keeping one writer job at a time makes that
    // unambiguous and keeps the catalog reanalysis from racing another writer.
    if (! normalizeJobIdle())
    {
        status.setText("Wait for the running job to finish.", juce::dontSendNotification);
        return;
    }
    const auto records = normalizeCandidates(selection);
    if (records.empty())
    {
        status.setText("No selected file can be normalized.", juce::dontSendNotification);
        return;
    }
    std::vector<juce::File> files;
    std::map<juce::String, int64_t> sampleIds;
    int overwritable = 0;
    for (const auto& record : records)
    {
        const juce::File file(record.filePath);
        files.push_back(file);
        sampleIds[file.getFullPathName()] = record.id;
        if (edit::canOverwriteInPlace(file)) ++overwritable;
    }
    auto safe = juce::Component::SafePointer<MainComponent>(this);
    const auto begin = [safe, files, sampleIds](bool overwrite)
    {
        if (safe != nullptr) safe->beginNormalize(files, sampleIds, overwrite);
    };
    if (appSettings.alwaysOverwriteOriginalFiles)
    {
        // Settings -> Editing: no confirmation, the safe write path still replaces atomically and
        // formats without a writer still get a copy. Permanent disposal is the one exception: the
        // person asked for the overwrite shortcut, never for an unannounced irreversible delete.
        if (appSettings.overwriteOriginalDisposal == files::DisposalPolicy::DeletePermanently)
        {
            dialogs::showAlert(*this, "Normalize and delete the originals?",
                juce::String((int) files.size()) + " file(s) will be replaced in place and the "
                    "previous copies deleted permanently. This cannot be recovered through Trash.",
                { { "Overwrite and delete", 1 }, { "Cancel", 0 } },
                [begin](int id) { if (id == 1) begin(true); },
                juce::MessageBoxIconType::WarningIcon);
            return;
        }
        begin(true);
        return;
    }
    const auto count = juce::String((int) files.size());
    juce::String message = count + (files.size() == 1 ? " file" : " files") + " to -0.1 dBFS.";
    if (overwritable > 0)
        message += " " + juce::String(overwritable)
            + " can be replaced in place; the others are saved as a new copy next to the original.";
    else
        message += " None of these formats can be replaced in place; every result is a new copy.";
    if (records.size() < selection.size())
        message += " " + juce::String((int) (selection.size() - records.size()))
            + " selected item(s) are skipped because they cannot be normalized here.";
    const auto title = "Normalize " + count + (files.size() == 1 ? " file?" : " files?");
    if (overwritable > 0)
        dialogs::showAlert(*this, title, message,
            { { "Overwrite originals", 1 }, { "Save copies", 2 }, { "Cancel", 0 } },
            [begin](int id)
            {
                if (id == 1) begin(true);
                else if (id == 2) begin(false);
            });
    else
        dialogs::showAlert(*this, title, message,
            { { "Save copies", 2 }, { "Cancel", 0 } },
            [begin](int id) { if (id == 2) begin(false); });
}

void MainComponent::registerBackgroundJobs()
{
    jobs.clearJobs();
    jobs.registerJob({
        JobId::Indexing, "Library scan",
        [this] { return indexer != nullptr && indexer->progress().running; },
        [this] { return indexer != nullptr && indexer->progress().paused; },
        [this] { return indexer != nullptr && indexer->progress().cancelled; },
        [this](bool p) { if (indexer) indexer->setPaused(p); },
        [this] { if (indexer) indexer->cancel(); },
        true, true, true, true, true
    });
    jobs.registerJob({
        JobId::SmartAnalysis, "Smart analysis",
        [this] { return smart != nullptr && smart->progress().running; },
        [this] { return smart != nullptr && smart->progress().paused; },
        [this] { return smart != nullptr && smart->progress().cancelled; },
        [this](bool p) { if (smart) smart->setPaused(p); },
        [this] { if (smart) smart->cancel(); },
        true, true, true, true, true
    });
    jobs.registerJob({
        JobId::Tagging, "Tagging",
        [this] { return tagging != nullptr && tagging->progress().running; },
        {}, {}, {},
        [this] { if (tagging) tagging->cancel(); },
        false, true, true, true, false
    });
    jobs.registerJob({
        JobId::AutoTag, "AutoTag",
        [this] { return autoTag != nullptr && autoTag->progress().running; },
        {}, {}, {},
        [this] { if (autoTag) autoTag->cancel(); },
        false, true, true, true, false
    });
    jobs.registerJob({
        JobId::Split, "Split",
        [this] { return isSplitRunning(); },
        {}, {}, {},
        [this] { if (splitter) splitter->cancel(); },
        false, true, true, true, false
    });
    jobs.registerJob({
        JobId::Extract, "Extract",
        [this] { return isExtractRunning(); },
        {}, {}, {},
        [this] { if (extractor) extractor->cancel(); },
        false, true, true, true, false
    });
    jobs.registerJob({
        JobId::Normalize, "Normalize",
        [this] { return isNormalizeRunning(); },
        {}, {}, {},
        [this] { if (normalizer) normalizer->cancel(); },
        false, false, true, true, false
    });
    jobs.registerJob({
        JobId::Batch, "Batch",
        [this] { return isBatchRunning(); },
        {}, {}, {}, {},
        false, false, true, false, false
    });
    jobs.registerJob({
        JobId::BatchPreview, "Batch preview",
        [this] { return batchPreview != nullptr && batchPreview->isRunning(); },
        {}, {}, {}, {},
        false, false, true, false, false
    });
    jobs.registerJob({
        JobId::FolderGenre, "Folder genre",
        [this] { return folderGenreWork.valid(); },
        {}, {}, {}, {},
        false, true, true, false, false
    });
    jobs.registerJob({
        JobId::LibraryVectors, "Library description",
        [this] { return vectorPass != nullptr && vectorPass->isRunning(); },
        {}, {}, {},
        [this] { if (vectorPass) vectorPass->cancel(); },
        false, false, true, true, false
    });
    jobs.registerJob({
        JobId::CreatedDates, "Created dates",
        [this] { return createdDateWork.valid(); },
        {}, {}, {},
        [this] { cancelCreatedDates = true; },
        false, false, true, false, false
    });
    jobs.registerJob({
        JobId::SpectralAnalysis, "Spectral analysis",
        [this] { return spectralAnalysis != nullptr && spectralAnalysis->isRunning(); },
        {}, {}, {},
        [this] { if (spectralAnalysis) spectralAnalysis->cancel(); },
        false, false, true, true, false
    });
}

bool MainComponent::analysisBlocks(bool pauseIsEnough) const
{
    return jobs.analysisBlocks(pauseIsEnough);
}

void MainComponent::runWhenAnalysisStops(std::function<void()> retry, int attemptsLeft)
{
    // A cancelled worker stops at its next checkpoint; poll instead of joining on the message
    // thread, then run the operation once the job has really ended.
    if (! jobs.analysisBlocks(false)) { if (retry) retry(); return; }
    if (attemptsLeft <= 0)
    {
        status.setText("The job is still stopping; try again in a moment.", juce::dontSendNotification);
        return;
    }
    juce::Timer::callAfterDelay(100, [safe = juce::Component::SafePointer<MainComponent>(this),
                                      retry, attemptsLeft]
    {
        if (safe != nullptr) safe->runWhenAnalysisStops(retry, attemptsLeft - 1);
    });
}

bool MainComponent::analysisAllows(const juce::String& operation, bool pauseIsEnough,
                                   std::function<void()> retry)
{
    const auto blocker = jobs.blockingAnalysisJob(pauseIsEnough);
    if (! blocker.has_value()) return true;
    const bool scanning = (*blocker == JobId::Indexing);
    const juce::String job = scanning ? "the library scan" : "smart analysis";
    juce::String message = operation + " is unavailable while " + job + " is running.";
    message += pauseIsEnough
        ? " Pause it to continue, or cancel it. A paused job resumes from Pause."
        : " Cancel it to continue, or wait until it finishes.";
    auto safe = juce::Component::SafePointer<MainComponent>(this);
    const auto jobId = *blocker;
    const auto choose = [safe, jobId, retry](int id)
    {
        if (safe == nullptr || id == 0) return;
        if (id == 1)
        {
            safe->jobs.pauseAnalysis(jobId);
            if (retry) retry();
            return;
        }
        safe->jobs.cancelJob(jobId);
        safe->status.setText("Cancelling...", juce::dontSendNotification);
        safe->runWhenAnalysisStops(retry, 100);
    };
    const auto title = operation + " is unavailable";
    const auto cancelLabel = scanning ? juce::String("Cancel scan") : juce::String("Cancel analysis");
    if (pauseIsEnough)
        dialogs::showAlert(*this, title, message,
            { { scanning ? "Pause scan" : "Pause analysis", 1 }, { cancelLabel, 2 }, { "Close", 0 } },
            choose);
    else
        dialogs::showAlert(*this, title, message, { { cancelLabel, 2 }, { "Close", 0 } }, choose);
    return false;
}

bool MainComponent::normalizeJobIdle() const
{
    return jobs.normalizeJobIdle();
}

void MainComponent::beginNormalize(const std::vector<juce::File>& files,
                                   const std::map<juce::String, int64_t>& sampleIds,
                                   bool overwriteOriginals)
{
    if (normalizer == nullptr || files.empty()) return;
    // The timer may not have noticed that the previous batch ended; finish it now so its catalog
    // rows and copies are not lost when this run replaces the service results.
    if (normalizeWasRunning && ! normalizer->progress().running)
    {
        finishNormalize();
        // The failed start below must not let the timer finish the same batch a second time.
        normalizeWasRunning = false;
        normalizeResults.clear();
    }
    NormalizeOptions options;
    options.overwriteOriginals = overwriteOriginals;
    options.originalDisposal = appSettings.overwriteOriginalDisposal;
    if (! normalizer->start(files, options))
    {
        status.setText("Normalize could not start.", juce::dontSendNotification);
        return;
    }
    normalizeSampleIds = sampleIds;
    normalizeResults.clear();
    normalizeWasRunning = true;
    status.setText("Normalizing " + juce::String((int) files.size()) + " file(s) to -0.1 dBFS...",
                   juce::dontSendNotification);
}

void MainComponent::finishNormalize()
{
    if (normalizer == nullptr) return;
    const auto progress = normalizer->progress();
    normalizeResults = normalizer->results();
    juce::String text = (progress.cancelled ? "Normalize cancelled" : "Normalized")
        + juce::String(" ") + juce::String(progress.normalized) + "/" + juce::String(progress.total)
        + " file(s)";
    if (progress.unchanged > 0) text += ", unchanged " + juce::String(progress.unchanged);
    if (progress.skipped > 0) text += ", skipped " + juce::String(progress.skipped);
    if (progress.failed > 0) text += ", failed " + juce::String(progress.failed);
    juce::StringArray problems;
    for (const auto& result : normalizeResults)
        if (result.state == NormalizeFileState::failed || result.state == NormalizeFileState::skipped)
            problems.add(result.source.getFileName() + ": " + result.error);
        else if (result.state == NormalizeFileState::normalized && result.warning.isNotEmpty())
            problems.add(result.source.getFileName() + ": " + result.warning);
    status.setText(text, juce::dontSendNotification);
    status.setTooltip(problems.isEmpty() ? text : problems.joinIntoString("\n"));
    // The open preview may be showing a file that was just rewritten; reload it so the waveform
    // and the reader agree with the bytes on disk. Files with unsaved edits were skipped above.
    for (const auto& result : normalizeResults)
        if (result.replacedOriginal
            && (preview.loadedFilePath() == result.source
                || preview.loadedFilePath() == result.destination))
        {
            preview.loadFile(result.destination, false);
            break;
        }
    reloadLibrary();
    syncNormalizedCatalog();
}

namespace
{
juce::String renameStableStamp(const juce::String& stamp)
{
    return stamp.upToLastOccurrenceOf("|", false, false);
}

bool matchesJournal(const juce::File& file, const juce::String& stamp)
{
    // A crash between rename and journal commit leaves only the pre-move identity.
    return stamp.isNotEmpty() && files::deletionStamp(file, stamp.containsChar('|')) == stamp;
}
}

MainComponent::DeletionStamps MainComponent::freezeDiskDeletion(const std::vector<SampleRecord>& records) const
{
    DeletionStamps stamps;
    for (const auto& row : diskDeletionCandidates(records))
    {
        const auto stamp = files::deletionStamp(juce::File(row.filePath));
        if (stamp.isNotEmpty()) stamps.emplace(row.filePath, stamp);
    }
    return stamps;
}

bool MainComponent::isProtectedExportPath(const juce::File& file) const
{
    const auto testDirectory = AppSettings::testSettingsDirectory();
    return files::intersectsProtectedPath(file, AudioExporter::defaultExportFolder(), true)
        || (testDirectory != juce::File() && files::intersectsProtectedPath(file, testDirectory.getChildFile("exports"), true));
}
std::vector<SampleRecord> MainComponent::diskDeletionCandidates(const std::vector<SampleRecord>& records, const DeletionStamps* stamps) const
{
    std::vector<SampleRecord> candidates;
    if (diskDeletionLock == nullptr) return candidates;
    juce::StringArray paths;
    for (const auto& record : records)
    {
        const juce::File file(record.filePath);
        if (stamps && (!stamps->count(record.filePath)
            || stamps->at(record.filePath) != files::deletionStamp(file))) continue;
        if (record.isDiscEntry() || record.containerPath.isNotEmpty() || !file.existsAsFile()
            || file.isSymbolicLink() || isProtectedExportPath(file)
            || file.getParentDirectory().getFileName().startsWith(files::pendingDeletePrefix))
            continue;
        if (!files::hasLinkedParent(file) && paths.addIfNotAlreadyThere(file.getFullPathName()))
            candidates.push_back(record);
    }
    return candidates;
}

bool MainComponent::diskDeletionBlocked() const
{
    return cacheMaintenance.getNumJobs() > 0 || isSplitRunning() || isExtractRunning() || isBatchRunning() || isNormalizeRunning()
        || fullScanRunning() || (spectralAnalysis && spectralAnalysis->progress().running)
        || (vectorPass && vectorPass->isRunning())
        || cleanupCatalogWork.valid() || folderDeletionWork.valid()
        || (indexer && indexer->progress().running) || (smart && smart->progress().running)
        || (tagging && tagging->progress().running) || (autoTag && autoTag->progress().running);
}

bool MainComponent::canDeleteFolderFromDisk(const juce::File& folder) const
{
    return !embeddedUi && diskDeletionLock != nullptr && readRepo != nullptr && writeRepo != nullptr
        && folder.isDirectory() && folder != folder.getParentDirectory() && !folder.isSymbolicLink()
        && !files::hasLinkedParent(folder) && !folder.getFileName().startsWithIgnoreCase(files::pendingDeletePrefix)
        && !files::intersectsProtectedPath(folder, juce::File::getSpecialLocation(juce::File::userHomeDirectory), false)
        && !files::intersectsProtectedPath(folder, dbPath, false) && !files::intersectsProtectedPath(folder, settingsFile(), false)
        && !isProtectedExportPath(folder);
}

void MainComponent::confirmFolderDeletion(const juce::File& folder, files::DisposalPolicy policy)
{
    if (!canDeleteFolderFromDisk(folder)) return;
    if (diskDeletionBlocked() || folderGenreWork.valid())
    {
        explainDiskDeletionBlocked(false);
        return;
    }
    const auto identifier = folder.getFileIdentifier();
    const auto revision = files::deletionStamp(folder);
    if (identifier == 0 || revision.isEmpty())
    {
        status.setText("Could not verify the folder on disk.", juce::dontSendNotification);
        return;
    }
    const bool trash = policy == files::DisposalPolicy::Trash;
    const juce::String action = trash ? "Move to trash" : "Delete completely";
    const auto message = folder.getFullPathName()
        + "\n\nThis removes the folder and everything inside it, including files outside the catalog."
        + (trash ? "\n\nTo recover the folder, restore it from the system Trash and add it to Sonicator again."
                 : "\n\nThe folder bypasses the Trash and cannot be restored with Undo.");
    auto* alert = new juce::AlertWindow(action + "?", message, juce::MessageBoxIconType::WarningIcon, this);
    alert->setLookAndFeel(&getLookAndFeel());
    alert->addButton("Cancel", 0, juce::KeyPress(juce::KeyPress::escapeKey), juce::KeyPress(juce::KeyPress::returnKey));
    alert->addButton(action, 1);
    alert->centreAroundComponent(this, alert->getWidth(), alert->getHeight());
    alert->enterModalState(true, juce::ModalCallbackFunction::create(
        [safe = juce::Component::SafePointer<MainComponent>(this), catalog = dbPath, folder, identifier, revision, policy](int result)
        {
            if (result != 1 || safe == nullptr || safe->dbPath != catalog) return;
            if (!safe->canDeleteFolderFromDisk(folder) || folder.getFileIdentifier() != identifier
                || files::deletionStamp(folder) != revision)
            {
                safe->status.setText("The folder is unavailable or has changed.", juce::dontSendNotification);
                return;
            }
            if (safe->diskDeletionBlocked() || safe->folderGenreWork.valid())
            {
                safe->explainDiskDeletionBlocked(false);
                return;
            }
            const auto openFile = safe->preview.loadedFilePath();
            if (openFile.isAChildOf(folder))
            {
                if (safe->preview.hasUnsavedEditsFor(openFile))
                {
                    safe->status.setText("Save or discard the edits in this folder first.", juce::dontSendNotification);
                    return;
                }
                safe->preview.clearSource();
            }
            try
            {
                safe->startFolderRemoval(folder, [folder, policy, identifier, revision]
                {
                    if (files::deletionStamp(folder) != revision)
                        return files::DisposalOutcome{ false, "Folder changed before inspection.", folder };
                    return files::disposeFolder(folder, policy, identifier);
                });
            }
            catch (const std::exception& e)
            {
                safe->status.setText(juce::String::fromUTF8(e.what()), juce::dontSendNotification);
                return;
            }
            safe->folderDeletionPolicy = policy;
        }), true);
}

void MainComponent::startFolderRemoval(const juce::File& folder, std::function<files::DisposalOutcome()> diskAction)
{
    deletingFolder = folder;
    removingFromDisk = static_cast<bool>(diskAction);
    folderDeletionWork = std::async(std::launch::async,
        [repo = writeRepo.get(), folder, action = std::move(diskAction)]
        {
            FolderResult result { { true, {}, {} }, {} };
            if (action) result.disk = action();
            if (!result.disk.ok) return result;
            try
            {
                result.removal = repo->removeFolder(folder.getFullPathName());
                if (result.removal.rowsRemoved > 0)
                {
                    try { repo->refreshDuplicates(); }
                    catch (const std::exception& e)
                    {
                        // Removal has committed. Still apply its UI and settings changes.
                        result.disk.error = "Duplicate refresh failed: " + juce::String::fromUTF8(e.what());
                    }
                }
            }
            catch (const std::exception& e)
            {
                result.disk.ok = false;
                result.disk.error = juce::String(action ? "Folder removed from disk. " : "")
                    + "Catalog update failed: " + e.what();
            }
            return result;
        });
    auto* progress = new juce::AlertWindow("Removing folder", folder.getFullPathName(),
                                           juce::MessageBoxIconType::NoIcon, this);
    folderDeletionProgress = progress;
    progress->setLookAndFeel(&getLookAndFeel());
    progress->setEscapeKeyCancels(false);
    progress->centreAroundComponent(this, progress->getWidth(), progress->getHeight());
    progress->enterModalState(true, nullptr, false);
}

void MainComponent::finishFolderDeletion()
{
    if (!folderDeletionWork.valid()
        || folderDeletionWork.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
    juce::String message;
    try
    {
        const auto result = folderDeletionWork.get();
        if (!result.disk.ok) message = result.disk.error;
        else
        {
            applyFolderRemoval(deletingFolder.getFullPathName(), result.removal);
            if (removingFromDisk)
                message = folderDeletionPolicy == files::DisposalPolicy::Trash
                    ? "Folder moved to Trash." : "Folder permanently deleted.";
            if (result.disk.error.isNotEmpty())
                message = (removingFromDisk ? message : status.getText()) + " " + result.disk.error;
        }
    }
    catch (const std::exception& e) { message = juce::String::fromUTF8(e.what()); }
    folderDeletionProgress.deleteAndZero();
    if (message.isNotEmpty()) status.setText(message, juce::dontSendNotification);
    status.setTooltip(status.getText());
}

void MainComponent::explainDiskDeletionBlocked(bool restoring)
{
    dialogs::showAlert(*this, restoring ? "Cannot restore files yet" : "Cannot delete files yet",
                       "Wait for the current scan, analysis or file operation to finish, or cancel it and try again.",
                       { { "OK", 0 } }, [](int) {}, juce::MessageBoxIconType::InfoIcon);
}

bool MainComponent::canStartDiskDeletion(const std::vector<SampleRecord>& candidates)
{
    if (embeddedUi || candidates.empty() || writeRepo == nullptr || readRepo == nullptr) return false;
    if (diskDeletionBlocked())
    {
        explainDiskDeletionBlocked(false);
        return false;
    }
    for (const auto& record : candidates)
        if (preview.hasUnsavedEditsFor(juce::File(record.filePath)))
        {
            status.setText("A selected file has unsaved edits. Save or discard them first.",
                           juce::dontSendNotification);
            return false;
        }
    return true;
}

std::vector<MainComponent::PendingDeletion> MainComponent::planDiskDeletion(
    const std::vector<SampleRecord>& candidates, const DeletionStamps& stamps, bool permanent)
{
    DeletionBatch plan { dbPath, {} };
    plan.files.reserve(candidates.size());
    try
    {
        for (const auto& record : candidates)
        {
            const juce::File file(record.filePath);
            plan.files.push_back({ file, files::makeStagedDeletionPath(file), file.getSize(),
                file.getLastModificationTime(), !permanent && !writeRepo->hasExactIgnore(record.filePath),
                renameStableStamp(stamps.at(record.filePath)) });
        }
    }
    catch (const std::exception& e)
    {
        status.setText(juce::String::fromUTF8(e.what()), juce::dontSendNotification);
        return {};
    }
    // One write-ahead plan covers all paths. Recovery distinguishes completed moves
    // by their unique staging locations even if the final journal write never runs.
    pendingDeletions.push_back(std::move(plan));
    const bool saved = saveDiskDeletions();
    auto entries = std::move(pendingDeletions.back().files);
    pendingDeletions.pop_back();
    if (saved) return entries;
    status.setText("Cannot write the undo journal. Files were left in place.", juce::dontSendNotification);
    return {};
}

void MainComponent::deleteFilesFromDisk(const std::vector<SampleRecord>& records, const DeletionStamps& stamps)
{
    const auto candidates = diskDeletionCandidates(records, &stamps);
    if (!canStartDiskDeletion(candidates)) return;
    const auto plan = planDiskDeletion(candidates, stamps, false);
    if (plan.empty()) return;
    pendingDeletions.push_back({ dbPath, {} });
    auto& batch = pendingDeletions.back();
    juce::StringArray errors;
    for (size_t i = 0; i < plan.size(); ++i)
    {
        const auto& pending = plan[i];
        const auto& record = candidates[i];
        const auto& original = pending.original;
        if (preview.loadedFilePath() == original) preview.clearSource();
        batch.files.push_back(pending);
        if (files::deletionStamp(original) != stamps.at(record.filePath) || isProtectedExportPath(original))
        {
            batch.files.pop_back();
            errors.add("File changed before staging: " + record.filePath);
            continue;
        }
        const auto staged = files::stageFileDeletion(original, pending.staged);
        if (!staged.ok)
        {
            batch.files.pop_back();
            errors.add(staged.error);
            continue;
        }
        const auto moved = files::deletionStamp(pending.staged);
        if (renameStableStamp(moved) != pending.stamp)
        {
            const auto rollback = files::restoreStagedDeletion(pending.staged, original);
            if (rollback.ok) batch.files.pop_back();
            errors.add("File changed during staging: " + record.filePath + " " + rollback.error);
            continue;
        }
        batch.files.back().stamp = moved;
        try
        {
            if (pending.addedIgnore) writeRepo->ignorePath(record.filePath, false);
        }
        catch (const std::exception& e)
        {
            errors.add(juce::String(e.what()));
            const auto rollback = files::restoreStagedDeletion(pending.staged, original);
            if (rollback.ok) batch.files.pop_back();
            else errors.add(rollback.error);
        }
    }
    const auto count = (int)batch.files.size();
    if (batch.files.empty()) pendingDeletions.pop_back();
    saveDiskDeletions();
    if (count != 0) refreshAfterDiskDeletion();
    auto message = count == 0 ? juce::String("No file was deleted")
                              : "Deleted " + juce::String(count) + " file(s). Undo is available in the file list.";
    if (!errors.isEmpty()) message << ". " << errors[0];
    status.setText(message, juce::dontSendNotification);
    status.setTooltip(errors.isEmpty() ? message : errors.joinIntoString("\n"));
}

void MainComponent::deleteFilesPermanently(const std::vector<SampleRecord>& records, const DeletionStamps& stamps)
{
    auto candidates = diskDeletionCandidates(records, &stamps);
    if (!canStartDiskDeletion(candidates)) return;
    auto verified = stamps;
    for (auto& record : candidates)
    {
        const juce::File file(record.filePath);
        if (file.getFileIdentifier() == 0) verified.erase(record.filePath);
        if (record.fileSize <= 0) record.fileSize = file.getSize();
        if (record.dateModified <= 0) record.dateModified = file.getLastModificationTime().toMilliseconds();
    }
    if (!appSettings.confirmPermanentDeletion)
    {
        performPermanentDeletion(candidates, verified, records.size(), false);
        return;
    }

    struct DeleteAlert final : juce::AlertWindow
    {
        DeleteAlert(MainComponent& owner, const juce::String& title)
            : AlertWindow(title, "Files will bypass the Trash and cannot be restored with Undo.",
                          juce::MessageBoxIconType::WarningIcon, &owner)
        {
            setLookAndFeel(&owner.getLookAndFeel());
            skipWarning.setComponentID("skipPermanentDeletionWarning");
            skipWarning.setSize(230, 28);
            addCustomComponent(&skipWarning);
            addButton("Cancel", 0, juce::KeyPress(juce::KeyPress::escapeKey),
                      juce::KeyPress(juce::KeyPress::returnKey));
            addButton("Delete completely", 1);
            centreAroundComponent(&owner, getWidth(), getHeight());
        }
        ~DeleteAlert() override { removeCustomComponent(0); }
        juce::ToggleButton skipWarning { "Don't show again" };
    };

    const auto title = candidates.size() == 1
        ? "Permanently delete " + candidates.front().fileName + "?"
        : "Permanently delete " + juce::String(candidates.size()) + " files?";
    auto* alert = new DeleteAlert(*this, title);
    alert->enterModalState(true, juce::ModalCallbackFunction::create(
        [safe = juce::Component::SafePointer<MainComponent>(this),
         dialog = juce::Component::SafePointer<DeleteAlert>(alert),
         catalog = dbPath, candidates = std::move(candidates), verified = std::move(verified),
         requested = records.size()](int result)
        {
            if (result == 1 && safe != nullptr && dialog != nullptr && safe->dbPath == catalog)
                safe->performPermanentDeletion(candidates, verified, requested, dialog->skipWarning.getToggleState());
        }), true);
}

void MainComponent::performPermanentDeletion(const std::vector<SampleRecord>& records,
                                             const DeletionStamps& stamps,
                                             size_t requested, bool skipWarning)
{
    const auto candidates = diskDeletionCandidates(records, &stamps);
    if (!canStartDiskDeletion(candidates)) return;
    const auto plan = planDiskDeletion(candidates, stamps, true);
    if (plan.empty()) return;
    juce::StringArray removed, hashes, errors;
    for (size_t i = 0; i < plan.size(); ++i)
    {
        const auto& record = candidates[i];
        const juce::File file(record.filePath);
        if (preview.loadedFilePath() == file) preview.clearSource();
        if (files::hasLinkedParent(file) || isProtectedExportPath(file)
            || files::deletionStamp(file) != stamps.at(record.filePath)
            || (record.fileSize > 0 && file.getSize() != record.fileSize)
            || (record.dateModified > 0 && file.getLastModificationTime().toMilliseconds() != record.dateModified))
        {
            errors.add("File or folder changed: " + file.getFullPathName());
            continue;
        }
        const auto& staged = plan[i].staged;
        const auto& expected = stamps.at(record.filePath);
        auto result = files::stageFileDeletion(file, staged);
        if (result.ok)
        {
            if (files::isStagedDeletionPath(staged, file) && !isProtectedExportPath(staged)
                && files::deletionStamp(staged, false) == renameStableStamp(expected))
                result = files::disposeFile(staged, files::DisposalPolicy::DeletePermanently);
            else
                result = { false, "File changed during staging: " + record.filePath, staged };
            if (!result.ok)
            {
                const auto rollback = files::restoreStagedDeletion(staged, file);
                if (!rollback.ok)
                {
                    pendingDeletions.push_back({ dbPath, { plan[i] } });
                    errors.add(rollback.error);
                    continue;
                }
            }
            else staged.getParentDirectory().deleteFile();
        }
        if (!result.ok)
        {
            errors.add(result.error);
            continue;
        }
        removed.add(record.filePath);
        if (record.fileHash.isNotEmpty()) hashes.addIfNotAlreadyThere(record.fileHash);
    }
    if (! removed.isEmpty())
    {
        try
        {
            writeRepo->removeByPaths(removed);
            if (!hashes.isEmpty()) writeRepo->refreshDuplicateHashes(hashes);
        }
        catch (const std::exception& e) { errors.add("Catalog update failed: " + juce::String(e.what())); }
        refreshAfterDiskDeletion();
        if (skipWarning)
        {
            try
            {
                settingsStore.update([](AppSettings& saved) { saved.confirmPermanentDeletion = false; });
                appSettings.confirmPermanentDeletion = false;
                if (settingsPanel != nullptr) settingsPanel->setPermanentDeletionWarning(false);
            }
            catch (const std::exception& e) { errors.add("Warning preference could not be saved: " + juce::String(e.what())); }
        }
    }
    saveDiskDeletions();
    auto message = removed.isEmpty() ? juce::String("No file was deleted")
                                    : "Permanently deleted " + juce::String(removed.size()) + " file(s)";
    if (requested > candidates.size()) message << ". Protected or unavailable files were skipped.";
    if (!errors.isEmpty()) message << ". " << errors[0];
    status.setText(message, juce::dontSendNotification);
    status.setTooltip(errors.isEmpty() ? message : errors.joinIntoString("\n"));
}

void MainComponent::refreshAfterDiskDeletion()
{
    const auto position = library.captureScrollPosition();
    clearSampleSelection();
    reloadLibrary();
    library.restoreScrollPosition(position);
    requestFolderTreeRefresh();
    refreshFavorites();
}

void MainComponent::undoDiskDeletion()
{
    if (writeRepo == nullptr) return;
    if (diskDeletionBlocked())
    {
        explainDiskDeletionBlocked(true);
        return;
    }
    auto batch = std::find_if(pendingDeletions.rbegin(), pendingDeletions.rend(),
                              [this](const auto& item) { return item.catalog == dbPath; });
    if (batch == pendingDeletions.rend()) return;
    juce::StringArray errors;
    int restored = 0;
    for (auto file = batch->files.begin(); file != batch->files.end();)
    {
        if (file->staged != juce::File())
        {
            if ((file->stamp.isNotEmpty() && !matchesJournal(file->staged, file->stamp))
                || file->staged.getSize() != file->bytes || file->staged.getLastModificationTime() != file->modified)
            {
                errors.add("The staged file changed: " + file->staged.getFullPathName());
                ++file;
                continue;
            }
            const auto result = files::restoreStagedDeletion(file->staged, file->original);
            if (!result.ok)
            {
                errors.add(result.error);
                ++file;
                continue;
            }
            file->staged = juce::File();
        }
        try
        {
            if (const auto row = writeRepo->findByPath(file->original.getFullPathName()))
                writeRepo->setMissing({ row->id }, false);
            if (file->addedIgnore) writeRepo->unignorePath(file->original.getFullPathName());
            ++restored;
            file = batch->files.erase(file);
        }
        catch (const std::exception& e)
        {
            errors.add("File restored. Catalog update failed: " + juce::String(e.what()));
            ++file;
        }
    }
    if (batch->files.empty()) pendingDeletions.erase(std::prev(batch.base()));
    saveDiskDeletions();
    reloadLibrary();
    requestFolderTreeRefresh();
    refreshFavorites();
    auto message = "Restored " + juce::String(restored) + " file(s)";
    if (!errors.isEmpty()) message << ". " << errors[0];
    status.setText(message, juce::dontSendNotification);
    status.setTooltip(errors.isEmpty() ? message : errors.joinIntoString("\n"));
}

juce::File MainComponent::diskDeletionJournal() const
{
    return dbPath.getSiblingFile(dbPath.getFileName() + ".pending-deletions.json");
}

bool MainComponent::saveDiskDeletions() const
{
    if (diskDeletionLock == nullptr) return false;
    juce::Array<juce::var> groups;
    for (const auto& batch : pendingDeletions)
    {
        if (batch.catalog != dbPath || batch.files.empty()) continue;
        juce::Array<juce::var> rows;
        for (const auto& file : batch.files)
        {
            auto* row = new juce::DynamicObject();
            row->setProperty("original", file.original.getFullPathName());
            row->setProperty("staged", file.staged.getFullPathName());
            row->setProperty("stamp", file.stamp);
            row->setProperty("bytes", file.bytes);
            row->setProperty("mtime", file.modified.toMilliseconds());
            row->setProperty("ignore", file.addedIgnore);
            rows.add(juce::var(row));
        }
        groups.add(juce::var(rows));
    }
    const auto journal = diskDeletionJournal();
    if (groups.isEmpty() && !journal.exists()) return true;
    const auto json = juce::JSON::toString(juce::var(groups), true);
    juce::TemporaryFile temp(journal, juce::TemporaryFile::useHiddenFile);
    {
        juce::FileOutputStream stream(temp.getFile());
        if (!stream.openedOk() || !stream.write(json.toRawUTF8(), json.getNumBytesAsUTF8())) return false;
        stream.flush();
        if (stream.getStatus().failed()) return false;
    }
    if (temp.getFile().getSize() != (juce::int64)json.getNumBytesAsUTF8()) return false;
    return temp.overwriteTargetFileWithTemporary();
}

void MainComponent::loadDiskDeletions()
{
    diskDeletionLock = std::make_unique<juce::InterProcessLock>(
        "Sonicator.delete." + juce::String::toHexString(dbPath.getFullPathName().hashCode64()));
    if (!diskDeletionLock->enter(0))
    {
        diskDeletionLock.reset();
        return;
    }
    const auto journal = diskDeletionJournal();
    if (!journal.existsAsFile()) return;
    if (writeRepo == nullptr) return;
    const auto parsed = juce::JSON::parse(journal.loadFileAsString());
    const auto* groups = parsed.getArray();
    if (groups == nullptr)
    {
        juce::Logger::writeToLog("Cannot read the file deletion journal: " + journal.getFullPathName());
        diskDeletionLock.reset();
        return;
    }
    for (const auto& group : *groups)
    {
        const auto* rows = group.getArray();
        if (rows == nullptr) continue;
        DeletionBatch batch{ dbPath, {} };
        for (const auto& row : *rows)
        {
            const auto originalPath = row.getProperty("original", {}).toString();
            const auto stagedPath = row.getProperty("staged", {}).toString();
            if (!juce::File::isAbsolutePath(originalPath)) continue;
            const juce::File original(originalPath);
            const auto staged = juce::File::isAbsolutePath(stagedPath) ? juce::File(stagedPath) : juce::File();
            if (staged != juce::File() && !files::isStagedDeletionPath(staged, original)) continue;
            if (isProtectedExportPath(original)) continue;
            const auto stamp = row.getProperty("stamp", {}).toString();
            // The process may have stopped before this item in the plan was touched.
            if (stamp.isNotEmpty() && !stamp.containsChar('|') && staged != juce::File()
                && !staged.exists() && original.existsAsFile()) continue;
            if (staged != juce::File() && !staged.existsAsFile() && !original.existsAsFile()
                && original.getParentDirectory().isDirectory())
            {
                // A termination between recycling the file and committing the catalog can leave
                // the row hidden. Keep its metadata and make the missing state explicit.
                try
                {
                    if (const auto record = writeRepo->findByPath(originalPath))
                        writeRepo->setMissing({ record->id });
                    if ((bool)row.getProperty("ignore", false)) writeRepo->unignorePath(originalPath);
                    continue;
                }
                catch (const std::exception& e) { juce::Logger::writeToLog(e.what()); }
            }
            batch.files.push_back({ original, !staged.existsAsFile() && original.existsAsFile() ? juce::File() : staged,
                                    (juce::int64)row.getProperty("bytes", 0),
                                    juce::Time((juce::int64)row.getProperty("mtime", 0)),
                                    (bool)row.getProperty("ignore", false), stamp });
        }
        if (!batch.files.empty()) pendingDeletions.push_back(std::move(batch));
    }
}

void MainComponent::finishDiskDeletions() noexcept
{
    if (diskDeletionLock == nullptr || writeRepo == nullptr) return;
    for (auto& batch : pendingDeletions)
    {
        if (batch.catalog != dbPath) continue;
        for (auto file = batch.files.begin(); file != batch.files.end();)
        {
            try
            {
                if (file->staged == juce::File())
                {
                    if (file->addedIgnore && file->original.existsAsFile())
                        writeRepo->unignorePath(file->original.getFullPathName());
                    file = batch.files.erase(file);
                    continue;
                }
                if (!file->stamp.containsChar('|') || !matchesJournal(file->staged, file->stamp)
                    || !files::isStagedDeletionPath(file->staged, file->original)
                    || file->staged.getSize() != file->bytes || file->staged.getLastModificationTime() != file->modified
                    || isProtectedExportPath(file->original))
                {
                    ++file;
                    continue;
                }
                const auto result = files::recycleStagedDeletion(file->staged);
                if (!result.ok)
                {
                    juce::Logger::writeToLog(result.error);
                    ++file;
                    continue;
                }
                const auto folder = file->staged.getParentDirectory();
                if (folder.getNumberOfChildFiles(juce::File::findFilesAndDirectories) == 0) folder.deleteFile();
                const auto path = file->original.getFullPathName();
                if (file->original.exists())
                {
                    if (file->addedIgnore) writeRepo->unignorePath(path);
                }
                else
                {
                    const auto record = writeRepo->findByPath(path);
                    writeRepo->removeByPaths({path});
                    if (record && record->fileHash.isNotEmpty())
                        writeRepo->refreshDuplicateHashes({record->fileHash});
                }
                file = batch.files.erase(file);
            }
            catch (const std::exception& e)
            {
                juce::Logger::writeToLog(e.what());
                ++file;
            }
        }
    }
    saveDiskDeletions();
}
void MainComponent::openDuplicateCleanup(const juce::String& folder)
{
    if (embeddedUi || readRepo == nullptr || writeRepo == nullptr) return;
    if (duplicateDialog != nullptr) { duplicateDialog->toFront(true); return; }
    if (cleanupCatalogWork.valid())
    {
        status.setText("Wait for the catalog update to finish.", juce::dontSendNotification);
        return;
    }
    if (isSplitRunning() || isExtractRunning() || isBatchRunning() || isNormalizeRunning())
    {
        status.setText("Wait for the running job to finish before cleaning duplicates.",
                       juce::dontSendNotification);
        return;
    }
    std::vector<SampleRepository::DuplicateGroup> groups;
    try
    {
        // A previous run may have crashed between moving a copy aside and creating its link.
        const auto recovered = files::DuplicateCleanupService::recoverInterrupted(
            files::DuplicateCleanupService::defaultJournalFile());
        juce::ignoreUnused(recovered);
        const auto all = readRepo->duplicateGroups();
        if (folder.isEmpty())
        {
            groups = all;
        }
        else
        {
            // A folder scope only offers copies inside that folder: keeping an outside original
            // here would hide a cross-folder decision the person did not ask for.
            const juce::File root(folder);
            for (const auto& group : all)
            {
                SampleRepository::DuplicateGroup scoped;
                scoped.hash = group.hash;
                scoped.size = group.size;
                for (const auto& member : group.members)
                    if (juce::File(member.path).isAChildOf(root))
                        scoped.members.push_back(member);
                if (scoped.members.size() >= 2) groups.push_back(std::move(scoped));
            }
        }
    }
    catch (const std::exception& e)
    {
        status.setText("Could not read duplicate groups: " + juce::String::fromUTF8(e.what()),
                       juce::dontSendNotification);
        return;
    }
    if (groups.empty())
    {
        status.setText(folder.isEmpty()
                           ? "No byte-identical duplicates were found in this catalog."
                           : "No byte-identical duplicates were found in " + folder + ".",
                       juce::dontSendNotification);
        return;
    }
    auto* dialog = new DuplicateCleanupDialog(std::move(groups), folder);
    const auto previousPreview = preview.loadedFilePath();
    dialog->onAudition = [safe = juce::Component::SafePointer<MainComponent>(this)]
        (const juce::File& file)
    {
        if (safe == nullptr || ! file.existsAsFile()) return;
        const auto play = [safe, file]
        {
            if (safe == nullptr) return;
            // loadFile also restarts a source that is already loaded and stopped.
            if (! safe->preview.loadFile(file, true)) return;
            if (! safe->preview.transportPlaying()) safe->preview.playPause();
        };
        // Auditioning replaces the preview source; never discard unsaved waveform edits silently.
        if (safe->preview.hasUnsavedEdits())
            safe->preview.withUnsavedEditsConfirmed(
                [play](bool proceed) { if (proceed) play(); });
        else
            play();
    };
    dialog->onStopAudition = [safe = juce::Component::SafePointer<MainComponent>(this),
                              previousPreview]
    {
        if (safe == nullptr) return;
        safe->preview.stopPlayback();
        if (previousPreview != juce::File() && previousPreview.existsAsFile())
            safe->preview.loadFile(previousPreview, false);
        else
            safe->preview.clearSource();
    };
    dialog->onRun = [safe = juce::Component::SafePointer<MainComponent>(this)]
    {
        if (safe != nullptr) safe->preview.stopPlayback();
    };
    dialog->onFinished = [safe = juce::Component::SafePointer<MainComponent>(this),
                          catalogPath = dbPath](const juce::StringArray& removed,
                                                const juce::StringArray& linked,
                                                const juce::String& summary)
    {
        if (safe != nullptr && safe->dbPath == catalogPath)
            safe->applyDuplicateCleanupResult(removed, linked, summary);
    };
    dialog->onCancel = [safe = juce::Component::SafePointer<MainComponent>(this)]
    {
        if (safe == nullptr || safe->duplicateDialog == nullptr) return;
        safe->duplicateDialog->exitModalState(0);
        safe->duplicateDialog = nullptr;
    };
    auto* window = new DuplicateDialogWindow();
    window->setContentOwned(dialog, true);
    window->setLookAndFeel(&look);
    window->setUsingNativeTitleBar(false);
    window->setResizable(false, false);
    window->setSize(dialog->getWidth(), dialog->getHeight());
    window->centreAroundComponent(this, window->getWidth(), window->getHeight());
    window->onClose = [safe = juce::Component::SafePointer<MainComponent>(this), dialog]
    {
        if (safe == nullptr || safe->duplicateDialog == nullptr) return;
        // Closing during a run stops it first, so no window disappears under a live thread.
        if (dialog->isRunning()) { dialog->requestStop(); return; }
        safe->duplicateDialog->exitModalState(0);
        safe->duplicateDialog = nullptr;
    };
    duplicateDialog = window;
    window->enterModalState(true, nullptr, true);
}
void MainComponent::applyDuplicateCleanupResult(const juce::StringArray& removedPaths,
                                                const juce::StringArray& linkedPaths,
                                                const juce::String& summary)
{
    pendingCleanupSummary = summary;
    juce::StringArray hashes;
    if (readRepo != nullptr && ! removedPaths.isEmpty())
        for (const auto& path : removedPaths)
            if (const auto record = readRepo->findByPath(path))
                if (record->fileHash.isNotEmpty()) hashes.addIfNotAlreadyThere(record->fileHash);
    if (writeRepo == nullptr || (removedPaths.isEmpty() && linkedPaths.isEmpty()))
    {
        status.setText(summary, juce::dontSendNotification);
        return;
    }
    // Deleting hundreds of rows used to run on the message thread; that work is now off it.
    status.setText("Updating the catalog...", juce::dontSendNotification);
    status.setTooltip({});
    auto* repo = writeRepo.get();
    cleanupCatalogWork = std::async(std::launch::async,
        [repo, removedPaths, linkedPaths, hashes]
        {
            if (! removedPaths.isEmpty()) repo->removeByPaths(removedPaths);
            // The library needs to know these rows are now aliases, both for the Ignore symlinks
            // view and for the next duplicate review.
            if (! linkedPaths.isEmpty()) repo->setSymlinkFlags(linkedPaths, true);
            if (! hashes.isEmpty()) repo->refreshDuplicateHashes(hashes);
        });
}
void MainComponent::finishCleanupCatalogUpdate()
{
    if (! cleanupCatalogWork.valid()
        || cleanupCatalogWork.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
        return;
    try
    {
        cleanupCatalogWork.get();
    }
    catch (const std::exception& e)
    {
        status.setText("Duplicate cleanup finished, but the catalog update failed: "
                       + juce::String::fromUTF8(e.what()), juce::dontSendNotification);
        return;
    }
    clearSampleSelection();
    reloadLibrary();
    requestFolderTreeRefresh();
    refreshFavorites();
    status.setText(pendingCleanupSummary, juce::dontSendNotification);
}
void MainComponent::syncNormalizedCatalog()
{
    if (writeRepo == nullptr) return;
    for (const auto& result : normalizeResults)
    {
        if (result.state != NormalizeFileState::normalized) continue;
        const auto found = normalizeSampleIds.find(result.source.getFullPathName());
        const auto templateId = found != normalizeSampleIds.end() ? found->second : (int64_t) 0;
        enqueueCatalogSync(result.destination, templateId, ! result.replacedOriginal);
    }
}

bool MainComponent::fullScanRunning() const
{
    return jobs.pipelineRunning();
}

bool MainComponent::startFullScan(const juce::String& folder)
{
    if (embeddedUi || indexer == nullptr || smart == nullptr || folder.isEmpty()) return false;
    if (jobs.pipelineRunning())
    {
        status.setText("A full scan is already running.", juce::dontSendNotification);
        return false;
    }
    if (jobs.isRunning(JobId::Indexing) || jobs.isRunning(JobId::SmartAnalysis)
        || jobs.isRunning(JobId::SpectralAnalysis))
    {
        status.setText("Wait for the running job to finish before a full scan.",
                       juce::dontSendNotification);
        return false;
    }
    fullScanFolder = folder;
    fullScanFailed = false;
    fullScanMetadataStarted = false;
    autoMetadataStarted = false;
    std::vector<PipelineStep> steps;
    steps.push_back({
        "indexing",
        [this]
        {
            wasRunning = indexer && indexer->startSubtree(fullScanFolder, false, true);
            return wasRunning;
        },
        [this] { return jobs.isRunning(JobId::Indexing); },
        [this]
        {
            if (!indexer) return true;
            const auto p = indexer->progress();
            fullScanFailed = p.fatalError;
            return p.cancelled || fullScanFailed;
        }, {}
    });
    steps.push_back({
        "smart",
        [this]
        {
            fullScanFailed = !smart || !smart->startFolder(fullScanFolder, SmartAnalysisService::FolderPolicy::Resume,
                                                          indexer->takeSmartAudio());
            fullScanMetadataStarted = !fullScanFailed;
            smartWasRunning = fullScanMetadataStarted;
            return !fullScanFailed;
        },
        [this] { return jobs.isRunning(JobId::SmartAnalysis); },
        [this]
        {
            if (!smart) return true;
            const auto p = smart->progress();
            fullScanFailed = p.stage == SmartStage::Failed;
            return p.cancelled || fullScanFailed;
        }, {}
    });
    if (!jobs.startPipeline(std::move(steps), [this](bool cancelled)
        {
            const auto metadata = fullScanMetadataStarted && smart ? smart->progress() : SmartProgress {};
            scanstatus::show(status, scanstatus::summary(indexer->progress(), metadata,
                fullScanFailed, cancelled, fullScanFolder));
            fullScanFolder.clear();
        }))
    {
        fullScanFolder.clear();
        status.setText("Full scan: Failed to start.", juce::dontSendNotification);
        return false;
    }
    status.setText("Full scan: indexing " + folder, juce::dontSendNotification);
    return true;
}

void MainComponent::pollFullScan()
{
    jobs.pollPipeline();
}

void MainComponent::configureSpectralAnalysis()
{
    if (!spectralAnalysis) spectralAnalysis = std::make_unique<SpectralAnalysisService>();
    spectralAnalysis->configure(appSettings.analysisWorkers(), dbPath,
                                appSettings.spectraLimitGB * 1024LL * 1024 * 1024);
}

bool MainComponent::startFolderSpectra(const juce::String& path)
{
    if (embeddedUi || fullScanRunning() || !readRepo || (spectralAnalysis && spectralAnalysis->isRunning())) return false;
    configureSpectralAnalysis();
    spectralAnalysis->startLoading([catalog = dbPath, path](const auto& cancel)
    {
        Database connection(catalog, Database::AccessMode::readOnly);
        SampleRepository repo(connection);
        return repo.spectralFilesInFolder(path, cancel);
    });
    spectralStatusMs = 0;
    status.setText("Spectral analysis: preparing files...", juce::dontSendNotification);
    return !spectralAnalysis->progress().fatalError;
}

void MainComponent::startSpectralAnalysis(std::vector<juce::File> files)
{
    if (embeddedUi || fullScanRunning() || files.empty()) return;
    configureSpectralAnalysis();
    if (spectralAnalysis->isRunning())
    {
        status.setText("Spectral analysis is already running.", juce::dontSendNotification);
        return;
    }
    spectralAnalysis->start(std::move(files));
    spectralStatusMs = 0;
    status.setText("Spectral analysis: starting...", juce::dontSendNotification);
}

void MainComponent::pollSpectralAnalysis()
{
    if (spectralAnalysis == nullptr) return;
    const auto now = juce::Time::getMillisecondCounter();
    SpectralAnalysisService::Progress summary;
    if (auto warning = spectralAnalysis->takeWarning())
    {
        juce::String message;
        message << "Estimated new spectra: " << juce::File::descriptionOfSizeInBytes(warning->estimate)
                << "\nCache used: " << juce::File::descriptionOfSizeInBytes(warning->used)
                << " of " << juce::File::descriptionOfSizeInBytes(warning->limit);
        if (warning->free >= 0)
            message << "\nFree disk space: " << juce::File::descriptionOfSizeInBytes(warning->free);
        if (warning->exceedsDisk())
            message << "\n\nThe drive may run out of space. Some spectra may fail to save.";
        if (warning->exceedsLimit())
            message << "\n\nThe cache may discard older spectra to stay within its limit.";
        message << "\n\nChange the cache folder or limit in Settings > General > Library, or continue now.";
        juce::AlertWindow::showOkCancelBox(juce::MessageBoxIconType::WarningIcon,
            "Spectral analysis: low space", message, "Continue", "Cancel", this,
            juce::ModalCallbackFunction::create([warning](int choice) { warning->answer(choice != 0); }));
        return;
    }
    if (spectralAnalysis->takeFinished(summary))
    {
        scanstatus::show(status, scanstatus::spectra(summary));
        spectralStatusMs = now;
        return;
    }
    if (! spectralAnalysis->isRunning()) return;
    if (spectralStatusMs != 0 && now - spectralStatusMs < 300) return;
    const auto progress = spectralAnalysis->progress();
    scanstatus::show(status, scanstatus::spectra(progress));
    spectralStatusMs = now;
}


void MainComponent::pollScanIssues()
{
    if (embeddedUi) return;
    stalledFiles.clear();
    int failures = 0;
    juce::String log;
    const auto check = [&](ScanIssues& issues, const juce::String& stage, bool paused)
    {
        failures += issues.count();
        juce::StringArray fresh;
        stalledFiles.addArray(issues.stalled(paused, fresh));
        for (const auto& path : fresh)
            log << juce::Time::getCurrentTime().toISO8601(true) << "  " << stage
                << "  No progress for 60 seconds  " << path.replaceCharacters("\r\n", "  ") << "\n";
    };
    if (indexer) check(indexer->issues, "Indexing", indexer->progress().paused);
    if (smart) check(smart->issues, "Metadata", smart->progress().paused);
    if (spectralAnalysis) check(spectralAnalysis->issues, "Spectra", false);
    if (log.isNotEmpty())
    {
        // Keep private paths out of the application log used in bug reports.
        juce::Thread::launch([log]
        {
            static std::mutex writer;
            const std::lock_guard lock(writer);
            auto file = diagnostics::defaultLogFile().getSiblingFile("scan-stalls.log");
            file.getParentDirectory().createDirectory();
            diagnostics::rotateIfNeeded(file);
            file.appendText(log, false, false, "\n");
        });
    }
    const bool warning = !stalledFiles.isEmpty();
    const bool visible = failures > 0 || warning;
    if (visible)
    {
        issuesButton.setButtonText(warning ? "No progress" : "Issues (" + juce::String(failures) + ")");
        issuesButton.setColour(juce::TextButton::textColourOffId, theme::accent);
        issuesButton.setTooltip(warning ? "Possible decoder stall. No progress for 60 seconds.\n"
            + stalledFiles.joinIntoString("\n") : "Review failed files and retry by stage");
    }
    if (issuesButton.isVisible() != visible)
    {
        issuesButton.setVisible(visible);
        resized();
    }
}

void MainComponent::showScanIssues()
{
    if (embeddedUi || !indexer || !smart) return;
    if (issuesDialog) { issuesDialog->toFront(true); return; }
    ScanIssuesPanel::Groups groups;
    groups[0] = indexer->issues.list();
    groups[1] = smart->issues.list();
    if (spectralAnalysis) groups[2] = spectralAnalysis->issues.list();
    juce::DialogWindow::LaunchOptions options;
    options.content.setOwned(new ScanIssuesPanel(std::move(groups), stalledFiles,
        fullScanRunning() || jobs.busySnapshot().anyBusy,
        [safe = juce::Component::SafePointer<MainComponent>(this)](int stage)
        {
            if (safe) safe->retryScanIssues(stage);
        }));
    options.dialogTitle = "Scan issues";
    options.dialogBackgroundColour = theme::background;
    options.escapeKeyTriggersCloseButton = true;
    options.useNativeTitleBar = false;
    options.resizable = true;
    options.componentToCentreAround = this;
    issuesDialog = options.launchAsync();
    if (issuesDialog)
    {
        issuesDialog->setLookAndFeel(&look);
        issuesDialog->setResizeLimits(720, 300, 1800, 1200);
    }
}

void MainComponent::retryScanIssues(int stage)
{
    if (embeddedUi || !indexer || !smart || fullScanRunning() || jobs.busySnapshot().anyBusy) return;
    if (stage == -1)
    {
        indexer->issues.clear();
        smart->issues.clear();
        if (spectralAnalysis) spectralAnalysis->issues.clear();
        pollScanIssues();
        return;
    }
    bool started = false;
    if (stage == 0)
    {
        started = indexer->retryFailed();
        if (started) retryingIndex = wasRunning = true;
    }
    else if (stage == 1)
    {
        started = smart->retryFailed();
        if (started) { smartWasRunning = true; autoMetadataStarted = false; }
    }
    else if (stage == 2 && spectralAnalysis)
    {
        configureSpectralAnalysis();
        started = spectralAnalysis->retryFailed();
        spectralStatusMs = 0;
    }
    status.setText(started ? "Retrying failed files..." : "Could not start retry", juce::dontSendNotification);
}
} // namespace sonicator
