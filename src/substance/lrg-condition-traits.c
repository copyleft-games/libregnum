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

/*
 * Stand-ins until a material (LrgSubstance) is asked: only this table and
 * stand_in() go then.  Densities, heat and the water that cloth holds are common
 * values (cotton takes up some 2.5 times its weight before it drips, wool 2); the
 * rust of steel is that of ISO 9224 for C3, some 40 um in a first year that is damp
 * for 4000 hours.  Uptake of cloth from how high water climbs in it in ten minutes;
 * what oil and wax keep off is guessed.
 */
static const struct
{
	const gchar *name;
	gdouble      density;
	gdouble      heat_capacity;
	gdouble      water_capacity;   /* kg/kg */
	gdouble      water_uptake;     /* kg/(m2 s^1/2) */
	gdouble      water_angle;      /* degrees */
	gdouble      corrosion_rate;   /* m/s, the first year, always damp */
	gdouble      sides;
} stand_ins[] = {
	{ "cotton", 400.0, 1300.0, 2.5, 3.0, 0.0, 0.0, 2.0 },
	{ "wool", 250.0, 1360.0, 2.0, 0.35, 60.0, 0.0, 2.0 },
	{ "waxed-cotton", 550.0, 1400.0, 0.08, 0.01, 110.0, 0.0, 2.0 },
	{ "steel", 7850.0, 470.0, 0.0, 0.0, 70.0, 1.9e-12, 1.0 },
	{ "oak", 700.0, 1700.0, 0.6, 0.01, 60.0, 0.0, 1.0 },
	{ "concrete", 2300.0, 900.0, 0.06, 0.02, 30.0, 0.0, 1.0 },
	{ "skin", 1100.0, 3400.0, 0.02, 0.0, 80.0, 0.0, 1.0 }
};

static gdouble
stand_in (guint        at,
          const gchar *property)
{
	if (strcmp (property, "density") == 0)
		return stand_ins[at].density;
	if (strcmp (property, "heat-capacity") == 0)
		return stand_ins[at].heat_capacity;
	if (strcmp (property, "water-capacity") == 0)
		return stand_ins[at].water_capacity;
	if (strcmp (property, "water-uptake") == 0)
		return stand_ins[at].water_uptake;
	if (strcmp (property, "water-angle") == 0)
		return stand_ins[at].water_angle;
	return stand_ins[at].corrosion_rate;
}

gboolean
lrg_condition_traits_init (LrgConditionTraits  *traits,
                           LrgConditionAskFunc  ask,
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
		{ "water-uptake", 0.0, 100.0 }, { "water-angle", 60.0, 180.0 }, { "corrosion-rate", 0.0, 1e-3 }
	};
	gdouble  v[G_N_ELEMENTS (asked)];
	gdouble  sides = 1.0;
	gint     at = -1;
	gdouble  film;
	guint    i;

	g_return_val_if_fail (traits != NULL, FALSE);

	thickness = isfinite (thickness) ? CLAMP (thickness, 1e-6, 100.0) : 1e-3;
	if (ask == NULL)
		for (i = 0; i < G_N_ELEMENTS (stand_ins); i++)
			if (g_strcmp0 (stand_ins[i].name, substance) == 0)
				at = (gint) i;
	for (i = 0; i < G_N_ELEMENTS (asked); i++)
	{
		v[i] = NAN;
		if (ask != NULL)
			v[i] = ask (substance, asked[i].name, 293.15, 0.0, 0.0);
		else if (at >= 0)
			v[i] = stand_in ((guint) at, asked[i].name);
		if (!isfinite (v[i]))
			v[i] = asked[i].otherwise;
		v[i] = CLAMP (v[i], 0.0, asked[i].most);
	}
	/* thin things that drink dry on both sides */
	if (at >= 0)
		sides = stand_ins[at].sides;
	else if (thickness < 5e-3 && v[2] > 0.0)
		sides = 2.0;

	/* the film that stays on a wall: 0.05 mm where water wets it, none where it beads */
	film = 0.05 * CLAMP (1.0 - v[4] / 120.0, 0.05, 1.0);
	traits->thickness = thickness;
	traits->warmth = MAX (v[0] * v[1] * thickness, 1.0);
	traits->capacity = film + v[2] * v[0] * thickness;
	/* sorptivity S fills to C kg/m3: the front goes S / C sqrt (t), so D is some (S / C)^2 */
	traits->spread = v[2] > 0.0 && v[0] > 0.0 ? CLAMP (v[3] * v[3] / (v[2] * v[0] * v[2] * v[0]), 0.0, 1e-3) : 0.0;
	traits->critical = 0.3;
	traits->refusal = CLAMP ((v[4] - 90.0) / 30.0, 0.0, 0.95);
	traits->corrosion = v[5] * 365.25 * 86400.0;
	traits->sides = sides;
	return ask != NULL || at >= 0;
}
