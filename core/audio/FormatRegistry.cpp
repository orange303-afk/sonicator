#include "FormatRegistry.h"
#include "Mpeg4AudioFormat.h"
#include "WavPackAudioFormat.h"
#include "ContentSniffer.h"
#include "core/caf/CafAudioFormat.h"
#include "core/emu/EblAudioFormat.h"
#include "core/iff/IffAudioFormat.h"
#include "core/mpc/MpcSndAudioFormat.h"
#include "core/voc/VocAudioFormat.h"

namespace sonicator {
namespace {

juce::String normalizedExtension(const juce::File& file)
{
    auto ext = file.getFileExtension().toLowerCase();
    if (ext.startsWithChar('.')) ext = ext.substring(1);
    return ext;
}

} // namespace

FormatRegistry::FormatRegistry()
{
    entries = {
        {
            "audio-pcm", FormatKind::AudioPcm,
            { "wav", "aif", "aiff", "flac", "wv", "mp3", "m4a", "aac", "ogg", "ebl", "voc", "caf", "snd", "iff", "8svx", "16sv", "svx" },
            true, false, true
        },
        {
            "soundfont", FormatKind::SoundFont,
            { "sf2" },
            true, true, false
        },
        {
            "rex2", FormatKind::Rex2,
            { "rx2" },
            true, true, false
        },
        {
            "file-instrument", FormatKind::FileInstrument,
            { "exs", "nki", "sfz", "krz", "k25", "k26", "xpm", "pgm", "akp", "sxt" },
            true, true, false
        },
        {
            "tracker", FormatKind::Tracker,
            { "mod", "xm", "s3m", "xi", "mdl", "669", "dsm" },
            true, true, false
        },
        {
            "disc-image", FormatKind::DiscImage,
            { "iso", "img", "bin", "cue" },
            true, true, false
        },
        {
            "reason-indexed", FormatKind::ReasonPatch,
            { "mdx", "repatch" },
            true, true, false
        },
        {
            "reason-preview", FormatKind::ReasonPatch,
            { "cmb", "rfl" },
            false, false, false
        }
    };
}

const FormatRegistry& FormatRegistry::instance()
{
    static const FormatRegistry registry;
    return registry;
}

const std::vector<FormatDescriptor>& FormatRegistry::descriptors() const
{
    return entries;
}

const FormatDescriptor* FormatRegistry::descriptorFor(const juce::File& file) const
{
    const auto ext = normalizedExtension(file);
    if (ext.isNotEmpty())
    {
        for (const auto& entry : entries)
        {
            if (entry.extensions.contains(ext, false))
                return &entry;
        }
    }
    const auto sniff = sniffFileContent(file);
    if (sniff.valid())
    {
        for (const auto& entry : entries)
        {
            if (entry.kind == sniff.kind && entry.indexed)
                return &entry;
        }
    }
    return nullptr;
}

FormatKind FormatRegistry::classify(const juce::File& file) const
{
    const auto* desc = descriptorFor(file);
    return desc != nullptr ? desc->kind : FormatKind::Unknown;
}

bool FormatRegistry::isMetadataOnly(const juce::File& file) const
{
    const auto* desc = descriptorFor(file);
    return desc != nullptr && desc->metadataOnly;
}

bool FormatRegistry::isIndexedAudioExtension(const juce::File& file) const
{
    const auto* desc = descriptorFor(file);
    return desc != nullptr && desc->kind == FormatKind::AudioPcm;
}

bool FormatRegistry::isReasonPreviewable(const juce::File& file) const
{
    const auto ext = normalizedExtension(file);
    return ext == "cmb" || ext == "repatch" || ext == "rfl";
}

void FormatRegistry::registerAudioFormats(juce::AudioFormatManager& manager) const
{
    // Sonicator's own readers go in before JUCE's: on macOS registerBasicFormats() also claims
    // `.caf` through CoreAudioFormat, and the catalog must decode the same way on every platform.
    manager.registerFormat(new CafAudioFormat(), false);
    manager.registerFormat(new WavPackAudioFormat(), false);
    manager.registerFormat(new Mpeg4AudioFormat(), false);
    manager.registerBasicFormats();
    manager.registerFormat(new EblAudioFormat(), false);
    manager.registerFormat(new VocAudioFormat(), false);
    manager.registerFormat(new MpcSndAudioFormat(), false);
    manager.registerFormat(new IffAudioFormat(), false);
    manager.registerFormat(new SniffedAudioFormat(), false);
}

} // namespace sonicator
