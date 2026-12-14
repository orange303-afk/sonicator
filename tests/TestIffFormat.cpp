#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>
#include "core/audio/AudioEngine.h"
#include "core/audio/ContainerValidation.h"
#include "core/audio/SonicatorFormats.h"
#include "core/dsp/BasicAnalyzer.h"
#include "core/iff/IffAudioFormat.h"
#include "TestHelpers.h"
#include <array>
#include <cmath>
#include <iostream>
#include <vector>

using namespace sonicator;

namespace {

struct IffBuilder
{
    std::vector<uint8_t> body;

    void addChunk(const char* id, const std::vector<uint8_t>& payload)
    {
        body.insert(body.end(), id, id + 4);
        const uint32_t sz = (uint32_t) payload.size();
        body.push_back((uint8_t) ((sz >> 24) & 0xFF));
        body.push_back((uint8_t) ((sz >> 16) & 0xFF));
        body.push_back((uint8_t) ((sz >> 8) & 0xFF));
        body.push_back((uint8_t) (sz & 0xFF));
        body.insert(body.end(), payload.begin(), payload.end());
        if ((sz & 1u) != 0)
            body.push_back(0);
    }

    std::vector<std::byte> finish(const char* formType) const
    {
        std::vector<uint8_t> full;
        const char* form = "FORM";
        full.insert(full.end(), form, form + 4);
        const uint32_t total = 4 + (uint32_t) body.size();
        full.push_back((uint8_t) ((total >> 24) & 0xFF));
        full.push_back((uint8_t) ((total >> 16) & 0xFF));
        full.push_back((uint8_t) ((total >> 8) & 0xFF));
        full.push_back((uint8_t) (total & 0xFF));
        full.insert(full.end(), formType, formType + 4);
        full.insert(full.end(), body.begin(), body.end());

        std::vector<std::byte> out(full.size());
        std::memcpy(out.data(), full.data(), full.size());
        return out;
    }
};

std::vector<uint8_t> makeVhdr(uint32_t oneShot, uint32_t repeat, uint16_t rate,
                              uint8_t octaves, uint8_t compression)
{
    std::vector<uint8_t> v(20, 0);
    auto put32 = [&](size_t o, uint32_t x)
    {
        v[o + 0] = (uint8_t) ((x >> 24) & 0xFF);
        v[o + 1] = (uint8_t) ((x >> 16) & 0xFF);
        v[o + 2] = (uint8_t) ((x >> 8) & 0xFF);
        v[o + 3] = (uint8_t) (x & 0xFF);
    };
    put32(0, oneShot);
    put32(4, repeat);
    put32(8, 0);
    v[12] = (uint8_t) ((rate >> 8) & 0xFF);
    v[13] = (uint8_t) (rate & 0xFF);
    v[14] = octaves;
    v[15] = compression;
    put32(16, 0x00010000u);
    return v;
}

std::vector<uint8_t> makeChan(uint32_t val)
{
    return {
        (uint8_t) ((val >> 24) & 0xFF),
        (uint8_t) ((val >> 16) & 0xFF),
        (uint8_t) ((val >> 8) & 0xFF),
        (uint8_t) (val & 0xFF)
    };
}

} // namespace

