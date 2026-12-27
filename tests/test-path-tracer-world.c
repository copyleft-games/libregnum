/* test-path-tracer-world.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgPathTracer: everything a game world contains besides plain meshes, and
 * whether the picture agrees with the real-time renderer.
 *
 * Most tests need no window.  The /gpu/ ones draw the same world with
 * LrgWorld3DRenderer on the isolated display of build-aux/xrun.sh and
 * compare the brightness.  LRG_TEST_PATH_TRACER_SHOT=DIR writes their
 * pictures, path traced and real-time.
 */

#include <math.h>
#include <string.h>
#ifdef __linux__
#include <malloc.h>
#endif
#include <glib/gstdio.h>
#include <libregnum.h>
#include <raylib.h>
#include "lrg-test-glb.h"

static gboolean gpu_ready = FALSE;

#define assert_near(a, b, eps) g_assert_cmpfloat_with_epsilon ((gdouble)(a), (gdouble)(b), (gdouble)(eps))

/* ==========================================================================
 * Helpers
 * ========================================================================== */

static LrgPathTracer *
new_tracer (guint width,
            guint height,
            guint samples)
{
	LrgPathTracer         *pt = lrg_path_tracer_new ();
	LrgPathTracerSettings *s = lrg_path_tracer_get_settings (pt);

	lrg_path_tracer_settings_set_size (s, width, height);
	if (g_getenv ("LRG_TEST_MEMCHECK") != NULL)
		samples = 1;
	g_object_set (s, "samples", samples, "denoise", FALSE, "threads", 4u, NULL);
	return pt;
}

static gboolean
memcheck (void)
{
	return g_getenv ("LRG_TEST_MEMCHECK") != NULL;
}

static void
render (LrgPathTracer *pt)
{
	g_autoptr(GError) error = NULL;

	g_assert_true (lrg_path_tracer_render (pt, NULL, &error));
	g_assert_no_error (error);
}

static void
pixel (LrgPathTracer       *pt,
       LrgPathTracerOutput  output,
       guint                x,
       guint                y,
       gfloat              *out)
{
	lrg_hdr_canvas_get_pixel (lrg_path_tracer_get_canvas (pt, output), x, y, out);
}

/* The mean of a part of a picture. */
static void
mean_rect (LrgPathTracer       *pt,
           LrgPathTracerOutput  output,
           guint                x0,
           guint                y0,
           guint                x1,
           guint                y1,
           gdouble             *out)
{
	guint x;
	guint y;
	gint  k;

	out[0] = out[1] = out[2] = out[3] = 0.0;
	for (y = y0; y < y1; y++)
	{
		for (x = x0; x < x1; x++)
		{
			gfloat c[4];

			pixel (pt, output, x, y, c);
			for (k = 0; k < 4; k++)
				out[k] += (gdouble)c[k] / (gdouble)((x1 - x0) * (y1 - y0));
		}
	}
}

/* Looks from @eye at @target; an orthographic view of @ortho units, or a
 * perspective one of 45 degrees when that is 0. */
static void
look (LrgPathTracer *pt,
      gfloat         ex,
      gfloat         ey,
      gfloat         ez,
      gfloat         tx,
      gfloat         ty,
      gfloat         tz,
      gfloat         ortho)
{
	LrgWorld3DView v;

	lrg_world3d_view_init (&v, 100.0f, 100.0f);
	v.position[0] = ex;
	v.position[1] = ey;
	v.position[2] = ez;
	v.target[0] = tx;
	v.target[1] = ty;
	v.target[2] = tz;
	v.fovy = 45.0f;
	if (fabsf (ex - tx) + fabsf (ez - tz) < 1e-6f)
	{
		v.up[0] = v.up[1] = 0.0f;
		v.up[2] = -1.0f;
	}
	if (ortho > 0.0f)
	{
		v.orthographic = TRUE;
		v.ortho_height = ortho;
	}
	lrg_path_tracer_set_view (pt, &v, NULL);
}

static LrgEntity3D *
add (LrgWorld3D *world,
     gpointer    component,
     gfloat      x,
     gfloat      y,
     gfloat      z)
{
	LrgEntity3D *e = lrg_entity3d_new ();

	lrg_entity3d_set_position_xyz (e, x, y, z);
	lrg_entity3d_add_component (e, LRG_COMPONENT (component));
	lrg_world3d_add_entity (world, e);
	g_object_unref (component);
	g_object_unref (e);
	return e;
}

static void
add_sun (LrgWorld3D *world,
         gfloat      intensity,
         gfloat      pitch,
         gfloat      yaw)
{
	LrgLightComponent *light = lrg_light_component_new_with_kind (LRG_LIGHT3D_DIRECTIONAL);
	LrgEntity3D       *e;

	g_object_set (light, "intensity", intensity, "cast-shadows", TRUE, NULL);
	e = add (world, light, 0.0f, 0.0f, 0.0f);
	{
		const gfloat euler[3] = { pitch * (gfloat)G_PI / 180.0f, yaw * (gfloat)G_PI / 180.0f, 0.0f };

		lrg_entity3d_set_rotation_euler (e, euler);
		lrg_world3d_step (world, 1.0f / 60.0f);
	}
}

static void
assert_complete (LrgPathTracer *pt)
{
	g_auto(GStrv) out = lrg_path_tracer_get_left_out (pt);
	guint         i;

	for (i = 0; out[i] != NULL; i++)
		g_test_message ("left out: %s", out[i]);
	g_assert_cmpuint (g_strv_length (out), ==, 0);
}

static gboolean
is_left_out (LrgPathTracer *pt,
             const gchar   *what)
{
	g_auto(GStrv) out = lrg_path_tracer_get_left_out (pt);
	guint         i;

	for (i = 0; out[i] != NULL; i++)
		if (strstr (out[i], what) != NULL)
			return TRUE;
	return FALSE;
}

static void
save_pair (LrgPathTracer *pt,
           GrlImage      *other,
           const gchar   *name)
{
	const gchar         *dir = g_getenv ("LRG_TEST_PATH_TRACER_SHOT");
	g_autoptr(GrlImage)  image = NULL;
	g_autofree gchar    *a = NULL;
	g_autofree gchar    *b = NULL;

	if (dir == NULL)
		return;
	a = g_strdup_printf ("%s/%s-traced.png", dir, name);
	b = g_strdup_printf ("%s/%s-real-time.png", dir, name);
	image = lrg_path_tracer_to_image (pt, LRG_TONEMAP_OPERATOR_NONE, 0.0f);
	g_assert_true (grl_image_export (image, a));
	if (other != NULL)
		g_assert_true (grl_image_export (other, b));
}

static gfloat
lin (gfloat c)
{
	return powf (c, 2.2f);
}

/* ==========================================================================
 * Terrain and foliage
 * ========================================================================== */

/* 2 x 2 chunks of 8 units: red in the west, green in the east, blended
 * between them, with a hole. */
static LrgTerrainAsset *
new_terrain (void)
{
	LrgTerrainAsset *asset = lrg_terrain_asset_new (8, 8.0f, 2, 2);
	guint            nx;
	guint            nz;
	guint            x;
	guint            z;

	if (lrg_terrain_asset_get_n_layers (asset) == 0)
		lrg_terrain_asset_add_layer (asset, "west");
	while (lrg_terrain_asset_get_n_layers (asset) < 2)
		lrg_terrain_asset_add_layer (asset, "east");
	lrg_terrain_layer_set_color (lrg_terrain_asset_get_layer (asset, 0), 1.0f, 0.0f, 0.0f, 1.0f);
	lrg_terrain_layer_set_color (lrg_terrain_asset_get_layer (asset, 1), 0.0f, 1.0f, 0.0f, 1.0f);
	lrg_terrain_asset_get_samples (asset, &nx, &nz);
	for (z = 0; z < nz; z++)
	{
		for (x = 0; x < nx; x++)
		{
			gfloat e = CLAMP (((gfloat)x - 6.0f) / 4.0f, 0.0f, 1.0f);
			gfloat w[2];

			w[0] = 1.0f - e;
			w[1] = e;
			lrg_terrain_asset_set_weights (asset, x, z, w, 2);
			lrg_terrain_asset_set_height (asset, x, z, 1.0f);
		}
	}
	return asset;
}

static void
test_terrain (void)
{
	g_autoptr(LrgWorld3D)      world = lrg_world3d_new ();
	g_autoptr(LrgTerrainAsset) asset = new_terrain ();
	g_autoptr(LrgPathTracer)   pt = new_tracer (64, 64, 4);
	LrgTerrainComponent       *tc = lrg_terrain_component_new_with_asset (asset);
	gfloat                     px[4];

	lrg_terrain_asset_set_hole (asset, 2, 2, TRUE);
	add (world, tc, 0.0f, 0.0f, 0.0f);
	look (pt, 8.0f, 20.0f, 8.0f, 8.0f, 0.0f, 8.0f, 16.0f);
	g_object_set (lrg_path_tracer_get_settings (pt), "transparent-background", TRUE, NULL);
	lrg_path_tracer_set_sky_color (pt, 1.0f, 1.0f, 1.0f);
	g_assert_cmpuint (lrg_path_tracer_add_world (pt, world), ==, 4);
	assert_complete (pt);
	/* no skirts: two triangles a cell, less the hole */
	g_assert_cmpuint (lrg_path_tracer_get_n_triangles (pt), ==, 2u * (16u * 16u - 1u));
	render (pt);
	pixel (pt, LRG_PATH_TRACER_OUTPUT_DEPTH, 32, 32, px);
	assert_near (px[0], 19.0, 1e-3);
	pixel (pt, LRG_PATH_TRACER_OUTPUT_ALBEDO, 6, 40, px);
	g_assert_cmpfloat (px[0], >, 0.9f);
	g_assert_cmpfloat (px[1], <, 0.1f);
	pixel (pt, LRG_PATH_TRACER_OUTPUT_ALBEDO, 58, 40, px);
	g_assert_cmpfloat (px[1], >, 0.9f);
	/* half of each, mixed as display colours like the real-time bake */
	pixel (pt, LRG_PATH_TRACER_OUTPUT_ALBEDO, 32, 40, px);
	assert_near (px[0], lin (0.5f) + 0.03f, 0.06);
	assert_near (px[1], lin (0.5f) + 0.03f, 0.06);
	/* cell (2, 2) covers x and z 2 .. 3: pixels 8 .. 12 */
	pixel (pt, LRG_PATH_TRACER_OUTPUT_RAW, 10, 10, px);
	assert_near (px[3], 0.0, 1e-6);
}

static void
test_foliage (void)
{
	g_autoptr(LrgWorld3D)      world = lrg_world3d_new ();
	g_autoptr(LrgPathTracer)   pt = new_tracer (64, 64, 4);
	g_autoptr(LrgFoliage)      set = lrg_foliage_new ();
	g_autoptr(LrgFoliageLayer) trees = lrg_foliage_layer_new ("trees", LRG_FOLIAGE_KIND_MESH);
	g_autoptr(LrgFoliageLayer) grass = lrg_foliage_layer_new ("grass", LRG_FOLIAGE_KIND_GRASS);
	g_autoptr(LrgFoliageLayer) lost = lrg_foliage_layer_new ("lost", LRG_FOLIAGE_KIND_MESH);
	LrgFoliageComponent       *fc = lrg_foliage_component_new ();
	LrgFoliageInstance         in;
	guint                      i;
	guint                      n_meshes;
	gfloat                     px[4];

	lrg_foliage_set_grid (set, 16, 16, 1.0f);
	lrg_foliage_layer_set_mesh (trees, "builtin:conifer");
	lrg_foliage_layer_set_size (trees, 2.0f, 4.0f);
	lrg_foliage_layer_set_size (grass, 1.5f, 1.0f);
	lrg_foliage_layer_set_color (grass, 0.0f, 1.0f, 0.0f, 1.0f);
	lrg_foliage_layer_set_mesh (lost, "nowhere.glb");
	lrg_foliage_add_layer (set, trees);
	lrg_foliage_add_layer (set, grass);
	lrg_foliage_add_layer (set, lost);
	memset (&in, 0, sizeof in);
	in.up[1] = 1.0f;
	in.scale = 1.0f;
	for (i = 0; i < 3; i++)
	{
		in.position[0] = 2.0f + 5.0f * (gfloat)i;
		in.position[2] = 8.0f;
		in.yaw = (gfloat)i;
		g_assert_true (lrg_foliage_add_instance (set, 0, &in));
	}
	in.position[0] = 4.5f;
	g_assert_true (lrg_foliage_add_instance (set, 1, &in));
	lrg_foliage_component_set_foliage_set (fc, set);
	add (world, fc, 0.0f, 0.0f, 0.0f);
	look (pt, 7.0f, 2.0f, 30.0f, 7.0f, 2.0f, 0.0f, 16.0f);
	/* three trees and one mesh of grass */
	g_assert_cmpuint (lrg_path_tracer_add_world (pt, world), ==, 4);
	n_meshes = lrg_path_tracer_get_n_meshes (pt);
	g_assert_cmpuint (n_meshes, ==, 2);
	g_assert_false (is_left_out (pt, "without a readable mesh"));
	/* a layer nobody planted is no loss; one plant of it is */
	g_assert_true (lrg_foliage_add_instance (set, 2, &in));
	lrg_path_tracer_clear (pt);
	lrg_path_tracer_add_world (pt, world);
	g_assert_true (is_left_out (pt, "without a readable mesh"));
	render (pt);
	/* the middle tree stands at x = 7, 0 .. 4 units high */
	pixel (pt, LRG_PATH_TRACER_OUTPUT_DEPTH, 32, 30, px);
	assert_near (px[0], 22.0, 1.5);
	pixel (pt, LRG_PATH_TRACER_OUTPUT_DEPTH, 32, 14, px);
	assert_near (px[0], 0.0, 1e-6);
	/* a blade of grass, darker at its foot */
	pixel (pt, LRG_PATH_TRACER_OUTPUT_ALBEDO, 22, 38, px);
	g_assert_cmpfloat (px[1], >, 0.1f);
	g_assert_cmpfloat (px[1], >, 2.0f * px[0]);
}

/* Plants of a texture: the picture stands on its foot and its clear half is
 * clear. */
static void
test_foliage_cards (void)
{
	g_autofree gchar          *dir = g_dir_make_tmp ("lrg-pt-world-XXXXXX", NULL);
	g_autofree gchar          *file = g_build_filename (dir, "fern.png", NULL);
	g_autoptr(LrgWorld3D)      world = lrg_world3d_new ();
	g_autoptr(LrgPathTracer)   pt = new_tracer (32, 32, 4);
	g_autoptr(LrgFoliage)      set = lrg_foliage_new ();
	g_autoptr(LrgFoliageLayer) ferns = lrg_foliage_layer_new ("ferns", LRG_FOLIAGE_KIND_BILLBOARD);
	LrgFoliageComponent       *fc = lrg_foliage_component_new ();
	LrgFoliageInstance         in;
	guint8                     px8[4 * 4 * 4];
	gfloat                     px[4];
	guint                      i;

	/* clear above, green below */
	for (i = 0; i < 16; i++)
	{
		px8[i * 4] = px8[i * 4 + 2] = 0;
		px8[i * 4 + 1] = 255;
		px8[i * 4 + 3] = i < 8 ? 0 : 255;
	}
	{
		g_autoptr(GrlImage) image = grl_image_new_from_pixels (4, 4, GRL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8, px8);

		g_assert_true (grl_image_export (image, file));
	}
	lrg_foliage_set_grid (set, 16, 16, 1.0f);
	lrg_foliage_layer_set_texture (ferns, file);
	lrg_foliage_layer_set_size (ferns, 2.0f, 4.0f);
	lrg_foliage_add_layer (set, ferns);
	memset (&in, 0, sizeof in);
	in.up[1] = 1.0f;
	in.scale = 1.0f;
	in.position[0] = in.position[2] = 8.0f;
	g_assert_true (lrg_foliage_add_instance (set, 0, &in));
	lrg_foliage_component_set_foliage_set (fc, set);
	add (world, fc, 0.0f, 0.0f, 0.0f);
	look (pt, 8.0f, 2.0f, 30.0f, 8.0f, 2.0f, 0.0f, 8.0f);
	g_assert_cmpuint (lrg_path_tracer_add_world (pt, world), ==, 1);
	assert_complete (pt);
	render (pt);
	/* 0.6 units to the side of the stem: below there, above clear */
	pixel (pt, LRG_PATH_TRACER_OUTPUT_DEPTH, 18, 21, px);
	assert_near (px[0], 22.0, 0.3);
	pixel (pt, LRG_PATH_TRACER_OUTPUT_ALBEDO, 18, 21, px);
	g_assert_cmpfloat (px[1], >, px[0] * 5.0f);
	pixel (pt, LRG_PATH_TRACER_OUTPUT_DEPTH, 18, 10, px);
	assert_near (px[0], 0.0, 1e-6);
	g_remove (file);
	g_rmdir (dir);
}

/* ==========================================================================
 * Characters, cloth, detail levels
 * ========================================================================== */

/* A square of 1 x 1 unit whose upper half hangs on bone 1. */
static LrgSkinnedMesh *
new_flag (void)
{
	static const gfloat  pos[12] = { -0.5f, 0.0f, 0.0f, 0.5f, 0.0f, 0.0f, 0.5f, 1.0f, 0.0f, -0.5f, 1.0f, 0.0f };
	static const gfloat  nrm[12] = { 0, 0, 1, 0, 0, 1, 0, 0, 1, 0, 0, 1 };
	static const guint8  bones[16] = { 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0 };
	static const gfloat  weights[16] = { 1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0 };
	static const guint32 idx[6] = { 0, 1, 2, 0, 2, 3 };
	LrgSkinnedMesh      *mesh = lrg_skinned_mesh_new (2);

	g_assert_true (lrg_skinned_mesh_set_geometry (mesh, 4, pos, nrm, NULL, NULL, bones, weights, 6, idx, NULL));
	return mesh;
}

/* A posed character: the upper edge moves with its bone, and the way it
 * takes until the end of the frame blurs. */
