/* test-hair-style.c
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Styles laid on a head: the eight of the engine, what their words do, and that hair which is
 * tied stays tied.
 */

#include <math.h>
#include <string.h>
#include <glib/gstdio.h>
#include <libregnum.h>

/* a ball of 10 cm for a head, on a neck: it looks along x */
static LrgMeshData *
new_head (void)
{
	LrgMeshData *mesh = lrg_mesh_data_new ();
	guint        r, s;

	for (r = 0; r <= 30; r++)
		for (s = 0; s < 48; s++)
		{
			const gfloat a = (gfloat) G_PI * (gfloat) r / 30.0f, b = 2.0f * (gfloat) G_PI * (gfloat) s / 48.0f;

			lrg_mesh_data_add_vertex (mesh, 0.1f * sinf (a) * sinf (b), 1.65f + 0.1f * cosf (a), 0.08f * sinf (a) * cosf (b));
		}
	for (r = 0; r < 30; r++)
		for (s = 0; s < 48; s++)
		{
			const guint a = r * 48 + s, b = r * 48 + (s + 1) % 48;

			if (r > 0)
				lrg_mesh_data_add_triangle (mesh, a, b + 48, b);
			if (r + 1 < 30)
				lrg_mesh_data_add_triangle (mesh, a, a + 48, b + 48);
		}
	lrg_mesh_data_weld (mesh, 1e-6f, 1e-4f);
	lrg_mesh_data_compute_normals (mesh, 180.0f);
	return mesh;
}

static LrgGroomCoat *
grow (LrgHairStyle *style)
{
	g_autoptr(LrgMeshData) head = new_head ();
	g_autoptr(GError)      error = NULL;
	LrgGroomCoat          *coat;

	g_object_set (style, "strands", 1500, NULL);
	coat = lrg_hair_style_grow (style, head, &error);
	g_assert_no_error (error);
	/* the hair, and the band of a tail */
	g_assert_cmpuint (lrg_groom_coat_get_n_layers (coat), >=, 1);
	g_assert_cmpuint (lrg_groom_coat_get_n_strands (coat, 0), >, 1000);
	return coat;
}

/* how low the ends hang, the mean, and how far hair is off the head at its widest */
static gdouble
ends_of (LrgGroomCoat *coat,
         gdouble      *out_wide,
         gdouble      *out_deep)
{
	const guint n = lrg_groom_coat_get_n_strands (coat, 0);
	gdouble     sum = 0.0;
	guint       i, j;

	*out_wide = 0.0;
	*out_deep = 0.0;
	for (i = 0; i < n; i++)
	{
		gsize         floats;
		const gfloat *p = lrg_groom_coat_get_strand (coat, 0, i, &floats);

		sum += 1.75 - p[floats - 2];
		for (j = 3; j < floats; j += 3)
		{
			const gdouble x = p[j] / 0.1, y = (p[j + 1] - 1.65) / 0.1, z = p[j + 2] / 0.08, r = sqrt (x * x + y * y + z * z);

			*out_wide = MAX (*out_wide, p[j + 2]);
			*out_deep = MAX (*out_deep, 0.08 * (1.0 - r));
		}
	}
	return sum / n;
}

static void
test_presets (void)
{
	static const gchar *const wanted[] = { "long", "waves", "bob", "curls", "ponytail", "braid", "bun", "slick" };
	g_auto(GStrv)             names = lrg_hair_style_list_presets ();
	g_autoptr(GError)         error = NULL;
	guint                     i;

	for (i = 0; i < G_N_ELEMENTS (wanted); i++)
	{
		g_autoptr(LrgHairStyle) style = lrg_hair_style_new_preset (wanted[i], &error);
		g_autoptr(LrgGroomCoat) coat = NULL;
		g_autofree gchar       *title = NULL;
		gdouble                 wide, deep, low;

		g_assert_no_error (error);
		g_assert_true (g_strv_contains ((const gchar *const *) names, wanted[i]));
		g_object_get (style, "title", &title, NULL);
		g_assert_nonnull (title);
		coat = grow (style);
		low = ends_of (coat, &wide, &deep);
		g_test_message ("%s: ends hang %.0f cm below the top, up to %.0f cm to a side, %.1f mm in the head", wanted[i], 100.0 * low, 100.0 * wide, 1000.0 * deep);
		g_assert_cmpfloat (deep, <, 0.0025);
	}
	g_assert_null (lrg_hair_style_new_preset ("no such style", &error));
	g_assert_nonnull (error);
}

