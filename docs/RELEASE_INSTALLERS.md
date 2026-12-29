# Release installers (unsigned)

SONICATOR currently ships without Developer ID/notarization or Windows Authenticode.
An installer build is not the same as a verified public release. Actual checks and
remaining limits are in [RELEASE_INSTALLERS_ACCEPTANCE.md](RELEASE_INSTALLERS_ACCEPTANCE.md).

## Deliverables

- `SONICATOR-0.8.2-macOS-universal.pkg`: independently selectable application, browser VST3/AU,
  SONICATOR Play VST3/AU and ReaSonicator for REAPER. Play is off by default. This package is
  arm64 + x86_64 for macOS 11 or newer. The ReaSonicator component copies the
  extension into the logged-in user's `~/Library/Application Support/REAPER/UserPlugins` and adds one
  marked block to their `Scripts/__startup.lua` when automatic opening is selected.
- `SONICATOR-0.8.2-macOS-x86_64-10.15.pkg`: the same components for the Intel Macs that
  cannot install the universal package; x86_64 only, macOS 10.15 or newer, no ONNX Runtime.
- `SONICATOR-0.8.2-Windows-x64.msi`: independently selectable application, browser VST3,
  SONICATOR Play VST3 and ReaSonicator for REAPER on Windows 10 or newer, 64-bit. Play is off by
  default and can be selected in the UI or with `ADDLOCAL=PlayFeature` for a Play-only installation.
  The extension ships unpacked under `SONICATOR\REAPER`, and the installer copies it
  into the installing user's own `%APPDATA%\REAPER\UserPlugins` and adds one marked block to
  `Scripts\__startup.lua` when automatic opening is selected. See `docs/REASONICATOR.md`.
- `SONICATOR-0.8.2-Linux-amd64.deb` and `SONICATOR-0.8.2-Linux-x86_64.AppImage`: standalone browser
  for Linux x86_64.
- `sonicator-manual.pdf`: the user manual.

**A GitHub release publishes the installers and the manual, and nothing else.** Users download
exactly one file for their system; checksums, per-build source archives and `source-commit.txt` stay
in the workflow artifacts, and the AGPL source obligation is met by the public repository at the
release tag, named in the release notes with the exact commit.

Platform source archives, when someone needs one, contain their own platform's ONNX runtime package
(and Windows zlib sources where fetched): the same filename with platform-specific content, so keep
each next to the build it came from.

## macOS

```bash
cmake --preset release-macos-installer
cmake --build --preset release-macos-installer
sh packaging/macos/build-pkg.sh "$HOME/Library/Caches/sonicator-build/plugin-universal" "$PWD/dist"
python3 packaging/make-source-bundle.py "$HOME/Library/Caches/sonicator-build/plugin-universal" "$PWD/dist"
```

Commit the matching sources before creating the source archive: the archive is taken from
`git archive HEAD`, so uncommitted working-tree edits are never shipped as “matching source” and
a Windows CRLF-normalized checkout cannot block packaging. Builders refuse to overwrite an
existing artifact, and macOS staging stops if less than 8 GiB is available. Build/staging are kept
outside iCloud; final installers go in ignored `dist/`. Python 3.8+ is needed by source-archive
creation (developer tooling only). Product operation needs no Python.

Locations:

- `/Applications/SONICATOR.app`
- `/Library/Audio/Plug-Ins/VST3/SONICATOR.vst3`
- `/Library/Audio/Plug-Ins/Components/SONICATOR.component`

The app and plugins of a build with ONNX enabled embed the runtime under `Contents/Frameworks`,
with relative load commands. A build without it carries no nested dylib at all. That runtime is
built for 13.3, so a universal package that embeds it cannot run below 13.3 whatever minimum it
declares; the x86_64-10.15 package omits it and is what older systems install.
The package stages clean copies, includes licence texts, signs nested code before the bundle,
and checks both architectures, non-system dependency paths, bundle signatures and version.
These are **ad-hoc** signatures, not Apple Developer ID signatures.

Each selected component's postinstall removes only `com.apple.quarantine` from its own bundle.
It uses Installer's target volume, checks the bundle ID and rejects symlinked paths/contents.
It does not scan other users, clear unrelated attributes, re-sign installed code or change
global Gatekeeper policy. A missing selected payload or failed fixup fails visibly.

