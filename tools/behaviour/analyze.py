#!/usr/bin/env python3
"""Behavioural metrics for one telemetry.sqlite: foraging (marginal value theorem),
path shape, movement attribution, hydration and demography.

Reads raw tables only (ticks, events, entity_snapshots). Prints/returns one JSON dict.
"""
from __future__ import annotations

import json
import math
import sqlite3
import statistics
import sys
from collections import defaultdict
from pathlib import Path


def spearman(xs: list[float], ys: list[float]) -> float | None:
    if len(xs) < 10:
        return None

    def ranks(values: list[float]) -> list[float]:
        order = sorted(range(len(values)), key=values.__getitem__)
        out = [0.0] * len(values)
        i = 0
        while i < len(order):
            j = i
            while j + 1 < len(order) and values[order[j + 1]] == values[order[i]]:
                j += 1
            for k in range(i, j + 1):
                out[order[k]] = (i + j) / 2.0
            i = j + 1
        return out

    rx, ry = ranks(xs), ranks(ys)
    mx, my = statistics.fmean(rx), statistics.fmean(ry)
    cov = sum((a - mx) * (b - my) for a, b in zip(rx, ry))
    vx = math.sqrt(sum((a - mx) ** 2 for a in rx))
    vy = math.sqrt(sum((b - my) ** 2 for b in ry))
    return cov / (vx * vy) if vx > 0 and vy > 0 else None


def demography(con: sqlite3.Connection) -> dict:
    rows = con.execute("SELECT tick, creature_count, plant_count FROM ticks ORDER BY tick").fetchall()
    pops = [r[1] for r in rows]
    tail = pops[len(pops) * 3 // 4:] or pops
    causes: dict[str, int] = defaultdict(int)
    for (payload,) in con.execute("SELECT payload_json FROM events WHERE type='entity_death'"):
        try:
            causes[json.loads(payload).get("cause", "?")] += 1
        except (TypeError, json.JSONDecodeError):
            causes["?"] += 1
    births = con.execute("SELECT COUNT(*) FROM events WHERE type='entity_spawn'").fetchone()[0]
    drinks = con.execute("SELECT COUNT(*) FROM events WHERE type='drink_event'").fetchone()[0]
    return {
        "population_min": min(pops) if pops else 0,
        "population_final": pops[-1] if pops else 0,
        "population_mean_last_quarter": statistics.fmean(tail) if tail else 0.0,
        "plants_final": rows[-1][2] if rows else 0,
        "extinct": bool(pops) and pops[-1] == 0,
        "births": births,
        "deaths_by_cause": dict(causes),
        "drink_events": drinks,
    }


def foraging(con: sqlite3.Connection) -> dict:
    visits = []
    for (payload,) in con.execute("SELECT payload_json FROM events WHERE type='foraging_visit'"):
        visits.append(json.loads(payload))
    herb = [v for v in visits if v.get("herbivore")]
    in_patch = [v for v in herb if v["patch_id"] >= 0 and v["residence_s"] >= 1.0]
    total_intake = sum(v["intake"] for v in herb)
    total_time = sum(v["residence_s"] for v in herb)
    mean_rate = total_intake / total_time if total_time > 0 else 0.0
    out: dict = {
        "visits": len(in_patch),
        "net_intake_rate": mean_rate,
        "median_residence_s": statistics.median([v["residence_s"] for v in in_patch]) if in_patch else None,
    }
    if in_patch:
        # MVT predictions: residence grows with patch quality, and creatures leave once the
        # local gain rate has fallen to (or below) the environment's average gain rate.
        out["rho_residence_vs_entry_biomass"] = spearman(
            [v["entry_biomass"] for v in in_patch], [v["residence_s"] for v in in_patch])
        out["rho_intake_vs_entry_biomass"] = spearman(
            [v["entry_biomass"] for v in in_patch], [v["intake"] for v in in_patch])
        long_visits = [v for v in in_patch if v["residence_s"] >= 10.0]
        if long_visits:
            out["exit_rate_over_mean_median"] = (
                statistics.median([v["exit_rate"] for v in long_visits]) / mean_rate if mean_rate > 0 else None)
            out["exit_below_mean_fraction"] = sum(
                1 for v in long_visits if v["exit_rate"] <= mean_rate) / len(long_visits)
            out["long_visits"] = len(long_visits)
        fed = [v for v in in_patch if v["intake"] > 0]
        out["visits_with_intake_fraction"] = len(fed) / len(in_patch)
    return out


def paths(con: sqlite3.Connection, window: int = 6) -> dict:
    tracks: dict[int, list[tuple[int, float, float, float, float]]] = defaultdict(list)
    for entity, tick, x, z, vx, vz in con.execute(
            "SELECT entity_id, tick, x, z, vx, vz FROM entity_snapshots "
            "WHERE kind='creature' AND alive=1 AND reason='periodic' ORDER BY entity_id, tick"):
        tracks[entity].append((tick, x, z, vx, vz))
    straightness, reversals, lag1, moving = [], 0, [], 0
    steps = 0
    for track in tracks.values():
        for i in range(len(track) - 1):
            a, b = track[i], track[i + 1]
            sa, sb = math.hypot(a[3], a[4]), math.hypot(b[3], b[4])
            if sa > 0.2 and sb > 0.2:
                c = (a[3] * b[3] + a[4] * b[4]) / (sa * sb)
                lag1.append(c)
                reversals += c < -0.5
                moving += 1
            steps += 1
        for i in range(0, len(track) - window, window):
            seg = track[i:i + window + 1]
            if seg[-1][0] - seg[0][0] > window * 150:  # gap in sampling
                continue
            length = sum(math.hypot(seg[k + 1][1] - seg[k][1], seg[k + 1][2] - seg[k][2]) for k in range(window))
            if length > 1.0:
                straightness.append(math.hypot(seg[-1][1] - seg[0][1], seg[-1][2] - seg[0][2]) / length)
    return {
        "straightness_median": statistics.median(straightness) if straightness else None,
        "straightness_p10": sorted(straightness)[len(straightness) // 10] if straightness else None,
        "heading_autocorr_lag1": statistics.fmean(lag1) if lag1 else None,
        "reversal_fraction": reversals / moving if moving else None,
        "moving_fraction": moving / steps if steps else None,
    }


def attribution(con: sqlite3.Connection) -> dict:
    scripted, total, n = 0.0, 0.0, 0
    for (payload,) in con.execute("SELECT payload_json FROM events WHERE type='brain_output'"):
        d = json.loads(payload)
        fx, fz = d.get("impulse_x", 0.0), d.get("impulse_z", 0.0)
        rx, rz = d.get("raw_impulse_x", 0.0), d.get("raw_impulse_z", 0.0)
        scripted += math.hypot(fx - rx, fz - rz)
        total += math.hypot(fx, fz)
        n += 1
    return {"brain_samples": n, "scripted_impulse_share": scripted / total if total > 0 else None}


def analyze(db: Path) -> dict:
    con = sqlite3.connect(f"file:{db}?mode=ro", uri=True)
    try:
        return {"demography": demography(con), "foraging": foraging(con),
                "paths": paths(con), "attribution": attribution(con)}
    finally:
        con.close()


if __name__ == "__main__":
    print(json.dumps(analyze(Path(sys.argv[1])), indent=1))
