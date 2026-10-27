# Plant community probe

Build the `plant_community_probe` CMake target. It runs `product_viewer` without
viewer or SQLite telemetry and writes a JSON report. Observations happen outside
measured ticks and never mutate scientific state.

```
build/linux-release/bin/plant_community_probe --output /tmp/plants-live.json --seed 1337 --steps 36000
build/linux-release/bin/plant_community_probe --output /tmp/plants-baseline.json --seed 1337 --steps 36000 --baseline
```

`--baseline` disables development, canopy competition, stress mortality, and the
associated moisture-sensitive establishment policy. Terrain, placement seed,
initial density, patch capacity, and creature parameters remain matched. This
is a controlled feature comparison, not a reconstruction of an earlier commit.
`--dry` lowers the water level percentile and disables rain while increasing
evaporation; it is a separate environmental perturbation.

The report records resolved scenario settings, live species counts, immature
plants, occupied ecological cells, geometric cover, shoreline occupation,
births/deaths, stress deaths, stocks, conservation errors, tick percentiles,
and final ECS digests. Birth/death transitions are observed each completed tick.
The three canopy bands describe optical leaf area; `mean_cover` is the mean
`1-exp(-leaf_area/cell_area)` across the grid, not edible-energy capacity.

Use multiple matched and held-out seeds and enough fixed ticks for recruitment
and stress turnover. Compare ECS digests from repeat runs separately from
wall-clock timings. Performance comparisons should run without competing builds
or other simulation probes. Long-run ecosystem closure is a separate campaign;
a ten-minute vegetation run cannot establish open-ended ecosystem stability.

## Genome census

`genome_census` runs the unmodified `product_viewer` scenario with all default
seeds, a 1/60 s fixed tick and serial jobs. It samples every extant creature
(in stable-ID order) at ticks 3600, 7200 and 18000: 60, 120 and 300 simulated
seconds. There is no renderer, and the scenario already disables SQLite telemetry.

```
cmake --build build/linux-release --target genome_census
build/linux-release/bin/genome_census --output documentation/graphics/data/genome_census_seed_default.json
```

The JSON preserves raw genome data and realized collider dimensions separately.
`parent_genome_ids` and `generation` are genome metadata;
`lineage_parent_genome_ids` and `lineage_generation` are runtime ancestry.
These may differ for asexual offspring because mutation currently retains the
source genome's ancestry metadata. `parent_stable_ids` contains null for a parent
whose entity no longer exists; an empty array means no parentage component.
Genome IDs are unsigned 64-bit integers: use a lossless JSON reader (JavaScript
must preserve integer tokens as BigInt/string before numeric conversion).

`body_shape`: 0 sphere, 1 capsule, 2 box. `collider_shape` uses the ECS enum:
0 sphere, 1 AABB, 2 capsule. `collider_extents_xyz` are full dimensions in world
units; `collider_half_extents_xyz` are half dimensions. Diet: 0 herbivore,
1 carnivore. Samples occur after the target tick has completed; reported time
can differ by floating-point accumulation error. Final ECS digests allow repeat
runs to check deterministic agreement. See the measured
[summary](../../documentation/graphics/genome_census_summary.md) and
[morphology contract](../../documentation/graphics/creature_morphology.md).
