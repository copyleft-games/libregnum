/* test-coat-water.c
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgCoatWater: no water is lost; a duck stays dry on the pond and gets wet when it is
 * washed, held deep or oiled; an otter keeps its air, a dog does not; what drips, is
 * shaken out and dries; saves; beads; the condition that takes over.
 */

#include <math.h>
#include <string.h>
#include <libregnum.h>

/* 40 x 40 cm that hang, 0.4 m high, in 256 spots */
static LrgCoatWater *
hang (const gchar *material)
{
	g_autoptr(LrgConditionSurface) skin = lrg_condition_surface_new_grid (16, 16, 0.4, 0.4);
	LrgCoatTraits                  traits;

	g_assert_true (lrg_coat_traits_init (&traits, NULL, (gpointer) material));
	return lrg_coat_water_new (skin, &traits);
}

/* the grid hangs from y = 0 to -0.4: this lays it flat, facing up (@face 1) or down (-1), at a height */
static void
lay (LrgCoatWater *coat,
     gfloat        face,
     gfloat        height)
{
	const gfloat m[16] = { 1, 0, 0, 0, 0, 0, -face, 0, 0, face, 0, 0, 0, height, 0, 1 };

	lrg_coat_water_set_pose (coat, m, NULL);
}

static void
pass (LrgCoatWater *coat,
      gdouble       seconds,
      gdouble       step)
{
	gdouble t;

	for (t = 0.0; t < seconds - 1e-9; t += step)
		lrg_coat_water_advance (coat, step);
}

static void
balance (LrgCoatWater *coat)
{
	LrgCoatTotals t;
	gdouble       left;

	lrg_coat_water_get_totals (coat, &t);
	left = t.fibre + t.between + t.dripped + t.shaken + t.dried;
	if (fabs (left - t.arrived) > 1e-4 * MAX (t.arrived, 0.01))
		g_error ("%.6f kg came, %.6f are there or left: fibre %.6f between %.6f dripped %.6f shaken %.6f dried %.6f",
		         t.arrived, left, t.fibre, t.between, t.dripped, t.shaken, t.dried);
}

static gdouble
kept (LrgCoatWater *coat)
{
	LrgCoatTotals t;

	lrg_coat_water_get_totals (coat, &t);
	return t.fibre + t.between;
}

/* the same bucket on each */
static void
test_bucket (void)
{
	const gchar *const all[] = { "duck-feathers", "otter-fur", "sheep-fleece", "dog-coat", "human-hair", "damaged-hair" };
	gdouble            wet[6];
	guint              i;

	for (i = 0; i < 6; i++)
	{
		g_autoptr(LrgCoatWater) coat = hang (all[i]);
		LrgCoatTotals           t;

		(void) lrg_coat_water_splash (coat, NULL, 0.0, 0.5, 2.0);
		balance (coat);
		pass (coat, 60.0, 1.0 / 30.0);
		balance (coat);
		lrg_coat_water_get_totals (coat, &t);
		wet[i] = t.fibre + t.between;
		g_test_message ("%s: %.0f g went in, %.1f g are in it after a minute (%.1f in the fibres), warm %.3f m2 K/W", all[i], 1000.0 * t.arrived, 1000.0 * wet[i], 1000.0 * t.fibre, t.insulation);
	}
	g_assert_cmpfloat (wet[0], <, 0.002);
	g_assert_cmpfloat (wet[1], <, 0.002);
	g_assert_cmpfloat (wet[3], >, 0.05);
	g_assert_cmpfloat (wet[4], >, 0.05);
	g_assert_cmpfloat (wet[5], >=, wet[4]);
}

