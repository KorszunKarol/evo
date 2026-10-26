# Continue deterministic simulation performance engineering

## Objective

Continue the active performance work in `/home/karolito/evolution-sim` on `work/sim`.
Deliver materially faster, measured headless experiments without reducing simulation
fidelity, changing scientific rules, or breaking deterministic reproducibility.
Finish validating the implemented soil and spatial optimizations, test a larger
population, then optimize the next measured bottleneck where a justified change is
available. Produce a reproducible performance/health report and an evidence-based
remaining architecture roadmap. A single fast smoke test is not completion.

The user explicitly wants a highly optimized system and believes more speed is
possible without sacrificing quality, potentially enabling richer simulations.
They authorize proposing fundamental redesigns, even large rewrites, when evidence
shows the existing design is wrong. Their latest request was to hand this exact
work and plan to another agent; implementation was paused to write this file.

## Context and fixed decisions

- Read `AGENTS.md` and relevant `documentation/` files. Simulation work belongs in
  this worktree; graphics is a separate worktree. HEAD at handoff:
  `dec19899ab65f585d76f2474a87d4d65445adfde`.
- The worktree was already heavily dirty with ecology, genetics, energy-economy,
  telemetry, tests, and documentation work before this performance session.
  Preserve it. Do not reset, clean, revert unrelated changes, or bundle everything
  into a performance commit. No commits were made in this session. Existing goals
  about ecosystem closure are older work; performance is the current priority.
- Keep fixed dt, RNG behavior, update cadences, equations, sensor ranges, stable
  ordering, and reduction ordering. Faster execution must not mean fewer senses,
  smaller social radius, neighbor caps, reduced precision, or skipped simulation.
- Linux Release build: `build/linux-release`, executables in `bin/`.
  CMake uses `-O3`, `-march=native`; `EVOLUTION_PRODUCT_FAST_MATH=OFF`.
  Host: WSL, Ryzen 7 5800H, 8 cores/16 logical CPUs, about 8 GiB RAM.
  Builds used `-j 2`. Do not benchmark during compilation or concurrent experiments.
  One job worker is NOT explicit serial mode; `EVOL_JOBS_SERIAL=1` enables serial.
- Use write-good-code skill for implementation. Independent exploratory delegation
  is requested by AGENTS. In this environment `explore_cheap` (codex-mini) and
  `explorer` (glm-5) failed as unsupported models. A default-role subagent with
  `model=gpt-5.6-luna`, `fork_turns=none` worked. Main agent owns critical decisions.

Implemented changes (all uncommitted):

1. **Soil-water cache**, in `sim/include/evolution/sim/environment/water_ecology_system.h`
   and `sim/src/environment/water_ecology_system.cpp`:
   cache static water availability as doubles per surface column; consume the
   sorted dirty-column list with a monotonic cursor instead of per-cell binary
   searches. Cache key: water pointer, world water-map revision, width, depth,
   voxel size. Equations, float conversions, cadence and cell order unchanged.
   `sim/include/evolution/sim/simulation_world.h` and `sim/src/simulation_world.cpp`
   add `water_map_revision()` and increment it in `set_water_map()`, including null
   replacements, to detect allocator address reuse. WaterMap fields are static
   between setter replacements; future in-place mutation must invalidate caches.
   One double per column adds roughly 0.5 MiB for this workload.
2. **Adaptive creature-grid traversal**, in
   `sim/include/evolution/sim/environment/creature_spatial_index.h` and
   `sim/src/environment/creature_spatial_index.cpp`:
   retain the existing hash grid and per-cell entity order; rebuild also records
   occupied cell keys sorted Z then X. Radius query bounds this list by row, then
   chooses occupied-key scan or original rectangle probes based on which visits
   fewer cells. Identical callback order, live-component checks and exact 3D
   distance calculations. Cost O(log C + min(B,R) + candidates); rebuild adds
   O(C log C) sorting and 8 bytes/key plus vector capacity. C=occupied cells,
   B=occupied keys in query row band, R=rectangle cells. Both query paths are read-only.