/* the words mean what they say */
static void
test_words (void)
{
	g_autoptr(LrgHairStyle) style = lrg_hair_style_new ();
	gdouble                 low[2], wide[2], deep;
	guint                   k, i;

	for (k = 0; k < 2; k++)
	{
		g_autoptr(LrgGroomCoat) coat = NULL;

		g_object_set (style, "ends", k == 0 ? 0.25f : 0.45f, "layers", 0.0f, NULL);
		coat = grow (style);
		low[k] = ends_of (coat, &wide[k], &deep);
	}
	g_assert_cmpfloat_with_epsilon (low[0], 0.25, 0.03);
	g_assert_cmpfloat_with_epsilon (low[1], 0.45, 0.04);
	for (k = 0; k < 2; k++)
	{
		g_autoptr(LrgGroomCoat) coat = NULL;

		/* without locks that go their own way: the widest one would be one of those */
		g_object_set (style, "volume", k == 0 ? 0.004f : 0.05f, "lock-size", 0.0f, "stray", 0.0f, NULL);
		coat = grow (style);
		(void) ends_of (coat, &wide[k], &deep);
	}
	g_test_message ("volume: hair is %.0f and %.0f mm from the middle to the side", 1000.0 * wide[0], 1000.0 * wide[1]);
	g_assert_cmpfloat (wide[1], >, wide[0] + 0.015);
	/* a parting: hair to the right of it goes to the right */
	g_object_set (style, "volume", 0.016f, "part", 0.5f, NULL);
	{
		g_autoptr(LrgGroomCoat) coat = grow (style);
		guint                   right = 0, wrong = 0;

		for (i = 0; i < lrg_groom_coat_get_n_strands (coat, 0); i++)
		{
			gsize         floats;
			const gfloat *p = lrg_groom_coat_get_strand (coat, 0, i, &floats);

			if (p[1] < 1.72f || p[0] < 0.0f || fabsf (p[2] - 0.0275f) < 0.012f)
				continue;
			right++;
			wrong += (p[2] > 0.0275f) != (p[floats - 1] > 0.0f);
		}
		g_test_message ("%u of %u hairs on top fall over the parting", wrong, right);
		g_assert_cmpuint (right, >, 30);
		g_assert_cmpuint (wrong * 12, <, right);
	}
	/* a fringe hangs before the forehead, and without one nothing does */
	for (k = 0; k < 2; k++)
	{
		g_autoptr(LrgGroomCoat) coat = NULL;
		guint                   before = 0;

		g_object_set (style, "part", 0.0f, "fringe", k == 0 ? 0.0f : 0.8f, NULL);
		coat = grow (style);
		for (i = 0; i < lrg_groom_coat_get_n_strands (coat, 0); i++)
		{
			gsize         floats;
			const gfloat *p = lrg_groom_coat_get_strand (coat, 0, i, &floats);

			before += p[floats - 3] > 0.075f && fabsf (p[floats - 1]) < 0.04f && p[floats - 2] < 1.70f;
		}
		g_test_message ("%u ends before the forehead", before);
		if (k == 0)
			g_assert_cmpuint (before, <, 25);
		else
			g_assert_cmpuint (before, >, 45);
	}
}

