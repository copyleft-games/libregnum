/* lrg-blowout.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../core/lrg-detmath-private.h"
#include "lrg-blowout.h"

#define AIR_PRESSURE 101325.0
#define AIR_DENSE    1.2
#define GAS_DENSE    0.85      /* kg/m3 of the gas of such wells at the pressure of the air */
#define GAS_HEAT     4.8e7     /* J/kg */
#define GRAVITY      9.81
#define STEEL_HEAT   600.0     /* J/(kg K), in the mean up to 1000 K */

void
lrg_blowout_spec_init (LrgBlowoutSpec *self)
{
	g_return_if_fail (self != NULL);
	self->pressure = 2.0e7;
	self->rate = 0.0092;
	self->gas = 100.0;
	self->bore = 0.18;
	self->store = 0.0;
	self->density = 860.0;
	self->heat = 4.27e7;
	self->lights = 533.0;
	self->metal = 900.0;
}

void
lrg_blowout_state_init (LrgBlowoutState *self)
{
	g_return_if_fail (self != NULL);
	memset (self, 0, sizeof *self);
	self->kelvin = 293.15;
	self->dead = -1.0;
}

void
lrg_blowout_get_jet (const LrgBlowoutSpec  *spec,
                     const LrgBlowoutState *state,
                     LrgBlowoutJet         *out)
{
	const gdouble area = 0.25 * LRG_DET_PI * spec->bore * spec->bore;
	gdouble       left, oil, gas, flux, density, at, share, sound, wide, tension = 0.027;
	guint         i;

	g_return_if_fail (spec != NULL && state != NULL && out != NULL);
	memset (out, 0, sizeof *out);
	/* the pressure falls as the store does */
	left = spec->store > 0.0 ? CLAMP (1.0 - state->out / spec->store, 0.0, 1.0) : 1.0;
	oil = MAX (spec->rate, 0.0) * left;
	if (!(oil > 0.0) || !(area > 0.0))
		return;
	gas = oil * MAX (spec->gas, 0.0);
	out->oil = oil * spec->density;
	out->gas = gas * GAS_DENSE;
	flux = (out->oil + out->gas) / area;
	/* both go with one speed, as fine mixtures do.  Such a mixture carries sound slower than either of
	 * them (Wood 1930): where the pipe would have to let through more, it stays under pressure */
	at = AIR_PRESSURE;
	for (i = 0; i < 40u; i++)
	{
		const gdouble volume = oil + gas * AIR_PRESSURE / at;

		density = (out->oil + out->gas) / volume;
		share = gas * AIR_PRESSURE / at / volume;
		sound = sqrt (at / MAX (density * share * (1.0 - share) + GAS_DENSE * at / AIR_PRESSURE * share * share, 1e-9));
		out->speed = flux / density;
		out->density = density;
		if (out->speed <= sound)
			break;
		out->choked = TRUE;
		at *= 1.12;
	}
	out->push = (out->oil + out->gas) * out->speed + (at - AIR_PRESSURE) * area;

	/* A jet drags in air: its middle has 6.2 u d / z left at z, d by the root of its density (Rajaratnam
	 * 1976, Hinze).  The column stands as high as that still carries drops of some millimetres. */
	wide = sqrt (4.0 * out->push / (LRG_DET_PI * AIR_DENSE)) / MAX (out->speed, 1e-6);
	out->height = MIN (6.2 * out->speed * wide / 6.0, out->speed * out->speed / (2.0 * GRAVITY));
	/* drops that the air can still tear are 12 sigma / (rho u2) large (Pilch and Erdman 1987), and
	 * none is larger than they get when they fall */
	out->drop = CLAMP (12.0 * tension / (AIR_DENSE * out->speed * out->speed), 2e-5, 5e-3);
	/* half of it is mist when they are 0.4 mm: a guess */
	out->mist = 1.0 / (1.0 + lrg_det_pow (out->drop / 4e-4, 1.5));
	out->mist = CLAMP (out->mist, 0.05, 0.95);
	out->watts = out->mist * out->oil * spec->heat + out->gas * GAS_HEAT;
	out->flame = 0.235 * lrg_det_pow (1e-3 * out->watts, 0.4);
	/* as high over the mouth as gas and air take to get slow enough to burn there: 50 nu u / S2 of
	 * Kalghatgi 1984, with 0.4 m/s and the root of the densities */
	out->lift = MIN (50.0 * 1.5e-5 * out->speed / (0.4 * 0.4) * lrg_det_pow (MIN (out->density / AIR_DENSE, 10.0), 0.75), 0.3 * out->flame);
}

gboolean
lrg_blowout_step (LrgBlowoutState      *state,
                  const LrgBlowoutSpec *spec,
                  gdouble               dt)
{
	LrgBlowoutJet jet;
	gdouble       gives, takes, holds;

	g_return_val_if_fail (state != NULL && spec != NULL, FALSE);
	if (!(dt > 0.0) || !isfinite (dt))
		return FALSE;
	lrg_blowout_get_jet (spec, state, &jet);
	state->out += jet.oil / MAX (spec->density, 1.0) * dt;
	if (!(jet.oil > 0.0))
		state->lit = FALSE;
	/* The steel stands in flames that shine 150 kW/m2 on it (large oil fires: Beyler, SFPE Handbook),
	 * on one square metre for each 80 kg of it.  Its own shine, the oil that runs through it and water
	 * take heat away: that is 60 W/(m2 K) and 2.6 MJ for each kg of water of which a half hits (guesses) */
	holds = MAX (spec->metal, 1.0) * STEEL_HEAT;
	gives = state->lit ? 1.5e5 * spec->metal / 80.0 : 0.0;
	takes = spec->metal / 80.0 * (60.0 * (state->kelvin - 293.15) + 5.67e-8 * 0.8 * (lrg_det_pow (state->kelvin, 4.0) - lrg_det_pow (293.15, 4.0)));
	if (state->kelvin > 373.0)
		takes += 0.5 * 2.6e6 * MAX (state->water, 0.0);
	else
		takes += 4186.0 * MAX (state->water, 0.0) * (state->kelvin - 293.15);
	state->kelvin = CLAMP (state->kelvin + (gives - takes) * dt / holds, 293.15, 1400.0);
	if (state->dead < 0.0)
		return FALSE;
	state->dead += dt;
	/* a hot wall has to be some 180 K over what lights the gas in a closed vessel (API RP 2216), and it
	 * takes some seconds until gas and air have found each other there again */
	if (!state->lit && state->dead > 2.0 && jet.oil > 0.0 && state->kelvin > spec->lights + 180.0)
	{
		state->lit = TRUE;
		state->dead = -1.0;
		return TRUE;
	}
	return FALSE;
}
