// The only translation unit that sees REAPER's SDK. Everything else talks to ReaperHost.h.
#include "ReaperHost.h"
#include "BrowserWindow.h"
#include "MacDock.h"
#include "core/export/ExternalFileDrag.h"
#include "core/settings/AppSettings.h"
#include "core/settings/PlayHandoff.h"

#include <juce_gui_basics/juce_gui_basics.h>
#include <cmath>
#include <cstring>

#include "reaper_plugin.h"

// The API table is version-dependent: REAPER 7.84 on macOS has no take-marker functions, and asking
// the loader for every name in the SDK header made a missing, unused function refuse the whole
// extension with `missing=2`. Only the calls this file makes are requested, and the required set is
// then checked by name so a log names what is actually absent.
#define REAPERAPI_IMPLEMENT
#define REAPERAPI_MINIMAL
#define REAPERAPI_WANT_AddExtensionsMainMenu
#define REAPERAPI_WANT_CountTracks
#define REAPERAPI_WANT_DeleteTrack
#define REAPERAPI_WANT_DockGetPosition
#define REAPERAPI_WANT_DockIsChildOfDock
#define REAPERAPI_WANT_DockWindowActivate
#define REAPERAPI_WANT_DockWindowAddEx
#define REAPERAPI_WANT_DockWindowRefreshForHWND
#define REAPERAPI_WANT_DockWindowRemove
#define REAPERAPI_WANT_Dock_UpdateDockID
#define REAPERAPI_WANT_EnumProjects
#define REAPERAPI_WANT_GetCursorPositionEx
#define REAPERAPI_WANT_GetMainHwnd
#define REAPERAPI_WANT_GetMediaTrackInfo_Value
#define REAPERAPI_WANT_GetPlayPositionEx
#define REAPERAPI_WANT_GetPlayStateEx
#define REAPERAPI_WANT_GetSelectedTrack
#define REAPERAPI_WANT_GetSetMediaTrackInfo_String
#define REAPERAPI_WANT_GetSet_ArrangeView2
#define REAPERAPI_WANT_GetThingFromPoint
#define REAPERAPI_WANT_GetToggleCommandState
#define REAPERAPI_WANT_GetTrack
#define REAPERAPI_WANT_GetTrackFromPoint
#define REAPERAPI_WANT_InsertMedia
#define REAPERAPI_WANT_InsertTrackAtIndex
#define REAPERAPI_WANT_PCM_Source_CreateFromFile
#define REAPERAPI_WANT_PCM_Source_Destroy
#define REAPERAPI_WANT_PlayPreview
#define REAPERAPI_WANT_PreventUIRefresh
#define REAPERAPI_WANT_SetEditCurPos2
#define REAPERAPI_WANT_SetMediaTrackInfo_Value
#define REAPERAPI_WANT_SetOnlyTrackSelected
#define REAPERAPI_WANT_SnapToGrid
#define REAPERAPI_WANT_StopPreview
#define REAPERAPI_WANT_TrackFX_AddByName
#define REAPERAPI_WANT_TrackFX_Show
#define REAPERAPI_WANT_Undo_BeginBlock2
#define REAPERAPI_WANT_Undo_EndBlock2
#define REAPERAPI_WANT_UpdateArrange
#define REAPERAPI_WANT_plugin_register
#include "reaper_plugin_functions.h"

