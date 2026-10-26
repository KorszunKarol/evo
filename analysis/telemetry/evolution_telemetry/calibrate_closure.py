#!/usr/bin/env python3
"""Risk-aware calibration runner for autonomous generational closure."""

from __future__ import annotations

import argparse
import concurrent.futures
import hashlib
import json
import math
import os
import shlex
import subprocess
import time
from dataclasses import asdict, dataclass, replace
from pathlib import Path
from statistics import fmean
from typing import Any

import numpy as np

from evolution_telemetry.common import resolve_database_path, save_summary_json
from evolution_telemetry.generational_closure import ClosureThresholds, analyze_closure


@dataclass(frozen=True)
class ParameterSpec:
    name: str
    environment: str
    lower: float
    upper: float
    kind: str = "float"
    scale: str = "linear"

    def value_at(self, unit_value: float) -> int | float:
        x = min(1.0, max(0.0, float(unit_value)))
        if self.scale == "log":
            value = math.exp(math.log(self.lower) + x * (math.log(self.upper) - math.log(self.lower)))
        elif self.scale == "linear":
            value = self.lower + x * (self.upper - self.lower)
        else:
            raise ValueError(f"unsupported scale {self.scale!r} for {self.name}")
        if self.kind == "int":
            return int(round(value))
        if self.kind != "float":
            raise ValueError(f"unsupported kind {self.kind!r} for {self.name}")
        return float(value)

    def unit_value(self, value: int | float) -> float:
        numeric = float(value)
        if self.scale == "log":
            return (math.log(numeric) - math.log(self.lower)) / (math.log(self.upper) - math.log(self.lower))
        return (numeric - self.lower) / (self.upper - self.lower)


@dataclass(frozen=True)
class StageConfig:
    steps: int
    seed_count: int


@dataclass(frozen=True)
class CalibrationConfig:
    experiment: str
    preset: str
    parameters: tuple[ParameterSpec, ...]
    training_seeds: tuple[int, ...]
    validation_seeds: tuple[int, ...]
    screen: StageConfig
    optimize: StageConfig
    validate: StageConfig
    base_environment: dict[str, str]
    stage_environment: dict[str, dict[str, str]]
    validation_conditions: tuple[dict[str, Any], ...]

    @classmethod
    def load(cls, path: Path) -> "CalibrationConfig":
        data = json.loads(path.read_text(encoding="utf-8"))
        stages = data["stages"]
        config = cls(
            experiment=str(data["experiment"]),
            preset=str(data.get("preset", "default")),
            parameters=tuple(ParameterSpec(**item) for item in data["parameters"]),
            training_seeds=tuple(int(value) for value in data["training_seeds"]),
            validation_seeds=tuple(int(value) for value in data["validation_seeds"]),
            screen=StageConfig(**stages["screen"]),
            optimize=StageConfig(**stages["optimize"]),
            validate=StageConfig(**stages["validate"]),
            base_environment={str(key): str(value) for key, value in data.get("base_environment", {}).items()},
            stage_environment={
                str(stage): {str(key): str(value) for key, value in values.items()}
                for stage, values in data.get("stage_environment", {}).items()
            },
            validation_conditions=tuple(data.get("validation_conditions", ({"name": "default", "environment": {}},))),
        )
        config.validate_contract()
        return config

    def validate_contract(self) -> None:
        if not self.parameters:
            raise ValueError("calibration requires at least one parameter")
        names = [item.name for item in self.parameters]
        environments = [item.environment for item in self.parameters]
        if len(names) != len(set(names)) or len(environments) != len(set(environments)):
            raise ValueError("parameter names and environment variables must be unique")
        for item in self.parameters:
            if item.lower >= item.upper:
                raise ValueError(f"invalid bounds for {item.name}")
            if item.scale == "log" and item.lower <= 0:
                raise ValueError(f"log-scaled parameter {item.name} requires positive bounds")
        if set(self.training_seeds).intersection(self.validation_seeds):
            raise ValueError("training and held-out validation seeds must be disjoint")
        if self.validate.steps < 14_400:
            raise ValueError("held-out validation must cover at least 14,400 ticks")
        for stage_name in ("screen", "optimize", "validate"):
            stage = getattr(self, stage_name)
            seeds = self.validation_seeds if stage_name == "validate" else self.training_seeds
            if stage.steps <= 0 or stage.seed_count <= 0 or stage.seed_count > len(seeds):
                raise ValueError(f"invalid {stage_name} stage budget")
        condition_names = [str(item.get("name", "")) for item in self.validation_conditions]
        if not condition_names or any(not name for name in condition_names) or len(condition_names) != len(set(condition_names)):
            raise ValueError("validation conditions require unique non-empty names")


