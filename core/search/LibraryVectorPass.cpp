#include "LibraryVectorPass.h"
#include "SimilaritySearch.h"
#include "core/dsp/FeatureExtractorV2.h"
#include <cmath>
#include <set>
#include <vector>

namespace sonicator::search {
namespace {
// Writing in small transactions keeps a 300k-file pass from paying a commit per file.
constexpr size_t storeBatch = 16;
constexpr int progressEvery = 32;
}

LibraryVectorPass::LibraryVectorPass(SampleRepository& repository)
    : Thread("Describe library"), repo(repository)
{
}

LibraryVectorPass::~LibraryVectorPass()
{
    cancel();
    stopThread(-1);
}

void LibraryVectorPass::start()
{
    if (running.load()) return;
    {
        std::lock_guard lock(stateMutex);
        state = {};
        state.running = true;
    }
    cancelled = false;
    running = true;
    startThread();
}

void LibraryVectorPass::cancel()
{
    cancelled = true;
}

bool LibraryVectorPass::waitUntilFinished(int milliseconds)
{
    return waitForThreadToExit(milliseconds);
}

LibraryVectorProgress LibraryVectorPass::progress() const
{
    std::lock_guard lock(stateMutex);
    return state;
}

void LibraryVectorPass::setProgress(const LibraryVectorProgress& value)
{
    std::lock_guard lock(stateMutex);
    state = value;
}

void LibraryVectorPass::run()
{
    const auto version = FeatureExtractorV2::version();
    LibraryVectorProgress progress;
    progress.running = true;
    progress.total = repo.countSearchableSamples();
    setProgress(progress);

    // One ordered list rather than a query per batch: the pass reads the catalog once, and a file
    // that cannot be decoded cannot stall the queue.
    const auto queue = repo.sampleIdsToDescribe(version, {}, {});
    progress.processed = juce::jmax(0, progress.total - (int) queue.size());
    setProgress(progress);
    if (queue.empty())
    {
        progress.running = false;
        progress.complete = true;
        setProgress(progress);
        running = false;
        return;
    }

    const auto startedMs = juce::Time::getMillisecondCounter();
    const auto startedProcessed = progress.processed;
    std::vector<SearchVector> pending;
    auto flush = [&]
    {
        if (pending.empty()) return;
        repo.storeSampleVectors(pending);
        pending.clear();
    };
    const auto isCancelled = [this] { return cancelled.load(); };

    for (size_t position = 0; position < queue.size(); ++position)
    {
        if (isCancelled())
        {
            flush();
            progress.running = false;
            progress.cancelled = true;
            setProgress(progress);
            running = false;
            return;
        }

        SearchVector vector;
        const auto error = SimilarityService::describeSample(repo, queue[position], vector,
                                                             isCancelled);
        if (isCancelled()) { flush(); break; }
        if (error.isNotEmpty())
        {
            ++progress.failed;
            continue;
        }
        pending.push_back(std::move(vector));
        ++progress.processed;
        if (pending.size() >= storeBatch) flush();

        if ((position + 1) % progressEvery == 0)
        {
            const auto elapsedMs = (double) (juce::Time::getMillisecondCounter() - startedMs);
            const auto done = juce::jmax(1, progress.processed - startedProcessed);
            if (elapsedMs > 0.0) progress.filesPerSecond = done * 1000.0 / elapsedMs;
            const auto remaining = juce::jmax(0, progress.total - progress.processed);
            progress.etaSeconds = progress.filesPerSecond > 0.0
                ? (int) std::ceil(remaining / progress.filesPerSecond) : 0;
            setProgress(progress);
        }
    }
    flush();

    progress.running = false;
    progress.cancelled = cancelled.load();
    progress.complete = ! progress.cancelled;
    setProgress(progress);
    running = false;
}

} // namespace sonicator::search
