# Architecture

## Boundaries

`SonicatorCore` owns filesystem discovery, SQLite records, streaming DSP and preview transport. No core source includes a project UI header. `SonicatorUI` owns widgets and action wiring; the standalone entry point owns the window. JUCE's audio-utils dependency currently brings framework GUI modules transitively into core; this does not couple core services to SONICATOR widgets.

## Threads and lifecycle

- Message thread: controls, device setup, file selection/reader replacement, debounced whole-catalog queries, user-triggered database backup, rendering. Search, sorting and tag filtering stay on this thread because the measured whole-catalog query is below a perceptible hitch: since schema 18 every sort column has a matching index (effective Type/Genre/BPM/Key included), and the `All` view's ID query sorts a 375k-row catalog in ~0.05 s ascending, ~0.10 s descending; no UI-queue callbacks are posted per keypress.
- The indexing thread checks paths during traversal. The first 32 paths and subsequent chunks of up to 128 get a catalog lookup, including a flush at each root boundary. New audio paths and their FTS keys commit together. Containers still require a probe. The low-priority worker pool runs decoding, DSP and SHA-256 after discovery. Up to three of four jobs can prefer the visible folder, with FIFO progress for the rest. Only the indexing thread writes results. It drains at most 17 results per transaction and waits up to 4 ms to collect a burst before acquiring the database lock.
- Dedicated preview read-ahead thread: JUCE buffering source, independent of the analyzer. While **Loop** is on with a waveform selection, the ordinary preview is re-attached without read-ahead so the range loop is sample-accurate and live edits are heard immediately; clearing the loop restores read-ahead.
- Dedicated tracker render thread: libxmp decodes the whole module into a bounded preallocated ring; the device callback only copies stereo frames from that ring. Loading, seeking and source decoding run on the message thread while the output is detached, or on the render thread, never inside the device callback.
- Dedicated thumbnail cache thread: waveform extraction, independent of preview.
- Dedicated spectrogram worker per preview card (`core/preview/SpectrogramService`): latest-wins,
  cancels a superseded request, opens its own reader and never shares the preview's streaming
  reader. The card polls its state from the existing 30 Hz preview timer and draws the last ready
  image while the next one is computed; nothing runs on the audio callback.
- Device callback: JUCE AudioSourcePlayer → AudioTransportSource → buffering/resampling source, or the tracker ring, or a preallocated MIDI voice bank. No project DB, FFT analysis, file scanning or ML runs here. JUCE transport internally locks; do not claim strict lock-free safety.

UI and worker use separate SQLite connections in WAL mode. Each connection's repository operations are serialized by its own mutex. Progress is a small locked snapshot polled at 10 Hz, not a callback posted for every discovered file. No callbacks capture a raw window pointer. Folder chooser uses a JUCE SafePointer.

Shutdown stops the UI timer, cancels/joins indexing without force-killing a thread, then destroys repositories/connections. Audio callbacks detach before source/read-ahead teardown. Thumbnail listeners detach before thumbnail/cache teardown.

## Storage

Schema `user_version=22`. Stable numeric ID, unique path, full SHA-256, file size/time, format metadata, all implemented DSP values, feature-set version, error and missing flag. Root folders persist separately. Schema versions newer than the application are rejected, not overwritten. Version 2 adds `samples_name_id`, an index on `(name COLLATE NOCASE, id)` that matches the UI sort, so paged reads no longer build a temporary B-tree. Version 3 adds `samples.search_key` (Unicode-folded name + path for whole-catalog text search), `tags` and `sample_tags`. Version 4 adds `samples.starred`, a user favourite flag; analysis upserts deliberately do not update it, so a rescan can never clear a star. Version 5 adds the `duplicates` table: `(sample_id, representative_id, group_hash, group_size, is_representative)` with indexes on the group hash and representative. It is derived data, rebuilt from the catalog; the audio rows themselves are not rewritten. Version 6 adds the smart-analysis tables `smart_candidates`, `smart_results`, `smart_overrides` and `smart_inputs`. They are independent of measured features: `basicFeaturesVersion` stays 1, a rescan never clears tags, stars or overrides, and a reanalysed audio row deletes only its derived `smart_results` row so the background job rebuilds it. Candidates keep field, source, status, raw detail and numeric/text value; overrides are stored separately and can express an explicit unknown. `smart_inputs` records the size and modification time of the audio and its `<audio>.asd` sidecar so a changed sidecar is detectable even when the audio did not change. Version 7 hardens that storage: `smart_candidates` carries extractor id/version, raw value, source file, dependency fingerprint, limitation and a variable-tempo flag; `smart_results` carries per-field sources and override states, separate Pitch fields, revision, generation, pipeline state, the three analyzer versions and structured error fields; `smart_extractions` records that each source ran (including "absent"); `smart_failures` keeps code, message and attempts; `smart_meta` holds the monotonic generation counter. Version 8 adds `recent_tags`, the five-entry
recently-used tag history. Version 9 seeds the extended built-in tag set (Crash, Ride, Tom, Rim, Fill,
Riser, Downfilter, Upfilter, Snap, Shaker, Tamb) without touching user tags. Version 10 adds
`samples.compatibility`, the stored reason a container cannot be opened (`unknown` for legacy rows,
missing files and transient I/O); an incompatible row is never hidden by a guess. Version 11 adds
`ignored_paths` as the single source of truth for ignored files and folders, the cached `samples.ignored`
column derived from it, the stereo-pair grouping (`stereo_pairs`, `samples.pair_key`,
`samples.pair_side`), and the `custom_types` and `ml_feedback_samples` tables used by adaptive learning.
Version 12 adds the disc-image columns on `samples` (`container_path`, `disc_entry`, `disc_parent`,
`disc_partner`, `disc_path`) and `disc_index`, which records each image's size and modification time so an
unchanged image is not walked again. Every step is cumulative: statements use `CREATE TABLE IF NOT
EXISTS` and `ensureColumn`, so a database created by any older build reaches the current version with
its rows, tags, stars, overrides and measured features intact. Version 17 makes the musical genre a
field of its own (`genre`, `genre_state`, `genre_source`, `genre_override` on `smart_results`,
`genreDictionaryVersion` on the extractor). It is never mixed into the sample type: builds before 17
wrote a genre word into `Type`, and the extractor bump (`smartExtractorsVersion` 6) recomputes those
rows on the next pass. `docs/GENRE.md` records the resolution order and the conflict rule.
Version 18 materialises the effective sort values on the `samples` row (`eff_type`, `eff_genre`,
`eff_bpm`, `eff_key_tonic`, `eff_key_mode`) and indexes them with the unknown flag first, so
"unknown last" holds in both directions. `writeResult` — the single path shared by publication,
override and clear — refreshes them, so a sort value cannot drift from the value the UI shows;
the upgrade backfills the whole catalog once (measured 7.8 s for 375k rows). An ascending sort is
a plain index scan; a descending sort scans the same index and sorts only the value terms in a
temporary B-tree, which remains far cheaper than the old correlated-subquery sort. Format,
Duration, Rate, Channels and Status gain `(value, id)` indexes as well.
Version 19 adds the reusable manual genre vocabulary. Version 20 adds `tag_usage(tag_id, use_count, last_used_at)`, the personal tag-assignment counter that ranks the round tag menu; the upgrade seeds it once from `recent_tags`. A reanalysed audio row now marks its smart result `stale` instead of deleting it, so the last completed values stay inspectable but are never presented as current. Publishing candidates, extractions, fingerprints and the resolved result happens in one `BEGIN IMMEDIATE` transaction guarded by the expected revision and the catalog identity. A job that read an older revision, or an override edit that happened meanwhile, is never overwritten. Each result also stores the extractor, resolver and DSP versions independently; a version mismatch makes it a candidate for the next pass without re-hashing audio or recomputing measured features. Standard tags are seeded only when the tag table is created, so a rename is not undone; sample IDs are stable across upserts, so assignments survive rescan and reanalysis. Upgrading first writes an online SQLite backup beside the database (`<name>.backup-<timestamp>`); the backup uses the SQLite API because WAL may still hold committed pages. A user-triggered backup uses the same API into `Sonicator/backups/sonicator-<timestamp>.sqlite` and refuses to overwrite an existing file or the live database. Settings updates load-modify-save only the fields they own, so window geometry and theme/catalog writers do not overwrite each other. Saved window bounds are validated against connected displays and clamped to a minimum size and the current work area. An additive `samples.is_link` column (no version bump) marks rows whose path is a symbolic link; older builds ignore it, and `Ignore symlinks` filters on it after a one-time background pass over catalogs written before the column existed.
Version 21 adds `samples.created`, the file's own creation time read from the filesystem, shown as the CREATED column and a sort key (`(created<=0), created, id` keeps rows whose date has not been read yet last in both directions). Every analyser writes it as part of the row, and `refreshCreatedDates` fills the rows an older catalog left at 0 in a chunked background pass marked in `smart_meta` (`created_dates_v1`); an upsert that carries no date keeps the stored one instead of clearing it.

