# ReaSonicator — the SONICATOR library inside REAPER

ReaSonicator is a native REAPER extension: the SONICATOR catalog as a browser window docked into
REAPER, for finding a sample and dragging it into the arrangement. It is not a plug-in on a track,
so it needs no FX slot and no free track, and it works while SONICATOR itself is closed.

What it does:

- search the whole library, or one folder and its subfolders;
- filter by program type, tag, tempo range, key, favorites;
- draw the waveform from the audio file and play it through REAPER's preview engine;
- drag one sample, a group of samples, or a highlighted waveform range into the arrangement.

What stays in the application: scanning, tagging, AutoTag, the batch converter, the editor,
Split by silence, Normalize, Extract, catalog switching and migration. The dock reads the library;
it does not manage it.

## Requirements

- REAPER 7 (7.84 or newer) on Windows x64 or macOS. Windows 32-bit and REAPER 6 are not supported.
- A SONICATOR library created by the application on the same machine. The extension opens the same
  path the application and the VST3 use: `AppSettings::defaultSettingsFile()`'s `databasePath`, or
  `defaultCatalogFile()` (`core/database/CatalogPaths.h`).

macOS builds the extension from the same REAPER SDK; `reasonicator/CMakeLists.txt` fetches WDL next
to it, because the SDK's `swell.h` include is relative to its own headers.

On macOS the module resolves the ONNX runtime through the shared core, so the package ships
`libonnxruntime.dylib` beside it and the module carries an `@loader_path` rpath instead of the build
tree's. The integration script installs both files and records them in
`UserPlugins/.reasonicator-files`; a runtime another extension already keeps there is moved to
`libonnxruntime.dylib.reasonicator-backup` once and restored when ReaSonicator is removed, so nothing
that belongs to someone else is deleted.

The two hosts take different things into their docker, and the window follows that. Windows takes the
window itself, so the browser is an ordinary document window there. macOS takes the peer's *view*:
the docker shows it, and the window it came from would be left behind as an empty frame that could be
closed — and closing it destroys the view the docker is showing. Every attempt to hide that frame
(making it invisible, moving it, ordering it out) ended with JUCE hiding the view too, so macOS uses
no frame at all: a plain component on a borderless peer, sized and laid out by `BrowserWindow::resized`
because nothing else gives a child panel its bounds. The docker tab is the whole chrome on that side.

The extension asks REAPER only for the functions it calls (`REAPERAPI_MINIMAL` plus
`REAPERAPI_WANT_*`) and then checks that set by name. A host that lacks an unused function — REAPER
7.84 on macOS has no take-marker calls — no longer refuses the whole extension; a missing function it
does call is named in the log and does refuse it.

## Build

The target is off by default and does not affect the application, VST3 or AU builds:

```bash
cmake -S . -B build -DSONICATOR_BUILD_REASONICATOR=ON
cmake --build build --config Release --target Reasonicator
```

`release-windows-installer` turns it on and builds `Reasonicator` with the application and VST3, so
a release package always carries the extension; the Windows CI job also builds it, so a change that
breaks the extension fails on the branch rather than on the release.

The result is `build/reasonicator/Release/reaper_reasonicator.dll`. The REAPER SDK is fetched by
`reasonicator/CMakeLists.txt` at configure time (`justinfrankel/reaper-sdk`, pinned commit) and only
its headers are used: the API is resolved at load time by `REAPERAPI_LoadAPI`.

## Install

A REAPER extension is loaded from REAPER's `UserPlugins` folder, so the installer connects it for the
user who ran the installer:

- Windows MSI: the **ReaSonicator for REAPER** feature (on by default when the build carries it)
  ships the DLL under `Program Files\SONICATOR\REAPER\` and copies it into
  `%APPDATA%\REAPER\UserPlugins` as the installing user. Its child feature **Open automatically when
  REAPER starts** is **off by default** (`Level="1000"`): only when checked does the installer add
  the marked block to `%APPDATA%\REAPER\Scripts\__startup.lua` that opens the browser when REAPER
  starts. The first startup edit leaves `__startup.lua.bak`; existing lines are never rewritten.
  Uninstalling removes the DLL and any marked startup block.
- macOS: the **ReaSonicator for REAPER** component ships the dylib and the same integration script at
  `/Library/Application Support/SONICATOR/REAPER/`; its postinstall copies the dylib into the
  logged-in user's `~/Library/Application Support/REAPER/UserPlugins`, handing the files back to
  them. Its child choice **Open automatically when REAPER starts** is **off by default**: only when
  checked does the installer append the marked block to `Scripts/__startup.lua`. No user logged in,
  or REAPER installed later, leaves the payload in place and the script to run by hand.

When the automatic step did not happen — a silent install from another account, a REAPER installed
later, a portable REAPER — the same step is one command from the installed folder:

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File "C:\Program Files\SONICATOR\REAPER\reaper-integration.ps1" -Action Install
```

```sh
/bin/sh "/Library/Application Support/SONICATOR/REAPER/reaper-integration.sh" --install
```

Add `-AddStartup` / `--with-startup` to also write the auto-open block to `Scripts/__startup.lua`;
use `-Action RemoveStartup` / `--remove-startup` to remove only that startup block while keeping the
extension installed. `-Action Uninstall` / `--uninstall` undoes the full install; `-Action Status` /
`--status` reports what is there without changing anything. Each `REAPER\README.txt` carries the same
instructions, and `docs/RELEASE_INSTALLERS.md#reasonicator-in-the-msi` records what the installer
does and what stays
a manual check. A portable REAPER keeps its own folder: copy the DLL into that installation's
`UserPlugins` by hand. The extension is x64, like the application, so REAPER must be 64-bit.

Restart REAPER. The extension is reached:

