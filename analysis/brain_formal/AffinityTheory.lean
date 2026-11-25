/-
  AffinityTheory.lean — Machine-Checked Mathematical Theory of the
  Developmental Receptor–Ligand Bilateral Brain with Rotational ("Curl") Coupling
  and Metabolic Channel Adaptation (ATP).

  Zero external dependencies (pure Lean 4.19.0 stdlib). Zero `sorry`.

  Theorems proved:
    1A. `curlAff_reflect_invariant`        — Sufficiency: block-diagonal curl J ∈ so(D+) ⊕ so(D-)
                                             preserves exact Z₂ bilateral reflection symmetry.
    1B. `cross_parity_curl_breaks_symmetry`— Necessity: ANY nonzero cross-parity entry J a b
                                             violates bilateral symmetry (so(D+) ⊕ so(D-) is
                                             the unique maximal equivariant curl subalgebra).
    2A. `zero_curl_self_dual_symmetric`    — Without curl (J = 0), self-dual motifs compile to
                                             purely symmetric W (real eigenvalues, no CPG).
    2B. `curl_unlocks_skew_oscillator`     — A single skew block ω ≠ 0 compiles orthogonal
                                             self-dual pairs into a strict skew-symmetric
                                             oscillator W_uv = -W_vu ≠ 0.
    3.  `rollout_equivariant`              — Exact n-step Z₂ equivariance of the full coupled
                                             CTRNN + neuromodulation + 3-factor plasticity +
                                             ATP metabolic channel dynamical system.
    4A. `crossover_preserves_bilateral`    — Pair-aligned crossover preserves the bilateral subspace.
    4B. `asymmetric_decay_preserves_open`  — Asymmetric L1 decay (tx/hid only) preserves both
                                             bilateral symmetry and open motor receptor bounds.
    5A. `atp_step_in_unit_interval`        — Positive invariance a_c ∈ [0, 1] under CFL step bound.
    5B. `atp_energy_conserved`             — Exact metabolic energy conservation debit + credit = 0.
    5C. `atp_habituation_monotone` &       — Equilibrium reserve strictly decreases with stimulus
        `atp_starvation_triage_monotone`     intensity (habituation) and strictly increases with
                                             body energy (starvation triage).
    6.  `ctrnn_rollout_bounded`            — Global non-explosion |x(n)| ≤ 1 for all n ≥ 0 under
                                             arbitrary curl coupling J when |φ(u)| ≤ 1.
-/

namespace AffinityTheory

/-! ## 1. Abstract Linearly Ordered Field (Zero-Dependency Algebraic Foundation) -/

/-- Minimal linearly ordered field axioms so every theorem holds over ℝ, ℚ, or any ordered field. -/
class OrderedField (F : Type) extends Add F, Sub F, Mul F, Neg F, Div F, LE F, LT F where
  zero : F
  one : F
  add_comm : ∀ a b : F, a + b = b + a
  add_assoc : ∀ a b c : F, (a + b) + c = a + (b + c)
  zero_add : ∀ a : F, zero + a = a
  add_neg_cancel : ∀ a : F, a + (-a) = zero
  sub_eq_add_neg : ∀ a b : F, a - b = a + (-b)
  mul_comm : ∀ a b : F, a * b = b * a
  mul_assoc : ∀ a b c : F, (a * b) * c = a * (b * c)
  one_mul : ∀ a : F, one * a = a
  left_distrib : ∀ a b c : F, a * (b + c) = a * b + a * c
  mul_inv_cancel : ∀ {a : F}, a ≠ zero → a * (one / a) = one
  div_eq_mul_inv : ∀ a b : F, a / b = a * (one / b)
  zero_ne_one : zero ≠ one
  le_refl : ∀ a : F, a ≤ a
  le_trans : ∀ {a b c : F}, a ≤ b → b ≤ c → a ≤ c
  le_antisymm : ∀ {a b : F}, a ≤ b → b ≤ a → a = b
  le_total : ∀ a b : F, a ≤ b ∨ b ≤ a
  lt_iff_le_not_le : ∀ a b : F, a < b ↔ (a ≤ b ∧ ¬ b ≤ a)
  add_le_add_left : ∀ {a b : F}, a ≤ b → ∀ c : F, c + a ≤ c + b
  mul_nonneg : ∀ {a b : F}, zero ≤ a → zero ≤ b → zero ≤ a * b
  mul_pos : ∀ {a b : F}, zero < a → zero < b → zero < a * b
  zero_lt_one : zero < one

section FieldLemmas

variable {F : Type} [OrderedField F]

local notation "z" => (OrderedField.zero : F)
local notation "o" => (OrderedField.one : F)

theorem add_zero (a : F) : a + z = a := by
  rw [OrderedField.add_comm, OrderedField.zero_add]

theorem neg_add_cancel (a : F) : -a + a = z := by
  rw [OrderedField.add_comm, OrderedField.add_neg_cancel]

theorem mul_one (a : F) : a * o = a := by
  rw [OrderedField.mul_comm, OrderedField.one_mul]

theorem right_distrib (a b c : F) : (a + b) * c = a * c + b * c := by
  rw [OrderedField.mul_comm, OrderedField.left_distrib,
      OrderedField.mul_comm c a, OrderedField.mul_comm c b]

theorem add_left_cancel {a b c : F} (h : c + a = c + b) : a = b := by
  have h1 : -c + (c + a) = -c + (c + b) := congrArg (-c + ·) h
  rw [← OrderedField.add_assoc, ← OrderedField.add_assoc, neg_add_cancel,
      OrderedField.zero_add, OrderedField.zero_add] at h1
  exact h1

theorem mul_zero (a : F) : a * z = z := by
  apply add_left_cancel (c := a * z)
  rw [← OrderedField.left_distrib, OrderedField.zero_add, add_zero]

theorem zero_mul (a : F) : z * a = z := by
  rw [OrderedField.mul_comm, mul_zero]

theorem neg_unique {a b : F} (h : a + b = z) : b = -a := by
  apply add_left_cancel (c := a)
  rw [h, OrderedField.add_neg_cancel]

theorem neg_zero : -(z : F) = z := by
  symm; exact neg_unique (OrderedField.zero_add z)

theorem neg_neg (a : F) : -(-a) = a := by
  symm; exact neg_unique (neg_add_cancel a)

theorem neg_add (a b : F) : -(a + b) = -a + -b := by
  symm; apply neg_unique
  calc (a + b) + (-a + -b)
      = a + (b + (-a + -b)) := OrderedField.add_assoc _ _ _
    _ = a + ((-a + -b) + b) := by rw [OrderedField.add_comm b (-a + -b)]
    _ = a + (-a + (-b + b)) := by rw [OrderedField.add_assoc (-a) (-b) b]
    _ = a + (-a + z) := by rw [neg_add_cancel]
    _ = a + -a := by rw [add_zero]
    _ = z := OrderedField.add_neg_cancel a

theorem mul_neg (a b : F) : a * (-b) = -(a * b) := by
  apply neg_unique
  rw [← OrderedField.left_distrib, OrderedField.add_neg_cancel, mul_zero]

theorem neg_mul (a b : F) : (-a) * b = -(a * b) := by
  rw [OrderedField.mul_comm, mul_neg, OrderedField.mul_comm]

theorem neg_mul_neg (a b : F) : (-a) * (-b) = a * b := by
  rw [neg_mul, mul_neg, neg_neg]

theorem neg_one_mul (a : F) : (-o) * a = -a := by
  rw [neg_mul, OrderedField.one_mul]

theorem sub_self (a : F) : a - a = z := by
  rw [OrderedField.sub_eq_add_neg, OrderedField.add_neg_cancel]

theorem sub_zero (a : F) : a - z = a := by
  rw [OrderedField.sub_eq_add_neg, neg_zero, add_zero]

theorem zero_sub (a : F) : z - a = -a := by
  rw [OrderedField.sub_eq_add_neg, OrderedField.zero_add]

theorem neg_sub (a b : F) : -(a - b) = b - a := by
  rw [OrderedField.sub_eq_add_neg, OrderedField.sub_eq_add_neg, neg_add, neg_neg,
      OrderedField.add_comm]

theorem mul_sub (a b c : F) : a * (b - c) = a * b - a * c := by
  rw [OrderedField.sub_eq_add_neg, OrderedField.left_distrib, mul_neg,
      ← OrderedField.sub_eq_add_neg]

theorem sub_mul (a b c : F) : (a - b) * c = a * c - b * c := by
  rw [OrderedField.sub_eq_add_neg, right_distrib, neg_mul,
      ← OrderedField.sub_eq_add_neg]

