/* test-coat-off.c
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Water in coats changes nothing until somebody switches it on: coats, drops and
 * conditions give the sums they gave at 9e99d150, before there was any.
 * "test-coat-off --print" prints them.
 */

#include <libregnum.h>

/* what the library of 9e99d150 gives, built from this file with the same compiler */
static const gchar coats_before[] = "7b928a31d66354384447ee4566d25cda7dc9be1174f6513bacf9e1988f09f3e8";
static const gchar guided_before[] = "2bb55dfe173b2976ce3e0bb6659062167ffe524f544f9f49c377c00d38524a09";   /* of 25093912 (0.44.2) */
static const gchar drops_before[] = "ee23b361f5ad3d80d79ca024c38b13333634f98d9446778ef0d7fd9f6458dda0";
static const gchar condition_before[] = "9056644cb0cefd3510abb83fc4bc3961d8f0771087c131a712323f8e8839a209";

static void
check_same (const gchar *now,
            const gchar *before)
{
#ifdef __x86_64__
	g_assert_cmpstr (now, ==, before);
#else
	(void) now;
	(void) before;
	g_test_skip ("the sums are those of x86-64: other processors have other last digits in the oldest parts");
#endif
}

static gchar *
finish (GChecksum *sum)
{
	gchar *text = g_strdup (g_checksum_get_string (sum));

	g_checksum_free (sum);
	return text;
}

/* a body that bulges, of 16 x 12 spots */
static LrgMeshData *
new_back (void)
{
	LrgMeshData *mesh = lrg_mesh_data_new ();
	guint        x, y;

	for (y = 0; y <= 12; y++)
		for (x = 0; x <= 16; x++)
		{
			const gfloat u = (gfloat) x / 16.0f - 0.5f, v = (gfloat) y / 12.0f - 0.5f;

			lrg_mesh_data_add_vertex (mesh, u, 0.3f - 0.8f * u * u - 0.5f * v * v, v);
		}
	for (y = 0; y < 12; y++)
		for (x = 0; x < 16; x++)
			lrg_mesh_data_add_quad (mesh, y * 17 + x, (y + 1) * 17 + x, (y + 1) * 17 + x + 1, y * 17 + x + 1);
	lrg_mesh_data_compute_normals (mesh, 180.0f);
	return mesh;
}

static void
add_mesh (GChecksum         *sum,
          const LrgMeshData *mesh)
{
	gsize          n;
	const gfloat  *f;
	const guint32 *i;

	f = lrg_mesh_data_get_positions (mesh, &n);
	g_checksum_update (sum, (const guchar *) f, (gssize) (n * sizeof (gfloat)));
	f = lrg_mesh_data_get_normals (mesh, &n);
	g_checksum_update (sum, (const guchar *) f, (gssize) (n * sizeof (gfloat)));
	f = lrg_mesh_data_get_colors (mesh, &n);
	g_checksum_update (sum, (const guchar *) f, (gssize) (n * sizeof (gfloat)));
	f = lrg_mesh_data_get_uv2 (mesh, &n);
	g_checksum_update (sum, (const guchar *) f, (gssize) (n * sizeof (gfloat)));
	i = lrg_mesh_data_get_indices (mesh, &n);
	g_checksum_update (sum, (const guchar *) i, (gssize) (n * sizeof (guint32)));
}

static gchar *
sum_coats (void)
{
	const LrgGroomKind     kinds[] = { LRG_GROOM_KIND_HAIR, LRG_GROOM_KIND_FUR, LRG_GROOM_KIND_FEATHERS };
	const gfloat           wind[3] = { 0.7f, 0.1f, -0.4f };
	g_autoptr(LrgMeshData) back = new_back ();
	GChecksum             *sum = g_checksum_new (G_CHECKSUM_SHA256);
	guint                  k, d;

	for (k = 0; k < 3; k++)
	{
		g_autoptr(LrgGroom)      groom = lrg_groom_new ("back");
		g_autoptr(LrgGroomLayer) layer = lrg_groom_layer_new ("coat", kinds[k]);
		g_autoptr(LrgGroomCoat)  coat = NULL;
		g_autoptr(GError)        error = NULL;

		lrg_groom_layer_scale (layer, 0.4f);
		g_object_set (layer, "count", kinds[k] == LRG_GROOM_KIND_FEATHERS ? 150 : 1500, NULL);
		lrg_groom_add_layer (groom, layer);
		coat = lrg_groom_grow (groom, back, &error);
		g_assert_no_error (error);
		for (d = 0; d < 3; d++)
		{
			g_autoptr(LrgMeshData) mesh = lrg_groom_coat_to_mesh (coat, (LrgGroomDetail) d);

			add_mesh (sum, mesh);
			g_assert_true (lrg_groom_sway_mesh (mesh, NULL, wind, 0.4f, 1.7f));
			add_mesh (sum, mesh);
		}
	}
	return finish (sum);
}

