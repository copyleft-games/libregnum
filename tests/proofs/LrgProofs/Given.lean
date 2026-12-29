/- SPDX-License-Identifier: AGPL-3.0-or-later -/
import LrgProofs.Step
import LrgProofs.Impulse

/-! How soft things touch since 0.45's second look, and how a rope lies.

C: `run_island` (`step.first`, `step.back`), `pay_back_all` (src/soft/lrg-soft-world.c), `pay_back`,
`_lrg_soft_body_assemble` (src/soft/lrg-soft-cage.c); `rest_on`, `take_lift` (src/physics/lrg-rope.c). -/

namespace Lrg

/-! ### the step in which something touches

`x' = x + h v'`.  What touches pushes by where the step ends (`g`, the slope of a convex potential).
Springs of a body push by `e' + back (e - e')`: by a share `back` from where it began.  `e` are how far
they are strained, linear in the places. -/

/-- Any number of points and springs, every step size, stiffness and mass: the step loses all of
`m dv^2 / 2`, and `(1/2 - back) k de^2` in each spring. -/
theorem touching_step {ι κ : Type*} [Fintype ι] [Fintype κ] (m x v x' v' g : ι → ℝ)
    (U : (ι → ℝ) → ℝ) (k e e' : κ → ℝ) (B : κ → ι → ℝ) (h back : ℝ)
    (hx : ∀ i, x' i = x i + h * v' i)
    (he : ∀ j, e' j - e j = ∑ i, B j i * (x' i - x i))
    (hv : ∀ i, m i * (v' i - v i)
      = -(h * (g i + ∑ j, k j * (e' j + back * (e j - e' j)) * B j i)))
    (hU : U x' + ∑ i, g i * (x i - x' i) ≤ U x) :
    (∑ i, m i * v' i ^ 2 / 2 + U x' + ∑ j, k j * e' j ^ 2 / 2)
      + ∑ i, m i * (v' i - v i) ^ 2 / 2 + ∑ j, (1 / 2 - back) * k j * (e' j - e j) ^ 2
      ≤ ∑ i, m i * v i ^ 2 / 2 + U x + ∑ j, k j * e j ^ 2 / 2 := by
  -- the work of the springs, by points and by springs
  have work : ∑ i, (∑ j, k j * (e' j + back * (e j - e' j)) * B j i) * (x' i - x i)
      = ∑ j, k j * (e' j + back * (e j - e' j)) * (e' j - e j) := by
    simp_rw [Finset.sum_mul]
    rw [Finset.sum_comm]
    refine Finset.sum_congr rfl fun j _ => ?_
    rw [he j, Finset.mul_sum]
    exact Finset.sum_congr rfl fun i _ => by ring
  have moving : ∑ i, m i * v' i ^ 2 / 2 + ∑ i, m i * (v' i - v i) ^ 2 / 2
      = ∑ i, m i * v i ^ 2 / 2 + ∑ i, g i * (x i - x' i)
        - ∑ i, (∑ j, k j * (e' j + back * (e j - e' j)) * B j i) * (x' i - x i) := by
    rw [← Finset.sum_add_distrib, ← Finset.sum_add_distrib, ← Finset.sum_sub_distrib]
    refine Finset.sum_congr rfl fun i _ => ?_
    linear_combination v' i * hv i
      + (g i + ∑ j, k j * (e' j + back * (e j - e' j)) * B j i) * hx i
  have strained : ∑ j, k j * e' j ^ 2 / 2 + ∑ j, (1 / 2 - back) * k j * (e' j - e j) ^ 2
      = ∑ j, k j * e j ^ 2 / 2 + ∑ j, k j * (e' j + back * (e j - e' j)) * (e' j - e j) := by
    rw [← Finset.sum_add_distrib, ← Finset.sum_add_distrib]
    exact Finset.sum_congr rfl fun j _ => by ring
  linarith

/-- `lost` of `pay_back_all`: `share` of `m dv^2 / 2` of those in `s`. -/
noncomputable def owed {ι : Type*} (s : Finset ι) (m v v' : ι → ℝ) (share : ℝ) : ℝ :=
  share * ∑ i ∈ s, m i * (v' i - v i) ^ 2 / 2

/-- What is given back goes to those in `s` alone: their speeds grow alike, by `more`. -/
noncomputable def given {ι : Type*} [DecidableEq ι] (s : Finset ι) (more : ℝ) (v' : ι → ℝ) : ι → ℝ :=
  fun i => if i ∈ s then (1 + more) * v' i else v' i

theorem given_only_to_them {ι : Type*} [DecidableEq ι] (s : Finset ι) (more : ℝ) (v' : ι → ℝ)
    (i : ι) (hi : i ∉ s) : given s more v' i = v' i := by simp [given, hi]

/-- And that is no more than they lost, whatever the cap (`SOFT_MOST_BACK`). -/
theorem given_is_owed {ι : Type*} [Fintype ι] [DecidableEq ι] (s : Finset ι) (m v' : ι → ℝ)
    (lost cap : ℝ) (hl : 0 ≤ lost) (hc : 0 ≤ cap)
    (hs : 0 < ∑ i ∈ s, m i * v' i ^ 2 / 2) :
    ∑ i, m i * given s (min (√(1 + lost / ∑ i ∈ s, m i * v' i ^ 2 / 2) - 1) cap) v' i ^ 2 / 2
      ≤ ∑ i, m i * v' i ^ 2 / 2 + lost := by
  set w := ∑ i ∈ s, m i * v' i ^ 2 / 2 with hw
  set more := min (√(1 + lost / w) - 1) cap with hmore
  have h0 : 0 ≤ lost / w := by positivity
  have h1 : 1 ≤ √(1 + lost / w) := by
    rw [show (1 : ℝ) = √1 by simp]
    exact Real.sqrt_le_sqrt (by simpa using h0)
  have h2 : 0 ≤ more := le_min (by linarith) hc
  have h3 : 1 + more ≤ √(1 + lost / w) := by
    have := min_le_left (√(1 + lost / w) - 1) cap
    linarith
  have h4 : (1 + more) ^ 2 ≤ 1 + lost / w := by
    have := Real.sq_sqrt (show (0 : ℝ) ≤ 1 + lost / w by linarith)
    nlinarith
  have h5 : w * (1 + more) ^ 2 ≤ w + lost := by
    have := mul_le_mul_of_nonneg_left h4 hs.le
    rwa [mul_add, mul_one, mul_div_cancel₀ _ hs.ne'] at this
  have split : ∀ f : ι → ℝ, ∑ i, f i = ∑ i ∈ s, f i + ∑ i ∈ sᶜ, f i := fun f =>
    (Finset.sum_add_sum_compl s f).symm
  rw [split, split (fun i => m i * v' i ^ 2 / 2)]
  have a : ∑ i ∈ s, m i * given s more v' i ^ 2 / 2 = w * (1 + more) ^ 2 := by
    rw [hw, Finset.sum_mul]
    exact Finset.sum_congr rfl fun i hi => by simp only [given, hi, ite_true]; ring
  have b : ∑ i ∈ sᶜ, m i * given s more v' i ^ 2 / 2 = ∑ i ∈ sᶜ, m i * v' i ^ 2 / 2 :=
    Finset.sum_congr rfl fun i hi => by
      simp only [given, Finset.mem_compl.1 hi, ite_false]
  rw [a, b]
  linarith

/-- The two together: after the step and what is given back there is no more than there was before the
step.  With `back` up to a half and `share` up to 1. -/
theorem touching_step_gives_no_more {ι κ : Type*} [Fintype ι] [Fintype κ] [DecidableEq ι]
    (s : Finset ι) (m x v x' v' g : ι → ℝ) (U : (ι → ℝ) → ℝ) (k e e' : κ → ℝ) (B : κ → ι → ℝ)
    (h back share cap : ℝ) (hm : ∀ i, 0 ≤ m i) (hk : ∀ j, 0 ≤ k j)
    (hb : back ≤ 1 / 2) (h0 : 0 ≤ share) (h1 : share ≤ 1) (hc : 0 ≤ cap)
    (hx : ∀ i, x' i = x i + h * v' i)
    (he : ∀ j, e' j - e j = ∑ i, B j i * (x' i - x i))
    (hv : ∀ i, m i * (v' i - v i)
      = -(h * (g i + ∑ j, k j * (e' j + back * (e j - e' j)) * B j i)))
    (hU : U x' + ∑ i, g i * (x i - x' i) ≤ U x)
    (hs : 0 < ∑ i ∈ s, m i * v' i ^ 2 / 2) :
    ∑ i, m i * given s (min (√(1 + owed s m v v' share / ∑ i ∈ s, m i * v' i ^ 2 / 2) - 1) cap)
          v' i ^ 2 / 2 + U x' + ∑ j, k j * e' j ^ 2 / 2
      ≤ ∑ i, m i * v i ^ 2 / 2 + U x + ∑ j, k j * e j ^ 2 / 2 := by
  have step := touching_step m x v x' v' g U k e e' B h back hx he hv hU
  have part : ∑ i ∈ s, m i * (v' i - v i) ^ 2 / 2 ≤ ∑ i, m i * (v' i - v i) ^ 2 / 2 :=
    Finset.sum_le_univ_sum_of_nonneg fun i => by have := hm i; positivity
  have pos : 0 ≤ ∑ i ∈ s, m i * (v' i - v i) ^ 2 / 2 :=
    Finset.sum_nonneg fun i _ => by have := hm i; positivity
  have low : owed s m v v' share ≤ ∑ i, m i * (v' i - v i) ^ 2 / 2 := by
    unfold owed; nlinarith
  have low0 : 0 ≤ owed s m v v' share := mul_nonneg h0 pos
  have springs : 0 ≤ ∑ j, (1 / 2 - back) * k j * (e' j - e j) ^ 2 :=
    Finset.sum_nonneg fun j _ => by
      have := hk j
      have : 0 ≤ 1 / 2 - back := by linarith
      positivity
  have back' := given_is_owed s m v' (owed s m v v' share) cap low0 hc hs
  linarith

/-- With more than a half from where it began a spring gives more than it got: one that comes in
from 1 at the speed 1, `m = k = h = 1`, with all of it from there. -/
theorem more_than_half_adds_energy :
    ∃ x v x' v' back : ℝ, 1 / 2 < back ∧ back ≤ 1 ∧ x' = x + v' ∧
      v' - v = -(x' + back * (x - x')) ∧ v ^ 2 / 2 + x ^ 2 / 2 < v' ^ 2 / 2 + x' ^ 2 / 2 := by
  refine ⟨1, -1, -1, -2, 1, ?_⟩
  norm_num

/-- `pay_back_all` gives back `share = MIN (COMMON * common / swings, 1)` of that: whatever `COMMON` is
(1.5, chosen), it is a share from 0 to 1, as `touching_step_gives_no_more` asks for. -/
theorem common_is_a_share (much common swings share : ℝ) (h0 : 0 ≤ much) (hc : 0 ≤ common)
    (hs : 0 < swings) (h1 : 0 ≤ share) (h2 : share ≤ 1) :
    0 ≤ share * min (much * common / swings) 1 ∧ share * min (much * common / swings) 1 ≤ 1 := by
  have h : 0 ≤ min (much * common / swings) 1 := le_min (by positivity) zero_le_one
  have h' := min_le_right (much * common / swings) 1
  exact ⟨mul_nonneg h1 h, by nlinarith⟩

/-- What goes one way alone is given back in full once two thirds of the swing do, with 1.5; and what
goes to and fro about a middle that rests (`common = 0`) gets nothing back, and dies away. -/
theorem flutter_gets_nothing (swings : ℝ) : min (1.5 * 0 / swings) (1 : ℝ) = 0 := by simp

theorem two_thirds_get_all (common swings : ℝ) (hs : 0 < swings) (h : 2 / 3 * swings ≤ common) :
    min (1.5 * common / swings) 1 = 1 := by
  rw [min_eq_right]
  rw [le_div_iff₀ hs]; linarith

/-! ### spin of two soft things that touch -/

open V3 in
/-- A push along the normal at two places that are apart by `s` besides the normal turns the two by
`s x push n`: their spin is off by that, with no friction at all.  They slide apart so while a touch
is kept for a frame. -/
theorem slid_pair_turns (a b : Body) (ha : a.Good) (hb : b.Good) (n atA atB s : V3) (gap push : ℝ)
    (h : atB - atA = gap • n + s) :
    (a.push (-(push • n)) atA).angular + (b.push (push • n) atB).angular
      = a.angular + b.angular + cross s (push • n) := by
  rw [pair_angular a b ha hb, h]
  ext <;> simp [cross] <;> ring

/-! ### a rope that lies on something -/

/-- What is left of what a point went along a plane: `size - MIN (size, most)`, with `most` the friction
times how far it was pushed out. -/
noncomputable def slid (size most : ℝ) : ℝ := size - min size most

/-- Friction for places turns nothing round and makes nothing go further. -/
theorem slid_brakes (size most : ℝ) (hs : 0 ≤ size) (hm : 0 ≤ most) :
    0 ≤ slid size most ∧ slid size most ≤ size := by
  unfold slid
  have h1 := min_le_left size most
  have h2 : 0 ≤ min size most := le_min hs hm
  constructor <;> linarith

/-- Where nothing pulls harder than friction holds it does not go at all: it lies still. -/
theorem slid_rests (size most : ℝ) (h : size ≤ most) : slid size most = 0 := by
  unfold slid; rw [min_eq_left h, sub_self]

/-- On a slope: a step pulls it by `g h^2 sin a` along and `g h^2 cos a` into it.  It lies still where
`tan a` is no more than the friction, whatever the step. -/
theorem slope_rests (g h a mu : ℝ) (hg : 0 ≤ g) (hc : 0 < Real.cos a) (ha : Real.tan a ≤ mu) :
    slid (g * h ^ 2 * Real.sin a) (mu * (g * h ^ 2 * Real.cos a)) = 0 := by
  apply slid_rests
  have h1 : Real.sin a ≤ mu * Real.cos a := by
    rw [Real.tan_eq_sin_div_cos, div_le_iff₀ hc] at ha
    exact ha
  have h2 : 0 ≤ g * h ^ 2 := by positivity
  nlinarith

/-- FALSE as it was: braked by a share `holds` below 1, what is pulled by the same each step ends up
going at a speed, and does not rest. -/
theorem braked_never_rests (pull holds v : ℝ) (hp : 0 < pull) (h1 : holds < 1)
    (H : v = (1 - holds) * (v + pull)) (h0 : 0 < holds) : v = (1 - holds) / holds * pull ∧ 0 < v := by
  have e : holds * v = (1 - holds) * pull := by linear_combination H
  have ev : v = (1 - holds) / holds * pull := by field_simp; linarith
  refine ⟨ev, ?_⟩
  rw [ev]
  have : 0 < 1 - holds := by linarith
  positivity

/-- `take_lift`: what a plane moved out goes on with no speed away from it, and with no more towards
it than it had. -/
theorem lift_is_no_speed (out : ℝ) : out - max out 0 ≤ 0 ∧ (out - max out 0) ^ 2 ≤ out ^ 2 := by
  rcases le_total out 0 with h | h
  · rw [max_eq_right h]; simp [h]
  · rw [max_eq_left h]; simp; positivity

end Lrg
