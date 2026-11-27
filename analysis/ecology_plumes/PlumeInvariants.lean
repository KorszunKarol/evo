import Std

/-! Dependency-free finite-volume and receptor algebra. The standard library has
no real-analysis library. Scalar laws below are explicit parameters, including
the usual logarithm laws and elementary epsilon-N limit rules. No assumptions
about transport, EMA trajectories, reflection or sensory outputs are made. -/
namespace Plume

class Scalar (R : Type) [OfNat R 0] [OfNat R 1] [OfNat R 2]
    extends Add R, Sub R, Mul R, Div R, LE R, LT R where
  addA (a b c : R) : (a+b)+c = a+(b+c)
  addC (a b : R) : a+b = b+a
  addZ (a : R) : a+0 = a
  mulA (a b c : R) : (a*b)*c = a*(b*c)
  mulC (a b : R) : a*b = b*a
  mulZ (a : R) : a*0 = 0
  oneMul (a : R) : 1*a = a
  dist (a b c : R) : a*(b+c) = a*b+a*c
  distSub (a b c : R) : (a-b)*c = a*c-b*c
  cancel (a b : R) : (a-b)+b = a
  subSelf (a : R) : a-a = 0
  subAdd (a b c : R) : (a+c)-(b+c) = a-b
  subSub (a b c : R) : (a-c)-(b-c) = a-b
  mulDiv (a b c : R) : a*(b/c) = (a*b)/c
  zeroNN : (0 : R) ≤ 0
  plusNN {a b : R} : 0 ≤ a → 0 ≤ b → 0 ≤ a+b
  prodNN {a b : R} : 0 ≤ a → 0 ≤ b → 0 ≤ a*b
  diffNN {a b : R} : b ≤ a → 0 ≤ a-b
  prodPos {a b : R} : 0 < a → 0 < b → 0 < a*b
  compNN {a : R} : a ≤ 1 → 0 ≤ 1-a
  compLt {a : R} : 0 < a → 1-a < 1

open Scalar
variable {R : Type} [OfNat R 0] [OfNat R 1] [OfNat R 2] [Scalar R]

instance : Std.Associative (α := R) (· + ·) := ⟨addA⟩
instance : Std.Commutative (α := R) (· + ·) := ⟨addC⟩

def total {I : Type} (xs : List I) (f : I → R) : R :=
  match xs with
  | [] => 0
  | x :: rest => f x + total rest f

private theorem totalZero {I : Type} (xs : List I) : total xs (fun _ => (0 : R)) = 0 := by
  induction xs with
  | nil => rfl
  | cons x xs ih => simp only [total, ih, addZ]

private theorem totalAdd {I : Type} (xs : List I) (f g : I → R) :
    total xs (fun i => f i + g i) = total xs f + total xs g := by
  induction xs with
  | nil => simp [total, addZ]
  | cons x xs ih =>
    simp only [total, ih]
    ac_rfl

private theorem totalScale {I : Type} (xs : List I) (a : R) (f : I → R) :
    total xs (fun i => a*f i) = a*total xs f := by
  induction xs with
  | nil => simp [total, mulZ]
  | cons x xs ih => simp only [total, ih, dist]

private theorem transpose {I J : Type} (xs : List I) (ys : List J) (f : I → J → R) :
    total xs (fun i => total ys (f i)) = total ys (fun j => total xs (fun i => f i j)) := by
  induction xs with
  | nil => simp only [total, totalZero]
  | cons x xs ih => simp only [total, totalAdd, ih]

private theorem totalNN {I : Type} (xs : List I) (f : I → R) (h : ∀ i, 0 ≤ f i) :
    0 ≤ total xs f := by
  induction xs with
  | nil => exact zeroNN
  | cons x xs ih => exact plusNN (h x) ih

abbrev Cell (w h : Nat) := Fin w × Fin h

def cells (w h : Nat) : List (Cell w h) :=
  (List.finRange w).flatMap fun i => (List.finRange h).map fun j => (i,j)

/-- Only internal shared faces exist: impermeable outside faces. -/
def face {w h : Nat} (i j : Cell w h) : Bool :=
  (i.1 == j.1 && (i.2.val+1 == j.2.val || j.2.val+1 == i.2.val)) ||
  (i.2 == j.2 && (i.1.val+1 == j.1.val || j.1.val+1 == i.1.val))

