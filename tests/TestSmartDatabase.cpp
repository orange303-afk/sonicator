#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>
#include "core/database/CatalogSchema.h"
#include "core/database/SampleRepository.h"
#include "core/smart/SmartResolver.h"
#include "TestHelpers.h"
#include <sqlite3.h>
using namespace sonicator;
namespace {
void rawExec(const juce::File& file, const char* sql)
{
    sqlite3* db = nullptr;
    REQUIRE(sqlite3_open(file.getFullPathName().toRawUTF8(), &db) == SQLITE_OK);
    REQUIRE(sqlite3_exec(db, sql, nullptr, nullptr, nullptr) == SQLITE_OK);
    sqlite3_close(db);
}
int rawScalar(const juce::File& file, const char* sql)
{
    sqlite3* db = nullptr;
    REQUIRE(sqlite3_open(file.getFullPathName().toRawUTF8(), &db) == SQLITE_OK);
    sqlite3_stmt* s = nullptr;
    REQUIRE(sqlite3_prepare_v2(db, sql, -1, &s, nullptr) == SQLITE_OK);
    const int value = sqlite3_step(s) == SQLITE_ROW ? sqlite3_column_int(s, 0) : -1;
    sqlite3_finalize(s);
    sqlite3_close(db);
    return value;
}
SmartCandidate candidate(SmartField field, juce::String source, juce::String text, double number)
{
    SmartCandidate c; c.field = field; c.source = std::move(source); c.textValue = std::move(text);
    c.numericValue = number;
    return c;
}
}
TEST_CASE("Schema 5 catalogs upgrade to current schema with a backup and keep identity", "[smart][database]")
{
    auto file = juce::File::getSpecialLocation(juce::File::tempDirectory)
        .getNonexistentChildFile("sonicator-smart-upgrade", ".sqlite");
    int64_t id = 0;
    {
        Database db(file); SampleRepository repo(db); repo.createTables();
        SampleRecord r; r.filePath = "/lib/kick.wav"; r.fileName = "kick.wav";
        r.fileHash = "h"; r.version = basicFeaturesVersion;
        id = repo.upsert(r);
        repo.setStarred({ id }, true);
        const auto tag = repo.createTag("Phase2", 0xff00ff00);
        repo.setSampleTag(id, tag, true);
    }
    rawExec(file, "PRAGMA user_version=5;");
    {
        Database db(file); SampleRepository repo(db); repo.createTables();
        REQUIRE(rawScalar(file, "SELECT user_version FROM pragma_user_version") == catalogSchemaVersion);
        auto r = repo.findByPath("/lib/kick.wav");
        REQUIRE(r.has_value());
        REQUIRE(r->id == id);
        REQUIRE(r->starred);
        REQUIRE(repo.tagsForSample(id).size() == 1);
        bool backup = false;
        for (const auto& entry : file.getParentDirectory().findChildFiles(juce::File::findFiles, false,
                 file.getFileName() + ".backup-*"))
            backup = entry.getFileName().startsWith(file.getFileName() + ".backup-");
        REQUIRE(backup);
    }
    file.deleteFile();
}
TEST_CASE("Smart candidates are replaced atomically and results survive reopen", "[smart][database]")
{
    auto file = juce::File::getSpecialLocation(juce::File::tempDirectory)
        .getNonexistentChildFile("sonicator-smart-store", ".sqlite");
    int64_t id = 0;
    {
        Database db(file); SampleRepository repo(db); repo.createTables();
        SampleRecord r; r.filePath = "/lib/loop.wav"; r.fileName = "loop.wav"; r.fileHash = "h";
        id = repo.upsert(r);
        repo.replaceSmartCandidates(id, { candidate(SmartField::Bpm, "filename", {}, 128),
                                          candidate(SmartField::Key, "filename", "C minor", 0) });
        REQUIRE(repo.smartCandidates(id).size() == 2);
        repo.replaceSmartCandidates(id, { candidate(SmartField::Bpm, "wav_acid", {}, 120) });
        REQUIRE(repo.smartCandidates(id).size() == 1);
        REQUIRE(repo.smartCandidates(id).front().source == "wav_acid");
        SmartResult result;
        result.bpm = 120; result.hasBpm = true; result.bpmState = SmartState::Resolved;
        result.keyTonic = 0; result.keyMode = "minor"; result.keyState = SmartState::Conflicting;
        result.explanation = "bpm: wav_acid=120";
        result.pipelineState = SmartPipelineState::Complete;
        result.revision = 1;
        result.extractorVersion = smartExtractorsVersion;
        result.resolverVersion = smartResolverVersion;
        result.dspVersion = smartDspVersion;
        repo.setSmartResult(id, result);
        REQUIRE(repo.samplesNeedingSmartAnalysis(0, 10).empty());
    }
    {
        Database db(file); SampleRepository repo(db); repo.createTables();
        auto result = repo.smartResult(id);
        REQUIRE(result.has_value());
        REQUIRE(result->bpm == 120);
        REQUIRE(result->hasBpm);
        REQUIRE(result->keyTonic == 0);
        REQUIRE(result->keyMode == "minor");
        REQUIRE(result->keyState == SmartState::Conflicting);
        REQUIRE(result->explanation == "bpm: wav_acid=120");
    }
    file.deleteFile();
}
TEST_CASE("Overrides survive candidate replacement and can be cleared", "[smart][database]")
{
    auto file = juce::File::getSpecialLocation(juce::File::tempDirectory)
        .getNonexistentChildFile("sonicator-smart-override", ".sqlite");
    {
        Database db(file); SampleRepository repo(db); repo.createTables();
        SampleRecord r; r.filePath = "/lib/snare.wav"; r.fileName = "snare.wav"; r.fileHash = "h";
        const auto id = repo.upsert(r);
        SmartOverride overrideValue; overrideValue.textValue = "D minor";
        repo.setSmartOverride(id, SmartField::Key, overrideValue);
        repo.replaceSmartCandidates(id, { candidate(SmartField::Key, "filename", "C major", 0) });
        auto overrides = repo.smartOverrides(id);
        REQUIRE(overrides.count(SmartField::Key) == 1);
        REQUIRE(overrides[SmartField::Key].textValue == "D minor");
        auto result = resolveSmart(repo.smartCandidates(id), overrides);
        REQUIRE(result.keyTonic == 2);
        REQUIRE(result.keyState == SmartState::Resolved);
        REQUIRE(result.keyOverride == OverrideState::Value);
        repo.clearSmartOverride(id, SmartField::Key);
        REQUIRE(repo.smartOverrides(id).empty());
    }
    file.deleteFile();
}
TEST_CASE("Deleting a sample removes its smart rows", "[smart][database]")
{
    auto file = juce::File::getSpecialLocation(juce::File::tempDirectory)
        .getNonexistentChildFile("sonicator-smart-cascade", ".sqlite");
    Database db(file); SampleRepository repo(db); repo.createTables();
    SampleRecord r; r.filePath = "/lib/x.wav"; r.fileName = "x.wav"; r.fileHash = "h";
    const auto id = repo.upsert(r);
    repo.replaceSmartCandidates(id, { candidate(SmartField::Bpm, "filename", {}, 100) });
    SmartResult result; result.bpm = 100; result.hasBpm = true; repo.setSmartResult(id, result);
    rawExec(file, ("PRAGMA foreign_keys=ON; DELETE FROM samples WHERE id=" + juce::String(id) + ";").toRawUTF8());
    REQUIRE(repo.smartCandidates(id).empty());
    REQUIRE_FALSE(repo.smartResult(id).has_value());
    file.deleteFile();
}