Find similar adds `sample_vectors` without raising the catalog version: it is an additive table the shared `samples` SELECT list never reads, so an older build ignores it and the application and an older plug-in still open the same catalog. A row stores the extractor version, the file hash it was measured from, the in-band energy share and the 84 floats of `FeatureExtractorV2` in the same native float layout as `ml_feedback_samples.features_v2`. `searchableSampleVectors` and `sampleIdsMissingVector` share one WHERE clause, so the ranking, the "analysed N of M" caption and the background pass cannot disagree; a changed hash or a newer extractor makes a row missing again, and a deleted row takes its vector with it through `ON DELETE CASCADE`. The feature is described in `docs/SIMILAR_SEARCH.md`.

Catalog portability: when a catalog's stored roots do not exist on this computer, the UI offers to relocate them. `SampleRepository::relocateRoots` streams the sample rows once inside one transaction, picks the longest matching old root for each path, and rewrites `path` plus `search_key` through the pure `pathrelocation` helpers. Both `/` and `\` are treated as separators on input and `File::getSeparatorChar()` is written on output, so macOS and Windows catalogs work in both directions. IDs, tags, stars, hashes and measured features are untouched; `missing` is not changed and Rescan remains the reconciliation authority. A target-path collision merges the relocated row's tags and star into the existing row and deletes the duplicate. Before applying, the UI writes `<name>.relocate-<timestamp>.sqlite` with the SQLite backup API.

Large-file indexing measures every frame in 2,048-frame windows. Silent channel windows contribute zero energy, so the FFT can be skipped without shortening the RMS denominator. Only the non-negative frequency bins are needed. On Windows, WAV files of at least 1 MiB can feed a Windows CNG SHA-256 stream during decoding. The stream hashes a contiguous prefix and ignores overlaps and out-of-order probes. It reads any remaining bytes, including trailing metadata, before finalization. Failed reads, seeks and size checks invalidate the operation. Other formats still use a separate hash pass. Standalone file hashing on Windows uses CNG from 64 KiB when available, with JUCE as the portable fallback.

Analysis load is a per-job limit. Unlimited (settings ID 5) recomputes the logical CPU count
for each launch. Windows queries active processors across groups and checks process affinity
on single-group machines. Older Windows versions distribute analysis threads across groups.
Linux uses the process affinity mask. Other platforms use hardware concurrency, with a
minimum of one. Indexing and Smart extraction grow their pools as work arrives and park
surplus workers on a lower limit. Spectral jobs take their budget at startup. The Smart
extraction queue scales independently of the 64-row SQL verification batch. Catalog writes
remain serialized. Memory use grows with the number of active decoders.

Since 0.11.1 both load selectors require confirmation before enabling Unlimited.
An older saved Unlimited setting without `unlimitedConfirmed` loads as Balanced.
For limits above four, indexing, Smart and bulk spectral analysis admit two workers initially
and add two slots every 60 ms until the requested limit is reached. Lowering
the limit parks surplus workers at their next checkpoint. At more than four
workers or a multi-worker limit covering all available logical processors,
indexing, Smart analysis and bulk spectrogram workers take an 8 ms break at
the next checkpoint after 40 ms. The timer belongs to the worker and spans
short files. These are scheduling targets. They cannot bound temperature,
power or the time spent in a blocking decoder. Playback never uses this path.

Smart analysis decodes its own prefix in 16,384-frame blocks with pause and cancellation checks. Its PCM limit is 64 MiB per worker, with a shorter time limit of 15, 30 or 60 seconds depending on the analysis requested. This limit excludes decoder internals, feature extraction and other jobs. The optional Release tests `[big-bench]`, `[.large-file]` and `[rf64-scale]` cover ten minutes of stereo PCM, a 1.2 GB file with a final impulse and RF64 beyond 4 GiB. Allow at least 5 GiB of temporary disk space for the RF64 fixture.

Discovery uses the existing version column. A pending row (-2) has no content hash or measurements. Name search, direct preview and favorites work immediately. Hide empty keeps an unknown peak visible. Similarity and the automatic Smart worklist skip pending rows. Full and new-only rescans finish them even if their timestamps match. Cancellation leaves the last committed chunk intact. Older full scans see an unfamiliar version and reanalyze. The existing metadata-only version (-1) still denotes a completed container. No catalog migration is required.

Upsert by path preserves sample ID. Two files with the same content keep independent paths. Skip only when size/time and the feature-set version match. Files changed during analysis are marked for retry, not recorded as successful. Startup reads the database; it does not initiate reanalysis.

`basicFeaturesVersion = 1` describes the measured feature set stored in `SampleRecord`: duration, rate, bits, channels, peak, RMS, centroid, rolloff, flatness and hash. The earlier bump to 2 was reverted: every stored version-1 row already contains that full set, so keeping 2 would have invalidated 298,899 valid results without adding data. Future analyzers get their own versioned storage instead of forcing a global bump.

Metadata-only containers (`.rx2`, `.sf2`, `.exs`, `.nki`, `.sfz` and the tracker candidates `.mod`, `.xm`, `.s3m`, `.xi`) are catalogued through `core/smart/AssetAnalyzer` with `version = metadataOnlyVersion` (-1): file identity and readable container metadata, no DSP descriptors, and the unchanged-file skip accepts that version. Legacy `.rex`/`.rcy` are not indexed. Tracker candidates are confirmed by `core/legacy/LegacyFormatProbe`; an unrecognised candidate keeps a precise error instead of an audio row, and the detected format (for example an S3M renamed to `.mod`) is stored in the format column.

Tracker documents are an independent path: `TrackerDocument` reads a bounded module and exposes sample slots plus lazily decoded immutable PCM; `TrackerSongRenderer` owns libxmp on its worker and a two-second ring; `SampleVoicePlayer` renders the selected source chromatically. Source PCM extraction is deliberately separate from playback, so a format libxmp can play is not automatically claimed as extractable. PCM offsets, frame counts and conversions are checked 64-bit arithmetic, and one source is capped at 128 MiB decoded with a 256 MiB document cache cap.

FastTracker II `.xi` is a fourth reader (`core/tracker/TrackerXiReader.cpp`) with its own magic, one 40-byte sample header at offset 298 and delta PCM at 338. It produces a document with one slot and no song: `AudioEngine` selects that slot directly, `trackerHasSong()` is false, and the preview hides the whole-song controls. The slot publishes the note-60 rate plus `rootKey`; `EmbeddedSampleSet` uses the root key to recover the natural rate for extraction. `docs/XI.md` records the layout and corpus findings.

Scan modes: a full rescan analyzes new, changed and failed paths and reconciles missing records; `NewOnly` is additive — it analyzes paths absent from the catalog and never reconciles or retouches known rows. Cancellation is checked during discovery, hashing and each decode/FFT chunk; a result is written only after the file has been analyzed completely, so a cancelled reanalysis keeps the previous successful row.

Directory entries supply file size, modification time and directory status. The precheck reuses one prepared lookup for up to 512 paths at a time. Analysis still verifies the file on disk before and after reading it.

Local rescans refresh duplicate groups for both the previous and current hashes across the catalog. Changes to stereo stems, disc images, large batches and registered-root scans use the full rebuild. A persistent `scan_maintenance_pending` marker requests a full repair after interruption. Catalog membership changes outside the scanner also request a rebuild. A per-catalog process lock serializes scans. Windows and macOS add a SQLite NOCASE path index for ASCII case differences.

After analysis, missing files are reconciled by walking the path index inside each scanned folder, in pages of 5,000 rows. The discovered path set from the same scan is the reference; a record that was not discovered is probed on disk before it is marked missing, so a partial or failed enumeration cannot flag the whole catalog. Records under roots that were not scanned are untouched. WAV/AIFF physical audio-payload validation deliberately tolerates incorrect outer container sizes seen in real commercial sample packs. AppleDouble forks are excluded by a filename-prefix fast path plus a magic-byte check. Per-file hashing I/O failures become error records and do not abort the rest of an import.

