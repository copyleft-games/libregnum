/* test-voxel-render.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgVoxelRenderer. The headless half checks the meshing queue (budget,
 * nearest first, unloads, external meshes, registry changes). The GPU
 * half opens a hidden window (skipped without a display; run under
 * build-aux/xrun.sh) and reads back pixels: a block covers the pixels it
 * should, culling and the view distance drop chunks, transparent blocks
 * blend over opaque ones, GPU release and re-upload give identical
 * pixels, prewarm is harmless, the light set's shader draws, and atlas
 * tiles reach the screen.
 */

#include <math.h>
#include <string.h>
#include <glib/gstdio.h>
#include <libregnum.h>
#include <raylib.h>
#include <rlgl.h>

#define TARGET_W (160)
#define TARGET_H (120)

static gboolean   graphics_available = FALSE;
static GrlWindow *test_window = NULL;

static gboolean
init_graphics_context (void)
{
	const gchar *display = g_getenv ("DISPLAY");
	const gchar *wayland = g_getenv ("WAYLAND_DISPLAY");

	if ((display == NULL || display[0] == '\0') && (wayland == NULL || wayland[0] == '\0'))
		return FALSE;
	SetTraceLogLevel (LOG_WARNING);
	SetConfigFlags (FLAG_WINDOW_HIDDEN);
	test_window = grl_window_new (8, 8, "lrg-voxel-render-test");
	if (test_window == NULL || !grl_window_is_ready (test_window))
	{
		g_clear_object (&test_window);
		return FALSE;
	}
	return TRUE;
}

#define SKIP_WITHOUT_GL() \
	do { \
		if (!graphics_available) \
		{ \
			g_test_skip ("Graphics context not available"); \
			return; \
		} \
	} while (0)

typedef struct
{
	LrgVoxelWorld *world;
	guint16        red;
	guint16        glass;
	guint16        tiled;
} Scene;

static void
scene_init (Scene *s)
{
	LrgVoxelBlockRegistry *reg;

	s->world = lrg_voxel_world_new ();
	reg = lrg_voxel_world_get_registry (s->world);
	s->red = lrg_voxel_block_registry_add (reg, "red", NULL);
	lrg_voxel_block_registry_set_color (reg, s->red, 230, 20, 20, 255);
	s->glass = lrg_voxel_block_registry_add (reg, "glass", NULL);
	lrg_voxel_block_registry_set_render_mode (reg, s->glass, LRG_VOXEL_RENDER_TRANSPARENT);
	lrg_voxel_block_registry_set_color (reg, s->glass, 20, 20, 230, 128);
	s->tiled = lrg_voxel_block_registry_add (reg, "tiled", NULL);
}

static void
scene_clear (Scene *s)
{
	g_clear_object (&s->world);
}

/* ==========================================================================
 * Headless
 * ========================================================================== */

