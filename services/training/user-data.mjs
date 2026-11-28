// Shared helpers for the user-data learning stage. Every score here is a stated precision: a raw
// local cosine is mapped through grouped validation before it may be compared with the shared
// model. Rows are deduplicated by (install, recordId), copies of the same audio are one group, and
// a group with conflicting Type labels is quarantined instead of teaching two answers.

import { createHash } from "node:crypto";
import { readFileSync } from "node:fs";
import { validateRecord } from "./lib.mjs";
import { applyMap, isotonicMap } from "./v2/calibration.mjs";
import { fitScaler, transform } from "./v2/features.mjs";
import { STANDARD_TAGS } from "./standard.mjs";

export const DIMENSIONS = 84;
export const QUANTIZE = 10_000;

export function sha256(text) {
  return createHash("sha256").update(text).digest("hex");
}

function vectorKey(features) {
  let text = "";
  for (const value of features) text += `${Math.round(value * QUANTIZE)},`;
  return sha256(text).slice(0, 32);
}

function tagNamesOf(record) {
  return [...new Set((record.tags ?? [])
    .map((tag) => (typeof tag === "string" ? tag : tag?.name))
    .map((name) => (typeof name === "string" ? name.trim() : ""))
    .filter((name) => name.length > 0))];
}

export function readExport(file) {
  const text = readFileSync(file, "utf8");
  const lines = text.split("\n").filter((line) => line.trim().length > 0);
  const latest = new Map();
  let schema1 = 0;
  let malformed = 0;
  let withdrawn = 0;
  lines.forEach((line, index) => {
    let record;
    try {
      record = JSON.parse(line);
      validateRecord(record, `${file}: line ${index + 1}`);
    } catch {
      malformed += 1;
      return;
    }
    if (record.featureSchema !== 2) {
      schema1 += 1;
      return;
    }
    if (record.withdrawn === true) {
      withdrawn += 1;
      return;
    }
    const key = `${record.installId}\u0000${record.recordId}`;
    const previous = latest.get(key);
    const stamp = String(record.sentAt ?? "");
    if (previous === undefined || stamp >= previous.stamp) latest.set(key, { record, stamp });
  });
  const rows = [];
  for (const { record } of latest.values()) {
    const type = typeof record.type === "string" ? record.type.trim().toLowerCase() : "";
    rows.push({
      recordId: record.recordId,
      installId: record.installId,
      sentAt: String(record.sentAt ?? ""),
      appVersion: String(record.appVersion ?? ""),
      type,
      typeIsCustom: record.typeIsCustom === true,
      tags: tagNamesOf(record),
      features: Array.isArray(record.features) ? record.features.map(Number) : [],
      group: vectorKey(record.features ?? []),
    });
  }
  rows.sort((a, b) => a.installId.localeCompare(b.installId) || a.recordId.localeCompare(b.recordId));
  return { rows, stats: { lines: lines.length, schema1, malformed, withdrawn, records: rows.length } };
}

// A group is one piece of audio. Two different Type labels on the same group cannot both be true,
// so neither is used for shared Type training; the rows stay available for tag evidence.
export function quarantineConflicts(rows) {
  const labelsByGroup = new Map();
  for (const row of rows) {
    if (!row.type || row.typeIsCustom) continue;
    const entry = labelsByGroup.get(row.group) ?? new Set();
    entry.add(row.type);
    labelsByGroup.set(row.group, entry);
  }
  const quarantined = new Set();
  for (const [group, labels] of labelsByGroup)
    if (labels.size > 1) quarantined.add(group);
  return {
    rows: rows.map((row) => ({ ...row, typeQuarantined: quarantined.has(row.group) })),
    quarantinedGroups: quarantined.size,
  };
}

export function labelStats(rows, kind) {
  const labels = new Map();
  for (const row of rows) {
    const names = kind === "type" ? (row.type ? [row.type] : []) : row.tags;
    const seen = new Set();
    for (const name of names) {
      const key = name.toLowerCase();
      if (seen.has(key)) continue;
      seen.add(key);
      const entry = labels.get(key) ?? {
        label: name,
        records: 0,
        installs: new Set(),
        groups: new Set(),
        custom: kind === "type" ? row.typeIsCustom === true : !STANDARD_TAGS.some((tag) => tag.toLowerCase() === key),
      };
      entry.records += 1;
      entry.installs.add(row.installId);
      entry.groups.add(row.group);
      labels.set(key, entry);
    }
  }
  return [...labels.values()]
    .map((entry) => ({
      label: entry.label,
      records: entry.records,
      installs: entry.installs.size,
      groups: entry.groups.size,
      custom: entry.custom,
    }))
    .sort((a, b) => b.installs - a.installs || b.records - a.records || a.label.localeCompare(b.label));
}

