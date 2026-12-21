/* lrg-voxel-raycast.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Voxel ray casts: an exact grid traversal (Amanatides & Woo) over any
 * #LrgVoxelSource that reports the cell hit, the face entered, the
 * distance and the empty cell before the hit (where a placed block goes).
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../lrg-types.h"
#include "lrg-voxel-types.h"
#include "lrg-voxel-source.h"
#include "lrg-voxel-block-registry.h"
#include "lrg-voxel-world.h"

G_BEGIN_DECLS

/**
 * LrgVoxelRayFilter:
 * @LRG_VOXEL_RAY_ANY: any non-air voxel stops the ray
 * @LRG_VOXEL_RAY_VISIBLE: voxels whose block is not invisible stop it
 *   (needs a registry; without one it behaves like %LRG_VOXEL_RAY_ANY)
 * @LRG_VOXEL_RAY_COLLIDABLE: only collidable blocks stop it (needs a
 *   registry; without one it behaves like %LRG_VOXEL_RAY_ANY)
 *
 * Which voxels a ray cast hits.
 *
 * Since: 0.15
 */
typedef enum
{
	LRG_VOXEL_RAY_ANY,
	LRG_VOXEL_RAY_VISIBLE,
	LRG_VOXEL_RAY_COLLIDABLE
} LrgVoxelRayFilter;

LRG_AVAILABLE_IN_ALL
GType lrg_voxel_ray_filter_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_VOXEL_RAY_FILTER (lrg_voxel_ray_filter_get_type ())

/**
 * LrgVoxelRayHit:
 * @x: X of the voxel hit
 * @y: Y of the voxel hit
 * @z: Z of the voxel hit
 * @prev_x: X of the cell the ray was in before (equal to @x when the ray
 *   started inside the hit voxel)
 * @prev_y: Y of the previous cell
 * @prev_z: Z of the previous cell
 * @face: the face the ray entered through (%LRG_VOXEL_FACE_NONE when it
 *   started inside)
 * @distance: distance along the (normalised) ray to the entry point, in
 *   the caller's units
 * @point: the entry point
 * @id: the voxel id hit
 *
 * The result of a voxel ray cast. A plain value type.
 *
 * Since: 0.15
 */
typedef struct
{
	gint          x;
	gint          y;
	gint          z;
	gint          prev_x;
	gint          prev_y;
	gint          prev_z;
	LrgVoxelFace  face;
	gdouble       distance;
	gdouble       point[3];
	guint16       id;
} LrgVoxelRayHit;

#define LRG_TYPE_VOXEL_RAY_HIT (lrg_voxel_ray_hit_get_type ())

LRG_AVAILABLE_IN_ALL
GType lrg_voxel_ray_hit_get_type (void) G_GNUC_CONST;

/**
 * lrg_voxel_ray_hit_copy:
 * @hit: an #LrgVoxelRayHit
 *
 * Returns: (transfer full): a copy
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
LrgVoxelRayHit *
lrg_voxel_ray_hit_copy (const LrgVoxelRayHit *hit);

/**
 * lrg_voxel_ray_hit_free:
 * @hit: an #LrgVoxelRayHit
 *
 * Frees a copy.
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_ray_hit_free (LrgVoxelRayHit *hit);

G_DEFINE_AUTOPTR_CLEANUP_FUNC (LrgVoxelRayHit, lrg_voxel_ray_hit_free)

/**
 * lrg_voxel_raycast:
 * @source: an #LrgVoxelSource
 * @registry: (nullable): the block registry @filter consults
 * @filter: which voxels stop the ray
 * @ox: origin X in voxel space
 * @oy: origin Y
 * @oz: origin Z
 * @dx: direction X (normalised internally; must not be all zero)
 * @dy: direction Y
 * @dz: direction Z
 * @max_distance: the longest distance to search (voxel units)
 * @out_hit: (out caller-allocates): the hit
 *
 * Walks the cells the ray passes through in order, so the first voxel
 * reported is the nearest. Cells are unit cubes: voxel (x, y, z) covers
 * [x, x+1) * [y, y+1) * [z, z+1). A ray starting inside a solid voxel
 * hits it at distance 0 with %LRG_VOXEL_FACE_NONE.
 *
 * With a @registry, a box block (0.31, %LRG_VOXEL_SHAPE_BOXES; its
 * facing read from @source when it is an #LrgVoxelWorld) stops the ray
 * only where its boxes are: its render boxes, or its collision boxes
 * under %LRG_VOXEL_RAY_COLLIDABLE. The hit's face, distance and point
 * are those of the box face entered, and its previous cell is the cell
 * that face looks into (the hit cell itself when the ray starts inside
 * a box). A ray through the gaps between the boxes walks on.
 *
 * Returns: %TRUE when a voxel was hit within @max_distance
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_voxel_raycast (LrgVoxelSource        *source,
                   LrgVoxelBlockRegistry *registry,
                   LrgVoxelRayFilter      filter,
                   gdouble                ox,
                   gdouble                oy,
                   gdouble                oz,
                   gdouble                dx,
                   gdouble                dy,
                   gdouble                dz,
                   gdouble                max_distance,
                   LrgVoxelRayHit        *out_hit);

/**
 * lrg_voxel_world_raycast:
 * @world: an #LrgVoxelWorld
 * @filter: which voxels stop the ray (the world's registry decides)
 * @ox: origin X in world space
 * @oy: origin Y
 * @oz: origin Z
 * @dx: direction X
 * @dy: direction Y
 * @dz: direction Z
 * @max_distance: the longest distance in world units
 * @out_hit: (out caller-allocates): the hit (distance and point in world
 *   units)
 *
 * lrg_voxel_raycast() in world space: the ray is scaled by the world's
 * voxel size.
 *
 * Returns: %TRUE when a voxel was hit
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_voxel_world_raycast (LrgVoxelWorld     *world,
                         LrgVoxelRayFilter  filter,
                         gdouble            ox,
                         gdouble            oy,
                         gdouble            oz,
                         gdouble            dx,
                         gdouble            dy,
                         gdouble            dz,
                         gdouble            max_distance,
                         LrgVoxelRayHit    *out_hit);

G_END_DECLS
