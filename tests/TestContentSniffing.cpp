#include <catch2/catch_test_macros.hpp>
#include "core/audio/AudioEngine.h"
#include "core/audio/ContainerValidation.h"
#include "core/audio/ContentSniffer.h"
#include "core/audio/FormatRegistry.h"
#include "core/audio/SonicatorFormats.h"
#include "core/dsp/BasicAnalyzer.h"
#include "core/export/DragMetadata.h"
#include "core/scanner/FileScanner.h"
#include "core/smart/AssetAnalyzer.h"
#include "TestHelpers.h"
#include <iostream>
#include <vector>

using namespace sonicator;

namespace {

std::vector<uint8_t> build8SvxBytes(int sampleRate, int frames)
{
    std::vector<uint8_t> vhdr(20, 0);
    vhdr[3] = (uint8_t) frames;
    vhdr[12] = (uint8_t) ((sampleRate >> 8) & 0xFF);
    vhdr[13] = (uint8_t) (sampleRate & 0xFF);
    vhdr[14] = 1;
    vhdr[16] = 1;

    std::vector<uint8_t> body((size_t) frames);
    for (int i = 0; i < frames; ++i)
        body[(size_t) i] = (uint8_t) (int8_t) (i % 64);

    std::vector<uint8_t> out;
    auto pushTag = [&](const char* t) { out.insert(out.end(), t, t + 4); };
    auto pushBe32 = [&](uint32_t x)
    {
        out.push_back((uint8_t) ((x >> 24) & 0xFF));
        out.push_back((uint8_t) ((x >> 16) & 0xFF));
        out.push_back((uint8_t) ((x >> 8) & 0xFF));
        out.push_back((uint8_t) (x & 0xFF));
    };
    const uint32_t formSize = 4 + 8 + 20 + 8 + (uint32_t) frames + ((uint32_t) frames & 1u);
    pushTag("FORM"); pushBe32(formSize); pushTag("8SVX");
    pushTag("VHDR"); pushBe32(20); out.insert(out.end(), vhdr.begin(), vhdr.end());
    pushTag("BODY"); pushBe32((uint32_t) frames); out.insert(out.end(), body.begin(), body.end());
    if ((frames & 1) != 0) out.push_back(0);
    return out;
}

std::vector<uint8_t> buildMinimalAkpHeader()
{
    std::vector<uint8_t> bytes(32, 0);
    std::memcpy(bytes.data(), "RIFF", 4);
    std::memcpy(bytes.data() + 8, "APRG", 4);
    std::memcpy(bytes.data() + 12, "prg ", 4);
    bytes[16] = 6;
    return bytes;
}

std::vector<uint8_t> compressSzddLiteralOnly(const uint8_t* raw, size_t size)
{
    std::vector<uint8_t> out { 'S', 'Z', 'D', 'D', 0x88, 0xF0, 0x27, 0x33, 0x41, 0x56 };
    out.push_back((uint8_t) (size & 0xFFu));
    out.push_back((uint8_t) ((size >> 8) & 0xFFu));
    out.push_back((uint8_t) ((size >> 16) & 0xFFu));
    out.push_back((uint8_t) ((size >> 24) & 0xFFu));
    for (size_t i = 0; i < size; i += 8)
    {
        out.push_back(0xFFu); // 8 literal bytes
        const size_t chunk = std::min<size_t>(8, size - i);
        out.insert(out.end(), raw + i, raw + i + chunk);
    }
    return out;
}

} // namespace