def _splitmix64(value: int) -> int:
    value = (value + 0x9E3779B97F4A7C15) & 0xFFFFFFFFFFFFFFFF
    value = ((value ^ (value >> 30)) * 0xBF58476D1CE4E5B9) & 0xFFFFFFFFFFFFFFFF
    value = ((value ^ (value >> 27)) * 0x94D049BB133111EB) & 0xFFFFFFFFFFFFFFFF
    return value ^ (value >> 31)


def seed_environment(master_seed: int) -> dict[str, str]:
    """Map one replicate seed to every stochastic subsystem (common random numbers)."""
    values: list[int] = []
    state = master_seed & 0xFFFFFFFFFFFFFFFF
    for _ in range(5):
        state = _splitmix64(state)
        values.append(state)
    return {
        "EVOL_GENOME_SEED": str(values[0]),
        "EVOL_REPRODUCTION_SEED": str(values[1]),
        "SIM_TERRAIN_SEED": str(values[2] & 0xFFFFFFFF),
        "SIM_BIOME_SEED": str(values[3] & 0xFFFFFFFF),
        "SIM_PLANT_SEED": str(values[4] & 0xFFFFFFFF),
    }


def _parameter_values(specs: tuple[ParameterSpec, ...], point: np.ndarray) -> dict[str, int | float]:
    return {spec.name: spec.value_at(float(point[index])) for index, spec in enumerate(specs)}


def _candidate_id(parameters: dict[str, int | float]) -> str:
    encoded = json.dumps(parameters, sort_keys=True, separators=(",", ":")).encode("utf-8")
    return hashlib.sha256(encoded).hexdigest()[:12]


def _environment_values(
    specs: tuple[ParameterSpec, ...], parameters: dict[str, int | float]
) -> dict[str, str]:
    values: dict[str, str] = {}
    for spec in specs:
        value = parameters[spec.name]
        values[spec.environment] = str(value) if spec.kind == "int" else format(float(value), ".12g")
    return values


def _remove_database(database: Path) -> list[str]:
    removed: list[str] = []
    for path in (database, Path(str(database) + "-wal"), Path(str(database) + "-shm")):
        if path.exists():
            path.unlink()
            removed.append(str(path))
    return removed


def _failure_probability_upper95(failures: int, trials: int) -> float:
    if trials <= 0:
        return 1.0
    if failures >= trials:
        return 1.0
    if failures == 0:
        return 1.0 - 0.05 ** (1.0 / trials)
    from scipy.stats import beta

    return float(beta.ppf(0.95, failures + 1, trials - failures))


