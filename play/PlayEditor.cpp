#include "play/PlayEditor.h"
#include "play/ui/PlayEqPopover.h"
#include "core/settings/AppSettings.h"
#include "core/smart/KeyNames.h"
#include "ui/shell/AppFonts.h"
#include "ui/shell/DesignTokens.h"
#include "ui/shell/StudioControls.h"
#include <cmath>

namespace sonicator::play {
namespace {

constexpr int kHeaderH = 56;
constexpr int kStatusH = 26;
constexpr int kPad = 12;
constexpr int kSplitterW = 8;

class PresetPopoverContent final : public juce::Component
{
public:
    PresetPopoverContent(PlayProcessor& proc, std::function<void()> closeFn)
        : processor(proc), onClose(std::move(closeFn))
    {
        nameEditor.setTextToShowWhenEmpty("New preset name...", theme::muted);
        nameEditor.setFont(fonts::font(12.0f));
        nameEditor.setIndents(10, 0);
        nameEditor.onReturnKey = [this] { saveCurrent(); };
        addAndMakeVisible(nameEditor);

        saveBtn.setButtonText("Save");
        saveBtn.getProperties().set(studio::properties::chip, 2);
        saveBtn.onClick = [this] { saveCurrent(); };
        addAndMakeVisible(saveBtn);

        initBtn.setButtonText("Init");
        initBtn.getProperties().set(studio::properties::chip, 2);
        initBtn.onClick = [this]
        {
            processor.resetToInit();
            if (onClose != nullptr) onClose();
        };
        addAndMakeVisible(initBtn);

        reload();
    }

    void reload()
    {
        entries = processor.presetStore().list();
        repaint();
    }

    void saveCurrent()
    {
        const auto name = nameEditor.getText().trim();
        if (name.isEmpty()) return;
        juce::String err;
        if (processor.savePreset(name, err))
        {
            nameEditor.clear();
            reload();
        }
    }

    void paint(juce::Graphics& g) override
    {
        g.setFont(fonts::font(10.0f, fonts::Weight::semiBold).withExtraKerningFactor(0.10f));
        g.setColour(theme::muted);
        g.drawText("SONICATOR PLAY PRESETS", 14, 10, getWidth() - 80, 22, juce::Justification::centredLeft);

        const auto listTop = 78;
        g.setColour(theme::line);
        g.drawHorizontalLine(listTop - 1, 10.0f, (float) getWidth() - 10.0f);

        if (entries.empty())
        {
            g.setFont(fonts::font(12.0f));
            g.setColour(theme::muted);
            g.drawText("No saved presets yet", 14, listTop + 12, getWidth() - 28, getHeight() - listTop - 24,
                       juce::Justification::centred);
            return;
        }

        const auto currentName = processor.extraState().presetName;
        for (size_t i = 0; i < entries.size(); ++i)
        {
            const int y = listTop + 6 + (int) i * 32;
            if (y + 30 > getHeight()) break;
            const auto row = juce::Rectangle<int>(8, y, getWidth() - 16, 28).toFloat();
            const bool isHov = ((int) i == hovered);
            const bool isCur = entries[i].name == currentName;
            if (isHov) { g.setColour(theme::hover); g.fillRoundedRectangle(row, 6.0f); }
            else if (isCur) { g.setColour(theme::selection.withAlpha(0.7f)); g.fillRoundedRectangle(row, 6.0f); }

            g.setFont(fonts::font(12.0f, isCur ? fonts::Weight::semiBold : fonts::Weight::regular));
            g.setColour(isCur ? theme::text : theme::text.withAlpha(0.88f));
            g.drawText(entries[i].name, row.withTrimmedLeft(10.0f).withTrimmedRight(100.0f),
                       juce::Justification::centredLeft, true);

            g.setFont(fonts::font(10.0f, fonts::Weight::medium));
            g.setColour(theme::muted);
            g.drawText(entries[i].modeLabel, row.withTrimmedLeft(row.getWidth() - 96.0f).withTrimmedRight(30.0f),
                       juce::Justification::centredRight, false);

            // Delete cross
            g.setColour(isHov ? theme::danger : theme::muted.withAlpha(0.45f));
            g.drawText(juce::String::charToString(0x00d7),
                       row.withTrimmedLeft(row.getWidth() - 26.0f).withTrimmedRight(4.0f),
                       juce::Justification::centred, false);
        }
    }

    void resized() override
    {
        initBtn.setBounds(getWidth() - 62, 10, 48, 24);
        nameEditor.setBounds(14, 42, getWidth() - 88, 28);
        saveBtn.setBounds(getWidth() - 68, 42, 54, 28);
    }

    void mouseMove(const juce::MouseEvent& e) override
    {
        const int idx = (e.y >= 84) ? (e.y - 84) / 32 : -1;
        const int next = (idx >= 0 && idx < (int) entries.size()) ? idx : -1;
        if (next != hovered) { hovered = next; repaint(); }
    }

