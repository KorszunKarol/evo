# EvoRNN Patch-Memory Validation - 2026-04-25

## What changed

This pass upgraded the patch-memory brain work from a scaffolded behavior test to a
first-class recurrent controller path:

- `BrainKind::EvoRnn` is now part of the genome schema.
- EvoRNN genomes are generated, mutated, crossed over, distance-scored, trait-scored,
  and phenotype-built like MLP and NEAT brains.
- Brain inference evaluates EvoRNNs with persistent hidden state instead of the old
  generic smoothing path overwriting the recurrent core.
- Initial population seeding can be forced with `EVOL_INITIAL_BRAIN_KIND=evornn`.
- Personal patch memory, option state, raw-vs-final brain action telemetry, and scaffold
  mode separation remain active.
- The matrix runner now stores event type counts alongside brain, patch-memory, and
  memory-grid summaries for future runs.

The important calibration fix was not a scripted patch policy. The failed forced-EvoRNN
run showed starvation because founders had high recurrent compute cost and neutral action
heads. EvoRNN founder size/cost was reduced and the initial action-head bias now makes
basic eating/foraging easy enough for selection to act on. Patch leaving, route choice,
revisit behavior, danger response, and exploration remain evolvable output channels.

## Commands run

Build and focused tests:

```bash
cmake --build /tmp/evol-debug-build --target sim_app sim_tests -j 8
/tmp/evol-debug-build/bin/sim_tests \
  --gtest_filter='EvoRnnGenome.*:RuntimeContracts.EvoRnnPhenotypeBuildsAndRunsBrainInference:ScenarioBootstrapFeeding.InitialBrainKindFilterCanSeedEvoRnnOnlyPopulation'
```

Full suite:

```bash
ctest --test-dir /tmp/evol-debug-build --output-on-failure -j 8
```

Forced-EvoRNN 2400-tick matched matrix:

```bash
EVOL_INITIAL_BRAIN_KIND=evornn \
BRAIN_MATRIX_STEPS=2400 \
BRAIN_MATRIX_SEEDS=1,2,3 \
BRAIN_MATRIX_PRESETS=memory_patch_inputs_only,memory_patch_heritable \
python3 experiments/brain_architecture_matrix.py \
  experiments/results/brain_architecture_evornn_costcal_3seed_2400
```

Forced-EvoRNN 7200-tick endurance check:

```bash
EVOL_INITIAL_BRAIN_KIND=evornn \
BRAIN_MATRIX_STEPS=7200 \
BRAIN_MATRIX_SEEDS=1 \
BRAIN_MATRIX_PRESETS=memory_patch_inputs_only,memory_patch_heritable \
python3 experiments/brain_architecture_matrix.py \
  experiments/results/brain_architecture_evornn_costcal_seed1_7200
```

## Test results

- Focused EvoRNN contract tests: `3/3` passed.
- Full suite: `204/204` passed.

## Behavioral results

### Failed pre-calibration forced-EvoRNN check

Result path:
`experiments/results/brain_architecture_evornn_presets_3seed_2400/summary.json`

| Preset | Final creatures | Births | Deaths | Patch visits | Movement delta |
| --- | ---: | ---: | ---: | ---: | ---: |
| `memory_patch_inputs_only` | 4.33 | 0.67 | 176.33 | 37.95 | 0.037 |
| `memory_patch_heritable` | 5.00 | 1.33 | 176.33 | 70.43 | 0.318 |

This was a real failure: memory and patch visits existed, but recurrent founders mostly
starved before reproduction could sustain the population.

### Calibrated forced-EvoRNN 2400-tick matrix

Result path:
`experiments/results/brain_architecture_evornn_costcal_3seed_2400/summary.json`

| Preset | Final creatures | Births | Deaths | Patch visits | Max patch visits | Movement delta | Plants |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| `memory_patch_inputs_only` | 94.33 | 60.00 | 145.67 | 91.60 | 1744.00 | 0.034 | 670.67 |
| `memory_patch_heritable` | 120.33 | 80.00 | 139.67 | 158.25 | 2322.33 | 0.327 | 552.00 |

The heritable-memory mode improved final population by `+26.00`, births by `+20.00`,
and patch revisits by `+66.65` over input-only in the forced-EvoRNN population. It also
used more plants, so the sustainability tradeoff remains visible rather than hidden.

### Calibrated forced-EvoRNN 7200-tick endurance check

Result path:
`experiments/results/brain_architecture_evornn_costcal_seed1_7200/summary.json`

| Preset | Final creatures | Births | Deaths | Patch visits | Max patch visits | Movement delta | Plants |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| `memory_patch_inputs_only` | 194 | 302 | 288 | 44.99 | 2045 | 0.024 | 1186 |
| `memory_patch_heritable` | 464 | 623 | 339 | 192.78 | 3319 | 0.349 | 601 |

The 7200-tick seed-1 check shows a strong downstream effect: heritable memory produced
`+270` final creatures and `+321` births, with much higher patch reuse and a large
movement-policy divergence.

## Interpretation

The recurrent architecture is now connected end-to-end:

environment and memory fields feed perception and patch memory;
brain inputs drive EvoRNN state and option/action heads;
actions alter feeding, movement, reproduction, and resource use;
those differences appear in population, births, patch revisits, plants, and memory-grid
contrast.

This is no longer just nonzero telemetry. The forced-EvoRNN runs show downstream
survival/reproduction/resource divergence across ablations. The result is still not a
final scientific proof of open-ended ecological intelligence: the strongest 7200-tick
result is one seed because disk space was tight, and heritable memory increases plant
pressure. The next promotion gate should replicate the 7200-tick result across at least
five seeds after freeing disk space.

## Artifacts

- `experiments/results/brain_architecture_evornn_costcal_3seed_2400/summary.json`
- `experiments/results/brain_architecture_evornn_costcal_seed1_7200/summary.json`
- Telemetry DBs are under each run directory as `telemetry.sqlite`.

Disk was at about `858M` free after these runs, so larger matrices should wait until old
experiment artifacts are archived or deleted intentionally.
