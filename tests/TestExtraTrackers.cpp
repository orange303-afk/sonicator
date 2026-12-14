#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>
#include "core/audio/AudioEngine.h"
#include "core/extract/EmbeddedSamples.h"
#include "core/legacy/LegacyFormatProbe.h"
#include "core/smart/AssetAnalyzer.h"
#include "core/tracker/TrackerDocument.h"
#include "TestHelpers.h"
#include <cmath>
#include <cstring>
#include <iostream>
#include <vector>

using namespace sonicator;

namespace {

void pushU16Le(std::vector<uint8_t>& out, uint16_t v)
{
    out.push_back((uint8_t) (v & 0xFFu));
    out.push_back((uint8_t) ((v >> 8) & 0xFFu));
}

void pushU32Le(std::vector<uint8_t>& out, uint32_t v)
{
    out.push_back((uint8_t) (v & 0xFFu));
    out.push_back((uint8_t) ((v >> 8) & 0xFFu));
    out.push_back((uint8_t) ((v >> 16) & 0xFFu));
    out.push_back((uint8_t) ((v >> 24) & 0xFFu));
}

void pushFixedText(std::vector<uint8_t>& out, const char* text, size_t width)
{
    std::vector<uint8_t> buf(width, 0);
    const size_t n = std::min(width, std::strlen(text));
    std::memcpy(buf.data(), text, n);
    out.insert(out.end(), buf.begin(), buf.end());
}

std::vector<uint8_t> buildMinimal669()
{
    std::vector<uint8_t> out;
    out.push_back('i'); out.push_back('f');
    pushFixedText(out, "Test 669 Song", 108);
    out.push_back(1);  // nos = 1
    out.push_back(1);  // nop = 1
    out.push_back(0);  // loop = 0
    out.push_back(0);  // order[0] = 0
    for (int i = 1; i < 128; ++i) out.push_back(0xFF);
    for (int i = 0; i < 128; ++i) out.push_back(6);
    for (int i = 0; i < 128; ++i) out.push_back(63);

    // Instrument 0 (25 bytes)
    pushFixedText(out, "bass669", 13);
    pushU32Le(out, 128);
    pushU32Le(out, 16);
    pushU32Le(out, 96);

    // Pattern 0 (64 * 8 * 3 bytes)
    for (int row = 0; row < 64; ++row)
    {
        for (int ch = 0; ch < 8; ++ch)
        {
            if (row == 0 && ch == 0)
            {
                out.push_back(0x00); // note 37, ins 1
                out.push_back(0x0F); // vol = max
                out.push_back(0xFF); // no effect
            }
            else
            {
                out.push_back(0xFF); out.push_back(0xFF); out.push_back(0xFF);
            }
        }
    }

    // Unsigned 8-bit PCM (128 samples)
    for (int i = 0; i < 128; ++i)
        out.push_back((uint8_t) (128 + std::lround(64.0 * std::sin(2.0 * 3.14159 * i / 32.0))));
    return out;
}

void pushMdlChunk(std::vector<uint8_t>& out, const char* id2, const std::vector<uint8_t>& payload)
{
    out.push_back((uint8_t) id2[0]);
    out.push_back((uint8_t) id2[1]);
    pushU32Le(out, (uint32_t) payload.size());
    out.insert(out.end(), payload.begin(), payload.end());
}

std::vector<uint8_t> buildMinimalMdl()
{
    std::vector<uint8_t> out { 'D', 'M', 'D', 'L', 0x11 };

    std::vector<uint8_t> inChunk;
    pushFixedText(inChunk, "Test MDL Song", 32);
    pushFixedText(inChunk, "Composer", 20);
    pushU16Le(inChunk, 1); // len = 1 order
    pushU16Le(inChunk, 0); // rst = 0
    inChunk.push_back(255); // gvol
    inChunk.push_back(6);   // spd
    inChunk.push_back(125); // bpm
    inChunk.push_back(64);  // ch 0 pan
    for (int i = 1; i < 32; ++i) inChunk.push_back(0x80); // unused channels
    inChunk.push_back(0);   // order[0] = 0
    pushMdlChunk(out, "IN", inChunk);

    std::vector<uint8_t> paChunk;
    paChunk.push_back(1);  // pat = 1
    paChunk.push_back(1);  // chn = 1
    paChunk.push_back(63); // rows - 1 = 63
    pushFixedText(paChunk, "Pat0", 16);
    pushU16Le(paChunk, 1); // track 1
    pushMdlChunk(out, "PA", paChunk);

    std::vector<uint8_t> trChunk;
    pushU16Le(trChunk, 1); // 1 stored track
    pushU16Le(trChunk, 3); // 3 bytes in track 1
    trChunk.push_back(0x0F); // note + instrument follow
    trChunk.push_back(48);   // note C-4
    trChunk.push_back(1);    // instrument 1
    pushMdlChunk(out, "TR", trChunk);

    std::vector<uint8_t> iiChunk;
    iiChunk.push_back(1); // 1 instrument
    iiChunk.push_back(1); // i_index = 1
    iiChunk.push_back(1); // nsm = 1
    pushFixedText(iiChunk, "LeadInst", 32);
    iiChunk.push_back(1);    // sid = 1
    iiChunk.push_back(108);  // map
    iiChunk.push_back(255);  // vol
    iiChunk.push_back(0x40); // use vol
    iiChunk.push_back(64);   // pan
    iiChunk.push_back(0);    // penv
    pushU16Le(iiChunk, 0);   // rls
    iiChunk.push_back(0); iiChunk.push_back(0); iiChunk.push_back(0); iiChunk.push_back(0); iiChunk.push_back(0);
    iiChunk.push_back(0);    // fenv
    pushMdlChunk(out, "II", iiChunk);

    std::vector<uint8_t> isChunk;
    isChunk.push_back(1); // 1 sample
    isChunk.push_back(1); // s_index = 1
    pushFixedText(isChunk, "LeadSmp", 32);
    pushFixedText(isChunk, "LEAD", 8);
    pushU32Le(isChunk, 8363); // c5spd
    pushU32Le(isChunk, 128);  // len
    pushU32Le(isChunk, 16);   // lps
    pushU32Le(isChunk, 64);   // lpe (length in MDL!)
    isChunk.push_back(255);   // vol
    isChunk.push_back(0);     // 8-bit unpacked
    pushMdlChunk(out, "IS", isChunk);

    std::vector<uint8_t> saChunk(128);
    for (int i = 0; i < 128; ++i)
        saChunk[(size_t) i] = (uint8_t) (int8_t) std::lround(60.0 * std::sin(2.0 * 3.14159 * i / 16.0));
    pushMdlChunk(out, "SA", saChunk);

    return out;
}

void pushRiffChunk(std::vector<uint8_t>& out, const char* id4, const std::vector<uint8_t>& payload)
{
    out.insert(out.end(), id4, id4 + 4);
    pushU32Le(out, (uint32_t) payload.size());
    out.insert(out.end(), payload.begin(), payload.end());
}

std::vector<uint8_t> buildMinimalDsm()
{
    std::vector<uint8_t> body;

    std::vector<uint8_t> song(192, 0);
    std::memcpy(song.data(), "Test DSM Song", 13);
    song[34] = 1; // orders
    song[36] = 3; // samples
    song[38] = 1; // patterns
    song[40] = 4; // channels
    pushRiffChunk(body, "SONG", song);

    // Sample 0: unsigned 8-bit PCM with odd length (no padding, per DSIK!) + loop
    {
        std::vector<uint8_t> inst(64 + 65, 0);
        std::memcpy(inst.data(), "KICK.RAW", 8);
        inst[13] = 0x01; // loop
        inst[16] = 65;   // length = 65
        inst[20] = 8;    // loopStart
        inst[24] = 48;   // loopEnd
        inst[32] = (uint8_t) (11025 & 0xFF);
        inst[33] = (uint8_t) ((11025 >> 8) & 0xFF);
        std::memcpy(inst.data() + 36, "Kick DSM", 8);
        for (int i = 0; i < 65; ++i)
            inst[64 + (size_t) i] = (uint8_t) (128 + (i % 32));
        pushRiffChunk(body, "INST", inst);
    }

    // Sample 1: delta 8-bit PCM (flags & 0x40)
    {
        std::vector<uint8_t> inst(64 + 16, 0);
        std::memcpy(inst.data(), "DELTA.RAW", 9);
        inst[13] = 0x40; // delta
        inst[16] = 16;
        inst[32] = (uint8_t) (8363 & 0xFF);
        inst[33] = (uint8_t) ((8363 >> 8) & 0xFF);
        std::memcpy(inst.data() + 36, "Delta DSM", 9);
        for (int i = 0; i < 16; ++i)
            inst[64 + (size_t) i] = 4;
        pushRiffChunk(body, "INST", inst);
    }

    // Sample 2: packed PCM (flags & 0x04) -> honest unsupported slot error
    {
        std::vector<uint8_t> inst(64 + 16, 0);
        std::memcpy(inst.data(), "PACKED.RAW", 10);
        inst[13] = 0x04;
        inst[16] = 16;
        std::memcpy(inst.data() + 36, "Packed DSM", 10);
        pushRiffChunk(body, "INST", inst);
    }

    std::vector<uint8_t> out;
    out.insert(out.end(), { 'R', 'I', 'F', 'F' });
    pushU32Le(out, (uint32_t) (4 + body.size()));
    out.insert(out.end(), { 'D', 'S', 'M', 'F' });
    out.insert(out.end(), body.begin(), body.end());
    return out;
}

} // namespace

