/- SPDX-License-Identifier: AGPL-3.0-or-later -/
import Mathlib

/-! Contact and friction.

C: `lrg_dyn_manifold_solve_velocity` (src/physics/lrg-contact-solver.c), `look_at_touch`
(src/soft/lrg-soft-world.c), `collide_and_update_velocities`, `hold_off` (src/physics/lrg-cloth.c).

`k` is what the C calls `1 / row->mass`: by how much the speed of a row changes for each unit of
impulse.  The kinetic energy changes by `v l + k l^2 / 2` when an impulse `l` is given at the
speed `v`. -/

namespace Lrg

/-- What an impulse `l` does to the kinetic energy, of two things that part with `v`. -/
noncomputable def gain (k v l : ℝ) : ℝ := v * l + k * l ^ 2 / 2

/-- That this is the kinetic energy, for two weights on a line. -/
theorem gain_is_kinetic (ma mb wa wb va vb l : ℝ) (ha : ma * wa = 1) (hb : mb * wb = 1) :
    ma * (va - wa * l) ^ 2 / 2 + mb * (vb + wb * l) ^ 2 / 2
      = ma * va ^ 2 / 2 + mb * vb ^ 2 / 2 + gain (wa + wb) (vb - va) l := by
  unfold gain
  linear_combination (-va * l + wa * l ^ 2 / 2) * ha + (vb * l + wb * l ^ 2 / 2) * hb

/-! ### the normal row -/

/-- `p->normal_impulse = MAX (old + lambda, 0)`. -/
noncomputable def normalNext (k target v old : ℝ) : ℝ := max (old + (target - v) / k) 0

/-- A contact of rigid bodies only pushes. -/
theorem normal_only_pushes (k target v old : ℝ) : 0 ≤ normalNext k target v old :=
  le_max_right _ _

/-- What rests or comes closer is stopped, with no more energy than before, and never more than
that: the speed afterwards is at least 0. -/
theorem normal_takes_energy (k v old : ℝ) (hk : 0 < k) (ho : 0 ≤ old) :
    gain k v (normalNext k 0 v old - old) ≤ 0 := by
  have hne : k ≠ 0 := hk.ne'
  unfold gain normalNext
  rcases le_total (old + (0 - v) / k) 0 with h | h
  · rw [max_eq_right h]
    have h1 : k * old ≤ v := by
      have : old ≤ v / k := by rw [zero_sub, neg_div] at h; linarith
      rwa [le_div_iff₀ hk, mul_comm] at this
    nlinarith [mul_nonneg ho (sub_nonneg.2 h1), mul_nonneg hk.le (sq_nonneg old)]
  · rw [max_eq_left h]
    have : v * (old + (0 - v) / k - old) + k * (old + (0 - v) / k - old) ^ 2 / 2
        = -(v ^ 2 / (2 * k)) := by field_simp; ring
    rw [this]
    have : 0 ≤ v ^ 2 / (2 * k) := by positivity
    linarith

/-- A bounce with restitution `e` from 0 to 1, met at the speed `-c`, takes energy. -/
theorem bounce_takes_energy (k c e : ℝ) (hk : 0 < k) (he0 : 0 ≤ e) (he1 : e ≤ 1) :
    gain k (-c) ((e * c - -c) / k) ≤ 0 := by
  have hne : k ≠ 0 := hk.ne'
  have : gain k (-c) ((e * c - -c) / k) = -(c ^ 2 * ((1 - e) * (1 + e)) / (2 * k)) := by
    unfold gain; field_simp; ring
  rw [this]
  have h : 0 ≤ (1 - e) * (1 + e) := mul_nonneg (by linarith) (by linarith)
  have : 0 ≤ c ^ 2 * ((1 - e) * (1 + e)) / (2 * k) := by positivity
  linarith

/-! ### friction of rigid bodies -/

/-- The circle that the two tangent impulses are cut down to, without the `FLT_MIN` that the C
adds before it cuts. -/
noncomputable def cut (most t0 t1 : ℝ) : ℝ × ℝ :=
  if t0 ^ 2 + t1 ^ 2 > most ^ 2 then
    (t0 * (most / √(t0 ^ 2 + t1 ^ 2)), t1 * (most / √(t0 ^ 2 + t1 ^ 2)))
  else (t0, t1)

