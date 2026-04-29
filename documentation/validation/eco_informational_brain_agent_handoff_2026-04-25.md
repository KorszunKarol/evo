# Eco-Informational Brain Agent Handoff

Date: 2026-04-25

Audience: an autonomous research and implementation agent working in `/home/karolito/evolution`.

Purpose: give the next agent a research-backed philosophy, architecture target, telemetry plan, experiment matrix, and strict definitions of done for developing and validating deeper creature cognition in the evolution simulation.

This handoff is intentionally strict. Nonzero telemetry is not success. A new brain is not successful because it exists, compiles, or produces more logs. It is successful only if it causes repeatable downstream differences in survival, feeding, movement, reproduction, population stability, lineage persistence, trait distributions, ecological resource use, or interpretable behavioral structure under matched-seed experiments and negative controls.

## Executive Direction

The goal is not to make creatures "go to food better."

The goal is to make creatures capable of evolving internal models of their world, preserving future options, regulating internal needs, remembering places, discovering temporal niches, and evolving different cognitive strategies.

That means the next research target should be:

```text
Eco-Informational Brain

evolved recurrent control
+ predictive latent state
+ personal patch memory
+ option-level actions
+ homeostatic/internal-state signals
+ telemetry-first intrinsic information signals
+ later bounded plasticity
```

The system should not hardcode patch intelligence. Do not implement rules like:

```text
if patch is depleted:
    leave patch
```

Instead, provide cognitive affordances that make such behavior evolvable:

- persistent internal state,
- personal place memory,
- prediction heads,
- option persistence,
- homeostatic signals,
- future-option and information-gain estimates,
- costs for larger brains and memory,
- strong telemetry that proves whether these affordances changed behavior.

## Current Project Truth

Read these existing project artifacts before changing code:

- `documentation/pro_plan.md`
- `documentation/validation/brain_type_ecology_matrix_2026-04-25.md`
- `documentation/validation/evornn_patch_memory_validation_2026-04-25.md`
- `documentation/validation/ecology_memory_environment_dossier_2026-04-24.md`
- `documentation/modules/brain.md`
- `documentation/modules/telemetry.md`

Known current findings:

- `BrainKind::EvoRnn` is already a first-class viable controller path.
- Ecological memory is connected enough to alter behavior, reproduction, plants, and population in some regimes.
- Raw ecological memory inputs alone have not yet shown a robust independent advantage.
- Soft/heritable memory scaffolds can improve births and final population, but may also increase plant depletion.
- Full hardcoded foraging overrides are positive controls, not evidence of emergent cognition.
- The main validation risk is false success: the system can look better because of scaffolded exploitation rather than because creatures evolved better internal strategies.
- The current acceptance bar should move from "memory changes outcome" to "brains develop interpretable, repeatable, ecological strategies without hardcoded patch policy."

Relevant maintained tooling:

```bash
PYTHONPATH=analysis/telemetry python3 -m evolution_telemetry ...
```

Current matrix/experiment entrypoints to inspect:

- `experiments/brain_architecture_matrix.py`
- `analysis/telemetry/evolution_telemetry/brain_matrix_analysis.py`
- `tools/qa/run_quality_loop.sh`

Likely code integration points:

- `proto/genome.fbs`
- `sim/include/evolution/sim/components.h`
- `sim/src/brain_inference_system.cpp`
- `sim/src/genetics/genome_ops.cpp`
- `sim/src/genetics/phenotype_builder.cpp`
- `sim/src/genetics/derived_traits.cpp`
- `sim/src/telemetry/telemetry_system.cpp`
- `sim/src/scenario.cpp`
- `sim/src/plant_growth_system.cpp`
- `sim/src/feeding_system.cpp`
- `sim/src/reproduction_system.cpp`
- `sim/src/evolution_pressure_system.cpp`

## Research Synthesis

This section summarizes the research direction used for this plan. It is not a license to implement everything at once. Use it to choose mechanisms that make cognition evolvable and measurable.