TEST_CASE("Extra tracker formats: 669, MDL, and DSIK DSM", "[tracker-extra]")
{
    TestDirectory dir;

    SECTION("Composer 669 probes, extracts samples, and previews song via libxmp")
    {
        const auto file = dir.dir.getChildFile("song.669");
        const auto bytes = buildMinimal669();
        REQUIRE(file.replaceWithData(bytes.data(), bytes.size()));

        const auto probe = probeLegacyTracker(file);
        REQUIRE(probe.recognised);
        REQUIRE(probe.format == TrackerFormat::c669);
        REQUIRE(probe.channels == 8);
        REQUIRE(probe.songPlayback);

        const auto record = analyzeMetadataAsset(file);
        REQUIRE(record.error.isEmpty());
        REQUIRE(record.format == "669");
        REQUIRE(record.compatibility == AssetCompatibility::supported);

        juce::String error;
        auto doc = TrackerDocument::open(file, error);
        REQUIRE(doc != nullptr);
        REQUIRE(doc->info().format == TrackerFormat::c669);
        REQUIRE(doc->slots().size() == 1);
        REQUIRE(doc->slots()[0].frames == 128);
        REQUIRE(doc->slots()[0].looping);
        REQUIRE(doc->slots()[0].loopStart == 16);
        REQUIRE(doc->slots()[0].loopEnd == 96);

        auto pcm = doc->sampleAudio(0, error);
        REQUIRE(pcm != nullptr);
        REQUIRE(pcm->frames == 128);

        EmbeddedSampleSet extract;
        REQUIRE(extract.open(file, error));
        REQUIRE(extract.entries().size() == 1);

        AudioEngine engine(false);
        REQUIRE(engine.loadFile(file));
        REQUIRE(engine.isTrackerMode());
        REQUIRE(engine.trackerHasSong());
    }

    SECTION("Digitrakker MDL probes, extracts samples, and previews song via libxmp")
    {
        const auto file = dir.dir.getChildFile("track.mdl");
        const auto bytes = buildMinimalMdl();
        REQUIRE(file.replaceWithData(bytes.data(), bytes.size()));

        const auto probe = probeLegacyTracker(file);
        REQUIRE(probe.recognised);
        REQUIRE(probe.format == TrackerFormat::mdl);
        REQUIRE(probe.channels == 1);
        REQUIRE(probe.songPlayback);

        const auto record = analyzeMetadataAsset(file);
        REQUIRE(record.error.isEmpty());
        REQUIRE(record.format == "MDL");
        REQUIRE(record.compatibility == AssetCompatibility::supported);

        juce::String error;
        auto doc = TrackerDocument::open(file, error);
        REQUIRE(doc != nullptr);
        REQUIRE(doc->info().format == TrackerFormat::mdl);
        REQUIRE(doc->slots().size() == 1);
        REQUIRE(doc->slots()[0].frames == 128);
        REQUIRE(doc->slots()[0].looping);
        REQUIRE(doc->slots()[0].loopStart == 16);
        REQUIRE(doc->slots()[0].loopEnd == 80);

        auto pcm = doc->sampleAudio(0, error);
        REQUIRE(pcm != nullptr);
        REQUIRE(pcm->frames == 128);

        AudioEngine engine(false);
        REQUIRE(engine.loadFile(file));
        REQUIRE(engine.isTrackerMode());
        REQUIRE(engine.trackerHasSong());
    }

    SECTION("DSIK RIFF DSMF extracts unsigned/delta samples and refuses packed slots honestly")
    {
        const auto file = dir.dir.getChildFile("dsik.dsm");
        const auto bytes = buildMinimalDsm();
        REQUIRE(file.replaceWithData(bytes.data(), bytes.size()));

        const auto probe = probeLegacyTracker(file);
        REQUIRE(probe.recognised);
        REQUIRE(probe.format == TrackerFormat::dsm);
        REQUIRE(probe.channels == 4);
        REQUIRE_FALSE(probe.songPlayback);
        REQUIRE(probe.sampleExtraction);

        const auto record = analyzeMetadataAsset(file);
        REQUIRE(record.error.isEmpty());
        REQUIRE(record.format == "DSM");
        REQUIRE(record.numChannels == 4);

        juce::String error;
        auto doc = TrackerDocument::open(file, error);
        REQUIRE(doc != nullptr);
        REQUIRE(doc->slots().size() == 3);
        REQUIRE(doc->slots()[0].name == "Kick DSM");
        REQUIRE(doc->slots()[0].frames == 65);
        REQUIRE(doc->slots()[0].looping);
        REQUIRE(doc->slots()[0].loopStart == 8);
        REQUIRE(doc->slots()[0].loopEnd == 48);

        auto pcm0 = doc->sampleAudio(0, error);
        REQUIRE(pcm0 != nullptr);
        REQUIRE(pcm0->frames == 65);

        auto pcm1 = doc->sampleAudio(1, error);
        REQUIRE(pcm1 != nullptr);
        REQUIRE(pcm1->frames == 16);
        REQUIRE(pcm1->left[0] == Catch::Approx(4.0f / 128.0f));
        REQUIRE(pcm1->left[3] == Catch::Approx(16.0f / 128.0f));

        REQUIRE(doc->sampleAudio(2, error) == nullptr);
        REQUIRE(error.containsIgnoreCase("Packed"));

        AudioEngine engine(false);
        REQUIRE(engine.loadFile(file));
        REQUIRE(engine.isTrackerMode());
        REQUIRE_FALSE(engine.trackerHasSong());
        REQUIRE(engine.selectedTrackerSampleId() == 0);
    }

    SECTION("NI Reaktor .mdl macro is reported as unsupported rather than invalid tracker")
    {
        const auto reaktor = dir.dir.getChildFile("Delay.mdl");
        std::vector<uint8_t> bytes { ':', 0x01, 0x01, 0x00, 0x00, '[', 0x07, 0x00, 0x00, 0x00, 'K', 'S', 0x00 };
        REQUIRE(reaktor.replaceWithData(bytes.data(), bytes.size()));

        const auto probe = probeLegacyTracker(reaktor);
        REQUIRE_FALSE(probe.recognised);
        REQUIRE(probe.error.containsIgnoreCase("unsupported"));

        const auto rec = analyzeMetadataAsset(reaktor);
        REQUIRE(rec.compatibility == AssetCompatibility::unsupported);
    }
}

