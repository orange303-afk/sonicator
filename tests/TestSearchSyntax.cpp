#include <catch2/catch_test_macros.hpp>
#include "core/database/SampleRepository.h"
#include "core/database/SearchSyntax.h"
#include "ui/library/SearchSyntaxCard.h"
#include "ui/library/LibraryQueryRunner.h"
#include "TestHelpers.h"
#include <sqlite3.h>
#include <atomic>
using namespace sonicator;
namespace {
int64_t addSample(SampleRepository& repo, const juce::String& name, const juce::String& format)
{
    SampleRecord r;
    r.filePath = "/lib/" + name; r.fileName = name; r.format = format; r.fileHash = name;
    return repo.upsert(r);
}
int count(SampleRepository& repo, const juce::String& text)
{
    LibraryFilter filter; filter.text = text;
    return repo.query(filter, 100, 0).total;
}
}
TEST_CASE("Search terms understand masks, formats, types and notes", "[search][syntax]")
{
    auto terms = parseSearchTerms("*.rx2 ext:wav type:pad pad key:Am Amin note:C4 C4 plain");
    REQUIRE(terms.size() == 9);
    REQUIRE(terms[0].kind == SearchKind::Glob);
    REQUIRE(terms[1].kind == SearchKind::Format);
    REQUIRE(terms[1].text == "wav");
    REQUIRE(terms[2].kind == SearchKind::TypeOnly);
    REQUIRE(terms[3].kind == SearchKind::TypeOrText);
    REQUIRE(terms[4].kind == SearchKind::KeyOnly);
    REQUIRE(terms[4].tonic == 9);
    REQUIRE(terms[4].mode == "minor");
    REQUIRE(terms[5].kind == SearchKind::KeyOrText);
    REQUIRE(terms[6].kind == SearchKind::NoteOnly);
    REQUIRE(terms[6].midi == 60);
    REQUIRE(terms[7].kind == SearchKind::KeyOrText);
    REQUIRE(terms[8].kind == SearchKind::Text);
    REQUIRE(globToLike("kick_*.rx2") == "kick\\_%.rx2");
}
TEST_CASE("Masks and formats filter the whole catalog", "[search][database]")
{
    TestDirectory t; Database db(t.dir.getChildFile("search.sqlite"));
    SampleRepository repo(db); repo.createTables();
    addSample(repo, "a.rx2", "RX2");
    addSample(repo, "b.wav", "WAV");
    addSample(repo, "kick_01.wav", "WAV");
    addSample(repo, "kickX01.wav", "WAV");
    REQUIRE(count(repo, "*.rx2") == 1);
    REQUIRE(count(repo, "kick_*") == 1);
    REQUIRE(count(repo, "kick?01*") == 2); // masks apply to the complete file name
    REQUIRE(count(repo, "kick?01") == 0);
    REQUIRE(count(repo, "ext:wav") == 3);
    REQUIRE(count(repo, "format:rx2") == 1);
    REQUIRE(count(repo, "*.rex") == 0);
}
TEST_CASE("Type shorthand uses smart results and falls back to names", "[search][database]")
{
    TestDirectory t; Database db(t.dir.getChildFile("search-type.sqlite"));
    SampleRepository repo(db); repo.createTables();
    const auto mystery = addSample(repo, "mystery.wav", "WAV");
    addSample(repo, "Pad C4.wav", "WAV");
    addSample(repo, "kick.wav", "WAV");
    SmartResult result; result.type = "pad"; result.typeState = SmartState::Resolved;
    repo.setSmartResult(mystery, result);
    REQUIRE(count(repo, "type:pad") == 1);
    REQUIRE(count(repo, "pad") == 2); // smart result plus the file name
}
TEST_CASE("Key and note shorthand read smart results", "[search][database]")
{
    TestDirectory t; Database db(t.dir.getChildFile("search-key.sqlite"));
    SampleRepository repo(db); repo.createTables();
    const auto chord = addSample(repo, "chord.wav", "WAV");
    const auto bass = addSample(repo, "bass.wav", "WAV");
    const auto pad = addSample(repo, "mystery.pad", "WAV");
    const auto silent = addSample(repo, "silent.wav", "WAV");
    SmartResult chordResult; chordResult.keyTonic = 0; chordResult.keyMode = "minor";
    chordResult.keyState = SmartState::Resolved; repo.setSmartResult(chord, chordResult);
    SmartResult bassResult; bassResult.keyTonic = 9; bassResult.keyMode = "minor";
    bassResult.keyState = SmartState::Resolved; repo.setSmartResult(bass, bassResult);
    SmartResult padResult; padResult.rootNote = 60; padResult.rootState = SmartState::Resolved;
    repo.setSmartResult(pad, padResult);
    SmartResult silentResult; silentResult.rootNote = 60; silentResult.rootState = SmartState::Default;
    repo.setSmartResult(silent, silentResult);
    REQUIRE(count(repo, "key:Am") == 1);
    REQUIRE(count(repo, "key:Cmin") == 1);
    REQUIRE(count(repo, "Amin") == 1);       // smart key, not the file name
    REQUIRE(count(repo, "note:C4") == 1);    // default sampler roots are excluded
}
TEST_CASE("Literal percent and underscore never become SQL wildcards", "[search][database]")
{
    TestDirectory t; Database db(t.dir.getChildFile("search-literal.sqlite"));
    SampleRepository repo(db); repo.createTables();
    addSample(repo, "100%_kick.wav", "WAV");
    addSample(repo, "other.wav", "WAV");
    REQUIRE(count(repo, "100%") == 1);
    REQUIRE(count(repo, "kick_01") == 0);
    REQUIRE(count(repo, "foo:bar") == 0);
}
TEST_CASE("Manual overrides are the effective type and key in search", "[search][database]")
{
    TestDirectory t; Database db(t.dir.getChildFile("search-override.sqlite"));
    SampleRepository repo(db); repo.createTables();
    const auto sample = addSample(repo, "mystery.wav", "WAV");
    SmartOverride type; type.textValue = "pad";
    repo.setSmartOverride(sample, SmartField::Type, type);
    SmartOverride key; key.textValue = "D minor";
    repo.setSmartOverride(sample, SmartField::Key, key);
    REQUIRE(count(repo, "type:pad") == 1);
    REQUIRE(count(repo, "key:Dm") == 1);
    REQUIRE(count(repo, "type:kick") == 0);
    SmartOverride unknownType; unknownType.cleared = true;
    repo.setSmartOverride(sample, SmartField::Type, unknownType);
    REQUIRE(count(repo, "type:pad") == 0);
}

