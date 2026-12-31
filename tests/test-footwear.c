/* test-footwear.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgFootwear: its outline and tread counted place by place, what it sinks into and holds
 * with beside sums done by hand, and files.
 */

#include <math.h>
#include <string.h>
#include <libregnum.h>

#include "lrg-physics-check.h"

/* what 80 kg weigh */
#define MAN (80.0 * 9.80665)

static LrgFootwear *
make (LrgFootwearKind kind)
{
	g_autoptr(GError) error = NULL;
	LrgFootwearSpec   spec;
	LrgFootwear      *shoe;

	lrg_footwear_spec_init (&spec, kind);
	shoe = lrg_footwear_new (&spec, &error);
	g_assert_no_error (error);
	g_assert_nonnull (shoe);
	return shoe;
}

/* m2 of the sole that lie no higher than @sunk, looked at every half millimetre or so: a round
 * number would fall in step with the tread */
static gdouble
count (LrgFootwear        *shoe,
       const LrgSoleState *state,
       gdouble             sunk,
       gdouble            *out_all)
{
	const gdouble   step = 0.00047;
	LrgFootwearSpec spec;
	guint           touch = 0;
	guint           all = 0;
	gdouble         x, z, height;

	lrg_footwear_get_spec (shoe, &spec);
	for (x = -0.5 * spec.length + 0.5 * step; x < 0.5 * spec.length; x += step)
		for (z = -spec.width; z < spec.width; z += step)
		{
			if (!lrg_footwear_get_profile (shoe, state, x, z, &height))
				continue;
			g_assert_cmpfloat (height, >=, 0.0);
			all++;
			touch += height <= sunk + 1e-9;
		}
	if (out_all != NULL)
		*out_all = all * step * step;
	return touch * step * step;
}

/* The sums over layers are those of the sole that one sees. */
static void
test_sole (void)
{
	guint kind;

	for (kind = LRG_FOOTWEAR_KIND_BARE; kind <= LRG_FOOTWEAR_KIND_CRAMPON; kind++)
	{
		g_autoptr(LrgFootwear) shoe = make ((LrgFootwearKind) kind);
		const gdouble          deep[] = { 0.0, 0.003, 0.05 };
		gdouble                last = 0.0;
		guint                  i;

		g_assert_null (lrg_footwear_get_name (shoe));
		for (i = 0; i < G_N_ELEMENTS (deep); i++)
		{
			gdouble       all;
			const gdouble seen = count (shoe, NULL, deep[i], &all);
			const gdouble area = lrg_footwear_get_area (shoe, NULL, deep[i]);

			g_test_message ("kind %u, %.0f mm in: %.1f cm2, counted %.1f of %.1f", kind, 1e3 * deep[i], 1e4 * area, 1e4 * seen, 1e4 * all);
			g_assert_cmpfloat (fabs (area - seen), <, 0.02 * all);
			g_assert_cmpfloat (area, >=, last);
			last = area;
			if (i == 2)
				g_assert_cmpfloat (fabs (area - all), <, 0.01 * all);
		}
	}
	/* a sole of 31 cm has some 270 cm2, and not all of it touches */
	{
		g_autoptr(LrgFootwear) boot = make (LRG_FOOTWEAR_KIND_BOOT);

		g_assert_cmpfloat (lrg_footwear_get_area (boot, NULL, 0.1), >, 0.024);
		g_assert_cmpfloat (lrg_footwear_get_area (boot, NULL, 0.1), <, 0.031);
		g_assert_cmpfloat (lrg_footwear_get_area (boot, NULL, 0.0), <, 0.55 * lrg_footwear_get_area (boot, NULL, 0.1));
		g_assert_cmpfloat (lrg_footwear_get_area (boot, NULL, -1.0), ==, lrg_footwear_get_area (boot, NULL, 0.0));
	}
}

