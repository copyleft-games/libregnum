/- SPDX-License-Identifier: AGPL-3.0-or-later -/
import Mathlib

/-! What is lost becomes warmth, and none of it gets lost on the way.

C: `exchange`, `_lrg_soft_heat_advance`, `_lrg_soft_heat_rub` (src/soft/lrg-soft-heat.c) and
`count_losses` (src/physics/lrg-dynamics.c).  `C` is what a piece holds (J/K), `w` how much warmer it is
than at first (K). -/

namespace Lrg

open Finset

/-- An impulse works by the mean of the speeds before and after it: `count_losses`. -/
theorem impulse_works_by_the_mean (m v j : ℝ) (hm : m ≠ 0) :
    m * (v + j / m) ^ 2 / 2 - m * v ^ 2 / 2 = j * ((v + (v + j / m)) / 2) := by
  field_simp
  ring

/-- Many impulses in one step, in any order: each works by the mean of the speeds before the first and after
the last, and together that is all that the energy of motion changed by.  By the speeds in between it depends
on the order: a bed that pushes first seemed to feed joints that pull after it. -/
theorem impulses_work_by_the_mean {ι : Type*} (s : Finset ι) (j : ι → ℝ) (m v : ℝ) (hm : m ≠ 0) :
    m * (v + (∑ i ∈ s, j i) / m) ^ 2 / 2 - m * v ^ 2 / 2
      = ∑ i ∈ s, j i * ((v + (v + (∑ i ∈ s, j i) / m)) / 2) := by
  rw [← Finset.sum_mul]
  exact impulse_works_by_the_mean m v _ hm

/-- What stood still before its weight pulled at it and stands still after the floor pushed has lost
nothing to that push.  Counted from the speed that its weight gave it, it would be `m (g h)² / 2` in every
step, for good. -/
theorem resting_loses_nothing (j : ℝ) : j * (((0 : ℝ) + 0) / 2) = 0 := by ring

theorem counted_from_the_fall (m g h : ℝ) (hm : m ≠ 0) :
    -((m * (g * h)) * ((-(g * h) + (-(g * h) + (m * (g * h)) / m)) / 2)) = m * (g * h) ^ 2 / 2 := by
  field_simp
  ring

/-- `exchange`: what goes from a warmer piece to one beside it. -/
noncomputable def heatGoes (d Ca Cb k dt : ℝ) : ℝ :=
  d * (Ca * Cb / (Ca + Cb)) * (1 - Real.exp (-k * dt / (Ca * Cb / (Ca + Cb))))

/-- The difference fades and does not turn round, however long the step and however little one holds. -/
theorem exchange_fades (wa wb Ca Cb k dt : ℝ) (ha : 0 < Ca) (hb : 0 < Cb) :
    (wa - heatGoes (wa - wb) Ca Cb k dt / Ca) - (wb + heatGoes (wa - wb) Ca Cb k dt / Cb)
      = (wa - wb) * Real.exp (-k * dt / (Ca * Cb / (Ca + Cb))) := by
  unfold heatGoes
  have hs : Ca + Cb ≠ 0 := by positivity
  have ha' := ha.ne'
  have hb' := hb.ne'
  generalize Real.exp (-k * dt / (Ca * Cb / (Ca + Cb))) = e
  field_simp
  ring

/-- Neither gets warmer than the warmer one was: no thin cube gets hot by its neighbours. -/
theorem exchange_stays_between (wa wb Ca Cb k dt : ℝ) (ha : 0 < Ca) (hb : 0 < Cb) (hk : 0 ≤ k)
    (hdt : 0 ≤ dt) (hw : wb ≤ wa) :
    wb ≤ wa - heatGoes (wa - wb) Ca Cb k dt / Ca ∧ wa - heatGoes (wa - wb) Ca Cb k dt / Ca ≤ wa ∧
    wb ≤ wb + heatGoes (wa - wb) Ca Cb k dt / Cb ∧ wb + heatGoes (wa - wb) Ca Cb k dt / Cb ≤ wa := by
  have hf := exchange_fades wa wb Ca Cb k dt ha hb
  have hd : 0 ≤ wa - wb := by linarith
  have hc : 0 < Ca * Cb / (Ca + Cb) := by positivity
  have he : Real.exp (-k * dt / (Ca * Cb / (Ca + Cb))) ≤ 1 := by
    rw [Real.exp_le_one_iff]
    exact div_nonpos_of_nonpos_of_nonneg (by nlinarith [mul_nonneg hk hdt]) hc.le
  have hg : 0 ≤ heatGoes (wa - wb) Ca Cb k dt := by
    unfold heatGoes
    exact mul_nonneg (mul_nonneg hd hc.le) (by linarith)
  have h1 : 0 ≤ heatGoes (wa - wb) Ca Cb k dt / Ca := div_nonneg hg ha.le
  have h2 : 0 ≤ heatGoes (wa - wb) Ca Cb k dt / Cb := div_nonneg hg hb.le
  have h3 : 0 ≤ (wa - wb) * Real.exp (-k * dt / (Ca * Cb / (Ca + Cb))) :=
    mul_nonneg hd (Real.exp_pos _).le
  refine ⟨?_, ?_, ?_, ?_⟩ <;> linarith

