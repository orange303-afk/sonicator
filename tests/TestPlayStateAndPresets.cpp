#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>
#include "play/PlayProcessor.h"
#include "play/state/PlayState.h"
#include "play/state/PlayPresetStore.h"
#include "core/database/SampleRepository.h"
#include "core/settings/PlayHandoff.h"
#include "TestHelpers.h"
#include <set>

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
    extra.browserLibCollapsed = true;
    extra.browserFavCollapsed = true;
    extra.browserHideEmpty = false;
    extra.browserHideDuplicates = true;
    extra.browserMergeStereoPairs = false;
    extra.browserShowLoops = false;
    extra.browserShowOneShots = true;
    extra.browserFileLimit = 1000;
    extra.browserTags = { 2, 7 };
    extra.browserType = "Kick";
    extra.browserCategories = juce::StringArray { "DRUMKick" };
    extra.browserCategoryLabel = "Kick";
    extra.singleEnvelope.count = 3;
    extra.singleEnvelope.nodes[0] = { 0.0f, 0.0f, 0.0f };
    extra.singleEnvelope.nodes[1] = { 0.25f, 0.9f, 0.2f };
    extra.singleEnvelope.nodes[2] = { 1.0f, 0.0f, 0.0f };
    extra.mseg.enabled = true;
    extra.mseg.target = ModTarget::Lfo2Speed;
    extra.mseg.depth = -0.75f;
    extra.mseg.curve = extra.singleEnvelope;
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
    CHECK(restored.browserLibCollapsed);
    CHECK(restored.browserFavCollapsed);
    CHECK_FALSE(restored.browserHideEmpty);
    CHECK(restored.browserHideDuplicates);
    CHECK_FALSE(restored.browserMergeStereoPairs);
    CHECK_FALSE(restored.browserShowLoops);
    CHECK(restored.browserShowOneShots);
    CHECK(restored.browserFileLimit == 1000);
    CHECK(restored.browserTags.size() == 2);
    CHECK(restored.browserTags[0] == 2);
    CHECK(restored.browserType == "Kick");
    CHECK(restored.browserCategories.size() == 1);
    CHECK(restored.browserCategoryLabel == "Kick");
    CHECK(restored.singleEnvelope.count == 3);
    CHECK(restored.singleEnvelope.nodes[1].timeNorm == Catch::Approx(0.25f));
    CHECK(restored.mseg.enabled);
    CHECK(restored.mseg.target == ModTarget::Lfo2Speed);
    CHECK(restored.mseg.depth == Catch::Approx(-0.75f));
    CHECK(restored.mseg.curve.nodes[1].curve == Catch::Approx(0.2f));
    CHECK(restored.sliceStarts.size() == 2);
    CHECK(restored.sliceStarts[1] == 2048);

    // Unlimited (0) and invalid value sanitisation
    extra.browserFileLimit = 0;
    auto zeroBlock = PlayExtraState::serialize(extra, proc.parameters().copyState());
    REQUIRE(PlayExtraState::deserialize(zeroBlock.getData(), zeroBlock.getSize(), restored, restoredApvts));
    CHECK(restored.browserFileLimit == 0);
    CHECK(PlayExtraState::sanitiseFileLimit(123) == 500);
    CHECK(PlayExtraState::sanitiseFileLimit(-5) == 0);
    CHECK(PlayExtraState::sanitiseFileLimit(5000) == 5000);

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
    OneshotMseg mseg;
    mseg.target = ModTarget::Resonance;
    mseg.enabled = true;
    mseg.curve = env;
    proc.setMseg(mseg);

    juce::String err;
    REQUIRE(proc.savePreset("Midnight Pad", err));
    const auto list = proc.presetStore().list();
    REQUIRE(list.size() == 1);
    CHECK(list[0].name == "Midnight Pad");

    proc.resetToInit();
    CHECK(proc.parameters().getRawParameterValue(params::filterCutoff)->load() > 15000.0f);

    REQUIRE(proc.loadPreset(list[0].file, err));
    CHECK(proc.parameters().getRawParameterValue(params::filterCutoff)->load() == Catch::Approx(1200.0f).margin(5.0f));
    CHECK(proc.extraState().mseg.enabled);
    CHECK(proc.extraState().mseg.target == ModTarget::Resonance);
    CHECK(proc.extraState().mseg.curve.nodes[1].level == Catch::Approx(0.85f));
    CHECK(proc.singleEnvelope().nodes[1].timeNorm == Catch::Approx(0.4f));

    // Original audio file is completely untouched
    CHECK(wav.getSize() == originalBytes);

    REQUIRE(proc.presetStore().remove(list[0].file));
    CHECK(proc.presetStore().list().empty());
}

