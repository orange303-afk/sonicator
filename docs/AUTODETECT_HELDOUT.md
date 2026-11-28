# Held-out evaluation of the shipped type model

Model: `resources/ml/global_model.json`, generated 2026-11-12T00:00:00.000Z, 28 labels on 70 of 84 features.

Test data: `data/contributions/latest/contribute.jsonl` — 27232 records from 4 install(s), of which 3148 are schema-1 with the old 14 features and cannot be scored by this model.

Nothing here trained, tuned or selected the model. The file is read exactly as the app reads it,
and the acceptance rule is the app's own: the global score carries the 0.95 penalty, a type is
published from 0.80, and a schema-2 query is answered by the model alone when it is loaded. The
previous merge, where a local label won when the global best was not more than 0.02 above it, is
kept as the comparison row in "The merge policy".

The export is downloaded by `node tools/contribution-sync.mjs` and stays git-ignored; the numbers
below are reproducible only against the same snapshot.

## What the numbers are

- **Records** count the rows a block can score. **Top-1** is the model's first answer;
  **coverage** is the share whose first answer clears 0.80, and **precision** is how many of
  those published answers are right. The library shows both.
- **Cold start** is a person the model has never met: the shipped model alone.
- **With own confirmations** adds that person's other confirmed rows as local prototypes, one
  record out at a time, and applies the app's rule. Under the shipped rule the model answers on its
  own; the comparison block shows what the earlier local merge did on the same rows.
- **Own confirmations only** drops the model, to show what the acceptance threshold means on a
  raw cosine.

| class | records | meaning |
|---|---|---|
| in-vocabulary | 1899 | label is one of the model's 28 |
| missing | 512 | standard type the model cannot output |
| custom | 1550 | a person's own type name |
| unknown | 0 | a name that is neither standard nor marked custom |

## Confirmed types

The person typed the sample's Type. This is the strongest truth the contributions carry, and the
only one that can judge the type field as the library stores it.

### Summary

`In-vocabulary` counts only rows whose label is one of the model's own; `all standard` adds the
standard types it cannot name, so there a vocabulary gap is a miss, as it is for a person.

**Rows the model can name**

| mode | records | top-1 | top-3 | coverage | precision at acceptance (95% CI) |
|---|---|---|---|---|---|
| cold start | 1899 | 72.1% | 86.6% | 26.4% | 92.6% (90.0%–94.6%) |
| with own confirmations | 1899 | 90.8% | 99.0% | 100.0% | 90.8% (89.4%–92.0%) |
| own confirmations only | 1899 | 90.8% | 99.0% | 100.0% | 90.8% (89.4%–92.0%) |

**All standard types**

| mode | records | top-1 | top-3 | coverage | precision at acceptance (95% CI) |
|---|---|---|---|---|---|
| cold start | 2411 | 56.8% | 68.2% | 21.6% | 89.1% (86.1%–91.5%) |
| with own confirmations | 2411 | 83.2% | 96.8% | 100.0% | 83.2% (81.6%–84.6%) |
| own confirmations only | 2411 | 83.2% | 96.8% | 100.0% | 83.2% (81.7%–84.6%) |

### Per install

`Export rows` counts everything the install sent, any schema; `records` counts the rows this
block can score. A row with no interval is a row with no answer to score.

**Cold start**

| install | versions | export rows | records | in-vocabulary | top-1 (in-vocabulary) | coverage (all standard) | precision (all standard) | local evidence |
|---|---|---|---|---|---|---|---|---|
| `4fbda754` | 0.2.0, 0.3.0, 0.4.0 | 22671 | 2575 | 521 | 63.5% | 10.8% | 75.0% (66.2%–82.1%) | 100.0% |
| `10e44eea` | 0.2.0 | 4526 | 1378 | 1378 | 75.4% | 29.7% | 92.9% (90.0%–95.0%) | 100.0% |
| `3e6e5a11` | 0.2.0 | 33 | 8 | 0 | — | — | — | 100.0% |

**With own confirmations**

| install | versions | export rows | records | in-vocabulary | top-1 (in-vocabulary) | coverage (all standard) | precision (all standard) | local evidence |
|---|---|---|---|---|---|---|---|---|
| `4fbda754` | 0.2.0, 0.3.0, 0.4.0 | 22671 | 2575 | 521 | 84.5% | 100.0% | 69.8% (66.9%–72.5%) | 100.0% |
| `10e44eea` | 0.2.0 | 4526 | 1378 | 1378 | 93.2% | 100.0% | 93.2% (91.7%–94.4%) | 100.0% |
| `3e6e5a11` | 0.2.0 | 33 | 8 | 0 | — | — | — | 100.0% |

