#pragma once
#include "StudioControls.h"
#include "core/settings/AppSettings.h"
#include <juce_gui_basics/juce_gui_basics.h>
namespace sonicator::theme {
// Flat dark surfaces. No gradients, glows, shadows or translucent glass.
inline juce::Colour background { 0xff17181a }, panel { 0xff202124 }, raised { 0xff303236 };
inline juce::Colour hover { 0xff3a3c40 }, selection { 0xff484b50 };
inline juce::Colour table { 0xff131416 }, rowAlternate { 0xff191a1d };
inline juce::Colour text { 0xffeeeef0 }, muted { 0xffa3a5a9 };
inline juce::Colour line { 0xff34363a }, accent { 0xfff39a43 };
// Destructive actions and explicit risk warnings, including Unlimited analysis.
inline juce::Colour danger { 0xffe05a5a };
// Spectrum heat map, quiet to loud. The theme owns the ramp so the preview card stays readable
// in both variants; the renderer only asks for a colour by level and never picks its own.
inline juce::Colour spectroLow { 0xff0c0c10 }, spectroMid { 0xffa83d16 }, spectroHigh { 0xffffe3b8 };
inline juce::Colour spectrogramColour(float level)
{
    const auto t = juce::jlimit(0.0f, 1.0f, level);
    return t < 0.6f ? spectroLow.interpolatedWith(spectroMid, t / 0.6f)
                    : spectroMid.interpolatedWith(spectroHigh, (t - 0.6f) / 0.4f);
}
inline bool isDark = true;

inline bool systemPrefersDark()
{
    return juce::Desktop::getInstance().isDarkModeActive();
}
inline void apply(ThemeMode mode)
{
    isDark = mode == ThemeMode::Dark || (mode == ThemeMode::System && systemPrefersDark());
    if (isDark)
    {
        background = juce::Colour(0xff17181a); panel = juce::Colour(0xff202124); raised = juce::Colour(0xff303236);
        hover = juce::Colour(0xff3a3c40); selection = juce::Colour(0xff484b50);
        table = juce::Colour(0xff131416); rowAlternate = juce::Colour(0xff191a1d);
        text = juce::Colour(0xffeeeef0); muted = juce::Colour(0xffa3a5a9);
        line = juce::Colour(0xff34363a); accent = juce::Colour(0xfff39a43);
        danger = juce::Colour(0xffe05a5a);
        spectroLow = juce::Colour(0xff0c0c10);
        spectroMid = juce::Colour(0xffa83d16);
        spectroHigh = juce::Colour(0xffffe3b8);
    }
    else
    {
        background = juce::Colour(0xffeef0f2); panel = juce::Colour(0xfff8f9fa); raised = juce::Colour(0xffe4e6e9);
        hover = juce::Colour(0xffd9dbdf); selection = juce::Colour(0xffcfd2d7);
        table = juce::Colour(0xfffbfbfc); rowAlternate = juce::Colour(0xfff3f4f6);
        text = juce::Colour(0xff1a1b1d); muted = juce::Colour(0xff63666a);
        line = juce::Colour(0xffd4d7db); accent = juce::Colour(0xffc2611c);
        danger = juce::Colour(0xffb3261e);
        // On a light card the quiet end has to be the surface and the loud end the ink, or the
        // whole map reads as one dark block.
        spectroLow = juce::Colour(0xfffbfbfc);
        spectroMid = juce::Colour(0xffd9812f);
        spectroHigh = juce::Colour(0xff3a1106);
    }
}
// Tag colours are chosen for dots and borders; their label needs extra contrast on light panels.
inline juce::Colour tagText(juce::Colour tagColour)
{
    return isDark ? tagColour.brighter(0.55f) : tagColour.darker(0.42f);
}
inline juce::Colour disabled(juce::Colour colour)
{
    return colour.interpolatedWith(background, 0.55f);
}
}
namespace sonicator {
class SonicatorLookAndFeel final : public juce::LookAndFeel_V4
{
public:
    SonicatorLookAndFeel() { refreshColours(); }

