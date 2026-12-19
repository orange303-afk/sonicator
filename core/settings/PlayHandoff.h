#pragma once
#include <juce_core/juce_core.h>

namespace sonicator::playHandoff {

inline juce::File pendingLoadFile(const juce::File& settingsFile)
{
    return settingsFile.getParentDirectory().getChildFile("play-pending-load.json");
}

inline bool writePendingLoad(const juce::File& settingsFile, const juce::File& sampleFile)
{
    if (! sampleFile.existsAsFile()) return false;
    const auto target = pendingLoadFile(settingsFile);
    target.getParentDirectory().createDirectory();

    auto* obj = new juce::DynamicObject();
    obj->setProperty("path", sampleFile.getFullPathName());
    obj->setProperty("timestampMs", (juce::int64) juce::Time::currentTimeMillis());

    const auto text = juce::JSON::toString(juce::var(obj), false);
    const auto tmp = target.getSiblingFile(target.getFileName() + ".tmp");
    if (! tmp.replaceWithText(text))
        return false;
    if (! tmp.moveFileTo(target))
    {
        tmp.deleteFile();
        return false;
    }
    return true;
}

inline void clearPendingLoad(const juce::File& settingsFile)
{
    const auto target = pendingLoadFile(settingsFile);
    if (target.existsAsFile())
        target.deleteFile();
}

inline juce::File consumePendingLoad(const juce::File& settingsFile, int64_t maxAgeMs = 15000)
{
    const auto target = pendingLoadFile(settingsFile);
    if (! target.existsAsFile()) return {};

    const auto parsed = juce::JSON::parse(target.loadFileAsString());
    target.deleteFile();

    const auto* obj = parsed.getDynamicObject();
    if (obj == nullptr) return {};

    const auto pathStr = obj->getProperty("path").toString();
    const int64_t ts = (int64_t) (juce::int64) obj->getProperty("timestampMs");
    const int64_t age = (int64_t) juce::Time::currentTimeMillis() - ts;
    if (pathStr.isEmpty() || ts <= 0 || age < -5000 || age > maxAgeMs)
        return {};

    juce::File sample(pathStr);
    return sample.existsAsFile() ? sample : juce::File {};
}

} // namespace sonicator::playHandoff
