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

G_END_DECLS
