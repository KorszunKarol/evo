# Brain Architecture and Patch Memory Validation - 2026-04-24

## Scope

This pass addressed the scaffold-interference problem in the patch-memory ecology:

- personal creature patch memory is updated from real plant feeding events,
- brain inputs include personal patch-memory features,
- brain outputs now include option/intention channels,
- raw brain outputs and post-scaffold outputs are visible in telemetry,
- foraging scaffold can be run as `full`, `soft`, `input_only`, or `off`,
- `memory_patch_heritable` now defaults to the soft curriculum,
- `memory_patch_inputs_only` is now true input-only/brain-control, with no steering override.

## Commands Run

Build:

```bash
cmake --build /tmp/evol-debug-build --target sim_app sim_tests -j 8
cmake --build /tmp/evol-debug-build --target sim_tests -j 8
cmake --build /tmp/evol-debug-build --target sim_app -j 8
```

Focused tests:

```bash
/tmp/evol-debug-build/bin/sim_tests --gtest_filter='EcologicalMemorySystems.*'
/tmp/evol-debug-build/bin/sim_tests --gtest_filter='ScenarioPresetTests.MemoryPatchScenarioUsesExplicitResourcePatches:EcologicalMemorySystems.ForagingScaffoldModesSeparateHintFromOverride'
```

Full test suite:

```bash
ctest --test-dir /tmp/evol-debug-build --output-on-failure -j 8
```

Behavior matrices:

```bash
BRAIN_MATRIX_STEPS=2400 \
BRAIN_MATRIX_SEEDS=1,2,3 \
BRAIN_MATRIX_MODES=full,soft,off \
python3 experiments/brain_architecture_matrix.py \
  experiments/results/brain_architecture_matrix_3seed_2400
```

```bash
BRAIN_MATRIX_STEPS=2400 \
BRAIN_MATRIX_SEEDS=1,2,3 \
BRAIN_MATRIX_PRESETS=memory_patch_ablation,memory_patch_inputs_only,memory_patch_heritable \
python3 experiments/brain_architecture_matrix.py \
  experiments/results/brain_architecture_presets_after_soft_3seed_2400
```

An earlier preset-level run in `experiments/results/brain_architecture_presets_3seed_2400` used a stale `sim_app`
binary before the scenario defaults were rebuilt. Treat that run as invalid.

## Test Results

- Focused ecological-memory tests: `7/7` passed.
- Scaffold/preset focused tests: `2/2` passed.
- Full suite: `201/201` passed.

## Scaffold Mode Matrix

Results from `experiments/results/brain_architecture_matrix_3seed_2400/summary.json`.

| Mode | Mean final creatures | Mean births | Mean final plants | Mean eat flip rate | Mean impulse delta | Mean patch visits |
|---|---:|---:|---:|---:|---:|---:|
| full | 85.67 | 55.00 | 425.67 | 0.595 | 0.824 | 347.57 |
| soft | 78.33 | 48.67 | 621.00 | 0.044 | 0.324 | 109.66 |
| off | 59.67 | 34.00 | 695.33 | 0.012 | 0.067 | 45.98 |

Interpretation:

- `full` remains a positive control, but it is still overriding the brain heavily.
- `soft` keeps most of the survival/reproduction lift while greatly reducing forced behavior and preserving more plants.
- `off` / brain-only is not yet strong enough. It is the honest emergence target, not the current promoted path.

## Preset Matrix

Results from `experiments/results/brain_architecture_presets_after_soft_3seed_2400/summary.json`.

| Preset | Mean final creatures | Mean births | Mean final plants | Mean eat flip rate | Mean scaffold strength | Mean patch visits |
|---|---:|---:|---:|---:|---:|---:|
| memory_patch_ablation | 85.00 | 54.67 | 436.67 | 0.585 | 0.520 | 346.50 |
| memory_patch_inputs_only | 59.67 | 32.33 | 691.33 | 0.017 | 0.000 | 55.26 |
| memory_patch_heritable | 78.33 | 49.00 | 615.00 | 0.033 | 0.207 | 112.94 |

Interpretation:

- The promoted heritable patch-memory preset now behaves like the soft curriculum: lower forced-eat rate, lower plant damage, still much better than true input-only.
- True input-only is currently too weak, confirming the controller/selection problem rather than hiding it.
- The system is now instrumented enough to distinguish scaffold exploitation from actual brain control.

## Current State

This is a meaningful architectural improvement, but not the final claim of emergent patch intelligence.

What is proven:

- Personal patch memory is written from real ecological events.
- The brain path receives patch-memory features and emits option channels.
- Telemetry can measure raw-vs-final policy interference.
- Full scaffold, soft curriculum, and true input-only modes are behaviorally distinct.
- Soft curriculum is a better default than full override for ongoing patch-memory validation.

What is not yet proven:

- Brain-only creatures do not yet sustain the same ecological benefit.
- Option channels are active but not yet visibly selected into differentiated strategies over these short runs.
- The current runtime memory core is deterministic and useful as state, but not yet a fully genome-encoded GRU/MGU brain kind.

## Next Acceptance Gate

The next professional promotion gate should be:

```text
memory_patch_inputs_only vs memory_patch_heritable vs full positive-control
5 matched seeds
7200 ticks
measure births, final creatures, final plants, patch revisits, eat flip rate, lineage persistence, and option/trait covariance
```

Expected healthy pattern:

- `full` may maximize births but should show high override and plant pressure.
- `heritable/soft` should approach `full` survival with much lower override and better plant preservation.
- `inputs_only` should improve over time only if recurrent/options/personal-memory selection is actually working.