def _run_replicate(
    *,
    sim_app: Path,
    root: Path,
    config: CalibrationConfig,
    stage_name: str,
    stage: StageConfig,
    candidate_id: str,
    parameters: dict[str, int | float],
    master_seed: int,
    condition_name: str,
    condition_environment: dict[str, str],
    keep_databases: bool,
    force: bool,
) -> dict[str, Any]:
    run_id = f"{stage_name}_{candidate_id}_{condition_name}_seed_{master_seed}"
    run_dir = root / stage_name / candidate_id / condition_name / f"seed_{master_seed}"
    report_path = run_dir / "closure.json"
    if report_path.exists() and not force:
        cached = json.loads(report_path.read_text(encoding="utf-8"))
        if int(cached.get("exit_code", 1)) == 0 and "metrics" in cached:
            return cached

    run_dir.mkdir(parents=True, exist_ok=True)
    telemetry_root = run_dir / "telemetry"
    database_path = telemetry_root / run_id / "telemetry.sqlite"
    if force or report_path.exists() or database_path.exists():
        _remove_database(database_path)
    env = dict(os.environ)
    env.update(config.base_environment)
    env.update(config.stage_environment.get(stage_name, {}))
    env.update(condition_environment)
    env.update(_environment_values(config.parameters, parameters))
    env.update(seed_environment(master_seed))
    env.update(
        {
            "SIM_PRESET": config.preset,
            "SIM_STEPS": str(stage.steps),
            "SIM_OUTPUT_DIR": str(telemetry_root),
            "SIM_RUN_ID": run_id,
            "SIM_TELEMETRY_PROFILE": "lean",
            "EVOL_SELECTION_MODE": "shadow",
            "EVOL_LOG_LEVEL": "error",
        }
    )
    log_path = run_dir / "sim.log"
    start = time.monotonic()
    with log_path.open("w", encoding="utf-8") as handle:
        handle.write("$ " + shlex.quote(str(sim_app)) + "\n")
        handle.write(json.dumps({key: env[key] for key in sorted(env) if key.startswith(("SIM_", "EVOL_"))}, indent=2))
        handle.write("\n\n")
        handle.flush()
        process = subprocess.run([str(sim_app)], stdout=handle, stderr=subprocess.STDOUT, env=env)

    result: dict[str, Any] = {
        "run_id": run_id,
        "stage": stage_name,
        "candidate_id": candidate_id,
        "parameters": parameters,
        "master_seed": master_seed,
        "condition": condition_name,
        "exit_code": int(process.returncode),
        "wall_time_s": time.monotonic() - start,
        "log": str(log_path),
        "passed": False,
        "score": 0.0,
    }
    if process.returncode == 0:
        database = resolve_database_path(telemetry_root / run_id, run_id)
        limits = ClosureThresholds.for_stage(stage_name, stage.steps)
        closure = analyze_closure(database, limits)
        result.update(closure)
        result.update(
            {
                "stage": stage_name,
                "candidate_id": candidate_id,
                "parameters": parameters,
                "master_seed": master_seed,
                "condition": condition_name,
                "exit_code": 0,
                "wall_time_s": time.monotonic() - start,
                "log": str(log_path),
            }
        )
        if not keep_databases:
            result["pruned_database_files"] = _remove_database(database)
    save_summary_json(report_path, result)
    return result


def aggregate_replicates(
    candidate_id: str,
    parameters: dict[str, int | float],
    reports: list[dict[str, Any]],
) -> dict[str, Any]:
    scores = sorted(float(report.get("score", 0.0)) for report in reports)
    completed = [report for report in reports if int(report.get("exit_code", 1)) == 0]
    passed = [report for report in completed if bool(report.get("passed", False))]
    tail_count = max(1, int(math.ceil(len(scores) * 0.20)))
    cvar20 = fmean(scores[:tail_count]) if scores else 0.0
    mean_score = fmean(scores) if scores else 0.0
    worst_score = scores[0] if scores else 0.0
    pass_fraction = len(passed) / max(1, len(reports))
    robust_score = 0.50 * cvar20 + 0.30 * mean_score + 0.20 * worst_score

    def metric(report: dict[str, Any], name: str, default: float = 0.0) -> float:
        return float((report.get("metrics") or {}).get(name, default))

    replicate_objectives: list[dict[str, float]] = []
    for report in reports:
        drawdown = min(1.0, metric(report, "maximum_population_drawdown", 1.0))
        population_cv = min(1.0, metric(report, "population_cv", 1.0))
        starvation = min(1.0, metric(report, "starvation_death_fraction", 1.0))
        replicate_objectives.append(
            {
                "persistence": min(1.0, metric(report, "final_population_ratio")) * (1.0 - drawdown),
                "turnover": (
                    min(1.0, metric(report, "late_replacement_ratio"))
                    * min(1.0, metric(report, "offspring_first_feed_rate"))
                    * min(1.0, metric(report, "eligible_offspring_maturity_rate"))
                ) ** (1.0 / 3.0),
                "diversity": 0.5 * min(1.0, metric(report, "effective_living_founder_lineages") / 8.0)
                + 0.5 * min(1.0, metric(report, "max_living_generation") / 6.0),
                "resource_balance": 0.5 * min(1.0, metric(report, "final_plant_ratio")) + 0.5 * (1.0 - starvation),
                "stability": max(0.0, 1.0 - 0.5 * drawdown - 0.5 * population_cv),
            }
        )
    objective_names = tuple(replicate_objectives[0]) if replicate_objectives else ()
    robust_objectives: dict[str, float] = {}
    for name in objective_names:
        values = sorted(item[name] for item in replicate_objectives)
        robust_objectives[name] = fmean(values[:tail_count]) if values else 0.0
    condition_risk: dict[str, dict[str, float | int]] = {}
    for condition in sorted({str(report.get("condition", "default")) for report in reports}):
        condition_reports = [report for report in reports if str(report.get("condition", "default")) == condition]
        failures = sum(not bool(report.get("passed", False)) for report in condition_reports)
        condition_risk[condition] = {
            "trials": len(condition_reports),
            "failures": failures,
            "failure_probability_upper95": _failure_probability_upper95(failures, len(condition_reports)),
        }
    return {
        "candidate_id": candidate_id,
        "parameters": parameters,
        "feasible": len(passed) == len(reports),
        "completed_fraction": len(completed) / max(1, len(reports)),
        "pass_fraction": pass_fraction,
        "robust_score": robust_score,
        "optimization_target": robust_score - 0.50 * (1.0 - pass_fraction),
        "robust_objectives": robust_objectives,
        "condition_risk": condition_risk,
        "mean_score": mean_score,
        "cvar20_score": cvar20,
        "worst_score": worst_score,
        "failed_replicates": [
            {"master_seed": report.get("master_seed"), "condition": report.get("condition")}
            for report in reports
            if not report.get("passed", False)
        ],
        "replicates": reports,
    }


