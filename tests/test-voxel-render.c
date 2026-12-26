/* test-voxel-render.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgVoxelRenderer. The headless half checks the meshing queue (budget,
 * nearest first, unloads, external meshes, registry changes). The GPU
 * half also checks the render-origin math. The GPU
 * half opens a hidden window (skipped without a display; run under
 * build-aux/xrun.sh) and reads back pixels: a block covers the pixels it
 * should, culling and the view distance drop chunks, transparent blocks
 * blend over opaque ones, GPU release and re-upload give identical
 * pixels, prewarm is harmless, the light set's shader draws, atlas
 * tiles reach the screen, and a cube one million voxels out drawn with
 * a render origin looks exactly like one at the world origin.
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

/* pump_async:
 * Updates until the renderer is idle (or a few seconds pass). */
static void
pump_async (LrgVoxelRenderer *r)
{
	guint i;

	for (i = 0; i < 2000 && !lrg_voxel_renderer_is_meshing_idle (r); i++)
	{
		lrg_voxel_renderer_update (r, 0.0f, 0.0f, 0.0f);
		g_usleep (2000);
	}
	g_assert_true (lrg_voxel_renderer_is_meshing_idle (r));
}

/* test_async_meshing:
 * Worker meshing gives byte-identical meshes to meshing in update, keeps
 * up with edits made while a mesh is in flight, drops unloaded chunks and
 * survives a change of the worker count. */
static void
test_async_meshing (void)
{
	Scene s;
	g_autoptr(LrgVoxelRenderer) sync = NULL;
	g_autoptr(LrgVoxelRenderer) async = NULL;
	LrgVoxelMeshData *a = NULL;
	LrgVoxelMeshData *b = NULL;
	gint x;
	gint z;
	guint i;

	scene_init (&s);
	/* a bumpy field over four chunks, some glass, a hole */
	for (z = -20; z < 20; z++)
		for (x = -20; x < 20; x++)
		{
			gint h = 3 + ((x * 7 + z * 13) & 3);
			gint y;

			for (y = 0; y < h; y++)
				lrg_voxel_world_set_voxel (s.world, x, y, z, ((x + y + z) % 9 == 0) ? s.glass : s.red);
		}
	sync = lrg_voxel_renderer_new (s.world);
	async = lrg_voxel_renderer_new (s.world);
	g_assert_cmpuint (lrg_voxel_renderer_get_mesh_workers (async), ==, 0);
	lrg_voxel_renderer_set_mesh_workers (async, 3);
	g_assert_cmpuint (lrg_voxel_renderer_get_mesh_workers (async), ==, 3);
	lrg_voxel_renderer_set_mesh_budget (sync, 64);
	lrg_voxel_renderer_set_mesh_budget (async, 2);
	/* the first renderer took the dirty list: both mesh everything */
	lrg_voxel_renderer_remesh_all (sync);
	lrg_voxel_renderer_remesh_all (async);
	lrg_voxel_renderer_update (sync, 0.0f, 0.0f, 0.0f);
	/* an update with workers does not mesh on this thread */
	g_assert_false (lrg_voxel_renderer_is_meshing_idle (async));
	pump_async (async);

	/* identical meshes, chunk by chunk */
	{
		g_autoptr(GArray) coords = lrg_voxel_world_get_chunk_coords (s.world);

		for (i = 0; i + 2 < coords->len; i += 3)
		{
			gint cx = g_array_index (coords, gint, i);
			gint cy = g_array_index (coords, gint, i + 1);
			gint cz = g_array_index (coords, gint, i + 2);
			LrgVoxelMeshData *ta = NULL;
			LrgVoxelMeshData *tb = NULL;
			gboolean ha = lrg_voxel_renderer_get_chunk_mesh (sync, cx, cy, cz, &a, &ta);
			gboolean hb = lrg_voxel_renderer_get_chunk_mesh (async, cx, cy, cz, &b, &tb);

			g_assert_cmpint (ha, ==, hb);
			if (!ha)
				continue;
			g_assert_cmpuint (a != NULL ? lrg_voxel_mesh_data_checksum (a) : 0, ==,
			                  b != NULL ? lrg_voxel_mesh_data_checksum (b) : 0);
			g_assert_cmpuint (ta != NULL ? lrg_voxel_mesh_data_checksum (ta) : 0, ==,
			                  tb != NULL ? lrg_voxel_mesh_data_checksum (tb) : 0);
		}
	}

	/* edits while meshes are in flight: the last one wins */
	for (i = 0; i < 20; i++)
	{
		lrg_voxel_world_set_voxel (s.world, 5, 10 + (gint) i, 5, s.red);
		lrg_voxel_renderer_update (async, 0.0f, 0.0f, 0.0f);
	}
	pump_async (async);
	lrg_voxel_renderer_set_mesh_workers (sync, 0);
	lrg_voxel_renderer_remesh_all (sync);
	lrg_voxel_renderer_update (sync, 0.0f, 0.0f, 0.0f);
	g_assert_true (lrg_voxel_renderer_get_chunk_mesh (sync, 0, 0, 0, &a, NULL));
	g_assert_true (lrg_voxel_renderer_get_chunk_mesh (async, 0, 0, 0, &b, NULL));
	g_assert_cmpuint (lrg_voxel_mesh_data_checksum (a), ==, lrg_voxel_mesh_data_checksum (b));

	/* an unloaded chunk's mesh goes, even with a result on its way */
	lrg_voxel_world_set_voxel (s.world, -5, 1, -5, s.glass);
	lrg_voxel_renderer_update (async, 0.0f, 0.0f, 0.0f);
	lrg_voxel_world_remove_chunk (s.world, -1, 0, -1);
	pump_async (async);
	g_assert_false (lrg_voxel_renderer_get_chunk_mesh (async, -1, 0, -1, NULL, NULL));

	/* fewer workers, then none: work in flight is queued again */
	lrg_voxel_world_set_voxel (s.world, 6, 20, 6, s.glass);
	lrg_voxel_renderer_update (async, 0.0f, 0.0f, 0.0f);
	lrg_voxel_renderer_set_mesh_workers (async, 1);
	pump_async (async);
	lrg_voxel_renderer_set_mesh_workers (async, 0);
	lrg_voxel_world_set_voxel (s.world, 7, 20, 7, s.glass);
	g_assert_cmpuint (lrg_voxel_renderer_update (async, 0.0f, 0.0f, 0.0f), >=, 1);
	g_assert_true (lrg_voxel_renderer_is_meshing_idle (async));

	/* a renderer with jobs in flight can be dropped */
	lrg_voxel_renderer_set_mesh_workers (async, 4);
	lrg_voxel_renderer_remesh_all (async);
	lrg_voxel_renderer_update (async, 0.0f, 0.0f, 0.0f);
	g_clear_object (&async);
	scene_clear (&s);
}

/* test_lod:
 * Chunks one ring away mesh at level 0, farther ones downsampled with far
 * fewer triangles; moving the eye re-levels them; off restores full
 * detail; worker meshing levels the same way. */
static void
test_lod (void)
{
	Scene s;
	g_autoptr(LrgVoxelRenderer) full = NULL;
	g_autoptr(LrgVoxelRenderer) r = NULL;
	LrgVoxelMeshData *a = NULL;
	LrgVoxelMeshData *b = NULL;
	guint levels = 9;
	guint ring = 9;
	gint x;
	gint z;
	guint i;

	scene_init (&s);
	/* bumpy ground along eight chunks of X */
	for (z = 0; z < 32; z++)
		for (x = 0; x < 256; x++)
		{
			gint h = 4 + ((x * 7 + z * 13) & 7);
			gint y;

			for (y = 0; y < h; y++)
				lrg_voxel_world_set_voxel (s.world, x, y, z, s.red);
		}
	full = lrg_voxel_renderer_new (s.world);
	r = lrg_voxel_renderer_new (s.world);
	lrg_voxel_renderer_set_mesh_budget (full, 64);
	lrg_voxel_renderer_set_mesh_budget (r, 64);
	lrg_voxel_renderer_set_lod (r, 2, 2);
	lrg_voxel_renderer_get_lod (r, &levels, &ring);
	g_assert_cmpuint (levels, ==, 2);
	g_assert_cmpuint (ring, ==, 2);
	lrg_voxel_renderer_update (full, 16.0f, 10.0f, 16.0f);
	lrg_voxel_renderer_remesh_all (r);
	lrg_voxel_renderer_update (r, 16.0f, 10.0f, 16.0f);

	/* from chunk 0: 0..2 full, 3 level 1, 4 and beyond level 2 */
	g_assert_cmpuint (lrg_voxel_renderer_get_chunk_lod (r, 0, 0, 0), ==, 0);
	g_assert_cmpuint (lrg_voxel_renderer_get_chunk_lod (r, 2, 0, 0), ==, 0);
	g_assert_cmpuint (lrg_voxel_renderer_get_chunk_lod (r, 3, 0, 0), ==, 1);
	g_assert_cmpuint (lrg_voxel_renderer_get_chunk_lod (r, 6, 0, 0), ==, 2);
	g_assert_true (lrg_voxel_renderer_get_chunk_mesh (full, 6, 0, 0, &a, NULL));
	g_assert_true (lrg_voxel_renderer_get_chunk_mesh (r, 6, 0, 0, &b, NULL));
	g_assert_cmpuint (lrg_voxel_mesh_data_get_index_count (b) * 4, <, lrg_voxel_mesh_data_get_index_count (a));
	/* a downsampled chunk still covers its whole chunk */
	{
		gfloat lo[3];
		gfloat hi[3];

		g_assert_true (lrg_voxel_mesh_data_get_bounds (b, lo, hi));
		g_assert_cmpfloat (lo[0], ==, 0.0f);
		g_assert_cmpfloat (hi[0], ==, 32.0f);
	}

	/* the eye moves to chunk 6: it is full again, chunk 0 far */
	lrg_voxel_renderer_update (r, 6 * 32 + 16.0f, 10.0f, 16.0f);
	g_assert_cmpuint (lrg_voxel_renderer_get_chunk_lod (r, 6, 0, 0), ==, 0);
	g_assert_cmpuint (lrg_voxel_renderer_get_chunk_lod (r, 0, 0, 0), ==, 2);
	g_assert_true (lrg_voxel_renderer_get_chunk_mesh (r, 6, 0, 0, &b, NULL));
	g_assert_cmpuint (lrg_voxel_mesh_data_checksum (a), ==, lrg_voxel_mesh_data_checksum (b));

	/* off: full detail everywhere */
	lrg_voxel_renderer_set_lod (r, 0, 2);
	lrg_voxel_renderer_update (r, 6 * 32 + 16.0f, 10.0f, 16.0f);
	for (i = 0; i < 8; i++)
		g_assert_cmpuint (lrg_voxel_renderer_get_chunk_lod (r, (gint) i, 0, 0), ==, 0);

	/* with workers: the same levels */
	lrg_voxel_renderer_set_mesh_workers (r, 2);
	lrg_voxel_renderer_set_lod (r, 2, 2);
	lrg_voxel_renderer_update (r, 16.0f, 10.0f, 16.0f);
	pump_async (r);
	g_assert_cmpuint (lrg_voxel_renderer_get_chunk_lod (r, 1, 0, 0), ==, 0);
	g_assert_cmpuint (lrg_voxel_renderer_get_chunk_lod (r, 3, 0, 0), ==, 1);
	g_assert_cmpuint (lrg_voxel_renderer_get_chunk_lod (r, 7, 0, 0), ==, 2);
	scene_clear (&s);
}

