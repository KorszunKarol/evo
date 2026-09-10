# Slice A performance gates — current revalidation, 2026-09-10

The checkpoint coverage gap is closed for the tested default workload. Current-binary performance revalidation remains outstanding; the timing evidence below applies to the identified earlier release binary. Sanitizer evidence has been refreshed after completing owner coverage. The overall performance goal remains unmet.

Configuration: default preset, 1,000 creatures, four workers for overhead pairs, fixed dt 1/60, 150 ticks, warm-up 100, measured ticks 100–149, probabilistic feeding, input-only scaffold, shadow selection. Three repeats per binary/profile for overhead pairs; medians of run percentiles are reported. Patch memory and evolution settings appear in the table. The worker sweep adds serial/1/2/8 with one repeat per profile, plus the four-worker pairs. Runs were sequential without concurrent builds or sanitizer runs.

Candidate SHA256: `660e8bd40340262e70ba120cebe51d2087bea8e3b2cd124a8a4c6c0e93937497`. Preserved distinct baseline SHA256: `de2a7a49f3b5768929f9f3501b6e81e4a899181832b446976537ac40e168d078`. Full manifests, checkout commit/dirty flags, resolved runtime configuration and per-run results are in [the matrix artifact](current_performance_matrix_2026-09-10.json). Checkout metadata does not establish an arbitrary baseline binary's source provenance.

| Workload | Off p50 ms | Sampled p50 ms | Sampled/off | Sampled p95 / p99 ms |
|---|---:|---:|---:|---:|
| PM off, frozen | 24.133 | 25.274 | 1.047× | 27.455 / 27.887 |
| PM on, frozen | 24.649 | 25.819 | 1.047× | 28.087 / 28.838 |
| PM on, evolution enabled | 26.179 | 26.710 | 1.020× | 30.477 / 31.235 |

“Off” above is the established timing-only benchmark lane: ordinary capture is disabled, but tick/system metrics still produce SQLite data. It is not a correctness test with the telemetry system entirely absent.

| Gate | Current numerical evidence | Result |
|---|---|---|
| Parallel crash regression | Current owner-complete sources: [TSan 10/10](complete_checkpoint_tsan_2026-09-10.json) clean four-worker runs; [ASan 2/2](complete_checkpoint_asan_2026-09-10.json) clean serial/four-worker runs with leak detection. All twelve complete checkpoints match. | PASS for tested binaries |
| Sampled/off p50 ≤1.10×, PM off/on | 1.047× / 1.047× frozen; 1.020× evolution enabled, PM on | PASS |
| Sampling loss exported separately | `telemetry_sampled_out` and `telemetry_dropped` exported separately in all 52 runs; queue drops 0 | PASS |
| Named feeding phases sum ≥90% | Frozen PM-on phase probe: 98.5847%; telemetry emit 0.149578 ms; pursuit 0.057758 ms; 0 negative phase samples. 49 targeted tests passed. | PASS for measured configuration |
| Queue metrics in results and printed output | All 52 runs include queue metrics | PASS |
| Ecological/conservation digests serial/1/2/4/8 and off/sampled | Exact equality across all 28 PM-on frozen baseline/candidate runs; all evolution-enabled paired runs also agree | PASS for telemetry projection |
| Full deterministic state equality | [20/20 completed-owner checkpoints](complete_owner_checkpoint_2026-09-10.json) match across serial/1/2/4/8 and disabled/sampled telemetry, frozen/enabled evolution. Zero uncovered installed systems; energy history included; command emptiness enforced. 63/63 tests and 2,000 unchanged-section comparisons pass. | PASS for documented default workload |
| Committed manifest metadata | Crash, telemetry, CSR parity, sanitizer gate and feeding timing changes committed separately; manifests include exact binary hashes and checkout dirty flags. Unrelated ecology changes remain dirty. | PASS for bookkeeping |

The 1,000-creature evolution-enabled sampled p95 of 30.477 ms exceeds the product target of 23 ms, and p99 of 31.235 ms exceeds 30 ms. The current vision kernel still reads candidate ECS components and exceeds Slice B's 3.5 ms target. The 600-creature target and Slice C scaling are not established by this matrix.

Supporting evidence:

- [CSR parity correction](csr_query_parity_2026-09-10.json): restored baseline/candidate projected equality. Its sampled timing was excluded because compilation overlapped that earlier run.
- [Ten-run TSan regression](csr_tsan_regression_2026-09-10.json): source before the later timing-only edits.
- [Current ASan validation](current_asan_2026-09-10.json): includes the feeding timing fix; leak detection enabled.
- [Exclusive feeding phase coverage](feeding_phase_coverage_2026-09-10.json).
- [Historical failing CSR matrix](patch_memory_on_2026-09-10.json): retained as historical evidence, superseded for parity by the correction.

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