The unsigned PKG itself may be blocked before its scripts can execute. After attempting to open
it, the user may need **System Settings → Privacy & Security → Open Anyway**, if offered by that
macOS version/policy. Do not promise right-click Open or automatic approval on every Mac.

Quit the app and DAWs before upgrading. Open the app first to create/migrate the shared library;
the plugin deliberately never migrates it. Restart/rescan hosts after installation. Old per-user
copies of the plugin are not deleted; if a host sees duplicate versions, the owner must choose
which old installation to remove.

### ReaSonicator in the PKG

The universal package carries a fourth selectable component, **ReaSonicator for REAPER**. Its payload
is not a bundle: `reaper_reasonicator.dylib` and `packaging/macos/reaper-integration.sh` land under
`/Library/Application Support/SONICATOR/REAPER/`, ad-hoc signed like the rest of the unsigned release.
A system package may not write into a user's home, so the component's `postinstall` runs that script
for the console user: the dylib is copied into `~/Library/Application Support/REAPER/UserPlugins`, one
marked block is appended to `Scripts/__startup.lua`, and both are handed back to that user with one
`.bak` beside the file they changed. `--uninstall` removes the copy and exactly the block.

`build-pkg.sh` fails when the dylib is missing or lacks a required slice, so a package never ships
without the component. The macOS CI job builds the `Reasonicator` target, installs the package, and
runs install, a second idempotent install and uninstall against a throwaway REAPER root, because the
runner has no REAPER of its own.

### Old Intel Macs (macOS 10.15)

`SONICATOR-<version>-macOS-x86_64-10.15.pkg` is an additional package for the same version. It
does not replace or rebuild the universal one.

```bash
cmake -S . -B build-legacy -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_OSX_ARCHITECTURES=x86_64 -DCMAKE_OSX_DEPLOYMENT_TARGET=10.15 -DBUILD_TESTING=OFF \
  -DSONICATOR_ENABLE_ONNX=OFF -DSONICATOR_BUILD_PLUGIN=ON -DSONICATOR_BUILD_REASONICATOR=ON
cmake --build build-legacy --target Sonicator SonicatorPlugin_VST3 SonicatorPlugin_AU Reasonicator
sh packaging/macos/build-pkg.sh build-legacy dist legacy-x86_64
sh packaging/tests/test-macos-pkg.sh "dist/SONICATOR-<version>-macOS-x86_64-10.15.pkg" legacy-x86_64
python3 packaging/make-source-bundle.py build-legacy dist -x86_64-10.15
```

`build-pkg.sh` requires the extension for this variant too, so the legacy package also carries
ReaSonicator — as an x86_64 `.dylib` built against 10.15. The deployment target has to be passed
explicitly here: `CMakeLists.txt` promotes the cache value to 11.0 on Apple, and only a value given
on the command line keeps the Intel floor that the package is gated on.

`CMAKE_OSX_DEPLOYMENT_TARGET` is set before `project()` for every build: after it CMake ignores
the value and the binaries inherit the SDK's own minimum (15.0 on a current runner). The x86_64
slice then reports 10.15, while the arm64 slice is promoted to 11.0 by the toolchain, so the
universal package covers both.

ONNX Runtime is left out because its macOS dylib requires 13.3 and the application never loads a
model; the neural classifier falls back to the acoustic rules, exactly as it behaves in every
current build. The test suite keeps the classifier on: `-DSONICATOR_ENABLE_ONNX=OFF` together
with `BUILD_TESTING=ON` stops the configure with an explicit message.

The package is gated on `lipo` (x86_64 only, no arm64 slice), `minos` ≤ 10.15 for the app, VST3
and AU, relocatable dependencies and an ad-hoc signature. Booting it on a real 10.15 system is not
reproducible on Apple Silicon and stays a manual check by the owner or the reporting user.

## Windows

From Developer PowerShell with Visual Studio 2022 C++ x64 tools, CMake, Python and .NET 8
(Python also needs Pillow: `python -m pip install Pillow`; `build-msi.ps1` converts the branding
PNGs into the WiX dialog and banner bitmaps):

```powershell
cmake --preset release-windows-installer
cmake --build --preset release-windows-installer
./packaging/windows/build-msi.ps1 -BuildDir build -OutputDir dist
python packaging/make-source-bundle.py build dist
```

