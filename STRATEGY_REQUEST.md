# Strategy Request: What Should We Do Next?

## Context

We are working on an agent-based evolution simulator where creatures with neural networks (MLP + NEAT) compete for energy, reproduce, and evolve. The codebase is C++ with EnTT ECS, ~15 systems per tick. We've been through months of bug fixes and performance optimization.

**The codebase works now.** We have a validated operating point where honest brains sustain reproduction. But we are at a crossroads. We need an outside perspective on what to prioritize next.

---

## What We've Accomplished (Verified)

### 1. Core Ecology Works
- **Vision system**: Casts actual rays, detects plants/creatures/terrain, computes aggregates
- **Brain inference**: MLP (60% of genomes) and NEAT (40%) both execute forward passes
- **Motor system**: Brain outputs directly control movement when `motor_blend=1.0`
- **Feeding**: Energy transfer requires active `eat=true` decision in honest mode
- **Metabolism**: Starvation is the primary selection pressure
- **Reproduction**: Sexual + asexual, energy/cooldown/density gates, fitness-weighted mate selection
- **Lifecycle**: Aging, stage transitions, reproduction unlock (fixed the `isfinite(inf)` bug under `-ffast-math`)
- **Physics**: Creatures move, collide, respond to forces

### 2. Performance Is Good
- ~0.3 ms/tick for pilot scenario (32 creatures, 96 plants)
- ~1385 FPS peak, ~715 FPS sustained
- 26.6× speedup from baseline
- All 152 tests pass in ~5 seconds

### 3. Validated Operating Point
After fixing a catastrophic `entt::to_integral` cache index bug that was misdiagnosed as an ecology pathology, we mapped the real parameter space:

| Point (basal, start) | Mean FinPop | Mean Births | 10-seed repro rate | Assessment |
|---------------------:|------------:|------------:|:------------------:|------------|
| (2.0, 0.7) | **30.7** | **20.1** | **100%** | **Canonical training point** |
| (3.0, 0.7) | 19.1 | 11.8 | 100% | Good but weaker |
| (2.0, 0.5) | 15.8 | 7.1 | 100% | Mixed |
| (3.0, 0.5) | 9.4 | 3.2 | 80% | Stagnant edge |

- 3000 ticks (~50s sim time) validated across 10 seeds
- No timeouts, no explosions, no pathological slowdowns

---

## What We Just Discovered: Dead Code Inventory

We ran 5 parallel subagents to find dead code. Here's what they found:

### Orphaned Files (Not in Build System)
1. `tests/sim/test_plant_genetics.cpp` — 9 tests, never compiled (not in CMakeLists.txt)
2. `sim/src/genetics/plant_genetics.cpp` — Implements plant genetics, not in any library target
3. `tools/generational_experiment.cpp` — Source exists, no CMake target, stale binary in build/
4. `tools/eco_brain_experiment.cpp` — Same
5. `tools/csvexport/src/csvexport.cpp` — Separate nested CMake, root never includes it

### Unused Types (Zero References Anywhere)
6. `RunConfig` — `runtime_contracts.h:12`
7. `HealthReport` — `runtime_contracts.h:19`
8. `ForageRadiusConfig` — `components.h:548` (forage radius is just a `double` on `SimulationWorld`)
9. `TelemetryContext` — `telemetry_system.h:285` (old registry ctx pattern)
10. `SpeciesClusterContext` — `telemetry_system.h:289` (same)

### Unused Functions
11. `MakeVec3(float, float, float)` — `genome_storage.cpp:28`, anonymous namespace, `MakeVec3Ptr` is used instead

### Stub Implementations
12. `SimplePhysicsBackend::raycast()` — Always returns `std::nullopt` (void-casts all params)

### Dead Variables
13. `max_innov` — `genome_ops.cpp:565`, computed but never used
14. `initial_threshold`, `after_threshold` — `test_species_clustering.cpp:74,78`, captured but never asserted

### Unused Includes (51 total)
Standard library headers included but whose symbols are never used in the including file. Examples: `<unordered_map>` in `frame_ai_state.h` (uses `std::vector`), `<span>` in `derived_traits.cpp`, `<unordered_set>` in `genome_ops.cpp`, etc.

### Stale TODO Comments
15. `tests/sim/test_fixtures.h:126-127` — "Snapshot comparison utilities ... TODO: Implement after resolving macro compilation issue"
16. `tests/sim/test_fixtures.cpp:222-223` — Same

---

## The Telemetry/Observability Crisis

**This is our biggest operational problem.**

