You are Astra, reviewing for the evolution sandbox at `/home/karolito/evolution`. Read `AGENTS.md`
and `goals/advisors/2026-11-13_scent_v1_spec.md`; the spec reflects your earlier review. You are
read-only: do not edit files or run builds or simulations. Reading code and git history is fine.
Answer in under 900 words.

## 1. Review the phase A code

The commit is `a7b89fd`; see `git show a7b89fd`. It covers ground trails, the meat-intake
record, `ScentSystem` and its tests. Look for:
- determinism holes;
- impure reads;
- ledger errors;
- edge cases: the segment walk, off-map positions, the first-tick publish of `ScentFieldsView`;
- anything that will hurt phases B and C.

Give concrete file:line findings, most severe first.

## 2. A finding that changes phase C

This is new data, from ZCjF seeds 8-14 at 20 min, with the `[search]` log from commit `1bf3dba`.
Carnivores whose prey-in-sight time did not grow over a 30 s window moved a net median of
**0.1-2 m in those 30 s**, and 80-100% of them moved less than 10 m. They stand still. Predators
die of starvation (477) far more than of old age (28).

Facts from the code:
- The founder hunting prior steers only from the pursuit vector (inputs 13 and 14,
  `genome_storage.cpp:198-203`), so with no prey in view nothing drives a predator to move.
- Founders do steer toward distant plant food (inputs 152 and 153), with the same wiring for
  both diets.
- Movement costs energy. Standing still may be either an evolved energy-saving strategy or
  plain absence of drive.

Questions:
- **(a)** Which is it, and what is the cheapest measurement that tells them apart? Note: the
  founders already stand still at minute 1.
- **(b)** Design the "search drive" for the seeded founder treatment so that it is an initial
  condition, not a script. It must be evolvable, cost energy through normal movement, and not
  be an engine rule. Should it depend on hunger, on time since prey was last seen (needs a
  memory input?), or should it be an intrinsic exploration/noise term? Give weights or
  structure concretely in terms of brain inputs and outputs.
- **(c)** Without a search drive, phase B and C scent alone cannot help. Should the order
  change? For example, ship the search drive first and measure it alone (one A/B), then scent.
- **(d)** Codex's A0 model (`analysis/scent_v1/RESULTS.md`) found that ground (units/m²) and air
  (units/m³) need separate receptor calibrations. Agree or disagree, and what should the phase C
  receptor constants be per medium?
