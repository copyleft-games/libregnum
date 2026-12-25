/* lrg-voxel-wetness.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgVoxelWetness - rain on the surfaces of a voxel world (0.36): blocks
 * that take water get darker and smoother where they stand under the open
 * sky, puddles gather on level ground and mirror the sky and what stands
 * around, and all of it dries slowly.  Give it to a renderer with
 * lrg_voxel_renderer_set_wetness().  Purely visual: nothing here changes
 * the world.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include <graylib.h>
#include "../lrg-version.h"
#include "lrg-voxel-world.h"

G_BEGIN_DECLS

#define LRG_TYPE_VOXEL_WETNESS (lrg_voxel_wetness_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgVoxelWetness, lrg_voxel_wetness, LRG, VOXEL_WETNESS, GObject)

/**
 * lrg_voxel_wetness_new:
 * @world: (not nullable): the world the rain falls on
 *
 * Creates a dry world whose blocks take no water yet
 * (lrg_voxel_wetness_set_block()).  Follows @world's signals: use it on the
 * thread that owns @world.
 *
 * Returns: (transfer full): a new #LrgVoxelWetness
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgVoxelWetness *
lrg_voxel_wetness_new (LrgVoxelWorld *world);

/**
 * lrg_voxel_wetness_get_world:
 * @self: an #LrgVoxelWetness
 *
 * Returns: (transfer none): the world
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgVoxelWorld *
lrg_voxel_wetness_get_world (LrgVoxelWetness *self);

/**
 * lrg_voxel_wetness_set_block:
 * @self: an #LrgVoxelWetness
 * @id: a block id
 * @porosity: how much water gets into it, 0 (glass, snow: it never looks
 *   wet) .. 1 (stone, asphalt)
 * @puddles: how well water stands on it, 0 (sand: it seeps away) .. 1 (a
 *   road)
 *
 * Says how a block takes water.  It belongs to the block's tiles: of two
 * blocks that share a tile, the one that takes more counts.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_wetness_set_block (LrgVoxelWetness *self,
                             guint16          id,
                             gfloat           porosity,
                             gfloat           puddles);

/**
 * lrg_voxel_wetness_get_block:
 * @self: an #LrgVoxelWetness
 * @id: a block id
 * @out_porosity: (out) (optional): how much water gets into it
 * @out_puddles: (out) (optional): how well water stands on it
 *
 * Returns: whether the block takes any water
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_voxel_wetness_get_block (LrgVoxelWetness *self,
                             guint16          id,
                             gfloat          *out_porosity,
                             gfloat          *out_puddles);

/**
 * lrg_voxel_wetness_clear_blocks:
 * @self: an #LrgVoxelWetness
 *
 * No block takes water any more.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_wetness_clear_blocks (LrgVoxelWetness *self);

/**
 * lrg_voxel_wetness_set_state:
 * @self: an #LrgVoxelWetness
 * @wetness: how wet the ground in the open is, 0 .. 1
 * @puddles: how full the puddles are, 0 .. 1
 * @rain: how hard it rains now, 0 .. 1 (rings on the puddles)
 *
 * Sets the state at once.  lrg_voxel_wetness_advance() works it out from
 * the rain instead.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_wetness_set_state (LrgVoxelWetness *self,
                             gfloat           wetness,
                             gfloat           puddles,
                             gfloat           rain);

/**
 * lrg_voxel_wetness_get_state:
 * @self: an #LrgVoxelWetness
 * @out_wetness: (out) (optional): how wet the ground in the open is
 * @out_puddles: (out) (optional): how full the puddles are
 * @out_rain: (out) (optional): how hard it rains
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_wetness_get_state (LrgVoxelWetness *self,
                             gfloat          *out_wetness,
                             gfloat          *out_puddles,
                             gfloat          *out_rain);

/**
 * lrg_voxel_wetness_set_times:
 * @self: an #LrgVoxelWetness
 * @soak: seconds of full rain until everything is wet (default 20)
 * @fill: seconds of full rain until the puddles are full (default 90)
 * @dry: seconds until a wet world is dry (default 240)
 *
 * How fast lrg_voxel_wetness_advance() goes.  Values under 0.01 count as
 * 0.01.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_wetness_set_times (LrgVoxelWetness *self,
                             gfloat           soak,
                             gfloat           fill,
                             gfloat           dry);

/**
 * lrg_voxel_wetness_advance:
 * @self: an #LrgVoxelWetness
 * @rain: how hard it rains now, 0 .. 1
 * @dt: seconds since the last call; 0 holds everything still
 *
 * Lets time go on: rain wets the ground within seconds and fills the
 * puddles over a minute or two (a drizzle never fills them), and after it
 * the ground dries first, then the puddles.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_wetness_advance (LrgVoxelWetness *self,
                           gfloat           rain,
                           gfloat           dt);

/**
 * lrg_voxel_wetness_set_sky:
 * @self: an #LrgVoxelWetness
 * @zenith: (nullable): the colour overhead, %NULL for black
 * @horizon: (nullable): the colour at the horizon
 *
 * The sky the puddles mirror.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_wetness_set_sky (LrgVoxelWetness *self,
                           const GrlColor  *zenith,
                           const GrlColor  *horizon);

/**
 * lrg_voxel_wetness_set_ripples:
 * @self: an #LrgVoxelWetness
 * @ripples: whether rain makes rings on the puddles (default %TRUE)
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_wetness_set_ripples (LrgVoxelWetness *self,
                               gboolean         ripples);

/**
 * lrg_voxel_wetness_get_ripples:
 * @self: an #LrgVoxelWetness
 *
 * Returns: whether rain makes rings on the puddles
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_voxel_wetness_get_ripples (LrgVoxelWetness *self);

/**
 * lrg_voxel_wetness_set_reflections:
 * @self: an #LrgVoxelWetness
 * @reflections: whether puddles mirror the blocks around them (default
 *   %TRUE), or only the sky
 *
 * The blocks are found in the map of columns, so houses and trees show as
 * their outline in the colour of their topmost block.  Costs up to 48
 * texture reads for a pixel of a puddle.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_wetness_set_reflections (LrgVoxelWetness *self,
                                   gboolean         reflections);

/**
 * lrg_voxel_wetness_get_reflections:
 * @self: an #LrgVoxelWetness
 *
 * Returns: whether puddles mirror the blocks around them
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_voxel_wetness_get_reflections (LrgVoxelWetness *self);

/**
 * lrg_voxel_wetness_set_budget:
 * @self: an #LrgVoxelWetness
 * @columns: chunk columns looked at in one update at most (default 2, at
 *   least 1)
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_wetness_set_budget (LrgVoxelWetness *self,
                              guint            columns);

/**
 * lrg_voxel_wetness_update:
 * @self: an #LrgVoxelWetness
 * @eye_x: the eye, world units
 * @eye_y: the eye, world units
 * @eye_z: the eye, world units
 *
 * Keeps the map of what stands under the open sky up to date: 256 x 256
 * columns around the eye, the nearest first, a few chunks at a time.  What
 * changes in the world is looked at again.  Call it once a frame; while the
 * world is dry it does nothing.
 *
 * Returns: chunk columns still waiting
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
guint
lrg_voxel_wetness_update (LrgVoxelWetness *self,
                          gdouble          eye_x,
                          gdouble          eye_y,
                          gdouble          eye_z);

/**
 * lrg_voxel_wetness_get_cover:
 * @self: an #LrgVoxelWetness
 * @x: voxel X
 * @z: voxel Z
 * @out_height: (out) (optional): the voxel Y rain falls down to
 *
 * What the map holds for a column: the top of its uppermost block that
 * stops rain.  Fences, posts and plants let it through; leaves, glass and
 * water stop it.
 *
 * Returns: %FALSE when the column has not been looked at
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_voxel_wetness_get_cover (LrgVoxelWetness *self,
                             gint             x,
                             gint             z,
                             gfloat          *out_height);

G_END_DECLS
