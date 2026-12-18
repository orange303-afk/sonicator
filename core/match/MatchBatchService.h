#pragma once
#include "core/database/SampleRecord.h"
#include "core/match/MatchPolicy.h"
#include "core/match/OfflineMatchRenderer.h"
#include <atomic>
#include <condition_variable>
#include <functional>
#include <mutex>
#include <optional>
#include <thread>
#include <vector>

namespace sonicator
{
struct MatchBatchItem
{
    enum class Kind { transform, passthrough };
    Kind kind = Kind::transform;
    juce::File sourceFile;
    MatchSource source;
    MatchPlan plan;
    juce::String key;
    juce::File outputFile;
    int64_t sourceSize = 0;
    int64_t sourceModified = 0;
};

struct MatchBatchPlan
{
    bool blocked = false;
    juce::String blockReason;
    juce::String batchKey;
    std::vector<MatchBatchItem> items;
    int transformCount = 0;
    int passthroughCount = 0;
};

struct MatchBatchRequest
{
    juce::String batchKey;
    juce::File exportRoot;
    std::vector<MatchBatchItem> items;
};

// Plans a multi-file Match batch in selection order. Every item must either transform cleanly or
// be an explicit non-applicable passthrough (e.g. confirmed one-shot under BPM-only); any blocked
// or unsupported item rejects the batch with a specific reason rather than silently dropping it.
MatchBatchPlan planMatchBatch (
    const std::vector<SampleRecord>& records,
    const PluginMatchPreferences& preferences,
    const plugin::HostTempoValue& hostTempo,
    const std::function<std::optional<MatchSource> (const juce::File&, int64_t&, int64_t&)>& sourceLookup);

// Returns true and fills `filesOut` in selection order when every item is already available and
// validated on disk without running any render.
bool tryResolveCachedBatch (const MatchBatchPlan& plan, const juce::File& exportRoot,
                            juce::StringArray& filesOut);

// One persistent background worker preparing a multi-file Match batch with latest-wins
// generation cancellation, matching MatchRenderService's threading contract.
class MatchBatchService
{
public:
    enum class Status { idle, preparing, ready, blocked, failed, cancelled };

    struct State
    {
        Status status = Status::idle;
        juce::uint64 generation = 0;
        juce::String batchKey;
        juce::StringArray files;
        int completed = 0;
        int total = 0;
        int transformed = 0;
        juce::String error;

        bool isReadyFor (const juce::String& wantedKey) const
        {
            return status == Status::ready && wantedKey.isNotEmpty() && batchKey == wantedKey
                && ! files.isEmpty();
        }
    };

    using RenderFunction = std::function<MatchRenderResult (const MatchRenderRequest&, CancelCheck)>;
    using MaterialiseFunction = std::function<juce::File (const juce::File&, juce::String&)>;

    explicit MatchBatchService (RenderFunction renderer = {}, MaterialiseFunction materialise = {});
    ~MatchBatchService();

    juce::uint64 submit (MatchBatchRequest request);
    juce::uint64 submitBlocked (juce::String batchKey, juce::String reason);
    void cancel();
    State poll() const;
    bool waitUntilFinished (int timeoutMs) const;

private:
    struct Pending
    {
        MatchBatchRequest request;
        juce::uint64 generation = 0;
    };

    mutable std::mutex mutex;
    mutable std::condition_variable wake, finished;
    State current;
    std::optional<Pending> pending;
    bool stopping = false;
    std::atomic<juce::uint64> desiredGeneration { 0 };
    std::atomic<bool> cancelRequested { false };
    std::thread worker;
    RenderFunction renderer;
    MaterialiseFunction materialise;

    void run();
};
} // namespace sonicator
