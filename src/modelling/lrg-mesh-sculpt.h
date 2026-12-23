/* lrg-mesh-sculpt.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgMeshSculpt - brushes that shape a mesh: draw, inflate, smooth,
 * flatten, crease and grab, with falloff, mirror symmetry, a protecting
 * mask and undo.
 *
 * Brushes move the vertices there are and never add any: subdivide or
 * remesh first for finer work.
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

/**
 * LRG_MESH_SCULPT_MASK_LAYER:
 *
 * The layer that protects vertices from brushes: 0 (or no layer) is free, 1
 * does not move.
 */
#define LRG_MESH_SCULPT_MASK_LAYER "sculpt-mask"

/**
 * LrgSculptBrush:
 * @LRG_SCULPT_BRUSH_DRAW: moves the surface out along its average normal
 * @LRG_SCULPT_BRUSH_INFLATE: moves every vertex out along its own normal
 * @LRG_SCULPT_BRUSH_SMOOTH: evens out bumps
 * @LRG_SCULPT_BRUSH_FLATTEN: moves the surface to its average plane
 * @LRG_SCULPT_BRUSH_CREASE: presses a groove and pulls its sides together
 * @LRG_SCULPT_BRUSH_GRAB: moves the surface by the given direction
 * @LRG_SCULPT_BRUSH_MASK: paints %LRG_MESH_SCULPT_MASK_LAYER
 *
 * What a brush does.  A negative strength reverses draw, inflate, crease
 * (which makes a ridge) and mask (which erases).
 */
typedef enum
{
	LRG_SCULPT_BRUSH_DRAW,
	LRG_SCULPT_BRUSH_INFLATE,
	LRG_SCULPT_BRUSH_SMOOTH,
	LRG_SCULPT_BRUSH_FLATTEN,
	LRG_SCULPT_BRUSH_CREASE,
	LRG_SCULPT_BRUSH_GRAB,
	LRG_SCULPT_BRUSH_MASK
} LrgSculptBrush;

LRG_AVAILABLE_IN_ALL
GType lrg_sculpt_brush_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_SCULPT_BRUSH (lrg_sculpt_brush_get_type ())

/**
 * LrgSculptFalloff:
 * @LRG_SCULPT_FALLOFF_SMOOTH: a bell
 * @LRG_SCULPT_FALLOFF_SPHERE: a dome with a steep edge
 * @LRG_SCULPT_FALLOFF_LINEAR: a cone
 * @LRG_SCULPT_FALLOFF_SHARP: a spike
 * @LRG_SCULPT_FALLOFF_CONSTANT: the same everywhere
 *
 * How the effect fades from the centre of a brush to its edge.
 */
typedef enum
{
	LRG_SCULPT_FALLOFF_SMOOTH,
	LRG_SCULPT_FALLOFF_SPHERE,
	LRG_SCULPT_FALLOFF_LINEAR,
	LRG_SCULPT_FALLOFF_SHARP,
	LRG_SCULPT_FALLOFF_CONSTANT
} LrgSculptFalloff;

LRG_AVAILABLE_IN_ALL
GType lrg_sculpt_falloff_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_SCULPT_FALLOFF (lrg_sculpt_falloff_get_type ())

/**
 * LrgSculptSymmetry:
 * @LRG_SCULPT_SYMMETRY_NONE: no symmetry
 * @LRG_SCULPT_SYMMETRY_X: also work at -X
 * @LRG_SCULPT_SYMMETRY_Y: also work at -Y
 * @LRG_SCULPT_SYMMETRY_Z: also work at -Z
 *
 * Planes through the origin a brush is mirrored in.
 */
typedef enum
{
	LRG_SCULPT_SYMMETRY_NONE = 0,
	LRG_SCULPT_SYMMETRY_X = 1 << 0,
	LRG_SCULPT_SYMMETRY_Y = 1 << 1,
	LRG_SCULPT_SYMMETRY_Z = 1 << 2
} LrgSculptSymmetry;

LRG_AVAILABLE_IN_ALL
GType lrg_sculpt_symmetry_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_SCULPT_SYMMETRY (lrg_sculpt_symmetry_get_type ())

#define LRG_TYPE_MESH_SCULPT (lrg_mesh_sculpt_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgMeshSculpt, lrg_mesh_sculpt, LRG, MESH_SCULPT, GObject)

