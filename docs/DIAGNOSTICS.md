# Diagnostics, logs and the Report button

Manual reports open a prefilled GitHub issue for the user to review and submit.
Optional automatic reporting is independent of manual submissions and training consent.
It runs on a standalone background thread on the next launch. See `docs/PRIVACY.md`
and `services/contribute-worker/README.md`. Pre-upgrade markers without a version stay local.

## What is written locally

| File | Location | Contents |
|---|---|---|
| Log | macOS `~/Library/Logs/Sonicator/sonicator.log`, Windows `%APPDATA%\Sonicator\logs\sonicator.log` | One line per event with a timestamp. Rotated at 2 MB into `sonicator.1.log`, so the folder holds at most two files. |
| Crash marker | `crash.txt` next to the log | Signal or exception code and version. macOS records an instruction offset when available. Other platforms include the time and backtrace. |

The log starts and stops with the application (`app/Main.cpp`): `diagnostics::install()` before any
window is created, `uninstall()` during shutdown. The background logger is a `juce::Logger` subclass
that appends under a mutex, so lines from the indexer, the smart worker and the message thread never
interleave.

The macOS standalone resolves the marker path and executable base at startup. The signal handler
uses a fixed buffer and POSIX file operations, then restores the default disposition and raises the
original signal for the system crash reporter. It avoids Foundation, heap allocation, stack unwinding
and the logger in the signal context. The detailed thread stacks belong to the macOS crash report.
Other platforms use the JUCE crash handler.

## Recovering after an interrupted session

The standalone writes a small session marker before opening its window and clears it after normal
shutdown. If it is killed or otherwise exits without shutdown, the next launch keeps the tail
of the previous log before writing new startup messages. The dialog offers an editable copy of
that log and a button to open a prefilled GitHub issue. Dismissing it makes no network request.

The marker establishes that shutdown was incomplete. A hung app, termination by the operating
system, and power loss can all leave it behind. This recovery prompt runs independently of the
optional crash summary uploader. The DAW plug-ins do not create session markers.

## The Report section in Settings

Three buttons open `github.com/orange303-afk/sonicator/issues/new` with the matching issue template
already selected:

| Button | Template | Prompt filled in the body |
|---|---|---|
| Report a bug... | `bug_report.md` | what happened, what you expected, steps |
| Request a feature... | `feature_request.md` | what you would like to do, why it matters |
| Format support... | `format_support.md` | format and extension, what produces it, the sample file |

Every report body starts with the environment (version, operating system, architecture and the catalog
placeholder), then the tail of the log (60 lines, at most 6 000 characters) and, when a crash marker is
present, the previous session's crash marker. The body is capped at 7 000 characters so the URL stays
usable; when the cap is hit, the report says where the full log file is.

Templates are markdown, not issue forms, for one reason: only markdown templates accept a prefilled
`body` parameter in the URL. GitHub issue forms ignore it.

## Privacy

Before a report is built, paths are rewritten:

- the catalog file path becomes `<catalog>`;
- the home directory becomes `~`;
- the account name becomes `<user>`.

File names inside the catalog therefore stay in the log tail. That is deliberate: a report without the
file name that failed is usually useless. The user sees the whole body in the browser and can edit or
delete any line before submitting. Automatic reports exclude the log entirely.

## Training-data contribution

The separate training-data upload is described in
`docs/PRIVACY.md`. It exists only when the user answered the consent question, the toggle in
Settings → Library is on, and an installation id exists. It runs on a background thread about once
a day, sends at most one batch per cycle to the Worker in `services/contribute-worker/`, and writes
nothing from the payload to the log: only a record count and an HTTP status. A failure is silent
and retried in the next cycle.

The Worker has no secret of its own; the bucket is reached through an R2 binding. The user can
preview the exact JSON and delete everything that was sent from the same Settings section.

## Tests

`tests/TestDiagnostics.cpp` (`[diagnostics]`) covers log rotation, line and character caps, path
redaction, the crash marker lifecycle, the per-kind report body and the URL, including that neither the
home directory nor the catalog path appears in it. `[ui][settings]` asserts that all three report
buttons exist and that the panel renders in both themes.

## Not implemented in this stage

- The VST3/AU plugin does not install its own logger yet: opening Settings inside a plugin shows the
  report buttons and the environment, but the log tail is usually empty there.
- Reading macOS `~/Library/Logs/DiagnosticReports`: the app's own marker is enough and needs no system
  permission.
- Log rotation by date, and any log level configuration.
