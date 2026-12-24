/* test-voxel-wetness.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Rain on voxel surfaces and blocks that shine (0.36).  Without a window:
 * the settings and their clamps, soaking, filling and drying, the map of
 * open columns (roofs, slabs, posts, plants, water, edits, unloading, far
 * and negative places) and the marks of the mesher.  With one: stone in the
 * open gets darker, stone under a roof stays the same to the pixel, puddles
 * mirror the sky, a lamp shines when it is on and only then, and a renderer
 * without any of it draws what it always drew.
 */

#include <math.h>
#include <string.h>
#include <glib/gstdio.h>
#include <libregnum.h>
#include <raylib.h>
#include <rlgl.h>

#define TARGET (128)

static gboolean graphics = FALSE;

#define SKIP_WITHOUT_GL() \
	do { \
		if (!graphics) \
		{ \
			g_test_skip ("Graphics context not available"); \
			return; \
		} \
	} while (0)

typedef struct
{
	LrgVoxelWorld *world;
	guint16        stone;
	guint16        lamp;    /* emits while bit 0 of its state is set */
	guint16        slab;
	guint16        post;
	guint16        plant;
	guint16        water;
	gchar         *dir;     /* the atlas, 4 x 1 tiles */
	gchar         *path;
} Scene;

static void
fill (Scene   *s,
      gint     x0,
      gint     y0,
      gint     z0,
      gint     x1,
      gint     y1,
      gint     z1,
      guint16  id)
{
	gint x;
	gint y;
	gint z;

	for (z = z0; z <= z1; z++)
		for (y = y0; y <= y1; y++)
			for (x = x0; x <= x1; x++)
				lrg_voxel_world_set_voxel (s->world, x, y, z, id);
}

static void
scene_init (Scene *s)
{
	LrgVoxelBlockRegistry *reg;
	LrgVoxelFluidParams    fluid;
	LrgVoxelBox            box;
	Image                  img;

	s->world = lrg_voxel_world_new ();
	reg = lrg_voxel_world_get_registry (s->world);
	s->stone = lrg_voxel_block_registry_add (reg, "stone", NULL);
	s->lamp = lrg_voxel_block_registry_add (reg, "lamp", NULL);
	s->slab = lrg_voxel_block_registry_add (reg, "slab", NULL);
	s->post = lrg_voxel_block_registry_add (reg, "post", NULL);
	s->plant = lrg_voxel_block_registry_add (reg, "plant", NULL);
	s->water = lrg_voxel_block_registry_add (reg, "water", NULL);

	/* flat tiles, so that every change in a picture is the shader's */
	img = GenImageColor (64, 16, (Color) { 150, 150, 150, 255 });
	ImageDrawRectangle (&img, 16, 0, 16, 16, (Color) { 250, 240, 200, 255 });
	s->dir = g_dir_make_tmp ("lrg-wet-XXXXXX", NULL);
	s->path = g_build_filename (s->dir, "atlas.png", NULL);
	g_assert_true (ExportImage (img, s->path));
	UnloadImage (img);
	lrg_voxel_block_registry_set_atlas (reg, s->path, 4, 1);
	{
		gint f;

		for (f = 0; f < 6; f++)
		{
			lrg_voxel_block_registry_set_tile (reg, s->stone, (LrgVoxelFace) f, 0);
			lrg_voxel_block_registry_set_tile (reg, s->lamp, (LrgVoxelFace) f, 1);
		}
	}
	lrg_voxel_block_registry_set_emission (reg, s->lamp, 15);
	lrg_voxel_block_registry_set_emission_state (reg, s->lamp, 1, 1);

	memset (&box, 0, sizeof (box));
	box.tile = LRG_VOXEL_BOX_NO_TILE;
	box.max[0] = box.max[2] = 1.0f;
	box.max[1] = 0.5f;
	lrg_voxel_block_registry_set_boxes (reg, s->slab, &box, 1);
	box.min[0] = box.min[2] = 0.4f;
	box.max[0] = box.max[2] = 0.6f;
	box.max[1] = 1.0f;
	lrg_voxel_block_registry_set_boxes (reg, s->post, &box, 1);
	lrg_voxel_block_registry_set_shape (reg, s->plant, LRG_VOXEL_SHAPE_CROSS);
	lrg_voxel_block_registry_set_collidable (reg, s->plant, FALSE);
	lrg_voxel_fluid_params_init (&fluid);
	lrg_voxel_block_registry_set_render_mode (reg, s->water, LRG_VOXEL_RENDER_LIQUID);
	lrg_voxel_block_registry_set_collidable (reg, s->water, FALSE);
	lrg_voxel_block_registry_set_fluid (reg, s->water, &fluid);
}