export function eligibleLabels(stats, { minInstalls, minGroups }) {
  return new Set(stats
    .filter((entry) => entry.installs >= minInstalls && entry.groups >= minGroups)
    .map((entry) => entry.label.toLowerCase()));
}

export function makeScaler(rows, indices) {
  return fitScaler(rows, indices);
}

// Earlier confirmations of an install are the history; later groups are the queries. A copy of a
// query never sits in its own history because history is chosen by group, not by row order.
export function warmSplit(rows) {
  const byInstall = new Map();
  for (const row of rows) {
    const list = byInstall.get(row.installId) ?? [];
    list.push(row);
    byInstall.set(row.installId, list);
  }
  const history = [];
  const queries = [];
  for (const list of byInstall.values()) {
    const ordered = [...list].sort((a, b) =>
      String(a.sentAt).localeCompare(String(b.sentAt)) || a.recordId.localeCompare(b.recordId));
    const groups = [...new Set(ordered.map((row) => row.group))].sort();
    const cut = new Set(groups.slice(0, Math.max(1, Math.floor(groups.length / 2))));
    for (const row of ordered) {
      if (cut.has(row.group)) history.push(row);
      else queries.push(row);
    }
  }
  return { history, queries };
}

function standardisedRows(rows, scaler) {
  return rows.map((row) => ({ row, vector: transform(scaler, row.features) }));
}

function cosine(a, b) {
  let dot = 0, na = 0, nb = 0;
  for (let i = 0; i < a.length; i += 1) {
    dot += a[i] * b[i];
    na += a[i] * a[i];
    nb += b[i] * b[i];
  }
  return na <= 0 || nb <= 0 ? 0 : Math.max(0, Math.min(1, dot / (Math.sqrt(na) * Math.sqrt(nb))));
}

// Local type precision as the app will see it: nearest confirmed label from earlier groups, with
// the query's own group and an identical vector removed. The result is the isotonic map plus the
// counts the report needs. History is bounded to a few groups per label so the pass stays linear in
// the number of queries, not quadratic in the size of a library.
export function fitLocalCalibration(rows, scaler, { perLabel = 8 } = {}) {
  const { history, queries } = warmSplit(rows);
  const typeSamples = [];
  const tagSamples = [];
  const typeHits = { correct: 0, total: 0 };
  const tagHits = { correct: 0, proposed: 0, rows: 0, rowsWithHit: 0 };

  const bounded = (items) => {
    const byGroup = new Map();
    for (const item of items)
      if (!byGroup.has(item.row.group)) byGroup.set(item.row.group, item);
    const groups = [...byGroup.keys()].sort();
    if (groups.length <= perLabel) return groups.map((group) => byGroup.get(group));
    const step = groups.length / perLabel;
    const out = [];
    for (let i = 0; i < perLabel; i += 1) out.push(byGroup.get(groups[Math.floor(i * step)]));
    return out;
  };

  const installTypes = new Map();
  const installTags = new Map();
  for (const item of standardisedRows(history, scaler)) {
    if (!item.row.type || item.row.typeIsCustom || item.row.typeQuarantined) continue;
    const key = item.row.type.toLowerCase();
    let byLabel = installTypes.get(item.row.installId);
    if (byLabel === undefined) { byLabel = new Map(); installTypes.set(item.row.installId, byLabel); }
    const list = byLabel.get(key) ?? [];
    list.push(item);
    byLabel.set(key, list);
  }
  for (const item of standardisedRows(history, scaler)) {
    for (const tag of item.row.tags) {
      const key = tag.toLowerCase();
      let byLabel = installTags.get(item.row.installId);
      if (byLabel === undefined) { byLabel = new Map(); installTags.set(item.row.installId, byLabel); }
      const list = byLabel.get(key) ?? [];
      list.push(item);
      byLabel.set(key, list);
    }
  }
  for (const byLabel of installTypes.values())
    for (const [key, list] of byLabel) byLabel.set(key, bounded(list));
  for (const byLabel of installTags.values())
    for (const [key, list] of byLabel) byLabel.set(key, bounded(list));

  for (const item of standardisedRows(queries, scaler)) {
    const queryGroup = item.row.group;
    const types = installTypes.get(item.row.installId) ?? new Map();
    const tags = installTags.get(item.row.installId) ?? new Map();
    let bestType = null;
    for (const [label, list] of types) {
      let best = 0;
      for (const candidate of list)
        if (candidate.row.group !== queryGroup) best = Math.max(best, cosine(item.vector, candidate.vector));
      if (best > 0 && (bestType === null || best > bestType.score)) bestType = { label, score: best };
    }
    if (bestType !== null && item.row.type && !item.row.typeIsCustom && !item.row.typeQuarantined) {
      typeSamples.push({ x: bestType.score, hit: bestType.label === item.row.type.toLowerCase() ? 1 : 0 });
      typeHits.total += 1;
      if (bestType.label === item.row.type.toLowerCase()) typeHits.correct += 1;
    }

    const truth = new Set(item.row.tags.map((tag) => tag.toLowerCase()));
    if (truth.size > 0) {
      tagHits.rows += 1;
      let rowHit = false;
      for (const [label, list] of tags) {
        let best = 0;
        for (const candidate of list)
          if (candidate.row.group !== queryGroup) best = Math.max(best, cosine(item.vector, candidate.vector));
        if (best <= 0) continue;
        tagSamples.push({ x: best, hit: truth.has(label) ? 1 : 0 });
        tagHits.proposed += 1;
        if (truth.has(label)) { tagHits.correct += 1; rowHit = true; }
      }
      if (rowHit) tagHits.rowsWithHit += 1;
    }
  }

  return {
    typeMap: isotonicMap(typeSamples),
    tagMap: isotonicMap(tagSamples),
    typeWarm: {
      records: typeHits.total,
      top1: typeHits.total === 0 ? 0 : typeHits.correct / typeHits.total,
    },
    tagWarm: {
      rows: tagHits.rows,
      recall: tagHits.rows === 0 ? 0 : tagHits.rowsWithHit / tagHits.rows,
    },
    samples: { type: typeSamples.length, tag: tagSamples.length },
  };
}

