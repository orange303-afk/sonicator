#import "../style.typ": *

#heading(level: 1)[Appendix B · Search syntax]

Everything combines with *and*. Prefixes and masks can sit next to plain words in one query.

#data-table(
  header: ("Write", "To find"),
  widths: (1.6fr, 3fr),
  rows: (
    ("`kick`", "Files whose name or path contains the token."),
    ("`kick 808`", "Both tokens, in any order."),
    ("`\"bass drum\"`", "The exact phrase, not the two words separately."),
    ("`\"rimshot\"`", "The exact word; `rim` inside `rimshot` does not match."),
    ("`kick -909`", "Kicks without `909`; a leading `-` excludes a term."),
    ("`kick|snare`", "Either of two plain words; `-kick|snare` excludes both."),
    ("`*.rx2`", "Every file name ending in `.rx2`."),
    ("`kick_*`", "File names that start with `kick_`."),
    ("`ext:wav`", "WAV files."),
    ("`ext:rx2,sf2`", "REX2 or SoundFont 2 files."),
    ("`*.rex/rx2/sf2`", "The compact form of several masks."),
    ("`*.rx2|*.sf2`", "Either mask; alternation."),
    ("`type:kick`", "Effective type Kick, manual or automatic."),
    ("`key:Am`", "Effective key A minor."),
    ("`key:A`", "Any A key, without a mode."),
    ("`note:C4`", "A resolved sampler root note of C4."),
    ("`genre:house`", "Effective genre containing `house`."),
    ("`tag:909`", "A tag whose name contains `909`; `tag:kick,snare` takes either."),
    ("`name:kick`", "The file name only, without the folder path."),
    ("`star:yes`", "Starred files; `star:no` is the complement."),
    ("`bpm:120-130`", "Effective tempo in a range; `bpm:>128` and `bpm:124` work."),
    ("`dur:<2`", "Length in seconds; `500ms` and `1-2` are accepted."),
    ("`size:>10mb`", "File size; a bare number is megabytes."),
    ("`rate:44.1khz`, `ch:2`", "Sample rate and channel count."),
    ("`pad`", "Files named with `pad`, plus files whose type resolves to Pad."),
    ("`C4`", "Files named with C4, plus files whose resolved root is C4."),
  ),
)

#section("Details that save time")

- The field applies after a 250 ms pause; Enter applies immediately; Escape clears or closes history.
- A click in the field places the caret; the clock button reopens the last ten applied searches, and
  the list is shared by every catalog.
- Header sorting sorts the whole filtered result, not the page, and a page keeps the catalog's order.
- *Clear filters* clears tags, stars, Type, Hide empty, Show loops and Show one-shots; it does not
  clear the query.
- A value the application could not resolve does not match `type:`, `key:`, `note:` or `genre:`.
  Ambiguous is not silently turned into a guess.