The packager uses WiX **5.0.2** and its matching UI extension. The MSI is per-machine and supports
feature selection, repair, same-version reinstall, major upgrade, downgrade refusal and uninstall.
The welcome dialog uses a 164-pixel vertical plate built from `resources/branding/installer-big.png`;
the top banner uses `resources/branding/installer-square.png` at its right edge. Both BMPs are
generated at build time by `packaging/windows/make-installer-art.py` because WiX fixes their sizes
(493×312 and 493×58) and the dialog text overlays the surface.
The application goes under Program Files/SONICATOR; VST3 under Common Files/VST3/SONICATOR.vst3.
ONNX and redistributable MSVC CRT DLLs are shipped app-locally in both loading directories.
There is no global VC-redist installation custom action. Unsigned Windows installers/binaries
may prompt SmartScreen; no trust/reputation bypass is attempted.

The Start-menu shortcut is deliberately not advertised: an advertised shortcut takes its icon from
an MSI `Icon` row, and Windows shows a blank shortcut when that row is missing. A plain shortcut
uses the icon embedded in `SONICATOR.exe`, and a taskbar pin keeps that executable path across major
upgrades. The MSI still embeds the same `icon.ico` (generated by juceaide from the branding PNG) for
the Apps & features entry. The window also sets its icon on the peer at startup, so the title bar
and taskbar do not depend on Explorer's icon cache. `test-install.ps1` checks the shortcut target
and the executable icon.

### ReaSonicator in the MSI

`release-windows-installer` configures with `-DSONICATOR_BUILD_REASONICATOR=ON` and builds the
`Reasonicator` target, so the release package always carries the extension; the packaging script
fails the run if that DLL is missing. `build-msi.ps1` passes `ReaperPayload=1`, which compiles the
third feature and everything that connects it into `Sonicator.wxs`. A package built without the
extension therefore has no checkbox that installs nothing.

