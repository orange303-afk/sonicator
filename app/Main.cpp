#include "ui/MainComponent.h"
#include "ui/shell/AppFonts.h"
#include "ui/shell/AppIcon.h"
#include "ui/shell/WindowBounds.h"
#include "ui/shell/ThemedDialogs.h"
#include "core/settings/AppSettings.h"
#include "core/database/SampleRepository.h"
#include "core/diagnostics/Diagnostics.h"
#include "core/Version.h"
#include "core/spectral/SpectrogramCache.h"

class SonicatorApplication final : public juce::JUCEApplication
{
public:
    const juce::String getApplicationName() override { return "SONICATOR"; }
    const juce::String getApplicationVersion() override { return sonicator::version(); }
    void initialise(const juce::String&) override
    {
        const auto interrupted = sessionMonitor.begin(getApplicationVersion());
        // The interface font is installed before any component can create a Font.
        sonicator::fonts::install();
        // Logging and the crash marker start before anything else can fail.
        sonicator::diagnostics::install();
        juce::Logger::writeToLog("SONICATOR " + juce::String(sonicator::version()) + " starting on "
                                 + juce::SystemStats::getOperatingSystemName());
        auto settings = sonicator::SettingsStore().load();
        sonicator::configureSpectrumCacheFolder(settings.spectraFolder);
        sonicator::configureSpectrumCacheLimit(settings.spectraLimitGB);
        background->addJob([] { sonicator::pruneSpectrumCache(); });
        if (settings.automaticCrashReports)
            background->addJob([] { sonicator::diagnostics::sendPendingCrash(); });
        sonicator::theme::apply(settings.theme);
        juce::Desktop::getInstance().setGlobalScaleFactor(
            juce::jlimit(0.75f, 2.0f, settings.scalePercent / 100.0f));
        auto database = settings.databasePath.isNotEmpty()
            ? juce::File(settings.databasePath)
            : sonicator::MainComponent::defaultDatabaseFile();
        if (settings.databasePath.isNotEmpty() && ! sonicator::SampleRepository::isCatalog(database))
        {
            juce::Logger::writeToLog("Saved catalog is missing or invalid; using the default catalog: " + database.getFullPathName());
            settings.databasePath.clear();
            try { sonicator::SettingsStore().update([](sonicator::AppSettings& saved) { saved.databasePath.clear(); }); } catch (...) {}
            database = sonicator::MainComponent::defaultDatabaseFile();
        }
        window = std::make_unique<Window>(std::move(settings), database);
        if (interrupted)
            showInterruptedSession(*window->getContentComponent(), *interrupted, database);
    }
    void shutdown() override
    {
        if (window != nullptr) window->persistGeometry();
        window.reset();
        background.reset();
        juce::Logger::writeToLog("SONICATOR shutting down");
        sonicator::diagnostics::uninstall();
        sessionMonitor.finishNormally();
    }
    void systemRequestedQuit() override
    {
        if (window != nullptr) window->requestQuit();
        else quit();
    }
private:
    class InterruptedSessionDialog final : public juce::AlertWindow
    {
    public:
        InterruptedSessionDialog(juce::Component& owner, const juce::String& log)
            : juce::AlertWindow("Sonicator ended unexpectedly",
                "The previous session did not shut down normally. Review the end of its log below. "
                "You can edit it before opening a GitHub issue draft.",
                juce::MessageBoxIconType::WarningIcon, &owner)
        {
            editor.setMultiLine(true);
            editor.setReturnKeyStartsNewLine(true);
            editor.setScrollbarsShown(true);
            editor.setText(log, false);
            editor.setCaretPosition(0);
            editor.setSize(510, 220);
            sonicator::dialogs::Surface::styleField(editor);
            addCustomComponent(&editor);
            addButton("Open GitHub draft", 1);
            addButton("Dismiss", 0, juce::KeyPress(juce::KeyPress::escapeKey));
        }
        ~InterruptedSessionDialog() override { removeCustomComponent(0); }
        juce::String reviewedLog() const { return editor.getText(); }

