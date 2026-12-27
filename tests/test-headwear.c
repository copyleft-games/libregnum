/* test-headwear.c
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Hats, helmets and hoods: that they fit heads of other sizes, that hair lies under them and
 * comes out where they end, and what a blow on a head in a helmet is.  The bounds were set
 * before the first run; where one was changed after it the reason stands beside it.
 */

#include <math.h>
#include <string.h>
#include <glib/gstdio.h>
#include <libregnum.h>
#include "headwear-through.h"

static LrgMeshData *
load_mesh (const gchar *name)
{
	g_autofree gchar  *path = g_test_build_filename (G_TEST_DIST, "..", "data", "hair", name, NULL);
	g_autoptr(GError)  error = NULL;
	LrgMeshData       *mesh = lrg_mesh_recipe_load_mesh (path, &error);

	g_assert_no_error (error);
	return mesh;
}

static LrgHeadwear *
preset (const gchar *name)
{
	g_autofree gchar  *full = g_strconcat ("hat:", name, NULL);
	g_autoptr(GError)  error = NULL;
	LrgHeadwear       *one = lrg_headwear_new_for_name (full, NULL, &error);

	g_assert_no_error (error);
	return one;
}

static void
test_presets (void)
{
	/* kg, as such things weigh */
	static const struct { const gchar *name; gdouble least, most; } wanted[] = {
		{ "cap", 0.05, 0.15 }, { "brimmed-hat", 0.08, 0.25 }, { "beanie", 0.04, 0.15 }, { "bicycle-helmet", 0.18, 0.45 },
		{ "motorcycle-helmet", 1.0, 1.8 }, { "combat-helmet", 1.0, 1.8 }, { "crown", 0.3, 1.5 }, { "headband", 0.01, 0.06 },
		{ "hood", 0.1, 0.6 }, { "glasses", 0.01, 0.05 }, { "headphones", 0.15, 0.4 }
	};
	g_auto(GStrv)          names = lrg_headwear_list_presets ();
	g_autoptr(GError)      error = NULL;
	g_autoptr(LrgHeadwear) none = NULL, bare = lrg_headwear_new ();
	guint                  i;

	for (i = 0; i < G_N_ELEMENTS (wanted); i++)
	{
		g_autoptr(LrgHeadwear) one = preset (wanted[i].name);
		g_autoptr(LrgMeshData) mesh = lrg_headwear_build_mesh (one, &error);

		g_assert_no_error (error);
		g_assert_true (g_strv_contains ((const gchar *const *) names, wanted[i].name));
		g_test_message ("%s: %.0f g, %u triangles, holds %.1f N", wanted[i].name, 1000.0 * lrg_headwear_get_mass (one), lrg_mesh_data_get_n_triangles (mesh),
		                lrg_headwear_get_hold (one));
		g_assert_cmpfloat (lrg_headwear_get_mass (one), >, wanted[i].least);
		g_assert_cmpfloat (lrg_headwear_get_mass (one), <, wanted[i].most);
	}
	none = lrg_headwear_new_for_name ("hat:nothing", NULL, &error);
	g_assert_null (none);
	g_assert_nonnull (strstr (error->message, "nothing"));
	g_clear_error (&error);
	g_assert_null (lrg_headwear_build_mesh (bare, &error));
	g_assert_nonnull (error);
	g_clear_error (&error);
	/* a file of one's own is read the same way: by name, the first without one, and what is missing is told */
	{
		g_autofree gchar      *path = g_test_build_filename (G_TEST_DIST, "..", "data", "headwear", "headwear.headwear.yaml", NULL);
		g_autoptr(LrgHeadwear) crown = lrg_headwear_new_from_file (path, "crown", &error);
		g_autoptr(LrgHeadwear) first = NULL;
		g_autoptr(LrgHeadwear) same = preset ("crown");

		g_assert_no_error (error);
		g_assert_cmpfloat (lrg_headwear_get_mass (crown), ==, lrg_headwear_get_mass (same));
		first = lrg_headwear_new_from_file (path, NULL, &error);
		g_assert_no_error (error);
		g_assert_nonnull (first);
		g_assert_null (lrg_headwear_new_from_file ("no-such.headwear.yaml", NULL, &error));
		g_assert_nonnull (error);
	}
}

