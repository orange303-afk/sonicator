#import "../style.typ": *

#chapter(22, "Inside the DAW",
  lead: [The same browser in two hosts: the SONICATOR plug-in on a track, and ReaSonicator as a tab in REAPER's docker. One shared catalog, read-only windows, and jobs that stay in the application.],
  inthis: (
    [The VST3 and AU versions, and ReaSonicator for REAPER],
    [The shared catalog and the read-only rule],
    [Project state and window size],
    [Match BPM and Match Scale],
    [What the DAW windows refuse to do],
  ),
)[

#section("Identity")

The plug-in is called *SONICATOR*, published as VST3 and AU by *Ilya Orange* (bundle id
`com.sonicator.plugin`). The AU is an instrument (`aumu`, subtype `Sncr`, manufacturer `Orng`); the
VST3 category is Instrument | Synth. On macOS it installs to `/Library/Audio/Plug-Ins/VST3` and
`/Library/Audio/Plug-Ins/Components`; on Windows the VST3 goes under Common Files.

It is a browser, not a sampler instrument. The instrument identity exists because hosts need a
category; audio comes from the host and the selected sample is auditioned through the host's device.


#section("One catalog, read-only")

The editor opens the catalog saved in the shared settings, or the default `sonicator.sqlite`. Tags,
stars, genres, BPM, favorites and theme changed in the plug-in are visible in the application and the
other way round. SQLite runs in WAL mode with a 5 s busy timeout, so short writes from both processes
coexist.

The application owns the schema. The plug-in opens the catalog with a read-only connection: no
`CREATE`, no `ALTER`, no migration, no backup file. If the catalog belongs to a different schema
version, the window explains which side is newer and leaves the file alone:

- an older schema: *This library belongs to an older SONICATOR…*;
- a newer schema: *This library was updated by a newer SONICATOR…*;
- a missing or invalid file: how to create the library in the application.

Every job that writes audio or changes the catalog stays in the application: adding roots, scans,
smart analysis, AutoTag, Split, Extract, Normalize selected, Batch Processing, folder removal, catalog
switching and relocation. The toolbar and the library menu show a one-line explanation instead of a
disabled button.

#plate("/docs/manual/assets/plugin.png", [Figure 22.1 — The plug-in window at 1400×820. Match BPM and Match Scale sit under the transport; the library is shared with the standalone application.])

#section("Project state")

Each DAW project stores a versioned XML block: the last folder, the selected sample and the editor
size. Opening a project selects the sample and shows its waveform without starting playback. Panel
sizes live in the shared settings, not in the project, so they are the same in every project. The
card's *Waveform* / *Spectrum* tabs work in the editor exactly as in the application, including on
the matched preview.

Unknown, truncated or foreign state blocks are ignored and fall back to defaults. A block larger than
64 KB is treated as foreign data. A window that cannot open the catalog never writes project state, so
a saved selection survives a closed or failed editor.

Dialogs are drawn inside the editor rather than as top-level windows, because hosts do not reliably
keep a plug-in's window above their own. The editor size is stored in the project, so a project
opens at the size it was saved with; panel sizes are shared through the settings file.

#section("Match BPM and Match Scale")

Two toggles below the transport exist only in the plug-in. Both start off in a new project and are
saved per instance.

- *Match BPM* reads the project tempo from the host and stretches a loop offline to
  `sourceBpm / hostBpm` (allowed 0.5–2.0). Pitch is unchanged. One-shots and files without an explicit
  loop structure are reported as not applicable instead of being guessed into a loop.
- *Match Scale* transposes to a chosen tonic (12 notes) and mode (major/minor). The interval is the
  shortest between tonics, −6…+6 semitones. A mode is never converted: A minor to C major reports
  *Mode mismatch; cannot match scale*; choose C minor instead. A tonal one-shot can be tuned to the
  chosen tonic from its pitch or root.

Both together apply time and pitch in one offline render. Rendering runs on one background worker
(latest request wins, 250 ms tempo debounce) with Rubber Band 3.3.0 R3. Nothing on the audio thread
reads files, SQLite or DSP.

The result is an immutable PCM24 WAV at the source rate under `exports/match/`.
It is project media: never cleaned automatically, never overwritten. A partial file is never published,
and two instances asking for the same key share one validated file. The catalog row stays the
original: tags, name and Analysis still describe the source; the matched WAV never becomes a row. Save,
Normalize and edit commands are disabled while a matched result is active.

Preview and drag use the matched file: the library row, a cloud point and a waveform selection all
resolve the same way. REX2 loops (`.rx2`) are supported by Match BPM and Match Scale using their
embedded tempo when no override is set. Selecting multiple rows and dragging them with Match enabled
prepares the matched batch on the background worker and drags the validated WAVs together. A pending
or blocked result starts no OS drag. MIDI stays original: notes play the untouched sampler, REX
slices and containers. Turning both toggles off restores the ordinary path.

#section("ReaSonicator for REAPER")

REAPER gets a second shape of the browser: a native extension, not a plug-in on a track. It appears
in REAPER's *Action List* as `ReaSonicator: Show/Hide browser`, and the Windows installer also adds an
*Extensions* entry. The tab docks wherever REAPER's docker is: drag it to the left edge once and
REAPER keeps it there. Closing the tab hides the window; the panel and its place in the docker stay.

The panel is built for a narrow column. From the top: the search field with *Filters* and *History*
and a *?* button that opens this book's About information; the folder tree with a collapsible
*Favorites* section above *All samples*; the compact result list with a right-click context menu;
then the transport, the orange waveform and a *Volume* slider for the audition. Dragging multiple
selected rows shows a live count badge and opens a placement dialog at the drop point to insert them
sequentially or on separate tracks.

Press *Enter* to search immediately. You can switch folders or change tags and types while
a search is running. The list follows your latest selection, including folders renamed in
SONICATOR. *Clear filters* also clears the search text and folder selection.

#data-table(
  header: ([*Gesture*], [*What happens*]),
  widths: (auto, 1fr),
  rows: (
    ([Click], [selects a sample and shows its waveform]),
    ([Up / Down], [moves through the list; Shift extends the selection]),
    ([Double-click], [inserts on the selected track at the playhead, or at the edit cursor when the transport is stopped]),
    ([Drag a row], [file drag into the arrangement, in the order the rows appear]),
    ([Drag on the waveform], [selects a range; the highlighted range drags out as a prepared WAV]),
    ([Shift-drag the range], [moves the selection without leaving the panel]),
    ([Mouse wheel], [zooms the waveform around the pointer]),
    ([Return or Space], [plays and stops the audition]),
  ),
)