TEST_CASE("Applicability hides a one-shot's BPM and foley's key and BPM", "[smart][database][applicability]")
{
    TestDirectory t; Database db(t.dir.getChildFile("applicability.sqlite"));
    SampleRepository repo(db); repo.createTables();
    auto add = [&repo](const juce::String& name)
    {
        SampleRecord r; r.filePath = "/lib/" + name; r.fileName = name; r.fileHash = "h-" + name;
        return repo.upsert(r);
    };
    auto publish = [&repo](int64_t id, const juce::String& type, const juce::String& structure,
                           double bpm, const juce::String& key, const juce::String& category)
    {
        SmartPublication publication;
        publication.sampleId = id;
        publication.expectedRevision = repo.smartRevision(id);
        publication.ucsCategory = category;
        publication.candidates = { candidate(SmartField::Type, "filename", type, 0),
                                   candidate(SmartField::Structure, "filename", structure, 0),
                                   candidate(SmartField::Bpm, "filename", {}, bpm),
                                   candidate(SmartField::Key, "filename", key, 0) };
        publication.catalogPath = repo.catalogPath();
        REQUIRE(repo.publishSmartAnalysis(publication).published);
    };
    const auto loop = add("loop.wav");
    const auto shot = add("shot.wav");
    const auto foley = add("foley.wav");
    const auto category = add("category.wav");
    REQUIRE(repo.setUcsCategory({ category }, "FOLYFeet",
                                SampleRepository::UcsSource::manual).changed == 1);
    publish(loop, "pad", "loop", 90, "A minor", {});
    publish(shot, "kick", "one-shot", 128, "C minor", {});
    publish(foley, "Foley", "loop", 120, "C minor", {});
    publish(category, "FX", "loop", 120, "C minor", {});

    auto displays = repo.smartDisplays({ loop, shot, foley, category });
    REQUIRE(displays[loop].hasBpm);
    REQUIRE(displays[loop].key == "A minor");
    REQUIRE_FALSE(displays[shot].hasBpm);
    REQUIRE(displays[shot].bpmState == SmartState::NotApplicable);
    REQUIRE(displays[shot].key == "C minor"); // a tonal one-shot keeps its key
    REQUIRE(displays[foley].bpmState == SmartState::NotApplicable);
    REQUIRE(displays[foley].keyState == SmartState::NotApplicable);
    REQUIRE(displays[foley].key.isEmpty());
    REQUIRE(displays[category].bpmState == SmartState::NotApplicable);
    REQUIRE(displays[category].keyState == SmartState::NotApplicable);

    // The cached sort values agree with the cells: only the loop carries a tempo.
    LibraryFilter byBpm;
    byBpm.sort = LibrarySort::Bpm; byBpm.ascending = true;
    const auto page = repo.query(byBpm, 10, 0);
    REQUIRE(page.samples.size() == 4);
    REQUIRE(page.samples.front().id == loop);

    // A manual value is the person's own statement and stays effective.
    SmartOverride manualBpm; manualBpm.numericValue = 90;
    repo.setSmartOverride(shot, SmartField::Bpm, manualBpm);
    SmartOverride manualKey; manualKey.textValue = "D minor";
    repo.setSmartOverride(foley, SmartField::Key, manualKey);
    displays = repo.smartDisplays({ loop, shot, foley, category });
    REQUIRE(displays[shot].hasBpm);
    REQUIRE(displays[shot].bpm == Catch::Approx(90.0));
    REQUIRE(displays[foley].key == "D minor");
}

