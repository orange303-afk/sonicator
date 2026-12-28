#include <cstdio>
#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>
#include "core/dsp/BasicAnalyzer.h"
#include "TestHelpers.h"
using namespace sonicator;
TEST_CASE("Streaming analyzer measures a sine, including inverted stereo", "[analyzer]")
{
    TestDirectory t;
    for (int channels : {1, 2})
    {
        auto r = BasicAnalyzer().analyze(t.wave("sine.wav", 440, channels, 44100, true));
        REQUIRE(r.error.isEmpty());
        REQUIRE(r.version == basicFeaturesVersion);
        REQUIRE(r.duration == Catch::Approx(1));
        REQUIRE(r.sampleRate == 44100);
        REQUIRE(r.numChannels == channels);
        REQUIRE(r.bitsPerSample == 16);
        REQUIRE(r.peakLevel == Catch::Approx(0.8).margin(0.001));
        REQUIRE(r.rmsLevel == Catch::Approx(0.565685).margin(0.001));
        REQUIRE(r.spectralCentroid == Catch::Approx(440).margin(20));
        REQUIRE(r.spectralRolloff > 420);
        REQUIRE(r.spectralRolloff < 480);
        REQUIRE(r.spectralFlatness < 0.01);
    }
}
#if JUCE_MAC || JUCE_LINUX
TEST_CASE("A hashing open failure becomes a per-file error after successful decoding", "[analyzer]")
{
    TestDirectory t; auto file = t.wave(); bool removed = false;
    auto r = BasicAnalyzer().analyzeAndHash(file,[&]
    {
        if (! removed) { REQUIRE(file.deleteFile()); removed = true; }
        return false; // Existing decoder stream remains readable on POSIX, hashing reopen fails.
    });
    REQUIRE(removed); REQUIRE(r.error.isNotEmpty()); REQUIRE(r.version == 0);
    REQUIRE(BasicAnalyzer().analyzeAndHash(t.wave("healthy.wav")).error.isEmpty());
}
#endif
TEST_CASE("Silence has finite zero descriptors and short files are supported", "[analyzer]")
{
    TestDirectory t;
    auto r = BasicAnalyzer().analyze(t.wave("silent.wav", 0, 1, 100));
    REQUIRE(r.error.isEmpty());
    REQUIRE(r.peakLevel == 0);
    REQUIRE(r.rmsLevel == 0);
    REQUIRE(r.spectralCentroid == 0);
    REQUIRE(r.spectralRolloff == 0);
    REQUIRE(r.spectralFlatness == 0);
}
TEST_CASE("Analyzer reports corrupt files, missing files and cancellation explicitly", "[analyzer]")
{
    TestDirectory t;
    auto bad = t.dir.getChildFile("corrupt.wav"); bad.replaceWithText("broken");
    REQUIRE(BasicAnalyzer().analyze(bad).error.isNotEmpty());
    REQUIRE(BasicAnalyzer().analyze(t.dir.getChildFile("missing.wav")).error.isNotEmpty());
    REQUIRE(BasicAnalyzer().analyze(t.wave(), [] { return true; }).error == "Cancelled");
}
TEST_CASE("Intact headers with truncated WAV or AIFF payloads are not cached as successful", "[analyzer]")
{
    TestDirectory t;
    auto wav = t.wave("truncated.wav",440,1,100);
    {
        juce::FileOutputStream stream(wav); stream.setPosition(64); REQUIRE(stream.truncate().wasOk());
    }
    auto r = BasicAnalyzer().analyze(wav);
    REQUIRE(r.error.isNotEmpty()); REQUIRE(r.version == 0);
    // Even a patched outer RIFF size must not hide a too-large inner data chunk.
    {
        juce::FileOutputStream stream(wav); stream.setPosition(4); stream.writeInt(56);
    }
    REQUIRE(BasicAnalyzer().analyze(wav).error.isNotEmpty());
    auto aiff = t.dir.getChildFile("truncated.aiff");
    REQUIRE(juce::File(SONICATOR_FIXTURE_DIR).getChildFile("tone.aiff").copyFileTo(aiff));
    {
        juce::FileOutputStream stream(aiff); stream.setPosition(64); REQUIRE(stream.truncate().wasOk());
    }
    REQUIRE(BasicAnalyzer().analyze(aiff).error.isNotEmpty());
}
TEST_CASE("Complete audio remains readable with inaccurate outer RIFF sizes", "[analyzer]")
{
    TestDirectory t; auto file = t.wave();
    {
        juce::FileOutputStream stream(file); stream.setPosition(4);
        stream.writeInt((int) file.getSize()); // A common exporter bug: includes the 8-byte RIFF header.
    }
    auto result = BasicAnalyzer().analyze(file);
    REQUIRE(result.error.isEmpty()); REQUIRE(result.duration == 1);
    REQUIRE(result.rmsLevel == Catch::Approx(0.565685).margin(0.001));
}

