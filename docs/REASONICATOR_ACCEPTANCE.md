# ReaSonicator acceptance

What has been proven automatically, and what only the owner's machines can settle. Update it with the
date and the build each run used.

## Proven by the build and CI

- `tests/TestReaSonicator.cpp`: tempo and key filters read the effective columns, favorites combine
  with tempo and text in one query, the dock's layout and search history persist on their own, and an
  existing-only catalog open never creates a file.
- Windows: `Reasonicator` builds in `release-windows-installer`; `build-msi.ps1` stages the DLL under
  `SONICATOR\REAPER` and fails when it is missing; the MSI carries the optional `ReaperFeature`;
  `packaging/tests` covers the integration script's install, idempotency and uninstall against a
  throwaway REAPER root.
- macOS: the universal pkg builds with the fourth component, `build-pkg.sh` fails without the dylib or
  a required slice, and CI installs the package and runs install, a second install and uninstall
  against a throwaway REAPER root.

## Requires a manual run

REAPER itself is not on any runner, so the host side is unproven until someone opens it.

Windows (done 2026-11-29 on the owner's machine, REAPER 7.86 x64):

- [x] The tab docks, shows the real catalog and the tree.
- [x] The waveform draws from the file, and the range drag prepares a WAV.
- [ ] A double click inserts on the selected track at the playhead.
- [ ] Auto Play follows the selection, and the volume slider changes preview level only.
- [ ] Playing the arrangement stops the preview.
- [ ] Typing in the search field no longer fires Action List shortcuts (fix `7f9caf9`).

macOS (pending):

- [ ] `DockWindowAddEx` accepts the JUCE peer's `NSView`: the tab appears in the docker at all.
- [ ] The panel paints, search and filters work, and the catalog opens from the shared path.
- [ ] `PlayPreviewEx` sounds through the host, and dragging into the arrangement inserts.
- [ ] `packaging/macos/reaper-integration.sh --install` finds the console user's REAPER folder.
- [ ] Uninstall removes the dylib and exactly the marked block, leaving the user's other lines.

If the tab never appears on macOS, the host side needs a different window strategy before the
component can ship; the package would then carry it as a manual copy only.
