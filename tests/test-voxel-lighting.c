/* test-voxel-lighting.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgVoxelLighting: open sky, overhangs, block light falloff, crossing
 * chunk borders, opacity, a roof loaded after the cave below it, open
 * sky off, the uniform fast paths, the edit signal, order independence,
 * incremental edits against relighting from scratch, emitters and light
 * set sync, and streaming with lighting.
 */

#include <math.h>
#include <string.h>
#include <stdlib.h>
#include <libregnum.h>

typedef struct
{
	LrgVoxelWorld *world;
	guint16        stone;
	guint16        torch;
	guint16        water;
	guint16        leaves;
	guint16        glass;
} Scene;

static void
scene_init (Scene *s)
{
	LrgVoxelBlockRegistry *reg;

	s->world = lrg_voxel_world_new ();
	reg = lrg_voxel_world_get_registry (s->world);
	s->stone = lrg_voxel_block_registry_add (reg, "stone", NULL);
	s->torch = lrg_voxel_block_registry_add (reg, "torch", NULL);
	lrg_voxel_block_registry_set_render_mode (reg, s->torch, LRG_VOXEL_RENDER_CUTOUT);
	lrg_voxel_block_registry_set_light_opacity (reg, s->torch, 0);
	lrg_voxel_block_registry_set_emission (reg, s->torch, 14);
	lrg_voxel_block_registry_set_color (reg, s->torch, 255, 200, 120, 255);
	s->water = lrg_voxel_block_registry_add (reg, "water", NULL);
	lrg_voxel_block_registry_set_render_mode (reg, s->water, LRG_VOXEL_RENDER_LIQUID);
	s->leaves = lrg_voxel_block_registry_add (reg, "leaves", NULL);
	lrg_voxel_block_registry_set_render_mode (reg, s->leaves, LRG_VOXEL_RENDER_CUTOUT);
	s->glass = lrg_voxel_block_registry_add (reg, "glass", NULL);
	lrg_voxel_block_registry_set_render_mode (reg, s->glass, LRG_VOXEL_RENDER_TRANSPARENT);
	lrg_voxel_block_registry_set_light_opacity (reg, s->glass, 0);
}

static void
scene_clear (Scene *s)
{
	g_clear_object (&s->world);
}

/* load_box:
 * Loads empty chunks over a box of chunk coordinates. */
static void
load_box (LrgVoxelWorld *world,
          gint           cx0,
          gint           cx1,
          gint           cy0,
          gint           cy1,
          gint           cz0,
          gint           cz1)
{
	gint cx;
	gint cy;
	gint cz;

	for (cz = cz0; cz <= cz1; cz++)
		for (cy = cy0; cy <= cy1; cy++)
			for (cx = cx0; cx <= cx1; cx++)
				lrg_voxel_world_ensure_chunk (world, cx, cy, cz);
}

static guint
sky (LrgVoxelWorld *world,
     gint           x,
     gint           y,
     gint           z)
{
	return lrg_voxel_world_get_light (world, x, y, z) >> 4;
}

static guint
blk (LrgVoxelWorld *world,
     gint           x,
     gint           y,
     gint           z)
{
	return lrg_voxel_world_get_light (world, x, y, z) & 15;
}

static void
test_open_sky_and_overhang (void)
{
	Scene s;
	g_autoptr(LrgVoxelLighting) light = NULL;
	g_autoptr(LrgVoxelEditBatch) b = lrg_voxel_edit_batch_new ();

	scene_init (&s);
	load_box (s.world, 0, 1, -1, 0, 0, 1);
	/* ground: y -32 .. 0 stone; a roof slab at y = 10 over x, z 10 .. 30 */
	lrg_voxel_edit_batch_fill_box (b, 0, -32, 0, 63, 0, 63, s.stone);
	lrg_voxel_edit_batch_fill_box (b, 10, 10, 10, 30, 10, 30, s.stone);
	g_object_unref (lrg_voxel_edit_batch_apply (b, s.world));
	light = lrg_voxel_lighting_new (s.world);
	g_assert_true (lrg_voxel_lighting_get_world (light) == s.world);
	g_assert_false (lrg_voxel_lighting_is_idle (light));
	lrg_voxel_lighting_light_all (light);
	g_assert_true (lrg_voxel_lighting_is_idle (light));

	/* open air is fully sky lit, ground is dark */
	g_assert_cmpuint (sky (s.world, 50, 5, 50), ==, 15);
	g_assert_cmpuint (sky (s.world, 50, 1, 50), ==, 15);
	g_assert_cmpuint (sky (s.world, 50, 0, 50), ==, 0);
	g_assert_cmpuint (sky (s.world, 50, -5, 50), ==, 0);
	/* under the roof light leaks in from the sides: dimmer towards the middle */
	g_assert_cmpuint (sky (s.world, 20, 5, 20), <, sky (s.world, 11, 5, 20));
	g_assert_cmpuint (sky (s.world, 10, 5, 20), ==, 14);
	g_assert_cmpuint (sky (s.world, 11, 5, 20), ==, 13);
	g_assert_cmpuint (sky (s.world, 20, 5, 20), ==, 15 - 11);
	/* above the roof: full */
	g_assert_cmpuint (sky (s.world, 20, 11, 20), ==, 15);
	scene_clear (&s);
}

