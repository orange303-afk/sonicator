#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>
#include "core/spectral/SpectrogramCache.h"
#include "TestHelpers.h"

using namespace sonicator;
using Catch::Approx;

namespace
{
struct CacheFolderScope
{
    explicit CacheFolderScope(const juce::File& folder) { setSpectrumCacheFolderForTest(folder); }
    ~CacheFolderScope() { setSpectrumCacheFolderForTest({}); }
};

// Restores the default even when an assertion throws, so a failure cannot leave the next test
// writing into a folder this one is about to delete.
struct ConfiguredFolderScope
{
    explicit ConfiguredFolderScope(const juce::String& path) { configureSpectrumCacheFolder(path); }
    ~ConfiguredFolderScope() { configureSpectrumCacheFolder({}); }
};

SampleAudio tone(double hz = 440.0, double seconds = 0.5, int rate = 22050)
{
    SampleAudio audio;
    audio.sampleRate = rate;
    audio.channels = 1;
    audio.frames = (int64_t) std::llround(seconds * rate);
    audio.left.resize((size_t) audio.frames);
    for (int64_t i = 0; i < audio.frames; ++i)
        audio.left[(size_t) i] = (float) (0.8 * std::sin(2.0 * juce::MathConstants<double>::pi
                                                           * hz * (double) i / (double) rate));
    return audio;
}
} // namespace

TEST_CASE("The spectra folder follows the user's choice and falls back to the default",
          "[spectral][cache][settings]")
{
    TestDirectory t;
    const auto chosen = t.dir.getChildFile("large-drive/spectra");
    ConfiguredFolderScope scope(chosen.getFullPathName());
    CHECK(defaultSpectrumCacheFolder() == chosen);

    // A relative path is not a location: the default applies again.
    configureSpectrumCacheFolder("relative/spectra");
    CHECK(defaultSpectrumCacheFolder() != chosen);
    configureSpectrumCacheFolder(chosen.getFullPathName());

    // The chosen folder is where new entries actually land.
    const auto file = t.wave("sine.wav", 440.0, 1, 22050);
    SpectrogramParams params;
    params.rows = 32;
    params.columns = 128;
    const auto grid = computeSpectrogram(tone(), params);
    REQUIRE(grid.valid());
    REQUIRE(writeSpectrumCache(file, grid));
    CHECK(spectrumCacheFileCount(chosen) == 1);
    CHECK(spectrumCacheBytes(chosen) > 0);
    CHECK(readSpectrumCache(file, chosen).has_value());

    configureSpectrumCacheFolder({});
    CHECK(defaultSpectrumCacheFolder() != chosen);
}

TEST_CASE("A cached spectrogram round-trips its grid and PNG", "[spectral][cache]")
{
    TestDirectory t;
    CacheFolderScope scope(t.dir.getChildFile("spectra"));
    const auto file = t.wave("sine.wav", 440.0, 1, 22050);

    SpectrogramParams params;
    params.rows = 64;
    params.columns = 256;
    const auto grid = computeSpectrogram(tone(), params);
    REQUIRE(grid.valid());
    REQUIRE(writeSpectrumCache(file, grid));

    REQUIRE(spectrumCacheIsFresh(file));
    CHECK(spectrumCacheFile(file, ".sps").getSize() < grid.rows * grid.columns);
    const auto cached = readSpectrumCache(file);
    REQUIRE(cached.has_value());
    REQUIRE(cached->grid.rows == grid.rows);
    REQUIRE(cached->grid.columns == grid.columns);
    REQUIRE(cached->grid.startSeconds == Approx(grid.startSeconds));
    REQUIRE(cached->grid.endSeconds == Approx(grid.endSeconds));
    REQUIRE(cached->image.isValid());
    for (int row = 0; row < grid.rows; row += 7)
        for (int column = 0; column < grid.columns; column += 17)
        {
            const auto level = (grid.at(row, column) - (float)grid.floorDb) / (float)-grid.floorDb;
            CHECK(cached->image.getPixelAt(column, grid.rows - 1 - row) == spectrumPngColour(level));
        }
    // Stored as uint8 dB; the loudest bin still reads as the loudest.
    float originalPeak = -1000.0f, cachedPeak = -1000.0f;
    for (float value : grid.db) originalPeak = juce::jmax(originalPeak, value);
    for (float value : cached->grid.db) cachedPeak = juce::jmax(cachedPeak, value);
    REQUIRE(cachedPeak == Approx(originalPeak).margin(0.5));
}

