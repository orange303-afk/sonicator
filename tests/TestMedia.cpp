#include <catch2/catch_test_macros.hpp>
#include <filesystem>
#include "core/dsp/BasicAnalyzer.h"
#include "core/files/FileDisposal.h"
#include "core/ucs/EditUcs.h"
#include "core/ucs/EmbeddedUcs.h"
#include "core/audio/SonicatorFormats.h"

using namespace sonicator;
namespace {
void exercise(const juce::File& original)
{
    INFO(original.getFullPathName().toStdString());
    // The macOS TMPDIR often starts at /var, a symlink to /private/var.
    // Test ordinary files without relaxing the editor's linked-parent check.
    auto dir = juce::File::getSpecialLocation(juce::File::tempDirectory);
   #if JUCE_MAC
    dir = juce::File(juce::String::fromUTF8(std::filesystem::canonical(dir.getFullPathName().toRawUTF8()).c_str()));
   #endif
    juce::TemporaryFile copy(dir.getChildFile("test" + original.getFileExtension()));
    auto file = copy.getFile();
    REQUIRE(original.copyFileTo(file));
    auto stamp = files::deletionStamp(file);
    const auto target = dir.getChildFile("test.bak");
    juce::TemporaryFile first(target), second(target), third(target);
    REQUIRE(ucs::editEmbedded(file, stamp, "INVALID", first.getFile()).failed());
    REQUIRE_FALSE(first.getFile().exists());
    auto check = [&](const juce::String& code, const juce::File& backup)
    {
        auto result = ucs::editEmbedded(file, files::deletionStamp(file), code, backup);
        INFO(result.getErrorMessage().toStdString());
        REQUIRE(result.wasOk());
        REQUIRE(ucs::readEmbedded(file) == code);
    };
    check("DSGNBram", first.getFile());
    REQUIRE(original.hasIdenticalContentTo(first.getFile()));
    REQUIRE(ucs::editEmbedded(file, stamp, "", second.getFile()).failed());
    REQUIRE(ucs::editEmbedded(file, files::deletionStamp(file), "", first.getFile()).failed());
    check("AIRBlow", second.getFile());
    check("", third.getFile());
    if (original.getFileName() == "artwork.flac")
    {
        juce::MemoryBlock data;
        REQUIRE(file.loadFileAsData(data));
        REQUIRE(std::string((const char*)data.getData(), data.getSize()).find("sonicator-artwork.jpg") != std::string::npos);
    }
}
}
TEST_CASE("UCS write, change and remove preserve decoded samples and backups", "[media][ucs]")
{
    for (auto name : {"tone.wav", "tone.aiff", "tone.mp3", "tone.flac", "artwork.flac", "tone.ogg", "tone.m4a", "lossless.m4a", "tone.aac"})
    {
        DYNAMIC_SECTION(name) { exercise(juce::File(SONICATOR_FIXTURE_DIR).getChildFile(name)); }
    }
}

TEST_CASE("AAC and ALAC go through the shared analyzer and seekable reader", "[media][formats]")
{
    for (auto name : {"tone.m4a", "lossless.m4a", "tone.aac"})
    {
        INFO(name);
        auto file = juce::File(SONICATOR_FIXTURE_DIR).getChildFile(name);
        auto r = BasicAnalyzer().analyze(file);
        REQUIRE(r.error.isEmpty());
        REQUIRE(r.sampleRate == 48000);
        REQUIRE(r.peakLevel > 0.01);
        REQUIRE(r.duration > 0.2);
        REQUIRE(r.duration < 0.4);
        juce::AudioFormatManager m;
        registerSonicatorFormats(m);
        std::unique_ptr<juce::AudioFormatReader> reader(m.createReaderFor(file));
        REQUIRE(reader);
        juce::AudioBuffer<float> data(2, 256);
        REQUIRE(reader->read(&data, 0, 256, reader->lengthInSamples - 256, true, true));
        REQUIRE(reader->read(&data, 0, 256, 2000, true, true));
        REQUIRE(data.getMagnitude(0, 256) > 0.01f);
    }
}

TEST_CASE("Read real embedded CatIDs and edit only temporary copies", "[.media-library]")
{
    const auto list = juce::SystemStats::getEnvironmentVariable("SONICATOR_MEDIA_LIST", "");
    REQUIRE(list.isNotEmpty());
    juce::StringArray lines;
    juce::File(list).readLines(lines);
    for (const auto& line : lines)
    {
        if (line.isEmpty()) continue;
        auto file = juce::File(line.upToFirstOccurrenceOf("\t", false, false));
        INFO(file.getFullPathName().toStdString());
        REQUIRE(ucs::readEmbedded(file) == line.fromFirstOccurrenceOf("\t", false, false));
        auto r = BasicAnalyzer().analyze(file);
        REQUIRE(r.error.isEmpty());
        REQUIRE(r.duration > 0);
        if (juce::SystemStats::getEnvironmentVariable("SONICATOR_EDIT_COPIES", "") == "1") exercise(file);
    }
}
