#pragma once
#include <juce_audio_formats/juce_audio_formats.h>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace sonicator {

// Decoded Amiga IFF 8SVX / 16SV audio data. Channels are deinterleaved; `right` matches `left`
// in size when `channels == 2`.
struct IffAudio
{
    int sampleRate = 0;
    int channels = 1;
    int bitsPerSample = 8;
    int64_t frames = 0;
    int64_t loopStart = 0;
    int64_t loopEnd = 0;
    bool looping = false;
    juce::String name;
    std::vector<float> left, right;
};

struct IffProbeResult
{
    bool isIffAudio = false;
    bool is16Bit = false;
    bool truncated = false;
    juce::String detail;
};

// Inspects an IFF container safely so ContainerValidation can separate valid 8SVX/16SV files,
// truncated audio payloads, and non-audio IFF containers (e.g. ILBM images).
IffProbeResult probeIffFile(const juce::File& file);

// Pure, bounded parser used by IffAudioFormat and tests. Returns false with a human-readable
// reason for malformed or unsupported files; never reads outside `bytes`.
bool decodeIff(const std::vector<std::byte>& bytes, IffAudio& out, juce::String& error);

// Reads Amiga IFF 8SVX (8-bit PCM, Fibonacci/Exponential delta) and 16SV (16-bit BE PCM)
// through JUCE's AudioFormat layer.
class IffAudioFormat final : public juce::AudioFormat
{
public:
    IffAudioFormat();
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
