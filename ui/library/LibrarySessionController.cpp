#include "LibrarySessionController.h"

namespace sonicator {

LibrarySessionController::~LibrarySessionController()
{
    detachCatalog();
}

void LibrarySessionController::attachCatalog(SampleRepository&, const juce::File& dbPath)
{
    detachCatalog();
    attachedDbPath = dbPath;
    lastFolderIndex = {};
    pendingTreeSelection.clear();
    folderIndexRunner = std::make_unique<FolderIndexRunner>(dbPath);
    libraryQueryRunner = std::make_unique<LibraryQueryRunner>(dbPath);
}

void LibrarySessionController::detachCatalog()
{
    lifetimeGen->fetch_add(1, std::memory_order_acq_rel);
    ++libraryQueryGeneration;
    libraryQueryRunner.reset();
    folderIndexRunner.reset();
    attachedDbPath = juce::File();
}

LibraryQueryRequest LibrarySessionController::makeQueryRequest(bool includeUcs, int64_t selectedSampleId)
{
    filter.folder = selectedFolder;
    LibraryQueryRequest request;
    request.generation = ++libraryQueryGeneration;
    request.filter = filter;
    request.pageSize = pageSize;
    request.pageOffset = pageOffset;
    request.includeUcs = includeUcs;
    request.selectedSampleId = selectedSampleId;
    return request;
}

LibraryQueryResult LibrarySessionController::runSyncQuery(SampleRepository& readRepo,
                                                          bool includeUcs,
                                                          int64_t selectedSampleId)
{
    const auto request = makeQueryRequest(includeUcs, selectedSampleId);
    return executeLibraryQuery(readRepo, request);
}

void LibrarySessionController::requestAsyncQuery(SampleRepository& readRepo,
                                                 bool includeUcs,
                                                 int64_t selectedSampleId,
                                                 std::function<void(LibraryQueryResult)> onReady)
{
    if (libraryQueryRunner == nullptr)
    {
        auto result = runSyncQuery(readRepo, includeUcs, selectedSampleId);
        if (onReady) onReady(std::move(result));
        return;
    }
    auto request = makeQueryRequest(includeUcs, selectedSampleId);
    const auto expectedQuery = request.generation;
    const auto expectedLife = lifetimeGen->load(std::memory_order_acquire);
    std::weak_ptr<std::atomic<uint64_t>> weakGen = lifetimeGen;
    libraryQueryRunner->request(std::move(request),
        [this, weakGen, expectedLife, expectedQuery, cb = std::move(onReady)](LibraryQueryResult result) mutable
        {
            const auto token = weakGen.lock();
            if (! token || token->load(std::memory_order_acquire) != expectedLife) return;
            if (result.generation != expectedQuery || expectedQuery != libraryQueryGeneration) return;
            if (cb) cb(std::move(result));
        });
}

void LibrarySessionController::requestFolderIndex(SampleRepository&,
                                                  const FolderIndexRequest& request,
                                                  std::function<void(FolderIndex)> onReady)
{
    if (folderIndexRunner == nullptr && attachedDbPath != juce::File())
        folderIndexRunner = std::make_unique<FolderIndexRunner>(attachedDbPath);
    if (folderIndexRunner == nullptr)
        return;
    const auto expectedLife = lifetimeGen->load(std::memory_order_acquire);
    std::weak_ptr<std::atomic<uint64_t>> weakGen = lifetimeGen;
    folderIndexRunner->request(request,
        [this, weakGen, expectedLife, cb = std::move(onReady)](FolderIndex index) mutable
        {
            const auto token = weakGen.lock();
            if (! token || token->load(std::memory_order_acquire) != expectedLife) return;
            lastFolderIndex = index;
            if (cb) cb(std::move(index));
        });
}

} // namespace sonicator
