# Find similar — acceptance

Separates what the automated checks prove from what has been listened to. Do not promote a row
below to "passed" without the evidence named in it.

## Automated

`tests/TestSimilaritySearch.cpp` covers:

| Check | What it proves |
| --- | --- |
| ranking order | the closest sound comes first; a stereo-only change ranks above a timbre change |
| closeness shoulder | only sounds within the shoulder of the best match are listed; an unrelated tail is dropped |
| all close sounds | sixty close sounds are all listed, not the first fifty; a 1,200-id result set opens through the catalog query |
| empty result | a catalog whose nearest file is unrelated returns no rows instead of the least unrelated one |
| fill order | the query's folder comes first, then the same confirmed structure, then the rest; a described row is skipped |
| outside reference | a file that is not catalogued is described and ranked; a catalogued copy under the same path is left out; a missing file is refused |
| whole-library pass | every searchable file is described; a second pass has nothing to do; a file added later is the only work of the next pass |
| dropped file in the window | the same result set appears in the main table for a reference from outside the catalog |
| query and copies | the reference is never listed; byte-identical copies take one place |
| empty and flat catalogs | an empty index ranks nothing; a dimension without variation is skipped, never divided by zero |
| vector cache | round-trip of all 84 values, idempotent describe, a changed file hash or extractor version makes the row missing again, the paged missing list moves past failed ids |
| catalog scope | ignored, missing and disc-container rows are neither described nor ranked |
| table view | the query returns exactly the result set in similarity order, an empty set shows no rows, a header click reorders the same rows |
| end to end | `SimilarityService` describes three real WAV files, publishes both neighbours and excludes the query |

Run: `SonicatorTests "[search][similar]"`. Last run 2026-12-01 on Windows, Debug build: 11 cases,
74 assertions, all passing — including a real `MainComponent` where the result set arrives in the
table and the chip returns to the whole library. The full suite at the same commit: 1432 cases,
1423 passed, 9 platform skips, 0 failures.

## Calibration on labelled data

Measured 2026-12-01 against 24,904 vectors in the owner's live catalog whose Types and tags were
contributed earlier (`ml_feedback_samples.features_v2`). The labels are not used by the metric; the
figures are what a loop query would retrieve:

| Variant | Results kept | Same family in the list |
| --- | --- | --- |
| current weights, top 10 | 10 (forced) | 0.98 loops |
| current weights + shoulder | 9.7 | 0.99 loops |
| rhythm dimensions ×2 | 9.5 | 0.98 loops |
| kick query + shoulder | 14.4 | 0.94 kicks |

Precision was already high; the defect was the list length and the cold-cache order, so the fix is
the shoulder plus the fill order, not a re-weighting. A rhythm boost was rejected: it changed the
result by less than a point and would have been speculation.

## Live check on the owner's catalog

**Full coverage, 2026-12-01.** After `LIBRARY -> Describe library for similar search...` the cache
holds 325,356 descriptions for 325,560 searchable rows (204 files could not be decoded). The
shipping weights and shoulder were applied offline to that table; the labels are catalog Types and
program structure, which the metric never reads:

| Query group | Queries | Kept, p50 / p90 / max | Same family in the top 10 | Best distance, p50 | Time per query |
| --- | --- | --- | --- | --- | --- |
| kick | 27,208 | 13 / 114 / 218 | 88% kicks | 0.060 | 88 ms (Python) |
| loop | 66,078 | 6 / 102 / 793 | 71% loops | 0.110 | 81 ms (Python) |
| name contains `909` | 3,304 | 31 / 163 / 356 | 75% also named 909 | 0.015 | 81 ms (Python) |

The Python pass is an upper bound on the cost: the application ranks the same table in C++ on the
search worker and republishes at most twice a second.

The earlier cold run, kept for the record: with 11,357 described files a drum loop answered with
23 bass loops, a kick with 28 kicks, and a pad with pads, voices and synth textures; the queue
query that ordered 314,107 undescribed candidates by folder, structure and id took 0.68 s and runs
once per search.

The loop figure is lower than the 99% measured on the 24,904-row labelled set because the pool is
now the whole library: 30k more loops, all competing.

**Owner listening, 2026-12-01: passed.** On the fully described catalog the owner tried a 909 kick
and loops through the real window and reported that Find similar "searches well". No tuning was
made after that verdict: the numbers above describe what was listened to.

## Not yet measured

- **Wider blind listening on other families** — a riser, a dog bark, an engine — with hard negatives
  in the pool. The owner's pass covered drum material; the semantic gap is still expected there and
  needs a pretrained embedding model as a second signal.
- **A semantic signal.** Grouping barks with barks and engines with engines is expected to need a
  pretrained audio-embedding model; none is installed, and the acoustic ranking is not claimed to
  pass those groups. The blind test above is what decides whether the model is required.
- **Speed on a large catalog.** p95 under 1 s from the command to the first results on a fixed test
  machine with 100 000 described files, plus a separate measurement of the first full pass.
- **Manual UI pass**: results in the main table, selection kept while the list grows, Preview and
  drag on a result, the chip leaves the mode, Cloud and a folder click leave the result set.

## Known limits

- The description window is the first 10 s of a file.
- A file that cannot be decoded is skipped and counted as unreadable in the caption; it is retried
  on the next search.
- The result set is every close sound, with a 2,000-id ceiling that only protects the SQL
  parameter list; measured on 14,210 cached vectors the maximum for a random query was 218.
- No catalog migration: an older build opens a catalog that already contains `sample_vectors` and
  simply ignores the table.