/* a duck's breast 5 cm deep in the pond, then half a metre down */
static void
test_pond (void)
{
	g_autoptr(LrgCoatWater) duck = hang ("duck-feathers");
	g_autoptr(LrgCoatWater) down = hang ("duck-down");
	g_autoptr(LrgCoatWater) otter = hang ("otter-fur");
	g_autoptr(LrgCoatWater) dog = hang ("dog-coat");
	LrgCoatTotals           t, u;
	gdouble                 lifts;

	/* it reaches out of the water to one side; the deepest place is 5 cm down */
	lrg_coat_water_set_bath (duck, -0.35, 0.0);
	lrg_coat_water_set_bath (down, -0.35, 0.0);
	pass (duck, 60.0, 0.1);
	pass (down, 60.0, 0.1);
	lrg_coat_water_get_totals (duck, &t);
	lrg_coat_water_get_totals (down, &u);
	g_assert_cmpfloat (t.between, <, 1e-6);
	g_assert_cmpfloat (u.between, >, 0.05);
	g_assert_cmpfloat (t.buoyancy, >, 1.0);
	balance (duck);
	balance (down);

	/* 20 cm of water are 2 kPa: just less than it bears; and swimming at 1 m/s adds to it */
	lrg_coat_water_set_bath (duck, -0.2, 0.0);
	pass (duck, 30.0, 0.1);
	g_assert_cmpfloat (kept (duck), <, 1e-6);
	lrg_coat_water_set_bath (duck, -0.2, 1.0);
	pass (duck, 30.0, 0.1);
	g_assert_cmpfloat (kept (duck), >, 0.05);
	/* ashore it lets it go */
	lrg_coat_water_set_bath (duck, -10.0, 0.0);
	pass (duck, 60.0, 0.1);
	lrg_coat_water_get_totals (duck, &t);
	g_assert_cmpfloat (t.between, <, 1e-3);
	balance (duck);

	/* an otter flat on its back below water: its air cannot get out; it is pressed */
	lay (otter, 1.0f, -0.1f);
	lay (dog, 1.0f, -0.1f);
	lrg_coat_water_set_bath (otter, 0.0, 0.5);
	lrg_coat_water_set_bath (dog, 0.0, 0.5);
	pass (otter, 60.0, 0.1);
	pass (dog, 60.0, 0.1);
	lrg_coat_water_get_totals (otter, &t);
	lrg_coat_water_get_totals (dog, &u);
	g_assert_cmpfloat (t.insulation, >, 0.25);
	g_assert_cmpfloat (u.insulation, <, 0.1);
	g_assert_cmpfloat (t.buoyancy, >, 0.16 * 60.0);
	g_assert_cmpfloat (u.buoyancy, <, 0.0);
	lifts = t.buoyancy;
	lay (otter, 1.0f, -10.0f);
	pass (otter, 1.0, 0.1);
	lrg_coat_water_get_totals (otter, &t);
	g_assert_cmpfloat (t.buoyancy, <, 0.62 * lifts);
	g_assert_cmpfloat (t.buoyancy, >, 0.35 * lifts);
}