TEST_CASE("Search terms parse quotes and negations correctly", "[search][syntax][advanced]")
{
    auto terms = parseSearchTerms("\"rimshot\" -909 -ext:wav \"deep house\" -\"snare drum\" -type:pad");
    REQUIRE(terms.size() == 6);

    REQUIRE(terms[0].kind == SearchKind::ExactWord);
    REQUIRE(terms[0].text == "rimshot");
    REQUIRE_FALSE(terms[0].negated);

    REQUIRE(terms[1].kind == SearchKind::Text);
    REQUIRE(terms[1].text == "909");
    REQUIRE(terms[1].negated);

    REQUIRE(terms[2].kind == SearchKind::Format);
    REQUIRE(terms[2].text == "wav");
    REQUIRE(terms[2].negated);

    REQUIRE(terms[3].kind == SearchKind::ExactPhrase);
    REQUIRE(terms[3].text == "deep house");
    REQUIRE_FALSE(terms[3].negated);

    REQUIRE(terms[4].kind == SearchKind::ExactPhrase);
    REQUIRE(terms[4].text == "snare drum");
    REQUIRE(terms[4].negated);

    REQUIRE(terms[5].kind == SearchKind::TypeOnly);
    REQUIRE(terms[5].text == "pad");
    REQUIRE(terms[5].negated);
}

