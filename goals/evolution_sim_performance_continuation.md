# Evolution simulation performance architecture continuation

## Objective
Finish the evolution-sim performance track on branch `work/sim` in `/home/karolito/evolution-sim`. The final architecture is a deterministic dense immutable simulation frame plus shared CSR interaction grids, introduced in validated slices. The simulation must preserve exact full-state determinism across serial and 1/2/4/8-worker runs while meeting the stated frame-time and telemetry budgets. Do not claim completion until every gate below has numerical evidence from the current source and binaries.

## Context and fixed decisions

- The repository is a serious deterministic simulation product. Preserve emergent behavior, fixed `dt = 1/60`, stable ordering, stable IDs/handles, and serial commit phases. Do not replace the job system, hand-author ecological outcomes, or let telemetry affect simulation state.
- Work on `work/sim`; preserve the large pre-existing dirty worktree. Never reset, clean, or broadly stage unrelated ecology/energy/genetics edits. Commit only focused task-owned files.
- Build with `cmake --preset linux-release && ninja -C build/linux-release sim_app` (use `ninja -j4` for sanitizer builds). Binary: `build/linux-release/bin/sim_app`. Sanitizer builds must not run concurrently with benchmark loops.
- Benchmark with `python3 tools/perf/benchmark_simulation.py --baseline <bin> --candidate <bin> --steps 150 --warmup 100 --population 1000 --workers 4 --repeats N --profile {sampled,off}`. A/B binaries must have different contents. The measured window is ticks 100–149. Report binary hashes, preset, population, workers, profile, patch-memory/evolution settings, warm-up, and window. Sampled runs are product-like end-to-end evidence; telemetry-off/timing-only runs are simulation-only evidence.
- Prior crash investigation found intermittent heap corruption/data-race behavior in a parallel path, apparently around feeding proposal merge/stable sort. It was absent in serial runs and also reproduced with telemetry off, so it was not the telemetry queue. The race was fixed and evidenced by 3/3 TSan probes, 2/2 ASan serial/parallel probes, and a 10/10 TSan parallel regression with matching checkpoints/digests and zero queue drops. Recheck current artifacts before relying on them.
- Prior measurements established that pre-Slice-A feeding timings were telemetry-inflated and invalid; real feeding compute is about 3 ms. Telemetry queue health after the boundary fix was zero drops, roughly 2 ms cumulative enqueue wait per 150 ticks, and maximum depth about 50. Job dispatch overhead is about 0.25 ms/tick; do not replace the scheduler. Vision is the only existing system that scales materially with workers; brain evaluation was previously serial.
- Task-owned brain refactors are committed: `972b32b` pure neural kernel extraction, `3947220` plasticity in the kernel, `9a5ee9e` prepared evaluation boundary, `34efe92` reserved module storage, `8f602f1` runtime bookkeeping module, `31c3e5a` constructor/runtime module, and `d58581c` input-feature helper module. Current brain tests have passed 29/29 runtime-contract tests after the input contract was corrected to 156 features. The split is structural groundwork, not proof that brain parallelization is complete.
- New brain files are `sim/src/brain_neural_kernel.cpp`, `sim/src/brain_inference_runtime.cpp`, and `sim/include/evolution/sim/brain_input_features.h`; CMake must include their sources. The remaining stateful brain tick owns ECS traversal, input assembly, cadence, runtime mutation, output/decision commit, and telemetry.
- Slice B is an extended immutable `CreatureFrameTable` containing position, velocity, energy, diet/carnivore state, ecological traits, reproduction readiness, and stable IDs, plus a shared CSR creature grid. Vision, prey search, niche pressure, and reproduction candidate queries should consume the dense table; retain the old spatial-index API only as an adapter. Slice C uses dense consumer records and the shared CSR grid for interaction candidate generation, fixed chunk-order merges, and serial handle-driven commit.

## Requirements

1. Reproduce or independently verify the race fix before performance work. Build TSan with `-fsanitize=thread -fno-omit-frame-pointer`, run the short 4-worker repro three times with `TSAN_OPTIONS=halt_on_error=0`, then build/run ASan in serial and parallel. Fix every report. Add or preserve a regression job/test requiring 10/10 clean 4-worker runs with matching full checkpoints/ecology digests.
2. Finish Slice A gates and report a table with numeric pass/fail results: task-owned commit/manifest and dirty flag; sampled/off p50 ratio <= 1.10 for patch-memory-off and product patch-memory-on pairs; sampled-out telemetry events exported separately from queue drops; feeding phase coverage >= 90%; queue metrics in `results.json` and printed output; unchanged digests across serial/1/2/4/8 and telemetry off/sampled. Move sampling decisions before expensive JSON/payload construction where this is still present, including patch-memory and feeding events.
3. Preserve the existing deterministic contracts. Brain module order, recurrent state updates, floating-point reduction order, worker-local outputs, and serial mutation/telemetry emission must remain stable. Run focused brain tests and exact digest parity for serial/1/2/4/8 and relevant telemetry modes after each concurrency change.
4. Implement safe prepared-brain parallel evaluation: prepare entities and pre-create/mutate NEAT/EvoRnn runtime state serially in original registry order; allocate owned per-entity/per-worker input, module, recurrent, output, result, and telemetry buffers; dispatch only pure neural evaluation through `SimulationContext::jobs()->parallel_for`; merge recurrent state, decisions, feeding/locomotion/actuation, prediction memory/options/accumulator, and telemetry serially in original order. Do not wrap the current shared scratch vectors or registry access directly in a worker lambda.
5. Implement Slice B and then Slice C only after the race and Slice A evidence is green. Keep dense frame publication immutable for the phase, use stable deterministic indices/IDs, and make all worker output merges fixed-order. Preserve old APIs through a deliberately temporary adapter with a clear removal condition.
6. Meet policy targets where applicable: 1,000 creatures at 30 Hz hard under 33.3 ms, p95 <= 23 ms and p99 <= 30 ms; 600 creatures at 60 Hz p95 <= 16.7 ms and p99 <= 20 ms; telemetry-enabled frame within 10% of telemetry-off; worker busy >= 70% in parallel kernels and chunk imbalance < 1.5x. Slice B vision target is about 6.2 ms down to <= 3.5 ms at four workers. Slice C must show feeding scaling from one to four workers. All claims require valid distinct-binary A/B or controlled before/after evidence.

