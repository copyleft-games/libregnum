/* test-surface-drops-join.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgSurfaceDrops with what they are joined to: a material, a condition, a surface
 * under a sleeve, a roof, a level that goes down; and that nothing is lost between
 * any of them.
 */

#include <math.h>
#include <string.h>
#include <libregnum.h>
#include "lrg-physics-check.h"

/* Upright, facing +z, its middle at @z. */
static LrgMeshData *
new_wall (gfloat side,
          gfloat z)
{
	const gfloat  h = 0.5f * side;
	const gfloat  p[12] = { -h, -h, z, h, -h, z, h, h, z, -h, h, z };
	const guint32 t[6] = { 0, 1, 2, 0, 2, 3 };

	return lrg_mesh_data_new_from_triangles (p, 12, t, 6, NULL);
}

static void
run (LrgSurfaceDrops *d,
     gdouble          seconds)
{
	guint n = (guint) (seconds * 60.0 + 0.5);

	while (n-- > 0)
		lrg_surface_drops_advance (d, 1.0 / 60.0);
}

/* m3 and kg: all that came is somewhere. */
static void
check_sum (LrgSurfaceDrops *d)
{
	LrgSurfaceDropsTotals t;

	lrg_surface_drops_get_totals (d, &t);
	g_assert_cmpfloat (fabs (t.drops + t.film + t.falling + t.drunk + t.dried + t.left - t.added), <=, 2e-6 * t.added + 1e-17);
	g_assert_cmpfloat (fabs (t.stain + t.crust + t.stain_left - t.stain_added - t.residue), <=, 1e-5 * (t.stain_added + t.residue) + 1e-15);
}

static gdouble
half_known (gpointer     substance,
            const gchar *property,
            gdouble      temperature,
            gdouble      wetness,
            gdouble      rate)
{
	return g_str_equal (property, "water-angle") ? 100.0 : g_str_equal (property, "water-angle-spread") ? 30.0 : NAN;
}

/* "water-angle" is the advancing angle, by the spread less is the receding one: a
 * new drop stands at the first, one that dries draws back at the second. */
static void
test_angles (void)
{
	g_autoptr(LrgMeshData)     mesh = new_wall (0.1f, 0.0f);
	g_autoptr(LrgSurfaceDrops) d = lrg_surface_drops_new (mesh, NULL, 0.0f, 100, NULL);
	const gfloat               none[3] = { 0.0f, 0.0f, 0.0f };
	const LrgSurfaceDrop      *o;
	gfloat                     wide;
	guint                      n;

	lrg_surface_drops_set_gravity (d, none);
	lrg_surface_drops_set_substance (d, half_known, NULL, 0.001);
	g_assert_true (lrg_surface_drops_add (d, none, 0.01f, 2e-9, NULL, 0.0f));
	run (d, 0.1);
	o = lrg_surface_drops_get_drops (d, &n);
	g_assert_cmpuint (n, ==, 1);
	g_assert_cmpfloat (fabsf (o->angle - 100.0f), <, 1.0f);
	wide = o->radius;
	/* it dries with its edge where it is, until the angle there is 70 */
	lrg_surface_drops_set_air (d, 0.05, 0.02);
	while ((o = lrg_surface_drops_get_drops (d, &n)) != NULL && n == 1 && o->radius > 0.97f * wide)
		lrg_surface_drops_advance (d, 0.1);
	g_assert_cmpuint (n, ==, 1);
	g_test_message ("it draws back at %.1f degrees", o->angle);
	g_assert_cmpfloat (fabsf (o->angle - 70.0f), <, 1.5f);
	check_sum (d);
}

static void
test_material (void)
{
	static const struct
	{
		const gchar *material;
		const gchar *liquid;
	} pairs[] = { { "skin", NULL }, { "window-glass", NULL }, { "waxed-cotton", NULL }, { "polyethylene", "glycerol" }, { "skin", "blood" } };
	g_autoptr(LrgMeshData) mesh = new_wall (0.1f, 0.0f);
	guint                  i;

	for (i = 0; i < G_N_ELEMENTS (pairs); i++)
	{
		g_autoptr(LrgLiquid)       liquid = lrg_liquid_new_preset (pairs[i].liquid);
		g_autoptr(LrgSurfaceDrops) d = lrg_surface_drops_new (mesh, liquid, 0.0f, 100, NULL);
		LrgSubstanceLibrary       *library = lrg_substance_library_get_default ();
		LrgSubstance              *s = lrg_substance_library_get (library, pairs[i].material, NULL);
		const gfloat               none[3] = { 0.0f, 0.0f, 0.0f };
		const LrgSurfaceDrop      *o;
		gdouble                    want;
		guint                      n;

		g_assert_nonnull (s);
		want = lrg_substance_library_get_liquid_angle (library, s, pairs[i].liquid != NULL ? pairs[i].liquid : "water", liquid);
		lrg_surface_drops_set_gravity (d, none);
		g_assert_true (lrg_surface_drops_set_material (d, pairs[i].material, pairs[i].liquid, 0.001));
		g_assert_true (lrg_surface_drops_add (d, none, 0.01f, 2e-9, NULL, 0.0f));
		o = lrg_surface_drops_get_drops (d, &n);
		g_test_message ("%s on %s: %.1f degrees", pairs[i].liquid != NULL ? pairs[i].liquid : "water", pairs[i].material, want);
		if (want >= 5.0)
		{
			g_assert_cmpuint (n, ==, 1);
			g_assert_cmpfloat (fabs (o->angle - want), <, 1.0);
		}
	}
	{
		g_autoptr(LrgSurfaceDrops) d = lrg_surface_drops_new (mesh, NULL, 0.0f, 100, NULL);

		g_assert_false (lrg_surface_drops_set_material (d, "no such thing", NULL, 0.001));
	}
}

