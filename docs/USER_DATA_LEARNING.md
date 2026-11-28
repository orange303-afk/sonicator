# Learning from user data

Date: 2026-11-28. Specification: `docs/superpowers/specs/2026-11-28-user-data-learning-design.md`.
Measured snapshot and comparisons: `docs/USER_DATA_LEARNING_REPORT.md` (generated) and
`services/training/out/user-learning-internal/summary.json`.

## What works in this build

Sonicator now has two learning paths that run together and need no network:

1. **On-device adaptation.** The Type a person sets or corrects, and the tags they assign or check
   in AutoTag, become evidence. A scan, an import, an inherited catalog copy or an unreviewed
   suggestion never does. Removing a tag withdraws its evidence and suppresses it for that sample;
   clearing the Type withdraws only that example. Renaming or deleting a tag follows the catalog id,
   so an old name is never revived. The evidence lives in `ml_tag_evidence` and
   `ml_tag_suppressions` (catalog schema 22) and never leaves the machine.
2. **A shared model trained offline.** `services/training/train-learning.mjs` builds the tag model
   and the calibration tables from the Cloudflare export, plus an optional type candidate from the
   public wave. The bundle ships as `resources/ml/learning_model.json`; the export, individual
   vectors and credentials stay out of the build.

A local label can change the shared Type only when at least **two independent audio groups** and
**three examples** support it and its calibrated precision clears the rule stored in the artifact
(0.80 normally, 0.90 when the shared answer is strong at 0.80+). A raw cosine is never compared
with the model's probability: both are mapped to the precision they actually carried. With no
history the shared model answers alone. Tags are ranked up to three per sample and enter the normal
AutoTag review; only checked proposals are applied and learned.

## The artifact

`resources/ml/learning_model.json`, schema `learning_model.v1`:

| Field | Meaning |
|---|---|
| `featureIndices`, `mu`, `sd` | the 26 schema-2 dimensions the tag and local models use |
| `tagModel.labels`, `W`, `b`, `temperature` | one-vs-rest linear tag scores over the built-in vocabulary |
| `tagModel.similarityMap` | probability → the precision the tag model actually carried out of fold |
| `local.typeMap`, `local.tagMap` | local cosine → the precision local examples carried in grouped validation |
| `local.minimumGroups`, `minimumExamples` | support a local label needs before it may speak |
| `local.overrideFloor`, `strongOverrideFloor`, `strongGlobal` | the calibrated override rule |
| `provenance` | dataset sha256, floors, per-label install and audio-group counts, excluded labels, tier |

A malformed or foreign document is refused as a whole in `LearningModel::load`; the app keeps the
shipped type model and its existing schema-1 local behaviour. The upload setting does not affect
prediction.

## Reproducing

```bash
node tools/contribution-sync.mjs                       # data/contributions/latest (git-ignored)
cd services/training
node train-learning.mjs --in ../../data/contributions/latest/contribute.jsonl \
     --public out/wave1/features.jsonl --out out/user-learning-internal \
     --internal --doc ../../docs/USER_DATA_LEARNING_REPORT.md --install
npm test
```

`--internal` relaxes the label floors to one install and three audio groups, for an acceptance build
that exercises both paths. Without it, the release floors are three installs and ten audio groups
for a tag (two installs and ten for a type). The type candidate is written to
`out/user-learning-internal/global_model_candidate.json`; this command never installs it.

Two runs over the same snapshot write a byte-identical artifact. `generatedAt` is the newest
`sentAt` in the export, not the wall clock.

## Measured on the 2026-11-28 snapshot

24,084 schema-2 rows from four installs; 25 audio groups were quarantined for conflicting Type
labels. Internal floors: 21 shared tags and every standard type with at least three groups.

| Path | Result |
|---|---|
| Local Type, earlier groups score later groups | 79.1% top-1 on 1,178 rows |
| Local tag recall (warm) | 99.7% on 11,976 rows with tags |
| Shared tag model, leave-one-install-out | 34.6% precision among top-3, 53.6% recall, 99.3% coverage, 4 folds |

The tag precision is low, so the calibrated map keeps the app's suggestions conservative: the
internal acceptance build offers a shared tag from a calibrated precision of 0.5 (about a third of
rows on the snapshot, at 59% observed precision among the top three), the release artifact uses
0.6. The 21-label internal model is not a release model.

### Type candidate

Leave-one-install-out on the contributed rows with a confirmed Type, same public wave, shipped model
as the baseline:

| Held-out install | Rows | Baseline top-1 | Candidate top-1 | Baseline precision | Candidate precision |
|---|---|---|---|---|---|
| 10e44eea… | 1,350 | 76.1% | 71.9% | 91.1% | 89.9% |
| 4fbda754… | 1,008 | 32.8% | 29.0% | 69.9% | 61.6% |

The candidate regresses on both installs, so it is not in this build. The shipped
`global_model.json` remains the type model. This is the gate working: a contribution-trained type
candidate must beat the public-only model on unseen installs, and this one does not.

## Build

The Windows acceptance installer is built with
`packaging/windows/build-msi.ps1 -BuildDir build -OutputDir dist/0.4.0/learning-acceptance`:

- `dist/0.4.0/learning-acceptance/SONICATOR-0.4.0-Windows-x64.msi`
- sha256 `75abfbc69ec8660322404dca6a82c801fe01f2c3fcf938c9bbdf63c92575fa59`

The executable embeds `learning_model.json` (`learning_model.v1`, `minimumGroups`,
`tagAcceptThreshold` are present in the binary) and starts without reading the contribution export.
The full offline installer smoke matrix (install → window → assign Type and tag → different audio →
correct/remove → restart with contribution off → repair/upgrade/uninstall) still needs a disposable
Windows runner and is not claimed here; `packaging/windows/test-install.ps1` is the harness.

## What the acceptance build does not prove

- The internal tag artifact is not release quality: its leave-one-install-out precision is 34.6%
  among three proposals, below the product bar. The report records it rather than hiding it.
- The export carries no per-tag provenance. Locally, the evidence table excludes ambiguous legacy
  tags; in the historical snapshot they cannot be told apart, which is the stated residual risk.
- Exact feature-vector groups catch copies and near-duplicates, not proven byte-level identity of
  the historical export.
- Type labels with fewer than two installs or ten audio groups keep the public baseline. Stab,
  Chord and Pad appear in one install each and are therefore excluded from shared training.
- A locked, independently annotated holdout still has to be built; the numbers above are
  development folds on one contributed snapshot.

## Where the code lives

| Part | File |
|---|---|
| Evidence and withdrawal | `core/database/SampleRepository.cpp`, catalog schema 22 |
| Local queue and field provenance | `ui/MainComponent.cpp` (`runFeedbackWorker`, `processFeedbackSample`) |
| Local and tag prediction | `core/ml/AdaptiveClassifier.cpp`, `core/ml/LearningModel.cpp` |
| AutoTag suggestions and review | `core/tagging/AutoTagService.cpp` |
| Artifact training | `services/training/train-learning.mjs`, `services/training/user-data.mjs` |
| Contribution withdrawal protocol | `core/contribute/ContributionPayload.cpp`, `services/contribute-worker/` |
| Tests | `tests/TestLearningModel.cpp`, `tests/TestContribution.cpp`, `services/training/test/user-learning.node.mjs` |
