#include <catch2/catch_test_macros.hpp>
#include "core/audio/AudioEngine.h"
#include "core/reason/SxtProgram.h"
#include "core/sampler/FileInstrument.h"
#include "core/smart/AssetAnalyzer.h"
#include "TestHelpers.h"
#include <cstring>
#include <iostream>
#include <vector>

using namespace sonicator;

namespace {

void pushBe32(std::vector<uint8_t>& out, uint32_t v)
{
    out.push_back((uint8_t) ((v >> 24) & 0xFFu));
    out.push_back((uint8_t) ((v >> 16) & 0xFFu));
    out.push_back((uint8_t) ((v >> 8) & 0xFFu));
    out.push_back((uint8_t) (v & 0xFFu));
}

void pushChunk(std::vector<uint8_t>& out, const char* id4, const std::vector<uint8_t>& payload)
{
    out.insert(out.end(), id4, id4 + 4);
    pushBe32(out, (uint32_t) payload.size());
    out.insert(out.end(), payload.begin(), payload.end());
    if ((payload.size() & 1u) != 0)
        out.push_back(0);
}

std::vector<uint8_t> makeLenStr(const juce::String& s)
{
    std::vector<uint8_t> out;
    const auto utf8 = s.toUTF8();
    const uint32_t len = (uint32_t) std::strlen(utf8);
    pushBe32(out, len);
    out.insert(out.end(), utf8.getAddress(), utf8.getAddress() + len);
    return out;
}

std::vector<uint8_t> buildSxt(const juce::String& patchName,
                              const std::vector<std::vector<uint8_t>>& refePayloads,
                              const std::vector<uint8_t>& bodyPayload)
{
    std::vector<uint8_t> ptchBody;
    pushChunk(ptchBody, "DESC", makeLenStr(patchName));

    std::vector<uint8_t> refsBody;
    refsBody.insert(refsBody.end(), { 'R', 'E', 'F', 'S' });
    for (const auto& refe : refePayloads)
        pushChunk(refsBody, "REFE", refe);
    pushChunk(ptchBody, "FORM", refsBody);

    pushChunk(ptchBody, "BODY", bodyPayload);

    std::vector<uint8_t> full;
    full.insert(full.end(), { 'F', 'O', 'R', 'M' });
    pushBe32(full, (uint32_t) (4 + ptchBody.size()));
    full.insert(full.end(), { 'P', 'T', 'C', 'H' });
    full.insert(full.end(), ptchBody.begin(), ptchBody.end());
    return full;
}

} // namespace