/-- What the air takes in a step: at most all that a thing is warmer than it. -/
theorem air_never_overshoots (d A C dt : ℝ) (ho : 0 ≤ d) (hA : 0 ≤ A) (hC : 0 < C) (hdt : 0 ≤ dt) :
    0 ≤ d - d * (1 - Real.exp (-A * dt / C)) ∧
    d - d * (1 - Real.exp (-A * dt / C)) ≤ d := by
  have he : Real.exp (-A * dt / C) ≤ 1 := by
    rw [Real.exp_le_one_iff]
    exact div_nonpos_of_nonpos_of_nonneg (by nlinarith [mul_nonneg hA hdt]) hC.le
  have hp := Real.exp_pos (-A * dt / C)
  constructor <;> nlinarith

/-- The books of one thing: how warm its pieces are, what went into the air, what was put in. -/
structure HeatBooks (n : ℕ) where
  w : Fin n → ℝ
  gone : ℝ
  given : ℝ

/-- All that `_lrg_soft_heat_advance` does, piece by piece: `q` J come in, go from `a` to `b`, or leave. -/
inductive HeatMove (n : ℕ)
  | give (i : Fin n) (q : ℝ)
  | pass (a b : Fin n) (q : ℝ)
  | air (i : Fin n) (q : ℝ)

noncomputable def HeatBooks.move {n : ℕ} (C : Fin n → ℝ) (s : HeatBooks n) : HeatMove n → HeatBooks n
  | .give i q => { s with w := s.w + Pi.single i (q / C i), given := s.given + q }
  | .pass a b q => { s with w := s.w + Pi.single a (-q / C a) + Pi.single b (q / C b) }
  | .air i q => { s with w := s.w + Pi.single i (-q / C i), gone := s.gone + q }

noncomputable def HeatBooks.held {n : ℕ} (C : Fin n → ℝ) (s : HeatBooks n) : ℝ := ∑ i, C i * s.w i

theorem sum_single_heat {n : ℕ} (C : Fin n → ℝ) (hC : ∀ i, C i ≠ 0) (i : Fin n) (q : ℝ) :
    ∑ j, C j * (Pi.single i (q / C i) : Fin n → ℝ) j = q := by
  rw [Finset.sum_eq_single i]
  · rw [Pi.single_eq_same]
    field_simp [hC i]
  · intro j _ hj
    rw [Pi.single_eq_of_ne hj, mul_zero]
  · intro h
    exact absurd (Finset.mem_univ i) h

theorem move_balances {n : ℕ} (C : Fin n → ℝ) (hC : ∀ i, C i ≠ 0) (s : HeatBooks n) (m : HeatMove n) :
    (s.move C m).held C + (s.move C m).gone - (s.move C m).given = s.held C + s.gone - s.given := by
  cases m with
  | give i q =>
    simp only [HeatBooks.move, HeatBooks.held, Pi.add_apply, mul_add, Finset.sum_add_distrib,
      sum_single_heat C hC]
    ring
  | pass a b q =>
    simp only [HeatBooks.move, HeatBooks.held, Pi.add_apply, mul_add, Finset.sum_add_distrib,
      sum_single_heat C hC]
    ring
  | air i q =>
    simp only [HeatBooks.move, HeatBooks.held, Pi.add_apply, mul_add, Finset.sum_add_distrib,
      sum_single_heat C hC]
    ring

/-- The books balance: after any number of steps, what the pieces hold and what went into the air is what
was lost by motion. -/
theorem heat_books_balance {n : ℕ} (C : Fin n → ℝ) (hC : ∀ i, C i ≠ 0) (ms : List (HeatMove n)) :
    let s := ms.foldl (HeatBooks.move C) ⟨0, 0, 0⟩
    s.held C + s.gone = s.given := by
  have h : ∀ (ms : List (HeatMove n)) (s : HeatBooks n),
      (ms.foldl (HeatBooks.move C) s).held C + (ms.foldl (HeatBooks.move C) s).gone
        - (ms.foldl (HeatBooks.move C) s).given = s.held C + s.gone - s.given := by
    intro ms
    induction ms with
    | nil => intro s; rfl
    | cons m ms ih =>
      intro s
      rw [List.foldl_cons, ih, move_balances C hC]
  have h0 := h ms ⟨0, 0, 0⟩
  simp only [HeatBooks.held, Pi.zero_apply, mul_zero, Finset.sum_const_zero] at h0 ⊢
  linarith

/-- Two that rub get all of it between them, by their effusivities `a` and `b`. -/
theorem rubbing_is_shared (q a b : ℝ) : q * (a / (a + b)) + q * (1 - a / (a + b)) = q := by
  ring

end Lrg
