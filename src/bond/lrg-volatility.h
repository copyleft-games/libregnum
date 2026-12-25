/* lrg-volatility.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgVolatility: what passes between a liquid and the air over it: vapour
 * pressure, evaporation, condensation, heat of boiling, how it burns; and how
 * much of a gas water takes up.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../air/lrg-air-gas.h"
#include "../liquid/lrg-liquid.h"

G_BEGIN_DECLS

typedef struct _LrgVolatility LrgVolatility;

/**
 * LrgVolatility:
 * @vapour: the #LrgAirSpecies its vapour is, or -1 when it gives none
 * @antoine: (array fixed-size=3): A, B and C of ln p = A - B / (T + C), in
 *   pascal and kelvin
 * @activity: the share of that pressure it has, for what is dissolved in it
 * @boiling_point: at 101325 Pa, K
 * @latent_heat: there, J/kg
 * @heat_capacity: of the liquid, J/(kg K)
 * @diffusivity: of the vapour in air of 298 K, m2/s
 * @mixes: whether it mixes with water
 * @heat_of_combustion: J/kg, 0 when it does not burn
 * @burn_rate: of a large pool, kg/(m2 s)
 * @burn_growth: how that grows with the width of the pool, 1/m
 * @flash_point: K, from which a spark lights it
 * @fire_point: K, at which it catches fire by itself
 * @soot: kg of smoke for a kg of it
 *
 * What a liquid gives to the air.
 *
 * Since: 0.36
 */
struct _LrgVolatility
{
	gint     vapour;
	gdouble  antoine[3];
	gdouble  activity;
	gdouble  boiling_point;
	gdouble  latent_heat;
	gdouble  heat_capacity;
	gdouble  diffusivity;
	gboolean mixes;
	gdouble  heat_of_combustion;
	gdouble  burn_rate;
	gdouble  burn_growth;
	gdouble  flash_point;
	gdouble  fire_point;
	gdouble  soot;
};

LRG_AVAILABLE_IN_ALL
GType lrg_volatility_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_VOLATILITY (lrg_volatility_get_type ())

/**
 * lrg_volatility_new_preset:
 * @name: (nullable): one of lrg_liquid_list_presets(), %NULL is water
 *
 * Returns: (transfer full) (nullable): what that liquid does, %NULL for a name
 *   that is none
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgVolatility * lrg_volatility_new_preset (const gchar *name);

/**
 * lrg_volatility_copy:
 * @self: (nullable): what to copy
 *
 * Returns: (transfer full) (nullable): a copy, for lrg_volatility_free()
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgVolatility * lrg_volatility_copy (const LrgVolatility *self);

/**
 * lrg_volatility_free:
 * @self: (nullable) (transfer full): an #LrgVolatility
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_volatility_free (LrgVolatility *self);

G_DEFINE_AUTOPTR_CLEANUP_FUNC (LrgVolatility, lrg_volatility_free)

/**
 * lrg_volatility_get_pressure:
 * @self: an #LrgVolatility
 * @temperature: K
 *
 * The pressure of its vapour over the liquid (Antoine).
 *
 * Returns: Pa, 0 when it gives none
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_volatility_get_pressure (const LrgVolatility *self,
                                     gdouble              temperature);

/**
 * lrg_volatility_get_boiling:
 * @self: an #LrgVolatility
 * @pressure: of the air on it, Pa
 *
 * Returns: K at which it boils; a very high one when it never does
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_volatility_get_boiling (const LrgVolatility *self,
                                    gdouble              pressure);

/**
 * lrg_volatility_get_latent_heat:
 * @self: an #LrgVolatility
 * @temperature: K
 *
 * What a kilogram takes to become vapour, by Kirchhoff's law from that at the
 * boiling point.
 *
 * Returns: J/kg
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_volatility_get_latent_heat (const LrgVolatility *self,
                                        gdouble              temperature);

/**
 * lrg_volatility_get_evaporation:
 * @self: an #LrgVolatility
 * @temperature: of the surface, K
 * @air: the air over it
 * @wind: m/s along the surface, 0 for still air
 * @width: of the surface, m
 *
 * How fast a level surface dries, or gains from damp air.  In still air by the
 * heavier or lighter mixture that rises or stays (Lloyd and Moran 1974), in wind
 * by Mackay and Matsugu (1973), with the drift that vapour near its boiling
 * point makes for itself (Stefan).
 *
 * Returns: kg/(m2 s), below 0 when vapour condenses
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_volatility_get_evaporation (const LrgVolatility *self,
                                        gdouble              temperature,
                                        const LrgAirSample  *air,
                                        gdouble              wind,
                                        gdouble              width);

/**
 * lrg_volatility_get_burn_rate:
 * @self: an #LrgVolatility
 * @diameter: of the pool, m
 * @oxygen: the share of it in the air, 0.21 usually
 *
 * How fast a pool burns: m (1 - exp (-k D)) (Babrauskas 1983), less with less
 * oxygen (Peatross and Beyler 1997) down to nothing at 11 %.
 *
 * Returns: kg/(m2 s)
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_volatility_get_burn_rate (const LrgVolatility *self,
                                      gdouble              diameter,
                                      gdouble              oxygen);

/**
 * lrg_liquid_bubbly_sound_speed:
 * @self: a liquid
 * @share: of its volume that is gas, 0 .. 1
 * @pressure: Pa
 *
 * How fast low notes go through liquid with bubbles in it (Wood 1930): 1482 m/s
 * without any, 20 m/s with half.
 *
 * Returns: m/s
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_liquid_bubbly_sound_speed (const LrgLiquid *self,
                                       gdouble          share,
                                       gdouble          pressure);

/**
 * lrg_air_species_get_solubility:
 * @species: a gas
 * @temperature: of the water, K
 *
 * How much of it water holds in the end, for each pascal of it in the air
 * (Henry's law, constants of Sander 2015).
 *
 * Returns: kg/(m3 Pa), 0 for what does not dissolve
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_air_species_get_solubility (LrgAirSpecies species,
                                        gdouble       temperature);

G_END_DECLS