static void
test_queue_budget (void)
{
	Scene s;
	g_autoptr(LrgVoxelRenderer) r = NULL;
	LrgVoxelRendererStats st;
	LrgVoxelMeshData *op = NULL;

	scene_init (&s);
	lrg_voxel_world_set_voxel (s.world, 1, 1, 1, s.red);
	lrg_voxel_world_set_voxel (s.world, 100, 1, 1, s.red);
	lrg_voxel_world_set_voxel (s.world, 200, 1, 1, s.red);
	r = lrg_voxel_renderer_new (s.world);
	g_assert_true (lrg_voxel_renderer_get_world (r) == s.world);
	lrg_voxel_renderer_set_mesh_budget (r, 1);
	g_assert_cmpuint (lrg_voxel_renderer_get_mesh_budget (r), ==, 1);

	/* one per update, nearest to the eye first */
	g_assert_cmpuint (lrg_voxel_renderer_update (r, 210.0f, 0.0f, 0.0f), ==, 1);
	g_assert_true (lrg_voxel_renderer_get_chunk_mesh (r, 6, 0, 0, &op, NULL));
	g_assert_nonnull (op);
	g_assert_false (lrg_voxel_renderer_get_chunk_mesh (r, 0, 0, 0, NULL, NULL));
	lrg_voxel_renderer_get_stats (r, &st);
	g_assert_cmpuint (st.pending, ==, 2);
	g_assert_cmpuint (st.chunks, ==, 1);
	g_assert_cmpuint (st.meshed_last_update, ==, 1);
	lrg_voxel_renderer_set_mesh_budget (r, 0);
	g_assert_cmpuint (lrg_voxel_renderer_update (r, 0.0f, 0.0f, 0.0f), ==, 1);
	g_assert_true (lrg_voxel_renderer_get_chunk_mesh (r, 0, 0, 0, NULL, NULL));
	lrg_voxel_renderer_set_mesh_budget (r, 8);
	lrg_voxel_renderer_update (r, 0.0f, 0.0f, 0.0f);
	lrg_voxel_renderer_get_stats (r, &st);
	g_assert_cmpuint (st.chunks, ==, 3);
	g_assert_cmpuint (st.pending, ==, 0);
	g_assert_cmpuint (st.triangles, ==, 36);
	g_assert_cmpuint (st.vertices, ==, 72);

	/* an emptied chunk loses its mesh, an unloaded one too */
	lrg_voxel_world_set_voxel (s.world, 1, 1, 1, LRG_VOXEL_AIR);
	lrg_voxel_renderer_update (r, 0.0f, 0.0f, 0.0f);
	g_assert_false (lrg_voxel_renderer_get_chunk_mesh (r, 0, 0, 0, NULL, NULL));
	lrg_voxel_world_remove_chunk (s.world, 3, 0, 0);
	g_assert_false (lrg_voxel_renderer_get_chunk_mesh (r, 3, 0, 0, NULL, NULL));

	/* registry edits re-mesh everything */
	lrg_voxel_block_registry_set_color (lrg_voxel_world_get_registry (s.world), s.red, 1, 2, 3, 255);
	lrg_voxel_renderer_update (r, 0.0f, 0.0f, 0.0f);
	lrg_voxel_renderer_get_chunk_mesh (r, 6, 0, 0, &op, NULL);
	g_assert_cmpuint (lrg_voxel_mesh_data_get_colors (op, NULL)[0], ==, 1);
	scene_clear (&s);
}

static void
test_external_meshes (void)
{
	Scene s;
	g_autoptr(LrgVoxelRenderer)  r = NULL;
	g_autoptr(LrgVoxelMeshData)  op = lrg_voxel_mesh_data_new ();
	g_autoptr(LrgVoxelMeshData)  empty = lrg_voxel_mesh_data_new ();
	LrgVoxelMeshData *got = NULL;

	scene_init (&s);
	lrg_voxel_world_set_voxel (s.world, 1, 1, 1, s.red);
	r = lrg_voxel_renderer_new (s.world);
	lrg_voxel_renderer_set_auto_mesh (r, FALSE);
	g_assert_false (lrg_voxel_renderer_get_auto_mesh (r));
	/* dirty chunks are left alone: someone else meshes */
	g_assert_cmpuint (lrg_voxel_renderer_update (r, 0, 0, 0), ==, 0);
	g_assert_true (lrg_voxel_world_is_chunk_dirty (s.world, 0, 0, 0));

	lrg_voxel_mesher_mesh_chunk (lrg_voxel_renderer_get_mesher (r), s.world, 0, 0, 0, op, NULL);
	lrg_voxel_renderer_set_chunk_mesh (r, 0, 0, 0, op, empty);
	g_assert_true (lrg_voxel_renderer_get_chunk_mesh (r, 0, 0, 0, &got, NULL));
	g_assert_true (got == op);
	lrg_voxel_renderer_set_chunk_mesh (r, 0, 0, 0, NULL, NULL);
	g_assert_false (lrg_voxel_renderer_get_chunk_mesh (r, 0, 0, 0, NULL, NULL));

	lrg_voxel_renderer_set_view_distance (r, -4.0f);
	g_assert_cmpfloat (lrg_voxel_renderer_get_view_distance (r), ==, 0.0f);
	g_assert_null (lrg_voxel_renderer_get_shader (r));
	scene_clear (&s);
}

/* ==========================================================================
 * GPU
 * ========================================================================== */

typedef struct
{
	guint red;
	guint blue_tint;
	guint background;
	guint green;
} Counts;

/* render:
 * Draws the renderer from (@ex, @ey, @ez) looking at (@tx, @ty, @tz)
 * and classifies the pixels. */
