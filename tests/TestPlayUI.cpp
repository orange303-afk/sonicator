#include <catch2/catch_test_macros.hpp>
#include "play/PlayEditor.h"
#include "play/PlayProcessor.h"
#include "core/database/Database.h"
#include "core/database/SampleRepository.h"
#include "ui/shell/AppFonts.h"
#include "TestHelpers.h"
#include <memory>

using namespace sonicator;
using namespace sonicator::play;

namespace {
bool hasDefaultCornerResizer(const juce::Component& root)
{
    if (dynamic_cast<const juce::ResizableCornerComponent*>(&root) != nullptr)
        return true;
    for (int i = 0; i < root.getNumChildComponents(); ++i)
        if (hasDefaultCornerResizer(*root.getChildComponent(i)))
            return true;
    return false;
}

void saveSnapshot(juce::Component& comp, const juce::File& file)
{
    file.getParentDirectory().createDirectory();
    file.deleteFile();
    auto img = comp.createComponentSnapshot(comp.getLocalBounds(), true, 1.0f);
    juce::PNGImageFormat png;
    juce::FileOutputStream os(file);
    REQUIRE(os.openedOk());
    REQUIRE(png.writeImageToStream(img, os));
}
} // namespace

TEST_CASE("PlayEditor omits JUCE corner resizer, switches modes and renders Studio screenshots", "[play][ui]")
{
    fonts::install();
    TestDirectory t;
    const auto settingsFile = t.dir.getChildFile("settings.json");
    SettingsStore(settingsFile).update([](AppSettings& s)
    {
        s.theme = ThemeMode::Dark;
        s.scalePercent = 100;
    });

    // Build a small synthetic read-only catalog so the sidebar renders realistically.
    const auto dbFile = t.dir.getChildFile("sonicator.sqlite");
    const auto rootDir = t.dir.getChildFile("Drums");
    rootDir.createDirectory();
    const auto wav1 = t.dir.getChildFile("Drums/Analog_Bass_Loop_120.wav");
    wav1.getParentDirectory().createDirectory();
    {
        juce::WavAudioFormat fmt;
        std::unique_ptr<juce::AudioFormatWriter> w(fmt.createWriterFor(
            new juce::FileOutputStream(wav1), 44100.0, 2, 16, {}, 0));
        REQUIRE(w != nullptr);
        const int frames = 44100;
        juce::AudioBuffer<float> buf(2, frames);
        for (int i = 0; i < frames; ++i)
        {
            // 4 punchy musical bass hits so screenshots show a realistic dynamic waveform.
            const int local = i % 11025;
            const float env = std::min(1.0f, (float) local / 180.0f) * std::exp(-(float) local / 3200.0f);
            const float s = env * (0.75f * std::sin(2.0f * 3.14159265f * 110.0f * (float) i / 44100.0f)
                                 + 0.25f * std::sin(2.0f * 3.14159265f * 220.0f * (float) i / 44100.0f));
            buf.setSample(0, i, s);
            buf.setSample(1, i, s * 0.92f);
        }
        REQUIRE(w->writeFromAudioSampleBuffer(buf, 0, frames));
    }
    const auto wav2 = t.wave("Drums/Tape_Snare_Crack.wav", 240.0, 1, 18000);
    const auto wav3 = t.wave("Drums/Vintage_Pad_Cm.wav", 261.63, 2, 44100);
    {
        Database db(dbFile, Database::AccessMode::createOrOpen);
        SampleRepository repo(db);
        repo.createTables();
        repo.addRoot(rootDir.getFullPathName());
        auto addRow = [&](const juce::File& f, const juce::String& name, bool star, const juce::String& type, double bpm, int pitchMidi)
        {
            SampleRecord r;
            r.filePath = f.getFullPathName();
            r.fileName = name;
            r.format = "WAV";
            r.fileSize = f.getSize();
            r.duration = 1.0;
            r.sampleRate = 44100;
            r.numChannels = 2;
            r.peakLevel = 0.8;
            r.version = basicFeaturesVersion;
            r.starred = star;
            const auto id = repo.upsert(r);
            SmartResult sr;
            sr.type = type;
            sr.typeState = SmartState::Resolved;
            sr.hasBpm = bpm > 0;
            sr.bpm = bpm;
            sr.bpmState = bpm > 0 ? SmartState::Resolved : SmartState::Unknown;
            sr.hasPitch = pitchMidi >= 0;
            sr.pitchMidi = pitchMidi;
            sr.pitchState = pitchMidi >= 0 ? SmartState::Resolved : SmartState::Unknown;
            sr.pipelineState = SmartPipelineState::Complete;
            repo.smartRepo().setSmartResult(id, sr);
        };
        addRow(wav1, wav1.getFileName(), true, "Bass", 120.0, 45);
        addRow(wav2, wav2.getFileName(), false, "Snare", 0.0, -1);
        addRow(wav3, wav3.getFileName(), true, "Pad", 0.0, 60);
    }

    PlayProcessor proc(dbFile, settingsFile, t.dir.getChildFile("presets"));
    std::unique_ptr<PlayEditor> editor(static_cast<PlayEditor*>(proc.createEditor()));
    REQUIRE(editor != nullptr);
    editor->setBounds(0, 0, 1140, 740);
    editor->resized();

    // Must never show JUCE's default bottom-right 3-stripe corner resizer.
    CHECK_FALSE(hasDefaultCornerResizer(*editor));

    // Load the sample through the real async loader path so timer sync keeps it active.
    proc.requestLoadFile(wav1);
    for (int i = 0; i < 40 && proc.currentAsset() == nullptr; ++i)
        juce::MessageManager::getInstance()->runDispatchLoopUntil(25);
    REQUIRE(proc.currentAsset() != nullptr);
    const auto loadedAsset = proc.currentAsset();

    // Pump a brief message loop so background catalog queries populate the sidebar.
    for (int i = 0; i < 12; ++i)
        juce::MessageManager::getInstance()->runDispatchLoopUntil(25);

    const juce::File shotDir("C:\\Users\\ilya.viktorov\\.gemini\\antigravity\\brain\\3e73eabf-38e3-40c0-a7df-401ea0175f75\\scratch");
    if (auto* p = proc.parameters().getParameter(params::filterMode)) p->setValueNotifyingHost(0.25f);
    if (auto* p = proc.parameters().getParameter(params::filterCutoff)) p->setValueNotifyingHost(0.62f);
    if (auto* p = proc.parameters().getParameter(params::startPos)) p->setValueNotifyingHost(0.08f);
    if (auto* p = proc.parameters().getParameter(params::startRand)) p->setValueNotifyingHost(0.22f);

    // 1. Oneshot screenshot
    editor->modeBar().setSelectedIndex(0, true);
    editor->resized();
    for (int i = 0; i < 4; ++i)
        juce::MessageManager::getInstance()->runDispatchLoopUntil(20);
    saveSnapshot(*editor, shotDir.getChildFile("play-shot-oneshot.png"));

    // 2. Loop screenshot (FL-style crossfade wedge)
    if (auto* p = proc.parameters().getParameter(params::loopStart)) p->setValueNotifyingHost(0.18f);
    if (auto* p = proc.parameters().getParameter(params::loopEnd)) p->setValueNotifyingHost(0.84f);
    if (auto* p = proc.parameters().getParameter(params::loopCrossfade)) p->setValueNotifyingHost(0.28f);
    editor->modeBar().setSelectedIndex(1, true);
    editor->resized();
    for (int i = 0; i < 4; ++i)
        juce::MessageManager::getInstance()->runDispatchLoopUntil(20);
    saveSnapshot(*editor, shotDir.getChildFile("play-shot-loop.png"));

    // 3. Slice screenshot (per-slice editable envelope)
    std::vector<SliceRegion> slices;
    for (int s = 0; s < 4; ++s)
    {
        SliceRegion sr;
        sr.startFrame = s * 11025;
        sr.endFrame = (s + 1) * 11025;
        sr.envelope = EnvelopeCurve::makeDefaultSlice();
        if (s == 1)
        {
            sr.envelope.nodes[1] = { 0.08f, 0.92f, 0.0f };
            sr.envelope.nodes[2] = { 0.45f, 0.35f, 0.0f };
        }
        slices.push_back(sr);
    }
    editor->modeBar().setSelectedIndex(2, true);
    editor->waveformStage().setSlices(slices, 1);
    editor->resized();
    saveSnapshot(*editor, shotDir.getChildFile("play-shot-slice.png"));

    // 4. Instrument mode screenshot (populated PROGRAMS / SAMPLES context panel + macro knobs)
    auto instAsset = std::make_shared<LoadedPlayAsset>();
    instAsset->isInstrument = true;
    instAsset->displayName = "Warm Prophet Brass";
    instAsset->formatLabel = "SF2";
    instAsset->primaryAudio = loadedAsset->primaryAudio;
    instAsset->primaryPeaks = loadedAsset->primaryPeaks;
    instAsset->sources.push_back(loadedAsset->primaryAudio);
    instAsset->sourcePeaks.push_back(loadedAsset->primaryPeaks);
    instAsset->programs = {
        { 0, "Warm Brass", "B0 P0", true, 0, 127, -1 },
        { 1, "Soft Strings", "B0 P1", true, 0, 127, -1 },
        { 2, "Analog Pad", "B0 P2", true, 0, 127, -1 },
        { 3, "Sub Bass", "B0 P3", true, 0, 127, -1 }
    };
    instAsset->samples = {
        { 0, "Saw_C3", "C2" + juce::String::fromUTF8("\xe2\x80\x93") + "F3", false, 36, 53, 0 },
        { 1, "Saw_G4", "F#3" + juce::String::fromUTF8("\xe2\x80\x93") + "C6", false, 54, 84, 0 }
    };
    PlayZone pz;
    pz.sourceIndex = 0;
    pz.articulation.ampEnv.specified = true;
    pz.articulation.ampEnv.attackSec = 0.08f;
    pz.articulation.ampEnv.decaySec = 0.25f;
    pz.articulation.ampEnv.sustainLevel = 0.72f;
    pz.articulation.ampEnv.releaseSec = 0.45f;
    instAsset->zones.push_back(pz);
    editor->waveformStage().setAsset(instAsset);
    editor->contextView().setAsset(instAsset);
    if (auto* p = proc.parameters().getParameter(params::mode))
        p->setValueNotifyingHost(p->getNormalisableRange().convertTo0to1((float) (int) PlayMode::Instrument));
    editor->resized();
    // Re-apply mock asset after timer tick so it stays shown for the screenshot.
    editor->waveformStage().setAsset(instAsset);
    editor->contextView().setAsset(instAsset);
    saveSnapshot(*editor, shotDir.getChildFile("play-shot-instrument.png"));

    // Restore single sample for popovers
    editor->waveformStage().setAsset(loadedAsset);
    editor->contextView().setAsset(loadedAsset);
    if (auto* p = proc.parameters().getParameter(params::mode))
        p->setValueNotifyingHost(p->getNormalisableRange().convertTo0to1((float) (int) PlayMode::Oneshot));
    editor->modeBar().setSelectedIndex(0, true);
    editor->resized();

    // 5. EQ Popover screenshot
    if (auto* p = proc.parameters().getParameter(params::eqEnabled)) p->setValueNotifyingHost(1.0f);
    if (auto* p = proc.parameters().getParameter(params::eqLowDb)) p->setValueNotifyingHost(0.65f);
    if (auto* p = proc.parameters().getParameter(params::eqMidDb)) p->setValueNotifyingHost(0.32f);
    if (auto* p = proc.parameters().getParameter(params::eqHighDb)) p->setValueNotifyingHost(0.75f);
    editor->openEqPopover();
    editor->resized();
    saveSnapshot(*editor, shotDir.getChildFile("play-shot-eq.png"));
    editor->dismissPopover();

    // 6. Presets Popover screenshot (seed 2 sample presets)
    juce::String pErr;
    proc.savePreset("Midnight Pad", pErr);
    proc.savePreset("Dusty Bass Loop", pErr);
    editor->openPresetsPopover();
    editor->resized();
    saveSnapshot(*editor, shotDir.getChildFile("play-shot-presets.png"));
    editor->dismissPopover();

    // Verify popover dismisses cleanly
    CHECK_FALSE(editor->popoverOverlay().isShowingContent());
}
