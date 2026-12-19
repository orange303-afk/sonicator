#include "PlayKnob.h"
#include "ui/shell/AppFonts.h"
#include "ui/shell/Theme.h"
#include <cmath>

namespace sonicator::play {
namespace {
constexpr float kStartAngle = -2.35619449f; // -135 deg
constexpr float kEndAngle = 2.35619449f;    // +135 deg
constexpr float kSweep = kEndAngle - kStartAngle;
} // namespace

PlayKnob::PlayKnob()
{
    setRepaintsOnMouseActivity(true);
    setMouseCursor(juce::MouseCursor::UpDownResizeCursor);
}

PlayKnob::~PlayKnob()
{
    dismissInlineEditor();
    clearBinding();
}

void PlayKnob::clearBinding()
{
    attachment.reset();
    boundParam = nullptr;
    state = nullptr;
    boundId.clear();
    label.clear();
    customFormatter = {};
    repaint();
}

void PlayKnob::bindParameter(juce::AudioProcessorValueTreeState& apvts,
                             const juce::String& paramId,
                             const juce::String& labelText,
                             bool isBipolar,
                             std::function<juce::String(float)> formatter)
{
    clearBinding();
    state = &apvts;
    boundId = paramId;
    label = labelText;
    bipolar = isBipolar;
    customFormatter = std::move(formatter);

    boundParam = apvts.getParameter(paramId);
    if (boundParam == nullptr)
    {
        setEnabled(false);
        repaint();
        return;
    }

    setEnabled(true);
    normalised = boundParam->getValue();
    attachment = std::make_unique<juce::ParameterAttachment>(
        *boundParam,
        [this](float rawVal)
        {
            if (boundParam != nullptr)
            {
                normalised = boundParam->getNormalisableRange().convertTo0to1(rawVal);
                repaint();
            }
        });
    attachment->sendInitialUpdate();
    repaint();
}

void PlayKnob::setAccentColour(juce::Colour c)
{
    accentOverride = c;
    repaint();
}

void PlayKnob::setValueDisplayVisible(bool visible)
{
    showValue = visible;
    repaint();
}

juce::String PlayKnob::formattedValue() const
{
    if (boundParam == nullptr) return "--";
    const float raw = boundParam->getNormalisableRange().convertFrom0to1(normalised);
    if (customFormatter != nullptr) return customFormatter(raw);
    return boundParam->getText(normalised, 16);
}

void PlayKnob::paint(juce::Graphics& g)
{
    const auto bounds = getLocalBounds().toFloat();
    if (bounds.isEmpty()) return;

    const float labelH = 15.0f;
    const float valH = showValue ? 14.0f : 0.0f;
    const float availH = juce::jmax(20.0f, bounds.getHeight() - labelH - valH - 4.0f);
    const float size = juce::jmin(bounds.getWidth() - 8.0f, availH);
    const float cx = bounds.getCentreX();
    const float cy = 2.0f + availH * 0.5f;
    const float radius = size * 0.5f;
    const float arcRadius = radius - 2.0f;

    const auto accent = accentOverride.isTransparent() ? theme::accent : accentOverride;
    const bool enabled = isEnabled() && boundParam != nullptr;
    const auto activeCol = enabled ? accent : theme::disabled(accent);

    // Recessed background track arc
    juce::Path trackPath;
    trackPath.addCentredArc(cx, cy, arcRadius, arcRadius, 0.0f, kStartAngle, kEndAngle, true);
    g.setColour(theme::line.brighter(theme::isDark ? 0.15f : -0.05f));
    g.strokePath(trackPath, juce::PathStrokeType(3.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

    // Active value arc
    const float valueAngle = kStartAngle + kSweep * juce::jlimit(0.0f, 1.0f, normalised);
    const float originAngle = bipolar ? (kStartAngle + kSweep * 0.5f) : kStartAngle;
    if (std::abs(valueAngle - originAngle) > 0.015f)
    {
        juce::Path valPath;
        valPath.addCentredArc(cx, cy, arcRadius, arcRadius, 0.0f,
                              juce::jmin(originAngle, valueAngle),
                              juce::jmax(originAngle, valueAngle), true);
        g.setColour(activeCol);
        g.strokePath(valPath, juce::PathStrokeType(3.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }

    // Inner anodized dial cap
    const float capR = juce::jmax(8.0f, arcRadius - 5.5f);
    const auto capRect = juce::Rectangle<float>(capR * 2.0f, capR * 2.0f).withCentre({ cx, cy });
    g.setColour(theme::isDark
                    ? (dragging ? theme::selection : (hovered ? theme::hover : theme::raised))
                    : (dragging ? theme::selection : (hovered ? theme::hover : theme::panel)));
    g.fillEllipse(capRect);
    g.setColour((hovered || dragging) ? activeCol.withAlpha(0.75f) : theme::line.brighter(theme::isDark ? 0.25f : -0.08f));
    g.drawEllipse(capRect.reduced(0.5f), 1.0f);

    // Subtle pointer notch
    if (enabled)
    {
        const float px0 = cx + std::sin(valueAngle) * (capR * 0.30f);
        const float py0 = cy - std::cos(valueAngle) * (capR * 0.30f);
        const float px1 = cx + std::sin(valueAngle) * (capR * 0.84f);
        const float py1 = cy - std::cos(valueAngle) * (capR * 0.84f);
        g.setColour(dragging || hovered ? activeCol : theme::text);
        g.drawLine(px0, py0, px1, py1, 2.0f);
    }

    // Label below knob
    const float textTop = 2.0f + availH + 2.0f;
    g.setFont(fonts::font(10.0f, fonts::Weight::semiBold).withExtraKerningFactor(0.06f));
    g.setColour(enabled ? theme::muted : theme::disabled(theme::muted));
    g.drawText(label.toUpperCase(),
               juce::Rectangle<float>(bounds.getX(), textTop, bounds.getWidth(), labelH),
               juce::Justification::centred, false);

    // Value readout
    if (showValue)
    {
        g.setFont(fonts::font(11.0f, (hovered || dragging) ? fonts::Weight::semiBold : fonts::Weight::medium));
        g.setColour(enabled ? ((hovered || dragging) ? theme::text : theme::muted.brighter(theme::isDark ? 0.3f : -0.2f))
                            : theme::disabled(theme::muted));
        g.drawText(formattedValue(),
                   juce::Rectangle<float>(bounds.getX(), textTop + labelH - 1.0f, bounds.getWidth(), valH),
                   juce::Justification::centred, false);
    }
}

void PlayKnob::resized()
{
    if (inlineEditor != nullptr)
        inlineEditor->setBounds(getLocalBounds().removeFromBottom(20).reduced(2, 0));
}

void PlayKnob::mouseDown(const juce::MouseEvent& e)
{
    if (! isEnabled() || boundParam == nullptr) return;
    if (e.mods.isPopupMenu() || e.mods.isAltDown())
    {
        showInlineEditor();
        return;
    }
    dragging = true;
    dragStartNorm = normalised;
    dragStartY = e.getScreenY();
    if (attachment != nullptr) attachment->beginGesture();
    repaint();
}

void PlayKnob::mouseDrag(const juce::MouseEvent& e)
{
    if (! dragging || boundParam == nullptr || attachment == nullptr) return;
    const float dy = (float) (dragStartY - e.getScreenY());
    const float sensitivity = e.mods.isShiftDown() ? 0.0018f : 0.0065f;
    const float nextNorm = juce::jlimit(0.0f, 1.0f, dragStartNorm + dy * sensitivity);
    normalised = nextNorm;
    const float raw = boundParam->getNormalisableRange().convertFrom0to1(nextNorm);
    attachment->setValueAsPartOfGesture(raw);
    repaint();
}

void PlayKnob::mouseUp(const juce::MouseEvent&)
{
    if (! dragging) return;
    dragging = false;
    if (attachment != nullptr) attachment->endGesture();
    repaint();
}

void PlayKnob::mouseEnter(const juce::MouseEvent&)
{
    hovered = true;
    repaint();
}

void PlayKnob::mouseExit(const juce::MouseEvent&)
{
    hovered = false;
    repaint();
}

void PlayKnob::mouseDoubleClick(const juce::MouseEvent&)
{
    if (! isEnabled() || boundParam == nullptr || attachment == nullptr) return;
    const float defRaw = boundParam->getNormalisableRange().convertFrom0to1(boundParam->getDefaultValue());
    attachment->setValueAsCompleteGesture(defRaw);
    repaint();
}

void PlayKnob::mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel)
{
    if (! isEnabled() || boundParam == nullptr || attachment == nullptr) return;
    const float step = e.mods.isShiftDown() ? 0.008f : 0.035f;
    const float next = juce::jlimit(0.0f, 1.0f, normalised + wheel.deltaY * step * 2.0f);
    const float raw = boundParam->getNormalisableRange().convertFrom0to1(next);
    attachment->setValueAsCompleteGesture(raw);
    repaint();
}

void PlayKnob::showInlineEditor()
{
    if (boundParam == nullptr) return;
    dismissInlineEditor();
    inlineEditor = std::make_unique<juce::TextEditor>();
    inlineEditor->setFont(fonts::font(11.0f, fonts::Weight::medium));
    inlineEditor->setJustification(juce::Justification::centred);
    inlineEditor->setColour(juce::TextEditor::backgroundColourId, theme::table);
    inlineEditor->setColour(juce::TextEditor::textColourId, theme::text);
    inlineEditor->setColour(juce::TextEditor::outlineColourId, theme::accent);
    inlineEditor->setColour(juce::TextEditor::focusedOutlineColourId, theme::accent);
    const float raw = boundParam->getNormalisableRange().convertFrom0to1(normalised);
    inlineEditor->setText(juce::String(raw, 2), false);
    inlineEditor->selectAll();
    inlineEditor->onReturnKey = [this] { commitInlineEditor(); };
    inlineEditor->onEscapeKey = [this] { dismissInlineEditor(); };
    inlineEditor->onFocusLost = [this] { dismissInlineEditor(); };
    addAndMakeVisible(*inlineEditor);
    resized();
    inlineEditor->grabKeyboardFocus();
}

void PlayKnob::commitInlineEditor()
{
    if (inlineEditor == nullptr || boundParam == nullptr || attachment == nullptr) return;
    const float val = inlineEditor->getText().trim().getFloatValue();
    const auto& range = boundParam->getNormalisableRange();
    const float clamped = juce::jlimit(range.start, range.end, val);
    attachment->setValueAsCompleteGesture(clamped);
    dismissInlineEditor();
}

void PlayKnob::dismissInlineEditor()
{
    if (inlineEditor != nullptr)
    {
        removeChildComponent(inlineEditor.get());
        inlineEditor.reset();
        repaint();
    }
}

} // namespace sonicator::play
