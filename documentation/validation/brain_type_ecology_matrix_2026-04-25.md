# Brain Type Ecology Matrix Validation - 2026-04-25

## Purpose

This validation was run to answer a specific failure-risk question:

> Are EvoRNN / recurrent brains genuinely better for the patch-memory ecology, or are we seeing a benchmark artifact caused by scaffolded foraging, seed luck, or an unfair scenario?

The answer is mixed but useful:

- EvoRNN is now a real first-class brain kind and is consistently stronger than MLP and NEAT in the patch ecology.
- Pure ecological-memory inputs alone do not yet provide a robust independent benefit when scaffold mode is held fixed.
- Soft/heritable memory modes improve population and births mainly by adding a soft action affordance layer, not by proving that raw memory inputs alone are sufficient.
- Full foraging override remains a positive control only. It is scaffold-dominated and should not be used to claim emergent intelligence.

## Code And Tooling Added

New/updated validation tooling:

- `experiments/brain_architecture_matrix.py`
  - Supports forced initial brain kinds via `BRAIN_MATRIX_BRAIN_KINDS`.
  - Supports explicit case labels via `BRAIN_MATRIX_CASES=label:preset:scaffold`.
  - Records scaffold mode into each row.
  - Writes per-run SQLite telemetry paths, aggregate summaries, event counts, scaffold intervention metrics, patch-memory visit metrics, and memory-grid summaries.

- `analysis/telemetry/evolution_telemetry/brain_matrix_analysis.py`
  - Produces `analysis.json` from matrix `summary.json`.
  - Computes aggregate means/std/min/max.
  - Computes paired seed deltas.
  - Counts scaffold-dominated runs.
  - Computes rankings by seed.
  - Adds plant/feeding efficiency helper metrics.

- `analysis/telemetry/evolution_telemetry/__main__.py`
  - Registers `python -m evolution_telemetry brain-matrix-analysis`.

## Validation Commands

Release build already existed at `/tmp/evol-release-build`.

Full C++ test sweep:

```bash
ctest --test-dir /tmp/evol-release-build --output-on-failure -j 8
```

Result:

```text
204/204 tests passed
```

Python syntax check:

```bash
python3 -m py_compile \
  experiments/brain_architecture_matrix.py \
  analysis/telemetry/evolution_telemetry/brain_matrix_analysis.py \
  analysis/telemetry/evolution_telemetry/__main__.py
```

Result: passed.

Broad positive-control matrix:

```bash
EVOL_SIM_APP=/tmp/evol-release-build/bin/sim_app \
BRAIN_MATRIX_STEPS=3600 \
BRAIN_MATRIX_SEEDS=1,2,3 \
BRAIN_MATRIX_BRAIN_KINDS=mlp,neat,evornn,inherit \
BRAIN_MATRIX_PRESETS=memory_patch_ablation,memory_patch_inputs_only,memory_patch_heritable \
python3 experiments/brain_architecture_matrix.py \
  experiments/results/brain_type_patch_matrix_release_4kind_3seed_3600
```

Clean scaffold-controlled matrix:

```bash
EVOL_SIM_APP=/tmp/evol-release-build/bin/sim_app \
BRAIN_MATRIX_STEPS=3600 \
BRAIN_MATRIX_SEEDS=1,2,3 \
BRAIN_MATRIX_BRAIN_KINDS=mlp,neat,evornn,inherit \
BRAIN_MATRIX_CASES=no_memory_input_only:memory_patch_ablation:input_only,memory_inputs_only:memory_patch_inputs_only:input_only,no_memory_soft:memory_patch_ablation:soft,memory_soft:memory_patch_showcase:soft,memory_heritable:memory_patch_heritable:soft \
python3 experiments/brain_architecture_matrix.py \
  experiments/results/brain_type_patch_controls_release_4kind_3seed_3600
```

Analysis commands:

```bash
PYTHONPATH=analysis/telemetry python3 -m evolution_telemetry brain-matrix-analysis \
  --summary-json experiments/results/brain_type_patch_matrix_release_4kind_3seed_3600/summary.json \
  --out-json experiments/results/brain_type_patch_matrix_release_4kind_3seed_3600/analysis.json

PYTHONPATH=analysis/telemetry python3 -m evolution_telemetry brain-matrix-analysis \
  --summary-json experiments/results/brain_type_patch_controls_release_4kind_3seed_3600/summary.json \
  --out-json experiments/results/brain_type_patch_controls_release_4kind_3seed_3600/analysis.json
```

## Artifact Paths

- Broad matrix summary:
  - `experiments/results/brain_type_patch_matrix_release_4kind_3seed_3600/summary.json`
  - `experiments/results/brain_type_patch_matrix_release_4kind_3seed_3600/analysis.json`

