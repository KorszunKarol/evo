# Evolution Sandbox Viewer Graphics Rebuild

## Goal

Rebuild the Godot viewer into a polished, grounded evolution-simulation product. The viewer must make the existing deterministic ecosystem understandable and beautiful while preserving the simulation as the sole source of scientific truth.

The target is a realistic simulation-game presentation inspired by the copied reference image, but not a literal recreation of its cinematic fantasy content. Use the reference for composition, visual hierarchy, restrained UI, warm/cool color relationships, readable silhouettes, water reflections, and atmospheric depth. Do not add scripted creatures, fantasy scenery, decorative ecology, or visual outcomes that are not supported by simulation state.

Style reference: [`assets/style_reference/evolution_viewer_style_reference.png`](../assets/style_reference/evolution_viewer_style_reference.png)

The reference is a 1536x1024 PNG copied from the newest file in `/mnt/c/Users/korsz/Downloads/` on 2026-09-11:
`c782d898-f8a0-4ca8-9d13-51e7046a23d3.png`

## Non-negotiable invariants

- C++ simulation remains authoritative for all scientific state.
- Godot only consumes immutable render snapshots and submits explicit commands.
- Rendering, interpolation, lighting, effects, and quality adaptation must never affect simulation state, RNG, tick order, or deterministic replay.
- Fixed simulation `dt = 1/60` remains unchanged.
- Stable entity IDs are used by selection, inspection, camera follow, and commands. Godot must not retain EnTT handles.
- No Godot node per plant or creature.
- No per-entity native bridge calls during normal rendering.
- All large render transfers use packed contiguous buffers or shared frame data.
- Every worker or render thread only reads immutable frame data.
- Missing or incomplete frame data must produce an explicit loading/diagnostic state, never a silent empty world.
- Viewer-only interpolation and adaptive quality are presentation concerns and must not silently alter scientific results.

## Current diagnosis

The current frontend contains useful pieces: a native GDExtension, `WorldSnapshot`/render-frame concepts, packed plant and creature buffers, `MultiMeshInstance3D`, camera and HUD scripts, and static terrain/water accessors. It is not yet a coherent rendering system.

Observed weaknesses to remove:

- terrain, water, and dynamic buffers are requested through separate calls with asynchronous readiness hazards;
- static world data can be requested before the first complete runtime snapshot and leave a blue empty viewport;
- terrain is currently built as one basic mesh with flat vertex normals and simple colors;
- plants and creatures use placeholder primitive meshes without visual-family or morphology mapping;
- there is no robust snapshot interpolation layer;
- diagnostics do not identify missing frame sections;
- the frontend does not yet expose a complete visual event stream;
- materials and atmosphere are globally applied instead of being driven by biome and visual-trait data;
- the native extension must be packaged consistently for debug and release builds;
- generated visual polish must not hide missing or invalid simulation data.

## Target architecture

Use a small number of explicit modules with clear ownership. Do not create generic manager/service layers or mirror the simulation's ECS in Godot.

```text
Simulation Core (C++)
  deterministic systems, ECS, ecology, physics, genetics
              |
              | immutable RenderFrameView + command queue
              v
Render Extraction (C++)
  stable-ID mapping, compact visual traits, terrain chunks, events, metrics
              |
              | one complete frame boundary
              v
Godot Native Bridge (C++)
  acquire frame, packed buffers, diagnostics, command submission
              |
              v
Godot Presentation Runtime (GDScript/C++)
  frame handoff, interpolation, camera, selection, UI, quality policy
              |
              v
GPU Renderer
  terrain chunks, biome materials, water, vegetation, creatures, effects
```

### Simulation core

Owns scientific state, update order, RNG, ecology, and deterministic commands. It does not depend on Godot rendering types.

### Render extraction

Owns translation from simulation state to visual state. It may read simulation state at a defined snapshot boundary but must not mutate it. It produces compact values:

- positions and orientations;
- scale and morphology buckets;
- stable IDs;
- species and diet visual buckets;
- maturity, vigor, health, and stress values;
- biome IDs and environmental fields;
- event records;
- aggregate metrics.

It must not expose registry pointers, ECS views, mutable references, or raw implementation details.

### Native bridge