static void
test_character (void)
{
	g_autoptr(LrgWorld3D)     world = lrg_world3d_new ();
	g_autoptr(LrgPathTracer)  pt = new_tracer (64, 64, 256);
	g_autoptr(LrgSkinnedMesh) flag = new_flag ();
	LrgSkinnedModelComponent *sc = lrg_skinned_model_component_new ();
	gfloat                    palette[32];
	gfloat                    px[4];

	lrg_math3d_identity (palette);
	lrg_math3d_identity (palette + 16);
	palette[16 + 13] = 1.0f;                     /* bone 1 is a unit up */
	lrg_skinned_model_component_set_skinned_mesh (sc, flag);
	lrg_skinned_model_component_set_palette (sc, palette, 2);
	add (world, sc, 0.0f, 0.0f, 0.0f);
	look (pt, 0.0f, 0.0f, 10.0f, 0.0f, 0.0f, 0.0f, 8.0f);
	g_object_set (lrg_path_tracer_get_settings (pt), "transparent-background", TRUE, NULL);
	g_assert_cmpuint (lrg_path_tracer_add_world (pt, world), ==, 1);
	assert_complete (pt);
	render (pt);
	/* 0 .. 2 units high instead of 0 .. 1: up to pixel 16 */
	pixel (pt, LRG_PATH_TRACER_OUTPUT_RAW, 32, 18, px);
	assert_near (px[3], 1.0, 1e-3);
	pixel (pt, LRG_PATH_TRACER_OUTPUT_RAW, 32, 13, px);
	assert_near (px[3], 0.0, 1e-3);

	/* the top goes on to 4 units: at 3 it is there half of the time */
	palette[16 + 13] = 3.0f;
	lrg_skinned_model_component_set_palette (sc, palette, 2);
	g_assert_cmpuint (lrg_path_tracer_set_world_end (pt, world), ==, 1);
	lrg_path_tracer_set_shutter (pt, 0.0f, 1.0f);
	render (pt);
	pixel (pt, LRG_PATH_TRACER_OUTPUT_RAW, 32, 18, px);
	assert_near (px[3], 1.0, 1e-3);
	if (memcheck ())
		return;
	pixel (pt, LRG_PATH_TRACER_OUTPUT_RAW, 32, 8, px);
	assert_near (px[3], 0.5, 0.07);
	/* a shutter that stays closed freezes it */
	lrg_path_tracer_set_shutter (pt, 0.0f, 0.0f);
	render (pt);
	pixel (pt, LRG_PATH_TRACER_OUTPUT_RAW, 32, 8, px);
	assert_near (px[3], 0.0, 1e-3);
}

static void
test_cloth (void)
{
	g_autoptr(LrgWorld3D)    world = lrg_world3d_new ();
	g_autoptr(LrgPathTracer) pt = new_tracer (32, 32, 4);
	LrgClothComponent       *cc = lrg_cloth_component_new_flag (2.0f, 2.0f);
	const gfloat            *p;
	guint                    n = 0;
	guint                    i;
	guint                    hits = 0;
	gfloat                   far_z = 0.0f;
	gfloat                   px[4];

	lrg_cloth_component_set_color (cc, 0.0f, 0.0f, 1.0f, 1.0f);
	lrg_cloth_component_set_wind (cc, 0.0f, 0.0f, 8.0f);
	add (world, cc, 0.0f, 3.0f, 0.0f);
	look (pt, 0.0f, 3.0f, 10.0f, 0.0f, 3.0f, 0.0f, 8.0f);
	for (i = 0; i < 30; i++)
		lrg_world3d_step (world, 1.0f / 60.0f);
	g_assert_cmpuint (lrg_path_tracer_add_world (pt, world), ==, 1);
	assert_complete (pt);
	p = lrg_cloth_get_positions (lrg_cloth_component_get_cloth (cc), &n);
	for (i = 2; i < n; i += 3)
		far_z = MAX (far_z, fabsf (p[i]));
	g_assert_cmpfloat (far_z, >, 0.01f);
	render (pt);
	/* the picture shows the simulated shape: at every vertex a surface at
	 * its distance, or a fold in front of it */
	for (i = 0; i + 2 < n; i += 3)
	{
		gfloat fx = (p[i] / 8.0f + 0.5f) * 32.0f;
		gfloat fy = (0.5f - (p[i + 1] - 3.0f) / 8.0f) * 32.0f;

		pixel (pt, LRG_PATH_TRACER_OUTPUT_DEPTH, (guint)fx, (guint)fy, px);
		if (!(px[0] > 0.0f))
			continue;       /* the edge */
		g_assert_cmpfloat (px[0], >, 10.0f - far_z - 0.01f);
		/* pixels at the edge of a fold average two distances */
		if (px[0] > 10.0f - p[i + 2] + 0.3f)
			continue;
		pixel (pt, LRG_PATH_TRACER_OUTPUT_ALBEDO, (guint)fx, (guint)fy, px);
		g_assert_cmpfloat (px[2], >, 0.9f);
		hits++;
	}
	g_assert_cmpuint (hits, >, n / 6u);
	lrg_world3d_step (world, 1.0f / 60.0f);
	g_assert_cmpuint (lrg_path_tracer_set_world_end (pt, world), ==, 1);
	render (pt);
}

/* ==========================================================================
 * Sprites
 * ========================================================================== */

static void
write_png (const gchar *path,
           guint8       r,
           guint8       g,
           guint8       b)
{
	guint8              px[4 * 4 * 4];
	guint               i;
	g_autoptr(GrlImage) image = NULL;

	/* the left half is clear */
	for (i = 0; i < 16; i++)
	{
		px[i * 4] = r;
		px[i * 4 + 1] = g;
		px[i * 4 + 2] = b;
		px[i * 4 + 3] = i % 4 < 2 ? 0 : 255;
	}
	image = grl_image_new_from_pixels (4, 4, GRL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8, px);
	g_assert_true (grl_image_export (image, path));
}

static void
test_billboard (void)
{
	g_autofree gchar        *dir = g_dir_make_tmp ("lrg-pt-world-XXXXXX", NULL);
	g_autofree gchar        *file = g_build_filename (dir, "sign.png", NULL);
	g_autoptr(LrgWorld3D)    world = lrg_world3d_new ();
	g_autoptr(LrgPathTracer) pt = new_tracer (32, 32, 4);
	LrgBillboardComponent   *bc;
	gfloat                   px[4];
	guint                    side;

	write_png (file, 255, 0, 0);
	bc = lrg_billboard_component_new_with_texture_path ("sign.png");
	lrg_billboard_component_set_size (bc, 2.0f, 2.0f);
	add (world, bc, 0.0f, 0.0f, 0.0f);
	lrg_path_tracer_set_base_dir (pt, dir);
	/* it faces the camera wherever that is */
	for (side = 0; side < 3; side++)
	{
		gfloat a = (gfloat)side * 2.0f;

		lrg_path_tracer_clear (pt);
		look (pt, 10.0f * sinf (a), 0.0f, 10.0f * cosf (a), 0.0f, 0.0f, 0.0f, 4.0f);
		g_assert_cmpuint (lrg_path_tracer_add_world (pt, world), ==, 1);
		assert_complete (pt);
		render (pt);
		pixel (pt, LRG_PATH_TRACER_OUTPUT_DEPTH, 20, 16, px);
		assert_near (px[0], 10.0, 1e-3);
		pixel (pt, LRG_PATH_TRACER_OUTPUT_ALBEDO, 20, 16, px);
		g_assert_cmpfloat (px[0], >, 0.9f);
		/* the clear half of the picture */
		pixel (pt, LRG_PATH_TRACER_OUTPUT_DEPTH, 11, 16, px);
		assert_near (px[0], 0.0, 1e-6);
	}
	g_remove (file);
	g_rmdir (dir);
}

static LrgParticleAsset *
new_effect (const gchar *blend,
            const gchar *kind)
{
	g_autofree gchar *yaml = g_strdup_printf (
		"name: puff\n"
		"emitters:\n"
		"- name: puff\n"
		"  max-particles: 10\n"
		"  renderer:\n"
		"    kind: %s\n"
		"    blend: %s\n"
		"  modules:\n"
		"  - type: burst\n"
		"    count: 5\n"
		"  - type: lifetime\n"
		"    lifetime: 100\n"
		"  - type: size\n"
		"    size: 2\n"
		"  - type: color\n"
		"    color: '#808080ff'\n", kind, blend);
	g_autoptr(GError) error = NULL;
	LrgParticleAsset *asset = lrg_particle_asset_new_from_data (yaml, -1, "test", &error);

	g_assert_no_error (error);
	return asset;
}

/* Five soft dots on one spot in front of a white wall that shines: adding
 * adds five times, covering covers by the product, and there is no noise. */
static void
test_particles (void)
{
	static const gchar *const blends[2] = { "additive", "alpha" };
	guint                     pass;

	for (pass = 0; pass < 2; pass++)
	{
		g_autoptr(LrgWorld3D)       world = lrg_world3d_new ();
		g_autoptr(LrgPathTracer)    pt = new_tracer (33, 33, 8);
		g_autoptr(LrgParticleAsset) asset = new_effect (blends[pass], "billboard");
		LrgParticleComponent       *pc = lrg_particle_component_new_with_asset (asset);
		LrgParticleEffect          *effect;
		gfloat                      px[4];

		add (world, pc, 0.0f, 0.0f, 0.0f);
		lrg_world3d_step (world, 1.0f / 60.0f);
		effect = lrg_particle_component_get_effect (pc);
		g_assert_nonnull (effect);
		g_assert_cmpuint (lrg_particle_effect_get_active_count (effect), ==, 5);
		look (pt, 0.0f, 0.0f, 10.0f, 0.0f, 0.0f, 0.0f, 4.0f);
		lrg_path_tracer_set_sky_color (pt, 0.25f, 0.25f, 0.25f);
		g_assert_cmpuint (lrg_path_tracer_add_world (pt, world), ==, 1);
		assert_complete (pt);
		render (pt);
		pixel (pt, LRG_PATH_TRACER_OUTPUT_RAW, 16, 16, px);
		g_test_message ("%s: %.4f over a sky of 0.25", blends[pass], (gdouble)px[0]);
		if (pass == 0)
		{
			g_assert_cmpfloat (px[0], >, 0.25f + 5.0f * lin (0.5f) * 0.8f);
			g_assert_cmpfloat (px[0], <, 0.25f + 5.0f * lin (0.5f) + 0.01f);
		}
		else
			assert_near (px[0], lin (0.5f), 0.01);
		/* the corner is clear */
		pixel (pt, LRG_PATH_TRACER_OUTPUT_RAW, 1, 1, px);
		assert_near (px[0], 0.25, 1e-3);
	}
}

/* Solid particles are things: one instance each, lit. */
static void
test_mesh_particles (void)
{
	g_autoptr(LrgWorld3D)       world = lrg_world3d_new ();
	g_autoptr(LrgPathTracer)    pt = new_tracer (16, 16, 4);
	g_autoptr(LrgParticleAsset) asset = new_effect ("alpha", "mesh");
	gfloat                      px[4];

	add (world, lrg_particle_component_new_with_asset (asset), 0.0f, 0.0f, 0.0f);
	lrg_world3d_step (world, 1.0f / 60.0f);
	look (pt, 0.0f, 0.0f, 10.0f, 0.0f, 0.0f, 0.0f, 4.0f);
	g_assert_cmpuint (lrg_path_tracer_add_world (pt, world), ==, 5);
	assert_complete (pt);
	render (pt);
	pixel (pt, LRG_PATH_TRACER_OUTPUT_DEPTH, 8, 8, px);
	assert_near (px[0], 9.0, 0.5);
}

/* Smoke that darkens, and a trail behind a moving spark. */
static void
test_dark_and_trailing (void)
{
	g_autoptr(LrgWorld3D)       world = lrg_world3d_new ();
	g_autoptr(LrgPathTracer)    pt = new_tracer (33, 33, 4);
	g_autoptr(LrgParticleAsset) smoke = new_effect ("multiply", "billboard");
	gfloat                      px[4];

	add (world, lrg_particle_component_new_with_asset (smoke), 0.0f, 0.0f, 0.0f);
	lrg_world3d_step (world, 1.0f / 60.0f);
	look (pt, 0.0f, 0.0f, 10.0f, 0.0f, 0.0f, 0.0f, 4.0f);
	lrg_path_tracer_set_sky_color (pt, 0.25f, 0.25f, 0.25f);
	g_assert_cmpuint (lrg_path_tracer_add_world (pt, world), ==, 1);
	assert_complete (pt);
	render (pt);
	/* five layers, each leaving about lin (0.5) of what is behind */
	pixel (pt, LRG_PATH_TRACER_OUTPUT_RAW, 16, 16, px);
	g_assert_cmpfloat (px[0], <, 0.25f * 0.02f);
	g_assert_cmpfloat (px[0], >=, 0.0f);
	pixel (pt, LRG_PATH_TRACER_OUTPUT_RAW, 1, 1, px);
	assert_near (px[0], 0.25, 1e-3);

	{
		g_autoptr(LrgWorld3D)       other = lrg_world3d_new ();
		g_autoptr(LrgParticleAsset) trail = NULL;
		g_autoptr(GError)           error = NULL;
		guint                       lit = 0;
		guint                       above = 0;
		guint                       i;

		trail = lrg_particle_asset_new_from_data (
			"name: trail\n"
			"emitters:\n"
			"- name: trail\n"
			"  renderer:\n"
			"    kind: ribbon\n"
			"    width: 0.4\n"
			"    blend: additive\n"
			"  modules:\n"
			"  - type: burst\n"
			"    count: 1\n"
			"  - type: shape\n"
			"    shape: point\n"
			"  - type: velocity\n"
			"    direction:\n"
			"    - 1\n"
			"    - 0\n"
			"    - 0\n"
			"    speed: 2\n"
			"  - type: lifetime\n"
			"    lifetime: 10\n"
			"  - type: color\n"
			"    color: '#00ff00'\n", -1, "trail", &error);
		g_assert_no_error (error);
		add (other, lrg_particle_component_new_with_asset (trail), 0.0f, 0.0f, 0.0f);
		for (i = 0; i < 45; i++)
			lrg_world3d_step (other, 1.0f / 60.0f);
		lrg_path_tracer_clear (pt);
		lrg_path_tracer_set_sky_color (pt, 0.0f, 0.0f, 0.0f);
		g_assert_cmpuint (lrg_path_tracer_add_world (pt, other), ==, 1);
		assert_complete (pt);
		render (pt);
		save_pair (pt, NULL, "trail");
		for (i = 17; i < 33; i++)
		{
			pixel (pt, LRG_PATH_TRACER_OUTPUT_RAW, i, 16, px);
			g_assert_cmpfloat (px[0], <, 0.01f);
			lit += px[1] > 0.1f ? 1u : 0u;
			pixel (pt, LRG_PATH_TRACER_OUTPUT_RAW, i, 8, px);
			above += px[1] > 0.01f ? 1u : 0u;
		}
		g_assert_cmpuint (lit, >, 5);
		g_assert_cmpuint (above, ==, 0);
	}
}

/* ==========================================================================
 * Things that break, voxels, tile maps, components of the game
 * ========================================================================== */

static void
test_pieces (void)
{
	g_autoptr(LrgWorld3D)     world = lrg_world3d_new ();
	g_autoptr(LrgPathTracer)  pt = new_tracer (32, 32, 4);
	LrgMeshRendererComponent *cube = lrg_mesh_renderer_component_new_primitive (LRG_PRIMITIVE_CUBE);
	LrgDestructibleComponent *dc = lrg_destructible_component_new ();
	LrgEntity3D              *wall;
	const gfloat              here[3] = { 0.0f, 0.0f, 0.1f };
	guint                     i;

	lrg_world3d_ensure_physics (world);
	lrg_mesh_renderer_component_set_size (cube, 2.0f, 2.0f, 0.2f);
	lrg_mesh_renderer_component_set_color (cube, 1.0f, 0.0f, 0.0f, 1.0f);
	g_object_set (dc, "chunk-count", 6, "auto-break", FALSE, NULL);
	wall = add (world, cube, 0.0f, 0.0f, 0.0f);
	lrg_entity3d_add_component (wall, LRG_COMPONENT (dc));
	g_object_unref (dc);
	look (pt, 0.0f, 0.0f, 10.0f, 0.0f, 0.0f, 0.0f, 4.0f);
	g_assert_cmpuint (lrg_path_tracer_add_world (pt, world), ==, 1);
	g_assert_true (lrg_destructible_component_fracture (dc, here, NULL, NULL));
	lrg_path_tracer_clear (pt);
	/* now the six pieces, and no longer the wall */
	g_assert_cmpuint (lrg_path_tracer_add_world (pt, world), ==, 6);
	assert_complete (pt);
	for (i = 0; i < 6; i++)
		lrg_world3d_step (world, 1.0f / 60.0f);
	g_assert_cmpuint (lrg_path_tracer_set_world_end (pt, world), >, 0);
	render (pt);
	{
		gfloat px[4];

		pixel (pt, LRG_PATH_TRACER_OUTPUT_ALBEDO, 16, 16, px);
		g_assert_cmpfloat (px[0], >, 0.5f);
		g_assert_cmpfloat (px[1], <, 0.2f);
	}
}

/* One file shown twice, once in a material of the component: the other keeps
 * the red of the file, whichever comes first. */
