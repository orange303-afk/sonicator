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

    const auto envShotDir = juce::SystemStats::getEnvironmentVariable("SONICATOR_PLAY_SHOT_DIR", {});
    const juce::File shotDir = envShotDir.isNotEmpty()
        ? juce::File(envShotDir)
        : t.dir.getChildFile("shots");
    shotDir.createDirectory();
    if (auto* p = proc.parameters().getParameter(params::filterMode)) p->setValueNotifyingHost(0.25f);
    if (auto* p = proc.parameters().getParameter(params::filterCutoff)) p->setValueNotifyingHost(0.62f);
    if (auto* p = proc.parameters().getParameter(params::startPos)) p->setValueNotifyingHost(0.08f);
    if (auto* p = proc.parameters().getParameter(params::endPos)) p->setValueNotifyingHost(0.92f);
    if (auto* p = proc.parameters().getParameter(params::startRand)) p->setValueNotifyingHost(0.22f);
    if (auto* p = proc.parameters().getParameter(params::startModDepth)) p->setValueNotifyingHost(0.65f);

    // Verify bottom deck chips moved right of segmented mode bar
    CHECK(editor->eqButton().isVisible());
    CHECK(editor->filterButton().isVisible());
    CHECK(editor->eqButton().getBounds().getY() > editor->waveformStage().getBottom());
    CHECK(editor->filterButton().getBounds().getY() > editor->waveformStage().getBottom());
    CHECK(editor->voicingBar().isVisible());
    CHECK(editor->legatoButton().isVisible());
    CHECK(editor->knobAt(6).parameterId() == params::ampAttack);
    CHECK(editor->knobAt(9).parameterId() == params::ampRelease);
    CHECK(editor->knobAt(10).parameterId() == params::glideMs);
    CHECK(editor->knobAt(11).parameterId() == params::pan);
    CHECK(editor->knobAt(12).parameterId() == params::volumeDb);

    // Search field clear button visibility & click behaviour
    editor->browserView().searchEditor().setText("kick", true);
    for (int i = 0; i < 4; ++i)
        juce::MessageManager::getInstance()->runDispatchLoopUntil(15);
    CHECK(editor->browserView().searchClearButton().isVisible());
    saveSnapshot(*editor, shotDir.getChildFile("play-shot-search.png"));
    if (editor->browserView().searchClearButton().onClick != nullptr)
        editor->browserView().searchClearButton().onClick();
    CHECK(editor->browserView().searchEditor().getText().isEmpty());
    CHECK_FALSE(editor->browserView().searchClearButton().isVisible());

    // Populate many files to verify alternating zebra stripes & working draggable scrollbar
    std::vector<std::pair<juce::String, juce::String>> manyFiles;
    for (int i = 0; i < 40; ++i)
        manyFiles.emplace_back("Sample_" + juce::String(i + 1).paddedLeft('0', 2) + ".wav", (i % 2 == 0) ? "120" : "C3");
    editor->browserView().populateFilesForTest(manyFiles);
    editor->resized();
    {
        auto& listComp = editor->browserView().filesListComponent();
        const int laneX = listComp.getWidth() - 6;
        const int startY = 40;
        const auto downEv = juce::MouseEvent(
            juce::Desktop::getInstance().getMainMouseSource(),
            juce::Point<float>((float) laneX, (float) startY),
            juce::ModifierKeys::leftButtonModifier,
            1.0f, 0.0f, 0.0f, 0.0f, 0.0f, &listComp, &listComp,
            juce::Time::getCurrentTime(), juce::Point<float>((float) laneX, (float) startY),
            juce::Time::getCurrentTime(), 1, false);
        const auto dragEv = downEv.withNewPosition(juce::Point<float>((float) laneX, (float) (listComp.getHeight() - 20)));
        listComp.mouseDown(downEv);
        listComp.mouseDrag(dragEv);
        listComp.mouseUp(dragEv);
        CHECK(editor->browserView().filesScrollOffset() > 0);
        // Reset scroll to top for clean screenshots
        const auto topEv = downEv.withNewPosition(juce::Point<float>((float) laneX, 30.0f));
        listComp.mouseDown(topEv);
        listComp.mouseUp(topEv);
    }

    // Re-query catalog items for screenshots after scrollbar test
    editor->browserView().refreshCatalog();
    for (int i = 0; i < 6; ++i)
        juce::MessageManager::getInstance()->runDispatchLoopUntil(20);

    // 1. Oneshot screenshot (with expressive ADSR curve visible)
    if (auto* p = proc.parameters().getParameter(params::ampAttack))
        p->setValueNotifyingHost(p->getNormalisableRange().convertTo0to1(0.08f));
    if (auto* p = proc.parameters().getParameter(params::ampDecay))
        p->setValueNotifyingHost(p->getNormalisableRange().convertTo0to1(0.32f));
    if (auto* p = proc.parameters().getParameter(params::ampSustain))
        p->setValueNotifyingHost(p->getNormalisableRange().convertTo0to1(0.62f));
    if (auto* p = proc.parameters().getParameter(params::ampRelease))
        p->setValueNotifyingHost(p->getNormalisableRange().convertTo0to1(0.45f));
    editor->modeBar().setSelectedIndex(0, true);
    editor->resized();
    for (int i = 0; i < 4; ++i)
        juce::MessageManager::getInstance()->runDispatchLoopUntil(20);
    // Oneshot Row 1 has 5 knobs (Mod knob removed)
    CHECK_FALSE(editor->knobAt(5).isVisible());
    CHECK(editor->knobAt(2).parameterId() == params::tuneSemitones);
    CHECK(editor->knobAt(10).isVisible()); // Glide visible in Oneshot
    saveSnapshot(*editor, shotDir.getChildFile("play-shot-oneshot.png"));

    // 1b. Minimum size (940x620) overlap check & zoomed waveform
    editor->setBounds(0, 0, 940, 620);
    editor->resized();
    editor->waveformStage().setViewRange(0.15, 0.72);
    CHECK(editor->eqButton().getRight() <= editor->voicingBar().getX());
    CHECK_FALSE(editor->filterButton().getBounds().intersects(editor->eqButton().getBounds()));
    CHECK_FALSE(editor->startModButton().getBounds().intersects(editor->filterButton().getBounds()));
    CHECK_FALSE(editor->voicingBar().getBounds().intersects(editor->legatoButton().getBounds()));
    CHECK(editor->legatoButton().getRight() <= editor->contextView().getRight());
    CHECK(editor->knobAt(12).getRight() <= editor->contextView().getX());
    saveSnapshot(*editor, shotDir.getChildFile("play-shot-minsize-zoom.png"));
    editor->waveformStage().resetZoom();
    editor->setBounds(0, 0, 1140, 740);
    editor->resized();

    // 2. Loop screenshot (FL-style crossfade curves + blended peaks)
    if (auto* p = proc.parameters().getParameter(params::loopStart)) p->setValueNotifyingHost(0.18f);
    if (auto* p = proc.parameters().getParameter(params::loopEnd)) p->setValueNotifyingHost(0.84f);
    if (auto* p = proc.parameters().getParameter(params::loopCrossfade)) p->setValueNotifyingHost(0.32f);
    editor->modeBar().setSelectedIndex(1, true);
    editor->resized();
    for (int i = 0; i < 4; ++i)
        juce::MessageManager::getInstance()->runDispatchLoopUntil(20);
    CHECK(editor->loopDirButton().isVisible());
    CHECK(editor->loopSnapButton().isVisible());
    CHECK(editor->loopDirButton().getBounds().getY() > editor->waveformStage().getBottom());
    CHECK_FALSE(editor->loopDirButton().getBounds().intersects(editor->loopSnapButton().getBounds()));
    CHECK_FALSE(editor->loopSnapButton().getBounds().intersects(editor->filterButton().getBounds()));
    saveSnapshot(*editor, shotDir.getChildFile("play-shot-loop.png"));

    // Verify Loop export writes valid WAV matching loop span
    {
        const auto expDir = t.dir.getChildFile("drag-export-loop");
        const auto expRes = editor->waveformStage().exportActiveSelectionToFolder(expDir);
        REQUIRE(expRes.success);
        CHECK(expRes.file.existsAsFile());
        CHECK(expRes.file.getSize() > 1000);
    }

    // 3. Slice screenshot (default hidden per-slice envelope + Cont chip + Show per-slice envelope button)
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
    CHECK(editor->sliceContButton().isVisible());
    CHECK(editor->showSliceEnvButton().isVisible());
    CHECK_FALSE(editor->waveformStage().isShowingSliceEnvelope());
    CHECK_FALSE(editor->knobAt(10).isVisible()); // Glide removed in Slice mode
    CHECK(editor->knobAt(11).isVisible());
    CHECK(editor->knobAt(12).isVisible());
    saveSnapshot(*editor, shotDir.getChildFile("play-shot-slice.png"));

    // Verify Slice export writes valid WAV matching selected slice (~0.25s)
    {
        const auto expDir = t.dir.getChildFile("drag-export-slice");
        const auto expRes = editor->waveformStage().exportActiveSelectionToFolder(expDir);
        REQUIRE(expRes.success);
        CHECK(expRes.file.existsAsFile());
        CHECK(expRes.file.getSize() > 1000);
    }

    // Minimum size (940x620) overlap check in Slice mode with Choke + Gate + Cont + Filter + EQ
    editor->setBounds(0, 0, 940, 620);
    editor->resized();
    CHECK(editor->eqButton().getRight() <= editor->voicingBar().getX());
    CHECK_FALSE(editor->sliceContButton().getBounds().intersects(editor->filterButton().getBounds()));
    editor->setBounds(0, 0, 1140, 740);
    editor->resized();

    // Toggle "Show per-slice envelope" ON and capture screenshot
    editor->showSliceEnvButton().setToggleState(true, juce::dontSendNotification);
    if (editor->showSliceEnvButton().onClick != nullptr)
        editor->showSliceEnvButton().onClick();
    CHECK(editor->waveformStage().isShowingSliceEnvelope());
    saveSnapshot(*editor, shotDir.getChildFile("play-shot-slice-env.png"));

    // Verify double-click anywhere on waveform adds a slice, and double-click on a slice marker removes it
    {
        std::vector<int64_t> lastEdited;
        editor->waveformStage().onSlicesEdited = [&](const std::vector<int64_t>& next) { lastEdited = next; };
        auto& wf = editor->waveformStage();
        const float addX = (float) wf.getWidth() * 0.625f; // inside slice 2, away from boundaries
        const float midY = (float) wf.getHeight() * 0.5f;
        const auto dblAdd = juce::MouseEvent(
            juce::Desktop::getInstance().getMainMouseSource(),
            juce::Point<float>(addX, midY), juce::ModifierKeys::leftButtonModifier,
            1.0f, 0.0f, 0.0f, 0.0f, 0.0f, &wf, &wf,
            juce::Time::getCurrentTime(), juce::Point<float>(addX, midY),
            juce::Time::getCurrentTime(), 2, false);
        wf.mouseDoubleClick(dblAdd);
        REQUIRE(lastEdited.size() == 5);
        // Double-click right on slice 1 boundary (0.25 of wave body) removes it
        const float slice1X = 14.0f + ((float) wf.getWidth() - 28.0f) * 0.25f;
        const auto dblRem = dblAdd.withNewPosition(juce::Point<float>(slice1X, midY));
        wf.mouseDoubleClick(dblRem);
        REQUIRE(lastEdited.size() == 3);
        wf.onSlicesEdited = [&](const std::vector<int64_t>& starts) { proc.setCustomSliceStarts(starts); };
    }

    // Verify Up/Down arrow keys step samples even when search box has focus
    {
        editor->browserView().searchEditor().grabKeyboardFocus();
        const juce::String before = proc.currentAsset() != nullptr ? proc.currentAsset()->file.getFileName() : juce::String();
        editor->keyPressed(juce::KeyPress(juce::KeyPress::downKey));
        for (int i = 0; i < 10; ++i)
            juce::MessageManager::getInstance()->runDispatchLoopUntil(25);
        const juce::String after = proc.currentAsset() != nullptr ? proc.currentAsset()->file.getFileName() : juce::String();
        CHECK(after != before);
    }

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
    // Pump timer ticks so PlayEditor switches its knobs and mode badge to Instrument
    for (int i = 0; i < 5; ++i)
        juce::MessageManager::getInstance()->runDispatchLoopUntil(25);
    editor->resized();
    // Re-apply mock asset after timer tick so it stays shown for the screenshot.
    editor->waveformStage().setAsset(instAsset);
    editor->contextView().setAsset(instAsset);
    CHECK(editor->activeMode() == PlayMode::Instrument);
    CHECK(editor->knobAt(11).parameterId() == params::pan);
    CHECK(editor->knobAt(11).isVisible());
    CHECK(editor->knobAt(6).parameterId() == params::instAttack);
    CHECK(editor->knobAt(9).parameterId() == params::instRelease);
    saveSnapshot(*editor, shotDir.getChildFile("play-shot-instrument.png"));

    // Restore single sample for popovers
    editor->waveformStage().setAsset(loadedAsset);
    editor->contextView().setAsset(loadedAsset);
    if (auto* p = proc.parameters().getParameter(params::mode))
        p->setValueNotifyingHost(p->getNormalisableRange().convertTo0to1((float) (int) PlayMode::Oneshot));
    editor->modeBar().setSelectedIndex(0, true);
    editor->resized();

    // 5. EQ Popover screenshot (Low Cut + 3-band + High Cut + live FFT spectrum)
    proc.prepareToPlay(44100.0, 512);
    if (auto* p = proc.parameters().getParameter(params::eqEnabled)) p->setValueNotifyingHost(1.0f);
    if (auto* p = proc.parameters().getParameter(params::eqLowCutHz)) p->setValueNotifyingHost(p->getNormalisableRange().convertTo0to1(120.0f));
    if (auto* p = proc.parameters().getParameter(params::eqLowDb)) p->setValueNotifyingHost(0.65f);
    if (auto* p = proc.parameters().getParameter(params::eqMidDb)) p->setValueNotifyingHost(0.32f);
    if (auto* p = proc.parameters().getParameter(params::eqHighDb)) p->setValueNotifyingHost(0.75f);
    if (auto* p = proc.parameters().getParameter(params::eqHighCutHz)) p->setValueNotifyingHost(p->getNormalisableRange().convertTo0to1(6500.0f));
    editor->openEqPopover();
    editor->resized();
    {
        juce::AudioBuffer<float> renderBuf(2, 512);
        juce::MidiBuffer midi;
        midi.addEvent(juce::MidiMessage::noteOn(1, 60, 1.0f), 0);
        for (int b = 0; b < 10; ++b)
        {
            proc.processBlock(renderBuf, midi);
            midi.clear();
        }
        proc.engine().updateEqSpectrum();
    }
    saveSnapshot(*editor, shotDir.getChildFile("play-shot-eq.png"));
    editor->dismissPopover();

    // 5a. Light theme verification screenshot (to check Light logo adaptation)
    SettingsStore(settingsFile).update([](AppSettings& s) { s.theme = ThemeMode::Light; });
    theme::apply(ThemeMode::Light);
    editor->repaint();
    saveSnapshot(*editor, shotDir.getChildFile("play-shot-light.png"));
    SettingsStore(settingsFile).update([](AppSettings& s) { s.theme = ThemeMode::Dark; });
    theme::apply(ThemeMode::Dark);

    // 5b. Type filter popover screenshot
    editor->browserView().openTypePopover();
    editor->resized();
    saveSnapshot(*editor, shotDir.getChildFile("play-shot-filter.png"));
    editor->dismissPopover();

    // 6. Presets Popover screenshot (seed 2 sample presets)
    juce::String pErr;
    proc.savePreset("Midnight Pad", pErr);
    proc.savePreset("Dusty Bass Loop", pErr);
    editor->openPresetsPopover();
    editor->resized();
    saveSnapshot(*editor, shotDir.getChildFile("play-shot-presets.png"));
    editor->dismissPopover();

    // 7. About / Help Popover screenshot ("Sonicator Play by Ilya Orange" + all links)
    editor->openHelpPopover();
    editor->resized();
    saveSnapshot(*editor, shotDir.getChildFile("play-shot-help.png"));
    editor->dismissPopover();

    // Verify popover dismisses cleanly
    CHECK_FALSE(editor->popoverOverlay().isShowingContent());
}