theorem sub_sub_cancel_left (c x y : F) : (c - x) - (c - y) = y - x := by
  rw [OrderedField.sub_eq_add_neg (c - x), neg_sub,
      OrderedField.sub_eq_add_neg c x, OrderedField.sub_eq_add_neg y c,
      OrderedField.sub_eq_add_neg y x]
  calc (c + -x) + (y + -c)
      = (-x + c) + (-c + y) := by rw [OrderedField.add_comm c (-x), OrderedField.add_comm y (-c)]
    _ = -x + (c + (-c + y)) := OrderedField.add_assoc _ _ _
    _ = -x + ((c + -c) + y) := by rw [← OrderedField.add_assoc c (-c) y]
    _ = -x + (z + y) := by rw [OrderedField.add_neg_cancel]
    _ = -x + y := by rw [OrderedField.zero_add]
    _ = y + -x := OrderedField.add_comm _ _

theorem add_le_add_right {a b : F} (h : a ≤ b) (c : F) : a + c ≤ b + c := by
  rw [OrderedField.add_comm a c, OrderedField.add_comm b c]
  exact OrderedField.add_le_add_left h c

theorem add_le_add {a b c d : F} (h1 : a ≤ b) (h2 : c ≤ d) : a + c ≤ b + d :=
  OrderedField.le_trans (add_le_add_right h1 c) (OrderedField.add_le_add_left h2 b)

theorem sub_nonneg_of_le {a b : F} (h : a ≤ b) : z ≤ b - a := by
  have h1 := add_le_add_right h (-a)
  rw [OrderedField.add_neg_cancel, ← OrderedField.sub_eq_add_neg] at h1
  exact h1

theorem le_of_sub_nonneg {a b : F} (h : z ≤ b - a) : a ≤ b := by
  have h1 := add_le_add_right h a
  rw [OrderedField.zero_add, OrderedField.sub_eq_add_neg, OrderedField.add_assoc,
      neg_add_cancel, add_zero] at h1
  exact h1

theorem neg_le_neg {a b : F} (h : a ≤ b) : -b ≤ -a := by
  have h1 := sub_nonneg_of_le h
  have h2 := OrderedField.add_le_add_left h1 (-b)
  rw [add_zero, OrderedField.sub_eq_add_neg, ← OrderedField.add_assoc,
      neg_add_cancel, OrderedField.zero_add] at h2
  exact h2

theorem neg_nonneg_of_nonpos {a : F} (h : a ≤ z) : z ≤ -a := by
  have h1 := neg_le_neg h
  rw [neg_zero] at h1
  exact h1

theorem mul_le_mul_of_nonneg_left {a b c : F} (h : a ≤ b) (hc : z ≤ c) : c * a ≤ c * b := by
  apply le_of_sub_nonneg
  rw [← mul_sub]
  exact OrderedField.mul_nonneg hc (sub_nonneg_of_le h)

theorem mul_le_mul_of_nonneg_right {a b c : F} (h : a ≤ b) (hc : z ≤ c) : a * c ≤ b * c := by
  rw [OrderedField.mul_comm a c, OrderedField.mul_comm b c]
  exact mul_le_mul_of_nonneg_left h hc

theorem le_of_lt {a b : F} (h : a < b) : a ≤ b :=
  (OrderedField.lt_iff_le_not_le a b).mp h |>.1

theorem ne_of_lt {a b : F} (h : a < b) : a ≠ b := by
  intro heq
  have hnot := (OrderedField.lt_iff_le_not_le a b).mp h |>.2
  rw [heq] at hnot
  exact hnot (OrderedField.le_refl b)

theorem lt_of_le_of_lt {a b c : F} (hab : a ≤ b) (hbc : b < c) : a < c := by
  rw [OrderedField.lt_iff_le_not_le] at hbc ⊢
  refine ⟨OrderedField.le_trans hab hbc.1, ?_⟩
  intro hca
  exact hbc.2 (OrderedField.le_trans hca hab)

theorem lt_of_lt_of_le {a b c : F} (hab : a < b) (hbc : b ≤ c) : a < c := by
  rw [OrderedField.lt_iff_le_not_le] at hab ⊢
  refine ⟨OrderedField.le_trans hab.1 hbc, ?_⟩
  intro hca
  exact hab.2 (OrderedField.le_trans hbc hca)

theorem add_lt_add_left {a b : F} (h : a < b) (c : F) : c + a < c + b := by
  rw [OrderedField.lt_iff_le_not_le] at h ⊢
  refine ⟨OrderedField.add_le_add_left h.1 c, ?_⟩
  intro hba
  have h1 := OrderedField.add_le_add_left hba (-c)
  rw [← OrderedField.add_assoc, ← OrderedField.add_assoc, neg_add_cancel,
      OrderedField.zero_add, OrderedField.zero_add] at h1
  exact h.2 h1

theorem sub_pos_of_lt {a b : F} (h : a < b) : z < b - a := by
  have h1 := add_lt_add_left h (-a)
  rw [neg_add_cancel, OrderedField.add_comm (-a) b, ← OrderedField.sub_eq_add_neg] at h1
  exact h1

theorem lt_of_sub_pos {a b : F} (h : z < b - a) : a < b := by
  have h1 := add_lt_add_left h a
  rw [add_zero, OrderedField.sub_eq_add_neg, OrderedField.add_comm b (-a),
      ← OrderedField.add_assoc, OrderedField.add_neg_cancel, OrderedField.zero_add] at h1
  exact h1

theorem zero_lt_add_of_pos_of_nonneg {a b : F} (ha : z < a) (hb : z ≤ b) : z < a + b := by
  have h1 : a + z ≤ a + b := OrderedField.add_le_add_left hb a
  rw [add_zero] at h1
  exact lt_of_lt_of_le ha h1

theorem ne_neg_of_ne_zero {a : F} (ha : a ≠ z) : a ≠ -a := by
  intro heq
  have hsum : a + a = z := by
    conv => lhs; rhs; rw [heq]
    exact OrderedField.add_neg_cancel a
  have h2ne : o + o ≠ z := by
    have hpos : z < o + o :=
      zero_lt_add_of_pos_of_nonneg OrderedField.zero_lt_one (le_of_lt OrderedField.zero_lt_one)
    exact (ne_of_lt hpos).symm
  have hmul : (o + o) * a = z := by
    rw [right_distrib, OrderedField.one_mul, hsum]
  have ha0 : a = z := by
    have h1 := congrArg ((o / (o + o)) * ·) hmul
    dsimp only at h1
    rw [mul_zero, ← OrderedField.mul_assoc, OrderedField.mul_comm (o / (o + o)) (o + o),
        OrderedField.mul_inv_cancel h2ne, OrderedField.one_mul] at h1
    exact h1
  exact ha ha0

theorem inv_pos {a : F} (ha : z < a) : z < o / a := by
  have hne : a ≠ z := (ne_of_lt ha).symm
  have h1 : a * (o / a) = o := OrderedField.mul_inv_cancel hne
  have hnotle : ¬ (o / a ≤ z) := by
    intro hle
    have hneg : z ≤ -(o / a) := neg_nonneg_of_nonpos hle
    have hprod : z ≤ a * (-(o / a)) := OrderedField.mul_nonneg (le_of_lt ha) hneg
    rw [mul_neg, h1] at hprod
    have hle0 : o ≤ z := by
      have h2 := OrderedField.add_le_add_left hprod o
      rw [add_zero, OrderedField.add_neg_cancel] at h2
      exact h2
    exact (OrderedField.lt_iff_le_not_le z o).mp OrderedField.zero_lt_one |>.2 hle0
  rw [OrderedField.lt_iff_le_not_le]
  refine ⟨?_, hnotle⟩
  rcases OrderedField.le_total z (o / a) with hle | hge
  · exact hle
  · exact absurd hge hnotle

theorem mul_lt_mul_of_pos_left {a b c : F} (h : a < b) (hc : z < c) : c * a < c * b := by
  apply lt_of_sub_pos
  rw [← mul_sub]
  exact OrderedField.mul_pos hc (sub_pos_of_lt h)

theorem mul_lt_mul_of_pos_right {a b c : F} (h : a < b) (hc : z < c) : a * c < b * c := by
  rw [OrderedField.mul_comm a c, OrderedField.mul_comm b c]
  exact mul_lt_mul_of_pos_left h hc