static void
scene_clear (Scene *s)
{
	g_clear_object (&s->world);
	g_remove (s->path);
	g_rmdir (s->dir);
	g_free (s->path);
	g_free (s->dir);
}

/* ==========================================================================
 * Without a window
 * ========================================================================== */

static void
test_settings (void)
{
	Scene s;
	g_autoptr(LrgVoxelWetness) wet = NULL;
	gfloat a = -1.0f;
	gfloat b = -1.0f;
	gfloat c = -1.0f;

	scene_init (&s);
	wet = lrg_voxel_wetness_new (s.world);
	g_assert_true (lrg_voxel_wetness_get_world (wet) == s.world);
	lrg_voxel_wetness_get_state (wet, &a, &b, &c);
	g_assert_cmpfloat (a + b + c, ==, 0.0f);
	g_assert_true (lrg_voxel_wetness_get_ripples (wet));
	g_assert_true (lrg_voxel_wetness_get_reflections (wet));
	lrg_voxel_wetness_set_ripples (wet, FALSE);
	lrg_voxel_wetness_set_reflections (wet, FALSE);
	g_assert_false (lrg_voxel_wetness_get_ripples (wet));
	g_assert_false (lrg_voxel_wetness_get_reflections (wet));

	/* clamped, and what is no number is dry */
	lrg_voxel_wetness_set_state (wet, 3.0f, -1.0f, NAN);
	lrg_voxel_wetness_get_state (wet, &a, &b, &c);
	g_assert_cmpfloat (a, ==, 1.0f);
	g_assert_cmpfloat (b, ==, 0.0f);
	g_assert_cmpfloat (c, ==, 0.0f);

	g_assert_false (lrg_voxel_wetness_get_block (wet, s.stone, &a, &b));
	lrg_voxel_wetness_set_block (wet, s.stone, 0.5f, 7.0f);
	g_assert_true (lrg_voxel_wetness_get_block (wet, s.stone, &a, &b));
	g_assert_cmpfloat (a, ==, 0.5f);
	g_assert_cmpfloat (b, ==, 1.0f);
	lrg_voxel_wetness_set_block (wet, s.stone, 0.0f, 0.0f);
	g_assert_false (lrg_voxel_wetness_get_block (wet, s.stone, NULL, NULL));
	lrg_voxel_wetness_set_block (wet, s.stone, 1.0f, 1.0f);
	lrg_voxel_wetness_clear_blocks (wet);
	g_assert_false (lrg_voxel_wetness_get_block (wet, s.stone, NULL, NULL));
	scene_clear (&s);
}