**Own confirmations only**

| install | versions | export rows | records | in-vocabulary | top-1 (in-vocabulary) | coverage (all standard) | precision (all standard) | local evidence |
|---|---|---|---|---|---|---|---|---|
| `4fbda754` | 0.2.0, 0.3.0, 0.4.0 | 22671 | 2575 | 521 | 84.5% | 100.0% | 69.9% (67.0%–72.6%) | 100.0% |
| `10e44eea` | 0.2.0 | 4526 | 1378 | 1378 | 93.2% | 100.0% | 93.2% (91.7%–94.4%) | 100.0% |
| `3e6e5a11` | 0.2.0 | 33 | 8 | 0 | — | — | — | 100.0% |

### The two scales at the acceptance threshold

Rows with a local prototype that is not a copy of the same audio: **3961** of 3961. Copies skipped: **842** prototypes whose vector equals the row's own.

Median best local cosine: **0.988**.

| evidence | records | top-1 | coverage | precision |
|---|---|---|---|---|
| model alone, cold start | 1899 | 72.1% | 26.4% | 92.6% |
| the two merged, as the app does | 1899 | 90.8% | 100.0% | 90.8% |
| local cosine alone | 1899 | 90.8% | 100.0% | 90.8% |

The local label wins **3960** of 3961 rows.
Of those wins, **3960** were published, and **3502** were right (88.4%).

The median best cosine is already above the 0.80 threshold, so the threshold cannot gate a local answer there: it decides nothing. The global score is mapped to the precision it carries, the local cosine is a similarity, so the merge compares a calibrated number with a raw one and the raw one wins almost every time.

### Per type, cold start

| type | records | accepted | precision | top-1 | top-3 | mean score | most common accepted mistake |
|---|---|---|---|---|---|---|---|
| `kick` | 737 | 361 (49.0%) | 99.2% | 94.6% | 98.0% | 0.753 | snare ×2 |
| `snare` | 706 | 74 (10.5%) | 63.5% | 56.1% | 74.1% | 0.496 | clap ×23 |
| `vocal` | 173 | 43 (24.9%) | 95.3% | 75.7% | 88.4% | 0.619 | clap ×1 |
| `clap` | 170 | 20 (11.8%) | 85.0% | 67.6% | 95.3% | 0.631 | snare ×3 |
| `bass` | 91 | 3 (3.3%) | 33.3% | 28.6% | 80.2% | 0.416 | kick ×2 |
| `hat` | 12 | — | — | 33.3% | 50.0% | 0.360 | — |
| `rim` | 9 | — | — | 11.1% | 44.4% | 0.453 | — |
| `guitar` | 1 | — | — | 0.0% | 100.0% | 0.245 | — |

### What the acceptance threshold decides, cold start

The threshold is a trade: a lower one publishes more answers and is right less often. Nothing
here changes it; the table is what a decision would be made on.

| threshold | coverage, labels the model can name | precision there | coverage, all standard | precision there |
|---|---|---|---|---|
| 0.50 | 63.2% | 84.4% | 54.3% | 77.4% |
| 0.60 | 54.9% | 86.8% | 46.3% | 80.9% |
| 0.70 | 43.5% | 89.2% | 36.0% | 84.9% |
| 0.80 | 26.4% | 92.6% | 21.6% | 89.1% |
| 0.90 | 11.2% | 96.2% | 9.2% | 92.3% |
| 0.95 | 3.7% | 95.7% | 3.1% | 90.5% |

### Types the model cannot name

These labels sit outside the model's vocabulary, so every answer it gives them is one of its
own types. This is the vocabulary gap, not a ranking mistake.

| type | records | installs | accepted | what the model answers (cold start) |
|---|---|---|---|---|
| `synth` | 156 | 1 | 1 (0.6%) | keys ×25, percussion ×23, clap ×21 |
| `stab` | 124 | 1 | 7 (5.6%) | piano ×30, keys ×19, guitar ×16 |
| `fx` | 97 | 1 | 12 (12.4%) | vocal ×28, percussion ×22, clap ×18 |
| `chord` | 74 | 1 | 0 (0.0%) | guitar ×31, keys ×20, piano ×12 |
| `pad` | 61 | 1 | 0 (0.0%) | vocal ×20, keys ×16, piano ×13 |

### Custom types

A custom type cannot come from the shipped model at all. Locally, however, the person's own
confirmed rows become prototypes for that name, which is why the local columns can be non-zero.

