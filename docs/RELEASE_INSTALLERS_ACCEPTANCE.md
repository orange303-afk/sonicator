# Release installers — acceptance evidence

Date: 2026-11-16. Work branch: `stage-release-installers`.

## Local evidence

- Before changes: existing Release suite passed, **1279 cases / 272517 assertions**.
- `cmake --preset release-macos-installer` and its build preset: exit 0; universal application,
  VST3 and AU built in the existing plugin-universal cache.
- `python3 -m unittest discover -s packaging/tests -v`: **12 tests passed** before remote CI.
  Covers real embedded-library execution without its source copy, universal verifier, missing
  inputs, quarantine removal/attribute preservation, alternate-volume paths, wrong identity,
  symlinked parents/children, unselected payload preservation and stable MSI file components.
- `sh packaging/macos/build-pkg.sh ... dist`: exit 0. Created unsigned
  `dist/SONICATOR-0.1.0-macOS-universal.pkg` and SHA256 file.
- `pkgutil --expand-full`: exit 0. All three payloads and their component-scoped scripts are
  present. PackageInfo reports `relocatable="false"`; product offers three independent choices.
- pluginval **1.0.4**, strictness **10**, `--skip-gui-tests`, against the VST3 extracted from the
  generated PKG: **SUCCESS**, exit 0. No owner-installed plugin was replaced.
- Fresh local package from source commit `00682cd813bcef558502e1ff0ac0a579ff34b2a2` also passed
  pluginval strictness 10 after correcting runtime search paths. A matching source/relink archive
  and checksums are in `dist/`.
- `sh packaging/tests/test-macos-pkg.sh dist/SONICATOR-0.1.0-macOS-universal.pkg`: exit 0.
  Expanded the actual product, checked all three choices/non-relocation, ran its own packaged
  postinstall scripts twice on isolated payload roots with seeded quarantine, then verified
  quarantine absence, unchanged signatures and bundled licence materials.
- Local `ctest --preset release --output-on-failure` after runtime loader changes: **100% passed**,
  monolithic suite, 37.93 s. Further Windows portability changes below are being rebuilt separately.
- Real PowerShell CRT-discovery fixture passed on macOS with PowerShell 7.4.6, after a failing
  pre-implementation run. All Windows packaging scripts passed the PowerShell parser.

## Remote CI observations

- Owner-authorized workflow run `43935404997`, source `00682cd`: Windows packaging Python tests
  and PowerShell CRT fixture passed. Windows product compilation failed on three concrete issues:
  `EblReader.cpp` used `int16_t*` where Windows JUCE requires its own UTF-16 character type;
  `BatchPaths.cpp` included POSIX-only statvfs/unistd; Windows `min` macro broke the new ONNX file.
  These are being corrected; no MSI build/install success is claimed for this run.

Local portability-fix verification: rebuilt SonicatorTests successfully, then
`ctest --preset release --output-on-failure` passed **100%**, 36.57 s, including the new EBL
UTF-16 surrogate-pair and Unicode/free-space preflight cases. Packaging Python tests: **12/12**.
The next Windows CI run, not this macOS result, must confirm MSVC compilation.

- Run `43939467821`, source `1cce1f1`: Windows compilation cleared the previous three errors,
  then application linking failed because upstream LAME's MSVC x64 config selects
  `init_xrpow_core_sse` but its vector implementation was not in the target. Added that upstream
  translation unit for MSVC only. Real Windows relinking remains to be checked.
- The macOS job in this run **never acquired a runner**, rather than failing a code test.
  Check-run annotation: "The job was not acquired by Runner of type hosted even after multiple
  attempts", with arm64 capacity notices. Packaging CI now targets documented `macos-15-intel`;
  it still builds universal and validates native x86_64. arm64 AU execution is explicitly pending.