    void mouseDown(const juce::MouseEvent& e) override
    {
        if (e.y < 84) return;
        const int idx = (e.y - 84) / 32;
        if (idx < 0 || idx >= (int) entries.size()) return;
        if (e.x >= getWidth() - 34)
        {
            processor.presetStore().remove(entries[(size_t) idx].file);
            reload();
            return;
        }
        juce::String err;
        processor.loadPreset(entries[(size_t) idx].file, err);
        if (onClose != nullptr) onClose();
    }

private:
    PlayProcessor& processor;
    std::function<void()> onClose;
    std::vector<PlayPresetEntry> entries;
    juce::TextEditor nameEditor;
    juce::TextButton saveBtn, initBtn;
    int hovered = -1;
};

class SettingsPopoverContent final : public juce::Component
{
public:
    SettingsPopoverContent(PlayProcessor& proc, std::function<void()> onAppearanceChanged)
        : processor(proc), onRefresh(std::move(onAppearanceChanged))
    {
        const auto s = SettingsStore(processor.settingsFile()).load();
        for (int i = 0; i < 3; ++i)
        {
            themeBtns[(size_t) i].setClickingTogglesState(false);
            themeBtns[(size_t) i].getProperties().set(studio::properties::chip, 2);
            themeBtns[(size_t) i].setToggleState(
                (i == 0 && s.theme == ThemeMode::Dark)
                || (i == 1 && s.theme == ThemeMode::Light)
                || (i == 2 && s.theme == ThemeMode::System),
                juce::dontSendNotification);
            themeBtns[(size_t) i].onClick = [this, i]
            {
                const auto mode = i == 0 ? ThemeMode::Dark : (i == 1 ? ThemeMode::Light : ThemeMode::System);
                SettingsStore(processor.settingsFile()).update([mode](AppSettings& st) { st.theme = mode; });
                for (int j = 0; j < 3; ++j)
                    themeBtns[(size_t) j].setToggleState(j == i, juce::dontSendNotification);
                if (onRefresh != nullptr) onRefresh();
            };
            addAndMakeVisible(themeBtns[(size_t) i]);
        }

        const int scales[] = { 100, 125, 150 };
        for (int i = 0; i < 3; ++i)
        {
            scaleBtns[(size_t) i].setButtonText(juce::String(scales[i]) + "%");
            scaleBtns[(size_t) i].getProperties().set(studio::properties::chip, 2);
            scaleBtns[(size_t) i].setToggleState(s.scalePercent == scales[i], juce::dontSendNotification);
            scaleBtns[(size_t) i].onClick = [this, sc = scales[i], i]
            {
                SettingsStore(processor.settingsFile()).update([sc](AppSettings& st) { st.scalePercent = sc; });
                for (int j = 0; j < 3; ++j)
                    scaleBtns[(size_t) j].setToggleState(j == i, juce::dontSendNotification);
                if (onRefresh != nullptr) onRefresh();
            };
            addAndMakeVisible(scaleBtns[(size_t) i]);
        }

        polyBtn.getProperties().set(studio::properties::chip, 2);
        auto syncPoly = [this]
        {
            const bool mono = processor.parameters().getRawParameterValue(params::polyMode)->load() >= 0.5f;
            polyBtn.setButtonText(mono ? "Mono" : "Poly (64)");
            polyBtn.setToggleState(mono, juce::dontSendNotification);
        };
        syncPoly();
        polyBtn.onClick = [this, syncPoly]
        {
            auto* p = processor.parameters().getParameter(params::polyMode);
            if (p != nullptr)
                p->setValueNotifyingHost(p->getValue() >= 0.5f ? 0.0f : 1.0f);
            syncPoly();
        };
        addAndMakeVisible(polyBtn);

        glideKnob.bindParameter(processor.parameters(), params::glideMs, "Glide", false,
                                [](float v) { return juce::String(juce::roundToInt(v)) + " ms"; });
        sliceNoteKnob.bindParameter(processor.parameters(), params::sliceStartNote, "Slice C", false,
                                    [](float v) { return midiNoteName(juce::roundToInt(v)); });
        bendKnob.bindParameter(processor.parameters(), params::pitchBendRange, "Bend", false,
                               [](float v) { return juce::String(juce::roundToInt(v)) + " st"; });
        atKnob.bindParameter(processor.parameters(), params::aftertouchDepth, "Aftertouch", false,
                             [](float v) { return juce::String(juce::roundToInt(v * 100.0f)) + "%"; });
        addAndMakeVisible(glideKnob);
        addAndMakeVisible(sliceNoteKnob);
        addAndMakeVisible(bendKnob);
        addAndMakeVisible(atKnob);
    }

    void paint(juce::Graphics& g) override
    {
        g.setFont(fonts::font(10.5f, fonts::Weight::semiBold).withExtraKerningFactor(0.10f));
        g.setColour(theme::muted);
        g.drawText("SETTINGS", 16, 10, 140, 22, juce::Justification::centredLeft);

        g.setFont(fonts::font(12.0f, fonts::Weight::medium));
        g.setColour(theme::text);
        g.drawText("Theme", 16, 44, 90, 26, juce::Justification::centredLeft);
        g.drawText("Scale", 16, 78, 90, 26, juce::Justification::centredLeft);
        g.drawText("Voicing", 16, 112, 90, 26, juce::Justification::centredLeft);

        g.setColour(theme::line);
        g.drawHorizontalLine(152, 14.0f, (float) getWidth() - 14.0f);

        g.setFont(fonts::font(10.5f));
        g.setColour(theme::muted);
        g.drawFittedText("Catalog (read-only): " + processor.databaseFile().getFullPathName(),
                         16, getHeight() - 36, getWidth() - 32, 26, juce::Justification::centredLeft, 2);
    }