/* Blood leaves its cells and salts, muddy water its mud; and clean water that runs
 * over it takes a lane of it along. */
static void
test_residue (void)
{
	g_autoptr(LrgMeshData)     mesh = new_wall (0.2f, 0.0f);
	g_autoptr(LrgSurfaceDrops) d = lrg_surface_drops_new (mesh, NULL, 0.005f, 500, NULL);
	LrgSurfaceDropsTotals      t;
	guint                      i;
	gdouble                    dry;

	lrg_surface_drops_set_angles (d, 60.0, 20.0);
	lrg_surface_drops_set_solids (d, 200.0);
	g_assert_cmpfloat (lrg_surface_drops_get_solids (d), ==, 200.0);
	for (i = 0; i < 40; i++)
	{
		const gfloat at[3] = { -0.08f + 0.004f * (gfloat) i, 0.0f, 0.0f };

		g_assert_true (lrg_surface_drops_add (d, at, 0.01f, 1e-9, NULL, 10.0f));
	}
	lrg_surface_drops_set_air (d, 0.05, 0.05);
	for (i = 0; i < 4000; i++)
		lrg_surface_drops_advance (d, 0.1);
	lrg_surface_drops_get_totals (d, &t);
	check_sum (d);
	g_test_message ("%.3f mg dry, of %.3f", t.crust * 1e6, (40e-9 * 210.0) * 1e6);
	g_assert_cmpfloat (t.drops + t.film, <, 1e-12);
	g_assert_cmpfloat (fabs (t.crust - 40e-9 * 210.0), <, 1e-3 * 40e-9 * 210.0);
	/* and now it rains, drops of 30 ul from above */
	dry = t.crust;
	lrg_surface_drops_set_air (d, 0.0, 0.0);
	lrg_surface_drops_set_solids (d, 0.0);
	for (i = 0; i < 10; i++)
	{
		const gfloat at[3] = { 0.0f, 0.07f, 0.0f };

		g_assert_true (lrg_surface_drops_add (d, at, 0.01f, 30e-9, NULL, 0.0f));
		run (d, 2.0);
	}
	lrg_surface_drops_get_totals (d, &t);
	check_sum (d);
	g_test_message ("a lane takes %.0f %% of it along", 100.0 * (1.0 - t.crust / dry));
	g_assert_cmpfloat (t.crust, <, 0.99 * dry);
	g_assert_cmpfloat (t.crust, >, 0.5 * dry);
}

/* What there is in all, in a condition and on it, kg. */
static gdouble
in_all (LrgSurfaceDrops   *d,
        LrgConditionStore *store)
{
	LrgConditionKinds    *kinds = lrg_condition_store_get_kinds (store);
	const LrgCondition   *c = lrg_condition_store_look (store, 1);
	const gint            water = lrg_condition_kinds_find_channel (kinds, LRG_CONDITION_WATER);
	const gint            film = lrg_condition_kinds_find_channel (kinds, "film");
	LrgSurfaceDropsTotals t;

	lrg_surface_drops_get_totals (d, &t);
	return (t.drops + t.film + t.falling) * lrg_surface_drops_get_liquid (d)->density +
	       lrg_condition_get_area (c) * (lrg_condition_get (c, (guint) water) + (film >= 0 ? lrg_condition_get (c, (guint) film) : 0.0));
}

/* A glass of water over cotton: from drops into the cloth, all of it; nobody looks,
 * and the condition has what lies on it; somebody looks again, and it is back. */
