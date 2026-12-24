/* lrg-mesh-sculpt.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgMeshSculpt - brushes that shape a mesh, with falloff, symmetry, a
 * protecting mask, face sets, colour, undo and strokes that can be done
 * again elsewhere.
 *
 * A brush only looks at what it touches, so large meshes are fine in a
 * running game.  By default brushes move the vertices there are;
 * #LrgSculptSettings:detail makes them add and remove some as needed.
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
 *
 * Since: 0.34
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
 * @LRG_SCULPT_BRUSH_CLAY: fills up to a plane just above the surface, as if
 *   clay was put on; 0.34
 * @LRG_SCULPT_BRUSH_CLAY_STRIPS: the same with a square tip; 0.34
 * @LRG_SCULPT_BRUSH_LAYER: raises to one height, however often the stroke
 *   passes; 0.34
 * @LRG_SCULPT_BRUSH_BLOB: swells into a ball; 0.34
 * @LRG_SCULPT_BRUSH_PINCH: pulls the surface together; 0.34
 * @LRG_SCULPT_BRUSH_ELASTIC_GRAB: moves the surface like rubber, up to three
 *   radii away; 0.34
 * @LRG_SCULPT_BRUSH_SNAKE_HOOK: pulls out horns and tentacles; 0.34
 * @LRG_SCULPT_BRUSH_THUMB: smears along the surface; 0.34
 * @LRG_SCULPT_BRUSH_TWIST: turns the surface around its normal; 0.34
 * @LRG_SCULPT_BRUSH_SCRAPE: takes off what is above the average plane; 0.34
 * @LRG_SCULPT_BRUSH_FILL: fills what is below the average plane; 0.34
 * @LRG_SCULPT_BRUSH_SURFACE_SMOOTH: evens out small bumps and keeps the
 *   volume; 0.34
 * @LRG_SCULPT_BRUSH_FACE_SET: gives triangles #LrgSculptSettings:face-set;
 *   0.34
 * @LRG_SCULPT_BRUSH_PAINT: paints vertex colours; 0.34
 *
 * What a brush does.  A negative strength reverses draw, inflate, clay,
 * layer, blob, crease (which makes a ridge), pinch, twist and mask (which
 * erases); paint goes to white.
 *
 * Since: 0.34
 */
typedef enum
{
	LRG_SCULPT_BRUSH_DRAW,
	LRG_SCULPT_BRUSH_INFLATE,
	LRG_SCULPT_BRUSH_SMOOTH,
	LRG_SCULPT_BRUSH_FLATTEN,
	LRG_SCULPT_BRUSH_CREASE,
	LRG_SCULPT_BRUSH_GRAB,
	LRG_SCULPT_BRUSH_MASK,
	LRG_SCULPT_BRUSH_CLAY,
	LRG_SCULPT_BRUSH_CLAY_STRIPS,
	LRG_SCULPT_BRUSH_LAYER,
	LRG_SCULPT_BRUSH_BLOB,
	LRG_SCULPT_BRUSH_PINCH,
	LRG_SCULPT_BRUSH_ELASTIC_GRAB,
	LRG_SCULPT_BRUSH_SNAKE_HOOK,
	LRG_SCULPT_BRUSH_THUMB,
	LRG_SCULPT_BRUSH_TWIST,
	LRG_SCULPT_BRUSH_SCRAPE,
	LRG_SCULPT_BRUSH_FILL,
	LRG_SCULPT_BRUSH_SURFACE_SMOOTH,
	LRG_SCULPT_BRUSH_FACE_SET,
	LRG_SCULPT_BRUSH_PAINT
} LrgSculptBrush;

/**
 * LRG_SCULPT_N_BRUSHES:
 *
 * The number of brushes.
 *
 * Since: 0.34
 */
#define LRG_SCULPT_N_BRUSHES (21)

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
 *
 * Since: 0.34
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
 *
 * Since: 0.34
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

