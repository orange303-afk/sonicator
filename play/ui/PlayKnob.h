#pragma once
#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>
#include <functional>

namespace sonicator::play {

// Precision Studio rotary dial: anodized disc, 270-degree track + accent value arc,
// bipolar center origin support, hover ring, tabular readout, Shift fine-tune, double-click
// reset, wheel adjust, and inline text editor on right-click or Alt+click.
class PlayKnob final : public juce::Component,
                       public juce::SettableTooltipClient
{
public:
    PlayKnob();
    ~PlayKnob() override;

    void bindParameter(juce::AudioProcessorValueTreeState& apvts,
                       const juce::String& paramId,
                       const juce::String& labelText,
                       bool isBipolar = false,
                       std::function<juce::String(float)> formatter = {});
    void clearBinding();

    void setAccentColour(juce::Colour c);
    void setValueDisplayVisible(bool visible);
    bool isBound() const noexcept { return boundParam != nullptr; }
    const juce::String& parameterId() const noexcept { return boundId; }
    juce::String formattedValue() const;

    void paint(juce::Graphics&) override;
    void resized() override;
    void mouseDown(const juce::MouseEvent&) override;
    void mouseDrag(const juce::MouseEvent&) override;
    void mouseUp(const juce::MouseEvent&) override;
    void mouseEnter(const juce::MouseEvent&) override;
    void mouseExit(const juce::MouseEvent&) override;
    void mouseDoubleClick(const juce::MouseEvent&) override;
    void mouseWheelMove(const juce::MouseEvent&, const juce::MouseWheelDetails&) override;

private:
    void showInlineEditor();
    void commitInlineEditor();
    void dismissInlineEditor();

    juce::AudioProcessorValueTreeState* state = nullptr;
    juce::RangedAudioParameter* boundParam = nullptr;
    std::unique_ptr<juce::ParameterAttachment> attachment;
    juce::String boundId;
    juce::String label;
    bool bipolar = false;
    bool hovered = false;
    bool dragging = false;
    bool showValue = true;
    float normalised = 0.0f;
    float dragStartNorm = 0.0f;
    int dragStartY = 0;
    juce::Colour accentOverride;
    std::function<juce::String(float)> customFormatter;
    std::unique_ptr<juce::TextEditor> inlineEditor;
};

} // namespace sonicator::play