    private:
        juce::TextEditor editor;
    };

    static void showInterruptedSession(juce::Component& owner,
                                       const sonicator::diagnostics::InterruptedSession& interrupted,
                                       const juce::File& database)
    {
        auto* dialog = new InterruptedSessionDialog(owner, sonicator::diagnostics::redact(interrupted.log, database));
        dialog->centreAroundComponent(&owner, dialog->getWidth(), dialog->getHeight());
        dialog->enterModalState(true, juce::ModalCallbackFunction::create(
            [dialog = juce::Component::SafePointer<InterruptedSessionDialog>(dialog),
             version = interrupted.version](int result)
            {
                if (result == 1 && dialog != nullptr)
                    juce::URL(sonicator::diagnostics::interruptedSessionIssueUrl(version, dialog->reviewedLog()))
                        .launchInDefaultBrowser();
            }), true);
    }

    sonicator::diagnostics::SessionMonitor sessionMonitor;
    std::unique_ptr<juce::ThreadPool> background = std::make_unique<juce::ThreadPool>(2);
    class Window final : public juce::DocumentWindow, private juce::Timer
    {
    public:
        Window(sonicator::AppSettings settings, juce::File database)
            : DocumentWindow("SONICATOR - Intelligent Sample Explorer", sonicator::theme::background, allButtons),
              appSettings(std::move(settings))
        {
            setUsingNativeTitleBar(true);
            setContentOwned(new sonicator::MainComponent(database, true, appSettings), true);
            setResizable(true, false);
            setResizeLimits(880, 580, 3840, 2160);
            const auto displays = juce::Desktop::getInstance().getDisplays();
            const juce::Rectangle<int> saved { appSettings.windowX, appSettings.windowY,
                                               appSettings.windowWidth, appSettings.windowHeight };
            juce::Rectangle<int> area;
            if (const auto* display = displays.getDisplayForRect(saved)) area = display->userArea;
            else if (const auto* primary = displays.getPrimaryDisplay()) area = primary->userArea;
            setBounds(sonicator::resolveWindowBounds(saved, area));
            setVisible(true);
#if JUCE_WINDOWS
            // Explorer caches the icon it associates with an executable. Setting the peer icon
            // makes the title bar and the taskbar show the mark without waiting for that cache.
            if (auto* peer = getPeer())
                peer->setIcon(sonicator::appWindowIcon());
#endif
            geometryReady = true;
        }
        void persistGeometry()
        {
            if (! geometryReady) return;
            try
            {
                store.update([this](sonicator::AppSettings& saved)
                {
                    const auto bounds = getBounds();
                    saved.windowX = bounds.getX(); saved.windowY = bounds.getY();
                    saved.windowWidth = bounds.getWidth(); saved.windowHeight = bounds.getHeight();
                });
            }
            catch (...) {}
        }
        void closeButtonPressed() override
        {
            persistGeometry();
            requestQuit();
        }
        // Unsaved waveform edits are asked about before the application leaves.
        void requestQuit()
        {
            if (quitInProgress) return;
            quitInProgress = true;
            auto* content = dynamic_cast<sonicator::MainComponent*>(getContentComponent());
            if (content == nullptr)
            {
                juce::JUCEApplication::getInstance()->quit();
                return;
            }
            auto* app = juce::JUCEApplication::getInstance();
            content->prepareForQuit([this, app](bool proceed)
            {
                if (proceed) app->quit();
                else quitInProgress = false;
            });
        }
    private:
        void moved() override { if (geometryReady) startTimer(500); }
        void resized() override
        {
            // The base class lays the content component out inside the new window area.
            juce::DocumentWindow::resized();
            if (geometryReady) startTimer(500);
        }
        void timerCallback() override { stopTimer(); persistGeometry(); }
        sonicator::SettingsStore store;
        sonicator::AppSettings appSettings;
        bool geometryReady = false, quitInProgress = false;
    };
    std::unique_ptr<Window> window;
};
START_JUCE_APPLICATION(SonicatorApplication)
