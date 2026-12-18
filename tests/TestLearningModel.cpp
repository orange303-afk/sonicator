#include "TestHelpers.h"
#include "core/database/Database.h"
#include "core/database/SampleRepository.h"
#include "core/ml/AdaptiveClassifier.h"
#include "core/ml/LearningModel.h"
#include <catch2/catch_test_macros.hpp>

using namespace sonicator;

namespace {

juce::String learningJson(const juce::String& tagLabels, const juce::String& tagW,
                          const juce::String& local)
{
    return juce::String(R"({
      "schema": "learning_model.v1", "featureSchema": 2,
      "generatedAt": "2026-11-28T00:00:00.000Z", "tier": "internal",
      "featureIndices": [0, 1], "mu": [0.0, 0.0], "sd": [1.0, 1.0],
      "tagModel": {
        "labels": )") + tagLabels + R"(,
        "W": )" + tagW + R"(,
        "b": [0.0], "temperature": 1.0,
        "similarityMap": [[0.0, 0.0], [1.0, 1.0]]
      },
      "local": )" + local + R"(
    })";
}

const juce::String localRules = R"({
  "typeMap": [[0.0, 0.0], [1.0, 1.0]],
  "tagMap": [[0.0, 0.0], [1.0, 1.0]],
  "minimumGroups": 2, "minimumExamples": 2,
  "strongGlobal": 0.8, "overrideFloor": 0.8, "strongOverrideFloor": 0.9,
  "tagAcceptThreshold": 0.6
})";

const juce::String typeModel = R"({
  "schema": "model.v1", "featureSchema": 2, "generatedAt": "2026-11-28T00:00:00.000Z",
  "featureIndices": [0, 1], "mu": [0.0, 0.0], "sd": [1.0, 1.0],
  "model": { "kind": "M2", "labels": ["kick", "hat"], "W": [[0.1, 0.0], [0.0, 0.1]],
             "b": [0.0, 0.0], "temperature": 1.0 },
  "similarityMap": [[0.0, 0.0], [1.0, 1.0]],
  "groups": { "kick": "percussion", "hat": "percussion" }, "datasets": []
})";

std::vector<float> unitVector(float x, float y)
{
    std::vector<float> v(84, 0.0f);
    v[0] = x;
    v[1] = y;
    return v;
}

} // namespace

TEST_CASE("LearningModel validates the artifact and maps tag evidence", "[ml][learning]")
{
    LearningModel model;
    juce::String error;
    const auto json = learningJson(R"(["Bass"])", R"([[2.0, 0.0]])", localRules);
    REQUIRE(model.load(json, error));
    CHECK(model.loaded());
    CHECK(model.hasTagModel());
    CHECK(model.hasLocalCalibration());
    CHECK(model.tier() == "internal");
    CHECK(model.minimumGroups() == 2);

    std::vector<float> features(84, 0.0f);
    features[0] = 1.0f;
    const auto tags = model.predictTags(features);
    REQUIRE(tags.size() == 1);
    CHECK(tags[0].label == "Bass");
    CHECK(tags[0].score > 0.8f);

    CHECK(model.localTypePrecision(1.0f) > 0.99f);
    CHECK(model.localTypePrecision(0.0f) < 0.01f);

    std::vector<float> standardised;
    REQUIRE(model.standardise(features, standardised));
    CHECK(standardised.size() == 2);
}

TEST_CASE("LearningModel refuses a malformed document as a whole", "[ml][learning]")
{
    LearningModel model;
    juce::String error;
    REQUIRE(model.load(learningJson(R"(["Bass"])", R"([[2.0, 0.0]])", localRules), error));
    const auto before = model.tagLabelCount();

    CHECK_FALSE(model.load(R"({"schema": "model.v1"})", error));
    CHECK(error.isNotEmpty());
    // A failed load leaves the previous document in place.
    CHECK(model.loaded());
    CHECK(model.tagLabelCount() == before);

    const auto badMap = learningJson(R"(["Bass"])", R"([[2.0, 0.0]])",
        R"({"typeMap": [[0.9, 0.9], [0.1, 0.1]], "tagMap": []})");
    CHECK_FALSE(model.load(badMap, error));
    CHECK(model.loaded());
}

