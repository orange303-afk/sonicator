# SONICATOR Play (VST3 / AU)

`play/` builds **SONICATOR Play**, a fast, expressive, non-commercial VST3/AU sampler instrument around Sonicator's existing already-analyzed SQLite catalog (`sonicator.sqlite`), opened read-only for browsing. Clicking a file star updates that favorite in the shared catalog.

## Identity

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
| Option | `-DSONICATOR_BUILD_PLAY=ON` (default `OFF`) |

## Architecture

- **Real-time 64-voice engine (`play/dsp/PlayEngine.{h,cpp}`)**:
  - 4-point cubic Hermite (Catmull-Rom) resampling, zero latency, no time-stretching in v1.
  - Strictly allocation-free, lock-free audio callback; superseded `LoadedPlayAsset` and `SliceTableSnapshot` `shared_ptr`s retire through an epoch-gated queue drained off the audio thread.
  - Voices store `assetOwner` and are deactivated immediately on asset swaps so rapid browsing while holding MIDI notes never reads stale PCM.
- **Modes**:
  1. **Oneshot**: root-note transposition (from catalog Pitch/RootNote, WAV `smpl` chunk, or manual override), auto-skip leading silence on fresh load, draggable `S`/`E` markers + top range bar sliding (`moveRangeWithEdgeCompression`), start randomization (`Rand`), **raised-sine `Fade In` and `Fade Out`** (`oneshotFadeIn`, `oneshotFadeOut`) with dimmed attenuation slopes drawn directly on the waveform, **key-gated ADSR** (`ampAttack`, `ampDecay`, `ampSustain`, `ampRelease`) anchored to `startPos` and synced bi-directionally with the thin white smooth curve drawn over the orange waveform, and `Gate` toggle (ON = key-gated release, OFF = un-gated drum hit).
  2. **Loop**: seamless FL-Studio-style equal-power crossfade loop (`Forward`, `Ping-Pong`, `Sustain`), supporting both pre-loop lead-in (`loopStart >= xfade`) and self-overlap (`loopStart < xfade`, wrapping to `loopStart + xfade`). `Forward` and `Ping-Pong` start strictly at `loopStart` and bounce strictly within `[loopStart, loopEnd - 1]` (never returning to frame 0). Displays smooth dual equal-power curves (amber `cos`, cyan `sin`) in Forward/Sustain modes, blended ghost waveform peaks, source bracket, draggable `L`/`E` flags, draggable dashed `XF` edge, **drag anywhere inside the loop body to slide it preserving its exact length**, `Rand` start offset knob, and **`Snap` chip** for zero-crossing loop boundary snapping (`±5 ms`, bypassed temporarily with `Shift`). The ADSR overlay curve is hidden in Loop mode to keep loop editing uncluttered.
  3. **Slice**: precomputed transient novelty curve (`PlayTransientDetector`) for real-time slice recalculation while turning the `Sens` knob, leading-silence skipping for Slice 0, zero-crossing snap (bypass with `Shift`), draggable slice boundaries, **double-click anywhere on the waveform to add a slice and double-click a slice line to remove it**, native `.rx2` slices, mapped chromatically from `sliceStartNote` (default C2 / MIDI 36), up to 64 slices, `Choke` toggle (enabling `Choke` switches voicing to `Mono`), **`Cont` (Continuous Play) toggle** to play seamlessly past slice boundaries through the rest of the sample with live active-slice highlighting, and an **independent smooth white editable envelope per slice** (hidden by default; toggled by the **`Show per-slice envelope`** button in the bottom deck).
  4. **Instrument**: expressive playback of `SF2`, `SFZ`, `EXS24`, `NKI`, `KRZ`, `AKP`, `SXT`, `XPM/PGM` instruments via `InstrumentArticulation` (`core/sampler/InstrumentArticulation.h`), honoring AHDSR/AHD/DBD amp & mod envelopes, filters + keytrack + velocity-to-filter, mod/vibrato LFOs, exclusive/choke groups, velocity sensitivity, pitch bend, mod wheel (CC1), channel & poly aftertouch, sustain pedal (CC64), **master `Wide` / `Pan` / `Level`**, and **Mono / Legato / Glide**. Non-destructive ADSR/filter macro offsets save only in Play presets and stay synced bi-directionally with the waveform ADSR curve.
