#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>
#include "core/akai/AkpInstrument.h"
#include "core/akai/AkpProgram.h"
#include "core/audio/AudioEngine.h"
#include "core/export/RiffChunks.h"
#include "core/sampler/FileInstrument.h"
#include "core/smart/AssetAnalyzer.h"
#include "TestHelpers.h"
#include <cstring>
#include <iostream>
#include <vector>

using namespace sonicator;

namespace {

void appendU32Le(std::vector<uint8_t>& out, uint32_t v)
{
    out.push_back((uint8_t) (v & 0xFFu));
    out.push_back((uint8_t) ((v >> 8) & 0xFFu));
    out.push_back((uint8_t) ((v >> 16) & 0xFFu));
    out.push_back((uint8_t) ((v >> 24) & 0xFFu));
}

void appendChunk(std::vector<uint8_t>& out, const char* id4, const std::vector<uint8_t>& payload)
{
    out.insert(out.end(), id4, id4 + 4);
    appendU32Le(out, (uint32_t) payload.size());
    out.insert(out.end(), payload.begin(), payload.end());
    if ((payload.size() & 1u) != 0)
        out.push_back(0);
}

std::vector<uint8_t> makeZonePayload(const char* sampleName, uint8_t velLow, uint8_t velHigh,
                                     int8_t fine, int8_t semi, int8_t pan,
                                     uint8_t playbackMode, int8_t level, uint8_t keyTrack)
{
    std::vector<uint8_t> z(48, 0);
    const size_t len = std::min<size_t>(20, std::strlen(sampleName));
    z[1] = (uint8_t) len;
    std::memcpy(z.data() + 2, sampleName, len);
    z[34] = velLow;
    z[35] = velHigh;
    z[36] = (uint8_t) fine;
    z[37] = (uint8_t) semi;
    z[39] = (uint8_t) pan;
    z[40] = playbackMode;
    z[42] = (uint8_t) level;
    z[43] = keyTrack;
    return z;
}

std::vector<uint8_t> makeKlocPayload(uint8_t lowKey, uint8_t highKey, int8_t semi, int8_t fine)
{
    std::vector<uint8_t> k(16, 0);
    k[4] = lowKey;
    k[5] = highKey;
    k[6] = (uint8_t) semi;
    k[7] = (uint8_t) fine;
    return k;
}

std::vector<std::byte> wrapAkp(const std::vector<uint8_t>& body, bool zeroOuterSize = true)
{
    std::vector<uint8_t> full;
    full.insert(full.end(), { 'R', 'I', 'F', 'F' });
    appendU32Le(full, zeroOuterSize ? 0u : (uint32_t) (4 + body.size()));
    full.insert(full.end(), { 'A', 'P', 'R', 'G' });
    full.insert(full.end(), body.begin(), body.end());
    std::vector<std::byte> out(full.size());
    std::memcpy(out.data(), full.data(), full.size());
    return out;
}

void writeSmplChunk(const juce::File& wav, uint32_t unityNote, uint32_t loopStart, uint32_t loopEndInclusive)
{
    std::vector<uint8_t> smpl(60, 0);
    auto put32 = [&](size_t o, uint32_t v)
    {
        smpl[o + 0] = (uint8_t) (v & 0xFFu);
        smpl[o + 1] = (uint8_t) ((v >> 8) & 0xFFu);
        smpl[o + 2] = (uint8_t) ((v >> 16) & 0xFFu);
        smpl[o + 3] = (uint8_t) ((v >> 24) & 0xFFu);
    };
    put32(12, unityNote);
    put32(28, 1); // 1 loop
    put32(44, loopStart);
    put32(48, loopEndInclusive);
    juce::MemoryBlock block(smpl.data(), smpl.size());
    REQUIRE(riff::insertOrReplaceChunk(wav, "smpl", block));
}

} // namespace

