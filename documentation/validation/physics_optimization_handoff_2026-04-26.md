# Physics Optimization Handoff - 2026-04-26

## Goal

Optimize the core physics path as aggressively as possible while preserving deterministic simulation behavior. Performance matters more than architectural neatness for this pass, but changes still need to be measurable, reviewable, and safe for the default runtime.

The previous bottleneck, soil, was reduced from ~1.18 ms/tick to ~0.023 ms/tick by changing default soil to a one-layer root substrate. Physics is now the largest remaining system in the high-density benchmark.

## Current Benchmark State

Command used for the current post-soil/post-vision measurement:

```bash
/usr/bin/time -f 'wall_s %e' env \
  EVOL_LOG_LEVEL=warn \
  SIM_PRESET=stability_high_density \
  SIM_STEPS=1200 \
  SIM_OUTPUT_DIR=/tmp/evolution_perf_soil_surface_20260426 \
  SIM_RUN_ID=soil_surface \
  SIM_TELEMETRY_PROFILE=lean \
  SIM_TELEMETRY_FLUSH_INTERVAL_TICKS=120 \
  build/linux-release/bin/sim_app
```

Current top system timings from `/tmp/evolution_perf_soil_surface_20260426/soil_surface/telemetry.sqlite`:

```text
system_name            avg_ms  p95_ms  max_ms   total_ms
physics                0.8587  1.2537  2.2060   1030.48
vision                 0.8002  1.1269  2.3179    960.29
motor                  0.7040  0.9872  2.0126    844.79
brain_inference        0.5437  0.9209  4.3533    652.44
feeding                0.3876  0.6770  1.4891    465.18
plant_growth           0.3591  0.5245  1.1729    430.97
soil                   0.0232  0.1512  0.5311     27.82
```

Baseline before the soil substrate change, after vision optimization:

```text
soil    avg 1.1806 ms, p95 8.3503 ms, total 1416.69 ms
physics avg 0.8527 ms
wall    7.57 s
```

Current wall time after soil change:

```text
wall 6.04 s
```

Physics did not materially change yet. It is now simply exposed as the next hot core system.

## Files To Start With

Primary physics implementation:

```text
sim/src/physics_system.cpp
sim/include/evolution/sim/physics_system.h
sim/src/physics/simple_backend.cpp
sim/include/evolution/sim/physics/simple_backend.h
sim/src/physics/broad_phase.cpp
sim/include/evolution/sim/physics/broad_phase.h
sim/src/physics/narrow_phase.cpp
sim/include/evolution/sim/physics/narrow_phase.h
sim/src/physics/solver.cpp
sim/include/evolution/sim/physics/solver.h
sim/include/evolution/sim/physics/backend.h
sim/include/evolution/sim/physics/physics_types.h
```

Relevant docs:

```text
documentation/modules/physics_system.md
documentation/modules/physics_v1.md
documentation/architecture/module_ownership.md
```

Relevant tests:

```text
tests/physics/test_simple_backend.cpp
tests/physics/test_narrow_phase.cpp
tests/sim/test_physics_world_bounds.cpp
tests/sim/test_contact_sense.cpp
tests/sim/test_integration_system_ordering.cpp
tests/sim/test_runtime_contracts.cpp
```

## Current Physics Shape

`PhysicsSystem::tick()` currently does:

```text
backend_->sync_from_registry(registry, world)
backend_->step(registry, world, fixed_dt)
enforce_world_bounds(registry, world)
stats_cache_ = backend_->stats()
clear every ContactSenseComponent
iterate backend contact events and write contact sense
normalize contact normals
```

`SimplePhysicsBackend` currently does:

```text
sync_from_registry:
  rebuild_body_records
  generate_broad_phase_pairs

step:
  run_narrow_phase
  integrate_forces
  solve_velocity_constraints
  integrate_velocities
  solve_position_constraints
  dispatch_contact_events
  refresh body record positions
```

Likely hot costs:

```text
1. Full body record rebuild every tick
2. Spatial hash clear/rebuild/finalize every tick
3. unordered_map body_lookup every tick and every candidate pair
4. sort+unique candidate pairs every tick
5. solver repeatedly fetches ECS components from registry for every manifold and iteration
6. contact event dispatch builds unordered_map of previous contacts every tick
7. world bounds pass scans all Transform + Kinematics entities separately after physics
8. contact sense clear scans all ContactSenseComponent entities every tick
```

