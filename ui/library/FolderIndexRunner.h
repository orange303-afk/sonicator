#pragma once
#include "core/database/FolderIndex.h"
#include <juce_events/juce_events.h>
#include <functional>
#include <memory>

namespace sonicator
{
// Builds the folder structure for the library and the favorites trees on a worker thread using its
// own read-only SQLite connection, so neither start-up nor background tree refreshes contend
// with UI queries on `readRepo`. Requests coalesce latest-wins.
class FolderIndexRunner final : private juce::Thread
{
public:
    using Callback = std::function<void(FolderIndex)>;

    explicit FolderIndexRunner(juce::File databaseFile)
        : juce::Thread("Folder index"), dbFile(std::move(databaseFile)) {}

    ~FolderIndexRunner() override
    {
        signalThreadShouldExit();
        stopThread(10000);
    }

    void request(FolderIndexRequest inputs, Callback callback)
    {
        const juce::ScopedLock lock(mutex);
        pending = std::move(inputs);
        pendingCallback = std::move(callback);
        hasPending = true;
        if (running) return;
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

        for (;;)
        {
            FolderIndexRequest inputs;
            Callback callback;
            {
                const juce::ScopedLock lock(mutex);
                if (! hasPending)
                {
                    running = false;
                    closeWorkerDb();
                    return;
                }
                inputs = std::move(pending);
                callback = std::move(pendingCallback);
                pendingCallback = nullptr;
                hasPending = false;
            }

            if (threadShouldExit())
            {
                const juce::ScopedLock lock(mutex);
                running = false;
                closeWorkerDb();
                return;
            }

            FolderIndex index;
            try
            {
                if (workerRepo == nullptr)
                {
                    workerDb = std::make_unique<Database>(dbFile, Database::AccessMode::readOnly);
                    workerRepo = std::make_unique<SampleRepository>(*workerDb);
                }
                index = buildFolderIndex(*workerRepo, inputs, [this] { return threadShouldExit(); });
            }
            catch (...)
            {
                closeWorkerDb();
                index = {};
            }

            if (threadShouldExit())
            {
                const juce::ScopedLock lock(mutex);
                running = false;
                closeWorkerDb();
                return;
            }

            // The answer is delivered on the message thread; a callback whose owner is gone has
            // already been dropped by its SafePointer. A shared pointer keeps the index to one copy.
            auto payload = std::make_shared<FolderIndex>(std::move(index));
            juce::MessageManager::callAsync([callback = std::move(callback), payload]
            {
                if (callback) callback(std::move(*payload));
            });
        }
    }

    juce::File dbFile;
    juce::CriticalSection mutex;
    FolderIndexRequest pending;
    Callback pendingCallback;
    bool hasPending = false;
    bool running = false;
};
} // namespace sonicator