Future machine predictions and user overrides must be stored independently of these measured file records. Model upgrades must not overwrite user annotations.

## Commands, shortcuts and window layout

`ui/commands/CommandRegistry` is the single catalogue of actions that buttons, menus and keys
share. A `CommandSpec` carries a stable id, name, category, scope, platform defaults and the
legacy popup id where one exists; its `state()` callback is evaluated when a menu is built and
again inside `invoke()`, so a command that became unavailable while a menu was open never runs.
`ShortcutBindings` turns stored `ShortcutKey` values into `juce::KeyPress`, compares them with
Command and Control kept distinct on macOS, and reports conflicts only inside overlapping scopes
(an application command overlaps every panel; panels do not overlap each other).
`sanitizedProfile` drops a conflicting user binding with a diagnostic instead of installing two
handlers, and leaves an unknown-command binding in place so a component can return later.
`CommandRouter` resolves a key against the focused scope and refuses to act while a dialog, a text
field or the shortcut recorder owns the keyboard.

Bindings persist as `shortcuts.mac` and `shortcuts.windows` in `settings.json`, keyed by command
id. A missing id means the built-in defaults, an empty list means "no key", and a profile whose
schema is newer than the build is preserved but not executed. `Settings → Hotkeys` edits a
candidate profile and only publishes it after the settings write succeeds.

The Settings window is a navigation column plus one page per section; each page owns a viewport,
so switching sections keeps scroll position and never rebuilds the audio device selector.
`SettingsSection` ids are stored in the settings file. In the DAW plugin the Audio & MIDI and
Plugins pages are hidden because the host owns devices and loaded code.

`ui/shell/PanelLayout.h` computes the workspace split from `PanelLayoutPreferences`
(`layoutStandalone` / `layoutPlugin`): preferred folder width, analysis width and preview height,
clamped so panels never overlap and dividers stay visible. Effective sizes are never written back,
so shrinking a window keeps the user's choice; a workspace smaller than the minimums falls back to
a compact layout. The three `PanelSplitter` handles edit the preference and commit it on mouse up.
`Reset layout` restores these sizes and the Favorites height only.

## Folder tree and large catalogs

The library and favorites trees do not read the catalog on the message thread. A scan of the
`samples` table is grouped into folders by `buildFolderIndex` (`core/database/FolderIndex.cpp`) on a
worker thread (`ui/library/FolderIndexRunner.h`), and the finished structure is installed with
`FolderTree::applyIndex`, which keeps the selected folder, the expanded folders and the scroll
position. The favorites tree picks its own subtree out of the same build, so both trees cost one
scan. Requests that arrive while a build runs are coalesced into one: the newest inputs win. Rows
are streamed by id (`pathsAfterId`), never with `ORDER BY … OFFSET`; paths are compared as strings
in `isPathIgnored` and the folder walk, which keeps a 300 000-row catalog's build near a second
instead of blocking start-up for tens of seconds. `FolderTree::refresh` still builds synchronously
for tests and simple callers.

## Settings, theme and catalogue switching

Settings are stored as JSON at `Sonicator/settings.json` (atomic temp-file replace). The theme is a
runtime palette: `theme::apply` selects dark, light or the current system appearance, and
`Desktop::addDarkModeSettingListener` follows a live system change. Custom-painted components read
the palette at paint time; components with constructor-set colours re-apply them in
`lookAndFeelChanged`. In the light theme the silver wordmark is replaced by typeset product text.
Interface scale uses `Desktop::setGlobalScaleFactor` at startup and immediately after a change.

The About page shows the running version under the product name and offers `Check for updates`.
That button asks `api.github.com` for the newest release of `orange303-afk/sonicator` on a worker
thread (`core/updates/UpdateCheck`), compares dotted tags against `version()` and reports the
answer inline; an empty release list is a normal state, not an error. The standalone also checks
once, three seconds after launch, and only a genuinely newer release opens a dialog with the notes
of that release in a read-only scrolling field, an accent `Support SONICATOR` row (Ko-fi, Boosty),
`Release notes`, a platform-specific `Download from GitHub` (`.pkg` universal first, `.msi`,
AppImage before `.deb`) and `Gumroad`; empty or missing notes say so and leave the download
available. A failed or equal check stays silent, and the dialog waits for any open modal instead of
stacking on it. The plugin never checks. Nothing about the library, files or machine is sent.
See `docs/PRIVACY.md`.

`dialogs::EmbeddedDialogHost::showEmbeddedDialog` takes the dialog and returns an empty pointer only
when it shows it inside itself. A host that declines returns the dialog, which the caller then gives
to its own window; 0.6.0 moved the dialog in regardless and the standalone window, which declines,
destroyed it and opened empty. The hand-over is the same for the update dialog, the alert and the
prompt, and `tests/TestUpdateDialog.cpp` covers both answers.

Typography is Manrope, embedded in the binary (`resources/fonts/`, SIL Open Font License): the four
static faces are registered by `fonts::install()` at start-up, and the default LookAndFeel points the
`<Sans-Serif>` placeholder at the family, so a font created from a size alone still follows it. All
interface fonts go through `fonts::font(size, weight)` in `ui/shell/AppFonts.h`; JUCE sizes a font by
its ascent+descent box, and Manrope's box is taller than the system sans, so the helper multiplies by
`heightCalibration` to keep the optical size the layouts were measured with. Long notes and the About
credits use `studio::Paragraph`, which wraps at the component width and reports its own height instead
of letting a `juce::Label` squeeze or clip the text.

Move catalog selects a folder and preserves the database filename. After draining workers, a
separate SQLite connection reserves the writer during `backupTo`. A temporary snapshot in the new
folder is published without replacing existing files. With both writers reserved, the app compares
every SQLite page through the pager, including WAL data. Only SQLite's backup-specific header
counters, schema cookie and writer version may differ. The copy must pass `integrity_check`, schema
validation and a library query. The app reads back the new path from settings and attaches the new
session before retiring the original. A changed identity or residual journal keeps the source with a warning.
Open catalog switches to an existing database and keeps the previous one. Switching is refused while
indexing and for files that fail `SampleRepository::isCatalog` (a `samples` and `roots` schema with
a nonzero `user_version`), so a foreign SQLite database is never altered. A saved catalog path that
is missing, invalid or unreadable falls back to the default location at startup.

## Paging and the virtual all view

Finite page sizes use `query(limit, offset)` with SQL filtering, sorting and counting. The `All`
option never loads every record: `queryIds` returns only the matching primary keys in catalog order
(measured ~35 ms for 300k rows by name, ~130 ms with a text filter in a Debug build), and the table
reports that length as its row count. Since schema 18 every sort column has a matching
`(value, id)` index, including the materialised effective Type/Genre/BPM/Key values: the ID query
for Type on a 375k-row catalog takes ~0.05 s ascending (descending ~0.10 s, because the value
terms are sorted in a temporary B-tree), against ~0.52 s for the previous correlated-subquery
form. Painting a row outside the cache asks the owner for a
400-row block; `recordsByIds` plus the tag and duplicate lookups fill that block (~2 ms), and rows
within ±2000 of the current position are kept up to a 4000-row cap. Selection is stored by sample
ID, and a reload keeps the selected row on screen instead of jumping to the top. The row itself
remains virtualized by `TableListBox`; scrolling does not build widgets for off-screen rows.

A page arrives already ordered by the catalog query, and the table does not sort it again: a local
sort can only order the rows of that page, and Type, BPM, Key and Genre have no local key at all.
`setSamples(records, ownerOrdered)` says which mode the panel is in, so an ascending BPM page reads
90, 95, 100 and never 95, 100, 90.

## Library filters

Text, folder, tags, the effective Type and the confirmed program structure form one SQL `WHERE`, so
they apply to the whole catalog before paging and a page can never disagree with the row count.
`LibraryFilter::types` matches `samples.eff_type` case-insensitively, which keeps a manual Type
override authoritative. `showLoops` and `showOneShots` read the effective structure (override first,
then `smart_results.structure`) and are deliberately independent of tempo: a loop with no known BPM
passes and an analysed phrase passes neither. Both on adds no clause, so unclassified files stay
visible; one on keeps only that category; both off keeps only the rows that are neither.

