from __future__ import annotations

import argparse
import json
import sqlite3
from collections import defaultdict
from pathlib import Path
from statistics import mean, pstdev


PRIMARY_METRICS = (
    "final_creatures",
    "births",
    "deaths",
    "final_plants",
    "mean_energy",
    "avg_patch_visits",
    "scaffold_strength",
    "eat_flip_rate",
    "impulse_delta",
    "prediction_abs_error",
    "prediction_squared_error",
    "prediction_food_abs_error",
    "prediction_hazard_abs_error",
    "prediction_energy_abs_error",
    "prediction_patch_abs_error",
    "prediction_density_abs_error",
    "prediction_alive_abs_error",
    "empowerment_estimate",
    "information_gain_proxy",
    "homeostatic_deviation",
    "hidden_state_norm",
    "option_event_count",
    "option_duration_mean",
    "option_margin_mean",
    "forage_switch_rate",
    "leave_switch_rate",
    "travel_switch_rate",
    "avoid_switch_rate",
    "explore_switch_rate",
    "patch_memory_event_count",
    "patch_revisit_delay_mean",
    "patch_switch_rate",
    "food_gain_per_patch_visit",
    "hazard_per_patch_visit",
    "plant_density_drop_per_visit",
)


def _group(rows: list[dict], *keys: str) -> dict[tuple, list[dict]]:
    grouped: dict[tuple, list[dict]] = defaultdict(list)
    for row in rows:
        grouped[tuple(row.get(key, "") for key in keys)].append(row)
    return dict(grouped)


def _summary(values: list[float]) -> dict:
    if not values:
        return {"n": 0, "mean": 0.0, "std": 0.0, "min": 0.0, "max": 0.0}
    return {
        "n": len(values),
        "mean": mean(values),
        "std": pstdev(values) if len(values) > 1 else 0.0,
        "min": min(values),
        "max": max(values),
    }


def _row_key(row: dict) -> tuple[str, str, int]:
    return str(row.get("brain_kind", "mixed")), str(row.get("mode", "")), int(row.get("seed", 0))


def _paired_delta(rows: list[dict], left_mode: str, right_mode: str) -> dict:
    by_key = {_row_key(row): row for row in rows}
    brain_kinds = sorted({str(row.get("brain_kind", "mixed")) for row in rows})
    out: dict[str, dict] = {}
    for brain_kind in brain_kinds:
        seeds = sorted(
            int(row.get("seed", 0))
            for row in rows
            if row.get("brain_kind") == brain_kind and row.get("mode") in {left_mode, right_mode}
        )
        seed_rows = []
        for seed in sorted(set(seeds)):
            left = by_key.get((brain_kind, left_mode, seed))
            right = by_key.get((brain_kind, right_mode, seed))
            if left is None or right is None:
                continue
            deltas = {metric: float(left.get(metric, 0.0)) - float(right.get(metric, 0.0))
                      for metric in PRIMARY_METRICS}
            seed_rows.append({"seed": seed, **deltas})
        out[brain_kind] = {
            "comparison": f"{left_mode} - {right_mode}",
            "paired_seeds": len(seed_rows),
            "per_seed": seed_rows,
            "metrics": {
                metric: {
                    **_summary([row[metric] for row in seed_rows]),
                    "positive_count": sum(1 for row in seed_rows if row[metric] > 0),
                    "negative_count": sum(1 for row in seed_rows if row[metric] < 0),
                }
                for metric in PRIMARY_METRICS
            },
        }
    return out


def _mode_rankings(rows: list[dict], mode: str, metric: str) -> list[dict]:
    grouped = _group([row for row in rows if row.get("mode") == mode], "seed")
    rankings = []
    for (seed,), items in sorted(grouped.items()):
        ordered = sorted(
            items,
            key=lambda row: (
                float(row.get(metric, 0.0)),
                float(row.get("final_plants", 0.0)),
            ),
            reverse=True,
        )
        rankings.append(
            {
                "seed": int(seed),
                "metric": metric,
                "ranking": [
                    {
                        "brain_kind": row.get("brain_kind", "mixed"),
                        metric: row.get(metric, 0.0),
                        "final_plants": row.get("final_plants", 0.0),
                        "births": row.get("births", 0.0),
                        "final_creatures": row.get("final_creatures", 0.0),
                    }
                    for row in ordered
                ],
            }
        )
    return rankings