TEST_CASE("Exact word in quotes and negations filter database queries", "[search][database][advanced]")
{
    TestDirectory t; Database db(t.dir.getChildFile("search-advanced.sqlite"));
    SampleRepository repo(db); repo.createTables();

    addSample(repo, "rimshot.wav", "WAV");
    addSample(repo, "snare_rimshot_01.wav", "WAV");
    addSample(repo, "rimshots.wav", "WAV");
    addSample(repo, "SD_01.wav", "WAV");
    addSample(repo, "909_kick.wav", "WAV");
    addSample(repo, "808_kick.wav", "WAV");

    // "rimshot" in quotes matches only the whole word rimshot, not rimshots or SD_01:
    REQUIRE(count(repo, "\"rimshot\"") == 2);

    // Bare rimshot substring matches rimshot, snare_rimshot_01, rimshots, but NOT unrelated SD_01:
    REQUIRE(count(repo, "rimshot") == 3);

    // Negation excludes matches:
    REQUIRE(count(repo, "-909") == 5);
    REQUIRE(count(repo, "kick -909") == 1);
    REQUIRE(count(repo, "kick -808") == 1);

    // Negated format:
    REQUIRE(count(repo, "-ext:wav") == 0);
}

TEST_CASE("Search terms read tags, names, stars, ranges and alternation", "[search][syntax][advanced]")
{
    auto terms = parseSearchTerms(
        "tag:909,rim -tag:loop name:kick star:yes bpm:120-130 bpm:>128 dur:<2 dur:500ms "
        "size:>10mb rate:44.1khz ch:1 kick|snare -snare|clap");
    REQUIRE(terms.size() == 13);

    REQUIRE(terms[0].kind == SearchKind::TagOnly);
    REQUIRE(terms[0].values.size() == 2);
    REQUIRE(terms[0].values[0] == "909");
    REQUIRE(terms[0].values[1] == "rim");
    REQUIRE_FALSE(terms[0].negated);

    REQUIRE(terms[1].kind == SearchKind::TagOnly);
    REQUIRE(terms[1].negated);
    REQUIRE(terms[1].text == "loop");

    REQUIRE(terms[2].kind == SearchKind::NameOnly);
    REQUIRE(terms[2].text == "kick");

    REQUIRE(terms[3].kind == SearchKind::Starred);
    REQUIRE(terms[3].text == "1");

    REQUIRE(terms[4].kind == SearchKind::Compare);
    REQUIRE(terms[4].numberField == "bpm");
    REQUIRE(terms[4].hasMinimum);
    REQUIRE(terms[4].hasMaximum);
    REQUIRE(terms[4].minimum == 120.0);
    REQUIRE(terms[4].maximum == 130.0);

    // An open comparison leaves one end unset.
    REQUIRE(terms[5].kind == SearchKind::Compare);
    REQUIRE(terms[5].hasMinimum);
    REQUIRE_FALSE(terms[5].hasMaximum);
    REQUIRE(terms[5].minimum == 128.0);

    REQUIRE(terms[6].numberField == "duration");
    REQUIRE_FALSE(terms[6].hasMinimum);
    REQUIRE(terms[6].maximum == 2.0);

    // A unit suffix is read the way it is quoted: 500 ms is half a second.
    REQUIRE(terms[7].numberField == "duration");
    REQUIRE(terms[7].minimum == 0.5);
    REQUIRE(terms[7].maximum == 0.5);

    // A bare size is megabytes, so it agrees with the ">10mb" spelling of the same query.
    REQUIRE(terms[8].numberField == "size");
    REQUIRE(terms[8].minimum == 10.0 * 1024.0 * 1024.0);

    REQUIRE(terms[9].numberField == "rate");
    REQUIRE(terms[9].minimum == 44100.0);

    REQUIRE(terms[10].numberField == "channels");
    REQUIRE(terms[10].minimum == 1.0);
    REQUIRE(terms[10].maximum == 1.0);

    REQUIRE(terms[11].kind == SearchKind::AnyOf);
    REQUIRE(terms[11].values.size() == 2);
    REQUIRE(terms[11].values[0] == "kick");
    REQUIRE(terms[11].values[1] == "snare");
    REQUIRE_FALSE(terms[11].negated);

    REQUIRE(terms[12].kind == SearchKind::AnyOf);
    REQUIRE(terms[12].negated);

    // A numeric prefix with an unreadable value is a plain word, so it matches nothing rather than
    // everything; a single word with a bar is not an alternation.
    const auto broken = parseSearchTerms("bpm:fast kick|");
    REQUIRE(broken.size() == 2);
    REQUIRE(broken[0].kind == SearchKind::Text);
    REQUIRE(broken[0].text == "bpm:fast");
    REQUIRE(broken[1].kind == SearchKind::Text);
    REQUIRE(broken[1].text == "kick|");
}

