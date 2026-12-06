#pragma once
#include "LibraryQuery.h"
#include <optional>
namespace sonicator {
// A saved collection stores the search text and the narrowing filters. It does not store the
// folder, a byte-identical group or a similarity result: those describe one moment in one view,
// while a collection is a query that stays meaningful as the catalog grows.
juce::String serializeCollectionFilter(const LibraryFilter&);

// Reads a stored filter into a fresh LibraryFilter. Malformed JSON, wrong types and out-of-range
// values are ignored; the return value is false only when the text is not a JSON object at all.
// The folder, duplicate group and similarity fields are always left empty.
bool deserializeCollectionFilter(const juce::String& json, LibraryFilter& out);

// Stable names for the JSON, so a stored collection survives a reordering of the enum.
juce::String librarySortKey(LibrarySort);
std::optional<LibrarySort> librarySortFromKey(const juce::String&);
} // namespace sonicator
