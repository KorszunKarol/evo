Based on the 2026-04-29 architecture prompt, the right answer is **yes: the product runtime must be redesigned now around an asynchronous deterministic simulation runner, immutable render snapshots, explicit command queues, and separate time policies for visual motion, ecology/life-history acceleration, and headless throughput**. The file’s evidence is strong enough: paused rendering reaches about 118–123 FPS, while enabling one synchronous simulation tick in the Godot frame path drops the viewer toward 50–55 FPS, with `brain_inference`, `vision`, `motor`, and `soil` slow logs; the same prompt also shows telemetry where `brain_inference`, `vision`, `feeding`, `physics`, `motor`, `soil_water`, telemetry, and `species_index` spikes dominate tick wall time.  

---

# 1. Blunt diagnosis

The current architecture is not product-grade for a high-FPS simulation game.

The simple renderer is not the primary blocker. WSL is not the primary blocker. Debug builds are making the problem worse, but they are not the root cause. The root cause is that the product viewer is letting expensive deterministic scientific simulation work run synchronously in Godot’s visual frame loop. The prompt states that `Main.gd` calls `sim_controller.advance_product(delta)` from `_process`, `SimController.gd` calls native `tick_steps` synchronously, and `EvolutionSimNode::build_snapshot` creates a new `WorldSnapshotResource` and copies C++ snapshot data into Godot arrays. That is the wrong shape for a serious 120 FPS product frontend. 

The current runtime has three coupled costs on the render path:

1. **Simulation ticking** blocks Godot’s `_process`.
2. **Snapshot extraction** can block the same frame.
3. **Snapshot conversion into Godot PackedArrays** allocates/copies in the product frame path.

That makes frame time equal to:

```text
Godot render + UI + input + native sim tick + snapshot build + Godot array copy + MultiMesh update
```

It needs to become:

```text
Godot render + UI + input + latest immutable snapshot consume + cheap MultiMesh update
```

Simulation should run on its own deterministic thread. Rendering should never wait for a tick. Snapshot production should happen after sim ticks on the sim side, then be published through a lock-light or lock-free ring buffer. Godot should consume the newest safe snapshot and interpolate.

The second diagnosis is that the hot systems are genuinely expensive and will become scaling blockers even after decoupling. The telemetry shows `brain_inference` averaging about 7.4 ms in one live run, `vision` about 5.2 ms, `feeding` about 4.4 ms, and large spikes in `species_index` and telemetry. The existing job system is present, but the prompt explicitly shows that it is not enough by itself. 

So the correct product strategy is:

```text
First: remove simulation/snapshot blocking from the render thread.
Second: make snapshots cheap and immutable.
Third: optimize hot systems with data-oriented working sets, temporal bucketing, deterministic parallelism, and amortized background-safe work.
Fourth: validate on Windows-native Release/RelWithDebInfo, not only WSL Debug.
```

Do **not** wait for more profiling before decoupling. The architecture is already proven wrong by the paused-vs-ticking FPS delta.

---

# 2. Target runtime architecture

## 2.1 New top-level ownership model

Introduce a Godot-independent product runtime in `sim_api`, then expose it through the GDExtension.

Recommended files:

```text
sim/include/evolution/sim_api/product_runtime.h
sim/include/evolution/sim_api/product_runtime_policy.h
sim/include/evolution/sim_api/simulation_runner.h
sim/include/evolution/sim_api/render_snapshot.h
sim/include/evolution/sim_api/snapshot_ring_buffer.h
sim/include/evolution/sim_api/command_queue.h
sim/include/evolution/sim_api/runtime_stats.h

sim/src/sim_api/product_runtime.cpp
sim/src/sim_api/simulation_runner.cpp
sim/src/sim_api/render_snapshot_builder.cpp
sim/src/sim_api/command_queue.cpp

game/native/evolution_sim/include/evolution_sim_node.h
game/native/evolution_sim/src/evolution_sim_node.cpp
game/native/evolution_sim/src/world_snapshot_resource.cpp

game/scripts/SimController.gd
game/scripts/Main.gd
```

The central idea:

```text
Godot main thread owns visuals and UI.
SimulationRunner thread owns EvolutionSim / SimulationApp / EnTT / Scheduler.
SnapshotRingBuffer bridges sim producer to render consumer.
CommandQueue bridges Godot producer to sim consumer.
```

## 2.2 Thread affinity table

| Object / system                                        |                                                  Owner thread | Rule                                                                                                |
| ------------------------------------------------------ | ------------------------------------------------------------: | --------------------------------------------------------------------------------------------------- |
| `Main.gd`, `SimController.gd`, camera, UI, MultiMeshes |                                             Godot main thread | Never ticks simulation directly. Never mutates ECS.                                                 |
| `EvolutionSimNode` Godot object                        |             Godot main thread, with thread-safe runtime calls | May submit commands and acquire snapshot views. Must not call sim internals while runner is active. |
| `ProductRuntime`                                       | Created from Godot main thread; internally thread-safe facade | Owns runner, command queue, snapshot ring, runtime policy.                                          |
| `SimulationRunner`                                     |                                          Dedicated sim thread | Sole owner of `EvolutionSim`, `SimulationApp`, `Scheduler`, EnTT registry, `FrameCommandBuffer`.    |
| `EvolutionSim` / `SimulationApp`                       |                               Sim thread only in product mode | No concurrent access.                                                                               |
| Existing `JobSystem`                                   |                  Worker pool used by sim thread during phases | May parallelize deterministic per-index work. No Godot calls. No nondeterministic reductions.       |
| `CommandQueue`                                         |                             Godot main producer, sim consumer | MPSC or mutex-backed vector swap. Stable sequence numbers.                                          |
| `SnapshotRingBuffer`                                   |                                  Sim producer, Godot consumer | Immutable published snapshots. Acquire/release semantics.                                           |
| Telemetry writer                                       |                                     Optional telemetry thread | Receives records asynchronously. Must not affect sim outcomes.                                      |
| Detailed inspection                                    |       Sim thread request/response, or snapshot-only fast path | No blocking registry read from Godot frame.                                                         |

## 2.3 Component diagram

```mermaid
flowchart LR
    subgraph GodotMain["Godot main thread"]
        MainGD["Main.gd\n_process: input/render only"]
        SimController["SimController.gd\nruntime controls"]
        Renderer["WorldRenderer / MultiMeshes\nterrain, water, plants, creatures"]
        UI["Inspector, overlays, god tools"]
        Node["EvolutionSimNode\nGDExtension facade"]
    end

    subgraph NativeRuntime["sim_api product runtime"]
        Runtime["ProductRuntime"]
        CmdQ["CommandQueue\nMPSC deterministic sequence"]
        SnapRing["SnapshotRingBuffer\ntriple/quad immutable snapshots"]
        Stats["RuntimeStats\nframe/sim/snapshot metrics"]
    end

    subgraph SimThread["Simulation thread"]
        Runner["SimulationRunner"]
        Sim["EvolutionSim"]
        App["SimulationApp"]
        Scheduler["Scheduler\n13 phases"]
        World["SimulationWorld\nservices"]
        ECS["EnTT registry"]
        Builder["RenderSnapshotBuilder"]
    end

    subgraph Workers["Deterministic sim workers"]
        JobSystem["JobSystem"]
    end

    MainGD --> SimController
    SimController --> Node
    Renderer --> Node
    UI --> Node

    Node --> Runtime
    Runtime --> CmdQ
    Runtime --> SnapRing
    Runtime --> Stats

    CmdQ --> Runner
    Runner --> Sim
    Sim --> App
    App --> Scheduler
    App --> World
    App --> ECS
    Scheduler --> JobSystem
    Runner --> Builder
    Builder --> SnapRing

    SnapRing --> Node
    Node --> Renderer
```

## 2.4 Class ownership

```text
ProductRuntime
  owns ProductRuntimePolicy
  owns CommandQueue
  owns SnapshotRingBuffer<RenderSnapshot>
  owns SimulationRunner
  owns RuntimeStats
  exposes thread-safe facade to GDExtension

SimulationRunner
  owns std::jthread sim_thread_
  owns std::unique_ptr<EvolutionSim> sim_
  borrows CommandQueue&
  borrows SnapshotRingBuffer&
  owns RenderSnapshotBuilder
  owns fixed-step accumulator / product time policy state
  owns pause/stop/rate atomics

RenderSnapshotBuilder
  sim-thread only
  reads EvolutionSim / SimulationApp after tick
  writes into an unpublished snapshot slot
  never exposes registry pointers

SnapshotRingBuffer
  owns N preallocated RenderSnapshot slots
  sim thread obtains write slot
  sim thread publishes with release barrier
  Godot thread acquires immutable read handle with acquire barrier

CommandQueue
  Godot thread pushes ProductCommand / SimCommand with monotonically increasing sequence
  sim thread drains at deterministic tick boundary
```

---

# 3. Explicit answers to the main questions

## Q1. Should simulation ticking be decoupled from Godot frame rendering?

**Yes. Immediately.**

The product path should never call `tick_steps` from `_process`. The new shape:

```text
Godot _process(delta):
  read input
  submit commands
  acquire latest snapshot pair
  compute interpolation alpha
  update render buffers
  update UI
  return

Simulation thread:
  while running:
    drain deterministic command batch
    run zero or more fixed simulation ticks according to runtime policy
    after selected ticks, build immutable RenderSnapshot
    publish snapshot
    sleep/yield only according to product policy
```

Godot can run at 120+ FPS. Simulation can run at 60 fixed ticks/s, 30 ticks/s, 120 ticks/s, catch-up, or max-throughput headless depending on policy. These are separate modes.

