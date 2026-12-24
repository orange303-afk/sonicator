# RMMedia feedback — scan, upgrade and library plan

Baseline: codex/0.9 at b58fd2e. Status: proposed, based on the six reports and three screenshots recorded on 24 December and a source review. Reproduce on the baseline before changing behavior. Keep the existing 0.9 candidate available for comparison.

## Delivery order

1. Capture the scan baseline below, reproduce all four reports on isolated fixtures and add failing regression cases. Run the same fixtures after each change.
2. Ship live worker limits, upgrade directory recovery, a single library tree and the low-load controls in the next 0.9 candidate. Each change should be independently revertible.
3. Deliver discovery-first indexing and incremental enrichment in a separate milestone as agreed in the scan backlog. Gate it on catalog compatibility, crash recovery and measurements. Do not describe the first release as header-only scanning.

## 1. Apply the current load setting to running work

Owners: core/indexing/IndexingService.cpp, core/smart/SmartAnalysisService.cpp, ui/MainComponentSettings.cpp and the progress UI.

Indexing snapshots scanWorkers at startup. Smart analysis captures workerCount before starting ExtractionPool. Both pause controls currently wake the old configuration. Changing only the progress label or refreshing the limit between batches misses a large batch already in flight.

- Give each service a live concurrency limit and a count of active operations protected by the same lock as its pause predicate. Reuse a small admission primitive for both services. Keep a bounded pool of up to eight low-priority threads, sized for available work and able to grow after a low initial setting. Idle threads sleep. Apply the limit to inline fallback work too.
- Acquire a permit before expensive work. Release it on success, exceptions, cancellation and before sleeping at a cooperative pause checkpoint. Reacquire on resume before further DSP. Never wait for admission with a database lock or a full result queue held. Let non-interruptible calls finish their current unit. Show Pausing until active work drains. On live reductions stop admitting work above the new limit. Wake waiters on limit change, resume, cancellation, failure and shutdown.
- Keep the writer draining and preserve ordered Smart publication. Admit queued Smart jobs in FIFO order so the oldest pending future can complete. Recompute pending limits from the live setting, drain existing excess without discarding results. Carry the setting into the second stage of Full scan. Show actual busy count and selected limit separately.
- Test with barriers and counters around real work, including a mid-file pause. Exercise 8 → 4 → 1 → 8, 1 → 8 within a single batch, repeated pause, cancel while parked, failed worker startup, writer failure, a slow first result and Full scan stage transition. After a settled pause and Resume at four, peak active work must be at most four. Each eligible file completes once and the catalog matches an uninterrupted run. Check progress and memory bounds.

## 2. Recover the previous application directory during MSI upgrades

Owners: packaging/windows/Sonicator.wxs, generate-payload.py and test-install.ps1.

The v0.8.3 generator derives the executable component ID from app/sonicator.exe. Read-only inspection of the File and Component tables in the released 0.8.3 MSI and the 0.9.0 candidate confirmed the same executable key path, component DF116749-95E9-518C-85B0-316617C1F0F1 and INSTALLFOLDER directory. Lock the mapping with a generator test.

- Use Windows Installer AppSearch with a CompLocator directory lookup on that component. Put the result in a separate public secure property. Verify the result is the parent of the registered executable. Apply it only for a related installed product, before CostFinalize in both UI and silent execution. Sequence detection before use and before removal of the previous product. Ensure the UI selection survives elevation and the execute sequence.
- Priority is explicit INSTALLFOLDER or Browse selection, then a valid existing install, then the standard directory for a fresh installation. If an old volume is offline, report it and require an explicit alternative for unattended relocation. Handle plugin-only installs with no app component. Keep VST3 paths and optional component selections independent. Avoid relying on values first written by the new version.
- On a disposable Windows machine install the released 0.8.3 into a secondary path containing spaces and Unicode. Inspect Custom Setup, complete the upgrade, launch via shortcut and verify one installation, correct paths, optional Play and REAPER selections and no stray default copy. Repeat silent, explicit override, same-version reinstall, repair, rollback, uninstall and fresh install. Retain verbose MSI logs and inspect package tables.

