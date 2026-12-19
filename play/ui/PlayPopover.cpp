#include "PlayPopover.h"
#include "ui/shell/AppFonts.h"
#include "ui/shell/DesignTokens.h"
#include "ui/shell/Theme.h"

namespace sonicator::play {

PlayPopoverOverlay::PlayPopoverOverlay()
{
    setWantsKeyboardFocus(true);
    setVisible(false);
}

void PlayPopoverOverlay::show(std::unique_ptr<juce::Component> content,
                              juce::Rectangle<int> anchorBounds,
                              int desiredWidth,
                              int desiredHeight,
                              bool centered)
{
    dismiss();
    body = std::move(content);
    anchor = anchorBounds;
    reqW = desiredWidth;
    reqH = desiredHeight;
    centreMode = centered;
    if (body != nullptr)
    {
        addAndMakeVisible(*body);
        setVisible(true);
        toFront(true);
        resized();
        body->grabKeyboardFocus();
        repaint();
    }
}

void PlayPopoverOverlay::dismiss()
{
    if (body != nullptr)
    {
        removeChildComponent(body.get());
        body.reset();
    }
    if (isVisible())
    {
        setVisible(false);
        if (onDismissed != nullptr) onDismissed();
    }
}

void PlayPopoverOverlay::paint(juce::Graphics& g)
{
    if (body == nullptr) return;
    g.fillAll(juce::Colours::black.withAlpha(theme::isDark ? 0.36f : 0.16f));

    // Soft layered elevation shadow (no harsh border glow).
    for (int i = 3; i >= 1; --i)
    {
        const float spread = (float) i * 4.0f;
        g.setColour(juce::Colours::black.withAlpha(theme::isDark ? 0.12f : 0.05f));
        g.fillRoundedRectangle(cardBounds.toFloat().expanded(spread, spread * 0.8f).translated(0.0f, (float) i * 1.5f),
                               studio::dialogRadius + spread * 0.4f);
    }

    const auto card = cardBounds.toFloat();
    g.setColour(theme::panel);
    g.fillRoundedRectangle(card, studio::panelRadius);
    g.setColour(theme::line.brighter(theme::isDark ? 0.25f : -0.08f));
    g.drawRoundedRectangle(card.reduced(0.5f), studio::panelRadius, 1.0f);
}

void PlayPopoverOverlay::resized()
{
    if (body == nullptr) return;
    const auto area = getLocalBounds().reduced(12);
    const int w = juce::jmin(reqW, area.getWidth());
    const int h = juce::jmin(reqH, area.getHeight());
    if (centreMode)
    {
        cardBounds = juce::Rectangle<int>(w, h).withCentre(area.getCentre());
    }
    else
    {
        int x = anchor.getX();
        int y = anchor.getBottom() + 6;
        if (y + h > area.getBottom()) y = anchor.getY() - h - 6;
        x = juce::jlimit(area.getX(), juce::jmax(area.getX(), area.getRight() - w), x);
        y = juce::jlimit(area.getY(), juce::jmax(area.getY(), area.getBottom() - h), y);
        cardBounds = { x, y, w, h };
    }
    body->setBounds(cardBounds.reduced(1));
}

void PlayPopoverOverlay::mouseDown(const juce::MouseEvent& e)
{
    if (! cardBounds.contains(e.getPosition()))
        dismiss();
}

bool PlayPopoverOverlay::keyPressed(const juce::KeyPress& key)
{
    if (key == juce::KeyPress::escapeKey)
    {
        dismiss();
        return true;
    }
    return false;
}

PlayPickerList::PlayPickerList(const juce::String& titleText,
                               const juce::StringArray& optionLabels,
                               int selectedIdx,
                               std::function<void(int)> onPick)
    : title(titleText), options(optionLabels), selected(selectedIdx), hovered(selectedIdx),
      callback(std::move(onPick))
{
    setWantsKeyboardFocus(true);
    setMouseCursor(juce::MouseCursor::PointingHandCursor);
}

int PlayPickerList::rowAt(int y) const
{
    if (y < headerH) return -1;
    const int idx = (y - headerH + scrollY) / rowH;
    return (idx >= 0 && idx < options.size()) ? idx : -1;
}

void PlayPickerList::paint(juce::Graphics& g)
{
    const auto bounds = getLocalBounds();
    g.setFont(fonts::font(10.0f, fonts::Weight::semiBold).withExtraKerningFactor(0.10f));
    g.setColour(theme::muted);
    g.drawText(title.toUpperCase(), juce::Rectangle<int>(12, 0, bounds.getWidth() - 24, headerH),
               juce::Justification::centredLeft, false);
    g.setColour(theme::line);
    g.drawHorizontalLine(headerH - 1, 8.0f, (float) bounds.getWidth() - 8.0f);

    g.saveState();
    g.reduceClipRegion(0, headerH, bounds.getWidth(), bounds.getHeight() - headerH);
    for (int i = 0; i < options.size(); ++i)
    {
        const int y = headerH + i * rowH - scrollY;
        if (y + rowH < headerH || y > bounds.getHeight()) continue;
        const auto row = juce::Rectangle<int>(6, y + 1, bounds.getWidth() - 12, rowH - 2).toFloat();
        const bool isSel = (i == selected);
        const bool isHov = (i == hovered);
        if (isHov)
        {
            g.setColour(theme::hover);
            g.fillRoundedRectangle(row, 6.0f);
        }
        else if (isSel)
        {
            g.setColour(theme::selection.withAlpha(0.65f));
            g.fillRoundedRectangle(row, 6.0f);
        }
        if (isSel)
        {
            g.setColour(theme::accent);
            g.fillEllipse(row.getX() + 9.0f, row.getCentreY() - 2.5f, 5.0f, 5.0f);
        }
        g.setFont(fonts::font(12.5f, isSel ? fonts::Weight::semiBold : fonts::Weight::regular));
        g.setColour(isSel ? theme::text : (isHov ? theme::text : theme::muted.brighter(theme::isDark ? 0.35f : -0.2f)));
        g.drawText(options[i], row.withTrimmedLeft(22.0f).withTrimmedRight(8.0f),
                   juce::Justification::centredLeft, true);
    }
    g.restoreState();
}

void PlayPickerList::mouseMove(const juce::MouseEvent& e)
{
    const int idx = rowAt(e.y);
    if (idx != hovered) { hovered = idx; repaint(); }
}

void PlayPickerList::mouseExit(const juce::MouseEvent&)
{
    if (hovered != -1) { hovered = -1; repaint(); }
}

void PlayPickerList::mouseDown(const juce::MouseEvent& e)
{
    const int idx = rowAt(e.y);
    if (idx >= 0 && callback != nullptr)
        callback(idx);
}

void PlayPickerList::mouseWheelMove(const juce::MouseEvent&, const juce::MouseWheelDetails& wheel)
{
    const int maxScroll = juce::jmax(0, options.size() * rowH - (getHeight() - headerH));
    scrollY = juce::jlimit(0, maxScroll, scrollY - juce::roundToInt(wheel.deltaY * 72.0f));
    repaint();
}

bool PlayPickerList::keyPressed(const juce::KeyPress& key)
{
    if (key == juce::KeyPress::downKey)
    {
        hovered = juce::jlimit(0, juce::jmax(0, options.size() - 1), hovered + 1);
        repaint();
        return true;
    }
    if (key == juce::KeyPress::upKey)
    {
        hovered = juce::jlimit(0, juce::jmax(0, options.size() - 1), hovered - 1);
        repaint();
        return true;
    }
    if (key == juce::KeyPress::returnKey && hovered >= 0 && callback != nullptr)
    {
        callback(hovered);
        return true;
    }
    return false;
}

} // namespace sonicator::play
