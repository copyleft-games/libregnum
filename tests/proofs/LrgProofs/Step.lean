/- SPDX-License-Identifier: AGPL-3.0-or-later -/
import LrgProofs.Damping
import LrgProofs.Compliance

/-! A whole step of soft things: one weight on a spring, and one weight against a touch.

C: `predict_guest`, `finish_substep`, `look_at_touch` (src/soft/lrg-soft-world.c),
`_lrg_soft_body_predict` (src/soft/lrg-soft-cage.c), `_lrg_soft_strand_predict`
(src/soft/lrg-soft-chain.c). -/

namespace Lrg

/-- One step, steps alike, with the force `f` at its end. -/
def Step (m h f x1 v1 x v x' v' : ℝ) : Prop :=
  x' = star 1 x x1 + 2 * h / 3 * v' ∧ m * (v' - star 1 v v1) = 2 * h / 3 * f

/-- The energy that such steps keep the books of: that of now, and of where it is going. -/
noncomputable def books (m k x v x1 v1 : ℝ) : ℝ := m * two v v1 / 2 + k * two x x1 / 2

/-- A spring with damping: that never grows, for every step size. -/
theorem spring_step_is_stable (m k c h x1 v1 x v x' v' : ℝ) (hm : 0 ≤ m) (hk : 0 ≤ k) (hc : 0 ≤ c)
    (hh : 0 ≤ h) (H : Step m h (-(k * x') - c * v') x1 v1 x v x' v') :
    books m k x' v' x v ≤ books m k x v x1 v1 := by
  obtain ⟨hx, hv⟩ := H
  unfold star at hx hv
  unfold books two
  have h1 : 0 ≤ m * (v' - 2 * v + v1) ^ 2 := by positivity
  have h2 : 0 ≤ k * (x' - 2 * x + x1) ^ 2 := by positivity
  have h3 : 0 ≤ h * c * v' ^ 2 := by positivity
  have key : m * ((v ^ 2 + (2 * v - v1) ^ 2) / 4) / 2 + k * ((x ^ 2 + (2 * x - x1) ^ 2) / 4) / 2
      - (m * ((v' ^ 2 + (2 * v' - v) ^ 2) / 4) / 2 + k * ((x' ^ 2 + (2 * x' - x) ^ 2) / 4) / 2)
      = m * (v' - 2 * v + v1) ^ 2 / 8 + k * (x' - 2 * x + x1) ^ 2 / 8 + h * c * v' ^ 2 / 2 := by
    linear_combination (-(3 / 4) * v') * hv + (-(3 / 4) * k * x') * hx
  linarith

/-- FALSE for the energy itself: at rest in the middle, but a step after it had been elsewhere, it
moves again. -/
theorem spring_energy_can_grow :
    ∃ m k h x1 v1 x v x' v' : ℝ, 0 < m ∧ 0 < k ∧ 0 < h ∧ Step m h (-(k * x')) x1 v1 x v x' v' ∧
      m * v ^ 2 / 2 + k * x ^ 2 / 2 < m * v' ^ 2 / 2 + k * x' ^ 2 / 2 := by
  refine ⟨1, 1, 1, 1, 0, 0, 0, -3 / 13, 2 / 13, ?_⟩
  norm_num [Step, star]

/-! ### against a touch

A weight comes with the speed 1 and is at the surface when a step begins.  In that step the touch
stops it, in the next it is free again. -/

/-- The step that is stopped. -/
theorem stopped (m firm h x' v' : ℝ) (hm : 0 < m) (hf : 0 ≤ firm) (hh : 0 < h)
    (H : Step m h (-(firm * x')) h (-1) 0 (-1) x' v') :
    x' = -h / (1 + firm * (2 * h / 3) ^ 2 / m) ∧
    v' = 1 / 2 - 3 / (2 * (1 + firm * (2 * h / 3) ^ 2 / m)) := by
  obtain ⟨hx, hv⟩ := H
  unfold star at hx hv
  have hp : 0 < m + firm * (2 * h / 3) ^ 2 := by positivity
  have hne := hp.ne'
  have hme := hm.ne'
  have hhe := hh.ne'
  have e : x' * (m + firm * (2 * h / 3) ^ 2) = -h * m := by
    linear_combination m * hx + (2 * h / 3) * hv
  have ex : x' = -h * m / (m + firm * (2 * h / 3) ^ 2) := by
    rw [eq_div_iff hne]; exact e
  have ev : v' = 3 / (2 * h) * (x' + h / 3) := by
    field_simp; linear_combination -3 * hx
  have s : 1 + firm * (2 * h / 3) ^ 2 / m = (m + firm * (2 * h / 3) ^ 2) / m := by
    field_simp
  rw [s]
  refine ⟨by rw [ex]; field_simp, ?_⟩
  rw [ev, ex]
  field_simp
  ring

/-- The speed it has in the end, when it is free after that: `coast_closed` with steps alike. -/
noncomputable def leaves (κ : ℝ) : ℝ := 5 / 4 - 9 / (4 * (1 + κ))

theorem leaves_is_limit (κ : ℝ) (hk : 0 ≤ κ) :
    Filter.Tendsto (fun n => coast 1 (1 / 2 - 3 / (2 * (1 + κ))) (1 / 2 - 3 / (2 * (1 + κ)) - -1) n)
      Filter.atTop (nhds (leaves κ)) := by
  have hne : 1 + κ ≠ 0 := by positivity
  simp only [coast_closed]
  have hp : Filter.Tendsto (fun n : ℕ => ((1 : ℝ) / 3) ^ (n + 1)) Filter.atTop (nhds 0) :=
    (tendsto_pow_atTop_nhds_zero_of_lt_one (by norm_num) (by norm_num)).comp
      (Filter.tendsto_add_atTop_nat 1)
  have h1 := ((tendsto_const_nhds (x := (1 : ℝ))).sub hp).const_mul
    (1 * (1 / 2 - 3 / (2 * (1 + κ)) - -1) / 2)
  have h2 := h1.const_add (1 / 2 - 3 / (2 * (1 + κ)))
  have e : leaves κ = 1 / 2 - 3 / (2 * (1 + κ))
      + 1 * (1 / 2 - 3 / (2 * (1 + κ)) - -1) / 2 * (1 - 0) := by
    unfold leaves; field_simp; ring
  rw [e]
  exact h2

/-- And it is free in the step after: without the touch it would be outside. -/
theorem free_after (h κ : ℝ) (hh : 0 < h) (hk : 3 < κ) :
    0 < star 1 (-h / (1 + κ)) 0
      + 2 * h / 3 * star 1 (1 / 2 - 3 / (2 * (1 + κ))) (-1) := by
  have hp : 0 < 1 + κ := by linarith
  have hne := hp.ne'
  have : star 1 (-h / (1 + κ)) 0 + 2 * h / 3 * star 1 (1 / 2 - 3 / (2 * (1 + κ))) (-1)
      = 2 * h * (κ - 3) / (3 * (1 + κ)) := by
    unfold star; field_simp; ring
  rw [this]
  have : 0 < κ - 3 := by linarith
  positivity

/-- FALSE: that a touch gives back no more than it took.  It goes faster than it came exactly
when `firm b^2 / m` is more than 8. -/
theorem touch_throws_iff (κ : ℝ) (hk : 0 ≤ κ) : 1 < leaves κ ↔ 8 < κ := by
  have hp : 0 < 4 * (1 + κ) := by positivity
  unfold leaves
  rw [lt_sub_comm, div_lt_iff₀ hp]
  constructor <;> intro h <;> linarith

/-- `FIRM` is 30, times the less firm of the two sides, and that is at least its mass by `b^2`:
against something that does not move `κ` is 30 or more.  Then there is over 38 % more energy. -/
theorem firm_touch_adds_energy (κ : ℝ) (hk : 30 ≤ κ) : 1.38 < leaves κ ^ 2 := by
  have hp : 0 < 4 * (1 + κ) := by linarith
  have : 9 / (4 * (1 + κ)) ≤ 9 / 124 := by
    apply div_le_div_of_nonneg_left <;> linarith
  have h1 : 1.177 < leaves κ := by unfold leaves; norm_num at *; linarith
  norm_num at *
  nlinarith

/-- Setting `ease` anew: a touch let through by `e` that is let through by less from now on has
more energy, and nobody put it in. -/
theorem less_ease_adds_energy (firm gap e e' : ℝ) (hf : 0 < firm) (h1 : e' < e)
    (h2 : gap + e ≤ 0) : firm * (gap + e) ^ 2 / 2 < firm * (gap + e') ^ 2 / 2 := by
  have : (gap + e) ^ 2 < (gap + e') ^ 2 := by nlinarith
  nlinarith

/-! ### a step that never gives back more than it got

`x' = x + h ((1 - θ) v + θ v')`, `m (v' - v) = - h g`, with `g` the slope of the potential where it
ends.  `θ = 1` is what the C has as `step->first`; `θ = 2/3` is `x* + b v'` with `x1 = x - h v`,
but with `m / (b h)` in place of `m / b^2`. -/

/-- For any number of coordinates, any masses, every step size, and every potential that lies above
its slopes (convex): weight, springs, touches that come and go, friction with a known push.
At least `(θ - 1/2) m dv^2` is lost. -/
theorem safe_step {ι : Type*} [Fintype ι] (m x v x' v' g : ι → ℝ) (U : (ι → ℝ) → ℝ) (h θ : ℝ)
    (hx : ∀ i, x' i = x i + h * ((1 - θ) * v i + θ * v' i))
    (hv : ∀ i, m i * (v' i - v i) = -(h * g i))
    (hU : U x' + ∑ i, g i * (x i - x' i) ≤ U x) :
    ∑ i, m i * v' i ^ 2 / 2 + U x' + (θ - 1 / 2) * ∑ i, m i * (v' i - v i) ^ 2
      ≤ ∑ i, m i * v i ^ 2 / 2 + U x := by
  have key : ∑ i, m i * v' i ^ 2 / 2 + (θ - 1 / 2) * ∑ i, m i * (v' i - v i) ^ 2
      = ∑ i, m i * v i ^ 2 / 2 + ∑ i, g i * (x i - x' i) := by
    rw [Finset.mul_sum, ← Finset.sum_add_distrib, ← Finset.sum_add_distrib]
    refine Finset.sum_congr rfl fun i _ => ?_
    linear_combination ((1 - θ) * v i + θ * v' i) * hv i + g i * hx i
  linarith

/-- So for `θ` from 1/2 on there is never more energy than before. -/
theorem safe_step_takes {ι : Type*} [Fintype ι] (m x v x' v' g : ι → ℝ) (U : (ι → ℝ) → ℝ) (h θ : ℝ)
    (hm : ∀ i, 0 ≤ m i) (hθ : 1 / 2 ≤ θ)
    (hx : ∀ i, x' i = x i + h * ((1 - θ) * v i + θ * v' i))
    (hv : ∀ i, m i * (v' i - v i) = -(h * g i))
    (hU : U x' + ∑ i, g i * (x i - x' i) ≤ U x) :
    ∑ i, m i * v' i ^ 2 / 2 + U x' ≤ ∑ i, m i * v i ^ 2 / 2 + U x := by
  have h1 := safe_step m x v x' v' g U h θ hx hv hU
  have h2 : 0 ≤ ∑ i, m i * (v' i - v i) ^ 2 :=
    Finset.sum_nonneg fun i _ => mul_nonneg (hm i) (sq_nonneg _)
  have h3 : 0 ≤ (θ - 1 / 2) * ∑ i, m i * (v' i - v i) ^ 2 := mul_nonneg (by linarith) h2
  linarith

/-- A touch as `look_at_touch` has it, with `ease` left alone in the step, is such a potential:
`firm gap^2 / 2` where the gap is below 0, else nothing.  Whether it is on before or after. -/
theorem touch_is_convex (firm gap gap' : ℝ) (hf : 0 ≤ firm) :
    firm * min gap' 0 ^ 2 / 2 + firm * min gap' 0 * (gap - gap') ≤ firm * min gap 0 ^ 2 / 2 := by
  have : min gap' 0 ^ 2 / 2 + min gap' 0 * (gap - gap') ≤ min gap 0 ^ 2 / 2 := by
    rcases le_total gap' 0 with h1 | h1 <;> rcases le_total gap 0 with h2 | h2
    · rw [min_eq_left h1, min_eq_left h2]; nlinarith [sq_nonneg (gap - gap')]
    · rw [min_eq_left h1, min_eq_right h2]; nlinarith
    · rw [min_eq_right h1, min_eq_left h2]; nlinarith
    · rw [min_eq_right h1, min_eq_right h2]; simp
  nlinarith

/-- What it costs, on a spring: with `κ = h^2 k / m`, steps shrink every area of the plane of place and
speed to `1 / (1 + θ κ)` of itself, and so the energy of a swing, step by step. -/
theorem safe_step_shrinks (κ θ x v y w x' v' y' w' : ℝ) (hk : 0 ≤ κ) (hθ : 0 ≤ θ)
    (h1 : x' = x + ((1 - θ) * v + θ * v')) (h2 : v' - v = -(κ * x'))
    (h3 : y' = y + ((1 - θ) * w + θ * w')) (h4 : w' - w = -(κ * y')) :
    x' * w' - y' * v' = (x * w - y * v) / (1 + θ * κ) := by
  have hp : 1 + θ * κ ≠ 0 := by positivity
  rw [eq_div_iff hp]
  have ex : x' * (1 + θ * κ) = x + v := by linear_combination h1 + θ * h2
  have ey : y' * (1 + θ * κ) = y + w := by linear_combination h3 + θ * h4
  have ev : v' = v - κ * x' := by linear_combination h2
  have ew : w' = w - κ * y' := by linear_combination h4
  rw [ew, ev]
  linear_combination w * ex - v * ey

/-- Exactly, with `θ = 1`: `1 / (1 + κ)` of the energy is left after a step on a spring. -/
theorem euler_keeps (m k h x v x' v' : ℝ) (hm : 0 < m) (hk : 0 ≤ k) (hx : x' = x + h * v')
    (hv : m * (v' - v) = -(h * (k * x'))) :
    m * v' ^ 2 / 2 + k * x' ^ 2 / 2 = (m * v ^ 2 / 2 + k * x ^ 2 / 2) / (1 + h ^ 2 * k / m) := by
  have hne := hm.ne'
  have hp : 1 + h ^ 2 * k / m ≠ 0 := by positivity
  rw [eq_div_iff hp]
  have e1 : x = x' - h * v' := by linarith
  have e2 : v = v' + h * k * x' / m := by field_simp; linear_combination -hv
  rw [e1, e2]
  field_simp
  ring

/-- And how it comes back from a touch that is endlessly hard, from the surface at the speed 1: with
`(1 - θ) / θ`.  Dead with `θ = 1`, half as fast with 2/3, all of it with 1/2, more with less. -/
theorem safe_step_bounce (h θ v' : ℝ) (hh : h ≠ 0) (hθ : 0 < θ)
    (H : 0 = 0 + h * ((1 - θ) * (-1) + θ * v')) : v' = (1 - θ) / θ ∧ (v' ≤ 1 ↔ 1 / 2 ≤ θ) := by
  have e : θ * v' = 1 - θ := by
    have : h * ((1 - θ) * (-1) + θ * v') = 0 := by linarith
    have := (mul_eq_zero.1 this).resolve_left hh
    linarith
  have ev : v' = (1 - θ) / θ := by rw [eq_div_iff hθ.ne']; linarith
  refine ⟨ev, ?_⟩
  rw [ev, div_le_one hθ]
  constructor <;> intro h <;> linarith

end Lrg
