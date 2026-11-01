# AGENTS.md

## Project Context

This project is an ambitious real-time evolution sandbox: a Windows-first interactive product with a deterministic simulation core, rich visualization, and optional headless/batch modes for testing, tuning, telemetry, and long-run experiments.

The goal is not to build a small tech demo or a conventional game. The goal is to create a deep open-ended evolution simulation where complex behavior, ecology, morphology, strategy, and species dynamics emerge from simulation rules rather than being hand-authored.

Treat this project as something significant and long-lived. Design and implement as if it may grow into a large, serious, releasable sandbox product.

## Core Philosophy

Prefer emergent systems over scripted features.

Do not fake intelligence, ecology, species diversity, or interesting behavior with hard-coded outcomes unless explicitly asked. The ideal feature is a rule, mechanism, environment pressure, sensor, actuator, cost, constraint, or feedback loop that lets evolution discover behavior on its own.

When adding systems, ask:

- Does this increase the possibility space for evolution?
- Does this preserve deterministic reproducibility where required?
- Does this create measurable ecological or behavioral consequences?
- Does this avoid hand-authoring outcomes that should emerge naturally?

The simulation should eventually feel alive because the underlying systems interact deeply, not because the code directly scripts spectacle.

## Product Direction

The project should be treated as an interactive evolution sandbox product, not merely a headless simulator with a debug renderer.

The deterministic simulation core remains essential, but rendering, interaction, inspection, overlays, camera tools, god tools, and user experience are first-class product concerns.

Headless mode is still important for:

- automated testing
- long-run simulation validation
- telemetry analysis
- performance sweeps
- deterministic replay checks
- regression detection

But headless mode is a tool, not the full identity of the project.

## Game Development Mode

When working in `game/`, Godot, rendering, camera controls, UI, product pacing, creature presentation, environment visuals, overlays, inspection tools, or any user-facing viewer/runtime path, switch into game-development mode.

This means treating the work as real product/game development, not as a crude visualization layer over a simulator. The target is a polished simulation game where the player can read the world, understand what is happening, interact with it, and feel that the ecosystem is alive.

In game-development mode:

- prioritize visual clarity, frame pacing, camera feel, interaction ergonomics, readable motion, and product polish
- preserve the explicit simulation boundary: Godot renders snapshots and submits commands; it must not reach into EnTT or mutate simulation internals directly
- design creature motion for believable on-screen behavior, not just maximum scientific tick throughput
- separate player-facing time/pacing from headless experiment speed when needed; do not solve gameplay pacing by blindly running more sim ticks per rendered frame
- treat UI, overlays, inspection panels, selection, camera tools, and god tools as core game systems
- use batching, instancing, LOD, snapshot interpolation, and asynchronous boundaries so visual richness does not destroy frame time
- measure viewer performance with real frame-time/FPS checks, and distinguish GPU/render costs from simulation tick costs
- prefer Windows-native Godot as the serious product rendering lane, while keeping WSL useful for agent development, Linux tests, telemetry, and smoke checks

The product should eventually look and feel like a serious simulation game while still being scientifically interesting underneath. Do not let renderer work regress into placeholder spheres, debug-only overlays, or unpolished engineering visuals unless the task is explicitly a temporary diagnostic.

## Autonomy Expectations

Work as autonomously as possible.

Do not stop for minor clarifications when a reasonable, safe, reversible choice can be made. Prefer making progress with clear assumptions, tests, and notes. Ask the user only when the decision materially changes product direction, architecture, data loss risk, or long-term maintainability.

When implementing, the agent should:

- inspect the existing code before changing architecture
- make focused, reviewable changes
- preserve working defaults
- keep deterministic behavior unless explicitly changing it
- add or update tests for new contracts
- run relevant builds/tests when possible
- verify simulation health through telemetry or scenario checks when behavior changes
- report what changed, what was verified, and what remains risky

## Documentation

The code is the documentation. Keep prose docs to a minimum: they drift and are costly to maintain.

`documentation/` holds only material that cannot live in code:

- `simulation/` — body-plan design and experiment results (with their data)
- `graphics/` — visual design notes and data read by Godot probes
- `data-contracts/state_verification.md` — checkpoint/digest verification rules

Do not add architecture overviews, module summaries, API references, or validation reports. Put a short
comment next to the code instead, or record results in the commit message. Do not invent architecture
blindly: read the existing code shape first.

## Telemetry-Backed Verification

Behavioral simulation changes should not be judged only by whether unit tests pass.

Use the telemetry system, scenario tests, health checks, and relevant metrics to verify that the simulation remains healthy.

When applicable, check:

- population stability
- extinction events
- biodiversity/species formation
- biomass trends
- soil/resource balance
- feeding rates
- reproduction rates
- predator/prey dynamics
- energy distributions
- long-run survival
- p50/p95/p99 tick timings
- frame-time stability for viewer work
- telemetry queue/backlog health
- deterministic same-seed behavior

Prefer measurable evidence over subjective confidence.

If a change affects simulation behavior, compare before/after telemetry when feasible. If telemetry is insufficient, add better instrumentation rather than guessing.

## Performance Philosophy

Performance is a core project requirement, not an afterthought. Treat this as a performance-first architecture project.

The project should support large populations, rich environments, complex brains, and eventually a high-quality interactive viewer. Prefer designs that are fast by construction: compact data, predictable iteration, batch processing, spatial acceleration, data-parallel phases, and minimal synchronization.

When choosing between a cleaner abstraction and a materially faster runtime shape, prefer the faster shape unless it would break deterministic correctness, make the system impossible to test, or create severe product risk. Clean code matters, but it is subordinate to measured simulation throughput, frame-time stability, memory locality, and scalability.

Do not build architecture that is elegant but slow. Avoid designs that scatter hot data, allocate in inner loops, hide costs behind virtual dispatch, require broad cache-unfriendly traversals, serialize naturally parallel work, or make it hard to reason about p50/p95/p99 tick time.

Do not be afraid of advanced C++ techniques when they provide measurable benefit, including:

- cache-aware data layout
- structure-of-arrays where appropriate
- memory pooling and arena allocation
- stable handles and compact arrays
- deterministic job systems
- data-parallel processing
- SIMD-friendly loops
- avoiding unnecessary allocations
- avoiding virtual dispatch in hot paths where justified
- spatial indexing and broad-phase acceleration
- batching and instancing
- asynchronous telemetry and rendering boundaries
- fixed-order deterministic reductions

However, optimize with evidence. Measure first when possible, then optimize the bottleneck. Avoid cleverness that is not justified by profiling or clear algorithmic benefit.

Performance work should preserve deterministic simulation behavior unless the mode is explicitly viewer-only or non-deterministic.

New systems should be designed with performance in mind from the first draft. Before adding a major simulation feature, decide how it will scale with entity count, where its hot data lives, how it can be batched or parallelized, what telemetry will expose its cost, and what fallback or level-of-detail strategy exists for viewer mode.

## Code Quality Bar

Code quality should serve performance, determinism, and extensibility.

This project should be treated as a serious long-term codebase, but "clean" is not a goal by itself if it makes the simulation slower. Avoid throwaway architecture, hidden global state, fragile hacks, and untested behavior changes because they make fast systems harder to trust and optimize, not because neatness is more important than throughput.

Prefer:

- clear ownership
- explicit contracts
- deterministic ordering
- hot-path-friendly systems
- strong invariants
- good names
- coupling choices that preserve locality and reduce synchronization
- robust tests
- measurable acceptance criteria
- readable high-performance C++
- telemetry-visible costs
- cache-friendly data access
- batch-oriented APIs

Use modern C++ appropriately. Advanced techniques are welcome when they make the code faster, safer, or clearer, but avoid obscurity for its own sake.

Every major system should be built as if future agents and humans will need to extend it.

Readable slow code is not enough. If a clean abstraction adds avoidable allocations, cache misses, virtual calls, lock contention, or cross-module chatter in a hot path, replace it with a faster design and document the invariant that makes it safe.

## Determinism and Scientific Integrity

The simulation core should remain deterministic by default.

Important rules:

- fixed simulation tick
- deterministic RNG seeded from stable inputs
- no wall-clock-dependent scientific behavior
- deterministic command application
- deterministic reductions where results affect simulation
- no shared mutable RNG across threads
- no unordered floating-point merges in deterministic mode
- no renderer or telemetry side effects that affect simulation outcomes

Viewer-only adaptive quality is acceptable, but it must not silently change scientific simulation results unless explicitly operating in an adaptive viewer mode.

## Architecture Preferences

Prefer architectures that support:

- deterministic simulation core
- interactive product runtime
- optional headless runner
- rich renderer/game frontend
- telemetry and replay
- scalable performance as a primary design constraint
- data-oriented module boundaries
- explicit hot/cold data separation
- deterministic parallel execution
- future Windows packaging
- eventual Steam-quality product polish

Keep simulation logic separate from rendering implementation details, but do not treat rendering as unimportant. Rendering and interaction are core product systems; they should communicate with the simulation through explicit state, snapshots, commands, and inspection APIs.