/* hair along guides that somebody laid by hand, and where it is in its texture */
static gchar *
sum_guided (void)
{
	g_autoptr(LrgMeshData)   back = new_back ();
	g_autoptr(LrgGroom)      groom = lrg_groom_new ("back");
	g_autoptr(LrgGroomLayer) layer = lrg_groom_layer_new ("coat", LRG_GROOM_KIND_HAIR);
	g_autoptr(LrgGroomCoat)  coat = NULL;
	g_autoptr(GError)        error = NULL;
	GChecksum               *sum = g_checksum_new (G_CHECKSUM_SHA256);
	guint                    k, d;

	for (k = 0; k < 6; k++)
	{
		const gfloat             x = -0.4f + 0.16f * (gfloat) k, high = 0.3f - 0.8f * x * x;
		const gfloat             points[12] = { x, high, 0.0f, x + 0.02f, high + 0.05f, 0.01f, x + 0.06f, high + 0.07f, 0.04f, x + 0.09f, high + 0.05f, 0.09f };
		g_autoptr(LrgGroomGuide) guide = lrg_groom_guide_new (points, 12);

		lrg_groom_layer_add_guide (layer, guide);
	}
	g_object_set (layer, "count", 1500, NULL);
	lrg_groom_add_layer (groom, layer);
	coat = lrg_groom_grow (groom, back, &error);
	g_assert_no_error (error);
	for (d = 0; d < 3; d++)
	{
		g_autoptr(LrgMeshData) mesh = lrg_groom_coat_to_mesh (coat, (LrgGroomDetail) d);
		const gfloat          *uvs;
		gsize                  n;

		add_mesh (sum, mesh);
		uvs = lrg_mesh_data_get_uvs (mesh, &n);
		g_checksum_update (sum, (const guchar *) uvs, (gssize) (n * sizeof (gfloat)));
	}
	return finish (sum);
}

/* rain on it for two seconds, on a duck and on wool */
static gchar *
sum_drops (void)
{
	const gchar *const     materials[] = { "down", "wool", "hair" };
	const gfloat           fall[3] = { 0.5f, -6.0f, 0.2f };
	g_autoptr(LrgMeshData) back = new_back ();
	GChecksum             *sum = g_checksum_new (G_CHECKSUM_SHA256);
	guint                  k, i, n;

	for (k = 0; k < 3; k++)
	{
		g_autoptr(LrgSurfaceDrops) drops = lrg_surface_drops_new (back, NULL, 0.02f, 800, NULL);
		const LrgSurfaceDrop      *all;

		g_assert_true (lrg_surface_drops_set_material (drops, materials[k], NULL, 0.01));
		for (i = 0; i < 120; i++)
		{
			lrg_surface_drops_add_rain (drops, fall, 40.0, 1.0 / 60.0);
			lrg_surface_drops_advance (drops, 1.0 / 60.0);
		}
		all = lrg_surface_drops_get_drops (drops, &n);
		for (i = 0; i < n; i++)
		{
			g_checksum_update (sum, (const guchar *) all[i].position, sizeof all[i].position);
			g_checksum_update (sum, (const guchar *) &all[i].volume, sizeof all[i].volume);
		}
	}
	return finish (sum);
}

/* a splash on a fleece and an hour of drying */
static gchar *
sum_condition (void)
{
	const gchar *const             materials[] = { "fur", "wool", "down", "hair" };
	const gfloat                   at[3] = { 0.2f, -0.2f, 0.0f };
	g_autoptr(LrgConditionKinds)   kinds = lrg_condition_kinds_new ();
	g_autoptr(LrgConditionSurface) grid = lrg_condition_surface_new_grid (16, 16, 0.4, 0.4);
	const guint                    film = (guint) lrg_condition_kinds_find_channel (kinds, LRG_CONDITION_FILM);
	const guint                    water = (guint) lrg_condition_kinds_find_channel (kinds, LRG_CONDITION_WATER);
	GChecksum                     *sum = g_checksum_new (G_CHECKSUM_SHA256);
	guint                          k, i, c;

	for (k = 0; k < G_N_ELEMENTS (materials); k++)
	{
		g_autoptr(LrgCondition) condition = lrg_condition_new_on (kinds, grid, 0.0);
		LrgConditionTraits      traits;

		g_assert_true (lrg_condition_traits_init (&traits, NULL, (gpointer) materials[k], 0.01));
		g_checksum_update (sum, (const guchar *) &traits, sizeof traits);
		lrg_condition_add (condition, film, at, 0.08, 0.02);
		for (i = 1; i <= 20; i++)
			lrg_condition_advance (condition, &traits, NULL, 0.0, 0.1 * i * i, NULL);
		lrg_condition_advance (condition, &traits, NULL, 0.0, 3600.0, NULL);
		for (c = 0; c < 256; c++)
		{
			const gdouble v[2] = { lrg_condition_get_at (condition, film, c), lrg_condition_get_at (condition, water, c) };

			g_checksum_update (sum, (const guchar *) v, sizeof v);
		}
	}
	return finish (sum);
}

static void
test_coats (void)
{
	g_autofree gchar *now = sum_coats ();

	check_same (now, coats_before);
}

static void
test_guided (void)
{
	g_autofree gchar *now = sum_guided ();

	check_same (now, guided_before);
}

static void
test_drops (void)
{
	g_autofree gchar *now = sum_drops ();

	check_same (now, drops_before);
}

static void
test_condition (void)
{
	g_autofree gchar *now = sum_condition ();

	check_same (now, condition_before);
}

int
main (int    argc,
      char **argv)
{
	if (argc > 1 && g_str_equal (argv[1], "--print"))
	{
		g_autofree gchar *coats = sum_coats ();
		g_autofree gchar *drops = sum_drops ();
		g_autofree gchar *condition = sum_condition ();

		g_autofree gchar *guided = sum_guided ();

		g_print ("guided %s\n", guided);
		g_print ("coats %s\ndrops %s\ncondition %s\n", coats, drops, condition);
		return 0;
	}
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/coat-off/coats", test_coats);
	g_test_add_func ("/coat-off/guided", test_guided);
	g_test_add_func ("/coat-off/drops", test_drops);
	g_test_add_func ("/coat-off/condition", test_condition);
	return g_test_run ();
}
