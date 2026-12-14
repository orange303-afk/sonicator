#include <catch2/catch_test_macros.hpp>
#include "core/audio/FormatRegistry.h"
#include "core/audio/SonicatorFormats.h"
#include "core/scanner/FileScanner.h"

namespace {
juce::File fakeFile(const juce::String& name)
{
    return juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile(name);
}
} // namespace

TEST_CASE("FormatRegistry classifies audio, instrument, tracker, disc, and Reason formats", "[formats]")
{
    const auto& registry = sonicator::FormatRegistry::instance();

    SECTION("Indexed PCM/compressed audio extensions")
    {
        for (const char* ext : { "wav", "WAV", "aif", "aiff", "flac", "mp3", "ogg", "ebl", "voc", "caf", "snd",
                                 "iff", "8svx", "16sv", "svx" })
        {
            const auto file = fakeFile(juce::String("sample.") + ext);
            REQUIRE(registry.classify(file) == sonicator::FormatKind::AudioPcm);
            REQUIRE(registry.isIndexedAudioExtension(file));
            REQUIRE_FALSE(registry.isMetadataOnly(file));
            REQUIRE(sonicator::FileScanner::isSupportedFormat(file));
            REQUIRE_FALSE(sonicator::FileScanner::isMetadataOnlyFormat(file));
        }
    }

    SECTION("Metadata-only container and tracker formats")
    {
        struct Case { const char* ext; sonicator::FormatKind kind; };
        const Case cases[] {
            { "sf2", sonicator::FormatKind::SoundFont },
            { "rx2", sonicator::FormatKind::Rex2 },
            { "exs", sonicator::FormatKind::FileInstrument },
            { "nki", sonicator::FormatKind::FileInstrument },
            { "sfz", sonicator::FormatKind::FileInstrument },
            { "krz", sonicator::FormatKind::FileInstrument },
            { "k25", sonicator::FormatKind::FileInstrument },
            { "k26", sonicator::FormatKind::FileInstrument },
            { "xpm", sonicator::FormatKind::FileInstrument },
            { "pgm", sonicator::FormatKind::FileInstrument },
            { "akp", sonicator::FormatKind::FileInstrument },
            { "sxt", sonicator::FormatKind::FileInstrument },
            { "mod", sonicator::FormatKind::Tracker },
            { "xm",  sonicator::FormatKind::Tracker },
            { "s3m", sonicator::FormatKind::Tracker },
            { "xi",  sonicator::FormatKind::Tracker },
            { "mdl", sonicator::FormatKind::Tracker },
            { "669", sonicator::FormatKind::Tracker },
            { "dsm", sonicator::FormatKind::Tracker },
            { "iso", sonicator::FormatKind::DiscImage },
            { "img", sonicator::FormatKind::DiscImage },
            { "bin", sonicator::FormatKind::DiscImage },
            { "cue", sonicator::FormatKind::DiscImage },
            { "mdx", sonicator::FormatKind::ReasonPatch },
            { "repatch", sonicator::FormatKind::ReasonPatch }
        };
        for (const auto& c : cases)
        {
            const auto file = fakeFile(juce::String("asset.") + c.ext);
            REQUIRE(registry.classify(file) == c.kind);
            REQUIRE(registry.isMetadataOnly(file));
            REQUIRE_FALSE(registry.isIndexedAudioExtension(file));
            REQUIRE(sonicator::FileScanner::isMetadataOnlyFormat(file));
            REQUIRE(sonicator::FileScanner::isSupportedFormat(file));
        }
    }

    SECTION("Reason previewable vs indexed parity")
    {
        REQUIRE(registry.isReasonPreviewable(fakeFile("patch.cmb")));
        REQUIRE(registry.isReasonPreviewable(fakeFile("patch.repatch")));
        REQUIRE(registry.isReasonPreviewable(fakeFile("pack.rfl")));
        REQUIRE_FALSE(registry.isReasonPreviewable(fakeFile("doc.mdx")));

        REQUIRE_FALSE(sonicator::FileScanner::isMetadataOnlyFormat(fakeFile("patch.cmb")));
        REQUIRE_FALSE(sonicator::FileScanner::isMetadataOnlyFormat(fakeFile("pack.rfl")));
        REQUIRE(sonicator::FileScanner::isMetadataOnlyFormat(fakeFile("patch.repatch")));
        REQUIRE(sonicator::FileScanner::isMetadataOnlyFormat(fakeFile("doc.mdx")));
    }

    SECTION("Unsupported formats return Unknown")
    {
        for (const char* ext : { "txt", "als", "nks", "exe" })
        {
            const auto file = fakeFile(juce::String("other.") + ext);
            REQUIRE(registry.classify(file) == sonicator::FormatKind::Unknown);
            REQUIRE_FALSE(registry.isMetadataOnly(file));
            REQUIRE_FALSE(registry.isIndexedAudioExtension(file));
            REQUIRE_FALSE(sonicator::FileScanner::isSupportedFormat(file));
        }
    }
}

TEST_CASE("FormatRegistry registers CafAudioFormat ahead of JUCE basic formats and includes EBL/VOC", "[formats]")
{
    juce::AudioFormatManager manager;
    sonicator::registerSonicatorFormats(manager);

    REQUIRE(manager.getNumKnownFormats() >= 3);
    REQUIRE(manager.getKnownFormat(0)->getFormatName().containsIgnoreCase("Core Audio"));

    bool hasEbl = false;
    bool hasVoc = false;
    bool hasMpcSnd = false;
    bool hasIff = false;
    bool hasSniffer = false;
    for (int i = 0; i < manager.getNumKnownFormats(); ++i)
    {
        const auto name = manager.getKnownFormat(i)->getFormatName();
        if (name.containsIgnoreCase("E-MU") || name.containsIgnoreCase("EBL")) hasEbl = true;
        if (name.containsIgnoreCase("VOC") || name.containsIgnoreCase("Creative")) hasVoc = true;
        if (name.containsIgnoreCase("Akai MPC")) hasMpcSnd = true;
        if (name.containsIgnoreCase("IFF")) hasIff = true;
        if (name.containsIgnoreCase("Sniffed")) hasSniffer = true;
    }
    REQUIRE(hasEbl);
    REQUIRE(hasVoc);
    REQUIRE(hasMpcSnd);
    REQUIRE(hasIff);
    REQUIRE(hasSniffer);
    REQUIRE(manager.getKnownFormat(manager.getNumKnownFormats() - 1)->getFormatName().containsIgnoreCase("Sniffed"));
}
