#import "../style.typ": *

#chapter(6, "Search",
  lead: [One field searches the whole catalog: names and paths first, then formats, types, keys, notes and genres when you ask for them with a prefix.],
  inthis: (
    [What a plain word matches],
    [Masks and format filters],
    [Type, key, note and genre filters],
    [Quotes, exact words and exclusions],
    [Tags, stars and numbers],
    [Combinations, history and timing],
    [Find similar sounds],
  ),
)[

Typing filters after a 250 ms pause. Enter applies the query immediately; Escape clears it, or
closes an open history menu. A click in the field places the caret so the next keystroke is text; the
clock button at the right of the field opens the last ten applied searches, shared by every catalog,
and choosing one applies it. Settings → *Open search history on click* makes a plain click open the
history instead. The history is stored in `settings.json`, so it survives a restart and is the same
whichever catalog is open.

#tip[
  Rest the pointer on the magnifier at the left of the field and the reference of search terms
  appears under it; F1 with the field focused opens it from the keyboard. Typing, moving off the
  magnifier or leaving the field takes it away.
]


#section("Plain words")

A bare word matches the file name and the full path. Several words are combined with *and*: every
token must appear. Matching folds case for Latin, Greek and Cyrillic; scripts without case (CJK)
match literally.

Because the full path is included, searching for a pack or a folder name works without any prefix.
A word that happens to be a known instrument type also checks smart metadata: `pad` finds files typed
as Pad even when the name does not contain the word. The same applies to a note: `C4` finds files
whose resolved sampler root is C4.

#plate("/docs/manual/assets/search.png", [Figure 6.1 — `type:kick key:Am` narrowed a 313-row catalog to one file. The count line reads *1 matching | 1 on page 1*.])

#section("Masks and formats")

A mask matches the *complete* file name. `*.rx2` finds every REX2 file; `kick_*` finds names that
start with `kick_`. Masks are not substring searches: `kick_*` does not match `my_kick_01.wav`.

Format filters are shorter and combine with commas:

#data-table(
  header: ("Example", "Matches"),
  widths: (1.4fr, 3fr),
  rows: (
    ("`ext:wav`", "Files whose container is WAV."),
    ("`ext:rx2,sf2`", "REX2 or SoundFont files."),
    ("`*.rex/rx2/sf2`", "The compact form of the same idea: three masks in one token."),
    ("`*.rx2|*.sf2`", "Alternation: either mask. Spaces around the bar are allowed."),
  ),
)

#section("Type, key, note and genre")

These prefixes ask smart metadata, not the file name:

#data-table(
  header: ("Example", "Matches"),
  widths: (1.4fr, 3fr),
  rows: (
    ("`type:kick`", "Effective type Kick. A manual Type wins; an automatic resolved type counts too."),
    ("`key:Am`", "Effective key A minor. `key:A` matches any A key regardless of mode."),
    ("`note:C4`", "A resolved sampler root note of C4, not the defaults many banks write."),
    ("`genre:house`", "The effective genre contains `house`. A manual genre wins over an automatic one."),
    ("`category:footsteps`", "A UCS category, subcategory or CatID, such as `FEETHmn`. Part of the Sound Design module."),
    ("`type:pad genre:ambient`", "Both conditions at once."),
  ),
)

An ambiguous or conflicting value can still match these prefixes; the match uses the effective value
and its state. It is not silently turned into a different value.

#section("Quotes, exact words and exclusions")

Quotes make the search exact. `"rimshot"` matches that word, not `rim` inside `rimshot`; `"deep
house"` matches the phrase as a whole. Use quotes when a short token would otherwise match too much.

A minus sign in front of a term excludes it. `kick -909` finds every kick whose name or path does
not contain `909`, and `-ext:wav` leaves every non-WAV file:

