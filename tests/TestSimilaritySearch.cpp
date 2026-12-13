#include "core/database/SampleRepository.h"
#include "core/dsp/BasicAnalyzer.h"
#include "core/dsp/FeatureExtractorV2.h"
#include "core/search/SimilaritySearch.h"
#include "ui/MainComponent.h"
#include "ui/library/FileListPanel.h"
#include "TestHelpers.h"
#include <algorithm>
#include <catch2/catch_test_macros.hpp>

using namespace sonicator;
using namespace sonicator::search;

namespace {

SampleRepository::SampleVector vectorFor(int64_t id, float base, juce::String hash = {})
{
    SampleRepository::SampleVector vector;
    vector.sampleId = id;
    vector.fileHash = std::move(hash);
    vector.featureVersion = FeatureExtractorV2::version();
    vector.inBandShare = 0.9f;
    vector.values.assign(SimilarityIndex::dimensions(), base);
    return vector;
}

int64_t addSample(SampleRepository& repository, const juce::File& file, const juce::String& hash = {})
{
    SampleRecord record;
    record.filePath = file.getFullPathName();
    record.fileName = file.getFileName();
    record.fileHash = hash.isNotEmpty() ? hash : "hash-" + file.getFileName();
    record.version = 1;
    return repository.upsert(record);
}

int64_t analyzeSample(SampleRepository& repository, const juce::File& file)
{
    auto record = BasicAnalyzer().analyze(file);
    record.fileName = file.getFileName();
    return repository.upsert(record);
}

int tableRows(juce::Component& root)
{
    auto* library = dynamic_cast<FileListPanel*>(findDescendantWithID(root, "library"));
    if (library == nullptr) return -1;
    for (auto* child : library->getChildren())
        if (auto* table = dynamic_cast<juce::TableListBox*>(child)) return table->getNumRows();
    return -1;
}

// A different pattern per id, so a background is genuinely unlike the query and unlike itself.
SearchVector patternVector(int64_t id, juce::String hash = {})
{
    auto vector = vectorFor(id, 0.5f, std::move(hash));
    for (int i = 0; i < SimilarityIndex::dimensions(); ++i)
    {
        // A small integer mixer, so every (id, dimension) pair is an independent value.
        auto x = (juce::uint32) id * 2654435761u + (juce::uint32) i * 40503u;
        x ^= x >> 13; x *= 0x5bd1e995u; x ^= x >> 15;
        vector.values[(size_t) i] = (float) (x & 0xffffu) / 65535.0f;
    }
    return vector;
}

// A varied background set: the normalisation is taken from real spread, as it is in a catalog,
// not from three constants that make every difference infinite.
void fillBackground(SimilarityIndex& index)
{
    for (int64_t id = 1; id <= 40; ++id) index.add(patternVector(id));
}

SearchVector perturbed(const SearchVector& source, int64_t id, float delta, juce::String hash = {})
{
    auto vector = source;
    vector.sampleId = id;
    vector.fileHash = std::move(hash);
    vector.values[0] += delta;
    return vector;
}

} // namespace

TEST_CASE("the metric treats layout as a tie-breaker and timbre as a difference",
          "[search][similar]")
{
    SimilarityIndex index;
    fillBackground(index);
    const auto query = patternVector(500);
    auto stereoShift = query;
    for (int i = 82; i <= 83; ++i) stereoShift.values[(size_t) i] = 0.9f;
    auto mfccShift = query;
    for (int i = 38; i <= 50; ++i) mfccShift.values[(size_t) i] = 0.9f;

    CHECK(index.compare(query, stereoShift) < index.compare(query, mfccShift));
}

TEST_CASE("a ranking lists the close sounds in order and drops the unrelated tail",
          "[search][similar]")
{
    SimilarityIndex index;
    fillBackground(index);
    const auto query = patternVector(500);
    auto closest = perturbed(query, 601, 0.002f);
    auto closer = perturbed(query, 602, 0.006f);
    auto close = perturbed(query, 603, 0.012f);
    auto unrelated = patternVector(604);
    for (auto* vector : { &closest, &closer, &close, &unrelated }) index.add(*vector);

    const auto ranked = index.rank(query, 50);
    REQUIRE(ranked.size() == 3);
    CHECK(ranked[0] == 601);
    CHECK(ranked[1] == 602);
    CHECK(ranked[2] == 603);
    CHECK(std::find(ranked.begin(), ranked.end(), 604) == ranked.end());
}

