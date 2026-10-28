# Evolvable body plan

Status: implemented on `work/sim`. Results (inconclusive: the world goes extinct before selection can act):
[morphology_evolution_results.md](morphology_evolution_results.md).

## Why

Before this change a creature body was one of three primitives (sphere, vertical
capsule, box) with founder-only size: mutation never changed `body.size`, and
the physical ecology traits were linear blends of trait latents that included
colour (`water_mobility` and `armor` read the blue channel). `ecology.armor`
reduced no damage. Body form was therefore standing founder variation sorted
by selection on arbitrary proxies; no new form could arise. The renderer then
classified the three primitives into six hand-authored archetypes.

## World measurements (Phase 0)

Source: [niche_survey_product_viewer.json](data/niche_survey_product_viewer.json),
`tools/ecology/niche_survey`, default `product_viewer`, serial, 10 sim-minutes.

- World: 64 x 64 one-metre cells. By area: 74.6% dry (<5 cm); wading band
  0.05-0.8 m deep 11.1%; deeper water 14.3%. Slopes are steep: 37.5% of dry
  cells exceed 20 deg.
- Creatures already use water: 34.6% of creature-seconds and 30.7% of feeding
  events are in water deeper than 5 cm; the largest share is deeper than 1.6 m.
- Plants have no height; the feeding test is a planar reach distance. A
  "reach tall plants" niche does not exist, so neck length acts only through
  planar feeding reach. No plant heights were added in this task.
- Population (known issue, unchanged here): 62 at 30 s, peak 223 at 180 s,
  28 at 600 s. Lineage depth is about 4 generations per 5 minutes
  (`max_age_seconds` = 160).

## Genome

`Body.plan` (`BodyPlan`, optional; absent in legacy genomes):

| Gene | Range (world m) | Meaning |
|---|---|---|
| `segments[i].length` | 0.06-0.60 | trunk segment length, front to rear |
| `segments[i].girth` | 0.06-0.60 | trunk diameter |
| `segments[i].legs` | bool | the segment carries one leg pair |
| `segments[i].leg_length` | 0.04-1.20 | hip-to-foot length |
| `segments[i].leg_thickness` | 0.015-0.15 | limb diameter |
| `neck_length` | 0-0.80 | |
| `tail_length` | 0-0.90 | |
| `armour` | 0-1 | dorsal shell coverage |
| `mouth` | 0.1-1 | relative gape |

1 to 8 segments. `mass_density` and `color` stay on `Body`. `shape` and `size`
remain for legacy genomes: a genome without a plan develops the plan given by
`LegacyBodyPlan(shape, size)`, so stored and test genomes keep working.

## Development

`DevelopBody(BodyPlanGenes, density) -> DerivedMorphology` is pure and runs once
per genome (phenotype build); the result is a POD component. It computes the
envelope (L, H, W), mass (density x volume of trunk cylinders, limbs, neck,
tail, armour shell), leg pairs, hip height, centre-of-mass height, support
half-width, feeding reach and swim form. The collider is an AABB with a square
footprint `max(L_trunk, W)` and height H, so it is heading invariant.
Mass, trait latents [0..2] and the collider come from this envelope; legacy
size-based paths are no longer used for creatures.

## Consequences (scaling laws)

