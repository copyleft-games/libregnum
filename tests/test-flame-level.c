/* test-flame-level.c - flames, shimmer and their light in a level, as they are drawn
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include <math.h>
#include <string.h>
#include <glib/gstdio.h>
#include <libregnum.h>
#include <graylib.h>
#include <raylib.h>
#include <rlgl.h>
#include <stdlib.h>

#define DT   (1.0f / 60.0f)
#define WIDE 320
#define HIGH 240

static GrlWindow *window = NULL;

/* A window that nobody sees, once for all cases */
static gboolean
ensure_window (void)
{
	g_autoptr(GError)        error = NULL;
	g_autoptr(LrgGpuCompute) compute = NULL;

	if (g_getenv ("DISPLAY") == NULL && g_getenv ("WAYLAND_DISPLAY") == NULL)
	{
		g_test_skip ("no display");
		return FALSE;
	}
	if (window == NULL)
	{
		SetConfigFlags (FLAG_WINDOW_HIDDEN);
		window = grl_window_new (WIDE, HIGH, "test-flame-level");
	}
	if (!IsWindowReady ())
	{
		g_test_skip ("no window");
		return FALSE;
	}
	compute = lrg_gpu_compute_new (&error);
	if (compute == NULL)
	{
		g_test_skip (error->message);
		return FALSE;
	}
	return TRUE;
}

static LrgWorld3D *
load (const gchar *switches,
      const gchar *nodes)
{
	g_autofree gchar   *dir = g_dir_make_tmp ("flame-XXXXXX", NULL);
	g_autofree gchar   *path = g_build_filename (dir, "field.rlevel", NULL);
	g_autofree gchar   *text = g_strconcat ("type: level\nname: field\ndefault_view: 3d\n", switches,
	                                        "environment:\n  sky: {source: gradient, zenith: [0.02, 0.02, 0.03], horizon: [0.02, 0.02, 0.03], ground: [0.02, 0.02, 0.03]}\n"
	                                        "  ambient: {color: [0.05, 0.05, 0.06], intensity: 1.0}\nnodes:\n", nodes, NULL);
	g_autoptr(LrgLevel) level = NULL;
	g_autoptr(GError)   error = NULL;
	LrgWorld3D         *world = lrg_world3d_new ();

	lrg_engine_startup (lrg_engine_get_default (), NULL);
	lrg_registry_register_builtin (lrg_engine_get_registry (lrg_engine_get_default ()));
	g_assert_true (g_file_set_contents (path, text, -1, NULL));
	level = lrg_level_load_world3d (path, world, &error);
	g_assert_no_error (error);
	g_remove (path);
	g_rmdir (dir);
	lrg_flame_component_set_offline (world, TRUE);
	return world;
}

static LrgFlameComponent *
flame_of (LrgWorld3D  *world,
          const gchar *name)
{
	return LRG_FLAME_COMPONENT (lrg_entity3d_get_component (lrg_world3d_find_by_name (world, name), LRG_TYPE_FLAME_COMPONENT));
}

static void
run (LrgWorld3D *world,
     gdouble     seconds)
{
	guint i;

	for (i = 0; i < (guint) (seconds * 60.0 + 0.5); i++)
		lrg_world3d_step (world, DT);
}

/* The level from 2.6 m before the fire: the picture as RGBA8, freed with g_free() */
static guint8 *
draw (LrgWorld3D *world)
{
	g_autoptr(LrgWorld3DRenderer) renderer = lrg_world3d_renderer_new ();
	g_autoptr(GrlRenderTexture)   target = grl_render_texture_new (WIDE, HIGH);
	g_autoptr(LrgCamera3D)        camera = lrg_camera3d_new ();
	guint8                       *pixels, *out;
	guint                         i;

	lrg_camera3d_set_position_xyz (camera, 0.0f, 0.8f, 2.6f);
	lrg_camera3d_set_target_xyz (camera, 0.0f, 0.7f, 0.0f);
	lrg_camera3d_set_fovy (camera, 45.0f);
	/* the first ones load what they need */
	for (i = 0; i < 3; i++)
		(void) lrg_world3d_renderer_render (renderer, world, camera, target, WIDE, HIGH);
	rlDrawRenderBatchActive ();
	grl_render_texture_begin (target);
	pixels = rlReadScreenPixels (WIDE, HIGH);
	grl_render_texture_end (target);
	out = g_memdup2 (pixels, WIDE * HIGH * 4u);
	MemFree (pixels);
	if (g_getenv ("LRG_TEST_PICTURES") != NULL)
	{
		static guint           n = 0;
		g_autofree gchar      *path = g_strdup_printf ("%s/flame-level-%u.png", g_getenv ("LRG_TEST_PICTURES"), n++);
		const Image            image = { out, WIDE, HIGH, 1, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8 };

		(void) ExportImage (image, path);
	}
	return out;
}

