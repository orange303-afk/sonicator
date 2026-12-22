# File deletion, duplicate cleanup and overwrite disposal

Three related operations change files on disk. They share one rule: nothing is deleted through a
symbolic link, and nothing is deleted permanently unless the person chose that explicitly.

## Delete from disk

Use **Move to trash** in the file menu or press Backspace in the file list to remove the selection.
Delete also works on Windows and Linux. Ctrl+Z on Windows and Linux or Command+Z on macOS restores the latest batch to its
original locations, with its catalog rows and tags.

**Delete completely** (Shift+Backspace on macOS, Shift+Delete on Windows and Linux) bypasses the Trash and cannot be undone. The warning
appears before deletion unless you choose **Don't show again** and confirm. To bring it back,
enable **Warn before permanently deleting files** in Settings → General → Editing. Both menu
items display their current shortcuts.

- Embedded entries, symbolic links, exports and files with unsaved edits are protected.
- Opening the menu freezes the eligible paths, volume and file identifiers, size and timestamps.
  Both actions skip replacements and check the file again after moving it to staging.
- Permanent deletion requires a stable file identifier. If another application prevents
  verification, close the file in that application and retry.
- A scan, analysis or batch job blocks deletion and restoration. A dialog tells the user to wait
  for the job to finish or cancel it.
- Pending files stay on their original volume in staging folders alongside their sources. The
  scanner skips those folders. The journal alongside the catalog allows Undo after interruption.
  If a new file occupies the original path, Undo leaves both files intact.
- Exiting Sonicator moves pending files from the active catalog to the system Trash / Recycle Bin and removes
  their catalog records. A failed recycle leaves the staged file and its Undo entry in place.
  A journal from an older version or an interruption before the post-move check can lack a
  verified revision. Such entries remain available for manual Undo and are never recycled
  automatically. Ordinary Delete and Backspace never fall back to permanent deletion.

Implementation lives in `ui/MainComponentJobs.cpp` and `core/files/FileDisposal.cpp`.

## Folder removal

The Folders and Favorites menus offer **Move to trash** and **Delete completely** for directories.
Both confirm the full path and apply to the entire directory, including uncatalogued files. Restore
a trashed folder from the system Trash and add it to Sonicator again. Permanent removal bypasses
the Trash. The file-list shortcuts apply to selected files.

Sonicator refuses linked folders, trees containing links or mounted volumes, folders containing
pending Undo data, and directories that contain the current catalog, settings or protected exports.
These checks compare volume and object identifiers along resolved paths. Two inspections must
agree on the directory contents. An unreadable subtree stops removal. Permanent removal works
from the inspected list and stops if a directory still contains new files. Earlier items may
already have been removed. System Trash takes the whole folder after a final check, so changes
made concurrently during the operating system call cannot be ruled out.
The catalog is updated after the folder leaves its original location.

## Duplicate review and cleanup

`Find duplicates...` in the library menu, the row menu and the folder context menu opens the
review window. A folder scope only lists copies inside that folder, so a cross-folder decision is
never made on the person's behalf. Groups come from the existing byte-identical index: same file
size and full SHA-256. Names, tags and audio descriptors are never evidence of duplication.

- The window shows every group, every member's full path and size, and one kept original per
  group, which can be changed before starting.
- Clicking a copy auditions it through the main preview (an accent stripe marks the sounding
  copy); a second click stops it. Auditioning asks about unsaved waveform edits first, and closing
  the window restores whatever the preview showed before. Missing copies are not auditioned.
- Copies that are already symbolic links, missing, or inside a group without a usable original are
  marked and cannot be selected. The kept original is never selected for cleanup.
- Every copy is compared byte for byte with the kept original again immediately before the action.
  A file that changed, moved or disappeared is skipped.
- The result reports the size of permanently deleted copies and of the old bytes removed after a
  verified link as `Freed ...`; bytes moved to Trash are reported separately, because the disk
  space returns only when the Trash is emptied.
- The catalog rows are removed and the affected duplicate groups rebuilt on a background thread;
  the window shows `Updating the catalog...` and then the summary, so a large group cannot freeze
  the UI. A `samples.container_path` index keeps the row removal from scanning the table per path.
- Actions:
  - `Move to Trash` - recoverable.
  - `Delete permanently` - confirmed explicitly for the whole selection.
  - `Replace with links` - the old path becomes a symbolic link to the kept original.

### Link replacement

The copy is renamed beside its path (`.<name>.sonicator-cleanup-<uuid>`), the link is created at
the original path, and only after the link is verified to resolve to the kept original are the old
bytes removed. A failure at any step restores the real file. A small journal in
`~/Library/Sonicator/duplicate-cleanup.json` records the staging path before anything moves; the
next run of the window (or the next cleanup) restores half-finished replacements.

Limits that the confirmation states: moving or deleting the kept original later breaks every link
to it, and some software does not follow symbolic links. On Windows, creating a symbolic link needs
Developer Mode or the create-symbolic-link privilege; when it is refused the copy is restored and
the failure is reported, without elevation prompts and without falling back to hard links.

Implementation: `core/files/DuplicateCleanup.*`, `ui/library/DuplicateCleanupDialog.*`.

## Hiding symbolic links

The library toolbar has `Ignore symlinks` next to `Hide empty` (also a checkable item in the
LIBRARY menu, where it stays reachable on narrow windows). It hides rows whose path is a symbolic
link, including copies replaced by links in duplicate cleanup. `samples.is_link` is written when a
file is analysed and by the cleanup itself; a catalog written before that column existed gets one
background pass over its paths the first time the option is enabled, with progress in the status
line. The column is additive: it raised no schema version of its own, so a 0.2.x build that knows
`samples.is_link` opens the same catalog and a build that predates it simply ignores the column. (The
current schema is 21; that number comes from `samples.created`, not from this column.)

## Replaced originals: Trash or permanent

Settings -> General -> EDITING, next to `Always overwrite original files`, has a `Replaced
originals` choice:

- `Move to Trash` (default).
- `Delete permanently`.

It applies only to an overwrite of an original file: Save in the editor and Normalize with
`Overwrite originals`. The old file is renamed aside first, the new file is published, and only
then is the old one moved to Trash or deleted. A failed publication restores the old file. If
disposal fails, the save is still reported as successful and the retained copy's path is shown.

Even with `Always overwrite original files` on, a permanent disposal still shows one explicit
warning before the file is replaced; the overwrite shortcut never hides an irreversible delete.
The overwrite setting controls replacement of originals. The file list and duplicate cleanup
have their own deletion commands. New and existing profiles default to Trash for replacements.

Implementation: `core/edit/AudioEditWriter.cpp` (`publishReplacement`), `NormalizeService.cpp`,
`ui/settings/SettingsPanel.cpp`, `core/settings/AppSettings.h`.

## Tests

`tests/TestFileSafety.cpp` covers the policy round-trip, permanent disposal, link refusal, a
Normalize replacement without staging files, verified duplicate removal, link replacement, journal
recovery, and shrinking duplicate groups. Destructive tests use disposable fixtures only, never
the owner's library or exported audio.