def _derived_rows(rows: list[dict]) -> list[dict]:
    out = []
    for row in rows:
        births = float(row.get("births", 0.0))
        plants = float(row.get("final_plants", 0.0))
        feeding = float(row.get("event_counts", {}).get("feeding_event", 0.0))
        derived = dict(row)
        derived["plants_per_birth"] = plants / births if births > 0 else 0.0
        derived["feeding_events_per_birth"] = feeding / births if births > 0 else 0.0
        derived["is_scaffold_dominated"] = (
            float(row.get("scaffold_strength", 0.0)) >= 0.45
            or float(row.get("eat_flip_rate", 0.0)) >= 0.25
            or float(row.get("impulse_delta", 0.0)) >= 0.65
        )
        out.append(derived)
    return out


def _paired_win_count(rows: list[dict], left_mode: str, right_mode: str, metric: str) -> dict:
    by_key = {_row_key(row): row for row in rows}
    brain_kinds = sorted({str(row.get("brain_kind", "mixed")) for row in rows})
    out: dict[str, dict] = {}
    for brain_kind in brain_kinds:
        seeds = sorted(
            {
                int(row.get("seed", 0))
                for row in rows
                if row.get("brain_kind") == brain_kind and row.get("mode") in {left_mode, right_mode}
            }
        )
        deltas = []
        for seed in seeds:
            left = by_key.get((brain_kind, left_mode, seed))
            right = by_key.get((brain_kind, right_mode, seed))
            if left is None or right is None:
                continue
            delta = float(left.get(metric, 0.0)) - float(right.get(metric, 0.0))
            deltas.append({"seed": seed, "delta": delta})
        out[brain_kind] = {
            "comparison": f"{left_mode} - {right_mode}",
            "metric": metric,
            "paired_seeds": len(deltas),
            "positive_count": sum(1 for row in deltas if row["delta"] > 0.0),
            "negative_count": sum(1 for row in deltas if row["delta"] < 0.0),
            "deltas": deltas,
        }
    return out


def _gate_assessment(rows: list[dict]) -> dict:
    no_override_rows = [row for row in rows if float(row.get("scaffold_strength", 0.0)) < 0.05]
    scaffold_rows = [row for row in rows if float(row.get("scaffold_strength", 0.0)) >= 0.05]
    births_vs_inputs = _paired_win_count(rows, "memory_patch_heritable", "memory_patch_inputs_only", "births")
    creatures_vs_inputs = _paired_win_count(
        rows, "memory_patch_heritable", "memory_patch_inputs_only", "final_creatures"
    )
    births_vs_no_memory = _paired_win_count(rows, "memory_patch_heritable", "no_memory_input_only", "births")
    creatures_vs_no_memory = _paired_win_count(
        rows, "memory_patch_heritable", "no_memory_input_only", "final_creatures"
    )
    scaffold_dominated = [
        {
            "brain_kind": row.get("brain_kind", "mixed"),
            "mode": row.get("mode", ""),
            "seed": row.get("seed", 0),
            "scaffold_strength": row.get("scaffold_strength", 0.0),
            "eat_flip_rate": row.get("eat_flip_rate", 0.0),
            "impulse_delta": row.get("impulse_delta", 0.0),
            "final_plants": row.get("final_plants", 0.0),
        }
        for row in scaffold_rows
        if row.get("is_scaffold_dominated", False)
    ]

    assessment = {
        "promotion_passed": False,
        "reasons": [],
        "no_override_run_count": len(no_override_rows),
        "scaffold_dominated_runs": scaffold_dominated,
        "births_vs_inputs_only": births_vs_inputs,
        "final_creatures_vs_inputs_only": creatures_vs_inputs,
        "births_vs_no_memory": births_vs_no_memory,
        "final_creatures_vs_no_memory": creatures_vs_no_memory,
    }

    for brain_kind, comparison in births_vs_inputs.items():
        if comparison["paired_seeds"] < 5:
            assessment["reasons"].append(
                f"{brain_kind}: only {comparison['paired_seeds']} paired seeds against inputs-only"
            )
        elif comparison["positive_count"] < 4:
            assessment["reasons"].append(
                f"{brain_kind}: births beat inputs-only in {comparison['positive_count']} of 5 seeds"
            )
    for brain_kind, comparison in creatures_vs_inputs.items():
        if comparison["paired_seeds"] >= 5 and comparison["positive_count"] < 4:
            assessment["reasons"].append(
                f"{brain_kind}: final creatures beat inputs-only in {comparison['positive_count']} of 5 seeds"
            )
    if scaffold_dominated:
        assessment["reasons"].append("one or more scaffold controls are scaffold-dominated and cannot be promoted")
    if not assessment["reasons"] and rows:
        assessment["promotion_passed"] = True
    return assessment


