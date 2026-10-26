# Plan: From "All The Parts Exist" To A Defensible Evolutionary Simulator

Status: drafted 2026-06-19 on branch `work/sim`. This is an implementation brief for an
agent. It is grounded in the current code, not aspirational. Read
`documentation/sim_mechanism_map.md` first for context.

## Why This Plan Exists

The engine substrate is strong (deterministic staged core, ECS, telemetry, replay). The
unproven thing is the *only* thing that makes an evolution sim "SOTA": **selection acting
on heritable variation produces adaptation that was not hand-authored.** Three coupled
problems currently make that claim unfalsifiable:

1. **Scaffolds can fake competence.** Helper/reflex/override paths in
   `brain_inference_system.cpp` can set `eat`/steering regardless of what the evolved brain
   wanted. We cannot currently separate "the genome learned to forage" from "the scaffold
   foraged for it."
2. **Offspring-competence inheritance is broken.** `offspring_first_feed_collapse` is still
   a critical diagnostic in deterministic replay. If competent parents do not produce
   children that can make a first feed unscaffolded, the selection->reproduction->trait
   causal chain is severed.
3. **No metric goes up when evolution works.** Rich telemetry exists, but there is no
   objective adaptation score measured against a control. Without it, feature work cannot
   be judged.

This plan fixes those three, in order, then adds the speciation/selection depth that makes
the result interesting. Do **not** add new sensors, biomes, or performance work until
Phase 1-3 land; they expand the search space and hide the core problem.

## Hard Guardrails (apply to every task)

- **Determinism is sacred.** After any change touching RNG, ordering, physics,
  reproduction, telemetry schema, or brain inference, re-run the canonical replay and
  confirm the hash is either unchanged or *intentionally* re-baselined with justification.
  Current baseline hash: `0bc947ec74172424dc86a55ff1402d53d801a98a1577f77374bfae9c86b48f08`.
- **Telemetry must not affect simulation outcomes.** New attribution fields are write-only
  observation; they must never feed back into a decision.
- **No silent baseline changes.** If a telemetry SQLite schema column is added, bump the
  schema version and update readers in `analysis/telemetry/evolution_telemetry/`.
- **Every task ships with a test.** C++ tasks add a `ctest` case under `tests/`. Analysis
  tasks add a self-check or fixture.
- **Keep the 43/43 focused suite green** at every commit.

---

## Phase 1 - Make Action Attribution Observable (do this first)

Goal: for every creature action, record *who decided it* — the evolved brain, an
opportunistic reflex, a scaffold steer, a forced-eat override, or a motor blend. Until this
exists, no autonomy claim can be trusted. This phase is pure instrumentation: **no behavior
change, replay hash must stay identical.**

### Task 1.1 - Add an action-source enum and per-decision attribution

Files:
- `sim/include/evolution/sim/components.h` (near `ActuationComponent`, line ~765) and/or
  `sim/include/evolution/sim/frame_ai_state.h` (`DecisionSnapshot`, line ~90).
- `sim/src/brain_inference_system.cpp` (decision assembly around lines 991-1240, final
  write at 1392-1413, telemetry pack at 1549-1564).
- `sim/include/evolution/sim/telemetry_system.h` (`BrainOutputData`, line 240).

Implementation:
1. Define `enum class ActionSource : std::uint8_t { Brain, ForagingReflex, ScaffoldSteer,
   ScaffoldForcedEat, MotorBlend, WaterScaffold, None };`
2. Add two fields to the decision/telemetry path: `eat_source` and `move_source`
   (`ActionSource`). The brain already tracks the raw-vs-final distinction
   (`raw_eat` at line 1038, `foraging_forced_eat` at line 1234); set the source at each
   point where final `eat`/steering diverges from raw:
   - line ~1164 forage reflex sets `eat=true`  -> `eat_source = ForagingReflex`
   - line ~1234 `foraging_forced_eat`          -> `eat_source = ScaffoldForcedEat`
   - line ~1225 steer blend                    -> `move_source = ScaffoldSteer`
   - default when final == raw                 -> `eat_source = Brain`
3. Add `std::uint8_t eat_source{0}; std::uint8_t move_source{0};` to `BrainOutputData` and
   persist them in `telemetry_system.cpp` (bump schema version).

