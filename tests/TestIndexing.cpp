#include "core/database/CatalogDbInternal.h"
#include "core/ucs/EmbeddedUcs.h"
#include "core/audio/AudioEngine.h"
#include "core/settings/AppSettings.h"
#include <cstdio>
#include "core/jobs/AnalysisPermit.h"
#include "core/smart/SmartAnalysisService.h"
#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>
#include <thread>
#include <unordered_set>
#include "core/indexing/IndexingService.h"
#include "TestHelpers.h"
#include <sqlite3.h>
using namespace sonicator;
TEST_CASE("Indexer persists, skips unchanged files, detects duplicates and retries changes", "[indexing]")
{
    TestDirectory t;
    auto audio = t.dir.getChildFile("audio"); audio.createDirectory();
    t.wave("audio/tone.wav", 440);
    t.dir.getChildFile("audio/tone.wav").copyFileTo(audio.getChildFile("copy.wav"));
    audio.getChildFile("corrupt.wav").replaceWithText("bad");
    Database db(t.dir.getChildFile("catalog.sqlite")); SampleRepository repo(db); repo.createTables();
    IndexingService index(repo);
    juce::StringArray roots { audio.getFullPathName() };
    REQUIRE(index.start(roots)); REQUIRE(index.waitUntilFinished(10000));
    auto p = index.progress();
    REQUIRE(p.processed == 3); REQUIRE(p.analyzed == 2); REQUIRE(p.failed == 1);
    CHECK(p.newFiles == 3); CHECK(p.changedFiles == 0);
    REQUIRE(p.duplicates == 1); REQUIRE(repo.count() == 3);
    REQUIRE(repo.roots().size() == 1);
    LibraryFilter duplicateFilter; duplicateFilter.hideDuplicates = true;
    REQUIRE(repo.query(duplicateFilter).total == 2); // copy.wav hidden, tone + corrupt remain
    auto old = repo.findByPath(audio.getChildFile("tone.wav").getFullPathName()); REQUIRE(old);
    REQUIRE(index.start(roots)); REQUIRE(index.waitUntilFinished(10000));
    p = index.progress(); REQUIRE(p.skipped == 2); REQUIRE(p.failed == 1); // bad files can be retried
    CHECK(p.newFiles == 0); CHECK(p.changedFiles == 0);
    t.wave("audio/tone.wav", 220, 1, 22050);
    REQUIRE(index.start(roots)); REQUIRE(index.waitUntilFinished(10000));
    CHECK(index.progress().changedFiles == 1);
    auto updated = repo.findByPath(audio.getChildFile("tone.wav").getFullPathName()); REQUIRE(updated);
    REQUIRE(updated->id == old->id); REQUIRE(updated->duration == 0.5);
    REQUIRE(updated->fileHash != old->fileHash);
    REQUIRE(repo.count() == 3);
    REQUIRE(index.start(roots, true)); REQUIRE(index.waitUntilFinished(10000));
    REQUIRE(index.progress().skipped == 0);
    CHECK(index.progress().changedFiles == 0);
}
TEST_CASE("Missing-file restoration and analyzer-version invalidation keep stable identities", "[indexing]")
{
    TestDirectory t; auto file = t.wave("audio/tone.wav");
    Database db(t.dir.getChildFile("catalog.sqlite")); SampleRepository repo(db); repo.createTables();
    IndexingService index(repo); juce::StringArray roots { file.getParentDirectory().getFullPathName() };
    REQUIRE(index.start(roots)); REQUIRE(index.waitUntilFinished(10000));
    auto original = repo.findByPath(file.getFullPathName()); REQUIRE(original);
    auto obsolete = *original; obsolete.version = basicFeaturesVersion-1; repo.upsert(obsolete);
    REQUIRE(index.start(roots)); REQUIRE(index.waitUntilFinished(10000));
    REQUIRE(index.progress().analyzed == 1); REQUIRE(index.progress().skipped == 0);
    REQUIRE(file.deleteFile());
    REQUIRE(index.start(roots)); REQUIRE(index.waitUntilFinished(10000));
    REQUIRE(repo.findByPath(file.getFullPathName())->missing);
    t.wave("audio/tone.wav");
    REQUIRE(index.start(roots)); REQUIRE(index.waitUntilFinished(10000));
    auto restored = repo.findByPath(file.getFullPathName()); REQUIRE(restored);
    REQUIRE_FALSE(restored->missing); REQUIRE(restored->id == original->id);
}
TEST_CASE("Missing files are detected from the discovery set without touching other roots", "[indexing]")
{
    TestDirectory t;
    auto audio = t.dir.getChildFile("audio"); audio.createDirectory();
    t.wave("audio/keep.wav", 440); t.wave("audio/gone.wav", 550);
    Database db(t.dir.getChildFile("catalog.sqlite")); SampleRepository repo(db); repo.createTables();
    IndexingService index(repo);
    REQUIRE(index.start({audio.getFullPathName()})); REQUIRE(index.waitUntilFinished(10000));
    REQUIRE(repo.count() == 2);
    SampleRecord outside; outside.filePath = "/elsewhere/not-scanned.wav"; outside.fileName = "not-scanned.wav";
    outside.fileHash = "h"; outside.version = basicFeaturesVersion; repo.upsert(outside);
    REQUIRE(audio.getChildFile("gone.wav").deleteFile());
    REQUIRE(index.start({audio.getFullPathName()})); REQUIRE(index.waitUntilFinished(10000));
    REQUIRE(repo.findByPath(audio.getChildFile("gone.wav").getFullPathName())->missing);
    REQUIRE_FALSE(repo.findByPath(audio.getChildFile("keep.wav").getFullPathName())->missing);
    REQUIRE_FALSE(repo.findByPath("/elsewhere/not-scanned.wav")->missing);
    REQUIRE_FALSE(index.progress().finalizing);
}
TEST_CASE("Rows written with the current feature version are skipped, not reanalyzed", "[indexing][version]")
{
    TestDirectory t; auto file = t.wave("audio/tone.wav");
    auto dbPath = t.dir.getChildFile("catalog.sqlite");
    Database db(dbPath); SampleRepository repo(db); repo.createTables();
    auto analyzed = BasicAnalyzer().analyzeAndHash(file);
    analyzed.fileSize = file.getSize(); analyzed.dateModified = file.getLastModificationTime().toMilliseconds();
    analyzed.version = 1; repo.upsert(analyzed);
    REQUIRE(basicFeaturesVersion == 1);
    IndexingService index(repo);
    REQUIRE(index.start({file.getParentDirectory().getFullPathName()})); REQUIRE(index.waitUntilFinished(10000));
    REQUIRE(index.progress().skipped == 1);
    REQUIRE(index.progress().analyzed == 0);
}
TEST_CASE("A record absent from discovery is only marked missing when the file is gone", "[indexing]")
{
    TestDirectory t; auto present = t.wave("audio/present.wav", 440);
    juce::StringArray roots { present.getParentDirectory().getFullPathName() };
    std::unordered_set<std::string> discovered;
    std::vector<PathEntry> rows {
        { 1, present.getFullPathName(), false },
        { 2, present.getParentDirectory().getChildFile("gone.wav").getFullPathName(), false },
        { 3, present.getFullPathName(), true },
        { 4, "/elsewhere/outside.wav", false },
        { 5, "/Library/image.iso::/KICK.WAV", false, "/Library/image.iso" }
    };
    REQUIRE(findMissingIds(rows, discovered, roots) == std::vector<int64_t>{ 2 });
}
TEST_CASE("Indexer cancellation and unavailable folders are explicit", "[indexing]")
{
    TestDirectory t; Database db(t.dir.getChildFile("catalog.sqlite"));
    SampleRepository repo(db); repo.createTables(); IndexingService index(repo);
    REQUIRE(index.start({t.dir.getChildFile("absent").getFullPathName()}));
    REQUIRE(index.waitUntilFinished(10000));
    REQUIRE(index.progress().message.isNotEmpty()); REQUIRE_FALSE(index.progress().running);
    t.wave("large.wav", 440, 1, 44100 * 5);
    REQUIRE(index.start({t.dir.getFullPathName()}));
    index.setPaused(true); index.cancel();
    REQUIRE(index.waitUntilFinished(10000));
    REQUIRE(index.progress().cancelled);
}
TEST_CASE("New-file scan analyzes only paths absent from the catalog and leaves missing records", "[indexing][new-files]")
{
    TestDirectory t;
    auto audio = t.dir.getChildFile("audio"); audio.createDirectory();
    t.wave("audio/known.wav", 440); t.wave("audio/gone.wav", 550);
    auto dbPath = t.dir.getChildFile("catalog.sqlite");
    Database db(dbPath); SampleRepository repo(db); repo.createTables();
    IndexingService index(repo);
    juce::StringArray roots { audio.getFullPathName() };
    REQUIRE(index.start(roots)); REQUIRE(index.waitUntilFinished(10000));
    REQUIRE(repo.count() == 2);
    const auto knownPath = audio.getChildFile("known.wav").getFullPathName();
    const auto gonePath = audio.getChildFile("gone.wav").getFullPathName();
    const auto knownBefore = *repo.findByPath(knownPath);

    REQUIRE(audio.getChildFile("gone.wav").deleteFile());
    t.wave("audio/new.wav", 660);
    REQUIRE(index.startNewOnly(roots)); REQUIRE(index.waitUntilFinished(10000));
    auto p = index.progress();
    REQUIRE(p.analyzed == 1); REQUIRE(p.skipped == 1); REQUIRE(p.processed == 2);
    REQUIRE(p.message == "New-file scan complete");
    REQUIRE(repo.count() == 3);
    REQUIRE(repo.findByPath(audio.getChildFile("new.wav").getFullPathName()).has_value());
    // The additive mode never reconciles missing paths.
    REQUIRE_FALSE(repo.findByPath(gonePath)->missing);
    REQUIRE(repo.findByPath(knownPath)->id == knownBefore.id);
    REQUIRE(repo.findByPath(knownPath)->fileHash == knownBefore.fileHash);

    // A known path is skipped even when the file changed on disk.
    t.wave("audio/new.wav", 220);
    REQUIRE(index.startNewOnly(roots)); REQUIRE(index.waitUntilFinished(10000));
    p = index.progress();
    REQUIRE(p.analyzed == 0); REQUIRE(p.skipped == 2);
    REQUIRE(index.progress().message == "New-file scan complete");
}
TEST_CASE("Cancelled reanalysis keeps the previous successful row", "[indexing][cancel]")
{
    TestDirectory t;
    auto file = t.wave("audio/long.wav", 440);
    auto dbPath = t.dir.getChildFile("catalog.sqlite");
    Database db(dbPath); SampleRepository repo(db); repo.createTables();
    IndexingService index(repo);
    juce::StringArray roots { file.getParentDirectory().getFullPathName() };
    REQUIRE(index.start(roots)); REQUIRE(index.waitUntilFinished(10000));
    auto original = repo.findByPath(file.getFullPathName()); REQUIRE(original);

    // A 600-second sparse WAV at the same path forces a reanalysis that is slow enough to cancel.
    REQUIRE(file.deleteFile());
    constexpr int frames = 44100 * 600;
    const int bytes = frames * 2;
    {
        auto stream = file.createOutputStream(); REQUIRE(stream != nullptr);
        stream->write("RIFF",4); stream->writeInt(bytes+36); stream->write("WAVEfmt ",8);
        stream->writeInt(16); stream->writeShort(1); stream->writeShort(1);
        stream->writeInt(44100); stream->writeInt(88200); stream->writeShort(2); stream->writeShort(16);
        stream->write("data",4); stream->writeInt(bytes);
        REQUIRE(stream->setPosition((int64_t) bytes+43)); stream->writeByte(0);
    }
    REQUIRE(index.start(roots, true));
    index.cancel();
    REQUIRE(index.waitUntilFinished(10000));
    REQUIRE(index.progress().cancelled);
    auto after = repo.findByPath(file.getFullPathName()); REQUIRE(after);
    REQUIRE(after->id == original->id);
    REQUIRE(after->fileHash == original->fileHash);
    REQUIRE(after->duration == original->duration);
    REQUIRE(after->error.isEmpty());
    for (const auto& row : repo.page()) REQUIRE(row.error != "Cancelled");
}
TEST_CASE("Subtree scan stays inside the chosen folder and never registers a new root", "[indexing][folders]")
{
    TestDirectory t;
    const auto lib = t.dir.getChildFile("lib");
    lib.getChildFile("Other").createDirectory();
    const auto drums = lib.getChildFile("Drums");
    const auto a = t.wave("lib/Drums/a.wav");
    const auto b = t.wave("lib/Other/b.wav");
    Database db(t.dir.getChildFile("subtree.sqlite")); SampleRepository repo(db); repo.createTables();
    IndexingService index(repo);
    REQUIRE(index.start({ lib.getFullPathName() })); REQUIRE(index.waitUntilFinished(10000));
    REQUIRE(repo.roots().size() == 1);
    REQUIRE(repo.count() == 2);
    const auto aId = repo.findByPath(a.getFullPathName())->id;
    const auto bId = repo.findByPath(b.getFullPathName())->id;
    const auto keep = repo.createTag("Keep", 0xff445566);
    REQUIRE(repo.assignTag({ aId }, keep) == 1);
    repo.setStarred({ aId }, true);
    REQUIRE(b.deleteFile());
    const auto c = t.wave("lib/Drums/new/c.wav");
    REQUIRE(index.startSubtree(drums.getFullPathName())); REQUIRE(index.waitUntilFinished(10000));
    REQUIRE(repo.roots().size() == 1);
    REQUIRE(repo.roots()[0] == lib.getFullPathName());
    REQUIRE(repo.findByPath(c.getFullPathName()).has_value());
    REQUIRE(repo.count() == 3);
    // The sibling file outside the scanned subtree is not reconciled as missing.
    REQUIRE_FALSE(repo.findById(bId)->missing);
    REQUIRE(repo.findByPath(a.getFullPathName()).has_value());
    REQUIRE(repo.tagsForSample(aId).size() == 1);
    REQUIRE(repo.findById(aId)->starred);
}
TEST_CASE("Scanning an unavailable folder does not mark catalogued siblings missing", "[indexing][folders][empty]")
{
    TestDirectory t;
    const auto file = t.wave("lib/Other/tone.wav");
    Database db(t.dir.getChildFile("unavailable.sqlite")); SampleRepository repo(db); repo.createTables();
    IndexingService index(repo);
    REQUIRE(index.start({ t.dir.getChildFile("lib").getFullPathName() })); REQUIRE(index.waitUntilFinished(10000));
    const auto id = repo.findByPath(file.getFullPathName())->id;
    REQUIRE(index.startSubtree(t.dir.getChildFile("lib/NotThere").getFullPathName()));
    REQUIRE(index.waitUntilFinished(10000));
    REQUIRE_FALSE(repo.findById(id)->missing);
    REQUIRE(repo.roots().size() == 1);
}