TEST_CASE("every close sound is listed, not just the first fifty", "[search][similar]")
{
    SimilarityIndex index;
    fillBackground(index);
    const auto query = patternVector(900);
    std::vector<int64_t> ids;
    for (int k = 0; k < 60; ++k)
    {
        auto vector = perturbed(query, 1000 + k, 0.001f * (float) (k + 1));
        ids.push_back(vector.sampleId);
        index.add(vector);
    }
    const auto ranked = index.rank(query);
    REQUIRE(ranked.size() >= 60);
    for (const auto id : ids)
        CHECK(std::find(ranked.begin(), ranked.end(), id) != ranked.end());
}

TEST_CASE("nothing close enough means no results at all", "[search][similar]")
{
    SimilarityIndex index;
    fillBackground(index);
    // A flat, loud description is unlike every file in this set.
    const auto query = vectorFor(701, 0.95f);
    CHECK(index.rank(query, 50).empty());
}

TEST_CASE("a ranking never offers the query or a byte-identical copy", "[search][similar]")
{
    SimilarityIndex index;
    fillBackground(index);
    const auto query = patternVector(800, "q");
    index.add(query);
    auto original = perturbed(query, 801, 0.001f, "same");
    auto copy = perturbed(query, 802, 0.003f, "same");
    auto other = perturbed(query, 803, 0.005f, "other");
    index.add(original);
    index.add(copy);
    index.add(other);

    const auto ranked = index.rank(query, 10);
    REQUIRE(ranked.size() == 2);
    // One of the two identical files stands for the group, never both.
    CHECK((ranked[0] == 801 || ranked[0] == 802));
    CHECK(ranked[1] == 803);
    CHECK(std::find(ranked.begin(), ranked.end(), 800) == ranked.end());
}

TEST_CASE("an empty index ranks nothing and a catalogue without variation stays finite",
          "[search][similar]")
{
    SimilarityIndex index;
    CHECK(index.rank(vectorFor(1, 0.5f), 10).empty());
    // A fully mono library has one stereo value everywhere: the dimension must be skipped, not
    // divided by a zero spread.
    for (int64_t id = 1; id <= 3; ++id) index.add(vectorFor(id, 0.5f));
    const auto ranked = index.rank(vectorFor(9, 0.5f), 10);
    CHECK(ranked.size() == 3);
}

TEST_CASE("the vector cache round-trips, skips stale entries and follows a changed file",
          "[search][similar][catalog]")
{
    TestDirectory directory;
    const auto first = directory.wave("first.wav", 220.0);
    const auto second = directory.wave("second.wav", 440.0);
    Database db(directory.dir.getChildFile("catalog.sqlite"));
    SampleRepository repository(db);
    repository.createTables();
    const auto firstId = addSample(repository, first, "hash-a");
    const auto secondId = addSample(repository, second, "hash-b");
    const auto version = FeatureExtractorV2::version();

    REQUIRE(repository.countSearchableSamples() == 2);
    CHECK(repository.sampleIdsMissingVector(version).size() == 2);

    auto stored = vectorFor(firstId, 0.4f, "hash-a");
    repository.storeSampleVector(stored);
    REQUIRE(repository.searchableSampleVectors(version).size() == 1);
    const auto readBack = repository.sampleVector(firstId);
    REQUIRE(readBack.has_value());
    CHECK(readBack->values.size() == SimilarityIndex::dimensions());
    CHECK(readBack->values[0] == stored.values[0]);
    CHECK(repository.sampleIdsMissingVector(version).size() == 1);

    // The same file described again is not missing, so a second pass does no work.
    repository.storeSampleVector(stored);
    CHECK(repository.sampleIdsMissingVector(version).size() == 1);

    // A file that changed has a new hash: the entry measured from the old bytes must not be
    // compared any more, even though the row and its id stay.
    auto changed = repository.findByPath(first.getFullPathName());
    REQUIRE(changed.has_value());
    changed->fileHash = "hash-a-new";
    repository.upsert(*changed);
    CHECK(repository.sampleIdsMissingVector(version).size() == 2);
    CHECK(repository.searchableSampleVectors(version).empty());

    // A different extractor version invalidates every entry without deleting it.
    CHECK(repository.sampleIdsMissingVector(version + 1).size() == 2);

    // The paged missing list moves past ids that could not be described.
    const auto page = repository.sampleIdsMissingVector(version, 1, 0);
    REQUIRE(page.size() == 1);
    CHECK(page[0] == firstId);
    const auto next = repository.sampleIdsMissingVector(version, 10, page[0]);
    REQUIRE(next.size() == 1);
    CHECK(next[0] == secondId);

    // The background pass writes descriptions in one transaction per batch; the cache reads the
    // same rows it would after a single write.
    repository.storeSampleVectors({ vectorFor(firstId, 0.4f, "hash-a-new"),
                                    vectorFor(secondId, 0.6f, "hash-b") });
    CHECK(repository.searchableSampleVectors(version).size() == 2);
    CHECK(repository.sampleIdsMissingVector(version).empty());
}

