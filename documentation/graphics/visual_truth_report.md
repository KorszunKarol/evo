# Visual truth mission report

Phase 1 is complete. Phase 2 stops before implementation because mandatory committed
feeding/death observations are unavailable at the snapshot boundary, and physical
corpses have no simulation lifetime. Obtaining them needs changes outside sim_api.
No simulation systems or sim_api files were changed in this continuation.

## Shared-contract diff for first review

**New sim_api diff: empty.** No action enum, target, lineage, plant-state or death-list
API was partially landed. See [Phase 2 evidence](visual_truth_phase2.md).

The Phase 0 merge still includes these pre-existing shared-contract changes:

- sim/include/evolution/sim_api/sim_snapshot.h
- sim/src/sim_api/evolution_sim.cpp
- sim/src/sim_api/simulation_runner.cpp
- sim/src/sim_api/snapshot_hash.cpp
- tests/sim/test_sim_api.cpp
- documentation/data-contracts/render_snapshots.md

Review that imported diff with:

```sh
git diff 9bddc7d^1 9bddc7d -- sim/include/evolution/sim_api/ sim/src/sim_api/ tests/sim/test_sim_api.cpp documentation/data-contracts/render_snapshots.md
```

The authored native bridge contract is separate: EvolutionSimNode now returns
`get_plant_render_state()` with lossless IDs and packed rows. It replaces the old
buffer-only getter. Diagnostic raw-reference and single-field probe methods mutate
private snapshot copies only and share the exact product packers. Rebuild the
Windows extension before using the changed scripts there. Linux was rebuilt.

## Gates

| Gate / exit phase | Measurement | Result |
|---|---|---|
| Paused creature position / 1 | max 2.38418579e-07 m; limit 0.001 m | PASS |
| Paused plant position / 1 | max 6.8199848e-08 m; limit 0.001 m | PASS |
| Paused heading / 1 | max 1.84820525e-06 degrees; limit 1 degree | PASS |
| Stable-ID membership / 1 | 100% at all three goldens; zero missing, extra, duplicate or unmapped slots | PASS |
| Spawn/removal/pause / 1 | 6 synthetic lifecycle cases, including 65-instance growth and IDs above 2^53; repeated pause stable | PASS |
| Actual ProductRuntime latency / 1 | spawn 1 tick; removal 1 tick; ghosts 0 | PASS |
| Raw snapshot perturbations / relevant repair phase | 43 fields, 0 cross-talk cases | BASELINE |
| Renderer-stream perturbations / 3 | 37 fields, 1 cross-talk case(s) | BASELINE FAIL |
| Undeformed creature dimensions / 3 | worst axis error 33.590129%; limit 2% | BASELINE FAIL |
| Topology and GPU-deformed body dimensions / 3 | Not certified by CPU buffer/rest-AABB readback | NOT RUN |
| Gait and stance-foot slip / 4 | p95 <5% body speed required; not measured | NOT RUN |
| Misleading channels / 5 | 6; required zero | BASELINE FAIL |
| Source truth / 5 | 6 unapproved coat-noise lines; 43 reviewed ambient lines in 9 pinned files | BASELINE FAIL |
| Linux extension build | evolution_sim_gdextension, Release, exit 0 | PASS |
| Headless import and product smoke | Godot 4.4.1, editor import and 3-second Main scene smoke, exit 0; no script errors | PASS |
| Existing morphology regressions | invariance, distance phase, pause byte equality, stationary/replay reset, vertex colours | PASS |
| Source-gate fixtures | forbidden inputs, comments/labels, embedded shader, approved expression, unapproved expression and script TIME | PASS |
| Replay digest / 2 | Not run; Phase 2 authored no sim_api additions | NOT RUN |
| Full sim ctest and snapshot hash suite / 2 | Not run; phase stopped before contract implementation | NOT RUN |
| Windows RTX 3070, 300 creatures / 2000 plants / ~300 genomes | p50/p95/p99 frame time not measured; p95 <=16.6 ms required | NOT RUN |
| Bake budget / 3 | <=2 ms/frame required; current baker remains synchronous | NOT MET / NOT BENCHMARKED |
| Mesh-cache cap / 3 | Bounded per-genome three-LOD cache not implemented | NOT MET |
| Windows build/check | Deferred at Phase 2 stop; existing staged DLL was not replaced | NOT RUN |
| Three zoom captures and action close-ups | Not produced at this stop; no invented action captures | NOT RUN |

## Golden samples

