# Autonomous Ecosystem Closure — Chat Handoff

## Continue here

Repository: `/home/karolito/evolution-sim`
Branch/worktree: `work/sim`

Read first:

- `AGENTS.md`
- `goals/autonomous_ecosystem_closure_handoff.md`
- `goals/redesign_autonomous_ecosystem_closure.md`
- `documentation/architecture/energy_economy_v2.md`
- `skill://ponytail`

The worktree is intentionally dirty. Preserve unrelated changes. Do not reset, clean, or broadly revert.

## User goal

Make the default ecosystem self-sustaining across generations through the real simulation path. Validate `input_only` behavior, Shadow/Off ecological selection, deterministic replay, exact EU/NU accounting, plant recovery, founder turnover, descendant reproduction, multiple lineages, and held-out seeds/founder loads.

The user requested these mechanisms:

1. Remove the simultaneous-readiness mating bottleneck.
2. Expose stuck/path-efficiency feedback to `input_only` brains.
3. Make digestion capacity fair across species lanes.
4. Measure potential versus realized plant NPP in dense voxels.
5. Decide whether voxel-level nitrogen allocation is needed from measurements.
6. Add grazing-mediated production suppression only if grazing-pulse evidence justifies it.
7. Add delayed nitrogen return only if immediate deposition causes measurable spatial instability.

Hard constraints: no rescue, culling, scripted correction, hidden carrying capacity, free resources, free offspring energy, population targets, behavior fallback, or `full_override` as final evidence. Preserve deterministic fixed ticks, contact feeding, PlantComponent.energy as sole edible vegetation authority, and exact EU/NU conservation.

## Changes already made

### Reproduction

`sim/src/reproduction_system.cpp`

- Courtship advertisement/candidate discovery uses `mate_signal_ready` (timer + feeding signal), not full energy readiness.
- Final reproduction still requires atomic funded parental investment.
- Attempt path checks both parents' courtship signals and funding before committing.
- `FundFromParentalEnergy` permits unequal contributions while requiring the exact target before birth; no partial birth.
- Successful birth clears both parent mate signals.
- Asexual fallback block was preserved.

Important risk: the worktree already had a large reproduction diff. Inspect only localized hunks around the readiness/candidate gate, attempt guard, funding, and reset. Verify direct reproduction tests; several currently fail because the new readiness path and existing direct-test assumptions are not fully reconciled.

### Brain locomotion feedback

Files:

- `sim/src/brain_inference_system.cpp`
- `sim/src/motor_system.cpp`
- `sim/src/genetics/phenotype_builder.cpp`
- `sim/src/genetics/genome_storage.cpp`

Current intended contract:

- Preserve the original 8-feature proprioceptive prefix.
- Preserve legacy 150-input and 154-input genome feature positions.
- Append stuck and recent path-efficiency signals at the final two positions for current 156-input brains.
- Current founder budget is 156 inputs with 16 vision rays.
- Motor path efficiency is now a bounded EMA of recent displacement/target-speed efficiency, not lifetime accumulation.

A previous broken edit inserted two features mid-prefix and omitted speed/soil writes. That was repaired. Re-read the current source before editing and verify all feature-count assertions.

Known stale test:

- `RuntimeContracts.CurrentFounderSensorBudgetOwnsAllNavigationCues` expects 154 from `create_random`; current founder budget should be 156. Update the expectation or explicitly construct a 154-input legacy genome if the test is intended to test legacy compatibility.
- Keep the existing 150-input legacy coverage.
- Add/adjust a behavioral test proving the new inputs can affect `input_only` output if needed.

### Digestion

Files:

- `sim/include/evolution/sim/components.h`
- `sim/src/digestion_system.cpp`

`DigestionComponent` has a deterministic `digestion_cursor`. Digestion rotates the starting species lane so a low-index lane cannot monopolize all digestion power every tick.

Verify:

- two occupied species lanes both progress across successive ticks;
- EU/NU transfer remains exact;
- no lane can starve solely because of array index;
- no regression in gut capacity or assimilation accounting.

### Ecology experiment matrix

Added:

