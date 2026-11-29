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

void BrowserWindow::activeWindowStatusChanged()
{
    rea::log(juce::String("window active=") + (isActiveWindow() ? "yes" : "no")
             + " visible=" + (isVisible() ? "yes" : "no")
             + " onDesktop=" + (isOnDesktop() ? "yes" : "no"));
}

void BrowserWindow::visibilityChanged()
{
    rea::log(juce::String("window visibility=") + (isVisible() ? "shown" : "hidden"));
}

void BrowserWindow::closeButtonPressed()
{
    // Hiding keeps the panel, its catalog connection and its place in the docker. Destroying it
    // here would take the tab away from the user's layout on every close.
    if (panel != nullptr) panel->windowHidden();
    setVisible(false);
}
} // namespace sonicator::rea
