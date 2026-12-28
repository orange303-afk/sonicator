#include "core/dsp/AnalysisAudio.h"
#include <catch2/catch_test_macros.hpp>
#include "core/indexing/IndexingService.h"
#include "TestHelpers.h"
#include <iostream>
#include <sqlite3.h>
using namespace sonicator;
TEST_CASE("Three hundred thousand rows finalize quickly with correct missing flags", "[.scale]")
{
    TestDirectory t;
    auto audio = t.dir.getChildFile("audio"); audio.createDirectory();
    t.wave("audio/keep.wav", 440);
    auto dbPath = t.dir.getChildFile("catalog.sqlite");
    Database db(dbPath); SampleRepository repo(db); repo.createTables();
    {
        sqlite3* raw = nullptr; REQUIRE(sqlite3_open(dbPath.getFullPathName().toRawUTF8(), &raw) == SQLITE_OK);
        REQUIRE(sqlite3_exec(raw, "BEGIN", nullptr, nullptr, nullptr) == SQLITE_OK);
        sqlite3_stmt* s = nullptr;
        REQUIRE(sqlite3_prepare_v2(raw, "INSERT INTO samples(path,name,hash,format,error,size,modified,version,missing,search_key)"
            " VALUES(?,?,'h','WAV','',0,0,1,0,?)", -1, &s, nullptr) == SQLITE_OK);
        int failedInserts = 0;
        for (int i = 0; i < 300000; ++i)
        {
            const auto name = "ghost_" + juce::String(i) + ".wav";
            const auto path = audio.getChildFile(name).getFullPathName();
            sqlite3_bind_text(s, 1, path.toRawUTF8(), -1, SQLITE_TRANSIENT);
            sqlite3_bind_text(s, 2, name.toRawUTF8(), -1, SQLITE_TRANSIENT);
            const auto key = SampleRepository::searchKey(name, path);
            sqlite3_bind_text(s, 3, key.toRawUTF8(), -1, SQLITE_TRANSIENT);
            if (sqlite3_step(s) != SQLITE_DONE) ++failedInserts;
            sqlite3_reset(s);
        }
        sqlite3_finalize(s);
        REQUIRE(failedInserts == 0);
        // This fixture bypasses SampleRepository::upsert, which normally maintains the ready FTS index.
        REQUIRE(sqlite3_exec(raw, "INSERT INTO samples_fts(rowid, search_key) SELECT id, search_key FROM samples",
                             nullptr, nullptr, nullptr) == SQLITE_OK);
        REQUIRE(sqlite3_exec(raw, "COMMIT", nullptr, nullptr, nullptr) == SQLITE_OK);
        sqlite3_close(raw);
    }
    {
        sqlite3* raw = nullptr; REQUIRE(sqlite3_open(dbPath.getFullPathName().toRawUTF8(), &raw) == SQLITE_OK);
        sqlite3_stmt* s = nullptr;
        REQUIRE(sqlite3_prepare_v2(raw, "EXPLAIN QUERY PLAN SELECT id,path,missing FROM samples WHERE id>0 ORDER BY id LIMIT 5000", -1, &s, nullptr) == SQLITE_OK);
        bool tempSort = false;
        while (sqlite3_step(s) == SQLITE_ROW)
            if (juce::String((const char*) sqlite3_column_text(s, 3)).containsIgnoreCase("TEMP B-TREE")) tempSort = true;
        sqlite3_finalize(s);
        REQUIRE(sqlite3_prepare_v2(raw, "EXPLAIN QUERY PLAN SELECT id,path,name,hash,format,error,size,modified,analyzed,"
            "duration,rate,bits,channels,version,peak,rms,centroid,rolloff,flatness,missing,starred"
            " FROM samples ORDER BY name COLLATE NOCASE,id LIMIT 10000", -1, &s, nullptr) == SQLITE_OK);
        bool usesSortIndex = false, pageTempSort = false;
        while (sqlite3_step(s) == SQLITE_ROW)
        {
            const juce::String detail((const char*) sqlite3_column_text(s, 3));
            if (detail.containsIgnoreCase("samples_name_id")) usesSortIndex = true;
            if (detail.containsIgnoreCase("TEMP B-TREE")) pageTempSort = true;
        }
        sqlite3_finalize(s); sqlite3_close(raw);
        CHECK(repo.spectralFilesInFolder(audio.getFullPathName(), [] { return false; }).size() == 300000);
        CHECK(repo.spectralFilesInFolder(audio.getFullPathName(), [] { return true; }).empty());
        REQUIRE_FALSE(tempSort);
        REQUIRE(usesSortIndex);
        REQUIRE_FALSE(pageTempSort);
    }
    IndexingService index(repo);
    const auto started = juce::Time::getMillisecondCounterHiRes();
    REQUIRE(index.start({audio.getFullPathName()})); REQUIRE(index.waitUntilFinished(120000));
    const auto seconds = (juce::Time::getMillisecondCounterHiRes() - started) / 1000.0;
    REQUIRE(repo.count() == 300001);
    REQUIRE_FALSE(repo.findByPath(audio.getChildFile("keep.wav").getFullPathName())->missing);
    REQUIRE(repo.findByPath(audio.getChildFile("ghost_150000.wav").getFullPathName())->missing);
    REQUIRE(index.progress().analyzed >= 1);
    REQUIRE(seconds < 60.0);
    std::cout << "300k reconciliation: " << seconds << " s\n";
    const auto rescanned = juce::Time::getMillisecondCounterHiRes();
    REQUIRE(index.start({audio.getFullPathName()})); REQUIRE(index.waitUntilFinished(120000));
    const auto rescanSeconds = (juce::Time::getMillisecondCounterHiRes() - rescanned) / 1000.0;
    REQUIRE(index.progress().analyzed == 0);
    REQUIRE(repo.findByPath(audio.getChildFile("ghost_150000.wav").getFullPathName())->missing);
    REQUIRE(rescanSeconds < 60.0);
    std::cout << "300k unchanged rescan: " << rescanSeconds << " s\n";
    {
        LibraryFilter f; f.text = "ghost";
        const auto searchStart = juce::Time::getMillisecondCounterHiRes();
        auto matches = repo.query(f, 10000, 0);
        const auto searchMs = juce::Time::getMillisecondCounterHiRes() - searchStart;
        REQUIRE(matches.total == 300000);
        REQUIRE(matches.samples.size() == 10000);
        f.text = "ghost_150000";
        REQUIRE(repo.query(f, 10000, 0).total == 1);
        std::cout << "300k whole-catalog search: " << searchMs << " ms\n";
        REQUIRE(searchMs < 500.0);
        f.text.clear(); f.folder = audio.getFullPathName();
        REQUIRE(repo.query(f, 10000, 0).total == 300001);
        f.text.clear(); f.folder.clear();
        const auto allIdsStart = juce::Time::getMillisecondCounterHiRes();
        auto allIds = repo.queryIds(f);
        std::cout << "300k unfiltered id query: "
                  << (juce::Time::getMillisecondCounterHiRes() - allIdsStart) << " ms\n";
        REQUIRE(allIds.size() == 300001);
        f.text = "ghost";
        const auto idsStart = juce::Time::getMillisecondCounterHiRes();
        auto ids = repo.queryIds(f);
        const auto idsMs = juce::Time::getMillisecondCounterHiRes() - idsStart;
        REQUIRE(ids.size() == 300000);
        std::cout << "300k virtual id query: " << idsMs << " ms\n";
        REQUIRE(idsMs < 2000.0);
        std::vector<int64_t> blockIds(ids.begin() + 150000, ids.begin() + 150400);
        const auto blockStart = juce::Time::getMillisecondCounterHiRes();
        auto block = repo.recordsByIds(blockIds);
        const auto blockMs = juce::Time::getMillisecondCounterHiRes() - blockStart;
        REQUIRE(block.size() == 400);
        std::cout << "400 virtual rows: " << blockMs << " ms\n";
        REQUIRE(blockMs < 500.0);
    }
    {
        // Simulate the first launch of this build against an existing 300k catalog.
        sqlite3* raw = nullptr; REQUIRE(sqlite3_open(dbPath.getFullPathName().toRawUTF8(), &raw) == SQLITE_OK);
        REQUIRE(sqlite3_exec(raw, "PRAGMA user_version=2", nullptr, nullptr, nullptr) == SQLITE_OK);
        sqlite3_close(raw);
        const auto migrateStart = juce::Time::getMillisecondCounterHiRes();
        repo.createTables();
        const auto migrateSeconds = (juce::Time::getMillisecondCounterHiRes() - migrateStart) / 1000.0;
        std::cout << "300k v2->v3 search backfill: " << migrateSeconds << " s\n";
        REQUIRE(migrateSeconds < 60.0);
        LibraryFilter f; f.text = "ghost_150000";
        REQUIRE(repo.query(f, 10000, 0).total == 1);
        REQUIRE(repo.tags().size() == 27);
    }
}
TEST_CASE("Index and reopen ten thousand real WAV files", "[.benchmark]")
{
    TestDirectory t;
    auto original = t.wave("source.wav", 440, 1, 2048);
    auto folder = t.dir.getChildFile("library"); folder.createDirectory();
    for (int i = 0; i < 10000; ++i)
        REQUIRE(original.copyFileTo(folder.getChildFile("sample_" + juce::String(i) + ".wav")));
    const auto path = t.dir.getChildFile("library.sqlite");
    const auto before = juce::Time::getMillisecondCounterHiRes();
    {
        Database db(path); SampleRepository repo(db); repo.createTables(); IndexingService index(repo);
        REQUIRE(index.start({folder.getFullPathName()})); REQUIRE(index.waitUntilFinished(180000));
        auto p = index.progress(); REQUIRE(p.analyzed == 10000); REQUIRE(p.failed == 0);
        REQUIRE(repo.count() == 10000);
        std::cout << "Initial 10000-file index: " << (juce::Time::getMillisecondCounterHiRes()-before)/1000 << " s\n";
    }
    {
        Database db(path); SampleRepository repo(db); repo.createTables();
        REQUIRE(repo.count() == 10000); REQUIRE(repo.page(10000).size() == 10000);
        IndexingService index(repo);
        auto start = juce::Time::getMillisecondCounterHiRes();
        REQUIRE(index.start({folder.getFullPathName()})); REQUIRE(index.waitUntilFinished(60000));
        REQUIRE(index.progress().skipped == 10000); REQUIRE(index.progress().analyzed == 0);
        std::cout << "Unchanged rescan: " << (juce::Time::getMillisecondCounterHiRes()-start)/1000 << " s\n";
    }
}
TEST_CASE("A sparse WAV larger than one gigabyte is decoded incrementally and cancellable", "[.large-file]")
{
    TestDirectory t; auto file = t.dir.getChildFile("large.wav");
    constexpr int bytes = 1200000000;
    {
        auto stream = file.createOutputStream(); REQUIRE(stream != nullptr);
        stream->write("RIFF",4); stream->writeInt(bytes+36); stream->write("WAVEfmt ",8);
        stream->writeInt(16); stream->writeShort(1); stream->writeShort(1);
        stream->writeInt(44100); stream->writeInt(88200); stream->writeShort(2); stream->writeShort(16);
        stream->write("data",4); stream->writeInt(bytes);
        REQUIRE(stream->setPosition((int64_t) bytes+43)); stream->writeByte(0);
    }
    REQUIRE(file.getSize() == (int64_t) bytes+44);
    int chunks = 0;
    auto result = BasicAnalyzer().analyze(file,[&] { return ++chunks > 8; });
    REQUIRE(result.error == "Cancelled"); REQUIRE(chunks == 9);
    REQUIRE(result.duration > 13000);
    chunks = 0;
    auto aborted = BasicAnalyzer().analyzeAndHash(file, [&] { return ++chunks > 8; });
    CHECK(aborted.error == "Cancelled");
    CHECK(aborted.fileHash.isEmpty());
    {
        juce::FileOutputStream stream(file);
        REQUIRE(stream.setPosition((int64_t)bytes + 42));
        REQUIRE(stream.writeShort(16384));
    }
    const auto started = juce::Time::getMillisecondCounterHiRes();
    const auto complete = BasicAnalyzer().analyzeAndHash(file);
    std::cout << "1.2 GB sparse WAV with final impulse: "
              << juce::Time::getMillisecondCounterHiRes() - started << " ms\n";
    REQUIRE(complete.error.isEmpty());
    CHECK(complete.fileSize == (int64_t)bytes + 44);
    CHECK(complete.peakLevel == 0.5);
    CHECK(std::abs(complete.rmsLevel - 0.5 / std::sqrt(bytes / 2.0)) < 1.0e-12);
    CHECK(complete.fileHash == FileScanner::computeFileHash(file));
}

