#include <catch2/catch_test_macros.hpp>
#include "core/database/CatalogDbInternal.h"
#include "core/tagging/AutoTagService.h"
#include "core/smart/AcousticClassifierService.h"
#include "TestHelpers.h"
using namespace sonicator;
namespace {
struct AutoFixture
{
    TestDirectory t;
    std::unique_ptr<Database> db;
    std::unique_ptr<SampleRepository> repo;
    AutoFixture()
    {
        db = std::make_unique<Database>(t.dir.getChildFile("autotag.sqlite"));
        repo = std::make_unique<SampleRepository>(*db);
        repo->createTables();
        // The shared classifier is process-wide; another test may have loaded the shipped model and
        // the learning artifact. This fixture tests the rule path, so it starts from no prototypes.
        AcousticClassifierService::getSharedAdaptiveClassifier().clear();
    }
    int64_t add(const juce::String& relative, int samples = 4410)
    {
        const auto file = t.wave("lib/" + relative, 440.0, 1, samples);
        SampleRecord r;
        r.filePath = file.getFullPathName(); r.fileName = file.getFileName();
        r.fileHash = "hash-" + relative; r.fileSize = file.getSize();
        r.dateModified = file.getLastModificationTime().toMilliseconds();
        return repo->upsert(r);
    }
    int64_t tag(const juce::String& name)
    {
        for (const auto& t : repo->tags()) if (t.name.equalsIgnoreCase(name)) return t.id;
        return 0;
    }
    int tagged(int64_t sampleId, int64_t tagId)
    {
        for (const auto& t : repo->tagsForSample(sampleId)) if (t.id == tagId) return 1;
        return 0;
    }
};
}
TEST_CASE("AutoTag preparation proposes explained instruments and writes nothing", "[autotag][service]")
{
    AutoFixture f;
    const auto kick = f.add("Drums/kick 120.wav");
    const auto snare = f.add("Drums/snare.wav");
    const auto ambiguous = f.add("Drums/kick snare.wav");
    const auto folderOnly = f.add("Kicks/sample.wav");
    const auto bassDrum = f.add("Drums/bass drum.wav");
    const auto fx = f.add("Drums/noise.wav");
    AutoTagService service(*f.repo);
    REQUIRE(service.startSelected({ kick, snare, ambiguous, folderOnly, bassDrum, fx }));
    REQUIRE(service.waitUntilFinished(20000));
    AutoTagResult result;
    REQUIRE(service.takeResult(result));
    REQUIRE(result.checked == 6);
    REQUIRE(result.proposals.size() == 4);
    REQUIRE(result.errors == 0);
    REQUIRE(result.noEvidence == 0);
    REQUIRE_FALSE(service.progress().cancelled);
    int kickProposals = 0, snareProposals = 0, fxProposals = 0, ambiguousSkipped = 0, folderSkipped = 0;
    for (const auto& proposal : result.proposals)
    {
        if (proposal.canonicalType == "Kick") ++kickProposals;
        if (proposal.canonicalType == "Snare") ++snareProposals;
        if (proposal.canonicalType == "FX") ++fxProposals;
        REQUIRE_FALSE(proposal.reason.isEmpty());
        REQUIRE((proposal.sampleId == kick || proposal.sampleId == snare
                 || proposal.sampleId == bassDrum || proposal.sampleId == fx));
    }
    for (const auto& skipped : result.skipped)
    {
        if (skipped.code == "ambiguous-types") ++ambiguousSkipped;
        if (skipped.code == "folder-only") ++folderSkipped;
    }
    REQUIRE(kickProposals == 2); // kick and bass drum both become Kick
    REQUIRE(snareProposals == 1);
    REQUIRE(fxProposals == 1);
    REQUIRE(ambiguousSkipped == 1);
    REQUIRE(folderSkipped == 1);
    for (auto id : { kick, snare, ambiguous, folderOnly, bassDrum, fx })
        REQUIRE(f.repo->tagsForSample(id).empty());
}
TEST_CASE("AutoTag folder preparation is recursive and excludes siblings", "[autotag][service][folders]")
{
    AutoFixture f;
    f.add("Drums/kick.wav");
    f.add("Drums/deep/snare.wav");
    f.add("DrumsExtra/kick.wav");
    AutoTagService service(*f.repo);
    REQUIRE(service.startFolder(f.t.dir.getChildFile("lib/Drums").getFullPathName()));
    REQUIRE(service.waitUntilFinished(20000));
    AutoTagResult result;
    REQUIRE(service.takeResult(result));
    REQUIRE(result.checked == 2);
    REQUIRE(result.proposals.size() == 2);
    for (const auto& proposal : result.proposals)
        REQUIRE(juce::File(proposal.filePath).isAChildOf(f.t.dir.getChildFile("lib/Drums")));
}
TEST_CASE("AutoTag marks already assigned tags without counting them as new", "[autotag][service]")
{
    AutoFixture f;
    const auto kick = f.add("Drums/kick.wav");
    const auto snare = f.add("Drums/snare.wav");
    const auto kickTag = f.tag("Kick");
    REQUIRE(kickTag > 0);
    REQUIRE(f.repo->assignTag({ kick }, kickTag) == 1);
    AutoTagService service(*f.repo);
    REQUIRE(service.startSelected({ kick, snare }));
    REQUIRE(service.waitUntilFinished(20000));
    AutoTagResult result;
    REQUIRE(service.takeResult(result));
    REQUIRE(result.proposals.size() == 2);
    REQUIRE(result.alreadyAssigned == 1);
    REQUIRE(result.newAssignments == 1);
}
TEST_CASE("AutoTag apply is idempotent and can be cancelled between batches", "[autotag][apply]")
{
    AutoFixture f;
    for (int i = 0; i < 6; ++i) f.add("Drums/kick " + juce::String(i) + ".wav");
    AutoTagService prepareService(*f.repo);
    REQUIRE(prepareService.startFolder(f.t.dir.getChildFile("lib/Drums").getFullPathName()));
    REQUIRE(prepareService.waitUntilFinished(20000));
    AutoTagResult prepared;
    REQUIRE(prepareService.takeResult(prepared));
    REQUIRE(prepared.proposals.size() == 6);
    const auto proposals = prepared.proposals;
    AutoTagService applyService(*f.repo);
    REQUIRE(applyService.startApply(proposals));
    REQUIRE(applyService.waitUntilFinished(20000));
    const auto first = applyService.applyResult();
    REQUIRE(first.applied == 6);
    REQUIRE(first.rejected == 0);
    for (const auto& proposal : proposals)
        REQUIRE(f.tagged(proposal.sampleId, proposal.tagId) == 1);
    REQUIRE(applyService.startApply(proposals));
    REQUIRE(applyService.waitUntilFinished(20000));
    REQUIRE(applyService.applyResult().applied == 0);

    // A fresh scope cancelled after two single-item batches leaves exactly two assignments.
    AutoFixture g;
    for (int i = 0; i < 6; ++i) g.add("Drums/snare " + juce::String(i) + ".wav");
    AutoTagService prep(*g.repo);
    REQUIRE(prep.startFolder(g.t.dir.getChildFile("lib/Drums").getFullPathName()));
    REQUIRE(prep.waitUntilFinished(20000));
    AutoTagResult result;
    REQUIRE(prep.takeResult(result));
    REQUIRE(result.proposals.size() == 6);
    AutoTagService apply(*g.repo, 1);
    apply.onApplyBatch = [&apply](const AutoTagProgress& p) { if (p.applied >= 2) apply.cancel(); };
    REQUIRE(apply.startApply(result.proposals));
    REQUIRE(apply.waitUntilFinished(20000));
    const auto cancelled = apply.applyResult();
    REQUIRE(cancelled.cancelled);
    REQUIRE(cancelled.applied >= 2);
    REQUIRE(cancelled.applied < 6);
    int tagged = 0;
    for (const auto& proposal : result.proposals) tagged += g.tagged(proposal.sampleId, proposal.tagId);
    REQUIRE(tagged == cancelled.applied);
}
TEST_CASE("AutoTag revalidates changed files and deleted tags before applying", "[autotag][apply]")
{
    {
        AutoFixture f;
        const auto kick = f.add("Drums/kick.wav");
        AutoTagService service(*f.repo);
        REQUIRE(service.startSelected({ kick }));
        REQUIRE(service.waitUntilFinished(20000));
        AutoTagResult result;
        REQUIRE(service.takeResult(result));
        REQUIRE(result.proposals.size() == 1);
        // Rewrite with a different size after preparation.
        f.t.wave("lib/Drums/kick.wav", 220.0, 1, 22050);
        REQUIRE(service.startApply(result.proposals));
        REQUIRE(service.waitUntilFinished(20000));
        REQUIRE(service.applyResult().rejected == 1);
        REQUIRE(service.applyResult().applied == 0);
        REQUIRE(f.repo->tagsForSample(kick).empty());
        REQUIRE(f.repo->confirmedTagNames(kick).isEmpty());
        REQUIRE_FALSE(f.repo->feedbackFor(kick).has_value());
    }
    {
        AutoFixture f;
        const auto kick = f.add("Drums/kick.wav");
        AutoTagService service(*f.repo);
        REQUIRE(service.startSelected({ kick }));
        REQUIRE(service.waitUntilFinished(20000));
        AutoTagResult result;
        REQUIRE(service.takeResult(result));
        REQUIRE(result.proposals.size() == 1);
        f.repo->deleteTag(result.proposals.front().tagId);
        REQUIRE(service.startApply(result.proposals));
        REQUIRE(service.waitUntilFinished(20000));
        REQUIRE(service.applyResult().rejected == 1);
        REQUIRE(service.applyResult().applied == 0);
    }
}
TEST_CASE("Cancelling AutoTag preparation writes no tags", "[autotag][cancel]")
{
    AutoFixture f;
    std::vector<int64_t> ids;
    for (int i = 0; i < 6; ++i) ids.push_back(f.add("Drums/kick " + juce::String(i) + ".wav"));
    AutoTagService service(*f.repo);
    service.onSample = [&service](const AutoTagProgress& p) { if (p.processed >= 2) service.cancel(); };
    REQUIRE(service.startSelected(ids));
    REQUIRE(service.waitUntilFinished(20000));
    REQUIRE(service.progress().cancelled);
    AutoTagResult result;
    REQUIRE(service.takeResult(result));
    REQUIRE(result.proposals.size() < ids.size());
    for (auto id : ids) REQUIRE(f.repo->tagsForSample(id).empty());
}
TEST_CASE("Empty folder AutoTag preparation produces no proposals and writes nothing", "[autotag][empty]")
{
    AutoFixture f;
    AutoTagService service(*f.repo);
    REQUIRE(service.startFolder(f.t.dir.getChildFile("empty").getFullPathName()));
    REQUIRE(service.waitUntilFinished(15000));
    AutoTagResult result;
    REQUIRE(service.takeResult(result));
    REQUIRE(result.checked == 0);
    REQUIRE(result.proposals.empty());
    REQUIRE(f.repo->tags().size() == 27);
}
TEST_CASE("AutoTag writes Crash rather than Percussion for a crash file", "[autotag][service][instruments]")
{
    AutoFixture f;
    const auto crash = f.add("Drums/crash_01.wav");
    const auto crashTag = f.tag("Crash");
    const auto percussionTag = f.tag("Percussion");
    REQUIRE(crashTag > 0);
    REQUIRE(percussionTag > 0);
    AutoTagService service(*f.repo);
    REQUIRE(service.startSelected({ crash }));
    REQUIRE(service.waitUntilFinished(20000));
    AutoTagResult result;
    REQUIRE(service.takeResult(result));
    REQUIRE(result.proposals.size() == 1);
    REQUIRE(result.proposals.front().canonicalType == "Crash");
    REQUIRE(result.proposals.front().tagId == crashTag);
    REQUIRE(service.startApply(result.proposals));
    REQUIRE(service.waitUntilFinished(20000));
    REQUIRE(service.applyResult().applied == 1);
    REQUIRE(f.tagged(crash, crashTag) == 1);
    REQUIRE(f.tagged(crash, percussionTag) == 0);
}

