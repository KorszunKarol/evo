# Slice A historical measurements — frame gate correction 2026-09-10

The full-frame Slice A gates are **not verified**. Audit found that the timings below use `ticks.wall_ms`, which omits current telemetry and frame overhead. The recorded ratios cannot establish the end-to-end ≤1.10× gate. Runtime synchronous SQLite writes were subsequently migrated in `0bc4c16`; completed-frame measurement and new comparable runs are required. The table below preserves historical evidence for its original binaries, not current final acceptance. Clean integration of the pre-existing ecology lane remains unverified.

Configuration: default preset, 1,000 creatures, four workers, fixed dt 1/60, 150 ticks, warm-up 100, measured ticks 100–149, probabilistic feeding, input-only scaffold, shadow selection. Three repeats per binary/profile/configuration, with alternating profile and binary order. Tables report medians of run percentiles. Runs were sequential without concurrent builds or sanitizer runs.

Current candidate SHA256: `35e5da9b3de05e6ffe183b018c95e511675f3040dd7ca88c20b1d5966ec81101`. Distinct preserved baseline SHA256: `de2a7a49f3b5768929f9f3501b6e81e4a899181832b446976537ac40e168d078`. [The 36-run matrix](complete_checkpoint_performance_2026-09-10.json) includes exact binary hashes, candidate checkout commit/dirty flag, configurations, queue/sampling metrics and results. Current checkout metadata does not establish the older baseline binary's source provenance.

| Workload | Off p50 ms | Sampled p50 ms | Sampled/off | Sampled p95 / p99 ms |
|---|---:|---:|---:|---:|
| PM off, frozen | 24.988 | 25.185 | 1.008× | 27.515 / 28.273 |
| PM on, frozen | 24.875 | 25.807 | 1.037× | 27.507 / 28.344 |
| PM on, evolution enabled | 25.022 | 26.063 | 1.042× | 28.720 / 29.819 |

“Off” is the timing-only benchmark lane: ordinary capture is disabled, but tick/system metrics still produce SQLite data. The separate correctness matrix tests truly disabled telemetry, with no database produced.

| Gate | Numerical evidence | Result |
|---|---|---|
| Parallel crash regression | [TSan 10/10](complete_checkpoint_tsan_2026-09-10.json) clean four-worker runs; [ASan 2/2](complete_checkpoint_asan_2026-09-10.json) clean serial/four-worker runs with leak detection. All twelve complete checkpoints match. | PASS for tested binaries |
| Sampled/off p50 ≤1.10×, PM off/on | 1.008× / 1.037× frozen; 1.042× PM on, evolution enabled; partial system sums only | UNVERIFIED for full frames |
| Sampling loss exported separately | Separate sampled-out and queue-drop counters in 36/36 runs; queue drops 0 | PASS |
| Named feeding phases sum ≥90% | Minimum across 18 candidate runs: 98.380% | PASS |
| Queue metrics exported and printed | Required queue/sampling columns in 36/36 runs; per-workload queue summaries printed during extraction | PASS |
| Deterministic state serial/1/2/4/8 and off/sampled | [20/20 complete-owner checkpoints](complete_owner_checkpoint_2026-09-10.json), frozen/enabled evolution with PM on, use this exact release binary. Zero uncovered installed systems; 63/63 targeted tests; 2,000 unchanged-section comparisons pass. | PASS for documented default workload |
| Distinct-binary ecological/conservation comparison | 36/36 runs agree within their scientific workload | PASS for telemetry projection |
| Committed manifest metadata | Crash, telemetry and checkpoint changes committed; manifests retain exact binary hashes and checkout dirty flags | PASS for bookkeeping |

The product workload's sampled vision mean is 5.798 ms (median of three run means), above Slice B's 3.5 ms target. Candidate vision callbacks still read ECS components. The next migration replaces these reads with exact immutable frame data. The 600-creature policy and Slice C feeding scaling remain unproven.

Historical timing evidence is retained in [the earlier matrix](current_performance_matrix_2026-09-10.json). It should not replace the current baseline above.

## Checkpoint progression (historical evidence)