`filter.categories` narrows the same way through `samples.ucs_category` (a UCS CatID), and a
`category:` term resolves its name through the embedded `core/ucs/UcsCatalog` into CatIDs before the
SQL runs. Those two columns are additive, so a catalog written by an older build has no such
columns; `SampleRepository::hasUcsColumns` lets the Sound Design module stay hidden there instead of
sorting by a column that is not present. See `docs/SOUND_DESIGN.md`.

## Catalog paths and separators

Every catalog comparison is a string comparison, so a stored path uses the platform separator: the
repository folds a caller's path on the way in (`upsert`, `findByPath`, roots, ignore entries, disc
images) and a folder scope uses the folder as given rather than resolving it through `juce::File`,
which on Windows would turn `/lib/Drums` into `C:\lib\Drums`. A catalog that already contains a
foreign separator — written on another system or by an older build — is made uniform by one
idempotent pass at open, on Windows only: the filesystem path columns lose a `/`; archive paths
(`disc_path`, `disc_entry`, `disc_parent`, `disc_partner`) are not filesystem paths and stay as they
are. On POSIX nothing is rewritten, because a backslash is a legal file-name character there.
`pathrelocation` remains the separator-agnostic layer for values that are not yet in the catalog
(`isUnder`, `toNative`, `remap`); the folder tree and favourites use it so a path saved on another
system still finds its rows.

## Duplicate groups

Byte-identical duplicates are grouped by the full SHA-256 already stored at analysis time plus a
nonzero size. `refreshDuplicates` rebuilds the derived table in one transaction: one representative
per group, chosen by starred, present on disk, analyzed without error, shortest path, then lowest
ID. Missing copies never beat present ones. The `DUPLICATES` column shows the group size and
`Show all copies` filters by the group hash. The internal `hideDuplicates` filter still exists but
has no toolbar control in this stage. `LibraryFilter::hideEmpty` is the one **Hide empty and
unsupported** control: it adds `peak >= 0.001` (or metadata-only `version = -1`) and excludes
`compatibility IN (unsupported, invalid)`. `showLoops` and `showOneShots` sit next to it and filter
the confirmed structure, described under Library filters above; the Type pill is
`LibraryFilter::types`. `AssetCompatibility` is stored per sample (schema 10,
default `unknown`); legacy rows, missing files, cancellations and transient I/O stay `unknown` and
are never hidden by a guess. An incompatible row draws a red prohibition sign in the 14x14 star
cell instead of a star; the stored star is untouched and returns once the asset is compatible. The
status column shows `Unsupported` or `Invalid` separately. The table is refreshed
after every non-cancelled index run, at startup, after a catalog switch and after starring (which
can change the representative). This is byte equality only; decoded-PCM equality across containers
is not implemented.

## Selection, context menu and clipboard

`TableListBox` uses JUCE's native multi-selection: Cmd toggles a row, Shift extends from the last
lead row. Selection is restored by stable sample ID after a list refresh, so tagging or starring
does not lose it. The context menu is built from the current selection: tag ticks mean the tag is
present on every selected sample, and toggling applies to all of them in one transaction. Star is a
sample field rather than a tag, so the two annotations stay independent. Copy uses `NSPasteboard`
file URLs on macOS and newline-separated paths elsewhere; no decoder or database work happens on
the audio thread.

## Waveform editing

The preview waveform doubles as a destructively saving editor. `core/edit/AudioEditBuffer` decodes
one mono/stereo source into float channels and keeps undo snapshots (capped at 256 MB; the oldest
snapshot is dropped first). Every operation takes a half-open frame range: selection when the user
made one, otherwise the whole buffer. Deleting, cropping, reversing and silence trimming move loop
and cue markers through `AudioEditMarkers`, which drops a loop that would become invalid. Fades,
normalize (-0.1 dBFS), gain, DC removal and mono conversion leave the markers alone. Playback of the
edited PCM reuses the decoded-sample engine path, so Play, MIDI Preview, loop and WAV export work
while a buffer exists, and `PreviewPanel::afterEditApplied` re-prepares the selection export from
the snapshot.

Saving is explicit. Cmd/Ctrl+S asks Overwrite / Save copy / Cancel; only WAV, AIFF and FLAC can be
overwritten, and everything else (decoded disc, instrument and tracker sources, MP3/OGG files) can
only be copied. Settings -> Editing has `Always overwrite original files` (off by default): while it
is on, a writable original is replaced without the Overwrite / Save copy / Cancel dialog, and a
source without a writer still gets a copy. The prompt for unsaved edits when leaving a file stays
regardless, because it protects edits rather than confirming a save. `core/edit/AudioEditWriter`
writes a temporary file beside the target, validates WAV, copies POSIX permissions and macOS
extended attributes, then renames over the original, so a failed write leaves the file
byte-identical. Copies are named `<stem> edit<ext>` and numbered, and never overwrite. Sampler chunk
fields (`smpl` root and loop, cue points) travel with the audio.

The waveform context menu and its keys come from one table in `ui/preview/EditCommands`: label,
stable command id, shortcut column text and the working key. The menu shows the key in JUCE's
right-hand shortcut column, and `PreviewPanel::keyPressed` looks keys up in the same table, so a hint
cannot outlive its key. Unmodified keys (N, R, C, S, I, O, G, M, D, T, Z, Backspace) edit audio only
while the preview or the wave owns the keyboard focus; the library list and the search field never
trigger them. Modified keys (Cmd+Z, Shift+Cmd+Z, Cmd+0, Cmd+S) keep working from anywhere. Clicking
the wave focuses the preview. When Settings -> Keyboard Shortcuts is implemented, menus will read
their hints from this table.

Normalizing a library selection is the first slice of the batch processing design. `normalizeFile`
in `core/edit/NormalizeService` reads the source twice in fixed 64k-frame chunks: the first pass
measures the peak, the second writes the same audio with one gain for all channels toward
-0.1 dBFS. The result goes to a temporary file beside the original, is reopened and verified
(length, rate, channels, WAV format), file attributes are copied, and only then is the original
renamed over; a source that changed during the job is left alone. WAV, AIFF and FLAC are replaced
in place; other formats (MP3/OGG and decoded sources) are written as `... edit.wav` copies. A silent
source or a file already on target reports `unchanged` and is not rewritten. Containers, disc
entries, files with more than two channels and a file with unsaved editor changes are excluded from
the batch (the confirmation says how many selected items are skipped). The batch runs on one
background `NormalizeService` thread with progress in the status line and the common Cancel button;
it starts only while no indexer, smart analysis, tagging, split or extract job is running, so Cancel
is never ambiguous. After it finishes, `CatalogFileSync` reanalyzes replaced rows (tags, star and
manual values survive) or adds the copies with the source's tags and star; its queue is drained by
one worker, so a long reanalysis never blocks the message thread. The context menu item and
Shift+Cmd+N use the same command table entry, and the setting above removes the Overwrite originals
/ Save copies question.

After a save, `core/indexing/CatalogFileSync` updates the catalog off the message thread. An
overwrite reanalyzes the same row, which keeps its id, tags and star, and recomputes the audio-derived
columns of an existing ML feedback row (hash, v1, v2) so the contribution pass re-sends the label.
A copy becomes a new row that inherits the template's tags and star but not its feedback. Switching
samples, opening a disc image, clearing the selection or quitting while edits are unsaved asks
Save / Discard / Cancel; Cancel puts the library selection back on the edited file.

## Preview spectrum

The preview card draws either peaks or a spectrogram. The time axis, selection, playhead, overview
strip and every gesture belong to `WaveformDisplay`; only the content branch of `paint()` switches,
so the two views cannot disagree about a range. The card's context menu and `preview.toggleSpectrum`
(`V`) change the mode; `AppSettings` stores the mode and `Log`/`Linear`.

`core/dsp/Spectrogram` is the whole maths: Hann window, power-domain channel sum (anti-phase stereo
survives), one-sided magnitudes, log or linear row mapping and column aggregation into the card's
pixel budget. It has no file or GUI dependency; its reader is a callback that returns false to
cancel. Levels are dB against the loudest bin of the request, floor −90 dB, so a quiet source still
reads.

`core/preview/SpectrogramService` is one persistent worker per card: latest wins, cancel bumps a
generation counter, and a superseded job publishes nothing. A request is either a file (the worker
opens its own `AudioFormatManager` reader) or an immutable `SampleAudio` snapshot for REX2, sampler,
tracker, disc and edited sources. The preview's streaming reader is never shared across threads.
Columns follow the card width (64..4096), rows its height (32..512), and a range that would need
more than 8192 frames grows the hop and is marked `overview` instead of truncating silently. Requests
are debounced by 150 ms; the card keeps the previous image while the next one computes and never
waits for it in `paint()`.