static void
test_condition (void)
{
	g_autoptr(LrgMeshData)         mesh = new_wall (0.4f, 0.0f);
	g_autoptr(LrgConditionKinds)   kinds = lrg_condition_kinds_new ();
	g_autoptr(LrgConditionStore)   store = lrg_condition_store_new (kinds, 0.0);
	g_autoptr(LrgConditionSurface) shape = lrg_condition_surface_new_mesh (lrg_mesh_data_get_positions (mesh, NULL), 12, NULL, lrg_mesh_data_get_indices (mesh, NULL), 6, 1024, NULL);
	g_autoptr(LrgSurfaceDrops)     d = lrg_surface_drops_new (mesh, NULL, 0.012f, 3000, NULL);
	LrgConditionThing              shirt;
	const LrgCondition            *c;
	const gint                     water = lrg_condition_kinds_find_channel (kinds, LRG_CONDITION_WATER);
	const gint                     mud = lrg_condition_kinds_find_layer (kinds, "mud");
	const gfloat                   eye[3] = { 0.0f, 0.0f, 1.0f };
	LrgSurfaceDropsTotals          t;
	gdouble                        came = 0.0;
	gdouble                        all;
	gdouble                        there;
	gdouble                        back;
	guint                          i;

	/* off: nobody takes anything over, and it is all kept here */
	{
		g_autoptr(LrgSurfaceDrops) alone = lrg_surface_drops_new (mesh, NULL, 0.012f, 3000, NULL);
		const gfloat               at[3] = { 0.0f, 0.0f, 0.0f };

		g_assert_true (lrg_surface_drops_set_material (alone, "cotton", NULL, 4e-4));
		lrg_surface_drops_set_condition (alone, store, 1, shape, NULL);
		g_assert_true (lrg_surface_drops_add (alone, at, 0.01f, 40e-9, NULL, 0.0f));
		run (alone, 3.0);
		lrg_surface_drops_get_totals (alone, &t);
		g_assert_cmpfloat (t.drunk, >, 10e-9);
		g_assert_cmpfloat (lrg_surface_drops_rest_in_condition (alone), ==, 0.0);
		check_sum (alone);
	}
	lrg_substance_parts_set (lrg_substance_parts_get_default (), "soaking", LRG_SUBSTANCE_SWITCH_ON);
	memset (&shirt, 0, sizeof shirt);
	shirt.surface = shape;
	g_assert_true (lrg_condition_traits_init (&shirt.traits, NULL, (gpointer) "cotton", 4e-4));
	lrg_condition_store_add (store, 1, &shirt);
	lrg_condition_store_update (store, 0.0, eye, 3);
	g_assert_true (lrg_surface_drops_set_material (d, "cotton", NULL, 4e-4));
	lrg_surface_drops_set_condition (d, store, 1, shape, NULL);
	for (i = 0; i < 60; i++)
	{
		const gfloat at[3] = { 0.1f * sinf ((gfloat) i), 0.08f * cosf (1.7f * (gfloat) i), 0.0f };

		g_assert_true (lrg_surface_drops_add (d, at, 0.01f, 40e-9, NULL, 500.0f));
		came += 40e-9 * lrg_surface_drops_get_liquid (d)->density;
		run (d, 0.05);
	}
	run (d, 5.0);
	/* what was drunk since the last talk goes over */
	(void) lrg_surface_drops_wake_from_condition (d);
	c = lrg_condition_store_look (store, 1);
	there = lrg_condition_get (c, (guint) water) * lrg_condition_get_area (c);
	lrg_surface_drops_get_totals (d, &t);
	/* what lies on cotton is the condition's too */
	there += lrg_condition_get (c, (guint) lrg_condition_kinds_find_channel (kinds, LRG_CONDITION_FILM)) * lrg_condition_get_area (c);
	all = (t.drunk + t.left) * lrg_surface_drops_get_liquid (d)->density;
	g_test_message ("%.3f g came; %.3f g are in the cotton, %.3f g on it, %.3f g fell; mud %.3f mg", came * 1e3, there * 1e3, (t.drops + t.film) * 998.2e3,
	                t.left * 998.2e3, 1e6 * lrg_condition_get_layer (c, 0, -1, NULL, NULL) * lrg_condition_get_area (c));
	g_assert_cmpfloat (there, >, 0.9 * came);
	g_assert_cmpfloat (fabs (all - there), <, 1e-3 * all);
	g_assert_cmpint (mud, >=, 0);
	{
		guint         kind = 0;
		const gdouble much = lrg_condition_get_layer (c, 0, -1, &kind, NULL) * lrg_condition_get_area (c);

		g_assert_cmpuint (kind, ==, (guint) mud);
		g_assert_cmpfloat (fabs (much + t.stain + t.crust - t.stain_added), <, 0.02 * t.stain_added);
	}
	check_sum (d);
	/* wetness is told where it is, not all over */
	g_assert_cmpfloat (lrg_condition_get_at (c, (guint) water, lrg_condition_surface_find_cell (shape, (const gfloat[3]) { 0.0f, 0.08f, 0.0f })), >,
	                   10.0 * lrg_condition_get_at (c, (guint) water, lrg_condition_surface_find_cell (shape, (const gfloat[3]) { 0.18f, 0.18f, 0.0f })));

	/* a waxed one keeps it on it */
	{
		g_autoptr(LrgSurfaceDrops) w = lrg_surface_drops_new (mesh, NULL, 0.012f, 3000, NULL);
		LrgSurfaceDropsTotals      s;
		gdouble                    before;
		gdouble                    after;

		lrg_condition_store_remove (store, 1, TRUE);
		g_assert_true (lrg_condition_traits_init (&shirt.traits, NULL, (gpointer) "waxed-cotton", 4e-4));
		lrg_condition_store_add (store, 1, &shirt);
		lrg_condition_store_update (store, 0.0, eye, 3);
		g_assert_true (lrg_surface_drops_set_material (w, "waxed-cotton", NULL, 4e-4));
		lrg_surface_drops_set_condition (w, store, 1, shape, NULL);
		for (i = 0; i < 100; i++)
		{
			const gfloat at[3] = { 0.15f * sinf ((gfloat) i), 0.15f * cosf (1.7f * (gfloat) i), 0.0f };

			g_assert_true (lrg_surface_drops_add (w, at, 0.01f, 4e-9, NULL, 0.0f));
		}
		run (w, 1.0);
		before = 100 * 4e-9 * lrg_surface_drops_get_liquid (w)->density;
		back = lrg_surface_drops_rest_in_condition (w);
		lrg_surface_drops_get_totals (w, &s);
		after = in_all (w, store);
		g_test_message ("%.4f g before, %.4f with the condition; %.4f g stayed here", before * 1e3, after * 1e3, (s.drops + s.film) * 998.2e3);
		g_assert_cmpfloat (back, >, 0.0);
		g_assert_cmpfloat (fabs (after - before), <, 2e-3 * before);
		g_assert_cmpfloat (lrg_surface_drops_wake_from_condition (w), >, 0.0);
		g_assert_cmpfloat (fabs (in_all (w, store) - before), <, 2e-3 * before);
		check_sum (w);
		g_assert_cmpfloat (lrg_surface_drops_get_condition_temperature (w), >, 250.0);
	}
	lrg_substance_parts_set (lrg_substance_parts_get_default (), "soaking", LRG_SUBSTANCE_SWITCH_UNSAID);
	lrg_surface_drops_set_condition (d, NULL, 0, NULL, NULL);
	g_assert_true (isnan (lrg_surface_drops_get_condition_temperature (d)));
	g_assert_cmpfloat (lrg_surface_drops_rest_in_condition (d), ==, 0.0);
}

