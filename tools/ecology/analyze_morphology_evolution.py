#!/usr/bin/env python3
"""Statistics for the body-plan evolution experiment.

Reads tools/ecology/morphology_evolution outputs (seed{K}_{selection,neutral}.json)
and prints the pass/fail evidence used in
documentation/simulation/morphology_evolution_results.md:

- trait-mean trajectories, and whether SELECTION departs from the NEUTRAL seed spread;
- Lande-Arnold selection gradients (relative offspring count regressed on
  standardised traits) over 300 s windows;
- a Price-equation split of each window's mean change into selection
  differential and transmission (mutation, recombination, inheritance bias);
- habitat associations; surviving body-plan clusters; population survival.

Usage: analyze_morphology_evolution.py DATA_DIR [--csv OUT.csv]
"""
import json
import math
import sys
from collections import Counter
from pathlib import Path

import numpy as np

TRAITS = ["hip_height", "leg_pairs", "segments", "log_mass", "armour", "neck", "tail", "mouth"]
WINDOW_S = 300


def trait(row, name):
    body = row["body"]
    return math.log(body["mass"]) if name == "log_mass" else float(body[name])


def load(data_dir):
    runs = {}
    for path in sorted(Path(data_dir).glob("seed*_*.json")):
        run = json.loads(path.read_text())
        runs[(run["seed"], run["condition"])] = run
    return runs


def alive_times(run):
    return sorted(int(t) for t in run["alive_at"])


def mean_traits(run, t):
    rows = [run["creatures"][str(i)] for i in run["alive_at"][str(t)]]
    if not rows:
        return None
    return {name: float(np.mean([trait(r, name) for r in rows])) for name in TRAITS}


def offspring_counts(run):
    """Children per parent stable id, keyed by birth time."""
    births = []
    for row in run["creatures"].values():
        for parent in row["parents"]:
            births.append((parent, row["first_seen"]))
    return births


def window_stats(run):
    births = offspring_counts(run)
    times = alive_times(run)
    gradients, differentials, observed = [], [], []
    for t0 in times:
        t1 = t0 + WINDOW_S
        if str(t1) not in run["alive_at"]:
            continue
        ids = run["alive_at"][str(t0)]
        m0, m1 = mean_traits(run, t0), mean_traits(run, t1)
        if len(ids) < 12 or m0 is None or m1 is None:
            continue
        counts = Counter(p for p, t in births if t0 <= t < t1)
        w = np.array([counts.get(int(i), 0) for i in ids], dtype=float)
        if w.mean() <= 0:
            continue
        w_rel = w / w.mean()
        z = np.array([[trait(run["creatures"][str(i)], n) for n in TRAITS] for i in ids])
        sd = z.std(axis=0)
        keep = sd > 1e-9
        zs = np.zeros_like(z)
        zs[:, keep] = (z[:, keep] - z[:, keep].mean(axis=0)) / sd[keep]
        x = np.column_stack([np.ones(len(ids)), zs[:, keep]])
        beta_kept, *_ = np.linalg.lstsq(x, w_rel, rcond=None)
        beta = np.full(len(TRAITS), np.nan)
        beta[keep] = beta_kept[1:]
        gradients.append((len(ids), beta))
        # Price: mean change = Cov(w_rel, z) + transmission.
        differentials.append(np.array([np.cov(w_rel, z[:, k], bias=True)[0, 1] for k in range(len(TRAITS))]))
        observed.append(np.array([m1[n] - m0[n] for n in TRAITS]))
    return gradients, differentials, observed


def pooled_gradient(gradients):
    if not gradients:
        return np.full(len(TRAITS), np.nan)
    weights = np.array([n for n, _ in gradients], dtype=float)
    betas = np.array([b for _, b in gradients])
    out = []
    for k in range(len(TRAITS)):
        mask = ~np.isnan(betas[:, k])
        out.append(np.average(betas[mask, k], weights=weights[mask]) if mask.any() else np.nan)
    return np.array(out)


def pearson(xs, ys):
    if len(xs) < 5 or np.std(xs) == 0 or np.std(ys) == 0:
        return float("nan")
    return float(np.corrcoef(xs, ys)[0, 1])


