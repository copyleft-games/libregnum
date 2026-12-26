/- SPDX-License-Identifier: AGPL-3.0-or-later -/
import Mathlib

/-! Damping, and the step of soft things.

C: `integrate` in src/physics/lrg-dynamics.c and src/physics/lrg-cloth.c (the factor
`MAX (0, 1 - c dt)`), `substep` in src/physics/lrg-rope.c (`powf (damping, dt)`),
`predict_guest` and `finish_substep` in src/soft/lrg-soft-world.c, `_lrg_soft_body_predict` and
`_lrg_soft_strand_predict` for what soft things do.

Soft things go by backward differences of two steps.  With `r` how long this step is by the one
before, `b = 2 h / 3`:

    x* = x + (x - x1) r / 3,   v^ = v + (v - v1) r / 3,   x' = x* + b v',   v' = v^ + b a -/

namespace Lrg

/-- `lin = MAX (0, 1 - damping dt)`. -/
noncomputable def keep (c dt : ℝ) : ℝ := max 0 (1 - c * dt)

/-- For every step size what is left of a speed has its direction and is no larger. -/
theorem keep_brakes (c dt : ℝ) (hc : 0 ≤ c) (hd : 0 ≤ dt) : 0 ≤ keep c dt ∧ keep c dt ≤ 1 := by
  refine ⟨le_max_left _ _, max_le zero_le_one ?_⟩
  nlinarith [mul_nonneg hc hd]

theorem keep_takes_energy (c dt m v : ℝ) (hc : 0 ≤ c) (hd : 0 ≤ dt) (hm : 0 ≤ m) :
    m * (keep c dt * v) ^ 2 / 2 ≤ m * v ^ 2 / 2 := by
  obtain ⟨h0, h1⟩ := keep_brakes c dt hc hd
  have : keep c dt ^ 2 ≤ 1 := by nlinarith
  nlinarith [mul_nonneg hm (sq_nonneg v), mul_le_mul_of_nonneg_right this
    (mul_nonneg hm (sq_nonneg v))]

/-- Rope: `powf (damping, dt)`, the share that is kept in a second to the power of the time. -/
theorem rope_keep_brakes (d dt : ℝ) (h0 : 0 ≤ d) (h1 : d ≤ 1) (ht : 0 ≤ dt) :
    0 ≤ d ^ dt ∧ d ^ dt ≤ 1 :=
  ⟨Real.rpow_nonneg h0 dt, Real.rpow_le_one h0 h1 ht⟩

/-- FALSE for rope when the step changes: it keeps the way of the last step, not a speed.  With no
gravity and no damping the speed is `dt1 / dt2` times what it was. -/
theorem rope_speed_jumps (way dt1 dt2 : ℝ) (h1 : dt1 ≠ 0) (h2 : dt2 ≠ 0) :
    way / dt2 = (dt1 / dt2) * (way / dt1) := by field_simp

/-! ### backward differences -/

/-- `xs = x + (x - x1) * third`. -/
noncomputable def star (r x x1 : ℝ) : ℝ := x + (x - x1) * (r / 3)