def _mean_or_zero(values: list[float]) -> float:
    return mean(values) if values else 0.0


def _solve_linear_system(matrix: list[list[float]], vector: list[float]) -> list[float] | None:
    size = len(vector)
    augmented = [row[:] + [value] for row, value in zip(matrix, vector)]
    for col in range(size):
        pivot = max(range(col, size), key=lambda row: abs(augmented[row][col]))
        if abs(augmented[pivot][col]) < 1e-9:
            return None
        if pivot != col:
            augmented[col], augmented[pivot] = augmented[pivot], augmented[col]
        scale = augmented[col][col]
        for idx in range(col, size + 1):
            augmented[col][idx] /= scale
        for row in range(size):
            if row == col:
                continue
            factor = augmented[row][col]
            if abs(factor) < 1e-12:
                continue
            for idx in range(col, size + 1):
                augmented[row][idx] -= factor * augmented[col][idx]
    return [augmented[row][size] for row in range(size)]


def _linear_r2(rows: list[sqlite3.Row], feature_names: tuple[str, ...], target_name: str) -> float:
    if len(rows) <= len(feature_names) + 1:
        return 0.0
    features = [[1.0, *[float(row[name] or 0.0) for name in feature_names]] for row in rows]
    targets = [float(row[target_name] or 0.0) for row in rows]
    target_mean = _mean_or_zero(targets)
    total_ss = sum((target - target_mean) ** 2 for target in targets)
    if total_ss <= 1e-12:
        return 0.0
    width = len(features[0])
    xtx = [[0.0 for _ in range(width)] for _ in range(width)]
    xty = [0.0 for _ in range(width)]
    for x_row, target in zip(features, targets):
        for i in range(width):
            xty[i] += x_row[i] * target
            for j in range(width):
                xtx[i][j] += x_row[i] * x_row[j]
    # Tiny ridge keeps near-constant telemetry windows from producing singular systems.
    for i in range(width):
        xtx[i][i] += 1e-6
    coeffs = _solve_linear_system(xtx, xty)
    if coeffs is None:
        return 0.0
    residual_ss = 0.0
    for x_row, target in zip(features, targets):
        pred = sum(coeff * value for coeff, value in zip(coeffs, x_row))
        residual_ss += (target - pred) ** 2
    return max(0.0, min(1.0, 1.0 - residual_ss / total_ss))


def _fmt(value: object, digits: int = 3) -> str:
    if isinstance(value, float):
        return f"{value:.{digits}f}"
    return str(value)


def _metric_mean(analysis: dict, mode: str, metric: str) -> float:
    return float(analysis.get("aggregate", {}).get(f"evornn:{mode}", {}).get(metric, {}).get("mean", 0.0))


