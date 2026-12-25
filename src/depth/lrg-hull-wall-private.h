/* lrg-hull-wall-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include "lrg-hull-wall.h"

G_BEGIN_DECLS

/* Whether its numbers are those of a wall. */
G_GNUC_INTERNAL gboolean _lrg_hull_wall_is_right   (const LrgHullWall *self);

/* The sides of the piece between two ribs, m. */
G_GNUC_INTERNAL void     _lrg_hull_wall_get_bay    (const LrgHullWall *self,
                                                    gdouble           *out_long,
                                                    gdouble           *out_short);

/* The largest stress of @pressure, in pascal. */
G_GNUC_INTERNAL gdouble  _lrg_hull_wall_get_stress (const LrgHullWall *self,
                                                    gdouble            pressure);

/* What is left of its strength when it is @off metres out of round. */
G_GNUC_INTERNAL gdouble  _lrg_hull_wall_get_round_share (const LrgHullWall     *self,
                                                         const LrgHullStrength *strength,
                                                         gdouble                off);
/* lrg_hull_wall_get_tension() when the strength is known. */
G_GNUC_INTERNAL gdouble  _lrg_hull_wall_tension_for     (const LrgHullWall     *self,
                                                         const LrgHullStrength *strength,
                                                         gdouble                pressure);

/* A shell that falls in: how far its walls have gone, 1 when they meet. */
typedef struct
{
	gdouble x;
	gdouble v;                         /* 1/s */
} HullFold;

/* m3 of @volume that are gone at @x. */
G_GNUC_INTERNAL gdouble  _lrg_hull_fold_share           (guint                  lobes,
                                                         gdouble                x);
/* Goes on for @dt or until the walls meet; TRUE then.  @gas is that of the air at
 * @fold as it comes in. */
G_GNUC_INTERNAL gboolean _lrg_hull_fold_step            (const LrgHullWall     *self,
                                                         guint                  lobes,
                                                         gdouble                volume,
                                                         gdouble                pressure,
                                                         gdouble                gas,
                                                         gdouble                density,
                                                         gdouble                dt,
                                                         HullFold              *fold,
                                                         gdouble               *out_used);
/* How far it is out when it begins: what it was out of round, or half its
 * thickness. */
G_GNUC_INTERNAL gdouble  _lrg_hull_fold_begin           (const LrgHullWall     *self,
                                                         gdouble                off);

G_END_DECLS