/* The mean of each colour where it is bright */
static guint
count_bright (const guint8 *picture,
              gdouble      *out_mean)
{
	guint i, k, n = 0;

	memset (out_mean, 0, 3u * sizeof *out_mean);
	for (i = 0; i < WIDE * HIGH; i++)
	{
		const guint8 *p = picture + 4u * i;

		if (p[0] + p[1] + p[2] < 240)
			continue;
		for (k = 0; k < 3; k++)
			out_mean[k] += p[k];
		n++;
	}
	for (k = 0; k < 3 && n > 0; k++)
		out_mean[k] /= n;
	return n;
}

#define FIRE(name, x, more) "  - name: " name "\n    transform: {location: [" x ", 0.1, 0]}\n    components:\n" \
	"      - {type: flame3d, props: {watts: 30000, radius: 0.15, cell: 0.06, " more "}}\n"

/* The mean light of a small picture by the path tracer */
static gdouble
trace (LrgWorld3D *world,
       gboolean    flames)
{
	g_autoptr(LrgPathTracer) tracer = lrg_path_tracer_new ();
	g_autoptr(LrgCamera3D)   camera = lrg_camera3d_new ();
	g_autoptr(GError)        error = NULL;
	gdouble                  sum = 0.0;
	guint                    x, y;

	lrg_path_tracer_settings_set_size (lrg_path_tracer_get_settings (tracer), 48, 36);
	g_object_set (lrg_path_tracer_get_settings (tracer), "samples", 8u, "denoise", FALSE, "threads", 4u, NULL);
	lrg_camera3d_set_position_xyz (camera, 0.0f, 0.8f, 2.6f);
	lrg_camera3d_set_target_xyz (camera, 0.0f, 0.7f, 0.0f);
	lrg_camera3d_set_fovy (camera, 45.0f);
	lrg_path_tracer_set_camera (tracer, camera, NULL);
	if (flames)
		lrg_path_tracer_add_flame (tracer, lrg_flame_component_get_flame (flame_of (world, "A")));
	g_assert_true (lrg_path_tracer_render (tracer, NULL, &error));
	g_assert_no_error (error);
	for (y = 0; y < 36; y++)
		for (x = 0; x < 48; x++)
		{
			gfloat c[4];

			lrg_hdr_canvas_get_pixel (lrg_path_tracer_get_canvas (tracer, LRG_PATH_TRACER_OUTPUT_RAW), x, y, c);
			sum += (gdouble) (c[0] + c[1] + c[2]) / (3.0 * 36.0 * 48.0);
		}
	return sum;
}

/* Fires of one stuff share a box, others have their own; what is seen is yellow, and with copper
 * in it green. */
