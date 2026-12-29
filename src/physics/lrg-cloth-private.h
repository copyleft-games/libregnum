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
 * friction; that of lrg_cloth_set_vertex_plane () stands still.  FALSE, and nothing is set,
 * when that one holds it from the other side: somebody lies on it, on a mattress.  It stays on
 * the mattress then, where nobody sees it. */
G_GNUC_INTERNAL
gboolean _lrg_cloth_set_vertex_ground (LrgCloth     *self,
                                       guint         index,
                                       const gfloat *plane,
                                       const gfloat *velocity);

/* A number for each vertex that stays, for whoever holds the cloth off and has to know on which
 * side of it a vertex was: all G_MAXUINT32 when @owner, only compared, is another one than
 * before. */
G_GNUC_INTERNAL
guint32 * _lrg_cloth_get_ground_marks (LrgCloth      *self,
                                       gconstpointer  owner);

/* All of it is there, at rest: 3 floats for each vertex.  What is pinned stays where it is
 * pinned.  FALSE: another number of vertices. */
G_GNUC_INTERNAL
gboolean _lrg_cloth_put (LrgCloth     *self,
                         const gfloat *positions,
                         guint         n_floats);

/* The plane somebody gave a vertex for the next step, to be changed; its normal is 0 when there
 * is none.  NULL: no vertex has one. */
G_GNUC_INTERNAL
gfloat * _lrg_cloth_peek_vertex_plane (LrgCloth *self,
                                       guint     index);

/* Puts a vertex that is not pinned elsewhere; its speed stays. */
G_GNUC_INTERNAL
void _lrg_cloth_shift_vertex (LrgCloth     *self,
                              guint         index,
                              const gfloat *by);

G_END_DECLS
