#import "../style.typ": *

#chapter(4, "Folders and scanning",
  lead: [The catalog mirrors folders; it does not own them. This chapter covers adding roots, the five kinds of scan, and what happens when a folder moves or disappears.],
  inthis: (
    [Add a root and understand what a root is],
    [Pause, cancel and resume a scan],
    [Rescan, Rescan and analyze new files, Reanalyze all, Smart metadata and Analyze selected],
    [Missing roots, error rows and Remove from library],
    [Folder actions, ignored paths and the packs SONICATOR registers itself],
  ),
)[

#section("Roots and folders")

*LIBRARY → Add folder…* registers a folder as a root and indexes everything below it, recursively. The root
stays visible even when empty. When a registered root is inside another root, the library
shows it once under its parent. Other subfolders appear when they contain catalogued files.

WavPack files (`.wv`) support mono and stereo playback, including floating-point audio. Search for
`ext:wv` to see them. Hybrid files use the main stream only. Correction files (`.wvc`) are skipped.

A root is the unit for several actions. *Rescan* walks that root, *Rescan and analyze new files* adds what is new below
it, *Tag folder* applies a tag to everything catalogued below it. If you add one root per pack, those
actions stay precise; if you add your whole drive as one root, they become broad.

Two kinds of pack are registered automatically on macOS the first time they are found:

- Reason Packs: `~/Library/Application Support/Propellerhead Software/Packs`. WAV, AIFF and RX2 files
  are indexed normally; `_audio previews` and `Audio Previews` folders are skipped. A global setting
  stops the pack returning after you remove it.
- Ableton Factory Packs: `~/Music/Ableton/Factory Packs`. Playable WAV/AIFF and the rendered OGG
  previews under `Ableton Folder Info/Previews` are indexed; presets and `.asd` sidecars are not.

Samples inside Ableton packs that use the closed `able` codec are skipped by design: only Live can
decode them, so they are neither catalogued nor turned into error rows.

#section("The first scan and its controls")

New audio files appear in batches as SONICATOR walks the folders. You can search by name and
preview a file while its status is *Pending*. The analysis workers give the open folder priority
and keep processing other folders too. Containers may appear later, after a format check.

After discovery, SONICATOR reads audio headers, hashes files and measures the sound. The status bar shows files
and folders found during discovery. Once the amount of work is known, the bar tracks the current
stage. Elapsed time excludes pauses. Speed is in files per second. ETA estimates the time left
in this stage after enough files have finished. Long files may change the estimate.

Hover over the status for the current file and full counts. The summary distinguishes new and
changed files, skipped indexing work, analyzed and reused metadata, and errors. Spectral analysis
shows newly built and cached spectrograms separately.

In *Settings → General → Library*, choose *Analysis load*. Eco uses one worker, Balanced
uses two by default, Performance uses four, and Custom lets you choose one to eight.
*Unlimited* can use every available logical processor. It appears in red and asks
for confirmation. Overclocked or undervolted CPUs may become unstable under
sustained load. Use Unlimited at your own risk. If you saved Unlimited in 0.11.0,
0.11.1 starts in Balanced until you select and confirm Unlimited again.

Above four workers, indexing, Smart and spectral analysis increase concurrency gradually.
At high worker counts, analysis workers also take brief breaks. This does not
set a power or temperature limit. Choose Eco or Balanced for a lighter load.
During indexing or Smart analysis, click *Load* beside Pause to change the limit.
The two numbers show busy workers and the limit. Active decoders can finish their current
step before a lower limit takes effect. Spectral analysis reads the limit at startup.
Turn off *Run Smart analysis after indexing* to defer metadata work during ordinary scans.
Basic analysis still runs. Full scan always includes Smart analysis.

Before batch *Spectral analysis*, SONICATOR counts all missing or outdated spectra and
estimates their size from up to 128 of those files. Actual sizes depend on compression. If the estimate exceeds the
remaining cache allowance or free disk space, choose *Cancel* to change the folder or
limit, or *Continue* to proceed. Older spectra may be evicted when the cache fills.

Open *Issues* beside Pause to see the file, path, stage and reason for each failure. Hover
over a row to read long paths. After fixing the source or cache folder, choose *Retry indexing*,
*Retry metadata* or *Retry spectra*. Only unresolved files in that stage are retried. Successful
retries disappear from the list. *Clear list* dismisses the reports without changing files or
catalog records. The list belongs to the current session.

*No progress* means a worker has reported no progress on a file for 60 seconds. A slow drive
can also trigger this warning. The file path is saved locally in `scan-stalls.log` beside the
application log. Cancel requests a stop as soon as the decoder returns.

While a job runs:

- *Pause* stops between files and keeps the position.
- *Resume* continues from the same point.
- *Cancel* keeps completed results and leaves newly discovered files awaiting analysis as *Pending*.

After cancellation or a restart, choose *Rescan* to continue. *Rescan and analyze new files* also
finishes pending files. Stars and tags stay with the file as measurements arrive.

#section("Five ways to scan")

The scan buttons look similar and do different things. Choose by what changed.

#data-table(
  header: ("Action", "What it does", "Use it when"),
  widths: (1.2fr, 2.4fr, 1.8fr),
  rows: (
    ("*Rescan*", "Walks the registered roots; analyzes new, changed and previously failed files; skips unchanged analyzed files. Reconciles missing records.", "Files were added, edited or deleted inside an existing root."),
    ("*Rescan and analyze new files*", "Analyzes new paths and finishes pending files. Does not mark missing records or rebuild image contents.", "You only added files and want the fastest pass."),
    ("*Reanalyze all*", "Recomputes every catalogued file after a stronger confirmation.", "After an analysis change, or to repair a damaged result."),
    ("*Smart metadata*", "Reads Type/BPM/Key/Genre candidates for missing, changed or old-version files, and runs the rhythm/tonal fallback when no metadata tempo exists.", "The smart columns are empty or stale; no audio analysis pass is needed."),
    ("*Analyze selected*", "Queues the chosen rows without stopping a running job.", "A handful of files failed or look wrong."),
  ),
)

