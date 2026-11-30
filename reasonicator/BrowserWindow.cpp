#include "BrowserWindow.h"
#include "ReaperHost.h"
#include "core/settings/AppSettings.h"

namespace sonicator::rea
{
BrowserWindow* BrowserWindow::current = nullptr;

BrowserWindow::BrowserWindow()
    : juce::DocumentWindow("ReaSonicator", theme::background, juce::DocumentWindow::closeButton)
{
    current = this;
    // The theme is the application's: the dock must look like the library it browses.
    const auto settings = SettingsStore(AppSettings::defaultSettingsFile()).load();
    theme::apply(settings.theme);
    lookAndFeel.refreshColours();
    setLookAndFeel(&lookAndFeel);

    setUsingNativeTitleBar(true);
    auto* content = new BrowserPanel();
    panel = content;
    setContentOwned(content, false);
    setResizable(true, false);
    setResizeLimits(240, 220, 1600, 4000);
    // The sketch's proportions, not a fixed size: REAPER resizes the window to its docker.
    centreWithSize(326, 784);
}

BrowserWindow::~BrowserWindow()
{
    setLookAndFeel(nullptr);
    current = nullptr;
}

BrowserWindow* BrowserWindow::instance()
{
    if (current == nullptr) current = new BrowserWindow();
    return current;
}

void BrowserWindow::destroy()
{
    if (current == nullptr) return;
    auto* window = current;
    current = nullptr;
    delete window;
}

void BrowserWindow::visibilityChanged()
{
    rea::log(juce::String("window visibility=") + (isVisible() ? "shown" : "hidden"));
    // A tab REAPER hides must not keep auditioning: the panel is not on screen any more.
    if (! isVisible() && panel != nullptr) panel->windowHidden();
}

void BrowserWindow::closeButtonPressed()
{
    // While the window is docked, macOS shows its view inside the docker and leaves this window as an
    // empty frame. Closing it here hides that frame instead of the component, which would take the
    // view the docker is showing off screen with it.
    if (rea::isBrowserDocked())
    {
        const bool hidden = rea::hideStrayWindow();
        rea::log(juce::String("close while docked, frame hidden=") + (hidden ? "yes" : "no"));
        return;
    }
    // Hiding keeps the panel, its catalog connection and its place in the docker. Destroying it
    // here would take the tab away from the user's layout on every close.
    if (panel != nullptr) panel->windowHidden();
    setVisible(false);
}
} // namespace sonicator::rea