### Empowerment

Primary paper:

- Salge, Glackin, Polani, "Changing the Environment Based on Empowerment as Intrinsic Motivation", arXiv:1406.1767, https://arxiv.org/abs/1406.1767

Key idea:

Empowerment measures how much causal influence an agent's actions have over its future sensory states. In plain project terms:

```text
an empowered creature tends to keep future options open
```

In this simulation, high empowerment might correspond to:

- being near multiple reachable patches,
- having enough energy to choose between actions,
- staying out of traps and saturated danger zones,
- keeping access to useful sensory gradients,
- avoiding overcommitment to a depleted patch,
- preserving mobility and route options.

Implementation guidance:

- Start with a cheap deterministic approximation.
- Log it first.
- Expose it as an input only after the telemetry is credible.
- Make a heritable `empowerment_weight` only after it predicts survival or strategy differences.
- Do not use empowerment as a direct steering override.

Approximation candidates:

```text
local_reachable_patch_count
local_reachable_food_entropy
safe_heading_count
distinct_memory_gradient_count
energy_adjusted_action_space
danger_adjusted_mobility_score
```

### Predictive Information And World Models

Primary papers:

- Bialek and Tishby, "Predictive Information", arXiv:cond-mat/9902341, https://arxiv.org/abs/cond-mat/9902341
- Ha and Schmidhuber, "Recurrent World Models Facilitate Policy Evolution", arXiv:1809.01999, https://arxiv.org/abs/1809.01999

Key idea:

Useful memory is not raw history. Useful memory is compressed state that predicts future survival-relevant change.

Project translation:

```text
the brain's hidden state should become a small predictive belief state
```

The world-model result is especially relevant because it separates:

- representation of the present,
- recurrent prediction of future dynamics,
- compact controller over that recurrent state.

Do not add a large learned world model per creature now. Instead, add small prediction heads to EvoRNN and prove that successful lineages become better predictors.

Initial prediction heads:

```text
pred_food_gain_32
pred_hazard_32
pred_energy_32
pred_patch_value_256
pred_local_plant_density_256
pred_alive_256
```

The prediction heads should initially be logged only. They should not influence action or fitness until the telemetry proves they are meaningful.

### Active Inference And Information Gain

Primary paper:

- Millidge, Tschantz, Buckley, "Whence the Expected Free Energy?", arXiv:2004.08128, https://arxiv.org/abs/2004.08128

Key idea:

Expected free energy is commonly decomposed into extrinsic value and epistemic or information-seeking value, but the paper is also a warning that the mathematics is subtle.

Project translation:

Use the engineering idea, not the full active-inference claim:

```text
creatures may need to balance reward, risk, uncertainty reduction, and future control
```

Do not claim "active inference" unless the implementation actually matches that framework. For now:

- log uncertainty proxies,
- log information-gain proxies,
- expose them as optional inputs,
- later make weights heritable if they predict strategy differences.

### Homeostatic Reinforcement Learning

Primary paper:

- Laurencon et al., "Continuous Homeostatic Reinforcement Learning for Self-Regulated Autonomous Agents", arXiv:2109.06580, https://arxiv.org/abs/2109.06580

Key idea:

The agent should regulate internal variables, not maximize one external reward forever.

Project translation:

The creature should not simply eat as much as possible. A deeper organism should regulate:

- energy,
- hunger,
- toxicity,
- injury,
- fatigue,
- reproduction readiness,
- risk tolerance under need pressure.

First implementation step:

```text
homeostatic_deviation =
    energy_target_error
  + hunger_target_error
  + toxicity_penalty
  + injury_penalty
  + fatigue_penalty
```

Start by logging and exposing homeostatic signals. Do not create a handcoded "eat less when satiated" rule unless it is only a neutral actuator affordance or a configurable baseline control.

### Plasticity And Neuromodulation

Primary papers:

- Miconi, Clune, Stanley, "Differentiable plasticity: training plastic neural networks with backpropagation", arXiv:1804.02464, https://arxiv.org/abs/1804.02464
- Miconi et al., "Backpropamine: training self-modifying neural networks with differentiable neuromodulated plasticity", arXiv:2002.10585, https://arxiv.org/abs/2002.10585

Key idea:

Fixed recurrent state may not be enough for within-lifetime learning. Plastic connections can store experience, and neuromodulation lets the network decide when and where to update itself.

Project translation:

Plasticity is promising, but should be deferred until EvoRNN-PM is stable. When added, it must be:

- deterministic,
- bounded,
- cheap,
- reset/inherited by explicit rules,
- measurable through telemetry,
- protected from runaway self-modification.

Initial future design:

```text
effective_weight = base_weight + plasticity_alpha * hebbian_trace
hebbian_trace = bounded_decay_update(pre, post, neuromodulator)
```

The genome may later encode:

```text
base_weight
plasticity_alpha
plasticity_decay
neuromodulator_sensitivity
```

Do not implement this before the predictive-memory and option-persistence gates pass.

### Open-Ended Evolution

Primary paper:

- Packard et al., "An Overview of Open-Ended Evolution", arXiv:1909.04430, https://arxiv.org/abs/1909.04430

Key idea:

Open-endedness is not just novelty. It requires new entities, interactions, evolvability, major transitions, semantic change, or increasing functional complexity.

Project translation:

Do not optimize only average births. Track whether the system produces:

- different persistent cognitive strategies,
- different ecological niches,
- stable tradeoffs among strategies,
- lineages with different information-processing profiles,
- strategy-dependent resource use,
- generalization to shifted patch layouts.

This becomes a later quality-diversity or open-endedness layer. For the immediate work, collect the telemetry that makes those questions answerable.

## Target Architecture: EvoRNN-PM

The next serious brain architecture should be:

```text
EvoRNN-PM

PM = Predictive Memory
```

It should extend the current EvoRNN path without destroying existing controls.

### Layer 1: Structured Observations

Inputs should include current sensory features plus structured ecological and personal-memory features.

Ecological memory features:

```text
traffic_local
traffic_neighborhood_mean
traffic_local_minus_neighborhood
traffic_gradient_x
traffic_gradient_z

grazing_local
grazing_neighborhood_mean
grazing_local_minus_neighborhood
grazing_gradient_x
grazing_gradient_z

danger_local
danger_neighborhood_mean
danger_local_minus_neighborhood
danger_gradient_x
danger_gradient_z

corpse_nutrients_local
corpse_nutrients_neighborhood_mean
corpse_nutrients_local_minus_neighborhood
corpse_nutrients_gradient_x
corpse_nutrients_gradient_z
```

Patch/environment features:

```text
current_patch_id_or_embedding
patch_age_ticks
time_since_patch_entry
local_plant_density
local_plant_density_delta
recent_food_gain
recent_hazard_damage
recent_movement_cost
recent_patch_depletion
nearest_patch_bearing
nearest_patch_distance
```

Homeostatic features:

```text
energy_norm
hunger_norm
health_norm
toxicity_norm
fatigue_norm
reproduction_readiness_norm
homeostatic_deviation_norm
```

Action-history features:

```text
last_move_x
last_move_z
last_eat
last_attack
last_option
last_food_gain
last_damage
```

### Layer 2: Predictive Recurrent State

Use the existing EvoRNN hidden state as a small persistent belief state.

Recommended first size:

```text
16 to 32 hidden units
```

Avoid large recurrent cores until the current architecture proves a meaningful advantage after brain cost.

Add prediction heads:

```text
pred_food_gain_32
pred_hazard_32
pred_energy_32
pred_patch_value_256
pred_local_plant_density_256
pred_alive_256
```

These predictions should be logged with delayed actuals. Do not let them influence behavior at first.

