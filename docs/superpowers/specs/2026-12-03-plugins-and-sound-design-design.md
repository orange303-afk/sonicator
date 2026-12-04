# Modules and the Sound Design module — design

Date: 2026-12-03. Status: stage 1 partially implemented (see "What exists" at the end).

## Goal

Let Sonicator itself be extended: new classifications, commands and readable formats, without
building a second application. A user enables a module in Settings → Plugins, and the library gains
what it adds; switching it off takes the surfaces away and keeps everything the module stored.

Most libraries never need any of this, so a module is **off until switched on** and its absence
costs nothing: no column, no chip, no query.

## Stages

1. **Module registry and the first module.** A registry of built-in modules, enablement in
   `AppSettings`, one module that proves the shape: Sound Design with UCS categories.
2. **UCS file-name import.** Read a CatID a file name already carries, for a selection or a folder,
   with a preview and a precedence rule that protects a person's assignments.
3. **Third-party packages.** `.sonicator-component`, installation from a file, validation, enable /
   disable / remove, a log, and a separate process for foreign code so a crash is a failed job, not a
   lost application. SDK, validator and an `Export sample list` example. First checked on Windows
   and macOS; GitHub Releases installation after that.
4. **A decoder.** IFF/8SVX through scan → catalog → preview → convert, on the shared PCM path.
5. **Category proposals from audio.** FSD50K is the candidate source, measured per class before any
   proposal reaches the UI.

The application and the DAW plug-in share a catalog. The plug-in never creates or migrates columns,
so every stage must keep a catalog readable by the other build.

## Module contract

- `core/modules/ModuleRegistry` lists the modules this build knows: stable id, name, one-sentence
  summary, capabilities (`library.category`, later `library.command`, `decoder`).
- Enablement is a preference (`AppSettings::soundDesignEnabled`), never catalog state.
- A module may own a column, a filter, a search prefix and row commands; the application owns the
  menu, the query, progress, cancellation and every write.
- Disabling hides the surfaces, drops the module's active filter and re-reads the list; stored values
  are untouched.
- A module that needs a column is hidden on a catalog that does not have it
  (`SampleRepository::hasUcsColumns`), because only the application's catalog open adds columns.

## Sound Design v1

- Vocabulary: Universal Category System v8.2.1, public domain, 715 CatIDs across 82 categories,
  embedded from `resources/ucs/ucs_v8.2.1.tsv` with `core/ucs/UcsCatalog`. One category per sample.
- Storage: `samples.ucs_category` (CatID or empty) and `samples.ucs_source`
  (`0` none, `1` a person, `2` a UCS file name, `3` a deliberate manual clear). Additive columns; the
  catalog schema version stays 22 because the shared SELECT list does not read them.
- Precedence: a person's assignment and a deliberate clear outrank an import, forever; an import may
  replace an earlier import.
- Surfaces: the `CATEGORY` column (empty last in both directions), the Category chip (all / one
  category / one subcategory), `category:` in the search field (CatID, category or subcategory), and
  Category / Clear category in the sample row menu.
- Import: the first underscore-separated field of the name, accepted only when the vocabulary knows
  it. Preview shows files with a UCS name, rows kept because a person assigned them, and files with
  no UCS name; one transaction; no file renamed.
- The vocabulary is presentation-independent: an unknown CatID in a catalog written by a newer
  version reads as itself instead of disappearing.

## Acceptance

- Enable → assign a category to several rows → filter and search by it → quit → reopen: the values
  are there.
- Disable: the column, chip and commands are gone, an active category filter is dropped, other
  filters survive, every assigned value stays in the catalog; enable again: the values return.
- Repeated import is idempotent; a manual assignment or clear is never overwritten; an unknown or
  partial match in a name imports nothing.
- A catalog written by the previous build opens in both the application and the plug-in; the module
  is hidden in the plug-in until the application has added the columns.
- `tests/TestSoundDesign.cpp` covers the vocabulary, the query resolution, the name reader, the
  assignment, filtering, sorting, import precedence, the module default and the column visibility.

## Open decisions

- Scan-time import: the explicit command is the only writer today. A silent classification during a
  scan needs a user-visible rule (and probably a switch of its own).
- Where a module's own settings live once a third-party module has them.
- The package format, signing policy and the first hosting for third-party modules.
- Whether the DAW plug-in may write a category, or only the application may (tags already write).

## FSD50K experiment (stage 5)

FSD50K lives on the owner's Mac at `/Volumes/1TBSSD/Datasets/fsd50k` (`FSD50K.dev_audio`,
`FSD50K.eval_audio`, `FSD50K.ground_truth`). Run the work over SSH **on the Mac** so audio stays on
the local SSD; only reports, features and model artefacts cross the network. Node and FFmpeg live in
`/opt/homebrew/bin`, which an SSH session must add to `PATH`.

Start from the CSVs and the licence metadata: coverage of the classes sound design needs, unambiguous
AudioSet → UCS mappings only, no shared clips between training and evaluation, per-class precision
and coverage on held-out data. Classes that do not clear the bar stay manual. The earlier attempt to
map FSD50K effects onto the musical `fx`/`impact` types is recorded as a regression in
`services/training/README.md` and must not be repeated as-is.

## What exists

`core/modules/ModuleRegistry`, `core/ucs/UcsCatalog` (with `tools/ucs/generate-table.mjs`), the two
additive columns, the repository API, the filter and search kinds, the CATEGORY column, chip, row
menu, the import command, the Settings → Plugins page and `docs/SOUND_DESIGN.md`. Third-party
packages and the decoder are not started.