- **Filter, Output & Reference Tone**:
  - Master TPT resonant filter (`play/dsp/PlayTptFilter.h`) enabled by default in **`LP12`** mode with `cutoff = 20000 Hz` and `resonance = 0%`.
  - **Stereo widener (`Wide`, `play/dsp/PlayStereoWidener.h`)** available across all modes — widens stereo signals and creates mono-compatible stereo width from mono sources.
  - **Soft clip** checkbox in `Settings` (unobtrusive output limiter preventing clipping).
  - **Pitch Bend Range (`Bend`)** in `Settings` (`−`, `±N st`, `+`, quick chips `2` / `12` / `24`).
  - **`A440` reference tone** checkbox next to the `Root note` chip in the waveform header.
  - Visual waveform height scales with `Level` (`volumeDb`).
- **Modulation Matrix (`Mod`) & Dual LFO + S&H (`LFO`)**:
  - 8-slot Modulation Matrix popover (`play/ui/PlayModPopover.{h,cpp}`): default Slot 1 = `Velocity -> Gain +100%` (linked bidirectionally with `velSens`); remaining slots assignable across sources `Velocity`, `Modwheel`, `Aftertouch`, `Random`, `LFO 1`, `LFO 2`, `S&H` and targets `Pitch`, `Pan`, `Cutoff`, `Resonance`, `Sample Start`, `Loop Position` (unified granular loop shift), `Xfade`, `Gain`, `LFO 1 Speed`, `LFO 1 Depth`, `LFO 2 Speed`, `LFO 2 Depth` (`-100%` to `+100%`). Mode-unavailable targets render dimmed.
  - Dual LFO & Sample & Hold popover (`play/ui/PlayLfoPopover.{h,cpp}`) with waveform shape, Hz / tempo-sync division, depth, delay, fade, phase, smoothing (S&H), and retrigger.
  - Legacy unused `startMod*` parameters are marked non-automatable; all active parameters have unique human-readable DAW automation names and formatters.