### Layer 3: Personal Patch Memory

Each creature should have a small bounded episodic memory table.

Recommended first version:

```cpp
struct PatchMemorySlot {
    int patch_id;
    int last_visit_tick;
    float last_food_gain;
    float last_hazard_damage;
    float last_grazing_level;
    float last_plant_density;
    float last_depletion_signal;
    float last_recovery_signal;
    int visit_count;
};
```

Use 4 to 8 slots per creature.

At first, writes can be deterministic and automatic:

```text
on patch exit or periodic patch dwell interval:
    update slot with recent food, hazard, grazing, plant density, tick
```

Expose summaries to the brain:

```text
best_known_patch_bearing
best_known_patch_distance
best_known_patch_expected_food
best_known_patch_expected_risk
time_since_best_patch_visit
current_patch_remembered_value
current_patch_remembered_risk
current_patch_visit_count
most_recent_patch_depletion
```

Do not make the patch memory dictate action. It is an input, not a policy.

### Layer 4: Option-Level Actions

Primitive per-tick actions are too noisy for patch strategy. Add option-level outputs that persist for multiple ticks.

Primitive outputs remain:

```text
move_x
move_z
eat
attack
jump
```

New option outputs:

```text
forage_here
leave_patch
travel_to_remembered_patch
sample_unknown_patch
avoid_known_danger
rest_or_conserve
follow_traffic
break_from_crowd
```

Option persistence:

```text
minimum option duration: 8 ticks
default persistence range: 16 to 64 ticks
override allowed only when new option logit exceeds current option by a margin
```

Important:

- The brain chooses options.
- Options provide movement/action affordances.
- Options must not become hidden scripted policies.
- Always log raw brain outputs before option persistence and final action after all scaffolds.

### Layer 5: Information And Homeostatic Signals

Start with telemetry-only signals:

```text
empowerment_estimate
prediction_error
information_gain_proxy
novelty_proxy
homeostatic_deviation
ecological_depletion_cost
```

Then expose them as inputs.

Only later add heritable weights:

```text
empowerment_weight
curiosity_weight
risk_weight
homeostasis_weight
prediction_weight
ecological_conservation_weight
```

These traits should create strategy diversity, not immediate reward hacks.

## Telemetry And Interpretability Contract

The next agent should treat telemetry as part of the feature, not an afterthought.

### Prediction Telemetry

Add a telemetry stream or SQLite table equivalent to:

```text
brain_prediction_samples

tick
entity_id
lineage_id
generation
brain_kind
scenario
seed
patch_id
energy
hunger
health
option_id
hidden_state_norm
hidden_state_pca0_or_hash
hidden_state_pca1_or_hash
pred_food_gain_32
actual_food_gain_32
pred_hazard_32
actual_hazard_32
pred_energy_32
actual_energy_32
pred_patch_value_256
actual_patch_value_256
pred_local_plant_density_256
actual_local_plant_density_256
pred_alive_256
actual_alive_256
abs_error_sum
squared_error_sum
```

Delayed actuals can be resolved by a small ring buffer keyed by entity and tick.

Definition:

```text
Prediction is meaningful only if prediction error differs by brain type, lineage success, or ablation in a repeatable direction.
```

### Option Telemetry

Add:

```text
brain_option_events

tick
entity_id
lineage_id
brain_kind
old_option
new_option
option_age
option_strength
option_margin
patch_id
energy
hunger
local_grazing
local_danger
local_food_density
reason_code
```

Also summarize:

```text
option_duration_mean
option_duration_p50
option_duration_p95
option_switches_per_creature
patch_exit_after_leave_option_rate
revisit_after_travel_option_rate
food_gain_after_forage_option
hazard_after_avoid_option
```

### Patch Memory Telemetry

Add:

```text
patch_memory_events

tick
entity_id
lineage_id
event_type
slot_index
patch_id
old_expected_food
new_expected_food
old_expected_risk
new_expected_risk
visit_count
time_since_last_visit
food_gain_since_entry
hazard_since_entry
grazing_at_entry
grazing_at_exit
plant_density_at_entry
plant_density_at_exit
```

