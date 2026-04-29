# Eco-Informational Brain Handoff Completion

Date: 2026-04-25

Status: implemented through the remaining handoff control surface, telemetry, ablation switches, candidate microcosms, and reproducible reports. Promotion remains rejected.

## Implemented

- EvoRNN prediction-head telemetry with delayed actuals and hidden-state hash probes.
- Bounded personal patch-memory telemetry through `patch_memory_events`.
- Option-event telemetry and an option-persistence ablation.
- Scenario-level ablations that apply to children, not just founders:
  - `EVOL_PATCH_MEMORY=off`
  - `EVOL_OPTION_PERSISTENCE=off`
- Required microcosm presets:
  - `brain_delayed_regrowth`
  - `brain_risky_feast`
  - `brain_corpse_bloom`
  - `brain_invisible_depletion`
- Negative-control presets:
  - `brain_sparse_uniform`
  - `brain_over_dense`
  - `brain_random_memory_field`
  - `brain_no_depletion`
- Matrix runner artifact layout required by the handoff:
  - `configs/conditions.json`
  - `configs/seeds.txt`
  - `summaries/paired_seed_summary.json`
  - `summaries/condition_effects.csv`
  - `reports/findings.md`
- Custom matrix reporting now lists the actual condition names instead of silently reporting zero rows for old fixed labels.

## Evidence

Core 7200-tick PM gate:

- `experiments/results/brain_research/20260425_eco_informational_pm_gate_core/summary.json`
- `experiments/results/brain_research/20260425_eco_informational_pm_gate_core/analysis.json`
- `experiments/results/brain_research/20260425_eco_informational_pm_gate_core/reports/findings.md`

Result: do not promote heritable PM. PM beat inputs-only in only 1/5 matched seeds for births and final creatures.

Microcosm/control smoke:

- `experiments/results/brain_research/20260425_microcosm_controls_smoke/`

Candidate matrix:

- `experiments/results/brain_research/20260425_microcosm_candidate_matrix/summary.json`
- `experiments/results/brain_research/20260425_microcosm_candidate_matrix/analysis.json`
- `experiments/results/brain_research/20260425_microcosm_candidate_matrix/reports/findings.md`

Random-memory control smoke:

- `experiments/results/brain_research/20260425_random_memory_control_smoke/summary.json`
- `experiments/results/brain_research/20260425_random_memory_control_smoke/analysis.json`
- `experiments/results/brain_research/20260425_random_memory_control_smoke/reports/findings.md`

## Candidate Matrix Findings

The 900-tick candidate matrix ran 30 rows: 2 matched seeds across four required microcosms, paired PM/no-patch/no-option ablations, plus sparse, dense, and no-depletion controls.

It is a behavioral precursor filter, not a promotion gate:

- Births were zero in all 900-tick candidate rows.
- Patch-memory ablations correctly removed patch-memory events and snapshots.
- Option-persistence ablations correctly removed option events while preserving patch memory.
- Risky-feast produced nonzero hazard-per-patch-visit in PM/no-option runs.
- Corpse-bloom produced corpse-nutrient memory contrast and nonzero patch-switch telemetry in seed 1.
- Hidden-state probes show small positive R2 lift on patch value and density targets across microcosms.

## Verification

Passed:

```bash
python3 -m py_compile experiments/brain_architecture_matrix.py analysis/telemetry/evolution_telemetry/brain_matrix_analysis.py
cmake --build build/linux-debug --target sim_tests sim_app -j 4
ctest --test-dir build/linux-debug -R "(ScenarioPresetTests|RuntimeContracts|TelemetrySystem|ScenarioBootstrapFeeding|EcologicalMemory)" --output-on-failure
```

The focused CTest run passed 40/40 tests.

Representative same-seed determinism smoke:

- Preset: `brain_delayed_regrowth`
- Steps: 240
- Seeds: genome `91001`, reproduction `91002`, terrain `91003`, biome `91004`, water `91005`, plants `91006`
- Run A final row: `239|132|407|0|18|169.194100024`
- Run B final row: `239|132|407|0|18|169.194100024`

Artifact:

- `experiments/results/brain_research/20260425_determinism_smoke/`

## Not Promoted

EvoRNN-PM is not promoted.

Reasons:

- The completed 5-seed 7200-tick core gate failed against inputs-only.
- The microcosm candidate matrix validates instrumentation and controls, but it is too short for reproduction outcomes.
- Prediction heads are useful telemetry, but prediction error is not yet proven as a selection or reward target.
- Personal patch memory and option persistence are measurable, but not yet shown to improve primary outcomes in 4/5 matched seeds.

## Next Required Full Gate

Use this only after the user explicitly wants the expensive final run:

```bash
EVOL_SIM_APP=build/linux-debug/bin/sim_app \
BRAIN_MATRIX_STEPS=7200 \
BRAIN_MATRIX_SEEDS=1,2,3,4,5 \
BRAIN_MATRIX_BRAIN_KINDS=evornn \
BRAIN_MATRIX_CASES='delayed_pm:brain_delayed_regrowth:input_only,delayed_no_patch:brain_delayed_regrowth:input_only:EVOL_PATCH_MEMORY=off,delayed_no_option:brain_delayed_regrowth:input_only:EVOL_OPTION_PERSISTENCE=off,risky_pm:brain_risky_feast:input_only,risky_no_patch:brain_risky_feast:input_only:EVOL_PATCH_MEMORY=off,risky_no_option:brain_risky_feast:input_only:EVOL_OPTION_PERSISTENCE=off,bloom_pm:brain_corpse_bloom:input_only,bloom_no_patch:brain_corpse_bloom:input_only:EVOL_PATCH_MEMORY=off,bloom_no_option:brain_corpse_bloom:input_only:EVOL_OPTION_PERSISTENCE=off,invisible_pm:brain_invisible_depletion:input_only,invisible_no_patch:brain_invisible_depletion:input_only:EVOL_PATCH_MEMORY=off,invisible_no_option:brain_invisible_depletion:input_only:EVOL_OPTION_PERSISTENCE=off,random_memory:brain_random_memory_field:input_only,sparse:brain_sparse_uniform:input_only,dense:brain_over_dense:input_only,no_depletion:brain_no_depletion:input_only' \
python3 experiments/brain_architecture_matrix.py \
  experiments/results/brain_research/20260425_microcosm_full_gate
```

Then:

```bash
PYTHONPATH=analysis/telemetry python3 -m evolution_telemetry brain-matrix-analysis \
  --summary-json experiments/results/brain_research/20260425_microcosm_full_gate/summary.json \
  --out-json experiments/results/brain_research/20260425_microcosm_full_gate/analysis.json \
  --out-markdown experiments/results/brain_research/20260425_microcosm_full_gate/reports/findings.md
```