TEST_CASE("ignored, missing and container rows stay out of the similarity cache",
          "[search][similar][catalog]")
{
    TestDirectory directory;
    const auto present = directory.wave("present.wav", 220.0);
    const auto absent = directory.dir.getChildFile("absent.wav");
    Database db(directory.dir.getChildFile("catalog.sqlite"));
    SampleRepository repository(db);
    repository.createTables();
    const auto presentId = addSample(repository, present);
    const auto absentId = addSample(repository, absent);
    repository.setMissing({ absentId });

    auto record = repository.findById(presentId);
    REQUIRE(record.has_value());
    auto container = *record;
    container.filePath = "C:/disc.iso::inside.wav";
    container.fileName = "inside.wav";
    container.containerPath = "C:/disc.iso";
    const auto containerId = repository.upsert(container);

    repository.ignorePath(present.getFullPathName(), false);

    const auto missing = repository.sampleIdsMissingVector(FeatureExtractorV2::version(), 20, 0);
    CHECK(std::find(missing.begin(), missing.end(), presentId) == missing.end());
    CHECK(std::find(missing.begin(), missing.end(), absentId) == missing.end());
    CHECK(std::find(missing.begin(), missing.end(), containerId) == missing.end());
    CHECK(repository.countSearchableSamples() == 0);
}

TEST_CASE("the library query shows exactly the result set in similarity order",
          "[search][similar][catalog]")
{
    TestDirectory directory;
    Database db(directory.dir.getChildFile("catalog.sqlite"));
    SampleRepository repository(db);
    repository.createTables();
    const auto a = addSample(repository, directory.wave("alpha.wav", 220.0));
    const auto b = addSample(repository, directory.wave("beta.wav", 330.0));
    const auto c = addSample(repository, directory.wave("gamma.wav", 440.0));
    (void) b;

    LibraryFilter filter;
    filter.similarView = true;
    filter.similarOrdered = true;
    filter.idOrder = { c, a };
    const auto page = repository.query(filter, 100, 0);
    REQUIRE(page.total == 2);
    REQUIRE(page.samples.size() == 2);
    CHECK(page.samples[0].id == c);
    CHECK(page.samples[1].id == a);

    // The mode is on before the first ranking arrives: it shows nothing, never the whole library.
    filter.idOrder.clear();
    const auto empty = repository.query(filter, 100, 0);
    CHECK(empty.total == 0);
    CHECK(empty.samples.empty());

    // A header click inside the results reorders the same rows instead of leaving the set.
    filter.idOrder = { c, a };
    filter.similarOrdered = false;
    filter.sort = LibrarySort::Name;
    filter.ascending = true;
    const auto sorted = repository.query(filter, 100, 0);
    REQUIRE(sorted.samples.size() == 2);
    CHECK(sorted.samples[0].id == a);
    CHECK(sorted.samples[1].id == c);
}

TEST_CASE("a result set larger than the old SQLite parameter limit still opens",
          "[search][similar][catalog]")
{
    TestDirectory directory;
    Database db(directory.dir.getChildFile("catalog.sqlite"));
    SampleRepository repository(db);
    repository.createTables();
    std::vector<int64_t> ids;
    for (int i = 0; i < 1200; ++i)
    {
        const auto file = directory.dir.getChildFile("s" + juce::String(i) + ".wav");
        ids.push_back(addSample(repository, file, "hash-" + juce::String(i)));
    }

    LibraryFilter filter;
    filter.similarView = true;
    filter.similarOrdered = true;
    filter.idOrder = ids;
    const auto page = repository.query(filter, 50, 0);
    CHECK(page.total == 1200);
    REQUIRE(page.samples.size() == 50);
    // The similarity order survives the IN list and the CASE order.
    CHECK(page.samples.front().id == ids.front());
    const auto all = repository.queryIds(filter);
    REQUIRE(all.size() == 1200);
    CHECK(all.front() == ids.front());
    CHECK(all.back() == ids.back());
}