static void
test_weather (void)
{
	Scene s;
	g_autoptr(LrgVoxelWetness) wet = NULL;
	gfloat a;
	gfloat b;
	guint i;

	scene_init (&s);
	wet = lrg_voxel_wetness_new (s.world);
	lrg_voxel_wetness_set_times (wet, 10.0f, 40.0f, 100.0f);

	/* 1. ten seconds of downpour wet the ground, not the puddles */
	for (i = 0; i < 100; i++)
		lrg_voxel_wetness_advance (wet, 1.0f, 0.1f);
	lrg_voxel_wetness_get_state (wet, &a, &b, NULL);
	g_assert_cmpfloat (a, >, 0.98f);
	g_assert_cmpfloat (b, >, 0.2f);
	g_assert_cmpfloat (b, <, 0.3f);
	/* 2. half a minute more fills them */
	for (i = 0; i < 320; i++)
		lrg_voxel_wetness_advance (wet, 1.0f, 0.1f);
	lrg_voxel_wetness_get_state (wet, &a, &b, NULL);
	g_assert_cmpfloat (a, ==, 1.0f);
	g_assert_cmpfloat (b, ==, 1.0f);
	/* 3. a pause holds everything, and so does nonsense */
	lrg_voxel_wetness_advance (wet, 0.0f, 0.0f);
	lrg_voxel_wetness_advance (wet, 0.0f, -5.0f);
	lrg_voxel_wetness_advance (wet, NAN, NAN);
	lrg_voxel_wetness_get_state (wet, &a, &b, NULL);
	g_assert_cmpfloat (a, ==, 1.0f);
	g_assert_cmpfloat (b, ==, 1.0f);
	/* 4. it dries slowly, the puddles last */
	for (i = 0; i < 500; i++)
		lrg_voxel_wetness_advance (wet, 0.0f, 0.1f);
	lrg_voxel_wetness_get_state (wet, &a, &b, NULL);
	g_assert_cmpfloat_with_epsilon (a, 0.5f, 0.02f);
	g_assert_cmpfloat (b, >, a);
	for (i = 0; i < 1100; i++)
		lrg_voxel_wetness_advance (wet, 0.0f, 0.1f);
	lrg_voxel_wetness_get_state (wet, &a, &b, NULL);
	g_assert_cmpfloat (a, ==, 0.0f);
	g_assert_cmpfloat (b, ==, 0.0f);
	/* 5. a drizzle wets and leaves the puddles half empty for good */
	for (i = 0; i < 20000; i++)
		lrg_voxel_wetness_advance (wet, 0.25f, 0.1f);
	lrg_voxel_wetness_get_state (wet, &a, &b, NULL);
	g_assert_cmpfloat (a, ==, 1.0f);
	g_assert_cmpfloat_with_epsilon (b, 0.5f, 0.01f);
	scene_clear (&s);
}

/* the height rain falls to at (@x, @z), the map settled first */
static gfloat
cover (LrgVoxelWetness *wet,
       gdouble          ex,
       gdouble          ey,
       gdouble          ez,
       gint             x,
       gint             z)
{
	gfloat h = NAN;
	guint  i;

	for (i = 0; i < 200 && lrg_voxel_wetness_update (wet, ex, ey, ez) > 0; i++)
		;
	g_assert_cmpuint (i, <, 200);
	g_assert_true (lrg_voxel_wetness_get_cover (wet, x, z, &h));
	return h;
}

