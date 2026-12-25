/* lrg-heating-join.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * A heated thing and the world, each on request: the fire that heats it and that it
 * lights, the air that it breathes and fills with smoke, the liquid that runs off it,
 * and the thing that has been through all this and grows old.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../air/lrg-air-gas.h"
#include "../destruction/lrg-fire-system.h"
#include "../liquid/lrg-liquid.h"
#include "../liquid/lrg-liquid-particles.h"
#include "lrg-ageing.h"
#include "lrg-heating.h"

G_BEGIN_DECLS

/**
 * lrg_heating_join_fire:
 * @self: an #LrgHeating
 * @face: 0 or 1
 * @fire: a fire
 * @position: (array fixed-size=3): where the face is, in the world
 * @radius: how large it is, in metres
 *
 * Before each lrg_heating_advance(): the face is in the gas and before the glow of
 * the fire there; and when it has flames of its own the fire goes on from it.  What
 * else was set for the face stays.
 *
 * Returns: the temperature of the fire there, in kelvin
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_heating_join_fire (LrgHeating    *self,
                               guint          face,
                               LrgFireSystem *fire,
                               const gdouble *position,
                               gdouble        radius);

/**
 * lrg_heating_join_air:
 * @self: an #LrgHeating
 * @gas: the air of a level
 * @room: the room it stands in
 * @area: of the thing: square metres of a plate, metres of a bar, 1 for a ball
 *
 * After each lrg_heating_advance(): the room gets the heat of its flames, its steam,
 * its smoke and soot since the last time, and loses the heat and the oxygen that the
 * thing took; and the thing has the air of the room at its faces.  The room gains to
 * the gram what the thing lost.  Tar and gas that did not burn are entered as soot,
 * methane, carbon monoxide and dioxide and water, by the elements in them, and can burn
 * there.  The white smoke of a metal is %LRG_AIR_TRACER.  What shines on the thing or is shone away by it is not the heat of the air:
 * it is in #LrgHeatBooks.heat_shone.
 *
 * Returns: how much of the oxygen it took was there, 0 to 1
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_heating_join_air (LrgHeating *self,
                              LrgAirGas  *gas,
                              guint       room,
                              gdouble     area);

/**
 * lrg_heating_create_melt:
 * @self: an #LrgHeating
 * @slag: whether the slag of it is wanted, not the clean melt
 *
 * What it becomes when it melts, as a liquid that sets again: from "melt-density",
 * "melt-viscosity", "melt-tension", "melting-point" and "melting-heat", and guesses
 * from the solid for what is not known.  Slag is a rock that weighs 2800 kg/m3 at most,
 * and less than the melt, so it floats.
 *
 * Returns: (transfer full) (nullable): the liquid, %NULL for what does not melt
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
LrgLiquid * lrg_heating_create_melt (LrgHeating *self,
                                     gboolean    slag);

/**
 * lrg_heating_pour:
 * @self: an #LrgHeating
 * @particles: where it goes
 * @melt: the number of its melt there (lrg_liquid_particles_add_liquid())
 * @slag: the number of its slag, or that of the melt when they stay together
 * @point: (array fixed-size=3): the lip it runs off
 * @radius: of the lip in metres
 * @area: of the thing, as for lrg_heating_join_air()
 *
 * After each lrg_heating_advance(): what has run off falls from @point as drops, as
 * warm as it was.  What is less than a particle waits.
 *
 * Returns: kg that were poured
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_heating_pour (LrgHeating         *self,
                          LrgLiquidParticles *particles,
                          guint               melt,
                          guint               slag,
                          const gfloat       *point,
                          gfloat              radius,
                          gdouble             area);

/**
 * lrg_heating_leave:
 * @self: an #LrgHeating of a plate
 * @thing: the thing whose thickness it had in the beginning
 *
 * After a fire: @thing loses what has charred, melted off and burnt, and goes on
 * getting older as thin as that.  Call it once.
 *
 * Returns: metres that are gone
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_heating_leave (LrgHeating *self,
                           LrgAgeing  *thing);

/**
 * LrgAgeingGetFunc:
 * @name: "wetness" (kg/kg) or "temperature" (K)
 * @user_data: data for it
 *
 * Returns: what the condition of a thing has of it, %NAN when it does not know
 *
 * Since: 0.38
 */
typedef gdouble (*LrgAgeingGetFunc) (const gchar *name,
                                     gpointer     user_data);

/**
 * LrgAgeingSetFunc:
 * @name: "thickness-loss" (m) or "crust" (kg/m2)
 * @value: since the thing was new
 * @user_data: data for it
 *
 * Tells the condition of a thing.
 *
 * Since: 0.38
 */
typedef void (*LrgAgeingSetFunc) (const gchar *name,
                                  gdouble      value,
                                  gpointer     user_data);

/**
 * lrg_ageing_exchange:
 * @self: an #LrgAgeing
 * @time: seconds since the first of January of the year 0
 * @get: (nullable) (scope call) (closure get_data): asks what the thing is like
 * @get_data: (nullable): data for @get
 * @set: (nullable) (scope call) (closure set_data): is told what became of it
 * @set_data: (nullable): data for @set
 *
 * lrg_ageing_look() for a thing that has a condition of its own, which knows better
 * than the climate how wet and warm it is: that counts for the time since the last
 * look.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_ageing_exchange (LrgAgeing        *self,
                          gdouble           time,
                          LrgAgeingGetFunc  get,
                          gpointer          get_data,
                          LrgAgeingSetFunc  set,
                          gpointer          set_data);

G_END_DECLS