TEST_CASE("the background pass describes the query's folder and kind first",
          "[search][similar][catalog]")
{
    TestDirectory directory;
    Database db(directory.dir.getChildFile("catalog.sqlite"));
    SampleRepository repository(db);
    repository.createTables();
    const auto loopInOtherFolder = directory.wave("lib/LoopsOther/a.wav", 220.0);
    const auto queryFile = directory.wave("lib/LoopsQuery/q.wav", 240.0);
    const auto oneShot = directory.wave("lib/OneShots/o.wav", 3000.0);
    const auto otherId = addSample(repository, loopInOtherFolder);
    const auto queryId = addSample(repository, queryFile);
    const auto oneShotId = addSample(repository, oneShot);

    SmartResult loop;
    loop.structure = "loop";
    loop.structureState = SmartState::Resolved;
    repository.setSmartResult(queryId, loop);
    repository.setSmartResult(otherId, loop);
    SmartResult shot;
    shot.structure = "one-shot";
    shot.structureState = SmartState::Resolved;
    repository.setSmartResult(oneShotId, shot);

    const auto version = FeatureExtractorV2::version();
    const auto order = repository.sampleIdsToDescribe(
        version, queryFile.getParentDirectory().getFullPathName(), "loop");
    REQUIRE(order.size() == 3);
    CHECK(order[0] == queryId);   // the folder the user is standing in
    CHECK(order[1] == otherId);   // the same confirmed shape
    CHECK(order[2] == oneShotId); // the rest of the catalog, still in scope

    // A row that already has a current vector is not described again.
    auto stored = vectorFor(queryId, 0.5f, repository.findById(queryId)->fileHash);
    repository.storeSampleVector(stored);
    const auto after = repository.sampleIdsToDescribe(
        version, queryFile.getParentDirectory().getFullPathName(), "loop");
    CHECK(std::find(after.begin(), after.end(), queryId) == after.end());
    CHECK(after.size() == 2);
}

TEST_CASE("find similar describes real audio and publishes a ranked list",
          "[search][similar][catalog]")
{
    TestDirectory directory;
    const auto queryFile = directory.wave("query.wav", 440.0);
    Database db(directory.dir.getChildFile("catalog.sqlite"));
    SampleRepository repository(db);
    repository.createTables();
    const auto queryId = addSample(repository, queryFile, "hash-query");

    SampleRepository::SampleVector described;
    REQUIRE(SimilarityService::describeSample(repository, queryId, described).isEmpty());
    CHECK(described.sampleId == queryId);
    CHECK(described.values.size() == SimilarityIndex::dimensions());
    CHECK(described.featureVersion == FeatureExtractorV2::version());

    // A varied background so the normalisation is realistic, then three close neighbours as a warm
    // cache would already hold them.
    for (int k = 0; k < 20; ++k)
    {
        const auto file = directory.dir.getChildFile("far" + juce::String(k) + ".wav");
        const auto hash = "hash-far-" + juce::String(k);
        const auto id = addSample(repository, file, hash);
        repository.storeSampleVector(patternVector(id, hash));
    }
    std::vector<int64_t> neighbours;
    for (int k = 1; k <= 3; ++k)
    {
        const auto file = directory.dir.getChildFile("near" + juce::String(k) + ".wav");
        const auto hash = "hash-near-" + juce::String(k);
        const auto id = addSample(repository, file, hash);
        auto vector = described;
        vector.sampleId = id;
        vector.fileHash = hash;
        vector.values[0] += 0.002f * (float) k;
        repository.storeSampleVector(vector);
        neighbours.push_back(id);
    }

    SimilarityService service(repository);
    REQUIRE(service.start(queryId, 10));
    for (int waited = 0; waited < 10000 && service.isRunning(); waited += 20)
        juce::Thread::sleep(20);
    REQUIRE_FALSE(service.isRunning());
    const auto progress = service.progress();
    CHECK(progress.complete);
    CHECK(progress.analysed == 24);

    std::vector<int64_t> ranked;
    uint64_t generation = 0;
    REQUIRE(service.takeResult(ranked, generation));
    CHECK(ranked.size() == 3);
    CHECK(std::find(ranked.begin(), ranked.end(), queryId) == ranked.end());
    for (const auto id : neighbours)
        CHECK(std::find(ranked.begin(), ranked.end(), id) != ranked.end());
}