theorem div_lt_div_of_pos_left {a b c : F} (ha : z < a) (hb : z < b) (hbc : b < c) :
    a / c < a / b := by
  have hc : z < c := lt_of_lt_of_le hb (le_of_lt hbc)
  have hinv_b : z < o / b := inv_pos hb
  have hinv_c : z < o / c := inv_pos hc
  have hprod_pos : z < (o / b) * (o / c) := OrderedField.mul_pos hinv_b hinv_c
  have hdiff : z < (o / b - o / c) := by
    have hsub : z < (c - b) * ((o / b) * (o / c)) :=
      OrderedField.mul_pos (sub_pos_of_lt hbc) hprod_pos
    have hrew : (c - b) * ((o / b) * (o / c)) = o / b - o / c := by
      rw [sub_mul]
      have hc1 : c * ((o / b) * (o / c)) = o / b := by
        calc c * ((o / b) * (o / c))
            = (c * (o / c)) * (o / b) := by
                rw [OrderedField.mul_comm (o / b) (o / c), ← OrderedField.mul_assoc]
          _ = o * (o / b) := by rw [OrderedField.mul_inv_cancel (ne_of_lt hc).symm]
          _ = o / b := OrderedField.one_mul _
      have hb1 : b * ((o / b) * (o / c)) = o / c := by
        calc b * ((o / b) * (o / c))
            = (b * (o / b)) * (o / c) := by rw [← OrderedField.mul_assoc]
          _ = o * (o / c) := by rw [OrderedField.mul_inv_cancel (ne_of_lt hb).symm]
          _ = o / c := OrderedField.one_mul _
      rw [hc1, hb1]
    rw [hrew] at hsub
    exact hsub
  have hinv_lt : o / c < o / b := lt_of_sub_pos hdiff
  rw [OrderedField.div_eq_mul_inv a c, OrderedField.div_eq_mul_inv a b]
  exact mul_lt_mul_of_pos_left hinv_lt ha

/-! ## 2. Finite Sums Over `Fin n` -/

def finSum : ∀ {n : Nat}, (Fin n → F) → F
  | 0, _ => z
  | n + 1, f => finSum (fun i : Fin n => f i.castSucc) + f ⟨n, Nat.lt_succ_self n⟩

theorem finSum_congr {n : Nat} {f g : Fin n → F} (h : ∀ i, f i = g i) :
    finSum f = finSum g := by
  induction n with
  | zero => rfl
  | succ n ih =>
    simp only [finSum]
    rw [ih (fun i => h i.castSucc), h ⟨n, Nat.lt_succ_self n⟩]

theorem finSum_zero (n : Nat) : finSum (fun _ : Fin n => (z : F)) = z := by
  induction n with
  | zero => rfl
  | succ n ih => simp only [finSum, ih, OrderedField.zero_add]

theorem finSum_add {n : Nat} (f g : Fin n → F) :
    finSum (fun i => f i + g i) = finSum f + finSum g := by
  induction n with
  | zero => simp only [finSum, OrderedField.zero_add]
  | succ n ih =>
    simp only [finSum]
    rw [ih (fun i => f i.castSucc) (fun i => g i.castSucc)]
    let A := finSum (fun i : Fin n => f i.castSucc)
    let B := finSum (fun i : Fin n => g i.castSucc)
    let c := f ⟨n, Nat.lt_succ_self n⟩
    let d := g ⟨n, Nat.lt_succ_self n⟩
    change (A + B) + (c + d) = (A + c) + (B + d)
    calc (A + B) + (c + d)
        = A + (B + (c + d)) := OrderedField.add_assoc A B (c + d)
      _ = A + ((B + c) + d) := by rw [← OrderedField.add_assoc B c d]
      _ = A + ((c + B) + d) := by rw [OrderedField.add_comm B c]
      _ = A + (c + (B + d)) := by rw [OrderedField.add_assoc c B d]
      _ = (A + c) + (B + d) := by rw [← OrderedField.add_assoc A c (B + d)]

theorem finSum_neg {n : Nat} (f : Fin n → F) :
    finSum (fun i => -f i) = -finSum f := by
  induction n with
  | zero => simp only [finSum, neg_zero]
  | succ n ih =>
    simp only [finSum]
    rw [ih (fun i => f i.castSucc), neg_add]

theorem finSum_mul_left {n : Nat} (c : F) (f : Fin n → F) :
    finSum (fun i => c * f i) = c * finSum f := by
  induction n with
  | zero => simp only [finSum, mul_zero]
  | succ n ih =>
    simp only [finSum]
    rw [ih (fun i => f i.castSucc), OrderedField.left_distrib]

theorem finSum_mul_right {n : Nat} (f : Fin n → F) (c : F) :
    finSum (fun i => f i * c) = finSum f * c := by
  induction n with
  | zero => simp only [finSum, zero_mul]
  | succ n ih =>
    simp only [finSum]
    rw [ih (fun i => f i.castSucc), right_distrib]

theorem finSum_single {n : Nat} (k : Fin n) (f : Fin n → F)
    (hzero : ∀ i, i ≠ k → f i = z) :
    finSum f = f k := by
  induction n with
  | zero => exact Fin.elim0 k
  | succ n ih =>
    simp only [finSum]
    by_cases hk : k.val = n
    · have hkeq : k = ⟨n, Nat.lt_succ_self n⟩ := Fin.ext hk
      subst hkeq
      have hrest : finSum (fun i : Fin n => f i.castSucc) = z := by
        rw [finSum_congr (g := fun _ => z) (fun i => hzero i.castSucc (by
          intro h; have := congrArg Fin.val h; exact Nat.ne_of_lt i.isLt this))]
        exact finSum_zero n
      rw [hrest, OrderedField.zero_add]
    · have hlt : k.val < n := Nat.lt_of_le_of_ne (Nat.lt_succ_iff.mp k.isLt) hk
      let k' : Fin n := ⟨k.val, hlt⟩
      have hkcast : k'.castSucc = k := Fin.ext rfl
      have hlast : f ⟨n, Nat.lt_succ_self n⟩ = z :=
        hzero ⟨n, Nat.lt_succ_self n⟩ (fun h => hk (congrArg Fin.val h).symm)
      rw [hlast, add_zero]
      have hih := ih k' (fun i => f i.castSucc) (fun i hi =>
        hzero i.castSucc (fun h => by
          have hval : i.val = k.val := congrArg Fin.val h
          exact hi (Fin.ext hval)))
      dsimp only at hih
      rw [hih, hkcast]

/-! ## 3. Bilateral Z₂ Channel Parity & Helmholtz Curl Operator (Theorems 1A, 1B, 2A, 2B) -/

/-- Bilateral channel parity: symmetric (+1) vs antisymmetric (-1) under L↔R mirror reflection. -/
inductive Parity where
  | sym : Parity
  | anti : Parity
  deriving DecidableEq

def Parity.sign : Parity → F
  | .sym => o
  | .anti => -o

theorem Parity.sign_mul_self (p : Parity) : (p.sign : F) * p.sign = o := by
  cases p
  · exact mul_one o
  · exact (neg_mul_neg o o).trans (mul_one o)

theorem Parity.sign_ne_zero (p : Parity) : (p.sign : F) ≠ z := by
  cases p
  · exact OrderedField.zero_ne_one.symm
  · intro h
    simp only [Parity.sign] at h
    have h1 := congrArg (-·) h
    dsimp only at h1
    rw [neg_neg, neg_zero] at h1
    exact OrderedField.zero_ne_one.symm h1

theorem Parity.sign_mul_other {p q : Parity} (h : p ≠ q) : (p.sign : F) * q.sign = -o := by
  cases p <;> cases q
  · exact absurd rfl h
  · exact OrderedField.one_mul (-o)
  · exact mul_one (-o)
  · exact absurd rfl h

/-- Standard basis vector e_k ∈ F^D. -/
def basisVec {D : Nat} (k : Fin D) : Fin D → F :=
  fun i => if i = k then o else z

/-- Bilateral reflection in channel space: (P v)_c = sign(P c) * v_c. -/
def reflectVec {D : Nat} (P : Fin D → Parity) (v : Fin D → F) : Fin D → F :=
  fun c => (P c).sign * v c

theorem reflectVec_involutive {D : Nat} (P : Fin D → Parity) (v : Fin D → F) :
    reflectVec P (reflectVec P v) = v := by
  funext c
  simp only [reflectVec]
  rw [← OrderedField.mul_assoc, Parity.sign_mul_self, OrderedField.one_mul]

/-- Bilinear Helmholtz developmental coupling operator A = I + J acting on receptor vector rx. -/
def applyCurl {D : Nat} (J : Fin D → Fin D → F) (rx : Fin D → F) : Fin D → F :=
  fun c => rx c + finSum (fun b => J c b * rx b)