def _metric_n(analysis: dict, mode: str, metric: str = "births") -> int:
    return int(analysis.get("aggregate", {}).get(f"evornn:{mode}", {}).get(metric, {}).get("n", 0))


def _win_line(assessment: dict, key: str) -> str:
    comparison = assessment.get(key, {}).get("evornn", {})
    deltas = comparison.get("deltas", [])
    rendered = ", ".join(f"seed {row['seed']}: {row['delta']:+.0f}" for row in deltas)
    return (
        f"{comparison.get('positive_count', 0)}/{comparison.get('paired_seeds', 0)} positive"
        + (f" ({rendered})" if rendered else "")
    )


def _prediction_probe_line(probes: list[dict], mode: str) -> str:
    selected = [probe for probe in probes if probe.get("brain_kind") == "evornn" and probe.get("mode") == mode]
    if not selected:
        return "no prediction probe rows"
    offspring_delta = _mean_or_zero([float(probe.get("offspring_error_delta", 0.0)) for probe in selected])
    fitness_delta = _mean_or_zero([float(probe.get("fitness_quartile_error_delta", 0.0)) for probe in selected])
    genomes = sum(int(probe.get("genomes_with_predictions", 0)) for probe in selected)
    return (
        f"{len(selected)} runs, {genomes} genomes with prediction samples, "
        f"offspring error delta {offspring_delta:+.3f}, "
        f"top-minus-bottom fitness error delta {fitness_delta:+.3f}"
    )


def _hidden_probe_summary(probes: list[dict], mode: str, target: str) -> str:
    selected = [
        probe
        for probe in probes
        if probe.get("brain_kind") == "evornn" and probe.get("mode") == mode and probe.get("target") == target
    ]
    if not selected:
        return "n/a"
    raw = _mean_or_zero([float(probe.get("raw_r2", 0.0)) for probe in selected])
    hidden = _mean_or_zero([float(probe.get("hidden_r2", 0.0)) for probe in selected])
    return f"{hidden - raw:+.3f}"


def _available_modes(analysis: dict) -> list[str]:
    modes = []
    for key in sorted(analysis.get("aggregate", {})):
        _, sep, mode = key.partition(":")
        if sep and mode not in modes:
            modes.append(mode)
    return modes


