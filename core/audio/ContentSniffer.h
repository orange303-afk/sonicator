#pragma once
#include "FormatRegistry.h"
#include <juce_audio_formats/juce_audio_formats.h>
#include <cstddef>
#include <cstdint>

namespace sonicator {

enum class SniffedContainer
{
    none,
    wav,
    aiff,
    iff,
    flac,
    wavpack,
    ogg,
    caf,
    voc,
    sf2,
    rex2,
    exs24,
    akp,
    xm,
    xi,
    mdl,
    dsm
};

struct ContentSniffResult
{
    SniffedContainer container = SniffedContainer::none;
    FormatKind kind = FormatKind::Unknown;
    juce::String canonicalFormat;

    bool valid() const noexcept { return container != SniffedContainer::none; }
};

// Inspects up to the first 36 bytes of a file header to identify self-describing audio and
// container formats whose extensions were damaged or omitted (e.g. `.wa_`, `.ex_`, `.mi_`).
// Never guesses raw MP3 frame sync, headerless `.snd`, or ambiguous `FORM/PTCH`.
ContentSniffResult sniffAudioBytes(const uint8_t* data, size_t size);

// Returns true when a file has an empty or unrecognised extension that is not in the non-audio
// sidecar/document blocklist.
bool shouldSniffFileExtension(const juce::File& file);

// Reads at most 36 bytes from `file` and returns the sniffed container/format if recognised.
ContentSniffResult sniffFileContent(const juce::File& file);

// Stateless JUCE AudioFormat registered last so damaged-extension or extensionless PCM/compressed
// files decode through their true container reader without overriding named extensions.
class SniffedAudioFormat final : public juce::AudioFormat
{
public:
    SniffedAudioFormat();
    juce::Array<int> getPossibleSampleRates() override;
    juce::Array<int> getPossibleBitDepths() override;
    bool canDoStereo() override { return true; }
    bool canDoMono() override { return true; }
    bool canHandleFile(const juce::File& file) override;
    juce::AudioFormatReader* createReaderFor(juce::InputStream* sourceStream,
                                             bool deleteStreamIfOpeningFails) override;
    std::unique_ptr<juce::AudioFormatWriter> createWriterFor(
        std::unique_ptr<juce::OutputStream>& streamToWriteTo,
        const juce::AudioFormatWriterOptions& options) override;
};

} // namespace sonicator
