# SONICATOR Play 0.9 — Oneshot MSEG implementation plan

The first milestone lets a musician shape a sample over its playback range, audition successive notes and reopen the same sound in a DAW. Scope is Oneshot with Pitch, Gain, Pan, Cutoff, Resonance and independent Depth and Rate destinations for LFO 1 and LFO 2. Loop, Slice and Instrument are outside this milestone.

## Proposed musical behavior

- One curve per Play instance, with one selectable destination and signed depth. Use a horizontal center line as neutral. Map node levels 0…1 to −1…+1 and multiply by depth in −1…+1. Start with two centered endpoints, Pitch, full depth and processing off. Opening the editor only changes the view. Provide a separate enable switch.
- Follow the existing matrix scales at full depth. Pitch spans ±24 semitones, Cutoff ±4800 cents, Pan ±1 and Gain adds ±1 to the linear gain sum around unity. Show units for the selected target. A bottom-to-center Gain ramp at full positive depth fades from silence to unity. Preserve the existing matrix limits and filter bypass.
- Capture the curve and routing when a voice starts. Edits affect the next trigger. Sustained voices keep their current shape. A legato pitch change that reuses a voice continues the curve. A retrigger or stolen voice starts fresh.
- The waveform shows the authored Start–End range. Playback uses each voice's actual start after matrix modulation and randomization. Follow source position, so transposition changes duration while events stay aligned to the sample. Preserve the normalized shape on sample replacement and mode changes. Init resets it.

## 1. Define the model and compatibility fixtures

- [ ] In `play/dsp/PlayTypes.h`, add a fixed-size `OneshotMseg` holding enabled, target, depth and `EnvelopeCurve`. Reuse the eight-node limit, outgoing segment tension and evaluator. Keep `singleEnvelope` and slice envelopes independent. Use stable target names in saved data. Leave existing matrix enums, slot assignments and host parameter IDs intact.
- [ ] Validate finite values, 2–8 ordered points, anchored endpoints, depth and tension bounds. Apply the same rules in both readers and the editor. Reject an unusable MSEG as a unit and fall back to disabled. Keep the rest of the patch usable.
- [ ] Before modifying the writer, capture a v1 test fixture containing a non-flat SingleEnvelope, non-default ADSR and matrix settings. Record the baseline Oneshot render. Test neutral mapping, both depth signs, endpoints and curved segments in `tests/TestPlayEngine.cpp`.

## 2. Make the processor own the complete patch

- [ ] Add the model to `PlayExtraState` in `play/state/PlayState.h`. In `PlayState.cpp`, write version 2 with an optional `OneshotMseg` XML child containing enabled, target, depth and the curve via `writeEnvelopeXml` / `readEnvelopeXml`. Always save the shape when disabled. Keep the existing 256 KiB limit and both supported APVTS root names. A v1 or missing child must clear any previously active MSEG on the same instance.
- [ ] In `play/PlayProcessor.{h,cpp}`, add a setter that validates and updates the complete value under `stateLock`. Commit each effective edit to processor state so a host save during a drag sees the latest accepted point. Notify the host of non-parameter changes at gesture completion via JUCE's non-parameter state change notification. Keep hover and editor visibility transient. This first version uses patch state for the whole MSEG, with no new automation lanes.
- [ ] Keep `getStateInformation` on its existing extra-state snapshot plus `apvts.copyState()` path. On `setStateInformation`, deserialize into fresh defaults, preserve matrix migration, install the new extra state, increment `stateGen` and publish before async file loading. Verify that load completion preserves restored settings and a missing source still allows the curve to be saved again. Restore must work with the editor closed.
- [ ] Extend the separate JSON path in `play/state/PlayPresetStore.cpp` using `envelopeToVar` / `envelopeFromVar`. Cover preset load, legacy presets and Init in the processor. A DAW project must restore from its own state even if the named preset was changed or removed.
- [ ] In `tests/TestPlayStateAndPresets.cpp`, round-trip a nontrivial curve through two processors and compare all nodes, tension, routing, depth, enable and APVTS values. Repeat disabled, missing-source, v1-over-active, malformed-child and maximum-size slice table cases. Check independent plugin instances and a second save after asynchronous load.

