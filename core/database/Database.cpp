#include "Database.h"
#include "SqliteHelpers.h"
namespace sonicator {
namespace
{
// WAL is the application's choice and is written into the file header. A second writer only turns
// on the per-connection pragmas it needs, so opening the catalog from another process never changes
// how the application reads it.
int openFlags(Database::AccessMode mode)
{
    switch (mode)
    {
        case Database::AccessMode::readOnly:
            return SQLITE_OPEN_READONLY | SQLITE_OPEN_FULLMUTEX;
        case Database::AccessMode::moveGuard:
        case Database::AccessMode::existing:
            return SQLITE_OPEN_READWRITE | SQLITE_OPEN_FULLMUTEX;
        case Database::AccessMode::createOrOpen:
        default:
            return SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE | SQLITE_OPEN_FULLMUTEX;
    }
}
const char* connectionPragmas(Database::AccessMode mode)
{
    if (mode == Database::AccessMode::createOrOpen)
        return "PRAGMA journal_mode=WAL; PRAGMA foreign_keys=ON; "
               "PRAGMA synchronous=NORMAL; PRAGMA cache_size=-64000; PRAGMA temp_store=MEMORY; "
               "PRAGMA mmap_size=268435456;";
    // A read-only connection cannot run a journal pragma at all; the rest are connection-local.
    return "PRAGMA foreign_keys=ON; PRAGMA synchronous=NORMAL; "
           "PRAGMA cache_size=-64000; PRAGMA temp_store=MEMORY; "
           "PRAGMA mmap_size=268435456;";
}
}
Database::Database(const juce::File& f, AccessMode requestedMode) : path(f), mode(requestedMode)
{
    if (mode == AccessMode::createOrOpen && ! f.getParentDirectory().createDirectory())
        throw std::runtime_error("Cannot create database directory");
    if (sqlite3_open_v2(f.getFullPathName().toRawUTF8(), &handle, openFlags(mode), nullptr) != SQLITE_OK)
    {
        juce::String error = handle ? sqlite3_errmsg(handle) : "Cannot open database";
        sqlite3_close(handle); handle = nullptr;
        throw std::runtime_error(error.toStdString());
    }
    try
    {
        sqlite3_busy_timeout(handle, 5000);
        detail::exec(handle, connectionPragmas(mode));
        // Reserve the writer until close while another connection takes the relocation snapshot.
        if (mode == AccessMode::moveGuard) detail::exec(handle, "BEGIN IMMEDIATE");
    }
    catch (...) { sqlite3_close(handle); handle = nullptr; throw; }
}
Database::~Database() { sqlite3_close(handle); }
} // namespace sonicator
