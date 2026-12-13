#pragma once
#include "Database.h"
#include <cstdint>

namespace sonicator {

class CatalogSchemaMigrator
{
public:
    explicit CatalogSchemaMigrator(Database& d) : db(d) {}

    void createTables();
    // Refuses a catalog that this build must not touch, without creating, migrating or writing
    // anything. The DAW plug-in calls this instead of createTables(): only the application may
    // migrate the shared catalog, so a plug-in can never make the library unreadable to it.
    void requireCompatibleSchema();
    int schemaVersionOnDisk();
    int64_t dataVersion() const;
    static bool isCatalog(const juce::File&);
    void backupTo(const juce::File& destination);

private:
    Database& db;
};

} // namespace sonicator
