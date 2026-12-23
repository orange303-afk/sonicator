#include "PlayWaveformStage.h"
#include "play/dsp/PlayTransientDetector.h"
#include "play/state/PlayParameters.h"
#include "core/smart/KeyNames.h"
#include "ui/shell/AppFonts.h"
#include "ui/shell/DesignTokens.h"
#include "ui/shell/StudioControls.h"
#include "ui/shell/Theme.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>

namespace sonicator::play {
namespace {
constexpr int kHeaderH = 44;
constexpr float kWavePadX = 14.0f;
constexpr float kWavePadBottom = 14.0f;
constexpr float kRailH = 18.0f;
constexpr float kHalfPi = 1.57079632679489661923f;

std::pair<float, float> moveRangeWithEdgeCompression(float origStart, float origEnd,
                                                     float origMouse, float curMouse,
                                                     float minVal, float maxVal) noexcept
{
    const float delta = curMouse - origMouse;
    float nextStart = origStart + delta;
    float nextEnd = origEnd + delta;
    if (nextStart < minVal)
    {
        nextStart = minVal;
        nextEnd = std::clamp(nextEnd, minVal + 0.01f, maxVal);
    }
    else if (nextEnd > maxVal)
    {
        nextEnd = maxVal;
        nextStart = std::clamp(nextStart, minVal, maxVal - 0.01f);
    }
    return { nextStart, nextEnd };
}

juce::String formatMarkerTime(double norm, const LoadedPlayAsset* asset)
{
    if (asset != nullptr && asset->primaryAudio != nullptr && asset->primaryAudio->sampleRate > 0)
    {
        const double sec = norm * (double) asset->primaryAudio->frames / (double) asset->primaryAudio->sampleRate;
        if (sec < 1.0) return juce::String(sec * 1000.0, 1) + " ms";
        return juce::String(sec, 2) + " s";
    }
    return juce::String(norm * 100.0, 1) + "%";
}

float peakAtNorm(const WaveformPeaks& peaks, double norm, bool wantMax) noexcept
{
    const auto& arr = wantMax ? peaks.maxPeaks : peaks.minPeaks;
    if (arr.empty()) return 0.0f;
    const double idxF = std::clamp(norm, 0.0, 1.0) * (double) (arr.size() - 1);
    const size_t i0 = (size_t) idxF;
    const size_t i1 = std::min(arr.size() - 1, i0 + 1);
    const float frac = (float) (idxF - (double) i0);
    return arr[i0] + (arr[i1] - arr[i0]) * frac;
}

float adsrTimeToNorm(float sec, float minSec, float maxSec) noexcept
{
    const float s = std::clamp(sec, minSec, maxSec);
    return std::clamp(std::log(s / minSec) / std::log(maxSec / minSec), 0.0f, 1.0f);
}

float adsrNormToTime(float norm, float minSec, float maxSec) noexcept
{
    const float n = std::clamp(norm, 0.0f, 1.0f);
    return minSec * std::pow(maxSec / minSec, n);
}

juce::String formatAdsrMs(float sec)
{
    if (sec >= 1.0f) return juce::String(sec, 2) + " s";
    if (sec >= 0.1f) return juce::String(juce::roundToInt(sec * 1000.0f)) + " ms";
    return juce::String(sec * 1000.0f, 1) + " ms";
}

float solveMacroTimeOffset(float baseSec, float addScale, float targetSec, float minSec, float maxSec) noexcept
{
    const float tgt = std::clamp(targetSec, minSec, maxSec);
    float lo = -1.0f;
    float hi = 1.0f;
    for (int i = 0; i < 16; ++i)
    {
        const float mid = 0.5f * (lo + hi);
        const float val = std::clamp(baseSec * std::pow(2.0f, mid * 4.0f) + std::max(0.0f, mid) * addScale,
                                     minSec, maxSec);
        if (val < tgt) lo = mid;
        else hi = mid;
    }
    return 0.5f * (lo + hi);
}

uint64_t hashFloat(uint64_t h, float v) noexcept
{
    uint32_t bits = 0;
    std::memcpy(&bits, &v, sizeof(bits));
    h ^= (uint64_t) bits;
    h *= 1099511628211ULL;
    return h;
}
} // namespace

class PlayWaveformStage::CheckPillButton final : public juce::Button
{
public:
    explicit CheckPillButton(const juce::String& text) : juce::Button(text)
    {
        setClickingTogglesState(true);
        setWantsKeyboardFocus(false);
        setMouseClickGrabsKeyboardFocus(false);
        setMouseCursor(juce::MouseCursor::PointingHandCursor);
    }