The telemetry-independent checkpoint now includes environmental fields and is validated in [the 20-run v2 matrix](environment_checkpoint_matrix_2026-09-10.json), with 11/11 targeted tests passing. Extend it to the remaining [world and private-system owners](../data-contracts/state_verification.md) before claiming full scientific state equality or advancing further architecture migration. Its schemas reflect the current working tree, including pre-existing ecology changes; clean integration with that lane has not been validated.

The v3 checkpoint also includes the lineage allocator, founder mapping and full histories: [20/20 matrix runs](lineage_checkpoint_matrix_2026-09-10.json) and 13/13 targeted tests passed. The remaining full-state exclusions above still apply.

The v4 checkpoint extends coverage to population/adaptive control, world evolution/selection settings and stable-ID allocation: [20/20 matrix runs](world_control_checkpoint_matrix_2026-09-10.json), 16/16 targeted tests passed. This validates the current dirty worktree; integration of the pre-existing ecology definitions remains unverified. The remaining owner inventory is recorded in the state-verification contract.

The v5 checkpoint includes schedule order/cadence, NEAT recurrent state, plant RNG/pressure cadence, soil accumulated dt and population private cadence: [20/20 matrix runs](system_checkpoint_matrix_2026-09-10.json), 23/23 targeted tests passed. All 1,540 comparisons of previously covered v4 sections also matched across the two workload matrices. There are still 22 explicitly uncovered installed system entries; full equality remains unproven. A stale StatsSystem object with no Ninja header dependencies caused the first run to crash after the interface change; rebuilding it and the other dependency-less project object repaired the build before the accepted matrix.

The v6 checkpoint adds soil-water cache/cadence and smaller system configurations: [20/20 worker/profile matrix runs](owner_configuration_matrix_2026-09-10.json), 34/34 targeted tests passed. Uncovered installed entries fell from 22 to 8. However, comparison with v4 found a LocomotionStateComponent difference in every run; the other 76 shared sections match. Cross-version behavior parity is NOT established for this change and that difference must be investigated before further migration.

The v6 locomotion discrepancy is resolved: isolating motor diagnostic template instantiation in a separate translation unit restores exact historical state. [20/20 matrix runs and all 1,540 v4 section comparisons pass](motor_diagnostic_isolation_2026-09-10.json), with 17/17 focused tests passing. The cause was compiler-selected FMA operand order, not a worker race or a change to motor tick expressions. Eight installed system entries, energy history and command invariants remain uncovered.

Vision cadence and feeding scientific tuning are now covered using the same compilation isolation. [20/20 matrix runs and 2,020 unchanged section comparisons pass](vision_feeding_configuration_2026-09-10.json), with 25/25 targeted tests passing. Six installed system entries, energy history and completed-tick command invariants remain uncovered. This is correctness evidence from the current dirty ecology worktree, not a new performance result or a clean-integration claim.

Reproduction configuration and full species clustering continuation are now covered: [20/20 matrix runs and 2,020 unchanged section comparisons pass](reproduction_species_configuration_2026-09-10.json), with 37/37 targeted tests passing. Four installed system entries (energy accounting begin/finalize, digestion, physics), energy history and completed-tick command invariants remain uncovered. Validation still applies to the dirty ecology worktree; clean integration remains unverified.

Physics configuration and persistent contact history are now covered, while unknown backends remain explicitly uncovered: [20/20 matrix runs and 2,040 unchanged section comparisons pass](physics_configuration_2026-09-10.json), with 36/36 targeted tests passing. Three installed entries (energy accounting begin/finalize and digestion), energy history and completed-tick command invariants remain uncovered. This is correctness evidence from the dirty ecology worktree, not a new performance measurement or clean-integration claim.

Energy history, digestion and energy-accounting owners plus the completed-tick command invariant close the listed coverage gaps: [20/20 matrix runs and 2,000 unchanged section comparisons pass](complete_owner_checkpoint_2026-09-10.json), with 63/63 targeted tests passing and zero uncovered installed systems. The harness now rejects uncovered owners or missing energy history. Current binary preserved at `/tmp/complete-checkpoint-baseline/sim_app` for the next distinct-binary optimization comparison. Clean ecology integration remains unverified.