TEST_CASE("Amiga IFF 8SVX and 16SV decoder and container validation", "[iff]")
{
    TestDirectory dir;

    SECTION("Mono 8SVX with loop points and NAME decodes cleanly")
    {
        IffBuilder b;
        b.addChunk("VHDR", makeVhdr(100, 156, 22050, 1, 0));
        b.addChunk("NAME", { 'B', 'a', 's', 's', 0 });
        std::vector<uint8_t> pcm(256);
        for (size_t i = 0; i < 256; ++i)
            pcm[i] = (uint8_t) (int8_t) std::lround(64.0 * std::sin(2.0 * 3.14159 * i / 32.0));
        b.addChunk("BODY", pcm);
        const auto bytes = b.finish("8SVX");

        IffAudio audio;
        juce::String error;
        REQUIRE(decodeIff(bytes, audio, error));
        REQUIRE(error.isEmpty());
        REQUIRE(audio.sampleRate == 22050);
        REQUIRE(audio.channels == 1);
        REQUIRE(audio.bitsPerSample == 8);
        REQUIRE(audio.frames == 256);
        REQUIRE(audio.name == "Bass");
        REQUIRE(audio.looping);
        REQUIRE(audio.loopStart == 100);
        REQUIRE(audio.loopEnd == 256);

        const auto iffFile = dir.dir.getChildFile("bass.iff");
        REQUIRE(iffFile.replaceWithData(bytes.data(), bytes.size()));
        const auto rec = BasicAnalyzer().analyzeAndHash(iffFile);
        REQUIRE(rec.error.isEmpty());
        REQUIRE(rec.compatibility == AssetCompatibility::supported);
        REQUIRE(rec.sampleRate == 22050);
        REQUIRE(rec.numChannels == 1);
        REQUIRE(rec.bitsPerSample == 8);

        AudioEngine engine(false);
        REQUIRE(engine.loadFile(iffFile));
        REQUIRE(engine.error().isEmpty());
    }

    SECTION("Stereo planar 8SVX splits BODY into Left and Right planes")
    {
        IffBuilder b;
        b.addChunk("VHDR", makeVhdr(64, 0, 11025, 1, 0));
        b.addChunk("CHAN", makeChan(6));
        std::vector<uint8_t> pcm(128);
        for (size_t i = 0; i < 64; ++i)
        {
            pcm[i] = (uint8_t) (int8_t) 32;
            pcm[64 + i] = (uint8_t) (int8_t) -32;
        }
        b.addChunk("BODY", pcm);
        const auto bytes = b.finish("8SVX");

        IffAudio audio;
        juce::String error;
        REQUIRE(decodeIff(bytes, audio, error));
        REQUIRE(audio.channels == 2);
        REQUIRE(audio.frames == 64);
        REQUIRE(audio.left[0] == Catch::Approx(32.0f / 128.0f));
        REQUIRE(audio.right[0] == Catch::Approx(-32.0f / 128.0f));
    }

    SECTION("Fibonacci Delta 8SVX (sCompression == 1) and multi-octave trimming")
    {
        IffBuilder b;
        b.addChunk("VHDR", makeVhdr(8, 0, 8363, 2, 1));
        // 2-byte header (pad=0, init=0) + 8 bytes -> 16 samples, trimmed to octave 0 = 8 frames.
        std::vector<uint8_t> compressed { 0x00, 0x00, 0x99, 0x99, 0x99, 0x99, 0x77, 0x77, 0x77, 0x77 };
        b.addChunk("BODY", compressed);
        const auto bytes = b.finish("8SVX");

        IffAudio audio;
        juce::String error;
        REQUIRE(decodeIff(bytes, audio, error));
        REQUIRE(audio.frames == 8);
        // Nibble 9 -> +1 delta from 0: 1, 2, 3, 4, 5, 6, 7, 8
        REQUIRE(audio.left[0] == Catch::Approx(1.0f / 128.0f));
        REQUIRE(audio.left[7] == Catch::Approx(8.0f / 128.0f));
    }

    SECTION("Stereo 16SV decodes big-endian 16-bit planar PCM")
    {
        IffBuilder b;
        b.addChunk("VHDR", makeVhdr(32, 0, 44100, 1, 0));
        b.addChunk("CHAN", makeChan(6));
        std::vector<uint8_t> pcm(32 * 2 * 2, 0);
        // Left[0] = +16384 (0x4000 BE), Right[0] = -16384 (0xC000 BE)
        pcm[0] = 0x40; pcm[1] = 0x00;
        pcm[64] = 0xC0; pcm[65] = 0x00;
        b.addChunk("BODY", pcm);
        const auto bytes = b.finish("16SV");

        IffAudio audio;
        juce::String error;
        REQUIRE(decodeIff(bytes, audio, error));
        REQUIRE(audio.bitsPerSample == 16);
        REQUIRE(audio.channels == 2);
        REQUIRE(audio.frames == 32);
        REQUIRE(audio.left[0] == Catch::Approx(16384.0f / 32768.0f));
        REQUIRE(audio.right[0] == Catch::Approx(-16384.0f / 32768.0f));
    }

    SECTION("Non-audio FORM/ILBM .iff is unsupported and truncated BODY is invalid")
    {
        IffBuilder ilbm;
        ilbm.addChunk("BMHD", std::vector<uint8_t>(20, 0));
        const auto ilbmBytes = ilbm.finish("ILBM");
        const auto ilbmFile = dir.dir.getChildFile("picture.iff");
        REQUIRE(ilbmFile.replaceWithData(ilbmBytes.data(), ilbmBytes.size()));

        AssetCompatibility compat = AssetCompatibility::unknown;
        const auto err = validateContainer(ilbmFile, &compat);
        REQUIRE(err.isNotEmpty());
        REQUIRE(compat == AssetCompatibility::unsupported);

        IffBuilder trunc;
        trunc.addChunk("VHDR", makeVhdr(512, 0, 22050, 1, 0));
        trunc.addChunk("BODY", std::vector<uint8_t>(512, 0));
        auto truncBytes = trunc.finish("8SVX");
        truncBytes.resize(truncBytes.size() - 100);
        const auto truncFile = dir.dir.getChildFile("trunc.8svx");
        REQUIRE(truncFile.replaceWithData(truncBytes.data(), truncBytes.size()));

        AssetCompatibility truncCompat = AssetCompatibility::unknown;
        const auto truncErr = validateContainer(truncFile, &truncCompat);
        REQUIRE(truncErr.isNotEmpty());
        REQUIRE(truncCompat == AssetCompatibility::invalid);
    }
}

