#!/usr/bin/env node
// Builds the learning artifact that ships next to the type model: a shared multi-label tag model
// trained on the contributed export, the calibration tables that let a person's own examples speak
// on the same precision scale, and an optional type candidate trained on public + contributed rows.
// The command never writes resources/ unless --install is passed, and it never overwrites the
// shipped type model: a type candidate lands in out/ for the owner to review.
//
// Usage:
//   node train-learning.mjs --in ../../data/contributions/latest/contribute.jsonl \
//        --public out/wave1/features.jsonl --out out/user-learning [--internal] [--install]
//
// Node only, no dependencies. Exit code 0 once the reports are written.

import { mkdirSync, readFileSync, writeFileSync, copyFileSync } from "node:fs";
import { join, relative, resolve } from "node:path";
import { fileURLToPath, pathToFileURL } from "node:url";
import { assertOutAllowed } from "./build-features.mjs";
import { loadManifest } from "./datasets.mjs";
import { loadShippedModel } from "./heldout.mjs";
import { STANDARD_TAGS, STANDARD_TYPES } from "./standard.mjs";
import { buildModelFile } from "./train.mjs";
import {
  eligibleLabels,
  fitLocalCalibration,
  fitTagCalibration,
  labelStats,
  makeScaler,
  quarantineConflicts,
  readExport,
  sha256,
  trainTagModel,
} from "./user-data.mjs";
import { fitScaler, loadPublic, prepare } from "./v2/features.mjs";
import { fitSimilarityMap, predict, trainSoftmax } from "./v2/models.mjs";

const REPOSITORY = fileURLToPath(new URL("../..", import.meta.url));
const TYPE_THRESHOLD = 0.8;

const FLOORS = {
  release: { type: { installs: 2, groups: 10 }, tag: { installs: 3, groups: 10 } },
  internal: { type: { installs: 1, groups: 3 }, tag: { installs: 1, groups: 3 } },
};

function argument(argv, name, fallback) {
  const index = argv.indexOf(name);
  if (index < 0) return fallback;
  const value = argv[index + 1];
  if (value === undefined) throw new Error(`${name} needs a value`);
  return value;
}

function metric(bucket) {
  return {
    records: bucket.records,
    top1: bucket.correct / Math.max(1, bucket.records),
    coverage: bucket.accepted / Math.max(1, bucket.records),
    precision: bucket.acceptedCorrect / Math.max(1, bucket.accepted),
  };
}

function evaluateType(model, scaler, rows) {
  const bucket = { records: 0, correct: 0, accepted: 0, acceptedCorrect: 0 };
  for (const row of rows) {
    const ranked = predict(model, scaler, row.features).ranked;
    if (ranked.length === 0) continue;
    const top = ranked[0];
    bucket.records += 1;
    if (top.label === row.type) bucket.correct += 1;
    if (top.score >= TYPE_THRESHOLD) {
      bucket.accepted += 1;
      if (top.label === row.type) bucket.acceptedCorrect += 1;
    }
  }
  return metric(bucket);
}

function trainTypeCandidate({ publicRows, contribRows, indices, epochs }) {
  const train = publicRows.filter((row) => row.split === "train");
  const val = publicRows.filter((row) => row.split === "val");
  const scaler = fitScaler([...train, ...contribRows], indices);
  const model = trainSoftmax([...train, ...contribRows], val, scaler, { epochs, patience: 20 });
  model.similarityMap = fitSimilarityMap(model, scaler, val);
  return { model, scaler };
}

function escapeRow(values) {
  return `| ${values.map((value) => String(value)).join(" | ")} |`;
}

function describeEligibility(stats, eligible, floors) {
  return stats.map((entry) => ({
    ...entry,
    eligible: eligible.has(entry.label.toLowerCase()),
    missing: entry.installs < floors.installs ? "installs" : entry.groups < floors.groups ? "groups" : "",
  }));
}