    void paintButton(juce::Graphics& g, bool highlighted, bool down) override
    {
        const auto bounds = getLocalBounds().toFloat();
        const bool on = getToggleState();
        const auto fill = on
            ? theme::accent.withAlpha(down ? 0.24f : (highlighted ? 0.20f : 0.14f))
            : (down ? theme::selection : (highlighted ? theme::hover : theme::raised));
        const auto border = on
            ? theme::accent.withAlpha(0.75f)
            : theme::line.brighter(theme::isDark ? 0.18f : -0.06f);
        g.setColour(fill);
        g.fillRoundedRectangle(bounds, bounds.getHeight() * 0.5f);
        g.setColour(border);
        g.drawRoundedRectangle(bounds.reduced(0.5f), bounds.getHeight() * 0.5f, 1.0f);

        const auto box = juce::Rectangle<float>(bounds.getX() + 7.5f, bounds.getCentreY() - 6.0f, 12.0f, 12.0f);
        g.setColour(on ? theme::accent : theme::table);
        g.fillRoundedRectangle(box, 3.0f);
        g.setColour(on ? theme::accent : theme::line.brighter(theme::isDark ? 0.28f : -0.10f));
        g.drawRoundedRectangle(box.reduced(0.5f), 3.0f, 1.0f);
        if (on)
        {
            juce::Path tick;
            tick.startNewSubPath(box.getX() + 2.6f, box.getCentreY() + 0.2f);
            tick.lineTo(box.getX() + 5.0f, box.getBottom() - 3.0f);
            tick.lineTo(box.getRight() - 2.6f, box.getY() + 3.2f);
            g.setColour(theme::isDark ? juce::Colour(0xff111318) : juce::Colours::white);
            g.strokePath(tick, juce::PathStrokeType(1.6f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }

        g.setFont(fonts::font(10.5f, fonts::Weight::semiBold));
        g.setColour(on ? theme::text : theme::text.withAlpha(0.84f));
        g.drawText(getButtonText(),
                   juce::Rectangle<float>(box.getRight() + 5.0f, bounds.getY(),
                                          bounds.getRight() - box.getRight() - 10.0f, bounds.getHeight()),
                   juce::Justification::centredLeft, false);
    }
};

PlayWaveformStage::PlayWaveformStage()
{
    setRepaintsOnMouseActivity(true);
    prevBtn.setButtonText(juce::String::charToString(0x2039)); // ‹
    nextBtn.setButtonText(juce::String::charToString(0x203a)); // ›
    for (auto* b : { &prevBtn, &nextBtn })
    {
        b->getProperties().set(studio::properties::chip, 2);
        studio::setCompactChip(*b, true);
        b->setWantsKeyboardFocus(false);
        b->setMouseClickGrabsKeyboardFocus(false);
        addAndMakeVisible(*b);
    }
    prevBtn.setTooltip("Previous sample (Up arrow)");
    nextBtn.setTooltip("Next sample (Down arrow)");
    prevBtn.onClick = [this] { if (onPrevSample != nullptr) onPrevSample(); };
    nextBtn.onClick = [this] { if (onNextSample != nullptr) onNextSample(); };

    for (auto* b : { &rootBtn, &zoomResetBtn, &sliceAutoBtn })
    {
        b->getProperties().set(studio::properties::chip, 2);
        b->setWantsKeyboardFocus(false);
        b->setMouseClickGrabsKeyboardFocus(false);
        addChildComponent(*b);
    }
    studio::setCompactChip(zoomResetBtn, true);
    studio::setCompactChip(sliceAutoBtn, true);
    a440Btn = std::make_unique<CheckPillButton>("A440");
    a440Btn->setTooltip("Toggle A440 reference tone for tuning by ear");
    a440Btn->setVisible(true);
    a440Btn->onClick = [this]
    {
        if (onRefToneToggled != nullptr)
            onRefToneToggled(a440Btn->getToggleState());
    };
    addChildComponent(*a440Btn);

    rootBtn.setTooltip("Root MIDI note (click to override auto-detected pitch)");
    zoomResetBtn.setTooltip("Reset waveform zoom to full sample");
    sliceAutoBtn.setTooltip("Re-detect transient slices using current sensitivity");
    rootBtn.setVisible(true);
    rootBtn.onClick = [this] { if (onRootChipClicked != nullptr) onRootChipClicked(rootBtn.getScreenBounds()); };
    zoomResetBtn.onClick = [this] { resetZoom(); };
    sliceAutoBtn.onClick = [this] { if (onAutoResliceClicked != nullptr) onAutoResliceClicked(); };
}

PlayWaveformStage::~PlayWaveformStage() = default;

void PlayWaveformStage::bindParams(juce::AudioProcessorValueTreeState* apvts)
{
    state = apvts;
    lastPolledParamHash = 0;
    repaint();
}

void PlayWaveformStage::pollParameterChanges()
{
    if (state == nullptr) return;
    auto load = [this](const char* id)
    {
        auto* p = state->getRawParameterValue(id);
        return p != nullptr ? p->load(std::memory_order_relaxed) : 0.0f;
    };
    uint64_t h = 1469598103934665603ULL;
    h = hashFloat(h, load(params::volumeDb));
    h = hashFloat(h, load(params::startPos));
    h = hashFloat(h, load(params::endPos));
    h = hashFloat(h, load(params::startRand));
    h = hashFloat(h, load(params::oneshotFadeIn));
    h = hashFloat(h, load(params::oneshotFadeOut));
    h = hashFloat(h, load(params::startModDepth));
    for (int i = 0; i < maxModSlots; ++i)
    {
        h = hashFloat(h, load(params::modSlotSrc[(size_t) i]));
        h = hashFloat(h, load(params::modSlotDst[(size_t) i]));
        h = hashFloat(h, load(params::modSlotAmt[(size_t) i]));
    }
    h = hashFloat(h, load(params::loopStart));
    h = hashFloat(h, load(params::loopEnd));
    h = hashFloat(h, load(params::loopCrossfade));
    h = hashFloat(h, load(params::loopDirection));
    h = hashFloat(h, load(params::loopSnapZero));
    h = hashFloat(h, load(params::sliceContinuous));
    h = hashFloat(h, load(params::ampAttack));
    h = hashFloat(h, load(params::ampDecay));
    h = hashFloat(h, load(params::ampSustain));
    h = hashFloat(h, load(params::ampRelease));
    h = hashFloat(h, load(params::instAttack));
    h = hashFloat(h, load(params::instDecay));
    h = hashFloat(h, load(params::instSustain));
    h = hashFloat(h, load(params::instRelease));
    if (h != lastPolledParamHash)
    {
        lastPolledParamHash = h;
        repaint();
    }
}

juce::String PlayWaveformStage::currentHoverHint() const
{
    switch (hoverTarget)
    {
        case DragTarget::AdsrAttack: return "Drag horizontally to adjust Attack time (key-on ramp)";
        case DragTarget::AdsrDecaySustain: return "Drag horizontally for Decay time, vertically for Sustain level";
        case DragTarget::AdsrSustainHold: return "Drag vertically to adjust Sustain level";
        case DragTarget::AdsrRelease: return "Drag horizontally to adjust Release time (after key-off)";
        case DragTarget::StartMarker: return "Drag Start marker (hold Shift to bypass zero-crossing snap)";
        case DragTarget::EndMarker: return "Drag End marker (hold Shift to bypass zero-crossing snap)";
        case DragTarget::OneshotRange: return "Drag top bar to slide Start/End range";
        case DragTarget::LoopStart: return "Drag Loop Start marker (zero-crossing snap follows Snap chip; hold Shift to bypass)";
        case DragTarget::LoopEnd: return "Drag Loop End marker (zero-crossing snap follows Snap chip; hold Shift to bypass)";
        case DragTarget::LoopRange: return "Drag anywhere inside the loop to slide it without changing length";
        case DragTarget::LoopXfade: return "Drag XF line to resize equal-power crossfade";
        case DragTarget::SliceMarker: return "Drag slice boundary | Double-click marker to remove slice";
        default: break;
    }
    if (hoverOverCustomSel)
        return "Drag highlighted selection into DAW (right-click to clear)";
    if (hoveredNodeIndex >= 0)
        return "Drag envelope node | Double-click node to remove";
    if (mode == PlayMode::Slice)
        return "Dbl-click wave/line edits slices | Right-drag to select multiple slices & drag to DAW";
    if (mode == PlayMode::Loop)
        return "Drag inside loop to move | Wheel zooms | Right-drag region & drag highlight to DAW";
    return "Wheel zooms | Middle-drag pans | Drag ADSR | Right-drag region & drag highlight to DAW";
}

void PlayWaveformStage::setAsset(std::shared_ptr<const LoadedPlayAsset> next)
{
    const bool newFile = (asset == nullptr && next != nullptr)
        || (asset != nullptr && next == nullptr)
        || (asset != nullptr && next != nullptr
            && (asset->file != next->file || asset->subProgramIndex != next->subProgramIndex
                || asset->selectedSourceIndex != next->selectedSourceIndex));
    asset = std::move(next);
    if (newFile)
    {
        clearDragSelection();
        resetZoom();
    }
    resized();
    repaint();
}

void PlayWaveformStage::setShowSliceEnvelope(bool show)
{
    if (showSliceEnvelope != show)
    {
        showSliceEnvelope = show;
        hoveredNodeIndex = -1;
        dragNodeIndex = -1;
        repaint();
    }
}

void PlayWaveformStage::setMode(PlayMode m)
{
    cancelMsegDrag();
    mode = m;
    clearDragSelection();
    if (a440Btn != nullptr) a440Btn->setVisible(mode != PlayMode::Slice);
    rootBtn.setVisible(mode != PlayMode::Slice);
    sliceAutoBtn.setVisible(mode == PlayMode::Slice);
    resized();
    repaint();
}

void PlayWaveformStage::clearDragSelection()
{
    hasCustomRegion = false;
    customSelStart = 0.0;
    customSelEnd = 0.0;
    draggingRightSelection = false;
    selSliceAnchor = -1;
    selSliceFirst = -1;
    selSliceLast = -1;
    hoverOverCustomSel = false;
    repaint();
}

void PlayWaveformStage::setSingleEnvelope(const EnvelopeCurve& env)
{
    singleEnv = env;
    singleEnv.sanitise();
    repaint();
}

void PlayWaveformStage::setSlices(const std::vector<SliceRegion>& s, int sel)
{
    slices = s;
    selectedSlice = juce::jlimit(0, juce::jmax(0, (int) slices.size() - 1), sel);
    repaint();
}

void PlayWaveformStage::setTelemetry(const PlayTelemetrySnapshot& tel)
{
    const bool modMoved = std::abs(telemetry.modStartNorm - tel.modStartNorm) > 0.002f
        || std::abs(telemetry.lastTriggerStartNorm - tel.lastTriggerStartNorm) > 0.002f;
    const bool changed = telemetry.activeVoices != tel.activeVoices
        || telemetry.playheadCount != tel.playheadCount
        || telemetry.activeSliceMask != tel.activeSliceMask
        || modMoved;
    telemetry = tel;
    if (changed || tel.activeVoices > 0)
        repaint();
}

void PlayWaveformStage::setRootChipText(const juce::String& rootText)
{
    rootChipText = rootText;
    rootBtn.setButtonText(rootChipText);
}

void PlayWaveformStage::setRefToneEnabled(bool on)
{
    if (a440Btn != nullptr)
        a440Btn->setToggleState(on, juce::dontSendNotification);
}

bool PlayWaveformStage::isRefToneEnabled() const noexcept
{
    return a440Btn != nullptr && a440Btn->getToggleState();
}

juce::Button& PlayWaveformStage::a440Button() noexcept
{
    return *a440Btn;
}

juce::Rectangle<float> PlayWaveformStage::adsrCurveRect(const juce::Rectangle<float>& waveR) const
{
    const auto base = waveR.withTrimmedTop(kRailH + 6.0f).withTrimmedBottom(6.0f).reduced(12.0f, 10.0f);
    if (mode == PlayMode::Oneshot && state != nullptr)
    {
        const float sNorm = std::clamp(state->getRawParameterValue(params::startPos)->load(), 0.0f, 0.95f);
        const float eNorm = std::clamp(std::max(sNorm + 0.01f, state->getRawParameterValue(params::endPos)->load()), 0.05f, 1.0f);
        const float sx = normToX(sNorm, waveR);
        const float ex = normToX(eNorm, waveR);
        const float leftX = std::clamp(sx, base.getX(), std::max(base.getX(), base.getRight() - 44.0f));
        const float rightX = std::clamp(ex, std::min(base.getRight(), leftX + 44.0f), base.getRight());
        return { leftX, base.getY(), std::max(40.0f, rightX - leftX), base.getHeight() };
    }
    return base;
}

juce::Rectangle<float> PlayWaveformStage::adsrBoundsForTest() const
{
    return adsrCurveRect(waveRect());
}

float PlayWaveformStage::visualGainScale() const noexcept
{
    if (state == nullptr) return 1.0f;
    const auto* p = state->getRawParameterValue(params::volumeDb);
    if (p == nullptr) return 1.0f;
    const float db = p->load(std::memory_order_relaxed);
    if (db <= -47.9f) return 0.0f;
    return std::clamp(std::pow(10.0f, db / 20.0f), 0.0f, 4.0f);
}

void PlayWaveformStage::resetZoom()
{
    viewStart = 0.0;
    viewEnd = 1.0;
    updateZoomResetButton();
    resized();
    repaint();
}

void PlayWaveformStage::setViewRange(double startNorm, double endNorm)
{
    const double s = std::clamp(startNorm, 0.0, 0.996);
    const double e = std::clamp(endNorm, s + 0.004, 1.0);
    viewStart = s;
    viewEnd = e;
    updateZoomResetButton();
    resized();
    repaint();
}

void PlayWaveformStage::updateZoomResetButton()
{
    const double span = std::max(0.004, viewEnd - viewStart);
    const bool zoomed = span < 0.999;
    zoomResetBtn.setVisible(zoomed);
    if (zoomed)
        zoomResetBtn.setButtonText(juce::String(1.0 / span, 1) + juce::String::fromUTF8("\xc3\x97"));
}

void PlayWaveformStage::zoomAround(float anchorX, double zoomFactor)
{
    const auto r = waveRect();
    if (r.getWidth() <= 1.0f || asset == nullptr) return;
    const double focusNorm = xToNorm(anchorX, r);
    const double curSpan = std::max(0.004, viewEnd - viewStart);
    const double newSpan = std::clamp(curSpan / zoomFactor, 0.004, 1.0);
    const double ratio = std::clamp((focusNorm - viewStart) / curSpan, 0.0, 1.0);
    viewStart = std::clamp(focusNorm - ratio * newSpan, 0.0, 1.0 - newSpan);
    viewEnd = viewStart + newSpan;
    updateZoomResetButton();
    resized();
    repaint();
}

float PlayWaveformStage::normToX(double norm, const juce::Rectangle<float>& r) const noexcept
{
    const double span = std::max(0.0001, viewEnd - viewStart);
    return r.getX() + (float) (((norm - viewStart) / span) * (double) r.getWidth());
}

double PlayWaveformStage::xToNorm(float x, const juce::Rectangle<float>& r) const noexcept
{
    if (r.getWidth() <= 1.0f) return viewStart;
    const double span = std::max(0.0001, viewEnd - viewStart);
    const double frac = (double) (x - r.getX()) / (double) r.getWidth();
    return std::clamp(viewStart + frac * span, 0.0, 1.0);
}

float PlayWaveformStage::snapNorm(float norm, bool bypassSnap) const noexcept
{
    if (bypassSnap || asset == nullptr || asset->primaryAudio == nullptr || asset->primaryAudio->frames <= 2)
        return std::clamp(norm, 0.0f, 1.0f);
    if (mode == PlayMode::Loop && state != nullptr)
    {
        if (auto* p = state->getRawParameterValue(params::loopSnapZero); p != nullptr && p->load() < 0.5f)
            return std::clamp(norm, 0.0f, 1.0f);
    }
    const auto& audio = *asset->primaryAudio;
    const int64_t target = (int64_t) std::llround((double) std::clamp(norm, 0.0f, 1.0f) * (double) (audio.frames - 1));
    const int64_t radius = std::max<int64_t>(16, (int64_t) std::llround((double) audio.sampleRate * 0.005));
    const int64_t snapped = snapToNearestZeroCrossing(audio, target, radius);
    return std::clamp((float) ((double) snapped / (double) (audio.frames - 1)), 0.0f, 1.0f);
}

ExportResult PlayWaveformStage::exportActiveSelectionToFolder(const juce::File& folder) const
{
    if (asset == nullptr || asset->primaryAudio == nullptr || asset->primaryAudio->frames <= 0)
        return { false, {}, "No audio loaded" };
    const auto& audio = *asset->primaryAudio;
    const double sr = std::max(1.0, (double) audio.sampleRate);
    const double totalSec = (double) audio.frames / sr;

    double startSec = 0.0;
    double endSec = totalSec;
    juce::String stem = asset->displayName.isNotEmpty() ? asset->displayName : "sample";

    if (hasCustomRegionSelection())
    {
        startSec = std::clamp(customSelStart, 0.0, 1.0) * totalSec;
        endSec = std::clamp(customSelEnd, 0.0, 1.0) * totalSec;
        stem << "_sel";
    }
    else if (mode == PlayMode::Oneshot && state != nullptr)
    {
        const float sNorm = state->getRawParameterValue(params::startPos)->load();
        const float eNorm = std::max(sNorm + 0.005f, state->getRawParameterValue(params::endPos)->load());
        startSec = (double) sNorm * totalSec;
        endSec = (double) std::min(1.0f, eNorm) * totalSec;
    }
    else if (mode == PlayMode::Loop && state != nullptr)
    {
        float sNorm = state->getRawParameterValue(params::loopStart)->load();
        float eNorm = std::max(sNorm + 0.005f, state->getRawParameterValue(params::loopEnd)->load());
        if (auto* p = state->getRawParameterValue(params::loopSnapZero); p != nullptr && p->load() >= 0.5f)
        {
            sNorm = snapNorm(sNorm, false);
            eNorm = std::max(sNorm + 0.005f, snapNorm(eNorm, false));
        }
        startSec = (double) sNorm * totalSec;
        endSec = (double) std::min(1.0f, eNorm) * totalSec;
        stem << "_loop";
    }
    else if (mode == PlayMode::Slice && ! slices.empty())
    {
        const int idx = juce::jlimit(0, (int) slices.size() - 1, selectedSlice);
        const auto& sl = slices[(size_t) idx];
        startSec = (double) sl.startFrame / sr;
        endSec = (double) std::max(sl.startFrame + 1, sl.endFrame) / sr;
        stem << "_s" << juce::String(idx + 1).paddedLeft('0', 2);
    }

    if (endSec <= startSec)
        return { false, {}, "Selection is empty" };
    return AudioExporter().exportSampleSelection(audio, stem, startSec, endSec, folder);
}

std::vector<ExportResult> PlayWaveformStage::exportActiveSelectionsToFolder(const juce::File& folder) const
{
    std::vector<ExportResult> results;
    if (asset == nullptr || asset->primaryAudio == nullptr || asset->primaryAudio->frames <= 0)
        return results;
    if (hasMultiSliceSelection() && ! slices.empty())
    {
        const auto& audio = *asset->primaryAudio;
        const double sr = std::max(1.0, (double) audio.sampleRate);
        const int lo = juce::jlimit(0, (int) slices.size() - 1, selSliceFirst);
        const int hi = juce::jlimit(lo, (int) slices.size() - 1, selSliceLast);
        const juce::String baseStem = asset->displayName.isNotEmpty() ? asset->displayName : "sample";
        AudioExporter exporter;
        for (int idx = lo; idx <= hi; ++idx)
        {
            const auto& sl = slices[(size_t) idx];
            const double startSec = (double) sl.startFrame / sr;
            const double endSec = (double) std::max(sl.startFrame + 1, sl.endFrame) / sr;
            if (endSec <= startSec) continue;
            const juce::String stem = baseStem + "_s" + juce::String(idx + 1).paddedLeft('0', 2);
            results.push_back(exporter.exportSampleSelection(audio, stem, startSec, endSec, folder));
        }
        return results;
    }
    results.push_back(exportActiveSelectionToFolder(folder));
    return results;
}

void PlayWaveformStage::triggerExternalDragFrom(juce::Component* sourceComp)
{
    const auto dragDir = AudioExporter::defaultExportFolder().getChildFile("drag/play");
    const auto results = exportActiveSelectionsToFolder(dragDir);
    juce::StringArray files;
    for (const auto& res : results)
        if (res.success && res.file.existsAsFile())
            files.add(res.file.getFullPathName());
    if (files.isEmpty()) return;

    auto* src = sourceComp != nullptr ? sourceComp : this;
    if (onExternalDragFilesRequested != nullptr)
    {
        onExternalDragFilesRequested(files, src);
        return;
    }
    if (files.size() == 1 && onExternalDragRequested != nullptr)
    {
        onExternalDragRequested(juce::File(files[0]), src);
        return;
    }
    juce::DragAndDropContainer::performExternalDragDropOfFiles(files, false, src);
}

juce::Rectangle<float> PlayWaveformStage::waveRect() const
{
    return juce::Rectangle<float>(kWavePadX, (float) kHeaderH + 4.0f,
                                  juce::jmax(40.0f, (float) getWidth() - kWavePadX * 2.0f),
                                  juce::jmax(60.0f, (float) getHeight() - (float) kHeaderH - 4.0f - kWavePadBottom));
}

juce::Rectangle<float> PlayWaveformStage::markerRailRect() const
{
    const auto r = waveRect();
    return { r.getX(), r.getY(), r.getWidth(), kRailH };
}

juce::Rectangle<float> PlayWaveformStage::activeEnvelopeRect() const
{
    const auto r = waveRect().withTrimmedTop(kRailH + 6.0f).withTrimmedBottom(12.0f);
    if (mode == PlayMode::Slice && asset != nullptr && asset->primaryAudio != nullptr
        && ! slices.empty() && selectedSlice >= 0 && selectedSlice < (int) slices.size())
    {
        const double total = std::max(1.0, (double) asset->primaryAudio->frames);
        const auto& sl = slices[(size_t) selectedSlice];
        const float x0 = normToX((double) sl.startFrame / total, r);
        const float x1 = normToX((double) sl.endFrame / total, r);
        return juce::Rectangle<float>(x0 + 6.0f, r.getY(), juce::jmax(18.0f, x1 - x0 - 12.0f), r.getHeight());
    }
    if (editingMseg() && state != nullptr)
    {
        const float start = state->getRawParameterValue(params::startPos)->load();
        const float end = std::max(start + 0.005f, state->getRawParameterValue(params::endPos)->load());
        const float x = normToX(start, waveRect());
        return { x, r.getY(), normToX(end, waveRect()) - x, r.getHeight() };
    }
    return r.reduced(10.0f, 0.0f);
}

EnvelopeCurve& PlayWaveformStage::editableCurve()
{
    if (mode == PlayMode::Slice && ! slices.empty() && selectedSlice >= 0 && selectedSlice < (int) slices.size())
        return slices[(size_t) selectedSlice].envelope;
    return editingMseg() ? msegCurve : singleEnv;
}

const EnvelopeCurve& PlayWaveformStage::editableCurve() const
{
    if (mode == PlayMode::Slice && ! slices.empty() && selectedSlice >= 0 && selectedSlice < (int) slices.size())
        return slices[(size_t) selectedSlice].envelope;
    return editingMseg() ? msegCurve : singleEnv;
}

void PlayWaveformStage::resized()
{
    const int cy = (kHeaderH - 26) / 2;
    prevBtn.setBounds(12, cy, 26, 26);
    nextBtn.setBounds(42, cy, 26, 26);

    int rx = getWidth() - 12;
    if (rootBtn.isVisible())
    {
        rootBtn.setBounds(rx - 90, cy, 90, 26);
        rx -= 96;
    }
    if (a440Btn != nullptr && a440Btn->isVisible())
    {
        a440Btn->setBounds(rx - 64, cy, 64, 26);
        rx -= 70;
    }
    if (sliceAutoBtn.isVisible())
    {
        sliceAutoBtn.setBounds(rx - 52, cy, 52, 26);
        rx -= 58;
    }
    if (zoomResetBtn.isVisible())
    {
        zoomResetBtn.setBounds(rx - 48, cy, 48, 26);
    }
}

void PlayWaveformStage::paint(juce::Graphics& g)
{
    const auto outer = getLocalBounds().toFloat();
    g.setColour(theme::panel);
    g.fillRoundedRectangle(outer, studio::panelRadius);
    g.setColour(fileDragHover ? theme::accent : theme::line);
    g.drawRoundedRectangle(outer.reduced(0.5f), studio::panelRadius, fileDragHover ? 2.0f : 1.0f);

    // Header separator
    g.setColour(theme::line.withAlpha(0.7f));
    g.drawHorizontalLine(kHeaderH, 10.0f, outer.getRight() - 10.0f);

    // Right limit for title & badges
    int rightLimit = getWidth() - 14;
    if (zoomResetBtn.isVisible()) rightLimit = juce::jmin(rightLimit, zoomResetBtn.getX() - 10);
    if (sliceAutoBtn.isVisible()) rightLimit = juce::jmin(rightLimit, sliceAutoBtn.getX() - 10);
    if (rootBtn.isVisible()) rightLimit = juce::jmin(rightLimit, rootBtn.getX() - 10);
    if (a440Btn != nullptr && a440Btn->isVisible()) rightLimit = juce::jmin(rightLimit, a440Btn->getX() - 10);

    // Subtle slice count badge in Slice mode
    if (mode == PlayMode::Slice && ! slices.empty())
    {
        const juce::String countText = juce::String((int) slices.size()) + " slices";
        const int cw = 62;
        rightLimit -= cw + 8;
        const auto pill = juce::Rectangle<float>((float) (rightLimit + 4), (float) (kHeaderH - 22) * 0.5f, (float) cw, 22.0f);
        g.setColour(theme::raised);
        g.fillRoundedRectangle(pill, 5.0f);
        g.setColour(theme::line);
        g.drawRoundedRectangle(pill.reduced(0.5f), 5.0f, 1.0f);
        g.setFont(fonts::font(10.5f, fonts::Weight::semiBold));
        g.setColour(theme::muted);
        g.drawText(countText, pill, juce::Justification::centred, false);
    }

    const int titleX = 78;
    const int titleW = juce::jmax(60, rightLimit - titleX);
    if (asset != nullptr)
    {
        juce::String title = asset->displayName;
        if (asset->isTrackerModule && asset->subProgramIndex < (int) asset->samples.size())
            title << juce::String::fromUTF8("  \xc2\xb7  ") << asset->samples[(size_t) asset->subProgramIndex].name;
        g.setFont(fonts::font(14.0f, fonts::Weight::semiBold));
        g.setColour(theme::text);
        const int badgeW = asset->formatLabel.isNotEmpty() ? 46 : 0;
        g.drawFittedText(title, titleX, 0, juce::jmax(40, titleW - badgeW - 8), kHeaderH,
                         juce::Justification::centredLeft, 1);

        if (badgeW > 0)
        {
            const int tw = juce::jmin(titleW - badgeW - 8,
                                      (int) std::ceil(juce::GlyphArrangement::getStringWidth(g.getCurrentFont(), title)) + 10);
            const auto pill = juce::Rectangle<float>((float) (titleX + tw), (float) (kHeaderH - 20) * 0.5f,
                                                     (float) badgeW, 20.0f);
            g.setColour(theme::raised);
            g.fillRoundedRectangle(pill, 5.0f);
            g.setColour(theme::line);
            g.drawRoundedRectangle(pill.reduced(0.5f), 5.0f, 1.0f);
            g.setFont(fonts::font(10.0f, fonts::Weight::semiBold));
            g.setColour(theme::accent);
            g.drawText(asset->formatLabel, pill, juce::Justification::centred, false);
        }
    }
    else
    {
        g.setFont(fonts::font(13.0f, fonts::Weight::medium));
        g.setColour(theme::muted);
        g.drawText(juce::String::fromUTF8("No sample loaded \xe2\x80\x94 select from sidebar or drop a file"),
                   titleX, 0, titleW, kHeaderH, juce::Justification::centredLeft, true);
    }

    // Main waveform canvas
    const auto r = waveRect();
    g.setColour(theme::table);
    g.fillRoundedRectangle(r, 8.0f);
    g.setColour(theme::line.withAlpha(0.85f));
    g.drawRoundedRectangle(r.reduced(0.5f), 8.0f, 1.0f);

    if (asset == nullptr || asset->primaryPeaks.maxPeaks.empty())
    {
        g.setFont(fonts::font(13.0f));
        g.setColour(theme::muted.withAlpha(0.75f));
        g.drawText(fileDragHover ? "Drop audio or instrument file to load"
                                 : "Select a sample, loop, tracker module or SF2/SFZ/EXS instrument",
                   r, juce::Justification::centred, false);
        return;
    }

    g.saveState();
    juce::Path clip;
    clip.addRoundedRectangle(r.reduced(1.0f), 7.0f);
    g.reduceClipRegion(clip);

    // Subtle top marker rail band
    g.setColour(theme::panel.withAlpha(0.45f));
    g.fillRect(r.getX(), r.getY(), r.getWidth(), kRailH);
    g.setColour(theme::line.withAlpha(0.5f));
    g.drawHorizontalLine(juce::roundToInt(r.getY() + kRailH), r.getX(), r.getRight());

    // Quarter-grid vertical lines in normalized space + center zero line
    g.setColour(theme::line.withAlpha(0.28f));
    const double span = std::max(0.004, viewEnd - viewStart);
    const double step = span > 0.5 ? 0.25 : (span > 0.2 ? 0.1 : (span > 0.05 ? 0.025 : 0.01));
    for (double t = std::ceil(viewStart / step) * step; t < viewEnd; t += step)
    {
        const float gx = normToX(t, r);
        g.drawVerticalLine(juce::roundToInt(gx), r.getY() + kRailH, r.getBottom());
    }
    const auto waveBody = r.withTrimmedTop(kRailH + 6.0f).withTrimmedBottom(6.0f);
    g.setColour(theme::line.withAlpha(0.55f));
    g.drawHorizontalLine(juce::roundToInt(waveBody.getCentreY()), r.getX(), r.getRight());

    const auto cyan = theme::isDark ? juce::Colour(0xff4fc3f7) : juce::Colour(0xff0e7490);
    const auto amber = theme::isDark ? juce::Colour(0xffffb74d) : juce::Colour(0xffb45309);

    // Mode-specific regions behind waveform
    if (mode == PlayMode::Oneshot && state != nullptr)
    {
        const float sNorm = state->getRawParameterValue(params::startPos)->load();
        const float eNorm = std::max(sNorm + 0.01f, state->getRawParameterValue(params::endPos)->load());
        const float randNorm = state->getRawParameterValue(params::startRand)->load();
        const float modDepth = state->getRawParameterValue(params::startModDepth)->load();
        bool hasMatrixStartMod = false;
        for (int mi = 0; mi < maxModSlots; ++mi)
        {
            const auto ms = (ModSource) std::lround(state->getRawParameterValue(params::modSlotSrc[(size_t) mi])->load());
            const auto md = (ModTarget) std::lround(state->getRawParameterValue(params::modSlotDst[(size_t) mi])->load());
            const float ma = state->getRawParameterValue(params::modSlotAmt[(size_t) mi])->load();
            if (md == ModTarget::SampleStart && ms != ModSource::Off && std::abs(ma) > 0.005f)
            {
                hasMatrixStartMod = true;
                break;
            }
        }
        const bool startModActive = (std::abs(modDepth) > 0.005f) || hasMatrixStartMod;
        const float sx = normToX(sNorm, r);
        const float ex = normToX(eNorm, r);

        // Dim outside [start, end]
        g.setColour(theme::background.withAlpha(0.62f));
        if (sx > r.getX()) g.fillRect(r.getX(), r.getY() + kRailH, sx - r.getX(), r.getHeight() - kRailH);
        if (ex < r.getRight()) g.fillRect(ex, r.getY() + kRailH, r.getRight() - ex, r.getHeight() - kRailH);

        // Top rail active range bar
        const bool rangeActive = (hoverTarget == DragTarget::OneshotRange || dragTarget == DragTarget::OneshotRange);
        g.setColour(theme::accent.withAlpha(rangeActive ? 0.34f : 0.16f));
        g.fillRect(sx, r.getY(), std::max(2.0f, ex - sx), kRailH);

        // Start Rand zone
        const float modStart = startModActive ? telemetry.modStartNorm : sNorm;
        const float msx = normToX(modStart, r);
        if (randNorm > 0.005f)
        {
            const float rw = (ex - msx) * randNorm;
            if (rw > 1.0f)
            {
                g.setColour(cyan.withAlpha(0.11f));
                g.fillRect(msx, r.getY() + kRailH, rw, r.getHeight() - kRailH);
                g.setColour(cyan.withAlpha(0.45f));
                g.drawLine(msx + rw, r.getY() + kRailH, msx + rw, r.getBottom(), 1.0f);
            }
        }
        // Start Mod live indicator
        if (startModActive)
        {
            const float dashLengths[] = { 4.0f, 3.0f };
            g.setColour(cyan.withAlpha(0.8f));
            g.drawDashedLine(juce::Line<float>(msx, r.getY() + kRailH, msx, r.getBottom()), dashLengths, 2, 1.4f);
            g.fillEllipse(msx - 3.0f, r.getY() + kRailH - 3.0f, 6.0f, 6.0f);
        }
        // Last trigger start hairline
        if (telemetry.lastTriggerStartNorm >= 0.0f && (randNorm > 0.005f || startModActive))
        {
            const float tx = normToX(telemetry.lastTriggerStartNorm, r);
            g.setColour(amber.withAlpha(0.65f));
            g.drawLine(tx, r.getY() + kRailH, tx, r.getBottom(), 1.0f);
        }
    }
    else if (mode == PlayMode::Loop && state != nullptr)
    {
        const float ls = state->getRawParameterValue(params::loopStart)->load();
        const float le = std::max(ls + 0.02f, state->getRawParameterValue(params::loopEnd)->load());
        const float xf = std::clamp(state->getRawParameterValue(params::loopCrossfade)->load(), 0.0f, 0.5f);
        const float x0 = normToX(ls, r);
        const float x1 = normToX(le, r);

        // Dim outside loop
        g.setColour(theme::background.withAlpha(0.58f));
        if (x0 > r.getX()) g.fillRect(r.getX(), r.getY() + kRailH, x0 - r.getX(), r.getHeight() - kRailH);
        if (x1 < r.getRight()) g.fillRect(x1, r.getY() + kRailH, r.getRight() - x1, r.getHeight() - kRailH);

        // Top rail active loop bar
        const bool rangeActive = (hoverTarget == DragTarget::LoopRange || dragTarget == DragTarget::LoopRange);
        g.setColour(cyan.withAlpha(rangeActive ? 0.36f : 0.16f));
        g.fillRect(x0, r.getY(), std::max(2.0f, x1 - x0), kRailH);

        // Highlight crossfade source bracket only in Forward/Sustain modes (Ping-Pong bounces inside [L..E])
        const auto loopDir = (LoopDirection) (int) std::lround(state->getRawParameterValue(params::loopDirection)->load());
        const float loopFrac = le - ls;
        const float xfFrac = loopFrac * xf;
        if (loopDir != LoopDirection::PingPong && xfFrac > 0.002f)
        {
            const bool selfOverlap = (ls < xfFrac);
            const float srcStart = selfOverlap ? ls : (ls - xfFrac);
            const float srcEnd = selfOverlap ? (ls + xfFrac) : ls;
            const float sx0 = normToX(srcStart, r);
            const float sx1 = normToX(srcEnd, r);
            g.setColour(amber.withAlpha(0.11f));
            g.fillRect(sx0, r.getY() + kRailH, std::max(1.0f, sx1 - sx0), r.getHeight() - kRailH);
            g.setColour(amber.withAlpha(0.42f));
            g.drawLine(sx0, r.getY() + kRailH, sx0, r.getY() + kRailH + 6.0f, 1.4f);
            g.drawLine(sx0, r.getY() + kRailH + 1.0f, sx1, r.getY() + kRailH + 1.0f, 1.4f);
        }
    }
    else if (mode == PlayMode::Slice && asset->primaryAudio != nullptr && ! slices.empty())
    {
        const double total = std::max(1.0, (double) asset->primaryAudio->frames);
        const int startNote = state != nullptr ? (int) std::lround(state->getRawParameterValue(params::sliceStartNote)->load()) : 36;
        for (size_t i = 0; i < slices.size(); ++i)
        {
            const float x0 = normToX((double) slices[i].startFrame / total, r);
            const float x1 = normToX((double) slices[i].endFrame / total, r);
            if (x1 < r.getX() || x0 > r.getRight()) continue;
            const bool isSel = ((int) i == selectedSlice);
            const bool isPlaying = (i < 64) && ((telemetry.activeSliceMask & (1ULL << i)) != 0);
            if (isPlaying)
            {
                g.setColour(cyan.withAlpha(0.18f));
                g.fillRect(x0, r.getY() + kRailH, x1 - x0, r.getHeight() - kRailH);
            }
            else if (isSel)
            {
                g.setColour(theme::accent.withAlpha(0.09f));
                g.fillRect(x0, r.getY() + kRailH, x1 - x0, r.getHeight() - kRailH);
            }
            const bool isSliceHov = ((int) i == hoveredSliceIndex || (int) i == dragSliceIndex);
            g.setColour(isSliceHov ? cyan : (isSel ? theme::accent.withAlpha(0.78f) : theme::line.brighter(0.25f)));
            g.drawLine(x0, r.getY(), x0, r.getBottom(), (isSel || isSliceHov) ? 1.8f : 1.0f);
            if (x1 - x0 > 24.0f)
            {
                g.setFont(fonts::font(9.5f, fonts::Weight::semiBold));
                g.setColour(isSel ? theme::accent : theme::muted);
                g.drawText(midiNoteName(startNote + (int) i),
                           juce::Rectangle<float>(x0 + 4.0f, r.getY() + 1.0f, 36.0f, kRailH - 2.0f),
                           juce::Justification::centredLeft, false);
            }
        }
    }

    // Crisp waveform (uses full PCM when zoomed in!)
    paintWaveform(g, waveBody);

    // FL-Studio crossfade curves & blended ghost waveform on top of waveform in Forward/Sustain Loop modes
    if (mode == PlayMode::Loop && state != nullptr)
    {
        const auto loopDir = (LoopDirection) (int) std::lround(state->getRawParameterValue(params::loopDirection)->load());
        if (loopDir != LoopDirection::PingPong)
        {
            const float ls = state->getRawParameterValue(params::loopStart)->load();
            const float le = std::max(ls + 0.02f, state->getRawParameterValue(params::loopEnd)->load());
            const float xf = std::clamp(state->getRawParameterValue(params::loopCrossfade)->load(), 0.0f, 0.5f);
            paintCrossfadeRegion(g, waveBody, ls, le, xf);
        }
    }
    else if (mode == PlayMode::Oneshot && state != nullptr)
    {
        const float sNorm = std::clamp(state->getRawParameterValue(params::startPos)->load(), 0.0f, 0.95f);
        const float eNorm = std::clamp(std::max(sNorm + 0.01f, state->getRawParameterValue(params::endPos)->load()), 0.05f, 1.0f);
        const float fIn = std::clamp(state->getRawParameterValue(params::oneshotFadeIn)->load(), 0.0f, 0.5f);
        const float fOut = std::clamp(state->getRawParameterValue(params::oneshotFadeOut)->load(), 0.0f, 0.5f);
        const float span = eNorm - sNorm;
        const auto amber = theme::isDark ? juce::Colour(0xffffb74d) : juce::Colour(0xffb45309);
        const float yTop = r.getY() + kRailH;
        const float yBot = r.getBottom();
        const float yH = yBot - yTop;
        auto drawFadeSlope = [&](float x0, float x1, bool fadeIn)
        {
            if (x1 - x0 < 2.0f || x1 < r.getX() || x0 > r.getRight()) return;
            juce::Path shade, stroke;
            constexpr int steps = 40;
            shade.startNewSubPath(x0, yTop);
            for (int i = 0; i <= steps; ++i)
            {
                const float t = (float) i / (float) steps;
                const float x = x0 + t * (x1 - x0);
                const float gain = fadeIn ? std::sin(t * kHalfPi) : std::sin((1.0f - t) * kHalfPi);
                const float y = yBot - gain * yH;
                shade.lineTo(x, y);
                if (i == 0) stroke.startNewSubPath(x, y);
                else stroke.lineTo(x, y);
            }
            shade.lineTo(x1, yTop);
            shade.closeSubPath();
            g.setColour(theme::table.withAlpha(theme::isDark ? 0.42f : 0.34f));
            g.fillPath(shade);
            g.setColour(amber.withAlpha(0.82f));
            g.strokePath(stroke, juce::PathStrokeType(1.45f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        };
        if (fIn > 0.002f)
            drawFadeSlope(normToX(sNorm, r), normToX(sNorm + span * fIn, r), true);
        if (fOut > 0.002f)
            drawFadeSlope(normToX(eNorm - span * fOut, r), normToX(eNorm, r), false);
    }

    // Marker flags on top rail
    auto drawFlag = [&](float x, const char* txt, juce::Colour col, bool alignRight, bool hot)
    {
        const float fw = hot ? 17.0f : 15.0f;
        const float fh = hot ? 15.0f : 13.0f;
        const float fx = alignRight ? (x - fw + 1.0f) : (x - 1.0f);
        const float fy = r.getY() + (kRailH - fh) * 0.5f;
        g.setColour(hot ? col.brighter(0.25f) : col);
        g.drawLine(x, r.getY(), x, r.getBottom(), hot ? 2.4f : 1.8f);
        g.fillRoundedRectangle(fx, fy, fw, fh, 3.0f);
        g.setColour(theme::table);
        g.setFont(fonts::font(9.0f, fonts::Weight::bold));
        g.drawText(txt, juce::Rectangle<float>(fx, fy, fw, fh), juce::Justification::centred);
    };

    if (mode == PlayMode::Oneshot && state != nullptr)
    {
        const float sNorm = state->getRawParameterValue(params::startPos)->load();
        const float eNorm = std::max(sNorm + 0.01f, state->getRawParameterValue(params::endPos)->load());
        drawFlag(normToX(sNorm, r), "S", theme::accent, false,
                 hoverTarget == DragTarget::StartMarker || dragTarget == DragTarget::StartMarker);
        drawFlag(normToX(eNorm, r), "E", theme::accent, true,
                 hoverTarget == DragTarget::EndMarker || dragTarget == DragTarget::EndMarker);
    }
    else if (mode == PlayMode::Loop && state != nullptr)
    {
        const float ls = state->getRawParameterValue(params::loopStart)->load();
        const float le = std::max(ls + 0.02f, state->getRawParameterValue(params::loopEnd)->load());
        drawFlag(normToX(ls, r), "L", cyan, false,
                 hoverTarget == DragTarget::LoopStart || dragTarget == DragTarget::LoopStart);
        drawFlag(normToX(le, r), "E", cyan, true,
                 hoverTarget == DragTarget::LoopEnd || dragTarget == DragTarget::LoopEnd);
    }

    // Live animated playheads
    if (telemetry.playheadCount > 0)
    {
        for (int i = 0; i < telemetry.playheadCount; ++i)
        {
            const float px = normToX(telemetry.playheads[(size_t) i], r);
            if (px >= r.getX() && px <= r.getRight())
            {
                g.setColour(theme::text.withAlpha(0.88f));
                g.drawLine(px, r.getY() + kRailH, px, r.getBottom(), 1.5f);
            }
        }
    }

    if (editingMseg())
    {
        auto area = activeEnvelopeRect();
        juce::Graphics::ScopedSaveState clip(g);
        g.reduceClipRegion(waveRect().toNearestInt());
        g.setColour(theme::muted);
        g.drawHorizontalLine(juce::roundToInt(area.getCentreY()), area.getX(), area.getRight());
        paintEnvelope(g, area, msegCurve, true);
    }
    else
    // Envelope overlay (hidden in Loop mode; hidden by default in Slice mode until toggled ON)
    if (mode == PlayMode::Slice)
    {
        if (showSliceEnvelope)
            paintEnvelope(g, activeEnvelopeRect(), editableCurve(), true);
    }
    else if (mode == PlayMode::Oneshot || mode == PlayMode::Instrument)
    {
        paintAdsrCurve(g, adsrCurveRect(r));
    }

    // Floating marker readout pill during drag
    if (dragTarget != DragTarget::None && dragTarget != DragTarget::Pan && dragTarget != DragTarget::EnvNode
        && readoutText.isNotEmpty() && readoutX >= 0.0f)
    {
        paintMarkerReadout(g, r, readoutX, readoutText);
    }

    // Right-click custom region or multi-slice selection highlight (draggable to DAW)
    if (hasCustomRegionSelection())
    {
        const float sx = normToX(customSelStart, r);
        const float ex = normToX(customSelEnd, r);
        const float selW = std::max(2.0f, ex - sx);
        const auto band = juce::Rectangle<float>(sx, r.getY() + kRailH, selW, r.getHeight() - kRailH);
        g.setColour(cyan.withAlpha(0.18f));
        g.fillRect(band);
        g.setColour(cyan.withAlpha(0.92f));
        g.drawLine(sx, band.getY(), sx, band.getBottom(), 1.6f);
        g.drawLine(ex, band.getY(), ex, band.getBottom(), 1.6f);
        g.drawHorizontalLine(juce::roundToInt(band.getY()), sx, ex);
        g.drawHorizontalLine(juce::roundToInt(band.getBottom() - 1.0f), sx, ex);

        double sr = 44100.0;
        double frames = 0.0;
        if (asset != nullptr && asset->primaryAudio != nullptr)
        {
            sr = std::max(1.0, (double) asset->primaryAudio->sampleRate);
            frames = (double) asset->primaryAudio->frames;
        }
        const double durSec = (customSelEnd - customSelStart) * frames / sr;
        const juce::String durText = durSec > 0.0
            ? (durSec < 1.0 ? juce::String(juce::roundToInt(durSec * 1000.0)) + " ms" : juce::String(durSec, 2) + " s")
            : juce::String(juce::roundToInt((customSelEnd - customSelStart) * 100.0)) + "%";
        const juce::String badgeText = durText + juce::String::fromUTF8(" \xc2\xb7 Drag to DAW");
        const auto bFont = fonts::font(9.5f, fonts::Weight::semiBold);
        const float bW = juce::GlyphArrangement::getStringWidth(bFont, badgeText) + 14.0f;
        const float bx = std::clamp(sx + (selW - bW) * 0.5f, r.getX() + 4.0f, r.getRight() - bW - 4.0f);
        const auto pill = juce::Rectangle<float>(bx, band.getY() + 6.0f, bW, 18.0f);
        g.setColour(theme::panel.withAlpha(0.94f));
        g.fillRoundedRectangle(pill, 4.5f);
        g.setColour(cyan);
        g.drawRoundedRectangle(pill.reduced(0.5f), 4.5f, 1.0f);
        g.setFont(bFont);
        g.setColour(theme::text);
        g.drawText(badgeText, pill, juce::Justification::centred, false);
    }
    else if (hasMultiSliceSelection() && asset != nullptr && asset->primaryAudio != nullptr && ! slices.empty())
    {
        const double total = std::max(1.0, (double) asset->primaryAudio->frames);
        const int lo = juce::jlimit(0, (int) slices.size() - 1, selSliceFirst);
        const int hi = juce::jlimit(lo, (int) slices.size() - 1, selSliceLast);
        const float sx = normToX((double) slices[(size_t) lo].startFrame / total, r);
        const float ex = normToX((double) slices[(size_t) hi].endFrame / total, r);
        const float selW = std::max(2.0f, ex - sx);
        const auto band = juce::Rectangle<float>(sx, r.getY() + kRailH, selW, r.getHeight() - kRailH);
        g.setColour(cyan.withAlpha(0.18f));
        g.fillRect(band);
        g.setColour(cyan.withAlpha(0.92f));
        g.drawLine(sx, band.getY(), sx, band.getBottom(), 1.8f);
        g.drawLine(ex, band.getY(), ex, band.getBottom(), 1.8f);
        g.drawHorizontalLine(juce::roundToInt(band.getY()), sx, ex);
        g.drawHorizontalLine(juce::roundToInt(band.getBottom() - 1.0f), sx, ex);

        const int cnt = hi - lo + 1;
        const juce::String badgeText = juce::String(cnt) + (cnt == 1 ? " slice" : " slices")
            + juce::String::fromUTF8(" \xc2\xb7 Drag to DAW");
        const auto bFont = fonts::font(9.5f, fonts::Weight::semiBold);
        const float bW = juce::GlyphArrangement::getStringWidth(bFont, badgeText) + 14.0f;
        const float bx = std::clamp(sx + (selW - bW) * 0.5f, r.getX() + 4.0f, r.getRight() - bW - 4.0f);
        const auto pill = juce::Rectangle<float>(bx, band.getY() + 6.0f, bW, 18.0f);
        g.setColour(theme::panel.withAlpha(0.94f));
        g.fillRoundedRectangle(pill, 4.5f);
        g.setColour(cyan);
        g.drawRoundedRectangle(pill.reduced(0.5f), 4.5f, 1.0f);
        g.setFont(bFont);
        g.setColour(theme::text);
        g.drawText(badgeText, pill, juce::Justification::centred, false);
    }

    // Zoom viewport overview bar along bottom when zoomed in
    if (span < 0.999)
    {
        const auto track = juce::Rectangle<float>(r.getX() + 6.0f, r.getBottom() - 6.0f, r.getWidth() - 12.0f, 3.0f);
        g.setColour(theme::line.withAlpha(0.45f));
        g.fillRoundedRectangle(track, 1.5f);
        const auto thumb = juce::Rectangle<float>(
            track.getX() + (float) viewStart * track.getWidth(),
            track.getY(),
            std::max(14.0f, (float) span * track.getWidth()),
            track.getHeight());
        g.setColour(theme::accent.withAlpha(0.85f));
        g.fillRoundedRectangle(thumb, 1.5f);
    }

    g.restoreState();
}

void PlayWaveformStage::paintWaveform(juce::Graphics& g, const juce::Rectangle<float>& r)
{
    if (asset == nullptr) return;
    const float cy = r.getCentreY();
    const float halfH = r.getHeight() * 0.45f;
    const float gain = visualGainScale();
    // Signature Sonicator orange waveform palette matching PreviewPanel / WaveformDisplay.
    const auto orange = theme::accent;
    const auto waveEdge = orange.withAlpha(theme::isDark ? 0.94f : 0.88f);

    const double span = viewEnd - viewStart;
    const bool useRawPcm = (span < 0.999 && asset->primaryAudio != nullptr && asset->primaryAudio->frames > 0);

    juce::Path silhouette;
    if (useRawPcm)
    {
        const auto& audio = *asset->primaryAudio;
        const bool stereo = audio.channels > 1 && ! audio.right.empty();
        const int pxW = std::max(2, juce::roundToInt(r.getWidth()));
        const int64_t fStart = std::clamp<int64_t>((int64_t) (viewStart * (double) audio.frames), 0, audio.frames - 1);
        const int64_t fEnd = std::clamp<int64_t>((int64_t) (viewEnd * (double) audio.frames), fStart + 1, audio.frames);
        const double fpp = (double) (fEnd - fStart) / (double) pxW;

        std::vector<float> mins((size_t) pxW), maxs((size_t) pxW);
        for (int px = 0; px < pxW; ++px)
        {
            const int64_t a = std::clamp<int64_t>(fStart + (int64_t) ((double) px * fpp), 0, audio.frames - 1);
            const int64_t b = std::clamp<int64_t>(fStart + (int64_t) ((double) (px + 1) * fpp), a + 1, audio.frames);
            const int64_t stride = std::max<int64_t>(1, (b - a) / 64);
            float mn = 1.0f, mx = -1.0f;
            for (int64_t f = a; f < b; f += stride)
            {
                const float s = stereo ? 0.5f * (audio.left[(size_t) f] + audio.right[(size_t) f])
                                       : audio.left[(size_t) f];
                if (s < mn) mn = s;
                if (s > mx) mx = s;
            }
            if (mn > mx) mn = mx = 0.0f;
            mins[(size_t) px] = std::clamp(mn * gain, -1.0f, 1.0f);
            maxs[(size_t) px] = std::clamp(mx * gain, -1.0f, 1.0f);
        }

        silhouette.startNewSubPath(r.getX(), cy - maxs[0] * halfH);
        for (int i = 1; i < pxW; ++i)
            silhouette.lineTo(r.getX() + (float) i, cy - maxs[(size_t) i] * halfH);
        for (int i = pxW - 1; i >= 0; --i)
            silhouette.lineTo(r.getX() + (float) i, cy - mins[(size_t) i] * halfH);
        silhouette.closeSubPath();
    }
    else
    {
        if (asset->primaryPeaks.maxPeaks.empty()) return;
        const auto& mins = asset->primaryPeaks.minPeaks;
        const auto& maxs = asset->primaryPeaks.maxPeaks;
        const size_t n = mins.size();
        silhouette.startNewSubPath(r.getX(), cy - std::clamp(maxs[0] * gain, -1.0f, 1.0f) * halfH);
        for (size_t i = 1; i < n; ++i)
        {
            const float x = r.getX() + r.getWidth() * (float) i / (float) (n - 1);
            silhouette.lineTo(x, cy - std::clamp(maxs[i] * gain, -1.0f, 1.0f) * halfH);
        }
        for (int i = (int) n - 1; i >= 0; --i)
        {
            const float x = r.getX() + r.getWidth() * (float) i / (float) (n - 1);
            silhouette.lineTo(x, cy - std::clamp(mins[(size_t) i] * gain, -1.0f, 1.0f) * halfH);
        }
        silhouette.closeSubPath();
    }

    // Build symmetric vertical orange gradient (bright at peaks, soft near zero line)
    juce::ColourGradient symGrad(orange.withAlpha(theme::isDark ? 0.62f : 0.50f), r.getX(), r.getY(),
                                 orange.withAlpha(theme::isDark ? 0.62f : 0.50f), r.getX(), r.getBottom(), false);
    symGrad.addColour(0.5, orange.withAlpha(theme::isDark ? 0.30f : 0.24f));
    g.setGradientFill(symGrad);
    g.fillPath(silhouette);
    g.setColour(waveEdge);
    g.strokePath(silhouette, juce::PathStrokeType(0.95f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
}

void PlayWaveformStage::paintCrossfadeRegion(juce::Graphics& g, const juce::Rectangle<float>& r,
                                             float ls, float le, float xf)
{
    if (asset == nullptr || asset->primaryPeaks.maxPeaks.empty() || xf <= 0.002f) return;
    const float loopFrac = le - ls;
    const float xfFrac = loopFrac * xf;
    const float xEnd = normToX(le, r);
    const float xStartXf = normToX(le - xfFrac, r);
    const float xfw = xEnd - xStartXf;
    if (xfw < 3.0f || xEnd < r.getX() || xStartXf > r.getRight()) return;

    const auto cyan = theme::isDark ? juce::Colour(0xff4fc3f7) : juce::Colour(0xff0e7490);
    const auto amber = theme::isDark ? juce::Colour(0xffffb74d) : juce::Colour(0xffb45309);
    const bool selfOverlap = (ls < xfFrac);

    // Subtle shaded overlap band
    juce::ColourGradient bandGrad(cyan.withAlpha(0.05f), xStartXf, r.getY(),
                                  cyan.withAlpha(0.18f), xEnd, r.getY(), false);
    g.setGradientFill(bandGrad);
    g.fillRect(xStartXf, r.getY() - 6.0f, xfw, r.getHeight() + 12.0f);

    // Blended waveform ghost silhouette (shows tail fading out + head fading in)
    const int steps = std::clamp((int) xfw, 12, 96);
    const float cy = r.getCentreY();
    const float halfH = r.getHeight() * 0.45f;
    const float gain = visualGainScale();
    juce::Path blended;
    for (int i = 0; i <= steps; ++i)
    {
        const float t = (float) i / (float) steps;
        const float x = xStartXf + t * xfw;
        const double tailNorm = (double) (le - xfFrac) + (double) t * (double) xfFrac;
        const double headNorm = selfOverlap
            ? (double) ls + (double) t * (double) xfFrac
            : (double) (ls - xfFrac) + (double) t * (double) xfFrac;
        const float wOut = std::cos(t * kHalfPi);
        const float wIn = std::sin(t * kHalfPi);
        const float mx = std::clamp((peakAtNorm(asset->primaryPeaks, tailNorm, true) * wOut
                       + peakAtNorm(asset->primaryPeaks, headNorm, true) * wIn) * gain, -1.0f, 1.0f);
        const float y = cy - mx * halfH;
        if (i == 0) blended.startNewSubPath(x, y);
        else blended.lineTo(x, y);
    }
    for (int i = steps; i >= 0; --i)
    {
        const float t = (float) i / (float) steps;
        const float x = xStartXf + t * xfw;
        const double tailNorm = (double) (le - xfFrac) + (double) t * (double) xfFrac;
        const double headNorm = selfOverlap
            ? (double) ls + (double) t * (double) xfFrac
            : (double) (ls - xfFrac) + (double) t * (double) xfFrac;
        const float wOut = std::cos(t * kHalfPi);
        const float wIn = std::sin(t * kHalfPi);
        const float mn = std::clamp((peakAtNorm(asset->primaryPeaks, tailNorm, false) * wOut
                       + peakAtNorm(asset->primaryPeaks, headNorm, false) * wIn) * gain, -1.0f, 1.0f);
        blended.lineTo(x, cy - mn * halfH);
    }
    blended.closeSubPath();
    g.setColour(cyan.withAlpha(0.24f));
    g.fillPath(blended);

    // Equal-power fade-out (gold cos) & fade-in (cyan sin) curves — smooth high-density paths
    juce::Path fadeOutCurve, fadeInCurve;
    constexpr int curveSteps = 96;
    for (int i = 0; i <= curveSteps; ++i)
    {
        const float t = (float) i / (float) curveSteps;
        const float x = xStartXf + t * xfw;
        const float yOut = r.getBottom() - std::cos(t * kHalfPi) * r.getHeight();
        const float yIn = r.getBottom() - std::sin(t * kHalfPi) * r.getHeight();
        if (i == 0)
        {
            fadeOutCurve.startNewSubPath(x, yOut);
            fadeInCurve.startNewSubPath(x, yIn);
        }
        else
        {
            fadeOutCurve.lineTo(x, yOut);
            fadeInCurve.lineTo(x, yIn);
        }
    }
    g.setColour(amber.withAlpha(0.72f));
    g.strokePath(fadeOutCurve, juce::PathStrokeType(1.35f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    g.setColour(cyan.withAlpha(0.92f));
    g.strokePath(fadeInCurve, juce::PathStrokeType(1.45f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

    // Draggable XF boundary line & handle tab
    const bool xfHot = (hoverTarget == DragTarget::LoopXfade || dragTarget == DragTarget::LoopXfade);
    const float dash[] = { 4.0f, 3.0f };
    g.setColour(xfHot ? cyan.brighter(0.3f) : cyan.withAlpha(0.75f));
    g.drawDashedLine(juce::Line<float>(xStartXf, r.getY() - 6.0f, xStartXf, r.getBottom() + 6.0f),
                     dash, 2, xfHot ? 2.0f : 1.2f);
    if (xfw > 22.0f)
    {
        const auto tab = juce::Rectangle<float>(xStartXf + 2.0f, r.getBottom() - 15.0f, 18.0f, 13.0f);
        g.setColour(xfHot ? cyan.brighter(0.25f) : theme::panel.withAlpha(0.9f));
        g.fillRoundedRectangle(tab, 3.0f);
        g.setColour(cyan);
        g.drawRoundedRectangle(tab.reduced(0.5f), 3.0f, 1.0f);
        g.setFont(fonts::font(8.0f, fonts::Weight::bold));
        g.setColour(xfHot ? theme::table : cyan);
        g.drawText("XF", tab, juce::Justification::centred, false);
    }
}

void PlayWaveformStage::paintEnvelope(juce::Graphics& g, const juce::Rectangle<float>& r,
                                      const EnvelopeCurve& env, bool editable)
{
    if (env.count < 2 || r.getWidth() < 8.0f) return;
    const auto point = [&](float time, float level)
    {
        return juce::Point<float>(r.getX() + r.getWidth() * time, r.getBottom() - r.getHeight() * level);
    };
    juce::Path line, fill;
    const auto first = point(env.nodes[0].timeNorm, env.nodes[0].level);
    line.startNewSubPath(first);
    fill.startNewSubPath(first.x, r.getBottom());
    fill.lineTo(first);
    for (int i = 1; i < env.count; ++i)
    {
        const auto& left = env.nodes[(size_t)i - 1];
        const auto& right = env.nodes[(size_t)i];
        const int steps = std::max(1, juce::roundToInt((right.timeNorm - left.timeNorm) * 192));
        for (int step = 1; step <= steps; ++step)
        {
            const float t = left.timeNorm + (right.timeNorm - left.timeNorm) * ((float)step / (float)steps);
            const auto p = step == steps ? point(right.timeNorm, right.level) : point(t, env.evaluate(t));
            line.lineTo(p);
            fill.lineTo(p);
        }
    }
    fill.lineTo(r.getRight(), r.getBottom());
    fill.closeSubPath();

    const auto envCol = theme::isDark ? juce::Colour(0xeeffffff) : juce::Colour(0xdc1a1c20);
    juce::ColourGradient fillGrad(envCol.withAlpha(0.08f), r.getX(), r.getY(),
                                  envCol.withAlpha(0.0f), r.getX(), r.getBottom(), false);
    g.setGradientFill(fillGrad);
    g.fillPath(fill);
    g.setColour(envCol);
    g.strokePath(line, juce::PathStrokeType(1.35f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

    if (! editable) return;
    for (int i = 0; i < env.count; ++i)
    {
        const auto& n = env.nodes[(size_t) i];
        const float x = r.getX() + r.getWidth() * n.timeNorm;
        const float y = r.getBottom() - r.getHeight() * n.level;
        const bool isActive = (i == dragNodeIndex || i == hoveredNodeIndex);
        const float rad = isActive ? 5.6f : 4.2f;
        g.setColour(theme::table.withAlpha(0.92f));
        g.fillEllipse(x - rad, y - rad, rad * 2.0f, rad * 2.0f);
        g.setColour(isActive ? theme::accent : envCol);
        g.drawEllipse(x - rad, y - rad, rad * 2.0f, rad * 2.0f, 1.45f);
    }
}

AhdsrEnvelope PlayWaveformStage::selectedInstrumentBaseEnv() const
{
    AhdsrEnvelope env;
    if (asset != nullptr)
    {
        for (const auto& z : asset->zones)
            if (z.sourceIndex == asset->selectedSourceIndex) { env = z.articulation.ampEnv; break; }
        if (! env.specified && ! asset->zones.empty())
            env = asset->zones.front().articulation.ampEnv;
    }
    return env;
}

PlayWaveformStage::AdsrVisualValues PlayWaveformStage::readEffectiveAdsr() const
{
    AdsrVisualValues v;
    if (state == nullptr) return v;
    if (mode == PlayMode::Instrument)
    {
        const auto base = selectedInstrumentBaseEnv();
        const float atkOff = state->getRawParameterValue(params::instAttack)->load();
        const float decOff = state->getRawParameterValue(params::instDecay)->load();
        const float susOff = state->getRawParameterValue(params::instSustain)->load();
        const float relOff = state->getRawParameterValue(params::instRelease)->load();
        v.attackSec = std::clamp(base.attackSec * std::pow(2.0f, atkOff * 4.0f) + std::max(0.0f, atkOff) * 0.25f, 0.0005f, 5.0f);
        v.decaySec = std::clamp(base.decaySec * std::pow(2.0f, decOff * 4.0f) + std::max(0.0f, decOff) * 0.4f, 0.005f, 5.0f);
        v.sustain = std::clamp(base.sustainLevel + susOff * 0.9f, 0.0f, 1.0f);
        v.releaseSec = std::clamp(base.releaseSec * std::pow(2.0f, relOff * 4.0f) + std::max(0.0f, relOff) * 0.8f, 0.005f, 8.0f);
    }
    else
    {
        v.attackSec = std::clamp(state->getRawParameterValue(params::ampAttack)->load(), 0.0005f, 5.0f);
        v.decaySec = std::clamp(state->getRawParameterValue(params::ampDecay)->load(), 0.005f, 5.0f);
        v.sustain = std::clamp(state->getRawParameterValue(params::ampSustain)->load(), 0.0f, 1.0f);
        v.releaseSec = std::clamp(state->getRawParameterValue(params::ampRelease)->load(), 0.005f, 8.0f);
    }
    return v;
}

PlayWaveformStage::AdsrPoints PlayWaveformStage::computeAdsrPoints(const juce::Rectangle<float>& r,
                                                                   const AdsrVisualValues& v) const
{
    const float w = std::max(40.0f, r.getWidth());
    const float top = r.getY();
    const float bot = r.getBottom();
    const float h = bot - top;

    const float aNorm = adsrTimeToNorm(v.attackSec, 0.0005f, 5.0f);
    const float dNorm = adsrTimeToNorm(v.decaySec, 0.005f, 5.0f);
    const float rNorm = adsrTimeToNorm(v.releaseSec, 0.005f, 8.0f);

    const float maxA = w * 0.28f;
    const float maxD = w * 0.28f;
    const float susW = w * 0.16f;
    const float maxR = w * 0.28f;

    const float x0 = r.getX();
    const float xA = x0 + std::max(0.0f, aNorm) * maxA;
    const float xD = xA + std::max(6.0f, dNorm * maxD);
    const float xS = xD + susW;
    const float xR = std::min(r.getRight(), xS + std::max(6.0f, rNorm * maxR));
    const float yS = bot - h * std::clamp(v.sustain, 0.0f, 1.0f);

    return {
        { x0, bot },
        { xA, top },
        { xD, yS },
        { xS, yS },
        { xR, bot }
    };
}

void PlayWaveformStage::paintAdsrCurve(juce::Graphics& g, const juce::Rectangle<float>& r)
{
    if (state == nullptr || asset == nullptr || r.getWidth() < 40.0f) return;
    const auto v = readEffectiveAdsr();
    const auto pts = computeAdsrPoints(r, v);

    juce::Path line;
    juce::Path fill;
    line.startNewSubPath(pts.p0);
    fill.startNewSubPath(pts.p0.x, r.getBottom());
    fill.lineTo(pts.p0);

    // Attack: smooth linear ramp (matches advanceAhdsr)
    line.lineTo(pts.pA);
    fill.lineTo(pts.pA);

    // Decay: smooth quadratic curve matching (1 - t)^2 in PlayEngine::advanceAhdsr
    constexpr int segSteps = 48;
    for (int i = 1; i <= segSteps; ++i)
    {
        const float t = (float) i / (float) segSteps;
        const float inv = 1.0f - t;
        const float x = pts.pA.x + (pts.pD.x - pts.pA.x) * t;
        const float y = pts.pD.y + (pts.pA.y - pts.pD.y) * (inv * inv);
        line.lineTo(x, y);
        fill.lineTo(x, y);
    }

    // Sustain hold plateau
    line.lineTo(pts.pS);
    fill.lineTo(pts.pS);

    // Release: smooth quadratic curve matching (1 - t)^2 in PlayEngine::advanceAhdsr
    for (int i = 1; i <= segSteps; ++i)
    {
        const float t = (float) i / (float) segSteps;
        const float inv = 1.0f - t;
        const float x = pts.pS.x + (pts.pR.x - pts.pS.x) * t;
        const float y = r.getBottom() + (pts.pS.y - r.getBottom()) * (inv * inv);
        line.lineTo(x, y);
        fill.lineTo(x, y);
    }

    fill.lineTo(pts.pR.x, r.getBottom());
    fill.closeSubPath();

    // Subtle dashed key-off marker at sustain end
    const float dash[] = { 3.0f, 3.0f };
    const auto envCol = theme::isDark ? juce::Colour(0xeeffffff) : juce::Colour(0xdc1a1c20);
    g.setColour(envCol.withAlpha(0.24f));
    g.drawDashedLine(juce::Line<float>(pts.pS.x, r.getY(), pts.pS.x, r.getBottom()), dash, 2, 1.0f);

    // Thin crisp white envelope stroke with whisper-light vertical gradient fill
    juce::ColourGradient fillGrad(envCol.withAlpha(0.08f), r.getX(), r.getY(),
                                  envCol.withAlpha(0.0f), r.getX(), r.getBottom(), false);
    g.setGradientFill(fillGrad);
    g.fillPath(fill);
    g.setColour(envCol);
    g.strokePath(line, juce::PathStrokeType(1.35f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

    // Draggable ADSR nodes (A, D/S, Sustain Hold, R)
    auto drawNode = [&](juce::Point<float> p, DragTarget id)
    {
        const bool hot = (hoverTarget == id || dragTarget == id);
        const float rad = hot ? 5.6f : 4.2f;
        g.setColour(theme::table.withAlpha(0.92f));
        g.fillEllipse(p.x - rad, p.y - rad, rad * 2.0f, rad * 2.0f);
        g.setColour(hot ? theme::accent : envCol);
        g.drawEllipse(p.x - rad, p.y - rad, rad * 2.0f, rad * 2.0f, hot ? 1.8f : 1.35f);
    };
    drawNode(pts.pA, DragTarget::AdsrAttack);
    drawNode(pts.pD, DragTarget::AdsrDecaySustain);
    drawNode(pts.pS, DragTarget::AdsrSustainHold);
    drawNode(pts.pR, DragTarget::AdsrRelease);

    // Compact live ADSR readout pill in top-right corner of the waveform (legible over markers/crossfade)
    g.setFont(fonts::font(9.5f, fonts::Weight::medium));
    const auto cap = juce::String("ADSR")
        + juce::String::fromUTF8("  \xc2\xb7  A ") + formatAdsrMs(v.attackSec)
        + "  D " + formatAdsrMs(v.decaySec)
        + "  S " + juce::String(juce::roundToInt(v.sustain * 100.0f)) + "%"
        + "  R " + formatAdsrMs(v.releaseSec);
    const float capW = juce::GlyphArrangement::getStringWidth(g.getCurrentFont(), cap) + 12.0f;
    const auto capRight = waveRect().reduced(12.0f, 0.0f).getRight();
    const auto capPill = juce::Rectangle<float>(capRight - capW, r.getY() - 8.0f, capW, 16.0f);
    g.setColour(theme::table.withAlpha(0.84f));
    g.fillRoundedRectangle(capPill, 4.0f);
    g.setColour(theme::line.withAlpha(0.55f));
    g.drawRoundedRectangle(capPill.reduced(0.5f), 4.0f, 0.8f);
    g.setColour(theme::muted.withAlpha(0.95f));
    g.drawText(cap, capPill, juce::Justification::centred, false);
}

PlayWaveformStage::DragTarget PlayWaveformStage::findAdsrHandleAt(juce::Point<float> p,
                                                                  const juce::Rectangle<float>& r) const
{
    if ((mode != PlayMode::Oneshot && mode != PlayMode::Instrument) || state == nullptr || asset == nullptr)
        return DragTarget::None;
    const auto pts = computeAdsrPoints(r, readEffectiveAdsr());
    const std::pair<DragTarget, juce::Point<float>> candidates[] = {
        { DragTarget::AdsrAttack, pts.pA },
        { DragTarget::AdsrDecaySustain, pts.pD },
        { DragTarget::AdsrSustainHold, pts.pS },
        { DragTarget::AdsrRelease, pts.pR }
    };
    DragTarget best = DragTarget::None;
    float bestDist = 12.0f;
    for (const auto& [id, pt] : candidates)
    {
        const float d = p.getDistanceFrom(pt);
        if (d < bestDist) { bestDist = d; best = id; }
    }
    return best;
}

void PlayWaveformStage::applyAdsrTargetValues(DragTarget target, float attackSec, float decaySec,
                                              float sustain, float releaseSec)
{
    if (state == nullptr) return;
    if (mode == PlayMode::Instrument)
    {
        const auto base = selectedInstrumentBaseEnv();
        if (target == DragTarget::AdsrAttack)
            setParamNormWithRaw(params::instAttack, solveMacroTimeOffset(base.attackSec, 0.25f, attackSec, 0.0005f, 5.0f));
        if (target == DragTarget::AdsrDecaySustain)
        {
            setParamNormWithRaw(params::instDecay, solveMacroTimeOffset(base.decaySec, 0.4f, decaySec, 0.005f, 5.0f));
            setParamNormWithRaw(params::instSustain, std::clamp((sustain - base.sustainLevel) / 0.9f, -1.0f, 1.0f));
        }
        if (target == DragTarget::AdsrSustainHold)
            setParamNormWithRaw(params::instSustain, std::clamp((sustain - base.sustainLevel) / 0.9f, -1.0f, 1.0f));
        if (target == DragTarget::AdsrRelease)
            setParamNormWithRaw(params::instRelease, solveMacroTimeOffset(base.releaseSec, 0.8f, releaseSec, 0.005f, 8.0f));
    }
    else
    {
        if (target == DragTarget::AdsrAttack)
            setParamNormWithRaw(params::ampAttack, attackSec);
        if (target == DragTarget::AdsrDecaySustain)
        {
            setParamNormWithRaw(params::ampDecay, decaySec);
            setParamNormWithRaw(params::ampSustain, sustain);
        }
        if (target == DragTarget::AdsrSustainHold)
            setParamNormWithRaw(params::ampSustain, sustain);
        if (target == DragTarget::AdsrRelease)
            setParamNormWithRaw(params::ampRelease, releaseSec);
    }
}

void PlayWaveformStage::paintMarkerReadout(juce::Graphics& g, const juce::Rectangle<float>& r,
                                           float anchorX, const juce::String& text)
{
    g.setFont(fonts::font(10.5f, fonts::Weight::semiBold));
    const float w = juce::jmax(54.0f, juce::GlyphArrangement::getStringWidth(g.getCurrentFont(), text) + 14.0f);
    const float h = 20.0f;
    const float x = std::clamp(anchorX - w * 0.5f, r.getX() + 4.0f, r.getRight() - w - 4.0f);
    const float y = r.getY() + kRailH + 6.0f;
    const auto pill = juce::Rectangle<float>(x, y, w, h);
    g.setColour(theme::panel.withAlpha(0.95f));
    g.fillRoundedRectangle(pill, 5.0f);
    g.setColour(theme::accent);
    g.drawRoundedRectangle(pill.reduced(0.5f), 5.0f, 1.0f);
    g.setColour(theme::text);
    g.drawText(text, pill, juce::Justification::centred, false);
}

int PlayWaveformStage::findEnvNodeAt(juce::Point<float> p, const juce::Rectangle<float>& r,
                                     const EnvelopeCurve& env) const
{
    int best = -1;
    float bestDist = 13.0f;
    for (int i = 0; i < env.count; ++i)
    {
        const float x = r.getX() + r.getWidth() * env.nodes[(size_t) i].timeNorm;
        const float y = r.getBottom() - r.getHeight() * env.nodes[(size_t) i].level;
        const float d = p.getDistanceFrom({ x, y });
        if (d < bestDist) { bestDist = d; best = i; }
    }
    return best;
}

int PlayWaveformStage::findSliceMarkerAt(juce::Point<float> p, const juce::Rectangle<float>& r) const
{
    if (mode != PlayMode::Slice || asset == nullptr || asset->primaryAudio == nullptr || slices.empty())
        return -1;
    const double total = std::max(1.0, (double) asset->primaryAudio->frames);
    int best = -1;
    float bestDist = 12.0f;
    for (size_t i = 0; i < slices.size(); ++i)
    {
        const float x = normToX((double) slices[i].startFrame / total, r);
        const float d = std::abs(p.x - x);
        if (d < bestDist) { bestDist = d; best = (int) i; }
    }
    return best;
}

void PlayWaveformStage::setParamNormWithRaw(const char* id, float rawVal)
{
    if (state == nullptr) return;
    if (auto* p = state->getParameter(id))
    {
        const auto& rng = p->getNormalisableRange();
        p->setValueNotifyingHost(rng.convertTo0to1(juce::jlimit(rng.start, rng.end, rawVal)));
    }
}

void PlayWaveformStage::beginParamGesture(const char* id)
{
    if (state == nullptr) return;
    if (auto* p = state->getParameter(id)) p->beginChangeGesture();
}

void PlayWaveformStage::endParamGesture(const char* id)
{
    if (state == nullptr) return;
    if (auto* p = state->getParameter(id)) p->endChangeGesture();
}

void PlayWaveformStage::updateHoverCursor(const juce::MouseEvent& e)
{
    const auto r = waveRect();
    DragTarget nextTarget = DragTarget::None;
    int nextNode = -1;
    int nextSlice = -1;

    if (asset != nullptr && r.contains(e.position))
    {
        if (editingMseg()) nextNode = findEnvNodeAt(e.position, activeEnvelopeRect(), msegCurve);
        else if (mode == PlayMode::Slice)
        {
            if (showSliceEnvelope)
                nextNode = findEnvNodeAt(e.position, activeEnvelopeRect(), editableCurve());
        }
        else if (mode == PlayMode::Oneshot || mode == PlayMode::Instrument)
        {
            const auto adsrR = adsrCurveRect(r);
            nextTarget = findAdsrHandleAt(e.position, adsrR);
        }

        if (nextNode < 0 && nextTarget == DragTarget::None)
        {
            const bool inRail = e.position.y <= r.getY() + kRailH + 2.0f;
            if (mode == PlayMode::Oneshot && state != nullptr)
            {
                const float sNorm = state->getRawParameterValue(params::startPos)->load();
                const float eNorm = std::max(sNorm + 0.01f, state->getRawParameterValue(params::endPos)->load());
                const float sx = normToX(sNorm, r);
                const float ex = normToX(eNorm, r);
                if (std::abs(e.position.x - sx) < 11.0f) nextTarget = DragTarget::StartMarker;
                else if (std::abs(e.position.x - ex) < 11.0f) nextTarget = DragTarget::EndMarker;
                else if (inRail && e.position.x > sx && e.position.x < ex) nextTarget = DragTarget::OneshotRange;
            }
            else if (mode == PlayMode::Loop && state != nullptr)
            {
                const float ls = state->getRawParameterValue(params::loopStart)->load();
                const float le = std::max(ls + 0.02f, state->getRawParameterValue(params::loopEnd)->load());
                const float xf = std::clamp(state->getRawParameterValue(params::loopCrossfade)->load(), 0.0f, 0.5f);
                const auto loopDir = (LoopDirection) (int) std::lround(state->getRawParameterValue(params::loopDirection)->load());
                const float x0 = normToX(ls, r);
                const float x1 = normToX(le, r);
                const float xXf = normToX(le - (le - ls) * xf, r);
                if (std::abs(e.position.x - x0) < 11.0f) nextTarget = DragTarget::LoopStart;
                else if (std::abs(e.position.x - x1) < 11.0f) nextTarget = DragTarget::LoopEnd;
                else if (loopDir != LoopDirection::PingPong && xf > 0.01f && std::abs(e.position.x - xXf) < 9.0f && ! inRail) nextTarget = DragTarget::LoopXfade;
                else if (e.position.x > x0 && e.position.x < x1) nextTarget = DragTarget::LoopRange;
            }
            else if (mode == PlayMode::Slice)
            {
                nextSlice = findSliceMarkerAt(e.position, r);
                if (nextSlice >= 0) nextTarget = DragTarget::SliceMarker;
            }
        }
    }

    bool nextOverCustom = false;
    if (asset != nullptr && r.contains(e.position))
    {
        if (hasCustomRegionSelection())
        {
            const float sx = normToX(customSelStart, r);
            const float ex = normToX(customSelEnd, r);
            if (e.position.x >= sx && e.position.x <= ex)
                nextOverCustom = true;
        }
        else if (hasMultiSliceSelection() && asset->primaryAudio != nullptr && ! slices.empty())
        {
            const double total = std::max(1.0, (double) asset->primaryAudio->frames);
            const int lo = juce::jlimit(0, (int) slices.size() - 1, selSliceFirst);
            const int hi = juce::jlimit(lo, (int) slices.size() - 1, selSliceLast);
            const float sx = normToX((double) slices[(size_t) lo].startFrame / total, r);
            const float ex = normToX((double) slices[(size_t) hi].endFrame / total, r);
            if (e.position.x >= sx && e.position.x <= ex)
                nextOverCustom = true;
        }
    }

    if (nextTarget != hoverTarget || nextNode != hoveredNodeIndex || nextSlice != hoveredSliceIndex
        || nextOverCustom != hoverOverCustomSel)
    {
        hoverTarget = nextTarget;
        hoveredNodeIndex = nextNode;
        hoveredSliceIndex = nextSlice;
        hoverOverCustomSel = nextOverCustom;
        if (hoveredNodeIndex >= 0 || hoverTarget == DragTarget::AdsrDecaySustain)
            setMouseCursor(juce::MouseCursor::CrosshairCursor);
        else if (hoverTarget == DragTarget::AdsrSustainHold)
            setMouseCursor(juce::MouseCursor::UpDownResizeCursor);
        else if (hoverTarget == DragTarget::AdsrAttack || hoverTarget == DragTarget::AdsrRelease
                 || hoverTarget == DragTarget::StartMarker || hoverTarget == DragTarget::EndMarker
                 || hoverTarget == DragTarget::LoopStart || hoverTarget == DragTarget::LoopEnd
                 || hoverTarget == DragTarget::LoopXfade || hoverTarget == DragTarget::SliceMarker)
            setMouseCursor(juce::MouseCursor::LeftRightResizeCursor);
        else if (hoverTarget == DragTarget::OneshotRange || hoverTarget == DragTarget::LoopRange || hoverOverCustomSel)
            setMouseCursor(juce::MouseCursor::DraggingHandCursor);
        else
            setMouseCursor(juce::MouseCursor::NormalCursor);
        repaint();
    }
}

void PlayWaveformStage::mouseDown(const juce::MouseEvent& e)
{
    const auto r = waveRect();
    if (! r.contains(e.position) || asset == nullptr) return;
    pendingSliceDrag = false;
    pendingSelectionDrag = false;
    draggingRightSelection = false;
    externalDragLaunched = false;
    dragPressPos = e.getPosition();

    if (editingMseg() && !e.mods.isMiddleButtonDown())
    {
        const auto area = activeEnvelopeRect();
        if (!area.contains(e.position)) return;
        dragNodeIndex = findEnvNodeAt(e.position, area, msegCurve);
        selectedMsegNode = dragNodeIndex;
        if (isShowing()) grabKeyboardFocus();
        bendingMseg = dragNodeIndex < 0;
        if (bendingMseg)
        {
            const float t = (e.position.x - area.getX()) / area.getWidth();
            dragNodeIndex = 0;
            while (dragNodeIndex + 2 < msegCurve.count && msegCurve.nodes[(size_t)dragNodeIndex + 1].timeNorm < t)
                ++dragNodeIndex;
        }
        dragTarget = DragTarget::EnvNode;
        return;
    }
    // Right mouse button: drag to select a region (Oneshot/Loop/Instrument) or multiple slices (Slice)
    if (e.mods.isRightButtonDown())
    {
        draggingRightSelection = true;
        if (mode == PlayMode::Slice && asset->primaryAudio != nullptr && ! slices.empty())
        {
            const double total = std::max(1.0, (double) asset->primaryAudio->frames);
            const int64_t clickedFrame = (int64_t) (xToNorm(e.position.x, r) * total);
            int hit = -1;
            for (size_t i = 0; i < slices.size(); ++i)
            {
                if (clickedFrame >= slices[i].startFrame && clickedFrame < slices[i].endFrame)
                {
                    hit = (int) i;
                    break;
                }
            }
            if (hit < 0) hit = (int) slices.size() - 1;
            selSliceAnchor = hit;
            selSliceFirst = hit;
            selSliceLast = hit;
            selectedSlice = hit;
            hasCustomRegion = false;
        }
        else
        {
            rightSelAnchorNorm = snapNorm((float) xToNorm(e.position.x, r), e.mods.isShiftDown());
            customSelStart = rightSelAnchorNorm;
            customSelEnd = rightSelAnchorNorm;
            hasCustomRegion = false;
        }
        repaint();
        return;
    }

    // Ctrl/Cmd + Drag starts external DAW export of active selection
    if (e.mods.isCommandDown() && asset->primaryAudio != nullptr)
    {
        pendingSelectionDrag = true;
        return;
    }

    // Left-click inside highlighted RMB selection prepares external DAW drag immediately
    if (hasCustomRegionSelection() && asset->primaryAudio != nullptr)
    {
        const float sx = normToX(customSelStart, r);
        const float ex = normToX(customSelEnd, r);
        if (e.position.x >= sx + 3.0f && e.position.x <= ex - 3.0f)
        {
            pendingSelectionDrag = true;
            return;
        }
        // Clicked outside the custom selection -> clear it and proceed normally
        hasCustomRegion = false;
        customSelStart = customSelEnd = 0.0;
        repaint();
    }

    // Middle mouse button always pans when zoomed in.
    if (e.mods.isMiddleButtonDown())
    {
        if (viewEnd - viewStart < 0.999)
        {
            dragTarget = DragTarget::Pan;
            panDragStartView = viewStart;
            panDragStartX = e.x;
            setMouseCursor(juce::MouseCursor::DraggingHandCursor);
        }
        return;
    }

    // 1. Envelope / ADSR nodes take priority over markers inside the body.
    if (mode == PlayMode::Slice)
    {
        if (showSliceEnvelope)
        {
            const int hitNode = findEnvNodeAt(e.position, activeEnvelopeRect(), editableCurve());
            if (hitNode >= 0)
            {
                dragTarget = DragTarget::EnvNode;
                dragNodeIndex = hitNode;
                repaint();
                return;
            }
        }
    }
    else if (mode == PlayMode::Oneshot || mode == PlayMode::Instrument)
    {
        const auto adsrR = adsrCurveRect(r);
        const auto adsrHit = findAdsrHandleAt(e.position, adsrR);
        if (adsrHit != DragTarget::None)
        {
            dragTarget = adsrHit;
            if (mode == PlayMode::Instrument)
            {
                if (adsrHit == DragTarget::AdsrAttack) beginParamGesture(params::instAttack);
                else if (adsrHit == DragTarget::AdsrDecaySustain) { beginParamGesture(params::instDecay); beginParamGesture(params::instSustain); }
                else if (adsrHit == DragTarget::AdsrSustainHold) beginParamGesture(params::instSustain);
                else if (adsrHit == DragTarget::AdsrRelease) beginParamGesture(params::instRelease);
            }
            else
            {
                if (adsrHit == DragTarget::AdsrAttack) beginParamGesture(params::ampAttack);
                else if (adsrHit == DragTarget::AdsrDecaySustain) { beginParamGesture(params::ampDecay); beginParamGesture(params::ampSustain); }
                else if (adsrHit == DragTarget::AdsrSustainHold) beginParamGesture(params::ampSustain);
                else if (adsrHit == DragTarget::AdsrRelease) beginParamGesture(params::ampRelease);
            }
            const auto v = readEffectiveAdsr();
            readoutX = e.position.x;
            if (adsrHit == DragTarget::AdsrAttack) readoutText = "A " + formatAdsrMs(v.attackSec);
            else if (adsrHit == DragTarget::AdsrDecaySustain) readoutText = "D " + formatAdsrMs(v.decaySec) + juce::String::fromUTF8(" \xc2\xb7 S ") + juce::String(juce::roundToInt(v.sustain * 100.0f)) + "%";
            else if (adsrHit == DragTarget::AdsrSustainHold) readoutText = "S " + juce::String(juce::roundToInt(v.sustain * 100.0f)) + "%";
            else if (adsrHit == DragTarget::AdsrRelease) readoutText = "R " + formatAdsrMs(v.releaseSec);
            repaint();
            return;
        }
    }

    const bool inRail = e.position.y <= r.getY() + kRailH + 2.0f;

    // 2. Mode-specific marker / range handles (Loop-Dicer style)
    if (mode == PlayMode::Oneshot && state != nullptr)
    {
        const float sNorm = state->getRawParameterValue(params::startPos)->load();
        const float eNorm = std::max(sNorm + 0.01f, state->getRawParameterValue(params::endPos)->load());
        const float sx = normToX(sNorm, r);
        const float ex = normToX(eNorm, r);
        if (std::abs(e.position.x - sx) < 11.0f)
        {
            dragTarget = DragTarget::StartMarker;
            beginParamGesture(params::startPos);
            readoutX = sx;
            readoutText = formatMarkerTime(sNorm, asset.get());
            repaint();
            return;
        }
        if (std::abs(e.position.x - ex) < 11.0f)
        {
            dragTarget = DragTarget::EndMarker;
            beginParamGesture(params::endPos);
            readoutX = ex;
            readoutText = formatMarkerTime(eNorm, asset.get());
            repaint();
            return;
        }
        if (inRail && e.position.x > sx && e.position.x < ex)
        {
            dragTarget = DragTarget::OneshotRange;
            rangeDragStart = sNorm;
            rangeDragEnd = eNorm;
            rangeDragMouseNorm = (float) xToNorm(e.position.x, r);
            beginParamGesture(params::startPos);
            beginParamGesture(params::endPos);
            setMouseCursor(juce::MouseCursor::DraggingHandCursor);
            return;
        }
    }
    else if (mode == PlayMode::Loop && state != nullptr)
    {
        const float ls = state->getRawParameterValue(params::loopStart)->load();
        const float le = std::max(ls + 0.02f, state->getRawParameterValue(params::loopEnd)->load());
        const float xf = std::clamp(state->getRawParameterValue(params::loopCrossfade)->load(), 0.0f, 0.5f);
        const auto loopDir = (LoopDirection) (int) std::lround(state->getRawParameterValue(params::loopDirection)->load());
        const float x0 = normToX(ls, r);
        const float x1 = normToX(le, r);
        const float xXf = normToX(le - (le - ls) * xf, r);
        if (std::abs(e.position.x - x0) < 11.0f)
        {
            dragTarget = DragTarget::LoopStart;
            beginParamGesture(params::loopStart);
            readoutX = x0;
            readoutText = formatMarkerTime(ls, asset.get());
            repaint();
            return;
        }
        if (std::abs(e.position.x - x1) < 11.0f)
        {
            dragTarget = DragTarget::LoopEnd;
            beginParamGesture(params::loopEnd);
            readoutX = x1;
            readoutText = formatMarkerTime(le, asset.get());
            repaint();
            return;
        }
        if (loopDir != LoopDirection::PingPong && xf > 0.01f && std::abs(e.position.x - xXf) < 9.0f && ! inRail)
        {
            dragTarget = DragTarget::LoopXfade;
            beginParamGesture(params::loopCrossfade);
            readoutX = xXf;
            readoutText = "XF " + juce::String(juce::roundToInt(xf * 100.0f)) + "%";
            repaint();
            return;
        }
        // Dragging anywhere inside the loop region slides the entire loop preserving its exact length.
        if (e.position.x > x0 && e.position.x < x1)
        {
            dragTarget = DragTarget::LoopRange;
            rangeDragStart = ls;
            rangeDragEnd = le;
            rangeDragMouseNorm = (float) xToNorm(e.position.x, r);
            beginParamGesture(params::loopStart);
            beginParamGesture(params::loopEnd);
            readoutX = normToX(0.5 * (ls + le), r);
            readoutText = formatMarkerTime(ls, asset.get()) + juce::String::fromUTF8(" \xe2\x80\x93 ") + formatMarkerTime(le, asset.get());
            setMouseCursor(juce::MouseCursor::DraggingHandCursor);
            repaint();
            return;
        }
    }
    else if (mode == PlayMode::Slice && asset->primaryAudio != nullptr && ! slices.empty())
    {
        const int hitMarker = findSliceMarkerAt(e.position, r);
        if (hitMarker >= 0)
        {
            dragTarget = DragTarget::SliceMarker;
            dragSliceIndex = hitMarker;
            dragSliceStarts.clear();
            for (const auto& sl : slices) dragSliceStarts.push_back(sl.startFrame);
            readoutX = e.position.x;
            readoutText = formatMarkerTime((double) slices[(size_t) hitMarker].startFrame / std::max(1.0, (double) asset->primaryAudio->frames), asset.get());
            repaint();
            return;
        }
        const double total = std::max(1.0, (double) asset->primaryAudio->frames);
        const int64_t clickedFrame = (int64_t) (xToNorm(e.position.x, r) * total);
        for (size_t i = 0; i < slices.size(); ++i)
        {
            if (clickedFrame >= slices[i].startFrame && clickedFrame < slices[i].endFrame)
            {
                const bool inMulti = hasMultiSliceSelection()
                                  && (int) i >= selSliceFirst && (int) i <= selSliceLast;
                if (! inMulti)
                {
                    selSliceAnchor = selSliceFirst = selSliceLast = -1;
                }
                selectedSlice = (int) i;
                pendingSliceDrag = true;
                if (onSliceSelected != nullptr) onSliceSelected(selectedSlice);
                repaint();
                return;
            }
        }
    }

    if (onAuditionNote != nullptr)
    {
        auditionHeld = true;
        onAuditionNote(true);
    }
}

void PlayWaveformStage::mouseDrag(const juce::MouseEvent& e)
{
    const auto r = waveRect();
    if (draggingRightSelection)
    {
        if (mode == PlayMode::Slice && asset != nullptr && asset->primaryAudio != nullptr && ! slices.empty())
        {
            const double total = std::max(1.0, (double) asset->primaryAudio->frames);
            const int64_t f = (int64_t) (xToNorm(e.position.x, r) * total);
            int cur = selSliceAnchor;
            for (size_t i = 0; i < slices.size(); ++i)
            {
                if (f >= slices[i].startFrame && f < slices[i].endFrame)
                {
                    cur = (int) i;
                    break;
                }
            }
            if (cur >= 0 && selSliceAnchor >= 0)
            {
                selSliceFirst = std::min(selSliceAnchor, cur);
                selSliceLast = std::max(selSliceAnchor, cur);
            }
        }
        else if (e.getPosition().getDistanceFrom(dragPressPos) >= 4)
        {
            const double curNorm = snapNorm((float) xToNorm(e.position.x, r), e.mods.isShiftDown());
            customSelStart = std::min(rightSelAnchorNorm, curNorm);
            customSelEnd = std::max(rightSelAnchorNorm, curNorm);
            hasCustomRegion = (customSelEnd - customSelStart) > 0.002;
        }
        repaint();
        return;
    }
    if ((pendingSliceDrag || pendingSelectionDrag) && ! externalDragLaunched)
    {
        if (e.getPosition().getDistanceFrom(dragPressPos) >= 6)
        {
            externalDragLaunched = true;
            pendingSliceDrag = false;
            pendingSelectionDrag = false;
            triggerExternalDragFrom(this);
        }
        return;
    }
    if (dragTarget == DragTarget::None) return;

    if (dragTarget == DragTarget::Pan)
    {
        const double span = viewEnd - viewStart;
        if (r.getWidth() > 1.0f && span < 0.999)
        {
            const double shift = -((double) (e.x - panDragStartX) / (double) r.getWidth()) * span;
            viewStart = std::clamp(panDragStartView + shift, 0.0, 1.0 - span);
            viewEnd = viewStart + span;
            repaint();
        }
        return;
    }

    if (dragTarget == DragTarget::AdsrAttack || dragTarget == DragTarget::AdsrDecaySustain
        || dragTarget == DragTarget::AdsrSustainHold || dragTarget == DragTarget::AdsrRelease)
    {
        const auto adsrR = adsrCurveRect(r);
        const float w = std::max(40.0f, adsrR.getWidth());
        auto v = readEffectiveAdsr();
        const auto pts = computeAdsrPoints(adsrR, v);
        if (dragTarget == DragTarget::AdsrAttack)
        {
            const float norm = std::clamp((e.position.x - adsrR.getX()) / (w * 0.28f), 0.0f, 1.0f);
            v.attackSec = adsrNormToTime(norm, 0.0005f, 5.0f);
            readoutText = "A " + formatAdsrMs(v.attackSec);
        }
        else if (dragTarget == DragTarget::AdsrDecaySustain)
        {
            const float dNorm = std::clamp((e.position.x - pts.pA.x) / (w * 0.28f), 0.0f, 1.0f);
            v.decaySec = adsrNormToTime(dNorm, 0.005f, 5.0f);
            v.sustain = std::clamp(1.0f - (e.position.y - adsrR.getY()) / std::max(1.0f, adsrR.getHeight()), 0.0f, 1.0f);
            readoutText = "D " + formatAdsrMs(v.decaySec) + juce::String::fromUTF8(" \xc2\xb7 S ") + juce::String(juce::roundToInt(v.sustain * 100.0f)) + "%";
        }
        else if (dragTarget == DragTarget::AdsrSustainHold)
        {
            v.sustain = std::clamp(1.0f - (e.position.y - adsrR.getY()) / std::max(1.0f, adsrR.getHeight()), 0.0f, 1.0f);
            readoutText = "S " + juce::String(juce::roundToInt(v.sustain * 100.0f)) + "%";
        }
        else if (dragTarget == DragTarget::AdsrRelease)
        {
            const float rNorm = std::clamp((e.position.x - pts.pS.x) / (w * 0.28f), 0.0f, 1.0f);
            v.releaseSec = adsrNormToTime(rNorm, 0.005f, 8.0f);
            readoutText = "R " + formatAdsrMs(v.releaseSec);
        }
        applyAdsrTargetValues(dragTarget, v.attackSec, v.decaySec, v.sustain, v.releaseSec);
        readoutX = e.position.x;
        repaint();
        return;
    }

    if (dragTarget == DragTarget::EnvNode && dragNodeIndex >= 0)
    {
        const auto envR = activeEnvelopeRect();
        auto& curve = editableCurve();
        if (dragNodeIndex >= curve.count) return;
        const float tRaw = (e.position.x - envR.getX()) / juce::jmax(1.0f, envR.getWidth());
        const float lRaw = 1.0f - (e.position.y - envR.getY()) / juce::jmax(1.0f, envR.getHeight());
        auto& n = curve.nodes[(size_t) dragNodeIndex];
        if (editingMseg() && bendingMseg)
        {
            const float delta = (float)(dragPressPos.y - e.y) / 80.0f;
            n.curve = juce::jlimit(-1.0f, 1.0f, n.curve + delta);
            dragPressPos = e.getPosition();
            if (onMsegChanged) onMsegChanged(curve, false);
            repaint();
            return;
        }
        n.level = juce::jlimit(0.0f, 1.0f, lRaw);
        if (dragNodeIndex == 0) n.timeNorm = 0.0f;
        else if (dragNodeIndex == curve.count - 1) n.timeNorm = 1.0f;
        else
        {
            const float lo = curve.nodes[(size_t) (dragNodeIndex - 1)].timeNorm + 0.005f;
            const float hi = curve.nodes[(size_t) (dragNodeIndex + 1)].timeNorm - 0.005f;
            n.timeNorm = juce::jlimit(lo, juce::jmax(lo, hi), tRaw);
        }
        if (mode == PlayMode::Slice && onSliceEnvelopeChanged != nullptr)
            onSliceEnvelopeChanged(selectedSlice, curve);
        else if (editingMseg() && onMsegChanged) onMsegChanged(curve, false);
        else if (onSingleEnvelopeChanged != nullptr)
            onSingleEnvelopeChanged(curve);
        repaint();
        return;
    }

    if (dragTarget == DragTarget::SliceMarker && asset != nullptr && asset->primaryAudio != nullptr
        && dragSliceIndex >= 0 && dragSliceIndex < (int) dragSliceStarts.size())
    {
        const int64_t total = asset->primaryAudio->frames;
        const int64_t lo = (dragSliceIndex > 0) ? (dragSliceStarts[(size_t) (dragSliceIndex - 1)] + 64) : 0;
        const int64_t hi = (dragSliceIndex + 1 < (int) dragSliceStarts.size())
            ? (dragSliceStarts[(size_t) (dragSliceIndex + 1)] - 64)
            : std::max<int64_t>(lo + 64, total - 64);
        float norm = (float) xToNorm(e.position.x, r);
        norm = snapNorm(norm, e.mods.isShiftDown());
        const int64_t f = std::clamp<int64_t>((int64_t) std::llround((double) norm * (double) total), lo, std::max(lo, hi));
        dragSliceStarts[(size_t) dragSliceIndex] = f;
        readoutX = normToX((double) f / std::max(1.0, (double) total), r);
        readoutText = formatMarkerTime((double) f / std::max(1.0, (double) total), asset.get());
        if (onSlicesEdited != nullptr) onSlicesEdited(dragSliceStarts);
        repaint();
        return;
    }

    if (state == nullptr) return;
    const float rawNorm = (float) xToNorm(e.position.x, r);
    const float snappedNorm = snapNorm(rawNorm, e.mods.isShiftDown());

    if (dragTarget == DragTarget::StartMarker)
    {
        const float eNorm = state->getRawParameterValue(params::endPos)->load();
        const float next = juce::jlimit(0.0f, juce::jmax(0.0f, eNorm - 0.02f), snappedNorm);
        setParamNormWithRaw(params::startPos, next);
        readoutX = normToX(next, r);
        readoutText = formatMarkerTime(next, asset.get());
    }
    else if (dragTarget == DragTarget::EndMarker)
    {
        const float sNorm = state->getRawParameterValue(params::startPos)->load();
        const float next = juce::jlimit(juce::jmin(1.0f, sNorm + 0.02f), 1.0f, snappedNorm);
        setParamNormWithRaw(params::endPos, next);
        readoutX = normToX(next, r);
        readoutText = formatMarkerTime(next, asset.get());
    }
    else if (dragTarget == DragTarget::OneshotRange)
    {
        auto [ns, ne] = moveRangeWithEdgeCompression(rangeDragStart, rangeDragEnd, rangeDragMouseNorm, rawNorm, 0.0f, 1.0f);
        ns = std::clamp(snapNorm(ns, e.mods.isShiftDown()), 0.0f, 0.95f);
        ne = std::clamp(snapNorm(ne, e.mods.isShiftDown()), ns + 0.02f, 1.0f);
        setParamNormWithRaw(params::startPos, ns);
        setParamNormWithRaw(params::endPos, ne);
        readoutX = normToX(0.5 * (ns + ne), r);
        readoutText = formatMarkerTime(ns, asset.get()) + juce::String::fromUTF8(" \xe2\x80\x93 ") + formatMarkerTime(ne, asset.get());
    }
    else if (dragTarget == DragTarget::LoopStart)
    {
        const float le = state->getRawParameterValue(params::loopEnd)->load();
        const float next = juce::jlimit(0.0f, juce::jmax(0.0f, le - 0.02f), snappedNorm);
        setParamNormWithRaw(params::loopStart, next);
        readoutX = normToX(next, r);
        readoutText = formatMarkerTime(next, asset.get());
    }
    else if (dragTarget == DragTarget::LoopEnd)
    {
        const float ls = state->getRawParameterValue(params::loopStart)->load();
        const float next = juce::jlimit(juce::jmin(1.0f, ls + 0.02f), 1.0f, snappedNorm);
        setParamNormWithRaw(params::loopEnd, next);
        readoutX = normToX(next, r);
        readoutText = formatMarkerTime(next, asset.get());
    }
    else if (dragTarget == DragTarget::LoopRange)
    {
        // Slide the entire loop region strictly preserving its exact length (no edge compression).
        const float len = std::max(0.02f, rangeDragEnd - rangeDragStart);
        const float maxStart = std::min(0.95f, std::max(0.0f, 1.0f - len));
        float ns = std::clamp(rangeDragStart + (rawNorm - rangeDragMouseNorm), 0.0f, maxStart);
        ns = std::clamp(snapNorm(ns, e.mods.isShiftDown()), 0.0f, maxStart);
        const float ne = std::clamp(ns + len, ns + 0.01f, 1.0f);
        setParamNormWithRaw(params::loopStart, ns);
        setParamNormWithRaw(params::loopEnd, ne);
        readoutX = normToX(0.5 * (ns + ne), r);
        readoutText = formatMarkerTime(ns, asset.get()) + juce::String::fromUTF8(" \xe2\x80\x93 ") + formatMarkerTime(ne, asset.get());
    }
    else if (dragTarget == DragTarget::LoopXfade)
    {
        const float ls = state->getRawParameterValue(params::loopStart)->load();
        const float le = std::max(ls + 0.02f, state->getRawParameterValue(params::loopEnd)->load());
        const float nextXf = std::clamp((le - rawNorm) / std::max(0.01f, le - ls), 0.0f, 0.5f);
        setParamNormWithRaw(params::loopCrossfade, nextXf);
        readoutX = normToX(le - (le - ls) * nextXf, r);
        readoutText = "XF " + juce::String(juce::roundToInt(nextXf * 100.0f)) + "%";
    }
    repaint();
}

void PlayWaveformStage::mouseUp(const juce::MouseEvent& e)
{
    if (editingMseg() && dragTarget == DragTarget::EnvNode && onMsegChanged)
        onMsegChanged(msegCurve, true);
    switch (dragTarget)
    {
        case DragTarget::AdsrAttack:
            endParamGesture(mode == PlayMode::Instrument ? params::instAttack : params::ampAttack);
            break;
        case DragTarget::AdsrDecaySustain:
            endParamGesture(mode == PlayMode::Instrument ? params::instDecay : params::ampDecay);
            endParamGesture(mode == PlayMode::Instrument ? params::instSustain : params::ampSustain);
            break;
        case DragTarget::AdsrSustainHold:
            endParamGesture(mode == PlayMode::Instrument ? params::instSustain : params::ampSustain);
            break;
        case DragTarget::AdsrRelease:
            endParamGesture(mode == PlayMode::Instrument ? params::instRelease : params::ampRelease);
            break;
        case DragTarget::StartMarker: endParamGesture(params::startPos); break;
        case DragTarget::EndMarker: endParamGesture(params::endPos); break;
        case DragTarget::OneshotRange: endParamGesture(params::startPos); endParamGesture(params::endPos); break;
        case DragTarget::LoopStart: endParamGesture(params::loopStart); break;
        case DragTarget::LoopEnd: endParamGesture(params::loopEnd); break;
        case DragTarget::LoopRange: endParamGesture(params::loopStart); endParamGesture(params::loopEnd); break;
        case DragTarget::LoopXfade: endParamGesture(params::loopCrossfade); break;
        default: break;
    }

    if (draggingRightSelection)
    {
        draggingRightSelection = false;
        if (e.getPosition().getDistanceFrom(dragPressPos) < 4)
        {
            if (mode == PlayMode::Slice)
                selSliceAnchor = selSliceFirst = selSliceLast = -1;
            else
                hasCustomRegion = false;
        }
        updateHoverCursor(e);
        repaint();
        return;
    }

    dragTarget = DragTarget::None;
    dragNodeIndex = -1;
    dragSliceIndex = -1;
    pendingSliceDrag = false;
    pendingSelectionDrag = false;
    externalDragLaunched = false;
    readoutText.clear();
    readoutX = -1.0f;

    if (auditionHeld)
    {
        auditionHeld = false;
        if (onAuditionNote != nullptr) onAuditionNote(false);
    }
    updateHoverCursor(e);
    repaint();
}

void PlayWaveformStage::mouseMove(const juce::MouseEvent& e)
{
    if (dragTarget != DragTarget::None) return;
    updateHoverCursor(e);
}

void PlayWaveformStage::mouseExit(const juce::MouseEvent&)
{
    if (dragTarget != DragTarget::None) return;
    hoverTarget = DragTarget::None;
    hoveredNodeIndex = -1;
    hoveredSliceIndex = -1;
    setMouseCursor(juce::MouseCursor::NormalCursor);
    repaint();
}

bool PlayWaveformStage::keyPressed(const juce::KeyPress& key)
{
    if (!editingMseg() || selectedMsegNode <= 0 || selectedMsegNode >= msegCurve.count - 1 ||
        (key != juce::KeyPress::deleteKey && key != juce::KeyPress::backspaceKey))
        return false;
    for (int i = selectedMsegNode; i + 1 < msegCurve.count; ++i)
        msegCurve.nodes[(size_t)i] = msegCurve.nodes[(size_t)(i + 1)];
    --msegCurve.count;
    selectedMsegNode = -1;
    if (onMsegChanged) onMsegChanged(msegCurve, true);
    repaint();
    return true;
}

void PlayWaveformStage::mouseDoubleClick(const juce::MouseEvent& e)
{
    if (asset == nullptr) return;
    const auto r = waveRect();
    if (! r.contains(e.position)) return;

    if ((!editingMseg() && mode != PlayMode::Slice) || asset->primaryAudio == nullptr) return;

    // 1. Double-click on an existing slice marker anywhere along its vertical line removes it.
    std::vector<int64_t> starts;
    for (const auto& sl : slices) starts.push_back(sl.startFrame);
    const int hitSlice = findSliceMarkerAt(e.position, r);
    if (!editingMseg() && hitSlice >= 0 && starts.size() > 1)
    {
        starts.erase(starts.begin() + hitSlice);
        if (onSlicesEdited != nullptr) onSlicesEdited(starts);
        repaint();
        return;
    }

    // 2. If per-slice envelope editing is visible, double-clicking a node removes it (or near the line adds one).
    if (editingMseg() || showSliceEnvelope)
    {
        const auto envR = activeEnvelopeRect();
        if (envR.contains(e.position))
        {
            auto& curve = editableCurve();
            const int hitNode = findEnvNodeAt(e.position, envR, curve);
            if (hitNode > 0 && hitNode < curve.count - 1 && curve.count > 2)
            {
                for (int i = hitNode; i + 1 < curve.count; ++i)
                    curve.nodes[(size_t) i] = curve.nodes[(size_t) (i + 1)];
                --curve.count;
                curve.sanitise();
                if (editingMseg()) { if (onMsegChanged) onMsegChanged(curve, true); }
                else if (onSliceEnvelopeChanged) onSliceEnvelopeChanged(selectedSlice, curve);
                repaint();
                return;
            }
            const float t = juce::jlimit(0.01f, 0.99f, (e.position.x - envR.getX()) / juce::jmax(1.0f, envR.getWidth()));
            const float l = juce::jlimit(0.0f, 1.0f, 1.0f - (e.position.y - envR.getY()) / juce::jmax(1.0f, envR.getHeight()));
            if (hitNode < 0 && curve.count < maxEnvelopeNodes && (editingMseg() || std::abs(l - curve.evaluate(t)) < 0.12f))
            {
                int insertAt = 1;
                while (insertAt < curve.count && curve.nodes[(size_t) insertAt].timeNorm < t) ++insertAt;
                for (int i = curve.count; i > insertAt; --i)
                    curve.nodes[(size_t) i] = curve.nodes[(size_t) (i - 1)];
                curve.nodes[(size_t) insertAt] = { t, l, 0.0f };
                ++curve.count;
                curve.sanitise();
                if (editingMseg()) { if (onMsegChanged) onMsegChanged(curve, true); }
                else if (onSliceEnvelopeChanged) onSliceEnvelopeChanged(selectedSlice, curve);
                repaint();
                return;
            }
        }
    }

    if (editingMseg()) return;
    // 3. Double-click anywhere else on the waveform adds a new slice marker at that position.
    if ((int) starts.size() < maxPlaySlices)
    {
        const float norm = snapNorm((float) xToNorm(e.position.x, r), e.mods.isShiftDown());
        const int64_t f = std::clamp<int64_t>((int64_t) std::llround((double) norm * (double) asset->primaryAudio->frames),
                                              0, std::max<int64_t>(0, asset->primaryAudio->frames - 32));
        starts.push_back(f);
        std::sort(starts.begin(), starts.end());
        starts.erase(std::unique(starts.begin(), starts.end()), starts.end());
        if (onSlicesEdited != nullptr) onSlicesEdited(starts);
        repaint();
    }
}

void PlayWaveformStage::mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel)
{
    const auto r = waveRect();
    if (! r.contains(e.position) || asset == nullptr) return;

    // Horizontal swipe or Shift+Wheel pans when zoomed in
    if ((std::abs(wheel.deltaX) > std::abs(wheel.deltaY) || e.mods.isShiftDown()) && (viewEnd - viewStart) < 0.999)
    {
        const double span = viewEnd - viewStart;
        const double delta = (std::abs(wheel.deltaX) > std::abs(wheel.deltaY)) ? wheel.deltaX : wheel.deltaY;
        viewStart = std::clamp(viewStart - delta * span * 0.45, 0.0, 1.0 - span);
        viewEnd = viewStart + span;
        repaint();
        return;
    }

    const float deltaY = wheel.deltaY != 0.0f ? wheel.deltaY : wheel.deltaX;
    if (deltaY == 0.0f) return;
    zoomAround(e.position.x, deltaY > 0.0f ? 1.25 : 0.80);
}

void PlayWaveformStage::mouseMagnify(const juce::MouseEvent& e, float magnifyAmount)
{
    const auto r = waveRect();
    if (! r.contains(e.position) || asset == nullptr) return;
    zoomAround(e.position.x, std::clamp((double) magnifyAmount, 0.5, 2.0));
}

bool PlayWaveformStage::isInterestedInFileDrag(const juce::StringArray& files)
{
    return files.size() >= 1;
}

void PlayWaveformStage::fileDragEnter(const juce::StringArray&, int, int)
{
    fileDragHover = true;
    repaint();
}

void PlayWaveformStage::fileDragExit(const juce::StringArray&)
{
    fileDragHover = false;
    repaint();
}

void PlayWaveformStage::filesDropped(const juce::StringArray& files, int, int)
{
    fileDragHover = false;
    repaint();
    if (! files.isEmpty() && onFileDropped != nullptr)
        onFileDropped(juce::File(files[0]));
}

} // namespace sonicator::play