TEST_CASE("Tag, name, star and numeric terms filter the catalog", "[search][database][advanced]")
{
    TestDirectory t; Database db(t.dir.getChildFile("search-terms.sqlite"));
    SampleRepository repo(db); repo.createTables();
    auto add = [&repo](const juce::String& name, const juce::String& path,
                       int64_t size, double duration)
    {
        SampleRecord r;
        r.filePath = path; r.fileName = name; r.format = "WAV"; r.fileHash = path;
        r.fileSize = size; r.duration = duration; r.sampleRate = 44100.0; r.numChannels = 2;
        return repo.upsert(r);
    };
    const auto nine = add("BD_909_kick.wav", "/lib/BD_909_kick.wav",
                          2 * 1024 * 1024, 0.4);
    const auto eight = add("BD_808_kick.wav", "/lib/BD_808_kick.wav",
                           12 * 1024 * 1024, 1.6);
    const auto snare = add("snare_909.wav", "/lib/kickfolder/snare_909.wav", 200 * 1024, 0.2);
    const auto kickTag = repo.createTag("Kick", 0xffe05a5a);
    const auto nineTag = repo.createTag("909", 0xff4f8fd0);
    const auto loopTag = repo.createTag("Loop", 0xff8fd06a);
    repo.assignTag({ nine, eight }, kickTag);
    repo.assignTag({ nine }, nineTag);
    repo.assignTag({ snare }, loopTag);
    // Tag names are folded in C++, not by SQLite's ASCII-only lower(), so a Cyrillic tag is found
    // by a lowercase query. juce::String(const char*) reads bytes as ASCII, so the literal goes
    // through fromUTF8 or every byte becomes a character of its own.
    const auto cyrillic = repo.createTag(
        juce::String::fromUTF8("\xD0\x91\xD0\xB8\xD1\x82\xD1\x8B"), 0xff7a6aea);
    repo.assignTag({ snare }, cyrillic);
    repo.setStarred({ nine }, true);
    SmartOverride tempo; tempo.numericValue = 124.0;
    repo.setSmartOverride(nine, SmartField::Bpm, tempo);

    REQUIRE(count(repo, "tag:kick") == 2);
    REQUIRE(count(repo, "-tag:kick") == 1);
    REQUIRE(count(repo, "tag:909") == 1);
    REQUIRE(count(repo, "tag:909,loop") == 2);
    const auto cyrQuery = "tag:" + juce::String::fromUTF8("\xD0\xB1\xD0\xB8\xD1\x82");
    REQUIRE(count(repo, cyrQuery) == 1);
    REQUIRE(count(repo, "-" + cyrQuery) == 2);

    // name: reads the file name only; the bare word also reads the folder path.
    REQUIRE(count(repo, "kickfolder") == 1);
    REQUIRE(count(repo, "name:kickfolder") == 0);
    REQUIRE(count(repo, "name:snare") == 1);

    REQUIRE(count(repo, "star:yes") == 1);
    REQUIRE(count(repo, "star:no") == 2);

    // The effective BPM carries the manual value, the same column the BPM sort reads.
    REQUIRE(count(repo, "bpm:124") == 1);
    REQUIRE(count(repo, "bpm:120-130") == 1);
    REQUIRE(count(repo, "bpm:>128") == 0);
    REQUIRE(count(repo, "bpm:<90") == 0);

    REQUIRE(count(repo, "dur:<1") == 2);
    REQUIRE(count(repo, "dur:1.5-2") == 1);
    REQUIRE(count(repo, "size:>5mb") == 1);
    REQUIRE(count(repo, "size:<1mb") == 1);
    REQUIRE(count(repo, "rate:44.1khz") == 3);
    REQUIRE(count(repo, "ch:2") == 3);

    REQUIRE(count(repo, "909|808") == 3);
    REQUIRE(count(repo, "kick|snare") == 3);
    // The bar is not an alternation inside a prefixed field: it stays a plain word.
    REQUIRE(count(repo, "tag:kick|loop") == 0);
}