static void
test_gltf_covered (void)
{
	g_autofree gchar *dir = g_dir_make_tmp ("lrg-pt-world-XXXXXX", NULL);
	g_autofree gchar *file = g_build_filename (dir, "red.glb", NULL);
	const gfloat      corners[9] = { 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f };
	guint             first;

	test_glb_write (file,
	                "{\"asset\":{\"version\":\"2.0\"},\"nodes\":[{\"mesh\":0}],"
	                "\"materials\":[{\"doubleSided\":true,"
	                "\"pbrMetallicRoughness\":{\"baseColorFactor\":[1,0,0,1],\"metallicFactor\":0}}],"
	                "\"meshes\":[{\"primitives\":[{\"attributes\":{\"POSITION\":0},\"material\":0}]}],"
	                "\"buffers\":[{\"byteLength\":36}],\"bufferViews\":[{\"buffer\":0,\"byteLength\":36}],"
	                "\"accessors\":[{\"bufferView\":0,\"componentType\":5126,\"count\":3,\"type\":\"VEC3\","
	                "\"min\":[0,0,0],\"max\":[1,1,0]}]}",
	                (const guint8 *)corners, sizeof corners);
	for (first = 0; first < 2; first++)
	{
		g_autoptr(LrgWorld3D)    world = lrg_world3d_new ();
		g_autoptr(LrgPathTracer) pt = new_tracer (32, 32, 1);
		g_autoptr(LrgMaterial)   blue = lrg_material_new ();
		gfloat                   px[4];
		guint                    i;

		lrg_material_set_base_color (blue, 0.0f, 0.0f, 1.0f, 1.0f);
		for (i = 0; i < 2; i++)
		{
			LrgMeshRendererComponent *mr = lrg_mesh_renderer_component_new ();

			lrg_mesh_renderer_component_set_mesh_asset (mr, file);
			if (i != first)
				lrg_mesh_renderer_component_set_material (mr, G_OBJECT (blue));
			add (world, mr, i == first ? 0.0f : 1.0f, 0.0f, 0.0f);
		}
		look (pt, 0.75f, 0.25f, 5.0f, 0.75f, 0.25f, 0.0f, 2.0f);
		g_assert_cmpuint (lrg_path_tracer_add_world (pt, world), ==, 2);
		render (pt);
		pixel (pt, LRG_PATH_TRACER_OUTPUT_ALBEDO, 8, 16, px);
		assert_near (px[0], 1.0, 0.05);
		assert_near (px[2], 0.0, 0.05);
		pixel (pt, LRG_PATH_TRACER_OUTPUT_ALBEDO, 24, 16, px);
		assert_near (px[0], 0.0, 0.05);
		assert_near (px[2], 1.0, 0.05);
	}
	g_unlink (file);
	g_rmdir (dir);
}

/* Eight parts of one file with one picture: the file is read once and the
 * picture is in memory once. */
static void
test_gltf_parts (void)
{
	enum { N = 8, SIZE = 1024 };
	g_autofree gchar        *dir = g_dir_make_tmp ("lrg-pt-world-XXXXXX", NULL);
	g_autofree gchar        *file = g_build_filename (dir, "parts.glb", NULL);
	g_autofree gchar        *png = g_build_filename (dir, "picture.png", NULL);
	g_autofree gchar        *data = NULL;
	g_autofree guint8       *pixels = g_malloc (SIZE * SIZE * 4);
	g_autoptr(GrlImage)      image = NULL;
	g_autoptr(GByteArray)    bin = g_byte_array_new ();
	g_autoptr(GString)       json = g_string_new (NULL);
	g_autoptr(LrgWorld3D)    world = lrg_world3d_new ();
	g_autoptr(LrgPathTracer) pt = new_tracer (64, 64, 1);
	const gfloat             corners[15] = { 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f,
	                                         0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 1.0f };
	gfloat                   px[4];
	gsize                    length = 0;
	guint                    i;

	for (i = 0; i < SIZE * SIZE * 4u; i++)
		pixels[i] = i % 4u == 1 || i % 4u == 3 ? 255 : 0;
	image = grl_image_new_from_pixels (SIZE, SIZE, GRL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8, pixels);
	g_assert_true (grl_image_export (image, png));
	g_assert_true (g_file_get_contents (png, &data, &length, NULL));
	g_byte_array_append (bin, (const guint8 *)corners, sizeof corners);
	g_byte_array_append (bin, (const guint8 *)data, (guint)length);
	g_string_append (json, "{\"asset\":{\"version\":\"2.0\"},\"materials\":[{\"doubleSided\":true,"
	                 "\"pbrMetallicRoughness\":{\"metallicFactor\":0,\"baseColorTexture\":{\"index\":0}}}],"
	                 "\"textures\":[{\"source\":0}],"
	                 "\"images\":[{\"bufferView\":2,\"mimeType\":\"image/png\"}],\"nodes\":[");
	for (i = 0; i < N; i++)
		g_string_append_printf (json, "%s{\"mesh\":%u}", i > 0 ? "," : "", i);
	g_string_append (json, "],\"meshes\":[");
	for (i = 0; i < N; i++)
		g_string_append_printf (json, "%s{\"primitives\":[{\"attributes\":{\"POSITION\":0,\"TEXCOORD_0\":1},"
		                        "\"material\":0}]}", i > 0 ? "," : "");
	g_string_append_printf (json, "],\"buffers\":[{\"byteLength\":%u}],\"bufferViews\":["
	                        "{\"buffer\":0,\"byteLength\":36},{\"buffer\":0,\"byteOffset\":36,\"byteLength\":24},"
	                        "{\"buffer\":0,\"byteOffset\":60,\"byteLength\":%u}],\"accessors\":["
	                        "{\"bufferView\":0,\"componentType\":5126,\"count\":3,\"type\":\"VEC3\","
	                        "\"min\":[0,0,0],\"max\":[1,1,0]},"
	                        "{\"bufferView\":1,\"componentType\":5126,\"count\":3,\"type\":\"VEC2\"}]}",
	                        bin->len, (guint)length);
	test_glb_write (file, json->str, bin->data, bin->len);

	for (i = 0; i < N; i++)
	{
		LrgMeshRendererComponent *mr = lrg_mesh_renderer_component_new ();

		lrg_mesh_renderer_component_set_mesh_asset (mr, file);
		g_object_set (mr, "mesh-index", (gint)i, NULL);
		add (world, mr, (gfloat)i, 0.0f, 0.0f);
	}
	look (pt, 4.0f, 0.36f, 10.0f, 4.0f, 0.36f, 0.0f, 8.0f);
#ifdef __GLIBC__
	{
		gsize before = mallinfo2 ().uordblks + mallinfo2 ().hblkhd;

		g_assert_cmpuint (lrg_path_tracer_add_world (pt, world), ==, N);
		/* the pixels are 4 MB; the sanitizers' allocator tells nothing */
		g_assert_cmpuint (mallinfo2 ().uordblks + mallinfo2 ().hblkhd, <, before + 2u * SIZE * SIZE * 4u);
	}
#else
	g_assert_cmpuint (lrg_path_tracer_add_world (pt, world), ==, N);
#endif
	render (pt);
	for (i = 0; i < N; i++)
	{
		pixel (pt, LRG_PATH_TRACER_OUTPUT_ALBEDO, i * 8u + 2u, 32, px);
		assert_near (px[0], 0.0, 0.05);
		assert_near (px[1], 1.0, 0.05);
	}
	g_unlink (file);
	g_unlink (png);
	g_rmdir (dir);
}

/* A new thing where a destroyed one was in memory has no motion of its own
 * to show: it was not there when the frame began. */
static void
test_replaced (void)
{
	guint n;

	for (n = 0; n < 50; n++)
	{
		g_autoptr(LrgWorld3D)    world = lrg_world3d_new ();
		g_autoptr(LrgPathTracer) pt = new_tracer (8, 8, 1);
		LrgEntity3D             *stays;
		LrgEntity3D             *gone;

		gone = add (world, lrg_mesh_renderer_component_new_primitive (LRG_PRIMITIVE_CUBE), 0.0f, 0.0f, 0.0f);
		stays = add (world, lrg_mesh_renderer_component_new_primitive (LRG_PRIMITIVE_CUBE), 5.0f, 0.0f, 0.0f);
		look (pt, 0.0f, 0.0f, 10.0f, 0.0f, 0.0f, 0.0f, 4.0f);
		g_assert_cmpuint (lrg_path_tracer_add_world (pt, world), ==, 2);
		lrg_world3d_remove_entity (world, gone);
		add (world, lrg_mesh_renderer_component_new_primitive (LRG_PRIMITIVE_CUBE), 100.0f, 0.0f, 0.0f);
		g_assert_cmpuint (lrg_path_tracer_set_world_end (pt, world), ==, 0);
		lrg_entity3d_set_position_xyz (stays, 6.0f, 0.0f, 0.0f);
		g_assert_cmpuint (lrg_path_tracer_set_world_end (pt, world), ==, 1);
	}
}

/* A car body with a dent, in the shape it has now. */
static void
test_bent (void)
{
	g_autoptr(LrgWorld3D)     world = lrg_world3d_new ();
	g_autoptr(LrgPathTracer)  pt = new_tracer (32, 32, 4);
	LrgMeshRendererComponent *cube = lrg_mesh_renderer_component_new_primitive (LRG_PRIMITIVE_CUBE);
	LrgDeformableComponent   *dc = lrg_deformable_component_new ();
	LrgEntity3D              *car;
	const gdouble             p[3] = { 0.0, 0.0, 1.0 };
	const gdouble             dir[3] = { 0.0, 0.0, -1.0 };
	gfloat                    flat[4];
	gfloat                    dented[4];
	guint                     i;

	lrg_world3d_ensure_physics (world);
	lrg_mesh_renderer_component_set_size (cube, 4.0f, 2.0f, 2.0f);
	g_object_set (dc, "subdivisions", 6u, NULL);
	car = add (world, cube, 0.0f, 0.0f, 0.0f);
	lrg_entity3d_add_component (car, LRG_COMPONENT (dc));
	g_object_unref (dc);
	for (i = 0; i < 3; i++)
		lrg_world3d_step (world, 1.0f / 60.0f);
	g_assert_nonnull (lrg_deformable_component_get_deformable (dc));
	look (pt, 0.0f, 0.0f, 10.0f, 0.0f, 0.0f, 0.0f, 4.0f);
	g_assert_cmpuint (lrg_path_tracer_add_world (pt, world), ==, 1);
	assert_complete (pt);
	render (pt);
	pixel (pt, LRG_PATH_TRACER_OUTPUT_DEPTH, 16, 16, flat);
	assert_near (flat[0], 9.0, 0.02);
	g_assert_cmpuint (lrg_deformable_mesh_dent (lrg_deformable_component_get_deformable (dc), p, dir, 0.8, 0.3), >, 0);
	/* the blow falls during the frame */
	g_assert_cmpuint (lrg_path_tracer_set_world_end (pt, world), ==, 1);
	lrg_path_tracer_clear (pt);
	lrg_path_tracer_add_world (pt, world);
	render (pt);
	pixel (pt, LRG_PATH_TRACER_OUTPUT_DEPTH, 16, 16, dented);
	g_assert_cmpfloat (dented[0], >, flat[0] + 0.1f);
}

static void
test_voxels (void)
{
	g_autoptr(LrgWorld3D)     world = lrg_world3d_new ();
	g_autoptr(LrgPathTracer)  pt = new_tracer (32, 32, 4);
	g_autoptr(LrgVoxelWorld)  voxels = lrg_voxel_world_new ();
	LrgVoxelBlockRegistry    *registry = lrg_voxel_world_get_registry (voxels);
	LrgVoxelWorldComponent   *vc;
	guint                     block;
	gfloat                    px[4];
	gint                      x;
	gint                      z;

	block = lrg_voxel_block_registry_add (registry, "brick", NULL);
	for (z = 0; z < 4; z++)
		for (x = 0; x < 4; x++)
			lrg_voxel_world_set_voxel (voxels, x, 2, z, (guint16)block);
	vc = lrg_voxel_world_component_new_with_world (voxels, NULL);
	add (world, vc, 0.0f, 0.0f, 0.0f);
	look (pt, 2.0f, 20.0f, 2.0f, 2.0f, 0.0f, 2.0f, 8.0f);
	g_assert_cmpuint (lrg_path_tracer_add_world (pt, world), >=, 1);
	render (pt);
	pixel (pt, LRG_PATH_TRACER_OUTPUT_DEPTH, 16, 16, px);
	assert_near (px[0], 20.0 - 3.0 * (gdouble)lrg_voxel_world_get_voxel_size (voxels), 1e-3);
	pixel (pt, LRG_PATH_TRACER_OUTPUT_DEPTH, 2, 2, px);
	assert_near (px[0], 0.0, 1e-6);
}

/* A wall of a LrgDestructibleMesh that lost some chunks: the hole is a hole
 * and what still stands is there. */
static void
test_rubble (void)
{
	g_autoptr(LrgWorld3D)         world = lrg_world3d_new ();
	g_autoptr(LrgPathTracer)      pt = new_tracer (64, 64, 4);
	g_autoptr(LrgDamageEvent)     ev = NULL;
	LrgDestructibleMeshComponent *dc = lrg_destructible_mesh_component_new ();
	LrgMeshRendererComponent     *cube = lrg_mesh_renderer_component_new_primitive (LRG_PRIMITIVE_CUBE);
	LrgDestructibleMesh          *mesh;
	LrgEntity3D                  *e;
	const gdouble                 at[3] = { 0.0, 2.0, 0.2 };
	gfloat                        px[4];
	guint                         whole;
	guint                         i;

	lrg_world3d_ensure_physics (world);
	lrg_mesh_renderer_component_set_size (cube, 4.0f, 4.0f, 0.4f);
	lrg_mesh_renderer_component_set_color (cube, 1.0f, 0.0f, 0.0f, 1.0f);
	g_object_set (dc, "material", "brick", "chunk-count", 24u, NULL);
	e = add (world, cube, 0.0f, 2.0f, 0.0f);
	lrg_entity3d_add_component (e, LRG_COMPONENT (dc));
	g_object_unref (dc);
	for (i = 0; i < 4; i++)
		lrg_world3d_step (world, 1.0f / 60.0f);
	mesh = lrg_destructible_mesh_component_get_destructible (dc);
	g_assert_nonnull (mesh);
	look (pt, 0.0f, 2.0f, 10.0f, 0.0f, 2.0f, 0.0f, 5.0f);
	lrg_path_tracer_set_sky_color (pt, 0.6f, 0.7f, 0.9f);
	whole = lrg_path_tracer_add_world (pt, world);
	g_assert_cmpuint (whole, ==, lrg_destructible_mesh_get_chunk_count (mesh));
	assert_complete (pt);
	render (pt);
	/* no gaps between the chunks, in the colour of the cube */
	for (i = 10; i < 54; i++)
	{
		pixel (pt, LRG_PATH_TRACER_OUTPUT_DEPTH, i, 32, px);
		assert_near (px[0], 9.8, 0.05);
	}
	pixel (pt, LRG_PATH_TRACER_OUTPUT_ALBEDO, 20, 20, px);
	g_assert_cmpfloat (px[0], >, 0.8f);
	g_assert_cmpfloat (px[1], <, 0.1f);

	ev = lrg_damage_event_new_explosion (at, 0.8, 5.0e6);
	lrg_destruction_world_apply_damage (lrg_world3d_get_destruction (world), ev, NULL);
	lrg_world3d_step (world, 1.0f / 60.0f);
	g_assert_cmpuint (lrg_destructible_mesh_count_chunks (mesh, LRG_DESTRUCTION_CHUNK_GONE), >, 0);
	lrg_path_tracer_clear (pt);
	lrg_path_tracer_add_world (pt, world);
	assert_complete (pt);
	render (pt);
	save_pair (pt, NULL, "rubble");
	pixel (pt, LRG_PATH_TRACER_OUTPUT_DEPTH, 32, 32, px);
	g_assert_true (!(px[0] > 0.0f) || fabsf (px[0] - 9.8f) > 0.05f);
	pixel (pt, LRG_PATH_TRACER_OUTPUT_DEPTH, 10, 10, px);
	assert_near (px[0], 9.8, 0.1);
}

/* A model of 3 x 3 x 3 voxels in one colour. */
static void
test_voxel_model (void)
{
	g_autoptr(LrgWorld3D)      world = lrg_world3d_new ();
	g_autoptr(LrgPathTracer)   pt = new_tracer (32, 32, 4);
	g_autoptr(LrgVoxelModel)   model = lrg_voxel_model_new ();
	g_autoptr(LrgVoxelVolume)  vol = lrg_voxel_volume_new (3, 3, 3);
	g_autoptr(LrgVoxelPalette) pal = lrg_voxel_palette_new ();
	LrgVoxelModelComponent    *vc = lrg_voxel_model_component_new ();
	gfloat                     px[4];
	gint                       i;

	lrg_voxel_palette_set_color (pal, 1, 0, 0, 255, 255);
	for (i = 0; i < 27; i++)
		lrg_voxel_volume_set (vol, i % 3, i / 3 % 3, i / 9, 1);
	lrg_voxel_model_set_palette (model, pal);
	lrg_voxel_model_set_voxel_size (model, 1.0f);
	lrg_voxel_model_add_part (model, "crate", vol, 0, 0, 0);
	lrg_voxel_model_component_set_model (vc, model);
	add (world, vc, 0.0f, 0.0f, 0.0f);
	look (pt, 0.0f, 1.5f, 20.0f, 0.0f, 1.5f, 0.0f, 12.0f);
	g_assert_cmpuint (lrg_path_tracer_add_world (pt, world), ==, 1);
	assert_complete (pt);
	render (pt);
	{
		LrgBoundingBox3D box;
		gfloat           cx;
		gfloat           cy;

		g_assert_true (lrg_component_get_bounds (LRG_COMPONENT (vc), &box));
		cx = 0.5f * (box.min.x + box.max.x);
		cy = 0.5f * (box.min.y + box.max.y);
		pixel (pt, LRG_PATH_TRACER_OUTPUT_DEPTH, (guint)((cx / 12.0f + 0.5f) * 32.0f),
		       (guint)((0.5f - (cy - 1.5f) / 12.0f) * 32.0f), px);
		assert_near (px[0], 20.0f - box.max.z, 0.05);
		pixel (pt, LRG_PATH_TRACER_OUTPUT_ALBEDO, (guint)((cx / 12.0f + 0.5f) * 32.0f),
		       (guint)((0.5f - (cy - 1.5f) / 12.0f) * 32.0f), px);
		g_assert_cmpfloat (px[2], >, 0.5f);
		g_assert_cmpfloat (px[0], <, 0.05f);
	}
	pixel (pt, LRG_PATH_TRACER_OUTPUT_DEPTH, 1, 1, px);
	assert_near (px[0], 0.0, 1e-6);
}

