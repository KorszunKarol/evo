# REJECT: EvoRNN-PM did not beat controls under matched seeds

Date: 2026-04-25

This is a progress report for the eco-informational brain handoff. It records the current implementation and validation state after adding patch-memory event telemetry and hidden-state hash telemetry.

## Checkout State

The worktree is intentionally dirty and contains broader project changes outside this report. The relevant changed files for this slice are:

- `sim/include/evolution/sim/components.h`
- `sim/include/evolution/sim/telemetry_system.h`
- `sim/src/brain_inference_system.cpp`
- `sim/src/environment/feeding_system.cpp`
- `sim/src/telemetry/telemetry_system.cpp`
- `tests/sim/test_telemetry.cpp`
- `experiments/brain_architecture_matrix.py`
- `analysis/telemetry/evolution_telemetry/brain_matrix_analysis.py`
- `analysis/telemetry/README.md`
- `documentation/modules/telemetry.md`

## Implemented Since The Handoff

- EvoRNN prediction heads are logged with delayed actuals.
- Prediction rows include component errors for food, hazard, energy, patch value, local density, and alive targets.
- Brain option transitions are logged in `brain_option_events`.
- Patch-memory slot updates are logged in `patch_memory_events`.
- Prediction rows now include `hidden_state_hash0` and `hidden_state_hash1` alongside `hidden_state_norm`.
- Matrix analysis now reports patch-memory event summaries and a raw-vs-hidden-state predictive probe for schema-6 runs.

## Telemetry Tables Used

- `ticks`
- `events`
- `entity_snapshots`
- `brain_traces`
- `brain_prediction_samples`
- `brain_option_events`
- `patch_memory_events`

Current telemetry schema version: `6`.

## Core Campaign

Path:

```text
experiments/results/brain_research/20260425_eco_informational_pm_gate_core/
```

Artifacts:

- `summary.json`
- `analysis.json`
- `reports/findings.md`

Run shape:

- seeds: `1, 2, 3, 4, 5`
- ticks: `7200`
- brain kind: `evornn`
- conditions:
  - `memory_patch_heritable`
  - `memory_patch_inputs_only`
  - `no_memory_input_only`
  - `memory_soft`

Paired result against the correct promotion control:

| comparison | births wins | final-creature wins |
|---|---:|---:|
| heritable PM vs inputs-only | 1/5 | 1/5 |
| heritable PM vs no-memory | 4/5 | 4/5 |

Decision: do not promote. PM beats no-memory, but it does not beat the matched inputs-only control.

## Smoke Verification

Patch-memory schema-5 smoke:

```text
experiments/results/brain_research/20260425_patch_memory_event_smoke/patch_memory_event_smoke/telemetry.sqlite
```

Observed:

- schema version: `5`
- `patch_memory_events`: `27752`
- tick range: `0..899`
- final state: `86 creatures`, `513 plants`, `0 births`, `94 deaths`

Schema-6 hidden-state smoke:

```text
experiments/results/brain_research/20260425_schema6_patch_hidden_smoke/schema6_patch_hidden_smoke/telemetry.sqlite
```

Observed:

- schema version: `6`
- `patch_memory_events`: `9640`
- `brain_prediction_samples`: `737`
- mean absolute `hidden_state_hash0`: `0.209`
- mean absolute `hidden_state_hash1`: `0.204`
- final state at tick `179`: `168 creatures`, `563 plants`, `0 births`, `12 deaths`

## Build And Test Results

Commands run:

```bash
python3 -m py_compile analysis/telemetry/evolution_telemetry/brain_matrix_analysis.py experiments/brain_architecture_matrix.py
cmake --build build/linux-debug --target sim_tests sim_app -j 4
ctest --test-dir build/linux-debug -R "TelemetrySystem" --output-on-failure
```

Result:

- build passed
- `TelemetrySystem`: `11/11` tests passed
- existing warning noise remains in unrelated compile units

## Definitions Of Done Status

### EvoRNN-PM Prediction Heads

Status: partially done, hypothesis rejected for promotion.

Done:

- prediction outputs exist in runtime path
- delayed actuals are logged
- errors are finite in completed runs
- prediction rows can be joined to genome/reproduction outcomes
- report explicitly rejects the prediction-head hypothesis for promotion

Not done:

- hidden-state probe has not yet beaten raw-observation-only in a patch microcosm
- schema-6 hidden-state probe needs a fresh 7200-tick campaign

### Personal Patch Memory

Status: partially done.

Done:

- memory slots are bounded and deterministic
- slots update from feeding experience
- slot summaries are exposed to the brain
- slot update telemetry is now written

Not done:

- no memory-blanking ablation has proven changed revisit or switching behavior
- no 4/5 matched-seed win over no-personal-memory control

### Option Persistence

Status: partially done.

Done:

- option state exists
- option transitions are logged
- raw/final brain action traces exist

Not done:

- option-disable ablation has not been run
- required context correlations have not been established

### Homeostatic And Empowerment Signals

Status: instrumentation-only.

Done:

- homeostatic, empowerment, and information-gain proxy values are logged/exposed

Not done:

- no future-control or survival correlation has been validated
- no sparse/random control has ruled out fake advantage

## Remaining Required Work

- Build the required microcosms:
  - delayed regrowth patch
  - risky feast patch
  - corpse bloom
  - invisible depletion
- Run negative controls:
  - sparse uniform
  - over-dense
  - random memory
  - no depletion
- Run schema-6 matched campaigns so hidden-state probe and patch-memory event summaries are available for all conditions.
- Add patch-memory blanking and option-persistence-disabled ablations.
- Add lineage persistence and strategy-diversity summaries.
- Decide again only after a fresh matched-seed campaign with the new telemetry.

## Current Decision

Do not promote EvoRNN-PM.

The correct next step is not to add prediction reward or fitness pressure. The correct next step is a fresh schema-6 microcosm campaign that tests whether hidden state, personal patch memory, and option persistence carry future-relevant information before downstream population divergence.