static void
test_block_light_and_borders (void)
{
	Scene s;
	g_autoptr(LrgVoxelLighting) light = NULL;
	g_autoptr(LrgVoxelEditBatch) b = lrg_voxel_edit_batch_new ();
	gint d;

	scene_init (&s);
	load_box (s.world, 0, 1, 0, 0, 0, 0);
	/* a sealed stone room spanning two chunks, a torch at its x = 31 edge */
	lrg_voxel_edit_batch_fill_box (b, 0, 0, 0, 63, 31, 31, s.stone);
	lrg_voxel_edit_batch_fill_box (b, 1, 10, 10, 62, 12, 12, LRG_VOXEL_AIR);
	lrg_voxel_edit_batch_set (b, 31, 11, 11, s.torch);
	g_object_unref (lrg_voxel_edit_batch_apply (b, s.world));
	light = lrg_voxel_lighting_new (s.world);
	lrg_voxel_lighting_light_all (light);

	g_assert_cmpuint (blk (s.world, 31, 11, 11), ==, 14);
	/* falloff along the tunnel in both directions, across the chunk border */
	for (d = 1; d <= 16; d++)
	{
		guint want = (d < 14) ? (guint) (14 - d) : 0;

		g_assert_cmpuint (blk (s.world, 31 + d, 11, 11), ==, want);
		g_assert_cmpuint (blk (s.world, 31 - d, 11, 11), ==, want);
	}
	/* sealed: no sky */
	g_assert_cmpuint (sky (s.world, 40, 11, 11), ==, 0);
	/* stone holds no light */
	g_assert_cmpuint (blk (s.world, 31, 9, 11), ==, 0);
	scene_clear (&s);
}

static void
test_opacity (void)
{
	Scene s;
	g_autoptr(LrgVoxelLighting) light = NULL;
	g_autoptr(LrgVoxelEditBatch) b = lrg_voxel_edit_batch_new ();

	scene_init (&s);
	load_box (s.world, 0, 0, 0, 0, 0, 0);
	/* a water column, a leaf column and a glass column in stone */
	lrg_voxel_edit_batch_fill_box (b, 0, 0, 0, 31, 20, 31, s.stone);
	lrg_voxel_edit_batch_fill_box (b, 5, 10, 5, 5, 20, 5, s.water);
	lrg_voxel_edit_batch_fill_box (b, 10, 10, 10, 10, 20, 10, s.leaves);
	lrg_voxel_edit_batch_fill_box (b, 15, 10, 15, 15, 20, 15, s.glass);
	g_object_unref (lrg_voxel_edit_batch_apply (b, s.world));
	light = lrg_voxel_lighting_new (s.world);
	lrg_voxel_lighting_light_all (light);

	/* water costs 1 + 2 per voxel, leaves 1 + 1, glass passes 15 straight down */
	g_assert_cmpuint (sky (s.world, 5, 20, 5), ==, 12);
	g_assert_cmpuint (sky (s.world, 5, 19, 5), ==, 9);
	g_assert_cmpuint (sky (s.world, 10, 20, 10), ==, 13);
	g_assert_cmpuint (sky (s.world, 10, 19, 10), ==, 11);
	g_assert_cmpuint (sky (s.world, 15, 10, 15), ==, 15);
	scene_clear (&s);
}

