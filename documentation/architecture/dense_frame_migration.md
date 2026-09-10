# Dense frame migration

Slice A gates were revalidated before this migration; see the current performance gate report.

CreatureFrameTable now owns exact query energy/max-energy, full ecological traits and presence, carnivore classification (tag or diet), and mate-readiness flag/evaluation tick. Existing packed float columns retain their established consumers. The spatial query retains legacy cell and reduction order. Vision creature candidate processing reads these immutable rows; the legacy index path adapts ECS values to the same calculation. Observer and plant reads were subsequently migrated as recorded below.

[Initial evidence](../validation/dense_vision_candidates_2026-09-10.json): 20 targeted tests and 20 full checkpoint comparisons with the preserved baseline pass. Three alternating baseline/candidate pairs (default, 1000 creatures, four workers, PM on, evolution frozen, timing-only off, measured ticks 100–149) reduce median vision mean from 5.767 to 4.334 ms and tick p50 from 24.486 to 22.849 ms. The 3.5 ms vision target is not met yet. No new sanitizer claim is made for this candidate.

Current next step: migrate carnivore prey search, local niche pressure, and reproduction neighborhood consumers. The table-only production vision path is implemented. Retain exact complete-state equality and measure each resulting kernel before advancing to feeding interaction changes.

CSR queries now lower-bound the sorted Z cells and stop after the requested band, preserving cell/row order. Candidate competition is accumulated first; bearings are computed only when a candidate can contribute a visible ray or improve the nearest mate signal. Mate distance and entity tie-breaking use unchanged expressions.

[Query-culling evidence](../validation/vision_query_culling_2026-09-10.json): 21 targeted tests and 20/20 complete checkpoint comparisons with the original baseline pass. The same three-pair frozen, PM-on, four-worker off probe measures vision 5.812 → 3.492 ms and tick p50 24.960 → 22.681 ms. This narrowly meets 3.5 ms in this probe; the margin is within machine noise, so it is not a robust final Slice B pass. Product sampled measurements, current sanitizer checks and remaining consumers are outstanding.

## Product workload validation

[Product matrix evidence](../validation/vision_product_matrix_2026-09-10.json) records 24 runs at commit `a22babe` with a dirty worktree, distinct baseline `35e5da9b…` and candidate `bb78c403…` binaries. Default preset, four workers, patch memory on, evolution enabled, 150 ticks, measured ticks 100–149, three alternating repeats per binary/profile/population. Values below are medians of per-run statistics, not pooled percentiles.

| Population | Candidate profile | Tick p50 / p95 / p99 (ms) | Vision mean (ms) |
| --- | --- | --- | --- |
| 1,000 | Off, timing-only | 22.543 / 25.239 / 26.437 | 3.407 |
| 1,000 | Sampled | 23.718 / 26.354 / 27.827 | 3.423 |
| 600 | Off, timing-only | 15.463 / 17.556 / 19.530 | 1.964 |
| 600 | Sampled | 15.471 / 18.227 / 20.105 | 1.886 |

The 1,000-creature vision target passes in both profiles. Sampled/off p50 ratios are 1.052× and 1.001× respectively, passing 1.10×; queue drops are zero in all 24 runs. Ecology/conservation digests match across both binaries and profiles within each population. This matrix does not export complete-owner checkpoints and cannot establish full-state parity by itself.

Product sampled p95 remains above 23 ms at 1,000 and 16.7 ms at 600; sampled p99 passes 30 ms at 1,000 and narrowly fails 20 ms at 600. The current release build and 20 focused VisionSystem/CreatureFrame tests pass. Sanitizer revalidation is pending. Slice B remains incomplete because observer/plant vision reads and the remaining neighborhood consumers still need migration.

## Observer snapshot migration

Vision now copies observer ecology, diet, feeding reach, contact, threat, pursuit, and pursuit-target transform into work items before dispatch. Workers read those immutable values. Plant candidate reads and the explicit legacy creature adapter still use ECS; the other neighborhood consumers remain outstanding.

The pursuit distance now explicitly rounds X squared before fusing Z squared, matching the preserved baseline's compiled arithmetic. Moving the reads changed implicit contraction order and initially caused perception divergence after tick 2, despite worker/profile equality. The new golden pursuit-distance test checks the exact result for an operand pair where the opposite order differs by one ULP. No food-payoff arithmetic changes or diagnostic instrumentation remain.

