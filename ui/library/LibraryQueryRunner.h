#pragma once
#include "core/database/SampleRepository.h"
#include <juce_events/juce_events.h>
#include <atomic>
#include <functional>
#include <memory>
#include <optional>

namespace sonicator
{
struct LibraryQueryRequest
{
    uint64_t generation = 0;
    LibraryFilter filter;
    int pageSize = 10000;
    int pageOffset = 0;
    bool includeUcs = false;
    bool includeRowMeta = true;
    int64_t selectedSampleId = 0;
};

struct LibraryQueryResult
{
    uint64_t generation = 0;
    LibraryFilter filter;
    int pageSize = 10000;
    int pageOffset = 0;
    int totalCatalogCount = 0;
    int catalogCount = 0;
    std::vector<IgnoredPath> ignoredPaths;
    std::vector<int64_t> virtualIds;
    std::vector<SampleRecord> pageSamples;
    std::map<int64_t, std::vector<Tag>> rowTags;
    std::map<int64_t, int> duplicateCounts;
    std::map<int64_t, SmartDisplay> smartDisplays;
    std::map<int64_t, juce::String> stereoPairs;
    std::map<int64_t, juce::String> ucsCategories;
    std::vector<Tag> allTags;
    juce::StringArray roots;
    std::optional<SampleRecord> selectedSample;
    juce::String error;
};

// Executes one library query snapshot against the given repository. Shared by synchronous reloads
// and the background query worker so both paths produce identical results.
inline LibraryQueryResult executeLibraryQuery(SampleRepository& repo, const LibraryQueryRequest& req)
{
    LibraryQueryResult out;
    out.generation = req.generation;
    out.filter = req.filter;
    out.pageSize = req.pageSize;
    out.pageOffset = req.pageOffset;
    try
    {
        out.totalCatalogCount = repo.count(req.filter.showIgnored);
        out.ignoredPaths = repo.ignoredPaths();
        if (req.pageSize == 0)
        {
            out.virtualIds = repo.queryIds(req.filter);
            out.catalogCount = (int) out.virtualIds.size();
        }
        else
        {
            auto page = repo.query(req.filter, req.pageSize, req.pageOffset);
            if (req.pageSize > 0 && out.pageOffset > 0 && out.pageOffset >= page.total)
            {
                out.pageOffset = page.total > 0 ? ((page.total - 1) / req.pageSize) * req.pageSize : 0;
                page = repo.query(req.filter, req.pageSize, out.pageOffset);
            }
            out.catalogCount = page.total;
            out.pageSamples = std::move(page.samples);
            std::vector<int64_t> ids;
            ids.reserve(out.pageSamples.size());
            for (const auto& sample : out.pageSamples) ids.push_back(sample.id);
            out.stereoPairs = repo.stereoPairPartners(ids);
            if (req.includeRowMeta)
            {
                out.rowTags = repo.tagsForSamples(ids);
                out.duplicateCounts = repo.duplicateCounts(ids);
                out.smartDisplays = repo.smartDisplays(ids);
                if (req.includeUcs)
                    out.ucsCategories = repo.ucsCategories(ids);
            }
        }
        out.allTags = repo.tags();
        out.roots = repo.roots();
        if (req.selectedSampleId > 0)
            out.selectedSample = repo.findById(req.selectedSampleId);
    }
    catch (const std::exception& e)
    {
        out.error = juce::String::fromUTF8(e.what());
        if (out.error.isEmpty()) out.error = "Catalog query failed";
    }
    return out;
}

// Runs interactive library queries on a dedicated read-only SQLite connection so typing never
// blocks the message thread or contends with FileListPanel row painting. Requests coalesce
// latest-wins.
class LibraryQueryRunner final : private juce::Thread
{
public:
    using Callback = std::function<void(LibraryQueryResult)>;

    explicit LibraryQueryRunner(juce::File databaseFile)
        : juce::Thread("Library query"), dbFile(std::move(databaseFile))
    {
        running = startThread();
    }

    ~LibraryQueryRunner() override
    {
        signalThreadShouldExit();
        notify();
        stopThread(-1);
    }

    LibraryQueryRunner(const LibraryQueryRunner&) = delete;
    LibraryQueryRunner& operator=(const LibraryQueryRunner&) = delete;

    int64_t dataVersion() const noexcept { return observedVersion.load(); }

    void request(LibraryQueryRequest req, Callback callback)
    {
        latestGeneration.store(req.generation, std::memory_order_release);
        const juce::ScopedLock lock(mutex);
        pending = std::move(req);
        pendingCallback = std::move(callback);
        hasPending = true;
        if (running) { notify(); return; }
        running = startThread();
    }

private:
    void run() override
    {
        std::unique_ptr<Database> workerDb;
        std::unique_ptr<SampleRepository> workerRepo;
        auto closeWorkerDb = [&]
        {
            workerRepo.reset();
            workerDb.reset();
        };

        auto openWorkerDb = [&]
        {
            if (workerRepo) return;
            workerDb = std::make_unique<Database>(dbFile, Database::AccessMode::readOnly);
            workerRepo = std::make_unique<SampleRepository>(*workerDb);
        };
        while (!threadShouldExit())
        {
            LibraryQueryRequest req;
            Callback callback;
            {
                const juce::ScopedLock lock(mutex);
                if (hasPending)
                {
                    req = std::move(pending);
                    callback = std::move(pendingCallback);
                    pendingCallback = nullptr;
                    hasPending = false;
                }
            }

            if (threadShouldExit()) return;

            if (!callback)
            {
                try { openWorkerDb(); observedVersion.store(workerRepo->dataVersion()); }
                catch (const std::exception&) {}
                wait(1000);
                continue;
            }

            if (req.generation != latestGeneration.load(std::memory_order_acquire))
                continue;

            LibraryQueryResult result;
            try
            {
                openWorkerDb();
                result = executeLibraryQuery(*workerRepo, req);
            }
            catch (const std::exception& e)
            {
                result.generation = req.generation;
                result.filter = req.filter;
                result.pageSize = req.pageSize;
                result.pageOffset = req.pageOffset;
                result.error = juce::String::fromUTF8(e.what());
                if (result.error.isEmpty()) result.error = "Cannot open catalog for query";
                closeWorkerDb();
            }

            if (threadShouldExit()) return;

            if (req.generation != latestGeneration.load(std::memory_order_acquire))
                continue;

            auto payload = std::make_shared<LibraryQueryResult>(std::move(result));
            juce::MessageManager::callAsync([callback = std::move(callback), payload]
            {
                if (callback) callback(std::move(*payload));
            });
        }
    }

    juce::File dbFile;
    juce::CriticalSection mutex;
    LibraryQueryRequest pending;
    Callback pendingCallback;
    bool hasPending = false;
    bool running = false;
    std::atomic<int64_t> observedVersion {-1};
    std::atomic<uint64_t> latestGeneration { 0 };
};
} // namespace sonicator