TEST_CASE("AutoTag proposes learned prototype tag when adaptive classifier matches", "[autotag][service][adaptive]")
{
    AutoFixture f;
    const auto unnamed = f.add("Samples/unnamed_sound.wav");
    const auto padTag = f.tag("Pad");
    REQUIRE(padTag > 0);

    // Register prototype with "Pad" tag
    std::vector<float> features(14, 0.5f);
    AcousticClassifierService::getSharedAdaptiveClassifier().clear();
    AcousticClassifierService::getSharedAdaptiveClassifier().updatePrototype(999, "Pad", { "Pad" }, features);

    // Give unnamed sample similar prototype features via feedback recording
    f.repo->recordFeedback(unnamed, "Pad", { "Pad" }, features, SampleRepository::FeedbackOrigin::user);

    AutoTagService service(*f.repo);
    REQUIRE(service.startSelected({ unnamed }));
    REQUIRE(service.waitUntilFinished(20000));
    AutoTagResult result;
    REQUIRE(service.takeResult(result));
    REQUIRE(result.proposals.size() == 1);
    CHECK(result.proposals.front().canonicalType == "Pad");
    CHECK(result.proposals.front().tagId == padTag);

    AcousticClassifierService::getSharedAdaptiveClassifier().clear();
}
TEST_CASE("Sound Design proposes the category tag instead of an instrument tag", "[autotag][ucs]")
{
    AutoFixture f;
    const auto footsteps = f.add("Footsteps/Concrete/walk_03.wav");
    const auto impact = f.add("Impacts/Impact - Deep Down.wav");
    const auto drum = f.add("Drums/kick 120.wav");
    AutoTagService service(*f.repo);
    service.setCategoryTagging(true);
    REQUIRE(service.startSelected({ footsteps, impact, drum }));
    REQUIRE(service.waitUntilFinished(20000));
    AutoTagResult result;
    REQUIRE(service.takeResult(result));

    int footstepRow = 0, designedRow = 0, kickRow = 0;
    for (const auto& proposal : result.proposals)
    {
        if (proposal.sampleId == footsteps)
        {
            REQUIRE(proposal.canonicalType == "Footsteps");
            REQUIRE(proposal.rule == AutoTagRule::Category);
            REQUIRE(proposal.tagId == 0); // no such tag yet: applying creates it
            ++footstepRow;
        }
        if (proposal.sampleId == impact)
        {
            REQUIRE(proposal.canonicalType == "Designed");
            REQUIRE(proposal.rule == AutoTagRule::Category);
            ++designedRow;
        }
        if (proposal.sampleId == drum)
        {
            // A file with no category keeps the instrument rule, so music is not relabelled.
            REQUIRE(proposal.canonicalType == "Kick");
            ++kickRow;
        }
    }
    REQUIRE(footstepRow == 1);
    REQUIRE(designedRow == 1);
    REQUIRE(kickRow == 1);

    REQUIRE(service.startApply(result.proposals));
    REQUIRE(service.waitUntilFinished(20000));
    const auto outcome = service.applyResult();
    REQUIRE(outcome.errors == 0);
    const auto footingTag = f.tag("Footsteps");
    const auto designedTag = f.tag("Designed");
    REQUIRE(footingTag > 0);
    REQUIRE(designedTag > 0);
    REQUIRE(f.tagged(footsteps, footingTag) == 1);
    REQUIRE(f.tagged(impact, designedTag) == 1);
    // The instrument tag the category replaced is not assigned to the sound-design rows.
    const auto leadTag = f.tag("Lead");
    REQUIRE(leadTag > 0); // a built-in tag, seeded with the catalog
    REQUIRE(f.tagged(footsteps, leadTag) == 0);
    REQUIRE(f.tagged(impact, leadTag) == 0);
}