*Auto Play* auditions a sample as soon as it is selected and follows a range you drag. While the panel
has the keyboard focus it owns every key, so letters reach the search field instead of firing the
Action List command they are bound to; clicking back into the arrangement returns REAPER's shortcuts
at once. Starting playback in the arrangement stops the audition.

Two more switches change what the list shows: *Hide empty and unsupported* uses the catalog's silent
file and compatibility filter, and *Filters → Show metadata* turns the second line of each row (type,
tempo, key) on and off. The preview volume, the row mode and the block heights are saved in their own
settings, separately from the application's window.

The catalog is the application's, opened existing-only: the extension never creates, migrates or
backs up the library, and the one write it makes is the favorite star. Tags, type, tempo and key stay
read-only here. A library from another schema version shows the same explanation as the plug-in.

#section("Installing the REAPER extension")

Both installers offer ReaSonicator as a component next to the application, VST3 and AU, and copy
the library file into `%APPDATA%\REAPER\UserPlugins` on Windows and
`~/Library/Application Support/REAPER/UserPlugins` on macOS. Opening the browser automatically when
REAPER starts is an opt-in checkbox (off by default): when selected, one marked block is appended to
REAPER's `Scripts/__startup.lua`. Your own lines in that file are kept, the first change leaves a
`.bak`, and uninstalling removes the library and exactly that block.

When the automatic step could not run — a silent install, REAPER installed later, a portable REAPER —
the same script finishes the job by hand. It is installed next to the extension and also takes
`--status` and `--uninstall`:

```bash
# macOS
/bin/sh "/Library/Application Support/SONICATOR/REAPER/reaper-integration.sh" --install
```

```powershell
# Windows
powershell -NoProfile -ExecutionPolicy Bypass -File "C:\Program Files\SONICATOR\REAPER\reaper-integration.ps1" -Action Install
```

The REAPER tab is Windows and macOS only in this edition; Linux packages carry the application alone.

#section("SONICATOR Play")

SONICATOR Play is a separate sampler instrument that reads the shared catalog. In the installer,
select *SONICATOR Play (VST3)* on Windows or *SONICATOR Play (VST3)* or *SONICATOR Play (Audio Unit)*
on macOS, then rescan your DAW's plug-ins. Open Play on an instrument track, find a sample in its
browser and play it from MIDI in *Oneshot*, *Loop*, *Slice* or *Instrument* mode.

Use the waveform to adjust start and end points, the loop range or individual slices. *Mod* opens
the modulation matrix, and *LFO* opens the two LFOs and sample-and-hold controls. Right-drag a
waveform range or slices to place the resulting audio in the DAW.
Click the star beside a file to change its favorite status in the shared catalog.

In Oneshot, choose *MSEG → Edit curve*. Double-click to add or remove a point. Drag points to move them, or drag between two points vertically to bend the segment. Choose a destination and depth, then select *Enable modulation*. The curve follows each note from its playback start to its end alongside the ADSR. Targets include pitch, gain, pan, cutoff, resonance and either LFO's depth or rate. Projects and Play presets remember the curve.

#plate("/docs/manual/assets/play-mseg.png", [Figure 22.2 — A four-point cutoff envelope over the Oneshot playback range. The horizontal centre line is neutral. Filled stars in Files mark shared favorites.])

See the #link("https://github.com/orange303-afk/sonicator/blob/v0.11.0/docs/PLAY.md")[SONICATOR Play guide]
for the controls and supported instruments.

With Play installed and scanned by REAPER, *Load to SONICATOR Play* in a ReaSonicator row menu
creates and arms an instrument track, enables all MIDI inputs and loads the selected sample.

#section("Limits")

- Sampler banks, tracker songs and disc entries (and split L/R stereo pairs) do not use Match in v1;
  the plug-in refuses them explicitly rather than matching only the first decoded part.
- Real-time warp, tempo ramps, DAW key autodetection and major↔minor conversion are not implemented.
- Host acceptance in Live 12, REAPER, Cubase 15 and Bitwig is still manual work. The AU acceptance
  command is `auval -v aumu Sncr Orng`.


]
