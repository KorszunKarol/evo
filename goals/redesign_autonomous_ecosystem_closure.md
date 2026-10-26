# Redesign the ecosystem for autonomous generational closure

## Objective
Make the default ecosystem self-sustaining across generations without population rescue, culling, Active ecological-selection shaping, scripted population correction, or behavior fallbacks. Solve the underlying food, primary-production, energy, and ecological-feedback problem from first principles. New systems, replacement of weak mechanisms, and substantial redesign are allowed when evidence shows that the existing model cannot express a coherent, evolvable ecosystem.

Completion means the unchanged default configuration passes long, multi-seed generational-closure validation through the real simulation path, including founder turnover, sustained descendant reproduction, resource recovery, multiple surviving lineages, deterministic replay, and acceptable performance. A tuned parameter vector over conceptually incorrect mechanisms does not count.

## Context and fixed decisions
- Repository: `/home/karolito/evolution-sim`, branch `work/sim`. The worktree is intentionally very dirty with substantial uncommitted simulation work. Preserve and build on it; do not revert unrelated changes.
- Follow `AGENTS.md`. Use `$software-architecture` heavily for ownership, source-of-truth, dependency, and migration decisions. Use subagents for independent code inspection, ecological research, experiment design, and adversarial review, but verify important conclusions in the main thread.
- The deterministic fixed-tick staged core, deferred mutations, stable entity IDs, deterministic RNG derivation, funded reproduction, centralized death settlement, lifecycle telemetry, and simulation/viewer boundary are valuable foundations and should be preserved unless concrete evidence requires changing them.
- Ecological selection defaults to Shadow and must remain observational during closure proof. Rescue is disabled in the default. Do not introduce new safety nets disguised as ecology.
- Reproduction is now parent-funded and offspring commonly reach maturity. The dominant failure is ecosystem-level resource overshoot, not simply a reproduction threshold.
- A corrected 14,400-tick 300-founder run produced: population `300 -> peak 433 -> 11`, plants `1500 -> minimum 223 -> 599`, births/deaths `186/475`, all founders dead, living generation 4, offspring maturity `98.4%`, first-feed rate `86.6%`, and late replacement `0.27`. This proves real generational turnover but not closure.
- A 3,600-tick 120-founder probe on the corrected soil path produced population `120 -> 141`, plants `1500 -> 2144`, generation 2, first-feed `95.8%`, and maturity `98.5%`. Lower initial pressure helps, but lowering founder count alone is not an acceptable mechanism fix.
- Environment bootstrap previously overwrote the biome seed with the terrain seed. The current worktree preserves the independent biome seed; water hydrology is terrain-derived and has no independent random stream.
- The active one-layer `SoilVolume` previously started at zero, skipped diffusion, and ignored scenario baseline/regeneration/maximum nutrient settings. The current worktree initializes and updates it from resolved scenario settings and adds surface diffusion. Targeted soil/bootstrap tests pass, but the full suite must be rerun after all redesign work.
- Lean telemetry, `generational_closure.py`, and `calibrate_closure.py` exist. A Morris screen was intentionally stopped after 32/120 candidates because mechanism semantics were still changing. Do not treat those partial results as final calibration evidence.
- Current conceptual risks requiring explicit resolution:
  - Plant growth effectively treats soil nitrogen as plant calories. Nutrient mass and usable chemical energy do not have clear, separate semantics.
  - `PlantComponent.energy` is edible biomass, while `EcoPatchGrid` maintains independent virtual guild biomass initialized even where no plant entities exist. Sensors and growth policy can therefore observe a second vegetation reality.
  - The default uses `foraging_scaffold=full_override`; that can support diagnostics but cannot be the final proof of evolved behavioral autonomy.
  - Plant count caps, virtual carrying capacity, soil nutrient regeneration, plant energy, grazing history, and reproduction interact through delayed feedback without a documented stock-flow model or dimensionless operating envelope.