- Scaffold-controlled matrix summary:
  - `experiments/results/brain_type_patch_controls_release_4kind_3seed_3600/summary.json`
  - `experiments/results/brain_type_patch_controls_release_4kind_3seed_3600/analysis.json`

- Prior EvoRNN calibration report:
  - `documentation/validation/evornn_patch_memory_validation_2026-04-25.md`

## Broad Matrix Result

This matrix included the existing presets directly. It is useful because it shows how much the full/soft/input-only modes differ, but the `memory_patch_ablation` rows are not a fair no-memory brain baseline because they are scaffold-dominated.

| Brain | Preset | Final creatures | Births | Plants | Scaffold strength | Eat flip | Impulse delta | Patch visits |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| EvoRNN | ablation/full-control | 163.0 | 157.3 | 411.7 | 0.526 | 0.499 | 0.760 | 325.8 |
| EvoRNN | inputs-only | 113.7 | 108.0 | 775.3 | 0.000 | 0.022 | 0.032 | 83.8 |
| EvoRNN | heritable/soft | 164.7 | 156.0 | 610.7 | 0.209 | 0.035 | 0.332 | 167.3 |
| Mixed | ablation/full-control | 129.3 | 125.0 | 457.3 | 0.544 | 0.560 | 0.798 | 354.1 |
| Mixed | inputs-only | 80.3 | 76.0 | 799.3 | 0.000 | 0.011 | 0.034 | 61.4 |
| Mixed | heritable/soft | 121.3 | 117.7 | 666.3 | 0.216 | 0.049 | 0.348 | 160.9 |
| MLP | ablation/full-control | 66.7 | 65.7 | 544.0 | 0.518 | 0.583 | 0.767 | 322.7 |
| MLP | inputs-only | 46.7 | 45.7 | 794.3 | 0.000 | 0.010 | 0.032 | 60.0 |
| MLP | heritable/soft | 60.0 | 55.7 | 761.3 | 0.205 | 0.030 | 0.326 | 110.1 |
| NEAT | ablation/full-control | 120.7 | 112.3 | 445.3 | 0.544 | 0.562 | 0.864 | 352.4 |
| NEAT | inputs-only | 75.0 | 70.7 | 797.0 | 0.000 | 0.020 | 0.038 | 72.0 |
| NEAT | heritable/soft | 110.7 | 106.3 | 662.3 | 0.219 | 0.038 | 0.377 | 156.4 |

Interpretation:

- Full-control rows are not emergence claims. They modify about half of eating decisions and strongly alter movement.
- EvoRNN beats MLP/NEAT/mixed under input-only and heritable/soft conditions in every matched seed.
- Heritable/soft mode roughly doubles patch use relative to input-only mode, which is a plausible ecological behavior change, but it is not pure brain-only memory use.

## Scaffold-Controlled Matrix Result

This is the cleaner matrix. It holds scaffold mode fixed when comparing memory vs no-memory:

- `no_memory_input_only` vs `memory_inputs_only`
- `no_memory_soft` vs `memory_soft`
- `memory_soft` vs `memory_heritable`

| Brain | Case | Final creatures | Births | Plants | Scaffold strength | Eat flip | Impulse delta | Patch visits |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| EvoRNN | no-memory input-only | 116.0 | 110.7 | 752.7 | 0.000 | 0.024 | 0.031 | 95.5 |
| EvoRNN | memory input-only | 113.7 | 108.0 | 775.3 | 0.000 | 0.022 | 0.032 | 83.8 |
| EvoRNN | no-memory soft | 161.0 | 153.0 | 617.3 | 0.209 | 0.047 | 0.316 | 170.7 |
| EvoRNN | memory soft | 160.0 | 152.0 | 597.3 | 0.209 | 0.041 | 0.328 | 169.4 |
| EvoRNN | memory heritable | 164.7 | 156.0 | 610.7 | 0.209 | 0.035 | 0.332 | 167.3 |
| Mixed | no-memory input-only | 83.3 | 80.0 | 811.0 | 0.000 | 0.011 | 0.031 | 63.2 |
| Mixed | memory input-only | 80.3 | 76.0 | 799.3 | 0.000 | 0.011 | 0.034 | 61.4 |
| Mixed | no-memory soft | 121.7 | 116.0 | 667.0 | 0.219 | 0.035 | 0.334 | 159.7 |
| Mixed | memory soft | 124.0 | 120.3 | 668.3 | 0.217 | 0.049 | 0.334 | 160.6 |
| Mixed | memory heritable | 121.3 | 117.7 | 666.3 | 0.216 | 0.049 | 0.348 | 160.9 |
| MLP | no-memory input-only | 42.3 | 41.3 | 818.0 | 0.000 | 0.009 | 0.032 | 45.5 |
| MLP | memory input-only | 46.7 | 45.7 | 794.3 | 0.000 | 0.010 | 0.032 | 60.0 |
| MLP | no-memory soft | 59.0 | 55.3 | 756.7 | 0.207 | 0.035 | 0.303 | 106.0 |
| MLP | memory soft | 61.0 | 57.7 | 763.7 | 0.209 | 0.030 | 0.319 | 111.0 |
| MLP | memory heritable | 60.0 | 55.7 | 761.3 | 0.205 | 0.030 | 0.326 | 110.1 |
| NEAT | no-memory input-only | 77.0 | 73.0 | 796.0 | 0.000 | 0.011 | 0.035 | 65.5 |
| NEAT | memory input-only | 75.0 | 70.7 | 797.0 | 0.000 | 0.020 | 0.038 | 72.1 |
| NEAT | no-memory soft | 111.0 | 105.0 | 675.3 | 0.217 | 0.035 | 0.351 | 159.5 |
| NEAT | memory soft | 109.7 | 102.7 | 652.0 | 0.218 | 0.026 | 0.371 | 163.6 |
| NEAT | memory heritable | 110.7 | 106.3 | 662.3 | 0.219 | 0.038 | 0.377 | 156.4 |