TEST_CASE("AutoTag proposes multi-choice global model tags, creates missing tags, and learns suppressions", "[autotag][service][ml]")
{
    const juce::String twoClassGlobalModel = R"({
      "schema": "model.v1",
      "featureSchema": 2,
      "generatedAt": "2026-12-01T00:00:00.000Z",
      "featureIndices": [0, 1],
      "mu": [0.0, 0.0],
      "sd": [1.0, 1.0],
      "model": {
        "kind": "M2",
        "labels": ["brass", "kick"],
        "W": [[2.0, 0.0], [1.4, 0.0]],
        "b": [0.0, 0.0],
        "temperature": 1.0
      },
      "similarityMap": [[0.0, 0.0], [0.5, 0.72], [1.0, 0.96]],
      "groups": { "brass": "melodic", "kick": "percussion" },
      "datasets": []
    })";

    AutoFixture f;
    // File inside a Genre folder with no instrument token in filename -> gets Genre + model suggestions.
    const auto id = f.add("House/mystery_01.wav");
    std::vector<float> cachedV2(84, 0.0f);
    cachedV2[0] = 1.0f;
    MlFeedbackRepository::SampleVector sv;
    sv.sampleId = id;
    sv.fileHash = "hash-House/mystery_01.wav";
    sv.featureVersion = 2;
    sv.inBandShare = 1.0f;
    sv.values = cachedV2;
    f.repo->storeSampleVector(sv);

    auto& adaptive = AcousticClassifierService::getSharedAdaptiveClassifier();
    adaptive.clear();
    REQUIRE(adaptive.loadGlobalModel(twoClassGlobalModel));

    AutoTagService service(*f.repo);
    REQUIRE(service.startSelected({ id }));
    REQUIRE(service.waitUntilFinished(20000));
    AutoTagResult prepared;
    REQUIRE(service.takeResult(prepared));

    const AutoTagProposal* houseProp = nullptr;
    const AutoTagProposal* brassProp = nullptr;
    const AutoTagProposal* kickProp = nullptr;
    for (const auto& p : prepared.proposals)
    {
        if (p.canonicalType == "House") houseProp = &p;
        if (p.canonicalType == "Brass") brassProp = &p;
        if (p.canonicalType == "Kick") kickProp = &p;
    }
    REQUIRE(houseProp != nullptr);
    REQUIRE(brassProp != nullptr);
    REQUIRE(kickProp != nullptr);
    CHECK(brassProp->suggestedByModel);
    CHECK(kickProp->suggestedByModel);
    CHECK(brassProp->included);
    CHECK_FALSE(kickProp->included); // runner-up stays unselected multi-choice alternative
    CHECK(brassProp->tagId == 0);    // Brass is not in default 27 tags -> created on apply

    // User rejects Kick and accepts Brass (+ House).
    REQUIRE(service.startApply({ *brassProp }, { *kickProp }));
    REQUIRE(service.waitUntilFinished(20000));
    const auto applyRes = service.applyResult();
    REQUIRE(applyRes.applied == 1);
    const auto brassTagId = f.tag("Brass");
    const auto kickTagId = f.tag("Kick");
    REQUIRE(brassTagId > 0);
    CHECK(f.tagged(id, brassTagId) == 1);
    CHECK(f.tagged(id, kickTagId) == 0);

    // Suppression prevents re-proposing Kick on the next AutoTag run.
    const auto suppressed = f.repo->suppressedTagIds(id);
    REQUIRE(std::find(suppressed.begin(), suppressed.end(), kickTagId) != suppressed.end());

    AutoTagService second(*f.repo);
    REQUIRE(second.startSelected({ id }));
    REQUIRE(second.waitUntilFinished(20000));
    AutoTagResult rePrepared;
    REQUIRE(second.takeResult(rePrepared));
    bool kickReProposed = false;
    for (const auto& p : rePrepared.proposals)
        if (p.canonicalType == "Kick") kickReProposed = true;
    CHECK_FALSE(kickReProposed);

    // Schema-2 feedback vector was preserved (not downgraded to schema 1).
    const auto fb = f.repo->feedbackFor(id);
    REQUIRE(fb.has_value());
    CHECK(fb->featureSchema == 2);
    CHECK(fb->featuresV2.size() == 84);

    adaptive.clear();
}