## Q2. What should the product time model be?

Use **three separate clocks**, not one crude `time_scale`.

### Clock A — visual/render clock

This is Godot frame time. It controls camera motion, UI animation, particle effects, shader animation, screen-space overlays, selection reticles, and visual interpolation.

It must never affect scientific state.

```cpp
struct RenderClock {
    double wall_time_s;
    double frame_dt_s;
};
```

### Clock B — simulation locomotion/physics clock

This is the fixed simulation tick used for creature movement, physics, collision, and motor integration.

Default:

```text
sim_fixed_dt = 1 / 60 seconds
locomotion_rate = 1.0
```

This preserves believable creature speed. A creature should not sprint across the world just because the product wants faster generations.

```cpp
struct SimulationClock {
    std::uint64_t tick;
    double sim_time_s;
    double fixed_dt_s;        // normally 1/60
    double locomotion_dt_s;   // fixed_dt_s * locomotion_rate
};
```

For product runtime, keep `locomotion_rate` near `1.0`. Do not use it as the main acceleration lever.

### Clock C — ecology/life-history clock

This is the acceleration lever for product pacing.

It affects:

```text
age progression
maturity
reproduction cooldowns
gestation / seed timers
plant growth
metabolic basal drain
water/hydration ecology
ecological memory decay
soil/water regeneration
```

It does **not** directly multiply translational velocity.

```cpp
struct BiologicalClock {
    double life_dt_s;       // fixed_dt_s * life_history_rate
    double ecology_dt_s;    // fixed_dt_s * ecology_rate
    double reproduction_dt_s;
    double plant_dt_s;
    double soil_dt_s;
};
```

Product defaults:

```text
locomotion_rate        = 1.0
life_history_rate      = 4.0 to 12.0
ecology_rate           = 2.0 to 8.0
plant_growth_rate      = 2.0 to 8.0
reproduction_rate      = 4.0 to 12.0
brain_rate             = cadence-based, not dt-scaled
vision_rate            = cadence-based, not dt-scaled
```

Headless/research mode:

```text
render_clock           = none
simulation loop        = max throughput
fixed_dt               = deterministic scenario value
rate multipliers       = explicit in scenario / experiment config
snapshots              = off or sampled every N ticks
telemetry              = lean/sampled/async
```

This gives product-scale evolution without tying generation speed to visible meters-per-second.

## Q3. What should the sim/render snapshot contract look like?

Use immutable C++ snapshots with previous/current state and stable IDs. Godot should consume a snapshot frame view, not pull registry data.

```text
RenderSnapshot
  header
  creatures SoA
  plants SoA
  terrain/water/soil overlay versions
  removed ids
  dirty ranges / dirty ids
  optional event stream for fades and UI
```

A render acquisition returns:

```cpp
struct SnapshotFrameView {
    std::shared_ptr<const RenderSnapshot> previous;
    std::shared_ptr<const RenderSnapshot> current;
    float interpolation_alpha;
    std::uint64_t render_sequence;
};
```

The renderer interpolates:

```text
visual_position = lerp(previous.position[id], current.position[id], alpha)
visual_heading  = normalized lerp/slerp previous/current heading
```

For new entities:

```text
previous = current
flag = Spawned
```

For removed entities:

```text
entity omitted from current
removed_ids contains stable id
Godot may fade corpse/poof viewer-only
```

Use triple buffering at minimum. I recommend **four slots** for the first robust implementation:

```text
slot 0: current published
slot 1: previous published / maybe read by Godot
slot 2: next write slot
slot 3: spare if Godot holds a read handle across a long frame
```

This avoids sim stalling if Godot holds a snapshot for one frame longer than expected.

## Q4. Which work belongs in C++ vs GDScript/Godot scene code?

### C++

Put all high-volume, deterministic, or data-heavy work in C++:

```text
simulation ticking
fixed-step scheduling
command validation/materialization
stable id mapping
snapshot building
snapshot diffing
snapshot interpolation packing if needed
hot-path creature/plant/soil/vision/brain systems
spatial indexes
selection hit testing against snapshot data for large worlds
telemetry enqueue
runtime performance counters
```

### GDScript / Godot

Put product presentation and ergonomics in Godot:

```text
camera feel
input mapping
UI panels
inspector layout
overlay toggles
god-tool UX
shader/material animation
sound triggers
visual-only particles/fades
MultiMeshInstance3D ownership
terrain/water scene composition
```

GDScript must not:

```text
call C++ once per entity per frame
create one Node per creature/plant at scale
call tick_steps from _process
read or mutate EnTT
perform expensive interpolation loops if C++ can pack arrays faster
```

## Q5. How should brain/vision/motor/soil hot systems be optimized?

Use a data-oriented model:

```text
ECS registry remains source of truth.
At phase boundaries, build compact SoA working sets.
Hot systems process compact arrays.
Outputs are written to per-index arrays.
Commit back to ECS in deterministic stable order.
```

Do not let every hot system repeatedly chase sparse components through EnTT views if the same hot entity set is needed by brain, vision, motor, feeding, and snapshot extraction.

Introduce:

```text
CreatureFrameTable
PlantFrameTable
BrainInputSoA
VisionWorkingSet
MotorOutputSoA
FeedingClaimBuffer
SnapshotVisualCache
```

Use temporal bucketing for expensive sensory and brain work:

```text
vision bucket = stable_id % vision_interval_ticks
brain bucket  = stable_id % brain_interval_ticks
```

The prompt already shows config fields for `vision_interval_ticks`, `brain_interval_ticks`, and `max_perception_age_s`, so this direction fits existing runtime policy. 

Use deterministic job parallelism only where each worker writes to disjoint output indices. Never use unordered floating-point reductions for sim-affecting results.

## Q6. Should we use temporal bucketing, LOD, async workers, job-system parallelism, SoA caches, or derived compact working sets?

Use all of them, but not everywhere.

| Technique                    | Use where                                                                                    | Determinism rule                                                   |
| ---------------------------- | -------------------------------------------------------------------------------------------- | ------------------------------------------------------------------ |
| Temporal bucketing           | vision, brain, species index, soil tiles, telemetry sampling                                 | bucket by stable ID or fixed tile index, never wall clock          |
| Visual LOD                   | Godot renderer, snapshot visual categories, overlay resolution                               | viewer-only LOD cannot alter sim                                   |
| Sim LOD / biological cadence | perception/brain cadence, plant/soil update cadence                                          | explicit scenario/runtime policy, deterministic                    |
| Async workers                | telemetry writing, snapshot-to-Godot packing, optional non-authoritative analysis            | cannot mutate ECS directly                                         |
| Job-system parallelism       | brain batch inference, vision candidate scans, motor integration, soil tile updates, physics | fixed chunking, per-index outputs, stable serial commit            |
| SoA caches                   | creature, plant, brain inputs, visual snapshot arrays                                        | rebuilt or incrementally maintained in deterministic order         |
| Derived compact working sets | all hot cross-system creature/plant loops                                                    | ECS remains authoritative; working set is a tick-local/cache layer |

## Q7. What budgets should be enforced?

See section 10 for a full matrix. Core targets:

```text
Godot main thread product frame:
  p95 <= 8.3 ms for simple/product_viewer target
  p99 <= 12 ms
  no normal runtime frame > 16.7 ms

Simulation product tick:
  p95 <= 6 ms for product_viewer
  p99 <= 12 ms
  no recurring tick backlog at 60 sim ticks/s

Snapshot publication:
  p95 <= 1 ms
  p99 <= 3 ms
  no Godot allocation storm per snapshot

Telemetry:
  sim-thread enqueue p95 <= 0.1 ms
  SQLite flush never on render thread
  product mode may drop low-priority telemetry rather than stalling frames
```

## Q8. What should be built first?

First pass: runtime decoupling and snapshot ring.

Second pass: data-oriented hot caches and temporal buckets.

Third pass: snapshot diff/MultiMesh buffer optimization and Windows-native performance gate.

Details are in section 8.

## Q9. What stale or poor architecture should be removed?

Remove or deprecate:

```text
Main.gd -> sim_controller.advance_product(delta) from _process
SimController.gd -> native tick_steps from frame loop
EvolutionSimNode::build_snapshot allocating/copying full WorldSnapshotResource per refresh
one crude product time_scale controlling both visible movement and evolution speed
synchronous SQLite telemetry flush in sim tick
full species clustering spikes on product tick path
per-frame full Godot PackedArray rebuilds for unchanged entities
any product path that exposes raw tick_steps as normal runtime control
any direct/implicit Godot access to registry internals
```

## Q10. What tests/profiling gates prove it works?

Add runtime contract tests for:

```text
render thread can acquire snapshots while sim thread ticks
commands are applied in deterministic sequence order
same seed + same command log = same snapshot hash
Godot product path does not call tick_steps in _process
snapshot slots are never mutated while held by renderer
pause/step/resume semantics are deterministic
telemetry cannot alter simulation result
```

Add perf gates:

```text
viewer paused
viewer async sim running
viewer async sim + snapshots + commands
headless release product_viewer
headless release high-density
snapshot extraction microbench
hot system p95/p99 telemetry query
```

---

# 4. Product time policy design

## 4.1 Runtime policies

Define explicit policies:

```cpp
enum class RuntimeMode {
    ProductRealtime,
    ProductEcologyAccelerated,
    ProductPaused,
    ProductStep,
    HeadlessDeterministic,
    HeadlessMaxThroughput
};

struct ProductTimePolicy {
    RuntimeMode mode{RuntimeMode::ProductRealtime};

    double fixed_dt_s{1.0 / 60.0};

    // Wall-clock pacing of sim ticks in interactive product mode.
    double target_sim_ticks_per_second{60.0};
    std::uint32_t max_catchup_ticks_per_loop{4};

    // Scientific clocks.
    double locomotion_rate{1.0};
    double physics_rate{1.0};
    double brain_rate{1.0};

    // Product acceleration clocks.
    double life_history_rate{6.0};
    double ecology_rate{4.0};
    double reproduction_rate{6.0};
    double plant_growth_rate{4.0};
    double soil_rate{2.0};
    double water_rate{2.0};

    // Snapshot cadence.
    std::uint32_t snapshot_every_n_ticks{1}; // 60 Hz if sim is 60 Hz
    std::uint32_t max_snapshot_hz{60};

    // Headless.
    bool sleep_to_realtime{true};
    bool publish_snapshots{true};
};
```

## 4.2 System clock mapping

Each system should stop receiving only a generic `fixed_dt` when it semantically needs a biological rate. Add a tick-local derived clock to `SimulationContext`.

```cpp
struct TickRates {
    double fixed_dt_s;
    double locomotion_dt_s;
    double physics_dt_s;
    double life_dt_s;
    double ecology_dt_s;
    double reproduction_dt_s;
    double plant_dt_s;
    double soil_dt_s;
    double water_dt_s;
};
```

Then:

```text
MotorSystem:              locomotion_dt_s
PhysicsSystem:            physics_dt_s
LifecycleUpdateSystem:    life_dt_s
MetabolismSystem:         life_dt_s for basal drain, locomotion_dt_s for movement cost
ReproductionSystem:       reproduction_dt_s
PlantGrowthSystem:        plant_dt_s
SoilSystem / water:       soil_dt_s / water_dt_s
EcologicalMemory:         ecology_dt_s
VisionSystem:             fixed cadence, not accelerated by life rate
BrainInferenceSystem:     fixed cadence, not accelerated by life rate
```

This is the key design choice: **accelerate generations, not creature foot speed**.

## 4.3 Headless mode

Headless must remain a peer, not a second-class path.

```text
HeadlessDeterministic:
  same SimulationApp
  same Scheduler
  same command log support
  no Godot
  optional snapshots every N ticks
  telemetry lean/sampled/full
  can run paced or max-throughput

HeadlessMaxThroughput:
  no sleep
  no render snapshots unless requested
  no viewer interpolation
  telemetry batched/async
```

The same command log should replay in product and headless if the same runtime policy and scenario are used.

---

# 5. Sim/render threading and buffering design

## 5.1 Frame timeline

Assume Godot renders at 120 FPS and simulation ticks at 60 Hz.

```text
Time →
Godot main thread:
R100  input -> submit cmd #41 -> acquire snapshots T200/T201 alpha .25 -> render
R101  input -> no cmd      -> acquire snapshots T200/T201 alpha .75 -> render
R102  input -> submit cmd #42 -> acquire snapshots T201/T202 alpha .20 -> render
R103  input -> no cmd      -> acquire snapshots T201/T202 alpha .70 -> render

Simulation thread:
      drain cmds <= T201 -> tick T201 -> build snapshot S201 -> publish
                                drain cmds <= T202 -> tick T202 -> build snapshot S202 -> publish
                                                            drain cmds <= T203 -> tick T203 -> publish

Command ordering:
cmd #41 submitted during R100
  receives sequence 41
  target_tick = next sim tick not yet started, e.g. T202
  applied at start of T202 before systems tick

cmd #42 submitted during R102
  sequence 42
  target_tick = T203
  applied at start of T203
```

Rendering never waits for T202 to complete. If T202 is late, Godot keeps rendering T200/T201 with alpha clamped or uses tiny viewer-only extrapolation.

## 5.2 Snapshot production

Snapshot production happens on the sim thread after a completed tick:

```text
Simulation tick completes
  -> all command buffers flushed
  -> authoritative ECS is stable
  -> RenderSnapshotBuilder extracts compact state
  -> SnapshotRingBuffer publishes immutable snapshot
```

Do not build snapshots from another thread by reading EnTT concurrently. `SimulationApp` and EnTT are not thread-safe. A future optimization can maintain render caches during sim phases, but the extraction still occurs at a safe tick boundary.

## 5.3 Snapshot ring behavior

Use RCU-style ownership.

```text
write slot:
  only sim thread can mutate
published slot:
  immutable
read handle:
  Godot holds shared/slot ref for one frame
overwrite rule:
  never overwrite a slot with read_count > 0
fallback:
  if all slots busy, skip snapshot publication rather than blocking render or mutating an in-use snapshot
```

Skipping one snapshot is acceptable. Blocking Godot is not.

---

# 6. Snapshot data contract

## 6.1 RenderSnapshot structure

```cpp
using StableId = std::uint64_t;

enum class SnapshotFlags : std::uint32_t {
    None = 0,
    FullRefresh = 1 << 0,
    TerrainChanged = 1 << 1,
    WaterOverlayChanged = 1 << 2,
    SoilOverlayChanged = 1 << 3,
};

enum class EntityVisualFlags : std::uint32_t {
    None = 0,
    Spawned = 1 << 0,
    Removed = 1 << 1,
    Dead = 1 << 2,
    Selected = 1 << 3,
    InWater = 1 << 4,
    Sleeping = 1 << 5,
};

struct SnapshotHeader {
    std::uint64_t snapshot_seq{};
    std::uint64_t tick{};
    double sim_time_s{};
    double fixed_dt_s{};
    std::uint32_t flags{};
    std::uint32_t creature_count{};
    std::uint32_t plant_count{};
    std::uint32_t terrain_version{};
    std::uint32_t water_version{};
    std::uint32_t soil_overlay_version{};
};
```

Use SoA, not arrays of structs, for hot rendering paths.

```cpp
struct CreatureVisualSoA {
    std::vector<StableId> stable_id;

    std::vector<float> prev_x, prev_y, prev_z;
    std::vector<float> curr_x, curr_y, curr_z;

    std::vector<float> vel_x, vel_y, vel_z;

    std::vector<float> prev_heading_x, prev_heading_z;
    std::vector<float> curr_heading_x, curr_heading_z;

    std::vector<float> radius;
    std::vector<float> height;
    std::vector<float> energy_frac;
    std::vector<float> health_frac;
    std::vector<float> age_frac;

    std::vector<std::uint32_t> species_id;
    std::vector<std::uint16_t> visual_archetype;
    std::vector<std::uint8_t> diet;
    std::vector<std::uint8_t> lod_hint;
    std::vector<std::uint32_t> flags;

    // Index into previous snapshot if available; UINT32_MAX for spawned/new.
    std::vector<std::uint32_t> previous_index;
};

struct PlantVisualSoA {
    std::vector<StableId> stable_id;

    std::vector<float> x, y, z;
    std::vector<float> scale;
    std::vector<float> energy_frac;
    std::vector<float> water_stress_frac;

    std::vector<std::uint16_t> species_id;
    std::vector<std::uint8_t> lod_hint;
    std::vector<std::uint32_t> flags;
};
```

Dirty tracking:

```cpp
struct DirtyRange {
    std::uint32_t begin;
    std::uint32_t end; // exclusive
};

struct SnapshotDiff {
    bool full_refresh{true};

    std::vector<DirtyRange> dirty_creature_ranges;
    std::vector<DirtyRange> dirty_plant_ranges;

    std::vector<StableId> spawned_creatures;
    std::vector<StableId> removed_creatures;
    std::vector<StableId> spawned_plants;
    std::vector<StableId> removed_plants;

    std::vector<DirtyRect> terrain_dirty_rects;
    std::vector<DirtyRect> water_dirty_rects;
    std::vector<DirtyRect> soil_dirty_rects;
};
```

Full first pass can set `full_refresh = true` every snapshot. The contract should still include diffs from day one so the renderer path does not need redesign later.

## 6.2 Stable ordering

Choose one deterministic ordering and stick to it.

Recommended:

```text
Snapshot arrays sorted by stable_id ascending.
```

Godot renderer maintains:

```text
stable_id -> MultiMesh instance index
stable_id -> previous visual state for fade/removal
```

When full refresh is acceptable, rebuild instance buffers in stable-id order. When incremental updates land, update dirty ranges and handle spawn/remove lists.

## 6.3 Interpolation contract

Return this to Godot:

```cpp
struct RenderFrameView {
    std::shared_ptr<const RenderSnapshot> previous;
    std::shared_ptr<const RenderSnapshot> current;
    float alpha;
    bool has_pair;
};
```

Rules:

```text
alpha in [0, 1] for interpolation
if no previous snapshot: alpha = 1, use current
if sim falls behind: alpha clamps to 1
optional tiny viewer-only extrapolation max 100 ms, never fed back to sim
```

Godot can ask C++ to pack interpolated transforms:

```cpp
PackedFloat32Array EvolutionSimNode::get_creature_multimesh_buffer();
PackedFloat32Array EvolutionSimNode::get_creature_color_buffer();
PackedFloat32Array EvolutionSimNode::get_plant_multimesh_buffer();
```

Better: C++ fills reusable Godot arrays or returns a `WorldSnapshotResource` that internally references a native immutable snapshot and only materializes arrays when needed.

---

# 7. Command pipeline

## 7.1 Requirements

Godot/product tools must not mutate EnTT. They submit commands.

Commands must be:

```text
typed
stable-id based
sequence-numbered
validated on sim thread
applied at deterministic tick boundary
replayable
logged if needed
```