Serial product_viewer; fixed scenario seeds: genome/terrain 2025, plants 1337,
reproduction 48879. Actual MultiMesh.buffer readback is decoded by stable ID,
including every visible slot. Headless per-instance getters return identity after
bulk upload in Godot 4.4.1; this is why the public bulk-buffer getter is used.
Expected position/heading exports retain double precision.

| Tick | Creatures | Plants | Matched | Missing / extra / duplicate / unmapped |
|---|---:|---:|---:|---|
| 600 | 44 | 1680 | 1724 | 0 / 0 / 0 / 0 |
| 3600 | 96 | 1681 | 1777 | 0 / 0 / 0 / 0 |
| 18000 | 111 | 1688 | 1799 | 0 / 0 / 0 / 0 |

Each cell below is **max / p99** at that tick (nearest-rank p99). Position is
metres, heading radians, scales/dimensions relative fractions; other values are
absolute encoded-channel errors. Rest-mesh dimensions exclude shader deformation.

| Metric | 600 | 3600 | 18000 |
|---|---:|---:|---:|
| bridge.blue | 0 / 0 | 0 / 0 | 0 / 0 |
| bridge.brain | 0 / 0 | 0 / 0 | 0 / 0 |
| bridge.density | 0 / 0 | 0 / 0 | 0 / 0 |
| bridge.diet | 0 / 0 | 0 / 0 | 0 / 0 |
| bridge.energy | 0 / 0 | 0 / 0 | 0 / 0 |
| bridge.family | 0 / 0 | 0 / 0 | 0 / 0 |
| bridge.feet_x | 0 / 0 | 0 / 0 | 0 / 0 |
| bridge.feet_y | 0 / 0 | 0 / 0 | 0 / 0 |
| bridge.feet_z | 0 / 0 | 0 / 0 | 0 / 0 |
| bridge.green | 0 / 0 | 0 / 0 | 0 / 0 |
| bridge.growth | 0 / 0 | 0 / 0 | 0 / 0 |
| bridge.heading_x | 0 / 0 | 0 / 0 | 0 / 0 |
| bridge.heading_z | 0 / 0 | 0 / 0 | 0 / 0 |
| bridge.health | 0 / 0 | 0 / 0 | 0 / 0 |
| bridge.height | 0 / 0 | 0 / 0 | 0 / 0 |
| bridge.length | 0 / 0 | 0 / 0 | 0 / 0 |
| bridge.red | 0 / 0 | 0 / 0 | 0 / 0 |
| bridge.species | 0 / 0 | 0 / 0 | 0 / 0 |
| bridge.velocity_x | 0 / 0 | 0 / 0 | 0 / 0 |
| bridge.velocity_z | 0 / 0 | 0 / 0 | 0 / 0 |
| bridge.width | 0 / 0 | 0 / 0 | 0 / 0 |
| creature.color_0 | 2.98023e-08 / 2.98023e-08 | 5.96046e-08 / 5.96046e-08 | 2.98023e-08 / 2.98023e-08 |
| creature.color_1 | 5.96046e-08 / 5.96046e-08 | 8.9407e-08 / 8.9407e-08 | 5.96046e-08 / 2.98023e-08 |
| creature.color_2 | 5.96046e-08 / 5.96046e-08 | 8.9407e-08 / 8.9407e-08 | 5.96046e-08 / 2.98023e-08 |
| creature.color_3 | 0 / 0 | 0 / 0 | 0 / 0 |
| creature.custom_amount_paused | 2.63031e-08 / 2.63031e-08 | 2.76202e-08 / 2.76202e-08 | 2.72903e-08 / 2.64844e-08 |
| creature.custom_brain_diet | 8.50237e-08 / 8.50237e-08 | 8.50237e-08 / 8.50237e-08 | 8.50237e-08 / 8.50237e-08 |
| creature.custom_density | 0 / 0 | 0 / 0 | 0 / 0 |
| creature.custom_phase | 1.88763e-08 / 1.88763e-08 | 2.41976e-07 / 2.41976e-07 | 8.99598e-08 / 8.8633e-08 |
| creature.heading_radians | 1.8311e-08 / 1.8311e-08 | 3.22573e-08 / 3.22573e-08 | 2.51872e-08 / 2.18907e-08 |
| creature.position_metres | 2.38419e-07 / 2.38419e-07 | 2.38419e-07 / 2.38419e-07 | 2.38419e-07 / 2.38419e-07 |
| creature.rest_mesh_dimensions_0_fraction | 0.321514 / 0.321514 | 0.321514 / 0.321514 | 0.321514 / 0.321514 |
| creature.rest_mesh_dimensions_1_fraction | 0.335901 / 0.335901 | 0.335901 / 0.335901 | 0.335901 / 0.335901 |
| creature.rest_mesh_dimensions_2_fraction | 0.283052 / 0.283052 | 0.283052 / 0.283052 | 0.283052 / 0.283052 |
| creature.scale_0_fraction | 1.07669e-07 / 1.07669e-07 | 1.08834e-07 / 1.08834e-07 | 1.18429e-07 / 1.16627e-07 |
| creature.scale_1_fraction | 0 / 0 | 0 / 0 | 0 / 0 |
| creature.scale_2_fraction | 1.13126e-07 / 1.13126e-07 | 1.13683e-07 / 1.13683e-07 | 1.12848e-07 / 1.10989e-07 |
| plant.ambient_heading_radians | 4.20552e-07 / 3.75728e-07 | 4.20552e-07 / 3.77717e-07 | 4.12541e-07 / 3.77889e-07 |
| plant.custom_foliage | 0 / 0 | 0 / 0 | 0 / 0 |
| plant.custom_stress | 0 / 0 | 0 / 0 | 0 / 0 |
| plant.custom_unused_a | 0 / 0 | 0 / 0 | 0 / 0 |
| plant.custom_unused_b | 0 / 0 | 0 / 0 | 0 / 0 |
| plant.position_metres | 6.81998e-08 / 6.81998e-08 | 6.81998e-08 / 6.81998e-08 | 6.81998e-08 / 6.81998e-08 |
| plant.rest_mesh_dimensions_0_fraction | 2.27017e-07 / 1.66428e-07 | 2.22664e-07 / 1.79004e-07 | 2.16928e-07 / 1.64013e-07 |
| plant.rest_mesh_dimensions_1_fraction | 0 / 0 | 0 / 0 | 0 / 0 |
| plant.rest_mesh_dimensions_2_fraction | 2.08118e-07 / 1.64309e-07 | 1.9193e-07 / 1.66637e-07 | 1.7483e-07 / 1.54076e-07 |
| plant.scale_0_fraction | 1.19046e-07 / 1.09241e-07 | 1.1835e-07 / 1.05249e-07 | 1.17288e-07 / 1.02144e-07 |
| plant.scale_1_fraction | 0 / 0 | 0 / 0 | 0 / 0 |
| plant.scale_2_fraction | 1.19046e-07 / 1.09241e-07 | 1.1835e-07 / 1.05249e-07 | 1.17288e-07 / 1.02144e-07 |