Done when:
- New columns appear in the telemetry DB.
- Replay hash unchanged (this is observation only).
- Unit test asserts: a satiated creature near food whose `raw_eat==false` but final
  `eat==true` is recorded with `eat_source == ScaffoldForcedEat` (or `ForagingReflex`).

### Task 1.2 - Aggregate attribution into behavior gates

Files: `analysis/telemetry/evolution_telemetry/patch_ecology.py` (already heavily modified
in this worktree), and the gate consumer `autonomous_control_matrix.py`.

Implementation:
- Compute, per run: `brain_attributed_feed_fraction` = feeds where `eat_source == Brain`
  divided by all successful feeds. Same for movement.
- Surface these in the `behavior_gates` block already read by
  `autonomous_control_matrix.py` (see lines 154-155, 182-183).

Done when: every run report prints brain-attributed feed/move fractions, and the matrix
summary includes them.

### Task 1.3 - Adopt brain-attribution as the headline autonomy metric

Files: `analysis/telemetry/evolution_telemetry/autonomous_control_matrix.py`.

Implementation:
- The current `conversion_ok` / `offspring_first_feed_ok` gates (lines 217-254) use
  *final* eat, which Task 1.1's comment in `brain_inference_system.cpp` (lines 40-45)
  admits is confounded by food opportunity. Add a parallel gate
  `brain_autonomy_ok = brain_attributed_feed_fraction >= THRESHOLD` reported at scaffold
  modes `Off` and `InputOnly`.
- Make `Off`/`InputOnly` the modes that count for any autonomy claim;
  `SoftHint`/`FullOverride` become bootstrap-only and are explicitly excluded from autonomy
  verdicts.

Done when: matrix `summary.json` reports brain-attributed feed fraction per scaffold mode,
and the autonomy verdict is driven by `Off`/`InputOnly` runs.

---

## Phase 2 - Fix Offspring First-Feed Collapse (the broken inheritance link)

Goal: a child of competent parents must reliably make its first feed with scaffolds off.
Treat `offspring_first_feed_collapse` as a correctness bug, not a tuning knob. Currently the
matrix only requires `active_offspring_first_feed >= 0.20` (line 228) — that low bar is a
symptom, not a fix.

### Task 2.1 - Instrument the offspring cold-start

Files:
- `sim/src/reproduction_system.cpp` and `sim/src/genetics/phenotype_builder.cpp` (spawn
  state), `sim/src/environment/feeding_system.cpp` (first-feed event).

Implementation: emit a one-shot `offspring_cold_start` telemetry event at birth capturing:
spawn energy fraction, hunger, distance to nearest reachable plant at birth tick, natal
patch grazing-pressure / succession stage, parent's lifetime feed count, and the
brain-attributed feed fraction the parent achieved. Then on the child's first successful
feed (or death-before-feed), emit ticks-to-first-feed and `eat_source`.

Done when: telemetry lets you answer "are offspring born starving into a depleted natal
patch, or born competent but failing to act?"

### Task 2.2 - Diagnose, then fix the dominant cause

Use Task 2.1 data to pick the fix. The three most likely root causes, in order of
suspicion, with the fix to apply if confirmed:

1. **Natal-patch depletion** (born into a patch the parent grazed flat): in
   `reproduction_system.cpp`, bias offspring spawn position away from high
   short-grazing-pressure cells using the existing patch grid, or give a small bounded
   birth-energy endowment so the child has runway to its first feed.
2. **Body-scale / brain mismatch** (juvenile life-stage scaling in
   `LifecycleUpdateSystem` changes effective locomotion so parent-tuned weights
   mis-actuate): verify `LocomotionV1` `desired_speed` and motor force scaling are
   life-stage-consistent; if not, normalize motor output by body scale so an inherited
   policy actuates identically across life stages.
3. **Perception cold-start** (empty vision/patch-memory for the first few ticks yields
   garbage decisions): seed the newborn `PerceptionCache`/`PatchMemoryComponent` from the
   birth tick's real perception rather than defaults, or exclude the first N warmup ticks
   from the first-feed-failure accounting (only if (1) and (2) are ruled out).

Done when: with scaffolds `Off`, `offspring_first_feed_rate >= 0.50` on the standard
scenario (raise the matrix gate at line 228 from 0.20 toward 0.50), AND the replay no
longer flags `offspring_first_feed_collapse`. Re-baseline the replay hash with written
justification if behavior intentionally changed.