static void
render (LrgVoxelRenderer *r,
        gfloat            ex,
        gfloat            ey,
        gfloat            ez,
        gfloat            tx,
        gfloat            ty,
        gfloat            tz,
        Counts           *out)
{
	RenderTexture2D target = LoadRenderTexture (TARGET_W, TARGET_H);
	Camera3D        cam;
	Image           img;
	gint            x;
	gint            y;

	memset (&cam, 0, sizeof (cam));
	cam.position = (Vector3) { ex, ey, ez };
	cam.target = (Vector3) { tx, ty, tz };
	cam.up = (Vector3) { 0.0f, 1.0f, 0.0f };
	cam.fovy = 45.0f;
	cam.projection = CAMERA_PERSPECTIVE;

	BeginTextureMode (target);
	ClearBackground ((Color) { 0, 0, 0, 255 });
	BeginMode3D (cam);
	lrg_voxel_renderer_draw (r);
	EndMode3D ();
	EndTextureMode ();

	img = LoadImageFromTexture (target.texture);
	memset (out, 0, sizeof (*out));
	for (y = 0; y < TARGET_H; y++)
		for (x = 0; x < TARGET_W; x++)
		{
			Color c = GetImageColor (img, x, y);

			if (c.r < 8 && c.g < 8 && c.b < 8)
				out->background++;
			else if (c.r > 150 && c.g < 60 && c.b < 60)
				out->red++;
			else if (c.g > 150 && c.r < 80)
				out->green++;
			else if (c.b > 60 && c.r > 60)
				out->blue_tint++;
		}
	UnloadImage (img);
	UnloadRenderTexture (target);
}

static void
test_gpu_draw (void)
{
	Scene s;
	g_autoptr(LrgVoxelRenderer) r = NULL;
	Counts a;
	Counts b;
	LrgVoxelRendererStats st;

	SKIP_WITHOUT_GL ();
	scene_init (&s);
	lrg_voxel_world_set_voxel_size (s.world, 0.5f);
	{
		g_autoptr(LrgVoxelEditBatch) batch = lrg_voxel_edit_batch_new ();

		lrg_voxel_edit_batch_fill_box (batch, -2, -2, -2, 1, 1, 1, s.red);
		g_object_unref (lrg_voxel_edit_batch_apply (batch, s.world));
	}
	r = lrg_voxel_renderer_new (s.world);
	lrg_voxel_renderer_update (r, 0, 0, 0);

	/* a 2 m red cube in the middle of the view */
	render (r, 0.0f, 0.0f, 6.0f, 0.0f, 0.0f, 0.0f, &a);
	g_assert_cmpuint (a.red, >, 1500);
	g_assert_cmpuint (a.background, >, 5000);
	lrg_voxel_renderer_get_stats (r, &st);
	g_assert_cmpuint (st.drawn, >=, 1);
	g_assert_cmpuint (st.gpu_meshes, >=, 1);

	/* looking away: nothing drawn, chunks culled */
	render (r, 0.0f, 0.0f, 6.0f, 0.0f, 0.0f, 12.0f, &b);
	g_assert_cmpuint (b.red, ==, 0);
	lrg_voxel_renderer_get_stats (r, &st);
	g_assert_cmpuint (st.drawn, ==, 0);
	g_assert_cmpuint (st.culled, >, 0);

	/* view distance: too far */
	lrg_voxel_renderer_set_view_distance (r, 2.0f);
	render (r, 0.0f, 0.0f, 6.0f, 0.0f, 0.0f, 0.0f, &b);
	g_assert_cmpuint (b.red, ==, 0);
	lrg_voxel_renderer_set_view_distance (r, 0.0f);

	/* releasing the GPU and drawing again re-uploads the same picture */
	lrg_voxel_renderer_release_gpu (r);
	render (r, 0.0f, 0.0f, 6.0f, 0.0f, 0.0f, 0.0f, &b);
	g_assert_cmpuint (b.red, ==, a.red);

	/* prewarm is idempotent and changes nothing */
	g_assert_true (lrg_prewarmable_prewarm (LRG_PREWARMABLE (r)));
	g_assert_true (lrg_prewarmable_prewarm (LRG_PREWARMABLE (r)));
	render (r, 0.0f, 0.0f, 6.0f, 0.0f, 0.0f, 0.0f, &b);
	g_assert_cmpuint (b.red, ==, a.red);

	/* glass in front tints part of the cube */
	{
		g_autoptr(LrgVoxelEditBatch) batch = lrg_voxel_edit_batch_new ();

		lrg_voxel_edit_batch_fill_box (batch, -1, -1, 3, 0, 0, 3, s.glass);
		g_object_unref (lrg_voxel_edit_batch_apply (batch, s.world));
	}
	lrg_voxel_renderer_update (r, 0, 0, 0);
	render (r, 0.0f, 0.0f, 6.0f, 0.0f, 0.0f, 0.0f, &b);
	g_assert_cmpuint (b.blue_tint, >, 100);
	g_assert_cmpuint (b.red, <, a.red);

	lrg_voxel_renderer_release_gpu (r);
	scene_clear (&s);
}

