#pragma once
#include "play/dsp/PlayEngine.h"
#include "play/dsp/PlayTypes.h"
#include "play/ui/PlayKnob.h"
#include "play/ui/PlaySegmentedBar.h"
#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>
#include <array>
#include <functional>

namespace sonicator::play {

// Studio Dual LFO + Sample & Hold popover anchored above the bottom deck (same overlay host as EQ).
class PlayLfoPopover final : public juce::Component,
                             private juce::Timer
{
public:
    static constexpr int preferredWidth = 548;
    static constexpr int preferredHeight = 336;

    PlayLfoPopover(juce::AudioProcessorValueTreeState& apvts,
                   PlayEngine& engine,
                   std::function<void()> onOpenMod = {},
                   int initialTab = 0);
    ~PlayLfoPopover() override;

    void selectTab(int idx);
    int activeTab() const noexcept { return currentTab; }

    void paint(juce::Graphics&) override;
    void resized() override;

private:
    void timerCallback() override;
    void rebindControlsForTab();
    void updateRateKnobBinding();
    void syncButtonsFromParams();
    void resetCurrentModulator();
    juce::Rectangle<float> graphArea() const;
    juce::String routingSummaryForSource(ModSource src) const;
    int readChoice(const char* id, int fallback) const noexcept;
    float readFloat(const char* id, float fallback) const noexcept;
    bool readBool(const char* id, bool fallback) const noexcept;
    void setRaw(const char* id, float value);

    juce::AudioProcessorValueTreeState& state;
    PlayEngine& playEngine;
    std::function<void()> openModCallback;

    int currentTab = 0; // 0=LFO 1, 1=LFO 2, 2=S&H
    bool boundRateIsSync = false;
    PlayTelemetrySnapshot lastTel;

    static constexpr int shHistorySize = 72;
    std::array<float, shHistorySize> shHistory {};
    int shHistoryWrite = 0;
    uint32_t previewRng = 0x13579bdfu;

    PlaySegmentedBar tabBar;
    juce::TextButton modBtn { "Mod" };
    juce::TextButton resetBtn { "Reset" };

    std::array<juce::TextButton, 5> shapeBtns;
    juce::TextButton syncBtn { "Sync" };
    juce::TextButton retrigBtn { "Retrig" };

    PlayKnob rateKnob;
    PlayKnob depthKnob;
    PlayKnob thirdKnob;   // LFO: Delay  | S&H: Smooth
    PlayKnob fourthKnob;  // LFO: Fade   | S&H: Delay
    PlayKnob phaseKnob;   // LFO: Phase  | S&H: hidden
};

} // namespace sonicator::play