export function main(argv = process.argv.slice(2)) {
  const input = resolve(argument(argv, "--in",
    join(REPOSITORY, "data", "contributions", "latest", "contribute.jsonl")));
  const publicFile = argument(argv, "--public", null);
  const out = resolve(argument(argv, "--out", join(REPOSITORY, "services", "training", "out", "user-learning")));
  const docArgument = argument(argv, "--doc", null);
  const doc = docArgument === null ? null : resolve(docArgument);
  const internal = argv.includes("--internal");
  const install = argv.includes("--install");
  const epochs = Number(argument(argv, "--epochs", "300"));
  const folds = Number(argument(argv, "--folds", "4"));
  const floors = FLOORS[internal ? "internal" : "release"];
  assertOutAllowed(out);

  const text = readFileSync(input, "utf8");
  const data = readExport(input);
  const { rows, quarantinedGroups } = quarantineConflicts(data.rows);
  const typeRows = rows.filter((row) => row.type && !row.typeIsCustom && !row.typeQuarantined
    && STANDARD_TYPES.includes(row.type));
  const tagRows = rows;
  const typeStats = labelStats(typeRows, "type");
  const tagStats = labelStats(tagRows, "tag").filter((entry) =>
    !entry.custom && STANDARD_TAGS.some((tag) => tag.toLowerCase() === entry.label.toLowerCase()));

  const eligibleTypes = eligibleLabels(typeStats, {
    minInstalls: floors.type.installs, minGroups: floors.type.groups });
  const eligibleTags = eligibleLabels(tagStats, {
    minInstalls: floors.tag.installs, minGroups: floors.tag.groups });
  const tagDisplay = new Map(tagStats.map((entry) => [entry.label.toLowerCase(), entry.label]));
  const sharedTagNames = [...eligibleTags].map((key) => tagDisplay.get(key) ?? key);
  const typeTrain = typeRows.filter((row) => eligibleTypes.has(row.type))
    .map((row) => ({ ...row, label: row.type }));

  const shippedFile = join(REPOSITORY, "resources", "ml", "global_model.json");
  const shipped = loadShippedModel(shippedFile);
  const indices = shipped.scaler.indices;

  // One scaler for tags and local evidence. It is fitted on contributed rows plus the public train
  // split when that is available, so a local cosine and a shared tag logit see the same space.
  let publicRows = null;
  if (publicFile !== null) {
    const prepared = prepare(loadPublic(resolve(publicFile)));
    publicRows = prepared;
  }
  const scalerRows = [...(publicRows ?? []).filter((row) => row.split === "train"), ...rows];
  const scaler = makeScaler(scalerRows, indices);

  const local = fitLocalCalibration(rows, scaler);
  const sharedTags = trainTagModel(tagRows, sharedTagNames, scaler);
  const tagCalibration = fitTagCalibration(tagRows, sharedTagNames, scaler, { folds, epochs: Math.min(160, epochs) });
  sharedTags.similarityMap = tagCalibration.map;

  let typeCandidate = null;
  const typeComparison = [];
  if (publicRows !== null && typeTrain.length > 0 && eligibleTypes.size >= 2) {
    const installs = [...new Set(typeTrain.map((row) => row.installId))].sort();
    for (const heldOut of installs) {
      const train = typeTrain.filter((row) => row.installId !== heldOut);
      const test = typeTrain.filter((row) => row.installId === heldOut);
      if (train.length === 0 || test.length === 0) continue;
      const candidate = trainTypeCandidate({ publicRows, contribRows: train, indices, epochs });
      const candidateScore = evaluateType(candidate.model, candidate.scaler, test);
      const baselineScore = evaluateType(shipped.model, shipped.scaler, test);
      typeComparison.push({ installId: heldOut, rows: test.length, baseline: baselineScore, candidate: candidateScore });
    }
    typeCandidate = trainTypeCandidate({ publicRows, contribRows: typeTrain, indices, epochs });
  }

  const generatedAt = rows.reduce((latest, row) =>
    String(row.sentAt) > latest ? String(row.sentAt) : latest, "1970-01-01T00:00:00.000Z");
  const manifest = publicRows === null ? null : loadManifest();
  const datasetSha = sha256(text);
  const artifact = {
    schema: "learning_model.v1",
    featureSchema: 2,
    generatedAt,
    tier: internal ? "internal" : "release",
    featureIndices: scaler.indices,
    mu: scaler.mu,
    sd: scaler.sd,
    tagModel: {
      labels: sharedTags.labels,
      W: sharedTags.W,
      b: sharedTags.b,
      temperature: sharedTags.temperature,
      similarityMap: sharedTags.similarityMap,
    },
    local: {
      typeMap: local.typeMap,
      tagMap: local.tagMap,
      minimumGroups: 2,
      minimumExamples: 3,
      strongGlobal: 0.8,
      overrideFloor: 0.8,
      strongOverrideFloor: 0.9,
      tagAcceptThreshold: internal ? 0.5 : 0.6,
    },
    provenance: {
      datasetSha256: datasetSha,
      records: rows.length,
      installs: [...new Set(rows.map((row) => row.installId))].length,
      typeRecords: typeTrain.length,
      tagRecords: tagRows.length,
      quarantinedGroups,
      floors,
      eligibleTypes: [...eligibleTypes].sort(),
      eligibleTags: [...eligibleTags].sort(),
      excludedTypes: typeStats.filter((entry) => !eligibleTypes.has(entry.label.toLowerCase()))
        .map((entry) => ({ label: entry.label, installs: entry.installs, groups: entry.groups })),
      excludedTags: tagStats.filter((entry) => !eligibleTags.has(entry.label.toLowerCase()))
        .map((entry) => ({ label: entry.label, installs: entry.installs, groups: entry.groups })),
      shippedTypeModel: {
        generatedAt: shipped.generatedAt,
        labels: shipped.labels.length,
        featureCount: shipped.featureCount,
      },
    },
  };
  const artifactText = `${JSON.stringify(artifact, null, 2)}\n`;
  const artifactSha = sha256(artifactText);

  let candidateFile = null;
  if (typeCandidate !== null) {
    candidateFile = join(out, "global_model_candidate.json");
    const modelFile = buildModelFile({
      model: typeCandidate.model,
      scaler: typeCandidate.scaler,
      generatedAt,
      manifest: manifest ?? { datasets: [] },
    });
    writeFileSync(candidateFile, `${JSON.stringify(modelFile, null, 2)}\n`, "utf8");
  }

  const tagPrecision = tagCalibration.metrics.precision;
  const summary = {
    generatedAt,
    tier: artifact.tier,
    snapshot: { file: relative(REPOSITORY, input).replaceAll("\\", "/"), sha256: datasetSha, bytes: text.length },
    stats: data.stats,
    rows: { records: rows.length, typeRecords: typeTrain.length, quarantinedGroups },
    floors,
    labels: {
      types: describeEligibility(typeStats, eligibleTypes, floors.type),
      tags: describeEligibility(tagStats, eligibleTags, floors.tag),
    },
    local: {
      typeWarm: local.typeWarm,
      tagWarm: local.tagWarm,
      samples: local.samples,
      typeMap: local.typeMap.length,
      tagMap: local.tagMap.length,
    },
    sharedTags: {
      labels: sharedTags.labels,
      folds: tagCalibration.folds,
      ...tagCalibration.metrics,
    },
    typeCandidate: typeCandidate === null ? null : {
      file: candidateFile === null ? null : relative(REPOSITORY, candidateFile).replaceAll("\\", "/"),
      labels: typeCandidate.model.labels.length,
      comparison: typeComparison,
    },
    artifact: {
      sha256: artifactSha,
      bytes: Buffer.byteLength(artifactText),
      tagLabels: sharedTags.labels.length,
      usable: tagPrecision > 0 || local.typeMap.length >= 2,
    },
  };

  mkdirSync(out, { recursive: true });
  writeFileSync(join(out, "learning_model.json"), artifactText, "utf8");
  writeFileSync(join(out, "summary.json"), `${JSON.stringify(summary, null, 2)}\n`, "utf8");

  if (doc !== null) {
    mkdirSync(resolve(doc, ".."), { recursive: true });
    writeFileSync(doc, renderReport(summary), "utf8");
  }
  if (install) {
    copyFileSync(join(out, "learning_model.json"), join(REPOSITORY, "resources", "ml", "learning_model.json"));
  }

  process.stdout.write(
    `tier ${artifact.tier}: ${rows.length} rows, ${sharedTags.labels.length} shared tag label(s), `
    + `${local.typeMap.length > 0 ? "local type map fitted" : "no local type map"}\n`
    + (typeCandidate === null ? "type candidate: not trained\n" : `type candidate: ${summary.typeCandidate.file}\n`)
    + `artifact: ${relative(REPOSITORY, join(out, "learning_model.json")).replaceAll("\\", "/")} (${artifactSha.slice(0, 12)})\n`
  );
  return 0;
}

