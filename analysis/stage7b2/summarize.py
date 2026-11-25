"""Summarise plant_community_probe arm outputs: genetic H/C curves, peaks, troughs, flows."""
import json
import re
import sys
from pathlib import Path

FLOW = {"MetabolicDissipation": 1, "LocomotionDissipation": 2, "HerbivoryConversion": 4,
        "DigestionDissipation": 5, "PredationConversion": 6, "ReproductionConversion": 7, "DeathExport": 10}


def load(path):
    d = json.loads(Path(path).read_text())
    s = d["samples"]
    t = [x["sim_time"] / 60 for x in s]
    h = [x["genetic_herbivores"] for x in s]
    c = [x["genetic_carnivores"] for x in s]
    return d, s, t, h, c


def summary(path):
    d, s, t, h, c = load(path)
    log = Path(path).with_suffix(".log").read_text() if Path(path).with_suffix(".log").exists() else ""
    m = re.search(r"wall_s ([\d.]+)", log)
    wall = float(m.group(1)) if m else float("nan")
    ph = max(range(len(h)), key=h.__getitem__)
    pc = max(range(len(c)), key=c.__getitem__)
    th = min(h[ph:]) if ph < len(h) else 0
    tc = min(c[pc:]) if pc < len(c) else 0
    return dict(name=Path(path).stem, H_peak=h[ph], H_peak_min=round(t[ph], 1), H_trough_after=th,
                C_peak=c[pc], C_peak_min=round(t[pc], 1), C_trough_after=tc, H_end=h[-1], C_end=c[-1],
                H_ratio=round(th / h[ph], 3) if h[ph] else 0, C_ratio=round(tc / c[pc], 3) if c[pc] else 0,
                end_min=round(t[-1], 1), wall_s=round(wall), tick_p50_ms=round(d["tick_ms"]["p50"], 2),
                closure=d["max_energy_closure_error"])


def curve(path, every=2):
    _, s, t, h, c = load(path)
    return " ".join(f"{t[i]:.0f}:{h[i]}/{c[i]}" for i in range(0, len(t), every))


if __name__ == "__main__":
    rows = [summary(p) for p in sys.argv[1:]]
    keys = list(rows[0].keys())
    print("| " + " | ".join(keys) + " |")
    print("|" + "---|" * len(keys))
    for r in rows:
        print("| " + " | ".join(str(r[k]) for k in keys) + " |")
    print()
    for p in sys.argv[1:]:
        print(Path(p).stem, curve(p))
