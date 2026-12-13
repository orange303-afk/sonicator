#include <catch2/catch_test_macros.hpp>
#include "core/database/CatalogSchemaMigrator.h"
#include "core/database/CollectionRepository.h"
#include "core/database/Database.h"
#include "core/database/DuplicateRepository.h"
#include "core/database/MlFeedbackRepository.h"
#include "core/database/SampleRepository.h"
#include "core/database/SmartMetadataRepository.h"
#include "core/database/TagRepository.h"

using namespace sonicator;

namespace {
juce::File makeTempDb(const juce::String& name)
{
    auto dir = juce::File::getSpecialLocation(juce::File::tempDirectory)
                   .getChildFile("sonicator_domain_repo_tests");
    dir.createDirectory();
    auto file = dir.getChildFile(name + "_" + juce::Uuid().toDashedString() + ".db");
    file.deleteFile();
    return file;
}
} // namespace

TEST_CASE("Domain repositories operate on shared Database and match SampleRepository facade", "[database]")
{
    const auto dbFile = makeTempDb("shared");
    Database db(dbFile);
    SampleRepository facade(db);
    CatalogSchemaMigrator migrator(db);
    TagRepository tags(db);
    DuplicateRepository duplicates(db);
    SmartMetadataRepository smart(db);
    MlFeedbackRepository ml(db);
    CollectionRepository collections(db);

    migrator.createTables();
    REQUIRE(CatalogSchemaMigrator::isCatalog(dbFile));
    REQUIRE(migrator.schemaVersionOnDisk() == facade.schemaVersionOnDisk());

    SampleRecord a;
    a.filePath = dbFile.getSiblingFile("kick_1.wav").getFullPathName();
    a.fileName = "kick_1.wav";
    a.fileHash = "samehash";
    a.format = "WAV";
    a.fileSize = 2048;
    a.sampleRate = 44100.0;
    a.numChannels = 1;
    a.duration = 0.5;
    a.version = basicFeaturesVersion;

    SampleRecord b = a;
    b.filePath = dbFile.getSiblingFile("sub/kick_2.wav").getFullPathName();
    b.fileName = "kick_2.wav";

    const auto idA = facade.upsert(a);
    const auto idB = facade.upsert(b);

    SECTION("TagRepository CRUD, evidence, and ranking")
    {
        const auto tagId = tags.createTag("HardKick", 0xffff5500);
        REQUIRE(tagId > 0);
        const auto assigned = tags.assignTagBatch({ idA, idB }, tagId, {}, true);
        REQUIRE(assigned.added == 2);
        REQUIRE(facade.tagsForSample(idA).size() == 1);
        REQUIRE(tags.confirmedTagNames(idA) == juce::StringArray({ "HardKick" }));
        tags.recordTagEvidence(idA, tagId, false);
        REQUIRE(tags.suppressedTagIds(idA) == std::vector<int64_t>{ tagId });
        tags.recordTagUse(tagId, 10000);
        const auto ranked = tags.rankedTags(5, 10000);
        REQUIRE(! ranked.empty());
        REQUIRE(ranked.front().id == tagId);
    }

    SECTION("DuplicateRepository refresh and starred representative update via facade")
    {
        REQUIRE(duplicates.refreshDuplicates());
        const auto groups = duplicates.duplicateGroups();
        REQUIRE(groups.size() == 1);
        REQUIRE(groups.front().members.size() == 2);
        const auto repBefore = duplicates.duplicateInfo(idA);
        REQUIRE(repBefore.has_value());
        REQUIRE(repBefore->representativeId == idA);

        facade.setStarred({ idB }, true);
        const auto repAfter = duplicates.duplicateInfo(idA);
        REQUIRE(repAfter.has_value());
        REQUIRE(repAfter->representativeId == idB);
    }

    SECTION("SmartMetadataRepository publication, overrides, and UCS")
    {
        SmartPublication pub;
        pub.sampleId = idA;
        pub.expectedRevision = 0;
        SmartCandidate typeCand;
        typeCand.field = SmartField::Type;
        typeCand.source = "classifier";
        typeCand.status = CandidateStatus::Valid;
        typeCand.textValue = "Kick";
        pub.candidates.push_back(typeCand);

        const auto pubOut = smart.publishSmartAnalysis(pub);
        REQUIRE(pubOut.published);
        REQUIRE(facade.smartResult(idA)->type == "Kick");

        SmartOverride ov;
        ov.textValue = "Synthwave";
        smart.setSmartOverride(idA, SmartField::Genre, ov);
        REQUIRE(facade.smartDisplays({ idA }).at(idA).genre == "Synthwave");

        const auto ucsOut = smart.setUcsCategory({ idA }, "KICKDrum",
                                                 SmartMetadataRepository::UcsSource::manual);
        REQUIRE(ucsOut.changed == 1);
        REQUIRE(facade.ucsCategory(idA) == "KICKDrum");
    }

    SECTION("MlFeedbackRepository vectors, feedback, and watermark")
    {
        MlFeedbackRepository::SampleVector vec;
        vec.sampleId = idA;
        vec.fileHash = a.fileHash;
        vec.featureVersion = 2;
        vec.inBandShare = 0.85f;
        vec.values = std::vector<float>(84, 0.25f);
        ml.storeSampleVector(vec);

        REQUIRE(ml.sampleVector(idA).has_value());
        REQUIRE(facade.searchableSampleVectors(2).size() == 1);
        REQUIRE(ml.sampleIdsMissingVector(2).size() == 1);

        ml.recordFeedback(idA, "Kick", { "Kick" }, { 1.0f, 2.0f },
                          MlFeedbackRepository::FeedbackOrigin::user);
        REQUIRE(facade.hasUserFeedback(idA));
        ml.setContributionWatermark(42);
        REQUIRE(facade.contributionWatermark() == 42);
    }

    SECTION("CollectionRepository CRUD")
    {
        const auto colId = collections.createSavedCollection("Fav Kicks", "{\"text\":\"kick\"}");
        REQUIRE(colId > 0);
        REQUIRE(collections.renameSavedCollection(colId, "Top Kicks"));
        REQUIRE(facade.smartCollections().size() == 1);
        REQUIRE(facade.smartCollections().front().name == "Top Kicks");
        REQUIRE(collections.deleteSavedCollection(colId));
        REQUIRE(facade.smartCollections().empty());
    }

    dbFile.deleteFile();
}