## Requirements
1. Define the authoritative ecosystem stock-flow model before tuning. Give every stock and flow explicit meaning and units: external primary energy, plant biomass/chemical energy, soil nutrients, water limitation, creature reserve/gut energy, reproductive investment, waste/litter/corpses, and dissipation.
2. Separate energy from nutrients. If primary production is retained, external light/climate energy must create plant chemical energy while nutrients, water, temperature, space, and phenotype constrain production. Nutrients may cycle; dissipated energy must not be recycled as if it were matter.
3. Establish one authoritative source for edible vegetation biomass. Patch-level biomass must either be a deterministic derived aggregate/cache of actual plants or be replaced/renamed as a distinct habitat variable that cannot claim to be edible biomass. No competing food realities are allowed.
4. Make local consumer-resource feedback emerge from actual availability, competition, assimilation, maintenance, movement, reproduction, and recovery. Do not use hidden global population targets, scripted replacement, rescue, or arbitrary anti-collapse multipliers.
5. Preserve funded reproduction and conservation invariants. Reproduction must transfer real parental resources into offspring; lifecycle transitions must not mint energy; deaths and plant turnover must settle matter/energy exactly once.
6. Make overload behavior ecologically meaningful. Low, nominal, and high founder pressure may produce different transients, but a viable default must recover after founder turnover rather than enter an irreversible grazing-starvation spiral. Initial founder count is an experimental condition, not a tuning knob that may conceal inadequate mechanics.
7. Provide proximal telemetry for dimensionless diagnostics, at minimum: consumer demand / renewable primary production, assimilated energy / metabolic plus movement expenditure, reproductive investment / lifetime net intake, actual edible biomass / local consumer demand, nutrient uptake / nutrient return, and resource recovery time after a grazing pulse.
8. Retain deterministic same-seed behavior and deterministic parallel reductions. New hot paths must use bounded allocations, compact data, predictable iteration, and measured costs appropriate for large populations.
9. The final product default must demonstrate closure with brain-controlled behavior using `input_only` or a stricter mode. `full_override` may be used only as a diagnostic control and may not be part of the final acceptance evidence.
10. Update significant architecture and mechanism documentation so future tuning cannot silently optimize no-op parameters, stale provenance, or duplicated state.

## Initial execution strategy
1. Inspect the current dirty worktree, `documentation/architecture/energy_economy_v2.md`, environment/plant/feeding/reproduction/patch code, telemetry contracts, and relevant tests. Reproduce or inspect the latest baseline before trusting older summaries.
2. Research established ecological energetics and individual-based modelling approaches relevant to this simulator, including primary production, nutrient limitation/stoichiometry, consumer-resource stability, dynamic energy budgets, and spatial biomass aggregation. Extract implementable invariants and trade-offs; do not stop at a literature summary.
3. Draw the actual current stock-flow graph from code. Identify every source, sink, conversion efficiency, duplicated stock, cap, delayed feedback, and unowned policy. Compare it with at least two coherent redesign options.
4. Use an architecture decision checkpoint to choose the smallest design that provides correct authority and units. Prefer bounded replacement over incremental patching if the current plant/patch model cannot enforce the required invariants.
5. Implement one end-to-end vertical slice and validate it in controlled microcosms before migrating the full default. A useful slice should cover external production, plant biomass, nutrient limitation, grazing transfer, creature expenditure, and nutrient return.
6. Expand to patch aggregation, seeding/reproduction, succession, telemetry, and the default scenario only after the vertical slice demonstrates conservation, recovery, and deterministic behavior.
7. Run targeted density/load experiments before any broad parameter optimizer. Establish a physically meaningful operating envelope, then resume Morris/Sobol/ABC or constrained Bayesian methods only for parameters that are active, identifiable, and mechanistically defensible.