Run-level summaries:

```text
patch_revisit_delay_mean
patch_revisit_delay_p95
same_patch_revisit_count
cross_patch_switch_count
food_gain_per_patch_visit
hazard_per_patch_visit
plants_lost_per_birth
births_per_plant_lost
offspring_per_patch_depletion
```

### Brain Control And Scaffold Telemetry

Every run involving brain architecture must record:

```text
raw_brain_move_x
raw_brain_move_z
raw_brain_eat
raw_brain_attack
raw_option_logits
post_option_move_x
post_option_move_z
post_scaffold_move_x
post_scaffold_move_z
post_scaffold_eat
foraging_override_strength
memory_scaffold_strength
```

This is mandatory. It distinguishes emergent control from scaffold-dominated control.

Promotion rule:

```text
If the full override path is required for the effect, the result is not emergent brain cognition.
```

### Interpretability Experiments

Add offline analysis that can answer these questions:

1. Can hidden state predict future food, hazard, or survival better than raw observation alone?
2. Does prediction error decrease over lineage time?
3. Do successful lineages have lower prediction error than weak/extinct lineages?
4. Does blanking ecological memory change option choice?
5. Does blanking personal patch memory change revisit behavior?
6. Does disabling option persistence destroy patch-switching rhythms?
7. Do different lineages use different options or patch strategies?
8. Does a brain type preserve plants per birth better, or only reproduce harder by overgrazing?

Suggested probes:

```text
hidden_state -> future_food_gain_32
hidden_state -> future_hazard_32
hidden_state -> alive_256
hidden_state -> patch_exit_within_64
raw_observation_only -> same targets
raw_observation + hidden_state -> same targets
```

The hidden state is interpretable only if it adds predictive power beyond current observation.

## Experiment Directory Structure

Keep generated work clean and grouped.

Use:

```text
experiments/results/brain_research/<YYYYMMDD>_<campaign_slug>/
    configs/
    runs/
    sqlite/
    summaries/
    plots/
    reports/
```

Each campaign must include:

```text
configs/conditions.json
configs/seeds.txt
summaries/paired_seed_summary.json
summaries/condition_effects.csv
reports/findings.md
```

Do not scatter ad hoc CSVs, SQLite files, and text summaries into the repo root.

## Required Microcosms

The next agent should not validate deep cognition only in uniform worlds. Build and use microcosms where memory and prediction are actually useful.

### Microcosm A: Delayed Regrowth Patch

World structure:

- Patch A: high food, depletes quickly, regrows after delay.
- Patch B: lower food, stable.

Expected evolved strategy:

```text
exploit A, leave before collapse, use B or explore, return to A after recovery
```

Primary metrics:

```text
patch_exit_timing
patch_revisit_delay
food_gain_per_patch_visit
plants_lost_per_birth
prediction_error_for_patch_recovery
```

### Microcosm B: Risky Feast Patch

World structure:

- Safe patch: low food, low hazard.
- Risky patch: high food, hazard or toxicity pressure.

Expected evolved strategy:

```text
use risky patch conditionally based on hunger, health, resistance, and remembered risk
```

Primary metrics:

```text
risky_patch_entry_rate_by_hunger
hazard_damage_per_birth
offspring_per_hazard_damage
risk_conditioned_option_choice
```

### Microcosm C: Corpse Bloom

World structure:

- Deaths deposit nutrients.
- Nutrient-enriched areas become productive after delay.

Expected evolved strategy:

```text
remember corpse/nutrient areas and revisit after bloom delay
```

Primary metrics:

```text
corpse_patch_revisit_delay
food_gain_after_corpse_memory
prediction_error_for_delayed_bloom
lineage_persistence_in_bloom_users
```

### Microcosm D: Invisible Depletion