| type | records | installs | cold start answer | local top-1 | local coverage |
|---|---|---|---|---|---|
| `drum loop` | 1408 | 1 | percussion ×828, clap ×170 | 99.2% | 100.0% |
| `fill` | 134 | 1 | vocal ×54, percussion ×36 | 68.7% | 100.0% |
| `top loop` | 8 | 1 | clap ×5, percussion ×2 | 100.0% | 100.0% |

### Does the global score mean what it says?

The similarity map turns a probability into the precision the model had at that probability on
the public validation split. Measuring it on contributed audio tests whether that promise holds
outside the public datasets.

| accepted score | records | mean score | measured precision |
|---|---|---|---|
| 0.80–0.85 | 79 | 0.823 | 89.9% |
| 0.85–0.90 | 210 | 0.878 | 90.0% |
| 0.90–0.95 | 142 | 0.926 | 96.5% |
| 0.95–1.00 | 70 | 0.950 | 95.7% |

### The confident mistakes, cold start

| true label | answered as | records |
|---|---|---|
| `snare` | `clap` | 23 |
| `snare` | `kick` | 4 |
| `clap` | `snare` | 3 |
| `bass` | `kick` | 2 |
| `kick` | `snare` | 2 |
| `kick` | `rim` | 1 |
| `vocal` | `clap` | 1 |
| `vocal` | `piano` | 1 |

### The merge policy

Since the schema-2 fix the app answers a query with the shipped model alone when the model is
loaded: a raw local cosine is no longer compared with a calibrated probability. The table holds the
same test rows under both rules, so the change is measured rather than described.

| rule for a schema-2 query | records | top-1 | coverage | precision at acceptance (95% CI) |
|---|---|---|---|---|
| local cosine merged (previous) | 2411 | 83.2% | 100.0% | 83.2% (81.6%–84.6%) |
| shipped model alone (current) | 2411 | 56.8% | 21.6% | 89.1% (86.1%–91.5%) |

The local label won **3960** rows under the previous rule. A local prototype still answers
when no model is shipped; the schema-1 path is unchanged.

## Tag-derived labels

A row without a Type whose tags hold exactly one shipped type name (Kick, Snare, Hat, ...) is a
second, weaker test set: the person did name the sound, but not in the Type field. A row whose
tags hold several type names, or none, stays out. Read this block as evidence about the sound,
not about what the Type column would say.

Rows taken from tags: **17733**; rows left out for ambiguous or absent type tags:
**2390**.

### Summary

`In-vocabulary` counts only rows whose label is one of the model's own; `all standard` adds the
standard types it cannot name, so there a vocabulary gap is a miss, as it is for a person.

**Rows the model can name**

| mode | records | top-1 | top-3 | coverage | precision at acceptance (95% CI) |
|---|---|---|---|---|---|
| cold start | 16194 | 60.3% | 75.5% | 16.5% | 86.6% (85.2%–87.8%) |
| with own confirmations | 16194 | 34.4% | 64.8% | 100.0% | 34.4% (33.6%–35.1%) |
| own confirmations only | 16194 | 34.3% | 64.3% | 100.0% | 34.3% (33.6%–35.0%) |

**All standard types**

| mode | records | top-1 | top-3 | coverage | precision at acceptance (95% CI) |
|---|---|---|---|---|---|
| cold start | 17733 | 55.1% | 68.9% | 15.5% | 84.2% (82.8%–85.5%) |
| with own confirmations | 17733 | 32.5% | 62.0% | 100.0% | 32.5% (31.9%–33.2%) |
| own confirmations only | 17733 | 32.5% | 61.6% | 100.0% | 32.5% (31.8%–33.2%) |

### Per install

`Export rows` counts everything the install sent, any schema; `records` counts the rows this
block can score. A row with no interval is a row with no answer to score.

**Cold start**

| install | versions | export rows | records | in-vocabulary | top-1 (in-vocabulary) | coverage (all standard) | precision (all standard) | local evidence |
|---|---|---|---|---|---|---|---|---|
| `4fbda754` | 0.2.0, 0.3.0, 0.3.1, 0.3.2, 0.3.3, 0.4.0 | 22671 | 17730 | 16191 | 60.3% | 15.5% | 84.2% (82.8%–85.5%) | 100.0% |
| `3e6e5a11` | 0.2.0 | 33 | 2 | 2 | 0.0% | 0.0% | — | 100.0% |
| `700a50dc` | 0.3.2 | 2 | 1 | 1 | 100.0% | 0.0% | — | 0.0% |

**With own confirmations**