## Paired Deltas

Birth deltas across matched seeds:

| Comparison | EvoRNN | Mixed | MLP | NEAT |
|---|---:|---:|---:|---:|
| memory input-only - no-memory input-only | -2.7 | -4.0 | +4.3 | -2.3 |
| memory soft - no-memory soft | -1.0 | +4.3 | +2.3 | -2.3 |
| memory heritable - memory soft | +4.0 | -2.7 | -2.0 | +3.7 |
| memory heritable - memory input-only | +48.0 | +41.7 | +10.0 | +35.7 |

Seed consistency:

- EvoRNN ranked first by births in `memory_inputs_only` in 3/3 seeds.
- EvoRNN ranked first by births in `memory_heritable` in 3/3 seeds.
- MLP benefited slightly from raw memory inputs in 3/3 seeds, but from a much lower baseline and with much smaller absolute effects.
- NEAT and mixed did not show consistent pure memory-input benefit.
- Heritable memory beat memory-soft for EvoRNN in 3/3 seeds, but the margin was modest at 3600 ticks.

## What This Proves

The robust part:

- The test now separates brain architecture from scaffold strength.
- Input-only rows have near-zero scaffold intervention.
- Soft rows have bounded intervention around `0.20-0.22`.
- Full-control rows have high intervention around `0.52-0.56` and should be treated as positive controls.
- EvoRNN is consistently more viable than MLP and NEAT in this patch ecology, even with no memory and no foraging override.

The not-yet-proven part:

- Raw ecological-memory inputs alone are not yet a strong independent driver of behavior.
- The large heritable-vs-input-only improvements mostly come from soft action affordances and memory/environment coupling, not from a purely recurrent brain learning to exploit raw memory features by itself.
- Memory still carries a plant-pressure cost. Higher births usually come with lower remaining plants and more patch use.

## Acceptance Judgment

Current status:

```text
EvoRNN controller viability: PASS
Scaffold-dominated false-positive detection: PASS
Clean no-memory vs memory controls: PASS
Raw memory-input advantage: WEAK / NOT PROMOTED
Heritable/soft memory ecological effect: PROMISING BUT NOT FINAL
Resource sustainability: WATCH
```

The professional claim we can make now:

> The new recurrent brain architecture makes creatures much more capable in patch ecologies, and the validation matrix now detects scaffold artifacts. However, ecological memory is not yet proven as a strong independent brain-only signal. The next design target should improve memory observability/action channels and then re-test under the scaffold-controlled matrix.

## Recommended Next Gate

Before calling the memory-brain loop fully solved, require:

1. `memory_inputs_only` beats `no_memory_input_only` in at least 4/5 matched seeds for EvoRNN.
2. `memory_soft` beats `no_memory_soft` without increasing plant depletion beyond a defined threshold.
3. `memory_heritable` beats `memory_soft` in births and final creatures in at least 4/5 seeds.
4. At 7200+ ticks, EvoRNN memory modes improve lineage persistence, not only births.
5. Memory benefit survives at least one shifted patch layout and one sparse negative control.

## Cleanup Note

Disk was tight during validation. Old generated result directories remain the largest consumers under `experiments/results/`; they were not deleted here because they may contain historical evidence. The release matrices above are the current clean artifacts for brain-type validation.
