#include "CollectionFilter.h"
#include <algorithm>
#include <cmath>
namespace sonicator {
namespace {
juce::var numberArray(const std::vector<int64_t>& values)
{
    juce::Array<juce::var> out;
    for (const auto value : values) out.add((double) value);
    return juce::var(out);
}
juce::var textArray(const std::vector<juce::String>& values)
{
    juce::Array<juce::var> out;
    for (const auto& value : values) out.add(value);
    return juce::var(out);
}
bool finite(double value) { return std::isfinite(value); }
} // namespace
juce::String librarySortKey(LibrarySort sort)
{
    switch (sort)
    {
        case LibrarySort::Format: return "format";
        case LibrarySort::Duration: return "duration";
        case LibrarySort::Rate: return "rate";
        case LibrarySort::Channels: return "channels";
        case LibrarySort::Status: return "status";
        case LibrarySort::Type: return "type";
        case LibrarySort::Bpm: return "bpm";
        case LibrarySort::Key: return "key";
        case LibrarySort::Genre: return "genre";
        case LibrarySort::Size: return "size";
        case LibrarySort::Created: return "created";
        case LibrarySort::Category: return "category";
        case LibrarySort::Name: break;
    }
    return "name";
}
std::optional<LibrarySort> librarySortFromKey(const juce::String& key)
{
    const auto value = key.trim().toLowerCase();
    if (value == "name") return LibrarySort::Name;
    if (value == "format") return LibrarySort::Format;
    if (value == "duration") return LibrarySort::Duration;
    if (value == "rate") return LibrarySort::Rate;
    if (value == "channels") return LibrarySort::Channels;
    if (value == "status") return LibrarySort::Status;
    if (value == "type") return LibrarySort::Type;
    if (value == "bpm") return LibrarySort::Bpm;
    if (value == "key") return LibrarySort::Key;
    if (value == "genre") return LibrarySort::Genre;
    if (value == "size") return LibrarySort::Size;
    if (value == "created") return LibrarySort::Created;
    if (value == "category") return LibrarySort::Category;
    return std::nullopt;
}
juce::String serializeCollectionFilter(const LibraryFilter& filter)
{
    auto* object = new juce::DynamicObject();
    object->setProperty("text", filter.text);
    object->setProperty("includeTags", numberArray(filter.includeTags));
    object->setProperty("excludeTags", numberArray(filter.excludeTags));
    object->setProperty("matchAnyTag", filter.matchAnyTag);
    object->setProperty("starredOnly", filter.starredOnly);
    object->setProperty("hideEmpty", filter.hideEmpty);
    object->setProperty("ignoreSymlinks", filter.ignoreSymlinks);
    object->setProperty("showLoops", filter.showLoops);
    object->setProperty("showOneShots", filter.showOneShots);
    object->setProperty("types", textArray(filter.types));
    object->setProperty("bpmMin", filter.bpmMin);
    object->setProperty("bpmMax", filter.bpmMax);
    object->setProperty("keyTonic", filter.keyTonic);
    object->setProperty("keyMode", filter.keyMode);
    object->setProperty("categories", textArray(filter.categories));
    object->setProperty("sort", librarySortKey(filter.sort));
    object->setProperty("ascending", filter.ascending);
    return juce::JSON::toString(juce::var(object), false);
}
bool deserializeCollectionFilter(const juce::String& json, LibraryFilter& out)
{
    juce::var parsed;
    if (! juce::JSON::parse(json, parsed)) return false;
    auto* object = parsed.getDynamicObject();
    if (object == nullptr) return false;
    const auto stringProperty = [object](const char* name)
    {
        const auto value = object->getProperty(name);
        return value.isString() ? value.toString() : juce::String();
    };
    const auto boolProperty = [object](const char* name, bool fallback)
    {
        const auto value = object->getProperty(name);
        return value.isBool() ? (bool) value : fallback;
    };
    const auto numberProperty = [object](const char* name, double fallback)
    {
        const auto value = object->getProperty(name);
        return value.isDouble() || value.isInt() || value.isInt64() ? (double) value : fallback;
    };
    const auto readNumbers = [object](const char* name, std::vector<int64_t>& target)
    {
        if (const auto* array = object->getProperty(name).getArray())
        {
            for (const auto& value : *array)
            {
                const auto id = (int64_t) (double) value;
                if (id > 0 && std::find(target.begin(), target.end(), id) == target.end())
                    target.push_back(id);
            }
        }
    };
    const auto readStrings = [object](const char* name, std::vector<juce::String>& target)
    {
        if (const auto* array = object->getProperty(name).getArray())
        {
            for (const auto& value : *array)
            {
                if (! value.isString()) continue;
                const auto text = value.toString().trim();
                if (text.isEmpty()) continue;
                const bool exists = std::any_of(target.begin(), target.end(),
                    [&text](const juce::String& item) { return item.equalsIgnoreCase(text); });
                if (! exists) target.push_back(text);
            }
        }
    };

    LibraryFilter loaded;
    loaded.text = stringProperty("text");
    readNumbers("includeTags", loaded.includeTags);
    readNumbers("excludeTags", loaded.excludeTags);
    loaded.matchAnyTag = boolProperty("matchAnyTag", false);
    loaded.starredOnly = boolProperty("starredOnly", false);
    loaded.hideEmpty = boolProperty("hideEmpty", false);
    loaded.ignoreSymlinks = boolProperty("ignoreSymlinks", false);
    loaded.showLoops = boolProperty("showLoops", true);
    loaded.showOneShots = boolProperty("showOneShots", true);
    readStrings("types", loaded.types);
    readStrings("categories", loaded.categories);
    const auto bpmMin = numberProperty("bpmMin", 0.0);
    const auto bpmMax = numberProperty("bpmMax", 0.0);
    loaded.bpmMin = finite(bpmMin) ? juce::jlimit(0.0, 400.0, bpmMin) : 0.0;
    loaded.bpmMax = finite(bpmMax) ? juce::jlimit(0.0, 400.0, bpmMax) : 0.0;
    const auto tonic = (int) std::lround(numberProperty("keyTonic", -1.0));
    loaded.keyTonic = tonic >= 0 && tonic <= 11 ? tonic : -1;
    const auto mode = stringProperty("keyMode").trim().toLowerCase();
    if (mode == "major" || mode == "minor") loaded.keyMode = mode;
    loaded.sort = librarySortFromKey(stringProperty("sort")).value_or(LibrarySort::Name);
    loaded.ascending = boolProperty("ascending", true);
    out = std::move(loaded);
    return true;
}
} // namespace sonicator
