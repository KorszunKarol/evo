# Simulation Performance Validation 2026-09-06

## Changes

The soil-water column cache preserves the existing sampling equations and dirty-column cadence while avoiding repeated map/grid lookups. The creature spatial index records occupied cells sorted by Z/X and chooses the cheaper occupied-cell or rectangle traversal without changing callback order or distance tests. Feeding now reserves bounded per-tick working buffers, reducing allocator churn while preserving all candidate sorting and transfer rules.

## Evidence

Benchmarks were run with `tools/perf/benchmark_simulation.py`, sequential alternating A/B runs, fixed seed/settings, and `/usr/bin/time`. Original binary: `/tmp/evolution-perf-20260906/sim_app_baseline`; combined binary: `build/linux-release/bin/sim_app`.

At 120 founders, 600 ticks, two workers, telemetry off, wall time was 8.19--8.73 s original versus 4.57--4.68 s combined; CPU time was 10.20--10.92 versus 4.97--5.09 s. Peak RSS was 90,168--90,380 versus 90,500--90,800 KiB.

At 600 founders, 300 ticks, two workers, sampled telemetry, mean tick time was 63.2--63.9 ms original versus 45.4--46.2 ms combined, with p95 71.9--75.6 versus 50.8--58.2 ms and p99 85.4--88.9 versus 55.8--64.3 ms. Peak RSS was 192,348--192,612 versus 193,060--193,156 KiB. Sampled ecological and energy-ledger digests were identical across all runs. The full raw artifacts are in `/tmp/evolution-benchmark-pyos8o5i` and `/tmp/evolution-benchmark-qhz7n8m8`.

The completed soil-only versus spatial comparison is in `/tmp/evolution-benchmark-hgtf6cin`; it showed vision falling from about 6.9 to 1.4 ms at one worker with identical sampled state. The larger profile identifies feeding as the dominant remaining system (~23.6 ms/tick), followed by vision (~7.2 ms), physics (~3.8 ms), and telemetry (~3.0 ms).

With caller-participating work, a clean 600-founder, 300-tick sampled run measured approximately 40--43 ms/tick across 1--8 explicit workers, with identical sampled digests and roughly 193 MiB peak RSS. At 1,000 founders and 120 ticks, the best mean was 73.6 ms/tick at eight workers, p95 about 80.6 ms, p99 about 88.4 ms, and peak RSS about 247 MiB. Feeding remained about 48 ms/tick. The job runtime now records caller busy time separately and defaults automatic workers to estimated physical cores minus one; the single global queue remains a measured future target.

Chunk submission is now batched under one queue lock with a single worker wake-up, reducing synchronization work for every `parallel_for` call while retaining FIFO chunk order and the existing exception/completion protocol.

## Validation limits and roadmap

Exact spatial and water reference tests pass, and sampled replay hashes cover all tick rows and energy-accounting rows. They do not prove equality of every entity position, brain/RNG state, or soil voxel. The targeted suite passes 44/45; the known unrelated reproduction funding test still fails with the pre-existing larger-parent debit assertion.

Next work should instrument feeding candidate/claim counts and allocations, then evaluate a batch plant-record callback API only if measurements show ECS component lookups or sorting dominate. A caller-participating job queue and compact spatial records are later candidates. Any broader rewrite needs full-state trajectory checks in addition to the current sampled hashes.