| install | versions | export rows | records | in-vocabulary | top-1 (in-vocabulary) | coverage (all standard) | precision (all standard) | local evidence |
|---|---|---|---|---|---|---|---|---|
| `4fbda754` | 0.2.0, 0.3.0, 0.3.1, 0.3.2, 0.3.3, 0.4.0 | 22671 | 17730 | 16191 | 34.4% | 100.0% | 32.5% (31.9%–33.2%) | 100.0% |
| `3e6e5a11` | 0.2.0 | 33 | 2 | 2 | 0.0% | 0.0% | — | 100.0% |
| `700a50dc` | 0.3.2 | 2 | 1 | 1 | 100.0% | 0.0% | — | 0.0% |

**Own confirmations only**

| install | versions | export rows | records | in-vocabulary | top-1 (in-vocabulary) | coverage (all standard) | precision (all standard) | local evidence |
|---|---|---|---|---|---|---|---|---|
| `4fbda754` | 0.2.0, 0.3.0, 0.3.1, 0.3.2, 0.3.3, 0.4.0 | 22671 | 17730 | 16191 | 34.3% | 100.0% | 32.5% (31.8%–33.2%) | 100.0% |
| `3e6e5a11` | 0.2.0 | 33 | 2 | 2 | 0.0% | 0.0% | — | 100.0% |
| `700a50dc` | 0.3.2 | 2 | 1 | 1 | 0.0% | 0.0% | — | 0.0% |

### The two scales at the acceptance threshold

Rows with a local prototype that is not a copy of the same audio: **17732** of 17733. Copies skipped: **16** prototypes whose vector equals the row's own.

Median best local cosine: **0.965**.

| evidence | records | top-1 | coverage | precision |
|---|---|---|---|---|
| model alone, cold start | 16194 | 60.3% | 16.5% | 86.6% |
| the two merged, as the app does | 16194 | 34.4% | 100.0% | 34.4% |
| local cosine alone | 16194 | 34.3% | 100.0% | 34.3% |

The local label wins **17700** of 17733 rows.
Of those wins, **17698** were published, and **5754** were right (32.5%).

The median best cosine is already above the 0.80 threshold, so the threshold cannot gate a local answer there: it decides nothing. The global score is mapped to the precision it carries, the local cosine is a similarity, so the merge compares a calibrated number with a raw one and the raw one wins almost every time.

### Per type, cold start

| type | records | accepted | precision | top-1 | top-3 | mean score | most common accepted mistake |
|---|---|---|---|---|---|---|---|
| `snare` | 4539 | 332 (7.3%) | 74.1% | 50.1% | 69.8% | 0.467 | clap ×54 |
| `kick` | 4065 | 1558 (38.3%) | 99.7% | 94.4% | 98.3% | 0.720 | clap ×1 |
| `hat` | 3232 | 187 (5.8%) | 43.9% | 63.8% | 82.3% | 0.509 | tamb ×88 |
| `clap` | 1725 | 445 (25.8%) | 90.3% | 69.9% | 79.9% | 0.652 | snare ×42 |
| `shaker` | 689 | 53 (7.7%) | 0.0% | 8.0% | 30.2% | 0.467 | tamb ×46 |
| `rim` | 592 | 36 (6.1%) | 30.6% | 8.3% | 26.2% | 0.468 | snare ×20 |
| `percussion` | 390 | 18 (4.6%) | 0.0% | 12.8% | 34.9% | 0.424 | kick ×4 |
| `bass` | 286 | 4 (1.4%) | 50.0% | 24.5% | 69.9% | 0.380 | kick ×1 |
| `tom` | 163 | 2 (1.2%) | 0.0% | 29.4% | 57.1% | 0.367 | conga ×1 |
| `crash` | 142 | 4 (2.8%) | 75.0% | 36.6% | 57.0% | 0.440 | hat ×1 |
| `ride` | 78 | 10 (12.8%) | 0.0% | 14.1% | 43.6% | 0.560 | hat ×5 |
| `conga` | 72 | — | — | 13.9% | 33.3% | 0.338 | — |
| `tamb` | 60 | 6 (10.0%) | 100.0% | 30.0% | 45.0% | 0.519 | — |
| `bongo` | 53 | — | — | 0.0% | 11.3% | 0.321 | — |
| `snap` | 40 | 8 (20.0%) | 25.0% | 27.5% | 65.0% | 0.583 | clap ×6 |
| `guitar` | 29 | 3 (10.3%) | 0.0% | 31.0% | 58.6% | 0.436 | piano ×2 |
| `tabla` | 24 | — | — | 4.2% | 25.0% | 0.343 | — |
| `piano` | 12 | — | — | 50.0% | 50.0% | 0.568 | — |
| `vocal` | 3 | — | — | 0.0% | 0.0% | 0.293 | — |