TEST_CASE("find similar puts its results in the main table and the chip leaves the mode",
          "[ui][similar]")
{
    TestDirectory directory;
    const auto low = directory.wave("low.wav", 110.0);
    const auto mid = directory.wave("mid.wav", 440.0);
    const auto high = directory.wave("high.wav", 3000.0);
    const auto catalog = directory.dir.getChildFile("catalog.sqlite");
    int64_t midId = 0;
    {
        Database db(catalog);
        SampleRepository repository(db);
        repository.createTables();
        const auto lowId = analyzeSample(repository, low);
        midId = analyzeSample(repository, mid);
        const auto highId = analyzeSample(repository, high);
        // A warm cache: the two other files already carry the query's description, so the result
        // set is deterministic instead of depending on how three pure tones happen to compare.
        SearchVector described;
        REQUIRE(SimilarityService::describeSample(repository, midId, described).isEmpty());
        for (const auto id : { lowId, highId })
        {
            auto vector = described;
            vector.sampleId = id;
            vector.fileHash = repository.findById(id)->fileHash;
            repository.storeSampleVector(vector);
        }
    }

    MainComponent app(catalog, false);
    app.setSize(1100, 700);
    app.resized();
    REQUIRE(tableRows(app) == 3);

    REQUIRE(app.findSimilarFor(midId));
    // The whole flow runs on the real window: the worker describes the catalog, the timer picks
    // the ranking up and the table shows exactly those rows.
    REQUIRE(pumpUntil([&app] { return tableRows(app) == 2; }, 20000));

    auto* chip = dynamic_cast<juce::Button*>(findDescendantWithID(app, "similarChip"));
    REQUIRE(chip != nullptr);
    CHECK(chip->isVisible());
    CHECK(chip->getButtonText().startsWith("Similar: mid.wav"));

    chip->onClick();
    CHECK(tableRows(app) == 3);
    CHECK_FALSE(chip->isVisible());
}

TEST_CASE("a file from outside the catalog is a valid reference", "[search][similar][catalog]")
{
    TestDirectory directory;
    const auto queryFile = directory.wave("outside/query.wav", 440.0);
    Database db(directory.dir.getChildFile("catalog.sqlite"));
    SampleRepository repository(db);
    repository.createTables();
    const auto cataloguedCopy = addSample(repository, queryFile, "hash-query");

    SearchVector described;
    REQUIRE(SimilarityService::describeFile(queryFile, {}, described).isEmpty());
    CHECK(described.sampleId == 0);

    std::vector<int64_t> neighbours;
    for (int k = 1; k <= 2; ++k)
    {
        const auto file = directory.dir.getChildFile("near" + juce::String(k) + ".wav");
        const auto hash = "hash-near-" + juce::String(k);
        const auto id = addSample(repository, file, hash);
        auto vector = described;
        vector.sampleId = id;
        vector.fileHash = hash;
        repository.storeSampleVector(vector);
        neighbours.push_back(id);
    }

    SimilarityService service(repository);
    REQUIRE(service.startFile(queryFile, 10));
    for (int waited = 0; waited < 10000 && service.isRunning(); waited += 20)
        juce::Thread::sleep(20);
    REQUIRE_FALSE(service.isRunning());

    std::vector<int64_t> ranked;
    uint64_t generation = 0;
    REQUIRE(service.takeResult(ranked, generation));
    REQUIRE(ranked.size() == 2);
    for (const auto id : neighbours)
        CHECK(std::find(ranked.begin(), ranked.end(), id) != ranked.end());
    // The same file is catalogued under this path: its own row must not be offered as a match.
    CHECK(std::find(ranked.begin(), ranked.end(), cataloguedCopy) == ranked.end());

    CHECK_FALSE(service.startFile(directory.dir.getChildFile("missing.wav"), 10));
}

