#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>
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

void saveSnapshot(juce::Component& comp, const juce::File& file, int trimBottom = 0)
{
    file.getParentDirectory().createDirectory();
    file.deleteFile();
    auto img = comp.createComponentSnapshot(comp.getLocalBounds().withTrimmedBottom(trimBottom), true, 1.0f);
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
    SettingsStore(settingsFile).update([&](AppSettings& s)
    {
        s.favoriteFolders.add(rootDir.getFullPathName());
    });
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
    const auto wav4 = t.wave("Drums/Kicks/Sub_Kick.wav", 65.41, 1, 12000);
    {
        Database db(dbFile, Database::AccessMode::createOrOpen);
        SampleRepository repo(db);
        repo.createTables();
        repo.addRoot(rootDir.getFullPathName());
        auto addRow = [&](const juce::File& f, const juce::String& name, bool star, const juce::String& type, double bpm, int pitchMidi,
                          int bits = 24, double peak = 0.785, double rms = 0.209,
                          double centroid = 2077.18, double rolloff = 2540.92, double flatness = 0.0383)
        {
            SampleRecord r;
            r.filePath = f.getFullPathName();
            r.fileName = name;
            r.format = "WAV";
            r.fileSize = f.getSize();
            r.duration = 1.0;
            r.sampleRate = 44100;
            r.numChannels = 2;
            r.bitsPerSample = bits;
            r.peakLevel = peak;
            r.rmsLevel = rms;
            r.spectralCentroid = centroid;
            r.spectralRolloff = rolloff;
            r.spectralFlatness = flatness;
            r.version = basicFeaturesVersion;
            r.starred = star;
            const auto id = repo.upsert(r);
            if (type.isNotEmpty())
            {
                const auto tagId = repo.createTag(type, 0xffe5a93bu);
                repo.assignTag({ id }, tagId);
            }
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
        addRow(wav4, wav4.getFileName(), false, "Kick", 0.0, 36);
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
    CHECK(editor->modButton().isVisible());
    CHECK(editor->lfoButton().isVisible());
    CHECK(editor->filterButton().isVisible());
    CHECK(editor->eqButton().getBounds().getY() > editor->waveformStage().getBottom());
    CHECK(editor->modButton().getBounds().getY() > editor->waveformStage().getBottom());
    CHECK(editor->lfoButton().getBounds().getY() > editor->waveformStage().getBottom());
    CHECK(editor->filterButton().getBounds().getY() > editor->waveformStage().getBottom());
    CHECK(editor->voicingBar().isVisible());
    CHECK(editor->legatoButton().isVisible());
    CHECK(editor->knobAt(7).parameterId() == params::ampAttack);
    CHECK(editor->knobAt(10).parameterId() == params::ampRelease);
    CHECK(editor->knobAt(11).parameterId() == params::glideMs);
    CHECK(editor->knobAt(12).parameterId() == params::stereoWidth);
    CHECK(editor->knobAt(13).parameterId() == params::pan);
    CHECK(editor->knobAt(14).parameterId() == params::volumeDb);
    CHECK(editor->browserView().showButton().getButtonText() == "Show");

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
    // Oneshot Row 1 has 7 knobs (Start, Rand, Fade In, Fade Out, Pitch, Cutoff, Reso); Row 2 has Glide + Wide + Pan + Level
    CHECK(editor->knobAt(2).parameterId() == params::oneshotFadeIn);
    CHECK(editor->knobAt(3).parameterId() == params::oneshotFadeOut);
    CHECK(editor->knobAt(4).parameterId() == params::tuneSemitones);
    CHECK(editor->knobAt(5).isVisible());
    CHECK(editor->knobAt(6).isVisible());
    CHECK(editor->knobAt(11).isVisible()); // Glide visible in Oneshot
    CHECK(editor->knobAt(12).isVisible()); // Wide visible in Oneshot
    CHECK(editor->waveformStage().a440Button().isVisible());
    saveSnapshot(*editor, shotDir.getChildFile("play-shot-oneshot.png"));

    {
        OneshotMseg mseg;
        mseg.enabled = true;
        mseg.target = ModTarget::Cutoff;
        mseg.curve.count = 4;
        mseg.curve.nodes[0] = {0, 0.1f, 0.5f};
        mseg.curve.nodes[1] = {0.14f, 0.98f, -0.5f};
        mseg.curve.nodes[2] = {0.72f, 0.26f, 0.5f};
        mseg.curve.nodes[3] = {1, 0.5f, 0};
        proc.setMseg(mseg);
        editor->msegButton().setToggleState(true, juce::dontSendNotification);
        editor->waveformStage().setMsegCurve(mseg.curve);
        editor->waveformStage().setMsegEditor(true);
        saveSnapshot(*editor, shotDir.getChildFile("play-shot-mseg.png"), 26); // Omit the machine-specific status path.
        editor->waveformStage().setMsegEditor(false);
        proc.setMseg({});
        editor->msegButton().setToggleState(false, juce::dontSendNotification);
    }

    // Verify Oneshot fade slopes render cleanly when enabled
    {
        if (auto* p = proc.parameters().getParameter(params::oneshotFadeIn)) p->setValueNotifyingHost(0.35f);
        if (auto* p = proc.parameters().getParameter(params::oneshotFadeOut)) p->setValueNotifyingHost(0.45f);
        editor->waveformStage().pollParameterChanges();
        editor->waveformStage().repaint();
        saveSnapshot(*editor, shotDir.getChildFile("play-shot-oneshot-fades.png"));
        if (auto* p = proc.parameters().getParameter(params::oneshotFadeIn)) p->setValueNotifyingHost(0.0f);
        if (auto* p = proc.parameters().getParameter(params::oneshotFadeOut)) p->setValueNotifyingHost(0.0f);
    }

    // Verify Oneshot ADSR curve anchors to Start point when startPos moves
    {
        if (auto* p = proc.parameters().getParameter(params::startPos)) p->setValueNotifyingHost(0.0f);
        const float xAt0 = editor->waveformStage().adsrBoundsForTest().getX();
        if (auto* p = proc.parameters().getParameter(params::startPos)) p->setValueNotifyingHost(0.35f);
        const float xAt35 = editor->waveformStage().adsrBoundsForTest().getX();
        CHECK(xAt35 > xAt0 + 100.0f);
        saveSnapshot(*editor, shotDir.getChildFile("play-shot-oneshot-start-adsr.png"));
        if (auto* p = proc.parameters().getParameter(params::startPos)) p->setValueNotifyingHost(0.08f);
    }

    // 1b. Minimum size (940x620) overlap check & zoomed waveform
    editor->setBounds(0, 0, 940, 620);
    editor->resized();
    editor->waveformStage().setViewRange(0.15, 0.72);
    CHECK(editor->msegButton().isVisible());
    CHECK(editor->msegButton().getRight() <= editor->voicingBar().getX());
    CHECK(editor->lfoButton().getRight() <= editor->voicingBar().getX());
    CHECK_FALSE(editor->filterButton().getBounds().intersects(editor->eqButton().getBounds()));
    CHECK_FALSE(editor->eqButton().getBounds().intersects(editor->modButton().getBounds()));
    CHECK_FALSE(editor->modButton().getBounds().intersects(editor->lfoButton().getBounds()));
    CHECK_FALSE(editor->voicingBar().getBounds().intersects(editor->legatoButton().getBounds()));
    CHECK(editor->legatoButton().getRight() <= editor->contextView().getRight());
    CHECK(editor->knobAt(14).getRight() <= editor->contextView().getX());
    saveSnapshot(*editor, shotDir.getChildFile("play-shot-minsize-zoom.png"));
    editor->waveformStage().resetZoom();
    editor->setBounds(0, 0, 1140, 740);
    editor->resized();

    // 2. Loop screenshot (FL-style crossfade curves + Rand knob + Wide knob)
    if (auto* p = proc.parameters().getParameter(params::loopStart)) p->setValueNotifyingHost(0.18f);
    if (auto* p = proc.parameters().getParameter(params::loopEnd)) p->setValueNotifyingHost(0.84f);
    if (auto* p = proc.parameters().getParameter(params::loopCrossfade)) p->setValueNotifyingHost(0.32f);
    editor->modeBar().setSelectedIndex(1, true);
    editor->resized();
    for (int i = 0; i < 4; ++i)
        juce::MessageManager::getInstance()->runDispatchLoopUntil(20);
    CHECK(editor->loopDirButton().isVisible());
    CHECK(editor->loopSnapButton().isVisible());
    CHECK(editor->knobAt(3).parameterId() == params::startRand);
    CHECK(editor->knobAt(3).isVisible());
    CHECK(editor->knobAt(6).isVisible());
    CHECK(editor->knobAt(12).isVisible()); // Wide visible in Loop
    CHECK(editor->loopDirButton().getBounds().getY() > editor->waveformStage().getBottom());
    CHECK_FALSE(editor->loopDirButton().getBounds().intersects(editor->loopSnapButton().getBounds()));
    CHECK_FALSE(editor->loopSnapButton().getBounds().intersects(editor->filterButton().getBounds()));
    saveSnapshot(*editor, shotDir.getChildFile("play-shot-loop.png"));

    // Verify Loop mode fits cleanly at 940x620 minsize with 7 Row-1 knobs and 8 Row-2 knobs
    editor->setBounds(0, 0, 940, 620);
    editor->resized();
    CHECK(editor->knobAt(6).getRight() <= editor->contextView().getX());
    CHECK(editor->knobAt(14).getRight() <= editor->contextView().getX());
    saveSnapshot(*editor, shotDir.getChildFile("play-shot-loop-minsize.png"));
    editor->setBounds(0, 0, 1140, 740);
    editor->resized();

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
    for (int i = 0; i < 3; ++i)
        CHECK(editor->knobAt(3 + i).getBounds().getCentreX() == editor->knobAt(12 + i).getBounds().getCentreX());
    CHECK_FALSE(editor->knobAt(11).isVisible()); // Glide removed in Slice mode
    CHECK(editor->knobAt(12).isVisible()); // Wide visible in Slice
    CHECK(editor->knobAt(13).isVisible());
    CHECK(editor->knobAt(14).isVisible());
    CHECK_FALSE(editor->waveformStage().a440Button().isVisible());
    saveSnapshot(*editor, shotDir.getChildFile("play-shot-slice.png"));

    // Verify Slice export writes valid WAV matching selected slice (~0.25s)
    {
        const auto expDir = t.dir.getChildFile("drag-export-slice");
        const auto expRes = editor->waveformStage().exportActiveSelectionToFolder(expDir);
        REQUIRE(expRes.success);
        CHECK(expRes.file.existsAsFile());
        CHECK(expRes.file.getSize() > 1000);
    }

    // Minimum size (940x620) overlap check in Slice mode with Choke + Gate + Cont + Filter + EQ + Mod + LFO
    editor->setBounds(0, 0, 940, 620);
    editor->resized();
    CHECK(editor->lfoButton().getRight() <= editor->voicingBar().getX());
    CHECK_FALSE(editor->sliceContButton().getBounds().intersects(editor->filterButton().getBounds()));
    CHECK_FALSE(editor->eqButton().getBounds().intersects(editor->modButton().getBounds()));
    CHECK_FALSE(editor->modButton().getBounds().intersects(editor->lfoButton().getBounds()));
    editor->setBounds(0, 0, 1140, 740);
    editor->resized();

    // Toggle "Show per-slice envelope" ON and capture screenshot
    editor->showSliceEnvButton().setToggleState(true, juce::dontSendNotification);
    if (editor->showSliceEnvButton().onClick != nullptr)
        editor->showSliceEnvButton().onClick();
    CHECK(editor->waveformStage().isShowingSliceEnvelope());
    // Choke ON in Slice mode switches voicing to Mono
    {
        if (auto* mp = proc.parameters().getParameter(params::polyMode)) mp->setValueNotifyingHost(0.0f);
        editor->voicingBar().setSelectedIndex(0, false);
        editor->sliceToggleAButton().setToggleState(false, juce::sendNotificationSync);
        editor->sliceToggleAButton().setToggleState(true, juce::sendNotificationSync);
        CHECK((int) std::lround(proc.parameters().getRawParameterValue(params::polyMode)->load()) == 1);
        CHECK(editor->voicingBar().selectedIndex() == 1);
    }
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
    CHECK(editor->knobAt(12).parameterId() == params::stereoWidth);
    CHECK(editor->knobAt(12).isVisible());
    CHECK(editor->knobAt(13).parameterId() == params::pan);
    CHECK(editor->knobAt(13).isVisible());
    CHECK(editor->knobAt(7).parameterId() == params::instAttack);
    CHECK(editor->knobAt(10).parameterId() == params::instRelease);
    CHECK(editor->waveformStage().a440Button().isVisible());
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

    // 5-mod. Modulation Matrix Popover screenshot (showing active routes, LINK badges, negative bar & inactive Loop target)
    auto setChoice = [&](const char* id, int v)
    {
        if (auto* p = proc.parameters().getParameter(id))
            p->setValueNotifyingHost(p->getNormalisableRange().convertTo0to1((float) v));
    };
    auto setF = [&](const char* id, float v)
    {
        if (auto* p = proc.parameters().getParameter(id))
            p->setValueNotifyingHost(p->getNormalisableRange().convertTo0to1(v));
    };
    setChoice(params::modSlotSrc[2], (int) ModSource::Lfo1);
    setChoice(params::modSlotDst[2], (int) ModTarget::Cutoff);
    setF(params::modSlotAmt[2], 0.65f);
    setChoice(params::modSlotSrc[3], (int) ModSource::ModWheel);
    setChoice(params::modSlotDst[3], (int) ModTarget::Pitch);
    setF(params::modSlotAmt[3], -0.50f);
    setChoice(params::modSlotSrc[4], (int) ModSource::Lfo2);
    setChoice(params::modSlotDst[4], (int) ModTarget::LoopPos); // inactive in Oneshot mode!
    setF(params::modSlotAmt[4], 0.40f);
    setChoice(params::modSlotSrc[5], (int) ModSource::SampleAndHold);
    setChoice(params::modSlotDst[5], (int) ModTarget::Pan);
    setF(params::modSlotAmt[5], 0.75f);
    setChoice(params::modSlotSrc[6], (int) ModSource::ModWheel);
    setChoice(params::modSlotDst[6], (int) ModTarget::Lfo1Depth);
    setF(params::modSlotAmt[6], 0.85f);
    editor->openModPopover();
    editor->resized();
    saveSnapshot(*editor, shotDir.getChildFile("play-shot-mod.png"));
    editor->dismissPopover();

    // 5-gain. Visual waveform gain scaling verification (-12 dB and +6 dB)
    if (auto* p = proc.parameters().getParameter(params::volumeDb))
    {
        p->setValueNotifyingHost(p->getNormalisableRange().convertTo0to1(-12.0f));
        CHECK(editor->waveformStage().visualGainScale() == Catch::Approx(std::pow(10.0f, -12.0f / 20.0f)).margin(0.01f));
        editor->waveformStage().repaint();
        saveSnapshot(*editor, shotDir.getChildFile("play-shot-gain-low.png"));

        p->setValueNotifyingHost(p->getNormalisableRange().convertTo0to1(6.0f));
        CHECK(editor->waveformStage().visualGainScale() == Catch::Approx(std::pow(10.0f, 6.0f / 20.0f)).margin(0.01f));
        editor->waveformStage().repaint();
        saveSnapshot(*editor, shotDir.getChildFile("play-shot-gain-high.png"));

        p->setValueNotifyingHost(p->getNormalisableRange().convertTo0to1(0.0f));
        CHECK(editor->waveformStage().visualGainScale() == Catch::Approx(1.0f).margin(0.01f));
    }

    // 5-lfo. LFO 1 Popover screenshot
    setF(params::lfo1Delay, 0.25f);
    setF(params::lfo1Fade, 0.35f);
    editor->openLfoPopover(0);
    editor->resized();
    saveSnapshot(*editor, shotDir.getChildFile("play-shot-lfo.png"));
    editor->dismissPopover();

    // 5-sh. S&H Popover screenshot
    setF(params::shSmooth, 0.25f);
    editor->openLfoPopover(2);
    editor->resized();
    saveSnapshot(*editor, shotDir.getChildFile("play-shot-lfo-sh.png"));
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

    // 8. Collapsible LIBRARIES & FAVORITES headers (double-click collapses to 26px, second expands)
    {
        auto& libComp = editor->browserView().librariesListComponent();
        auto& favComp = editor->browserView().favoritesListComponent();
        auto& filesComp = editor->browserView().filesListComponent();
        const int expandedFilesH = filesComp.getHeight();
        auto makeDblClick = [](juce::Component& comp)
        {
            const auto pt = juce::Point<float>(60.0f, 12.0f);
            return juce::MouseEvent(
                juce::Desktop::getInstance().getMainMouseSource(),
                pt, juce::ModifierKeys::leftButtonModifier,
                1.0f, 0.0f, 0.0f, 0.0f, 0.0f, &comp, &comp,
                juce::Time::getCurrentTime(), pt, juce::Time::getCurrentTime(), 2, false);
        };

        libComp.mouseDoubleClick(makeDblClick(libComp));
        CHECK(editor->browserView().isLibrariesCollapsed());
        CHECK(libComp.getHeight() == 26);
        CHECK(filesComp.getHeight() > expandedFilesH);

        favComp.mouseDoubleClick(makeDblClick(favComp));
        CHECK(editor->browserView().isFavoritesCollapsed());
        CHECK(favComp.getHeight() == 26);
        saveSnapshot(*editor, shotDir.getChildFile("play-shot-collapsed.png"));

        libComp.mouseDoubleClick(makeDblClick(libComp));
        favComp.mouseDoubleClick(makeDblClick(favComp));
        CHECK_FALSE(editor->browserView().isLibrariesCollapsed());
        CHECK_FALSE(editor->browserView().isFavoritesCollapsed());
        CHECK(libComp.getHeight() > 26);
        CHECK(favComp.getHeight() > 26);

        // Single-click on the disclosure arrow (x=12, y=12) also toggles collapse/expand
        auto makeSingleClick = [](juce::Component& comp, float x, float y)
        {
            const auto pt = juce::Point<float>(x, y);
            return juce::MouseEvent(
                juce::Desktop::getInstance().getMainMouseSource(),
                pt, juce::ModifierKeys::leftButtonModifier,
                1.0f, 0.0f, 0.0f, 0.0f, 0.0f, &comp, &comp,
                juce::Time::getCurrentTime(), pt, juce::Time::getCurrentTime(), 1, false);
        };
        libComp.mouseDown(makeSingleClick(libComp, 12.0f, 12.0f));
        CHECK(editor->browserView().isLibrariesCollapsed());
        libComp.mouseDown(makeSingleClick(libComp, 12.0f, 12.0f));
        CHECK_FALSE(editor->browserView().isLibrariesCollapsed());
        favComp.mouseDown(makeSingleClick(favComp, 12.0f, 12.0f));
        CHECK(editor->browserView().isFavoritesCollapsed());
        favComp.mouseDown(makeSingleClick(favComp, 12.0f, 12.0f));
        CHECK_FALSE(editor->browserView().isFavoritesCollapsed());
    }

    // 8b. FILES badges show ONLY format ("WAV"), never pitch note or BPM
    {
        const int rowCount = editor->browserView().fileRowCountForTest();
        REQUIRE(rowCount >= 3);
        for (int i = 0; i < rowCount; ++i)
            CHECK(editor->browserView().fileBadgeAtForTest(i) == "WAV");
    }

    // 8c. Clicking tag pill in INFO card filters browser to that tag
    {
        editor->contextView().repaint();
        juce::Image dummy(juce::Image::ARGB, editor->contextView().getWidth(), editor->contextView().getHeight(), true);
        juce::Graphics dg(dummy);
        editor->contextView().paint(dg);
        const auto pill = editor->contextView().tagPillBoundsForTest();
        REQUIRE_FALSE(pill.isEmpty());
        const auto pt = pill.getCentre();
        juce::MouseEvent click(
            juce::Desktop::getInstance().getMainMouseSource(),
            pt, juce::ModifierKeys::leftButtonModifier,
            1.0f, 0.0f, 0.0f, 0.0f, 0.0f, &editor->contextView(), &editor->contextView(),
            juce::Time::getCurrentTime(), pt, juce::Time::getCurrentTime(), 1, false);
        editor->contextView().mouseDown(click);
        CHECK(editor->browserView().activeTagIds().size() == 1);
        for (int i = 0; i < 6; ++i)
            juce::MessageManager::getInstance()->runDispatchLoopUntil(20);
        CHECK(editor->browserView().fileRowCountForTest() == 1);
        // Reset filter for following tests
        editor->browserView().setFilters({}, {}, false, {}, {}, {}, {});
        for (int i = 0; i < 6; ++i)
            juce::MessageManager::getInstance()->runDispatchLoopUntil(20);
    }

    // 8d. Expandable folder tree inside FAVORITES
    {
        for (int i = 0; i < 8; ++i)
            juce::MessageManager::getInstance()->runDispatchLoopUntil(20);
        REQUIRE(editor->browserView().favoriteRowCount() == 2); // Starred + Drums
        REQUIRE(editor->browserView().toggleFavoriteFolderExpanded(rootDir.getFullPathName()));
        CHECK(editor->browserView().favoriteRowCount() == 3); // Starred + Drums + Kicks
        saveSnapshot(*editor, shotDir.getChildFile("play-shot-fav-expanded.png"));
        REQUIRE(editor->browserView().toggleFavoriteFolderExpanded(rootDir.getFullPathName()));
        CHECK(editor->browserView().favoriteRowCount() == 2);
    }

    // 8e. Clickable FILES count pill opens display limit popover (100/500/1000/5000/∞)
    {
        editor->browserView().repaint();
        juce::Image dummy(juce::Image::ARGB, editor->browserView().getWidth(), editor->browserView().getHeight(), true);
        juce::Graphics dg(dummy);
        editor->browserView().paintEntireComponent(dg, false);
        const auto pill = editor->browserView().filesCountRectForTest();
        REQUIRE_FALSE(pill.isEmpty());
        auto& filesComp = editor->browserView().filesListComponent();
        const auto localPt = juce::Point<float>((float) (pill.getCentreX() - filesComp.getX()),
                                                (float) (pill.getCentreY() - filesComp.getY()));
        juce::MouseEvent click(
            juce::Desktop::getInstance().getMainMouseSource(),
            localPt, juce::ModifierKeys::leftButtonModifier,
            1.0f, 0.0f, 0.0f, 0.0f, 0.0f, &filesComp, &filesComp,
            juce::Time::getCurrentTime(), localPt, juce::Time::getCurrentTime(), 1, false);
        filesComp.mouseDown(click);
        CHECK(editor->popoverOverlay().isShowingContent());
        saveSnapshot(*editor, shotDir.getChildFile("play-shot-file-limit-popover.png"));
        editor->dismissPopover();

        editor->browserView().setFileLimit(100);
        CHECK(editor->browserView().fileLimit() == 100);
        editor->browserView().setFileLimit(0);
        CHECK(editor->browserView().fileLimit() == 0);
        editor->browserView().setFileLimit(500);
        CHECK(editor->browserView().fileLimit() == 500);
    }

    // 9. Show popover displays only the 5 visibility checkboxes (no UCS categories)
    {
        editor->browserView().openShowPopover();
        editor->resized();
        CHECK(editor->popoverOverlay().isShowingContent());
        saveSnapshot(*editor, shotDir.getChildFile("play-shot-show-filters.png"));
        editor->dismissPopover();
    }

    // 9b. Settings popover shows Theme, Scale, Soft clip checkbox (no duplicate knobs)
    {
        editor->openSettingsPopover();
        editor->resized();
        CHECK(editor->popoverOverlay().isShowingContent());
        saveSnapshot(*editor, shotDir.getChildFile("play-shot-settings.png"));
        editor->dismissPopover();
    }

    // 9c. A440 checkbox toggles engine reference tone
    {
        editor->modeBar().setSelectedIndex(0, true);
        editor->resized();
        CHECK(editor->waveformStage().a440Button().isVisible());
        CHECK_FALSE(proc.engine().isRefToneEnabled());
        editor->waveformStage().a440Button().setToggleState(true, juce::sendNotificationSync);
        CHECK(proc.engine().isRefToneEnabled());
        editor->waveformStage().a440Button().setToggleState(false, juce::sendNotificationSync);
        CHECK_FALSE(proc.engine().isRefToneEnabled());
    }

    // 10. Search syntax works and SearchSyntaxCard opens on F1 and hides on typing
    {
        auto waitQuery = []()
        {
            for (int i = 0; i < 6; ++i)
                juce::MessageManager::getInstance()->runDispatchLoopUntil(20);
        };
        editor->showSearchSyntaxHelp();
        CHECK(editor->isSearchSyntaxCardVisible());
        saveSnapshot(*editor, shotDir.getChildFile("play-shot-syntax-help.png"));
        editor->hideSearchSyntaxHelp();
        CHECK_FALSE(editor->isSearchSyntaxCardVisible());

        // Check SearchSyntaxCard fits cleanly inside minimum window size (940x620)
        editor->setBounds(0, 0, 940, 620);
        editor->resized();
        editor->showSearchSyntaxHelp();
        CHECK(editor->isSearchSyntaxCardVisible());
        saveSnapshot(*editor, shotDir.getChildFile("play-shot-syntax-help-min.png"));
        editor->hideSearchSyntaxHelp();
        editor->setBounds(0, 0, 1140, 740);
        editor->resized();

        // Trigger via F1 key inside search box and hide on typing
        editor->browserView().searchEditor().keyPressed(juce::KeyPress(juce::KeyPress::F1Key));
        CHECK(editor->isSearchSyntaxCardVisible());
        editor->browserView().searchEditor().setText("bpm:115-125", true);
        waitQuery();
        CHECK(editor->browserView().filesListComponent().isVisible());
        editor->browserView().searchEditor().setText("type:Bass", true);
        waitQuery();
        editor->browserView().searchEditor().setText("-Snare", true);
        waitQuery();
        editor->browserView().searchEditor().setText("star:yes", true);
        waitQuery();
        editor->browserView().searchEditor().setText({}, true);
        waitQuery();
        editor->hideSearchSyntaxHelp();
    }

    // Restore the 1s stereo sample (44100 frames) for RMB region & multi-slice tests
    // (the Up/Down arrow test earlier switched the active asset to Tape_Snare_Crack.wav).
    proc.resetToInit();
    proc.requestLoadFile(wav1);
    for (int i = 0; i < 40 && (proc.currentAsset() == nullptr || proc.currentAsset()->file != wav1); ++i)
        juce::MessageManager::getInstance()->runDispatchLoopUntil(25);
    REQUIRE(proc.currentAsset() != nullptr);
    REQUIRE(proc.currentAsset()->file == wav1);
    editor->waveformStage().setAsset(proc.currentAsset());
    editor->contextView().setAsset(proc.currentAsset());
    if (auto* p = proc.parameters().getParameter(params::ampAttack))
        p->setValueNotifyingHost(p->getNormalisableRange().convertTo0to1(0.08f));
    if (auto* p = proc.parameters().getParameter(params::ampDecay))
        p->setValueNotifyingHost(p->getNormalisableRange().convertTo0to1(0.32f));
    if (auto* p = proc.parameters().getParameter(params::ampSustain))
        p->setValueNotifyingHost(p->getNormalisableRange().convertTo0to1(0.62f));
    if (auto* p = proc.parameters().getParameter(params::ampRelease))
        p->setValueNotifyingHost(p->getNormalisableRange().convertTo0to1(0.45f));

    // 11. Right-click drag region selection in Oneshot mode exports trimmed WAV
    {
        editor->modeBar().setSelectedIndex(0, true);
        editor->waveformStage().clearDragSelection();
        editor->resized();
        auto& wf = editor->waveformStage();
        const float bodyX = 14.0f;
        const float bodyW = (float) wf.getWidth() - 28.0f;
        const float yMid = (float) wf.getHeight() * 0.55f;
        const auto downPt = juce::Point<float>(bodyX + bodyW * 0.20f, yMid);
        const auto dragPt = juce::Point<float>(bodyX + bodyW * 0.60f, yMid);
        const auto rmbDown = juce::MouseEvent(
            juce::Desktop::getInstance().getMainMouseSource(),
            downPt, juce::ModifierKeys::rightButtonModifier,
            1.0f, 0.0f, 0.0f, 0.0f, 0.0f, &wf, &wf,
            juce::Time::getCurrentTime(), downPt, juce::Time::getCurrentTime(), 1, false);
        const auto rmbDrag = rmbDown.withNewPosition(dragPt);
        wf.mouseDown(rmbDown);
        wf.mouseDrag(rmbDrag);
        wf.mouseUp(rmbDrag);
        REQUIRE(wf.hasCustomRegionSelection());
        const auto [s0, s1] = wf.customRegionNorm();
        CHECK(s0 == Catch::Approx(0.20).margin(0.03));
        CHECK(s1 == Catch::Approx(0.60).margin(0.03));
        saveSnapshot(*editor, shotDir.getChildFile("play-shot-rmb-select.png"));

        const auto expDir = t.dir.getChildFile("drag-export-rmb-region");
        const auto results = wf.exportActiveSelectionsToFolder(expDir);
        REQUIRE(results.size() == 1);
        REQUIRE(results[0].success);
        CHECK(results[0].file.existsAsFile());
        // ~0.40 s of 44.1 kHz 16-bit stereo is ~70 KB (full 1s is ~176 KB)
        CHECK(results[0].file.getSize() > 30000);
        CHECK(results[0].file.getSize() < 110000);
    }

    // 12. Right-click drag multi-slice selection in Slice mode exports 3 separate WAVs
    {
        std::vector<SliceRegion> multiSlices;
        for (int s = 0; s < 4; ++s)
        {
            SliceRegion sr;
            sr.startFrame = s * 11025;
            sr.endFrame = (s + 1) * 11025;
            sr.envelope = EnvelopeCurve::makeDefaultSlice();
            multiSlices.push_back(sr);
        }
        editor->modeBar().setSelectedIndex(2, true);
        editor->waveformStage().setSlices(multiSlices, 0);
        editor->waveformStage().clearDragSelection();
        editor->resized();

        auto& wf = editor->waveformStage();
        const float bodyX = 14.0f;
        const float bodyW = (float) wf.getWidth() - 28.0f;
        const float yMid = (float) wf.getHeight() * 0.55f;
        // Sweep across slices 1, 2, 3 (centers at 0.375, 0.625, 0.875)
        const auto downPt = juce::Point<float>(bodyX + bodyW * 0.37f, yMid);
        const auto dragPt = juce::Point<float>(bodyX + bodyW * 0.88f, yMid);
        const auto rmbDown = juce::MouseEvent(
            juce::Desktop::getInstance().getMainMouseSource(),
            downPt, juce::ModifierKeys::rightButtonModifier,
            1.0f, 0.0f, 0.0f, 0.0f, 0.0f, &wf, &wf,
            juce::Time::getCurrentTime(), downPt, juce::Time::getCurrentTime(), 1, false);
        const auto rmbDrag = rmbDown.withNewPosition(dragPt);
        wf.mouseDown(rmbDown);
        wf.mouseDrag(rmbDrag);
        wf.mouseUp(rmbDrag);
        REQUIRE(wf.hasMultiSliceSelection());
        const auto [first, last] = wf.selectedSliceRange();
        CHECK(first == 1);
        CHECK(last == 3);
        saveSnapshot(*editor, shotDir.getChildFile("play-shot-slice-multiselect.png"));

        const auto expDir = t.dir.getChildFile("drag-export-multi-slice");
        const auto results = wf.exportActiveSelectionsToFolder(expDir);
        REQUIRE(results.size() == 3);
        for (const auto& r : results)
        {
            REQUIRE(r.success);
            CHECK(r.file.existsAsFile());
            CHECK(r.file.getSize() > 10000);
        }
    }
}