## 7.2 Command structure

```cpp
enum class ProductCommandKind : std::uint16_t {
    SpawnPlant,
    KillEntity,
    AddEnergy,
    RemoveEnergy,
    TagEntity,
    SetRuntimePolicy,
    SetSelectedEntity,      // viewer/UI only unless intentionally sim-visible
    RequestInspection,
    Unsupported
};

struct ProductCommand {
    ProductCommandKind kind{ProductCommandKind::Unsupported};

    std::uint64_t sequence{};
    std::uint64_t target_tick{}; // 0 means assign next tick
    std::uint32_t source_player{0};

    StableId stable_id{};
    float x{}, y{}, z{};
    float amount{};
    std::uint32_t tag{};
    ProductTimePolicy policy{};

    // Viewer-only metadata; not used for sim determinism.
    double submitted_wall_time_s{};
};
```

## 7.3 Deterministic ordering

On submission:

```text
Godot thread atomically assigns sequence = next_sequence++
target_tick = 0
push to CommandQueue
```

On sim thread before tick N:

```text
drain all queued commands
assign target_tick = N if 0
sort by (target_tick, sequence)
for each command with target_tick <= N:
    validate stable id
    materialize to sim_api::SimCommand
    submit to EvolutionSim
run tick N
store command result
```

Important invariant:

```text
same seed + same scenario + same ordered command log + same runtime policy = same result
```

## 7.4 Command result queue

```cpp
enum class CommandStatus {
    Accepted,
    Applied,
    RejectedInvalidEntity,
    RejectedUnsupported,
    RejectedInvalidPayload
};

struct CommandResult {
    std::uint64_t sequence;
    std::uint64_t applied_tick;
    CommandStatus status;
};
```

Godot polls results asynchronously for UI feedback. It does not block a frame waiting for a command to apply.

---

# 8. Implementation plan

## Pass 1 — decouple runtime and snapshots

Goal: stop sim tick and snapshot build from blocking Godot frames.

Files to add:

```text
sim/include/evolution/sim_api/product_runtime.h
sim/include/evolution/sim_api/product_runtime_policy.h
sim/include/evolution/sim_api/simulation_runner.h
sim/include/evolution/sim_api/render_snapshot.h
sim/include/evolution/sim_api/snapshot_ring_buffer.h
sim/include/evolution/sim_api/command_queue.h
sim/include/evolution/sim_api/runtime_stats.h

sim/src/sim_api/product_runtime.cpp
sim/src/sim_api/simulation_runner.cpp
sim/src/sim_api/render_snapshot_builder.cpp
sim/src/sim_api/command_queue.cpp
```

Files to modify:

```text
CMakeLists.txt
sim/src/sim_api/evolution_sim.cpp
sim/include/evolution/sim_api/evolution_sim.h
game/native/evolution_sim/src/evolution_sim_node.cpp
game/native/evolution_sim/src/world_snapshot_resource.cpp
game/scripts/SimController.gd
game/scripts/Main.gd
tests/sim/test_sim_api.cpp
tests/sim/test_runtime_contracts.cpp
```

Public API:

```cpp
class ProductRuntime {
public:
    SimResult start(const SimConfig& config, ProductTimePolicy policy);
    void stop();

    void set_paused(bool paused);
    void step_one_tick();
    void set_time_policy(ProductTimePolicy policy);

    std::uint64_t submit_command(ProductCommand command);

    bool acquire_render_frame(RenderFrameView& out);
    RuntimeStats stats() const;
};
```

GDScript change:

```gdscript
# Before:
func _process(delta):
    sim_controller.advance_product(delta)
    refresh_snapshot_if_due()

# After:
func _process(delta):
    sim_controller.submit_pending_input_commands()
    sim_controller.update_render_from_latest_snapshot(delta)
```

Acceptance gate for pass 1:

```text
With sim running, Godot FPS should be close to paused FPS for the simple scene.
The sim may fall behind internally, but Godot frame time must not include tick wall time.
```

## Pass 2 — hot-path data-oriented optimization

Goal: reduce sim tick time and spikes.

Add:

```text
sim/include/evolution/sim/hot/creature_frame_table.h
sim/include/evolution/sim/hot/plant_frame_table.h
sim/include/evolution/sim/hot/brain_working_set.h
sim/include/evolution/sim/hot/feeding_claims.h

sim/src/hot/creature_frame_table.cpp
sim/src/hot/plant_frame_table.cpp
```

Modify:

```text
sim/src/derived_state_refresh_system.cpp
sim/src/brain_inference_system.cpp
sim/src/perception/vision_system.cpp
sim/src/motor_system.cpp
sim/src/environment/feeding_system.cpp
sim/src/environment/soil_system.cpp
sim/src/environment/soil_volume.cpp
sim/src/species_index_system.cpp
sim/src/telemetry/telemetry_system.cpp
```

Key changes:

```text
Build compact creature/plant working sets once per relevant phase.
Brain runs bucketed and batched.
Vision runs bucketed and spatial-index driven.
Motor runs every tick from compact arrays.
Feeding uses candidate shortlists and deterministic claim resolution.
Soil/water uses tile cadence and dirty active regions.
Species index becomes amortized/incremental.
Telemetry writes asynchronously.
```

Acceptance gate for pass 2:

```text
No single normal product tick should spike above 16.7 ms in Release product_viewer.
brain_inference p95 <= 1.5 ms
vision p95 <= 2.0 ms
feeding p95 <= 1.5 ms
motor p95 <= 1.0 ms
soil/water p95 <= 0.5 ms
species_index per-tick p99 <= 2.0 ms
telemetry sim-thread p99 <= 0.5 ms
```

## Pass 3 — render snapshot and Godot buffer optimization

Goal: leave headroom for richer visuals.

Modify:

```text
game/native/evolution_sim/src/world_snapshot_resource.cpp
game/native/evolution_sim/src/evolution_sim_node.cpp
game/scripts/Main.gd
game/scripts/SimController.gd
```

Add:

```text
game/scripts/WorldRenderer.gd
game/scripts/CreatureRenderer.gd
game/scripts/PlantRenderer.gd
```

Changes:

```text
Use persistent MultiMesh resources.
Use C++-packed transform/color/custom buffers.
Avoid one PackedArray allocation per snapshot if possible.
Apply dirty ranges for transforms.
Separate LOD MultiMeshes by visual archetype.
Do terrain/water overlays as versioned textures/dirty rects.
```

Acceptance gate:

```text
Snapshot consume + MultiMesh update p95 <= 1.5 ms for product_viewer.
No per-entity Godot calls in the normal path.
No recurring PackedArray allocation storm visible in profiler.
```

---

# 9. Code sketches

These are implementation sketches, not final drop-in code.

## 9.1 `RenderSnapshot`

```cpp
// sim/include/evolution/sim_api/render_snapshot.h
#pragma once

#include <cstdint>
#include <memory>
#include <vector>

namespace evolution::sim_api {

using StableId = std::uint64_t;

struct DirtyRange {
    std::uint32_t begin{};
    std::uint32_t end{};
};

struct SnapshotHeader {
    std::uint64_t snapshot_seq{};
    std::uint64_t tick{};
    double sim_time_s{};
    double fixed_dt_s{1.0 / 60.0};

    std::uint32_t flags{};
    std::uint32_t creature_count{};
    std::uint32_t plant_count{};

    std::uint32_t terrain_version{};
    std::uint32_t water_version{};
    std::uint32_t soil_overlay_version{};
};

struct CreatureVisualSoA {
    std::vector<StableId> stable_id;

    std::vector<float> prev_x, prev_y, prev_z;
    std::vector<float> curr_x, curr_y, curr_z;
    std::vector<float> vel_x, vel_y, vel_z;

    std::vector<float> prev_heading_x, prev_heading_z;
    std::vector<float> curr_heading_x, curr_heading_z;

    std::vector<float> radius;
    std::vector<float> height;
    std::vector<float> energy_frac;
    std::vector<float> health_frac;
    std::vector<float> age_frac;

    std::vector<std::uint32_t> species_id;
    std::vector<std::uint16_t> visual_archetype;
    std::vector<std::uint8_t> diet;
    std::vector<std::uint8_t> lod_hint;
    std::vector<std::uint32_t> flags;
    std::vector<std::uint32_t> previous_index;

    void clear_keep_capacity() {
        stable_id.clear();
        prev_x.clear(); prev_y.clear(); prev_z.clear();
        curr_x.clear(); curr_y.clear(); curr_z.clear();
        vel_x.clear(); vel_y.clear(); vel_z.clear();
        prev_heading_x.clear(); prev_heading_z.clear();
        curr_heading_x.clear(); curr_heading_z.clear();
        radius.clear(); height.clear();
        energy_frac.clear(); health_frac.clear(); age_frac.clear();
        species_id.clear(); visual_archetype.clear();
        diet.clear(); lod_hint.clear(); flags.clear(); previous_index.clear();
    }

    std::size_t size() const noexcept { return stable_id.size(); }
};

struct PlantVisualSoA {
    std::vector<StableId> stable_id;

    std::vector<float> x, y, z;
    std::vector<float> scale;
    std::vector<float> energy_frac;
    std::vector<float> water_stress_frac;

    std::vector<std::uint16_t> species_id;
    std::vector<std::uint8_t> lod_hint;
    std::vector<std::uint32_t> flags;

    void clear_keep_capacity() {
        stable_id.clear();
        x.clear(); y.clear(); z.clear();
        scale.clear();
        energy_frac.clear();
        water_stress_frac.clear();
        species_id.clear();
        lod_hint.clear();
        flags.clear();
    }

    std::size_t size() const noexcept { return stable_id.size(); }
};

struct SnapshotDiff {
    bool full_refresh{true};

    std::vector<DirtyRange> dirty_creature_ranges;
    std::vector<DirtyRange> dirty_plant_ranges;

    std::vector<StableId> spawned_creatures;
    std::vector<StableId> removed_creatures;
    std::vector<StableId> spawned_plants;
    std::vector<StableId> removed_plants;

    void clear_keep_capacity() {
        full_refresh = true;
        dirty_creature_ranges.clear();
        dirty_plant_ranges.clear();
        spawned_creatures.clear();
        removed_creatures.clear();
        spawned_plants.clear();
        removed_plants.clear();
    }
};

struct RenderSnapshot {
    SnapshotHeader header{};
    CreatureVisualSoA creatures{};
    PlantVisualSoA plants{};
    SnapshotDiff diff{};

    void clear_keep_capacity() {
        header = {};
        creatures.clear_keep_capacity();
        plants.clear_keep_capacity();
        diff.clear_keep_capacity();
    }
};

struct RenderFrameView {
    std::shared_ptr<const RenderSnapshot> previous;
    std::shared_ptr<const RenderSnapshot> current;
    float alpha{1.0f};
    bool has_pair{false};

    explicit operator bool() const noexcept {
        return static_cast<bool>(current);
    }
};

} // namespace evolution::sim_api
```

