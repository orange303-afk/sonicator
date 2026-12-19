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
  1. **Oneshot**: root-note transposition (from catalog Pitch/RootNote, WAV `smpl` chunk, or manual override), start offset + deterministic seeded start randomization, Gate toggle, direct on-waveform editable envelope.
  2. **Loop**: seamless FL-style equal-power crossfade loop (`Forward`, `Ping-Pong`, `Sustain`), draggable `L`/`E` flags + cyan crossfade wedge, direct on-waveform editable envelope.
  3. **Slice**: transient slicing (`PlayTransientDetector`, zero-crossing snapped) or native `.rx2` slices mapped chromatically from `sliceStartNote` (default C2 / MIDI 36), up to 64 slices, with an **independent editable envelope per slice** drawn directly inside the selected slice. No slice randomization or per-slice FX/pitch editing.
  4. **Instrument**: expressive playback of `SF2`, `SFZ`, `EXS24`, `NKI`, `KRZ`, `AKP`, `SXT`, `XPM/PGM` instruments via `InstrumentArticulation` (`core/sampler/InstrumentArticulation.h`), honoring AHDSR amp & mod envelopes, filters + keytrack + velocity-to-filter, mod/vibrato LFOs, exclusive/choke groups, velocity sensitivity, pitch bend, mod wheel (CC1), channel & poly aftertouch, and sustain pedal (CC64). Non-destructive macro offsets save only in Play presets.
- **Tracker modules**: `.mod`, `.xm`, `.s3m`, `.xi`, `.mdl`, `.669`, `.dsm` display their embedded sample slots in the bottom-right context panel; selecting a slot loads it into single-sample playback.
- **3-band Master EQ (`play/dsp/PlayEq.h`)**: Low Shelf (120 Hz), sweepable Mid Bell (200–6000 Hz, Q=1.0), High Shelf (6000 Hz), ±12 dB + Bypass, edited via an embedded curve popover.
- **Non-destructive presets (`play/state/PlayPresetStore.{h,cpp}`)**: JSON `.splay` files under `<settingsDir>/play-presets/`. Source audio and instrument files are never modified.
- **State (`play/state/PlayState.{h,cpp}`)**: Versioned XML (`SONICATOR_PLAY_STATE`, v1, max 256 KB) saving APVTS parameters, source path, sub-index, custom envelope, slice positions/envelopes, browser context, preset name, and logical editor bounds (extensible `layerCount=1`).
- **Studio UI (`play/ui/`, `play/PlayEditor.{h,cpp}`)**: Custom Sonicator Studio controls (`PlayKnob`, `PlaySegmentedBar`, `PlayPopoverOverlay`, `PlayPickerList`, `PlayEqPopover`, `PlayWaveformStage`, `PlayContextPanel`, `PlayBrowserPanel`) reusing `ui/shell/Theme.h` and Manrope typography. `setResizable(true, false)` (no default JUCE corner grip), zero `juce::PopupMenu` / `ComboBox` / `DialogWindow`.

## Articulation Extensions in `core/`

- `core/sampler/InstrumentArticulation.h`: shared articulation struct (`AhdsrEnvelope`, `FilterMode`, `ZoneLoopMode`, LFOs, velocity/aftertouch/mod-wheel routing, choke class, pitch bend range).
- `core/sf2/Sf2Bank.{h,cpp}`: global instrument/preset zones, generators `5–13`, `21–30`, `33–38`, `54`, `56`, `57`, and `imod`/`pmod` modulators (CC1, channel pressure, velocity-to-filter).
- `core/sfz/SfzInstrument.cpp`: `ampeg_*`, `amp_veltrack`, `fil_type`/`cutoff`/`resonance`/`fil_keytrack`/`fil_veltrack`, `fileg_*`, `pitcheg_depth`, `pitchlfo_*`, `fillfo_*`, `amplfo_*`, `group`/`off_by`, `bend_up`/`bend_down`.

## Build & Install (Windows x64 Release)

```powershell
cmake -B build -DSONICATOR_BUILD_PLAY=ON -DSONICATOR_BUILD_PLUGIN=ON -DBUILD_TESTING=ON
cmake --build build --config Release --target SonicatorTests SonicatorPlay_VST3 --parallel 4
```

Installed bundle path:
`C:\Program Files\Common Files\VST3\SONICATOR Play.vst3`

## Automated Verification (2026-12-19)

- `SonicatorTests.exe "[play]"`: **12/12 test cases passed (33,875 assertions)** — covers SF2 global zones & articulation, SFZ opcodes, Oneshot chromatic Hermite resampling, Loop FL-style crossfade continuity, independent per-slice envelopes, Instrument expression (velocity, pitch bend, aftertouch, choke), EQ bypass/boost, transient detection, 50× ringing asset-swap stress test, XML state round-trip/clamping, non-destructive `.splay` presets, and `PlayEditor` lifecycle (`ResizableCornerComponent` absent).
- `SonicatorTests.exe "[sf2],[sfz],[sampler],[plugin]"`: **85 passed, 8 skipped (external library unmounted), 2 failed** (`TestSf2Preview.cpp:424` and `TestSamplerFormats.cpp:489` — pre-existing tests requiring a live host audio device `getCurrentAudioDevice() != nullptr`). Zero regressions in SF2/SFZ/sampler/plugin parsers or processors.
- Visual inspection of rendered 1140×740 PNG screenshots verified: Oneshot, Loop (crossfade wedge), Slice (per-slice envelope), Instrument (`PROGRAMS / SAMPLES` context panel), EQ popover (anchored under `EQ` button), and Presets popover.
- **Still open for manual DAW QA**: live DAW scan/load/automation/listening in REAPER, Cubase, Live, Bitwig; `pluginval` (not installed in PATH); macOS AU build and `auval`.
