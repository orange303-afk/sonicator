# SONICATOR Play (VST3 / AU)

`play/` builds **SONICATOR Play**, a fast, expressive, non-commercial VST3/AU sampler instrument around Sonicator's existing already-analyzed SQLite catalog (`sonicator.sqlite`), opened strictly **read-only**.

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
  1. **Oneshot**: root-note transposition (from catalog Pitch/RootNote, WAV `smpl` chunk, or manual override), auto-skip leading silence on fresh load, draggable `S`/`E` markers + top range bar sliding (`moveRangeWithEdgeCompression`), start randomization + start modulation (`LFO`, `Velocity`, `Mod Wheel`, `Aftertouch`) with live animated indicator, **key-gated ADSR** (`ampAttack`, `ampDecay`, `ampSustain`, `ampRelease`) synced bi-directionally with the thin white smooth curve drawn over the orange waveform, and Gate toggle (ON = key-gated release, OFF = un-gated drum hit).
  2. **Loop**: seamless FL-Studio-style equal-power crossfade loop (`Forward`, `Ping-Pong`, `Sustain`), supporting both pre-loop lead-in (`loopStart >= xfade`) and self-overlap (`loopStart < xfade`, wrapping to `loopStart + xfade`). `Forward` and `Ping-Pong` start strictly at `loopStart` and bounce strictly within `[loopStart, loopEnd - 1]` (never returning to frame 0). Displays smooth dual equal-power curves (amber `cos`, cyan `sin`) in Forward/Sustain modes, blended ghost waveform peaks, source bracket, draggable `L`/`E` flags, draggable dashed `XF` edge, **drag anywhere inside the loop body to slide it preserving its exact length**, and **`Snap` chip** for zero-crossing loop boundary snapping (`±5 ms`, bypassed temporarily with `Shift`). The ADSR overlay curve is hidden in Loop mode to keep loop editing uncluttered.
  3. **Slice**: precomputed transient novelty curve (`PlayTransientDetector`) for real-time slice recalculation while turning the `Sens` knob, leading-silence skipping for Slice 0, zero-crossing snap (bypass with `Shift`), draggable slice boundaries, **double-click anywhere on the waveform to add a slice and double-click a slice line to remove it**, native `.rx2` slices, mapped chromatically from `sliceStartNote` (default C2 / MIDI 36), up to 64 slices, **`Cont` (Continuous Play) toggle** to play seamlessly past slice boundaries through the rest of the sample with live active-slice highlighting, and an **independent smooth white editable envelope per slice** (hidden by default; toggled by the **`Show per-slice envelope`** button in the bottom deck).
  4. **Instrument**: expressive playback of `SF2`, `SFZ`, `EXS24`, `NKI`, `KRZ`, `AKP`, `SXT`, `XPM/PGM` instruments via `InstrumentArticulation` (`core/sampler/InstrumentArticulation.h`), honoring AHDSR/AHD/DBD amp & mod envelopes, filters + keytrack + velocity-to-filter, mod/vibrato LFOs, exclusive/choke groups, velocity sensitivity, pitch bend, mod wheel (CC1), channel & poly aftertouch, sustain pedal (CC64), **master Pan**, and **Mono / Legato / Glide**. Non-destructive ADSR/filter macro offsets save only in Play presets and stay synced bi-directionally with the waveform ADSR curve.
