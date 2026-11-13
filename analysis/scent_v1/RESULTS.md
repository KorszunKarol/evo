# Scent v1 constants

## Predictions (written before running the model)

At prey speed 1.03 m/s, a 20–40 s ground half-life gives a **half-decay**
length of 20.6–41.2 m, not a detection cutoff. Fresh axial trail loading is
approximately 0.107/1.03 = 0.104 units/m². A cutoff near 30 m needs a floor
of order 0.04–0.06 in these units. A 1 m-deep air slab at 40 m should be
orders of magnitude weaker, roughly 0.0001–0.001 units/m³. Therefore a
single numerical receptor floor likely requires a centimetre-scale effective
mixing depth, or separate ground/air calibration; the model will distinguish
these alternatives without changing the equations.

At U=1, dx=4, dt=0.1, donor-cell longitudinal numerical diffusivity is
1.95 m²/s. It does not add crosswind spreading for axis-aligned wind;
subtracting it from an isotropic physical K cannot correct both axes.
A few m²/s explicit K should give widths of order 10–25 m at 10–30 m.
Across a 0.3 m nose baseline, off-axis receptor differences should be small
(order 0.001–0.01) and exactly zero on a symmetric centreline. Logarithmic
responses will still fade near the floor. A 2 m grid should expose source
smearing and longitudinal diffusion errors.

Fit the air floor to the 40 m centreline and signal emission to the 25 m
centreline; linearity makes the latter a direct ratio, not a sweep. Choose
ground half-life within 20–40 s and show whether the shared floor can meet
20–40 m. Define detection as positive receptor response, and also report a
practical response threshold r≥0.01. Reject a claimed common calibration if
it only works by silently normalising ground values. Signal cost must use
the measured basal rate, not 0.107 EU/s total dissipation.

## Recommended constants

**Conditional calibration:** meets the distances at mean mass, plant-share=1,
acuity=0.5. H is a calibration device; resolve the units issue before interpreting
it physically.

| Constant | Value | Reason |
|---|---:|---|
| q0 | 0.0537799 units/(kg·s) | 0.1073295 units/s divided by cohort mean mass. |
| T_g | 20 s | Keeps founder-acuity trail cutoffs approximately 23–39 m. |
| H | 0.0269074 m | Solves the shared-floor air cutoff at 40 m. |
| K, explicit physical coefficient | 2.05 m²/s | Nominal longitudinal budget 4 minus K_num=1.95; resolves a roughly 12 m-wide near plume. |
| λ_a | 0.0346574 s⁻¹ | Effective vertical-loss half-life 20 s. |
| c_floor | 0.0322919 | Solves the bilinear, two-nostril trail cutoff at 30 m. |
| c_half | 0.0322919 | Makes excess concentration comparable to the floor responsive. |
| c_sat | 0.322919 | Tenfold response span above the floor; caps near-source response. |
| q_sig | 0.0530806 units/s | Linear source scaling solves the 25 m cutoff. |
| c_sig | 0.00921824 EU/s | 10% of measured basal 0.0921824 EU/s, per signal channel. |

Use **c_floor0=0.0538198** in `c_floor0·(1−0.8·acuity)`.
Mass: **1.99572 kg**, mean of 151 prey cached masses from three SHA256-verified
cohorts; range 0.5–5.88453 kg. Speeds: 1.02745 and 3.65341 m/s.

## Detection distances

Detection: mean receptor r>0; also report r>0.01.
Air sources emit for 360 s along wind +x; centreline nostrils are ±0.15 m.
Ground is a straight axial walker
after 120 s, 1 m cells, length-weighted deposition at 1/60 s, no diffusion.

| Case | r>0, m | r>0.01, m |
|---|---:|---:|
| Ground trail | 29.99 | 29.28 |
| Resting prey, U=0.5 | 30.17 | 29.82 |
| Resting prey, U=1 | 39.99 | 39.49 |
| Resting prey, U=2 | 51.04 | 50.17 |
| Full S1 or S2, U=1 | 24.99 | 24.49 |

At acuity 0.3–0.7: ground 22.99–39.19 m, U=1 air 34.75–47.39 m,
signal 20.54–31.31 m. These are mean-mass predictions, not guarantees for
every founder. With diet share=0.5, ground falls to 9.44 m and air to 25.22 m.

## Nostrils and grid check

Width is crosswind concentration FWHM; σ is its second-moment width including
bilinear interpolation. K stays 2.05 under refinement, without retuning.
Responses use y=σ/2, heading upwind at predator speed, Δt over 0.1 s.
A stationary receptor has Δt=0.

| Downwind, m | FWHM 4 m / 2 m grid, m | σ, 4 m grid | Mean r | L−R | Δt |
|---|---:|---:|---:|---:|---:|
| 10 | 11.71 / 13.17 | 7.57 | .5204 | .01646 | .00622 |
| 20 | 17.74 / 19.01 | 9.50 | .3030 | .01133 | .00599 |
| 30 | 22.12 / 23.45 | 11.06 | .1067 | .00854 | .00615 |

**Usable noiseless cue, conditional on position and heading.**
Centreline L−R=0; centreline r=.6834/.4035/.1911 and
Δt=.01185/.00749/.00731. At y=σ, L−R=.02762/.01597/**0**:
the 30 m flank is below the floor. The 2 m grid gives y=σ/2
L−R=.01428/.00974/.00676; subcell gradients remain grid-dependent.
Its air cutoff is 39.63 m, versus 39.99 m at 4 m.

Ground centreline r=.2813/.1407/0 at 10/20/30 m; L−R=0,
Δt=.00373/.00373/0 for a predator catching the moving walker.
Full signal centreline r=.3898/.1098/0, L−R=0,
Δt=.01185/.00749/0. More off-axis values are in `measurements.json`.

## Disagreements and validation

Ground loading has units/m², air c has units/m³: a common floor lacks a
conversion. Choosing H=1 m and scaling the air receptor constants accordingly
needs floor=0.000868891; applying that number to ground gives a **137 m**
analytic trail cutoff. Prefer separate medium calibration if H must describe
a plausible near-ground slab. Half-decay length alone never specifies detection.

K_num is directional: at U=1 it is 1.95 longitudinally and zero crosswind.
Subtracting it from isotropic K does not recover isotropic physical spreading.
The individual CFL limits also need the joint positivity condition
`U·dt/dx + 4K·dt/dx² ≤ 1` for this unsplit stencil. Normalisation does not
preserve gradients near the floor. Both full signals together cost 20% basal.

Run `python3 analysis/scent_v1/model_v1.py`. Runtime ≈2 s; deterministic.
Assertions cover receptor endpoints, bilinear interpolation, exact ground
integration (0.029% deposition-cadence error), positivity, symmetry, and tracer
closure (air residual <6×10⁻¹² units). Half-dt changes the air cutoff by 0.01 m.
At 10–40 m, 4 m centreline concentrations differ from the isotropic continuum
solution by 1.3–3.9%. Source centres align across grids; domains span 160 m,
with zero exterior concentration and booked advective/diffusive outflow.
