#include <catch2/catch_test_macros.hpp>
#include "core/audio/FormatRegistry.h"
#include "core/audio/SonicatorFormats.h"
#include "core/scanner/FileScanner.h"
#include "core/dsp/BasicAnalyzer.h"
#include "core/smart/RhythmCandidates.h"
#include "play/dsp/PlayAssetLoader.h"
#include "TestHelpers.h"
#include <wavpack.h>
#include <cstring>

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
        for (const char* ext : { "wav", "WAV", "aif", "aiff", "flac", "wv", "WV", "mp3", "ogg", "ebl", "voc", "caf", "snd",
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

TEST_CASE("WavPack streams PCM and float, seeks and rejects incomplete headers", "[formats][wavpack]")
{
    TestDirectory t;
    juce::AudioFormatManager manager;
    sonicator::registerSonicatorFormats(manager);
    const auto file = t.dir.getChildFile("test.WV");
    REQUIRE(file.replaceWithText("wvpk"));
    REQUIRE(manager.createReaderFor(file) == nullptr);

    for (const int bits : { 16, 24, 32 })
    {
        CAPTURE(bits);
        const int channels = bits == 16 ? 1 : 2;
        juce::MemoryBlock bytes;
        const auto append = [](void* id, void* data, int32_t size)
        {
            static_cast<juce::MemoryBlock*>(id)->append(data, (size_t) size);
            return 1;
        };
        std::unique_ptr<WavpackContext, decltype(&WavpackCloseFile)> encoder(
            WavpackOpenFileOutput(append, &bytes, nullptr), WavpackCloseFile);
        REQUIRE(encoder);
        WavpackConfig config {};
        config.sample_rate = 48000;
        config.num_channels = channels;
        config.channel_mask = channels == 1 ? 4 : 3;
        config.bits_per_sample = bits;
        config.bytes_per_sample = bits / 8;
        config.float_norm_exp = bits == 32 ? 127 : 0;
        constexpr int frames = 50000;
        REQUIRE(WavpackSetConfiguration(encoder.get(), &config, frames));
        REQUIRE(WavpackPackInit(encoder.get()));
        std::vector<int32_t> samples((size_t) frames * channels);
        for (int i = 0; i < frames * channels; ++i)
        {
            const int amplitude = i % 127 - 63;
            if (bits == 32)
            {
                const float value = (float) amplitude / 128.0f;
                std::memcpy(&samples[(size_t) i], &value, sizeof(value));
            }
            else samples[(size_t) i] = amplitude * (1 << (bits - 8));
        }
        REQUIRE(WavpackPackSamples(encoder.get(), samples.data(), frames));
        REQUIRE(WavpackFlushSamples(encoder.get()));
        REQUIRE(file.replaceWithData(bytes.getData(), bytes.getSize()));
        REQUIRE(sonicator::hasDecodableAudioExtension("WV"));
        const auto record = sonicator::BasicAnalyzer().analyze(file);
        REQUIRE(record.error.isEmpty());
        CHECK(record.format == "WV");
        CHECK(record.bitsPerSample == bits);
        CHECK(record.numChannels == channels);
        sonicator::play::PlayLoadRequest request;
        request.file = file;
        request.useCatalog = false;
        const auto loaded = sonicator::play::PlayAssetLoader::loadSynchronously(request);
        REQUIRE(loaded.ok);
        REQUIRE(loaded.asset->primaryAudio);
        CHECK(loaded.asset->primaryAudio->frames == frames);
        CHECK(loaded.asset->primaryAudio->floatingPoint == (bits == 32));
        const auto correction = t.dir.getChildFile("test.wvc");
        REQUIRE(correction.replaceWithData(bytes.getData(), bytes.getSize()));
        CHECK_FALSE(sonicator::FileScanner::isSupportedFormat(correction));
        std::unique_ptr<juce::AudioFormatReader> reader(manager.createReaderFor(file));
        REQUIRE(reader);
        CHECK(reader->lengthInSamples == frames);
        CHECK(reader->sampleRate == 48000);
        CHECK(reader->usesFloatingPointData == (bits == 32));
        CHECK(reader->numChannels == (unsigned) channels);
        juce::AudioBuffer<float> audio(channels, 5000);
        for (const int pos : { 0, 48000, 127 })
        {
            REQUIRE(reader->read(&audio, 0, 5000, pos, true, true));
            for (int ch = 0; ch < channels; ++ch)
                for (int i : { 0, 1, 1999, 2000, 4096, 4999 })
                {
                    const auto value = ((pos + i) * channels + ch) % 127 - 63;
                    CHECK(std::abs(audio.getSample(ch, i) - (pos + i < frames ? (float) value / 128.0f : 0.0f)) < 1e-6f);
                }
        }
    }
}