/* Five toes with skin between them and the ball, and an arch that is open on the inside. */
static void
test_foot (void)
{
	g_autoptr(LrgFootwear) foot = make (LRG_FOOTWEAR_KIND_BARE);
	gdouble                height, z;
	guint                  toes = 0;
	gboolean               was = FALSE;

	for (z = -0.06; z < 0.06; z += 0.0005)
	{
		/* a line that follows the toes from the big one to the small one */
		const gdouble  x = 0.27 * (0.925 - 0.5 - (z > 0.0 ? 1.9 * z : 0.0));
		const gboolean is = lrg_footwear_get_profile (foot, NULL, x, z, &height);

		toes += is && !was;
		was = is;
	}
	g_assert_cmpuint (toes, ==, 5);
	g_assert_true (lrg_footwear_get_profile (foot, NULL, -0.02, -0.02, &height));
	g_assert_cmpfloat (height, >, 0.005);
	g_assert_true (lrg_footwear_get_profile (foot, NULL, -0.02, 0.022, &height));
	g_assert_cmpfloat (height, <, 0.001);
}

static void
test_outline (void)
{
	g_autoptr(LrgFootwear) shoe = make (LRG_FOOTWEAR_KIND_TENNIS);
	gdouble                height = 9.0;

	g_assert_true (lrg_footwear_get_profile (shoe, NULL, 0.0, 0.0, &height));
	g_assert_false (lrg_footwear_get_profile (shoe, NULL, 0.2, 0.0, &height));
	g_assert_cmpfloat (height, ==, 0.0);
	g_assert_false (lrg_footwear_get_profile (shoe, NULL, -0.2, 0.0, &height));
	g_assert_false (lrg_footwear_get_profile (shoe, NULL, 0.05, 0.07, &height));
	g_assert_false (lrg_footwear_get_profile (shoe, NULL, NAN, 0.0, &height));
	g_assert_false (lrg_footwear_get_profile (shoe, NULL, 0.0, NAN, &height));
	/* wider at the ball than at the heel */
	g_assert_true (lrg_footwear_get_profile (shoe, NULL, 0.05, 0.045, &height));
	g_assert_false (lrg_footwear_get_profile (shoe, NULL, -0.10, 0.045, &height));
}

/* Worn off or full of mud, a tread is none. */
static void
test_state (void)
{
	g_autoptr(LrgFootwear) boot = make (LRG_FOOTWEAR_KIND_BOOT);
	const LrgSoleState     gone = { 0.006, 0.0, 0.0, 0.0 }, full = { 0.0, 1.0, 0.0, 0.0 }, half = { 0.003, 0.0, 0.0, 0.0 };
	LrgGroundSoil          mud;

	g_assert_cmpfloat_with_epsilon (lrg_footwear_get_area (boot, &gone, 0.0), lrg_footwear_get_area (boot, &full, 0.0), 1e-12);
	g_assert_cmpfloat (lrg_footwear_get_area (boot, &gone, 0.0), >, 1.7 * lrg_footwear_get_area (boot, NULL, 0.0));
	g_assert_cmpfloat (fabs (lrg_footwear_get_area (boot, &half, 0.0) - count (boot, &half, 0.0, NULL)), <, 0.001);
	lrg_ground_soil_init (&mud, LRG_GROUND_SOIL_CLAY);
	g_assert_cmpfloat (lrg_footwear_get_hold (boot, &full, &mud, MAN, 0.1), <, 0.8 * lrg_footwear_get_hold (boot, NULL, &mud, MAN, 0.1));
}

/* A tread lets water go; a smooth sole swims. */
static void
test_wet (void)
{
	g_autoptr(LrgFootwear) boot = make (LRG_FOOTWEAR_KIND_BOOT);
	g_autoptr(LrgFootwear) dress = make (LRG_FOOTWEAR_KIND_DRESS);
	const LrgSoleState     gone = { 0.01, 0.0, 0.0, 0.0 };
	gdouble                last = 0.0;
	guint                  i;

	g_assert_cmpfloat (lrg_footwear_get_film (boot, NULL, 0.0), ==, 0.0);
	g_assert_cmpfloat (lrg_footwear_get_film (boot, NULL, NAN), ==, 0.0);
	g_assert_cmpfloat (lrg_footwear_get_film (boot, NULL, 0.001), <, 0.3 * lrg_footwear_get_film (dress, NULL, 0.001));
	g_assert_cmpfloat (lrg_footwear_get_film (boot, &gone, 0.001), ==, lrg_footwear_get_film (dress, NULL, 0.001));
	for (i = 0; i < 100; i++)
	{
		const gdouble film = lrg_footwear_get_film (boot, NULL, i * 1e-3);

		g_assert_cmpfloat (film, >=, last);
		g_assert_cmpfloat (film, <=, 1.0);
		last = film;
	}
}