References: [CompLocator](https://learn.microsoft.com/en-us/windows/win32/msi/complocator-table) and [AppSearch](https://learn.microsoft.com/en-us/windows/win32/msi/appsearch-action).

## 3. Display overlapping library roots once

Owners: core/database/FolderIndex.cpp, ui/library/FolderTree.cpp, FolderIndexRunner and tests/TestFolderIndex.cpp. Check all consumers of FolderIndex, including Play and ReaSonicator.

- Reproduce child registration → Ignore → scan DRUMS → unignore child. Compare normalized full paths, sample IDs and counts before concluding that two visible nodes represent one folder. Use a second disk with an identically named folder as a negative control.
- Preserve the registered roots and derive a separate visible root list for All samples. Apply scope and visibility rules first. Normalize separators and compare whole path components with the existing platform rules. Retain distinct drives, shares, case-sensitive paths and intentional aliases. Do not use basenames or raw string prefixes.
- Build ancestor chains to the outermost visible ancestor independent of registration order. Current traversal stops at the first matching root. Explicitly connect registered empty descendants when empty folders are visible. Keep a child accessible when its parent is outside the current view. Preserve selection, expanded nodes, aliases, independent Favorites and root-specific scan actions. Reuse the same rule for scoped views.
- Never call SampleRepository::removeFolder to collapse a display duplicate. It deletes catalog rows and ignore entries. Check the scanner separately for repeated processing of identical paths across overlapping roots. Deduplicate within the current traversal only if reproduced, without changing coverage or missing-file handling.
- Assert one node under DRUMS/LIVES after refresh and restart, both registration orders and three nesting levels. Cover Ignore, Show ignored, Hide empty, scoped roots, similarly prefixed siblings, renamed roots and Favorites. Verify identical sample IDs, stars, tags, overrides, ignore entries and files before and after the tree refresh.

## 4. Make scanning usable while working in a DAW

The screenshot shows 193.5 W package power at 79 °C. The report mentions temperatures approaching 85 °C. Stage, worker count and other processes are unknown. Measure on the same machine and compare completed work as well as time to first use.

### Baseline and immediate controls

- Instrument traversal, stamp lookups, header reads, decoding, DSP, hashing, SQL writes, duplicate updates, Smart extraction, verification and UI refresh separately. Record wall time, process CPU seconds, read bytes, peak memory, active workers, queue depth, rows committed, first searchable row, first preview and p95 UI latency. Record package power only where available. Never infer watts from thread count.
- Use the same mixed library of short hits, long recordings, WavPack, containers, sidecars and duplicates. Run cold import, unchanged rescan, 1% changes, sidecar-only edit, interrupted resume and unavailable root. Repeat three times per configuration, reporting medians and worst UI stalls. Compare Eco, Balanced and Custom 8 with and without a playing Cubase project. Record audio dropouts separately.
- Expose the existing Eco mode and live limit in scan progress. Keep existing load choices. Add a persisted option to run Smart analysis after ordinary indexing, explain that basic analysis still runs, and offer a manual start for deferred work. Preserve existing behavior for upgraded profiles unless the owner chooses a different default. Explicit Full scan continues through both stages. Check automatic starts, startup recovery, retries and cancellation for unintended restarts.
- Measure Eco with one continuously busy worker. If necessary add interruptible pacing between work chunks for Eco, tuned from the measurements. Set a release gate of lower sustained process CPU in Eco on the same fixture, responsive pause and no added DAW dropouts in the reference session. Report completion time alongside load. Avoid promising a universal power cap.

### Discovery-first milestone

1. Stream directory entries into bounded batches. Publish path, name, size, timestamps and cheap header fields as available. Make search and direct preview usable after the first commit. Handle containers with bounded probes or explicit pending state. Mark missing files only after successful traversal of the covered scope.
2. Persist pending stages and input revisions in an additive catalog structure. Keep sample IDs and manual data stable. Require explicit pending status because the current skip logic accepts metadataOnlyVersion as complete. Handle older readers, interrupted migration, cancellation, crash restart, unavailable drives and changed files during analysis. Validate standalone upgrade and read-only plugin access before enabling by default.
3. Feed new, changed, failed and unfinished IDs to a bounded resumable queue. Prioritize visible folders fairly. Revalidate inputs before commit. Include sidecars, container dependencies, analyzer versions and Sound Design changes. Keep explicit full verification and a bounded rotating audit for changes missed by timestamps. Ordinary scans currently start global Smart verification, while folder Full scan already uses Resume. Preserve that distinction and avoid a global verification pass on each ordinary scan.
4. Defer full SHA-256 until required by consumers. Treat missing hashes as unknown. Invalidate outdated vectors and duplicate memberships immediately on change. Reuse compatible features only with matching content identity, extractor version and analysis parameters. Verify exact content before any destructive duplicate operation. Measure shared decoding before changing the DSP path.
5. Benchmark bounded writer transactions against current per-result upserts, starting with 64 and 256 rows and a time cap. Keep transactions short, preserve FTS and derived data, publish progress only after commit and coalesce UI updates off the message thread. Test contention with plugin readers and simultaneous star edits.

Acceptance: a large import supports search and preview before heavy work finishes. Discovery-only runs perform zero full DSP passes and zero full-file hashes on ordinary audio. An unchanged incremental scan does no repeat DSP on valid results. A single sidecar change invalidates its dependent records. After completion, compare metadata, hashes, duplication groups, tag and star preservation against a clean full scan. Verify cancel and restart at every stage, including a failed transaction. Record benchmark deltas before choosing cache, batching or FFT optimizations.

## Release evidence

Keep regression logs, upgrade screenshots, before/after catalog assertions and timing results with the candidate. Run the full suite, focused audio review and native host checks for affected paths. Rebuild changed installers, update the manual and release notes, and retain all materials locally for owner review.