static void
test_tilemap (void)
{
	g_autoptr(LrgWorld3D)     world = lrg_world3d_new ();
	g_autoptr(LrgPathTracer)  pt = new_tracer (32, 32, 4);
	g_autoptr(LrgNodeTilemap) grid = lrg_node_tilemap_new (4, 4);
	gfloat                    px[4];

	lrg_node_tilemap_set_tile (grid, 0, 1, 1, 3);
	add (world, lrg_tilemap_component_new_from_node_tilemap (grid, 1.0f), 0.0f, 0.0f, 0.0f);
	look (pt, 2.0f, -2.0f, 10.0f, 2.0f, -2.0f, 0.0f, 4.0f);
	g_assert_cmpuint (lrg_path_tracer_add_world (pt, world), ==, 1);
	/* its picture was never loaded, and that is said */
	g_assert_true (is_left_out (pt, "picture of the tiles"));
	render (pt);
	pixel (pt, LRG_PATH_TRACER_OUTPUT_DEPTH, 12, 12, px);
	assert_near (px[0], 10.0, 0.05);
	pixel (pt, LRG_PATH_TRACER_OUTPUT_DEPTH, 20, 12, px);
	assert_near (px[0], 0.0, 1e-6);
}

/* A component only the game knows: a shape the tracer understands and one
 * it cannot. */
#define TEST_TYPE_SIGN (test_sign_get_type ())
G_DECLARE_FINAL_TYPE (TestSign, test_sign, TEST, SIGN, LrgComponent)

struct _TestSign
{
	LrgComponent parent_instance;
	gboolean     secret;
};

G_DEFINE_FINAL_TYPE (TestSign, test_sign, LRG_TYPE_COMPONENT)

static void
sign_draw (const LrgRenderItem *item,
           LrgRenderCategory    category,
           gpointer             pass_data)
{
}

static void
test_sign_collect_render (LrgComponent  *component,
                          LrgRenderList *list)
{
	LrgRenderItem item;

	lrg_render_item_init_for_entity (&item, lrg_component_get_entity (component), component);
	if (TEST_SIGN (component)->secret)
	{
		item.kind = LRG_RENDER_ITEM_CUSTOM;
		item.draw_func = sign_draw;
	}
	else
	{
		item.kind = LRG_RENDER_ITEM_PRIMITIVE;
		item.primitive = LRG_PRIMITIVE_CUBE;
		item.params[0] = item.params[1] = item.params[2] = 2.0f;
		item.color[0] = item.color[2] = 0.0f;
	}
	lrg_render_list_add (list, &item);
}

static void
test_sign_class_init (TestSignClass *klass)
{
	LRG_COMPONENT_CLASS (klass)->collect_render = test_sign_collect_render;
}

static void
test_sign_init (TestSign *self)
{
}

static void
test_own_component (void)
{
	g_autoptr(LrgWorld3D)    world = lrg_world3d_new ();
	g_autoptr(LrgPathTracer) pt = new_tracer (16, 16, 4);
	TestSign                *sign = g_object_new (TEST_TYPE_SIGN, NULL);
	gfloat                   px[4];

	add (world, sign, 0.0f, 0.0f, 0.0f);
	look (pt, 0.0f, 0.0f, 10.0f, 0.0f, 0.0f, 0.0f, 4.0f);
	g_assert_cmpuint (lrg_path_tracer_add_world (pt, world), ==, 1);
	assert_complete (pt);
	render (pt);
	pixel (pt, LRG_PATH_TRACER_OUTPUT_DEPTH, 8, 8, px);
	assert_near (px[0], 9.0, 1e-3);
	pixel (pt, LRG_PATH_TRACER_OUTPUT_ALBEDO, 8, 8, px);
	g_assert_cmpfloat (px[1], >, 0.9f);
	g_assert_cmpfloat (px[0], <, 0.1f);
	sign->secret = TRUE;
	lrg_path_tracer_clear (pt);
	g_assert_cmpuint (lrg_path_tracer_add_world (pt, world), ==, 0);
	g_assert_true (is_left_out (pt, "TestSign"));
	lrg_path_tracer_clear (pt);
	assert_complete (pt);
}

/* Hidden entities stay hidden. */
static void
test_hidden (void)
{
	g_autoptr(LrgWorld3D)    world = lrg_world3d_new ();
	g_autoptr(LrgPathTracer) pt = new_tracer (8, 8, 1);
	LrgEntity3D             *e = add (world, lrg_mesh_renderer_component_new_primitive (LRG_PRIMITIVE_CUBE), 0, 0, 0);

	g_assert_cmpuint (lrg_path_tracer_add_world (pt, world), ==, 1);
	lrg_entity3d_set_visible (e, FALSE);
	lrg_path_tracer_clear (pt);
	g_assert_cmpuint (lrg_path_tracer_add_world (pt, world), ==, 0);
}

/* ==========================================================================
 * Decals
 * ========================================================================== */

static LrgEntity3D *
add_ground (LrgWorld3D *world,
            gfloat      grey)
{
	LrgMeshRendererComponent *mr = lrg_mesh_renderer_component_new_primitive (LRG_PRIMITIVE_PLANE);

	lrg_mesh_renderer_component_set_size (mr, 40.0f, 0.0f, 40.0f);
	lrg_mesh_renderer_component_set_color (mr, grey, grey, grey, 1.0f);
	return add (world, mr, 0.0f, 0.0f, 0.0f);
}

static void
test_decals (void)
{
	g_autofree gchar        *dir = g_dir_make_tmp ("lrg-pt-world-XXXXXX", NULL);
	g_autofree gchar        *file = g_build_filename (dir, "paint.png", NULL);
	g_autoptr(LrgWorld3D)    world = lrg_world3d_new ();
	g_autoptr(LrgPathTracer) pt = new_tracer (64, 64, 4);
	LrgDecalComponent       *paint = lrg_decal_component_new ();
	LrgDecalComponent       *over = lrg_decal_component_new ();
	LrgMeshRendererComponent *tall = lrg_mesh_renderer_component_new_primitive (LRG_PRIMITIVE_CUBE);
	gfloat                   px[4];

	write_png (file, 0, 0, 255);
	add_ground (world, 1.0f);
	/* a wall in the box: its sides are too steep for the paint */
	lrg_mesh_renderer_component_set_size (tall, 0.5f, 0.6f, 0.5f);
	add (world, tall, 1.5f, 0.0f, 1.5f);
	lrg_decal_component_set_size (paint, 4.0f, 1.0f, 4.0f);
	lrg_decal_component_set_albedo_path (paint, "paint.png");
	add (world, paint, 0.0f, 0.0f, 0.0f);
	lrg_decal_component_set_size (over, 1.0f, 1.0f, 1.0f);
	lrg_decal_set_color (lrg_decal_component_get_decal (over), 0.0f, 1.0f, 0.0f, 1.0f);
	lrg_decal_set_sort_order (lrg_decal_component_get_decal (over), 5);
	add (world, over, 1.0f, 0.0f, 0.0f);
	lrg_path_tracer_set_base_dir (pt, dir);
	look (pt, 0.0f, 10.0f, 0.0f, 0.0f, 0.0f, 0.0f, 8.0f);
	lrg_path_tracer_add_world (pt, world);
	assert_complete (pt);
	g_assert_cmpuint (lrg_path_tracer_get_n_decals (pt), ==, 2);
	render (pt);
	/* the painted half: x 0 .. 2 is pixel 32 .. 48 */
	pixel (pt, LRG_PATH_TRACER_OUTPUT_ALBEDO, 44, 24, px);
	g_assert_cmpfloat (px[2], >, 0.9f);
	g_assert_cmpfloat (px[0], <, 0.1f);
	/* its clear half and the ground outside */
	pixel (pt, LRG_PATH_TRACER_OUTPUT_ALBEDO, 22, 24, px);
	g_assert_cmpfloat (px[0], >, 0.9f);
	pixel (pt, LRG_PATH_TRACER_OUTPUT_ALBEDO, 60, 24, px);
	g_assert_cmpfloat (px[0], >, 0.9f);
	/* the later one lies on top */
	pixel (pt, LRG_PATH_TRACER_OUTPUT_ALBEDO, 40, 32, px);
	g_assert_cmpfloat (px[1], >, 0.9f);
	g_assert_cmpfloat (px[2], <, 0.1f);
	g_remove (file);
	g_rmdir (dir);
}

/* One colour over all of a picture. */
static void
write_plain_png (const gchar *path,
                 guint8       r,
                 guint8       g,
                 guint8       b)
{
	guint8              px[4 * 4 * 4];
	guint               i;
	g_autoptr(GrlImage) image = NULL;

	for (i = 0; i < 16; i++)
	{
		px[i * 4] = r;
		px[i * 4 + 1] = g;
		px[i * 4 + 2] = b;
		px[i * 4 + 3] = 255;
	}
	image = grl_image_new_from_pixels (4, 4, GRL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8, px);
	g_assert_true (grl_image_export (image, path));
}

/* A decal that only bends the light and one that turns the ground into a
 * mirror, from their maps. */
static void
test_decal_maps (void)
{
	g_autofree gchar        *dir = g_dir_make_tmp ("lrg-pt-world-XXXXXX", NULL);
	g_autofree gchar        *bent = g_build_filename (dir, "normal.png", NULL);
	g_autofree gchar        *orm = g_build_filename (dir, "orm.png", NULL);
	g_autoptr(LrgWorld3D)    world = lrg_world3d_new ();
	g_autoptr(LrgPathTracer) pt = new_tracer (32, 32, 16);
	LrgDecalComponent       *lean = lrg_decal_component_new ();
	LrgDecalComponent       *metal = lrg_decal_component_new ();
	gfloat                   px[4];

	/* leaning 45 degrees to +x; roughness 0, metal 1 */
	write_plain_png (bent, 218, 128, 218);
	write_plain_png (orm, 255, 0, 255);
	add_ground (world, 1.0f);
	lrg_decal_component_set_size (lean, 2.0f, 1.0f, 2.0f);
	lrg_decal_component_set_normal_path (lean, "normal.png");
	lrg_decal_set_channels (lrg_decal_component_get_decal (lean), LRG_DECAL_CHANNEL_NORMAL);
	add (world, lean, -2.0f, 0.0f, 0.0f);
	lrg_decal_component_set_size (metal, 2.0f, 1.0f, 2.0f);
	lrg_decal_component_set_orm_path (metal, "orm.png");
	lrg_decal_set_channels (lrg_decal_component_get_decal (metal), LRG_DECAL_CHANNEL_ROUGHNESS
	                                                               | LRG_DECAL_CHANNEL_METALLIC);
	add (world, metal, 2.0f, 0.0f, 0.0f);
	/* light from above alone, which a mirror seen from above shows */
	lrg_path_tracer_set_base_dir (pt, dir);
	lrg_path_tracer_set_sky_color (pt, 0.5f, 0.5f, 0.5f);
	look (pt, 0.0f, 10.0f, 0.0f, 0.0f, 0.0f, 0.0f, 8.0f);
	lrg_path_tracer_add_world (pt, world);
	assert_complete (pt);
	render (pt);
	pixel (pt, LRG_PATH_TRACER_OUTPUT_NORMAL, 8, 16, px);
	assert_near (px[0], sqrt (0.5), 0.02);
	assert_near (px[1], sqrt (0.5), 0.02);
	assert_near (px[2], 0.0, 0.02);
	pixel (pt, LRG_PATH_TRACER_OUTPUT_NORMAL, 16, 16, px);
	assert_near (px[1], 1.0, 0.01);
	/* a mirror shows the sky itself, without noise */
	pixel (pt, LRG_PATH_TRACER_OUTPUT_RAW, 24, 16, px);
	assert_near (px[0], 0.5, 0.01);
	g_remove (bent);
	g_remove (orm);
	g_rmdir (dir);
}

/* ==========================================================================
 * Air
 * ========================================================================== */

/* A white wall 10 units away in exponential fog, and the sky beside it. */
static void
test_fog (void)
{
	g_autoptr(LrgPathTracer)  pt = new_tracer (32, 32, 4);
	g_autoptr(LrgEnvironment) env = lrg_environment_new ();
	g_autoptr(LrgLightSet)    lights = lrg_light_set_new ();
	g_autoptr(LrgWorld3D)     world = lrg_world3d_new ();
	LrgMeshRendererComponent *mr = lrg_mesh_renderer_component_new_primitive (LRG_PRIMITIVE_CUBE);
	const gfloat              sky[3] = { 0.0f, 0.0f, 0.0f };
	const gfloat              fog[4] = { 0.5f, 0.5f, 1.0f, 0.9f };
	GrlVector3                at = { 0.0f, 0.0f, 0.0f };
	gfloat                    px[4];
	gfloat                    share;

	g_object_set (mr, "unlit", TRUE, NULL);
	lrg_mesh_renderer_component_set_size (mr, 2.0f, 2.0f, 2.0f);
	add (world, mr, 0.0f, 0.0f, -1.0f);
	lrg_environment_set_sky_source (env, LRG_ENVIRONMENT_SKY_COLOR);
	lrg_environment_set_sky_color (env, sky);
	lrg_environment_set_fog (env, TRUE, LRG_FOG_TYPE_HEIGHT, fog, 0.1f, 0.0f, 0.0f);
	lrg_environment_set_fog_height (env, -5.0f, 0.1f);
	lrg_world3d_set_environment (world, env);
	look (pt, 0.0f, 0.0f, 10.0f, 0.0f, 0.0f, 0.0f, 0.0f);
	lrg_path_tracer_add_world (pt, world);
	render (pt);
	/* what the lit shader says */
	lrg_environment_apply_to_light_set (env, lights);
	lrg_light_set_select (lights, 0.0, 0.0, 10.0);
	share = lrg_light_set_sample_fog (lights, &at);
	g_assert_cmpfloat (share, >, 0.2f);
	pixel (pt, LRG_PATH_TRACER_OUTPUT_RAW, 16, 16, px);
	/* mixed like there, with the colours of the screen */
	assert_near (px[0], lin (1.0f - share + share * 0.5f), 0.01);
	assert_near (px[2], 1.0, 0.01);
	/* not over the sky */
	pixel (pt, LRG_PATH_TRACER_OUTPUT_RAW, 1, 1, px);
	assert_near (px[2], 0.0, 1e-4);
	/* set_environment() alone leaves the air clear, as it always did */
	lrg_path_tracer_set_atmosphere (pt, NULL);
	render (pt);
	pixel (pt, LRG_PATH_TRACER_OUTPUT_RAW, 16, 16, px);
	assert_near (px[0], 1.0, 1e-3);
}

/* Light shafts against the formula of LrgVolumetricFog, and a roof that
 * cuts them. */
static void
test_volumetric (void)
{
	g_autoptr(LrgPathTracer)    pt = new_tracer (16, 16, 256);
	g_autoptr(LrgEnvironment)   env = lrg_environment_new ();
	g_autoptr(LrgVolumetricFog) fog = lrg_volumetric_fog_new ();
	g_autoptr(LrgWorld3D)       world = lrg_world3d_new ();
	LrgMeshRendererComponent   *mr;
	const gfloat                sky[3] = { 0.0f, 0.0f, 0.0f };
	const gfloat                from[3] = { 0.0f, 1.0f, 10.0f };
	const gfloat                to[3] = { 0.0f, 1.0f, -90.0f };
	const gfloat                down[3] = { 0.0f, -1.0f, 0.0f };
	const gfloat                white[3] = { 1.0f, 1.0f, 1.0f };
	gfloat                      want[3];
	gdouble                     m[4];

	lrg_environment_set_sky_source (env, LRG_ENVIRONMENT_SKY_COLOR);
	lrg_environment_set_sky_color (env, sky);
	lrg_environment_set_volumetric (env, TRUE, 0.03f, 0.4f, 64, 100.0f, 2.0f);
	lrg_world3d_set_environment (world, env);
	add_sun (world, 1.0f, -90.0f, 0.0f);
	look (pt, 0.0f, 1.0f, 10.0f, 0.0f, 1.0f, 0.0f, 0.01f);
	lrg_path_tracer_add_world (pt, world);
	render (pt);
	mean_rect (pt, LRG_PATH_TRACER_OUTPUT_RAW, 0, 0, 16, 16, m);
	g_assert_true (lrg_volumetric_fog_set_from_environment (fog, env));
	lrg_volumetric_fog_sample (fog, from, to, down, white, want);
	g_test_message ("shafts: %.4f %.4f %.4f, real-time formula %.4f %.4f %.4f", m[0], m[1], m[2], (gdouble)want[0],
	                (gdouble)want[1], (gdouble)want[2]);
	if (memcheck ())
		return;
	assert_near (m[0], want[0], 0.03 * want[0]);

	/* under a wide roof only the ambient part is left */
	mr = lrg_mesh_renderer_component_new_primitive (LRG_PRIMITIVE_CUBE);
	lrg_mesh_renderer_component_set_size (mr, 400.0f, 1.0f, 400.0f);
	add (world, mr, 0.0f, 20.0f, 0.0f);
	lrg_path_tracer_clear (pt);
	lrg_path_tracer_add_world (pt, world);
	render (pt);
	mean_rect (pt, LRG_PATH_TRACER_OUTPUT_RAW, 0, 0, 16, 16, m);
	lrg_volumetric_fog_sample (fog, from, to, down, sky, want);
	assert_near (m[0], want[0], 0.03 * want[0] + 1e-5);
}

/* ==========================================================================
 * Water
 * ========================================================================== */

static LrgWaterComponent *
new_water (LrgWaterBodyShape shape,
           gfloat            level)
{
	g_autoptr(LrgWaterBody) body = lrg_water_body_new (shape);
	LrgWaterComponent      *wc = lrg_water_component_new ();

	lrg_water_body_set_level (body, level);
	lrg_water_body_set_size (body, 4.0f, 4.0f);
	lrg_water_body_set_wave_scale (body, 0.0f);
	lrg_water_component_set_body (wc, body);
	return wc;
}

