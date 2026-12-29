#import "../style.typ": *

#chapter(23, "Settings",
  lead: [One panel holds appearance, catalog maintenance, editing policy, audio devices, keys, plug-ins and the three actions that can reach the network.],
  inthis: (
    [Theme, interface scale and language],
    [Move, open, relocate and back up the catalog],
    [Search behaviour, editing policy and workspace reset],
    [Audio & MIDI, Hotkeys and Plugins],
    [Update check, contribution and REPORT],
  ),
)[

#shot("/docs/manual/assets/settings-general.png", [Figure 23.1 — Settings → General. The catalog path is the shared database; the buttons below it move, open, relocate or back it up. The path is shortened in this plate.], width: 100%)

Settings opens from the header. The last used page is remembered. In the DAW plug-in the panel is
embedded in the editor and the pages that need the application — audio devices, catalog switching —
are hidden.

#section("Appearance and language")

- *Theme*: System, Dark or Light. System follows the operating system and changes live.
- *Interface scale*: 100%, 110%, 125% or 150%. The chosen scale is applied to the whole window; the
  plug-in scales its own component tree, never the host.
- *Reduce motion*: appearance changes happen in place. The round tag menu opens and closes without
  its transition, its pills do not grow as the pointer approaches, and its blurred plate is drawn as
  a flat glass shade; the tag map stops its slow sway. Nothing else changes, so no control moves
  away from the pointer.
- *Interface language*: English is the only language in this build. The setting is stored so later
  translations can use it; it changes nothing yet.

#section("The catalog")

The *Library* block shows the current database path and four actions:

- *Move catalog…* opens a folder picker. Choose a folder to transfer the database under its current
  name. Sonicator compares every database page and checks SQLite integrity before switching.
  It confirms the saved location before removing the old file. Large catalogs can take a while.
  Choose another folder if the name is taken. Close other catalog users before moving.
- *Open catalog…* opens an existing SONICATOR catalog. A file that is not a catalog is refused with a
  message.
- *Relocate folders…* maps old roots to new ones after the samples moved. Each old root is paired with
  a new folder, relative structure is preserved, and analysis, tags, stars, hashes and metadata are
  kept. A `<catalog>.relocate-<timestamp>.sqlite` backup is written before anything is rewritten.
- *Backup database* writes a consistent SQLite copy to `Sonicator/backups/` beside the database. The
  live file and its WAL are never copied as raw files.

Below them, *Cache spectrograms* keeps a whole-file picture per file so the Preview card opens
instantly, and *Clear cache* deletes every cached entry. *Spectra* names the folder those files are
written to, with *Folder...* to choose another drive and *Default* to return; the line under it
reports how many files and megabytes the cache holds. The cache is accelerator data, not catalog
data: choosing another folder moves nothing, never deletes an entry, and only new spectrograms land
in the new place.

#warning[
  There is no automatic backup rotation. A very large catalog can pause the window while the copy runs,
  because the backup goes through SQLite on the UI thread. Make a backup before a big relocation or a
  rescan, not during one.
]

Relocation checks a sample of 200 paths and warns when the chosen folder looks wrong. Folder structure
inside each root must be preserved: the tool rewrites stored paths, it does not copy audio. Running it
twice on the same library is unnecessary; one successful relocation per machine is enough.

#section("Search")

*Open search history on click* decides what a click in the search field does. Off, the click places
the caret so typing starts at once, and the clock button at the right of the field opens the last ten
searches. On, the history opens on the click itself, as earlier builds did. The setting applies to the
standalone application and to the DAW plug-in, and it is stored in `settings.json`.

#section("Editing")

*Always overwrite original files* makes *Save* in the waveform editor and *Normalize selected* replace
a WAV, AIFF or FLAC without asking. Other formats still save as a new copy. The prompt for unsaved
edits before leaving a file stays on either way.

Leave this off until you trust the editor. With it off, both actions ask with the file name and the
choice between overwrite, save copy and cancel.

#section("Workspace")

*Reset panel layout* restores the folder, Analysis and preview dividers to their defaults, plus the
Favorites height. It does not touch the window size, table columns or shortcuts. Double-clicking a
single divider restores only that panel.

