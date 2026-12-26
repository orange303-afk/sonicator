# ReaSonicator acceptance

What the build and CI prove, and what only a machine with REAPER can settle. Update the date, the
package hash and the REAPER version with every run.

## Proven automatically

- `tests/TestReaSonicator.cpp`: tempo and key filters read the effective columns, favorites combine
  with tempo and text in one query, the dock's layout and search history persist on their own, and an
  existing-only catalog open never creates a file.
- Windows: `Reasonicator` builds in `release-windows-installer`; `build-msi.ps1` stages the DLL under
  `SONICATOR\REAPER` and fails when it is missing; the MSI carries the optional `ReaperFeature`;
  `packaging/tests` covers the integration script's install, idempotency and uninstall against a
  throwaway REAPER root.
- macOS: the universal and the 10.15 packages build with the fourth component; `build-pkg.sh` fails
  without the dylib or a required slice; the package test rejects a payload that links a runtime it
  does not carry or carries a build-tree rpath; CI installs the package and then, from
  `$RUNNER_TEMP`, dlopens the installed dylib, runs the integration script twice (one startup block),
  checks an unrelated file and a foreign `libonnxruntime.dylib` survive, and uninstalls.

## Manual matrix

REAPER itself is on nobody's runner, so the host side is proven only where someone opened it. Run the
same list on both REAPER builds that matter: **7.84 arm64** (the reported one) and the **current
release**. Record REAPER's version, macOS version, package name and its SHA-256.

Prepare the machine so nothing from a build tree can rescue the module: install from the package only,
and keep `REASONICATOR_LOG=1` in the environment (`launchctl setenv REASONICATOR_LOG 1`, then restart
REAPER). The log is `$TMPDIR/reaper_reasonicator/reasonicator.log`, and it names the load result, the
action id, the docker state, the docked geometry and every click that reaches JUCE.

### 0.9.1 regression check for folder changes during search

1. Give two library roots distinct display names in SONICATOR. Use roots with different samples and at least one with more than 400 matches.
2. In ReaSonicator, scroll until the next page starts loading. Switch between the renamed roots and an ordinary folder while typing a search, then press Enter.
3. Verify that only the last folder and query determine the rows and count. Wait for older requests to finish and confirm that their rows never reappear.
4. Choose a tag and a sample type, then enter a query with no matches. Check for an empty list and “No matching samples”.
5. Choose **Clear filters**. Check that the search field and folder selection clear, the library returns and both renamed folders still respond.

### Windows, REAPER 7.86 x64 — 2026-11-30

- [x] The tab docks, shows the real catalog (400 of 350448) and the folder tree.
- [x] The waveform draws from the file; range drag prepares a WAV.
- [x] Closing and re-opening keeps the tab's place.
- [ ] Double-click inserts on the selected track at the playhead.
- [ ] Auto Play follows the selection; the volume slider changes preview level only.
- [ ] Playing the arrangement stops the preview.

### macOS 26.7.3, REAPER 7.84 arm64 — 2026-11-30

Set with a local arm64 build of `84286e6` installed into `UserPlugins` by the integration script:

- [x] `load: caller_version=526 missing=0`, `action id=53000`; no `missing required:` line.
- [x] The docked view belongs to REAPER (`viewSuperview=REAPERSwell_hwnd`) and is not hidden.
- [x] No second window and no empty frame: macOS uses a borderless peer with no frame to leave behind.
- [x] The panel fills the tab (`dock+0 panel=showing 390x761`, then `372x779` as the docker resized).
- [x] Clicks reach JUCE (`click x=… y=…` lines) and the panel responds; owner confirmed the tab works.
- [ ] Drag from a row into the arrangement, and a waveform range drag.
- [ ] Double-click insert, Auto Play and the preview volume.
- [ ] Re-opening the tab after closing it, and project reload.
- [ ] The universal package on a clean Mac (`84286e6` and later), and the 10.15 package.

### What is still open

- The macOS universal package is the next thing to install on a Mac that never built SONICATOR: the
  local build above proves the host side, not the packaging path.
- Linux ships the application alone; there is no REAPER extension there.
