# Sonicator 0.8.2 pre-release review

## Release preparation on `codex/full-scan-resume-0.8.2`

The original findings below cover v0.8.1 through 28d6483. They describe the pre-fix code.
Commit `830f0a6` addressed the three P1 findings. The 0.8.2 candidate addresses all four P2 findings.

- Folder Resume records the Sound Design setting and inference version in the extraction
  records. Inferred categories and the reuse marker commit together. Older results without
  the marker are refreshed once. Manual assignments, clears and file-name categories take priority.
- The indexing worker handles duplicate maintenance after cancellation with committed changes.
  Unchanged scans skip rebuilds unless a repair is pending. Folder removal keeps the dialog
  open through catalog work. Both file deletion paths flush one batch plan before moving files.
  Recovery ignores untouched paths and retains interrupted moves for explicit Undo.
- Changing the spectrum cache requests cancellation and queues the latest destination.
  The blocked-worker test holds the queue loader for up to one second and checks that a UI
  timer fires before release. It does not simulate a specific decoder or force a blocked read to exit.
- Space preflight counts all cache misses before sampling up to 128 durations. A 256-entry
  alternating queue with a one-byte budget raised the expected warning for 128 misses.

### Windows Release measurements

Same local fixtures before and after the fixes. These are individual runs, not performance guarantees.

| Measurement | Before | After |
|---|---:|---:|
| 300,000-row reconciliation, wall time | 7.66 s | 6.90 s |
| Unchanged rescan, wall time | 225 ms | 89 ms |
| Cache relocation call with blocked worker, UI time | 1,007 ms | <1 ms |
| 64-file Delete key handler, paged / virtual list | 945 / 936 ms | 427 / 420 ms |

The file moves and ignore updates still run in the key handler. Large selections can still
pause the interface. A separate SQLite writer held a lock during the folder removal test.
The UI timer fired while progress remained open and the catalog completed after lock release.

The full Windows Release suite passed 1,600 cases and 347,456 assertions with zero failures.
Nine cases skipped. Four required unavailable Reason or Ableton packs, three required permission
to create symlinks, one required directory backdating and one required POSIX write permissions.

The focused suite passed 231 cases with 3 skips. All 8 cases in the separate scale and P2
run passed. The cancellation and retry checks cover Eco, Balanced, Performance and Custom.
The Windows standalone, both VST3s and ReaSonicator built locally with ONNX disabled.
The 100-page manual passed structural verification. The installers have not been published.

### Remaining release checks

Test native Linux bind mounts, macOS, ASIO playback and DAW interaction. Windows junction and
drive-alias tests passed. Real symlinks require a Windows environment with permission to create
them. Verify the installer workflow, artifacts and source commit before publication. Keep
two-stage scanning and MFT/USN in the separate backlog.

### Reproduction commands

From the repository root in PowerShell, check each exit code before continuing.

```powershell
git status -sb
git log --oneline v0.8.1..HEAD
cmake --build build --config Release --target SonicatorTests Sonicator --parallel 6
& build/tests/Release/SonicatorTests.exe "[files],[delete-undo],[folder-delete],[remove],[indexing],[smart],[spectral],[scan-issues],[analysis-load],[menus]" --reporter compact
& build/tests/Release/SonicatorTests.exe --reporter compact
```

The standard suite excludes hidden scale tests. Run the scale fixture separately with
`& build/tests/Release/SonicatorTests.exe "[p2],[delete-scroll],[.scale]" --reporter compact`.

## P1 — Selection changes while the deletion menu is open

Reproduced with two catalogued temporary WAVs selected in the actual file list. Remove one of them
before opening the context menu. Restore a different WAV at the same path while the menu is open.
Choose Move to trash. Both files disappear, including the replacement that was absent at menu open.
Ctrl+Z restored both files in the probe.

- ui/MainComponentMenus.cpp:1338,1363–1367,1392–1400 computes eligibility, then captures the full selection.
- ui/MainComponentJobs.cpp:1664–1686 filters again and stages what now occupies each path.
- ui/MainComponentJobs.cpp:1716–1730,1772–1793 captures permanent deletion identity after the menu closes.
  Size and modification checks reduce risk. Permanent deletion of a replacement was not exercised.

