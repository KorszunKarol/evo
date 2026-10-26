# Plant ecology depth audit

Date: 2026-10-01. Scope: current working trees on `work/sim` and `work/graphics`, including uncommitted changes. This is an investigation and proposed implementation sequence, not a claim that the proposed mechanisms exist.

## Assessment

The simulation has a meaningful deterministic resource-vegetation foundation: habitat filtering, light-driven production, nitrogen transfer, water stress, grazing, funded reproduction, and protected resprouting stocks. It does not yet model a developing, structurally layered, evolving plant community. Improving assets alone cannot supply missing ecological structure. Conversely, several existing species differences are lost by the viewer, so simulation changes alone will not fix visual uniformity.

The immediate goal should be a small live shoreline whose visible plant composition, size, cover, and condition are explainable by simulation state. Do not start a wholesale botanical engine rewrite or add species merely to fill the screen.

## Version and preview distinction

The latest `work/sim` V2 plant production separates sunlight energy capture from soil nitrogen transfer. The graphics checkout inspected here retains an older growth implementation that converts nutrient uptake into energy. The native extension used for the recent graphics preview was built from that graphics checkout. The paused shoreline art study is also a static composition, rather than evidence of current live community dynamics.

Integrate the intended simulation changes through `dev`, then build the native product extension from that integrated state. Record the revision, dirty-tree provenance, resolved scenario, and seeds alongside subsequent ecology and viewer captures. A screenshot of the art study cannot validate recruitment, competition, or plant evolution.

## Actual plant representation

`sim/include/evolution/sim/components.h:236` stores species, edible shoot energy and nitrogen, protected resprout reserves, growth rate, seed timing, alive state, and feeding/contact radius. It has no developmental age, maturity, woody biomass, dynamic height, crown footprint, leaf area, or plant genome. Contact radius should not silently become canopy size.

`sim/src/environment/environment.cpp:860` defines eight fixed species: grass, reed, lily, fruiting shrub/tree, alpine moss, hard shrub, toxic fern, and thorn bush. Species differ in habitat, growth, feeding value, defenses, scalar height, and water affinity. Offspring retain the parent species; there is no plant trait inheritance or mutation. The fruiting shrub/tree's fixed height is 1.65 m, so it does not justify displaying mature forest conifers as equivalent simulated plants.

All plants are represented as individual entities. Whether a grass entity means one plant, a tussock, or a patch is not made explicit by a cover model. Define that unit before tuning apparent density. A grass entity may legitimately render many blades belonging to that clump; cosmetic detail must not add unaccounted ecological biomass or feeding opportunities.

## Bootstrap and ongoing ecology

| Dimension | What exists | Important limit |
| --- | --- | --- |
| Initial distribution | Seeded random cluster centers; positions uniform by area within clusters; slope, biome, and water habitat checks | Coarse eligibility and uniform species choice among eligible species; no continuous suitability or cover target |
| Production | V2 global deterministic light cycle, soil nitrogen uptake, water response, finite shoot capacity, reserve refill | No leaf-area-dependent light capture or vertically layered canopy interception |
| Competition | Local grid-cell edible-energy crowding reduces growth and seeding | Same generic multiplier across species; energy is a proxy for space, not measured cover or crown overlap |
| Recruitment | Parent-funded energy/nitrogen, local dispersal disk, establishment probability, slope/habitat/spacing/resource checks | No dormant seed bank, wind/water/animal dispersal, or seedling-to-adult lifecycle |
| Recovery and death | Finite protected reserve can fund resprouting; terminal depletion settles stocks | Drought slows growth and accumulates a timer but does not itself kill plants; no senescence or phenology |
| Succession | Patch stage classified from biomass and disturbance history | Stage labels do not implement plant community replacement or mature forest development |
| Soil | Active surface nitrogen and water, spatial sampling and transfers | One surface layer; no active P/K/pH or depth-specific root competition |

Sources: `environment_bootstrap.cpp:121`, `plant_systems.cpp:145`, `plant_systems.cpp:192`, `plant_systems.cpp:608`, `patch_ecology.cpp:114`, and `patch_ecology.cpp:562`, under `sim/src/environment/`.

