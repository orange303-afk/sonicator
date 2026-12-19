#include "PlayEqPopover.h"
#include "play/state/PlayParameters.h"
#include "ui/shell/AppFonts.h"
#include "ui/shell/StudioControls.h"
#include "ui/shell/Theme.h"
#include <array>
#include <cmath>

namespace sonicator::play {

PlayEqPopover::PlayEqPopover(juce::AudioProcessorValueTreeState& apvts, PlayEngine& engine)
    : state(apvts), playEngine(engine)
{
    prePostBtn.getProperties().set(studio::properties::chip, 2);
    prePostBtn.setButtonText("POST");
    prePostBtn.setToggleState(true, juce::dontSendNotification);
    prePostBtn.onClick = [this]
    {
        postMode = ! postMode;
        prePostBtn.setButtonText(postMode ? "POST" : "PRE");
        prePostBtn.setToggleState(postMode, juce::dontSendNotification);
        repaint();
    };
    addAndMakeVisible(prePostBtn);

    bypassBtn.setClickingTogglesState(true);
    bypassBtn.getProperties().set(studio::properties::chip, 2);
    bypassBtn.onClick = [this]
    {
        if (auto* p = state.getParameter(params::eqEnabled))
            p->setValueNotifyingHost(bypassBtn.getToggleState() ? 1.0f : 0.0f);
        repaint();
    };
    addAndMakeVisible(bypassBtn);

    resetBtn.getProperties().set(studio::properties::chip, 2);
    resetBtn.onClick = [this]
    {
        setRaw(params::eqLowCutHz, 20.0f);
        setRaw(params::eqLowDb, 0.0f);
        setRaw(params::eqMidFreq, 1200.0f);
        setRaw(params::eqMidDb, 0.0f);
        setRaw(params::eqHighDb, 0.0f);
        setRaw(params::eqHighCutHz, 20000.0f);
        repaint();
    };
    addAndMakeVisible(resetBtn);

    auto dbFmt = [](float v) { return (v > 0.05f ? "+" : "") + juce::String(v, 1) + " dB"; };
    auto hzFmt = [](float v) { return v >= 1000.0f ? juce::String(v / 1000.0f, 2) + " kHz" : juce::String(juce::roundToInt(v)) + " Hz"; };
    auto loCutFmt = [hzFmt](float v) { return v <= 20.5f ? juce::String("Off") : hzFmt(v); };
    auto hiCutFmt = [hzFmt](float v) { return v >= 19800.0f ? juce::String("Off") : hzFmt(v); };

    lowCutKnob.bindParameter(state, params::eqLowCutHz, "Low Cut", false, loCutFmt);
    lowCutKnob.setAccentColour(theme::isDark ? juce::Colour(0xff4fc3f7) : juce::Colour(0xff0e7490));
    lowCutKnob.setTooltip("12 dB/oct high-pass Low Cut filter (20 Hz = Off)");
    lowKnob.bindParameter(state, params::eqLowDb, "Low", true, dbFmt);
    lowKnob.setTooltip("Low shelf gain at 120 Hz");
    midFreqKnob.bindParameter(state, params::eqMidFreq, "Mid Hz", false, hzFmt);
    midFreqKnob.setTooltip("Mid peaking band center frequency");
    midGainKnob.bindParameter(state, params::eqMidDb, "Mid", true, dbFmt);
    midGainKnob.setTooltip("Mid peaking band gain");
    highKnob.bindParameter(state, params::eqHighDb, "High", true, dbFmt);
    highKnob.setTooltip("High shelf gain at 6 kHz");
    highCutKnob.bindParameter(state, params::eqHighCutHz, "High Cut", false, hiCutFmt);
    highCutKnob.setAccentColour(theme::isDark ? juce::Colour(0xff4fc3f7) : juce::Colour(0xff0e7490));
    highCutKnob.setTooltip("12 dB/oct low-pass High Cut filter (20 kHz = Off)");

    addAndMakeVisible(lowCutKnob);
    addAndMakeVisible(lowKnob);
    addAndMakeVisible(midFreqKnob);
    addAndMakeVisible(midGainKnob);
    addAndMakeVisible(highKnob);
    addAndMakeVisible(highCutKnob);

    if (auto* ep = state.getRawParameterValue(params::eqEnabled))
        bypassBtn.setToggleState(ep->load() >= 0.5f, juce::dontSendNotification);

    playEngine.setEqAnalyzerObserving(true);
    startTimerHz(30);
}

PlayEqPopover::~PlayEqPopover()
{
    stopTimer();
    playEngine.setEqAnalyzerObserving(false);
}

void PlayEqPopover::timerCallback()
{
    playEngine.updateEqSpectrum();
    if (auto* ep = state.getRawParameterValue(params::eqEnabled))
    {
        const bool on = ep->load() >= 0.5f;
        if (bypassBtn.getToggleState() != on)
            bypassBtn.setToggleState(on, juce::dontSendNotification);
    }
    repaint();
}

PlayEq::Params PlayEqPopover::currentParams() const
{
    auto get = [this](const char* id, float fb)
    {
        auto* p = state.getRawParameterValue(id);
        return p != nullptr ? p->load() : fb;
    };
    return {
        get(params::eqEnabled, 0.0f) >= 0.5f,
        get(params::eqLowCutHz, 20.0f),
        get(params::eqLowDb, 0.0f),
        get(params::eqMidFreq, 1200.0f),
        get(params::eqMidDb, 0.0f),
        get(params::eqHighDb, 0.0f),
        get(params::eqHighCutHz, 20000.0f)
    };
}

void PlayEqPopover::setRaw(const char* id, float value)
{
    if (auto* p = state.getParameter(id))
        p->setValueNotifyingHost(p->getNormalisableRange().convertTo0to1(value));
}

juce::Rectangle<float> PlayEqPopover::graphArea() const
{
    return juce::Rectangle<float>(16.0f, 44.0f, (float) getWidth() - 32.0f, 146.0f);
}

float PlayEqPopover::freqToX(float hz, const juce::Rectangle<float>& r) const
{
    const float t = std::log(juce::jlimit(20.0f, 20000.0f, hz) / 20.0f) / std::log(1000.0f);
    return r.getX() + t * r.getWidth();
}

float PlayEqPopover::xToFreq(float x, const juce::Rectangle<float>& r) const
{
    const float t = juce::jlimit(0.0f, 1.0f, (x - r.getX()) / juce::jmax(1.0f, r.getWidth()));
    return 20.0f * std::pow(1000.0f, t);
}

float PlayEqPopover::dbToY(float db, const juce::Rectangle<float>& r) const
{
    const float t = 0.5f - juce::jlimit(-15.0f, 15.0f, db) / 30.0f;
    return r.getY() + t * r.getHeight();
}

float PlayEqPopover::yToDb(float y, const juce::Rectangle<float>& r) const
{
    const float t = (y - r.getY()) / juce::jmax(1.0f, r.getHeight());
    return juce::jlimit(-12.0f, 12.0f, (0.5f - t) * 30.0f);
}

void PlayEqPopover::paint(juce::Graphics& g)
{
    g.setFont(fonts::font(10.5f, fonts::Weight::semiBold).withExtraKerningFactor(0.10f));
    g.setColour(theme::muted);
    g.drawText("MASTER EQ", 16, 10, 180, 24, juce::Justification::centredLeft);

    const auto r = graphArea();
    g.setColour(theme::table);
    g.fillRoundedRectangle(r, 8.0f);
    g.setColour(theme::line);
    g.drawRoundedRectangle(r.reduced(0.5f), 8.0f, 1.0f);

    g.saveState();
    juce::Path clip;
    clip.addRoundedRectangle(r.reduced(1.0f), 7.0f);
    g.reduceClipRegion(clip);

    // Subtle frequency & 0 dB grid
    const struct GridFreq { float hz; const char* lbl; } gridFreqs[] = {
        { 50.0f, "50" }, { 100.0f, "100" }, { 200.0f, "200" }, { 500.0f, "500" },
        { 1000.0f, "1k" }, { 2000.0f, "2k" }, { 5000.0f, "5k" }, { 10000.0f, "10k" }
    };
    g.setFont(fonts::font(9.0f, fonts::Weight::medium));
    for (const auto& gf : gridFreqs)
    {
        const float x = freqToX(gf.hz, r);
        g.setColour(theme::line.withAlpha(0.45f));
        g.drawVerticalLine(juce::roundToInt(x), r.getY() + 2.0f, r.getBottom() - 2.0f);
        g.setColour(theme::muted.withAlpha(0.65f));
        g.drawText(gf.lbl, juce::roundToInt(x) - 16, juce::roundToInt(r.getBottom()) - 14, 32, 12,
                   juce::Justification::centred, false);
    }
    g.setColour(theme::line.withAlpha(0.75f));
    g.drawHorizontalLine(juce::roundToInt(dbToY(0.0f, r)), r.getX() + 2.0f, r.getRight() - 2.0f);

    // Live FFT spectrum analyzer (PRE / POST) with smooth quadratic midpoint curve
    std::array<float, PlayEq::spectrumBinCount> bins {};
    playEngine.readEqSpectrum(bins, postMode);

    std::array<juce::Point<float>, PlayEq::spectrumBinCount> pts {};
    for (size_t i = 0; i < bins.size(); ++i)
    {
        const float normX = (float) i / (float) (bins.size() - 1);
        pts[i] = {
            r.getX() + normX * r.getWidth(),
            r.getBottom() - juce::jlimit(0.0f, 1.0f, bins[i]) * (r.getHeight() - 8.0f)
        };
    }

    juce::Path specFill;
    juce::Path specLine;
    specFill.startNewSubPath(pts[0].x, r.getBottom());
    specFill.lineTo(pts[0]);
    specLine.startNewSubPath(pts[0]);
    for (size_t i = 1; i + 1 < pts.size(); ++i)
    {
        const auto mid = (pts[i] + pts[i + 1]) * 0.5f;
        specFill.quadraticTo(pts[i], mid);
        specLine.quadraticTo(pts[i], mid);
    }
    specFill.lineTo(pts.back());
    specLine.lineTo(pts.back());
    specFill.lineTo(r.getRight(), r.getBottom());
    specFill.closeSubPath();

    const auto cyan = theme::isDark ? juce::Colour(0xff4fc3f7) : juce::Colour(0xff0e7490);
    const auto amber = theme::isDark ? juce::Colour(0xffffb74d) : juce::Colour(0xffb45309);
    const auto specCol = postMode ? cyan : amber;
    juce::ColourGradient specGrad(specCol.withAlpha(0.30f), r.getX(), r.getY(),
                                  specCol.withAlpha(0.02f), r.getX(), r.getBottom(), false);
    g.setGradientFill(specGrad);
    g.fillPath(specFill);
    g.setColour(specCol.withAlpha(0.76f));
    g.strokePath(specLine, juce::PathStrokeType(1.25f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

    // EQ magnitude response curve (high-density smooth quadratic path)
    const auto p = currentParams();
    juce::Path curve;
    juce::Path fill;
    constexpr int steps = 192;
    const float zeroY = dbToY(0.0f, r);
    std::array<juce::Point<float>, steps + 1> eqPts {};
    for (int i = 0; i <= steps; ++i)
    {
        const float x = r.getX() + r.getWidth() * (float) i / (float) steps;
        const float hz = xToFreq(x, r);
        const float db = PlayEq::magnitudeDbAt(hz, 44100.0f, p);
        eqPts[(size_t) i] = { x, dbToY(db, r) };
    }
    curve.startNewSubPath(eqPts[0]);
    fill.startNewSubPath(eqPts[0].x, zeroY);
    fill.lineTo(eqPts[0]);
    for (size_t i = 1; i + 1 < eqPts.size(); ++i)
    {
        const auto mid = (eqPts[i] + eqPts[i + 1]) * 0.5f;
        curve.quadraticTo(eqPts[i], mid);
        fill.quadraticTo(eqPts[i], mid);
    }
    curve.lineTo(eqPts.back());
    fill.lineTo(eqPts.back());
    fill.lineTo(r.getRight(), zeroY);
    fill.closeSubPath();

    const auto col = p.enabled ? theme::accent : theme::muted;
    g.setColour(col.withAlpha(0.14f));
    g.fillPath(fill);
    g.setColour(col);
    g.strokePath(curve, juce::PathStrokeType(2.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

    // Draggable band nodes: 0=Low Cut (cyan), 1=Low, 2=Mid, 3=High, 4=High Cut (cyan)
    auto nodeY = [&](float hz)
    {
        return juce::jlimit(r.getY() + 10.0f, r.getBottom() - 10.0f, dbToY(PlayEq::magnitudeDbAt(hz, 44100.0f, p), r));
    };
    const std::array<juce::Point<float>, 5> nodes {
        juce::Point<float>(freqToX(p.lowCutHz, r), nodeY(p.lowCutHz)),
        juce::Point<float>(freqToX(120.0f, r), dbToY(p.lowDb, r)),
        juce::Point<float>(freqToX(p.midFreq, r), dbToY(p.midDb, r)),
        juce::Point<float>(freqToX(6000.0f, r), dbToY(p.highDb, r)),
        juce::Point<float>(freqToX(p.highCutHz, r), nodeY(p.highCutHz))
    };
    for (size_t i = 0; i < nodes.size(); ++i)
    {
        const bool isCut = (i == 0 || i == 4);
        const bool cutActive = (i == 0 && p.lowCutHz > 20.5f) || (i == 4 && p.highCutHz < 19800.0f);
        const auto nodeCol = isCut
            ? (p.enabled && cutActive ? cyan : theme::muted.withAlpha(0.75f))
            : col;
        const bool active = ((int) i == dragHandle);
        const float rad = isCut ? 5.2f : 6.0f;
        g.setColour(theme::panel);
        g.fillEllipse(nodes[i].x - rad, nodes[i].y - rad, rad * 2.0f, rad * 2.0f);
        g.setColour(active ? theme::text : nodeCol);
        g.drawEllipse(nodes[i].x - rad, nodes[i].y - rad, rad * 2.0f, rad * 2.0f, 1.9f);
    }

    g.restoreState();
}

void PlayEqPopover::resized()
{
    resetBtn.setBounds(getWidth() - 70, 10, 54, 24);
    bypassBtn.setBounds(resetBtn.getX() - 52, 10, 46, 24);
    prePostBtn.setBounds(bypassBtn.getX() - 56, 10, 50, 24);

    auto knobs = getLocalBounds().withTrimmedTop(198).reduced(12, 6);
    const int kw = knobs.getWidth() / 6;
    lowCutKnob.setBounds(knobs.removeFromLeft(kw));
    lowKnob.setBounds(knobs.removeFromLeft(kw));
    midFreqKnob.setBounds(knobs.removeFromLeft(kw));
    midGainKnob.setBounds(knobs.removeFromLeft(kw));
    highKnob.setBounds(knobs.removeFromLeft(kw));
    highCutKnob.setBounds(knobs);
}

void PlayEqPopover::mouseDown(const juce::MouseEvent& e)
{
    const auto r = graphArea();
    if (! r.contains(e.position)) return;
    const auto p = currentParams();
    auto nodeY = [&](float hz)
    {
        return juce::jlimit(r.getY() + 10.0f, r.getBottom() - 10.0f, dbToY(PlayEq::magnitudeDbAt(hz, 44100.0f, p), r));
    };
    const std::array<juce::Point<float>, 5> nodes {
        juce::Point<float>(freqToX(p.lowCutHz, r), nodeY(p.lowCutHz)),
        juce::Point<float>(freqToX(120.0f, r), dbToY(p.lowDb, r)),
        juce::Point<float>(freqToX(p.midFreq, r), dbToY(p.midDb, r)),
        juce::Point<float>(freqToX(6000.0f, r), dbToY(p.highDb, r)),
        juce::Point<float>(freqToX(p.highCutHz, r), nodeY(p.highCutHz))
    };
    float best = 24.0f;
    dragHandle = -1;
    for (int i = 0; i < 5; ++i)
    {
        const float d = nodes[(size_t) i].getDistanceFrom(e.position);
        if (d < best) { best = d; dragHandle = i; }
    }
    if (dragHandle >= 0 && ! p.enabled) setRaw(params::eqEnabled, 1.0f);
}

void PlayEqPopover::mouseDrag(const juce::MouseEvent& e)
{
    if (dragHandle < 0) return;
    const auto r = graphArea();
    const float db = yToDb(e.position.y, r);
    const float hz = xToFreq(e.position.x, r);
    if (dragHandle == 0) setRaw(params::eqLowCutHz, juce::jlimit(20.0f, 500.0f, hz));
    else if (dragHandle == 1) setRaw(params::eqLowDb, db);
    else if (dragHandle == 2)
    {
        setRaw(params::eqMidFreq, juce::jlimit(200.0f, 6000.0f, hz));
        setRaw(params::eqMidDb, db);
    }
    else if (dragHandle == 3) setRaw(params::eqHighDb, db);
    else if (dragHandle == 4) setRaw(params::eqHighCutHz, juce::jlimit(1500.0f, 20000.0f, hz));
    repaint();
}

void PlayEqPopover::mouseUp(const juce::MouseEvent&)
{
    dragHandle = -1;
    repaint();
}

void PlayEqPopover::mouseDoubleClick(const juce::MouseEvent& e)
{
    const auto r = graphArea();
    if (! r.contains(e.position)) return;
    const auto p = currentParams();
    auto nodeY = [&](float hz)
    {
        return juce::jlimit(r.getY() + 10.0f, r.getBottom() - 10.0f, dbToY(PlayEq::magnitudeDbAt(hz, 44100.0f, p), r));
    };
    const std::array<juce::Point<float>, 5> nodes {
        juce::Point<float>(freqToX(p.lowCutHz, r), nodeY(p.lowCutHz)),
        juce::Point<float>(freqToX(120.0f, r), dbToY(p.lowDb, r)),
        juce::Point<float>(freqToX(p.midFreq, r), dbToY(p.midDb, r)),
        juce::Point<float>(freqToX(6000.0f, r), dbToY(p.highDb, r)),
        juce::Point<float>(freqToX(p.highCutHz, r), nodeY(p.highCutHz))
    };
    for (int i = 0; i < 5; ++i)
    {
        if (nodes[(size_t) i].getDistanceFrom(e.position) < 20.0f)
        {
            if (i == 0) setRaw(params::eqLowCutHz, 20.0f);
            else if (i == 1) setRaw(params::eqLowDb, 0.0f);
            else if (i == 2) setRaw(params::eqMidDb, 0.0f);
            else if (i == 3) setRaw(params::eqHighDb, 0.0f);
            else setRaw(params::eqHighCutHz, 20000.0f);
            repaint();
            return;
        }
    }
}

} // namespace sonicator::play