TEST_CASE("Indexing does not discover ignored files or folders", "[indexing][ignore]")
{
    TestDirectory t;
    auto keep = t.wave("keep.wav");
    t.wave("skip/hide.wav");
    Database db(t.dir.getChildFile("ignored.sqlite")); SampleRepository repo(db); repo.createTables();
    repo.ignorePath(t.dir.getChildFile("skip").getFullPathName(), true);
    IndexingService index(repo);
    REQUIRE(index.start({ t.dir.getFullPathName() })); REQUIRE(index.waitUntilFinished(20000));
    REQUIRE(repo.count() == 1);
    REQUIRE(repo.findByPath(keep.getFullPathName()).has_value());
    REQUIRE_FALSE(repo.findByPath(t.dir.getChildFile("skip/hide.wav").getFullPathName()).has_value());
}

TEST_CASE("An ignored row is not marked missing when its file disappears", "[indexing][ignore][missing]")
{
    TestDirectory t;
    auto gone = t.wave("gone.wav");
    Database db(t.dir.getChildFile("missing-ignore.sqlite")); SampleRepository repo(db); repo.createTables();
    SampleRecord r; r.filePath = gone.getFullPathName(); r.fileName = "gone.wav"; repo.upsert(r);
    repo.ignorePath(gone.getFullPathName(), false);
    REQUIRE(gone.deleteFile());
    IndexingService index(repo);
    REQUIRE(index.start({ t.dir.getFullPathName() })); REQUIRE(index.waitUntilFinished(20000));
    REQUIRE_FALSE(repo.findByPath(gone.getFullPathName())->missing);
}

