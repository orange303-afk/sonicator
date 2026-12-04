# Sound Design module — acceptance

Date: 2026-12-03. Scope: the first built-in module (UCS categories) and the module switch.
Design: `docs/superpowers/specs/2026-12-03-plugins-and-sound-design-design.md`, behaviour:
`docs/SOUND_DESIGN.md`.

## Automated checks

| Check | Result |
|---|---|
| `SonicatorTests "[ucs]"` (vocabulary, resolve, name reader, assignment, filter, sort index, import precedence, module default, column visibility, Settings row, inference from name/folder/alias, ambiguity, the dismissal rule, `inferred` precedence, the model artifact, the Smart-metadata path) | pass |
| `SonicatorTests "[sort]"` (the CATEGORY sort uses `samples_ucs`) | pass |
| `SonicatorTests "[ui]"`, `"[settings]"`, `"[search]"` | pass |
| Whole suite (1458 cases, Release) | pass, 9 platform skips |
| Debug build of the application, the VST3 and Reasonicator | pass |

No macOS build or manual listening was done for this stage.

## Manual matrix (owner)

1. **Off by default.** A fresh settings file: Settings → Plugins lists *Sound Design* with the
   switch off; the library has no CATEGORY column and no Category chip. `category:feet` still parses
   but matches nothing, as documented for a module that is off.
2. **Enable.** Switch it on: the column and the chip appear without restart; rows read `--`.
   The settings file keeps `soundDesignEnabled`.
3. **Assign.** Select several rows → Category → FOLEY → Feet. The column reads `FOLEY / Feet` on all
   of them; the count line and the Analysis panel are unchanged. Clear category sets them back to
   `--`.
4. **Filter and search.** Chip: *All footsteps* keeps only those rows; *All categories* returns.
   `category:feet`, `category:FOLEYFeet` and `category:footsteps` agree with the chip. Combine with a
   tag or a word and both apply. Clicking the sorted CATEGORY header orders the whole catalog, empty
   last in both directions.
5. **Import.** A folder with `FEETHmn_Footsteps-Concrete_01.wav`, `kick_01.wav` and a row assigned by
   hand: the dialog counts 1 / 1 kept / 1 without a UCS name; after Import only the first and any
   unassigned UCS rows gain a category, the manual one stays. Running it again changes nothing.
6. **Clear is durable.** Clear a category by hand, run the import again: it does not come back.
7. **Disable.** While a category filter is active, switch the module off: column, chip and row items
   disappear, the filter is dropped, other filters and the folder stay, every assigned value is still
   in the catalog. Switch it on again: values return.
8. **Rescan.** Rescan the folder: categories survive. Reopen the application: categories survive.
9. **Restart and second process.** With the module on, open the DAW plug-in against the same catalog:
   it reads the catalog without errors. A catalog written by the previous build, opened by the
   plug-in before the application has upgraded it, hides the module instead of failing.
10. **Large catalog.** On the owner's library: switching the module on/off and sorting by CATEGORY
    should feel immediate (index `samples_ucs`); report the timing if it does not.
11. **Inference on a real sound-design folder.** Run *Analyze smart metadata* on the folder: files
    under `Foley`, `Footsteps`, `Impacts`, `Metal`, `Explosions`, `Drones` and `Swoosh` gain a
    category that matches their folder, and a file whose name says `walk`, `horse`, `braam`,
    `impact`, `spell` or `whoosh` gains that subcategory. A category folder with no subcategory
    clue reads `… / Misc`. Files with unrelated names stay empty instead of guessing.
12. **The wrong musical Type is replaced by FX.** Files that were classified `Lead`, `Pad` or
    `Drum Loop` by the adaptive classifier and now carry a non-musical category read `FX` in the
    Type column; a Type read from container metadata or set by hand is kept, and a file the
    inference places in MUSICAL keeps its musical Type.
13. **The sound fills a neutral name.** A file whose name and folder say nothing (a `_generated`
    name) may still gain a category from the acoustic model when the sound is one the model was
    measured on (voices, animals, weather, water, alarms, bells, explosions, motors). The reason is
    `sound` in the import preview; an unsure sound leaves the row empty.
14. **Precedence on a rescanned folder.** Assign a category by hand, clear another by hand, run the
    scan and the smart pass: both keep their state. An inferred row may change when a better
    signal arrives; a row with a UCS file name keeps that CatID.
15. **AutoTag proposes the category, not an instrument.** With the module on, *AutoTag folder…* on
    `_SAMPLES_` proposes `Footsteps`, `Weapons`, `Designed`, `Magic` and the like with a `category`
    reason, creates a missing tag on *Apply selected*, and does not propose `Lead` or `Pad` for
    those rows. A drum sample outside any category still proposes its instrument tag.

## Open follow-ups

- Manual PDF chapter 23 and 05 are edited; the committed PDF needs a rebuild on the Mac (`typst`).
- Scan-time import and category proposals from audio are later stages.