static void
test_cover (void)
{
	Scene s;
	g_autoptr(LrgVoxelWetness) wet = NULL;

	scene_init (&s);
	fill (&s, -20, -1, -20, 20, -1, 20, s.stone);
	fill (&s, -3, 6, -3, 3, 6, 3, s.stone);
	lrg_voxel_world_set_voxel (s.world, 10, 0, 10, s.slab);
	lrg_voxel_world_set_voxel (s.world, 11, 0, 10, s.post);
	lrg_voxel_world_set_voxel (s.world, 12, 0, 10, s.plant);
	lrg_voxel_world_set_voxel (s.world, 13, 0, 10, s.water);
	wet = lrg_voxel_wetness_new (s.world);

	/* a dry world needs no map */
	g_assert_cmpuint (lrg_voxel_wetness_update (wet, 0.0, 1.0, 0.0), ==, 0);
	g_assert_false (lrg_voxel_wetness_get_cover (wet, 0, 0, NULL));
	lrg_voxel_wetness_set_state (wet, 1.0f, 1.0f, 1.0f);

	/* a budget of two chunk columns an update, the eye's own first */
	g_assert_cmpuint (lrg_voxel_wetness_update (wet, 0.0, 1.0, 0.0), ==, 62);
	g_assert_true (lrg_voxel_wetness_get_cover (wet, 5, 5, NULL));
	lrg_voxel_wetness_set_budget (wet, 10);
	g_assert_cmpuint (lrg_voxel_wetness_update (wet, 0.0, 1.0, 0.0), ==, 52);

	g_assert_cmpfloat (cover (wet, 0.0, 1.0, 0.0, 8, 8), ==, 0.0f);
	g_assert_cmpfloat (cover (wet, 0.0, 1.0, 0.0, 0, 0), ==, 7.0f);
	g_assert_cmpfloat (cover (wet, 0.0, 1.0, 0.0, -3, -3), ==, 7.0f);
	g_assert_cmpfloat (cover (wet, 0.0, 1.0, 0.0, -4, -3), ==, 0.0f);
	/* half a block, no post, no plant, the water */
	g_assert_cmpfloat (cover (wet, 0.0, 1.0, 0.0, 10, 10), ==, 0.5f);
	g_assert_cmpfloat (cover (wet, 0.0, 1.0, 0.0, 11, 10), ==, 0.0f);
	g_assert_cmpfloat (cover (wet, 0.0, 1.0, 0.0, 12, 10), ==, 0.0f);
	g_assert_cmpfloat (cover (wet, 0.0, 1.0, 0.0, 13, 10), ==, 1.0f);
	/* nothing there */
	g_assert_cmpfloat (cover (wet, 0.0, 1.0, 0.0, 40, 40), <, -1.0e5f);

	/* a hole in the roof lets it in; a new roof keeps it out */
	lrg_voxel_world_set_voxel (s.world, 0, 6, 0, LRG_VOXEL_AIR);
	g_assert_false (lrg_voxel_wetness_get_cover (wet, 0, 0, NULL));
	g_assert_cmpfloat (cover (wet, 0.0, 1.0, 0.0, 0, 0), ==, 0.0f);
	lrg_voxel_world_set_voxel (s.world, 8, 40, 8, s.stone);
	g_assert_cmpfloat (cover (wet, 0.0, 1.0, 0.0, 8, 8), ==, 41.0f);

	/* far away and back: the wrapped map holds the right columns */
	fill (&s, 256, 9, 0, 260, 9, 4, s.stone);
	g_assert_cmpfloat (cover (wet, 258.0, 1.0, 2.0, 258, 2), ==, 10.0f);
	g_assert_false (lrg_voxel_wetness_get_cover (wet, 2, 2, NULL));
	g_assert_cmpfloat (cover (wet, 0.0, 1.0, 0.0, 2, 2), ==, 7.0f);
	/* a million out, and places that are none */
	fill (&s, 1000000, 3, -1000000, 1000001, 3, -999999, s.stone);
	g_assert_cmpfloat (cover (wet, 1000000.0, 1.0, -1000000.0, 1000000, -1000000), ==, 4.0f);
	g_assert_cmpuint (lrg_voxel_wetness_update (wet, NAN, 0.0, 0.0), ==, 0);
	g_assert_cmpuint (lrg_voxel_wetness_update (wet, 1.0e300, 0.0, 0.0), ==, 0);
	scene_clear (&s);
}

/* the highest layer of the meshes of chunk 0 */
static gfloat
top_layer (LrgVoxelRenderer *r)
{
	LrgVoxelMeshData *mesh = NULL;
	const gfloat     *layers;
	gfloat            most = 0.0f;
	guint             n = 0;
	guint             i;

	g_assert_true (lrg_voxel_renderer_get_chunk_mesh (r, 0, 0, 0, &mesh, NULL));
	layers = lrg_voxel_mesh_data_get_layers (mesh, &n);
	g_assert_nonnull (layers);
	for (i = 0; i < n; i++)
		most = MAX (most, layers[i]);
	return most;
}

