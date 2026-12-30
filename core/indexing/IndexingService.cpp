#include "core/ucs/EmbeddedUcs.h"
#include "IndexingService.h"
#include "core/dsp/AnalysisHandoff.h"
#include "core/jobs/AnalysisPermit.h"
#include "core/audio/StereoPair.h"
#include "core/disc/DiscContentIndexer.h"
#include "core/smart/AssetAnalyzer.h"
#include <chrono>
#include <deque>
#include <memory>
#include <thread>
#include <unordered_set>
namespace sonicator {
namespace {
struct AnalysisOutcome
{
    AudioFileInfo entry;
    SampleRecord result;
};
// One analysis thread. Decoding, DSP and hashing are independent per file; the writer below is
// the only thread that touches the catalog.
class AnalysisWorker final : private juce::Thread
{
public:
    explicit AnalysisWorker(std::function<void()> work)
        : Thread("Library analysis"), body(std::move(work)) {}
    bool start() { return startThread(Priority::low); } // below normal, so audio and UI stay responsive
    void join() { waitForThreadToExit(-1); }
private:
    void run() override { body(); }
    std::function<void()> body;
};
}
IndexingService::~IndexingService() { cancel(); waitForThreadToExit(-1); }
bool IndexingService::start(const juce::StringArray& roots, bool force)
{
    return beginScan(roots, force, ScanMode::Full, true);
}
bool IndexingService::startNewOnly(const juce::StringArray& roots)
{
    return beginScan(roots, false, ScanMode::NewOnly, true);
}
bool IndexingService::startSubtree(const juce::String& folder, bool force, bool fullScan)
{
    if (folder.isEmpty()) return false;
    juce::StringArray roots;
    roots.add(folder);
    return beginScan(roots, force, ScanMode::Full, false, fullScan);
}
bool IndexingService::startFolders(const juce::StringArray& roots, bool force)
{
    return beginScan(roots, force, ScanMode::Full, false);
}
bool IndexingService::startFoldersNewOnly(const juce::StringArray& roots)
{
    return beginScan(roots, false, ScanMode::NewOnly, false);
}
bool IndexingService::retryFailed()
{
    return issues.count() > 0 && beginScan({}, true, ScanMode::Retry, false);
}

bool IndexingService::beginScan(const juce::StringArray& roots, bool force, ScanMode mode,
                                bool registerNewRoots, bool fullScan)
{
    if (isThreadRunning()) return false;
    waitForThreadToExit(-1);
    {
        std::lock_guard lock(stateMutex);
        smartAudio.reset();
        if (fullScan || (prepareAudio && mode != ScanMode::Retry))
        {
            try { smartAudio = std::make_shared<AnalysisHandoff>(); }
            catch (const std::bad_alloc&) {} // Reopening the source is always available.
        }
    }
    folders = roots; forceAnalysis = force; scanMode = mode; registerRoots = registerNewRoots;
    cancelled = false;
    { std::lock_guard lock(pauseMutex); paused = false; }
    { std::lock_guard lock(stateMutex); state = {}; state.clock.start(); state.running = true; state.message = "Discovering audio files..."; }
    if (! startThread())
    {
        std::lock_guard lock(stateMutex); state.clock.pause(true); state.running = false; state.message = "Cannot start indexing thread"; return false;
    }
    return true;
}
std::shared_ptr<AnalysisHandoff> IndexingService::takeSmartAudio()
{
    std::lock_guard lock(stateMutex);
    return state.running ? nullptr : std::move(smartAudio);
}
void IndexingService::cancel()
{
    cancelled = true;
    // The flags are atomics, but each waiter evaluates its predicate under one of these mutexes.
    // Passing through both after the store closes the check-then-wait window, so a Cancel that
    // lands at the wrong moment cannot be missed.
    { std::lock_guard lock(pauseMutex); }
    { std::lock_guard lock(pipelineMutex); }
    pauseCondition.notify_all();
    pipelineChanged.notify_all();
    pipelineSpace.notify_all();
}
void IndexingService::setPaused(bool value)
{
    { std::lock_guard lock(pauseMutex); paused = value; }
    {
        std::lock_guard lock(stateMutex);
        state.paused = value;
        if (state.running) state.clock.pause(value);
    }
    pauseCondition.notify_all();
}
IndexingProgress IndexingService::progress() const
{
    std::lock_guard lock(stateMutex);
    auto snapshot = state;
    snapshot.activeWorkers = activeWorkers.load();
    snapshot.workers = analysisWorkerLimit(workerLimit.load());
    return snapshot;
}
std::vector<int64_t> findMissingIds(const std::vector<PathEntry>& rows,
                                    const std::unordered_set<std::string>& discoveredPaths,
                                    const juce::StringArray& roots,
                                    const std::vector<IgnoredPath>& ignored)
{
    std::vector<int64_t> missing;
    for (const auto& row : rows)
    {
        if (row.missing || discoveredPaths.contains(row.path.toStdString())) continue;
        if (row.containerPath.isNotEmpty()) continue; // synthetic path, not a file on disk
        if (isPathIgnored(row.path, ignored)) continue;
        const juce::File file(row.path);
        bool inRoot = false;
        for (const auto& root : roots)
            if (file.isAChildOf(juce::File(root))) { inRoot = true; break; }
        if (!inRoot) continue;
        // Discovery can fail silently (offline volume, File Provider, I/O error), so an absent path is
        // only proof of deletion when the filesystem agrees. Candidates alone pay for the probe.
        if (! file.existsAsFile()) missing.push_back(row.id);
    }
    return missing;
}
bool IndexingService::checkpoint()
{
    std::unique_lock lock(pauseMutex);
    pauseCondition.wait(lock, [this] { return ! paused || cancelled.load(); });
    return cancelled;
}
void IndexingService::analyzePending(const std::vector<AudioFileInfo>& pending, std::set<juce::String>* affected)
{
    const int capacity = (int)std::min(pending.size(), (size_t)availableAnalysisWorkers());
    if (capacity == 0) return;

    std::deque<AnalysisOutcome> completed;
    // Keep file storage stable while workers hold references. Three of every
    // four claims may jump to the visible subtree. The fourth advances FIFO.
    std::mutex claimMutex;
    std::vector<bool> claimed(pending.size());
    size_t nextIndex = 0, preferredIndex = 0, claims = 0;
    juce::String lastFolder;
    auto claim = [&]() -> size_t
    {
        juce::String folder;
        { std::lock_guard lock(stateMutex); folder = preferredFolder; }
        std::lock_guard lock(claimMutex);
        while (nextIndex < pending.size() && claimed[nextIndex]) ++nextIndex;
        if (nextIndex == pending.size()) return nextIndex;
        if (lastFolder != folder)
        {
            lastFolder = folder;
            preferredIndex = nextIndex;
        }
        if (folder.isNotEmpty() && ++claims % 4 != 0)
        {
            preferredIndex = std::max(preferredIndex, nextIndex);
            // Bound work per claim even if a huge catalog has no matches.
            const auto end = std::min(pending.size(), preferredIndex + 512);
            const juce::File parent(folder);
            while (preferredIndex < end)
            {
                const auto j = preferredIndex++;
                if (!claimed[j] && pending[j].file.isAChildOf(parent))
                {
                    claimed[j] = true;
                    return j;
                }
            }
        }
        return nextIndex++;
    };
    std::atomic<int> runningWorkers { 0 };
    // Set when the writer cannot continue (a catalog write threw). Unlike Cancel it drops every
    // unqueued result but must still release the workers: they are joined before the rethrow.
    std::atomic<bool> abort { false };
    bool allWorkersDone = false; // guarded by pipelineMutex
    // Bounded, so a fast analyzer cannot pile thousands of records up in memory.
    const size_t maxPending = (size_t) capacity * 2 + 1;
    const auto stopRequested = [this, &abort] { return cancelled.load() || abort.load(); };

    struct WorkerDone
    {
        std::atomic<int>& running;
        bool& allDone;
        std::mutex& mutex;
        std::condition_variable& changed;
        // A scope guard: a throwing worker body still books its completion instead of leaving
        // the writer waiting for a thread that no longer exists.
        ~WorkerDone()
        {
            {
                std::lock_guard lock(mutex);
                if (--running == 0) allDone = true;
            }
            changed.notify_all();
        }
    };

    AnalysisPacing ramp;
    auto body = [this, &pending, &completed, &claim, &runningWorkers, &allWorkersDone, &ramp,
                 maxPending, &stopRequested]
    {
        WorkerDone done { runningWorkers, allWorkersDone, pipelineMutex, pipelineChanged };
        for (;;)
        {
            if (stopRequested()) break;
            AnalysisPermit permit(pauseMutex, pauseCondition, paused, workerLimit, activeWorkers, ramp);
            if (permit.shouldStop(stopRequested)) break;
            const size_t index = claim();
            if (index >= pending.size()) break;
            const auto& entry = pending[index];
            { std::lock_guard lock(stateMutex); state.current = entry.file.getFileName(); }
            SampleRecord result;
            try
            {
                ScanIssues::Watch watch(issues, entry.file.getFullPathName());
                const auto check = [&] { return permit.shouldStop(stopRequested, &watch); };
                // Short PCM files cost less to reopen than to retain and revalidate.
                const bool capture = smartAudio && (entry.fileSize >= 1024 * 1024
                    || !entry.file.hasFileExtension("wav;wave;aif;aiff"));
                result = FileScanner::isMetadataOnlyFormat(entry.file)
                    ? analyzeMetadataAsset(entry.file, check)
                    : BasicAnalyzer().analyzeAndHash(entry.file, check, capture ? smartAudio.get() : nullptr);
            }
            catch (const std::exception& e)
            {
                result.filePath = entry.file.getFullPathName();
                result.fileName = entry.file.getFileName();
                result.isLink = entry.file.isSymbolicLink();
                result.error = juce::String::fromUTF8(e.what());
                result.version = FileScanner::isMetadataOnlyFormat(entry.file)
                    ? metadataOnlyVersion : basicFeaturesVersion;
            }
            catch (...)
            {
                result.filePath = entry.file.getFullPathName();
                result.fileName = entry.file.getFileName();
                result.isLink = entry.file.isSymbolicLink();
                result.error = "Analysis failed";
                result.version = FileScanner::isMetadataOnlyFormat(entry.file)
                    ? metadataOnlyVersion : basicFeaturesVersion;
            }
            // Cancelled work keeps the previous row: the writer never sees this record.
            if (stopRequested()) break;
            {
                std::unique_lock lock(pipelineMutex);
                pipelineSpace.wait(lock, [&stopRequested, &completed, maxPending]
                    { return stopRequested() || completed.size() < maxPending; });
                if (stopRequested()) break;
                completed.push_back({ entry, std::move(result) });
            }
            pipelineChanged.notify_one();
        }
    };

    std::vector<std::unique_ptr<AnalysisWorker>> workers;
    workers.reserve((size_t)capacity);
    // Only the coordinator grows the pool. A lower live limit parks surplus
    // workers via AnalysisPermit, so returning to Unlimited can reuse them.
    const auto grow = [&]
    {
        const int requested = std::min(capacity, workerLimit.load());
        while ((int)workers.size() < requested && !stopRequested())
        {
            const int ordinal = (int)workers.size();
            auto worker = std::make_unique<AnalysisWorker>([&body, ordinal]
            {
                prepareAnalysisWorker(ordinal);
                body();
            });
            {
                std::lock_guard lock(pipelineMutex);
                if (allWorkersDone) break;
                ++runningWorkers;
            }
            if (!worker->start())
            {
                std::lock_guard lock(pipelineMutex);
                if (--runningWorkers == 0) allWorkersDone = true;
                break;
            }
            workers.push_back(std::move(worker));
        }
    };
    // The service thread owns the pool and all catalog writes.
    try
    {
        for (;;)
        {
            grow();
            if (workers.empty() && !stopRequested())
                throw std::runtime_error("Cannot start analysis workers");
            std::vector<SampleRecord> rows;
            std::vector<juce::File> sources;
            {
                std::unique_lock lock(pipelineMutex);
                pipelineChanged.wait(lock, [&]
                    { return !completed.empty() || allWorkersDone || stopRequested(); });
                if (stopRequested() || completed.empty()) break;
                // Coalesce a short burst without holding the database lock. Never
                // wait for a full batch on a slow disk or at the end of a scan.
                pipelineChanged.wait_for(lock, std::chrono::milliseconds(4), [&]
                    { return completed.size() >= maxPending || allWorkersDone || stopRequested(); });
                if (stopRequested()) break;
                rows.reserve(completed.size());
                sources.reserve(completed.size());
                while (!completed.empty())
                {
                    sources.push_back(std::move(completed.front().entry.file));
                    rows.push_back(std::move(completed.front().result));
                    completed.pop_front();
                }
            }
            pipelineSpace.notify_all();
            if (stopRequested()) break;
            const auto duplicates = repo.writeAnalysisBatch(rows);
            int failed = 0;
            for (size_t j = 0; j < rows.size(); ++j)
            {
                const auto& row = rows[j];
                if (row.error.isNotEmpty()) ++failed;
                if (row.error.isNotEmpty() || !isDiscContentFormat(sources[j]))
                    issues.record(sources[j].getFullPathName(), row.error);
                if (affected && row.fileHash.isNotEmpty()) affected->insert(row.fileHash);
            }
            std::lock_guard lock(stateMutex);
            state.processed += (int)rows.size();
            state.analyzed += (int)rows.size() - failed;
            state.failed += failed;
            state.duplicates += duplicates;
        }
    }
    catch (...)
    {
        // Abort the pipeline and join every worker before the exception reaches run(), so no
        // thread is left parked in the queue while the service unwinds.
        {
            std::lock_guard lock(pipelineMutex);
            abort = true;
        }
        setPaused(false);
        pipelineChanged.notify_all();
        pipelineSpace.notify_all();
        for (auto& worker : workers) worker->join();
        throw;
    }

    for (auto& worker : workers) worker->join();
}
void IndexingService::run()
{
    try
    {
        // The crash-recovery marker belongs to a single scan writer per catalog.
        juce::InterProcessLock writer("SonicatorScan-" + juce::String::toHexString(
            repo.catalogPath().toLowerCase().hashCode64()));
        if (!writer.enter(0)) throw std::runtime_error("Another scan is updating this catalog");
        struct ReleaseWriter
        {
            juce::InterProcessLock& held;
            ~ReleaseWriter() { held.exit(); }
        } release { writer };
        std::vector<juce::File> discImages;
        std::unordered_set<std::string> foundPaths;
        const auto ignored = repo.ignoredPaths();
        const auto shouldSkip = [&ignored](const juce::File& f)
        { return isPathIgnored(f.getFullPathName(), ignored); };
        size_t visitedBeforeRoot = 0;
        int unavailable = 0;
        // A cancelled or interrupted writer may have committed samples but not the
        // derived tables. Repair those globally once, even on an unchanged retry.
        const bool recovering = repo.scanMaintenancePending();
        bool dirty = recovering, wroteRows = false;
        bool rebuild = registerRoots || recovering;
        const auto markDirty = [&]
        {
            if (!dirty) repo.setScanMaintenancePending(true);
            dirty = true;
        };
        std::set<juce::String> affected;
        const auto trackChange = [&](const juce::File& file, const juce::String& oldHash)
        {
            // A stereo partner may become visible under another hash. Disc members
            // also have synthetic paths. Keep the complete rebuild for these cases.
            if (isDiscContentFormat(file) || parseStereoName(file.getFileName()).side != 0)
                rebuild = true;
            if (!rebuild && oldHash.isNotEmpty()) affected.insert(oldHash);
        };
        std::vector<AudioFileInfo> pending;
        // Only the current chunk and files requiring work retain File objects.
        // After the one-time embedded tag check, unchanged rescans leave rows untouched.
        std::vector<AudioFileInfo> chunk;
        size_t checked = 0;
        auto flush = [&]
        {
            if (chunk.empty() || checkpoint()) return;
            std::vector<juce::String> paths;
            paths.reserve(chunk.size());
            for (const auto& entry : chunk) paths.push_back(entry.file.getFullPathName());
            const auto stamps = repo.indexStamps(paths);
            std::vector<SampleRecord> discovered, backfill;
            int skipped = 0, added = 0, changed = 0;
            for (size_t j = 0; j < chunk.size(); ++j)
            {
                auto& entry = chunk[j];
                const auto& prior = stamps[j];
                if (!prior)
                {
                    ++added;
                    // Containers need a probe and may describe many synthetic rows.
                    if (scanMode != ScanMode::Retry && !FileScanner::isMetadataOnlyFormat(entry.file))
                    {
                        auto& row = discovered.emplace_back();
                        row.filePath = paths[j];
                        row.fileName = entry.file.getFileName();
                        row.format = entry.file.getFileExtension().trimCharactersAtStart(".").toUpperCase();
                        row.isLink = entry.file.isSymbolicLink();
                        row.fileSize = entry.fileSize;
                        row.dateModified = entry.dateModified;
                    }
                }
                else if (prior->size != entry.fileSize || prior->modified != entry.dateModified) ++changed;
                if (prior && prior->version != pendingAnalysisVersion && (scanMode == ScanMode::NewOnly
                    || (!forceAnalysis && !prior->failed && !prior->missing
                        && prior->size == entry.fileSize && prior->modified == entry.dateModified
                        && (prior->version == basicFeaturesVersion || prior->version == metadataOnlyVersion))))
                {
                    if (scanMode == ScanMode::Full && !prior->ucsChecked && prior->version == basicFeaturesVersion)
                    {
                        if (checkpoint()) return;
                        const auto tag = ucs::readEmbedded(entry.file);
                        if (tag && entry.file.getSize() == entry.fileSize
                            && entry.file.getLastModificationTime().toMilliseconds() == entry.dateModified)
                        {
                            auto& row = backfill.emplace_back();
                            row.filePath = paths[j];
                            row.fileSize = entry.fileSize;
                            row.dateModified = entry.dateModified;
                            row.embeddedUcs = tag;
                        }
                    }
                    ++skipped;
                    continue;
                }
                if (!rebuild) trackChange(entry.file, prior ? prior->hash : juce::String());
                pending.push_back(std::move(entry));
            }
            if (!discovered.empty() || !backfill.empty()) markDirty();
            repo.backfillEmbeddedUcs(backfill);
            const auto published = repo.publishDiscovered(discovered);
            checked += chunk.size();
            chunk.clear();
            std::lock_guard lock(stateMutex);
            state.checked = checked;
            state.published += published;
            state.newFiles += added;
            state.changedFiles += changed;
            state.processed += skipped;
            state.skipped += skipped;
        };
        auto accept = [&](AudioFileInfo entry)
        {
            if (!foundPaths.insert(entry.file.getFullPathName().toStdString()).second) return;
            if (isDiscContentCandidate(entry.file))
            {
                discImages.push_back(entry.file);
                rebuild = true;
            }
            chunk.push_back(std::move(entry));
            if (chunk.size() >= (checked == 0 ? 32u : 128u)) flush();
        };
        if (scanMode == ScanMode::Retry)
        {
            for (const auto& issue : issues.list())
            {
                if (checkpoint()) break;
                const juce::File file(issue.path);
                if (shouldSkip(file) || !file.existsAsFile() || !repo.findByPath(issue.path))
                {
                    issues.record(issue.path, "File missing, excluded or removed from the library");
                    ++unavailable;
                    continue;
                }
                accept({file, file.getSize(), file.getLastModificationTime().toMilliseconds()});
            }
        }
        for (const auto& folder : folders)
        {
            if (checkpoint()) break;
            bool registered = false;
            FileScanner::visitDirectory(juce::File(folder), [this] { return checkpoint(); },
                shouldSkip, [&](const juce::File& current, size_t visited, size_t)
                {
                    if (registerRoots && !registered) { repo.addRoot(folder); registered = true; }
                    std::lock_guard lock(stateMutex);
                    state.current = current.getFullPathName();
                    state.foldersVisited = visitedBeforeRoot + visited;
                    state.filesFound = foundPaths.size();
                }, accept);
            if (registerRoots && !registered) repo.addRoot(folder);
            flush();
            std::lock_guard lock(stateMutex);
            visitedBeforeRoot = state.foldersVisited;
        }
        flush();
        {
            std::lock_guard lock(stateMutex);
            state.total = (int)foundPaths.size() + unavailable;
            state.processed += unavailable;
            state.failed = unavailable;
            state.filesFound = foundPaths.size();
        }
        if (pending.size() > 1024) rebuild = true;
        {
            std::lock_guard lock(stateMutex);
            state.clock.nextPhase();
            state.stage = IndexingStage::Analyzing;
            state.message = scanMode == ScanMode::NewOnly ? "Analyzing new files" : "Analyzing";
            state.current.clear();
        }
        if (!cancelled && (!pending.empty() || !discImages.empty())) markDirty();
        if (!cancelled && !pending.empty())
        {
            analyzePending(pending, rebuild ? nullptr : &affected);
            std::lock_guard lock(stateMutex);
            wroteRows = state.analyzed > 0 || state.failed > unavailable;
        }
        {
            std::lock_guard lock(stateMutex);
            state.stage = IndexingStage::Finalizing;
            state.current.clear();
        }
        if (! cancelled && scanMode != ScanMode::NewOnly && ! discImages.empty())
        {
            { std::lock_guard lock(stateMutex); state.message = "Indexing disc contents"; }
            const auto summary = indexDiscContents(repo, discImages, [this] { return checkpoint(); },
                [this](int current, int total, const juce::String& name)
                {
                    std::lock_guard lock(stateMutex);
                    state.message = "Indexing disc contents " + juce::String(current) + "/"
                        + juce::String(total) + ": " + name;
                }, &issues);
            { std::lock_guard lock(stateMutex);
              wroteRows = wroteRows || summary.imagesIndexed > 0 || summary.entries > 0;
              state.discImages = summary.imagesIndexed;
              state.discSkipped = summary.imagesSkipped;
              state.discFailed = summary.imagesFailed;
              state.discEntries = summary.entries;
              if (summary.lastError.isNotEmpty()) state.discMessage = summary.lastError; }
        }
        if (! cancelled && scanMode == ScanMode::Full)
        {
            // Paths under a scanned root that discovery did not return are checked against the disk
            // before they are marked missing. No sort, no offset paging.
            { std::lock_guard lock(stateMutex); state.finalizing = true; state.message = "Checking for missing files"; }
            for (const auto& folder : folders)
            {
                juce::String after;
                while (!checkpoint())
                {
                    const auto rows = repo.pathsInFolderAfter(folder, after, 5000);
                    if (rows.empty()) break;
                    after = rows.back().path;
                    const auto missingIds = findMissingIds(rows, foundPaths, folders, ignored);
                    if (missingIds.empty()) continue;
                    markDirty();
                    if (missingIds.size() > 1024) rebuild = true;
                    for (auto id : missingIds)
                    {
                        if (rebuild) break;
                        if (const auto row = repo.findById(id))
                            trackChange(juce::File(row->filePath), row->fileHash);
                    }
                    repo.setMissing(missingIds);
                    wroteRows = true;
                }
                if (cancelled) break;
            }
            { std::lock_guard lock(stateMutex); state.finalizing = false; }
        }
        if (!cancelled && dirty)
        {
            { std::lock_guard lock(stateMutex); state.message = "Updating duplicate groups"; }
            if (rebuild || affected.size() > 2048)
            {
                if (scanMode != ScanMode::NewOnly || recovering) repo.pruneDiscContents();
                repo.refreshDuplicates([this] { return cancelled.load(); });
            }
            else if (!affected.empty())
            {
                juce::StringArray hashes;
                for (const auto& hash : affected) hashes.add(hash);
                repo.refreshDuplicateHashes(hashes);
            }
            if (!cancelled) repo.setScanMaintenancePending(false);
        }
        if (cancelled && wroteRows)
        {
            // Finish derived groups for committed rows on this worker. New pending rows
            // have no hash or stereo pairing until the first completed analysis.
            repo.refreshDuplicates();
            // Keep the durable repair flag for the next scan (including disc pruning).
        }
        std::lock_guard lock(stateMutex);
        if (cancelled) state.message = "Cancelled; completed results were saved";
        else if (scanMode == ScanMode::NewOnly) state.message = "New-file scan complete";
        else if (foundPaths.empty()) state.message = "Scan complete. No supported audio files found.";
        else state.message = "Scan complete";
    }
    catch (const std::exception& e)
    {
        std::lock_guard lock(stateMutex); state.fatalError = true; state.message = juce::String::fromUTF8(e.what()); state.finalizing = false;
    }
    std::lock_guard lock(stateMutex);
    state.clock.pause(true);
    if (cancelled || state.fatalError) smartAudio.reset();
    state.running = false; state.paused = false; state.cancelled = cancelled;
}
}