Owns the public Godot contract and lifecycle. It should expose one complete-frame acquisition operation:

```cpp
bool acquire_render_frame(RenderFrameView& out, double presentation_time);
```

The returned frame must have a sequence number, tick, time, world bounds, and explicit section readiness. Terrain, water, biomes, plants, creatures, overlays, and events must belong to the same snapshot sequence.

The bridge also owns:

- debug/release extension packaging;
- bounded packed-array conversion;
- stable-ID queries for selection and inspection;
- command submission;
- bridge diagnostics;
- shutdown and resource ownership.

### Godot presentation runtime

Owns visual state only:

- previous/current frame references;
- interpolation alpha;
- camera and controls;
- selected stable ID;
- visual quality tier;
- render events and effect lifetimes;
- UI state;
- frame-time instrumentation.

It must never call into C++ once per entity in a normal frame.

### GPU renderer

Owns materials, mesh families, chunk uploads, LOD, instancing, and effects. It consumes packed data and does not know simulation rules.

## Complete render-frame contract

Replace separate ad hoc terrain/water/dynamic pulls with a single coherent contract. Preserve compatibility adapters only while migration is active, and document a removal condition.

```cpp
struct RenderFrame {
    uint64_t snapshot_sequence;
    uint64_t simulation_tick;
    double simulation_time;
    WorldBounds bounds;

    TerrainRenderData terrain;
    WaterRenderData water;
    BiomeRenderData biomes;
    PlantInstanceBuffer plants;
    CreatureInstanceBuffer creatures;
    RenderEventBuffer events;
    OverlayMetrics metrics;
};
```

Each section must carry:

- source snapshot sequence;
- ready/valid state;
- dimensions and count;
- version or revision;
- bounds;
- packed data ownership.

The frontend must render a clear state machine:

```text
Disconnected
Connecting
Runtime ready / waiting for snapshot
Frame received / building world
World visible
Frame degraded (section missing)
Runtime stopped or failed
```

The viewer must display diagnostics such as snapshot sequence, terrain readiness, water readiness, plant count, creature count, and bridge errors in a developer overlay.

## World renderer

### Terrain

Implement chunked terrain rather than one global startup mesh.

Each terrain chunk owns:

- height samples;
- generated normals/tangents;
- biome blend data;
- water mask;
- local bounds;
- revision number;
- LOD level;
- upload state.

Use a quadtree or fixed grid with at least three LOD levels. Rebuild only changed chunks. Generate normals from neighboring height samples, not `Vector3.UP` everywhere.

Use a terrain shader with:

- biome-weight blending;
- slope-aware rock/soil selection;
- height-aware color variation;
- macro and micro normal detail;
- roughness variation;
- wetness response near water;
- distance fade and LOD transitions.

Do not invent terrain features that are absent from the snapshot. Visual richness should come from material variation and real biome/resource maps.

### Biomes

Map simulation biome IDs and environmental fields to a restrained palette:

- wetlands: dark teal soil, reeds, reflective shallow water;
- grasslands: muted green grass, warm earth, medium density;
- scrub: dry yellow-green vegetation, exposed soil, dusty roughness;
- uplands: gray-brown rock, sparse plants, harder shadows;
- shoreline: pale sediment, shallow cyan water, wet dark edges.

Use blend zones so transitions are gradual and readable. The player should understand biome structure without turning the world into a color-coded debug map.

### Water

Implement water as a separate renderer with region/chunk meshes and depth-aware shading:

- depth-based color;
- shallow-water tint;
- animated low-frequency normal movement;
- reflection/specular response;
- shoreline foam or wetness band;
- underwater fog when the camera enters water;
- small event ripples generated from real interaction events.

Water must not cover the world because of a missing height/depth state. Its readiness and bounds must be explicit.

### Plants

Use a small procedural mesh library rendered through MultiMesh or GPU instancing:

- grass clumps;
- reeds;
- shrubs;
- broadleaf plants;
- aquatic plants;
- fungi;
- dead/stressed vegetation.

Visual traits come from the frame:

- species bucket chooses family and palette;
- radius and maturity choose scale;
- vigor chooses fullness and color;
- moisture and biome choose material;
- stress chooses posture and restrained emission;
- reproductive state can produce a small, meaningful marker.