TEST_CASE("Reason NN-XT SXT parser and FileInstrument loader", "[sxt]")
{
    TestDirectory dir;

    SECTION("Resolves relative REFS samples and splits filename note multisamples automatically")
    {
        dir.wave("_samples/Piano_C2.wav", 130.81, 1, 1000);
        dir.wave("_samples/Piano_C4.wav", 261.63, 1, 1000);

        const auto bytes = buildSxt(
            "Acoustic Piano",
            { makeLenStr("_samples/Piano_C2.wav"), makeLenStr("Piano_C4.wav") },
            { 0x01, 0x02, 0x03, 0x04 });

        const auto sxtFile = dir.dir.getChildFile("Patches/Piano.sxt");
        sxtFile.getParentDirectory().createDirectory();
        REQUIRE(sxtFile.replaceWithData(bytes.data(), bytes.size()));

        REQUIRE(isSxtFile(sxtFile));
        const auto meta = analyzeMetadataAsset(sxtFile);
        REQUIRE(meta.error.isEmpty());
        REQUIRE(meta.format == "SXT");
        REQUIRE(meta.compatibility == AssetCompatibility::supported);

        FileInstrument inst;
        juce::String error;
        REQUIRE(loadFileInstrument(sxtFile, FileInstrumentFormat::sxt, inst, error));
        REQUIRE(inst.name == "Acoustic Piano");
        REQUIRE(inst.zones.size() == 2);
        // C2 = 36, C4 = 60 -> midpoint = 48 -> [0..48] and [49..127]
        REQUIRE(inst.zones[0].rootKey == 36);
        REQUIRE(inst.zones[0].keyLow == 0);
        REQUIRE(inst.zones[0].keyHigh == 48);
        REQUIRE(inst.zones[1].rootKey == 60);
        REQUIRE(inst.zones[1].keyLow == 49);
        REQUIRE(inst.zones[1].keyHigh == 127);

        AudioEngine engine(false);
        REQUIRE(engine.loadFile(sxtFile));
        REQUIRE(engine.isExternalInstrumentMode());
    }

    SECTION("Structured ZONE BODY chunks preserve exact ranges and drum kit fallback maps chromatically")
    {
        dir.wave("Kick.wav", 70.0, 1, 800);
        dir.wave("Snare.wav", 200.0, 1, 800);

        std::vector<uint8_t> body;
        std::vector<uint8_t> z0(14, 0);
        z0[3] = 0; z0[4] = 36; z0[5] = 36; z0[6] = 36; z0[7] = 1; z0[8] = 127; z0[9] = 1;
        pushChunk(body, "ZONE", z0);

        std::vector<uint8_t> z1(14, 0);
        z1[3] = 1; z1[4] = 38; z1[5] = 38; z1[6] = 38; z1[7] = 1; z1[8] = 127; z1[9] = 1;
        pushChunk(body, "ZONE", z1);

        const auto bytes = buildSxt("Drum Kit",
                                    { makeLenStr("Kick.wav"), makeLenStr("Snare.wav") },
                                    body);
        const auto sxtFile = dir.dir.getChildFile("Kit.sxt");
        REQUIRE(sxtFile.replaceWithData(bytes.data(), bytes.size()));

        FileInstrument inst;
        juce::String error;
        REQUIRE(loadFileInstrument(sxtFile, FileInstrumentFormat::sxt, inst, error));
        REQUIRE(inst.zones.size() == 2);
        REQUIRE(inst.zones[0].keyLow == 36);
        REQUIRE(inst.zones[0].keyHigh == 36);
        REQUIRE(inst.zones[0].oneShot);
        REQUIRE(inst.zones[1].keyLow == 38);
        REQUIRE(inst.zones[1].keyHigh == 38);
    }

    SECTION("ReFill-only patch fails honestly with ReFill message")
    {
        auto refe = makeLenStr("Factory Sound Bank.rfl");
        const auto extra = makeLenStr("Piano/C3.wav");
        refe.insert(refe.end(), extra.begin(), extra.end());

        const auto bytes = buildSxt("Locked Patch", { refe }, { 0x00 });
        const auto sxtFile = dir.dir.getChildFile("Locked.sxt");
        REQUIRE(sxtFile.replaceWithData(bytes.data(), bytes.size()));

        FileInstrument inst;
        juce::String error;
        REQUIRE_FALSE(loadFileInstrument(sxtFile, FileInstrumentFormat::sxt, inst, error));
        REQUIRE(error.containsIgnoreCase("ReFill"));
    }

    SECTION("Ambiguous sample basename is refused rather than guessing")
    {
        dir.wave("KitA/Hat.wav", 800.0, 1, 400);
        dir.wave("KitB/Hat.wav", 900.0, 1, 400);

        const auto bytes = buildSxt("Ambiguous", { makeLenStr("Hat.wav") }, { 0x00 });
        const auto sxtFile = dir.dir.getChildFile("Ambiguous.sxt");
        REQUIRE(sxtFile.replaceWithData(bytes.data(), bytes.size()));

        FileInstrument inst;
        juce::String error;
        REQUIRE_FALSE(loadFileInstrument(sxtFile, FileInstrumentFormat::sxt, inst, error));
        REQUIRE(error.containsIgnoreCase("Ambiguous"));
    }

    SECTION("Real NN-XT binary BODY 241-byte zone records and multi-segment REFE paths")
    {
        dir.wave("PACK_SOUNDS/DRUMS/Cymbal_1.wav", 500.0, 1, 600);
        dir.wave("PACK_SOUNDS/BASS/Bass_C2.wav", 130.81, 1, 600);

        auto makeSegRefe = [](std::initializer_list<const char*> segs)
        {
            std::vector<uint8_t> out;
            pushBe32(out, (uint32_t) segs.size());
            for (const char* seg : segs)
            {
                const auto s = makeLenStr(seg);
                out.insert(out.end(), s.begin(), s.end());
            }
            return out;
        };

        auto r0 = makeSegRefe({ "PACK_SOUNDS", "DRUMS", "Cymbal_1.wav" });
        const auto r0Full = makeSegRefe({ "My Computer", "Disk (F_)", "PACK", "PACK_SOUNDS", "DRUMS", "Cymbal_1.wav" });
        r0.insert(r0.end(), r0Full.begin(), r0Full.end());
        auto r1 = makeSegRefe({ "PACK_SOUNDS", "BASS", "Bass_C2.wav" });

        // Build real NN-XT BODY: header + 0xbc 0x02 0x02 0x00 0x00 + numZones(2) + 2*241 bytes + 2*11 byte bindings
        std::vector<uint8_t> body(21, 0);
        body.push_back(0xBC); body.push_back(0x02); body.push_back(0x02);
        body.push_back(0x00); body.push_back(0x00);
        pushBe32(body, 2);

        auto pushZoneRec = [&](uint8_t kl, uint8_t kh, uint8_t vl, uint8_t vh, uint8_t rk)
        {
            std::vector<uint8_t> rec(241, 0);
            rec[4] = kl; rec[5] = kh; rec[6] = vl; rec[7] = vh; rec[8] = rk;
            body.insert(body.end(), rec.begin(), rec.end());
        };
        pushZoneRec(36, 36, 1, 127, 36);
        pushZoneRec(48, 72, 10, 120, 60);

        auto pushBinding = [&](uint32_t refIdx)
        {
            body.push_back(0x01);
            body.push_back(0xBC); body.push_back(0x04);
            body.push_back(0x01); body.push_back(0x00); body.push_back(0x00); body.push_back(0x01);
            pushBe32(body, refIdx);
        };
        pushBinding(1); // Zone 0 -> ref 1 (Bass_C2)
        pushBinding(0); // Zone 1 -> ref 0 (Cymbal_1)

        const auto bytes = buildSxt("RealFormatSxt", { r0, r1 }, body);
        const auto sxtFile = dir.dir.getChildFile("PACK/PATCHES/NNXT/Test.sxt");
        sxtFile.getParentDirectory().createDirectory();
        REQUIRE(sxtFile.replaceWithData(bytes.data(), bytes.size()));

        FileInstrument inst;
        juce::String error;
        REQUIRE(loadFileInstrument(sxtFile, FileInstrumentFormat::sxt, inst, error));
        REQUIRE(inst.zones.size() == 2);
        REQUIRE(inst.zones[0].keyLow == 36);
        REQUIRE(inst.zones[0].keyHigh == 36);
        REQUIRE(inst.zones[0].oneShot);
        REQUIRE(inst.sources[(size_t) inst.zones[0].sampleIndex].name == "Bass_C2.wav");

        REQUIRE(inst.zones[1].keyLow == 48);
        REQUIRE(inst.zones[1].keyHigh == 72);
        REQUIRE(inst.zones[1].velocityLow == 10);
        REQUIRE(inst.zones[1].velocityHigh == 120);
        REQUIRE(inst.zones[1].rootKey == 60);
        REQUIRE_FALSE(inst.zones[1].oneShot);
        REQUIRE(inst.sources[(size_t) inst.zones[1].sampleIndex].name == "Cymbal_1.wav");
    }
}