TEST_CASE("startFolders indexes several folders without registering roots", "[indexing][split]")
{
    TestDirectory t;
    t.wave("a/one.wav"); t.wave("b/two.wav");
    Database db(t.dir.getChildFile("folders.sqlite")); SampleRepository repo(db); repo.createTables();
    IndexingService index(repo);
    REQUIRE(index.startFolders({ t.dir.getChildFile("a").getFullPathName(),
                                 t.dir.getChildFile("b").getFullPathName() }));
    REQUIRE(index.waitUntilFinished(20000));
    REQUIRE(repo.count() == 2);
    REQUIRE(repo.roots().isEmpty());
}

TEST_CASE("startFoldersNewOnly analyzes only unknown paths in the given folders", "[indexing][split][new-only]")
{
    TestDirectory t;
    t.wave("a/one.wav"); t.wave("a/two.wav");
    Database db(t.dir.getChildFile("new-only.sqlite")); SampleRepository repo(db); repo.createTables();
    SampleRecord known; known.filePath = t.dir.getChildFile("a/one.wav").getFullPathName();
    known.fileName = "one.wav"; known.error = "bad";
    repo.upsert(known);
    IndexingService index(repo);
    REQUIRE(index.startFoldersNewOnly({ t.dir.getChildFile("a").getFullPathName() }));
    REQUIRE(index.waitUntilFinished(20000));
    REQUIRE(repo.count() == 2);
    REQUIRE(repo.findByPath(known.filePath)->error == "bad");
    REQUIRE(repo.findByPath(t.dir.getChildFile("a/two.wav").getFullPathName())->error.isEmpty());
    REQUIRE(repo.roots().isEmpty());
}

TEST_CASE("A scan reports its analysis workers", "[indexing][parallel]")
{
    TestDirectory t;
    for (int i = 0; i < 4; ++i) t.wave("parallel/a" + juce::String(i) + ".wav", 200 + i * 40);
    Database db(t.dir.getChildFile("parallel.sqlite")); SampleRepository repo(db); repo.createTables();
    IndexingService index(repo);
    REQUIRE(index.start({ t.dir.getChildFile("parallel").getFullPathName() }));
    REQUIRE(index.waitUntilFinished(30000));
    const int expected = std::min(4, availableAnalysisWorkers());
    REQUIRE(index.progress().analyzed == 4);
    REQUIRE(index.progress().workers == expected);
    if (availableAnalysisWorkers() >= 2) REQUIRE(index.progress().workers >= 2);
    for (const int n : { 1, 2, 4, 8, availableAnalysisWorkers() })
    {
        index.setWorkerLimit(n);
        REQUIRE(index.start({ t.dir.getChildFile("parallel").getFullPathName() }, true));
        REQUIRE(index.waitUntilFinished(30000));
        CHECK(index.progress().workers == std::min(n, availableAnalysisWorkers()));
        CHECK(index.progress().analyzed == 4);
    }
}

TEST_CASE("Parallel analysis stores the same rows as sequential analysis", "[indexing][parallel]")
{
    TestDirectory t;
    const auto folder = t.dir.getChildFile("parallel-rows");
    folder.createDirectory();
    std::vector<juce::File> files;
    for (int i = 0; i < 24; ++i)
        files.push_back(t.wave("parallel-rows/sample" + juce::String::formatted("%02d", i) + ".wav",
                               220 + i * 17, i % 3 == 0 ? 2 : 1));
    files.push_back(t.wave("parallel-rows/dup1.wav", 330));
    REQUIRE(files.back().copyFileTo(folder.getChildFile("dup2.wav")));
    files.push_back(folder.getChildFile("dup2.wav"));

    std::vector<SampleRecord> expected;
    for (const auto& file : files) expected.push_back(BasicAnalyzer().analyzeAndHash(file));

    Database db(t.dir.getChildFile("parallel-rows.sqlite")); SampleRepository repo(db); repo.createTables();
    IndexingService index(repo);
    REQUIRE(index.start({ folder.getFullPathName() }));
    REQUIRE(index.waitUntilFinished(60000));
    const auto progress = index.progress();
    REQUIRE(progress.analyzed == (int) files.size());
    REQUIRE(progress.failed == 0);
    REQUIRE(progress.duplicates == 1);
    REQUIRE(repo.count() == (int) files.size());
    for (size_t i = 0; i < files.size(); ++i)
    {
        INFO(files[i].getFileName());
        const auto stored = repo.findByPath(files[i].getFullPathName());
        REQUIRE(stored.has_value());
        REQUIRE(stored->fileHash == expected[i].fileHash);
        REQUIRE(stored->format == expected[i].format);
        REQUIRE(stored->duration == Catch::Approx(expected[i].duration));
        REQUIRE(stored->sampleRate == Catch::Approx(expected[i].sampleRate));
        REQUIRE(stored->numChannels == expected[i].numChannels);
        REQUIRE(stored->bitsPerSample == expected[i].bitsPerSample);
        REQUIRE(stored->error == expected[i].error);
    }

    // The additive mode still skips every known path after a parallel scan.
    REQUIRE(index.startNewOnly({ folder.getFullPathName() }));
    REQUIRE(index.waitUntilFinished(30000));
    REQUIRE(index.progress().analyzed == 0);
    REQUIRE(index.progress().skipped == (int) files.size());
}