TEST_CASE("A changed file invalidates its cached spectrogram", "[spectral][cache]")
{
    TestDirectory t;
    CacheFolderScope scope(t.dir.getChildFile("spectra"));
    const auto file = t.wave("sine.wav", 440.0, 1, 22050);
    SpectrogramParams params;
    params.rows = 32;
    params.columns = 128;
    REQUIRE(writeSpectrumCache(file, computeSpectrogram(tone(), params)));
    REQUIRE(spectrumCacheIsFresh(file));

    file.setLastModificationTime(juce::Time(juce::Time::currentTimeMillis() + 5000));
    REQUIRE_FALSE(spectrumCacheIsFresh(file));
    REQUIRE_FALSE(readSpectrumCache(file).has_value());
}

TEST_CASE("A truncated cache file is a miss, never a wrong picture", "[spectral][cache]")
{
    TestDirectory t;
    CacheFolderScope scope(t.dir.getChildFile("spectra"));
    const auto file = t.wave("sine.wav", 440.0, 1, 22050);
    SpectrogramParams params;
    params.rows = 32;
    params.columns = 128;
    REQUIRE(writeSpectrumCache(file, computeSpectrogram(tone(), params)));
    const auto sps = spectrumCacheFile(file, ".sps");
    REQUIRE(sps.existsAsFile());
    sps.replaceWithData("broken", 6);
    REQUIRE_FALSE(readSpectrumCache(file).has_value());
}

TEST_CASE("Pruning keeps the newest entries and drops both files", "[spectral][cache]")
{
    TestDirectory t;
    const auto folder = t.dir.getChildFile("spectra");
    CacheFolderScope scope(folder);
    SpectrogramParams params;
    params.rows = 32;
    params.columns = 128;
    const auto grid = computeSpectrogram(tone(), params);

    std::vector<juce::File> files;
    for (int i = 0; i < 3; ++i)
    {
        const auto file = t.wave("sine" + juce::String(i) + ".wav", 440.0, 1, 22050);
        REQUIRE(writeSpectrumCache(file, grid));
        REQUIRE(spectrumCacheFile(file, ".png").existsAsFile());
        // Pruning orders the cache files themselves, so age them directly.
        spectrumCacheFile(file, ".sps").setLastModificationTime(
            juce::Time(juce::Time::currentTimeMillis() + i * 1000));
        files.push_back(file);
    }
    REQUIRE(spectrumCacheFileCount(folder) == 3);
    pruneSpectrumCache(folder, 1, 1024ll * 1024 * 1024);
    REQUIRE(spectrumCacheFileCount(folder) == 1);
    // The newest entry survives together with its PNG.
    const auto& newest = files.back();
    REQUIRE(spectrumCacheFile(newest, ".sps").existsAsFile());
    REQUIRE(spectrumCacheFile(newest, ".png").existsAsFile());
    REQUIRE_FALSE(spectrumCacheFile(files.front(), ".sps").existsAsFile());
}

TEST_CASE("A cache hit protects the pair and foreign files survive even a clear", "[spectral][cache]")
{
    TestDirectory t;
    const auto folder = t.dir.getChildFile("spectra");
    CacheFolderScope scope(folder);
    SpectrogramParams params;
    params.rows = 32;
    params.columns = 128;
    const auto grid = computeSpectrogram(tone(), params);
    auto a = t.wave("a.wav", 440.0, 1, 22050);
    auto b = t.wave("b.wav", 450.0, 1, 22050);
    REQUIRE(writeSpectrumCache(a, grid));
    REQUIRE(writeSpectrumCache(b, grid));
    auto first = spectrumCacheFile(a, ".sps");
    auto second = spectrumCacheFile(b, ".sps");
    first.setLastModificationTime(juce::Time(1000000000000LL));
    second.setLastModificationTime(juce::Time(1100000000000LL));
    REQUIRE(readSpectrumCache(a).has_value());
    auto foreign = first.getSiblingFile(first.getFileName().substring(0, 2) + "fabc-v1.sps");
    REQUIRE(foreign.replaceWithText("foreign data"));
    foreign.setLastModificationTime(juce::Time(juce::Time::currentTimeMillis() + 5000));
    pruneSpectrumCache(folder, 100, first.getSize() + first.withFileExtension(".png").getSize());
    CHECK(first.existsAsFile());
    CHECK_FALSE(second.existsAsFile());
    CHECK_FALSE(second.withFileExtension(".png").existsAsFile());
    pruneSpectrumCache(folder, 100, 1);
    CHECK_FALSE(first.existsAsFile());
    CHECK(foreign.existsAsFile());
}

TEST_CASE("A superseded overview cannot publish after compression", "[spectral][cache]")
{
    TestDirectory t;
    const auto folder = t.dir.getChildFile("spectra");
    const auto file = t.wave("tone.wav");
    const auto grid = computeSpectrogram(tone(), {});
    int checks = 0;
    CHECK_FALSE(writeSpectrumCache(file, grid, folder, [&] { return ++checks == 1; }));
    CHECK(checks == 2);
    CHECK_FALSE(spectrumCacheFile(file, ".sps", folder).exists());
    CHECK_FALSE(spectrumCacheFile(file, ".png", folder).exists());
}