/-- a = dt/dx, d = D dt/dx². u i j is oriented out of i. -/
def donor {w h : Nat} [DecidableLE R] (a d : R) (u : Cell w h → Cell w h → R)
    (i j : Cell w h) : R :=
  if face i j then d + a*(if 0 ≤ u i j then u i j else 0) else 0

private theorem donorNN {w h : Nat} [DecidableLE R] (a d : R)
    (u : Cell w h → Cell w h → R) (ha : 0 ≤ a) (hd : 0 ≤ d) (i j : Cell w h) :
    0 ≤ donor a d u i j := by
  unfold donor
  split
  · apply plusNN hd
    apply prodNN ha
    split
    · assumption
    · exact zeroNN
  · exact zeroNN

section Transport
variable {I : Type} (xs : List I) (b : I → I → R)

/-- death is lambda*dt and s is the amount added after this step. -/
def step (death : R) (c s : I → R) (i : I) : R :=
  ((1-death) - total xs (b i))*c i + total xs (fun j => b j i*c j) + s i

theorem massBalance (death : R) (c s : I → R) :
    total xs (step xs b death c s) = (1-death)*total xs c + total xs s := by
  unfold step
  rw [totalAdd, totalAdd, transpose xs xs (fun i j => b j i*c j)]
  have gather (i : I) : total xs (fun j => b i j*c i) = total xs (b i)*c i := by
    rw [show (fun j => b i j*c i) = (fun j => c i*b i j) from funext (fun j => mulC _ _)]
    rw [totalScale, mulC]
  have gathered : (fun i => total xs (fun j => b i j*c i)) =
      (fun i => total xs (b i)*c i) := funext gather
  rw [gathered, ← totalAdd]
  simp only [distSub (1-death) _ _, cancel, totalScale]

theorem positiveStep (death : R) (c s : I → R) (hb : ∀ i j, 0 ≤ b i j)
    (hc : ∀ i, 0 ≤ c i) (hs : ∀ i, 0 ≤ s i)
    (cfl : ∀ i, total xs (b i) ≤ 1-death) (i : I) : 0 ≤ step xs b death c s i :=
  plusNN (plusNN (prodNN (diffNN (cfl i)) (hc i))
    (totalNN xs _ (fun j => prodNN (hb j i) (hc j)))) (hs i)

end Transport

/-- The result is stronger than the solenoidal case: no divergence condition
is needed for positivity or total mass. In an incompressible field the
incoming and outgoing coefficients ALSO agree cell by cell (see below). -/
theorem grid_invariants {w h : Nat} [DecidableLE R] (a d death : R)
    (u : Cell w h → Cell w h → R) (c s : Cell w h → R)
    (ha : 0 ≤ a) (hd : 0 ≤ d) (hc : ∀ i, 0 ≤ c i) (hs : ∀ i, 0 ≤ s i)
    (cfl : ∀ i, total (cells w h) (donor a d u i) ≤ 1-death) :
    let update := step (cells w h) (donor a d u) death c s
    (∀ i, 0 ≤ update i) ∧
      total (cells w h) update = (1-death)*total (cells w h) c + total (cells w h) s :=
  ⟨positiveStep _ _ _ _ _ (donorNN a d u ha hd) hc hs cfl, massBalance ..⟩

theorem solenoidal_uniform {I : Type} (xs : List I) (b : I → I → R) (death k : R)
    (balanced : ∀ i, total xs (fun j => b j i) = total xs (b i)) (i : I) :
    step xs b death (fun _ => k) (fun _ => 0) i = (1-death)*k := by
  unfold step
  simp only [addZ, mulC (b _ _) k, totalScale, balanced, mulC k (total xs _), distSub, cancel]

/-- For the implementation's operator split, transport first, multiply the
remaining mass by k = exp(-lambda*dt), then inject the source. -/
theorem split_closed_mass {I : Type} (xs : List I) (b : I → I → R) (k : R) (c s : I → R) :
    total xs (fun i => k*(step xs b 0 c (fun _ => 0) i) + s i) =
    k*total xs c + total xs s := by
  have oneSubZero : (1:R)-0 = 1 := by
    have h := cancel (1:R) 0
    rwa [addZ] at h
  rw [totalAdd, totalScale, massBalance, totalZero, addZ, oneSubZero, oneMul]

/-! Olfaction. State at time n sees c_n before updating. -/
abbrev Pair (R : Type) := R × R
def flip (p : Pair R) : Pair R := (p.2,p.1)
def mean (p : Pair R) : R := (p.1+p.2)/2
def ema (g m c : R) : R := (1-g)*m + g*c
def target (shared : Bool) (p : Pair R) : Pair R :=
  if shared then (mean p, mean p) else p