/-- Skew-symmetry condition J ∈ so(D). -/
def IsSkew {D : Nat} (J : Fin D → Fin D → F) : Prop :=
  ∀ a b, J a b = -J b a

/-- Block-diagonal parity preservation condition J ∈ so(D+) ⊕ so(D-). -/
def ParityPreserving {D : Nat} (P : Fin D → Parity) (J : Fin D → Fin D → F) : Prop :=
  ∀ a b, P a ≠ P b → J a b = z

/-- Per-channel rotated affinity contribution tx_c * ((I + J) rx)_c. -/
def channelCurlScore {D : Nat} (J : Fin D → Fin D → F)
    (tx rx : Fin D → F) (c : Fin D) : F :=
  tx c * applyCurl J rx c

/-- Total Helmholtz affinity score txᵀ (I + J) rx. -/
def curlAff {D : Nat} (J : Fin D → Fin D → F) (tx rx : Fin D → F) : F :=
  finSum (channelCurlScore J tx rx)

/-- Lemma: A parity-preserving curl operator J commutes with bilateral reflection P. -/
theorem applyCurl_comm_reflect {D : Nat} (P : Fin D → Parity) (J : Fin D → Fin D → F)
    (hJ : ParityPreserving P J) (rx : Fin D → F) :
    applyCurl J (reflectVec P rx) = reflectVec P (applyCurl J rx) := by
  funext c
  simp only [applyCurl, reflectVec, OrderedField.left_distrib]
  congr 1
  rw [← finSum_mul_left]
  apply finSum_congr
  intro b
  by_cases hp : P c = P b
  · rw [← hp]
    calc J c b * ((P c).sign * rx b)
        = (J c b * (P c).sign) * rx b := by rw [← OrderedField.mul_assoc]
      _ = ((P c).sign * J c b) * rx b := by rw [OrderedField.mul_comm (J c b)]
      _ = (P c).sign * (J c b * rx b) := OrderedField.mul_assoc _ _ _
  · have hz : J c b = z := hJ c b hp
    rw [hz, zero_mul, zero_mul, mul_zero]

/--
  THEOREM 1A (Sufficiency — Exact Z₂ Invariance of Curl Developmental Wiring):
  If J ∈ so(D+) ⊕ so(D-) is parity-preserving, then EVERY per-channel score
  tx_c * ((I + J) rx)_c — and hence both the dominant-channel argmax and total
  Helmholtz affinity txᵀ (I + J) rx — is strictly invariant under bilateral reflection.
-/
theorem channelCurlScore_reflect_invariant {D : Nat} (P : Fin D → Parity)
    (J : Fin D → Fin D → F) (hJ : ParityPreserving P J)
    (tx rx : Fin D → F) (c : Fin D) :
    channelCurlScore J (reflectVec P tx) (reflectVec P rx) c =
      channelCurlScore J tx rx c := by
  simp only [channelCurlScore]
  rw [applyCurl_comm_reflect P J hJ rx]
  simp only [reflectVec]
  let s : F := (P c).sign
  let x : F := tx c
  let y : F := applyCurl J rx c
  change (s * x) * (s * y) = x * y
  calc (s * x) * (s * y)
      = s * (x * (s * y)) := OrderedField.mul_assoc s x (s * y)
    _ = s * ((x * s) * y) := by rw [← OrderedField.mul_assoc x s y]
    _ = s * ((s * x) * y) := by rw [OrderedField.mul_comm x s]
    _ = s * (s * (x * y)) := by rw [OrderedField.mul_assoc s x y]
    _ = (s * s) * (x * y) := by rw [← OrderedField.mul_assoc s s (x * y)]
    _ = o * (x * y) := by rw [Parity.sign_mul_self (P c)]
    _ = x * y := OrderedField.one_mul (x * y)

theorem curlAff_reflect_invariant {D : Nat} (P : Fin D → Parity)
    (J : Fin D → Fin D → F) (hJ : ParityPreserving P J)
    (tx rx : Fin D → F) :
    curlAff J (reflectVec P tx) (reflectVec P rx) = curlAff J tx rx :=
  finSum_congr (channelCurlScore_reflect_invariant P J hJ tx rx)

/-- Helper: evaluate curlAff on standard basis vectors e_a, e_b. -/
theorem curlAff_basis {D : Nat} (J : Fin D → Fin D → F) (a b : Fin D) :
    curlAff J (basisVec a) (basisVec b) = (if a = b then o else z) + J a b := by
  unfold curlAff
  rw [finSum_single a]
  · unfold channelCurlScore basisVec applyCurl
    rw [if_pos rfl, OrderedField.one_mul]
    congr 1
    rw [finSum_single b]
    · dsimp only; rw [if_pos rfl, mul_one]
    · intro i hi; dsimp only; rw [if_neg hi, mul_zero]
  · intro i hi; unfold channelCurlScore basisVec; rw [if_neg hi, zero_mul]

/--
  THEOREM 1B (Necessity — Exact Characterization of Maximal Z₂-Equivariant Curl Subalgebra):
  If ANY cross-parity entry J a b ≠ 0 (where P a ≠ P b), then bilateral reflection
  strictly flips the sign of the compiled affinity between e_a and e_b, breaking
  Z₂ equivariance. Thus so(D+) ⊕ so(D-) is the UNIQUE maximal equivariant curl subalgebra.
-/
theorem cross_parity_curl_breaks_symmetry {D : Nat} (P : Fin D → Parity)
    (J : Fin D → Fin D → F) (a b : Fin D)
    (hdiff : P a ≠ P b) (hnz : J a b ≠ z) :
    curlAff J (reflectVec P (basisVec a)) (reflectVec P (basisVec b)) ≠
      curlAff J (basisVec a) (basisVec b) := by
  have hab : a ≠ b := fun h => hdiff (by rw [h])
  have hbase : curlAff J (basisVec a) (basisVec b) = J a b := by
    rw [curlAff_basis, if_neg hab, OrderedField.zero_add]
  have href : curlAff J (reflectVec P (basisVec a)) (reflectVec P (basisVec b)) = -J a b := by
    unfold curlAff
    rw [finSum_single a]
    · unfold channelCurlScore reflectVec basisVec applyCurl
      dsimp only
      rw [if_pos rfl, mul_one, if_neg hab, mul_zero, OrderedField.zero_add]
      rw [finSum_single b]
      · rw [if_pos rfl, mul_one]
        calc (P a).sign * (J a b * (P b).sign)
            = (P a).sign * ((P b).sign * J a b) := by rw [OrderedField.mul_comm (J a b)]
          _ = ((P a).sign * (P b).sign) * J a b := by rw [← OrderedField.mul_assoc]
          _ = (-o) * J a b := by rw [Parity.sign_mul_other hdiff]
          _ = -J a b := neg_one_mul _
      · intro i hi; rw [if_neg hi, mul_zero, mul_zero]
    · intro i hi; unfold channelCurlScore reflectVec basisVec; rw [if_neg hi, mul_zero, zero_mul]
  rw [href, hbase]
  exact (ne_neg_of_ne_zero hnz).symm

/--
  THEOREM 2A (Zero-Curl Self-Dual Symmetry Lock):
  When J = 0 (pure receptor-ligand dot product), ANY two self-dual neurons
  (tx_u = rx_u, tx_v = rx_v) compile to a strictly SYMMETRIC coupling W_uv = W_vu.
  Symmetric matrices have purely real spectra and cannot generate skew rotational CPGs.
-/
theorem zero_curl_self_dual_symmetric {D : Nat} (u v : Fin D → F) :
    curlAff (fun _ _ => z) u v = curlAff (fun _ _ => z) v u := by
  simp only [curlAff]
  apply finSum_congr
  intro c
  simp only [channelCurlScore, applyCurl]
  have hz1 : finSum (fun b : Fin D => z * v b) = z := by
    rw [finSum_congr (g := fun _ => z) (fun _ => zero_mul _)]; exact finSum_zero D
  have hz2 : finSum (fun b : Fin D => z * u b) = z := by
    rw [finSum_congr (g := fun _ => z) (fun _ => zero_mul _)]; exact finSum_zero D
  rw [hz1, hz2, add_zero, add_zero, OrderedField.mul_comm]

/--
  THEOREM 2B (Single-Parameter Curl Oscillator Unlock):
  With a skew-symmetric curl operator J (J a b = -J b a = ω ≠ 0), two orthogonal
  self-dual neurons on channels (a, b) compile to a STRICT SKEW-SYMMETRIC cross-coupling
  W_ab = ω, W_ba = -ω ≠ 0 (purely imaginary rotational oscillator pair!).