- **Waveform interaction & DAW export**: Sonicator orange waveform palette (`theme::accent` vertical gradient), thin crisp white smooth curves (192-point quadratic midpoint smoothing for Slice envelopes, exact `(1-t)^2` decay/release curves for ADSR with live readout pill backdrop), mouse-wheel zoom anchored at cursor, trackpad pinch zoom, horizontal swipe / `Shift+Wheel` pan, middle-mouse-button drag pan, high-res PCM rendering when zoomed in, bottom zoom overview bar, clickable zoom reset badge (`1.8×`), and floating readout pill while dragging markers or ADSR nodes. **External drag-and-drop to DAW/plugins** by **right-click dragging a region or multiple slices** on the waveform (or dragging a slice body / `Ctrl/Cmd+Drag`), exporting a non-destructive WAV under `Sonicator/exports/drag/play` via `AudioExporter::exportSampleSelection`.
- **Keyboard navigation**: `Up` / `Down` arrow keys always step through the browser sample list regardless of which panel/control (or search box) currently has focus.
- **Bottom deck layout & voicing**: two-row Studio control deck (`deckH = 194`) with `Forward`/`Ping-Pong`/`Sustain`, `Snap`, `Gate`/`Choke`, `LP12` filter picker, **`EQ`**, **`Mod`**, and **`LFO`** chips right next to `Oneshot | Loop | Slice`; Row 1 holds mode/tone controls (7 knobs in Oneshot: `Start`, `Rand`, `Fade In`, `Fade Out`, `Pitch`, `Cutoff`, `Reso`; 7 in Loop including `Rand`; 6 in Slice; 4 in Instrument); Row 2 holds **Attack / Decay / Sustain / Release** | divider | **Glide / Wide / Pan / Level** across Oneshot, Loop, and Instrument modes (Slice shows the frameless `Show per-slice envelope` toggle button on the left and keeps `Wide`, `Pan`, and `Level`). A **Poly / Mono** segmented switch and **Legato** toggle chip sit directly above the right-hand panel, which splits into equal **`EXPRESSION`** (live `VEL`/`MW`/`AT`/`PB` meters) and **`INFO`** (format subtitle, 2×4 stats grid, clickable tag pill that filters the browser) cards in single-sample mode. Clean, zero-overlap fit down to the minimum `940×620` window size.
- **Branding**: custom `SONICATOR PLAY` logo bundled via `SonicatorAssets` (`resources/branding/play-logo-dark.png` and `resources/branding/play-logo-light.png`) with transparent alpha matting adapted cleanly for Dark and Light themes.
- **Status bar & About dialog**: hovering any control displays its concise hint in the status bar; when idle, the status bar shows the **full path of the loaded file** (smart middle-elision for long paths) alongside active voice count (`Voices: X/64` or `Mono · Voices: X/1`). The `?` About/Help popover reads **Sonicator Play by Ilya Orange** and includes clickable links for Gumroad, Bandcamp, Naukograd, GitHub, Ko-fi, and Boosty.
- **Master EQ (`play/dsp/PlayEq.h`)**: 5-stage biquad chain — **12 dB/oct Low Cut (HPF, 20–500 Hz, 20 Hz = Off)**, Low Shelf (120 Hz), sweepable Mid Bell (200–6000 Hz, Q=1.0), High Shelf (6000 Hz), and **12 dB/oct High Cut (LPF, 1.5–20 kHz, 20 kHz = Off)**, ±12 dB + Bypass + 6 knobs — edited via an embedded curve popover (`520×308`) with cyan draggable cut nodes, amber gain nodes, and a **lock-free 4096-point FFT PRE/POST spectrum analyzer** (`192` log-spaced bins with fractional low-frequency interpolation, 3-tap spatial smoothing, and smooth quadratic Bezier rendering).
- **Browser sidebar (`play/ui/PlayBrowserPanel.{h,cpp}`)**: vertically centered search field with full Sonicator search syntax + `SearchSyntaxCard` (hover magnifier or `F1`) + inline `×` clear button + star toggle; **Tags / Type / Show** filter chips (`Show` toggles `hideEmpty`, `hideDuplicates`, `mergeStereoPairs`, `showLoops`, `showOneShots`; right-click clears/resets); **collapsible `LIBRARIES` & `FAVORITES` headers** (single-click disclosure arrow or double-click header); **expandable recursive folder trees in both `LIBRARIES` and `FAVORITES`**; **movable horizontal splitters** between `Libraries`, `Favorites`, and `Files`; **format-only `FILES` badges** (`WAV`, `L+R`, `FLAC`, etc. — never pitch or BPM); **clickable `FILES` header count pill (`N / 500 ▾`)** selecting display limit `100` / `500` / `1000` / `5000` / `∞ (All)` (persisted as `browserFileLimit`, `0` = unlimited via SQLite `LIMIT -1`); in-memory stereo-pair folding for existing read-only catalogs (including `04L`/`05R`, `Pad01L`/`Pad01R`, `_Left`/`_Right`); alternating row stripes; and interactive 12 px draggable scrollbars.
- **ReaSonicator handoff (`core/settings/PlayHandoff.h`)**: `Load to SONICATOR Play` in ReaSonicator's sample context menu creates a track with SONICATOR Play, enables **Record Arm** and **All MIDI Inputs**, and hands off the sample path safely via a timestamped JSON file.
- **Non-destructive presets (`play/state/PlayPresetStore.{h,cpp}`)**: JSON `.splay` files under `<settingsDir>/play-presets/` with vertically centered `"New preset name..."` input. Source audio and instrument files are never modified.
- **State (`play/state/PlayState.{h,cpp}`)**: Versioned XML (`SONICATOR_PLAY_STATE`, v1, max 256 KB) saving APVTS parameters, source path, sub-index, custom envelope, slice positions/envelopes, browser context (folder, search, tags, type, filter flags, `browserFileLimit`, splitter fractions, collapsed states), preset name, and logical editor bounds (extensible `layerCount=1`).
- **Studio UI (`play/ui/`, `play/PlayEditor.{h,cpp}`)**: Custom Sonicator Studio controls (`PlayKnob`, `PlaySegmentedBar`, `PlayPopoverOverlay`, `PlayPickerList`, `PlayEqPopover`, `PlayModPopover`, `PlayLfoPopover`, `PlayWaveformStage`, `PlayContextPanel`, `PlayBrowserPanel`) reusing `ui/shell/Theme.h` and Manrope typography. `setResizable(true, false)` (no default JUCE corner grip), zero `juce::PopupMenu` / `ComboBox` / `DialogWindow`.

## Articulation Extensions in `core/`