/* A camera that does not draw a render layer does not see its water. */
static void
test_water_layers (void)
{
	g_autoptr(LrgWorld3D)    world = lrg_world3d_new ();
	g_autoptr(LrgPathTracer) pt = new_tracer (16, 16, 1);
	LrgWaterComponent       *wc = new_water (LRG_WATER_BODY_PLANE, 0.0f);
	LrgWorld3DView           v;
	gfloat                   px[4];
	guint                    pass;

	add (world, wc, 0.0f, 0.0f, 0.0f);
	lrg_entity3d_set_layer (lrg_component_get_entity (LRG_COMPONENT (wc)), 3);
	g_object_set (lrg_path_tracer_get_settings (pt), "transparent-background", TRUE, NULL);
	lrg_path_tracer_add_world (pt, world);
	g_assert_cmpuint (lrg_path_tracer_get_n_waters (pt), ==, 1);
	lrg_world3d_view_init (&v, 16.0f, 16.0f);
	v.position[0] = v.position[2] = 0.0f;
	v.position[1] = 20.0f;
	v.target[0] = v.target[1] = v.target[2] = 0.0f;
	v.up[0] = v.up[1] = 0.0f;
	v.up[2] = -1.0f;
	v.fovy = 10.0f;
	for (pass = 0; pass < 2; pass++)
	{
		v.cull_mask = pass == 0 ? G_MAXUINT32 : ~LRG_RENDER_LAYERS_BIT (3);
		lrg_path_tracer_set_view (pt, &v, NULL);
		render (pt);
		pixel (pt, LRG_PATH_TRACER_OUTPUT_DEPTH, 8, 8, px);
		assert_near (px[0], pass == 0 ? 20.0 : 0.0, 0.05);
	}
}

/* Two pools at different heights and a river that runs down between them. */
static void
test_waters (void)
{
	g_autoptr(LrgWorld3D)    world = lrg_world3d_new ();
	g_autoptr(LrgPathTracer) pt = new_tracer (64, 32, 4);
	LrgWaterComponent       *river = new_water (LRG_WATER_BODY_RIVER, 0.0f);
	LrgWaterBody            *body = lrg_water_component_get_body (river);
	gfloat                   level = 0.0f;
	gfloat                   px[4];

	add (world, new_water (LRG_WATER_BODY_PLANE, 1.0f), -6.0f, 0.0f, 0.0f);
	add (world, new_water (LRG_WATER_BODY_PLANE, 2.0f), 6.0f, 0.0f, 0.0f);
	lrg_water_body_add_point (body, 0.0f, 3.0f, -6.0f, 2.0f);
	lrg_water_body_add_point (body, 0.0f, 2.0f, 0.0f, 2.0f);
	lrg_water_body_add_point (body, 0.0f, 1.0f, 6.0f, 2.0f);
	lrg_water_body_set_cell_size (body, 0.25f);
	add (world, river, 0.0f, 0.0f, 0.0f);
	look (pt, 0.0f, 20.0f, 0.0f, 0.0f, 0.0f, 0.0f, 8.0f);
	g_object_set (lrg_path_tracer_get_settings (pt), "transparent-background", TRUE, NULL);
	g_assert_cmpuint (lrg_path_tracer_add_world (pt, world), ==, 1);
	assert_complete (pt);
	g_assert_cmpuint (lrg_path_tracer_get_n_waters (pt), ==, 2);
	render (pt);
	/* 4 pixels a unit: x = -6, 0 and 6 */
	pixel (pt, LRG_PATH_TRACER_OUTPUT_DEPTH, 8, 16, px);
	assert_near (px[0], 19.0, 0.01);
	pixel (pt, LRG_PATH_TRACER_OUTPUT_DEPTH, 56, 16, px);
	assert_near (px[0], 18.0, 0.01);
	pixel (pt, LRG_PATH_TRACER_OUTPUT_DEPTH, 32, 8, px);
	g_assert_true (lrg_water_body_contains (body, 0.125f, -1.875f, &level));
	assert_near (px[0], 20.0f - level, 0.05);
	pixel (pt, LRG_PATH_TRACER_OUTPUT_DEPTH, 20, 16, px);
	assert_near (px[0], 0.0, 1e-6);

	/* the same by hand; set_water() leaves one */
	{
		g_autoptr(LrgPathTracerWater) low = lrg_path_tracer_water_new (1.0f);
		g_autoptr(LrgPathTracerWater) high = lrg_path_tracer_water_new (2.0f);

		lrg_path_tracer_clear (pt);
		lrg_path_tracer_water_set_bounds (low, -8.0f, -2.0f, -4.0f, 2.0f);
		lrg_path_tracer_water_set_bounds (high, 4.0f, -2.0f, 8.0f, 2.0f);
		lrg_path_tracer_add_water (pt, low);
		lrg_path_tracer_add_water (pt, high);
		g_assert_cmpuint (lrg_path_tracer_get_n_waters (pt), ==, 2);
		render (pt);
		pixel (pt, LRG_PATH_TRACER_OUTPUT_DEPTH, 8, 16, px);
		assert_near (px[0], 19.0, 0.01);
		pixel (pt, LRG_PATH_TRACER_OUTPUT_DEPTH, 56, 16, px);
		assert_near (px[0], 18.0, 0.01);
		lrg_path_tracer_set_water (pt, high);
		g_assert_cmpuint (lrg_path_tracer_get_n_waters (pt), ==, 1);
	}
}

/* The surface of a river is where the real-time one is at the same time. */
static void
test_river_waves (void)
{
	g_autoptr(LrgWorld3D)      world = lrg_world3d_new ();
	g_autoptr(LrgPathTracer)   pt = new_tracer (32, 32, 1);
	g_autoptr(LrgWaterSurface) waves = lrg_water_surface_new ();
	LrgWaterComponent         *river = new_water (LRG_WATER_BODY_RIVER, 0.0f);
	LrgWaterBody              *body = lrg_water_component_get_body (river);
	LrgWaterWave               wave = { { 1.0f, 0.0f }, 0.3f, 4.0f, 1.0f, 0.0f };
	gdouble                    worst = 0.0;
	guint                      x;
	guint                      y;

	lrg_water_body_add_point (body, 0.0f, 0.0f, -8.0f, 12.0f);
	lrg_water_body_add_point (body, 0.0f, 0.0f, 8.0f, 12.0f);
	lrg_water_body_set_wave_count (body, 1);
	lrg_water_body_set_wave (body, 0, &wave);
	lrg_water_body_set_wave_scale (body, 1.0f);
	lrg_water_body_apply_to_surface (body, waves);
	lrg_water_component_set_time (river, 1.7f);
	add (world, river, 0.0f, 0.0f, 0.0f);
	look (pt, 0.0f, 20.0f, 0.0f, 0.0f, 0.0f, 0.0f, 8.0f);
	g_object_set (lrg_path_tracer_get_settings (pt), "samples", 1u, "filter-radius", 0.0f, NULL);
	lrg_path_tracer_add_world (pt, world);
	render (pt);
	for (y = 4; y < 28; y++)
	{
		for (x = 4; x < 28; x++)
		{
			gfloat px[4];
			gfloat off[3];
			gfloat wx = ((gfloat)x + 0.5f) / 32.0f * 8.0f - 4.0f;
			gfloat wz = ((gfloat)y + 0.5f) / 32.0f * 8.0f - 4.0f;

			pixel (pt, LRG_PATH_TRACER_OUTPUT_DEPTH, x, y, px);
			lrg_water_surface_evaluate (waves, wx, wz, 1.7f, off, NULL);
			worst = MAX (worst, fabs ((gdouble)(20.0f - off[1] - px[0])));
		}
	}
	g_test_message ("river: off by at most %.4f of waves of 0.3", worst);
	/* cells of an eighth of a wave and their straight edges */
	g_assert_cmpfloat (worst, <, 0.05);
}

/* A camera under a river sees the bed through its water. */
static void
test_under_river (void)
{
	g_autoptr(LrgWorld3D)    world = lrg_world3d_new ();
	g_autoptr(LrgPathTracer) pt = new_tracer (8, 8, 64);
	LrgWaterComponent       *river = new_water (LRG_WATER_BODY_RIVER, 0.0f);
	LrgWaterBody            *body = lrg_water_component_get_body (river);
	LrgMeshRendererComponent *wall = lrg_mesh_renderer_component_new_primitive (LRG_PRIMITIVE_CUBE);
	GrlColor                 clear = { 255, 255, 255, 255 };
	GrlColor                 black = { 0, 0, 0, 255 };
	gfloat                   px[4];

	lrg_water_body_add_point (body, 0.0f, 5.0f, -30.0f, 30.0f);
	lrg_water_body_add_point (body, 0.0f, 5.0f, 30.0f, 30.0f);
	lrg_water_body_set_colors (body, &clear, &black, &black);
	g_object_set (river, "absorption-r", 0.1f, "absorption-g", 0.0f, "absorption-b", 0.0f, NULL);
	add (world, river, 0.0f, 0.0f, 0.0f);
	g_object_set (wall, "unlit", TRUE, NULL);
	add (world, wall, 0.0f, 0.0f, 0.0f);
	look (pt, 0.0f, 0.0f, 10.5f, 0.0f, 0.0f, 0.0f, 0.5f);
	lrg_path_tracer_add_world (pt, world);
	render (pt);
	pixel (pt, LRG_PATH_TRACER_OUTPUT_RAW, 4, 4, px);
	/* 10 units of water that takes a tenth of the red each */
	assert_near (px[0], expf (-1.0f), 0.02);
	assert_near (px[1], 1.0, 0.01);
}

/* ==========================================================================
 * Keeping assets
 * ========================================================================== */

static void
test_keep_assets (void)
{
	g_autoptr(LrgWorld3D)      world = lrg_world3d_new ();
	g_autoptr(LrgTerrainAsset) asset = new_terrain ();
	g_autoptr(LrgPathTracer)   pt = new_tracer (16, 16, 1);
	gfloat                     before[4];
	gfloat                     after[4];

	add (world, lrg_terrain_component_new_with_asset (asset), 0.0f, 0.0f, 0.0f);
	look (pt, 8.0f, 20.0f, 8.0f, 8.0f, 0.0f, 8.0f, 16.0f);
	g_assert_false (lrg_path_tracer_get_keep_assets (pt));
	g_assert_true (G_TYPE_IS_ENUM (lrg_path_tracer_denoiser_get_type ()));
	lrg_path_tracer_set_keep_assets (pt, TRUE);
	lrg_path_tracer_add_world (pt, world);
	render (pt);
	pixel (pt, LRG_PATH_TRACER_OUTPUT_ALBEDO, 3, 8, before);
	/* from memory, the same picture */
	lrg_path_tracer_clear (pt);
	g_assert_cmpuint (lrg_path_tracer_add_world (pt, world), ==, 4);
	render (pt);
	pixel (pt, LRG_PATH_TRACER_OUTPUT_ALBEDO, 3, 8, after);
	assert_near (before[0], after[0], 1e-6);
	/* a change of the terrain shows */
	{
		guint x;
		guint z;

		for (z = 0; z < 17; z++)
			for (x = 0; x < 17; x++)
				lrg_terrain_asset_set_height (asset, x, z, 5.0f);
	}
	lrg_path_tracer_clear (pt);
	lrg_path_tracer_add_world (pt, world);
	render (pt);
	pixel (pt, LRG_PATH_TRACER_OUTPUT_DEPTH, 3, 8, after);
	assert_near (after[0], 15.0, 1e-3);
	lrg_path_tracer_set_keep_assets (pt, FALSE);
	render (pt);
}

/* A game may paint on its sky at any time, also between two pictures. */
static void
test_sky_painted (void)
{
	g_autoptr(LrgWorld3D)     world = lrg_world3d_new ();
	g_autoptr(LrgEnvironment) env = lrg_environment_new ();
	g_autoptr(LrgHdrImage)    image = lrg_hdr_image_new (64, 32);
	g_autoptr(LrgPathTracer)  pt = new_tracer (4, 4, 1);
	gfloat                   *data = lrg_hdr_image_get_data (image, NULL);
	gfloat                    px[4];
	guint                     pass;
	guint                     i;

	lrg_environment_set_equirect (env, image);
	lrg_environment_set_sky_source (env, LRG_ENVIRONMENT_SKY_EQUIRECT);
	lrg_world3d_set_environment (world, env);
	look (pt, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, -1.0f, 1.0f);
	lrg_path_tracer_set_keep_assets (pt, TRUE);
	for (pass = 0; pass < 3; pass++)
	{
		for (i = 0; i < 64u * 32u * 3u; i++)
			data[i] = i % 3u == pass ? 1.0f : 0.0f;
		lrg_path_tracer_clear (pt);
		lrg_path_tracer_add_world (pt, world);
		render (pt);
		pixel (pt, LRG_PATH_TRACER_OUTPUT_RAW, 1, 1, px);
		for (i = 0; i < 3; i++)
			assert_near (px[i], i == pass ? 1.0 : 0.0, 1e-3);
	}
}

/* A texture both a sprite and a floor with repeating tiles use: kept in
 * memory once, but only the sprite ends at its edges. */
static void
test_keep_shared_texture (void)
{
	g_autofree gchar        *dir = g_dir_make_tmp ("lrg-pt-world-XXXXXX", NULL);
	g_autofree gchar        *file = g_build_filename (dir, "tile.png", NULL);
	g_autoptr(LrgMeshData)   quad = NULL;
	guint                    pass;
	static const gfloat      pos[12] = { -1.0f, -1.0f, 0.0f, 1.0f, -1.0f, 0.0f, 1.0f, 1.0f, 0.0f, -1.0f, 1.0f, 0.0f };
	static const gfloat      uv[8] = { 2.0f, 1.0f, 4.0f, 1.0f, 4.0f, 0.0f, 2.0f, 0.0f };
	static const guint32     idx[6] = { 0, 1, 2, 0, 2, 3 };

	write_png (file, 255, 0, 0);
	quad = lrg_mesh_data_new_from_triangles (pos, 12, idx, 6, NULL);
	lrg_mesh_data_set_uvs (quad, uv, 8);
	for (pass = 0; pass < 2; pass++)
	{
		g_autoptr(LrgWorld3D)     world = lrg_world3d_new ();
		g_autoptr(LrgPathTracer)  pt = new_tracer (32, 32, 4);
		g_autoptr(LrgMaterial)    tiles = lrg_material_new ();
		LrgMeshRendererComponent *mr = lrg_mesh_renderer_component_new_mesh_data (quad);
		LrgBillboardComponent    *bc = lrg_billboard_component_new_with_texture_path (file);
		gfloat                    px[4];

		lrg_material_set_texture_ref (tiles, LRG_MATERIAL_SLOT_ALBEDO, file);
		lrg_material_set_blend_mode (tiles, LRG_MATERIAL_BLEND_CUTOUT);
		lrg_mesh_renderer_component_set_material (mr, G_OBJECT (tiles));
		add (world, mr, 0.0f, 0.0f, 0.0f);
		add (world, bc, 50.0f, 0.0f, 0.0f);
		look (pt, 0.0f, 0.0f, 10.0f, 0.0f, 0.0f, 0.0f, 2.0f);
		lrg_path_tracer_set_keep_assets (pt, pass == 1);
		g_assert_cmpuint (lrg_path_tracer_add_world (pt, world), ==, 2);
		render (pt);
		/* clear, red, clear, red */
		pixel (pt, LRG_PATH_TRACER_OUTPUT_DEPTH, 4, 16, px);
		assert_near (px[0], 0.0, 1e-6);
		pixel (pt, LRG_PATH_TRACER_OUTPUT_DEPTH, 12, 16, px);
		assert_near (px[0], 10.0, 1e-3);
		pixel (pt, LRG_PATH_TRACER_OUTPUT_DEPTH, 20, 16, px);
		assert_near (px[0], 0.0, 1e-6);
		pixel (pt, LRG_PATH_TRACER_OUTPUT_DEPTH, 28, 16, px);
		assert_near (px[0], 10.0, 1e-3);
	}
	g_remove (file);
	g_rmdir (dir);
}

/* Paint of another colour shows, and a game that digs all the time does not
 * fill the memory with the chunks of yesterday. */
static void
test_keep_terrain_changes (void)
{
	g_autoptr(LrgWorld3D)      world = lrg_world3d_new ();
	g_autoptr(LrgTerrainAsset) asset = new_terrain ();
	g_autoptr(LrgPathTracer)   pt = new_tracer (16, 16, 1);
	gfloat                     px[4];

	add (world, lrg_terrain_component_new_with_asset (asset), 0.0f, 0.0f, 0.0f);
	look (pt, 8.0f, 20.0f, 8.0f, 8.0f, 0.0f, 8.0f, 16.0f);
	lrg_path_tracer_prepare_world (pt, world);
	/* a dent in a corner: the other chunks are as they were */
	lrg_terrain_asset_set_height (asset, 1, 1, 9.0f);
	lrg_path_tracer_add_world (pt, world);
	render (pt);
	pixel (pt, LRG_PATH_TRACER_OUTPUT_DEPTH, 1, 1, px);
	g_assert_cmpfloat (px[0], <, 17.0f);
	pixel (pt, LRG_PATH_TRACER_OUTPUT_DEPTH, 12, 12, px);
	assert_near (px[0], 19.0, 1e-3);
	/* another colour */
	lrg_terrain_layer_set_color (lrg_terrain_asset_get_layer (asset, 0), 0.0f, 0.0f, 1.0f, 1.0f);
	lrg_path_tracer_clear (pt);
	lrg_path_tracer_add_world (pt, world);
	render (pt);
	pixel (pt, LRG_PATH_TRACER_OUTPUT_ALBEDO, 3, 12, px);
	g_assert_cmpfloat (px[2], >, 0.9f);
	g_assert_cmpfloat (px[0], <, 0.1f);
#ifdef __GLIBC__
	if (!memcheck ())
	{
		gsize before = 0;
		guint i;

		lrg_terrain_asset_set_bake_resolution (asset, 256);
		for (i = 0; i < 60; i++)
		{
			lrg_terrain_asset_set_height (asset, 1, 1, (gfloat)i);
			lrg_path_tracer_clear (pt);
			lrg_path_tracer_add_world (pt, world);
			if (i == 20)
				before = mallinfo2 ().uordblks + mallinfo2 ().hblkhd;
		}
		/* one chunk is 256 kB of colours: 40 of them would be 10 MB; the
		 * sanitizers' allocator tells nothing */
		g_assert_cmpuint (mallinfo2 ().uordblks + mallinfo2 ().hblkhd, <, before + 3000000u);
	}
#endif
}

/* A clay ball that is sculpted while pictures are taken: each shows the
 * shape and the paint of its moment, kept or not. */