def cluster_key(row):
    body = row["body"]
    pairs = min(int(body["leg_pairs"]), 3)
    hip = body["hip_height"]
    hip_class = 0 if hip < 0.2 else (1 if hip < 0.45 else 2)
    return (pairs, hip_class if pairs else 0)


def main():
    data_dir = sys.argv[1]
    runs = load(data_dir)
    seeds = sorted({s for s, _ in runs})
    conditions = ["SELECTION", "NEUTRAL"]
    print(f"runs: {len(runs)} seeds: {seeds}\n")

    print("## Population (creatures alive)\n")
    print("| Seed | Condition | 1 min | 10 min | 20 min | 30 min | creatures seen | max generation |")
    print("|---:|---|---:|---:|---:|---:|---:|---:|")
    survived = Counter()
    for s in seeds:
        for c in conditions:
            run = runs[(s, c)]
            pop = {int(round(p["t"])): p["creatures"] for p in run["population"]}
            final = pop.get(max(pop), 0)
            survived[c] += final > 0
            gens = max(r["generation"] for r in run["creatures"].values())
            print(f"| {s} | {c} | {pop.get(60, 0)} | {pop.get(600, 0)} | {pop.get(1200, 0)} | {final} | "
                  f"{len(run['creatures'])} | {gens} |")
    print(f"\nSurvived to the end: SELECTION {survived['SELECTION']}/{len(seeds)}, "
          f"NEUTRAL {survived['NEUTRAL']}/{len(seeds)}\n")

    # Trait change from the first sample (60 s) to the last populated sample.
    deltas = {c: {} for c in conditions}
    for (s, c), run in runs.items():
        times = [t for t in alive_times(run) if run["alive_at"][str(t)]]
        start, end = mean_traits(run, times[0]), mean_traits(run, times[-1])
        assert start is not None and end is not None
        deltas[c][s] = {n: end[n] - start[n] for n in TRAITS}

    print("## Trait-mean change, 1 min to end\n")
    print("| Trait | NEUTRAL mean ± sd | SELECTION per seed | Seeds outside NEUTRAL spread |")
    print("|---|---|---|---:|")
    departures = {}
    for n in TRAITS:
        neutral = np.array([deltas["NEUTRAL"][s][n] for s in seeds])
        m, sd = neutral.mean(), neutral.std(ddof=1)
        lo, hi = neutral.min(), neutral.max()
        sel = [deltas["SELECTION"][s][n] for s in seeds]
        outside = sum(1 for d in sel if (d < lo or d > hi) and abs(d - m) > 2 * sd)
        departures[n] = outside
        print(f"| {n} | {m:+.4f} ± {sd:.4f} | {' '.join(f'{d:+.4f}' for d in sel)} | {outside}/{len(seeds)} |")

    print("\n## Lande-Arnold selection gradients (pooled over 300 s windows)\n")
    print("| Trait | " + " | ".join(f"SEL s{s}" for s in seeds) + " | " +
          " | ".join(f"NEU s{s}" for s in seeds) + " | SEL same sign |")
    print("|---|" + "---:|" * (2 * len(seeds) + 1))
    pooled = {}
    price = {}
    for (s, c), run in runs.items():
        g, d, o = window_stats(run)
        pooled[(s, c)] = pooled_gradient(g)
        price[(s, c)] = (np.sum(d, axis=0) if d else np.zeros(len(TRAITS)),
                         np.sum(o, axis=0) if o else np.zeros(len(TRAITS)), len(g))
    consistent = {}
    for k, n in enumerate(TRAITS):
        sel = [pooled[(s, "SELECTION")][k] for s in seeds]
        neu = [pooled[(s, "NEUTRAL")][k] for s in seeds]
        signs = [np.sign(v) for v in sel if not np.isnan(v)]
        same = max(signs.count(1.0), signs.count(-1.0)) if signs else 0
        consistent[n] = same
        print(f"| {n} | " + " | ".join(f"{v:+.3f}" for v in sel) + " | " +
              " | ".join(f"{v:+.3f}" for v in neu) + f" | {same}/{len(seeds)} |")

    print("\n## Price split of summed window changes (selection differential + transmission)\n")
    print("| Seed | Condition | Windows | " + " | ".join(f"{n}: S / T" for n in ("hip_height", "leg_pairs", "log_mass", "armour")) + " |")
    print("|---:|---|---:|" + "---|" * 4)
    for s in seeds:
        for c in conditions:
            S, O, windows = price[(s, c)]
            cells = []
            for n in ("hip_height", "leg_pairs", "log_mass", "armour"):
                k = TRAITS.index(n)
                cells.append(f"{S[k]:+.3f} / {O[k] - S[k]:+.3f}")
            print(f"| {s} | {c} | {windows} | " + " | ".join(cells) + " |")

    print("\n## Habitat association (creatures observed >= 20 s)\n")
    print("| Seed | Condition | r(hip height, water time) | r(swim form, water time) | r(tipping ratio, mean slope) | n |")
    print("|---:|---|---:|---:|---:|---:|")
    habitat = {c: [] for c in conditions}
    for s in seeds:
        for c in conditions:
            rows = [r for r in runs[(s, c)]["creatures"].values() if r["observed_s"] >= 20]
            hip = [r["body"]["hip_height"] for r in rows]
            swim = [r["body"]["swim_form"] for r in rows]
            tip = [r["body"]["tipping_ratio"] for r in rows]
            water = [r["water_fraction"] for r in rows]
            slope = [r["mean_slope_deg"] for r in rows]
            r_hip, r_swim, r_tip = pearson(hip, water), pearson(swim, water), pearson(tip, slope)
            habitat[c].append((r_hip, r_swim))
            print(f"| {s} | {c} | {r_hip:+.3f} | {r_swim:+.3f} | {r_tip:+.3f} | {len(rows)} |")

    print("\n## Body-plan clusters at the end (leg-pair class x hip class, >= 3 members)\n")
    print("| Seed | Condition | Clusters | Composition |")
    print("|---:|---|---:|---|")
    clusters = {}
    for s in seeds:
        for c in conditions:
            run = runs[(s, c)]
            times = [t for t in alive_times(run) if run["alive_at"][str(t)]]
            members = Counter(cluster_key(run["creatures"][str(i)]) for i in run["alive_at"][str(times[-1])])
            big = {k: v for k, v in members.items() if v >= 3}
            clusters[(s, c)] = len(big)
            comp = ", ".join(f"{k[0]}p/h{k[1]}:{v}" for k, v in sorted(big.items()))
            print(f"| {s} | {c} | {len(big)} | {comp} |")

    print("\n## Timing (10 runs in parallel on one machine; relative only)\n")
    print("| Seed | Condition | wall s | creature-seconds | us per creature-second | tick p50 ms | tick p95 ms |")
    print("|---:|---|---:|---:|---:|---:|---:|")
    for s in seeds:
        for c in conditions:
            t = runs[(s, c)]["timing"]
            print(f"| {s} | {c} | {t['wall_s']:.0f} | {t['creature_seconds']:.0f} | "
                  f"{1e6 * t['wall_s'] / max(1, t['creature_seconds']):.1f} | {t['tick_ms_p50']:.3f} | {t['tick_ms_p95']:.3f} |")

    if "--csv" in sys.argv:
        out = Path(sys.argv[sys.argv.index("--csv") + 1])
        with out.open("w") as f:
            f.write("seed,condition,t," + ",".join(TRAITS) + ",n\n")
            for (s, c), run in sorted(runs.items()):
                for t in alive_times(run):
                    m = mean_traits(run, t)
                    if m:
                        f.write(f"{s},{c},{t}," + ",".join(f"{m[n]:.6f}" for n in TRAITS) +
                                f",{len(run['alive_at'][str(t)])}\n")
        print(f"\nwrote {out}")

    print("\n## Summary\n")
    for n in TRAITS:
        print(f"- {n}: SELECTION outside NEUTRAL spread in {departures[n]}/{len(seeds)} seeds; "
              f"gradient sign agreement {consistent[n]}/{len(seeds)}")
    print(f"- clusters >= 3 in every SELECTION seed: "
          f"{all(clusters[(s, 'SELECTION')] >= 3 for s in seeds)}")


if __name__ == "__main__":
    main()
