/* lrg-cloth-private.h
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What the skin of people does to cloth.  Not installed.
 */

#pragma once

#include "lrg-cloth.h"

G_BEGIN_DECLS

/* whether cloth goes through a body, because something else there keeps it off */
typedef gboolean (*LrgClothPassFunc) (guint    body,
                                      gpointer data);

/* For the next step alone: @func, nullable, is asked once for each body that is near. */
G_GNUC_INTERNAL
void _lrg_cloth_set_passes (LrgCloth         *self,
                            LrgClothPassFunc  func,
                            gpointer          data);

/* For the next step alone: a vertex stays on the side @plane looks to, n . x >= d, where that
 * is at the end of the step.  The ground there goes with @velocity and takes cloth along by
 * friction; that of lrg_cloth_set_vertex_plane () stands still. */
G_GNUC_INTERNAL
void _lrg_cloth_set_vertex_ground (LrgCloth     *self,
                                   guint         index,
                                   const gfloat *plane,
                                   const gfloat *velocity);

/* Puts a vertex that is not pinned elsewhere; its speed stays. */
G_GNUC_INTERNAL
void _lrg_cloth_shift_vertex (LrgCloth     *self,
                              guint         index,
                              const gfloat *by);

G_END_DECLS