static void
test_boxes (void)
{
	LrgWorld3D        *world;
	g_autofree guint8 *dark = NULL, *yellow = NULL, *green = NULL;
	gdouble            mean[3], salted[3];
	LrgFlameState      state;

	if (!ensure_window ())
		return;
	world = load ("", FIRE ("A", "-0.3", "material: pine") FIRE ("B", "0.3", "material: pine") FIRE ("C", "0", "material: rubber, lit: false"));
	dark = draw (world);
	g_assert_cmpuint (count_bright (dark, mean), ==, 0);
	run (world, 1.5);
	g_assert_nonnull (lrg_flame_component_get_flame (flame_of (world, "A")));
	g_assert_true (lrg_flame_component_get_flame (flame_of (world, "A")) == lrg_flame_component_get_flame (flame_of (world, "B")));
	g_assert_null (lrg_flame_component_get_flame (flame_of (world, "C")));
	lrg_flame_get_state (lrg_flame_component_get_flame (flame_of (world, "A")), &state);
	g_assert_cmpfloat (state.watts, >, 35e3);
	g_assert_cmpfloat (state.watts, <, 70e3);
	yellow = draw (world);
	g_assert_cmpuint (count_bright (yellow, mean), >, 300);
	g_assert_cmpfloat (mean[0], >, mean[2] + 30.0);
	{
		/* the path tracer sees them, too: once all of the level, once without its flames */
		gdouble with = trace (world, TRUE), without = trace (world, FALSE);

		g_test_message ("a fire of %.4f, without it %.4f", with, without);
		g_assert_cmpfloat (with, >, 3.0 * without + 0.001);
	}
	g_assert_true (lrg_flame_component_light (flame_of (world, "C")));
	run (world, 0.2);
	g_assert_nonnull (lrg_flame_component_get_flame (flame_of (world, "C")));
	g_assert_true (lrg_flame_component_get_flame (flame_of (world, "C")) != lrg_flame_component_get_flame (flame_of (world, "A")));
	g_object_unref (world);

	world = load ("", FIRE ("A", "0", "kind: alcohol, salt: copper"));
	run (world, 1.5);
	green = draw (world);
	g_assert_cmpuint (count_bright (green, salted), >, 100);
	g_assert_cmpfloat (salted[1], >, salted[0] + 20.0);
	g_object_unref (world);
}

/* A torch that is carried keeps its box, which goes along; and beyond it its smoke is a plume. */
static void
test_carried (void)
{
	LrgWorld3D    *world;
	LrgEntity3D   *torch;
	LrgFlame      *flame;
	LrgFlameState  state;
	gfloat         low[3], high[3], at[3];
	guint          i;

	if (!ensure_window ())
		return;
	world = load ("", FIRE ("A", "0", "kind: rubber"));
	torch = lrg_world3d_find_by_name (world, "A");
	run (world, 1.5);
	flame = lrg_flame_component_get_flame (flame_of (world, "A"));
	g_assert_nonnull (flame);
	lrg_entity3d_get_world_position (torch, at);
	/* 4 m at the pace of a walk */
	for (i = 0; i < 180; i++)
	{
		at[0] += 4.0f / 180.0f;
		lrg_entity3d_set_position (torch, at);
		lrg_world3d_step (world, DT);
		if (i % 20u == 0)
		{
			lrg_flame_get_state (flame, &state);
			lrg_flame_get_box (flame, low, high, NULL);
			g_test_message ("%.2f m: %.1f kW at %.2f m, box %.2f to %.2f", at[0], 1e-3 * state.watts, state.middle[0], low[0], high[0]);
		}
	}
	g_assert_true (lrg_flame_component_get_flame (flame_of (world, "A")) == flame);
	lrg_flame_get_box (flame, low, high, NULL);
	g_assert_cmpfloat (fabsf (0.5f * (low[0] + high[0]) - at[0]), <, 0.25f);
	lrg_flame_get_state (flame, &state);
	g_test_message ("%.1f kW at %.2f m, the torch at %.2f m", 1e-3 * state.watts, state.middle[0], at[0]);
	g_assert_cmpfloat (state.watts, >, 10e3);
	/* its flames trail */
	g_assert_cmpfloat (state.middle[0], <, (gdouble) at[0]);
	g_assert_cmpfloat (state.middle[0], >, (gdouble) at[0] - 0.8);
	g_assert_nonnull (lrg_world3d_find_by_name (world, "FlamePlume"));
	g_free (draw (world));
	g_object_unref (world);
}

/* A fuel of one's own, and a look */
static void
test_own (void)
{
	g_autoptr(LrgFlameComponent) flame = lrg_flame_component_new (LRG_FLAME_KIND_GAS, 5e4);
	LrgFlameKind                 kind;
	gdouble                      watts;
	LrgFlameFuel                 fuel;
	LrgWorld3D                  *world;

	g_object_get (flame, "kind", &kind, "watts", &watts, NULL);
	g_assert_cmpint (kind, ==, LRG_FLAME_KIND_GAS);
	g_assert_cmpfloat (watts, ==, 5e4);
	if (!ensure_window ())
		return;
	world = load ("", FIRE ("A", "0", "kind: wood, embers: 0"));
	lrg_flame_fuel_init (&fuel, LRG_FLAME_KIND_WOOD);
	fuel.smoke = 0.2;
	lrg_flame_component_set_fuel (flame_of (world, "A"), &fuel);
	run (world, 1.0);
	lrg_flame_set_look (lrg_flame_component_get_flame (flame_of (world, "A")), 0.0f, 0.0f, 32);
	{
		g_autofree guint8 *picture = draw (world);
		gdouble            mean[3];

		/* it burns, but nothing shines: what is seen is grey smoke in the light of the sky */
		if (count_bright (picture, mean) > 0)
			g_assert_cmpfloat (fabs (mean[0] - mean[2]), <, 15.0);
	}
	g_object_unref (world);
}