`ui/waveform/SpectrogramRenderer` turns a grid into one ARGB image (heat ramp from
`theme::spectroLow/Mid/High`, with a light-theme variant) and draws the frequency guides as an
overlay: the mouse mapping uses the full card width, so a reserved gutter would have shifted every
selection and seek.

`core/spectral/SpectrogramCache` stores a whole-file overview per source: a 8192 × 256 log grid as
one byte per cell (floor..0 dB) plus a fixed-palette PNG, keyed by path+size+mtime in the name and
in the header. `WaveformDisplay::setFile` reads it synchronously and draws immediately; a zoom
requests a detail pass from the same `SpectrogramService`, which writes the cache only for the
overview request. `SpectralAnalysisService` runs the identical computation over a list of files on
two workers with progress, cancel and skipped/failed counts, so the sample and folder menus can
prepare a corpus ahead of time. Pruning keeps 2000 entries / 512 MB; the cache is an accelerator,
never a source of truth.

`core/spectral/SpectralMask` is the 2D selection: a 256-row log raster over 20 Hz..Nyquist with a
time window of about 2000 columns per second, so every tool rasterises into one absolute grid and
zoom/pan never move it. `WaveformDisplay` owns the tools (Rect, Lasso, Wand), the overlay image and
the gestures; the time range, transport and MIDI remain independent. The overlay is drawn through a
window mapping — the mask image spans its own time window, never the whole card — and its rows are
rebuilt on the frequency axis currently displayed, so a linear scale does not move the picture. A
plain press on the selection lifts the fragment and starts the external drag (the wand always
fills, Shift/Alt always edit), which is the only way a masked WAV reaches a DAW.
`core/spectral/SpectralRender`
applies the mask to a Hann STFT (2048/512) and overlap-adds with the same window, dividing by the
accumulated window energy; frames outside the mask's time window are skipped entirely so the edges
keep their level. `SelectionExporter` carries a `tag` for the exact mask, which the panel compares
before a drag. The masked WAV is auditioned through `AudioEngine::setMatchedTransport`, the separate
transport introduced for Match, with its own loop flag and a playhead mapped into the selection; the
card keeps showing the original source. Two rules keep that transport honest: it attaches no
read-ahead buffer while its reader loops (the buffer wraps on its own modulo the length, so the
second pass goes silent and choppy), and `setMatchedLooping` rebuilds the source the way
`setLooping` rebuilds the ordinary one. The same WAV becomes the MIDI sampler's whole sample
(`AudioEngine::setMidiFragment`), so MIDI Preview plays the selection rather than the source;
clearing the mask re-decodes the loaded file.

## Split by silence and background jobs

`SplitService` reads each source and writes numbered WAV parts next to it (or into the chosen
folder), validating every export before it reports the file as split; originals move to the Trash
only when every part was written and nothing was dropped. The dialog can normalize each part on its
own to -0.1 dBFS: the finished part is a fresh WAV, so it goes through the same two-pass
`NormalizeService` replace path and stays out of the "deletable" state if that step fails. When the
batch ends, the parts' folders are queued for a new-files scan immediately, even while the summary
dialog is open, so the library shows the parts without leaving and re-entering the folder.
`FolderTree::refresh` restores the selected folder and the vertical scroll position after a
rebuild, so a mass operation does not throw the tree back to the top.

Split, Extract, Normalize and AutoTag check `analysisAllows()` before starting. While a library scan
or smart analysis runs they show a dialog that says the operation is unavailable and offers Pause
or Cancel; Split and Extract may start on a paused job because they only read sources and write new
files, while Normalize and AutoTag need it cancelled. Cancel does not block the message thread: the
dialog polls at 100 ms until the worker leaves its checkpoint, then runs the operation. The status
line has a dot that blinks red while any background job runs and stays green when the app is idle.

## Manual BPM and drag metadata

Tempo can be corrected by hand. The sample context menu has a `BPM` submenu: `Set BPM...` (20-300,
batch over the selection) and `Clear manual BPM`. The Analysis hero block
(`ui/analysis/KeyBpmBlock`) carries the quickest corrections instead of a dialog: `x2` and `/2` sit
next to the tempo, apply to the effective value that is showing and write the manual override
immediately, through the same `setBpmForRows`; a double-click on the number opens an inline
`juce::TextEditor` over it (Return commits, Escape or clicking away cancels), which also writes
through `setBpmForRows`, while a malformed or out-of-range number is dropped instead of clamped.
The hero exists for every selected file: a missing tempo reads `n/a` (a placeholder, drawn muted
like `--`) and the field there is how such a file gains one, after which `x2` and `/2` appear. A step
that would leave the range is disabled
(`manualBpmMin`/`manualBpmMax` in `core/smart/SmartTypes.h`), so a correction never stores a clamped
number; the correction chips are absent until the file has a tempo. A value is stored as a `bpm`
entry in `smart_overrides`; `setSmartOverride` re-resolves the row, so `smart_results` and the list
show the manual value with "(manual)" and a later analysis keeps it. Contribution reads the resolved
row, so the manual tempo reaches the model for samples that already have feedback (a type or tags);
an unlabelled sample still sends nothing, and clearing the override restores the analysed tempo.

`core/smart/TapTempo` is a pure counter: the last eight intervals, outliers beyond 25 % of the
median dropped, a value only after two valid intervals (three taps), reset after three seconds
without a tap. The hero block's `Tap BPM` chip under `x2`/`/2` is the tap surface: each click feeds
the counter and every tap after the third reports its measured tempo through `onTapTempo`, which
`MainComponent::tapBpmForSelection` stores at once, so the large number and the table follow the
clicks. While a sequence runs the chip keeps its bounds (and stays lit) so a tempo rewrite that
changes the width of the number cannot drag it out from under the pointer; a `juce::Timer` releases
it three seconds after the last tap. The chip exists even when the file has no tempo, because
tapping is how such a file gains one.

Dragging a row whose BPM or key is trusted (`Resolved` or a manual override) materialises a copy in
`ExternalFileDrag::dragCacheFolder()/<hash>/<stem>.wav`. A WAV source is byte-copied and only the
RIFF `acid` and `smpl` chunks are spliced in (`core/export/RiffChunks`), so unknown chunks, bit
depth and an existing loop survive; other readable formats are decoded to WAV first. A container the
splicer cannot rewrite safely (RF64, unusual chunk layouts) drags unchanged without metadata rather
than disappearing from the drag. The cache prunes hash folders older than seven days. BPM writes
`acid` (tempo, beats, 4/4 meter) and a root writes the `smpl` unity note, each independently: a
BPM-only drag invents no root, a key-only drag writes no tempo. Conflicting, ambiguous and stale
values are not written. Only formats the shared decoder reads are re-encoded; REX2, EBL, soundfonts,
tracker modules and disc images keep their previous drag behaviour.

## Smart metadata (Phase 2, metadata-first)

`core/smart` parses metadata read-only and never decodes PCM for it. Extractors cover WAV chunks (full container, including chunks after `data`), AIFF Apple Loops (`basc`, `cate`, `INST`), Ableton `.asd` (v6 warp markers and `AufTaktData`), REX2 (`GLOB`, `RECY`, `SINF`, `SLCE`) and file/folder names. Every extractor is bounds-checked and returns candidates plus a structural error; a truncated chunk stops parsing and keeps what was already read. The service adds provenance to each candidate: the source file, its size/mtime fingerprint, the extractor id and version that produced it, and a limitation note where the value is not the musical truth (for example a REX2 preview tempo or a sampler root). Fingerprints are taken before and after reading; if they differ, nothing is published and the previous generation is marked stale.

Measured library evidence (see `docs/superpowers/specs/2026-11-07-phase2-metadata-spike.md`) drives the semantics: `smpl`/`inst`/ACID/`basc` root notes are sampler roots, never musical keys; `IKEY` is usually keywords; ASD `UnbiasedTempoEstimate` was `0` in every `IsSet` sample; Apple Loops `basc` BPM and REX2 `GLOB` tempo matched file names in 100% of comparable cases.

