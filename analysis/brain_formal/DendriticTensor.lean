/-
  DendriticTensor.lean — Machine-Checked Mathematical Theory of
  Euclidean Half-Perimeter 3-Body Developmental Dendritic Gating
  (Abstract primitive extracted from Euclidean Tensor Geometry, Family 379,
   adapted to Z₂-symmetric bilateral neurodynamics).

  Zero external dependencies (pure Lean 4.19.0 stdlib). Zero `sorry`.

  Key Discovery Caught & Proved by Lean 4:
    Naive single-site Euclidean half-perimeter breaks Z₂ equivariance on midline
    antisymmetric motors (Turn, P p_k = -p_k) because d(P p_i, p_k) = d(p_i, -p_k) ≠ d(p_i, p_k).
    Representing an antisymmetric motor by its antipodal poles {+p_k, -p_k} and taking
    the pole difference w₃(p_i, p_j; p_k) = gate(p_i, p_j, +p_k) - gate(p_i, p_j, -p_k):
      1. Proves EXACT Z₂ bilateral equivariance (Theorem D3A),
      2. Automatically annihilates forbidden symmetric-only -> Turn gates (Theorem D3B),
      3. Preserves zero-cost geodesic context gating C₃ = d(p_i, p_k) (Theorem D2C).
-/

import AffinityTheory

namespace DendriticTensor

open AffinityTheory

section Geometry

variable {F : Type} [OrderedField F]

local notation "z" => (OrderedField.zero : F)
local notation "o" => (OrderedField.one : F)

/-- Two in an ordered field: 1 + 1. -/
def two : F := o + o

theorem two_pos : z < (two : F) :=
  zero_lt_add_of_pos_of_nonneg OrderedField.zero_lt_one (le_of_lt OrderedField.zero_lt_one)

theorem two_ne_zero : (two : F) ≠ z :=
  (ne_of_lt two_pos).symm

theorem half_add_half (a : F) : (a + a) / two = a := by
  rw [OrderedField.div_eq_mul_inv]
  have h2a : a + a = two * a := by
    unfold two
    rw [right_distrib, OrderedField.one_mul]
  rw [h2a, OrderedField.mul_comm two a, OrderedField.mul_assoc,
      OrderedField.mul_inv_cancel two_ne_zero, mul_one]

/-- Pointwise vector negation (-v)_c = - (v_c). -/
def negVec {D : Nat} (v : Fin D → F) : Fin D → F :=
  fun c => -v c

theorem reflectVec_neg {D : Nat} (P : Fin D → Parity) (v : Fin D → F) :
    reflectVec P (negVec v) = negVec (reflectVec P v) := by
  funext c
  simp only [reflectVec, negVec, mul_neg]

/-- Squared Euclidean distance ‖u - v‖² in F^D. -/
def sqDist {D : Nat} (u v : Fin D → F) : F :=
  finSum (fun c => (u c - v c) * (u c - v c))

/--
  THEOREM D1 (Orthogonal Reflection Isometry):
  Bilateral parity reflection P = diag(±1) is an exact Euclidean isometry:
  ‖P u - P v‖² = ‖u - v‖².
-/
theorem sqDist_reflect_invariant {D : Nat} (P : Fin D → Parity) (u v : Fin D → F) :
    sqDist (reflectVec P u) (reflectVec P v) = sqDist u v := by
  unfold sqDist
  apply finSum_congr
  intro c
  simp only [reflectVec]
  rw [← mul_sub]
  let s : F := (P c).sign
  let d : F := u c - v c
  change (s * d) * (s * d) = d * d
  calc (s * d) * (s * d)
      = s * (d * (s * d)) := OrderedField.mul_assoc s d (s * d)
    _ = s * ((d * s) * d) := by rw [← OrderedField.mul_assoc d s d]
    _ = s * ((s * d) * d) := by rw [OrderedField.mul_comm d s]
    _ = s * (s * (d * d)) := by rw [OrderedField.mul_assoc s d d]
    _ = (s * s) * (d * d) := by rw [← OrderedField.mul_assoc s s (d * d)]
    _ = o * (d * d) := by rw [Parity.sign_mul_self (P c)]
    _ = d * d := OrderedField.one_mul (d * d)

/-- Abstract reflection-invariant metric on sites F^D (instantiated by Euclidean distance ‖u - v‖₂). -/
structure SymmetricMetric (D : Nat) (P : Fin D → Parity) (F : Type) [OrderedField F] where
  dist : (Fin D → F) → (Fin D → F) → F
  symm : ∀ u v, dist u v = dist v u
  triangle : ∀ u v w, dist u w ≤ dist u v + dist v w
  reflect_inv : ∀ u v, dist (reflectVec P u) (reflectVec P v) = dist u v

/--
  3-Site Convex-Hull Mean-Width / Triangle Half-Perimeter Cost (Family 379 Primitive):
  C₃(pᵢ, pⱼ, pₖ) = ½ (d(pᵢ, pⱼ) + d(pⱼ, pₖ) + d(pₖ, pᵢ)).