TEST_CASE("The syntax card lists only forms the parser reads", "[search][syntax][ui]")
{
    // The card is the reference a person rests the pointer on, so every printed row has to be a real
    // query. A row that stopped being one would be a hint promising a syntax the field does not have.
    REQUIRE(SearchSyntaxCard::rows().size() >= 12);
    for (const auto& row : SearchSyntaxCard::rows())
    {
        const auto terms = parseSearchTerms(row.token);
        INFO("card row: " << row.token << " - " << row.meaning);
        REQUIRE(terms.size() == 1);
        if (terms[0].negated)
        {
            // "-909" is an ordinary word with a minus in front: exclusion, not a field.
            CHECK(terms[0].kind == SearchKind::Text);
            continue;
        }
        CHECK(terms[0].kind != SearchKind::Text);
    }
}

TEST_CASE("FTS5 trigram index accelerates text queries and stays synced across mutations",
          "[search][fts5][database]")
{
    TestDirectory t;
    const auto dbFile = t.dir.getChildFile("fts-sync.sqlite");
    const auto oldFolder = t.dir.getChildFile("old_pack");
    const auto newFolder = t.dir.getChildFile("new_pack");
    oldFolder.createDirectory();
    newFolder.createDirectory();

    Database db(dbFile);
    SampleRepository repo(db);
    repo.createTables();
    REQUIRE(repo.searchIndexComplete());

    auto makeRec = [](const juce::String& path, const juce::String& name,
                      const juce::String& fmt = "WAV", const juce::String& container = {})
    {
        SampleRecord r;
        r.filePath = path;
        r.fileName = name;
        r.format = fmt;
        r.fileHash = path + "-" + name;
        r.containerPath = container;
        return r;
    };

    const auto kickPath = oldFolder.getChildFile("alpha_kick.wav").getFullPathName();
    const auto snarePath = oldFolder.getChildFile("bravo_snare.aif").getFullPathName();
    const auto fxPath = t.dir.getChildFile("fx_riser_99.wav").getFullPathName();
    const auto discImg = t.dir.getChildFile("akai.img").getFullPathName();
    const auto cyrName = juce::String::fromUTF8("\xD0\x91\xD0\xB0\xD1\x81_Lead.wav");
    const auto cyrPath = t.dir.getChildFile(cyrName).getFullPathName();

    const auto kickId = repo.upsert(makeRec(kickPath, "alpha_kick.wav", "WAV"));
    repo.upsert(makeRec(snarePath, "bravo_snare.aif", "AIFF"));
    repo.upsert(makeRec(fxPath, "fx_riser_99.wav", "WAV"));
    repo.upsert(makeRec(cyrPath, cyrName, "WAV"));

    // Query plan uses samples_fts for 3+ codepoint terms (text, phrase, name:, alternation).
    for (const auto* q : { "kick", "\"deep\"", "name:alpha", "kick|snare" })
    {
        LibraryFilter f;
        f.text = q;
        INFO("query: " << q);
        CHECK(repo.explainQueryIds(f).contains("samples_fts"));
    }

    // 1-2 char terms and negated terms remain accurate without breaking trigram bounds.
    CHECK(count(repo, "fx") == 1);
    CHECK(count(repo, "fx -riser") == 0);
    CHECK(count(repo, "kick") == 1);
    CHECK(count(repo, juce::String::fromUTF8("\xD0\xB1\xD0\xB0\xD1\x81")) == 1);
    CHECK(count(repo, "kick|snare") == 2);

    // Upsert update on same path replaces FTS entry (old filename disappears, new filename appears).
    repo.upsert(makeRec(kickPath, "omega_tom.wav", "WAV"));
    CHECK(count(repo, "name:alpha_kick") == 0);
    CHECK(count(repo, "name:omega_tom") == 1);
    CHECK(count(repo, "omega_tom") == 1);
    CHECK(repo.findById(kickId)->fileName == "omega_tom.wav");

    // Disc contents upsert and delete stay in sync.
    repo.replaceDiscContents(discImg, 1024, 100,
                             { makeRec(discImg + "::disc_pad_01", "disc_pad_01", "AKAI", discImg) });
    CHECK(count(repo, "disc_pad_01") == 1);
    repo.deleteDiscContents(discImg);
    CHECK(count(repo, "disc_pad_01") == 0);

    // relocateRoots updates FTS entries for moved paths.
    repo.addRoot(oldFolder.getFullPathName());
    const auto reloc = repo.relocateRoots({ { oldFolder.getFullPathName(), newFolder.getFullPathName() } });
    CHECK(reloc.movedFiles == 2);
    CHECK(count(repo, "old_pack") == 0);
    CHECK(count(repo, "new_pack") == 2);

    // removeSamplesWithFormats, removeByPaths, and removeFolder prune FTS rows.
    CHECK(repo.removeSamplesWithFormats({ "AIFF" }) == 1);
    CHECK(count(repo, "bravo_snare") == 0);
    repo.removeByPaths({ fxPath });
    CHECK(count(repo, "fx_riser_99") == 0);
    repo.removeFolder(newFolder.getFullPathName());
    CHECK(count(repo, "omega_tom") == 0);
}