TEST_CASE("A supported calibrated local label may override the shared type", "[ml][adaptive][learning]")
{
    AdaptiveClassifier classifier;
    REQUIRE(classifier.loadGlobalModel(typeModel));
    REQUIRE(classifier.loadLearningModel(learningJson(R"([])", R"([])", localRules)));

    const auto query = unitVector(1.0f, 0.0f);
    const auto nearOne = unitVector(0.99f, 0.01f);
    const auto nearTwo = unitVector(0.98f, 0.02f);
    std::vector<float> v1(14, 0.5f);
    classifier.updatePrototype(1, "Snare", { "Snare" }, v1, nearOne, true, { "Snare" }, "hash-a");
    classifier.updatePrototype(2, "Snare", { "Snare" }, v1, nearTwo, true, { "Snare" }, "hash-b");

    const auto preds = classifier.predictTypeV2(query, 2);
    REQUIRE_FALSE(preds.empty());
    CHECK(preds[0].label == "Snare");
    CHECK(preds[0].source == "user_adaptive");
    CHECK(preds[0].score >= 0.8f);
}

TEST_CASE("A single audio group cannot override the shared type", "[ml][adaptive][learning]")
{
    AdaptiveClassifier classifier;
    REQUIRE(classifier.loadGlobalModel(typeModel));
    REQUIRE(classifier.loadLearningModel(learningJson(R"([])", R"([])", localRules)));

    const auto query = unitVector(1.0f, 0.0f);
    const auto nearOne = unitVector(0.99f, 0.01f);
    std::vector<float> v1(14, 0.5f);
    // Two copies of the same audio are one group, not two opinions.
    classifier.updatePrototype(1, "Snare", { "Snare" }, v1, nearOne, true, { "Snare" }, "hash-a");
    classifier.updatePrototype(2, "Snare", { "Snare" }, v1, nearOne, true, { "Snare" }, "hash-a");

    const auto preds = classifier.predictTypeV2(query, 1);
    REQUIRE_FALSE(preds.empty());
    CHECK(preds[0].label == "kick");
    CHECK(preds[0].source == "global_model");
}

TEST_CASE("Shared and local tag evidence publish only calibrated suggestions", "[ml][adaptive][learning]")
{
    AdaptiveClassifier classifier;
    const auto json = learningJson(R"(["Bass"])", R"([[2.0, 0.0]])", localRules);
    REQUIRE(classifier.loadLearningModel(json));

    std::vector<float> query(84, 0.0f);
    query[0] = 1.0f;
    const auto shared = classifier.predictTagsV2(query, 3);
    REQUIRE_FALSE(shared.empty());
    CHECK(shared[0].label == "Bass");
    CHECK(shared[0].source == "shared_tag");

    std::vector<float> v1(14, 0.5f);
    const auto near = unitVector(0.99f, 0.01f);
    classifier.updatePrototype(11, {}, { "Kick" }, v1, near, false, { "Kick" }, "hash-k1");
    classifier.updatePrototype(12, {}, { "Kick" }, v1, unitVector(0.98f, 0.02f), false, { "Kick" }, "hash-k2");
    const auto both = classifier.predictTagsV2(query, 3);
    REQUIRE(both.size() >= 2);
    bool foundLocal = false;
    for (const auto& prediction : both)
        if (prediction.label == "Kick" && prediction.source == "local_tag") foundLocal = true;
    CHECK(foundLocal);
}

TEST_CASE("predictTagsV2 excludes exact self-match prototypes", "[ml][adaptive][learning]")
{
    AdaptiveClassifier classifier;
    REQUIRE(classifier.loadLearningModel(learningJson(R"([])", R"([])", localRules)));

    std::vector<float> v1(14, 0.5f);
    const auto exact = unitVector(1.0f, 0.0f);
    classifier.updatePrototype(21, {}, { "Warm" }, v1, exact, false, { "Warm" }, "hash-w1");
    classifier.updatePrototype(22, {}, { "Warm" }, v1, exact, false, { "Warm" }, "hash-w2");

    CHECK(classifier.predictTagsV2(exact, 3).empty());

    const auto distinct = classifier.predictTagsV2(unitVector(0.99f, 0.01f), 3);
    REQUIRE_FALSE(distinct.empty());
    CHECK(distinct[0].label == "Warm");
    CHECK(distinct[0].source == "local_tag");
}