The `product_viewer` scenario starts with 420 plants in 10 clusters of radius 8 m on a 64×64 terrain with 1 m cell spacing, and slows growth with scale 0.08 (`sim/src/scenario_registry.cpp:18`). The nominal entity density is about 0.10/m²; that is not a biological grass-blade density or a prediction of visible cover. Habitat rejection can reduce actual establishment. The default biome map does not generate Alpine, so all eight registered species need not occur.

Bootstrap clusters and ecological patches are different concepts. The ecological grid uses 8 m cells with capacity 80 in edible-energy units, not 80 plants or 80% cover. V2 recruitment uses local constraints and an unlimited global spawn budget; the configured 1,200 high-pressure plant count is not a hard cap in this path (`plant_systems.cpp:677`, `plant_systems.cpp:735`). Do not tune that setting expecting it to control V2 density.

## Correctness and observability findings

1. **Mixed patch identity.** Bootstrap stores placement-cluster IDs in `PlantComponent.patch_id` (`environment_bootstrap.cpp:171`). Recruitment stores ecological grid-cell IDs (`plant_systems.cpp:878`). `plant_patch_summaries` groups by this field (`sim/src/telemetry/telemetry_system.cpp:2470`), combining incompatible identities. Separate cluster provenance from ecological location, or derive grid location consistently. Preserve semantics deliberately for telemetry consumers.
2. **Species channels and resource buckets differ.** `guild_for_species()` uses `species_id % 8` (`patch_ecology.cpp:26`), while feeding uses registry resource buckets. Reed, for example, has species ID 1 but Shoreline bucket 2. The channels can represent species-indexed biomass, but must not be interpreted as resource-bucket biomass without an explicit mapping. Clarify labels and consumers before changing behavior.
3. **Seed-bank telemetry is a placeholder.** Patch seed-bank channels are zero, not a live dormant recruitment system (`patch_ecology.cpp:326`). Dead plants awaiting cleanup are also counted as “dormant” in plant patch summaries; that label is not evidence of dormancy.
4. **Explicit bootstrap species bypass habitat validation.** The `patch_species_ids` branch selects a species without the normal eligibility check (`environment_bootstrap.cpp:204`). It is not active in the default product scenario. Decide and test whether this is an intentional experimental override.
5. **God-spawned plants have a different lifecycle.** `SpawnPlant` creates `PlantComponent` but no `PlantSeedParams` (`sim/src/sim_api/evolution_sim.cpp:188`), so those plants do not enter normal recruitment. It also bypasses habitat/slope checks. Forced habitat placement can be valid for a god tool, but reproductive behavior and external stock introduction should be explicit.
6. **Viewer diagnostics are opt-in.** The product viewer defaults telemetry off. Its API resolves named scenarios plus explicit configuration, rather than automatically applying all headless `SIM_*` overrides. Viewer-specific scenario/telemetry environment hooks exist in `SimController.gd`; diagnostics must verify the actual resolved setup.

These findings warrant focused contract fixes and tests before treating existing patch reports as community-quality evidence. They do not establish that the complete simulation is broken.

## What the renderer loses

The snapshot contains stable ID, position, contact radius, energy fraction, species, biome, and water zone (`sim/include/evolution/sim_api/sim_snapshot.h:54`, `sim/src/sim_api/evolution_sim.cpp:380`). Visual scale is currently derived from contact radius; no physical developmental structure is exported.

In `work/graphics`, `game/native/evolution_sim/src/evolution_sim_node.cpp:237` packs only transforms for live plants. It derives displayed height from contact radius and edible-energy fraction. `game/scripts/PlantRenderer.gd:7` applies one authored grass mesh to every instance. Species identity is therefore unavailable to that mesh-selection path. Static world dressing and the shoreline study's forest props do not represent tracked ecological individuals.

The renderer should own authored meshes, material variation, stable cosmetic orientation, wind animation, batching, and LOD. The simulation should own identity, establishment, biomass, growth form, developmental size, cover, resource competition, reproduction, and death. Cosmetic wind need not alter the scientific simulation unless physical wind effects become a modeled feature. Cosmetic subinstances must remain tied to simulated clump/cover state.