## 9.2 `SnapshotRingBuffer`

First implementation can use `std::shared_ptr` for correctness. Later, replace with intrusive slot ref-counting if needed.

```cpp
// sim/include/evolution/sim_api/snapshot_ring_buffer.h
#pragma once

#include "evolution/sim_api/render_snapshot.h"

#include <array>
#include <atomic>
#include <cstddef>
#include <memory>
#include <mutex>

namespace evolution::sim_api {

class SnapshotRingBuffer {
public:
    static constexpr std::size_t kSlotCount = 4;

    SnapshotRingBuffer() {
        for (auto& slot : slots_) {
            slot = std::make_shared<RenderSnapshot>();
        }
    }

    std::shared_ptr<RenderSnapshot> acquire_write_slot() {
        std::lock_guard lock(mutex_);

        // Prefer a slot not currently published as latest/previous and uniquely held.
        for (auto& slot : slots_) {
            if (slot.use_count() == 1) {
                slot->clear_keep_capacity();
                return slot;
            }
        }

        // If Godot is holding all slots, skip publication rather than blocking render.
        return {};
    }

    void publish(std::shared_ptr<RenderSnapshot> snapshot) {
        if (!snapshot) {
            return;
        }

        std::lock_guard lock(mutex_);
        previous_ = current_;
        current_ = std::move(snapshot);
        published_seq_.fetch_add(1, std::memory_order_release);
    }

    bool acquire_latest_pair(RenderFrameView& out, double render_time_s) const {
        std::lock_guard lock(mutex_);

        if (!current_) {
            return false;
        }

        out.previous = previous_;
        out.current = current_;
        out.has_pair = static_cast<bool>(previous_);

        if (!previous_) {
            out.alpha = 1.0f;
            return true;
        }

        const double prev_t = previous_->header.sim_time_s;
        const double curr_t = current_->header.sim_time_s;
        const double denom = curr_t - prev_t;

        if (denom <= 0.0) {
            out.alpha = 1.0f;
            return true;
        }

        // render_time_s should be mapped to the sim presentation timeline by ProductRuntime.
        double alpha = (render_time_s - prev_t) / denom;
        if (alpha < 0.0) alpha = 0.0;
        if (alpha > 1.0) alpha = 1.0;
        out.alpha = static_cast<float>(alpha);
        return true;
    }

    std::uint64_t published_sequence() const noexcept {
        return published_seq_.load(std::memory_order_acquire);
    }

private:
    mutable std::mutex mutex_;
    std::array<std::shared_ptr<RenderSnapshot>, kSlotCount> slots_{};

    std::shared_ptr<const RenderSnapshot> previous_;
    std::shared_ptr<const RenderSnapshot> current_;

    std::atomic<std::uint64_t> published_seq_{0};
};

} // namespace evolution::sim_api
```

This is not the final fastest ring, but it is safe, simple, and enough to remove frame blocking. Once stable, replace the mutex with slot states:

```text
Free -> Writing -> Published -> Reading -> Free
```

## 9.3 `CommandQueue`

```cpp
// sim/include/evolution/sim_api/command_queue.h
#pragma once

#include <atomic>
#include <cstdint>
#include <mutex>
#include <vector>

namespace evolution::sim_api {

using StableId = std::uint64_t;

enum class ProductCommandKind : std::uint16_t {
    SpawnPlant,
    KillEntity,
    AddEnergy,
    RemoveEnergy,
    TagEntity,
    SetRuntimePolicy,
    RequestInspection
};

struct ProductCommand {
    ProductCommandKind kind{};
    std::uint64_t sequence{};
    std::uint64_t target_tick{};

    StableId stable_id{};
    float x{}, y{}, z{};
    float amount{};
    std::uint32_t tag{};

    // Not used for scientific ordering.
    double submitted_wall_time_s{};
};

enum class CommandStatus : std::uint8_t {
    Accepted,
    Applied,
    RejectedInvalidEntity,
    RejectedUnsupported,
    RejectedInvalidPayload
};

struct CommandResult {
    std::uint64_t sequence{};
    std::uint64_t applied_tick{};
    CommandStatus status{CommandStatus::Accepted};
};

class CommandQueue {
public:
    std::uint64_t push(ProductCommand command) {
        command.sequence = next_sequence_.fetch_add(1, std::memory_order_relaxed);

        {
            std::lock_guard lock(mutex_);
            pending_.push_back(command);
        }

        return command.sequence;
    }

    void drain_into(std::vector<ProductCommand>& out) {
        std::lock_guard lock(mutex_);
        out.insert(out.end(), pending_.begin(), pending_.end());
        pending_.clear();
    }

private:
    std::atomic<std::uint64_t> next_sequence_{1};

    std::mutex mutex_;
    std::vector<ProductCommand> pending_;
};

} // namespace evolution::sim_api
```

## 9.4 `SimulationRunner`

```cpp
// sim/include/evolution/sim_api/simulation_runner.h
#pragma once

#include "evolution/sim_api/command_queue.h"
#include "evolution/sim_api/product_runtime_policy.h"
#include "evolution/sim_api/snapshot_ring_buffer.h"
#include "evolution/sim_api/evolution_sim.h"

#include <atomic>
#include <chrono>
#include <memory>
#include <thread>
#include <vector>

namespace evolution::sim_api {

class RenderSnapshotBuilder;

class SimulationRunner {
public:
    SimulationRunner(CommandQueue& commands, SnapshotRingBuffer& snapshots);
    ~SimulationRunner();

    SimResult start(const SimConfig& config, ProductTimePolicy policy);
    void stop();

    void set_paused(bool paused) noexcept;
    void request_step() noexcept;
    void set_policy(ProductTimePolicy policy);

    RuntimeStats stats() const;

private:
    void thread_main(SimConfig config);
    void run_one_tick();
    void drain_commands_for_tick(std::uint64_t tick);
    void maybe_publish_snapshot();

    CommandQueue& commands_;
    SnapshotRingBuffer& snapshots_;

    std::jthread thread_;
    std::unique_ptr<EvolutionSim> sim_;
    std::unique_ptr<RenderSnapshotBuilder> snapshot_builder_;

    mutable std::mutex policy_mutex_;
    ProductTimePolicy policy_{};

    std::atomic<bool> running_{false};
    std::atomic<bool> paused_{false};
    std::atomic<std::uint32_t> requested_steps_{0};

    std::vector<ProductCommand> command_staging_;

    std::uint64_t tick_{0};
};

} // namespace evolution::sim_api
```

