#include "PlayLfoPopover.h"
#include "play/state/PlayParameters.h"
#include "ui/shell/AppFonts.h"
#include "ui/shell/StudioControls.h"
#include "ui/shell/Theme.h"
#include <cmath>

namespace sonicator::play {
namespace {
constexpr double kTwoPi = 6.28318530717958647692;
constexpr int kHeaderH = 40;
constexpr int kPadX = 16;

float evalWave(LfoWaveform shape, double phase01) noexcept
{
    const double p = phase01 - std::floor(phase01);
    switch (shape)
    {
        case LfoWaveform::Sine:     return (float) std::sin(kTwoPi * p);
        case LfoWaveform::Triangle: return (float) (p < 0.25 ? p * 4.0 : (p < 0.75 ? 2.0 - p * 4.0 : p * 4.0 - 4.0));
        case LfoWaveform::SawUp:    return (float) (p * 2.0 - 1.0);
        case LfoWaveform::SawDown:  return (float) (1.0 - p * 2.0);
        case LfoWaveform::Square:   return p < 0.5 ? 1.0f : -1.0f;
    }
    return 0.0f;
}

juce::String targetShortName(ModTarget t)
{
    switch (t)
    {
        case ModTarget::Off:         return {};
        case ModTarget::Pitch:       return "Pitch";
        case ModTarget::Pan:         return "Pan";
        case ModTarget::Cutoff:      return "Cutoff";
        case ModTarget::Resonance:   return "Reso";
        case ModTarget::SampleStart: return "Start";
        case ModTarget::LoopPos:     return "Loop Pos";
        case ModTarget::Xfade:       return "Xfade";
        case ModTarget::Gain:        return "Gain";
        case ModTarget::Lfo1Speed:   return "LFO1 Spd";
        case ModTarget::Lfo1Depth:   return "LFO1 Dep";
        case ModTarget::Lfo2Speed:   return "LFO2 Spd";
        case ModTarget::Lfo2Depth:   return "LFO2 Dep";
    }
    return {};
}
} // namespace

PlayLfoPopover::PlayLfoPopover(juce::AudioProcessorValueTreeState& apvts,
                               PlayEngine& engine,
                               std::function<void()> onOpenMod,
                               int initialTab)
    : state(apvts),
      playEngine(engine),
      openModCallback(std::move(onOpenMod)),
      currentTab(juce::jlimit(0, 2, initialTab))
{
    setWantsKeyboardFocus(true);

    // Seed S&H history buffer so the initial view shows a clear stepped trace even before playback.
    float held = 0.0f;
    for (int i = 0; i < shHistorySize; ++i)
    {
        if (i % 6 == 0)
        {
            uint32_t x = previewRng;
            x ^= x << 13; x ^= x >> 17; x ^= x << 5;
            previewRng = x;
            held = (float) (x & 0x00ffffffu) / (float) 0x01000000u * 2.0f - 1.0f;
        }
        shHistory[(size_t) i] = held;
    }

    tabBar.setItems({ "LFO 1", "LFO 2", "S&H" });
    tabBar.setSelectedIndex(currentTab, false);
    tabBar.onSelect = [this](int idx) { selectTab(idx); };
    addAndMakeVisible(tabBar);

    modBtn.getProperties().set(studio::properties::chip, 2);
    studio::setCompactChip(modBtn, true);
    modBtn.setWantsKeyboardFocus(false);
    modBtn.setTooltip("Open Modulation Matrix");
    modBtn.onClick = [this]
    {
        if (openModCallback != nullptr) openModCallback();
    };
    addAndMakeVisible(modBtn);

    resetBtn.getProperties().set(studio::properties::chip, 2);
    studio::setCompactChip(resetBtn, true);
    resetBtn.setWantsKeyboardFocus(false);
    resetBtn.setTooltip("Reset current modulator to defaults");
    resetBtn.onClick = [this] { resetCurrentModulator(); };
    addAndMakeVisible(resetBtn);

    const char* shapeLabels[] = { "Sin", "Tri", "Saw+", "Saw-", "Sqr" };
    for (int i = 0; i < 5; ++i)
    {
        auto& b = shapeBtns[(size_t) i];
        b.setButtonText(shapeLabels[i]);
        b.getProperties().set(studio::properties::chip, 2);
        studio::setCompactChip(b, true);
        b.setWantsKeyboardFocus(false);
        b.onClick = [this, i]
        {
            if (currentTab == 0) setRaw(params::lfo1Shape, (float) i);
            else if (currentTab == 1) setRaw(params::lfo2Shape, (float) i);
            syncButtonsFromParams();
            repaint();
        };
        addAndMakeVisible(b);
    }

    syncBtn.setClickingTogglesState(true);
    syncBtn.getProperties().set(studio::properties::chip, 2);
    studio::setCompactChip(syncBtn, true);
    syncBtn.setWantsKeyboardFocus(false);
    syncBtn.setTooltip("Sync modulator rate to host DAW tempo (BPM)");
    syncBtn.onClick = [this]
    {
        const bool on = syncBtn.getToggleState();
        const char* id = currentTab == 0 ? params::lfo1Sync : (currentTab == 1 ? params::lfo2Sync : params::shSync);
        setRaw(id, on ? 1.0f : 0.0f);
        updateRateKnobBinding();
        repaint();
    };
    addAndMakeVisible(syncBtn);

    retrigBtn.setClickingTogglesState(true);
    retrigBtn.getProperties().set(studio::properties::chip, 2);
    studio::setCompactChip(retrigBtn, true);
    retrigBtn.setWantsKeyboardFocus(false);
    retrigBtn.setTooltip("Retrigger modulator per MIDI note (otherwise free-running global clock)");
    retrigBtn.onClick = [this]
    {
        const bool on = retrigBtn.getToggleState();
        const char* id = currentTab == 0 ? params::lfo1Retrig : (currentTab == 1 ? params::lfo2Retrig : params::shRetrig);
        setRaw(id, on ? 1.0f : 0.0f);
        repaint();
    };
    addAndMakeVisible(retrigBtn);

    addAndMakeVisible(rateKnob);
    addAndMakeVisible(depthKnob);
    addAndMakeVisible(thirdKnob);
    addAndMakeVisible(fourthKnob);
    addChildComponent(phaseKnob);

    rebindControlsForTab();
    lastTel = playEngine.readTelemetry();
    startTimerHz(30);
}

PlayLfoPopover::~PlayLfoPopover()
{
    stopTimer();
}

int PlayLfoPopover::readChoice(const char* id, int fallback) const noexcept
{
    if (auto* p = state.getRawParameterValue(id))
        return (int) std::lround(p->load(std::memory_order_relaxed));
    return fallback;
}

float PlayLfoPopover::readFloat(const char* id, float fallback) const noexcept
{
    if (auto* p = state.getRawParameterValue(id))
        return p->load(std::memory_order_relaxed);
    return fallback;
}

bool PlayLfoPopover::readBool(const char* id, bool fallback) const noexcept
{
    if (auto* p = state.getRawParameterValue(id))
        return p->load(std::memory_order_relaxed) >= 0.5f;
    return fallback;
}

void PlayLfoPopover::setRaw(const char* id, float value)
{
    if (auto* p = state.getParameter(id))
    {
        const auto& r = p->getNormalisableRange();
        p->setValueNotifyingHost(r.convertTo0to1(juce::jlimit(r.start, r.end, value)));
    }
}

void PlayLfoPopover::selectTab(int idx)
{
    const int clamped = juce::jlimit(0, 2, idx);
    if (clamped == currentTab) return;
    currentTab = clamped;
    tabBar.setSelectedIndex(currentTab, false);
    rebindControlsForTab();
    resized();
    repaint();
}

void PlayLfoPopover::updateRateKnobBinding()
{
    const char* syncId = currentTab == 0 ? params::lfo1Sync : (currentTab == 1 ? params::lfo2Sync : params::shSync);
    const bool syncOn = readBool(syncId, false);
    boundRateIsSync = syncOn;

    const auto cyan = theme::isDark ? juce::Colour(0xff4fc3f7) : juce::Colour(0xff0e7490);
    if (syncOn)
    {
        const char* divId = currentTab == 0 ? params::lfo1SyncDiv : (currentTab == 1 ? params::lfo2SyncDiv : params::shSyncDiv);
        const auto divChoices = params::lfoSyncDivChoices();
        rateKnob.bindParameter(state, divId, "Rate", false, [divChoices](float v)
        {
            const int idx = juce::jlimit(0, divChoices.size() - 1, (int) std::lround(v));
            return divChoices[idx];
        });
        rateKnob.setAccentColour(cyan);
        rateKnob.setTooltip("Tempo-synced note division");
    }
    else
    {
        const char* rateId = currentTab == 0 ? params::lfo1Rate : (currentTab == 1 ? params::lfo2Rate : params::shRate);
        rateKnob.bindParameter(state, rateId, "Rate", false, [](float v)
        {
            return v >= 10.0f ? juce::String(v, 1) + " Hz" : juce::String(v, 2) + " Hz";
        });
        rateKnob.setAccentColour(cyan);
        rateKnob.setTooltip("Free-running modulation rate in Hz");
    }
}

void PlayLfoPopover::rebindControlsForTab()
{
    const auto cyan = theme::isDark ? juce::Colour(0xff4fc3f7) : juce::Colour(0xff0e7490);
    auto pctFmt = [](float v) { return juce::String(juce::roundToInt(v * 100.0f)) + "%"; };
    auto timeFmt = [](float v)
    {
        if (v <= 0.0005f) return juce::String("0 ms");
        if (v >= 1.0f) return juce::String(v, 2) + " s";
        return juce::String(juce::roundToInt(v * 1000.0f)) + " ms";
    };
    auto degFmt = [](float v) { return juce::String(juce::roundToInt(v)) + juce::String::charToString(0x00b0); };

    updateRateKnobBinding();

    if (currentTab == 0 || currentTab == 1)
    {
        const bool is1 = (currentTab == 0);
        depthKnob.bindParameter(state, is1 ? params::lfo1Depth : params::lfo2Depth, "Depth", false, pctFmt);
        depthKnob.setAccentColour(cyan);
        depthKnob.setTooltip("Modulator output amplitude scaling");

        thirdKnob.bindParameter(state, is1 ? params::lfo1Delay : params::lfo2Delay, "Delay", false, timeFmt);
        thirdKnob.setAccentColour(cyan);
        thirdKnob.setTooltip("Delay after note-on before LFO begins");

        fourthKnob.bindParameter(state, is1 ? params::lfo1Fade : params::lfo2Fade, "Fade", false, timeFmt);
        fourthKnob.setAccentColour(cyan);
        fourthKnob.setTooltip("Fade-in ramp duration after Delay completes");

        phaseKnob.bindParameter(state, is1 ? params::lfo1Phase : params::lfo2Phase, "Phase", false, degFmt);
        phaseKnob.setAccentColour(cyan);
        phaseKnob.setTooltip("Initial phase offset in degrees (0-360)");
        phaseKnob.setVisible(true);

        for (auto& b : shapeBtns) b.setVisible(true);
    }
    else
    {
        depthKnob.bindParameter(state, params::shDepth, "Depth", false, pctFmt);
        depthKnob.setAccentColour(cyan);
        depthKnob.setTooltip("Sample & Hold output amplitude scaling");

        thirdKnob.bindParameter(state, params::shSmooth, "Smooth", false, pctFmt);
        thirdKnob.setAccentColour(cyan);
        thirdKnob.setTooltip("Slew smoothing between stepped random values (0% = hard step)");

        fourthKnob.bindParameter(state, params::shDelay, "Delay", false, timeFmt);
        fourthKnob.setAccentColour(cyan);
        fourthKnob.setTooltip("Delay after note-on before S&H modulation begins");

        phaseKnob.clearBinding();
        phaseKnob.setVisible(false);
        for (auto& b : shapeBtns) b.setVisible(false);
    }

    syncButtonsFromParams();
}

void PlayLfoPopover::syncButtonsFromParams()
{
    if (currentTab == 0 || currentTab == 1)
    {
        const int shape = readChoice(currentTab == 0 ? params::lfo1Shape : params::lfo2Shape, 0);
        for (int i = 0; i < 5; ++i)
            shapeBtns[(size_t) i].setToggleState(i == shape, juce::dontSendNotification);
    }
    const char* syncId = currentTab == 0 ? params::lfo1Sync : (currentTab == 1 ? params::lfo2Sync : params::shSync);
    const char* retrigId = currentTab == 0 ? params::lfo1Retrig : (currentTab == 1 ? params::lfo2Retrig : params::shRetrig);
    syncBtn.setToggleState(readBool(syncId, false), juce::dontSendNotification);
    retrigBtn.setToggleState(readBool(retrigId, false), juce::dontSendNotification);
}

void PlayLfoPopover::resetCurrentModulator()
{
    if (currentTab == 0)
    {
        setRaw(params::lfo1Shape, (float) (int) LfoWaveform::Sine);
        setRaw(params::lfo1Sync, 0.0f);
        setRaw(params::lfo1Rate, 1.5f);
        setRaw(params::lfo1SyncDiv, (float) (int) LfoSyncDiv::Quarter);
        setRaw(params::lfo1Depth, 1.0f);
        setRaw(params::lfo1Delay, 0.0f);
        setRaw(params::lfo1Fade, 0.0f);
        setRaw(params::lfo1Phase, 0.0f);
        setRaw(params::lfo1Retrig, 0.0f);
    }
    else if (currentTab == 1)
    {
        setRaw(params::lfo2Shape, (float) (int) LfoWaveform::Triangle);
        setRaw(params::lfo2Sync, 0.0f);
        setRaw(params::lfo2Rate, 4.0f);
        setRaw(params::lfo2SyncDiv, (float) (int) LfoSyncDiv::Eighth);
        setRaw(params::lfo2Depth, 1.0f);
        setRaw(params::lfo2Delay, 0.0f);
        setRaw(params::lfo2Fade, 0.0f);
        setRaw(params::lfo2Phase, 0.0f);
        setRaw(params::lfo2Retrig, 0.0f);
    }
    else
    {
        setRaw(params::shSync, 0.0f);
        setRaw(params::shRate, 4.0f);
        setRaw(params::shSyncDiv, (float) (int) LfoSyncDiv::Eighth);
        setRaw(params::shDepth, 1.0f);
        setRaw(params::shSmooth, 0.0f);
        setRaw(params::shDelay, 0.0f);
        setRaw(params::shRetrig, 0.0f);
    }
    updateRateKnobBinding();
    syncButtonsFromParams();
    repaint();
}

void PlayLfoPopover::timerCallback()
{
    lastTel = playEngine.readTelemetry();
    const char* syncId = currentTab == 0 ? params::lfo1Sync : (currentTab == 1 ? params::lfo2Sync : params::shSync);
    if (readBool(syncId, false) != boundRateIsSync)
        updateRateKnobBinding();
    syncButtonsFromParams();

    // Update S&H rolling history ring buffer when audio is ticking (or keep subtle preview visible).
    if (lastTel.activeVoices > 0 || std::abs(lastTel.shValue) > 0.0001f)
    {
        shHistory[(size_t) shHistoryWrite] = juce::jlimit(-1.0f, 1.0f, lastTel.shValue);
        shHistoryWrite = (shHistoryWrite + 1) % shHistorySize;
    }
    repaint();
}

juce::Rectangle<float> PlayLfoPopover::graphArea() const
{
    return { (float) kPadX, 46.0f, (float) (getWidth() - kPadX * 2), 120.0f };
}

juce::String PlayLfoPopover::routingSummaryForSource(ModSource src) const
{
    juce::StringArray targets;
    for (int i = 0; i < maxModSlots; ++i)
    {
        const auto s = (ModSource) readChoice(params::modSlotSrc[(size_t) i], 0);
        const auto d = (ModTarget) readChoice(params::modSlotDst[(size_t) i], 0);
        const float amt = readFloat(params::modSlotAmt[(size_t) i], 0.0f);
        if (s == src && d != ModTarget::Off && std::abs(amt) > 0.005f)
        {
            const auto name = targetShortName(d);
            if (name.isNotEmpty() && ! targets.contains(name))
                targets.add(name);
        }
    }
    if (targets.isEmpty()) return "Not routed";
    return juce::String::fromUTF8("\xe2\x86\x92 ") + targets.joinIntoString(", ");
}

void PlayLfoPopover::resized()
{
    resetBtn.setBounds(getWidth() - 68, 8, 54, 24);
    modBtn.setBounds(resetBtn.getX() - 48, 8, 42, 24);

    const int tabW = 198;
    tabBar.setBounds((getWidth() - tabW) / 2 - 8, 7, tabW, 26);

    const int stripY = 176;
    if (currentTab == 0 || currentTab == 1)
    {
        int x = kPadX;
        const int bw = 48;
        for (int i = 0; i < 5; ++i)
        {
            shapeBtns[(size_t) i].setBounds(x, stripY, bw, 26);
            x += bw + 5;
        }
    }
    retrigBtn.setBounds(getWidth() - kPadX - 58, stripY, 58, 26);
    syncBtn.setBounds(retrigBtn.getX() - 56, stripY, 50, 26);

    auto knobArea = juce::Rectangle<int>(kPadX, 214, getWidth() - kPadX * 2, 108);
    if (currentTab == 0 || currentTab == 1)
    {
        const int kw = knobArea.getWidth() / 5;
        rateKnob.setBounds(knobArea.removeFromLeft(kw));
        depthKnob.setBounds(knobArea.removeFromLeft(kw));
        thirdKnob.setBounds(knobArea.removeFromLeft(kw));
        fourthKnob.setBounds(knobArea.removeFromLeft(kw));
        phaseKnob.setBounds(knobArea);
    }
    else
    {
        const int kw = knobArea.getWidth() / 4;
        rateKnob.setBounds(knobArea.removeFromLeft(kw));
        depthKnob.setBounds(knobArea.removeFromLeft(kw));
        thirdKnob.setBounds(knobArea.removeFromLeft(kw));
        fourthKnob.setBounds(knobArea);
    }
}

void PlayLfoPopover::paint(juce::Graphics& g)
{
    const auto cyan = theme::isDark ? juce::Colour(0xff4fc3f7) : juce::Colour(0xff0e7490);
    const auto amber = theme::isDark ? juce::Colour(0xffffb74d) : juce::Colour(0xffb45309);

    // Header
    g.setFont(fonts::font(10.5f, fonts::Weight::semiBold).withExtraKerningFactor(0.10f));
    g.setColour(theme::muted);
    g.drawText("MODULATORS", kPadX, 8, 120, 24, juce::Justification::centredLeft);

    g.setColour(theme::line);
    g.drawHorizontalLine(kHeaderH - 1, (float) kPadX, (float) getWidth() - (float) kPadX);

    // S&H strip caption
    if (currentTab == 2)
    {
        g.setFont(fonts::font(11.0f, fonts::Weight::medium));
        g.setColour(theme::muted);
        const bool syncOn = readBool(params::shSync, false);
        const juce::String caption = syncOn
            ? ("Sample & Hold  " + juce::String::fromUTF8("\xc2\xb7") + "  " + juce::String(juce::roundToInt(lastTel.hostBpm)) + " BPM")
            : "Sample & Hold Random";
        g.drawText(caption, kPadX, 176, 260, 26, juce::Justification::centredLeft, false);
    }

    // Recessed visualizer card
    const auto r = graphArea();
    g.setColour(theme::table);
    g.fillRoundedRectangle(r, 8.0f);
    g.setColour(theme::line);
    g.drawRoundedRectangle(r.reduced(0.5f), 8.0f, 1.0f);

    g.saveState();
    juce::Path clip;
    clip.addRoundedRectangle(r.reduced(1.0f), 7.0f);
    g.reduceClipRegion(clip);

    const float midY = r.getCentreY();
    const float ampY = (r.getHeight() - 26.0f) * 0.5f;

    // Subtle grid lines
    g.setColour(theme::line.withAlpha(0.45f));
    g.drawVerticalLine(juce::roundToInt(r.getCentreX()), r.getY() + 2.0f, r.getBottom() - 2.0f);
    g.drawVerticalLine(juce::roundToInt(r.getX() + r.getWidth() * 0.25f), r.getY() + 2.0f, r.getBottom() - 2.0f);
    g.drawVerticalLine(juce::roundToInt(r.getX() + r.getWidth() * 0.75f), r.getY() + 2.0f, r.getBottom() - 2.0f);
    g.setColour(theme::line.withAlpha(0.80f));
    g.drawHorizontalLine(juce::roundToInt(midY), r.getX() + 2.0f, r.getRight() - 2.0f);

    const ModSource thisSrc = currentTab == 0 ? ModSource::Lfo1
                            : (currentTab == 1 ? ModSource::Lfo2 : ModSource::SampleAndHold);
    const auto routeText = routingSummaryForSource(thisSrc);
    const bool isRouted = (routeText != "Not routed");

    if (currentTab == 0 || currentTab == 1)
    {
        const bool is1 = (currentTab == 0);
        const auto shape = (LfoWaveform) juce::jlimit(0, 4, readChoice(is1 ? params::lfo1Shape : params::lfo2Shape, 0));
        const float depth = juce::jlimit(0.0f, 1.0f, readFloat(is1 ? params::lfo1Depth : params::lfo2Depth, 1.0f));
        const float delaySec = readFloat(is1 ? params::lfo1Delay : params::lfo2Delay, 0.0f);
        const float fadeSec = readFloat(is1 ? params::lfo1Fade : params::lfo2Fade, 0.0f);
        const float phaseDeg = readFloat(is1 ? params::lfo1Phase : params::lfo2Phase, 0.0f);
        const bool syncOn = readBool(is1 ? params::lfo1Sync : params::lfo2Sync, false);
        const float livePhase = is1 ? lastTel.lfo1Phase : lastTel.lfo2Phase;
        const float liveVal = is1 ? lastTel.lfo1Value : lastTel.lfo2Value;

        // Draw 2 full cycles of the selected waveform with Phase & Depth applied.
        constexpr int steps = 200;
        const double cycles = 2.0;
        juce::Path wavePath, fillPath;
        fillPath.startNewSubPath(r.getX(), midY);
        for (int i = 0; i <= steps; ++i)
        {
            const float u = (float) i / (float) steps;
            const double ph = (double) u * cycles + (double) phaseDeg / 360.0;
            float env = 1.0f;
            if (delaySec > 0.001f || fadeSec > 0.001f)
            {
                const float totalVisSec = juce::jmax(0.5f, delaySec + fadeSec + 0.5f);
                const float tSec = u * totalVisSec;
                if (tSec < delaySec) env = 0.0f;
                else if (fadeSec > 0.001f) env = juce::jlimit(0.0f, 1.0f, (tSec - delaySec) / fadeSec);
            }
            const float yVal = evalWave(shape, ph) * depth * env;
            const float x = r.getX() + u * r.getWidth();
            const float y = midY - yVal * ampY;
            if (i == 0) wavePath.startNewSubPath(x, y);
            else wavePath.lineTo(x, y);
            fillPath.lineTo(x, y);
        }
        fillPath.lineTo(r.getRight(), midY);
        fillPath.closeSubPath();

        // Subtle delay shade overlay
        if (delaySec > 0.001f)
        {
            const float totalVisSec = juce::jmax(0.5f, delaySec + fadeSec + 0.5f);
            const float dx = r.getX() + (delaySec / totalVisSec) * r.getWidth();
            g.setColour(amber.withAlpha(0.10f));
            g.fillRect(r.getX(), r.getY(), dx - r.getX(), r.getHeight());
            g.setColour(amber.withAlpha(0.45f));
            g.drawVerticalLine(juce::roundToInt(dx), r.getY(), r.getBottom());
        }

        juce::ColourGradient grad(cyan.withAlpha(0.24f), r.getX(), r.getY(),
                                  cyan.withAlpha(0.02f), r.getX(), r.getBottom(), false);
        g.setGradientFill(grad);
        g.fillPath(fillPath);
        g.setColour(cyan);
        g.strokePath(wavePath, juce::PathStrokeType(2.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

        // Live moving playhead dot over cycle 1
        const float pxNorm = juce::jlimit(0.0f, 1.0f, std::fmod(livePhase, 1.0f));
        const float px = r.getX() + pxNorm * r.getWidth() * 0.5f;
        const float py = midY - juce::jlimit(-1.0f, 1.0f, liveVal) * ampY;
        g.setColour(cyan.withAlpha(0.32f));
        g.drawVerticalLine(juce::roundToInt(px), r.getY() + 2.0f, r.getBottom() - 2.0f);
        g.setColour(cyan.withAlpha(0.26f));
        g.fillEllipse(px - 8.0f, py - 8.0f, 16.0f, 16.0f);
        g.setColour(theme::text);
        g.fillEllipse(px - 3.5f, py - 3.5f, 7.0f, 7.0f);

        // Rate/BPM badge pill top-left
        const float effHz = resolveLfoRateHz(
            syncOn,
            readFloat(is1 ? params::lfo1Rate : params::lfo2Rate, 1.5f),
            (LfoSyncDiv) readChoice(is1 ? params::lfo1SyncDiv : params::lfo2SyncDiv, 4),
            lastTel.hostBpm);
        const juce::String rateInfo = syncOn
            ? (juce::String(juce::roundToInt(lastTel.hostBpm)) + " BPM  (" + juce::String(effHz, 2) + " Hz)")
            : (juce::String(effHz, 2) + " Hz");
        const auto infoFont = fonts::font(9.5f, fonts::Weight::semiBold);
        const float infoW = juce::jmin(180.0f, juce::GlyphArrangement::getStringWidth(infoFont, rateInfo) + 14.0f);
        const auto infoPill = juce::Rectangle<float>(r.getX() + 8.0f, r.getY() + 6.0f, infoW, 18.0f);
        g.setColour(theme::panel.withAlpha(0.88f));
        g.fillRoundedRectangle(infoPill, 9.0f);
        g.setColour(theme::line);
        g.drawRoundedRectangle(infoPill.reduced(0.5f), 9.0f, 1.0f);
        g.setFont(infoFont);
        g.setColour(theme::muted);
        g.drawText(rateInfo, infoPill.reduced(6.0f, 0.0f), juce::Justification::centred, false);
    }
    else
    {
        const float depth = juce::jlimit(0.0f, 1.0f, readFloat(params::shDepth, 1.0f));
        const float smooth = juce::jlimit(0.0f, 1.0f, readFloat(params::shSmooth, 0.0f));
        const float effHz = resolveLfoRateHz(
            readBool(params::shSync, false),
            readFloat(params::shRate, 4.0f),
            (LfoSyncDiv) readChoice(params::shSyncDiv, 5),
            lastTel.hostBpm);

        // Render S&H history buffer with optional slew preview matching Smooth knob.
        juce::Path trace, fillPath;
        float prevY = midY;
        const float slewAlpha = smooth <= 0.005f ? 1.0f : juce::jlimit(0.05f, 0.95f, 1.0f - smooth * 0.88f);
        float slewState = shHistory[(size_t) shHistoryWrite] * depth;
        fillPath.startNewSubPath(r.getX(), midY);
        for (int i = 0; i < shHistorySize; ++i)
        {
            const int idx = (shHistoryWrite + i) % shHistorySize;
            const float raw = shHistory[(size_t) idx] * depth;
            slewState += (raw - slewState) * slewAlpha;
            const float x = r.getX() + (float) i / (float) (shHistorySize - 1) * r.getWidth();
            const float y = midY - juce::jlimit(-1.0f, 1.0f, slewState) * ampY;
            if (i == 0)
            {
                trace.startNewSubPath(x, y);
                fillPath.lineTo(x, y);
            }
            else if (smooth <= 0.02f)
            {
                trace.lineTo(x, prevY);
                trace.lineTo(x, y);
                fillPath.lineTo(x, prevY);
                fillPath.lineTo(x, y);
            }
            else
            {
                trace.lineTo(x, y);
                fillPath.lineTo(x, y);
            }
            prevY = y;
        }
        fillPath.lineTo(r.getRight(), midY);
        fillPath.closeSubPath();

        juce::ColourGradient grad(cyan.withAlpha(0.24f), r.getX(), r.getY(),
                                  cyan.withAlpha(0.02f), r.getX(), r.getBottom(), false);
        g.setGradientFill(grad);
        g.fillPath(fillPath);
        g.setColour(cyan);
        g.strokePath(trace, juce::PathStrokeType(2.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

        // Live rightmost dot
        const float dotY = prevY;
        g.setColour(cyan.withAlpha(0.28f));
        g.fillEllipse(r.getRight() - 10.0f, dotY - 8.0f, 16.0f, 16.0f);
        g.setColour(theme::text);
        g.fillEllipse(r.getRight() - 5.5f, dotY - 3.5f, 7.0f, 7.0f);

        const juce::String shInfo = juce::String(effHz, 2) + " Hz  " + juce::String::fromUTF8("\xc2\xb7") + "  Smooth " + juce::String(juce::roundToInt(smooth * 100.0f)) + "%";
        const auto infoFont = fonts::font(9.5f, fonts::Weight::semiBold);
        const float infoW = juce::jmin(200.0f, juce::GlyphArrangement::getStringWidth(infoFont, shInfo) + 14.0f);
        const auto infoPill = juce::Rectangle<float>(r.getX() + 8.0f, r.getY() + 6.0f, infoW, 18.0f);
        g.setColour(theme::panel.withAlpha(0.88f));
        g.fillRoundedRectangle(infoPill, 9.0f);
        g.setColour(theme::line);
        g.drawRoundedRectangle(infoPill.reduced(0.5f), 9.0f, 1.0f);
        g.setFont(infoFont);
        g.setColour(theme::muted);
        g.drawText(shInfo, infoPill.reduced(6.0f, 0.0f), juce::Justification::centred, false);
    }

    // Routing summary pill top-right
    const auto routeFont = fonts::font(9.5f, fonts::Weight::semiBold);
    const float pillW = juce::jmin(240.0f, juce::GlyphArrangement::getStringWidth(routeFont, routeText) + 16.0f);
    const auto pill = juce::Rectangle<float>(r.getRight() - pillW - 8.0f, r.getY() + 6.0f, pillW, 18.0f);
    g.setColour(theme::panel.withAlpha(0.88f));
    g.fillRoundedRectangle(pill, 9.0f);
    g.setColour(isRouted ? cyan.withAlpha(0.55f) : theme::line);
    g.drawRoundedRectangle(pill.reduced(0.5f), 9.0f, 1.0f);
    g.setFont(routeFont);
    g.setColour(isRouted ? cyan : theme::muted);
    g.drawText(routeText, pill.reduced(7.0f, 0.0f), juce::Justification::centred, true);

    g.restoreState();
}

} // namespace sonicator::play
