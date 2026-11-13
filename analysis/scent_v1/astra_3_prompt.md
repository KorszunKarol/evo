You are Astra, designing for `/home/karolito/evolution`. Read `AGENTS.md`. You are read-only:
do not edit files, build or run anything. Read the code you need.

## Context

Scent v1 is built (commits a7b89fd to fbe379a; spec `goals/advisors/2026-11-13_scent_v1_spec.md`).
In a 7-seed screen, seeded scent doubled predators' prey-in-sight share (0.117 -> 0.259) and
raised kills per predator-minute 51%, but predators overshoot: on two seeds they ate the
herbivores down to about 25, then crashed. All advisors agreed that the next mechanisms are:
- **D. Carcasses.** Opus is implementing these now: a death leaves a carcass holding the
  residual energy, which decays, smells of meat, and is eaten at a finite bite rate
  (handling time), replacing the instant kill payout.
- **E. Paid bodies.** Today body growth costs nothing (`lifecycle_update_system.cpp:38-43`),
  a corpse carries no energy beyond the tank, and evolved predator adult capacity reaches
  200-640 EU against 71 for herbivores.

## Task: an implementation spec for E, at most 1000 words

Ground it in the actual code. Name the files and functions to change: growth, energy
capacity, `phenotype_builder`, `lifecycle_update_system`, metabolism, the energy economy
and audit, reproduction child cost, and death settlement into a carcass.

Cover:
1. **State.** Separate structural tissue (biomass) from the energy reserve. Decide whether
   capacity stays mass-proportional.
2. **Growth.** It consumes reserve at a construction efficiency, with the loss booked as
   heat. Offspring start with tissue funded by the parents. Founders' tissue is an explicit
   endowment.
3. **Maintenance.** Does tissue cost basal upkeep? How does that relate to the current
   basal rate, so the energy budget does not silently double?
4. **Death.** Carcass energy = reserve + tissue × an energy density. Give a recommended
   value with a reason.
5. **The overshoot link.** Give a short quantitative argument, from the numbers above, for
   whether paid bodies damp predator overshoot: slower predator numeric response, lower
   births per kill.
6. **Phasing.** Steps that each keep scent-off/E-off checkpoints byte-identical behind a
   switch (`EVOL_PAID_BODIES`). Tests that run in seconds. One prediction per step.
7. **Risks.** Population collapse from costlier juveniles, an audit break, and interaction
   with carcasses.

Be concrete: numbers, formulas, file:line.
