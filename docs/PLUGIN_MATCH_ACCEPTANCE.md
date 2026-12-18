# Plugin Match BPM / Match Scale — acceptance notes

Date: 2026-11-16. Branch: `stage-plugin-match`. Spec:
`docs/superpowers/specs/2026-11-16-plugin-match-bpm-scale-design.md`. Plan:
`docs/superpowers/plans/2026-11-16-plugin-match-bpm-scale.md`.

This file records what was actually run and what is still open. It is not a claim that the manual
host checklist has passed.

## Automated results

| Check | Command | Result |
|---|---|---|
| Debug, whole suite | `cmake --build --preset debug --target SonicatorTests` then `~/Library/Caches/sonicator-build/debug/tests/SonicatorTests` | exit 0, 1279 test cases, 272515 assertions |
| Release, whole suite | `cmake --build --preset release --target SonicatorTests` then `~/Library/Caches/sonicator-build/release/tests/SonicatorTests` | exit 0, 1279 test cases, 272517 assertions |
| Match subset, Release | `…/release/tests/SonicatorTests '[plugin-match]'` | exit 0, 61 test cases, 1836 assertions |
| Existing plugin suite | `…/debug/tests/SonicatorTests '[plugin]'` | exit 0, 25 test cases, 324 assertions |
| Preview editing suite | `…/debug/tests/SonicatorTests '[ui][edit]'` | exit 0, 15 test cases, 62 assertions |
| Standalone without plugin/tests | `cmake -S . -B ~/Library/Caches/sonicator-build/app-nomatch -G Ninja -DCMAKE_BUILD_TYPE=Debug -DBUILD_TESTING=OFF -DSONICATOR_BUILD_PLUGIN=OFF` then build `Sonicator` | exit 0; no Rubber Band fetched, Match code is not linked |
| VST3 + AU build (native Release) | `cmake -S . -B ~/Library/Caches/sonicator-build/plugin-match -G Ninja -DCMAKE_BUILD_TYPE=Release -DSONICATOR_BUILD_PLUGIN=ON -DBUILD_TESTING=OFF` then build targets `SonicatorPlugin_VST3 SonicatorPlugin_AU` | exit 0; the VST3 manifest step loaded the built bundle |
| Windows Debug, Match + REX2 (2026-12-18, 0.8.0) | `cmake --build build --config Debug --target SonicatorTests -j 6` then `.\build\tests\Debug\SonicatorTests.exe "[plugin-match]"` and `"[rex2]"` | exit 0; `[plugin-match]`: 71 test cases, 3011 assertions; `[rex2]`: 12 test cases, 1114 assertions |
| Windows Debug, whole suite (2026-12-18, 0.8.0) | `.\build\tests\Debug\SonicatorTests.exe` | exit 0; 1510 test cases (1501 passed, 9 platform-skipped), 289513 assertions |
| Windows Release, Match + VST3 (2026-12-18, 0.8.0) | `cmake --build build --config Release --target SonicatorTests SonicatorPlugin_VST3 -j 6` then `.\build\tests\Release\SonicatorTests.exe "[plugin-match]"` | exit 0; `SONICATOR.vst3` + `moduleinfo.json` built; `[plugin-match]`: 71 test cases, 3011 assertions |

The Render tests use a 440 Hz sine and measure zero crossings: the 120→128 result is within 5 cents,
the Am→Cm result is 523.25 Hz within 5 cents, and lengths are exact (330750 frames for 8 s at 120
into 128). This proves length and a steady tone, not musical quality.

## Open gates

- **pluginval**, strictness 10, `--skip-gui-tests` (the harness runs headless; the editor is covered
  by the UI tests): universal VST3 and AU both reported `SUCCESS` on 2026-11-16. The binaries were
  rebuilt from the branch HEAD with `plugin-universal`, `lipo -archs` reported `x86_64 arm64`, and
  `codesign --verify --deep --strict` passed. GUI tests in pluginval were not run.
- **auval**: covered by the universal CI job above. A local run would replace the owner's installed
  SONICATOR and was not done.
- **Windows MSVC build and tests**: Rubber Band (single-file amalgamation, built-in FFT, no
  threading), `SonicatorTests` (Debug + Release), and `SonicatorPlugin_VST3` (Release x64) now
  compile and pass locally on Windows on 2026-12-18. Windows CI workflow for 0.8.0 and a live
  Windows DAW host run still remain open.
- **Universal macOS and auval**: CI run 43782383735, job "macOS plugin (universal)", success on
  2026-11-16 for v1 — needs a fresh 0.8.0 universal/auval/pluginval run for the REX2 and batch drag
  changes; the Cubase/Logic manual checklist below is still open.
- **Listening test** (drum/bass/pad/vocal loops at 0.75/1/1.25/2 and ±3/±6 semitones) and
  preparation latency/memory numbers on 4/16-bar loops were not measured here.
- **Cubase/Logic manual checklist** (120 BPM 8 s loop → host 128 / 7.5 s, Am→Cm +3, both toggles,
  both off, reopen project, editor closed/open, two instances, drag into timeline, old files still
  open after a tempo change) is not executed.
- **Screenshots** of the transport at 100% and 125%, dark and light, were not captured.

## Known scope limits

- REX2 (`.rx2`) loops are supported via `Rex2Decoder` (with `RECY`/`GLOB` tempo fallback and slice
  MIDI preserved); sampler banks, tracker songs, disc entries and physical L/R stereo pairs remain
  refused with `Unsupported source for Match` so they do not silently match only their first part.
- Match Scale never changes major/minor; `Mode mismatch; cannot match scale` is the honest answer.
- Multi-sample batch drag with Match enabled prepares all selected items in order via
  `MatchBatchService` (confirmed one-shots pass through untouched under Match BPM only; any blocked
  or unsupported item refuses the batch explicitly without starting an OS drag).
- A corrupt file at a matched key is never deleted: the renderer publishes beside it as `-r1`,
  `-r2`…; after eight corrupt names the UI reports the corruption and asks for a manual cleanup.
- The ten-minute limit is a duration check, not a frame count, so a short high-rate file is not
  refused by mistake.
- A plain application build (`SONICATOR_ENABLE_MATCH=OFF`, i.e. no plugin and no tests) does not
  fetch or compile Rubber Band and does not link the Match renderer.
- Exports under `~/Library/Sonicator/exports/match/` are project media and are never cleaned
  automatically.
