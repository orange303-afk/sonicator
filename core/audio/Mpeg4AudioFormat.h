#pragma once
#include <juce_audio_formats/juce_audio_formats.h>

namespace sonicator {
class Mpeg4AudioFormat final : public juce::AudioFormat
{
public:
    Mpeg4AudioFormat() : AudioFormat("M4A / AAC", ".m4a .aac") {}
    juce::Array<int> getPossibleSampleRates() override { return {}; }
    juce::Array<int> getPossibleBitDepths() override { return {16, 20, 24, 32}; }
    bool canDoStereo() override { return true; }
    bool canDoMono() override { return true; }
    juce::AudioFormatReader* createReaderFor(juce::InputStream*, bool) override;
    std::unique_ptr<juce::AudioFormatWriter> createWriterFor(
        std::unique_ptr<juce::OutputStream>&, const juce::AudioFormatWriterOptions&) override { return {}; }
};
}
