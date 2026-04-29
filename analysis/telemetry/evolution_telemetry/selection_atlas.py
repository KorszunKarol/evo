#!/usr/bin/env python3
from __future__ import annotations

import argparse
import json
import math
import random
import sqlite3
from collections import Counter, defaultdict
from pathlib import Path
from statistics import mean
from typing import Any

if __package__ is None or __package__ == "":
    import sys

    sys.path.append(str(Path(__file__).resolve().parents[1]))

from evolution_telemetry.common import resolve_database_path, save_summary_json


def _payload(raw: str | None) -> dict[str, Any]:
    try:
        decoded = json.loads(raw or "{}")
    except json.JSONDecodeError:
        return {}
    return decoded if isinstance(decoded, dict) else {}


def _cov(xs: list[float], ys: list[float]) -> float:
    pairs = [(x, y) for x, y in zip(xs, ys, strict=False) if math.isfinite(x) and math.isfinite(y)]
    if len(pairs) < 2:
        return 0.0
    mx = mean(x for x, _ in pairs)
    my = mean(y for _, y in pairs)
    return sum((x - mx) * (y - my) for x, y in pairs) / float(len(pairs))


def _corr(xs: list[float], ys: list[float]) -> float:
    cov = _cov(xs, ys)
    vx = _cov(xs, xs)
    vy = _cov(ys, ys)
    return cov / math.sqrt(vx * vy) if vx > 0.0 and vy > 0.0 else 0.0


def _bucket_name(bucket: int) -> str:
    names = {
        0: "grass",
        1: "moss_fungus",
        2: "shoreline",
        3: "aquatic",
        4: "tall_fruit",
        5: "hard_shrub",
        6: "toxic_fern",
        7: "thorn_bush",
    }
    return names.get(bucket, f"bucket_{bucket}")


