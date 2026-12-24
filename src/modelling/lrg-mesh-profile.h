/* lrg-mesh-profile.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Meshes from outlines: LrgMeshProfile is a flat outline, LrgMeshPath a
 * line through space, and four functions turn them into meshes: lathe,
 * extrude, sweep and loft.
 *
 * All results face outward and have normals and uvs.  Parts are submeshes
 * ("side", "start", "end") in material slot 0; give them other slots with
 * lrg_mesh_data_set_submesh().
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>

#include "../lrg-types.h"
#include "../lrg-version.h"
#include "../scene/lrg-mesh-data.h"

G_BEGIN_DECLS

/* ==========================================================================
 * LrgMeshProfile
 * ========================================================================== */

#define LRG_TYPE_MESH_PROFILE (lrg_mesh_profile_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgMeshProfile, lrg_mesh_profile, LRG, MESH_PROFILE, GObject)

/**
 * lrg_mesh_profile_new:
 * @closed: %TRUE for an outline around an area, %FALSE for a line
 *
 * Creates an empty profile.
 *
 * Returns: (transfer full): a new #LrgMeshProfile
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgMeshProfile * lrg_mesh_profile_new (gboolean closed);

/**
 * lrg_mesh_profile_new_rectangle:
 * @width: size along X
 * @height: size along Y
 * @radius: corner radius, 0 for sharp corners
 * @segments: pieces of each round corner, at least 1
 *
 * Creates a rectangle around the origin.
 *
 * Returns: (transfer full): a new #LrgMeshProfile
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgMeshProfile * lrg_mesh_profile_new_rectangle (gfloat width,
                                                 gfloat height,
                                                 gfloat radius,
                                                 guint  segments);

/**
 * lrg_mesh_profile_new_circle:
 * @radius: the radius
 * @segments: number of points, 3 .. 65536
 *
 * Creates a circle around the origin that is shaded round.
 *
 * Returns: (transfer full): a new #LrgMeshProfile
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgMeshProfile * lrg_mesh_profile_new_circle (gfloat radius,
                                              guint  segments);

/**
 * lrg_mesh_profile_new_polygon:
 * @radius: distance of the corners from the origin
 * @inner_radius: distance of a second set of corners between them, for a
 *   star, or 0 for a regular polygon
 * @sides: number of outer corners, 3 .. 32768
 *
 * Creates a regular polygon or a star with sharp corners, one of them up.
 *
 * Returns: (transfer full): a new #LrgMeshProfile
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgMeshProfile * lrg_mesh_profile_new_polygon (gfloat radius,
                                               gfloat inner_radius,
                                               guint  sides);

/**
 * lrg_mesh_profile_add_point:
 * @self: an #LrgMeshProfile
 * @x: X (the radius, for a lathe)
 * @y: Y
 * @smooth: %TRUE to curve through the point, %FALSE for a corner
 *
 * Adds a point.  A line next to a smooth point is drawn as a curve of
 * lrg_mesh_profile_set_segments() pieces and shaded round at the point.
 * Between two corners it stays straight.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_mesh_profile_add_point (LrgMeshProfile *self,
                                 gfloat          x,
                                 gfloat          y,
                                 gboolean        smooth);

/**
 * lrg_mesh_profile_get_n_points:
 * @self: an #LrgMeshProfile
 *
 * Returns: the number of points
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
guint lrg_mesh_profile_get_n_points (LrgMeshProfile *self);

/**
 * lrg_mesh_profile_get_point:
 * @self: an #LrgMeshProfile
 * @index: a point index
 * @x: (out) (optional): X
 * @y: (out) (optional): Y
 * @smooth: (out) (optional): whether the outline curves through it
 *
 * Returns: %FALSE when there is no such point
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_mesh_profile_get_point (LrgMeshProfile *self,
                                     guint           index,
                                     gfloat         *x,
                                     gfloat         *y,
                                     gboolean       *smooth);

/**
 * lrg_mesh_profile_set_segments:
 * @self: an #LrgMeshProfile
 * @segments: pieces per curved line, 1 .. 256
 *
 * Sets how finely curves are drawn.  The default is 8; with 1 smooth
 * points only affect the shading.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_mesh_profile_set_segments (LrgMeshProfile *self,
                                    guint           segments);

/**
 * lrg_mesh_profile_get_segments:
 * @self: an #LrgMeshProfile
 *
 * Returns: pieces per curved line
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
guint lrg_mesh_profile_get_segments (LrgMeshProfile *self);

/**
 * lrg_mesh_profile_get_closed:
 * @self: an #LrgMeshProfile
 *
 * Returns: %TRUE when the profile goes round an area
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_mesh_profile_get_closed (LrgMeshProfile *self);

/**
 * lrg_mesh_profile_add_hole:
 * @self: a closed profile
 * @hole: (transfer none): a closed profile inside it
 *
 * Cuts a hole.  Extrusions and sweeps get inner walls; lathes and lofts do
 * not support holes.  Holes must not touch the outline or each other.
 *
 * Returns: %FALSE when one of the two is not closed, or @hole has holes
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_mesh_profile_add_hole (LrgMeshProfile *self,
                                    LrgMeshProfile *hole);

/* ==========================================================================
 * LrgMeshPath
 * ========================================================================== */

