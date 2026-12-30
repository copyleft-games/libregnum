/* lrg-ground-shape.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgGroundShape: ground that was shaped by hand, kept in an `.rground` file beside the
 * level, and the brush that shapes it.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "lrg-ground.h"

G_BEGIN_DECLS

#define LRG_TYPE_GROUND_SHAPE (lrg_ground_shape_get_type ())

/**
 * LrgGroundShape:
 *
 * The columns of an #LrgGround that somebody has shaped: what lies there, down to the firm
 * floor.  Ground that has one takes it for its nature: it is what a reset goes back to, and
 * what the books begin with.  It does not change once it is made, so that it can be shared.
 *
 * A column is kept with how deep the firm floor lies below the surface that the cover gives:
 * when the terrain below is raised, it goes along.
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgGroundShape, lrg_ground_shape, LRG, GROUND_SHAPE, GObject)

/**
 * lrg_ground_shape_new_from_ground:
 * @ground: an #LrgGround without weather
 * @error: return location for an error
 *
 * Keeps all that is another than the cover of @ground says: what was done to it, and the
 * shape that it has already where nothing was done.
 *
 * Returns: (transfer full) (nullable): a shape, that may be empty
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
LrgGroundShape * lrg_ground_shape_new_from_ground (LrgGround  *ground,
                                                   GError    **error);

/**
 * lrg_ground_shape_new_from_bytes:
 * @bytes: what lrg_ground_shape_to_bytes() gave
 * @error: return location for an error
 *
 * Returns: (transfer full) (nullable): the shape, or %NULL when a single bit of it is wrong
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
LrgGroundShape * lrg_ground_shape_new_from_bytes (GBytes  *bytes,
                                                  GError **error);

/**
 * lrg_ground_shape_new_from_file:
 * @path: (type filename): an `.rground` file
 * @error: return location for an error
 *
 * Returns: (transfer full) (nullable): the shape
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
LrgGroundShape * lrg_ground_shape_new_from_file (const gchar  *path,
                                                 GError      **error);

/**
 * lrg_ground_shape_to_bytes:
 * @self: an #LrgGroundShape
 *
 * Returns: (transfer full): what an `.rground` file holds
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
GBytes * lrg_ground_shape_to_bytes (LrgGroundShape *self);

/**
 * lrg_ground_shape_save_to_file:
 * @self: an #LrgGroundShape
 * @path: (type filename): where to
 * @error: return location for an error
 *
 * The file is the old one or the new one, never half of it.
 *
 * Returns: whether it was written
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_ground_shape_save_to_file (LrgGroundShape  *self,
                                        const gchar     *path,
                                        GError         **error);

/**
 * lrg_ground_shape_get_cell:
 * @self: an #LrgGroundShape
 *
 * Returns: m from one column to the next; only ground with the same can have it
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_ground_shape_get_cell (LrgGroundShape *self);

/**
 * lrg_ground_shape_get_n_columns:
 * @self: an #LrgGroundShape
 *
 * Returns: how many columns were shaped
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
guint lrg_ground_shape_get_n_columns (LrgGroundShape *self);

/**
 * lrg_ground_shape_get_extent:
 * @self: an #LrgGroundShape
 * @low_x: (out) (optional): m, the first column that was shaped
 * @low_z: (out) (optional): m
 * @high_x: (out) (optional): m, the last one
 * @high_z: (out) (optional): m
 *
 * Returns: %FALSE when none was
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_ground_shape_get_extent (LrgGroundShape *self,
                                      gdouble        *low_x,
                                      gdouble        *low_z,
                                      gdouble        *high_x,
                                      gdouble        *high_z);

/**
 * lrg_ground_set_shape:
 * @self: an #LrgGround
 * @shape: (nullable): how it was shaped, or %NULL
 * @error: return location for an error
 *
 * Makes @shape the nature of the ground.  What was done to the ground is forgotten.
 *
 * Returns: %FALSE when @shape has cells of another size or more soils than there are; the
 *   ground stays as it is then
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_ground_set_shape (LrgGround       *self,
                               LrgGroundShape  *shape,
                               GError         **error);

/**
 * lrg_ground_get_shape:
 * @self: an #LrgGround
 *
 * Returns: (transfer none) (nullable): how it was shaped
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
LrgGroundShape * lrg_ground_get_shape (LrgGround *self);

/**
 * LrgGroundBrushMode:
 * @LRG_GROUND_BRUSH_RAISE: lays a soil down, as firm as it is by nature
 * @LRG_GROUND_BRUSH_POUR: lets a soil fall: loose, as the heap that it comes to rest as
 * @LRG_GROUND_BRUSH_DIG: takes away from the top, down to the firm floor
 * @LRG_GROUND_BRUSH_FLATTEN: to one height: what stands over it is pressed together, and
 *   taken away when it gets no tighter; what is below is filled with its own soil
 * @LRG_GROUND_BRUSH_SMOOTH: evens out what lies side by side
 * @LRG_GROUND_BRUSH_PAINT: makes the top another soil and leaves its height
 * @LRG_GROUND_BRUSH_RESTORE: as the cover says: also what was shaped before is gone
 *
 * What an #LrgGroundBrush does.
 *
 * Since: 0.47
 */
typedef enum
{
	LRG_GROUND_BRUSH_RAISE,
	LRG_GROUND_BRUSH_POUR,
	LRG_GROUND_BRUSH_DIG,
	LRG_GROUND_BRUSH_FLATTEN,
	LRG_GROUND_BRUSH_SMOOTH,
	LRG_GROUND_BRUSH_PAINT,
	LRG_GROUND_BRUSH_RESTORE
} LrgGroundBrushMode;

LRG_AVAILABLE_IN_ALL
GType lrg_ground_brush_mode_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_GROUND_BRUSH_MODE (lrg_ground_brush_mode_get_type ())

typedef struct _LrgGroundBrush LrgGroundBrush;

/**
 * LrgGroundBrush:
 * @mode: what it does
 * @radius: m
 * @strength: 0 to 1: how much of it one dab does
 * @depth: m that a whole dab lays or takes in its middle, or paints
 * @soil: what it lays or paints; the number of a soil of the ground
 * @height: m, what #LRG_GROUND_BRUSH_FLATTEN makes it as high as
 * @low: (array fixed-size=2): m along x and z, where the ground begins that it may change
 * @high: (array fixed-size=2): m, where that ends; not more than @low: everywhere
 *
 * A round tool that shapes ground.
 *
 * Since: 0.47
 */
struct _LrgGroundBrush
{
	LrgGroundBrushMode mode;
	gdouble            radius;
	gdouble            strength;
	gdouble            depth;
	guint              soil;
	gdouble            height;
	gdouble            low[2];
	gdouble            high[2];
};

/**
 * lrg_ground_brush_init:
 * @brush: (out caller-allocates): a brush
 *
 * Raises loam: 1 m around, half of 0.1 m with a dab.
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
void lrg_ground_brush_init (LrgGroundBrush *brush);

/**
 * lrg_ground_dab:
 * @self: an #LrgGround
 * @brush: what to do
 * @x: m
 * @z: m
 *
 * Does it once.  What comes and goes is in the books as added and taken.
 *
 * Returns: how many columns are others now
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
guint lrg_ground_dab (LrgGround            *self,
                      const LrgGroundBrush *brush,
                      gdouble               x,
                      gdouble               z);

G_END_DECLS