[Observer evidence](../validation/vision_observer_snapshot_2026-09-10.json): 21 focused tests pass, and all 20 complete checkpoints match the preserved baseline byte-for-byte across serial/1/2/4/8 workers, off/sampled telemetry, and frozen/enabled evolution (default, 1,000 creatures, patch memory on, 150 ticks). Performance and sanitizer checks for this observer revision remain pending. The preceding query revision passed [10/10 TSan runs](../validation/vision_query_tsan_2026-09-10.json); that result does not cover the newer observer change.

## Plant vision CSR migration

PlantFrameTable now owns exact query position, energy, maximum energy, radius, species and alive state alongside its packed columns. After index rebuild, the legacy bounded plant grid publishes its cell order as CSR row indices. A handle-to-row lookup validates entity generations during publication. Vision reads these immutable plant rows; its fallback adapts legacy ECS reads into the same calculation. Plant queries retain X/Z distance, bounded-cell clipping, and entity order within cells. Creature queries retain their separate 3D semantics.

Plant defense cost uses the baseline's explicit fused-operation order. Payoff contributions are rounded separately before accumulation, preventing callback inlining from silently changing the result. Snapshot-state and candidate-order diagnostics matched the legacy path during investigation; those diagnostics have been removed.

[Plant CSR evidence](../validation/plant_vision_csr_2026-09-10.json): 24 focused tests pass, including exact dense/legacy vision snapshots, bounded-cell traversal, height-independent range, precision, and snapshot lifetime. All 20 completed-state checkpoints match the preserved baseline byte-for-byte (default, 1,000 creatures, patch memory on, 150 ticks; serial/1/2/4/8; off/sampled; frozen/enabled evolution). Plant CSR performance and sanitizer revalidation are pending. Carnivore prey search, local niche pressure, reproduction candidates and Slice C remain outstanding.

The observer revision separately passed [10/10 TSan runs](../validation/vision_observer_tsan_2026-09-10.json), including matching completed-state checkpoints. This evidence predates the plant CSR changes.

[Plant CSR product performance](../validation/plant_csr_performance_2026-09-10.json) records 24 alternating baseline/candidate runs at `2a72d36` with a dirty worktree. Default preset, four workers, patch memory on, evolution enabled, 150 ticks, measured ticks 100–149, three repeats. Distinct binary hashes and all per-run results are in the manifest. Values are medians of per-run statistics.

| Population | Candidate profile | Tick p50 / p95 / p99 (ms) | Vision mean (ms) |
| --- | --- | --- | --- |
| 1,000 | Off, timing-only | 22.634 / 25.662 / 26.013 | 3.322 |
| 1,000 | Sampled | 23.826 / 26.479 / 27.688 | 3.298 |
| 600 | Off, timing-only | 15.214 / 18.865 / 19.893 | 1.871 |
| 600 | Sampled | 15.853 / 17.379 / 20.078 | 1.885 |

The 1,000-creature vision gate passes in both profiles. Sampled/off p50 is 1.053× at 1,000 and 1.042× at 600, passing 1.10×. Queue drops are zero. Ecology digests match within each population; full checkpoint parity is established separately above. Product sampled p95 still fails both population targets; p99 passes at 1,000 and narrowly fails at 600. This matrix compares the full vision migration against the preserved baseline, not the plant-only contribution. Current-revision sanitizer checks remain pending.

Creature frame rows now include every transform/metabolism entity, matching the legacy spatial index's eligibility even when an entity has no genome. Missing genomes use the existing zero handle value in the packed column. The regression checks that such a neighbor remains visible to frame queries. Mate-readiness tests now publish a new frame after changing readiness, matching scheduler ordering. All 25 focused tests pass; a default product run (1,000 creatures, serial, telemetry off, patch memory on, evolution enabled, 150 ticks) retains the baseline checkpoint `b1792ed80dc76f170fd84ff3d3506dafa37afa27497ae3d0a5d44cec5830ab9a`. Configured creature cell size and feeding-phase snapshot publication remain to address before migrating further consumers.

Creature CSR publication now copies the configured index's actual cells in sorted (Z, X) order and preserves entity order within each cell. Cell size retains double precision, and a handle-to-row lookup validates entity generations. Derived-state refresh supplies the index; standalone table construction retains its existing default-grid path. A new regression builds a 2.5-unit grid, moves an entity without rebuilding membership, and verifies that frame queries use current positions with the original cells exactly as the legacy query does. This supports the required post-physics feeding snapshot semantics, but feeding has not yet been migrated. All 26 focused tests pass, and the same 150-tick product checkpoint still matches the baseline exactly.