static void
test_friction (void)
{
	g_autoptr(LrgFootwear) tennis = make (LRG_FOOTWEAR_KIND_TENNIS);
	g_autoptr(LrgFootwear) dress = make (LRG_FOOTWEAR_KIND_DRESS);
	g_autoptr(LrgFootwear) crampon = make (LRG_FOOTWEAR_KIND_CRAMPON);

	g_assert_cmpfloat_with_epsilon (lrg_footwear_get_friction (tennis, 0.75, FALSE), 0.75, 1e-12);
	g_assert_cmpfloat (lrg_footwear_get_friction (dress, 0.75, FALSE), <, 0.5);
	g_assert_cmpfloat (lrg_footwear_get_friction (tennis, NAN, FALSE), ==, 0.0);
	/* on ice only points help */
	g_assert_cmpfloat (lrg_footwear_get_friction (tennis, 0.05, TRUE), <, 0.06);
	g_assert_cmpfloat (lrg_footwear_get_friction (crampon, 0.05, TRUE), >, 0.5);
	g_assert_cmpfloat (lrg_footwear_get_friction (crampon, 0.05, FALSE), <, 0.06);
}

/* A plate with straight sides and no tread is what Bekker wrote about. */
static void
test_sink (void)
{
	g_autoptr(LrgFootwear) plate = NULL;
	g_autoptr(LrgFootwear) boot = make (LRG_FOOTWEAR_KIND_BOOT);
	g_autoptr(LrgFootwear) snowshoe = make (LRG_FOOTWEAR_KIND_SNOWSHOE);
	LrgFootwearSpec        spec;
	LrgGroundSoil          soil;
	guint                  kind;

	lrg_footwear_spec_init (&spec, LRG_FOOTWEAR_KIND_DRESS);
	spec.arch = 0.0;
	plate = lrg_footwear_new (&spec, NULL);
	for (kind = LRG_GROUND_SOIL_SAND; kind <= LRG_GROUND_SOIL_SNOW; kind++)
	{
		const gdouble pressure = MAN / lrg_footwear_get_area (plate, NULL, 1.0);
		gdouble       by_hand, sunk;

		lrg_ground_soil_init (&soil, (LrgGroundSoilKind) kind);
		by_hand = lrg_ground_soil_get_sinkage (&soil, spec.width, pressure);
		sunk = lrg_footwear_sink (plate, NULL, &soil, MAN);
		if (kind == LRG_GROUND_SOIL_SAND || kind == LRG_GROUND_SOIL_LOAM || kind == LRG_GROUND_SOIL_SNOW)
			physics_check ("walking", physics_words ("80 kg on one smooth sole sink into %s", kind == LRG_GROUND_SOIL_SAND ? "dry sand" : kind == LRG_GROUND_SOIL_LOAM ? "loam" : "snow"),
			               "Bekker, by its area", "mm", 1e3 * by_hand, 1e3 * sunk, 0.01e3 * by_hand);
		else
			g_assert_cmpfloat_with_epsilon (sunk, MIN (by_hand, 1.0), 1e-6 + 0.01 * by_hand);
		/* what lugs do: they go in further than a flat sole */
		g_assert_cmpfloat (lrg_footwear_sink (boot, NULL, &soil, MAN), >, sunk * 0.9);
		/* more weight, deeper */
		g_assert_cmpfloat (lrg_footwear_sink (boot, NULL, &soil, 2.0 * MAN), >=, lrg_footwear_sink (boot, NULL, &soil, MAN));
	}
	g_test_message ("in snow: boot %.0f mm, snowshoe %.0f mm", 1e3 * lrg_footwear_sink (boot, NULL, &soil, MAN), 1e3 * lrg_footwear_sink (snowshoe, NULL, &soil, MAN));
	g_assert_cmpfloat (lrg_footwear_sink (snowshoe, NULL, &soil, MAN), <, 0.5 * lrg_footwear_sink (boot, NULL, &soil, MAN));
	g_assert_cmpfloat (lrg_footwear_sink (boot, NULL, &soil, 0.0), ==, 0.0);
	g_assert_cmpfloat (lrg_footwear_sink (boot, NULL, &soil, NAN), ==, 0.0);
	g_assert_cmpfloat (lrg_footwear_sink (boot, NULL, &soil, 1e12), ==, 1.0);
}