static void
test_glow_marks (void)
{
	Scene s;
	g_autoptr(LrgVoxelRenderer) r = NULL;

	scene_init (&s);
	lrg_voxel_world_set_voxel (s.world, 2, 2, 2, s.stone);
	lrg_voxel_world_set_voxel (s.world, 4, 2, 2, s.lamp);
	r = lrg_voxel_renderer_new (s.world);
	lrg_voxel_renderer_set_texture_array (r, TRUE);
	lrg_voxel_renderer_update (r, 0, 0, 0);
	g_assert_cmpfloat (lrg_voxel_renderer_get_glow (r), ==, 0.0f);
	g_assert_cmpfloat (top_layer (r), ==, 1.0f);
	/* (the mesher's own switch, which the renderer's glow turns on) */
	g_assert_false (lrg_voxel_mesher_get_glow (lrg_voxel_renderer_get_mesher (r)));
	lrg_voxel_mesher_set_glow (lrg_voxel_renderer_get_mesher (r), TRUE);
	g_assert_true (lrg_voxel_mesher_get_glow (lrg_voxel_renderer_get_mesher (r)));
	lrg_voxel_mesher_set_glow (lrg_voxel_renderer_get_mesher (r), FALSE);

	/* a lamp that is off carries no mark */
	lrg_voxel_renderer_set_glow (r, 3.0f);
	g_assert_cmpfloat (lrg_voxel_renderer_get_glow (r), ==, 3.0f);
	lrg_voxel_renderer_update (r, 0, 0, 0);
	g_assert_cmpfloat (top_layer (r), ==, 1.0f);
	/* one that is on does, on the main thread and on workers */
	lrg_voxel_world_set_state (s.world, 4, 2, 2, 1);
	lrg_voxel_renderer_update (r, 0, 0, 0);
	g_assert_cmpfloat (top_layer (r), ==, 3.0f * LRG_VOXEL_GLOW_LAYER + 1.0f);
	lrg_voxel_block_registry_set_emission (lrg_voxel_world_get_registry (s.world), s.lamp, 4);
	lrg_voxel_renderer_set_mesh_workers (r, 1);
	lrg_voxel_renderer_remesh_all (r);
	while (!lrg_voxel_renderer_is_meshing_idle (r))
	{
		lrg_voxel_renderer_update (r, 0, 0, 0);
		g_usleep (1000);
	}
	g_assert_cmpfloat (top_layer (r), ==, LRG_VOXEL_GLOW_LAYER + 1.0f);
	lrg_voxel_renderer_set_glow (r, NAN);
	g_assert_cmpfloat (lrg_voxel_renderer_get_glow (r), ==, 0.0f);
	scene_clear (&s);
}

/* ==========================================================================
 * With a window
 * ========================================================================== */

/* the world from above and a little to the side, lit from the sky */
static Image
picture (LrgVoxelRenderer *r,
         LrgLightSet      *lights,
         gdouble           ox,
         gdouble           oz)
{
	RenderTexture2D target = LoadRenderTexture (TARGET, TARGET);
	Camera3D        cam;
	Image           img;

	memset (&cam, 0, sizeof (cam));
	cam.position = (Vector3) { 0.5f, 14.0f, 8.5f };
	cam.target = (Vector3) { 0.5f, 0.0f, 0.5f };
	cam.up = (Vector3) { 0.0f, 1.0f, 0.0f };
	cam.fovy = 60.0f;
	cam.projection = CAMERA_PERSPECTIVE;
	lrg_voxel_renderer_set_origin (r, ox, 0.0, oz);
	lrg_light_set_set_origin (lights, ox, 0.0, oz);
	BeginDrawing ();
	BeginTextureMode (target);
	ClearBackground (BLACK);
	lrg_light_set_apply (lights, ox + 0.5, 14.0, oz + 8.5);
	BeginMode3D (cam);
	lrg_voxel_renderer_draw (r);
	EndMode3D ();
	EndTextureMode ();
	EndDrawing ();
	img = LoadImageFromTexture (target.texture);
	ImageFormat (&img, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8);
	ImageFlipVertical (&img);
	UnloadRenderTexture (target);
	return img;
}