## Configured creature grid validation and next publication boundary

[Current ASan evidence](../validation/configured_creature_grid_asan_2026-09-10.json) covers the genome-free neighbor and configured-grid publication changes through `52600c4` in the existing dirty worktree. The instrumented binary passed 2/2 runs (default, 1,000 creatures, 150 ticks, patch memory off, evolution frozen, telemetry off with timing-only instrumentation; serial and four workers). No address or leak sanitizer diagnostics were reported. Both completed-state checkpoints equal `df1b1a533e17276f4aaa6314bdff52de22025416c54c242b49cb67c8b55d513c`. This establishes equality within this ASan build, not parity against a differently compiled release binary. Extracted SQLite files were deleted. The earlier plant TSan evidence predates the two creature membership fixes.

The next feeding migration must publish current query positions while retaining the configured index's original cell membership. Vision's initial frame precedes motor, metabolism, reproduction and physics, whereas probabilistic feeding follows physics. Rebuilding spatial membership here would change which candidates the legacy search visits. The serial actor scan also changes prey health and energy before later actors search, so prey eligibility and transfer accounting must continue to observe those live updates. Publication cost belongs inside feeding phase accounting. Regression coverage must include movement across cells, generation changes, and multiple predators sharing prey before migrating the production query.

[Current product parity](../validation/configured_creature_grid_product_parity_2026-09-10.json): all 10/10 current-release checkpoints match the preserved product baseline byte-for-byte, across serial/1/2/4/8 workers and off/sampled telemetry (default, 1,000 creatures, 150 ticks, patch memory on, evolution enabled). All installed systems report checkpoint coverage. Sampled runs validate resolved workers, evolution setting, and 150 recorded ticks; extracted SQLite files are deleted. This check covers the two creature membership fixes and is separate from the earlier performance matrix. Frozen-evolution release matrix and current-revision TSan revalidation remain outstanding.

## Feeding creature CSR migration

Feeding now publishes a private CreatureFrameTable at the start of its timed actor scan, capturing current positions and ecological traits while copying the configured index's existing cell order. Carnivore prey discovery and local niche pressure enumerate this CSR. The scratch table is rebuilt unconditionally before use and is explicitly excluded from authoritative checkpoint state. The initial vision frame remains unchanged.

Energy and prey health eligibility remain live serial reads: earlier actors can kill prey or change energy before later actors search. CSR publication retains valid original grid members even if their current energy is zero; each consuming kernel applies its own energy eligibility. Vision already rejects zero-energy snapshot candidates. Existing pursuit targets retain their original validation rules. No feeding decision cadence or energy-transfer rule changes.

The release build and 47/47 focused vision/frame/predation/niche tests pass. New regressions cover current positions with old cell membership, two predators killing separate prey in one actor scan, and depletion after index publication. [Feeding CSR validation](../validation/feeding_creature_csr_2026-09-10.json) records 20/20 byte-for-byte complete-state baseline matches: serial/1/2/4/8 workers, off/sampled telemetry, frozen/enabled evolution, default preset, 1,000 creatures, patch memory on, 150 ticks. Extracted SQLite files are deleted. Publication currently fills the complete table; its cost and the resulting feeding performance must be measured before claiming a performance gate. Current-revision sanitizers, reproduction migration, and Slice C remain outstanding.

[Feeding CSR product performance](../validation/feeding_csr_product_performance_2026-09-10.json) covers 12 alternating runs at `86e19c3` with the existing dirty worktree: default, 1,000 creatures, four workers, patch memory on, evolution enabled, 150 ticks, measured 100–149, three repeats per binary/profile. The baseline predates vision migration; this is a combined migration comparison, not isolated feeding-only A/B. Median feeding mean rises from 1.501 to 1.843 ms off and 1.737 to 2.100 ms sampled. Actor scan rises from 0.564 to 0.936 ms off and 0.575 to 0.997 ms sampled. Full table publication is therefore the next optimization target before replicating it for reproduction.

Candidate off p50/p95/p99 is 22.685/24.964/26.686 ms; sampled is 24.566/27.858/28.070 ms. Sampled/off p50 is 1.083× (passes 1.10×), queue drops are zero, and ecology digests match. Vision mean is 3.402 ms off and 3.515 ms sampled: the sampled 3.5 ms target narrowly fails in this probe. Product p95 still fails 23 ms. These results do not replace the separate complete-state parity matrix or establish sanitizer coverage.