static void
test_files (void)
{
	g_autoptr(LrgHairStyle) style = lrg_hair_style_new_preset ("bob", NULL);
	g_autoptr(LrgHairStyle) again = NULL, first = NULL;
	g_autoptr(LrgMeshData)  head = new_head ();
	g_autoptr(GError)       error = NULL;
	g_autofree gchar       *text = NULL, *path = NULL, *dir = g_dir_make_tmp ("lrg-hair-XXXXXX", NULL), *name = NULL, *both = NULL;
	gfloat                  ends = 0.0f;
	LrgHairFall             fall;

	g_object_set (style, "name", "mine", "ends", 0.3f, "fall", LRG_HAIR_FALL_TAIL, NULL);
	text = lrg_hair_style_save_to_data (style, &error);
	g_assert_no_error (error);
	g_assert_nonnull (strstr (text, "hair-styles"));
	again = lrg_hair_style_new_from_data (text, -1, "mine", &error);
	g_assert_no_error (error);
	g_object_get (again, "ends", &ends, "fall", &fall, NULL);
	g_assert_cmpfloat_with_epsilon (ends, 0.3f, 1e-6);
	g_assert_cmpint (fall, ==, LRG_HAIR_FALL_TAIL);
	path = g_build_filename (dir, "my.hair.yaml", NULL);
	g_assert_true (g_file_set_contents (path, text, -1, NULL));
	first = lrg_hair_style_new_from_file (path, NULL, &error);
	g_assert_no_error (error);
	g_object_get (first, "name", &name, NULL);
	g_assert_cmpstr (name, ==, "mine");
	g_assert_null (lrg_hair_style_new_from_file (path, "yours", &error));
	g_assert_nonnull (error);
	g_clear_error (&error);
	g_assert_null (lrg_hair_style_new_from_data ("type: hair-styles\nstyles:\n- {name: a, ends: -3}\n", -1, NULL, &error));
	g_assert_nonnull (error);
	g_clear_error (&error);
	/* a head is wanted, and this is a pin */
	{
		g_autoptr(LrgMeshData) pin = lrg_mesh_data_new ();
		guint                  i;

		for (i = 0; i < 3; i++)
			lrg_mesh_data_add_vertex (pin, i * 0.001f, i == 1, 0.0f);
		lrg_mesh_data_add_triangle (pin, 0, 1, 2);
		g_assert_null (lrg_hair_style_to_groom (style, pin, NULL, &error));
		g_assert_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_INVALID);
		g_clear_error (&error);
	}
	/* where a groom file goes, a style does: groom-path of a groom3d */
	{
		const gchar *const places[2] = { "somewhere/style:curls", NULL };
		guint              k;

		both = g_strdup_printf ("%s#mine", path);
		for (k = 0; k < 2; k++)
		{
			g_autoptr(LrgEntity3D)              entity = lrg_entity3d_new ();
			g_autoptr(LrgMeshRendererComponent) skin = lrg_mesh_renderer_component_new_mesh_data (head);
			g_autoptr(LrgGroomComponent)        fur = (LrgGroomComponent *) g_object_new (LRG_TYPE_GROOM_COMPONENT, "groom-path", places[k] != NULL ? places[k] : both, NULL);

			lrg_entity3d_add_component (entity, LRG_COMPONENT (skin));
			lrg_entity3d_add_component (entity, LRG_COMPONENT (fur));
			g_assert_nonnull (lrg_groom_component_get_coat (fur));
			g_assert_cmpuint (lrg_groom_coat_get_n_strands (lrg_groom_component_get_coat (fur), 0), >, 5000);
		}
	}
	(void) g_remove (path);
	(void) g_rmdir (dir);
	{
		g_autoptr(GEnumClass) falls = (GEnumClass *) g_type_class_ref (LRG_TYPE_HAIR_FALL), ties = (GEnumClass *) g_type_class_ref (LRG_TYPE_GROOM_TIED);

		g_assert_cmpstr (g_enum_get_value (falls, LRG_HAIR_FALL_BRAID)->value_nick, ==, "braid");
		g_assert_cmpstr (g_enum_get_value (ties, LRG_GROOM_TIED_BUN)->value_nick, ==, "bun");
	}
}