/* A tread holds more than none, and nothing holds more than the soil has.  New and clean, a
 * fine tread is as good as a coarse one: it fills up sooner. */
static void
test_hold (void)
{
	g_autoptr(LrgFootwear) boot = make (LRG_FOOTWEAR_KIND_BOOT);
	g_autoptr(LrgFootwear) tennis = make (LRG_FOOTWEAR_KIND_TENNIS);
	g_autoptr(LrgFootwear) dress = make (LRG_FOOTWEAR_KIND_DRESS);
	guint                  kind;

	for (kind = LRG_GROUND_SOIL_SAND; kind <= LRG_GROUND_SOIL_SNOW; kind++)
	{
		LrgGroundSoil soil;
		gdouble       holds[3], most;

		lrg_ground_soil_init (&soil, (LrgGroundSoilKind) kind);
		holds[0] = lrg_footwear_get_hold (boot, NULL, &soil, MAN, 1.0);
		holds[1] = lrg_footwear_get_hold (tennis, NULL, &soil, MAN, 1.0);
		holds[2] = lrg_footwear_get_hold (dress, NULL, &soil, MAN, 1.0);
		g_test_message ("soil %u: boot %.2f, tennis %.2f, dress %.2f of the weight", kind, holds[0] / MAN, holds[1] / MAN, holds[2] / MAN);
		most = soil.cohesion * lrg_footwear_get_area (boot, NULL, 1.0) + MAN * tan (soil.angle);
		g_assert_cmpfloat (holds[0], <=, most * (1.0 + 1e-9));
		g_assert_cmpfloat (holds[1], >=, holds[2] * 0.95);
		/* 63 % after one shear length */
		g_assert_cmpfloat_with_epsilon (lrg_footwear_get_hold (boot, NULL, &soil, MAN, soil.shear) / holds[0], 1.0 - exp (-1.0), 1e-6);
		g_assert_cmpfloat (lrg_footwear_get_hold (boot, NULL, &soil, MAN, 0.0), ==, 0.0);
		g_assert_cmpfloat (lrg_footwear_get_hold (boot, NULL, &soil, -1.0, 1.0), ==, 0.0);
	}
}

static void
test_random (void)
{
	g_autoptr(GRand) rand = g_rand_new_with_seed (51);
	guint            i;

	for (i = 0; i < 1000; i++)
	{
		g_autoptr(LrgFootwear) shoe = make ((LrgFootwearKind) g_rand_int_range (rand, 0, 7));
		const LrgSoleState     state = { g_rand_double_range (rand, -0.01, 0.01), g_rand_double_range (rand, -0.5, 1.5), 0.0, 0.0 };
		const gdouble          load = exp (g_rand_double_range (rand, 0.0, 9.0));
		LrgGroundSoil          soil;
		gdouble                sunk, hold;

		lrg_ground_soil_init (&soil, (LrgGroundSoilKind) g_rand_int_range (rand, 0, 6));
		sunk = lrg_footwear_sink (shoe, &state, &soil, load);
		hold = lrg_footwear_get_hold (shoe, &state, &soil, load, g_rand_double (rand));
		g_assert_true (isfinite (sunk) && sunk >= 0.0 && sunk <= 1.0);
		g_assert_true (isfinite (hold) && hold >= 0.0);
		g_assert_cmpfloat (hold, <=, (soil.cohesion * lrg_footwear_get_area (shoe, &state, 1.0) + load * tan (soil.angle)) * (1.0 + 1e-9));
	}
}

