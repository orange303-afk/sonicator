# SONICATOR Play — v1.0 Design Specification

Date: 2026-12-19
Status: Approved for v1 implementation (non-commercial optional VST3/AU plugin shipped with Sonicator 1.0)

## Intent & Identity

**SONICATOR Play** is a fast, expressive VST3/AU sampler instrument built inside the Sonicator repository (`play/`), reading Sonicator's existing already-analyzed SQLite catalog strictly **read-only**. It performs no scanning, smart analysis, ML, or destructive writes to original audio or instrument files.

| Field | Value |
|---|---|
| Product / plug-in name | `SONICATOR Play` |
| Company | `Ilya Orange` |
| Bundle id | `com.sonicator.play` |
| Manufacturer code | `Orng` |
| Plug-in code / AU subtype | `Snpl` |
| AU type | `aumu` (instrument) |
| VST3 category | `Instrument | Synth` |
| Formats | VST3 (Windows/macOS/Linux), AU (macOS) |
| License | Non-commercial / repository license (`AGPL-3.0-or-later`) |

## Core v1 Scope & Non-Goals

### Included in v1
- **Single active sample / instrument** (no layering in v1; state schema kept extensible).
- **Classic high-quality resampling** (4-point cubic Hermite / Catmull-Rom interpolation, zero latency, 64-voice polyphony).
- **Modes**:
  1. `Oneshot`: Root-note melodic playback (uses catalog-detected Pitch/RootNote or manual override), start offset + deterministic seeded start randomization, gate/oneshot toggle, direct on-waveform editable envelope.
  2. `Loop`: Seamless **FL-style equal-power crossfade loop** (`Forward`, `PingPong`, `Sustain`), draggable loop start/end + crossfade wedge directly on the waveform, direct on-waveform editable envelope.
  3. `Slice`: Automatic transient slicing (adapted from `Loop Dicer` + zero-crossing snap) or native `.rx2` slices, mapped chromatically from `sliceStartNote` (default C2 / MIDI 36), up to 64 slices. **Independent editable envelope per slice** directly on the waveform inside the selected slice bounds. Choke & Gate toggles.
  4. `Instrument`: Full expressive playback of `SF2`, `SFZ`, `EXS24`, `NKI`, `KRZ`, `AKP`, `SXT`, `XPM/PGM` instruments — honoring embedded velocity/key zones, root key, tuning, pan, attenuation, loops, exclusive/choke groups, AHDSR amp & mod envelopes, filters + keytrack + vel-to-filter, mod/vibrato LFOs, pitch bend, mod wheel (CC1), channel & poly aftertouch, sustain pedal (CC64). Non-destructive macro overrides (Attack/Decay/Sustain/Release/Cutoff/Resonance) save only into Sonicator Play presets.
- **Tracker modules** (`.mod`, `.xm`, `.s3m`, `.xi`, `.mdl`, `.669`, `.dsm`): Displays embedded sample slots in the bottom-right context panel; selecting a slot loads it into single-sample playback (`Oneshot`/`Loop`/`Slice`).
- **3-band Master EQ**: Low Shelf (120 Hz), sweepable Mid Bell (200–6000 Hz, Q=1.0), High Shelf (6000 Hz), ±12 dB + Bypass, edited via custom embedded curve popover.
- **Preset System**: JSON presets under `<settingsDir>/play-presets/` referencing source file + sub-index + parameters + custom/per-slice envelopes. Originals are never modified.
- **Read-only catalog browser**: Uses Sonicator's live `sonicator.sqlite` via `inspectCatalog` + `requireCompatibleSchema` with background `FolderIndexRunner` and `LibraryQueryRunner` (never blocks message thread). Also accepts OS drag-and-drop onto the waveform stage.

### Explicit Non-Goals (v1)
- No real-time time-stretching.
- No sample layering / multi-slot kits in v1.
- No slice randomization or per-slice pitch/filter/FX editing (only per-slice envelope).
- No saving edits back into `.sf2`/`.exs`/`.sfz`/`.nki`/audio files.
- No catalog scanning, smart metadata analysis, or ML tagging inside Play.

## UI & Craft Architecture

Matches Sonicator's Studio visual language (`theme::background/panel/raised/table/line/accent`, Manrope embedded typography, 4 px spacing grid, Dark/Light/System runtime themes, Interface Scale 100–150%) and the Figma sketch (`Page 1`):
- **Strictly NO default JUCE chrome**:
  - `setResizable(true, false)` (zero diagonal corner resize stripes).
  - Zero `juce::PopupMenu`, `juce::ComboBox` native popups, `juce::DialogWindow`, or `juce::AlertWindow`.
  - All menus, preset browser, filter/loop/root pickers, EQ drawer, Settings drawer, and Help/About overlay are custom in-window Studio popovers (`PlayPopover`).
- **Layout** (default `1140×740`, min `940×620`, max `1920×1200`):
  - **Header (56 px)**: Custom vector `SONICATOR PLAY` logo (with cyan accent triangle), centered Preset bar (prev/next + name trigger), micro stereo peak meter, `Settings`, `?`.
  - **Left Sidebar (`PlayBrowserPanel`, ~252 px)**: Search field + Starred chip, `LIBRARIES` tree, `FAVORITES` list, `FILES` virtualized list with compact metadata badge.
  - **Right Main Area**:
    - `PlayWaveformStage`: Header bar (`<` `>` sample steppers, title, format pill, root-note chip, filter pill, `EQ` chip, active voice dots) + high-DPI waveform canvas with direct on-waveform editable envelope curve, mode-specific markers (`Start`/`Rand`, `Loop`/`Crossfade`, `Slices`, `Instrument` loop/macro env), live playheads, OS drag-and-drop.
    - Bottom Control Deck: `PlaySegmentedBar` (`Oneshot | Loop | Slice`, or `Instrument` badge) + 8 context-sensitive `PlayKnob` precision rotary dials + right-side `PlayContextPanel` (instrument programs/zones, tracker sample slots, or single-sample metadata + live MIDI expression meters).
  - **Status Bar (26 px)**: Catalog status, loaded file/format info, active voices, last MIDI note/vel/expr.

## Real-Time Safety & State

- Audio thread (`PlayEngine::processBlock`) is strictly allocation-free, lock-free, file-free, and SQLite-free.
- Assets (`std::shared_ptr<const LoadedPlayAsset>`) and slice envelope tables (`std::shared_ptr<const SliceTableSnapshot>`) are built off-thread and published via atomic swap; superseded pointers go to a bounded SPSC retirement ring drained by the editor/message thread.
- Parameter smoothing uses `juce::SmoothedValue` per block/sample.
- State XML (`SONICATOR_PLAY_STATE`, version 1, max 256 KB) stores APVTS parameters, source path, sub-index, mode, custom envelope, per-slice positions/envelopes, browser folder/search, preset name, and logical window dimensions.
