#include "CatalogSource.h"
#include "core/database/CatalogPaths.h"
#include "core/settings/AppSettings.h"

namespace sonicator::rea
{
CatalogSource::CatalogSource() : juce::Thread("ReaSonicator catalog") {}

CatalogSource::~CatalogSource()
{
    signalThreadShouldExit();
    stopThread(4000);
    // The runner owns its own thread and joins in its destructor, before the repository goes.
    indexRunner.reset();
    repo.reset();
    database.reset();
}

void CatalogSource::close()
{
    signalThreadShouldExit();
    stopThread(4000);
    indexRunner.reset();
    repo.reset();
    database.reset();
}

void CatalogSource::open()
{
    close();
    compatibility = {};
    // juce::File assigns from a File or from a String, so an empty brace list is ambiguous under
    // GCC and Clang; name the temporary instead.
    catalogFile = juce::File();

    // The application may have moved its catalog; the same lookup the plug-in uses keeps both
    // windows on one library.
    const auto settings = SettingsStore(AppSettings::defaultSettingsFile()).load();
    catalogFile = settings.databasePath.isNotEmpty() ? juce::File(settings.databasePath)
                                                    : defaultCatalogFile();
    compatibility = inspectCatalog(catalogFile);
    if (compatibility.state != CatalogCompatibility::State::ready) return;

    try
    {
        // Existing, never createOrOpen: a window that finds nothing must not leave a stray file.
        database = std::make_unique<Database>(catalogFile, Database::AccessMode::existing);
    }
    catch (...)
    {
        // A catalog the user made read-only still browses; only the star is unavailable.
        try { database = std::make_unique<Database>(catalogFile, Database::AccessMode::readOnly); }
        catch (...)
        {
            compatibility.state = CatalogCompatibility::State::unreadable;
            compatibility.message = "Cannot open the SONICATOR library.";
            return;
        }
    }
    repo = std::make_unique<SampleRepository>(*database);
    try
    {
        // The version was checked above; this only refuses if it changed in between.
        repo->requireCompatibleSchema();
    }
    catch (const std::exception& error)
    {
        compatibility.state = CatalogCompatibility::State::unreadable;
        compatibility.message = error.what();
        repo.reset();
        database.reset();
        return;
    }
    lastSeenVersion = 0;
    observedDataVersion.store(0);
    indexRunner = std::make_unique<FolderIndexRunner>(catalogFile);
}

bool CatalogSource::writable() const
{
    return database != nullptr && database->writable();
}

std::vector<Tag> CatalogSource::tags() const
{
    return repo != nullptr ? repo->tags() : std::vector<Tag>();
}

juce::StringArray CatalogSource::roots() const
{
    return repo != nullptr ? repo->roots() : juce::StringArray();
}

bool CatalogSource::catalogChanged()
{
    // Never asks the database from the message thread: a page query holds the connection's lock,
    // and blocking REAPER's own message loop behind it is what makes the host stop responding.
    const auto observed = observedDataVersion.load();
    if (observed == 0 || observed == lastSeenVersion) return false;
    lastSeenVersion = observed;
    return true;
}

void CatalogSource::query(const LibraryFilter& filter, int offset, int limit, PageCallback callback)
{
    if (repo == nullptr) return;
    {
        const juce::ScopedLock lock(requestLock);
        pendingFilter = filter;
        pendingOffset = offset;
        pendingLimit = limit;
        pendingCallback = std::move(callback);
        hasPending = true;
        ++generation;
    }
    // Thread::isThreadRunning is the authority, not a bool of ours: a worker that finished between
    // this request and the last one must be restarted, or the request waits forever.
    if (! isThreadRunning()) startThread();
}

void CatalogSource::setStarred(const std::vector<int64_t>& ids, bool starred)
{
    if (repo == nullptr || ! writable() || ids.empty()) return;
    try { repo->setStarred(ids, starred); }
    catch (const std::exception& error) { juce::Logger::writeToLog(juce::String("star: ") + error.what()); }
}

void CatalogSource::run()
{
    for (;;)
    {
        LibraryFilter filter;
        int offset = 0, limit = 0, requestGeneration = 0;
        PageCallback callback;
        {
            const juce::ScopedLock lock(requestLock);
            if (! hasPending) return;
            filter = pendingFilter;
            offset = pendingOffset;
            limit = pendingLimit;
            requestGeneration = generation;
            callback = std::move(pendingCallback);
            pendingCallback = nullptr;
            hasPending = false;
        }

        Page page;
        page.generation = requestGeneration;
        const auto started = juce::Time::getMillisecondCounterHiRes();
        try
        {
            auto result = repo->query(filter, limit, offset);
            page.total = result.total;
            page.samples = std::move(result.samples);
            std::vector<int64_t> ids;
            ids.reserve(page.samples.size());
            for (const auto& sample : page.samples) ids.push_back(sample.id);
            if (! ids.empty()) page.smart = repo->smartDisplays(ids);
        }
        catch (const std::exception& error)
        {
            juce::Logger::writeToLog(juce::String("query: ") + error.what());
        }
        // The version is read here, on the worker that already owns the connection, and handed to
        // the message thread as a plain number.
        try { observedDataVersion.store(repo->dataVersion()); }
        catch (...) {}
        if (juce::SystemStats::getEnvironmentVariable("REASONICATOR_LOG", {}).isNotEmpty())
            juce::Logger::writeToLog("query " + juce::String(page.samples.size()) + " rows in "
                                     + juce::String(juce::Time::getMillisecondCounterHiRes() - started, 0)
                                     + " ms (total " + juce::String(page.total) + ")");

        if (threadShouldExit()) return;
        auto shared = std::make_shared<Page>(std::move(page));
        juce::MessageManager::callAsync([this, callback = std::move(callback),
                                         shared, requestGeneration]
        {
            // A page that was overtaken while it ran is dropped, not painted over a newer one.
            bool current = false;
            {
                const juce::ScopedLock lock(requestLock);
                current = requestGeneration == generation;
            }
            if (current && callback) callback(std::move(*shared));
        });
    }
}
} // namespace sonicator::rea