/* soap, oil, a preen; one place only */
static void
test_grease (void)
{
	const gfloat            at[3] = { 0.1f, -0.2f, 0.0f };
	g_autoptr(LrgCoatWater) duck = hang ("duck-feathers");
	g_autoptr(LrgCoatWater) oiled = hang ("duck-feathers");
	LrgConditionSurface    *skin = lrg_coat_water_get_surface (duck);
	const guint             there = lrg_condition_surface_find_cell (skin, at);
	const gfloat            elsewhere[3] = { 0.35f, -0.05f, 0.0f };
	const guint             here = lrg_condition_surface_find_cell (skin, elsewhere);
	LrgCoatWetting          w;

	g_assert_cmpfloat (lrg_coat_water_get_traits (duck)->angle, ==, 105.0);
	lrg_coat_water_wash (duck, at, 0.08, 1.0);
	g_assert_cmpfloat (lrg_coat_water_get (duck, LRG_COAT_GREASE, (gint) there), <, 0.01);
	g_assert_cmpfloat (lrg_coat_water_get (duck, LRG_COAT_SOAP, (gint) there), >, 0.9);
	g_assert_cmpfloat (lrg_coat_water_get (duck, LRG_COAT_GREASE, (gint) here), ==, 1.0);
	lrg_coat_water_get_wetting (duck, there, &w);
	g_assert_cmpfloat (w.tension, <, 0.031);
	g_assert_cmpfloat (w.pressure, <, 0.0);
	(void) lrg_coat_water_splash (duck, at, 0.08, 0.05, 0.0);
	(void) lrg_coat_water_splash (duck, elsewhere, 0.05, 0.05, 0.0);
	g_assert_cmpfloat (lrg_coat_water_get (duck, LRG_COAT_BETWEEN, (gint) there), >, 1.0);
	g_assert_cmpfloat (lrg_coat_water_get (duck, LRG_COAT_BETWEEN, (gint) here), ==, 0.0);
	g_assert_cmpfloat (lrg_coat_water_get (duck, LRG_COAT_AIR, (gint) there), <, 0.95);
	pass (duck, 30.0, 0.1);
	balance (duck);
	g_assert_cmpfloat (lrg_coat_water_get (duck, LRG_COAT_FLAT, (gint) there), >, 0.5);
	/* dried and preened it is what it was */
	pass (duck, 6.0 * 3600.0, 60.0);
	lrg_coat_water_preen (duck, NULL, 0.0, 1.0);
	lrg_coat_water_set_bath (duck, 0.0, 0.0);
	pass (duck, 5.0, 0.1);
	lrg_coat_water_set_bath (duck, -9.0, 0.0);
	pass (duck, 60.0, 0.1);
	(void) lrg_coat_water_splash (duck, at, 0.08, 0.05, 0.0);
	g_assert_cmpfloat (lrg_coat_water_get (duck, LRG_COAT_GREASE, -1), >, 0.99);
	lrg_coat_water_get_wetting (duck, there, &w);
	g_assert_cmpfloat (w.pressure, >, 1900.0);

	lrg_coat_water_add_oil (oiled, at, 0.08, 1e-4);
	lrg_coat_water_get_wetting (oiled, there, &w);
	g_assert_false (w.returns);
	g_assert_cmpfloat (w.pressure, <, 300.0);
	g_assert_cmpfloat (lrg_coat_water_get (oiled, LRG_COAT_OIL, -1), >, 0.0);
	(void) lrg_coat_water_splash (oiled, at, 0.08, 0.05, 1.0);
	g_assert_cmpfloat (lrg_coat_water_get (oiled, LRG_COAT_BETWEEN, (gint) there), >, 0.05);
}

/* a dog: soaked, dripped, shaken, dry the next day; faster in the wind */
static void
test_dog (void)
{
	LrgConditionWeather air;
	gdouble             hours[3], acceleration, before, went;
	LrgCoatTotals       t;
	guint               i;

	for (i = 0; i < 3; i++)
	{
		g_autoptr(LrgCoatWater) dog = hang ("dog-coat");

		lrg_condition_weather_init (&air);
		air.wind = i == 0 ? 0.1 : 4.0;
		air.temperature = i == 2 ? 318.15 : 293.15;
		air.humidity = i == 2 ? 0.13 : 0.5;
		lrg_coat_water_set_weather (dog, &air);
		lrg_coat_water_set_bath (dog, 1.0, 0.5);
		pass (dog, 60.0, 0.1);
		lrg_coat_water_set_bath (dog, -9.0, 0.0);
		pass (dog, 30.0, 0.1);
		balance (dog);
		before = lrg_coat_water_get (dog, LRG_COAT_BETWEEN, -1);
		lrg_coat_law_get_shake (30.0, &acceleration);
		went = lrg_coat_water_shake (dog, acceleration);
		g_assert_cmpfloat (went / 0.16 / before, >, 0.55);
		g_assert_cmpfloat (went / 0.16 / before, <, 0.8);
		/* a second one gets nothing more */
		g_assert_cmpfloat (lrg_coat_water_shake (dog, acceleration), <, 1e-6);
		for (hours[i] = 0.0; hours[i] < 48.0 && kept (dog) > 0.01 * 0.16; hours[i] += 0.1)
			lrg_coat_water_advance (dog, 360.0);
		balance (dog);
		lrg_coat_water_get_totals (dog, &t);
		g_test_message ("wind %.1f m/s, %.0f C: held %.2f kg/m2, %.0f %% shaken off, dry after %.1f h", air.wind, air.temperature - 273.15, before, 100.0 * went / 0.16 / before, hours[i]);
	}
	g_assert_cmpfloat (hours[0], <, 48.0);
	g_assert_cmpfloat (hours[1], <, hours[0]);
	g_assert_cmpfloat (hours[2], <, hours[1]);
}