def _evaluate_candidate(
    *,
    sim_app: Path,
    root: Path,
    config: CalibrationConfig,
    stage_name: str,
    point: np.ndarray,
    jobs: int,
    keep_databases: bool,
    force: bool,
) -> dict[str, Any]:
    stage: StageConfig = getattr(config, stage_name)
    seed_pool = config.validation_seeds if stage_name == "validate" else config.training_seeds
    seeds = seed_pool[: stage.seed_count]
    conditions = (
        config.validation_conditions
        if stage_name == "validate"
        else ({"name": "default", "environment": {}},)
    )
    parameters = _parameter_values(config.parameters, point)
    candidate_id = _candidate_id(parameters)
    summary_path = root / stage_name / candidate_id / "candidate_summary.json"
    if summary_path.exists() and not force:
        return json.loads(summary_path.read_text(encoding="utf-8"))

    tasks = [
        (seed, str(condition["name"]), {str(key): str(value) for key, value in condition.get("environment", {}).items()})
        for condition in conditions
        for seed in seeds
    ]
    call = lambda task: _run_replicate(
        sim_app=sim_app,
        root=root,
        config=config,
        stage_name=stage_name,
        stage=stage,
        candidate_id=candidate_id,
        parameters=parameters,
        master_seed=task[0],
        condition_name=task[1],
        condition_environment=task[2],
        keep_databases=keep_databases,
        force=force,
    )
    if jobs <= 1:
        reports = [call(task) for task in tasks]
    else:
        with concurrent.futures.ThreadPoolExecutor(max_workers=jobs) as pool:
            reports = list(pool.map(call, tasks))
    summary = aggregate_replicates(candidate_id, parameters, reports)
    summary.update({"stage": stage_name, "unit_point": [float(value) for value in point]})
    summary_path.parent.mkdir(parents=True, exist_ok=True)
    save_summary_json(summary_path, summary)
    return summary