static void
test_keep_sculpted (void)
{
	const gfloat             round[4] = { 1.0f, 0.0f, 0.0f, 0.0f };
	g_autoptr(LrgUvMesh)     uv = lrg_uv_mesh_new_primitive (LRG_PRIMITIVE_UV_SPHERE, round);
	g_autoptr(LrgMeshData)   clay = lrg_mesh_data_new_from_uv_mesh (uv);
	g_autoptr(LrgWorld3D)    world = lrg_world3d_new ();
	g_autoptr(LrgPathTracer) pt = new_tracer (32, 32, 4);
	g_autoptr(LrgMaterial)   red = lrg_material_new ();
	LrgMeshRendererComponent *mr = lrg_mesh_renderer_component_new_mesh_data (clay);
	LrgMeshRendererComponent *twin = lrg_mesh_renderer_component_new_mesh_data (clay);
	gfloat                   px[4];
	gfloat                  *p;
	guint                    i;

	lrg_material_set_base_color (red, 1.0f, 0.0f, 0.0f, 1.0f);
	add (world, mr, 0.0f, 0.0f, 0.0f);
	add (world, twin, 50.0f, 0.0f, 0.0f);
	look (pt, 0.0f, 0.0f, 10.0f, 0.0f, 0.0f, 0.0f, 4.0f);
	lrg_path_tracer_prepare_world (pt, world);
	look (pt, 0.0f, 0.0f, 10.0f, 0.0f, 0.0f, 0.0f, 4.0f);
	for (i = 0; i < 2; i++)
	{
		lrg_path_tracer_clear (pt);
		g_assert_cmpuint (lrg_path_tracer_add_world (pt, world), ==, 2);
		/* the twin shares the shape */
		g_assert_cmpuint (lrg_path_tracer_get_n_meshes (pt), ==, 1);
		render (pt);
		pixel (pt, LRG_PATH_TRACER_OUTPUT_DEPTH, 16, 16, px);
		assert_near (px[0], 9.0, 0.05);
	}
	/* a dent in one */
	p = lrg_mesh_data_edit_positions (clay);
	for (i = 0; i < lrg_mesh_data_get_n_vertices (clay); i++)
		p[i * 3u + 2u] = MIN (p[i * 3u + 2u], 0.5f);
	lrg_mesh_renderer_component_set_mesh_data (mr, clay);
	lrg_path_tracer_clear (pt);
	lrg_path_tracer_add_world (pt, world);
	g_assert_cmpuint (lrg_path_tracer_get_n_meshes (pt), ==, 2);
	render (pt);
	pixel (pt, LRG_PATH_TRACER_OUTPUT_DEPTH, 16, 16, px);
	assert_near (px[0], 9.5, 0.05);
	/* paint on its only part, twice, then off */
	for (i = 0; i < 3; i++)
	{
		if (i < 2)
			lrg_mesh_renderer_component_set_submesh_material (mr, 0, red);
		else
			lrg_mesh_renderer_component_set_submesh_material (mr, 0, NULL);
		lrg_path_tracer_clear (pt);
		lrg_path_tracer_add_world (pt, world);
		render (pt);
		pixel (pt, LRG_PATH_TRACER_OUTPUT_DEPTH, 16, 16, px);
		assert_near (px[0], 9.5, 0.05);
		pixel (pt, LRG_PATH_TRACER_OUTPUT_ALBEDO, 16, 16, px);
		if (i < 2)
			g_assert_cmpfloat (px[1], <, 0.2f);
		else
			assert_near (px[1], px[0], 0.05);
	}
}

/* ==========================================================================
 * Pictures of a game that goes on
 * ========================================================================== */

typedef struct
{
	gboolean done;
	gboolean ok;
	GError  *error;
	guint    reports;
} Shot;

static void
on_shot (GObject      *source,
         GAsyncResult *result,
         gpointer      user_data)
{
	Shot *s = user_data;

	s->ok = lrg_path_tracer_capture_finish (LRG_PATH_TRACER (source), result, &s->error);
	s->done = TRUE;
}

static void
on_report (LrgPathTracer *pt,
           gdouble        fraction,
           guint          samples,
           Shot          *s)
{
	s->reports++;
}

/* The picture shows the moment of the call, whatever the game does then:
 * the ball flies off and the whole world is freed. */
static void
test_capture (void)
{
	g_autoptr(LrgPathTracer) pt = new_tracer (32, 32, 64);
	LrgWorld3D              *world = lrg_world3d_new ();
	g_autoptr(LrgTerrainAsset) asset = new_terrain ();
	g_autoptr(LrgCamera3D)   camera = lrg_camera3d_new ();
	g_autoptr(GCancellable)  stop = g_cancellable_new ();
	LrgEntity3D             *ball;
	Shot                     s = { FALSE, FALSE, NULL, 0 };
	gdouble                  first;
	gfloat                   px[4];
	guint                    frames = 0;

	add (world, lrg_terrain_component_new_with_asset (asset), -8.0f, -6.0f, -8.0f);
	ball = add (world, lrg_mesh_renderer_component_new_primitive (LRG_PRIMITIVE_UV_SPHERE), 0.0f, 0.0f, 0.0f);
	lrg_camera3d_set_position_xyz (camera, 0.0f, 0.0f, 6.0f);
	lrg_camera3d_set_target_xyz (camera, 0.0f, 0.0f, 0.0f);
	g_signal_connect (pt, "progress", G_CALLBACK (on_report), &s);
	lrg_path_tracer_prepare_world (pt, world);
	g_assert_cmpuint (lrg_path_tracer_get_n_instances (pt), ==, 0);
	g_assert_true (lrg_path_tracer_get_keep_assets (pt));

	lrg_path_tracer_capture_async (pt, world, camera, NULL, on_shot, &s);
	first = lrg_path_tracer_get_snapshot_time (pt);
	g_assert_true (lrg_path_tracer_is_running (pt));
	lrg_entity3d_set_position_xyz (ball, 50.0f, 0.0f, 0.0f);
	/* one at a time */
	{
		Shot second = { FALSE, FALSE, NULL, 0 };

		lrg_path_tracer_capture_async (pt, world, camera, NULL, on_shot, &second);
		while (!second.done)
			g_main_context_iteration (NULL, TRUE);
		g_assert_false (second.ok);
		g_assert_error (second.error, G_IO_ERROR, G_IO_ERROR_PENDING);
		g_clear_error (&second.error);
	}
	lrg_world3d_step (world, 1.0f / 60.0f);
	g_object_unref (world);
	while (!s.done)
	{
		/* the frames of the game */
		g_main_context_iteration (NULL, FALSE);
		g_usleep (1000);
		frames++;
	}
	g_assert_no_error (s.error);
	g_assert_true (s.ok);
	g_assert_cmpuint (s.reports, >, 0);
	pixel (pt, LRG_PATH_TRACER_OUTPUT_DEPTH, 16, 16, px);
	assert_near (px[0], 5.5, 0.1);
	g_test_message ("the call took %.2f ms, the picture %.2f s and %u turns of the loop", first * 1000.0,
	                lrg_path_tracer_get_render_time (pt), frames);

	/* and it can be stopped */
	world = lrg_world3d_new ();
	add (world, lrg_mesh_renderer_component_new_primitive (LRG_PRIMITIVE_UV_SPHERE), 0.0f, 0.0f, 0.0f);
	s.done = FALSE;
	g_object_set (lrg_path_tracer_get_settings (pt), "samples", 60000u, NULL);
	lrg_path_tracer_capture_async (pt, world, camera, stop, on_shot, &s);
	g_cancellable_cancel (stop);
	while (!s.done)
		g_main_context_iteration (NULL, TRUE);
	g_assert_false (s.ok);
	g_assert_error (s.error, G_IO_ERROR, G_IO_ERROR_CANCELLED);
	g_clear_error (&s.error);
	g_object_unref (world);
}

/* The lens of the world's camera is for its picture alone. */
static void
test_capture_lens (void)
{
	g_autoptr(LrgPathTracer) pt = new_tracer (16, 16, 1);
	g_autoptr(LrgWorld3D)    world = lrg_world3d_new ();
	g_autoptr(LrgCamera3D)   plain = lrg_camera3d_new ();
	LrgCameraComponent      *cc = lrg_camera_component_new ();
	LrgPhysicalCamera       *lens = lrg_physical_camera_new ();
	LrgEntity3D             *e;
	Shot                     s = { FALSE, FALSE, NULL, 0 };
	gfloat                   own;

	lrg_physical_camera_set_f_number (lens, 1.4f);
	lrg_physical_camera_set_focus_distance (lens, 3.0f);
	e = add (world, cc, 0.0f, 0.0f, 6.0f);
	lrg_entity3d_add_component (e, LRG_COMPONENT (lens));
	g_object_unref (lens);
	add (world, lrg_mesh_renderer_component_new_primitive (LRG_PRIMITIVE_UV_SPHERE), 0.0f, 0.0f, 0.0f);
	lrg_world3d_step (world, 1.0f / 60.0f);
	g_assert_nonnull (lrg_world3d_get_active_camera (world));

	/* preparing borrows it */
	lrg_path_tracer_prepare_world (pt, world);
	look (pt, 0.0f, 0.0f, 6.0f, 0.0f, 0.0f, 0.0f, 0.0f);
	assert_near (lrg_path_tracer_get_lens_radius (pt), 0.0, 1e-9);

	/* a picture with it, then one of a camera without a lens */
	lrg_path_tracer_capture_async (pt, world, NULL, NULL, on_shot, &s);
	g_assert_cmpfloat (lrg_path_tracer_get_lens_radius (pt), >, 0.001f);
	while (!s.done)
		g_main_context_iteration (NULL, TRUE);
	g_assert_no_error (s.error);
	s.done = FALSE;
	lrg_path_tracer_capture_async (pt, world, plain, NULL, on_shot, &s);
	assert_near (lrg_path_tracer_get_lens_radius (pt), 0.0, 1e-9);
	while (!s.done)
		g_main_context_iteration (NULL, TRUE);
	g_assert_no_error (s.error);

	/* one the game chose stays */
	lrg_path_tracer_set_lens (pt, 0.024f, 4.0f, 6.0f, 0, 0.0f);
	own = lrg_path_tracer_get_lens_radius (pt);
	g_assert_cmpfloat (own, >, 0.0f);
	s.done = FALSE;
	lrg_path_tracer_capture_async (pt, world, NULL, NULL, on_shot, &s);
	g_assert_cmpfloat (lrg_path_tracer_get_lens_radius (pt), >, own * 1.5f);
	while (!s.done)
		g_main_context_iteration (NULL, TRUE);
	s.done = FALSE;
	lrg_path_tracer_capture_async (pt, world, plain, NULL, on_shot, &s);
	assert_near (lrg_path_tracer_get_lens_radius (pt), own, own * 0.02f);
	while (!s.done)
		g_main_context_iteration (NULL, TRUE);
}

/* A storm of solid sparks: thousands of them must not hold the game. */
static void
test_many_sparks (void)
{
	g_autoptr(LrgWorld3D)       world = lrg_world3d_new ();
	g_autoptr(LrgPathTracer)    pt = new_tracer (8, 8, 1);
	g_autoptr(LrgCamera3D)      camera = lrg_camera3d_new ();
	g_autoptr(LrgParticleAsset) asset = NULL;
	g_autoptr(GError)           error = NULL;
	Shot                        s = { FALSE, FALSE, NULL, 0 };

	asset = lrg_particle_asset_new_from_data (
		"name: sparks\n"
		"emitters:\n"
		"- name: sparks\n"
		"  max-particles: 30000\n"
		"  renderer:\n"
		"    kind: mesh\n"
		"    blend: additive\n"
		"  modules:\n"
		"  - type: burst\n"
		"    count: 30000\n"
		"  - type: lifetime\n"
		"    lifetime: 100\n"
		"  - type: size\n"
		"    size: 0.1\n"
		"  - type: color\n"
		"    color: '#ff8030a0'\n", -1, "test", &error);
	g_assert_no_error (error);
	add (world, lrg_particle_component_new_with_asset (asset), 0.0f, 0.0f, 0.0f);
	lrg_world3d_step (world, 1.0f / 60.0f);
	lrg_camera3d_set_position_xyz (camera, 0.0f, 0.0f, 6.0f);
	lrg_camera3d_set_target_xyz (camera, 0.0f, 0.0f, 0.0f);
	lrg_path_tracer_capture_async (pt, world, camera, NULL, on_shot, &s);
	g_test_message ("%u sparks held the game for %.1f ms", lrg_path_tracer_get_n_instances (pt),
	                lrg_path_tracer_get_snapshot_time (pt) * 1000.0);
	while (!s.done)
		g_main_context_iteration (NULL, TRUE);
	g_assert_no_error (s.error);
	g_assert_cmpuint (lrg_path_tracer_get_n_instances (pt), ==, 30000);
	/* milliseconds; an emulator that shares its machine takes most of a second */
	if (!memcheck ())
		g_assert_cmpfloat (lrg_path_tracer_get_snapshot_time (pt), <, 3.0);
}

typedef struct
{
	gboolean done;
	gchar   *path;
	GError  *error;
	gdouble  fraction;
} Photo;

static void
on_photo (GObject      *source,
          GAsyncResult *result,
          gpointer      user_data)
{
	Photo *p = user_data;

	p->path = lrg_photo_mode_capture_photoreal_finish (LRG_PHOTO_MODE (source), result, &p->error);
	p->done = TRUE;
}

static void
on_photo_progress (LrgPhotoMode *mode,
                   gdouble       fraction,
                   Photo        *p)
{
	g_assert_cmpfloat (fraction, >=, p->fraction);
	p->fraction = fraction;
}

/* Photo mode takes the picture again, path traced: its camera, its look,
 * its file; it goes on after photo mode was left. */
static void
test_photo_mode (void)
{
	g_autofree gchar        *dir = g_dir_make_tmp ("lrg-pt-world-XXXXXX", NULL);
	g_autoptr(LrgPhotoMode)  mode = g_object_new (LRG_TYPE_PHOTO_MODE, NULL);
	g_autoptr(LrgWorld3D)    world = lrg_world3d_new ();
	g_autoptr(LrgCamera3D)   camera = lrg_camera3d_new ();
	g_autoptr(GHashTable)    entries = NULL;
	g_autoptr(GrlImage)      image = NULL;
	LrgPathTracerSettings   *quality;
	LrgMeshRendererComponent *ball = lrg_mesh_renderer_component_new_primitive (LRG_PRIMITIVE_UV_SPHERE);
	Photo                    p = { FALSE, NULL, NULL, 0.0 };

	lrg_photo_mode_set_screenshot_directory (mode, dir);
	g_object_set (ball, "unlit", TRUE, NULL);
	lrg_mesh_renderer_component_set_color (ball, 0.0f, 1.0f, 0.0f, 1.0f);
	add (world, ball, 0.0f, 0.0f, 0.0f);
	lrg_camera3d_set_position_xyz (camera, 0.0f, 0.0f, 2.0f);
	lrg_camera3d_set_target_xyz (camera, 0.0f, 0.0f, 0.0f);
	g_signal_connect (mode, "photoreal-progress", G_CALLBACK (on_photo_progress), &p);

	/* not outside of photo mode */
	lrg_photo_mode_capture_photoreal_async (mode, world, 40, 30, LRG_TONEMAP_OPERATOR_NONE, NULL, on_photo, &p);
	while (!p.done)
		g_main_context_iteration (NULL, TRUE);
	g_assert_error (p.error, LRG_PHOTO_MODE_ERROR, LRG_PHOTO_MODE_ERROR_NOT_ACTIVE);
	g_clear_error (&p.error);

	g_assert_true (lrg_photo_mode_enter (mode, camera, NULL));
	quality = lrg_path_tracer_get_settings (lrg_photo_mode_get_path_tracer (mode));
	g_object_set (quality, "samples", 8u, NULL);
	p.done = FALSE;
	lrg_photo_mode_capture_photoreal_async (mode, world, 40, 30, LRG_TONEMAP_OPERATOR_NONE, NULL, on_photo, &p);
	g_assert_true (lrg_photo_mode_is_photoreal_running (mode));
	/* what the player does now is not in the picture */
	lrg_photo_look_apply_preset (lrg_photo_mode_get_look (mode), LRG_PHOTO_PRESET_NOIR);
	lrg_photo_mode_set_frame (mode, LRG_PHOTO_FRAME_POLAROID);
	lrg_photo_mode_set_extra_metadata (mode, "Photo.Late", "yes");
	lrg_photo_mode_exit (mode);
	while (!p.done)
		g_main_context_iteration (NULL, TRUE);
	g_assert_no_error (p.error);
	g_assert_nonnull (p.path);
	g_assert_false (lrg_photo_mode_is_photoreal_running (mode));
	assert_near (p.fraction, 1.0, 1e-9);
	g_assert_cmpstr (lrg_photo_mode_get_last_path (mode), ==, p.path);
	image = grl_image_new_from_file (p.path);
	g_assert_nonnull (image);
	g_assert_cmpint (grl_image_get_width (image), ==, 40);
	{
		gsize         n = 0;
		const guint8 *px = grl_image_get_pixels (image, &n);

		g_assert_cmpuint (px[(15 * 40 + 20) * 4 + 1], >, 200);
		g_assert_cmpuint (px[(15 * 40 + 20) * 4], <, 60);
	}
	entries = lrg_screenshot_read_png_metadata (p.path, NULL);
	g_assert_cmpstr (g_hash_table_lookup (entries, "Photo.Renderer"), ==, "path tracer");
	g_assert_cmpstr (g_hash_table_lookup (entries, "Photo.Samples"), ==, "8");
	g_assert_cmpstr (g_hash_table_lookup (entries, "Camera.Position"), ==, "0.000 0.000 2.000");
	g_assert_nonnull (g_hash_table_lookup (entries, "Camera.YawPitchRoll"));
	g_assert_cmpstr (g_hash_table_lookup (entries, "Look.Preset"), ==, "none");
	g_assert_null (g_hash_table_lookup (entries, "Photo.Late"));
	g_remove (p.path);
	g_clear_pointer (&p.path, g_free);

	/* stopped from the menu */
	g_assert_true (lrg_photo_mode_enter (mode, camera, NULL));
	g_object_set (quality, "samples", 60000u, NULL);
	p.done = FALSE;
	p.fraction = 0.0;
	lrg_photo_mode_capture_photoreal_async (mode, world, 40, 30, LRG_TONEMAP_OPERATOR_NONE, NULL, on_photo, &p);
	lrg_photo_mode_cancel_photoreal (mode);
	while (!p.done)
		g_main_context_iteration (NULL, TRUE);
	g_assert_error (p.error, G_IO_ERROR, G_IO_ERROR_CANCELLED);
	g_clear_error (&p.error);
	g_assert_null (p.path);
	lrg_photo_mode_exit (mode);
	g_rmdir (dir);
}