/* the mean brightness of the pixels of a square around (@x, @y) */
static gdouble
mean (Image img,
      gint  x,
      gint  y,
      gint  half)
{
	gdouble sum = 0.0;
	gint    i;
	gint    j;

	for (j = y - half; j <= y + half; j++)
		for (i = x - half; i <= x + half; i++)
		{
			Color c = GetImageColor (img, i, j);

			sum += (c.r + c.g + c.b) / 3.0;
		}
	return sum / ((2 * half + 1) * (2 * half + 1));
}

static gboolean
same (Image a,
      Image b)
{
	return memcmp (a.data, b.data, (gsize) TARGET * TARGET * 4) == 0;
}

static LrgLightSet *
day (void)
{
	LrgLightSet *lights = lrg_light_set_new ();
	GrlColor     ambient = { 200, 200, 200, 255 };

	lrg_light_set_set_ambient (lights, &ambient);
	return lights;
}

static void
settle (LrgVoxelRenderer *r,
        LrgVoxelWetness  *wet,
        gdouble           x,
        gdouble           z)
{
	lrg_voxel_renderer_update_d (r, x, 1.0, z);
	while (wet != NULL && lrg_voxel_wetness_update (wet, x, 1.0, z) > 0)
		;
}

static void
test_gpu_wet (void)
{
	Scene s;
	g_autoptr(LrgLightSet)      lights = NULL;
	g_autoptr(LrgVoxelRenderer) r = NULL;
	g_autoptr(LrgVoxelWetness)  wet = NULL;
	const GrlColor blue = { 40, 80, 255, 255 };
	Image dry;
	Image img;
	gdouble before;

	SKIP_WITHOUT_GL ();
	lights = day ();
	if (lrg_light_set_get_shader (lights) == NULL)
	{
		g_test_skip ("the lit shader does not compile here");
		return;
	}
	scene_init (&s);
	fill (&s, -16, -1, -16, 15, -1, 15, s.stone);
	r = lrg_voxel_renderer_new (s.world);
	lrg_voxel_renderer_set_mesh_budget (r, 100);
	lrg_voxel_renderer_set_texture_array (r, TRUE);
	lrg_voxel_renderer_set_shader (r, lrg_light_set_get_shader (lights));
	settle (r, NULL, 0.0, 0.0);
	dry = picture (r, lights, 0.0, 0.0);
	before = mean (dry, 64, 64, 20);
	g_assert_cmpfloat (before, >, 80.0);

	/* 1. a dry wetness changes nothing, to the pixel; nor does rain on
	 * blocks that take none */
	wet = lrg_voxel_wetness_new (s.world);
	lrg_voxel_renderer_set_wetness (r, wet);
	g_assert_true (lrg_voxel_renderer_get_wetness (r) == wet);
	img = picture (r, lights, 0.0, 0.0);
	g_assert_true (same (dry, img));
	UnloadImage (img);
	lrg_voxel_wetness_set_state (wet, 1.0f, 1.0f, 0.0f);
	settle (r, wet, 0.0, 0.0);
	img = picture (r, lights, 0.0, 0.0);
	g_assert_true (same (dry, img));
	UnloadImage (img);

	/* 2. stone gets darker */
	lrg_voxel_wetness_set_block (wet, s.stone, 1.0f, 0.0f);
	img = picture (r, lights, 0.0, 0.0);
	g_assert_cmpfloat (mean (img, 64, 64, 20), <, before * 0.80);
	g_assert_cmpfloat (mean (img, 64, 64, 20), >, before * 0.45);
	UnloadImage (img);

	/* 3. halfway dry, it is in between */
	lrg_voxel_wetness_set_state (wet, 0.5f, 0.0f, 0.0f);
	img = picture (r, lights, 0.0, 0.0);
	g_assert_cmpfloat (mean (img, 64, 64, 20), <, before * 0.97);
	g_assert_cmpfloat (mean (img, 64, 64, 20), >, before * 0.70);
	UnloadImage (img);

	/* 4. puddles show the sky: some of the ground turns blue */
	lrg_voxel_wetness_set_sky (wet, &blue, &blue);
	lrg_voxel_wetness_set_block (wet, s.stone, 1.0f, 1.0f);
	lrg_voxel_wetness_set_state (wet, 1.0f, 0.9f, 0.0f);
	img = picture (r, lights, 0.0, 0.0);
	{
		guint bluish = 0;
		gint  x;
		gint  y;

		for (y = 0; y < TARGET; y++)
			for (x = 0; x < TARGET; x++)
			{
				Color c = GetImageColor (img, x, y);

				bluish += (c.b > c.r + 12) ? 1 : 0;
			}
		g_test_message ("%u bluish pixels", bluish);
		g_assert_cmpuint (bluish, >, 500);
		g_assert_cmpuint (bluish, <, TARGET * TARGET * 9 / 10);
	}
	UnloadImage (img);

	/* 5. off again, everything is as it was */
	lrg_voxel_renderer_set_wetness (r, NULL);
	img = picture (r, lights, 0.0, 0.0);
	g_assert_true (same (dry, img));
	UnloadImage (img);
	UnloadImage (dry);
	lrg_voxel_renderer_release_gpu (r);
	scene_clear (&s);
}