3. Added exact reference tests in `tests/sim/test_water_ecology.cpp` and
   `tests/sim/test_creature_spatial_index.cpp`. Water test covers absence/addition/
   replacement/removal and geometry changes, dirty updates and cadence. Spatial
   test covers dense/sparse grids, negatives, radii, live-state changes, clear and
   rebuild, comparing order and exact squared distances against an ordered-map oracle.
4. New maintained CLI `tools/perf/benchmark_simulation.py`, documented in
   `tools/README.md`. Sequential alternating A/B runs with bounded workers/steps,
   sampled or off telemetry, logs/SQLite/JSON/GNU time CPU/RSS. Clears inherited
   SIM_/EVOL_ overrides; default scenario, input-only foraging, shadow selection.
   Sampled mode hashes every non-wall-time ticks field and every energy_accounting
   row; fails on mismatch across binaries/repeats/workers. This is NOT a full-state
   trajectory hash. The latest version also writes binary SHA256/config manifest.
   Python 3 and `/usr/bin/time` required. Timeout kills the subprocess group.
   Smoke check (identical binary) passed, failed executable correctly returned failure.
5. Appended cache/index contracts to `documentation/modules/environment.md`.
   No final performance validation report exists yet; write it after the next runs.

IMPORTANT current state: soil cache was temporarily disabled to reproduce a test
failure, then RESTORED and rebuilt. Current source and `bin/sim_app`, `bin/sim_tests`
contain BOTH optimizations. Do not restore an uncached temporary version.

Artifacts, all local `/tmp` (preserve; not Git content):

- `/tmp/evolution-perf-20260906/` contains session logs and preserved binaries.
- `sim_app_baseline`: current pre-performance sources, uncached water, original
  spatial index. Rebuilt at session start; NOT an old HEAD binary.
- `sim_app_soil_optimized`: soil optimization only, original spatial index.
- `sim_tests_soil_optimized`: tests with soil optimization only.
- `water_partial.cpp`: interrupted initial cache version; historical only.
- `water_optimized.cpp`: final soil source backup, currently matches source.
- `build-baseline.log`, `build-optimized.log`, `build-spatial.log`,
  `build-combined.log`: successful builds. Some unrelated pre-existing warnings.
- `ab-sampled.log` -> `/tmp/evolution-benchmark-iy_46sjh/`: 18 completed runs,
  original baseline versus soil-only, 600 ticks/120 founders, workers 1/2/4,
  3 repeats each. ALL ecological/ledger digests identical.
- `ab-off.log` -> `/tmp/evolution-benchmark-j0ty88sn/`: six completed runs,
  original versus soil-only, 600 ticks/120 founders, 2 workers, 3 repeats,
  telemetry off. No ecological comparison possible in off mode.
- `ab-spatial.log` -> `/tmp/evolution-benchmark-hgtf6cin/`: COMPLETED during
  handoff creation. Soil-only versus combined, 600 ticks/120 founders, workers
  1/2/4, 3 repeats: all 18 runs completed with one identical sampled-state digest.
  Median mean tick times (soil-only -> combined): 1 worker 16.123 -> 10.457 ms;
  2 workers 14.676 -> 10.459 ms; 4 workers 11.978 -> 10.029 ms. At 1 worker,
  vision fell roughly 6.9 -> 1.4–1.5 ms. Inspect full JSON before reporting tails,
  resource use, or totals. Timing drift between sessions is visible: use direct
  original-versus-combined A/B for total-gain claims rather than mixing medians.
  The prior benchmark Python PID was 11507 and exec session ID 12774. These are
  historical; verify no process remains before new work. No benchmark needs resuming.

Verified soil-only results (median across three runs; mean tick per run):