/* ==========================================================================
 * Against the real-time renderer
 * ========================================================================== */

/* The same moment drawn by LrgWorld3DRenderer. */
static GrlImage *
real_time (LrgWorld3D  *world,
           LrgCamera3D *camera,
           guint        width,
           guint        height)
{
	g_autoptr(LrgWorld3DRenderer) renderer = lrg_world3d_renderer_new ();
	g_autoptr(GError)             error = NULL;
	GrlImage                     *image;

	lrg_world3d_renderer_set_flags (renderer, LRG_WORLD3D_RENDER_FLAG_CLEAR | LRG_WORLD3D_RENDER_FLAG_SKY
	                                          | LRG_WORLD3D_RENDER_FLAG_SHADOWS);
	/* the first picture bakes the sky and fills the caches */
	image = lrg_world3d_renderer_capture_still (renderer, world, camera, width, height, 1, 0, &error);
	g_assert_no_error (error);
	g_clear_object (&image);
	image = lrg_world3d_renderer_capture_still (renderer, world, camera, width, height, 4, 0, &error);
	g_assert_no_error (error);
	g_assert_nonnull (image);
	return image;
}

/* The mean linear light of a part of a picture for the screen. */
static void
mean_image (GrlImage *image,
            guint     x0,
            guint     y0,
            guint     x1,
            guint     y1,
            gdouble  *out)
{
	gsize         n = 0;
	const guint8 *px = grl_image_get_pixels (image, &n);
	guint         w = (guint)grl_image_get_width (image);
	guint         x;
	guint         y;
	gint          k;

	out[0] = out[1] = out[2] = 0.0;
	for (y = y0; y < y1; y++)
		for (x = x0; x < x1; x++)
			for (k = 0; k < 3; k++)
				out[k] += (gdouble)lin ((gfloat)px[((gsize)y * w + x) * 4u + (gsize)k] / 255.0f)
				          / (gdouble)((x1 - x0) * (y1 - y0));
}

static LrgCamera3D *
new_camera (gfloat ex,
            gfloat ey,
            gfloat ez,
            gfloat tx,
            gfloat ty,
            gfloat tz)
{
	LrgCamera3D *camera = lrg_camera3d_new ();

	lrg_camera3d_set_position_xyz (camera, ex, ey, ez);
	lrg_camera3d_set_target_xyz (camera, tx, ty, tz);
	lrg_camera3d_set_fovy (camera, 45.0f);
	return camera;
}

static gboolean
no_window (void)
{
	if (gpu_ready && !memcheck ())
		return FALSE;
	g_test_skip ("needs the isolated display of build-aux/xrun.sh");
	return TRUE;
}

/* A model on the GPU whose upper half hangs on a bone, and a component that
 * chooses between a coarse and a fine model. */
static void
test_models (void)
{
	g_autoptr(LrgWorld3D)       world = NULL;
	g_autoptr(LrgPathTracer)    pt = NULL;
	g_autoptr(LrgMeshData)      data = NULL;
	g_autoptr(GrlModel)         model = NULL;
	g_autoptr(GrlModel)         coarse = NULL;
	g_autoptr(LrgModelAnimator) animator = NULL;
	g_autoptr(GPtrArray)        clips = NULL;
	g_autoptr(LrgLodGroup)      group = NULL;
	g_autoptr(LrgUvMesh)        fine_shape = NULL;
	g_autoptr(LrgMeshData)      fine = NULL;
	LrgSkinnedModelComponent   *sc;
	LrgLodComponent            *lc;
	const gfloat                round[4] = { 0.5f, 0.0f, 0.0f, 0.0f };
	const gfloat                box[4] = { 1.0f, 1.0f, 1.0f, 0.0f };
	gfloat                      palette[32];
	gfloat                      px[4];
	guint                       i;

	if (no_window ())
		return;
	/* 1. the character */
	{
		static const gfloat  pos[12] = { -0.5f, 0.0f, 0.0f, 0.5f, 0.0f, 0.0f, 0.5f, 1.0f, 0.0f, -0.5f, 1.0f, 0.0f };
		static const guint32 idx[6] = { 0, 1, 2, 0, 2, 3 };
		guint16             *joints;
		gfloat              *weights;

		data = lrg_mesh_data_new_from_triangles (pos, 12, idx, 6, NULL);
		joints = lrg_mesh_data_edit_joints (data);
		weights = lrg_mesh_data_edit_weights (data);
		memset (joints, 0, 16 * sizeof (guint16));
		memset (weights, 0, 16 * sizeof (gfloat));
		for (i = 0; i < 4; i++)
		{
			joints[i * 4] = i >= 2 ? 1 : 0;
			weights[i * 4] = 1.0f;
		}
	}
	model = lrg_mesh_data_to_model (data, NULL);
	g_assert_nonnull (model);
	clips = g_ptr_array_new_with_free_func (g_object_unref);
	animator = lrg_model_animator_new (model, clips);
	lrg_math3d_identity (palette);
	lrg_math3d_identity (palette + 16);
	palette[16 + 13] = 1.0f;
	sc = lrg_skinned_model_component_new ();
	lrg_skinned_model_component_set_animator (sc, animator);
	lrg_skinned_model_component_set_palette (sc, palette, 2);
	g_object_set (sc, "color-g", 0.0f, "color-b", 0.0f, NULL);
	world = lrg_world3d_new ();
	add (world, sc, 0.0f, 0.0f, 0.0f);

	/* 2. the levels: the fine one is shown however small it is */
	fine_shape = lrg_uv_mesh_new_primitive (LRG_PRIMITIVE_UV_SPHERE, round);
	fine = lrg_mesh_data_new_from_uv_mesh (fine_shape);
	group = lrg_lod_group_new ();
	{
		g_autoptr(GrlModel)    ball = lrg_mesh_data_to_model (fine, NULL);
		g_autoptr(LrgUvMesh)   cube = lrg_uv_mesh_new_primitive (LRG_PRIMITIVE_CUBE, box);
		g_autoptr(LrgMeshData) cube_data = lrg_mesh_data_new_from_uv_mesh (cube);

		coarse = lrg_mesh_data_to_model (cube_data, NULL);
		lrg_lod_group_add_level (group, ball, 0.5f);
		lrg_lod_group_add_level (group, coarse, 0.0f);
	}
	lc = lrg_lod_component_new_with_group (group);
	add (world, lc, 3.0f, 0.5f, 0.0f);

	pt = new_tracer (64, 64, 4);
	look (pt, 0.0f, 0.0f, 10.0f, 0.0f, 0.0f, 0.0f, 8.0f);
	g_object_set (lrg_path_tracer_get_settings (pt), "transparent-background", TRUE, NULL);
	g_assert_cmpuint (lrg_path_tracer_add_world (pt, world), ==, 2);
	assert_complete (pt);
	g_assert_cmpuint (lrg_path_tracer_get_n_triangles (pt), ==, 2u + lrg_mesh_data_get_n_triangles (fine));
	render (pt);
	pixel (pt, LRG_PATH_TRACER_OUTPUT_RAW, 32, 18, px);
	assert_near (px[3], 1.0, 1e-3);
	pixel (pt, LRG_PATH_TRACER_OUTPUT_ALBEDO, 32, 18, px);
	g_assert_cmpfloat (px[0], >, 5.0f * px[1]);
	pixel (pt, LRG_PATH_TRACER_OUTPUT_RAW, 32, 13, px);
	assert_near (px[3], 0.0, 1e-3);
	/* a forced level is respected */
	lrg_lod_component_set_force_level (lc, 1);
	lrg_path_tracer_clear (pt);
	lrg_path_tracer_add_world (pt, world);
	g_assert_cmpuint (lrg_path_tracer_get_n_triangles (pt), ==, 2u + 12u);
}

/* A character of a file in the middle of its walk, and a map with the
 * picture of its tiles. */
static void
test_clip_and_tiles (void)
{
	static const gchar *const clips[1] = { "rise" };
	g_autofree gchar         *dir = NULL;
	g_autofree gchar         *body = NULL;
	g_autofree gchar         *tiles = NULL;
	g_autoptr(LrgWorld3D)     world = NULL;
	g_autoptr(LrgPathTracer)  pt = NULL;
	g_autoptr(LrgNodeTilemap) grid = NULL;
	g_autoptr(LrgAssetManager) assets = NULL;
	LrgSkinnedModelComponent *sc;
	LrgTilemapComponent      *tc;
	gfloat                    px[4];
	gdouble                   low;
	guint                     i;

	if (no_window ())
		return;
	dir = g_dir_make_tmp ("lrg-pt-world-XXXXXX", NULL);
	body = g_build_filename (dir, "body.glb", NULL);
	tiles = g_build_filename (dir, "tiles.png", NULL);
	test_glb_write_skinned_triangle (body, clips, 1);
	{
		/* two tiles of 4 x 4: red, blue */
		guint8              raw[8 * 4 * 4];
		g_autoptr(GrlImage) image = NULL;

		for (i = 0; i < 32; i++)
		{
			raw[i * 4] = i % 8 < 4 ? 255 : 0;
			raw[i * 4 + 1] = 0;
			raw[i * 4 + 2] = i % 8 < 4 ? 0 : 255;
			raw[i * 4 + 3] = 255;
		}
		image = grl_image_new_from_pixels (8, 4, GRL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8, raw);
		g_assert_true (grl_image_export (image, tiles));
	}
	world = lrg_world3d_new ();
	sc = lrg_skinned_model_component_new ();
	assets = lrg_asset_manager_new ();
	lrg_asset_manager_add_search_path (assets, dir);
	lrg_skinned_model_component_set_asset_manager (sc, assets);
	lrg_skinned_model_component_set_model_path (sc, "body.glb");
	lrg_skinned_model_component_play (sc, "rise", FALSE);
	add (world, sc, 0.0f, 0.0f, 0.0f);
	grid = lrg_node_tilemap_new (2, 1);
	lrg_node_tilemap_set_tile_size (grid, 4, 4);
	lrg_node_tilemap_set_tile (grid, 0, 0, 0, 1);
	lrg_node_tilemap_set_tile (grid, 0, 1, 0, 2);
	tc = lrg_tilemap_component_new_from_node_tilemap (grid, 1.0f);
	g_object_set (tc, "tileset-path", "tiles.png", "asset-manager", assets, NULL);
	add (world, tc, 0.0f, 4.0f, 0.0f);
	lrg_world3d_step (world, 1.0f / 60.0f);
	pt = new_tracer (64, 64, 4);
	look (pt, 0.0f, 0.0f, 10.0f, 0.0f, 0.0f, 0.0f, 8.0f);
	for (i = 0; i < 2; i++)
	{
		guint y;
		guint n = 0;

		lrg_path_tracer_clear (pt);
		g_assert_cmpuint (lrg_path_tracer_add_world (pt, world), ==, 2);
		assert_complete (pt);
		render (pt);
		/* the foot of the triangle, at x = 0.2 */
		for (y = 63; y > 16; y--)
		{
			pixel (pt, LRG_PATH_TRACER_OUTPUT_DEPTH, 33, y, px);
			if (px[0] > 0.0f)
				break;
			n++;
		}
		low = -4.0 + (gdouble)n / 8.0;
		g_test_message ("the foot stands at %.2f", low);
		/* the clip lifts it by 1 in half a second */
		assert_near (low, i == 0 ? 0.0 : 1.0, 0.2);
		while (i == 0 && n < 100000u && lrg_world3d_get_time (world) < 0.8)
			lrg_world3d_step (world, 1.0f / 60.0f);
	}
	/* cells 0 .. 1 and 1 .. 2 right of the entity, below it: pixels 32 .. 48
	 * and rows 0 .. 8 */
	pixel (pt, LRG_PATH_TRACER_OUTPUT_ALBEDO, 36, 4, px);
	g_assert_cmpfloat (px[0], >, 0.9f);
	g_assert_cmpfloat (px[2], <, 0.1f);
	pixel (pt, LRG_PATH_TRACER_OUTPUT_ALBEDO, 44, 4, px);
	g_assert_cmpfloat (px[2], >, 0.9f);
	g_assert_cmpfloat (px[0], <, 0.1f);
	g_remove (body);
	g_remove (tiles);
	g_rmdir (dir);
}

/* The brightness of plain ground under a sun and an even sky: the light of
 * the sun is the value colour x intensity turned into linear light, in both
 * renderers.  Up to intensity 1; brighter suns are cut in real time. */
static void
test_brightness (void)
{
	static const struct
	{
		gfloat intensity;
		gfloat pitch;
		gfloat sky;
		gfloat grey;
	} cases[] = {
		{ 1.0f, -90.0f, 0.0f, 0.8f },
		{ 1.0f, -40.0f, 0.0f, 0.8f },
		{ 0.7f, -60.0f, 0.2f, 0.6f },
		{ 1.0f, -50.0f, 0.4f, 0.5f },
		{ 0.0f, -50.0f, 0.5f, 0.7f }
	};
	guint i;

	if (no_window ())
		return;
	for (i = 0; i < G_N_ELEMENTS (cases); i++)
	{
		g_autoptr(LrgWorld3D)     world = lrg_world3d_new ();
		g_autoptr(LrgPathTracer)  pt = new_tracer (64, 48, 64);
		g_autoptr(LrgEnvironment) env = lrg_environment_new ();
		g_autoptr(LrgCamera3D)    camera = new_camera (0.0f, 8.0f, 8.0f, 0.0f, 0.0f, 0.0f);
		g_autoptr(GrlImage)       image = NULL;
		g_autoptr(LrgMaterial)    matt = lrg_material_new ();
		LrgMeshRendererComponent *mr = lrg_mesh_renderer_component_new_primitive (LRG_PRIMITIVE_PLANE);
		gfloat                    sky[3];
		gdouble                   a[4];
		gdouble                   b[4];

		sky[0] = sky[1] = sky[2] = cases[i].sky;
		lrg_environment_set_sky_source (env, LRG_ENVIRONMENT_SKY_COLOR);
		lrg_environment_set_sky_color (env, sky);
		lrg_world3d_set_environment (world, env);
		lrg_material_set_base_color (matt, cases[i].grey, cases[i].grey, cases[i].grey, 1.0f);
		lrg_material_set_roughness (matt, 1.0f);
		lrg_mesh_renderer_component_set_size (mr, 40.0f, 0.0f, 40.0f);
		lrg_mesh_renderer_component_set_material (mr, G_OBJECT (matt));
		add (world, mr, 0.0f, 0.0f, 0.0f);
		add_sun (world, cases[i].intensity, cases[i].pitch, 20.0f);
		lrg_path_tracer_set_camera (pt, camera, NULL);
		lrg_path_tracer_add_world (pt, world);
		render (pt);
		image = real_time (world, camera, 64, 48);
		mean_rect (pt, LRG_PATH_TRACER_OUTPUT_RAW, 8, 8, 56, 40, a);
		mean_image (image, 8, 8, 56, 40, b);
		g_test_message ("sun %.1f from %.0f degrees, sky %.1f, ground %.1f: traced %.4f, real-time %.4f (%+.1f %%)",
		                (gdouble)cases[i].intensity, (gdouble)-cases[i].pitch, (gdouble)cases[i].sky,
		                (gdouble)cases[i].grey, a[1], b[1], (a[1] / b[1] - 1.0) * 100.0);
		g_assert_cmpfloat (fabs (a[1] / b[1] - 1.0), <, 0.04);
	}
}

/* Above intensity 1 the tracer goes on by the same rule. */
static void
test_bright_sun (void)
{
	gdouble m[2][4];
	guint   i;

	for (i = 0; i < 2; i++)
	{
		g_autoptr(LrgWorld3D)    world = lrg_world3d_new ();
		g_autoptr(LrgPathTracer) pt = new_tracer (8, 8, 16);

		add_ground (world, 0.8f);
		add_sun (world, i == 0 ? 1.0f : 1.5f, -90.0f, 0.0f);
		look (pt, 0.0f, 10.0f, 0.0f, 0.0f, 0.0f, 0.0f, 4.0f);
		lrg_path_tracer_add_world (pt, world);
		render (pt);
		mean_rect (pt, LRG_PATH_TRACER_OUTPUT_RAW, 0, 0, 8, 8, m[i]);
	}
	g_test_message ("a sun of 1.5 against 1: %.3f times", m[1][1] / m[0][1]);
	assert_near (m[1][1] / m[0][1], lin (1.5f), 0.02);
}

