/- SPDX-License-Identifier: AGPL-3.0-or-later -/
import Mathlib

/-! To step or to fall.

C: `balance`, `aim_step`, `begin_step` (src/physics/lrg-living-balance.c).  The centre of mass is a
weight on a leg without mass, at one height `h`: `x'' = ω² (x - p)` with `ω² = g / h` and the pressure
of the feet at `p`.  The capture point is `ξ = x + v / ω`.  One direction, from the feet outwards. -/

namespace Lrg

/-- The capture point moves away from the pressure, whatever the weight does. -/
theorem capture_moves (ω : ℝ) (x v : ℝ → ℝ) (p t : ℝ) (hω : ω ≠ 0) (hx : HasDerivAt x (v t) t)
    (hv : HasDerivAt v (ω ^ 2 * (x t - p)) t) :
    HasDerivAt (fun t => x t + v t / ω) (ω * ((x t + v t / ω) - p)) t := by
  have h := hx.add (hv.div_const ω)
  have e : v t + ω ^ 2 * (x t - p) / ω = ω * ((x t + v t / ω) - p) := by field_simp; ring
  rw [e] at h
  exact h

/-- `v3_add (press, off, expf (omega * time), to)`: where `aim_step` expects it. -/
noncomputable def expected (ω ξ0 p t : ℝ) : ℝ := p + (ξ0 - p) * Real.exp (ω * t)

theorem hasDerivAt_exp_mul (a t : ℝ) :
    HasDerivAt (fun t : ℝ => Real.exp (a * t)) (a * Real.exp (a * t)) t := by
  have h : HasDerivAt (fun t : ℝ => a * t) a t := by simpa using (hasDerivAt_id t).const_mul a
  have := h.exp
  rwa [mul_comm] at this

theorem expected_solves (ω ξ0 p t : ℝ) :
    HasDerivAt (expected ω ξ0 p) (ω * (expected ω ξ0 p t - p)) t := by
  have h := ((hasDerivAt_exp_mul ω t).const_mul (ξ0 - p)).const_add p
  have e : (ξ0 - p) * (ω * Real.exp (ω * t)) = ω * (expected ω ξ0 p t - p) := by
    unfold expected; ring
  rw [e] at h
  exact h

/-- Without a step: feet that reach to `s` press at `s` at most, however well.  A capture point beyond
them runs away, at least as fast as this. -/
theorem without_step_runs_away (ω s : ℝ) (ξ p : ℝ → ℝ) (hω : 0 < ω) (hp : ∀ t, p t ≤ s)
    (hξ : ∀ t, HasDerivAt ξ (ω * (ξ t - p t)) t) (t : ℝ) (ht : 0 ≤ t) :
    s + (ξ 0 - s) * Real.exp (ω * t) ≤ ξ t := by
  have hd : ∀ t, HasDerivAt (fun t => (ξ t - s) * Real.exp (-ω * t))
      (ω * (s - p t) * Real.exp (-ω * t)) t := by
    intro t
    have h := ((hξ t).sub_const s).mul (hasDerivAt_exp_mul (-ω) t)
    have e : ω * (ξ t - p t) * Real.exp (-ω * t) + (ξ t - s) * (-ω * Real.exp (-ω * t))
        = ω * (s - p t) * Real.exp (-ω * t) := by ring
    rw [e] at h
    exact h
  have hmono : Monotone fun t => (ξ t - s) * Real.exp (-ω * t) := by
    refine monotone_of_deriv_nonneg (fun t => (hd t).differentiableAt) fun t => ?_
    rw [(hd t).deriv]
    have : 0 ≤ s - p t := by linarith [hp t]
    positivity
  have h0 : (ξ 0 - s) * Real.exp (-ω * 0) ≤ (ξ t - s) * Real.exp (-ω * t) := hmono ht
  rw [mul_zero, Real.exp_zero, mul_one] at h0
  have h1 := mul_le_mul_of_nonneg_right h0 (Real.exp_pos (ω * t)).le
  have e : Real.exp (-ω * t) * Real.exp (ω * t) = 1 := by
    rw [← Real.exp_add]; simp
  rw [mul_assoc, e, mul_one] at h1
  linarith

