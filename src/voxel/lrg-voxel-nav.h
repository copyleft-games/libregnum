/* lrg-voxel-nav.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Navigation on voxel worlds. LrgVoxelPathfinder searches the grid
 * itself (A* over the cells an agent can stand in, with step-up, drop
 * and headroom rules), so paths follow edits at once. For large,
 * mostly static areas, lrg_voxel_world_add_to_nav_poly_mesh() feeds the
 * chunks' collision surfaces to an LrgNavPolyMesh bake.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../lrg-types.h"
#include "../pathfinding/lrg-nav-poly-mesh.h"
#include "lrg-voxel-world.h"

G_BEGIN_DECLS

/**
 * lrg_voxel_world_add_to_nav_poly_mesh:
 * @world: an #LrgVoxelWorld
 * @mesh: the navigation mesh being prepared
 * @cx0: first chunk X
 * @cy0: first chunk Y
 * @cz0: first chunk Z
 * @cx1: last chunk X (inclusive)
 * @cy1: last chunk Y (inclusive)
 * @cz1: last chunk Z (inclusive)
 *
 * Adds the collision surface (lrg_voxel_world_build_collision_triangles())
 * of every loaded chunk in the box to @mesh as walkable input, in world
 * units; the bake keeps the upward faces an agent fits on. Bake after
 * adding, and add again after edits.
 *
 * Returns: the number of triangles added
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
guint
lrg_voxel_world_add_to_nav_poly_mesh (LrgVoxelWorld  *world,
                                      LrgNavPolyMesh *mesh,
                                      gint            cx0,
                                      gint            cy0,
                                      gint            cz0,
                                      gint            cx1,
                                      gint            cy1,
                                      gint            cz1);

#define LRG_TYPE_VOXEL_PATHFINDER (lrg_voxel_pathfinder_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgVoxelPathfinder, lrg_voxel_pathfinder, LRG, VOXEL_PATHFINDER, GObject)

/**
 * lrg_voxel_pathfinder_new:
 * @world: the world (referenced)
 *
 * Creates a pathfinder for an agent two cells tall that steps up one
 * cell, drops up to three, and searches at most 100 000 cells.
 *
 * Returns: (transfer full): a new #LrgVoxelPathfinder
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
LrgVoxelPathfinder *
lrg_voxel_pathfinder_new (LrgVoxelWorld *world);

/**
 * lrg_voxel_pathfinder_set_agent:
 * @self: an #LrgVoxelPathfinder
 * @height: cells of headroom the agent needs (1..64)
 * @step: the most cells it climbs in one move (0..64)
 * @drop: the most cells it falls in one move (0..256)
 *
 * Describes the agent in cells.
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_pathfinder_set_agent (LrgVoxelPathfinder *self,
                                guint               height,
                                guint               step,
                                guint               drop);

/**
 * lrg_voxel_pathfinder_set_max_nodes:
 * @self: an #LrgVoxelPathfinder
 * @max_nodes: the most cells one search expands (at least 16)
 *
 * Bounds the work of a search; a goal it cannot reach within the bound
 * fails like an unreachable one.
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_pathfinder_set_max_nodes (LrgVoxelPathfinder *self,
                                    guint               max_nodes);

/**
 * lrg_voxel_pathfinder_is_standable:
 * @self: an #LrgVoxelPathfinder
 * @x: cell X
 * @y: cell Y (the agent's feet)
 * @z: cell Z
 *
 * Returns: whether the cell below is collidable and the agent's height
 *   above it is free of collidable blocks
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_voxel_pathfinder_is_standable (LrgVoxelPathfinder *self,
                                   gint                x,
                                   gint                y,
                                   gint                z);

/**
 * lrg_voxel_pathfinder_find_path:
 * @self: an #LrgVoxelPathfinder
 * @start: (array fixed-size=3): the start cell (feet); when it is not
 *   standable the first standable cell up to the drop below is used
 * @goal: (array fixed-size=3): the goal cell, the same way
 * @error: return location for a #GError
 *
 * A* over standable cells. A move goes to one of the eight neighbouring
 * columns, to the highest standable cell from @step above to the drop
 * below that the agent can reach without passing through a block (its
 * headroom over both columns); a diagonal also needs both side columns
 * open at the higher of the two levels. Costs: 1 straight, sqrt 2
 * diagonal, plus 0.5 per cell climbed and 0.25 per cell dropped; the
 * heuristic is the octile distance, so paths are the cheapest ones. Ties
 * break by cell, so a world gives the same path every time.
 *
 * Returns: (transfer full) (element-type gint) (nullable): three #gint
 *   per cell from start to goal, or %NULL with
 *   %LRG_VOXEL_ERROR_INVALID_ARGUMENT when there is no standable start
 *   or goal, or %LRG_VOXEL_ERROR_FAILED when no path was found
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
GArray *
lrg_voxel_pathfinder_find_path (LrgVoxelPathfinder  *self,
                                const gint          *start,
                                const gint          *goal,
                                GError             **error);

/**
 * lrg_voxel_pathfinder_get_last_expanded:
 * @self: an #LrgVoxelPathfinder
 *
 * Returns: the cells the last search expanded
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
guint
lrg_voxel_pathfinder_get_last_expanded (LrgVoxelPathfinder *self);

G_END_DECLS