TEST_CASE("The shipped learning artifact loads next to the type model", "[ml][learning]")
{
    const juce::File resources(SONICATOR_RESOURCE_DIR);
    const auto learningFile = resources.getChildFile("learning_model.json");
    REQUIRE(learningFile.existsAsFile());
    LearningModel model;
    juce::String error;
    REQUIRE(model.load(learningFile.loadFileAsString(), error));
    CHECK(model.loaded());
    CHECK(model.hasLocalCalibration());
    CHECK(model.hasTagModel());
    CHECK(model.generatedAt().isNotEmpty());
    CHECK(model.minimumGroups() >= 2);
    CHECK(model.minimumExamples() >= 3);

    AdaptiveClassifier classifier;
    const auto typeFile = resources.getChildFile("global_model.json");
    REQUIRE(typeFile.existsAsFile());
    REQUIRE(classifier.loadGlobalModel(typeFile.loadFileAsString()));
    REQUIRE(classifier.loadLearningModel(learningFile.loadFileAsString()));
    CHECK(classifier.hasSharedTagModel());
    CHECK(classifier.sharedTagLabelCount() == model.tagLabelCount());
    CHECK(classifier.learningTier() == model.tier());
}

TEST_CASE("Tag evidence is withdrawn and suppressed without resurrecting a name", "[contribute][database][learning]")
{
    TestDirectory t;
    Database db(t.dir.getChildFile("evidence.sqlite"));
    SampleRepository repo(db);
    repo.createTables();

    SampleRecord sample;
    sample.filePath = "/library/evidence.wav";
    sample.fileName = "evidence.wav";
    sample.fileHash = "hash-evidence";
    const auto id = repo.upsert(sample);
    const auto tag = repo.createTag("Warm", 0xff00ff00);
    const std::vector<float> features(14, 0.4f);
    repo.recordFeedback(id, {}, {}, features, SampleRepository::FeedbackOrigin::user);

    repo.recordTagEvidence(id, tag, true);
    CHECK(repo.confirmedTagNames(id).contains("Warm"));
    CHECK(repo.suppressedTagIds(id).empty());
    CHECK(repo.tagsForSample(id).size() == 1);
    CHECK(repo.contributionRecords(0, 10)[0].tags.contains("Warm"));

    repo.recordTagEvidence(id, tag, false);
    CHECK(repo.confirmedTagNames(id).isEmpty());
    CHECK(repo.tagsForSample(id).empty());
    REQUIRE(repo.suppressedTagIds(id).size() == 1);
    CHECK(repo.suppressedTagIds(id)[0] == tag);
    CHECK(repo.contributionRecords(0, 10)[0].tags.isEmpty());

    // Assigning the tag again clears the suppression.
    repo.recordTagEvidence(id, tag, true);
    CHECK(repo.suppressedTagIds(id).empty());
    CHECK(repo.confirmedTagNames(id).contains("Warm"));

    // A bulk reset withdraws every tag and leaves a suppression behind.
    repo.clearTagsBatch({ id }, {});
    CHECK(repo.confirmedTagNames(id).isEmpty());
    CHECK(repo.tagsForSample(id).empty());
    CHECK(repo.suppressedTagIds(id).size() == 1);
}

TEST_CASE("Inherited catalog tags are not learning evidence", "[contribute][database][learning]")
{
    TestDirectory t;
    Database db(t.dir.getChildFile("inherited.sqlite"));
    SampleRepository repo(db);
    repo.createTables();

    SampleRecord sample;
    sample.filePath = "/library/copy.wav";
    sample.fileName = "copy.wav";
    sample.fileHash = "hash-copy";
    const auto id = repo.upsert(sample);
    const auto tag = repo.createTag("Kick", 0xff00ff00);
    repo.setSampleTag(id, tag, true); // a catalog copy inherits the link, not a confirmation
    CHECK(repo.tagsForSample(id).size() == 1);
    CHECK(repo.confirmedTagNames(id).isEmpty());
}
