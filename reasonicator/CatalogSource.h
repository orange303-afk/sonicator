#pragma once
#include "core/database/CatalogCompatibility.h"
#include "core/database/FolderIndex.h"
#include "core/database/LibraryQuery.h"
#include "core/database/SampleRepository.h"
#include "ui/library/FolderIndexRunner.h"
#include <juce_events/juce_events.h>
#include <functional>
#include <map>
#include <memory>
#include <atomic>

namespace sonicator::rea
{
// The application's catalog, opened as a second window on the same file. Only the application may
// migrate it: this class checks the version through a read-only connection first and refuses to
// touch a catalog that does not match, so a stale ReaSonicator can never make the library
// unreadable for the application.
//
// Queries run on one worker thread and deliver on the message thread; a newer request replaces a
// pending one, so typing quickly never queues a backlog of stale pages.
class CatalogSource final : private juce::Thread
{
public:
    struct Page
    {
        std::vector<SampleRecord> samples;
        std::map<int64_t, SmartDisplay> smart;
        int total = 0;
        int generation = 0;
    };
    using PageCallback = std::function<void(Page)>;

    CatalogSource();
    ~CatalogSource() override;

    // Resolves the path the application uses, checks the schema and opens the file.
    void open();
    void close();

    CatalogCompatibility::State state() const { return compatibility.state; }
    juce::String message() const { return compatibility.message; }
    juce::File file() const { return catalogFile; }
    bool isReady() const { return compatibility.state == CatalogCompatibility::State::ready; }
    bool writable() const;

    SampleRepository* repository() { return repo.get(); }
    FolderIndexRunner* folders() { return indexRunner.get(); }
    std::vector<Tag> tags() const;
    juce::StringArray roots() const;

    // Newest request wins. The callback runs on the message thread and only for the newest one.
    void query(const LibraryFilter& filter, int offset, int limit, PageCallback callback);
    void setStarred(const std::vector<int64_t>& ids, bool starred);
    // True when another connection (the application) committed since the last call.
    bool catalogChanged();

private:
    void run() override;

    CatalogCompatibility compatibility;
    juce::File catalogFile;
    std::unique_ptr<Database> database;
    std::unique_ptr<SampleRepository> repo;
    std::unique_ptr<FolderIndexRunner> indexRunner;

    juce::CriticalSection requestLock;
    LibraryFilter pendingFilter;
    int pendingOffset = 0, pendingLimit = 0;
    PageCallback pendingCallback;
    bool hasPending = false;
    // Queued deliveries can outlive the panel. Invalidate them without dereferencing it.
    std::shared_ptr<std::atomic<int>> generation = std::make_shared<std::atomic<int>>(0);
    // Written by the worker, read by the message thread: no message-thread database access at all.
    std::atomic<int64_t> observedDataVersion { 0 };
    int64_t lastSeenVersion = 0;
};
} // namespace sonicator::rea
