/* lrg-car-exhaust.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Fuel is taken as CH1.85, which is close enough to both of them: 13.86 kg/kmol of carbon.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../core/lrg-detmath-private.h"
#include "lrg-car-exhaust.h"

/* kg by kg of fuel, when it burns wholly: CH1.85 + 1.4625 O2 = CO2 + 0.925 H2O */
#define FUEL       13.876
#define TO_CO2     (44.01 / FUEL)
#define TO_WATER   (0.925 * 18.015 / FUEL)
#define TO_OXYGEN  (1.4625 * 31.998 / FUEL)
#define TO_AIR     (TO_OXYGEN / 0.2314)
/* kg by kg of fuel of the cars on the road: EMEP/EEA guidebook, 1.A.3.b, tier 1 */
#define PETROL_CO   0.0847
#define DIESEL_CO   0.00333
#define PETROL_SOOT 0.00003
#define DIESEL_SOOT 0.0011
/* what a warm catalyst and a filter let through of it; guesses */
#define CATALYST    0.06
#define FILTER      0.02
/* J/kg K */
#define GAS_HEAT    1100.0

static gdouble
tame (gdouble value,
      gdouble least,
      gdouble most)
{
	return isfinite (value) ? CLAMP (value, least, most) : CLAMP (0.0, least, most);
}

/* Pa over water at °C, as Magnus has it */
static gdouble
find_saturation (gdouble temperature)
{
	return 611.2 * lrg_det_exp (17.62 * temperature / (243.12 + temperature));
}

/* Exhaust mixes with the air on a straight line from the one to the other, and where that
 * line lies above saturation there are drops, as in the trail of an aircraft (Schmidt,
 * Appleman).  How much air it takes until the last of them is dry says how far the cloud is
 * seen: nothing below 18 times as much, a long trail from 45 times on, which are guesses. */
static gdouble
find_white (gdouble temperature,
            gdouble vapour,
            gdouble outside,
            gdouble humidity)
{
	const gdouble air = humidity * find_saturation (outside);
	gdouble       dry = 0.01, share = 0.01, wet;
	guint         i;

	for (;; share *= 1.12)
	{
		if (share > 0.1)
			return 0.0;
		if (air + share * (vapour - air) > find_saturation (outside + share * (temperature - outside)))
			break;
		dry = share;
	}
	wet = share;
	for (i = 0; i < 12; i++)
	{
		share = 0.5 * (dry + wet);
		if (air + share * (vapour - air) > find_saturation (outside + share * (temperature - outside)))
			wet = share;
		else
			dry = share;
	}
	return CLAMP (2.5 * (-lrg_det_log10 (wet) - 1.25), 0.0, 1.0);
}

void
lrg_car_exhaust_find (const LrgCarExhaustInput *in,
                      LrgCarExhaust            *out)
{
	gdouble fuel, load, worn, outside, clean, capacity, excess, vapour, steam;

	g_return_if_fail (in != NULL);
	g_return_if_fail (out != NULL);

	memset (out, 0, sizeof *out);
	outside = tame (in->outside, -90.0, 90.0);
	out->temperature = outside;
	fuel = tame (in->fuel, 0.0, 10.0);
	if (!(fuel > 0.0))
		return;
	load = tame (in->load, 0.0, 1.0);
	worn = tame (in->worn, 0.0, 1.0);
	steam = tame (in->coolant_burnt, 0.0, 10.0);

	/* a cold catalyst does nothing.  That it is warm when the coolant is, is a guess; it is
	 * the faster of the two */
	clean = in->treated ? CLAMP ((tame (in->coolant, -90.0, 500.0) - 20.0) / 30.0, 0.0, 1.0) : 0.0;
	out->carbon_monoxide = fuel * (in->diesel ? DIESEL_CO : PETROL_CO) * (1.0 - clean * (1.0 - CATALYST)) * (1.0 + worn);
	/* a filter works cold as well */
	out->soot = fuel * (in->diesel ? DIESEL_SOOT : PETROL_SOOT) * (in->treated && in->diesel ? FILTER : 1.0) + fuel * 0.0002 * worn;
	/* carbon goes to the one or to the other */
	out->carbon_dioxide = MAX (fuel * TO_CO2 - out->carbon_monoxide * 44.01 / 28.01, 0.0);
	out->water = fuel * TO_WATER + steam;
	out->oxygen = MAX (fuel * TO_OXYGEN - out->carbon_monoxide * 0.5 * 31.998 / 28.01, 0.0);

	/* a diesel has no throttle: eight times the air it needs when it idles */
	excess = in->diesel ? 1.3 / MAX (load, 0.16) : 1.0;
	out->flow = fuel * (1.0 + TO_AIR * MAX (excess, 1.0)) + steam;

	/* the pipe gives warmth to the air: UA of 3 W/K when little goes through and more with
	 * more; guesses that give 60 to 120 °C at its end when it idles, and 300 on a motorway */
	capacity = out->flow * GAS_HEAT;
	out->temperature = outside + tame (in->heat, 0.0, 1e8) / capacity * lrg_det_exp (-(3.0 + capacity) / capacity);
	out->temperature = MIN (out->temperature, 900.0);
	out->heat = (out->temperature - outside) * capacity;

	/* moles of water in moles of gas, of 28.8 kg/kmol; what is too much for its warmth stays
	 * in the pipe and drips */
	vapour = 101325.0 * (out->water / 18.015) / (out->flow / 28.8);
	vapour = MIN (vapour, out->temperature < 99.0 ? find_saturation (out->temperature) : 101325.0);
	out->vapour = find_white (out->temperature, vapour, outside, tame (in->humidity, 0.0, 1.0));
	/* steam of a broken gasket is seen on a warm day too: 1 ml/s is a cloud */
	out->vapour = MAX (out->vapour, CLAMP (steam / 1e-3, 0.0, 1.0));

	/* by the soot in the gas: 100 mg/kg are black */
	out->dark = CLAMP (out->soot * (in->diesel ? 0.2 + 2.0 * load * load * load : 1.0) / out->flow / 1e-4, 0.0, 1.0);
	out->blue = worn * worn;
}
