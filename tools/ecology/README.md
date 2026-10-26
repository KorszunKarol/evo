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