def update (shared : Bool) (g : R) (m c : Pair R) : Pair R :=
  let t := target shared c
  (ema g m.1 t.1, ema g m.2 t.2)

def state (shared : Bool) (g : R) (m : Pair R) (c : Nat → Pair R) : Nat → Pair R
  | 0 => m
  | n+1 => update shared g (state shared g m c n) (c n)

def sense (log : R → R) (e c m : R) : R := log (c+e) - log (m+e)
def readout (log : R → R) (e : R) (c m : Pair R) : Pair R :=
  (sense log e c.1 m.1, sense log e c.2 m.2)
def scale (k : R) (p : Pair R) : Pair R := (k*p.1,k*p.2)

theorem flip_twice {A : Type} (p : Pair A) : flip (flip p) = p := rfl

theorem reflect_update (sh : Bool) (g : R) (m c : Pair R) :
    update sh g (flip m) (flip c) = flip (update sh g m c) := by
  cases sh <;> simp [update, target, flip, mean, addC c.2 c.1]

theorem reflect_state (sh : Bool) (g : R) (m : Pair R) (c : Nat → Pair R) (n : Nat) :
    state sh g (flip m) (fun t => flip (c t)) n = flip (state sh g m c n) := by
  induction n with
  | zero => rfl
  | succ n ih => simp only [state, ih, reflect_update]

theorem reflect_readout (log : R → R) (e : R) (c m : Pair R) :
    readout log e (flip c) (flip m) = flip (readout log e c m) := rfl

theorem shared_soma (g m : R) (c : Nat → Pair R) (n : Nat) :
    (state true g (m,m) c n).1 = (state true g (m,m) c n).2 := by
  induction n with
  | zero => rfl
  | succ n ih => simp [state, update, target, ih]

private theorem emaScale (g k m c : R) : ema g (k*m) (k*c) = k*ema g m c := by
  unfold ema
  rw [dist, ← mulA, mulC (1-g) k, mulA, ← mulA g, mulC g k, mulA]

theorem scale_state (sh : Bool) (g k : R) (m : Pair R) (c : Nat → Pair R) (n : Nat) :
    state sh g (scale k m) (fun t => scale k (c t)) n = scale k (state sh g m c n) := by
  induction n with
  | zero => rfl
  | succ n ih =>
    simp only [state, ih]
    cases sh <;> simp [update, target, scale, mean, ← dist, ← mulDiv, emaScale]

/-- Standard real logarithm laws, restricted to positive arguments. -/
structure LogLaws (log : R → R) : Prop where
  product {a b : R} : 0 < a → 0 < b → log (a*b) = log a + log b
  quotient {a b : R} : 0 < a → 0 < b → log (a/b) = log a - log b

theorem scale_sense {log : R → R} (law : LogLaws log) {k c m : R}
    (hk : 0 < k) (hc : 0 < c) (hm : 0 < m) :
    sense log 0 (k*c) (k*m) = sense log 0 c m := by
  simp only [sense, addZ, law.product hk hc, law.product hk hm]
  rw [addC (log k) (log c), addC (log k) (log m), subAdd]

theorem trajectory_scale {log : R → R} (law : LogLaws log) (sh : Bool) (g k : R)
    (m : Pair R) (c : Nat → Pair R) (n : Nat) (hk : 0 < k)
    (hc : 0 < (c n).1 ∧ 0 < (c n).2)
    (hm : 0 < (state sh g m c n).1 ∧ 0 < (state sh g m c n).2) :
    readout log 0 (scale k (c n)) (state sh g (scale k m) (fun t => scale k (c t)) n) =
    readout log 0 (c n) (state sh g m c n) := by
  rw [scale_state]
  exact Prod.ext (scale_sense law hk hc.1 hm.1) (scale_sense law hk hc.2 hm.2)

theorem shared_stereo {log : R → R} (law : LogLaws log) (e l r m : R)
    (hl : 0 < l+e) (hr : 0 < r+e) :
    sense log e l m - sense log e r m = log ((l+e)/(r+e)) := by
  rw [sense, sense, subSub, law.quotient hl hr]

def power (r : R) : Nat → R
  | 0 => 1
  | n+1 => r*power r n

def steadyEMA (g m c : R) : Nat → R
  | 0 => m
  | n+1 => ema g (steadyEMA g m c n) c

