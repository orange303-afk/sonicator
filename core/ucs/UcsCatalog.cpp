#include "UcsCatalog.h"
#include <algorithm>
#include <set>
namespace sonicator::ucs {
namespace {
const Entry tableEntries[] {
#include "UcsTable.inc"
};
} // namespace
Catalog::Catalog()
{
    table.assign(std::begin(tableEntries), std::end(tableEntries));
}
const Catalog& Catalog::get()
{
    static const Catalog catalog;
    return catalog;
}
std::optional<Entry> Catalog::find(const juce::String& catId) const
{
    if (catId.isEmpty()) return std::nullopt;
    for (const auto& entry : table)
        if (entry.catId == catId) return entry;
    return std::nullopt;
}
bool Catalog::contains(const juce::String& catId) const
{
    return find(catId).has_value();
}
juce::StringArray Catalog::categories() const
{
    std::set<juce::String> names;
    for (const auto& entry : table) names.insert(entry.category);
    juce::StringArray out;
    for (const auto& name : names) out.add(name);
    return out;
}
std::vector<Entry> Catalog::inCategory(const juce::String& category) const
{
    std::vector<Entry> out;
    for (const auto& entry : table)
        if (entry.category.equalsIgnoreCase(category)) out.push_back(entry);
    return out;
}
juce::String Catalog::label(const juce::String& catId) const
{
    if (catId.isEmpty()) return {};
    if (const auto entry = find(catId))
    {
        // The published subcategory is upper case; the column reads better in title case, and the
        // CatID stays the identity, so this is presentation only.
        auto sub = entry->subCategory.toLowerCase().replace("_", " ");
        if (sub.isNotEmpty()) sub = sub.substring(0, 1).toUpperCase() + sub.substring(1);
        return sub.isNotEmpty() ? entry->category + " / " + sub : entry->category;
    }
    return catId;
}
juce::StringArray Catalog::resolve(const juce::String& query) const
{
    const auto needle = query.trim();
    juce::StringArray out;
    if (needle.isEmpty()) return out;
    // An exact CatID is what a user copies from a file name; it must mean that one entry only.
    for (const auto& entry : table)
        if (entry.catId.equalsIgnoreCase(needle)) { out.add(entry.catId); return out; }
    // A whole category name selects every subcategory: "category:foley" is a browse, not a guess.
    for (const auto& entry : table)
        if (entry.category.equalsIgnoreCase(needle) || entry.catShort.equalsIgnoreCase(needle))
            out.addIfNotAlreadyThere(entry.catId);
    if (! out.isEmpty()) return out;
    for (const auto& entry : table)
        if (entry.category.containsIgnoreCase(needle) || entry.subCategory.containsIgnoreCase(needle))
            out.addIfNotAlreadyThere(entry.catId);
    return out;
}
juce::String Catalog::catIdFromFileName(const juce::String& fileName)
{
    auto name = fileName;
    if (const auto dot = name.lastIndexOfChar('.'); dot > 0) name = name.substring(0, dot);
    // The UCS name is CatID_Description_CreatorID_...; the CatID itself never contains '_'.
    const auto candidate = name.upToFirstOccurrenceOf("_", false, false).trim();
    if (candidate.isEmpty() || candidate.containsChar(' ')) return {};
    return get().contains(candidate) ? candidate : juce::String();
}
} // namespace sonicator::ucs