TEST_CASE("FTS5 search falls back to LIKE when absent and rebuilds in chunks",
          "[search][fts5][database]")
{
    TestDirectory t;
    const auto dbFile = t.dir.getChildFile("fts-rebuild.sqlite");
    Database db(dbFile);
    SampleRepository repo(db);
    repo.createTables();
    addSample(repo, "100%_kick_alpha.wav", "WAV");
    addSample(repo, "snare_beta.wav", "WAV");
    addSample(repo, "pad_gamma.wav", "WAV");

    // Simulate a legacy catalog without samples_fts or ready marker.
    {
        sqlite3* raw = nullptr;
        REQUIRE(sqlite3_open(dbFile.getFullPathName().toRawUTF8(), &raw) == SQLITE_OK);
        REQUIRE(sqlite3_exec(raw, "DROP TABLE samples_fts; DELETE FROM smart_meta WHERE key IN ('search_fts_v1','search_fts_last_id');",
                             nullptr, nullptr, nullptr) == SQLITE_OK);
        sqlite3_close(raw);
    }

    CHECK_FALSE(repo.searchIndexComplete());
    // Queries still return exact results via LIKE fallback.
    CHECK(count(repo, "100%") == 1);
    CHECK(count(repo, "kick_alpha") == 1);
    CHECK(count(repo, "snare|pad") == 2);

    // Re-run createTables() to recreate virtual table, then rebuild via refreshSearchIndex().
    // First test cancellation at the first check, then resume to completion.
    repo.createTables();
    {
        sqlite3* raw = nullptr;
        REQUIRE(sqlite3_open(dbFile.getFullPathName().toRawUTF8(), &raw) == SQLITE_OK);
        REQUIRE(sqlite3_exec(raw, "DELETE FROM samples_fts; DELETE FROM smart_meta WHERE key IN ('search_fts_v1','search_fts_last_id');",
                             nullptr, nullptr, nullptr) == SQLITE_OK);
        sqlite3_close(raw);
    }
    CHECK_FALSE(repo.searchIndexComplete());
    CHECK_FALSE(repo.refreshSearchIndex([] { return true; }));
    CHECK_FALSE(repo.searchIndexComplete());
    REQUIRE(repo.refreshSearchIndex([] { return false; }));
    REQUIRE(repo.searchIndexComplete());
    CHECK(count(repo, "100%") == 1);
    CHECK(count(repo, "kick_alpha") == 1);
    CHECK(count(repo, "snare|pad") == 2);
    LibraryFilter f;
    f.text = "kick_alpha";
    CHECK(repo.explainQueryIds(f).contains("samples_fts"));
}