TEST_CASE("PlayProcessor links velSens and startRand bidirectionally with Mod Matrix and preserves presets", "[play][state]")
{
    TestDirectory t;
    const auto presetDir = t.dir.getChildFile("play-presets");
    PlayProcessor proc(t.dir.getChildFile("missing.sqlite"),
                       t.dir.getChildFile("settings.json"),
                       presetDir);

    // Initial state: Slot 0 = Velocity -> Gain +100%, velSens = 100%
    CHECK((int) std::lround(proc.parameters().getRawParameterValue(params::modSlotSrc[0])->load()) == (int) ModSource::Velocity);
    CHECK((int) std::lround(proc.parameters().getRawParameterValue(params::modSlotDst[0])->load()) == (int) ModTarget::Gain);
    CHECK(proc.parameters().getRawParameterValue(params::modSlotAmt[0])->load() == Catch::Approx(1.0f));
    CHECK(proc.parameters().getRawParameterValue(params::velSens)->load() == Catch::Approx(1.0f));

    // Moving velSens updates Slot 0
    if (auto* p = proc.parameters().getParameter(params::velSens))
        p->setValueNotifyingHost(p->getNormalisableRange().convertTo0to1(0.42f));
    CHECK(proc.parameters().getRawParameterValue(params::modSlotAmt[0])->load() == Catch::Approx(0.42f).margin(0.01f));

    // Moving Slot 0 to positive updates velSens
    if (auto* p = proc.parameters().getParameter(params::modSlotAmt[0]))
        p->setValueNotifyingHost(p->getNormalisableRange().convertTo0to1(0.75f));
    CHECK(proc.parameters().getRawParameterValue(params::velSens)->load() == Catch::Approx(0.75f).margin(0.01f));

    // Moving Slot 0 to negative (-50%) clamps velSens to 0 without overwriting Slot 0!
    if (auto* p = proc.parameters().getParameter(params::modSlotAmt[0]))
        p->setValueNotifyingHost(p->getNormalisableRange().convertTo0to1(-0.50f));
    CHECK(proc.parameters().getRawParameterValue(params::velSens)->load() == Catch::Approx(0.0f).margin(0.01f));
    CHECK(proc.parameters().getRawParameterValue(params::modSlotAmt[0])->load() == Catch::Approx(-0.50f).margin(0.01f));

    // Clearing Slot 0 keeps velSens at 0; turning velSens back up re-claims an empty slot
    if (auto* p = proc.parameters().getParameter(params::modSlotSrc[0])) p->setValueNotifyingHost(0.0f);
    if (auto* p = proc.parameters().getParameter(params::modSlotDst[0])) p->setValueNotifyingHost(0.0f);
    if (auto* p = proc.parameters().getParameter(params::modSlotAmt[0]))
        p->setValueNotifyingHost(p->getNormalisableRange().convertTo0to1(0.0f));
    if (auto* p = proc.parameters().getParameter(params::velSens))
        p->setValueNotifyingHost(p->getNormalisableRange().convertTo0to1(0.60f));
    CHECK((int) std::lround(proc.parameters().getRawParameterValue(params::modSlotSrc[0])->load()) == (int) ModSource::Velocity);
    CHECK((int) std::lround(proc.parameters().getRawParameterValue(params::modSlotDst[0])->load()) == (int) ModTarget::Gain);
    CHECK(proc.parameters().getRawParameterValue(params::modSlotAmt[0])->load() == Catch::Approx(0.60f).margin(0.01f));

    // Moving startRand creates/updates Random -> SampleStart slot
    if (auto* p = proc.parameters().getParameter(params::startRand))
        p->setValueNotifyingHost(p->getNormalisableRange().convertTo0to1(0.35f));
    CHECK((int) std::lround(proc.parameters().getRawParameterValue(params::modSlotSrc[1])->load()) == (int) ModSource::Random);
    CHECK((int) std::lround(proc.parameters().getRawParameterValue(params::modSlotDst[1])->load()) == (int) ModTarget::SampleStart);
    CHECK(proc.parameters().getRawParameterValue(params::modSlotAmt[1])->load() == Catch::Approx(0.35f).margin(0.01f));

    // Preset round-trip preserves Mod Matrix + LFO1/2/S&H
    if (auto* p = proc.parameters().getParameter(params::lfo1Shape))
        p->setValueNotifyingHost(p->getNormalisableRange().convertTo0to1((float) (int) LfoWaveform::Square));
    if (auto* p = proc.parameters().getParameter(params::lfo1Sync)) p->setValueNotifyingHost(1.0f);
    if (auto* p = proc.parameters().getParameter(params::shSmooth))
        p->setValueNotifyingHost(p->getNormalisableRange().convertTo0to1(0.66f));
    if (auto* p = proc.parameters().getParameter(params::modSlotSrc[2]))
        p->setValueNotifyingHost(p->getNormalisableRange().convertTo0to1((float) (int) ModSource::Lfo1));
    if (auto* p = proc.parameters().getParameter(params::modSlotDst[2]))
        p->setValueNotifyingHost(p->getNormalisableRange().convertTo0to1((float) (int) ModTarget::Cutoff));
    if (auto* p = proc.parameters().getParameter(params::modSlotAmt[2]))
        p->setValueNotifyingHost(p->getNormalisableRange().convertTo0to1(-0.80f));

    juce::String err;
    REQUIRE(proc.savePreset("Mod Matrix Test", err));
    proc.resetToInit();
    CHECK((int) std::lround(proc.parameters().getRawParameterValue(params::modSlotSrc[2])->load()) == 0);
    CHECK(proc.parameters().getRawParameterValue(params::lfo1Sync)->load() < 0.5f);

    const auto list = proc.presetStore().list();
    REQUIRE(list.size() == 1);
    REQUIRE(proc.loadPreset(list[0].file, err));
    CHECK((int) std::lround(proc.parameters().getRawParameterValue(params::lfo1Shape)->load()) == (int) LfoWaveform::Square);
    CHECK(proc.parameters().getRawParameterValue(params::lfo1Sync)->load() >= 0.5f);
    CHECK(proc.parameters().getRawParameterValue(params::shSmooth)->load() == Catch::Approx(0.66f).margin(0.01f));
    CHECK((int) std::lround(proc.parameters().getRawParameterValue(params::modSlotSrc[2])->load()) == (int) ModSource::Lfo1);
    CHECK((int) std::lround(proc.parameters().getRawParameterValue(params::modSlotDst[2])->load()) == (int) ModTarget::Cutoff);
    CHECK(proc.parameters().getRawParameterValue(params::modSlotAmt[2])->load() == Catch::Approx(-0.80f).margin(0.01f));

    // Legacy preset migration (no modSlot0Src key)
    const auto legacyFile = presetDir.getChildFile("Legacy.splay");
    legacyFile.replaceWithText(R"({
        "format": "sonicator-play-preset",
        "version": 1,
        "name": "Legacy",
        "sourcePath": "",
        "parameters": {
            "velSens": 0.55,
            "startRand": 0.25,
            "startModSource": 0,
            "startModDepth": 0.40,
            "startModRate": 3.5
        }
    })");
    REQUIRE(proc.loadPreset(legacyFile, err));
    CHECK((int) std::lround(proc.parameters().getRawParameterValue(params::modSlotSrc[0])->load()) == (int) ModSource::Velocity);
    CHECK(proc.parameters().getRawParameterValue(params::modSlotAmt[0])->load() == Catch::Approx(0.55f).margin(0.01f));
    CHECK((int) std::lround(proc.parameters().getRawParameterValue(params::modSlotSrc[1])->load()) == (int) ModSource::Random);
    CHECK(proc.parameters().getRawParameterValue(params::modSlotAmt[1])->load() == Catch::Approx(0.25f).margin(0.01f));
    CHECK((int) std::lround(proc.parameters().getRawParameterValue(params::modSlotSrc[2])->load()) == (int) ModSource::Lfo1);
    CHECK((int) std::lround(proc.parameters().getRawParameterValue(params::modSlotDst[2])->load()) == (int) ModTarget::SampleStart);
    CHECK(proc.parameters().getRawParameterValue(params::modSlotAmt[2])->load() == Catch::Approx(0.40f).margin(0.01f));
    CHECK(proc.parameters().getRawParameterValue(params::lfo1Rate)->load() == Catch::Approx(3.5f).margin(0.1f));
}

