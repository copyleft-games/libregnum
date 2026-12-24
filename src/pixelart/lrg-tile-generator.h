/* lrg-tile-generator.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgTileGenerator: whole autotile sets (16 or 47 tiles) from a few
 * materials or a few hand-drawn tiles, for LrgRuleTile and LrgTileset; and
 * making a texture seamless.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include <graylib.h>
#include "../lrg-version.h"
#include "../tilemap/lrg-tileset.h"
#include "../tilemap/lrg-rule-tile.h"

G_BEGIN_DECLS

/**
 * LrgTileSetLayout:
 * @LRG_TILE_SET_LAYOUT_EDGES16: 16 tiles in the order of
 *   lrg_rule_tile_new_edges16(); inner corners are not drawn
 * @LRG_TILE_SET_LAYOUT_BLOB47: 47 tiles in the order of
 *   lrg_rule_tile_new_blob47()
 *
 * Kinds of autotile sets.
 *
 * Since: 0.34
 */
typedef enum
{
	LRG_TILE_SET_LAYOUT_EDGES16,
	LRG_TILE_SET_LAYOUT_BLOB47
} LrgTileSetLayout;

LRG_AVAILABLE_IN_ALL
GType lrg_tile_set_layout_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_TILE_SET_LAYOUT (lrg_tile_set_layout_get_type ())

#define LRG_TYPE_TILE_GENERATOR (lrg_tile_generator_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgTileGenerator, lrg_tile_generator, LRG, TILE_GENERATOR, GObject)

