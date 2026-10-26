# Fable 5.1 design-direction handoff

You are a senior C++ game-simulation architect. Help establish one shared technical direction for `/home/karolito/evolution-sim`. Do not implement code in this pass. Read `AGENTS.md`, this handoff, the feeding redesign specification at `/home/karolito/.codex-main/attachments/b3ac1cee-50b4-42b4-84c5-0db4504a9895/pasted-text-1.txt`, and the relevant current source before making a recommendation.

## Decision required

Choose the primary architecture for making this a deterministic, scalable evolution-simulation engine. We need a concrete direction and staged migration plan, not a list of unrelated optimizations. Challenge the assumptions below when the code or measurements contradict them.

The proposed north star is:

> Build a deterministic, data-oriented simulation frame that sustains 1,000 creatures at 30 Hz and supports 600 creatures at 60 Hz, with feeding as one parallel phase rather than a monolithic ECS loop.

The intended behavioral flow is:

`metabolism -> perception -> brain -> motor -> physics -> contacts -> feeding proposals -> deterministic resource resolution -> ordered side-effect commit`

## Repository and product constraints

- This is a long-lived Windows-first evolution sandbox, not a small benchmark.
- The simulation core must remain deterministic by default.
- Godot/rendering is a separate product lane. The simulation must communicate through snapshots and commands.
- Headless runs are used for tests, telemetry, performance sweeps, and long-run ecology validation.
- EnTT is currently used as the ECS. Do not assume replacing EnTT is justified without measurements.
- Preserve unrelated dirty work in the worktree. Do not reset or clean it.
- Keep legacy feeding available as a rollback/regression mode while the new path is validated.
- Prefer small, reversible commits and explicit migration seams.

## Hardware and benchmark conditions

- CPU: AMD Ryzen 7 5800H, Zen 3, 8 physical cores / 16 logical threads, 45 W mobile part, AVX2-capable.
- Development environment: WSL2. It is suitable for algorithmic CPU comparisons, but final frame-pacing claims must be repeated on native Windows because scheduling, power limits, and the eventual GPU/rendering lane differ.
- Four workers currently perform better than eight for the measured workload. More logical workers are not automatically better.
- Useful CPU utilization means substantial worker busy time with low idle/wait time and balanced chunks; aggregate logical-CPU percentage alone is not an acceptance criterion.

## What is already implemented

The feeding redesign is partially implemented and must be treated as existing behavior, not rediscovered:

- `FeedingMode` values: `Legacy`, `SnapshotParity`, and `ProbabilisticInteraction`.
- Value-only `FoodRecord`, `ConsumerRecord`, `FeedingContact`, `FeedingProposal`, and `FeedingOutcome` contracts.
- Dynamic food and consumer snapshots refreshed each tick.
- Continuous foraging outputs from brain/intent: food drive, risk tolerance, exploration, bite effort, target hint, and interaction rate.
- `ForagingState` target commitment, failed-attempt tracking, expected gain/risk, and target abandonment.
- Motor target-following behavior.
- Deterministic probabilistic attempts using stable IDs, tick, resource, and attempt sequence.
- Handling cost, toxin/thorn damage, feeding memory/experience, ecology signatures, patch grazing effects, telemetry, and deferred deaths.
- Dense food-record indices and cached plant positions.
- Parallel food/consumer snapshot preparation.
- Parallel probabilistic proposal generation using immutable batches, fixed consumer chunks, worker-local buffers, deterministic chunk-order merge, and reserved capacities.
- Compatibility fallback when the runtime AI frame is unavailable.

Recent feeding commits include `5934776`, `5e8a1ad`, `307c561`, `097a0f9`, `c03b00e`, `b24687c`, and `a1871da`.

## Measured evidence already available

Do not repeat these as if they were unknown:

- Release builds of `sim_app` and `sim_tests` succeed.
- Focused feeding, integration, ecology, energy, and conservation tests pass. One unrelated pre-existing failure remains in `ReproductionDeterminism.RealizedChildIsFundedAtomicallyFromUsableParentalEnergy`.
- Same-seed deterministic runs match across worker counts in sampled telemetry and energy-accounting rows. Different seeds produce different results.
- Energy closure is approximately `5.8e-10`; nitrogen closure is approximately `3.3e-05` in validated probabilistic runs.
- A real 600-creature, 300-tick probabilistic run exits successfully.
- At 1,000 creatures, 80 ticks, telemetry off, approximate wall times were:
  - 1 worker: `3.38 s`
  - 2 workers: `2.97 s`
  - 4 workers: `2.75 s`
  - 8 workers: `2.77 s`
- A sampled 600-creature run reported approximately:
  - total tick mean: `36.6–40.6 ms` depending on worker count/run
  - feeding: `20.7–22.2 ms`
  - vision: approximately `2.8–5.5 ms`
  - physics: approximately `2.75–2.83 ms`
  - telemetry: approximately `2.3–2.4 ms`
  - brain: approximately `2.3–2.5 ms`
- At 1,000 creatures, feeding has been measured around `35–45 ms/tick` depending on profile and run. The current target is therefore not met.
- Proposal parallelization gives a measurable wall-time gain, but feeding remains dominated by work outside the proposal math.
- Eight workers do not improve the workload over four, indicating scheduling overhead, serial work, memory behavior, or contention rather than a shortage of worker threads.

## Current architectural facts and gaps

These facts matter more than generic ECS advice:

- `FeedingSystem` still performs plant discovery, candidate filtering, interaction math, proposal production, resolution bookkeeping, and many downstream effects in one large workflow.
- The probabilistic path is scheduled after physics, but feeding still performs its own plant-radius spatial search. This is not yet a true physics-owned contact pipeline.
- Existing physics contact events are rigid-body events. Plants generally do not appear to be registered as ordinary rigid bodies, so simply reading existing physics events will not produce plant contacts without an explicit design for plant interaction geometry.
- The plant spatial index currently uses a fixed grid of `vector<vector<entt::entity>>` plus dense cached positions. It still exposes entity-oriented callback traversal rather than a compact cell-range API returning contiguous food-record indices.
- Feeding candidate generation still incurs broad-phase traversal and per-candidate decisions. Stable-ID lookup has been made lazy, but the dominant query cost remains.
- Probabilistic mode already consumes cached competition pressure when perception provides it, but legacy/fallback paths can still compute local niche pressure by spatially visiting creatures and looking up ECS components.
- Resolution proposals are sorted deterministically by resource, consumer, and attempt sequence, but the resource-resolution/side-effect path is not yet a fully isolated parallel resource-group phase.
- Downstream consequences are not completely centralized in an authoritative V2 commit path; some compatibility resolution and direct legacy-energy effects remain.
- The scheduler executes systems in ordered stages. It has job-level parallelism inside systems, but not yet a dependency-aware DAG that safely overlaps independent systems.
- Default scenario brain and vision intervals are often one tick. Deterministic cadence/LOD is available in some scenarios but is not yet the general product strategy.

## Existing performance target and the strategic question

The original feeding plan asked for:

- first redesign feeding target: `<20 ms/tick` at 1,000 creatures
- eventual feeding target: `12–15 ms/tick`
- full 1,000-creature tick: `<30 ms`
- 600-creature full tick: `<16.7 ms` where feasible
- at least 30% headroom

Assess whether these should remain exactly as written. A useful interpretation is:

- authoritative 1,000-creature simulation at 30 Hz: hard `<30 ms`, preferred p95 around `23 ms`
- 600-creature interactive lane at 60 Hz: p95 `≤16.7 ms`
- feeding proposal plus resolution at 1,000 creatures: first `<20 ms`, then approximately `10–12 ms`
- p99 and spike limits matter more than a favorable average
- a 30 Hz simulation with 60/120 Hz interpolated presentation may be preferable to forcing every brain, ecological, and plant system to run at display frequency

Recommend final numbers, including p50/p95/p99, CPU busy/idle/wait, load imbalance, memory, and deterministic digest requirements.