`analysis/telemetry/evolution_telemetry/ecology_mechanism_matrix.py`

It runs eight real simulation cases using existing scenario/telemetry paths:

- sparse/dense NPP;
- low/high competition;
- reversed plant-species ordering;
- stationary/moving grazing;
- stationary/moving nitrogen return.

It writes raw SQLite databases and `summary.json`, with predeclared criteria and EU/NU closure metrics. No plant/soil/patch equations were changed pending evidence.

Run:

```bash
PYTHONPATH=analysis/telemetry python3 -m evolution_telemetry.ecology_mechanism_matrix \
  --sim-app build/linux-release/sim_app \
  --out-root output/ecology_mechanisms
```

CLI help smoke check passed before handoff. The full matrix has not yet been run.

## Verified commands/results

Successful builds:

```bash
cmake --build build/linux-release --target sim_tests -j 4
cmake --build build/linux-release --target sim_tests sim_app -j 4
```

A focused run after restoring sensor ordering produced 41 passed and 5 failures. The failures were:

- `RuntimeContracts.CurrentFounderSensorBudgetOwnsAllNavigationCues` — stale 154 expectation; current founder is 156.
- `ReproductionDeterminism.EnergyCostDeducted`
- `ReproductionDeterminism.CooldownRespected`
- `ReproductionDeterminism.RealizedChildIsFundedAtomicallyFromUsableParentalEnergy`
- `OffspringFirstFeed.BrainAttributedFirstFeedRateStaysHealthyWithScaffoldOff`

A prior broader run had many sensor failures while the broken mid-prefix layout was present; those should be rerun after the current sensor contract is verified.

Earlier focused energy/reproduction tests passed 42 tests before later sensor/reproduction edits.

## Source-verified ecological facts

- `sim/src/environment/plant_systems.cpp`: each plant samples and debits the shared soil voxel independently. Dense voxels use serial first-claim nutrient allocation.
- `sim/src/environment/patch_ecology.cpp`: grazing fields update and decay, but `growth_multiplier` currently depends on actual biomass/capacity; grazing memory does not currently suppress NPP.
- `sim/src/digestion_system.cpp`: nitrogen is returned immediately through `SoilVolume::add_nitrogen_at()` at the organism's current position.
- These are observations, not automatic fixes. Run the matrix before changing equations.

## Required next sequence

1. Inspect current diff, especially the localized reproduction and sensor hunks.
2. Build `sim_tests` and `sim_app`.
3. Update/fix the 156-founder sensor assertion while preserving explicit 150/154 compatibility.
4. Run focused runtime, locomotion, vision, integration, reproduction, offspring-feed, and energy tests.
5. Fix direct reproduction-test assumptions without weakening funded reproduction or adding free energy.
6. Validate digestion fairness with a focused two-lane microcosm and conservation checks.
7. Run the ecology matrix and inspect `summary.json` plus raw SQLite data.
8. Promote voxel-level allocation only if dense/reversed-order data shows material unfairness that affects NPP/closure.
9. Add grazing NPP suppression only if controlled pulses demonstrate unrealistically fast recovery and the suppression improves resistance/recovery without permanent depletion.
10. Add delayed nitrogen return only if immediate deposition produces measurable spatial hotspots/instability that affect recovery; retain exact NU conservation.
11. Run full focused and complete C++/Python validation.
12. Run 3,600-tick development probes, then 14,400-tick closure runs on held-out seeds:

```text
564331594248209171
1535806017342959027
2611923443488327891
4739586130928401159
6983714095372648387
```

Use founder loads 120, 300, and 450; `input_only`; Shadow or Off selection; no interventions. Record births, deaths, peak/final population, founder replacement, late descendant births, lineages, first-feed/maturity, edible biomass/recovery, EU/NU error, replay hashes, p50/p95/p99 tick cost, telemetry backlog, and every failed run.

13. Update architecture/mechanism documentation only after measured decisions are settled.

## Do not claim completion yet

The implementation has partial progress, but ecology experiments, full conservation/determinism validation, long closure runs, and documentation/reporting remain unfinished. The next chat should continue from this file.