/* test_gpu_shelter:
 * A roof of glass (which is drawn, but stops no light here) or stone: the
 * picture is taken from below the roof's height, so only the floor differs.
 * The half of the floor under it stays dry to the pixel. */
static void
test_gpu_shelter (void)
{
	const gdouble at[2] = { 0.0, 4096.0 * 32.0 };
	guint i;

	SKIP_WITHOUT_GL ();
	/* near the origin, and where a float has no fractions of a block left */
	for (i = 0; i < G_N_ELEMENTS (at); i++)
	{
		g_autoptr(LrgLightSet)      lights = day ();
		g_autoptr(LrgVoxelRenderer) r = NULL;
		g_autoptr(LrgVoxelWetness)  wet = NULL;
		Scene s;
		gint  o = (gint) at[i];
		Image dry;
		Image img;
		gint  x;
		gint  y;

		if (lrg_light_set_get_shader (lights) == NULL)
			return;
		scene_init (&s);
		fill (&s, o - 16, -1, -16, o + 15, -1, 15, s.stone);
		/* high over the camera, over the left half */
		fill (&s, o - 16, 20, -16, o - 1, 20, 15, s.stone);
		r = lrg_voxel_renderer_new (s.world);
		lrg_voxel_renderer_set_mesh_budget (r, 100);
		lrg_voxel_renderer_set_texture_array (r, TRUE);
		lrg_voxel_renderer_set_shader (r, lrg_light_set_get_shader (lights));
		settle (r, NULL, at[i], 0.0);
		dry = picture (r, lights, at[i], 0.0);
		wet = lrg_voxel_wetness_new (s.world);
		lrg_voxel_wetness_set_block (wet, s.stone, 1.0f, 1.0f);
		lrg_voxel_wetness_set_state (wet, 1.0f, 1.0f, 1.0f);
		lrg_voxel_renderer_set_wetness (r, wet);
		settle (r, wet, at[i], 0.0);
		img = picture (r, lights, at[i], 0.0);
		for (y = 40; y < 90; y++)
		{
			/* x 0 is seen a little left of the middle */
			for (x = 20; x < 55; x++)
			{
				Color a = GetImageColor (dry, x, y);
				Color b = GetImageColor (img, x, y);

				g_assert_cmpuint (a.r, ==, b.r);
				g_assert_cmpuint (a.b, ==, b.b);
			}
		}
		g_assert_cmpfloat (mean (img, 95, 64, 12), <, mean (dry, 95, 64, 12) * 0.8);
		UnloadImage (img);
		UnloadImage (dry);
		lrg_voxel_renderer_release_gpu (r);
		scene_clear (&s);
	}
}

