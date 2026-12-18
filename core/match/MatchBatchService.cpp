#include "core/match/MatchBatchService.h"
#include "core/emu/EblReader.h"
#include "core/export/ExternalFileDrag.h"
#include <juce_cryptography/juce_cryptography.h>

namespace sonicator
{
namespace
{
constexpr size_t maxAutoCachedBatchCheck = 32;

juce::String computeBatchKey (const std::vector<MatchBatchItem>& items)
{
    juce::String material ("batch-v1");
    for (const auto& item : items)
    {
        if (item.kind == MatchBatchItem::Kind::transform)
        {
            material << "|T:" << item.key;
        }
        else
        {
            material << "|P:" << item.source.identity
                     << ":" << juce::String (item.sourceSize)
                     << ":" << juce::String (item.sourceModified);
        }
    }
    return juce::SHA256 (material.toRawUTF8(), (size_t) material.getNumBytesAsUTF8())
        .toHexString().substring (0, 40);
}
} // namespace

MatchBatchPlan planMatchBatch (
    const std::vector<SampleRecord>& records,
    const PluginMatchPreferences& preferences,
    const plugin::HostTempoValue& hostTempo,
    const std::function<std::optional<MatchSource> (const juce::File&, int64_t&, int64_t&)>& sourceLookup)
{
    MatchBatchPlan out;
    if (records.empty())
    {
        out.blocked = true;
        out.blockReason = "Select samples for Match";
        return out;
    }

    int blockedCount = 0;
    int hostTempoBlocked = 0;
    juce::String firstName;
    juce::String firstReason;

    for (const auto& record : records)
    {
        const juce::File file (record.filePath);
        const auto name = record.fileName.isNotEmpty() ? record.fileName : file.getFileName();
        auto noteBlocked = [&] (const juce::String& reason, bool tempoMissing)
        {
            ++blockedCount;
            if (tempoMissing) ++hostTempoBlocked;
            if (firstReason.isEmpty())
            {
                firstName = name;
                firstReason = reason;
            }
        };

        int64_t size = 0, modified = 0;
        const auto source = sourceLookup ? sourceLookup (file, size, modified) : std::nullopt;
        if (! source.has_value())
        {
            noteBlocked (matchBlockReasonText (MatchBlockReason::unsupportedSource), false);
            continue;
        }

        const auto plan = resolveMatch (*source, preferences, hostTempo);
        if (plan.action == MatchAction::blocked)
        {
            noteBlocked (matchBlockReasonText (plan.reason),
                         plan.reason == MatchBlockReason::hostTempoUnavailable);
            continue;
        }

        if (plan.action == MatchAction::bypass)
        {
            // A confirmed one-shot under BPM-only is genuinely untouched; unknown structure or
            // disabled toggles cannot pretend to be a matched batch.
            if (plan.reason != MatchBlockReason::bpmNotApplicable)
            {
                const auto reason = matchBlockReasonText (plan.reason);
                noteBlocked (reason.isNotEmpty() ? reason : juce::String ("Match unavailable"), false);
                continue;
            }
            MatchBatchItem item;
            item.kind = MatchBatchItem::Kind::passthrough;
            item.sourceFile = file;
            item.source = *source;
            item.plan = plan;
            item.sourceSize = size;
            item.sourceModified = modified;
            out.items.push_back (std::move (item));
            ++out.passthroughCount;
            continue;
        }

        MatchBatchItem item;
        item.kind = MatchBatchItem::Kind::transform;
        item.sourceFile = file;
        item.source = *source;
        item.plan = plan;
        item.sourceSize = size;
        item.sourceModified = modified;
#if SONICATOR_ENABLE_MATCH
        item.key = makeMatchResultKey (*source, plan, size, modified);
#endif
        out.items.push_back (std::move (item));
        ++out.transformCount;
    }

    if (blockedCount > 0)
    {
        out.blocked = true;
        out.items.clear();
        out.transformCount = 0;
        out.passthroughCount = 0;
        if (hostTempoBlocked == blockedCount)
            out.blockReason = matchBlockReasonText (MatchBlockReason::hostTempoUnavailable);
        else if (blockedCount == 1)
            out.blockReason = "Cannot match " + firstName + ": " + firstReason;
        else
            out.blockReason = "Cannot match " + juce::String (blockedCount) + " of "
                + juce::String ((int) records.size()) + " samples ("
                + firstName + ": " + firstReason + ")";
        return out;
    }

    out.batchKey = computeBatchKey (out.items);
    return out;
}

bool tryResolveCachedBatch (const MatchBatchPlan& plan, const juce::File& exportRoot,
                            juce::StringArray& filesOut)
{
    filesOut.clear();
#if SONICATOR_ENABLE_MATCH
    if (plan.blocked || plan.items.empty() || plan.items.size() > maxAutoCachedBatchCheck)
        return false;
    const auto root = exportRoot == juce::File() ? matchExportRoot() : exportRoot;
    for (const auto& item : plan.items)
    {
        if (item.kind == MatchBatchItem::Kind::passthrough)
        {
            if (! item.sourceFile.existsAsFile() || isEblFile (item.sourceFile))
            {
                filesOut.clear();
                return false;
            }
            filesOut.add (item.sourceFile.getFullPathName());
            continue;
        }
        const auto candidate = findUsableMatchOutput (item.key,
                                                      item.sourceFile.getFileNameWithoutExtension(),
                                                      root,
                                                      item.plan.targetFrames,
                                                      item.source.sampleRate,
                                                      item.source.channels);
        if (candidate == juce::File() || ! candidate.existsAsFile())
        {
            filesOut.clear();
            return false;
        }
        filesOut.add (candidate.getFullPathName());
    }
    return filesOut.size() == (int) plan.items.size();
#else
    juce::ignoreUnused (plan, exportRoot);
    return false;
#endif
}

MatchBatchService::MatchBatchService (RenderFunction renderFunction,
                                      MaterialiseFunction materialiseFunction)
    : renderer (renderFunction ? std::move (renderFunction) : RenderFunction (
        [] (const MatchRenderRequest& request, CancelCheck cancel)
        {
#if SONICATOR_ENABLE_MATCH
            return renderMatch (request, std::move (cancel));
#else
            juce::ignoreUnused (request, cancel);
            MatchRenderResult unavailable;
            unavailable.error = "Match is not built into this application build";
            return unavailable;
#endif
        })),
      materialise (materialiseFunction ? std::move (materialiseFunction) : MaterialiseFunction (
        [] (const juce::File& file, juce::String& error) -> juce::File
        {
            if (! isEblFile (file)) return file;
            juce::StringArray problems;
            const auto out = ExternalFileDrag::materialiseForDrag (
                { file.getFullPathName() }, ExternalFileDrag::dragCacheFolder(), problems);
            if (! problems.isEmpty()) error = problems.joinIntoString ("; ");
            return out.isEmpty() ? juce::File() : juce::File (out[0]);
        }))
{
    worker = std::thread ([this] { run(); });
}

MatchBatchService::~MatchBatchService()
{
    {
        const std::lock_guard<std::mutex> lock (mutex);
        stopping = true;
        pending.reset();
    }
    cancelRequested.store (true, std::memory_order_release);
    wake.notify_all();
    if (worker.joinable()) worker.join();
}

juce::uint64 MatchBatchService::submit (MatchBatchRequest request)
{
    juce::uint64 generation = 0;
    {
        const std::lock_guard<std::mutex> lock (mutex);
        generation = ++desiredGeneration;
        cancelRequested.store (false, std::memory_order_release);
        const int total = (int) request.items.size();
        const auto key = request.batchKey;
        pending = Pending { std::move (request), generation };
        current.status = Status::preparing;
        current.generation = generation;
        current.batchKey = key;
        current.files.clear();
        current.completed = 0;
        current.total = total;
        current.transformed = 0;
        current.error.clear();
    }
    wake.notify_all();
    return generation;
}

juce::uint64 MatchBatchService::submitBlocked (juce::String batchKey, juce::String reason)
{
    const std::lock_guard<std::mutex> lock (mutex);
    const auto generation = ++desiredGeneration;
    cancelRequested.store (true, std::memory_order_release);
    pending.reset();
    current.status = Status::blocked;
    current.generation = generation;
    current.batchKey = std::move (batchKey);
    current.files.clear();
    current.completed = 0;
    current.total = 0;
    current.transformed = 0;
    current.error = std::move (reason);
    finished.notify_all();
    return generation;
}

void MatchBatchService::cancel()
{
    {
        const std::lock_guard<std::mutex> lock (mutex);
        pending.reset();
        ++desiredGeneration;
        current.status = Status::cancelled;
        current.generation = desiredGeneration.load();
        current.files.clear();
        current.completed = 0;
        current.total = 0;
        current.transformed = 0;
        current.error.clear();
    }
    cancelRequested.store (true, std::memory_order_release);
    wake.notify_all();
    finished.notify_all();
}

MatchBatchService::State MatchBatchService::poll() const
{
    const std::lock_guard<std::mutex> lock (mutex);
    return current;
}

bool MatchBatchService::waitUntilFinished (int timeoutMs) const
{
    std::unique_lock<std::mutex> lock (mutex);
    return finished.wait_for (lock, std::chrono::milliseconds (timeoutMs),
                              [this] { return current.status != Status::preparing; });
}

void MatchBatchService::run()
{
    for (;;)
    {
        std::optional<Pending> job;
        {
            std::unique_lock<std::mutex> lock (mutex);
            wake.wait (lock, [this] { return stopping || pending.has_value(); });
            if (stopping) return;
            job = std::move (pending);
            pending.reset();
        }
        if (! job.has_value()) continue;

        const auto generation = job->generation;
        if (job->request.batchKey.isEmpty() || job->request.items.empty())
        {
            const std::lock_guard<std::mutex> lock (mutex);
            if (generation == desiredGeneration.load (std::memory_order_acquire))
            {
                current.status = Status::failed;
                current.generation = generation;
                current.error = "Match batch request is empty";
                finished.notify_all();
            }
            continue;
        }
        if (desiredGeneration.load (std::memory_order_acquire) != generation) continue;

        auto cancel = [this, generation]
        {
            return cancelRequested.load (std::memory_order_acquire)
                || desiredGeneration.load (std::memory_order_acquire) != generation;
        };

#if SONICATOR_ENABLE_MATCH
        const auto root = job->request.exportRoot == juce::File()
            ? matchExportRoot() : job->request.exportRoot;
#else
        const auto root = job->request.exportRoot;
#endif
        juce::StringArray resolvedFiles;
        int transformedCount = 0;
        bool aborted = false;
        bool cancelled = false;
        juce::String failureMessage;

        for (size_t i = 0; i < job->request.items.size(); ++i)
        {
            if (cancel())
            {
                cancelled = true;
                aborted = true;
                break;
            }
            const auto& item = job->request.items[i];
            if (item.kind == MatchBatchItem::Kind::passthrough)
            {
                if (! item.sourceFile.existsAsFile())
                {
                    failureMessage = item.sourceFile.getFileName() + ": Source file is missing";
                    aborted = true;
                    break;
                }
                juce::String matError;
                const auto readyFile = materialise (item.sourceFile, matError);
                if (readyFile == juce::File() || ! readyFile.existsAsFile())
                {
                    failureMessage = item.sourceFile.getFileName() + ": "
                        + (matError.isNotEmpty() ? matError : juce::String ("Cannot prepare file"));
                    aborted = true;
                    break;
                }
                resolvedFiles.add (readyFile.getFullPathName());
            }
            else
            {
                juce::File output = item.outputFile;
#if SONICATOR_ENABLE_MATCH
                if (output == juce::File())
                {
                    juce::String existingError;
                    output = findUsableMatchOutput (item.key,
                                                    item.sourceFile.getFileNameWithoutExtension(),
                                                    root,
                                                    item.plan.targetFrames,
                                                    item.source.sampleRate,
                                                    item.source.channels,
                                                    &existingError);
                    if (output == juce::File())
                    {
                        failureMessage = item.sourceFile.getFileName()
                            + ": Matched output is corrupt"
                            + (existingError.isNotEmpty() ? " (" + existingError + ")" : "");
                        aborted = true;
                        break;
                    }
                }
#endif
                MatchRenderRequest renderReq;
                renderReq.sourceFile = item.sourceFile;
                renderReq.source = item.source;
                renderReq.plan = item.plan;
                renderReq.key = item.key;
                renderReq.outputFile = output;
                renderReq.sourceSize = item.sourceSize;
                renderReq.sourceModified = item.sourceModified;

                MatchRenderResult res;
                try
                {
                    res = renderer (renderReq, cancel);
                }
                catch (const std::exception& e)
                {
                    res.success = false;
                    res.error = "Match preparation failed: " + juce::String::fromUTF8 (e.what());
                }
                catch (...)
                {
                    res.success = false;
                    res.error = "Match preparation failed";
                }

                if (res.cancelled || cancel())
                {
                    cancelled = true;
                    aborted = true;
                    break;
                }
                if (! res.success || ! res.file.existsAsFile())
                {
                    failureMessage = item.sourceFile.getFileName() + ": "
                        + (res.error.isNotEmpty() ? res.error : juce::String ("Match failed"));
                    aborted = true;
                    break;
                }
                resolvedFiles.add (res.file.getFullPathName());
                ++transformedCount;
            }

            const std::lock_guard<std::mutex> lock (mutex);
            if (generation != desiredGeneration.load (std::memory_order_acquire) || stopping)
            {
                aborted = true;
                cancelled = true;
                break;
            }
            current.completed = (int) (i + 1);
            current.transformed = transformedCount;
        }

        const std::lock_guard<std::mutex> lock (mutex);
        if (generation != desiredGeneration.load (std::memory_order_acquire) || stopping)
            continue;
        current.generation = generation;
        current.batchKey = job->request.batchKey;
        if (! aborted && resolvedFiles.size() == (int) job->request.items.size())
        {
            current.status = Status::ready;
            current.files = std::move (resolvedFiles);
            current.completed = (int) job->request.items.size();
            current.transformed = transformedCount;
            current.error.clear();
        }
        else if (cancelled)
        {
            current.status = Status::cancelled;
            current.files.clear();
            current.error = "Match cancelled";
        }
        else
        {
            current.status = Status::failed;
            current.files.clear();
            current.error = failureMessage.isNotEmpty() ? failureMessage
                                                        : juce::String ("Match preparation failed");
        }
        finished.notify_all();
    }
}
} // namespace sonicator
