#pragma once
#include "play/PlayProcessor.h"
#include "play/ui/PlayBrowserPanel.h"
#include "play/ui/PlayContextPanel.h"
#include "play/ui/PlayKnob.h"
#include "play/ui/PlayPopover.h"
#include "play/ui/PlaySegmentedBar.h"
#include "play/ui/PlayWaveformStage.h"
#include "ui/library/SearchSyntaxCard.h"
#include "ui/shell/Theme.h"
#include <juce_audio_processors/juce_audio_processors.h>
#include <array>
#include <memory>

namespace sonicator::play {

class PlayEditor final : public juce::AudioProcessorEditor,
                         private juce::Timer
{
public:
    explicit PlayEditor(PlayProcessor& processor);
    ~PlayEditor() override;

    void paint(juce::Graphics&) override;
    void resized() override;
    void mouseDown(const juce::MouseEvent&) override;
    void mouseDrag(const juce::MouseEvent&) override;
    void mouseUp(const juce::MouseEvent&) override;
    void mouseMove(const juce::MouseEvent&) override;
    bool keyPressed(const juce::KeyPress&) override;

    // Public helpers for automated UI verification & screenshot inspection.
    PlayMode activeMode() const noexcept { return shownMode; }
    PlayWaveformStage& waveformStage() noexcept { return waveform; }
    PlayContextPanel& contextView() noexcept { return contextPanel; }
    PlaySegmentedBar& modeBar() noexcept { return segmentedMode; }
    PlaySegmentedBar& voicingBar() noexcept { return voicingMode; }
    juce::TextButton& legatoButton() noexcept { return legatoBtn; }
    PlayKnob& knobAt(int idx) noexcept { return knobs[(size_t) idx]; }
    PlayPopoverOverlay& popoverOverlay() noexcept { return popover; }
    void openPresetsPopover();
    void openEqPopover();
    void openModPopover();
    void openLfoPopover(int initialTab = 0);
    void openSettingsPopover();
    void openHelpPopover();
    void dismissPopover();
    PlayBrowserPanel& browserView() noexcept { return browser; }
    bool isSearchSyntaxCardVisible() const noexcept { return searchSyntaxCard != nullptr && searchSyntaxCard->isVisible(); }
    void showSearchSyntaxHelp();
    void hideSearchSyntaxHelp();
    juce::TextButton& eqButton() noexcept { return eqBtn; }
    juce::TextButton& modButton() noexcept { return modBtn; }
    juce::TextButton& msegButton() noexcept { return msegBtn; }
    juce::TextButton& lfoButton() noexcept { return lfoBtn; }
    juce::TextButton& filterButton() noexcept { return filterBtn; }
    juce::TextButton& loopDirButton() noexcept { return loopDirBtn; }
    juce::TextButton& loopSnapButton() noexcept { return loopSnapBtn; }
    juce::TextButton& sliceToggleAButton() noexcept { return sliceToggleA; }
    juce::TextButton& sliceContButton() noexcept { return sliceContBtn; }
    juce::TextButton& showSliceEnvButton() noexcept { return showSliceEnvBtn; }

private:
    void timerCallback() override;
    void applyThemeAndScale();
    void syncFromProcessor();
    void configureKnobsForMode(PlayMode mode);
    void updateStatusChips();
    void showFilterPicker(juce::Rectangle<int> anchor);
    void showLoopDirPicker(juce::Rectangle<int> anchor);
    void showRootNotePicker(juce::Rectangle<int> anchor);

    void paintHeaderBrand(juce::Graphics&, juce::Rectangle<float>);
    void paintPeakMeter(juce::Graphics&, juce::Rectangle<float>);
    void paintStatusBar(juce::Graphics&, juce::Rectangle<float>);
    void updateHoverHintFromEvent(const juce::MouseEvent&);

    struct HoverHintListener final : public juce::MouseListener
    {
        explicit HoverHintListener(PlayEditor& e) : editor(e) {}
        void mouseEnter(const juce::MouseEvent& ev) override { editor.updateHoverHintFromEvent(ev); }
        void mouseMove(const juce::MouseEvent& ev) override { editor.updateHoverHintFromEvent(ev); }
        void mouseExit(const juce::MouseEvent&) override { editor.setHoverHint({}); }
        void mouseDown(const juce::MouseEvent& ev) override { editor.ensureArrowKeyFocusAfterClick(ev); }
        PlayEditor& editor;
    };
    struct GlobalArrowKeyListener final : public juce::KeyListener
    {
        explicit GlobalArrowKeyListener(PlayEditor& e) : editor(e) {}
        bool keyPressed(const juce::KeyPress& key, juce::Component*) override;
        PlayEditor& editor;
    };
    void setHoverHint(const juce::String& hint);
    void ensureArrowKeyFocusAfterClick(const juce::MouseEvent& ev);

    PlayProcessor& processor;
    SonicatorLookAndFeel lnf;
    juce::Image logoDark;
    juce::Image logoLight;
    float editorScale = 1.0f;
    int lastStateGen = -1;
    int lastAssetGen = -1;
    PlayMode shownMode = PlayMode::Oneshot;
    bool initialising = true;
    int sidebarWidth = 252;
    bool draggingSplitter = false;
    int splitterStartWidth = 252;
    int splitterStartX = 0;

    float meterL = 0.0f, meterR = 0.0f;
    PlayTelemetrySnapshot lastTel;
    int activeVoices = 0;
    int lastMidiNote = -1;

    // Header controls
    juce::TextButton presetPrevBtn, presetNextBtn, presetNameBtn { "Init" };
    juce::TextButton settingsBtn { "Settings" };
    juce::TextButton helpBtn { "?" };

    // Main workspace
    PlayBrowserPanel browser;
    PlayWaveformStage waveform;
    PlaySegmentedBar segmentedMode;
    PlaySegmentedBar voicingMode;
    juce::TextButton legatoBtn { "Legato" };
    std::array<PlayKnob, 15> knobs;
    juce::TextButton sliceToggleA { "Choke" };
    juce::TextButton sliceToggleB { "Gate" };
    juce::TextButton sliceContBtn { "Cont" };
    juce::TextButton showSliceEnvBtn { "Show per-slice envelope" };
    juce::TextButton loopDirBtn { "Forward" };
    juce::TextButton loopSnapBtn { "Snap" };
    juce::TextButton filterBtn { "Filter" };
    juce::TextButton eqBtn { "EQ" };
    juce::TextButton modBtn { "Mod" };
    juce::TextButton msegBtn { "MSEG" };
    juce::TextButton lfoBtn { "LFO" };
    PlayContextPanel contextPanel;
    std::unique_ptr<SearchSyntaxCard> searchSyntaxCard;
    PlayPopoverOverlay popover;

    juce::Rectangle<int> splitterRect;
    juce::Rectangle<float> meterRect;
    juce::Rectangle<int> row2SeparatorArea;
    juce::Rectangle<int> sliceEnvHintArea;
    juce::String hoverHint;
    HoverHintListener hoverListener { *this };
    GlobalArrowKeyListener arrowKeyListener { *this };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(PlayEditor)
};

} // namespace sonicator::play
