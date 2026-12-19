#include "PlayEqPopover.h"
#include "play/state/PlayParameters.h"
#include "ui/shell/AppFonts.h"
#include "ui/shell/StudioControls.h"
#include "ui/shell/Theme.h"
#include <cmath>

namespace sonicator::play {

PlayEqPopover::PlayEqPopover(juce::AudioProcessorValueTreeState& apvts) : state(apvts)
{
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
        setRaw(params::eqLowDb, 0.0f);
        setRaw(params::eqMidFreq, 1200.0f);
        setRaw(params::eqMidDb, 0.0f);
        setRaw(params::eqHighDb, 0.0f);
        repaint();
    };
    addAndMakeVisible(resetBtn);

    auto dbFmt = [](float v) { return (v > 0.05f ? "+" : "") + juce::String(v, 1) + " dB"; };
    auto hzFmt = [](float v) { return v >= 1000.0f ? juce::String(v / 1000.0f, 2) + " kHz" : juce::String(juce::roundToInt(v)) + " Hz"; };

    lowKnob.bindParameter(state, params::eqLowDb, "Low", true, dbFmt);
    midFreqKnob.bindParameter(state, params::eqMidFreq, "Mid Hz", false, hzFmt);
    midGainKnob.bindParameter(state, params::eqMidDb, "Mid", true, dbFmt);
    highKnob.bindParameter(state, params::eqHighDb, "High", true, dbFmt);

    addAndMakeVisible(lowKnob);
    addAndMakeVisible(midFreqKnob);
    addAndMakeVisible(midGainKnob);
    addAndMakeVisible(highKnob);

    if (auto* ep = state.getRawParameterValue(params::eqEnabled))
        bypassBtn.setToggleState(ep->load() >= 0.5f, juce::dontSendNotification);

    startTimerHz(15);
}

PlayEqPopover::~PlayEqPopover()
{
    stopTimer();
}

void PlayEqPopover::timerCallback()
{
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
        get(params::eqLowDb, 0.0f),
        get(params::eqMidFreq, 1200.0f),
        get(params::eqMidDb, 0.0f),
        get(params::eqHighDb, 0.0f)
    };
}

void PlayEqPopover::setRaw(const char* id, float value)
{
    if (auto* p = state.getParameter(id))
        p->setValueNotifyingHost(p->getNormalisableRange().convertTo0to1(value));
}

juce::Rectangle<float> PlayEqPopover::graphArea() const
{
    return juce::Rectangle<float>(16.0f, 44.0f, (float) getWidth() - 32.0f, 128.0f);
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
    g.drawText("3-BAND MASTER EQ", 16, 10, 180, 24, juce::Justification::centredLeft);

    const auto r = graphArea();
    g.setColour(theme::table);
    g.fillRoundedRectangle(r, 8.0f);
    g.setColour(theme::line);
    g.drawRoundedRectangle(r.reduced(0.5f), 8.0f, 1.0f);

    // Subtle frequency & 0 dB grid
    g.setColour(theme::line.withAlpha(0.5f));
    for (float f : { 100.0f, 500.0f, 1000.0f, 5000.0f, 10000.0f })
        g.drawVerticalLine(juce::roundToInt(freqToX(f, r)), r.getY() + 2.0f, r.getBottom() - 2.0f);
    g.drawHorizontalLine(juce::roundToInt(dbToY(0.0f, r)), r.getX() + 2.0f, r.getRight() - 2.0f);

    const auto p = currentParams();
    juce::Path curve;
    juce::Path fill;
    const int steps = 96;
    for (int i = 0; i <= steps; ++i)
    {
        const float x = r.getX() + r.getWidth() * (float) i / (float) steps;
        const float hz = xToFreq(x, r);
        const float db = PlayEq::magnitudeDbAt(hz, 44100.0f, p);
        const float y = dbToY(db, r);
        if (i == 0) { curve.startNewSubPath(x, y); fill.startNewSubPath(x, dbToY(0.0f, r)); fill.lineTo(x, y); }
        else { curve.lineTo(x, y); fill.lineTo(x, y); }
    }
    fill.lineTo(r.getRight(), dbToY(0.0f, r));
    fill.closeSubPath();

    const auto col = p.enabled ? theme::accent : theme::muted;
    g.setColour(col.withAlpha(0.14f));
    g.fillPath(fill);
    g.setColour(col);
    g.strokePath(curve, juce::PathStrokeType(2.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

    // Draggable band nodes
    const std::array<juce::Point<float>, 3> nodes {
        juce::Point<float>(freqToX(120.0f, r), dbToY(p.lowDb, r)),
        juce::Point<float>(freqToX(p.midFreq, r), dbToY(p.midDb, r)),
        juce::Point<float>(freqToX(6000.0f, r), dbToY(p.highDb, r))
    };
    for (size_t i = 0; i < nodes.size(); ++i)
    {
        const bool active = ((int) i == dragHandle);
        g.setColour(theme::panel);
        g.fillEllipse(nodes[i].x - 6.0f, nodes[i].y - 6.0f, 12.0f, 12.0f);
        g.setColour(active ? theme::text : col);
        g.drawEllipse(nodes[i].x - 6.0f, nodes[i].y - 6.0f, 12.0f, 12.0f, 2.0f);
    }
}

void PlayEqPopover::resized()
{
    bypassBtn.setBounds(getWidth() - 128, 10, 50, 24);
    resetBtn.setBounds(getWidth() - 72, 10, 56, 24);

    auto knobs = getLocalBounds().withTrimmedTop(182).reduced(14, 6);
    const int kw = knobs.getWidth() / 4;
    lowKnob.setBounds(knobs.removeFromLeft(kw));
    midFreqKnob.setBounds(knobs.removeFromLeft(kw));
    midGainKnob.setBounds(knobs.removeFromLeft(kw));
    highKnob.setBounds(knobs);
}

void PlayEqPopover::mouseDown(const juce::MouseEvent& e)
{
    const auto r = graphArea();
    if (! r.contains(e.position)) return;
    const auto p = currentParams();
    const std::array<juce::Point<float>, 3> nodes {
        juce::Point<float>(freqToX(120.0f, r), dbToY(p.lowDb, r)),
        juce::Point<float>(freqToX(p.midFreq, r), dbToY(p.midDb, r)),
        juce::Point<float>(freqToX(6000.0f, r), dbToY(p.highDb, r))
    };
    float best = 24.0f;
    dragHandle = -1;
    for (int i = 0; i < 3; ++i)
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
    if (dragHandle == 0) setRaw(params::eqLowDb, db);
    else if (dragHandle == 1)
    {
        setRaw(params::eqMidFreq, juce::jlimit(200.0f, 6000.0f, xToFreq(e.position.x, r)));
        setRaw(params::eqMidDb, db);
    }
    else if (dragHandle == 2) setRaw(params::eqHighDb, db);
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
    const std::array<juce::Point<float>, 3> nodes {
        juce::Point<float>(freqToX(120.0f, r), dbToY(p.lowDb, r)),
        juce::Point<float>(freqToX(p.midFreq, r), dbToY(p.midDb, r)),
        juce::Point<float>(freqToX(6000.0f, r), dbToY(p.highDb, r))
    };
    for (int i = 0; i < 3; ++i)
    {
        if (nodes[(size_t) i].getDistanceFrom(e.position) < 20.0f)
        {
            if (i == 0) setRaw(params::eqLowDb, 0.0f);
            else if (i == 1) setRaw(params::eqMidDb, 0.0f);
            else setRaw(params::eqHighDb, 0.0f);
            repaint();
            return;
        }
    }
}

} // namespace sonicator::play
