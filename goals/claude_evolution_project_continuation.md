# Continue the Evolution Sandbox from the Live Shoreline Preview

## Objective

Turn the current Live Shoreline preview into a trustworthy, readable, technically sound vertical slice, then continue one evidence-selected high-value project task through implementation and real validation. Start by investigating the latest capture's apparent creature-placement/readability problem. Challenge the assumptions behind the current scene, viewer architecture, and project priorities; fix only causes demonstrated by source or controlled runs. Preserve the larger goal of a deterministic, emergent evolution sandbox. This task does not claim ecological closure or graphics completion unless their full acceptance evidence is produced.

## Context and fixed decisions

- Repository root: `/home/karolito/evolution-sim`, simulation worktree `work/sim`.
- Graphics worktree: `/home/karolito/evolution-graphics`, branch `work/graphics`.
- Integration worktree: `/home/karolito/evolution-integration`; native Windows preview stage: `C:\dev\evolution-live-preview`.
- All three worktrees contain substantial dirty work. Inspect and preserve every pre-existing edit. Never reset, clean, broadly revert, or broadly stage. Keep simulation, graphics, and integration ownership on their intended branches.
- The Windows Godot 4.7.2 Vulkan preview launched on the RTX 3070 Laptop GPU. `LiveShoreline.tscn` ran from the integration stage; its first fresh capture was 1600x900 and showed 397 living plants and 60 creatures at 8.2 simulated seconds. Import and startup error logs were empty. Capture: `C:\dev\evolution-live-preview\captures\live-shoreline.png`. Launch script: `tools/windows/preview_live_vegetation.ps1` in the graphics worktree. The current stage may not reflect the newest source, so verify provenance and refresh it through the documented integration path before relying on it.
- The capture appears to show creatures crowded or suspended over the pond and a composition/readability mismatch. This is an observation to diagnose, not proof of a simulation or renderer bug. Separate camera perspective, water depth/height, world coordinate mapping, instance transforms, stale snapshots/native binaries, and actual creature behavior before choosing a fix.
- `LiveShoreline.gd` derives live plants and creatures from simulation snapshots, while the shoreline study also includes explicitly scenic dressing. Keep scenic assets visually distinct from living simulation state. The C++ simulation owns scientific state; Godot consumes snapshots and submits commands. Presentation must not alter deterministic state.
- The autonomous ecosystem closure goal remains unproven: prior runs showed generational turnover but not robust multi-seed closure. Do not infer current closure from this viewer run. The performance track also has specific parity, sanitizer, telemetry, and benchmark gates; consult its current evidence before claiming completion.
- Read the repository `AGENTS.md` and relevant current graphics/simulation goals and architecture docs. Current source, branch state, runtime artifacts, and latest user directions outrank stale handoffs.

## Requirements

1. Reproduce the current scene from verified source provenance and record a fresh baseline capture, scene configuration, native extension hash, Godot/renderer/GPU, simulation seed/time, and visible entity counts.
2. Diagnose the apparent creature placement/readability issue using the real snapshot data and source path. Determine whether the cause is data, coordinate/height conversion, instance transform, camera/composition, or expected simulation behavior. Make the smallest coherent fix supported by evidence; preserve the scientific/rendering boundary.
3. Improve the scene as a product-facing simulation view: readable creature silhouettes and ground/water contact, legible shoreline and vegetation, clear distinction between simulated and scenic content, and usable camera/HUD controls. Do not add hand-authored ecological outcomes or hide missing simulation data with decorative content.
4. After fixing the scene, inspect the current project goals and evidence, challenge at least two material assumptions or candidate priorities, and choose the next highest-value bounded task. Implement and validate one complete vertical slice through its real execution path rather than returning only a critique or roadmap. Keep changes within one owner worktree where possible; coordinate shared contracts through `dev`.
5. Preserve determinism, stable IDs, fixed simulation ticks, telemetry non-interference, and exact energy/nutrient accounting. Do not change simulation behavior to solve a presentation defect unless a controlled experiment establishes that simulation behavior is the cause and the change is ecologically justified.
6. Keep all work reviewable. Add or update focused tests for changed contracts and run relevant checks required by `AGENTS.md`. Do not make unsupported performance, ecological-closure, or visual-quality claims.

## Initial execution strategy