TEST_CASE("A catalog write failure ends the scan instead of stranding its workers", "[indexing][parallel][abort]")
{
    TestDirectory t;
    const auto folder = t.dir.getChildFile("abort");
    folder.createDirectory();
    for (int i = 0; i < 40; ++i)
        t.wave("abort/take" + juce::String::formatted("%02d", i) + ".wav", 220 + i * 5);
    const auto dbFile = t.dir.getChildFile("abort.sqlite");
    Database db(dbFile); SampleRepository repo(db); repo.createTables();
    {
        sqlite3* raw = nullptr;
        REQUIRE(sqlite3_open(dbFile.getFullPathName().toRawUTF8(), &raw) == SQLITE_OK);
        REQUIRE(sqlite3_exec(raw,
            "CREATE TRIGGER fail_insert BEFORE INSERT ON samples"
            " WHEN NEW.version<>-2 AND NEW.path LIKE '%abort%' BEGIN SELECT RAISE(ABORT,'boom'); END;",
            nullptr, nullptr, nullptr) == SQLITE_OK);
        sqlite3_close(raw);
    }
    IndexingService index(repo);
    REQUIRE(index.start({ folder.getFullPathName() }));
    // Before the writer was exception-safe, this unwound while workers were still parked in the
    // pipeline and the service thread never finished.
    REQUIRE(index.waitUntilFinished(15000));
    REQUIRE_FALSE(index.progress().running);
    REQUIRE(index.progress().message.containsIgnoreCase("boom"));
}

TEST_CASE("A local scan repairs both old and new duplicate groups across folder boundaries",
          "[indexing][folders][duplicates]")
{
    TestDirectory t;
    const auto a = t.wave("lib/A/one.wav", 220);
    const auto b = t.wave("lib/Another/two.wav", 220);
    const auto c = t.wave("lib/Another/three.wav", 330, 1, 22050);
    Database db(t.dir.getChildFile("catalog.sqlite"));
    SampleRepository repo(db);
    repo.createTables();
    IndexingService index(repo);
    const auto scan = [&](const juce::File& folder)
    {
        REQUIRE(index.startSubtree(folder.getFullPathName()));
        REQUIRE(index.waitUntilFinished(15000));
        REQUIRE_FALSE(index.progress().fatalError);
        REQUIRE_FALSE(repo.scanMaintenancePending());
    };
    scan(t.dir.getChildFile("lib"));
    const auto id = [&](const juce::File& file) { return repo.findByPath(file.getFullPathName()).value().id; };
    const auto aid = id(a), bid = id(b), cid = id(c);
    REQUIRE(repo.duplicateInfo(aid).value().groupSize == 2);
    REQUIRE_FALSE(repo.duplicateInfo(cid));
    REQUIRE(b.deleteFile());
    t.wave("lib/A/one.wav", 330, 1, 22050);
    scan(a.getParentDirectory());
    CHECK_FALSE(repo.findById(bid)->missing);
    CHECK_FALSE(repo.duplicateInfo(bid));
    REQUIRE(repo.duplicateInfo(cid).value().groupSize == 2);
    CHECK(repo.duplicateInfo(cid)->representativeId == aid);

    REQUIRE(a.deleteFile());
    scan(a.getParentDirectory());
    CHECK(repo.findById(aid)->missing);
    CHECK(repo.duplicateInfo(cid).value().representativeId == cid);
    t.wave("lib/A/one.wav", 330, 1, 22050);
    scan(a.getParentDirectory());
    CHECK(repo.duplicateInfo(cid).value().representativeId == aid);

    repo.ignorePath(a.getFullPathName(), false);
    scan(a.getParentDirectory());
    CHECK_FALSE(repo.duplicateInfo(cid));
    repo.unignorePath(a.getFullPathName());
    scan(a.getParentDirectory());
    CHECK(repo.duplicateInfo(cid).value().groupSize == 2);

    // Simulate a process stopping between a committed sample and group maintenance.
    repo.setScanMaintenancePending(true);
    auto changed = repo.findById(cid).value();
    changed.fileHash = "changed";
    repo.upsert(changed);
    scan(a.getParentDirectory());
    CHECK(index.progress().skipped == 1);
    CHECK_FALSE(repo.duplicateInfo(aid));
    CHECK_FALSE(repo.duplicateInfo(cid));
}

TEST_CASE("A local rescan updates paired stems and preserves folder page boundaries", "[indexing][folders][stereo-pairs]")
{
    TestDirectory t;
    const auto left = t.wave("a_100%/tone-L.wav");
    const auto right = t.wave("a_100%/tone-R.wav");
    const auto folder = left.getParentDirectory().getFullPathName();
    t.wave("a_100%more/tone.wav");
    Database db(t.dir.getChildFile("pair.sqlite"));
    SampleRepository repo(db);
    repo.createTables();
    IndexingService index(repo);
    REQUIRE(index.start({t.dir.getFullPathName()}));
    REQUIRE(index.waitUntilFinished(15000));
    const auto first = repo.pathsInFolderAfter(folder, {}, 1);
    REQUIRE(first.size() == 1);
    const auto second = repo.pathsInFolderAfter(folder, first.front().path, 1);
    REQUIRE(second.size() == 1);
    REQUIRE(repo.pathsInFolderAfter(folder, second.front().path, 1).empty());
    const auto id = repo.findByPath(left.getFullPathName()).value().id;
    REQUIRE(repo.stereoPairPartners({id}).size() == 1);
    REQUIRE(right.deleteFile());
    REQUIRE(index.startSubtree(folder));
    REQUIRE(index.waitUntilFinished(15000));
    CHECK(repo.stereoPairPartners({id}).empty());
    t.wave("a_100%/tone-R.wav");
    REQUIRE(index.startSubtree(folder));
    REQUIRE(index.waitUntilFinished(15000));
    REQUIRE(repo.stereoPairPartners({id}).size() == 1);
    REQUIRE(left.deleteFile());
    repo.removeByPaths({left.getFullPathName()});
    REQUIRE(index.startSubtree(folder));
    REQUIRE(index.waitUntilFinished(15000));
    CHECK(repo.countInFolder(folder) == 1);
   #if JUCE_WINDOWS || JUCE_MAC
    CHECK(repo.pathsInFolderAfter(folder.toUpperCase(), {}, 10).size() == 1);
   #endif
}

