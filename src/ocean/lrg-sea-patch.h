/* lrg-sea-patch.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgSeaPatch: the waves that things make themselves, in a square of water that
 * goes along with the player: wakes of boats, rings of what falls in, what a
 * raft sends back.  They are added to the waves of an #LrgSea that pass through,
 * so there is no edge where one becomes the other, and they leave the square
 * without coming back.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"

G_BEGIN_DECLS

#define LRG_TYPE_SEA_PATCH (lrg_sea_patch_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgSeaPatch, lrg_sea_patch, LRG, SEA_PATCH, GObject)

/**
 * lrg_sea_patch_new:
 * @n_cells: cells a side: 64, 128, 256 or 512; others are rounded up
 * @cell: metres a cell
 *
 * Still water around the origin.  A fifth of the width at each side takes waves
 * out: of rings as long as an eighth of the square 1 % comes back, of longer
 * ones more.
 *
 * Returns: (transfer full): a new #LrgSeaPatch
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgSeaPatch * lrg_sea_patch_new (guint  n_cells,
                                 gfloat cell);

/**
 * lrg_sea_patch_get_n_cells:
 * @self: an #LrgSeaPatch
 *
 * Returns: cells a side
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
guint lrg_sea_patch_get_n_cells (LrgSeaPatch *self);

/**
 * lrg_sea_patch_get_cell_size:
 * @self: an #LrgSeaPatch
 *
 * Returns: metres
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gfloat lrg_sea_patch_get_cell_size (LrgSeaPatch *self);

/**
 * lrg_sea_patch_set_water:
 * @self: an #LrgSeaPatch
 * @depth: metres to the ground
 * @density: kg/m3
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_sea_patch_set_water (LrgSeaPatch *self,
                              gfloat       depth,
                              gfloat       density);

/**
 * lrg_sea_patch_set_current:
 * @self: an #LrgSeaPatch
 * @x: m/s
 * @z: m/s
 *
 * What carries the waves along.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_sea_patch_set_current (LrgSeaPatch *self,
                                gfloat       x,
                                gfloat       z);

/**
 * lrg_sea_patch_move_to:
 * @self: an #LrgSeaPatch
 * @x: world x
 * @z: world z
 *
 * Puts the middle of the square there.  Waves stay where they are.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_sea_patch_move_to (LrgSeaPatch *self,
                            gdouble      x,
                            gdouble      z);

/**
 * lrg_sea_patch_get_corner:
 * @self: an #LrgSeaPatch
 * @out_x: (out): world x of the middle of the first cell
 * @out_z: (out): world z of it
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_sea_patch_get_corner (LrgSeaPatch *self,
                               gdouble     *out_x,
                               gdouble     *out_z);

/**
 * lrg_sea_patch_hold:
 * @self: an #LrgSeaPatch
 * @key: which body
 * @x: world x of the middle of what is under water of it
 * @z: world z
 * @half_length: metres along @heading
 * @half_width: metres across it
 * @heading: radians from x towards z
 * @volume: m3 it displaces; 0 takes it away
 *
 * A body that floats in the water: it presses the surface down by what it
 * displaces, and when it moves or bobs that makes waves.  It stays until it is
 * told again.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_sea_patch_hold (LrgSeaPatch *self,
                         guint64      key,
                         gdouble      x,
                         gdouble      z,
                         gfloat       half_length,
                         gfloat       half_width,
                         gfloat       heading,
                         gfloat       volume);

/**
 * lrg_sea_patch_push:
 * @self: an #LrgSeaPatch
 * @x: world x
 * @z: world z
 * @radius: metres
 * @impulse: N s given to the water, downwards
 * @volume: m3 of water that come up there; negative ones go
 *
 * Something that happens at once: a blow, a splash.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_sea_patch_push (LrgSeaPatch *self,
                         gdouble      x,
                         gdouble      z,
                         gfloat       radius,
                         gfloat       impulse,
                         gfloat       volume);

/**
 * lrg_sea_patch_advance:
 * @self: an #LrgSeaPatch
 * @dt: seconds
 *
 * Moves the waves on, in steps of a 60th of a second.  What is left over waits
 * for the next call; a pause of more than a quarter of a second is cut short.
 *
 * Returns: how many steps it took
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
guint lrg_sea_patch_advance (LrgSeaPatch *self,
                             gdouble      dt);

/**
 * lrg_sea_patch_sample:
 * @self: an #LrgSeaPatch
 * @x: world x
 * @z: world z
 * @deep: metres below the surface
 * @out_height: (out) (optional): what the surface is raised by there
 * @out_felt: (out) (optional): the same as pressure tells it: under a body that
 *   lies still this is 0, though the surface is pressed down
 * @out_velocity: (out caller-allocates) (array fixed-size=3) (optional): m/s, less
 *   the deeper
 *
 * Returns: %FALSE outside the square
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_sea_patch_sample (LrgSeaPatch *self,
                               gdouble      x,
                               gdouble      z,
                               gfloat       deep,
                               gfloat      *out_height,
                               gfloat      *out_felt,
                               gfloat      *out_velocity);

/**
 * lrg_sea_patch_get_heights:
 * @self: an #LrgSeaPatch
 * @out_n: (out) (optional): how many numbers
 *
 * Returns: (transfer none) (array length=out_n): what the surface is raised by in
 *   each cell, rows along x; good until the next step
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
const gfloat * lrg_sea_patch_get_heights (LrgSeaPatch *self,
                                          gsize       *out_n);

/**
 * lrg_sea_patch_get_energy:
 * @self: an #LrgSeaPatch
 *
 * Returns: of the waves in the square, joules
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_sea_patch_get_energy (LrgSeaPatch *self);

/**
 * lrg_sea_patch_is_calm:
 * @self: an #LrgSeaPatch
 *
 * Returns: %TRUE when nothing is in it and no wave is higher than a tenth of a
 *   millimetre; such a square costs nothing
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_sea_patch_is_calm (LrgSeaPatch *self);

G_END_DECLS
