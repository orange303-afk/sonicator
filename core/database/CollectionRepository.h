#pragma once
#include "Database.h"
#include <cstdint>
#include <vector>

namespace sonicator {

// A named query in the library sidebar. `filters` is the JSON written by
// core/database/CollectionFilter.h; it is never interpreted by the catalog itself.
struct SavedCollection
{
    int64_t id = 0;
    juce::String name;
    juce::String filters;
    int64_t createdAt = 0, updatedAt = 0;
};

class CollectionRepository
{
public:
    explicit CollectionRepository(Database& d) : db(d) {}

    // Smart collections are additive: the table is created by the application and an older
    // catalog without it simply reports none. The plug-in must not migrate the shared catalog.
    bool hasSavedCollections() const;
    std::vector<SavedCollection> smartCollections() const;
    // Returns the new id, or 0 when the name is empty or already exists.
    int64_t createSavedCollection(const juce::String& name, const juce::String& filters);
    // Rename is refused when the name is empty or belongs to another collection.
    bool renameSavedCollection(int64_t id, const juce::String& name);
    bool deleteSavedCollection(int64_t id);

private:
    Database& db;
};

} // namespace sonicator
