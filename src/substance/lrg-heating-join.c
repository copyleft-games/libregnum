/* lrg-heating-join.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The seams between heat and time and the other modules.  The two that know of the
 * condition of a thing (wetness, thickness) are the last two functions, and only
 * these.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-ageing-private.h"
#include "lrg-heating-join.h"
#include "../air/lrg-air-gas-private.h"

#define WATER_HEAT    (2.257e6)   /* J/kg, to boil it, as in lrg-heating.c */

gdouble
lrg_heating_join_fire (LrgHeating    *self,
                       guint          face,
                       LrgFireSystem *fire,
                       const gdouble *position,
                       gdouble        radius)
{
	const gdouble *set;
	LrgHeatFace    f;
	gdouble        there, share;

	g_return_val_if_fail (LRG_IS_HEATING (self), 0.0);
	g_return_val_if_fail (LRG_IS_FIRE_SYSTEM (fire), 0.0);
	g_return_val_if_fail (position != NULL, 0.0);
	set = _lrg_ageing_settings_get_values (_lrg_heating_get_settings (self));
	if (!(set[SET_TO_FIRE] > 0.0))
		return lrg_fire_system_sample_temperature (fire, position);
	there = lrg_fire_system_sample_temperature (fire, position);
	lrg_heating_get_face (self, face, &f);
	/* a fire is hot gas and light; a room is what it was */
	share = ageing_ramp (there, 350.0, 700.0);
	f.temperature = there;
	f.radiant = MAX (there, lrg_fire_system_get_ambient_temperature (fire));
	f.transfer = MAX (f.transfer, set[SET_FIRE_TRANSFER] * share);
	f.flame = there > 700.0;
	lrg_heating_set_face (self, face, &f);
	if (lrg_heating_is_burning (self, face, NULL) && there < set[SET_FLAME_HOT])
		lrg_fire_system_ignite (fire, position, ageing_within (radius, 0.0, 1e3), set[SET_FLAME_HOT]);
	return there;
}

/* What came out unburnt, as things the air knows: the elements are kept, and so by and
 * large is the heat it would give when it burns after all.  Of its oxygen four tenths go
 * off as water, and of the rest three parts as carbon monoxide to one of dioxide, as
 * from wood without air; that is a guess for others.  Hydrogen that is left is methane,
 * carbon that is left the tar that is seen as smoke. */
static void
unburnt (gdouble  carbon,
         gdouble  hydrogen,
         gdouble *species)
{
	const gdouble oxygen = MAX (1.0 - carbon - hydrogen, 0.0);
	const gdouble water = MIN (0.4 * oxygen / 0.8881, hydrogen / 0.1119);
	const gdouble methane = MIN ((hydrogen - 0.1119 * water) / 0.2513, carbon / 0.7487);
	const gdouble left = carbon - 0.7487 * methane;
	const gdouble air = (oxygen - 0.8881 * water) / 15.999;          /* kmol */
	/* 3 CO + CO2, or more dioxide when there is little carbon */
	const gdouble atoms = MIN (left / 12.011, 0.8 * air);
	const gdouble dioxide = ageing_within (air - atoms, 0.0, atoms);

	species[LRG_AIR_WATER_VAPOUR] = water;
	species[LRG_AIR_METHANE] = methane;
	species[LRG_AIR_CARBON_DIOXIDE] = dioxide * 44.009;
	species[LRG_AIR_CARBON_MONOXIDE] = (atoms - dioxide) * 28.010;
	species[LRG_AIR_SOOT] = MAX (1.0 - water - methane - dioxide * 44.009 - (atoms - dioxide) * 28.010, 0.0);
}