TEST_CASE("Cached sort values from older builds follow the applicability rule", "[smart][database][applicability]")
{
    auto file = juce::File::getSpecialLocation(juce::File::tempDirectory)
        .getNonexistentChildFile("sonicator-smart-applicability", ".sqlite");
    int64_t shot = 0, foley = 0;
    {
        Database db(file); SampleRepository repo(db); repo.createTables();
        auto add = [&repo](const juce::String& name)
        {
            SampleRecord r; r.filePath = "/lib/" + name; r.fileName = name; r.fileHash = "h-" + name;
            return repo.upsert(r);
        };
        shot = add("shot.wav");
        foley = add("foley.wav");
        auto legacy = [](const juce::String& type, const juce::String& structure)
        {
            SmartResult result;
            result.type = type; result.typeState = SmartState::Resolved;
            result.structure = structure; result.structureState = SmartState::Resolved;
            result.bpm = 128.0; result.hasBpm = true; result.bpmState = SmartState::Resolved;
            result.keyTonic = 0; result.keyMode = "minor"; result.keyState = SmartState::Resolved;
            result.pipelineState = SmartPipelineState::Complete;
            result.revision = 1;
            result.extractorVersion = smartExtractorsVersion;
            result.resolverVersion = smartResolverVersion;
            result.dspVersion = smartDspVersion;
            return result;
        };
        repo.setSmartResult(shot, legacy("kick", "one-shot"));
        repo.setSmartResult(foley, legacy("foley", "loop"));
        // setSmartResult writes the cached column the way the old build did.
        REQUIRE(rawScalar(file, ("SELECT eff_bpm IS NULL FROM samples WHERE id="
                                 + juce::String(shot) + ";").toRawUTF8()) == 0);
        REQUIRE(rawScalar(file, ("SELECT eff_key_tonic IS NULL FROM samples WHERE id="
                                 + juce::String(foley) + ";").toRawUTF8()) == 0);
        rawExec(file, "DELETE FROM smart_meta WHERE key='field_applicability_v1';");
    }
    {
        Database db(file); SampleRepository repo(db); repo.createTables();
        REQUIRE(rawScalar(file, ("SELECT eff_bpm IS NULL FROM samples WHERE id="
                                 + juce::String(shot) + ";").toRawUTF8()) == 1);
        REQUIRE(rawScalar(file, ("SELECT eff_key_tonic IS NULL FROM samples WHERE id="
                                 + juce::String(shot) + ";").toRawUTF8()) == 0);
        REQUIRE(rawScalar(file, ("SELECT eff_bpm IS NULL FROM samples WHERE id="
                                 + juce::String(foley) + ";").toRawUTF8()) == 1);
        REQUIRE(rawScalar(file, ("SELECT eff_key_tonic IS NULL FROM samples WHERE id="
                                 + juce::String(foley) + ";").toRawUTF8()) == 1);
        const auto display = repo.smartDisplays({ shot })[shot];
        REQUIRE_FALSE(display.hasBpm);
        REQUIRE(display.bpmState == SmartState::NotApplicable);
    }
    file.deleteFile();
}