private theorem emaError (g m c : R) : ema g m c - c = (1-g)*(m-c) := by
  have fix : (1-g)*c + g*c = c := by rw [distSub, oneMul, cancel]
  calc
    _ = ((1-g)*m + g*c) - ((1-g)*c + g*c) := congrArg (ema g m c - ·) fix.symm
    _ = (1-g)*m - (1-g)*c := subAdd ..
    _ = (1-g)*(m-c) := by rw [mulC (1-g) (m-c), distSub m c (1-g), mulC m, mulC c]

theorem steady_error (g m c : R) (n : Nat) :
    steadyEMA g m c n - c = power (1-g) n * (m-c) := by
  induction n with
  | zero => simp only [steadyEMA, power, oneMul]
  | succ n ih => rw [steadyEMA, emaError, ih, power, mulA]

def tends (f : Nat → R) (b : R) : Prop :=
  ∀ e : R, 0 < e → ∃ N : Nat, ∀ n, N ≤ n → b-e < f n ∧ f n < b+e

/-- Ordinary analytic facts for real sequences. 'geom' is the geometric-series
limit; 'logCont' only requires positive limit, hence eventually positive terms. -/
structure LimitLaws (log : R → R) : Prop where
  geom {r : R} : 0 ≤ r → r < 1 → tends (power r) 0
  const (a : R) : tends (fun _ => a) a
  add {f h : Nat → R} {a b : R} : tends f a → tends h b → tends (fun n => f n+h n) (a+b)
  sub {f h : Nat → R} {a b : R} : tends f a → tends h b → tends (fun n => f n-h n) (a-b)
  mulConst {f : Nat → R} {a : R} (k : R) : tends f a → tends (fun n => f n*k) (a*k)
  logCont {f : Nat → R} {a : R} : 0 < a → tends f a → tends (fun n => log (f n)) (log a)

theorem background_tends {log : R → R} (laws : LimitLaws log) (g m c : R)
    (hg : 0 < g) (hg' : g ≤ 1) : tends (steadyEMA g m c) c := by
  have h := laws.mulConst (m-c) (laws.geom (compNN hg') (compLt hg))
  rw [mulC (0:R), mulZ] at h
  have hadd := laws.add h (laws.const c)
  rw [addC (0:R), addZ] at hadd
  simpa only [← steady_error, cancel] using hadd

/-- The positive-floor observation approaches the zero-floor observation for
any regularizer sequence tending to zero and positive concentration/background. -/
theorem floor_limit {log : R → R} (laws : LimitLaws log) {eps : Nat → R} {c m : R}
    (he : tends eps 0) (hc : 0 < c) (hm : 0 < m) :
    tends (fun n => sense log (eps n) c m) (sense log 0 c m) := by
  have hc' := laws.add (laws.const c) he
  have hm' := laws.add (laws.const m) he
  rw [addZ] at hc' hm'
  simpa only [sense, addZ] using laws.sub (laws.logCont hc hc') (laws.logCont hm hm')

theorem sense_tends_zero {log : R → R} (laws : LimitLaws log) (g e m c : R)
    (hg : 0 < g) (hg' : g ≤ 1) (hc : 0 < c+e) :
    tends (fun n => sense log e c (steadyEMA g m c n)) 0 := by
  have h := laws.add (background_tends laws g m c hg hg') (laws.const e)
  have hy := laws.sub (laws.const (log (c+e))) (laws.logCont hc h)
  simpa only [sense, subSelf] using hy

theorem independent_state (g : R) (m c : Pair R) (n : Nat) :
    state false g m (fun _ => c) n =
      (steadyEMA g m.1 c.1 n, steadyEMA g m.2 c.2 n) := by
  induction n with
  | zero => rfl
  | succ n ih => simp [state, update, target, steadyEMA, ih]

theorem independent_stereo_tends_zero {log : R → R} (laws : LimitLaws log)
    (g e : R) (m c : Pair R) (hg : 0 < g) (hg' : g ≤ 1)
    (hl : 0 < c.1+e) (hr : 0 < c.2+e) :
    tends (fun n =>
      let y := readout log e c (state false g m (fun _ => c) n)
      y.1-y.2) 0 := by
  have h := laws.sub (sense_tends_zero laws g e m.1 c.1 hg hg' hl)
                     (sense_tends_zero laws g e m.2 c.2 hg hg' hr)
  simpa only [independent_state, readout, subSelf] using h

end Plume
