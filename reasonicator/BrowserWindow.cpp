#include "BrowserWindow.h"
#include "ReaperHost.h"
#include "core/settings/AppSettings.h"

namespace sonicator::rea
{
BrowserWindow* BrowserWindow::current = nullptr;

#if JUCE_MAC
BrowserWindow::BrowserWindow()
{
    current = this;
    setOpaque(true);
    const auto settings = SettingsStore(AppSettings::defaultSettingsFile()).load();
    theme::apply(settings.theme);
    lookAndFeel.refreshColours();
    setLookAndFeel(&lookAndFeel);

    panel = new BrowserPanel();
    addAndMakeVisible(panel);
    setSize(326, 784);
}
#else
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
    setBounds(0, 0, 326, 784);
}
#endif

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

#if JUCE_MAC
void BrowserWindow::resized()
{
    // The panel is a child, not a content component, so nothing else gives it a size: without this
    // the dock showed a correctly sized window with a 0x0 panel inside it.
    if (panel != nullptr) panel->setBounds(getLocalBounds());
}
#endif

#if ! JUCE_MAC
void BrowserWindow::closeButtonPressed()
{
    // Docked, closing this window removes the tab's surface and stops preview while keeping state.
    if (panel != nullptr) panel->windowHidden();
    rea::hideBrowser();
}
#endif
} // namespace sonicator::rea