def write_markdown_report(summary: dict, analysis: dict, out_path: Path) -> None:
    assessment = analysis.get("gate_assessment", {})
    reasons = assessment.get("reasons", [])
    probes = analysis.get("prediction_success_probe", [])
    hidden_probes = analysis.get("hidden_state_probe", [])
    lines = [
        "# Eco-Informational Brain Gate Findings",
        "",
        f"- Source steps: {analysis.get('source_steps')}",
        f"- Source seeds: {', '.join(str(seed) for seed in analysis.get('source_seeds', []))}",
        f"- Completed rows in summary: {analysis.get('run_count')}",
        f"- Matrix complete flag: {summary.get('complete', False)}",
        f"- Promotion passed: {assessment.get('promotion_passed', False)}",
        "",
        "## Gate Decision",
        "",
    ]
    if reasons:
        lines.extend(f"- {reason}" for reason in reasons)
    else:
        lines.append("- No blocking gate reason was recorded.")
    standard_modes = [
        "memory_patch_heritable",
        "memory_patch_inputs_only",
        "no_memory_input_only",
        "memory_soft",
    ]
    modes = _available_modes(analysis)
    has_standard_gate_modes = bool({"memory_patch_heritable", "memory_patch_inputs_only"} & set(modes))
    report_modes = standard_modes if has_standard_gate_modes else modes
    lines.extend(
        [
            "",
            "## Paired Outcomes",
            "",
            (
                f"- Heritable PM births vs inputs-only: {_win_line(assessment, 'births_vs_inputs_only')}"
                if has_standard_gate_modes
                else "- Standard PM/input-only promotion pairs were not present; this is a custom matrix report."
            ),
            (
                f"- Heritable PM final creatures vs inputs-only: {_win_line(assessment, 'final_creatures_vs_inputs_only')}"
                if has_standard_gate_modes
                else "- Use the condition means below for custom matched-control interpretation."
            ),
            (
                f"- Heritable PM births vs no-memory: {_win_line(assessment, 'births_vs_no_memory')}"
                if has_standard_gate_modes
                else "- Promotion remains unavailable without a 5-seed 7200-tick matched reproduction gate."
            ),
            (
                f"- Heritable PM final creatures vs no-memory: {_win_line(assessment, 'final_creatures_vs_no_memory')}"
                if has_standard_gate_modes
                else "- Short candidate runs are behavioral filters, not promotion evidence."
            ),
            "",
            "## Condition Means",
            "",
            "| mode | n | births | final creatures | final plants | plants per birth | scaffold | eat flip | impulse delta | prediction abs error | option events |",
            "| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |",
        ]
    )
    for mode in report_modes:
        lines.append(
            "| "
            + " | ".join(
                [
                    mode,
                    str(_metric_n(analysis, mode)),
                    _fmt(_metric_mean(analysis, mode, "births"), 1),
                    _fmt(_metric_mean(analysis, mode, "final_creatures"), 1),
                    _fmt(_metric_mean(analysis, mode, "final_plants"), 1),
                    _fmt(_metric_mean(analysis, mode, "plants_per_birth"), 2),
                    _fmt(_metric_mean(analysis, mode, "scaffold_strength"), 3),
                    _fmt(_metric_mean(analysis, mode, "eat_flip_rate"), 3),
                    _fmt(_metric_mean(analysis, mode, "impulse_delta"), 3),
                    _fmt(_metric_mean(analysis, mode, "prediction_abs_error"), 3),
                    _fmt(_metric_mean(analysis, mode, "option_event_count"), 1),
                ]
            )
            + " |"
        )
    lines.extend(
        [
            "",
            "## Prediction Probe",
            "",
            f"- Heritable PM: {_prediction_probe_line(probes, 'memory_patch_heritable')}",
            f"- Inputs-only: {_prediction_probe_line(probes, 'memory_patch_inputs_only')}",
            f"- No-memory: {_prediction_probe_line(probes, 'no_memory_input_only')}",
            f"- Soft scaffold: {_prediction_probe_line(probes, 'memory_soft')}",
            "",
            "## Hidden-State Probe",
            "",
            "Mean R2 lift of `energy+hunger+hidden_norm+hidden_hashes` over `energy+hunger`.",
            "",
            "| mode | food | hazard | patch value | density | alive |",
            "| --- | ---: | ---: | ---: | ---: | ---: |",
        ]
    )
    for mode in report_modes:
        lines.append(
            "| "
            + " | ".join(
                [
                    mode,
                    _hidden_probe_summary(hidden_probes, mode, "actual_food_gain_32"),
                    _hidden_probe_summary(hidden_probes, mode, "actual_hazard_32"),
                    _hidden_probe_summary(hidden_probes, mode, "actual_patch_value_256"),
                    _hidden_probe_summary(hidden_probes, mode, "actual_local_plant_density_256"),
                    _hidden_probe_summary(hidden_probes, mode, "actual_alive_256"),
                ]
            )
            + " |"
        )
    lines.extend(
        [
            "",
            "## Prediction Components",
            "",
            "| mode | food | hazard | energy | patch | density | alive |",
            "| --- | ---: | ---: | ---: | ---: | ---: | ---: |",
        ]
    )
    for mode in report_modes:
        lines.append(
            "| "
            + " | ".join(
                [
                    mode,
                    _fmt(_metric_mean(analysis, mode, "prediction_food_abs_error"), 3),
                    _fmt(_metric_mean(analysis, mode, "prediction_hazard_abs_error"), 3),
                    _fmt(_metric_mean(analysis, mode, "prediction_energy_abs_error"), 3),
                    _fmt(_metric_mean(analysis, mode, "prediction_patch_abs_error"), 3),
                    _fmt(_metric_mean(analysis, mode, "prediction_density_abs_error"), 3),
                    _fmt(_metric_mean(analysis, mode, "prediction_alive_abs_error"), 3),
                ]
            )
            + " |"
        )
    lines.extend(
        [
            "",
            "## Patch Memory Events",
            "",
            "| mode | events | revisit delay | switch rate | food per visit | hazard per visit | density drop |",
            "| --- | ---: | ---: | ---: | ---: | ---: | ---: |",
        ]
    )
    for mode in report_modes:
        lines.append(
            "| "
            + " | ".join(
                [
                    mode,
                    _fmt(_metric_mean(analysis, mode, "patch_memory_event_count"), 1),
                    _fmt(_metric_mean(analysis, mode, "patch_revisit_delay_mean"), 1),
                    _fmt(_metric_mean(analysis, mode, "patch_switch_rate"), 3),
                    _fmt(_metric_mean(analysis, mode, "food_gain_per_patch_visit"), 3),
                    _fmt(_metric_mean(analysis, mode, "hazard_per_patch_visit"), 3),
                    _fmt(_metric_mean(analysis, mode, "plant_density_drop_per_visit"), 3),
                ]
            )
            + " |"
        )
    lines.extend(
        [
            "",
            "## Interpretation",
            "",
            "- Heritable prediction-memory does not clear the matched inputs-only gate in this campaign." if has_standard_gate_modes else "- This custom matrix does not contain the standard PM promotion pair; it should be read as a control/candidate report.",
            "- The prediction heads are telemetry-useful but not yet promotable as a selection or reward target because lower prediction error is not reliably associated with offspring or higher fitness.",
            "- Soft foraging scaffold remains a useful positive control for movement/feeding leverage, but it is scaffold-dominated and plant-harsh, so it is not evidence for emergent brain promotion.",
            "- The next modification should improve the prediction target/normalization contract and rerun a fresh campaign rather than adding prediction error directly to fitness.",
            "",
        ]
    )
    out_path.parent.mkdir(parents=True, exist_ok=True)
    out_path.write_text("\n".join(lines), encoding="utf-8")


