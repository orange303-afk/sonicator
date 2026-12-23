#pragma once
#include "play/dsp/PlayTypes.h"
#include "core/export/AudioExporter.h"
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
    ~PlayWaveformStage() override;

    void setAsset(std::shared_ptr<const LoadedPlayAsset> asset);
    void setMode(PlayMode mode);
    bool editingMseg() const noexcept { return showMseg && mode == PlayMode::Oneshot; }
    void cancelMsegDrag()
    {
        if (!editingMseg()) return;
        dragTarget = DragTarget::None;
        dragNodeIndex = selectedMsegNode = -1;
        bendingMseg = false;
    }
    bool keyPressed(const juce::KeyPress& key) override;
    void setMsegEditor(bool show) { cancelMsegDrag(); showMseg = show; setWantsKeyboardFocus(show); repaint(); }
    void setMsegCurve(const EnvelopeCurve& curve) { msegCurve = curve; repaint(); }
    std::function<void(const EnvelopeCurve&, bool)> onMsegChanged;
    void setSingleEnvelope(const EnvelopeCurve& env);
    void setSlices(const std::vector<SliceRegion>& slices, int selectedIndex);
    void setShowSliceEnvelope(bool show);
    bool isShowingSliceEnvelope() const noexcept { return showSliceEnvelope; }
    void setTelemetry(const PlayTelemetrySnapshot& tel);
    void bindParams(juce::AudioProcessorValueTreeState* apvts);
    void pollParameterChanges();
    juce::String currentHoverHint() const;
    void setRootChipText(const juce::String& rootText);
    void setRefToneEnabled(bool on);
    bool isRefToneEnabled() const noexcept;
    juce::Button& a440Button() noexcept;
    juce::Rectangle<float> adsrBoundsForTest() const;
    float visualGainScale() const noexcept;
    void resetZoom();

    double viewStartNorm() const noexcept { return viewStart; }
    double viewEndNorm() const noexcept { return viewEnd; }
    void setViewRange(double startNorm, double endNorm);
    bool hasCustomRegionSelection() const noexcept { return hasCustomRegion && customSelEnd > customSelStart + 0.001; }
    std::pair<double, double> customRegionNorm() const noexcept { return { customSelStart, customSelEnd }; }
    std::pair<int, int> selectedSliceRange() const noexcept { return { selSliceFirst, selSliceLast }; }
    bool hasMultiSliceSelection() const noexcept { return mode == PlayMode::Slice && selSliceFirst >= 0 && selSliceLast >= selSliceFirst; }
    void clearDragSelection();
    ExportResult exportActiveSelectionToFolder(const juce::File& folder) const;
    std::vector<ExportResult> exportActiveSelectionsToFolder(const juce::File& folder) const;
    void triggerExternalDragFrom(juce::Component* sourceComp);

    std::function<void()> onPrevSample;
    std::function<void()> onNextSample;
    std::function<void(juce::Rectangle<int>)> onRootChipClicked;
    std::function<void(bool on)> onRefToneToggled;
    std::function<void()> onAutoResliceClicked;
    std::function<void(const EnvelopeCurve&)> onSingleEnvelopeChanged;
    std::function<void(int sliceIndex, const EnvelopeCurve&)> onSliceEnvelopeChanged;
    std::function<void(int sliceIndex)> onSliceSelected;
    std::function<void(const std::vector<int64_t>&)> onSlicesEdited;
    std::function<void(const juce::File&)> onFileDropped;
    std::function<void(bool down)> onAuditionNote;
    std::function<void(const juce::File& exportedWav, juce::Component* sourceComp)> onExternalDragRequested;
    std::function<void(const juce::StringArray& exportedWavs, juce::Component* sourceComp)> onExternalDragFilesRequested;

    void paint(juce::Graphics&) override;
    void resized() override;
    void mouseDown(const juce::MouseEvent&) override;
    void mouseDrag(const juce::MouseEvent&) override;
    void mouseUp(const juce::MouseEvent&) override;
    void mouseMove(const juce::MouseEvent&) override;
    void mouseExit(const juce::MouseEvent&) override;
    void mouseDoubleClick(const juce::MouseEvent&) override;
    void mouseWheelMove(const juce::MouseEvent&, const juce::MouseWheelDetails&) override;
    void mouseMagnify(const juce::MouseEvent&, float magnifyAmount) override;

    bool isInterestedInFileDrag(const juce::StringArray& files) override;
    void fileDragEnter(const juce::StringArray&, int, int) override;
    void fileDragExit(const juce::StringArray&) override;
    void filesDropped(const juce::StringArray& files, int, int) override;