TEST_CASE("Akai S5000/S6000 AKP parser and FileInstrument loader", "[akp]")
{
    TestDirectory dir;

    SECTION("Parses RIFF APRG with zero outer RIFF size, keygroups, velocity zones, and WAV smpl")
    {
        const auto s1 = dir.wave("Samples/PIANO_C3.wav", 261.63, 1, 2000);
        const auto s2 = dir.wave("Samples/PIANO_FF.wav", 523.25, 1, 2000);
        writeSmplChunk(s1, 60, 100, 1500);

        std::vector<uint8_t> body;
        appendChunk(body, "prg ", { 0, 5, 2, 0, 0, 0 });
        appendChunk(body, "tune", { 0, (uint8_t) (int8_t) 1, (uint8_t) (int8_t) 25 });

        std::vector<uint8_t> kg1;
        appendChunk(kg1, "kloc", makeKlocPayload(36, 71, -1, 0));
        appendChunk(kg1, "zone", makeZonePayload("PIANO_C3", 1, 90, -10, 0, -25, 0, 0, 1));
        appendChunk(kg1, "zone", makeZonePayload("PIANO_FF", 91, 127, 0, 0, 25, 4, -50, 1));
        appendChunk(body, "kgrp", kg1);

        const auto bytes = wrapAkp(body, true);
        const auto akpFile = dir.dir.getChildFile("Grand.akp");
        REQUIRE(akpFile.replaceWithData(bytes.data(), bytes.size()));

        REQUIRE(isAkpFile(akpFile));
        const auto meta = analyzeMetadataAsset(akpFile);
        REQUIRE(meta.error.isEmpty());
        REQUIRE(meta.format == "AKP");
        REQUIRE(meta.compatibility == AssetCompatibility::supported);

        FileInstrument inst;
        juce::String error;
        REQUIRE(loadFileInstrument(akpFile, FileInstrumentFormat::akp, inst, error));
        REQUIRE(inst.zones.size() == 2);
        REQUIRE(inst.zones[0].keyLow == 36);
        REQUIRE(inst.zones[0].keyHigh == 71);
        REQUIRE(inst.zones[0].velocityLow == 1);
        REQUIRE(inst.zones[0].velocityHigh == 90);
        REQUIRE(inst.zones[0].rootKey == 60);
        REQUIRE(inst.zones[0].looping);
        REQUIRE(inst.zones[0].loopStart == 100);
        REQUIRE(inst.zones[0].loopEnd == 1501);
        REQUIRE(inst.zones[0].tuningCents == Catch::Approx(15.0)); // +100+25 -100 -10
        REQUIRE(inst.zones[0].pan == Catch::Approx(-0.5));

        REQUIRE(inst.zones[1].oneShot);
        REQUIRE_FALSE(inst.zones[1].looping);
        REQUIRE(inst.zones[1].attenuationDb > 5.0);

        AudioEngine engine(false);
        REQUIRE(engine.loadFile(akpFile));
        REQUIRE(engine.isExternalInstrumentMode());
    }

    SECTION("Missing sample marks partial and ambiguous basename is refused")
    {
        dir.wave("PackA/SNARE.wav", 200.0, 1, 500);
        dir.wave("PackB/SNARE.wav", 220.0, 1, 500);
        dir.wave("KICK.wav", 80.0, 1, 500);

        std::vector<uint8_t> body;
        std::vector<uint8_t> kg;
        appendChunk(kg, "kloc", makeKlocPayload(36, 36, 0, 0));
        appendChunk(kg, "zone", makeZonePayload("KICK", 1, 127, 0, 0, 0, 4, 0, 0));
        appendChunk(kg, "zone", makeZonePayload("SNARE", 1, 127, 0, 0, 0, 4, 0, 0));
        appendChunk(kg, "zone", makeZonePayload("MISSING_HAT", 1, 127, 0, 0, 0, 4, 0, 0));
        appendChunk(body, "kgrp", kg);

        const auto bytes = wrapAkp(body, true);
        const auto akpFile = dir.dir.getChildFile("Kit.akp");
        REQUIRE(akpFile.replaceWithData(bytes.data(), bytes.size()));

        FileInstrument inst;
        juce::String error;
        REQUIRE(loadFileInstrument(akpFile, FileInstrumentFormat::akp, inst, error));
        REQUIRE(inst.partial);
        REQUIRE(inst.zones.size() == 1);
        REQUIRE(inst.warnings.joinIntoString("\n").containsIgnoreCase("Ambiguous"));
        REQUIRE(inst.warnings.joinIntoString("\n").containsIgnoreCase("MISSING_HAT"));
    }
}

TEST_CASE("Real Akai AKP corpus parses and loads read-only", "[.external][corpus-exotic][akp-corpus]")
{
    const auto directory = juce::SystemStats::getEnvironmentVariable("SONICATOR_AKP_DIR", {});
    if (directory.isEmpty()) SKIP("SONICATOR_AKP_DIR is not set");
    const juce::File root(directory);
    REQUIRE(root.isDirectory());

    std::vector<juce::File> files;
    for (const auto& entry : juce::RangedDirectoryIterator(root, true, "*.akp;*.AKP", juce::File::findFiles))
        files.push_back(entry.getFile());
    std::sort(files.begin(), files.end(), [](const auto& a, const auto& b) { return a.getFullPathName() < b.getFullPathName(); });

    int parsedOk = 0, loadedFull = 0, loadedPartial = 0, failed = 0, totalZones = 0;
    juce::StringArray failures;
    for (size_t idx = 0; idx < files.size(); ++idx)
    {
        const auto& file = files[idx];
        REQUIRE(isAkpFile(file));
        juce::MemoryBlock block;
        REQUIRE(file.loadFileAsData(block));
        const auto* begin = static_cast<const std::byte*>(block.getData());
        std::vector<std::byte> bytes(begin, begin + block.getSize());

        AkpProgramData parsed;
        juce::String parseErr;
        if (parseAkp(bytes, file.getFileNameWithoutExtension(), parsed, parseErr))
        {
            ++parsedOk;
            totalZones += (int) parsed.zones.size();
        }
        else if (failures.size() < 20)
        {
            failures.add("parse " + file.getFileName() + ": " + parseErr);
        }

        // Load a representative spread (every 10th file = ~240 programs) with full WAV decode.
        if (idx % 10 == 0)
        {
            FileInstrument inst;
            juce::String loadErr;
            if (loadFileInstrument(file, FileInstrumentFormat::akp, inst, loadErr))
            {
                if (inst.partial) ++loadedPartial;
                else ++loadedFull;
            }
            else
            {
                ++failed;
                if (failures.size() < 20)
                    failures.add("load " + file.getFileName() + ": " + loadErr);
            }
        }
    }
    std::cout << "AKP corpus: files=" << files.size()
              << " parsed=" << parsedOk
              << " totalParsedZones=" << totalZones
              << " sampledLoadsFull=" << loadedFull
              << " sampledLoadsPartial=" << loadedPartial
              << " sampledLoadsFailed=" << failed << "\n";
    for (const auto& f : failures) std::cout << "  INFO: " << f << "\n";

    REQUIRE_FALSE(files.empty());
    CHECK(parsedOk == (int) files.size());
    CHECK(loadedFull + loadedPartial > 0);
}
