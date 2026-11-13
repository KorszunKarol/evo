**Phase A needs corrections before it becomes the foundation for sensing.** I reviewed `a7b89fd`, excluding concurrent working-tree edits. No files changed; no builds or simulations run. Line references below refer to that commit.

1. **P1 — Scent-off digest compatibility is broken.** [state_digest.cpp:455](/home/karolito/evolution/sim/src/state_digest.cpp:455) unconditionally adds `MeatIntakeComponent`. `digest_pool` hashes even absent components, including their name and presence bits. “Identical except the empty pool” does not satisfy byte-identical digests. Gate this digest entry on scent being enabled.

2. **P1 — Deposit ordering violates the determinism contract.** [scent_system.cpp:43](/home/karolito/evolution/sim/src/scent_system.cpp:43) deposits directly in EnTT storage order, not ascending stable-ID order. Overlapping deposits therefore depend on storage order through floating-point addition. The reported worker comparison does not establish independence from insertion/restoration order. Collect and sort emitters.

3. **P1 — Trails can describe movement that never happened.** [scent_system.cpp:57](/home/karolito/evolution/sim/src/scent_system.cpp:57) reconstructs the previous position from final velocity. Physics applies positional corrections and boundary velocity changes after integration ([physics_system.cpp:144](/home/karolito/evolution/sim/src/physics_system.cpp:144)). Save the actual previous position. Also, lines 46–49 check only endpoint water depth and never ground contact: airborne animals deposit, and shoreline crossings deposit or suppress the whole segment.

4. **P2 — First-tick meals disappear from scent history.** [scent_system.cpp:36](/home/karolito/evolution/sim/src/scent_system.cpp:36) publishes the view during Physics, after Feeding. Consequently, [feeding_system.cpp:947](/home/karolito/evolution/sim/src/environment/feeding_system.cpp:947) skips a first-tick kill’s intake record. Publish during setup, before any sensing/feeding, and rebuild the handle on restoration.

5. **P2 — Off-map segments manufacture boundary trails.** [scent_field.cpp:62](/home/karolito/evolution/sim/src/environment/scent_field.cpp:62) and line 86 clamp every outside contribution onto edge cells. Clip the segment and explicitly account for excluded emission. Validate finite, representable coordinates before integer conversion; otherwise NaN/huge inputs can cause undefined conversion or enormous walks. Ordinary corner ties merely produce a zero-length iteration; I see no inherent corner double-counting.

6. **P2 — Receptor units are wrong when cell size changes.** [scent_field.cpp:30](/home/karolito/evolution/sim/src/environment/scent_field.cpp:30) returns amount per cell, whereas phase C expects units/m². Divide sensory samples by cell area; retain amounts for the stock ledger. The default 1 m grid hides this mismatch.

Reads of the grid and meat record are pure. Retained `transferable` energy is the correct meat-history increment, without another biological-energy debit. However, defining decay as `deposited−stock` is not an independent conservation audit; the analytic-deposit test is useful but should be supplemented with mixed-channel writes, boundary cases and system integration. Overlay and save/reload gates remain unproved by this commit.

**(a)** The minute-one observation strongly implicates founder control, but does not prove an adaptive energy-saving strategy. Also, **net displacement is not distance travelled**: circling can produce the same result.

Cheapest discriminator: evaluate stored, unevolved founder brains with identical no-prey inputs at low/high hunger; record each module’s output and final decoded throttle/brake. Pair that with first-minute path length and movement expenditure. Low commands identify missing/cancelled drive; substantial commands with little travel identify actuation/obstruction. Claiming evolution requires a founder-versus-descendant comparison under matched inputs.

Inspect the hidden MLP specifically: [genome_storage.cpp:255](/home/karolito/evolution/sim/src/genetics/genome_storage.cpp:255) seeds a −1.8 pursuit-channel bias, later connected positively to forward output at line 303. No prey can therefore induce negative forward output, not neutrality.

**(b)** Start with **hunger-driven forward exploration**, without a timer or runtime noise. Seed a mutable connection from input **1** to output **0**, targeting the no-cue response:

\[
o_0=\tanh(0.549306\,i_1).
\]

That gives half-scale forward output at maximum hunger. In a direct tanh network, the weight is **+0.549306**; preserve pursuit weights **13→0: +3**, **14→1: +6**. For hidden networks, use an independent hunger path and separate the biased attack detector from locomotion; verify the effective response after module blending.

This is a proposed initialization, not an optimized speed. It remains inherited, mutable and normally charged for movement. No hard “prey absent” gate is needed initially. Avoid output 9’s existing scripted exploration machinery. Keep plant-navigation wiring unchanged in the first comparison to avoid confounding treatments.

**(c)** Move this small search treatment ahead of B/C’s behavioral evaluation: one same-seed search-off/on comparison, scent off. Predict increased path length and encounter rate; record retained intake minus additional movement expenditure. Then compare scent masked/unmasked with identical search priors.

“Without search, scent cannot help” is too strong: an advected plume can reach a stationary predator. Search nevertheless deserves an isolated measurement first.

**(d)** Agree. With **H=1 m**, preserve A0’s responses by multiplying *all* air receptor constants by **0.0269074**:

| Medium | `c_floor0` | `c_half` | `c_sat` |
|---|---:|---:|---:|
| Ground, units/m² | 0.0538198 | 0.0322919 | 0.322919 |
| Air, units/m³ | 0.00144815 | 0.000868891 | 0.00868891 |

Apply acuity scaling only to `c_floor0`. These retain A0’s conditional calibration; they do not guarantee detection across masses, diet shares or plume geometries.