function renderReport(summary) {
  const lines = [];
  lines.push("# User-data learning report");
  lines.push("");
  lines.push(`Generated: ${summary.generatedAt}`);
  lines.push("");
  lines.push(`- Tier: **${summary.tier}**`);
  lines.push(`- Snapshot: \`${summary.snapshot.file}\` (${summary.stats.records} rows, schema 2, sha256 ${summary.snapshot.sha256.slice(0, 16)}…)`);
  lines.push(`- Floors: type ${summary.floors.type.installs} install(s) / ${summary.floors.type.groups} groups; tag ${summary.floors.tag.installs} install(s) / ${summary.floors.tag.groups} groups`);
  lines.push(`- Quarantined audio groups with conflicting Type labels: ${summary.rows.quarantinedGroups}`);
  lines.push(`- Artifact: ${summary.artifact.bytes} bytes, sha256 ${summary.artifact.sha256}`);
  lines.push("");
  lines.push("## Type labels");
  lines.push("");
  lines.push("| Type | Records | Installs | Audio groups | Eligible | Missing |");
  lines.push("|---|---|---|---|---|---|");
  for (const entry of summary.labels.types)
    lines.push(escapeRow([entry.label, entry.records, entry.installs, entry.groups, entry.eligible ? "yes" : "no", entry.missing || "—"]));
  lines.push("");
  lines.push("## Tag labels");
  lines.push("");
  lines.push("| Tag | Records | Installs | Audio groups | Eligible | Missing |");
  lines.push("|---|---|---|---|---|---|");
  for (const entry of summary.labels.tags.slice(0, 30))
    lines.push(escapeRow([entry.label, entry.records, entry.installs, entry.groups, entry.eligible ? "yes" : "no", entry.missing || "—"]));
  lines.push("");
  lines.push("## Shared tag model, leave-one-install-out");
  lines.push("");
  lines.push("Missing tags in the export are unlabeled, not negatives; precision is measured only against confirmed positives among the top three proposals.");
  lines.push("");
  lines.push("| Proposals | Precision | Recall (rows with a hit) | Coverage | Folds |");
  lines.push("|---|---|---|---|---|");
  lines.push(escapeRow([
    summary.sharedTags.proposals,
    `${(summary.sharedTags.precision * 100).toFixed(1)}%`,
    `${(summary.sharedTags.recall * 100).toFixed(1)}%`,
    `${(summary.sharedTags.coverage * 100).toFixed(1)}%`,
    summary.sharedTags.folds,
  ]));
  lines.push("");
  lines.push("## Local adaptation, earlier groups score later groups");
  lines.push("");
  lines.push("| Metric | Value | Observations |");
  lines.push("|---|---|---|");
  lines.push(escapeRow(["Type top-1", `${(summary.local.typeWarm.top1 * 100).toFixed(1)}%`, summary.local.typeWarm.records]));
  lines.push(escapeRow(["Tag recall", `${(summary.local.tagWarm.recall * 100).toFixed(1)}%`, summary.local.tagWarm.rows]));
  lines.push("");
  lines.push(`Calibration points: type ${summary.local.samples.type}, tag ${summary.local.samples.tag}. A local label needs at least two independent audio groups and three examples before it may change a shared answer.`);
  lines.push("");
  lines.push("## Type candidate");
  lines.push("");
  if (summary.typeCandidate === null) {
    lines.push("No type candidate: the public wave was not supplied or no label met the floors.");
  } else {
    lines.push("Leave-one-install-out against the shipped model on the same held-out rows. A positive delta is the contribution-trained model.");
    lines.push("");
    lines.push("| Install | Rows | Baseline top-1 | Candidate top-1 | Baseline coverage | Candidate coverage | Baseline precision | Candidate precision |");
    lines.push("|---|---|---|---|---|---|---|---|");
    for (const entry of summary.typeCandidate.comparison)
      lines.push(escapeRow([
        entry.installId, entry.rows,
        `${(entry.baseline.top1 * 100).toFixed(1)}%`, `${(entry.candidate.top1 * 100).toFixed(1)}%`,
        `${(entry.baseline.coverage * 100).toFixed(1)}%`, `${(entry.candidate.coverage * 100).toFixed(1)}%`,
        `${(entry.baseline.precision * 100).toFixed(1)}%`, `${(entry.candidate.precision * 100).toFixed(1)}%`,
      ]));
    lines.push("");
    lines.push(`Candidate file: \`${summary.typeCandidate.file}\` (${summary.typeCandidate.labels} labels). It is not installed by this command.`);
  }
  lines.push("");
  lines.push("## Limitations");
  lines.push("");
  lines.push("- An internal artifact exercises the paths; it does not pass the release gates on its own.");
  lines.push("- A label with fewer installs or audio groups than the floors keeps the public baseline and never enters the shared artifact.");
  lines.push("- The export has no per-tag provenance: tags still travel as confirmations, so an upgraded catalog's ambiguous legacy tags are excluded locally by the evidence table and are not distinguishable in this snapshot.");
  lines.push("- Exact feature-vector groups catch copies and near-identical rows. They cannot prove byte-level identity of the historical export.");
  lines.push("");
  return lines.join("\n");
}

const invokedDirectly = process.argv[1] !== undefined
  && pathToFileURL(resolve(process.argv[1])).href === import.meta.url;
if (invokedDirectly) {
  try {
    process.exitCode = main();
  } catch (error) {
    process.stderr.write(`${error instanceof Error ? error.message : String(error)}\n`);
    process.exitCode = 2;
  }
}