/**
 * LrgSculptDetailMode:
 * @LRG_SCULPT_DETAIL_BOTH: cut long edges and join the ends of short ones
 * @LRG_SCULPT_DETAIL_REFINE: only cut: detail is added, never lost
 * @LRG_SCULPT_DETAIL_COARSEN: only join: detail is taken away
 *
 * What #LrgSculptSettings:detail does under the brush.
 *
 * Since: 0.34
 */
typedef enum
{
	LRG_SCULPT_DETAIL_BOTH,
	LRG_SCULPT_DETAIL_REFINE,
	LRG_SCULPT_DETAIL_COARSEN
} LrgSculptDetailMode;

LRG_AVAILABLE_IN_ALL
GType lrg_sculpt_detail_mode_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_SCULPT_DETAIL_MODE (lrg_sculpt_detail_mode_get_type ())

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
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgMeshSculpt * lrg_mesh_sculpt_new (const LrgMeshData  *mesh,
                                     GError            **error);

/**
 * lrg_mesh_sculpt_get_mesh:
 * @self: an #LrgMeshSculpt
 *
 * Gets the mesh in its present shape, with normals.  It changes with every
 * brush: copy it to keep it.  Its arrays move when a brush with
 * #LrgSculptSettings:detail adds vertices, so ask for them again.
 *
 * Returns: (transfer none): the mesh
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
const LrgMeshData * lrg_mesh_sculpt_get_mesh (LrgMeshSculpt *self);

/**
 * lrg_mesh_sculpt_set_brush:
 * @self: an #LrgMeshSculpt
 * @brush: what the brush does
 *
 * Chooses the brush.  The default is %LRG_SCULPT_BRUSH_DRAW.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_mesh_sculpt_set_brush (LrgMeshSculpt  *self,
                                LrgSculptBrush  brush);

/**
 * lrg_mesh_sculpt_get_brush:
 * @self: an #LrgMeshSculpt
 *
 * Returns: the brush
 *
 * Since: 0.34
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
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_mesh_sculpt_set_radius (LrgMeshSculpt *self,
                                 gfloat         radius);

/**
 * lrg_mesh_sculpt_get_radius:
 * @self: an #LrgMeshSculpt
 *
 * Returns: the radius
 *
 * Since: 0.34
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
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_mesh_sculpt_set_strength (LrgMeshSculpt *self,
                                   gfloat         strength);

/**
 * lrg_mesh_sculpt_get_strength:
 * @self: an #LrgMeshSculpt
 *
 * Returns: the strength
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gfloat lrg_mesh_sculpt_get_strength (LrgMeshSculpt *self);

/**
 * lrg_mesh_sculpt_set_falloff:
 * @self: an #LrgMeshSculpt
 * @falloff: how the effect fades to the edge
 *
 * Sets the falloff.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_mesh_sculpt_set_falloff (LrgMeshSculpt    *self,
                                  LrgSculptFalloff  falloff);

/**
 * lrg_mesh_sculpt_get_falloff:
 * @self: an #LrgMeshSculpt
 *
 * Returns: the falloff
 *
 * Since: 0.34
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
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_mesh_sculpt_set_symmetry (LrgMeshSculpt     *self,
                                   LrgSculptSymmetry  symmetry);

/**
 * lrg_mesh_sculpt_get_symmetry:
 * @self: an #LrgMeshSculpt
 *
 * Returns: the planes the brush is mirrored in
 *
 * Since: 0.34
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
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_mesh_sculpt_set_front_only (LrgMeshSculpt *self,
                                     gboolean       front_only);

/**
 * lrg_mesh_sculpt_get_front_only:
 * @self: an #LrgMeshSculpt
 *
 * Returns: %TRUE when the far side is left alone
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_mesh_sculpt_get_front_only (LrgMeshSculpt *self);

/**
 * lrg_mesh_sculpt_begin_stroke:
 * @self: an #LrgMeshSculpt
 *
 * Starts a stroke: everything up to lrg_mesh_sculpt_end_stroke() is undone
 * in one step.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_mesh_sculpt_begin_stroke (LrgMeshSculpt *self);

/**
 * lrg_mesh_sculpt_end_stroke:
 * @self: an #LrgMeshSculpt
 *
 * Ends a stroke.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_mesh_sculpt_end_stroke (LrgMeshSculpt *self);

/**
 * lrg_mesh_sculpt_cancel_stroke:
 * @self: an #LrgMeshSculpt with a stroke begun
 *
 * Ends a stroke and takes it back.  It leaves no step behind, and what could
 * be done again with lrg_mesh_sculpt_redo() before it still can.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_mesh_sculpt_cancel_stroke (LrgMeshSculpt *self);

/**
 * lrg_mesh_sculpt_apply:
 * @self: an #LrgMeshSculpt
 * @center: (array fixed-size=3): the middle of the brush
 * @direction: (array fixed-size=3) (nullable): how far to move, for the grab,
 *   elastic grab, snake hook and thumb brushes; an axis for twist
 *
 * Applies the brush once.  Outside a stroke this is a stroke of its own.
 * To drag with the grab brush, move @center along with the hand.
 *
 * For %LRG_SCULPT_BRUSH_TWIST @direction is the axis to turn around, as long
 * as the angle in radians; without it the surface turns around its normal,
 * by half a radian at full strength.
 *
 * Returns: the number of vertices that changed (triangles for the face set
 *   brush)
 *
 * Since: 0.34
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
 * Draws the brush along a line, a dab every #LrgSculptSettings:spacing
 * (a quarter of the radius at first), as one stroke.  The grab brush takes hold at the first point and follows the
 * line.  On a line of more than 65536 dabs they are farther apart.
 *
 * Returns: the number of dabs
 *
 * Since: 0.34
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
 *
 * Since: 0.34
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
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_mesh_sculpt_clear_mask (LrgMeshSculpt *self);

/**
 * lrg_mesh_sculpt_undo:
 * @self: an #LrgMeshSculpt
 *
 * Takes the last stroke back.  The last 128 strokes are kept, fewer when
 * together they need more memory than lrg_mesh_sculpt_set_undo_limit()
 * allows.
 *
 * Returns: %FALSE when there is none
 *
 * Since: 0.34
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
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_mesh_sculpt_redo (LrgMeshSculpt *self);

/* ==========================================================================
 * Settings as an object, and strokes by hand
 * ========================================================================== */