static void
test_gpu_glow (void)
{
	Scene s;
	g_autoptr(LrgLightSet)      lights = NULL;
	g_autoptr(LrgVoxelRenderer) r = NULL;
	GrlColor dim = { 60, 60, 60, 255 };
	Image plain;
	Image img;

	SKIP_WITHOUT_GL ();
	lights = day ();
	lrg_light_set_set_ambient (lights, &dim);
	if (lrg_light_set_get_shader (lights) == NULL)
		return;
	scene_init (&s);
	fill (&s, -16, -1, -16, 15, -1, 15, s.stone);
	fill (&s, -2, 0, -2, 2, 0, 2, s.lamp);
	r = lrg_voxel_renderer_new (s.world);
	lrg_voxel_renderer_set_mesh_budget (r, 100);
	lrg_voxel_renderer_set_texture_array (r, TRUE);
	lrg_voxel_renderer_set_shader (r, lrg_light_set_get_shader (lights));
	settle (r, NULL, 0.0, 0.0);
	plain = picture (r, lights, 0.0, 0.0);
	g_assert_cmpfloat (mean (plain, 64, 60, 4), <, 90.0);

	/* a lamp that is off is a block like any other */
	lrg_voxel_renderer_set_glow (r, 4.0f);
	settle (r, NULL, 0.0, 0.0);
	img = picture (r, lights, 0.0, 0.0);
	g_assert_true (same (plain, img));
	UnloadImage (img);
	/* on, it is white, and the stone beside it as before */
	{
		gint x;
		gint z;

		for (z = -2; z <= 2; z++)
			for (x = -2; x <= 2; x++)
				lrg_voxel_world_set_state (s.world, x, 0, z, 1);
	}
	settle (r, NULL, 0.0, 0.0);
	img = picture (r, lights, 0.0, 0.0);
	g_assert_cmpfloat (mean (img, 64, 60, 4), >, mean (plain, 64, 60, 4) * 1.5);
	g_assert_cmpfloat (mean (img, 12, 100, 4), ==, mean (plain, 12, 100, 4));
	UnloadImage (img);
	/* the marks stay in the meshes and mean nothing without a glow */
	lrg_voxel_renderer_set_glow (r, 0.0f);
	img = picture (r, lights, 0.0, 0.0);
	g_assert_true (same (plain, img));
	UnloadImage (img);
	/* nor to the array shader without a light set */
	lrg_voxel_renderer_set_shader (r, NULL);
	img = picture (r, lights, 0.0, 0.0);
	g_assert_cmpfloat (mean (img, 64, 60, 4), >, 200.0);
	UnloadImage (img);
	UnloadImage (plain);
	lrg_voxel_renderer_release_gpu (r);
	scene_clear (&s);
}

int
main (int   argc,
      char *argv[])
{
	const gchar *display = g_getenv ("DISPLAY");

	g_test_init (&argc, &argv, NULL);
	SetTraceLogLevel (LOG_WARNING);
	/* never on a live Wayland session: xrun.sh unsets WAYLAND_DISPLAY */
	if (display != NULL && *display != '\0' && g_getenv ("WAYLAND_DISPLAY") == NULL)
	{
		SetConfigFlags (FLAG_WINDOW_HIDDEN);
		InitWindow (TARGET, TARGET, "test-voxel-wetness");
		graphics = IsWindowReady ();
	}
	g_test_add_func ("/voxel/wetness/settings", test_settings);
	g_test_add_func ("/voxel/wetness/weather", test_weather);
	g_test_add_func ("/voxel/wetness/cover", test_cover);
	g_test_add_func ("/voxel/wetness/glow-marks", test_glow_marks);
	g_test_add_func ("/voxel/wetness/gpu-wet", test_gpu_wet);
	g_test_add_func ("/voxel/wetness/gpu-shelter", test_gpu_shelter);
	g_test_add_func ("/voxel/wetness/gpu-glow", test_gpu_glow);
	return g_test_run ();
}