The feature ships three files under `Program Files\SONICATOR\REAPER\`: the DLL, the integration
script and a README. The connection itself is a **deferred, impersonated** custom action that runs
`reaper-integration.ps1` through the util extension's `WixQuietExec`: a per-machine MSI executes
its actions as SYSTEM, and SYSTEM's `%APPDATA%` is not the user's. The script copies the DLL into
`%APPDATA%\REAPER\UserPlugins` and appends the marked `__startup.lua` block only when that REAPER
folder exists, keeps `__startup.lua.bak` from the first change, and never rewrites the user's own
lines. Uninstalling runs the same script with `-Action Uninstall`, which removes the copy and
exactly the block, and only on a full uninstall (`REMOVE="ALL"`) so a deselected feature never
deletes a file the user placed there by hand.

`Return="ignore"` is deliberate: an unreachable REAPER folder must leave a working installation and
a README that explains the manual copy, not a failed installation. A silent install from another
account and a portable REAPER both take that path, and the exit dialog names `REAPER\README.txt`.

Two traps are recorded here because both cost a release run. Feature states are not used as
conditions: a repair reports the feature action as *Reinstall*, so `&ReaperFeature = 3` silently
skipped the connection, and the removal's after-state never matched. The actions run on
`NOT REMOVE` and `REMOVE="ALL"`, and they guard on the script's existence instead — a package
installed without the feature has no script on disk and does nothing. The guard is cmd's
`if exist`, not PowerShell's `if (...) { }`: Windows Installer formatted strings consume braces, so
the block reached PowerShell as `if (...) & '...'` and the action failed with `0x80070001`.

`packaging/tests/test-reaper-integration.ps1` runs the script against throw-away REAPER trees
(marker idempotency, backup, LF/CRLF, a half-written block, a missing folder) and is a CI step.
`test-install.ps1` seeds a disposable `%APPDATA%\REAPER` before installing, then checks that the
copy and one block appear, survive repair and a major upgrade without duplicating, disappear on
uninstall, and leave the seeded user line intact.

Manual check on a real machine, because a runner cannot prove the host: after installing with the
feature selected and REAPER closed, REAPER on next start shows the browser tab in the docker and
`Extensions -> ReaSonicator`; uninstalling SONICATOR removes the DLL from `UserPlugins` and the
block from `__startup.lua`, and leaves the rest of that file byte-identical. Record REAPER version,
32/64-bit, and whether the REAPER folder pre-existed.

### Icon acceptance on Windows

The icon comes from one chain, and every link is checked in CI:
`resources/branding/icon-window-256.png` -> juceaide -> `SONICATOR.exe` resources -> the plain
Start-menu shortcut -> `WM_SETICON` on the window; the same generated `.ico` is the MSI
`ARPPRODUCTICON` for Apps & features. `packaging/tests/test_release.py` checks the package
declares exactly one icon and a plain (not advertised) shortcut pointing at the executable, and
`test-install.ps1` checks the installed executable carries an icon of at least 32 px and that the
running window answers `WM_GETICON` with both a large and a small icon.

Manual shell checks remain, because a runner cannot pin a taskbar item reliably and Windows keeps
its own icon cache. On Windows 10 and 11, at 100% and 150% scaling, record the build number,
installer version and SHA-256 first:

- Explorer shows the icon at small, medium and large sizes, and so do the Start-menu entry and
  Windows search.
- A desktop shortcut created by hand shows the icon.
- The running window shows it in the title bar, taskbar button and Alt+Tab.
- Pin from the Start menu and from the running application; the pinned icon is correct while the
  app is closed and after relaunch.
- Upgrade from the previous release with an existing shortcut and pin still shows the icon.
- Repair/reinstall keeps it.
- Restart Explorer and sign out/in to separate a persistent configuration error from a stale icon
  cache. A cache refresh is never applied automatically to a user's machine.

If a pinned item is still blank while the executable, shortcut and window checks pass, investigate
application identity and grouping (AppUserModelID) rather than adding one blindly; record the
`Get-StartApps` AppID printed by the installer test.
Other presets retain their original compiler-parallelism behavior.

Never run `packaging/windows/test-install.ps1` on a working user's installation. It is guarded
for a disposable GitHub runner, where it exercises installed app window creation, pluginval,
repair, a higher-version upgrade fixture, feature selections and uninstall, while checking
catalog/settings/export hashes. The temporary 0.1.2 MSI is a **test fixture**, not a release.
The disposable startup profile explicitly opts out of contribution sharing, avoiding the
first-launch consent modal during the shutdown test. It refuses to overwrite an existing
profile; interacting with the first-launch dialog is separate manual acceptance.

## Linux

```bash
cmake --preset ci-linux
cmake --build --preset ci-linux
xvfb-run --auto-servernum ctest --preset ci-linux
sh packaging/linux/build-packages.sh build dist
python3 packaging/make-source-bundle.py build dist
```

Deliverables: `SONICATOR-<version>-Linux-x86_64.AppImage` and
`SONICATOR-<version>-Linux-amd64.deb`, published alone like the other platforms. The script also
writes `SONICATOR-<version>-Linux.sha256` and CI keeps it with the build artifacts.

This release publishes these next to the macOS and Windows assets with an explicit in-development
warning in the release notes: the package contents, the suite and the headless start are verified,
the desktop behaviour is not. Keep that wording until `docs/LINUX_ACCEPTANCE.md` is filled in.

**The container is the release baseline.** An AppImage carries no glibc, so the glibc of the machine
that builds it becomes the floor for every user. Release artifacts are therefore built inside
`ubuntu:22.04` (glibc 2.35), which covers Ubuntu 22.04+, Debian 12+, Mint 21+ and Fedora 36+.
`build-packages.sh` reads every `GLIBC_` symbol version from the shipped binaries and refuses to
produce a package above 2.35, so a build on a newer distribution fails loudly instead of shipping.

Layout of both artifacts: `usr/bin/SONICATOR`, `usr/lib/sonicator/libonnxruntime.so` (resolved
through `$ORIGIN/../lib/sonicator`), `usr/share/applications/sonicator.desktop`, hicolor icons at
16–512 px and licences under `usr/share/doc/sonicator/Licenses`. The AppImage adds an `AppRun` that
exports the runtime directory. The `.deb` declares `libc6 (>= 2.35)`, `libasound2`, the X11 libraries JUCE links (`libx11-6`,
`libxext6`, `libxrandr2`, `libxinerama1`, `libxcursor1`, `libxrender1`, `libxi6`), `libfreetype6`,
`libfontconfig1`, `libgl1` and `libjack-jackd2-0 | pipewire-jack`, so either JACK implementation
satisfies it. The release job reads the produced package back and fails when a JUCE library is
missing from that list.

Install with `sudo apt install ./SONICATOR-<version>-Linux-amd64.deb`, or run the AppImage from any
directory after `chmod +x`. Without FUSE the AppImage starts with `--appimage-extract-and-run`.

There is no signature, no distribution repository and no `libjack` bundled: the release notes say so.
Upgrading is a new `.deb` install or a replaced AppImage; nothing touches the library, settings or
exported audio. A VST3 plug-in for Linux is not part of this release.

## Validation and CI

```bash
python3 -m unittest discover -s packaging/tests -v
```

`.github/workflows/release-installers.yml` builds both platforms and uploads workflow artifacts;
it does not create tags or GitHub Releases. It is manually dispatchable, and also runs on the
installer development branch. Required checks fail the job, rather than uploading an installer
as successfully validated. Logs upload even when validation fails.

The macOS runner installs the PKG into its disposable system, hides the build-tree ONNX library,
opens the installed application, validates plugins with pluginval 1.0.4 strictness 10, validates
the native AU slice with auval, and reinstalls while checking user-data hashes. It currently uses
`macos-15-intel`: arm64 runner allocation repeatedly failed due to GitHub capacity constraints.
The binary is still universal, but arm64 AU execution remains an explicit open gate. If moved
back to arm64, the workflow also checks x86_64 through Rosetta. Both pluginval GUI tests and
manual DAW/audio acceptance remain separate.

The Windows job runs the full suite as a required check (the `continue-on-error` flag was removed
after the 0.3.0 Release run passed). The suite passes on Windows since
2026-11-24 (1320 cases, 9 platform skips: symbolic links without Developer Mode, Windows ACLs instead
of POSIX mode bits, and a directory timestamp Windows refuses to backdate). `docs/WINDOWS_PORT.md`
records what the port changed in the product itself.
No installer writes/removes the catalog, preferences, user sample libraries, or
`~/Library/Sonicator/exports/` (including drag and Match audio referenced by DAW projects).

## Publication gate

Before publication: review logs/hashes and matching source commit, complete clean-machine/DAW
acceptance, settle outstanding Windows suite failures, and confirm the release notes name the source
tag and commit. Publish installers only: an asset list a user has to interpret loses downloads.
The owner authorised publishing each release to GitHub and Gumroad without a separate confirmation;
do both in the same pass. Developer ID/notarization and Windows signing can be added later without
changing plugin identities or installer UpgradeCode.

## Publishing

**Website and interactive manual are required for every stable release.** Before
tagging, update the homepage feature text, Typst chapters, version and PDF with
the app. Set `RELEASE_TAG=v<version>` in the environment. From the release tree run
`npm --prefix site ci` and `npm --prefix site run check`. Fix any build, version,
link, layout or browser failure before publishing.

Once GitHub Latest has all six files, publish the checked site to
[sonicator.app](https://sonicator.app/) in the same pass as Gumroad. Follow the
[website checklist](../site/README.md#release-checklist) for Cloudflare deployment
and rollback. Run `npm --prefix site run verify:live` and check the
`release-site.yml` workflow. Both must pass before reporting the release complete.
Keep the deployment ID in the release log. Website files stay off the GitHub
and Gumroad download lists.

**GitHub.** Tag the release commit with `v<version>` and create the release from
`docs/release-notes/<version>.md` (title `SONICATOR <version>`). Six assets, nothing else:
`SONICATOR-<version>-macOS-universal.pkg`, `SONICATOR-<version>-macOS-x86_64-10.15.pkg`,
`SONICATOR-<version>-Windows-x64.msi`, `SONICATOR-<version>-Linux-amd64.deb`,
`SONICATOR-<version>-Linux-x86_64.AppImage`, `sonicator-manual.pdf`. Checksums, per-platform source
archives and `source-commit.txt` stay in the workflow artifacts. The Windows machine keeps a
user-only token at `%USERPROFILE%\.config\sonicator\github-token`; `git-askpass.cmd` next to it lets
`git` and the REST API work without a prompt (never copy the token into the repository).

```powershell
$env:GIT_ASKPASS = "$env:USERPROFILE\.config\sonicator\git-askpass.cmd"
git push https://x-access-token@github.com/orange303-afk/sonicator.git main
git fetch https://x-access-token@github.com/orange303-afk/sonicator.git main:refs/remotes/origin/main
```

The URL goes in the command line positionally: the Windows checkout's `origin` is the SSH
remote, and `git -c remote.origin.url=... fetch origin` still resolves the SSH URL and fails
with `Permission denied (publickey)`. The second line above is how a push made this way updates
`origin/main`, so the next `git status` does not report the branch as ahead.

Dispatch `.github/workflows/release-installers.yml` on the release commit
(`workflow_dispatch`), wait for green, download the four workflow artifacts
(`SONICATOR-macOS-universal`, `SONICATOR-macOS-x86_64-10.15`, `SONICATOR-Windows-x64`,
`SONICATOR-Linux-x86_64`), verify every SHA-256 file and assemble the six release assets.

**Gumroad.** Publishing the GitHub release triggers `release-gumroad.yml` using the repository
secret `GUMROAD_ACCESS_TOKEN`. Publish after all six assets are attached, then check the workflow
result. If needed, dispatch the workflow manually for the same tag. It checks which version is
already on Gumroad before uploading.

The manual fallback uses the store product `Sonicator - Intelligent Sample Explorer`
(`QuzwhvY61TR63Hgia8YyZg==`, content page `xNwfoHa_KK4PEPoYxP6juQ==`) on
`https://ilyaorange.gumroad.com/l/sonicator`. The `gumroad` CLI lives on the Mac
(`/opt/homebrew/bin/gumroad`, logged in with its stored config); reach the Mac over SSH with
`~/.ssh/sonicator_mac` as `ilyaorange@192.168.2.123`, after copying the six release files there:

