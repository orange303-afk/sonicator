import { test } from "node:test";
import assert from "node:assert/strict";
import { mkdtempSync, readFileSync, rmSync, writeFileSync, mkdirSync } from "node:fs";
import { tmpdir } from "node:os";
import { join } from "node:path";
import {
  eligibleLabels,
  fitLocalCalibration,
  labelStats,
  makeScaler,
  quarantineConflicts,
  readExport,
  tagScores,
  trainTagModel,
} from "../user-data.mjs";
import { main } from "../train-learning.mjs";

function vector(seed) {
  const out = new Array(84).fill(0.1);
  out[0] = (seed % 10) / 10;
  out[1] = ((seed * 3) % 10) / 10;
  out[12] = 0.5;
  return out;
}

function record(index, install, type, tags, groupSeed) {
  const out = {
    recordId: `00000000-0000-4000-8000-${String(index).padStart(12, "0")}`,
    installId: install,
    sentAt: `2026-11-2${groupSeed}T00:00:00.000Z`,
    appVersion: "test",
    featureSchema: 2,
    features: vector(groupSeed),
    tags: tags.map((name) => ({ name, custom: false })),
  };
  if (type !== null) {
    out.type = type;
    out.typeIsCustom = false;
  }
  return out;
}

function writeExport(dir) {
  const rows = [];
  let index = 1;
  for (const install of ["install-a", "install-b", "install-c"]) {
    for (let i = 0; i < 8; i += 1) {
      rows.push(record(index, install, i % 2 === 0 ? "kick" : "snare",
        i % 3 === 0 ? ["Bass"] : [], i));
      index += 1;
    }
  }
  // A conflicting Type on one piece of audio: the group is quarantined for Type training.
  const conflictA = record(index, "install-a", "kick", [], 4);
  rows.push(conflictA);
  const conflictB = { ...record(index + 1, "install-b", "snare", [], 4), recordId: "00000000-0000-4000-8000-000000000099" };
  rows.push(conflictB);
  const file = join(dir, "export.jsonl");
  writeFileSync(file, rows.map((row) => JSON.stringify(row)).join("\n") + "\n", "utf8");
  return file;
}

test("readExport keeps the latest record per install and skips schema 1", () => {
  const dir = mkdtempSync(join(tmpdir(), "sonicator-user-data-"));
  try {
    const file = writeExport(dir);
    const old = record(1000, "install-a", "kick", [], 1);
    const latest = { ...old, sentAt: "2026-11-28T00:00:00.000Z", type: "snare" };
    const schema1 = { ...record(1001, "install-a", "kick", [], 2), featureSchema: 1, features: new Array(14).fill(0.2) };
    writeFileSync(file, [old, latest, schema1].map((row) => JSON.stringify(row)).join("\n") + "\n", "utf8");
    const { rows, stats } = readExport(file);
    assert.equal(stats.schema1, 1);
    assert.equal(rows.length, 1);
    assert.equal(rows[0].type, "snare");
  } finally {
    rmSync(dir, { recursive: true, force: true });
  }
});

test("conflicting Type labels on one audio group are quarantined", () => {
  const rows = [
    { installId: "a", recordId: "1", group: "g", type: "kick", typeIsCustom: false, tags: [], features: vector(1), sentAt: "" },
    { installId: "b", recordId: "2", group: "g", type: "snare", typeIsCustom: false, tags: [], features: vector(1), sentAt: "" },
    { installId: "a", recordId: "3", group: "h", type: "kick", typeIsCustom: false, tags: [], features: vector(2), sentAt: "" },
  ];
  const result = quarantineConflicts(rows);
  assert.equal(result.quarantinedGroups, 1);
  assert.equal(result.rows.find((row) => row.group === "g").typeQuarantined, true);
  assert.equal(result.rows.find((row) => row.group === "h").typeQuarantined, false);
});

