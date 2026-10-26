# Ecosystem calibration architecture

## Purpose

Calibration exists to find robust mechanism settings, not to script a desired population curve. A candidate is acceptable only when the unassisted ecosystem completes multiple generations across unseen random histories. Rescue, culling, and Active ecological selection are forbidden in closure evidence.

The simulation remains the owner of mechanisms and deterministic execution. `analysis/telemetry` owns experimental design, parameter proposals, seed allocation, evidence gates, and reports. Calibration never mutates a default scenario automatically.

Calibration begins only after stock meanings and ownership are stable. The current authoritative model is discrete plant chemical energy plus plant mineral N, soil mineral N/water, creature species-indexed gut energy/N, and creature reserve. A successful mating event atomically transfers usable parental reserve into the child while retaining a survival horizon priced from basal and bounded locomotor expenditure; there is no persistent reproductive-energy stock or tunable capacity-fraction reserve. Patch biomass is a deterministic cache of plant energy, never an independently tunable food stock. External light supplies energy; soil baseline restoration supplies declared mineral N; dissipation is not recycled as matter.

## Research basis

The workflow combines established methods rather than tuning one scalar against one seed:

- Pattern-oriented modelling defines several acceptable ecosystem patterns across scales instead of matching only final population [Grimm et al. 2005](https://doi.org/10.1126/science.1116681), [Grimm and Railsback 2012](https://pmc.ncbi.nlm.nih.gov/articles/PMC3223804/).
- Morris elementary effects screen global parameter importance and expose nonlinear or interacting parameters through `mu*` and `sigma` [Morris 1991](https://doi.org/10.1080/00401706.1991.10484804).
- Common random numbers give every candidate the same genome, reproduction, terrain, biome, and plant seed bundles, making comparisons paired [Clark and Yang 1990](https://doi.org/10.1109/WSC.1990.129543). Water hydrology is terrain-derived and therefore has no separate random stream.
- Constrained Bayesian optimization models expensive, noisy outcomes and discounts candidates likely to violate closure constraints [Gardner et al. 2014](https://proceedings.mlr.press/v32/gardner14.html), [Letham et al. 2019](https://doi.org/10.1214/18-BA1110).
- A randomized augmented-Chebyshev scalarization explores trade-offs among persistence, turnover, diversity, resource balance, and stability. Hard constraints are evaluated separately, so a good average cannot compensate for extinction.
- Held-out seeds are never used to propose parameters. This follows general agent-based-model validation guidance [Windrum et al. 2007](https://www.jasss.org/10/2/8.html).

Sequential Monte Carlo ABC is useful later for retaining an ensemble of pattern-consistent settings, not for claiming biologically true parameters without empirical target data [Beaumont 2010](https://doi.org/10.1146/annurev-ecolsys-102209-144621), [Toni et al. 2009](https://doi.org/10.1098/rsif.2008.0172). Sobol indices should follow Morris once the influential set is small enough [Saltelli et al. 2010](https://doi.org/10.1016/j.cpc.2009.09.018).

## Evidence contract

`generational_closure.py` reconstructs lifecycle state from authoritative stable entity IDs and parent links. Validation requires:

- contiguous required telemetry ticks;
- Off or Shadow selection;
- no rescue, cull, or anomaly;
- exact population reconstruction from observed initial population, births, and deaths;
- consistent reported and parent-derived generations;
- population above the scenario viability floor;
- broad final-population and plant-recovery floors;
- bounded population drawdown and starvation mortality;
- all founders gone in the long stage;
- living generation depth and multiple surviving founder lineages;
- sustained late replacement, first feeding, and maturity.

The long validation stage additionally requires schema-20 proximal accounting evidence:

- `v2_active` energy mode and Lean telemetry;
- `input_only` or `off` foraging scaffold;
- disabled population control and zero rescue/cull events;
- one energy-accounting row for every required tick;
- maximum absolute energy closure error and opening discontinuity no greater than `1e-7 EU`;
- maximum absolute nitrogen closure error and opening discontinuity no greater than `1e-4 NU`;
- no positive storage effect from herbivory, digestion, predation, reproduction, lifecycle, or plant seeding;
- zero population-control and god-tool energy adjustment;
- a completed overload/recovery episode with no active recovery at the final tick.

The report also records Hill diversity (`q=1` and inverse-Simpson `q=2`), population CV, resource recovery, mortality mix, runtime, energy and nitrogen residuals, and the required proximal ratios: consumer demand/NPP, assimilation/expenditure, reproductive investment/net intake, edible biomass/current demand, and nutrient uptake/return. `edible_biomass_local_demand_ratio` is the demand-weighted number of fixed feeding ticks covered by live plant energy in patches where herbivores expressed an intake request; both numerator and denominator are EU, so the value is dimensionless. Thresholds are broad health envelopes, not target trajectories.

## Calibration stages

1. `screen`: 3,600 ticks, matched training seeds, frozen evolution, Morris trajectories. This identifies sensitivity only among mechanisms whose current semantics and provenance have already been verified.
2. `optimize`: 7,200 ticks, more matched training seeds, frozen evolution, a Matérn-5/2 Gaussian-process surrogate, feasibility weighting, and Pareto-oriented randomized scalarization.
3. `validate`: at least 14,400 ticks, evolution restored, locked held-out seeds, and founder-load stress conditions. Only this stage can make a candidate eligible for promotion.

The search excludes `EVOL_REPRODUCTION_ENERGY_THRESHOLD_SCALE`: the funded reproduction path does not use it to price offspring, so optimizing it would be false precision. Initial population is also excluded as a tunable mechanism. It is fixed during fitting and varied as a validation condition.

The active `SoilVolume` is initialized from resolved scenario settings. Its `regeneration_rate` restores a fraction per second of deficits below the biome-adjusted `baseline_nutrient`, bounded by `max_nutrient`; actual additions are external-N input in the ledger. Biome variation changes target and rate without introducing a second soil authority.

An earlier Morris run was stopped after 32 of 120 planned candidates because plant, patch, soil, feeding, and reproduction semantics were still changing. Those results are exploratory only and must not rank or promote the redesigned mechanism. `default_generational_closure.json` is an experiment proposal; every parameter must be rechecked against current code provenance before a new screen, and held-out seeds used during redesign must be replaced before final validation.

Databases are pruned after each report by default because Lean lifecycle evidence is preserved in `closure.json`. Use `--keep-databases` for forensic finalists. Runs are resumable by candidate and seed.

## Commands

```bash
export PYTHONPATH=analysis/telemetry
CONFIG=analysis/telemetry/calibration/default_generational_closure.json
OUT=output/calibration

# Inspect the design without running simulations.
python3 -m evolution_telemetry calibrate-closure \
  --config "$CONFIG" --phase screen --out-dir "$OUT" --dry-run

# Global sensitivity screen.
python3 -m evolution_telemetry calibrate-closure \
  --config "$CONFIG" --phase screen --out-dir "$OUT" \
  --sim-app build/linux-release/bin/sim_app --morris-trajectories 20

# Sequential constrained multi-objective search.
python3 -m evolution_telemetry calibrate-closure \
  --config "$CONFIG" --phase optimize --out-dir "$OUT" \
  --sim-app build/linux-release/bin/sim_app --budget 40

# Validate the best training candidates on locked seeds and founder loads.
python3 -m evolution_telemetry calibrate-closure \
  --config "$CONFIG" --phase validate --out-dir "$OUT" \
  --sim-app build/linux-release/bin/sim_app --budget 3
```

For one existing database:

```bash
python3 -m evolution_telemetry generational-closure \
  output/telemetry/<run_id>/telemetry.sqlite \
  --stage validate --required-ticks 14400 --out-json closure.json
```

## Promotion rule

A default change requires a feasible held-out candidate, deterministic replay on selected finalists, the full C++ test suite, and a checked-in evidence summary. Reusing held-out results for another tuning cycle converts those seeds into training data; a new locked set is then required.

Every validation report includes a one-sided 95% binomial upper bound on failure probability per condition. Five clean seeds are only a finalist gate, not a low-risk claim: with zero failures, the upper bound is about 45%. Zero failures across 64 independent seeds lowers it to about 4.6%; a claim below 1% requires roughly 299 clean seeds.

The checked-in report must list every seed, including failures, and preserve raw database/report locations. At minimum its per-run table records founder load; behavior, selection, and control modes; population/plant start-min-peak-final values; births/deaths; living founders, generation, and founder lineages; late replacement, first-feed, and maturity rates; recovery time; energy/N closure; interventions/anomalies; and p50/p95/p99 tick time. Aggregate scores never override a failed hard gate.