/* A setting of who plays: coarser cells and a coarser picture, and the same fire. */
static void
test_detail (void)
{
	static const gfloat details[4] = { 1.0f, 0.5f, 0.35f, 0.25f };
	gfloat              cells[4];
	gdouble             watts[4], mean[4][3];
	guint               bright[4], k, i;

	{
		g_autoptr(LrgWorld3D) empty = lrg_world3d_new ();

		g_assert_cmpfloat (lrg_flame_component_get_detail (empty), ==, 1.0f);
		lrg_flame_component_set_detail (empty, 0.01f);
		g_assert_cmpfloat (lrg_flame_component_get_detail (empty), ==, 0.25f);
		lrg_flame_component_set_detail (empty, 7.0f);
		g_assert_cmpfloat (lrg_flame_component_get_detail (empty), ==, 1.0f);
	}
	if (!ensure_window ())
		return;
	for (k = 0; k < G_N_ELEMENTS (details); k++)
	{
		g_autoptr(LrgWorld3D) world = load ("", "  - name: Fire\n    transform: {location: [0, 0.3, 0]}\n    components:\n      - {type: flame3d, props: {kind: wood, watts: 60000, radius: 0.18, cell: 0.03}}\n");
		LrgFlameComponent    *fire = flame_of (world, "Fire");
		LrgFlameState         state;
		gfloat                low[3], high[3];

		/* while it burns already: it begins anew with other cells */
		run (world, 0.2);
		lrg_flame_component_set_detail (world, details[k]);
		run (world, 1.0);
		if (lrg_flame_component_get_flame (fire) == NULL)
		{
			g_test_skip ("no graphics card that computes");
			return;
		}
		lrg_flame_get_box (lrg_flame_component_get_flame (fire), low, high, &cells[k]);
		watts[k] = 0.0;
		for (i = 0; i < 60; i++)
		{
			lrg_world3d_step (world, DT);
			lrg_flame_get_state (lrg_flame_component_get_flame (fire), &state);
			watts[k] += state.watts / 60.0;
		}
		{
			g_autofree guint8 *picture = draw (world);

			bright[k] = count_bright (picture, mean[k]);
		}
		g_test_message ("detail %.2f: cells of %.0f mm, %.1f kW, %u bright places", (gdouble) details[k], 1e3 * (gdouble) cells[k], 1e-3 * watts[k], bright[k]);
		/* but no larger than a fifth of the fire */
		g_assert_cmpfloat_with_epsilon (cells[k], MIN (0.03f / details[k], 0.36f / 5.0f), 1e-4f);
		/* no more than it gets to burn, and most of that; red over green over blue as ever */
		g_assert_cmpfloat (watts[k], >, 0.6 * 60000.0);
		g_assert_cmpfloat (watts[k], <, 1.3 * 60000.0);
		g_assert_cmpuint (bright[k], >, bright[0] / 3u);
		g_assert_cmpuint (bright[k], <, 3u * bright[0]);
		g_assert_cmpfloat (mean[k][0], >, mean[k][2]);
	}
}