*Rescan* and *Reanalyze all* ask for confirmation because they can take a long time. *Rescan and analyze new files* is
additive: it deliberately does not reconcile missing files. If a file disappeared, only *Rescan*
marks it missing.

#section("Missing roots, missing files and errors")

If a root itself is unavailable — an unplugged drive, a renamed folder — the scan stops with a
visible message and changes nothing. Records are not deleted.

A file that disappeared inside an available root is marked *Missing* in the Status column. Its tags,
stars and metadata stay. Put the file back and the next *Rescan* reconnects it by path. A file that
cannot be decoded keeps an error status with the reason; *Rescan* retries failed files. Nothing is
deleted automatically.

#tip[
  Missing files are a warning, not a cleanup tool. Deleting the audio and rescanning does not remove
  the row: it is marked Missing and keeps its tags. To remove rows, use *Remove from library…* below.
]

#section("Remove from library")

Right-click a folder in the sidebar and choose *Remove from library…*. This deletes that folder's
catalog rows, tags and analysis — from the catalog, not from disk. The confirmation names the folder
and explains the distinction. A removed folder also stays out of later scans, including a parent
root's rescan, until you add it again with *Add folder…*.

Removing a root unregisters it. Removing a subfolder leaves the root registered and removes only that
subtree.

*Move to trash* and *Delete completely* in the folder menu affect the entire folder on disk,
including files outside the catalog. Check the path before confirming. To recover a trashed
folder, restore it from the system Trash and add it again. Permanent deletion cannot be undone.

#section("Folder actions")

The folder menu carries the actions that make sense for a subtree:

- *Open in Finder* / *Open in Explorer* opens the real folder.
- *Scan folder* scans only that subtree: new, changed and failed files; unchanged files are skipped.

During discovery, the status area shows the current folder and counts of visited folders and found
files. The progress bar shows activity until the total is known, then advances during catalog
checks and audio analysis. Pause and Cancel stay available while the scan runs.
- *Full scan (index, metadata)* indexes the folder and its subfolders, then runs smart metadata.
  Each stage has its own progress and *Cancel* button. Run Full scan again to continue.
  Saved metadata is reused when the analyzer version, Sound Design setting, source and sidecar
  are unchanged. The first run after upgrading may refresh older results.
  Choose *Spectral analysis* separately to prepare spectrograms in bulk, or open the Spectrum
  tab to generate one for the selected file on demand.
- *Analyze smart metadata* re-runs the metadata pipeline for catalogued files below the folder
  without hashing or importing anything. This also refreshes up-to-date results.
- *Tag folder…* assigns one tag to the catalogued files below the folder, optionally including subfolders,
  after a confirmation that names the counts.
- *AutoTag folder…* runs the reviewable AutoTag pass for the subtree (chapter 8).
- *Rename folder…* changes the display name.
- *Set genre…* assigns a genre to the folder scope.
- *Reset tags…* removes the tag assignments below the folder (chapter 7).
- *Batch Processing…* runs a batch on the folder (chapter 21).
- *Add to favorites* pins the folder in the Favorites tree.

*All samples* is virtual and has no folder menu: there is no implicit whole-catalog tag or scan.

#section("Ignored paths")

A folder can be ignored instead of removed. An ignored path keeps its catalog rows but hides them
from the library. This is useful for a parent pack whose `_previews` folder you never
want to see. *Clear filters* does not reveal ignored paths; the library has a separate *show ignored*
state, and *Ignore* is reversible from the same folder menu.

]