No per-plant scene nodes.

### Creatures

Use procedural or prebuilt visual families rather than spheres:

- crawler;
- grazer;
- quadruped;
- swimmer;
- segmented organism;
- small flyer/glider if supported by actual locomotion.

Map simulation visual traits to:

- body proportions;
- scale;
- appendage profile;
- head/body ratio;
- color palette;
- silhouette;
- movement profile;
- maturity and health accents.

The first version may use instanced meshes with procedural deformation, orientation, squash, and motion arcs. It does not need a full bespoke skeletal rig per species. The renderer must show variation that follows actual evolved traits rather than hand-authoring species outcomes.

## Presentation and art direction

The style target is grounded scientific natural history with a distinctive twilight palette, not cinematic fantasy concept art.

Use:

- realistic but restrained earth and water materials;
- muted biome colors;
- warm/cool light contrast;
- soft atmospheric perspective;
- readable silhouettes;
- natural scale and density;
- limited selective emission for meaningful states;
- moderate bloom only for selected phenomena;
- high-quality shadows where they improve readability.

Avoid:

- dinosaurs or recognizable fantasy animals unless the simulation actually evolves them;
- giant mountains, alien moons, or authored spectacle;
- dense decorative vegetation unsupported by the snapshot;
- excessive neon or bloom;
- a single heroic creature in a poster composition;
- fake UI text generated by image models;
- rendering everything as a sphere, capsule, or glowing dot.

The reference image guides composition and polish only. It is not an instruction to copy its fantasy organisms or cinematic landscape.

## Snapshot interpolation

Maintain `previous_frame` and `current_frame` in the presentation runtime. Compute interpolation using presentation time and simulation timestamps. Interpolate:

- position;
- orientation;
- scale;
- visual animation phase;
- camera follow target.

When an entity appears or disappears, use a short presentation fade or spawn/death effect while preserving exact simulation state. Never feed interpolated state back into commands or simulation systems.

## Events and overlays

Add compact event records to the render frame:

```cpp
struct RenderEvent {
    EventType type;
    StableEntityId source;
    StableEntityId target;
    Vec3 position;
    float intensity;
    uint32_t species_bucket;
};
```

Supported events should include only events already produced by simulation systems:

- birth;
- death;
- feeding;
- attack;
- reproduction;
- migration or grouping;
- resource depletion;
- water/soil stress;
- species formation or extinction.

Godot can map them to short-lived effects: ripples, disturbed vegetation, subtle markers, trails, or selection highlights. Do not script ecological outcomes in the renderer.

## Camera and UI

Implement these camera modes:

- orbit overview;
- free camera;
- follow selected creature;
- follow species centroid;
- biome focus;
- low observation camera;
- topographic overview.

The product HUD should include:

- simulation time and speed;
- population and species count;
- births/deaths;
- biomass and water availability;
- current biome or selected region;
- pause, step, and speed controls;
- selected entity panel;
- optional biome legend.

The selected entity panel should use stable ID inspection and show:

- species;
- age and life stage;
- energy;
- diet;
- habitat/biome;
- reproduction state;
- recent events;
- nearby entities.

Keep diagnostic timing, bridge status, snapshot sequence, and GPU metrics in a toggleable developer overlay rather than the main player HUD.

## Performance architecture

Target NVIDIA desktop GPUs while retaining a sensible compatibility path.

Use:

- Vulkan renderer on supported Windows/NVIDIA product builds;
- compatibility renderer only for fallback/smoke testing;
- MultiMesh or custom GPU instance buffers;
- chunked terrain uploads;
- asynchronous resource preparation;
- preallocated packed buffers;
- stable capacity growth outside the render hot path;
- LOD by distance and screen size;
- frustum and coarse spatial culling;
- shader material reuse;
- texture atlases;
- GPU timing queries;
- render-thread and simulation-thread profiling.

Never optimize only the simulation tick. Record separately:

- simulation tick time;
- snapshot extraction time;
- bridge transfer time;
- frame interpolation time;
- terrain upload time;
- vegetation upload time;
- creature upload time;
- GPU frame time;
- CPU frame time;
- UI time;
- memory and allocation counts.

Initial viewer targets:

- 60 rendered FPS at 600 creatures;
- 30 FPS hard minimum at 1,000 creatures;
- no per-frame allocations proportional to entity count;
- no per-entity bridge calls;
- snapshot consume p95 below 2 ms for the standard product view;
- viewer quality changes do not alter simulation digests.

GPU access note: `nvidia-smi` was attempted on 2026-09-11, but NVML access was blocked by the current operating system/session. The visible renderer reported an NVIDIA GeForce RTX 3070 Laptop GPU through Mesa/D3D12 in the WSL graphical session. Verify the native Windows GPU and driver with `nvidia-smi` on the target machine before final Vulkan tuning.

## Build and packaging

- Keep `game/` on the graphics worktree branch.
- Keep simulation changes on `work/sim` unless a shared render contract requires coordinated changes.
- Build and package both debug and release GDExtension libraries with exact filenames required by `evolution_sim.gdextension`.
- Never copy a release binary under a debug filename as a final solution.
- Add a startup check that reports missing extension libraries and incompatible ABI versions.
- Use Windows Godot as the serious product lane; use Linux/WSL for smoke tests, telemetry, and development where appropriate.

## Validation gates

### Contract and startup

- Native extension loads in debug and release.
- Viewer starts with a complete runtime frame.
- Terrain and water show explicit readiness state.
- No empty blue viewport when the simulation is running.
- Static world remains visible after dynamic snapshots update.

### Determinism

- Rendering does not change serial simulation state.
- Same seed produces identical digests with viewer disabled/enabled.
- Snapshot extraction is read-only.
- Stable IDs remain consistent through spawn/death and selection.

### Visual behavior

- At least three biomes are visibly distinct using real biome data.
- Water depth and shoreline are visible.
- Plant families vary by real visual traits.
- Creature silhouettes and scale vary by real morphology traits.
- Interpolation removes visible tick stepping.
- Selection and inspection target stable IDs.
- Events correspond to actual simulation events.

### Performance

- Measure CPU and GPU frame time separately.
- Test 600 and 1,000 creature workloads.
- Test near, medium, and far camera distances.
- Test worst-case plant density.
- Test with overlays on and off.
- Report p50/p95/p99 frame time, snapshot consume time, GPU time, allocations, and memory.
- Verify no simulation digest changes across visual quality settings.

### Failure diagnostics

- Missing native extension produces a clear error.
- Missing frame section produces a clear overlay.
- Stale frame sequence is visible in diagnostics.
- Runtime stop/restart clears presentation state safely.
- Window close stops the product runtime without leaking threads or native resources.

## Implementation sequence

1. Add and validate the complete render-frame contract.
2. Add bridge readiness, section versions, diagnostics, and debug/release packaging checks.
3. Replace startup-only terrain/water access with frame-owned static data.
4. Implement chunked terrain and biome material blending.
5. Implement water regions, shoreline shading, and depth response.
6. Add previous/current frame interpolation.
7. Implement plant visual families and instanced LOD.
8. Implement creature visual families and morphology-driven presentation.
9. Add event buffer and presentation effects.
10. Rebuild camera, selection, inspection, and player HUD around stable IDs.
11. Add Vulkan/NVIDIA profiling and GPU timing.
12. Add quality tiers and validate that they do not change simulation state.
13. Run Windows viewer smoke tests and Linux/WSL fallback tests.
14. Capture before/after screenshots and performance evidence using the copied style reference as visual direction.
15. Remove temporary adapters only after all production callers consume the complete frame.

## Definition of done

The graphics rebuild is complete only when:

- the world reliably appears on startup;
- terrain, water, biomes, plants, and creatures are all driven by one coherent immutable frame;
- organisms have readable, varied visual families derived from simulation traits;
- the world is grounded and natural rather than cinematic fantasy;
- camera, selection, inspection, time controls, and HUD work;
- rendering is batched, interpolated, profiled, and GPU-conscious;
- debug/release extension packaging is correct;
- viewer quality settings preserve deterministic simulation digests;
- startup, failure, and stale-frame states are diagnosable;
- Windows/NVIDIA viewer smoke evidence and performance measurements are recorded;
- architecture and data-contract documentation are updated;
- no placeholder blue world, placeholder spheres, or silent missing-data path remains.