TEST_CASE("the whole-library pass describes every searchable file and resumes",
          "[search][similar][catalog]")
{
    TestDirectory directory;
    Database db(directory.dir.getChildFile("catalog.sqlite"));
    SampleRepository repository(db);
    repository.createTables();
    for (int i = 0; i < 6; ++i)
        addSample(repository, directory.wave("f" + juce::String(i) + ".wav", 200.0 + 40.0 * i),
                  "h" + juce::String(i));
    const auto version = FeatureExtractorV2::version();
    CHECK(repository.sampleIdsMissingVector(version).size() == 6);

    search::LibraryVectorPass pass(repository);
    pass.start();
    REQUIRE(pass.waitUntilFinished(60000));
    const auto first = pass.progress();
    CHECK(first.complete);
    CHECK(first.total == 6);
    CHECK(first.processed == 6);
    CHECK(repository.sampleIdsMissingVector(version).empty());

    // Nothing left: a second pass finishes at once and reports the same coverage.
    pass.start();
    REQUIRE(pass.waitUntilFinished(60000));
    CHECK(pass.progress().complete);
    CHECK(pass.progress().processed == 6);

    // A file added later is the only work of the next pass.
    addSample(repository, directory.wave("late.wav", 300.0), "h-late");
    pass.start();
    REQUIRE(pass.waitUntilFinished(60000));
    CHECK(pass.progress().complete);
    CHECK(pass.progress().total == 7);
    CHECK(pass.progress().processed == 7);
}

TEST_CASE("a dropped file fills the main table like a catalog reference", "[ui][similar]")
{
    TestDirectory directory;
    const auto first = directory.wave("first.wav", 220.0);
    const auto second = directory.wave("second.wav", 330.0);
    const auto third = directory.wave("third.wav", 550.0);
    const auto outside = directory.wave("outside/query.wav", 440.0);
    const auto catalog = directory.dir.getChildFile("catalog.sqlite");
    {
        Database db(catalog);
        SampleRepository repository(db);
        repository.createTables();
        const auto firstId = analyzeSample(repository, first);
        const auto secondId = analyzeSample(repository, second);
        analyzeSample(repository, third);
        // Both catalogued files already carry the outside reference's description: the table must
        // show two rows however the raw tones compare.
        SearchVector described;
        REQUIRE(SimilarityService::describeFile(outside, {}, described).isEmpty());
        for (const auto id : { firstId, secondId })
        {
            auto vector = described;
            vector.sampleId = id;
            vector.fileHash = repository.findById(id)->fileHash;
            repository.storeSampleVector(vector);
        }
    }

    MainComponent app(catalog, false);
    app.setSize(1100, 700);
    app.resized();
    REQUIRE(tableRows(app) == 3);

    REQUIRE(app.findSimilarForFile(outside));
    // The whole catalog has three rows; only the two close ones are results.
    REQUIRE(pumpUntil([&app] { return tableRows(app) == 2; }, 20000));
    auto* chip = dynamic_cast<juce::Button*>(findDescendantWithID(app, "similarChip"));
    REQUIRE(chip != nullptr);
    CHECK(chip->getButtonText().startsWith("Similar: query.wav"));

    // A missing or wrong-format path is refused instead of starting an empty search.
    CHECK_FALSE(app.findSimilarForFile(directory.dir.getChildFile("missing.wav")));
    CHECK_FALSE(app.findSimilarForFile(catalog));
}

TEST_CASE("SimilarityIndex handles in-place vector updates and larger reserved catalogs",
          "[search][similar]")
{
    SimilarityIndex index;
    index.reserve(5000);
    for (int64_t id = 1; id <= 4990; ++id)
        index.add(patternVector(id));

    const auto query = patternVector(9000, "q-hash");
    auto nearMatch = perturbed(query, 9001, 0.002f, "dup-hash");
    auto dupMatch = perturbed(query, 9002, 0.005f, "dup-hash");
    auto farCandidate = perturbed(query, 9003, 0.003f, "other-hash");
    index.add(nearMatch);
    index.add(dupMatch);
    index.add(farCandidate);
    CHECK(index.size() == 4993);

    // Overwrite farCandidate in place so it becomes much more distant (exercises statsDirty 2-pass recompute).
    index.add(patternVector(9003, "other-hash"));
    CHECK(index.size() == 4993);

    const auto ranked = index.rank(query, 50);
    REQUIRE(ranked.size() == 1);
    CHECK(ranked[0] == 9001);
}
