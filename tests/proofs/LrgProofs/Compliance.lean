/- SPDX-License-Identifier: AGPL-3.0-or-later -/
import Mathlib

/-! One constraint that gives.

C: `solve_edges` (src/physics/lrg-cloth.c), `substep` (src/physics/lrg-rope.c: compliance 0),
`spring_with_stiffness` and `axis_solve_velocity` (src/physics/lrg-joint.c), `look_at_touch` with
`solve` (src/soft/lrg-soft-world.c). -/

namespace Lrg
open Filter Topology

/-! ### cloth and rope -/

/-- An edge after one projection, along itself: `s = (len - rest) / (len (w0 + w1) (1 + c))`, and
both ends move by `w len s`. -/
noncomputable def edgeNext (len rest w0 w1 c : ℝ) : ℝ :=
  len - (w0 + w1) * len * ((len - rest) / (len * (w0 + w1) * (1 + c)))

/-- What is left of what it was too long: the share `c / (1 + c)`, whatever the masses. -/
theorem edge_leaves (len rest w0 w1 c : ℝ) (hl : 0 < len) (hw : 0 < w0 + w1) (hc : 0 ≤ c) :
    edgeNext len rest w0 w1 c - rest = c / (1 + c) * (len - rest) := by
  have h1 : (1 + c) ≠ 0 := by positivity
  have h2 := hl.ne'
  have h3 := hw.ne'
  unfold edgeNext
  field_simp
  ring

/-- It never overshoots, and never makes it worse. -/
theorem edge_share (c : ℝ) (hc : 0 ≤ c) : 0 ≤ c / (1 + c) ∧ c / (1 + c) < 1 := by
  have h : 0 < 1 + c := by positivity
  exact ⟨by positivity, by rw [div_lt_one h]; linarith⟩

/-- Stiff: compliance 0, as in rope, puts it right at once. -/
theorem edge_stiff (len rest w0 w1 : ℝ) (hl : 0 < len) (hw : 0 < w0 + w1) :
    edgeNext len rest w0 w1 0 = rest := by
  have := edge_leaves len rest w0 w1 0 hl hw le_rfl
  simp at this; linarith

/-- Soft: with endless compliance nothing is done. -/
theorem edge_soft : Tendsto (fun c : ℝ => c / (1 + c)) atTop (𝓝 1) := by
  have h : Tendsto (fun c : ℝ => 1 - (1 + c)⁻¹) atTop (𝓝 (1 - 0)) :=
    tendsto_const_nhds.sub (tendsto_inv_atTop_zero.comp (tendsto_atTop_add_const_left _ 1 tendsto_id))
  rw [sub_zero] at h
  refine h.congr' ?_
  filter_upwards [eventually_gt_atTop 0] with c hc
  have : 1 + c ≠ 0 := by positivity
  field_simp; ring

/-- FALSE: that a compliance says how far an edge stretches.  Each projection takes its share again,
so with more substeps any compliance ends as if it were 0. -/
theorem edge_compliance_fades (c : ℝ) (hc : 0 ≤ c) :
    Tendsto (fun n : ℕ => (c / (1 + c)) ^ n) atTop (𝓝 0) :=
  tendsto_pow_atTop_nhds_zero_of_lt_one (edge_share c hc).1 (edge_share c hc).2

/-! ### the spring of a joint -/

/-- `inv`: inverse effective mass; `k`, `c`: stiffness and damping; `x`: how far off it is; `v`: how
fast that gets less.  The impulse of `axis_solve_velocity` when it is solved to the end: the speed
afterwards is `softness * impulse + bias`. -/
def JointSolved (inv k c dt x v imp : ℝ) : Prop :=
  v - inv * imp = 1 / (dt * (c + dt * k)) * imp + dt * k * (1 / (dt * (c + dt * k))) * x

/-- It is the force of spring and damper at the END of the step: an implicit step. -/
theorem joint_is_implicit (inv k c dt x v imp : ℝ) (hd : 0 < dt) (hk : 0 < c + dt * k)
    (H : JointSolved inv k c dt x v imp) :
    imp = dt * (c * (v - inv * imp) - k * (x - dt * (v - inv * imp))) := by
  unfold JointSolved at H
  have hd' := hd.ne'
  have hk' := hk.ne'
  have e : (v - inv * imp) * (dt * (c + dt * k)) = imp + dt * k * x := by
    rw [H]; field_simp
  linear_combination -e

/-- And so it never adds energy, for every step size, stiffness and damping. -/
theorem implicit_spring_takes_energy (m k c dt x v x' v' : ℝ) (hm : 0 ≤ m) (hk : 0 ≤ k)
    (hc : 0 ≤ c) (hd : 0 ≤ dt) (hx : x' = x + dt * v')
    (hv : m * (v' - v) = dt * (-(k * x') - c * v')) :
    m * v' ^ 2 / 2 + k * x' ^ 2 / 2 ≤ m * v ^ 2 / 2 + k * x ^ 2 / 2 := by
  have h1 : 0 ≤ m * (v' - v) ^ 2 := by positivity
  have h2 : 0 ≤ k * (x' - x) ^ 2 := by positivity
  have h3 : 0 ≤ dt * c * v' ^ 2 := by positivity
  have key : m * v ^ 2 / 2 + k * x ^ 2 / 2 - (m * v' ^ 2 / 2 + k * x' ^ 2 / 2)
      = m * (v' - v) ^ 2 / 2 + k * (x' - x) ^ 2 / 2 + dt * c * v' ^ 2 := by
    linear_combination (-v') * hv + (-(k * x')) * hx
  linarith

/-! ### a touch of something soft -/

/-- Where a weight is after a step in which it would have gone to `free`, with a touch of
`κ = firm b^2 / m` that has its surface at 0. -/
noncomputable def pressed (κ free : ℝ) : ℝ := free / (1 + κ)

/-- That this solves `m (x - free) / b^2 = - firm x`. -/
theorem pressed_solves (m firm b free : ℝ) (hm : 0 < m) (hf : 0 ≤ firm) (hb : 0 < b) :
    m * (pressed (firm * b ^ 2 / m) free - free) / b ^ 2
      = -(firm * pressed (firm * b ^ 2 / m) free) := by
  have h : m + firm * b ^ 2 ≠ 0 := by positivity
  have h1 := hm.ne'
  have h2 := hb.ne'
  have s : 1 + firm * b ^ 2 / m = (m + firm * b ^ 2) / m := by field_simp
  unfold pressed
  rw [s]
  field_simp
  ring

/-- It is pushed out, but not beyond the surface. -/
theorem pressed_does_not_overshoot (κ free : ℝ) (hk : 0 < κ) (hf : free < 0) :
    free < pressed κ free ∧ pressed κ free < 0 := by
  have h : 0 < 1 + κ := by positivity
  refine ⟨?_, div_neg_of_neg_of_pos hf h⟩
  unfold pressed
  rw [lt_div_iff₀ h]
  nlinarith

theorem pressed_stiff (free : ℝ) : Tendsto (fun κ => pressed κ free) atTop (𝓝 0) :=
  tendsto_const_nhds.div_atTop (tendsto_atTop_add_const_left _ 1 tendsto_id)

theorem pressed_soft (free : ℝ) : pressed 0 free = free := by simp [pressed]

end Lrg