TEST_CASE("AutoTag learns from user tag choices and ranks learned choice above wrong global guess",
          "[autotag][service][ml][learning]")
{
    const juce::String twoClassGlobalModel = R"({
      "schema": "model.v1",
      "featureSchema": 2,
      "generatedAt": "2026-12-01T00:00:00.000Z",
      "featureIndices": [0, 1],
      "mu": [0.0, 0.0],
      "sd": [1.0, 1.0],
      "model": {
        "kind": "M2",
        "labels": ["kick", "bass"],
        "W": [[2.0, 0.0], [1.4, 0.0]],
        "b": [0.0, 0.0],
        "temperature": 1.0
      },
      "similarityMap": [[0.0, 0.0], [0.5, 0.72], [1.0, 0.96]],
      "groups": { "kick": "percussion", "bass": "bass" },
      "datasets": []
    })";

    const juce::String learningModel = R"({
      "schema": "learning_model.v1",
      "featureSchema": 2,
      "generatedAt": "2026-12-01T00:00:00.000Z",
      "tier": "internal",
      "featureIndices": [0, 1],
      "mu": [0.0, 0.0],
      "sd": [1.0, 1.0],
      "tagModel": {
        "labels": [],
        "W": [],
        "b": [],
        "temperature": 1.0,
        "similarityMap": [[0.0, 0.0], [1.0, 1.0]]
      },
      "local": {
        "typeMap": [[0.0, 0.0], [1.0, 1.0]],
        "tagMap": [[0.0, 0.0], [1.0, 1.0]],
        "minimumGroups": 2,
        "minimumExamples": 3,
        "strongGlobal": 0.8,
        "overrideFloor": 0.8,
        "strongOverrideFloor": 0.9,
        "tagAcceptThreshold": 0.5
      }
    })";

    AutoFixture f;
    auto addWithV2 = [&](const juce::String& rel, float x, float y)
    {
        const auto id = f.add(rel);
        std::vector<float> v(84, 0.0f);
        v[0] = x;
        v[1] = y;
        MlFeedbackRepository::SampleVector sv;
        sv.sampleId = id;
        sv.fileHash = "hash-" + rel;
        sv.featureVersion = 2;
        sv.inBandShare = 1.0f;
        sv.values = v;
        f.repo->storeSampleVector(sv);
        return id;
    };

    const auto train1 = addWithV2("Samples/u_01.wav", 0.99f, 0.01f);
    const auto train2 = addWithV2("Samples/u_02.wav", 0.98f, 0.02f);
    const auto train3 = addWithV2("Samples/u_03.wav", 0.97f, 0.03f);
    const auto unseen = addWithV2("Samples/u_04.wav", 1.00f, 0.00f);

    const auto kickTagId = f.tag("Kick");
    const auto bassTagId = f.tag("Bass");
    REQUIRE(kickTagId > 0);
    REQUIRE(bassTagId > 0);

    auto& adaptive = AcousticClassifierService::getSharedAdaptiveClassifier();
    adaptive.clear();
    REQUIRE(adaptive.loadGlobalModel(twoClassGlobalModel));
    REQUIRE(adaptive.loadLearningModel(learningModel));

    for (const auto id : { train1, train2, train3 })
    {
        AutoTagService service(*f.repo);
        REQUIRE(service.startSelected({ id }));
        REQUIRE(service.waitUntilFinished(20000));
        AutoTagResult prepared;
        REQUIRE(service.takeResult(prepared));

        const AutoTagProposal* kickProp = nullptr;
        const AutoTagProposal* bassProp = nullptr;
        for (const auto& p : prepared.proposals)
        {
            if (p.canonicalType == "Kick") kickProp = &p;
            if (p.canonicalType == "Bass") bassProp = &p;
        }
        REQUIRE(kickProp != nullptr);
        REQUIRE(bassProp != nullptr);
        CHECK(kickProp->included);
        CHECK_FALSE(bassProp->included);

        // User chooses Bass and rejects Kick.
        REQUIRE(service.startApply({ *bassProp }, { *kickProp }));
        REQUIRE(service.waitUntilFinished(20000));
        const auto res = service.applyResult();
        REQUIRE(res.applied == 1);
        REQUIRE(res.suppressed == 1);
        REQUIRE(res.errors == 0);

        CHECK(f.repo->confirmedTagNames(id).contains("Bass"));
        const auto suppressed = f.repo->suppressedTagIds(id);
        CHECK(std::find(suppressed.begin(), suppressed.end(), kickTagId) != suppressed.end());

        const auto fb = f.repo->feedbackFor(id);
        REQUIRE(fb.has_value());
        CHECK(fb->featureSchema == 2);
        CHECK(fb->tagsConfirmed);
        CHECK(fb->confirmedTags.contains("Bass"));
        CHECK(fb->tags.contains("Bass"));
        {
            std::lock_guard lock(detail::DatabaseAccess::mutex(*f.db));
            detail::Statement s(detail::DatabaseAccess::handle(*f.db),
                "SELECT origin FROM ml_feedback_samples WHERE sample_id=?");
            s.integer(1, id);
            REQUIRE(s.step());
            CHECK(s.text(0) == "approved");
        }
    }

    auto verifyUnseenRanksBassFirst = [&]
    {
        AutoTagService service(*f.repo);
        REQUIRE(service.startSelected({ unseen }));
        REQUIRE(service.waitUntilFinished(20000));
        AutoTagResult prepared;
        REQUIRE(service.takeResult(prepared));
        REQUIRE(prepared.proposals.size() >= 2);
        CHECK(prepared.proposals[0].canonicalType == "Bass");
        CHECK(prepared.proposals[0].source == "local_tag");
        CHECK(prepared.proposals[0].included);

        const AutoTagProposal* kickProp = nullptr;
        for (const auto& p : prepared.proposals)
            if (p.canonicalType == "Kick") kickProp = &p;
        REQUIRE(kickProp != nullptr);
        CHECK(kickProp->source == "global_model");
        CHECK_FALSE(kickProp->included);
    };

    verifyUnseenRanksBassFirst();

    // Simulate restart by clearing the shared classifier and reloading from disk/repository.
    adaptive.clear();
    REQUIRE(adaptive.loadGlobalModel(twoClassGlobalModel));
    REQUIRE(adaptive.loadLearningModel(learningModel));
    adaptive.loadFromRepository(*f.repo);
    verifyUnseenRanksBassFirst();

    adaptive.clear();
}

