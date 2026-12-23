#pragma once
#include "play/dsp/PlayTypes.h"
#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_core/juce_core.h>
#include <juce_data_structures/juce_data_structures.h>
#include <vector>

namespace sonicator::play {

struct PlayExtraState
{
    static constexpr int currentVersion = 2;
    static constexpr int defaultWidth = 1140;
    static constexpr int defaultHeight = 740;
    static constexpr int minimumWidth = 940;
    static constexpr int minimumHeight = 620;
    static constexpr int maximumWidth = 1920;
    static constexpr int maximumHeight = 1200;
    static constexpr size_t maxSerializedBytes = 256 * 1024;

    juce::String sourcePath;
    int subIndex = 0;         // program index (SF2/KRZ) or sample slot (tracker)
    int sampleIndex = 0;      // selected zone/sample inside instrument
    juce::String presetName = "Init";
    juce::String browserFolder;
    juce::String browserSearch;
    bool browserStarredOnly = false;
    float browserLibFrac = 0.28f;
    float browserFavFrac = 0.22f;
    bool browserLibCollapsed = false;
    bool browserFavCollapsed = false;
    bool browserHideEmpty = true;
    bool browserHideDuplicates = false;
    bool browserMergeStereoPairs = true;
    bool browserShowLoops = true;
    bool browserShowOneShots = true;
    int browserFileLimit = 500; // 0 = unlimited (infinity); allowed: 100, 500, 1000, 5000, 0
    std::vector<int64_t> browserTags;
    juce::String browserType;
    juce::StringArray browserCategories;
    juce::String browserCategoryLabel;
    int selectedSlice = 0;
    int windowWidth = defaultWidth;
    int windowHeight = defaultHeight;
    int sidebarWidth = 252;

    OneshotMseg mseg;
    EnvelopeCurve singleEnvelope = EnvelopeCurve::makeDefaultOneshot();
    std::vector<int64_t> sliceStarts;
    std::vector<EnvelopeCurve> sliceEnvelopes;

    static int sanitiseFileLimit(int v) noexcept
    {
        if (v <= 0) return 0;
        if (v == 100 || v == 500 || v == 1000 || v == 5000) return v;
        return 500;
    }

    static juce::MemoryBlock serialize(const PlayExtraState& extra, const juce::ValueTree& apvtsState);
    static bool deserialize(const void* data, size_t size,
                            PlayExtraState& outExtra,
                            juce::ValueTree& outApvtsState);
};

} // namespace sonicator::play