function sigmoid(value) {
  if (value < -40) return 0;
  if (value > 40) return 1;
  return 1 / (1 + Math.exp(-value));
}

function trainLogistic(X, y, weights, { epochs = 220, l2 = 1e-3, lr = 0.05 } = {}) {
  const dimensions = X[0]?.length ?? 0;
  const w = new Array(dimensions).fill(0);
  let b = 0;
  const mW = new Array(dimensions).fill(0), vW = new Array(dimensions).fill(0);
  let mB = 0, vB = 0;
  const beta1 = 0.9, beta2 = 0.999, eps = 1e-8;
  for (let epoch = 1; epoch <= epochs; epoch += 1) {
    const gradW = new Array(dimensions).fill(0);
    let gradB = 0;
    for (let i = 0; i < X.length; i += 1) {
      let logit = b;
      for (let j = 0; j < dimensions; j += 1) logit += w[j] * X[i][j];
      const delta = (sigmoid(logit) - y[i]) * weights[i];
      gradB += delta;
      for (let j = 0; j < dimensions; j += 1) gradW[j] += delta * X[i][j];
    }
    const c1 = 1 - Math.pow(beta1, epoch), c2 = 1 - Math.pow(beta2, epoch);
    for (let j = 0; j < dimensions; j += 1) {
      gradW[j] += l2 * w[j];
      mW[j] = beta1 * mW[j] + (1 - beta1) * gradW[j];
      vW[j] = beta2 * vW[j] + (1 - beta2) * gradW[j] * gradW[j];
      w[j] -= lr * (mW[j] / c1) / (Math.sqrt(vW[j] / c2) + eps);
    }
    mB = beta1 * mB + (1 - beta1) * gradB;
    vB = beta2 * vB + (1 - beta2) * gradB * gradB;
    b -= lr * (mB / c1) / (Math.sqrt(vB / c2) + eps);
  }
  return { w, b };
}

function deterministicSubset(rows, limit) {
  if (rows.length <= limit) return rows;
  const step = rows.length / limit;
  const out = [];
  for (let i = 0; i < limit; i += 1) out.push(rows[Math.floor(i * step)]);
  return out;
}