/* shaken, a bun stays where it is, a tail swings and stays in its tie, and gel holds */
static void
test_shaken (void)
{
	static const gchar *const names[] = { "bun", "ponytail", "braid", "slick", "long" };
	gdouble                   tips[5], roots[5];
	guint                     k, i, j;

	for (k = 0; k < G_N_ELEMENTS (names); k++)
	{
		g_autoptr(LrgHairStyle)   style = lrg_hair_style_new_preset (names[k], NULL);
		g_autoptr(LrgMeshData)    head = new_head ();
		g_autoptr(LrgGroomCoat)   coat = grow (style);
		g_autoptr(LrgGroomMotion) motion = lrg_groom_motion_new (coat, 0, 100, "human-hair", NULL);
		gfloat                    m[16];

		lrg_groom_motion_set_skin (motion, head);
		tips[k] = roots[k] = 0.0;
		for (i = 0; i < 90; i++)
		{
			const gfloat  a = i < 30 ? 0.0f : 0.7f * sinf (0.25f * (gfloat) (i - 30));
			guint         n, nodes;
			const gfloat *d;

			lrg_math3d_identity (m);
			m[0] = m[10] = cosf (a);
			m[2] = -sinf (a);
			m[8] = sinf (a);
			lrg_groom_motion_step (motion, m, 1.0 / 60.0);
			d = lrg_groom_motion_get_shifts (motion, &n, &nodes);
			for (j = 0; i > 30 && j < n; j++)
			{
				const gfloat *tip = d + ((gsize) (j + 1) * nodes - 1) * 4, *near = d + ((gsize) j * nodes + 2) * 4;

				tips[k] = MAX (tips[k], sqrt (tip[0] * tip[0] + tip[1] * tip[1] + tip[2] * tip[2]));
				roots[k] = MAX (roots[k], sqrt (near[0] * near[0] + near[1] * near[1] + near[2] * near[2]));
			}
		}
		g_test_message ("%s, shaken: ends go up to %.0f mm, what is near the skin %.0f mm", names[k], 1000.0 * tips[k], 1000.0 * roots[k]);
	}
	g_assert_cmpfloat (tips[0], <, 0.002);
	g_assert_cmpfloat (tips[1], >, 0.04);
	g_assert_cmpfloat (roots[1], <, 0.004);
	g_assert_cmpfloat (tips[2], >, 0.03);
	g_assert_cmpfloat (tips[3], <, 0.5 * tips[4]);
}

/* Large locks end at several heights, few hairs stand off, and hair is darker the deeper it lies;
 * without the new words a layer is what it was. */
static void
test_locks (void)
{
	g_autoptr(LrgHairStyle) style = lrg_hair_style_new ();
	gdouble                 spread[2];
	guint                   k, i;

	for (k = 0; k < 2; k++)
	{
		g_autoptr(LrgGroomCoat) coat = NULL;
		gdouble                 sum = 0.0, squares = 0.0;
		guint                   n;

		g_object_set (style, "layers", 0.0f, "ends-round", 0.0f, "tips", k == 0 ? 0.0f : 0.25f, "stray", 0.0f, "lock-stray", 0.0f, NULL);
		coat = grow (style);
		n = lrg_groom_coat_get_n_strands (coat, 0);
		for (i = 0; i < n; i++)
		{
			gsize         floats;
			const gfloat *p = lrg_groom_coat_get_strand (coat, 0, i, &floats);

			sum += p[floats - 2];
			squares += (gdouble) p[floats - 2] * p[floats - 2];
		}
		spread[k] = sqrt (MAX (squares / n - (sum / n) * (sum / n), 0.0));
	}
	g_test_message ("ends differ by %.0f mm, and by %.0f mm with uneven tips", 1000.0 * spread[0], 1000.0 * spread[1]);
	g_assert_cmpfloat (spread[1], >, spread[0] + 0.006);

	/* light: the mean colour of what lies below is darker with body, and the same without */
	for (k = 0; k < 2; k++)
	{
		g_autoptr(LrgGroomCoat) coat = NULL;
		g_autoptr(LrgMeshData)  mesh = NULL;
		const gfloat           *c;
		gfloat                  low = G_MAXFLOAT, high = 0.0f;
		guint                   n;

		g_object_set (style, "body", (gfloat) k, "color-random", 0.0f, "lock-size", 0.0f, NULL);
		coat = grow (style);
		mesh = lrg_groom_coat_layer_to_mesh (coat, 0, LRG_GROOM_DETAIL_FULL);
		c = lrg_mesh_data_get_colors (mesh, NULL);
		n = lrg_mesh_data_get_n_vertices (mesh);
		for (i = 0; i < n; i++)
		{
			low = MIN (low, c[4 * i + 1]);
			high = MAX (high, c[4 * i + 1]);
		}
		g_test_message ("body %u: colours from %.4f to %.4f", k, low, high);
		spread[k] = high / MAX (low, 1e-6f);
	}
	g_assert_cmpfloat (spread[1], >, 1.5 * spread[0]);
}

