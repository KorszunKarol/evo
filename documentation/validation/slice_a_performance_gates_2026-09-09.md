# Slice A performance gates (2026-09-09)

Configuration for benchmark measurements: `build/linux-release/bin/sim_app`, 1,000 creatures, 4 workers, fixed dt 1/60, 150 steps, warm-up 100, measured ticks 100–149, frozen evolution, probabilistic feeding, input-only foraging scaffold, shadow selection. The sampled comparison uses `/tmp/evolution-slice-a-baseline/sim_app` as the distinct baseline.

| Gate | Evidence | Status |
|---|---|---|
| Parallel crash eliminated | `tools/perf/check_parallel_regression.py`: 10/10 clean exits; digest identical on every run. CTest `ParallelSimulationRegression`: passed in 50.18 s. TSan repro 3/3 clean; ASan parallel and serial repros clean. | PASS |
| Telemetry overhead ≤1.10× off | Distinct-binary candidate runs, patch memory off: telemetry-off p50 **24.770 ms**, sampled p50 **25.549 ms**, sampled/off **1.031×**. Queue drops 0. The gate is within the ≤1.10× limit. | PASS |
| Sampling loss exported | `runtime_metrics.telemetry_sampled_out` is populated. Latest candidate: 7,524 sampled-out events, 22,678 enqueued/completed, 0 dropped. | PASS |
| Feeding phase coverage ≥90% | Instrumented phases: actor scan, proposal generation, resolution/ledger, claims resolution/commit, telemetry emit. Prior extraction measured 99.3% phase-sum coverage; the current sampled run reports claims resolution 4.555 ms and telemetry emit 0 ms because all accepted payload timing is included in the enclosing commit phase. | PASS |
| Queue metrics in benchmark results | `results.json` and printed output include queue depth, enqueued/completed, drops, enqueue wait, writer busy, and sampled-out counts. | PASS |
| Deterministic state equality | Latest paired sampled run digest is identical between baseline and candidate; regression harness digest is identical across all 10 repeats. | PASS |
| Committed manifest / clean Slice A commit | Performance fixes are committed in `185e7ff`, `7e881b1`, `b823f73`, and `ff6a557`. The worktree still contains unrelated pre-existing ecology/build changes, so the repository-wide dirty flag is not clean. | FAIL (bookkeeping) |

The crash and runtime gates are green. Slice B may proceed after the intended Slice A commit set is integrated.

## Revalidation on 2026-09-10

Earlier blanket claims that all runtime gates were green were too broad. Current source `fe54d75` (dirty worktree), distinct preserved baseline, default preset, 1,000 creatures, four workers, patch memory **on**, evolution **frozen**, probabilistic feeding, input-only scaffold, shadow selection, fixed dt 1/60, 150 steps, measured ticks 100–149, two repeats per profile:

| Gate | Measurement | Result |
|---|---|---|
| Sampled/off candidate p50 | Median run p50 26.025129 / 24.165347 ms = 1.076961× | PASS ≤1.10× |
| Queue drops | 0 in all eight runs | PASS |
| Off/sampled candidate digest | Identical in all four candidate runs | PASS (telemetry projection only) |
| Baseline/candidate digest | Baseline ac3e74f8…, candidate 34b8e401… in both repeats and profiles | **FAIL** |

Exact binary hashes, manifests and per-run timings are in `patch_memory_on_2026-09-10.json`. This is not the evolution-enabled product workload. The current CSR vision migration has not established baseline parity; Slice B is incomplete. The zero-valued feeding.telemetry_emit timer and the full cross-worker parity matrix also remain unresolved.
