# Sound Design: the first built-in module

The Sound Design module adds **UCS categories** (the Universal Category System, v8.2.1) to the
library: footsteps, foley, weapons, ambiences and the rest of the sound-design vocabulary. It is a
module, not a separate mode: it registers through `core/modules/ModuleRegistry.h` and is **off by
default**, because most libraries never need it.

Settings → **PLUGINS** holds the switch. Switching it off hides the CATEGORY column, the Category
chip and the row commands and drops the active category filter, so the table cannot stay narrowed by
a control that is no longer visible. **Assigned categories stay in the catalog** and come back when
the module is switched on again; nothing in the audio, the file names or the tags changes.

## What it adds

| Surface | Behaviour |
|---|---|
| CATEGORY column | `FOLEY / Feet`, or `--` when none. Sorts through the catalog query, empty last |
| Category chip | All categories, one category (all subcategories) or one subcategory |
| Row command | Category → subcategory, plus Clear category |
| Search | `category:footsteps`, `category:FEETHmn`, `category:foley` |
| Import | Import category from file names, for a selection or a whole folder |

The vocabulary is embedded (`resources/ucs/ucs_v8.2.1.tsv`, generated into
`core/ucs/UcsTable.inc`): 715 CatIDs across 82 categories, public domain, no network request.
`node tools/ucs/generate-table.mjs` rewrites the table from the TSV and rejects a duplicate CatID.

## Storage and precedence

Two additive columns on `samples`, created by `SampleRepository::createTables()`:

- `ucs_category` — the CatID (`FEETHmn`), empty when none;
- `ucs_source` — who wrote it: `0` none, `1` a person, `2` a UCS file name, `3` a deliberate
  **manual clear**, `4` the automatic inference.

The catalog schema version is **not raised**: the shared SELECT list does not read these columns, so
an older build and the DAW plug-in keep opening the same catalog, exactly as with `is_link`.

Precedence is the point of `ucs_source`:

- a person's assignment and a deliberate clear outrank anything automatic, now and after a rescan;
- a UCS file name outranks an inference, which can only fill an empty row or sharpen an earlier
  inference;
- clearing with Clear category records `manualClear`, so a later import or inference does not
  restore it.

## Reading a file name

A UCS name puts the CatID first: `FEETHmn_Footsteps-Concrete_Orange_01.wav`. The reader takes the
first underscore-separated field and accepts it **only when the table knows the CatID**; anything
else returns nothing. It never guesses from a description, a parent folder or a partial match, so
`FEETHmn-Footsteps.wav` and `kick_01.wav` stay unclassified.

The import shows what it will do before writing: files whose name gives a category, rows left alone
because a person assigned them, and files without a UCS name. It runs one transaction, changes no
file, and repeating it is safe.

## Inference: name, folder and sound

Most sound-design libraries do not use UCS file names. While the module is on, the Smart metadata
pass writes a category for a file even without a code, from three kinds of evidence
(`core/ucs/UcsInference`):

- **The path.** A folder that names a category (`Foley`, `Footsteps`, `Metal`, `Explosions`) settles
  the category; a small alias table covers the names a library uses instead (`Impacts` →
  DESIGNED, `Drones` → DESIGNED, `Swoosh` → SWOOSHES, `Sci-Fi` → SCIFI). The file name then picks
  the subcategory (`walk` → FOOTSTEPS/Human, `horse` → FOOTSTEPS/Horse, `spell` → MAGIC/Spell). With
  no subcategory clue the category's own *Misc* is written: a category-level answer, never an
  arbitrary row of the table.
- **The words.** Without a category folder, a word has to name one subcategory and beat the
  runner-up by a margin; two unrelated single-word matches stay unclassified. Words the table
  spells differently (`braam`, `whoosh`, `riser`, `impact`, `creak`) have their own small alias
  list.
- **The sound.** `resources/ucs/ucs_model.json` is a one-vs-rest linear head over the same 84
  schema-2 features the Type classifier uses, trained on FSD50K (`tools/ucs/train-ucs.py`,
  `tools/ucs/fsd50k-map.json`). Only classes that cleared a precision gate on the eval split are in
  the artifact; the per-class figures are in `docs/UCS_MODEL_REPORT.md`. A strong path answer keeps
  priority; the model fills a neutral name, confirms a weak one, or settles a category-level answer
  when it is confident.

Text inference is cheap and runs with the metadata pass; the sound is read from the buffer the pass
already decodes, so it costs one feature extraction and no extra file read. Nothing is written while
the module is off.

A file with a non-musical category is **typed FX**: a door slam keeps its category and stops
looking like a Lead or a Pad. The automatic musical guesses (name, adaptive classifier, acoustic
rules) are removed and an `FX` Type from the category takes their place; container metadata (a WAV
`smpl` type, an RX2 category) still wins through the resolver's priority, and a person's override is
applied afterwards. A MUSICAL category leaves the instrument Type alone.

A FOLEY category is also part of the foley class for field applicability: the analysis publishes no
musical key and no BPM for it, and the library shows `n/a` in both columns. A person can still enter
a value by hand. A one-shot has no automatic BPM either, whatever its type.

**AutoTag follows the category.** With the module on, a file whose UCS category is non-musical gets
that category's tag — `Weapons`, `Footsteps`, `Robots`, `Designed` — instead of an instrument tag the
sound only resembles, and a missing category tag is created when the reviewed proposals are applied.
The rule is `category` in the proposal's reason, so it is visible before anything is written. A file
with no category keeps the instrument rules, and a MUSICAL category keeps its instrument tag.

## Tests

`tests/TestSoundDesign.cpp` covers the table (715 entries, 82 categories, published spelling), the
query resolution (CatID, category, subcategory, unknown), file-name reading, assignment and filtering
through the repository, sort order with empty last, the import precedence rules, the module default,
and the CATEGORY column appearing only when the module is on. The inference cases pin a UCS name, a
category folder with and without a subcategory clue, the alias table, an ambiguous name that must
stay empty, the dismissal rule (strong only, never a container type or an override, never for
MUSICAL), the `inferred` precedence over an earlier inference but under a person or a file name, and
the whole Smart-metadata path: category written only with the module on. The shipped model is loaded
from `resources/ucs/ucs_model.json` and every label is checked against the table.

## Not in this stage

- Reading UCS names **during the scan**: the metadata pass and the explicit import are the writers.
- A model beyond FSD50K: classes the dataset does not separate (footsteps, doors, guns) stay with
  the words until a labelled corpus for them exists; the gate in `train-ucs.py` decides what ships.
- Third-party module packages: the Plugins page lists built-in modules only. No foreign code runs.
- Categories are not part of the DAW plug-in's project state or of drag-out metadata.