- from the **Action List** → `ReaSonicator: Show/Hide browser` on both platforms;
- from **Extensions → ReaSonicator** on Windows;
- optionally at start-up, if **Open automatically when REAPER starts** was selected in the installer
  (or `-AddStartup` / `--with-startup` was passed to the integration script), through the marked
  block in `Scripts/__startup.lua`.

macOS has no Extensions entry: adding a menu item needs SWELL's `AddMenuItem`, and the extension does
not link SWELL (it uses only REAPER's own API table). The two routes above are the supported ones
there.

The first open asks REAPER for the left docker. If the user has no docker on the left, REAPER puts
the tab into the docker it is already using: REAPER creates dockers when a window is dragged into an
edge, and there is no API to create one. Drag the tab left once; REAPER remembers the placement, and
the extension never moves it again.

## The panel

Top to bottom, as in the design:

1. search field, **Filters**, **History** and the **?** button that opens About;
2. the folder tree (roots and subfolders of the catalog);
3. the compact result list: name, type, tempo, key, favorite star;
4. the transport and the waveform of the selected sample.

**Auto Play** auditions a sample as soon as it is selected. **Hide empty and unsupported** uses
the catalog's existing silent-file and compatibility filter. Both checkboxes remember their state
independently of the standalone browser.

**Filters → Show metadata** toggles the second line of each result (type, BPM, key, and format
fallback). Turning it off makes rows more compact and leaves the active filters in place.

Drag across the waveform to select a range, then grab the highlighted area and drop it into the
arrangement. ReaSonicator prepares a WAV of the range in the `Sonicator/exports/drag/reasonicator`
media folder as soon as the selection is made. REAPER can reference that file from a saved project.
The waveform itself does not depend on a pre-existing REAPER peak cache.

Scroll over the waveform to zoom around the pointer. Shift-drag the highlighted area to move the
range. With Auto Play enabled, selecting or moving a range seeks the preview to its start while
you drag. The playhead shows the current preview position whenever it is inside the visible range.

Two splitters resize the tree and the preview block. Double-clicking the tree splitter folds the
tree away and brings it back. Proportions are stored in `AppSettings::reasonicatorLayout`, separately
from the standalone window and the plug-in editor, and restored against the current docker height
rather than as absolute pixels.

When the docker is short, blocks give way in this order: the tree first, then the waveform. The
result list keeps at least 96 px, because finding a sample is the reason the dock exists.

### Keys and gestures

| Gesture | Result |
|---|---|
| Shift+click, Cmd/Ctrl+click | range and additive selection |
| drag from a row | OS file drag; REAPER imports at the drop position |
| double-click a sample | insert on the selected REAPER track at the playhead, or the edit cursor when stopped |
| click the star | toggle favorite (written to the catalog) |
| Return, Space | play / stop the preview |
| play in the arrangement | ends the preview: the project has the room |
| Up/Down, PageUp/PageDown | move the cursor, Shift extends the selection |

While the dock has the keyboard focus it owns every key: the priority `<accelerator` hook hands the
window all keyboard messages (`WM_KEYDOWN`, `WM_CHAR`, `WM_KEYUP`, dead keys, and system keys
except Alt+F4/Alt), and `hwnd_info` reports the search field as a text field so REAPER skips global
and Action List shortcuts while typing. Clicking back into the arrangement returns REAPER's own
shortcuts at once.

The **Volume** slider under the orange waveform adjusts preview only. Double-click the slider to
reset it to 0 dB. Its level is saved separately from the standalone browser.

Group drag sends the files in the order they appear in the list. If REAPER refuses the OS drag, the
extension falls back to REAPER's own import command, one file at a time, in the same order.

## The catalog is the application's

The rules are the same as the VST3 plug-in's, because both are second windows on one file:

- the schema version is checked through a read-only connection (`core/database/CatalogCompatibility`);
- the catalog is opened with `SQLITE_OPEN_READWRITE` **without** `CREATE`: a window that finds
  nothing never leaves a file behind. If the file itself is read-only, the panel still browses and
  the star says so;
- no `CREATE`, `ALTER`, `PRAGMA user_version` or backup file is ever run by the extension;
- the one write is the favorite star (`SampleRepository::setStarred`), the same statement the
  application runs. Tags, type, tempo and key remain read-only in the dock.

Queries run on one worker thread and are delivered to the message thread; a newer request replaces a
pending one. `PRAGMA data_version` is read on that worker, never on REAPER's message thread: a page
query holds the connection lock, and waiting for it inside the host's message loop is what makes
REAPER stop responding. When the version changes (the application committed), the visible page and
the folder tree refresh without a restart.

## Diagnostics

Two environment variables help when something behaves differently in the host:

- `REASONICATOR_LOG=1` writes `%TEMP%\reasonicator.log`: the API load result, the Action List command
  id, the docker state after docking, and the duration of every page query.
- `REASONICATOR_AUTOSHOW=1` opens the browser 1.5 s after REAPER starts, so a scripted launch can
  check the docker without clicking.

Both are development aids. Neither changes behaviour when unset.

If REAPER itself hangs at startup, the log is the first check: a line with `load:` and `action id=`
means the extension loaded and handed control back, and the block is elsewhere in the host.

## Known limits

- Only source files REAPER can import are draggable. Container formats that need preparing
  (EMU `.ebl` is turned into a WAV through `ExternalFileDrag`, REX2 and sampler banks are refused
  with a reason) stay out of the first version.
- Tempo is filtered by ranges, not typed values; the key filter offers the twelve pitch classes and
  an optional mode.
- The list pages in blocks of 400 and asks for the next block when it reaches the end.
- No spectrogram, no Match BPM / Match Scale, no tag editing: those belong to the application and
  the plug-in.