namespace sonicator::rea
{
namespace
{
reaper_plugin_info_t* pluginInfo = nullptr;
int actionCommand = 0;
int showActionCommand = 0;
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
#ifdef _WIN32
RECT lastDockedClientRect {};
#endif

bool isBrowserHwnd(HWND hwnd)
{
    auto* window = BrowserWindow::existing();
    if (browserHandle == nullptr || hwnd == nullptr || window == nullptr || ! window->isVisible())
        return false;
#ifdef _WIN32
    return hwnd == browserHandle || IsChild(browserHandle, hwnd) != FALSE;
#else
    return hwnd == browserHandle || macIsDescendantView(browserHandle, hwnd);
#endif
}

bool isTextEditorFocused()
{
    auto* window = BrowserWindow::existing();
    if (window == nullptr || ! window->isVisible()) return false;
    auto* focused = juce::Component::getCurrentlyFocusedComponent();
    if (focused == nullptr) return false;
    if (focused != window && ! window->isParentOf(focused)) return false;
    return dynamic_cast<juce::TextEditor*>(focused) != nullptr
           || focused->findParentComponentOfClass<juce::TextEditor>() != nullptr;
}

bool isKeyboardMessage(UINT message)
{
    switch (message)
    {
        case WM_KEYDOWN:
        case WM_KEYUP:
        case WM_CHAR:
        case WM_SYSKEYDOWN:
        case WM_SYSKEYUP:
#ifdef WM_DEADCHAR
        case WM_DEADCHAR:
#endif
#ifdef WM_SYSCHAR
        case WM_SYSCHAR:
#endif
#ifdef WM_SYSDEADCHAR
        case WM_SYSDEADCHAR:
#endif
#ifdef WM_UNICHAR
        case WM_UNICHAR:
#endif
            return true;
        default:
            return false;
    }
}

int browserAccelerator(MSG* message, accelerator_register_t*)
{
    // While the keyboard focus is inside the dock, the panel owns the keys: without this REAPER
    // maps every letter (including WM_CHAR) to an Action List command and the search field never
    // sees what is typed. Keep Alt+F4 and bare Alt menu behavior intact on Windows.
    if (message == nullptr || ! isKeyboardMessage(message->message)) return 0;
#ifdef _WIN32
    if ((message->message == WM_SYSKEYDOWN || message->message == WM_SYSKEYUP)
        && (message->wParam == VK_F4 || message->wParam == VK_MENU))
        return 0;
#endif
    return isBrowserHwnd(message->hwnd) ? -1 : 0;
}

int browserHwndInfo(HWND hwnd, INT_PTR infoType)
{
    if (! isBrowserHwnd(hwnd)) return 0;
    const bool textFocused = isTextEditorFocused();
    if (infoType == 0) return textFocused ? 1 : -1;
    if (infoType == 1) return textFocused ? 1 : 0;
    return 0;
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
    auto* window = BrowserWindow::existing();
    if (window == nullptr) return;
    auto* panel = window->browserPanel();
    auto* peer = window->getPeer();
    juce::String extra;
#ifdef _WIN32
    if (peer != nullptr)
    {
        auto* hwnd = (HWND) peer->getNativeHandle();
        RECT client {};
        GetClientRect(hwnd, &client);
        extra = " winVis=" + juce::String(IsWindowVisible(hwnd) ? "yes" : "no")
              + " client=" + juce::String(client.right - client.left) + "x"
              + juce::String(client.bottom - client.top);
    }
#endif
    log(when
             + " window visible=" + (window->isVisible() ? "yes" : "no")
             + " showing=" + (window->isShowing() ? "yes" : "no")
             + " size=" + juce::String(window->getWidth()) + "x" + juce::String(window->getHeight())
             + " peer=" + (peer != nullptr ? "yes" : "no")
             + extra
             + " panel=" + (panel != nullptr
                                ? (panel->isShowing() ? "showing" : "not showing")
                                  + juce::String(" ") + juce::String(panel->getWidth()) + "x"
                                  + juce::String(panel->getHeight())
                                : juce::String("none")));
}

#ifdef _WIN32
// When __startup.lua opens ReaSonicator while REAPER's docker is still settling its startup layout,
// JUCE 8's Direct2D swap chain can miss a valid WM_SHOWWINDOW/bounds transition and stay blank
// until a tab switch toggles the child HWND visibility. Refresh bounds and toggle visibility when
// needed so Direct2DHwndContext::handleShowWindow() attaches to the settled docked client area.
void refreshDockedSurface(HWND hwnd, bool reactivateIfHidden, bool forceVisibilityToggle)
{
    auto* window = BrowserWindow::existing();
    if (hwnd == nullptr || hwnd != browserHandle || window == nullptr || ! window->isVisible()
        || ! IsWindow(hwnd))
        return;
    if (DockIsChildOfDock != nullptr && DockIsChildOfDock(hwnd, nullptr) < 0) return;

    if (DockWindowRefreshForHWND != nullptr) DockWindowRefreshForHWND(hwnd);
    if (! IsWindowVisible(hwnd))
    {
        if (reactivateIfHidden && DockWindowActivate != nullptr) DockWindowActivate(hwnd);
        if (! IsWindowVisible(hwnd)) return;
    }

    RECT client {};
    GetClientRect(hwnd, &client);
    const int width = client.right - client.left;
    const int height = client.bottom - client.top;
    if (width <= 0 || height <= 0) return;

    if (auto* peer = window->getPeer()) peer->handleMovedOrResized();

    const bool sizeChanged = width != (lastDockedClientRect.right - lastDockedClientRect.left)
                          || height != (lastDockedClientRect.bottom - lastDockedClientRect.top);
    if (forceVisibilityToggle || sizeChanged)
    {
        const bool hadFocus = (GetFocus() == hwnd || IsChild(hwnd, GetFocus()) != FALSE);
        ShowWindow(hwnd, SW_HIDE);
        ShowWindow(hwnd, SW_SHOWNA);
        SetWindowPos(hwnd, HWND_TOP, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_FRAMECHANGED);
        if (hadFocus) SetFocus(hwnd);
        lastDockedClientRect = client;
    }

    RedrawWindow(hwnd, nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW | RDW_ALLCHILDREN);
    window->resized();
    window->repaint();
    if (auto* panel = window->browserPanel())
    {
        panel->resized();
        panel->repaint();
    }
}
#endif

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
    if (actionCommand != 0 && command == actionCommand)
    {
        toggleBrowser();
        return 1;
    }
    if (showActionCommand != 0 && command == showActionCommand)
    {
        showBrowser();
        return 1;
    }
    return 0;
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
#ifdef _WIN32
    if (browserHandle != hwnd) lastDockedClientRect = {};
#endif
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
    const bool wasDocked = docked;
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
    if (DockWindowRefreshForHWND != nullptr) DockWindowRefreshForHWND(hwnd);
#ifdef _WIN32
    refreshDockedSurface(hwnd, true, true);
    juce::Timer::callAfterDelay(200, [hwnd, wasDocked]
    {
        refreshDockedSurface(hwnd, ! wasDocked, ! wasDocked);
    });
    juce::Timer::callAfterDelay(600, [hwnd]
    {
        refreshDockedSurface(hwnd, false, false);
    });
#else
    juce::ignoreUnused(wasDocked);
#endif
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
    if (browserHandle != nullptr && DockWindowRemove != nullptr && DockIsChildOfDock != nullptr
        && DockIsChildOfDock(browserHandle, nullptr) >= 0)
        DockWindowRemove(browserHandle);
    if (auto* window = BrowserWindow::existing()) window->setVisible(false);
    previewStop();
}

bool isBrowserVisible()
{
    auto* window = BrowserWindow::existing();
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

    static custom_action_register_t showAction {};
    showAction.uniqueSectionId = 0;
    showAction.idStr = "REASONICATOR_SHOW";
    showAction.name = "ReaSonicator: Show browser";
    showAction.extra = nullptr;
    showActionCommand = plugin_register("custom_action", &showAction);
    debugLog("show action id=" + juce::String(showActionCommand));

    plugin_register("hookcommand2", (void*) commandHook);
    plugin_register("<accelerator", &keyboard);
    plugin_register("hwnd_info", (void*) browserHwndInfo);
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
    {
        plugin_register("-hwnd_info", (void*) browserHwndInfo);
        plugin_register("-accelerator", &keyboard);
    }
    browserHandle = nullptr;
#ifdef _WIN32
    lastDockedClientRect = {};
#endif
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

DropTarget probeDropTarget(juce::Point<int> logicalScreenPos)
{
    DropTarget result;
    auto* project = EnumProjects(-1, nullptr, 0);
    if (project == nullptr) return result;

    int sx = logicalScreenPos.x;
    int sy = logicalScreenPos.y;
#ifdef _WIN32
    POINT pt {};
    if (GetCursorPos(&pt) != FALSE)
    {
        sx = (int) pt.x;
        sy = (int) pt.y;
    }
    else
    {
        pt.x = (LONG) sx;
        pt.y = (LONG) sy;
    }
    if (browserHandle != nullptr && IsWindow(browserHandle))
    {
        RECT browserRect {};
        if (GetWindowRect(browserHandle, &browserRect) != FALSE && PtInRect(&browserRect, pt) != FALSE)
            return result;
    }
#endif

    char info[256] {};
    MediaTrack* track = nullptr;
    if (GetThingFromPoint != nullptr)
        track = GetThingFromPoint(sx, sy, info, (int) sizeof(info));
    if (track == nullptr && GetTrackFromPoint != nullptr)
        track = GetTrackFromPoint(sx, sy, nullptr);

    const auto infoText = juce::String::fromUTF8(info);
    bool overArrangeWindow = false;
#ifdef _WIN32
    HWND arrangeHwnd = nullptr;
    if (GetMainHwnd != nullptr)
    {
        if (HWND mainHwnd = GetMainHwnd())
        {
            arrangeHwnd = GetDlgItem(mainHwnd, 1000);
            if (arrangeHwnd != nullptr && IsWindow(arrangeHwnd))
            {
                RECT arrangeRect {};
                if (GetWindowRect(arrangeHwnd, &arrangeRect) != FALSE && PtInRect(&arrangeRect, pt) != FALSE)
                    overArrangeWindow = true;
            }
        }
    }
#endif

    const bool overReaperArea = track != nullptr
        || infoText.startsWith("arrange")
        || infoText.startsWith("tcp")
        || infoText.startsWith("spacer")
        || infoText.startsWith("ruler")
        || overArrangeWindow;
    if (! overReaperArea) return result;

    result.overReaper = true;
    if (track != nullptr)
    {
        const int trackNum = (int) GetMediaTrackInfo_Value(track, "IP_TRACKNUMBER");
        if (trackNum > 0) result.trackIndex = trackNum - 1;
    }

    result.timeSeconds = juce::jmax(0.0, GetCursorPositionEx(project));
    result.hasTime = true;
#ifdef _WIN32
    if (arrangeHwnd != nullptr && IsWindow(arrangeHwnd) && GetSet_ArrangeView2 != nullptr)
    {
        RECT client {};
        POINT tl { 0, 0 };
        if (GetClientRect(arrangeHwnd, &client) != FALSE && ClientToScreen(arrangeHwnd, &tl) != FALSE)
        {
            const int clientW = (int) (client.right - client.left);
            if (clientW > 0 && sx >= (int) tl.x && sx <= (int) tl.x + clientW)
            {
                double viewStart = 0.0;
                double viewEnd = 0.0;
                GetSet_ArrangeView2(project, false, 0, 0, &viewStart, &viewEnd);
                if (viewEnd > viewStart)
                {
                    double t = viewStart + ((double) (sx - (int) tl.x) / (double) clientW) * (viewEnd - viewStart);
                    if (GetToggleCommandState != nullptr && GetToggleCommandState(1157) == 1 && SnapToGrid != nullptr)
                        t = SnapToGrid(project, t);
                    result.timeSeconds = juce::jmax(0.0, t);
                }
            }
        }
    }
#endif
    return result;
}

juce::String insertMultiple(const juce::StringArray& paths, MultiInsertMode mode,
                            std::optional<DropTarget> target)
{
    auto existing = ExternalFileDrag::existingPaths(paths);
    if (existing.isEmpty()) return "No valid audio files selected";
    juce::StringArray problems;
    auto files = ExternalFileDrag::materialiseForDrag(existing, ExternalFileDrag::dragCacheFolder(), problems);
    if (files.isEmpty())
        return problems.isEmpty() ? juce::String("No valid audio files to insert")
                                  : problems.joinIntoString("; ");

    auto* project = EnumProjects(-1, nullptr, 0);
    if (project == nullptr) return "No active REAPER project";

    const auto savedCursor = GetCursorPositionEx(project);
    double startPosition = savedCursor;
    if (target.has_value() && target->hasTime)
    {
        startPosition = juce::jmax(0.0, target->timeSeconds);
    }
    else if ((GetPlayStateEx(project) & (1 | 2 | 4)) != 0)
    {
        startPosition = juce::jmax(0.0, GetPlayPositionEx(project));
    }

    const int trackCount = CountTracks != nullptr ? juce::jmax(0, CountTracks(project)) : 0;
    int baseTrackIndex = -1;
    if (target.has_value() && target->trackIndex >= 0 && target->trackIndex < trackCount)
        baseTrackIndex = target->trackIndex;
    else if (auto* selectedTrack = GetSelectedTrack(project, 0))
    {
        const int num = (int) GetMediaTrackInfo_Value(selectedTrack, "IP_TRACKNUMBER");
        if (num > 0) baseTrackIndex = num - 1;
    }

    if (Undo_BeginBlock2 != nullptr) Undo_BeginBlock2(project);
    if (PreventUIRefresh != nullptr) PreventUIRefresh(1);

    juce::String error;
    int insertedCount = 0;

    if (mode == MultiInsertMode::sequential)
    {
        if (baseTrackIndex < 0)
        {
            if (InsertTrackAtIndex == nullptr)
            {
                error = "Select a REAPER track first";
            }
            else
            {
                InsertTrackAtIndex(trackCount, true);
                baseTrackIndex = trackCount;
            }
        }
        if (error.isEmpty() && (baseTrackIndex < 0 || baseTrackIndex > 0x7fff))
            error = "Cannot insert on this track";

        if (error.isEmpty())
        {
            double cursor = startPosition;
            for (const auto& file : files)
            {
                double length = 0.0;
                if (auto* source = PCM_Source_CreateFromFile(file.toRawUTF8()))
                {
                    const double sourceLength = source->GetLength();
                    if (source->IsAvailable() && std::isfinite(sourceLength) && sourceLength > 0.0)
                        length = sourceLength;
                    PCM_Source_Destroy(source);
                }

                SetEditCurPos2(project, cursor, false, false);
                const int inserted = InsertMedia(file.toRawUTF8(), 512 | (baseTrackIndex << 16));
                if (inserted > 0)
                {
                    ++insertedCount;
                    cursor = length > 0.0 ? (cursor + length) : GetCursorPositionEx(project);
                }
            }
            if (insertedCount == 0) error = "REAPER could not insert these files";
        }
    }
    else
    {
        if (InsertTrackAtIndex == nullptr)
        {
            error = "REAPER track creation API is unavailable";
        }
        else
        {
            const int insertIdx = (baseTrackIndex >= 0) ? (baseTrackIndex + 1) : trackCount;
            for (int i = 0; i < files.size(); ++i)
            {
                const int targetTrack = insertIdx + i;
                if (targetTrack < 0 || targetTrack > 0x7fff) break;
                InsertTrackAtIndex(targetTrack, true);
                SetEditCurPos2(project, startPosition, false, false);
                if (InsertMedia(files[i].toRawUTF8(), 512 | (targetTrack << 16)) > 0)
                    ++insertedCount;
            }
            if (insertedCount == 0) error = "REAPER could not insert these files";
        }
    }

    SetEditCurPos2(project, savedCursor, false, false);
    if (PreventUIRefresh != nullptr) PreventUIRefresh(-1);
    if (UpdateArrange != nullptr) UpdateArrange();
    if (Undo_EndBlock2 != nullptr)
        Undo_EndBlock2(project,
                       mode == MultiInsertMode::sequential
                           ? "ReaSonicator: Insert samples sequentially"
                           : "ReaSonicator: Insert samples on separate tracks",
                       -1);
    return error;
}

LoadInPlayResult loadSampleInSonicatorPlay(const juce::String& path)
{
    const juce::File sampleFile(path);
    if (path.isEmpty() || ! sampleFile.existsAsFile())
        return { LoadInPlayStatus::failed, "That file is not on disk" };

    auto* project = EnumProjects(-1, nullptr, 0);
    if (project == nullptr)
        return { LoadInPlayStatus::failed, "No active REAPER project" };
    if (InsertTrackAtIndex == nullptr || GetTrack == nullptr || TrackFX_AddByName == nullptr)
        return { LoadInPlayStatus::failed, "REAPER FX creation API is unavailable" };

    const int trackCount = CountTracks != nullptr ? juce::jmax(0, CountTracks(project)) : 0;
    int insertIdx = trackCount;
    if (auto* selected = GetSelectedTrack(project, 0))
    {
        const int num = (int) GetMediaTrackInfo_Value(selected, "IP_TRACKNUMBER");
        if (num > 0 && num <= trackCount) insertIdx = num;
    }

    // Write pending handoff BEFORE instantiating the plugin so PlayProcessor consumes it in its ctor.
    const auto sf = settingsFile();
    playHandoff::writePendingLoad(sf, sampleFile);

    if (Undo_BeginBlock2 != nullptr) Undo_BeginBlock2(project);
    if (PreventUIRefresh != nullptr) PreventUIRefresh(1);

    InsertTrackAtIndex(insertIdx, true);
    MediaTrack* track = GetTrack(project, insertIdx);
    if (track == nullptr)
    {
        playHandoff::clearPendingLoad(sf);
        if (PreventUIRefresh != nullptr) PreventUIRefresh(-1);
        if (Undo_EndBlock2 != nullptr) Undo_EndBlock2(project, "ReaSonicator: Load in SONICATOR Play", -1);
        return { LoadInPlayStatus::failed, "Could not create a new track in REAPER" };
    }

    static const char* candidates[] = {
        "VST3i: SONICATOR Play",
        "VST3i: SONICATOR Play (Ilya Orange)",
        "VST3: SONICATOR Play",
        "AUi: SONICATOR Play",
        "AUi: Ilya Orange: SONICATOR Play",
        "SONICATOR Play"
    };
    int fxIdx = -1;
    for (const auto* name : candidates)
    {
        fxIdx = TrackFX_AddByName(track, name, false, -1);
        if (fxIdx >= 0) break;
    }

    if (fxIdx < 0)
    {
        playHandoff::clearPendingLoad(sf);
        if (DeleteTrack != nullptr) DeleteTrack(track);
        if (PreventUIRefresh != nullptr) PreventUIRefresh(-1);
        if (UpdateArrange != nullptr) UpdateArrange();
        if (Undo_EndBlock2 != nullptr) Undo_EndBlock2(project, "ReaSonicator: Check SONICATOR Play", -1);
        return { LoadInPlayStatus::pluginNotInstalled, "SONICATOR Play plugin is not installed in REAPER" };
    }

    if (GetSetMediaTrackInfo_String != nullptr)
    {
        juce::String trackName = sampleFile.getFileNameWithoutExtension().substring(0, 120);
        char nameBuf[256] {};
        trackName.copyToUTF8(nameBuf, sizeof(nameBuf));
        GetSetMediaTrackInfo_String(track, "P_NAME", nameBuf, true);
    }
    if (SetMediaTrackInfo_Value != nullptr)
    {
        // Bit 12 (4096) = MIDI, bits 5..10 = physical input 63 (All MIDI inputs), bits 0..4 = channel 0 (All channels).
        constexpr double kAllMidiInputsAllChannels = (double) (4096 | (63 << 5));
        SetMediaTrackInfo_Value(track, "I_RECINPUT", kAllMidiInputsAllChannels);
        SetMediaTrackInfo_Value(track, "I_RECARM", 1.0);
        SetMediaTrackInfo_Value(track, "I_RECMON", 1.0);
    }
    if (SetOnlyTrackSelected != nullptr)
        SetOnlyTrackSelected(track);
    if (TrackFX_Show != nullptr)
        TrackFX_Show(track, fxIdx, 3); // show floating plugin window

    if (PreventUIRefresh != nullptr) PreventUIRefresh(-1);
    if (UpdateArrange != nullptr) UpdateArrange();
    if (Undo_EndBlock2 != nullptr)
        Undo_EndBlock2(project, "ReaSonicator: Load sample in SONICATOR Play", -1);

    return { LoadInPlayStatus::loaded, {} };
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