World structure:

- Two patches have similar immediate visual plant cues.
- One has hidden recent depletion or lower yield.

Expected evolved strategy:

```text
use history and memory rather than immediate vision alone
```

Primary metrics:

```text
depleted_patch_avoidance_after_experience
hidden_state_predicts_patch_value
personal_memory_ablation_effect
```

### Negative Controls

These are mandatory:

- sparse uniform world: memory should have little or no benefit,
- over-dense world: memory should saturate and lose contrast,
- random memory field: coherent memory advantage should vanish,
- patch world with no depletion: grazing-memory advantage should weaken,
- full override positive control: can show upper-bound exploitation, but cannot be promoted as emergent cognition.

## Experiment Matrix

Use matched seeds. Do not compare unrelated stochastic runs.

Minimum conditions:

```text
A. MLP, no ecological memory, no personal patch memory, no override
B. MLP, ecological memory inputs, no personal patch memory, no override
C. current NEAT/recurrent path, ecological memory inputs, no override
D. EvoRNN, ecological memory inputs, no personal patch memory, no override
E. EvoRNN-PM, ecological memory inputs, personal patch memory, no override
F. EvoRNN-PM, ecological memory inputs, personal patch memory, option persistence, no override
G. EvoRNN-PM, prediction heads logged, no prediction fitness
H. EvoRNN-PM, empowerment/homeostasis logged as inputs only
I. scaffold/override positive control
J. oracle or scripted patch policy upper bound, if implemented, clearly labeled as non-emergent
```

Most important comparisons:

```text
B vs D
D vs E
E vs F
F vs F_with_memory_ablation
F vs F_with_option_persistence_disabled
F vs random_memory_field
```

Minimum run shape for promotion:

```text
5 matched seeds
7200 ticks
144x144 density-restored patch world
same initial population and resource budget per paired seed
same output schema for every condition
```

Short 2400-tick runs are allowed only as smoke/candidate filters.

## Definitions Of Done

### Global Definition Of Done

A brain/ecology feature is done only when:

- source builds,
- targeted tests pass,
- relevant full sim tests pass or skipped tests are explicitly justified,
- same-seed determinism is checked for at least one representative condition,
- telemetry schemas are documented,
- matched-seed experiments are run,
- downstream outcomes are compared,
- negative controls are run,
- results are saved under `experiments/results/brain_research/...`,
- findings are summarized in `documentation/validation/...`,
- failures and null results are reported instead of hidden.

### EvoRNN-PM Prediction Heads Done

Done means:

- prediction outputs exist in the genome/runtime path,
- predictions are logged with delayed actuals,
- errors are finite and bounded,
- prediction telemetry can be joined to lineage and reproductive outcomes,
- prediction heads can be enabled in logging-only mode without changing behavior,
- successful lineages show lower prediction error than weak/extinct lineages in at least 4 of 5 matched seeds, or the report explicitly rejects the prediction-head hypothesis,
- hidden-state probes outperform raw-observation-only probes on at least one future target in a patch microcosm.

Not done:

- prediction columns exist but are not joined to future actuals,
- prediction values are constant or saturated,
- prediction error is not analyzed against lineage success,
- prediction affects behavior before logging-only validation.

### Personal Patch Memory Done

Done means:

- patch memory storage is bounded and deterministic,
- memory slots update on patch experience,
- slot summaries are exposed to the brain,
- slot update telemetry is written,
- blanking personal patch memory in a shadow/ablation run changes patch revisit or patch switching behavior,
- EvoRNN-PM with personal patch memory beats EvoRNN without personal patch memory in at least 4 of 5 matched seeds on one primary outcome and one behavioral precursor.

Primary outcomes:

```text
final population
births
mature offspring
lineage persistence
offspring per plant lost
offspring per hazard damage
```

Behavioral precursors:

```text
patch revisit timing
patch exit timing
cross-patch switching
food gain after revisit
depleted patch avoidance
corpse-bloom revisit
```