/* A dry sleeve on a wet arm drinks; a soaked one on a dry arm wets it.  Where they
 * do not touch nothing happens. */
static void
test_sleeve (void)
{
	g_autoptr(LrgMeshData) arm = new_wall (0.1f, 0.0f);
	guint                  turn;

	for (turn = 0; turn < 3; turn++)
	{
		g_autoptr(LrgMeshData)     cloth = new_wall (0.1f, turn == 2 ? 0.01f : 0.0008f);
		g_autoptr(LrgSurfaceDrops) skin = lrg_surface_drops_new (arm, NULL, 0.006f, 2000, NULL);
		g_autoptr(LrgSurfaceDrops) sleeve = lrg_surface_drops_new (cloth, NULL, 0.006f, 2000, NULL);
		const gfloat               none[3] = { 0.0f, 0.0f, 0.0f };
		LrgSurfaceDropsTotals      t[2];
		gdouble                    all;
		guint                      i;

		lrg_surface_drops_set_angles (skin, 80.0, 40.0);
		lrg_surface_drops_set_soaking (sleeve, 0.05, 0.25);
		lrg_surface_drops_set_under (sleeve, skin, 0.002);
		/* or it would run together at the lower edge */
		lrg_surface_drops_set_gravity (skin, none);
		lrg_surface_drops_set_gravity (sleeve, none);
		if (turn == 1)
			lrg_surface_drops_add_film (sleeve, NULL, 0.0f, 0.00024, 0.0f);
		else
			lrg_surface_drops_add_film (skin, NULL, 0.0f, 0.00005, 0.0f);
		all = turn == 1 ? 0.00024 * 0.01 : 0.00005 * 0.01;
		/* cloth gives nothing off before it is seven tenths full: with 0.05 kg/(m2 s^1/2)
		 * that takes (0.175 / 0.05)^2 = 12 s, and longer where beads cover only a part */
		for (i = 0; i < 60 * (turn == 1 ? 40 : 4); i++)
		{
			lrg_surface_drops_advance (skin, 1.0 / 60.0);
			lrg_surface_drops_advance (sleeve, 1.0 / 60.0);
		}
		lrg_surface_drops_get_totals (skin, &t[0]);
		lrg_surface_drops_get_totals (sleeve, &t[1]);
		g_test_message ("they touch by %.2f: %.1f ul on the arm, %.1f in the sleeve, %.1f on it", lrg_surface_drops_get_touching (sleeve),
		                (t[0].drops + t[0].film) * 1e9, t[1].drunk * 1e9, (t[1].drops + t[1].film) * 1e9);
		check_sum (skin);
		check_sum (sleeve);
		/* the falling and fallen are in both sums as well */
		g_assert_cmpfloat (t[0].drops + t[0].film + t[1].drunk + t[1].drops + t[1].film, <=, 1.0001 * all);
		if (turn == 0)
		{
			g_assert_cmpfloat (lrg_surface_drops_get_touching (sleeve), >, 0.95);
			g_assert_cmpfloat (t[1].drunk, >, 0.95 * all);
		}
		else if (turn == 1)
			g_assert_cmpfloat (t[0].film + t[0].drops, >, 1e-8);
		else
		{
			g_assert_cmpfloat (lrg_surface_drops_get_touching (sleeve), ==, 0.0);
			g_assert_cmpfloat (t[1].added, ==, 0.0);
		}
		lrg_surface_drops_set_under (sleeve, NULL, 0.0);
		g_assert_cmpfloat (lrg_surface_drops_get_touching (sleeve), ==, 0.0);
	}
}