TEST_CASE("Real Reason NN-XT SXT corpus parses and loads read-only", "[.external][corpus-exotic][sxt-corpus]")
{
    const auto directory = juce::SystemStats::getEnvironmentVariable("SONICATOR_SXT_DIR", {});
    if (directory.isEmpty()) SKIP("SONICATOR_SXT_DIR is not set");
    const juce::File root(directory);
    REQUIRE(root.isDirectory());

    std::vector<juce::File> files;
    for (const auto& entry : juce::RangedDirectoryIterator(root, true, "*.sxt;*.SXT", juce::File::findFiles))
        files.push_back(entry.getFile());
    std::sort(files.begin(), files.end(), [](const auto& a, const auto& b) { return a.getFullPathName() < b.getFullPathName(); });

    int parsedOk = 0, bodyDecoded = 0, loadedFull = 0, loadedPartial = 0, failed = 0, totalZones = 0;
    juce::StringArray failures;
    for (const auto& file : files)
    {
        REQUIRE(isSxtFile(file));
        juce::MemoryBlock block;
        REQUIRE(file.loadFileAsData(block));
        const auto* begin = static_cast<const std::byte*>(block.getData());
        std::vector<std::byte> bytes(begin, begin + block.getSize());

        SxtProgramData data;
        juce::String parseErr;
        if (parseSxt(bytes, file.getFileNameWithoutExtension(), data, parseErr))
        {
            ++parsedOk;
            if (data.bodyZonesDecoded) ++bodyDecoded;
        }

        FileInstrument inst;
        juce::String loadErr;
        if (loadFileInstrument(file, FileInstrumentFormat::sxt, inst, loadErr))
        {
            totalZones += (int) inst.zones.size();
            if (inst.partial) ++loadedPartial;
            else ++loadedFull;
        }
        else
        {
            ++failed;
            if (failures.size() < 20)
                failures.add(file.getFileName() + ": " + loadErr);
        }
    }
    std::cout << "SXT corpus: files=" << files.size()
              << " parsed=" << parsedOk
              << " bodyDecoded=" << bodyDecoded
              << " loadedFull=" << loadedFull
              << " loadedPartial=" << loadedPartial
              << " failed=" << failed
              << " totalZones=" << totalZones << "\n";
    for (const auto& f : failures) std::cout << "  FAIL: " << f << "\n";

    REQUIRE_FALSE(files.empty());
    CHECK(parsedOk == (int) files.size());
    CHECK(bodyDecoded == (int) files.size());
    CHECK(loadedFull + loadedPartial > 0);
}
