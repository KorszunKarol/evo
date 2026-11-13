# Scent: pre-implementation model and gate report

Branch **feat/scent**, worktree `/home/karolito/evolution-scent`, parent
`e6dd450c144fc9a6aee726f65686fbaef84aba87`. This is the model-stage report,
**not a completed feature implementation**. No production code, schema,
scenario defaults or main-checkout files were changed. Nothing was merged.

**Recommendation: keep the product default off pending tracking and the
production functional-response microcosm.** The proposed senses remain useful
for removing information oracles, but this model does not establish a robust
rare-prey refuge. Maintenance feasibility against carrying capacity remains
unresolved. None of the handoff's three production/feasibility stop conditions
has been demonstrated; this report must not be described as a failed production
microcosm or proof that scent cannot work.

## Prediction recorded before measurements

`PROTOCOL.md` was written before running the Python search model and before
any C++. It predicts a linear low-density encounter term for vision and for
individually detectable trails, with saturation from handling. Overlapping
subthreshold odours could add a superlinear contribution, but vision remains
a linear floor. Finite trail age alone does not establish type III.

The review found the required pre-C++ conclusion unresolved: no identified
predator-free K is available, and this pilot does not isolate a robust mechanism
for low-density relief. The model is a reviewable first-stage deliverable;
production implementation and its validation remain outstanding.

## Measured inputs and provenance

`inputs.json` contains SHA256 hashes for all three zero-tick founder cohorts
and fifteen natural-control arena traces. Cohorts were exported by Codex C
using `ae097e6`; `git diff ae097e6 e6dd450` is empty for the relevant founder,
phenotype, body-plan, motor and metabolism source files. C5 traces are natural
predator plus natural prey, five repeated founder pairs at three distances,
49,328 recorded ticks per role. These are dependent observations, not 49,328
independent animals.

| Quantity | Predator | Prey |
|---|---:|---:|
| Founder cohort count | 29 | 151 |
| Median range, m | 14.806 | 14.814 |
| Range p10–p90, m | 14.468–15.286 | 14.474–15.236 |
| Median FOV, degrees | 111.434 | 112.071 |
| FOV p10–p90, degrees | 102.890–121.366 | 101.541–120.643 |
| Natural C5 mean actual speed, m/s | 3.6534 | 1.0275 |
| Natural C5 mean basal + movement proxy, EU/s | 0.27753 | 0.10733 |

The model uses actual speed, not maximum locomotion capacity. Requested
movement cost is a dissipation proxy; jumps and reserve clamping can make
actual loss differ. Production deposits must use actual basal and locomotion
loss at their debit sites, not simply reuse `movement_cost_last`.

## Field model

`dC/dt = D ∇²C − λC + q δ(x−X(t))`, `λ = ln(2)/τ`.
Concentration is scent units/m²; `q = 1 scent unit/EU × dissipation EU/s`.
The numerical model uses 4 m cells, a conservative five-point reflecting
stencil, fixed 0.25 s internal steps and exponential decay. `D=36/(4τ)` gives
6 m radial RMS diffusion over one half-life; this sweep couples D and τ,
rather than independently testing all plausible diffusion settings.

The stationary infinite-domain solution is
`C(r)=q/(2πD) K0(r sqrt(λ/D))`. For a source moving along positive x,
`C(x,y)=q/(2πD) exp(−vx/(2D)) K0(r sqrt(λ/D+v²/(4D²)))`.
The half-decay wake length is `vτ`; its e-fold length is `vτ/ln(2)`.

For the measured prey mean `q=0.10733`, threshold 0.001:

| Half-life, s | D, m²/s | Stationary grid detection radius, m | Half-decay length, m | Ideal continuum downstream detection, m |
|---|---:|---:|---:|---:|
| 10 | 0.900 | 8.94 | 10.27 | 27 |
| 20 | 0.450 | 12.00 | 20.55 | 53 |
| 40 | 0.225 | 12.65 | 41.10 | 107 |