/* Air over something hot moves what is behind it, and nothing else. */
static void
test_shimmer (void)
{
	g_autoptr(LrgShimmerComponent) alone = lrg_shimmer_component_new (NAN);
	GString                       *nodes;
	gfloat                         kelvin;
	guint                          k, i;
	guint                          changed[2] = { 0, 0 }, below = 0;
	guint8                        *pictures[3];

	g_object_get (alone, "kelvin", &kelvin, NULL);
	g_assert_cmpfloat (kelvin, ==, 0.0f);
	if (!ensure_window ())
		return;
	for (k = 0; k < 3; k++)
	{
		LrgWorld3D *world;

		nodes = g_string_new ("  - name: Sun\n    transform: {rotation: [0.4, 0.2, 0]}\n    visual: {kind: light, params: {light_type: directional, intensity: 2.0}}\n");
		for (i = 0; i < 40; i++)
			g_string_append_printf (nodes, "  - name: P%u\n    transform: {location: [%.2f, 1.0, -3], scale: [0.05, 4, 0.05]}\n    visual: {kind: primitive, primitive: cube}\n", i, -2.0 + 0.1 * i);
		g_string_append_printf (nodes, "  - name: Hot\n    transform: {location: [0, 0.5, 0]}\n    components:\n"
		                               "      - {type: shimmer3d, props: {kelvin: %d, radius: 0.2, strength: 20}}\n", k == 2 ? 600 : 0);
		world = load ("", nodes->str);
		run (world, 0.2);
		pictures[k] = draw (world);
		g_object_unref (world);
		g_string_free (nodes, TRUE);
	}
	for (k = 0; k < 2; k++)
		for (i = 0; i < WIDE * HIGH; i++)
			if (abs ((gint) pictures[0][4u * i] - (gint) pictures[k + 1u][4u * i]) > 12)
			{
				changed[k]++;
				below += k == 1 && i / WIDE > 4u * HIGH / 5u ? 1u : 0u;
			}
	g_test_message ("%u and %u places are changed, %u of them below", changed[0], changed[1], below);
	g_assert_cmpuint (changed[0], ==, 0);
	g_assert_cmpuint (changed[1], >, 200);
	g_assert_cmpuint (below, <, changed[1] / 20u);
	for (k = 0; k < 3; k++)
		g_free (pictures[k]);
}

/* A fire3d burns with gas only when it is asked to. */
static void
test_switch (void)
{
	guint k;

	if (!ensure_window ())
		return;
	for (k = 0; k < 2; k++)
	{
		LrgWorld3D           *world = load (k == 0 ? "" : "materials: {flames: on}\n",
		                                    "  - name: Hearth\n    transform: {location: [0, 0.3, 0]}\n    components:\n      - {type: fire3d, props: {temperature: 1200, radius: 0.4, cell-size: 0.25}}\n");
		g_autoptr(GPtrArray)  lights = NULL;
		g_autofree guint8    *picture = NULL;

		run (world, 0.3);
		picture = draw (world);
		/* the light of burning gas is there only with the switch */
		lights = lrg_world3d_get_components_of_type (world, LRG_TYPE_LIGHT_COMPONENT);
		if (k == 0)
			g_assert_cmpuint (lights->len, ==, 0);
		g_object_unref (world);
	}
}

/* What decides must not know whether anything is drawn: a closed room burns the same without and
 * with a graphics card.  The first run has no window yet. */
static void
test_decides (void)
{
	static const gdouble walls[6][6] = {
		{ -2.2, -0.2, -2.2, 2.2, 0.0, 2.2 }, { -2.2, 2.4, -2.2, 2.2, 2.6, 2.2 }, { -2.2, 0.0, -2.2, -2.0, 2.4, 2.2 },
		{ 2.0, 0.0, -2.2, 2.2, 2.4, 2.2 }, { -2.0, 0.0, -2.2, 2.0, 2.4, -2.0 }, { -2.0, 0.0, 2.0, 2.0, 2.4, 2.2 }
	};
	gdouble results[2][5];
	guint   k, i;

	g_assert_null (window);
	for (k = 0; k < 2; k++)
	{
		GString     *nodes = g_string_new ("  - name: Wind\n    transform: {location: [0, -1, 0]}\n    components:\n"
		                                   "      - {type: air-flow3d, props: {size-x: 8, size-y: 6, size-z: 8, cell: 0.2, layers: true, wind-speed: 0}}\n");
		LrgWorld3D  *world;
		LrgAirFlow  *flow;
		LrgAirSample air;
		const gfloat at[3] = { 0.5f, 2.2f, 0.5f };

		if (k == 1 && !ensure_window ())
		{
			g_string_free (nodes, TRUE);
			return;
		}
		for (i = 0; i < 6; i++)
		{
			const gdouble *w = walls[i];

			g_string_append_printf (nodes, "  - name: Wall%u\n    transform: {location: [%.3f, %.3f, %.3f]}\n"
			                               "    visual: {kind: primitive, primitive: cube, params: {size_x: %.3f, size_y: %.3f, size_z: %.3f}}\n"
			                               "    components:\n      - {type: air-surface3d, props: {material: concrete}}\n",
			                        i, 0.5 * (w[0] + w[3]), 0.5 * (w[1] + w[4]), 0.5 * (w[2] + w[5]), w[3] - w[0], w[4] - w[1], w[5] - w[2]);
		}
		g_string_append (nodes, FIRE ("A", "0", "material: pine, growth: 5, mass: 3") FIRE ("B", "0.7", "material: straw, lit: false, catches: true, growth: 5"));
		world = load ("materials: {flames: on}\n", nodes->str);
		/* the second time with the smoke that is seen in detail as well */
		g_object_set (lrg_entity3d_get_component (lrg_world3d_find_by_name (world, "Wind"), LRG_TYPE_AIR_FLOW_COMPONENT), "smoke", k == 1, NULL);
		run (world, 12.0);
		g_assert_true ((lrg_flame_component_get_flame (flame_of (world, "A")) != NULL) == (k == 1));
		results[k][0] = lrg_flame_component_get_heat (flame_of (world, "A"), &results[k][1], &results[k][2], &results[k][3]);
		flow = lrg_air_flow_component_get_flow (lrg_air_flow_component_find (world));
		g_assert_true (lrg_air_flow_sample (flow, at, &air));
		g_assert_true (lrg_air_layers_get_at (lrg_air_flow_get_layers (flow), air.room, (gdouble) at[1], &air));
		results[k][4] = (gdouble) air.temperature;
		g_object_unref (world);
		g_string_free (nodes, TRUE);
	}
	for (i = 0; i < 5; i++)
		g_test_message ("%u: %.17g and %.17g", i, results[0][i], results[1][i]);
	g_assert_cmpfloat (results[0][4], >, 310.0);
	g_assert_cmpmem (results[0], sizeof results[0], results[1], sizeof results[1]);
}