| Workers | Original mean tick ms | Soil-only mean tick ms | Original p95 ms | Soil-only p95 ms |
|---|---:|---:|---:|---:|
| 1 | 19.260 | 16.133 | 22.486 | 19.383 |
| 2 | 16.907 | 13.151 | 20.926 | 16.731 |
| 4 | 14.614 | 11.606 | 17.983 | 15.055 |

Soil-water system mean fell roughly 3.77 -> 0.80 ms (~79%). With telemetry off,
whole-process median fell 7.93 -> 6.19 seconds (~28% throughput gain), CPU time
9.96 -> 8.16 seconds, peak RSS about 90,232 -> 90,904 KiB. Whole-process time
includes bootstrap/shutdown. Sampled peak RSS was around 94 MB. Earlier claims of
major memory pressure, 8% utilization, and 20 ms brain spikes are NOT established
for this current workload. Fresh 2-worker baseline system means: vision 3.97 ms,
soil water 3.82, feeding 2.84, plant growth 1.94, brain inference 0.60.
One baseline had 120–149 recorded creatures, 29 births, 1 death, zero tick anomaly
flags; max absolute EU closure error 1.17e-10, NU closure 1.73e-5.

## Requirements

- Review the completed spatial A/B comparison before claiming its gain.
- Demonstrate combined improvement versus original at identical worker counts and
  settings. Also test a larger population and telemetry-off throughput, watching
  RSS and tail latency. Retain raw evidence and exact commands.
- Pursue the next measured bottleneck if it offers a meaningful safe improvement;
  validate each coherent change independently. Fundamental redesign is allowed
  as a proposal grounded in evidence; avoid a giant speculative implementation.
- Preserve scientific behavior through exact order/reference tests and telemetry
  comparisons. State explicitly what checks do and do not cover. Extend stronger
  state validation when a broader rewrite warrants it; don't mislabel the existing
  sampled hash or quantized render snapshot hash as full-state equality.
- Preserve unrelated dirty work and defaults; do not weaken tests to get green.
- Record reproduction test failure below honestly and keep it separate from the
  performance patch unless evidence shows a causal connection.

## Initial execution strategy

1. Verify pwd/branch/status, read this file and instructions, check current source
   and ensure the completed benchmark has exited. Inspect `ab-spatial.log`, its `results.json`,
   `manifest.json`, run provenance, and final equality line. Don't restart blindly.
2. Review combined diff; verify exact ordering, sparse/dense selection, sorting
   overhead, cache invalidation, per-tick allocations and large-world scaling.
3. Run original-versus-combined baseline at 120 founders if needed for a controlled
   direct total-gain comparison, and a larger workload such as 600 founders,
   300 ticks, workers 2/4, 2–3 repeats. Run sequentially; scale only within host limits.
4. Run telemetry-off original versus combined, 600 ticks/120 founders, 2 workers,
   3 repeats. For example:
   ```bash
   python3 tools/perf/benchmark_simulation.py \
     --baseline /tmp/evolution-perf-20260906/sim_app_baseline \
     --candidate build/linux-release/bin/sim_app \
     --steps 600 --population 120 --workers 2 --repeats 3 --profile off
   ```
5. Use the NEW profile to choose the next target. Feeding/plant growth may now
   dominate. Instrument bounded candidate counts/costs where timings alone don't
   distinguish work. Save the current candidate executable before another change.
6. Implement measured opportunities, rerun relevant tests and comparable runs,
   write `documentation/validation/simulation_performance_2026-09-06.md`, and
   provide a concrete roadmap for remaining structural work and scale validation.

## Adaptive decision framework

Evidence-supported candidates, not mandates:

- Vision previously always queried at least 128 m for mate signaling while using
  a 4 m spatial grid (`vision_system.cpp` around 549–560). The new sparse traversal
  addresses empty probes WITHOUT shortening the social range. Re-profile before
  further vision changes. More general compact spatial records may reduce repeated
  ECS lookups; preserve live-state semantics and stable ordering.
- Spatial indexes already fetch Transform/Metabolism or Plant; callbacks sometimes
  fetch these again. Consider a batch/record API only if current profiles justify it.