    void refreshColours()
    {
        setColour(juce::ResizableWindow::backgroundColourId,theme::background);
        setColour(juce::TextButton::buttonColourId,theme::raised);
        setColour(juce::TextButton::buttonOnColourId,theme::selection);
        setColour(juce::TextButton::textColourOffId,theme::text);
        setColour(juce::TextButton::textColourOnId,theme::text);
        setColour(juce::Label::textColourId,theme::text);
        setColour(juce::TextEditor::backgroundColourId,theme::panel);
        setColour(juce::TextEditor::textColourId,theme::text);
        setColour(juce::TextEditor::outlineColourId,theme::line);
        setColour(juce::TextEditor::focusedOutlineColourId,theme::line.brighter(theme::isDark ? 0.55f : 0.2f));
        setColour(juce::TextEditor::highlightColourId,theme::accent.withAlpha(0.25f));
        setColour(juce::TextEditor::highlightedTextColourId,theme::text);
        setColour(juce::CaretComponent::caretColourId,theme::text);
        setColour(juce::Slider::thumbColourId,theme::text);
        setColour(juce::Slider::trackColourId,theme::muted);
        setColour(juce::Slider::backgroundColourId,theme::line);
        setColour(juce::Slider::textBoxTextColourId,theme::text);
        setColour(juce::Slider::textBoxBackgroundColourId,theme::panel);
        setColour(juce::Slider::textBoxOutlineColourId,theme::line);
        setColour(juce::Slider::textBoxHighlightColourId,theme::accent.withAlpha(0.25f));
        setColour(juce::ToggleButton::textColourId,theme::text);
        setColour(juce::ToggleButton::tickColourId,theme::text);
        setColour(juce::ToggleButton::tickDisabledColourId,theme::line);
        setColour(juce::TableHeaderComponent::backgroundColourId,theme::table);
        setColour(juce::TableHeaderComponent::textColourId,theme::muted);
        setColour(juce::TableHeaderComponent::outlineColourId,theme::line);
        setColour(juce::TableHeaderComponent::highlightColourId,theme::hover);
        setColour(juce::ListBox::backgroundColourId,theme::table);
        setColour(juce::ListBox::outlineColourId,juce::Colours::transparentBlack);
        setColour(juce::ListBox::textColourId,theme::text);
        setColour(juce::TreeView::backgroundColourId,theme::panel);
        setColour(juce::TreeView::linesColourId,theme::line);
        setColour(juce::TreeView::selectedItemBackgroundColourId,theme::selection);
        setColour(juce::PopupMenu::backgroundColourId,theme::panel);
        setColour(juce::PopupMenu::textColourId,theme::text);
        setColour(juce::PopupMenu::headerTextColourId,theme::muted);
        setColour(juce::PopupMenu::highlightedBackgroundColourId,theme::selection);
        setColour(juce::PopupMenu::highlightedTextColourId,theme::text);
        setColour(juce::ComboBox::backgroundColourId,theme::panel);
        setColour(juce::ComboBox::textColourId,theme::text);
        setColour(juce::ComboBox::outlineColourId,theme::line);
        setColour(juce::ComboBox::arrowColourId,theme::muted);
        setColour(juce::ComboBox::focusedOutlineColourId,theme::line.brighter(theme::isDark ? 0.55f : 0.2f));
        setColour(juce::AlertWindow::backgroundColourId,theme::panel);
        setColour(juce::AlertWindow::textColourId,theme::text);
        setColour(juce::AlertWindow::outlineColourId,theme::line);
        setColour(juce::GroupComponent::outlineColourId,theme::line);
        setColour(juce::GroupComponent::textColourId,theme::muted);
        setColour(juce::TabbedComponent::backgroundColourId,theme::panel);
        setColour(juce::TabbedComponent::outlineColourId,theme::line);
        setColour(juce::TabbedButtonBar::tabOutlineColourId,theme::line);
        setColour(juce::TabbedButtonBar::frontOutlineColourId,theme::line);
        setColour(juce::TabbedButtonBar::tabTextColourId,theme::muted);
        setColour(juce::TabbedButtonBar::frontTextColourId,theme::text);
        setColour(juce::ProgressBar::backgroundColourId,theme::table);
        setColour(juce::ProgressBar::foregroundColourId,theme::accent);
        setColour(juce::ScrollBar::thumbColourId,theme::raised);
        setColour(juce::ScrollBar::trackColourId,theme::background);
        setColour(juce::HyperlinkButton::textColourId,theme::accent);
        setColour(juce::TooltipWindow::backgroundColourId,theme::panel);
        setColour(juce::TooltipWindow::textColourId,theme::text);
        setColour(juce::TooltipWindow::outlineColourId,theme::line);
    }