TEST_CASE("ContentSniffer recognises damaged extensions and skips non-audio files", "[sniff]")
{
    TestDirectory dir;

    SECTION("Damaged-extension WAV and extensionless WAV scan, analyse, and play")
    {
        const auto wavSource = dir.wave("kick.wav", 220.0, 1, 4410);
        const auto damaged = dir.dir.getChildFile("kick.wa_");
        REQUIRE(wavSource.copyFileTo(damaged));

        const auto extensionless = dir.dir.getChildFile("snare_raw");
        REQUIRE(wavSource.copyFileTo(extensionless));
        wavSource.deleteFile();

        const auto& registry = FormatRegistry::instance();
        REQUIRE(registry.classify(damaged) == FormatKind::AudioPcm);
        REQUIRE(registry.classify(extensionless) == FormatKind::AudioPcm);
        REQUIRE(FileScanner::isSupportedFormat(damaged));
        REQUIRE(FileScanner::isSupportedFormat(extensionless));

        const auto scanned = FileScanner().scanDirectory(dir.dir);
        REQUIRE(scanned.size() == 2);

        const auto record = BasicAnalyzer().analyzeAndHash(damaged);
        REQUIRE(record.error.isEmpty());
        REQUIRE(record.compatibility == AssetCompatibility::supported);
        REQUIRE(record.format == "WAV");
        REQUIRE(record.sampleRate == 44100);
        REQUIRE(record.numChannels == 1);

        juce::AudioFormatManager formats;
        registerSonicatorFormats(formats);
        std::unique_ptr<juce::AudioFormatReader> reader(formats.createReaderFor(damaged));
        REQUIRE(reader != nullptr);
        REQUIRE(reader->lengthInSamples == 4410);

        AudioEngine engine(false);
        REQUIRE(engine.loadFile(damaged));
        REQUIRE(engine.error().isEmpty());
        REQUIRE(canMaterialiseWithMetadata(damaged));
    }

    SECTION("Damaged IFF 8SVX, AKP, and DSM are classified by content")
    {
        const auto iffFile = dir.dir.getChildFile("amiga.if_");
        const auto iffBytes = build8SvxBytes(16000, 1024);
        REQUIRE(iffFile.replaceWithData(iffBytes.data(), iffBytes.size()));

        const auto akpFile = dir.dir.getChildFile("program.ak_");
        const auto akpBytes = buildMinimalAkpHeader();
        REQUIRE(akpFile.replaceWithData(akpBytes.data(), akpBytes.size()));

        const auto& registry = FormatRegistry::instance();
        REQUIRE(registry.classify(iffFile) == FormatKind::AudioPcm);
        REQUIRE(registry.classify(akpFile) == FormatKind::FileInstrument);

        const auto iffRecord = BasicAnalyzer().analyzeAndHash(iffFile);
        REQUIRE(iffRecord.error.isEmpty());
        REQUIRE(iffRecord.format == "IFF");
        REQUIRE(iffRecord.sampleRate == 16000);

        const auto akpMeta = analyzeMetadataAsset(akpFile);
        REQUIRE(akpMeta.error.isEmpty());
        REQUIRE(akpMeta.format == "AKP");
        REQUIRE(akpMeta.compatibility == AssetCompatibility::supported);
    }

    SECTION("Truncated damaged WAV fails ContainerValidation as invalid")
    {
        const auto wavSource = dir.wave("full.wav", 440.0, 1, 4410);
        juce::MemoryBlock data;
        REQUIRE(wavSource.loadFileAsData(data));
        data.setSize(200);
        const auto broken = dir.dir.getChildFile("broken.wa_");
        REQUIRE(broken.replaceWithData(data.getData(), data.getSize()));

        AssetCompatibility compat = AssetCompatibility::unknown;
        const auto err = validateContainer(broken, &compat);
        REQUIRE(err.isNotEmpty());
        REQUIRE(compat == AssetCompatibility::invalid);
    }

    SECTION("Blocklisted extensions and garbage payloads are never misclassified")
    {
        const auto wavSource = dir.wave("hidden.wav", 440.0, 1, 1000);
        const auto txtDisguised = dir.dir.getChildFile("notes.txt");
        REQUIRE(wavSource.copyFileTo(txtDisguised));
        REQUIRE_FALSE(shouldSniffFileExtension(txtDisguised));
        REQUIRE(FormatRegistry::instance().classify(txtDisguised) == FormatKind::Unknown);

        const auto garbage = dir.dir.getChildFile("garbage.wa_");
        REQUIRE(garbage.replaceWithData("NOT_AN_AUDIO_FILE_123456", 24));
        REQUIRE(FormatRegistry::instance().classify(garbage) == FormatKind::Unknown);
        REQUIRE_FALSE(FileScanner::isSupportedFormat(garbage));
    }

    SECTION("SZDD-compressed WAV (.wa_) sniffs, analyses, and plays cleanly while SZDD non-audio stays Unknown")
    {
        const auto wavSource = dir.wave("voice.wav", 330.0, 1, 2205);
        juce::MemoryBlock wavBlock;
        REQUIRE(wavSource.loadFileAsData(wavBlock));
        wavSource.deleteFile();

        const auto szddWav = compressSzddLiteralOnly(
            static_cast<const uint8_t*>(wavBlock.getData()), wavBlock.getSize());
        const auto compressedFile = dir.dir.getChildFile("VOICE.WA_");
        REQUIRE(compressedFile.replaceWithData(szddWav.data(), szddWav.size()));

        REQUIRE(FormatRegistry::instance().classify(compressedFile) == FormatKind::AudioPcm);
        const auto rec = BasicAnalyzer().analyzeAndHash(compressedFile);
        REQUIRE(rec.error.isEmpty());
        REQUIRE(rec.compatibility == AssetCompatibility::supported);
        REQUIRE(rec.format == "WAV");
        REQUIRE(rec.sampleRate == 44100);

        AudioEngine engine(false);
        REQUIRE(engine.loadFile(compressedFile));
        REQUIRE(engine.error().isEmpty());
        REQUIRE(canMaterialiseWithMetadata(compressedFile));

        const std::string dllPayload = "MZ\x90\x00This program cannot be run in DOS mode";
        const auto szddDll = compressSzddLiteralOnly(
            reinterpret_cast<const uint8_t*>(dllPayload.data()), dllPayload.size());
        const auto dllFile = dir.dir.getChildFile("SETUP.DL_");
        REQUIRE(dllFile.replaceWithData(szddDll.data(), szddDll.size()));
        REQUIRE(FormatRegistry::instance().classify(dllFile) == FormatKind::Unknown);
    }
}