### What the acceptance threshold decides, cold start

The threshold is a trade: a lower one publishes more answers and is right less often. Nothing
here changes it; the table is what a decision would be made on.

| threshold | coverage, labels the model can name | precision there | coverage, all standard | precision there |
|---|---|---|---|---|
| 0.50 | 53.2% | 77.1% | 50.8% | 73.7% |
| 0.60 | 44.6% | 80.0% | 42.4% | 77.0% |
| 0.70 | 33.5% | 83.2% | 31.6% | 80.6% |
| 0.80 | 16.5% | 86.6% | 15.5% | 84.2% |
| 0.90 | 5.3% | 85.2% | 5.0% | 82.8% |
| 0.95 | 1.4% | 80.0% | 1.4% | 76.7% |

### Types the model cannot name

These labels sit outside the model's vocabulary, so every answer it gives them is one of its
own types. This is the vocabulary gap, not a ranking mistake.

| type | records | installs | accepted | what the model answers (cold start) |
|---|---|---|---|---|
| `chord` | 507 | 1 | 13 (2.6%) | guitar ×106, brass ×74, percussion ×51 |
| `fx` | 363 | 1 | 20 (5.5%) | vocal ×66, clap ×50, percussion ×35 |
| `glitch` | 286 | 1 | 13 (4.5%) | clap ×65, kick ×48, snare ×25 |
| `synth` | 153 | 1 | 10 (6.5%) | piano ×35, vocal ×34, bass ×22 |
| `pad` | 99 | 1 | 10 (10.1%) | piano ×32, vocal ×28, bass ×14 |
| `downfilter` | 75 | 1 | 9 (12.0%) | crash ×25, clap ×21, brass ×13 |
| `stab` | 56 | 1 | 0 (0.0%) | clap ×11, percussion ×10, guitar ×6 |

### Custom types

No row in this set uses a custom type name.

### Does the global score mean what it says?

The similarity map turns a probability into the precision the model had at that probability on
the public validation split. Measuring it on contributed audio tests whether that promise holds
outside the public datasets.

| accepted score | records | mean score | measured precision |
|---|---|---|---|
| 0.80–0.85 | 605 | 0.820 | 86.3% |
| 0.85–0.90 | 1200 | 0.878 | 87.7% |
| 0.90–0.95 | 631 | 0.925 | 87.2% |
| 0.95–1.00 | 230 | 0.950 | 80.0% |

### The confident mistakes, cold start

| true label | answered as | records |
|---|---|---|
| `hat` | `tamb` | 88 |
| `snare` | `clap` | 54 |
| `shaker` | `tamb` | 46 |
| `clap` | `snare` | 42 |
| `snare` | `kick` | 25 |
| `rim` | `snare` | 20 |
| `snap` | `clap` | 6 |
| `hat` | `snap` | 5 |
| `ride` | `hat` | 5 |
| `percussion` | `kick` | 4 |
| `percussion` | `rim` | 4 |
| `percussion` | `snare` | 4 |

### The merge policy

Since the schema-2 fix the app answers a query with the shipped model alone when the model is
loaded: a raw local cosine is no longer compared with a calibrated probability. The table holds the
same test rows under both rules, so the change is measured rather than described.

| rule for a schema-2 query | records | top-1 | coverage | precision at acceptance (95% CI) |
|---|---|---|---|---|
| local cosine merged (previous) | 17733 | 32.5% | 100.0% | 32.5% (31.9%–33.2%) |
| shipped model alone (current) | 17733 | 55.1% | 15.5% | 84.2% (82.8%–85.5%) |

The local label won **17700** rows under the previous rule. A local prototype still answers
when no model is shipped; the schema-1 path is unchanged.

## Reading the numbers

- The cold start is the only number that speaks for a new person. A per-install row with few
  records carries a wide interval; read the interval, not the point.
- The gold sample that chose and calibrated this model is the owner's catalog, 4526 confirmed rows
  in `docs/TRAINING_REPORT_V2.md`. The install whose `export rows` add up to that number is that
  catalog: its rows are an in-sample fit, and only the other installs measure generalization.
- Local prototypes come from contributed rows, so a wrong local answer can be a wrong older
  confirmation, not a model failure. Copies of the same audio are skipped as prototypes, so the
  local numbers do not count a duplicate of the tested sound as its own second opinion.

## Reproducing

```bash
cd services/training && node evaluate-shipped.mjs --in "../../data/contributions/latest/contribute.jsonl" --model "../../resources/ml/global_model.json" --doc "../../docs/AUTODETECT_HELDOUT.md"
```
