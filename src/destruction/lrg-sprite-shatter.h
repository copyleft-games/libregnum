/* lrg-sprite-shatter.h - Sprites that shatter into physics pieces
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * A 2D sprite (a window, a crate, a statue) that breaks into convex
 * Voronoi pieces, denser near the hit, each a polygon body in an
 * LrgPhysicsWorld drawn with its own part of the sprite's texture.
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

#define LRG_TYPE_SPRITE_SHATTER (lrg_sprite_shatter_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgSpriteShatter, lrg_sprite_shatter, LRG, SPRITE_SHATTER, GObject)

/**
 * lrg_sprite_shatter_new:
 * @id: a stable id, unique within the #LrgDestructionWorld
 * @width: the sprite's width in world units (> 0)
 * @height: the sprite's height in world units (> 0)
 * @material: (nullable): its material (default "glass")
 *
 * Creates an intact sprite centred on its position (see
 * lrg_sprite_shatter_set_transform()). A hit whose energy, after the
 * material's hardness, reaches the sprite's health
 * (lrg_destruction_material_health_for_volume() of its area times
 * #LrgSpriteShatter:depth) shatters it.
 *
 * Returns: (transfer full) (nullable): the sprite, or %NULL for a bad
 *   size
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
LrgSpriteShatter * lrg_sprite_shatter_new (const gchar            *id,
                                           gfloat                  width,
                                           gfloat                  height,
                                           LrgDestructionMaterial *material);

/**
 * lrg_sprite_shatter_set_transform:
 * @self: an #LrgSpriteShatter
 * @x: centre, world x
 * @y: centre, world y
 * @rotation: radians
 *
 * Places the intact sprite.
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
void lrg_sprite_shatter_set_transform (LrgSpriteShatter *self,
                                       gfloat            x,
                                       gfloat            y,
                                       gfloat            rotation);

/**
 * lrg_sprite_shatter_set_texture:
 * @self: an #LrgSpriteShatter
 * @texture: (nullable) (transfer none): the sprite's texture
 * @source: (nullable): the region of @texture it uses (%NULL: all of it)
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
void lrg_sprite_shatter_set_texture (LrgSpriteShatter   *self,
                                     GrlTexture         *texture,
                                     const GrlRectangle *source);

/**
 * lrg_sprite_shatter_set_alpha_mask:
 * @self: an #LrgSpriteShatter
 * @alpha: (array length=n_alpha) (nullable): the sprite's alpha, row by
 *   row, @mask_width x @mask_height bytes (%NULL clears it)
 * @n_alpha: @mask_width x @mask_height
 * @mask_width: columns
 * @mask_height: rows
 *
 * Pieces that cover almost no opaque texels (under 5 %) are dropped when
 * it shatters, so a round sprite does not leave square corners behind.
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
void lrg_sprite_shatter_set_alpha_mask (LrgSpriteShatter *self,
                                        const guint8     *alpha,
                                        gsize             n_alpha,
                                        guint             mask_width,
                                        guint             mask_height);

/**
 * lrg_sprite_shatter_set_physics:
 * @self: an #LrgSpriteShatter
 * @world: (nullable): the 2D physics world its pieces fall in
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
void lrg_sprite_shatter_set_physics (LrgSpriteShatter *self,
                                     LrgPhysicsWorld  *world);

/**
 * lrg_sprite_shatter_shatter:
 * @self: an #LrgSpriteShatter
 * @x: the hit, world x
 * @y: the hit, world y
 * @speed: how fast pieces fly away from the hit (world units per second
 *   at the hit, less further away)
 *
 * Breaks the sprite now: #LrgSpriteShatter:pieces Voronoi cells, half of
 * the seeds spread over the sprite and half gathered round the hit (so
 * the pieces are small there), seeded from #LrgSpriteShatter:seed.
 * Does nothing when already broken.
 *
 * Returns: the number of pieces
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
guint lrg_sprite_shatter_shatter (LrgSpriteShatter *self,
                                  gfloat            x,
                                  gfloat            y,
                                  gfloat            speed);

/**
 * lrg_sprite_shatter_is_broken:
 * @self: an #LrgSpriteShatter
 *
 * Returns: whether it has shattered
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_sprite_shatter_is_broken (LrgSpriteShatter *self);

/**
 * lrg_sprite_shatter_get_piece_count:
 * @self: an #LrgSpriteShatter
 *
 * Returns: the pieces that are left (they go with
 *   #LrgSpriteShatter:piece-lifetime)
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
guint lrg_sprite_shatter_get_piece_count (LrgSpriteShatter *self);

/**
 * lrg_sprite_shatter_get_piece:
 * @self: an #LrgSpriteShatter
 * @index: below lrg_sprite_shatter_get_piece_count()
 * @n_floats: (out): 2 x the corner count
 *
 * The piece's outline in the intact sprite's frame (centre at 0, 0,
 * counter-clockwise), which is also its texture layout.
 *
 * Returns: (array length=n_floats) (transfer none) (nullable): the
 *   corners
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
const gfloat * lrg_sprite_shatter_get_piece (LrgSpriteShatter *self,
                                             guint             index,
                                             guint            *n_floats);

/**
 * lrg_sprite_shatter_get_piece_body:
 * @self: an #LrgSpriteShatter
 * @index: below lrg_sprite_shatter_get_piece_count()
 *
 * Returns: (transfer none) (nullable): the piece's body (%NULL without a
 *   physics world)
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
LrgRigidBody * lrg_sprite_shatter_get_piece_body (LrgSpriteShatter *self,
                                                  guint             index);

/**
 * lrg_sprite_shatter_draw:
 * @self: an #LrgSpriteShatter
 *
 * Draws the intact sprite or its pieces, textured (flat
 * #LrgDestructionMaterial debris colour without a texture). Nothing
 * without a graphics context.
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
void lrg_sprite_shatter_draw (LrgSpriteShatter *self);

G_END_DECLS