/* a group of guides is one of its own: nothing lies between two of them */
static void
test_groups (void)
{
	g_autoptr(LrgGroomGuide) guide = lrg_groom_guide_new ((const gfloat[]) { 0, 0, 0, 0, 1, 0 }, 6);
	guint                    group = 7;

	g_object_get (guide, "group", &group, NULL);
	g_assert_cmpuint (group, ==, 0);
	g_object_set (guide, "group", 2u, NULL);
	g_object_get (guide, "group", &group, NULL);
	g_assert_cmpuint (group, ==, 2);
}

/* the lengths of the hair that grows in a place, m: the mean, and the longest */
static gdouble
length_at (LrgGroomCoat *coat,
           gfloat        round_from,     /* degrees from the front, to the right above 0 */
           gfloat        round_to,
           gfloat        high_from,      /* degrees above the middle of the skull */
           gfloat        high_to,
           guint        *out_n,
           gdouble      *out_most)
{
	const guint n = lrg_groom_coat_get_n_strands (coat, 0);
	gdouble     sum = 0.0;
	guint       i, many = 0;
	gsize       j, floats;

	*out_most = 0.0;
	for (i = 0; i < n; i++)
	{
		const gfloat *p = lrg_groom_coat_get_strand (coat, 0, i, &floats);
		const gfloat  y = p[1] - (1.75f - 0.095f), l = sqrtf (p[0] * p[0] + y * y + p[2] * p[2]);
		const gfloat  high = asinf (y / l) * 57.29578f, round = atan2f (p[2], p[0]) * 57.29578f;
		gdouble       length = 0.0;

		if (round < round_from || round > round_to || high < high_from || high > high_to)
			continue;
		for (j = 3; j < floats; j += 3)
			length += sqrt ((gdouble) (p[j] - p[j - 3]) * (p[j] - p[j - 3]) + (gdouble) (p[j + 1] - p[j - 2]) * (p[j + 1] - p[j - 2]) + (gdouble) (p[j + 2] - p[j - 1]) * (p[j + 2] - p[j - 1]));
		sum += length;
		*out_most = MAX (*out_most, length);
		many++;
	}
	if (out_n != NULL)
		*out_n = many;
	return sum / MAX (many, 1u);
}

/* regions: shorn sides are shorn, one side alone can be, and the top stays as it was */
static void
test_regions (void)
{
	g_autoptr(LrgHairStyle) style = lrg_hair_style_new ();
	g_autoptr(LrgGroomCoat) plain = NULL, sides = NULL, left = NULL;
	gdouble                 was, top, a, b, most;
	guint                   n;

	g_object_set (style, "stray", 0.0f, "tips", 0.0f, NULL);
	plain = grow (style);
	was = length_at (plain, -30.0f, 30.0f, 55.0f, 80.0f, &n, &most);
	g_assert_cmpuint (n, >, 20);
	{
		g_autoptr(LrgHairRegion) region = lrg_hair_region_new (LRG_HAIR_PLACE_SIDES);

		g_object_set (region, "length", 0.004f, "soft", 8.0f, NULL);
		lrg_hair_style_add_region (style, region);
		g_assert_cmpuint (g_list_model_get_n_items (lrg_hair_style_get_regions (style)), ==, 1);
	}
	sides = grow (style);
	a = length_at (sides, 75.0f, 105.0f, 10.0f, 32.0f, &n, &most);
	g_test_message ("%u hairs of a shorn side are %.1f mm long, at most %.1f", n, 1000.0 * a, 1000.0 * most);
	g_assert_cmpuint (n, >, 10);
	g_assert_cmpfloat (a, <, 0.006);
	g_assert_cmpfloat (most, <, 0.015);
	top = length_at (sides, -30.0f, 30.0f, 62.0f, 80.0f, NULL, &most);
	g_test_message ("the top is %.0f mm long, and was %.0f", 1000.0 * top, 1000.0 * was);
	g_assert_cmpfloat (fabs (top - was), <, 0.15 * was);

	/* the left side alone */
	{
		g_autoptr(LrgHairRegion) region = lrg_hair_region_new (LRG_HAIR_PLACE_LEFT);

		lrg_hair_style_clear (style, TRUE, FALSE);
		g_object_set (region, "length", 0.004f, "soft", 8.0f, NULL);
		lrg_hair_style_add_region (style, region);
	}
	left = grow (style);
	a = length_at (left, -105.0f, -75.0f, 10.0f, 32.0f, NULL, &most);
	b = length_at (left, 75.0f, 105.0f, 10.0f, 32.0f, NULL, &most);
	g_test_message ("shorn on the left: %.1f mm there, %.0f mm on the right", 1000.0 * a, 1000.0 * b);
	g_assert_cmpfloat (a, <, 0.006);
	g_assert_cmpfloat (b, >, 0.1);
}