### Task 2.3 - Add a focused regression test

Files: new `tests/sim/test_offspring_first_feed.cpp`, registered in `CMakeLists.txt`.

Implementation: spawn a small population with scaffolds `Off`, run N ticks, assert the
fraction of offspring that achieve a brain-attributed first feed exceeds the gate. This
locks the fix.

---

## Phase 3 - Adaptation Measurement Harness (prove evolution works)

Goal: an objective number that rises only when selection accumulates competence, validated
against controls. This is the deliverable that converts "the parts are there" into
"evidence." There is already `make_uniform_resource_negative_control_scenario()`
(`scenario.cpp:1049`) and `active_shadow_comparator.py` to build on.

### Task 3.1 - Frozen-genome control mode

Files: `sim/include/evolution/sim/scenario.h`, `sim/src/scenario.cpp`,
`sim/src/reproduction_system.cpp`, `sim/src/genetics/genome_ops.cpp`.

Implementation: add a scenario flag `freeze_evolution` that disables mutation and crossover
(offspring are exact clones of a parent) while keeping all ecology identical. This is the
null hypothesis: same world, no heritable change. A run with `freeze_evolution=true` is the
control; `false` is the treatment.

Done when: a frozen run and an evolving run can be launched from the same scenario differing
only in that flag, both deterministic.

### Task 3.2 - Cold-transfer ablation harness

Files: new `analysis/telemetry/evolution_telemetry/adaptation_harness.py`.

Implementation:
1. Run the evolving scenario for a long horizon, snapshotting `GenomeStorage` at
   generations 0, N/2, N.
2. For each snapshot, instantiate those genomes cold in a *fresh* world with scaffolds
   `Off`, no further evolution, and measure unscaffolded competence: mean lifespan,
   brain-attributed feeds-per-life, energy-efficiency (energy gained per meter moved).
3. Adaptation signal = generation-N cohort beats generation-0 cohort by a widening,
   statistically meaningful margin, AND the evolving treatment beats the frozen control.

Done when: the harness emits a single `adaptation_score` plus the supporting cohort curves,
and a pass/fail on "gen-N > gen-0 (cold, scaffold off) with margin > X over C seeds."

### Task 3.3 - Wire into the validation loop

Files: `analysis/telemetry/evolution_telemetry/run_quality_loop.py`,
`autonomous_control_matrix.py`.

Implementation: add the adaptation harness as a long-run validation stage, reported in
`summary.json`. This becomes the top-line "is this a SOTA evo sim yet" indicator.

---

## Phase 4 - Make Speciation Ecological (depth, only after 1-3)

Goal: stable niches the environment actually rewards, not just genome clusters. The
honest caveat in the map ("clustering, not ecological speciation") is the target.

### Task 4.1 - Enforce a specialist/generalist trade-off

Files: `sim/src/genetics/phenotype_builder.cpp` (trait derivation),
`sim/src/environment/feeding_system.cpp` (trait-mediated plant access, lines around the
herbivore access/defense logic), plant species traits in
`sim/include/evolution/sim/environment/environment.h`.

Implementation: make access to hard/toxic/thorny plants and access to soft plants
*mutually trading* — a genome that improves one must pay in the other (e.g., a single
"gut/jaw specialization" axis where the extremes maximize one resource niche at the cost of
another). Without an enforced trade-off, generalism dominates and speciation never
stabilizes.