#data-table(
  header: ("Write", "To find"),
  widths: (1.4fr, 3fr),
  rows: (
    ("`kick -909`", "Kicks without `909` in the name or path."),
    ("`-\"bass drum\"`", "Everything except the exact phrase."),
    ("`-type:kick -tag:loop`", "Neither a kick nor a file tagged Loop."),
    ("`kick|snare`", "Either word: plain words joined by a bar are alternatives."),
    ("`-kick|snare`", "Files that are neither a kick nor a snare."),
  ),
)

A bar makes an alternative only between plain words. Inside a prefix the value stays literal, and the
mask form of alternation is written `*.rx2|*.sf2`.

#section("Tags, stars and numbers")

Tags, favourites and measured values have their own prefixes:

#data-table(
  header: ("Write", "To find"),
  widths: (1.6fr, 3fr),
  rows: (
    ("`tag:909`", "Files carrying a tag whose name contains `909`. `tag:kick,snare` takes either."),
    ("`name:kick`", "The file name only; `kick` alone also reads the folder path."),
    ("`star:yes`, `star:no`", "Starred files, or unstarred ones."),
    ("`bpm:120-130`", "Effective tempo in a range. `bpm:>128`, `bpm:<=90` and `bpm:124` work too."),
    ("`dur:<2`", "Length in seconds. `dur:500ms` and `dur:1-2` are ranges of the same column."),
    ("`size:>10mb`", "File size; a bare number is megabytes, and `kb` or `gb` are accepted."),
    ("`rate:44.1khz`, `ch:2`", "Sample rate and channel count."),
  ),
)

A tempo range reads the effective BPM, so a hand-correction counts. A file without a resolved value
never matches a numeric term; excluding one (`-bpm:>128`) keeps the unresolved files.

#section("Combining, sorting and clearing")

Everything combines with *and*; there is no separate expression language. Format, type, key, tag and
numeric tokens can sit next to words in one query. Header clicks sort the whole filtered result, not
just the visible page.

*Clear filters* clears the tag, star and empty-file filters; it does not clear the search text. The ×
inside the field clears the query. Escape clears the query when the field has focus, otherwise it
stops the preview and clears a waveform selection.

#tip[
  Save a long query by applying it once: it enters the ten-item history. The history is per catalog
  location because it lives in the settings file, not in the database.
]

#section("Find similar sounds")

*Find similar...* in a sample's context menu searches the whole catalog for files that sound like the
one you clicked and shows them in this same table, closest first. With a multi-selection the reference
is the row that opened the menu. The result set is a mode over the table: Preview, drag, tags, stars
and batch actions work on it as usual, and a header click reorders the same files. A chip in the
filter bar reads `Similar: <file>`; its close icon leaves the mode, and so does *LIBRARY → Show all
samples*.

The reference can also come from outside the catalog: drop one audio file onto the window, or use
*LIBRARY → Find similar to file...*. The file is described with the same extractor and need not be
catalogued; a format this build cannot decode is refused with a reason instead of starting an empty
search.

The scope is the whole catalog: the search field, the folder scope, Type, tag and star filters do not
narrow the candidate pool. Only sounds that are actually close are listed, so the list ends at a
small shoulder of the best match instead of filling itself with unrelated tracks, and `No close
matches` is a real answer rather than a failure. A reference that is itself catalogued is never
listed, and byte-identical copies share one place. No percentage is shown: the score is a distance,
not a probability.

Descriptions are built in the background, starting with the query's folder and files of the same
confirmed shape (loops for a loop, one-shots for a one-shot), then the rest of the catalog; the
caption reads `analyzed K of M` while that runs and the list grows with the selection kept. On a
large library one search only meets the part it reached, so *LIBRARY → Describe library for similar
search...* describes every searchable file once. That pass can take hours, reports
`processed/total` with a time estimate, can be stopped from the menu or with Cancel, and resumes
exactly where it stopped.

The comparison is acoustic, not semantic: it finds variations of a timbre, not a classroom of
concepts. A dog bark will not find another dog bark under a different name unless the sounds measure
alike.

]