/* water runs down: the hem is wetter than the top; upside down it is the other way round */
static void
test_down (void)
{
	const gfloat            turned[16] = { 1, 0, 0, 0, 0, -1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };
	const gfloat            top[3] = { 0.2f, -0.02f, 0.0f }, hem[3] = { 0.2f, -0.38f, 0.0f }, still[3] = { 0, 0, 0 };
	guint                   i;

	for (i = 0; i < 3; i++)
	{
		g_autoptr(LrgCoatWater) coat = hang ("damaged-hair");
		LrgConditionSurface    *skin = lrg_coat_water_get_surface (coat);
		gdouble                 a, b;

		if (i == 1)
			lrg_coat_water_set_pose (coat, turned, NULL);
		else if (i == 2)
			lrg_coat_water_set_pose (coat, NULL, still);
		(void) lrg_coat_water_splash (coat, NULL, 0.0, 0.16 * 5.0, 0.0);
		pass (coat, 1.0, 0.05);
		a = lrg_coat_water_get (coat, LRG_COAT_BETWEEN, (gint) lrg_condition_surface_find_cell (skin, top));
		b = lrg_coat_water_get (coat, LRG_COAT_BETWEEN, (gint) lrg_condition_surface_find_cell (skin, hem));
		if (i == 0)
			g_assert_cmpfloat (b, >, a);
		else if (i == 1)
			g_assert_cmpfloat (a, >, b);
		else
			g_assert_cmpfloat_with_epsilon (a, b, 0.05 * b);
		balance (coat);
	}
}

/* damp air fills the fibres and nothing else */
static void
test_damp (void)
{
	g_autoptr(LrgCoatWater) sheep = hang ("sheep-fleece");
	LrgConditionWeather     air;
	LrgCoatTotals           t;

	lrg_condition_weather_init (&air);
	air.humidity = 0.95;
	lrg_coat_water_set_weather (sheep, &air);
	pass (sheep, 5.0 * 86400.0, 600.0);
	lrg_coat_water_get_totals (sheep, &t);
	g_assert_cmpfloat (t.between, ==, 0.0);
	g_assert_cmpfloat (t.fibre / 0.16, >, 0.1);
	g_assert_cmpfloat (t.dried, <, 0.0);
	g_assert_cmpfloat (t.insulation, >, 1.8);
	balance (sheep);
	/* and in rain it stays dry inside for long, while a head of hair does not */
	{
		g_autoptr(LrgCoatWater) head = hang ("human-hair");

		lay (head, 1.0f, 0.0f);
		air.rain = 5.0 / 3600.0;
		lrg_coat_water_set_weather (head, &air);
		pass (head, 600.0, 1.0 / 30.0);
		g_assert_cmpfloat (kept (head), >, 0.02);
		balance (head);
	}
}

/* steps of any size, places that are not there, numbers that are none */
static void
test_robust (void)
{
	const gfloat            far[3] = { 100.0f, 100.0f, 100.0f };
	g_autoptr(LrgCoatWater) coat = hang ("human-hair");
	g_autoptr(LrgCoatWater) other = hang ("human-hair");
	guint                   i;

	(void) lrg_coat_water_splash (coat, far, 0.01, 0.01, 1.0);
	(void) lrg_coat_water_splash (coat, NULL, 0.0, NAN, 1.0);
	(void) lrg_coat_water_splash (coat, NULL, 0.0, -1.0, 1.0);
	lrg_coat_water_advance (coat, NAN);
	lrg_coat_water_advance (coat, -1.0);
	lrg_coat_water_advance (coat, 0.0);
	lrg_coat_water_set_bath (coat, NAN, NAN);
	lrg_coat_water_add_oil (coat, NULL, 0.0, NAN);
	lrg_coat_water_wash (coat, NULL, 0.0, NAN);
	lrg_coat_water_preen (coat, NULL, 0.0, NAN);
	(void) lrg_coat_water_shake (coat, NAN);
	balance (coat);
	for (i = 0; i < 12; i++)
	{
		(void) lrg_coat_water_splash (coat, NULL, 0.0, 0.1 * i, i);
		lrg_coat_water_advance (coat, pow (10.0, (gdouble) i - 5.0));
		balance (coat);
	}
	g_assert_cmpfloat (kept (coat), >=, 0.0);
	/* in steps of a frame or of a second it is as wet and as dry */
	{
		gdouble wet[2];

		for (i = 0; i < 2; i++)
		{
			g_autoptr(LrgCoatWater) c = hang ("damaged-hair");

			(void) lrg_coat_water_splash (c, NULL, 0.0, 0.8, 0.0);
			pass (c, 600.0, i == 0 ? 1.0 / 60.0 : 1.0);
			wet[i] = kept (c);
		}
		g_assert_cmpfloat_with_epsilon (wet[0], wet[1], 0.02 * wet[0]);
	}
}