TEST_CASE("SampleRepository custom types and ml feedback storage", "[smart][database]")
{
    auto file = juce::File::getSpecialLocation(juce::File::tempDirectory)
        .getNonexistentChildFile("sonicator-custom-types-test", ".sqlite");
    {
        Database db(file);
        SampleRepository repo(db);
        repo.createTables();

        CHECK(repo.customTypes().empty());
        CHECK(repo.addCustomType("Sub-Drop"));
        CHECK(repo.addCustomType("Glitch"));
        CHECK_FALSE(repo.addCustomType("sub-drop")); // duplicate case-insensitive
        auto types = repo.customTypes();
        CHECK(types.size() == 2);

        SampleRecord r;
        r.filePath = "/lib/sample101.wav";
        r.fileName = "sample101.wav";
        r.fileHash = "h101";
        const auto id = repo.upsert(r);

        std::vector<float> features(14, 0.5f);
        repo.recordFeedback(id, "Sub-Drop", {"bass", "heavy"}, features, SampleRepository::FeedbackOrigin::user);
        auto all = repo.allFeedback();
        REQUIRE(all.size() == 1);
        CHECK(all[0].sampleId == id);
        CHECK(all[0].targetType == "Sub-Drop");
        CHECK(all[0].tags.size() == 2);
        CHECK(all[0].features.size() == 14);

        repo.removeFeedback(id);
        CHECK(repo.allFeedback().empty());
    }
    file.deleteFile();
}