/* colours: a region has its own, and some locks have another one */
static void
test_colors (void)
{
	g_autoptr(LrgHairStyle)  style = lrg_hair_style_new ();
	g_autoptr(LrgHairRegion) region = lrg_hair_region_new (LRG_HAIR_PLACE_FRONT);
	guint                    k;

	g_object_set (style, "body", 0.0f, "color-random", 0.0f, "root-color", "0.02 0.02 0.02", "tip-color", "0.02 0.02 0.02", "streak-color", "0.4 0.02 0.02", NULL);
	g_object_set (region, "color", "0.02 0.02 0.5", "color-amount", 1.0f, "soft", 4.0f, NULL);
	for (k = 0; k < 3; k++)
	{
		g_autoptr(LrgGroomCoat) coat = NULL;
		g_autoptr(LrgMeshData)  mesh = NULL;
		const gfloat           *c;
		guint                   n, i, red = 0, blue = 0;

		if (k == 1)
			g_object_set (style, "streaks", 0.3f, NULL);
		if (k == 2)
		{
			g_object_set (style, "streaks", 0.0f, NULL);
			lrg_hair_style_add_region (style, region);
		}
		coat = grow (style);
		mesh = lrg_groom_coat_layer_to_mesh (coat, 0, LRG_GROOM_DETAIL_FULL);
		c = lrg_mesh_data_get_colors (mesh, NULL);
		n = lrg_mesh_data_get_n_vertices (mesh);
		for (i = 0; i < n; i++)
		{
			red += c[4 * i] > 0.2f;
			blue += c[4 * i + 2] > 0.2f;
		}
		g_test_message ("%.0f %% red, %.0f %% blue", 100.0 * red / n, 100.0 * blue / n);
		if (k == 1)
		{
			g_assert_cmpfloat ((gdouble) red / n, >, 0.15);
			g_assert_cmpfloat ((gdouble) red / n, <, 0.45);
		}
		else
			g_assert_cmpuint (red, ==, 0);
		if (k == 2)
		{
			g_assert_cmpfloat ((gdouble) blue / n, >, 0.03);
			g_assert_cmpfloat ((gdouble) blue / n, <, 0.40);
		}
		else
			g_assert_cmpuint (blue, ==, 0);
	}
}