These downstream distances are steady straight-line continuum predictions;
they are not measured trail-following distances in the production world.
The three tested thresholds are 0.001, 0.01 and 0.05. The highest threshold
largely turns off isolated-trail detection, so its search curves nearly match
vision-only. No production parameter set has been selected or approved by
this evidence. The 20 s/0.001 case is shown as the spec's starting half-life,
not as an optimized design.

Numerical checks: diffusion mass error **0.0**; exponential-decay mass error
**−1.71e−13**; forty 0.25 s source-free updates and one 10 s update are
byte-identical. This does not establish sourced cadence equivalence.
Point-sampled continuum concentrations differ from 4 m grid values by about
11% at 8 m, 20% at 16 m and 38% at 32 m. Injection after decay biases steady
mass upward by about 0.84% at 10 s half-life. These discretization errors need
a convergence study before claiming an accurate production point-source
profile. The field/source-free invariants passed; profile accuracy is not
claimed as validated.

## Search predictions, not production kills

231 idealized cases: seven fixed prey counts, three seeds, oracle and vision
baselines plus nine scent half-life/threshold combinations. Each case runs
180 s with a fixed 30 s warmup. Twenty-four predators share the same prey
field; encountered prey respawn uniformly, leaving their old trails. Duplicate
claims in a timestep are resolved in predator index order. Predators turn
towards the nearest visible prey, otherwise climb a detectable local gradient
or continue a correlated random walk. They pause for a discretized 11 s after
contact. There is no production neural inference, failed attack, starvation,
reproduction, terrain or vegetation. These rates are idealized encounter/kill
scenarios, **not rigorous upper bounds** on production behaviour.

| H | Oracle f | Vision-only f | Scent 20 s, .001 f | Oracle f/H | Scent f/H |
|---:|---:|---:|---:|---:|---:|
| 5 | 1.3444 | 0.7778 | 0.5556 | 0.26889 | 0.11111 |
| 10 | 2.4389 | 1.3278 | 0.9056 | 0.24389 | 0.09056 |
| 20 | 3.1944 | 2.2444 | 1.4278 | 0.15972 | 0.07139 |
| 40 | 3.9056 | 3.0778 | 2.4222 | 0.09764 | 0.06056 |
| 80 | 4.3611 | 3.7000 | 3.2833 | 0.05451 | 0.04104 |
| 160 | 4.7500 | 4.3944 | 4.4000 | 0.02969 | 0.02750 |
| 320 | 5.0889 | 4.8111 | 4.8278 | 0.01590 | 0.01509 |

`f` is encounters treated as kills per predator-minute. `f/H` is per-prey
hazard normalized to one predator; actual hazard with 24 predators is 24
times this quantity. It is **not** the Holling search coefficient. With an
imposed handling time h, the equivalent search coefficient is
`a=f/[H(1−fh)]`. JSON and CSV report both quantities explicitly.

The 40 s/.001 case has f/H = .08222, .08556, .08083 at H=5,10,20;
its handling-corrected a rises approximately .0889, .1015, .1149, .1326
through H=40. This is a possible density effect worth testing, not a robust
demonstration of a type-III mechanism. Three seeds, predator interference,
arbitrary search turning, respawned-prey ghost trails and transient field mass
prevent a causal attribution to thresholded overlapping trails. After the
fixed 30 s warmup, total field mass has reached only about 87.5%, 64.6% and
40.5% of equilibrium for τ=10,20,40 s. Half-life and startup are confounded.

![Offline model prediction](model_prediction.png)

## Maintenance and new round 2 evidence

Using the requested **0.6445 kills/min** maintenance reference, the 20 s/.001
ideal-contact model first exceeds maintenance at tested H=10. Multiplying its
rate by 0.3 first exceeds maintenance at H=40; multiplying by 0.1 never does
over the tested H=5..320. The latter is also limited by the imposed handling
ceiling. These are posthoc rate-discount sensitivities, not a dynamic capture
probability model or proof of founder viability.

K=790 in `analysis/predprey_model/params.json` is explicitly a provisional
peak proxy. It is not a carrying-capacity measurement and is not used to pass
the gate. Round 2 M2 was still running at the last read; no identified K was
available.