static void
test_save (void)
{
	const gfloat                   at[3] = { 0.1f, -0.1f, 0.0f };
	g_autoptr(LrgCoatWater)        one = hang ("dog-coat");
	g_autoptr(LrgCoatWater)        two = hang ("dog-coat");
	g_autoptr(LrgConditionSurface) small = lrg_condition_surface_new_grid (4, 4, 0.1, 0.1);
	g_autoptr(LrgCoatWater)        third = lrg_coat_water_new (small, lrg_coat_water_get_traits (one));
	g_autoptr(GBytes)              bytes = NULL;
	g_autoptr(GBytes)              again = NULL;
	g_autoptr(GError)              error = NULL;
	gsize                          size, i;
	const guint8                  *data;

	(void) lrg_coat_water_splash (one, at, 0.1, 0.1, 3.0);
	lrg_coat_water_wash (one, at, 0.05, 0.4);
	pass (one, 5.0, 0.1);
	bytes = lrg_coat_water_save (one);
	g_assert_true (lrg_coat_water_load (two, bytes, &error));
	g_assert_no_error (error);
	again = lrg_coat_water_save (two);
	g_assert_true (g_bytes_equal (bytes, again));
	g_assert_cmpfloat (kept (one), ==, kept (two));
	g_assert_false (lrg_coat_water_load (third, bytes, &error));
	g_assert_error (error, LRG_CONDITION_ERROR, LRG_CONDITION_ERROR_INVALID);
	g_clear_error (&error);
	/* cut anywhere it is refused */
	data = g_bytes_get_data (bytes, &size);
	for (i = 0; i < size; i += 7)
	{
		g_autoptr(GBytes) cut = g_bytes_new (data, i);

		g_assert_false (lrg_coat_water_load (two, cut, NULL));
	}
	g_assert_cmpfloat (kept (one), ==, kept (two));
}

/* what one sees, and which spots have to be drawn again */
static void
test_looks (void)
{
	const gfloat            at[3] = { 0.1f, -0.1f, 0.0f };
	g_autoptr(LrgCoatWater) hair = hang ("human-hair");
	LrgConditionSurface    *skin = lrg_coat_water_get_surface (hair);
	const guint             there = lrg_condition_surface_find_cell (skin, at);
	LrgCoatLook             look;
	const guint32          *stamps;
	guint                   n, i, changed = 0;

	lrg_coat_water_get_look (hair, there, &look);
	g_assert_cmpfloat (look.clump, ==, 0.0);
	g_assert_cmpfloat (look.heavy, ==, 1.0);
	g_assert_cmpfloat (look.soft, ==, 1.0);
	stamps = lrg_coat_water_get_stamps (hair, &n);
	g_assert_cmpuint (n, ==, 256);
	(void) lrg_coat_water_splash (hair, at, 0.05, 0.05, 3.0);
	pass (hair, 0.5, 0.1);
	for (i = 0; i < n; i++)
		changed += stamps[i] != 0;
	g_assert_cmpuint (changed, >, 5);
	g_assert_cmpuint (changed, <, 128);
	g_assert_cmpuint (stamps[there], >, 0);
	pass (hair, 1800.0, 1.0);
	lrg_coat_water_get_look (hair, there, &look);
	g_assert_cmpfloat (look.clump, >, 0.5);
	g_assert_cmpfloat (look.dark, >, 0.1);
	g_assert_cmpfloat (look.gloss, >, 0.4);
	g_assert_cmpfloat (look.flat, >, 0.5);
	g_assert_cmpfloat (look.heavy, >, 1.2);
	g_assert_cmpfloat (look.soft, <, 0.7);
	g_assert_cmpstr (g_type_name (LRG_TYPE_COAT_CHANNEL), ==, "LrgCoatChannel");
}

