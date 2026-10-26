# Tooling

Tooling in this repository is maintained as product or development workflow surface.
Loose one-off scripts should not be added here by default. New tooling should be one
of:

- a documented CLI entrypoint
- a small wrapper around a real module
- a benchmark or diagnostic target under `benchmarks/`
- configuration/profile data for an existing workflow
- a repository, docs, health, Windows, QA, or asset workflow with clear ownership

## Repository Tools

- `tools/repo/branch_audit.sh`: branch divergence summary.
- `tools/repo/stash_audit.sh`: stash inventory and contents summary.
- `tools/repo/salvage_stash.sh`: opt-in stash salvage workflow.

## Health And QA

- `tools/health/project_health.sh`: working-tree, branch, build, and test health summary.
- `tools/qa/run_quality_loop.sh`: canonical headless simulation quality loop.
- `tools/qa/profiles/`: maintained QA profile data.
- `tools/qa/proxy_thresholds/`: shared proxy gate thresholds.

The quality loop calls the telemetry package in `analysis/telemetry`.

## Telemetry Analysis

Telemetry analysis is a Python package, not a pile of standalone scripts:

```bash
PYTHONPATH=analysis/telemetry python3 -m evolution_telemetry --help
```

Common commands:

- `inspect-run`
- `generate-report`
- `check-invariants`
- `quality-loop`
- `ecology-atlas`
- `active-shadow`
- `shadow-prediction`
- `selection-matrix`

See `analysis/telemetry/README.md`.

## Benchmarks And Diagnostics

There are currently no maintained C++ benchmark entrypoints. New benchmarks belong
under `benchmarks/` only if they are wired through CMake, documented, repeatable,
and useful as product performance or simulation-health validation. Correctness
checks should prefer `tests/`; ecological validation should prefer QA profiles.

## Docs

- `tools/docs/bundle_docs.sh`: regenerates the ignored documentation bundle.

Canonical documentation stays under `documentation/`.

## Windows And Dev Helpers

- `tools/windows/`: Windows-native bootstrap, configure, build, and test helpers.
- `tools/tracy_export.sh`: Tracy capture CSV export helper.

## Assets

No asset-generation tool is currently maintained. Add one only when it has a clear
owner, documented inputs/outputs, and a reason not to live in the product asset
pipeline proper.

## Headless Performance Comparison (Linux/WSL)

`tools/perf/benchmark_simulation.py` compares two Release `sim_app` binaries
sequentially with bounded workloads and worker counts. It alternates baseline and
candidate order and writes logs, SQLite telemetry, resource usage, and JSON results
to a new temporary directory. Requires Python 3 and GNU `/usr/bin/time`.

```bash
python3 tools/perf/benchmark_simulation.py \
  --baseline /tmp/sim_app_baseline \
  --candidate build/linux-release/bin/sim_app \
  --steps 600 --population 120 --workers 1 2 --repeats 3
```

Preserve the baseline executable before building the candidate. Use matching source
states except for the optimization, and stop builds/other experiments during timing.
The runner clears inherited `SIM_`/`EVOL_` overrides and uses the default scenario
with input-only foraging and shadow selection. Each sampled run retains resolved
scenario provenance. Compare that provenance when changing scenarios/defaults.

The sampled profile reports mean/p50/p95/p99 tick time and per-system means. It exits
nonzero if ecological tick fields or EU/NU ledger rows differ across repetitions,
worker counts, or binaries. This checks exact sampled outputs, **not full-state
trajectory equality**. Keep subsystem reference tests and replay checks as well.
Use `--profile off` for an additional comparison without telemetry; that mode reports
whole-process elapsed/CPU time and peak RSS, including bootstrap and shutdown, and
cannot check ecological output. Default per-process timeout is 120 seconds.
# Build iteration

For repeated local C++ edits, use the optional `linux-dev-fast` CMake preset. It
enables `RelWithDebInfo`, unity translation units, precompiled common headers,
and ccache when installed. The strict `linux-release` preset keeps those
options disabled so release and determinism measurements remain comparable.

```bash
sudo apt install ccache
cmake --preset linux-dev-fast
cmake --build build/linux-dev-fast --parallel 8
```

## Native Windows viewer from WSL

Develop and run simulation tests in WSL, then launch the Godot presentation on the
Windows GPU. Keep the checkout in a Windows-visible path such as `C:\dev\evolution-sim`
(`/mnt/c/dev/evolution-sim` in WSL), build the Windows extension with the existing
`tools/windows/configure.ps1` and `tools/windows/build.ps1` scripts, then run:

```powershell
.\tools\windows\run_viewer.ps1 -Quality high
```

Use `viewer_smoke.ps1` for a native startup/performance smoke run. It checks the release
extension filename, captures `nvidia-smi` GPU identity when available, and records the
viewer performance log. Rendering runs in the Windows Godot process; WSL remains the
development and deterministic simulation lane.