/-- So without a step nobody is saved whose capture point is outside: it passes every bound. -/
theorem without_step_falls (ω s far : ℝ) (ξ p : ℝ → ℝ) (hω : 0 < ω) (hp : ∀ t, p t ≤ s)
    (hξ : ∀ t, HasDerivAt ξ (ω * (ξ t - p t)) t) (h0 : s < ξ 0) : ∃ t, 0 ≤ t ∧ far < ξ t := by
  have hs : 0 < ξ 0 - s := by linarith
  have ht : 0 ≤ |far - s| / (ω * (ξ 0 - s)) := by positivity
  refine ⟨_, ht, ?_⟩
  have h1 := without_step_runs_away ω s ξ p hω hp hξ _ ht
  have h3 := Real.add_one_le_exp (ω * (|far - s| / (ω * (ξ 0 - s))))
  have e : (ξ 0 - s) * (ω * (|far - s| / (ω * (ξ 0 - s)))) = |far - s| := by
    have := hω.ne'; have := hs.ne'; field_simp
  have h5 := le_abs_self (far - s)
  have h6 := mul_le_mul_of_nonneg_left h3 hs.le
  rw [mul_add, e, mul_one] at h6
  linarith

/-- Within the feet it can be held: pressing just there keeps the capture point where it is, and the
weight comes to rest over it. -/
theorem within_feet_rests (ω ξ x0 : ℝ) (hω : 0 < ω) :
    (∀ t, HasDerivAt (fun t => ξ + (x0 - ξ) * Real.exp (-ω * t))
      (ω * (ξ - (ξ + (x0 - ξ) * Real.exp (-ω * t)))) t) ∧
    Filter.Tendsto (fun t => ξ + (x0 - ξ) * Real.exp (-ω * t)) Filter.atTop (nhds ξ) := by
  constructor
  · intro t
    have h := ((hasDerivAt_exp_mul (-ω) t).const_mul (x0 - ξ)).const_add ξ
    have e : (x0 - ξ) * (-ω * Real.exp (-ω * t))
        = ω * (ξ - (ξ + (x0 - ξ) * Real.exp (-ω * t))) := by ring
    rw [e] at h
    exact h
  · have h : Filter.Tendsto (fun t : ℝ => -ω * t) Filter.atTop Filter.atBot :=
      Filter.tendsto_id.const_mul_atTop_of_neg (by linarith)
    have := ((Real.tendsto_exp_atBot.comp h).const_mul (x0 - ξ)).const_add ξ
    simpa using this

/-- A step that lands after `time`, with a foot that covers `half` to each side and a leg that gets it as
far as `reach`, has the capture point under it exactly when that is within reach by then. -/
theorem step_saves_iff (ω ξ0 s time reach half : ℝ) (hh : 0 ≤ half) :
    (∃ foot, foot ≤ reach ∧ |expected ω ξ0 s time - foot| ≤ half) ↔
      expected ω ξ0 s time ≤ reach + half := by
  constructor
  · rintro ⟨foot, h1, h2⟩
    linarith [(abs_le.1 h2).2]
  · intro h
    rcases le_total (expected ω ξ0 s time) reach with h1 | h1
    · exact ⟨_, h1, by simpa using hh⟩
    · exact ⟨reach, le_rfl, abs_le.2 ⟨by linarith, by linarith⟩⟩

/-- FALSE: that who does not step yet stands.  `balance` waits until it is `OUTSIDE`, 4.5 cm, beyond the
feet.  At 2 cm it is lost without a step already, and gets there by itself: the time is lost. -/
theorem waiting_is_no_standing :
    ∃ out : ℝ, 0 < out ∧ out < 0.045 ∧
      ∀ (ω s : ℝ) (ξ p : ℝ → ℝ), 0 < ω → (∀ t, p t ≤ s) →
        (∀ t, HasDerivAt ξ (ω * (ξ t - p t)) t) → ξ 0 = s + out → ∃ t, 0 ≤ t ∧ s + 0.045 < ξ t := by
  refine ⟨0.02, by norm_num, by norm_num, fun ω s ξ p hω hp hξ h0 => ?_⟩
  exact without_step_falls ω s _ ξ p hω hp hξ (by rw [h0]; norm_num)

end Lrg