TEST_CASE("Smart writes recover from a schema change and a failed publication", "[smart][database][smart-write]")
{
    TestDirectory t;
    const auto file = t.dir.getChildFile("publish.sqlite");
    Database db(file);
    SampleRepository repo(db);
    repo.createTables();
    const auto add = [&](const juce::String& name)
    {
        SampleRecord r;
        r.fileName = name;
        r.filePath = t.dir.getChildFile(name).getFullPathName();
        r.fileHash = name;
        return repo.upsert(r);
    };
    SmartPublication job;
    job.sampleId = add("first.wav");
    job.candidates = {candidate(SmartField::Type, "filename", "kick", 0)};
    const auto first = repo.publishSmartAnalysis(job);
    REQUIRE(first.published);
    job.expectedRevision = first.revision;
    job.candidates = {candidate(SmartField::Type, "filename", "snare", 0)};
    rawExec(file, "CREATE TRIGGER reject_result BEFORE INSERT ON smart_results "
                  "BEGIN SELECT RAISE(ABORT,'test failure'); END;");
    REQUIRE_THROWS(repo.publishSmartAnalysis(job));
    CHECK(repo.smartRevision(job.sampleId) == first.revision);
    REQUIRE(repo.smartCandidates(job.sampleId).size() == 1);
    CHECK(repo.smartCandidates(job.sampleId).front().textValue == "kick");
    rawExec(file, "DROP TRIGGER reject_result;");
    const auto retry = repo.publishSmartAnalysis(job);
    REQUIRE(retry.published);
    CHECK(retry.revision == first.revision + 1);
    CHECK_FALSE(repo.publishSmartAnalysis(job).published);
    job.sampleId = add("second.wav");
    job.expectedRevision = 0;
    job.candidates.clear();
    REQUIRE(repo.publishSmartAnalysis(job).published);
    CHECK(repo.smartCandidates(job.sampleId).empty());
    CHECK(rawScalar(file, "SELECT count(*) FROM samples WHERE eff_type='snare'") == 1);
}

TEST_CASE("A rejected optional vector leaves metadata intact and a stale job cannot replace it",
          "[smart][database][smart-write]")
{
    TestDirectory t;
    const auto file = t.dir.getChildFile("vectors.sqlite");
    Database db(file);
    SampleRepository repo(db);
    repo.createTables();
    SampleRecord record;
    record.filePath = "/lib/vector.wav";
    record.fileName = "vector.wav";
    record.fileHash = "audio";
    SmartPublication job;
    job.sampleId = repo.upsert(record);
    job.sampleVector.emplace();
    auto& vector = *job.sampleVector;
    vector.sampleId = job.sampleId;
    vector.fileHash = record.fileHash;
    vector.values.assign(84, 0.25f);
    vector.featureVersion = 2;
    REQUIRE(repo.publishSmartAnalysis(job).published);
    const auto storedValue = [&]
    {
        const auto stored = repo.sampleVector(job.sampleId);
        REQUIRE(stored.has_value());
        REQUIRE(stored->values.size() == 84);
        return stored->values.front();
    };
    vector.values[0] = 0.75f;
    CHECK_FALSE(repo.publishSmartAnalysis(job).published);
    CHECK(storedValue() == 0.25f);
    rawExec(file, "CREATE TRIGGER reject_vector AFTER UPDATE ON sample_vectors "
                  "BEGIN SELECT RAISE(FAIL,'test vector failure'); END;");
    job.expectedRevision = repo.smartRevision(job.sampleId);
    REQUIRE(repo.publishSmartAnalysis(job).published);
    CHECK(repo.smartRevision(job.sampleId) == job.expectedRevision + 1);
    CHECK(storedValue() == 0.25f);
    rawExec(file, "DROP TRIGGER reject_vector;");
    job.expectedRevision = repo.smartRevision(job.sampleId);
    REQUIRE(repo.publishSmartAnalysis(job).published);
    CHECK(storedValue() == 0.75f);

    // A reindexed file can keep the same Smart revision but have a different hash.
    job.expectedRevision = repo.smartRevision(job.sampleId);
    vector.fileHash = "outdated";
    vector.values[0] = 0.125f;
    REQUIRE(repo.publishSmartAnalysis(job).published);
    const auto preserved = repo.sampleVector(job.sampleId);
    REQUIRE(preserved.has_value());
    CHECK(preserved->values.front() == 0.75f);
    vector.fileHash = record.fileHash;

    rawExec(file, "CREATE TRIGGER rollback_vector BEFORE UPDATE ON sample_vectors "
                  "BEGIN SELECT RAISE(ROLLBACK,'transaction failure'); END;");
    job.expectedRevision = repo.smartRevision(job.sampleId);
    vector.values[0] = 0.5f;
    REQUIRE_THROWS(repo.publishSmartAnalysis(job));
    CHECK(repo.smartRevision(job.sampleId) == job.expectedRevision);
    CHECK(storedValue() == 0.75f);
}
