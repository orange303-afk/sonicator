#include "PlayModPopover.h"
#include "play/state/PlayParameters.h"
#include "ui/shell/AppFonts.h"
#include "ui/shell/DesignTokens.h"
#include "ui/shell/StudioControls.h"
#include "ui/shell/Theme.h"
#include <cmath>

namespace sonicator::play {
namespace {
constexpr int kHeaderH = 40;
constexpr int kSubHeaderH = 22;
constexpr int kRowH = 34;
constexpr int kRowGap = 2;
constexpr int kPadX = 14;
} // namespace

class PlayModPopover::PickerOverlay final : public juce::Component
{
public:
    PickerOverlay(PlayModPopover& owner,
                  juce::Rectangle<int> anchorRect,
                  bool isTargetList,
                  PlayMode mode,
                  int currentValue,
                  std::function<void(int)> onPick,
                  std::function<void()> onClose)
        : parent(owner),
          targetList(isTargetList),
          activeMode(mode),
          selectedVal(currentValue),
          pickCallback(std::move(onPick)),
          closeCallback(std::move(onClose))
    {
        setWantsKeyboardFocus(true);
        items = isTargetList ? params::modTargetChoices() : params::modSourceChoices();
        const int cardW = isTargetList ? 186 : 154;
        const int cardH = items.size() * rowH + 12;
        const auto area = parent.getLocalBounds().reduced(8);
        int x = anchorRect.getX();
        int y = anchorRect.getBottom() + 4;
        if (y + cardH > area.getBottom())
            y = juce::jmax(area.getY(), anchorRect.getY() - cardH - 4);
        x = juce::jlimit(area.getX(), juce::jmax(area.getX(), area.getRight() - cardW), x);
        y = juce::jlimit(area.getY(), juce::jmax(area.getY(), area.getBottom() - cardH), y);
        cardBounds = { x, y, cardW, juce::jmin(cardH, area.getHeight()) };
    }

    bool isItemEnabled(int idx) const noexcept
    {
        if (! targetList) return true;
        return isModTargetAvailableInMode((ModTarget) idx, activeMode);
    }

    void paint(juce::Graphics& g) override
    {
        // Dim scrim over matrix so focus is unambiguous
        g.fillAll(juce::Colours::black.withAlpha(theme::isDark ? 0.24f : 0.08f));

        // Soft elevation shadow
        for (int i = 2; i >= 1; --i)
        {
            const float spread = (float) i * 3.0f;
            g.setColour(juce::Colours::black.withAlpha(theme::isDark ? 0.18f : 0.06f));
            g.fillRoundedRectangle(cardBounds.toFloat().expanded(spread, spread * 0.8f).translated(0.0f, (float) i),
                                   8.0f + spread * 0.3f);
        }

        const auto card = cardBounds.toFloat();
        g.setColour(theme::panel);
        g.fillRoundedRectangle(card, 8.0f);
        g.setColour(theme::line.brighter(theme::isDark ? 0.28f : -0.10f));
        g.drawRoundedRectangle(card.reduced(0.5f), 8.0f, 1.0f);

        g.saveState();
        g.reduceClipRegion(cardBounds.reduced(1));
        for (int i = 0; i < items.size(); ++i)
        {
            const auto row = juce::Rectangle<float>(
                card.getX() + 5.0f,
                card.getY() + 6.0f + (float) (i * rowH),
                card.getWidth() - 10.0f,
                (float) (rowH - 2));
            const bool enabled = isItemEnabled(i);
            const bool isSel = (i == selectedVal);
            const bool isHov = (i == hovered && enabled);

            if (isHov)
            {
                g.setColour(theme::hover);
                g.fillRoundedRectangle(row, 5.0f);
            }
            else if (isSel)
            {
                g.setColour(theme::selection.withAlpha(enabled ? 0.72f : 0.28f));
                g.fillRoundedRectangle(row, 5.0f);
            }
            if (isSel)
            {
                g.setColour(enabled ? theme::accent : theme::disabled(theme::muted));
                g.fillEllipse(row.getX() + 7.0f, row.getCentreY() - 2.25f, 4.5f, 4.5f);
            }

            const juce::String label = (i == 0) ? juce::String::fromUTF8("\xe2\x80\x94  Off") : items[i];
            g.setFont(fonts::font(11.5f, isSel ? fonts::Weight::semiBold : fonts::Weight::regular));
            g.setColour(enabled
                            ? (isSel ? theme::text : (isHov ? theme::text : theme::text.withAlpha(0.86f)))
                            : theme::disabled(theme::muted));
            const float rightReserve = (! enabled && targetList) ? 54.0f : 8.0f;
            g.drawText(label, row.withTrimmedLeft(18.0f).withTrimmedRight(rightReserve),
                       juce::Justification::centredLeft, true);

            if (! enabled && targetList)
            {
                const auto req = PlayModPopover::targetModeRequirement((ModTarget) i);
                if (req.isNotEmpty())
                {
                    g.setFont(fonts::font(9.0f, fonts::Weight::medium));
                    g.setColour(theme::disabled(theme::muted).withAlpha(0.85f));
                    g.drawText(req, row.withTrimmedRight(7.0f), juce::Justification::centredRight, false);
                }
            }
        }
        g.restoreState();
    }

