# Module: Reproduction System

## Overview

`ReproductionSystem` performs deterministic mate search, crossover/mutation, funded offspring creation, and lineage/telemetry updates. Reproduction is a transfer of stored parental energy, not an energy threshold that creates a child for free.

The default product scenario uses sexual reproduction, disables density-based reproduction suppression, and requires successful feeding experience. Asexual fallback and density gates remain explicit diagnostic/scenario options.

## Files

- `sim/include/evolution/sim/reproduction_system.h`
- `sim/src/reproduction_system.cpp`
- `sim/include/evolution/sim/components.h` — reproduction, readiness, feeding-experience, lineage, and metabolism state

## Owned State And Inputs

`ReproductionComponent` owns:

- cooldown duration and current timer;
- mate-search radius;
- optional density-gate traits;
- `successful_birth_sequence`, the deterministic event sequence advanced only after a child materializes.

The system reads but does not own:

- `MetabolismComponent` reserve and capacity;
- `LifecycleComponent::reproduction_allowed`;
- authoritative `FeedingExperienceComponent` counts/history;
- genome and phenotype data used to estimate juvenile capacity;
- spatial indexes, lineage state, selection observations, and telemetry services.

`ReproductionReadinessComponent` is a current-tick derived cache. Mate search uses it to reject candidates without repeating all readiness work. It is not a second source of reproductive state.

## Funded Energy Model

Each parent derives an affordability estimate from its own juvenile maximum energy and first life-stage energy scale. The configured asexual or sexual starting-energy fraction selects that phenotype's desired reserve:

```text
child_start_energy = juvenile_max_energy * offspring_start_energy_fraction
required_parent_investment = child_start_energy / investment_efficiency
```

The current investment efficiency is bounded at `1.0`, so committed parent energy equals child starting reserve. The design permits an explicit efficiency loss, but never a gain above the parent debit.

Before mate contact, no energy moves. Readiness compares the parent's usable metabolic surplus with its expected contribution:

```text
usable_surplus = max(0, metabolic_energy - protected_parent_reserve)
sexual_expected_share = estimated_parent_phenotype_target / 2
```

The protected reserve covers one feeding-recency horizon (or at least one reproductive cooldown) at the parent's basal rate plus a conservative full-effort locomotion rate. It is therefore expressed in survival time and expected expenditure, not as a fraction of storage capacity. For sexual readiness each parent must be able to fund half of its own phenotype estimate. An explicitly enabled asexual fallback uses its single-parent estimate.

After crossover and mutation, the realized child's target may differ from both parent estimates. The successful mating attempt atomically debits each parent's metabolic reserve by at most half of the realized target and never crosses that parent's protected reserve:

```text
contribution_i = min(usable_surplus_i, realized_child_target / 2)
child_investment = contribution_a + contribution_b
```

The child receives exactly the committed investment at the current efficiency of `1.0`. A larger mutant can therefore be born underprovisioned without subsidy; a smaller mutant leaves all unspent energy immediately usable by its parents. `energy_threshold` and `reproduction_energy_threshold_scale` remain compatibility fields and do not price funded offspring.

## Readiness Gates

A parent is ready only when all enabled gates pass:

1. lifecycle permits reproduction;
2. cooldown timer has elapsed;
3. usable metabolic surplus can fund the estimated parent share while protecting survival reserve;
4. configured lifetime/recent successful-feed evidence is present;
5. optional density gates pass.

Successful-feed evidence is owned by `FeedingExperienceComponent`. A scenario may require all successful ingestion or only brain-attributed ingestion. Recent-feed checks use the bounded tick history and a deterministic tick window.

The density gate is optional. When enabled it can reject parents at a configured global carrying threshold or local density pressure. It is disabled in the product-default closure path because population shaping is not part of autonomous ecological viability.

## Mate Search And Selection

Ready parents query `CreatureSpatialIndex` within `mate_radius`. Candidate filtering requires the same current-tick readiness, lifecycle, feeding, affordability, and optional density contracts as the seeker. Long-range courtship sensing is broader: a timer-ready, feed-qualified adult advertises before its energy funding is complete. Only fully funded parents can mate, but an already-ready seeker can approach a prospective partner instead of requiring both animals to become ready while accidentally co-located.

Candidate acceptance combines:

- genome preference output or a deterministic trait-compatibility fallback;
- distance;
- remaining parent reserve relative to its protected reserve;
- lifetime fitness evidence;
- optional ecological-selection and founder-diversity effects only when their configured modes permit them.

The default ecological-selection mode is Shadow, so ecological scores are observed but do not alter acceptance or crossover contribution in closure evidence.

## Genome And Randomness Contract

Sexual reproduction crosses parent genomes and mutates the result. Asexual fallback, when explicitly enabled, clones and mutates one parent. `freeze_evolution` produces exact-clone controls while retaining the same resource and lifecycle mechanics.

Random seeds derive from:

- the scenario reproduction seed;
- stable parent identity, ordered deterministically for a sexual pair;
- each parent's successful-birth sequence;
- separate crossover and mutation tags.

Failed attempts do not advance the successful-birth sequence. The sequence advances in the deferred spawn materializer only after the child is successfully created. Thus allocation failures or rejected attempts do not perturb later reproductive random streams.

## Deferred Birth And Lineage

The system derives and inserts the child genome, atomically debits parental metabolic energy, and prepares a deferred creature-spawn command. The spawn becomes visible at the `CommitEcology` barrier. The debit remains at mating time because death commands are applied before deferred births; moving funding into materialization could otherwise create a child after its unfunded parents were settled.

Successful materialization:

- builds the child phenotype at the parents' midpoint;
- replaces bootstrap phenotype energy with the funded child reserve;
- creates stable identity, parentage, generation, and founder-lineage state;
- records birth-patch context and offspring investment;
- increments parent offspring counts and successful-birth sequences;
- emits spawn, lineage, cold-start, and trait telemetry;
- resets parent cooldowns.

Lineage event reconstruction uses stable entity IDs and parent links. EnTT entity values are not the persistent identity contract.

## Asexual Fallback

Asexual fallback is disabled by default. When a scenario enables it, it is only a mate-unavailability fallback and still obeys lifecycle, feeding, protected-reserve affordability, and optional density gates. It atomically funds the child from the single parent's usable metabolic surplus and receives no discounted or free energy.

## Death And Settlement Interaction

There is no persistent reproductive stock. Before mating, all energy remains ordinary metabolic reserve and is settled normally if the parent dies. After a mating commit, the child investment has already left the parents; centralized death settlement therefore exports only their residual metabolic reserve and gut substrate exactly once.

## Telemetry And Validation

The reproduction funnel records juvenile/adult counts, energy/timer readiness, attempts, successes, and density/mate/energy/feeding blocks. Lifecycle events record child funding, parents, generation, founder lineage, first feed, maturity, and death.

Required regression contracts include:

- mate-less and rejected parents retain all metabolic energy;
- child starting reserve never exceeds the atomic parental debit;
- sexual parent shares sum to the child investment;
- realized child reserve equals the exact committed debit, including underprovisioned large mutants;
- unused affordability remains immediately usable when the realized child target is smaller;
- lifecycle capacity changes do not fill energy;
- same seeds and stable identities reproduce births/genomes;
- failed attempts do not advance successful-birth sequences;
- density and asexual toggles are inert when disabled;
- default closure reconstructs every birth/death and shows descendant reproduction after founder turnover.

## Performance

A sexual pair that cannot fund its child retries every tick, and building the child (two genome unpacks, crossover, mutation) dominated reproduction cost in dense populations: about 6,800 discarded builds per birth in `product_viewer` at ~100 creatures. A blocked attempt therefore records the child's juvenile energy estimate keyed by both genome ids, the event seed, and `crossover_parent_order` (parental fitness affects the child only through which parent is fitter). Later attempts with the same key decide the energy block from that value without rebuilding the child. Entries not used for a full tick are dropped. The cache is a pure memo, so results are bit-identical with or without it, and it is excluded from the state digest.

Eligibility is linear in the creature population. Mate lookup uses the spatial index, and readiness caching prevents repeated genome/energy/gate work for rejected neighbors. Atomic funding is constant-time and allocates no persistent per-parent stock. Preference-network buffers are reused, but candidate collection currently creates per-search vectors and remains a measured optimization target. Deterministic candidate and RNG ordering is the correctness contract for any further optimization.

## Related Documentation

- [Scenario](scenario.md)
- [Components](components.md)
- [Environment Systems](environment.md)
- [Ecosystem Calibration](../architecture/ecosystem_calibration.md)