Round 2 M1 completed while this model was being reviewed. Its archived
`m1_seed1/summary.json` reports an empirical oracle Type-II fit:
`a=0.01730654/(prey·min)`, `h=0.288361 min` (17.30 s), improving NLL over
Type I by 40.824. There were 922 kills, 17.0949 retained EU/kill and
0.69397 kills/predator-minute. The fitted h includes edibility, spatial access,
pursuit and history; it is not an isolated attack pause and is not substituted
for our arena sensitivity. Post-prey reserve-depletion slopes (164 predators,
intervals with parental reproduction excluded) average 0.14815 EU/s,
median 0.13201. This is phase- and survivor-selected maintenance evidence,
not a direct replacement for whole-ecosystem predator basal expenditure.

## Source findings that constrain implementation

- The alleged 18 dead inputs are 15 environmental inputs (87..101) and three
  live personal-history inputs (102..104). Ecological memory is enabled in 28
  of the 42 registered scenarios. Only the first six environmental slots
  (87..92) are safe zeros when that field is disabled. Preserve personal
  history and explicitly resolve simultaneous scent+memory inputs.
- Vision rays have no hit-entity identity. Their angular-bin coverage extends
  half a bin beyond nominal FOV, and plant occlusion is bin competition,
  not exact segment occlusion. Measure miss rate and define strict FOV before
  selecting ray hits versus an explicit LOS check.
- Hidden-target information also leaks through `motor_system.cpp:217` when
  pursuit assist is enabled, besides the documented vision vector. Sensed
  pursuit needs a last-observed position, not continued reads of live hidden
  transforms. Current pursuit timeout is total chase time, not unseen time.
- Basal and motor actual losses are available at separate debit sites;
  the WorldUpdate field pass precedes both. Preserve emission chronology if
  low-cadence diffusion is supposed to match fine-cadence updates.
- Ecological memory's current diffusion is neither time-step consistent nor
  mass-conservative at boundaries. Reuse allocation/geometry patterns, not
  its diffusion stencil. It is actively used outside product_viewer and must
  not be globally deleted or replaced.
- A newly scheduled inactive system or newly serialized neutral component
  changes state digests. Full legacy compatibility requires omitting the
  system and preserving legacy digest serialization when both switches are
  off. Conditional founder priors must also preserve legacy genome bytes.

## Remaining work and design judgment

Tracking, production functional response, ledger closure, cross-worker
checkpoints, off-switch digest equality, performance, full tests, GDExtension
and ecology screens have **not been run**. No performance or coexistence
claim is made. There is no C++ implementation to review yet.

The smallest next model experiment should separate interference and startup
from the possible handling-corrected density effect: independent single-
predator replicates, equal field-age treatment, actual search-time exposure,
and a trail-overlap/threshold ablation. Combine it with the pending K evidence
before selecting parameters. A successful ideal controller would still need
the specified five-founder tracking microcosm and production response sweep.

Keep self-odour physically present; founder attraction/threat should use the
opposite diet channel. Do not require individual identity or self-subtraction
for phase 1. Two channels avoid granting identities; stale trails are an
expected failure mode that the tracking experiment should expose. Do not
add a herbivore flee prior to compensate for poor outcomes.

For phase 2, prioritize an evolvable olfaction investment with a real metabolic
cost once tracking and response are measured. Scent-based mate navigation is
also worth a separate A/B because current ready-mate navigation may supply
another oracle. Alarm scent and wind add mechanisms but should wait for a
validated baseline. None addresses mate limitation, parental diet mixing or
starvation lag by itself.

## Reproduction and validation

From this worktree:

```sh
python3 analysis/codex_scent/model.py --archive /home/karolito/evolution
python3 analysis/codex_scent/plot_model.py
```

`search.csv` contains all per-seed cases; `model.json` contains pooled curves,
field profiles, rate-discount sensitivities and numerical invariants.
`inputs.json` records archive hashes and measured distributions. The source-
free field checks passed, the plots were rendered and visually inspected,
and an independently reviewed case was reproduced from the saved inputs.
An independent Sol review found the coefficient-label, bound and warmup
limitations; those are corrected or explicitly reported here. No C++ build
was warranted for these Python-only changes, and no shared build tree was
used.
