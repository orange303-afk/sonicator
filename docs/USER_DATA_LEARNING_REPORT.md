# User-data learning report

Generated: 2026-11-28T17:12:25.398+03:00

- Tier: **internal**
- Snapshot: `data/contributions/latest/contribute.jsonl` (24084 rows, schema 2, sha256 bd362039ddddca9c…)
- Floors: type 1 install(s) / 3 groups; tag 1 install(s) / 3 groups
- Quarantined audio groups with conflicting Type labels: 25
- Artifact: 51922 bytes, sha256 7d98cc9b13bd54b0947c2d9c1b073aafcb83474b29a28c77504670b5f08a1e45

## Type labels

| Type | Records | Installs | Audio groups | Eligible | Missing |
|---|---|---|---|---|---|
| kick | 724 | 2 | 415 | yes | — |
| snare | 691 | 2 | 627 | yes | — |
| hat | 12 | 2 | 11 | yes | — |
| vocal | 173 | 1 | 173 | yes | — |
| clap | 170 | 1 | 170 | yes | — |
| synth | 156 | 1 | 156 | yes | — |
| stab | 112 | 1 | 112 | yes | — |
| fx | 97 | 1 | 97 | yes | — |
| bass | 91 | 1 | 90 | yes | — |
| chord | 62 | 1 | 62 | yes | — |
| pad | 61 | 1 | 61 | yes | — |
| rim | 9 | 1 | 9 | yes | — |
| guitar | 1 | 1 | 1 | no | groups |

## Tag labels

| Tag | Records | Installs | Audio groups | Eligible | Missing |
|---|---|---|---|---|---|
| Bass | 392 | 3 | 377 | yes | — |
| Snare | 5349 | 2 | 4820 | yes | — |
| Kick | 4872 | 2 | 3987 | yes | — |
| Hat | 3244 | 2 | 3153 | yes | — |
| Loop | 83 | 2 | 83 | yes | — |
| Clap | 1901 | 1 | 1893 | yes | — |
| Shaker | 689 | 1 | 652 | yes | — |
| Rim | 601 | 1 | 574 | yes | — |
| Percussion | 402 | 1 | 399 | yes | — |
| FX | 397 | 1 | 397 | yes | — |
| Vocal | 176 | 1 | 176 | yes | — |
| Tom | 173 | 1 | 173 | yes | — |
| Fill | 149 | 1 | 149 | yes | — |
| Crash | 142 | 1 | 138 | yes | — |
| Pad | 129 | 1 | 129 | yes | — |
| Ride | 78 | 1 | 78 | yes | — |
| Downfilter | 75 | 1 | 75 | yes | — |
| Upfilter | 75 | 1 | 75 | yes | — |
| Tamb | 60 | 1 | 60 | yes | — |
| Snap | 41 | 1 | 41 | yes | — |
| Guitar | 30 | 1 | 30 | yes | — |
| One-shot | 2 | 1 | 2 | no | groups |

## Shared tag model, leave-one-install-out

Missing tags in the export are unlabeled, not negatives; precision is measured only against confirmed positives among the top three proposals.

| Proposals | Precision | Recall (rows with a hit) | Coverage | Folds |
|---|---|---|---|---|
| 37238 | 34.6% | 53.6% | 99.3% | 4 |

## Local adaptation, earlier groups score later groups

| Metric | Value | Observations |
|---|---|---|
| Type top-1 | 79.1% | 1178 |
| Tag recall | 99.7% | 11976 |

Calibration points: type 1178, tag 379343. A local label needs at least two independent audio groups and three examples before it may change a shared answer.

## Type candidate

Leave-one-install-out against the shipped model on the same held-out rows. A positive delta is the contribution-trained model.

| Install | Rows | Baseline top-1 | Candidate top-1 | Baseline coverage | Candidate coverage | Baseline precision | Candidate precision |
|---|---|---|---|---|---|---|---|
| 10e44eea-96ab-421e-b891-7b235637513c | 1350 | 76.1% | 71.9% | 43.3% | 36.1% | 91.1% | 89.9% |
| 4fbda754-4b33-4582-b2fc-681853c9ba89 | 1008 | 32.8% | 29.0% | 20.4% | 15.0% | 69.9% | 61.6% |

Candidate file: `services/training/out/user-learning-internal/global_model_candidate.json` (33 labels). It is not installed by this command.

## Limitations

- An internal artifact exercises the paths; it does not pass the release gates on its own.
- A label with fewer installs or audio groups than the floors keeps the public baseline and never enters the shared artifact.
- The export has no per-tag provenance: tags still travel as confirmations, so an upgraded catalog's ambiguous legacy tags are excluded locally by the evidence table and are not distinguishable in this snapshot.
- Exact feature-vector groups catch copies and near-identical rows. They cannot prove byte-level identity of the historical export.
