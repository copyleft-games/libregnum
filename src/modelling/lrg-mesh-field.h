/* lrg-mesh-field.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgMeshField - the signed distance to a triangle mesh.
 *
 * The distance is exact.  The sign comes from the generalised winding
 * number, which is still right for meshes with small holes, with parts
 * that pass through each other and with triangles that touch or repeat.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>

#include "../lrg-types.h"
#include "../lrg-version.h"
#include "../scene/lrg-mesh-data.h"
#include "../scene/lrg-mesh-surface.h"

G_BEGIN_DECLS

#define LRG_TYPE_MESH_FIELD (lrg_mesh_field_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgMeshField, lrg_mesh_field, LRG, MESH_FIELD, GObject)

/**
 * lrg_mesh_field_new:
 * @mesh: a mesh with triangles; it should enclose a volume
 * @error: (nullable): return location for a #GError
 *
 * Takes a snapshot of @mesh and prepares it for distance queries.  The
 * object never changes, so any number of threads may query it.
 *
 * Returns: (transfer full) (nullable): a new #LrgMeshField, or %NULL when
 *   the mesh is empty or broken
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgMeshField * lrg_mesh_field_new (const LrgMeshData  *mesh,
                                   GError            **error);

/**
 * lrg_mesh_field_distance:
 * @self: an #LrgMeshField
 * @point: (array fixed-size=3): a point
 *
 * Returns: the distance from @point to the mesh, negative inside
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gfloat lrg_mesh_field_distance (LrgMeshField *self,
                                const gfloat *point);

/**
 * lrg_mesh_field_winding:
 * @self: an #LrgMeshField
 * @point: (array fixed-size=3): a point
 *
 * How many times the mesh goes round @point: 0 outside, 1 inside, 2 where
 * two parts overlap, -1 inside an inside-out mesh, and fractions near a
 * hole.  A point counts as inside from one half, whatever the sign.
 *
 * Returns: the winding number
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gfloat lrg_mesh_field_winding (LrgMeshField *self,
                               const gfloat *point);

/**
 * lrg_mesh_field_get_surface:
 * @self: an #LrgMeshField
 *
 * Returns: (transfer none): the snapshot, for closest points and rays
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgMeshSurface * lrg_mesh_field_get_surface (LrgMeshField *self);

/**
 * lrg_mesh_field_func: (skip)
 * @p: (array fixed-size=3): a point
 * @user_data: an #LrgMeshField
 *
 * lrg_mesh_field_distance() as an #LrgSdf3Func, for lrg_sdf_mesher_build()
 * and the functions of lrg-sdf.h.
 *
 * Returns: the signed distance
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gfloat lrg_mesh_field_func (const gfloat p[3],
                            gpointer     user_data);

G_END_DECLS
