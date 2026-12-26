/* lrg-weight-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Sums over matter about a fixed origin, which add and subtract as numbers do, and
 * solids that know what is left of them below some depth.
 */

#pragma once

#include "lrg-mass.h"
#include "lrg-weight.h"

G_BEGIN_DECLS

/* mass, first and second moments: sums of m, m x, m x x (xx yy zz xy xz yz) */
typedef struct
{
	gdouble volume;
	gdouble m;
	gdouble x[3];
	gdouble s[6];
} Moments;

G_GNUC_INTERNAL void _lrg_moments_add       (Moments       *self,
                                             const Moments *other,
                                             gdouble        factor);
G_GNUC_INTERNAL void _lrg_moments_from_mass (Moments       *self,
                                             const LrgMass *mass);
G_GNUC_INTERNAL void _lrg_moments_to_mass   (const Moments *self,
                                             LrgMass       *mass);

typedef struct _WeightSolid WeightSolid;

/* A solid of a shape or of triangles; NULL for what has no matter in it. */
G_GNUC_INTERNAL WeightSolid * _lrg_weight_solid_new_shape (LrgPhysicsShape *shape);
G_GNUC_INTERNAL WeightSolid * _lrg_weight_solid_new_mesh  (const gfloat *positions,
                                                           guint         n_corners,
                                                           const guint  *indices,
                                                           guint         n_indices);
G_GNUC_INTERNAL void          _lrg_weight_solid_free      (WeightSolid *self);
G_GNUC_INTERNAL LrgMassMesh   _lrg_weight_solid_get_mesh  (const WeightSolid *self);
G_GNUC_INTERNAL gdouble       _lrg_weight_solid_get_area  (const WeightSolid *self);
/* how deep the middle is: a wall as thick leaves nothing inside */
G_GNUC_INTERNAL gdouble       _lrg_weight_solid_get_depth (const WeightSolid *self);
G_GNUC_INTERNAL void          _lrg_weight_solid_get_box   (const WeightSolid *self,
                                                           gdouble           *low,
                                                           gdouble           *high);
/* What lies deeper than @from but not deeper than @to, of density 1; @to may be
 * infinite */
G_GNUC_INTERNAL void          _lrg_weight_solid_between   (const WeightSolid *self,
                                                           gdouble            from,
                                                           gdouble            to,
                                                           Moments           *out);
/* What lies deeper than @depth as triangles that look outwards, of exactly the
 * volume the formulas give; FALSE when nothing does. */
G_GNUC_INTERNAL gboolean      _lrg_weight_solid_cavity    (const WeightSolid *self,
                                                           gdouble            depth,
                                                           GArray            *out_corners);

/* The part of a closed surface (nine doubles by triangle) on the @down side of the
 * plane down . x = height, all of it for minus infinity, of density 1, and the cut: its area and the second
 * moments of the cut about its middle along two axes across @down. */
typedef struct
{
	Moments inside;
	gdouble area;
	gdouble middle[3];
	gdouble axes[2][3];
	gdouble second[3];      /* aa, bb, ab */
} WeightCut;

G_GNUC_INTERNAL void _lrg_weight_cut (const gdouble *corners,
                                      guint          n_triangles,
                                      const gdouble *down,
                                      gdouble        height,
                                      WeightCut     *out);
/* The height (against @down) up to which @volume fills it. */
G_GNUC_INTERNAL gdouble _lrg_weight_fill (const gdouble *corners,
                                          guint          n_triangles,
                                          const gdouble *down,
                                          gdouble        volume,
                                          gdouble        first,
                                          WeightCut     *out);

/* Whether the filling of a part moves, how, and its angle of rest in degrees: NaN when
 * its material does not say; @out_thickness (nullable) its viscosity by density. */
G_GNUC_INTERNAL gboolean _lrg_weight_part_moves (LrgWeight        *self,
                                                 guint             part,
                                                 LrgWeightFilling *out_kind,
                                                 gdouble          *out_rest_angle,
                                                 gdouble          *out_thickness);

/* m2 of the surface of a part */
G_GNUC_INTERNAL gdouble  _lrg_weight_part_get_area (LrgWeight *self,
                                                    guint      part);

/* lrg_weight_set_dented() with a shape. */
G_GNUC_INTERNAL void     _lrg_weight_set_dented_shape (LrgWeight       *self,
                                                       guint            part,
                                                       LrgPhysicsShape *shape);

/* The filling of a part when down is @down (a unit vector in the coordinates of the
 * thing): its mass and its cut.  FALSE when it is empty or has no room to move. */
G_GNUC_INTERNAL gboolean _lrg_weight_settle (LrgWeight     *self,
                                             guint          part,
                                             const gdouble *down,
                                             gdouble       *height,
                                             LrgMass       *mass,
                                             WeightCut     *cut);

G_END_DECLS
