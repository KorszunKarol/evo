# AGENTS.md

## What this is

An open-ended evolution sandbox: a deterministic C++20 simulation core (EnTT, `sim/`) with a
Godot 4.4 viewer (`game/`, GDExtension in `game/native/`). Behaviour, ecology, morphology and
species must emerge from rules: costs, senses, actuators, resources, feedback loops. Never
script outcomes, and never add a fitness score: selection is only who survives and reproduces.

The product is a polished, Windows-first simulation game. Headless runs are the measurement
instrument for tests, telemetry and long experiments, not the product.

## How we work

**The owner decides what to work on.** Propose the next step with evidence (data, trade-offs, a
recommendation) and agree on it before starting large work. Report progress as you go: what
changed, what was verified, what is still open. Don't disappear into long autonomous runs.

**Time is the scarcest resource.** Every slow loop (build, experiment, wait) is paid for in
progress. Optimise the development loop as seriously as the simulation.

**Model first, then test.** For a mechanism (predation, growth, energy flow):
1. Read the code and write the mechanism's equations with the real constants. A small Python
   model in the scratchpad or under `analysis/` runs in seconds.
2. Use it to predict the outcome and choose parameters (break-even conditions, steady states,
   integration error).
3. Check the mechanism in isolation: a microcosm test or targeted unit test, seconds not minutes.
4. A full-ecosystem run only confirms a prediction at a milestone. It isn't for discovery.
Prefer measurement over intuition, and a model over trial and error.

**Design fast experiments that answer one question.** Designing them is a core skill here:
- State the question and the prediction (with its reasoning) before running anything.
- Use the smallest setup that can answer it: a microcosm (`SIM_INITIAL_POPULATION=0`, few
  plants, one mechanism), a short horizon, a same-seed A/B, a switch exposed as an override.
- It should run in seconds to a couple of minutes and give a number, not a picture.
- Decide in advance what each outcome would mean, so the result settles the question.
- Prefer experiments that split hypotheses (e.g. integration error vs. interaction) over ones
  that only confirm something changed.

## Verification tiers

| When | What | Cost |
|---|---|---|
| Every change | build (dev-fast) + targeted tests + same-seed digest or A/B timing | 1-3 min |
| Behaviour change | + quick ecology screen: `tools/oee/run.py --seeds 6 --minutes 3 --parallel 6` | ~5 min |
| Milestone (many changes batched) | full OEE scoreboard, 3 seeds x 10-30 min, in the background | 20-50 min |

- Never chain experiment → fix → rerun in the foreground. Launch long runs in the background and
  keep working; don't block on them.
- Results must stay **deterministic** (same seed, same digest at any worker count). They do not
  need to match previous runs: behaviour may change when that is the intent. Say so in the
  commit, and screen the ecology.
- Digest comparisons only between binaries from the same build tree (release and dev-fast
  digests always differ). Entity checkpoints: `EVOL_ENTITY_CHECKPOINT_PATH=<file>`.
- Known pre-existing failure: `ReproductionDeterminism.RealizedChildIsFundedAtomicallyFromUsableParentalEnergy`.
- Viewer or look work is verified in the live game (`tools/look/live_capture.py`), not only in
  headless probes.

## Building

Machine: 8-core / 16-thread laptop, WSL with 10 GB RAM. Builds are the main time sink.

- **One tree for iteration: `build/linux-dev-fast`** (`-O2`, no debug info, ccache, PCH,
  unity-batched tests, mold). It serves tests, digests, A/B timings and experiments
  (`OEE_SIM_BINARY=build/linux-dev-fast/bin/sim_app`). Build only the target the next check
  needs (`sim_app`; `sim_tests` before a commit). Use `-j8`.
- `build/linux-release` only for product/viewer milestones. The Windows GDExtension builds with
  MSVC via `C:\dev\evolution-look\build_ext.bat` (Godot: `C:\tools\godot\Godot_v4.4.1-stable_win64_console.exe`).
- **Never overlap a Windows MSVC build with WSL builds or simulations**: it has crashed WSL.
- Typical costs: a `.cpp` edit ~3 s; a narrow component header (`components/<area>.h`) ~30 s;
  a hub header (`components/core.h`, `simulation_world.h`, `environment.h`) 1-2 min.
