/* lrg-nav-rebaker.h - Rebakes a navigation mesh off the main thread
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Destructible worlds change their walkable space: a blown wall opens a
 * path, rubble closes one. An LrgNavRebaker keeps the bake input (static
 * walkable triangles and solids, plus keyed dynamic solids that come and
 * go), waits until changes have stopped for a moment, bakes a fresh
 * LrgNavPolyMesh on a worker thread from a snapshot of that input and
 * swaps it in on the main thread. Agents keep the old mesh until then.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "lrg-nav-poly-mesh.h"

G_BEGIN_DECLS

#define LRG_TYPE_NAV_REBAKER (lrg_nav_rebaker_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgNavRebaker, lrg_nav_rebaker, LRG, NAV_REBAKER, GObject)

/**
 * lrg_nav_rebaker_new:
 *
 * Creates a rebaker with an empty input, the default agent and a 0.5 s
 * #LrgNavRebaker:debounce.
 *
 * Returns: (transfer full): a new #LrgNavRebaker
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
LrgNavRebaker * lrg_nav_rebaker_new (void);

/**
 * lrg_nav_rebaker_set_agent:
 * @self: an #LrgNavRebaker
 * @settings: an #LrgNavPolyMesh whose agent and voxel properties
 *   (cell-size, agent-radius, max-slope, ...) every bake copies
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
void lrg_nav_rebaker_set_agent (LrgNavRebaker  *self,
                                LrgNavPolyMesh *settings);

/**
 * lrg_nav_rebaker_add_triangles:
 * @self: an #LrgNavRebaker
 * @vertices: (array length=n_floats): nine floats per triangle
 * @n_floats: a multiple of nine
 * @walkable: as lrg_nav_poly_mesh_add_triangles()
 *
 * Adds static input (the ground, the level). Marks the input changed.
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
void lrg_nav_rebaker_add_triangles (LrgNavRebaker *self,
                                    const gfloat  *vertices,
                                    guint          n_floats,
                                    gboolean       walkable);

/**
 * lrg_nav_rebaker_set_solid:
 * @self: an #LrgNavRebaker
 * @key: the caller's key for this solid (a destructible's chunk)
 * @vertices: (array length=n_floats): the solid's closed surface, nine
 *   floats per triangle, world space
 * @n_floats: a multiple of nine
 *
 * Adds a dynamic solid, or replaces the one with @key. Marks the input
 * changed.
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
void lrg_nav_rebaker_set_solid (LrgNavRebaker *self,
                                guint64        key,
                                const gfloat  *vertices,
                                guint          n_floats);

/**
 * lrg_nav_rebaker_remove_solid:
 * @self: an #LrgNavRebaker
 * @key: a solid's key
 *
 * Removes a dynamic solid (it broke off); marks the input changed.
 *
 * Returns: %TRUE when there was one
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_nav_rebaker_remove_solid (LrgNavRebaker *self,
                                       guint64        key);

/**
 * lrg_nav_rebaker_get_solid_count:
 * @self: an #LrgNavRebaker
 *
 * Returns: the number of dynamic solids
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
guint lrg_nav_rebaker_get_solid_count (LrgNavRebaker *self);

/**
 * lrg_nav_rebaker_update:
 * @self: an #LrgNavRebaker
 * @dt: seconds since the last update
 *
 * Call once a frame on the main thread. Once the input has not changed
 * for #LrgNavRebaker:debounce seconds and no bake is running, starts one
 * on a worker; when a bake has finished, swaps its mesh in and emits
 * #LrgNavRebaker::rebaked. A change during a bake starts another after
 * it. After a failed bake no bake starts until the input changes again.
 *
 * Returns: %TRUE when a new mesh was swapped in by this call
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_nav_rebaker_update (LrgNavRebaker *self,
                                 gdouble        dt);

/**
 * lrg_nav_rebaker_bake_now:
 * @self: an #LrgNavRebaker
 * @error: (nullable): return location for an error
 *
 * Bakes on the calling thread (waiting for a running worker bake first)
 * and swaps the result in. The result is exactly what a worker bake of
 * the same input gives.
 *
 * Returns: %TRUE on success
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_nav_rebaker_bake_now (LrgNavRebaker  *self,
                                   GError        **error);

/**
 * lrg_nav_rebaker_wait:
 * @self: an #LrgNavRebaker
 *
 * Blocks until a running worker bake finishes (its result is swapped
 * in by the next lrg_nav_rebaker_update()).
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
void lrg_nav_rebaker_wait (LrgNavRebaker *self);

/**
 * lrg_nav_rebaker_is_baking:
 * @self: an #LrgNavRebaker
 *
 * Returns: %TRUE while a worker bake is running or waiting to be swapped
 *   in
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_nav_rebaker_is_baking (LrgNavRebaker *self);

/**
 * lrg_nav_rebaker_is_pending:
 * @self: an #LrgNavRebaker
 *
 * Returns: %TRUE when the input changed since the mesh in use was baked
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_nav_rebaker_is_pending (LrgNavRebaker *self);

/**
 * lrg_nav_rebaker_get_nav_mesh:
 * @self: an #LrgNavRebaker
 *
 * Returns: (transfer none) (nullable): the mesh in use (%NULL before the
 *   first bake). Keep a reference across lrg_nav_rebaker_update() calls
 *   if you hold it: a swap drops the rebaker's
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
LrgNavPolyMesh * lrg_nav_rebaker_get_nav_mesh (LrgNavRebaker *self);

/**
 * lrg_nav_rebaker_get_bake_count:
 * @self: an #LrgNavRebaker
 *
 * Returns: the number of meshes swapped in so far
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
guint lrg_nav_rebaker_get_bake_count (LrgNavRebaker *self);

G_END_DECLS