TEST_CASE("Closed Play instances restore independent MSEG patches and reproduce the saved audio", "[play][state][mseg]")
{
    TestDirectory t;
    const auto sample = t.wave("recall.wav", 440, 2, 16384);
    const auto db = t.dir.getChildFile("catalog.sqlite");
    const auto settings = t.dir.getChildFile("settings.json");
    const auto presets = t.dir.getChildFile("presets");
    auto waitForLoad = [](PlayProcessor& processor)
    {
        const auto deadline = juce::Time::getMillisecondCounterHiRes() + 5000;
        while (!processor.currentAsset() && juce::Time::getMillisecondCounterHiRes() < deadline)
            juce::MessageManager::getInstance()->runDispatchLoopUntil(10);
        REQUIRE(processor.currentAsset() != nullptr);
    };
    auto render = [](PlayProcessor& processor)
    {
        processor.prepareToPlay(44100, 2048);
        juce::AudioBuffer<float> audio(2, 2048);
        juce::MidiBuffer notes;
        notes.addEvent(juce::MidiMessage::noteOn(1, 60, 0.9f), 7);
        notes.addEvent(juce::MidiMessage::noteOn(1, 65, 0.7f), 179);
        processor.processBlock(audio, notes);
        return audio;
    };

    PlayProcessor original(db, settings, presets);
    original.requestLoadFile(sample);
    waitForLoad(original);
    OneshotMseg shape;
    shape.enabled = true;
    shape.target = ModTarget::Pitch;
    shape.depth = -0.5f;
    shape.curve.nodes[0] = {0, 0.95f, -0.3f};
    shape.curve.nodes[1] = {1, 0.1f, 0};
    original.setMseg(shape);
    juce::MemoryBlock saved;
    original.getStateInformation(saved);
    const auto reference = render(original);
    REQUIRE(reference.getMagnitude(0, 2048) > 0.001f);

    PlayProcessor restored(db, settings, presets);
    restored.setStateInformation(saved.getData(), (int)saved.getSize());
    waitForLoad(restored);
    auto actual = render(restored);
    for (int ch = 0; ch < actual.getNumChannels(); ++ch)
        actual.addFrom(ch, 0, reference, ch, 0, 2048, -1.0f);
    CHECK(actual.getMagnitude(0, 2048) < 1.0e-5f);
    restored.resetToInit();
    CHECK_FALSE(restored.extraState().mseg.enabled);
    CHECK(original.extraState().mseg.enabled);
}