static void
test_roof_arrives_later (void)
{
	Scene s;
	g_autoptr(LrgVoxelLighting) light = NULL;
	g_autoptr(LrgVoxelChunk)    roof = lrg_voxel_chunk_new_uniform (0);

	scene_init (&s);
	light = lrg_voxel_lighting_new (s.world);
	/* an empty cave chunk alone: it sees open sky */
	lrg_voxel_world_ensure_chunk (s.world, 0, -1, 0);
	lrg_voxel_lighting_light_all (light);
	g_assert_cmpuint (sky (s.world, 5, -10, 5), ==, 15);

	/* the solid chunk above it loads: the cave goes dark */
	lrg_voxel_chunk_fill (roof, s.stone);
	lrg_voxel_world_insert_chunk (s.world, 0, 0, 0, roof);
	lrg_voxel_lighting_light_all (light);
	g_assert_cmpuint (sky (s.world, 5, -10, 5), ==, 0);
	g_assert_cmpuint (sky (s.world, 31, -32, 31), ==, 0);

	/* dig a shaft: light falls down it, then spreads into the cave */
	{
		gint y;

		for (y = 31; y >= 0; y--)
			lrg_voxel_world_set_voxel (s.world, 5, y, 5, LRG_VOXEL_AIR);
	}
	lrg_voxel_lighting_light_all (light);
	g_assert_cmpuint (sky (s.world, 5, 0, 5), ==, 15);
	g_assert_cmpuint (sky (s.world, 5, -20, 5), ==, 15);
	g_assert_cmpuint (sky (s.world, 8, -20, 5), ==, 12);
	scene_clear (&s);
}

static void
test_closed_sky_and_fast_paths (void)
{
	Scene s;
	g_autoptr(LrgVoxelLighting) light = NULL;
	g_autoptr(LrgVoxelChunk)    solid = lrg_voxel_chunk_new ();
	LrgVoxelLightingStats st;

	scene_init (&s);
	light = lrg_voxel_lighting_new (s.world);
	lrg_voxel_lighting_set_open_sky (light, FALSE);
	g_assert_false (lrg_voxel_lighting_get_open_sky (light));
	lrg_voxel_lighting_set_budget (light, 10);
	g_assert_cmpuint (lrg_voxel_lighting_get_budget (light), ==, 1024);

	lrg_voxel_world_ensure_chunk (s.world, 0, 0, 0);
	lrg_voxel_chunk_fill (solid, s.stone);
	lrg_voxel_world_insert_chunk (s.world, 1, 0, 0, solid);
	lrg_voxel_lighting_light_all (light);
	g_assert_cmpuint (sky (s.world, 5, 5, 5), ==, 0);
	g_assert_true (lrg_voxel_chunk_has_light (lrg_voxel_world_get_chunk (s.world, 1, 0, 0)));
	g_assert_cmpuint (lrg_voxel_world_get_light (s.world, 40, 5, 5), ==, 0);
	lrg_voxel_lighting_get_stats (light, &st);
	g_assert_cmpuint (st.lit_chunks, ==, 2);
	g_assert_cmpuint (st.pending_chunks, ==, 0);
	g_assert_cmpuint (st.queued, ==, 0);
	scene_clear (&s);
}

/* light_snapshot:
 * Every loaded chunk's light, concatenated in sorted chunk order. */
static GByteArray *
light_snapshot (LrgVoxelWorld *world)
{
	g_autoptr(GArray) coords = lrg_voxel_world_get_chunk_coords (world);
	GByteArray *out = g_byte_array_new ();
	guint i;

	for (i = 0; i + 2 < coords->len; i += 3)
	{
		LrgVoxelChunk *c = lrg_voxel_world_get_chunk (world, g_array_index (coords, gint, i),
		                                              g_array_index (coords, gint, i + 1),
		                                              g_array_index (coords, gint, i + 2));

		g_byte_array_append (out, lrg_voxel_chunk_get_light_data (c), LRG_VOXEL_CHUNK_VOLUME);
	}
	return out;
}

/* random_scene:
 * Hills of stone with caves, overhangs, water, leaves and torches. */
