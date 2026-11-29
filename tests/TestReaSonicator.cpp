#include <catch2/catch_test_macros.hpp>
#include "core/database/Database.h"
#include "core/database/SampleRepository.h"
#include "core/settings/AppSettings.h"
#include "TestHelpers.h"
using namespace sonicator;

namespace
{
int64_t addSample(SampleRepository& repo, const juce::String& name)
{
    SampleRecord record;
    record.filePath = "/lib/" + name;
    record.fileName = name;
    record.format = "WAV";
    record.fileHash = name;
    return repo.upsert(record);
}
void setTempoAndKey(SampleRepository& repo, int64_t id, double bpm, int tonic,
                    const juce::String& mode)
{
    SmartResult result;
    result.bpm = bpm;
    result.hasBpm = true;
    result.bpmState = SmartState::Resolved;
    result.keyTonic = tonic;
    result.keyMode = mode;
    result.keyState = SmartState::Resolved;
    repo.setSmartResult(id, result);
}
int countMatching(SampleRepository& repo, const LibraryFilter& filter)
{
    return repo.query(filter, 100, 0).total;
}
} // namespace

// The dock filters the whole catalog before it pages it, so the count and the page always agree.
// Tempo and key read the schema-18 effective columns, the same values the row shows.
TEST_CASE("Tempo range filters the whole catalog", "[reasonicator][database]")
{
    TestDirectory t;
    Database db(t.dir.getChildFile("reasonicator-bpm.sqlite"));
    SampleRepository repo(db);
    repo.createTables();
    const auto slow = addSample(repo, "slow.wav");
    const auto mid = addSample(repo, "mid.wav");
    const auto fast = addSample(repo, "fast.wav");
    const auto unknown = addSample(repo, "unknown.wav");
    juce::ignoreUnused(unknown);
    setTempoAndKey(repo, slow, 84.0, 0, "minor");
    setTempoAndKey(repo, mid, 128.0, 9, "minor");
    setTempoAndKey(repo, fast, 174.0, 9, "minor");

    LibraryFilter filter;
    REQUIRE(countMatching(repo, filter) == 4); // no bound means every row
    filter.bpmMin = 120.0;
    filter.bpmMax = 139.99;
    REQUIRE(countMatching(repo, filter) == 1);
    filter.bpmMin = 120.0;
    filter.bpmMax = 0.0; // only the lower bound
    REQUIRE(countMatching(repo, filter) == 2);
    filter.bpmMin = 0.0;
    filter.bpmMax = 90.0;
    REQUIRE(countMatching(repo, filter) == 1);
    // A row without a tempo never passes a bounded range.
    filter.bpmMin = 20.0;
    filter.bpmMax = 400.0;
    REQUIRE(countMatching(repo, filter) == 3);
}

TEST_CASE("Key filter matches the effective tonic and mode", "[reasonicator][database]")
{
    TestDirectory t;
    Database db(t.dir.getChildFile("reasonicator-key.sqlite"));
    SampleRepository repo(db);
    repo.createTables();
    const auto cMinor = addSample(repo, "c-minor.wav");
    const auto aMinor = addSample(repo, "a-minor.wav");
    const auto aMajor = addSample(repo, "a-major.wav");
    addSample(repo, "unknown.wav");
    setTempoAndKey(repo, cMinor, 120.0, 0, "minor");
    setTempoAndKey(repo, aMinor, 120.0, 9, "minor");
    setTempoAndKey(repo, aMajor, 120.0, 9, "major");

    LibraryFilter filter;
    filter.keyTonic = 9;
    REQUIRE(countMatching(repo, filter) == 2);
    filter.keyMode = "minor";
    REQUIRE(countMatching(repo, filter) == 1);
    filter.keyTonic = 0;
    filter.keyMode = "minor";
    REQUIRE(countMatching(repo, filter) == 1);
    filter.keyMode = {}; // any mode, still one tonic
    REQUIRE(countMatching(repo, filter) == 1);
    filter.keyTonic = 4;
    REQUIRE(countMatching(repo, filter) == 0);
}

// Favorites, tempo and text are one query: the dock's chips must not each re-filter a page.
TEST_CASE("Favorites, tempo and text combine in one query", "[reasonicator][database]")
{
    TestDirectory t;
    Database db(t.dir.getChildFile("reasonicator-combined.sqlite"));
    SampleRepository repo(db);
    repo.createTables();
    const auto kick = addSample(repo, "kick-128.wav");
    const auto pad = addSample(repo, "pad-128.wav");
    repo.setStarred({ kick }, true);
    setTempoAndKey(repo, kick, 128.0, 0, "minor");
    setTempoAndKey(repo, pad, 128.0, 0, "minor");

    LibraryFilter filter;
    filter.bpmMin = 120.0;
    filter.bpmMax = 139.99;
    REQUIRE(countMatching(repo, filter) == 2);
    filter.starredOnly = true;
    REQUIRE(countMatching(repo, filter) == 1);
    filter.text = "kick";
    REQUIRE(countMatching(repo, filter) == 1);
    filter.text = "pad";
    REQUIRE(countMatching(repo, filter) == 0);
}

// The dock keeps its own block heights: neither the standalone window nor the plug-in editor may
// overwrite them, and a later launch must find them again.
TEST_CASE("Dock layout and search history persist on their own", "[reasonicator][settings]")
{
    TestDirectory t;
    SettingsStore store(t.dir.getChildFile("reasonicator.json"));
    REQUIRE(store.load().reasonicatorLayout.showMetadata);
    store.update([](AppSettings& saved)
    {
        saved.reasonicatorLayout.treeHeight = 240;
        saved.reasonicatorLayout.previewHeight = 130;
        saved.reasonicatorLayout.dockLeft = true;
        saved.reasonicatorLayout.autoPlay = true;
        saved.reasonicatorLayout.hideEmpty = true;
        saved.reasonicatorLayout.showMetadata = false;
        saved.reasonicatorLayout.previewVolumeDb = -12.5;
        saved.reasonicatorLayout.searchHistory.add("kick");
        saved.reasonicatorLayout.searchHistory.add("pad");
        // The other layouts are written at the same time and must stay untouched.
        saved.pluginLayout.previewHeight = 200;
    });
    const auto loaded = store.load();
    REQUIRE(loaded.reasonicatorLayout.treeHeight == 240);
    REQUIRE(loaded.reasonicatorLayout.previewHeight == 130);
    REQUIRE(loaded.reasonicatorLayout.dockLeft);
    REQUIRE(loaded.reasonicatorLayout.autoPlay);
    REQUIRE(loaded.reasonicatorLayout.hideEmpty);
    REQUIRE_FALSE(loaded.reasonicatorLayout.showMetadata);
    REQUIRE(loaded.reasonicatorLayout.previewVolumeDb == -12.5);
    REQUIRE(loaded.reasonicatorLayout.searchHistory.size() == 2);
    REQUIRE(loaded.reasonicatorLayout.searchHistory[0] == "kick");
    REQUIRE(loaded.pluginLayout.previewHeight == 200);
}

// A window that finds no catalog must never leave one behind: only the application creates it.
TEST_CASE("An existing-only catalog open never creates a file", "[reasonicator][database]")
{
    TestDirectory t;
    const auto path = t.dir.getChildFile("missing.sqlite");
    REQUIRE_THROWS(Database(path, Database::AccessMode::existing));
    REQUIRE_FALSE(path.existsAsFile());
}