- **Header hygiene is a performance rule.** Include the narrow `components/<area>.h`, not the
  `components.h` umbrella. Forward-declare where a reference or pointer suffices (as
  `scheduler.h` does for `SimulationContext`). Put new state in `.cpp` files or the owning
  system, not in hub headers. Batch all header edits of a task into one build.
- Never wait with `while pgrep -f PATTERN` inside a shell command: it matches its own command
  line and loops forever. Use `cmd & ...; wait`, or a background task with notification.

## Performance

Performance is a design constraint, not a cleanup phase. The headless tick is the throughput
limit for every experiment.

- Profile before optimising: `perf record -g` on `sim_app`, and `system_timings` in telemetry.
- Hot-path rules: no allocation in per-entity loops; hoist `registry.storage<T>()` out of
  loops; prefer phase-local compact tables (`sim/include/evolution/sim/hot/`) over repeated
  sparse lookups; skip rebuilding derived structures when their inputs didn't change.
- Slow processes (plant growth, soil) may run at a lower cadence via the scheduler's
  `SystemTimingPolicy` with an accumulated dt. The integration must be step-size consistent:
  verify that N small steps equal one big step before relying on it.
- Parallel work must use fixed chunking and fixed-order reductions. No shared RNG across threads.

## Simulation rules

- Fixed tick (1/60 s), RNG derived from stable seeds, deterministic command application, no
  wall-clock-dependent behaviour.
- Telemetry and rendering never affect simulation results. Telemetry volume is configurable
  (`SIM_TELEMETRY_*` overrides); keep bulky streams off for long runs.
- Energy and nutrients are conserved and audited. Any new flow must be accounted for.
- Prefer adding a mechanism (sense, actuator, cost, resource, pressure) over tuning a number.
  A tuned number must come from a model or a measurement, never from a guess.
- Unwired or dormant code gets an explicit decision: wire it in or delete it.

## Simulation ↔ viewer boundary

Godot renders snapshots and submits commands through `sim/include/evolution/sim_api/`
(`ProductRuntime`, snapshots, inspection, commands). It never reaches into EnTT. Shared
contracts (`sim_api/`, `game/addons/evolution_sim/evolution_sim.gdextension`,
`CMakeLists.txt`, `CMakePresets.json`, scenario registry/resolution) need the core tests plus a
GDExtension build or viewer probe when changed. The viewer paces itself
(`ProductTimePolicy`); never fix presentation pacing by changing the simulation.

## Measurement tools

- `tools/oee/run.py` and `score.py`: open-endedness scoreboard (species, Shannon, trophic roles,
  phenotype novelty, complexity, extinctions). Runs live under `.local/oee/`.
- `tools/behaviour/`: foraging analysis and behaviour ablations.
- `tools/look/live_capture.py`: captures of the real Windows viewer (frame time, flicker).
- `analysis/telemetry`: telemetry package for the QA loop (`tools/qa/run_quality_loop.sh`).

## Collaboration between agents

- **Owner** decides what to work on.
- **Claude** writes the simulation source code, makes architecture decisions, writes the
  prompts for Codex, and fact-checks Codex output against the code before anyone relies on it.
- **Codex** runs all experiments (microcosm arenas, ecology screens, OEE runs, sweeps),
  research and literature reviews, validation runs, test writing and mechanical refactors,
  from a written prompt that states the question, prediction, setup and how to read outcomes.
- Cheap subagents do broad, read-only searches. Their claims are inputs to verify, not facts.
- Only one agent uses the build tree or runs heavy jobs at a time.

## Repository

- One checkout: `/home/karolito/evolution`, branch `master`. Run `git status --short` before
  non-trivial work. A dirty tree may contain someone else's work: preserve it.
- Small, coherent commits per subsystem, each building, with the measured evidence in the
  message. Commit as soon as checks pass rather than holding work behind a long experiment.
- Never commit build outputs, telemetry databases, `.local/`, downloaded binaries or untracked
  art assets (`game/assets/{forest,textures,vendor,wetland,generated}`, `assets/source`). Add
  `.gitignore` rules instead.
- No destructive git commands (`reset --hard`, `clean -fd`, branch deletion) without explicit
  approval.

## Documentation

The code is the documentation. `documentation/` holds only what can't live in code: body-plan
design and experiment results (`simulation/`), visual design and probe data (`graphics/`), and
checkpoint verification rules (`data-contracts/state_verification.md`). No architecture
overviews, API references or validation reports. Results go in commit messages.