#define LRG_TYPE_MESH_PATH (lrg_mesh_path_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgMeshPath, lrg_mesh_path, LRG, MESH_PATH, GObject)

/**
 * lrg_mesh_path_new:
 * @closed: %TRUE to join the last point to the first
 *
 * Creates an empty path.
 *
 * Returns: (transfer full): a new #LrgMeshPath
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgMeshPath * lrg_mesh_path_new (gboolean closed);

/**
 * lrg_mesh_path_add_point:
 * @self: an #LrgMeshPath
 * @x: X
 * @y: Y
 * @z: Z
 * @smooth: %TRUE to curve through the point, %FALSE for a corner
 *
 * Adds a point with scale 1 and no roll.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_mesh_path_add_point (LrgMeshPath *self,
                              gfloat       x,
                              gfloat       y,
                              gfloat       z,
                              gboolean     smooth);

/**
 * lrg_mesh_path_add_point_full:
 * @self: an #LrgMeshPath
 * @x: X
 * @y: Y
 * @z: Z
 * @smooth: %TRUE to curve through the point, %FALSE for a corner
 * @scale: size of the profile here, 0 or more (0 makes a tip)
 * @roll: angle of the profile about the path in radians
 *
 * Adds a point.  Scale and roll change evenly to those of the next point.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_mesh_path_add_point_full (LrgMeshPath *self,
                                   gfloat       x,
                                   gfloat       y,
                                   gfloat       z,
                                   gboolean     smooth,
                                   gfloat       scale,
                                   gfloat       roll);

/**
 * lrg_mesh_path_get_n_points:
 * @self: an #LrgMeshPath
 *
 * Returns: the number of points
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
guint lrg_mesh_path_get_n_points (LrgMeshPath *self);

/**
 * lrg_mesh_path_set_segments:
 * @self: an #LrgMeshPath
 * @segments: pieces per curved line, 1 .. 256
 *
 * Sets how finely curves, and lines along which the scale or roll changes,
 * are drawn.  The default is 8.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_mesh_path_set_segments (LrgMeshPath *self,
                                 guint        segments);

/**
 * lrg_mesh_path_get_segments:
 * @self: an #LrgMeshPath
 *
 * Returns: pieces per curved line
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
guint lrg_mesh_path_get_segments (LrgMeshPath *self);

/**
 * lrg_mesh_path_get_closed:
 * @self: an #LrgMeshPath
 *
 * Returns: %TRUE when the path is a loop
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_mesh_path_get_closed (LrgMeshPath *self);

/* ==========================================================================
 * Meshes
 * ========================================================================== */