gdouble
lrg_heating_join_air (LrgHeating *self,
                      LrgAirGas  *gas,
                      guint       room,
                      gdouble     area)
{
	gdouble       species[LRG_AIR_N_SPECIES] = { 0.0 };
	gdouble       smoke[LRG_AIR_N_SPECIES] = { 0.0 };
	LrgHeatBooks  now;
	LrgHeatBooks *was;
	LrgAirSample  air;
	AirMix        mix;
	gdouble       carbon, hydrogen, joules;
	gdouble       there = 1.0;
	guint         k;

	g_return_val_if_fail (LRG_IS_HEATING (self), 0.0);
	g_return_val_if_fail (LRG_IS_AIR_GAS (gas), 0.0);
	if (!(_lrg_ageing_settings_get_values (_lrg_heating_get_settings (self))[SET_TO_AIR] > 0.0))
		return 1.0;
	area = ageing_within (area, 0.0, 1e6);
	was = _lrg_heating_get_given (self);
	lrg_heating_get_books (self, &now);

	_lrg_heating_get_gas (self, &carbon, &hydrogen);
	unburnt (carbon, hydrogen, smoke);
	species[LRG_AIR_OXYGEN] = was->oxygen - now.oxygen;
	species[LRG_AIR_CARBON_DIOXIDE] = now.carbon_dioxide - was->carbon_dioxide;
	species[LRG_AIR_CARBON_MONOXIDE] = now.carbon_monoxide - was->carbon_monoxide;
	species[LRG_AIR_WATER_VAPOUR] = now.vapour - was->vapour + now.steam - was->steam;
	species[LRG_AIR_SOOT] = now.soot - was->soot;
	/* oxide of metal is white and burns no more: no soot */
	species[LRG_AIR_TRACER] = now.oxide_smoke - was->oxide_smoke;
	for (k = 0; k < LRG_AIR_N_SPECIES; k++)
		species[k] = area * (species[k] + smoke[k] * (now.smoke - was->smoke));
	/* the heat of the flames, and what went off with gas and steam, less what went from
	 * the air into the thing: what shines on it comes from elsewhere.  Steam keeps the heat that boiling took: the air counts that of vapour
	 * from there.  What char gave by glowing the thing had itself. */
	joules = now.heat_flame - was->heat_flame + (now.heat_off - now.heat_melt) - (was->heat_off - was->heat_melt) -
	         WATER_HEAT * (now.steam - was->steam) - ((now.heat_in - now.heat_shone) - (was->heat_in - was->heat_shone));
	/* no more oxygen than there is */
	if (_lrg_air_gas_get_mix (gas, room, &mix) && species[LRG_AIR_OXYGEN] < -mix.mass[LRG_AIR_OXYGEN])
	{
		there = mix.mass[LRG_AIR_OXYGEN] / -species[LRG_AIR_OXYGEN];
		species[LRG_AIR_OXYGEN] = -mix.mass[LRG_AIR_OXYGEN];
	}
	/* heats of burning are those at 298 K */
	joules *= area;
	for (k = 0; k < LRG_AIR_N_SPECIES; k++)
		joules += species[k] * _lrg_air_species_energy (k, 298.15);
	(void) _lrg_air_gas_exchange (gas, room, (gdouble) NAN, species, joules);
	*was = now;

	if (lrg_air_gas_get_room (gas, room, &air))
		for (k = 0; k < 2; k++)
		{
			LrgHeatFace f;

			lrg_heating_get_face (self, k, &f);
			f.temperature = air.temperature;
			f.oxygen = ageing_within (lrg_air_sample_get_fraction (&air, LRG_AIR_OXYGEN) / 0.2095, 0.0, 5.0);
			lrg_heating_set_face (self, k, &f);
		}
	return there;
}

LrgLiquid *
lrg_heating_create_melt (LrgHeating *self,
                         gboolean    slag)
{
	LrgLiquid *melt;
	gdouble    melts, conducts, burns, density;
	gboolean   metal;

	g_return_val_if_fail (LRG_IS_HEATING (self), NULL);
	melts = _lrg_heating_ask_cold (self, "melting-point");
	if (!isfinite (melts))
		melts = _lrg_heating_ask_cold (self, "softening-point");
	if (!isfinite (melts) || melts < 10.0)
		return NULL;
	conducts = ageing_or (_lrg_heating_ask_cold (self, "conductivity"), 1.0);
	burns = ageing_or (_lrg_heating_ask_cold (self, "burning-heat"), 0.0);
	density = ageing_or (_lrg_heating_ask_cold (self, "density"), 1000.0);
	/* free electrons carry heat: what conducts like a metal is one */
	metal = conducts > 6.0 && burns <= 0.0;
	melt = lrg_liquid_new_preset (slag || !(metal || burns > 0.0) ? "lava" : metal ? "mercury" : "oil");
	density = ageing_or (_lrg_heating_ask_cold (self, "melt-density"), metal ? 0.90 * density : 0.85 * density);
	melt->density = (gfloat) (slag ? MIN (2800.0, 0.85 * density) : density);
	melt->temperature = (gfloat) (melts + 1.0);
	melt->viscosity = (gfloat) (slag ? 0.5 : ageing_or (_lrg_heating_ask_cold (self, "melt-viscosity"), metal ? 3e-3 : burns > 0.0 ? 200.0 : 100.0));
	melt->surface_tension = (gfloat) (slag ? 0.45 : ageing_or (_lrg_heating_ask_cold (self, "melt-tension"), metal ? 1.0 : burns > 0.0 ? 0.03 : 0.3));
	melt->viscosity_b = 0.0f;
	melt->viscosity_c = 0.0f;
	melt->expansion[0] = metal ? 1e-4f : 6e-4f;
	melt->expansion[1] = melt->expansion[2] = 0.0f;
	melt->tension_slope = metal ? -2e-4f : -6e-5f;
	melt->yield_stress = 0.0f;
	melt->boiling_point = (gfloat) (metal ? 2.5 * melts : 3.0 * melts);
	melt->heat_capacity = (gfloat) ageing_or (lrg_heating_ask (self, "heat-capacity", melts, 0.0, 0.0), 1000.0);
	melt->conductivity = (gfloat) (metal ? 0.5 * conducts : conducts);
	melt->freezing_point = (gfloat) melts;
	/* a pure metal sets at a point, others over some degrees */
	melt->freezing_range = metal && !slag ? 5.0f : 40.0f;
	melt->fusion_heat = (gfloat) ageing_or (_lrg_heating_ask_cold (self, "melting-heat"), 1e5);
	melt->emissivity = (gfloat) ageing_within (ageing_or (_lrg_heating_ask_cold (self, "emissivity"), 0.8), 0.02, 1.0);
	if (slag)
		return melt;
	/* plastic is cloudy when it is molten, wax and fat are clearer: a guess */
	if (burns > 0.0)
		melt->absorption[0] = melt->absorption[1] = melt->absorption[2] = 350.0f;
	melt->color[0] = (gfloat) ageing_within (ageing_or (_lrg_heating_ask_cold (self, "red"), 0.6), 0.0, 1.0);
	melt->color[1] = (gfloat) ageing_within (ageing_or (_lrg_heating_ask_cold (self, "green"), 0.6), 0.0, 1.0);
	melt->color[2] = (gfloat) ageing_within (ageing_or (_lrg_heating_ask_cold (self, "blue"), 0.6), 0.0, 1.0);
	return melt;
}