TEST_CASE("Index retries only unresolved paths and never reconciles siblings", "[indexing][scan-issues]")
{
    TestDirectory t;
    const auto good = t.wave("audio/good.wav");
    const auto bad = good.getSiblingFile("broken.wav");
    REQUIRE(bad.replaceWithText("bad audio"));
    Database db(t.dir.getChildFile("catalog.sqlite"));
    SampleRepository repo(db);
    repo.createTables();
    IndexingService index(repo);
    REQUIRE(index.startSubtree(good.getParentDirectory().getFullPathName()));
    REQUIRE(index.waitUntilFinished(15000));
    REQUIRE(index.issues.count() == 1);
    CHECK(index.issues.list().front().path == bad.getFullPathName());
    CHECK(index.issues.list().front().reason.isNotEmpty());
    REQUIRE(good.deleteFile());
    t.wave("audio/unrelated.wav");
    REQUIRE(index.retryFailed());
    REQUIRE(index.waitUntilFinished(15000));
    CHECK(index.progress().total == 1);
    CHECK(index.issues.count() == 1);
    REQUIRE(bad.deleteFile());
    REQUIRE(index.retryFailed());
    REQUIRE(index.waitUntilFinished(15000));
    CHECK(index.progress().failed == 1);
    CHECK(index.issues.count() == 1);
    t.wave("audio/broken.wav");
    REQUIRE(index.retryFailed());
    REQUIRE(index.waitUntilFinished(15000));
    CHECK(index.progress().total == 1);
    CHECK(index.progress().analyzed == 1);
    CHECK(index.issues.count() == 0);
    CHECK_FALSE(index.retryFailed());
    CHECK_FALSE(repo.findByPath(good.getFullPathName())->missing);
    CHECK(repo.count() == 2);
    CHECK(repo.roots().isEmpty());
}

TEST_CASE("Retry cannot restore a removed library root", "[indexing][scan-issues]")
{
    TestDirectory t;
    const auto folder = t.dir.getChildFile("audio");
    REQUIRE(folder.createDirectory().wasOk());
    const auto bad = folder.getChildFile("broken.wav");
    REQUIRE(bad.replaceWithText("bad audio"));
    Database db(t.dir.getChildFile("catalog.sqlite"));
    SampleRepository repo(db);
    repo.createTables();
    IndexingService index(repo);
    REQUIRE(index.start({folder.getFullPathName()}));
    REQUIRE(index.waitUntilFinished(15000));
    REQUIRE(index.issues.count() == 1);
    repo.removeFolder(folder.getFullPathName());
    REQUIRE_FALSE(repo.findByPath(bad.getFullPathName()));
    t.wave("audio/broken.wav");
    REQUIRE(index.retryFailed());
    REQUIRE(index.waitUntilFinished(15000));
    CHECK(index.progress().failed == 1);
    CHECK_FALSE(repo.findByPath(bad.getFullPathName()));
    CHECK(repo.roots().isEmpty());
}

TEST_CASE("Stall warnings follow individual workers, not queue throughput", "[scan-issues]")
{
    ScanIssues issues;
    juce::StringArray fresh;
    {
        ScanIssues::Watch blocked(issues, "stuck.flac", 0);
        ScanIssues::Watch active(issues, "ok.wav", 0);
        active.beat(59000);
        CHECK(issues.stalled(false, fresh, 59999).isEmpty());
        CHECK(issues.stalled(false, fresh, 60000).size() == 1);
        REQUIRE(fresh.size() == 1);
        CHECK(fresh[0] == "stuck.flac");
        fresh.clear();
        CHECK(issues.stalled(false, fresh, 65000).size() == 1);
        CHECK(fresh.isEmpty());
        blocked.beat(66000);
        CHECK(issues.stalled(false, fresh, 67000).isEmpty());
        CHECK(issues.stalled(true, fresh, 200000).isEmpty());
        CHECK(issues.stalled(false, fresh, 210000).isEmpty());
        CHECK(fresh.isEmpty());
    }
    CHECK(issues.stalled(false, fresh, 500000).isEmpty());
    CHECK(issues.count() == 0);
}

TEST_CASE("Cancelled repair scans maintain committed duplicate groups and can retry", "[indexing][analysis-load][p2]")
{
    using Load = AppSettings::Load;
    for (auto load : { Load::Eco, Load::Balanced, Load::Performance, Load::Custom })
    {
        CAPTURE((int)load);
        TestDirectory t;
        Database db(t.dir.getChildFile("catalog.sqlite"));
        SampleRepository repo(db);
        repo.createTables();
        repo.setScanMaintenancePending(true);
        const auto file = t.wave("audio/tone.wav");
        const auto folder = file.getParentDirectory();
        for (int i = 0; i < 63; ++i)
            REQUIRE(file.copyFileTo(folder.getChildFile(juce::String(i) + ".wav")));
        AppSettings settings;
        settings.analysisLoad = load;
        settings.customWorkers = 3;
        IndexingService index(repo);
        index.setWorkerLimit(settings.analysisWorkers());
        REQUIRE(index.startSubtree(folder.getFullPathName()));
        const auto start = juce::Time::getMillisecondCounter();
        while (index.progress().analyzed < 2 && index.progress().running
               && juce::Time::getMillisecondCounter() - start < 10000) juce::Thread::sleep(1);
        index.cancel();
        REQUIRE(index.waitUntilFinished(20000));
        REQUIRE(index.progress().cancelled);
        const auto rows = repo.page();
        REQUIRE(rows.size() == 64);
        const auto committed = index.progress().analyzed;
        REQUIRE(committed >= 2);
        int hashed = 0;
        for (const auto& row : rows)
        {
            if (row.version == pendingAnalysisVersion)
            {
                CHECK(row.fileHash.isEmpty());
                CHECK_FALSE(repo.duplicateInfo(row.id).has_value());
                continue;
            }
            ++hashed;
            REQUIRE(repo.duplicateInfo(row.id).has_value());
            CHECK(repo.duplicateInfo(row.id)->groupSize == committed);
        }
        CHECK(hashed == committed);
        REQUIRE(index.startSubtree(folder.getFullPathName()));
        REQUIRE(index.waitUntilFinished(20000));
        CHECK(repo.count() == 64);
        CHECK_FALSE(repo.scanMaintenancePending());
        CHECK(repo.duplicateInfo(rows.front().id)->groupSize == 64);
    }
}

TEST_CASE("An unchanged root scan leaves duplicate groups untouched", "[indexing][p2]")
{
    TestDirectory t;
    const auto source = t.wave("audio/one.wav");
    REQUIRE(source.copyFileTo(source.getSiblingFile("two.wav")));
    const auto catalog = t.dir.getChildFile("catalog.sqlite");
    Database db(catalog);
    SampleRepository repo(db);
    repo.createTables();
    IndexingService index(repo);
    const juce::StringArray roots { source.getParentDirectory().getFullPathName() };
    REQUIRE(index.start(roots));
    REQUIRE(index.waitUntilFinished(15000));
    REQUIRE_FALSE(repo.scanMaintenancePending());
    const auto id = repo.findByPath(source.getFullPathName())->id;
    REQUIRE(repo.duplicateInfo(id).has_value());
    sqlite3* raw = nullptr;
    REQUIRE(sqlite3_open(catalog.getFullPathName().toRawUTF8(), &raw) == SQLITE_OK);
    std::unique_ptr<sqlite3, decltype(&sqlite3_close)> connection(raw, sqlite3_close);
    REQUIRE(sqlite3_exec(raw, "CREATE TRIGGER forbid_rebuild BEFORE DELETE ON duplicates "
        "BEGIN SELECT RAISE(ABORT,'unexpected duplicate refresh'); END", nullptr, nullptr, nullptr) == SQLITE_OK);
    REQUIRE(index.start(roots));
    REQUIRE(index.waitUntilFinished(15000));
    CHECK_FALSE(index.progress().fatalError);
    CHECK(index.progress().skipped == 2);
    CHECK(repo.duplicateInfo(id)->groupSize == 2);
}

