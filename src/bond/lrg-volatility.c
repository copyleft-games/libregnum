/* lrg-volatility.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../air/lrg-air-gas-private.h"
#include "lrg-volatility.h"

#define GAS_CONSTANT 8314.462618   /* J/(kmol K) */
#define LN10         2.302585093
#define NEVER        1e5           /* K */

G_DEFINE_BOXED_TYPE (LrgVolatility, lrg_volatility, lrg_volatility_copy, lrg_volatility_free)

/* Bar and log10, as tables have them. */
#define ANTOINE(a, b, c) { ((a) + 5.0) * LN10, (b) * LN10, (c) }

/* Water: put through 20, 99.97 and 180 degrees C of the steam tables (IAPWS), and
 * within 1.4 % of them from 0 to 200.  Ethanol: Ambrose and Sprake 1970 (NIST).
 * Petrol: EPA AP-42, table 7.1-2, Reid 10 psi: ln psi = 11.724 - 5237.3 / Rankine.
 * Pools: Babrauskas, Fire Technology 19 (1983); crude oil in the middle of his
 * range, 0.055 mm/s in fires of 6 to 15 m (NISTIR 5266).  Cooking oil burns like his
 * transformer oil, with 37 MJ/kg. */
static const struct
{
	const gchar  *name;
	LrgVolatility v;
} table[] = {
	{ "water", { LRG_AIR_WATER_VAPOUR, ANTOINE (5.08130, 1664.740, -45.1342), 1.0, 0, 0, 0, 2.55e-5, TRUE, 0, 0, 0, 0, 0, 0 } },
	{ "sea-water", { LRG_AIR_WATER_VAPOUR, ANTOINE (5.08130, 1664.740, -45.1342), 0.98, 0, 0, 0, 2.55e-5, TRUE, 0, 0, 0, 0, 0, 0 } },
	{ "honey", { LRG_AIR_WATER_VAPOUR, ANTOINE (5.08130, 1664.740, -45.1342), 0.60, 0, 0, 0, 2.55e-5, TRUE, 0, 0, 0, 0, 0, 0 } },
	{ "glycerol", { -1, { 0 }, 1.0, 0, 0, 0, 0, TRUE, 0, 0, 0, 0, 0, 0 } },
	{ "oil", { -1, { 0 }, 1.0, 0, 0, 0, 0, FALSE, 37.0e6, 0.039, 0.7, 588.0, 633.0, 0.05 } },
	{ "petrol", { LRG_AIR_PETROL_VAPOUR, { 11.724 + 8.838627, 5237.3 / 1.8, 0.0 }, 1.0, 0, 0, 0, 0.9e-5, FALSE, 43.7e6, 0.055, 2.1, 230.0, 553.0, 0.04 } },
	{ "ethanol", { LRG_AIR_ETHANOL_VAPOUR, ANTOINE (5.24677, 1598.673, -46.424), 1.0, 0, 0, 0, 1.2e-5, TRUE, 26.8e6, 0.015, 100.0, 286.0, 636.0, 0.008 } },
	{ "milk", { LRG_AIR_WATER_VAPOUR, ANTOINE (5.08130, 1664.740, -45.1342), 0.99, 0, 0, 0, 2.55e-5, TRUE, 0, 0, 0, 0, 0, 0 } },
	{ "blood", { LRG_AIR_WATER_VAPOUR, ANTOINE (5.08130, 1664.740, -45.1342), 0.99, 0, 0, 0, 2.55e-5, TRUE, 0, 0, 0, 0, 0, 0 } },
	{ "mercury", { -1, { 0 }, 1.0, 0, 0, 0, 0, FALSE, 0, 0, 0, 0, 0, 0 } },
	{ "lava", { -1, { 0 }, 1.0, 0, 0, 0, 0, FALSE, 0, 0, 0, 0, 0, 0 } },
	{ "crude-oil", { -1, { 0 }, 1.0, 0, 0, 0, 0, FALSE, 42.6e6, 0.045, 2.8, 290.0, 500.0, 0.10 } },
	/* its water by Raoult: 0.76 of the molecules when half of the volume is glycol; it boils
	 * at 108 degrees with that, as the tables have it */
	{ "coolant", { LRG_AIR_WATER_VAPOUR, ANTOINE (5.08130, 1664.740, -45.1342), 0.76, 0, 0, 0, 2.55e-5, TRUE, 0, 0, 0, 0, 0, 0 } },
	/* pools as his transformer oil and his kerosene; EN 590 has the flash point at 55 degrees */
	{ "engine-oil", { -1, { 0 }, 1.0, 0, 0, 0, 0, FALSE, 46.4e6, 0.039, 0.7, 500.0, 633.0, 0.05 } },
	{ "diesel", { -1, { 0 }, 1.0, 0, 0, 0, 0, FALSE, 43.2e6, 0.039, 3.5, 328.0, 483.0, 0.042 } }
};

