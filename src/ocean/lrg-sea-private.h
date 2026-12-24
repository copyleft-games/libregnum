/* lrg-sea-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What the drawing needs of a sea.  Private.
 */

#pragma once

#include "lrg-sea.h"

G_BEGIN_DECLS

/* The waves with their phase at the world's (@x, @z), in numbers for a shader:
 * @a: direction, amplitude, wave number; @b: phase (radians), the pull towards
 * crests, the slope variance of it and all shorter ones, 0.  The longest come
 * first.  Returns how many; both hold LRG_SEA_MAX_WAVES x 4. */
G_GNUC_INTERNAL guint   _lrg_sea_upload      (LrgSea  *self,
                                              gdouble  x,
                                              gdouble  z,
                                              gfloat  *a,
                                              gfloat  *b);

/* What the middle of the drawn-together surface lies below the still level. */
G_GNUC_INTERNAL gfloat  _lrg_sea_get_lift    (LrgSea *self);

/* The fold (LrgSeaPoint) below which the surface breaks, so that the share of
 * whitecaps comes out. */
G_GNUC_INTERNAL gfloat  _lrg_sea_get_breaks  (LrgSea *self);

/* The fold at @n places at rest from (@a, @b), @step apart along x. */
G_GNUC_INTERNAL void    _lrg_sea_fold_row    (LrgSea  *self,
                                              gdouble  a,
                                              gdouble  b,
                                              gdouble  step,
                                              guint    n,
                                              gfloat  *out);

/* Where the water that is on the surface over (@x, @z) was at rest. */
G_GNUC_INTERNAL void    _lrg_sea_find_rest   (LrgSea  *self,
                                              gdouble  x,
                                              gdouble  z,
                                              gdouble *out_a,
                                              gdouble *out_b);

/* The mean period of the energy that is there, s; 0 for a flat sea. */
G_GNUC_INTERNAL gfloat  _lrg_sea_get_period  (LrgSea  *self);

/* lrg_sea_sample() that also says where the water of the surface there was at
 * rest, x and z. */
G_GNUC_INTERNAL void    _lrg_sea_sample_rest (LrgSea       *self,
                                              const gfloat *point,
                                              LrgSeaPoint  *out,
                                              gdouble      *out_rest);

/* How far the water of the surface that was at rest at (@a, @b) is from there. */
G_GNUC_INTERNAL void    _lrg_sea_move        (LrgSea  *self,
                                              gdouble  a,
                                              gdouble  b,
                                              gfloat  *out);

/* The most the waves can rise. */
G_GNUC_INTERNAL gfloat  _lrg_sea_get_highest (LrgSea *self);

/* Saving: everything that is not asked for by properties. */
G_GNUC_INTERNAL gchar * _lrg_sea_to_text     (LrgSea      *self);
G_GNUC_INTERNAL gboolean _lrg_sea_from_text  (LrgSea      *self,
                                              const gchar *text);

/* The waves that feel a ground, at @n places in a row along x, @step apart, each
 * with its depth below the level (0: nobody asks): how high the surface is there
 * (without crests sharpened), and how much water they carry, m2/s. */
G_GNUC_INTERNAL void     _lrg_sea_long_row       (LrgSea       *self,
                                                  gdouble       x,
                                                  gdouble       z,
                                                  gdouble       step,
                                                  guint         n,
                                                  const gfloat *depths,
                                                  gfloat       *height,
                                                  gfloat       *flow_x,
                                                  gfloat       *flow_z);

G_END_DECLS