    juce::Font getTextButtonFont(juce::TextButton&, int) override
    {
        // Medium, not Bold: Manrope Bold at button size reads as a headline.
        return fonts::font(13.0f, fonts::Weight::medium);
    }

    juce::Font getAlertWindowTitleFont() override
    {
        return fonts::font(16.0f, fonts::Weight::semiBold);
    }
    juce::Font getAlertWindowMessageFont() override
    {
        return fonts::font(12.5f);
    }
    juce::Font getAlertWindowFont() override
    {
        return fonts::font(12.0f);
    }
    int getAlertWindowButtonHeight() override { return 32; }

    void drawAlertBox(juce::Graphics& g, juce::AlertWindow& alert,
                      const juce::Rectangle<int>&, juce::TextLayout& textLayout) override
    {
        const float cornerSize = studio::dialogRadius;
        const auto bounds = alert.getLocalBounds().toFloat();

        g.setColour(theme::panel);
        g.fillRoundedRectangle(bounds, cornerSize);
        g.setColour(theme::line);
        g.drawRoundedRectangle(bounds.reduced(0.5f), cornerSize, 1.0f);

        int iconSpaceUsed = 0;
        if (alert.getAlertType() != juce::MessageBoxIconType::NoIcon)
        {
            const auto iconBounds = juce::Rectangle<float>(20.0f, 22.0f, 32.0f, 32.0f);
            juce::Colour iconColour = theme::accent;
            juce::String symbol = "?";

            if (alert.getAlertType() == juce::MessageBoxIconType::WarningIcon)
            {
                iconColour = theme::isDark ? juce::Colour(0xffe05a5a) : juce::Colour(0xffb3261e);
                symbol = "!";
            }
            else if (alert.getAlertType() == juce::MessageBoxIconType::InfoIcon)
            {
                iconColour = theme::accent;
                symbol = "i";
            }

            g.setColour(iconColour.withAlpha(theme::isDark ? 0.18f : 0.12f));
            g.fillEllipse(iconBounds);
            g.setColour(iconColour);
            g.drawEllipse(iconBounds, 1.5f);
            g.setFont(fonts::font(17.0f, fonts::Weight::semiBold));
            g.drawText(symbol, iconBounds, juce::Justification::centred, false);

            iconSpaceUsed = 44;
        }

        g.setColour(theme::text);
        const auto textBounds = juce::Rectangle<float>(
            (float) (20 + iconSpaceUsed),
            20.0f,
            (float) (alert.getWidth() - (36 + iconSpaceUsed)),
            (float) (alert.getHeight() - getAlertWindowButtonHeight() - 28)
        );
        textLayout.draw(g, textBounds);
    }

    class DocumentButton final : public juce::Button
    {
    public:
        explicit DocumentButton(int type) : juce::Button({}), buttonType(type)
        {
            setWantsKeyboardFocus(false);
            setMouseClickGrabsKeyboardFocus(false);
        }
        void paintButton(juce::Graphics& g, bool highlighted, bool down) override
        {
            const auto area = getLocalBounds().toFloat().reduced(6.0f);
            if (buttonType == juce::DocumentWindow::closeButton)
            {
                // The same raised rounded button and multiplication-sign glyph as the search
                // field's clear control, so every in-app close cross looks identical.
                const auto buttonArea = getLocalBounds().toFloat().reduced(1.0f);
                g.setColour(down ? theme::selection : (highlighted ? theme::hover : theme::raised));
                g.fillRoundedRectangle(buttonArea, 7.0f);
                g.setColour(theme::text);
                g.setFont(fonts::font(13.0f));
                g.drawText(juce::String::charToString(0x00d7), getLocalBounds(),
                           juce::Justification::centred, false);
            }
            else
            {
                g.setColour(highlighted || down ? theme::hover : theme::raised);
                g.fillEllipse(area);
                g.setColour(theme::muted);
                const auto glyph = area.reduced(4.5f);
                if (buttonType == juce::DocumentWindow::minimiseButton)
                    g.drawLine(glyph.getX(), glyph.getCentreY(), glyph.getRight(), glyph.getCentreY(), 1.2f);
                else
                    g.drawRect(glyph, 1.2f);
            }
        }
    private:
        int buttonType;
    };
    juce::Button* createDocumentWindowButton(int buttonType) override
    {
        return new DocumentButton(buttonType);
    }
    void drawDocumentWindowTitleBar(juce::DocumentWindow& window, juce::Graphics& g,
                                    int width, int height, int titleSpaceX, int titleSpaceW,
                                    const juce::Image* icon, bool drawTitleTextOnLeft) override
    {
        g.fillAll(theme::panel);
        g.setColour(theme::line);
        g.drawHorizontalLine(height - 1, 0.0f, (float) width);
        if (icon != nullptr && icon->isValid())
            g.drawImageWithin(*icon, 8, 0, height, height, juce::RectanglePlacement::centred);
        g.setColour(theme::text);
        g.setFont(fonts::font(13.0f, fonts::Weight::semiBold));
        g.drawFittedText(window.getName(), titleSpaceX, 0, titleSpaceW, height,
                         drawTitleTextOnLeft ? juce::Justification::centredLeft
                                             : juce::Justification::centred, 1);
    }