/* sky_scene:
 * Ground for shadow sky culling, chunks x and z -2..2, y -5..0, all
 * loaded: solid red rock below y = 0 (chunks y -5..-1) under open air
 * (chunks y 0), a pit open to the sky in chunks (2, -2..-1, 0) (a cliff
 * for chunk (1, -2, 0)), and a sealed cave inside chunk (-1, -3, -1).
 * Lit by an LrgVoxelLighting when @light is TRUE. */
static void
sky_scene (Scene    *s,
           gboolean  light)
{
	g_autoptr(LrgVoxelEditBatch) batch = lrg_voxel_edit_batch_new ();
	gint cx;
	gint cy;
	gint cz;

	scene_init (s);
	for (cz = -2; cz <= 2; cz++)
		for (cy = -5; cy <= 0; cy++)
			for (cx = -2; cx <= 2; cx++)
				lrg_voxel_world_ensure_chunk (s->world, cx, cy, cz);
	lrg_voxel_edit_batch_fill_box (batch, -64, -160, -64, 95, -1, 95, s->red);
	lrg_voxel_edit_batch_fill_box (batch, 64, -64, 0, 95, -1, 31, LRG_VOXEL_AIR);
	lrg_voxel_edit_batch_fill_box (batch, -31, -95, -31, -2, -66, -2, LRG_VOXEL_AIR);
	g_object_unref (lrg_voxel_edit_batch_apply (batch, s->world));
	if (light)
	{
		g_autoptr(LrgVoxelLighting) lighting = lrg_voxel_lighting_new (s->world);

		lrg_voxel_lighting_light_all (lighting);
		g_assert_true (lrg_voxel_lighting_is_idle (lighting));
		/* the pit is sunlit, the cave is not */
		g_assert_cmpuint (lrg_voxel_world_get_light (s->world, 80, -40, 16) >> 4, ==, 15);
		g_assert_cmpuint (lrg_voxel_world_get_light (s->world, -16, -80, -16) >> 4, ==, 0);
	}
}

/* test_shadow_sky_culling:
 * The caster test (0.23): chunks deep in the rock and the sealed cave
 * are sky dark; the chunk under open air, the cliff chunk next to the
 * sunlit pit, chunks at the edge of the loaded area and chunks next to
 * one without light data are not; nothing is dark without lighting.
 * The same with mesh workers and for level-of-detail meshes. */
static void
test_shadow_sky_culling (void)
{
	Scene s;
	g_autoptr(LrgVoxelRenderer) r = NULL;
	g_autoptr(LrgVoxelRenderer) async = NULL;
	g_autoptr(LrgVoxelRenderer) lod = NULL;

	/* no lighting: no sky data, nothing is dark */
	sky_scene (&s, FALSE);
	r = lrg_voxel_renderer_new (s.world);
	lrg_voxel_renderer_set_mesh_budget (r, 1024);
	lrg_voxel_renderer_update (r, 16.0f, 40.0f, 16.0f);
	g_assert_true (lrg_voxel_renderer_is_meshing_idle (r));
	g_assert_false (lrg_voxel_renderer_is_chunk_sky_dark (r, 0, -3, 0));
	g_assert_false (lrg_voxel_renderer_is_chunk_sky_dark (r, -1, -3, -1));
	g_clear_object (&r);
	scene_clear (&s);

	sky_scene (&s, TRUE);
	r = lrg_voxel_renderer_new (s.world);
	g_assert_false (lrg_voxel_renderer_get_shadow_sky_culling (r));
	lrg_voxel_renderer_set_shadow_sky_culling (r, TRUE);
	g_assert_true (lrg_voxel_renderer_get_shadow_sky_culling (r));
	lrg_voxel_renderer_set_shadow_sky_culling (r, FALSE);
	g_assert_false (lrg_voxel_renderer_get_shadow_sky_culling (r));
	/* not meshed yet: unknown, so lit */
	g_assert_false (lrg_voxel_renderer_is_chunk_sky_dark (r, 0, -3, 0));
	lrg_voxel_renderer_set_mesh_budget (r, 1024);
	lrg_voxel_renderer_update (r, 16.0f, 40.0f, 16.0f);
	g_assert_true (lrg_voxel_renderer_is_meshing_idle (r));

	/* deep rock and the sealed cave (it has meshes: its walls) */
	g_assert_true (lrg_voxel_renderer_is_chunk_sky_dark (r, 0, -3, 0));
	g_assert_true (lrg_voxel_renderer_is_chunk_sky_dark (r, 0, -4, 0));
	g_assert_true (lrg_voxel_renderer_is_chunk_sky_dark (r, -1, -3, -1));
	g_assert_true (lrg_voxel_renderer_get_chunk_mesh (r, -1, -3, -1, NULL, NULL));
	/* rock under the open air, the cliff by the pit, the pit itself */
	g_assert_false (lrg_voxel_renderer_is_chunk_sky_dark (r, 0, -1, 0));
	g_assert_false (lrg_voxel_renderer_is_chunk_sky_dark (r, 1, -2, 0));
	g_assert_false (lrg_voxel_renderer_is_chunk_sky_dark (r, 2, -2, 0));
	g_assert_false (lrg_voxel_renderer_is_chunk_sky_dark (r, 0, 0, 0));
	/* next to chunks that are not loaded: unknown counts as lit */
	g_assert_false (lrg_voxel_renderer_is_chunk_sky_dark (r, -2, -3, 0));
	g_assert_false (lrg_voxel_renderer_is_chunk_sky_dark (r, 0, -5, 0));

	/* with workers: the same answers */
	async = lrg_voxel_renderer_new (s.world);
	lrg_voxel_renderer_set_mesh_workers (async, 2);
	lrg_voxel_renderer_remesh_all (async);
	pump_async (async);
	g_assert_true (lrg_voxel_renderer_is_chunk_sky_dark (async, 0, -3, 0));
	g_assert_true (lrg_voxel_renderer_is_chunk_sky_dark (async, -1, -3, -1));
	g_assert_false (lrg_voxel_renderer_is_chunk_sky_dark (async, 1, -2, 0));
	g_assert_false (lrg_voxel_renderer_is_chunk_sky_dark (async, -2, -3, 0));

	/* level-of-detail meshes learn it too */
	lod = lrg_voxel_renderer_new (s.world);
	lrg_voxel_renderer_set_mesh_budget (lod, 1024);
	lrg_voxel_renderer_set_lod (lod, 2, 1);
	lrg_voxel_renderer_remesh_all (lod);
	lrg_voxel_renderer_update (lod, 16.0f, 40.0f, 16.0f);
	g_assert_cmpuint (lrg_voxel_renderer_get_chunk_lod (lod, -1, -3, -1), ==, 1);
	g_assert_true (lrg_voxel_renderer_is_chunk_sky_dark (lod, -1, -3, -1));
	g_assert_false (lrg_voxel_renderer_is_chunk_sky_dark (lod, 1, -2, 0));

	/* a neighbour without light data (dropped, re-meshed) counts as lit */
	lrg_voxel_chunk_drop_light (lrg_voxel_world_get_chunk (s.world, 0, -4, 0));
	lrg_voxel_world_mark_dirty (s.world, 0, -4, 0);
	lrg_voxel_renderer_update (r, 16.0f, 40.0f, 16.0f);
	g_assert_false (lrg_voxel_renderer_is_chunk_sky_dark (r, 0, -3, 0));
	g_assert_false (lrg_voxel_renderer_is_chunk_sky_dark (r, 0, -4, 0));
	g_assert_true (lrg_voxel_renderer_is_chunk_sky_dark (r, -1, -3, -1));
	/* an unloaded neighbour as well */
	lrg_voxel_world_remove_chunk (s.world, -1, -3, 0);
	g_assert_false (lrg_voxel_renderer_is_chunk_sky_dark (r, -1, -3, -1));
	scene_clear (&s);
}

/* test_lod_drops_crosses:
 * Level-of-detail meshes (0.23) leave cross blocks (plants) out instead
 * of turning a bed of them into cubes; full-detail meshes keep them. */
