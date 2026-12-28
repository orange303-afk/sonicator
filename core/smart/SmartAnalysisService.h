#pragma once
#include "core/jobs/ScanIssues.h"
#include "core/jobs/ProgressClock.h"
#include "core/database/SampleRepository.h"
#include "core/scanner/FileScanner.h"
#include <juce_events/juce_events.h>
#include <atomic>
#include <condition_variable>
#include <deque>
#include "core/ucs/UcsInference.h"
#include <set>
namespace sonicator {
class AnalysisHandoff;
enum class SmartStage { Idle, Scanning, Verifying, Extracting, Publishing, Complete, Cancelled, Failed };

struct SmartProgress
{
    bool running = false, paused = false, cancelled = false;
    SmartStage stage = SmartStage::Idle;
    int total = 0, processed = 0, failed = 0, stale = 0, verified = 0, reused = 0;
    int activeWorkers = 0;
    ProgressClock clock;
    int verificationTotal = 0, verificationFailed = 0, phaseBaseline = 0;
    juce::String current, message, lastError;
};

// Result of one read-only metadata pass. Every extractor records that it ran, including when it
// found nothing, so a later version bump re-runs it instead of keeping an empty result forever.
struct SmartCollection
{
    std::vector<SmartCandidate> candidates;
    std::vector<SmartExtraction> extractions;
    juce::String error;
    // Sound Design: what the file name and folder say about the UCS category. Computed for every
    // collection, applied only while the module is on.
    ucs::Suggestion category;
    // Cached schema-2 feature vector from the single bounded decode, stored in sample_vectors when
    // publishing so AutoTag and Find Similar reuse it without decoding the file again.
    std::optional<MlFeedbackRepository::SampleVector> sampleVector;
};

// Sound Design: true when a confident, non-musical category makes an automatically guessed musical
// Type noise (a door slam classified as Lead). Explicit container metadata and a person's override
// are never dismissed, and a MUSICAL category keeps its Type. Pure; the service and tests share it.
bool categoryDismissesType(const ucs::Suggestion& category, const juce::String& typeSource);
// Background metadata extraction. It never touches measured Phase 1 features and never runs on
// the audio thread. Cancelling keeps every completed sample and the last completed generation.
class SmartAnalysisService final : private juce::Thread
{
public:
    ScanIssues issues;
    bool retryFailed();
    explicit SmartAnalysisService(SampleRepository& r, int workers = 2)
        : Thread("Smart analysis"), repo(r), workerLimit(juce::jlimit(1, 8, workers)) {}
    void setWorkerLimit(int n)
    {
        { std::lock_guard lock(pauseMutex); workerLimit = juce::jlimit(1, 8, n); }
        pauseCondition.notify_all();
    }
    ~SmartAnalysisService() override;
    // Incremental pass: missing/stale/old-version results first, then fingerprint verification
    // of completed results so a changed, added or deleted sidecar is discovered at run start.
    bool start(std::shared_ptr<AnalysisHandoff> audio = {});
    // Bounded queue of explicit samples, e.g. after an override or from the inspector.
    bool startSelected(const std::vector<int64_t>& sampleIds);
    enum class FolderPolicy { Reanalyze, Resume };
    // Resume reuses completed metadata with current versions and unchanged inputs. The explicit
    // folder metadata command still re-analyzes every sample below the folder.
    bool startFolder(const juce::String& folder, FolderPolicy policy = FolderPolicy::Reanalyze,
                     std::shared_ptr<AnalysisHandoff> audio = {});
    // Queues one sample without blocking the message thread. Starts a selected job when idle.
    bool requestSample(int64_t sampleId);
    void cancel();
    void setPaused(bool);
    SmartProgress progress() const;
    bool waitUntilFinished(int timeoutMs) { return waitForThreadToExit(timeoutMs); }
    // Sound Design: while on, a completed analysis writes the category the path implies and may
    // drop a musical Type the name only guessed at. Off leaves both untouched.
    void setCategoryInference(bool enabled) { categoryInference = enabled; }
    bool categoryInferenceEnabled() const { return categoryInference; }
    // Synchronous; worker and tests only. UI code must use requestSample() so file I/O and
    // parsing never run on the message thread.
    bool refreshSample(int64_t sampleId);
    static SmartCollection collect(const SampleRecord&, CancelCheck = {}, AnalysisHandoff* = nullptr);
    static std::vector<SmartCandidate> collectCandidates(const SampleRecord&, juce::String* error = nullptr);
    static std::vector<SmartInput> currentInputs(const SampleRecord&);
    static bool inputsDiffer(const std::vector<SmartInput>& stored, const std::vector<SmartInput>& current);
private:
    enum class Mode { Incremental, Selected, Folder, Retry };
    bool beginFolder(const juce::String&, FolderPolicy, Mode, std::shared_ptr<AnalysisHandoff> = {});
    std::shared_ptr<AnalysisHandoff> smartAudio;
    SampleRepository& repo;
    std::atomic<int> workerLimit;
    struct PendingSample;
    bool publishSample(PendingSample&, const juce::String& catalogPath);
    juce::String folderScope;
    FolderPolicy folderPolicy = FolderPolicy::Reanalyze;
    mutable std::mutex stateMutex;
    SmartProgress state;
    std::atomic<bool> cancelled { false };
    std::atomic<bool> categoryInference { false };
    std::mutex pauseMutex;
    std::condition_variable pauseCondition;
    bool paused = false;
    std::atomic<int> activeWorkers { 0 };
    std::mutex queueMutex;
    std::deque<int64_t> queue;
    std::set<int64_t> queued;
    Mode mode = Mode::Incremental;
    bool checkpoint();
    bool takeQueued(int64_t& sampleId);
    void run() override;
    bool processSample(int64_t sampleId, const juce::String& catalogPath);
    void verifySample(int64_t sampleId);
    bool canReuseFolderResult(const SmartMetadataRepository::InputCheck&);
    void setStage(SmartStage stage, const juce::String& message);
};
} // namespace sonicator