static void
random_scene (Scene   *s,
              guint32  seed,
              gboolean reversed)
{
	g_autoptr(GRand) rand = g_rand_new_with_seed (seed);
	g_autoptr(LrgVoxelWorld) source = lrg_voxel_world_new ();
	g_autoptr(GArray) coords = NULL;
	gint x;
	gint y;
	gint z;
	guint i;

	lrg_voxel_world_set_registry (source, lrg_voxel_world_get_registry (s->world));
	for (z = 0; z < 64; z++)
		for (x = 0; x < 64; x++)
		{
			gint h = 20 + (gint) (8.0 * sin (x * 0.2) * cos (z * 0.17));

			for (y = -10; y <= h; y++)
				lrg_voxel_world_set_voxel (source, x, y, z, s->stone);
		}
	for (i = 0; i < 400; i++)
	{
		gint   kx = g_rand_int_range (rand, 0, 64);
		gint   ky = g_rand_int_range (rand, -10, 40);
		gint   kz = g_rand_int_range (rand, 0, 64);
		guint  k = (guint) g_rand_int_range (rand, 0, 10);
		guint16 id = (k < 5) ? LRG_VOXEL_AIR : (k < 6) ? s->torch : (k < 7) ? s->water :
		             (k < 8) ? s->leaves : s->stone;

		lrg_voxel_world_set_voxel (source, kx, ky, kz, id);
	}
	/* copy chunks into the scene world in forward or reverse order */
	coords = lrg_voxel_world_get_chunk_coords (source);
	for (i = 0; i + 2 < coords->len; i += 3)
	{
		guint j = reversed ? coords->len - 3 - i : i;
		gint  c[3] = { g_array_index (coords, gint, j), g_array_index (coords, gint, j + 1),
		               g_array_index (coords, gint, j + 2) };
		g_autoptr(LrgVoxelChunk) copy = lrg_voxel_chunk_copy (lrg_voxel_world_get_chunk (source, c[0], c[1], c[2]));

		lrg_voxel_world_insert_chunk (s->world, c[0], c[1], c[2], copy);
	}
}

static void
test_order_independent (void)
{
	Scene a;
	Scene b;
	g_autoptr(GByteArray) la = NULL;
	g_autoptr(GByteArray) lb = NULL;

	/* lit as chunks arrive one by one, in opposite orders */
	scene_init (&a);
	scene_init (&b);
	{
		g_autoptr(LrgVoxelLighting) light_a = lrg_voxel_lighting_new (a.world);
		g_autoptr(LrgVoxelLighting) light_b = lrg_voxel_lighting_new (b.world);

		random_scene (&a, 5, FALSE);
		random_scene (&b, 5, TRUE);
		lrg_voxel_lighting_light_all (light_a);
		lrg_voxel_lighting_light_all (light_b);
		la = light_snapshot (a.world);
		lb = light_snapshot (b.world);
	}
	g_assert_cmpmem (la->data, la->len, lb->data, lb->len);
	scene_clear (&a);
	scene_clear (&b);
}

static void
test_incremental_matches_scratch (void)
{
	Scene s;
	g_autoptr(LrgVoxelLighting) light = NULL;
	g_autoptr(GRand) rand = g_rand_new_with_seed (99);
	guint round;

	scene_init (&s);
	random_scene (&s, 11, FALSE);
	light = lrg_voxel_lighting_new (s.world);
	lrg_voxel_lighting_light_all (light);

	/*
	 * Rounds of random edits (digging, building, torches, water), each
	 * relit incrementally, must equal lighting the edited world from
	 * scratch: this is the test of the darkening queue.
	 */
	for (round = 0; round < 6; round++)
	{
		g_autoptr(GByteArray) incremental = NULL;
		g_autoptr(GByteArray) scratch = NULL;
		guint i;

		for (i = 0; i < 60; i++)
		{
			gint    x = g_rand_int_range (rand, 0, 64);
			gint    y = g_rand_int_range (rand, -10, 40);
			gint    z = g_rand_int_range (rand, 0, 64);
			guint   k = (guint) g_rand_int_range (rand, 0, 8);
			guint16 id = (k < 3) ? LRG_VOXEL_AIR : (k < 4) ? s.torch : (k < 5) ? s.water :
			             (k < 6) ? s.glass : s.stone;

			lrg_voxel_world_set_voxel (s.world, x, y, z, id);
		}
		lrg_voxel_lighting_light_all (light);
		incremental = light_snapshot (s.world);
		lrg_voxel_lighting_relight_all (light);
		lrg_voxel_lighting_light_all (light);
		scratch = light_snapshot (s.world);
		g_assert_cmpmem (incremental->data, incremental->len, scratch->data, scratch->len);
	}
	scene_clear (&s);
}