static void
test_wrong (void)
{
	static const struct { const gchar *text; const gchar *says; } files[] = {
		{ "[1, 2]", "" }, { "like: slipper\n", "like" }, { "length: long\n", "length" }, { "length: 3\n", "length" }, { "laces: 2\n", "laces" },
		{ "tread: deep\n", "tread" }, { "like: boot\npitch: 0\n", "pitch" }, { "width: 0.4\n", "wide" }, { "{", "" }
	};
	LrgFootwearSpec good, spec;
	guint           i;

	lrg_footwear_spec_init (&good, LRG_FOOTWEAR_KIND_BOOT);
	g_assert_true (lrg_footwear_spec_check (&good, NULL));
	for (i = 0; i < 7; i++)
	{
		g_autoptr(GError) error = NULL;

		spec = good;
		switch (i)
		{
		case 0: spec.length = NAN; break;
		case 1: spec.lugs = 0.0; break;
		case 2: spec.heel_width = 0.9; break;
		case 3: spec.tread = (LrgFootwearTread) 17; break;
		case 4: spec.pitch = 0.0; break;
		case 5: spec.mass = -1.0; break;
		default: spec.proof = 1.1; break;
		}
		g_assert_null (lrg_footwear_new (&spec, &error));
		g_assert_error (error, LRG_FOOTWEAR_ERROR, LRG_FOOTWEAR_ERROR_SPEC);
	}
	for (i = 0; i < G_N_ELEMENTS (files); i++)
	{
		g_autoptr(GError) error = NULL;

		g_assert_null (lrg_footwear_new_from_data (files[i].text, -1, "a.footwear.yaml", &error));
		g_assert_error (error, LRG_FOOTWEAR_ERROR, LRG_FOOTWEAR_ERROR_FILE);
		g_assert_nonnull (strstr (error->message, "a.footwear.yaml"));
		g_assert_nonnull (strstr (error->message, files[i].says));
	}
	{
		g_autoptr(GError) error = NULL;

		g_assert_null (lrg_footwear_new_from_file ("no/such.footwear.yaml", &error));
		g_assert_error (error, G_FILE_ERROR, G_FILE_ERROR_NOENT);
	}
}

static void
test_file (void)
{
	g_autoptr(GError)      error = NULL;
	g_autoptr(LrgFootwear) shoe = lrg_footwear_new_from_data ("depth: 0.008\nname: Old boots\nlike: boot\ntread: bars\n", -1, NULL, &error);
	LrgFootwearSpec        spec, boot;
	GEnumClass            *kinds = g_type_class_ref (LRG_TYPE_FOOTWEAR_KIND);

	g_assert_no_error (error);
	g_assert_cmpstr (lrg_footwear_get_name (shoe), ==, "Old boots");
	lrg_footwear_get_spec (shoe, &spec);
	lrg_footwear_spec_init (&boot, LRG_FOOTWEAR_KIND_BOOT);
	g_assert_cmpfloat_with_epsilon (spec.depth, 0.008, 1e-8);
	g_assert_cmpint (spec.tread, ==, LRG_FOOTWEAR_TREAD_BARS);
	g_assert_cmpfloat (spec.mass, ==, boot.mass);
	g_assert_cmpuint (kinds->n_values, ==, 7);
	g_type_class_unref (kinds);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/footwear/sole", test_sole);
	g_test_add_func ("/footwear/foot", test_foot);
	g_test_add_func ("/footwear/outline", test_outline);
	g_test_add_func ("/footwear/state", test_state);
	g_test_add_func ("/footwear/wet", test_wet);
	g_test_add_func ("/footwear/friction", test_friction);
	g_test_add_func ("/footwear/sink", test_sink);
	g_test_add_func ("/footwear/hold", test_hold);
	g_test_add_func ("/footwear/random", test_random);
	g_test_add_func ("/footwear/wrong", test_wrong);
	g_test_add_func ("/footwear/file", test_file);
	return g_test_run ();
}
