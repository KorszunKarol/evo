# Codex task A0: choose scent v1 constants with a model (Python only)

Repository: `/home/karolito/evolution`. Read `AGENTS.md`, then
`goals/advisors/2026-11-13_scent_v1_spec.md`, which is the spec you are serving. Start from Codex's
earlier model in `analysis/codex_scent/` (`REPORT.md`, `model.py`, `inputs.json`).

Do not touch C++, the build tree, or any running simulation. Work only in `analysis/scent_v1/`.
Python with numpy and scipy is fine. Everything must run in under 2 minutes in total.

## Question

What values should the scent v1 constants take, so that:
- a ground trail behind a walking prey is detectable 20-40 m back;
- an airborne plume from a resting prey is detectable 30-50 m downwind at a wind of 1 m/s;
- a full-output signal (S1/S2) is detectable 20-30 m downwind and costs about 10% of a prey's
  basal rate?

The measured gap these must bridge: in predator crashes, the predator's nearest herbivore is
20-47 m away.

## The model to build (follow the spec's equations exactly)

**Ground trail:**
- 1 m cells; deposit along the movement segment at `q0 · mass · share` units/s;
- exponential decay with half-life `T_g`, no diffusion.

**Air:**
- 4 m cells; `q` per ground area, fixed mixing depth `H`, concentration `c = q/H`;
- donor-cell upwind advection with uniform wind `U`, explicit diffusion `K`, decay `λ_a`;
- outflow boundaries.

**Receptor:**

```
r = clamp(log(1 + max(0, c − c_floor)/c_half) / log(1 + c_sat/c_half), 0, 1)
```

Two nostrils ±0.15 m sideways, bilinear sampling. Report the left/right difference and the
temporal difference as well as `r`.

**Inputs from `analysis/codex_scent/inputs.json`:**
- prey mean speed 1.03 m/s, predator 3.65 m/s;
- prey dissipation 0.107 EU/s;
- founder prey mass: take it from the cohort data if present; otherwise say which value you used.

## Deliverables in `analysis/scent_v1/`

1. `model_v1.py`. Must be reproducible and seeded where random.
2. `RESULTS.md`, with:
   - **Recommended constants:** `q0`, `T_g`, `H`, `K` (physical, after subtracting the donor-cell
     numerical diffusion `K_num = U dx/2 (1 − U dt/dx)`), `λ_a`, `c_floor`, `c_half`, `c_sat`,
     `q_sig`, `c_sig`. Each comes with a reason.
   - **Detection distances under those constants:**
     - trail behind a walker;
     - plume from a resting animal at U = 0.5, 1, 2 m/s;
     - signal at full output.
   - **The left/right difference at 10, 20 and 30 m from the source, against plume width.** Is
     the gradient usable at nostril spacing on a 4 m grid?
   - **A grid check:** plume width at 4 m against 2 m cells.
   - **Disagreements:** anything in the spec you think is wrong, with numbers.

Before running anything, write your predictions at the top of `RESULTS.md`, with their
reasoning. Keep the report under 1000 words.
