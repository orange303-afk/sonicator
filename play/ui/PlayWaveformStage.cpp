#include "PlayWaveformStage.h"
#include "play/state/PlayParameters.h"
#include "core/smart/KeyNames.h"
#include "ui/shell/AppFonts.h"
#include "ui/shell/DesignTokens.h"
#include "ui/shell/StudioControls.h"
#include "ui/shell/Theme.h"
#include <cmath>

namespace sonicator::play {
namespace {
constexpr int kHeaderH = 44;
constexpr float kWavePadX = 14.0f;
constexpr float kWavePadBottom = 14.0f;
} // namespace

PlayWaveformStage::PlayWaveformStage()
{
    prevBtn.setButtonText(juce::String::charToString(0x2039)); // ‹
    nextBtn.setButtonText(juce::String::charToString(0x203a)); // ›
    for (auto* b : { &prevBtn, &nextBtn })
    {
        b->getProperties().set(studio::properties::chip, 2);
        studio::setCompactChip(*b, true);
        addAndMakeVisible(*b);
    }
    prevBtn.onClick = [this] { if (onPrevSample != nullptr) onPrevSample(); };
    nextBtn.onClick = [this] { if (onNextSample != nullptr) onNextSample(); };

    for (auto* b : { &rootBtn, &filterBtn, &loopDirBtn, &eqBtn })
    {
        b->getProperties().set(studio::properties::chip, 2);
        addAndMakeVisible(*b);
    }
    rootBtn.onClick = [this] { if (onRootChipClicked != nullptr) onRootChipClicked(rootBtn.getScreenBounds()); };
    filterBtn.onClick = [this] { if (onFilterChipClicked != nullptr) onFilterChipClicked(filterBtn.getScreenBounds()); };
    loopDirBtn.onClick = [this] { if (onLoopDirChipClicked != nullptr) onLoopDirChipClicked(loopDirBtn.getScreenBounds()); };
    eqBtn.onClick = [this] { if (onEqChipClicked != nullptr) onEqChipClicked(eqBtn.getScreenBounds()); };
}

void PlayWaveformStage::bindParams(juce::AudioProcessorValueTreeState* apvts)
{
    state = apvts;
    repaint();
}

void PlayWaveformStage::setAsset(std::shared_ptr<const LoadedPlayAsset> next)
{
    asset = std::move(next);
    repaint();
}

void PlayWaveformStage::setMode(PlayMode m)
{
    mode = m;
    loopDirBtn.setVisible(mode == PlayMode::Loop);
    rootBtn.setVisible(mode != PlayMode::Slice);
    resized();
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
    const bool changed = telemetry.activeVoices != tel.activeVoices
        || telemetry.playheadCount != tel.playheadCount
        || telemetry.activeSliceMask != tel.activeSliceMask;
    telemetry = tel;
    if (changed || tel.activeVoices > 0)
        repaint();
}

void PlayWaveformStage::setStatusChips(const juce::String& rootText, const juce::String& filterText,
                                       bool filterActive, bool eqActive, const juce::String& loopDir)
{
    rootChipText = rootText;
    filterChipText = filterText;
    filterChipOn = filterActive;
    eqChipOn = eqActive;
    if (loopDir.isNotEmpty()) loopDirText = loopDir;

    rootBtn.setButtonText(rootChipText);
    filterBtn.setButtonText(filterChipText);
    filterBtn.setToggleState(filterChipOn, juce::dontSendNotification);
    loopDirBtn.setButtonText(loopDirText);
    eqBtn.setToggleState(eqChipOn, juce::dontSendNotification);
    repaint();
}

juce::Rectangle<float> PlayWaveformStage::waveRect() const
{
    return juce::Rectangle<float>(kWavePadX, (float) kHeaderH + 4.0f,
                                  juce::jmax(40.0f, (float) getWidth() - kWavePadX * 2.0f),
                                  juce::jmax(60.0f, (float) getHeight() - (float) kHeaderH - 4.0f - kWavePadBottom));
}

juce::Rectangle<float> PlayWaveformStage::activeEnvelopeRect() const
{
    const auto r = waveRect().withTrimmedTop(22.0f).withTrimmedBottom(12.0f);
    if (mode == PlayMode::Slice && asset != nullptr && asset->primaryAudio != nullptr
        && ! slices.empty() && selectedSlice >= 0 && selectedSlice < (int) slices.size())
    {
        const double total = std::max(1.0, (double) asset->primaryAudio->frames);
        const auto& sl = slices[(size_t) selectedSlice];
        const float x0 = r.getX() + r.getWidth() * (float) ((double) sl.startFrame / total);
        const float x1 = r.getX() + r.getWidth() * (float) ((double) sl.endFrame / total);
        return juce::Rectangle<float>(x0 + 6.0f, r.getY(), juce::jmax(18.0f, x1 - x0 - 12.0f), r.getHeight());
    }
    return r.reduced(10.0f, 0.0f);
}

EnvelopeCurve& PlayWaveformStage::editableCurve()
{
    if (mode == PlayMode::Slice && ! slices.empty() && selectedSlice >= 0 && selectedSlice < (int) slices.size())
        return slices[(size_t) selectedSlice].envelope;
    return singleEnv;
}

const EnvelopeCurve& PlayWaveformStage::editableCurve() const
{
    if (mode == PlayMode::Slice && ! slices.empty() && selectedSlice >= 0 && selectedSlice < (int) slices.size())
        return slices[(size_t) selectedSlice].envelope;
    return singleEnv;
}

void PlayWaveformStage::resized()
{
    const int cy = (kHeaderH - 26) / 2;
    prevBtn.setBounds(12, cy, 26, 26);
    nextBtn.setBounds(42, cy, 26, 26);

    int rx = getWidth() - 12;
    eqBtn.setBounds(rx - 44, cy, 44, 26);
    rx -= 50;
    filterBtn.setBounds(rx - 86, cy, 86, 26);
    rx -= 92;
    if (loopDirBtn.isVisible())
    {
        loopDirBtn.setBounds(rx - 82, cy, 82, 26);
        rx -= 88;
    }
    if (rootBtn.isVisible())
    {
        rootBtn.setBounds(rx - 86, cy, 86, 26);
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

    // Title & format pill
    int rightLimit = rootBtn.isVisible() ? rootBtn.getX() - 12
                   : (loopDirBtn.isVisible() ? loopDirBtn.getX() - 12 : filterBtn.getX() - 12);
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

    // Subtle quarter-beat vertical guides + center zero line
    g.setColour(theme::line.withAlpha(0.32f));
    for (int i = 1; i < 4; ++i)
        g.drawVerticalLine(juce::roundToInt(r.getX() + r.getWidth() * (float) i * 0.25f), r.getY(), r.getBottom());
    g.setColour(theme::line.withAlpha(0.55f));
    g.drawHorizontalLine(juce::roundToInt(r.getCentreY()), r.getX(), r.getRight());

    const auto cyan = theme::isDark ? juce::Colour(0xff4fc3f7) : juce::Colour(0xff0e7490);

    // Mode-specific regions drawn behind the waveform
    if (mode == PlayMode::Oneshot && state != nullptr)
    {
        const float startNorm = state->getRawParameterValue(params::startPos)->load();
        const float randNorm = state->getRawParameterValue(params::startRand)->load();
        const float sx = r.getX() + r.getWidth() * startNorm;
        if (startNorm > 0.002f)
        {
            g.setColour(theme::background.withAlpha(0.62f));
            g.fillRect(r.getX(), r.getY(), sx - r.getX(), r.getHeight());
        }
        if (randNorm > 0.005f)
        {
            const float rw = (r.getRight() - sx) * randNorm * 0.5f;
            g.setColour(cyan.withAlpha(0.11f));
            g.fillRect(sx, r.getY(), rw, r.getHeight());
            g.setColour(cyan.withAlpha(0.45f));
            g.drawLine(sx + rw, r.getY(), sx + rw, r.getBottom(), 1.0f);
        }
    }
    else if (mode == PlayMode::Loop && state != nullptr)
    {
        const float ls = state->getRawParameterValue(params::loopStart)->load();
        const float le = juce::jmax(ls + 0.02f, state->getRawParameterValue(params::loopEnd)->load());
        const float xf = state->getRawParameterValue(params::loopCrossfade)->load();
        const float x0 = r.getX() + r.getWidth() * ls;
        const float x1 = r.getX() + r.getWidth() * le;
        // Dim outside loop
        g.setColour(theme::background.withAlpha(0.55f));
        if (x0 > r.getX()) g.fillRect(r.getX(), r.getY(), x0 - r.getX(), r.getHeight());
        if (x1 < r.getRight()) g.fillRect(x1, r.getY(), r.getRight() - x1, r.getHeight());
        // FL-style crossfade wedge near loopEnd
        const float xfw = (x1 - x0) * juce::jlimit(0.0f, 0.5f, xf);
        if (xfw > 2.0f)
        {
            juce::Path wedge;
            wedge.startNewSubPath(x1 - xfw, r.getBottom());
            wedge.lineTo(x1, r.getY());
            wedge.lineTo(x1, r.getBottom());
            wedge.closeSubPath();
            g.setColour(cyan.withAlpha(0.16f));
            g.fillPath(wedge);
            g.setColour(cyan.withAlpha(0.7f));
            g.drawLine(x1 - xfw, r.getBottom(), x1, r.getY(), 1.5f);
        }
    }
    else if (mode == PlayMode::Slice && asset->primaryAudio != nullptr && ! slices.empty())
    {
        const double total = std::max(1.0, (double) asset->primaryAudio->frames);
        const int startNote = state != nullptr ? (int) std::lround(state->getRawParameterValue(params::sliceStartNote)->load()) : 36;
        for (size_t i = 0; i < slices.size(); ++i)
        {
            const float x0 = r.getX() + r.getWidth() * (float) ((double) slices[i].startFrame / total);
            const float x1 = r.getX() + r.getWidth() * (float) ((double) slices[i].endFrame / total);
            const bool isSel = ((int) i == selectedSlice);
            const bool isPlaying = (i < 64) && ((telemetry.activeSliceMask & (1ULL << i)) != 0);
            if (isPlaying)
            {
                g.setColour(cyan.withAlpha(0.18f));
                g.fillRect(x0, r.getY(), x1 - x0, r.getHeight());
            }
            else if (isSel)
            {
                g.setColour(theme::accent.withAlpha(0.09f));
                g.fillRect(x0, r.getY(), x1 - x0, r.getHeight());
            }
            g.setColour(isSel ? theme::accent.withAlpha(0.75f) : theme::line.brighter(0.25f));
            g.drawLine(x0, r.getY(), x0, r.getBottom(), isSel ? 1.5f : 1.0f);
            if (x1 - x0 > 26.0f)
            {
                g.setFont(fonts::font(9.5f, fonts::Weight::semiBold));
                g.setColour(isSel ? theme::accent : theme::muted);
                g.drawText(midiNoteName(startNote + (int) i),
                           juce::Rectangle<float>(x0 + 4.0f, r.getY() + 4.0f, 34.0f, 14.0f),
                           juce::Justification::centredLeft, false);
            }
        }
    }

    paintWaveform(g, r.reduced(0.0f, 14.0f));

    // Loop / Start flags on top of waveform
    if (mode == PlayMode::Oneshot && state != nullptr)
    {
        const float sx = r.getX() + r.getWidth() * state->getRawParameterValue(params::startPos)->load();
        g.setColour(theme::accent);
        g.drawLine(sx, r.getY(), sx, r.getBottom(), 2.0f);
        g.fillRoundedRectangle(sx - 1.0f, r.getY() + 2.0f, 14.0f, 13.0f, 3.0f);
        g.setColour(theme::table);
        g.setFont(fonts::font(9.0f, fonts::Weight::bold));
        g.drawText("S", juce::Rectangle<float>(sx - 1.0f, r.getY() + 2.0f, 14.0f, 13.0f), juce::Justification::centred);
    }
    else if (mode == PlayMode::Loop && state != nullptr)
    {
        const float ls = state->getRawParameterValue(params::loopStart)->load();
        const float le = juce::jmax(ls + 0.02f, state->getRawParameterValue(params::loopEnd)->load());
        const float x0 = r.getX() + r.getWidth() * ls;
        const float x1 = r.getX() + r.getWidth() * le;
        g.setColour(cyan);
        g.drawLine(x0, r.getY(), x0, r.getBottom(), 2.0f);
        g.drawLine(x1, r.getY(), x1, r.getBottom(), 2.0f);
        g.fillRoundedRectangle(x0 - 1.0f, r.getY() + 2.0f, 14.0f, 13.0f, 3.0f);
        g.fillRoundedRectangle(x1 - 13.0f, r.getY() + 2.0f, 14.0f, 13.0f, 3.0f);
        g.setColour(theme::table);
        g.setFont(fonts::font(9.0f, fonts::Weight::bold));
        g.drawText("L", juce::Rectangle<float>(x0 - 1.0f, r.getY() + 2.0f, 14.0f, 13.0f), juce::Justification::centred);
        g.drawText("E", juce::Rectangle<float>(x1 - 13.0f, r.getY() + 2.0f, 14.0f, 13.0f), juce::Justification::centred);
    }

    // Live animated playheads
    if (telemetry.playheadCount > 0)
    {
        for (int i = 0; i < telemetry.playheadCount; ++i)
        {
            const float px = r.getX() + r.getWidth() * telemetry.playheads[(size_t) i];
            g.setColour(theme::text.withAlpha(0.85f));
            g.drawLine(px, r.getY(), px, r.getBottom(), 1.5f);
        }
    }

    // Envelope overlay (direct on-waveform editing!)
    if (mode == PlayMode::Instrument)
        paintInstrumentMacroEnv(g, r.withTrimmedTop(24.0f).withTrimmedBottom(12.0f).reduced(10.0f, 0.0f));
    else
        paintEnvelope(g, activeEnvelopeRect(), editableCurve(), true);

    g.restoreState();
}

void PlayWaveformStage::paintWaveform(juce::Graphics& g, const juce::Rectangle<float>& r)
{
    if (asset == nullptr || asset->primaryPeaks.maxPeaks.empty()) return;
    const auto& mins = asset->primaryPeaks.minPeaks;
    const auto& maxs = asset->primaryPeaks.maxPeaks;
    const size_t n = mins.size();
    const float cy = r.getCentreY();
    const float halfH = r.getHeight() * 0.46f;

    juce::Path silhouette;
    silhouette.startNewSubPath(r.getX(), cy - maxs[0] * halfH);
    for (size_t i = 1; i < n; ++i)
    {
        const float x = r.getX() + r.getWidth() * (float) i / (float) (n - 1);
        silhouette.lineTo(x, cy - maxs[i] * halfH);
    }
    for (int i = (int) n - 1; i >= 0; --i)
    {
        const float x = r.getX() + r.getWidth() * (float) i / (float) (n - 1);
        silhouette.lineTo(x, cy - mins[(size_t) i] * halfH);
    }
    silhouette.closeSubPath();

    const auto waveFill = theme::isDark ? juce::Colour(0xffc9ced6).withAlpha(0.32f)
                                        : juce::Colour(0xff2d3138).withAlpha(0.28f);
    const auto waveEdge = theme::isDark ? juce::Colour(0xffe2e6ec).withAlpha(0.62f)
                                        : juce::Colour(0xff1d2026).withAlpha(0.55f);
    g.setColour(waveFill);
    g.fillPath(silhouette);
    g.setColour(waveEdge);
    g.strokePath(silhouette, juce::PathStrokeType(0.9f));
}

void PlayWaveformStage::paintEnvelope(juce::Graphics& g, const juce::Rectangle<float>& r,
                                      const EnvelopeCurve& env, bool editable)
{
    if (env.count < 2 || r.getWidth() < 8.0f) return;
    juce::Path line;
    juce::Path fill;
    const int samples = 64;
    for (int i = 0; i <= samples; ++i)
    {
        const float t = (float) i / (float) samples;
        const float x = r.getX() + r.getWidth() * t;
        const float y = r.getBottom() - r.getHeight() * env.evaluate(t);
        if (i == 0)
        {
            line.startNewSubPath(x, y);
            fill.startNewSubPath(x, r.getBottom());
            fill.lineTo(x, y);
        }
        else
        {
            line.lineTo(x, y);
            fill.lineTo(x, y);
        }
    }
    fill.lineTo(r.getRight(), r.getBottom());
    fill.closeSubPath();

    g.setColour(theme::accent.withAlpha(0.11f));
    g.fillPath(fill);
    g.setColour(theme::accent);
    g.strokePath(line, juce::PathStrokeType(2.2f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

    if (! editable) return;
    for (int i = 0; i < env.count; ++i)
    {
        const auto& n = env.nodes[(size_t) i];
        const float x = r.getX() + r.getWidth() * n.timeNorm;
        const float y = r.getBottom() - r.getHeight() * n.level;
        const bool isActive = (i == dragNodeIndex || i == hoveredNodeIndex);
        const float rad = isActive ? 6.5f : 5.0f;
        g.setColour(theme::table);
        g.fillEllipse(x - rad, y - rad, rad * 2.0f, rad * 2.0f);
        g.setColour(isActive ? theme::text : theme::accent);
        g.drawEllipse(x - rad, y - rad, rad * 2.0f, rad * 2.0f, 2.0f);
    }
}

void PlayWaveformStage::paintInstrumentMacroEnv(juce::Graphics& g, const juce::Rectangle<float>& r)
{
    if (state == nullptr || asset == nullptr) return;
    InstrumentArticulation art;
    for (const auto& z : asset->zones)
        if (z.sourceIndex == asset->selectedSourceIndex) { art = z.articulation; break; }

    const float atkOff = state->getRawParameterValue(params::instAttack)->load();
    const float decOff = state->getRawParameterValue(params::instDecay)->load();
    const float susOff = state->getRawParameterValue(params::instSustain)->load();
    const float relOff = state->getRawParameterValue(params::instRelease)->load();

    const float aSec = std::clamp(art.ampEnv.attackSec * std::pow(2.0f, atkOff * 4.0f) + std::max(0.0f, atkOff) * 0.25f, 0.001f, 3.0f);
    const float dSec = std::clamp(art.ampEnv.decaySec * std::pow(2.0f, decOff * 4.0f) + std::max(0.0f, decOff) * 0.4f, 0.01f, 3.0f);
    const float sLvl = std::clamp(art.ampEnv.sustainLevel + susOff * 0.9f, 0.0f, 1.0f);
    const float rSec = std::clamp(art.ampEnv.releaseSec * std::pow(2.0f, relOff * 4.0f) + std::max(0.0f, relOff) * 0.8f, 0.01f, 3.0f);
    const float total = std::max(0.4f, aSec + dSec + 0.5f + rSec);

    EnvelopeCurve c;
    c.count = 5;
    c.nodes[0] = { 0.0f, 0.0f, 0.0f };
    c.nodes[1] = { aSec / total, 1.0f, 0.0f };
    c.nodes[2] = { (aSec + dSec) / total, sLvl, 0.0f };
    c.nodes[3] = { (aSec + dSec + 0.5f) / total, sLvl, 0.0f };
    c.nodes[4] = { 1.0f, 0.0f, 0.0f };
    paintEnvelope(g, r, c, false);

    g.setFont(fonts::font(10.0f, fonts::Weight::semiBold));
    g.setColour(theme::muted);
    const auto cap = juce::String::fromUTF8("INSTRUMENT AMP ENV  \xc2\xb7  A ") + juce::String(aSec * 1000.0f, 0)
                   + "ms  D " + juce::String(dSec * 1000.0f, 0) + "ms  S "
                   + juce::String(juce::roundToInt(sLvl * 100.0f)) + "%  R "
                   + juce::String(rSec * 1000.0f, 0) + "ms";
    g.drawText(cap, r.getX(), r.getY() - 18.0f, r.getWidth(), 16.0f, juce::Justification::centredRight);
}

int PlayWaveformStage::findEnvNodeAt(juce::Point<float> p, const juce::Rectangle<float>& r,
                                     const EnvelopeCurve& env) const
{
    int best = -1;
    float bestDist = 14.0f;
    for (int i = 0; i < env.count; ++i)
    {
        const float x = r.getX() + r.getWidth() * env.nodes[(size_t) i].timeNorm;
        const float y = r.getBottom() - r.getHeight() * env.nodes[(size_t) i].level;
        const float d = p.getDistanceFrom({ x, y });
        if (d < bestDist) { bestDist = d; best = i; }
    }
    return best;
}

void PlayWaveformStage::mouseDown(const juce::MouseEvent& e)
{
    const auto r = waveRect();
    if (! r.contains(e.position) || asset == nullptr) return;

    // 1. Check envelope nodes first (direct on-waveform envelope editing).
    if (mode != PlayMode::Instrument)
    {
        const auto envR = activeEnvelopeRect();
        const int hitNode = findEnvNodeAt(e.position, envR, editableCurve());
        if (hitNode >= 0)
        {
            dragTarget = DragTarget::EnvNode;
            dragNodeIndex = hitNode;
            repaint();
            return;
        }
    }

    // 2. Mode-specific handles
    if (mode == PlayMode::Oneshot && state != nullptr)
    {
        const float sx = r.getX() + r.getWidth() * state->getRawParameterValue(params::startPos)->load();
        if (std::abs(e.position.x - sx) < 10.0f)
        {
            dragTarget = DragTarget::StartMarker;
            return;
        }
    }
    else if (mode == PlayMode::Loop && state != nullptr)
    {
        const float x0 = r.getX() + r.getWidth() * state->getRawParameterValue(params::loopStart)->load();
        const float x1 = r.getX() + r.getWidth() * state->getRawParameterValue(params::loopEnd)->load();
        if (std::abs(e.position.x - x0) < 10.0f) { dragTarget = DragTarget::LoopStart; return; }
        if (std::abs(e.position.x - x1) < 10.0f) { dragTarget = DragTarget::LoopEnd; return; }
    }
    else if (mode == PlayMode::Slice && asset->primaryAudio != nullptr && ! slices.empty())
    {
        const double total = std::max(1.0, (double) asset->primaryAudio->frames);
        const int64_t clickedFrame = (int64_t) (((double) (e.position.x - r.getX()) / (double) r.getWidth()) * total);
        for (size_t i = 0; i < slices.size(); ++i)
        {
            if (clickedFrame >= slices[i].startFrame && clickedFrame < slices[i].endFrame)
            {
                selectedSlice = (int) i;
                if (onSliceSelected != nullptr) onSliceSelected(selectedSlice);
                repaint();
                return;
            }
        }
    }

    // Clicking empty waveform auditions the sample.
    if (onAuditionNote != nullptr)
    {
        auditionHeld = true;
        onAuditionNote(true);
    }
}

void PlayWaveformStage::mouseDrag(const juce::MouseEvent& e)
{
    if (dragTarget == DragTarget::None) return;
    const auto r = waveRect();

    if (dragTarget == DragTarget::EnvNode && dragNodeIndex >= 0)
    {
        const auto envR = activeEnvelopeRect();
        auto& curve = editableCurve();
        if (dragNodeIndex >= curve.count) return;
        const float tRaw = (e.position.x - envR.getX()) / juce::jmax(1.0f, envR.getWidth());
        const float lRaw = 1.0f - (e.position.y - envR.getY()) / juce::jmax(1.0f, envR.getHeight());
        auto& n = curve.nodes[(size_t) dragNodeIndex];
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
        else if (onSingleEnvelopeChanged != nullptr)
            onSingleEnvelopeChanged(curve);
        repaint();
        return;
    }

    if (state == nullptr) return;
    const float norm = juce::jlimit(0.0f, 1.0f, (e.position.x - r.getX()) / juce::jmax(1.0f, r.getWidth()));
    if (dragTarget == DragTarget::StartMarker)
    {
        if (auto* p = state->getParameter(params::startPos))
            p->setValueNotifyingHost(p->getNormalisableRange().convertTo0to1(juce::jlimit(0.0f, 0.95f, norm)));
    }
    else if (dragTarget == DragTarget::LoopStart)
    {
        const float le = state->getRawParameterValue(params::loopEnd)->load();
        if (auto* p = state->getParameter(params::loopStart))
            p->setValueNotifyingHost(p->getNormalisableRange().convertTo0to1(juce::jlimit(0.0f, juce::jmax(0.0f, le - 0.03f), norm)));
    }
    else if (dragTarget == DragTarget::LoopEnd)
    {
        const float ls = state->getRawParameterValue(params::loopStart)->load();
        if (auto* p = state->getParameter(params::loopEnd))
            p->setValueNotifyingHost(p->getNormalisableRange().convertTo0to1(juce::jlimit(juce::jmin(1.0f, ls + 0.03f), 1.0f, norm)));
    }
    repaint();
}

void PlayWaveformStage::mouseUp(const juce::MouseEvent&)
{
    dragTarget = DragTarget::None;
    dragNodeIndex = -1;
    if (auditionHeld)
    {
        auditionHeld = false;
        if (onAuditionNote != nullptr) onAuditionNote(false);
    }
    repaint();
}

void PlayWaveformStage::mouseMove(const juce::MouseEvent& e)
{
    int nextHover = -1;
    if (mode != PlayMode::Instrument && asset != nullptr)
        nextHover = findEnvNodeAt(e.position, activeEnvelopeRect(), editableCurve());
    if (nextHover != hoveredNodeIndex)
    {
        hoveredNodeIndex = nextHover;
        setMouseCursor(hoveredNodeIndex >= 0 ? juce::MouseCursor::CrosshairCursor
                                             : juce::MouseCursor::NormalCursor);
        repaint();
    }
}

void PlayWaveformStage::mouseDoubleClick(const juce::MouseEvent& e)
{
    if (mode == PlayMode::Instrument || asset == nullptr) return;
    const auto envR = activeEnvelopeRect();
    if (! envR.contains(e.position)) return;
    auto& curve = editableCurve();
    const int hit = findEnvNodeAt(e.position, envR, curve);
    if (hit > 0 && hit < curve.count - 1 && curve.count > 2)
    {
        for (int i = hit; i + 1 < curve.count; ++i)
            curve.nodes[(size_t) i] = curve.nodes[(size_t) (i + 1)];
        --curve.count;
    }
    else if (curve.count < maxEnvelopeNodes)
    {
        const float t = juce::jlimit(0.01f, 0.99f, (e.position.x - envR.getX()) / juce::jmax(1.0f, envR.getWidth()));
        const float l = juce::jlimit(0.0f, 1.0f, 1.0f - (e.position.y - envR.getY()) / juce::jmax(1.0f, envR.getHeight()));
        int insertAt = 1;
        while (insertAt < curve.count && curve.nodes[(size_t) insertAt].timeNorm < t) ++insertAt;
        for (int i = curve.count; i > insertAt; --i)
            curve.nodes[(size_t) i] = curve.nodes[(size_t) (i - 1)];
        curve.nodes[(size_t) insertAt] = { t, l, 0.0f };
        ++curve.count;
    }
    curve.sanitise();
    if (mode == PlayMode::Slice && onSliceEnvelopeChanged != nullptr)
        onSliceEnvelopeChanged(selectedSlice, curve);
    else if (onSingleEnvelopeChanged != nullptr)
        onSingleEnvelopeChanged(curve);
    repaint();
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