export function trainTagModel(rows, labels, scaler, { epochs = 220 } = {}) {
  const indexed = standardisedRows(rows, scaler);
  const resultLabels = [];
  const W = [];
  const b = [];
  for (const label of [...labels].sort()) {
    const key = label.toLowerCase();
    const members = indexed
      .filter((item) => item.row.tags.some((tag) => tag.toLowerCase() === key))
      .sort((a, b2) => a.row.group.localeCompare(b2.row.group) || a.row.recordId.localeCompare(b2.row.recordId));
    if (members.length === 0) continue;
    const unlabeled = indexed
      .filter((item) => !item.row.tags.some((tag) => tag.toLowerCase() === key))
      .sort((a, b2) => a.row.group.localeCompare(b2.row.group) || a.row.recordId.localeCompare(b2.row.recordId));
    if (unlabeled.length === 0) continue;
    const negatives = deterministicSubset(unlabeled, Math.min(6000, Math.max(200, members.length * 20)));
    const X = [...members, ...negatives].map((item) => Array.from(item.vector));
    // Missing tags are unlabeled, not negative: the soft target keeps a confident omission from
    // teaching the model that the tag is absent.
    const y = [...members.map(() => 1), ...negatives.map(() => 0.1)];
    const positiveWeight = 0.5 / Math.max(1, members.length);
    const negativeWeight = 0.5 / Math.max(1, negatives.length);
    const weights = [...members.map(() => positiveWeight), ...negatives.map(() => negativeWeight)];
    const { w, b: bias } = trainLogistic(X, y, weights, { epochs });
    resultLabels.push(label);
    W.push(w.map((value) => Math.round(value * 1e6) / 1e6));
    b.push(Math.round(bias * 1e6) / 1e6);
  }
  return { labels: resultLabels, W, b, temperature: 1, similarityMap: [] };
}

export function tagScores(model, scaler, features) {
  const vector = transform(scaler, features);
  const scores = model.labels.map((label, index) => {
    let logit = model.b[index];
    for (let j = 0; j < vector.length; j += 1) logit += model.W[index][j] * vector[j];
    return { label, probability: sigmoid(logit / (model.temperature ?? 1)) };
  });
  return scores.sort((a, b) => b.probability - a.probability || a.label.localeCompare(b.label));
}

// Held-out install predictions: every score used for calibration comes from a model that never saw
// that install. Missing tags stay unlabeled, so precision is measured only against confirmed
// positives and the report says so.
export function fitTagCalibration(rows, labels, scaler, { folds = 4, epochs = 140 } = {}) {
  const installs = [...new Set(rows.map((row) => row.installId))].sort();
  const samples = [];
  const metrics = { proposals: 0, correct: 0, rows: 0, rowsWithHit: 0, covered: 0 };
  if (installs.length < 2) {
    return { map: isotonicMap([]), metrics, folds: 0 };
  }
  for (let fold = 0; fold < Math.min(folds, installs.length); fold += 1) {
    const heldOut = installs[fold % installs.length];
    const train = rows.filter((row) => row.installId !== heldOut);
    const test = rows.filter((row) => row.installId === heldOut);
    if (train.length === 0 || test.length === 0) continue;
    const model = trainTagModel(train, labels, scaler, { epochs });
    for (const row of test) {
      const truth = new Set(row.tags.map((tag) => tag.toLowerCase()));
      const predicted = tagScores(model, scaler, row.features)
        .filter((entry) => entry.probability >= 0.5)
        .slice(0, 3);
      if (predicted.length > 0) metrics.covered += 1;
      let rowHit = false;
      for (const entry of predicted) {
        samples.push({ x: entry.probability, hit: truth.has(entry.label.toLowerCase()) ? 1 : 0 });
        metrics.proposals += 1;
        if (truth.has(entry.label.toLowerCase())) { metrics.correct += 1; rowHit = true; }
      }
      if (truth.size > 0) {
        metrics.rows += 1;
        if (rowHit) metrics.rowsWithHit += 1;
      }
    }
  }
  return {
    map: isotonicMap(samples),
    folds: Math.min(folds, installs.length),
    metrics: {
      ...metrics,
      precision: metrics.proposals === 0 ? 0 : metrics.correct / metrics.proposals,
      recall: metrics.rows === 0 ? 0 : metrics.rowsWithHit / metrics.rows,
      coverage: rows.length === 0 ? 0 : metrics.covered / rows.length,
    },
  };
}

export function applyTagMap(map, probability) {
  return map.length >= 2 ? applyMap(map, probability) : probability;
}
