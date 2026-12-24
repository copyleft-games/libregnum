/* lrg-landscape.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgLandscape - a file that says what the land around a place is like: how
 * high its hills are, where a road, a stream or a wall runs, what grows
 * where.  Fields with hedgerows, woods and the ground's materials follow from
 * that.  LrgLandscapeComponent draws it.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <gio/gio.h>

#include "../lrg-types.h"
#include "../lrg-version.h"

G_BEGIN_DECLS

/**
 * LrgLandscapeGroundKind:
 * @LRG_LANDSCAPE_GROUND_GRASS: pasture and lawn
 * @LRG_LANDSCAPE_GROUND_HAY: dry or cut meadow, stubble
 * @LRG_LANDSCAPE_GROUND_EARTH: ploughed fields, tracks, the floor of woods
 * @LRG_LANDSCAPE_GROUND_GRAVEL: yards and shoulders
 * @LRG_LANDSCAPE_GROUND_ROCK: steep slopes
 * @LRG_LANDSCAPE_GROUND_ASPHALT: roads
 *
 * What the ground is made of somewhere.
 *
 * Since: 0.34
 */
typedef enum
{
	LRG_LANDSCAPE_GROUND_GRASS,
	LRG_LANDSCAPE_GROUND_HAY,
	LRG_LANDSCAPE_GROUND_EARTH,
	LRG_LANDSCAPE_GROUND_GRAVEL,
	LRG_LANDSCAPE_GROUND_ROCK,
	LRG_LANDSCAPE_GROUND_ASPHALT
} LrgLandscapeGroundKind;

LRG_AVAILABLE_IN_ALL
GType lrg_landscape_ground_kind_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_LANDSCAPE_GROUND_KIND (lrg_landscape_ground_kind_get_type ())

/**
 * LrgLandscapeLineKind:
 * @LRG_LANDSCAPE_LINE_ROAD: a paved road with a camber, worn edges, gravel
 *   shoulders and ditches
 * @LRG_LANDSCAPE_LINE_PATH: two wheel tracks through the grass
 * @LRG_LANDSCAPE_LINE_STREAM: water in a bed it cut
 * @LRG_LANDSCAPE_LINE_ROW: plants or pieces of wall one after the other
 * @LRG_LANDSCAPE_LINE_YARD: a flat place of gravel; the points are its outline
 *
 * What runs along a line.
 *
 * Since: 0.34
 */
typedef enum
{
	LRG_LANDSCAPE_LINE_ROAD,
	LRG_LANDSCAPE_LINE_PATH,
	LRG_LANDSCAPE_LINE_STREAM,
	LRG_LANDSCAPE_LINE_ROW,
	LRG_LANDSCAPE_LINE_YARD
} LrgLandscapeLineKind;

LRG_AVAILABLE_IN_ALL
GType lrg_landscape_line_kind_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_LANDSCAPE_LINE_KIND (lrg_landscape_line_kind_get_type ())

/**
 * LrgLandscapePlace:
 * @LRG_LANDSCAPE_PLACE_WOODS: in the woods
 * @LRG_LANDSCAPE_PLACE_BOUNDARY: one after the other between fields
 * @LRG_LANDSCAPE_PLACE_HEDGEROW: here and there between fields
 * @LRG_LANDSCAPE_PLACE_FIELDS: alone in the open
 * @LRG_LANDSCAPE_PLACE_POINTS: only at its points, or along the lines that
 *   name it
 *
 * Where a plant grows.
 *
 * Since: 0.34
 */
typedef enum
{
	LRG_LANDSCAPE_PLACE_WOODS,
	LRG_LANDSCAPE_PLACE_BOUNDARY,
	LRG_LANDSCAPE_PLACE_HEDGEROW,
	LRG_LANDSCAPE_PLACE_FIELDS,
	LRG_LANDSCAPE_PLACE_POINTS
} LrgLandscapePlace;

LRG_AVAILABLE_IN_ALL
GType lrg_landscape_place_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_LANDSCAPE_PLACE (lrg_landscape_place_get_type ())

#define LRG_TYPE_LANDSCAPE_GROUND (lrg_landscape_ground_get_type ())
#define LRG_TYPE_LANDSCAPE_LINE   (lrg_landscape_line_get_type ())
#define LRG_TYPE_LANDSCAPE_PLANT  (lrg_landscape_plant_get_type ())
#define LRG_TYPE_LANDSCAPE        (lrg_landscape_get_type ())