TEST_CASE("Real Amiga IFF corpus decodes read-only", "[.external][corpus-exotic][iff-corpus]")
{
    const auto directory = juce::SystemStats::getEnvironmentVariable("SONICATOR_IFF_DIR", {});
    if (directory.isEmpty()) SKIP("SONICATOR_IFF_DIR is not set");
    const juce::File root(directory);
    REQUIRE(root.isDirectory());

    std::vector<juce::File> files;
    for (const auto& entry : juce::RangedDirectoryIterator(root, true, "*.iff;*.IFF;*.8svx;*.16sv;*.svx",
                                                           juce::File::findFiles))
        files.push_back(entry.getFile());
    std::sort(files.begin(), files.end(), [](const auto& a, const auto& b) { return a.getFullPathName() < b.getFullPathName(); });

    int decoded = 0, rejected = 0;
    int64_t totalFrames = 0;
    juce::StringArray reasons;
    for (const auto& file : files)
    {
        AssetCompatibility compat = AssetCompatibility::unknown;
        const auto valErr = validateContainer(file, &compat);
        if (valErr.isNotEmpty())
        {
            ++rejected;
            reasons.add(file.getFileName() + ": " + valErr);
            continue;
        }
        const auto rec = BasicAnalyzer().analyzeAndHash(file);
        if (rec.error.isNotEmpty())
        {
            ++rejected;
            reasons.add(file.getFileName() + ": " + rec.error);
            continue;
        }
        ++decoded;
        juce::MemoryBlock block;
        if (file.loadFileAsData(block))
        {
            const auto* begin = static_cast<const std::byte*>(block.getData());
            IffAudio audio;
            juce::String err;
            if (decodeIff({ begin, begin + block.getSize() }, audio, err))
                totalFrames += audio.frames;
        }
    }
    std::cout << "IFF corpus: files=" << files.size()
              << " decoded=" << decoded
              << " rejected=" << rejected
              << " totalFrames=" << totalFrames << "\n";
    for (const auto& r : reasons) std::cout << "  " << r << "\n";

    REQUIRE_FALSE(files.empty());
    CHECK(decoded == (int) files.size());
}
