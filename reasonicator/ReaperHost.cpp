// The only translation unit that sees REAPER's SDK. Everything else talks to ReaperHost.h.
#include "ReaperHost.h"
#include "BrowserWindow.h"
#include "MacDock.h"
#include "core/settings/AppSettings.h"

#include <juce_gui_basics/juce_gui_basics.h>
#include <cstring>

#include "reaper_plugin.h"

// The API table is version-dependent: REAPER 7.84 on macOS has no take-marker functions, and asking
// the loader for every name in the SDK header made a missing, unused function refuse the whole
// extension with `missing=2`. Only the calls this file makes are requested, and the required set is
// then checked by name so a log names what is actually absent.
#define REAPERAPI_IMPLEMENT
#define REAPERAPI_MINIMAL
#define REAPERAPI_WANT_AddExtensionsMainMenu
#define REAPERAPI_WANT_DockGetPosition
#define REAPERAPI_WANT_DockIsChildOfDock
#define REAPERAPI_WANT_DockWindowActivate
#define REAPERAPI_WANT_DockWindowAddEx
#define REAPERAPI_WANT_DockWindowRemove
#define REAPERAPI_WANT_Dock_UpdateDockID
#define REAPERAPI_WANT_EnumProjects
#define REAPERAPI_WANT_GetCursorPositionEx
#define REAPERAPI_WANT_GetMediaTrackInfo_Value
#define REAPERAPI_WANT_GetPlayPositionEx
#define REAPERAPI_WANT_GetPlayStateEx
#define REAPERAPI_WANT_GetSelectedTrack
#define REAPERAPI_WANT_InsertMedia
#define REAPERAPI_WANT_PCM_Source_CreateFromFile
#define REAPERAPI_WANT_PCM_Source_Destroy
#define REAPERAPI_WANT_PlayPreview
#define REAPERAPI_WANT_SetEditCurPos2
#define REAPERAPI_WANT_StopPreview
#define REAPERAPI_WANT_plugin_register
#include "reaper_plugin_functions.h"