/* the mesh of one, where it sits on @head */
static LrgMeshData *
put_on (LrgHeadwear       *one,
        const LrgMeshData *head,
        gfloat             spare)
{
	g_autoptr(GError) error = NULL;
	LrgMeshData      *mesh = lrg_headwear_build_mesh (one, &error);
	gfloat            matrix[16];

	g_assert_no_error (error);
	g_assert_true (lrg_headwear_fit (one, head, spare, NULL, NULL, matrix, &error));
	g_assert_no_error (error);
	lrg_mesh_data_transform (mesh, matrix);
	return mesh;
}

/* A head that is larger, one that is long and narrow, and one that is small: at most 1 % of the
 * skin above the ears looks out of a helmet, a hat or a cap. */
static void
test_fits (void)
{
	static const gfloat        sizes[][3] = { { 1.0f, 1.0f, 1.0f }, { 1.15f, 1.15f, 1.12f }, { 1.05f, 1.02f, 0.90f }, { 0.80f, 0.80f, 0.82f } };
	static const gchar *const  names[] = { "cap", "brimmed-hat", "beanie", "bicycle-helmet", "motorcycle-helmet", "combat-helmet", "hood" };
	guint                      i, k;

	for (i = 0; i < G_N_ELEMENTS (sizes); i++)
		for (k = 0; k < G_N_ELEMENTS (names); k++)
		{
			g_autoptr(LrgMeshData)    head = load_mesh ("head.mesh.yaml");
			g_autoptr(LrgHeadwear)    one = preset (names[k]);
			g_autoptr(LrgMeshData)    worn = NULL;
			g_autoptr(LrgMeshSurface) surface = NULL;
			gfloat                    m[16] = { 0.0f };
			Through                   t;
			const gfloat             *p, middle[3] = { -0.0095f * sizes[i][0], 1.6455f * sizes[i][1] + 0.3f, 0.0f };
			guint                     v, n, out = 0, all = 0;

			m[0] = sizes[i][0];
			m[5] = sizes[i][1];
			m[10] = sizes[i][2];
			m[13] = 0.3f;
			m[15] = 1.0f;
			lrg_mesh_data_transform (head, m);
			worn = put_on (one, head, 0.0f);
			through_init (&t, worn);
			p = lrg_mesh_data_get_positions (head, NULL);
			n = lrg_mesh_data_get_n_vertices (head);
			for (v = 0; v < n; v++)
			{
				if (p[3 * v + 1] < middle[1] + 0.045f)
					continue;
				all++;
				/* from the middle to the skin one meets nothing that is worn */
				out += through_goes (&t, middle, p + 3 * v);
			}
			through_clear (&t);
			g_test_message ("%s on a head of %.2f x %.2f x %.2f: %u of %u look out", names[k], sizes[i][0], sizes[i][1], sizes[i][2], out, all);
			g_assert_cmpuint (all, >, 100);
			g_assert_cmpuint (100 * out, <=, all);
		}
}

static const gfloat MIDDLE[3] = { -0.0095f, 1.6455f, 0.0f };

/* Hair under each of them: at most 2 of 1000 hairs go through what is worn, none gets longer
 * by more than 1 %, at most 1 % of the points are more than 2 mm in the head. */