Creature table sorting now reads each stable ID once into a contiguous key/entity pair before stable sorting, preserving tie order and removing repeated sparse ECS probes from the comparator. [Isolated sort-key A/B](../validation/creature_sort_keys_2026-09-10.json), under the same 1,000-creature product configuration above with three alternating repeats, reduces median actor scan from 0.981 to 0.873 ms off and 0.931 to 0.858 ms sampled; feeding mean is 1.934→1.839 and 1.995→1.927 ms respectively. This is a modest improvement, not elimination of full-table publication cost. All 47 focused tests pass and the serial product complete checkpoint remains byte-identical to the preserved baseline. Current worker/profile matrices and sanitizer validation remain pending for this revision. Candidate p95 remains above the 23 ms target in both profiles.

## Reproduction CSR migration in progress

Reproduction density and mate enumeration now use a phase-local CreatureFrameTable populated before parent collection. Publication retains configured cell membership and captures current positions after motor/metabolism. Density and mate search filter current energy, while cooldown, current-tick readiness, lifecycle and funding checks remain serial and live. The no-index candidate fallback retains its original planar full-scan behavior. Query scratch is excluded from authoritative digest state because every tick rebuilds it before use.

Initial validation: the release build succeeds and the 150-tick serial product checkpoint remains byte-identical to `b1792ed80dc76f170fd84ff3d3506dafa37afa27497ae3d0a5d44cec5830ab9a`. Of 78 focused tests, 77 pass, including the new density regression for current positions, retained old membership, and changing energy across ticks. `ReproductionDeterminism.RealizedChildIsFundedAtomicallyFromUsableParentalEnergy` fails at line 607: debit 184.7636537695372 exceeds asserted bound 145.10262742489283. Rebuilding the preserved pre-migration reproduction sources reproduces precisely the same failure and values; this is not introduced by CSR migration. The fixture/funding contract discrepancy remains unresolved. The candidate sources have been restored. Broader parity, performance, sanitizer checks and focused commit extraction from the pre-existing dirty reproduction changes remain outstanding; Slice B is not declared complete.

[Reproduction product parity](../validation/reproduction_csr_product_parity_2026-09-10.json): 10/10 complete-state checkpoints match the preserved baseline byte-for-byte across serial/1/2/4/8 and off/sampled (default, 1,000 creatures, patch memory on, evolution enabled, 150 ticks). All installed systems report coverage. Sampled runs validate resolved worker settings and 150 recorded ticks. SQLite files are deleted. The restored final build repeats 77/78 focused passes with the identical pre-existing funding-test failure.

[Frozen reproduction parity](../validation/reproduction_csr_frozen_parity_2026-09-10.json) adds 10/10 byte-identical baseline matches under the same worker/profile matrix with evolution frozen, bringing current reproduction coverage to 20/20. The focused migration commit preserves the legacy density overload still called by HEAD's old energy-threshold helper; the existing uncommitted ecology changes already remove both. The working-tree implementation uses CSR for all creature density and mate enumeration. Validation applies to the recorded dirty working tree, not a clean checkout of the partial commit.

The focused reproduction migration is committed as `99a8a7c`. [Isolated reproduction A/B](../validation/reproduction_csr_performance_2026-09-10.json) records 12 alternating runs with distinct pre/post binaries, default, 1,000 creatures, four workers, patch memory on, evolution enabled, 150 ticks, measured ticks 100–149, three repeats. Median reproduction mean regresses from 1.560 to 2.032 ms off and 1.583 to 1.932 ms sampled. Candidate p50/p95/p99 is 25.295/31.381/36.593 ms off and 24.949/28.183/28.704 ms sampled. The off candidate also slowed in unrelated systems, so whole-frame differences cannot all be attributed to this migration. Queue drops are zero; ecology digests match. Both p95 gates fail, and off p99 fails 30 ms. This is a measured regression, not a performance completion claim.

Next: replace repeated full table publication with a compact phase query refresh while retaining original grid membership, current positions, generation validation, and live serial energy/eligibility semantics. Avoid copying packed brain/vision/physics columns solely to answer a neighborhood query. Queries by a newly created observer must still work even if the observer is not a member of the original grid. Only then remeasure and run the outstanding current-revision sanitizers before declaring Slice B gates met.