- `core/sampler/InstrumentArticulation.h`: shared articulation struct (`AhdsrEnvelope`, `FilterMode`, `ZoneLoopMode`, LFOs, velocity/aftertouch/mod-wheel routing, choke class, pitch bend range).
- `core/sf2/Sf2Bank.{h,cpp}`: global instrument/preset zones, generators `5–13`, `21–30`, `33–38`, `54`, `56`, `57`, raw integer timecent accumulation before conversion (fixing preset additive `releaseVolEnv` scaling), signed `pan` (gen `17`), preset global `pmod` modulators, and `imod`/`pmod` modulators (CC1, channel pressure, velocity-to-filter).
- `core/sfz/SfzInstrument.cpp`: `ampeg_*`, `amp_veltrack`, `fil_type`/`cutoff`/`resonance`/`fil_keytrack`/`fil_veltrack`, `fileg_*`, `pitcheg_depth`, `pitchlfo_*`, `fillfo_*`, `amplfo_*`, `group`/`off_by`, `bend_up`/`bend_down`.
- `core/sampler/FileInstrument.cpp`:
  - **EXS24**: little-endian (`TBOS`) and big-endian (`JBOS`), `marker == 2` group offsets (choke/exclusive, volume, pan, ENV1 A/D/S/R, filter), and `marker == 4` global parameters (ENV1 amp envelope with 4th-power time curve, ENV2 mod envelope, filter 1, pitch bend).
  - **NKI (K2 & NiSS XML)**: group parsing (`voiceGroup`, volume, pan, tune), `<IntModulators>` AHDSR/AHD/DBD envelopes (ms -> s) targeting `volume` / `filterCutoff` / `pitch`, group filters, and `<Loops><Loop>` (`until_end` / `until_release` / `oneshot`).

## Build & Install (Windows x64 Release)

The 0.8.0 Windows MSI and both macOS PKGs carry Play as an opt-in feature. Choose the VST3 on
Windows or the VST3 and/or Audio Unit on macOS, then rescan the host's plug-ins.

To build from source on Windows:

```powershell
cmake -B build -DSONICATOR_BUILD_PLAY=ON -DSONICATOR_BUILD_PLUGIN=ON -DSONICATOR_BUILD_REASONICATOR=ON -DBUILD_TESTING=ON
cmake --build build --config Release --target SonicatorTests SonicatorPlay_VST3 Reasonicator
```

Installed paths:
- `C:\Program Files\Common Files\VST3\SONICATOR Play.vst3`
- `%APPDATA%\REAPER\UserPlugins\reaper_reasonicator.dll`

## Automated Verification (2026-12-19 — commit `5fcaa56`)

- `SonicatorTests.exe "[play],[reasonicator],[stereo-pairs],[database]"`: **147 passed, 1 skipped (Windows symlink privilege), 56,440 assertions passed**.
- Covers Mod Matrix & dual LFO/S&H (including `LFO 1/2 Speed` & `Depth`), `Wide` stereo widener, `LP12` open default filter, DAW automation audit (non-legacy params unique & automatable; legacy `startMod*` hidden), Oneshot raised-sine `Fade In`/`Fade Out`, `Choke` → `Mono` in Slice mode, `A440` ref tone, `EXPRESSION` + `INFO` split card with clickable tag filter, format-only `FILES` badges, collapsible `LIBRARIES`/`FAVORITES` (arrow click + double-click), expandable `FAVORITES` tree, clickable `FILES` display limit (`100`/`500`/`1000`/`5000`/`∞`), `Show` visibility checkboxes, search syntax + `SearchSyntaxCard`, right-drag region/multi-slice DAW export, ReaSonicator `Load to SONICATOR Play` handoff, and mono stereo-pair merging (`04L`/`05R`, `Pad01L`/`Pad01R`, `_Left`/`_Right`).
- Screenshots generated via `SONICATOR_PLAY_SHOT_DIR` and visually inspected (`940×620` min size and `1140×740` default).
- **Still open for manual DAW QA**: live DAW scan/load/automation/drag-drop/listening in REAPER, Cubase, Live, Bitwig; `pluginval` (not installed in PATH); macOS AU build and `auval`.


## Oneshot modulation envelope

Choose **MSEG → Edit curve** to draw over the playback range. Double-click empty space to add a point or an interior point to remove it. Drag a point to move it, or drag between points vertically to bend the segment. The centre line is neutral. Choose a destination and signed depth in the MSEG menu, then switch on **Enable modulation**. Pitch, Gain, Pan, Cutoff, Resonance, and the depth or rate of either LFO are available. Route the chosen LFO to an audible destination in Mod to hear its changes.

Each note captures the current curve and follows its own sample position from Start to End. ADSR remains active. Existing projects open with modulation disabled. Curves and routing are saved in the host project and in Play presets.
