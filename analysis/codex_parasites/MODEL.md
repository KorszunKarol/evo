# Parasite microcosm questions and predictions

These are necessary-condition controls, not demonstrations of product-world
population booms, sexual advantage, or sustained ecological coevolution. The
executable uses the production disease functions rather than a second copy of
their equations. Run `build/linux-dev-fast/bin/parasite_microcosm` and retain its
JSON output as `analysis/codex_parasites/microcosms.json`.

## Equations read before running

For the initial production defaults, growth is `g = 0.9 /s`; clearance before
the induced response is

`c = 0.12 + 0.15 i + 0.8 R`,

and after eight seconds increases by `1.2 /s`. Infection starts at `L = 0.05`
and clears at `L = 0.001`. With constant clearance, define `a = g - c`. The
exact solution over a segment of duration `h` is

`L(h) = L0 exp(a h) / [1 + (g L0/a)(exp(a h) - 1)]`,

with integrated load

`B(h) = log[1 + (g L0/a)(exp(a h) - 1)] / g`.

The `a = 0` limit is `L0/(1 + g L0 h)` and
`log(1 + g L0 h)/g`. Split integration at induced-clearance onset and at the
recovery threshold. This gives the infectious burden without cadence error.
The original constant-clearance proposal cannot clear an infection when
`g > c` and its equilibrium `1 - c/g` exceeds the recovery threshold. Delayed
adaptive clearance makes finite infection lifetimes possible.

Recognition is `R = logistic((match - 24)/2)` at default midpoint and width,
using the best receptor or remembered antigen. A naive host's susceptibility
on a small exposure is `q = (1 - R)(1 - 0.35 i)`. The transmission rate is
`beta(v) = 1.2 b v/(v + 0.2)`. Disease energy loss is
`D = 6 v B`, capped by available energy; disease mortality additionally requires
load above `0.65`.

## 1. Homogeneous SIR final-size control

Question: does the production age-dependent infectivity kernel satisfy the
well-mixed renewal-model final-size equation?

Setup: identical naive hosts (`i = 0.2`, both receptors zero), fixed antigen
`0xAAAAAAAA`, `v = 0.35`, `b = 1`, mutation and birth absent, initial infected
fraction `0.001`. Production within-host integration supplies an age kernel
at `0.05 s`. Scale transmission so the measured lifetime expected secondary
infections `R0 = q beta sum(B_age)` equals two. Keep recovered hosts in an
absorbing recovered class as required by the SIR control.

Prediction: final susceptible fraction `s_inf` solves

`s_inf = 0.999 exp[-2 (1 - s_inf)]`,

approximately `0.203`. Accept absolute final-fraction error below `0.001`.
Success verifies integration and homogeneous epidemic accounting; failure
indicates a kernel, renewal discretization, or final-size calculation error.
The control deliberately excludes product memory reinfection and geometry;
it does not validate the live contact grid.

An additional `DiseaseMicrocosm.WellMixedContactFinalSizeMatchesMeasuredR0`
test exercises the actual ECS system, spatial-grid candidates, contact
probabilities, mutation-disabled exposure application, recovery and memory.
Four fixed seeds each use 384 collocated bodies, eight initial infections,
unlimited energetic reserve, no births or unrelated mortality, and `0.2 s`
updates. Set recognition width to `0.05` so antigen/receptor match 16 gives
naive susceptibility one and remembered match 32 gives complete resistance
at double precision. Scale transmission by `N - 1` and the production
lifetime burden for measured `R0 = 2`. Compare pooled final susceptible
fraction with the same final-size equation at initial susceptible fraction
`376/384`; tolerance is `0.08` in absolute population fraction to include
finite-population epidemic variation. This test exercises the production
contact path under a deliberately homogeneous SIR boundary condition.

## 2. Two-receptor mutation-selection microcosm

Question: does the unrestricted antigen space favor narrow host specialists
that can sustain the requested frequency-dependent receptor chase?

Setup: two heritable host types with duplicated zero or all-one receptors,
equal investment `0.2`; initial type-A fraction `0.8`. Start 512 pathogens
at antigen all-one, fixed virulence and transmissibility. For 2,000 infection
generations, select parental pathogen lineages by lifetime successful-contact
opportunity from the production recognition, integrated load and transmission
functions, then apply the production antigen mutation function. Update host
fractions by differential disease pressure followed by replacement from
survivors. No target frequencies or oscillatory forcing are supplied.

Prediction: antigens with intermediate Hamming weights evade both host types.
An antigen equal to one receptor has mean naive susceptibility about `0.473`
across the two types. `0xAAAAAAAA` matches 16 bits to both and has mean
susceptibility about `0.913`. Its within-host clearance is also lower than
the recognized specialist's. Therefore broadly evasive generalists should
dominate; persistent specialist chase is not a necessary consequence of this
model. The tool reports host-frequency range, standard deviation and
crossings after generation 500, plus final generalist fraction. Those values
are observations, never a passing assertion for a Red Queen claim.