1. Inspect `pwd`, branch, and dirty status in each involved worktree. Read `AGENTS.md`, `goals/evolution_viewer_graphics_rebuild.md`, `documentation/graphics/roadmap_status.md`, `goals/autonomous_ecosystem_closure_handoff.md`, and `goals/evolution_sim_performance_continuation.md`. Verify which files and commits are actually current.
2. Inspect the staged scene and capture, plus `LiveShoreline.gd`, `ShorelineStudy.gd`, `WorldRenderer.gd`, `PlantRenderer.gd`, `CreatureRenderer.gd`, the native snapshot bridge, and relevant simulation position/height contracts. Compare extension and source hashes. Do not overwrite the current preview stage until its contents and provenance are recorded.
3. Rebuild or refresh a cleanly identified integration preview from the current `work/sim` and `work/graphics` sources using the documented staging/build scripts. Keep the existing stage and captures recoverable. Reproduce a fresh baseline at a fixed seed and camera.
4. Trace a small sample of stable creature IDs from simulation snapshot coordinates through native buffers into rendered transforms. Compare their positions and vertical clearance against terrain and water samples. Capture additional camera angles or a debug overlay if needed. Classify the cause before editing.
5. Implement the smallest supported scene fix, then rerun the native Windows viewer. Save before/after captures and runtime logs. If the displayed behavior is actually valid simulation state, improve framing/inspection/readability and document that conclusion instead of modifying the ecology.
6. Review open simulation, viewer, and performance gates. Challenge assumptions with source-level checks and targeted experiments, select one high-value bounded slice, then complete it with tests/build/runtime evidence.

## Adaptive decision framework

- Prefer source-backed diagnosis over visual guessing. If a fresh source-matched run does not reproduce the anomaly, locate the stale artifact or nondeterministic presentation path before changing code.
- If entities are truly at valid world positions but the camera makes the water grouping look wrong, fix composition, scale cues, shoreline readability, or inspection controls. If transforms disagree with snapshots or height fields, fix the relevant contract/consumer and add a focused regression check.
- Re-evaluate whether scenic foreground dressing obscures or contradicts live ecological state. Retain it only where it supports scale and does not mislead the viewer about what is simulated.
- The next project task may come from graphics, ecology closure, or performance. Select it from current failing gates, expected impact, and feasibility; do not default to adding features or pursuing an old plan unchanged. Record at least two challenged assumptions, the evidence, and the chosen trade-off.
- Keep ecological closure, rendering polish, and performance as separate claims. A successful screenshot does not prove simulation health; a healthy simulation does not prove a readable viewer.
- If a required Windows/native capability is unavailable, test the strongest local alternative and report the exact remaining limitation. Do not stop after a failed first launch or after writing a plan.

## Validation

- Verify clean import/startup logs and a visible complete world in the native Windows Godot renderer. Record Godot version, renderer, GPU, native extension/source hashes, scenario/seed, and capture path.
- For a placement fix, verify representative stable IDs against the authoritative snapshot and terrain/water heights; capture before/after from the same camera and seed. Confirm the viewer remains responsive and no bridge/script/shader errors occur.
- Run focused C++/Godot checks for changed contracts, plus the relevant build and runtime smoke path. If simulation behavior changes, also verify same-seed determinism and energy/nutrient accounting; run scenario telemetry checks suited to that behavior.
- For the follow-on vertical slice, define its acceptance check before implementation and provide real execution evidence, not only unit tests or a mocked scene.
- Report failed as well as successful checks and distinguish evidence from inference.

## Non-solutions

- Changing simulation rules, creature positions, water height, or seed just to make one screenshot look better without tracing the state path.
- Treating a stale staged binary or old capture as current-source validation.
- Hiding awkward entities, falsifying counts, replacing live organisms with static props, or labeling scenic dressing as simulated ecology.
- Returning only an architecture critique, a backlog, or a new handoff without completing a validated vertical slice.
- Claiming the ecosystem is self-sustaining, the viewer is finished, or a performance gate passes from this one preview.
- Resetting/cleaning the dirty worktrees, mixing unrelated changes, or modifying shared contracts without checking both producer and consumer.

## Completion report

Return: the confirmed cause of the preview issue (or evidence that it was a framing/expected-state issue); source/build provenance and fresh before/after captures; files changed and worktree/branch ownership; exact commands and outcomes for builds, tests, and native runtime checks; the two or more challenged assumptions and how evidence changed the design or priority; the next vertical slice completed and its measured outcome; any failed experiments; and unresolved blockers or scientific/product risks. State clearly that broader graphics completion and ecological closure remain open unless their independent gates were met.