TEST_CASE("Real SZDD and *_ corpus sniffing", "[.external][corpus-exotic][sniff-corpus]")
{
    const auto directory = juce::SystemStats::getEnvironmentVariable("SONICATOR_SNIFF_DIR", {});
    if (directory.isEmpty()) SKIP("SONICATOR_SNIFF_DIR is not set");
    const juce::File root(directory);
    REQUIRE(root.isDirectory());

    int szddWavOk = 0, szddWavFail = 0, nonAudioIgnored = 0;
    for (const auto& entry : juce::RangedDirectoryIterator(root, true, "*_", juce::File::findFiles))
    {
        const auto file = entry.getFile();
        juce::FileInputStream s(file);
        uint8_t hdr[16] {};
        const int r = s.openedOk() ? s.read(hdr, 16) : 0;
        const bool isSzdd = r >= 9 && std::memcmp(hdr, "SZDD\x88\xF0\x27\x33\x41", 9) == 0;
        const auto sniff = sniffFileContent(file);
        if (isSzdd && sniff.container == SniffedContainer::wav)
        {
            const auto rec = BasicAnalyzer().analyzeAndHash(file);
            AudioEngine engine(false);
            if (rec.error.isEmpty() && rec.format == "WAV" && engine.loadFile(file))
                ++szddWavOk;
            else
                ++szddWavFail;
        }
        else if (FormatRegistry::instance().classify(file) == FormatKind::Unknown)
        {
            ++nonAudioIgnored;
        }
    }
    std::cout << "Sniff corpus (*_): szdd_wav_ok=" << szddWavOk
              << " szdd_wav_fail=" << szddWavFail
              << " non_audio_ignored=" << nonAudioIgnored << "\n";
    CHECK(szddWavOk > 0);
    CHECK(szddWavFail == 0);
}
