#pragma once
#include <juce_core/juce_core.h>
#include <mutex>
struct sqlite3;
namespace sonicator {
namespace detail { struct DatabaseAccess; }
class SampleRepository;
class Database
{
public:
    // createOrOpen is the application: it may create a missing catalog and set WAL. existing is a
    // second writer that must never create the file (the REAPER extension). readOnly cannot write at
    // all and is the last resort when the file itself is not writable.
    enum class AccessMode { createOrOpen, existing, readOnly, moveGuard };
    explicit Database(const juce::File&, AccessMode mode = AccessMode::createOrOpen);
    ~Database();
    Database(const Database&) = delete;
    Database& operator=(const Database&) = delete;
    const juce::File& file() const { return path; }
    bool writable() const { return mode != AccessMode::readOnly; }
private:
    friend class SampleRepository;
    friend struct detail::DatabaseAccess;
    juce::File path;
    AccessMode mode = AccessMode::createOrOpen;
    sqlite3* handle = nullptr;
    mutable std::mutex mutex;
};
}
