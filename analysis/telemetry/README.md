# Telemetry Scripts

Offline analytics for simulation telemetry outputs.

## Inputs

New simulation runs write one SQLite database per run:

- `output/telemetry/<run_id>/telemetry.sqlite`

The database contains tick metrics, per-system timings, important events, entity snapshots, brain traces, reproduction funnel counters, and anomaly records.

## Quick inspection

```bash
PYTHONPATH=analysis/telemetry python3 -m evolution_telemetry inspect-run \
  output/telemetry/default/telemetry.sqlite \
  --pretty
```

The summary is JSON so another agent can parse it directly. It includes row counts, population ranges, slowest ticks, top systems by total time, event type counts, and recent anomalies.

## One-command report

```bash
PYTHONPATH=analysis/telemetry python3 -m evolution_telemetry generate-report \
  --telemetry-dir output/telemetry \
  --out-dir output/reports/latest \
  --rolling-window-sec 20
```

Artifacts:
- `output/reports/latest/index.html`
- `output/reports/latest/summary.json`
- `output/reports/latest/anomalies.csv`
- `output/reports/latest/charts/**/*.png`

## Patch ecology report

Analyze patch-succession telemetry, including `patch_snapshots`,
`patch_events`, feeding/birth patch payloads, and patch-system timings:

```bash
PYTHONPATH=analysis/telemetry python3 -m evolution_telemetry patch-ecology-report \
  --telemetry-dir output/telemetry/patch_mosaic_validation \
  --run-id patch_mosaic_validation \
  --out-json output/telemetry/patch_mosaic_validation/patch_ecology.json \
  --out-md output/telemetry/patch_mosaic_validation/patch_ecology.md
```

Run the targeted headless QA campaign:

```bash
./tools/qa/run_quality_loop.sh --profile patch_ecology_validation
```

## Invariant checks

Validate one run:

```bash
PYTHONPATH=analysis/telemetry python3 -m evolution_telemetry check-invariants \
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
PYTHONPATH=analysis/telemetry python3 -m evolution_telemetry summarize-matrix \
  --matrix-dir output/stability_runs/smoke_matrix \
  --out-json output/stability_runs/smoke_matrix/matrix_summary.json
```

Analyze a matched brain-architecture matrix and write a reviewable gate report:

```bash
PYTHONPATH=analysis/telemetry python3 -m evolution_telemetry brain-matrix-analysis \
  --summary-json experiments/results/brain_research/latest/summary.json \
  --out-json experiments/results/brain_research/latest/analysis.json \
  --out-markdown experiments/results/brain_research/latest/reports/findings.md
```

The brain matrix runner also accepts named microcosm presets and per-case env
overrides for matched ablations:

```bash
EVOL_SIM_APP=build/linux-debug/bin/sim_app \
BRAIN_MATRIX_STEPS=7200 \
BRAIN_MATRIX_SEEDS=1,2,3,4,5 \
BRAIN_MATRIX_BRAIN_KINDS=evornn \
BRAIN_MATRIX_CASES='pm:brain_delayed_regrowth:input_only,no_patch_memory:brain_delayed_regrowth:input_only:EVOL_PATCH_MEMORY=off,no_option_persistence:brain_delayed_regrowth:input_only:EVOL_OPTION_PERSISTENCE=off' \
python3 experiments/brain_architecture_matrix.py \
  experiments/results/brain_research/latest_microcosm
```

Current brain cognition presets:

- `brain_delayed_regrowth`
- `brain_risky_feast`
- `brain_corpse_bloom`
- `brain_invisible_depletion`
- `brain_sparse_uniform`
- `brain_over_dense`
- `brain_random_memory_field`
- `brain_no_depletion`

## Water ecology validation

Run a matched hydration and plant-water ecology campaign:

```bash
EVOL_SIM_APP=build/linux-debug/bin/sim_app \
WATER_ECOLOGY_STEPS=1800 \
WATER_ECOLOGY_SEEDS=1,2,3 \
python3 experiments/water_ecology_matrix.py \
  experiments/results/water_ecology/latest
```

Artifacts:
- `experiments/results/water_ecology/latest/summary.json`
- `experiments/results/water_ecology/latest/reports/findings.md`

Run the matched locomotion/water-affordance campaign:

```bash
EVOL_SIM_APP=build/linux-debug/bin/sim_app \
python3 experiments/movement_ecology_matrix.py \
  --out-dir experiments/results/movement_ecology/latest \
  --ticks 1800 \
  --seeds 3
```

The matrix compares legacy impulses against `locomotion_v1`, then checks explicit water-navigation positive controls. Treat `locomotion_input_only` as the science condition; `locomotion_water_soft` and `locomotion_water_full` only prove the perception/action channel can support drinking behavior.
- one SQLite telemetry DB per matched seed/case

The matter gate checks drink events, plant water stress, and matched outcome deltas against the baseline case. It is meant to answer whether water ecology changes real simulation outcomes, not merely whether new fields are populated.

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
- `output/quality_runs/<profile>_<timestamp>/<run>/ecology_atlas.json`
- `output/quality_runs/<profile>_<timestamp>/<run>/ecology_atlas.md`
- `output/quality_runs/<profile>_<timestamp>/<run>/perf_summary.json`
- `output/quality_runs/<profile>_<timestamp>/<run>/report/index.html`