TEST_CASE("Wide scans start in pairs and keep room for periodic rests", "[analysis-load][scan-guard]")
{
    using namespace std::chrono_literals;
    AnalysisPacing ramp;
    const AnalysisPacing::Time start {};
    CHECK(ramp.allowance(16, start) == 2);
    CHECK(ramp.allowance(16, start + 59ms) == 2);
    CHECK(ramp.allowance(16, start + 60ms) == 4);
    CHECK(ramp.allowance(16, start + 420ms) == 16);
    CHECK(ramp.allowance(1, start + 421ms) == 1);
    CHECK(ramp.allowance(8, start + 422ms) == 2);
    CHECK(ramp.allowance(8, start + 602ms) == 8);
    CHECK(ramp.allowance(4, start + 603ms) == 4);
    AnalysisPacing reduced;
    CHECK(reduced.allowance(16, start) == 2);
    CHECK(reduced.allowance(8, start + 10ms) == 2);
    CHECK(reduced.allowance(8, start + 70ms) == 4);
    CHECK(AnalysisPacing::intensive(8, 24));
    CHECK(AnalysisPacing::intensive(4, 4));
    CHECK_FALSE(AnalysisPacing::intensive(4, 16));
    CHECK_FALSE(AnalysisPacing::intensive(1, 1));
}

TEST_CASE("Short work items share the same high-load rest deadline", "[analysis-load][scan-guard]")
{
    AnalysisPacing::Clock::duration elapsed {};
    std::thread worker([&]
    {
        AnalysisPacing::checkpoint(8);
        std::this_thread::sleep_for(AnalysisPacing::work);
        const auto start = AnalysisPacing::Clock::now();
        AnalysisPacing::checkpoint(8);
        elapsed = AnalysisPacing::Clock::now() - start;
    });
    worker.join();
    CHECK(elapsed >= AnalysisPacing::rest);
}

TEST_CASE("A parked decoder is quiet and a live limit wakes waiting workers", "[indexing][analysis-load]")
{
    ScanIssues issues;
    ScanIssues::Watch watch(issues, "waiting.wav", 0);
    juce::StringArray reports;
    watch.park();
    CHECK(issues.stalled(false, reports, 120000).isEmpty());
    watch.beat(120000);
    CHECK(issues.stalled(false, reports, 120001).isEmpty());

    std::mutex mutex;
    std::condition_variable changed;
    std::atomic<int> limit { 8 }, busy { 0 };
    bool paused = false, cancel = false;
    const auto stop = [&] { return cancel; };
    AnalysisPacing ramp;
    AnalysisPermit first(mutex, changed, paused, limit, busy, ramp);
    REQUIRE_FALSE(first.shouldStop(stop));
    std::atomic<int> phase { 0 };
    std::thread worker([&]
    {
        AnalysisPermit second(mutex, changed, paused, limit, busy, ramp);
        if (second.shouldStop(stop)) return;
        phase = 1;
        while (phase == 1) std::this_thread::yield();
        if (second.shouldStop(stop)) return;
        phase = 3;
        while (phase == 3) std::this_thread::yield();
        if (second.shouldStop(stop)) phase = 5;
    });
    const auto waitFor = [](auto predicate)
    {
        for (int i = 0; i < 2000 && !predicate(); ++i) juce::Thread::sleep(1);
        return predicate();
    };
    CHECK(waitFor([&] { return phase == 1; }));
    {
        std::lock_guard lock(mutex);
        paused = true;
        limit = 1;
        phase = 2;
    }
    CHECK(waitFor([&] { return busy == 1; }));
    { std::lock_guard lock(mutex); paused = false; }
    changed.notify_all();
    CHECK(busy == 1);
    { std::lock_guard lock(mutex); limit = 8; }
    changed.notify_all();
    CHECK(waitFor([&] { return phase == 3; }));
    {
        std::lock_guard lock(mutex);
        paused = true;
        phase = 4;
    }
    CHECK(waitFor([&] { return busy == 1; }));
    { std::lock_guard lock(mutex); cancel = true; }
    changed.notify_all();
    worker.join();
    CHECK(phase == 5);
}

TEST_CASE("Wide scan admissions wake on the timer without a completed file", "[analysis-load][scan-guard]")
{
    std::mutex mutex;
    std::condition_variable changed;
    std::atomic<int> limit { 8 }, busy { 0 };
    bool paused = false;
    AnalysisPacing ramp;
    const auto stop = [] { return false; };
    AnalysisPermit first(mutex, changed, paused, limit, busy, ramp);
    AnalysisPermit second(mutex, changed, paused, limit, busy, ramp);
    AnalysisPermit third(mutex, changed, paused, limit, busy, ramp);
    const auto start = AnalysisPacing::Clock::now();
    REQUIRE_FALSE(first.shouldStop(stop));
    REQUIRE_FALSE(second.shouldStop(stop));
    REQUIRE_FALSE(third.shouldStop(stop));
    CHECK(AnalysisPacing::Clock::now() - start >= AnalysisPacing::step);
    CHECK(busy == 3);
}

TEST_CASE("Time on pause cannot advance the scan ramp", "[analysis-load][scan-guard]")
{
    using namespace std::chrono_literals;
    std::mutex mutex;
    std::condition_variable changed;
    std::atomic<int> limit { 8 }, busy { 0 };
    bool paused = true;
    AnalysisPacing ramp;
    const auto now = AnalysisPacing::Clock::now();
    ramp.allowance(8, now - 1s);
    REQUIRE(ramp.allowance(8, now) == 8);
    juce::WaitableEvent entered;
    int resumed = 0;
    std::thread worker([&]
    {
        AnalysisPermit permit(mutex, changed, paused, limit, busy, ramp);
        permit.shouldStop([&] { entered.signal(); return false; });
        std::lock_guard lock(mutex);
        resumed = ramp.allowance(8, AnalysisPacing::Clock::now());
    });
    const bool waiting = entered.wait(2000);
    {
        std::lock_guard lock(mutex);
        paused = false;
    }
    changed.notify_all();
    worker.join();
    REQUIRE(waiting);
    CHECK(resumed == 2);
}

TEST_CASE("A live scan resumes at a lower limit and keeps all rows", "[analysis-load][live-limit]")
{
    TestDirectory t;
    const auto source = t.wave("loops/a.wav");
    const auto folder = source.getParentDirectory();
    for (int i = 1; i < 32; ++i)
        REQUIRE(source.copyFileTo(folder.getChildFile(juce::String(i) + ".wav")));
    Database db(t.dir.getChildFile("catalog.sqlite"));
    SampleRepository repo(db);
    repo.createTables();
    const auto exercise = [](auto& service)
    {
        service.setPaused(true);
        service.setWorkerLimit(4);
        service.setPaused(false);
        service.setPaused(true);
        service.setWorkerLimit(1);
        for (int i = 0; i < 5000 && service.progress().activeWorkers > 0; ++i)
            juce::Thread::sleep(1);
        REQUIRE(service.progress().activeWorkers == 0);
        service.setPaused(false);
        int peak = 0;
        for (int i = 0; i < 10000 && service.progress().running; ++i)
        {
            peak = std::max(peak, service.progress().activeWorkers);
            juce::Thread::sleep(1);
            if (service.progress().processed >= 4) break;
        }
        CHECK(peak <= 1);
        service.setWorkerLimit(availableAnalysisWorkers());
        REQUIRE(service.waitUntilFinished(60000));
        CHECK(service.progress().failed == 0);
        CHECK(service.progress().processed == 32);
    };
    IndexingService index(repo);
    index.setWorkerLimit(1);
    REQUIRE(index.start({folder.getFullPathName()}));
    exercise(index);
    REQUIRE(repo.count() == 32);
    SmartAnalysisService smart(repo, 1);
    REQUIRE(smart.startFolder(folder.getFullPathName()));
    exercise(smart);
    CHECK(repo.count() == 32);
}