    void drawButtonBackground(juce::Graphics& g, juce::Button& button, const juce::Colour&,
                              bool highlighted, bool down) override
    {
        // Two Studio surfaces come before the ordinary button: the accent disc of the preview
        // transport and the filter pill. Both are chosen by a property, so the control keeps its
        // JUCE type, its text and its callbacks.
        if ((bool) button.getProperties().getWithDefault(studio::properties::circle, false))
        {
            const auto area = button.getLocalBounds().toFloat().reduced(1.0f);
            const float diameter = juce::jmin(area.getWidth(), area.getHeight());
            const auto disc = juce::Rectangle<float>(diameter, diameter).withCentre(area.getCentre());
            auto colour = button.isEnabled() ? theme::accent : theme::disabled(theme::accent);
            if (button.isEnabled() && down) colour = colour.darker(0.10f);
            else if (button.isEnabled() && highlighted) colour = colour.brighter(0.06f);
            g.setColour(colour);
            g.fillEllipse(disc);
            if (button.hasKeyboardFocus(true) && button.isEnabled())
            {
                g.setColour(theme::text.withAlpha(0.65f));
                g.drawEllipse(disc.reduced(1.5f), 1.0f);
            }
            return;
        }
        if (studio::chipStyle(button) > 0)
        {
            paintChip(g, button.getLocalBounds().toFloat(), button.getToggleState(),
                      button.isEnabled(), highlighted, down);
            if (button.hasKeyboardFocus(true) && button.isEnabled())
            {
                g.setColour(theme::muted.withAlpha(0.55f));
                g.drawRoundedRectangle(button.getLocalBounds().toFloat().reduced(1.5f),
                                       (float) studio::chipRadius - 1.0f, 1.0f);
            }
            return;
        }

        // Colour ids let a surface (the Settings navigation) use the same control with a quieter
        // resting state than a toolbar button, without a second LookAndFeel.
        auto base = button.findColour(button.getToggleState() ? juce::TextButton::buttonOnColourId
                                                              : juce::TextButton::buttonColourId);
        if (down) base = button.findColour(juce::TextButton::buttonOnColourId);
        else if (highlighted) base = button.getToggleState()
            ? button.findColour(juce::TextButton::buttonOnColourId).brighter(0.08f)
            : button.findColour(juce::TextButton::buttonColourId).brighter(0.10f);
        if (! button.isEnabled()) base = theme::disabled(base);

        g.setColour(base);
        g.fillRoundedRectangle(button.getLocalBounds().toFloat().reduced(0.5f), 7.0f);

        if (button.hasKeyboardFocus(true) && button.isEnabled())
        {
            g.setColour(theme::muted.withAlpha(0.55f));
            g.drawRoundedRectangle(button.getLocalBounds().toFloat().reduced(1.5f), 6.0f, 1.0f);
        }
    }

    // The pill every chip shares: a surface, its border, and the tick box a CheckChip adds.
    static void paintChip(juce::Graphics& g, juce::Rectangle<float> area, bool on, bool enabled,
                          bool highlighted, bool down)
    {
        auto fill = on ? theme::selection : theme::panel;
        if (! enabled) fill = theme::disabled(fill);
        else if (down) fill = on ? theme::selection.darker(0.08f) : theme::hover;
        else if (highlighted) fill = on ? theme::selection.brighter(0.06f) : theme::hover;
        const float radius = juce::jmin((float) studio::chipRadius, area.getHeight() / 2.0f);
        g.setColour(fill);
        g.fillRoundedRectangle(area.reduced(0.5f), radius);
        g.setColour(enabled ? theme::line : theme::line.withAlpha(0.5f));
        g.drawRoundedRectangle(area.reduced(0.5f), radius, 1.0f);
    }