/* two braids: each half of the hair goes to its own side, and they stay two when shaken */
static void
test_ties (void)
{
	g_autoptr(GError)         error = NULL;
	g_autoptr(LrgHairStyle)   style = lrg_hair_style_new_preset ("two-braids", &error);
	g_autoptr(LrgGroomCoat)   coat = NULL;
	g_autoptr(LrgGroomMotion) motion = NULL;
	g_autoptr(LrgMeshData)    head = new_head ();
	guint                     i, n, wrong = 0, k, guides, nodes;
	const gfloat             *shifts;
	gfloat                    m[16];

	g_assert_no_error (error);
	g_assert_cmpuint (g_list_model_get_n_items (lrg_hair_style_get_ties (style)), ==, 2);
	g_object_set (style, "stray", 0.0f, NULL);
	coat = grow (style);
	n = lrg_groom_coat_get_n_strands (coat, 0);
	for (i = 0; i < n; i++)
	{
		gsize         floats;
		const gfloat *p = lrg_groom_coat_get_strand (coat, 0, i, &floats);

		wrong += p[floats - 1] * p[2] < 0.0f;
	}
	g_test_message ("%u of %u hairs end on the other side", wrong, n);
	g_assert_cmpfloat ((gdouble) wrong / n, <, 0.03);
	motion = lrg_groom_motion_new (coat, 0, 100, "human-hair", &error);
	g_assert_no_error (error);
	lrg_groom_motion_set_skin (motion, head);
	for (k = 0; k < 90; k++)
	{
		lrg_math3d_identity (m);
		m[14] = 0.05f * sinf ((gfloat) k * 0.35f);
		lrg_groom_motion_step (motion, m, 1.0 / 60.0);
	}
	shifts = lrg_groom_motion_get_shifts (motion, &guides, &nodes);
	/* still one on each side */
	wrong = 0;
	for (i = 0; i < guides; i++)
	{
		gsize         floats;
		const gfloat *p = lrg_groom_coat_get_strand (coat, 0, i, &floats);

		wrong += (p[floats - 1] + shifts[4 * ((gsize) i * nodes + nodes - 1u) + 2]) * p[2] < 0.0f;
	}
	g_test_message ("%u of %u swung to the other side", wrong, guides);
	g_assert_cmpuint (wrong, <=, 3);
	/* one tie in code */
	{
		g_autoptr(LrgHairTie)  tie = lrg_hair_tie_new (LRG_HAIR_PLACE_UPPER, LRG_GROOM_TIED_TAIL);
		g_autoptr(LrgGroomTie) place = lrg_groom_tie_new (LRG_GROOM_TIED_BUN, 1.0f, 2.0f, 3.0f);
		g_autoptr(LrgGroomLayer) layer = lrg_groom_layer_new ("x", LRG_GROOM_KIND_HAIR);
		g_autoptr(GListModel)  ties = NULL;

		lrg_hair_style_clear (style, FALSE, TRUE);
		lrg_hair_style_add_tie (style, tie);
		g_assert_cmpuint (g_list_model_get_n_items (lrg_hair_style_get_ties (style)), ==, 1);
		lrg_groom_layer_add_tie (layer, place);
		g_object_get (layer, "ties", &ties, NULL);
		g_assert_cmpuint (g_list_model_get_n_items (ties), ==, 1);
	}
}

