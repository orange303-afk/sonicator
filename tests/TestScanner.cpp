#include <catch2/catch_test_macros.hpp>
#include "core/scanner/FileScanner.h"
#include "TestHelpers.h"
using namespace sonicator;
TEST_CASE("Scanner recurses, filters case-insensitively and handles empty folders", "[scanner]")
{
    TestDirectory t;
    REQUIRE(FileScanner::scanDirectory(t.dir).empty());
    t.wave("tone.WAV"); t.wave(juce::String::fromUTF8("sub/тон.wav"));
    t.dir.getChildFile("readme.txt").replaceWithText("not audio");
    const auto discovered = FileScanner::scanDirectory(t.dir);
    REQUIRE(discovered.size() == 2);
    for (const auto& entry : discovered)
    {
        CHECK(entry.fileSize == entry.file.getSize());
        CHECK(entry.dateModified == entry.file.getLastModificationTime().toMilliseconds());
    }
    REQUIRE(FileScanner::isSupportedFormat(t.dir.getChildFile("x.FLAC")));
    REQUIRE(FileScanner::isSupportedFormat(t.dir.getChildFile("x.aif")));
    REQUIRE(FileScanner::isSupportedFormat(t.dir.getChildFile("x.mp3")));
    REQUIRE_FALSE(FileScanner::isSupportedFormat(t.dir.getChildFile("x.txt")));
    REQUIRE(FileScanner::scanDirectory(t.dir, [] { return true; }).empty());
}
TEST_CASE("Cancellation checkpoints include directory-only traversal", "[scanner]")
{
    TestDirectory t;
    for (auto name : {"a/b/c", "d/e/f", "g/h/i"}) t.dir.getChildFile(name).createDirectory();
    int checkpoints = 0;
    auto files = FileScanner::scanDirectory(t.dir,[&] { ++checkpoints; return checkpoints >= 3; });
    REQUIRE(files.empty());
    REQUIRE(checkpoints >= 3);
}
TEST_CASE("AppleDouble resource forks are not mistaken for audio but real dot-underscore audio is kept", "[scanner]")
{
    TestDirectory t; t.wave("._real.wav"); t.wave("regular.wav");
    auto fork = t.dir.getChildFile("._metadata.wav");
    {
        auto output = fork.createOutputStream(); output->writeIntBigEndian(0x00051607); output->writeInt(0);
    }
    REQUIRE_FALSE(FileScanner::isSupportedFormat(fork));
    REQUIRE(FileScanner::isSupportedFormat(t.dir.getChildFile("._real.wav")));
    auto files = FileScanner::scanDirectory(t.dir);
    bool regularFound = false;
    for (auto& entry : files)
    {
        REQUIRE(entry.file != fork);
        if (entry.file.getFileName() == "regular.wav") regularFound = true;
    }
    REQUIRE(regularFound); // macOS native enumeration itself may hide ._ names.
}
TEST_CASE("Full file hash distinguishes files with identical prefixes and lengths", "[scanner]")
{
    TestDirectory t;
    auto a = t.dir.getChildFile("a.wav"), b = t.dir.getChildFile("b.wav");
    juce::MemoryBlock bytes(70000, true);
    a.replaceWithData(bytes.getData(), bytes.getSize());
    static_cast<char*>(bytes.getData())[69999] = 1;
    b.replaceWithData(bytes.getData(), bytes.getSize());
    auto hash = FileScanner::computeFileHash(a);
    REQUIRE(hash.length() == 64);
    REQUIRE(hash == FileScanner::computeFileHash(a));
    REQUIRE(hash != FileScanner::computeFileHash(b));
}

TEST_CASE("Scanner skips excluded folders and files", "[scanner][ignore]")
{
    TestDirectory t;
    t.wave("keep.wav"); t.wave("skip/hide.wav"); t.wave("other.wav");
    const auto skipRoot = t.dir.getChildFile("skip").getFullPathName();
    auto found = FileScanner::scanDirectory(t.dir, {}, [&](const juce::File& f)
    {
        return f.getFullPathName() == skipRoot || f.getFileName() == "other.wav";
    });
    REQUIRE(found.size() == 1);
    REQUIRE(found[0].file.getFileName() == "keep.wav");
}

TEST_CASE("Discovery reports the current folder and running counts before analysis", "[scanner]")
{
    TestDirectory t;
    t.wave("top.wav");
    t.wave("nested/deep.wav");
    juce::File first, last;
    size_t visited = 0, found = 0;
    const auto files = FileScanner::scanDirectory(t.dir, {}, {},
        [&](const juce::File& folder, size_t folders, size_t count)
        {
            if (first == juce::File())
            {
                first = folder;
                CHECK(count == 0);
            }
            CHECK(folders >= visited);
            CHECK(count >= found);
            last = folder;
            visited = folders;
            found = count;
        });
    CHECK(first == t.dir);
    CHECK(last == t.dir.getChildFile("nested"));
    CHECK(visited == 2);
    CHECK(found == files.size());
    CHECK(found == 2);
}

TEST_CASE("Buffered file hashing matches JUCE and remains cancellable between reads", "[scanner][indexing]")
{
    TestDirectory t;
    const auto file = t.dir.getChildFile("payload.bin");
    for (const int size : { 1, 63, 64, 65, 65535, 65536, 65537, 262177 })
    {
        CAPTURE(size);
        juce::MemoryBlock bytes((size_t)size);
        juce::Random random(42);
        random.fillBitsRandomly(bytes.getData(), bytes.getSize());
        REQUIRE(file.replaceWithData(bytes.getData(), bytes.getSize()));
        int reads = 0;
        const auto actual = FileScanner::computeFileHash(file, [&] { ++reads; return false; });
        REQUIRE(actual == juce::SHA256(bytes).toHexString());
        CHECK(reads <= size / 65536 + 3);
    }
    int checks = 0;
    REQUIRE_THROWS_AS(FileScanner::computeFileHash(file, [&] { return ++checks >= 2; }), std::runtime_error);
}