TEST_CASE("Play commits shared stars even when the editor or processor closes", "[play][database][favorites]")
{
    TestDirectory t;
    const auto file = t.dir.getChildFile("sonicator.sqlite");
    Database db(file);
    SampleRepository repo(db);
    repo.createTables();
    SampleRecord record;
    record.filePath = t.wave("star.wav", 440, 1, 1024).getFullPathName();
    record.fileName = "star.wav";
    const auto id = repo.upsert(record);
    {
        PlayProcessor proc(file, t.dir.getChildFile("settings.json"), t.dir.getChildFile("presets"));
        proc.setCatalogStar(id, true, {});
    }
    REQUIRE(repo.findById(id).has_value());
    CHECK(repo.findById(id)->starred);
    {
        PlayProcessor proc(file, t.dir.getChildFile("settings.json"), t.dir.getChildFile("presets"));
        proc.setCatalogStar(id, false, {});
    }
    CHECK_FALSE(repo.findById(id)->starred);
}

TEST_CASE("PlayProcessor consumes fresh play-pending-load handoff and ignores stale entries", "[play][state]")
{
    TestDirectory t;
    const auto settingsFile = t.dir.getChildFile("settings.json");
    const auto presetDir = t.dir.getChildFile("play-presets");
    const auto wav = t.wave("handoff.wav", 440.0, 2, 4000);

    // Fresh handoff is consumed on startup and loads the sample
    REQUIRE(playHandoff::writePendingLoad(settingsFile, wav));
    REQUIRE(playHandoff::pendingLoadFile(settingsFile).existsAsFile());
    {
        PlayProcessor proc(t.dir.getChildFile("missing.sqlite"), settingsFile, presetDir);
        CHECK_FALSE(playHandoff::pendingLoadFile(settingsFile).existsAsFile());
        for (int i = 0; i < 40 && proc.currentAsset() == nullptr; ++i)
            juce::MessageManager::getInstance()->runDispatchLoopUntil(25);
        REQUIRE(proc.currentAsset() != nullptr);
        CHECK(proc.currentAsset()->file == wav);
    }

    // Stale handoff (> 15s old) is deleted and ignored
    {
        auto* obj = new juce::DynamicObject();
        obj->setProperty("path", wav.getFullPathName());
        obj->setProperty("timestampMs", (juce::int64) (juce::Time::currentTimeMillis() - 60000));
        const auto target = playHandoff::pendingLoadFile(settingsFile);
        target.getParentDirectory().createDirectory();
        REQUIRE(target.replaceWithText(juce::JSON::toString(juce::var(obj), false)));

        PlayProcessor proc(t.dir.getChildFile("missing.sqlite"), settingsFile, presetDir);
        CHECK_FALSE(target.existsAsFile());
        for (int i = 0; i < 10; ++i)
            juce::MessageManager::getInstance()->runDispatchLoopUntil(15);
        CHECK(proc.currentAsset() == nullptr);
    }
}