/**
 * lrg_tile_generator_new:
 * @tile_width: width of a tile in pixels (4 to 512)
 * @tile_height: height of a tile in pixels (4 to 512)
 *
 * Creates a generator.  Give it either materials
 * (lrg_tile_generator_set_materials()) or pieces
 * (lrg_tile_generator_set_pieces()).
 *
 * Returns: (transfer full): a new #LrgTileGenerator
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgTileGenerator *lrg_tile_generator_new (gint tile_width,
                                          gint tile_height);

/**
 * lrg_tile_generator_set_materials:
 * @self: an #LrgTileGenerator
 * @fill: the terrain's texture
 * @background: (nullable): what shows outside the terrain; %NULL leaves it
 *   transparent
 *
 * Generates the tiles from textures.  A texture's sides must divide the
 * tile's evenly, and it should be seamless (lrg_pixel_make_seamless()).
 *
 * Returns: %FALSE when a texture does not fit the tile size
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_tile_generator_set_materials (LrgTileGenerator *self,
                                           GrlImage         *fill,
                                           GrlImage         *background);

/**
 * lrg_tile_generator_set_rim:
 * @self: an #LrgTileGenerator
 * @rim: (nullable): the texture along the edges, or %NULL for none
 * @top: how deep it reaches in from an upper edge, in pixels
 * @right: the same from a right edge
 * @bottom: the same from a lower edge
 * @left: the same from a left edge
 *
 * Adds a second material along the edges: grass on top of earth (only @top
 * set), foam around water.
 *
 * Returns: %FALSE when the texture does not fit the tile size
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_tile_generator_set_rim (LrgTileGenerator *self,
                                     GrlImage         *rim,
                                     gint              top,
                                     gint              right,
                                     gint              bottom,
                                     gint              left);

/**
 * lrg_tile_generator_set_outline:
 * @self: an #LrgTileGenerator
 * @color: (nullable): the outline's colour, or %NULL for none
 * @width: its width in pixels
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_tile_generator_set_outline (LrgTileGenerator *self,
                                     const GrlColor   *color,
                                     gint              width);

/**
 * lrg_tile_generator_set_shape:
 * @self: an #LrgTileGenerator
 * @inset: how far the terrain's edge lies inside the tile, in pixels
 * @radius: how round corners are, in pixels
 * @roughness: how far the edge wanders in and out, in pixels
 * @seed: the seed of the wandering
 *
 * Shapes the edges.  Values are limited to what leaves neighbouring tiles
 * matching: the edge stays within the outer half of a tile.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_tile_generator_set_shape (LrgTileGenerator *self,
                                   gfloat            inset,
                                   gfloat            radius,
                                   gfloat            roughness,
                                   guint             seed);

/**
 * lrg_tile_generator_set_pieces:
 * @self: an #LrgTileGenerator
 * @isolated: the tile with no neighbours: all four outer corners
 * @vertical: the tile with neighbours above and below: the left and right
 *   edges
 * @horizontal: the tile with neighbours left and right: the upper and lower
 *   edges
 * @crossing: the tile with neighbours on all sides but none across the
 *   corners: the four inner corners
 * @full: the tile surrounded on all sides
 *
 * Generates the tiles from five drawn ones, by putting quarters of them
 * together.
 *
 * Returns: %FALSE when an image does not have the tile's size
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_tile_generator_set_pieces (LrgTileGenerator *self,
                                        GrlImage         *isolated,
                                        GrlImage         *vertical,
                                        GrlImage         *horizontal,
                                        GrlImage         *crossing,
                                        GrlImage         *full);

/**
 * lrg_tile_generator_render_tile:
 * @self: an #LrgTileGenerator
 * @mask: which neighbours belong to the terrain
 *
 * Draws the tile for one neighbourhood.
 *
 * Returns: (transfer full) (nullable): the tile, or %NULL without materials
 *   or pieces
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
GrlImage *lrg_tile_generator_render_tile (LrgTileGenerator *self,
                                          LrgTileNeighbor   mask);

/**
 * lrg_tile_generator_render_sheet:
 * @self: an #LrgTileGenerator
 * @layout: which set
 * @columns: tiles per row, 0 for 8
 *
 * Draws the whole set.
 *
 * Returns: (transfer full) (nullable): the image, or %NULL without materials
 *   or pieces
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
GrlImage *lrg_tile_generator_render_sheet (LrgTileGenerator *self,
                                           LrgTileSetLayout  layout,
                                           guint             columns);

/**
 * lrg_tile_generator_build_tileset:
 * @self: an #LrgTileGenerator
 * @layout: which set
 * @name: the name of the tileset and of its rule tile
 * @columns: tiles per row, 0 for 8
 * @out_image: (out) (optional) (transfer full): the tiles' image
 *
 * Draws the set and describes it as a tileset with one rule tile, ready to
 * paint with.  The tileset has no texture yet: load the image into one, or
 * use lrg_tile_generator_save().
 *
 * Returns: (transfer full) (nullable): the tileset, or %NULL without
 *   materials or pieces
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgTileset *lrg_tile_generator_build_tileset (LrgTileGenerator  *self,
                                              LrgTileSetLayout   layout,
                                              const gchar       *name,
                                              guint              columns,
                                              GrlImage         **out_image);

/**
 * lrg_tile_generator_save:
 * @self: an #LrgTileGenerator
 * @layout: which set
 * @name: the name of the tileset and of its rule tile
 * @image_path: (type filename): where the image goes (.png)
 * @tileset_path: (type filename): where the .rtileset goes
 * @error: return location for a #GError
 *
 * Writes the set as an image and an .rtileset that refers to it.
 *
 * Returns: %TRUE when both were written
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_tile_generator_save (LrgTileGenerator  *self,
                                  LrgTileSetLayout   layout,
                                  const gchar       *name,
                                  const gchar       *image_path,
                                  const gchar       *tileset_path,
                                  GError           **error);

/**
 * lrg_pixel_make_seamless:
 * @image: a texture (converted to RGBA8 in place if it is not)
 * @overlap: how many pixels opposite sides share, 1 to a third of the
 *   shorter side
 *
 * Makes a texture repeat without a visible seam.  Opposite sides are laid
 * over each other and joined along the line where they differ least, so no
 * pixel is blended and no colour added.
 *
 * Returns: (transfer full) (nullable): the texture, @overlap pixels smaller
 *   each way, or %NULL when @overlap does not fit
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
GrlImage *lrg_pixel_make_seamless (GrlImage *image,
                                   gint      overlap);

/**
 * lrg_pixel_measure_seams:
 * @image: a texture (converted to RGBA8 in place if it is not)
 * @horizontal: (out) (optional): how much the left side differs from the
 *   right one it meets, relative to neighbouring columns inside the texture
 * @vertical: (out) (optional): the same for the top and the bottom
 *
 * Measures how visible the seams of a repeated texture are: about 1 or less
 * is seamless, much more shows.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_pixel_measure_seams (GrlImage *image,
                              gfloat   *horizontal,
                              gfloat   *vertical);

G_END_DECLS