## 3. Render per voice

- [ ] Include the fixed-size model in `SliceTableSnapshot` alongside `singleSampleEnvelope`. Populate it in `publishCurrentSlices()`. Reuse the existing block snapshot in `PlayEngine::processBlock`. Publish on completed edits, avoiding a full slice-table allocation per mouse move. Serialize competing publishers and reject stale edit completions after host restore. Check rapid edits with retired snapshots and an open or closed editor.
- [ ] In `play/dsp/PlayEngine.{h,cpp}`, initialize voice state on every trigger path. Copy the model only for a newly started Oneshot voice. Derive phase from `clamp((position - startFrame) / max(1, endFrame - 1 - startFrame), 0, 1)` using double precision. Evaluate before computing the current pitch increment. Keep the last readable source position and short ranges consistent with the engine's existing stop condition.
- [ ] Combine the current value with the matrix contributions before their final limits. Keep matrix base sums separate from per-sample values to avoid accumulating modulation between matrix updates. Preserve velocity gain, fades, ADSR, release and pan law. Use the existing filter path. Avoid locks, allocations, reference-count destruction and UI access in the callback.
- [ ] In `tests/TestPlayEngine.cpp` and `tests/TestPlayArticulation.cpp`, verify each target with deterministic source data, overlapping notes, nonzero MIDI offsets, randomized starts, pitch changes, mono legato, voice reuse, two-frame ranges and different block sizes. Compare disabled and neutral renders with the baseline, including other modes. Measure CPU at maximum polyphony with eight curved nodes and compare with bypass.

## 4. Edit on the waveform

- [ ] Add MSEG beside EQ / MOD / LFO in both width calculation and placement in `play/PlayEditor.cpp`. Show the Oneshot controls for enable, target and depth in the editing view. Use `syncFromProcessor()` and the existing state-generation check to refresh on host restore, preset load and Init. Cancel obsolete drags when a new patch arrives.
- [ ] In `play/ui/PlayWaveformStage.{h,cpp}`, reuse existing curve drawing and hit testing where applicable. Map local time through Start–End and the zoom transforms in both directions. Keep endpoint times fixed. Double-click empty space to insert, drag a node to move, drag a segment to bend and delete a selected interior node with Delete/Backspace. Show the point limit and a neutral line.
- [ ] While editing, prioritize MSEG gestures over ADSR handles and file drag. Keep zoom, playback indication and range markers usable. Closing the view restores normal gestures and retains both envelopes. Add `tests/TestPlayUI.cpp` coverage for zoomed edits, capture loss, view toggling, editor recreation and restore during a drag. Inspect 940×620 and 1140×740 at representative display scales.

## 5. Acceptance and delivery

- [ ] Build Windows targets with `cmake --build build --config Release --target SonicatorTests SonicatorPlay_VST3`. Run `build/tests/Release/SonicatorTests.exe "[play]"` and the full suite. Build and validate AU on macOS. Run focused audio-review on snapshot lifetime, voice isolation, host state and test evidence. Run `graphify update .` after code changes.
- [ ] In Cubase/VST3 and Logic/AU, use two instances with different curves. Record a deterministic reference bounce with randomization off. Change only a point, check host save behavior, save with the editor closed, quit, reopen and bounce before opening Play. Compare audio and inspect both curves. Repeat with an older project, overlapping notes, bypass and an active editor during state restore. Record host versions, listening results and automated results separately.
- [ ] Update `docs/PLAY.md` and the Play manual with destination scales, next-trigger behavior, project recall and screenshots. Treat the proposed defaults as validated only after listening and host checks.
