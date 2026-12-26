/- SPDX-License-Identifier: AGPL-3.0-or-later -/
import Mathlib

/-! Filling and water that go from one place to another.

C: `wander` (src/soft/lrg-soft-stuffed.c), `lrg_soft_filling_take`, `lrg_soft_filling_add`
(src/soft/lrg-soft-filling.c), `run_down`, `soak_and_dry` (src/substance/lrg-coat-water.c, the water of
a coat of hair). -/

namespace Lrg

variable {ι : Type*} [Fintype ι] [DecidableEq ι]

/-- `from->mass -= much; to->mass += much`. -/
def move (w : ι → ℝ) (a b : ι) (much : ℝ) : ι → ℝ :=
  fun i => w i - (if i = a then much else 0) + (if i = b then much else 0)

theorem move_keeps (w : ι → ℝ) (a b : ι) (much : ℝ) : ∑ i, move w a b much i = ∑ i, w i := by
  simp [move, Finset.sum_add_distrib, Finset.sum_sub_distrib]

/-- However many moves, one after the other. -/
theorem moves_keep (w : ι → ℝ) (l : List (ι × ι × ℝ)) :
    ∑ i, l.foldl (fun w t => move w t.1 t.2.1 t.2.2) w i = ∑ i, w i := by
  induction l generalizing w with
  | nil => rfl
  | cons t l ih => rw [List.foldl_cons, ih, move_keeps]

omit [Fintype ι] in
/-- `wander` takes no more than there is. -/
theorem move_leaves_some (w : ι → ℝ) (a b : ι) (share : ℝ) (hw : ∀ i, 0 ≤ w i) (h0 : 0 ≤ share)
    (i : ι) : 0 ≤ move w a b (min (w a * min share (1 / 10)) (w a / 2)) i := by
  have ha := hw a
  have hm : 0 ≤ min (w a * min share (1 / 10)) (w a / 2) :=
    le_min (mul_nonneg ha (le_min h0 (by norm_num))) (by linarith)
  have hle : min (w a * min share (1 / 10)) (w a / 2) ≤ w a := (min_le_right _ _).trans (by linarith)
  have hi := hw i
  unfold move
  generalize min (w a * min share (1 / 10)) (w a / 2) = much at *
  by_cases h1 : i = a
  · subst h1; split_ifs <;> linarith
  · split_ifs <;> linarith

/-- `run_down`: water is kept by area.  What goes, by the area it leaves and by that it gets to. -/
theorem runs_keep (la lb wa wb goes : ℝ) (ha : la ≠ 0) (hb : lb ≠ 0) :
    la * (wa - goes / la) + lb * (wb + goes / lb) = la * wa + lb * wb := by
  field_simp; ring

/-- What leaves a spot by all its links is no more than what is too much there. -/
theorem runs_leave_enough {κ : Type*} (s : Finset κ) (fall : κ → ℝ) (slope much part : ℝ)
    (hs : 0 < slope) (hsum : ∑ k ∈ s, fall k ≤ slope) (hm : 0 ≤ much) (h0 : 0 ≤ part)
    (h1 : part ≤ 1) : ∑ k ∈ s, much * part * fall k / slope ≤ much := by
  rw [← Finset.sum_div, ← Finset.mul_sum, div_le_iff₀ hs]
  have h2 : much * part ≤ much := by nlinarith
  have h3 := mul_le_mul_of_nonneg_left hsum (mul_nonneg hm h0)
  nlinarith

/-- `soak_and_dry`: from between the fibres into them, by the dry mass of those. -/
theorem soaks_keep (w r mass into : ℝ) (hm : mass ≠ 0) :
    (w - into) + (r + into / mass) * mass = w + r * mass := by
  field_simp; ring

/-- `lrg_soft_filling_take` and `_add`: a part is taken out and put back; never more than there
is. -/
theorem take_and_add (m wanted : ℝ) :
    (m - min wanted m) + min wanted m = m ∧ 0 ≤ m - min wanted m :=
  ⟨by ring, sub_nonneg.2 (min_le_right _ _)⟩

/-- And what is mixed is a mean by mass. -/
theorem mixing_keeps (m1 m2 u1 u2 : ℝ) (h : m1 + m2 ≠ 0) :
    (m1 + m2) * (u1 + m2 / (m1 + m2) * (u2 - u1)) = m1 * u1 + m2 * u2 := by
  field_simp; ring

end Lrg
