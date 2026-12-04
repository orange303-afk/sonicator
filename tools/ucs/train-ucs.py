"""Trains the UCS acoustic head on FSD50K features and writes resources/ucs/ucs_model.json.

Run from the repository root:
    python tools/ucs/train-ucs.py [--out resources/ucs/ucs_model.json]

Features come from services/training/out/wave1 (fsd50k-{train,val,test}.features.jsonl) joined to
the clip labels in clips.jsonl. The model is one-vs-rest logistic regression over the 84 schema-2
features; a class is shipped only when its precision on the eval split clears the gate.
"""
import argparse
import json
import math
import sys
import os

import numpy as np

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), '..', '..'))
WAVE1 = os.path.join(ROOT, 'services', 'training', 'out', 'wave1')
MAP_PATH = os.path.join(ROOT, 'tools', 'ucs', 'fsd50k-map.json')
MIN_PRECISION = 0.55
MIN_SUPPORT = 25
THRESHOLD = 0.5


def load_clips():
    clips = {}
    with open(os.path.join(WAVE1, 'clips.jsonl'), encoding='utf-8') as f:
        for line in f:
            row = json.loads(line)
            if row['source'] != 'fsd50k':
                continue
            clips[row['clipId']] = row
    return clips


def load_split(split):
    rows = []
    path = os.path.join(WAVE1, f'fsd50k-{split}.features.jsonl')
    with open(path, encoding='utf-8') as f:
        for line in f:
            row = json.loads(line)
            # The feature line names the linked file; the clip id is the file stem.
            clip_id = os.path.splitext(os.path.basename(row.get('path', '')))[0].split('-')[-1]
            rows.append((clip_id, row['features']))
    return rows


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('--out', default=os.path.join(ROOT, 'resources', 'ucs', 'ucs_model.json'))
    parser.add_argument('--report', default=os.path.join(ROOT, 'docs', 'UCS_MODEL_REPORT.md'))
    args = parser.parse_args()

    mapping = json.load(open(MAP_PATH, encoding='utf-8'))['map']
    label_cat = mapping
    classes = sorted(set(label_cat.values()))
    index = {cat: i for i, cat in enumerate(classes)}
    clips = load_clips()

    def build(split):
        X, Y, ids = [], [], []
        for clip_id, features in load_split(split):
            clip = clips.get(clip_id)
            if clip is None:
                continue
            labels = clip.get('extras', {}).get('labels', [])
            cats = {index[label_cat[l]] for l in labels if l in label_cat}
            if not cats:
                continue
            target = np.zeros(len(classes), dtype=np.float32)
            for c in cats:
                target[c] = 1.0
            X.append(features)
            Y.append(target)
            ids.append(clip_id)
        return np.asarray(X, dtype=np.float64), np.asarray(Y, dtype=np.float64)

    Xtr, Ytr = build('train')
    Xva, Yva = build('val')
    Xte, Yte = build('test')
    print('rows train/val/test:', len(Xtr), len(Xva), len(Xte), 'classes:', len(classes))

    mu = Xtr.mean(axis=0)
    sd = Xtr.std(axis=0)
    sd[sd < 1e-6] = 1.0
    Ztr = (Xtr - mu) / sd
    Zva = (Xva - mu) / sd
    Zte = (Xte - mu) / sd

    # One-vs-rest logistic regression, full-batch gradient descent. Only ~25k rows and 63 classes,
    # so a plain loop is enough and keeps the tool dependency-free apart from numpy.
    n, d = Ztr.shape
    k = len(classes)
    W = np.zeros((k, d))
    b = np.zeros(k)
    lr = 0.35
    l2 = 1e-3
    for epoch in range(400):
        logits = Ztr @ W.T + b
        probs = 1.0 / (1.0 + np.exp(-np.clip(logits, -30, 30)))
        error = probs - Ytr
        gradW = (error.T @ Ztr) / n + l2 * W
        gradb = error.mean(axis=0)
        W -= lr * gradW
        b -= lr * gradb
        if epoch % 50 == 0:
            loss = -np.mean(Ytr * np.log(probs + 1e-9) + (1 - Ytr) * np.log(1 - probs + 1e-9))
            print(f'epoch {epoch:3d} loss {loss:.4f}')

    def scores(Z):
        return 1.0 / (1.0 + np.exp(-np.clip(Z @ W.T + b, -30, 30)))

    pva = scores(Zva)
    pte = scores(Zte)

    # Ship a class only when its own thresholded predictions clear the precision gate on clips the
    # model never saw. Multi-label clips are normal here: a bark clip also carries Animal, so a
    # per-class decision is the right unit, not the argmax over everything.
    kept = []
    report = []
    for c in range(k):
        selected = pte[:, c] >= THRESHOLD
        support = int(selected.sum())
        if support == 0:
            report.append((classes[c], 0, 0.0, 0.0))
            continue
        precision = float((Yte[selected, c] >= 0.5).mean())
        recall_den = int((Yte[:, c] >= 0.5).sum())
        recall = float((Yte[selected, c] >= 0.5).sum() / recall_den) if recall_den else 0.0
        report.append((classes[c], support, precision, recall))
        if support >= MIN_SUPPORT and precision >= MIN_PRECISION:
            kept.append(c)

    kept.sort(key=lambda c: classes[c])
    print('kept classes:', len(kept), 'of', k)
    for c in kept:
        entry = next(r for r in report if r[0] == classes[c])
        print(f'  {entry[0]:10s} support {entry[1]:5d} precision {entry[2]:.3f}')

    output = {
        'schema': 'ucs_model.v1',
        'source': 'FSD50K (Fonseca et al., 2022), dev.train/dev.val -> eval',
        'featureSchema': 2,
        'dimensions': int(d),
        'mu': [float(v) for v in mu],
        'sd': [float(v) for v in sd],
        'labels': [classes[c] for c in kept],
        'W': [[float(v) for v in W[c]] for c in kept],
        'b': [float(b[c]) for c in kept],
        'threshold': THRESHOLD,
        'provenance': {
            'trainRows': int(len(Xtr)),
            'valRows': int(len(Xva)),
            'testRows': int(len(Xte)),
            'classes': len(classes),
            'kept': len(kept),
            'minPrecision': MIN_PRECISION,
            'minSupport': MIN_SUPPORT,
        },
    }
    with open(args.out, 'w', encoding='utf-8') as f:
        json.dump(output, f, ensure_ascii=False, separators=(',', ':'))
    print('wrote', args.out, os.path.getsize(args.out), 'bytes')

    lines = ['# UCS acoustic model (FSD50K)', '',
             f'Rows: train {len(Xtr)}, val {len(Xva)}, eval {len(Xte)}; classes mapped: {k}; '
             f'shipped: {len(kept)} (precision >= {MIN_PRECISION}, support >= {MIN_SUPPORT} on eval).', '',
             '| CatID | eval support | precision | recall |', '|---|---:|---:|---:|']
    for cat, support, precision, recall in report:
        if cat in {classes[c] for c in kept}:
            lines.append(f'| `{cat}` | {support} | {precision:.3f} | {recall:.3f} |')
    with open(args.report, 'w', encoding='utf-8') as f:
        f.write('\n'.join(lines) + '\n')
    print('wrote', args.report)


if __name__ == '__main__':
    sys.exit(main())