    void drawPopupMenuItem(juce::Graphics& g, const juce::Rectangle<int>& area, bool separator,
                           bool active, bool highlighted, bool ticked, bool subMenu,
                           const juce::String& text, const juce::String& shortcut,
                           const juce::Drawable* icon, const juce::Colour* colour) override
    {
        // JUCE otherwise replaces a warning's explicit red with normal text on hover.
        const bool risk = active && highlighted && colour != nullptr && *colour == theme::danger;
        const auto red = juce::Colour(theme::isDark ? 0xffffaaa5 : 0xff921b15);
        if (risk)
        {
            g.setColour(theme::selection);
            g.fillRect(area.reduced(1));
        }
        LookAndFeel_V4::drawPopupMenuItem(g, area, separator, active, highlighted && !risk,
                                          ticked, subMenu, text, shortcut, icon, risk ? &red : colour);
    }

    void drawButtonText(juce::Graphics& g, juce::TextButton& button, bool, bool) override
    {
        // An icon button draws its icon and never its text; the text stays as the accessible name.
        const int iconIndex = studio::iconProperty(button);
        if (iconIndex >= 0)
        {
            const auto bounds = button.getLocalBounds().toFloat();
            const float side = juce::jmin(bounds.getWidth(), bounds.getHeight()) * 0.42f;
            const auto glyph = juce::Rectangle<float>(side, side).withCentre(bounds.getCentre());
            g.setColour(button.isEnabled() ? theme::text : theme::muted);
            drawActionIcon(g, (ActionIcon) iconIndex, glyph, 1.5f);
            return;
        }

        if (studio::chipStyle(button) > 0)
        {
            const auto on = button.getToggleState();
            const int pad = studio::isCompactChip(button) ? 6 : studio::spacing;
            auto area = button.getLocalBounds().reduced(pad, 0);
            const int trailing = (int) button.getProperties().getWithDefault(studio::properties::trailingIcon, -1);
            if (trailing >= 0)
            {
                const auto glyph = juce::Rectangle<float>(12.0f, 12.0f)
                    .withCentre({ (float) button.getLocalBounds().getRight() - 14.0f,
                                  (float) button.getLocalBounds().getCentreY() });
                g.setColour(button.isEnabled() ? (on ? theme::text : theme::muted) : theme::muted);
                drawActionIcon(g, (ActionIcon) trailing, glyph, 1.4f);
                area.removeFromRight(14);
            }
            g.setFont(studio::controlFont());
            g.setColour(! button.isEnabled() ? theme::muted
                                             : (on ? theme::text : theme::muted));
            g.drawFittedText(button.getButtonText(), area,
                             trailing >= 0 ? juce::Justification::centredLeft
                                           : juce::Justification::centred, 1);
            return;
        }

        g.setFont(getTextButtonFont(button, button.getHeight()));
        const bool risk = button.getProperties().getWithDefault("riskWarning", false);
        g.setColour(button.isEnabled() ? (risk ? theme::danger : theme::text) : theme::muted);
        // A list-style surface (the Settings navigation) opts into left aligned labels.
        const bool leftAligned = (bool) button.getProperties().getWithDefault("leftAligned", false);
        g.drawFittedText(button.getButtonText(),
                         button.getLocalBounds().reduced(leftAligned ? 14 : 8, 0),
                         leftAligned ? juce::Justification::centredLeft : juce::Justification::centred, 1);
    }

