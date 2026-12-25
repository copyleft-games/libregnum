/* lrg-air-breath.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgAirBreath.
 *
 * Purser's fractional effective dose (SFPE Handbook of Fire Protection
 * Engineering, "Assessment of Hazards to Occupants from Smoke, Toxic Gases and
 * Heat"), for a grown person at rest who breathes 25 litres a minute:
 *
 *   carbon monoxide: FED = 3.317e-5 C^1.036 RMV t / D, C in ppm, t in minutes,
 *                    RMV 25 l/min, D 30 % of the blood as carboxyhaemoglobin,
 *   hydrogen sulphide, as an irritant gas that acts fast: its own limit,
 *   too little oxygen: FED = t / exp (8.13 - 0.54 (20.9 - percent of oxygen)),
 *   carbon dioxide: it does not poison at these shares, but makes one breathe
 *                   VCO2 = exp (0.1903 x + 2.0004) / 7.1 times as deeply, which
 *                   brings in everything else that much faster; over 7 % it
 *                   puts people out by itself.
 *
 * Narcosis is the partial pressure of nitrogen against that of air at sea
 * level, which is what divers mean by an equivalent narcotic depth; oxygen
 * itself is poison over 1.6 bar (the limit of diving, NOAA).
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-air-breath.h"

#define AIR_NITROGEN  (0.79 * 101325.0)       /* Pa of nitrogen in air at sea level */
#define RMV           25.0                    /* litres a minute at rest */
#define COHB          30.0                    /* % of it that puts somebody out */
#define SULPHIDE      700.0                   /* ppm of hydrogen sulphide that does it in half an hour */
#define CHLORINE      100.0                   /* ppm, likewise */

G_DEFINE_BOXED_TYPE (LrgAirBreath, lrg_air_breath, lrg_air_breath_copy, lrg_air_breath_free)

LrgAirBreath *
lrg_air_breath_copy (const LrgAirBreath *breath)
{
	return g_memdup2 (breath, sizeof *breath);
}

void
lrg_air_breath_free (LrgAirBreath *breath)
{
	g_free (breath);
}

void
lrg_air_breath_measure (const LrgAirSample *air,
                        LrgAirBreath       *out)
{
	gdouble carbon_monoxide;
	gdouble sulphide;
	gdouble chlorine;
	gdouble oxygen;
	gdouble dose = 0.0;

	g_return_if_fail (air != NULL && out != NULL);

	memset (out, 0, sizeof *out);
	out->breathing = 1.0f;
	out->narcosis = 1.0f;
	if (!(air->pressure > 0.0) || !isfinite (air->pressure) || !(air->temperature > 0.0f))
		return;

	out->oxygen = (gfloat) lrg_air_sample_get_fraction (air, LRG_AIR_OXYGEN);
	out->carbon_dioxide = (gfloat) lrg_air_sample_get_fraction (air, LRG_AIR_CARBON_DIOXIDE);
	out->oxygen_pressure = (gdouble) out->oxygen * air->pressure;
	out->oxygen_toxic = (gfloat) (out->oxygen_pressure / 1e5);
	out->narcosis = (gfloat) (lrg_air_sample_get_fraction (air, LRG_AIR_NITROGEN) * air->pressure / AIR_NITROGEN);
	carbon_monoxide = 1e6 * lrg_air_sample_get_fraction (air, LRG_AIR_CARBON_MONOXIDE);
	sulphide = 1e6 * lrg_air_sample_get_fraction (air, LRG_AIR_HYDROGEN_SULPHIDE);
	chlorine = 1e6 * lrg_air_sample_get_fraction (air, LRG_AIR_CHLORINE);
	oxygen = 100.0 * out->oxygen;

	/* how much harder the carbon dioxide makes one breathe */
	out->breathing = (gfloat) CLAMP (exp (0.1903 * 100.0 * (gdouble) out->carbon_dioxide + 2.0004) / 7.1, 1.0, 10.0);

	/* a dose a minute, then a second */
	if (carbon_monoxide > 0.0)
		dose += 3.317e-5 * pow (carbon_monoxide, 1.036) * RMV / COHB * (gdouble) out->breathing;
	if (sulphide > 0.0)
		dose += sulphide / SULPHIDE / 30.0;
	if (chlorine > 0.0)
		dose += chlorine / CHLORINE / 30.0;
	/* too little oxygen; over 20.9 % there is nothing to add */
	if (oxygen < 20.9)
		dose += 1.0 / exp (8.13 - 0.54 * (20.9 - oxygen));
	/* and over 7 % of carbon dioxide it is the carbon dioxide itself */
	if ((gdouble) out->carbon_dioxide > 0.07)
		dose += ((gdouble) out->carbon_dioxide - 0.07) / 0.03 / 5.0;
	out->dose = MAX (dose, 0.0) / 60.0;
	if (!isfinite (out->dose))
		out->dose = 1.0;

	out->good = out->oxygen_pressure > 16000.0 && (gdouble) out->carbon_dioxide < 0.03 && out->dose < 1.0 / 3600.0
	            && out->oxygen_toxic < 1.6f;
}
