#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>
#include "play/PlayProcessor.h"
#include "play/state/PlayState.h"
#include "play/state/PlayPresetStore.h"
#include "TestHelpers.h"

using namespace sonicator;
using namespace sonicator::play;

TEST_CASE("PlayExtraState XML round-trip preserves envelopes, slices and clamps garbage", "[play][state]")
{
    TestDirectory t;
    PlayProcessor proc(t.dir.getChildFile("missing.sqlite"),
                       t.dir.getChildFile("settings.json"),
                       t.dir.getChildFile("presets"));

    PlayExtraState extra;
    extra.sourcePath = "C:/Samples/Lead.wav";
    extra.presetName = "Warm Lead";
    extra.selectedSlice = 1;
    extra.windowWidth = 1280;
    extra.windowHeight = 800;
    extra.browserLibFrac = 0.35f;
    extra.browserFavFrac = 0.18f;
    extra.browserTags = { 2, 7 };
    extra.browserType = "Kick";
    extra.browserCategories = juce::StringArray { "DRUMKick" };
    extra.browserCategoryLabel = "Kick";
    extra.singleEnvelope.count = 3;
    extra.singleEnvelope.nodes[0] = { 0.0f, 0.0f, 0.0f };
    extra.singleEnvelope.nodes[1] = { 0.25f, 0.9f, 0.2f };
    extra.singleEnvelope.nodes[2] = { 1.0f, 0.0f, 0.0f };
    extra.sliceStarts = { 0, 2048 };
    extra.sliceEnvelopes = { EnvelopeCurve::makeDefaultSlice(), EnvelopeCurve::makeDefaultOneshot() };

    auto block = PlayExtraState::serialize(extra, proc.parameters().copyState());
    REQUIRE(block.getSize() > 0);

    PlayExtraState restored;
    juce::ValueTree restoredApvts;
    REQUIRE(PlayExtraState::deserialize(block.getData(), block.getSize(), restored, restoredApvts));
    CHECK(restored.sourcePath == "C:/Samples/Lead.wav");
    CHECK(restored.presetName == "Warm Lead");
    CHECK(restored.windowWidth == 1280);
    CHECK(restored.browserLibFrac == Catch::Approx(0.35f).margin(0.001f));
    CHECK(restored.browserFavFrac == Catch::Approx(0.18f).margin(0.001f));
    CHECK(restored.browserTags.size() == 2);
    CHECK(restored.browserTags[0] == 2);
    CHECK(restored.browserType == "Kick");
    CHECK(restored.browserCategories.size() == 1);
    CHECK(restored.browserCategoryLabel == "Kick");
    CHECK(restored.singleEnvelope.count == 3);
    CHECK(restored.singleEnvelope.nodes[1].timeNorm == Catch::Approx(0.25f));
    CHECK(restored.sliceStarts.size() == 2);
    CHECK(restored.sliceStarts[1] == 2048);

    // Garbage / oversized rejection
    const char garbage[] = "not xml at all";
    CHECK_FALSE(PlayExtraState::deserialize(garbage, sizeof(garbage), restored, restoredApvts));
    CHECK_FALSE(PlayExtraState::deserialize(garbage, PlayExtraState::maxSerializedBytes + 1, restored, restoredApvts));
}

TEST_CASE("PlayPresetStore saves, lists, loads and deletes non-destructive .splay presets", "[play][state]")
{
    TestDirectory t;
    const auto wav = t.wave("pad.wav", 220, 1, 4000);
    const auto originalBytes = wav.getSize();
    const auto presetDir = t.dir.getChildFile("play-presets");

    PlayProcessor proc(t.dir.getChildFile("missing.sqlite"),
                       t.dir.getChildFile("settings.json"),
                       presetDir);

    if (auto* p = proc.parameters().getParameter(params::filterCutoff))
        p->setValueNotifyingHost(p->getNormalisableRange().convertTo0to1(1200.0f));
    if (auto* p = proc.parameters().getParameter(params::filterMode))
        p->setValueNotifyingHost(p->getNormalisableRange().convertTo0to1(1.0f));

    EnvelopeCurve env;
    env.count = 3;
    env.nodes[0] = { 0.0f, 0.0f, 0.0f };
    env.nodes[1] = { 0.4f, 0.85f, 0.0f };
    env.nodes[2] = { 1.0f, 0.0f, 0.0f };
    proc.setSingleEnvelope(env);

    juce::String err;
    REQUIRE(proc.savePreset("Midnight Pad", err));
    const auto list = proc.presetStore().list();
    REQUIRE(list.size() == 1);
    CHECK(list[0].name == "Midnight Pad");

    proc.resetToInit();
    CHECK(proc.parameters().getRawParameterValue(params::filterCutoff)->load() > 15000.0f);

    REQUIRE(proc.loadPreset(list[0].file, err));
    CHECK(proc.parameters().getRawParameterValue(params::filterCutoff)->load() == Catch::Approx(1200.0f).margin(5.0f));
    CHECK(proc.singleEnvelope().nodes[1].timeNorm == Catch::Approx(0.4f));

    // Original audio file is completely untouched
    CHECK(wav.getSize() == originalBytes);

    REQUIRE(proc.presetStore().remove(list[0].file));
    CHECK(proc.presetStore().list().empty());
}