For Niche Ecology validation:

```bash
./tools/qa/run_quality_loop.sh --profile biodiversity_validation
./tools/qa/run_quality_loop.sh --profile competition_ablation
```

The quality proxy output includes resource usage entropy, active consumed resource buckets, ecological trait-cluster counts, competition pressure summaries, damage per consumed energy, and telemetry DB size.

## Runtime mode

Ecological selection is Shadow by default for normal simulation runs, so scores
are observed without applying pressure. Use `EVOL_SELECTION_MODE=active` only
for explicit intervention experiments, or `EVOL_SELECTION_MODE=off` to disable
the system.

## Shadow prediction harness

To revalidate the scoring signal, run shadow mode and confirm scores predict later reproduction better than shuffled baselines:

```bash
PYTHONPATH=analysis/telemetry python3 -m evolution_telemetry shadow-prediction \
  --run-id shadow_prediction \
  --steps 2400 \
  --min-samples 20 \
  --min-corr-lift 0.02 \
  --out-json output/shadow_prediction/latest.json
```

For a fast plumbing smoke that does not require later reproduction to occur:

```bash
PYTHONPATH=analysis/telemetry python3 -m evolution_telemetry shadow-prediction \
  --run-id smoke \
  --steps 900 \
  --min-samples 5 \
  --min-corr-lift -1.0 \
  --allow-insufficient-samples
```

The harness forces `EVOL_SELECTION_MODE=shadow`, records sampled telemetry, then compares early ecological score against later per-entity offspring count using shuffled future reproduction as the baseline.

## Active-vs-Shadow comparator

Compare default active intervention behavior with paired shadow runs:

```bash
PYTHONPATH=analysis/telemetry python3 -m evolution_telemetry active-shadow \
  --steps 2400 \
  --min-covariance-lift 0.0 \
  --out-json output/active_shadow/latest.json
```

The comparator runs `shadow` and `active` with the same simulation settings, then gates Active on bounded selection multipliers, founder-lineage dominance, resource entropy, active resource buckets, trait-cluster diversity, and trait-environment covariance lift over Shadow.

For a fast plumbing smoke, relax the ecological gates:

```bash
PYTHONPATH=analysis/telemetry python3 -m evolution_telemetry active-shadow \
  --steps 900 \
  --allow-no-covariance-lift \
  --min-resource-entropy 0.0 \
  --min-active-resources 1 \
  --min-trait-clusters 1
```

## Selection matrix runner

Once a paired comparison passes, replicate it across seeds and ecological worlds:

```bash
PYTHONPATH=analysis/telemetry python3 -m evolution_telemetry selection-matrix \
  --steps 10000 \
  --seeds 3 \
  --worlds default high_density toxic thorn shoreline \
  --out-json output/selection_matrix/latest.json
```

The runner reuses the same selection metric library as the paired comparator, then aggregates safety and signal gates across all pairs. Its default gates keep Active conservative: dominant founder share below `0.35`, multiplier p05/p95 inside `0.75/1.35`, resource entropy no worse than Shadow by more than `0.15`, trait clusters no worse than Shadow by more than `2`, population ratio above `0.75`, lineage-persistence ratio above `0.55`, and positive trait-environment covariance lift in at least `30%` of completed pairs.

For a fast plumbing check:

```bash
PYTHONPATH=analysis/telemetry python3 -m evolution_telemetry selection-matrix --smoke
```

## Individual analyzers

```bash
PYTHONPATH=analysis/telemetry python3 -m evolution_telemetry analyze-population --telemetry-dir output/telemetry
PYTHONPATH=analysis/telemetry python3 -m evolution_telemetry analyze-species --telemetry-dir output/telemetry
PYTHONPATH=analysis/telemetry python3 -m evolution_telemetry analyze-energy --telemetry-dir output/telemetry
PYTHONPATH=analysis/telemetry python3 -m evolution_telemetry ecology-atlas \
  --telemetry-dir output/telemetry \
  --out-json output/telemetry/ecology_atlas.json \
  --out-md output/telemetry/ecology_atlas.md
PYTHONPATH=analysis/telemetry python3 -m evolution_telemetry selection-atlas output/telemetry --out output/telemetry/selection_atlas.json
```

## Generational closure calibration

Evaluate one Lean database against the autonomous multi-generation contract:

```bash
PYTHONPATH=analysis/telemetry python3 -m evolution_telemetry generational-closure \
  output/telemetry/<run_id>/telemetry.sqlite --stage validate --required-ticks 14400
```

Plan or run the matched-seed Morris and constrained Bayesian calibration pipeline:

```bash
PYTHONPATH=analysis/telemetry python3 -m evolution_telemetry calibrate-closure \
  --config analysis/telemetry/calibration/default_generational_closure.json \
  --phase screen --out-dir output/calibration --dry-run
```

The calibration workflow and promotion criteria are documented in
`documentation/architecture/ecosystem_calibration.md`.

## Optional event charts

Event chart generation is disabled by default.

```bash
PYTHONPATH=analysis/telemetry python3 -m evolution_telemetry generate-report --use-events
```

## Dependencies

- Python 3.10+
- `pandas`
- `numpy`
- `matplotlib`
- `seaborn`
- `scipy`
- `scikit-learn`