Not done:

- total births improve but path/revisit metrics do not diverge,
- population improves only under full foraging override,
- personal memory is present but never read or never affects choices,
- plant crash explains all gains.

### Option Persistence Done

Done means:

- option outputs are genome/runtime outputs,
- options persist for multiple ticks,
- option transitions are logged,
- raw logits and final actions are both logged,
- disabling option persistence reduces patch strategy metrics in matched seeds,
- option choices correlate with context in interpretable ways.

Required context correlations:

```text
leave_patch increases with recent depletion or low food gain
avoid_known_danger increases with remembered risk or local danger
travel_to_remembered_patch predicts actual movement toward remembered patch
rest_or_conserve increases with fatigue, injury, or low energy
```

These correlations are evidence, not scripts. The brain must still choose.

### Homeostatic Signals Done

Done means:

- homeostatic variables and target deviations are logged,
- the brain can observe them,
- food seeking, risk taking, and rest/conservation vary with internal state,
- creatures do not simply maximize food intake at all internal states,
- homeostatic behavior improves survival or efficiency in at least one microcosm without full override.

Not done:

- adding a hardcoded satiation rule and calling it cognition,
- improving births while worsening every sustainability metric,
- logging hunger/energy without analyzing behavior conditional on those variables.

### Empowerment Approximation Done

Done means:

- empowerment proxy is deterministic and cheap,
- proxy values are finite and non-saturated,
- proxy correlates with future option availability or survival before it is used by behavior,
- exposing the proxy as an input changes behavior only in environments where future options matter,
- sparse and random controls do not show a fake advantage.

Not done:

- direct movement toward high empowerment as a hardcoded rule,
- global constant empowerment field,
- expensive rollouts per creature per tick,
- claiming empowerment without validating future-control correlation.

### Plasticity Done

Plasticity is explicitly deferred until EvoRNN-PM passes prediction, personal memory, and option-persistence gates.

When attempted, done means:

- bounded deterministic traces,
- explicit reset and inheritance rules,
- telemetry for plastic trace norms and neuromodulator output,
- no runaway weights,
- matched-seed improvement in within-lifetime adaptation tasks,
- a non-plastic recurrent control run,
- a plastic but non-neuromodulated control run,
- a neuromodulated-plastic run.

Do not start plasticity by default. It is powerful, risky, and easy to make uninterpretable.

## Promotion Gates

A new brain architecture can be promoted only if all of these are true:

1. It improves at least one downstream outcome in at least 4 of 5 matched seeds in a patch microcosm.
2. A behavioral precursor diverges before the downstream outcome diverges.
3. It does not rely on full hardcoded foraging override.
4. It does not crash plants below the predeclared collapse threshold.
5. Sparse-world negative control shows weak or no advantage.
6. Dense-world saturation is detected by memory contrast metrics.
7. Random-memory control removes coherent benefit.
8. At 7200 ticks, it improves lineage persistence or trait/strategy shift, not only raw births.
9. Interpretability probes show that hidden state, personal memory, or options carry future-relevant information.
10. Results are documented with exact paths to telemetry and summaries.

Suggested quantitative thresholds for the first serious campaign:

```text
primary outcome effect: >= 10 percent paired improvement or clear nonparametric paired win in 4/5 seeds
plant sustainability: no more than 20 percent worse plants-per-birth unless explicitly justified by better lineage persistence
prediction: hidden-state probe beats raw-observation probe on at least one future target
option structure: median option duration > 1 tick and p95 duration clearly below runaway/stuck limit
patch behavior: patch revisit or patch exit metric differs in same direction in 4/5 seeds
```

If these thresholds fail, write that failure clearly. Do not tune until the run "looks good" without preserving the failed evidence.

## Autonomous Research Loop

The next agent should work in this loop:

1. Inspect current code and docs.
2. State the exact hypothesis.
3. Add only the minimal instrumentation or mechanism needed to test it.
4. Run targeted unit tests.
5. Run short matched-seed smoke.
6. Analyze SQLite telemetry.
7. Promote to 7200-tick matched-seed matrix only if smoke passes.
8. Run negative controls.
9. Write findings with exact paths.
10. Decide: promote, reject, or revise hypothesis.

Every loop must produce one of:

```text
validated mechanism
falsified mechanism
instrumentation gap found
environment confound found
performance/determinism blocker found
```

Avoid "interesting but inconclusive" as an endpoint. If inconclusive, define the missing evidence and collect it.

## Commands To Start With

Use existing configured builds when possible because fresh CMake configure may try to fetch dependencies over a restricted network.

Suggested inspection:

```bash
cd /home/karolito/evolution
git status --short
git log --oneline -n 10
find documentation/validation -maxdepth 1 -type f | sort
```

Suggested build/test path:

```bash
cmake --build build/linux-debug --target sim_app sim_tests -j$(nproc)
ctest --test-dir build/linux-debug --output-on-failure -j$(nproc)
```

If `build/linux-debug` is stale or missing, use an out-of-tree build only if dependencies are already available locally:

```bash
mkdir -p /tmp/evol-brain-build
cd /tmp/evol-brain-build
CC=/usr/bin/cc CXX=/usr/bin/c++ cmake /home/karolito/evolution -DCMAKE_BUILD_TYPE=Release
cmake --build . --target sim_app sim_tests -j$(nproc)
ctest --output-on-failure -j$(nproc)
```

Telemetry analysis should use the maintained package path:

```bash
cd /home/karolito/evolution
PYTHONPATH=analysis/telemetry python3 -m evolution_telemetry --help
```

Before a large matrix:

```bash
df -h .
du -sh experiments output build build-* 2>/dev/null
```

Keep output under:

```text
experiments/results/brain_research/<YYYYMMDD>_<campaign_slug>/
```

## Anti-Goals

Do not:

- declare success from nonzero telemetry,
- promote a result that requires full hardcoded foraging override,
- implement hardcoded patch policy and call it emergence,
- build a giant Transformer brain before small recurrent/predictive baselines are exhausted,
- let prediction heads affect behavior before logging-only validation,
- add plasticity before EvoRNN-PM is interpretable,
- trust aggregate births without plant/resource sustainability,
- compare unmatched seeds,
- tune thresholds after seeing results without documenting the failed gate,
- scatter experiment output across random directories,
- overwrite unrelated dirty worktree changes.

## What The Final Report Must Contain

The autonomous agent's final report should be a Markdown file under:

```text
documentation/validation/
```

It must include:

- exact git status summary,
- exact commit/hash used if available,
- changed files,
- build/test commands and results,
- experiment directory paths,
- matrix conditions,
- seeds,
- ticks,
- scenario definitions,
- telemetry tables used,
- paired-seed effect table,
- negative-control results,
- prediction/probe results,
- patch behavior results,
- sustainability results,
- lineage persistence results,
- clear pass/fail against each definition of done,
- what was rejected,
- what should become default, if anything,
- what remains risky.

Final report headline should be one of:

```text
PROMOTE: EvoRNN-PM shows repeatable interpretable ecological advantage
REJECT: EvoRNN-PM did not beat controls under matched seeds
INSTRUMENTATION BLOCKED: current telemetry cannot answer the hypothesis
ENVIRONMENT BLOCKED: microcosm design is confounding brain comparison
PERFORMANCE BLOCKED: architecture is too expensive for required validation
```

## Bottom Line

The next agent should not merely make creatures feed better.

It should build and test whether the simulation can evolve information-processing organisms:

```text
organisms that compress experience,
predict future ecological state,
remember places,
choose temporally extended options,
regulate internal needs,
preserve future agency,
and leave measurable lineage-level evidence behind.
```

That is the path from "better foragers" to genuinely interesting artificial organisms.