-/
def halfPerim {D : Nat} {P : Fin D → Parity} (M : SymmetricMetric D P F)
    (pi pj pk : Fin D → F) : F :=
  (M.dist pi pj + M.dist pj pk + M.dist pk pi) / two

/--
  THEOREM D2A (Exact Z₂ Invariance of 3-Body Half-Perimeter Cost):
  Reflecting all three sites leaves C₃ strictly unchanged.
-/
theorem halfPerim_reflect_invariant {D : Nat} {P : Fin D → Parity}
    (M : SymmetricMetric D P F) (pi pj pk : Fin D → F) :
    halfPerim M (reflectVec P pi) (reflectVec P pj) (reflectVec P pk) =
      halfPerim M pi pj pk := by
  unfold halfPerim
  rw [M.reflect_inv pi pj, M.reflect_inv pj pk, M.reflect_inv pk pi]

/--
  THEOREM D2B (Triangle-Inequality Lower Bound):
  For ANY third context site pⱼ, the 3-body gate cost is at least the 2-body edge cost:
  d(pᵢ, pₖ) ≤ C₃(pᵢ, pⱼ, pₖ).
-/
theorem halfPerim_ge_edge {D : Nat} {P : Fin D → Parity}
    (M : SymmetricMetric D P F) (pi pj pk : Fin D → F) :
    M.dist pi pk ≤ halfPerim M pi pj pk := by
  unfold halfPerim
  have htri : M.dist pi pk ≤ M.dist pi pj + M.dist pj pk := M.triangle pi pj pk
  have hsum : M.dist pi pk + M.dist pi pk ≤ M.dist pi pj + M.dist pj pk + M.dist pk pi := by
    rw [M.symm pk pi]
    exact add_le_add_right htri (M.dist pi pk)
  have hinv_pos : z ≤ o / two := le_of_lt (inv_pos two_pos)
  have hdiv := mul_le_mul_of_nonneg_right hsum hinv_pos
  rw [← OrderedField.div_eq_mul_inv, ← OrderedField.div_eq_mul_inv, half_add_half] at hdiv
  exact hdiv

/--
  THEOREM D2C (Zero-Cost Geodesic Context Gating):
  When context/modulator site pⱼ lies on the geodesic segment between pᵢ and pₖ
  (i.e. d(pᵢ, pⱼ) + d(pⱼ, pₖ) = d(pᵢ, pₖ)), the 3-body dendritic gate has ZERO extra
  geometric cost over the 2-body reflex wire: C₃(pᵢ, pⱼ, pₖ) = d(pᵢ, pₖ).
-/
theorem geodesic_gating_zero_overhead {D : Nat} {P : Fin D → Parity}
    (M : SymmetricMetric D P F) (pi pj pk : Fin D → F)
    (hgeo : M.dist pi pj + M.dist pj pk = M.dist pi pk) :
    halfPerim M pi pj pk = M.dist pi pk := by
  unfold halfPerim
  rw [hgeo, M.symm pk pi, half_add_half]

/-! ## Theorems D3A, D3B, D3C: Antipodal Pole Law for Exact Z₂-Equivariant 3-Body Dendritic Gates -/

/-- Symmetric-subspace (V+) signed modulator polarity ⟨pᵢ⁺, pⱼ⁺⟩. -/
def dotSym {D : Nat} (P : Fin D → Parity) (u v : Fin D → F) : F :=
  finSum (fun c => if P c = .sym then u c * v c else z)

theorem dotSym_reflect_both {D : Nat} (P : Fin D → Parity) (u v : Fin D → F) :
    dotSym P (reflectVec P u) (reflectVec P v) = dotSym P u v := by
  unfold dotSym
  apply finSum_congr; intro c
  by_cases hc : P c = .sym
  · rw [if_pos hc, if_pos hc]
    simp only [reflectVec, hc, Parity.sign, OrderedField.one_mul]
  · rw [if_neg hc, if_neg hc]

/-- Base unsigned radial-and-context 3-body gate kernel for one motor pole `pole`. -/
def poleGate {D : Nat} {P : Fin D → Parity} (M : SymmetricMetric D P F)
    (amp : F → F) (pi pj pole : Fin D → F) : F :=
  amp (halfPerim M pi pj pole) * dotSym P pi pj

theorem poleGate_reflect_all {D : Nat} {P : Fin D → Parity} (M : SymmetricMetric D P F)
    (amp : F → F) (pi pj pole : Fin D → F) :
    poleGate M amp (reflectVec P pi) (reflectVec P pj) (reflectVec P pole) =
      poleGate M amp pi pj pole := by
  unfold poleGate
  rw [halfPerim_reflect_invariant, dotSym_reflect_both]

/--
  Antipodal 3-Body Dendritic Weight for Antisymmetric Motors (e.g. Turn, P pk = -pk):
    w₃ᵃⁿᵗⁱ(pᵢ, pⱼ; pₖ) = poleGate(pᵢ, pⱼ, +pₖ) - poleGate(pᵢ, pⱼ, -pₖ).
  Positive when cue+context cluster near +pₖ (Left Turn), negative near -pₖ (Right Turn).