TEST_CASE("Pending audio is searchable, previewable and resumable across catalog reopen", "[indexing][discovery]")
{
    TestDirectory t;
    const auto file = t.wave("audio/early_probe.wav");
    const auto catalog = t.dir.getChildFile("catalog.sqlite");
    SampleRecord row;
    row.filePath = file.getFullPathName();
    row.fileName = file.getFileName();
    row.fileSize = file.getSize();
    row.dateModified = file.getLastModificationTime().toMilliseconds();
    row.format = "WAV";
    int64_t id = 0;
    {
        Database db(catalog);
        SampleRepository repo(db);
        repo.createTables();
        REQUIRE(repo.publishDiscovered({row, row}) == 1);
        Database reader(catalog);
        SampleRepository other(reader);
        LibraryFilter filter;
        filter.text = "name:early";
        filter.hideEmpty = true;
        const auto page = other.query(filter);
        REQUIRE(page.samples.size() == 1);
        const auto& pending = page.samples.front();
        REQUIRE(pending.version == pendingAnalysisVersion);
        REQUIRE(pending.fileHash.isEmpty());
        CHECK(repo.samplesNeedingSmartAnalysis(0, 100).empty());
        AudioEngine engine(false);
        REQUIRE(engine.loadFile(juce::File(pending.filePath)));
        id = pending.id;
        other.setStarred({id}, true);
    }
    Database db(catalog);
    SampleRepository repo(db);
    repo.createTables();
    IndexingService index(repo);
    REQUIRE(index.startNewOnly({file.getParentDirectory().getFullPathName()}));
    REQUIRE(index.waitUntilFinished(10000));
    REQUIRE(index.progress().analyzed == 1);
    REQUIRE(index.progress().published == 0);
    REQUIRE(repo.publishDiscovered({row}) == 0);
    const auto done = repo.findById(id);
    REQUIRE(done);
    CHECK(done->starred);
    CHECK(done->version == basicFeaturesVersion);
    CHECK(done->fileHash.isNotEmpty());
    CHECK(done->duration > 0);
    CHECK(repo.count() == 1);
}

TEST_CASE("Visible folder gets priority without starving earlier discoveries", "[indexing][discovery]")
{
    TestDirectory t;
    const auto source = t.wave("first/other.wav");
    const auto preferred = t.dir.getChildFile("preferred");
    preferred.createDirectory();
    for (int j = 0; j < 8; ++j)
        REQUIRE(source.copyFileTo(preferred.getChildFile("focus" + juce::String(j) + ".wav")));
    const auto catalog = t.dir.getChildFile("priority.sqlite");
    Database db(catalog);
    SampleRepository repo(db);
    repo.createTables();
    sqlite3* raw = nullptr;
    REQUIRE(sqlite3_open(catalog.getFullPathName().toRawUTF8(), &raw) == SQLITE_OK);
    std::unique_ptr<sqlite3, decltype(&sqlite3_close)> connection(raw, sqlite3_close);
    REQUIRE(sqlite3_exec(raw,
        "CREATE TABLE finished(name TEXT);"
        "CREATE TRIGGER finished_row AFTER UPDATE OF version ON samples WHEN NEW.version=1 "
        "BEGIN INSERT INTO finished VALUES(NEW.name); END;", nullptr, nullptr, nullptr) == SQLITE_OK);
    IndexingService index(repo);
    index.setWorkerLimit(1);
    index.prioritizeFolder(preferred.getFullPathName());
    REQUIRE(index.start({source.getParentDirectory().getFullPathName(), preferred.getFullPathName()}));
    REQUIRE(index.waitUntilFinished(20000));
    REQUIRE(index.progress().analyzed == 9);
    REQUIRE(index.progress().published == 9);
    REQUIRE(index.progress().duplicates == 8);
    sqlite3_stmt* statement = nullptr;
    REQUIRE(sqlite3_prepare_v2(raw, "SELECT rowid FROM finished WHERE name='other.wav'",
                              -1, &statement, nullptr) == SQLITE_OK);
    std::unique_ptr<sqlite3_stmt, decltype(&sqlite3_finalize)> result(statement, sqlite3_finalize);
    REQUIRE(sqlite3_step(statement) == SQLITE_ROW);
    CHECK(sqlite3_column_int(statement, 0) == 4);
}

TEST_CASE("A failed batch rolls back search and sample rows together", "[indexing][discovery]")
{
    TestDirectory t;
    const auto catalog = t.dir.getChildFile("rollback.sqlite");
    Database db(catalog);
    SampleRepository repo(db);
    repo.createTables();
    sqlite3* raw = nullptr;
    REQUIRE(sqlite3_open(catalog.getFullPathName().toRawUTF8(), &raw) == SQLITE_OK);
    REQUIRE(sqlite3_exec(raw,
        "CREATE TRIGGER reject_second BEFORE INSERT ON samples WHEN NEW.name='second.wav'"
        " BEGIN SELECT RAISE(ABORT,'second rejected'); END;", nullptr, nullptr, nullptr) == SQLITE_OK);
    sqlite3_close(raw);
    SampleRecord first, second;
    first.fileName = "first.wav";
    first.filePath = t.dir.getChildFile(first.fileName).getFullPathName();
    second.fileName = "second.wav";
    second.filePath = t.dir.getChildFile(second.fileName).getFullPathName();
    REQUIRE_THROWS(repo.publishDiscovered({first, second}));
    CHECK(repo.count() == 0);
    REQUIRE_THROWS(repo.writeAnalysisBatch({first, second}));
    CHECK(repo.count() == 0);
    REQUIRE(repo.publishDiscovered({first}) == 1);
}

TEST_CASE("Measure first searchable row and scan throughput", "[.][scan-bench]")
{
    TestDirectory t;
    const auto source = t.wave("audio/probe.wav");
    const auto folder = source.getParentDirectory();
    for (int i = 1; i < 1024; ++i)
        REQUIRE(source.copyFileTo(folder.getChildFile("probe" + juce::String(i) + ".wav")));
    Database db(t.dir.getChildFile("catalog.sqlite"));
    SampleRepository repo(db);
    repo.createTables();
    IndexingService index(repo);
    const auto now = [] { return juce::Time::getMillisecondCounterHiRes(); };
    auto start = now();
    REQUIRE(index.start({folder.getFullPathName()}));
    while (!index.progress().published && index.progress().running && now() - start < 30000)
        juce::Thread::sleep(1);
    REQUIRE(!repo.page(1, 0).empty());
    const auto first = now() - start;
    REQUIRE(index.waitUntilFinished(120000));
    const auto full = now() - start;
    REQUIRE(index.progress().analyzed == 1024);
    start = now();
    REQUIRE(index.start({folder.getFullPathName()}));
    REQUIRE(index.waitUntilFinished(30000));
    REQUIRE(index.progress().skipped == 1024);
    std::printf("1024 WAV ms: first %.1f, full %.1f, unchanged %.1f\n", first, full, now() - start);
}