def morris_design(
    dimensions: int, trajectories: int, levels: int, seed: int
) -> tuple[list[np.ndarray], list[dict[str, Any]]]:
    if levels < 4 or levels % 2 != 0:
        raise ValueError("Morris levels must be an even integer >= 4")
    rng = np.random.default_rng(seed)
    delta = levels / (2.0 * (levels - 1.0))
    grid = np.linspace(0.0, 1.0, levels)
    points: list[np.ndarray] = []
    edges: list[dict[str, Any]] = []
    for trajectory in range(trajectories):
        directions = rng.choice((-1.0, 1.0), size=dimensions)
        current = rng.choice(grid[grid <= 1.0 - delta], size=dimensions).astype(float)
        current += np.where(directions < 0.0, delta, 0.0)
        points.append(current.copy())
        for dimension in rng.permutation(dimensions):
            before = current.copy()
            direction = float(directions[dimension])
            current = current.copy()
            current[dimension] += direction * delta
            points.append(current.copy())
            edges.append(
                {
                    "trajectory": trajectory,
                    "dimension": int(dimension),
                    "before_index": len(points) - 2,
                    "after_index": len(points) - 1,
                    "step": direction * delta,
                }
            )
    return points, edges


def _morris_effects(
    specs: tuple[ParameterSpec, ...], edges: list[dict[str, Any]], summaries: list[dict[str, Any]]
) -> dict[str, Any]:
    effects: dict[str, dict[int, list[float]]] = {
        "overall": {index: [] for index in range(len(specs))}
    }
    objective_names = sorted((summaries[0].get("robust_objectives") or {}).keys()) if summaries else []
    for name in objective_names:
        effects[name] = {index: [] for index in range(len(specs))}
    for edge in edges:
        before = float(summaries[edge["before_index"]]["optimization_target"])
        after = float(summaries[edge["after_index"]]["optimization_target"])
        dimension = edge["dimension"]
        step = float(edge["step"])
        effects["overall"][dimension].append((after - before) / step)
        for name in objective_names:
            before_value = float(summaries[edge["before_index"]]["robust_objectives"][name])
            after_value = float(summaries[edge["after_index"]]["robust_objectives"][name])
            effects[name][dimension].append((after_value - before_value) / step)

    rankings: dict[str, list[dict[str, Any]]] = {}
    for output_name, output_effects in effects.items():
        rows = []
        for index, spec in enumerate(specs):
            values = np.asarray(output_effects[index], dtype=float)
            rows.append(
                {
                    "parameter": spec.name,
                    "mu": float(np.mean(values)),
                    "mu_star": float(np.mean(np.abs(values))),
                    "sigma": float(np.std(values, ddof=1)) if len(values) > 1 else 0.0,
                    "elementary_effects": values.tolist(),
                }
            )
        rankings[output_name] = sorted(rows, key=lambda row: row["mu_star"], reverse=True)
    return {"ranking": rankings["overall"], "rankings_by_output": rankings}


def _observations(root: Path, stage_name: str, specs: tuple[ParameterSpec, ...]) -> tuple[np.ndarray, list[dict[str, Any]]]:
    summaries: list[dict[str, Any]] = []
    for path in sorted((root / stage_name).glob("*/candidate_summary.json")):
        summaries.append(json.loads(path.read_text(encoding="utf-8")))
    points = np.asarray(
        [[spec.unit_value(summary["parameters"][spec.name]) for spec in specs] for summary in summaries],
        dtype=float,
    )
    if not summaries:
        points = np.empty((0, len(specs)), dtype=float)
    return points, summaries


