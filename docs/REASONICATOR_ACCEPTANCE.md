# ReaSonicator acceptance

What the build and CI prove, and what only a machine with REAPER can settle. Update the date and the
package hash with every run.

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
  does not ship or carries a build-tree rpath; CI installs the package and then, from
  `$RUNNER_TEMP`, dlopens the installed dylib, runs the integration script twice (one startup block),
  checks an unrelated file in `UserPlugins` survives, and uninstalls.

## Manual matrix

REAPER itself is on nobody's runner, so the host side is unproven until someone opens it. Run the
same list on both REAPER builds that matter: **7.84 arm64** (the reported one) and the **current
release**. Record REAPER's version, macOS version, package name and its SHA-256.

Prepare the machine so nothing from a build tree can rescue the module: install from the package only,
and keep `REASONICATOR_LOG=1` in the environment (`launchctl setenv REASONICATOR_LOG 1`, then restart
REAPER); the log is `$TMPDIR/reasonicator.log`.

- [ ] `dlopen` of the installed dylib succeeds with a clean environment — `otool -L` shows only system
      libraries, no `onnxruntime`, no `/Users/...` rpath.
- [ ] The log reads `load: caller_version=… missing=0` and then `action id=…`; nothing in
      `missing required:`.
- [ ] The Action List command opens the tab; closing it and running the command again re-opens it.
- [ ] The catalog loads and the status line shows a count.
- [ ] **The panel reacts**: clicking a row selects it, *Filters* and *History* open their menus, typing
      in the search field filters and does not fire Action List shortcuts, *Play* and *Stop* work.
      With `REASONICATOR_LOG=1` each of those leaves a `click … on=<component>` or `key …` line —
      a click that leaves no line never reached JUCE.
- [ ] The log shows `window active=yes` when the tab is clicked; if it stays `no`, the host keeps the
      keyboard and the diagnosis is in the dock, not in the panel.
- [ ] Drag from a row into the arrangement inserts the file; a waveform range drag inserts the
      prepared WAV.
- [ ] Double-click inserts on the selected track at the playhead.
- [ ] Uninstall removes the dylib and exactly the marked startup block, and leaves every other file in
      `UserPlugins` alone.

If the tab opens but the panel does not react, that is the open defect: attach the log lines from the
first three clicks. Do not treat a visible tab as a working one.

## Pending by platform

- macOS docking: the tab appears and the panel paints, but input through the docked window is still
  under investigation; the diagnostics above were added for it.
- Linux: no extension in this edition, packages carry the application alone.
