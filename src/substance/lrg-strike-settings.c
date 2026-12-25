/* lrg-strike-settings.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The part "striking" and the constants of its laws.  Sources and limits are in
 * docs/modules/substance/striking.org.
 */

#include "config.h"

#include "lrg-strike-private.h"
#include "lrg-substance-parts.h"

/* in the order of StrikeK */
static const struct
{
	const gchar *name;
	const gchar *unit;
	gdouble      value;
	gdouble      low;
	gdouble      high;
	const gchar *meaning;
} constants[] = {
	{ "narrow", "1", 3.0, 1.01, 100.0, "how much wider than the face it is touched with a thing has to be to be as hard as its hardness; as wide as that it is as strong as a post (a guess)" },
	{ "yields-at", "1", 1.6, 0.1, 10.0, "pressure in the middle of a round contact at which metal begins to flow, by its yield strength (Hertz; Johnson, Contact Mechanics, 6.1)" },
	{ "haste", "1", 0.2, 0.0, 100.0, "how fast what is dented is strained: this times the speed by the radius of the dent (after Tabor's strain of 0.2 a / R)" },
	{ "haste-most", "1/s", 1000.0, 0.0, 1e6, "from which on heat takes back what haste gives, as rate-most of breaking (a guess)" },
	{ "alike", "1", 1.2, 1.0, 10.0, "how much harder one has to be so that the other alone is dented (Tabor: what scratches; from memory)" },
	{ "ring", "1", 0.78, 0.01, 10.0, "how much of the pull beside a contact opens a crack there (fitted to balls of ice of 2.8 mm, Higa et al. 1998)" },
	{ "radial", "1", 0.016, 1e-4, 1.0, "of cracks that run from a dent, by the root of stiffness by hardness (Anstis et al. 1981, from memory)" },
	{ "deep", "1", 1.0, 0.0, 100.0, "how much better a hole splits a thing the deeper it is, by its radius (a guess)" },
	{ "covers", "1", 0.9, 0.0, 0.999, "how much of two flat faces really touch, across: what is pressed all over is crushed and does not split (a guess)" },
	{ "edge", "1", 0.05, 1e-3, 1.0, "radius of an edge, by the width of the thing (a guess)" },
	{ "corner", "1", 0.02, 1e-3, 1.0, "the same of a corner or a point (a guess)" },
	{ "head-held", "1", 0.7, 0.1, 4.0, "length by which a nail that is struck straight buckles, by that which stands out: held in the wood, and by rubbing at its head (Euler's third case)" },
	{ "foot", "1", 4.0, 0.0, 100.0, "how much longer the part of a nail is that bends than what stands out, by its thickness: wood gives way round it as deep as that (where Johansen has its hinge in pine)" },
	{ "folds", "1", 35.0, 0.0, 1e4, "radians a nail bends before it snaps, by how far its steel stretches: drawn wire can be laid flat (a guess)" },
	{ "fling", "1", 0.5, 0.0, 1.0, "share of what was wound up in a thing that breaks which its pieces fly off with (a guess)" },
	{ "faces", "1", 6.0, 0.0, 1e6, "new faces when a thing falls to pieces, by its cross section (a guess)" },
	{ "nail-point", "Pa", 88.8e6, 0.0, 1e12, "of a nail whose point goes into wood across the grain, by metre, diameter and the square of the density in kg/l (Arima et al. 1989, read off figure 8)" },
	{ "nail-rubs", "Pa", 54.9e6, 0.0, 1e12, "the same of its shank after that (there, figure 4)" },
	{ "nail-point-length", "1", 1.6, 0.0, 100.0, "how deep the one goes over into the other, by the length of the point (there, 3.3)" },
	{ "nail-into-end", "1", 0.6, 0.0, 1.0, "how much of that rubbing there is in the end of a board (there: about half; as when it is pulled)" },
	{ "nail-haste", "1", 0.063, 0.0, 1.0, "how much more wood holds against it for each ten times faster (Gerhards 1977, for wood under a load; that it holds for blows is a guess)" },
	{ "nail-splits", "1", 0.5, 0.0, 10.0, "wood splits below this share of the distance to edge and end that Eurocode 5 asks for (a guess)" },
	{ "stake-rubs", "1", 0.01, 0.0, 1.0, "what rubs on a stake in soil, by what its point bears (cone tests in sand: a half to one in a hundred; from memory)" },
	{ "stone-rubs", "1", 0.02, 0.0, 1.0, "the same on a nail in brick and stone (a guess)" },
	{ "slowest", "m/s", 0.3, 0.0, 100.0, "blows slower than this are left to the solver" },
	{ "loudness", "1", 1.0, 0.0, 1000.0, "how loud a nail sounds that is struck, where a level has air" }
};

G_STATIC_ASSERT (G_N_ELEMENTS (constants) == N_STRIKE_K);

void
_lrg_strike_know (void)
{
	guint i;

	lrg_substance_part_register (STRIKE_PART, "two that strike each other share one blow by what both are made of; nails, stakes and wedges can be driven; the factor is how hard blows count, by their energy");
	for (i = 0; i < N_STRIKE_K; i++)
		lrg_substance_part_register_setting (STRIKE_PART, constants[i].name, constants[i].unit, constants[i].value, constants[i].meaning);
}

void
_lrg_strike_read_rules (GObject     *thing,
                        StrikeRules *out)
{
	guint i;

	for (i = 0; i < N_STRIKE_K; i++)
	{
		/* a setting is a plain number in the unit of the table */
		const gdouble value = lrg_substance_part_get_setting (thing, STRIKE_PART, constants[i].name);

		out->k[i] = isfinite (value) ? CLAMP (value, constants[i].low, constants[i].high) : constants[i].value;
	}
	out->factor = lrg_substance_part_get_factor (thing, STRIKE_PART);
	if (!(out->factor >= 0.0) || !isfinite (out->factor))
		out->factor = 1.0;
}
