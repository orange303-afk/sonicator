#include "PlaySegmentedBar.h"
#include "ui/shell/AppFonts.h"
#include "ui/shell/DesignTokens.h"
#include "ui/shell/Theme.h"

namespace sonicator::play {

PlaySegmentedBar::PlaySegmentedBar()
{
    setMouseCursor(juce::MouseCursor::PointingHandCursor);
}

void PlaySegmentedBar::setItems(const juce::StringArray& labels)
{
    items = labels;
    selected = juce::jlimit(0, juce::jmax(0, items.size() - 1), selected);
    repaint();
}

void PlaySegmentedBar::setSelectedIndex(int index, bool notify)
{
    const int clamped = juce::jlimit(0, juce::jmax(0, items.size() - 1), index);
    if (clamped == selected && ! notify) return;
    selected = clamped;
    repaint();
    if (notify && onSelect != nullptr) onSelect(selected);
}

void PlaySegmentedBar::setReadOnlyBadge(const juce::String& badgeText)
{
    badge = badgeText;
    setMouseCursor(juce::MouseCursor::NormalCursor);
    repaint();
}

void PlaySegmentedBar::clearReadOnlyBadge()
{
    if (badge.isEmpty()) return;
    badge.clear();
    setMouseCursor(juce::MouseCursor::PointingHandCursor);
    repaint();
}

int PlaySegmentedBar::indexAt(juce::Point<int> p) const
{
    if (badge.isNotEmpty() || items.isEmpty()) return -1;
    const auto inner = getLocalBounds().reduced(3);
    if (! inner.contains(p)) return -1;
    const float segW = (float) inner.getWidth() / (float) items.size();
    return juce::jlimit(0, items.size() - 1, (int) ((float) (p.x - inner.getX()) / segW));
}

void PlaySegmentedBar::paint(juce::Graphics& g)
{
    const auto outer = getLocalBounds().toFloat();
    g.setColour(theme::table);
    g.fillRoundedRectangle(outer, 9.0f);
    g.setColour(theme::line);
    g.drawRoundedRectangle(outer.reduced(0.5f), 9.0f, 1.0f);

    if (badge.isNotEmpty())
    {
        const auto inner = outer.reduced(3.0f);
        g.setColour(theme::raised);
        g.fillRoundedRectangle(inner, 6.5f);
        g.setColour(theme::accent);
        g.fillRoundedRectangle(inner.getX() + 14.0f, inner.getBottom() - 2.5f,
                               juce::jmax(16.0f, inner.getWidth() - 28.0f), 2.0f, 1.0f);
        g.setColour(theme::text);
        g.setFont(fonts::font(12.5f, fonts::Weight::semiBold));
        g.drawText(badge, inner, juce::Justification::centred, false);
        return;
    }

    if (items.isEmpty()) return;
    const auto inner = outer.reduced(3.0f);
    const float segW = inner.getWidth() / (float) items.size();
    for (int i = 0; i < items.size(); ++i)
    {
        const auto seg = juce::Rectangle<float>(inner.getX() + segW * (float) i, inner.getY(),
                                                segW, inner.getHeight());
        const bool isActive = (i == selected);
        const bool isHover = (i == hovered && ! isActive);
        if (isActive)
        {
            g.setColour(theme::raised);
            g.fillRoundedRectangle(seg.reduced(1.0f, 0.0f), 6.5f);
            g.setColour(theme::line.brighter(theme::isDark ? 0.28f : -0.10f));
            g.drawRoundedRectangle(seg.reduced(1.5f, 0.5f), 6.0f, 1.0f);
            g.setColour(theme::accent);
            g.fillRoundedRectangle(seg.getX() + seg.getWidth() * 0.26f, seg.getBottom() - 2.5f,
                                   seg.getWidth() * 0.48f, 2.0f, 1.0f);
        }
        else if (isHover)
        {
            g.setColour(theme::hover.withAlpha(0.45f));
            g.fillRoundedRectangle(seg.reduced(1.0f, 0.0f), 6.5f);
        }
        g.setFont(fonts::font(segW < 55.0f ? 11.2f : 12.5f, isActive ? fonts::Weight::semiBold : fonts::Weight::medium));
        g.setColour(isActive ? theme::text : (isHover ? theme::text.withAlpha(0.9f) : theme::muted));
        g.drawText(items[i], seg, juce::Justification::centred, false);
    }
}

void PlaySegmentedBar::mouseDown(const juce::MouseEvent& e)
{
    const int idx = indexAt(e.getPosition());
    if (idx >= 0) setSelectedIndex(idx, true);
}

void PlaySegmentedBar::mouseMove(const juce::MouseEvent& e)
{
    const int idx = indexAt(e.getPosition());
    if (idx != hovered)
    {
        hovered = idx;
        repaint();
    }
}

void PlaySegmentedBar::mouseExit(const juce::MouseEvent&)
{
    if (hovered != -1)
    {
        hovered = -1;
        repaint();
    }
}

} // namespace sonicator::play