## Initial execution strategy

1. Read this file and `AGENTS.md`; inspect `git status`, current branch, recent commits, CMake source lists, current validation JSON, and the complete brain/feeding paths. Separate task-owned edits from the dirty worktree before staging anything.
2. Re-run the existing race regression or make the repro authoritative with current binaries. If any sanitizer report or digest mismatch appears, stop optimization and fix it first.
3. Run the focused brain contract tests and a release build. Confirm the 156-input contract and the existing neural-kernel tests before changing execution.
4. Finish telemetry sampling/queue/feeding-phase instrumentation and produce the Slice A gate table. Use distinct binaries for every A/B benchmark and delete extracted SQLite files after analysis.
5. Introduce the prepared-brain work record and serial preparation/ordered merge as a behavior-preserving vertical slice. Parallelize one pure evaluator cohort first, then expand to all supported brain kinds. At each step run tests, parity, TSan, ASan, and a controlled benchmark.
6. After Slice A and brain parity are green, implement the immutable frame and CSR grid incrementally, starting with vision queries and one representative interaction path. Validate each path before broad migration.

## Adaptive decision framework

- If TSan or ASan finds a report, treat the report as authoritative: identify the exact shared object/lifetime, remove the race or out-of-bounds access, and rerun the complete sanitizer matrix before proceeding.
- If deterministic digests differ, preserve the serial path as the reference and inspect iteration order, RNG ownership, floating-point reduction order, recurrent-state commit, and stable ID mapping. Do not accept approximate equality.
- If parallel neural evaluation does not improve p50/p95 after repeated distinct-binary A/B runs, keep the correctness refactor only if it is needed for Slice B/C, record the neutral result, and profile the next dominant phase. Do not stack speculative abstractions.
- If a proposed module boundary only forwards calls or duplicates data, collapse it. Keep boundaries where they own an invariant: input feature contract, pure neural evaluation, runtime state lifecycle, immutable frame publication, CSR query representation, or serial commit.
- If the current validation artifacts contradict this file, inspect source and rerun the smallest authoritative experiment; do not silently rewrite requirements or trust stale JSON.
- Do not start Slice B/C while sanitizer evidence or Slice A gates are red. Do not replace the job system, change product cadence policy, or broaden scope into physics/brain optimizations without evidence.

## Validation

- Build: release `sim_app`, focused tests, and the complete relevant test target with `ninja -j4`.
- Correctness: TSan three-run repro, ASan serial/parallel, 10-run 4-worker regression, focused brain contracts, exact serial/1/2/4/8 full-state digests, telemetry off/sampled parity, and scenario/ecology health checks when behavior paths change.
- Performance: valid distinct-binary benchmark manifests/results for frozen simulation-only and product end-to-end modes at populations 1,000 and 600; report p50/p95/p99/max and phase timings separately. Record worker utilization, queue drops/depth/wait, telemetry sampled-out counts, and chunk imbalance. Delete large SQLite files after extracting needed metrics.
- Architecture: inspect the final diff for ownership and dependency direction; verify no worker touches EnTT registry or shared resizable vectors, no stale adapter bypasses the dense frame, and serial commit order is explicit. Update relevant architecture/module docs and commit focused changes.
- The final report must contain a gate table with pass/fail and numbers, commit hashes, binary hashes, commands, artifact paths, digest results, benchmark configurations, decisions made from evidence, and unresolved risks. “Build passes” or “faster” without this evidence is insufficient.

## Non-solutions

- Repeating status summaries or saying the next step is known without editing, running, or measuring.
- Claiming Slice A or the overall goal is complete because a build/tests pass while gates, sanitizer evidence, telemetry sampling loss, or benchmark validity are missing.
- Parallelizing the current `BrainInferenceSystem::tick()` loop directly while it uses shared `input_buffer_`, `module_buffer_`, `module_weight_buffer_`, ECS registry access, mutable NEAT runtimes, or unordered merge order.
- Using identical baseline/candidate binaries, comparing whole-process wall time to steady-state p50, or treating pre-Slice-A telemetry-inflated feeding numbers as real compute.
- Resetting/cleaning the dirty worktree, broadly staging unrelated files, committing SQLite/build artifacts, or running sanitizer builds concurrently with benchmark loops.
- Adding thin forwarding wrappers, speculative generic abstractions, hard-coded ecological behavior, nondeterministic reductions, approximate digest checks, or a mock/standalone benchmark that does not exercise the real simulation path.
- Starting Slice B/C before the race and Slice A gates are green, or replacing the job system before the serial fraction is <= 50%.

## Completion report

Return a concise but complete evidence report containing:

- The final commit(s), dirty-worktree handling, and binary hashes.
- A numeric Slice A gate table and explicit status of the race/sanitizer regression.
- Exact commands and results for focused tests, parity/digest checks, sanitizer runs, scenario health, and valid benchmark pairs; include artifact paths and cleanup performed.
- For every architectural slice, the owner of each state/invariant, data layout and merge order, migrated production callers, and measured performance/utilization impact.
- Decisions made from measurements, neutral or failed experiments, deviations from this route, and any genuine external blocker with the alternatives tested. Do not report a plan in place of executed evidence.