`SmartResolver` is a pure function: it picks by source priority, keeps disagreements as `conflicting`, and exposes an explanation string. `SmartAnalysisService` runs batch extraction on two low-priority workers by default. The coordinator queues up to six samples per worker, including finished results waiting for earlier files. Lowering the worker limit drains excess queued results in input order. The extra queue slots hold records or results, without increasing the number of simultaneous decodes. Only the coordinator writes to SQLite, in input order. It rechecks source and sidecar fingerprints before each revision-guarded publication. Pause stops dispatch, new decodes and publication while already running decodes can finish. Cancel discards unpublished results and joins the workers. It is started after an index run and can refresh a single sample synchronously.

Automatic Smart analysis and folder Full scan can consume PCM already decoded by basic indexing. The handoff holds up to 64 MiB of PCM for the entire scan, separate from the per-worker decode limit. It probes at most 2,048 sources and stops after 16 consecutive capacity misses. Short WAV and AIFF files below 1 MiB bypass capture. No PCM is written to disk. Each entry is consumed once and checked against the path, catalog hash, size, modification time, sample rate, channel count and filesystem identity with change time. Links and uncertain identities use normal decoding. The Smart worker applies its own duration limit, reads sidecars independently and checks input stamps again before publication. Cancelled or failed scans discard their handoff. Reopening the application always uses the source.

Offline analysis reuses FFT plans and Hann windows per worker thread for transform sizes from 1,024 to 32,768 samples. The plans contain no catalog state. Feature extraction stores the spectra in one contiguous buffer per file and computes frequency and band assignments once per bin. Spectral flux compares adjacent retained frames only, without bridging silent gaps.

Smart publication reuses prepared statements for a fixed set of queries on the repository's connection under the catalog mutex. Returning a statement resets its cursor and clears all bindings. Each file retains its revision check and individual transaction. The optional search vector is written inside a savepoint in that transaction only if its sample ID and source hash match the current catalog row. If the vector alone fails, its changes roll back and the metadata can still commit. A transaction-wide rollback is reported as a failed publication. The `[smart-write]` tests exercise both failure modes, stale revisions, schema changes and reuse after errors.

The spectral extractor shares magnitude and power sums across contrast, MFCC, peak share and flux. Contrast converts only the extrema of each band to decibels. Set `SONICATOR_BENCH_VECTORS=1` for a digest of searchable vectors after the timed benchmark. This optional comparison loads the vectors into memory and is intended for bounded test folders.

Set `SONICATOR_BENCH_ROOT` to a stable local audio folder and run the optional `[library-throughput]` test to measure indexing and Smart analysis with four workers, followed by an unchanged rescan. The test uses a disposable catalog. Check the per-phase failure counts when interpreting times, as a file that cannot be decoded can be retried on each scan.

Genre matching builds a read-only alias dictionary once per process. Subgenre aliases take priority and the original matched phrase is retained. The acoustic pitch clarity pass locates the peak directly in the source channel, copies only the required downsampled window and computes groups of 16 independent YIN lags in sample order.

The Smart spectral passes use only non-negative FFT bins. Windows x64 builds using JUCE's fallback FFT use a four-lane SSE2 transform for offline magnitudes at 1,024, 2,048, 4,096 and 8,192 samples. `AnalysisMagnitude.h` shares immutable coefficients across workers and keeps at most 64 KiB of transform scratch on each calling stack. Only bins 0 through Nyquist are defined. Other sizes, platforms and FFT backends retain JUCE. The `[magnitudes]` test compares each output bin to JUCE. For the peak-normalised signal, the 84-value extractor reuses every matching 2,048-sample Hann transform for the legacy descriptors. The legacy hop is 1,024 samples and the newer hop is 512. The legacy pass includes a padded frame only when the entire file fits in one window. The classifier still analyses the original signal at its original gain. When the rhythm pass uses the same window and its hop divides 1,024 exactly, it also collects the raw classifier's band powers and flux. Otherwise the classifier computes them independently. For spectral flux, mono uses the FFT magnitudes directly. Stereo and larger channel layouts use the square root of the mean channel power to preserve opposite-polarity signals. All paths use the same log compression and accumulate positive changes in bin order. Silent frames reset the previous onset spectrum. Tempo refinement scores every viable phase, then measures weighted coverage and grid fill only for the winning tempo of each search, including the half-time and double-time searches. The 84-value extractor computes mel weights once per input and shares a constant DCT cosine table across frames. The optional `[feature-speed]` test prints a digest of every vector for before/after comparison on the same platform. `[handoff]` verifies sample equivalence, replacement, cancellation, capacity and job routing. `[handoff-bench]` measures both phases together.

Incremental verification and folder Resume read stored fingerprints in groups of 64 sample IDs. Each query also retrieves the version and Sound Design checks used for folder reuse. Filesystem probes run after releasing the catalog lock. On Windows, one attributes lookup per path supplies both size and modification time. A mismatch during incremental verification triggers a fresh single-row comparison before invalidation. The full verification pass still detects newly added, changed and removed Ableton sidecars. Pending discoveries wait for basic indexing, including when a user requests Smart analysis explicitly.

The optional `[smart-bench]` test measures the first pass, folder Resume and whole-catalog verification separately on 512 short WAV files. The `[smart][input-batch]` tests exercise changed inputs across a batch boundary and pending rows. Run these with a Release build and compare the same worker limit and storage device.

## SoundFont 2 preview

`core/sf2/Sf2Bank` parses RIFF/sfbk, INFO name, sdta 16-bit PCM and pdta headers/bags/generators. Instrument zones become preset zones after intersecting preset key/velocity ranges; empty stub banks are rejected as having no samples. `Sf2KitSampler` copies the preset zones and PCM, preallocates 32 voices, and renders note-on/off from MIDI messages with key/velocity matching, root-key transposition, tuning, loop and exclusive-class choke. Loading and `prepare` run on the message thread; `render` allocates nothing and never reads files.

## Kurzweil banks (`.krz`, `.k25`, `.k26`)

`core/kurzweil/KrzFile` parses the big-endian object bank: the 32-byte `PRAM` header and its PCM
offset, blocks with negative lengths, sample objects (sound block plus 32-byte sound file headers),
keymaps (method and entry size drive the entry layout) and programs (tagged segments; the layer's
`CAL` segment names its keymaps). Every offset is bounded by the block and the file, split sets are
joined from their `.krN` parts (PCM of later parts starts at `0x24`), and sample data is
big-endian 16-bit. `core/kurzweil/KrzInstrument` turns a bank into the shared external-instrument
model: one source per RAM sample header, one program per K2000 program, zones from the keymaps'
keys and velocity levels. Playback therefore reuses `ExternalKitSampler`. Extract lists the sample
objects through `EmbeddedSampleSet` and writes root key and loop into the WAV `smpl` chunk.
`docs/KURZWEIL_KRZ.md` records the layout and every corpus-derived decision.

## SFZ instruments (`.sfz`)

`core/sfz/SfzInstrument` reads the text sections `<control>`, `<master>/<global>`, `<group>` and
`<region>`, inherits opcodes from master to group to region and turns each region into an
`ExternalZone` of the shared external-instrument model. It resolves external samples through
`default_path` and the instrument folder's ancestors (Windows separators and unquoted paths with
spaces are normalised), decodes them with the registered Sonicator formats, and maps key/velocity
ranges, root key, tuning, volume, pan, offset/end and loop points. Missing samples are named in the
warnings and the rest of the instrument still plays; an instrument with no playable region fails
with that list instead of opening as silence. Playback and preview therefore reuse
`ExternalKitSampler` and the existing MIDI/waveform UI. `.sfz` is indexed as a metadata-only row;
nothing is embedded, so it is not an Extract source. `docs/SFZ.md` records the mapping and the
corpus findings.

## Creative Voice files (`.voc`)

`core/voc/VocAudioFormat` is a JUCE `AudioFormat` registered by `registerSonicatorFormats` next to
the basic formats and EBL, so VOC files use the ordinary audio paths: scanning, waveform, transport,
MIDI preview, analysis, export and drag. The decoder reads the 19-byte signature and offset, then
bounds-checks every block: 8-bit PCM and Creative 4/3/2-bit ADPCM sound data, continuation blocks,
silence, marker/text, bounded repeats, block 8 stereo attributes and block 9 new-format 8/16-bit PCM
or ADPCM. A file that concatenates clips at different rates is resampled linearly to one stream;
A-law/u-law, Multi-DAC, endless repeats and malformed/truncated files are refused with a reason.
`decodeVoc` is a pure function used by the reader and the tests; `docs/VOC.md` records the layout,
the ADPCM rule and the corpus findings.