/* beads on feathers, none on worn hair */
/* a sheet of 10 ml on a soaked dog that lies flat goes in, and none of it is lost */
static void
test_sheet (void)
{
	const gfloat               corners[12] = { 0.0f, 0.0f, 0.0f, 0.4f, 0.0f, 0.0f, 0.4f, -0.4f, 0.0f, 0.0f, -0.4f, 0.0f };
	const guint32              triangles[6] = { 0, 2, 1, 0, 3, 2 };
	const gfloat               m[16] = { 1, 0, 0, 0, 0, 0, -1, 0, 0, 1, 0, 0, 0, 1, 0, 1 }, middle[3] = { 0.2f, 1.0f, 0.2f }, still[3] = { 0.0f, 0.0f, 0.0f };
	g_autoptr(LrgMeshData)     pane = lrg_mesh_data_new_from_triangles (corners, 12, triangles, 6, NULL);
	g_autoptr(LrgSurfaceDrops) drops = lrg_surface_drops_new (pane, NULL, 0.02f, 2000, NULL);
	g_autoptr(LrgCoatWater)    coat = hang ("dog-coat");
	LrgSurfaceDropsTotals      t;
	LrgCoatTotals              before, after;
	guint                      i;

	lay (coat, 1.0f, 1.0f);
	lrg_surface_drops_set_matrix (drops, m);
	lrg_coat_water_set_drops (coat, drops);
	(void) lrg_coat_water_splash (coat, NULL, 0.0, 0.3, 4.0);
	lrg_coat_water_advance (coat, 0.1);
	lrg_coat_water_get_totals (coat, &before);
	g_assert_true (lrg_surface_drops_add (drops, middle, 0.05f, 10e-6, still, 0.0f));
	for (i = 0; i < 180; i++)
	{
		lrg_surface_drops_advance (drops, 1.0 / 60.0);
		lrg_coat_water_advance (coat, 1.0 / 60.0);
	}
	lrg_surface_drops_get_totals (drops, &t);
	lrg_coat_water_get_totals (coat, &after);
	g_test_message ("of 10 ml %.2f are still on it; %.2f g went in", 1e6 * (t.drops + t.film), 1e3 * (after.arrived - before.arrived));
	g_assert_cmpfloat (t.drops + t.film, <, 0.5e-6);
	g_assert_cmpfloat_with_epsilon (after.arrived - before.arrived, 998.0 * (10e-6 - t.drops - t.film), 0.2e-3);
}

/* wet hair that fell together is up again in seconds under water, in air only when it dries */
static void
test_opens (void)
{
	guint k, i;

	for (k = 0; k < 2; k++)
	{
		g_autoptr(LrgCoatWater) coat = hang ("human-hair");
		LrgCoatLook             before, after;

		(void) lrg_coat_water_splash (coat, NULL, 0.0, 0.5, 4.0);
		for (i = 0; i < 200; i++)
			lrg_coat_water_advance (coat, 0.1);
		lrg_coat_water_get_look (coat, 40, &before);
		g_assert_cmpfloat (before.flat, >, 0.3);
		if (k == 1)
			lrg_coat_water_set_bath (coat, 5.0, 0.0);
		for (i = 0; i < 50; i++)
			lrg_coat_water_advance (coat, 0.1);
		lrg_coat_water_get_look (coat, 40, &after);
		g_test_message ("%s: flat by %.2f, five seconds later %.2f; gloss %.2f", k == 1 ? "under water" : "in air", before.flat, after.flat, after.gloss);
		if (k == 1)
		{
			g_assert_cmpfloat (after.flat, <, 0.05);
			g_assert_cmpfloat (after.gloss, ==, 0.0);
		}
		else
			g_assert_cmpfloat (after.flat, >, 0.3);
	}
}

