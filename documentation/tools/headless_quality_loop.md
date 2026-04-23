# Headless Quality Loop (No GUI Inspection)

This workflow validates simulation quality and rendering-adjacent behavior **without opening the viewer window**.

It uses telemetry outputs, invariant gates, proxy metrics, and report charts.

## Quick Start

```bash
./tools/qa/run_quality_loop.sh --profile quick_sanity
```

Artifacts are written under:

`output/quality_runs/<profile>_<timestamp>/`

## Available Profiles

- `quick_sanity` — fast smoke gate
- `stability_matrix` — multi-preset population stability matrix
- `stress_scaling` — heavier scaling/performance stress run

## Output Contract

Per run:

- `sim.log`
- `<run_id>/telemetry.sqlite`
- `invariants.json`
- `quality_proxies.json`
- `perf_summary.json`
- `report/index.html` + charts

Matrix root:

- `summary.json`
- `report.md`
- `matrix_summary.json`
- `quality_loop.log`

## Proxy Metrics

The invariant checker computes additional quality proxies from telemetry:

- near-extinction fraction
- population volatility
- species entropy trend summary
- event drop rate
- movement signal rate (from movement telemetry)

Thresholds are profile-defined and enforced with `--fail-on-proxy-regression`.

## Useful Flags

```bash
./tools/qa/run_quality_loop.sh \
  --profile stability_matrix \
  --keep-going \
  --steps-override 2400
```

```bash
./tools/qa/run_quality_loop.sh \
  --profile quick_sanity \
  --with-tracy \
  --trace-file trace.tracy
```

## Notes

- This loop is designed for local operation; CI/CD integration is intentionally not required.
- It complements, not replaces, occasional manual visual review for art direction decisions.