/**
 * lrg_mesh_sculpt_new:
 * @mesh: the mesh to start from; it is copied
 * @error: (nullable): return location for a #GError
 *
 * Starts sculpting.  A mesh without normals gets smooth ones.
 *
 * Returns: (transfer full) (nullable): a new #LrgMeshSculpt, or %NULL when
 *   the mesh is empty or broken
 */
LRG_AVAILABLE_IN_ALL
LrgMeshSculpt * lrg_mesh_sculpt_new (const LrgMeshData  *mesh,
                                     GError            **error);

/**
 * lrg_mesh_sculpt_get_mesh:
 * @self: an #LrgMeshSculpt
 *
 * Gets the mesh in its present shape, with normals.  It changes with every
 * brush: copy it to keep it.
 *
 * Returns: (transfer none): the mesh
 */
LRG_AVAILABLE_IN_ALL
const LrgMeshData * lrg_mesh_sculpt_get_mesh (LrgMeshSculpt *self);

/**
 * lrg_mesh_sculpt_set_brush:
 * @self: an #LrgMeshSculpt
 * @brush: what the brush does
 *
 * Chooses the brush.  The default is %LRG_SCULPT_BRUSH_DRAW.
 */
LRG_AVAILABLE_IN_ALL
void lrg_mesh_sculpt_set_brush (LrgMeshSculpt  *self,
                                LrgSculptBrush  brush);

/**
 * lrg_mesh_sculpt_get_brush:
 * @self: an #LrgMeshSculpt
 *
 * Returns: the brush
 */
LRG_AVAILABLE_IN_ALL
LrgSculptBrush lrg_mesh_sculpt_get_brush (LrgMeshSculpt *self);

/**
 * lrg_mesh_sculpt_set_radius:
 * @self: an #LrgMeshSculpt
 * @radius: the radius in units of the mesh, more than 0
 *
 * Sets the size of the brush.  The default is a tenth of the longest side
 * of the mesh.
 */
LRG_AVAILABLE_IN_ALL
void lrg_mesh_sculpt_set_radius (LrgMeshSculpt *self,
                                 gfloat         radius);

/**
 * lrg_mesh_sculpt_get_radius:
 * @self: an #LrgMeshSculpt
 *
 * Returns: the radius
 */
LRG_AVAILABLE_IN_ALL
gfloat lrg_mesh_sculpt_get_radius (LrgMeshSculpt *self);

/**
 * lrg_mesh_sculpt_set_strength:
 * @self: an #LrgMeshSculpt
 * @strength: -1 .. 1
 *
 * Sets how much one dab does.  At 1, draw, inflate and crease move the
 * centre by a tenth of the radius; grab follows the hand; smooth and
 * flatten go all the way.  The default is 0.5.
 */
LRG_AVAILABLE_IN_ALL
void lrg_mesh_sculpt_set_strength (LrgMeshSculpt *self,
                                   gfloat         strength);

/**
 * lrg_mesh_sculpt_get_strength:
 * @self: an #LrgMeshSculpt
 *
 * Returns: the strength
 */
LRG_AVAILABLE_IN_ALL
gfloat lrg_mesh_sculpt_get_strength (LrgMeshSculpt *self);

/**
 * lrg_mesh_sculpt_set_falloff:
 * @self: an #LrgMeshSculpt
 * @falloff: how the effect fades to the edge
 *
 * Sets the falloff.
 */
LRG_AVAILABLE_IN_ALL
void lrg_mesh_sculpt_set_falloff (LrgMeshSculpt    *self,
                                  LrgSculptFalloff  falloff);

/**
 * lrg_mesh_sculpt_get_falloff:
 * @self: an #LrgMeshSculpt
 *
 * Returns: the falloff
 */
LRG_AVAILABLE_IN_ALL
LrgSculptFalloff lrg_mesh_sculpt_get_falloff (LrgMeshSculpt *self);

/**
 * lrg_mesh_sculpt_set_symmetry:
 * @self: an #LrgMeshSculpt
 * @symmetry: the planes to mirror in
 *
 * Makes every brush work on several sides at once.  A symmetric mesh stays
 * symmetric.
 */
LRG_AVAILABLE_IN_ALL
void lrg_mesh_sculpt_set_symmetry (LrgMeshSculpt     *self,
                                   LrgSculptSymmetry  symmetry);

/**
 * lrg_mesh_sculpt_get_symmetry:
 * @self: an #LrgMeshSculpt
 *
 * Returns: the planes the brush is mirrored in
 */