### What We Have
- **Telemetry system** (`telemetry_system.cpp`): Event-based CSV/JSON logging. **Disabled in benchmarks** (`enable_telemetry=false`). Only logs discrete events (birth, death, feed). No continuous state.
- **PopulationMonitor**: Aggregate counts only (creature count, herbivore count, plant count). No per-entity state, no energy distributions.
- **Scheduler slow-system warnings**: Only fires if >5ms. Caught the 3000ms vision slowdown but not the root cause.
- **Custom diagnostics** (`repro_diagnostic`, `frontier_validator`, `dense_search`): Hardcoded C++ binaries, one per question. We had to **write new code** to answer "how many adults are ready to reproduce?"

### What We Need
A lightweight per-run structured capture that we can leave on during **every** experiment:

1. **Per-tick aggregates** (cheap, always on):
   - Population, births, deaths, mean energy, plant count, soil nitrogen
   - Per-system timing (not just slow warnings — all systems)
   - Reproduction funnel counts

2. **Per-entity snapshots** at configurable cadence (e.g., every 100 ticks):
   - For each creature: position, energy, age, stage, repro timer, brain outputs
   - For each plant: position, energy, alive flag

3. **Anomaly flags**:
   - "Tick N took 100× longer than mean"
   - "Population dropped 50% in 10 ticks"
   - "0 births despite >10 adults"

4. **Queryable format**: JSONL or Parquet, not bespoke CSV

**The key insight**: Without this, we keep wasting hours chasing ghosts. The `to_integral` bug cost us days because we couldn't see "cache vector size grew to 2^20 elements at tick 1500." We need telemetry that would have surfaced that in 30 seconds.

---

## The Key Decisions We Face

### Decision 1: What to do with dead code?

**Option A: Aggressive cleanup** — Delete everything in the dead code inventory (orphaned files, unused types, dead variables, unused includes). Est. ~500–1000 lines removed + 51 includes.
- **Pros**: Cleaner codebase, faster compiles, less confusion for new developers
- **Cons**: Risk of deleting something that looks unused but is needed by a system we haven't traced. Some "unused" includes might be needed by transitive headers. `plant_genetics.cpp` might be intended for future plant evolution.

**Option B: Conservative cleanup** — Only delete the obviously safe things (orphaned files not in CMake, types with zero references, dead variables). Leave includes alone.
- **Pros**: Low risk, quick win
- **Cons**: Leaves 51 unused includes cluttering the codebase

**Option C: Audit first** — Before deleting, trace every item to confirm it's truly unused. Check if `plant_genetics.cpp` was intended for a planned feature.
- **Pros**: Zero risk of breaking something
- **Cons**: Time-consuming, may not be worth the effort for dead code

### Decision 2: What to do about telemetry?

**Option A: Build a real telemetry system** — Create a `TickTelemetry` struct, write JSONL every tick, include per-system timing and reproduction funnel. Add optional sparse per-entity snapshots.
- **Pros**: Solves the observability crisis permanently. Every experiment becomes a queryable dataset. Would catch bugs like `to_integral` in minutes.
- **Cons**: Non-trivial engineering. Needs careful design to avoid becoming a performance bottleneck. File I/O overhead. Disk space for long runs.

**Option B: Enhance existing diagnostics** — Keep writing one-off C++ binaries for each question. Add more columns to `repro_diagnostic`.
- **Pros**: Fast to implement per-question. No risk of telemetry overhead.
- **Cons**: We keep reinventing the wheel. Can't do post-hoc analysis on runs that weren't instrumented.

**Option C: Integrate with existing telemetry** — Enable the existing `telemetry_system.cpp` in benchmarks and extend it with continuous state.
- **Pros**: Builds on existing infrastructure
- **Cons**: The existing system is event-based (birth/death/feed), not state-based. Extending it to capture per-tick state might require a redesign anyway.

**Option D: Use Tracy for everything** — Enable Tracy profiling, capture all runs, post-process traces.
- **Pros**: Tracy already captures per-system timing with nanosecond precision
- **Cons**: Tracy is for profiling, not ecology analysis. Can't easily query "creature #5 energy at tick 1500." Binary trace format is hard to process programmatically. Requires manual capture.

### Decision 3: What's the next scientific milestone?

**Option A: Honest vs hardcoded comparison** — Run 20 seeds × 5000 ticks at the canonical point (`basal=2.0, start=0.7`), compare honest brains vs hardcoded foraging.
- **Pros**: Directly answers whether the neural networks are actually useful
- **Cons**: We already know honest brains reproduce. The real question is whether they *outcompete* hardcoded. This might require tuning the comparison to be fair.

