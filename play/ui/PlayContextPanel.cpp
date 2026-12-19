#include "PlayContextPanel.h"
#include "core/smart/KeyNames.h"
#include "ui/shell/AppFonts.h"
#include "ui/shell/DesignTokens.h"
#include "ui/shell/Theme.h"

namespace sonicator::play {

PlayContextPanel::PlayContextPanel()
{
    setRepaintsOnMouseActivity(true);
}

void PlayContextPanel::setAsset(std::shared_ptr<const LoadedPlayAsset> next)
{
    asset = std::move(next);
    scrollY = 0;
    hoveredRow = -1;
    if (asset != nullptr && asset->isInstrument && asset->programs.size() > 1)
        tab = Tab::Programs;
    else
        tab = Tab::Samples;
    updateInfoTooltip();
    repaint();
}

void PlayContextPanel::setTelemetry(const PlayTelemetrySnapshot& tel)
{
    const bool changed = std::abs(telemetry.lastVelocity - tel.lastVelocity) > 0.01f
        || std::abs(telemetry.pitchBend - tel.pitchBend) > 0.01f
        || std::abs(telemetry.modWheel - tel.modWheel) > 0.01f
        || std::abs(telemetry.aftertouch - tel.aftertouch) > 0.01f
        || telemetry.lastNote != tel.lastNote;
    telemetry = tel;
    if (changed && ! showingList())
        repaint();
}

bool PlayContextPanel::showingList() const noexcept
{
    return asset != nullptr && (asset->isInstrument || asset->isTrackerModule);
}

const std::vector<PlaySubItem>& PlayContextPanel::activeItems() const
{
    static const std::vector<PlaySubItem> empty;
    if (asset == nullptr) return empty;
    if (asset->isInstrument && tab == Tab::Programs && ! asset->programs.empty())
        return asset->programs;
    return asset->samples;
}

int PlayContextPanel::selectedItemIndex() const
{
    if (asset == nullptr) return -1;
    if (asset->isInstrument && tab == Tab::Programs && ! asset->programs.empty())
        return asset->subProgramIndex;
    if (asset->isTrackerModule)
        return asset->subProgramIndex;
    return asset->selectedSourceIndex;
}

int PlayContextPanel::maxScrollY() const noexcept
{
    if (! showingList()) return 0;
    return juce::jmax(0, (int) activeItems().size() * rowH - juce::jmax(0, getHeight() - headerH));
}

bool PlayContextPanel::hasScrollbar() const noexcept
{
    if (! showingList()) return false;
    return (int) activeItems().size() * rowH > juce::jmax(0, getHeight() - headerH) && (getHeight() - headerH) > 16;
}

juce::Rectangle<int> PlayContextPanel::scrollbarLaneRect() const noexcept
{
    return { getWidth() - scrollbarLaneW - 1, headerH, scrollbarLaneW, juce::jmax(0, getHeight() - headerH - 1) };
}

juce::Rectangle<float> PlayContextPanel::scrollbarThumbRect() const noexcept
{
    const auto lane = scrollbarLaneRect().toFloat();
    const int contentH = (int) activeItems().size() * rowH;
    const float viewH = lane.getHeight();
    if (contentH <= (int) viewH || viewH < 16.0f) return {};
    const float thumbH = juce::jlimit(24.0f, viewH, viewH * (viewH / (float) contentH));
    const float maxScroll = (float) juce::jmax(1, contentH - (int) viewH);
    const float travel = juce::jmax(0.0f, viewH - thumbH);
    const float thumbY = lane.getY() + ((float) scrollY / maxScroll) * travel;
    return { lane.getCentreX() - 4.0f, thumbY + 1.0f, 8.0f, juce::jmax(22.0f, thumbH - 2.0f) };
}

void PlayContextPanel::resized()
{
    scrollY = juce::jlimit(0, maxScrollY(), scrollY);
}

int PlayContextPanel::rowAt(int y) const
{
    if (! showingList() || y < headerH) return -1;
    const auto& items = activeItems();
    const int idx = (y - headerH + scrollY) / rowH;
    return (idx >= 0 && idx < (int) items.size()) ? idx : -1;
}

void PlayContextPanel::paint(juce::Graphics& g)
{
    tagPillRect = {};
    tagPillId = 0;
    const auto outer = getLocalBounds().toFloat();
    if (! showingList())
    {
        const float gap = 6.0f;
        const float halfW = (outer.getWidth() - gap) * 0.5f;
        const auto leftCard = juce::Rectangle<float>(outer.getX(), outer.getY(), halfW, outer.getHeight());
        const auto rightCard = juce::Rectangle<float>(outer.getX() + halfW + gap, outer.getY(),
                                                       outer.getWidth() - halfW - gap, outer.getHeight());

        for (const auto& card : { leftCard, rightCard })
        {
            g.setColour(theme::table);
            g.fillRoundedRectangle(card, 9.0f);
            g.setColour(theme::line);
            g.drawRoundedRectangle(card.reduced(0.5f), 9.0f, 1.0f);
        }

        paintExpressionCard(g, leftCard);
        paintSampleInfoCard(g, rightCard);
        return;
    }

    g.setColour(theme::table);
    g.fillRoundedRectangle(outer, 9.0f);
    g.setColour(theme::line);
    g.drawRoundedRectangle(outer.reduced(0.5f), 9.0f, 1.0f);

    const bool hasPrograms = asset->isInstrument && ! asset->programs.empty();
    const auto header = getLocalBounds().removeFromTop(headerH);
    g.setColour(theme::line.withAlpha(0.7f));
    g.drawHorizontalLine(headerH - 1, 8.0f, outer.getRight() - 8.0f);

    if (hasPrograms)
    {
        auto h = header.reduced(8, 2);
        programsTabRect = h.removeFromLeft(78);
        samplesTabRect = h.removeFromLeft(78);

        auto drawTab = [&](juce::Rectangle<int> tr, const char* text, bool active)
        {
            g.setFont(fonts::font(10.0f, active ? fonts::Weight::semiBold : fonts::Weight::medium).withExtraKerningFactor(0.06f));
            g.setColour(active ? theme::accent : theme::muted);
            g.drawText(text, tr, juce::Justification::centredLeft, false);
        };
        drawTab(programsTabRect, "PROGRAMS", tab == Tab::Programs);
        drawTab(samplesTabRect, "SAMPLES", tab == Tab::Samples);
    }
    else
    {
        programsTabRect = {};
        samplesTabRect = {};
        g.setFont(fonts::font(10.0f, fonts::Weight::semiBold).withExtraKerningFactor(0.08f));
        g.setColour(theme::muted);
        g.drawText(asset->isTrackerModule ? "TRACKER SAMPLES" : "INSTRUMENT SAMPLES",
                   header.reduced(10, 0), juce::Justification::centredLeft, false);
    }

    const auto& items = activeItems();
    const int selIdx = selectedItemIndex();
    const bool showBar = hasScrollbar();
    const int bodyW = getWidth() - 2;
    const int bodyH = juce::jmax(0, getHeight() - headerH - 2);
    const int listW = bodyW - (showBar ? scrollbarLaneW : 0);

    g.saveState();
    g.reduceClipRegion(1, headerH, bodyW, bodyH);
    for (size_t i = 0; i < items.size(); ++i)
    {
        const int y = headerH + (int) i * rowH - scrollY;
        if (y + rowH < headerH || y > getHeight()) continue;

        g.setColour((i & 1) ? theme::rowAlternate : theme::table);
        g.fillRect(1, y, listW, rowH);

        const auto row = juce::Rectangle<int>(4, y + 1, juce::jmax(10, listW - 6), rowH - 2).toFloat();
        const bool isSel = ((int) i == selIdx);
        const bool isHov = ((int) i == hoveredRow);
        if (isSel)
        {
            g.setColour(theme::selection);
            g.fillRoundedRectangle(row, 5.0f);
        }
        else if (isHov)
        {
            g.setColour(theme::hover.withAlpha(0.72f));
            g.fillRoundedRectangle(row, 5.0f);
        }

        const auto& item = items[i];
        const float detailW = 54.0f;
        g.setFont(fonts::font(11.0f, isSel ? fonts::Weight::semiBold : fonts::Weight::regular));
        g.setColour(isSel ? theme::text : theme::text.withAlpha(0.86f));
        g.drawText(juce::String((int) i + 1).paddedLeft('0', 2) + " " + item.name,
                   row.withTrimmedLeft(6.0f).withTrimmedRight(detailW + 6.0f),
                   juce::Justification::centredLeft, true);

        g.setFont(fonts::font(10.0f, fonts::Weight::medium));
        g.setColour(isSel ? theme::accent : theme::muted);
        g.drawText(item.detail,
                   row.withTrimmedLeft(row.getWidth() - detailW).withTrimmedRight(5.0f),
                   juce::Justification::centredRight, false);
    }

    if (showBar)
    {
        const auto lane = scrollbarLaneRect().toFloat();
        g.setColour(theme::panel.withAlpha(0.65f));
        g.fillRect(lane);
        g.setColour(theme::line.withAlpha(0.45f));
        g.drawVerticalLine(juce::roundToInt(lane.getX()), lane.getY(), lane.getBottom());

        const auto thumb = scrollbarThumbRect();
        const auto thumbCol = draggingScrollbar ? theme::accent
                            : (scrollbarHovered ? theme::muted.withAlpha(0.88f)
                                                : theme::muted.withAlpha(0.52f));
        g.setColour(thumbCol);
        g.fillRoundedRectangle(thumb, 4.0f);
    }
    g.restoreState();
    g.setColour(theme::line);
    g.drawRoundedRectangle(outer.reduced(0.5f), 9.0f, 1.0f);
}

void PlayContextPanel::updateInfoTooltip()
{
    if (asset == nullptr || showingList())
    {
        setTooltip({});
        return;
    }
    juce::StringArray lines;
    lines.add(asset->displayName + (asset->formatLabel.isNotEmpty() ? (" (" + asset->formatLabel + ")") : juce::String()));
    const auto& m = asset->meta;
    juce::StringArray fmt;
    if (m.channels > 0) fmt.add(m.channels > 1 ? (juce::String(m.channels) + " ch") : "Mono");
    if (m.sampleRate > 0) fmt.add(juce::String((double) m.sampleRate / 1000.0, 1) + " kHz");
    if (m.bitDepth > 0) fmt.add(juce::String(m.bitDepth) + " bit");
    if (! fmt.isEmpty()) lines.add(fmt.joinIntoString(juce::String::fromUTF8(" \xc2\xb7 ")));
    if (m.spectralRolloff > 0.0)
        lines.add("Rolloff: " + juce::String(m.spectralRolloff, 0) + " Hz");
    if (! m.tags.empty())
    {
        juce::StringArray tn;
        for (const auto& t : m.tags) tn.add(t.name);
        lines.add("Tags: " + tn.joinIntoString(", "));
    }
    setTooltip(lines.joinIntoString("\n"));
}

void PlayContextPanel::paintExpressionCard(juce::Graphics& g, juce::Rectangle<float> r)
{
    g.saveState();
    g.reduceClipRegion(r.reduced(1.0f).toNearestInt());

    g.setFont(fonts::font(9.5f, fonts::Weight::semiBold).withExtraKerningFactor(0.08f));
    g.setColour(theme::muted);
    g.drawText("EXPRESSION", r.getX() + 9.0f, r.getY() + 6.0f, r.getWidth() - 18.0f, 15.0f,
               juce::Justification::centredLeft, false);

    juce::String metaLine = juce::String::fromUTF8("\xe2\x80\x94");
    if (asset != nullptr)
    {
        juce::StringArray parts;
        if (asset->meta.detectedKey.isNotEmpty()) parts.add(asset->meta.detectedKey);
        else if (asset->meta.hasBpm) parts.add(juce::String(juce::roundToInt(asset->meta.detectedBpm)) + " BPM");
        if (asset->meta.detectedType.isNotEmpty()) parts.add(asset->meta.detectedType);
        if (! parts.isEmpty()) metaLine = parts.joinIntoString(juce::String::fromUTF8(" \xc2\xb7 "));
        else if (asset->meta.channels > 0) metaLine = asset->meta.channels > 1 ? "Stereo" : "Mono";
    }
    g.setFont(fonts::font(10.0f, fonts::Weight::medium));
    g.setColour(theme::text.withAlpha(0.88f));
    g.drawFittedText(metaLine, juce::roundToInt(r.getX() + 9.0f), juce::roundToInt(r.getY() + 22.0f),
                     juce::jmax(10, juce::roundToInt(r.getWidth() - 18.0f)), 16,
                     juce::Justification::centredLeft, 1, 0.78f);

    // Live MIDI expression micro-bars: VEL, MW, AT, PB
    const float barsTop = r.getY() + 48.0f;
    const float barStep = juce::jmax(17.0f, (r.getHeight() - 58.0f) / 4.0f);
    const float lblW = 22.0f;
    const float barX = r.getX() + 9.0f + lblW + 4.0f;
    const float barW = juce::jmax(20.0f, r.getRight() - 9.0f - barX);

    auto drawBar = [&](int row, const char* lbl, float norm, bool bipolar, juce::Colour col)
    {
        const float y = barsTop + (float) row * barStep;
        g.setFont(fonts::font(9.0f, fonts::Weight::semiBold));
        g.setColour(theme::muted);
        g.drawText(lbl, r.getX() + 9.0f, y, lblW, 12.0f, juce::Justification::centredLeft, false);

        const auto track = juce::Rectangle<float>(barX, y + 3.5f, barW, 5.0f);
        g.setColour(theme::panel);
        g.fillRoundedRectangle(track, 2.5f);
        g.setColour(col);
        if (bipolar)
        {
            const float mid = track.getCentreX();
            if (std::abs(norm) < 0.01f)
            {
                g.setColour(theme::muted.withAlpha(0.55f));
                g.fillRoundedRectangle(mid - 1.0f, track.getY() - 1.0f, 2.0f, track.getHeight() + 2.0f, 1.0f);
            }
            else
            {
                const float dx = juce::jlimit(-1.0f, 1.0f, norm) * (track.getWidth() * 0.5f);
                g.fillRoundedRectangle(juce::jmin(mid, mid + dx), track.getY(),
                                       juce::jmax(2.0f, std::abs(dx)), track.getHeight(), 2.5f);
            }
        }
        else
        {
            const float w = juce::jlimit(0.0f, 1.0f, norm) * track.getWidth();
            if (w > 1.0f)
                g.fillRoundedRectangle(track.getX(), track.getY(), w, track.getHeight(), 2.5f);
        }
    };
    const auto cyan = theme::isDark ? juce::Colour(0xff4fc3f7) : juce::Colour(0xff0e7490);
    drawBar(0, "VEL", telemetry.lastVelocity, false, theme::accent);
    drawBar(1, "MW", telemetry.modWheel, false, cyan);
    drawBar(2, "AT", telemetry.aftertouch, false, cyan);
    drawBar(3, "PB", telemetry.pitchBend, true, theme::accent);

    g.restoreState();
}

void PlayContextPanel::paintSampleInfoCard(juce::Graphics& g, juce::Rectangle<float> r)
{
    g.saveState();
    g.reduceClipRegion(r.reduced(1.0f).toNearestInt());

    const float padX = 9.0f;
    const float innerW = juce::jmax(10.0f, r.getWidth() - padX * 2.0f);

    // Header row: "INFO" + optional colored-dot tag pill right-aligned
    g.setFont(fonts::font(9.5f, fonts::Weight::semiBold).withExtraKerningFactor(0.08f));
    g.setColour(theme::muted);
    g.drawText("INFO", r.getX() + padX, r.getY() + 6.0f, 38.0f, 15.0f,
               juce::Justification::centredLeft, false);

    if (asset != nullptr && ! asset->meta.tags.empty())
    {
        const auto& tag = asset->meta.tags.front();
        const auto tFont = fonts::font(8.5f, fonts::Weight::medium);
        const float maxPillW = juce::jmax(0.0f, innerW - 40.0f);
        if (maxPillW >= 28.0f)
        {
            const float txtW = juce::GlyphArrangement::getStringWidth(tFont, tag.name);
            const float pillW = juce::jmin(maxPillW, txtW + 17.0f);
            const auto pill = juce::Rectangle<float>(r.getRight() - padX - pillW, r.getY() + 5.5f, pillW, 15.0f);
            tagPillRect = pill;
            tagPillId = tag.id;
            g.setColour(tagPillHovered ? theme::hover : theme::raised);
            g.fillRoundedRectangle(pill, 4.0f);
            g.setColour(tagPillHovered ? theme::accent : theme::line.withAlpha(0.7f));
            g.drawRoundedRectangle(pill.reduced(0.5f), 4.0f, tagPillHovered ? 1.0f : 0.7f);
            g.setColour(juce::Colour(tag.colour));
            g.fillEllipse(pill.getX() + 4.5f, pill.getCentreY() - 2.5f, 5.0f, 5.0f);
            g.setFont(tFont);
            g.setColour(theme::text.withAlpha(tagPillHovered ? 1.0f : 0.9f));
            g.drawText(tag.name, pill.withTrimmedLeft(12.0f).withTrimmedRight(3.0f),
                       juce::Justification::centredLeft, true);
        }
    }

    if (asset == nullptr)
    {
        g.setFont(fonts::font(10.0f));
        g.setColour(theme::muted);
        g.drawText("No sample", r.withTrimmedTop(20.0f), juce::Justification::centred, false);
        g.restoreState();
        return;
    }

    const auto& m = asset->meta;
    // Compact format line matching big Sonicator's Analysis subtitle
    juce::StringArray fmt;
    if (asset->formatLabel.isNotEmpty()) fmt.add(asset->formatLabel);
    if (m.channels > 0) fmt.add(m.channels > 1 ? (juce::String(m.channels) + "ch") : "1ch");
    if (m.sampleRate > 0) fmt.add(juce::String((double) m.sampleRate / 1000.0, 1) + "k");
    if (m.bitDepth > 0) fmt.add(juce::String(m.bitDepth) + "b");
    const auto fmtLine = fmt.joinIntoString(juce::String::fromUTF8(" \xc2\xb7 "));
    g.setFont(fonts::font(8.5f, fonts::Weight::medium));
    g.setColour(theme::muted);
    g.drawFittedText(fmtLine, juce::roundToInt(r.getX() + padX), juce::roundToInt(r.getY() + 21.0f),
                     juce::roundToInt(innerW), 13, juce::Justification::centredLeft, 1, 0.78f);

    // 2x4 stat grid matching big Sonicator's AnalysisCard
    auto fmtLen = [](double sec) -> juce::String
    {
        if (sec <= 0.0) return juce::String::fromUTF8("\xe2\x80\x94");
        if (sec < 1.0) return juce::String(juce::roundToInt(sec * 1000.0)) + " ms";
        return juce::String(sec, 2) + " s";
    };
    auto fmtRate = [](int sr) -> juce::String
    {
        if (sr <= 0) return juce::String::fromUTF8("\xe2\x80\x94");
        return juce::String((double) sr / 1000.0, 1) + "k";
    };
    auto fmtDb = [&](double db) -> juce::String
    {
        if (! m.hasPeakRms || db <= -90.0) return juce::String::fromUTF8("\xe2\x80\x94");
        return juce::String(db, 1) + " dB";
    };
    auto fmtHz = [](double hz) -> juce::String
    {
        if (hz <= 0.0) return juce::String::fromUTF8("\xe2\x80\x94");
        if (hz >= 1000.0) return juce::String(hz / 1000.0, 1) + "k";
        return juce::String(juce::roundToInt(hz)) + "Hz";
    };

    const bool hasSpectral = (m.spectralCentroid > 0.0 || m.spectralFlatness > 0.0);
    const std::pair<juce::String, juce::String> stats[8] = {
        { fmtLen(m.durationSec), "Length" },
        { fmtRate(m.sampleRate), "Rate" },
        { fmtDb(m.peakDb), "Peak" },
        { fmtDb(m.rmsDb), "RMS" },
        hasSpectral
            ? std::make_pair(fmtHz(m.spectralCentroid), juce::String("Centroid"))
            : std::make_pair(m.bitDepth > 0 ? (juce::String(m.bitDepth) + " bit") : juce::String::fromUTF8("\xe2\x80\x94"), juce::String("Bits")),
        hasSpectral
            ? std::make_pair(m.spectralFlatness > 0.0 ? juce::String(m.spectralFlatness, 3) : juce::String::fromUTF8("\xe2\x80\x94"), juce::String("Flatness"))
            : std::make_pair(m.channels > 0 ? (m.channels > 1 ? juce::String("Stereo") : juce::String("Mono")) : juce::String::fromUTF8("\xe2\x80\x94"), juce::String("Ch")),
        { m.detectedKey.isNotEmpty() ? m.detectedKey : juce::String::fromUTF8("\xe2\x80\x93"), "Key" },
        { m.hasBpm ? juce::String(juce::roundToInt(m.detectedBpm)) : juce::String("n/a"), "BPM" }
    };

    const float gridTop = r.getY() + 37.0f;
    const float gridH = juce::jmax(80.0f, r.getBottom() - 6.0f - gridTop);
    const float rowH = gridH / 4.0f;
    const float colGap = 6.0f;
    const float colW = (innerW - colGap) * 0.5f;

    for (int i = 0; i < 8; ++i)
    {
        const int row = i / 2;
        const int col = i % 2;
        const float cx = r.getX() + padX + (float) col * (colW + colGap);
        const float cy = gridTop + (float) row * rowH;

        const bool isDim = (stats[i].first == juce::String::fromUTF8("\xe2\x80\x94")
                         || stats[i].first == juce::String::fromUTF8("\xe2\x80\x93")
                         || stats[i].first == "n/a");
        g.setFont(fonts::font(10.0f, fonts::Weight::semiBold));
        g.setColour(isDim ? theme::muted : theme::text);
        g.drawFittedText(stats[i].first, juce::roundToInt(cx), juce::roundToInt(cy),
                         juce::roundToInt(colW), 14, juce::Justification::centredLeft, 1, 0.72f);

        g.setFont(fonts::font(8.0f, fonts::Weight::regular));
        g.setColour(theme::muted);
        g.drawFittedText(stats[i].second, juce::roundToInt(cx), juce::roundToInt(cy + 12.5f),
                         juce::roundToInt(colW), 11, juce::Justification::centredLeft, 1, 0.8f);
    }

    g.restoreState();
}

void PlayContextPanel::mouseDown(const juce::MouseEvent& e)
{
    if (! showingList())
    {
        if (tagPillId > 0 && tagPillRect.contains(e.position) && onTagClicked != nullptr)
            onTagClicked(tagPillId);
        return;
    }
    if (programsTabRect.contains(e.getPosition()))
    {
        tab = Tab::Programs;
        scrollY = 0;
        repaint();
        return;
    }
    if (samplesTabRect.contains(e.getPosition()))
    {
        tab = Tab::Samples;
        scrollY = 0;
        repaint();
        return;
    }

    if (hasScrollbar() && scrollbarLaneRect().contains(e.getPosition()))
    {
        const auto thumb = scrollbarThumbRect();
        if (! thumb.contains(e.position))
        {
            const auto lane = scrollbarLaneRect().toFloat();
            const float travel = juce::jmax(1.0f, lane.getHeight() - thumb.getHeight());
            const float frac = std::clamp((e.position.y - lane.getY() - thumb.getHeight() * 0.5f) / travel, 0.0f, 1.0f);
            scrollY = juce::jlimit(0, maxScrollY(), juce::roundToInt(frac * (float) maxScrollY()));
        }
        draggingScrollbar = true;
        scrollDragStartY = e.y;
        scrollDragStartVal = scrollY;
        repaint();
        return;
    }

    const int row = rowAt(e.y);
    if (row < 0) return;
    const auto& items = activeItems();
    const int idx = items[(size_t) row].index;
    if (asset->isInstrument && tab == Tab::Programs && onSelectProgram != nullptr)
        onSelectProgram(idx);
    else if (asset->isInstrument && onSelectInstrumentSample != nullptr)
        onSelectInstrumentSample(idx);
    else if (asset->isTrackerModule && onSelectTrackerSlot != nullptr)
        onSelectTrackerSlot(idx);
}

void PlayContextPanel::mouseDrag(const juce::MouseEvent& e)
{
    if (! draggingScrollbar) return;
    const auto lane = scrollbarLaneRect().toFloat();
    const auto thumb = scrollbarThumbRect();
    const float travel = juce::jmax(1.0f, lane.getHeight() - thumb.getHeight());
    const int maxS = maxScrollY();
    const int dy = e.y - scrollDragStartY;
    scrollY = juce::jlimit(0, maxS, scrollDragStartVal + juce::roundToInt(((float) dy / travel) * (float) maxS));
    repaint();
}

void PlayContextPanel::mouseUp(const juce::MouseEvent&)
{
    if (draggingScrollbar)
    {
        draggingScrollbar = false;
        repaint();
    }
}

void PlayContextPanel::mouseMove(const juce::MouseEvent& e)
{
    if (! showingList())
    {
        const bool overTag = tagPillId > 0 && tagPillRect.contains(e.position);
        if (overTag != tagPillHovered)
        {
            tagPillHovered = overTag;
            setMouseCursor(tagPillHovered ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::NormalCursor);
            repaint();
        }
        return;
    }
    const bool overBar = hasScrollbar() && scrollbarLaneRect().contains(e.getPosition());
    const int row = overBar ? -1 : rowAt(e.y);
    if (row != hoveredRow || overBar != scrollbarHovered)
    {
        hoveredRow = row;
        scrollbarHovered = overBar;
        repaint();
    }
}

void PlayContextPanel::mouseExit(const juce::MouseEvent&)
{
    if (hoveredRow != -1 || scrollbarHovered || tagPillHovered)
    {
        hoveredRow = -1;
        scrollbarHovered = false;
        if (tagPillHovered)
        {
            tagPillHovered = false;
            setMouseCursor(juce::MouseCursor::NormalCursor);
        }
        repaint();
    }
}

void PlayContextPanel::mouseWheelMove(const juce::MouseEvent&, const juce::MouseWheelDetails& wheel)
{
    if (! showingList()) return;
    scrollY = juce::jlimit(0, maxScrollY(), scrollY - juce::roundToInt(wheel.deltaY * 60.0f));
    repaint();
}

} // namespace sonicator::play