- **Waveform interaction & DAW export**: Sonicator orange waveform palette (`theme::accent` vertical gradient), thin crisp white smooth curves (192-point quadratic midpoint smoothing for Slice envelopes, exact `(1-t)^2` decay/release curves for ADSR with live readout pill backdrop), mouse-wheel zoom anchored at cursor, trackpad pinch zoom, horizontal swipe / `Shift+Wheel` pan, middle-mouse-button drag pan, high-res PCM rendering when zoomed in, bottom zoom overview bar, clickable zoom reset badge (`1.8×`), and floating readout pill while dragging markers or ADSR nodes. **External drag-and-drop to DAW/plugins** via the header **`Drag` chip**, dragging any slice body in Slice mode, or `Ctrl/Cmd+Drag` on the waveform exports the active range (`[S..E]`, `[L..E]`, selected slice, or instrument sample) to a non-destructive WAV under `Sonicator/exports/drag/play` via `AudioExporter::exportSampleSelection`.
- **Keyboard navigation**: `Up` / `Down` arrow keys always step through the browser sample list regardless of which panel/control (or search box) currently has focus.
- **Bottom deck layout & voicing**: two-row Studio control deck (`deckH = 194`) with `Forward`/`Ping-Pong`/`Sustain`, `Snap`, `Filter`, `EQ`, and start-modulation source chips right next to `Oneshot | Loop | Slice`; Row 1 holds mode/tone controls (5 knobs in Oneshot without a duplicate `Mod` knob — depth lives in the `LFO`/`Vel`/`MW`/`AT` popover; 6 in Loop/Slice; 4 in Instrument); Row 2 holds **Attack / Decay / Sustain / Release** | divider | **Glide / Pan / Level** across Oneshot, Loop, and Instrument modes (Slice shows the frameless `Show per-slice envelope` toggle button with no right divider and hides `Glide`, leaving `Pan` and `Level`). A **Poly / Mono** segmented switch and **Legato** toggle chip sit directly above the right-hand context panel (enabling Legato switches voicing to Mono). Clean, zero-overlap fit down to the minimum `940×620` window size.
- **Branding**: custom `SONICATOR PLAY` logo bundled via `SonicatorAssets` (`resources/branding/play-logo-dark.png` and `resources/branding/play-logo-light.png`) with transparent alpha matting adapted cleanly for Dark and Light themes.
- **Status bar & About dialog**: hovering any control displays its concise hint in the status bar; when idle, the status bar shows the **full path of the loaded file** (smart middle-elision for long paths) alongside active voice count (`Voices: X/64` or `Mono · Voices: X/1`). The `?` About/Help popover reads **Sonicator Play by Ilya Orange** and includes clickable links for Gumroad, Bandcamp, Naukograd, GitHub, Ko-fi, and Boosty.
- **Master EQ (`play/dsp/PlayEq.h`)**: 5-stage biquad chain — **12 dB/oct Low Cut (HPF, 20–500 Hz, 20 Hz = Off)**, Low Shelf (120 Hz), sweepable Mid Bell (200–6000 Hz, Q=1.0), High Shelf (6000 Hz), and **12 dB/oct High Cut (LPF, 1.5–20 kHz, 20 kHz = Off)**, ±12 dB + Bypass + 6 knobs — edited via an embedded curve popover (`520×308`) with cyan draggable cut nodes, amber gain nodes, and a **lock-free 4096-point FFT PRE/POST spectrum analyzer** (`192` log-spaced bins with fractional low-frequency interpolation, 3-tap spatial smoothing, and smooth quadratic Bezier rendering).
- **Browser sidebar (`play/ui/PlayBrowserPanel.{h,cpp}`)**: vertically centered search field with inline `×` clear button + star toggle, **Tags / Type / Category (UCS 8.2.1)** filter chips with embedded Studio popovers (right-click clears active chip), **movable horizontal splitters** between `Libraries`, `Favorites`, and `Files` (persisted in state), **expandable recursive folder tree** with disclosure chevrons, **alternating dark/light row stripes** (`theme::table` / `theme::rowAlternate`, matching Sonicator's main library table; also used in `PlayContextPanel`), and **interactive 12 px draggable scrollbars** with track click-jump and hover/drag styling.
- **Non-destructive presets (`play/state/PlayPresetStore.{h,cpp}`)**: JSON `.splay` files under `<settingsDir>/play-presets/`. Source audio and instrument files are never modified.
- **State (`play/state/PlayState.{h,cpp}`)**: Versioned XML (`SONICATOR_PLAY_STATE`, v1, max 256 KB) saving APVTS parameters, source path, sub-index, custom envelope, slice positions/envelopes, browser context (folder, search, tags, type, categories, splitter fractions), preset name, and logical editor bounds (extensible `layerCount=1`).
- **Studio UI (`play/ui/`, `play/PlayEditor.{h,cpp}`)**: Custom Sonicator Studio controls (`PlayKnob`, `PlaySegmentedBar`, `PlayPopoverOverlay`, `PlayPickerList`, `PlayEqPopover`, `PlayWaveformStage`, `PlayContextPanel`, `PlayBrowserPanel`) reusing `ui/shell/Theme.h` and Manrope typography. `setResizable(true, false)` (no default JUCE corner grip), zero `juce::PopupMenu` / `ComboBox` / `DialogWindow`.

## Articulation Extensions in `core/`

- `core/sampler/InstrumentArticulation.h`: shared articulation struct (`AhdsrEnvelope`, `FilterMode`, `ZoneLoopMode`, LFOs, velocity/aftertouch/mod-wheel routing, choke class, pitch bend range).
- `core/sf2/Sf2Bank.{h,cpp}`: global instrument/preset zones, generators `5–13`, `21–30`, `33–38`, `54`, `56`, `57`, raw integer timecent accumulation before conversion (fixing preset additive `releaseVolEnv` scaling), signed `pan` (gen `17`), preset global `pmod` modulators, and `imod`/`pmod` modulators (CC1, channel pressure, velocity-to-filter).
- `core/sfz/SfzInstrument.cpp`: `ampeg_*`, `amp_veltrack`, `fil_type`/`cutoff`/`resonance`/`fil_keytrack`/`fil_veltrack`, `fileg_*`, `pitcheg_depth`, `pitchlfo_*`, `fillfo_*`, `amplfo_*`, `group`/`off_by`, `bend_up`/`bend_down`.
- `core/sampler/FileInstrument.cpp`:
  - **EXS24**: little-endian (`TBOS`) and big-endian (`JBOS`), `marker == 2` group offsets (choke/exclusive, volume, pan, ENV1 A/D/S/R, filter), and `marker == 4` global parameters (ENV1 amp envelope with 4th-power time curve, ENV2 mod envelope, filter 1, pitch bend).
  - **NKI (K2 & NiSS XML)**: group parsing (`voiceGroup`, volume, pan, tune), `<IntModulators>` AHDSR/AHD/DBD envelopes (ms -> s) targeting `volume` / `filterCutoff` / `pitch`, group filters, and `<Loops><Loop>` (`until_end` / `until_release` / `oneshot`).

## Build & Install (Windows x64 Release)

```powershell
cmake -B build -DSONICATOR_BUILD_PLAY=ON -DSONICATOR_BUILD_PLUGIN=ON -DBUILD_TESTING=ON
cmake --build build --config Release --target SonicatorTests SonicatorPlay_VST3 --parallel 4
```

Installed bundle path:
`C:\Program Files\Common Files\VST3\SONICATOR Play.vst3`

## Automated Verification (2026-12-19 — Stage 5)

- `SonicatorTests.exe "[play]"`: **24/24 test cases passed (42,281 assertions)** — adds assertions for **EQ Low Cut / High Cut** attenuation and bypass transparency, **Oneshot 5-knob Row 1** (`Mod` removed), **Slice hidden `Glide`**, and verifies all Stage 2–4 features (Ping-Pong, zero-crossing snap, Continuous Play, double-click slice editing, default-hidden per-slice envelope, Up/Down arrows, DAW drag export, key-gated ADSR, Mono/Legato/Glide, Instrument Pan, 4096-pt FFT analyzer, presets & state round-trip).
- `SonicatorTests.exe "[sf2],[sfz],[sampler]"`: **63 passed, 8 skipped (external library unmounted), 0 failed (772 assertions)**.
- Visual inspection of rendered PNG screenshots verified: new **SONICATOR PLAY** logo in both Dark (`play-logo-dark.png`) and Light (`play-logo-light.png`) themes, **Master EQ** with cyan Low Cut & High Cut curves/nodes/knobs, **Oneshot** without `Mod` knob, **Slice** without `Glide` knob and with frameless `Show per-slice envelope` toggle (no box or right divider), and `940×620` zoomed layout.
- **Still open for manual DAW QA**: live DAW scan/load/automation/drag-drop/listening in REAPER, Cubase, Live, Bitwig; `pluginval` (not installed in PATH); macOS AU build and `auval`.
