#pragma once
#include "FolderIndexRunner.h"
#include "LibraryQueryRunner.h"
#include "core/database/LibraryQuery.h"
#include "core/database/SampleRepository.h"
#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>

namespace sonicator {

// Owns headless library browsing state, async query dispatch, and folder tree indexing
// independent of JUCE Component lifetime.
class LibrarySessionController
{
public:
    LibrarySessionController() = default;
    ~LibrarySessionController();

    LibrarySessionController(const LibrarySessionController&) = delete;
    LibrarySessionController& operator=(const LibrarySessionController&) = delete;

    void attachCatalog(SampleRepository& readRepo, const juce::File& dbPath);
    void detachCatalog();

    LibraryQueryRequest makeQueryRequest(bool includeUcs, int64_t selectedSampleId);
    LibraryQueryResult runSyncQuery(SampleRepository& readRepo, bool includeUcs, int64_t selectedSampleId);
    void requestAsyncQuery(SampleRepository& readRepo, bool includeUcs, int64_t selectedSampleId,
                           std::function<void(LibraryQueryResult)> onReady);
    void requestFolderIndex(SampleRepository& readRepo, const FolderIndexRequest& request,
                            std::function<void(FolderIndex)> onReady);

    int64_t observedDataVersion() const { return libraryQueryRunner ? libraryQueryRunner->dataVersion() : -1; }
    bool hasAsyncQueryRunner() const { return libraryQueryRunner != nullptr; }

    LibraryFilter filter;
    juce::String selectedFolder;
    int pageOffset = 0;
    int catalogCount = 0;
    int totalCatalogCount = 0;
    int pageSize = 10000;
    uint64_t libraryQueryGeneration = 0;
    FolderIndex lastFolderIndex;
    juce::String pendingTreeSelection;

private:
    juce::File attachedDbPath;
    std::shared_ptr<std::atomic<uint64_t>> lifetimeGen = std::make_shared<std::atomic<uint64_t>>(0);
    std::unique_ptr<FolderIndexRunner> folderIndexRunner;
    std::unique_ptr<LibraryQueryRunner> libraryQueryRunner;
};

} // namespace sonicator