static void
test_hair_under (void)
{
	static const gchar *const styles[] = { "long", "bob", "curls", "slick", "ponytail" };
	static const gchar *const names[] = { "cap", "brimmed-hat", "beanie", "bicycle-helmet", "motorcycle-helmet", "combat-helmet", "crown", "headband", "hood", "headphones" };
	g_autoptr(LrgMeshData)    head = load_mesh ("head.mesh.yaml");
	g_autoptr(LrgMeshSurface) skin = lrg_mesh_surface_new (head, NULL, NULL);
	g_autoptr(GString)        wrong = g_string_new (NULL);
	guint                     i, k, s, j;

	for (i = 0; i < G_N_ELEMENTS (styles); i++)
	{
		g_autoptr(LrgHairStyle) style = lrg_hair_style_new_preset (styles[i], NULL);
		g_autoptr(LrgGroomCoat) loose = NULL;

		g_object_set (style, "strands", 1500, NULL);
		loose = lrg_hair_style_grow (style, head, NULL);
		for (k = 0; k < G_N_ELEMENTS (names); k++)
		{
			g_autoptr(LrgHeadwear)  one = preset (names[k]);
			g_autoptr(LrgMeshData)  worn = put_on (one, head, 0.0f);
			g_autoptr(LrgGroomCoat) coat = NULL;
			gboolean                tucks;
			gfloat                  lo[3], hi[3];
			Through                 t;
			guint                   through = 0, before = 0, inside = 0, points = 0, below = 0;
			const guint             n = lrg_groom_coat_get_n_strands (loose, 0);
			gdouble                 longer = 0.0;

			g_object_get (one, "tucks", &tucks, NULL);
			coat = lrg_groom_coat_new_under (loose, worn, MIDDLE, tucks);
			g_assert_cmpuint (lrg_groom_coat_get_n_strands (coat, 0), ==, n);
			(void) lrg_mesh_data_get_bounds (worn, lo, hi);
			through_init (&t, worn);
			for (s = 0; s < n; s++)
			{
				gsize         floats;
				const gfloat *p = lrg_groom_coat_get_strand (coat, 0, s, &floats), *q = lrg_groom_coat_get_strand (loose, 0, s, NULL);
				gboolean      is = FALSE, was = FALSE;
				gdouble       a = 0.0, b = 0.0;

				for (j = 3; j < floats; j += 3)
				{
					LrgMeshPoint at;
					gdouble      deep = 0.0;
					guint        c;

					is = is || through_goes (&t, p + j - 3, p + j);
					was = was || through_goes (&t, q + j - 3, q + j);
					a += sqrt (pow (p[j] - p[j - 3], 2.0) + pow (p[j + 1] - p[j - 2], 2.0) + pow (p[j + 2] - p[j - 1], 2.0));
					b += sqrt (pow (q[j] - q[j - 3], 2.0) + pow (q[j + 1] - q[j - 2], 2.0) + pow (q[j + 2] - q[j - 1], 2.0));
					if (s % 5 != 0 || !lrg_mesh_surface_closest_point (skin, p + j, 0.05f, &at))
						continue;
					for (c = 0; c < 3; c++)
						deep -= (p[j + c] - at.position[c]) * at.normal[c];
					points++;
					inside += deep > 0.002;
				}
				through += is;
				before += was;
				longer = MAX (longer, a / MAX (b, 1e-9) - 1.0);
				below += p[floats - 2] < lo[1];
			}
			through_clear (&t);
			g_test_message ("%-9s %-17s %4u of %u hairs through it, %4u if they were not pressed; %.2f %% longer; %.2f %% of points in the head; %u end below it", styles[i], names[k],
			                through, n, before, 100.0 * longer, 100.0 * inside / MAX (points, 1u), below);
			if (1000 * through > 2 * n)
				g_string_append_printf (wrong, "%s, %s: %u through\n", styles[i], names[k], through);
			if (longer > 0.01)
				g_string_append_printf (wrong, "%s, %s: %.1f %% longer\n", styles[i], names[k], 100.0 * longer);
			if (100 * inside > points)
				g_string_append_printf (wrong, "%s, %s: %u of %u points in the head\n", styles[i], names[k], inside, points);
			/* long hair comes out below a cap, and none out of a hood */
			if (i == 0 && k == 0 && 2 * below < n)
				g_string_append_printf (wrong, "long hair does not come out below a cap: %u\n", below);
			if (tucks && below > 0)
				g_string_append_printf (wrong, "%s: %u come out below the hood\n", styles[i], below);
		}
	}
	if (wrong->len > 0)
		g_error ("%s", wrong->str);
}

/* A kilogram at 5 m/s, a stone from a metre up.  The same momentum comes through a helmet, by
 * half the force at most; a knitted cap changes less than a fifth.  At 40 m/s no helmet is
 * enough.  (That all of them are pressed flat by that was wrong: 35 mm of foam still give, by
 * a force that takes away consciousness all the same.  It is asked of the thinner one.) */