def _bayesian_proposal(
    observed_x: np.ndarray,
    summaries: list[dict[str, Any]],
    dimensions: int,
    seed: int,
) -> np.ndarray:
    from scipy.stats import norm, qmc
    from sklearn.gaussian_process import GaussianProcessRegressor
    from sklearn.gaussian_process.kernels import ConstantKernel, Matern, WhiteKernel

    pool = qmc.Sobol(d=dimensions, scramble=True, seed=seed).random_base2(m=12)
    if len(observed_x) < max(4, dimensions + 1):
        lhs = qmc.LatinHypercube(d=dimensions, seed=seed)
        return lhs.random(1)[0]

    rng = np.random.default_rng(seed)
    objective_names = sorted((summaries[0].get("robust_objectives") or {}).keys())
    if objective_names:
        objective_values = np.asarray(
            [[float(item["robust_objectives"][name]) for name in objective_names] for item in summaries]
        )
        weights = rng.dirichlet(np.ones(len(objective_names)))
        shortfall = 1.0 - objective_values
        # ParEGO-style augmented Chebyshev scalarization explores different Pareto trade-offs.
        target = -np.max(shortfall * weights, axis=1) - 0.05 * np.sum(shortfall * weights, axis=1)
    else:
        target = np.asarray([float(item["optimization_target"]) for item in summaries])
    violation = np.asarray([1.0 - float(item["pass_fraction"]) for item in summaries])
    kernel = ConstantKernel(1.0, (1e-2, 1e2)) * Matern(length_scale=np.ones(dimensions), nu=2.5) + WhiteKernel(1e-5, (1e-8, 1e-1))
    objective_gp = GaussianProcessRegressor(kernel=kernel, normalize_y=True, random_state=seed, n_restarts_optimizer=2)
    constraint_gp = GaussianProcessRegressor(kernel=kernel, normalize_y=True, random_state=seed + 1, n_restarts_optimizer=1)
    objective_gp.fit(observed_x, target)
    constraint_gp.fit(observed_x, violation)
    mean, std = objective_gp.predict(pool, return_std=True)
    constraint_mean, constraint_std = constraint_gp.predict(pool, return_std=True)
    improvement = mean - float(np.max(target)) - 0.01
    z = np.divide(improvement, std, out=np.zeros_like(improvement), where=std > 1e-12)
    expected_improvement = improvement * norm.cdf(z) + std * norm.pdf(z)
    feasible_probability = norm.cdf(
        np.divide(0.001 - constraint_mean, constraint_std, out=np.zeros_like(constraint_mean), where=constraint_std > 1e-12)
    )
    acquisition = expected_improvement * feasible_probability
    distances = np.min(np.linalg.norm(pool[:, None, :] - observed_x[None, :, :], axis=2), axis=1)
    acquisition[distances < 1e-6] = -np.inf
    return pool[int(np.argmax(acquisition))]


def _print_dry_run(config: CalibrationConfig, stage_name: str, points: list[np.ndarray]) -> None:
    payload = []
    for point in points:
        parameters = _parameter_values(config.parameters, point)
        payload.append({"candidate_id": _candidate_id(parameters), "parameters": parameters})
    print(json.dumps({"stage": stage_name, "candidates": payload}, indent=2, sort_keys=True))