Freeze the eligible set, volume/file identity and revision at menu open. Revalidate before staging,
reject replacements, and verify the staged object before disposal. Include same-size, same-time
replacements and mixed selections in regression tests. Retain the existing confirmation checks.

## P1 — Protected folders reachable through alternate paths

Static finding, platform reproduction pending. ui/MainComponentJobs.cpp:1485–1505 compares the
candidate lexically with the protected path and its canonical form. Ancestor symlink checks alone
cannot establish identity for another drive mapping or bind mount. This can affect exported project
media and folders containing the catalog or settings.

Compare both sets of resolved ancestors by volume and object identity. Refuse ambiguous paths.
Use isolated dummy protected directories for tests, including mapped drives, junctions and bind mounts.

## P1 — Partial folder inspection

Static finding. core/files/FileDisposal.cpp:205–236 checks descendants with a directory iterator,
then checks only the root identity before a separate recursive operation. Unreadable subtrees can
appear empty. Pending undo data may be missed, or a child may change after inspection.
Fail closed on enumeration errors and stop if a checked subtree changes. Test an unreadable child
and a late insertion in a previously visited directory.

## P2 — Full scan reuses results produced with Sound Design disabled

Reproduced with Footsteps/Concrete/walk_03.wav. Analyze with Sound Design off, enable it, then run
the folder Resume policy used by Full scan. The result was reused and the category remained empty.
Forced reanalysis produced FEETHmn. See core/smart/SmartAnalysisService.cpp:754,806,827–840 and
ui/MainComponentJobs.cpp:2271. Persist the relevant inference settings/version with the result,
or schedule a category-only pass on activation. Preserve user overrides.

## P2 — Synchronous catalog and journal work

- ui/MainComponent.cpp:3244 performs a full duplicate refresh after cancellation, including cancellation
  during discovery. ui/MainComponentJobs.cpp:1622–1628 closes folder progress before the synchronous
  catalog work in ui/MainComponent.cpp:1807,1859. The cancellation refresh predates this release.
- In an isolated SQLite catalog with 300,000 synthetic rows and distinct hashes, four calls to
  refreshDuplicates took 194.1, 183.3, 184.7 and 185.8 ms. This measures the repository call alone,
  excluding UI refresh, removal and filesystem work. Move maintenance to the catalog worker,
  skip unchanged scans and retain progress until completion.
- ui/MainComponentJobs.cpp:1680,1902–1924 rewrites the growing undo journal once per file on the UI
  thread. This existing quadratic cost matters for large selections. Use a durable incremental journal
  or a single durable batch plan with recovery markers. Preserve crash recovery before any move.

## P2 — A stalled decoder can still block the UI

Static finding. ui/MainComponentSettings.cpp:601 calls core/spectral/SpectralAnalysisService.cpp:45–48
on the message thread. Changing the cache location cancels and joins a running worker. A decoder
stuck in a read cannot observe cancellation. Defer applying the new location until the job retires,
or disable relocation while the job runs. A warning after 60 seconds cannot interrupt a blocked read.
Test with a controlled blocking reader and a responsive UI timer. No real decoder hang was reproduced.

## P2 — Space warning can miss a periodic queue

core/spectral/SpectralAnalysisService.cpp:128–142 samples indices floor(i * N / 128) on large queues.
For 256 alternating cached and uncached files with cached entries first, all 128 sampled entries are
cached. The code returns without checking free space for the 128 misses. Count misses in the worker,
sample their sizes, and test an alternating queue at a deliberately small limit.

## Verification and release scope

At 28d6483 the standard Windows Release suite passed 1,590 tests and 346,939 assertions. Nine tests skipped
because of unavailable packs, symlink permissions or filesystem semantics. Additional local probes
used synthetic files and isolated catalogs. The probes recorded behavior and were separate from
the normal suite. No project media were used. No new audio callback changes were identified.
No native Linux, macOS, ASIO playback or in-host validation was performed in this review.
The candidate now uses 0.8.2 in CMake, the manual and installer documentation.