TEST_CASE("LibraryQueryRunner executes paged and virtual queries on a background thread",
          "[search][async][database]")
{
    TestDirectory t;
    const auto dbFile = t.dir.getChildFile("async-query.sqlite");
    Database db(dbFile);
    SampleRepository repo(db);
    repo.createTables();
    const auto k1 = addSample(repo, "kick_01.wav", "WAV");
    const auto k2 = addSample(repo, "kick_02.wav", "WAV");
    addSample(repo, "snare_01.wav", "WAV");

    LibraryQueryRunner runner(dbFile);

    std::atomic<bool> pagedDone { false };
    LibraryQueryResult pagedResult;
    LibraryQueryRequest pagedReq;
    pagedReq.generation = 1;
    pagedReq.filter.text = "kick";
    pagedReq.pageSize = 100;
    runner.request(pagedReq, [&](LibraryQueryResult res)
    {
        pagedResult = std::move(res);
        pagedDone = true;
    });
    REQUIRE(pumpUntil([&] { return pagedDone.load(); }, 5000));
    CHECK(pagedResult.error.isEmpty());
    CHECK(pagedResult.generation == 1);
    CHECK(pagedResult.catalogCount == 2);
    REQUIRE(pagedResult.pageSamples.size() == 2);

    std::atomic<bool> virtualDone { false };
    LibraryQueryResult virtualResult;
    LibraryQueryRequest virtualReq;
    virtualReq.generation = 2;
    virtualReq.filter.text = "kick";
    virtualReq.pageSize = 0;
    runner.request(virtualReq, [&](LibraryQueryResult res)
    {
        virtualResult = std::move(res);
        virtualDone = true;
    });
    REQUIRE(pumpUntil([&] { return virtualDone.load(); }, 5000));
    CHECK(virtualResult.error.isEmpty());
    CHECK(virtualResult.generation == 2);
    CHECK(virtualResult.virtualIds == std::vector<int64_t>{ k1, k2 });
}

#include "ui/library/LibrarySessionController.h"

TEST_CASE("LibrarySessionController manages catalog lifecycle and supersedes stale async queries",
          "[search][async][database]")
{
    TestDirectory t;
    const auto dbFile = t.dir.getChildFile("session-controller.sqlite");
    Database db(dbFile);
    SampleRepository repo(db);
    repo.createTables();
    addSample(repo, "kick_session.wav", "WAV");
    addSample(repo, "snare_session.wav", "WAV");

    LibrarySessionController session;
    session.attachCatalog(repo, dbFile);
    REQUIRE(session.hasAsyncQueryRunner());

    session.filter.text = "kick";
    const auto syncRes = session.runSyncQuery(repo, false, 0);
    REQUIRE(syncRes.error.isEmpty());
    REQUIRE(syncRes.pageSamples.size() == 1);
    REQUIRE(syncRes.pageSamples.front().fileName == "kick_session.wav");

    int firstCount = 0;
    int secondCount = 0;
    std::atomic<bool> secondArrived { false };

    session.filter.text = "kick";
    session.requestAsyncQuery(repo, false, 0, [&](LibraryQueryResult) { ++firstCount; });
    session.filter.text = "snare";
    session.requestAsyncQuery(repo, false, 0, [&](LibraryQueryResult res)
    {
        ++secondCount;
        CHECK(res.pageSamples.size() == 1);
        CHECK(res.pageSamples.front().fileName == "snare_session.wav");
        secondArrived = true;
    });

    REQUIRE(pumpUntil([&] { return secondArrived.load(); }, 5000));
    CHECK(firstCount == 0);
    CHECK(secondCount == 1);

    // A synchronous deletion refresh supersedes a query already queued for the same view.
    bool staleArrived = false;
    session.requestAsyncQuery(repo, false, 0, [&](LibraryQueryResult) { staleArrived = true; });
    const auto snare = repo.query(session.filter, 10, 0).samples.front().filePath;
    repo.removeByPaths({ snare });
    CHECK(session.runSyncQuery(repo, false, 0).pageSamples.empty());
    CHECK_FALSE(pumpUntil([&] { return staleArrived; }, 200));

    session.detachCatalog();
    CHECK_FALSE(session.hasAsyncQueryRunner());
}