    void drawToggleButton(juce::Graphics& g, juce::ToggleButton& button, bool highlighted, bool down) override
    {
        if (studio::isCheckChip(button))
        {
            const auto area = button.getLocalBounds().toFloat();
            paintChip(g, area, button.getToggleState(), button.isEnabled(), highlighted, down);
            const bool on = button.getToggleState();
            const float box = area.getHeight() >= 28.0f ? 10.0f : 9.0f;
            const auto boxArea = juce::Rectangle<float>(box, box)
                .withCentre({ area.getX() + 14.0f, area.getCentreY() });
            if (on)
            {
                g.setColour(button.isEnabled() ? theme::text : theme::disabled(theme::text));
                g.fillRoundedRectangle(boxArea, 2.0f);
                auto tick = getTickShape(0.62f);
                g.setColour(theme::selection);
                g.fillPath(tick, tick.getTransformToScaleToFit(boxArea.reduced(2.0f, 2.5f), false));
            }
            else
            {
                g.setColour(theme::muted);
                g.drawRoundedRectangle(boxArea.reduced(0.5f), 2.0f, 1.0f);
            }
            g.setFont(studio::controlFont());
            g.setColour(! button.isEnabled() ? theme::muted : (on ? theme::text : theme::muted));
            g.drawFittedText(button.getButtonText(),
                             button.getLocalBounds().withTrimmedLeft(24).withTrimmedRight(10),
                             juce::Justification::centredLeft, 1);
            if (button.hasKeyboardFocus(true) && button.isEnabled())
            {
                g.setColour(theme::muted.withAlpha(0.55f));
                g.drawRoundedRectangle(area.reduced(1.5f), (float) studio::chipRadius - 1.0f, 1.0f);
            }
            return;
        }

        juce::ignoreUnused(down);
        const float box = 14.0f;
        const auto area = button.getLocalBounds().toFloat();
        const auto boxArea = juce::Rectangle<float>(area.getX() + 2.0f, area.getCentreY() - box / 2.0f, box, box);
        const auto on = button.getToggleState();

        g.setColour(on ? theme::text : theme::table);
        g.fillRoundedRectangle(boxArea, 3.0f);
        g.setColour(on ? theme::text : (highlighted ? theme::muted : theme::line));
        g.drawRoundedRectangle(boxArea.reduced(0.5f), 3.0f, 1.0f);

        if (on)
        {
            auto tick = getTickShape(0.62f);
            g.setColour(theme::table);
            g.fillPath(tick, tick.getTransformToScaleToFit(boxArea.reduced(3.0f, 3.5f), false));
        }

        g.setFont(fonts::font(12.5f));
        g.setColour(button.isEnabled() ? theme::text : theme::muted);
        g.drawFittedText(button.getButtonText(),
                         button.getLocalBounds().withTrimmedLeft(juce::roundToInt(boxArea.getRight()) + 6)
                             .withTrimmedRight(2),
                         juce::Justification::centredLeft, 1);
    }

    void drawLinearSlider(juce::Graphics& g, int x, int y, int width, int height,
                          float sliderPos, float minSliderPos, float maxSliderPos,
                          juce::Slider::SliderStyle style, juce::Slider& slider) override
    {
        if (style != juce::Slider::LinearHorizontal)
        {
            juce::LookAndFeel_V4::drawLinearSlider(g, x, y, width, height, sliderPos,
                                                   minSliderPos, maxSliderPos, style, slider);
            return;
        }

        const auto bounds = juce::Rectangle<float>((float) x, (float) y, (float) width, (float) height);
        const float trackY = bounds.getCentreY();
        const float left = bounds.getX() + 5.0f, right = bounds.getRight() - 5.0f;
        const juce::Rectangle<float> track(left, trackY - 2.0f, juce::jmax(1.0f, right - left), 4.0f);

        g.setColour(theme::line);
        g.fillRoundedRectangle(track, 2.0f);
        g.setColour(slider.isEnabled() ? theme::muted : theme::disabled(theme::muted));
        g.fillRoundedRectangle(track.withRight(juce::jlimit(track.getX(), track.getRight(), sliderPos)), 2.0f);

        const float thumb = 10.0f;
        g.setColour(slider.isEnabled() ? theme::text : theme::muted);
        g.fillEllipse(sliderPos - thumb / 2.0f, trackY - thumb / 2.0f, thumb, thumb);
    }

    void drawComboBox(juce::Graphics& g, int width, int height, bool,
                      int, int, int, int, juce::ComboBox& box) override
    {
        const auto bounds = juce::Rectangle<float>(0.5f, 0.5f, (float) width - 1.0f, (float) height - 1.0f);
        g.setColour(theme::panel);
        g.fillRoundedRectangle(bounds, 6.0f);
        g.setColour(box.hasKeyboardFocus(false) ? theme::line.brighter(theme::isDark ? 0.55f : 0.2f) : theme::line);
        g.drawRoundedRectangle(bounds, 6.0f, 1.0f);

        const float cx = (float) width - 16.0f, cy = (float) height * 0.5f;
        juce::Path arrow;
        arrow.startNewSubPath(cx - 3.5f, cy - 1.8f);
        arrow.lineTo(cx, cy + 2.0f);
        arrow.lineTo(cx + 3.5f, cy - 1.8f);
        g.setColour(theme::muted);
        g.strokePath(arrow, juce::PathStrokeType(1.4f, juce::PathStrokeType::curved,
                                                 juce::PathStrokeType::rounded));
    }