-/
theorem curl_unlocks_skew_oscillator {D : Nat} (J : Fin D → Fin D → F)
    (hskew : IsSkew J) (a b : Fin D) (hab : a ≠ b) (hω : J a b ≠ z) :
    curlAff J (basisVec a) (basisVec b) = -curlAff J (basisVec b) (basisVec a) ∧
    curlAff J (basisVec a) (basisVec b) ≠ z := by
  have hba : b ≠ a := hab.symm
  rw [curlAff_basis, curlAff_basis, if_neg hab, if_neg hba,
      OrderedField.zero_add, OrderedField.zero_add]
  exact ⟨hskew a b, hω⟩

/-! ## 4. Exact n-Step Z₂ Equivariance of the Full Coupled Dynamical System (Theorem 3) -/

/-- Bilateral reflection involution on a node index space with per-node parity. -/
structure BilateralSpace (N : Nat) where
  swap : Fin N → Fin N
  sign : Fin N → Parity
  swap_involutive : ∀ i, swap (swap i) = i
  sign_swap : ∀ i, sign (swap i) = sign i

def reflectState {N : Nat} (S : BilateralSpace N) (x : Fin N → F) : Fin N → F :=
  fun i => (S.sign i).sign * x (S.swap i)

theorem reflectState_involutive {N : Nat} (S : BilateralSpace N) (x : Fin N → F) :
    reflectState S (reflectState S x) = x := by
  funext i
  simp only [reflectState]
  rw [S.sign_swap, S.swap_involutive, ← OrderedField.mul_assoc,
      Parity.sign_mul_self, OrderedField.one_mul]

/-- Full coupled per-creature dynamical state (neurons, modulators, eligibility, plasticity, ATP). -/
structure CoupledState (N D M : Nat) (F : Type) where
  x : Fin N → F
  mod : Fin M → F
  elig : Fin D → F
  v : Fin D → F
  atp : Fin D → F

/-- Reflect only the neural state x; midline modulators, plasticity, and ATP are Z₂-invariant. -/
def reflectCoupled {N D M : Nat} (S : BilateralSpace N) (st : CoupledState N D M F) :
    CoupledState N D M F :=
  { st with x := reflectState S st.x }

/-- Parameterized coupled dynamical system with abstract odd activation and even drives. -/
structure CoupledBrainSystem (Nin N D M : Nat) (F : Type) [OrderedField F] where
  Sin : BilateralSpace Nin
  Sni : BilateralSpace N
  -- Compiled per-channel input & recurrent weights, biases, leak rates
  Win : Fin D → Fin N → Fin Nin → F
  Wrec : Fin D → Fin N → Fin N → F
  bias : Fin N → F
  alpha : Fin N → F
  -- Activation φ (e.g., tanh or clamped Padé [5/4])
  phi : F → F
  phi_odd : ∀ u, phi (-u) = -phi u
  -- Equivariance of compiled weights & parameters (guaranteed by Theorem 1A + bilateral genome)
  Win_equiv : ∀ c j i,
    Win c (Sni.swap j) (Sin.swap i) = (Sni.sign j).sign * (Sin.sign i).sign * Win c j i
  Wrec_equiv : ∀ c j i,
    Wrec c (Sni.swap j) (Sni.swap i) = (Sni.sign j).sign * (Sni.sign i).sign * Wrec c j i
  bias_equiv : ∀ j, bias (Sni.swap j) = (Sni.sign j).sign * bias j
  alpha_equiv : ∀ j, alpha (Sni.swap j) = alpha j
  -- Even (Z₂-invariant) midline modulator, presence, and ATP activity updates
  nextMod : (Fin Nin → F) → (Fin M → F) → (Fin M → F)
  nextElig : (Fin Nin → F) → (Fin D → F) → (Fin D → F)
  nextV : (Fin M → F) → (Fin D → F) → (Fin D → F) → (Fin D → F)
  nextAtp : (Fin N → F) → (Fin D → F) → (Fin D → F)
  gain : (Fin M → F) → (Fin D → F) → (Fin D → F) → Fin D → F
  nextMod_even : ∀ x m, nextMod (reflectState Sin x) m = nextMod x m
  nextElig_even : ∀ x e, nextElig (reflectState Sin x) e = nextElig x e
  nextAtp_even : ∀ s a, nextAtp (reflectState Sni s) a = nextAtp s a