/-- A step of a weight that the damping `c` brakes and nothing else: `m (v' - v^) / b = - c v'`. -/
def Brakes (m c h r v1 v v' : ℝ) : Prop := m * (v' - star r v v1) = -(c * (2 * h / 3) * v')

/-- What steps of one size never let grow: the square of the speed, and of where it is going. -/
noncomputable def two (now before : ℝ) : ℝ := (now ^ 2 + (2 * now - before) ^ 2) / 4

/-- Damping never adds to it, for every step size. -/
theorem soft_damping_takes (m c h v1 v v' : ℝ) (hm : 0 < m) (hc : 0 ≤ c) (hh : 0 ≤ h)
    (H : Brakes m c h 1 v1 v v') : two v' v ≤ two v v1 := by
  unfold Brakes star at H
  unfold two
  have h2 : 0 ≤ c * h * v' ^ 2 := by positivity
  have h3 : 0 ≤ m * (v' - 2 * v + v1) ^ 2 := by positivity
  have key : m * ((v ^ 2 + (2 * v - v1) ^ 2) / 4 - (v' ^ 2 + (2 * v' - v) ^ 2) / 4)
      = c * h * v' ^ 2 + m * (v' - 2 * v + v1) ^ 2 / 4 := by
    linear_combination (-(3 / 2) * v') * H
  have : 0 ≤ m * ((v ^ 2 + (2 * v - v1) ^ 2) / 4 - (v' ^ 2 + (2 * v' - v) ^ 2) / 4) := by
    rw [key]; positivity
  have := nonneg_of_mul_nonneg_right this hm
  linarith

/-- The first step, `b = h`, neither turns a motion round nor makes it faster. -/
theorem first_step_brakes (m c h v v' : ℝ) (hm : 0 < m) (hc : 0 ≤ c) (hh : 0 ≤ h) (hv : 0 ≤ v)
    (H : m * (v' - v) = -(c * h * v')) : 0 ≤ v' ∧ v' ≤ v := by
  have hp : 0 < m + c * h := by positivity
  have e : v' * (m + c * h) = m * v := by linear_combination H
  have h0 : 0 ≤ v' := by
    by_contra hn
    have := mul_neg_of_neg_of_pos (not_le.1 hn) hp
    nlinarith [mul_nonneg hm.le hv]
  refine ⟨h0, ?_⟩
  have : 0 ≤ c * h * v' := by positivity
  nlinarith

/-- FALSE for the steps after it: strong damping does turn a motion round.  With `c h / m = 4`,
from 1 at rest before: 1/5, then -1/55. -/
theorem soft_damping_can_reverse :
    ∃ m c h v0 v1 v2 : ℝ, 0 < m ∧ 0 ≤ c ∧ 0 < h ∧ 0 < v0 ∧ m * (v1 - v0) = -(c * h * v1) ∧
      0 < v1 ∧ Brakes m c h 1 v0 v1 v2 ∧ v2 < 0 := by
  refine ⟨1, 4, 1, 1, 1 / 5, -1 / 55, ?_⟩
  norm_num [Brakes, star]

/-- That it does so exactly when it was braked to less than a quarter in the step before. -/
theorem soft_damping_reverses_iff (m c h v1 v v' : ℝ) (hm : 0 < m) (hc : 0 ≤ c) (hh : 0 ≤ h)
    (H : Brakes m c h 1 v1 v v') : v' < 0 ↔ v < v1 / 4 := by
  unfold Brakes star at H
  have hp : 0 < m + c * (2 * h / 3) := by positivity
  have e : v' * (m + c * (2 * h / 3)) = m * (4 / 3 * (v - v1 / 4)) := by linear_combination H
  constructor
  · intro hn
    have := mul_neg_of_neg_of_pos hn hp
    rw [e] at this
    have := neg_of_mul_neg_right this hm.le
    linarith
  · intro hn
    have : m * (4 / 3 * (v - v1 / 4)) < 0 := mul_neg_of_pos_of_neg hm (by linarith)
    rw [← e] at this
    exact neg_of_mul_neg_left this hp.le

/-! ### steps that change their length

The number of substeps of a frame goes from `usual` (4) to 32 when something strikes, and back:
`count_substeps`.  At the step where it goes back `r` is 8. -/

/-- With nothing that pushes, a change of speed goes on by `r / 3`. -/
theorem free_goes_on (r v1 v v' : ℝ) (H : v' = star r v v1) : v' - v = r / 3 * (v - v1) := by
  rw [H]; unfold star; ring

/-- The change grows from step to step exactly when the step gets more than three times longer. -/
theorem free_grows_iff (r v1 v v' : ℝ) (hr : 0 ≤ r) (hv : v ≠ v1) (H : v' = star r v v1) :
    |v - v1| < |v' - v| ↔ 3 < r := by
  have hr3 : 0 ≤ r / 3 := by positivity
  rw [free_goes_on r v1 v v' H, abs_mul, abs_of_nonneg hr3]
  have hp : 0 < |v - v1| := abs_pos.2 (sub_ne_zero.2 hv)
  constructor
  · intro h
    by_contra hn
    nlinarith [not_lt.1 hn]
  · intro h; nlinarith

/-- The speed after `n + 1` free steps: one longer by `r`, and then steps alike. -/
noncomputable def coast (r v d : ℝ) : ℕ → ℝ
  | 0 => v + r / 3 * d
  | n + 1 => coast r v d n + r / 3 * d * (1 / 3) ^ (n + 1)

/-- `coast` is what `star` makes of it. -/
theorem coast_is_star (r v d : ℝ) (n : ℕ) :
    coast r v d (n + 2) = star 1 (coast r v d (n + 1)) (coast r v d n) := by
  simp only [coast, star, pow_succ]; ring

theorem coast_closed (r v d : ℝ) (n : ℕ) :
    coast r v d n = v + r * d / 2 * (1 - (1 / 3) ^ (n + 1)) := by
  induction n with
  | zero => simp [coast]; ring
  | succ n ih => rw [coast, ih, pow_succ, pow_succ]; ring

/-- A push `a` for one step `h`, and nothing afterwards.  Where it was at rest before, that step
gives `d = 2/3 h a`, and in the end it goes with `(2 + r) / 3` times what the push was worth. -/
theorem push_is_worth (r h a : ℝ) :
    Filter.Tendsto (fun n => coast r (2 / 3 * h * a) (2 / 3 * h * a) n) Filter.atTop
      (nhds ((2 + r) / 3 * (h * a))) := by
  have : (fun n => coast r (2 / 3 * h * a) (2 / 3 * h * a) n)
      = fun n => 2 / 3 * h * a + r * (2 / 3 * h * a) / 2 * (1 - (1 / 3) ^ (n + 1)) := by
    funext n; exact coast_closed _ _ _ n
  rw [this]
  have hp : Filter.Tendsto (fun n : ℕ => ((1 : ℝ) / 3) ^ (n + 1)) Filter.atTop (nhds 0) :=
    (tendsto_pow_atTop_nhds_zero_of_lt_one (by norm_num) (by norm_num)).comp
      (Filter.tendsto_add_atTop_nat 1)
  have := ((tendsto_const_nhds (x := (1 : ℝ))).sub hp).const_mul (r * (2 / 3 * h * a) / 2)
  have := this.const_add (2 / 3 * h * a)
  convert this using 2
  ring

/-- So the push is worth what it was exactly when the steps are alike. -/
theorem push_is_worth_iff (r h a : ℝ) (hh : h ≠ 0) (ha : a ≠ 0) :
    (2 + r) / 3 * (h * a) = h * a ↔ r = 1 := by
  have : h * a ≠ 0 := mul_ne_zero hh ha
  constructor
  · intro H
    have : (2 + r) / 3 = 1 := mul_right_cancel₀ this (by linarith)
    linarith
  · rintro rfl; ring

/-- FALSE: that a step keeps the energy where nothing pushes.  From 32 substeps a frame to 4, a
push that gave 1 is worth 10/3 of itself, and 100/9 of its energy. -/
theorem change_of_steps_adds_energy : (2 + (8 : ℝ)) / 3 = 10 / 3 ∧ ((10 : ℝ) / 3) ^ 2 > 11 := by
  norm_num

end Lrg