gdouble
lrg_heating_pour (LrgHeating         *self,
                  LrgLiquidParticles *particles,
                  guint               melt,
                  guint               slag,
                  const gfloat       *point,
                  gfloat              radius,
                  gdouble             area)
{
	gdouble *ready;
	gdouble  temperature, poured = 0.0;
	guint    k;

	g_return_val_if_fail (LRG_IS_HEATING (self), 0.0);
	g_return_val_if_fail (LRG_IS_LIQUID_PARTICLES (particles), 0.0);
	g_return_val_if_fail (point != NULL, 0.0);
	if (!(area > 0.0) || !isfinite (area) || !(_lrg_ageing_settings_get_values (_lrg_heating_get_settings (self))[SET_TO_LIQUID] > 0.0))
		return 0.0;
	ready = _lrg_heating_get_ready (self, &temperature);
	for (k = 0; k < 2; k++)
	{
		const guint      number = k == 0 ? melt : slag;
		const LrgLiquid *liquid = number < lrg_liquid_particles_get_n_liquids (particles) ? lrg_liquid_particles_get_liquid (particles, number) : NULL;
		const gdouble    drop = lrg_liquid_particles_get_particle_volume (particles);
		gdouble          mass = ready[k] * area;
		guint            tries;

		if (liquid == NULL || !(liquid->density > 0.0f))
			continue;
		/* as many balls as are needed; what a ball takes is known when it is there */
		for (tries = 0; tries < 8 && mass >= drop * liquid->density; tries++)
		{
			const gdouble room = mass / liquid->density;
			gfloat        at[3] = { point[0], point[1] - 0.8f * radius * (gfloat) tries, point[2] };
			gdouble       ball = cbrt (room * 3.0 / (4.0 * G_PI));
			gdouble       took;
			guint         n;

			ball = CLAMP (0.9 * ball, 0.6 * cbrt (drop), MAX (radius, 0.6 * cbrt (drop)));
			lrg_liquid_particles_set_added (particles, (gfloat) temperature, NULL);
			n = lrg_liquid_particles_add_ball (particles, number, at, (gfloat) ball, NULL);
			took = n * drop * liquid->density;
			mass -= took;
			poured += took;
			if (n == 0)
				break;
		}
		lrg_liquid_particles_set_added (particles, 0.0f, NULL);
		/* a ball can take a particle more than there was: that is owed */
		ready[k] = mass / area;
	}
	return poured;
}

gdouble
lrg_heating_leave (LrgHeating *self,
                   LrgAgeing  *thing)
{
	gdouble was, left;

	g_return_val_if_fail (LRG_IS_HEATING (self), 0.0);
	g_return_val_if_fail (LRG_IS_AGEING (thing), 0.0);
	was = lrg_ageing_get_thickness (thing);
	left = MIN (lrg_heating_get_sound_thickness (self), was);
	/* paint and zinc do not outlive it */
	if (lrg_heating_get_char_depth (self, 0) > 0.0 || lrg_heating_get_face_temperature (self, 0) > 650.0 || left < was)
		lrg_ageing_remove_coats (thing);
	lrg_ageing_take (thing, was - left);
	return was - left;
}

void
lrg_ageing_exchange (LrgAgeing        *self,
                     gdouble           time,
                     LrgAgeingGetFunc  get,
                     gpointer          get_data,
                     LrgAgeingSetFunc  set,
                     gpointer          set_data)
{
	gdouble crust, was;

	g_return_if_fail (LRG_IS_AGEING (self));
	if (get != NULL)
		_lrg_ageing_set_state (self, get ("wetness", get_data), get ("temperature", get_data));
	lrg_ageing_look (self, time);
	_lrg_ageing_set_state (self, NAN, NAN);
	if (set == NULL)
		return;
	was = lrg_ageing_get_new_thickness (self);
	lrg_ageing_get_mass (self, &crust, NULL);
	set ("thickness-loss", was - lrg_ageing_get_thickness (self), set_data);
	set ("crust", crust, set_data);
}