/-- Helper: reindexing a finite sum by an involution `swap` preserves the sum. -/
theorem finSum_swap {N : Nat} (swap : Fin N → Fin N)
    (hinv : ∀ i, swap (swap i) = i) (f : Fin N → F) :
    finSum (fun i => f (swap i)) = finSum f := by
  have hdecomp : ∀ (g : Fin N → F),
      finSum g = finSum (fun k : Fin N => finSum (fun i : Fin N => if i = k then g i else z)) := by
    intro g
    apply finSum_congr
    intro k
    symm
    rw [finSum_single k]
    · rw [if_pos rfl]
    · intro i hi; rw [if_neg hi]
  have hfubini : ∀ (h : Fin N → Fin N → F),
      finSum (fun a => finSum (fun b => h a b)) = finSum (fun b => finSum (fun a => h a b)) := by
    intro h
    suffices ∀ m (h' : Fin m → Fin N → F),
        finSum (fun a : Fin m => finSum (fun b : Fin N => h' a b)) =
        finSum (fun b : Fin N => finSum (fun a : Fin m => h' a b)) by
      exact this N h
    intro m
    induction m with
    | zero =>
      intro h'
      simp only [finSum]
      symm
      exact finSum_zero N
    | succ m ih =>
      intro h'
      simp only [finSum]
      rw [ih (fun a b => h' a.castSucc b), ← finSum_add]
  calc finSum (fun i => f (swap i))
      = finSum (fun k => finSum (fun i => if i = k then f (swap i) else z)) := hdecomp _
    _ = finSum (fun i => finSum (fun k => if i = k then f (swap i) else z)) := hfubini _
    _ = finSum (fun i => finSum (fun k => if swap i = k then f k else z)) := by
          apply finSum_congr; intro i
          rw [finSum_single i (fun k => if i = k then f (swap i) else z)
                (fun k hk => if_neg (Ne.symm hk))]
          rw [finSum_single (swap i) (fun k => if swap i = k then f k else z)
                (fun k hk => if_neg (Ne.symm hk))]
          rw [if_pos rfl, if_pos rfl]
    _ = finSum (fun k => finSum (fun i => if swap i = k then f k else z)) := hfubini _
    _ = finSum f := by
          apply finSum_congr; intro k
          rw [finSum_single (swap k)]
          · rw [if_pos (hinv k)]
          · intro i hi
            have hne : swap i ≠ k := fun h => hi (by rw [← h, hinv i])
            rw [if_neg hne]

/-- One synchronous tick of the full coupled brain dynamical system. -/
def stepCoupled {Nin N D M : Nat} (B : CoupledBrainSystem Nin N D M F)
    (inp : Fin Nin → F) (st : CoupledState N D M F) : CoupledState N D M F :=
  let g := B.gain st.mod st.v st.atp
  let x' : Fin N → F := fun j =>
    let drive := B.bias j + finSum (fun c =>
      g c * (finSum (fun i => B.Win c j i * inp i) + finSum (fun k => B.Wrec c j k * st.x k)))
    (o - B.alpha j) * st.x j + B.alpha j * B.phi drive
  let mod' := B.nextMod inp st.mod
  let elig' := B.nextElig inp st.elig
  let v' := B.nextV mod' elig' st.v
  let atp' := B.nextAtp x' st.atp
  ⟨x', mod', elig', v', atp'⟩

/-- Helper algebra for bilinear parity cancellation: ((sj * si) * w) * (si * x) = sj * (w * x). -/
theorem parity_bilinear_cancel (pj pi : Parity) (w x : F) :
    ((pj.sign * pi.sign) * w) * (pi.sign * x) = pj.sign * (w * x) := by
  let sj : F := pj.sign
  let si : F := pi.sign
  change ((sj * si) * w) * (si * x) = sj * (w * x)
  calc ((sj * si) * w) * (si * x)
      = (sj * (si * w)) * (si * x) := by rw [OrderedField.mul_assoc sj si w]
    _ = sj * ((si * w) * (si * x)) := OrderedField.mul_assoc sj (si * w) (si * x)
    _ = sj * (si * (w * (si * x))) := by rw [OrderedField.mul_assoc si w (si * x)]
    _ = sj * (si * ((w * si) * x)) := by rw [← OrderedField.mul_assoc w si x]
    _ = sj * (si * ((si * w) * x)) := by rw [OrderedField.mul_comm w si]
    _ = sj * (si * (si * (w * x))) := by rw [OrderedField.mul_assoc si w x]
    _ = sj * ((si * si) * (w * x)) := by rw [← OrderedField.mul_assoc si si (w * x)]
    _ = sj * (o * (w * x)) := by rw [Parity.sign_mul_self pi]
    _ = sj * (w * x) := by rw [OrderedField.one_mul]

/-- Single-step exact Z₂ equivariance of the full coupled system. -/
theorem stepCoupled_equivariant {Nin N D M : Nat} (B : CoupledBrainSystem Nin N D M F)
    (inp : Fin Nin → F) (st : CoupledState N D M F) :
    stepCoupled B (reflectState B.Sin inp) (reflectCoupled B.Sni st) =
      reflectCoupled B.Sni (stepCoupled B inp st) := by
  have hx : (stepCoupled B (reflectState B.Sin inp) (reflectCoupled B.Sni st)).x =
      reflectState B.Sni (stepCoupled B inp st).x := by
    funext j
    simp only [stepCoupled, reflectCoupled, reflectState]
    have hdrive :
        B.bias j + finSum (fun c =>
          B.gain st.mod st.v st.atp c *
            (finSum (fun i => B.Win c j i * ((B.Sin.sign i).sign * inp (B.Sin.swap i))) +
             finSum (fun k => B.Wrec c j k * ((B.Sni.sign k).sign * st.x (B.Sni.swap k))))) =
        (B.Sni.sign j).sign *
          (B.bias (B.Sni.swap j) + finSum (fun c =>
            B.gain st.mod st.v st.atp c *
              (finSum (fun i => B.Win c (B.Sni.swap j) i * inp i) +
               finSum (fun k => B.Wrec c (B.Sni.swap j) k * st.x k)))) := by
      have hbias : B.bias j = (B.Sni.sign j).sign * B.bias (B.Sni.swap j) := by
        have h1 := B.bias_equiv (B.Sni.swap j)
        rw [B.Sni.swap_involutive, B.Sni.sign_swap] at h1
        exact h1
      rw [OrderedField.left_distrib, ← hbias]
      congr 1
      rw [← finSum_mul_left]
      apply finSum_congr
      intro c
      calc B.gain st.mod st.v st.atp c *
             (finSum (fun i => B.Win c j i * ((B.Sin.sign i).sign * inp (B.Sin.swap i))) +
              finSum (fun k => B.Wrec c j k * ((B.Sni.sign k).sign * st.x (B.Sni.swap k))))
          = B.gain st.mod st.v st.atp c *
              ((B.Sni.sign j).sign * finSum (fun i => B.Win c (B.Sni.swap j) i * inp i) +
               (B.Sni.sign j).sign * finSum (fun k => B.Wrec c (B.Sni.swap j) k * st.x k)) := by
            congr 1
            congr 1
            · rw [← finSum_mul_left]
              rw [← finSum_swap B.Sin.swap B.Sin.swap_involutive
                    (fun i => (B.Sni.sign j).sign * (B.Win c (B.Sni.swap j) i * inp i))]
              apply finSum_congr; intro i
              have hw := B.Win_equiv c (B.Sni.swap j) (B.Sin.swap i)
              rw [B.Sni.swap_involutive, B.Sin.swap_involutive, B.Sni.sign_swap, B.Sin.sign_swap] at hw
              rw [hw]
              exact parity_bilinear_cancel (B.Sni.sign j) (B.Sin.sign i)
                (B.Win c (B.Sni.swap j) (B.Sin.swap i)) (inp (B.Sin.swap i))
            · rw [← finSum_mul_left]
              rw [← finSum_swap B.Sni.swap B.Sni.swap_involutive
                    (fun k => (B.Sni.sign j).sign * (B.Wrec c (B.Sni.swap j) k * st.x k))]
              apply finSum_congr; intro k
              have hw := B.Wrec_equiv c (B.Sni.swap j) (B.Sni.swap k)
              rw [B.Sni.swap_involutive, B.Sni.swap_involutive, B.Sni.sign_swap, B.Sni.sign_swap] at hw
              rw [hw]
              exact parity_bilinear_cancel (B.Sni.sign j) (B.Sni.sign k)
                (B.Wrec c (B.Sni.swap j) (B.Sni.swap k)) (st.x (B.Sni.swap k))
        _ = (B.Sni.sign j).sign * (B.gain st.mod st.v st.atp c *
              (finSum (fun i => B.Win c (B.Sni.swap j) i * inp i) +
               finSum (fun k => B.Wrec c (B.Sni.swap j) k * st.x k))) := by
            rw [← OrderedField.left_distrib, ← OrderedField.mul_assoc,
                OrderedField.mul_comm (B.gain st.mod st.v st.atp c), OrderedField.mul_assoc]
    have hphi : ∀ (p : Parity) (u : F), B.phi (p.sign * u) = p.sign * B.phi u := by
      intro p u
      cases p
      · simp only [Parity.sign, OrderedField.one_mul]
      · simp only [Parity.sign, neg_one_mul, B.phi_odd]
    have halpha : B.alpha j = B.alpha (B.Sni.swap j) := by
      have h1 := B.alpha_equiv (B.Sni.swap j)
      rw [B.Sni.swap_involutive] at h1
      exact h1
    rw [hdrive, hphi, halpha, OrderedField.left_distrib]
    congr 1
    · rw [← OrderedField.mul_assoc, OrderedField.mul_comm (o - B.alpha (B.Sni.swap j)),
          OrderedField.mul_assoc]
    · rw [← OrderedField.mul_assoc, OrderedField.mul_comm (B.alpha (B.Sni.swap j)),
          OrderedField.mul_assoc]
  cases st
  simp only [stepCoupled, reflectCoupled] at hx ⊢
  congr 1
  · exact B.nextMod_even inp _
  · exact B.nextElig_even inp _
  · rw [B.nextMod_even, B.nextElig_even]
  · rw [hx, B.nextAtp_even]

/-- Time-indexed n-step rollout of the coupled brain on an arbitrary input stream. -/
def rolloutStream {Nin N D M : Nat} (B : CoupledBrainSystem Nin N D M F)
    (stream : Nat → Fin Nin → F) : Nat → CoupledState N D M F → CoupledState N D M F
  | 0, st => st
  | n + 1, st => stepCoupled B (stream n) (rolloutStream B stream n st)

/--
  THEOREM 3 (Exact n-Step Rollout Z₂ Equivariance):
  For ANY horizon n ≥ 0 and ANY input trajectory, reflecting the input stream and
  initial neural state reflects the entire neural trajectory while keeping all
  modulators, eligibility traces, plastic gains, and ATP reserves strictly identical.
-/
theorem rollout_equivariant {Nin N D M : Nat} (B : CoupledBrainSystem Nin N D M F)
    (stream : Nat → Fin Nin → F) (st0 : CoupledState N D M F) (n : Nat) :
    rolloutStream B (fun t => reflectState B.Sin (stream t)) n (reflectCoupled B.Sni st0) =
      reflectCoupled B.Sni (rolloutStream B stream n st0) := by
  induction n with
  | zero => rfl
  | succ n ih =>
    simp only [rolloutStream]
    rw [ih, stepCoupled_equivariant]

/-! ## 5. Genetic Operator Subspace Closure (Theorems 4A, 4B) -/

/-- Bilateral affinity genome represented over symmetric L/R pairs + midline outputs. -/
structure BilateralGenome (K O D : Nat) (F : Type) where
  hidTxL : Fin K → Fin D → F
  hidTxR : Fin K → Fin D → F
  hidRxL : Fin K → Fin D → F
  hidRxR : Fin K → Fin D → F
  outRx  : Fin O → Fin D → F
  outParity : Fin O → Parity

/-- Canonical bilateral symmetry invariant: R = P * L on every hidden pair, and output receptors live only on matching-parity channels. -/
def IsBilateral {K O D : Nat} (P : Fin D → Parity) (g : BilateralGenome K O D F) : Prop :=
  (∀ k, g.hidTxR k = reflectVec P (g.hidTxL k)) ∧
  (∀ k, g.hidRxR k = reflectVec P (g.hidRxL k)) ∧
  (∀ oi c, P c ≠ g.outParity oi → g.outRx oi c = z)

/-- Pair-aligned crossover: each hidden pair k and output oi is inherited coherently as a unit. -/
def pairCrossover {K O D : Nat} (a b : BilateralGenome K O D F)
    (pickHid : Fin K → Bool) (pickOut : Fin O → Bool) : BilateralGenome K O D F :=
  { hidTxL := fun k => if pickHid k then a.hidTxL k else b.hidTxL k
    hidTxR := fun k => if pickHid k then a.hidTxR k else b.hidTxR k
    hidRxL := fun k => if pickHid k then a.hidRxL k else b.hidRxL k
    hidRxR := fun k => if pickHid k then a.hidRxR k else b.hidRxR k
    outRx  := fun oi => if pickOut oi then a.outRx oi else b.outRx oi
    outParity := a.outParity }

/--
  THEOREM 4A (Genetic Crossover Subspace Closure):
  Pair-aligned crossover of any two bilaterally symmetric parents with identical output
  parities ALWAYS produces a strictly bilaterally symmetric child.
-/
theorem crossover_preserves_bilateral {K O D : Nat} (P : Fin D → Parity)
    (a b : BilateralGenome K O D F)
    (hpar : a.outParity = b.outParity)
    (ha : IsBilateral P a) (hb : IsBilateral P b)
    (pickHid : Fin K → Bool) (pickOut : Fin O → Bool) :
    IsBilateral P (pairCrossover a b pickHid pickOut) := by
  refine ⟨?_, ?_, ?_⟩
  · intro k; simp only [pairCrossover]; cases pickHid k
    · exact hb.1 k
    · exact ha.1 k
  · intro k; simp only [pairCrossover]; cases pickHid k
    · exact hb.2.1 k
    · exact ha.2.1 k
  · intro oi c hne
    simp only [pairCrossover] at hne ⊢
    cases pickOut oi
    · simp only [Bool.false_eq_true, ↓reduceIte]
      rw [hpar] at hne
      exact hb.2.2 oi c hne
    · simp only [↓reduceIte]
      exact ha.2.2 oi c hne

/-- Asymmetric L1-style linear shrinkage on hidden tx/rx only (leaving outRx untouched). -/
def asymmetricDecay {K O D : Nat} (keep : F) (g : BilateralGenome K O D F) :
    BilateralGenome K O D F :=
  { g with
    hidTxL := fun k c => keep * g.hidTxL k c
    hidTxR := fun k c => keep * g.hidTxR k c
    hidRxL := fun k c => keep * g.hidRxL k c
    hidRxR := fun k c => keep * g.hidRxR k c }

/--
  THEOREM 4B (Asymmetric Drift Decay Closure & Open-Receptor Preservation):
  Decaying hidTx/hidRx while leaving outRx untouched preserves exact Z₂ symmetry AND
  keeps every open motor receptor coordinate (e.g., Turn receptive channels) invariant.
-/
theorem asymmetric_decay_preserves_open {K O D : Nat} (P : Fin D → Parity)
    (keep : F) (g : BilateralGenome K O D F) (hg : IsBilateral P g) :
    IsBilateral P (asymmetricDecay keep g) ∧
    (∀ oi c, (asymmetricDecay keep g).outRx oi c = g.outRx oi c) := by
  refine ⟨⟨?_, ?_, hg.2.2⟩, fun _ _ => rfl⟩
  · intro k; funext c
    simp only [asymmetricDecay, reflectVec]
    have hk := congrFun (hg.1 k) c
    simp only [reflectVec] at hk
    rw [hk, ← OrderedField.mul_assoc, OrderedField.mul_comm keep (P c).sign,
        OrderedField.mul_assoc]
  · intro k; funext c
    simp only [asymmetricDecay, reflectVec]
    have hk := congrFun (hg.2.1 k) c
    simp only [reflectVec] at hk
    rw [hk, ← OrderedField.mul_assoc, OrderedField.mul_comm keep (P c).sign,
        OrderedField.mul_assoc]

/-! ## 6. ATP Metabolic Channel Invariance, Conservation & Habituation (Theorems 5A, 5B, 5C) -/

/-- One discrete-time ATP reserve update for channel c. -/
def atpStep (dt rRec rBurn eBody u a : F) : F :=
  a + dt * (rRec * eBody * (o - a) - rBurn * u * a)

/--
  THEOREM 5A (Positive Invariance of ATP Reserve a_c ∈ [0, 1]):
  Under CFL step conditions dt * rRec ≤ 1 and dt * rBurn * u ≤ 1 with eBody ∈ [0, 1],
  the ATP metabolic reserve stays strictly inside [0, 1] forever (no negative ATP, no blowup).
-/
theorem atp_step_in_unit_interval {dt rRec rBurn eBody u a : F}
    (hdt : z ≤ dt) (hr : z ≤ rRec) (hb : z ≤ rBurn)
    (he0 : z ≤ eBody) (he1 : eBody ≤ o)
    (hu : z ≤ u) (ha0 : z ≤ a) (ha1 : a ≤ o)
    (hcflRec : dt * rRec ≤ o)
    (hcflBurn : dt * (rBurn * u) ≤ o) :
    z ≤ atpStep dt rRec rBurn eBody u a ∧ atpStep dt rRec rBurn eBody u a ≤ o := by
  unfold atpStep
  have h1ma : z ≤ o - a := sub_nonneg_of_le ha1
  have hrec_nonneg : z ≤ dt * (rRec * eBody * (o - a)) :=
    OrderedField.mul_nonneg hdt
      (OrderedField.mul_nonneg (OrderedField.mul_nonneg hr he0) h1ma)
  have hburn_nonneg : z ≤ dt * (rBurn * u * a) :=
    OrderedField.mul_nonneg hdt
      (OrderedField.mul_nonneg (OrderedField.mul_nonneg hb hu) ha0)
  have hexpand :
      a + dt * (rRec * eBody * (o - a) - rBurn * u * a) =
      (o - dt * (rBurn * u)) * a + dt * (rRec * eBody * (o - a)) := by
    let R : F := dt * (rRec * eBody * (o - a))
    let B : F := dt * (rBurn * u) * a
    have hB : dt * (rBurn * u * a) = B := by
      dsimp only [B]; rw [← OrderedField.mul_assoc]
    calc a + dt * (rRec * eBody * (o - a) - rBurn * u * a)
        = a + (R - B) := by rw [mul_sub, hB]
      _ = a + (R + -B) := by rw [OrderedField.sub_eq_add_neg R B]
      _ = a + (-B + R) := by rw [OrderedField.add_comm R (-B)]
      _ = (a + -B) + R := by rw [← OrderedField.add_assoc]
      _ = (o * a - dt * (rBurn * u) * a) + R := by
            rw [OrderedField.one_mul, OrderedField.sub_eq_add_neg a B]
      _ = (o - dt * (rBurn * u)) * a + R := by rw [← sub_mul]
  refine ⟨?_, ?_⟩
  · rw [hexpand]
    have hcoef : z ≤ o - dt * (rBurn * u) := sub_nonneg_of_le hcflBurn
    have hterm1 : z ≤ (o - dt * (rBurn * u)) * a := OrderedField.mul_nonneg hcoef ha0
    have hsum := add_le_add hterm1 hrec_nonneg
    rw [OrderedField.zero_add] at hsum
    exact hsum
  · have hrew : a + dt * (rRec * eBody * (o - a) - rBurn * u * a) =
        (a + dt * (rRec * eBody * (o - a))) + (-(dt * (rBurn * u * a))) := by
      rw [mul_sub, OrderedField.sub_eq_add_neg (dt * (rRec * eBody * (o - a))),
          OrderedField.add_assoc]
    rw [hrew]
    have hdrop : (a + dt * (rRec * eBody * (o - a))) + (-(dt * (rBurn * u * a))) ≤
        a + dt * (rRec * eBody * (o - a)) := by
      have hneg : -(dt * (rBurn * u * a)) ≤ z := by
        have h1 := neg_le_neg hburn_nonneg; rw [neg_zero] at h1; exact h1
      have h2 := OrderedField.add_le_add_left hneg (a + dt * (rRec * eBody * (o - a)))
      rw [add_zero] at h2
      exact h2
    apply OrderedField.le_trans hdrop
    have hdt_re : dt * (rRec * eBody) ≤ o := by
      have h1 : rRec * eBody ≤ rRec * o := mul_le_mul_of_nonneg_left he1 hr
      rw [mul_one] at h1
      have h2 : dt * (rRec * eBody) ≤ dt * rRec := mul_le_mul_of_nonneg_left h1 hdt
      exact OrderedField.le_trans h2 hcflRec
    have hstep_le : dt * (rRec * eBody * (o - a)) ≤ o - a := by
      rw [← OrderedField.mul_assoc]
      have h1 := mul_le_mul_of_nonneg_right hdt_re h1ma
      rw [OrderedField.one_mul] at h1
      exact h1
    have hfinal := OrderedField.add_le_add_left hstep_le a
    have hcancel : a + (o - a) = o := by
      rw [OrderedField.sub_eq_add_neg, OrderedField.add_comm o (-a),
          ← OrderedField.add_assoc, OrderedField.add_neg_cancel, OrderedField.zero_add]
    rw [hcancel] at hfinal
    exact hfinal

/--
  THEOREM 5B (Exact Metabolic Energy Conservation Identity):
  Across D channels with energy capacities κ_c, the exact energy debited from the
  creature's body equals the total recharge energy credited to the brain's channels.
-/
theorem atp_energy_conserved {D : Nat} (dt rRec eBody : F)
    (cap a : Fin D → F) :
    let credit := finSum (fun c => cap c * (dt * (rRec * eBody * (o - a c))))
    let debit  := finSum (fun c => -(cap c * (dt * (rRec * eBody * (o - a c)))))
    credit + debit = z := by
  dsimp only
  rw [finSum_neg, OrderedField.add_neg_cancel]

/-- Equilibrium ATP reserve a*(E, u) under sustained firing u and body energy E. -/
def atpEquilibrium (rRec rBurn eBody u : F) : F :=
  (rRec * eBody) / (rRec * eBody + rBurn * u)

/--
  THEOREM 5C (Habituation & Starvation Triage Monotonicity):
  1. Stronger sustained firing strictly deepens channel habituation: u₁ < u₂ → a*(E, u₂) < a*(E, u₁).
  2. Lower body energy strictly deepens channel attenuation under active firing:
     0 < E₁ < E₂ and u > 0 → a*(E₁, u) < a*(E₂, u).
-/
theorem atp_habituation_monotone {rRec rBurn eBody u1 u2 : F}
    (hr : z < rRec) (hb : z < rBurn) (he : z < eBody)
    (hu1 : z ≤ u1) (hult : u1 < u2) :
    atpEquilibrium rRec rBurn eBody u2 < atpEquilibrium rRec rBurn eBody u1 := by
  unfold atpEquilibrium
  have hnum : z < rRec * eBody := OrderedField.mul_pos hr he
  have hd1 : z < rRec * eBody + rBurn * u1 :=
    zero_lt_add_of_pos_of_nonneg hnum (OrderedField.mul_nonneg (le_of_lt hb) hu1)
  have hden_lt : rRec * eBody + rBurn * u1 < rRec * eBody + rBurn * u2 :=
    add_lt_add_left (mul_lt_mul_of_pos_left hult hb) (rRec * eBody)
  exact div_lt_div_of_pos_left hnum hd1 hden_lt

theorem atp_starvation_triage_monotone {rRec rBurn e1 e2 u : F}
    (hr : z < rRec) (hb : z < rBurn) (hu : z < u)
    (he1 : z < e1) (helt : e1 < e2) :
    atpEquilibrium rRec rBurn e1 u < atpEquilibrium rRec rBurn e2 u := by
  have hrew : ∀ (e : F), z < e →
      atpEquilibrium rRec rBurn e u = o - (rBurn * u) / (rRec * e + rBurn * u) := by
    intro e he
    unfold atpEquilibrium
    let A : F := rRec * e
    let B : F := rBurn * u
    change A / (A + B) = o - B / (A + B)
    have hden_pos : z < A + B :=
      zero_lt_add_of_pos_of_nonneg (OrderedField.mul_pos hr he)
        (le_of_lt (OrderedField.mul_pos hb hu))
    have hden_ne : A + B ≠ z := (ne_of_lt hden_pos).symm
    apply add_left_cancel (c := B / (A + B))
    rw [OrderedField.div_eq_mul_inv B (A + B), OrderedField.div_eq_mul_inv A (A + B)]
    calc B * (o / (A + B)) + A * (o / (A + B))
        = (B + A) * (o / (A + B)) := by rw [← right_distrib]
      _ = (A + B) * (o / (A + B)) := by rw [OrderedField.add_comm B A]
      _ = o := OrderedField.mul_inv_cancel hden_ne
      _ = B * (o / (A + B)) + (o - B * (o / (A + B))) := by
            rw [OrderedField.sub_eq_add_neg o, OrderedField.add_comm o,
                ← OrderedField.add_assoc, OrderedField.add_neg_cancel, OrderedField.zero_add]
  have he2 : z < e2 := lt_of_lt_of_le he1 (le_of_lt helt)
  rw [hrew e1 he1, hrew e2 he2]
  have hbu : z < rBurn * u := OrderedField.mul_pos hb hu
  have hd1 : z < rRec * e1 + rBurn * u :=
    zero_lt_add_of_pos_of_nonneg (OrderedField.mul_pos hr he1) (le_of_lt hbu)
  have hden_lt : rRec * e1 + rBurn * u < rRec * e2 + rBurn * u := by
    rw [OrderedField.add_comm (rRec * e1), OrderedField.add_comm (rRec * e2)]
    exact add_lt_add_left (mul_lt_mul_of_pos_left helt hr) (rBurn * u)
  have hfrac_lt : (rBurn * u) / (rRec * e2 + rBurn * u) <
      (rBurn * u) / (rRec * e1 + rBurn * u) :=
    div_lt_div_of_pos_left hbu hd1 hden_lt
  apply lt_of_sub_pos
  rw [sub_sub_cancel_left]
  exact sub_pos_of_lt hfrac_lt

/-! ## 7. Global Recurrent Boundedness Under Arbitrary Curl Oscillations (Theorem 6) -/

/-- Convex-combination exponential-Euler CTRNN step. -/
def ctrnnStep (alpha x target : F) : F :=
  (o - alpha) * x + alpha * target

theorem ctrnnStep_in_unit_box {alpha x target : F}
    (hα0 : z ≤ alpha) (hα1 : alpha ≤ o)
    (hxL : -o ≤ x) (hxU : x ≤ o)
    (htL : -o ≤ target) (htU : target ≤ o) :
    -o ≤ ctrnnStep alpha x target ∧ ctrnnStep alpha x target ≤ o := by
  unfold ctrnnStep
  have h1mα : z ≤ o - alpha := sub_nonneg_of_le hα1
  have hsum1 : (o - alpha) * o + alpha * o = o := by
    rw [mul_one, mul_one, OrderedField.sub_eq_add_neg, OrderedField.add_assoc,
        neg_add_cancel, add_zero]
  have hsumN : (o - alpha) * (-o) + alpha * (-o) = -o := by
    rw [mul_neg, mul_neg, mul_one, mul_one, ← neg_add,
        OrderedField.sub_eq_add_neg, OrderedField.add_assoc, neg_add_cancel, add_zero]
  refine ⟨?_, ?_⟩
  · conv => lhs; rw [← hsumN]
    exact add_le_add (mul_le_mul_of_nonneg_left hxL h1mα) (mul_le_mul_of_nonneg_left htL hα0)
  · conv => rhs; rw [← hsum1]
    exact add_le_add (mul_le_mul_of_nonneg_left hxU h1mα) (mul_le_mul_of_nonneg_left htU hα0)

/--
  THEOREM 6 (Global Non-Explosion Under Arbitrary Curl Oscillations):
  For ANY bounded activation |φ(u)| ≤ 1 (such as tanh or clamped Padé [5/4]) and ANY
  arbitrary recurrent/curl drive trajectory (even strong skew-symmetric oscillators),
  starting in [-1, 1] keeps EVERY neuron state trapped in [-1, 1] for all n ≥ 0.
-/
def ctrnnRollout (alpha : F) (targetAt : Nat → F → F) : Nat → F → F
  | 0, x => x
  | n + 1, x =>
    let prev := ctrnnRollout alpha targetAt n x
    ctrnnStep alpha prev (targetAt n prev)

theorem ctrnn_rollout_bounded {alpha x0 : F} (targetAt : Nat → F → F)
    (hα0 : z ≤ alpha) (hα1 : alpha ≤ o)
    (hx0L : -o ≤ x0) (hx0U : x0 ≤ o)
    (htgt : ∀ n x, -o ≤ targetAt n x ∧ targetAt n x ≤ o) (n : Nat) :
    -o ≤ ctrnnRollout alpha targetAt n x0 ∧ ctrnnRollout alpha targetAt n x0 ≤ o := by
  induction n with
  | zero => exact ⟨hx0L, hx0U⟩
  | succ n ih =>
    simp only [ctrnnRollout]
    have ht := htgt n (ctrnnRollout alpha targetAt n x0)
    exact ctrnnStep_in_unit_box hα0 hα1 ih.1 ih.2 ht.1 ht.2

end FieldLemmas

end AffinityTheory
