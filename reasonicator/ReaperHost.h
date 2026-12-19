#pragma once
// The only header the rest of ReaSonicator sees. REAPER's SDK declares Windows and SWELL types and
// a large table of function pointers, so it stays inside ReaperHost.cpp: nothing here pulls it into
// a JUCE translation unit.
#include <juce_core/juce_core.h>
#include <juce_graphics/juce_graphics.h>
#include <functional>
#include <optional>

namespace sonicator::rea
{
// One line in %TEMP%\reasonicator.log, only when REASONICATOR_LOG is set. Every diagnostic below
// goes through here, so a report can name what the host did without a debugger.
void log(const juce::String& line);

// Called from REAPER's message thread once the action is invoked with the panel hidden.
using ToggleHandler = std::function<void()>;

// Resolves the API and registers the Action List command. `pluginInfo` is REAPER's
// reaper_plugin_info_t; it is taken as void* so the SDK type never leaves ReaperHost.cpp.
bool initialise(void* pluginInfo, ToggleHandler onToggle);
void shutdown();

int commandId();
void toggleBrowser();
void showBrowser();
void hideBrowser();
bool isBrowserVisible();
// True while REAPER has the browser window in one of its dockers.
bool isBrowserDocked();

// Playback through REAPER's preview engine: it borrows the project's audio device, starts no
// transport and creates no project elements.
bool previewStart(const juce::String& path, double start = 0.0);
bool seekPreview(double seconds);
std::optional<double> previewPosition();
void setPreviewGain(double gain);
void previewStop();
bool previewIsPlaying();
// True while REAPER's own transport is playing or recording. The browser's preview yields to it.
bool transportIsPlaying();

enum class MultiInsertMode
{
    sequential,
    separateTracks,
};

struct DropTarget
{
    bool overReaper = false;
    int trackIndex = -1;
    bool hasTime = false;
    double timeSeconds = 0.0;
};

// Last resort for the drag: REAPER's own import command, one file per call, in the given order.
void insertFiles(const juce::StringArray& paths);
// Returns an explanation if REAPER cannot insert the file on the selected track.
juce::String insertAtPlayhead(const juce::String& path);
// Inspects whether a screen point lands over REAPER's arrangement/TCP and resolves track & time.
DropTarget probeDropTarget(juce::Point<int> logicalScreenPos);
// Inserts multiple files either sequentially on one track or on newly created separate tracks.
juce::String insertMultiple(const juce::StringArray& paths, MultiInsertMode mode,
                            std::optional<DropTarget> target = std::nullopt);

enum class LoadInPlayStatus
{
    loaded,
    pluginNotInstalled,
    failed,
};

struct LoadInPlayResult
{
    LoadInPlayStatus status = LoadInPlayStatus::failed;
    juce::String message;
};

// Creates a new track with the SONICATOR Play instrument and hands off the sample path.
// Returns pluginNotInstalled without leaving an empty track when REAPER cannot find the plugin.
LoadInPlayResult loadSampleInSonicatorPlay(const juce::String& path);

} // namespace sonicator::rea
