# Brain Research Ledger (`AffinityBrain` + Formal Theory)

Persistent record of verified theorems, empirical milestones, and falsified hypotheses (Cogentic-style state persistence across sessions).

## 1. Machine-Checked Lean 4 Theorems (`leanprover/lean4:v4.19.0`, 0 errors, 0 `sorry`)
- [AffinityTheory.lean](file:///home/karolito/evolution/analysis/brain_formal/AffinityTheory.lean)
  - `curlAff_reflect_invariant` & `cross_parity_curl_breaks_symmetry`: $\mathbf{J} \in \mathfrak{so}(D_+) \oplus \mathfrak{so}(D_-)$ is the **unique maximal $Z_2$-equivariant curl Lie subalgebra** for developmental affinity wiring $\mathbf{A} = \mathbf{I} + \mathbf{J}$.
  - `zero_curl_self_dual_symmetric` & `curl_unlocks_skew_oscillator`: $J=0$ forces symmetric self-dual motifs (real spectra); 1 skew scalar $\omega \ne 0$ unlocks strict skew-symmetric oscillators $W_{ab} = -W_{ba} = \omega$ ($\lambda = 1 \pm \omega i$).
  - `rollout_equivariant`: Exact $n$-step $Z_2$ equivariance of coupled CTRNN + neuromodulation + 3-factor plasticity + ATP channels.
  - `crossover_preserves_bilateral` & `asymmetric_decay_preserves_open`: Pair-aligned crossover and asymmetric L1 shrinkage (`in_tx`/`hid_tx`/`hid_rx` only, `out_rx` preserved) keep symmetry and open motor receptors invariant.
  - `atp_step_in_unit_interval`, `atp_energy_conserved`, `atp_habituation_monotone`, `atp_starvation_triage_monotone`: CFL invariance $a_c \in [0, 1]$, exact energy conservation, strict habituation and starvation triage monotonicity.
  - `ctrnn_rollout_bounded`: Global non-explosion $|x(n)| \le 1$ for all $n \ge 0$ under arbitrary curl $\mathbf{J}$ when $|\phi(u)| \le 1$.
- [DendriticTensor.lean](file:///home/karolito/evolution/analysis/brain_formal/DendriticTensor.lean)
  - `sqDist_reflect_invariant`, `halfPerim_reflect_invariant`, `geodesic_gating_zero_overhead`, `dendritic3_antipodal_equivariant`, `dendritic3_forbidden_sym_to_anti_zero`: Proved Antipodal Pole Law fixes $Z_2$ symmetry for 3-site Euclidean half-perimeter gating (but see Falsified Hypothesis #3 below!).
- [AstraInvariants.lean](file:///home/karolito/evolution/analysis/brain_formal/AstraInvariants.lean)
  - `probe_l1_pseudometric`: Exact pseudometric (zero-self, nonnegativity, symmetry, triangle inequality) for 64-byte cached behavioral signatures.
  - `median3_neg` & `median3_majority_interval`: Exact $Z_2$ oddness and majority-interval certificate for 3-tap bilateral contrast median (from OpenAI `prices.tex`).
  - `branch_turn_reflect_neg`: Exact $Z_2$ antisymmetry of Astra's zero-plateau anatomical parity-basis dendritic turn branch.
  - `trace_box_invariant` & `feedback_negates_trace`: Exact convex box invariance ($e' \in [0,1]$, $v' \in [-1,1]$) and feedback-reversal sign inversion for T3 even-presence / odd-expression traces.
- [SchurMemory.lean](file:///home/karolito/evolution/analysis/brain_schur/SchurMemory.lean) *(GPT-6.2 Astra, `codex-main`)*
  - Exact $Z_2$ reflection equivariance for **arbitrary** parity-preserving block-diagonal $A = I + M$ (symmetric + skew + strictly upper-triangular nonnormal $N$, no skew restriction).
  - Exact closed-form $n$-step discrete Jordan transient amplification $n(ak)(1-a)^{n-1}$ for $n \ge 1$ while eigenvalues stay strictly inside the unit circle ($|1-a| < 1$).
- **Behavioral Hankel Memory Baseline ([hankel_memory.py](file:///home/karolito/evolution/analysis/brain_schur/hankel_memory.py)):**
  - Fixtures: stateless `1.000` (contrast `0`), leaky integrator `1.771` (`0.456`), 2-state Schur delay `1.998` (`0.483`).
  - Real Stage 3C cohort (`100` sampled `AffinityBrain`s): **`43%` exhibit nonzero internal temporal memory** (max `eff_rank = 1.403`, max `contrast = 0.140`).
- **Exact Soft-Threshold Neutral Hidden-Pair Duplication Law:**
  - Divide compiled outgoing contribution *after* soft-thresholding by per-pair `uint8` multiplicity $m_i$: $w_{j,i} = T_\theta(r_{j,i}) g_c / m_i$ (cloning sets $m_{k_a} = m_{k_b} = 2 m_k$ for exact zero-shock neural synchronization at birth).

## 2. Verified C++20 Milestones (`t3/brain-evolvability-tier2`, HEAD `4849765`)
- **Tier-2 Locked Real-C++ Scent Arena (`24771c4`):** `6/6` pass at 20 min (mean `min_side = 0.880`, legacy `0/6` at `0.476`), `+42%` births over frozen (`0.000` frozen control), `1.68 µs/entity` (`16×` faster than legacy `27.0 µs`), `3.6 KB` genomes (`57×` smaller), `161` links (down from `18,600`), exact bitwise 1-vs-4 worker determinism (`70d37b6`).
- **Full-Ecosystem 6-Seed × 3-Min OEE Screen (`4849765`, [oee_ab_6seeds_s4a.json](file:///home/karolito/evolution/analysis/brain_benchmark/oee_ab_6seeds_s4a.json)):**
  - `6/6` dual-guild coexistence (herbivores `249.0` vs Legacy `250.7`; carnivores `18.7` vs `32.0`),
  - Species **`11.83`** (Legacy `11.17`), Shannon **`1.797`** (Legacy `2.110`),
  - Brain connections **`149`** vs **`11,369`** (`76×` leaner),
  - Wall time **`61.0 s`** vs **`147.5 s`** (`2.42×` faster),
  - `sim_tests`: **489/490 pass** (only known pre-existing `ReproductionDeterminism` failure), Tier-2 frozen `0.000`, Tier-2 evolving `0.78`.
- **8-Seed Python Microcosm Ablation ([curl_atp_ablation_8seeds.json](file:///home/karolito/evolution/analysis/brain_benchmark/curl_atp_ablation_8seeds.json)):**
  - `E_curl` ($\mathfrak{so}(3)\oplus\mathfrak{so}(3)$, 0 ns overhead): T1 `8/8` (`0.910`), T5 burst `0.542 → 0.885` (`+63%`), T5 gain `-0.23 → +2.31`.
  - `E_atp`: T1 `8/8` (`0.996`), T5 gain `+2.31`, T5 burst `0.771`.

## 3. Falsified Hypotheses & Mathematical Traps Caught (Do Not Repeat!)
1. **L1 decay on `out_rx` (Stage 3A):** Eroded founder's free `Turn` receptors (`1.30 → 0.59`), hurting discovery. Fix: decay `in_tx`, `hid_tx`, `hid_rx` only.
2. **Diluted hemifield vision pooling `sum * 2 / n_rays` (Stage 3B → 3C):** Crushed a single visible prey/plant ray by `8×` (`0.60 → 0.07`), starving carnivores (`0/6`). Fix: exact-mirror max-salience pooling (`hemifield_vision.h`).
3. **Euclidean 3-site half-perimeter developmental wiring (`DendriticTensor` critique by GPT-6.2 Astra):** Despite passing exact $Z_2$ symmetry via Antipodal Poles and 1.00 XOR oracle, rationalizing $d_- - d_+$ cancels context-site distance and creates an **$O(\epsilon^3)$ evolutionary dead zone** at zero-initialized sites (`9.88e-7` at $\epsilon=0.01$). Replacement if pursuing 3-body gating: direct anatomical parity-basis branches $Y_{\text{turn}} = \sum S_d(b_d + \sum h_{jd} m_j + v_d)$.
4. **Naive active-support distance threshold `0.15` (Stage 4A):** Scored fresh founders `0.69` apart due to sub-threshold interneuron init noise `~0.20`. Fix: threshold `0.50` near the `0.52` wiring threshold (founders `0.125`, herb-vs-carn `0.53`, 20-gen lineages `0.97`).
5. **Stacking `E_curl + E_atp` blindly (`curl_atp_ablation_8seeds.json`):** Negative T5 interaction (`I = -0.52`), confounded by 3-tick reset probe + unmatched RNG + continuous-time Hopf condition $L(a) = (1-\alpha+\alpha sag)^2 + (\alpha sa\omega)^2$. Requires Astra's ATP-clamp & RNG-matched discriminator before combining.
6. **Raw 3-min ecosystem curl prevalence (`94%` non-zero, Stage 4A):** Matches neutral drift (`98%` predicted at ~3 generations); selection on curl requires a 10–30 min same-seed curl-on vs curl-off control.

## 4. Open High-Leverage Next Actions
1. **Merge `t3/brain-evolvability-tier2` (`4849765`) → `master`** (preserving `master`'s dirty `CMakeLists.txt` & `predation_arena.cpp`), wire `ProductRuntime` async `inspect_brain()` + live Godot 4.4 brain inspector, and build/verify Windows GDExtension (`C:\dev\evolution-look\build_ext.bat` with zero overlapping WSL jobs).
2. **Optional speciation upgrade:** Replace coordinate distance with Astra's **64-byte cached behavioral signature `d(A, B)`** (`< 50 ns`, 100% gauge/architecture-invariant across `MLP`/`NEAT`/`EvoRnn`/`Affinity`).
3. **Longer-horizon ecology (10–30 min OEE):** Run same-seed curl-on vs curl-off A/B + Astra's 3-coordinate offline OEE metric (ecological differentiation $I(C;Z\mid E)$ + archive convex-hull novelty $N_t$ + Hodge cycling residual).