/* A valley with nearly everything in it. */
static LrgWorld3D *
new_valley (const gchar *dir)
{
	LrgWorld3D                 *world = lrg_world3d_new ();
	g_autoptr(LrgTerrainAsset)  asset = lrg_terrain_asset_new (16, 16.0f, 3, 3);
	g_autoptr(LrgEnvironment)   env = lrg_environment_new ();
	g_autoptr(LrgFoliageLayer)  trees = lrg_foliage_layer_new ("trees", LRG_FOLIAGE_KIND_MESH);
	g_autoptr(LrgFoliageLayer)  grass = lrg_foliage_layer_new ("grass", LRG_FOLIAGE_KIND_GRASS);
	g_autoptr(LrgSkinnedMesh)   flag = new_flag ();
	const gfloat                zenith[3] = { 0.12f, 0.25f, 0.55f };
	const gfloat                horizon[3] = { 0.55f, 0.62f, 0.70f };
	const gfloat                ground[3] = { 0.15f, 0.13f, 0.10f };
	const gfloat                haze[4] = { 0.75f, 0.80f, 0.86f, 1.0f };
	LrgFoliage                 *foliage;
	LrgFoliageInstance          in;
	guint                       nx;
	guint                       nz;
	guint                       x;
	guint                       z;
	guint                       i;

	/* 1. ground: hills around a river bed, sand by the water, grass above */
	while (lrg_terrain_asset_get_n_layers (asset) < 2)
		lrg_terrain_asset_add_layer (asset, "layer");
	lrg_terrain_layer_set_color (lrg_terrain_asset_get_layer (asset, 0), 0.76f, 0.66f, 0.48f, 1.0f);
	lrg_terrain_layer_set_color (lrg_terrain_asset_get_layer (asset, 1), 0.33f, 0.45f, 0.20f, 1.0f);
	lrg_terrain_asset_get_samples (asset, &nx, &nz);
	for (z = 0; z < nz; z++)
	{
		for (x = 0; x < nx; x++)
		{
			gfloat bed = fabsf ((gfloat)x - 24.0f - 4.0f * sinf ((gfloat)z * 0.15f));
			gfloat h = MIN (0.03f * bed * bed, 6.0f) + 0.3f * sinf ((gfloat)x * 0.7f) * cosf ((gfloat)z * 0.6f);
			gfloat w[2];

			lrg_terrain_asset_set_height (asset, x, z, h);
			w[1] = CLAMP ((h - 0.9f) / 0.6f, 0.0f, 1.0f);
			w[0] = 1.0f - w[1];
			lrg_terrain_asset_set_weights (asset, x, z, w, 2);
		}
	}

	/* 2. plants on it */
	foliage = lrg_terrain_asset_get_foliage (asset);
	lrg_foliage_layer_set_mesh (trees, "builtin:conifer");
	lrg_foliage_layer_set_size (trees, 2.0f, 5.0f);
	lrg_foliage_layer_set_fade (trees, 200.0f, 300.0f);
	lrg_foliage_layer_set_size (grass, 0.12f, 0.45f);
	lrg_foliage_layer_set_color (grass, 0.45f, 0.62f, 0.25f, 1.0f);
	lrg_foliage_layer_set_fade (grass, 60.0f, 80.0f);
	lrg_foliage_add_layer (foliage, trees);
	lrg_foliage_add_layer (foliage, grass);
	memset (&in, 0, sizeof in);
	in.up[1] = 1.0f;
	for (i = 0; i < 6000; i++)
	{
		gfloat u = fmodf ((gfloat)i * 0.7548777f, 1.0f);
		gfloat v = fmodf ((gfloat)i * 0.5698403f, 1.0f);
		gfloat h = 0.0f;

		in.position[0] = 1.0f + u * 46.0f;
		in.position[2] = 1.0f + v * 46.0f;
		if (!lrg_terrain_asset_sample_height (asset, in.position[0], in.position[2], &h) || h < 1.2f)
			continue;
		in.position[1] = h;
		in.yaw = u * 60.0f;
		in.scale = 0.7f + 0.6f * v;
		lrg_foliage_add_instance (foliage, i % 150 == 0 ? 0 : 1, &in);
	}
	add (world, lrg_terrain_component_new_with_asset (asset), 0.0f, 0.0f, 0.0f);

	/* 3. the river */
	{
		LrgWaterComponent *river = new_water (LRG_WATER_BODY_RIVER, 0.0f);
		LrgWaterBody      *body = lrg_water_component_get_body (river);
		LrgWaterWave       wave = { { 0.3f, 1.0f }, 0.03f, 1.6f, 1.0f, 0.3f };
		GrlColor           shallow = { 110, 170, 165, 255 };
		GrlColor           deep = { 20, 60, 70, 255 };
		GrlColor           foam = { 240, 248, 255, 255 };

		for (z = 0; z <= 48; z += 8)
			lrg_water_body_add_point (body, 24.0f + 4.0f * sinf ((gfloat)z * 0.15f), 0.55f, (gfloat)z, 9.0f);
		lrg_water_body_set_colors (body, &shallow, &deep, &foam);
		lrg_water_body_set_wave_count (body, 1);
		lrg_water_body_set_wave (body, 0, &wave);
		lrg_water_body_set_wave_scale (body, 1.0f);
		add (world, river, 0.0f, 0.0f, 0.0f);
	}

	/* 4. things: a crate with paint on it, a character, a flag, a sign, a
	 * fire */
	{
		LrgMeshRendererComponent *crate = lrg_mesh_renderer_component_new_primitive (LRG_PRIMITIVE_CUBE);
		LrgDecalComponent        *paint = lrg_decal_component_new ();
		LrgSkinnedModelComponent *sc = lrg_skinned_model_component_new ();
		LrgClothComponent        *cloth = lrg_cloth_component_new_flag (2.4f, 1.6f);
		g_autofree gchar         *sign = g_build_filename (dir, "sign.png", NULL);
		LrgBillboardComponent    *bc = lrg_billboard_component_new_with_texture_path (sign);
		g_autoptr(GError)         error = NULL;
		g_autoptr(LrgParticleAsset) fire = NULL;
		gfloat                    palette[32];

		lrg_mesh_renderer_component_set_size (crate, 2.0f, 2.0f, 2.0f);
		lrg_mesh_renderer_component_set_color (crate, 0.70f, 0.62f, 0.52f, 1.0f);
		add (world, crate, 19.0f, 1.6f, 33.0f);
		lrg_decal_component_set_size (paint, 3.0f, 3.0f, 3.0f);
		lrg_decal_set_color (lrg_decal_component_get_decal (paint), 0.75f, 0.10f, 0.08f, 0.9f);
		add (world, paint, 21.0f, 1.0f, 36.5f);
		lrg_math3d_identity (palette);
		lrg_math3d_identity (palette + 16);
		palette[16 + 12] = 0.6f;
		palette[16 + 13] = 1.4f;
		lrg_skinned_model_component_set_skinned_mesh (sc, flag);
		lrg_skinned_model_component_set_palette (sc, palette, 2);
		add (world, sc, 27.5f, 0.6f, 33.0f);
		lrg_cloth_component_set_color (cloth, 0.10f, 0.25f, 0.70f, 1.0f);
		lrg_cloth_component_set_wind (cloth, 1.0f, 0.0f, 3.0f);
		add (world, cloth, 16.0f, 5.5f, 31.0f);
		lrg_billboard_component_set_size (bc, 1.5f, 1.5f);
		add (world, bc, 30.0f, 3.0f, 32.0f);
		fire = lrg_particle_asset_new_from_data (
			"name: fire\n"
			"emitters:\n"
			"- name: flames\n"
			"  max-particles: 200\n"
			"  renderer:\n"
			"    kind: billboard\n"
			"    blend: additive\n"
			"  modules:\n"
			"  - type: spawn-rate\n"
			"    rate: 60\n"
			"  - type: shape\n"
			"    shape: cone\n"
			"    angle: 12\n"
			"  - type: velocity\n"
			"    speed: 1.5\n"
			"  - type: lifetime\n"
			"    lifetime: 1.2\n"
			"  - type: size\n"
			"    size: 0.7\n"
			"  - type: color\n"
			"    color: '#ff8030a0'\n", -1, "fire", &error);
		g_assert_no_error (error);
		add (world, lrg_particle_component_new_with_asset (fire), 23.0f, 1.0f, 30.0f);
	}

	/* 5. light and air */
	lrg_environment_set_sky_source (env, LRG_ENVIRONMENT_SKY_GRADIENT);
	lrg_environment_set_gradient (env, zenith, horizon, ground);
	lrg_environment_set_fog (env, TRUE, LRG_FOG_TYPE_EXPONENTIAL, haze, 0.008f, 0.0f, 0.0f);
	lrg_world3d_set_environment (world, env);
	add_sun (world, 1.0f, -40.0f, 50.0f);
	for (i = 0; i < 90; i++)
		lrg_world3d_step (world, 1.0f / 60.0f);
	return world;
}

static void
test_valley (void)
{
	g_autofree gchar          *dir = NULL;
	g_autofree gchar          *file = NULL;
	g_autoptr(LrgWorld3D)      world = NULL;
	g_autoptr(LrgPathTracer)   pt = NULL;
	g_autoptr(LrgCamera3D)     camera = new_camera (23.0f, 5.0f, 47.0f, 23.0f, 2.0f, 30.0f);
	g_autoptr(GrlImage)        image = NULL;
	gdouble                    a[4];
	gdouble                    b[4];
	gdouble                    ga;
	gdouble                    gb;
	const guint                w = 480;
	const guint                h = 270;

	if (no_window ())
		return;
	dir = g_dir_make_tmp ("lrg-pt-world-XXXXXX", NULL);
	file = g_build_filename (dir, "sign.png", NULL);
	write_png (file, 230, 200, 40);
	world = new_valley (dir);
	pt = new_tracer (w, h, g_getenv ("LRG_TEST_PATH_TRACER_SHOT") != NULL ? 128 : 16);
	g_object_set (lrg_path_tracer_get_settings (pt), "denoise", TRUE, "denoiser", LRG_PATH_TRACER_DENOISER_FINE, "threads", 0u,
	              NULL);
	lrg_path_tracer_set_camera (pt, camera, NULL);
	g_assert_cmpuint (lrg_path_tracer_add_world (pt, world), >, 30);
	assert_complete (pt);
	image = real_time (world, camera, w, h);
	render (pt);
	save_pair (pt, image, "valley");
	mean_rect (pt, LRG_PATH_TRACER_OUTPUT_RAW, 0, 0, w, h, a);
	mean_image (image, 0, 0, w, h, b);
	ga = 0.2126 * a[0] + 0.7152 * a[1] + 0.0722 * a[2];
	gb = 0.2126 * b[0] + 0.7152 * b[1] + 0.0722 * b[2];
	g_test_message ("valley: traced %.4f, real-time %.4f in %.1f s", ga, gb, lrg_path_tracer_get_render_time (pt));
	{
		Shot  s = { FALSE, FALSE, NULL, 0 };
		guint i;

		g_object_set (lrg_path_tracer_get_settings (pt), "samples", 1u, NULL);
		lrg_path_tracer_set_keep_assets (pt, TRUE);
		for (i = 0; i < 2; i++)
		{
			s.done = FALSE;
			lrg_path_tracer_capture_async (pt, world, camera, NULL, on_shot, &s);
			while (!s.done)
				g_main_context_iteration (NULL, TRUE);
			g_assert_no_error (s.error);
			g_test_message ("valley: picture %u held the game for %.1f ms", i + 1u,
			                lrg_path_tracer_get_snapshot_time (pt) * 1000.0);
		}
	}
	/* shadows, bounced light and water differ; the exposure does not */
	g_assert_cmpfloat (fabs (ga / gb - 1.0), <, 0.25);
	g_remove (file);
	g_rmdir (dir);
}

/* A picture the game sets itself wins over the file its slot names, also
 * where files are kept: in photo mode. */
static void
test_runtime_texture (void)
{
	g_autofree gchar             *dir = NULL;
	g_autofree gchar             *file = NULL;
	g_autoptr(LrgWorld3D)         world = NULL;
	g_autoptr(LrgPathTracer)      pt = NULL;
	g_autoptr(LrgMaterial)        mat = NULL;
	g_autoptr(LrgAssetManager)    assets = NULL;
	g_autoptr(GrlImage)           image = NULL;
	g_autoptr(GrlTexture)         texture = NULL;
	LrgMeshRendererComponent     *cube;
	LrgBillboardComponent        *sign;
	guint8                        blue[4] = { 0, 0, 255, 255 };
	gfloat                        px[4];
	guint                         pass;

	if (!gpu_ready)
	{
		g_test_skip ("needs the isolated display of build-aux/xrun.sh");
		return;
	}
	dir = g_dir_make_tmp ("lrg-pt-world-XXXXXX", NULL);
	file = g_build_filename (dir, "sign.png", NULL);
	write_png (file, 255, 0, 0);
	image = grl_image_new_from_pixels (1, 1, GRL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8, blue);
	texture = grl_texture_new_from_image (image);

	world = lrg_world3d_new ();
	mat = lrg_material_new ();
	lrg_material_set_shading_model (mat, LRG_SHADING_MODEL_UNLIT);
	lrg_material_set_texture_ref (mat, LRG_MATERIAL_SLOT_ALBEDO, file);
	cube = lrg_mesh_renderer_component_new_primitive (LRG_PRIMITIVE_CUBE);
	lrg_mesh_renderer_component_set_material (cube, G_OBJECT (mat));
	add (world, cube, -1.0f, 0.0f, 0.0f);
	assets = lrg_asset_manager_new ();
	lrg_asset_manager_add_search_path (assets, dir);
	sign = lrg_billboard_component_new_with_texture_path ("sign.png");
	g_object_set (sign, "asset-manager", assets, NULL);
	add (world, sign, 1.0f, 0.0f, 0.0f);

	pt = new_tracer (64, 64, 1);
	lrg_path_tracer_set_keep_assets (pt, TRUE);
	look (pt, 0.0f, 0.0f, 10.0f, 0.0f, 0.0f, 0.0f, 4.0f);
	for (pass = 0; pass < 2; pass++)
	{
		gint red = pass == 0 ? 0 : 2;

		if (pass == 1)
		{
			lrg_material_set_texture (mat, LRG_MATERIAL_SLOT_ALBEDO, texture);
			lrg_billboard_component_set_texture (sign, texture);
		}
		lrg_path_tracer_clear (pt);
		g_assert_cmpuint (lrg_path_tracer_add_world (pt, world), ==, 2);
		render (pt);
		/* the right halves: the left ones of the file are clear */
		pixel (pt, LRG_PATH_TRACER_OUTPUT_RAW, 20, 32, px);
		assert_near (px[red], 1.0, 0.01);
		assert_near (px[2 - red], 0.0, 0.01);
		pixel (pt, LRG_PATH_TRACER_OUTPUT_RAW, 52, 32, px);
		assert_near (px[red], 1.0, 0.01);
		assert_near (px[2 - red], 0.0, 0.01);
	}
	g_unlink (file);
	g_rmdir (dir);
}

static gboolean
gpu_init (void)
{
	/* never open a window on a developer's session: only on the isolated
	 * display of build-aux/xrun.sh, which has no Wayland one */
	if (g_getenv ("DISPLAY") == NULL || g_getenv ("WAYLAND_DISPLAY") != NULL)
		return FALSE;
	SetTraceLogLevel (LOG_WARNING);
	SetConfigFlags (FLAG_WINDOW_HIDDEN);
	InitWindow (64, 64, "test-path-tracer-world");
	return IsWindowReady ();
}

int
main (int   argc,
      char *argv[])
{
	gint result;

	g_test_init (&argc, &argv, NULL);
	gpu_ready = gpu_init ();

	g_test_add_func ("/path-tracer-world/terrain", test_terrain);
	g_test_add_func ("/path-tracer-world/foliage", test_foliage);
	g_test_add_func ("/path-tracer-world/foliage-cards", test_foliage_cards);
	g_test_add_func ("/path-tracer-world/character", test_character);
	g_test_add_func ("/path-tracer-world/cloth", test_cloth);
	g_test_add_func ("/path-tracer-world/billboard", test_billboard);
	g_test_add_func ("/path-tracer-world/particles", test_particles);
	g_test_add_func ("/path-tracer-world/mesh-particles", test_mesh_particles);
	g_test_add_func ("/path-tracer-world/dark-and-trailing", test_dark_and_trailing);
	g_test_add_func ("/path-tracer-world/pieces", test_pieces);
	g_test_add_func ("/path-tracer-world/rubble", test_rubble);
	g_test_add_func ("/path-tracer-world/gltf-covered", test_gltf_covered);
	g_test_add_func ("/path-tracer-world/gltf-parts", test_gltf_parts);
	g_test_add_func ("/path-tracer-world/replaced", test_replaced);
	g_test_add_func ("/path-tracer-world/bent", test_bent);
	g_test_add_func ("/path-tracer-world/voxels", test_voxels);
	g_test_add_func ("/path-tracer-world/voxel-model", test_voxel_model);
	g_test_add_func ("/path-tracer-world/tilemap", test_tilemap);
	g_test_add_func ("/path-tracer-world/own-component", test_own_component);
	g_test_add_func ("/path-tracer-world/hidden", test_hidden);
	g_test_add_func ("/path-tracer-world/decals", test_decals);
	g_test_add_func ("/path-tracer-world/decal-maps", test_decal_maps);
	g_test_add_func ("/path-tracer-world/fog", test_fog);
	g_test_add_func ("/path-tracer-world/volumetric", test_volumetric);
	g_test_add_func ("/path-tracer-world/waters", test_waters);
	g_test_add_func ("/path-tracer-world/water-layers", test_water_layers);
	g_test_add_func ("/path-tracer-world/sky-painted", test_sky_painted);
	g_test_add_func ("/path-tracer-world/river-waves", test_river_waves);
	g_test_add_func ("/path-tracer-world/under-river", test_under_river);
	g_test_add_func ("/path-tracer-world/keep-assets", test_keep_assets);
	g_test_add_func ("/path-tracer-world/keep-shared-texture", test_keep_shared_texture);
	g_test_add_func ("/path-tracer-world/keep-terrain-changes", test_keep_terrain_changes);
	g_test_add_func ("/path-tracer-world/keep-sculpted", test_keep_sculpted);
	g_test_add_func ("/path-tracer-world/capture", test_capture);
	g_test_add_func ("/path-tracer-world/capture-lens", test_capture_lens);
	g_test_add_func ("/path-tracer-world/many-sparks", test_many_sparks);
	g_test_add_func ("/path-tracer-world/photo-mode", test_photo_mode);
	g_test_add_func ("/path-tracer-world/bright-sun", test_bright_sun);
	g_test_add_func ("/path-tracer-world/gpu/brightness", test_brightness);
	g_test_add_func ("/path-tracer-world/gpu/models", test_models);
	g_test_add_func ("/path-tracer-world/gpu/runtime-texture", test_runtime_texture);
	g_test_add_func ("/path-tracer-world/gpu/clip-and-tiles", test_clip_and_tiles);
	g_test_add_func ("/path-tracer-world/gpu/valley", test_valley);

	result = g_test_run ();
	if (gpu_ready)
		CloseWindow ();
	return result;
}
