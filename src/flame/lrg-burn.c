/* lrg-burn.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Things that catch fire, grow, starve and burn down.  This decides what burns, on the
 * processor and the same everywhere; LrgFlame only shows it.
 */

#include "config.h"

#include <math.h>

#include "lrg-burn.h"
#include "../core/lrg-detmath-private.h"

#define STEFAN_BOLTZMANN (5.670e-8)
#define ROOM             (293.15)
/* W/m2 K that the air takes from an upright face that is about to burn (Quintiere: 10 to 15) */
#define FACE_LOSS (12.0)
/* what shines from its own flames on a face that burns, W/m2 (SFPE Handbook: 25 to 60) */
#define OWN_FLUX (40e3)
/* a fire in the open goes out when 15 % of the air's oxygen are left of 23, which is about
 * when a third of the gas finds none; and what glowed flares up again above that */
#define STARVES (0.35)
#define FLARES  (0.60)
/* the last part of the fuel, over which a fire dies down (a guess by furniture calorimeters) */
#define DIES_OVER (0.35)

GType
lrg_burn_phase_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GEnumValue values[] = {
			{ LRG_BURN_PHASE_COLD, "LRG_BURN_PHASE_COLD", "cold" },
			{ LRG_BURN_PHASE_BURNING, "LRG_BURN_PHASE_BURNING", "burning" },
			{ LRG_BURN_PHASE_STARVED, "LRG_BURN_PHASE_STARVED", "starved" },
			{ LRG_BURN_PHASE_OUT, "LRG_BURN_PHASE_OUT", "out" },
			{ 0, NULL, NULL }
		};
		GType t = g_enum_register_static (g_intern_static_string ("LrgBurnPhase"), values);

		g_once_init_leave (&type, t);
	}
	return type;
}

static gdouble
either (gdouble value,
        gdouble otherwise)
{
	return isfinite (value) ? value : otherwise;
}

gboolean
lrg_burn_spec_init (LrgBurnSpec  *self,
                    LrgSubstance *substance,
                    gdouble       watts,
                    gdouble       moisture)
{
	/* pine: 400 J/m2 K s^1/2, 350 C */
	gdouble  effusivity = 400.0, ignites = 623.0, emits = 0.9, heat = 1.23e7;
	gboolean burns = TRUE;

	g_return_val_if_fail (self != NULL, FALSE);
	g_return_val_if_fail (substance == NULL || LRG_IS_SUBSTANCE (substance), FALSE);
	moisture = isfinite (moisture) ? CLAMP (moisture, 0.0, 3.0) : 0.0;
	if (substance != NULL)
	{
		const gdouble gives = lrg_substance_ask (substance, "burning-heat", NAN, NAN, NAN);

		burns = gives > 1e5;
		heat = burns ? gives : heat;
		effusivity = either (lrg_substance_ask (substance, "heat-effusivity", NAN, NAN, NAN), effusivity);
		ignites = either (lrg_substance_ask (substance, "ignition-point", NAN, NAN, NAN), ignites);
		emits = either (lrg_substance_ask (substance, "emissivity", NAN, NAN, NAN), emits);
	}
	ignites = CLAMP (ignites, ROOM + 30.0, 2000.0);
	self->watts = isfinite (watts) ? MAX (watts, 0.0) : 0.0;
	self->growth = 150.0;
	self->mass = 0.0;
	/* what is wet takes the heat of its water besides */
	self->heat = MAX (heat - 2.6e6 * moisture, 0.25 * heat);
	/* Half as much again as by the numbers for a room, for on the way both the conductivity and
	 * the heat capacity rise.  With that acrylic has 256, pine 125 and polyethylene 490, where
	 * Tewarson measured 274, 138 (fir) and 454 kW s^1/2 / m2 (SFPE Handbook, quoted); foams,
	 * which melt away from the heat, have 55 there.  Water by a guess. */
	self->response = MAX (1.5 * effusivity * (ignites - ROOM), 55e3) * (1.0 + 2.5 * moisture);
	self->critical = CLAMP (emits, 0.05, 1.0) * STEFAN_BOLTZMANN * (ignites * ignites * ignites * ignites - ROOM * ROOM * ROOM * ROOM) + FACE_LOSS * (ignites - ROOM);
	return burns;
}

/* 1/s: of the dose that a face needs, for a steady flux; the square makes parts of a flux that
 * changes add up as they do in something thick */
static gdouble
get_dose (const LrgBurnSpec *self,
          gdouble            flux)
{
	const gdouble over = (flux - self->critical) / MAX (self->response, 1.0);

	return over > 0.0 ? over * over * 4.0 / G_PI : 0.0;
}

gdouble
lrg_burn_spec_get_ignition_time (const LrgBurnSpec *self,
                                 gdouble            flux)
{
	gdouble dose;

	g_return_val_if_fail (self != NULL, INFINITY);
	dose = get_dose (self, flux);
	return dose > 0.0 ? 1.0 / dose : INFINITY;
}

void
lrg_burn_state_init (LrgBurnState *self,
                     gboolean      lit)
{
	g_return_if_fail (self != NULL);
	self->phase = lit ? LRG_BURN_PHASE_BURNING : LRG_BURN_PHASE_COLD;
	self->dose = lit ? 1.0 : 0.0;
	self->grown = lit ? 1.0 : 0.0;
	self->burnt = 0.0;
	self->starved = 0.0;
}

gboolean
lrg_burn_light (LrgBurnState *self)
{
	g_return_val_if_fail (self != NULL, FALSE);
	if (self->phase == LRG_BURN_PHASE_COLD || self->phase == LRG_BURN_PHASE_STARVED)
	{
		self->phase = LRG_BURN_PHASE_BURNING;
		self->dose = 1.0;
		self->starved = 0.0;
	}
	return self->phase == LRG_BURN_PHASE_BURNING;
}

