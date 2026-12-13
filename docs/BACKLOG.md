# Sonicator Feature Backlog

The source of truth for roadmap items is the owner's external list:
`~/Documents/orange303/Sonicator Features.md`.

This file only tracks state, so the two lists cannot drift apart. Item numbers match the external list.
When an item is finished, record the commit or document here and append `✅` to the external line.

## Status

| № | Item | State |
|---|---|---|
| 1 | Crash reporting: log to GitHub, group similar crashes into one issue | Partly: the app writes a rolling log and a crash marker, and a report opens a prefilled issue. Automatic upload and grouping need a server. `docs/DIAGNOSTICS.md` |
| 2 | **Report** in Settings: bug, feature request, or format/bank support with a sample file | Done: **Settings → REPORT** has three buttons that open the matching prefilled issue; a sample file is attached by the user in GitHub. `docs/DIAGNOSTICS.md` |
| 3 | Integration with Sample Dicer, Loop Dicer, Drum Dicer (engine selection, Send to …) | Not started |
| 4 | Tag-cloud tab: every file a point coloured by its tag, audition on hover, click-free stop | Done: List / Cloud, one packed cloud, colour field gone, round points, hover audition, large soft lens, selection and hover glow. `docs/CLOUD_MAP.md` |
| 5 | Key and BPM passed to the DAW on drag | Done: BPM/root metadata in WAV copies and ACID/smpl chunks, manual BPM and Tap BPM (`c7ce5fc`, `16ce20d`). `docs/superpowers/specs/2026-11-14-bpm-and-daw-metadata-design.md` |
| 6 | Plugin system for new formats and network services | Not started |
| 7 | AI agents for library organisation | Not started |
| 8 | DAW panel integration (a tab like Splice in Studio One) | Research not started |
| 9 | VST3 and AU with full drag-and-drop, Match BPM, Match Scale | Partly: `SONICATOR` VST3/AU product build, host audio and MIDI, embedded dialogs, shared live catalog, project state, disabled heavy jobs; Cubase accepted. Other hosts and Match BPM/Scale open. `docs/PLUGIN.md` |
| 10 | Multi-format converter with settings | Done for the planned v1/v1.1 scope: WAV/AIFF/FLAC/MP3 (CBR+VBR, ID3) and OGG (comments), six operations, presets, preview, atomic publication, reports. `docs/BATCH_PROCESSING.md` |
| 11 | Smart AI content-type detection | Stage 1: hybrid metadata + acoustic rules + adaptive prototypes. `docs/SMART_ANALYSIS.md` |
| 12 | Training on user libraries, opt-in at first run and in Settings | Done: collection with consent, preview and deletion; `origin` keeps machine guesses out; deterministic global prototypes ship in the build; leave-one-install-out evaluation and a tag-candidate report. Dataset stays private in R2. Prototypes are weighted k-means centres since 2026-11-12 (one install carries the same total weight as another), and the shipped file is measured by cross-validation: 57.1% before, 65.7% after on the export of 2026-11-11. `docs/ARCHITECTURE.md`, `docs/superpowers/specs/2026-11-11-training-and-tag-promotion-design.md`, `services/training/README.md` |
| 13 | Collect custom tags and sample types into later builds as built-in | Report exists (`docs/tag-candidates.md`); no promotion yet because the bucket has no records. Learned standard tags now reach AutoTag as reviewed proposals; promotion stays manual and is recorded in `docs/TAG_PROMOTION.md` |
| 14 | Credits in About | Done: frameworks, libraries, decoders. `ui/settings/SettingsPanel.cpp` |
| 15 | Boosty donation link | Done: Settings → About. `ui/settings/SettingsPanel.cpp` |
| 16 | Move a waveform selection while playing; wheel changes its size | Done: dragging publishes the live selection and the wheel scales it around its centre (`72f6387`) |
| 17 | Turning on MIDI preview temporarily silences playback | Done (`72f6387`) |

## Open owner decisions

- **ONNX Runtime** is opt-in (`SONICATOR_ENABLE_ONNX=OFF` by default since 0.6.x): no model file ships
  and nothing calls `loadModel`, so the classifier branch is inactive and Type comes from DSP rules
  and learned prototypes. The `SONICATOR_ENABLE_ONNX=ON` path stays intact for a future local model.
  Recorded in `docs/DEPENDENCIES.md`.
- **Repository location:** the checkout lives in `~/Documents`, which iCloud synchronises. Builds inside
  it stall on evicted files and git operations that walk the history take minutes. Moving the checkout
  outside iCloud is recommended and not yet done.
