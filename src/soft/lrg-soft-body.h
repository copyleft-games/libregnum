/* lrg-soft-body.h
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgSoftBody: something thick that gives: a cushion, a rubber ball, a jelly.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "lrg-soft-thing.h"

G_BEGIN_DECLS

#define LRG_TYPE_SOFT_BODY (lrg_soft_body_get_type ())

/**
 * LrgSoftBody:
 *
 * A closed mesh in a cage of cubes.  The cubes bend, keep their volume as Poisson's ratio
 * says, and carry the mesh along.  It is solid, or a skin with gas in it.
 *
 * Since: 0.39
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgSoftBody, lrg_soft_body, LRG, SOFT_BODY, LrgSoftThing)

/**
 * lrg_soft_body_new:
 * @stuff: what it is made of: `stiffness`, `density` and, if known, `poisson-ratio`,
 *   `damping`, `yield-strength`, `porosity`
 * @points: (array length=n_floats): x, y and z of the corners of a closed mesh, m
 * @n_floats: three for each corner
 * @triangles: (array length=n_indices): three corners for each triangle, counterclockwise
 *   from outside
 * @n_indices: three for each triangle
 * @cell: m, the edge of a cube; 0: a sixth of its longest side.  Half as large costs some
 *   sixteen times as much
 * @error: return location for an error
 *
 * Returns: (transfer full) (nullable): it, at rest where the mesh is; %NULL for a mesh
 *   that is not closed or a cage of more than 32768 cubes
 *
 * Since: 0.39
 */
LRG_AVAILABLE_IN_ALL
LrgSoftBody * lrg_soft_body_new (const LrgStuff *stuff,
                                 const gfloat   *points,
                                 guint           n_floats,
                                 const guint32  *triangles,
                                 guint           n_indices,
                                 gdouble         cell,
                                 GError        **error);

/**
 * lrg_soft_body_new_box:
 * @stuff: what it is made of
 * @half: (array fixed-size=3): m from its middle to its sides
 * @cell: m, about the edge of a cube; 0: a sixth of its longest side
 *
 * A box about 0, 0, 0 with a mesh fine enough to be dented.
 *
 * Returns: (transfer full) (nullable): it; %NULL for sizes that cannot be
 *
 * Since: 0.39
 */
LRG_AVAILABLE_IN_ALL
LrgSoftBody * lrg_soft_body_new_box (const LrgStuff *stuff,
                                     const gfloat   *half,
                                     gdouble         cell);

/**
 * lrg_soft_body_new_ball:
 * @stuff: what it is made of
 * @radius: m
 * @cell: m, the edge of a cube; 0: a sixth of its width
 *
 * A ball about 0, 0, 0.
 *
 * Returns: (transfer full) (nullable): it; %NULL for sizes that cannot be
 *
 * Since: 0.39
 */
LRG_AVAILABLE_IN_ALL
LrgSoftBody * lrg_soft_body_new_ball (const LrgStuff *stuff,
                                      gdouble         radius,
                                      gdouble         cell);

/**
 * lrg_soft_body_place:
 * @self: an #LrgSoftBody
 * @matrix: (array fixed-size=16): where to, by columns, without a scale, for its shape as
 *   it was made
 *
 * Puts it there at once, at rest and without load.  What stayed bent stays.
 *
 * Since: 0.39
 */
LRG_AVAILABLE_IN_ALL
void lrg_soft_body_place (LrgSoftBody  *self,
                          const gfloat *matrix);

/**
 * lrg_soft_body_get_place:
 * @self: an #LrgSoftBody
 * @out_matrix: (out caller-allocates) (array fixed-size=16): how it lies as a whole, by
 *   columns: the turn and place that fit its corners best
 *
 * Since: 0.39
 */
LRG_AVAILABLE_IN_ALL
void lrg_soft_body_get_place (LrgSoftBody *self,
                              gfloat      *out_matrix);

/**
 * lrg_soft_body_set_velocity:
 * @self: an #LrgSoftBody
 * @velocity: (array fixed-size=3): m/s of its middle
 * @spin: (array fixed-size=3) (nullable): rad/s about that
 *
 * Since: 0.39
 */
LRG_AVAILABLE_IN_ALL
void lrg_soft_body_set_velocity (LrgSoftBody  *self,
                                 const gfloat *velocity,
                                 const gfloat *spin);