    juce::Font getComboBoxFont(juce::ComboBox&) override
    {
        return fonts::font(12.5f);
    }

    void fillTextEditorBackground(juce::Graphics& g, int width, int height, juce::TextEditor&) override
    {
        g.setColour(theme::panel);
        g.fillRoundedRectangle(juce::Rectangle<float>(0.0f, 0.0f, (float) width, (float) height), 7.0f);
    }

    void drawTextEditorOutline(juce::Graphics& g, int width, int height, juce::TextEditor& editor) override
    {
        if (! editor.isEnabled()) return;
        const bool focused = editor.hasKeyboardFocus(true) && ! editor.isReadOnly();
        g.setColour(focused ? theme::line.brighter(theme::isDark ? 0.55f : 0.2f) : theme::line);
        g.drawRoundedRectangle(juce::Rectangle<float>(0.5f, 0.5f, (float) width - 1.0f, (float) height - 1.0f),
                               7.0f, 1.0f);
    }

    void drawTableHeaderBackground(juce::Graphics& g, juce::TableHeaderComponent& header) override
    {
        g.fillAll(theme::table);
        g.setColour(theme::line);
        g.drawHorizontalLine(header.getHeight() - 1, 0.0f, (float) header.getWidth());
    }

    void drawTableHeaderColumn(juce::Graphics& g, juce::TableHeaderComponent& header,
                               const juce::String& columnName, int, int width, int height,
                               bool isMouseOver, bool isMouseDown, int columnFlags) override
    {
        if (isMouseDown) g.fillAll(theme::selection.withAlpha(0.5f));
        else if (isMouseOver) g.fillAll(theme::hover.withAlpha(0.4f));

        auto area = juce::Rectangle<int>(width, height).reduced(10, 0);
        if ((columnFlags & (juce::TableHeaderComponent::sortedForwards
                            | juce::TableHeaderComponent::sortedBackwards)) != 0)
        {
            juce::Path arrow;
            arrow.addTriangle(0.0f, 0.0f, 0.5f,
                              (columnFlags & juce::TableHeaderComponent::sortedForwards) != 0 ? -0.8f : 0.8f,
                              1.0f, 0.0f);
            g.setColour(theme::muted);
            g.fillPath(arrow, arrow.getTransformToScaleToFit(
                area.removeFromRight(height / 2).reduced(2).toFloat(), true));
            area.removeFromRight(6);
        }

        g.setColour(header.findColour(juce::TableHeaderComponent::textColourId));
        g.setFont(studio::tableHeaderFont());
        g.drawFittedText(columnName, area, juce::Justification::centredLeft, 1);
    }

    // A 14 px lane keeps the scrollbar easy to hit without a hard groove in the flat surfaces.
    int getDefaultScrollbarWidth() override { return 14; }
    void drawScrollbar(juce::Graphics& g, juce::ScrollBar&, int x, int y, int width, int height,
                       bool vertical, int thumbStart, int thumbSize, bool isMouseOver,
                       bool isMouseDown) override
    {
        const int lane = vertical ? width : height;
        if (thumbSize <= 0 || lane < 6) return;
        const int thickness = juce::jmin(8, lane - 4);
        const int inset = (lane - thickness) / 2;
        juce::Rectangle<int> thumb, track;
        if (vertical)
        {
            thumb = { x + inset, thumbStart, thickness, thumbSize };
            track = { x + inset, y, thickness, height };
        }
        else
        {
            thumb = { thumbStart, y + inset, thumbSize, thickness };
            track = { x, y + inset, width, thickness };
        }
        // The track is only a hint of where the bar is; the thumb carries the state.
        g.setColour(theme::line.withAlpha(0.45f));
        g.fillRoundedRectangle(track.toFloat(), (float) thickness / 2.0f);
        g.setColour(isMouseDown ? theme::selection.brighter(0.35f)
                                : (isMouseOver ? theme::selection : theme::raised));
        g.fillRoundedRectangle(thumb.toFloat(), (float) thickness / 2.0f);
    }
};
} // namespace sonicator
