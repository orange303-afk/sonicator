# Find similar

`Find similar...` in a sample's context menu searches the whole local catalog for files that sound
like the one you clicked, and shows them **in the main library table**, closest first. It is the
first part of "search by audio example" (GitHub #8): the example is a file you already have.

## What the user sees

- The command sits in the sample context menu in both List and Cloud, and in the Cloud right-click
  menu. With a multi-selection the reference is the row that opened the menu.
- **A reference from outside the library**: drop one audio file onto the window, or use
  `LIBRARY -> Find similar to file...`. The file is described with the same extractor and need not
  be catalogued; if it is catalogued under the same path, its own row is left out of the results.
  Formats this build cannot decode are refused with a reason instead of starting an empty search.
- **The scope is the whole catalog**: folders, the search field, Type and tag filters do not narrow
  the candidate pool. A result set is a mode over the existing table, so Preview, drag, tag and
  batch actions work on the results exactly as they do on the library.
- **Results**: every sound that is close, ordered by acoustic closeness — not the first fifty. Only
  sounds within a small shoulder of the best match and under an absolute cap are listed. The
  storage ceiling of 2,000 ids exists because the catalog query passes them as SQL parameters; the
  caption always shows the real count, and on this catalog the median query returns one sound and
  the 99th percentile about 130.
  A nearest neighbour always exists in a 300k-file library; a genuinely similar sound often does
  not. The list therefore ends at the shoulder instead of filling itself with pads, vocals and
  effects, and when nothing is close it stays empty and says `No close matches` (or
  `No close matches yet` while the background pass is still describing the catalog). Byte-identical
  copies share one place, and the query itself is never listed. No percentage is shown: the score
  is a distance, not a probability that two sounds are similar.
- A chip in the filter bar, `Similar: <file>` with a close icon, names the reference and leaves the
  mode; `LIBRARY -> Show all samples` does the same when a narrow window has no room for chips. A header
  click inside the results keeps the same files and reorders them by that column; a new text
  search, folder, filter reset or the Cloud tab leaves the result set.
- **First results** come from the part of the catalog that already has a cached description. The
  caption then says `N sounds similar to <file> | analyzed K of M` while the rest of the catalog is
  described in the background, and the list grows with the same selection kept. A superseded search
  stops at the next file; an interrupted pass keeps every vector it already wrote.
- **What gets described first**: the folder the query file lives in, then files whose confirmed
  program structure matches the query's (`loop` for a loop, `one-shot` for a one-shot), then the
  rest of the catalog. The order only decides what is described sooner — the scope is still the
  whole library — so a drum-loop query meets drum loops within seconds instead of whatever happened
  to be first in catalog order. On a cold cache the first list can be small for a few seconds; the
  caption always says how much of the catalog has been described.

## How the comparison works

The description is `FeatureExtractorV2`'s 84 values, already used by the training pipeline. The
distance is a weighted mean of squared z-scores over the catalog:

- attack, decay, crest, the five band shares and the per-band envelopes weigh most;
- MFCC and spectral shape carry the timbre;
- absolute loudness (`rms`) and duration weigh nothing, so a 1 s and a 4 s kick can still match;
- stereo width and correlation only break ties;
- a dimension the catalog does not vary in (a fully mono library) is skipped instead of being
  divided by a near-zero spread.

When either side of a pair puts less than 15% of its energy inside the 40..8000 Hz analysis band,
the spectral half of the vector describes a noise floor; for that pair its weight drops to a
quarter and the full-band block decides.

The weights and the shoulder were measured on 24,904 labeled vectors from the live catalog (Types
and tags contributed by the owner, not used by the metric). For drum-loop queries the top ten were
98% drum loops, and with the shoulder the list kept about ten results at 99%, with no pads, vocals
or effects; a rhythm boost on top changed that by less than a point, so the weights stay as they
are. The remaining gap is *figure* similarity — "same groove" beyond "same kind of sound" — which
these descriptors only partly capture.

## Describing the whole library

A search describes what it needs on demand: the reference's folder, then files of the same
confirmed shape, then the rest of the catalog, in the background. That keeps a first answer fast,
but on a library of hundreds of thousands of files a single search only meets the part it reached;
in one measured catalog 5.5% of the 325,560 searchable files had a description, and a 909 kick had
three described neighbours among 1,125 candidates.

`LIBRARY -> Describe library for similar search...` runs a separate pass over every searchable
file once, in small batches on one worker. It names the number of files it will read, says that it
can take hours, reports `processed/total` with an estimated time left in the status line, can be
stopped from the menu or with Cancel, and resumes exactly where it stopped because its work list is
whatever still lacks a current vector. Stopping it, closing the app or a crash keeps every vector
already written. A scan or smart analysis takes precedence through the usual
"wait / pause / cancel" dialog instead of two decoders running over the same disk.

## Storage and invalidation

`core/search/SimilaritySearch` owns the index and the worker; `SampleRepository` owns the cache in
the additive `sample_vectors` table (no catalog version bump; see `docs/ARCHITECTURE.md`).

- A cached vector is valid only while its extractor version and the row's file hash match, so a
  changed file is measured again and a stale vector is never compared.
- Only catalog rows a list may show are described and ranked: ignored, missing, container-member
  and unsupported rows are skipped, as is the hidden half of a stereo pair.
- The description window is 10 s, the same as the v2 backfill; a longer file is compared by its
  beginning.
- Nothing leaves the machine, no audio copy is written, and the DAW plug-in does not offer the
  command: it is a standalone action, like scanning and smart analysis.

## Measured limits of this version

The comparison is acoustic, not semantic. It is expected to do well on synthesised material and
on sounds whose spectral shape and envelope are distinctive (a kick with a click, a snare, a
hi-hat, a riser). Grouping a dog bark with other dog barks, or a chainsaw with other engines,
needs a pretrained audio-embedding model on top of these features; the service keeps that as a
second signal to add, and this document must be updated with the blind-listening results when it
is installed. Until then the ranking is a lead, not a verdict, and the acceptance target in
`docs/SIMILAR_SEARCH_ACCEPTANCE.md` records what has actually been measured.
