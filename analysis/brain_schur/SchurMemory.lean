import AffinityTheory

namespace SchurMemory

open AffinityTheory

variable {F : Type} [AffinityTheory.OrderedField F]

/- A = I + M commutes with bilateral reflection whenever M has no cross-parity entries.
   No skew-symmetry premise is used, so the result also covers symmetric and triangular M. -/
theorem general_matrix_reflect_equivariant {D : Nat}
    (P : Fin D → AffinityTheory.Parity)
    (M : Fin D → Fin D → F)
    (hM : AffinityTheory.ParityPreserving P M)
    (x : Fin D → F) :
    AffinityTheory.applyCurl M (AffinityTheory.reflectVec P x) =
      AffinityTheory.reflectVec P (AffinityTheory.applyCurl M x) := by
  exact AffinityTheory.applyCurl_comm_reflect P M hM x

theorem general_affinity_reflect_invariant {D : Nat}
    (P : Fin D → AffinityTheory.Parity)
    (M : Fin D → Fin D → F)
    (hM : AffinityTheory.ParityPreserving P M)
    (tx rx : Fin D → F) :
    AffinityTheory.curlAff M (AffinityTheory.reflectVec P tx)
        (AffinityTheory.reflectVec P rx) =
      AffinityTheory.curlAff M tx rx :=
  AffinityTheory.curlAff_reflect_invariant P M hM tx rx

/- Natural scalar multiplication and powers are defined explicitly because
   AffinityTheory intentionally uses its own minimal ordered-field interface. -/
def natMul : Nat → F → F
  | 0, _ => AffinityTheory.OrderedField.zero
  | n + 1, x => natMul n x + x

def powF (r : F) : Nat → F
  | 0 => AffinityTheory.OrderedField.one
  | n + 1 => r * powF r n

def jordanOff (r b : F) : Nat → F
  | 0 => AffinityTheory.OrderedField.zero
  | n + 1 => r * jordanOff r b n + b * powF r n

theorem natMul_zero (x : F) : natMul 0 x = AffinityTheory.OrderedField.zero := rfl

theorem natMul_succ (n : Nat) (x : F) : natMul (n + 1) x = natMul n x + x := rfl

theorem natMul_mul_left (n : Nat) (r x : F) :
    r * natMul n x = natMul n (r * x) := by
  induction n with
  | zero =>
      simp [natMul, AffinityTheory.mul_zero]
  | succ n ih =>
      rw [natMul_succ, natMul_succ, AffinityTheory.OrderedField.left_distrib, ih]

theorem powF_succ (r : F) (n : Nat) : powF r (n + 1) = r * powF r n := rfl

theorem jordanOff_closed (r b : F) (n : Nat) :
    jordanOff r b n = natMul n (b * powF r (n - 1)) := by
  induction n with
  | zero =>
      simp [jordanOff, natMul]
  | succ n ih =>
      cases n with
      | zero =>
          simp [jordanOff, natMul, powF, AffinityTheory.mul_zero,
            AffinityTheory.zero_mul]
      | succ k =>
          simp only [Nat.succ_sub_succ_eq_sub] at ih ⊢
          simp only [Nat.sub_zero] at ih ⊢
          rw [jordanOff, ih]
          rw [natMul_mul_left (n := k + 1) (r := r)
            (x := b * powF r k)]
          rw [show r * (b * powF r k) = b * powF r (k + 1) by
            calc r * (b * powF r k)
                = b * (r * powF r k) := by
                    rw [← AffinityTheory.OrderedField.mul_assoc,
                      AffinityTheory.OrderedField.mul_comm r b,
                      AffinityTheory.OrderedField.mul_assoc]
              _ = b * powF r (k + 1) := by rw [powF_succ]]
          rfl

theorem jordan_block_power_01 (a k : F) (n : Nat) :
    jordanOff (AffinityTheory.OrderedField.one - a) (a * k) (n + 1) =
      natMul (n + 1) ((a * k) * powF (AffinityTheory.OrderedField.one - a) n) := by
  rw [jordanOff_closed]
  simp

end SchurMemory