/* test_threaded_matches:
 * The light thread lights a world exactly as the world's thread does:
 * chunks arriving one by one, then rounds of edits, then a chunk replaced
 * and one unloaded while light is on its way; emitters come back too. */
static void
test_threaded_matches (void)
{
	Scene a;
	Scene b;
	g_autoptr(GRand) rand = g_rand_new_with_seed (7);
	guint round;

	scene_init (&a);
	scene_init (&b);
	{
		g_autoptr(LrgVoxelLighting) sync = lrg_voxel_lighting_new (a.world);
		g_autoptr(LrgVoxelLighting) thr = lrg_voxel_lighting_new (b.world);
		LrgVoxelLightingStats st;

		g_assert_false (lrg_voxel_lighting_get_threaded (thr));
		lrg_voxel_lighting_set_threaded (thr, TRUE);
		g_assert_true (lrg_voxel_lighting_get_threaded (thr));
		random_scene (&a, 21, FALSE);
		random_scene (&b, 21, FALSE);
		lrg_voxel_lighting_light_all (sync);
		lrg_voxel_lighting_light_all (thr);
		g_assert_true (lrg_voxel_lighting_is_idle (thr));
		{
			g_autoptr(GByteArray) la = light_snapshot (a.world);
			g_autoptr(GByteArray) lb = light_snapshot (b.world);

			g_assert_cmpmem (la->data, la->len, lb->data, lb->len);
		}
		{
			g_autoptr(GArray) ea = lrg_voxel_lighting_get_emitters (sync, 32.0, 20.0, 32.0, 200.0, 1000);
			g_autoptr(GArray) eb = lrg_voxel_lighting_get_emitters (thr, 32.0, 20.0, 32.0, 200.0, 1000);

			g_assert_cmpuint (ea->len, ==, eb->len);
			g_assert_cmpuint (ea->len, >, 0);
		}

		for (round = 0; round < 4; round++)
		{
			guint i;

			for (i = 0; i < 50; i++)
			{
				gint    x = g_rand_int_range (rand, 0, 64);
				gint    y = g_rand_int_range (rand, -10, 40);
				gint    z = g_rand_int_range (rand, 0, 64);
				guint   k = (guint) g_rand_int_range (rand, 0, 8);
				guint16 id = (k < 3) ? LRG_VOXEL_AIR : (k < 4) ? a.torch : (k < 5) ? a.water :
				             (k < 6) ? a.glass : a.stone;

				lrg_voxel_world_set_voxel (a.world, x, y, z, id);
				lrg_voxel_world_set_voxel (b.world, x, y, z, id);
				/* the world's thread keeps going while the light thread works */
				if (i % 10 == 0)
					lrg_voxel_lighting_update (thr);
			}
			lrg_voxel_lighting_light_all (sync);
			lrg_voxel_lighting_light_all (thr);
			{
				g_autoptr(GByteArray) la = light_snapshot (a.world);
				g_autoptr(GByteArray) lb = light_snapshot (b.world);

				g_assert_cmpmem (la->data, la->len, lb->data, lb->len);
			}
		}

		/* a chunk replaced and one unloaded with light on its way */
		{
			g_autoptr(LrgVoxelChunk) ca = lrg_voxel_chunk_copy (lrg_voxel_world_get_chunk (a.world, 0, 0, 0));
			g_autoptr(LrgVoxelChunk) cb = lrg_voxel_chunk_copy (lrg_voxel_world_get_chunk (b.world, 0, 0, 0));

			lrg_voxel_chunk_set (ca, 5, 5, 5, a.torch);
			lrg_voxel_chunk_set (cb, 5, 5, 5, b.torch);
			lrg_voxel_world_insert_chunk (a.world, 0, 0, 0, ca);
			lrg_voxel_world_insert_chunk (b.world, 0, 0, 0, cb);
			lrg_voxel_lighting_update (thr);
			lrg_voxel_world_remove_chunk (a.world, 1, 0, 1);
			lrg_voxel_world_remove_chunk (b.world, 1, 0, 1);
			lrg_voxel_lighting_light_all (sync);
			lrg_voxel_lighting_light_all (thr);
			{
				g_autoptr(GByteArray) la = light_snapshot (a.world);
				g_autoptr(GByteArray) lb = light_snapshot (b.world);

				g_assert_cmpmem (la->data, la->len, lb->data, lb->len);
			}
		}
		lrg_voxel_lighting_get_stats (thr, &st);
		g_assert_cmpuint (st.pending_chunks, ==, 0);
		g_assert_cmpuint (st.lit_chunks, >, 0);

		/* back on this thread: lit from scratch, like the other world lit
		 * from scratch (incremental light keeps what came through the
		 * unloaded chunk, scratch light does not) */
		lrg_voxel_lighting_set_threaded (thr, FALSE);
		lrg_voxel_lighting_light_all (thr);
		lrg_voxel_lighting_relight_all (sync);
		lrg_voxel_lighting_light_all (sync);
		{
			g_autoptr(GByteArray) la = light_snapshot (a.world);
			g_autoptr(GByteArray) lb = light_snapshot (b.world);

			g_assert_cmpmem (la->data, la->len, lb->data, lb->len);
		}
		/* and threaded again, dropped with work in flight */
		lrg_voxel_lighting_set_threaded (thr, TRUE);
		lrg_voxel_world_set_voxel (b.world, 3, 3, 3, b.torch);
	}
	scene_clear (&a);
	scene_clear (&b);
}