static void
test_lod_drops_crosses (void)
{
	Scene s;
	g_autoptr(LrgVoxelRenderer) r = NULL;
	LrgVoxelMeshData *m = NULL;
	guint16 grass;
	gfloat  lo[3];
	gfloat  hi[3];

	scene_init (&s);
	grass = lrg_voxel_block_registry_add (lrg_voxel_world_get_registry (s.world), "tall_grass", NULL);
	lrg_voxel_block_registry_set_render_mode (lrg_voxel_world_get_registry (s.world), grass, LRG_VOXEL_RENDER_CUTOUT);
	lrg_voxel_block_registry_set_shape (lrg_voxel_world_get_registry (s.world), grass, LRG_VOXEL_SHAPE_CROSS);
	{
		g_autoptr(LrgVoxelEditBatch) batch = lrg_voxel_edit_batch_new ();

		/* ground 4 high along four chunks of X, two layers of grass on chunk 3 */
		lrg_voxel_edit_batch_fill_box (batch, 0, 0, 0, 127, 3, 31, s.red);
		lrg_voxel_edit_batch_fill_box (batch, 96, 4, 0, 127, 5, 31, grass);
		g_object_unref (lrg_voxel_edit_batch_apply (batch, s.world));
	}
	r = lrg_voxel_renderer_new (s.world);
	lrg_voxel_renderer_set_mesh_budget (r, 64);

	/* full detail: the grass reaches y = 6 */
	lrg_voxel_renderer_update (r, 16.0f, 10.0f, 16.0f);
	g_assert_true (lrg_voxel_renderer_get_chunk_mesh (r, 3, 0, 0, &m, NULL));
	g_assert_true (lrg_voxel_mesh_data_get_bounds (m, lo, hi));
	g_assert_cmpfloat (hi[1], ==, 6.0f);

	/* level 1: only the ground is left */
	lrg_voxel_renderer_set_lod (r, 1, 1);
	lrg_voxel_renderer_update (r, 16.0f, 10.0f, 16.0f);
	g_assert_cmpuint (lrg_voxel_renderer_get_chunk_lod (r, 3, 0, 0), ==, 1);
	g_assert_true (lrg_voxel_renderer_get_chunk_mesh (r, 3, 0, 0, &m, NULL));
	g_assert_true (lrg_voxel_mesh_data_get_bounds (m, lo, hi));
	g_assert_cmpfloat (hi[1], ==, 4.0f);
	scene_clear (&s);
}

/* make_fluid:
 * @id runs like water. */
static void
make_fluid (LrgVoxelBlockRegistry *reg,
            guint16                id)
{
	LrgVoxelFluidParams p;

	lrg_voxel_fluid_params_init (&p);
	lrg_voxel_block_registry_set_fluid (reg, id, &p);
}

/* lod_mesh:
 * The meshes of chunk (@cx, @cy, 0) at level @lod, made on this thread or
 * on a worker, and their eye far enough for that level. */
static void
lod_mesh (LrgVoxelWorld     *world,
          guint              lod,
          guint              workers,
          gint               cx,
          gint               cy,
          LrgVoxelMeshData **opaque,
          LrgVoxelMeshData **transparent,
          LrgVoxelRenderer **out)
{
	LrgVoxelRenderer *r = lrg_voxel_renderer_new (world);
	gfloat eye = (gfloat) (cx - (gint) lod) * 32.0f - 24.0f;

	lrg_voxel_renderer_set_mesh_budget (r, 1024);
	lrg_voxel_renderer_set_mesh_workers (r, workers);
	if (lod > 0)
		lrg_voxel_renderer_set_lod (r, lod, 1);
	lrg_voxel_renderer_remesh_all (r);
	lrg_voxel_renderer_update (r, eye, 80.0f, 16.0f);
	if (workers > 0)
		pump_async (r);
	*opaque = NULL;
	*transparent = NULL;
	if (lrg_voxel_renderer_get_chunk_mesh (r, cx, cy, 0, opaque, transparent))
		g_assert_cmpuint (lrg_voxel_renderer_get_chunk_lod (r, cx, cy, 0), ==, lod);
	*out = r;
}

/* test_lod_water:
 * A lake whose top layer is the lowest voxel of its chunk, as a sea at y 64
 * is: every level keeps its surface, at the height full detail has it, lets
 * it go on across chunks (no walls of water, no second surface in the chunk
 * below) and over shallows one deep. */
static void
test_lod_water (void)
{
	Scene s;
	LrgVoxelBlockRegistry *reg;
	guint16 water;
	guint   lod;
	guint   workers;

	scene_init (&s);
	reg = lrg_voxel_world_get_registry (s.world);
	water = lrg_voxel_block_registry_add (reg, "lake", NULL);
	lrg_voxel_block_registry_set_render_mode (reg, water, LRG_VOXEL_RENDER_LIQUID);
	make_fluid (reg, water);
	{
		g_autoptr(LrgVoxelEditBatch) batch = lrg_voxel_edit_batch_new ();

		/* x under 160 deep, beyond it one voxel over the sand */
		lrg_voxel_edit_batch_fill_box (batch, 0, 32, -32, 319, 40, 63, s.red);
		lrg_voxel_edit_batch_fill_box (batch, 0, 41, -32, 319, 63, 63, s.red);
		lrg_voxel_edit_batch_fill_box (batch, 0, 41, -32, 159, 63, 63, water);
		lrg_voxel_edit_batch_fill_box (batch, 0, 64, -32, 319, 64, 63, water);
		g_object_unref (lrg_voxel_edit_batch_apply (batch, s.world));
	}
	for (workers = 0; workers <= 2; workers += 2)
		for (lod = 0; lod <= 3; lod++)
		{
			gint cx;

			for (cx = 4; cx <= 7; cx += 3)   /* deep, shallow */
			{
				g_autoptr(LrgVoxelRenderer) r = NULL;
				LrgVoxelMeshData *op;
				LrgVoxelMeshData *tr;
				guint  f = 1u << lod;
				gfloat lo[3];
				gfloat hi[3];

				lod_mesh (s.world, lod, workers, cx, 2, &op, &tr, &r);
				g_assert_nonnull (tr);
				g_assert_true (lrg_voxel_mesh_data_get_bounds (tr, lo, hi));
				g_assert_cmpfloat (lo[0], ==, 0.0f);
				g_assert_cmpfloat (hi[0], ==, 32.0f);
				g_assert_cmpfloat_with_epsilon (hi[1], 0.92f, 0.02f);
				/* the surface from above and below and nothing else, except that
				 * a coarse mesh leaves a face against the bed in the next chunk
				 * (where nobody sees it) */
				if (lod > 0 && cx == 7)
					g_assert_cmpuint (lrg_voxel_mesh_data_get_index_count (tr), ==, 18 * (32 / f) * (32 / f));
				else
				{
					g_assert_cmpfloat_with_epsilon (lo[1], hi[1], 0.02f);
					g_assert_cmpuint (lrg_voxel_mesh_data_get_index_count (tr), ==, 12 * (32 / f) * (32 / f));
				}
			}
			{
				/* the chunk under it has no surface of its own */
				g_autoptr(LrgVoxelRenderer) r = NULL;
				LrgVoxelMeshData *op;
				LrgVoxelMeshData *tr;

				lod_mesh (s.world, lod, workers, 3, 1, &op, &tr, &r);
				g_assert_true (tr == NULL || lrg_voxel_mesh_data_get_index_count (tr) == 0);
				/* and its bed is there */
				g_assert_nonnull (op);
			}
		}
	scene_clear (&s);
}

/* test_lod_thin_layers:
 * Other thin layers at a distance: ice on a lake stays (without walls
 * between chunks), grass one voxel into the next chunk shows on the ground
 * below, and a roof one voxel thick does not vanish. */
static void
test_lod_thin_layers (void)
{
	Scene s;
	LrgVoxelBlockRegistry *reg;
	guint16 water;
	guint16 ice;
	guint   lod;

	scene_init (&s);
	reg = lrg_voxel_world_get_registry (s.world);
	water = lrg_voxel_block_registry_add (reg, "lake", NULL);
	lrg_voxel_block_registry_set_render_mode (reg, water, LRG_VOXEL_RENDER_LIQUID);
	make_fluid (reg, water);
	ice = lrg_voxel_block_registry_add (reg, "ice", NULL);
	lrg_voxel_block_registry_set_render_mode (reg, ice, LRG_VOXEL_RENDER_TRANSPARENT);
	{
		g_autoptr(LrgVoxelEditBatch) batch = lrg_voxel_edit_batch_new ();

		lrg_voxel_edit_batch_fill_box (batch, 0, 32, -32, 319, 63, 63, water);
		lrg_voxel_edit_batch_fill_box (batch, 0, 64, -32, 319, 64, 63, ice);
		/* a roof, high over it */
		lrg_voxel_edit_batch_fill_box (batch, 0, 85, -32, 319, 85, 63, s.red);
		g_object_unref (lrg_voxel_edit_batch_apply (batch, s.world));
	}
	for (lod = 1; lod <= 3; lod++)
	{
		g_autoptr(LrgVoxelRenderer) r = NULL;
		g_autoptr(LrgVoxelRenderer) below = NULL;
		LrgVoxelMeshData *op;
		LrgVoxelMeshData *tr;
		gfloat top = -1.0f;
		gfloat lo[3];
		gfloat hi[3];

		/* the roof, no thicker than a coarse voxel */
		lod_mesh (s.world, lod, 0, 5, 2, &op, &tr, &r);
		g_assert_nonnull (op);
		g_assert_true (lrg_voxel_mesh_data_get_bounds (op, lo, hi));
		g_assert_cmpfloat (lo[1], <=, 21.0f);
		g_assert_cmpfloat (hi[1], >=, 22.0f);
		g_assert_cmpfloat (hi[1] - lo[1], ==, (gfloat) (1u << lod));
		/* the ice, in this chunk or as the top of the one below */
		if (tr != NULL && lrg_voxel_mesh_data_get_bounds (tr, lo, hi))
			top = 64.0f + hi[1];
		else
		{
			lod_mesh (s.world, lod, 0, 5, 1, &op, &tr, &below);
			g_assert_nonnull (tr);
			g_assert_true (lrg_voxel_mesh_data_get_bounds (tr, lo, hi));
			top = 32.0f + hi[1];
		}
		g_assert_cmpfloat (top, >=, 64.0f);
		g_assert_cmpfloat (top, <=, 66.0f);
	}
	scene_clear (&s);
}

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

