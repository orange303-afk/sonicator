#include "IndexingService.h"
#include "core/audio/StereoPair.h"
#include "core/disc/DiscContentIndexer.h"
#include "core/smart/AssetAnalyzer.h"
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
bool IndexingService::startSubtree(const juce::String& folder, bool force)
{
    if (folder.isEmpty()) return false;
    juce::StringArray roots;
    roots.add(folder);
    return startFolders(roots, force);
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
                                bool registerNewRoots)
{
    if (isThreadRunning()) return false;
    waitForThreadToExit(-1);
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
IndexingProgress IndexingService::progress() const { std::lock_guard lock(stateMutex); return state; }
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
    const int workerCount = juce::jlimit(1, scanWorkers,
        (int) juce::jmax(1u, std::thread::hardware_concurrency()));
    { std::lock_guard lock(stateMutex); state.workers = workerCount; }
    std::deque<AnalysisOutcome> completed;
    std::atomic<size_t> nextIndex { 0 };
    // Reserve every slot before launching so early exits cannot signal premature completion.
    std::atomic<int> runningWorkers { workerCount };
    // Set when the writer cannot continue (a catalog write threw). Unlike Cancel it drops every
    // unqueued result but must still release the workers: they are joined before the rethrow.
    std::atomic<bool> abort { false };
    bool allWorkersDone = false; // guarded by pipelineMutex
    // Bounded, so a fast analyzer cannot pile thousands of records up in memory.
    const size_t maxPending = (size_t) workerCount * 2 + 1;
    const auto stopRequested = [this, &abort] { return cancelled.load() || abort.load(); };

    const auto workerCheckpoint = [this, &stopRequested]
    {
        std::unique_lock lock(pauseMutex);
        pauseCondition.wait(lock, [&] { return !paused || stopRequested(); });
        return stopRequested();
    };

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

    auto body = [this, &pending, &completed, &nextIndex, &runningWorkers, &allWorkersDone,
                 maxPending, &stopRequested, &workerCheckpoint]
    {
        WorkerDone done { runningWorkers, allWorkersDone, pipelineMutex, pipelineChanged };
        for (;;)
        {
            if (stopRequested()) break;
            const size_t index = nextIndex.fetch_add(1);
            if (index >= pending.size()) break;
            if (workerCheckpoint()) break; // pause and cancel are honoured between files
            const auto& entry = pending[index];
            { std::lock_guard lock(stateMutex); state.current = entry.file.getFileName(); }
            SampleRecord result;
            try
            {
                ScanIssues::Watch watch(issues, entry.file.getFullPathName());
                const auto check = [&] { watch.beat(); return workerCheckpoint(); };
                result = FileScanner::isMetadataOnlyFormat(entry.file)
                    ? analyzeMetadataAsset(entry.file, check)
                    : BasicAnalyzer().analyzeAndHash(entry.file, check);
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
    for (int i = 0; i < workerCount; ++i)
    {
        auto worker = std::make_unique<AnalysisWorker>(body);
        if (worker->start())
        {
            workers.push_back(std::move(worker));
        }
        else
        {
            // A thread the OS refused to start must not leave the writer waiting forever.
            std::lock_guard lock(pipelineMutex);
            if (--runningWorkers == 0) allWorkersDone = true;
            pipelineChanged.notify_one();
        }
    }

    if (workers.empty()) throw std::runtime_error("Cannot start analysis workers");
    // The service thread is the only writer, so SQLite sees one connection and one order.
    try
    {
        for (;;)
        {
            AnalysisOutcome outcome;
            {
                std::unique_lock lock(pipelineMutex);
                pipelineChanged.wait(lock, [&]
                    { return ! completed.empty() || allWorkersDone || stopRequested(); });
                if (completed.empty())
                {
                    if (allWorkersDone || stopRequested()) break;
                    continue;
                }
                outcome = std::move(completed.front());
                completed.pop_front();
            }
            pipelineSpace.notify_one();
            if (stopRequested()) break;
            repo.upsert(outcome.result);
            if (outcome.result.error.isNotEmpty() || !isDiscContentFormat(outcome.entry.file))
                issues.record(outcome.entry.file.getFullPathName(), outcome.result.error);
            if (affected && outcome.result.fileHash.isNotEmpty()) affected->insert(outcome.result.fileHash);
            const bool duplicate = outcome.result.fileHash.isNotEmpty()
                && repo.countHash(outcome.result.fileHash) > 1;
            std::lock_guard lock(stateMutex);
            ++state.processed;
            if (outcome.result.error.isEmpty()) ++state.analyzed; else ++state.failed;
            if (duplicate) ++state.duplicates;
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
    scanWorkers = workerLimit.load();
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
        std::vector<AudioFileInfo> files;
        std::vector<juce::File> discImages;
        std::unordered_set<std::string> foundPaths;
        const auto ignored = repo.ignoredPaths();
        const auto shouldSkip = [ignored](const juce::File& f)
        { return isPathIgnored(f.getFullPathName(), ignored); };
        size_t visitedBeforeRoot = 0;
        // A retry is an exact file list. Never discover siblings, add roots or
        // run missing-file reconciliation against this partial discovery set.
        int unavailable = 0;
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
                files.push_back({file, file.getSize(), file.getLastModificationTime().toMilliseconds()});
                if (isDiscContentCandidate(file)) discImages.push_back(file);
            }
        }
        for (const auto& folder : folders)
        {
            if (checkpoint()) break;
            auto found = FileScanner::scanDirectory(juce::File(folder), [this] { return checkpoint(); },
                shouldSkip, [&](const juce::File& current, size_t visited, size_t foundInRoot)
                {
                    std::lock_guard lock(stateMutex);
                    state.current = current.getFullPathName();
                    state.foldersVisited = visitedBeforeRoot + visited;
                    state.filesFound = files.size() + foundInRoot;
                });
            {
                std::lock_guard lock(stateMutex);
                visitedBeforeRoot = state.foldersVisited;
            }
            if (registerRoots) repo.addRoot(folder);
            for (auto& f : found)
                if (foundPaths.insert(f.file.getFullPathName().toStdString()).second)
                {
                    if (isDiscContentCandidate(f.file)) discImages.push_back(f.file);
                    files.push_back(std::move(f));
                }
        }
        {
            std::lock_guard lock(stateMutex);
            state.total = (int)files.size() + unavailable;
            state.processed = state.failed = unavailable;
            if (!cancelled) state.filesFound = files.size();
            state.clock.nextPhase();
            state.stage = IndexingStage::Checking;
            state.message = "Checking catalog";
            state.current.clear();
        }
        // A cancelled or interrupted writer may have committed samples but not the
        // derived tables. Repair those globally once, even on an unchanged retry.
        const bool recovering = repo.scanMaintenancePending();
        bool dirty = recovering, wroteRows = false;
        bool rebuild = registerRoots || recovering || !discImages.empty();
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
        constexpr size_t batchSize = 512;
        for (size_t start = 0; start < files.size() && !checkpoint(); start += batchSize)
        {
            const size_t end = std::min(start + batchSize, files.size());
            std::vector<juce::String> paths;
            paths.reserve(end - start);
            for (size_t i = start; i < end; ++i) paths.push_back(files[i].file.getFullPathName());
            const auto stamps = repo.indexStamps(paths);
            int skipped = 0, added = 0, changed = 0;
            for (size_t i = start; i < end; ++i)
            {
                const auto& entry = files[i];
                const auto& prior = stamps[i - start];
                if (!prior) ++added;
                else if (prior->size != entry.fileSize || prior->modified != entry.dateModified) ++changed;
                if (prior && (scanMode == ScanMode::NewOnly
                    || (!forceAnalysis && !prior->failed && !prior->missing
                        && prior->size == entry.fileSize && prior->modified == entry.dateModified
                        && (prior->version == basicFeaturesVersion || prior->version == metadataOnlyVersion))))
                {
                    ++skipped;
                    continue;
                }
                if (!rebuild) trackChange(entry.file, prior ? prior->hash : juce::String());
                pending.push_back(entry);
            }
            std::lock_guard lock(stateMutex);
            state.current = files[end - 1].file.getFileName();
            state.checked = end;
            state.newFiles += added;
            state.changedFiles += changed;
            state.processed += skipped;
            state.skipped += skipped;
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
            // Finish derived groups for committed rows on this worker. A cancellation
            // during discovery has no writes and needs no maintenance.
            repo.refreshDuplicates();
            // Keep the durable repair flag for the next scan (including disc pruning).
        }
        std::lock_guard lock(stateMutex);
        if (cancelled) state.message = "Cancelled; completed results were saved";
        else if (scanMode == ScanMode::NewOnly) state.message = "New-file scan complete";
        else if (files.empty()) state.message = "Scan complete. No supported audio files found.";
        else state.message = "Scan complete";
    }
    catch (const std::exception& e)
    {
        std::lock_guard lock(stateMutex); state.fatalError = true; state.message = juce::String::fromUTF8(e.what()); state.finalizing = false;
    }
    std::lock_guard lock(stateMutex);
    state.clock.pause(true);
    state.running = false; state.paused = false; state.cancelled = cancelled;
}
}