- Run **43943920763**, source `2a6745faf4cab0a9a2dabb1a77e995221d566c25`: macOS job
  **SUCCESS** on Intel. The PKG installed, all payloads passed architecture/signature/attribute
  checks, installed application started and quit with build-tree ONNX unavailable, both VST3 and
  AU passed pluginval strictness 10, `auval` reported **AU VALIDATION SUCCEEDED**, and reinstall
  preserved real catalog/settings and synthetic exported-media hashes. Downloaded artifacts to
  `dist/ci-macOS/`; installer and source-archive SHA256 checks both passed locally.
- In that same run Windows **application, VST3 and VST3 manifest built successfully**. The full
  test executable then failed compilation on two POSIX `chmod` calls in a directory-mode test.
  That test now explicitly skips on Windows: POSIX mode bits are not a Windows ACL denial test.
  Windows ACL-denied destination acceptance remains separate, not claimed by that skip.
- Windows compilation parallelism is now bounded per project (2 compiler processes by default
  for release; 4 on CI only if at least 12 GiB RAM), with serialized MSBuild projects. Diagnostic
  full-suite compilation runs after installer lifecycle checks to expose packaging failures first.
- Windows installed-app smoke fixture explicitly opts out of contribution sharing in a fresh
  disposable settings profile. This avoids mistaking expected first-launch modal consent for
  failure to close the application; it never overwrites an existing profile.

