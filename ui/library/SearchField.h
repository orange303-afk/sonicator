#pragma once
#include "ui/shell/ActionIcons.h"
#include "ui/shell/DesignTokens.h"
#include "ui/shell/StudioControls.h"
#include "ui/shell/Theme.h"
#include <juce_gui_basics/juce_gui_basics.h>
namespace sonicator {
class SearchField final : public juce::TextEditor, private juce::Timer
{
public:
    SearchField()
    {
        addAndMakeVisible(clearButton);
        clearButton.setComponentID("clearSearch");
        clearButton.setTooltip("Clear search");
        clearButton.setWantsKeyboardFocus(false);
        clearButton.onClick = [this]
        {
            clear();
            if (onClear) onClear();
            grabKeyboardFocus();
        };
        addAndMakeVisible(historyButton);
        // Nothing to show until a search is recorded; the owner turns it on with setHistoryAvailable.
        historyButton.setVisible(false);
        historyButton.setComponentID("searchHistory");
        historyButton.setTooltip("Search history");
        historyButton.onClick = [this]
        {
            if (onHistoryRequest) onHistoryRequest();
        };
        // Room for the magnifier on the left, the history control and the clear control on the right.
        setBorder(juce::BorderSize<int>(0, 26, 0, 58));
        // The stock editor font is 14 px and skips the calibrated scale; the field has to read at
        // the same height as the rest of the header.
        setFont(studio::controlFont());
        onTextChange = [this]
        {
            // Typing supersedes the syntax card: it would cover the rows the query is narrowing.
            hideSyntaxHelp();
            if (onTextChanged) onTextChanged();
        };
    }
    // The magnifier is a resting place for a hint, not a button: a short pause over the leading icon
    // asks the owner to show the syntax card, and leaving the field takes it away again.
    std::function<void()> onSyntaxHelp;
    std::function<void()> onSyntaxHelpHide;
    void setSyntaxHelpVisible(bool on) { syntaxHelpVisible = on; }
    static bool overMagnifier(juce::Point<int> position)
    {
        return position.x >= 0 && position.x < magnifierWidth;
    }
    void hideSyntaxHelp()
    {
        stopTimer();
        hoverWaiting = false;
        if (! syntaxHelpVisible) return;
        syntaxHelpVisible = false;
        if (onSyntaxHelpHide) onSyntaxHelpHide();
    }
    ActionIcon leadingIcon() const { return leading; }
    // The owner's single text callback: the field forwards it and nothing else.
    std::function<void()> onTextChanged;
    // A plain click places the caret and lets the user type. Opening a menu on that click costs a
    // dismissal before the first keystroke, so it is opt-in and the history has its own control.
    void setHistoryOnClick(bool on) { historyOnClick = on; }
    bool historyOnClickEnabled() const { return historyOnClick; }
    // An empty history has nothing to show, so the control stays out of the way until there is one.
    void setHistoryAvailable(bool available) { historyButton.setVisible(available); }
    void paintOverChildren(juce::Graphics& g) override
    {
        // The placeholder hint and the field outline live in the base implementation.
        juce::TextEditor::paintOverChildren(g);
        g.setColour(theme::muted);
        drawActionIcon(g, leading,
                       juce::Rectangle<float>(studio::spacingTight,
                                              (float) getHeight() * 0.5f - 7.0f, 14.0f, 14.0f),
                       1.4f);
    }
    void resized() override
    {
        juce::TextEditor::resized();
        const int height = juce::jmax(0, getHeight() - 6);
        historyButton.setBounds(getWidth() - 57, 3, 26, height);
        clearButton.setBounds(getWidth() - 29, 3, 26, height);
    }
    std::function<void()> onClear;
    std::function<void()> onHistoryRequest;
    void mouseDown(const juce::MouseEvent& event) override
    {
        juce::TextEditor::mouseDown(event);
        hideSyntaxHelp();
        if (historyOnClick && event.mods.isLeftButtonDown() && onHistoryRequest) onHistoryRequest();
    }
    void mouseMove(const juce::MouseEvent& event) override
    {
        juce::TextEditor::mouseMove(event);
        if (overMagnifier(event.getPosition()))
        {
            if (! hoverWaiting && ! syntaxHelpVisible)
            {
                hoverWaiting = true;
                startTimer(syntaxHelpDelayMs);
            }
        }
        else
        {
            // Leaving the icon ends the hint even while the pointer is still over the text: the card
            // sits over the library, and it should follow the gesture that opened it.
            if (hoverWaiting)
            {
                stopTimer();
                hoverWaiting = false;
            }
            hideSyntaxHelp();
        }
    }
    void mouseExit(const juce::MouseEvent& event) override
    {
        juce::TextEditor::mouseExit(event);
        hideSyntaxHelp();
    }
    // The card is a pointer hint, so it also needs one way in from the keyboard: F1 with the field
    // focused. Escape still clears the text as it always did, and takes the card with it.
    bool keyPressed(const juce::KeyPress& key) override
    {
        if (key == juce::KeyPress::F1Key && onSyntaxHelp)
        {
            if (! syntaxHelpVisible) onSyntaxHelp();
            return true;
        }
        if (key == juce::KeyPress::escapeKey) hideSyntaxHelp();
        return juce::TextEditor::keyPressed(key);
    }
private:
    void timerCallback() override
    {
        stopTimer();
        hoverWaiting = false;
        // The owner decides whether the card can actually show (a modal dialog may own the window)
        // and reports back with setSyntaxHelpVisible, so the flag never claims a card that is not
        // there and blocks the next hover.
        if (syntaxHelpVisible || ! onSyntaxHelp) return;
        onSyntaxHelp();
    }
    static constexpr int magnifierWidth = 26;
    static constexpr int syntaxHelpDelayMs = 420;
    ActionIcon leading = ActionIcon::search;
    // The control stays in place whether or not there is text: it is how the field reads as
    // clearable at a glance, and a control that vanishes is one a user hunts for.
    juce::TextButton clearButton { juce::String::charToString(0x00d7) };
    studio::IconButton historyButton { ActionIcon::history, "Search history" };
    bool historyOnClick = false;
    bool hoverWaiting = false;
    bool syntaxHelpVisible = false;
};
} // namespace sonicator
