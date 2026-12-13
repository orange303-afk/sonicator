#pragma once
#include <juce_audio_formats/juce_audio_formats.h>
#include <vector>

namespace sonicator {

enum class FormatKind
{
    AudioPcm,
    SoundFont,
    Rex2,
    FileInstrument,
    Tracker,
    DiscImage,
    ReasonPatch,
    Unknown
};

struct FormatDescriptor
{
    juce::String id;
    FormatKind kind = FormatKind::Unknown;
    juce::StringArray extensions;
    bool indexed = false;
    bool metadataOnly = false;
    bool audioDecodable = false;
};

class FormatRegistry
{
public:
    static const FormatRegistry& instance();

    const std::vector<FormatDescriptor>& descriptors() const;
    FormatKind classify(const juce::File& file) const;
    const FormatDescriptor* descriptorFor(const juce::File& file) const;

    bool isMetadataOnly(const juce::File& file) const;
    bool isIndexedAudioExtension(const juce::File& file) const;
    bool isReasonPreviewable(const juce::File& file) const;

    void registerAudioFormats(juce::AudioFormatManager& manager) const;

private:
    FormatRegistry();
    std::vector<FormatDescriptor> entries;
};

} // namespace sonicator