static void
test_drops (void)
{
	const gchar *const all[] = { "duck-feathers", "damaged-hair" };
	const gfloat       corners[12] = { 0.0f, 0.0f, 0.0f, 0.4f, 0.0f, 0.0f, 0.4f, -0.4f, 0.0f, 0.0f, -0.4f, 0.0f };
	const guint32      triangles[6] = { 0, 2, 1, 0, 3, 2 };
	const gfloat       fall[3] = { 0.0f, -2.0f, -3.0f };
	guint              k, i;

	for (k = 0; k < 2; k++)
	{
		g_autoptr(LrgMeshData)     pane = lrg_mesh_data_new_from_triangles (corners, 12, triangles, 6, NULL);
		g_autoptr(LrgSurfaceDrops) drops = lrg_surface_drops_new (pane, NULL, 0.02f, 2000, NULL);
		g_autoptr(LrgCoatWater)    coat = hang (all[k]);
		LrgSurfaceDropsTotals      t;
		LrgCoatTotals              c;

		lrg_coat_water_set_drops (coat, drops);
		for (i = 0; i < 120; i++)
		{
			(void) lrg_surface_drops_add_rain (drops, fall, 0.05, 1.0 / 60.0);
			lrg_surface_drops_advance (drops, 1.0 / 60.0);
			lrg_coat_water_advance (coat, 1.0 / 60.0);
		}
		lrg_surface_drops_get_totals (drops, &t);
		lrg_coat_water_get_totals (coat, &c);
		g_test_message ("%s: %.2f g on it, %.2f g drunk, %.2f g in the coat", all[k], 1e6 * (t.drops + t.film), 1e6 * t.drunk, 1e3 * (c.fibre + c.between));
		if (k == 0)
		{
			g_assert_cmpfloat (t.drunk, ==, 0.0);
			g_assert_cmpfloat (t.drops, >, 0.0);
		}
		else
		{
			g_assert_cmpfloat (t.drunk, >, 0.5 * (t.added - t.left - t.falling));
			g_assert_cmpfloat_with_epsilon (t.drunk * 998.0, c.arrived, 0.02 * c.arrived);
		}
		lrg_coat_water_set_drops (coat, NULL);
	}
}

/* nobody near: the condition takes over and gives back */
static void
test_condition (void)
{
	const gfloat                   at[3] = { 0.1f, -0.1f, 0.0f }, eye[3] = { 0, 0, 1 };
	g_autoptr(LrgCoatWater)        dog = hang ("dog-coat");
	g_autoptr(LrgConditionKinds)   kinds = lrg_condition_kinds_new ();
	g_autoptr(LrgConditionStore)   store = lrg_condition_store_new (kinds, 0.0);
	LrgConditionThing              thing = { 0 };
	gdouble                        before, gave, took;

	lrg_substance_parts_set (lrg_substance_parts_get_default (), "soaking", LRG_SUBSTANCE_SWITCH_ON);
	thing.surface = lrg_coat_water_get_surface (dog);
	thing.place = lrg_condition_store_add_place (store);
	(void) lrg_condition_traits_init (&thing.traits, NULL, (gpointer) "dog-coat", 0.025);
	lrg_condition_store_add (store, 7, &thing);
	lrg_condition_store_update (store, 0.0, eye, 3);
	(void) lrg_coat_water_splash (dog, at, 0.1, 0.05, 3.0);
	pass (dog, 2.0, 0.1);
	before = kept (dog);
	gave = lrg_coat_water_rest_in_condition (dog, store, 7);
	g_assert_cmpfloat_with_epsilon (gave + kept (dog), before, 1e-3 * before);
	g_assert_cmpfloat (gave, >, 0.9 * before);
	took = lrg_coat_water_wake_from_condition (dog, store, 7);
	g_assert_cmpfloat_with_epsilon (took, gave, 0.02 * gave);
	balance (dog);
	/* a day later there is nothing to give back */
	(void) lrg_coat_water_rest_in_condition (dog, store, 7);
	lrg_condition_store_update (store, 3.0 * 86400.0, eye, 3);
	g_assert_cmpfloat (lrg_coat_water_wake_from_condition (dog, store, 7), <, 0.02 * gave);
	lrg_substance_parts_set (lrg_substance_parts_get_default (), "soaking", LRG_SUBSTANCE_SWITCH_UNSAID);
}

