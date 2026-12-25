/* lrg-sounding-plate.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgSoundingPlate: what is heard of a joint or a strap is mostly what it is
 * fastened to: the wall of a crate, a deck, a board.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../air/lrg-air-pulse.h"
#include "lrg-stuff.h"

G_BEGIN_DECLS

/**
 * LrgSoundingPlate:
 * @width: m
 * @height: m
 * @thickness: m
 * @density: kg/m3
 * @stiffness: Pa
 * @damping: loss factor, that of its joints with it
 * @at_x: where the force acts, by its width, 0 to 1
 * @at_y: and by its height
 *
 * A plate held at its edges.
 *
 * Since: 0.36
 */
typedef struct
{
	gdouble width;
	gdouble height;
	gdouble thickness;
	gdouble density;
	gdouble stiffness;
	gdouble damping;
	gdouble at_x;
	gdouble at_y;
} LrgSoundingPlate;

LRG_AVAILABLE_IN_ALL
GType lrg_sounding_plate_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_SOUNDING_PLATE (lrg_sounding_plate_get_type ())

/**
 * lrg_sounding_plate_init:
 * @self: (out caller-allocates): an #LrgSoundingPlate
 * @stuff: (nullable): what it is made of; %NULL: a board of softwood
 * @width: m
 * @height: m
 * @thickness: m
 *
 * Fills one in, with the force at a third of its width and height.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_sounding_plate_init (LrgSoundingPlate *self,
                              const LrgStuff   *stuff,
                              gdouble           width,
                              gdouble           height,
                              gdouble           thickness);

/**
 * lrg_sounding_plate_copy:
 * @self: an #LrgSoundingPlate
 *
 * Returns: (transfer full): a copy
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgSoundingPlate * lrg_sounding_plate_copy (const LrgSoundingPlate *self);

/**
 * lrg_sounding_plate_free:
 * @self: (nullable): an #LrgSoundingPlate
 *
 * Frees a copy.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_sounding_plate_free (LrgSoundingPlate *self);

G_DEFINE_AUTOPTR_CLEANUP_FUNC (LrgSoundingPlate, lrg_sounding_plate_free)

/**
 * lrg_sounding_plate_get_note:
 * @self: an #LrgSoundingPlate
 * @m: half waves along its width, from 1
 * @n: half waves along its height, from 1
 *
 * Returns: Hz of one of its notes
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_sounding_plate_get_note (const LrgSoundingPlate *self,
                                     guint                   m,
                                     guint                   n);

/**
 * lrg_sounding_plate_strike:
 * @self: an #LrgSoundingPlate
 * @force: (array length=n_force): newtons at %LRG_AIR_PULSE_RATE
 * @n_force: how many
 * @position: (array fixed-size=3): where
 * @time: when the force begins, in s
 *
 * What is heard when a force acts on it, the last of which stays on: the modes of a thin plate (Leissa
 * 1969) sound as well as Wallace (1972) has it for each.
 *
 * Returns: (transfer full): the sound, until it has died away or for 2 s
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgAirPulse * lrg_sounding_plate_strike (const LrgSoundingPlate *self,
                                         const gfloat           *force,
                                         guint                   n_force,
                                         const gfloat           *position,
                                         gdouble                 time);

G_END_DECLS