static gboolean
roof (const gfloat *point,
      const gfloat *way,
      gpointer      data)
{
	(*(guint *) data)++;
	g_assert_cmpfloat (fabsf (way[1] + 1.0f), <, 1e-5f);
	return point[0] < 0.0f;
}

/* Under a roof it stays dry; and so does the lower of two plates of one mesh. */
static void
test_shelter (void)
{
	const gfloat               p[24] = { -0.1f, 0.0f, 0.1f, 0.1f, 0.0f, 0.1f, 0.1f, 0.0f, -0.1f, -0.1f, 0.0f, -0.1f,
		                                 -0.1f, 0.3f, 0.0f, 0.1f, 0.3f, 0.0f, 0.1f, 0.3f, -0.1f, -0.1f, 0.3f, -0.1f };
	const guint32              t[12] = { 0, 1, 2, 0, 2, 3, 4, 5, 6, 4, 6, 7 };
	g_autoptr(LrgMeshData)     mesh = lrg_mesh_data_new_from_triangles (p, 24, t, 12, NULL);
	g_autoptr(LrgSurfaceDrops) d = lrg_surface_drops_new (mesh, NULL, 0.0f, 5000, NULL);
	const gfloat               down[3] = { 0.0f, -8.0f, 0.0f };
	const LrgSurfaceDrop      *o;
	guint                      where[2][2][2] = { { { 0 } } };
	guint                      asked = 0;
	guint                      n;
	guint                      i;

	lrg_surface_drops_set_shelter (d, roof, &asked, NULL);
	for (i = 0; i < 200; i++)
		(void) lrg_surface_drops_add_rain (d, down, 0.01, 0.02);
	o = lrg_surface_drops_get_drops (d, &n);
	for (i = 0; i < n; i++)
		where[o[i].position[1] > 0.1f][o[i].position[0] > 0.0f][o[i].position[2] > 0.0f]++;
	g_test_message ("above %u and %u; below, open %u and %u, covered %u and %u", where[1][0][0], where[1][1][0], where[0][0][1], where[0][1][1], where[0][0][0],
	                where[0][1][0]);
	g_assert_cmpuint (asked, >, 0);
	g_assert_cmpuint (where[1][0][0] + where[0][0][1] + where[0][0][0], ==, 0);
	g_assert_cmpuint (where[1][1][0], >, 20);
	g_assert_cmpuint (where[0][1][1], >, 20);
	g_assert_cmpuint (where[0][1][0], ==, 0);
}

/* A flood that goes down leaves the walls wet, as thick as Landau and Levich have it
 * for its speed. */
