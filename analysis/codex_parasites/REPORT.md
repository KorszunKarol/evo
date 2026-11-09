# Parasites implementation report — 2026-11-09

Branch: `feat/parasites`, isolated worktree `/home/karolito/evolution-parasites`.
Parent: `e6dd450`. Master and its existing changes were preserved; no merge.

Implementation commits:

- `8452d69` — host immunity schema, inheritance and basal maintenance.
- `a4810fa` — disease system, routes, ledger, configuration, digest and controls.
- `c9a5ecc` — telemetry, render fields and Linux extension contract.

The final evidence commit follows these three implementation commits.

## Implementation

Optional, append-only `Immunity` genome genes carry two 32-bit receptors and
investment. Legacy genomes retain their serialized bytes and IDs; when disease
is enabled they express receptors deterministically derived from their genome
ID (seed fallback for unassigned IDs), and materialize these genes before
reproduction. Receptor mutation and whole-word crossover use independent event
streams. Host bit mutation defaults to 0.0001 per bit, compared with pathogen
0.3/32 per bit per transmission. Acquired four-antigen ring memory is not
inherited and survives phenotype refresh.

Immune maintenance is `0.05 * investment` energy/s before scenario basal scaling.
The fixed coefficient is anchored to the 0.1 reference-body maintenance floor:
founder investment 0.2 adds 0.01/s (10% of that reference), independent of the
surviving population. Investment also improves resistance and clearance.

`DiseaseSystem` runs after feeding in ResolveEcology, every six ticks with
accumulated dt. Infection-only components contain strain antigen, virulence,
transmissibility, lineage, generation, load and infection age. Introduction
(default tick 600, eight cases) and optional spillover are seeded deterministically.
Contact uses the existing creature-frame spatial grid and infected sources only;
predation and deferred birth use deterministic exposure events. Pending dead
prey cannot acquire, update or transmit infection. Disease heat has its own
`DiseaseDissipation` ledger flow, SQL column and `DISEASE` death cause. Heat
contains no biomass/nitrogen; ordinary death settlement handles existing body
and gut nitrogen.

Every new component, config field and authoritative disease counter is covered
by checkpoints. Disabled disease installs neither the system nor immunity
components/costs; an appended zero disease energy flow preserves the old energy
fingerprint. Product viewer enables disease by default. `EVOL_DISEASE=0` disables
it, and `EVOL_DISEASE_*` controls expose the rates, thresholds, cadence, mutation,
introduction and host mutation parameters. Strict finite/full-token parsing
rejects malformed controls. Resolved provenance records the parameters.

Creature telemetry copies infection/load/strain/receptors/investment/memory.
Lean tick summaries include incidence, recoveries, deaths, prevalence, antigen
count, virulence mean/SD, immune investment and receptor Shannon diversity.
Bounded high-byte histograms and per-bit frequencies support tracking, though
they are not a lossless genotype census. Render instances expose infection load
and immune investment; the native motion stride appends fields 21/22 (stride 23).
Viewer visuals are left to the planned viewer work.

## Deliberate design corrections

1. Constant clearance below pathogen growth creates a chronic positive-load
   equilibrium. A delayed adaptive response adds 1.2/s clearance after 8 s. The
   production solver integrates the logistic segments and load integral exactly,
   splitting at response onset and recovery. For naive recognition 0 / investment .2,
   the model predicts recovery at 20.7381 s and 9.75305 energy dissipated at v = .35.
2. Immune matching means protection (inverse matching-alleles-like recognition).
   Pathogens evade common receptors; sequence matching is not infectivity.
3. Contact generation is serial, with a reused exposure buffer and stable-ID
   sorted application. The requested parallel path was implemented and measured:
   at 800 hosts / 160 infections it allocated 10.624 C++ objects per update through
   the existing job dispatcher, and was slower (four workers 526.87 µs versus
   serial 407.38 µs, two-pass algorithm). A single serial pass meets the allocation
   constraint without changing shared scheduling infrastructure. Worker-count
   determinism still applies to the complete simulation.
4. No host-entry/binding mechanism or sex bonus was invented to force the
   requested evolutionary outcomes. Microcosms report observed selection.

## Validation and evidence

Targeted initial run: 26/26 passed, including host genetics, matching/memory,
mutation bounds/determinism, whole-word crossover, analytic load/heat consistency,
contact distance, immediate death, pending-death exclusion, predation, vertical
exposure, telemetry, snapshot hashing, configuration and ledger tests.
Within-host small-step versus accumulated-step differences are below the unit
bounds 2e-12 load/heat and 2e-11 infection age across onset/recovery.