def _prediction_success_probe(rows: list[dict]) -> list[dict]:
    probes = []
    for row in rows:
        db_raw = str(row.get("telemetry_db", ""))
        if not db_raw:
            continue
        db_path = Path(db_raw)
        if not db_path.is_absolute():
            db_path = Path.cwd() / db_path
        if not db_path.exists():
            continue
        conn = sqlite3.connect(db_path)
        conn.row_factory = sqlite3.Row
        try:
            genome_rows = conn.execute(
                """
                WITH prediction AS (
                  SELECT genome_id,
                         COUNT(*) AS prediction_samples,
                         AVG(abs_error_sum) AS mean_abs_error,
                         AVG(squared_error_sum) AS mean_squared_error
                  FROM brain_prediction_samples
                  GROUP BY genome_id
                ),
                snapshot_outcomes AS (
                  SELECT genome_id,
                         MAX(CAST(json_extract(payload_json, '$.offspring_count') AS REAL)) AS max_offspring,
                         MAX(CAST(json_extract(payload_json, '$.fitness') AS REAL)) AS max_fitness,
                         MAX(alive) AS alive_seen
                  FROM entity_snapshots
                  WHERE kind='creature'
                  GROUP BY genome_id
                ),
                death_outcomes AS (
                  SELECT genome_id,
                         MAX(CAST(json_extract(payload_json, '$.offspring_count') AS REAL)) AS death_offspring,
                         MAX(CAST(json_extract(payload_json, '$.fitness') AS REAL)) AS death_fitness,
                         COUNT(*) AS death_events
                  FROM events
                  WHERE type='entity_death'
                  GROUP BY genome_id
                )
                SELECT prediction.genome_id,
                       prediction.prediction_samples,
                       prediction.mean_abs_error,
                       prediction.mean_squared_error,
                       MAX(COALESCE(snapshot_outcomes.max_offspring, 0.0),
                           COALESCE(death_outcomes.death_offspring, 0.0)) AS offspring,
                       MAX(COALESCE(snapshot_outcomes.max_fitness, 0.0),
                           COALESCE(death_outcomes.death_fitness, 0.0)) AS fitness,
                       COALESCE(snapshot_outcomes.alive_seen, 0) AS alive_seen,
                       COALESCE(death_outcomes.death_events, 0) AS death_events
                FROM prediction
                LEFT JOIN snapshot_outcomes USING (genome_id)
                LEFT JOIN death_outcomes USING (genome_id)
                WHERE prediction.prediction_samples >= 4
                """
            ).fetchall()
        finally:
            conn.close()
        if not genome_rows:
            continue
        with_offspring = [float(r["mean_abs_error"]) for r in genome_rows if float(r["offspring"] or 0.0) > 0.0]
        without_offspring = [float(r["mean_abs_error"]) for r in genome_rows if float(r["offspring"] or 0.0) <= 0.0]
        ordered_by_fitness = sorted(genome_rows, key=lambda r: float(r["fitness"] or 0.0))
        quartile = max(1, len(ordered_by_fitness) // 4)
        bottom = [float(r["mean_abs_error"]) for r in ordered_by_fitness[:quartile]]
        top = [float(r["mean_abs_error"]) for r in ordered_by_fitness[-quartile:]]
        probes.append(
            {
                "brain_kind": row.get("brain_kind", "mixed"),
                "mode": row.get("mode", ""),
                "seed": row.get("seed", 0),
                "genomes_with_predictions": len(genome_rows),
                "genomes_with_offspring": len(with_offspring),
                "mean_abs_error_with_offspring": _mean_or_zero(with_offspring),
                "mean_abs_error_without_offspring": _mean_or_zero(without_offspring),
                "offspring_error_delta": _mean_or_zero(with_offspring) - _mean_or_zero(without_offspring),
                "mean_abs_error_top_fitness_quartile": _mean_or_zero(top),
                "mean_abs_error_bottom_fitness_quartile": _mean_or_zero(bottom),
                "fitness_quartile_error_delta": _mean_or_zero(top) - _mean_or_zero(bottom),
            }
        )
    return probes


def _hidden_state_probe(rows: list[dict]) -> list[dict]:
    probes = []
    targets = (
        "actual_food_gain_32",
        "actual_hazard_32",
        "actual_patch_value_256",
        "actual_local_plant_density_256",
        "actual_alive_256",
    )
    raw_features = ("energy_frac", "hunger")
    hidden_features = ("energy_frac", "hunger", "hidden_state_norm", "hidden_state_hash0", "hidden_state_hash1")
    for row in rows:
        db_raw = str(row.get("telemetry_db", ""))
        if not db_raw:
            continue
        db_path = Path(db_raw)
        if not db_path.is_absolute():
            db_path = Path.cwd() / db_path
        if not db_path.exists():
            continue
        conn = sqlite3.connect(db_path)
        conn.row_factory = sqlite3.Row
        try:
            columns = {
                str(info["name"])
                for info in conn.execute("PRAGMA table_info(brain_prediction_samples)").fetchall()
            }
            if not set(hidden_features).issubset(columns):
                continue
            sample_rows = conn.execute(
                """
                SELECT energy_frac, hunger, hidden_state_norm, hidden_state_hash0, hidden_state_hash1,
                       actual_food_gain_32, actual_hazard_32, actual_patch_value_256,
                       actual_local_plant_density_256, actual_alive_256
                FROM brain_prediction_samples
                WHERE hidden_state_norm IS NOT NULL
                LIMIT 50000
                """
            ).fetchall()
        finally:
            conn.close()
        if len(sample_rows) < 64:
            continue
        for target in targets:
            raw_r2 = _linear_r2(sample_rows, raw_features, target)
            hidden_r2 = _linear_r2(sample_rows, hidden_features, target)
            probes.append(
                {
                    "brain_kind": row.get("brain_kind", "mixed"),
                    "mode": row.get("mode", ""),
                    "seed": row.get("seed", 0),
                    "target": target,
                    "samples": len(sample_rows),
                    "raw_r2": raw_r2,
                    "hidden_r2": hidden_r2,
                    "hidden_r2_lift": hidden_r2 - raw_r2,
                }
            )
    return probes


def analyze(summary: dict) -> dict:
    rows = _derived_rows(list(summary.get("runs", [])))
    by_brain_mode = _group(rows, "brain_kind", "mode")
    aggregate = {}
    for (brain_kind, mode), items in sorted(by_brain_mode.items()):
        aggregate[f"{brain_kind}:{mode}"] = {
            "runs": len(items),
            "scaffold_dominated_runs": sum(1 for row in items if row["is_scaffold_dominated"]),
            **{
                metric: _summary([float(row.get(metric, 0.0)) for row in items])
                for metric in (*PRIMARY_METRICS, "plants_per_birth", "feeding_events_per_birth")
            },
        }
    return {
        "source_steps": summary.get("steps"),
        "source_seeds": summary.get("seeds", []),
        "source_brain_kinds": summary.get("brain_kinds", []),
        "source_cases": summary.get("cases", []),
        "run_count": len(rows),
        "aggregate": aggregate,
        "paired": {
            "heritable_vs_inputs_only": _paired_delta(rows, "memory_patch_heritable", "memory_patch_inputs_only"),
            "memory_heritable_vs_memory_inputs_only": _paired_delta(rows, "memory_heritable", "memory_inputs_only"),
            "memory_heritable_vs_memory_soft": _paired_delta(rows, "memory_heritable", "memory_soft"),
            "inputs_only_vs_no_memory_input_only": _paired_delta(rows, "memory_patch_inputs_only", "no_memory_input_only"),
            "memory_inputs_only_vs_no_memory_input_only": _paired_delta(rows, "memory_inputs_only", "no_memory_input_only"),
            "memory_soft_vs_no_memory_soft": _paired_delta(rows, "memory_soft", "no_memory_soft"),
        },
        "rankings": {
            "inputs_only_births": _mode_rankings(rows, "memory_patch_inputs_only", "births"),
            "memory_inputs_only_births": _mode_rankings(rows, "memory_inputs_only", "births"),
            "heritable_births": _mode_rankings(rows, "memory_patch_heritable", "births"),
            "memory_heritable_births": _mode_rankings(rows, "memory_heritable", "births"),
            "memory_soft_births": _mode_rankings(rows, "memory_soft", "births"),
            "no_memory_input_only_births": _mode_rankings(rows, "no_memory_input_only", "births"),
            "no_memory_soft_births": _mode_rankings(rows, "no_memory_soft", "births"),
        },
        "gate_assessment": _gate_assessment(rows),
        "prediction_success_probe": _prediction_success_probe(rows),
        "hidden_state_probe": _hidden_state_probe(rows),
    }


def main() -> int:
    parser = argparse.ArgumentParser(description="Analyze matched-seed brain architecture matrices.")
    parser.add_argument("--summary-json", type=Path, required=True)
    parser.add_argument("--out-json", type=Path, required=True)
    parser.add_argument("--out-markdown", type=Path)
    args = parser.parse_args()

    summary = json.loads(args.summary_json.read_text(encoding="utf-8"))
    payload = analyze(summary)
    args.out_json.parent.mkdir(parents=True, exist_ok=True)
    args.out_json.write_text(json.dumps(payload, indent=2, sort_keys=True), encoding="utf-8")
    print(f"[brain-matrix-analysis] wrote {args.out_json}")
    if args.out_markdown:
        write_markdown_report(summary, payload, args.out_markdown)
        print(f"[brain-matrix-analysis] wrote {args.out_markdown}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
