# Body-plan evolution experiment: results

Status: **inconclusive (null result)**. The default world cannot sustain a
population long enough to test selection on body plans. Design:
[body_plan.md](body_plan.md). Data: [data/morphology_evolution/](data/morphology_evolution/).

## Method

`tools/ecology/morphology_evolution --seed K --neutral 0|1 --minutes 30` runs
the default `product_viewer` world with genome and reproduction seeds offset by
K, serial, and records every creature's body plan, parents, generation, water
time and mean slope, plus the population every 30 s and the final ECS digest.

- **SELECTION.** Body plans act physically.
- **NEUTRAL.** Every plan is inherited, mutated and reported but acts through
  the reference body (`Scenario.morphology_neutral`).

There are 5 seeds per condition.
`tools/ecology/analyze_morphology_evolution.py <dir>` produces every table
below, and `--csv` writes `trait_trajectories.csv`.

## Calibration fix found by this experiment

The first run (uncalibrated body plan) crashed faster than the old code: 3-9
creatures at 10 min against 28-43. A founder phenotype probe (tick 1, seeds 1
and 2, medians) showed that the body plan had silently retuned the founders:

| Founder median | Pre-body-plan | Body plan, first | Body plan, calibrated |
|---|---:|---:|---:|
| mass (kg) | 1.67 | 1.38 | 1.66 |
| max energy | 233 | 193 | 232 |
| basal rate | 0.124 | 0.136 | 0.122 |
| top speed (m/s) | 11.6 | 9.2 | 11.1 |
| movement efficiency | 1.13 | 1.00 (+4% transport cost) | folded into transport cost 0.885 |

Mutation is not biased. Over 2000 founders and 10 generations of mutation
without selection, mean log-mass moved by less than 0.01.
`body_plan.cpp` now scales volume-to-mass by 1.2, normalises structural
maintenance to 1.0 for the median founder, and restores the reference speed
(11.5) and the transport cost.
All data below is from the calibrated code.

## Population: the world is not sustainable, with or without body plans

Creatures alive:

| Seed | Old code 10 min | Old code extinct by | SELECTION 1 / 10 min | NEUTRAL 1 / 10 min |
|---:|---:|---:|---:|---:|
| 1 | 30 | 26 min | 126 / 18 | 75 / 12 |
| 2 | 36 | 21 min | 106 / 16 | 80 / 16 |
| 3 | 42 | 29 min | 100 / 40 | 76 / 22 |
| 4 | 43 | 28 min | 130 / 12 | 84 / 17 |
| 5 | 36 | 19 min | 112 / 13 | 111 / 6 |

"Old code" is `0a3f70c` (pre-body-plan) run on the same seed offsets. Seed
offset 0 reproduces the niche survey: 28 creatures at 10 min.

In all 10 runs the population is extinct by 20 min, and the old code also goes
extinct in 5/5 seeds. Every run follows the same pattern: a boom to about 220
at 3 min, then a collapse to fewer than 45 by 10 min. About 6-7 generations
occur before extinction. The calibrated body-plan runs still decline faster
than the old code, by roughly 1.5-3x fewer survivors at 10 min. The likely
remaining causes are founder differences that calibration does not match: the
old code had a heavier mass tail (mean 2.3 kg against 1.9), per-creature
movement efficiency, and bite force. This gap is not resolved.

## Pass criteria (from the plan)

| Check | Result | Verdict |
|---|---|---|
| Selection vs drift: SELECTION trait change outside NEUTRAL spread in >= 4/5 seeds | 0/5 for 7 traits; tail 2/5 | **fail** |
| Gradient sign consistency | 3-4/5 per trait; NEUTRAL shows gradients of similar size | **fail** |
| Habitat fit: hip height vs water time; tipping vs slope | \|r\| < 0.2 everywhere, no consistent sign | **fail** |
| At least 3 body-plan clusters at the end | at most 1 cluster; nothing survives | **fail** |
| Scaling laws within 10% | exact by construction (unit tests) | pass |
| Replay | identical JSON and 59/59 digest sections, seed 1 twice | pass |
| Tick p95 cost <= 5% | not separable: populations differ; per creature-second cost is within run-to-run noise | not measured cleanly |
| Survival in >= 4/5 seeds at 30 min | 0/5 in both conditions (old code 0/5) | **fail** |

Trait-mean changes in NEUTRAL are as large as in SELECTION. One example is
log-mass, +0.61 ± 0.37 in NEUTRAL. With fewer than 20 founder lineages and
collapses to single digits, trait means are set by which lineages survive the
bottleneck, not by selection on their bodies. The Price split confirms this:
the transmission terms are as large as the selection terms in both conditions.

## Interpretation

The body-plan genome, development, consequences, mutation and snapshot export
work and replay deterministically. This experiment cannot show whether
selection shapes bodies. The ecology goes extinct within about 6 generations,
long before any morphology signal could build up over drift.

## Next step

Make the default world sustain a population. The goal is no extinction over 60
sim-minutes in 5/5 seeds, with the old code as the comparison. Then rerun this
experiment unchanged, and over 60+ minutes. The boom-bust shape (about 220 at
3 min, then a crash) points to plant depletion and recovery as the first thing
to measure.

## Risks

- With the reference speed at 11.5, 4 of 8 hand-made trade-off plans reach the
  12 m/s planar cap, so the speed benefit of long legs is compressed at the
  top. Raising the cap is a sim-wide change and was not made here.