/* test_origin_offsets:
 * The render origin math, headless: with the default origin a chunk's
 * translation is the old float product bit for bit; with a far origin it
 * is the small exact difference (computed in double), not the difference
 * of two rounded floats; update_d meshes nearest first one million out. */
static void
test_origin_offsets (void)
{
	Scene  s;
	g_autoptr(LrgVoxelRenderer) r = NULL;
	gfloat  t[3];
	gdouble ox;
	gdouble oy;
	gdouble oz;
	gint    c;

	scene_init (&s);
	lrg_voxel_world_set_voxel_size (s.world, 0.1f);
	r = lrg_voxel_renderer_new (s.world);

	/* --- default origin: unchanged from plain world-space drawing --- */
	lrg_voxel_renderer_get_origin (r, &ox, &oy, &oz);
	g_assert_cmpfloat (ox, ==, 0.0);
	g_assert_cmpfloat (oy, ==, 0.0);
	g_assert_cmpfloat (oz, ==, 0.0);
	for (c = -300; c <= 300; c += 7)
	{
		lrg_voxel_renderer_get_chunk_offset (r, c, -c, c * 3, t);
		g_assert_cmpfloat (t[0], ==, (gfloat) (c * LRG_VOXEL_CHUNK_SIZE) * 0.1f);
		g_assert_cmpfloat (t[1], ==, (gfloat) (-c * LRG_VOXEL_CHUNK_SIZE) * 0.1f);
		g_assert_cmpfloat (t[2], ==, (gfloat) (c * 3 * LRG_VOXEL_CHUNK_SIZE) * 0.1f);
	}

	/* --- a far origin: exact small offsets --- */
	lrg_voxel_world_set_voxel_size (s.world, 1.0f);
	lrg_voxel_renderer_set_origin (r, 1000000.3, 64.0, -1000000.7);
	lrg_voxel_renderer_get_origin (r, &ox, NULL, &oz);
	g_assert_cmpfloat (ox, ==, 1000000.3);
	g_assert_cmpfloat (oz, ==, -1000000.7);
	/* chunk 31250 starts at x = 1000000; chunk -31251 at z = -1000032 */
	lrg_voxel_renderer_get_chunk_offset (r, 31250, 2, -31251, t);
	g_assert_cmpfloat_with_epsilon (t[0], -0.3f, 1e-7f);
	g_assert_cmpfloat (t[1], ==, 0.0f);
	g_assert_cmpfloat_with_epsilon (t[2], -31.3f, 4e-6f);
	/* a float subtraction would have been off by 0.0125 */
	g_assert_cmpfloat (fabsf ((1000000.0f - (gfloat) 1000000.3) - (-0.3f)), >, 0.01f);
	lrg_voxel_renderer_get_chunk_offset (r, 31251, 0, -31250, t);
	g_assert_cmpfloat_with_epsilon (t[0], 31.7f, 4e-6f);
	g_assert_cmpfloat_with_epsilon (t[1], -64.0f, 1e-7f);
	g_assert_cmpfloat_with_epsilon (t[2], 0.7f, 1e-7f);

	/* --- meshing priority with a double eye one million out --- */
	lrg_voxel_world_set_voxel (s.world, 1000001, 1, 1, s.red);
	lrg_voxel_world_set_voxel (s.world, 1000100, 1, 1, s.red);
	lrg_voxel_renderer_set_mesh_budget (r, 1);
	g_assert_cmpuint (lrg_voxel_renderer_update_d (r, 1000090.0, 0.0, 0.0), ==, 1);
	g_assert_true (lrg_voxel_renderer_get_chunk_mesh (r, 1000100 / LRG_VOXEL_CHUNK_SIZE, 0, 0, NULL, NULL));
	g_assert_false (lrg_voxel_renderer_get_chunk_mesh (r, 1000001 / LRG_VOXEL_CHUNK_SIZE, 0, 0, NULL, NULL));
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

/* test_gpu_far_origin:
 * The cube of test_gpu_draw moved one million voxels out on X and Z and
 * drawn with the render origin at the cube's centre: the camera at the
 * same render-space spot sees the same pixels as near the origin, the
 * opaque, transparent and caster paths cull and draw in render space,
 * and foreach_mesh hands out render-space matrices and boxes. */
typedef struct
{
	guint  near_origin;
	guint  far_away;
} FarCheck;

static void
far_foreach_check (gpointer      mesh,
                   gboolean      transparent,
                   const gfloat *matrix,
                   const gfloat *lo,
                   const gfloat *hi,
                   gpointer      user_data)
{
	FarCheck *c = user_data;
	guint     k;

	/* the far cube's chunks sit around the render origin; the cube at the
	 * world origin is half a million units away on X and Z */
	if (fabsf (matrix[12]) <= 16.0f)
	{
		c->near_origin++;
		for (k = 0; k < 3; k++)
		{
			g_assert_cmpfloat (fabsf (matrix[12 + k]), <=, 16.0f);
			g_assert_cmpfloat (lo[k], >=, -16.0f);
			g_assert_cmpfloat (hi[k], <=, 16.0f);
		}
	}
	else
	{
		c->far_away++;
		g_assert_cmpfloat_with_epsilon (fabsf (matrix[12]), 500000.0f, 32.0f);
		g_assert_cmpfloat_with_epsilon (fabsf (matrix[14]), 500000.0f, 32.0f);
	}
}

static void
test_gpu_far_origin (void)
{
	Scene s;
	g_autoptr(LrgVoxelRenderer) near = NULL;
	g_autoptr(LrgVoxelRenderer) far = NULL;
	Counts   a;
	Counts   b;
	FarCheck fc = { 0, 0 };
	LrgVoxelRendererStats st;
	gint     X0 = 1000000;  /* a multiple of the chunk size */
	gint     Z0 = -1000000;

	SKIP_WITHOUT_GL ();
	scene_init (&s);
	lrg_voxel_world_set_voxel_size (s.world, 0.5f);
	{
		g_autoptr(LrgVoxelEditBatch) batch = lrg_voxel_edit_batch_new ();

		lrg_voxel_edit_batch_fill_box (batch, -2, -2, -2, 1, 1, 1, s.red);
		lrg_voxel_edit_batch_fill_box (batch, X0 - 2, -2, Z0 - 2, X0 + 1, 1, Z0 + 1, s.red);
		g_object_unref (lrg_voxel_edit_batch_apply (batch, s.world));
	}
	near = lrg_voxel_renderer_new (s.world);
	far = lrg_voxel_renderer_new (s.world);
	lrg_voxel_renderer_set_mesh_budget (near, 64);
	lrg_voxel_renderer_set_mesh_budget (far, 64);
	lrg_voxel_renderer_set_view_distance (near, 100.0f);
	lrg_voxel_renderer_set_view_distance (far, 100.0f);
	lrg_voxel_renderer_update_d (near, 0.0, 0.0, 0.0);
	/* the first renderer took the world's dirty list: queue everything */
	lrg_voxel_renderer_remesh_all (far);
	lrg_voxel_renderer_update_d (far, (gdouble) X0 * 0.5, 0.0, (gdouble) Z0 * 0.5);

	/* the near cube from (0, 0, 6) */
	render (near, 0.0f, 0.0f, 6.0f, 0.0f, 0.0f, 0.0f, &a);
	g_assert_cmpuint (a.red, >, 1500);

	/* the far cube, origin at its centre: the same picture */
	lrg_voxel_renderer_set_origin (far, (gdouble) X0 * 0.5, 0.0, (gdouble) Z0 * 0.5);
	render (far, 0.0f, 0.0f, 6.0f, 0.0f, 0.0f, 0.0f, &b);
	g_assert_cmpuint (b.red, ==, a.red);
	lrg_voxel_renderer_get_stats (far, &st);
	g_assert_cmpuint (st.drawn, >=, 1);

	/* a fractional origin: the camera moves with it, so the cube is
	 * still in the middle of the view */
	lrg_voxel_renderer_set_origin (far, (gdouble) X0 * 0.5 + 0.37, 0.0, (gdouble) Z0 * 0.5 - 0.21);
	render (far, -0.37f, 0.0f, 6.21f, -0.37f, 0.0f, 0.21f, &b);
	g_assert_cmpuint (b.red, >, a.red - a.red / 20);
	g_assert_cmpuint (b.red, <, a.red + a.red / 20);

	/* looking away culls the far chunks in render space */
	lrg_voxel_renderer_set_origin (far, (gdouble) X0 * 0.5, 0.0, (gdouble) Z0 * 0.5);
	render (far, 0.0f, 0.0f, 6.0f, 0.0f, 0.0f, 12.0f, &b);
	g_assert_cmpuint (b.red, ==, 0);
	lrg_voxel_renderer_get_stats (far, &st);
	g_assert_cmpuint (st.drawn, ==, 0);
	g_assert_cmpuint (st.culled, >, 0);

	/* back at the default origin the same renderer draws plainly in
	 * world space: the near cube, and the far one is culled (the view
	 * distance is measured in render space) */
	lrg_voxel_renderer_set_origin (far, 0.0, 0.0, 0.0);
	render (far, 0.0f, 0.0f, 6.0f, 0.0f, 0.0f, 0.0f, &b);
	g_assert_cmpuint (b.red, ==, a.red);
	lrg_voxel_renderer_set_origin (far, (gdouble) X0 * 0.5, 0.0, (gdouble) Z0 * 0.5);

	/* foreach_mesh: render-space matrices and boxes */
	lrg_voxel_renderer_foreach_mesh (far, far_foreach_check, &fc);
	g_assert_cmpuint (fc.near_origin, ==, 8);
	g_assert_cmpuint (fc.far_away, ==, 8);

	lrg_voxel_renderer_release_gpu (near);
	lrg_voxel_renderer_release_gpu (far);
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

/* stripes_differ:
 * Draws once at each of two animation times from just over a fluid
 * surface (the view sees a fraction of one tile) and says how far the
 * red and green pixel counts moved. */
static guint
stripes_differ (LrgVoxelRenderer *r,
                gdouble           t1,
                gdouble           t2)
{
	Counts a;
	Counts b;

	lrg_voxel_renderer_set_animation_time (r, t1);
	render (r, 0.5f, 0.2f, 0.5f, 0.5f, -1.0f, 0.62f, &a);
	lrg_voxel_renderer_set_animation_time (r, t2);
	render (r, 0.5f, 0.2f, 0.5f, 0.5f, -1.0f, 0.62f, &b);
	return (guint) (ABS ((gint) a.red - (gint) b.red) + ABS ((gint) a.green - (gint) b.green));
}

/* test_gpu_fluid_scroll:
 * In texture-array mode a flowing fluid's surface texture moves with the
 * renderer's animation clock (0.27): seen from close above, a quarter
 * tile later the red and green stripes have changed places, while the
 * same time drawn twice gives the same picture; with both the built-in
 * array shader and the light set's. */
static void
test_gpu_fluid_scroll (void)
{
	Scene s;
	g_autoptr(LrgVoxelRenderer) r = NULL;
	g_autoptr(LrgLightSet)      lights = lrg_light_set_new ();
	g_autoptr(GrlColor)         amb = grl_color_new (255, 255, 255, 255);
	g_autoptr(GrlColor)         sun = grl_color_new (0, 0, 0, 255);
	g_autoptr(GrlVector3)       sdir = grl_vector3_new (0.0f, -1.0f, 0.0f);
	g_autofree gchar *dir = NULL;
	g_autofree gchar *path = NULL;
	LrgVoxelBlockRegistry *reg;
	LrgVoxelFluidParams p;
	guint16 flow;
	gint x;
	gint z;

	SKIP_WITHOUT_GL ();
	scene_init (&s);
	reg = lrg_voxel_world_get_registry (s.world);

	/* tile 0: horizontal stripes two rows high, red and green */
	dir = g_dir_make_tmp ("lrg-voxel-scroll-XXXXXX", NULL);
	path = g_build_filename (dir, "atlas.png", NULL);
	{
		Image img = GenImageColor (8, 8, (Color) { 230, 20, 20, 255 });
		gint row;

		for (row = 2; row < 8; row += 4)
			ImageDrawRectangle (&img, 0, row, 8, 2, (Color) { 20, 230, 20, 255 });
		g_assert_true (ExportImage (img, path));
		UnloadImage (img);
	}
	lrg_voxel_block_registry_set_atlas (reg, path, 1, 1);
	flow = lrg_voxel_block_registry_add (reg, "flow", NULL);
	lrg_voxel_block_registry_set_color (reg, flow, 255, 255, 255, 255);
	lrg_voxel_fluid_params_init (&p);
	p.current = 1.0;
	lrg_voxel_block_registry_set_fluid (reg, flow, &p);
	lrg_voxel_block_registry_set_tile (reg, flow, LRG_VOXEL_FACE_NONE, 0);
	/* a pool flowing towards +Z (opaque: the counts stay exact) */
	for (z = -2; z <= 3; z++)
		for (x = -2; x <= 3; x++)
			lrg_voxel_world_set_voxel_full (s.world, x, -1, z, flow,
			                                lrg_voxel_fluid_state_new (LRG_VOXEL_FLUID_FULL,
			                                                           LRG_VOXEL_FLUID_FLOW_POS_Z, FALSE));
	r = lrg_voxel_renderer_new (s.world);
	lrg_voxel_renderer_set_texture_array (r, TRUE);
	lrg_voxel_renderer_update (r, 0, 0, 0);
	lrg_voxel_renderer_set_animation_time (r, 3.0);
	g_assert_cmpfloat (lrg_voxel_renderer_get_animation_time (r), ==, 3.0);

	/* a quarter tile (a quarter second at 1 tile/s) swaps the stripes;
	 * the same moment twice draws the same; a whole tile later is the start */
	g_assert_cmpuint (stripes_differ (r, 0.0, 0.25), >, 2000);
	g_assert_cmpuint (stripes_differ (r, 0.25, 0.25), ==, 0);
	g_assert_cmpuint (stripes_differ (r, 0.0, 1.0), <, 50);

	/* the light set's shader scrolls the same way */
	if (lrg_light_set_get_shader (lights) != NULL)
	{
		lrg_light_set_set_ambient (lights, amb);
		lrg_light_set_set_directional (lights, sdir, sun);
		lrg_voxel_renderer_set_shader (r, lrg_light_set_get_shader (lights));
		lrg_light_set_apply (lights, 0.5, 0.2, 0.5);
		g_assert_cmpuint (stripes_differ (r, 0.0, 0.25), >, 2000);
		g_assert_cmpuint (stripes_differ (r, 0.5, 0.5), ==, 0);
		lrg_voxel_renderer_set_shader (r, NULL);
	}

	/* back on the window's clock */
	lrg_voxel_renderer_set_animation_time (r, NAN);
	g_assert_true (isfinite (lrg_voxel_renderer_get_animation_time (r)));

	lrg_voxel_renderer_release_gpu (r);
	g_remove (path);
	g_rmdir (dir);
	scene_clear (&s);
}

/* falls:
 * A water block (white, liquid) and two waterfalls onto red floors: one
 * at (2, 1..3, 2), one far away in chunk X 2 at (70, 1..3, 2). */
static guint16
falls (Scene *s)
{
	LrgVoxelBlockRegistry *reg = lrg_voxel_world_get_registry (s->world);
	LrgVoxelFluidParams p;
	guint16 water;
	gint    y;

	water = lrg_voxel_block_registry_add (reg, "water", NULL);
	lrg_voxel_block_registry_set_render_mode (reg, water, LRG_VOXEL_RENDER_LIQUID);
	lrg_voxel_block_registry_set_color (reg, water, 255, 255, 255, 200);
	lrg_voxel_fluid_params_init (&p);
	lrg_voxel_block_registry_set_fluid (reg, water, &p);
	lrg_voxel_world_set_voxel (s->world, 2, 0, 2, s->red);
	lrg_voxel_world_set_voxel (s->world, 70, 0, 2, s->red);
	for (y = 1; y <= 3; y++)
	{
		lrg_voxel_world_set_voxel_full (s->world, 2, y, 2, water,
		                                lrg_voxel_fluid_state_new (LRG_VOXEL_FLUID_FULL,
		                                                           LRG_VOXEL_FLUID_FLOW_DOWN, FALSE));
		lrg_voxel_world_set_voxel_full (s->world, 70, y, 2, water,
		                                lrg_voxel_fluid_state_new (LRG_VOXEL_FLUID_FULL,
		                                                           LRG_VOXEL_FLUID_FLOW_DOWN, FALSE));
	}
	return water;
}

/* test_fluid_emitters:
 * 0.28: the renderer hands over the emitters of the chunks it holds, in
 * voxel space (the far chunk's moved by its corner), only those within
 * the radius; nonsense gives none. */
static void
test_fluid_emitters (void)
{
	Scene s;
	g_autoptr(LrgVoxelRenderer) r = NULL;
	g_autoptr(GArray) near = NULL;
	g_autoptr(GArray) all = NULL;
	g_autoptr(GArray) none = NULL;
	g_autoptr(GArray) bad = NULL;
	const LrgVoxelFluidEmitter *em;
	guint i;
	gboolean far_seen = FALSE;

	scene_init (&s);
	falls (&s);
	r = lrg_voxel_renderer_new (s.world);
	lrg_voxel_renderer_set_mesh_budget (r, 64);
	lrg_voxel_renderer_update (r, 0.0f, 0.0f, 0.0f);

	near = lrg_voxel_renderer_collect_fluid_emitters (r, 2.0, 1.0, 2.0, 10.0);
	g_assert_cmpuint (near->len, ==, 1);
	em = &g_array_index (near, LrgVoxelFluidEmitter, 0);
	g_assert_cmpint (em->kind, ==, LRG_VOXEL_FLUID_EMITTER_IMPACT);
	g_assert_cmpfloat (em->x, ==, 2.5);
	g_assert_cmpfloat (em->y, ==, 1.0);

	all = lrg_voxel_renderer_collect_fluid_emitters (r, 36.0, 1.0, 2.0, 40.0);
	g_assert_cmpuint (all->len, ==, 2);
	for (i = 0; i < all->len; i++)
		if (g_array_index (all, LrgVoxelFluidEmitter, i).x == 70.5)
			far_seen = TRUE;
	g_assert_true (far_seen);

	none = lrg_voxel_renderer_collect_fluid_emitters (r, 36.0, 1.0, 2.0, 5.0);
	g_assert_cmpuint (none->len, ==, 0);
	bad = lrg_voxel_renderer_collect_fluid_emitters (r, NAN, 1.0, 2.0, 40.0);
	g_assert_cmpuint (bad->len, ==, 0);
	scene_clear (&s);
}

/* fx_pixels:
 * Draws only @fx (no world) from above, looking down at (@x, 0, 2) in
 * render space, and counts the pixels that are not background. */
static guint
fx_pixels (LrgVoxelFluidFx  *fx,
           LrgVoxelRenderer *r,
           gfloat            x)
{
	RenderTexture2D target = LoadRenderTexture (TARGET_W, TARGET_H);
	Camera3D        cam;
	Image           img;
	gint            px;
	gint            py;
	guint           lit = 0;

	memset (&cam, 0, sizeof (cam));
	cam.position = (Vector3) { x, 6.0f, 2.01f };
	cam.target = (Vector3) { x, 0.0f, 2.0f };
	cam.up = (Vector3) { 0.0f, 0.0f, -1.0f };
	cam.fovy = 45.0f;
	cam.projection = CAMERA_PERSPECTIVE;
	BeginTextureMode (target);
	ClearBackground ((Color) { 0, 0, 0, 255 });
	BeginMode3D (cam);
	lrg_voxel_fluid_fx_draw (fx, r);
	EndMode3D ();
	EndTextureMode ();
	img = LoadImageFromTexture (target.texture);
	for (py = 0; py < TARGET_H; py++)
		for (px = 0; px < TARGET_W; px++)
		{
			Color c = GetImageColor (img, px, py);

			if (c.r > 24 || c.g > 24 || c.b > 24)
				lit++;
		}
	UnloadImage (img);
	UnloadRenderTexture (target);
	return lit;
}

/* test_gpu_fluid_fx:
 * 0.28: a ring draws as a lit circle on the surface and droplets as
 * dots; nothing in flight draws nothing; with a render origin the same
 * effect is drawn around it (camera-relative). */
static void
test_gpu_fluid_fx (void)
{
	Scene s;
	g_autoptr(LrgVoxelRenderer) r = NULL;
	g_autoptr(LrgVoxelFluidFx)  fx = NULL;
	guint16 water;
	guint   ring;
	guint   moved;
	guint   drops;

	SKIP_WITHOUT_GL ();
	scene_init (&s);
	water = falls (&s);
	r = lrg_voxel_renderer_new (s.world);
	fx = lrg_voxel_fluid_fx_new (s.world);
	lrg_voxel_fluid_fx_set_ambient (fx, FALSE);

	g_assert_cmpuint (fx_pixels (fx, r, 6.0f), ==, 0);
	lrg_voxel_fluid_fx_ripple (fx, 6.0, 0.0, 2.0, water, 2.0f);
	lrg_voxel_fluid_fx_update (fx, 0.5f, NULL, 0.0, 0.0, 0.0);
	ring = fx_pixels (fx, r, 6.0f);
	g_assert_cmpuint (ring, >, 200);

	/* the same ring, 1000 voxels out, around a render origin there */
	lrg_voxel_fluid_fx_clear (fx);
	lrg_voxel_fluid_fx_ripple (fx, 1006.0, 0.0, 2.0, water, 2.0f);
	lrg_voxel_fluid_fx_update (fx, 0.5f, NULL, 0.0, 0.0, 0.0);
	lrg_voxel_renderer_set_origin (r, 1000.0, 0.0, 0.0);
	moved = fx_pixels (fx, r, 6.0f);
	g_assert_cmpuint (moved, >, ring - ring / 10);
	g_assert_cmpuint (moved, <, ring + ring / 10);
	lrg_voxel_renderer_set_origin (r, 0.0, 0.0, 0.0);

	/* droplets */
	lrg_voxel_fluid_fx_clear (fx);
	lrg_voxel_fluid_fx_splash (fx, 6.0, 1.0, 2.0, water, 2.0f);
	lrg_voxel_fluid_fx_update (fx, 0.05f, NULL, 0.0, 0.0, 0.0);
	g_assert_cmpuint (lrg_voxel_fluid_fx_get_particle_count (fx), >, 0);
	drops = fx_pixels (fx, r, 6.0f);
	g_assert_cmpuint (drops, >, 10);

	/* at night droplets in the open are darker, not gone */
	lrg_voxel_fluid_fx_set_daylight (fx, 0.0f);
	g_assert_cmpuint (fx_pixels (fx, r, 6.0f), <=, drops);
	g_clear_object (&fx);
	scene_clear (&s);
}

/* weather_pixels:
 * Draws only @fx (no world) seen from the side, looking along -Z at
 * (6, 3, 2) in render space, and counts the pixels that are not
 * background. */
static guint
weather_pixels (LrgVoxelWeatherFx *fx,
                LrgVoxelRenderer  *r)
{
	RenderTexture2D target = LoadRenderTexture (TARGET_W, TARGET_H);
	Camera3D        cam;
	Image           img;
	gint            px;
	gint            py;
	guint           lit = 0;

	memset (&cam, 0, sizeof (cam));
	cam.position = (Vector3) { 6.0f, 3.0f, 12.0f };
	cam.target = (Vector3) { 6.0f, 3.0f, 2.0f };
	cam.up = (Vector3) { 0.0f, 1.0f, 0.0f };
	cam.fovy = 60.0f;
	cam.projection = CAMERA_PERSPECTIVE;
	BeginTextureMode (target);
	ClearBackground ((Color) { 0, 0, 0, 255 });
	BeginMode3D (cam);
	lrg_voxel_weather_fx_draw (fx, r);
	EndMode3D ();
	EndTextureMode ();
	img = LoadImageFromTexture (target.texture);
	for (py = 0; py < TARGET_H; py++)
		for (px = 0; px < TARGET_W; px++)
		{
			Color c = GetImageColor (img, px, py);

			if (c.r > 24 || c.g > 24 || c.b > 24)
				lit++;
		}
	UnloadImage (img);
	UnloadRenderTexture (target);
	return lit;
}

/* test_gpu_weather_fx:
 * 0.30: rain draws as streaks and snow as flakes; nothing falling draws
 * nothing. */
static void
test_gpu_weather_fx (void)
{
	Scene s;
	g_autoptr(LrgVoxelRenderer)  r = NULL;
	g_autoptr(LrgVoxelWeatherFx) fx = NULL;
	guint rain;
	guint snow;

	SKIP_WITHOUT_GL ();
	scene_init (&s);
	r = lrg_voxel_renderer_new (s.world);
	fx = lrg_voxel_weather_fx_new (s.world);
	lrg_voxel_weather_fx_set_range (fx, 6.0);
	g_assert_cmpuint (weather_pixels (fx, r), ==, 0);

	lrg_voxel_weather_fx_set_precipitation (fx, LRG_VOXEL_PRECIPITATION_RAIN, 1.0f);
	lrg_voxel_weather_fx_update (fx, 0.1f, 6.0, 3.0, 2.0);
	g_assert_cmpuint (lrg_voxel_weather_fx_get_particle_count (fx), >, 0);
	rain = weather_pixels (fx, r);
	g_assert_cmpuint (rain, >, 50);

	lrg_voxel_weather_fx_clear (fx);
	lrg_voxel_weather_fx_set_precipitation (fx, LRG_VOXEL_PRECIPITATION_SNOW, 1.0f);
	lrg_voxel_weather_fx_update (fx, 0.1f, 6.0, 3.0, 2.0);
	snow = weather_pixels (fx, r);
	g_assert_cmpuint (snow, >, 50);

	lrg_voxel_weather_fx_set_precipitation (fx, LRG_VOXEL_PRECIPITATION_NONE, 0.0f);
	lrg_voxel_weather_fx_clear (fx);
	g_assert_cmpuint (weather_pixels (fx, r), ==, 0);
	g_clear_object (&fx);
	scene_clear (&s);
}

/* test_gpu_cutout:
 * 0.30: a cutout block's clear texels do not write depth in the opaque
 * pass: a red wall in a further chunk (drawn after the nearer one) shows
 * through a wall of clear cutout blocks, with the built-in array shader
 * and with the light set's. A cutoff of 0 brings back the old fault (the
 * clear colour where the wall should be). */
static void
test_gpu_cutout (void)
{
	Scene s;
	g_autoptr(LrgVoxelRenderer) r = NULL;
	g_autoptr(LrgLightSet)      lights = lrg_light_set_new ();
	g_autoptr(GrlColor)         amb = grl_color_new (255, 255, 255, 255);
	g_autofree gchar *dir = NULL;
	g_autofree gchar *path = NULL;
	LrgVoxelBlockRegistry *reg;
	guint16 leafy;
	Counts on;
	Counts off;

	SKIP_WITHOUT_GL ();
	scene_init (&s);
	reg = lrg_voxel_world_get_registry (s.world);

	/* a 2 x 1 atlas: tile 0 clear, tile 1 green */
	dir = g_dir_make_tmp ("lrg-voxel-cutout-XXXXXX", NULL);
	path = g_build_filename (dir, "atlas.png", NULL);
	{
		Image img = GenImageColor (16, 8, (Color) { 0, 0, 0, 0 });

		ImageDrawRectangle (&img, 8, 0, 8, 8, (Color) { 20, 230, 20, 255 });
		g_assert_true (ExportImage (img, path));
		UnloadImage (img);
	}
	lrg_voxel_block_registry_set_atlas (reg, path, 2, 1);
	leafy = lrg_voxel_block_registry_add (reg, "leafy", NULL);
	lrg_voxel_block_registry_set_render_mode (reg, leafy, LRG_VOXEL_RENDER_CUTOUT);
	lrg_voxel_block_registry_set_tile (reg, leafy, LRG_VOXEL_FACE_NONE, 0);
	{
		g_autoptr(LrgVoxelEditBatch) batch = lrg_voxel_edit_batch_new ();

		/* the clear wall in chunk z 0, the red one in chunk z 1 (drawn after) */
		lrg_voxel_edit_batch_fill_box (batch, -3, -3, 2, 2, 2, 2, leafy);
		lrg_voxel_edit_batch_fill_box (batch, -12, -12, 40, 11, 11, 40, s.red);
		g_object_unref (lrg_voxel_edit_batch_apply (batch, s.world));
	}
	r = lrg_voxel_renderer_new (s.world);
	g_assert_cmpfloat (lrg_voxel_renderer_get_alpha_cutoff (r), ==, 0.5f);
	lrg_voxel_renderer_set_texture_array (r, TRUE);
	lrg_voxel_renderer_update (r, 0, 0, 0);

	render (r, 0.0f, 0.0f, -8.0f, 0.0f, 0.0f, 40.0f, &on);
	lrg_voxel_renderer_set_alpha_cutoff (r, 0.0f);
	render (r, 0.0f, 0.0f, -8.0f, 0.0f, 0.0f, 40.0f, &off);
	/* the clear wall covers a large patch of the screen: through it, red */
	g_assert_cmpuint (on.red, >, off.red + 500);
	g_assert_cmpuint (off.background, >, on.background + 500);

	/* the light set's shader discards the same way */
	if (lrg_light_set_get_shader (lights) != NULL)
	{
		lrg_light_set_set_ambient (lights, amb);
		lrg_voxel_renderer_set_shader (r, lrg_light_set_get_shader (lights));
		lrg_light_set_apply (lights, 0.0, 0.0, -8.0);
		lrg_voxel_renderer_set_alpha_cutoff (r, 0.5f);
		render (r, 0.0f, 0.0f, -8.0f, 0.0f, 0.0f, 40.0f, &on);
		lrg_voxel_renderer_set_alpha_cutoff (r, 0.0f);
		render (r, 0.0f, 0.0f, -8.0f, 0.0f, 0.0f, 40.0f, &off);
		g_assert_cmpuint (on.red, >, off.red + 500);
		lrg_voxel_renderer_set_shader (r, NULL);
	}
	/* bad values fall back to the default, others are clamped */
	lrg_voxel_renderer_set_alpha_cutoff (r, NAN);
	g_assert_cmpfloat (lrg_voxel_renderer_get_alpha_cutoff (r), ==, 0.5f);
	lrg_voxel_renderer_set_alpha_cutoff (r, 7.0f);
	g_assert_cmpfloat (lrg_voxel_renderer_get_alpha_cutoff (r), ==, 1.0f);
	g_clear_object (&r);
	g_unlink (path);
	g_rmdir (dir);
	scene_clear (&s);
}

/* test_gpu_texture_array:
 * Texture-array mode draws the tile (green) on merged faces, untextured
 * blocks keep their colour (the white layer x red), with both the
 * built-in shader and the light set's; turning it off draws the atlas
 * again. */
static void
test_gpu_texture_array (void)
{
	Scene s;
	g_autoptr(LrgVoxelRenderer) r = NULL;
	g_autoptr(LrgLightSet)      lights = lrg_light_set_new ();
	g_autoptr(GrlColor)         amb = grl_color_new (200, 200, 200, 255);
	g_autoptr(GrlColor)         sun = grl_color_new (255, 255, 255, 255);
	g_autoptr(GrlVector3)       sdir = grl_vector3_new (0.0f, -0.5f, -1.0f);
	g_autofree gchar *dir = NULL;
	g_autofree gchar *path = NULL;
	LrgVoxelBlockRegistry *reg;
	Counts c;

	SKIP_WITHOUT_GL ();
	scene_init (&s);
	reg = lrg_voxel_world_get_registry (s.world);

	/* a 2 x 1 atlas of 8 px tiles: tile 0 red, tile 1 green */
	dir = g_dir_make_tmp ("lrg-voxel-array-XXXXXX", NULL);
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

		/* a 2 x 2 x 2 tiled cube: its faces merge in array mode */
		lrg_voxel_edit_batch_fill_box (batch, -1, -1, -1, 0, 0, 0, s.tiled);
		g_object_unref (lrg_voxel_edit_batch_apply (batch, s.world));
	}
	r = lrg_voxel_renderer_new (s.world);
	g_assert_false (lrg_voxel_renderer_get_texture_array (r));
	lrg_voxel_renderer_set_texture_array (r, TRUE);
	g_assert_true (lrg_voxel_mesher_get_texture_array (lrg_voxel_renderer_get_mesher (r)));
	lrg_voxel_renderer_update (r, 0, 0, 0);
	render (r, 0.0f, 0.0f, 5.0f, 0.0f, 0.0f, 0.0f, &c);
	/* the GL of the test display has texture arrays (GL 3.3) */
	g_assert_true (lrg_voxel_renderer_get_texture_array (r));
	g_assert_cmpuint (c.green, >, 1000);
	g_assert_cmpuint (c.red, ==, 0);

	/* an untextured block samples the white layer: its own red */
	{
		g_autoptr(LrgVoxelEditBatch) batch = lrg_voxel_edit_batch_new ();

		lrg_voxel_edit_batch_fill_box (batch, -1, -1, -1, 0, 0, 0, s.red);
		g_object_unref (lrg_voxel_edit_batch_apply (batch, s.world));
	}
	lrg_voxel_renderer_update (r, 0, 0, 0);
	render (r, 0.0f, 0.0f, 5.0f, 0.0f, 0.0f, 0.0f, &c);
	g_assert_cmpuint (c.red, >, 1000);
	g_assert_cmpuint (c.green, ==, 0);

	/* the light set's shader samples the array while the renderer draws */
	if (lrg_light_set_get_shader (lights) != NULL)
	{
		g_autoptr(LrgVoxelEditBatch) batch = lrg_voxel_edit_batch_new ();

		lrg_voxel_edit_batch_fill_box (batch, -1, -1, -1, 0, 0, 0, s.tiled);
		g_object_unref (lrg_voxel_edit_batch_apply (batch, s.world));
		lrg_voxel_renderer_update (r, 0, 0, 0);
		lrg_light_set_set_ambient (lights, amb);
		lrg_light_set_set_directional (lights, sdir, sun);
		lrg_voxel_renderer_set_shader (r, lrg_light_set_get_shader (lights));
		lrg_light_set_apply (lights, 0.0, 0.0, 5.0);
		render (r, 0.0f, 0.0f, 5.0f, 0.0f, 0.0f, 0.0f, &c);
		g_assert_cmpuint (c.green, >, 1000);
		g_assert_cmpuint (c.red, ==, 0);
		lrg_voxel_renderer_set_shader (r, NULL);
	}

	/* off again: the atlas path draws the same tile */
	lrg_voxel_renderer_set_texture_array (r, FALSE);
	g_assert_false (lrg_voxel_renderer_get_texture_array (r));
	lrg_voxel_renderer_update (r, 0, 0, 0);
	render (r, 0.0f, 0.0f, 5.0f, 0.0f, 0.0f, 0.0f, &c);
	g_assert_cmpuint (c.green, >, 1000);

	lrg_voxel_renderer_release_gpu (r);
	g_remove (path);
	g_rmdir (dir);
	scene_clear (&s);
}

/* test_gpu_occlusion_culling:
 * A cave sealed inside solid ground is not drawn for an eye above the
 * ground (the walk cannot pass the solid chunks), is drawn for an eye
 * inside it, and everything is drawn with culling off. Meshes the same
 * either way. */
static void
test_gpu_occlusion_culling (void)
{
	Scene s;
	g_autoptr(LrgVoxelRenderer) r = NULL;
	LrgVoxelRendererStats st;
	guint64 tris_off;
	guint64 tris_on;
	Counts c;

	SKIP_WITHOUT_GL ();
	scene_init (&s);
	{
		g_autoptr(LrgVoxelEditBatch) batch = lrg_voxel_edit_batch_new ();

		/* 3 x 3 x 3 chunks of solid ground under y = 0 ... */
		lrg_voxel_edit_batch_fill_box (batch, -32, -96, -32, 63, -1, 63, s.red);
		/* ... with a cave in the middle chunk, walls one voxel thick */
		lrg_voxel_edit_batch_fill_box (batch, 1, -63, 1, 30, -34, 30, LRG_VOXEL_AIR);
		/* and glass pillars in it, so the cave has its own faces */
		lrg_voxel_edit_batch_fill_box (batch, 10, -63, 10, 12, -40, 12, s.glass);
		g_object_unref (lrg_voxel_edit_batch_apply (batch, s.world));
	}
	r = lrg_voxel_renderer_new (s.world);
	lrg_voxel_renderer_set_mesh_budget (r, 256);
	lrg_voxel_renderer_set_view_distance (r, 300.0f);
	g_assert_false (lrg_voxel_renderer_get_occlusion_culling (r));
	lrg_voxel_renderer_update (r, 16.0f, 40.0f, 16.0f);

	/* off: the cave chunk is drawn too */
	render (r, 16.0f, 40.0f, 16.0f, 16.0f, -100.0f, 16.5f, &c);
	tris_off = lrg_voxel_renderer_get_drawn_triangles (r);
	g_assert_true (lrg_voxel_renderer_is_chunk_visible (r, 0, -2, 0));
	g_assert_cmpuint (tris_off, >, 0);

	/* on: the solid chunks seal the cave off */
	lrg_voxel_renderer_set_occlusion_culling (r, TRUE);
	g_assert_true (lrg_voxel_renderer_get_occlusion_culling (r));
	lrg_voxel_renderer_update (r, 16.0f, 40.0f, 16.0f);
	render (r, 16.0f, 40.0f, 16.0f, 16.0f, -100.0f, 16.5f, &c);
	tris_on = lrg_voxel_renderer_get_drawn_triangles (r);
	g_assert_false (lrg_voxel_renderer_is_chunk_visible (r, 0, -2, 0));
	g_assert_true (lrg_voxel_renderer_is_chunk_visible (r, 0, -1, 0));
	g_assert_cmpuint (tris_on, <, tris_off);
	lrg_voxel_renderer_get_stats (r, &st);
	g_assert_cmpuint (st.culled, >, 0);
	/* the ground's top is still there */
	g_assert_cmpuint (c.red, >, 1000);

	/* from inside the cave: the cave is drawn */
	render (r, 20.0f, -50.0f, 20.0f, 11.0f, -50.0f, 11.0f, &c);
	g_assert_true (lrg_voxel_renderer_is_chunk_visible (r, 0, -2, 0));
	g_assert_cmpuint (c.blue_tint + c.red, >, 1000);

	/* off again: everything */
	lrg_voxel_renderer_set_occlusion_culling (r, FALSE);
	render (r, 16.0f, 40.0f, 16.0f, 16.0f, -100.0f, 16.5f, &c);
	g_assert_cmpuint (lrg_voxel_renderer_get_drawn_triangles (r), ==, tris_off);

	/* 0.23: a chunk of cross blocks (plants) is open even in opaque mode:
	 * the walk passes it and reaches the cave */
	{
		LrgVoxelBlockRegistry *reg = lrg_voxel_world_get_registry (s.world);
		g_autoptr(LrgVoxelEditBatch) batch = lrg_voxel_edit_batch_new ();
		guint16 reeds = lrg_voxel_block_registry_add (reg, "reeds", NULL);

		lrg_voxel_block_registry_set_shape (reg, reeds, LRG_VOXEL_SHAPE_CROSS);
		g_assert_cmpint (lrg_voxel_block_registry_get_render_mode (reg, reeds), ==, LRG_VOXEL_RENDER_OPAQUE);
		lrg_voxel_edit_batch_fill_box (batch, 0, -32, 0, 31, -1, 31, reeds);
		g_object_unref (lrg_voxel_edit_batch_apply (batch, s.world));
		lrg_voxel_renderer_set_occlusion_culling (r, TRUE);
		lrg_voxel_renderer_update (r, 16.0f, 40.0f, 16.0f);
		render (r, 16.0f, 40.0f, 16.0f, 16.0f, -100.0f, 16.5f, &c);
		g_assert_true (lrg_voxel_renderer_is_chunk_visible (r, 0, -2, 0));
		lrg_voxel_renderer_set_occlusion_culling (r, FALSE);
	}
	lrg_voxel_renderer_release_gpu (r);
	scene_clear (&s);
}

/* test_gpu_shadow_sky_culling:
 * draw_casters() with shadow sky culling on (0.23) skips exactly the
 * sealed cave's chunk (the only sky-dark chunk with meshes) and counts
 * it as culled; off, it draws it. */
static void
test_gpu_shadow_sky_culling (void)
{
	Scene s;
	g_autoptr(LrgVoxelRenderer) r = NULL;
	LrgVoxelMeshData *cave = NULL;
	LrgVoxelRendererStats st;
	RenderTexture2D target;
	Camera3D cam;
	guint64 t0;
	guint64 off;
	guint64 on;
	guint   culled;

	SKIP_WITHOUT_GL ();
	sky_scene (&s, TRUE);
	r = lrg_voxel_renderer_new (s.world);
	lrg_voxel_renderer_set_mesh_budget (r, 1024);
	lrg_voxel_renderer_set_view_distance (r, 2000.0f);
	lrg_voxel_renderer_update (r, 16.0f, 300.0f, 16.0f);
	g_assert_true (lrg_voxel_renderer_get_chunk_mesh (r, -1, -3, -1, &cave, NULL));

	memset (&cam, 0, sizeof (cam));
	cam.position = (Vector3) { 16.0f, 300.0f, 16.0f };
	cam.target = (Vector3) { 16.0f, -100.0f, 16.5f };
	cam.up = (Vector3) { 0.0f, 1.0f, 0.0f };
	cam.fovy = 100.0f;
	cam.projection = CAMERA_PERSPECTIVE;
	target = LoadRenderTexture (TARGET_W, TARGET_H);
	BeginTextureMode (target);
	ClearBackground ((Color) { 0, 0, 0, 255 });
	BeginMode3D (cam);

	t0 = lrg_voxel_renderer_get_drawn_triangles (r);
	lrg_voxel_renderer_draw_casters (r, NULL);
	off = lrg_voxel_renderer_get_drawn_triangles (r) - t0;
	lrg_voxel_renderer_get_stats (r, &st);
	culled = st.culled;

	lrg_voxel_renderer_set_shadow_sky_culling (r, TRUE);
	t0 = lrg_voxel_renderer_get_drawn_triangles (r);
	lrg_voxel_renderer_draw_casters (r, NULL);
	on = lrg_voxel_renderer_get_drawn_triangles (r) - t0;
	lrg_voxel_renderer_get_stats (r, &st);

	EndMode3D ();
	EndTextureMode ();
	UnloadRenderTexture (target);

	g_assert_cmpuint (off, >, 0);
	g_assert_cmpuint (off - on, ==, lrg_voxel_mesh_data_get_index_count (cave) / 3);
	g_assert_cmpuint (st.culled, ==, culled + 1);
	lrg_voxel_renderer_release_gpu (r);
	scene_clear (&s);
}

/* test_gpu_tall_atlas:
 * An 8 x 16 atlas (128 tiles, as librecraft's): tile 100 (row 12, past
 * the first 64) reaches the screen in texture-array mode (129 layers)
 * and in atlas mode, on cubes and on cross blocks (0.23). */
static void
test_gpu_tall_atlas (void)
{
	Scene s;
	g_autoptr(LrgVoxelRenderer) r = NULL;
	g_autofree gchar *dir = NULL;
	g_autofree gchar *path = NULL;
	LrgVoxelBlockRegistry *reg;
	guint16 fern;
	Counts c;

	SKIP_WITHOUT_GL ();
	scene_init (&s);
	reg = lrg_voxel_world_get_registry (s.world);

	/* 8 px tiles, all red but tile 100 (column 4, row 12) green */
	dir = g_dir_make_tmp ("lrg-voxel-tall-XXXXXX", NULL);
	path = g_build_filename (dir, "atlas.png", NULL);
	{
		Image img = GenImageColor (64, 128, (Color) { 230, 20, 20, 255 });

		ImageDrawRectangle (&img, 32, 96, 8, 8, (Color) { 20, 230, 20, 255 });
		g_assert_true (ExportImage (img, path));
		UnloadImage (img);
	}
	lrg_voxel_block_registry_set_atlas (reg, path, 8, 16);
	lrg_voxel_block_registry_set_tile (reg, s.tiled, LRG_VOXEL_FACE_NONE, 100);
	fern = lrg_voxel_block_registry_add (reg, "fern", NULL);
	lrg_voxel_block_registry_set_render_mode (reg, fern, LRG_VOXEL_RENDER_CUTOUT);
	lrg_voxel_block_registry_set_shape (reg, fern, LRG_VOXEL_SHAPE_CROSS);
	lrg_voxel_block_registry_set_tile (reg, fern, LRG_VOXEL_FACE_NONE, 100);
	{
		g_autoptr(LrgVoxelEditBatch) batch = lrg_voxel_edit_batch_new ();

		lrg_voxel_edit_batch_fill_box (batch, -1, -1, -1, 0, 0, 0, s.tiled);
		g_object_unref (lrg_voxel_edit_batch_apply (batch, s.world));
	}
	r = lrg_voxel_renderer_new (s.world);
	lrg_voxel_renderer_set_texture_array (r, TRUE);
	lrg_voxel_renderer_update (r, 0, 0, 0);
	render (r, 0.0f, 0.0f, 5.0f, 0.0f, 0.0f, 0.0f, &c);
	g_assert_true (lrg_voxel_renderer_get_texture_array (r));
	g_assert_cmpuint (c.green, >, 1000);
	g_assert_cmpuint (c.red, ==, 0);

	/* ferns instead of the cube: the same tile on the crossed quads */
	{
		g_autoptr(LrgVoxelEditBatch) batch = lrg_voxel_edit_batch_new ();

		lrg_voxel_edit_batch_fill_box (batch, -1, -1, -1, 0, 0, 0, fern);
		g_object_unref (lrg_voxel_edit_batch_apply (batch, s.world));
	}
	lrg_voxel_renderer_update (r, 0, 0, 0);
	render (r, 0.0f, 0.0f, 5.0f, 0.0f, 0.0f, 0.0f, &c);
	g_assert_cmpuint (c.green, >, 200);
	g_assert_cmpuint (c.red, ==, 0);

	/* atlas mode: the same tile */
	lrg_voxel_renderer_set_texture_array (r, FALSE);
	lrg_voxel_renderer_update (r, 0, 0, 0);
	render (r, 0.0f, 0.0f, 5.0f, 0.0f, 0.0f, 0.0f, &c);
	g_assert_cmpuint (c.green, >, 200);
	g_assert_cmpuint (c.red, ==, 0);
	{
		g_autoptr(LrgVoxelEditBatch) batch = lrg_voxel_edit_batch_new ();

		lrg_voxel_edit_batch_fill_box (batch, -1, -1, -1, 0, 0, 0, s.tiled);
		g_object_unref (lrg_voxel_edit_batch_apply (batch, s.world));
	}
	lrg_voxel_renderer_update (r, 0, 0, 0);
	render (r, 0.0f, 0.0f, 5.0f, 0.0f, 0.0f, 0.0f, &c);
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
	g_test_add_func ("/voxel/render/async-meshing", test_async_meshing);
	g_test_add_func ("/voxel/render/lod", test_lod);
	g_test_add_func ("/voxel/render/lod-drops-crosses", test_lod_drops_crosses);
	g_test_add_func ("/voxel/render/lod-water", test_lod_water);
	g_test_add_func ("/voxel/render/lod-thin-layers", test_lod_thin_layers);
	g_test_add_func ("/voxel/render/shadow-sky-culling", test_shadow_sky_culling);
	g_test_add_func ("/voxel/render/external-meshes", test_external_meshes);
	g_test_add_func ("/voxel/render/origin-offsets", test_origin_offsets);
	g_test_add_func ("/voxel/render/fluid-emitters", test_fluid_emitters);
	g_test_add_func ("/voxel/render/gpu-draw", test_gpu_draw);
	g_test_add_func ("/voxel/render/gpu-foreach-mesh", test_gpu_foreach_mesh);
	g_test_add_func ("/voxel/render/gpu-far-origin", test_gpu_far_origin);
	g_test_add_func ("/voxel/render/gpu-light-set", test_gpu_light_set);
	g_test_add_func ("/voxel/render/gpu-atlas", test_gpu_atlas);
	g_test_add_func ("/voxel/render/gpu-texture-array", test_gpu_texture_array);
	g_test_add_func ("/voxel/render/gpu-fluid-scroll", test_gpu_fluid_scroll);
	g_test_add_func ("/voxel/render/gpu-fluid-fx", test_gpu_fluid_fx);
	g_test_add_func ("/voxel/render/gpu-weather-fx", test_gpu_weather_fx);
	g_test_add_func ("/voxel/render/gpu-cutout", test_gpu_cutout);
	g_test_add_func ("/voxel/render/gpu-occlusion-culling", test_gpu_occlusion_culling);
	g_test_add_func ("/voxel/render/gpu-shadow-sky-culling", test_gpu_shadow_sky_culling);
	g_test_add_func ("/voxel/render/gpu-tall-atlas", test_gpu_tall_atlas);

	ret = g_test_run ();
	g_clear_object (&test_window);
	return ret;
}