## Running interpolation and perturbation baseline

Real-time ProductRuntime sampled 34 snapshot frames over two seconds.
Latest-snapshot position lag: max 0.0799212605 m, p99 0.0271385089 m.
Heading lag: max 25.9312885 degrees, p99 11.0743064 degrees.
These are interpolation lag measurements, not paused errors or performance results.
The golden JSON additionally records deterministic arrival and half-interval errors.

Interpolation uses the measured snapshot arrival interval, clamped to 1–500 ms,
with no extrapolation. It blends the last displayed pose toward the latest pose.
A bound for arbitrary stalls/dropped publications has not been proved. Pause
settles to the latest pose. Gait amplitude now uses snapshot-to-snapshot travel,
rather than frame-subdivision distance, and stays frozen on repeated pause calls.
The final golden checks assert all encoded errors <=1e-5 without weakening tests.

Native perturbations modify one field of a private WorldSnapshot, use the same
product packers and then read actual MultiMesh buffers. The 43 cases exercise motion/plant encodings plus selected hidden
health/growth/plan summaries, and check every non-target entity for isolation.
They do not certify shader-deformed pose, eye/plate geometry or every segment gene.
The separate 37-field stream suite deliberately crosses the old 0.70 length
threshold: changing length also changes the mesh. This remains a real Phase 3
cross-talk failure; the expected-channel rule was not relaxed to hide it.

Plant id-driven brightness was removed. Root yaw and normalized art variant
remain AMBIENT. TIME-based environment material code is in explicitly AMBIENT
shader/include files, and each allowlist entry pins the file SHA-256 and exact
reviewed expressions plus its reason. A changed file requires re-review.
Six misleading creature channel groups remain for the later repair phases.

Development and health remain explicitly hidden as independent channels.
Existing simulation-derived plant dimensions still carry growth indirectly.

## Reproduce and evidence