test("label eligibility uses independent installs and audio groups", () => {
  const rows = [
    { installId: "a", group: "g1", type: "kick", typeIsCustom: false, tags: ["Bass"] },
    { installId: "a", group: "g1", type: "kick", typeIsCustom: false, tags: ["Bass"] },
    { installId: "b", group: "g2", type: "kick", typeIsCustom: false, tags: [] },
    { installId: "c", group: "g3", type: "snare", typeIsCustom: false, tags: [] },
  ];
  const types = labelStats(rows, "type");
  const tags = labelStats(rows, "tag");
  assert.equal(eligibleLabels(types, { minInstalls: 2, minGroups: 2 }).has("kick"), true);
  assert.equal(eligibleLabels(types, { minInstalls: 3, minGroups: 2 }).has("kick"), false);
  assert.equal(eligibleLabels(tags, { minInstalls: 1, minGroups: 1 }).has("bass"), true);
});

test("local calibration maps a cosine to the precision it carried", () => {
  const rows = [];
  let index = 1;
  for (const install of ["a", "b", "c"]) {
    for (let i = 0; i < 8; i += 1) {
      rows.push({
        recordId: `r${index}`,
        installId: install,
        sentAt: `2026-11-${String(20 + (i % 6)).padStart(2, "0")}T00:00:00.000Z`,
        group: `g${i % 6}`,
        type: i % 2 === 0 ? "kick" : "snare",
        typeIsCustom: false,
        typeQuarantined: false,
        tags: i % 4 === 0 ? ["Bass"] : [],
        features: vector(i % 6),
      });
      index += 1;
    }
  }
  const scaler = makeScaler(rows, Array.from({ length: 84 }, (_, i) => i));
  const local = fitLocalCalibration(rows, scaler);
  assert.ok(local.typeMap.length >= 2);
  assert.ok(local.tagMap.length >= 2);
  assert.ok(local.typeWarm.records > 0);
});

test("the shared tag model trains only on the eligible vocabulary", () => {
  const rows = [];
  let index = 1;
  for (const install of ["a", "b", "c"]) {
    for (let i = 0; i < 10; i += 1) {
      rows.push({
        recordId: `r${index}`,
        installId: install,
        group: `g${install}${i}`,
        type: i % 2 === 0 ? "kick" : "snare",
        typeIsCustom: false,
        typeQuarantined: false,
        tags: i % 3 === 0 ? ["Bass"] : [],
        features: vector(i),
      });
      index += 1;
    }
  }
  const scaler = makeScaler(rows, Array.from({ length: 84 }, (_, i) => i));
  const model = trainTagModel(rows, new Set(["Bass"]), scaler, { epochs: 40 });
  assert.deepEqual(model.labels, ["Bass"]);
  const scored = tagScores(model, scaler, vector(0));
  assert.ok(scored.length === 1);
  assert.ok(scored[0].probability > 0 && scored[0].probability < 1);
});

test("train-learning writes a valid, reproducible artifact and report", () => {
  const dir = mkdtempSync(join(tmpdir(), "sonicator-learning-"));
  const out = join(dir, "out");
  mkdirSync(out, { recursive: true });
  try {
    const file = writeExport(dir);
    assert.equal(main(["--in", file, "--out", out, "--internal"]), 0);
    const first = readFileSync(join(out, "learning_model.json"), "utf8");
    const artifact = JSON.parse(first);
    assert.equal(artifact.schema, "learning_model.v1");
    assert.equal(artifact.featureSchema, 2);
    assert.ok(artifact.featureIndices.length > 0);
    assert.ok(artifact.local.typeMap.length >= 2);
    assert.ok(artifact.tagModel.labels.includes("Bass"));
    assert.equal(artifact.provenance.quarantinedGroups, 1);

    assert.equal(main(["--in", file, "--out", out, "--internal"]), 0);
    assert.equal(readFileSync(join(out, "learning_model.json"), "utf8"), first);
  } finally {
    rmSync(dir, { recursive: true, force: true });
  }
});
