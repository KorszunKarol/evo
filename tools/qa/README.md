# Headless Quality Loop

This directory contains the no-GUI quality automation for the simulation.

## One-command usage

```bash
./tools/qa/run_quality_loop.sh --profile quick_sanity
```

Common profiles:

- `quick_sanity`
- `stability_matrix`
- `stress_scaling`

## Outputs

Each run writes a bundle under:

`output/quality_runs/<profile>_<timestamp>/`

Bundle contents:

- `summary.json` (overall pass/fail)
- `report.md` (human summary)
- `matrix_summary.json`
- `<run>/sim.log`
- `<run>/invariants.json`
- `<run>/quality_proxies.json`
- `<run>/perf_summary.json`
- `<run>/report/index.html`

## Profile format

Profiles are JSON files in `tools/qa/profiles/`.

Top-level keys:

- `name`
- `description`
- `build_target`
- `rolling_window_sec`
- `proxy_thresholds` (used by invariant checker)
- `perf_thresholds` (ticks/sec and wall-time gates)
- `runs[]`

Each run supports:

- `name`
- `sim_preset`
- `sim_steps`
- `invariants` (`min_pop`, `max_pop`, `min_pop_compliance`, `max_drop_rate`)
- `env` (extra environment overrides)

## CLI options

```bash
./tools/qa/run_quality_loop.sh \
  --profile quick_sanity \
  --out-root output/quality_runs \
  --build-dir build \
  --with-tracy \
  --trace-file trace.tracy
```

- `--skip-build`: skip CMake build step
- `--keep-going`: continue even after a failed run
- `--steps-override N`: override `sim_steps` for every run in the profile