LrgVolatility *
lrg_volatility_new_preset (const gchar *name)
{
	guint i;

	if (name == NULL)
		name = "water";
	for (i = 0; i < G_N_ELEMENTS (table); i++)
	{
		g_autoptr(LrgLiquid) liquid = NULL;
		LrgVolatility       *self;

		if (strcmp (table[i].name, name) != 0)
			continue;
		liquid = lrg_liquid_new_preset (name);
		self = lrg_volatility_copy (&table[i].v);
		self->heat_capacity = liquid->heat_capacity;
		self->latent_heat = liquid->latent_heat;
		self->boiling_point = self->vapour >= 0 ? lrg_volatility_get_boiling (self, 101325.0) : liquid->boiling_point;
		return self;
	}
	return NULL;
}

LrgVolatility *
lrg_volatility_copy (const LrgVolatility *self)
{
	return g_memdup2 (self, sizeof *self);
}

void
lrg_volatility_free (LrgVolatility *self)
{
	g_free (self);
}

gdouble
lrg_volatility_get_pressure (const LrgVolatility *self,
                             gdouble              temperature)
{
	g_return_val_if_fail (self != NULL, 0.0);

	/* the formula has a pole, and before that there is no vapour */
	if (self->vapour < 0 || !(temperature > 100.0))
		return 0.0;
	temperature = MIN (temperature, 1500.0);
	return self->activity * exp (self->antoine[0] - self->antoine[1] / (temperature + self->antoine[2]));
}

gdouble
lrg_volatility_get_boiling (const LrgVolatility *self,
                            gdouble              pressure)
{
	gdouble below;

	g_return_val_if_fail (self != NULL, NEVER);

	if (self->vapour < 0 || self->activity <= 0.0)
		return NEVER;
	if (!(pressure > 1.0))
		pressure = 1.0;
	below = self->antoine[0] - log (pressure / self->activity);
	return below > 0.0 ? CLAMP (self->antoine[1] / below - self->antoine[2], 100.0, NEVER) : NEVER;
}

gdouble
lrg_volatility_get_latent_heat (const LrgVolatility *self,
                                gdouble              temperature)
{
	gdouble heat;

	g_return_val_if_fail (self != NULL, 0.0);

	if (self->vapour < 0)
		return self->latent_heat;
	heat = self->latent_heat + _lrg_air_species_enthalpy (self->vapour, temperature)
	       - _lrg_air_species_enthalpy (self->vapour, self->boiling_point)
	       - self->heat_capacity * (temperature - self->boiling_point);
	/* at the critical point there is no difference any more */
	return MAX (heat, 0.01 * self->latent_heat);
}

