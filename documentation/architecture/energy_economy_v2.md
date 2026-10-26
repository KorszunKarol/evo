# Energy and matter economy

Status: implemented by the default scenario (`v2_active`), telemetry schema 19.

This document describes the runtime contract. It supersedes the earlier fixed-point,
detritus, and structure-compartment proposal that previously occupied this file.

## Model boundary

The simulation is an open energy system and a partially open nitrogen system.

- Light/climate is the declared external energy source. It creates plant chemical
  energy through primary production.
- Metabolism, movement, hydration, digestion inefficiency, plant turnover, and
  unharvested death energy dissipate or export energy. Dissipated energy never
  becomes soil fertility.
- Mineral nitrogen enters through biome soil forcing, moves through plants and
  creature guts, and returns to soil or crosses the boundary as a declared export
  when saturated soil cannot accept it.
- Water is externally forced toward a finite field capacity and leaves through
  evaporation and uptake. Water is limiting but does not yet have a conservation
  ledger.

Energy uses simulation energy units (`EU`). Nitrogen uses mineral nitrogen units
(`NU`). Rates are per simulated second unless a field explicitly says otherwise.
The audited storage is double-backed at component and ledger boundaries; the soil
voxel field is float-backed for locality and deterministically settles surface-
diffusion roundoff so a conservative transport does not appear as an ecological
source or sink.

## Authoritative stocks

| Domain | Authoritative stock | Owner | Meaning |
|---|---|---|---|
| Plant food | `PlantComponent.energy` | plant systems | Edible plant chemical energy (EU) |
| Plant matter | `PlantComponent.nitrogen` | plant systems | Nitrogen incorporated in that plant (NU) |
| Consumer reserve | `MetabolismComponent.energy` | metabolism/lifecycle | Immediately usable creature energy (EU) |
| Gut substrate | `DigestionComponent.substrate_by_species` | feeding/digestion | Harvested but unassimilated plant energy (EU) |
| Gut nitrogen | `DigestionComponent.nitrogen_by_species` | feeding/digestion | Nitrogen accompanying gut substrate (NU) |
| Soil nitrogen | `SoilVolume` surface nitrogen cells | soil/plant/death settlement | Mineral nitrogen available to plants (NU) |
| Soil water | `SoilVolume` water cells | water ecology | Local plant-water availability |

`EcoPatchGrid` is not a stock authority. Its food arrays are deterministic spatial
aggregates rebuilt from live `PlantComponent.energy`. Patch nutrient, moisture, and
seed-bank telemetry columns remain schema-compatibility channels and currently emit
zero. Patch grazing, danger, and corpse activity are decaying ecological memory,
not edible biomass or mineral matter.

## Stock-flow graph

```text
external light/climate
        |
        v
  plant chemical energy <---- funded parent plant energy
        |       |                    |
  grazing       | turnover           +--> child plant energy
        v       v
  gut substrate +------------------------> energy export/dissipation
        |
  bounded digestion
        v
  creature reserve --> movement/metabolism/hydration --> dissipation
        |
  successful mating --atomic parental debit--> child reserve + conversion loss

external soil forcing --> soil mineral N --> plant N --> gut N --> soil mineral N
                                                   \\--> declared boundary export
funded parent plant N ---------------------------------> child plant N
```

Internal transfers debit their source before crediting their destination. Energy
conversion efficiencies are clamped to `[0, 1]`. Reproduction estimates readiness
from each parent's own juvenile phenotype without moving energy. After a viable
pair produces the deterministic realized child genome, the mating transaction
debits at most half the realized target from each parent's usable metabolic surplus
while preserving a survival horizon priced from basal and bounded locomotor expenditure. A larger mutant can be born at a lower
reserve fraction and faces ordinary ecological selection; a smaller mutant leaves
unspent energy immediately usable. No free energy is created and mate-less adults
do not sequester reserve.

## Primary production

Plant growth applies external light energy subject to local co-limitations:

- mineral nitrogen availability and uptake;
- soil water stress;
- temperature/biome suitability;
- plant phenotype and growth rate;
- local patch space, with `max(0, 1 - biomass/capacity)` and no positive growth
  floor at capacity.

Nitrogen uptake transfers NU from `SoilVolume` into `PlantComponent.nitrogen`.
It does not provide calories. Light-driven gross production credits plant EU; the
limiting factors determine how much light can be captured. Plant seeding transfers
both EU and NU from a parent and is rejected when the child would exceed local
space. There is no unfunded patch colonization or live seed-bank spawning path.

Soil regeneration relaxes mineral N toward a biome baseline rather than saturating
every cell to its maximum. The measured increase is a declared external N input.
Surface diffusion is closed and conservative; deterministic float-roundoff
settlement restores only the pre-diffusion total.

Water recharge relaxes each surface cell toward a shore-dependent field capacity.
Evaporation is proportional to current water. Recharge and evaporation parameters
are fractional rates per second, preventing the former monotonic saturation path.

## Feeding and digestion

Herbivory is a staged transfer:

