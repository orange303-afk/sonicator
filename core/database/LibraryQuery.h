#pragma once
#include "SampleRecord.h"
#include <cstdint>
#include <vector>
namespace sonicator {
struct Tag
{
    int64_t id = 0;
    juce::String name;
    uint32_t colour = 0xff8a8f9c;
    bool builtin = false;
    int sampleCount = 0;
};
enum class LibrarySort { Name, Format, Duration, Rate, Channels, Status, Type, Bpm, Key, Genre,
                         Size, Created, Category };
struct LibraryFilter
{
    juce::String text;
    juce::String folder;
    std::vector<int64_t> includeTags;
    std::vector<int64_t> excludeTags;
    bool matchAnyTag = false, starredOnly = false, hideDuplicates = false, hideEmpty = false,
         ignoreSymlinks = false, mergeStereoPairs = true;
    // Confirmed program structure, which is independent of tempo: a loop without a known BPM is
    // still a loop. Both on shows every row, unclassified files included; asking for one category
    // shows only that category, and asking for neither leaves the rows that are neither.
    bool showLoops = true, showOneShots = true;
    // Effective Type values (a manual override wins over the analyzer). Empty means every type.
    std::vector<juce::String> types;
    // Effective BPM range; zero means "no bound". An exact tempo is bpmMin == bpmMax. Like the
    // type filter, this narrows the whole catalog before pagination, never one page at a time.
    double bpmMin = 0.0, bpmMax = 0.0;
    // Effective key: a pitch class 0-11 (0 = C) and an optional "major"/"minor" mode. -1 and an
    // empty mode mean "every key".
    int keyTonic = -1;
    juce::String keyMode;
    // Sound Design: UCS CatIDs, empty meaning every category. The Sound Design module fills this
    // from its chip; a `category:` search term narrows the same column from the search field.
    std::vector<juce::String> categories;
    bool showIgnored = false; // reveal rows hidden by ignored_paths; a view toggle, not a filter
    juce::String duplicateHash; // show every member of this byte-identical group
    // Find similar: an explicit, ordered result set shown in the main table. `similarView` is the
    // mode, and it is on before the first ids arrive, so the table stays empty instead of falling
    // back to the whole library. When `idOrder` is not empty only those rows are listed, closest
    // first. `similarOrdered` says the order is the similarity order; a header click in the
    // results clears it and reorders the same rows by that column.
    std::vector<int64_t> idOrder;
    bool similarView = false;
    bool similarOrdered = false;
    LibrarySort sort = LibrarySort::Name;
    bool ascending = true;
    bool isSimilarView() const { return similarView; }
    bool hasTextOrTagFilter() const
    {
        return text.isNotEmpty() || ! includeTags.empty() || ! excludeTags.empty()
            || starredOnly || hideDuplicates || hideEmpty || ignoreSymlinks || ! mergeStereoPairs
            || ! showLoops || ! showOneShots || ! types.empty()
            || bpmMin > 0.0 || bpmMax > 0.0 || keyTonic >= 0 || keyMode.isNotEmpty()
            || ! categories.empty()
            || duplicateHash.isNotEmpty() || similarView;
    }
};
struct LibraryPage
{
    std::vector<SampleRecord> samples;
    int total = 0;
};
struct IgnoredPath
{
    juce::String path;
    bool folder = false;
    int64_t createdAt = 0;
};
// Lock-free matcher shared by the repository, folder tree, file list and scanner.
bool isPathIgnored(const juce::String& path, const std::vector<IgnoredPath>& entries);
} // namespace sonicator
