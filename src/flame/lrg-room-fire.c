/* lrg-room-fire.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../air/lrg-air-flow-private.h"
#include "../air/lrg-air-gas.h"
#include "../air/lrg-air-layers.h"
#include "lrg-burn.h"
#include "lrg-room-fire-private.h"

/* J/kg of carbon monoxide and of methane (NIST Chemistry WebBook) */
#define HEAT_CO  (10.1e6)
#define HEAT_CH4 (50.0e6)
/* what air has of oxygen, by weight, and with how much of it flames go out (13 % by volume) */
#define OXYGEN_ALL  (0.2314)
#define OXYGEN_LAST (0.145)

gboolean
_lrg_room_fire_find (LrgAirFlow   *flow,
                     const gfloat *at,
                     gboolean      coarse,
                     gfloat       *out_near,
                     LrgAirSample *out_air)
{
	guint k;

	for (k = 0; k < 7; k++)
	{
		memcpy (out_near, at, 3u * sizeof *out_near);
		if (k > 0)
			out_near[(k - 1u) / 2u] += k & 1u ? 0.6f : -0.6f;
		if ((coarse ? _lrg_air_flow_sample_coarse (flow, out_near, out_air) : lrg_air_flow_sample (flow, out_near, out_air)) && !out_air->outside && out_air->room != 0)
			return TRUE;
	}
	return FALSE;
}

gdouble
_lrg_room_fire_burn (LrgAirFlow   *flow,
                     const gfloat *at,
                     gdouble       joules,
                     gdouble       soot,
                     gboolean      gassy)
{
	LrgAirSample  air;
	LrgAirLayers *layers;
	LrgAirGas    *gas;
	gfloat        near[3];
	gboolean      rich = FALSE;
	gdouble       got, rest;

	if (!(joules > 0.0) || !_lrg_room_fire_find (flow, at, gassy, near, &air))
		return 1.0;
	gas = lrg_air_flow_get_gas (flow);
	layers = lrg_air_flow_get_layers (flow);
	got = layers != NULL ? lrg_air_layers_burn (layers, air.room, (gdouble) near[1], joules, soot) : lrg_air_gas_burn (gas, air.room, joules, soot);
	rest = joules - got;
	if (gassy && rest > 0.0)
	{
		/* half of the heat that is left as each of the two: about what smoke of starved wood
		 * fires has in it (SFPE Handbook, compartment fires: 2 to 5 % CO, 1 to 2 % of CH4) */
		const LrgAirSpecies what[2] = { LRG_AIR_CARBON_MONOXIDE, LRG_AIR_METHANE };
		const gdouble       kg[2] = { 0.5 * rest / HEAT_CO, 0.5 * rest / HEAT_CH4 };
		const gdouble       kelvin = MAX ((gdouble) air.temperature, 500.0);
		guint               i;

		for (i = 0; i < 2; i++)
		{
			if (layers != NULL)
				(void) lrg_air_layers_release (layers, air.room, (gdouble) near[1], what[i], kg[i], kelvin);
			else
				(void) lrg_air_gas_release (gas, air.room, what[i], kg[i], kelvin);
		}
	}
	if (lrg_air_sample_get_flammability (&air, &rich) >= 1.0 && !rich)
	{
		if (layers != NULL)
			(void) lrg_air_layers_ignite (layers, air.room, (gdouble) near[1]);
		else
			(void) lrg_air_gas_ignite (gas, air.room);
	}
	return got / joules;
}

gboolean
_lrg_room_fire_release (LrgAirFlow   *flow,
                        const gfloat *at,
                        LrgAirSpecies what,
                        gdouble       kg,
                        gdouble       kelvin)
{
	LrgAirSample  air;
	LrgAirLayers *layers;
	gfloat        near[3];

	if (!_lrg_room_fire_find (flow, at, TRUE, near, &air))
		return FALSE;
	layers = lrg_air_flow_get_layers (flow);
	if (layers != NULL)
		(void) lrg_air_layers_release (layers, air.room, (gdouble) near[1], what, kg, kelvin);
	else
		(void) lrg_air_gas_release (lrg_air_flow_get_gas (flow), air.room, what, kg, kelvin);
	return TRUE;
}

gdouble
_lrg_room_fire_ask (LrgAirFlow   *flow,
                    const gfloat *at)
{
	LrgAirSample air;
	gfloat       near[3];

	if (!_lrg_room_fire_find (flow, at, TRUE, near, &air) || !(air.density > 0.0f))
		return 1.0;
	return CLAMP (((gdouble) (air.content[LRG_AIR_OXYGEN] / air.density) - OXYGEN_LAST) / (OXYGEN_ALL - OXYGEN_LAST), 0.0, 1.0);
}

gdouble
_lrg_room_fire_get_flux (LrgAirFlow   *flow,
                         const gfloat *at)
{
	LrgAirSample  air;
	LrgAirLayers *layers;
	gfloat        near[3];
	gdouble       sum = 0.0, seen = 1.0;
	guint         n, i;

	if (!_lrg_room_fire_find (flow, at, TRUE, near, &air))
		return 0.0;
	layers = lrg_air_flow_get_layers (flow);
	/* a room without layers is as hot everywhere: some 2 m of it are over most things */
	if (layers == NULL)
		return lrg_burn_get_layer_flux ((gdouble) air.temperature, 2.0, (gdouble) air.content[LRG_AIR_SOOT]);
	n = lrg_air_layers_get_n_layers (layers, air.room);
	for (i = 0; i < n; i++)
	{
		LrgAirSample layer;
		gdouble      low, high, soot, depth;

		if (!lrg_air_layers_get_layer (layers, air.room, i, &layer, &low, &high, NULL) || high <= (gdouble) near[1])
			continue;
		depth = high - MAX (low, (gdouble) near[1]);
		soot = (gdouble) layer.content[LRG_AIR_SOOT];
		/* each one through those below it */
		sum += seen * lrg_burn_get_layer_flux ((gdouble) layer.temperature, depth, soot);
		seen *= lrg_burn_get_layer_share (depth, soot);
	}
	return sum;
}
