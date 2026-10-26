#!/usr/bin/env python3
from __future__ import annotations

import argparse
import datetime as dt
import json
import os
import shlex
import subprocess
import sys
import time
from pathlib import Path
from typing import Any


def _run(cmd: list[str], log_path: Path | None = None, env: dict[str, str] | None = None) -> int:
    if log_path is None:
        proc = subprocess.run(cmd, env=env)
        return int(proc.returncode)
    log_path.parent.mkdir(parents=True, exist_ok=True)
    with log_path.open("w", encoding="utf-8") as handle:
        handle.write("$ " + " ".join(shlex.quote(c) for c in cmd) + "\n\n")
        handle.flush()
        proc = subprocess.run(cmd, stdout=handle, stderr=subprocess.STDOUT, env=env)
    return int(proc.returncode)


def _load_json(path: Path) -> dict[str, Any]:
    return json.loads(path.read_text(encoding="utf-8"))


def _save_json(path: Path, payload: dict[str, Any]) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(json.dumps(payload, indent=2, sort_keys=True), encoding="utf-8")


def _now_stamp() -> str:
    return dt.datetime.now().strftime("%Y-%m-%d_%H-%M-%S")


def _profile_path(profiles_dir: Path, profile_name: str) -> Path:
    p = profiles_dir / f"{profile_name}.json"
    if not p.exists():
        raise FileNotFoundError(f"Missing profile file: {p}")
    return p


def _merge_env(base: dict[str, str], extra: dict[str, Any]) -> dict[str, str]:
    merged = dict(base)
    for key, value in extra.items():
        merged[str(key)] = str(value)
    return merged


def _markdown_table(rows: list[dict[str, Any]]) -> str:
    header = "| Run | Exit | Invariants | Proxies | Perf | Report |"
    sep = "|---|---:|---:|---:|---:|---|"
    body: list[str] = []
    for row in rows:
        body.append(
            "| {name} | {exit} | {inv} | {proxy} | {perf} | {report} |".format(
                name=row["name"],
                exit=row.get("sim_exit_code", "?"),
                inv="PASS" if row.get("invariants_passed", False) else "FAIL",
                proxy="PASS" if row.get("proxies_passed", False) else "FAIL",
                perf="PASS" if row.get("perf_passed", False) else "FAIL",
                report=row.get("report_rel", "-"),
            )
        )
    return "\n".join([header, sep] + body)


def _write_report_md(path: Path, payload: dict[str, Any]) -> None:
    lines: list[str] = []
    lines.append(f"# Quality Loop Report: {payload['profile']}")
    lines.append("")
    lines.append(f"- Started: `{payload['started_at']}`")
    lines.append(f"- Finished: `{payload['finished_at']}`")
    lines.append(f"- Overall: `{'PASS' if payload['passed'] else 'FAIL'}`")
    lines.append(f"- Output: `{payload['out_dir']}`")
    lines.append("")
    lines.append("## Run Matrix")
    lines.append("")
    lines.append(_markdown_table(payload["runs"]))
    lines.append("")
    if payload.get("failed_runs"):
        lines.append("## Failed Runs")
        lines.append("")
        for run in payload["failed_runs"]:
            lines.append(f"- `{run}`")
        lines.append("")
    if payload.get("adaptation_harness"):
        harness = payload["adaptation_harness"]
        lines.append("## Adaptation")
        lines.append("")
        lines.append(f"- Exit: `{harness.get('exit_code')}`")
        lines.append(f"- Passed: `{'PASS' if harness.get('passed') else 'FAIL'}`")
        if harness.get("summary_rel"):
            lines.append(f"- Summary: `{harness['summary_rel']}`")
        lines.append(f"- Adaptation score: `{harness.get('adaptation_score', 0.0):.6g}`")
        lines.append("")
    lines.append("## Artifacts")
    lines.append("")
    lines.append("- `summary.json`")
    lines.append("- `matrix_summary.json`")
    lines.append("- `*/sim.log`")
    lines.append("- `*/invariants.json`")
    lines.append("- `*/quality_proxies.json`")
    lines.append("- `*/ecology_atlas.json`")
    lines.append("- `*/ecology_atlas.md`")
    lines.append("- `*/perf_summary.json`")
    lines.append("- `*/report/index.html`")
    lines.append("")
    path.write_text("\n".join(lines), encoding="utf-8")