/-- After it has been worked out friction is within its cone, for the normal impulses it was
worked out with. -/
theorem friction_in_cone (most t0 t1 : ℝ) :
    (cut most t0 t1).1 ^ 2 + (cut most t0 t1).2 ^ 2 ≤ most ^ 2 := by
  unfold cut
  split_ifs with h
  · have hp : 0 < t0 ^ 2 + t1 ^ 2 := lt_of_le_of_lt (sq_nonneg most) h
    have hs : √(t0 ^ 2 + t1 ^ 2) ^ 2 = t0 ^ 2 + t1 ^ 2 := Real.sq_sqrt hp.le
    have hne : √(t0 ^ 2 + t1 ^ 2) ≠ 0 := (Real.sqrt_pos.2 hp).ne'
    have : (t0 * (most / √(t0 ^ 2 + t1 ^ 2))) ^ 2 + (t1 * (most / √(t0 ^ 2 + t1 ^ 2))) ^ 2
        = most ^ 2 * (t0 ^ 2 + t1 ^ 2) / √(t0 ^ 2 + t1 ^ 2) ^ 2 := by field_simp
    rw [this, hs, mul_div_assoc, div_self hp.ne', mul_one]
  · exact not_lt.1 h

/-- FALSE at the end of a step: the normal rows come after friction, and the normal impulse can
get less.  Friction coefficient 1, a push of 1 that the last round takes away. -/
theorem friction_can_leave_cone :
    ∃ mu k v old t : ℝ, 0 < k ∧ 0 ≤ old ∧ |t| ≤ mu * old ∧
      ¬ |t| ≤ mu * normalNext k 0 v old := by
  refine ⟨1, 1, 1, 1, 1, one_pos, zero_le_one, by norm_num, ?_⟩
  norm_num [normalNext]

/-- Friction that starts from nothing takes energy, however the two directions hang together
(`c`) and however far it is cut (`s`).  Both rows are worked out from the same speeds. -/
theorem fresh_friction_takes_energy (k0 k1 c v0 v1 s : ℝ) (h0 : 0 < k0) (h1 : 0 < k1)
    (hc : c ^ 2 ≤ k0 * k1) (hs0 : 0 ≤ s) (hs1 : s ≤ 1) :
    v0 * (s * (-v0 / k0)) + v1 * (s * (-v1 / k1))
      + (k0 * (s * (-v0 / k0)) ^ 2 + 2 * c * (s * (-v0 / k0)) * (s * (-v1 / k1))
          + k1 * (s * (-v1 / k1)) ^ 2) / 2 ≤ 0 := by
  obtain ⟨a, rfl⟩ : ∃ a, v0 = k0 * a := ⟨v0 / k0, by field_simp⟩
  obtain ⟨b, rfl⟩ : ∃ b, v1 = k1 * b := ⟨v1 / k1, by field_simp⟩
  have ea : -(k0 * a) / k0 = -a := by field_simp
  have eb : -(k1 * b) / k1 = -b := by field_simp
  rw [ea, eb]
  have hq : 2 * c * a * b ≤ k0 * a ^ 2 + k1 * b ^ 2 := by
    have h2 : (2 * c * a * b) ^ 2 ≤ (k0 * a ^ 2 + k1 * b ^ 2) ^ 2 := by
      nlinarith [sq_nonneg (k0 * a ^ 2 - k1 * b ^ 2), mul_le_mul_of_nonneg_right hc
        (mul_nonneg (sq_nonneg a) (sq_nonneg b))]
    exact le_of_sq_le_sq h2 (by positivity)
  have hss : s ^ 2 ≤ s := by nlinarith
  have hqq : 0 ≤ k0 * a ^ 2 + k1 * b ^ 2 := by positivity
  nlinarith [mul_le_mul_of_nonneg_left hq (sq_nonneg s), mul_le_mul_of_nonneg_right hss hqq]

/-- FALSE for a later round: it starts from the friction of the round before, and cutting to a
circle is no way to the nearest point when one direction is harder to move than the other.
Inverse masses 1 and 100, most 1, friction (0, 1) so far; the speeds ask for (8/5, 6/5), which is
cut to (4/5, 3/5). -/
theorem later_friction_can_add_energy :
    ∃ k0 k1 v0 v1 t0 t1 n0 n1 s : ℝ, 0 < k0 ∧ 0 < k1 ∧ t0 ^ 2 + t1 ^ 2 ≤ 1 ∧ 0 ≤ s ∧ s ≤ 1 ∧
      n0 = s * (t0 - v0 / k0) ∧ n1 = s * (t1 - v1 / k1) ∧ n0 ^ 2 + n1 ^ 2 = 1 ∧
      0 < v0 * (n0 - t0) + v1 * (n1 - t1) + (k0 * (n0 - t0) ^ 2 + k1 * (n1 - t1) ^ 2) / 2 := by
  refine ⟨1, 100, -8 / 5, -20, 0, 1, 4 / 5, 3 / 5, 1 / 2, ?_⟩
  norm_num

/-! ### friction of cloth -/

/-- `hold_off` and `collide_and_update_velocities`: what is left of the speed along the ground,
`v (1 - MIN (f / v, 1))`, is between 0 and what it was. -/
theorem cloth_friction_brakes (v most : ℝ) (hv : 0 < v) (hm : 0 ≤ most) :
    0 ≤ v - v * min (most / v) 1 ∧ v - v * min (most / v) 1 ≤ v := by
  have h0 : 0 ≤ min (most / v) 1 := le_min (div_nonneg hm hv.le) zero_le_one
  have h1 : min (most / v) 1 ≤ 1 := min_le_right _ _
  constructor <;> nlinarith

/-! ### a touch of something soft -/

/-- `press = -firm * gap`. -/
def press (firm gap : ℝ) : ℝ := -firm * gap

/-- `touch->on`. -/
def isOn (gap : ℝ) (stays : Prop) : Prop := gap < 0 ∨ (stays ∧ gap < 1 / 100)

/-- Where one is in the other the touch pushes them apart. -/
theorem touch_pushes (firm gap : ℝ) (hf : 0 < firm) (hg : gap < 0) : 0 < press firm gap := by
  unfold press; nlinarith

/-- FALSE once it `stays`: up to `STAYS_WAY`, 1 cm, apart it is on, and pulls. -/
theorem touch_can_pull : ∃ (firm gap : ℝ) (stays : Prop), 0 < firm ∧ isOn gap stays ∧
    press firm gap < 0 :=
  ⟨1, 1 / 200, True, one_pos, Or.inr ⟨trivial, by norm_num⟩, by norm_num [press]⟩

/-- FALSE for what a solution leaves behind as well: it is linear, so what was pressed at the look
and parts in the solution was pulled back.  A weight 1 that goes off by 3 (`free`), a touch of
firmness 1 that began 1 deep. -/
theorem solved_touch_can_pull :
    ∃ m firm gap free step : ℝ, 0 < m ∧ 0 < firm ∧ gap < 0 ∧
      m * (step - free) = press firm (gap + step) ∧ press firm (gap + step) < 0 :=
  ⟨1, 1, -1, 3, 2, one_pos, one_pos, by norm_num, by norm_num [press], by norm_num [press]⟩

/-- The size of friction in `look_at_touch`: a spring until `most`, then what slides. -/
noncomputable def rub (firm slide hold p size : ℝ) : ℝ :=
  if firm * size > hold * max p 0 then slide * max p 0 / size * size else firm * size

/-- At the look, friction of a soft touch is in its cone. -/
theorem touch_friction_in_cone (firm slide hold p size : ℝ) (hs : 0 ≤ size) (h0 : 0 ≤ slide)
    (hh : slide ≤ hold) : rub firm slide hold p size ≤ hold * max p 0 := by
  have hp : 0 ≤ max p 0 := le_max_right _ _
  unfold rub
  split_ifs with h
  · rcases hs.eq_or_lt with h' | h'
    · rw [← h', mul_zero]; exact mul_nonneg (h0.trans hh) hp
    · rw [div_mul_cancel₀ _ h'.ne']; exact mul_le_mul_of_nonneg_right hh hp
  · exact not_lt.1 h

end Lrg