## Recommended implementation sequence

### Pass 1: establish one trustworthy live path

- Reconcile the current simulation and native product build through the integration checkout; preserve existing dirty work.
- Correct patch identity semantics and document species-channel/resource-bucket mapping. Add focused tests for bootstrap/recruit telemetry agreement and god-spawn lifecycle.
- Add a live shoreline diagnostic that reports initial and subsequent species composition, occupied grid cells, births/deaths, and resource stocks. Save resolved scenario/build provenance.
- Carry existing species and condition through batched renderer buffers; select distinct grass, reed, aquatic, fern, and shrub asset families. Retain stable IDs for cosmetic variation and interpolation.

Acceptance: visible live plants correspond to snapshot species and positions; births/deaths agree with counts; cosmetic render changes leave same-seed simulation results unchanged. Compare gameplay captures with the paused art study and measure native frame-time percentiles.

### Pass 2: add plant structure that has ecological consequences

Define an herbaceous entity as a clump/tussock or explicit cover unit, and woody plants as individuals. Keep contact radius distinct from structural footprint. Introduce the minimum developmental state needed for height, crown/cover, establishment, and maturity, with explicit biomass/stock relationships. Avoid simply renaming edible energy as total woody biomass or mapping hunger-related depletion directly to arbitrary whole-tree shrinking.

Start with one herbaceous form and one shrub form. Derive size consistently from funded state and species traits; emit those dimensions in the snapshot. Grow and recruit them through the existing stock accounting rather than inventing separate renderer growth.

Acceptance: a recruit is visibly and ecologically distinct from an established plant; height/cover changes follow funded growth; grazing can reduce foliage without erasing unrelated structural mass; energy and nitrogen closure remain correct.

### Pass 3: make the distribution emerge from local conditions

Use continuous moisture suitability and establishment response rather than only allowed/forbidden habitat masks. Add coarse spatial cover/light competition with height differences, then sustained-stress turnover. Keep dispersal local and funded initially; introduce seed-bank persistence or transport only where a measured recruitment problem warrants it.

Prefer compact grid aggregates and deterministic ordered updates. Avoid all-pairs crown/root checks and shared mutable RNG. Estimate and measure cost before increasing ecological update frequency or introducing more entities.

Acceptance: matched wet/dry, shaded/open, and grazed/ungrazed scenarios produce interpretable differences in recruitment, composition, cover, and recovery across multiple seeds. No prescribed succession outcomes or arbitrary population replenishment.

### Later work

Heritable plant traits and mutation, seasonal phenology, mature tree/deadwood dynamics, richer dispersal, and depth-specific roots should follow a validated representation and feedback loop. Extra chemical nutrients are not the highest-priority fix for current visual uniformity.

## Validation and limits of this audit

Two delegated read-only audits were synthesized and key representation, bootstrap, crowding, snapshot, buffer, patch identity, channel mapping, and command-path claims checked against source.

The existing Linux release test binary passed 18 focused tests covering plant species mapping, water-stress growth suppression, solar-energy/nitrogen separation, patch-capacity suppression, funded seeding, and reserve accounting/resprouting. Execution took approximately 62 ms. That binary was built on 2026-09-10 after the inspected plant-system changes, but it is not a fresh build of the entire current dirty tree. No new long-run ecological campaign or fresh integrated Windows validation was performed in this audit.

Existing tests do not demonstrate realistic community structure. `SpeciesDistributionByBiome` checks presence rather than composition; a shoreline count assertion against zero cannot prove shoreline occupation. Historical April water telemetry predates the current V2 implementation and is not current validation.

For subsequent behavior changes, compare baseline and candidate on the same seeds and run durations, plus held-out seeds. Measure species/growth-form composition, occupied-cell fraction, actual cover once defined, size distribution, shoreline recruitment, birth/death causes, stress recovery, nitrogen closure, energy flows, deterministic replay, entity count, tick p50/p95/p99, and native viewer frame times. Use simulations long enough to include recruitment and turnover; save gameplay screenshots at fixed cameras and simulation times. Calibrate numerical quality targets from baseline evidence rather than claiming realism from a successful export or a single attractive frame.
