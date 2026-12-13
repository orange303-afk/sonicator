#pragma once
#include <juce_core/juce_core.h>
#include <functional>
#include <optional>
#include <vector>

namespace sonicator {

enum class JobId
{
    Indexing,
    SmartAnalysis,
    Tagging,
    AutoTag,
    Split,
    Extract,
    Normalize,
    Batch,
    BatchPreview,
    FolderGenre,
    LibraryVectors,
    CreatedDates,
    SearchIndex,
    SymlinkFlags,
    SpectralAnalysis
};

struct JobEntry
{
    JobId id = JobId::Indexing;
    juce::String name;
    std::function<bool()> isRunning;
    std::function<bool()> isPaused;
    std::function<bool()> isCancelled;
    std::function<void(bool)> setPaused;
    std::function<void()> cancel;
    bool blocksCatalogWrites = false;
    bool blocksNormalize = false;
    bool countsAsBusy = true;
    bool cancellableFromBar = true;
    bool pausableFromBar = false;
};

struct BusySnapshot
{
    bool anyBusy = false;
    bool anyCancellable = false;
    bool anyPausable = false;
    bool analysisPaused = false;
    bool indexingRunning = false;
    bool smartRunning = false;
    bool splitRunning = false;
    bool batchRunning = false;
    bool folderGenreRunning = false;
};

struct PipelineStep
{
    juce::String name;
    std::function<bool()> start;
    std::function<bool()> isRunning;
    std::function<bool()> wasCancelled;
    std::function<void()> onSkipped;
};

class JobCoordinator
{
public:
    void registerJob(JobEntry entry);
    void clearJobs();

    bool isRunning(JobId id) const;
    bool isPaused(JobId id) const;

    bool analysisBlocks(bool pauseIsEnough) const;
    std::optional<JobId> blockingAnalysisJob(bool pauseIsEnough) const;
    bool normalizeJobIdle() const;
    BusySnapshot busySnapshot() const;

    void pauseAnalysis(JobId id);
    void cancelJob(JobId id);
    void cancelAllCancellable();

    bool startPipeline(std::vector<PipelineStep> steps,
                       std::function<void(bool cancelled)> onComplete = {});
    void pollPipeline();
    bool pipelineRunning() const;
    void cancelPipeline();

private:
    const JobEntry* find(JobId id) const;
    JobEntry* find(JobId id);
    void finishPipeline(bool cancelled);

    std::vector<JobEntry> jobs;
    std::vector<PipelineStep> pipelineSteps;
    std::function<void(bool cancelled)> pipelineOnComplete;
    size_t pipelineIndex = 0;
    bool pipelineActive = false;
    bool pipelineCancelRequested = false;
};

} // namespace sonicator