-/
def dendritic3Anti {D : Nat} {P : Fin D → Parity} (M : SymmetricMetric D P F)
    (amp : F → F) (pi pj pk : Fin D → F) : F :=
  poleGate M amp pi pj pk - poleGate M amp pi pj (negVec pk)

/--
  THEOREM D3A (Exact Z₂ Antisymmetry of Antipodal 3-Body Dendritic Gating):
  For any midline symmetric modulator (P pⱼ = pⱼ) and midline antisymmetric motor
  (P pₖ = -pₖ), reflecting the cue site pᵢ ↦ P pᵢ EXACTLY negates the 3-body gate weight:
    w₃ᵃⁿᵗⁱ(P pᵢ, pⱼ; pₖ) = -w₃ᵃⁿᵗⁱ(pᵢ, pⱼ; pₖ).
-/
theorem dendritic3_antipodal_equivariant {D : Nat} {P : Fin D → Parity}
    (M : SymmetricMetric D P F) (amp : F → F)
    (pi pj pk : Fin D → F)
    (hj : reflectVec P pj = pj)
    (hk : reflectVec P pk = negVec pk) :
    dendritic3Anti M amp (reflectVec P pi) pj pk =
      -dendritic3Anti M amp pi pj pk := by
  unfold dendritic3Anti
  have h1 : poleGate M amp (reflectVec P pi) pj pk = poleGate M amp pi pj (negVec pk) := by
    calc poleGate M amp (reflectVec P pi) pj pk
        = poleGate M amp (reflectVec P (reflectVec P pi)) (reflectVec P pj) (reflectVec P pk) := by
          rw [poleGate_reflect_all]
      _ = poleGate M amp pi pj (negVec pk) := by
          rw [reflectVec_involutive, hj, hk]
  have h2 : poleGate M amp (reflectVec P pi) pj (negVec pk) = poleGate M amp pi pj pk := by
    calc poleGate M amp (reflectVec P pi) pj (negVec pk)
        = poleGate M amp (reflectVec P (reflectVec P pi)) (reflectVec P pj) (reflectVec P (negVec pk)) := by
          rw [poleGate_reflect_all]
      _ = poleGate M amp pi pj pk := by
          rw [reflectVec_involutive, hj, reflectVec_neg, hk]
          have hnn : negVec (negVec pk) = pk := by
            funext c; simp only [negVec, neg_neg]
          rw [hnn]
  rw [h1, h2, neg_sub]

/--
  THEOREM D3B (Automatic Annihilation of Forbidden Midline-Sym × Midline-Sym → Turn Gates):
  If BOTH inputs are midline symmetric (P pᵢ = pᵢ, P pⱼ = pⱼ, e.g. Hunger × Thirst),
  their 3-body dendritic weight onto an antisymmetric motor (Turn, P pₖ = -pₖ) is
  IDENTICALLY ZERO: w₃ᵃⁿᵗⁱ(pᵢ, pⱼ; pₖ) = 0.
-/
theorem dendritic3_forbidden_sym_to_anti_zero {D : Nat} {P : Fin D → Parity}
    (M : SymmetricMetric D P F) (amp : F → F)
    (pi pj pk : Fin D → F)
    (hi : reflectVec P pi = pi)
    (hj : reflectVec P pj = pj)
    (hk : reflectVec P pk = negVec pk) :
    dendritic3Anti M amp pi pj pk = z := by
  have heq : dendritic3Anti M amp pi pj pk = -dendritic3Anti M amp pi pj pk := by
    have h := dendritic3_antipodal_equivariant M amp pi pj pk hj hk
    rw [hi] at h
    exact h
  by_cases hz : dendritic3Anti M amp pi pj pk = z
  · exact hz
  · exact absurd heq (ne_neg_of_ne_zero hz)

/--
  THEOREM D3C (Exact Z₂ Invariance for Midline Symmetric Motors — Thrust / Eat / Attack):
  For any midline symmetric motor (P pₖ = pₖ) and midline symmetric modulator (P pⱼ = pⱼ),
  reflecting the cue site pᵢ ↦ P pᵢ leaves the 3-body dendritic gate weight STRICTLY INVARIANT.
-/
theorem dendritic3_sym_equivariant {D : Nat} {P : Fin D → Parity}
    (M : SymmetricMetric D P F) (amp : F → F)
    (pi pj pk : Fin D → F)
    (hj : reflectVec P pj = pj)
    (hk : reflectVec P pk = pk) :
    poleGate M amp (reflectVec P pi) pj pk = poleGate M amp pi pj pk := by
  calc poleGate M amp (reflectVec P pi) pj pk
      = poleGate M amp (reflectVec P (reflectVec P pi)) (reflectVec P pj) (reflectVec P pk) := by
        rw [poleGate_reflect_all]
    _ = poleGate M amp pi pj pk := by
        rw [reflectVec_involutive, hj, hk]

end Geometry

end DendriticTensor
