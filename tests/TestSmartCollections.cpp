#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>
#include "core/database/CollectionFilter.h"
#include "core/database/SampleRepository.h"
#include "core/smart/SmartResolver.h"
#include "ui/library/CollectionList.h"
#include "TestHelpers.h"
#include <algorithm>
using namespace sonicator;
namespace {
SmartCandidate candidate(SmartField field, const juce::String& source,
                         const juce::String& text, double number = 0)
{
    SmartCandidate c;
    c.field = field;
    c.source = source;
    c.textValue = text;
    c.numericValue = number;
    c.status = CandidateStatus::Valid;
    return c;
}
int64_t addSample(SampleRepository& repo, const juce::String& name)
{
    SampleRecord r;
    r.filePath = "/lib/" + name;
    r.fileName = name;
    r.fileHash = "h-" + name;
    return repo.upsert(r);
}
void publish(SampleRepository& repo, int64_t id, const juce::String& type,
             const juce::String& structure, double bpm)
{
    SmartPublication publication;
    publication.sampleId = id;
    publication.expectedRevision = repo.smartRevision(id);
    publication.candidates = { candidate(SmartField::Type, "filename", type),
                               candidate(SmartField::Structure, "filename", structure),
                               candidate(SmartField::Bpm, "filename", {}, bpm) };
    publication.catalogPath = repo.catalogPath();
    REQUIRE(repo.publishSmartAnalysis(publication).published);
}
}
TEST_CASE("A collection filter round-trips the search and narrowing fields",
          "[collections][database]")
{
    LibraryFilter f;
    f.text = "kick -909";
    f.includeTags = { 3, 7 };
    f.excludeTags = { 9 };
    f.matchAnyTag = true;
    f.starredOnly = true;
    f.hideEmpty = true;
    f.ignoreSymlinks = true;
    f.showLoops = false;
    f.showOneShots = true;
    f.types = { "Kick", "Snare" };
    f.bpmMin = 120.0; f.bpmMax = 130.0;
    f.keyTonic = 1; f.keyMode = "minor";
    f.categories = { "FEETHmn" };
    f.sort = LibrarySort::Bpm; f.ascending = false;
    // Fields that describe one view, not a saved query.
    f.folder = "/drums";
    f.hideDuplicates = true;
    f.duplicateHash = "abc";
    f.similarView = true;
    f.similarOrdered = true;

    LibraryFilter loaded;
    REQUIRE(deserializeCollectionFilter(serializeCollectionFilter(f), loaded));
    REQUIRE(loaded.text == "kick -909");
    REQUIRE(loaded.includeTags == std::vector<int64_t>{ 3, 7 });
    REQUIRE(loaded.excludeTags == std::vector<int64_t>{ 9 });
    REQUIRE(loaded.matchAnyTag);
    REQUIRE(loaded.starredOnly);
    REQUIRE(loaded.hideEmpty);
    REQUIRE(loaded.ignoreSymlinks);
    REQUIRE_FALSE(loaded.showLoops);
    REQUIRE(loaded.showOneShots);
    REQUIRE(loaded.types == std::vector<juce::String>{ "Kick", "Snare" });
    REQUIRE(loaded.bpmMin == Catch::Approx(120.0));
    REQUIRE(loaded.bpmMax == Catch::Approx(130.0));
    REQUIRE(loaded.keyTonic == 1);
    REQUIRE(loaded.keyMode == "minor");
    REQUIRE(loaded.categories == std::vector<juce::String>{ "FEETHmn" });
    REQUIRE(loaded.sort == LibrarySort::Bpm);
    REQUIRE_FALSE(loaded.ascending);
    REQUIRE(loaded.folder.isEmpty());
    REQUIRE_FALSE(loaded.hideDuplicates);
    REQUIRE(loaded.duplicateHash.isEmpty());
    REQUIRE_FALSE(loaded.similarView);
    REQUIRE_FALSE(loaded.similarOrdered);
}
TEST_CASE("Malformed collection filters keep safe defaults", "[collections][database]")
{
    LibraryFilter f;
    REQUIRE_FALSE(deserializeCollectionFilter("not json", f));
    REQUIRE(deserializeCollectionFilter("{}", f));
    REQUIRE(f.text.isEmpty());
    REQUIRE(f.includeTags.empty());
    REQUIRE(f.showLoops);
    REQUIRE(f.showOneShots);
    REQUIRE(f.ascending);
    REQUIRE(f.sort == LibrarySort::Name);

    REQUIRE(deserializeCollectionFilter(
        "{\"bpmMin\":-5,\"bpmMax\":900,\"keyTonic\":99,\"keyMode\":\"dorian\","
        "\"sort\":\"nope\",\"includeTags\":[-1,\"x\",4,4]}", f));
    REQUIRE(f.bpmMin == 0.0);
    REQUIRE(f.bpmMax == 400.0);
    REQUIRE(f.keyTonic == -1);
    REQUIRE(f.keyMode.isEmpty());
    REQUIRE(f.sort == LibrarySort::Name);
    REQUIRE(f.includeTags == std::vector<int64_t>{ 4 });
}
TEST_CASE("Smart collections are stored, applied, renamed and deleted",
          "[collections][database]")
{
    TestDirectory t;
    Database db(t.dir.getChildFile("collections.sqlite"));
    SampleRepository repo(db);
    repo.createTables();
    REQUIRE(repo.hasSavedCollections());
    const auto kick = addSample(repo, "kick.wav");
    const auto snare = addSample(repo, "snare.wav");
    // A loop carries its tempo; the one-shot beside it deliberately does not.
    publish(repo, kick, "kick", "loop", 90.0);
    publish(repo, snare, "snare", "one-shot", 128.0);

    LibraryFilter saved;
    saved.types = { "Kick" };
    saved.bpmMin = 80.0;
    saved.bpmMax = 100.0;
    const auto id = repo.createSavedCollection("Kick 80-100", serializeCollectionFilter(saved));
    REQUIRE(id > 0);
    REQUIRE(repo.createSavedCollection("kick 80-100", "{}") == 0); // name is case-insensitive

    auto all = repo.smartCollections();
    REQUIRE(all.size() == 1);
    REQUIRE(all.front().name == "Kick 80-100");
    LibraryFilter loaded;
    REQUIRE(deserializeCollectionFilter(all.front().filters, loaded));
    const auto page = repo.query(loaded, 10, 0);
    REQUIRE(page.total == 1);
    REQUIRE(page.samples.front().id == kick);

    REQUIRE(repo.renameSavedCollection(id, "Kick bed"));
    REQUIRE_FALSE(repo.renameSavedCollection(id, "   "));
    REQUIRE(repo.smartCollections().front().name == "Kick bed");
    REQUIRE(repo.deleteSavedCollection(id));
    REQUIRE(repo.smartCollections().empty());
    REQUIRE_FALSE(repo.deleteSavedCollection(id));
}
TEST_CASE("The collection list keeps its height and ignores an identical refresh",
          "[collections][ui]")
{
    CollectionList list;
    list.setEntries({ { 1, "Kick bed" }, { 2, "Foley feet" } });
    REQUIRE(list.count() == 2);
    REQUIRE(list.preferredHeight() == 46);
    list.setEntries({ { 1, "Kick bed" }, { 2, "Foley feet" } });
    REQUIRE(list.count() == 2);
    list.setEntries({});
    REQUIRE(list.count() == 0);
    REQUIRE(list.preferredHeight() == 0);
}
TEST_CASE("A manual structure override decides whether BPM applies", "[collections][structure]")
{
    TestDirectory t;
    Database db(t.dir.getChildFile("structure-override.sqlite"));
    SampleRepository repo(db);
    repo.createTables();
    const auto id = addSample(repo, "hit.wav");
    publish(repo, id, "kick", "one-shot", 128.0);

    auto display = repo.smartDisplays({ id })[id];
    REQUIRE(display.structure == "one-shot");
    REQUIRE_FALSE(display.hasBpm);
    REQUIRE(display.bpmState == SmartState::NotApplicable);

    SmartOverride loop;
    loop.textValue = "loop";
    repo.setSmartOverride(id, SmartField::Structure, loop);
    display = repo.smartDisplays({ id })[id];
    REQUIRE(display.structure == "loop");
    REQUIRE(display.hasBpm);
    REQUIRE(display.bpm == Catch::Approx(128.0));

    SmartOverride shot;
    shot.textValue = "one-shot";
    repo.setSmartOverride(id, SmartField::Structure, shot);
    display = repo.smartDisplays({ id })[id];
    REQUIRE(display.structure == "one-shot");
    REQUIRE_FALSE(display.hasBpm);
    REQUIRE(display.bpmState == SmartState::NotApplicable);

    repo.clearSmartOverride(id, SmartField::Structure);
    display = repo.smartDisplays({ id })[id];
    REQUIRE(display.structure == "one-shot");
    REQUIRE_FALSE(display.hasBpm);
    REQUIRE(display.structureOverride == OverrideState::None);
}