namespace sonicator::rea
{
namespace
{
reaper_plugin_info_t* pluginInfo = nullptr;
int actionCommand = 0;
ToggleHandler toggleHandler;
std::unique_ptr<juce::ScopedJuceInitialiser_GUI> juceInitialiser;

// REAPER's preview engine owns the source while it plays, so both live for as long as the sound
// does. One preview at a time: starting another stops the previous one first.
preview_register_t preview {};
bool previewPrepared = false;
bool previewRunning = false;
PCM_source* previewSource = nullptr;
double previewLength = 0.0;
double previewGain = 1.0;
double lastPreviewPosition = 0.0;
HWND browserHandle = nullptr;

int browserAccelerator(MSG* message, accelerator_register_t*)
{
    // While the keyboard focus is inside the dock, the panel owns the keys: without this REAPER
    // maps every letter to an Action List command and the search field never sees what is typed.
    // Alt combinations stay with the system, and a click back in the arrangement returns REAPER's
    // own shortcuts at once.
    if (browserHandle == nullptr || message->message != WM_KEYDOWN) return 0;
#ifdef _WIN32
    return (message->hwnd == browserHandle || IsChild(browserHandle, message->hwnd)) ? -1 : 0;
#else
    // SWELL's IsChild would have to be linked into the extension; on macOS one window means one
    // handle, so the equality check is the whole parent-child question here.
    return message->hwnd == browserHandle ? -1 : 0;
#endif
}

accelerator_register_t keyboard { browserAccelerator, true, nullptr };

void preparePreviewLock()
{
#ifdef _WIN32
    InitializeCriticalSection(&preview.cs);
#else
    pthread_mutex_init(&preview.mutex, nullptr);
#endif
}
void releasePreviewLock()
{
#ifdef _WIN32
    DeleteCriticalSection(&preview.cs);
#else
    pthread_mutex_destroy(&preview.mutex);
#endif
}

juce::File settingsFile() { return AppSettings::defaultSettingsFile(); }

// JUCE decides what to paint from its own idea of the window: a view reparented by a host can be
// on screen and still be "not showing" to JUCE. These lines say which of the two happened.
void logPanelState(const juce::String& when)
{
    auto* window = BrowserWindow::instance();
    if (window == nullptr) return;
    auto* panel = window->browserPanel();
    debugLog(when
             + " window visible=" + (window->isVisible() ? "yes" : "no")
             + " showing=" + (window->isShowing() ? "yes" : "no")
             + " size=" + juce::String(window->getWidth()) + "x" + juce::String(window->getHeight())
             + " peer=" + (window->getPeer() != nullptr ? "yes" : "no")
             + " panel=" + (panel != nullptr
                                ? (panel->isShowing() ? "showing" : "not showing")
                                  + juce::String(" ") + juce::String(panel->getWidth()) + "x"
                                  + juce::String(panel->getHeight())
                                : juce::String("none")));
}

} // namespace

// A load-and-dock problem inside the host is invisible from outside it: REAPER shows no window of
// its own for an extension that failed. With REASONICATOR_LOG set, the entry point, the action id,
// the docker state and every click that reaches the panel land in one small file, so a report can
// name what happened instead of describing a screenshot.
void log(const juce::String& line)
{
    if (juce::SystemStats::getEnvironmentVariable("REASONICATOR_LOG", {}).isEmpty()) return;
    const auto file = juce::File::getSpecialLocation(juce::File::tempDirectory)
                          .getChildFile("reasonicator.log");
    file.appendText(juce::Time::getCurrentTime().toString(true, true, true, true) + "  " + line + "\n");
}

namespace
{
void debugLog(const juce::String& line) { log(line); }

void rememberDockPreference()
{
    // Written once: after this the user's own placement wins, and a later launch must not drag the
    // tab back to the left docker.
    SettingsStore(settingsFile()).update([](AppSettings& settings)
    {
        settings.reasonicatorLayout.dockLeft = true;
    });
}

int commandHook(KbdSectionInfo*, int command, int, int, int, HWND)
{
    if (actionCommand == 0 || command != actionCommand) return 0;
    toggleBrowser();
    return 1;
}

int menuHook(HMENU hMenu, int flag)
{
    // flag 0 is the main Extensions menu; the command id already registered in the Action List is
    // what a menu item invokes, so the entry needs nothing but its label.
    if (flag != 0 || actionCommand == 0) return 0;
#ifdef _WIN32
    AppendMenuA(hMenu, MF_STRING, (UINT_PTR) actionCommand, "ReaSonicator");
#else
    // Adding an item to SWELL's menu needs the SWELL library linked into the extension. Until that
    // is proven inside REAPER, macOS reaches the browser through the Action List and the startup
    // block the installer writes.
    juce::ignoreUnused(hMenu);
    return 0;
#endif
    return 1;
}
} // namespace

int commandId() { return actionCommand; }

void showBrowser()
{
    auto* window = BrowserWindow::instance();
    if (window == nullptr) return;
    auto* peer = window->getPeer();
    if (peer == nullptr)
    {
        window->addToDesktop(juce::ComponentPeer::windowIsTemporary);
        peer = window->getPeer();
    }
    if (peer == nullptr) return;

    auto* hwnd = (HWND) peer->getNativeHandle();
    browserHandle = hwnd;
#if defined(__APPLE__)
    // macOS: the docker takes the peer view, so there is no frame of ours to leave behind. The log
    // keeps one line of AppKit facts for a report: which window the view sits in now.
    {
        void* ownWindow = macWindowOf(peer->getNativeHandle());
        char description[512] = {};
        macDescribe(ownWindow, peer->getNativeHandle(), description, (int) sizeof(description));
        debugLog(juce::String("before dock: ") + juce::String::fromUTF8(description));
        macReleaseWindow(ownWindow);
    }
#endif
    const bool docked = DockIsChildOfDock != nullptr && DockIsChildOfDock(hwnd, nullptr) >= 0;
    debugLog("show hwnd=" + juce::String::toHexString((juce::int64) (juce::pointer_sized_int) hwnd)
             + " docked=" + (docked ? "yes" : "no"));
    if (! docked && DockWindowAddEx != nullptr)
    {
        const auto settings = SettingsStore(settingsFile()).load();
        if (! settings.reasonicatorLayout.dockLeft)
        {
            // DockGetPosition reports where each docker sits: 1 is the left one. The index that
            // carries it differs per user layout, so it is looked up rather than assumed.
            int leftDocker = -1;
            if (DockGetPosition != nullptr)
                for (int index = 0; index < 4; ++index)
                    if (DockGetPosition(index) == 1) { leftDocker = index; break; }
            debugLog("left docker index=" + juce::String(leftDocker));
            if (leftDocker >= 0 && Dock_UpdateDockID != nullptr)
                Dock_UpdateDockID("reasonicator", leftDocker);
        }
        DockWindowAddEx(hwnd, "ReaSonicator", "reasonicator", true);
        rememberDockPreference();
        const int dockIndex = DockIsChildOfDock != nullptr ? DockIsChildOfDock(hwnd, nullptr) : -99;
        const int leftPosition = DockGetPosition != nullptr ? DockGetPosition(1) : -99;
        debugLog("after add: dock=" + juce::String(dockIndex)
                 + " leftDockPosition=" + juce::String(leftPosition));
    }
    window->setVisible(true);
    if (DockWindowActivate != nullptr) DockWindowActivate(hwnd);
    else window->toFront(true);
    // A docked window is not a window REAPER gives the keyboard to: its own view keeps first
    // responder. Ask our peer for focus explicitly, which is what makes typing in the search field
    // possible on macOS; on Windows the host already did it and this changes nothing.
    peer->grabFocus();
    window->grabKeyboardFocus();
    debugLog("focus requested after docking");
    logPanelState("dock+0");
    juce::Timer::callAfterDelay(800, [] { logPanelState("dock+0.8s"); });
    juce::Timer::callAfterDelay(2000, [] { logPanelState("dock+2s"); });
#if defined(__APPLE__)
    {
        void* ownWindow = macWindowOf(peer->getNativeHandle());
        char description[512] = {};
        macDescribe(ownWindow, peer->getNativeHandle(), description, (int) sizeof(description));
        debugLog(juce::String("after dock: ") + juce::String::fromUTF8(description));
        macReleaseWindow(ownWindow);
    }
#endif
}

void hideBrowser()
{
    if (auto* window = BrowserWindow::instance()) window->setVisible(false);
    previewStop();
}

bool isBrowserVisible()
{
    auto* window = BrowserWindow::instance();
    return window != nullptr && window->isVisible();
}

bool isBrowserDocked()
{
    if (browserHandle == nullptr || DockIsChildOfDock == nullptr) return false;
    return DockIsChildOfDock(browserHandle, nullptr) >= 0;
}

void toggleBrowser()
{    if (isBrowserVisible()) hideBrowser();
    else showBrowser();
}

bool initialise(void* info, ToggleHandler onToggle)
{
    if (info == nullptr) return false;
    pluginInfo = static_cast<reaper_plugin_info_t*>(info);
    toggleHandler = std::move(onToggle);

    const int missingCount = REAPERAPI_LoadAPI(pluginInfo->GetFunc);
    debugLog("load: caller_version=" + juce::String(pluginInfo->caller_version)
             + " missing=" + juce::String(missingCount));

    // Name what is absent instead of only counting it. A host that lacks a function this window does
    // not call must not look like a broken install, and one it does call must say which.
    juce::StringArray absent;
    for (const auto* name : { "plugin_register", "AddExtensionsMainMenu", "DockWindowAddEx",
                              "DockWindowActivate", "DockWindowRemove", "Dock_UpdateDockID",
                              "DockGetPosition", "DockIsChildOfDock", "PCM_Source_CreateFromFile",
                              "PCM_Source_Destroy", "PlayPreview", "StopPreview", "EnumProjects",
                              "GetSelectedTrack", "GetMediaTrackInfo_Value", "GetCursorPositionEx",
                              "SetEditCurPos2", "GetPlayStateEx", "GetPlayPositionEx",
                              "InsertMedia" })
        if (pluginInfo->GetFunc(name) == nullptr) absent.add(name);
    if (! absent.isEmpty())
    {
        debugLog("missing required: " + absent.joinIntoString(", "));
        juce::Logger::writeToLog("ReaSonicator: missing REAPER API " + absent.joinIntoString(", "));
        return false;
    }

    // JUCE needs its own message pump installed; REAPER's message loop drives it, which is how
    // extensions with JUCE windows work inside the host.
    juceInitialiser = std::make_unique<juce::ScopedJuceInitialiser_GUI>();

    static custom_action_register_t action {};
    action.uniqueSectionId = 0;
    action.idStr = "REASONICATOR_BROWSER";
    action.name = "ReaSonicator: Show/Hide browser";
    action.extra = nullptr;
    actionCommand = plugin_register("custom_action", &action);
    debugLog("action id=" + juce::String(actionCommand));
    if (actionCommand == 0) return false;

    plugin_register("hookcommand2", (void*) commandHook);
    plugin_register("accelerator", &keyboard);
    AddExtensionsMainMenu();
    plugin_register("hookcustommenu", (void*) menuHook);

    // Development aid, never a product behaviour: REASONICATOR_AUTOSHOW=1 opens the browser as soon
    // as REAPER finishes loading extensions, so a scripted launch can check the docker without
    // clicking anything.
    if (juce::SystemStats::getEnvironmentVariable("REASONICATOR_AUTOSHOW", {}).isNotEmpty())
        juce::Timer::callAfterDelay(1500, [] { showBrowser(); });
    return true;
}

void shutdown()
{
    toggleHandler = nullptr;
    if (pluginInfo != nullptr && actionCommand != 0)
        plugin_register("-accelerator", &keyboard);
    browserHandle = nullptr;
    previewStop();
    // Removing the window from the docker first keeps REAPER from keeping a tab that points at a
    // window that no longer exists.
    if (auto* window = BrowserWindow::instance())
    {
        if (auto* peer = window->getPeer())
            if (DockWindowRemove != nullptr) DockWindowRemove((HWND) peer->getNativeHandle());
    }
    BrowserWindow::destroy();
    juceInitialiser.reset();
    pluginInfo = nullptr;
}

bool previewStart(const juce::String& path, double start)
{
    previewStop();
    if (path.isEmpty() || ! juce::File(path).existsAsFile()) return false;
    auto* source = PCM_Source_CreateFromFile(path.toRawUTF8());
    if (source == nullptr) return false;
    const auto length = source->GetLength();
    if (! source->IsAvailable() || ! std::isfinite(length) || length <= 0.0)
    {
        PCM_Source_Destroy(source);
        return false;
    }

    std::memset(&preview, 0, sizeof(preview));
    preparePreviewLock();
    previewPrepared = true;
    preview.src = source;
    preview.curpos = juce::jlimit(0.0, length, start);
    lastPreviewPosition = preview.curpos;
    preview.m_out_chan = 0;
    preview.volume = previewGain;
    preview.loop = false;
    if (PlayPreview(&preview) == 0)
    {
        releasePreviewLock();
        previewPrepared = false;
        PCM_Source_Destroy(source);
        return false;
    }
    previewSource = source;
    previewLength = length;
    previewRunning = true;
    return true;
}

void setPreviewGain(double gain)
{
    previewGain = juce::jlimit(0.0, 1.0, gain);
    if (! previewRunning) return;
#ifdef _WIN32
    EnterCriticalSection(&preview.cs);
    preview.volume = previewGain;
    LeaveCriticalSection(&preview.cs);
#else
    pthread_mutex_lock(&preview.mutex);
    preview.volume = previewGain;
    pthread_mutex_unlock(&preview.mutex);
#endif
}

void previewStop()
{
    if (previewRunning)
    {
        StopPreview(&preview);
        previewRunning = false;
    }
    if (previewPrepared)
    {
        releasePreviewLock();
        previewPrepared = false;
    }
    if (previewSource != nullptr)
    {
        PCM_Source_Destroy(previewSource);
        previewSource = nullptr;
    }
}

bool seekPreview(double seconds)
{
    if (! previewIsPlaying()) return false;
#ifdef _WIN32
    EnterCriticalSection(&preview.cs);
#else
    pthread_mutex_lock(&preview.mutex);
#endif
    preview.curpos = juce::jlimit(0.0, previewLength, seconds);
    lastPreviewPosition = preview.curpos;
#ifdef _WIN32
    LeaveCriticalSection(&preview.cs);
#else
    pthread_mutex_unlock(&preview.mutex);
#endif
    return true;
}

std::optional<double> previewPosition()
{
    if (! previewRunning) return std::nullopt;
    // REAPER updates curpos during preview rendering. A busy audio thread can keep its lock;
    // the UI will sample the transport state again on the next tick.
#ifdef _WIN32
    if (TryEnterCriticalSection(&preview.cs))
    {
        lastPreviewPosition = preview.curpos;
        LeaveCriticalSection(&preview.cs);
    }
#else
    if (pthread_mutex_trylock(&preview.mutex) == 0)
    {
        lastPreviewPosition = preview.curpos;
        pthread_mutex_unlock(&preview.mutex);
    }
#endif
    if (lastPreviewPosition < previewLength) return lastPreviewPosition;
    return std::nullopt;
}

bool previewIsPlaying() { return previewPosition().has_value(); }

bool transportIsPlaying()
{
    auto* project = EnumProjects(-1, nullptr, 0);
    if (project == nullptr || GetPlayStateEx == nullptr) return false;
    return (GetPlayStateEx(project) & (1 | 4)) != 0;
}

void insertFiles(const juce::StringArray& paths)
{
    for (const auto& path : paths)
        if (juce::File(path).existsAsFile())
            InsertMedia(path.toRawUTF8(), 0); // mode 0: the currently selected track
}

juce::String insertAtPlayhead(const juce::String& path)
{
    auto* project = EnumProjects(-1, nullptr, 0);
    if (project == nullptr) return "No active REAPER project";
    auto* track = GetSelectedTrack(project, 0);
    if (track == nullptr) return "Select a REAPER track first";
    if (path.isEmpty() || ! juce::File(path).existsAsFile()) return "That file is not on disk";

    const int trackIndex = (int) GetMediaTrackInfo_Value(track, "IP_TRACKNUMBER") - 1;
    if (trackIndex < 0 || trackIndex > 0x7fff) return "Cannot insert on this track";

    const auto editPosition = GetCursorPositionEx(project);
    const bool transportHasPlayhead = (GetPlayStateEx(project) & (1 | 2 | 4)) != 0;
    if (transportHasPlayhead)
        SetEditCurPos2(project, GetPlayPositionEx(project), false, false);

    // Mode 512 uses the zero-based track number in the high word. It avoids changing the user's
    // track selection just to target the first selected track.
    const auto inserted = InsertMedia(path.toRawUTF8(), 512 | (trackIndex << 16));
    SetEditCurPos2(project, editPosition, false, false);
    return inserted > 0 ? juce::String() : juce::String("REAPER could not insert this file");
}

} // namespace sonicator::rea

// REAPER resolves this by name. Returning 0 refuses to load; 1 accepts. The same function is
// called with a null info pointer when the extension is unloaded.
extern "C" REAPER_PLUGIN_DLL_EXPORT int REAPER_PLUGIN_ENTRYPOINT(REAPER_PLUGIN_HINSTANCE instance,
                                                               reaper_plugin_info_t* info)
{
    using namespace sonicator::rea;
    juce::ignoreUnused(instance);
    if (info == nullptr)
    {
        shutdown();
        return 1;
    }
    if (info->caller_version != REAPER_PLUGIN_VERSION) return 0;
    return initialise(info, [] { showBrowser(); }) ? 1 : 0;
}
