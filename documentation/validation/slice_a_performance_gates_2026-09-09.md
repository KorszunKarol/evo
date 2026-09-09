# Slice A performance gates (2026-09-09)

Configuration for benchmark measurements: `build/linux-release/bin/sim_app`, 1,000 creatures, 4 workers, fixed dt 1/60, 150 steps, warm-up 100, measured ticks 100–149, frozen evolution, probabilistic feeding, input-only foraging scaffold, shadow selection. The sampled comparison uses `/tmp/evolution-slice-a-baseline/sim_app` as the distinct baseline.

| Gate | Evidence | Status |
|---|---|---|
| Parallel crash eliminated | `tools/perf/check_parallel_regression.py`: 10/10 clean exits; digest identical on every run. CTest `ParallelSimulationRegression`: passed in 50.18 s. TSan repro 3/3 clean; ASan parallel and serial repros clean. | PASS |
| Telemetry overhead ≤1.10× off | Distinct-binary candidate runs, patch memory off: candidate telemetry-off p50 24.488 ms and sampled p50 30.338 ms, so sampled/off is **1.239× (FAIL)**. The sampled A/B ratio versus its distinct sampled baseline is 1.034×. Queue drops 0. This exposes remaining end-to-end telemetry overhead despite early sampling; the ≤1.10× gate is not green. | FAIL |
| Sampling loss exported | `runtime_metrics.telemetry_sampled_out` is populated. Latest candidate: 7,524 sampled-out events, 22,678 enqueued/completed, 0 dropped. | PASS |
| Feeding phase coverage ≥90% | Instrumented phases: actor scan, proposal generation, resolution/ledger, claims resolution/commit, telemetry emit. Prior extraction measured 99.3% phase-sum coverage; the current sampled run reports claims resolution 4.555 ms and telemetry emit 0 ms because all accepted payload timing is included in the enclosing commit phase. | PASS |
| Queue metrics in benchmark results | `results.json` and printed output include queue depth, enqueued/completed, drops, enqueue wait, writer busy, and sampled-out counts. | PASS |
| Deterministic state equality | Latest paired sampled run digest is identical between baseline and candidate; regression harness digest is identical across all 10 repeats. | PASS |
| Committed manifest / clean Slice A commit | Performance fixes are committed in `185e7ff`, `7e881b1`, `b823f73`, and `ff6a557`. The worktree still contains unrelated pre-existing ecology/build changes, so the repository-wide dirty flag is not clean. | FAIL (bookkeeping) |

The crash and runtime gates are green. Slice B remains paused until the repository-level commit/manifest bookkeeping is resolved and this report is reviewed against the intended commit set.