Architecture should make the common case fast. Prefer phase-local data, contiguous iteration, stable indices or handles, preallocated buffers, append-only command streams, deterministic reductions, and narrow synchronization points. Avoid designs that require many systems to chase sparse ECS components repeatedly when a cached view, derived state, or compact working set would be faster and still deterministic.

## Sub-Agent / Delegation Guidance

When the environment supports spawning sub-agents or delegated tasks, use them for exploratory work.

Use cheaper models for broad, low-risk, token-heavy exploration such as:

- searching the codebase for relevant files
- listing likely integration points
- comparing several implementation options
- gathering prior tests related to a subsystem
- drafting a first-pass migration checklist

Reserve stronger models or main-agent reasoning for:

- architecture decisions
- correctness-critical implementation
- deterministic simulation logic
- concurrency design
- performance-sensitive algorithms
- final review and synthesis

Do not burn expensive reasoning tokens on mechanical exploration when a cheaper delegated pass can gather the facts.

Sub-agent outputs should be treated as inputs, not unquestioned truth. The main agent must verify important claims against code, tests, or telemetry.

## Testing and Validation

Before considering work complete, run the most relevant available checks.

Examples:

- targeted unit tests for changed modules
- integration/scenario tests for behavior changes
- deterministic same-seed checks
- performance microbenchmarks for optimization work
- telemetry-based health checks for ecological changes
- viewer smoke tests for rendering/UI work
- full build/test sweep when touching core architecture

If a check cannot be run, state that clearly and explain the residual risk.

## Worktrees and Git Hygiene

This repository is expected to use multiple Git worktrees for parallel product lanes:

- `/home/karolito/evolution-sim` on `work/sim` for simulation, ecology, telemetry, determinism, scenarios, and core C++ performance work
- `/home/karolito/evolution-graphics` on `work/graphics` for Godot, rendering, camera, UI, overlays, inspection tools, and viewer polish
- `/home/karolito/evolution` on `cleanup/tooling-architecture` or `dev` as the integration/reference checkout unless the user says otherwise

Treat worktrees as separate checkouts of the same repository, not as independent copies. Commits made in one worktree are visible to the others through the shared Git object database, but each worktree has its own checked-out branch and working directory.

At the start of any non-trivial task, check:

- `pwd`
- `git branch --show-current`
- `git status --short`

Use the worktree whose branch matches the work:

- Simulation changes should happen in `/home/karolito/evolution-sim` on `work/sim`.
- Graphics/viewer changes should happen in `/home/karolito/evolution-graphics` on `work/graphics`.
- Cross-cutting integration, release preparation, and final merges should happen through `dev`.

Keep Git history understandable:

- prefer small, coherent commits grouped by subsystem or contract
- do not leave large mixed dirty states unless the user explicitly asks for a throwaway exploration
- do not commit local editor caches, downloaded binaries, build outputs, telemetry DBs, generated docs bundles, or runtime output directories
- if a generated/local artifact appears in `git status`, add or update `.gitignore` instead of committing it, unless the artifact is intentionally part of the product
- never run destructive cleanup commands like `git reset --hard`, `git clean -fd`, or branch deletion unless the user explicitly asks and the target has been inspected
- when the worktree is already dirty, assume the changes may belong to the user or another agent; inspect and preserve them rather than reverting

Shared contracts require extra care because they affect both worktrees:

- `sim/include/evolution/sim_api/`
- `sim/src/sim_api/`
- `game/addons/evolution_sim/evolution_sim.gdextension`
- `CMakeLists.txt`
- `CMakePresets.json`
- scenario registry/resolution files
- render snapshot and command data contracts

When changing these shared contracts, update or at least test both sides when feasible: core simulation tests plus the Godot extension build or viewer smoke path.

Recommended integration flow:

1. commit simulation work on `work/sim`
2. commit graphics work on `work/graphics`
3. merge both branches into `dev`
4. run the relevant build, tests, telemetry checks, and viewer smoke checks from `dev`
5. merge `dev` to `master` only when the integrated state is intentionally releasable

## Change Management

Prefer incremental, reviewable changes, but do not let reviewability become an excuse for preserving slow architecture.

For large architecture work:

1. inspect existing code
2. identify the measured performance target or scalability bottleneck
3. write or update a short plan
4. land the fastest safe foundation, even if it is less abstract
5. add tests for the new contract
6. migrate one representative hot system
7. verify with telemetry/performance
8. repeat

Avoid giant unverified rewrites.

## North Star

Dream big.

The project should aim to become one of the best open-ended evolution sandbox simulations ever made: technically serious, visually compelling, deterministic where it matters, performant at scale, and capable of surprising its creators through genuine emergent behavior.

Build accordingly.