/* the constants of the part are those of the laws */
static void
test_part (void)
{
	g_autoptr(LrgEntity3D)  thing = lrg_entity3d_new_with_name ("dog");
	g_autoptr(LrgCoatWater) dog = hang ("dog-coat");
	g_auto(GStrv)           settings = lrg_substance_part_list_settings ("coats");
	g_autofree gchar       *cost = lrg_substance_part_describe_cost ("coats");
	const gdouble           held = lrg_coat_law_get_held (lrg_coat_water_get_traits (dog));

	g_assert_false (lrg_substance_part_is_on (NULL, "coats"));
	g_assert_cmpuint (g_strv_length (settings), >=, 10);
	g_assert_nonnull (cost);
	lrg_coat_water_set_owner (dog, NULL);
	g_assert_cmpfloat (lrg_coat_law_get_held (lrg_coat_water_get_traits (dog)), ==, held);
	g_assert_true (lrg_substance_parts_set_setting (lrg_substance_parts_ensure (G_OBJECT (thing)), "coats", "packing", "0.9", NULL));
	lrg_coat_water_set_owner (dog, G_OBJECT (thing));
	g_assert_cmpfloat (lrg_coat_law_get_held (lrg_coat_water_get_traits (dog)), <, 0.3 * held);
}

/* -m perf */
static void
test_cost (void)
{
	const guint sizes[] = { 16, 32, 64 };
	guint       k, i;

	if (!g_test_perf ())
		return;
	for (k = 0; k < 3; k++)
	{
		g_autoptr(LrgConditionSurface) skin = lrg_condition_surface_new_grid (sizes[k], sizes[k], 0.6, 0.6);
		LrgCoatTraits                  traits;
		g_autoptr(LrgCoatWater)        coat = NULL;
		gint64                         wet, dry, start;

		lrg_coat_traits_init (&traits, NULL, (gpointer) "dog-coat");
		coat = lrg_coat_water_new (skin, &traits);
		start = g_get_monotonic_time ();
		for (i = 0; i < 600; i++)
			lrg_coat_water_advance (coat, 1.0 / 60.0);
		dry = g_get_monotonic_time () - start;
		(void) lrg_coat_water_splash (coat, NULL, 0.0, 2.0, 3.0);
		start = g_get_monotonic_time ();
		for (i = 0; i < 600; i++)
			lrg_coat_water_advance (coat, 1.0 / 60.0);
		wet = g_get_monotonic_time () - start;
		g_print ("%u spots: dry %.1f us a step, wet %.1f us\n", sizes[k] * sizes[k], dry / 600.0, wet / 600.0);
	}
}

int
main (int    argc,
      char **argv)
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/coat-water/bucket", test_bucket);
	g_test_add_func ("/coat-water/pond", test_pond);
	g_test_add_func ("/coat-water/grease", test_grease);
	g_test_add_func ("/coat-water/dog", test_dog);
	g_test_add_func ("/coat-water/down", test_down);
	g_test_add_func ("/coat-water/damp", test_damp);
	g_test_add_func ("/coat-water/robust", test_robust);
	g_test_add_func ("/coat-water/save", test_save);
	g_test_add_func ("/coat-water/looks", test_looks);
	g_test_add_func ("/coat-water/drops", test_drops);
	g_test_add_func ("/coat-water/sheet", test_sheet);
	g_test_add_func ("/coat-water/opens", test_opens);
	g_test_add_func ("/coat-water/condition", test_condition);
	g_test_add_func ("/coat-water/part", test_part);
	g_test_add_func ("/coat-water/cost", test_cost);
	return g_test_run ();
}