## Adaptive decision framework
- Treat the proposed solar-energy/nutrient-limitation model as a strong hypothesis, not an untouchable prescription. Replace it if another model better satisfies explicit units, conservation, emergence, performance, and evolutionary possibility.
- Decide whether plants remain discrete entities at all scales, use discrete entities plus derived spatial aggregates, or require a hybrid biomass field. Compare accuracy, sensor truthfulness, mutation/evolution affordances, determinism, and scaling. Do not keep two authorities merely for compatibility.
- Decide whether succession and seed banks represent real latent ecological state or scripted spectacle. Retain them only when they causally affect actual organisms/resources and are telemetry-verifiable.
- Prefer dimensionless ratios and mechanistic bounds over arbitrary multipliers. When a parameter cannot be identified separately from another mechanism, redesign or group it instead of pretending optimization can recover a unique value.
- Use controlled experiments to distinguish insufficient total production, poor spatial access, excessive metabolic demand, harmful reproduction timing, and behavioral failure. Do not infer one from final population alone.
- Record material departures from the initial strategy with the evidence that justified them.

## Validation
- Unit/invariant tests:
  - no energy or nutrient creation outside declared external inputs;
  - bounded conversion efficiencies;
  - plant growth obeys resource limitations and capacity;
  - grazing debit equals source loss and bounded consumer credit;
  - reproduction and death settlement conserve declared stocks;
  - patch aggregates equal authoritative plant state within their stated update cadence.
- Mechanism microcosms:
  - plants without consumers approach a stable resource-limited state;
  - controlled grazing transfers the expected energy and nutrients;
  - low grazing reaches coexistence instead of a cap artifact;
  - a temporary heavy grazing pulse has measurable resistance and recovery;
  - unsustainable overload declines for mechanistic reasons without rescue, while nominal load recovers.
- Determinism: same configuration and seeds reproduce trajectory hashes; selected serial/parallel and worker-count comparisons agree where required.
- Product-default closure: at least 14,400 ticks, no rescue/cull/anomaly, selection Off or Shadow, all founders gone, living generation at least 4, sustained late replacement, multiple living founder lineages, healthy first-feed and maturity rates, population above the preregistered viability floor, plant/primary-production recovery, and exact event reconstruction.
- Generalization: use disjoint training and held-out seeds and test multiple founder loads, including the intended product default. Report every failed seed and one-sided failure-risk confidence bounds. Reusing held-out seeds requires locking a new test set.
- Behavioral autonomy: repeat finalist closure with `input_only` or stricter brain control and compare against `full_override` only as a diagnostic control.
- Performance: report p50/p95/p99 tick costs, soil/plant/feeding subsystem costs, memory, and telemetry backlog. Demonstrate that the redesign scales rather than merely passing a tiny microcosm.
- Regression: run the complete C++ suite and the Python telemetry/calibration tests.

## Non-solutions
- Fine-tuning basal, feeding, plant-growth, reproduction, or reserve multipliers before stock semantics and ownership are coherent.
- Declaring success because 120 founders survive while the intended default or modest load changes collapse.
- Adding more initial plants, raising caps, lowering reproduction cost, or lowering founder count as the sole fix.
- Rescue, culling, adaptive population targets, hidden carrying-capacity correction, scripted regrowth after crashes, free offspring energy, seed-bank spawning without resource funding, or Active selection used to prop up viability.
- Keeping virtual patch biomass and actual edible plants as independent authorities.
- Using `full_override` behavior as final evidence that evolved brains can sustain the ecosystem.
- Optimizing a no-op or unidentifiable parameter, a single seed, final population alone, or a weighted score that allows extinction/resource collapse to be averaged away.
- Producing only an architecture document, research report, parameter plan, smoke test, or partial mechanism without implementing and validating the real default path.

## Completion report
Return:
- the final stock-flow model and authority boundaries;
- research sources and the concrete design decisions derived from them;
- files and systems changed, including removed or superseded mechanisms;
- experiments run, raw baseline/finalist summaries, seed sets, and acceptance results;
- conservation, determinism, behavioral-autonomy, performance, and full-suite results;
- calibration methods used only after mechanism validation;
- material deviations from the initial strategy and their evidence;
- any genuine unresolved blocker or residual scientific risk without overstating completion.
