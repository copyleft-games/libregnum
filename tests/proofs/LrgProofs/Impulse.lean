/- SPDX-License-Identifier: AGPL-3.0-or-later -/
import LrgProofs.Vec

/-! Pairs of impulses.

C: `cs_row_apply`, `lrg_solver_body_apply_impulse` (src/physics/lrg-contact-solver.c),
`add_push` (src/soft/lrg-soft-world.c), `solve_edges` (src/physics/lrg-cloth.c). -/

namespace Lrg
open V3

/-- `LrgSolverBody`, as far as an impulse goes; `inertia` is what `invInertia` is the inverse of. -/
structure Body where
  pos : V3
  mass : ℝ
  invMass : ℝ
  inertia : Sym3
  invInertia : Sym3
  vel : V3
  spin : V3

/-- What the C takes for granted of a body that moves. -/
structure Body.Good (b : Body) : Prop where
  mass_inv : b.mass * b.invMass = 1
  inertia_inv : ∀ v, b.inertia.mul (b.invInertia.mul v) = v

def Body.momentum (b : Body) : V3 := b.mass • b.vel

/-- About the origin. -/
def Body.angular (b : Body) : V3 := cross b.pos (b.mass • b.vel) + b.inertia.mul b.spin

/-- `lrg_solver_body_apply_impulse`: the impulse `p` at the place `at'`. -/
def Body.push (b : Body) (p at' : V3) : Body :=
  { b with
    vel := b.vel + b.invMass • p
    spin := b.spin + b.invInertia.mul (cross (at' - b.pos) p) }

theorem Sym3.mul_add (m : Sym3) (a b : V3) : m.mul (a + b) = m.mul a + m.mul b := by
  ext <;> simp [Sym3.mul] <;> ring

theorem push_momentum (b : Body) (h : b.Good) (p at' : V3) :
    (b.push p at').momentum = b.momentum + p := by
  have hm := h.mass_inv
  ext <;> simp [Body.push, Body.momentum]
  · linear_combination p.x * hm
  · linear_combination p.y * hm
  · linear_combination p.z * hm

theorem push_angular (b : Body) (h : b.Good) (p at' : V3) :
    (b.push p at').angular = b.angular + cross at' p := by
  have hm := h.mass_inv
  have hi := h.inertia_inv (cross (at' - b.pos) p)
  unfold Body.angular Body.push
  simp only [Sym3.mul_add, hi]
  ext <;> simp [cross]
  · linear_combination (b.pos.y * p.z - b.pos.z * p.y) * hm
  · linear_combination (b.pos.z * p.x - b.pos.x * p.z) * hm
  · linear_combination (b.pos.x * p.y - b.pos.y * p.x) * hm

/-- `cs_row_apply`: `-p` on A at its place, `+p` on B at its own. -/
theorem pair_keeps_momentum (a b : Body) (ha : a.Good) (hb : b.Good) (p atA atB : V3) :
    (a.push (-p) atA).momentum + (b.push p atB).momentum = a.momentum + b.momentum := by
  rw [push_momentum a ha, push_momentum b hb]
  ext <;> simp <;> ring

/-- What a pair adds to the angular momentum: the way between the two places, across `p`. -/
theorem pair_angular (a b : Body) (ha : a.Good) (hb : b.Good) (p atA atB : V3) :
    (a.push (-p) atA).angular + (b.push p atB).angular
      = a.angular + b.angular + cross (atB - atA) p := by
  rw [push_angular a ha, push_angular b hb]
  ext <;> simp [cross] <;> ring

/-- The normal row: the two places differ along the normal, and so does the push. -/
theorem normal_pair_keeps_angular (a b : Body) (ha : a.Good) (hb : b.Good) (n atA atB : V3)
    (push gap : ℝ) (h : atB - atA = gap • n) :
    (a.push (-(push • n)) atA).angular + (b.push (push • n) atB).angular
      = a.angular + b.angular := by
  rw [pair_angular a b ha hb, h]
  ext <;> simp [cross] <;> ring

/-- Any pair at one place, friction as well. -/
theorem meeting_pair_keeps_angular (a b : Body) (ha : a.Good) (hb : b.Good) (p at' : V3) :
    (a.push (-p) at').angular + (b.push p at').angular = a.angular + b.angular := by
  rw [pair_angular a b ha hb]
  ext <;> simp [cross]

/-- FALSE for the friction rows of `lrg_dyn_manifold_setup`: each body is pushed at its own
surface, and where the surfaces are not at one height the pair turns both.  Two things with
mass 1 one metre in depth, and friction 1. -/
theorem friction_pair_can_turn :
    ∃ (a b : Body) (n p atA atB : V3) (gap : ℝ), a.Good ∧ b.Good ∧ atB - atA = gap • n ∧
      dot n p = 0 ∧
      (a.push (-p) atA).angular + (b.push p atB).angular ≠ a.angular + b.angular := by
  let one : Sym3 := ⟨1, 1, 1, 0, 0, 0⟩
  let c : Body := ⟨0, 1, 1, one, one, 0, 0⟩
  have hc : c.Good := ⟨by simp [c], fun v => by ext <;> simp [c, one, Sym3.mul]⟩
  refine ⟨c, c, ⟨0, 1, 0⟩, ⟨1, 0, 0⟩, 0, ⟨0, 1, 0⟩, 1, hc, hc, ?_, ?_, ?_⟩
  · ext <;> simp
  · simp [dot]
  · rw [pair_angular c c hc hc]
    intro h
    have := congrArg V3.z h
    simp [cross, c, Body.angular, Sym3.mul] at this

/-- `add_push`, a soft body: a push on a place within a cube, shared out to its eight corners by
weights that sum to 1, is the same push and the same turning push. -/
theorem shared_push {ι : Type*} (s : Finset ι) (w : ι → ℝ) (x : ι → V3) (f place : V3)
    (hw : ∑ i ∈ s, w i = 1)
    (hx : ∑ i ∈ s, w i * (x i).x = place.x) (hy : ∑ i ∈ s, w i * (x i).y = place.y)
    (hz : ∑ i ∈ s, w i * (x i).z = place.z) :
    (∑ i ∈ s, w i * f.x = f.x ∧ ∑ i ∈ s, w i * f.y = f.y ∧ ∑ i ∈ s, w i * f.z = f.z) ∧
    (∑ i ∈ s, (cross (x i) (w i • f)).x = (cross place f).x ∧
     ∑ i ∈ s, (cross (x i) (w i • f)).y = (cross place f).y ∧
     ∑ i ∈ s, (cross (x i) (w i • f)).z = (cross place f).z) := by
  refine ⟨⟨?_, ?_, ?_⟩, ?_, ?_, ?_⟩
  · rw [← Finset.sum_mul, hw, one_mul]
  · rw [← Finset.sum_mul, hw, one_mul]
  · rw [← Finset.sum_mul, hw, one_mul]
  all_goals
    simp only [cross, smul_x, smul_y, smul_z, ← hx, ← hy, ← hz, Finset.sum_mul,
      ← Finset.sum_sub_distrib]
    exact Finset.sum_congr rfl fun i _ => by ring

/-- FALSE for a body that turns freely.  `integrate_positions` of src/physics/lrg-dynamics.c turns it
and its inertia and keeps `angular_velocity`, where nature keeps `inertia * angular_velocity`.  A
body of inertia 1, 2, 3 that spins about the way between its first and third axis: after half a turn
those two have changed places. -/
theorem free_turning_changes_spin :
    ∃ (i i' : Sym3) (w : V3), i = ⟨1, 2, 3, 0, 0, 0⟩ ∧ i' = ⟨3, 2, 1, 0, 0, 0⟩ ∧
      w = ⟨1, 0, 1⟩ ∧ i.mul w ≠ i'.mul w := by
  refine ⟨_, _, _, rfl, rfl, rfl, fun h => ?_⟩
  have := congrArg V3.x h
  norm_num [Sym3.mul] at this

/-- `solve_edges` of cloth: both ends move along the edge by their inverse masses, and their
common centre stays. -/
theorem edge_keeps_centre (m0 m1 w0 w1 x0 x1 d s : ℝ) (h0 : m0 * w0 = 1) (h1 : m1 * w1 = 1) :
    m0 * (x0 + w0 * d * s) + m1 * (x1 - w1 * d * s) = m0 * x0 + m1 * x1 := by
  linear_combination d * s * h0 - d * s * h1

end Lrg