static void
test_flood (void)
{
	g_autoptr(LrgMeshData)     mesh = new_wall (0.4f, 0.0f);
	g_autoptr(LrgSurfaceDrops) d = lrg_surface_drops_new (mesh, NULL, 0.01f, 5000, NULL);
	const gdouble              speed = 0.02;
	const gdouble              l = lrg_sessile_get_capillary_length (lrg_surface_drops_get_liquid (d), 9.81);
	const LrgLiquid           *w = lrg_surface_drops_get_liquid (d);
	LrgSurfaceDropsTotals      t;
	guint                      i;

	lrg_surface_drops_set_angles (d, 40.0, 0.0);
	lrg_surface_drops_set_bath (d, 0.15f);
	run (d, 0.1);
	lrg_surface_drops_get_totals (d, &t);
	g_assert_cmpfloat (t.added, ==, 0.0);
	for (i = 1; i <= 600; i++)
	{
		lrg_surface_drops_set_bath (d, 0.15f - (gfloat) (speed * i / 60.0));
		lrg_surface_drops_advance (d, 1.0 / 60.0);
	}
	lrg_surface_drops_get_totals (d, &t);
	physics_check ("drops", "Film a level leaves on a wall that goes down 2 cm/s", "Landau and Levich 1942", "um",
	               1e6 * 0.944 * l * pow (w->viscosity * speed / w->surface_tension, 2.0 / 3.0), 1e6 * t.added / (0.4 * 0.2), 1.0);
	check_sum (d);
	/* it ran out all at once: what was under is wet too */
	lrg_surface_drops_set_bath (d, -G_MAXFLOAT);
	lrg_surface_drops_advance (d, 1.0 / 60.0);
	{
		LrgSurfaceDropsTotals s;

		lrg_surface_drops_get_totals (d, &s);
		g_assert_cmpfloat (s.added, >, 1.2 * t.added);
	}
}

/* Each constant does what it says, and nonsense is the real one. */
static void
test_constants (void)
{
	static const gchar *const names[] = { "run-speed", "grip", "moving-grip", "slip", "edge-friction", "tear", "holes", "wind-drag", "wind-grip", "splash", "wash" };
	g_autoptr(LrgMeshData)    mesh = new_wall (0.4f, 0.0f);
	gfloat                    way[3];
	guint                     i;
	guint                     n;

	for (i = 0; i < 3; i++)
	{
		g_autoptr(LrgSurfaceDrops) d = lrg_surface_drops_new (mesh, NULL, 0.0f, 200, NULL);
		const gfloat               at[3] = { 0.0f, 0.18f, 0.0f };
		const LrgSurfaceDrop      *o;
		guint                      k;

		lrg_surface_drops_set_angles (d, 80.0, 60.0);
		lrg_surface_drops_set_unevenness (d, 0.0);
		for (k = 0; k < G_N_ELEMENTS (names); k++)
		{
			const gdouble real = lrg_surface_drops_get_constant (d, names[k]);
			g_autofree gchar *words = NULL;

			g_assert_true (isfinite (real));
			g_assert_true (lrg_surface_drops_set_constant (d, names[k], real * 0.5));
			g_assert_cmpfloat_with_epsilon (lrg_surface_drops_get_constant (d, names[k]), real * 0.5, 1e-9 * real);
			g_assert_true (lrg_surface_drops_set_constant (d, names[k], NAN));
			g_assert_cmpfloat (lrg_surface_drops_get_constant (d, names[k]), ==, real);
			g_type_ensure (LRG_TYPE_SURFACE_DROPS_COMPONENT);
			g_type_class_unref (g_type_class_ref (LRG_TYPE_SURFACE_DROPS_COMPONENT));
			words = lrg_substance_part_describe ("drops", names[k]);
			g_assert_nonnull (words);
			g_assert_cmpfloat (lrg_substance_part_get_setting (NULL, "drops", names[k]), ==, real);
		}
		g_assert_false (lrg_surface_drops_set_constant (d, "colour", 1.0));
		g_assert_true (isnan (lrg_surface_drops_get_constant (d, "colour")));
		if (i == 1)
			lrg_surface_drops_set_constant (d, "run-speed", 0.25);
		if (i == 2)
			lrg_surface_drops_set_constant (d, "grip", 10.0);
		g_assert_true (lrg_surface_drops_add (d, at, 0.01f, 40e-9, NULL, 0.0f));
		run (d, 0.25);
		o = lrg_surface_drops_get_drops (d, &n);
		way[i] = 0.18f - o->position[1];
	}
	g_test_message ("%.1f mm, a quarter as fast %.1f, holding ten times as hard %.1f", way[0] * 1e3, way[1] * 1e3, way[2] * 1e3);
	g_assert_cmpfloat (way[1], <, 0.6f * way[0]);
	g_assert_cmpfloat (way[1], >, 0.001f);
	g_assert_cmpfloat (fabsf (way[2]), <, 1e-5f);
}