1. A truthful plant query identifies a reachable live plant.
2. The bite debits real `PlantComponent.energy` and proportional plant nitrogen.
3. Species-indexed gut EU and NU receive exactly the harvested amounts.
4. Digestion processes gut substrate at bounded power and efficiency.
5. Assimilated EU enters creature reserve only up to reserve capacity.
6. Digestion loss dissipates as energy. Released NU returns to local soil; NU that
   saturated soil rejects is removed from the gut and recorded as boundary export.

Patch opportunity and sensors are derived from actual plants, so behavior cannot
consume or navigate toward a second virtual vegetation reality. The product default
uses `input_only`: brains supply motion/eating decisions without hidden pursuit or
foraging overrides.

Consumer basal maintenance has two derived terms. Body maintenance follows the
allometric proxy `max(0.1, 0.025 * mass^0.75)`. Neural parameter/update cost remains
heritable and monotonic until it reaches one half of body maintenance. The ceiling
is required because neural parameters currently have no corresponding tissue-mass
stock or intake apparatus; allowing representation size to impose unbounded EU/s
made even forced foraging unable to meet maintenance. This is a bounded phenotype
proxy, not a population correction, and all charged energy still dissipates through
`MetabolismSystem`.

## Reproduction, lifecycle, and death

Creature reproduction uses atomic mating-time funding. Readiness requires enough
usable reserve for the parent-genome expected share, but moves no energy. A
feed-qualified adult may advertise for courtship while still accumulating that
share, avoiding an accidental simultaneous-readiness Allee effect. At commit, each
sexual parent contributes at most half of the realized child target and retains a
needs-based survival reserve. The child
receives exactly the combined committed debit at the current unit efficiency.
Unused capacity stays in ordinary parental metabolic reserve.

Plant reproduction transfers parent EU and NU. Lifecycle stage transitions change
rates and capacity but do not fill newly available capacity. Centralized biological
death settlement prevents duplicate settlement. Creature gut nitrogen and plant
nitrogen return locally when possible and otherwise become explicit N export.
Residual energy is not recycled as nutrient. Corpse-energy patch activity is only a
temporary ecological cue.

Population rescue, culling, adaptive population targets, reproduction density
gating, and asexual fallback remain available for diagnostics but are disabled in
the default closure path. Ecological selection defaults to Shadow and is
observational.

## Accounting and telemetry

`EnergyAccountingSystem` captures opening stocks before scientific systems and
closing stocks after settlement. `EnergyEconomyState` records declared flows during
the tick.

Energy closure:

```text
observed stored-EU delta - sum(declared signed EU storage effects) = closure error
```

Nitrogen closure:

```text
observed stored-NU delta - external NU input + boundary NU export = closure error
```

Opening discontinuities compare each opening total with the previous closing total
and expose mutations outside the scheduled scientific path. Schema 20 stores both
ledgers plus proximal ratios:

- consumer demand / renewable primary production;
- assimilated energy / metabolic and movement expenditure;
- cumulative reproductive investment / cumulative assimilation;
- edible plant energy / local consumer demand;
- nutrient uptake / nutrient return;
- measured resource-recovery duration and active state.

Closure validation rejects energy error above `1e-7 EU`, nitrogen error above
`1e-4 NU`, N or energy opening discontinuities, positive internal adjustment flows,
population/god-tool adjustments, rescue, culling, and anomalies.

## Scientific simplifications and residual risks

- Creatures do not yet have a body-structure or body-nitrogen compartment. Ingested
  nitrogen remains in the gut stock until returned/exported; reproduction therefore
  transfers energy but not creature body matter. This is explicit and should be
  replaced by a stoichiometric structure model before claims about organismal N
  budgets.
- There is no persistent litter/detritus stock. Plant cleanup and deaths settle N
  immediately and export/dissipate residual energy. Decomposer dynamics therefore
  cannot evolve yet.
- Water is mechanistically finite and limiting but not ledgered.
- Patch capacity is evaluated from the prior deterministic aggregate. Growth is zero
  at capacity and seeding is bounded, but simultaneous near-capacity growers do not
  yet receive an exact proportional space allocation.
- Product god tools can create deliberate boundary discontinuities. Autonomous
  closure evidence excludes command-driven ticks.

These limits are preferable to hidden or duplicated stocks: each missing
compartment is visible, and future extensions have a clear ownership boundary.

## Design basis

- Chapin et al., GPP/NPP terminology (`10.1007/s10021-005-0105-7`) motivated
  separating external production from consumer transfers.
- Droop quota models (`10.1111/j.1529-8817.1973.tb04092.x`) and resource
  co-limitation evidence (`10.1111/j.1461-0248.2011.01651.x`) motivated mineral N
  as a limiting matter stock rather than calories.
- Ecological stoichiometry (`10.1086/426598`) motivated explicit plant/gut N and
  declared return/export.
- Dynamic energy-budget individual models (`10.1046/j.1365-2656.2000.00448.x`)
  motivated reserve, gut, maintenance, and reproductive investment as separate
  stages.
- Consumer-resource enrichment instability (`10.1126/science.171.3969.385`) and
  spatial interaction work (`10.1086/432035`) motivated local resource feedback and
  load/pulse experiments instead of global carrying-capacity correction.
- ODD/POM guidance (`10.18564/jasss.4259`) motivated explicit entities, schedules,
  state variables, and reproducible validation contracts.