/**
 * lrg_mesh_sculpt_get_settings:
 * @self: an #LrgMeshSculpt
 *
 * Gets all settings of the brush.  Change its properties to change the
 * brush; lrg_mesh_sculpt_set_radius() and the others set the same values.
 *
 * Returns: (transfer none): the settings
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgSculptSettings * lrg_mesh_sculpt_get_settings (LrgMeshSculpt *self);

/**
 * lrg_mesh_sculpt_set_settings:
 * @self: an #LrgMeshSculpt
 * @settings: a brush, for instance one from a file
 *
 * Uses @settings from now on.  It is not copied: later changes count.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_mesh_sculpt_set_settings (LrgMeshSculpt     *self,
                                   LrgSculptSettings *settings);

/**
 * lrg_mesh_sculpt_stroke_to:
 * @self: an #LrgMeshSculpt with a stroke begun
 * @point: (array fixed-size=3): where the hand is now
 * @pressure: how hard a pen presses, 0 .. 1; 1 for a mouse
 *
 * Goes on with a stroke to @point.  Call it for every movement of a mouse,
 * a pen or a tracked hand between lrg_mesh_sculpt_begin_stroke() and
 * lrg_mesh_sculpt_end_stroke(); spacing, stabilizer and pressure do the
 * rest.
 *
 * Brushes that hold on to the surface (grab, elastic grab, thumb, twist)
 * keep what the first point took and move it from where it was; do not cast
 * rays at the mesh for those, but follow the hand on a plane through the
 * first point.  Twist follows the hand around the first point.
 *
 * Returns: the number of dabs made
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
guint lrg_mesh_sculpt_stroke_to (LrgMeshSculpt *self,
                                 const gfloat  *point,
                                 gfloat         pressure);

/**
 * lrg_mesh_sculpt_get_last_stroke:
 * @self: an #LrgMeshSculpt
 *
 * Gets what the last finished stroke did, to store or send it.  On a mesh
 * in the same state lrg_mesh_sculpt_apply_stroke() does exactly the same.
 * Undo, and functions such as lrg_mesh_sculpt_invert_mask(), are not
 * strokes: tell the other side about them separately.
 *
 * Returns: (transfer none) (nullable): the stroke, or %NULL when there was
 *   none or it did nothing
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgSculptStroke * lrg_mesh_sculpt_get_last_stroke (LrgMeshSculpt *self);

/**
 * lrg_mesh_sculpt_apply_stroke:
 * @self: an #LrgMeshSculpt without a stroke in progress
 * @stroke: a stroke
 *
 * Does a stroke again, as one step of undo.  The brush of @self stays as it
 * is.
 *
 * Returns: %TRUE when it changed something
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_mesh_sculpt_apply_stroke (LrgMeshSculpt   *self,
                                       LrgSculptStroke *stroke);

/**
 * lrg_mesh_sculpt_refine:
 * @self: an #LrgMeshSculpt
 * @detail: the length of edges to aim for, more than 0
 * @mode: whether to cut long edges, join short ones, or both
 *
 * Gives the whole mesh even detail, where #LrgSculptSettings:detail only
 * works under the brush.  At most #LrgSculptSettings:max-vertices vertices
 * are made.  This is a stroke of its own.
 *
 * Returns: the number of edges changed
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
guint lrg_mesh_sculpt_refine (LrgMeshSculpt       *self,
                              gfloat               detail,
                              LrgSculptDetailMode  mode);

/**
 * lrg_mesh_sculpt_set_n_threads:
 * @self: an #LrgMeshSculpt
 * @n_threads: the most threads to use, 0 for one for each processor
 *
 * The result is the same with any number.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_mesh_sculpt_set_n_threads (LrgMeshSculpt *self,
                                    guint          n_threads);

/**
 * lrg_mesh_sculpt_set_max_vertices:
 * @self: an #LrgMeshSculpt
 * @max_vertices: the most vertices detail may make, or 0 for no limit but
 *   that of the brush
 *
 * Limits the size of the mesh whatever #LrgSculptSettings:max-vertices a
 * brush has.  A stroke from another player brings its own brush, so a game
 * that takes such strokes should set this.  Everybody must set the same, or
 * a stroke that reaches the limit ends differently.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_mesh_sculpt_set_max_vertices (LrgMeshSculpt *self,
                                       guint          max_vertices);

/**
 * lrg_mesh_sculpt_set_undo_limit:
 * @self: an #LrgMeshSculpt
 * @n_bytes: the most memory for undo; 0 keeps no strokes at all
 *
 * Only what a stroke changed is kept.  When it is too much the oldest
 * strokes go, but the last one is always kept, unless @n_bytes is 0.  The
 * default is 256 MiB.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_mesh_sculpt_set_undo_limit (LrgMeshSculpt *self,
                                     gsize          n_bytes);

/**
 * lrg_mesh_sculpt_get_undo_size:
 * @self: an #LrgMeshSculpt
 *
 * Returns: the bytes kept for undo and redo now
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gsize lrg_mesh_sculpt_get_undo_size (LrgMeshSculpt *self);

/**
 * lrg_mesh_sculpt_get_revision:
 * @self: an #LrgMeshSculpt
 *
 * Returns: a number that grows with every change of the mesh, also undo
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
guint64 lrg_mesh_sculpt_get_revision (LrgMeshSculpt *self);

/* ==========================================================================
 * Mask and face sets
 * ========================================================================== */