TEST_CASE("Streaming WAV analysis hashes header, odd block tail and trailing metadata once", "[analyzer][indexing]")
{
    TestDirectory t;
    const auto file = t.wave("metadata.wav", 300, 2, 300017, true);
    {
        juce::FileOutputStream stream(file);
        REQUIRE(stream.setPosition(file.getSize()));
        stream.write("JUNK", 4);
        stream.writeInt(131072);
        REQUIRE(stream.writeRepeatedByte(42, 131072));
        const auto length = stream.getPosition();
        REQUIRE(stream.setPosition(4));
        stream.writeInt((int)length - 8);
    }
    const auto result = BasicAnalyzer().analyzeAndHash(file);
    REQUIRE(result.error.isEmpty());
    REQUIRE(result.fileHash == juce::SHA256(file).toHexString());
    const auto reference = BasicAnalyzer().analyze(file);
    CHECK(result.duration == reference.duration);
    CHECK(result.rmsLevel == reference.rmsLevel);
    CHECK(result.peakLevel == reference.peakLevel);
    CHECK(result.spectralCentroid == reference.spectralCentroid);
    CHECK(result.spectralFlatness == reference.spectralFlatness);
    CHECK(result.spectralRolloff == reference.spectralRolloff);
}

TEST_CASE("Measure long stereo PCM analysis and whole-file hash", "[.][big-bench]")
{
    TestDirectory t;
    const auto source = t.wave("tone.wav", 440, 2, 44100, true);
    juce::MemoryBlock data;
    REQUIRE(source.loadFileAsData(data));
    const auto file = t.dir.getChildFile("long.wav");
    constexpr int seconds = 600, bytes = 44100 * 4 * seconds;
    {
        auto stream = file.createOutputStream();
        REQUIRE(stream);
        stream->write("RIFF",4); stream->writeInt(bytes + 36);
        stream->write(static_cast<const char*>(data.getData()) + 8, 32);
        stream->writeInt(bytes);
        for (int j = 0; j < seconds; ++j)
            REQUIRE(stream->write(static_cast<const char*>(data.getData()) + 44, data.getSize() - 44));
    }
    const auto now = [] { return juce::Time::getMillisecondCounterHiRes(); };
    for (int i = 0; i < 3; ++i)
    {
        const auto start = now();
        auto measured = BasicAnalyzer().analyze(file);
        const auto dsp = now();
        const auto hash = FileScanner::computeFileHash(file);
        const auto hashed = now();
        auto result = BasicAnalyzer().analyzeAndHash(file);
        const auto done = now();
        REQUIRE(result.error.isEmpty());
        REQUIRE(result.duration == 600);
        REQUIRE(result.fileHash == hash);
        REQUIRE(result.rmsLevel == measured.rmsLevel);
        REQUIRE(result.spectralCentroid == measured.spectralCentroid);
        std::printf("600s stereo WAV ms: analysis %.1f, hash %.1f, combined %.1f; rms %.17g centroid %.17g flatness %.17g\n",
                    dsp - start, hashed - dsp, done - hashed, result.rmsLevel, result.spectralCentroid, result.spectralFlatness);
    }
}