/* foreach_mesh hands out chunk-local meshes with each chunk's matrix:
 * the translation is the chunk origin, the scale the voxel size, and the
 * content box maps back inside the mesh's own 0..32 range. */
typedef struct
{
	guint  calls;
	guint  checked;
} ForeachCheck;

static void
foreach_check (gpointer      mesh,
               gboolean      transparent,
               const gfloat *matrix,
               const gfloat *lo,
               const gfloat *hi,
               gpointer      user_data)
{
	ForeachCheck *c = user_data;

	c->calls++;
	g_assert_nonnull (mesh);
	g_assert_cmpfloat_with_epsilon (matrix[0], 0.5f, 1e-6f);
	g_assert_cmpfloat_with_epsilon (matrix[5], 0.5f, 1e-6f);
	g_assert_cmpfloat_with_epsilon (matrix[15], 1.0f, 1e-6f);
	/* the chunk's content box lies inside the chunk: 0..32 in the mesh's
	 * own units once brought back through the matrix */
	{
		guint k;

		for (k = 0; k < 3; k++)
		{
			gfloat a = (lo[k] - matrix[12 + k]) / matrix[k * 5];
			gfloat b = (hi[k] - matrix[12 + k]) / matrix[k * 5];

			g_assert_cmpfloat (a, >=, -1e-3f);
			g_assert_cmpfloat (b, <=, 32.0f + 1e-3f);
			g_assert_cmpfloat (a, <, b);
		}
	}
	/* the world box [-1, 1) cube spans chunks at -1 and 0 on every axis */
	if (matrix[12] < 0.0f)
		g_assert_cmpfloat_with_epsilon (matrix[12], -16.0f, 1e-4f);
	else
		g_assert_cmpfloat_with_epsilon (matrix[12], 0.0f, 1e-4f);
	c->checked++;
}

static void
test_gpu_foreach_mesh (void)
{
	Scene                       s;
	g_autoptr(LrgVoxelRenderer) r = NULL;
	ForeachCheck                c = { 0, 0 };

	SKIP_WITHOUT_GL ();
	scene_init (&s);
	lrg_voxel_world_set_voxel_size (s.world, 0.5f);
	{
		g_autoptr(LrgVoxelEditBatch) batch = lrg_voxel_edit_batch_new ();

		lrg_voxel_edit_batch_fill_box (batch, -2, -2, -2, 1, 1, 1, s.red);
		g_object_unref (lrg_voxel_edit_batch_apply (batch, s.world));
	}
	r = lrg_voxel_renderer_new (s.world);
	lrg_voxel_renderer_update (r, 0, 0, 0);
	lrg_voxel_renderer_foreach_mesh (r, foreach_check, &c);
	/* eight chunks hold a corner of the cube each */
	g_assert_cmpuint (c.calls, ==, 8);
	g_assert_cmpuint (c.checked, ==, 8);
	lrg_voxel_renderer_release_gpu (r);
	scene_clear (&s);
}