TEST_CASE("Rejecting an uncreated model tag suppresses it without creating the tag",
          "[autotag][service][ml][learning]")
{
    const juce::String twoClassGlobalModel = R"({
      "schema": "model.v1",
      "featureSchema": 2,
      "generatedAt": "2026-12-01T00:00:00.000Z",
      "featureIndices": [0, 1],
      "mu": [0.0, 0.0],
      "sd": [1.0, 1.0],
      "model": {
        "kind": "M2",
        "labels": ["brass", "kick"],
        "W": [[2.0, 0.0], [1.4, 0.0]],
        "b": [0.0, 0.0],
        "temperature": 1.0
      },
      "similarityMap": [[0.0, 0.0], [0.5, 0.72], [1.0, 0.96]],
      "groups": { "brass": "melodic", "kick": "percussion" },
      "datasets": []
    })";

    AutoFixture f;
    const auto id = f.add("Samples/mystery_01.wav");
    std::vector<float> cachedV2(84, 0.0f);
    cachedV2[0] = 1.0f;
    MlFeedbackRepository::SampleVector sv;
    sv.sampleId = id;
    sv.fileHash = "hash-Samples/mystery_01.wav";
    sv.featureVersion = 2;
    sv.inBandShare = 1.0f;
    sv.values = cachedV2;
    f.repo->storeSampleVector(sv);

    auto& adaptive = AcousticClassifierService::getSharedAdaptiveClassifier();
    adaptive.clear();
    REQUIRE(adaptive.loadGlobalModel(twoClassGlobalModel));

    AutoTagService service(*f.repo);
    REQUIRE(service.startSelected({ id }));
    REQUIRE(service.waitUntilFinished(20000));
    AutoTagResult prepared;
    REQUIRE(service.takeResult(prepared));

    const AutoTagProposal* brassProp = nullptr;
    for (const auto& p : prepared.proposals)
        if (p.canonicalType == "Brass") brassProp = &p;
    REQUIRE(brassProp != nullptr);
    CHECK(brassProp->suggestedByModel);
    CHECK(brassProp->tagId == 0);
    CHECK(brassProp->included);

    REQUIRE(service.startApply({}, { *brassProp }));
    REQUIRE(service.waitUntilFinished(20000));
    const auto applyRes = service.applyResult();
    REQUIRE(applyRes.applied == 0);
    REQUIRE(applyRes.suppressed == 1);
    REQUIRE(applyRes.errors == 0);
    CHECK(applyRes.message.containsIgnoreCase("rejected"));
    CHECK(f.tag("Brass") == 0);
    CHECK(f.repo->suppressedTagLabels(id).contains("Brass"));

    // Next AutoTag run omits the suppressed uncreated label.
    AutoTagService second(*f.repo);
    REQUIRE(second.startSelected({ id }));
    REQUIRE(second.waitUntilFinished(20000));
    AutoTagResult rePrepared;
    REQUIRE(second.takeResult(rePrepared));
    bool brassReProposed = false;
    for (const auto& p : rePrepared.proposals)
        if (p.canonicalType == "Brass") brassReProposed = true;
    CHECK_FALSE(brassReProposed);

    // Later creating and confirming the tag clears the label suppression.
    const auto brassId = f.repo->createTag("Brass", 0xff4fb8c8);
    REQUIRE(brassId > 0);
    f.repo->recordTagEvidence(id, brassId, true);
    CHECK(f.repo->suppressedTagLabels(id).isEmpty());

    adaptive.clear();
}

