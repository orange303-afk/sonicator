#pragma once
#include "BrowserPanel.h"
#include "ui/shell/Theme.h"
#include <juce_gui_basics/juce_gui_basics.h>

namespace sonicator::rea
{
#if JUCE_MAC
// macOS takes the peer's *view* into its docker and leaves the window behind as an empty frame, and
// every attempt to hide that frame also hid the view the docker was showing. So on macOS there is no
// window frame at all: a plain component on a borderless desktop peer. The docker tab is the only
// chrome the user needs; closing it is REAPER's business.
class BrowserWindow final : public juce::Component, public juce::DragAndDropContainer
{
public:
    BrowserWindow();
    ~BrowserWindow() override;

    static BrowserWindow* instance();
    static BrowserWindow* existing() { return current; }
    static void destroy();

    void visibilityChanged() override;
    void resized() override;
    BrowserPanel* browserPanel() const { return panel; }

private:
    BrowserPanel* panel = nullptr;
    SonicatorLookAndFeel lookAndFeel;
    static BrowserWindow* current;
};
#else
// On Windows REAPER takes the whole window into its docker, so the window is an ordinary document
// window and its title bar disappears with the docking.
class BrowserWindow final : public juce::DocumentWindow, public juce::DragAndDropContainer
{
public:
    BrowserWindow();
    ~BrowserWindow() override;

    static BrowserWindow* instance();
    static BrowserWindow* existing() { return current; }
    static void destroy();

    void closeButtonPressed() override;
    void visibilityChanged() override;
    BrowserPanel* browserPanel() const { return panel; }

private:
    BrowserPanel* panel = nullptr;
    SonicatorLookAndFeel lookAndFeel;
    static BrowserWindow* current;
};
#endif
} // namespace sonicator::rea