Build the Linux extension and update the editor/debug filename too; the two
library names must refer to the same fresh binary. A stale debug binary was
detected and corrected during this run.

```sh
cmake --build build/linux-release --target evolution_sim_gdextension -j 4
cp --reflink=auto game/addons/evolution_sim/libevolution_sim.linux.template_release.x86_64.so game/addons/evolution_sim/libevolution_sim.linux.template_debug.x86_64.so
./tools/run_godot_wsl.sh --headless --editor --import --quit
./tools/run_godot_wsl.sh --headless --script res://tests/visual_truth_probe.gd
./tools/run_godot_wsl.sh --headless --script res://tests/visual_truth_snapshot_perturbations.gd
./tools/run_godot_wsl.sh --headless --script res://tests/visual_truth_runtime_probe.gd
./tools/run_godot_wsl.sh --headless --script res://tests/visual_truth_source_gate.gd -- --self-test
./tools/run_godot_wsl.sh --headless --script res://tests/visual_truth_source_gate.gd
./tools/run_godot_wsl.sh --headless --script res://tests/creature_morphology_probe.gd -- --visual-only
EVOL_VIEWER_PERF_SECONDS=3 ./tools/run_godot_wsl.sh --headless
```

The source gate exits 1 for the expected Phase 5 baseline. Numeric/runtime,
perturbation execution and source self-tests exit 0. Perturbation JSON lists
the actual baseline cross-talk separately from harness execution status.

Generated evidence (ignored output, not committed):

- [Golden numeric results](../../output/visual_truth/numeric_baseline.json)
- [Raw-snapshot perturbations](../../output/visual_truth/snapshot_perturbations.json)
- [Runtime membership/interpolation](../../output/visual_truth/runtime_membership.json)
- [Source-gate findings and ambient approvals](../../output/visual_truth/source_gate.json)

## Phase 2 stop evidence

Successful legacy grazing stores only a bearing/ticks-since-feed; the committed
target is local and reaches optional sampled telemetry. Nonlegacy outcome buffers
are cleared by Accounting before snapshot extraction. Death cause exists in a
destruction closure; the entity is destroyed before the tick ends. No corpse
entity/lifetime exists. Patch corpse_half_life_s decays a nutrient field and cannot
truthfully drive a body fade. Exact source locations and rejected approximations
are in [visual_truth_phase2.md](visual_truth_phase2.md).

This is the explicit stop condition requiring a change outside sim_api, rather
than an expected later-phase visual baseline failure. Phases 3–6 were not started.

## Commits by phase

- Phase 0: f60d063 — preserved interrupted baker/cache work as WIP.
- Phase 0: 9bddc7d — integrated the committed sim baseline through 4534e82.
- Initial Phase 1: d220487 — original binary inventory/source gate.
- Corrected Phase 1: e542027 — numeric/perturbation harness, stable IDs, pause/membership fixes and reviewed truth classes.
- Phase 2: this report/design evidence only; no shared-contract code.

## Open risks and code-quality accounting

- GPU-deformed dimensions, feet, gait correctness and body topology are not certified.
- The six-archetype classifier, false anatomy mappings and coat noise remain visible baseline failures.
- LiveShoreline still uses a stored terrain asset; existing inspector values still use inspect_entity rather than snapshot-only fields.
- Windows extension rebuild and native rendered validation remain outstanding; no GPU, frame-time or ecological-health claim is made from a headless smoke.
- The Phase 0 baker remains WIP and was not certified by a new topology probe.
- Source scanning plus pinned review is a regression tripwire, not a semantic proof of arbitrary shader data flow.
- No simulation behavior was changed; full ecological/replay certification was not rerun.
- Every product script remains <=400 lines; batch buffers are reused and old plant shader/diff-argument code was removed.
- Units added beyond the initial brief: shared pure packers and a native private-snapshot field probe, plus separate actual-runtime and snapshot-perturbation entrypoints. These are necessary to test the real product path without a duplicate renderer or mutating the live simulation.
- Existing untracked asset/source directories were preserved and excluded from commits.

## Proposed

1. On the sim lane, retain the committed feeding target and exact death observations until snapshot extraction, with reserved bounded storage and no simulation decision changes. This requires expanding the allowed paths beyond sim_api.
2. Decide the actual corpse contract: immediate removal is current reality; a visible retained corpse/fade requires a real body lifetime in the simulation. Patch nutrient half-life is not that contract.
3. Resume the specified Phase 2 implementation and full sim/hash/replay checks after those sources exist, then continue the body, gait, actions and inspector phases with their assigned exit gates.