**Option B: Long-run validation** — Run 10,000–50,000 ticks at the canonical point.
- **Pros**: Reveals whether the ecology stabilizes, cycles, or diverges over time
- **Cons**: Long. 50,000 ticks × 0.3ms = 15 seconds per seed, but that's still manageable. Main risk: unknown unknowns at long timescales.

**Option C: Scale-up** — Increase `initial_population` and `plant_count` (e.g., 64 creatures, 192 plants) while keeping density constant.
- **Pros**: Tests whether dynamics transfer beyond the pilot scale
- **Cons**: Might hit new bugs or performance issues. The vision cache bug only appeared with higher entity turnover.

**Option D: Honest brain evolution** — Run actual evolutionary training with honest brains, track fitness over generations.
- **Pros**: The ultimate goal of the project
- **Cons**: Needs a training loop, fitness evaluation, selection mechanism. We haven't built this yet.

**Option E: Parameter space mapping** — Dense grid search over `basal_rate_scale` (1.0–4.0) and `starting_energy_fraction` (0.4–1.0) with multi-seed validation.
- **Pros**: Complete phase diagram. Find the true optimal point.
- **Cons**: Computationally expensive. We might be over-optimizing the pilot scenario instead of scaling up.

### Decision 4: What's broken that we haven't noticed?

We're worried there are more "gimmicks" — systems that look functional but have no real effect.

Known concerns:
- **Soil system**: Starts at zero nitrogen everywhere. Plants get no growth for ~500 ticks. Is this intentional or a bug?
- **Memory component**: Wired into brain inputs, but no ablation study. Does it help or is it noise?
- **Carnivore predation**: Mechanically complete, but we haven't observed it affecting population dynamics.
- **Plant growth**: Functional but dormant early. Plants are maintained by seeding, not growth.
- **Adaptive control**: Computes biases but rarely triggers at pilot scale.
- **Plasticity adjustment**: Computed and applied, but no study of its effect.

**The fear**: We're tuning parameters for a system where half the knobs don't connect to anything meaningful.

---

## Our Current Hypotheses About the Simulation

1. **The core loop (vision → brain → motor → feeding → metabolism → reproduction) is real and load-bearing.** This is not a gimmick.

2. **The soil/plant growth loop is functional but handicapped.** Zero initial nitrogen means plants are static energy packets for the first several seconds. Soil only matters later. This might be intentional (progressive difficulty) or a bug.

3. **Several subsystems are mechanically complete but ecologically inert at pilot scale.** Adaptive control, carnivore predation, memory — they run but don't visibly affect outcomes. This doesn't mean they're useless; they might matter at larger scales or longer timescales.

4. **The biggest risk is not ecology tuning but undiscovered bugs.** The `to_integral` bug proved that a single line can silently break the entire simulation after 1500 ticks. Without good telemetry, we only find these bugs by accident.

---

## Constraints

1. **All 152 tests must keep passing.** Any change that breaks tests is unacceptable unless the test itself is wrong.
2. **Performance must not regress.** The telemetry system (if built) must not add >0.1 ms/tick overhead.
3. **No major refactors without validation.** We learned the hard way that "improvements" can introduce subtle bugs.
4. **The canonical operating point must remain stable.** Any change to core systems must be re-validated with `frontier_validator`.

---

## The Ask

Please recommend a **prioritized action plan** for the next phase. We need help with:

1. **Dead code**: Should we delete aggressively, conservatively, or audit first? Which items are truly safe to remove?

2. **Telemetry**: What's the minimum viable telemetry system that would catch bugs like `to_integral` and let us query per-tick state? Should we build it, enhance existing diagnostics, or use Tracy?

3. **Scientific priority**: What's the highest-value experiment to run next? Honest vs hardcoded? Long-run validation? Scale-up? Something else?

4. **Hidden gimmicks**: Are there other systems we should verify are actually load-bearing? What's the fastest way to check (e.g., ablation studies, code tracing)?

5. **Soil zero-initialization**: Is starting soil at zero nitrogen intentional? If not, what's the correct initialization?

Please be specific and ruthless. If you think we're over-engineering the pilot scenario instead of scaling up, say so. If you think the dead code cleanup is a waste of time compared to telemetry, say so. If you think we should delete `plant_genetics.cpp` and `test_plant_genetics.cpp` without mercy, say so.

We're ready to act on your recommendations.
