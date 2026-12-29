#import "../style.typ": *

#chapter(2, "Installing and first launch",
  lead: [Choose a package for your operating system, then open SONICATOR and index your first folder.],
  inthis: (
    [What the macOS and Windows installers contain],
    [Getting past Gatekeeper and SmartScreen without disabling them],
    [Where the catalog, settings, logs and exports live],
    [The first folder and the first scan],
  ),
)[

#section("What is in the package")

The release page contains five packages and this manual. Each package is built from the source
at the release tag. The GitHub Actions installer run also records the source commit and checksums.

#data-table(
  header: ("Artifact", "Platform", "Contents"),
  widths: (2.2fr, 1fr, 2.2fr),
  rows: (
    ("`SONICATOR-0.11.0-macOS-universal.pkg`", "macOS 11 or newer", "Application, browser VST3/AU, optional Play VST3/AU and ReaSonicator"),
    ("`SONICATOR-0.11.0-macOS-x86_64-10.15.pkg`", "macOS 10.15, Intel only", "Application, browser VST3/AU, optional Play VST3/AU and ReaSonicator, without ONNX Runtime"),
    ("`SONICATOR-0.11.0-Windows-x64.msi`", "Windows 10 or newer, 64-bit", "Application, browser VST3, optional Play VST3 and ReaSonicator"),
    ("`SONICATOR-0.11.0-Linux-amd64.deb`", "Ubuntu 22.04+, Debian 12+", "Application only; in development"),
    ("`SONICATOR-0.11.0-Linux-x86_64.AppImage`", "Other 64-bit Linux", "Application only; in development"),
  ),
)

The Catalina package leaves out ONNX Runtime, whose bundled dylib needs macOS 13.3. The application
and plug-ins work normally; the optional neural classifier falls back to the built-in acoustic rules
on that machine.

To check a download, compare its checksum with the matching `.sha256` file in the installer
workflow artifacts:

```sh
shasum -a 256 SONICATOR-0.11.0-macOS-universal.pkg     # macOS 11+
shasum -a 256 SONICATOR-0.11.0-macOS-x86_64-10.15.pkg  # macOS 10.15, Intel
certutil -hashfile SONICATOR-0.11.0-Windows-x64.msi SHA256   # Windows
```

The packages are unsigned. The macOS packages are also not notarised. macOS and Windows may show
the warnings described below.

#section("macOS: the package and Gatekeeper")

Open the `.pkg` and follow Installer. The package lets you choose the application, the VST3 and the
AU separately. Enable *SONICATOR Play (VST3)* or *SONICATOR Play (Audio Unit)* in Customize to
install the sampler. The default application and browser plug-in locations are:

- `/Applications/SONICATOR.app`
- `/Library/Audio/Plug-Ins/VST3/SONICATOR.vst3`
- `/Library/Audio/Plug-Ins/Components/SONICATOR.component`

Because the package is unsigned, macOS may refuse to open it before its scripts run. After the first
attempt, open *System Settings → Privacy & Security* and look for an *Open Anyway* button for
SONICATOR; the exact wording depends on the macOS version. If the system offers no such button, use
the Installer's own authorisation dialog rather than disabling Gatekeeper globally.

#warning[
  Do not run `spctl --master-disable` or add a blanket exception. The package is ad-hoc signed, not
  Developer ID signed, and the safe path is the per-app approval above.
]

The package removes the quarantine flag from the components it installed. It does not touch other
users' files, other plug-ins or global security settings.

Quit SONICATOR and any DAW before upgrading. Open the application once after installation: it
creates or migrates the shared catalog. The plug-in deliberately never migrates the catalog, so a
DAW that opens first will show an explanation instead. Restart the host (or rescan plug-ins) after
installing. Older per-user copies of the plug-in are not deleted; if a host lists two versions,
remove the one you no longer use.

#section("Windows: the MSI and SmartScreen")

Run the `.msi`. The installer is per-machine and lets you select the application, the browser VST3
and ReaSonicator. Enable *SONICATOR Play (VST3)* in the feature tree to install the sampler. The
default application and browser plug-in locations are:

- `C:\Program Files\SONICATOR\`
- `C:\Program Files\Common Files\VST3\SONICATOR.vst3`

Windows may show *Windows protected your PC* because the installer has no Authenticode signature.
Choose *More info → Run anyway*; the installer then proceeds normally. Do not disable SmartScreen
for the whole system.

The MSI supports repair, reinstall of the same version, major upgrade and uninstall. It refuses a
downgrade. The application carries its own ONNX runtime and Visual C++ runtime next to the
executable; it does not install a system-wide redistributable.

#section("Linux: Debian package or AppImage")

On Ubuntu 22.04 or Debian 12 and newer, install the Debian package with
`sudo apt install ./SONICATOR-0.11.0-Linux-amd64.deb`. On other compatible x86_64 distributions,
mark the AppImage executable and run it from your file manager or terminal. The Linux packages
contain the standalone browser and are offered as a preview. The catalog, settings and exports
default to `~/.config/Sonicator/`.

#section("Where SONICATOR keeps its files")

The application writes to JUCE's per-user application-data directory:

#data-table(
  header: ("Item", "macOS", "Windows"),
  widths: (1fr, 2.1fr, 2.1fr),
  rows: (
    ("Catalog", "`~/Library/Sonicator/sonicator.sqlite`", "`%APPDATA%\\Sonicator\\sonicator.sqlite`"),
    ("Settings", "`~/Library/Sonicator/settings.json`", "`%APPDATA%\\Sonicator\\settings.json`"),
    ("Log", "`~/Library/Logs/Sonicator/sonicator.log`", "`%APPDATA%\\Sonicator\\logs\\sonicator.log`"),
    ("Exports", "`~/Library/Sonicator/exports/`", "`%APPDATA%\\Sonicator\\exports\\`"),
    ("Backups", "`~/Library/Sonicator/backups/`", "`%APPDATA%\\Sonicator\\backups\\`"),
  ),
)

The catalog is a live SQLite database with `-wal` and `-shm` sidecars. Do not delete or copy those
files by hand while the application is running; use *Backup database* in Settings (chapter 23),
which takes a consistent copy through SQLite's own API.

#section("First launch and the first folder")

The first window is empty: no catalog rows, one *All samples* node and a *Library* root. Click
*LIBRARY → Add folder…* and choose a folder. One import registers that folder as a root and walks everything
below it recursively.

Indexing runs in the background. The toolbar shows the current file and a counter; *Pause*,
*Resume* and *Cancel* control the job. Cancel keeps every file that finished; a partial file is never
stored. On a first import of a large drive this can take a while — the application reads each file's
header, hashes its bytes and measures it.

#tip[
  Add one root per logical library rather than one per album. A root is a unit for *Rescan*, *Rescan and analyze new files* and *Tag folder*; a hundred tiny roots make those actions tedious.
]

When the scan finishes, the table fills and the status line reads how many samples are loaded. You
now have an installed application, a catalog in the default location and one indexed root. Chapter 3
walks the window; chapter 4 covers the other scan modes and what to do when a folder moves.

]