namespace {
juce::File taggedWave(TestDirectory& t, const juce::String& code)
{
    auto file = t.wave("audio/neutral.wav");
    const auto xml = "<BWFXML><USER><CATID>" + code + "</CATID></USER></BWFXML>";
    auto out = file.createOutputStream();
    // Some editors leave an unrelated ID3 chunk before iXML.
    out->write("ID3 ", 4);
    out->writeInt(10);
    out->write("ID3\4\0\0\0\0\0\0", 10);
    out->write("iXML", 4);
    out->writeInt((int) xml.getNumBytesAsUTF8());
    out->write(xml.toRawUTF8(), xml.getNumBytesAsUTF8());
    if (xml.getNumBytesAsUTF8() % 2) out->writeByte(0);
    const auto end = out->getPosition();
    out->setPosition(4);
    out->writeInt((int) end - 8);
    return file;
}
}
TEST_CASE("A rescan reads embedded UCS without a file-name prefix", "[indexing][ucs][embedded-ucs]")
{
    TestDirectory t;
    auto file = t.wave("audio/neutral.wav");
    Database db(t.dir.getChildFile("catalog.sqlite"));
    SampleRepository repo(db);
    repo.createTables();
    IndexingService index(repo);
    const auto scan = [&](bool force = false)
    {
        REQUIRE(index.start({ file.getParentDirectory().getFullPathName() }, force));
        REQUIRE(index.waitUntilFinished(10000));
        REQUIRE(index.progress().failed == 0);
    };
    scan();
    auto row = repo.findByPath(file.getFullPathName());
    REQUIRE(row);
    const auto id = row->id;
    REQUIRE(repo.ucsCategory(id).isEmpty());
    taggedWave(t, "FEETHmn");
    scan();
    REQUIRE(repo.ucsCategory(id) == "FEETHmn");
    taggedWave(t, "WATRBubl");
    scan();
    REQUIRE(repo.ucsCategory(id) == "WATRBubl");
    REQUIRE(repo.setUcsCategory({ id }, "FOLYFeet", SampleRepository::UcsSource::manual).changed == 1);
    scan(true);
    REQUIRE(repo.ucsCategory(id) == "FOLYFeet");
    REQUIRE(repo.setUcsCategory({ id }, {}, SampleRepository::UcsSource::manualClear).changed == 1);
    scan(true);
    REQUIRE(repo.ucsCategory(id).isEmpty());
}

TEST_CASE("Legacy rows import embedded UCS once without reanalysis", "[indexing][ucs][embedded-ucs]")
{
    TestDirectory t;
    auto file = taggedWave(t, "FEETHmn");
    Database db(t.dir.getChildFile("catalog.sqlite"));
    SampleRepository repo(db);
    repo.createTables();
    SampleRecord row;
    row.filePath = file.getFullPathName();
    row.fileName = file.getFileName();
    row.fileSize = file.getSize();
    row.dateModified = file.getLastModificationTime().toMilliseconds();
    row.version = basicFeaturesVersion;
    row.fileHash = "original";
    const auto id = repo.upsert(row);
    REQUIRE(repo.setUcsCategory({id}, "WATRBubl", SampleRepository::UcsSource::fileName).changed == 1);
    IndexingService index(repo);
    const auto scan = [&]
    {
        REQUIRE(index.start({file.getParentDirectory().getFullPathName()}));
        REQUIRE(index.waitUntilFinished(10000));
    };
    scan();
    REQUIRE(index.progress().skipped == 1);
    REQUIRE(repo.indexStamps({row.filePath}).front()->ucsChecked);
    REQUIRE(repo.findByPath(row.filePath)->fileHash == "original");
    REQUIRE(repo.ucsSource(id) == (int) SampleRepository::UcsSource::embedded);
    REQUIRE(repo.ucsCategory(id) == "FEETHmn");
    REQUIRE(repo.setUcsCategory({id}, "WATRBubl", SampleRepository::UcsSource::fileName).changed == 0);
    scan();
    REQUIRE(index.progress().skipped == 1);
    t.wave("audio/neutral.wav");
    scan();
    REQUIRE(repo.ucsCategory(id).isEmpty());
}

TEST_CASE("Embedded metadata needs an explicit known CatID", "[ucs][embedded-ucs]")
{
    TestDirectory t;
    const auto file = t.dir.getChildFile("FEETHmn_example.mp3");
    // ID3v2.4, one UTF-8 TXXX frame.
    constexpr char tag[] = "ID3\4\0\0\0\0\0\x19" "TXXX\0\0\0\x0f\0\0" "\3CatID\0WATRBubl";
    REQUIRE(file.replaceWithData(tag, sizeof(tag) - 1));
    REQUIRE(ucs::readEmbedded(file).value_or("") == "WATRBubl");
    REQUIRE(file.replaceWithData(tag, sizeof(tag) - 3));
    REQUIRE_FALSE(ucs::readEmbedded(file).has_value());
    REQUIRE_FALSE(ucs::readEmbedded(taggedWave(t, "UNKNOWN")).has_value());

    const auto flac = t.dir.getChildFile("neutral.flac");
    constexpr char block[] = "fLaC\x84\0\0\x19" "\0\0\0\0\1\0\0\0\x0d\0\0\0" "catid=FEETHmn";
    REQUIRE(flac.replaceWithData(block, sizeof(block) - 1));
    REQUIRE(ucs::readEmbedded(flac).value_or("") == "FEETHmn");
}

TEST_CASE("Duplicate probes stay bounded when nearly all rows are visible", "[indexing][scan-probe]")
{
    TestDirectory t;
    Database db(t.dir.getChildFile("catalog.sqlite"));
    SampleRepository repo(db);
    repo.createTables();
    auto* handle = sonicator::detail::DatabaseAccess::handle(db);
    REQUIRE(sqlite3_exec(handle,
        "INSERT INTO samples(path,name,hash,format,error,size,modified,analyzed,duration,rate,bits,"
        "channels,version,peak,rms,centroid,rolloff,flatness,missing,search_key,is_link)"
        " WITH RECURSIVE n(i) AS (VALUES(1) UNION ALL SELECT i+1 FROM n WHERE i<12000)"
        " SELECT 'path'||i,'sample','other'||i,'wav','',0,0,0,0,0,0,0,1,0,0,0,0,0,0,'',0 FROM n",
        nullptr, nullptr, nullptr) == SQLITE_OK);
    SampleRecord row;
    row.filePath = t.dir.getChildFile("unique.wav").getFullPathName();
    row.fileName = "unique.wav";
    row.fileHash = "unique";
    int thousands = 0;
    sqlite3_progress_handler(handle, 1000, [](void* n) { ++*static_cast<int*>(n); return 0; }, &thousands);
    const auto duplicates = repo.writeAnalysisBatch({row});
    sqlite3_progress_handler(handle, 0, nullptr, nullptr);
    REQUIRE(duplicates == 0);
    CHECK(thousands < 20);
}