def main() -> int:
    parser = argparse.ArgumentParser(description="Calibrate autonomous generational closure.")
    parser.add_argument("--config", type=Path, required=True)
    parser.add_argument("--phase", choices=("screen", "optimize", "validate"), required=True)
    parser.add_argument("--sim-app", type=Path, default=Path("build/linux-release/bin/sim_app"))
    parser.add_argument("--out-dir", type=Path, required=True)
    parser.add_argument("--budget", type=int, default=16, help="Optimization evaluations or validation finalists.")
    parser.add_argument("--morris-trajectories", type=int, default=20)
    parser.add_argument("--morris-levels", type=int, default=6)
    parser.add_argument("--design-seed", type=int, default=1729)
    parser.add_argument("--jobs", type=int, default=1, help="Concurrent seed replicates per candidate.")
    parser.add_argument("--candidate-jobs", type=int, default=1, help="Concurrent independent candidates during screening/validation.")
    parser.add_argument("--keep-databases", action="store_true")
    parser.add_argument("--force", action="store_true")
    parser.add_argument("--dry-run", action="store_true")
    parser.add_argument("--smoke", action="store_true", help="Run a 120-tick single-seed plumbing check.")
    args = parser.parse_args()

    config = CalibrationConfig.load(args.config)
    if args.smoke:
        if args.phase == "validate":
            raise ValueError("smoke mode cannot certify held-out validation")
        config = replace(
            config,
            screen=StageConfig(steps=120, seed_count=1),
            optimize=StageConfig(steps=120, seed_count=1),
        )
        args.morris_trajectories = 1
        args.budget = 1
    root = args.out_dir / config.experiment
    root.mkdir(parents=True, exist_ok=True)
    save_summary_json(root / "resolved_calibration_config.json", {
        "experiment": config.experiment,
        "preset": config.preset,
        "parameters": [asdict(item) for item in config.parameters],
        "training_seeds": list(config.training_seeds),
        "validation_seeds": list(config.validation_seeds),
        "stages": {name: asdict(getattr(config, name)) for name in ("screen", "optimize", "validate")},
        "base_environment": config.base_environment,
        "stage_environment": config.stage_environment,
        "validation_conditions": list(config.validation_conditions),
    })

    if args.phase == "screen":
        points, edges = morris_design(len(config.parameters), args.morris_trajectories, args.morris_levels, args.design_seed)
        if args.dry_run:
            _print_dry_run(config, "screen", points)
            return 0
        point_ids = [_candidate_id(_parameter_values(config.parameters, point)) for point in points]
        unique_points: dict[str, np.ndarray] = {}
        for point_id, point in zip(point_ids, points):
            unique_points.setdefault(point_id, point)
        evaluate = lambda point: _evaluate_candidate(
                sim_app=args.sim_app, root=root, config=config, stage_name="screen", point=point,
                jobs=args.jobs, keep_databases=args.keep_databases, force=args.force,
            )
        if args.candidate_jobs <= 1:
            unique_summaries = [evaluate(point) for point in unique_points.values()]
        else:
            with concurrent.futures.ThreadPoolExecutor(max_workers=args.candidate_jobs) as pool:
                unique_summaries = list(pool.map(evaluate, unique_points.values()))
        summary_by_id = {summary["candidate_id"]: summary for summary in unique_summaries}
        summaries = [summary_by_id[point_id] for point_id in point_ids]
        report = _morris_effects(config.parameters, edges, summaries)
        report.update({
            "phase": "screen",
            "design_point_count": len(summaries),
            "unique_candidate_count": len(unique_summaries),
            "candidates": unique_summaries,
        })
        save_summary_json(root / "screen_report.json", report)
        print(json.dumps(report["ranking"], indent=2))
        return 0

    if args.phase == "optimize":
        observed_x, summaries = _observations(root, "optimize", config.parameters)
        if args.dry_run:
            point = _bayesian_proposal(observed_x, summaries, len(config.parameters), args.design_seed + len(summaries))
            _print_dry_run(config, "optimize", [point])
            return 0
        while len(summaries) < args.budget:
            point = _bayesian_proposal(observed_x, summaries, len(config.parameters), args.design_seed + len(summaries))
            _evaluate_candidate(
                sim_app=args.sim_app, root=root, config=config, stage_name="optimize", point=point,
                jobs=args.jobs, keep_databases=args.keep_databases, force=args.force,
            )
            observed_x, summaries = _observations(root, "optimize", config.parameters)
        ranked = sorted(summaries, key=lambda item: (bool(item["feasible"]), float(item["robust_score"])), reverse=True)
        save_summary_json(root / "optimization_report.json", {"phase": "optimize", "candidates": ranked})
        print(json.dumps(ranked[: min(5, len(ranked))], indent=2))
        return 0

    _, training = _observations(root, "optimize", config.parameters)
    if not training:
        raise ValueError("validation requires completed optimization candidates")
    finalists = sorted(training, key=lambda item: (bool(item["feasible"]), float(item["robust_score"])), reverse=True)[: args.budget]
    points = [np.asarray([spec.unit_value(item["parameters"][spec.name]) for spec in config.parameters]) for item in finalists]
    if args.dry_run:
        _print_dry_run(config, "validate", points)
        return 0
    evaluate = lambda point: _evaluate_candidate(
            sim_app=args.sim_app, root=root, config=config, stage_name="validate", point=point,
            jobs=args.jobs, keep_databases=args.keep_databases, force=args.force,
        )
    if args.candidate_jobs <= 1:
        validation = [evaluate(point) for point in points]
    else:
        with concurrent.futures.ThreadPoolExecutor(max_workers=args.candidate_jobs) as pool:
            validation = list(pool.map(evaluate, points))
    ranked = sorted(validation, key=lambda item: (bool(item["feasible"]), float(item["robust_score"])), reverse=True)
    passed = [item for item in ranked if item["feasible"]]
    report = {"phase": "validate", "passed": bool(passed), "heldout_passed_candidates": passed, "candidates": ranked}
    save_summary_json(root / "validation_report.json", report)
    print(json.dumps(report, indent=2))
    return 0 if passed else 2


if __name__ == "__main__":
    raise SystemExit(main())
