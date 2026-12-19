#pragma once
#include "play/dsp/PlayTypes.h"
#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>
#include <functional>
#include <memory>
#include <vector>

namespace sonicator::play {

class PlayWaveformStage final : public juce::Component,
                                public juce::FileDragAndDropTarget
{
public:
    PlayWaveformStage();

    void setAsset(std::shared_ptr<const LoadedPlayAsset> asset);
    void setMode(PlayMode mode);
    void setSingleEnvelope(const EnvelopeCurve& env);
    void setSlices(const std::vector<SliceRegion>& slices, int selectedIndex);
    void setTelemetry(const PlayTelemetrySnapshot& tel);
    void bindParams(juce::AudioProcessorValueTreeState* apvts);
    void setStatusChips(const juce::String& rootText, const juce::String& filterText,
                        bool filterActive, bool eqActive, const juce::String& loopDirText = {});

    std::function<void()> onPrevSample;
    std::function<void()> onNextSample;
    std::function<void(juce::Rectangle<int>)> onRootChipClicked;
    std::function<void(juce::Rectangle<int>)> onFilterChipClicked;
    std::function<void(juce::Rectangle<int>)> onLoopDirChipClicked;
    std::function<void(juce::Rectangle<int>)> onEqChipClicked;
    std::function<void(const EnvelopeCurve&)> onSingleEnvelopeChanged;
    std::function<void(int sliceIndex, const EnvelopeCurve&)> onSliceEnvelopeChanged;
    std::function<void(int sliceIndex)> onSliceSelected;
    std::function<void(const juce::File&)> onFileDropped;
    std::function<void(bool down)> onAuditionNote;

    void paint(juce::Graphics&) override;
    void resized() override;
    void mouseDown(const juce::MouseEvent&) override;
    void mouseDrag(const juce::MouseEvent&) override;
    void mouseUp(const juce::MouseEvent&) override;
    void mouseMove(const juce::MouseEvent&) override;
    void mouseDoubleClick(const juce::MouseEvent&) override;

    bool isInterestedInFileDrag(const juce::StringArray& files) override;
    void fileDragEnter(const juce::StringArray&, int, int) override;
    void fileDragExit(const juce::StringArray&) override;
    void filesDropped(const juce::StringArray& files, int, int) override;

private:
    enum class DragTarget { None, EnvNode, StartMarker, LoopStart, LoopEnd };

    juce::Rectangle<float> waveRect() const;
    juce::Rectangle<float> activeEnvelopeRect() const;
    EnvelopeCurve& editableCurve();
    const EnvelopeCurve& editableCurve() const;
    void paintWaveform(juce::Graphics&, const juce::Rectangle<float>&);
    void paintEnvelope(juce::Graphics&, const juce::Rectangle<float>&, const EnvelopeCurve&, bool editable);
    void paintInstrumentMacroEnv(juce::Graphics&, const juce::Rectangle<float>&);
    int findEnvNodeAt(juce::Point<float> p, const juce::Rectangle<float>& r, const EnvelopeCurve& env) const;

    juce::AudioProcessorValueTreeState* state = nullptr;
    std::shared_ptr<const LoadedPlayAsset> asset;
    PlayMode mode = PlayMode::Oneshot;
    EnvelopeCurve singleEnv = EnvelopeCurve::makeDefaultOneshot();
    std::vector<SliceRegion> slices;
    int selectedSlice = 0;
    PlayTelemetrySnapshot telemetry;

    juce::String rootChipText { juce::String::fromUTF8("C4 \xc2\xb7 Auto") };
    juce::String filterChipText { "Filter Off" };
    juce::String loopDirText { "Forward" };
    bool filterChipOn = false;
    bool eqChipOn = false;
    bool fileDragHover = false;

    juce::TextButton prevBtn, nextBtn;
    juce::TextButton rootBtn { juce::String::fromUTF8("C4 \xc2\xb7 Auto") };
    juce::TextButton filterBtn { "Filter Off" };
    juce::TextButton loopDirBtn { "Forward" };
    juce::TextButton eqBtn { "EQ" };

    DragTarget dragTarget = DragTarget::None;
    int dragNodeIndex = -1;
    int hoveredNodeIndex = -1;
    bool auditionHeld = false;
};

} // namespace sonicator::play