gdouble
lrg_volatility_get_evaporation (const LrgVolatility *self,
                                gdouble              temperature,
                                const LrgAirSample  *air,
                                gdouble              wind,
                                gdouble              width)
{
	gdouble film;
	gdouble spread;
	gdouble nu;
	gdouble molar;
	gdouble mean = 0.0;
	gdouble at_surface;
	gdouble in_air;
	gdouble lift;
	gdouble rayleigh;
	gdouble still;
	gdouble blown;
	gdouble both;
	guint   i;

	g_return_val_if_fail (self != NULL && air != NULL, 0.0);

	if (self->vapour < 0 || !(air->pressure > 1.0) || !(air->temperature > 0.0f) || !(temperature > 100.0) || !(width > 0.0))
		return 0.0;
	width = CLAMP (width, 0.005, 1e4);
	wind = wind > 0.0 ? MIN (wind, 100.0) : 0.0;
	molar = _lrg_air_species_molar (self->vapour);
	at_surface = MIN (lrg_volatility_get_pressure (self, temperature) / air->pressure, 0.98);
	in_air = MIN (lrg_air_sample_get_fraction (air, self->vapour), 0.98);
	film = 0.5 * (temperature + air->temperature);
	/* both grow with the temperature and shrink with the pressure */
	spread = self->diffusivity * pow (film / 298.15, 1.75) * 101325.0 / air->pressure;
	nu = 1.56e-5 * pow (film / 298.15, 1.7) * 101325.0 / air->pressure;
	for (i = 0; i < LRG_AIR_N_SPECIES; i++)
		mean += lrg_air_sample_get_fraction (air, i) * _lrg_air_species_molar (i);
	/* how much lighter the air at the surface is, by its vapour and its warmth */
	lift = 1.0 - (mean + (at_surface - in_air) * (molar - mean)) / mean * air->temperature / temperature;
	rayleigh = 9.81 * fabs (lift) * pow (0.25 * width, 3.0) / (nu * spread);
	/* a wide surface: 0.25 of its width is the area by the rim */
	if (lift > 0.0)
		still = rayleigh > 1e7 ? 0.15 * cbrt (rayleigh) : MAX (0.54 * pow (rayleigh, 0.25), 1.0);
	else
		still = MAX (0.27 * pow (rayleigh, 0.25), 1.0);
	still *= spread / (0.25 * width);
	blown = 0.0048 * pow (wind, 7.0 / 9.0) * pow (width, -1.0 / 9.0) * pow (nu / spread, -2.0 / 3.0);
	both = cbrt (still * still * still + blown * blown * blown);
	return both * molar * air->pressure / (GAS_CONSTANT * film) * log ((1.0 - in_air) / (1.0 - at_surface));
}

gdouble
lrg_volatility_get_burn_rate (const LrgVolatility *self,
                              gdouble              diameter,
                              gdouble              oxygen)
{
	g_return_val_if_fail (self != NULL, 0.0);

	if (self->heat_of_combustion <= 0.0 || !(diameter > 0.0) || !(oxygen > 0.11))
		return 0.0;
	/* 1 in ordinary air, which is a little humid, 0 at 11 % */
	return self->burn_rate * (1.0 - exp (-self->burn_growth * diameter)) * CLAMP ((oxygen - 0.11) / 0.097, 0.0, 1.0);
}

gdouble
lrg_liquid_bubbly_sound_speed (const LrgLiquid *self,
                               gdouble          share,
                               gdouble          pressure)
{
	gdouble soft;
	gdouble heavy;

	g_return_val_if_fail (self != NULL, 0.0);

	share = CLAMP (share, 0.0, 1.0);
	pressure = MAX (pressure, 1.0);
	soft = share / (1.4 * pressure) + (1.0 - share) / ((gdouble) self->density * self->sound_speed * self->sound_speed);
	heavy = (1.0 - share) * self->density + share * 1.2 * pressure / 101325.0;
	return 1.0 / sqrt (soft * heavy);
}

gdouble
lrg_air_species_get_solubility (LrgAirSpecies species,
                                gdouble       temperature)
{
	/* mol/(m3 Pa) at 298.15 K, and d ln H / d (1/T) in K; oxygen between Sander's 1.2 and
	 * 1.3, so that it is 8.3 g/m3 under air as tables for fresh water have it */
	static const gdouble henry[LRG_AIR_N_SPECIES][2] = {
		{ 6.4e-6, 1300.0 }, { 1.26e-5, 1500.0 }, { 3.3e-4, 2400.0 }, { 0.0, 0.0 },   { 9.7e-6, 1300.0 },
		{ 1.4e-5, 1600.0 }, { 1.5e-5, 2700.0 }, { 1.0e-3, 2100.0 }, { 9.2e-4, 2000.0 }, { 3.8e-6, 92.0 },
		{ 0.0, 0.0 },       { 0.0, 0.0 },       { 0.0, 0.0 },       { 0.0, 0.0 }
	};

	g_return_val_if_fail ((guint) species < LRG_AIR_N_SPECIES, 0.0);

	if (!(temperature > 0.0))
		return 0.0;
	temperature = CLAMP (temperature, 250.0, 500.0);
	return henry[species][0] * exp (henry[species][1] * (1.0 / temperature - 1.0 / 298.15)) * _lrg_air_species_molar (species) * 1e-3;
}