static void
test_marks_dirty (void)
{
	Scene s;
	g_autoptr(LrgVoxelLighting) light = NULL;
	g_autoptr(GArray) dirty = NULL;

	scene_init (&s);
	load_box (s.world, 0, 1, 0, 0, 0, 0);
	light = lrg_voxel_lighting_new (s.world);
	lrg_voxel_lighting_light_all (light);
	g_clear_pointer (&dirty, g_array_unref);
	dirty = lrg_voxel_world_take_dirty_chunks (s.world);

	/* a torch near the border relights both chunks: both re-mesh */
	lrg_voxel_world_set_voxel (s.world, 30, 5, 5, s.torch);
	g_clear_pointer (&dirty, g_array_unref);
	dirty = lrg_voxel_world_take_dirty_chunks (s.world);
	lrg_voxel_lighting_light_all (light);
	g_clear_pointer (&dirty, g_array_unref);
	dirty = lrg_voxel_world_take_dirty_chunks (s.world);
	g_assert_cmpuint (dirty->len, ==, 6);
	g_assert_cmpuint (blk (s.world, 33, 5, 5), ==, 11);
	scene_clear (&s);
}

static void
test_emitters_and_light_set (void)
{
	Scene s;
	g_autoptr(LrgVoxelLighting) light = NULL;
	g_autoptr(LrgLightSet)      lights = lrg_light_set_new ();
	g_autoptr(GArray)           near = NULL;
	LrgVoxelLightingStats       st;

	scene_init (&s);
	load_box (s.world, 0, 1, 0, 0, 0, 0);
	lrg_voxel_world_set_voxel (s.world, 2, 2, 2, s.torch);
	lrg_voxel_world_set_voxel (s.world, 10, 2, 2, s.torch);
	lrg_voxel_world_set_voxel (s.world, 50, 2, 2, s.torch);
	light = lrg_voxel_lighting_new (s.world);
	lrg_voxel_lighting_light_all (light);
	lrg_voxel_lighting_get_stats (light, &st);
	g_assert_cmpuint (st.emitters, ==, 3);

	near = lrg_voxel_lighting_get_emitters (light, 0.0, 2.5, 2.5, 20.0, 8);
	g_assert_cmpuint (near->len, ==, 2);
	g_assert_cmpint (g_array_index (near, LrgVoxelEmitter, 0).x, ==, 2);
	g_assert_cmpuint (g_array_index (near, LrgVoxelEmitter, 0).level, ==, 14);
	g_assert_cmpfloat_with_epsilon (g_array_index (near, LrgVoxelEmitter, 1).distance, 10.5, 1e-4);

	/* the nearest two become point lights; a second sync replaces them */
	g_assert_cmpuint (lrg_voxel_lighting_sync_light_set (light, lights, 0.0, 2.0, 2.0, 2, 1.5f), ==, 2);
	g_assert_cmpuint (lrg_light_set_get_point_light_count (lights), ==, 2);
	g_assert_cmpuint (lrg_voxel_lighting_sync_light_set (light, lights, 50.0, 2.0, 2.0, 1, 1.0f), ==, 1);
	g_assert_cmpuint (lrg_light_set_get_point_light_count (lights), ==, 1);

	/* removing a torch removes its emitter */
	lrg_voxel_world_set_voxel (s.world, 50, 2, 2, LRG_VOXEL_AIR);
	lrg_voxel_lighting_light_all (light);
	lrg_voxel_lighting_get_stats (light, &st);
	g_assert_cmpuint (st.emitters, ==, 2);
	g_assert_cmpuint (blk (s.world, 50, 2, 2), ==, 0);
	g_assert_cmpuint (lrg_voxel_lighting_sync_light_set (light, lights, 0.0, 0.0, 0.0, 0, 1.0f), ==, 0);
	g_assert_cmpuint (lrg_light_set_get_point_light_count (lights), ==, 0);
	scene_clear (&s);
}