/* a style that is built on another says only what differs, in a file and when it is read again */
static void
test_from (void)
{
	g_autoptr(GError)       error = NULL;
	g_autofree gchar       *folder = g_dir_make_tmp ("hair-XXXXXX", &error), *path = g_build_filename (folder, "my.hair.yaml", NULL);
	g_autofree gchar       *text = NULL, *from = NULL;
	g_autoptr(LrgHairStyle) bob = lrg_hair_style_new_preset ("bob", &error), mine = lrg_hair_style_new (), again = NULL, copy = NULL, third = NULL, bad = NULL;
	gfloat                  ends = 0.0f, fringe = 0.0f, wave = 0.0f;
	const gchar            *kept = "# my styles\ntype: hair-styles\nstyles:\n  # the first\n  - name: first\n    from: long     # as it is\n    ends: 0.3\n\n  - name: other\n    from: first\n    wave: 0.01\n";

	g_assert_no_error (error);
	g_object_set (mine, "name", "mine", "ends", 0.28f, NULL);
	lrg_hair_style_set_base (mine, "bob", bob);
	g_object_get (mine, "fringe", &fringe, "ends", &ends, NULL);
	g_assert_cmpfloat (fringe, >, 0.5f);
	g_assert_cmpfloat_with_epsilon (ends, 0.28f, 1e-6f);
	{
		g_autoptr(LrgHairRegion) region = lrg_hair_region_new (LRG_HAIR_PLACE_NAPE);

		g_object_set (region, "length", 0.005f, NULL);
		lrg_hair_style_add_region (mine, region);
	}
	text = lrg_hair_style_save_to_data (mine, &error);
	g_assert_no_error (error);
	g_test_message ("%s", text);
	g_assert_nonnull (strstr (text, "from: \"bob\""));
	g_assert_nonnull (strstr (text, "ends: 0.28"));
	g_assert_null (strstr (text, "fringe"));
	g_assert_null (strstr (text, "root-color"));

	/* into a file that somebody wrote: the rest of it stays */
	g_assert_true (g_file_set_contents (path, kept, -1, NULL));
	g_assert_true (lrg_hair_style_save_to_file (mine, path, &error));
	g_assert_no_error (error);
	g_object_set (mine, "ends", 0.26f, NULL);
	g_assert_true (lrg_hair_style_save_to_file (mine, path, &error));
	{
		g_autofree gchar *now = NULL;

		g_assert_true (g_file_get_contents (path, &now, NULL, NULL));
		g_assert_true (g_str_has_prefix (now, kept));
		g_assert_nonnull (strstr (now, "ends: 0.26"));
		g_assert_null (strstr (now, "ends: 0.28"));
	}
	again = lrg_hair_style_new_from_file (path, "mine", &error);
	g_assert_no_error (error);
	g_object_get (again, "fringe", &fringe, "ends", &ends, "from", &from, NULL);
	g_assert_cmpfloat (fringe, >, 0.5f);
	g_assert_cmpfloat_with_epsilon (ends, 0.26f, 1e-6f);
	g_assert_cmpstr (from, ==, "bob");
	g_assert_cmpuint (g_list_model_get_n_items (lrg_hair_style_get_regions (again)), ==, 1);
	/* one built on one built on a preset */
	third = lrg_hair_style_new_from_file (path, "other", &error);
	g_assert_no_error (error);
	g_object_get (third, "ends", &ends, "wave", &wave, NULL);
	g_assert_cmpfloat_with_epsilon (ends, 0.3f, 1e-6f);
	g_assert_cmpfloat_with_epsilon (wave, 0.01f, 1e-6f);
	copy = lrg_hair_style_copy (again);
	{
		g_autofree gchar *a = lrg_hair_style_save_to_data (copy, NULL), *b = lrg_hair_style_save_to_data (again, NULL);

		g_assert_cmpstr (a, ==, b);
	}
	/* one with words behind its name is that one; one whose name does not stand first is not found, and
	 * is not put there twice as if it were saved */
	g_assert_true (g_file_set_contents (path, "type: hair-styles\nstyles:\n  - name: mine   # the best\n    from: bob\n    ends: 0.4\n", -1, NULL));
	g_assert_true (lrg_hair_style_save_to_file (mine, path, &error));
	g_assert_no_error (error);
	g_clear_object (&again);
	again = lrg_hair_style_new_from_file (path, "mine", &error);
	g_assert_no_error (error);
	g_object_get (again, "ends", &ends, NULL);
	g_assert_cmpfloat_with_epsilon (ends, 0.26f, 1e-6f);
	{
		const gchar      *odd = "type: hair-styles\nstyles:\n  - from: bob\n    name: mine\n    ends: 0.4\n";
		g_autofree gchar *now = NULL;

		g_assert_true (g_file_set_contents (path, odd, -1, NULL));
		g_assert_false (lrg_hair_style_save_to_file (mine, path, &error));
		g_assert_error (error, LRG_DATA_LOADER_ERROR, LRG_DATA_LOADER_ERROR_PROPERTY);
		g_clear_error (&error);
		g_assert_true (g_file_get_contents (path, &now, NULL, NULL));
		g_assert_cmpstr (now, ==, odd);
	}
	/* in a circle, and on nothing */
	bad = lrg_hair_style_new_from_data ("type: hair-styles\nstyles:\n  - {name: a, from: b}\n  - {name: b, from: a}\n", -1, "a", &error);
	g_assert_null (bad);
	g_test_message ("%s", error->message);
	g_clear_error (&error);
	bad = lrg_hair_style_new_from_data ("type: hair-styles\nstyles:\n  - {name: a, from: nobody}\n", -1, "a", &error);
	g_assert_null (bad);
	g_assert_nonnull (strstr (error->message, "nobody"));
	(void) g_remove (path);
	(void) g_rmdir (folder);
}

int
main (int    argc,
      char **argv)
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/hair-style/presets", test_presets);
	g_test_add_func ("/hair-style/words", test_words);
	g_test_add_func ("/hair-style/files", test_files);
	g_test_add_func ("/hair-style/locks", test_locks);
	g_test_add_func ("/hair-style/groups", test_groups);
	g_test_add_func ("/hair-style/regions", test_regions);
	g_test_add_func ("/hair-style/colors", test_colors);
	g_test_add_func ("/hair-style/ties", test_ties);
	g_test_add_func ("/hair-style/from", test_from);
	g_test_add_func ("/hair-style/shaken", test_shaken);
	return g_test_run ();
}