```sh
gumroad products update <product-id> --file <each of the six> --file-name <same names> --json
gumroad products content get <product-id> --page <page-id> > page.json
# keep only the six new fileEmbed blocks, drop the previous version's embeds
gumroad products content set <product-id> page-fixed.json --page <page-id> --yes
gumroad products update <product-id> --description "$(cat gumroad-block-<version>.html)"
```

The description is one `Version <version>` block plus the release link; update the block, not the
whole page. The product content holds exactly one version's six files: replace, never accumulate.

Two things the 0.5.0 run learned. `--file` **adds** a `fileEmbed` to the page rather than replacing
one, so fetch the product's file list before the upload, diff it afterwards, and rebuild the page
from the six new ids — `sonicator-manual.pdf` repeats across versions, so matching by name picks an
old entry. And in Windows PowerShell `Get-Content -Raw` returns a string wrapped with provider note
properties (`PSPath`, `ReadCount`…), which `ConvertTo-Json` serialises as an object: read the release
notes with `[System.IO.File]::ReadAllText` before building the release payload, or GitHub answers
`422 … is not a string` with a 460 KB body. A `rerun-failed-jobs` call on the installer run rebuilds
only the failed job and keeps the other three artifacts, which is the cheap fix for a runner that
loses DNS at the pluginval download.