static void
test_gpu_light_set (void)
{
	Scene s;
	g_autoptr(LrgVoxelRenderer) r = NULL;
	g_autoptr(LrgLightSet)      lights = lrg_light_set_new ();
	g_autoptr(GrlColor)         amb = grl_color_new (128, 128, 128, 255);
	g_autoptr(GrlColor)         sun = grl_color_new (255, 255, 255, 255);
	g_autoptr(GrlVector3)       dir = grl_vector3_new (0.0f, -0.5f, -1.0f);
	Counts c;

	SKIP_WITHOUT_GL ();
	if (lrg_light_set_get_shader (lights) == NULL)
	{
		g_test_skip ("light set shader unavailable");
		return;
	}
	scene_init (&s);
	{
		g_autoptr(LrgVoxelEditBatch) batch = lrg_voxel_edit_batch_new ();

		lrg_voxel_edit_batch_fill_box (batch, -1, -1, -1, 0, 0, 0, s.red);
		g_object_unref (lrg_voxel_edit_batch_apply (batch, s.world));
	}
	r = lrg_voxel_renderer_new (s.world);
	lrg_voxel_renderer_update (r, 0, 0, 0);
	lrg_light_set_set_ambient (lights, amb);
	lrg_light_set_set_directional (lights, dir, sun);
	lrg_voxel_renderer_set_shader (r, lrg_light_set_get_shader (lights));
	g_assert_nonnull (lrg_voxel_renderer_get_shader (r));
	lrg_light_set_apply (lights, 0.0, 0.0, 5.0);
	render (r, 0.0f, 0.0f, 5.0f, 0.0f, 0.0f, 0.0f, &c);
	g_assert_cmpuint (c.red, >, 1000);
	lrg_voxel_renderer_release_gpu (r);
	lrg_voxel_renderer_set_shader (r, NULL);
	scene_clear (&s);
}

static void
test_gpu_atlas (void)
{
	Scene s;
	g_autoptr(LrgVoxelRenderer) r = NULL;
	g_autofree gchar *dir = NULL;
	g_autofree gchar *path = NULL;
	LrgVoxelBlockRegistry *reg;
	Counts c;

	SKIP_WITHOUT_GL ();
	scene_init (&s);
	reg = lrg_voxel_world_get_registry (s.world);

	/* a 2 x 1 atlas of 8 px tiles: tile 0 red, tile 1 green */
	dir = g_dir_make_tmp ("lrg-voxel-atlas-XXXXXX", NULL);
	path = g_build_filename (dir, "atlas.png", NULL);
	{
		Image img = GenImageColor (16, 8, (Color) { 230, 20, 20, 255 });

		ImageDrawRectangle (&img, 8, 0, 8, 8, (Color) { 20, 230, 20, 255 });
		g_assert_true (ExportImage (img, path));
		UnloadImage (img);
	}
	lrg_voxel_block_registry_set_atlas (reg, path, 2, 1);
	lrg_voxel_block_registry_set_tile (reg, s.tiled, LRG_VOXEL_FACE_NONE, 1);
	{
		g_autoptr(LrgVoxelEditBatch) batch = lrg_voxel_edit_batch_new ();

		lrg_voxel_edit_batch_fill_box (batch, -1, -1, -1, 0, 0, 0, s.tiled);
		g_object_unref (lrg_voxel_edit_batch_apply (batch, s.world));
	}
	r = lrg_voxel_renderer_new (s.world);
	lrg_voxel_renderer_update (r, 0, 0, 0);
	render (r, 0.0f, 0.0f, 5.0f, 0.0f, 0.0f, 0.0f, &c);
	/* the tile's green, not the atlas's red or the block's white */
	g_assert_cmpuint (c.green, >, 1000);
	g_assert_cmpuint (c.red, ==, 0);
	lrg_voxel_renderer_release_gpu (r);
	g_remove (path);
	g_rmdir (dir);
	scene_clear (&s);
}

int
main (int   argc,
      char *argv[])
{
	gint ret;

	g_test_init (&argc, &argv, NULL);
	graphics_available = init_graphics_context ();

	g_test_add_func ("/voxel/render/queue-budget", test_queue_budget);
	g_test_add_func ("/voxel/render/external-meshes", test_external_meshes);
	g_test_add_func ("/voxel/render/gpu-draw", test_gpu_draw);
	g_test_add_func ("/voxel/render/gpu-foreach-mesh", test_gpu_foreach_mesh);
	g_test_add_func ("/voxel/render/gpu-light-set", test_gpu_light_set);
	g_test_add_func ("/voxel/render/gpu-atlas", test_gpu_atlas);

	ret = g_test_run ();
	g_clear_object (&test_window);
	return ret;
}