## REX2 preview

`core/rex/Rex2Decoder` ports the documented DWOP predictive decoder: five cumulative predictors, per-channel delta/average state, MSB-first 32-bit words, mono and mid-stereo layouts, 16- and 24-bit output. It reads the SDAT payload recorded by `Rex2Metadata`, decodes in blocks of up to 0x100000 frames and converts to float. `Rex2SlicePlayer` maps visible SLCE boundaries onto consecutive MIDI notes from 36, preallocates 16 voices, applies velocity, a 2 ms attack, 20 ms release in Gate mode and a 5 ms tail fade; one-shot mode ignores NoteOff. At most 128 slices are mapped. Both containers are published with the output detached, so `render` never touches files or allocates.

## DSP conventions

Decode in 2048-frame blocks, bounded by 64 channels. Peak = maximum absolute channel value. RMS = square root of total channel/sample power divided by the number of channel samples (not average of chunk RMS values). Values in SQLite are linear; UI displays dBFS. Silence displays -inf dBFS.

For each channel/frame: zero-pad final partial frame; apply non-normalized Hann window; compute FFT magnitude and accumulate squared magnitudes. Channels are combined in the power domain, so anti-phase stereo does not disappear. Centroid is power weighted, rolloff includes 85% of accumulated spectral power, flatness is geometric/arithmetic mean of power with a 1e-30 log floor. Silence descriptors are zero, never NaN. No claim of psychoacoustic loudness or pitch accuracy.

The smart DSP stage decodes a bounded prefix once (`core/dsp/AnalysisAudio`) and feeds both `RhythmAnalyzer` and `TonalAnalyzer`. Key uses an 8192-point chromagram with a circular tuning estimate, transient/flatness weighting, a chroma median filter and 24 Krumhansl–Kessler/Temperley profiles plus a low-frequency bass prior. Pitch uses FFT-accelerated YIN over the most stable segment of a one-shot, with clarity, stability and harmonicity gates. Both are pure, bounded, read-only functions called from the smart worker; nothing runs on the audio callback. `smartDspVersion` is 2. See `docs/SMART_ANALYSIS.md`.

## Plugin (VST3 and AU)

`plugin/` builds a VST3 and an AudioUnit around the same `MainComponent`. It compiles only with
`-DSONICATOR_BUILD_PLUGIN=ON`; without the option the targets and the application build are
unchanged. The product is `SONICATOR` (`Orng` / `Sncr`, `com.sonicator.plugin`), and the plugin works
on the application's live catalog and settings instead of a copy: it is a browser for that library,
while scanning, smart analysis, Split, Extract, Normalize, Batch, catalog switching and Audio/MIDI
Settings stay in the application. See `docs/PLUGIN.md`.

The processor opens no device: `processBlock` renders through the `AudioEngine` host mode
(`startHostAudio`, `processHostBlock`, `stopHostAudio`), which takes sample rate and block size from the
host, routes host MIDI into the same `MidiEventQueue` the application uses, and renders under the audio
callback lock. `MainComponent` accepts an external `AudioEngine*`, an `embeddedUi` flag and an
`EmbeddedSession` (last folder/sample plus a change callback); in a plugin the settings, tag, split,
extract and relocation dialogs are drawn inside the editor, because hosts close or steal focus from
separate `DialogWindow`s, and the session callback writes the DAW project state instead of
`settings.json`. The editor owns the `MainComponent` and creates it only when the catalog file exists.
`Desktop::setGlobalScaleFactor` is not applied in a plugin, since it is process-wide. Project state is
a versioned XML block (`PluginState`): last folder, selected sample, editor size; restore never
autoplays. Match BPM / Match Scale are P2.

## Tags, AutoTag and sample types

`core/tagging` owns tag definitions, assignments, the recent-tag history and the rule engine. AutoTag
proposes tags from file and folder names, embedded metadata and resolved smart candidates, then applies
them in background batches that roll back an unfinished batch on cancellation. A rule maps onto an
existing tag name, so renaming a built-in tag makes its rule report `tag-missing`. When a user sets a type
or assigns tags, `ml_feedback_samples` stores the acoustic descriptor vector alongside the confirmed
label and an `origin` (`user`, `auto` or `legacy`); a row written by AutoTag carries `auto`, and a
pre-schema-14 row is `legacy`. `core/ml/AdaptiveClassifier` ranks the nearest stored prototypes and
publishes them as a `user_adaptive` source, which AutoTag can turn into suggestions. See
`docs/TAGGING.md`.

## Training and shipped prototypes

`ml_feedback_samples.origin` keeps the app's own guesses out of the dataset: only `user` rows and
`approved` rows (an AutoTag proposal the person reviewed and applied) leave the machine, and only
through `contributionRecords`. A machine write never replaces a person's row; a reviewed tag only
refreshes that row's tag list. A tag action exports the tags only; the type is exported when the
person set it themselves (`smart_overrides`), so the app's resolved type is not presented as a
confirmation. Exported tags are read from `sample_tags`, so a renamed tag travels under its new name
and a deleted one stops being learned; `tag_history_schema` keeps assignments from older builds on
the machine instead of uploading them retroactively.
`services/contribute-worker/scripts/export.mjs` turns the bucket into `contribute.jsonl` plus
`report.md`, refusing an unknown feature schema or a value outside 0..1. `services/training/` builds
`resources/ml/global_prototypes.json` with up to eight medoids per label, a label needing three
installs and ten records, and at most twenty records per install per label; custom types are left
out of the shipped labels and stay a manual promotion. The output is deterministic and committed,
so a build never downloads a model. `evaluate.mjs` scores the change leave-one-install-out against
local-only behaviour.

The application loads the file from `BinaryData` after `loadFromRepository` and keeps local
prototypes ahead of global ones: a global score is multiplied by 0.95 before the acceptance
threshold, and a local label wins within 0.02. A global type arrives as the `global_adaptive`
source, ranked immediately below `user_adaptive`, and only when no other type candidate exists, so
it is a fallback rather than a second opinion that turns a confident type into "ambiguous". Global
tag prototypes are loaded too and reach AutoTag through `hasTagPrototypes()`: the review dialog can
then propose a standard tag learned from other libraries, still only as a proposal the person ticks.
The empty shipped file (no labels) leaves today's behaviour unchanged; the About section shows its
date and label count.

The prototype file does not change the analysis version. Files analysed before a build with a
non-empty file keep their stored result until they are analysed again; the release that first ships
labels either accepts that or bumps `smartDspVersion` deliberately, at the cost of decoding every
file once.

## Training-data contribution

`core/contribute` turns rows of `ml_feedback_samples` into one JSON batch — features, labels, key
and tempo, never a path, a hash or a sample id — and posts it to the Worker in
`services/contribute-worker/`. `Uploader` owns one cycle and moves the catalog's watermark
(`contribution_state`) only after a 2xx; `Scheduler` runs it on a background thread about once a
day. Consent, the toggle, the preview and deletion live in Settings → Library and are gated in
`MainComponent`; the plugin never sends, it only shares the catalog. See `docs/PRIVACY.md`.

## Acoustic classification

`core/dsp/AcousticFeatures` extracts a descriptor vector from one bounded decode. `FastAcousticRules`
answers drums and sub-bass from cheap features, and `core/smart/AcousticClassifierService` publishes the
result as Type candidates that `SmartResolver` weighs against metadata and path evidence; a genre or
instrument name in the path is arbitrated rather than accepted blindly. An ONNX classifier exists behind
`OnnxAudioClassifier`, but no model file ships and nothing in the application calls `loadModel`, so that
branch is inactive in the shipped build. Nothing here runs on the audio thread.

## Disc images

`core/disc` reads ISO/IMG/BIN/CUE images and raw Akai volumes read-only through bounded byte/block
sources, so a 600 MB image is never loaded whole. Only entries this build can open become catalog rows:
audio files inside ISO-9660 and Akai sample records, with a synthetic path `<image>::<internal path>`.
They are metadata-only rows (`version = -1`); PCM is decoded on selection, never during indexing. Every
partition owns its own volume table and FAT with partition-relative start blocks, the FAT fields are
big-endian while the file fields are little-endian, and a `.bin` with a sibling `.cue` is represented by
the cue once. `disc_index` stores each image's identity so an unchanged image is skipped. See
`docs/DISC_IMAGES.md`.

