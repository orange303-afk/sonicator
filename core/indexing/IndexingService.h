#pragma once
#include "core/jobs/AnalysisWorkers.h"
#include "core/jobs/ScanIssues.h"
#include "core/jobs/ProgressClock.h"
#include "core/database/SampleRepository.h"
#include "core/dsp/BasicAnalyzer.h"
#include "core/scanner/FileScanner.h"
#include <juce_events/juce_events.h>
#include <atomic>
#include <condition_variable>
#include <set>
#include <unordered_set>
#include <vector>
namespace sonicator {
enum class IndexingStage { Discovering, Checking, Analyzing, Finalizing };

struct IndexingProgress
{
    bool running = false, paused = false, cancelled = false, finalizing = false, fatalError = false;
    IndexingStage stage = IndexingStage::Discovering;
    size_t foldersVisited = 0, filesFound = 0, checked = 0;
    int published = 0; // new paths committed during discovery
    int total = 0, processed = 0, analyzed = 0, skipped = 0, failed = 0, duplicates = 0;
    int discImages = 0, discSkipped = 0, discFailed = 0, discEntries = 0;
    int workers = 0; // analysis threads used by the current (or last) scan
    int activeWorkers = 0;
    ProgressClock clock;
    int newFiles = 0, changedFiles = 0; // detected at precheck, including pending files
    juce::String current, message, discMessage;
};
// Rows under the scanned roots that are not in the discovery set and not on disk. The filesystem
// probe runs only for candidates, so an unchanged scan stays allocation-and-index only.
std::vector<int64_t> findMissingIds(const std::vector<PathEntry>& rows,
                                    const std::unordered_set<std::string>& discoveredPaths,
                                    const juce::StringArray& roots,
                                    const std::vector<IgnoredPath>& ignored = {});
enum class ScanMode { Full, NewOnly, Retry };
class IndexingService final : private juce::Thread
{
public:
    ScanIssues issues;
    bool retryFailed();
    explicit IndexingService(SampleRepository& r) : Thread("Library indexing"), repo(r) {}
    ~IndexingService();
    void setWorkerLimit(int n)
    {
        { std::lock_guard lock(pauseMutex); workerLimit = analysisWorkerLimit(n); }
        pauseCondition.notify_all();
    }
    void prioritizeFolder(const juce::String& folder)
    {
        std::lock_guard lock(stateMutex);
        preferredFolder = folder;
    }
    bool start(const juce::StringArray& roots, bool force = false);
    // Discovers the registered folders but analyzes only paths that are not in the catalog yet.
    // Resume pending discoveries. Other known files (changed, failed or old) stay untouched.
    bool startNewOnly(const juce::StringArray& roots);
    // Scans one folder and its descendants without registering it as a new imported root. Missing
    // reconciliation is restricted to that subtree, so an unavailable folder elsewhere is not
    // mistaken for deleted files.
    bool startSubtree(const juce::String& folder, bool force = false, bool fullScan = false);
    // Discovers several folders in one run without registering them as roots. Used after Split to
    // index the new parts without a full library rescan.
    bool startFolders(const juce::StringArray& folders, bool force = false);
    // Same discovery, but analyzes only paths that are not in the catalog yet.
    bool startFoldersNewOnly(const juce::StringArray& folders);
    void prepareSmartAudio(bool enable) { prepareAudio = enable; }
    std::shared_ptr<AnalysisHandoff> takeSmartAudio();
    void cancel();
    void setPaused(bool);
    IndexingProgress progress() const;
    bool waitUntilFinished(int timeoutMs) { return waitForThreadToExit(timeoutMs); }
private:
    std::atomic<int> workerLimit { 4 };
    std::atomic<bool> prepareAudio { false };
    std::shared_ptr<AnalysisHandoff> smartAudio;
    SampleRepository& repo;
    juce::StringArray folders;
    bool forceAnalysis = false;
    bool registerRoots = true;
    ScanMode scanMode = ScanMode::Full;
    mutable std::mutex stateMutex;
    IndexingProgress state;
    juce::String preferredFolder;
    std::atomic<bool> cancelled { false };
    std::mutex pauseMutex;
    std::condition_variable pauseCondition;
    bool paused = false;
    std::atomic<int> activeWorkers { 0 };
    // The analysis pipeline: workers hand finished rows to the writer through these, and cancel()
    // wakes both sides. Only one scan runs at a time, so one set of conditions is enough.
    std::mutex pipelineMutex;
    std::condition_variable pipelineChanged;
    std::condition_variable pipelineSpace;
    bool beginScan(const juce::StringArray& roots, bool force, ScanMode mode, bool registerRoots, bool fullScan = false);
    bool checkpoint();
    // Analyses the prechecked entries in a bounded worker pool; every database write stays on
    // this (the service) thread.
    void analyzePending(const std::vector<AudioFileInfo>& pending, std::set<juce::String>* affected);
    void run() override;
};
}