static void
test_streaming_lit (void)
{
	Scene s;
	g_autoptr(LrgVoxelNoiseGenerator) gen = NULL;
	g_autoptr(LrgVoxelStreamer)       streamer = NULL;
	g_autoptr(LrgVoxelRenderer)       renderer = NULL;
	g_autoptr(LrgVoxelLighting)       light = NULL;
	LrgVoxelLightingStats             st;
	LrgVoxelStreamerStats             ss;

	scene_init (&s);
	gen = lrg_voxel_noise_generator_new (lrg_voxel_world_get_registry (s.world), 3);
	lrg_voxel_noise_generator_set_terrain (gen, 16.0f, 6.0f, 0.04f, 3);
	lrg_voxel_noise_generator_set_caves (gen, TRUE, 0.06f, 0.12f, 3);
	light = lrg_voxel_lighting_new (s.world);
	renderer = lrg_voxel_renderer_new (s.world);
	streamer = lrg_voxel_streamer_new (s.world, LRG_VOXEL_GENERATOR (gen));
	lrg_voxel_streamer_set_lighting (streamer, light);
	g_assert_true (lrg_voxel_streamer_get_lighting (streamer) == light);
	lrg_voxel_streamer_set_renderer (streamer, renderer);
	lrg_voxel_streamer_set_load_radius (streamer, 2);
	lrg_voxel_streamer_set_height_range (streamer, -1, 1);
	lrg_voxel_streamer_add_viewer (streamer, 16.0, 16.0, 16.0);
	/* two minutes is plenty normally; under valgrind on a loaded machine
	 * (run-valgrind sets LRG_TEST_MEMCHECK) the jobs run 30-50x slower */
	g_assert_true (lrg_voxel_streamer_wait_idle (streamer,
	                                             g_getenv ("LRG_TEST_MEMCHECK") != NULL ? 1800000 : 120000));
	g_assert_true (lrg_voxel_lighting_is_idle (light));
	lrg_voxel_lighting_get_stats (light, &st);
	lrg_voxel_streamer_get_stats (streamer, &ss);
	g_assert_cmpuint (st.lit_chunks, ==, ss.loaded);
	/* deep underground is dark, the sky above the hills is not */
	g_assert_cmpuint (sky (s.world, 16, -30, 16), ==, 0);
	g_assert_cmpuint (sky (s.world, 16, 40, 16), ==, 15);
	scene_clear (&s);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);

	g_test_add_func ("/voxel/lighting/open-sky-and-overhang", test_open_sky_and_overhang);
	g_test_add_func ("/voxel/lighting/block-light-and-borders", test_block_light_and_borders);
	g_test_add_func ("/voxel/lighting/opacity", test_opacity);
	g_test_add_func ("/voxel/lighting/roof-arrives-later", test_roof_arrives_later);
	g_test_add_func ("/voxel/lighting/closed-sky-and-fast-paths", test_closed_sky_and_fast_paths);
	g_test_add_func ("/voxel/lighting/order-independent", test_order_independent);
	g_test_add_func ("/voxel/lighting/incremental-matches-scratch", test_incremental_matches_scratch);
	g_test_add_func ("/voxel/lighting/threaded-matches", test_threaded_matches);
	g_test_add_func ("/voxel/lighting/marks-dirty", test_marks_dirty);
	g_test_add_func ("/voxel/lighting/emitters-and-light-set", test_emitters_and_light_set);
	g_test_add_func ("/voxel/lighting/streaming-lit", test_streaming_lit);

	return g_test_run ();
}
