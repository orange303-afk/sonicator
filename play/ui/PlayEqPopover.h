#pragma once
#include "play/dsp/PlayEngine.h"
#include "play/dsp/PlayEq.h"
#include "play/ui/PlayKnob.h"
#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>

namespace sonicator::play {

// Interactive 3-band EQ popover card with live PRE/POST FFT spectrum analyzer and draggable
// Low/Mid/High handles on the frequency graph.
class PlayEqPopover final : public juce::Component, private juce::Timer
{
public:
    PlayEqPopover(juce::AudioProcessorValueTreeState& apvts, PlayEngine& engine);
    ~PlayEqPopover() override;

    void setPostMode(bool post) noexcept { postMode = post; repaint(); }
    bool isPostMode() const noexcept { return postMode; }

    void paint(juce::Graphics&) override;
    void resized() override;
    void mouseDown(const juce::MouseEvent&) override;
    void mouseDrag(const juce::MouseEvent&) override;
    void mouseUp(const juce::MouseEvent&) override;
    void mouseDoubleClick(const juce::MouseEvent&) override;

private:
    void timerCallback() override;
    PlayEq::Params currentParams() const;
    juce::Rectangle<float> graphArea() const;
    float freqToX(float hz, const juce::Rectangle<float>& r) const;
    float xToFreq(float x, const juce::Rectangle<float>& r) const;
    float dbToY(float db, const juce::Rectangle<float>& r) const;
    float yToDb(float y, const juce::Rectangle<float>& r) const;
    void setRaw(const char* id, float value);

    juce::AudioProcessorValueTreeState& state;
    PlayEngine& playEngine;
    bool postMode = true;
    juce::TextButton prePostBtn { "POST" };
    juce::TextButton bypassBtn { "EQ" };
    juce::TextButton resetBtn { "Reset" };
    PlayKnob lowCutKnob, lowKnob, midFreqKnob, midGainKnob, highKnob, highCutKnob;
    int dragHandle = -1; // 0=lowCut, 1=low, 2=mid, 3=high, 4=highCut
};

} // namespace sonicator::play