/* The angles differ from place to place, and only there where it was asked for. */
static void
test_patches (void)
{
	g_autoptr(LrgMeshData)     mesh = new_wall (0.4f, 0.0f);
	const gfloat               none[3] = { 0.0f, 0.0f, 0.0f };
	gdouble                    least[2];
	gdouble                    most[2];
	guint                      i;
	guint                      k;

	for (i = 0; i < 2; i++)
	{
		g_autoptr(LrgSurfaceDrops) d = lrg_surface_drops_new (mesh, NULL, 0.01f, 400, NULL);
		const LrgSurfaceDrop      *o;
		guint                      n;

		lrg_surface_drops_set_gravity (d, none);
		lrg_surface_drops_set_angles (d, 80.0, 60.0);
		lrg_surface_drops_set_patches (d, 0.03, i == 0 ? 0.0 : 0.6);
		for (k = 0; k < 100; k++)
		{
			const gfloat at[3] = { -0.18f + 0.04f * (gfloat) (k % 10), -0.18f + 0.04f * (gfloat) (k / 10), 0.0f };

			g_assert_true (lrg_surface_drops_add (d, at, 0.01f, 2e-9, NULL, 0.0f));
		}
		run (d, 0.1);
		o = lrg_surface_drops_get_drops (d, &n);
		g_assert_cmpuint (n, >, 90);
		least[i] = 180.0;
		most[i] = 0.0;
		for (k = 0; k < n; k++)
		{
			least[i] = MIN (least[i], o[k].angle);
			most[i] = MAX (most[i], o[k].angle);
		}
		check_sum (d);
	}
	g_test_message ("angles %.0f to %.0f, with patches %.0f to %.0f", least[0], most[0], least[1], most[1]);
	g_assert_cmpfloat (most[0] - least[0], <, 1.0);
	g_assert_cmpfloat (most[1] - least[1], >, 20.0);
	g_assert_cmpfloat (most[1], <, 100.0);
}

static void
lift (LrgSurfaceDrops      *self,
      const LrgSurfaceDrop *drop,
      gfloat                x,
      gfloat                y,
      gfloat                z,
      gdouble               dt,
      LrgSurfaceDropsPull  *pull,
      gpointer              user_data)
{
	guint *asked = user_data;

	(*asked)++;
	pull->y += (gfloat) (2.0 * 9.81 * 998.2 * drop->volume);
}

/* A pull against the weight; and drops that fall from somewhere else onto it. */
static void
test_pull (void)
{
	g_autoptr(LrgMeshData)     mesh = new_wall (0.4f, 0.0f);
	g_autoptr(LrgSurfaceDrops) d = lrg_surface_drops_new (mesh, NULL, 0.01f, 400, NULL);
	const gfloat               at[3] = { 0.0f, 0.0f, 0.0f };
	const gfloat               before[3] = { 0.0f, -0.1f, 0.2f };
	const gfloat               onto[3] = { 0.0f, 0.2f, -2.0f };
	const LrgSurfaceDrop      *o;
	LrgSurfaceDropsTotals      t;
	guint                      asked = 0;
	guint                      n;

	lrg_surface_drops_set_angles (d, 70.0, 50.0);
	lrg_surface_drops_add_pull (d, "lift", lift, &asked, NULL);
	g_assert_true (lrg_surface_drops_add (d, at, 0.01f, 40e-9, NULL, 0.0f));
	run (d, 0.5);
	o = lrg_surface_drops_get_drops (d, &n);
	g_assert_cmpuint (n, >, 0);
	g_assert_cmpuint (asked, >, 20);
	g_assert_cmpfloat (o[0].position[1], >, 0.02f);
	lrg_surface_drops_add_rule (d, "lift", NULL, NULL, NULL);
	lrg_surface_drops_wipe (d, NULL, 0.0f);
	lrg_surface_drops_add_falling (d, before, onto, 20e-9, 0.0f);
	(void) lrg_surface_drops_get_falling (d, &n);
	g_assert_cmpuint (n, ==, 1);
	run (d, 0.3);
	lrg_surface_drops_get_totals (d, &t);
	g_assert_cmpfloat (t.drops + t.film, >, 10e-9);
	lrg_surface_drops_add_falling (d, before, onto, NAN, 0.0f);
	check_sum (d);
}

static gboolean
take_all (const gfloat *from,
          const gfloat *to,
          gdouble       volume,
          const gfloat *velocity,
          gpointer      user_data)
{
	*(gdouble *) user_data += volume;
	return TRUE;
}

