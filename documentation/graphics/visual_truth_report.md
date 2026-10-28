# Visual truth mission: stopped at Phase 1

Phase 0 is complete as preservation/integration. Phase 1 is partial: the truth
inventory and source gate exist; the numeric readback and perturbation harness
do not. The source gate fails, so Phases 2–6 were not started. No visual repairs
were layered onto a failing gate.

## Gates

| Gate | Required | Measured / status |
|---|---|---|
| Invented visual channels | 0 | **FAIL: 13 reviewed channel groups** |
| Time/random/seed visual inputs | 0 | **FAIL: 51 matching source lines across 19 scanned files**; a line may contain multiple calls |
| Paused positions at 600/3600/18000 | max <= 0.001 m; report p99 | Not measured; stopped before golden harness implementation |
| Paused heading | max <= 1 degree; report p99 | Not measured |
| Dimensions | <= 2% | Not measured; basis scale is not proof of shader-deformed dimensions |
| Stable-ID membership | 100%; zero extras/missing | Not measured; plant batch slot identity is currently unavailable |
| Encoded instance fields | per-field max/p99 | Not measured |
| Running interpolation | report latest-snapshot error | Not measured; no proven spatial bound in existing code |
| Perturbation cross-talk | 0 | Not measured; synthetic-frame harness not implemented |
| Removal / spawn | <= 1 tick; zero ghosts | Not measured |
| Stance-foot slip | p95 < 5% body speed | Not measured |
| Phase 2 sim replay digest | unchanged | Not applicable: no Phase 2 additions |
| Full sim ctest and snapshot hash tests | green apart from allowed failures | Not run: Phase 2 not reached; imported sim baseline is not recertified here |
| Windows RTX 3070 real frame time, 300 creatures / 2000 plants / ~300 genomes | p95 <= 16.6 ms; p50/p95/p99 | Not run; no CPU/GPU/sim cost claim |
| Main-thread bake budget | <= 2 ms/frame | Not measured; current baker is still synchronous |
| Mesh cache memory | stated bounded cap | Not implemented; current cache is six persistent archetype resources |
| Linux native extension | build | PASS: cmake --build build/linux-release --target evolution_sim_gdextension -j 4, exit 0 |
| Godot source-gate self-test | positive/negative fixtures pass | PASS: 8 positive, 4 negative, 2 comments, 1 quoted label, 1 embedded shader fixture |
| Headless project import and product smoke | pass | Not run; successful headless test entry is not a product smoke |
| Windows build / check | run if available | Not run after stop gate; Windows availability not assessed |
| 3 zoom captures and action close-ups | real current-source captures | Not produced; no action contract yet; old captures are not evidence |

The 13 groups are recorded as `INVENTED` in [visual_truth_matrix.md](visual_truth_matrix.md).
Counts group related channels rather than claiming 13 individual rendering operations.
The source scan includes both product entrypoints, scenic presentation and embedded
shaders. It deliberately permits wall-clock performance measurements (`Time.get_ticks_usec`)
and catches shader `TIME`. It is a lexical regression tripwire plus a manually
reviewed inventory, not proof that all possible forms of invented state are detected.

## Evidence and reproduction

From the graphics checkout:

```sh
./tools/run_godot_wsl.sh --headless --script res://tests/visual_truth_source_gate.gd -- --self-test
./tools/run_godot_wsl.sh --headless --script res://tests/visual_truth_source_gate.gd
```

The first exits 0. The second exits 1 and writes
`output/visual_truth/source_gate.json` with every offending path, line and source
expression, plus the 13 channel names. Evidence is generated under ignored output,
not checked in. Linux Godot version used: 4.4.1.

| File | Matching lines |
|---|---:|
| scripts/WorldDressingRenderer.gd | 17 |
| scripts/ShorelineStudy.gd | 14 |
| scripts/WorldRenderer.gd | 6 |
| assets/shaders/creature_coat.gdshader | 6 |
| assets/shaders/live_foliage.gdshader | 2 |
| assets/shaders/shoreline_foliage.gdshader | 2 |
| assets/shaders/shoreline_water.gdshader | 2 |
| scripts/LiveShoreline.gd | 1 |
| native/evolution_sim/src/evolution_sim_node.cpp | 1 |

All paths in this table are under `game/`. Examples: plant identity hash in the
native bridge, fixed coat lattice noise, seeded scenery transforms, foliage gusts
and water caustics driven by shader TIME. Literal HUD text `SIM TIME` is excluded.

## Commits by phase

- Phase 0: `f60d063` — WIP preservation of interrupted baker and cache changes;
  explicitly unverified, not finished anatomy work.
- Phase 0: `9bddc7d` — merge of committed sim baseline `4534e82`; includes body-plan,
  calibration and grazing-refuge work. No later concurrent sim work was imported.
- Phase 1: commit containing this report — source truth gate, scanner fixtures,
  full field/channel inventory, and one-page design note.
- Phases 2–6: none.

## Shared-contract diff for first review

**No new sim_api changes were authored in this mission.** The Phase 0 merge brings
in these existing changes (review relative to merge first parent):

- `sim/include/evolution/sim_api/sim_snapshot.h`: fixed-size body-plan payload.
- `sim/src/sim_api/evolution_sim.cpp`: read-only body-plan snapshot extraction.
- `sim/src/sim_api/simulation_runner.cpp`: body-plan fields in render state hash.
- `sim/src/sim_api/snapshot_hash.cpp`: body-plan fields in snapshot hash.
- `tests/sim/test_sim_api.cpp`: body-plan payload assertions.
- `documentation/data-contracts/render_snapshots.md`: body-plan field contract.

```sh
git diff 9bddc7d^1 9bddc7d -- sim/include/evolution/sim_api/ sim/src/sim_api/ tests/sim/test_sim_api.cpp documentation/data-contracts/render_snapshots.md
```

There is no action, target, lineage, explicit crown/alive or death-list addition.
The merge also imports sim/genetics/system changes already made on work/sim; those
are upstream integration, not new graphics-lane simulation edits.

## Open risks

- The interrupted baker tweak is preserved as WIP; no new topology certification.
- The bridge omits all segment genes; the current renderer remains six archetypes.
- LiveShoreline terrain comes from a stored asset, not necessarily the live world.
- Growth, health and real armour/mouth values are not correctly represented.
- Pause can retain an interpolated pose and expose uninitialized spawn slots.
- Stable-ID readback for plants and shader-space dimensions still needs engineering.
- Untracked asset directories were preserved and were not added to these commits.
- No claims of ecological closure, replay equivalence or Windows rendering performance.

## Proposed

Resolve the phase-order conflict explicitly: permit a measured failing baseline
harness before visual repair, then enforce the zero-invented and numeric gates as
exit criteria for the relevant repair phases. The current strict instruction to
stop at any failed gate prevents reaching Phases 3–5, where several existing
failures would be repaired. No phase order was changed during this run.

This is a gate-failure report, not completion of the viewer mission.
