# Complete Autonomous Ecosystem Closure

## Objective

Finish the autonomous ecosystem redesign in `/home/karolito/evolution-sim` on branch
`work/sim`. The unchanged product default must sustain real generational turnover and
descendant reproduction through the real simulation path for 14,400 fixed ticks, with
brain-controlled `input_only` behavior, ecological selection `Shadow` or `Off`, no rescue,
culling, scripted correction, free resources, hidden carrying-capacity control, behavioral
fallback, or default asexual reproduction.

Success requires founder replacement, sustained late descendant births, multiple surviving
founder lineages, healthy first-feed and maturity rates, plant/primary-production recovery,
exact EU/NU accounting, deterministic replay, acceptable performance, and generalization
across held-out seeds and founder loads. A tuned parameter vector or a single successful seed
does not count.

## Context and fixed decisions

- Read `AGENTS.md` and `goals/redesign_autonomous_ecosystem_closure.md` completely first.
- The worktree is intentionally dirty. Preserve unrelated edits and inspect before changing.
- Energy Economy V2 separates external primary energy from nutrient matter. Plant shoot EU,
  plant nitrogen, soil mineral N/water, creature gut substrate, creature reserve, funded
  reproduction, death settlement, and dissipation have explicit owners.
- `PlantComponent::energy` is the sole edible vegetation stock. `EcoPatchGrid` derives patch
  biomass and a fixed-support, zero-padded low-pass food field from live positive shoot EU;
  this field is observation-only and exposes no plant or best-patch identity.
- A plant's non-edible reserve (`resprout_reserve_energy`, capacity, and reserve N) is funded
  from existing establishment stock. A full reserve can internally resprout a grazed-to-zero
  shoot once; an incomplete reserve becomes terminal. NPP fills shoot capacity before reserve.
- Feeding is contact-limited and debits shoot EU/N only. Reproduction is parent-funded.
- The prior v25 exact-remote-food experiment failed through overshoot: population `300 ->
  peak 655 -> 82`, plants `1500 -> 0`, births/deaths `516/734`, and late replacement `0/204`.
- The strongest prior v23 run before the field/reserve redesign was `300 -> peak 592 -> 100`,
  births/deaths `423/623`, all founders replaced, generation 8, 46 lineages, late replacement
  `22/147 = 0.150`, EU error `4.21e-10`, NU error `4.09e-5`.
- Current focused validation after the field redesign and finite reserve passes 50/50 C++
  tests, including energy conservation, plant lifecycle, food-field authority, vision,
  descendant feeding, and funded adult mating. Python telemetry tests previously passed 7/7.
- Existing evidence artifacts are under `/mnt/x`; keep raw experiment databases and reports.
  Use fresh output/run IDs. Do not reuse a telemetry directory.

## Requirements

1. Add or preserve conservation tests proving no energy/nutrient creation outside declared
   inputs, bounded conversion, exact grazing/reproduction/death settlement, reserve transfer,
   and plant aggregate truth.
2. Run a preregistered 3,600-tick development probe with the real default, `input_only`, and
   Shadow/Off selection. Measure births, deaths, peak/final population, first-feed/maturity,
   edible plant biomass, local food cover, recovery, EU/NU closure, and p50/p95/p99 tick cost.
3. Only promote a development finalist if it clears explicit ecological gates: real births,
   healthy feeding/maturity, no conservation/replay regression, plant biomass at least 75% of
   initial at the probe boundary, and no consumer overshoot that leaves resources absorbing.
4. Run promoted finalists for 14,400 ticks on disjoint held-out seeds
   `564331594248209171`, `1535806017342959027`, `2611923443488327891`,
   `4739586130928401159`, and `6983714095372648387`, plus founder loads 120, 300, and 450.
5. Verify same-seed deterministic replay, serial/parallel agreement where required, telemetry
   backlog health, memory/performance scaling, and the complete C++ and Python test suites.
6. Update mechanism and architecture documentation whenever implementation or authority
   changes. Remove superseded exact remote-food mechanisms rather than leaving competing paths.

## Initial execution strategy

1. Inspect current status, build artifacts, changed files, and the complete original goal.
2. Rebuild `sim_tests`; run the focused 50-test filter and telemetry tests.
3. Review reserve implementation and accounting in the actual code, especially bootstrap,
   funded seeding, NPP allocation, cleanup, and telemetry schema compatibility.
4. Run the 3,600-tick probe with a fresh `/mnt/x` output directory and analyze it with
   `generational_closure.py` and the existing telemetry tools.
5. If it passes, run the 14,400-tick training/default finalist; if it fails, classify the cause
   from telemetry as production, access/encounter, metabolism, reproduction timing, or behavior
   before changing code. Do not tune blindly.

## Adaptive decision framework

The current biomass-field and finite-reserve design is the preferred starting point, not a
promise that it is sufficient. Replace or revise it only when controlled evidence shows a
coherent alternative better satisfies units, authority, conservation, evolutionary
possibility, spatial feedback, and performance. Preserve contact feeding and funded flows.

Treat food sensing, movement/search cost, handling/contact, assimilation, maintenance, and
reproduction as separate mechanisms. Do not restore exact omnidirectional nearest-plant
targeting or exact best-patch selection in the product path. Any parameter change must be
identified, mechanistically interpretable, and tested against both low and high founder load.
Record every material deviation and the evidence that caused it.

## Validation

- Focused and full C++ tests pass.
- Python telemetry/calibration tests pass.
- Controlled plant-only, grazing, reserve, digestion, reproduction, and overload microcosms
  demonstrate expected stock-flow behavior.
- Same configuration and seed reproduce trajectory hashes and closure values.
- Default `input_only` runs show founder replacement, descendant reproduction, multiple
  lineages, plant recovery, and no intervention/anomaly.
- Held-out seeds and founder loads meet hard gates; list every run, including failures.
- Report p50/p95/p99 tick timings, subsystem timings, memory, and telemetry queue health.

## Non-solutions

Do not declare success from a single seed, final population alone, `full_override` behavior,
lower founder count, extra initial plants, higher caps, lower costs, rescue/culling, hidden
population targets, free seed-bank spawning, immortal depleted plants, or a weighted score that
averages away extinction/resource collapse. Do not stop at documentation, a smoke test, or a
passing microcosm without the long real-default runs.

## Completion report

Return the final stock-flow model and authority boundaries; research sources and decisions;
files changed and superseded mechanisms; all experiments with raw artifact paths, seeds, loads,
and metrics; conservation/determinism/behavioral-autonomy/performance/full-suite results;
calibration methods used after mechanism validation; deviations from this route; and any exact
unresolved blocker or residual scientific risk. Mark the goal complete only when the required
default and held-out closure evidence exists.
