#include "PreviewPanel.h"
#include "core/spectral/SpectralRender.h"
#include "core/match/MatchPolicy.h"
#include "core/edit/AudioEditWriter.h"
#include "core/audio/SonicatorFormats.h"
#include "ui/shell/ThemedDialogs.h"
#include <cmath>
#include <optional>
#include "core/ableton/AbletonPacks.h"
#include "core/audio/StereoPair.h"
#include "core/audio/SelectionPlayback.h"
#include "ui/shell/Theme.h"
#include <cmath>
namespace sonicator {
int PreviewPanel::getNumRows()
{
    if (engine.isReasonMode()) return (int)engine.reasonPatch().references.size();
    if (engine.isTrackerMode()) return trackerBox.getNumItems();
    return ! engine.isSamplerInstrumentMode() || instrumentSamples.empty() ? 0 : sampleBox.getNumItems() + 1;
}
void PreviewPanel::paintListBoxItem(int row, juce::Graphics& g, int width, int height, bool selected)
{
    if (row < 0 || row >= getNumRows()) return;
    if (selected) g.fillAll(theme::selection);
    if (engine.isReasonMode())
    {
        const auto& ref=engine.reasonPatch().references[(size_t)row];
        g.setColour(ref.isLocal() ? theme::text : theme::muted);
        g.setFont(fonts::font(12));
        g.drawText(ref.name + (ref.isLocal() ? "" : "  ·  "+ref.message),8,0,width-16,height,juce::Justification::centredLeft);
        return;
    }
    const bool tracker = engine.isTrackerMode();
    const auto text = tracker ? trackerBox.getItemText(row)
        : (row == 0 ? juce::String("Head") : sampleBox.getItemText(row - 1));
    bool unavailable = ! tracker && row > 0 && row <= (int) instrumentSamples.size()
        && ! instrumentSamples[(size_t) row - 1].isPlayable();
    if (tracker)
    {
        const int slotIndex = trackerBox.getItemId(row) - 2;
        if (slotIndex >= 0 && slotIndex < (int) engine.trackerSlots().size())
        {
            const auto& slot = engine.trackerSlots()[(size_t) slotIndex];
            unavailable = slot.fmInstrument || slot.error.isNotEmpty();
        }
    }
    g.setColour(unavailable ? juce::Colour(0xffe05a5a) : theme::text);
    g.setFont(juce::FontOptions(tracker ? juce::Font::getDefaultMonospacedFontName() : juce::Font::getDefaultSansSerifFontName(),
                                12.0f, row == 0 ? juce::Font::bold : juce::Font::plain));
    g.drawText(text, 8, 0, width - 16, height, juce::Justification::centredLeft, ! tracker);
}
void PreviewPanel::selectedRowsChanged(int row)
{
    if (syncingSources || row < 0 || row >= getNumRows()) return;
    if (engine.isReasonMode()) { applyReasonReference(row,true); return; }
    if (engine.isTrackerMode())
    {
        const int itemId = trackerBox.getItemId(row);
        if (itemId == 1) applyTrackerWholeSong(true);
        else applyTrackerSample(itemId - 2, true);
    }
    else if (row == 0)
    {
        instrumentHead = true;
        engine.stop();
        midi.setToggleState(engine.setMidiPreview(true), juce::dontSendNotification);
    }
    else
    {
        instrumentHead = false;
        applyInstrumentSample(instrumentSamples[(size_t) row - 1].id, true);
    }
    sourceList.repaint();
}
void PreviewPanel::refreshSourceList()
{
    const juce::ScopedValueSetter<bool> guard(syncingSources, true);
    sourceList.updateContent();
    sourceList.setRowHeight(engine.isTrackerMode() ? 18 : 30);
    int contentWidth = 0;
    if (engine.isTrackerMode())
    {
        const juce::Font font(juce::FontOptions(juce::Font::getDefaultMonospacedFontName(), 12.0f, juce::Font::plain));
        for (const auto& slot : engine.trackerSlots())
            contentWidth = juce::jmax(contentWidth, juce::GlyphArrangement::getStringWidthInt(font, slot.displayText) + 16);
    }
    sourceList.setMinimumContentWidth(contentWidth);
    const int row = engine.isReasonMode() ? engine.selectedReasonReference()
        : engine.isTrackerMode() ? trackerBox.getSelectedItemIndex()
        : (instrumentHead ? 0 : sampleBox.getSelectedItemIndex() + 1);
    if (getNumRows() > 0 && row>=0) sourceList.selectRow(row, true, true);
    else sourceList.deselectAllRows();
    sourceList.setVisible(getNumRows() > 0);
    sampleBox.setVisible(false);
    trackerBox.setVisible(false);
    if (onSourcesChanged) onSourcesChanged();
}
PreviewPanel::PreviewPanel(AudioEngine& audio,const juce::File& cacheFolder,const juce::File& exportFolder)
    : engine(audio),waveform(cacheFolder),exporter(exportFolder),matchFolder(exportFolder.getChildFile("match"))
{
    for (auto* c : std::array<juce::Component*,24>{&waveform, &songProgress, &filename, &time, &formatLine, &play, &stop, &loop, &volume,
                                                   &midi, &skipSilence, &autoPreview, &snap, &clearSelectionButton, &selectionStatus,
                                                   &presetBox, &sampleBox, &rexGate, &rexInfo, &trackerBox, &sampleDragButton,
                                                   &waveformTab, &spectrumTab, &scaleTab})
        addAndMakeVisible(c);
    formatLine.setComponentID("previewFormat");
    formatLine.setFont(studio::captionFont());
    formatLine.setColour(juce::Label::textColourId, theme::muted);
    formatLine.setJustificationType(juce::Justification::centredLeft);
    studio::setCircle(play, true);
    studio::setIcon(play, ActionIcon::play);
    time.setFont(fonts::font(15.0f));
    presetBox.setVisible(false); sampleBox.setVisible(false); rexGate.setVisible(false); rexInfo.setVisible(false);
    trackerBox.setVisible(false); sampleDragButton.setVisible(false); songProgress.setVisible(false);
    addChildComponent(sourceList);
    addChildComponent(reasonInfo);
    reasonInfo.setComponentID("reasonInfo");
    reasonInfo.setFont(fonts::font(12));
    reasonInfo.setJustificationType(juce::Justification::topLeft);
    reasonInfo.setColour(juce::Label::textColourId,theme::text);
    addChildComponent(abletonInfo);
    abletonInfo.setComponentID("abletonInfo");
    abletonInfo.setFont(fonts::font(12));
    abletonInfo.setJustificationType(juce::Justification::centredLeft);
    abletonInfo.setColour(juce::Label::textColourId,theme::muted);
    sourceList.setComponentID("containerSources");
    sourceList.setRowHeight(30);
    songProgress.setComponentID("songProgress");
    songProgress.onSeek = [this](double seconds) { engine.seek(seconds); };
    rexInfo.setFont(fonts::font(12));
    rexInfo.setColour(juce::Label::textColourId,theme::muted);
    rexInfo.setJustificationType(juce::Justification::centredLeft);
    presetBox.setTooltip("Program of the loaded bank (SoundFont preset, or a K2000 program); "
                         "selecting one keeps MIDI Preview active");
    presetBox.onChange = [this]
    {
        const int index = presetBox.getSelectedId() - 1;
        if (index < 0) return;
        withUnsavedEditsConfirmed([this, index](bool proceed)
        {
            if (! proceed)
            {
                presetBox.setSelectedId(engine.isSoundFontMode() ? engine.soundFontPresetIndex() + 1
                                                                 : engine.instrumentProgramIndex() + 1,
                                        juce::dontSendNotification);
                return;
            }
            if (editBuffer.has_value()) discardEdits();
            const bool switched = engine.isSoundFontMode() ? engine.selectSoundFontPreset(index)
                                                           : engine.selectInstrumentProgram(index);
            if (switched)
            {
                filename.setText(loadedFile.getFileName() + "  —  " + engine.instrumentName(),juce::dontSendNotification);
                refreshInstrumentSamples();
            }
            else
                filename.setText(engine.error(),juce::dontSendNotification);
        });
    };
    sampleBox.setComponentID("instrumentSample");
    sampleBox.setTooltip("Audio source used by the selected preset; ordinary Play and waveform use it, MIDI keeps the preset map");
    sampleBox.onChange = [this]
    {
        const int row = sampleBox.getSelectedId() - 1;
        if (row < 0 || row >= (int) instrumentSamples.size()) return;
        const auto id = instrumentSamples[(size_t) row].id;
        withUnsavedEditsConfirmed([this, id](bool proceed)
        {
            if (! proceed)
            {
                sampleBox.setSelectedId(sampleBox.getSelectedItemIndex() + 1, juce::dontSendNotification);
                return;
            }
            if (editBuffer.has_value()) discardEdits();
            applyInstrumentSample(id, true);
        });
    };
    for (auto* box : std::array<StepComboBox*,3>{&presetBox, &sampleBox, &trackerBox})
    {
        box->setWantsKeyboardFocus(true);
        box->setMouseClickGrabsKeyboardFocus(true);
    }
    trackerBox.setComponentID("trackerSample");
    trackerBox.setTooltip("Whole tracker song or one of its source samples; selecting a sample stops the song");
    trackerBox.onChange = [this]
    {
        const int id = trackerBox.getSelectedId();
        if (id <= 0) return;
        withUnsavedEditsConfirmed([this, id](bool proceed)
        {
            if (! proceed)
            {
                trackerBox.setSelectedId(trackerBox.getSelectedItemIndex() + 1, juce::dontSendNotification);
                return;
            }
            if (editBuffer.has_value()) discardEdits();
            if (id == 1) applyTrackerWholeSong(true);
            else applyTrackerSample(id - 2, true);
        });
    };
    sampleDragButton.setComponentID("dragTrackerSample");
    sampleDragButton.setTooltip("Drags the whole selected sample as WAV; preparation runs first if needed");
    sampleDragButton.onDrag = [this]
    {
        if (engine.isDiscMode())
        {
            const auto state = exporter.state();
            const double whole = engine.length();
            if (state.isReady() && std::abs(state.start) < 1.0e-9 && std::abs(state.end - whole) < 1.0e-6)
            {
                juce::StringArray files;
                files.add(state.file.getFullPathName());
                juce::DragAndDropContainer::performExternalDragDropOfFiles(files, false, &sampleDragButton);
                return;
            }
            prepareWholeDiscSample();
            return;
        }
        if (! engine.isTrackerMode() || ! engine.isTrackerSampleSelected()) return;
        const auto state = exporter.state();
        const double whole = engine.length();
        if (state.isReady() && std::abs(state.start) < 1.0e-9 && std::abs(state.end - whole) < 1.0e-6)
        {
            juce::StringArray files;
            files.add(state.file.getFullPathName());
            juce::DragAndDropContainer::performExternalDragDropOfFiles(files, false, &sampleDragButton);
            return;
        }
        prepareWholeTrackerSample();
    };
    sampleDragButton.setWantsKeyboardFocus(false);
    sampleDragButton.setMouseClickGrabsKeyboardFocus(false);
    rexGate.setTooltip("Gate stops a REX2 slice on NoteOff; off lets the slice ring out (one-shot)");    rexGate.onClick = [this]
    {
        engine.setRexGateMode(rexGate.getToggleState());
        if (onSettingsChanged) onSettingsChanged();
    };
    filename.setText("No sample selected",juce::dontSendNotification);
    filename.setFont(fonts::font(14, fonts::Weight::bold));
    time.setColour(juce::Label::textColourId,theme::muted);
    volume.setRange(0,1,0.01); volume.setValue(engine.getVolume(),juce::dontSendNotification);
    volume.setSliderStyle(juce::Slider::LinearHorizontal); volume.setTextBoxStyle(juce::Slider::NoTextBox,false,0,0);
    volume.setTooltip("Preview volume");
    volume.onValueChange = [this] { engine.setVolume((float) volume.getValue()); };
    waveform.onSeek = [this](double p) { engine.seek(p); };
    waveform.onSelectionChanging = [this](selection::Range range) { selectionChanging(range); };
    waveform.onSelectionChanged = [this](selection::Range range) { selectionChanged(range); };
    waveform.onExternalDragRequested = [this] { beginExternalDrag(); };
    waveform.onContextMenu = [this](juce::Point<int> position) { showWaveformMenu(position); };
    waveform.onSpectralMaskChanged = [this] { spectralMaskChanged(); };
    play.onClick = [this] { togglePlayback(); };
    play.setComponentID("previewPlay");
    stop.setComponentID("previewStop");
    stop.onClick = [this] { stopPlayback(); };
    loop.onClick = [this]
    {
        applyTransportLooping();
        // Turning Loop off must take the drag warning away at once: waiting for the next timer tick
        // left "Отключите луп" on screen after the loop it asked about was already gone.
        refreshSelectionStatus();
        if (onSettingsChanged) onSettingsChanged();
    };
    skipSilence.onClick = [this]
    {
        engine.setSkipSilence(skipSilence.getToggleState());
        if (onSettingsChanged) onSettingsChanged();
    };
    skipSilence.setTooltip("Next trigger starts one frame before the first nonzero frame; original audio is unchanged");
    snap.setComponentID("previewSnap");
    snap.setTooltip("Dragged range edges land on the nearest zero crossing, so the cut starts and ends without a click (Z)");
    // On before any settings arrive: a panel built without them still cuts at silence.
    snap.setToggleState(true, juce::dontSendNotification);
    waveform.setSnapToZeroCrossing(true);
    snap.onClick = [this]
    {
        waveform.setSnapToZeroCrossing(snap.getToggleState());
        if (onSettingsChanged) onSettingsChanged();
    };
    midi.setTooltip("16 voices for ordinary files; 128 voices and a 2 s release for instruments and a selected tracker sample. Note 60 = original pitch. Inputs: Audio settings");
    midi.onClick = [this]
    {
        if (! engine.setMidiPreview(midi.getToggleState()))
        { midi.setToggleState(false,juce::dontSendNotification); filename.setText(engine.error(),juce::dontSendNotification); }
        else if (loadedFile != juce::File()) filename.setText(loadedFile.getFileName(),juce::dontSendNotification);
        if (onSettingsChanged) onSettingsChanged();
    };
    autoPreview.onClick = [this] { if (onSettingsChanged) onSettingsChanged(); };
    autoPreview.setComponentID("autoPreview");
    loop.setComponentID("loop");
    midi.setComponentID("midiPreview");
    skipSilence.setComponentID("skipSilence");
    rexGate.setComponentID("rexGate");
    autoPreview.setToggleState(true,juce::dontSendNotification);
    autoPreview.setTooltip("Automatically audition newly selected files, independently of MIDI Preview");
    clearSelectionButton.setComponentID("clearSelection");
    clearSelectionButton.setTooltip("Clear the waveform selection");
    clearSelectionButton.setVisible(false);
    clearSelectionButton.onClick = [this] { clearSpectralSelection(); };
    waveformTab.setComponentID("waveformTab");
    spectrumTab.setComponentID("spectrumTab");
    scaleTab.setComponentID("spectrumScale");
    waveformTab.setTooltip("Draw the waveform of the selected source");
    spectrumTab.setTooltip("Draw a spectrogram of the visible range; selection, zoom and drag stay shared");
    scaleTab.setTooltip("Log or linear frequency scale");
    waveformTab.onClick = [this] { setSpectrumView(false); };
    spectrumTab.onClick = [this] { setSpectrumView(true); };
    scaleTab.onClick = [this] { setSpectrumLogScale(! waveform.spectrumLogScale()); };
    waveformTab.setToggleState(true, juce::dontSendNotification);
    selectionStatus.setComponentID("selectionStatus");
    selectionStatus.setColour(juce::Label::textColourId,theme::muted);
    selectionStatus.setFont(fonts::font(12));
    selectionStatus.setJustificationType(juce::Justification::centredLeft);
    for (auto* button : std::array<juce::Button*,11>{&play,&stop,&loop,&midi,&skipSilence,&autoPreview,&clearSelectionButton,&rexGate,
                                                     &waveformTab,&spectrumTab,&scaleTab})
    {
        button->setWantsKeyboardFocus(false); button->setMouseClickGrabsKeyboardFocus(false);
        auto action = button->onClick;
        button->onClick = [this,action] { if (action) action(); if (onAction) onAction(); };
    }
    volume.setWantsKeyboardFocus(false); volume.setMouseClickGrabsKeyboardFocus(false);
    setComponentID("preview");
    setWantsKeyboardFocus(true); startTimerHz(30);
}
bool PreviewPanel::loadFile(const juce::File& file, bool allowAutoPlay)
{
    if (spectralAudition) endSpectralAudition();
    if (waveform.spectralMask() != nullptr) waveform.clearSpectralMask();
    // A result prepared for the previous file must never be played or dragged for this one.
    clearMatchedPreview (false);
    if (hasUnsavedEdits())
    {
        selectionStatus.setText("Save or discard the current edits first", juce::dontSendNotification);
        return false;
    }
    resetEditSession();
    if (file == loadedFile && file != juce::File() && file.getSize() == loadedSize
        && file.getLastModificationTime().toMilliseconds() == loadedModified) return true;
    // Preview provenance belongs to one loaded file only; never leak it to the next selection.
    abletonInfo.setVisible(false);
    abletonInfo.setText({}, juce::dontSendNotification);
    // A physical L/R pair becomes one stereo source for playback, MIDI and WAV export.
    auto pair = file.hasFileExtension("cmb;repatch;rfl") ? StereoPairResult() : loadStereoPair(file);
    if (pair.paired && pair.ok)
    {
        const auto name = parseStereoName(file.getFileName());
        if (loadDiscSample(file, name.base, pair.audio, false, 0, 0, false, allowAutoPlay))
        {
            loadedSize = file.getSize();
            loadedModified = file.getLastModificationTime().toMilliseconds();
            return true;
        }
    }
    if (pair.paired && pair.error.isNotEmpty())
        selectionStatus.setText(pair.error, juce::dontSendNotification);
    discAudioRef.reset();
    discStem.clear();
    bool success = engine.loadFile(file);
    const bool instrument = success && engine.isSamplerInstrumentMode();
    const bool soundFont = success && engine.isSoundFontMode();
    loadedFile = success ? file : juce::File();
    loadedSize = success ? file.getSize() : 0;
    loadedModified = success ? file.getLastModificationTime().toMilliseconds() : 0;
    const bool rex = success && engine.isRex2Mode();
    const bool tracker = success && engine.isTrackerMode();
    const bool reason = success && engine.isReasonMode();
    reasonInfo.setVisible(reason);
    midi.setEnabled(!reason);
    play.setEnabled(success && !reason);
    if (tracker)
    {
        presetBox.setVisible(false);
        sampleBox.setVisible(false);
        instrumentSamples.clear();
        currentSampleId = invalidSampleId;
        rexGate.setVisible(false);
        rexInfo.setVisible(false);
        trackerBox.setVisible(true);
        fillTrackerChoices();
        if (! engine.trackerHasSong() && engine.isTrackerSampleSelected())
        {
            // A standalone XI has no song overview: show its one source exactly like a selected
            // tracker sample.
            filename.setText(file.getFileName() + "  —  " + engine.trackerInfo().formatName,
                             juce::dontSendNotification);
            applyTrackerSample(engine.selectedTrackerSampleId(), false);
        }
        else
        {
            sampleDragButton.setVisible(false);
            waveform.setFile(juce::File()); // no song overview yet; never show the first sample instead
            waveform.setVisible(false);
            songProgress.setLength(engine.length());
            songProgress.setPosition(engine.position());
            songProgress.setVisible(true);
            filename.setText(file.getFileName() + "  —  " + engine.trackerSongTitle(),
                             juce::dontSendNotification);
            selectionStatus.setText(trackerSummary(), juce::dontSendNotification);
        }
    }
    else if (instrument)
    {
        trackerBox.setVisible(false);
        sampleDragButton.setVisible(false);
        songProgress.setVisible(false);
        waveform.setVisible(true);
        // A bank with more than one program (Kurzweil) gets the same switcher as a SoundFont.
        const bool programs = ! soundFont && engine.instrumentProgramCount() > 1;
        presetBox.clear(juce::dontSendNotification);
        presetBox.setVisible(soundFont || programs);
        if (soundFont)
        {
            for (int i = 0; i < engine.soundFontPresetCount(); ++i)
                presetBox.addItem(engine.soundFontPresetLabel(i), i + 1);
            presetBox.setSelectedId(engine.soundFontPresetIndex() + 1,juce::dontSendNotification);
        }
        else if (programs)
        {
            for (int i = 0; i < engine.instrumentProgramCount(); ++i)
                presetBox.addItem(engine.instrumentProgramLabel(i), i + 1);
            presetBox.setSelectedId(engine.instrumentProgramIndex() + 1,juce::dontSendNotification);
        }
        rexGate.setVisible(false);
        rexInfo.setVisible(false);
        filename.setText(file.getFileName() + "  —  " + engine.instrumentName(),juce::dontSendNotification);
        refreshInstrumentSamples();
    }
    else if (rex)
    {
        trackerBox.setVisible(false);
        sampleDragButton.setVisible(false);
        songProgress.setVisible(false);
        waveform.setVisible(true);
        presetBox.setVisible(false);
        sampleBox.setVisible(false);
        instrumentSamples.clear();
        currentSampleId = invalidSampleId;
        rexGate.setVisible(true);
        rexInfo.setVisible(true);
        rexGate.setToggleState(engine.rexGateMode(),juce::dontSendNotification);
        const int last = engine.rexStartNote() + engine.rexSliceCount() - 1;
        filename.setText(file.getFileName(),juce::dontSendNotification);
        rexInfo.setText(juce::String(engine.rexSliceCount()) + " slices  ·  MIDI "
            + juce::String(engine.rexStartNote()) + "–" + juce::String(last),
            juce::dontSendNotification);
    }
    else
    {
        trackerBox.setVisible(false);
        sampleDragButton.setVisible(false);
        songProgress.setVisible(false);
        waveform.setVisible(true);
        presetBox.setVisible(false);
        sampleBox.setVisible(false);
        instrumentSamples.clear();
        currentSampleId = invalidSampleId;
        rexGate.setVisible(false);
        rexInfo.setVisible(false);
        filename.setText(success ? file.getFileName()
                                 : file.getFileName() + "  —  " + engine.error(),juce::dontSendNotification);
        if (success)
        {
            const auto preview = abletonPreviewInfo(file);
            if (preview.isPreview)
            {
                filename.setText(file.getFileName() + "  —  Ableton Preview", juce::dontSendNotification);
                abletonInfo.setText("Ableton Preview of " + preview.source + " (" + preview.kind
                    + ")  ·  rendered demo audio, not the pack's original sample",
                    juce::dontSendNotification);
                abletonInfo.setVisible(true);
            }
        }
    }
    if (reason)
    {
        const auto& patch=engine.reasonPatch();
        filename.setText(file.getFileName()+"  —  "+patch.name,juce::dontSendNotification);
        const auto text=patch.message + (patch.devices.isEmpty() ? "" : "\n"+patch.devices.joinIntoString(" · "));
        reasonInfo.setText(text,juce::dontSendNotification);
        reasonInfo.setTooltip(text);
        waveform.setFile(juce::File());
        waveform.setVisible(false);
        selectionStatus.setText({},juce::dontSendNotification);
    }
    else if (rex)
    {
        if (auto audio = engine.rexAudio())
        {
            waveform.setPeaks(audio->left, audio->sampleRate, engine.rexSliceStarts());
            waveform.setSpectrogramAudio(rexSpectrogramAudio(audio));
        }
        else
            waveform.setFile(juce::File());
    }
    else if (! instrument && ! tracker)
        waveform.setFile(success ? file : juce::File());
    // The format line is filled here, where the file is already being read, never from the timer.
    sourceFormat = file.getFileExtension().substring(1).toUpperCase();
    sourceRate = sourceChannels = sourceBits = 0;
    if (success && ! instrument && ! tracker && ! rex && ! reason)
    {
        juce::AudioFormatManager formats;
        registerSonicatorFormats(formats);
        std::unique_ptr<juce::AudioFormatReader> reader(formats.createReaderFor(file));
        if (reader != nullptr)
        {
            sourceRate = (int) reader->sampleRate;
            sourceChannels = (int) reader->numChannels;
            sourceBits = (int) reader->bitsPerSample;
        }
    }
    refreshFormatLine();
    time.setText(juce::String(engine.position(),2) + " / " + juce::String(engine.length(),2) + " s",
                 juce::dontSendNotification);
    midi.setToggleState(engine.isMidiPreview(),juce::dontSendNotification);
    resized(); // the tracker/sample selectors appear or disappear with the loaded asset
    instrumentHead = true;
    refreshSourceList();
    if (success) refreshMatch(false, allowAutoPlay);
    const bool matchEnabled = matchControls != nullptr
        && (matchControls->preferences().matchBpm || matchControls->preferences().matchScale);
    const bool matchSuppressesOriginal = matchEnabled
        && (matchApplied || matchBlockMessage.isNotEmpty() || matchPlan.action != MatchAction::bypass);
    if (allowAutoPlay && success && ! soundFont && ! reason && ! matchSuppressesOriginal
        && autoPreview.getToggleState())
        engine.play();
    return success;
}
bool PreviewPanel::applyReasonReference(int index, bool autoPlay)
{
    const bool ok=engine.selectReasonReference(index);
    waveform.setFile(juce::File());
    if (ok)
    {
        if (engine.isRex2Mode())
        {
            if (auto audio=engine.rexAudio())
            {
                waveform.setPeaks(audio->left,audio->sampleRate,engine.rexSliceStarts());
                waveform.setSpectrogramAudio(rexSpectrogramAudio(audio));
            }
        }
        else waveform.setFile(engine.reasonPatch().references[(size_t)index].file);
    }
    waveform.setVisible(ok);
    selectionStatus.setText(ok ? juce::String() : engine.error(),juce::dontSendNotification);
    midi.setEnabled(ok);
    midi.setToggleState(engine.isMidiPreview(),juce::dontSendNotification);
    play.setEnabled(ok);
    if (ok && autoPlay && autoPreview.getToggleState()) engine.play();
    refreshSourceList(); resized();
    return ok;
}
SampleAudioPtr PreviewPanel::rexSpectrogramAudio(const std::shared_ptr<const Rex2Audio>& audio)
{
    if (audio == nullptr) return {};
    if (audio == rexSpectrogramSource && rexSpectrogramSnapshot != nullptr)
        return rexSpectrogramSnapshot;
    auto snapshot = std::make_shared<SampleAudio>();
    snapshot->sampleRate = audio->sampleRate;
    snapshot->channels = audio->right.empty() ? 1 : 2;
    snapshot->frames = (int64_t) audio->left.size();
    snapshot->left = audio->left;
    if (snapshot->channels > 1) snapshot->right = audio->right;
    rexSpectrogramSource = audio;
    rexSpectrogramSnapshot = snapshot;
    return snapshot;
}

void PreviewPanel::refreshInstrumentSamples()
{
    instrumentSamples = engine.instrumentSamples();
    sampleBox.clear(juce::dontSendNotification);
    int selectedRow = 0;
    for (int i = 0; i < (int) instrumentSamples.size(); ++i)
    {
        const auto& descriptor = instrumentSamples[(size_t) i];
        juce::String label = juce::String(i + 1) + ". "
            + (descriptor.name.isNotEmpty() ? descriptor.name : juce::String("Sample"));
        if (! descriptor.zones.empty())
        {
            const auto& zone = descriptor.zones.front();
            label << "  ·  keys " << zone.keyLow << "–" << zone.keyHigh
                  << "  ·  vel " << zone.velocityLow << "–" << zone.velocityHigh;
        }
        if (! descriptor.isPlayable())
            label << "  ·  " << (descriptor.error.isNotEmpty() ? descriptor.error : juce::String("unavailable"));
        sampleBox.addItem(label, i + 1);
        if (descriptor.id == engine.instrumentSampleId()) selectedRow = i;
    }
    sampleBox.setVisible(! instrumentSamples.empty());
    sampleBox.setSelectedId(selectedRow + 1, juce::dontSendNotification);
    currentSampleId = engine.instrumentSampleId();
    if (auto audio = engine.instrumentSampleAudio())
    {
        waveform.setPeaks(audio->left, audio->sampleRate, {});
        waveform.setSpectrogramAudio(audio);
    }
    else
        waveform.setFile(juce::File());
    juce::String midiHint, tips;
    for (const auto& descriptor : instrumentSamples)
    {
        if (descriptor.id == currentSampleId && ! descriptor.zones.empty())
        {
            int lo = 127, hi = 0;
            for (const auto& zone : descriptor.zones) { lo = juce::jmin(lo, zone.keyLow); hi = juce::jmax(hi, zone.keyHigh); }
            midiHint = "  ·  MIDI " + juce::String(lo) + "–" + juce::String(hi);
        }
        tips << descriptor.name << "  keys ";
        for (const auto& zone : descriptor.zones) tips << zone.keyLow << "–" << zone.keyHigh << " ";
        tips << "\n";
    }
    sampleBox.setTooltip(tips.trim());
    refreshSourceList();
    if (loadedFile != juce::File())
        filename.setText(loadedFile.getFileName() + "  —  " + engine.instrumentName() + midiHint,
                         juce::dontSendNotification);
    const auto warnings = engine.instrumentWarnings();
    if (! waveform.selection().valid())
    {
        if (! warnings.isEmpty())
            selectionStatus.setText(warnings.joinIntoString(" · ").substring(0, 180), juce::dontSendNotification);
        else if (engine.lastInstrumentMidiNote() < 0)
            selectionStatus.setText({}, juce::dontSendNotification);
    }
}
bool PreviewPanel::applyInstrumentSample(SampleId id, bool manual)
{
    if (! engine.selectInstrumentSample(id))
    {
        selectionStatus.setText(engine.error(), juce::dontSendNotification);
        return false;
    }
    currentSampleId = id;
    for (int i = 0; i < (int) instrumentSamples.size(); ++i)
        if (instrumentSamples[(size_t) i].id == id)
        {
            sampleBox.setSelectedId(i + 1, juce::dontSendNotification);
            break;
        }
    if (auto audio = engine.instrumentSampleAudio())
    {
        waveform.setPeaks(audio->left, audio->sampleRate, {});
        waveform.setSpectrogramAudio(audio);
    }
    else
        waveform.setFile(juce::File());
    selectionStatus.setText({}, juce::dontSendNotification);
    if (manual && autoPreview.getToggleState())
    {
        engine.seek(0);
        engine.play();
    }
    if (manual) instrumentHead = false;
    refreshSourceList();
    return true;
}
void PreviewPanel::refreshMidiFollow()
{
    if (editBuffer.has_value()) return;
    if (! engine.isSamplerInstrumentMode() || waveform.selection().valid()) return;
    const auto trigger = engine.lastInstrumentTrigger();
    if (! trigger.valid || trigger.generation != engine.instrumentGeneration()
        || trigger.sourceId == currentSampleId) return;
    for (const auto& descriptor : instrumentSamples)
        if (descriptor.id == trigger.sourceId && descriptor.isPlayable())
        {
            applyInstrumentSample(descriptor.id, false);
            return;
        }
}
juce::String PreviewPanel::instrumentSampleStem() const
{
    auto stem = loadedFile.getFileNameWithoutExtension();
    for (const auto& descriptor : instrumentSamples)
        if (descriptor.id == currentSampleId && descriptor.name.isNotEmpty())
        {
            stem << "_" << descriptor.name;
            break;
        }
    return stem;
}

void PreviewPanel::fillTrackerChoices()
{
    trackerBox.clear(juce::dontSendNotification);
    if (engine.trackerHasSong()) trackerBox.addItem("Whole song", 1);
    for (const auto& slot : engine.trackerSlots())
    {
        const auto label = slot.displayText.isNotEmpty() ? slot.displayText : juce::String(" ");
        trackerBox.addItem(label, slot.slot + 2);
    }
    trackerBox.setSelectedId(engine.isTrackerSampleSelected()
                                 ? engine.selectedTrackerSampleId() + 2 : 1,
                             juce::dontSendNotification);
}

juce::String PreviewPanel::trackerSummary() const
{
    const auto& info = engine.trackerInfo();
    juce::String text = engine.trackerSongFormat().isNotEmpty() ? engine.trackerSongFormat()
                                                               : info.formatName;
    if (engine.trackerSongChannels() > 0) text << " · " << engine.trackerSongChannels() << " ch";
    text << " · " << (int) engine.trackerSlots().size() << " sample slots";
    if (engine.length() > 0) text << " · " << juce::String(engine.length(), 1) << " s";
    for (const auto& warning : info.warnings) text << " · " << warning;
    return text.substring(0, 220);
}

juce::String PreviewPanel::trackerSampleSummary() const
{
    const auto& slots = engine.trackerSlots();
    const auto id = engine.selectedTrackerSampleId();
    if (id < 0 || id >= (int) slots.size()) return {};
    const auto& slot = slots[(size_t) id];
    juce::String text = "Sample " + juce::String(id + 1) + ": "
        + (slot.name.isNotEmpty() ? slot.name : juce::String("unnamed"))
        + " · " + juce::String(slot.frames) + " frames"
        + " · " + juce::String(slot.sampleRate) + " Hz"
        + " · " + juce::String(slot.bitsPerSample) + "-bit";
    if (slot.looping)
        text << " · loop " << slot.loopStart << "–" << slot.loopEnd
             << (slot.pingPong ? " ping-pong" : "");
    return text.substring(0, 220);
}

juce::String PreviewPanel::trackerSampleStem() const
{
    const auto id = engine.selectedTrackerSampleId();
    juce::String stem = loadedFile.getFileNameWithoutExtension() + "_s" + juce::String(id + 1);
    const auto& slots = engine.trackerSlots();
    if (id >= 0 && id < (int) slots.size() && slots[(size_t) id].name.isNotEmpty())
        stem << "_" << slots[(size_t) id].name;
    return stem;
}

bool PreviewPanel::applyTrackerSample(SampleId id, bool manual)
{
    if (! engine.selectTrackerSample(id))
    {
        selectionStatus.setText(engine.error(), juce::dontSendNotification);
        return false;
    }
    trackerBox.setSelectedId((int) id + 2, juce::dontSendNotification);
    refreshSourceList();
    currentSampleId = id;
    if (auto audio = engine.trackerSampleAudio())
    {
        waveform.setPeaks(audio->left, audio->sampleRate, {});
        waveform.setSpectrogramAudio(audio);
    }
    else
        waveform.setFile(juce::File());
    sampleDragButton.setVisible(true);
    sampleDragButton.setButtonText("Drag sample");
    songProgress.setVisible(false);
    waveform.setVisible(true);
    resized();
    selectionStatus.setText(trackerSampleSummary(), juce::dontSendNotification);
    if (manual && autoPreview.getToggleState())
    {
        engine.seek(0);
        engine.play();
    }
    return true;
}

bool PreviewPanel::selectTrackerSlot(SampleId id) { return applyTrackerSample(id, true); }

void PreviewPanel::selectTrackerWholeSong() { applyTrackerWholeSong(true); }

void PreviewPanel::applyTrackerWholeSong(bool manual)
{
    if (! engine.selectTrackerWholeSong()) return;
    trackerBox.setSelectedId(1, juce::dontSendNotification);
    refreshSourceList();
    waveform.setFile(juce::File());
    waveform.setVisible(false);
    songProgress.setLength(engine.length());
    songProgress.setPosition(engine.position());
    songProgress.setVisible(true);
    sampleDragButton.setVisible(false);
    resized();
    currentSampleId = invalidSampleId;
    selectionStatus.setText(trackerSummary(), juce::dontSendNotification);
    if (manual && autoPreview.getToggleState()) engine.play();
}

void PreviewPanel::prepareWholeTrackerSample()
{    auto audio = engine.trackerSampleAudio();
    if (audio == nullptr) return;
    const auto stem = trackerSampleStem();
    const double end = audio->sampleRate > 0 ? (double) audio->frames / (double) audio->sampleRate : 0.0;
    exporter.prepare(loadedFile, 0.0, end,
        [audio, stem](const juce::File&, double start, double end, const juce::File& folder,
                      CancelCheck cancel)
        {
            return AudioExporter().exportSampleSelection(*audio, stem, start, end, folder, cancel);
        });
    sampleDragButton.setButtonText("Preparing...");
}

bool PreviewPanel::loadDiscSample(const juce::File& container, const juce::String& stem,
                                  SampleAudioPtr audio, bool looping, int64_t loopStart,
                                  int64_t loopEnd, bool pingPong, bool allowAutoPlay)
{
    if (hasUnsavedEdits())
    {
        selectionStatus.setText("Save or discard the current edits first", juce::dontSendNotification);
        return false;
    }
    resetEditSession();
    if (! engine.setDiscSample(audio, looping, loopStart, loopEnd, pingPong))
    {
        selectionStatus.setText(engine.error(), juce::dontSendNotification);
        return false;
    }
    discAudioRef = std::move(audio);
    reasonInfo.setVisible(false);
    play.setEnabled(true);
    midi.setEnabled(true);
    discStem = stem;
    discLooping = looping;
    discLoopStart = loopStart;
    discLoopEnd = loopEnd;
    loadedFile = container;
    currentSampleId = invalidSampleId;
    presetBox.setSelectedId(0, juce::dontSendNotification);
    sampleBox.setSelectedId(0, juce::dontSendNotification);
    trackerBox.setSelectedId(0, juce::dontSendNotification);
    presetBox.setVisible(false);
    sampleBox.setVisible(false);
    trackerBox.setVisible(false);
    waveform.setPeaks(discAudioRef->left, discAudioRef->sampleRate, {});
    waveform.setSpectrogramAudio(discAudioRef);
    refreshSourceList();
    waveform.setVisible(true);
    songProgress.setVisible(false);
    sampleDragButton.setVisible(true);
    sampleDragButton.setButtonText("Drag sample");
    filename.setText(stem + "  —  " + container.getFileName(), juce::dontSendNotification);
    sourceFormat = container.getFileExtension().substring(1).toUpperCase();
    sourceRate = discAudioRef != nullptr ? (int) discAudioRef->sampleRate : 0;
    sourceChannels = discAudioRef != nullptr ? discAudioRef->channels : 0;
    sourceBits = 0;
    refreshFormatLine();
    resized();
    selectionStatus.setText(discSampleSummary(), juce::dontSendNotification);
    if (allowAutoPlay && autoPreview.getToggleState())
    {
        engine.seek(0);
        engine.play();
    }
    return true;
}

void PreviewPanel::stopPlayback()
{
    matchAutoPlayPending = false;
    if (spectralAudition) endSpectralAudition();
    engine.stop();
}

void PreviewPanel::clearSource()
{
    if (spectralAudition) endSpectralAudition();
    if (waveform.spectralMask() != nullptr) waveform.clearSpectralMask();
    resetEditSession();
    clearMatchedPreview(false);
    engine.stop();
    engine.loadFile(juce::File());
    engine.clearDiscSample();
    discAudioRef.reset();
    discStem.clear();
    exporter.cancel();
    loadedFile = juce::File(); loadedSize = 0; loadedModified = 0;
    sourceFormat.clear(); sourceRate = sourceChannels = sourceBits = 0;
    formatLine.setText({}, juce::dontSendNotification);
    instrumentSamples.clear();
    currentSampleId = invalidSampleId;
    waveform.setFile(juce::File());
    waveform.setVisible(false);
    songProgress.setVisible(false);
    sampleDragButton.setVisible(false);
    sampleDragButton.setButtonText("Drag sample");
    presetBox.setVisible(false);
    sampleBox.setVisible(false);
    trackerBox.setVisible(false);
    rexGate.setVisible(false);
    rexInfo.setVisible(false);
    reasonInfo.setVisible(false);
    abletonInfo.setVisible(false);
    clearSelectionButton.setVisible(false);
    filename.setText("No sample selected", juce::dontSendNotification);
    selectionStatus.setText({}, juce::dontSendNotification);
    resized();
}
void PreviewPanel::clearDiscSource()
{
    if (engine.isReasonMode())
    {
        engine.loadFile(juce::File()); // unload the locally auditioned Reason source too
        loadedFile=juce::File(); loadedSize=0; loadedModified=0;
        reasonInfo.setVisible(false);
        refreshSourceList();
        midi.setEnabled(true);
    }
    engine.clearDiscSample();
    discAudioRef.reset();
    discStem.clear();
    exporter.cancel();
    waveform.setFile(juce::File());
    sampleDragButton.setVisible(false);
    sampleDragButton.setButtonText("Drag sample");
    selectionStatus.setText({}, juce::dontSendNotification);
}

juce::String PreviewPanel::discSampleSummary() const
{
    if (discAudioRef == nullptr || discAudioRef->sampleRate <= 0) return {};
    const double seconds = (double) discAudioRef->frames / (double) discAudioRef->sampleRate;
    return juce::String(discAudioRef->sampleRate) + " Hz  ·  "
        + (discAudioRef->channels == 2 ? "stereo" : "mono") + "  ·  "
        + juce::String(seconds, 3) + " s  ·  source PCM, no transpose";
}

void PreviewPanel::prepareWholeDiscSample()
{
    auto audio = engine.discSampleAudio();
    if (audio == nullptr) return;
    const auto stem = discStem;
    const double end = audio->sampleRate > 0 ? (double) audio->frames / (double) audio->sampleRate : 0.0;
    exporter.prepare(loadedFile, 0.0, end,
        [audio, stem](const juce::File&, double start, double end, const juce::File& folder,
                      CancelCheck cancel)
        {
            return AudioExporter().exportSampleSelection(*audio, stem, start, end, folder, cancel);
        });
    sampleDragButton.setButtonText("Preparing...");
}
void PreviewPanel::applyPersistedSettings(const AppSettings& settings)
{
    autoPreview.setToggleState(settings.autoPreview, juce::dontSendNotification);
    loop.setToggleState(settings.loopPreview, juce::dontSendNotification);
    skipSilence.setToggleState(settings.skipSilence, juce::dontSendNotification);
    engine.setSkipSilence(settings.skipSilence);
    rexGate.setToggleState(settings.rexGate, juce::dontSendNotification);
    engine.setRexGateMode(settings.rexGate);
    midi.setToggleState(settings.midiPreview, juce::dontSendNotification);
    if (! engine.setMidiPreview(settings.midiPreview))
        midi.setToggleState(engine.isMidiPreview(), juce::dontSendNotification);
    applyTransportLooping();
    alwaysOverwrite = settings.alwaysOverwriteOriginalFiles;
    overwriteDisposal = settings.overwriteOriginalDisposal;
    setSnapToZeroCrossing(settings.snapToZeroCrossing, false);
    setSpectrumView(settings.spectrumView, false);
    setSpectrumLogScale(settings.spectrumLogScale, false);
    waveform.setSpectralCacheEnabled(settings.spectralCache);
}

void PreviewPanel::setSpectrumView(bool enabled, bool notify)
{
    waveform.setRenderMode(enabled ? WaveformDisplay::RenderMode::spectrum
                                   : WaveformDisplay::RenderMode::peaks);
    refreshSpectrumTabs();
    if (notify && onSettingsChanged) onSettingsChanged();
}

void PreviewPanel::setSnapToZeroCrossing(bool enabled, bool notify)
{
    snap.setToggleState(enabled, juce::dontSendNotification);
    waveform.setSnapToZeroCrossing(enabled);
    if (notify && onSettingsChanged) onSettingsChanged();
}

void PreviewPanel::setSpectrumLogScale(bool logScale, bool notify)
{
    waveform.setSpectrumLogScale(logScale);
    refreshSpectrumTabs();
    if (notify && onSettingsChanged) onSettingsChanged();
}

void PreviewPanel::refreshSpectrumTabs()
{
    const bool spectrum = spectrumViewEnabled();
    waveformTab.setToggleState(! spectrum, juce::dontSendNotification);
    spectrumTab.setToggleState(spectrum, juce::dontSendNotification);
    scaleTab.setButtonText(waveform.spectrumLogScale() ? "Log" : "Linear");
    scaleTab.setVisible(waveformTab.isVisible() && spectrum);
    const bool source = waveform.isVisible() && waveform.totalLength() > 0;
    waveformTab.setEnabled(source);
    spectrumTab.setEnabled(source && waveform.spectrumAvailable());
    scaleTab.setEnabled(source && waveform.spectrumAvailable());
}

bool PreviewPanel::hasUnsavedEditsFor(const juce::File& file) const
{
    // Only an ordinary-file edit has a target. A decoded disc, instrument or tracker edit has no
    // path and can never be a library Normalize target, so it must not match the loaded container.
    if (! hasUnsavedEdits() || editTarget == juce::File() || file == juce::File()) return false;
    return editTarget.getFullPathName() == file.getFullPathName();
}
void PreviewPanel::selectRange(double start, double end)
{
    waveform.setSelection(selection::orderedRange(start,end,engine.length()));
}
void PreviewPanel::selectionChanged(selection::Range range)
{
    if (waveform.spectralMask() != nullptr)
    {
        // While a spectral mask owns the export, the time range stays a transport control; the
        // mask window is what a MIDI voice may play (the masked fragment on an ordinary file).
        liveRange = range;
        const auto* activeMask = waveform.spectralMask();
        if (! matchApplied)
            engine.setMidiSelection(activeMask->startSeconds, activeMask->endSeconds);
        clearSelectionButton.setVisible(range.valid());
        applyTransportLooping();
        refreshSelectionStatus();
        return;
    }
    if (! range.valid())
    {
        exportPending = false;
        liveRange = {};
        if (! matchApplied) engine.setMidiSelection(0.0, 0.0);
        clearSelectionButton.setVisible(false);
        selectionStatus.setText({},juce::dontSendNotification);
        exporter.cancel();
        applyTransportLooping();
        return;
    }
    selectionChanging(range);
    exportPending = false;
    prepareSelectionExport();
    refreshSelectionStatus();
}
void PreviewPanel::selectionChanging(selection::Range range)
{
    if (! range.valid()) return;
    if (waveform.spectralMask() != nullptr)
    {
        followPlayheadInto(range);
        const auto* activeMask = waveform.spectralMask();
        if (! matchApplied)
            engine.setMidiSelection(activeMask->startSeconds, activeMask->endSeconds);
        applyTransportLooping();
        liveRange = range;
        clearSelectionButton.setVisible(true);
        return;
    }
    // Dragging or resizing while audio runs keeps the playhead at the same relative point inside
    // the window, so the material under it changes with the mouse instead of only at the edges.
    followPlayheadInto(range);
    // Transformed seconds are not original seconds: they never reach the original MIDI sampler.
    if (! matchApplied) engine.setMidiSelection(range.start, range.end);
    applyTransportLooping();
    liveRange = range;
    clearSelectionButton.setVisible(true);
    selectionStatus.setText(juce::String::fromUTF8("Preparing selection…"),juce::dontSendNotification);
    // Exporting on every mouse move would rewrite a WAV per pixel; the timer prepares the final
    // range once the edit settles.
    exportPending = true;
    selectionEditedMs = juce::Time::getMillisecondCounter();
}
void PreviewPanel::followPlayheadInto(selection::Range range)
{
    // While the masked WAV is auditioned, the engine plays the matched transport: seeking the
    // ordinary transport through a time-range drag would fight it.
    if (spectralAudition) return;
    if (! engine.isPlaying() || ! liveRange.valid() || liveRange.length() <= 0) return;
    const auto positionBefore = engine.position();
    if (! selection::contains(liveRange, positionBefore)) return;
    const auto relative = (positionBefore - liveRange.start) / liveRange.length();
    const auto target = range.start + relative * range.length();
    if (std::abs(target - positionBefore) > 0.002) engine.seek(target);
}
selection::Range PreviewPanel::effectiveExportRange() const
{
    if (const auto* mask = waveform.spectralMask())
        return { mask->startSeconds, mask->endSeconds };
    return waveform.selection();
}

bool PreviewPanel::selectionExportMatches(const SelectionExporter::State& state) const
{
    const auto range = effectiveExportRange();
    return range.valid() && std::abs(state.start - range.start) < 1.0e-6
        && std::abs(state.end - range.end) < 1.0e-6 && state.tag == spectralExportTag;
}

SampleAudioPtr PreviewPanel::spectralSourceAudio()
{
    if (engine.isTrackerMode()) return engine.trackerSampleAudio();
    if (engine.isDiscMode()) return engine.discSampleAudio();
    if (engine.isSamplerInstrumentMode()) return engine.instrumentSampleAudio();
    if (engine.isRex2Mode())
    {
        if (auto rex = engine.rexAudio()) return rexSpectrogramAudio(rex);
    }
    return nullptr;
}

juce::String PreviewPanel::spectralSourceStem() const
{
    if (engine.isTrackerMode()) return trackerSampleStem();
    if (engine.isDiscMode()) return discStem;
    if (engine.isSamplerInstrumentMode()) return instrumentSampleStem();
    return loadedFile.getFileNameWithoutExtension();
}

void PreviewPanel::prepareSelectionExport()
{
    const auto range = effectiveExportRange();
    if (! range.valid()) return;
    const auto* activeMask = waveform.spectralMask();
    selectionStatus.setText(juce::String::fromUTF8(activeMask != nullptr
        ? "Preparing spectral selection…" : "Preparing selection…"), juce::dontSendNotification);
    if (activeMask != nullptr)
    {
        if (matchApplied)
        {
            selectionStatus.setText("Read-only matched preview; turn Match off to use the spectrum",
                                    juce::dontSendNotification);
            return;
        }
        const SpectralMask maskCopy = *activeMask;
        const auto tag = spectralExportTag;
        if (auto audio = spectralSourceAudio())
        {
            const auto stem = spectralSourceStem();
            const int bits = audio->bitsPerSample;
            const bool floating = audio->floatingPoint;
            exporter.prepare(loadedFile, range.start, range.end,
                [audio, maskCopy, stem, bits, floating](const juce::File&, double start, double end,
                                                        const juce::File& folder, CancelCheck cancel)
                {
                    return exportSpectralSelection({}, audio, start, end, maskCopy, stem, bits,
                                                   floating, folder, cancel);
                }, tag);
        }
        else if (loadedFile.existsAsFile())
        {
            const auto file = loadedFile;
            const auto stem = loadedFile.getFileNameWithoutExtension();
            exporter.prepare(file, range.start, range.end,
                [file, maskCopy, stem](const juce::File&, double start, double end,
                                       const juce::File& folder, CancelCheck cancel)
                {
                    return exportSpectralSelection(file, {}, start, end, maskCopy, stem, 16, false,
                                                   folder, cancel);
                }, tag);
        }
        else
        {
            exporter.cancel();
        }
        refreshSelectionStatus();
        return;
    }
    if (matchApplied && matchPreparedFile.existsAsFile())
    {
        // Crop the prepared result; no second stretch or pitch shift is applied.
        exporter.prepare(matchPreparedFile, range.start, range.end);
        return;
    }
    if (engine.isTrackerMode())
    {
        // Only a selected tracker sample owns a waveform selection. In whole-song mode the
        // selection controls are irrelevant because the song itself is not exported here.
        if (auto audio = engine.trackerSampleAudio())
        {
            const auto stem = trackerSampleStem();
            exporter.prepare(loadedFile, range.start, range.end,
                [audio, stem](const juce::File&, double start, double end,
                              const juce::File& folder, CancelCheck cancel)
                {
                    return AudioExporter().exportSampleSelection(*audio, stem, start, end, folder, cancel);
                });
        }
        else exporter.cancel();
    }
    else if (engine.isDiscMode())
    {
        // The physical image is the export identity; the virtual entry never becomes a path.
        if (auto audio = engine.discSampleAudio())
        {
            const auto stem = discStem;
            exporter.prepare(loadedFile, range.start, range.end,
                [audio, stem](const juce::File&, double start, double end,
                              const juce::File& folder, CancelCheck cancel)
                {
                    return AudioExporter().exportSampleSelection(*audio, stem, start, end, folder, cancel);
                });
        }
        else exporter.cancel();
    }
    else if (engine.isSamplerInstrumentMode())
    {
        // The selected sample is immutable PCM with no AudioFormatReader. Retaining the shared
        // snapshot keeps the worker safe across bank/preset changes and MIDI-follow updates.
        if (auto audio = engine.instrumentSampleAudio())
        {
            const auto stem = instrumentSampleStem();
            exporter.prepare(loadedFile, range.start, range.end,
                [audio, stem](const juce::File&, double start, double end,
                              const juce::File& folder, CancelCheck cancel)
                {
                    return AudioExporter().exportSampleSelection(*audio, stem, start, end, folder, cancel);
                });
        }
        else exporter.cancel();
    }
    else if (engine.isRex2Mode())
    {
        // REX2 has no AudioFormatReader: render the selected time range from the PCM that the
        // preview already decoded. The shared pointer keeps the samples alive on the worker.
        if (auto audio = engine.rexAudio())
        {
            exporter.prepare(loadedFile, range.start, range.end,
                [audio](const juce::File& source, double start, double end,
                        const juce::File& folder, CancelCheck cancel)
                {
                    return AudioExporter().exportRexSelection(*audio, source, start, end, folder, cancel);
                });
        }
        else exporter.prepare(loadedFile, range.start, range.end);
    }
    else if (engine.isReasonMode() && engine.selectedReasonReference()>=0)
        exporter.prepare(engine.reasonPatch().references[(size_t)engine.selectedReasonReference()].file,range.start,range.end);
    else exporter.prepare(loadedFile,range.start,range.end);
    applyTransportLooping();
    refreshSelectionStatus();
}
void PreviewPanel::refreshSelectionStatus()
{
    if (loopDragBlocked && loop.getToggleState())
    {
        selectionStatus.setText(juce::String::fromUTF8("Отключите луп"), juce::dontSendNotification);
        return;
    }
    const bool spectral = waveform.spectralMask() != nullptr;
    const auto range = effectiveExportRange();
    if (! range.valid())
    {
        if (! spectral) selectionStatus.setText({}, juce::dontSendNotification);
        return;
    }
    const auto preparing = spectral ? juce::String::fromUTF8("Preparing spectral selection…")
                                    : juce::String::fromUTF8("Preparing selection…");
    const auto state = exporter.state();
    if (exportPending || state.status == SelectionExporter::Status::preparing)
    {
        selectionStatus.setText(preparing, juce::dontSendNotification);
        return;
    }
    if (state.status == SelectionExporter::Status::idle)
    {
        selectionStatus.setText({},juce::dontSendNotification);
        return;
    }
    if (! selectionExportMatches(state))
    {
        selectionStatus.setText(preparing, juce::dontSendNotification);
        return;
    }
    if (state.status == SelectionExporter::Status::ready)
        selectionStatus.setText(loop.getToggleState()
            ? (spectral ? "Ready - turn Loop off to drag the spectral selection into a DAW"
                        : "Ready - turn Loop off to drag the selection into a DAW")
            : (spectral ? "Ready - drag the spectral selection into a DAW"
                        : "Ready - drag the selection into a DAW"), juce::dontSendNotification);
    else if (state.status == SelectionExporter::Status::failed)
        selectionStatus.setText(state.error,juce::dontSendNotification);
}
bool PreviewPanel::isSelectionReady() const
{
    const auto state = exporter.state();
    return waveform.selection().valid() && state.isReady() && selectionExportMatches(state);
}
bool PreviewPanel::waitForSelectionPreparation(int timeoutMs)
{
    // A live edit postpones the export until the range settles; an explicit wait asks for it now.
    if (exportPending)
    {
        exportPending = false;
        prepareSelectionExport();
    }
    const bool finished = exporter.waitUntilFinished(timeoutMs);
    refreshSelectionStatus();
    return finished && exporter.state().status != SelectionExporter::Status::preparing;
}
void PreviewPanel::beginExternalDrag()
{
    const auto range = effectiveExportRange();
    // Match owns the drag while it is on: the OS gets the prepared result or nothing, never the
    // original presented as matched audio.
    const bool matchOn = matchControls != nullptr
        && (matchControls->preferences().matchBpm || matchControls->preferences().matchScale);
    if (matchOn && ! matchedPreviewIsCurrent())
    {
        selectionStatus.setText (matchBlockMessage.isNotEmpty() ? matchBlockMessage
                                                              : juce::String::fromUTF8 ("Preparing\xe2\x80\xa6"),
                                 juce::dontSendNotification);
        return;
    }
    if (matchedPreviewIsCurrent() && ! range.valid())
    {
        if (! matchPreparedFile.existsAsFile()) return;
        juce::StringArray files;
        files.add (matchPreparedFile.getFullPathName());
        juce::DragAndDropContainer::performExternalDragDropOfFiles (files, false, &waveform);
        return;
    }
    if (! range.valid()) return;
    if (loop.getToggleState())
    {
        loopDragBlocked = true;
        selectionStatus.setText(juce::String::fromUTF8("Отключите луп"), juce::dontSendNotification);
        return;
    }
    if (exportPending)
    {
        exportPending = false;
        prepareSelectionExport();
    }
    const auto state = exporter.state();
    if (! state.isReady() || ! selectionExportMatches(state))
    {
        selectionStatus.setText(state.status == SelectionExporter::Status::failed
            ? state.error : juce::String::fromUTF8("Preparing selection…"),juce::dontSendNotification);
        return;
    }
    juce::StringArray files;
    files.add(state.file.getFullPathName());
    juce::DragAndDropContainer::performExternalDragDropOfFiles(files,false,&waveform);
}
void PreviewPanel::togglePlayback()
{
    if (engine.isPlaying()) { engine.pause(); return; }
    if (spectralAudition) { engine.play(); return; }
    if (const auto* activeMask = waveform.spectralMask())
    {
        if (matchApplied)
        {
            selectionStatus.setText("Read-only matched preview; turn Match off to audition the spectrum",
                                    juce::dontSendNotification);
            return;
        }
        const auto state = exporter.state();
        if (state.isReady() && selectionExportMatches(state))
        {
            startSpectralAudition(state.file);
            return;
        }
        spectralAutoPlayPending = true;
        exportPending = false;
        prepareSelectionExport();
        return;
    }
    const auto range = waveform.selection();
    if (range.valid()) engine.seek(range.start);
    engine.play();
}
void PreviewPanel::applyTransportLooping()
{
    const bool loopEnabled = loop.getToggleState();
    if (! loopEnabled) loopDragBlocked = false;
    engine.setMidiLooping(loopEnabled);
    waveform.setLoopArmed(loopEnabled);
    if (spectralAudition)
    {
        // The matched transport loops the masked fragment itself; leaving the ordinary selection
        // loop alone keeps the two transports from rebuilding under each other.
        engine.setMatchedLooping(loopEnabled);
        return;
    }
    const auto range = waveform.selection();
    if (range.valid())
    {
        // Ordinary files loop the range inside the transport, sample-accurately and live. Whole-file
        // looping stays off: it would wrap at EOF before the range end. Other preview kinds keep
        // the timer boundary in updateSelectionPlayback().
        engine.setSelectionLoop(loopEnabled, range.start, range.end);
        if (engine.isLooping()) engine.setLooping(false);
    }
    else
    {
        engine.setSelectionLoop(false, 0.0, 0.0);
        if (engine.isLooping() != loopEnabled) engine.setLooping(loopEnabled);
    }
}
void PreviewPanel::updateSelectionPlayback()
{
    if (spectralAudition) return;
    const auto range = waveform.selection();
    if (! range.valid()) return;
    const bool loopWanted = loop.getToggleState();
    if (! engine.isPlaying())
    {
        if (loopWanted && engine.transport().hasStreamFinished())
        {
            engine.seek(range.start);
            engine.play();
        }
        return;
    }
    const auto action = selectionBoundary(engine.position(),range.start,range.end,loopWanted);
    if (action == SelectionBoundary::restart) engine.seek(range.start);
    else if (action == SelectionBoundary::stop) engine.pause();
}
void PreviewPanel::stopAndClearSelection()
{
    if (waveform.spectralMask() != nullptr) waveform.clearSpectralMask();
    if (engine.isSamplerInstrumentMode())
    {
        if (waveform.selection().valid()) clearSelection();
        return;
    }
    if (waveform.selection().valid()) clearSelection();
    stopPlayback();
}

bool PreviewPanel::keyPressed(const juce::KeyPress& k)
{
    // In the window the router owns every binding: a key it did not consume must fall through,
    // never be re-interpreted from this panel's old defaults.
    if (onCommandKey != nullptr) return onCommandKey(k);
    const auto mods = k.getModifiers();
    const bool command = mods.isCommandDown() || mods.isCtrlDown();
    const auto* focused = juce::Component::getCurrentlyFocusedComponent();
    const bool focusHere = focused == this || (focused != nullptr && isParentOf(focused));
    // The table owns both the hint and the working key. Modified commands keep working from
    // anywhere, as before; an unmodified letter or Delete edits audio only while the focus is on
    // the preview or the wave, so the library list and the search field never cut or normalize.
    for (const auto& spec : editCommandTable())
    {
        if (spec.context != CommandContext::waveform) continue;
        if (! editCommandMatches(spec.shortcut, k)
            && ! editCommandMatches(spec.alternateShortcut, k)) continue;
        if (! command && ! focusHere) continue;
        applyEditCommand(spec.action);
        return true;
    }
    if (k.getKeyCode() == juce::KeyPress::spaceKey) { togglePlayback(); return true; }
    if (k.getKeyCode() == juce::KeyPress::leftKey) { engine.seek(engine.position()-1); return true; }
    if (k.getKeyCode() == juce::KeyPress::rightKey) { engine.seek(engine.position()+1); return true; }
    if (k.getKeyCode() == juce::KeyPress::escapeKey)
    {
        if (engine.isSamplerInstrumentMode())
        {
            // Escape lifts the pin; the MIDI instrument keeps sounding. Clear is the same action.
            if (waveform.selection().valid()) clearSelection();
            return true;
        }
        if (waveform.selection().valid()) clearSelection();
        engine.stop();
        return true;
    }
    return false;
}
void PreviewPanel::timerCallback()
{
    // The card is shown and hidden by source loading; keep the tab row in step without making
    // every call site remember it.
    if (laidOutWithTabs != waveform.isVisible())
        resized();
    // Source changes enable the Spectrum chip without going through loadFile in every path.
    refreshSpectrumTabs();
    tickMatch(juce::Time::getMillisecondCounter());
    refreshMidiFollow();
    updateSelectionPlayback();
    // A drag or a wheel gesture publishes live ranges; the WAV export waits until the gesture
    // stops, so a 200 ms drag does not queue hundreds of file writes.
    if (exportPending && juce::Time::getMillisecondCounter() - selectionEditedMs >= 300)
    {
        exportPending = false;
        prepareSelectionExport();
    }
    refreshSelectionStatus();
    if (spectralAutoPlayPending)
    {
        const auto exportState = exporter.state();
        if (exportState.isReady() && selectionExportMatches(exportState))
        {
            spectralAutoPlayPending = false;
            startSpectralAudition(exportState.file);
        }
        else if (exportState.status == SelectionExporter::Status::failed)
            spectralAutoPlayPending = false;
    }
    if (spectralAudition)
    {
        if (const auto* activeMask = waveform.spectralMask())
            waveform.setPosition(activeMask->startSeconds + engine.position());
        else
            waveform.setPosition(engine.position());
    }
    else
    {
        waveform.setPosition(engine.position());
    }
    // MIDI preview follows the same selection Play auditions: the prepared masked fragment, never
    // the untouched source. The engine compares the file and ignores a repeat.
    if (waveform.spectralMask() != nullptr)
    {
        const auto midiState = exporter.state();
        if (midiState.isReady() && selectionExportMatches(midiState))
            engine.setMidiFragment(midiState.file);
    }
    if (songProgress.isVisible())
    {
        songProgress.setLength(engine.length());
        songProgress.setPosition(engine.position());
    }
    if (engine.isRex2Mode() && ! matchApplied) waveform.setActiveSlices(engine.rexActiveSlices());
    // The matched transport counts from the selection start; show the source's own time.
    const auto* auditionMask = spectralAudition ? waveform.spectralMask() : nullptr;
    const auto shownPosition = auditionMask != nullptr
        ? auditionMask->startSeconds + engine.position() : engine.position();
    const auto shownLength = auditionMask != nullptr ? waveformLength() : engine.length();
    time.setText(juce::String(shownPosition,2) + " / " + juce::String(shownLength,2) + " s",juce::dontSendNotification);
    if (! waveform.selection().valid() && engine.isSamplerInstrumentMode())
    {
        const int note = engine.lastInstrumentMidiNote();
        if (note >= 0)
        {
            const int layers = engine.lastInstrumentMidiLayers();
            juce::String range;
            for (const auto& descriptor : instrumentSamples)
                if (descriptor.id == currentSampleId && ! descriptor.zones.empty())
                {
                    int lo = 127, hi = 0;
                    for (const auto& zone : descriptor.zones) { lo = juce::jmin(lo, zone.keyLow); hi = juce::jmax(hi, zone.keyHigh); }
                    range = " (keys " + juce::String(lo) + "–" + juce::String(hi) + ")";
                }
            selectionStatus.setText(layers > 0
                ? "MIDI " + juce::String(note) + "  ·  " + juce::String(layers) + " layer(s) started"
                : "MIDI " + juce::String(note) + "  ·  no zone" + range,
                juce::dontSendNotification);
        }
    }
    if (rexInfo.isVisible() && engine.isRex2Mode())
    {
        const int first = engine.rexStartNote();
        const int last = first + engine.rexSliceCount() - 1;
        const int received = engine.rexLastMidiNote();
        juce::String text = juce::String(engine.rexSliceCount()) + " slices  ·  MIDI "
            + juce::String(first) + "–" + juce::String(last);
        if (received >= 0)
            text += "  ·  last " + juce::String(received)
                  + (received < first || received > last ? " (outside)" : "")
                  + "  ·  voices " + juce::String(engine.rexActiveVoices())
                  + "  ·  vel " + juce::String(engine.rexLastVelocity(),2)
                  + "  ·  mix " + juce::String(engine.rexMixPeak(),3)
                  + "  ·  env " + juce::String(engine.rexFirstEnvelope(),2)
                  + "  ·  pos " + juce::String(engine.rexFirstPosition(),0)
                  + "  ·  out " + juce::String(engine.outputPeak(),3)
                  + "  ·  gain " + juce::String(engine.outputGain(),2)
                  + "  ·  peak " + juce::String(engine.rexDecodedPeak(),2)
                  + "  ·  vol " + juce::String(engine.getVolume(),2);
        if (rexInfo.getText() != text) rexInfo.setText(text,juce::dontSendNotification);
    }
    play.setButtonText(engine.isPlaying() ? "Pause" : "Play");
    studio::setIcon(play, engine.isPlaying() ? ActionIcon::pause : ActionIcon::play);
    if (sampleDragButton.isVisible())
    {
        const auto state = exporter.state();
        const juce::String text = state.status == SelectionExporter::Status::preparing ? "Preparing..."
            : state.status == SelectionExporter::Status::failed ? "Prepare failed" : "Drag sample";
        if (sampleDragButton.getButtonText() != text)
            sampleDragButton.setButtonText(text);
    }
}
void PreviewPanel::lookAndFeelChanged()
{
    time.setColour(juce::Label::textColourId,theme::muted);
    reasonInfo.setColour(juce::Label::textColourId,theme::text);
    abletonInfo.setColour(juce::Label::textColourId,theme::muted);
    selectionStatus.setColour(juce::Label::textColourId,theme::muted);
    formatLine.setColour(juce::Label::textColourId, theme::muted);
    repaint();
}
void PreviewPanel::paint(juce::Graphics& g)
{
    juce::Path background;
    auto bounds = getLocalBounds().toFloat();
    background.addRoundedRectangle(bounds.getX(), bounds.getY(), bounds.getWidth(), bounds.getHeight(),
                                   12.0f, 12.0f, true, true, false, false);
    g.setColour(theme::panel);
    g.fillPath(background);
}
void PreviewPanel::refreshFormatLine()
{
    juce::String kind = sourceFormat;
    if (engine.isTrackerMode()) kind = "Tracker";
    else if (engine.isSamplerInstrumentMode()) kind = "Instrument";
    int rate = sourceRate, channels = sourceChannels;
    if ((rate <= 0 || channels <= 0) && currentEditableAudio() != nullptr)
    {
        const auto audio = currentEditableAudio();
        rate = (int) audio->sampleRate;
        channels = audio->channels;
    }
    else if ((rate <= 0 || channels <= 0) && engine.isRex2Mode())
    {
        if (const auto audio = engine.rexAudio())
        {
            rate = audio->sampleRate;
            channels = audio->channels;
        }
    }
    juce::StringArray parts;
    if (kind.isNotEmpty()) parts.add(kind);
    if (rate > 0) parts.add(juce::String(rate / 1000.0, 1) + " kHz");
    if (channels == 1) parts.add("Mono");
    else if (channels == 2) parts.add("Stereo");
    else if (channels > 2) parts.add(juce::String(channels) + " ch");
    formatLine.setText(parts.joinIntoString(" \xc2\xb7 "), juce::dontSendNotification);
}

void PreviewPanel::resized()
{
    auto r = getLocalBounds().reduced(studio::spacingWide, studio::spacing);
    const int gap = getHeight() >= 160 ? studio::spacingTight : studio::spacingUnit;

    auto controls = r.removeFromRight(juce::jmin(300, juce::jmax(240, r.getWidth() / 3)));
    r.removeFromRight(studio::spacingWide);

    // Title row. A bank program or a tracker overview takes the right half of it, so the fixed
    // rows below never have to make room for a combo.
    auto title = r.removeFromTop(22);
    juce::Component* selector = presetBox.isVisible() ? static_cast<juce::Component*>(&presetBox)
        : trackerBox.isVisible() ? static_cast<juce::Component*>(&trackerBox) : nullptr;
    // The Waveform / Spectrum tabs close the title row: at the default 156 px panel a row of
    // their own would take a third of the card's height. The scale pill keeps its slot in both
    // modes, so switching never shifts the name or the selector.
    const bool tabs = waveform.isVisible();
    waveformTab.setVisible(tabs);
    spectrumTab.setVisible(tabs);
    if (tabs)
    {
        auto tabArea = title.removeFromRight(74 + 4 + 74 + 4 + 46).reduced(0, 1);
        waveformTab.setBounds(tabArea.removeFromLeft(74));
        tabArea.removeFromLeft(4);
        spectrumTab.setBounds(tabArea.removeFromLeft(74));
        tabArea.removeFromLeft(4);
        scaleTab.setBounds(tabArea.removeFromLeft(46));
        title.removeFromRight(studio::spacingTight);
    }
    else
    {
        waveformTab.setBounds({});
        spectrumTab.setBounds({});
        scaleTab.setBounds({});
    }
    refreshSpectrumTabs();
    if (selector != nullptr)
    {
        selector->setBounds(title.removeFromRight(juce::jmin(220, title.getWidth() / 2)).reduced(0, 1));
        title.removeFromRight(gap);
    }
    else
    {
        presetBox.setBounds({});
        trackerBox.setBounds({});
    }
    sampleBox.setBounds({});
    filename.setBounds(title);
    r.removeFromTop(gap);

    if (abletonInfo.isVisible()) { abletonInfo.setBounds(r.removeFromTop(16)); r.removeFromTop(gap); }
    else abletonInfo.setBounds({});
    if (rexInfo.isVisible()) { rexInfo.setBounds(r.removeFromTop(16)); r.removeFromTop(gap); }
    else rexInfo.setBounds({});
    // The Reason card is the only explanation for a whole unsupported format, so it keeps a row.
    if (reasonInfo.isVisible())
    {
        reasonInfo.setBounds(r.removeFromTop(juce::jmin(80, juce::jmax(24, r.getHeight() / 2))));
        r.removeFromTop(gap);
    }
    else reasonInfo.setBounds({});

    // The selection status belongs under the wave, with the two actions that act on the selection.
    auto selection = r.removeFromBottom(studio::chipSmallHeight);
    r.removeFromBottom(gap);
    if (sampleDragButton.isVisible())
    {
        sampleDragButton.setBounds(selection.removeFromRight(96));
        selection.removeFromRight(studio::spacingTight);
    }
    clearSelectionButton.setBounds(selection.removeFromRight(58));
    selection.removeFromRight(studio::spacingTight);
    selectionStatus.setBounds(selection);
    laidOutWithTabs = waveform.isVisible();
    waveform.setBounds(r);
    songProgress.setBounds(r);

    // Right column: time and format sit with the title row, then the transport is level with the
    // wave window instead of hanging high above it, and the two toggle rows follow underneath.
    auto block = controls.removeFromTop(30);
    time.setBounds(block.removeFromTop(17));
    formatLine.setBounds(block);

    const bool matchRow = matchControls != nullptr && matchControls->isVisible();
    const int matchBlock = matchRow ? PluginMatchControls::preferredHeight + gap : 0;
    const int clusterBelow = 2 * studio::chipSmallHeight + gap + matchBlock;
    int transportTop = waveform.getY() + waveform.getHeight() / 2 - studio::circleButtonSize / 2;
    transportTop = juce::jmax(block.getBottom() + gap, transportTop);
    transportTop = juce::jmin(transportTop, controls.getBottom() - clusterBelow
                                                 - studio::circleButtonSize);
    auto transport = juce::Rectangle<int>(controls.getX(), transportTop, controls.getWidth(),
                                          studio::circleButtonSize);
    play.setBounds(transport.removeFromLeft(studio::circleButtonSize));
    transport.removeFromLeft(studio::spacingTight);
    stop.setBounds(transport.removeFromLeft(studio::iconButtonSize)
                       .withSizeKeepingCentre(studio::iconButtonSize, studio::iconButtonSize));
    transport.removeFromLeft(studio::spacingTight);
    volume.setBounds(transport);
    if (matchRow)
        matchControls->setBounds(controls.getX(), transportTop + studio::circleButtonSize + gap,
                                 controls.getWidth(), PluginMatchControls::preferredHeight);

    // Row A carries Loop, Auto Preview and, in REx mode, the gate; row B the two preview toggles.
    auto rowA = juce::Rectangle<int>(controls.getX(),
                                     transportTop + studio::circleButtonSize + gap + matchBlock,
                                     controls.getWidth(), studio::chipSmallHeight);
    {
        auto row = rowA;
        const int count = rexGate.isVisible() ? 3 : 2;
        const int width = (row.getWidth() - gap * (count - 1)) / count;
        loop.setBounds(row.removeFromLeft(width)); row.removeFromLeft(gap);
        autoPreview.setBounds(row.removeFromLeft(width)); row.removeFromLeft(gap);
        if (rexGate.isVisible()) rexGate.setBounds(row);
        else rexGate.setBounds({});
    }
    {
        auto row = rowA.withY(rowA.getBottom() + gap);
        const int width = (row.getWidth() - 2 * gap) / 3;
        midi.setBounds(row.removeFromLeft(width)); row.removeFromLeft(gap);
        skipSilence.setBounds(row.removeFromLeft(width)); row.removeFromLeft(gap);
        snap.setBounds(row);
    }
}

bool PreviewPanel::sourceIsEditable() const
{
    if (matchApplied) return false;
    if (engine.isReasonMode() || engine.isRex2Mode() || waveform.totalLength() <= 0) return false;
    if (engine.isTrackerMode() && ! engine.isTrackerSampleSelected()) return false;
    if (const auto audio = currentEditableAudio())
        return audio->channels <= 2 && audio->frames > 0 && audio->sampleRate > 0;
    if (engine.isDiscMode() || engine.isSamplerInstrumentMode() || engine.isTrackerMode()) return false;
    if (! loadedFile.existsAsFile()) return false;
    juce::AudioFormatManager formats;
    registerSonicatorFormats(formats);
    std::unique_ptr<juce::AudioFormatReader> reader(formats.createReaderFor(loadedFile));
    return reader != nullptr && reader->numChannels <= 2 && reader->lengthInSamples > 0;
}

SampleAudioPtr PreviewPanel::currentEditableAudio() const
{
    if (engine.isDiscMode()) return engine.discSampleAudio();
    if (engine.isSamplerInstrumentMode()) return engine.instrumentSampleAudio();
    if (engine.isTrackerMode() && engine.isTrackerSampleSelected()) return engine.trackerSampleAudio();
    return nullptr;
}

bool PreviewPanel::sourceIsMono() const
{
    if (editBuffer.has_value()) return editBuffer->channels() == 1;
    if (const auto audio = currentEditableAudio()) return audio->channels == 1;
    if (! loadedFile.existsAsFile()) return false;
    juce::AudioFormatManager formats;
    registerSonicatorFormats(formats);
    std::unique_ptr<juce::AudioFormatReader> reader(formats.createReaderFor(loadedFile));
    return reader != nullptr && reader->numChannels == 1;
}

juce::String PreviewPanel::editingName() const
{
    if (editTarget != juce::File()) return editTarget.getFileName();
    if (editStem.isNotEmpty()) return editStem;
    return filename.getText();
}

bool PreviewPanel::ensureEditBuffer()
{
    if (editBuffer.has_value()) return true;
    if (engine.isReasonMode() || engine.isRex2Mode())
    {
        selectionStatus.setText("This source cannot be edited", juce::dontSendNotification);
        return false;
    }
    if (const auto audio = currentEditableAudio())
    {
        if (audio->channels > 2 || audio->frames <= 0)
        {
            selectionStatus.setText("Editing supports mono and stereo only", juce::dontSendNotification);
            return false;
        }
        edit::FileMarkers markers;
        markers.hasLoop = discLooping && discLoopEnd > discLoopStart;
        markers.loopStart = discLoopStart;
        markers.loopEndExclusive = discLoopEnd;
        for (const auto& descriptor : instrumentSamples)
            if (descriptor.id == currentSampleId && descriptor.looping
                && descriptor.loopEnd > descriptor.loopStart)
            {
                markers.hasLoop = true;
                markers.loopStart = descriptor.loopStart;
                markers.loopEndExclusive = descriptor.loopEnd;
            }
        editBuffer = edit::AudioEditBuffer::fromSampleAudio(*audio, markers);
        editTarget = juce::File();
        editStem = discStem.isNotEmpty() ? discStem
            : engine.isTrackerMode() ? trackerSampleStem() : juce::String();
        if (editStem.isEmpty())
            for (const auto& descriptor : instrumentSamples)
                if (descriptor.id == currentSampleId) editStem = descriptor.name;
        if (editStem.isEmpty()) editStem = loadedFile.getFileNameWithoutExtension();
        if (editStem.isEmpty()) editStem = "Sample";
        return true;
    }
    if (engine.isDiscMode() || engine.isSamplerInstrumentMode() || engine.isTrackerMode()
        || ! loadedFile.existsAsFile())
    {
        selectionStatus.setText("This source cannot be edited", juce::dontSendNotification);
        return false;
    }
    juce::String error;
    auto loaded = edit::AudioEditBuffer::load(loadedFile, error);
    if (! loaded.has_value())
    {
        selectionStatus.setText(error, juce::dontSendNotification);
        return false;
    }
    editBuffer = std::move(*loaded);
    editTarget = loadedFile;
    editStem = loadedFile.getFileNameWithoutExtension();
    return true;
}

void PreviewPanel::afterEditApplied()
{
    if (! editBuffer.has_value()) return;
    const auto snapshot = editBuffer->snapshot();
    engine.setDiscSample(snapshot, false, 0, 0, false);
    waveform.setEditedAudio(snapshot, {});
    waveform.setVisible(true);
    waveform.setSampleRateForZoom(editBuffer->sampleRate());
    const auto length = waveform.totalLength();
    const auto selection = waveform.selection();
    if (selection.valid() && selection.end > length)
        waveform.setSelection({ juce::jmin(selection.start, length), juce::jmin(selection.end, length) });
    const auto stem = editStem;
    const auto identity = editTarget != juce::File() ? editTarget : loadedFile;
    exporter.prepare(identity, 0.0, length,
        [snapshot, stem](const juce::File&, double start, double end, const juce::File& folder,
                         CancelCheck cancel)
        {
            return AudioExporter().exportSampleSelection(*snapshot, stem, start, end, folder, cancel);
        });
    if (clearSelectionAfterEdit) waveform.clearSelection();
    refreshDirtyMark();
    juce::String status = juce::String(waveform.totalLength(), 3) + " s  ·  edited in memory";
    if (checkClipping)
    {
        float peak = 0.0f;
        for (int c = 0; c < editBuffer->channels(); ++c)
            for (const auto sample : editBuffer->channel(c)) peak = juce::jmax(peak, std::abs(sample));
        if (peak > 1.0f) status += "  ·  clipping";
    }
    selectionStatus.setText(status, juce::dontSendNotification);
    clearSelectionAfterEdit = false;
    checkClipping = false;
}

void PreviewPanel::refreshDirtyMark()
{
    const juce::String mark(" \u2022");
    auto text = filename.getText();
    if (text.endsWith(mark)) text = text.dropLastCharacters(mark.length());
    if (hasUnsavedEdits()) text += mark;
    filename.setText(text, juce::dontSendNotification);
}

void PreviewPanel::applyEditCommand(EditCommand command)
{
    // A prepared Match result is read-only: Save, Normalize and edits must return after Match off.
    if (matchApplied)
    {
        selectionStatus.setText("Read-only matched preview; turn Match off to edit", juce::dontSendNotification);
        return;
    }
    switch (command)
    {
        case EditCommand::zoomToFit: waveform.zoomToFit(); return;
        case EditCommand::zoomToSelection: waveform.zoomToSelection(); return;
        case EditCommand::save: saveEdits(); return;
        case EditCommand::undo:
        case EditCommand::redo:
            if (! editBuffer.has_value()) return;
            if (command == EditCommand::undo ? editBuffer->undo() : editBuffer->redo())
                afterEditApplied();
            return;
        case EditCommand::gain:
        {
            auto safe = juce::Component::SafePointer<PreviewPanel>(this);
            dialogs::showPrompt(*this, "Gain", "Decibels (-24 to +24)", "0.0",
                [safe](const juce::String& text)
                {
                    if (safe == nullptr) return;
                    if (! safe->ensureEditBuffer()) return;
                    const auto selection = safe->waveform.selection();
                    edit::EditRequest request;
                    request.operation = edit::EditOperation::gain;
                    request.gainDb = juce::jlimit(-24.0f, 24.0f, text.getFloatValue());
                    if (selection.valid())
                    {
                        const auto rate = (double) safe->editBuffer->sampleRate();
                        request.range = { (int64_t) std::llround(selection.start * rate),
                                          (int64_t) std::llround(selection.end * rate) };
                    }
                    if (safe->editBuffer->apply(request)) safe->afterEditApplied();
                });
            return;
        }
        default: break;
    }

    const auto selection = waveform.selection();
    const bool needsSelection = command == EditCommand::deleteRegion || command == EditCommand::crop
        || command == EditCommand::silence;
    if (needsSelection && ! selection.valid()) return;
    if (! ensureEditBuffer()) return;
    edit::EditRequest request;
    const auto rate = (double) editBuffer->sampleRate();
    if (selection.valid() && rate > 0)
        request.range = { (int64_t) std::llround(selection.start * rate),
                          (int64_t) std::llround(selection.end * rate) };
    switch (command)
    {
        case EditCommand::deleteRegion: request.operation = edit::EditOperation::deleteRegion; break;
        case EditCommand::crop: request.operation = edit::EditOperation::cropToSelection; break;
        case EditCommand::silence: request.operation = edit::EditOperation::silenceRegion; break;
        case EditCommand::reverse: request.operation = edit::EditOperation::reverse; break;
        case EditCommand::fadeIn: request.operation = edit::EditOperation::fadeIn; break;
        case EditCommand::fadeOut: request.operation = edit::EditOperation::fadeOut; break;
        case EditCommand::normalize: request.operation = edit::EditOperation::normalize; break;
        case EditCommand::toMono: request.operation = edit::EditOperation::toMono; break;
        case EditCommand::removeDc: request.operation = edit::EditOperation::removeDcOffset; break;
        case EditCommand::trimSilence: request.operation = edit::EditOperation::trimSilence; break;
        default: return;
    }
    clearSelectionAfterEdit = command == EditCommand::deleteRegion || command == EditCommand::crop
        || command == EditCommand::trimSilence;
    checkClipping = command == EditCommand::gain || command == EditCommand::normalize;
    if (editBuffer->apply(request)) afterEditApplied();
}

juce::PopupMenu PreviewPanel::createWaveformMenu()
{
    const bool editing = editBuffer.has_value();
    const bool editable = editing || sourceIsEditable();
    const bool selection = waveform.selection().valid();
    const bool undo = editing && editBuffer->canUndo();
    const bool redo = editing && editBuffer->canRedo();
    juce::PopupMenu menu;
    // View items keep ids outside the EditCommands table (1..N) so the two catalogues cannot
    // collide. Every edit command below still runs while the spectrum is shown.
    // The toggle goes to the other view. The tick marks the current one.
    const bool spectrum = spectrumViewEnabled();
    menu.addItem(menuShortcuts.item(9001, "Waveform view", spectrum ? "preview.toggleSpectrum" : "").setTicked(!spectrum));
    menu.addItem(menuShortcuts.item(9002, "Spectrum view", spectrum ? "" : "preview.toggleSpectrum").setTicked(spectrum));
    menu.addItem(9003, "Log frequency scale",
                 waveform.spectrumAvailable() && spectrumViewEnabled(),
                 waveform.spectrumLogScale());
    if (spectrumViewEnabled())
    {
        juce::PopupMenu tools;
        tools.addItem(9101, "Time range", true,
                      waveform.selectionTool() == WaveformDisplay::SelectionTool::time);
        tools.addItem(9102, "Rectangle", true,
                      waveform.selectionTool() == WaveformDisplay::SelectionTool::rectangle);
        tools.addItem(9103, "Lasso", true,
                      waveform.selectionTool() == WaveformDisplay::SelectionTool::lasso);
        tools.addItem(9104, "Magic wand", true,
                      waveform.selectionTool() == WaveformDisplay::SelectionTool::wand);
        menu.addSubMenu("Selection tool", tools);
        menu.addItem(9105, "Clear spectral selection", waveform.spectralMask() != nullptr);
    }
    menu.addSeparator();
    int lastGroup = -1;
    for (const auto& spec : editCommandTable())
    {
        if (spec.context != CommandContext::waveform) continue;
        if (lastGroup >= 0 && spec.group != lastGroup) menu.addSeparator();
        lastGroup = spec.group;
        bool enabled = editable;
        switch (spec.action)
        {
            case EditAction::undo: enabled = undo; break;
            case EditAction::redo: enabled = redo; break;
            case EditAction::deleteRegion:
            case EditAction::crop:
            case EditAction::silence: enabled = editable && selection; break;
            case EditAction::zoomToSelection: enabled = selection; break;
            case EditAction::zoomToFit: enabled = waveform.totalLength() > 0; break;
            case EditAction::toMono:
                enabled = editable && waveform.totalLength() > 0 && ! sourceIsMono();
                break;
            case EditAction::save: enabled = hasUnsavedEdits(); break;
            default: break;
        }
        menu.addItem(menuShortcuts.hasRegistry()
            ? menuShortcuts.item(spec.id, spec.label, editCommandId(spec.action), enabled)
            : editCommandMenuItem(spec.action, enabled));
    }
    return menu;
}

void PreviewPanel::showWaveformMenu(juce::Point<int> screenPosition)
{
    auto menu = createWaveformMenu();
    auto safe = juce::Component::SafePointer<PreviewPanel>(this);
    menu.showMenuAsync(juce::PopupMenu::Options().withTargetScreenArea(
                           juce::Rectangle<int>(screenPosition.x, screenPosition.y, 1, 1)),
        [safe](int result)
        {
            if (safe == nullptr || result <= 0) return;
            if (result == 9001) { safe->setSpectrumView(false); return; }
            if (result == 9002) { safe->setSpectrumView(true); return; }
            if (result == 9003) { safe->setSpectrumLogScale(! safe->spectrumLogScale()); return; }
            if (result >= 9101 && result <= 9104)
            {
                safe->waveform.setSelectionTool((WaveformDisplay::SelectionTool) (result - 9101));
                return;
            }
            if (result == 9105) { safe->waveform.clearSpectralMask(); return; }
            if (const auto* spec = findEditCommandById(result))
                safe->applyEditCommand(spec->action);
        });
}

void PreviewPanel::saveEdits(std::function<void(bool)> done)
{
    if (matchApplied)
    {
        selectionStatus.setText("Read-only matched preview; turn Match off to save", juce::dontSendNotification);
        if (done) done(false);
        return;
    }
    if (! hasUnsavedEdits())
    {
        if (done) done(true);
        return;
    }
    const auto name = editingName();
    auto safe = juce::Component::SafePointer<PreviewPanel>(this);
    const bool canOverwrite = editTarget != juce::File() && edit::canOverwriteInPlace(editTarget);
    // The owner asked for one-click saves: with the setting on, a writable original is replaced
    // without a second confirmation. Formats without a writer still go through the copy dialog.
    if (canOverwrite && alwaysOverwrite)
    {
        // A saved preference may skip the Save/Copy question, but never the warning that the
        // replaced original is about to be deleted permanently.
        if (overwriteDisposal == files::DisposalPolicy::DeletePermanently)
        {
            dialogs::showAlert(*this, "Overwrite and delete the original?",
                "This replaces \u201c" + name + "\u201d and deletes the previous copy permanently. "
                "It cannot be recovered through Trash.",
                { { "Overwrite and delete", 1 }, { "Cancel", 0 } },
                [safe, done](int id)
                {
                    if (safe == nullptr) { if (done) done(false); return; }
                    if (id == 1) safe->overwriteEdits(done);
                    else if (done) done(false);
                }, juce::MessageBoxIconType::WarningIcon);
            return;
        }
        overwriteEdits(done);
        return;
    }
    if (canOverwrite)
        dialogs::showAlert(*this, "Save changes to \u201c" + name + "\u201d?", {},
            { { "Overwrite", 1 }, { "Save copy", 2 }, { "Cancel", 0 } },
            [safe, done](int id)
            {
                if (safe == nullptr) { if (done) done(false); return; }
                if (id == 1) safe->overwriteEdits(done);
                else if (id == 2) safe->saveCopyAndSwitch(done);
                else if (done) done(false);
            });
    else
        dialogs::showAlert(*this, "Save changes to \u201c" + name + "\u201d?", {},
            { { "Save copy", 2 }, { "Cancel", 0 } },
            [safe, done](int id)
            {
                if (safe == nullptr) { if (done) done(false); return; }
                if (id == 2) safe->saveCopyAndSwitch(done);
                else if (done) done(false);
            });
}

void PreviewPanel::overwriteEdits(std::function<void(bool)> done)
{
    if (! editBuffer.has_value() || editTarget == juce::File())
    {
        if (done) done(false);
        return;
    }
    const auto result = edit::overwrite(editTarget, *editBuffer, {}, overwriteDisposal);
    if (! result.success)
    {
        selectionStatus.setText(result.error, juce::dontSendNotification);
        if (done) done(false);
        return;
    }
    // The file was saved; only its old copy could not be disposed of.
    if (result.error.isNotEmpty())
        selectionStatus.setText(result.error, juce::dontSendNotification);
    const auto target = editTarget;
    const auto sampleId = editingSampleId;
    editBuffer.reset();
    editTarget = juce::File();
    editStem.clear();
    waveform.clearEditedAudio();
    refreshDirtyMark();
    loadFile(target, false);
    if (onFileSavedInPlace) onFileSavedInPlace(target, sampleId);
    if (done) done(true);
}

void PreviewPanel::saveCopyAndSwitch(std::function<void(bool)> done)
{
    if (! editBuffer.has_value())
    {
        if (done) done(false);
        return;
    }
    const auto source = editTarget != juce::File() ? editTarget : loadedFile;
    const auto stem = editStem.isNotEmpty() ? editStem : source.getFileNameWithoutExtension();
    const auto result = edit::saveCopy(source, stem, *editBuffer);
    if (! result.success)
    {
        selectionStatus.setText(result.error, juce::dontSendNotification);
        if (done) done(false);
        return;
    }
    const auto sampleId = editingSampleId;
    editBuffer.reset();
    editTarget = juce::File();
    editStem.clear();
    waveform.clearEditedAudio();
    refreshDirtyMark();
    loadFile(result.file, false);
    if (onCopySaved) onCopySaved(result.file, sampleId);
    if (done) done(true);
}

void PreviewPanel::saveEditsAsCopyForTest() { saveCopyAndSwitch({}); }
void PreviewPanel::discardEditsForTest() { discardEdits(); }
void PreviewPanel::overwriteEditsForTest() { overwriteEdits({}); }

void PreviewPanel::resetEditSession()
{
    if (! editBuffer.has_value()) return;
    editBuffer.reset();
    editTarget = juce::File();
    editStem.clear();
    waveform.clearEditedAudio();
    refreshDirtyMark();
}

void PreviewPanel::discardEdits()
{
    const auto wasFile = editTarget != juce::File();
    const auto file = loadedFile;
    const auto sampleId = currentSampleId;
    const auto disc = discAudioRef;
    resetEditSession();
    if (wasFile && file.existsAsFile())
    {
        loadedSize = 0; loadedModified = 0;
        loadFile(file, false);
        return;
    }
    if (disc != nullptr)
    {
        engine.setDiscSample(disc, false, 0, 0, false);
        waveform.setPeaks(disc->left, disc->sampleRate, {});
        waveform.setSpectrogramAudio(disc);
        return;
    }
    if (file.existsAsFile())
    {
        loadedSize = 0; loadedModified = 0;
        loadFile(file, false);
        if (sampleId != invalidSampleId) applyInstrumentSample(sampleId, false);
    }
}


#if SONICATOR_ENABLE_MATCH
void PreviewPanel::setPluginMatchContext(PluginMatchContext context)
{
    matchContext = std::move (context);
    if (matchControls == nullptr)
    {
        matchControls = std::make_unique<PluginMatchControls>();
        addAndMakeVisible (*matchControls);
    }
    matchService = std::make_unique<MatchRenderService>();
    matchScheduler = std::make_unique<MatchRequestScheduler>(*matchService);
    appliedMatchPreferences = matchContext->getPreferences ? matchContext->getPreferences()
                                                            : PluginMatchPreferences {};
    matchControls->setPreferences (appliedMatchPreferences, juce::dontSendNotification);
    matchControls->onChange = [this]
    {
        const auto next = matchControls->preferences();
        const bool wasEnabled = appliedMatchPreferences.matchBpm || appliedMatchPreferences.matchScale;
        const bool nowEnabled = next.matchBpm || next.matchScale;
        if (nowEnabled && ! wasEnabled && hasUnsavedEdits())
        {
            // The existing guard decides; Cancel restores the previous flags, sound and selection.
            withUnsavedEditsConfirmed ([safe = juce::Component::SafePointer<PreviewPanel>(this), next] (bool proceed)
            {
                if (safe == nullptr) return;
                if (! proceed)
                {
                    safe->matchControls->setPreferences (safe->appliedMatchPreferences,
                                                         juce::dontSendNotification);
                    return;
                }
                safe->commitMatchPreferences (next);
            });
            return;
        }
        commitMatchPreferences (next);
    };
    matchControls->onTargetChanged = [this] { commitMatchPreferences (matchControls->preferences()); };
    // A block map is a different source: hover stays original and Match belongs to the confirmed
    // selection only.
    refreshMatch (false);
    resized();
}

void PreviewPanel::applyPluginMatchPreferences(const PluginMatchPreferences& preferences)
{
    if (matchControls == nullptr) return;
    appliedMatchPreferences = preferences;
    matchControls->setPreferences (preferences, juce::dontSendNotification);
    matchAutoPlayPending = false; // restoring a project never starts audio
    suppressMatchAutoPlay = true;
    matchActivatedKey.clear();
    refreshMatch (false, false);
    suppressMatchAutoPlay = false;
}

void PreviewPanel::commitMatchPreferences(const PluginMatchPreferences& preferences)
{
    appliedMatchPreferences = preferences;
    if (matchContext && matchContext->setPreferences) matchContext->setPreferences (preferences);
    matchAutoPlayPending = false;
    refreshMatch (false);
}

juce::String PreviewPanel::matchStatusText() const
{
    if (! matchPlan.tempoApplied && ! matchPlan.pitchApplied) return "Ready";
    auto formatBpm = [] (double bpm)
    {
        return std::abs (bpm - std::round (bpm)) < 0.05
            ? juce::String ((int) std::round (bpm)) : juce::String (bpm, 1);
    };
    juce::StringArray parts;
    if (matchPlan.tempoApplied)
        parts.add (formatBpm (matchPlan.sourceBpm) + juce::String::fromUTF8(" \xe2\x86\x92 ") + formatBpm (matchPlan.targetBpm)
                   + " BPM");
    if (matchPlan.pitchApplied)
    {
        juce::String from;
        if (matchSource.keyState == MetadataState::known && matchSource.keyTonic >= 0)
            from = tonicName (matchSource.keyTonic) + " " + matchSource.keyMode;
        const auto to = tonicName (matchPlan.targetTonic) + " " + targetModeName (matchPlan.targetMode);
        const int semitones = (int) std::llround (matchPlan.semitones);
        parts.add ((from.isNotEmpty() ? from + juce::String::fromUTF8(" \xe2\x86\x92 ") : "") + to + " ("
                   + (semitones > 0 ? "+" : "") + juce::String (semitones) + " st)");
    }
    return parts.joinIntoString (juce::String::fromUTF8("  \xc2\xb7  "));
}

void PreviewPanel::tickMatch(juce::uint64 nowMs)
{
    pollMatch();
    if (matchScheduler == nullptr || matchControls == nullptr || ! matchContext) return;
    if (matchControls->preferences().matchBpm)
    {
        const auto tempo = matchContext->hostTempo ? matchContext->hostTempo()
                                                   : plugin::HostTempoValue {};
        if (tempo.revision != lastTempoRevision)
        {
            lastTempoRevision = tempo.revision;
            // publish() moves the revision on every audio block; the plan only changes when the
            // tempo value or its validity does, so a steady tempo never re-queries the catalog.
            if (tempo.valid != matchTempoValid
                || (tempo.valid && std::abs (tempo.bpm - matchTempoBpm) > 1.0e-6))
            {
                // An explicit invalid tempo must invalidate a Ready result, not keep it.
                refreshMatch(true);
            }
        }
    }
    matchScheduler->tick(nowMs);
    // Metadata can change while a result is Ready (re-analysis or a BPM/key edit in another
    // window). The key includes the revision; re-plan when it moved, at a low rate.
    const auto prefs = matchControls->preferences();
    if (! matchDesiredKey.isEmpty() && (prefs.matchBpm || prefs.matchScale)
        && nowMs - lastMatchIdentityCheckMs >= 2000)
    {
        lastMatchIdentityCheckMs = nowMs;
        int64_t size = 0, modified = 0;
        auto source = matchContext->sourceInfo ? matchContext->sourceInfo(loadedFile, size, modified)
                                               : std::nullopt;
        if (! source.has_value() || source->metadataRevision != matchSource.metadataRevision
            || size != matchSourceSize || modified != matchSourceModified)
            refreshMatch(false, false);
    }
}

void PreviewPanel::refreshMatch(bool debounceTempo, bool allowAutoPlay)
{
    if (matchControls == nullptr || matchService == nullptr) return;
    const auto preferences = matchControls->preferences();
    appliedMatchPreferences = preferences;
    if (! preferences.matchBpm && ! preferences.matchScale)
    {
        matchScheduler->cancel();
        clearMatchedPreview (true);
        matchControls->setStatus ({});
        matchDesiredKey.clear();
        matchBlockMessage.clear();
        matchPlan = {};
        return;
    }
    if (engine.isSamplerInstrumentMode() || engine.isTrackerMode() || engine.isDiscMode()
        || engine.isReasonMode() || loadedFile == juce::File()
        || ! matchContext || ! matchContext->sourceInfo)
    {
        matchScheduler->cancel();
        clearMatchedPreview (false);
        matchDesiredKey.clear();
        matchPlan = {};
        matchPlan.action = MatchAction::blocked;
        matchPlan.reason = MatchBlockReason::unsupportedSource;
        matchBlockMessage = "Unsupported source for Match";
        matchControls->setStatus (matchBlockMessage, true);
        return;
    }
    int64_t size = 0, modified = 0;
    auto source = matchContext->sourceInfo (loadedFile, size, modified);
    if (! source.has_value())
    {
        matchScheduler->cancel();
        clearMatchedPreview (false);
        matchDesiredKey.clear();
        matchPlan = {};
        matchPlan.action = MatchAction::blocked;
        matchPlan.reason = MatchBlockReason::unsupportedSource;
        matchBlockMessage = "Unsupported source for Match";
        matchControls->setStatus (matchBlockMessage, true);
        return;
    }
    matchSource = *source;
    matchSourceSize = size;
    matchSourceModified = modified;
    const auto host = matchContext->hostTempo ? matchContext->hostTempo() : plugin::HostTempoValue {};
    matchTempoValid = host.valid;
    matchTempoBpm = host.bpm;
    matchPlan = resolveMatch (matchSource, preferences, host);
    if (matchPlan.action == MatchAction::blocked)
    {
        matchScheduler->cancel();
        clearMatchedPreview (false);
        matchDesiredKey = makeMatchResultKey (matchSource, matchPlan, size, modified);
        matchBlockMessage = matchBlockReasonText (matchPlan.reason);
        matchScheduler->requestBlocked (matchDesiredKey, matchPlan, matchBlockMessage);
        matchControls->setStatus (matchBlockMessage, true);
        return;
    }
    if (! matchPlan.tempoApplied && ! matchPlan.pitchApplied)
    {
        matchScheduler->cancel();
        clearMatchedPreview (false);
        matchDesiredKey.clear();
        matchBlockMessage = matchBlockReasonText (matchPlan.reason);
        matchControls->setStatus (matchBlockMessage, matchBlockMessage.isNotEmpty());
        return;
    }
    const auto key = makeMatchResultKey (matchSource, matchPlan, size, modified);
    // A corrupt file at the plain name is not overwritten; publish the result beside it.
    const auto output = findUsableMatchOutput (key, loadedFile.getFileNameWithoutExtension(),
                                               matchFolder, matchPlan.targetFrames,
                                               matchSource.sampleRate, matchSource.channels);
    matchDesiredKey = key;
    if (matchActivatedKey == key && matchApplied && matchPreparedFile.existsAsFile())
    {
        matchControls->setStatus (matchStatusText());
        return;
    }
    if (output == juce::File())
    {
        matchScheduler->cancel();
        clearMatchedPreview (false);
        matchBlockMessage = "Matched output is corrupt; remove the file under exports/match";
        matchControls->setStatus (matchBlockMessage, true);
        return;
    }
    juce::String validationError;
    if (output.existsAsFile()
        && validateMatchOutput (output, matchPlan.targetFrames, matchSource.sampleRate,
                                matchSource.channels, validationError))
    {
        // A validated, already published result is Ready without another render.
        matchService->cancel();
        MatchRenderService::State cached;
        cached.status = MatchRenderService::Status::ready;
        cached.generation = 0;
        cached.key = key;
        cached.file = output;
        cached.plan = matchPlan;
        activateMatchedPreview (cached);
        return;
    }
    MatchRenderRequest request;
    request.sourceFile = loadedFile;
    request.source = matchSource;
    request.plan = matchPlan;
    request.key = key;
    request.outputFile = output;
    request.sourceSize = size;
    request.sourceModified = modified;
    matchBlockMessage.clear();
    matchControls->setStatus (juce::String::fromUTF8("Preparing\xe2\x80\xa6"));
    // Auto Preview may start the prepared result only if the user has not pressed Stop and the
    // selection is still current; Stop clears this before the render finishes.
    const bool autoAllowed = allowAutoPlay && ! suppressMatchAutoPlay;
    suppressMatchAutoPlay = false;
    matchAutoPlayPending = autoAllowed && autoPreview.getToggleState() && ! engine.isPlaying();
    if (debounceTempo)
        matchScheduler->request (std::move (request), juce::Time::getMillisecondCounter());
    else
        matchService->submit (std::move (request));
}

bool PreviewPanel::waitForMatchedPreview(int timeoutMs)
{
    if (matchService == nullptr) return false;
    if (! matchService->waitUntilFinished (timeoutMs)) return false;
    pollMatch();
    return matchApplied && matchActivatedKey == matchDesiredKey;
}

void PreviewPanel::pollMatch()
{
    if (matchService == nullptr || matchControls == nullptr) return;
    const auto state = matchService->poll();
    if (state.status == MatchRenderService::Status::ready)
    {
        if (state.key == matchDesiredKey) activateMatchedPreview (state);
        return;
    }
    if (state.status == MatchRenderService::Status::failed)
    {
        if (state.key == matchDesiredKey)
        {
            matchControls->setStatus (state.error, true);
            clearMatchedPreview (false);
        }
        return;
    }
    if (state.status == MatchRenderService::Status::blocked || state.status == MatchRenderService::Status::preparing)
    {
        if (state.status == MatchRenderService::Status::preparing) matchControls->setStatus (juce::String::fromUTF8("Preparing\xe2\x80\xa6"));
        return;
    }
}

void PreviewPanel::activateMatchedPreview(const MatchRenderService::State& state)
{
    if (state.file == juce::File() || ! state.file.existsAsFile()) return;
    if (matchActivatedKey == state.key && matchApplied && matchPreparedFile == state.file) return;
    if (spectralAudition) endSpectralAudition();
    if (waveform.spectralMask() != nullptr) waveform.clearSpectralMask();
    if (! engine.setMatchedTransport (state.file))
    {
        matchControls->setStatus ("Matched WAV cannot be played", true);
        return;
    }
    matchPreparedFile = state.file;
    matchActivatedKey = state.key;
    matchApplied = true;
    waveform.setFile (state.file);
    waveform.clearSelection(); // the previous selection lived on the original duration
    engine.setMidiSelection (0.0, 0.0);
    exporter.cancel();
    matchControls->setStatus (matchStatusText());
    refreshFormatLine();
    if (matchAutoPlayPending && autoPreview.getToggleState())
    {
        matchAutoPlayPending = false;
        engine.play();
    }
    else
        matchAutoPlayPending = false;
    refreshSelectionStatus();
    resized();
}

void PreviewPanel::clearMatchedPreview(bool restoreMidiSelection)
{
    if (spectralAudition) endSpectralAudition();
    const bool hadEngineResult = engine.hasMatchedTransport();
    if (matchApplied || hadEngineResult)
    {
        engine.clearMatchedTransport();
        if (matchApplied)
        {
            if (engine.isRex2Mode())
            {
                if (auto audio = engine.rexAudio())
                {
                    waveform.setPeaks(audio->left, audio->sampleRate, engine.rexSliceStarts());
                    waveform.setSpectrogramAudio(rexSpectrogramAudio(audio));
                }
                else
                    waveform.setFile(juce::File());
            }
            else
            {
                waveform.setFile (loadedFile);
            }
        }
        matchApplied = false;
        matchActivatedKey.clear();
        exporter.cancel();
        if (restoreMidiSelection)
        {
            const auto range = waveform.selection();
            if (range.valid()) engine.setMidiSelection (range.start, range.end);
        }
        refreshFormatLine();
        resized();
    }
    matchPreparedFile = juce::File();
}

bool PreviewPanel::matchedPreviewIsCurrent() const
{
    return matchApplied && ! matchDesiredKey.isEmpty() && matchActivatedKey == matchDesiredKey;
}

#else
// A plain application build has no host tempo and no Match renderer; the declarations stay so the
// shared window compiles, but nothing is created or linked.
void PreviewPanel::setPluginMatchContext(PluginMatchContext) {}
void PreviewPanel::applyPluginMatchPreferences(const PluginMatchPreferences&) {}
void PreviewPanel::commitMatchPreferences(const PluginMatchPreferences&) {}
void PreviewPanel::tickMatch(juce::uint64) {}
void PreviewPanel::refreshMatch(bool, bool) {}
void PreviewPanel::pollMatch() {}
void PreviewPanel::activateMatchedPreview(const MatchRenderService::State&) {}
void PreviewPanel::clearMatchedPreview(bool) {}
juce::String PreviewPanel::matchStatusText() const { return {}; }
bool PreviewPanel::waitForMatchedPreview(int) { return false; }
bool PreviewPanel::matchedPreviewIsCurrent() const { return false; }
#endif

void PreviewPanel::withUnsavedEditsConfirmed(std::function<void(bool)> done)
{
    if (! hasUnsavedEdits())
    {
        if (done) done(true);
        return;
    }
    auto safe = juce::Component::SafePointer<PreviewPanel>(this);
    const auto name = editingName();
    dialogs::showAlert(*this, "Unsaved edits", "\u201c" + name + "\u201d has unsaved edits.",
        { { "Save...", 1 }, { "Discard", 2 }, { "Cancel", 0 } },
        [safe, done](int id)
        {
            if (safe == nullptr) { if (done) done(false); return; }
            if (id == 2)
            {
                safe->discardEdits();
                if (done) done(true);
            }
            else if (id == 1)
                safe->saveEdits([done](bool saved) { if (done) done(saved); });
            else if (done) done(false);
        });
}

void PreviewPanel::spectralMaskChanged()
{
    const auto* activeMask = waveform.spectralMask();
    spectralExportTag.clear();
    if (activeMask != nullptr)
        spectralExportTag = "spectral:" + juce::String(activeMask->startSeconds, 6) + ":"
            + juce::String(activeMask->endSeconds, 6) + ":"
            + juce::String(activeMask->maskedCellCount()) + ":"
            + juce::String(activeMask->columns);
    if (spectralAudition) endSpectralAudition();
    spectralAutoPlayPending = false;
    exportPending = false;
    if (activeMask == nullptr)
    {
        exporter.cancel();
        // With the mask gone, MIDI plays the source again, limited by the time range if any.
        engine.setMidiFragment({});
        const auto range = waveform.selection();
        if (! matchApplied)
            engine.setMidiSelection(range.valid() ? range.start : 0.0,
                                    range.valid() ? range.end : 0.0);
        refreshSelectionStatus();
        return;
    }
    // Prepare immediately so the selection can be dragged as soon as it is drawn.
    prepareSelectionExport();
    refreshSelectionStatus();
}

void PreviewPanel::startSpectralAudition(const juce::File& file)
{
    if (! file.existsAsFile()) return;
    if (! engine.setMatchedTransport(file))
    {
        selectionStatus.setText("The spectral selection cannot be played", juce::dontSendNotification);
        return;
    }
    engine.setMatchedLooping(loop.getToggleState());
    spectralAudition = true;
    engine.play();
}

void PreviewPanel::endSpectralAudition()
{
    if (! spectralAudition) return;
    spectralAudition = false;
    engine.clearMatchedTransport();
    if (const auto* activeMask = waveform.spectralMask())
        engine.seek(activeMask->startSeconds);
}

void PreviewPanel::clearSpectralSelection()
{
    if (waveform.spectralMask() != nullptr) waveform.clearSpectralMask();
    clearSelection();
}

bool PreviewPanel::waitForSpectralExport(int timeoutMs)
{
    if (exportPending)
    {
        exportPending = false;
        prepareSelectionExport();
    }
    const bool finished = exporter.waitUntilFinished(timeoutMs);
    refreshSelectionStatus();
    return finished && exporter.state().status != SelectionExporter::Status::preparing;
}
} // namespace sonicator
