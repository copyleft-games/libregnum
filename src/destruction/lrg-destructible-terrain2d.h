/* lrg-destructible-terrain2d.h - Destructible 2D pixel terrain
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Worms-style terrain: a grid of pixels, each a material index (0 = air),
 * carved by blasts and impacts. Its outline (marching squares over the
 * pixel centres, simplified) is a set of chain bodies in an
 * LrgPhysicsWorld; pieces cut off from the ground fall as polygon bodies
 * drawn with their own pixels.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include <graylib.h>
#include "../lrg-version.h"
#include "lrg-destruction-types.h"
#include "lrg-destruction-material.h"
#include "../physics/lrg-physics-world.h"

G_BEGIN_DECLS

#define LRG_TYPE_DESTRUCTIBLE_TERRAIN2D (lrg_destructible_terrain2d_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgDestructibleTerrain2D, lrg_destructible_terrain2d, LRG, DESTRUCTIBLE_TERRAIN2D, GObject)

/**
 * lrg_destructible_terrain2d_new:
 * @id: a stable id, unique within the #LrgDestructionWorld
 * @width: pixels across (1 .. 16384)
 * @height: pixels down (1 .. 16384)
 * @pixel_size: world units per pixel (> 0)
 * @material: (nullable): the ground's material (default "dirt")
 *
 * Creates an all-air terrain. Pixel (0, 0) is the top-left one; y grows
 * downwards, like #LrgPhysicsWorld's default gravity.
 *
 * Returns: (transfer full) (nullable): the terrain, or %NULL for a bad
 *   size
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
LrgDestructibleTerrain2D * lrg_destructible_terrain2d_new (const gchar            *id,
                                                           guint                   width,
                                                           guint                   height,
                                                           gfloat                  pixel_size,
                                                           LrgDestructionMaterial *material);

/**
 * lrg_destructible_terrain2d_get_width:
 * @self: an #LrgDestructibleTerrain2D
 *
 * Returns: pixels across
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
guint lrg_destructible_terrain2d_get_width (LrgDestructibleTerrain2D *self);

/**
 * lrg_destructible_terrain2d_get_height:
 * @self: an #LrgDestructibleTerrain2D
 *
 * Returns: pixels down
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
guint lrg_destructible_terrain2d_get_height (LrgDestructibleTerrain2D *self);

/**
 * lrg_destructible_terrain2d_set_origin:
 * @self: an #LrgDestructibleTerrain2D
 * @x: world x of the top-left corner
 * @y: world y of the top-left corner
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
void lrg_destructible_terrain2d_set_origin (LrgDestructibleTerrain2D *self,
                                            gfloat                    x,
                                            gfloat                    y);

/**
 * lrg_destructible_terrain2d_new_from_image:
 * @id: a stable id, unique within the #LrgDestructionWorld
 * @path: (type filename): an image file (PNG and the other formats graylib reads)
 * @pixel_size: world units per pixel (> 0)
 * @material: (nullable): the ground's material (default "dirt")
 * @error: (nullable): return location for an error
 *
 * Creates a terrain the size of the image: transparent pixels (alpha
 * below 128) are empty, every distinct opaque colour becomes a palette
 * index (1, 2, ... in the order the colours first appear, row by row
 * from the top left), so the image comes back exactly from
 * lrg_destructible_terrain2d_save_image(). To keep indices a game knows
 * (bedrock, materials), create the terrain, set its palette and use
 * lrg_destructible_terrain2d_load_image() instead.
 *
 * Returns: (transfer full) (nullable): the terrain, or %NULL with
 *   %LRG_DESTRUCTION_ERROR_IO (unreadable) or
 *   %LRG_DESTRUCTION_ERROR_INVALID_ARGUMENT (too large, more than 255
 *   colours)
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
LrgDestructibleTerrain2D * lrg_destructible_terrain2d_new_from_image (const gchar            *id,
                                                                      const gchar            *path,
                                                                      gfloat                  pixel_size,
                                                                      LrgDestructionMaterial *material,
                                                                      GError                **error);

/**
 * lrg_destructible_terrain2d_load_image:
 * @self: an #LrgDestructibleTerrain2D
 * @path: (type filename): an image of the terrain's size
 * @error: (nullable): return location for an error
 *
 * Replaces every pixel from an image painted with the terrain's palette:
 * transparent pixels are empty, an opaque one takes the index whose
 * palette colour is nearest (exact colours map exactly). Like
 * lrg_destructible_terrain2d_fill_rect() this is authoring: the loaded
 * picture is what a restore gives back.
 *
 * Returns: %TRUE on success; %FALSE with %LRG_DESTRUCTION_ERROR_IO or
 *   %LRG_DESTRUCTION_ERROR_INVALID_ARGUMENT (another size), changing nothing
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_destructible_terrain2d_load_image (LrgDestructibleTerrain2D  *self,
                                                const gchar               *path,
                                                GError                   **error);

/**
 * lrg_destructible_terrain2d_save_image:
 * @self: an #LrgDestructibleTerrain2D
 * @path: (type filename): the PNG to write
 * @error: (nullable): return location for an error
 *
 * Writes the terrain as an RGBA image: each solid pixel in its palette
 * colour (opaque), empty pixels transparent.
 *
 * Returns: %TRUE on success; %FALSE with %LRG_DESTRUCTION_ERROR_IO
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_destructible_terrain2d_save_image (LrgDestructibleTerrain2D  *self,
                                                const gchar               *path,
                                                GError                   **error);

/**
 * lrg_destructible_terrain2d_set_palette:
 * @self: an #LrgDestructibleTerrain2D
 * @index: a material index (1 .. 255)
 * @rgba: (array fixed-size=4): its colour
 * @indestructible: %TRUE for bedrock: never carved, and it holds what
 *   touches it up
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
void lrg_destructible_terrain2d_set_palette (LrgDestructibleTerrain2D *self,
                                             guint8                    index,
                                             const guint8             *rgba,
                                             gboolean                  indestructible);

/**
 * lrg_destructible_terrain2d_get_pixel:
 * @self: an #LrgDestructibleTerrain2D
 * @x: column
 * @y: row
 *
 * Returns: the pixel's material index (0 = air, also outside)
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
guint8 lrg_destructible_terrain2d_get_pixel (LrgDestructibleTerrain2D *self,
                                             gint                      x,
                                             gint                      y);

/**
 * lrg_destructible_terrain2d_fill_rect:
 * @self: an #LrgDestructibleTerrain2D
 * @x: first column
 * @y: first row
 * @width: columns
 * @height: rows
 * @index: the material index to fill with (0 = air)
 *
 * Paints a rectangle of pixels (clipped to the terrain).
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
void lrg_destructible_terrain2d_fill_rect (LrgDestructibleTerrain2D *self,
                                           gint                      x,
                                           gint                      y,
                                           gint                      width,
                                           gint                      height,
                                           guint8                    index);

/**
 * lrg_destructible_terrain2d_fill_heights:
 * @self: an #LrgDestructibleTerrain2D
 * @heights: (array length=n_heights): per column, the row where the ground
 *   starts
 * @n_heights: the number of columns given
 * @index: the material below the surface
 *
 * Fills every column from its height to the bottom: rolling hills.
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
void lrg_destructible_terrain2d_fill_heights (LrgDestructibleTerrain2D *self,
                                              const gint               *heights,
                                              guint                     n_heights,
                                              guint8                    index);

/**
 * lrg_destructible_terrain2d_carve_circle:
 * @self: an #LrgDestructibleTerrain2D
 * @x: centre, world x
 * @y: centre, world y
 * @radius: world units (non-finite or huge values carve nothing)
 *
 * Turns every destructible pixel whose centre is inside the circle into
 * air; outlines and islands follow at the next step.
 *
 * Returns: the number of pixels removed
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
guint lrg_destructible_terrain2d_carve_circle (LrgDestructibleTerrain2D *self,
                                               gfloat                    x,
                                               gfloat                    y,
                                               gfloat                    radius);

/**
 * lrg_destructible_terrain2d_carve_polygon:
 * @self: an #LrgDestructibleTerrain2D
 * @points: (array length=n_floats): a polygon in world space, 2 floats
 *   per corner (any winding, may be concave)
 * @n_floats: 2 x the corner count (>= 3 corners)
 *
 * Turns every destructible pixel whose centre is inside the polygon into
 * air.
 *
 * Returns: the number of pixels removed
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
guint lrg_destructible_terrain2d_carve_polygon (LrgDestructibleTerrain2D *self,
                                                const gfloat             *points,
                                                guint                     n_floats);

/**
 * lrg_destructible_terrain2d_get_solid_count:
 * @self: an #LrgDestructibleTerrain2D
 *
 * Returns: the pixels that are not air
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
guint lrg_destructible_terrain2d_get_solid_count (LrgDestructibleTerrain2D *self);

/**
 * lrg_destructible_terrain2d_set_physics:
 * @self: an #LrgDestructibleTerrain2D
 * @world: (nullable): the 2D physics world (with its
 *   #LrgPhysicsWorld:contact-solver on) the outline and falling pieces
 *   live in
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
void lrg_destructible_terrain2d_set_physics (LrgDestructibleTerrain2D *self,
                                             LrgPhysicsWorld          *world);

/**
 * lrg_destructible_terrain2d_update:
 * @self: an #LrgDestructibleTerrain2D
 *
 * Rebuilds what changed: the outlines of dirty chunks (chain bodies) and
 * the islands (pieces no longer joined to the bottom row or to bedrock
 * fall). Steps call it; call it after painting to see the result at
 * once.
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
void lrg_destructible_terrain2d_update (LrgDestructibleTerrain2D *self);

/**
 * lrg_destructible_terrain2d_get_outline_count:
 * @self: an #LrgDestructibleTerrain2D
 *
 * Returns: the outline's polylines (each a chain body when there is a
 *   physics world)
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
guint lrg_destructible_terrain2d_get_outline_count (LrgDestructibleTerrain2D *self);

/**
 * lrg_destructible_terrain2d_get_outline:
 * @self: an #LrgDestructibleTerrain2D
 * @index: below lrg_destructible_terrain2d_get_outline_count()
 * @n_floats: (out): 2 x the point count
 * @loop: (out) (optional): whether it closes
 *
 * Returns: (array length=n_floats) (transfer none) (nullable): the
 *   polyline in world space
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
const gfloat * lrg_destructible_terrain2d_get_outline (LrgDestructibleTerrain2D *self,
                                                       guint                     index,
                                                       guint                    *n_floats,
                                                       gboolean                 *loop);

/**
 * lrg_destructible_terrain2d_get_island_count:
 * @self: an #LrgDestructibleTerrain2D
 *
 * Returns: falling pieces that still have a body
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
guint lrg_destructible_terrain2d_get_island_count (LrgDestructibleTerrain2D *self);

/**
 * lrg_destructible_terrain2d_draw:
 * @self: an #LrgDestructibleTerrain2D
 *
 * Draws the terrain and its falling pieces in world units (inside a 2D
 * camera that maps world units to the screen). Textures are made and
 * updated on use; nothing without a graphics context.
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
void lrg_destructible_terrain2d_draw (LrgDestructibleTerrain2D *self);

/**
 * lrg_destructible_terrain2d_release_gpu:
 * @self: an #LrgDestructibleTerrain2D
 *
 * Frees the textures (before the window closes).
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
void lrg_destructible_terrain2d_release_gpu (LrgDestructibleTerrain2D *self);

G_END_DECLS