/* What one gives the other gets, to a particle. */
static void
test_particles (void)
{
	g_autoptr(LrgLiquid)          water = lrg_liquid_new_preset ("water");
	const gfloat                  min[3] = { -0.05f, 0.0f, -0.05f };
	const gfloat                  size[3] = { 0.1f, 0.1f, 0.1f };
	const gfloat                  max[3] = { 0.05f, 0.1f, 0.05f };
	const gfloat                  at[3] = { 0.0f, 0.05f, 0.0f };
	const gfloat                  out[3] = { 0.0f, 0.5f, 0.0f };
	g_autoptr(LrgLiquidParticles) p = lrg_liquid_particles_new (water, min, size, 0.004f, 20000, LRG_AIR_BACKEND_CPU, NULL, NULL);
	gdouble                       took = 0.0;
	gdouble                       put;

	g_assert_nonnull (p);
	put = lrg_liquid_particles_add_drop (p, 0, at, 1e-6, NULL);
	g_assert_cmpfloat (fabs (put - 1e-6), <, 2e-8);
	g_assert_cmpfloat (lrg_liquid_particles_add_drop (p, 0, out, 1e-6, NULL), ==, 0.0);
	g_assert_cmpfloat (lrg_liquid_particles_take (p, min, max, 0.0, take_all, &took), >, 0.99 * put);
	g_assert_cmpfloat (fabs (took - put), <, 1e-6 * put);
	/* there is nothing left */
	g_assert_cmpfloat (lrg_liquid_particles_take (p, min, max, 0.0, take_all, &took), ==, 0.0);
}

/* What lies under a thing does not lie on it as well. */
static void
test_ring (void)
{
	g_autoptr(LrgMeshData)     mesh = new_wall (0.1f, 0.0f);
	g_autoptr(LrgSurfaceDrops) a = lrg_surface_drops_new (mesh, NULL, 0.02f, 10, NULL);
	g_autoptr(LrgSurfaceDrops) b = lrg_surface_drops_new (mesh, NULL, 0.02f, 10, NULL);
	g_autoptr(LrgSurfaceDrops) c = lrg_surface_drops_new (mesh, NULL, 0.02f, 10, NULL);
	gpointer                   gone = a;

	g_object_add_weak_pointer (G_OBJECT (a), &gone);
	lrg_surface_drops_set_under (a, b, 0.002);
	lrg_surface_drops_set_under (b, c, 0.002);
	g_test_expect_message (NULL, G_LOG_LEVEL_CRITICAL, "*below != self*");
	lrg_surface_drops_set_under (c, a, 0.002);
	g_test_assert_expected_messages ();
	g_assert_cmpfloat (lrg_surface_drops_get_touching (c), ==, 0.0);
	g_assert_cmpfloat (lrg_surface_drops_get_touching (a), >, 0.9);
	g_clear_object (&a);
	g_assert_null (gone);
}

static void
test_component (void)
{
	g_autoptr(LrgSurfaceDropsComponent) c = lrg_surface_drops_component_new (NULL);
	g_autoptr(LrgSurfaceDropsRenderer)  r = lrg_surface_drops_renderer_new ();
	g_autoptr(LrgConditionKinds)        kinds = lrg_condition_kinds_new ();
	g_autoptr(LrgConditionStore)        store = lrg_condition_store_new (kinds, 0.0);
	gint                                quality;

	g_assert_cmpint (lrg_surface_drops_renderer_get_quality (r), ==, LRG_SURFACE_DROPS_QUALITY_HIGH);
	lrg_surface_drops_renderer_set_quality (r, LRG_SURFACE_DROPS_QUALITY_LOW);
	g_assert_cmpint (lrg_surface_drops_renderer_get_quality (r), ==, LRG_SURFACE_DROPS_QUALITY_LOW);
	g_object_set (c, "quality", LRG_SURFACE_DROPS_QUALITY_FULL, NULL);
	g_object_get (c, "quality", &quality, NULL);
	g_assert_cmpint (quality, ==, LRG_SURFACE_DROPS_QUALITY_FULL);
	/* before there are any drops, and away again */
	lrg_surface_drops_component_set_condition (c, store, 7, NULL, "mud");
	lrg_surface_drops_component_set_condition (c, NULL, 0, NULL, NULL);
}

int
main (int    argc,
      char **argv)
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/surface-drops/join/angles", test_angles);
	g_test_add_func ("/surface-drops/join/material", test_material);
	g_test_add_func ("/surface-drops/join/residue", test_residue);
	g_test_add_func ("/surface-drops/join/condition", test_condition);
	g_test_add_func ("/surface-drops/join/sleeve", test_sleeve);
	g_test_add_func ("/surface-drops/join/shelter", test_shelter);
	g_test_add_func ("/surface-drops/join/flood", test_flood);
	g_test_add_func ("/surface-drops/join/constants", test_constants);
	g_test_add_func ("/surface-drops/join/patches", test_patches);
	g_test_add_func ("/surface-drops/join/pull", test_pull);
	g_test_add_func ("/surface-drops/join/particles", test_particles);
	g_test_add_func ("/surface-drops/join/ring", test_ring);
	g_test_add_func ("/surface-drops/join/component", test_component);
	return g_test_run ();
}
