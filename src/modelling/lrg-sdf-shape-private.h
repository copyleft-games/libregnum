/* lrg-sdf-shape-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What the mesher needs from an LrgSdfShape.
 */

#pragma once

#include "lrg-sdf-shape.h"

G_BEGIN_DECLS

G_GNUC_INTERNAL gfloat _lrg_sdf_shape_eval (const LrgSdfShape *self,
                                            const gfloat      *p);

/* The linear colour at a surface point (@color keeps its value when the
 * shape has none) and the material slot. */
G_GNUC_INTERNAL guint _lrg_sdf_shape_eval_material (const LrgSdfShape *self,
                                                    const gfloat      *p,
                                                    gfloat            *color);

G_GNUC_INTERNAL gboolean _lrg_sdf_shape_has_material (const LrgSdfShape *self);

/* A private copy to evaluate many times, also from several threads: it keeps
 * what a deformation has to know about its children.  Materials and distances
 * are those of @self, which must outlive it. */
G_GNUC_INTERNAL LrgSdfShape * _lrg_sdf_shape_freeze (const LrgSdfShape *self);

/* FALSE with a C function in it. */
G_GNUC_INTERNAL gboolean _lrg_sdf_shape_is_thread_safe (const LrgSdfShape *self);

/* How many times too large a distance may be anywhere in a box; 0 when
 * that is unknown or so large that skipping space would not pay. */
G_GNUC_INTERNAL gdouble _lrg_sdf_shape_get_lipschitz (const LrgSdfShape *self,
                                                      const gfloat      *min,
                                                      const gfloat      *max);

/* Shrinks a box that contains the shape to little more than the shape, where
 * the slope of its distance is known. */
G_GNUC_INTERNAL void _lrg_sdf_shape_tighten_bounds (const LrgSdfShape *self,
                                                    gfloat            *min,
                                                    gfloat            *max);

G_END_DECLS