    void resized() override
    {
        int x = 114;
        for (int i = 0; i < 3; ++i)
        {
            themeBtns[(size_t) i].setBounds(x, 44, 68, 26);
            scaleBtns[(size_t) i].setBounds(x, 78, 68, 26);
            x += 74;
        }
        polyBtn.setBounds(114, 112, 92, 26);

        auto knobRow = juce::Rectangle<int>(14, 162, getWidth() - 28, 78);
        const int kw = knobRow.getWidth() / 4;
        glideKnob.setBounds(knobRow.removeFromLeft(kw));
        sliceNoteKnob.setBounds(knobRow.removeFromLeft(kw));
        bendKnob.setBounds(knobRow.removeFromLeft(kw));
        atKnob.setBounds(knobRow);
    }

private:
    PlayProcessor& processor;
    std::function<void()> onRefresh;
    std::array<juce::TextButton, 3> themeBtns { juce::TextButton("Dark"), juce::TextButton("Light"), juce::TextButton("System") };
    std::array<juce::TextButton, 3> scaleBtns;
    juce::TextButton polyBtn;
    PlayKnob glideKnob, sliceNoteKnob, bendKnob, atKnob;
};

class HelpPopoverContent final : public juce::Component
{
public:
    void paint(juce::Graphics& g) override
    {
        g.setFont(fonts::font(15.0f, fonts::Weight::semiBold));
        g.setColour(theme::text);
        g.drawText("SONICATOR Play", 18, 16, getWidth() - 36, 24, juce::Justification::centredLeft);

        g.setFont(fonts::font(11.0f, fonts::Weight::medium));
        g.setColour(theme::accent);
        g.drawText(juce::String::fromUTF8("v" SONICATOR_VERSION "  \xc2\xb7  Expressive Sampler Instrument"), 18, 40, getWidth() - 36, 18,
                   juce::Justification::centredLeft);

        g.setColour(theme::line);
        g.drawHorizontalLine(66, 16.0f, (float) getWidth() - 16.0f);

        const std::pair<const char*, const char*> rows[] = {
            { "Envelope editing", "Drag nodes on waveform | Double-click to add/remove" },
            { "Fine knob control", "Hold Shift while dragging | Double-click to reset" },
            { "Type knob value", "Right-click or Alt+click any rotary dial" },
            { "Loop crossfade", "Drag L/E flags on waveform | Adjust Xfade dial" },
            { "Per-slice envelope", "Click any slice in Slice mode to select & shape" },
            { "Browse samples", "Up / Down arrows or < > buttons in waveform bar" },
            { "External files", "Drop WAV, AIFF, FLAC, RX2, SF2, SFZ, EXS, XM..." },
            { "Presets", "Saved non-destructively as .splay JSON files" }
        };
        int y = 78;
        for (const auto& [k, v] : rows)
        {
            g.setFont(fonts::font(11.5f, fonts::Weight::semiBold));
            g.setColour(theme::text);
            g.drawText(k, 18, y, 134, 22, juce::Justification::centredLeft);
            g.setFont(fonts::font(11.5f));
            g.setColour(theme::muted);
            g.drawText(v, 156, y, getWidth() - 174, 22, juce::Justification::centredLeft);
            y += 24;
        }
    }
};

} // namespace

PlayEditor::PlayEditor(PlayProcessor& owner)
    : juce::AudioProcessorEditor(owner),
      processor(owner),
      browser(owner.databaseFile(), owner.settingsFile())
{
    setLookAndFeel(&lnf);
    setWantsKeyboardFocus(true);
    // Strictly omit JUCE's default bottom-right diagonal 3-stripe resize grip.
    setResizable(true, false);

    auto setupChipBtn = [this](juce::TextButton& b, const juce::String& text, bool compact = false)
    {
        if (text.isNotEmpty()) b.setButtonText(text);
        b.getProperties().set(studio::properties::chip, 2);
        if (compact) studio::setCompactChip(b, true);
        addAndMakeVisible(b);
    };

    setupChipBtn(presetPrevBtn, juce::String::charToString(0x2039), true);
    setupChipBtn(presetNameBtn, "Init", false);
    setupChipBtn(presetNextBtn, juce::String::charToString(0x203a), true);
    setupChipBtn(settingsBtn, "Settings", false);
    setupChipBtn(helpBtn, "?", true);

    presetNameBtn.onClick = [this] { openPresetsPopover(); };
    presetPrevBtn.onClick = [this]
    {
        const auto list = processor.presetStore().list();
        if (list.empty()) return;
        const auto cur = processor.extraState().presetName;
        int idx = 0;
        for (size_t i = 0; i < list.size(); ++i)
            if (list[i].name == cur) { idx = (int) i; break; }
        idx = (idx - 1 + (int) list.size()) % (int) list.size();
        juce::String err;
        processor.loadPreset(list[(size_t) idx].file, err);
    };
    presetNextBtn.onClick = [this]
    {
        const auto list = processor.presetStore().list();
        if (list.empty()) return;
        const auto cur = processor.extraState().presetName;
        int idx = -1;
        for (size_t i = 0; i < list.size(); ++i)
            if (list[i].name == cur) { idx = (int) i; break; }
        idx = (idx + 1) % (int) list.size();
        juce::String err;
        processor.loadPreset(list[(size_t) idx].file, err);
    };
    settingsBtn.onClick = [this] { openSettingsPopover(); };
    helpBtn.onClick = [this] { openHelpPopover(); };

    browser.onSampleSelected = [this](const juce::File& file)
    {
        processor.requestLoadFile(file);
    };
    browser.onFilterChanged = [this]
    {
        processor.updateBrowserContext(browser.currentFolder(), browser.currentSearch(), browser.isStarredOnly());
    };
    addAndMakeVisible(browser);

    waveform.bindParams(&processor.parameters());
    waveform.onPrevSample = [this] { browser.stepSample(-1); };
    waveform.onNextSample = [this] { browser.stepSample(1); };
    waveform.onRootChipClicked = [this](juce::Rectangle<int> a) { showRootNotePicker(a); };
    waveform.onFilterChipClicked = [this](juce::Rectangle<int> a) { showFilterPicker(a); };
    waveform.onLoopDirChipClicked = [this](juce::Rectangle<int> a) { showLoopDirPicker(a); };
    waveform.onEqChipClicked = [this](juce::Rectangle<int>) { openEqPopover(); };
    waveform.onSingleEnvelopeChanged = [this](const EnvelopeCurve& env) { processor.setSingleEnvelope(env); };
    waveform.onSliceEnvelopeChanged = [this](int idx, const EnvelopeCurve& env) { processor.setSliceEnvelope(idx, env); };
    waveform.onSliceSelected = [this](int idx)
    {
        processor.selectSlice(idx);
        const int startNote = (int) std::lround(processor.parameters().getRawParameterValue(params::sliceStartNote)->load());
        processor.engine().queueUiNoteOn(startNote + idx, 0.9f);
    };
    waveform.onFileDropped = [this](const juce::File& file) { processor.requestLoadFile(file); };
    waveform.onAuditionNote = [this](bool down)
    {
        const auto a = processor.currentAsset();
        const int ovr = (int) std::lround(processor.parameters().getRawParameterValue(params::rootNoteOverride)->load());
        const int note = a != nullptr ? a->effectiveRootMidi(ovr) : 60;
        if (down) processor.engine().queueUiNoteOn(note, 0.92f);
        else processor.engine().queueUiNoteOff(note);
    };
    addAndMakeVisible(waveform);

    segmentedMode.setItems({ "Oneshot", "Loop", "Slice" });
    segmentedMode.onSelect = [this](int idx)
    {
        auto* p = processor.parameters().getParameter(params::mode);
        if (p != nullptr)
            p->setValueNotifyingHost(p->getNormalisableRange().convertTo0to1((float) idx));
        configureKnobsForMode((PlayMode) idx);
    };
    addAndMakeVisible(segmentedMode);

    for (auto& k : knobs) addAndMakeVisible(k);

    for (auto* b : { &sliceToggleA, &sliceToggleB, &sliceRedetectBtn })
    {
        b->getProperties().set(studio::properties::chip, 2);
        studio::setCompactChip(*b, true);
        addChildComponent(*b);
    }
    sliceToggleA.setClickingTogglesState(true);
    sliceToggleB.setClickingTogglesState(true);
    sliceToggleA.onClick = [this]
    {
        if (auto* p = processor.parameters().getParameter(shownMode == PlayMode::Slice ? params::sliceChoke : params::oneshotGate))
            p->setValueNotifyingHost(sliceToggleA.getToggleState() ? 1.0f : 0.0f);
    };
    sliceToggleB.onClick = [this]
    {
        if (auto* p = processor.parameters().getParameter(params::sliceGate))
            p->setValueNotifyingHost(sliceToggleB.getToggleState() ? 1.0f : 0.0f);
    };
    sliceRedetectBtn.onClick = [this]
    {
        const float sens = processor.parameters().getRawParameterValue(params::sliceSensitivity)->load();
        processor.redetectSlices(sens);
    };

    contextPanel.onSelectProgram = [this](int idx) { processor.selectProgram(idx); };
    contextPanel.onSelectInstrumentSample = [this](int idx) { processor.selectInstrumentSample(idx); };
    contextPanel.onSelectTrackerSlot = [this](int idx) { processor.selectTrackerSlot(idx); };
    addAndMakeVisible(contextPanel);

    addChildComponent(popover);

    applyThemeAndScale();
    const auto extra = processor.extraState();
    sidebarWidth = extra.sidebarWidth;
    browser.setSearchAndFolder(extra.browserFolder, extra.browserSearch, extra.browserStarredOnly);

    configureKnobsForMode(PlayMode::Oneshot);
    syncFromProcessor();

    setSize(juce::roundToInt(extra.windowWidth * editorScale),
            juce::roundToInt(extra.windowHeight * editorScale));
    initialising = false;
    startTimerHz(30);
}

PlayEditor::~PlayEditor()
{
    stopTimer();
    popover.dismiss();
    setLookAndFeel(nullptr);
}

void PlayEditor::applyThemeAndScale()
{
    const auto s = SettingsStore(processor.settingsFile()).load();
    theme::apply(s.theme);
    lnf.refreshColours();
    editorScale = (float) AppSettings::clampScale(s.scalePercent) * 0.01f;
    setResizeLimits(juce::roundToInt(PlayExtraState::minimumWidth * editorScale),
                    juce::roundToInt(PlayExtraState::minimumHeight * editorScale),
                    juce::roundToInt(PlayExtraState::maximumWidth * editorScale),
                    juce::roundToInt(PlayExtraState::maximumHeight * editorScale));
    repaint();
}

void PlayEditor::configureKnobsForMode(PlayMode mode)
{
    shownMode = mode;
    auto& apvts = processor.parameters();
    auto dbFmt = [](float v) { return v <= -47.9f ? "-inf" : ((v > 0.05f ? "+" : "") + juce::String(v, 1) + " dB"); };
    auto pctFmt = [](float v) { return juce::String(juce::roundToInt(v * 100.0f)) + "%"; };
    auto semiFmt = [](float v) { return (v > 0.0f ? "+" : "") + juce::String(juce::roundToInt(v)) + " st"; };
    auto hzFmt = [](float v) { return v >= 1000.0f ? juce::String(v / 1000.0f, 1) + "k" : juce::String(juce::roundToInt(v)) + "Hz"; };
    auto panFmt = [](float v) { return std::abs(v) < 0.02f ? "C" : (v < 0.0f ? "L" + juce::String(juce::roundToInt(-v * 100.0f)) : "R" + juce::String(juce::roundToInt(v * 100.0f))); };
    auto biPctFmt = [](float v) { return (v > 0.01f ? "+" : "") + juce::String(juce::roundToInt(v * 100.0f)) + "%"; };

    if (mode == PlayMode::Instrument)
    {
        segmentedMode.setReadOnlyBadge("Instrument");
        knobs[0].bindParameter(apvts, params::instAttack, "Attack", true, biPctFmt);
        knobs[1].bindParameter(apvts, params::instDecay, "Decay", true, biPctFmt);
        knobs[2].bindParameter(apvts, params::instSustain, "Sustain", true, biPctFmt);
        knobs[3].bindParameter(apvts, params::instRelease, "Release", true, biPctFmt);
        knobs[4].bindParameter(apvts, params::instCutoff, "Cutoff", true, biPctFmt);
        knobs[5].bindParameter(apvts, params::instResonance, "Reso", true, biPctFmt);
        knobs[6].bindParameter(apvts, params::velSens, "Vel Sens", false, pctFmt);
        knobs[7].bindParameter(apvts, params::volumeDb, "Level", false, dbFmt);
        sliceToggleA.setVisible(false);
        sliceToggleB.setVisible(false);
        sliceRedetectBtn.setVisible(false);
    }
    else
    {
        segmentedMode.clearReadOnlyBadge();
        segmentedMode.setSelectedIndex((int) mode, false);

        if (mode == PlayMode::Oneshot)
        {
            knobs[0].bindParameter(apvts, params::startPos, "Start", false, pctFmt);
            knobs[1].bindParameter(apvts, params::startRand, "Rnd Start", false, pctFmt);
            knobs[2].bindParameter(apvts, params::tuneSemitones, "Pitch", true, semiFmt);
            knobs[3].bindParameter(apvts, params::filterCutoff, "Cutoff", false, hzFmt);
            knobs[4].bindParameter(apvts, params::filterResonance, "Reso", false, pctFmt);
            knobs[5].bindParameter(apvts, params::velSens, "Vel Sens", false, pctFmt);
            knobs[6].bindParameter(apvts, params::pan, "Pan", true, panFmt);
            knobs[7].bindParameter(apvts, params::volumeDb, "Level", false, dbFmt);
            sliceToggleA.setButtonText("Gate");
            sliceToggleA.setToggleState(apvts.getRawParameterValue(params::oneshotGate)->load() >= 0.5f, juce::dontSendNotification);
            sliceToggleA.setVisible(true);
            sliceToggleB.setVisible(false);
            sliceRedetectBtn.setVisible(false);
        }
        else if (mode == PlayMode::Loop)
        {
            knobs[0].bindParameter(apvts, params::loopStart, "Loop In", false, pctFmt);
            knobs[1].bindParameter(apvts, params::loopEnd, "Loop Out", false, pctFmt);
            knobs[2].bindParameter(apvts, params::loopCrossfade, "Xfade", false, pctFmt);
            knobs[3].bindParameter(apvts, params::tuneSemitones, "Pitch", true, semiFmt);
            knobs[4].bindParameter(apvts, params::filterCutoff, "Cutoff", false, hzFmt);
            knobs[5].bindParameter(apvts, params::filterResonance, "Reso", false, pctFmt);
            knobs[6].bindParameter(apvts, params::pan, "Pan", true, panFmt);
            knobs[7].bindParameter(apvts, params::volumeDb, "Level", false, dbFmt);
            sliceToggleA.setVisible(false);
            sliceToggleB.setVisible(false);
            sliceRedetectBtn.setVisible(false);
        }
        else // Slice
        {
            knobs[0].bindParameter(apvts, params::sliceSensitivity, "Sens", false,
                                   [](float v) { return juce::String(juce::roundToInt(v)) + "%"; });
            knobs[1].bindParameter(apvts, params::sliceStartNote, "Start Key", false,
                                   [](float v) { return midiNoteName(juce::roundToInt(v)); });
            knobs[2].bindParameter(apvts, params::tuneSemitones, "Pitch", true, semiFmt);
            knobs[3].bindParameter(apvts, params::filterCutoff, "Cutoff", false, hzFmt);
            knobs[4].bindParameter(apvts, params::filterResonance, "Reso", false, pctFmt);
            knobs[5].bindParameter(apvts, params::velSens, "Vel Sens", false, pctFmt);
            knobs[6].bindParameter(apvts, params::pan, "Pan", true, panFmt);
            knobs[7].bindParameter(apvts, params::volumeDb, "Level", false, dbFmt);
            sliceToggleA.setButtonText("Choke");
            sliceToggleA.setToggleState(apvts.getRawParameterValue(params::sliceChoke)->load() >= 0.5f, juce::dontSendNotification);
            sliceToggleB.setButtonText("Gate");
            sliceToggleB.setToggleState(apvts.getRawParameterValue(params::sliceGate)->load() >= 0.5f, juce::dontSendNotification);
            sliceToggleA.setVisible(true);
            sliceToggleB.setVisible(true);
            sliceRedetectBtn.setVisible(true);
        }
    }

    waveform.setMode(mode);
    updateStatusChips();
    resized();
}

void PlayEditor::updateStatusChips()
{
    auto& apvts = processor.parameters();
    const auto asset = processor.currentAsset();
    const int ovr = (int) std::lround(apvts.getRawParameterValue(params::rootNoteOverride)->load());
    const int root = asset != nullptr ? asset->effectiveRootMidi(ovr) : (ovr >= 0 ? ovr : 60);
    const juce::String rootLabel = midiNoteName(root) + (ovr >= 0 ? "" : juce::String::fromUTF8(" \xc2\xb7 Auto"));

    static const char* fNames[] = { "Filter Off", "LP12", "LP24", "HP12", "BP12" };
    const int fm = juce::jlimit(0, 4, (int) std::lround(apvts.getRawParameterValue(params::filterMode)->load()));
    const bool eqOn = apvts.getRawParameterValue(params::eqEnabled)->load() >= 0.5f;

    static const char* lNames[] = { "Forward", "Ping-Pong", "Sustain" };
    const int ld = juce::jlimit(0, 2, (int) std::lround(apvts.getRawParameterValue(params::loopDirection)->load()));

    waveform.setStatusChips(rootLabel, fNames[fm], fm > 0, eqOn, lNames[ld]);
}

void PlayEditor::syncFromProcessor()
{
    const auto asset = processor.currentAsset();
    const auto extra = processor.extraState();
    presetNameBtn.setButtonText(extra.presetName.isNotEmpty() ? extra.presetName : "Init");
    waveform.setAsset(asset);
    waveform.setSingleEnvelope(extra.singleEnvelope);
    waveform.setSlices(processor.sliceRegions(), extra.selectedSlice);
    contextPanel.setAsset(asset);
    if (asset != nullptr) browser.setSelectedFilePath(asset->file.getFullPathName());

    const auto m = (PlayMode) juce::jlimit(0, 3, (int) std::lround(processor.parameters().getRawParameterValue(params::mode)->load()));
    if (m != shownMode) configureKnobsForMode(m);
    else updateStatusChips();
}

void PlayEditor::timerCallback()
{
    // Drain retired asset/slice shared_ptrs cleanly off the audio thread.
    processor.engine().drainRetired();

    const int sg = processor.stateGeneration();
    const int ag = processor.assetGeneration();
    if (sg != lastStateGen || ag != lastAssetGen)
    {
        lastStateGen = sg;
        lastAssetGen = ag;
        syncFromProcessor();
    }
    else
    {
        const auto m = (PlayMode) juce::jlimit(0, 3, (int) std::lround(processor.parameters().getRawParameterValue(params::mode)->load()));
        if (m != shownMode) configureKnobsForMode(m);
        updateStatusChips();
    }

    lastTel = processor.engine().readTelemetry();
    const float decay = 0.80f;
    meterL = juce::jmax(lastTel.peakL, meterL * decay);
    meterR = juce::jmax(lastTel.peakR, meterR * decay);
    activeVoices = lastTel.activeVoices;
    lastMidiNote = lastTel.lastNote;

    waveform.setTelemetry(lastTel);
    contextPanel.setTelemetry(lastTel);
    repaint(meterRect.toNearestInt().expanded(2));
    repaint(0, getHeight() - kStatusH, getWidth(), kStatusH);
}

void PlayEditor::openPresetsPopover()
{
    auto content = std::make_unique<PresetPopoverContent>(processor, [this] { dismissPopover(); });
    popover.show(std::move(content), presetNameBtn.getBoundsInParent(), 360, 300, false);
}

void PlayEditor::openEqPopover()
{
    auto content = std::make_unique<PlayEqPopover>(processor.parameters());
    const int x = juce::jmax(12, getWidth() - 12 - 440);
    popover.show(std::move(content), { x, kHeaderH + 12 + 44, 440, 0 }, 440, 276, false);
}

void PlayEditor::openSettingsPopover()
{
    auto content = std::make_unique<SettingsPopoverContent>(processor, [this]
    {
        applyThemeAndScale();
        setSize(juce::roundToInt(processor.extraState().windowWidth * editorScale),
                juce::roundToInt(processor.extraState().windowHeight * editorScale));
    });
    popover.show(std::move(content), settingsBtn.getBoundsInParent(), 360, 290, false);
}

void PlayEditor::openHelpPopover()
{
    popover.show(std::make_unique<HelpPopoverContent>(), {}, 460, 290, true);
}

void PlayEditor::dismissPopover()
{
    popover.dismiss();
}

void PlayEditor::showFilterPicker(juce::Rectangle<int> anchor)
{
    const auto local = getLocalArea(nullptr, anchor);
    const int cur = (int) std::lround(processor.parameters().getRawParameterValue(params::filterMode)->load());
    auto picker = std::make_unique<PlayPickerList>(
        "Filter Mode",
        juce::StringArray { "Off", "Low-Pass 12 dB", "Low-Pass 24 dB", "High-Pass 12 dB", "Band-Pass 12 dB" },
        cur,
        [this](int idx)
        {
            if (auto* p = processor.parameters().getParameter(params::filterMode))
                p->setValueNotifyingHost(p->getNormalisableRange().convertTo0to1((float) idx));
            updateStatusChips();
            dismissPopover();
        });
    popover.show(std::move(picker), local, 200, 184, false);
}

void PlayEditor::showLoopDirPicker(juce::Rectangle<int> anchor)
{
    const auto local = getLocalArea(nullptr, anchor);
    const int cur = (int) std::lround(processor.parameters().getRawParameterValue(params::loopDirection)->load());
    auto picker = std::make_unique<PlayPickerList>(
        "Loop Direction",
        juce::StringArray { "Forward (Crossfade)", "Ping-Pong", "Sustain Loop" },
        cur,
        [this](int idx)
        {
            if (auto* p = processor.parameters().getParameter(params::loopDirection))
                p->setValueNotifyingHost(p->getNormalisableRange().convertTo0to1((float) idx));
            updateStatusChips();
            dismissPopover();
        });
    popover.show(std::move(picker), local, 200, 128, false);
}

void PlayEditor::showRootNotePicker(juce::Rectangle<int> anchor)
{
    const auto local = getLocalArea(nullptr, anchor);
    juce::StringArray labels;
    labels.add("Auto (Catalog / Chunk)");
    for (int m = 24; m <= 96; ++m) labels.add(midiNoteName(m) + " (" + juce::String(m) + ")");
    const int ovr = (int) std::lround(processor.parameters().getRawParameterValue(params::rootNoteOverride)->load());
    const int cur = ovr >= 24 && ovr <= 96 ? (ovr - 24 + 1) : 0;
    auto picker = std::make_unique<PlayPickerList>(
        "Root Note", labels, cur,
        [this](int idx)
        {
            const int val = idx == 0 ? -1 : (24 + idx - 1);
            if (auto* p = processor.parameters().getParameter(params::rootNoteOverride))
                p->setValueNotifyingHost(p->getNormalisableRange().convertTo0to1((float) val));
            updateStatusChips();
            dismissPopover();
        });
    popover.show(std::move(picker), local, 210, 280, false);
}

void PlayEditor::paintHeaderBrand(juce::Graphics& g, juce::Rectangle<float> area)
{
    const float x = area.getX() + 6.0f;
    const float cy = area.getCentreY() - 5.0f;

    // Signature Sonicator cyan upward prism emblem on the left, balanced against the wordmark.
    const auto cyan = theme::isDark ? juce::Colour(0xff4fc3f7) : juce::Colour(0xff0e7490);
    juce::Path prism;
    prism.addTriangle(x + 8.0f, cy - 7.0f, x + 16.0f, cy + 6.0f, x, cy + 6.0f);
    g.setColour(cyan);
    g.fillPath(prism);

    const float textX = x + 24.0f;
    g.setFont(fonts::font(16.5f, fonts::Weight::bold).withExtraKerningFactor(0.11f));
    g.setColour(theme::text);
    g.drawText("SONICATOR", textX, cy - 11.0f, 132.0f, 22.0f, juce::Justification::centredLeft, false);

    g.setFont(fonts::font(9.5f, fonts::Weight::semiBold).withExtraKerningFactor(0.46f));
    g.setColour(theme::muted);
    g.drawText("PLAY", textX + 2.0f, cy + 10.0f, 118.0f, 12.0f, juce::Justification::centredLeft, false);
}

void PlayEditor::paintPeakMeter(juce::Graphics& g, juce::Rectangle<float> r)
{
    g.setColour(theme::table);
    g.fillRoundedRectangle(r, 4.0f);
    g.setColour(theme::line);
    g.drawRoundedRectangle(r.reduced(0.5f), 4.0f, 1.0f);

    const float barH = (r.getHeight() - 8.0f) * 0.5f;
    const float innerW = r.getWidth() - 8.0f;
    auto drawCh = [&](float y, float lvl)
    {
        const float norm = juce::jlimit(0.0f, 1.0f, std::sqrt(lvl));
        g.setColour(theme::raised);
        g.fillRoundedRectangle(r.getX() + 4.0f, y, innerW, barH, 1.5f);
        if (norm > 0.01f)
        {
            g.setColour(lvl > 0.96f ? theme::danger : theme::accent);
            g.fillRoundedRectangle(r.getX() + 4.0f, y, innerW * norm, barH, 1.5f);
        }
    };
    drawCh(r.getY() + 3.0f, meterL);
    drawCh(r.getY() + 5.0f + barH, meterR);
}

void PlayEditor::paintStatusBar(juce::Graphics& g, juce::Rectangle<float> r)
{
    g.setColour(theme::panel);
    g.fillRect(r);
    g.setColour(theme::line);
    g.drawHorizontalLine(juce::roundToInt(r.getY()), 0.0f, r.getRight());

    const auto dotCol = processor.isLoading() ? theme::accent
                      : (activeVoices > 0 ? juce::Colour(0xff4fc3f7) : juce::Colour(0xff3fb950));
    g.setColour(dotCol);
    g.fillEllipse(r.getX() + 14.0f, r.getCentreY() - 3.5f, 7.0f, 7.0f);

    g.setFont(fonts::font(11.0f));
    g.setColour(theme::muted);
    g.drawText(processor.lastStatusMessage(),
               juce::Rectangle<float>(r.getX() + 28.0f, r.getY(), r.getWidth() - 240.0f, r.getHeight()),
               juce::Justification::centredLeft, true);

    juce::String rightText = "Voices: " + juce::String(activeVoices) + "/64";
    if (lastMidiNote >= 0) rightText << juce::String::fromUTF8("  \xc2\xb7  ") << midiNoteName(lastMidiNote);
    g.setFont(fonts::font(10.5f, fonts::Weight::medium));
    g.setColour(theme::muted);
    g.drawText(rightText,
               juce::Rectangle<float>(r.getRight() - 200.0f, r.getY(), 188.0f, r.getHeight()),
               juce::Justification::centredRight, false);
}

void PlayEditor::paint(juce::Graphics& g)
{
    g.fillAll(theme::background);

    // Header surface
    g.setColour(theme::panel);
    g.fillRect(0, 0, getWidth(), kHeaderH);
    g.setColour(theme::line);
    g.drawHorizontalLine(kHeaderH - 1, 0.0f, (float) getWidth());

    paintHeaderBrand(g, juce::Rectangle<float>((float) kPad, 0.0f, 190.0f, (float) kHeaderH));
    paintPeakMeter(g, meterRect);

    // Splitter line hint
    if (! splitterRect.isEmpty())
    {
        g.setColour(draggingSplitter ? theme::accent : theme::line.withAlpha(0.75f));
        g.fillRoundedRectangle((float) splitterRect.getCentreX() - 1.0f,
                               (float) splitterRect.getCentreY() - 24.0f, 2.0f, 48.0f, 1.0f);
    }

    paintStatusBar(g, juce::Rectangle<float>(0.0f, (float) (getHeight() - kStatusH),
                                             (float) getWidth(), (float) kStatusH));
}

void PlayEditor::resized()
{
    const int w = getWidth();
    const int h = getHeight();

    // Header layout
    const int presetBarW = juce::jlimit(220, 360, w / 3);
    const int presetX = (w - presetBarW) / 2;
    const int hy = (kHeaderH - 28) / 2;
    presetPrevBtn.setBounds(presetX, hy, 28, 28);
    presetNameBtn.setBounds(presetX + 32, hy, presetBarW - 64, 28);
    presetNextBtn.setBounds(presetX + presetBarW - 28, hy, 28, 28);

    helpBtn.setBounds(w - kPad - 30, hy, 30, 28);
    settingsBtn.setBounds(helpBtn.getX() - 80, hy, 74, 28);
    meterRect = juce::Rectangle<float>((float) (settingsBtn.getX() - 78), (float) (kHeaderH - 18) * 0.5f, 66.0f, 18.0f);

    // Main body
    auto body = juce::Rectangle<int>(0, kHeaderH, w, h - kHeaderH - kStatusH).reduced(kPad);
    sidebarWidth = juce::jlimit(210, juce::jmin(360, body.getWidth() / 3), sidebarWidth);
    browser.setBounds(body.removeFromLeft(sidebarWidth));
    splitterRect = body.removeFromLeft(kSplitterW);

    // Right column: waveform hero + bottom control deck
    const int deckH = 148;
    auto deck = body.removeFromBottom(deckH);
    body.removeFromBottom(10);
    waveform.setBounds(body);

    const int contextW = juce::jlimit(220, 284, deck.getWidth() / 3);
    contextPanel.setBounds(deck.removeFromRight(contextW));
    deck.removeFromRight(12);

    auto topRow = deck.removeFromTop(38);
    segmentedMode.setBounds(topRow.removeFromLeft(juce::jmin(300, topRow.getWidth() - 10)));
    topRow.removeFromLeft(10);
    if (sliceRedetectBtn.isVisible())
    {
        sliceRedetectBtn.setBounds(topRow.removeFromRight(66).reduced(0, 6));
        topRow.removeFromRight(6);
    }
    if (sliceToggleB.isVisible())
    {
        sliceToggleB.setBounds(topRow.removeFromRight(52).reduced(0, 6));
        topRow.removeFromRight(6);
    }
    if (sliceToggleA.isVisible())
    {
        sliceToggleA.setBounds(topRow.removeFromRight(58).reduced(0, 6));
    }

    deck.removeFromTop(10);
    const int kw = deck.getWidth() / 8;
    for (int i = 0; i < 8; ++i)
        knobs[(size_t) i].setBounds(deck.getX() + i * kw, deck.getY(), kw, deck.getHeight());

    popover.setBounds(getLocalBounds());

    if (! initialising)
        processor.updateWindowSize(juce::roundToInt(w / editorScale), juce::roundToInt(h / editorScale));
}

void PlayEditor::mouseDown(const juce::MouseEvent& e)
{
    if (! hasKeyboardFocus(true)) grabKeyboardFocus();
    if (splitterRect.contains(e.getPosition()))
    {
        draggingSplitter = true;
        splitterStartWidth = sidebarWidth;
        splitterStartX = e.x;
        repaint();
        return;
    }
    juce::AudioProcessorEditor::mouseDown(e);
}

void PlayEditor::mouseDrag(const juce::MouseEvent& e)
{
    if (! draggingSplitter) return;
    sidebarWidth = juce::jlimit(210, 380, splitterStartWidth + (e.x - splitterStartX));
    processor.updateSidebarWidth(sidebarWidth);
    resized();
    repaint();
}

void PlayEditor::mouseUp(const juce::MouseEvent&)
{
    if (draggingSplitter)
    {
        draggingSplitter = false;
        repaint();
    }
}

void PlayEditor::mouseMove(const juce::MouseEvent& e)
{
    setMouseCursor(splitterRect.contains(e.getPosition())
                       ? juce::MouseCursor::LeftRightResizeCursor
                       : juce::MouseCursor::NormalCursor);
}

bool PlayEditor::keyPressed(const juce::KeyPress& key)
{
    if (key == juce::KeyPress::escapeKey && popover.isShowingContent())
    {
        dismissPopover();
        return true;
    }
    if (key == juce::KeyPress::downKey) { browser.stepSample(1); return true; }
    if (key == juce::KeyPress::upKey) { browser.stepSample(-1); return true; }
    return false;
}

} // namespace sonicator::play
