/* substance-numbers.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Numbers of some materials for the tests of joints, layers and changes, each
 * with where it is from.  The library of materials is not needed for them.
 */

#pragma once

#include <libregnum.h>
#include <math.h>
#include <stdio.h>

typedef struct
{
	const gchar *name;
	struct
	{
		const gchar *property;
		gdouble      value;
	} numbers[14];
} TestStuff;

static const TestStuff test_stuffs[] = {
	/* EN 338, C24: means; tension along the grain of clear pine by the Wood
	 * Handbook (FPL-GTR-190), table 5-3 */
	{ "pine", { { "density", 420.0 }, { "stiffness", 11e9 }, { "poisson-ratio", 0.35 }, { "tensile-strength", 50e6 }, { "compressive-strength", 35e6 },
	  { "shear-strength", 6e6 }, { "grain-ratio", 0.05 }, { "grain-stiffness", 0.034 }, { "strain-at-break", 0.006 }, { "toughness", 0.45e6 }, { "conductivity", 0.12 }, { "heat-capacity", 1600.0 } } },
	/* EN 10025, S235; Callister, table B.5 for its toughness */
	{ "steel", { { "density", 7850.0 }, { "stiffness", 210e9 }, { "poisson-ratio", 0.3 }, { "yield-strength", 235e6 }, { "tensile-strength", 360e6 },
	  { "strain-at-break", 0.25 }, { "toughness", 140e6 }, { "expansion", 12e-6 }, { "conductivity", 54.0 }, { "heat-capacity", 480.0 } } },
	/* EN 10080, B500 */
	{ "rebar", { { "density", 7850.0 }, { "stiffness", 200e9 }, { "yield-strength", 500e6 }, { "tensile-strength", 550e6 }, { "strain-at-break", 0.1 },
	  { "toughness", 100e6 }, { "conductivity", 54.0 } } },
	/* EN 1992-1-1, table 3.1, C30/37; toughness of concrete: Callister, B.5 */
	{ "concrete", { { "density", 2400.0 }, { "stiffness", 33e9 }, { "poisson-ratio", 0.2 }, { "tensile-strength", 2.9e6 }, { "compressive-strength", 30e6 },
	  { "strain-at-break", 0.0001 }, { "toughness", 1e6 }, { "conductivity", 1.6 }, { "heat-capacity", 900.0 } } },
	/* EN 572: soda-lime glass; bending strength 45 MPa */
	{ "glass", { { "density", 2500.0 }, { "stiffness", 70e9 }, { "poisson-ratio", 0.22 }, { "tensile-strength", 45e6 }, { "compressive-strength", 1000e6 },
	  { "strain-at-break", 0.0006 }, { "toughness", 0.75e6 }, { "conductivity", 1.0 }, { "heat-capacity", 720.0 } } },
	/* polyvinyl butyral at room temperature under a slow load */
	{ "pvb", { { "density", 1070.0 }, { "stiffness", 6e6 }, { "poisson-ratio", 0.49 }, { "tensile-strength", 20e6 }, { "strain-at-break", 2.0 }, { "conductivity", 0.2 },
	  { "heat-capacity", 1900.0 } } },
	/* T300 in epoxy 5208, Tsai and Hahn (1980), tables 1.7 and 7.1 */
	{ "carbon-epoxy", { { "density", 1600.0 }, { "stiffness", 181e9 }, { "grain-stiffness", 10.3 / 181.0 }, { "shear-stiffness", 7.17e9 }, { "poisson-ratio", 0.28 },
	  { "tensile-strength", 1500e6 }, { "compressive-strength", 1500e6 }, { "grain-ratio", 40.0 / 1500.0 }, { "shear-strength", 68e6 }, { "strain-at-break", 0.008 } } },
	/* EN ISO 10456 */
	{ "mineral-wool", { { "density", 40.0 }, { "conductivity", 0.035 }, { "heat-capacity", 1030.0 }, { "stiffness", 1e5 }, { "tensile-strength", 1e4 } } },
	/* polyester yarn of high tenacity: 1.1 GPa, 11 GPa, 1380 kg/m3 (Morton and
	 * Hearle, Physical Properties of Textile Fibres, chapter 13) */
	{ "polyester", { { "density", 1380.0 }, { "stiffness", 11e9 }, { "tensile-strength", 1.1e9 }, { "strain-at-break", 0.13 }, { "damping", 0.05 },
	  { "strength-scatter", 15.0 } } }
};

/* What the names in files are looked up with. */
G_GNUC_UNUSED static LrgStuff *
test_stuff (const gchar *name,
            gpointer     user_data)
{
	guint i;
	guint j;

	(void) user_data;
	for (i = 0; i < G_N_ELEMENTS (test_stuffs); i++)
		if (g_str_equal (test_stuffs[i].name, name))
		{
			LrgStuff *stuff = lrg_stuff_new ();

			for (j = 0; j < G_N_ELEMENTS (test_stuffs[i].numbers) && test_stuffs[i].numbers[j].property != NULL; j++)
				lrg_stuff_set_number (stuff, test_stuffs[i].numbers[j].property, test_stuffs[i].numbers[j].value);
			return stuff;
		}
	return NULL;
}

/* Numbers nobody should give, one after the other. */
G_GNUC_UNUSED static gdouble
test_pick (guint64 *seed)
{
	static const gdouble values[] = { 0.0, -1.0, 1e-300, 1e-6, 1.0, 1e6, 1e300, HUGE_VAL, -HUGE_VAL, NAN };

	*seed = *seed * G_GUINT64_CONSTANT (6364136223846793005) + G_GUINT64_CONSTANT (1442695040888963407);
	return values[(*seed >> 33) % G_N_ELEMENTS (values)];
}