/**
 * lrg_mesh_sculpt_fill_mask:
 * @self: an #LrgMeshSculpt
 * @value: 0 (free) .. 1 (protected)
 *
 * Gives every vertex the same mask, as a stroke of its own.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_mesh_sculpt_fill_mask (LrgMeshSculpt *self,
                                gfloat         value);

/**
 * lrg_mesh_sculpt_invert_mask:
 * @self: an #LrgMeshSculpt
 *
 * Protects what was free and frees what was protected, as a stroke of its
 * own.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_mesh_sculpt_invert_mask (LrgMeshSculpt *self);

/**
 * lrg_mesh_sculpt_blur_mask:
 * @self: an #LrgMeshSculpt
 * @steps: how often, up to 1000
 *
 * Softens the edge of the mask by about a triangle for each step, as a
 * stroke of its own.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_mesh_sculpt_blur_mask (LrgMeshSculpt *self,
                                guint          steps);

/**
 * lrg_mesh_sculpt_grow_mask:
 * @self: an #LrgMeshSculpt
 * @steps: triangles to grow by, negative to shrink; -1000 .. 1000
 *
 * Moves the edge of the mask, as a stroke of its own.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_mesh_sculpt_grow_mask (LrgMeshSculpt *self,
                                gint           steps);

/**
 * lrg_mesh_sculpt_mask_face_set:
 * @self: an #LrgMeshSculpt
 * @face_set: a face set
 * @value: the mask for the points of its triangles
 *
 * Protects (or frees) a face set, as a stroke of its own.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_mesh_sculpt_mask_face_set (LrgMeshSculpt *self,
                                    guint          face_set,
                                    gfloat         value);

/**
 * lrg_mesh_sculpt_face_set_from_mask:
 * @self: an #LrgMeshSculpt
 * @face_set: the number to give
 *
 * Puts the triangles whose corners are all masked by at least a half into a
 * face set, as a stroke of its own.
 *
 * Returns: the number of triangles in it that were not before
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
guint lrg_mesh_sculpt_face_set_from_mask (LrgMeshSculpt *self,
                                          guint          face_set);

/**
 * lrg_mesh_sculpt_get_face_sets:
 * @self: an #LrgMeshSculpt
 * @n_triangles: (out): length of the array
 *
 * Returns: (transfer none) (array length=n_triangles) (nullable): the face
 *   set of every triangle, or %NULL when all are in set 0
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
const guint32 * lrg_mesh_sculpt_get_face_sets (LrgMeshSculpt *self,
                                               gsize         *n_triangles);

/**
 * lrg_mesh_sculpt_extract_mask:
 * @self: an #LrgMeshSculpt
 * @thickness: how thick, in units of the mesh; 0 for a sheet
 * @error: (nullable): return location for a #GError
 *
 * Makes a new mesh from the triangles whose corners are masked by at least
 * a half: a shirt from a body, a helmet from a head.  With a thickness it
 * is a closed shell that lies on the surface.
 *
 * Returns: (transfer full) (nullable): the mesh, or %NULL when nothing is
 *   masked
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgMeshData * lrg_mesh_sculpt_extract_mask (LrgMeshSculpt  *self,
                                            gfloat          thickness,
                                            GError        **error);

/* ==========================================================================
 * Saving
 * ========================================================================== */

/**
 * lrg_mesh_sculpt_save:
 * @self: an #LrgMeshSculpt
 * @base: (nullable): the mesh the work started from, to only store what is
 *   different from it
 *
 * Packs the present shape with mask, colours and face sets.  With @base the
 * same @base is needed to load it, and a few dents in a large mesh take a
 * few kilobytes; it is no use when the triangles changed.  Undo is not
 * saved.
 *
 * Returns: (transfer full): the bytes, readable on every machine
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
GBytes * lrg_mesh_sculpt_save (LrgMeshSculpt     *self,
                               const LrgMeshData *base);

/**
 * lrg_mesh_sculpt_new_from_bytes:
 * @bytes: what lrg_mesh_sculpt_save() gave
 * @base: (nullable): the same mesh as when saving
 * @error: (nullable): return location for a #GError
 *
 * Goes on with saved work.
 *
 * Returns: (transfer full) (nullable): a new #LrgMeshSculpt, or %NULL when
 *   the bytes are broken or belong to another base
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgMeshSculpt * lrg_mesh_sculpt_new_from_bytes (GBytes             *bytes,
                                                const LrgMeshData  *base,
                                                GError            **error);

G_END_DECLS