/**
 * LrgLandscapeGround:
 *
 * The material of one kind of ground: a `.texture.yaml` and how many units
 * one picture of it covers.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgLandscapeGround, lrg_landscape_ground, LRG, LANDSCAPE_GROUND, GObject)

/**
 * LrgLandscapeLine:
 *
 * A road, a path, a stream, a row or a yard.  The ground follows it.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgLandscapeLine, lrg_landscape_line, LRG, LANDSCAPE_LINE, GObject)

/**
 * LrgLandscapePlant:
 *
 * Something that stands on the land in numbers: a `.tree.yaml`, or a mesh
 * with a material, such as a rock or a piece of wall.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgLandscapePlant, lrg_landscape_plant, LRG, LANDSCAPE_PLANT, GObject)

/**
 * LrgLandscape:
 *
 * The document.  Everything is a property or in one of the three lists
 * #LrgLandscape:grounds, #LrgLandscape:lines and #LrgLandscape:plants.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgLandscape, lrg_landscape, LRG, LANDSCAPE, GObject)

/**
 * lrg_landscape_new:
 *
 * Returns: (transfer full): a new #LrgLandscape, gentle hills without anything
 *   on them
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgLandscape * lrg_landscape_new (void);

/**
 * lrg_landscape_new_from_file:
 * @path: a `.landscape.yaml` file
 * @error: (nullable): return location for a #GError
 *
 * Returns: (transfer full) (nullable): the document, or %NULL
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgLandscape * lrg_landscape_new_from_file (const gchar  *path,
                                            GError      **error);

/**
 * lrg_landscape_new_from_data:
 * @data: YAML text
 * @length: its length, or -1 when it ends with a 0
 * @error: (nullable): return location for a #GError
 *
 * Returns: (transfer full) (nullable): the document, or %NULL
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgLandscape * lrg_landscape_new_from_data (const gchar  *data,
                                            gssize        length,
                                            GError      **error);

/**
 * lrg_landscape_save_to_file:
 * @self: an #LrgLandscape
 * @path: the file to write
 * @error: (nullable): return location for a #GError
 *
 * Returns: %TRUE on success
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_landscape_save_to_file (LrgLandscape  *self,
                                     const gchar   *path,
                                     GError       **error);

/**
 * lrg_landscape_add_ground:
 * @self: an #LrgLandscape
 * @ground: (transfer none): a material
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_landscape_add_ground (LrgLandscape       *self,
                               LrgLandscapeGround *ground);

/**
 * lrg_landscape_add_line:
 * @self: an #LrgLandscape
 * @line: (transfer none): a line
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_landscape_add_line (LrgLandscape     *self,
                             LrgLandscapeLine *line);

/**
 * lrg_landscape_add_plant:
 * @self: an #LrgLandscape
 * @plant: (transfer none): a plant
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_landscape_add_plant (LrgLandscape      *self,
                              LrgLandscapePlant *plant);

/**
 * lrg_landscape_make_heights:
 * @self: an #LrgLandscape
 * @out_samples: (out): samples along one side
 * @out_spacing: (out): units between two of them
 *
 * Makes the ground, with roads and streams in it.  The middle of the grid is
 * the origin; rows run along X.
 *
 * Around the middle the ground is drawn from a finer grid, which differs from
 * this one by some tenths of a unit at ditches and edges.  A collision shape
 * for that part comes from lrg_landscape_make_middle_heights(), and
 * lrg_landscape_component_height_at() knows both.
 *
 * Returns: (transfer full) (array): the heights, @out_samples squared
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gfloat * lrg_landscape_make_heights (LrgLandscape *self,
                                     guint        *out_samples,
                                     gfloat       *out_spacing);

/**
 * lrg_landscape_make_middle_heights:
 * @self: an #LrgLandscape
 * @out_samples: (out): samples along one side
 * @out_spacing: (out): units between two of them
 *
 * Makes the finer ground of the middle, as it is drawn there: up to 16 units
 * before the edge of this grid.  From there on it turns into that of
 * lrg_landscape_make_heights().  The middle of the grid is the origin; rows
 * run along X.
 *
 * Returns: (transfer full) (array): the heights, @out_samples squared
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gfloat * lrg_landscape_make_middle_heights (LrgLandscape *self,
                                            guint        *out_samples,
                                            gfloat       *out_spacing);

G_END_DECLS