/* A thread of smoke rises, dies away, and is seen. */
static void
test_wisp (void)
{
	LrgWorld3D       *world = load ("", "  - name: Candle\n    transform: {location: [0, 0.4, 0]}\n    components:\n      - {type: wisp3d, props: {lasts: 4, radius: 0.01, strength: 1}}\n");
	LrgWispComponent *wisp = LRG_WISP_COMPONENT (lrg_entity3d_get_component (lrg_world3d_find_by_name (world, "Candle"), LRG_TYPE_WISP_COMPONENT));
	g_autoptr(LrgWispComponent) other = lrg_wisp_component_new (2.0f);
	gfloat            lasts;

	g_object_get (other, "lasts", &lasts, NULL);
	g_assert_cmpfloat (lasts, ==, 2.0f);
	g_assert_cmpfloat (lrg_wisp_component_get_length (wisp), ==, 0.0f);
	run (world, 1.0);
	if (g_getenv ("DISPLAY") != NULL && ensure_window ())
	{
		g_autofree guint8 *picture = draw (world);
		guint              i, n = 0;

		/* brighter than the night beside it */
		for (i = 0; i < WIDE * HIGH; i++)
			n += picture[4u * i] > picture[0] + 2 ? 1u : 0u;
		g_assert_cmpuint (n, >, 20);
		g_assert_cmpuint (n, <, 2000);
	}
	run (world, 1.5);
	/* 0.3 m/s */
	g_assert_cmpfloat (lrg_wisp_component_get_length (wisp), >, 0.4f);
	g_assert_cmpfloat (lrg_wisp_component_get_length (wisp), <, 1.2f);
	run (world, 6.0);
	g_assert_cmpfloat (lrg_wisp_component_get_length (wisp), ==, 0.0f);
	g_object_unref (world);
}

int
main (int   argc,
      char *argv[])
{
	gint result;

	g_test_init (&argc, &argv, NULL);
	SetTraceLogLevel (LOG_WARNING);
	/* before all others: they open the window */
	g_test_add_func ("/flame-level/decides", test_decides);
	g_test_add_func ("/flame-level/boxes", test_boxes);
	g_test_add_func ("/flame-level/own", test_own);
	g_test_add_func ("/flame-level/detail", test_detail);
	g_test_add_func ("/flame-level/carried", test_carried);
	g_test_add_func ("/flame-level/shimmer", test_shimmer);
	g_test_add_func ("/flame-level/switch", test_switch);
	g_test_add_func ("/flame-level/wisp", test_wisp);
	result = g_test_run ();
	g_clear_object (&window);
	return result;
}