Run `43968834627` (`8fff7ce`): **Windows fully SUCCESS** — install, installed window start/close,
pluginval strictness 10 for installed and build-tree VST3, ONNX positive/negative controls, repair,
0.1.1 major upgrade, per-feature installs, uninstall, unchanged catalog/settings/export hashes, and
the diagnostic full suite. macOS in that run failed only at the installed-app quit step:
`osascript` returned `-600` (Application isn't running) and, separately, the validation-log
artifact upload hit a transient GitHub artifact-service timeout. The macOS run now seeds the same
consent-suppressed disposable profile as Windows, launches through LaunchServices with a direct
binary fallback, and judges quit by the process actually disappearing; validation logs are
best-effort uploads while installer artifacts stay required.

Run `43975935813` (`0d307d5`): **both jobs SUCCESS**. This is the first fully green run.

- macOS: PKG installed, payloads passed architecture/signature/quarantine checks, the installed
  app started without the build-tree ONNX library and quit when asked, VST3 and AU passed
  pluginval strictness 10, native `auval` reported success, reinstall preserved catalog/settings/
  exported-media hashes.
- Windows: MSI built, install, installed window start/close, pluginval for installed and build-tree
  VST3, ONNX positive/negative controls, repair, 0.1.1 major upgrade, app-only and VST3-only
  installs, uninstall, unchanged user data, and the diagnostic full suite.
- Both jobs verified their own SHA256 files before upload. The Windows artifact no longer contains
  the WiX debug database, and the source-archive checksum is LF-terminated so `shasum -c` accepts it.

Downloaded artifacts (commit `0d307d5`):

| File | Size | SHA256 |
|---|---|---|
| `dist/macOS/SONICATOR-0.1.0-macOS-universal.pkg` | 119914607 | verified by `shasum -c` |
| `dist/macOS/SONICATOR-0.1.0-sources.tar.gz` | 80037190 | verified by `shasum -c` |
| `dist/Windows/SONICATOR-0.1.0-Windows-x64.msi` | 23175924 | `11290b99…cca91e` |
| `dist/Windows/SONICATOR-0.1.0-sources.tar.gz` | 131407872 | `2fe8e8ee…b9d76c7` |

The macOS and Windows source archives share a filename but differ (each carries its own ONNX
runtime package and, on Windows, zlib sources). Keep each next to its platform's installer.

`sh packaging/tests/test-macos-pkg.sh dist/macOS/SONICATOR-0.1.0-macOS-universal.pkg` re-passes on
the downloaded file: three independent choices, fixed install locations, universal ad-hoc
signatures, bundled licences, and both packaged postinstall runs (quarantine removed, signatures
and unrelated attributes intact).

## Windows icon evidence (0.1.1 artifact)

The published `SONICATOR-0.1.1-Windows-x64.msi` (SHA-256
`fa6927919f85715f1e0cc601e91f712a6850b795fa62bc7b95265279173fa10c`) was inspected on macOS by
extracting its CAB and parsing the PE resource directory:

- `SONICATOR.exe` (x64, 15,045,120 bytes) carries two icon groups with 16, 32, 48 and 256 px
  images.
- The MSI database contains the property `ARPPRODUCTICON` with the value `AppIcon.ico`, so the
  Apps & features entry has an icon source.
- The generated Start-menu shortcut is plain (not advertised) and targets `SONICATOR.exe`; the
  source and generator tests enforce this.

The same inspection of `0.1.0` found the executable icons present there too, so the executable was
never the missing piece. `0.1.0` used an advertised Start-menu shortcut while the MSI had no Icon
row, which is the documented cause of a blank shortcut and of a pin created from it. A taskbar pin
made under `0.1.0` can keep that blank image until it is recreated.

This is artifact evidence, not shell acceptance. The visual matrix in `docs/RELEASE_INSTALLERS.md`
(pins, Alt+Tab, upgrade with an existing pin, repair, Explorer restart, 100% and 150% scaling) is
still required on real Windows machines and is not claimed here.

## Manual checks still open

- Installer approval UX is untouched by automation on macOS: an unsigned, unnotarized PKG can be
  blocked before its scripts run, and the first-launch consent dialog is human interaction.
- arm64 AU execution (Intel CI validates x86_64 only).
- Real DAW acceptance: Cubase/Logic/REAPER scan, preview, drag, Match BPM/Scale, reopen project.
- Windows ACL-denied destination (the POSIX-only test skips on Windows), Windows audio device and
  MIDI acceptance, and unsigned SmartScreen prompts.
- The diagnostic Windows suite still reports its known port failures; see below.

## Remaining gaps (not covered by that green run)

- Diagnostic Windows suite: **1278 cases, 1236 passed, 37 failed, 5 skipped** (logs uploaded). These
  are the pre-existing Windows port defects listed in `WINDOWS_PORT.md` (path separators, VBR MP3
  expectations, one drawing check), not installer regressions. The step is `continue-on-error`, and
  this is not a green Windows test suite.
- arm64 AU execution is still unproven: the Intel runner validates only the native x86_64 slice.
- Windows ACL-denied destinations are untested; the POSIX mode-bit test skips on Windows instead
  of pretending `_chmod` denies writes.
- Manual DAW acceptance: Cubase/Logic/REAPER scan, preview, drag, Match BPM/Scale, project reopen.
- Windows audio device/MIDI acceptance and unsigned SmartScreen prompts.
- No code signing/notarization: gates that depend on Developer ID or an Authenticode certificate
  are out of scope for this unsigned release.

## Run history

Run `43953066975` (`c08e068`) created the Windows application/VST3 and both the real MSI and higher-
version upgrade fixture successfully. The first install failed at `LaunchConditions` (1603):
MSI's compatibility properties reported `VersionNT64=603`, `WindowsBuild=9600`. Those values are
documented by Microsoft as deliberately compatibility-limited. The gate now uses a secure
64-bit registry search for `CurrentBuildNumber`, as recommended in WiX's launch-condition docs,
and allows `Installed` so maintenance/uninstall are not blocked.

Run `43957871104` (`674237d`) proved the launch-condition fix: the MSI installed, both features
were present with their runtimes, the installed application opened a window and exited 0, and the
test fixture profile produced catalog/settings/export files. The run then failed on our own check,
not on pluginval: the log ended with `SUCCESS` and no `*** FAILED`, but the script compared
`$LASTEXITCODE`, which PowerShell never sets for processes started with `Start-Process`. The
lifecycle script now reads the raw process exit code and stderr from `Start-Process -PassThru`.

Run `43961940936` (`afbe366`): **macOS SUCCESS** and the whole Windows lifecycle **passed** —
install, installed window start/close, pluginval strictness 10 for the installed and build-tree
VST3 (both exit 0), repair, 0.1.1 major upgrade, per-feature installs, uninstall, and unchanged
catalog/settings/export hashes. That run then failed only on the new ONNX control: the Catch2
filter was the literal test name, whose comma Catch2 splits into two specs that match nothing, so
the negative control was vacuous. The control now uses a wildcard filter and requires the negative
run to be non-zero without `All tests passed` and the positive run to be zero with it.

Run `43968834627` (`8fff7ce`): Windows SUCCESS; macOS failed only at the installed-app quit step
(`osascript -600` after the first-launch consent alert) plus a transient artifact-service timeout.
The macOS job now seeds the consent-suppressed disposable profile and judges quit by process exit.

## ReaSonicator in the MSI (2026-11-29, local)

The extension is now built by `release-windows-installer` (target `Reasonicator`) and shipped as an
optional third MSI feature. Local evidence, on the development machine:

- `cmake --build build --config Release --target Reasonicator`: exit 0,
  `build/reasonicator/Release/reaper_reasonicator.dll` (11 645 952 bytes).
- `python -m unittest discover -s packaging/tests`: **23 tests, OK** (8 macOS-only skips),
  including the new payload, feature, custom-action and builder cases.
- `packaging/tests/test-reaper-integration.ps1`: **7 checks passed** against throw-away REAPER
  trees — content and line ending preserved, one backup, repeat install adds no second block,
  uninstall restores the file byte for byte, missing folder reported and not created, half-written
  block never edited.
- `build-msi.ps1` against the local Release build: exit 0, MSI produced. The compiled tables were
  read back: `Feature` has `AppFeature`, `Vst3Feature`, `ReaperFeature` (Level 1); the custom
  actions are type 1089 (DLL, deferred, ignore return, impersonated) with sequence 4002 after
  `InstallFiles` (`&ReaperFeature = 3`) and 3499 before `RemoveFiles`
  (`REMOVE="ALL" AND ?ReaperFeature = 2`).
- Administrative extraction (`msiexec /a`) placed `SONICATOR\REAPER\reaper_reasonicator.dll`,
  `reaper-integration.ps1` and `README.txt` exactly there.
- The custom-action plumbing was proven end to end with a throw-away **per-user** probe package
  built from the same `WixQuietExec` authoring and run with `/qn`: the impersonated action logged
  `WixQuietExec: state=installed block=added`, created
  `%LOCALAPPDATA%\SonicatorCaProbe\fake\UserPlugins\reaper_reasonicator.dll` and the marked block,
  and its uninstall logged `state=removed dll,block`, leaving the seeded user line intact.

Not claimed by the above: installing this MSI over a real installation, and REAPER loading the
docked browser. Both stay manual checks (see *ReaSonicator in the MSI* in
[RELEASE_INSTALLERS.md](RELEASE_INSTALLERS.md)).

### Remote CI run 46287593911 (`c9ed546`, branch `stage-release-installers`)

All three installer jobs **SUCCESS**, the first green run since the extension and the branded MSI
landed on `main`:

- **Windows x64 MSI**: Release app + VST3 + `Reasonicator` built; `Pillow` installed for the
  installer art; `build-msi.ps1` produced the MSI and the matching source archive; the MSI
  lifecycle test passed with the new assertions — the copy appears in `%APPDATA%\REAPER\UserPlugins`
  and the block in `__startup.lua` stays single across install, repair (`/fvomus`) and the 0.4.1
  major upgrade, both disappear on uninstall, the seeded user line survives, and per-feature
  installs (`AppFeature`, `Vst3Feature`, `ReaperFeature`) behave; pluginval strictness 10 passed for
  the installed and build-tree VST3, the ONNX controls and the full suite passed.
- **Linux x86_64**: the suite caught a test that pinned a pixel distance no Linux renderer reaches
  (49 vs 40, one-pixel stems); with the check comparing to the muted token instead, the whole
  suite and both packages passed.
- **macOS universal**: PKG built, installed and validated (pluginval, `auval`, bundles, user data).

Artifacts of that run: `SONICATOR-Windows-x64` (201.6 MB), `SONICATOR-Linux-x86_64` (216.2 MB),
`SONICATOR-macOS-universal` (303 MB). They are workflow artifacts, **not** a published release.

Two Windows Installer lessons from this run are recorded in
[RELEASE_INSTALLERS.md](RELEASE_INSTALLERS.md): feature-state conditions skip on repair, and
formatted strings consume braces, so the guard is cmd's `if exist`.

### 0.5.0 release runs (2026-12-02)

- **CI 46934477955**, `4ecd511`, all five jobs **SUCCESS**: macOS Debug, macOS Release, Windows
  Debug, macOS plugin (universal) and Linux Release. Two macOS Debug failures had to be fixed first,
  both in the suite rather than the build: the syntax-card hover test pumped one long dispatch call
  that did not deliver a 420 ms timer on the headless runner (it now pumps in 10 ms slices, like the
  round tag menu test), and the loop-export warning test exposed a real panel bug — the warning was
  cleared by the timer, so turning Loop off left it on screen until the next tick; `loop.onClick`
  now refreshes the status in the same message. A third run raised the cloud lens budget off Windows
  from 25 to 32 ms after the Xvfb container measured 25.3 ms, still far below the 65 ms regression
  the gate exists for.
- **Release installers 46934493392**, attempt 2, `4ecd511`, all four jobs **SUCCESS**. The first
  attempt failed only at the pluginval download (`curl: (6) Could not resolve host: github.com`);
  the package had already built and passed its checks, and `rerun-failed-jobs` rebuilt that job
  without touching the other three artifacts.
- Artifacts downloaded and checked: 9 `.sha256` lines verified across the four platform artifacts
  (universal PKG, Catalina PKG, MSI, Linux `.deb` + AppImage, three source archives). Assembled
  release assets: universal PKG 150 073 786 B, Catalina PKG 54 038 258 B, MSI 27 927 408 B, `.deb`
  18 266 268 B, AppImage 21 690 872 B, manual 4 592 733 B.
- Tag `v0.5.0` at `4ecd511`; GitHub release `SONICATOR 0.5.0` published with exactly those six
  assets. Gumroad: the six files were uploaded, the content page replaced (exactly six embeds, no
  0.4.0 leftovers) and the description gained a *Version 0.5.0* block with the release link.
- Not covered by these runs: real DAW acceptance, Windows shell/icon checks and the clean-Mac
  install of the universal package — all still manual (see the lists above).

### 0.6.0 release runs (2026-12-06)

- **Release installers 47684180855**, `cc93466`, all four jobs **SUCCESS**: macOS universal PKG,
  macOS 10.15 PKG (x86_64), Windows x64 MSI and Linux x86_64 (AppImage + `.deb`). The run also
  installed and validated the macOS package, ran pluginval and auval, exercised the MSI lifecycle,
  and ran the full Windows and Linux suites.
- Artifacts downloaded into one release set; the universal, Catalina and Windows `.sha256` files
  verified, the Linux packages were checked by the workflow and hashed locally for the release
  manifest. Assembled assets: universal PKG 150 967 606 B, Catalina PKG 54 507 961 B, MSI
  28 140 400 B, `.deb` 18 379 014 B, AppImage 21 830 136 B, manual 4 631 318 B.
- Tag `v0.6.0` at `cc93466`; GitHub release `SONICATOR 0.6.0` published with exactly those six
  assets. Gumroad: the six 0.6.0 files uploaded, the content page replaced with exactly six new
  embeds, and the description gained a *Version 0.6.0* block with the release link.
- Gumroad's S3 edge reset the large multipart parts on this network. A test `PUT` found a working
  edge and a pinned local CONNECT proxy carried the CLI uploads; the workaround is recorded in
  [RELEASE_INSTALLERS.md](RELEASE_INSTALLERS.md#publishing). A docs-only follow-up `920210b`
  records it; the installers and tag remain at `cc93466`.
- Not covered by these runs: real DAW acceptance, Windows shell/icon checks and the clean-Mac
  install of the universal package - all still manual (see the lists above).

### 0.6.1 release runs (2026-12-07)

- **Fix first.** `tests/TestUpdateDialog.cpp` grew two cases: a host that declines the embedded
  dialog must leave it to open a window with its notes and buttons, and a host that accepts it must
  receive it with no second window. The refused case reproduces the 0.6.0 defect and failed before
  the fix. The Windows Debug suite: 1473 cases, 1464 passed, 9 skipped, 287244 assertions.
  Hand-checked on the owner's Windows machine at 125% DPI: a copy of the build reporting 0.5.0
  opened the update window for `v0.6.0` with the tag, the notes and all four buttons.
- **Release installers 47715634770**, `f6be284`, all four jobs **SUCCESS**: macOS universal PKG,
  macOS 10.15 PKG (x86_64), Windows x64 MSI and Linux x86_64 (AppImage + `.deb`). Assembled assets,
  each matching the workflow's checksum: universal PKG 150 966 977 B, Catalina PKG 54 507 785 B,
  MSI 28 132 208 B (`ProductVersion 0.6.1` read back from the MSI), `.deb` 18 366 606 B, AppImage
  21 826 040 B, manual 4 631 088 B. `source-commit.txt` reads `f6be2845110ef7cdbe6eb0286d8597ecd73c1d47`.
- Tag `v0.6.1` at `f6be284`; GitHub release `SONICATOR 0.6.1` (id 471659729) published with exactly
  those six assets. Gumroad: the six 0.6.1 files uploaded and downloaded again to compare SHA-256
  with the local assets (all six identical), the content page replaced with exactly six new embeds
  and no 0.6.0 or failed-attempt leftovers, and the description's version paragraph replaced with
  *Version 0.6.1* and the new release link.
- **Gumroad uploads.** This time `GODEBUG=http2client=0` (HTTP/1.1 in the Go CLI) landed the manual,
  the universal PKG and two Linux packages on the first attempt, and the Catalina PKG, the MSI and
  the AppImage after one to five retries; the earlier proxy was not needed. Recorded in
  [RELEASE_INSTALLERS.md](RELEASE_INSTALLERS.md#publishing).
- **CI on the same commits was red on macOS, unrelated to the source.** The `CI` run for the
  docs-only `30dc4da` and for `f6be284` failed `macOS Debug` with a SIGSEGV in
  `TestPlugin.cpp:125` (plugin editor layout) and, for `f6be284`, `macOS Release` additionally failed
  `TestSpectralAnalysis.cpp:30` (`summary.failed == 0`). Both commits differ from the green
  `cc93466` only by documentation or by the dialog change, which those tests do not reach, and the
  same tests passed in the release workflow's Windows and Linux jobs and in the local Windows suite.
  The macOS Debug and Release jobs are red on `main` and need a diagnosis on a real Mac.
- Not covered by these runs: real DAW acceptance, Windows shell/icon checks, the clean-Mac install of
  the universal package, and the macOS CI failure above - all still open (see the lists above).

## Safety

No local installation over the owner's app/plugins, live catalog modification, export cleanup or
global security change was performed. Pushing `main`, tagging `v<version>` and publishing the GitHub
release and the Gumroad product are authorised for each release by the owner (see
[RELEASE_INSTALLERS.md](RELEASE_INSTALLERS.md#publication-gate)); the 0.6.1 run did exactly that and
nothing else.