SIR: four actual ECS/grid/contact epidemics, 384 hosts each, eight initial cases,
R0=2 from the production lifetime infectivity kernel, mutation/births absent,
energetic limitation absent and steep acquired recognition. Final susceptible
fraction 0.214844 versus final-size equation 0.196189, absolute error 0.0186543
(tolerance 0.08). The separate homogeneous renewal control error is 1.35e-13
(tolerance 0.001). See `MODEL.md`, `microcosms.json` and `targeted.xml`.

Off switch: after 1800 product ticks, all 105 pre-existing parent checkpoint
sections match exactly. Only three appended empty component schema lines differ.
Both binaries were built in this worktree's `build/linux-dev-fast` with identical
compiler flags; a pristine parent source archive supplied the first build.

Evolutionary diagnostics use the production model and mutation kernels, with
explicitly homogeneous selection controls; they are not a substitute for a
product-world ecological or sexual/asexual experiment:

| Host energy budget | Transmission-opportunity optimum | Evolved mean from v=.05 | Evolved mean from v=.95 |
|---|---:|---:|---:|
|2|.074|.115687|.114891|
|10|.370|.368864|.367476|
|60|1.000|.917757|.922803|

Means cover the final 200 of 2000 infection generations. Energy scarcity creates
an interior equilibrium; ample energy selects the upper boundary, with mutation
pressure lowering the observed mean. The saturating transmission curve alone
does not guarantee intermediate virulence.

The two-receptor diagnostic ended with 100% broad evaders. Host-A frequency moved
from .8 to .487911; after generation 500 its SD was .006367, with nine half-frequency
crossings. Mean susceptibility was .913273 for a generalist versus .473361 for an
endpoint specialist. These fluctuations do not prove persistent specialist chase,
immune diversity above neutral, or an advantage for sex.

## Remaining validation results

Full ctest: 448 registered, 446 passed, the documented pre-existing reproduction
funding test failed, and ParallelSimulationRegression was skipped; 259.22 s.
The actual 1-vs-4-worker active checkpoint check below supplies a separate direct
comparison.

Warmed dense 800-host / 160-infected benchmark (870 susceptible contacts/update,
2,000 measured updates):352.95–354.38 µs/update across 0/1/4 worker settings,
58.82–59.06 µs amortized/tick; zero C++new/new[] allocations in every case.
Without infections: .074–.077 µs/update, also zero allocations. Direct malloc
is not interposed. See `benchmark-serial.jsonl`.

Full-system product scenario at 800 founders, 600 ticks, first 60 discarded:
disease with 160 initial infections/frozen load consumed 21.4403 ms of 39554.8 ms
summed system time (0.0542%, target 2%); empty disease consumed .264305 ms of 
39069.3 ms (0.000677%, target 0.5%). The fixed-load setup disables harm/recovery
and saturates resistance to keep a comparable prevalence. These measurements
use `system_timings`; they are not a universal upper bound at every density.

Concurrent same-seed parent/off pair: 42616.2 ms parent versus 42428.7 ms current,
aggregate −0.44%. Individual systems varied from scheduling/cache noise (for
example vision −34%, seed dispersal +22%), so this one short loaded-machine pair
cannot certify a 1% bound for every other system. No unrelated kernel was
changed. See `timing.json`.

Perf sample: 3152 cycle samples from the dense benchmark; the initial system
perf lacks ELF support and emitted addresses. `nm` resolves the largest sampled
addresses inside `mutate_pathogen` (the 32-bit mutation loop).

The active product validation used 1 vs 4 workers for 1800 ticks with disease
introduction at tick 0 and spillover. Both checkpoints were byte-identical.
Each recorded 1800 energy rows with max absolute energy closure 3.70e-10,
max nitrogen closure 4.72e-5 and disease dissipation −547.38; each disease
summary had 74 infections, 17 recoveries, 1 death and max prevalence .409449.
These values are deterministic across worker counts.

The Linux `evolution_sim_gdextension` target compiled and linked in this
worktree's dev-fast tree. It reused the unchanged Godot 4.2.2 binding archive
and generated binding headers from the existing release tree; all project
extension sources were compiled locally. No Windows build was run.

The symbol-capable `sim_app` profile at 800 hosts / 160 initial infections
collected 15,098 user-cycle samples with no lost samples. Five samples resolve
to disease functions/sorts (about 0.033% by sample count); this short sample
corroborates small cost but cannot accurately estimate a tiny fraction. See
`product-perf-disease.txt`; measured system timings remain the quantitative check.

