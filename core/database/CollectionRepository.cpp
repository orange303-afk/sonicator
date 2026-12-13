#include "CollectionRepository.h"
#include "CatalogDbInternal.h"
#include "SqliteHelpers.h"

namespace sonicator {

bool CollectionRepository::hasSavedCollections() const
{
    std::lock_guard lock(detail::DatabaseAccess::mutex(db));
    detail::Statement s(detail::DatabaseAccess::handle(db),
        "SELECT 1 FROM sqlite_master WHERE type='table' AND name='smart_collections'");
    return s.step();
}

std::vector<SavedCollection> CollectionRepository::smartCollections() const
{
    std::vector<SavedCollection> out;
    std::lock_guard lock(detail::DatabaseAccess::mutex(db));
    auto* handle = detail::DatabaseAccess::handle(db);
    detail::Statement exists(handle,
        "SELECT 1 FROM sqlite_master WHERE type='table' AND name='smart_collections'");
    if (! exists.step()) return out;
    detail::Statement s(handle,
        "SELECT id,name,filters,created_at,updated_at FROM smart_collections"
        " ORDER BY name COLLATE NOCASE, id");
    while (s.step())
        out.push_back({ s.integer(0), s.text(1), s.text(2), s.integer(3), s.integer(4) });
    return out;
}

int64_t CollectionRepository::createSavedCollection(const juce::String& name, const juce::String& filters)
{
    const auto trimmed = name.trim();
    if (trimmed.isEmpty()) return 0;
    std::lock_guard lock(detail::DatabaseAccess::mutex(db));
    auto* handle = detail::DatabaseAccess::handle(db);
    detail::exec(handle, "BEGIN IMMEDIATE;");
    try
    {
        const auto now = juce::Time::currentTimeMillis();
        detail::Statement s(handle,
            "INSERT OR IGNORE INTO smart_collections(name,filters,created_at,updated_at)"
            " VALUES(?,?,?,?)");
        s.text(1, trimmed); s.text(2, filters); s.integer(3, now); s.integer(4, now);
        s.step();
        if (sqlite3_changes(handle) == 0)
        {
            detail::exec(handle, "ROLLBACK;");
            return 0;
        }
        const auto id = sqlite3_last_insert_rowid(handle);
        detail::exec(handle, "COMMIT;");
        return id;
    }
    catch (...)
    {
        try { detail::exec(handle, "ROLLBACK;"); } catch (...) {}
        return 0;
    }
}

bool CollectionRepository::renameSavedCollection(int64_t id, const juce::String& name)
{
    const auto trimmed = name.trim();
    if (trimmed.isEmpty()) return false;
    std::lock_guard lock(detail::DatabaseAccess::mutex(db));
    auto* handle = detail::DatabaseAccess::handle(db);
    try
    {
        detail::Statement s(handle,
            "UPDATE smart_collections SET name=?, updated_at=? WHERE id=?");
        s.text(1, trimmed); s.integer(2, juce::Time::currentTimeMillis()); s.integer(3, id);
        s.step();
        return sqlite3_changes(handle) > 0;
    }
    catch (...)
    {
        return false;
    }
}

bool CollectionRepository::deleteSavedCollection(int64_t id)
{
    std::lock_guard lock(detail::DatabaseAccess::mutex(db));
    auto* handle = detail::DatabaseAccess::handle(db);
    try
    {
        detail::Statement s(handle, "DELETE FROM smart_collections WHERE id=?");
        s.integer(1, id);
        s.step();
        return sqlite3_changes(handle) > 0;
    }
    catch (...)
    {
        return false;
    }
}

} // namespace sonicator
