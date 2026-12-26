/* lrg-test-substances.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * A few materials for the tests of weight, which do not depend on a library.
 * Densities, stiffness and yield: CES EduPack 2010 data booklet / Ashby, Materials
 * Selection in Mechanical Design (2011), middle of the range; wood across the grain
 * at 12 % and its hardness: Wood Handbook FPL-GTR-190; damping: Ashby fig. 4.9.
 */

#pragma once

#include <math.h>
#include <string.h>
#include <libregnum.h>

typedef struct
{
	const gchar *name;
	gdouble      density;
	gdouble      stiffness;
	gdouble      poisson;
	gdouble      hardness;
	gdouble      damping;
	gdouble      friction;
	gdouble      at_rest;
	gdouble      capacity;        /* kg/kg */
	gdouble      char_share;
	gdouble      rest_angle;
} TestSubstance;

static const TestSubstance test_substances[] = {
	{ "balsa", 160, 3.4e9, 0.3, 4e6, 0.02, 0.35, 0.45, 3.0, 0.2, NAN },
	{ "oak", 700, 1.2e10, 0.3, 3.5e7, 0.012, 0.35, 0.45, 0.6, 0.2, NAN },
	{ "pine", 450, 9e9, 0.3, 1.8e7, 0.015, 0.35, 0.45, 1.2, 0.2, NAN },
	{ "honeycomb", 30, 2e7, 0.2, 2e5, 0.05, 0.4, 0.5, 1.5, 0.1, NAN },
	{ "cardboard", 150, 1e9, 0.3, 1e6, 0.05, 0.35, 0.45, 1.5, 0.1, NAN },
	{ "cotton", 400, 1e7, 0.2, 1e5, 0.2, 0.5, 0.6, 2.5, 0.1, NAN },
	{ "foam", 30, 2e5, 0.2, 1e4, 0.2, 0.6, 0.8, 0.0, 0.0, NAN },
	{ "ice", 917, 9e9, 0.33, 2e7, 0.01, 0.03, 0.1, 0.0, 0.0, NAN },
	{ "concrete", 2400, 3e10, 0.2, 4e8, 0.01, 0.6, 0.7, 0.06, 1.0, NAN },
	{ "tile", 2300, 6e10, 0.25, 6e9, 0.004, 0.5, 0.6, 0.0, 1.0, NAN },
	{ "aluminium", 2700, 7e10, 0.33, 9.5e8, 0.001, 0.5, 0.6, 0.0, 1.0, NAN },
	{ "steel", 7850, 2.1e11, 0.29, 1.5e9, 0.001, 0.4, 0.55, 0.0, 1.0, NAN },
	{ "hard-steel", 7850, 2.1e11, 0.29, 7.5e9, 0.0005, 0.4, 0.55, 0.0, 1.0, NAN },
	{ "lead", 11340, 1.6e10, 0.44, 5e7, 0.02, 0.5, 0.6, 0.0, 1.0, NAN },
	{ "gold", 19300, 7.8e10, 0.42, 2.2e8, 0.005, 0.4, 0.5, 0.0, 1.0, NAN },
	{ "rubber", 1100, 5e6, 0.49, 5e6, 0.15, 0.9, 1.1, 0.0, 0.2, NAN },
	{ "sand", 1600, 5e7, 0.3, 1e6, 0.3, 0.6, 0.65, 0.25, 1.0, 34.0 },
	{ "flesh", 985, 1e5, 0.45, 1e5, 0.4, 0.5, 0.6, 0.0, 0.1, NAN }
};

G_GNUC_UNUSED static gpointer
test_substance_find (const gchar *name,
                     gpointer     user_data)
{
	guint i;

	(void) user_data;
	for (i = 0; i < G_N_ELEMENTS (test_substances); i++)
		if (g_str_equal (test_substances[i].name, name))
			return (gpointer) &test_substances[i];
	return NULL;
}

G_GNUC_UNUSED static gdouble
test_substance_ask (gpointer     substance,
                    const gchar *property,
                    gdouble      temperature,
                    gdouble      wetness,
                    gdouble      rate)
{
	const TestSubstance *s = substance;

	(void) temperature;
	(void) wetness;
	(void) rate;
	if (g_str_equal (property, "density"))
		return s->density;
	if (g_str_equal (property, "stiffness"))
		return s->stiffness;
	if (g_str_equal (property, "poisson-ratio"))
		return s->poisson;
	if (g_str_equal (property, "hardness"))
		return s->hardness;
	if (g_str_equal (property, "damping"))
		return s->damping;
	if (g_str_equal (property, "friction"))
		return s->friction;
	if (g_str_equal (property, "friction-at-rest"))
		return s->at_rest;
	if (g_str_equal (property, "water-capacity"))
		return s->capacity;
	if (g_str_equal (property, "char-share"))
		return s->char_share;
	if (g_str_equal (property, "rest-angle"))
		return s->rest_angle;
	return NAN;
}

#define test_substances_use() lrg_layers_set_finder (test_substance_find, test_substance_ask, NULL, NULL, NULL)
