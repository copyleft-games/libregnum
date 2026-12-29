/* lrg-powered.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgPowered: what does something with current.  A lamp, a fan or a pump of a level
 * runs by itself until an appliance on its entity feeds it.
 *
 * docs/modules/electric/appliances.org
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"

G_BEGIN_DECLS

typedef struct _LrgPower LrgPower;

/**
 * LrgPower:
 * @volts: at its clamps, as a share of those it is made for
 * @share: of the watts it is made for that it takes
 * @watts: heat there is to give off, W: what it takes, less what others on the same
 *   entity have given off already
 * @speed: how fast a motor turns a fan or a pump with that, as a share of full speed
 * @light: how much light comes of it, as a share of that of a new lamp at its volts
 * @kelvin: how hot a filament is, 0 where there is none
 *
 * What an appliance gets from its circuit.
 *
 * Since: 0.42
 */
struct _LrgPower
{
	gdouble volts;
	gdouble share;
	gdouble watts;
	gdouble speed;
	gdouble light;
	gdouble kelvin;
};

/**
 * lrg_power_init:
 * @self: (out caller-allocates): the power to fill in
 * @volts: at its clamps, as a share of those it is made for
 * @watts: what it takes, W
 * @made_for: the watts it is made for
 * @kelvin: of its filament, 0 for none
 *
 * Works out the speed and the light. A fan and a pump take the cube of their speed.
 * A filament shines as a black body does at 555 nm, where the eye sees best;
 * everything else gives light by its watts.
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
void lrg_power_init (LrgPower *self,
                     gdouble   volts,
                     gdouble   watts,
                     gdouble   made_for,
                     gdouble   kelvin);

/**
 * lrg_power_get_tint:
 * @self: the power
 * @out_rgb: (out caller-allocates) (array fixed-size=3): the colour
 *
 * The colour of a filament that is dimmer or brighter than it is made for, by which
 * that of the lamp is to be multiplied. White for one at its volts and for
 * everything without a filament.
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
void lrg_power_get_tint (const LrgPower *self,
                         gfloat         *out_rgb);

#define LRG_TYPE_POWERED (lrg_powered_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_INTERFACE (LrgPowered, lrg_powered, LRG, POWERED, GObject)

/**
 * LrgPoweredInterface:
 * @set_power: takes what there is and says how many watts of it it gives off as heat;
 *   %NULL when nothing feeds it any more and it runs by itself
 *
 * For components that need current: an #LrgApplianceComponent on the same entity
 * tells them each fixed step what they get. Their properties say what they do at
 * full power and are left alone.
 *
 * Since: 0.42
 */
struct _LrgPoweredInterface
{
	GTypeInterface parent_iface;

	gdouble (*set_power) (LrgPowered     *self,
	                      const LrgPower *power);

	gpointer _reserved[3];
};

/**
 * lrg_powered_set_power:
 * @self: an #LrgPowered
 * @power: (nullable): what there is; %NULL: it runs by itself
 *
 * Returns: the watts it gives off as heat, 0 to those of @power
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_powered_set_power (LrgPowered     *self,
                               const LrgPower *power);

G_END_DECLS