A third trap cost the 0.6.0 run. Gumroad's S3 edge has several addresses, and on the owner's
network some of them reset a multipart part while another serves it; the CLI retries and aborts,
but a 100 MB part never gets through. A single test `PUT` of the first part to each resolved address
(`curl --resolve gumroad.s3.amazonaws.com:443:<ip> ...`) identifies a working edge. A local CONNECT
proxy pinned to that address, used through `HTTPS_PROXY`, lets the CLI finish every upload; the
proxy only chooses the edge and does not change the file. `gumroad files upload` uses the same path
and can test an address without touching the product page. The 0.6.0 run needed this for the
universal PKG and the smaller installers; the manual and `.deb` happened to land on a working edge
first.

The 0.6.1 run found the cause: the CLI is a Go program that uploads over HTTP/2, and the reset hits
the multiplexed stream, not the address. `curl` sending plain HTTP/1.1 to the very same URL from the
same Mac returned `200` on every resolved address and every part, while the CLI failed on all of
them. `GODEBUG=http2client=0` keeps the CLI on HTTP/1.1 and most uploads then land first time; a
part that still resets is one aborted connection, and a fresh attempt opens another, so retry each
file a few times before reaching for the proxy. A failed attempt leaves no attachment behind — the
product's file list grew by exactly the six files the successful runs added.
