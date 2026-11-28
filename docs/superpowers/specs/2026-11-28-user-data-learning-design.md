# Learning from user data: specification and build plan

**Status:** Proposed · 2026-11-28

## Goal and scope

Deliver a standalone Sonicator build that improves Type detection and AutoTag suggestions in two
ways: it adapts on-device to the user's own assignments, and it ships a shared model trained offline
on the approved Cloudflare contribution export. Both paths must work together on the same build.
The first target is an installable Windows acceptance build. macOS and Linux standalone smoke tests
are required before a cross-platform release. DAW plugin learning, key/BPM training and independent
model downloads are outside this milestone.

### Starting point

- `MainComponent::triggerAdaptiveLearning` and `AutoTagService` already write feedback to
  `ml_feedback_samples`. Both can copy the app's resolved Type into the feedback after a tag action;
  the contribution payload already emits Type only when the repository finds a manual override.
  Local Type training needs the same field-level distinction. Rapid successive edits can also cancel
  a running feedback batch.
- `AdaptiveClassifier::predictTypeWithSchema` uses only the loaded global model for feature schema 2.
  `predictTags` uses legacy acoustics; the shared schema-1 prototype resource is empty. Extend
  AutoTag's existing suggestion/review path to use schema 2 for tags too.
- The 2026-11-28 snapshot contains 27,232 records from four installs (24,084 schema 2).
  On 2,411 rows with confirmed standard types, the shipped policy measured 56.8% top-1,
  21.6% coverage and 89.1% precision. The 83.2% result with personal confirmations was an
  exploratory within-library comparison. Recompute all baselines on the same clean splits as the
  candidate; none of these numbers is a release threshold by itself.

## 1. On-device learning

1. Reuse catalog feedback and the existing 84-feature extractor. Record independent evidence for each
   target: setting or correcting Type confirms Type; assigning a tag or explicitly applying a checked
   AutoTag proposal confirms that tag only. Scans, imports, unaccepted suggestions and automatic
   assignments do not create positive examples. An unchecked proposal or absent tag means unknown.
   Test single and multi-row actions, including the row menu, radial tag menu and AutoTag review.
2. Clearing or marking Type not applicable withdraws that Type example. Removing a tag withdraws
   its positive evidence for that sample; keep an explicit per-sample suppression so AutoTag does
   not immediately propose it again. Reassigning clears that suppression. Rename/delete a tag
   by catalog ID and rebuild affected examples without reviving old names. Preserve manual catalog
   values across rescans, model updates and restart. Candidates cannot overwrite a manual Type or
   add tags without review.
3. For upgraded catalogs, reuse cached vectors; recover label provenance only where stored data
   proves it. A valid manual Type override is evidence. An ambiguous legacy tag or a copied
   resolved Type stays out of schema-2 training; catalog assignments are preserved. Extract missing
   vectors lazily for eligible examples. Schema-1 vectors are never compared to schema-2 vectors;
   keep the existing compatible fallback until extraction succeeds.
4. Process work off the UI and audio threads. Coalesce repeated edits by sample without dropping
   edits for other samples; read the latest committed state, ignore stale extraction for replaced
   audio, and publish a consistent model snapshot. Persist the feedback so a restart or interruption
   can reconstruct the same state; one unreadable sample must not block the queue. Track distinct
   audio groups, so copies don't increase confidence and a query can't use itself or a known copy
   as a training example.
5. Start with bounded nearest examples per label using standardized schema-2 features. Calibrate
   local Type and tag scores separately on grouped validation, taking support, distance and label
   competition into account. Use `v2/calibration.mjs` as a starting point; its existing fit is not
   a substitute for holding out installs and audio groups. Personal tags and types remain eligible
   locally, with the same evidence requirements as built-ins. No network or contribution opt-in is
   needed for local learning.

## 2. Shared training from Cloudflare

1. Add `--contrib` to `services/training/train.mjs` or its training entry point. Freeze a private
   snapshot from `tools/contribution-sync.mjs`; write the manifest, dataset SHA-256, seed, split
   counts, vocabulary and training settings alongside the candidate. Validate vectors and keep
   the latest available revision per `(installId, recordId)` using export version/order metadata;
   quarantine ambiguous versions and conflicting Type labels for the same audio group.
   Refresh from the current bucket for each release candidate so removed installs cannot re-enter
   through cached exports. Audit whether the current protocol conveys annotation removals; if a
   cleared record vanishes from uploads without withdrawing its prior value, add a versioned
   withdrawal record before accepting affected labels for shared training.
2. For Type, train a regularized candidate on the public wave plus eligible confirmed standard
   Type contributions. Compare it with the same recipe without contributions to isolate their effect.
   Balance by installation and label so a single large library or a pack of copies cannot dominate.
   Keep the public baseline for labels without credible contribution support. Tag-derived Type
   labels are a separate diagnostic set. Do not promote a new Type unless its contribution support
   includes at least two installs and 10 distinct audio groups, and an independent evaluation
   supports it. Stab, Chord and Pad currently appear in only one install each.
3. For tags, train a separate multi-label suggestion model over an approved built-in vocabulary.
   Use confirmed positives and audited negatives, or a positive/unlabeled training objective;
   the export's missing tags (including tags beyond the payload cap) are not negatives. Treat legacy
   tag snapshots as weaker evidence where individual tag provenance cannot be reconstructed.
   Require at least three installs and 10 distinct audio groups per shared tag, plus independent
   evaluation. Only Bass reaches the install floor in the all-schema snapshot before filtering.
   Keep custom tag text out of the shared artifact; manual vocabulary promotion remains separate.