```cpp
// sim/src/sim_api/simulation_runner.cpp
void SimulationRunner::thread_main(SimConfig config) {
    sim_ = std::make_unique<EvolutionSim>();
    sim_->reset(config);

    snapshot_builder_ = std::make_unique<RenderSnapshotBuilder>();

    auto next_tick_time = std::chrono::steady_clock::now();

    while (running_.load(std::memory_order_acquire)) {
        ProductTimePolicy policy;
        {
            std::lock_guard lock(policy_mutex_);
            policy = policy_;
        }

        const bool do_step =
            requested_steps_.load(std::memory_order_relaxed) > 0;

        if (paused_.load(std::memory_order_relaxed) && !do_step) {
            maybe_publish_snapshot();
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
            continue;
        }

        if (do_step) {
            requested_steps_.fetch_sub(1, std::memory_order_relaxed);
            run_one_tick();
            maybe_publish_snapshot();
            continue;
        }

        if (policy.mode == RuntimeMode::HeadlessMaxThroughput ||
            !policy.sleep_to_realtime) {
            run_one_tick();
            maybe_publish_snapshot();
            continue;
        }

        const auto now = std::chrono::steady_clock::now();
        if (now >= next_tick_time) {
            std::uint32_t ticks_run = 0;

            while (ticks_run < policy.max_catchup_ticks_per_loop &&
                   std::chrono::steady_clock::now() >= next_tick_time) {
                run_one_tick();
                maybe_publish_snapshot();

                next_tick_time += std::chrono::duration_cast<std::chrono::steady_clock::duration>(
                    std::chrono::duration<double>(1.0 / policy.target_sim_ticks_per_second));
                ++ticks_run;
            }
        } else {
            std::this_thread::sleep_until(next_tick_time);
        }
    }

    sim_.reset();
    snapshot_builder_.reset();
}

void SimulationRunner::run_one_tick() {
    const std::uint64_t next_tick = tick_ + 1;

    drain_commands_for_tick(next_tick);

    // EvolutionSim remains sim-thread only.
    sim_->tick_steps(1);

    tick_ = next_tick;
}

void SimulationRunner::drain_commands_for_tick(std::uint64_t tick) {
    command_staging_.clear();
    commands_.drain_into(command_staging_);

    for (auto& command : command_staging_) {
        if (command.target_tick == 0) {
            command.target_tick = tick;
        }
    }

    std::stable_sort(
        command_staging_.begin(),
        command_staging_.end(),
        [](const ProductCommand& a, const ProductCommand& b) {
            if (a.target_tick != b.target_tick) {
                return a.target_tick < b.target_tick;
            }
            return a.sequence < b.sequence;
        });

    for (const ProductCommand& command : command_staging_) {
        if (command.target_tick > tick) {
            // Keep future commands in a future-command queue in the real version.
            continue;
        }

        // Convert ProductCommand to existing sim_api::SimCommand.
        // Validate stable ids here. Submit before tick.
        sim_->submit_command(materialize_sim_command(command));
    }
}

void SimulationRunner::maybe_publish_snapshot() {
    ProductTimePolicy policy;
    {
        std::lock_guard lock(policy_mutex_);
        policy = policy_;
    }

    if (!policy.publish_snapshots) {
        return;
    }

    if (policy.snapshot_every_n_ticks > 1 &&
        (tick_ % policy.snapshot_every_n_ticks) != 0) {
        return;
    }

    auto slot = snapshots_.acquire_write_slot();
    if (!slot) {
        return; // skip, do not block
    }

    snapshot_builder_->build(*sim_, *slot);
    snapshots_.publish(std::move(slot));
}
```

## 9.5 `ProductRuntime`

```cpp
// sim/include/evolution/sim_api/product_runtime.h
#pragma once

#include "evolution/sim_api/command_queue.h"
#include "evolution/sim_api/render_snapshot.h"
#include "evolution/sim_api/simulation_runner.h"
#include "evolution/sim_api/snapshot_ring_buffer.h"

namespace evolution::sim_api {

class ProductRuntime {
public:
    ProductRuntime();
    ~ProductRuntime();

    SimResult start(const SimConfig& config, ProductTimePolicy policy) {
        return runner_.start(config, policy);
    }

    void stop() {
        runner_.stop();
    }

    void set_paused(bool paused) {
        runner_.set_paused(paused);
    }

    void step_one_tick() {
        runner_.request_step();
    }

    void set_time_policy(ProductTimePolicy policy) {
        runner_.set_policy(policy);
    }

    std::uint64_t submit_command(ProductCommand command) {
        return commands_.push(command);
    }

    bool acquire_render_frame(RenderFrameView& out, double presentation_time_s) {
        return snapshots_.acquire_latest_pair(out, presentation_time_s);
    }

    RuntimeStats stats() const {
        return runner_.stats();
    }

private:
    CommandQueue commands_;
    SnapshotRingBuffer snapshots_;
    SimulationRunner runner_;
};

} // namespace evolution::sim_api
```

## 9.6 Godot-facing methods

```cpp
// game/native/evolution_sim/src/evolution_sim_node.cpp

void EvolutionSimNode::start_product_runtime(Dictionary config_dict) {
    evolution::sim_api::SimConfig config = parse_config(config_dict);

    evolution::sim_api::ProductTimePolicy policy;
    policy.mode = RuntimeMode::ProductRealtime;
    policy.target_sim_ticks_per_second = 60.0;
    policy.snapshot_every_n_ticks = 1;
    policy.locomotion_rate = 1.0;
    policy.life_history_rate = 6.0;
    policy.ecology_rate = 4.0;

    runtime_ = std::make_unique<evolution::sim_api::ProductRuntime>();
    auto result = runtime_->start(config, policy);

    if (!result.ok()) {
        UtilityFunctions::push_error(String(result.message.c_str()));
    }
}

void EvolutionSimNode::stop_product_runtime() {
    if (runtime_) {
        runtime_->stop();
        runtime_.reset();
    }
}

void EvolutionSimNode::set_paused(bool paused) {
    if (runtime_) {
        runtime_->set_paused(paused);
    }
}

void EvolutionSimNode::step_one_tick() {
    if (runtime_) {
        runtime_->step_one_tick();
    }
}

uint64_t EvolutionSimNode::submit_spawn_plant(Vector3 position) {
    evolution::sim_api::ProductCommand command;
    command.kind = ProductCommandKind::SpawnPlant;
    command.x = position.x;
    command.y = position.y;
    command.z = position.z;
    return runtime_ ? runtime_->submit_command(command) : 0;
}

bool EvolutionSimNode::poll_render_snapshot(double presentation_time_s) {
    if (!runtime_) {
        current_frame_ = {};
        return false;
    }

    evolution::sim_api::RenderFrameView frame;
    if (!runtime_->acquire_render_frame(frame, presentation_time_s)) {
        current_frame_ = {};
        return false;
    }

    current_frame_ = std::move(frame);
    return true;
}

PackedFloat32Array EvolutionSimNode::build_creature_transform_buffer() const {
    PackedFloat32Array buffer;

    if (!current_frame_.current) {
        return buffer;
    }

    const auto& current = *current_frame_.current;
    const auto* previous = current_frame_.previous.get();
    const float alpha = current_frame_.alpha;

    const std::size_t count = current.creatures.size();

    // Godot MultiMesh 3D transform format can be packed as needed by the chosen API.
    // This sketch assumes 12 floats per Transform3D.
    buffer.resize(static_cast<int64_t>(count * 12));

    auto writer = buffer.ptrw();

    for (std::size_t i = 0; i < count; ++i) {
        const float cx = current.creatures.curr_x[i];
        const float cy = current.creatures.curr_y[i];
        const float cz = current.creatures.curr_z[i];

        float px = current.creatures.prev_x[i];
        float py = current.creatures.prev_y[i];
        float pz = current.creatures.prev_z[i];

        const float x = px + (cx - px) * alpha;
        const float y = py + (cy - py) * alpha;
        const float z = pz + (cz - pz) * alpha;

        // Fill basis + origin. Real code should build from heading/radius/archetype.
        const std::size_t base = i * 12;
        writer[base + 0] = 1.0f; writer[base + 1] = 0.0f; writer[base + 2] = 0.0f; writer[base + 3] = x;
        writer[base + 4] = 0.0f; writer[base + 5] = 1.0f; writer[base + 6] = 0.0f; writer[base + 7] = y;
        writer[base + 8] = 0.0f; writer[base + 9] = 0.0f; writer[base + 10] = 1.0f; writer[base + 11] = z;
    }

    return buffer;
}
```

## 9.7 GDScript shape

```gdscript
# game/scripts/SimController.gd

extends Node

@export var native: Node
var running := false

func _ready() -> void:
    var config := {
        "scenario_name": "product_viewer",
        "telemetry_profile": "off"
    }
    native.start_product_runtime(config)
    running = true

func _exit_tree() -> void:
    if running:
        native.stop_product_runtime()

func submit_pending_input_commands() -> void:
    if Input.is_action_just_pressed("god_spawn_plant"):
        var pos := _cursor_world_position()
        native.submit_spawn_plant(pos)

    if Input.is_action_just_pressed("pause"):
        native.set_paused(true)

    if Input.is_action_just_pressed("step"):
        native.step_one_tick()

func update_render_from_latest_snapshot(delta: float) -> void:
    var presentation_time := Time.get_ticks_usec() / 1000000.0

    if not native.poll_render_snapshot(presentation_time):
        return

    var creature_buffer: PackedFloat32Array = native.build_creature_transform_buffer()
    if creature_buffer.size() > 0:
        $"../World/CreatureMultiMesh".multimesh.buffer = creature_buffer

    var plant_buffer: PackedFloat32Array = native.build_plant_transform_buffer()
    if plant_buffer.size() > 0:
        $"../World/PlantMultiMesh".multimesh.buffer = plant_buffer
```

```gdscript
# game/scripts/Main.gd

func _process(delta: float) -> void:
    sim_controller.submit_pending_input_commands()
    sim_controller.update_render_from_latest_snapshot(delta)
    _update_camera(delta)
    _update_ui(delta)
    _log_viewer_perf_if_due(delta)
```

No `advance_product(delta)` call. No frame-loop `tick_steps`.

---

# 10. Hot-path optimization plan

## 10.1 Shared hot working sets

Add a compact creature table:

```cpp
struct CreatureFrameTable {
    std::vector<entt::entity> entity;
    std::vector<StableId> stable_id;

    std::vector<float> pos_x, pos_y, pos_z;
    std::vector<float> vel_x, vel_y, vel_z;
    std::vector<float> heading_x, heading_z;

    std::vector<float> energy;
    std::vector<float> max_energy;
    std::vector<float> age;
    std::vector<float> radius;
    std::vector<float> mass;
    std::vector<float> vision_range;
    std::vector<float> fov;

    std::vector<std::uint32_t> genome_id;
    std::vector<std::uint16_t> brain_type;
    std::vector<std::uint8_t> diet;
    std::vector<std::uint8_t> vision_bucket;
    std::vector<std::uint8_t> brain_bucket;
};
```

Build order:

```text
DerivedStateRefreshSystem:
  gather living creatures
  sort by stable_id or entity id
  fill CreatureFrameTable
  rebuild spatial indexes
```