The matching sign also matters: pathogen selection favors *avoiding*
recognition by the common receptor. Positive antigen/receptor matching means
resistance here, unlike matching-alleles models where matching enables
infection. A reported chase must use escape compatibility, not raw sequence
similarity.

## 3. Virulence mutation-selection microcosm

Question: does the proposed trade-off select the same intermediate virulence
from low and high starts, and does this depend on host energy?

Setup: naive identical hosts as in the SIR control, fixed antigen and `b = 1`,
production recovery and energetic contact-source eligibility, no feeding or
unrelated deaths. As in `DiseaseSystem`, a host transmits only when it has
positive energy after the update, so the terminal depleted interval supplies
no contact exposure even if its load is below the disease-death threshold.
For available-energy budgets 2, 10 and 60, integrate every `v = 0, .001, ...,
1` at the production six-tick cadence (`0.1 s`) to obtain lifetime transmission
opportunity. Select 512
pathogen lineages by that opportunity, apply production Gaussian virulence
mutation, and run 2,000 infection generations from both `v = 0.05` and
`v = 0.95`. Report the fitness-grid optimum and the mean over the final 200
generations.

Prediction: when the energy budget is sufficient to survive every virulence,
infectious duration and load are independent of `v`, and

`d beta/dv = 1.2 b 0.2/(v + 0.2)^2 > 0`.

Consequently selection favors maximal virulence in well-fed hosts. Intermediate
virulence is possible only where energetic mortality truncates transmission
sufficiently; it is a contingent ecological outcome. Agreement of low and
high starts at an interior mean would support a local mutation-selection
equilibrium for that budget, not a universal optimum or a product-world
claim. Boundary selection in the large-budget control falsifies the stronger
claim that this trade-off by itself guarantees intermediate virulence.

## Implications for the production claim

The narrow scientifically motivated additions to consider next are a host
entry/binding compatibility constraint that makes broader immune escape pay
a transmission cost, and measured intrinsic mortality or energetic damage
that actually shortens the infectious lifetime. These must be mechanisms,
not an imposed fitness optimum or scripted allele oscillation. Sexual
advantage and immune diversity above a neutral baseline require explicit
paired ecological experiments after those mechanisms are justified.

## Cadence and scope of exactness

Exact within-host integration means the same fixed recognition/investment
history has the same load and heat under small or accumulated steps. It does
not make the full contact/reproduction system independent of cadence.
Contacts use current frame positions as the representative geometry for the
accumulated interval; source eligibility is evaluated after the update and
omits the interval in which energy becomes zero. Infections created by
feeding, birth or introduction have no sub-cadence exposure timestamp, so
their first disease update can advance by up to one whole disease interval
more than their physical age. These are bounded numerical choices at the
default `0.1 s` interval, not evidence of exact event timing or whole-world
step-size consistency.

## Measured results

The built production-kernel executable produced
`analysis/codex_parasites/microcosms.json`. The renewal SIR control measured
`R0 = 2`, integrated load `4.5051667943 s`, recovery `20.3651971382 s`, and
final susceptible fraction `0.202845900403`, against final-size prediction
`0.202845900403`; absolute error `1.35e-13` (tolerance `0.001`). The exact
identity is expected for this homogeneous renewal boundary; the separate
actual ECS contact test provides the independent contact-path check.

The actual ECS SIR test pooled four fixed-seed, 384-host epidemics. Final
susceptible fraction was `0.214844`, against prediction `0.196189`;
absolute difference `0.0186543`, below the preregistered `0.08` tolerance.
All infected hosts recovered, no disease deaths occurred, and no host was
reinfected under the control's steep acquired recognition.

In the receptor-selection assay, final host-A frequency was `0.487911`,
compared with initial `0.8`. After generation 500 its range was
`0.487911–0.513126`, standard deviation `0.006367`, with nine crossings of
frequency `0.5`. Every final pathogen was a generalist (both receptor matches
below 24). Measured mean naive susceptibility was `0.913273` for the
alternating-bit generalist versus `0.473361` for an endpoint specialist.
Small fluctuations around equal host frequencies occurred, but this is
not evidence for sustained specialist tracking or diversity above a neutral
baseline. A neutral baseline and sexual/asexual comparison were not run.

Virulence mutation-selection results (mean over final 200 generations):

| Available host energy | Fitness-grid optimum v | Mean from v=0.05 | Mean from v=0.95 |
| --- | --- | --- | --- |
| 2 | 0.074 | 0.115687 | 0.114891 |
| 10 | 0.370 | 0.368864 | 0.367476 |
| 60 | 1.000 | 0.917757 | 0.922803 |

The low/high starts converge closely at each budget. The first two controls
support an energy-dependent interior mutation-selection equilibrium. The
well-funded control selects the boundary; its mean below one is mutation
pressure around that boundary, not an interior transmission optimum. The
trade-off therefore permits the requested intermediate outcome under energy
limitation but does not guarantee it in the product ecosystem.