## High-Leverage Optimization Ideas

### 1. Stop rebuilding stable backend metadata every tick

Current `rebuild_body_records()` clears all backend vectors/maps and scans `TransformComponent, ColliderComponent` each tick.

Suggested fast path:

```text
Keep persistent BodyRecord storage.
Refresh positions/kinematics pointers each tick.
Only rebuild membership when collider/body composition changes or entity count/version changes.
```

If there is no existing registry version signal, start with a cheaper conservative step:

```text
reserve capacities once
avoid clearing capacity-heavy structures
replace unordered_map body_lookup with dense/sorted lookup
```

For EnTT entity IDs, a dense vector indexed by `entt::to_integral(entity)` may be fast if IDs are bounded enough. Otherwise sort `BodyRecord` by entity and resolve candidate pairs through binary search or store body indices directly in the broad phase.

### 2. Make broad phase output body indices, not entity pairs

Right now:

```text
SpatialHash stores entt::entity
build_candidate_pairs emits pair<entity, entity>
run_narrow_phase does unordered_map lookup per pair
```

Better:

```text
SpatialHash stores uint32_t body_index
candidate_pairs are pair<uint32_t, uint32_t>
run_narrow_phase directly indexes bodies_[i]
```

This removes a major hash-table dependency from the hot path.

### 3. Replace global pair sort+unique if possible

`SpatialHash::build_candidate_pairs()` sorts all candidate pairs and uniques them every tick for determinism and duplicate removal.

Options:

```text
Fast deterministic option:
  emit uint64 pair keys = min_index << 32 | max_index
  sort uint64_t instead of pair<entity, entity>
  unique keys
  decode to indices during narrow phase

More aggressive option:
  fixed-size/open-addressed pair mark table for duplicate suppression
  then sort only final keys if deterministic ordering is required
```

Sorting integers should be faster and more cache-friendly than sorting pairs of EnTT entities.

### 4. Cache solver body access per manifold

The solver currently fetches ECS components repeatedly:

```text
fetch_body(registry, manifold.entity_a)
fetch_body(registry, manifold.entity_b)
```

This happens for every manifold on every solver iteration. That is a lot of registry lookups.

Better:

```text
ContactManifold stores body_index_a/body_index_b or direct pointers needed by solver.
Solver operates on compact BodyAccess records or BodyRecord references.
```

If changing `ContactManifold` is too invasive, add a backend-local solver function that takes manifolds plus `bodies_` and avoids registry access.

### 5. Split creature-ground from creature-creature if applicable

Many evolution agents probably mostly need:

```text
terrain height contact
world bounds
simple body separation
contact sense
```

If most bodies are upright creatures on terrain, consider a special default fast path:

```text
Integrate planar movement.
Clamp/resolve against terrain height directly.
Only run pairwise collision for nearby creature overlaps.
Skip full 3D solver for static terrain-style contacts.
```

This is behavior-changing, but likely justified for this simulation. The scientific result is creature locomotion and collision avoidance, not physically exact rigid-body dynamics.

### 6. Reduce solver work adaptively but deterministically

Check current scenario config for `solver_iterations`. If it is 6, test 2-4 iterations in the high-density run.

Potential rule:

```text
default solver_iterations = 3 or 4
debug/forensic physics preset = 6
```

Acceptance is not bitwise equality to old physics; acceptance is stable ecology, no tunneling/explosions, valid contact sense, and better tick timings.

### 7. Merge world-bounds and integration pass

`enforce_world_bounds()` performs a separate scan over `TransformComponent, KinematicsComponent` after backend step.

If the backend already iterates dynamic bodies during integration, world bounds and max planar speed clamping can be folded into `integrate_velocities()` or a backend post-integrate pass over `bodies_`.

This saves one ECS view traversal per tick.

### 8. Contact sense clearing can be narrower

Current code clears all `ContactSenseComponent` every physics tick, then writes active contacts.

Faster options:

```text
Track touched contact-sense entities from previous tick and clear only those.
Or stamp ContactSenseComponent with last_contact_tick and let readers treat old ticks as zero.
```

The timestamp approach is very cheap but changes the component contract. It is worth considering if contact sense counts are high.

## Suggested First Implementation Order

1. Add micro/telemetry breakdown inside physics backend if needed.

   Split timing zones or counters for:

   ```text
   rebuild_body_records
   broad_phase
   narrow_phase
   integrate_forces
   solve_velocity
   integrate_velocities
   solve_position
   dispatch_contact_events
   world_bounds
   contact_sense
   ```

   If no fine telemetry is desired, use local Tracy zones or temporary benchmark counters.

2. Convert broad phase from entity pairs to body-index pair keys.

   This is likely the best first code change: high performance upside, limited behavior change, and deterministic ordering can be preserved by sorting `uint64_t` keys.

3. Remove solver registry lookups.

   Add a backend-local solver path that operates on `BodyRecord` references or a compact mutable body array.

4. Fold world bounds into backend integration.

   Avoid the extra registry scan in `PhysicsSystem::tick()`.

5. Test lower solver iteration defaults.

   Only keep this if benchmark plus ecology smoke stays healthy.

## Acceptance Gates

Performance target for `stability_high_density`, 1200 steps, release:

```text
physics avg <= 0.45 ms/tick
physics p95 <= 0.75 ms/tick
wall time meaningfully below 6.04 s
```

Stretch target:

```text
physics avg <= 0.30 ms/tick
```

Correctness and health:

```text
No crash
No NaN/Inf positions or velocities
No systematic boundary explosions
Contact sense tests pass
Narrow phase tests pass
Simple backend tests pass
High-density run completes
Population/ecology telemetry remains plausible
```

Run at minimum:

```bash
cmake --build --preset linux-release --target sim_app
cmake --build --preset linux-debug --target sim_tests

build/linux-debug/bin/sim_tests \
  --gtest_filter=Physics*:SimplePhysics*:NarrowPhase*:PhysicsWorldBounds*:ContactSense*:IntegrationSystemOrdering.* \
  --gtest_color=no

/usr/bin/time -f 'wall_s %e' env \
  EVOL_LOG_LEVEL=warn \
  SIM_PRESET=stability_high_density \
  SIM_STEPS=1200 \
  SIM_OUTPUT_DIR=/tmp/evolution_perf_physics_candidate \
  SIM_RUN_ID=physics_candidate \
  SIM_TELEMETRY_PROFILE=lean \
  SIM_TELEMETRY_FLUSH_INTERVAL_TICKS=120 \
  build/linux-release/bin/sim_app

sqlite3 -header -column \
  /tmp/evolution_perf_physics_candidate/physics_candidate/telemetry.sqlite \
  "with ordered as (
     select system_name, duration_ms,
            row_number() over (partition by system_name order by duration_ms) rn,
            count(*) over (partition by system_name) cnt
      from system_timings
   ),
   agg as (
     select system_name, count(*) samples, avg(duration_ms) avg_ms,
            sum(duration_ms) total_ms, max(duration_ms) max_ms
       from system_timings group by system_name
   ),
   p as (
     select system_name, duration_ms p95_ms
       from ordered where rn = cast(ceil(cnt * 0.95) as int)
   )
   select agg.system_name, samples,
          round(avg_ms,4) avg_ms,
          round(p95_ms,4) p95_ms,
          round(max_ms,4) max_ms,
          round(total_ms,2) total_ms
     from agg join p using(system_name)
    order by total_ms desc limit 16;"
```

## Important Constraints

- Preserve deterministic ordering unless explicitly introducing a viewer-only/adaptive mode.
- Do not use unordered floating-point reductions for simulation-affecting results.
- The worktree is very dirty. Do not revert unrelated files.
- Performance is more important than pretty abstraction for this pass.
- Behavior changes are allowed if justified by stability and benchmark results.
- If C++ library/API guidance is needed, use MCP documentation/reference tools as requested by the user.

## Current Known Build Quirk

`linux-debug` builds repeatedly print:

```text
ninja: warning: premature end of file; recovering
```

The build still completed in this session. Treat this as an existing build-state quirk unless it starts causing failures.

