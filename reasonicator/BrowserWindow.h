#pragma once
#include "BrowserPanel.h"
#include "ui/shell/Theme.h"
#include <juce_gui_basics/juce_gui_basics.h>

namespace sonicator::rea
{
// The window REAPER reparents into its docker. Closing it hides it instead of destroying it, so the
// tab keeps its place and the panel keeps its state; only unloading the extension destroys it.
// It is also the DragAndDropContainer the row drag originates from.
class BrowserWindow final : public juce::DocumentWindow, public juce::DragAndDropContainer
{
public:
    BrowserWindow();
    ~BrowserWindow() override;

    // Creates the window on first use; every later call returns the same one.
    static BrowserWindow* instance();
    static void destroy();

    void closeButtonPressed() override;
    // Diagnostics: does the docked window become active, and is it really on screen?
    void activeWindowStatusChanged() override;
    void visibilityChanged() override;
    BrowserPanel* browserPanel() const { return panel; }

private:
    BrowserPanel* panel = nullptr;
    SonicatorLookAndFeel lookAndFeel;
    static BrowserWindow* current;
};
} // namespace sonicator::rea