4. `recordId` is an installation-local UUID, and the payload intentionally excludes file hashes.
   Deduplicate exact audio locally and in public/audited data with existing content identity where
   available. In the current export, group identical feature vectors and quarantine validated
   near-duplicates across folds, including matches against public and audited sets. This catches
   known and likely duplicates; it cannot prove byte-level deduplication of the historical export.
   Document residual overlap and report a stricter sensitivity run excluding ambiguous matches.
   Keep the existing privacy contract: no new audio, paths, names or content hashes in uploads.

## 3. Prediction and delivery

- **Type:** Cold start uses the shipped shared classifier. Keep its answer unless a supported local
  candidate passes a calibrated override rule tested on unseen audio. On disagreement, a strong
  shared answer requires stronger local evidence. A weak answer from both paths yields no automatic
  Type. Return a single Type and its confidence and source. Never compare a raw cosine with the
  shared model's confidence.
- **Tags:** Rank eligible local and shared candidates on tag-specific calibrated scores; consolidate
  duplicates and exclude already-assigned or suppressed tags. Feed up to three suggestions per
  sample into the existing AutoTag review; only checked selections are applied and learned. Retain
  existing Type/rule suggestions as the fallback where learned evidence is absent.
- Bundle a versioned, validated model artifact with aggregate parameters, label vocabulary and
  provenance. Do not ship the contribution export, individual example vectors or credentials.
  Reject malformed/incompatible artifacts at load time and fall back to the known-good bundled
  baseline and compatible local feedback. A disabled upload setting does not disable prediction.
  Expose the active model version and source in existing diagnostics. Update privacy documentation
  alongside the artifact format change.

## 4. Acceptance

- **Evaluation protocol:** Freeze the protocol before tuning. Use leave-one-install-out development
  folds with audio groups isolated across fitting, calibration and scoring; fix the fold's model,
  scaler, thresholds and vocabulary without looking at that install. Within an unseen install,
  simulate personal history with earlier confirmations (or an explicitly ordered acceptance fixture)
  and score different, later audio groups. Keep a locked, independently annotated holdout separate
  from iteration and from the final fit. Restore the gold set or build a replacement if unavailable,
  including reviewed present/absent tags; report fold counts, per-install and per-label results and
  uncertainty. A label lacking an evaluable independent source cannot pass solely on a pooled score.
- **Type gate:** Compare the current build, public-only retrain, contribution-trained global candidate
  and that candidate with personalization. Report top-1, macro recall and precision/coverage of
  emitted answers on confirmed Types, including out-of-vocabulary standard labels. At matched
  precision, the shared candidate must improve coverage on the locked holdout over the shipped
  build and public-only retrain, without reducing macro recall at the chosen operating point
  versus the shipped build. Personalization must improve warm coverage at matched precision versus
  the same global candidate. Report changes per install, including regressions hidden by the average.
- **Tag gate:** Compare current AutoTag, the shared candidate with local learning disabled, and the
  combined candidate. On independently reviewed labels report precision among up to three proposed
  tags, suggestion coverage and recall on audited positives. Adding shared tag evidence must improve
  cold suggestion coverage at matched precision; adding local evidence must improve warm recall
  at matched precision. Report custom tags locally and show a personalized tag prediction on audio
  whose group was not in the local history.
- **Build gate:** The Windows standalone installer starts with no network or training data files.
  Verify an output change attributable to the server-trained artifact on unseen audio, then assign
  a Type and a tag, test different audio, correct and remove the assignments, restart, and repeat
  with contribution disabled. Exercise rapid bulk edits, database upgrade, canceled/unreadable
  extraction, corrupt model fallback, and rescans that preserve manual assignments. Run trainer
  tests, C++ tests and the offline installer smoke test. Measure startup and AutoTag time against
  the current build on the same catalog; no training may block interactions or audio preview.
- A sparse or inconclusive result keeps the corresponding candidate out of the production bundle.
  An internal build can exercise both paths and identify unsupported labels; it does not count
  as passing the quality gates.

## 5. Implementation order

1. **Freeze baseline and prepare data.** Inventory feedback entry points and export revisions.
   Save the split manifest and parity fixtures for the shipped Type and AutoTag policies. Obtain a
   locked holdout; start recruiting independent labels where the snapshot cannot support evaluation.
2. **Make local feedback reliable.** Separate field provenance, implement withdrawals and durable
   coalescing, and verify migration and restart before enabling schema-2 local decisions.
3. **Build offline candidates.** In parallel with local feedback work, add the private contribution
   input, deduplication, global Type and tag fitting, and reproducible reports. Write to
   `services/training/out/`; leave the shipped resource out of the candidate-training command.
4. **Integrate and compare.** Wire both prediction paths into normal analysis and AutoTag. Add
   parity checks for offline scoring and C++ inference. Select thresholds on development folds,
   then run the locked evaluation and record the comparison and accepted vocabulary.
5. **Build and verify.** Embed the passing artifact and baseline fallback; produce an installable
   standalone acceptance build and record the offline smoke results, feature/model versions and
   artifact hash. Deliver the installer and evaluation report together.