Six-seed, three-minute product ecology screen: complete in 358.4 s wall time,
with all seeds reaching tick 10,799. Final populations were 575, 800, 646, 598,
436 and 710 (60 founders each). Final disease summaries at tick 10,794 had
11, 10, 0, 0, 0 and 0 infected hosts. Cumulative infection counts were
186, 246, 63, 332, 44 and 63; disease deaths were 1, 6, 0, 5, 0 and 0.
Maximum prevalence ranged from .242857 to .388158. Maximum per-tick energy
closure across the six runs was 4.42e-10 and nitrogen 1.046e-4, within the
requested 1e-6 / 1e-3 bounds. No population collapsed; pathogens went extinct
in four seeds. This was an unpaired screen, so it does not establish causal
density regulation or long-term coexistence. `ecology-summary.json` retains
the results; the standard OEE runner removed its telemetry databases.

## Scientific limits and phase 2

Self-limiting booms in both trophic roles, a diversity advantage over neutral,
and sexual advantage have not been established by these controls. Unrestricted
32-bit escape can evade both receptor types, rather than sustain specialists.
The product founding population is sparse and infections recover in about 20 s;
with default zero spillover, pathogen extinction is plausible. Memory recognizes
most 0–1 bit mutants well, which further limits reinvasion. High host energy
removes the mortality side of the virulence trade-off.

The analytic solver is step-consistent for a fixed immunity/recognition history;
the whole epidemic is cadence-quantized. Contacts use current positions for the
accumulated interval. Newly introduced, fed or born infections can receive up to
one disease interval of extra age. A source that exhausts energy contributes no
exposure during its terminal update; exhaustion below the lethal-load threshold
is subsequently classified as starvation. First-use ECS pages, larger exposure
high-watermarks and ordinary birth/death command buffers can allocate; the steady
benchmark isolates warmed disease updates.

Phase 2 should first model a justified entry/binding compatibility constraint
that makes broad immune escape costly, then compare receptor diversity and sex
against neutral controls. Measure natural infectious lifetimes/energy reserves
before changing virulence costs. Add sickness senses, symptoms and avoidance
through existing senses/actuators; investigate carcass/environmental reservoirs
before plant pathogens. Avoid adding a target virulence or scripted oscillation.

Literature: Zaman et al. 2014 supplies evidence for population coevolution and
retained host-range memory, not a guarantee for neutral bitstrings; Anderson–May
1982 and Alizon et al. 2009 make virulence optima conditional on transmission and
removal; Thrall et al. 2015 distinguishes matching from immune recognition;
Hamilton et al. 1990 supports conditional parasite-mediated selection for sex.
Citations, links and evidence are in `LITERATURE.md`.


## Reproduction commands

Run the standard dev-fast build for `sim_app`, `sim_tests`, `parasite_microcosm`
and `parasite_benchmark` under `/tmp/evolution-build.lock`, with `-j4` and
`CCACHE_BASEDIR=/home/karolito`. Then:

```sh
ctest --test-dir build/linux-dev-fast --output-on-failure -j1
build/linux-dev-fast/bin/parasite_microcosm
build/linux-dev-fast/bin/parasite_benchmark --iterations 2000
OEE_SIM_BINARY=build/linux-dev-fast/bin/sim_app python3 tools/oee/run.py --seeds 6 --minutes 3 --parallel 6
```

Active checkpoint/ledger runs used `SIM_PRESET=product_viewer`, `SIM_STEPS=1800`,
`EVOL_DISEASE=1`, `EVOL_DISEASE_INTRODUCTION_TICK=0`,
`EVOL_DISEASE_INITIAL_INFECTIONS=12`, `EVOL_DISEASE_SPILLOVER_RATE=.005`,
`SIM_TELEMETRY_PROFILE=lean`, and `EVOL_WORKER_COUNT=1` or `4`, with distinct
`EVOL_ENTITY_CHECKPOINT_PATH` and output paths. The off-parity check used the
same product preset/horizon, one worker and `EVOL_DISEASE=0` on both binaries.

The full-system timing control used 800 founders / 600 ticks, timing-only
telemetry, one worker, 160 or zero introductions at tick 0, initial load .5,
zero growth/clearance/adaptive clearance/energy drain, and recognition
midpoint 0 / width .01 to hold infection prevalence. The concurrent parent/off
pair used the same preset/population/horizon and disabled disease. Timing
reductions discard the first 60 ticks.
