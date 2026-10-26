# Default-seed genome census

Source: [genome_census_seed_default.json](data/genome_census_seed_default.json).
Reproduce with the [genome census tool](../../tools/ecology/README.md#genome-census).
`product_viewer`, all scenario defaults, genome seed 3735928559 (`0xDEADBEEF`),
plant seed 1337, reproduction seed 12245589; fixed dt 1/60 s, serial jobs,
telemetry off. Sampling occurs after ticks 3600/7200/18000. No scenario tuning,
rescue injection or viewer is involved.

These are three cross-sectional observations of one evolving population, not
independent replicates. Creature-weighted quantiles include repeated inherited
bodies; they are not quantiles over distinct genomes or founders. Quantiles use
linear interpolation at sorted index `(n-1)*p`. Extents are full collider bounds
in world units; density is raw kg/m³-equivalent genome density. Brain complexity
is cached latent slot 6. HSV hue is in degrees, computed from raw genome RGB;
linear hue quantiles wrap at 360 and do not define a circular average.

## Population, shapes and species

| Time s | Creatures | Sphere | Capsule | Box | Assigned species | Unassigned creatures | Herbivore | Carnivore |
|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 60 | 93 | 32 | 40 | 21 | 3 | 14 | 87 | 6 |
| 120 | 180 | 54 | 79 | 47 | 3 | 30 | 174 | 6 |
| 300 | 94 | 21 | 52 | 21 | 9 | 0 | 89 | 5 |

Assigned species excludes ID 0 (unassigned). Incremental clustering has not yet
assigned 14 creatures at 60 s and 30 at 120 s; all are assigned at 300 s.
These counts describe species represented by live sampled creatures, not all
stored genomes or species known to the index.
The 120 s population reaches the configured hard cap of 180 before falling to
94 at 300 s; this run demonstrates persistence through five minutes, not
long-run stability. Species labels are clustering outputs, not appearance cues.

## Quantiles

| Time s | Quantity | Min | P10 | P50 | P90 | Max |
|---:|---|---:|---:|---:|---:|---:|
| 60 | Extent X | 0.2000 | 0.3467 | 0.6387 | 1.0227 | 1.1371 |
| 60 | Extent Y | 0.3315 | 0.5452 | 0.9243 | 2.4552 | 2.5316 |
| 60 | Extent Z | 0.2000 | 0.2727 | 0.6129 | 1.0227 | 1.1371 |
| 60 | Mass density | 262.9145 | 303.9248 | 563.9511 | 753.7521 | 870.2213 |
| 60 | Normalized density D | 0.1164 | 0.1457 | 0.3314 | 0.4670 | 0.5502 |
| 60 | Brain complexity C | 0.992131 | 0.993073 | 0.996842 | 0.998085 | 0.998086 |
| 60 | Brain parameters | 2712.0000 | 3256.0000 | 10030.0000 | 20517.0000 | 20526.0000 |
| 60 | Hue degrees | 1.4333 | 54.9593 | 124.5489 | 312.7622 | 343.0513 |
| 120 | Extent X | 0.2000 | 0.2000 | 0.6387 | 1.1371 | 1.1371 |
| 120 | Extent Y | 0.2000 | 0.5746 | 1.1371 | 2.4552 | 2.5316 |
| 120 | Extent Z | 0.2000 | 0.2000 | 0.5452 | 1.0671 | 1.1371 |
| 120 | Mass density | 262.9145 | 297.3993 | 558.6733 | 753.7521 | 870.2213 |
| 120 | Normalized density D | 0.1164 | 0.1410 | 0.3276 | 0.4670 | 0.5502 |
| 120 | Brain complexity C | 0.992131 | 0.995360 | 0.997302 | 0.998085 | 0.998086 |
| 120 | Brain parameters | 2712.0000 | 5782.0000 | 12565.0000 | 20517.0000 | 20526.0000 |
| 120 | Hue degrees | 4.3699 | 62.3408 | 162.4664 | 324.4839 | 353.0646 |
| 300 | Extent X | 0.2000 | 0.4583 | 0.6387 | 0.8257 | 1.1371 |
| 300 | Extent Y | 0.2000 | 0.6443 | 1.8165 | 2.5086 | 2.5316 |
| 300 | Extent Z | 0.2000 | 0.2550 | 0.6387 | 0.8257 | 1.1371 |
| 300 | Mass density | 262.9145 | 302.8393 | 563.9511 | 753.7521 | 870.2213 |
| 300 | Normalized density D | 0.1164 | 0.1449 | 0.3314 | 0.4670 | 0.5502 |
| 300 | Brain complexity C | 0.992131 | 0.995365 | 0.997301 | 0.998085 | 0.998086 |
| 300 | Brain parameters | 2712.0000 | 5791.0000 | 12556.0000 | 20514.3000 | 20526.0000 |
| 300 | Hue degrees | 4.3699 | 40.9404 | 137.3153 | 332.7654 | 359.6276 |

## Calibration by body shape

| Time s | Sphere diameter P10 / P50 / P90 | Capsule H/L P10 / P50 / P90 | Box H/L P10 / P50 / P90 |
|---:|---|---|---|
| 60 | 0.5028 / 0.7073 / 1.1371 | 3.4805 / 3.8872 / 9.6185 | 0.6778 / 0.9741 / 1.2646 |
| 120 | 0.5210 / 0.7243 / 1.1371 | 3.7254 / 3.9603 / 10.3425 | 0.6778 / 1.1316 / 1.3817 |
| 300 | 0.5107 / 0.7243 / 1.1371 | 3.7254 / 3.8441 / 5.7138 | 0.4514 / 1.1316 / 2.8441 |

The [morphology contract](creature_morphology.md) freezes thresholds at sphere
diameter 0.70, capsule H/L 4.00 and box H/L 1.00. Every resulting archetype is
represented at every sample. Eye thresholds 0.9955/0.9975 respect the saturated
brain-complexity distribution; density thresholds 0.25/0.42 distinguish soft,
plated and spined surfaces within the observed range. Future populations can
shift naturally; thresholds must not track live quantiles.

## Provenance and limits

The tool records genome ancestry separately from runtime lineage ancestry.
Asexual mutation currently copies genome `generation`/`parents` metadata rather
than updating it; runtime lineage fields retain the actual ancestry. Consequently,
snapshot `generation` is not a reliable substitute for runtime lineage depth.
No sampled creature in this run has a generation mismatch. The diagnostic
keeps the two sources distinct without changing reproduction behaviour.

The checked-in JSON is an intentional reference artifact. Genome IDs must be
read losslessly as uint64. It contains final ECS digests for repeat-run comparison;
A repeat run matched every common row field at all three times and all final
ECS digest sections; wall-clock timing is excluded from the artifact. No performance or ecological
improvement is claimed from this read-only census.
