#include "JobCoordinator.h"

namespace sonicator {

void JobCoordinator::registerJob(JobEntry entry)
{
    if (auto* existing = find(entry.id))
    {
        *existing = std::move(entry);
        return;
    }
    jobs.push_back(std::move(entry));
}

void JobCoordinator::clearJobs()
{
    jobs.clear();
}

const JobEntry* JobCoordinator::find(JobId id) const
{
    for (const auto& entry : jobs)
        if (entry.id == id) return &entry;
    return nullptr;
}

JobEntry* JobCoordinator::find(JobId id)
{
    for (auto& entry : jobs)
        if (entry.id == id) return &entry;
    return nullptr;
}

bool JobCoordinator::isRunning(JobId id) const
{
    const auto* entry = find(id);
    return entry != nullptr && entry->isRunning && entry->isRunning();
}

bool JobCoordinator::isPaused(JobId id) const
{
    const auto* entry = find(id);
    return entry != nullptr && entry->isPaused && entry->isPaused();
}

bool JobCoordinator::analysisBlocks(bool pauseIsEnough) const
{
    return blockingAnalysisJob(pauseIsEnough).has_value();
}

std::optional<JobId> JobCoordinator::blockingAnalysisJob(bool pauseIsEnough) const
{
    const auto blocks = [this, pauseIsEnough](JobId id)
    {
        const auto* entry = find(id);
        if (entry == nullptr || ! entry->blocksCatalogWrites || ! entry->isRunning)
            return false;
        const bool running = entry->isRunning();
        const bool paused = entry->isPaused ? entry->isPaused() : false;
        return running && ! (pauseIsEnough && paused);
    };
    if (blocks(JobId::Indexing)) return JobId::Indexing;
    if (blocks(JobId::SmartAnalysis)) return JobId::SmartAnalysis;
    for (const auto& entry : jobs)
    {
        if (entry.id == JobId::Indexing || entry.id == JobId::SmartAnalysis) continue;
        if (! entry.blocksCatalogWrites || ! entry.isRunning) continue;
        const bool running = entry.isRunning();
        const bool paused = entry.isPaused ? entry.isPaused() : false;
        if (running && ! (pauseIsEnough && paused)) return entry.id;
    }
    return std::nullopt;
}

bool JobCoordinator::normalizeJobIdle() const
{
    for (const auto& entry : jobs)
    {
        if (entry.blocksNormalize && entry.isRunning && entry.isRunning())
            return false;
    }
    return true;
}

BusySnapshot JobCoordinator::busySnapshot() const
{
    BusySnapshot snap;
    for (const auto& entry : jobs)
    {
        const bool running = entry.isRunning ? entry.isRunning() : false;
        if (! running) continue;
        const bool paused = entry.isPaused ? entry.isPaused() : false;
        if (entry.countsAsBusy) snap.anyBusy = true;
        if (entry.cancellableFromBar) snap.anyCancellable = true;
        if (entry.pausableFromBar) snap.anyPausable = true;
        if (entry.id == JobId::Indexing)
        {
            snap.indexingRunning = true;
            if (paused) snap.analysisPaused = true;
        }
        else if (entry.id == JobId::SmartAnalysis)
        {
            snap.smartRunning = true;
            if (! snap.indexingRunning && paused) snap.analysisPaused = true;
        }
        else if (entry.id == JobId::Split)
        {
            snap.splitRunning = true;
        }
        else if (entry.id == JobId::Batch)
        {
            snap.batchRunning = true;
        }
        else if (entry.id == JobId::FolderGenre)
        {
            snap.folderGenreRunning = true;
        }
    }
    if (snap.splitRunning) snap.anyPausable = false;
    if (snap.batchRunning || snap.folderGenreRunning) snap.anyCancellable = false;
    return snap;
}

void JobCoordinator::pauseAnalysis(JobId id)
{
    if (auto* entry = find(id))
        if (entry->setPaused) entry->setPaused(true);
}

void JobCoordinator::cancelJob(JobId id)
{
    if (auto* entry = find(id))
        if (entry->cancel) entry->cancel();
}

void JobCoordinator::cancelAllCancellable()
{
    for (auto& entry : jobs)
        if (entry.cancellableFromBar && entry.isRunning && entry.isRunning() && entry.cancel)
            entry.cancel();
}

bool JobCoordinator::startPipeline(std::vector<PipelineStep> steps,
                                   std::function<void(bool cancelled)> onComplete)
{
    if (pipelineActive || steps.empty()) return false;
    pipelineCancelRequested = false;
    if (! steps[0].start || ! steps[0].start())
    {
        if (steps[0].onSkipped) steps[0].onSkipped();
        return false;
    }
    pipelineSteps = std::move(steps);
    pipelineOnComplete = std::move(onComplete);
    pipelineIndex = 0;
    pipelineActive = true;
    return true;
}

void JobCoordinator::pollPipeline()
{
    if (! pipelineActive || pipelineIndex >= pipelineSteps.size()) return;
    const auto& current = pipelineSteps[pipelineIndex];
    if (current.isRunning && current.isRunning()) return;
    if (pipelineCancelRequested || (current.wasCancelled && current.wasCancelled()))
    {
        finishPipeline(true);
        return;
    }
    while (++pipelineIndex < pipelineSteps.size())
    {
        auto& next = pipelineSteps[pipelineIndex];
        if (next.start && next.start())
            return;
        if (next.onSkipped) next.onSkipped();
    }
    finishPipeline(false);
}

bool JobCoordinator::pipelineRunning() const
{
    return pipelineActive;
}

void JobCoordinator::cancelPipeline()
{
    if (! pipelineActive) return;
    pipelineCancelRequested = true;
}

void JobCoordinator::finishPipeline(bool cancelled)
{
    auto cb = std::move(pipelineOnComplete);
    pipelineSteps.clear();
    pipelineIndex = 0;
    pipelineActive = false;
    pipelineCancelRequested = false;
    if (cb) cb(cancelled);
}

} // namespace sonicator