TEST_CASE("RF64 indexing reaches the last frame beyond four GiB", "[.][rf64-scale]")
{
    TestDirectory t;
    const auto file = t.dir.getChildFile("extended.wav");
    constexpr int64_t bytes = (1LL << 32) + 4098, header = 80;
    {
        auto stream = file.createOutputStream();
        REQUIRE(stream != nullptr);
        stream->write("RF64", 4); stream->writeInt(-1); stream->write("WAVEds64", 8);
        stream->writeInt(28); stream->writeInt64(bytes + header - 8);
        stream->writeInt64(bytes); stream->writeInt64(bytes / 2); stream->writeInt(0);
        stream->write("fmt ", 4); stream->writeInt(16); stream->writeShort(1); stream->writeShort(1);
        stream->writeInt(48000); stream->writeInt(96000); stream->writeShort(2); stream->writeShort(16);
        stream->write("data", 4); stream->writeInt(-1);
        REQUIRE(stream->getPosition() == header);
        REQUIRE(stream->setPosition(header + bytes - 2));
        REQUIRE(stream->writeShort(16384));
    }
    REQUIRE(file.getSize() == bytes + header);
    const auto start = juce::Time::getMillisecondCounterHiRes();
    const auto result = BasicAnalyzer().analyzeAndHash(file);
    std::cout << "RF64 full analysis and hash: " << juce::Time::getMillisecondCounterHiRes() - start << " ms\n";
    INFO(result.error);
    REQUIRE(result.error.isEmpty());
    CHECK(result.peakLevel == 0.5);
    CHECK(result.duration == (bytes / 2) / 48000.0);
    CHECK(std::abs(result.rmsLevel - 0.5 / std::sqrt(bytes / 2.0)) < 1.0e-12);
    const auto prefix = readAnalysisAudio(file);
    REQUIRE(prefix.ok());
    CHECK(prefix.truncated);
    CHECK(prefix.buffer.getNumSamples() == 60 * 48000);
    juce::FileInputStream source(file);
    REQUIRE(source.openedOk());
    juce::BufferedInputStream buffered(source, 65536);
    CHECK(result.fileHash == juce::SHA256(buffered).toHexString());
}