LRG_AVAILABLE_IN_ALL
LrgSculptSymmetry lrg_mesh_sculpt_get_symmetry (LrgMeshSculpt *self);

/**
 * lrg_mesh_sculpt_set_front_only:
 * @self: an #LrgMeshSculpt
 * @front_only: %TRUE to leave surfaces that face the other way alone
 *
 * Keeps a brush larger than a thin part (an ear, a wing) from moving its
 * far side.  The default is %FALSE.
 */
LRG_AVAILABLE_IN_ALL
void lrg_mesh_sculpt_set_front_only (LrgMeshSculpt *self,
                                     gboolean       front_only);

/**
 * lrg_mesh_sculpt_get_front_only:
 * @self: an #LrgMeshSculpt
 *
 * Returns: %TRUE when the far side is left alone
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_mesh_sculpt_get_front_only (LrgMeshSculpt *self);

/**
 * lrg_mesh_sculpt_begin_stroke:
 * @self: an #LrgMeshSculpt
 *
 * Starts a stroke: everything up to lrg_mesh_sculpt_end_stroke() is undone
 * in one step.
 */
LRG_AVAILABLE_IN_ALL
void lrg_mesh_sculpt_begin_stroke (LrgMeshSculpt *self);

/**
 * lrg_mesh_sculpt_end_stroke:
 * @self: an #LrgMeshSculpt
 *
 * Ends a stroke.
 */
LRG_AVAILABLE_IN_ALL
void lrg_mesh_sculpt_end_stroke (LrgMeshSculpt *self);

/**
 * lrg_mesh_sculpt_apply:
 * @self: an #LrgMeshSculpt
 * @center: (array fixed-size=3): the middle of the brush
 * @direction: (array fixed-size=3) (nullable): for %LRG_SCULPT_BRUSH_GRAB, how
 *   far to move; not used by the other brushes
 *
 * Applies the brush once.  Outside a stroke this is a stroke of its own.
 * To drag with the grab brush, move @center along with the hand.
 *
 * Every vertex is looked at, which takes a few milliseconds for 100000.
 *
 * Returns: the number of vertices that changed
 */
LRG_AVAILABLE_IN_ALL
guint lrg_mesh_sculpt_apply (LrgMeshSculpt *self,
                             const gfloat  *center,
                             const gfloat  *direction);

/**
 * lrg_mesh_sculpt_stroke:
 * @self: an #LrgMeshSculpt
 * @points: (array length=n_floats): a line of points, 3 floats each
 * @n_floats: length of @points
 *
 * Draws the brush along a line, a dab every quarter of the radius, as one
 * stroke.  The grab brush takes hold at the first point and follows the
 * line.  On a line of more than 65536 dabs they are farther apart.
 *
 * Returns: the number of dabs
 */
LRG_AVAILABLE_IN_ALL
guint lrg_mesh_sculpt_stroke (LrgMeshSculpt *self,
                              const gfloat  *points,
                              gsize          n_floats);

/**
 * lrg_mesh_sculpt_ray_cast:
 * @self: an #LrgMeshSculpt
 * @origin: (array fixed-size=3): where the ray starts
 * @direction: (array fixed-size=3): its direction
 * @out_point: (out caller-allocates): the first point hit from the front
 *
 * Finds the point under a cursor, on the present shape.
 *
 * Returns: %FALSE when the ray misses
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_mesh_sculpt_ray_cast (LrgMeshSculpt *self,
                                   const gfloat  *origin,
                                   const gfloat  *direction,
                                   LrgMeshPoint  *out_point);

/**
 * lrg_mesh_sculpt_clear_mask:
 * @self: an #LrgMeshSculpt
 *
 * Makes every vertex free again.  This is a stroke of its own.
 */
LRG_AVAILABLE_IN_ALL
void lrg_mesh_sculpt_clear_mask (LrgMeshSculpt *self);

/**
 * lrg_mesh_sculpt_undo:
 * @self: an #LrgMeshSculpt
 *
 * Takes the last stroke back.  The last 128 strokes are kept, fewer when
 * together they changed more than 8 million points.
 *
 * Returns: %FALSE when there is none
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_mesh_sculpt_undo (LrgMeshSculpt *self);

/**
 * lrg_mesh_sculpt_redo:
 * @self: an #LrgMeshSculpt
 *
 * Does the last stroke taken back again.
 *
 * Returns: %FALSE when there is none
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_mesh_sculpt_redo (LrgMeshSculpt *self);

G_END_DECLS