static void
test_blows (void)
{
	static const gchar *const helmets[] = { "bicycle-helmet", "motorcycle-helmet", "combat-helmet" };
	g_autoptr(LrgHeadwear)    beanie = preset ("beanie");
	LrgHeadBlow               bare, blow;
	guint                     i;

	lrg_headwear_take_blow (NULL, 1.0, 5.0, 0.05, &bare);
	g_test_message ("bare: %.0f N, %.0f g, %.1f ms, dazes %.2f", bare.force, bare.acceleration / 9.81, 1000.0 * bare.time, bare.dazes);
	g_assert_cmpfloat (bare.taken, ==, 0.0);
	for (i = 0; i < G_N_ELEMENTS (helmets); i++)
	{
		g_autoptr(LrgHeadwear) one = preset (helmets[i]);

		lrg_headwear_take_blow (one, 1.0, 5.0, 0.05, &blow);
		g_test_message ("%s: %.0f N, %.0f g, %.1f ms, dazes %.2f, %.1f J and %.1f mm in the foam", helmets[i], blow.force, blow.acceleration / 9.81, 1000.0 * blow.time, blow.dazes,
		                blow.taken, 1000.0 * blow.pressed);
		g_assert_cmpfloat (blow.force, <, 0.5 * bare.force);
		g_assert_cmpfloat (blow.time, >, bare.time);
		g_assert_cmpfloat (blow.dazes, <, 0.5 * bare.dazes);
		g_assert_false (blow.is_through);
		/* momentum: what the striker had, shared with a head that is heavier by the helmet */
		g_assert_cmpfloat_with_epsilon (blow.speed * (4.6 + lrg_headwear_get_mass (one)) * (1.0 + 1.0 / (4.6 + lrg_headwear_get_mass (one))), 5.0, 1e-6);
		lrg_headwear_take_blow (one, 1.0, 40.0, 0.05, &blow);
		if (i == 0)
			g_assert_true (blow.is_through);
		g_assert_cmpfloat (blow.dazes, >, 0.9);
	}
	lrg_headwear_take_blow (beanie, 1.0, 5.0, 0.05, &blow);
	g_test_message ("beanie: %.0f N", blow.force);
	g_assert_cmpfloat (blow.force, >, 0.8 * bare.force);
	/* more is more */
	for (i = 1; i < 60; i++)
	{
		g_autoptr(LrgHeadwear) one = preset ("bicycle-helmet");
		LrgHeadBlow            next;

		lrg_headwear_take_blow (one, 1.0, 0.5 * i, 0.05, &blow);
		lrg_headwear_take_blow (one, 1.0, 0.5 * (i + 1), 0.05, &next);
		g_assert_cmpfloat (next.force, >=, 0.999 * blow.force);
	}
	lrg_headwear_take_blow (NULL, 0.0, 5.0, 0.05, &blow);
	g_assert_cmpfloat (blow.force, ==, 0.0);
}

/* A gale of 20 m/s takes a cap and a hat with a brim, a breeze of 5 m/s neither; a helmet with
 * a strap stays on at 50 m/s, as on a motorcycle at 180 km/h. */
static void
test_wind (void)
{
	g_autoptr(LrgHeadwear) cap = preset ("cap"), hat = preset ("brimmed-hat"), helmet = preset ("motorcycle-helmet"), bicycle = preset ("bicycle-helmet");

	g_assert_cmpfloat (lrg_headwear_get_pull (cap, 20.0), >, lrg_headwear_get_hold (cap));
	g_assert_cmpfloat (lrg_headwear_get_pull (hat, 20.0), >, lrg_headwear_get_hold (hat));
	g_assert_cmpfloat (lrg_headwear_get_pull (cap, 5.0), <, lrg_headwear_get_hold (cap));
	g_assert_cmpfloat (lrg_headwear_get_pull (hat, 5.0), <, lrg_headwear_get_hold (hat));
	g_assert_cmpfloat (lrg_headwear_get_pull (helmet, 50.0), <, lrg_headwear_get_hold (helmet));
	g_assert_cmpfloat (lrg_headwear_get_pull (bicycle, 50.0), <, lrg_headwear_get_hold (bicycle));
}

int
main (int    argc,
      char **argv)
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/headwear/presets", test_presets);
	g_test_add_func ("/headwear/fits", test_fits);
	g_test_add_func ("/headwear/hair-under", test_hair_under);
	g_test_add_func ("/headwear/blows", test_blows);
	g_test_add_func ("/headwear/wind", test_wind);
	return g_test_run ();
}
