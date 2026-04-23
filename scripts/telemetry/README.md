# Telemetry Scripts

Offline analytics for simulation telemetry outputs.

## Inputs

New simulation runs write one SQLite database per run:

- `output/telemetry/<run_id>/telemetry.sqlite`

The database contains tick metrics, per-system timings, important events, entity snapshots, brain traces, reproduction funnel counters, and anomaly records.

## Quick inspection

```bash
python3 scripts/telemetry/inspect_run.py \
  output/telemetry/default/telemetry.sqlite \
  --pretty
```

The summary is JSON so another agent can parse it directly. It includes row counts, population ranges, slowest ticks, top systems by total time, event type counts, and recent anomalies.

## One-command report

```bash
python3 scripts/telemetry/generate_report.py \
  --telemetry-dir output/telemetry \
  --out-dir output/reports/latest \
  --rolling-window-sec 20
```

Artifacts:
- `output/reports/latest/index.html`
- `output/reports/latest/summary.json`
- `output/reports/latest/anomalies.csv`
- `output/reports/latest/charts/**/*.png`

## Invariant checks

Validate one run:

```bash
python3 scripts/telemetry/check_invariants.py \
  --telemetry-dir output/telemetry \
  --preset default \
  --out-json output/telemetry/invariants.json \
  --min-pop 100 \
  --max-pop 1200 \
  --proxy-thresholds tools/qa/proxy_thresholds/default.json \
  --proxy-json output/telemetry/quality_proxies.json \
  --fail-on-proxy-regression
```

Aggregate matrix results:

```bash
python3 scripts/telemetry/summarize_matrix.py \
  --matrix-dir output/stability_runs/smoke_matrix \
  --out-json output/stability_runs/smoke_matrix/matrix_summary.json
```

## Stability matrix runner

```bash
SIM_STEPS=10800 ./tools/run_stability_matrix.sh
```

Per preset it generates:
- `sim.log`
- `<run_id>/telemetry.sqlite`
- `report/index.html`
- `invariants.json`

Matrix-level:
- `matrix_summary.json`

## Headless quality loop (no GUI required)

Run the full artifact + gate loop with one command:

```bash
./tools/qa/run_quality_loop.sh --profile quick_sanity
```

Artifacts are written to:

- `output/quality_runs/<profile>_<timestamp>/summary.json`
- `output/quality_runs/<profile>_<timestamp>/report.md`
- `output/quality_runs/<profile>_<timestamp>/<run>/invariants.json`
- `output/quality_runs/<profile>_<timestamp>/<run>/quality_proxies.json`
- `output/quality_runs/<profile>_<timestamp>/<run>/perf_summary.json`
- `output/quality_runs/<profile>_<timestamp>/<run>/report/index.html`

## Individual analyzers

```bash
python3 scripts/telemetry/analyze_population.py --telemetry-dir output/telemetry
python3 scripts/telemetry/analyze_species.py --telemetry-dir output/telemetry
python3 scripts/telemetry/analyze_energy_flow.py --telemetry-dir output/telemetry
```

## Optional event charts

Event chart generation is disabled by default.

```bash
python3 scripts/telemetry/generate_report.py --use-events
```

## Dependencies

- Python 3.10+
- `pandas`
- `numpy`
- `matplotlib`
- `seaborn`
