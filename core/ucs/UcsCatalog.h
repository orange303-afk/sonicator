#pragma once
#include <juce_core/juce_core.h>
#include <optional>
#include <vector>
namespace sonicator::ucs {
// One CatID of the Universal Category System: a category, the subcategory that names the sound,
// and the short form used in file names. The table ships with the application; it is read-only.
struct Entry
{
    juce::String category, subCategory, catId, catShort;
};
// The UCS 8.2.1 vocabulary, 715 CatIDs across 82 categories. The table is public domain and is
// embedded from resources/ucs/ucs_v8.2.1.tsv, so a catalog never depends on a network request.
class Catalog
{
public:
    static const Catalog& get();
    static constexpr const char* version = "8.2.1";
    const std::vector<Entry>& entries() const { return table; }
    std::optional<Entry> find(const juce::String& catId) const;
    // Category names, sorted the way the menu shows them.
    juce::StringArray categories() const;
    // Entries of one category, in table order (which follows the published list).
    std::vector<Entry> inCategory(const juce::String& category) const;
    // "FOLEY / Footsteps" for the library column and menus. An unknown CatID reads as itself, so
    // a catalog written by a newer vocabulary is still shown honestly.
    juce::String label(const juce::String& catId) const;
    // The CatIDs a `category:` query means: an exact CatID, a category or subcategory name, or any
    // category/subcategory whose name contains the text. Empty means the term matches nothing.
    juce::StringArray resolve(const juce::String& query) const;
    // The CatID of a UCS file name: the first underscore-separated field, and only when the table
    // knows it. Anything else returns an empty string, never a guess.
    static juce::String catIdFromFileName(const juce::String& fileName);
    // True when the CatID is exactly one the table lists, in the published spelling.
    bool contains(const juce::String& catId) const;
private:
    Catalog();
    std::vector<Entry> table;
};
} // namespace sonicator::ucs
