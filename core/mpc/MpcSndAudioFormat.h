#pragma once
#include <juce_audio_formats/juce_audio_formats.h>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace sonicator {

enum class MpcSndVariant
{
    unknown,
    mpc60,
    mpc3000,
    mpc2000
};

// Decoded Akai MPC .SND sample data. Channels are deinterleaved; `right` matches `left` in size
// when `channels == 2`.
struct MpcSndAudio
{
    MpcSndVariant variant = MpcSndVariant::unknown;
    juce::String name;
    int sampleRate = 0;
    int channels = 0;
    int bitsPerSample = 16;
    int level = 100;
    int tuneTenths = 0;
    bool looping = false;
    int64_t startFrame = 0;
    int64_t endFrame = 0;
    int64_t loopStart = 0;
    int64_t loopEnd = 0;
    std::vector<float> left, right;

    int64_t frames() const noexcept { return (int64_t) left.size(); }
};

struct MpcSndProbe
{
    bool isMpcSnd = false;
    bool isSunNeXt = false;
    bool truncated = false;
    MpcSndVariant variant = MpcSndVariant::unknown;
    juce::String detail;
};

// Inspects a `.snd` file header safely so ContainerValidation can separate valid MPC `.snd`,
// truncated MPC `.snd`, Sun/NeXT `.snd`, and headerless DOS `.snd` files without guessing.
MpcSndProbe probeMpcSndFile(const juce::File& file);

// Pure, bounded parser used by MpcSndAudioFormat and tests. Rejects headerless DOS `.snd`,
// Sun/NeXT `.snd`, and malformed headers without reading past `input`.
bool decodeMpcSnd(const std::vector<std::byte>& input, MpcSndAudio& out, juce::String& error);

// Reads Akai MPC60, MPC3000, and MPC2000/2000XL `.snd` files through JUCE's AudioFormat layer.
class MpcSndAudioFormat final : public juce::AudioFormat
{
public:
    MpcSndAudioFormat();
    juce::Array<int> getPossibleSampleRates() override;
    juce::Array<int> getPossibleBitDepths() override;
    bool canDoStereo() override { return true; }
    bool canDoMono() override { return true; }
    juce::AudioFormatReader* createReaderFor(juce::InputStream* sourceStream,
                                             bool deleteStreamIfOpeningFails) override;
    std::unique_ptr<juce::AudioFormatWriter> createWriterFor(
        std::unique_ptr<juce::OutputStream>& streamToWriteTo,
        const juce::AudioFormatWriterOptions& options) override;
};

} // namespace sonicator
