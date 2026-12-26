/* lrg-condition-traits.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-condition-traits.h"
#include "lrg-substance.h"
#include "lrg-substance-library.h"

/* What is thinner than this and drinks is taken for a cloth or a sheet: it dries on both
 * sides, and its threads bring water to the faces until little is left. */
#define THIN 5e-3

gboolean
lrg_condition_traits_init (LrgConditionTraits  *traits,
                           LrgSubstanceAskFunc  ask,
                           gpointer             substance,
                           gdouble              thickness)
{
	static const struct
	{
		const gchar *name;
		gdouble      otherwise;
		gdouble      most;
	} asked[] = {
		{ "density", 2000.0, 1e5 }, { "heat-capacity", 900.0, 1e5 }, { "water-capacity", 0.0, 100.0 },
		{ "water-uptake", 0.0, 100.0 }, { "water-angle", 60.0, 180.0 }, { "corrosion-rate", 0.0, 1e-3 },
		{ "corrosion-slowing", 0.523, 1.0 }
	};
	gdouble  v[G_N_ELEMENTS (asked)];
	gboolean known = ask != NULL;
	gboolean drinks;
	guint    i;

	g_return_val_if_fail (traits != NULL, FALSE);

	thickness = isfinite (thickness) ? CLAMP (thickness, 1e-6, 100.0) : 1e-3;
	if (ask == NULL && substance != NULL)
	{
		substance = lrg_substance_library_get (lrg_substance_library_get_default (), substance, NULL);
		known = substance != NULL;
		ask = known ? lrg_substance_ask : NULL;
	}
	for (i = 0; i < G_N_ELEMENTS (asked); i++)
	{
		v[i] = ask != NULL ? ask (substance, asked[i].name, 293.15, 0.0, 0.0) : NAN;
		v[i] = CLAMP (isfinite (v[i]) ? v[i] : asked[i].otherwise, 0.0, asked[i].most);
	}
	memset (traits, 0, sizeof *traits);
	drinks = v[2] * v[0] > 0.0 && v[3] > 0.0;
	traits->thickness = thickness;
	traits->warmth = MAX (v[0] * v[1] * thickness, 1.0);
	/* what never goes in is not in it */
	traits->capacity = drinks ? v[2] * v[0] * thickness : 0.0;
	traits->uptake = drinks ? v[3] : 0.0;
	/* 0.05 mm where water wets it, hardly any where it beads: a guess.  A puddle is 2 lc
	 * sin (angle / 2) deep, lc = 2.73 mm (de Gennes, Brochard-Wyart and Quere 2004) */
	traits->film = 0.05 * CLAMP (1.0 - v[4] / 120.0, 0.05, 1.0);
	traits->puddle = MAX (2.0 * 2.73 * sin (0.5 * v[4] * G_PI / 180.0), traits->film);
	if (drinks)
	{
		/* sorptivity S fills C kg/m3; with a D that goes with the cube of the filling
		 * S^2 = D C^2 (1/4 + 1/5) (Parlange 1975) */
		const gdouble by = v[3] / (v[2] * v[0]);

		traits->spread = MIN (by * by / 0.45, 1e-3);
		/* scoured cotton drank 3 to 5 cm high and no higher in two hours; stone and
		 * wood have finer pores and climb by metres */
		traits->climb = thickness < THIN ? 0.05 : 0.0;
	}
	/* cloth dries evenly down to 0.15 (cotton) and 0.23 kg/kg (wool) above what it has in
	 * a room, brick and stone to a third of what they hold */
	traits->critical = thickness < THIN ? 0.12 : 0.3;
	/* the rate of the library is that of a year outdoors in the country, in which steel
	 * is damp for some 4000 hours (ISO 9223); here it counts by the time it is damp */
	traits->corrosion_power = CLAMP (v[6], 0.05, 1.0);
	traits->corrosion = v[5] * 365.25 * 86400.0 * pow (8766.0 / 4000.0, traits->corrosion_power);
	traits->sides = drinks && thickness < THIN ? 2.0 : 1.0;
	traits->creep = 1.0;
	return known;
}