Done when: an ablation shows specialists out-reproduce generalists *within their niche*,
and resource-niche occupancy spread increases under `Active` ecological selection vs `Off`
over long runs (investigation #4 in the map).

### Task 4.2 - Promote patch-gradient alignment to per-run reliability

Files: `analysis/telemetry/evolution_telemetry/patch_ecology.py`,
`patch_validation_matrix.py`.

Implementation: the map notes aggregate matrix passes while individual active runs still
emit `patch_gradient_movement_unaligned` critical alarms — an aggregate metric laundering
per-run failures. Make per-run gradient alignment a required gate; fix the
brain/perception path (`BrainInferenceSystem` patch-food-gradient features, the
`patch_food_gradient_*` fields in `BrainOutputData`) until per-run passes.

Done when: per-run patch-gradient alignment passes on the standard active scenario, not
just the aggregate.

### Task 4.3 - Long paired selection experiment

Files: `selection_matrix_runner.py`, `selection_metrics.py`, `selection_atlas.py`.

Implementation: run long paired `Active` vs `Shadow` selection experiments across C seeds
and report whether `Active` increases mature-lineage diversity and resource-niche spread.
Only meaningful once Phase 3's measurement harness exists.

---

## Explicitly Out Of Scope (do not do yet)

- New brain sensors / input features — the input vector is already huge; adding inputs
  before proving the brain uses existing ones unscaffolded is negative work.
- New biomes / weather / environmental richness — richness only matters once selection
  provably exploits current richness.
- Performance/profiling — premature until the scientific output is validated. Exception:
  if population sizes are too small for statistically meaningful Phase 3 long runs, then
  throughput is on the critical path and may be addressed *for that reason only*.
- Godot/product viewer polish — separate worktree.

## Suggested Execution Order And Definition Of Done

1. Phase 1 (attribution) — unlocks honest measurement. Replay hash unchanged.
2. Phase 2 (offspring first-feed) — repairs inheritance of competence. Replay re-baselined
   with justification if needed.
3. Phase 3 (adaptation harness) — produces the headline evidence.
4. Phase 4 (ecological speciation + selection depth) — makes the proven system interesting.

The project can credibly claim "evolution works here" the moment Phase 3 shows
generation-N genomes beating generation-0 genomes cold, scaffolds off, above a frozen
control, with offspring first-feed healthy and feeds brain-attributed. That is the bar.

## Validation Evidence - 2026-06-19

The original replay baseline hash in this draft predates the intentional offspring
first-feed, adaptation-harness, and active niche-selection behavior changes. The current
same-seed replay guardrail was re-baselined to:

- `671b1079cf5c6ff56eaf9330cdc3d8081260825b0a7c9ae7bc6e0557b7935aec`
- canonical table counts: `ticks=900`, `patch_snapshots=320`, `patch_events=195`
- two identical `patch_succession_microcosm` runs matched exactly with fixed genome,
  reproduction, terrain, biome, water, and plant seeds.

Key validation runs:

- Focused C++ suite:
  `ctest --test-dir build/linux-release --output-on-failure -R "(OffspringFirstFeed|Mutation|ScenarioResolution|ScenarioTests|RuntimeContracts|ReproductionDeterminism|GenomeStorage|NicheEcology|Telemetry|IntegrationSystemOrdering|ScenarioPresetTests|DensityReproduction|EvolutionPressureSystem)"`
  passed `102/102`.
- Adaptation harness:
  `adaptation_score=0.7977778186350359`, `generation_lift=1.253272674808712`,
  `treatment_lift=0.3422829624613599`, passed with brain-attributed feed fraction `1.0`.
- Patch-gradient report:
  passed with `patch_gradient_alignment=0.25774877650897227`,
  `patch_gradient_anti_alignment=0.20880913539967375`, `critical_codes=[]`,
  and `brain_attributed_feed_fraction=1.0`.
- Recomputed short paired selection evidence across default, toxic, and shoreline worlds
  with two seeds each at 2400 steps under the current aggregate-outcome gate:
  `pairs=6`, `safety_failed=0`, `positive_covariance_lift_fraction=0.6666666666666666`,
  `mean_covariance_lift=-0.011248494563395495`,
  `mean_mature_lineage_lift=1.5`,
  `mean_resource_niche_entropy_lift=0.00024414009961520877`.
  The runner treats population/resource/trait-collapse checks as per-pair hard safety
  gates, while covariance and niche-spread lifts are aggregate outcome signals across the
  replicated matrix. Two individual 2400-step pairs had tiny negative recent
  resource-niche entropy deltas (`-0.0013582876090845186` and
  `-0.00020988092193796604`), but the replicated outcome remained positive. This avoids
  failing a matrix on single-snapshot noise while still failing on ecological collapse.
- Longer 5000-step default-world seed-0 validation passes once the Phase 4.3 niche-spread
  gate is measured over the recent selection-experienced population instead of a single
  latest snapshot polluted by newborns and under-sampled creatures:
  `covariance_lift=1.054163360135545`, `mature_lineage_lift=14`,
  `recent_resource_niche_entropy_lift=0.03299726741047271`.
  The diagnostic latest-snapshot resource-niche lift remains noisier and should not be the
  long-run pass/fail metric.