## Deliberate changes from the initial chat plan

- Full hashing, not prefix hashing; equal-hash files are not silently dropped.
- Explicit decode/database errors rather than zero-filled success.
- Persist every implemented descriptor, including rolloff and flatness.
- Polling progress instead of one callAsync per file; separate read/write connections.
- Persistent roots, missing markers, analysis/schema versions, 10k-row paging and no device dependency in offline audio tests.
- Standalone GUI target first; the VST3/AU plugin hosts the same `MainComponent` behind an off-by-default CMake option, with no APVTS or plugin parameters.

See `phase1-progress.md` for execution evidence and decisions.

## Feature schema 2 and the global model

Schema 16 adds `ml_feedback_samples.feature_schema` (1 or 2) and `features_v2` (a BLOB of 84
floats). Existing rows keep schema 1 and an empty v2 blob, so the app starts without recomputing
anything. `core/ml/FeatureV2Backfill` walks the confirmed rows in a background thread at startup,
decodes each file once (the same 10-second prefix the training CLI uses), writes the v2 vector and
leaves a missing or unreadable file on schema 1. A new confirmation computes both vectors from the
same decode and stores them together; `AdaptiveClassifier` keeps both, compares only vectors of the
same schema, and a schema-2 query can use the model without disturbing the schema-1 prototypes.

`resources/ml/global_model.json` is the schema-2 softmax layer (`model.v1`, kind `M2`): feature
selection, `mu`/`sd`, the label matrix, the temperature and the similarity table that turns a
probability into the same "precision at this score" scale as a local cosine. It is loaded next to
`global_prototypes.json`; its type candidates carry the `global_model` source, which sits at the
same resolver rank as `global_adaptive` and is still only a fallback when no other type candidate
exists. The About panel shows the model date, label count and the dataset attribution line.
Contribution payloads now carry `featureSchema` per record and the intake, export and schema-1
training reader accept both lengths; the shipped prototype file stays schema 1.


## Batch processing

`core/batch` is a streaming, copy-only pipeline. `prepareBatch` freezes the request, resolves the
catalog snapshot (rows or a recursive physical folder), expands stereo pairs, probes each file with
the shared reader, resolves output capabilities and reserves deterministic output paths. The
resulting `PreparedBatch` has no UI pointers and no open writer.

Split is a cardinality-changing step: `BatchSplit` scans the already prepared pre-split stream for
silence ranges, and each range becomes a `range` stage whose post-split steps are analysed on that
part alone. Part paths are numbered and published through the same atomic publisher. Global parameters (DC mean, trim
bounds, normalize peak) are measured on the already prepared stream, so a later step sees the real
intermediate result. `ConvertedStream` applies channel mapping and libsamplerate
`SRC_SINC_BEST_QUALITY` with an exact `Nout` contract. `Quantizer` produces left-aligned int32 words
for integer writers and owns the only TPDF dither pass. `encodeToTemporary` writes, closes and
reopens the file; `validateEncodedFile` checks the container facts and decodes every frame.
The MP3 path uses the pinned LAME encoder with the channel-separated float API, CBR or VBR, and
writes ID3v2 text frames from the source tags as UTF-16. OGG uses JUCE's embedded Vorbis encoder and
the same tags as comments. Both validate the decoded length within the codec tolerance. `publishBatchFile` commits with an atomic
no-clobber link (Rename) or a verified atomic replace.

`BatchService` runs one job on one worker and exposes a polled `Progress`/`Report`; the dialog never
writes audio and the preview service owns no audio device. All new tests are tagged `[batch]` plus a
narrow tag, use `TestDirectory` for settings and scratch audio, and never touch the live catalog or
settings file.

## Cloud tag map

`core/cloud` is the second library view: one node per tagged file, tag islands as the skeleton and
real acoustic descriptors for the local neighbourhood. `loadCloudInput` reads the tagged rows, their
tags and the stored schema-2 vectors in one batch and computes a fingerprint over exactly what the
layout depends on (algorithm version, tag ids/colours/counts, assignments, descriptor and v2
availability, the v2 values, analysis timestamps). `buildCloudLayout` is a pure, deterministic
function: co-occurrence springs place the islands, a circle-separation pass guarantees no island
overlaps another, each file sits at the mean of its tags' centres, and the 8 universal descriptors
(projected by principal components and stretched to each island's own 2-98 percentile) place it
inside that island. Files with the 84-value vector get two kNN attraction passes capped at a share of
the island radius, so the acoustics sharpen local adjacency without tearing the tag structure apart.
Metadata-only containers and unreadable files sit at the island centre with `cloudNoPosition`: they
have no sound position and never sound on hover.

`CloudBuildService` owns the worker: it opens its own catalog connection, checks the layout cache
(`~/Library/Sonicator/cache/cloud/layout-<fingerprint>.bin`, at most two files), builds and
publishes only for the generation that started it. A filter change never rebuilds: the filter is
visibility, and `CloudView` dims the non-matching points instead. Tag edits are caught by a cheap
poll of the tag table (id, colour, count) rather than by hooking every write path.

`ui/cloud/CloudView` is a single component. Islands and points are rendered once into world-space
`juce::Image` layers at layout time; the camera only blits them, which is what keeps 35 636 points
inside a frame. Zoomed in, the visible subset is drawn live and crisp. A uniform grid answers hover
hit tests, labels are culled against each other, and the camera is a scale plus a pan with an
animated history.

`core/audio/HoverAudition` is a separate voice in `PreviewOutput`: bounded clip (10 s), 10 ms ramp
in and out, its own gain, generation-guarded decoding on a one-thread pool. Hovering never touches
the selected sample, its waveform edits or the preview transport; while the transport plays, the
hover voice stays silent. Only formats the shared analysis decoder opens produce sound (basic
formats plus EBL and VOC); RX2, EXS, NKI, SF2, AKAI and tracker modules are silent with an honest
caption.

## Core and UI modularisation (Stages 1–3)

- **Optional ONNX Runtime (`SONICATOR_ENABLE_ONNX=OFF` by default):** Standard desktop, plugin and test builds ship without the `onnxruntime` dynamic library; `AcousticClassifierService` falls back cleanly to the embedded global and learning linear models unless `SONICATOR_ENABLE_ONNX=ON` is requested explicitly.
- **Domain repository decomposition (`core/database/`):** `CatalogSchemaMigrator`, `TagRepository`, `DuplicateRepository`, `SmartMetadataRepository`, `MlFeedbackRepository` and `CollectionRepository` share `Database` and internal helpers (`CatalogDbInternal`), while `SampleRepository` remains the backward-compatible facade exposing all nested type aliases and domain accessors.
- **Full-text search and async catalog session (`samples_fts`, `LibraryQueryRunner`, `ui/library/LibrarySessionController`):** SQLite is built with `SQLITE_ENABLE_FTS5` and maintains an additive trigram index (`samples_fts`, no schema version bump) backfilled in chunks; `LibrarySessionController` owns filter/pagination/tree state and generation-guarded background queries independently of JUCE widgets.
- **Structure-of-Arrays similarity index (`core/search/SimilaritySearch`):** `SimilarityIndex` stores transposed vectors and Welford statistics (`mean`/`stddev`) in contiguous flat buffers with max-heap Top-K pruning.
- **Job coordination (`core/jobs/JobCoordinator`):** Background services register run/pause/cancel predicates, write-conflict guards (`analysisBlocks`, `normalizeJobIdle`), toolbar busy snapshots and sequential `PipelineStep` workflows (used by folder Full Scan).
- **UI translation units (`ui/MainComponent*.cpp`):** `MainComponent` is split across `MainComponent.cpp` (lifecycle, commands, selection, timer), `MainComponentMenus.cpp`, `MainComponentJobs.cpp`, `MainComponentSettings.cpp` and `MainComponentCloudSimilar.cpp` with shared internal helpers in `MainComponentInternal.h`.
- **Unified audio format registry and lock-free host audio (`core/audio/`):** `FormatRegistry` is the single source of truth for format classification and decoder registration (`registerSonicatorFormats`, `FileScanner`, `AudioEngine::loadFile`). `AudioEngine` replaces per-format mode booleans with `PlaybackMode`, `PreviewOutput` dispatches through `std::atomic<PreviewRoute>`, and `AudioEngine::processHostBlock` uses `ScopedTryLock` plus deferred transport stop (`servicePendingHostActions`) to keep the real-time host audio callback non-blocking.

