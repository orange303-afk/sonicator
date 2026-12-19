#pragma once
#include "PlayState.h"
#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_core/juce_core.h>
#include <vector>

namespace sonicator::play {

struct PlayPresetEntry
{
    juce::String name;
    juce::File file;
    juce::String modeLabel;
    juce::String sourceName;
};

// Non-destructive JSON preset store under <settingsDir>/play-presets/.
// Original audio and instrument files are never modified.
class PlayPresetStore
{
public:
    explicit PlayPresetStore(juce::File directory);

    const juce::File& directory() const noexcept { return dir; }
    std::vector<PlayPresetEntry> list() const;

    bool save(const juce::String& name,
              const PlayExtraState& extra,
              juce::AudioProcessorValueTreeState& apvts,
              juce::String& error);

    bool load(const juce::File& file,
              PlayExtraState& outExtra,
              juce::AudioProcessorValueTreeState& apvts,
              juce::String& error,
              bool* hadModMatrix = nullptr) const;

    bool remove(const juce::File& file) const;

    static juce::File defaultDirectory(const juce::File& settingsFile);

private:
    juce::File dir;
    static juce::String sanitiseFileName(const juce::String& name);
};

} // namespace sonicator::play
