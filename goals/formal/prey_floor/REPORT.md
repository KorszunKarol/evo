# Can predators wipe out the last herbivores?

**Yes, in the physical contact model.** A full-reserve predator with the measured pair-1 body can kill a stationary, visible 40 HP adult already in reach in under 2.22 s. Four hits cost the hunter less than 0.22 EU in basal upkeep before any meal. The same construction with ten hunters and groups of four or five accessible prey clears 43 prey in under 14 s. It assumes continued contact and no minimum prey spacing. Global head count alone gives no demographic refuge. [Construction and transient theorem](PROOF.md)

**What density can geometry certify?** Suppose each minute starts with an independent Poisson cohort, prey have uniform initial positions and independent reflected motion up to 12 m/s, and the hunter first learns of a prey within a disk of radius R or on contact. Below the following mean counts on 25,600 m², every policy runs an energy deficit in the long-run rate calculation. We allow 102.24 EU per kill for a 71 EU adult prey with a full gut and paid tissue.

| Information available | Herbivore-sized hunter | Large hunter |
|---|---:|---:|
| Contact alone, at each body's own reach | 0.887 | 0.407 |
| 8 m detection | 0.164 | 0.125 |
| 20 or 64 m detection | 0.075 | 0.057 |

At 8 m even a stationary hunter has an encounter ceiling of 0.458 potential kills per predator-minute per mean prey. That is 29 times the measured attack coefficient of 0.016. At 20 m the ceiling reaches the entire once-per-minute supply. Historical income of 17.5 EU per kill and loss of 12 EU/min give a measured break-even near **43 prey** (reported range 25–95). The proof gives a necessary density. It permits a large gap between sighting, killing and collecting the carcass. [Calculation](numbers.py) · [Historical estimate](../../arbiter/2026-11-12_radius_and_starvation.ruling.md)

**What changes the result?** The conditional threshold depends on how quickly new victims become available and how much the hunter can infer about unseen prey. At 8 m, changing the refresh from 60 to 900 s raises the two certificates to 1.127 and 0.855. Holding prey stationary at 60 s gives 1.028 and 0.644. Predictable prey clusters or long-range scent invalidate the uniform hidden-prey calculation. Quantified cover, escape, meal loss or local spacing could tighten a bound. The reserve and cooldown calculation allows all 43 removals at every tested cohort size from 10 to 50. Actual births, locations and injuries decide a particular hunt. The sub-animal result meets the prompt's stopping condition for a paper proof. [Assumptions and code references](FORMULATION.md)