def _build_sim_app(build_dir: Path, target: str, log_path: Path) -> int:
    jobs = max(1, (os.cpu_count() or 2) // 2)
    cmd = ["cmake", "--build", str(build_dir), "--target", target, f"-j{jobs}"]
    return _run(cmd, log_path=log_path)


def _run_tracy_export(trace_file: Path, out_dir: Path, log_path: Path) -> int:
    cmd = ["./tools/tracy_export.sh", str(trace_file), str(out_dir)]
    return _run(cmd, log_path=log_path)


def _module_cmd(command: str) -> list[str]:
    return [sys.executable, "-m", "evolution_telemetry", command]


def _make_perf_summary(run_name: str,
                       wall_time_s: float,
                       sim_steps: int,
                       perf_thresholds: dict[str, Any]) -> dict[str, Any]:
    ticks_per_sec = float(sim_steps) / max(wall_time_s, 1e-6)
    checks: list[dict[str, Any]] = []

    min_tps = perf_thresholds.get("min_ticks_per_sec")
    if min_tps is not None:
        passed = ticks_per_sec >= float(min_tps)
        checks.append({
            "name": "min_ticks_per_sec",
            "passed": passed,
            "details": f"tps={ticks_per_sec:.3f} required>={float(min_tps):.3f}",
        })

    max_wall = perf_thresholds.get("max_wall_time_s")
    if max_wall is not None:
        passed = wall_time_s <= float(max_wall)
        checks.append({
            "name": "max_wall_time_s",
            "passed": passed,
            "details": f"wall={wall_time_s:.3f}s required<={float(max_wall):.3f}s",
        })

    passed = all(item["passed"] for item in checks) if checks else True
    return {
        "run": run_name,
        "passed": passed,
        "wall_time_s": wall_time_s,
        "sim_steps": int(sim_steps),
        "ticks_per_sec": ticks_per_sec,
        "checks": checks,
    }


def _run_adaptation_harness(sim_app: Path,
                            out_dir: Path,
                            config: dict[str, Any],
                            base_env: dict[str, str]) -> dict[str, Any]:
    harness_dir = out_dir / "adaptation_harness"
    summary_json = harness_dir / "adaptation_summary.json"
    summary_md = harness_dir / "adaptation_summary.md"
    cmd = [
        *_module_cmd("adaptation-harness"),
        "--sim-app",
        str(sim_app),
        "--out-root",
        str(harness_dir),
        "--preset",
        str(config.get("preset", "patch_autonomous_strategy_no_scaffold")),
        "--evolve-steps",
        str(int(config.get("evolve_steps", 3600))),
        "--cold-steps",
        str(int(config.get("cold_steps", 1800))),
        "--cohort-size",
        str(int(config.get("cohort_size", 64))),
        "--min-gen-lift",
        str(float(config.get("min_gen_lift", 0.05))),
        "--min-treatment-lift",
        str(float(config.get("min_treatment_lift", 0.02))),
        "--out-json",
        str(summary_json),
        "--out-md",
        str(summary_md),
    ]
    seeds = [str(seed) for seed in config.get("seeds", [2025])]
    if seeds:
        cmd.append("--seeds")
        cmd.extend(seeds)
    for key, value in (config.get("env") or {}).items():
        cmd.extend(["--env", f"{key}={value}"])

    rc = _run(cmd, log_path=harness_dir / "adaptation_harness.log", env=base_env)
    payload = _load_json(summary_json) if summary_json.exists() else {}
    return {
        "exit_code": rc,
        "passed": rc == 0 and bool(payload.get("passed", False)),
        "summary_rel": str(summary_json.relative_to(out_dir)) if summary_json.exists() else None,
        "report_rel": str(summary_md.relative_to(out_dir)) if summary_md.exists() else None,
        "log_rel": str((harness_dir / "adaptation_harness.log").relative_to(out_dir)),
        "adaptation_score": float(payload.get("adaptation_score", 0.0) or 0.0),
        "generation_lift": float(payload.get("generation_lift", 0.0) or 0.0),
        "treatment_lift": float(payload.get("treatment_lift", 0.0) or 0.0),
    }


def main() -> int:
    parser = argparse.ArgumentParser(description="Run headless quality loop with telemetry gates.")
    parser.add_argument("--profile", type=str, required=True, help="Profile name from tools/qa/profiles/*.json")
    parser.add_argument("--profiles-dir", type=Path, default=Path("tools/qa/profiles"))
    parser.add_argument("--out-root", type=Path, default=Path("output/quality_runs"))
    parser.add_argument("--build-dir", type=Path, default=Path("build"))
    parser.add_argument("--skip-build", action="store_true")
    parser.add_argument("--keep-going", action="store_true")
    parser.add_argument("--with-tracy", action="store_true")
    parser.add_argument("--trace-file", type=Path, default=None)
    parser.add_argument("--steps-override", type=int, default=None)
    args = parser.parse_args()

    profile_file = _profile_path(args.profiles_dir, args.profile)
    profile = _load_json(profile_file)

    stamp = _now_stamp()
    out_dir = args.out_root / f"{args.profile}_{stamp}"
    out_dir.mkdir(parents=True, exist_ok=True)
    _save_json(out_dir / "profile_snapshot.json", profile)

    started_at = dt.datetime.now().isoformat(timespec="seconds")
    top_log = out_dir / "quality_loop.log"

    if not args.skip_build:
        build_target = str(profile.get("build_target", "sim_app"))
        build_rc = _build_sim_app(args.build_dir, build_target, out_dir / "build.log")
        if build_rc != 0:
            payload = {
                "profile": args.profile,
                "started_at": started_at,
                "finished_at": dt.datetime.now().isoformat(timespec="seconds"),
                "passed": False,
                "out_dir": str(out_dir),
                "error": "build_failed",
                "build_exit_code": build_rc,
                "runs": [],
                "failed_runs": [],
            }
            _save_json(out_dir / "summary.json", payload)
            _write_report_md(out_dir / "report.md", payload)
            return 2

    sim_app = args.build_dir / "bin" / "sim_app"
    if not sim_app.exists():
        raise FileNotFoundError(f"sim_app not found: {sim_app}")

    rolling_window = float(profile.get("rolling_window_sec", 20.0))
    proxy_thresholds = profile.get("proxy_thresholds", {})
    perf_thresholds = profile.get("perf_thresholds", {})
    patch_ecology_report_enabled = bool(profile.get("patch_ecology_report", False))
    adaptation_cfg = profile.get("adaptation_harness")
    runs = profile.get("runs", [])
    if not isinstance(runs, list) or not runs:
        raise ValueError("Profile must define non-empty runs[]")

    run_results: list[dict[str, Any]] = []
    failed_runs: list[str] = []
    base_env = dict(os.environ)

    with top_log.open("w", encoding="utf-8") as top:
        top.write(f"profile={args.profile}\n")
        top.write(f"profile_file={profile_file}\n")
        top.write(f"out_dir={out_dir}\n")
        top.flush()

        for run in runs:
            run_name = str(run.get("name", run.get("sim_preset", "run")))
            preset = str(run.get("sim_preset", "default"))
            sim_steps = int(args.steps_override if args.steps_override is not None else run.get("sim_steps", 2400))
            invariants_cfg = run.get("invariants", {})
            run_env_extra = run.get("env", {})

            run_dir = out_dir / run_name
            run_dir.mkdir(parents=True, exist_ok=True)

            run_env = _merge_env(base_env, run_env_extra)
            run_env["SIM_PRESET"] = preset
            run_env["SIM_STEPS"] = str(sim_steps)
            run_env["SIM_OUTPUT_DIR"] = str(run_dir)
            run_env["SIM_RUN_ID"] = run_name

            sim_log = run_dir / "sim.log"
            t0 = time.monotonic()
            sim_rc = _run([str(sim_app)], log_path=sim_log, env=run_env)
            wall_time = time.monotonic() - t0

            report_log = run_dir / "report_generation.log"
            report_dir = run_dir / "report"
            report_cmd = [
                *_module_cmd("generate-report"),
                "--telemetry-dir",
                str(run_dir),
                "--out-dir",
                str(report_dir),
                "--rolling-window-sec",
                str(rolling_window),
                "--run-id",
                run_name,
            ]
            report_env = dict(base_env)
            report_env["MPLCONFIGDIR"] = "/tmp/matplotlib-cache"
            report_rc = _run(report_cmd, log_path=report_log, env=report_env)

            proxy_thresholds_file = run_dir / "proxy_thresholds.json"
            _save_json(proxy_thresholds_file, proxy_thresholds)

            invariants_json = run_dir / "invariants.json"
            proxy_json = run_dir / "quality_proxies.json"
            inv_cmd = [
                *_module_cmd("check-invariants"),
                "--telemetry-dir",
                str(run_dir),
                "--preset",
                run_name,
                "--out-json",
                str(invariants_json),
                "--min-pop",
                str(invariants_cfg.get("min_pop", 100)),
                "--max-pop",
                str(invariants_cfg.get("max_pop", 1200)),
                "--min-pop-compliance",
                str(invariants_cfg.get("min_pop_compliance", 0.85)),
                "--max-drop-rate",
                str(invariants_cfg.get("max_drop_rate", 0.95)),
                "--proxy-thresholds",
                str(proxy_thresholds_file),
                "--proxy-json",
                str(proxy_json),
                "--fail-on-proxy-regression",
            ]
            inv_rc = _run(inv_cmd, log_path=run_dir / "invariants.log")

            atlas_json = run_dir / "ecology_atlas.json"
            atlas_md = run_dir / "ecology_atlas.md"
            atlas_cmd = [
                *_module_cmd("ecology-atlas"),
                "--telemetry-dir",
                str(run_dir),
                "--run-id",
                run_name,
                "--out-json",
                str(atlas_json),
                "--out-md",
                str(atlas_md),
            ]
            atlas_rc = _run(atlas_cmd, log_path=run_dir / "ecology_atlas.log")

            patch_report_rc = 0
            patch_report_json = run_dir / "patch_ecology_report.json"
            patch_report_md = run_dir / "patch_ecology_report.md"
            if patch_ecology_report_enabled:
                patch_report_cmd = [
                    *_module_cmd("patch-ecology-report"),
                    "--telemetry-dir",
                    str(run_dir),
                    "--run-id",
                    run_name,
                    "--out-json",
                    str(patch_report_json),
                    "--out-md",
                    str(patch_report_md),
                ]
                patch_report_rc = _run(patch_report_cmd, log_path=run_dir / "patch_ecology_report.log")

            perf_summary = _make_perf_summary(run_name, wall_time, sim_steps, perf_thresholds)
            _save_json(run_dir / "perf_summary.json", perf_summary)

            tracy_rc = 0
            tracy_done = False
            if args.with_tracy and args.trace_file is not None:
                if args.trace_file.exists():
                    tracy_rc = _run_tracy_export(args.trace_file, run_dir / "tracy", run_dir / "tracy_export.log")
                    tracy_done = tracy_rc == 0
                else:
                    (run_dir / "tracy_export.log").write_text(
                        f"Trace file not found: {args.trace_file}\n",
                        encoding="utf-8",
                    )

            inv_payload = _load_json(invariants_json) if invariants_json.exists() else {"passed": False}
            inv_pass = bool(inv_payload.get("passed", False))
            proxy_pass = bool(inv_payload.get("proxies", {}).get("passed", False))
            perf_pass = bool(perf_summary.get("passed", False))
            atlas_pass = atlas_rc == 0
            patch_report_pass = patch_report_rc == 0
            run_pass = (sim_rc == 0 and report_rc == 0 and inv_rc == 0 and atlas_pass and
                        patch_report_pass and inv_pass and proxy_pass and perf_pass)

            run_result = {
                "name": run_name,
                "preset": preset,
                "sim_steps": sim_steps,
                "sim_exit_code": sim_rc,
                "report_exit_code": report_rc,
                "invariants_exit_code": inv_rc,
                "ecology_atlas_exit_code": atlas_rc,
                "patch_ecology_report_exit_code": patch_report_rc if patch_ecology_report_enabled else None,
                "tracy_exit_code": tracy_rc if args.with_tracy else None,
                "tracy_exported": tracy_done,
                "invariants_passed": inv_pass,
                "proxies_passed": proxy_pass,
                "ecology_atlas_passed": atlas_pass,
                "patch_ecology_report_passed": patch_report_pass if patch_ecology_report_enabled else None,
                "perf_passed": perf_pass,
                "passed": run_pass,
                "wall_time_s": wall_time,
                "ticks_per_sec": perf_summary["ticks_per_sec"],
                "report_rel": str((run_dir / "report" / "index.html").relative_to(out_dir)),
                "artifacts": {
                    "sim_log": str((run_dir / "sim.log").relative_to(out_dir)),
                    "invariants": str((run_dir / "invariants.json").relative_to(out_dir)),
                    "proxies": str((run_dir / "quality_proxies.json").relative_to(out_dir)),
                    "ecology_atlas": str((run_dir / "ecology_atlas.json").relative_to(out_dir)),
                    "patch_ecology_report": str(patch_report_json.relative_to(out_dir))
                    if patch_ecology_report_enabled
                    else None,
                    "perf": str((run_dir / "perf_summary.json").relative_to(out_dir)),
                },
            }
            run_results.append(run_result)

            top.write(json.dumps(run_result) + "\n")
            top.flush()

            if not run_pass:
                failed_runs.append(run_name)
                if not args.keep_going:
                    break

    adaptation_result = None
    if isinstance(adaptation_cfg, dict) and bool(adaptation_cfg.get("enabled", False)):
        adaptation_result = _run_adaptation_harness(sim_app, out_dir, adaptation_cfg, base_env)
        if not adaptation_result["passed"]:
            failed_runs.append("adaptation_harness")

    matrix_rc = _run(
        [
            *_module_cmd("summarize-matrix"),
            "--matrix-dir",
            str(out_dir),
            "--out-json",
            str(out_dir / "matrix_summary.json"),
        ],
        log_path=out_dir / "matrix_summary.log",
    )

    finished_at = dt.datetime.now().isoformat(timespec="seconds")
    passed = (len(failed_runs) == 0) and (matrix_rc == 0)
    summary_payload = {
        "profile": args.profile,
        "profile_file": str(profile_file),
        "started_at": started_at,
        "finished_at": finished_at,
        "out_dir": str(out_dir),
        "passed": passed,
        "failed_runs": failed_runs,
        "runs": run_results,
        "matrix_exit_code": matrix_rc,
        "adaptation_harness": adaptation_result,
    }
    _save_json(out_dir / "summary.json", summary_payload)
    _write_report_md(out_dir / "report.md", summary_payload)

    print(f"[quality-loop] profile={args.profile} out={out_dir} result={'PASS' if passed else 'FAIL'}")
    return 0 if passed else 2


if __name__ == "__main__":
    raise SystemExit(main())