## Architectural options to evaluate

Give one primary recommendation after comparing these options:

1. **Shared dense interaction broad phase:** structure-of-arrays plant/creature records, sorted cell IDs, CSR-style cell offsets, and direct record-index ranges. Feeding and physics consume the same immutable per-tick spatial data.
2. **Physics-owned contacts:** physics or a shared interaction stage emits compact consumer/resource contacts after movement. Explain how plant geometry participates without turning every plant into an expensive rigid body.
3. **Active-target fast path:** committed targets use direct dense indices every tick; full opportunity searches run only on cadence or invalidation.
4. **Deterministic resource-group resolution:** proposals are grouped by dense resource index, each group resolves independently into worker-local outcomes, and the final commit is ordered.
5. **Spatial tile ownership:** partition world work into deterministic tiles with explicit border exchange and fixed-order reductions.
6. **Dependency-aware system scheduling:** overlap independent world, perception, brain, and ecology work only after explicit read/write contracts exist.
7. **Simulation cadence/LOD:** update expensive perception, brain inference, plant growth, and ecological fields at deterministic intervals while keeping movement/contact and authoritative accounting sufficiently frequent.
8. **Alternative designs:** include them only when they are materially better for this codebase and hardware.

For each option, discuss cache locality, allocation behavior, determinism, synchronization, memory cost, migration risk, and expected scaling. Do not recommend replacing the entire ECS without evidence.

## Required output

Produce:

1. A single recommended north-star architecture.
2. The first three experiments or implementation slices that would validate it. Do not repeat the measurements listed above.
3. A staged migration plan with small reversible commits and explicit rollback conditions.
4. A data-ownership and phase diagram in plain text.
5. Concrete performance and determinism gates for 600 and 1,000 creatures.
6. A list of assumptions that are facts, hypotheses, or unresolved risks.
7. A clear statement of what not to optimize yet.

The recommendation must leave room for richer brains, morphology, ecology, predators, reproduction, and future rendering. Optimize the underlying simulation engine rather than producing a benchmark-specific shortcut.

## Required challenge and reconciliation

Do not simply agree with this document or with an earlier proposal. For every important claim, label it **measured**, **inferred**, or **unverified**, and challenge it when the source code or benchmark evidence is insufficient.

In particular, address these questions explicitly:

- Is the approximately 75% serial fraction derived from total process wall time or steady-state tick samples? Explain how startup, telemetry, and system cadence affect the calculation, and state what measurement would confirm it.
- Is the current probabilistic V2 path executing both the dry-run outcome ledger and the older herbivore claim resolver? Trace the code and identify which path mutates state. Do not recommend removing either path until authority and parity are demonstrated.
- Can plants participate in a shared interaction broad phase without becoming rigid bodies? Compare a shared CSR interaction grid with adding plant colliders in terms of memory, update cost, contact semantics, and determinism.
- Does the proposed CSR layout actually remove the dominant cost, or merely replace one container while leaving expensive ECS lookups and trait calculations? Name the data that must be in the dense record for the change to matter.
- Is “registry touched only during build and commit” achievable incrementally? Identify every current kernel that reads or mutates ECS and give a migration boundary for each.
- Are 1,000-creature p95 `≤23 ms` and 600-creature p95 `≤16.7 ms` compatible with the desired simulation depth? If not, propose a principled cadence/LOD policy and quantify its behavioral risk.
- Does tile ownership naturally emerge from the CSR grid, or does it require explicit border exchange and cross-tile reduction rules? Give a concrete deterministic example involving a creature near a tile boundary.
- Is replacing the current `std::function`/mutex job dispatch worth doing before dense kernels exist? Estimate submission, wait, and execution costs and state the experiment that would justify it.

After challenging the claims, produce a reconciliation table with columns:

`claim | evidence | confidence | disagreement | decision | next validation`

End with one agreed implementation direction. If disagreement remains, identify the smallest reversible experiment that can settle it; do not hide uncertainty behind a broad rewrite.