- Feeding builds/sorts plant candidates, repeats compatibility checks while claiming
  and resolving (`feeding_system.cpp` around 556–666 and 870–951). Measure candidate,
  claim, and hungry-actor counts before altering the algorithm.
- Vision and feeding both calculate niche pressure. DO NOT blindly share a cached
  value: movement, energy, phase ordering, sensor cadence and normalization can
  differ between their observation points. Verify equivalence first.
- Brain is currently inexpensive. MLP scratch allocation and NEAT runtime retention
  may matter with complex evolved brains/entity churn; investigate with representative
  workloads rather than prioritizing from old assumptions.
- JobSystem queues std::function chunks under a shared mutex and the calling thread
  waits. A caller-participating/batched design is a plausible later change, but
  concurrency/deterministic exception semantics require dedicated review and tests.
- Hardware saturation is not the objective. Less CPU work for equal simulated
  outcomes, bounded RSS, stable tails, and more experiments per hour are.
  Parallel independent replicates may be useful after per-run costs are measured.
- Improvements to ecology itself need explicit scientific validation; don't mix
  behavior-changing experiments into an equivalence-preserving performance patch.

## Validation

Build:
```bash
cmake --build build/linux-release --target sim_app sim_tests -j 2
```
Latest combined run passed **76/76** in 1.45 s, log
`/tmp/evolution-perf-20260906/tests-combined.log`:
```bash
ctest --test-dir build/linux-release --output-on-failure -j 1 --timeout 90 \
  -R 'CreatureSpatialIndex|Vision|Feeding|WaterEcology|WaterMap|BiomeMap|SoilVolume|SameCommandLog|RuntimeContracts.*Mate|DensityReproduction|IntegrationSystemOrdering'
```

Earlier broader reproduction selection passed 40/41 (`tests.log`). Failure:
`ReproductionDeterminism.RealizedChildIsFundedAtomicallyFromUsableParentalEnergy`,
`tests/sim/test_reproduction_determinism.cpp:607`: larger-parent debit
184.7636537695372 exceeds expected limit 145.10262742489283. This test directly
runs reproduction, not SoilWaterSystem. It reproduced with soil cache disabled,
identical values (`reproduction-uncached.log`), and the same failure was seen before
spatial changes. Treat it as unrelated to these optimizations; do not claim the
entire suite is green or silently modify funding behavior/expectations.

For each optimization compare per-system mean, tick p50/p95/p99, whole-process
wall/CPU time, RSS, worker scaling and ecological/ledger equality. Use identical
settings and alternate run order. Check row counts and benchmark exit status.
The existing hash checks all 600 tick rows (except wall time) and energy_accounting
rows, not entity positions, all brains, RNG state, or every soil voxel. Local exact
reference tests and the same-command replay test complement it. Add further state
checks when necessary for the scope of subsequent changes. Broaden tests for new
contracts; avoid running unrelated expensive sweeps without a reason.

## Non-solutions

- Claiming the system is fully optimized or fully hardware-utilized from one small run.
- Claiming full trajectory identity from sampled ecological hashes alone.
- Changing sensing, cadence, precision, randomization or ecology to win a timing test.
- Adding workers, disabling required telemetry, or relying on subjective CPU-load
  impressions without equal-work comparisons.
- Merging unrelated dirty work, hiding the existing failed test, stopping at a plan,
  or undertaking a giant rewrite without measured bottleneck evidence.

## Completion report

Return implemented changes and their invariants; comparable before/after tables
for small and larger workloads; exact commands/artifact locations; passed tests,
known failures, and limits of determinism/health coverage. Explain which bottleneck
now dominates, whether a structural redesign is warranted, and the next ranked
experiments. Record material deviations and unresolved risks. Leave a documented,
reviewable working state with benchmark artifacts excluded from Git. Do not
represent incremental measured progress as proof the whole simulation is optimized.