def analyze(db_path: Path, shuffle_trials: int = 200) -> dict[str, Any]:
    conn = sqlite3.connect(db_path)
    conn.row_factory = sqlite3.Row
    try:
        snapshots = conn.execute(
            """
            SELECT tick, entity_id, energy, age, payload_json
            FROM entity_snapshots
            WHERE kind='creature'
            ORDER BY tick, entity_id
            """
        ).fetchall()
        lineage_events = conn.execute(
            """
            SELECT genome_id, payload_json
            FROM events
            WHERE type='lineage_link'
            """
        ).fetchall()
        death_events = conn.execute(
            """
            SELECT payload_json
            FROM events
            WHERE type='entity_death'
            """
        ).fetchall()
    finally:
        conn.close()

    by_entity: dict[int, list[dict[str, Any]]] = defaultdict(list)
    by_lineage: dict[int, dict[str, Any]] = defaultdict(
        lambda: {
            "snapshots": 0,
            "descendants": 0,
            "scores": [],
            "credits": [],
            "returns": [],
            "buckets": Counter(),
        }
    )
    cells: dict[tuple[str, str, str, str, str], dict[str, Any]] = {}

    for row in snapshots:
        payload = _payload(row["payload_json"])
        selection = payload.get("selection") if isinstance(payload.get("selection"), dict) else {}
        lineage = payload.get("lineage") if isinstance(payload.get("lineage"), dict) else {}
        traits = payload.get("ecology_traits") if isinstance(payload.get("ecology_traits"), dict) else {}
        lineage_id = int(lineage.get("lineage_id", 0) or 0)
        if lineage_id == 0:
            continue
        bucket = int(selection.get("dominant_resource_bucket", 0) or 0)
        score = float(selection.get("ecological_score", 0.0) or 0.0)
        credit = float(selection.get("offspring_survival_credit", 0.0) or 0.0)
        net_return = float(selection.get("energy_return", 0.0) or 0.0)

        sample = {
            "tick": int(row["tick"]),
            "entity_id": int(row["entity_id"]),
            "lineage_id": lineage_id,
            "score": score,
            "credit": credit,
            "net_return": net_return,
            "bucket": bucket,
        }
        by_entity[int(row["entity_id"])].append(sample)

        entry = by_lineage[lineage_id]
        entry["snapshots"] += 1
        entry["scores"].append(score)
        entry["credits"].append(credit)
        entry["returns"].append(net_return)
        entry["buckets"][bucket] += 1

        detox = "detox_hi" if float(traits.get("detox_capacity", 0.0) or 0.0) >= 0.7 else "detox_lo"
        armor = "armor_hi" if float(traits.get("armor", 0.0) or 0.0) >= 0.35 else "armor_lo"
        bite = "bite_reach_hi" if max(float(traits.get("bite_force", 0.0) or 0.0),
                                      float(traits.get("reach", 0.0) or 0.0)) >= 1.1 else "bite_reach_lo"
        water = "water_hi" if float(traits.get("water_mobility", 0.0) or 0.0) >= 0.7 else "water_lo"
        cell = (detox, armor, bite, water, _bucket_name(bucket))
        incumbent = cells.get(cell)
        quality = net_return + 0.25 * score
        if incumbent is None or quality > incumbent["quality"]:
            cells[cell] = {
                "cell": cell,
                "lineage_id": lineage_id,
                "quality": quality,
                "score": score,
                "net_return": net_return,
            }

    for row in lineage_events:
        payload = _payload(row["payload_json"])
        parent_a = int(payload.get("parent_a", 0) or 0)
        parent_b = int(payload.get("parent_b", 0) or 0)
        if parent_a:
            by_lineage[parent_a]["descendants"] += 1
        if parent_b:
            by_lineage[parent_b]["descendants"] += 1

    failure_modes = Counter()
    for row in death_events:
        payload = _payload(row["payload_json"])
        failure_modes[str(payload.get("cause", "unknown"))] += 1

    lineage_rows = []
    for lineage_id, entry in by_lineage.items():
        dominant_bucket, _ = entry["buckets"].most_common(1)[0] if entry["buckets"] else (0, 0)
        lineage_rows.append(
            {
                "lineage_id": lineage_id,
                "snapshots": entry["snapshots"],
                "descendants": entry["descendants"],
                "mean_ecological_score": mean(entry["scores"]) if entry["scores"] else 0.0,
                "mean_survival_credit": mean(entry["credits"]) if entry["credits"] else 0.0,
                "mean_net_return": mean(entry["returns"]) if entry["returns"] else 0.0,
                "dominant_bucket": _bucket_name(int(dominant_bucket)),
            }
        )
    lineage_rows.sort(key=lambda item: (-item["descendants"], -item["mean_ecological_score"]))

    early_scores: list[float] = []
    later_repro: list[float] = []
    for history in by_entity.values():
        if len(history) < 3:
            continue
        third = max(1, len(history) // 3)
        early = history[:third]
        late = history[third:]
        early_scores.append(mean(sample["score"] for sample in early))
        later_repro.append(float(sum(1 for sample in late if sample["credit"] > 0.0)))

    observed = _corr(early_scores, later_repro)
    shuffled = []
    rng = random.Random(20260424)
    for _ in range(max(0, shuffle_trials)):
        shuffled_repro = later_repro[:]
        rng.shuffle(shuffled_repro)
        shuffled.append(_corr(early_scores, shuffled_repro))

    return {
        "database": str(db_path),
        "top_lineages": lineage_rows[:25],
        "failed_lineages_by_likely_mode": dict(failure_modes),
        "price_equation_covariances": {
            "cov_score_descendants": _cov(
                [row["mean_ecological_score"] for row in lineage_rows],
                [float(row["descendants"]) for row in lineage_rows],
            ),
            "cov_return_descendants": _cov(
                [row["mean_net_return"] for row in lineage_rows],
                [float(row["descendants"]) for row in lineage_rows],
            ),
            "cov_survival_credit_descendants": _cov(
                [row["mean_survival_credit"] for row in lineage_rows],
                [float(row["descendants"]) for row in lineage_rows],
            ),
        },
        "shadow_prediction_check": {
            "observed_corr_early_score_later_credit": observed,
            "shuffle_mean_corr": mean(shuffled) if shuffled else 0.0,
            "beats_shuffle": observed > (mean(shuffled) if shuffled else 0.0),
            "samples": len(early_scores),
        },
        "map_elites": {
            "filled_cells": len(cells),
            "elites": list(cells.values())[:200],
        },
    }


def main() -> None:
    parser = argparse.ArgumentParser(description="Analyze ecological selection telemetry.")
    parser.add_argument("telemetry", type=Path, help="telemetry.sqlite file or telemetry output directory")
    parser.add_argument("--run-id", default=None)
    parser.add_argument("--out", type=Path, default=None)
    args = parser.parse_args()

    db_path = resolve_database_path(args.telemetry, args.run_id)
    summary = analyze(db_path)
    print(json.dumps(summary, indent=2, sort_keys=True))
    if args.out:
        save_summary_json(args.out, summary)


if __name__ == "__main__":
    main()