#section("Audio & MIDI")

This page selects the output device and, for MIDI Preview, the input devices. The application opens no
microphone input. The plug-in has no device page at all: the host owns the device.

#section("Plugins")

*Plugins* lists the modules this build ships and switches them on or off. A module adds a capability
to the application itself: a classification, a command or a readable format. Nothing is installed from
outside in this build, and no third-party code runs.

*Sound Design categories* is the first module and is off by default. Switched on, it adds a
*CATEGORY* column, a *Category* filter and the `category:` search term, and uses the Universal
Category System vocabulary (FOLEY, FOOTSTEPS, WEAPONS, AMB and so on). Assign a category from a
sample's context menu, *Category → subcategory*; *Clear category* removes it. A UCS file name such
as `FEETHmn_Footsteps-Concrete_01.wav` can be read with *Import category from file names* in the
same menu or in a folder's menu: only a CatID the vocabulary knows is accepted, and a category you
assigned by hand is never replaced by an import. Switching the module off hides those controls and
drops the active category filter; the categories you assigned stay in the catalog and return when it
is switched on again.

A regular rescan reads embedded CatIDs. Non-musical sound effects use *FX* by default
and show `n/a` for automatic BPM and Key. Manual choices take priority.

In the standalone app, *Category → Write UCS tags to files...* writes each selected
file's catalog category into its metadata. Files without a valid category are skipped.
*Remove UCS tags from files...* clears embedded fields and keeps manual catalog choices.
Both commands ask for confirmation, verify the decoded audio and save originals in
*Sonicator Backups* on drive D when available on Windows, otherwise in Documents.
WAV uses iXML. AIFF, MP3, FLAC, Ogg Vorbis, M4A and AAC edits are limited to 256 MiB
per file. Links, protected exports and unsupported layouts are skipped.

#section("Hotkeys")

*Hotkeys* is the command browser described in chapter 24.

#section("Update check")

*Settings → About → Check for updates* asks `api.github.com` for the newest published release and
compares it with the running version. The standalone also checks once, three seconds after launch;
only a genuinely newer release opens a window that shows what changed in that version, with *Release
notes*, *Download from GitHub* for this platform, *Gumroad* and a *Support SONICATOR* row with
*Ko-fi* and *Boosty*. If the release carries no notes, the window says so and the download still
works. A failed check is silent. The request carries the application version in its
user agent and the project name in the URL. It sends no catalog, file, path, machine or account data.
The plugin never checks.

#section("Contribute anonymous feedback")

*Settings → General → Privacy & data → Contribute anonymous feedback to improve classification
models* is off until you answer the question shown once at startup. While it is off, nothing is sent.

When it is on, a background request about once a day may carry:

- 14 acoustic measurements of a sample, rounded to 0.001;
- the type or tags you confirmed, and whether each is built in or your own;
- key and tempo when known;
- a random record id, the application version and `mac` or `win`;
- a random installation id created when you opted in.

It never carries audio, file name, folder or pack name, path, file hash, your name, computer name,
e-mail or address. An IP address is used for rate limiting and is not stored. Only rows recorded from
your own action are sent: a manual edit, or an AutoTag proposal you reviewed and applied. Tags applied
without review, and rows written before this version, stay local.

*What will be sent* shows the exact JSON of the next request. *Delete my contributed data* removes
every batch under your installation id, issues a new id and turns contribution off. A dataset or model
already released is rebuilt from the bucket each time, so the deleted data leaves the next release;
a copy someone already downloaded cannot be recalled.

A custom tag is text you typed, so it is the one field that could carry something personal by
accident. Tags that look like a path, an address or a URL are dropped, and tags are limited to 32
characters.

#section("REPORT")

*Settings → About → REPORT* opens a pre-filled GitHub issue in your browser. It contains the version, the
operating system, the last 60 log lines and, if the previous session crashed, its backtrace. Your home
folder becomes `~`, the catalog path becomes `<catalog>` and your account name becomes `<user>`. File
names stay, because a report without the failing file is rarely actionable. You read and edit the
report and submit it yourself; the application never posts it.

]