TEST_CASE("Play parameters default to LP12 open and pass DAW automation audit", "[play][state]")
{
    TestDirectory t;
    PlayProcessor proc(t.dir.getChildFile("missing.sqlite"),
                       t.dir.getChildFile("settings.json"),
                       t.dir.getChildFile("presets"));

    // Default filter is enabled in LP12 mode, cutoff maxed (20 kHz), resonance min (0)
    CHECK((int) std::lround(proc.parameters().getRawParameterValue(params::filterMode)->load()) == (int) PlayFilterMode::LowPass12);
    CHECK(proc.parameters().getRawParameterValue(params::filterCutoff)->load() == Catch::Approx(20000.0f).margin(1.0f));
    CHECK(proc.parameters().getRawParameterValue(params::filterResonance)->load() == Catch::Approx(0.0f).margin(0.001f));

    // Legacy unused startMod* parameters must be hidden from DAW automation
    for (const char* legacyId : { params::startModDepth, params::startModSource, params::startModRate })
    {
        auto* p = proc.parameters().getParameter(legacyId);
        REQUIRE(p != nullptr);
        CHECK_FALSE(p->isAutomatable());
    }

    // All non-legacy parameters are automatable with unique, non-empty human-readable names
    std::set<juce::String> names;
    const auto& allParams = proc.getParameters();
    REQUIRE(allParams.size() > 50);
    for (auto* p : allParams)
    {
        auto* wp = dynamic_cast<juce::AudioProcessorParameterWithID*>(p);
        REQUIRE(wp != nullptr);
        const juce::String id = wp->paramID;
        if (id == params::startModDepth || id == params::startModSource || id == params::startModRate)
            continue;
        const juce::String name = wp->getName(128);
        const bool updatesOtherParameters = id == params::velSens || id == params::startRand || id.startsWith("modSlot");
        CHECK(wp->isMetaParameter() == updatesOtherParameters);
        CHECK(wp->isAutomatable());
        CHECK(name.isNotEmpty());
        CHECK(names.insert(name).second);
    }
}

TEST_CASE("SampleRepository::query supports unlimited rows when limit is negative", "[play][database]")
{
    TestDirectory t;
    Database db(t.dir.getChildFile("limit.sqlite"));
    SampleRepository repo(db);
    repo.createTables();
    for (int i = 0; i < 5; ++i)
    {
        SampleRecord r;
        r.filePath = t.dir.getChildFile("s" + juce::String(i) + ".wav").getFullPathName();
        r.fileName = "s" + juce::String(i) + ".wav";
        r.fileHash = "h" + juce::String(i);
        r.fileSize = 100;
        r.version = basicFeaturesVersion;
        r.numChannels = 1;
        r.sampleRate = 44100.0;
        r.duration = 1.0;
        repo.upsert(r);
    }
    LibraryFilter f;
    f.hideEmpty = false;
    const auto capped = repo.query(f, 2, 0);
    CHECK(capped.total == 5);
    CHECK(capped.samples.size() == 2);
    const auto all = repo.query(f, -1, 0);
    CHECK(all.total == 5);
    CHECK(all.samples.size() == 5);
}