For sim-affecting calculations:

```text
workers write outputs[index]
main sim thread commits outputs in table order
```

## 10.2 `brain_inference`

Problem: highest total wall time in the prompt’s telemetry.

Replace per-creature scattered inference with batched inference.

Plan:

```text
1. Build BrainInputSoA for due brain bucket.
2. Group due creatures by brain implementation and topology:
   - MLP same layer dimensions
   - NEAT compiled program hash
   - recurrent/non-recurrent mode
3. For MLP:
   - store weights contiguous per genome/phenotype
   - batch creatures with same topology
   - vectorize activation loops
   - avoid allocations
4. For NEAT:
   - compile genome to flat op program once at phenotype build
   - no virtual dispatch per node
   - stable op order
5. Write decisions to DecisionBuffer[index].
6. Motor and feeding consume last valid decision every tick.
```

Cadence:

```text
product_viewer:
  brain_interval_ticks = 2 or 3
  max_decision_age <= 0.25 s

headless science:
  default may stay 1 unless scenario opts into cadence
```

Determinism:

```text
grouping key sorted deterministically
no shared RNG
no unordered reductions
same inputs produce same outputs
```

## 10.3 `vision`

Problem: expensive and scales badly if every creature raycasts every tick.

Plan:

```text
1. Run only the due vision bucket each tick.
2. Use creature/plant spatial indexes to find candidate entities within max vision range.
3. Sort candidates by deterministic key: distance bucket, angle, stable_id.
4. Fill angular bins / ray results from candidate shortlists.
5. Terrain/water/soil samples use cached grid lookups.
6. Store PerceptionCache with tick stamp.
7. Brain accepts perception if age <= max_perception_age_s.
```

Avoid:

```text
all plants per creature
all creatures per creature
allocating vision buffers per creature per tick
branch-heavy ray object model
```

A later scientific version can choose between:

```text
ExactRayVision
AngularBinVision
HybridCandidateVision
```

But the product policy must be explicit. Do not silently change research behavior.

## 10.4 `motor`

Problem: not always the top system, but it appears in slow logs and runs every tick.

Plan:

```text
1. Keep motor every tick.
2. Read compact CreatureFrameTable + DecisionBuffer.
3. Precompute locomotion constants from phenotype:
   - max force
   - turn rate
   - drag
   - aquatic/terrain coefficients
   - inverse mass
4. Avoid trig in inner loop where possible.
5. Write MotorOutputSoA:
   - desired force
   - desired turn
   - animation gait phase for snapshot
6. Commit in stable order.
```

Determinism:

```text
each creature output is independent
parallelize only per-index writes
commit stable
```

## 10.5 `soil_water` / soil volume

Problem: prompt telemetry shows `soil_water` around 2 ms in one live run; separate docs suggest optimized soil can be much lower in some Release configs, but product must enforce the cheap path.

Plan:

```text
1. Product default uses surface/root-layer soil unless a scenario explicitly requires full 3D volume.
2. Update soil/water by deterministic tile buckets:
   tile_bucket = tile_index % soil_interval_ticks
3. Maintain active dirty tile list:
   - near plants
   - near water changes
   - near feeding/corpse nutrient events
4. Use double-buffered SoA grids:
   nutrients_current[]
   nutrients_next[]
   moisture_current[]
   moisture_next[]
5. Vectorize tile loops.
6. Generate visual overlay dirty rects directly from dirty tiles.
```

Determinism:

```text
tile order is fixed
buffer swap at phase boundary
no unordered accumulation
event contributions sorted by tile, then source stable id
```

## 10.6 `feeding`

Problem: high average and huge tick-0 spike in the prompt.

Plan:

```text
1. Build PlantFrameTable from spatial index.
2. For each herbivore, query nearby plants by grid cell.
3. Limit candidates deterministically:
   - max candidates per creature
   - sorted by distance, energy desc, stable_id
4. Compute desired consumption claims per creature.
5. Sort claims by target plant stable_id, then source creature stable_id.
6. Resolve plant energy reductions serially or by target partition with deterministic merge.
7. For predation, reuse physics/broad-phase overlaps or creature spatial index.
```

Avoid:

```text
creature x plant scanning
mutating plant energy inside parallel creature loop
unordered claim resolution
```

## 10.7 `species_index`

Problem: spikes of 67–78 ms are unacceptable for product.

Plan:

```text
1. Species index must become amortized.
2. Maintain genome hash -> species assignment cache.
3. Process at most a fixed budget per tick:
   - max genomes
   - max compatibility comparisons
   - max wall-independent work units
4. Publish a new species assignment generation only after a complete deterministic pass.
5. Product UI may display stale species labels with generation number.
6. If species labels affect reproduction, use the last completed generation only.
```

Better algorithm:

```text
new genome:
  compare to representative cache first
  if ambiguous, queue for full comparison
  union-find or cluster assignment updates in deterministic order
```

Absolutely do not run full O(N²) clustering synchronously on a product tick.

## 10.8 Telemetry spikes

Problem: telemetry shows large spikes, including tick-0 SQLite cost.

Plan:

```text
1. Move SQLite writes to a telemetry writer thread.
2. Sim thread only enqueues compact telemetry records.
3. Initialize schema before ticking.
4. Batch transactions.
5. Use WAL mode.
6. Product default telemetry off or lean.
7. Research can use full telemetry but still writer-threaded.
8. If product telemetry queue is full:
   - drop low-priority records
   - increment dropped counter
   - never stall render
9. If research telemetry queue is full:
   - either block after tick boundary or fail the run explicitly
   - do not silently alter sim
```

Telemetry must remain side-effect free with respect to simulation outcomes, matching the project’s stated non-negotiables. 

---

# 11. Benchmark matrix and budgets

## 11.1 Claims already proven by the prompt

Proven enough to act:

```text
Paused simple Godot scene can hit about 118–123 FPS.
Enabling synchronous sim ticking drops toward about 50–55 FPS.
Synchronous sim work on Godot frame loop is the dominant current architecture problem.
brain_inference, vision, feeding, motor, soil_water, telemetry, and species_index need attention.
The existing job system alone is not sufficient.
```

## 11.2 Claims not yet proven

Need Windows/Release measurement for:

```text
Windows-native Godot frame pacing.
Release GDExtension snapshot copy cost.
Release hot-system p95/p99 under product_viewer.
Whether the current soil optimization is active in product_viewer.
Actual rich-renderer GPU budget.
Cross-platform deterministic replay under MSVC vs Clang/GCC.
```

Important: the shown root CMake config uses aggressive Release flags including `-ffast-math` for non-MSVC builds. That is a risk for cross-platform scientific determinism. Keep fast math only in explicitly approved performance/product builds, or create a deterministic Release preset with strict floating-point settings for replay gates.

## 11.3 Product runtime budgets

For target Windows-native RelWithDebInfo on RTX 3070 Laptop-class hardware:

| Area                                |       Target |           Hard fail |
| ----------------------------------- | -----------: | ------------------: |
| Godot simple paused frame p95       |     ≤ 8.3 ms |             > 12 ms |
| Godot async sim running frame p95   |     ≤ 8.8 ms |             > 12 ms |
| Godot async sim running frame p99   |      ≤ 12 ms |           > 16.7 ms |
| Main-thread native snapshot acquire | ≤ 0.2 ms p95 |              > 1 ms |
| Snapshot consume + MultiMesh update | ≤ 1.5 ms p95 |              > 4 ms |
| Sim product tick p95                |       ≤ 6 ms |             > 12 ms |
| Sim product tick p99                |      ≤ 12 ms | > 16.7 ms recurring |
| Snapshot build p95                  |       ≤ 1 ms |              > 3 ms |
| Command submit                      |    ≤ 0.05 ms |            > 0.5 ms |
| Telemetry enqueue p95               |     ≤ 0.1 ms |            > 0.5 ms |

## 11.4 Hot-system Release budgets

For `product_viewer`, roughly 50–150 creatures and 500–2,000 plants:

| System                    |     Target p95 |    Hard fail p99 |
| ------------------------- | -------------: | ---------------: |
| `brain_inference`         |       ≤ 1.5 ms |           > 4 ms |
| `vision`                  |       ≤ 2.0 ms |           > 5 ms |
| `feeding`                 |       ≤ 1.5 ms |           > 4 ms |
| `motor`                   |       ≤ 1.0 ms |           > 3 ms |
| `physics`                 |       ≤ 2.0 ms |           > 5 ms |
| `soil_water`              |       ≤ 0.5 ms |           > 2 ms |
| `species_index` amortized | ≤ 0.25 ms/tick | > 2 ms recurring |
| telemetry sim side        |       ≤ 0.1 ms |         > 0.5 ms |

For high-density research scenarios, allow larger ticks, but require no pathological spikes:

```text
high-density headless Release p95 tick <= 10 ms
high-density headless Release p99 tick <= 20 ms
no system spike > 50 ms except explicitly marked one-time setup outside measured ticking
```

## 11.5 Benchmark commands

Linux Release build:

```bash
cmake --preset linux-release
cmake --build --preset linux-release -j 8
ctest --test-dir build/linux-release --output-on-failure
```

Windows MSVC RelWithDebInfo:

```powershell
cmake --preset windows-msvc-relwithdebinfo
cmake --build --preset windows-msvc-relwithdebinfo --config RelWithDebInfo
ctest --test-dir build/windows-msvc-relwithdebinfo -C RelWithDebInfo --output-on-failure
```

Windows clang-cl RelWithDebInfo:

```powershell
cmake --preset windows-clangcl-relwithdebinfo
cmake --build --preset windows-clangcl-relwithdebinfo
ctest --test-dir build/windows-clangcl-relwithdebinfo --output-on-failure
```

Headless product-viewer timing:

```bash
env \
  EVOL_LOG_LEVEL=error \
  SIM_PRESET=product_viewer \
  SIM_STEPS=3600 \
  SIM_TELEMETRY_PROFILE=lean \
  SIM_OUTPUT_DIR=/tmp/evolution_product_perf \
  SIM_RUN_ID=product_viewer_release \
  build/linux-release/bin/sim_app
```

High-density timing:

```bash
env \
  EVOL_LOG_LEVEL=error \
  SIM_PRESET=stability_high_density \
  SIM_STEPS=3600 \
  SIM_TELEMETRY_PROFILE=lean \
  SIM_OUTPUT_DIR=/tmp/evolution_high_density_perf \
  SIM_RUN_ID=high_density_release \
  build/linux-release/bin/sim_app
```

SQLite p95/p99 query:

```bash
sqlite3 -header -column /tmp/evolution_product_perf/product_viewer_release/telemetry.sqlite "
with ordered as (
  select system_name, duration_ms,
         row_number() over (partition by system_name order by duration_ms) rn,
         count(*) over (partition by system_name) cnt
  from system_timings
),
agg as (
  select system_name,
         count(*) samples,
         avg(duration_ms) avg_ms,
         max(duration_ms) max_ms,
         sum(duration_ms) total_ms
  from system_timings
  group by system_name
),
p95 as (
  select system_name, duration_ms p95_ms
  from ordered
  where rn = cast(cnt * 0.95 as int)
),
p99 as (
  select system_name, duration_ms p99_ms
  from ordered
  where rn = cast(cnt * 0.99 as int)
)
select agg.system_name, samples,
       round(avg_ms,4) avg_ms,
       round(p95_ms,4) p95_ms,
       round(p99_ms,4) p99_ms,
       round(max_ms,4) max_ms,
       round(total_ms,2) total_ms
from agg
left join p95 using(system_name)
left join p99 using(system_name)
order by total_ms desc;
"
```

WSL Godot smoke:

```bash
EVOL_VIEWER_PERF_SECONDS=60 \
EVOL_VIEWER_PERF_LOG_INTERVAL=1 \
tools/measure_godot_wsl_perf.sh
```

Windows Godot product gate should mirror the WSL tool but run native Godot and native GDExtension.

---

# 12. Tests and validation gates

Add or extend:

```text
tests/sim/test_product_runtime.cpp
tests/sim/test_snapshot_ring_buffer.cpp
tests/sim/test_command_queue.cpp
tests/sim/test_sim_api.cpp
tests/sim/test_runtime_contracts.cpp
tests/sim/test_job_system.cpp
tests/sim/test_performance_cadence.cpp
```

## 12.1 Runtime tests

```text
ProductRuntime.StartStopDoesNotLeakThread
ProductRuntime.PausePublishesStableSnapshot
ProductRuntime.StepWhilePausedAdvancesOneTick
ProductRuntime.RenderAcquireDoesNotTickSimulation
ProductRuntime.SameCommandLogSameSnapshotHash
ProductRuntime.SnapshotImmutableWhileHeld
ProductRuntime.SkipsSnapshotInsteadOfBlockingWhenSlotsHeld
ProductRuntime.CommandSequenceDeterministic
ProductRuntime.ResetStopsAndJoinsRunner
```

## 12.2 Snapshot tests

```text
RenderSnapshot.ContainsStableIds
RenderSnapshot.SortedByStableId
RenderSnapshot.SpawnedEntityHasPrevEqualsCurrent
RenderSnapshot.RemovedIdsPublished
RenderSnapshot.InterpolationAlphaClamped
RenderSnapshot.NoRegistryPointers
RenderSnapshot.NoGodotTypesInSimApi
```

## 12.3 Hot-system tests

```text
BrainInference.BucketedMatchesEveryTickWithinPolicy
Vision.BucketAssignmentStableByStableId
Motor.ParallelOutputEqualsSerial
Feeding.ClaimResolutionDeterministic
Soil.TileBucketingDeterministic
SpeciesIndex.AmortizedNoLargeSpike
Telemetry.AsyncWriterDoesNotChangeSnapshotHash
```

## 12.4 Determinism gates

Run same seed twice:

```text
same scenario
same runtime policy
same command log
same compiler/config where bitwise determinism is expected
compare:
  final population
  stable entity IDs
  snapshot hash every N ticks
  telemetry summary hash excluding wall-time fields
```

Cross-platform determinism should be a separate gate because compiler FP behavior matters.

---

# 13. Thread-safety contract for GDExtension API

## Main-thread only

```text
Godot object construction/destruction
Godot PackedArray creation
MultiMesh buffer assignment
UI updates
camera/input handling
start_product_runtime
stop_product_runtime
```

`start_product_runtime` and `stop_product_runtime` are main-thread only because they interact with Godot object lifetime and should be simple to reason about.

## Thread-safe facade methods

```text
submit_command
set_paused
step_one_tick
set_time_policy
poll_runtime_stats
poll_command_results
```

These must only touch atomics or thread-safe queues.

## Snapshot acquisition

`poll_render_snapshot` is main-thread callable and must not block on the sim thread. It can take a small mutex in pass 1, but the design target is RCU/atomic snapshot handles.

## Sim-thread only

```text
EvolutionSim::tick_steps
SimulationApp::tick
Scheduler::tick_systems
FrameCommandBuffer apply/flush
RenderSnapshotBuilder reading ECS
detailed registry inspection
scenario reset/materialization
```

Godot should never call these directly in product mode.

## Inspection

Use two paths:

```text
Fast inspection:
  read from latest RenderSnapshot
  enough for hover labels, species, energy, health, age, position

Deep inspection:
  Godot submits RequestInspection(stable_id)
  sim thread handles at tick boundary or safe point
  returns EntityInspection payload asynchronously
```

Never block the render frame waiting for a registry inspection.

---

# 14. What to deprecate/remove soon

Deprecate immediately:

```text
SimController.gd.advance_product(delta) as product path
Main.gd calling advance_product from _process
EvolutionSimNode::tick_steps exposed as normal product frame control
EvolutionSimNode::build_snapshot as synchronous full-copy frame function
WorldSnapshotResource full PackedArray rebuild every refresh
single time_scale controlling tick rate, movement, ecology, and evolution pacing
```

Refactor soon:

```text
TelemetrySystem synchronous SQLite writes
SpeciesIndexSystem full synchronous clustering cadence
BrainInferenceSystem scattered per-entity inference path
VisionSystem all-entity/all-ray every-tick path
FeedingSystem candidate scans without deterministic claim buffers
Soil full-grid every-tick updates in product configs
any job-system use that creates overhead for tiny counts
any product scenario inheriting rescue/population churn from research presets
```

Do not reintroduce the old OpenGL client as a compatibility path. The project direction is Godot product frontend plus deterministic C++ core. 

---

# 15. Risks and what not to do

## Risks

1. **Snapshot copy cost can move the bottleneck from sim tick to snapshot publication.**
   Mitigation: immutable SoA snapshots, preallocated buffers, publish at 30/60 Hz, diff support, C++ packed transform buffers.

2. **Threading can break determinism if jobs mutate ECS directly.**
   Mitigation: workers write per-index outputs; stable serial commit.

3. **Species labels may become stale with amortized indexing.**
   Mitigation: version species assignments; UI displays generation; sim-affecting species logic uses last completed deterministic generation.

4. **Product ecology acceleration can distort science.**
   Mitigation: policies are explicit. Research presets use research rates. Product presets can accelerate life/ecology while documenting that policy.

5. **Cross-platform deterministic replay can be undermined by floating-point flags.**
   Mitigation: add deterministic build profile; avoid `-ffast-math` for strict replay gates.

6. **Godot API thread misuse can crash or corrupt state.**
   Mitigation: all Godot objects and PackedArrays on main thread; sim thread uses only sim_api/core data.

## Do not do these

```text
Do not keep ticking simulation from _process.
Do not solve this by lowering graphics quality.
Do not solve product pacing with one global time_scale.
Do not make creatures visually sprint to accelerate evolution.
Do not let camera distance or visual LOD alter scientific sim behavior.
Do not let telemetry writes stall render or sim product ticks.
Do not parallelize by letting workers mutate EnTT arbitrarily.
Do not use unordered floating-point reductions for sim-affecting values.
Do not create one Godot Node per creature or plant at scale.
Do not call native C++ once per entity per frame from GDScript.
Do not block Godot while waiting for a newer snapshot.
Do not hide spikes by logging less; fix or amortize the work.
```

---

# 16. Final target state

The target product runtime should feel like this:

```text
Godot:
  always smooth
  always interactive
  renders latest immutable state
  can interpolate at 120+ FPS
  submits commands but never mutates sim

Simulation:
  deterministic
  fixed-step
  single authoritative owner thread
  hot systems optimized through compact data
  parallel only with deterministic write/commit rules
  publishes snapshots without blocking rendering

Headless:
  same core
  no Godot
  max-throughput capable
  telemetry-backed
  replayable
```

The immediate implementation priority is not a prettier renderer and not another local brain tweak. The first serious product move is to put a hard asynchronous boundary between the Godot product shell and the deterministic simulation core. After that, the measured hot systems should be converted to compact working sets, deterministic temporal buckets, amortized expensive maintenance, and async telemetry. That is the architecture that gives both a polished simulation game and a serious scientific simulator.