All coefficients are fixed in `body_plan.cpp` and evaluated once at birth.
Reference constants are the median of 1000 default founders. Calibration
matches the pre-body-plan founder phenotype measured in the default world (see
[results](morphology_evolution_results.md#calibration-fix-found-by-this-experiment)):
volume-to-mass is the legacy factor x1.2 (median founder 1.57 kg generator,
~1.66 kg in world), top speed 11.5 m/s for the reference hip 0.27 m, transport
cost x0.885 (the lost 1.13 movement efficiency), and structural maintenance
normalised to 1.0 for the median founder. Only exponents come from the cited
laws. Mass keeps the pre-existing 0.5 kg floor, so plans lighter than that do
not save mass-dependent costs.

- **Speed.** `v_max = v_ref * sqrt(h_eff / h_ref)`: dynamic similarity at equal
  Froude number (Alexander & Jayes 1983). Legless bodies use `h_eff` equal to
  a quarter of the girth (undulation). More than two leg pairs slow the stride:
  `/(1 + 0.06 (pairs - 2))`.
- **Acceleration.** Square-cube strength-to-weight scaling: muscle
  cross-section `pairs * t^2` over `mass^(2/3)`, relative to the reference.
- **Cost of transport.** Energy per metre scales as `mass^0.68`, so
  mass-specific cost falls as `mass^-0.32` (Taylor, Heglund & Maloiy 1982).
- **Basal metabolism.** The existing Kleiber `mass^0.75` term, plus structural
  maintenance per leg pair, segment, armour and mouth.
- **Slope.** Tipping ratio `com_height / support_half_width` sets the uphill
  slope penalty; leg pairs add traction.
- **Wading.** Water shallower than `0.9 * hip_height` is walked, with a drag
  penalty that grows with `depth / hip`. Deeper water is swum.
- **Swimming.** Swim ability rises with trunk elongation, tail fraction and
  leglessness, and falls with leg pairs.
- **Turning.** Turn rate falls with trunk length.
- **Feeding reach.** Feeding reach grows with neck length and the head's
  forward offset.
- **Armour.** Incoming predation damage is multiplied by `1 - 0.6 * armour`.
  Armour adds shell mass and maintenance.
- **Mouth.** Gape scales the feeding rate and carnivore attack power, and
  adds maintenance.

## Mutation and crossover

The structural rate is the genome mutator's struct rate, scaled as before.

- **Continuous genes.** Each continuous gene takes a log-normal step
  (`sigma = 0.5 * weight_sigma`), clamped to its range.
- **Segment duplication.** At 0.4 x the struct rate, a segment is duplicated
  and inserted adjacent (serial homology, Hox-like).
- **Segment loss.** At 0.4 x the struct rate.
- **Leg-pair toggle.** At 0.6 x the struct rate, one segment's leg pair is
  gained or lost.
- **Shape flips.** These now only change the legacy shape field, which no
  longer affects a creature that has a plan.

Crossover keeps the body donor's segment count and draws each aligned segment
from either parent. Head and limb genes (neck, tail, armour, mouth) come from
either parent.

## Trade-off check

`BodyPlan.NoHandMadePlanDominatesEveryAxis` prints eight hand-made plans at
density 600 and fails if any plan is at least as good as every other plan on
every axis: speed, acceleration, wading depth, swimming, slope, armour, reach,
transport cost and maintenance.

| Plan | Mass | Speed | Accel | Wade | Swim | Slope pen. | Damage x | Reach | Cost x | Basal x |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| reference quadruped | 1.70 | 11.50 | 28.5 | 0.24 | 0.21 | 0.43 | 0.91 | 1.47 | 0.93 | 1.00 |
| stilt wader | 0.50 | 12.00 | 17.9 | 0.81 | 0.44 | 0.75 | 1.00 | 2.07 | 0.41 | 0.93 |
| armoured hexapod | 2.23 | 7.67 | 38.9 | 0.20 | 0.15 | 0.41 | 0.46 | 1.34 | 1.12 | 1.12 |
| legless swimmer | 0.50 | 4.43 | 8.0 | 0.20 | 1.29 | 0.37 | 1.00 | 1.76 | 0.41 | 0.98 |
| heavy grazer | 2.94 | 12.00 | 42.0 | 0.32 | 0.25 | 0.44 | 0.82 | 1.71 | 1.35 | 1.04 |
| small sprinter | 0.50 | 12.00 | 35.9 | 0.28 | 0.41 | 0.49 | 1.00 | 1.39 | 0.41 | 0.97 |
| long-necked browser | 1.25 | 12.00 | 38.2 | 0.41 | 0.16 | 0.47 | 0.94 | 2.51 | 0.76 | 1.00 |
| centipede | 0.61 | 5.35 | 42.0 | 0.20 | 0.25 | 0.44 | 0.76 | 1.91 | 0.47 | 1.31 |

Mutation effect sizes over 10 000 mutations of one founder at default rates:
the median relative change in mass is 0 (most mutations touch brain genes),
p90 3.0%, p99 28.8%, max 52.6%. For top speed: p90 0.1%, p99 4.7%, max 8.8%.

## Neutral control

`Scenario.morphology_neutral` replaces every physical consequence of the plan
with the reference body's values: mass, collider, locomotion, ecology physical
traits, armour and mouth. The plan is still inherited, mutated and exported,
so in this mode its change measures drift plus mutation bias.