gdouble
lrg_burn_want (const LrgBurnState *self,
               const LrgBurnSpec  *spec,
               gdouble             flux)
{
	gdouble left = 1.0, much;

	g_return_val_if_fail (self != NULL && spec != NULL, 0.0);
	if (self->phase != LRG_BURN_PHASE_BURNING && self->phase != LRG_BURN_PHASE_STARVED)
		return 0.0;
	if (spec->mass > 0.0)
		left = CLAMP ((spec->mass - self->burnt) / (DIES_OVER * spec->mass), 0.0, 1.0);
	/* gas comes out by what shines on it, its own flames and all else */
	much = 1.0 + CLAMP (either (flux, 0.0), 0.0, 1.5 * OWN_FLUX) / OWN_FLUX;
	/* without flames of its own only what is hot goes on giving gas */
	if (self->phase == LRG_BURN_PHASE_STARVED)
		much = MAX (much - 1.0, 0.15);
	return spec->watts * self->grown * left * much;
}

gboolean
lrg_burn_step (LrgBurnState      *self,
               const LrgBurnSpec *spec,
               gdouble            flux,
               gdouble            air,
               gdouble            dt)
{
	LrgBurnPhase was;

	g_return_val_if_fail (self != NULL && spec != NULL, FALSE);
	if (!(dt > 0.0) || !isfinite (dt))
		return FALSE;
	was = self->phase;
	flux = MAX (either (flux, 0.0), 0.0);
	air = CLAMP (either (air, 1.0), 0.0, 1.0);
	switch (self->phase)
	{
	case LRG_BURN_PHASE_COLD:
		if (flux > spec->critical)
			self->dose += get_dose (spec, flux) * dt;
		else if (self->dose < 1.0)
			/* cools down as slowly as a face does that lies in the air: some minutes (a guess) */
			self->dose = MAX (self->dose - dt / 240.0, 0.0);
		if (self->dose >= 1.0)
		{
			self->dose = 1.0;
			/* in air that no flame burns in it only chars */
			self->phase = air > STARVES * (1.0 - 0.9 * CLAMP (flux / 25e3, 0.0, 1.0)) ? LRG_BURN_PHASE_BURNING : LRG_BURN_PHASE_STARVED;
		}
		break;
	case LRG_BURN_PHASE_BURNING:
	case LRG_BURN_PHASE_STARVED:
	{
		const gdouble gives = lrg_burn_want (self, spec, flux);
		gdouble       since = sqrt (self->grown) * MAX (spec->growth, 1e-3);

		/* it creeps on by the heat it gets: faster under hot smoke, not at all without air */
		if (self->phase == LRG_BURN_PHASE_BURNING && self->grown < 1.0)
		{
			since += dt * air * (1.0 + 2.0 * MIN (flux / OWN_FLUX, 1.5));
			since /= MAX (spec->growth, 1e-3);
			self->grown = MIN (since * since, 1.0);
		}
		self->burnt += gives / MAX (spec->heat, 1e5) * dt;
		if (spec->mass > 0.0 && self->burnt >= 0.995 * spec->mass)
		{
			self->phase = LRG_BURN_PHASE_OUT;
			break;
		}
		if (self->phase == LRG_BURN_PHASE_BURNING)
		{
			/* It takes some breaths until flames let go.  In the heat they hold on to much less:
			 * the oxygen that a flame needs falls to nothing where the gas round it is some
			 * 700 C hot (Beyler, SFPE Handbook, flammability limits), which shines about 25
			 * kW/m2. */
			self->starved = air < STARVES * (1.0 - 0.9 * CLAMP (flux / 25e3, 0.0, 1.0)) ? self->starved + dt : 0.0;
			if (self->starved > 3.0)
				self->phase = LRG_BURN_PHASE_STARVED;
		}
		else if (air > FLARES * (1.0 - 0.75 * CLAMP (flux / 25e3, 0.0, 1.0)))
		{
			self->phase = LRG_BURN_PHASE_BURNING;
			self->starved = 0.0;
		}
		else
		{
			self->starved += dt;
			/* half an hour of embers without air, unless it stays hot round it (a guess) */
			if (self->starved > 1800.0 && flux < spec->critical)
				self->phase = LRG_BURN_PHASE_OUT;
		}
		break;
	}
	case LRG_BURN_PHASE_OUT:
		break;
	}
	return self->phase != was;
}

gdouble
lrg_burn_get_flux (gdouble watts,
                   gdouble distance)
{
	if (!(watts > 0.0) || !(distance >= 0.0))
		return 0.0;
	return MIN (0.33 * watts / (4.0 * G_PI * MAX (distance * distance, 1e-6)), 60e3);
}

gdouble
lrg_burn_get_layer_share (gdouble depth,
                          gdouble soot)
{
	/* by soot, 1200 m2/kg in the heat (Drysdale: 0.3 to 1.3 by m of the smoke in burning rooms),
	 * and by water and carbon dioxide, some 0.2 by m */
	if (!(depth > 0.0))
		return 1.0;
	return lrg_det_exp (-(0.2 + 1200.0 * MAX (either (soot, 0.0), 0.0)) * MIN (depth, 20.0));
}

gdouble
lrg_burn_get_layer_flux (gdouble kelvin,
                         gdouble depth,
                         gdouble soot)
{
	if (!(kelvin > ROOM) || !(depth > 0.0))
		return 0.0;
	kelvin = MIN (kelvin, 2200.0);
	return (1.0 - lrg_burn_get_layer_share (depth, soot)) * STEFAN_BOLTZMANN * (kelvin * kelvin * kelvin * kelvin - ROOM * ROOM * ROOM * ROOM);
}