/**
 * lrg_mesh_data_new_lathe:
 * @profile: the outline: X is the distance from the axis, Y the height
 * @segments: steps around the axis; raised to one for each third of a turn
 * @start: angle of the first step in radians; 0 is +X, a quarter turn +Z
 * @sweep: how far to turn, up to 2 pi for a full turn
 * @capped: %TRUE to join the ends of an open profile to the axis and close
 *   the two sides of a part turn, which makes a solid
 * @error: (nullable): return location for a #GError
 *
 * Turns a profile around the Y axis.  A smooth end point on the axis makes
 * a round top.  u goes round, v from top to bottom.
 *
 * The outside is right of an open profile that goes up; one drawn from top
 * to bottom gives the same mesh.
 *
 * Returns: (transfer full) (nullable): a new mesh, or %NULL when the
 *   profile has too few points, holes, or points left of the axis
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgMeshData * lrg_mesh_data_new_lathe (LrgMeshProfile  *profile,
                                       guint            segments,
                                       gfloat           start,
                                       gfloat           sweep,
                                       gboolean         capped,
                                       GError         **error);

/**
 * lrg_mesh_data_new_extrude:
 * @profile: the outline, in the XY plane
 * @depth: size along Z, more than 0; the mesh is centred on 0
 * @bevel: size of the bevel at both ends, 0 for none
 * @bevel_segments: 1 for a flat bevel, more for a round one
 * @error: (nullable): return location for a #GError
 *
 * Gives a profile depth.  The bevel is cut from the outline, so the outer
 * size stays.  It is made smaller when it does not fit the depth or the
 * narrowest part of the outline.  An open profile makes a sheet without
 * bevel.  The submeshes are "side" (with the bevels), "start" (at -Z) and
 * "end" (at +Z).
 *
 * Returns: (transfer full) (nullable): a new mesh, or %NULL when the
 *   profile has too few points or crosses itself
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgMeshData * lrg_mesh_data_new_extrude (LrgMeshProfile  *profile,
                                         gfloat           depth,
                                         gfloat           bevel,
                                         guint            bevel_segments,
                                         GError         **error);

/**
 * lrg_mesh_data_new_sweep:
 * @profile: the outline
 * @path: the line it is moved along
 * @capped: %TRUE to close the ends (closed profile, open path)
 * @error: (nullable): return location for a #GError
 *
 * Moves a profile along a path: ropes, rails, horns, frames.  The profile's
 * Y starts pointing up (or along -Z on a path that starts vertically) and
 * then turns no more than the path does.  Corners are mitred.  A curve
 * tighter than the profile makes it overlap itself.
 *
 * Returns: (transfer full) (nullable): a new mesh, or %NULL when there are
 *   too few points
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgMeshData * lrg_mesh_data_new_sweep (LrgMeshProfile  *profile,
                                       LrgMeshPath     *path,
                                       gboolean         capped,
                                       GError         **error);

/**
 * lrg_mesh_data_new_loft:
 * @profiles: (array length=n_profiles): the sections in order, all closed or
 *   all open, without holes
 * @n_profiles: number of sections, at least 2
 * @matrices: (array length=n_floats): 16 floats for each section, column-major,
 *   that place its XY plane in space
 * @n_floats: length of @matrices, 16 * @n_profiles
 * @segments: 1 for straight lines between sections, more for a curve of
 *   that many pieces through them
 * @capped: %TRUE to close the first and last section
 * @error: (nullable): return location for a #GError
 *
 * Joins sections of different shape: hulls, wings, bottles.  Points at the
 * same fraction of the outline are joined, counted from the first point, so
 * start all profiles on the same side.
 *
 * Returns: (transfer full) (nullable): a new mesh, or %NULL when the
 *   sections do not fit together
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgMeshData * lrg_mesh_data_new_loft (LrgMeshProfile *const  *profiles,
                                      guint                   n_profiles,
                                      const gfloat           *matrices,
                                      gsize                   n_floats,
                                      guint                   segments,
                                      gboolean                capped,
                                      GError                **error);

G_END_DECLS