    int rowAt(juce::Point<int> p) const noexcept
    {
        if (! cardBounds.contains(p)) return -1;
        const int y = p.y - cardBounds.getY() - 6;
        if (y < 0) return -1;
        const int idx = y / rowH;
        return (idx >= 0 && idx < items.size()) ? idx : -1;
    }

    void mouseMove(const juce::MouseEvent& e) override
    {
        const int idx = rowAt(e.getPosition());
        if (idx != hovered)
        {
            hovered = idx;
            setMouseCursor((idx >= 0 && isItemEnabled(idx))
                               ? juce::MouseCursor::PointingHandCursor
                               : juce::MouseCursor::NormalCursor);
            repaint();
        }
    }

    void mouseDown(const juce::MouseEvent& e) override
    {
        if (! cardBounds.contains(e.getPosition()))
        {
            if (closeCallback != nullptr) closeCallback();
            return;
        }
        const int idx = rowAt(e.getPosition());
        if (idx >= 0 && isItemEnabled(idx))
        {
            if (pickCallback != nullptr) pickCallback(idx);
        }
    }

    bool keyPressed(const juce::KeyPress& key) override
    {
        if (key == juce::KeyPress::escapeKey)
        {
            if (closeCallback != nullptr) closeCallback();
            return true;
        }
        return false;
    }

private:
    PlayModPopover& parent;
    bool targetList = false;
    PlayMode activeMode = PlayMode::Oneshot;
    int selectedVal = 0;
    int hovered = -1;
    juce::StringArray items;
    juce::Rectangle<int> cardBounds;
    static constexpr int rowH = 21;
    std::function<void(int)> pickCallback;
    std::function<void()> closeCallback;
};

PlayModPopover::PlayModPopover(juce::AudioProcessorValueTreeState& apvts,
                               PlayEngine& engine,
                               std::function<void()> onOpenLfo)
    : state(apvts),
      playEngine(engine),
      openLfoCallback(std::move(onOpenLfo))
{
    setWantsKeyboardFocus(true);

    lfoBtn.getProperties().set(studio::properties::chip, 2);
    studio::setCompactChip(lfoBtn, true);
    lfoBtn.setWantsKeyboardFocus(false);
    lfoBtn.setTooltip("Open LFO 1, LFO 2 & S&H modulator settings");
    lfoBtn.onClick = [this]
    {
        if (openLfoCallback != nullptr) openLfoCallback();
    };
    addAndMakeVisible(lfoBtn);

    resetBtn.getProperties().set(studio::properties::chip, 2);
    studio::setCompactChip(resetBtn, true);
    resetBtn.setWantsKeyboardFocus(false);
    resetBtn.setTooltip("Reset matrix to default (Slot 1: Velocity -> Gain +100%)");
    resetBtn.onClick = [this]
    {
        closePicker();
        dismissInlineAmountEditor();
        for (int i = 0; i < maxModSlots; ++i)
        {
            setChoice(params::modSlotSrc[(size_t) i], i == 0 ? (int) ModSource::Velocity : 0);
            setChoice(params::modSlotDst[(size_t) i], i == 0 ? (int) ModTarget::Gain : 0);
            setAmountRaw(i, i == 0 ? 1.0f : 0.0f);
        }
        repaint();
    };
    addAndMakeVisible(resetBtn);

    for (int i = 0; i < maxModSlots; ++i)
    {
        if (auto* p = state.getParameter(params::modSlotAmt[(size_t) i]))
        {
            amtAttachments[(size_t) i] = std::make_unique<juce::ParameterAttachment>(
                *p,
                [this](float) { repaint(); });
            amtAttachments[(size_t) i]->sendInitialUpdate();
        }
    }

    cachedMode = currentMode();
    startTimerHz(20);
}

PlayModPopover::~PlayModPopover()
{
    stopTimer();
    dismissInlineAmountEditor();
    closePicker();
    for (auto& a : amtAttachments) a.reset();
}

PlayMode PlayModPopover::currentMode() const noexcept
{
    return (PlayMode) juce::jlimit(0, 3, readChoice(params::mode, 0));
}

int PlayModPopover::readChoice(const char* id, int fallback) const noexcept
{
    if (auto* p = state.getRawParameterValue(id))
        return (int) std::lround(p->load(std::memory_order_relaxed));
    return fallback;
}

float PlayModPopover::readFloat(const char* id, float fallback) const noexcept
{
    if (auto* p = state.getRawParameterValue(id))
        return p->load(std::memory_order_relaxed);
    return fallback;
}

void PlayModPopover::setChoice(const char* id, int value)
{
    if (auto* p = state.getParameter(id))
        p->setValueNotifyingHost(p->getNormalisableRange().convertTo0to1((float) value));
}

void PlayModPopover::setAmountRaw(int slot, float value)
{
    if (slot < 0 || slot >= maxModSlots) return;
    const float clamped = juce::jlimit(-1.0f, 1.0f, value);
    if (amtAttachments[(size_t) slot] != nullptr)
        amtAttachments[(size_t) slot]->setValueAsCompleteGesture(clamped);
}

void PlayModPopover::beginAmountGesture(int slot)
{
    if (slot < 0 || slot >= maxModSlots) return;
    if (amtAttachments[(size_t) slot] != nullptr && ! amtGestureActive)
    {
        amtAttachments[(size_t) slot]->beginGesture();
        amtGestureActive = true;
    }
}

void PlayModPopover::dragAmountGesture(int slot, float value)
{
    if (slot < 0 || slot >= maxModSlots) return;
    if (amtAttachments[(size_t) slot] != nullptr)
        amtAttachments[(size_t) slot]->setValueAsPartOfGesture(juce::jlimit(-1.0f, 1.0f, value));
}

void PlayModPopover::endAmountGesture(int slot)
{
    if (slot < 0 || slot >= maxModSlots) return;
    if (amtAttachments[(size_t) slot] != nullptr && amtGestureActive)
    {
        amtAttachments[(size_t) slot]->endGesture();
        amtGestureActive = false;
    }
}

bool PlayModPopover::isTargetAvailableInCurrentMode(ModTarget target) const noexcept
{
    return isModTargetAvailableInMode(target, currentMode());
}

bool PlayModPopover::isSlotTargetInactiveInUi(int slotIndex) const noexcept
{
    if (slotIndex < 0 || slotIndex >= maxModSlots) return false;
    const auto dst = (ModTarget) juce::jlimit(0, modTargetCount - 1, readChoice(params::modSlotDst[(size_t) slotIndex], 0));
    if (dst == ModTarget::Off) return false;
    return ! isModTargetAvailableInMode(dst, currentMode());
}

bool PlayModPopover::isSlotLinked(int slot) const noexcept
{
    const auto src = (ModSource) juce::jlimit(0, 7, readChoice(params::modSlotSrc[(size_t) slot], 0));
    const auto dst = (ModTarget) juce::jlimit(0, modTargetCount - 1, readChoice(params::modSlotDst[(size_t) slot], 0));
    return (src == ModSource::Velocity && dst == ModTarget::Gain)
        || (src == ModSource::Random && dst == ModTarget::SampleStart);
}

juce::String PlayModPopover::modeLabel(PlayMode m)
{
    switch (m)
    {
        case PlayMode::Oneshot:    return "ONESHOT";
        case PlayMode::Loop:       return "LOOP";
        case PlayMode::Slice:      return "SLICE";
        case PlayMode::Instrument: return "INSTRUMENT";
    }
    return "ONESHOT";
}

juce::String PlayModPopover::sourceLabel(ModSource s, bool shortForm)
{
    switch (s)
    {
        case ModSource::Off:           return shortForm ? juce::String::fromUTF8("\xe2\x80\x94") : "Off";
        case ModSource::Velocity:      return "Velocity";
        case ModSource::ModWheel:      return "Modwheel";
        case ModSource::Aftertouch:    return "Aftertouch";
        case ModSource::Random:        return "Random";
        case ModSource::Lfo1:          return "LFO 1";
        case ModSource::Lfo2:          return "LFO 2";
        case ModSource::SampleAndHold: return "S&H";
    }
    return juce::String::fromUTF8("\xe2\x80\x94");
}

juce::String PlayModPopover::targetLabel(ModTarget t, bool shortForm)
{
    switch (t)
    {
        case ModTarget::Off:         return shortForm ? juce::String::fromUTF8("\xe2\x80\x94") : "Off";
        case ModTarget::Pitch:       return "Pitch";
        case ModTarget::Pan:         return "Pan";
        case ModTarget::Cutoff:      return "Cutoff";
        case ModTarget::Resonance:   return "Resonance";
        case ModTarget::SampleStart: return "Sample Start";
        case ModTarget::LoopPos:     return "Loop Position";
        case ModTarget::Xfade:       return "Xfade";
        case ModTarget::Gain:        return "Gain";
        case ModTarget::Lfo1Speed:   return "LFO 1 Speed";
        case ModTarget::Lfo1Depth:   return "LFO 1 Depth";
        case ModTarget::Lfo2Speed:   return "LFO 2 Speed";
        case ModTarget::Lfo2Depth:   return "LFO 2 Depth";
    }
    return juce::String::fromUTF8("\xe2\x80\x94");
}

juce::String PlayModPopover::targetModeRequirement(ModTarget t)
{
    switch (t)
    {
        case ModTarget::SampleStart: return "Oneshot";
        case ModTarget::LoopPos:
        case ModTarget::Xfade:       return "Loop";
        default:                     return {};
    }
}

void PlayModPopover::timerCallback()
{
    const auto m = currentMode();
    if (m != cachedMode)
    {
        cachedMode = m;
        if (isPickerOpen()) closePicker();
    }
    lastTel = playEngine.readTelemetry();
    repaint();
}

void PlayModPopover::layoutRows()
{
    const float w = (float) getWidth();
    const float startY = (float) (kHeaderH + kSubHeaderH + 4);
    const float innerW = w - (float) (kPadX * 2);
    // Columns: [idx+dot 24] [src 116] [arrow 20] [dst 126] [gap 10] [bar 152+] [val 46] [clear 22]
    const float idxW = 24.0f;
    const float srcW = 114.0f;
    const float arrowW = 18.0f;
    const float dstW = 124.0f;
    const float gap = 8.0f;
    const float valW = 48.0f;
    const float clearW = 22.0f;
    const float barW = juce::jmax(90.0f, innerW - idxW - srcW - arrowW - dstW - gap * 3.0f - valW - clearW);

    for (int i = 0; i < maxModSlots; ++i)
    {
        const float y = startY + (float) (i * (kRowH + kRowGap));
        auto& rr = rowRects[(size_t) i];
        rr.row = { (float) kPadX, y, innerW, (float) kRowH };

        float x = rr.row.getX() + idxW;
        rr.srcPill = { x, y + 4.0f, srcW, (float) kRowH - 8.0f };
        x += srcW + arrowW;
        rr.dstPill = { x, y + 4.0f, dstW, (float) kRowH - 8.0f };
        x += dstW + gap;
        rr.amtBar = { x, y + 7.0f, barW, (float) kRowH - 14.0f };
        x += barW + gap;
        rr.valText = { x, y + 4.0f, valW, (float) kRowH - 8.0f };
        x += valW + gap * 0.5f;
        rr.clearBtn = { x, y + 7.0f, clearW, (float) kRowH - 14.0f };
    }
}

void PlayModPopover::resized()
{
    resetBtn.setBounds(getWidth() - 68, 9, 54, 24);
    lfoBtn.setBounds(resetBtn.getX() - 48, 9, 42, 24);
    layoutRows();
    if (picker != nullptr)
        picker->setBounds(getLocalBounds());
    if (inlineEditor != nullptr && inlineEditorSlot >= 0 && inlineEditorSlot < maxModSlots)
        inlineEditor->setBounds(rowRects[(size_t) inlineEditorSlot].valText.toNearestInt().expanded(4, 0));
}

void PlayModPopover::paint(juce::Graphics& g)
{
    const auto mode = currentMode();
    const auto cyan = theme::isDark ? juce::Colour(0xff4fc3f7) : juce::Colour(0xff0e7490);
    const auto amber = theme::isDark ? juce::Colour(0xffffb74d) : juce::Colour(0xffb45309);

    // Header
    g.setFont(fonts::font(10.5f, fonts::Weight::semiBold).withExtraKerningFactor(0.10f));
    g.setColour(theme::muted);
    g.drawText("MODULATION MATRIX", kPadX, 9, 152, 24, juce::Justification::centredLeft);

    // Mode pill badge
    const auto modeStr = modeLabel(mode);
    const float badgeW = juce::GlyphArrangement::getStringWidth(fonts::font(9.5f, fonts::Weight::semiBold), modeStr) + 18.0f;
    const auto badge = juce::Rectangle<float>(164.0f, 12.0f, badgeW, 18.0f);
    g.setColour(theme::table);
    g.fillRoundedRectangle(badge, 9.0f);
    g.setColour(theme::line.brighter(theme::isDark ? 0.15f : -0.05f));
    g.drawRoundedRectangle(badge.reduced(0.5f), 9.0f, 1.0f);
    g.setFont(fonts::font(9.0f, fonts::Weight::semiBold).withExtraKerningFactor(0.08f));
    g.setColour(theme::accent);
    g.drawText(modeStr, badge, juce::Justification::centred, false);

    g.setColour(theme::line);
    g.drawHorizontalLine(kHeaderH - 1, (float) kPadX, (float) getWidth() - (float) kPadX);

    // Column headers
    const auto& r0 = rowRects[0];
    g.setFont(fonts::font(9.0f, fonts::Weight::semiBold).withExtraKerningFactor(0.08f));
    g.setColour(theme::muted.withAlpha(0.75f));
    const int chY = kHeaderH + 4;
    g.drawText("SOURCE", r0.srcPill.getX() + 4.0f, (float) chY, r0.srcPill.getWidth(), 16.0f, juce::Justification::centredLeft, false);
    g.drawText("TARGET", r0.dstPill.getX() + 4.0f, (float) chY, r0.dstPill.getWidth(), 16.0f, juce::Justification::centredLeft, false);
    g.drawText("AMOUNT", r0.amtBar.getX(), (float) chY, r0.amtBar.getWidth(), 16.0f, juce::Justification::centred, false);
    g.drawText("%", r0.valText.getX(), (float) chY, r0.valText.getWidth(), 16.0f, juce::Justification::centredRight, false);

    auto drawChevron = [&](float cx, float cy, juce::Colour col)
    {
        juce::Path p;
        p.startNewSubPath(cx - 3.0f, cy - 1.5f);
        p.lineTo(cx, cy + 2.0f);
        p.lineTo(cx + 3.0f, cy - 1.5f);
        g.setColour(col);
        g.strokePath(p, juce::PathStrokeType(1.25f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    };

    for (int i = 0; i < maxModSlots; ++i)
    {
        const auto& rr = rowRects[(size_t) i];
        const auto src = (ModSource) juce::jlimit(0, 7, readChoice(params::modSlotSrc[(size_t) i], 0));
        const auto dst = (ModTarget) juce::jlimit(0, modTargetCount - 1, readChoice(params::modSlotDst[(size_t) i], 0));
        const float amt = juce::jlimit(-1.0f, 1.0f, readFloat(params::modSlotAmt[(size_t) i], 0.0f));

        const bool assigned = (src != ModSource::Off && dst != ModTarget::Off);
        const bool dstAvail = (dst == ModTarget::Off) || isModTargetAvailableInMode(dst, mode);
        const bool active = assigned && dstAvail && std::abs(amt) > 0.005f;
        const bool unavailable = (dst != ModTarget::Off && ! dstAvail);
        const bool isLfoSh = (src == ModSource::Lfo1 || src == ModSource::Lfo2 || src == ModSource::SampleAndHold);
        const auto slotCol = unavailable
            ? theme::disabled(theme::muted)
            : (isLfoSh ? cyan : (amt < -0.005f ? amber : theme::accent));

        // Subtle zebra row backing
        if (i % 2 == 1)
        {
            g.setColour(theme::table.withAlpha(theme::isDark ? 0.35f : 0.45f));
            g.fillRoundedRectangle(rr.row, 6.0f);
        }
        if (hoverSlot == i && ! isPickerOpen())
        {
            g.setColour(theme::hover.withAlpha(0.28f));
            g.fillRoundedRectangle(rr.row, 6.0f);
        }

        // Index + status dot
        g.setFont(fonts::font(10.0f, fonts::Weight::medium));
        g.setColour(assigned && ! unavailable ? theme::muted : theme::muted.withAlpha(0.42f));
        g.drawText(juce::String(i + 1), rr.row.getX() + 2.0f, rr.row.getY(), 11.0f, rr.row.getHeight(),
                   juce::Justification::centredLeft, false);

        const float dotX = rr.row.getX() + 14.0f;
        const float dotY = rr.row.getCentreY() - 2.5f;
        if (active)
        {
            g.setColour(slotCol);
            g.fillEllipse(dotX, dotY, 5.0f, 5.0f);
        }
        else if (unavailable)
        {
            g.setColour(theme::disabled(theme::muted));
            g.drawEllipse(dotX, dotY, 5.0f, 5.0f, 1.0f);
        }
        else
        {
            g.setColour(theme::line.brighter(theme::isDark ? 0.25f : -0.10f));
            g.fillEllipse(dotX + 0.5f, dotY + 0.5f, 4.0f, 4.0f);
        }

        // Source pill
        const bool srcHov = (hoverSlot == i && hoverPart == 1 && ! isPickerOpen());
        g.setColour(srcHov ? theme::hover : theme::table);
        g.fillRoundedRectangle(rr.srcPill, 6.0f);
        g.setColour(src != ModSource::Off && ! unavailable
                        ? (srcHov ? slotCol : theme::line.brighter(theme::isDark ? 0.22f : -0.08f))
                        : theme::line.withAlpha(unavailable ? 0.45f : 0.75f));
        g.drawRoundedRectangle(rr.srcPill.reduced(0.5f), 6.0f, 1.0f);
        g.setFont(fonts::font(11.0f, src != ModSource::Off ? fonts::Weight::medium : fonts::Weight::regular));
        g.setColour(src != ModSource::Off
                        ? (unavailable ? theme::disabled(theme::text) : theme::text)
                        : theme::muted.withAlpha(0.55f));
        g.drawText(sourceLabel(src, true), rr.srcPill.withTrimmedLeft(9.0f).withTrimmedRight(18.0f),
                   juce::Justification::centredLeft, true);
        drawChevron(rr.srcPill.getRight() - 9.0f, rr.srcPill.getCentreY(),
                    unavailable ? theme::disabled(theme::muted) : theme::muted);

        // Arrow
        g.setColour(active ? slotCol.withAlpha(0.85f) : (unavailable ? theme::disabled(theme::muted).withAlpha(0.5f) : theme::muted.withAlpha(0.45f)));
        g.setFont(fonts::font(11.5f, fonts::Weight::medium));
        g.drawText(juce::String::fromUTF8("\xe2\x86\x92"),
                   rr.srcPill.getRight(), rr.row.getY(), rr.dstPill.getX() - rr.srcPill.getRight(), rr.row.getHeight(),
                   juce::Justification::centred, false);

        // Target pill (clearly dimmed when unavailable in active mode)
        const bool dstHov = (hoverSlot == i && hoverPart == 2 && ! isPickerOpen());
        g.setColour(unavailable ? theme::table.withAlpha(0.45f) : (dstHov ? theme::hover : theme::table));
        g.fillRoundedRectangle(rr.dstPill, 6.0f);
        g.setColour(unavailable
                        ? theme::line.withAlpha(0.35f)
                        : (dst != ModTarget::Off ? (dstHov ? slotCol : theme::line.brighter(theme::isDark ? 0.22f : -0.08f))
                                                 : theme::line.withAlpha(0.75f)));
        g.drawRoundedRectangle(rr.dstPill.reduced(0.5f), 6.0f, 1.0f);

        const float linkPad = isSlotLinked(i) ? 30.0f : 18.0f;
        g.setFont(fonts::font(11.0f, dst != ModTarget::Off ? fonts::Weight::medium : fonts::Weight::regular));
        g.setColour(dst != ModTarget::Off
                        ? (unavailable ? theme::disabled(theme::muted) : theme::text)
                        : theme::muted.withAlpha(0.55f));
        g.drawText(targetLabel(dst, true), rr.dstPill.withTrimmedLeft(9.0f).withTrimmedRight(linkPad),
                   juce::Justification::centredLeft, true);

        if (isSlotLinked(i) && ! unavailable)
        {
            const auto lk = juce::Rectangle<float>(rr.dstPill.getRight() - 36.0f, rr.dstPill.getCentreY() - 6.5f, 20.0f, 13.0f);
            g.setColour(slotCol.withAlpha(0.18f));
            g.fillRoundedRectangle(lk, 3.5f);
            g.setFont(fonts::font(7.5f, fonts::Weight::bold).withExtraKerningFactor(0.04f));
            g.setColour(slotCol);
            g.drawText("LK", lk, juce::Justification::centred, false);
        }
        drawChevron(rr.dstPill.getRight() - 9.0f, rr.dstPill.getCentreY(),
                    unavailable ? theme::disabled(theme::muted).withAlpha(0.55f) : theme::muted);

        // Bipolar amount bar (-100% .. +100%)
        const auto bar = rr.amtBar;
        const bool barEnabled = assigned && ! unavailable;
        const bool barHov = (hoverSlot == i && hoverPart == 3 && barEnabled && ! isPickerOpen());
        const bool barDrag = (dragAmtSlot == i);
        g.setColour(theme::table.withAlpha(unavailable ? 0.4f : 1.0f));
        g.fillRoundedRectangle(bar, 5.0f);
        g.setColour((barHov || barDrag) ? slotCol.withAlpha(0.65f) : theme::line.withAlpha(unavailable ? 0.35f : 0.85f));
        g.drawRoundedRectangle(bar.reduced(0.5f), 5.0f, 1.0f);

        const float cx = bar.getCentreX();
        const float halfW = (bar.getWidth() - 4.0f) * 0.5f;
        if (std::abs(amt) > 0.005f)
        {
            const float fillW = std::abs(amt) * halfW;
            const auto fillRect = amt > 0.0f
                ? juce::Rectangle<float>(cx, bar.getY() + 2.0f, fillW, bar.getHeight() - 4.0f)
                : juce::Rectangle<float>(cx - fillW, bar.getY() + 2.0f, fillW, bar.getHeight() - 4.0f);
            g.setColour(barEnabled ? slotCol.withAlpha(barDrag || barHov ? 0.92f : 0.72f)
                                   : theme::disabled(theme::muted).withAlpha(0.28f));
            g.fillRoundedRectangle(fillRect, 3.0f);

            // Live modulation tick overlay on LFO/S&H slots
            if (barEnabled && isLfoSh)
            {
                const float liveSrc = (src == ModSource::Lfo1) ? lastTel.lfo1Value
                                    : (src == ModSource::Lfo2 ? lastTel.lfo2Value : lastTel.shValue);
                const float tickX = juce::jlimit(bar.getX() + 2.0f, bar.getRight() - 2.0f,
                                                 cx + liveSrc * amt * halfW);
                g.setColour(theme::text.withAlpha(0.85f));
                g.fillRoundedRectangle(tickX - 1.0f, bar.getY() + 1.5f, 2.0f, bar.getHeight() - 3.0f, 1.0f);
            }
        }
        // Center zero line
        g.setColour(theme::line.brighter(theme::isDark ? 0.4f : -0.15f));
        g.drawVerticalLine(juce::roundToInt(cx), bar.getY() + 2.0f, bar.getBottom() - 2.0f);

        // Value readout
        if (inlineEditorSlot != i)
        {
            const int pct = juce::roundToInt(amt * 100.0f);
            const juce::String vStr = (pct > 0 ? "+" : "") + juce::String(pct) + "%";
            g.setFont(fonts::font(10.5f, active ? fonts::Weight::semiBold : fonts::Weight::regular));
            g.setColour(barEnabled
                            ? (std::abs(pct) > 0 ? theme::text : theme::muted)
                            : theme::disabled(theme::muted));
            g.drawText(vStr, rr.valText, juce::Justification::centredRight, false);
        }

        // Clear X button
        if (src != ModSource::Off || dst != ModTarget::Off)
        {
            const bool clrHov = (hoverSlot == i && hoverPart == 4 && ! isPickerOpen());
            if (clrHov)
            {
                g.setColour(theme::danger.withAlpha(0.18f));
                g.fillRoundedRectangle(rr.clearBtn, 4.0f);
            }
            g.setFont(fonts::font(13.0f, fonts::Weight::medium));
            g.setColour(clrHov ? theme::danger : theme::muted.withAlpha(0.55f));
            g.drawText(juce::String::charToString(0x00d7), rr.clearBtn, juce::Justification::centred, false);
        }
    }

    // Footer hint
    g.setFont(fonts::font(9.5f));
    g.setColour(theme::muted.withAlpha(0.68f));
    g.drawText("Drag bar for -100%..+100%  |  Shift: fine  |  Dbl-click: 0%  |  Right-click: type  |  LK: linked",
               kPadX, getHeight() - 24, getWidth() - kPadX * 2, 16, juce::Justification::centredLeft, false);
}

void PlayModPopover::openTargetPickerForSlot(int slotIndex)
{
    openPicker(slotIndex, true);
}

void PlayModPopover::openPicker(int slot, bool isTarget)
{
    if (slot < 0 || slot >= maxModSlots) return;
    dismissInlineAmountEditor();
    closePicker();

    pickerSlot = slot;
    pickerIsTarget = isTarget;
    const auto anchor = (isTarget ? rowRects[(size_t) slot].dstPill : rowRects[(size_t) slot].srcPill).toNearestInt();
    const int cur = readChoice(isTarget ? params::modSlotDst[(size_t) slot] : params::modSlotSrc[(size_t) slot], 0);

    picker = std::make_unique<PickerOverlay>(
        *this,
        anchor,
        isTarget,
        currentMode(),
        cur,
        [this, slot, isTarget](int picked)
        {
            setChoice(isTarget ? params::modSlotDst[(size_t) slot] : params::modSlotSrc[(size_t) slot], picked);
            // When assigning a new route with 0% amount, default to +100% only if both sides are now assigned?
            // Keep explicit user control except ensure clearing either side stays harmless.
            closePicker();
            repaint();
        },
        [this]
        {
            closePicker();
        });
    addAndMakeVisible(*picker);
    picker->setBounds(getLocalBounds());
    picker->toFront(true);
    picker->grabKeyboardFocus();
    repaint();
}

void PlayModPopover::closePicker()
{
    if (picker != nullptr)
    {
        removeChildComponent(picker.get());
        picker.reset();
    }
    pickerSlot = -1;
    repaint();
}

void PlayModPopover::showInlineAmountEditor(int slot)
{
    if (slot < 0 || slot >= maxModSlots) return;
    dismissInlineAmountEditor();
    inlineEditorSlot = slot;
    inlineEditor = std::make_unique<juce::TextEditor>();
    inlineEditor->setFont(fonts::font(10.5f, fonts::Weight::medium));
    inlineEditor->setJustification(juce::Justification::centredRight);
    inlineEditor->setColour(juce::TextEditor::backgroundColourId, theme::table);
    inlineEditor->setColour(juce::TextEditor::textColourId, theme::text);
    inlineEditor->setColour(juce::TextEditor::outlineColourId, theme::accent);
    inlineEditor->setColour(juce::TextEditor::focusedOutlineColourId, theme::accent);
    const int pct = juce::roundToInt(readFloat(params::modSlotAmt[(size_t) slot], 0.0f) * 100.0f);
    inlineEditor->setText(juce::String(pct), false);
    inlineEditor->selectAll();
    inlineEditor->onReturnKey = [this] { commitInlineAmountEditor(); };
    inlineEditor->onEscapeKey = [this] { dismissInlineAmountEditor(); };
    inlineEditor->onFocusLost = [this] { dismissInlineAmountEditor(); };
    addAndMakeVisible(*inlineEditor);
    resized();
    inlineEditor->grabKeyboardFocus();
}

void PlayModPopover::commitInlineAmountEditor()
{
    if (inlineEditor == nullptr || inlineEditorSlot < 0) return;
    const float pct = juce::jlimit(-100.0f, 100.0f, inlineEditor->getText().trim().getFloatValue());
    setAmountRaw(inlineEditorSlot, pct * 0.01f);
    dismissInlineAmountEditor();
}

void PlayModPopover::dismissInlineAmountEditor()
{
    if (inlineEditor != nullptr)
    {
        removeChildComponent(inlineEditor.get());
        inlineEditor.reset();
    }
    inlineEditorSlot = -1;
    repaint();
}

void PlayModPopover::mouseMove(const juce::MouseEvent& e)
{
    if (isPickerOpen()) return;
    int newSlot = -1;
    int newPart = 0;
    const auto p = e.position;
    for (int i = 0; i < maxModSlots; ++i)
    {
        const auto& rr = rowRects[(size_t) i];
        if (! rr.row.contains(p)) continue;
        newSlot = i;
        if (rr.srcPill.contains(p)) newPart = 1;
        else if (rr.dstPill.contains(p)) newPart = 2;
        else if (rr.amtBar.contains(p) || rr.valText.contains(p)) newPart = 3;
        else if (rr.clearBtn.contains(p)) newPart = 4;
        break;
    }
    if (newSlot != hoverSlot || newPart != hoverPart)
    {
        hoverSlot = newSlot;
        hoverPart = newPart;
        if (newPart == 1 || newPart == 2 || newPart == 4)
            setMouseCursor(juce::MouseCursor::PointingHandCursor);
        else if (newPart == 3 && ! isSlotTargetInactiveInUi(newSlot))
            setMouseCursor(juce::MouseCursor::LeftRightResizeCursor);
        else
            setMouseCursor(juce::MouseCursor::NormalCursor);
        repaint();
    }
}

void PlayModPopover::mouseExit(const juce::MouseEvent&)
{
    if (hoverSlot != -1 || hoverPart != 0)
    {
        hoverSlot = -1;
        hoverPart = 0;
        repaint();
    }
}

void PlayModPopover::mouseDown(const juce::MouseEvent& e)
{
    if (isPickerOpen()) return;
    const auto p = e.position;
    for (int i = 0; i < maxModSlots; ++i)
    {
        const auto& rr = rowRects[(size_t) i];
        if (! rr.row.contains(p)) continue;
        if (rr.srcPill.contains(p))
        {
            openPicker(i, false);
            return;
        }
        if (rr.dstPill.contains(p))
        {
            openPicker(i, true);
            return;
        }
        if (rr.clearBtn.contains(p))
        {
            setChoice(params::modSlotSrc[(size_t) i], 0);
            setChoice(params::modSlotDst[(size_t) i], 0);
            setAmountRaw(i, 0.0f);
            repaint();
            return;
        }
        if (rr.amtBar.contains(p) || rr.valText.contains(p))
        {
            const auto src = (ModSource) readChoice(params::modSlotSrc[(size_t) i], 0);
            const auto dst = (ModTarget) readChoice(params::modSlotDst[(size_t) i], 0);
            if (src == ModSource::Off || dst == ModTarget::Off || ! isModTargetAvailableInMode(dst, currentMode()))
                return;
            if (e.mods.isPopupMenu() || e.mods.isAltDown())
            {
                showInlineAmountEditor(i);
                return;
            }
            dragAmtSlot = i;
            beginAmountGesture(i);
            const float norm = (p.x - (rr.amtBar.getX() + 2.0f)) / juce::jmax(1.0f, rr.amtBar.getWidth() - 4.0f);
            float val = juce::jlimit(-1.0f, 1.0f, norm * 2.0f - 1.0f);
            if (e.mods.isShiftDown())
                val = std::round(val * 200.0f) / 200.0f;
            else if (std::abs(val) < 0.04f)
                val = 0.0f;
            dragAmountGesture(i, val);
            repaint();
            return;
        }
    }
}

void PlayModPopover::mouseDrag(const juce::MouseEvent& e)
{
    if (dragAmtSlot < 0 || dragAmtSlot >= maxModSlots) return;
    const auto& bar = rowRects[(size_t) dragAmtSlot].amtBar;
    const float norm = (e.position.x - (bar.getX() + 2.0f)) / juce::jmax(1.0f, bar.getWidth() - 4.0f);
    float val = juce::jlimit(-1.0f, 1.0f, norm * 2.0f - 1.0f);
    if (! e.mods.isShiftDown() && std::abs(val) < 0.04f) val = 0.0f;
    if (e.mods.isShiftDown()) val = std::round(val * 200.0f) / 200.0f;
    else val = std::round(val * 100.0f) / 100.0f;
    dragAmountGesture(dragAmtSlot, val);
    repaint();
}

void PlayModPopover::mouseUp(const juce::MouseEvent&)
{
    if (dragAmtSlot >= 0)
    {
        endAmountGesture(dragAmtSlot);
        dragAmtSlot = -1;
        repaint();
    }
}

void PlayModPopover::mouseDoubleClick(const juce::MouseEvent& e)
{
    if (isPickerOpen()) return;
    for (int i = 0; i < maxModSlots; ++i)
    {
        const auto& rr = rowRects[(size_t) i];
        if (rr.amtBar.contains(e.position) || rr.valText.contains(e.position))
        {
            if (! isSlotTargetInactiveInUi(i))
                setAmountRaw(i, 0.0f);
            repaint();
            return;
        }
    }
}

void PlayModPopover::mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel)
{
    if (isPickerOpen()) return;
    for (int i = 0; i < maxModSlots; ++i)
    {
        const auto& rr = rowRects[(size_t) i];
        if (rr.amtBar.contains(e.position) || rr.valText.contains(e.position))
        {
            if (isSlotTargetInactiveInUi(i)) return;
            const auto src = (ModSource) readChoice(params::modSlotSrc[(size_t) i], 0);
            const auto dst = (ModTarget) readChoice(params::modSlotDst[(size_t) i], 0);
            if (src == ModSource::Off || dst == ModTarget::Off) return;
            const float step = e.mods.isShiftDown() ? 0.01f : 0.05f;
            const float cur = readFloat(params::modSlotAmt[(size_t) i], 0.0f);
            const float next = juce::jlimit(-1.0f, 1.0f, cur + (wheel.deltaY > 0 ? step : -step));
            setAmountRaw(i, std::round(next * 100.0f) / 100.0f);
            repaint();
            return;
        }
    }
}

bool PlayModPopover::keyPressed(const juce::KeyPress& key)
{
    if (key == juce::KeyPress::escapeKey && isPickerOpen())
    {
        closePicker();
        return true;
    }
    return false;
}

} // namespace sonicator::play