TEST_CASE("Real 669/MDL/DSM corpus handling", "[.external][corpus-exotic][tracker-extra-corpus]")
{
    const auto directory = juce::SystemStats::getEnvironmentVariable("SONICATOR_EXTRA_TRACKER_DIR", {});
    if (directory.isEmpty()) SKIP("SONICATOR_EXTRA_TRACKER_DIR is not set");
    const juce::File root(directory);
    REQUIRE(root.isDirectory());

    int c669Ok = 0, c669Fail = 0;
    int mdlReaktorUnsupported = 0, mdlTrackerOk = 0, mdlOther = 0;
    int dsmTrackerOk = 0, dsmTextRejected = 0;

    for (const auto& entry : juce::RangedDirectoryIterator(root, true, "*.669;*.mdl;*.dsm",
                                                           juce::File::findFiles))
    {
        const auto file = entry.getFile();
        const auto ext = file.getFileExtension().toLowerCase();
        const auto rec = analyzeMetadataAsset(file);
        if (ext == ".669")
        {
            juce::String err;
            auto doc = TrackerDocument::open(file, err);
            AudioEngine engine(false);
            if (doc != nullptr && engine.loadFile(file) && engine.trackerHasSong())
                ++c669Ok;
            else
                ++c669Fail;
        }
        else if (ext == ".mdl")
        {
            if (rec.compatibility == AssetCompatibility::supported) ++mdlTrackerOk;
            else if (rec.compatibility == AssetCompatibility::unsupported) ++mdlReaktorUnsupported;
            else ++mdlOther;
        }
        else if (ext == ".dsm")
        {
            if (rec.compatibility == AssetCompatibility::supported) ++dsmTrackerOk;
            else ++dsmTextRejected;
        }
    }

    std::cout << "Extra trackers corpus: 669_ok=" << c669Ok << " 669_fail=" << c669Fail
              << " mdl_reaktor_unsupported=" << mdlReaktorUnsupported
              << " mdl_tracker_ok=" << mdlTrackerOk << " mdl_other=" << mdlOther
              << " dsm_ok=" << dsmTrackerOk << " dsm_non_dsmf_rejected=" << dsmTextRejected << "\n";

    CHECK(c669Ok > 0);
    CHECK(c669Fail == 0);
    CHECK(mdlOther == 0);
}
