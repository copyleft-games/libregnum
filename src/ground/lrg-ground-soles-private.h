/* lrg-ground-soles-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Ground for feet: finer columns that lie over those of an LrgGround, only where somebody
 * stepped.  Not installed.
 */

#pragma once

#include "lrg-ground.h"

G_BEGIN_DECLS

typedef struct _LrgGroundSoles LrgGroundSoles;

/* @coarse: not kept alive by it */
G_GNUC_INTERNAL LrgGroundSoles * _lrg_ground_soles_new  (LrgGround      *coarse,
                                                         gdouble         cell);
G_GNUC_INTERNAL void             _lrg_ground_soles_free (LrgGroundSoles *self);

/* The fine ground, for who draws it */
G_GNUC_INTERNAL LrgGround      * _lrg_ground_soles_get_ground (LrgGroundSoles *self);

/* Something with a shape presses, as lrg_ground_press_shape().  Returns m that it went in; 0
 * where wheels have made the ground too hard for it. */
G_GNUC_INTERNAL gdouble          _lrg_ground_soles_press (LrgGroundSoles     *self,
                                                          gdouble             x,
                                                          gdouble             z,
                                                          gdouble             half_x,
                                                          gdouble             half_z,
                                                          gdouble             turn,
                                                          gdouble             tilt,
                                                          LrgGroundShapeFunc  func,
                                                          gpointer            user_data,
                                                          gdouble             force);

/* The coarse ground from (@x0, @z0) to (@x1, @z1) is another: prints that it lies under are
 * gone where it moved. */
G_GNUC_INTERNAL void             _lrg_ground_soles_follow (LrgGroundSoles *self,
                                                           gdouble         x0,
                                                           gdouble         z0,
                                                           gdouble         x1,
                                                           gdouble         z1);

/* All prints, packed; NULL when there are none */
G_GNUC_INTERNAL GBytes         * _lrg_ground_soles_pack   (LrgGroundSoles *self);
/* Puts them back on the same coarse ground.  All or nothing. */
G_GNUC_INTERNAL gboolean         _lrg_ground_soles_unpack (LrgGroundSoles *self,
                                                           GBytes         *bytes,
                                                           GError        **error);

G_END_DECLS
