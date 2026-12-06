# Smart collections

A collection is a named library query in the sidebar: the search text and the narrowing filters,
saved under a name and applied with one click. It is dynamic, not a frozen list of files. A file
that matches after the next index, scan or metadata pass appears in it without being added by hand.

## What is saved

The collection stores the parts of `LibraryFilter` that describe a query:

- the search text (including `tag:`, `type:`, `bpm:`, `category:` and the rest of the syntax);
- included and excluded tags, and the "any tag" mode;
- Starred, Hide empty and Ignore symlinks;
- Show loops and Show one-shots;
- the Type filter and the UCS Category filter;
- the BPM range and the key (tonic and mode);
- the sort column and direction.

The folder, the byte-identical group (`Find duplicates`) and a similarity result are **not**
saved. They describe one moment in one view, not a query that stays meaningful as the catalog
grows. Applying a collection therefore covers the whole catalog and clears the folder selection;
the Show ignored and Hide duplicates view preferences stay as the person left them.

The JSON is written and read by `core/database/CollectionFilter.{h,cpp}`. Malformed JSON, wrong
types and out-of-range values are ignored, and an unknown sort name falls back to Name, so a
hand-edited or damaged row cannot break the library query.

## Storage

One additive table, created by the application in `SampleRepository::createTables()`:

```sql
CREATE TABLE smart_collections (
  id INTEGER PRIMARY KEY AUTOINCREMENT,
  name TEXT NOT NULL COLLATE NOCASE UNIQUE,
  filters TEXT NOT NULL DEFAULT '{}',
  created_at INTEGER NOT NULL DEFAULT 0,
  updated_at INTEGER NOT NULL DEFAULT 0);
```

The catalog schema version is **not raised**: the shared `samples` SELECT list is unchanged, an
older build ignores a table it never reads, and the application and an older plug-in keep opening
the same catalog. The application creates the table. A plug-in that opens a catalog written before
this table existed reports no collections and hides the section (`hasSavedCollections()`); open the
application once to create it. Only the application migrates the shared catalog.

Names are unique case-insensitively. Saving or renaming to an existing name is refused instead of
creating a second row a person cannot tell apart.

## Interface

- **Sidebar** — `COLLECTIONS` sits above Favorites, with a `Save` chip. The list shows up to four
  rows and scrolls beyond that. A click applies the collection; the right-click menu renames or
  deletes it.
- **LIBRARY menu** — `Save current as collection...` is the same action when the sidebar is not in
  sight. It is disabled while the Similar view is showing, because that view has no saved query.
- **Applying** — sets the search field, the tag/Type/Category chips and the structure switches to
  the saved state, then reloads the whole catalog. The folder tree selection is cleared because the
  collection is library-wide.

## Related: Structure in the row menu

The same row menu now offers `Structure ▸ Loop / One-shot / Reset structure override`. It writes a
manual `Structure` override, which is also what decides whether an automatic BPM is applicable:
a one-shot shows `n/a` until the override is reset, and setting a one-shot back to Loop makes the
stored automatic BPM visible again. The override is independent of Type and survives reanalysis.

## Tests

`tests/TestSmartCollections.cpp` covers the filter round-trip, malformed and out-of-range JSON,
create/rename/delete with the case-insensitive unique name, the applied query on the catalog, and
the Structure override changing whether a BPM is shown.
