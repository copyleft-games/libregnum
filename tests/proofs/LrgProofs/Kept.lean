/- SPDX-License-Identifier: AGPL-3.0-or-later -/
import LrgProofs.Impulse
import LrgProofs.Compliance

/-! The four that are off at first (0.41).

C: `turn_freely`, `setup_at_one_place` (src/physics/lrg-dynamics.c), `substep` with `keeps_speed`
(src/physics/lrg-rope.c), `soften` (src/physics/lrg-cloth.c). -/

namespace Lrg
open V3

/-! ### a body that turns freely -/

/-- `v'` is `v` turned by the vector `a` as Cayley has it: `v' - v = a x (v + v') / 2`. -/
def Turned (a v v' : V3) : Prop := v' - v = cross a ((1 / 2 : ℝ) • (v + v'))

/-- `lrg_dyn_quat_rotate` by the quaternion `(a / 2, 1)`, made as long as 1. -/
noncomputable def quatTurn (a v : V3) : V3 :=
  let n := 1 + dot a a / 4
  v + (1 / n) • (cross a v + (1 / 2 : ℝ) • cross a (cross a v))

/-- `lrg_dyn_quat_add_rotation` is just that turn. -/
theorem quat_is_cayley (a v : V3) : Turned a v (quatTurn a v) := by
  have hn : 1 + (a.x * a.x + a.y * a.y + a.z * a.z) / 4 ≠ 0 := by
    nlinarith [mul_self_nonneg a.x, mul_self_nonneg a.y, mul_self_nonneg a.z]
  have hn' : 4 + (a.x * a.x + a.y * a.y + a.z * a.z) ≠ 0 := by
    nlinarith [mul_self_nonneg a.x, mul_self_nonneg a.y, mul_self_nonneg a.z]
  unfold Turned quatTurn
  ext <;> simp only [cross, dot, add_x, add_y, add_z, sub_x, sub_y, sub_z, smul_x, smul_y, smul_z]
  all_goals field_simp; ring

theorem dot_self_eq_zero (v : V3) (h : dot v v = 0) : v = 0 := by
  unfold dot at h
  ext
  · simp; nlinarith [mul_self_nonneg v.x, mul_self_nonneg v.y, mul_self_nonneg v.z]
  · simp; nlinarith [mul_self_nonneg v.x, mul_self_nonneg v.y, mul_self_nonneg v.z]
  · simp; nlinarith [mul_self_nonneg v.x, mul_self_nonneg v.y, mul_self_nonneg v.z]

/-- There is only one such turn. -/
theorem turned_unique (a v u w : V3) (hu : Turned a v u) (hw : Turned a v w) : u = w := by
  have hx := congrArg V3.x hu; have hy := congrArg V3.y hu; have hz := congrArg V3.z hu
  have kx := congrArg V3.x hw; have ky := congrArg V3.y hw; have kz := congrArg V3.z hw
  simp only [cross, add_x, add_y, add_z, sub_x, sub_y, sub_z, smul_x, smul_y, smul_z]
    at hx hy hz kx ky kz
  have h : dot (u - w) (u - w) = 0 := by
    simp only [dot, sub_x, sub_y, sub_z]
    linear_combination (u.x - w.x) * (hx - kx) + (u.y - w.y) * (hy - ky) + (u.z - w.z) * (hz - kz)
  have h0 := dot_self_eq_zero _ h
  have ex := congrArg V3.x h0; have ey := congrArg V3.y h0; have ez := congrArg V3.z h0
  simp only [sub_x, sub_y, sub_z, zero_x, zero_y, zero_z] at ex ey ez
  ext <;> linarith

/-- What `turn_freely` solves, in the space of the body: `m` is half way between `w` and `w'`. -/
def Gyro (i : Sym3) (dt : ℝ) (w w' : V3) : Prop :=
  i.mul w' - i.mul w =
    (-dt) • cross ((1 / 2 : ℝ) • (w + w')) (i.mul ((1 / 2 : ℝ) • (w + w')))

/-- The energy stays, for every step size, however long. -/
theorem gyro_keeps_energy (i : Sym3) (dt : ℝ) (w w' : V3) (H : Gyro i dt w w') :
    dot w' (i.mul w') = dot w (i.mul w) := by
  unfold Gyro at H
  have hx := congrArg V3.x H; have hy := congrArg V3.y H; have hz := congrArg V3.z H
  simp only [cross, Sym3.mul, add_x, add_y, add_z, sub_x, sub_y, sub_z, smul_x, smul_y, smul_z]
    at hx hy hz
  simp only [dot, Sym3.mul]
  linear_combination (w.x + w'.x) * hx + (w.y + w'.y) * hy + (w.z + w'.z) * hz

/-- In the space of the body the spin turns by `- dt m`. -/
theorem gyro_turns_spin (i : Sym3) (dt : ℝ) (w w' : V3) (H : Gyro i dt w w') :
    Turned (dt • ((1 / 2 : ℝ) • (w + w'))) (i.mul w') (i.mul w) := by
  unfold Gyro at H
  have hx := congrArg V3.x H; have hy := congrArg V3.y H; have hz := congrArg V3.z H
  simp only [cross, Sym3.mul, add_x, add_y, add_z, sub_x, sub_y, sub_z, smul_x, smul_y, smul_z]
    at hx hy hz
  unfold Turned
  ext <;> simp only [cross, Sym3.mul, add_x, add_y, add_z, sub_x, sub_y, sub_z, smul_x, smul_y,
    smul_z]
  · linear_combination -hx
  · linear_combination -hy
  · linear_combination -hz

/-- And so, as the body itself turns by `dt m` first (in its own space, before what it was turned by
already), the spin seen from the world is what it was: to the last bit of a real number. -/
theorem gyro_keeps_spin (i : Sym3) (dt : ℝ) (w w' : V3) (H : Gyro i dt w w') :
    quatTurn (dt • ((1 / 2 : ℝ) • (w + w'))) (i.mul w') = i.mul w :=
  turned_unique _ _ _ _ (quat_is_cayley _ _) (gyro_turns_spin i dt w w' H)

/-! ### pushed at one place -/

/-- Half way between the two surfaces friction turns nobody, and the normal push does what it did. -/
theorem one_place_keeps_angular (a b : Body) (ha : a.Good) (hb : b.Good) (p atA atB : V3) :
    (a.push (-p) ((1 / 2 : ℝ) • (atA + atB))).angular
      + (b.push p ((1 / 2 : ℝ) • (atA + atB))).angular = a.angular + b.angular :=
  meeting_pair_keeps_angular a b ha hb p _

theorem one_place_same_normal (atA atB pos n : V3) (gap push : ℝ) (h : atB - atA = gap • n) :
    cross ((1 / 2 : ℝ) • (atA + atB) - pos) (push • n) = cross (atA - pos) (push • n) := by
  have hx := congrArg V3.x h; have hy := congrArg V3.y h; have hz := congrArg V3.z h
  simp only [sub_x, sub_y, sub_z, smul_x, smul_y, smul_z] at hx hy hz
  ext <;> simp only [cross, add_x, add_y, add_z, sub_x, sub_y, sub_z, smul_x, smul_y, smul_z]
  · linear_combination push / 2 * n.z * hy - push / 2 * n.y * hz
  · linear_combination push / 2 * n.x * hz - push / 2 * n.z * hx
  · linear_combination push / 2 * n.y * hx - push / 2 * n.x * hy

/-! ### rope -/

/-- What is kept is the way of the usual time: `way * by`, `by = dt / usual`, and back. -/
theorem rope_keeps_speed (v usual dt1 dt2 : ℝ) (h0 : usual ≠ 0) (h1 : dt1 ≠ 0) (h2 : dt2 ≠ 0) :
    ((v * dt1) / (dt1 / usual)) * (dt2 / usual) / dt2 = v := by field_simp

/-! ### cloth that hangs

One edge under a load that pulls it by `a` m/s² hangs still: in each substep it falls by `a h^2`, and the
projection takes that back, `err = c / (1 + c) (err + a h^2)`. -/

/-- As it was: too long by `c a h^2`.  Half the substep, a quarter of the stretch. -/
theorem old_stretch_fades (c a h err : ℝ) (hc : 0 ≤ c)
    (H : err = c / (1 + c) * (err + a * h ^ 2)) : err = c * a * h ^ 2 := by
  have h1 : 1 + c ≠ 0 := by positivity
  field_simp at H
  linarith

/-- With `c (usual / h)^2` in place of `c`: the same stretch whatever the substep, and that which it
has with the usual one. -/
theorem steady_stretch_is_the_same (c a h usual err : ℝ) (hc : 0 ≤ c) (hh : h ≠ 0)
    (H : err = c * (usual / h) ^ 2 / (1 + c * (usual / h) ^ 2) * (err + a * h ^ 2)) :
    err = c * a * usual ^ 2 := by
  have := old_stretch_fades (c * (usual / h) ^ 2) a h err (by positivity) H
  rw [this]; field_simp

/-- That is an implicit step of a spring: `m (x - free) / h^2 = - k x`, with `k = m / (c usual^2)`.  So it
never adds energy (`implicit_spring_takes_energy`). -/
theorem steady_is_a_spring (m c h usual free : ℝ) (hm : 0 < m) (hc : 0 < c) (hh : 0 < h)
    (hu : 0 < usual) :
    let c' := c * (usual / h) ^ 2
    let x := c' / (1 + c') * free
    m * (x - free) / h ^ 2 = -(m / (c * usual ^ 2) * x) := by
  intro c' x
  have h1 : 1 + c' ≠ 0 := by positivity
  have h2 : c' = c * usual ^ 2 / h ^ 2 := by simp only [c']; field_simp
  have h3 : c * usual ^ 2 ≠ 0 := by positivity
  have h4 : c * usual ^ 2 = c' * h ^ 2 := by rw [h2]; field_simp
  have h5 : c' ≠ 0 := by simp only [c']; positivity
  simp only [x]
  rw [h4]
  field_simp
  ring

end Lrg