private:
    enum class DragTarget
    {
        None,
        Pan,
        EnvNode,
        AdsrAttack,
        AdsrDecaySustain,
        AdsrSustainHold,
        AdsrRelease,
        StartMarker,
        EndMarker,
        OneshotRange,
        LoopStart,
        LoopEnd,
        LoopRange,
        LoopXfade,
        SliceMarker
    };

    struct AdsrVisualValues
    {
        float attackSec = 0.002f;
        float decaySec = 0.25f;
        float sustain = 1.0f;
        float releaseSec = 0.15f;
    };

    struct AdsrPoints
    {
        juce::Point<float> p0;
        juce::Point<float> pA;
        juce::Point<float> pD;
        juce::Point<float> pS;
        juce::Point<float> pR;
    };

    juce::Rectangle<float> waveRect() const;
    juce::Rectangle<float> markerRailRect() const;
    juce::Rectangle<float> activeEnvelopeRect() const;
    juce::Rectangle<float> adsrCurveRect(const juce::Rectangle<float>& waveR) const;
    EnvelopeCurve& editableCurve();
    const EnvelopeCurve& editableCurve() const;

    float normToX(double norm, const juce::Rectangle<float>& r) const noexcept;
    double xToNorm(float x, const juce::Rectangle<float>& r) const noexcept;
    float snapNorm(float norm, bool bypassSnap) const noexcept;
    void zoomAround(float anchorX, double zoomFactor);
    void updateZoomResetButton();
    void updateHoverCursor(const juce::MouseEvent& e);

    void paintWaveform(juce::Graphics&, const juce::Rectangle<float>&);
    void paintCrossfadeRegion(juce::Graphics&, const juce::Rectangle<float>&, float ls, float le, float xf);
    void paintEnvelope(juce::Graphics&, const juce::Rectangle<float>&, const EnvelopeCurve&, bool editable);
    void paintAdsrCurve(juce::Graphics&, const juce::Rectangle<float>&);
    void paintMarkerReadout(juce::Graphics&, const juce::Rectangle<float>&, float anchorX, const juce::String& text);
    AdsrVisualValues readEffectiveAdsr() const;
    AhdsrEnvelope selectedInstrumentBaseEnv() const;
    AdsrPoints computeAdsrPoints(const juce::Rectangle<float>& r, const AdsrVisualValues& v) const;
    DragTarget findAdsrHandleAt(juce::Point<float> p, const juce::Rectangle<float>& r) const;
    void applyAdsrTargetValues(DragTarget target, float attackSec, float decaySec, float sustain, float releaseSec);
    int findEnvNodeAt(juce::Point<float> p, const juce::Rectangle<float>& r, const EnvelopeCurve& env) const;
    int findSliceMarkerAt(juce::Point<float> p, const juce::Rectangle<float>& r) const;
    void setParamNormWithRaw(const char* id, float rawVal);
    void beginParamGesture(const char* id);
    void endParamGesture(const char* id);

    juce::AudioProcessorValueTreeState* state = nullptr;
    std::shared_ptr<const LoadedPlayAsset> asset;
    PlayMode mode = PlayMode::Oneshot;
    EnvelopeCurve singleEnv = EnvelopeCurve::makeDefaultOneshot();
    std::vector<SliceRegion> slices;
    int selectedSlice = 0;
    PlayTelemetrySnapshot telemetry;

    juce::String rootChipText { juce::String::fromUTF8("C4 \xc2\xb7 Auto") };
    bool fileDragHover = false;

    double viewStart = 0.0;
    double viewEnd = 1.0;

    juce::TextButton prevBtn, nextBtn;
    class CheckPillButton;
    std::unique_ptr<CheckPillButton> a440Btn;
    juce::TextButton rootBtn { juce::String::fromUTF8("C4 \xc2\xb7 Auto") };
    juce::TextButton zoomResetBtn { "1.0x" };
    juce::TextButton sliceAutoBtn { "Auto" };

    EnvelopeCurve msegCurve = OneshotMseg{}.curve;
    bool showMseg = false;
    bool bendingMseg = false;
    int selectedMsegNode = -1;
    bool showSliceEnvelope = false;
    bool pendingSliceDrag = false;
    bool pendingSelectionDrag = false;
    bool draggingRightSelection = false;
    bool hasCustomRegion = false;
    double customSelStart = 0.0;
    double customSelEnd = 0.0;
    double rightSelAnchorNorm = 0.0;
    int selSliceAnchor = -1;
    int selSliceFirst = -1;
    int selSliceLast = -1;
    bool hoverOverCustomSel = false;
    juce::Point<int> dragPressPos;
    bool externalDragLaunched = false;

    DragTarget dragTarget = DragTarget::None;
    DragTarget hoverTarget = DragTarget::None;
    int dragNodeIndex = -1;
    int hoveredNodeIndex = -1;
    int dragSliceIndex = -1;
    int hoveredSliceIndex = -1;
    bool auditionHeld = false;

    double panDragStartView = 0.0;
    int panDragStartX = 0;
    float rangeDragStart = 0.0f;
    float rangeDragEnd = 1.0f;
    float rangeDragMouseNorm = 0.0f;
    std::vector<int64_t> dragSliceStarts;

    float readoutX = -1.0f;
    juce::String readoutText;

    uint64_t lastPolledParamHash = 0;
};

} // namespace sonicator::play