/**
 * lrg_soft_body_set_gas:
 * @self: an #LrgSoftBody
 * @skin: m, how thick its skin is; 0: it is solid again
 * @pressure: Pa above the air outside, as it was made; 0: as much as outside
 * @leak: share of the gas that is lost in a second
 *
 * Makes a ball, a tyre, an air bed of it: only a skin with gas in it, which is pressed
 * together as fast blows do it (p V^1.4).
 *
 * Returns: %FALSE when that cannot be
 *
 * Since: 0.39
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_soft_body_set_gas (LrgSoftBody *self,
                                gdouble      skin,
                                gdouble      pressure,
                                gdouble      leak);

/**
 * lrg_soft_body_get_pressure:
 * @self: an #LrgSoftBody
 *
 * Returns: Pa in it above the air outside, now; 0 for one that is solid
 *
 * Since: 0.39
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_soft_body_get_pressure (LrgSoftBody *self);

/**
 * lrg_soft_body_get_volume:
 * @self: an #LrgSoftBody
 *
 * Returns: m3 within its mesh, now
 *
 * Since: 0.39
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_soft_body_get_volume (LrgSoftBody *self);

/**
 * lrg_soft_body_set_frame:
 * @self: an #LrgSoftBody
 * @frame: 0 to 4095: a bone, a hand, anything that is moved from outside
 * @matrix: (array fixed-size=16): its place in the world at the end of the coming step
 *
 * As lrg_soft_rods_set_frame().
 *
 * Since: 0.39
 */
LRG_AVAILABLE_IN_ALL
void lrg_soft_body_set_frame (LrgSoftBody  *self,
                              guint         frame,
                              const gfloat *matrix);

/**
 * lrg_soft_body_hold:
 * @self: an #LrgSoftBody
 * @low: (array fixed-size=3): the lowest corner of a box in the world, m
 * @high: (array fixed-size=3): its highest corner
 * @frame: by which frame; %G_MAXUINT lets go
 *
 * Holds the corners of its cage that lie in that box where they are now, relative to the
 * frame: flesh on a bone, a cushion on a chair.
 *
 * Returns: how many corners that were
 *
 * Since: 0.39
 */
LRG_AVAILABLE_IN_ALL
guint lrg_soft_body_hold (LrgSoftBody  *self,
                          const gfloat *low,
                          const gfloat *high,
                          guint         frame);

/**
 * lrg_soft_body_get_triangles:
 * @self: an #LrgSoftBody
 * @out_n_indices: (out) (optional): three for each triangle
 *
 * Returns: (transfer none) (array length=out_n_indices): corners of
 *   lrg_soft_thing_get_points(); they stay
 *
 * Since: 0.39
 */
LRG_AVAILABLE_IN_ALL
const guint32 * lrg_soft_body_get_triangles (LrgSoftBody *self,
                                             guint       *out_n_indices);

/**
 * lrg_soft_body_get_normals:
 * @self: an #LrgSoftBody
 * @out_n_floats: (out) (optional): three for each corner
 *
 * Returns: (transfer none) (array length=out_n_floats): which way the mesh looks at each
 *   corner, now
 *
 * Since: 0.39
 */
LRG_AVAILABLE_IN_ALL
const gfloat * lrg_soft_body_get_normals (LrgSoftBody *self,
                                          guint       *out_n_floats);

/**
 * lrg_soft_body_get_cage:
 * @self: an #LrgSoftBody
 * @out_cell: (out) (optional): m, the edge of a cube
 *
 * Returns: how many cubes it has
 *
 * Since: 0.39
 */
LRG_AVAILABLE_IN_ALL
guint lrg_soft_body_get_cage (LrgSoftBody *self,
                              gdouble     *out_cell);

/**
 * lrg_soft_body_get_dent:
 * @self: an #LrgSoftBody
 *
 * Returns: the largest strain that stayed in it; 0: it has the shape it was made with
 *
 * Since: 0.39
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_soft_body_get_dent (LrgSoftBody *self);

/**
 * lrg_soft_body_smooth_out:
 * @self: an #LrgSoftBody
 *
 * Forgets what stayed bent, as somebody who shakes up a cushion does.
 *
 * Since: 0.39
 */
LRG_AVAILABLE_IN_ALL
void lrg_soft_body_smooth_out (LrgSoftBody *self);

G_END_DECLS
