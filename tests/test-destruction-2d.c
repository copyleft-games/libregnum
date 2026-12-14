/* test-destruction-2d.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * 2D destruction (0.16): LrgDestructibleTerrain2D carving against
 * brute-force pixel counts, watertight marching-squares outlines across
 * chunk borders, islands (dust, falling bodies, bedrock support), a
 * falling piece resting on the outline, damage through the destruction
 * world, state round trips, corrupt states and restore; the destructible
 * tilemap (health, stages, collapse when the foot goes, overload, blasts,
 * state); sprite shatter (pieces tile the sprite, determinism, alpha
 * masks, bodies, damage threshold, state).
 */

#include <glib.h>
#include <glib/gstdio.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <libregnum.h>

/* a 160 x 80 terrain of 0.1 m pixels, the lower half solid */
static LrgDestructibleTerrain2D *
half_full (void)
{
	LrgDestructibleTerrain2D *t = lrg_destructible_terrain2d_new ("ground", 160, 80, 0.1f, NULL);

	lrg_destructible_terrain2d_fill_rect (t, 0, 40, 160, 40, 1);
	return t;
}

static void
test_basics (void)
{
	g_autoptr(LrgDestructibleTerrain2D) t = NULL;
	gint                                heights[4] = { 2, 3, 4, 100 };
	const guint8                        rock[4] = { 90, 90, 100, 255 };

	g_assert_null (lrg_destructible_terrain2d_new ("x", 0, 10, 1.0f, NULL));
	g_assert_null (lrg_destructible_terrain2d_new ("x", 10, 10, 0.0f, NULL));
	t = lrg_destructible_terrain2d_new ("x", 4, 8, 1.0f, NULL);
	g_assert_nonnull (t);
	g_assert_cmpuint (lrg_destructible_terrain2d_get_width (t), ==, 4);
	g_assert_cmpuint (lrg_destructible_terrain2d_get_height (t), ==, 8);
	g_assert_cmpuint (lrg_destructible_terrain2d_get_solid_count (t), ==, 0);
	lrg_destructible_terrain2d_fill_heights (t, heights, 4, 2);
	/* 6 + 5 + 4 + 0 */
	g_assert_cmpuint (lrg_destructible_terrain2d_get_solid_count (t), ==, 15);
	g_assert_cmpuint (lrg_destructible_terrain2d_get_pixel (t, 0, 2), ==, 2);
	g_assert_cmpuint (lrg_destructible_terrain2d_get_pixel (t, 0, 1), ==, 0);
	g_assert_cmpuint (lrg_destructible_terrain2d_get_pixel (t, -1, 5), ==, 0);
	lrg_destructible_terrain2d_set_palette (t, 2, rock, FALSE);
	g_assert_cmpint (lrg_destructible_get_dimension (LRG_DESTRUCTIBLE (t)), ==, LRG_DESTRUCTION_DIMENSION_2D);
	/* no window: drawing does nothing, freeing is safe */
	lrg_destructible_terrain2d_draw (t);
	lrg_destructible_terrain2d_release_gpu (t);
}

/* Carving a circle removes exactly the pixels whose centres are inside,
 * except bedrock. */
static void
test_carve_reference (void)
{
	g_autoptr(LrgDestructibleTerrain2D) t = half_full ();
	const guint8                        bed[4] = { 40, 40, 40, 255 };
	guint                               expect = 0;
	guint                               before;
	guint                               got;
	gint                                x;
	gint                                y;

	lrg_destructible_terrain2d_set_origin (t, -8.0f, -4.0f);
	lrg_destructible_terrain2d_set_palette (t, 9, bed, TRUE);
	lrg_destructible_terrain2d_fill_rect (t, 70, 45, 4, 4, 9);
	for (y = 0; y < 80; y++)
		for (x = 0; x < 160; x++)
		{
			gfloat wx = -8.0f + (x + 0.5f) * 0.1f;
			gfloat wy = -4.0f + (y + 0.5f) * 0.1f;
			guint8 v = lrg_destructible_terrain2d_get_pixel (t, x, y);

			if (v == 1 && (wx + 0.6f) * (wx + 0.6f) + (wy - 0.3f) * (wy - 0.3f) <= 0.8f * 0.8f)
				expect++;
		}
	before = lrg_destructible_terrain2d_get_solid_count (t);
	got = lrg_destructible_terrain2d_carve_circle (t, -0.6f, 0.3f, 0.8f);
	g_assert_cmpuint (got, ==, expect);
	g_assert_cmpuint (lrg_destructible_terrain2d_get_solid_count (t), ==, before - got);
	/* the bedrock block is untouched */
	g_assert_cmpuint (lrg_destructible_terrain2d_get_pixel (t, 71, 46), ==, 9);
	g_assert_cmpuint (lrg_destructible_terrain2d_carve_circle (t, 0.0f, 0.0f, -1.0f), ==, 0);
}

static void
test_carve_polygon (void)
{
	g_autoptr(LrgDestructibleTerrain2D) t = half_full ();
	/* a concave "V" notch from the surface (y = 4.0) */
	const gfloat                        notch[10] = { 2.0f, 3.5f, 4.0f, 6.0f, 6.0f, 3.5f, 6.0f, 7.0f, 2.0f, 7.0f };
	guint                               expect = 0;
	gint                                x;
	gint                                y;

	for (y = 0; y < 80; y++)
		for (x = 0; x < 160; x++)
		{
			gfloat   wx = (x + 0.5f) * 0.1f;
			gfloat   wy = (y + 0.5f) * 0.1f;
			gboolean in = FALSE;
			guint    k;

			for (k = 0; k < 5; k++)
			{
				const gfloat *a = notch + 2 * k;
				const gfloat *b = notch + 2 * ((k + 1) % 5);

				if ((a[1] > wy) != (b[1] > wy) && wx < a[0] + (wy - a[1]) * (b[0] - a[0]) / (b[1] - a[1]))
					in = !in;
			}
			if (in && lrg_destructible_terrain2d_get_pixel (t, x, y) != 0)
				expect++;
		}
	g_assert_cmpuint (lrg_destructible_terrain2d_carve_polygon (t, notch, 10), ==, expect);
	g_assert_cmpuint (expect, >, 100);
	g_assert_cmpuint (lrg_destructible_terrain2d_carve_polygon (t, notch, 4), ==, 0);
}

/* Every open polyline end is shared by exactly one other end (the chunk
 * border), so the outline is watertight. */
static void
check_watertight (LrgDestructibleTerrain2D *t)
{
	g_autoptr(GHashTable) count = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, NULL);
	guint                 n = lrg_destructible_terrain2d_get_outline_count (t);
	guint                 i;
	GHashTableIter        it;
	gpointer              v;

	for (i = 0; i < n; i++)
	{
		guint         nf;
		gboolean      loop;
		const gfloat *p = lrg_destructible_terrain2d_get_outline (t, i, &nf, &loop);
		guint         e;

		g_assert_nonnull (p);
		g_assert_cmpuint (nf, >=, 4);
		if (loop)
			continue;
		for (e = 0; e < 2; e++)
		{
			const gfloat *q = e == 0 ? p : p + nf - 2;
			gchar        *key = g_strdup_printf ("%.3f,%.3f", q[0], q[1]);

			g_hash_table_insert (count, key,
			                     GUINT_TO_POINTER (GPOINTER_TO_UINT (g_hash_table_lookup (count, key)) + 1));
		}
	}
	g_hash_table_iter_init (&it, count);
	while (g_hash_table_iter_next (&it, NULL, &v))
		g_assert_cmpuint (GPOINTER_TO_UINT (v), ==, 2);
}

static void
test_outlines (void)
{
	g_autoptr(LrgDestructibleTerrain2D) t = lrg_destructible_terrain2d_new ("o", 200, 150, 0.1f, NULL);
	guint                               nf;
	gboolean                            loop = FALSE;
	const gfloat                        *p;
	guint                               i;

	const guint8                        bed[4] = { 40, 40, 40, 255 };

	/* a block inside one chunk (bedrock, or it would fall as an island):
	 * one closed loop, four corners after simplification, on the pixel
	 * centres' boundary */
	lrg_destructible_terrain2d_set_palette (t, 9, bed, TRUE);
	lrg_destructible_terrain2d_fill_rect (t, 10, 10, 20, 10, 9);
	lrg_destructible_terrain2d_update (t);
	g_assert_cmpuint (lrg_destructible_terrain2d_get_outline_count (t), ==, 1);
	p = lrg_destructible_terrain2d_get_outline (t, 0, &nf, &loop);
	g_assert_true (loop);
	g_assert_cmpuint (nf / 2, >=, 4);
	g_assert_cmpuint (nf / 2, <=, 8);
	for (i = 0; i < nf / 2; i++)
	{
		g_assert_cmpfloat (p[2 * i], >=, 1.0f);
		g_assert_cmpfloat (p[2 * i], <=, 3.0f);
		g_assert_cmpfloat (p[2 * i + 1], >=, 1.0f);
		g_assert_cmpfloat (p[2 * i + 1], <=, 2.0f);
	}
	g_assert_null (lrg_destructible_terrain2d_get_outline (t, 5, &nf, NULL));

	/* hills across every chunk, with holes: watertight */
	{
		gint heights[200];
		gint x;

		for (x = 0; x < 200; x++)
			heights[x] = 60 + (gint) (20.0 * sin (x * 0.07));
		lrg_destructible_terrain2d_fill_heights (t, heights, 200, 1);
	}
	lrg_destructible_terrain2d_carve_circle (t, 6.4f, 7.0f, 1.3f);
	lrg_destructible_terrain2d_carve_circle (t, 12.8f, 12.8f, 0.9f);
	lrg_destructible_terrain2d_update (t);
	g_assert_cmpuint (lrg_destructible_terrain2d_get_outline_count (t), >, 3);
	check_watertight (t);
}

/* A piece cut loose with no physics world turns to dust; bedrock holds
 * a floating ledge up. */
static void
test_islands_dust_and_bedrock (void)
{
	g_autoptr(LrgDestructibleTerrain2D) t = lrg_destructible_terrain2d_new ("i", 100, 100, 0.1f, NULL);
	const guint8                        bed[4] = { 40, 40, 40, 255 };

	lrg_destructible_terrain2d_set_palette (t, 7, bed, TRUE);
	lrg_destructible_terrain2d_fill_rect (t, 0, 90, 100, 10, 1);
	/* a floating dirt block: falls (dust here) */
	lrg_destructible_terrain2d_fill_rect (t, 10, 20, 10, 10, 1);
	/* a dirt ledge hanging from a bedrock pin: stays */
	lrg_destructible_terrain2d_fill_rect (t, 60, 20, 2, 2, 7);
	lrg_destructible_terrain2d_fill_rect (t, 62, 20, 20, 3, 1);
	lrg_destructible_terrain2d_update (t);
	g_assert_cmpuint (lrg_destructible_terrain2d_get_pixel (t, 15, 25), ==, 0);
	g_assert_cmpuint (lrg_destructible_terrain2d_get_pixel (t, 70, 21), ==, 1);
	g_assert_cmpuint (lrg_destructible_terrain2d_get_island_count (t), ==, 0);
	g_assert_cmpuint (lrg_destructible_terrain2d_get_solid_count (t), ==, 1000 + 4 + 60);
}

/* With physics, a cut-loose piece falls as a polygon body and lands on
 * the outline of the ground below. */
static void
test_island_falls_and_rests (void)
{
	g_autoptr(LrgPhysicsWorld)          w = lrg_physics_world_new ();
	g_autoptr(LrgDestructibleTerrain2D) t = lrg_destructible_terrain2d_new ("f", 100, 100, 0.1f, NULL);
	guint                               i;

	g_object_set (w, "contact-solver", TRUE, NULL);
	lrg_destructible_terrain2d_set_physics (t, w);
	lrg_destructible_terrain2d_fill_rect (t, 0, 80, 100, 20, 1);
	/* a pillar holding a slab: cut the pillar and the slab falls */
	lrg_destructible_terrain2d_fill_rect (t, 45, 40, 4, 40, 1);
	lrg_destructible_terrain2d_fill_rect (t, 30, 30, 34, 10, 1);
	lrg_destructible_terrain2d_update (t);
	g_assert_cmpuint (lrg_destructible_terrain2d_get_island_count (t), ==, 0);
	g_assert_cmpuint (lrg_destructible_terrain2d_carve_circle (t, 4.7f, 6.0f, 0.5f), >, 0);
	lrg_destructible_terrain2d_update (t);
	/* the pillar's top and the slab fell together; the stub below stays */
	g_assert_cmpuint (lrg_destructible_terrain2d_get_island_count (t), ==, 1);
	g_assert_cmpuint (lrg_destructible_terrain2d_get_pixel (t, 40, 35), ==, 0);
	g_assert_cmpuint (lrg_destructible_terrain2d_get_pixel (t, 46, 75), ==, 1);
	for (i = 0; i < 300; i++)
	{
		lrg_physics_world_step (w, 1.0f / 60.0f);
		lrg_destructible_step (LRG_DESTRUCTIBLE (t), 1.0 / 60.0);
	}
	g_assert_cmpuint (lrg_destructible_terrain2d_get_island_count (t), ==, 1);
	/* it came to rest on the ground (y = 8.0) or the stub, never through */
	{
		GPtrArray *bodies = lrg_physics_world_get_bodies (w);
		guint      k;
		gboolean   found = FALSE;

		for (k = 0; k < bodies->len; k++)
		{
			LrgRigidBody *b = g_ptr_array_index (bodies, k);
			gfloat        x;
			gfloat        y;
			gfloat        vx;
			gfloat        vy;

			if (lrg_rigid_body_get_body_type (b) != LRG_RIGID_BODY_DYNAMIC)
				continue;
			found = TRUE;
			lrg_rigid_body_get_position (b, &x, &y);
			lrg_rigid_body_get_velocity (b, &vx, &vy);
			g_assert_cmpfloat (y, >, 4.0f);
			g_assert_cmpfloat (y, <, 8.0f);
			g_assert_cmpfloat (fabsf (vy), <, 0.5f);
		}
		g_assert_true (found);
	}
	/* lifetime: it goes */
	g_object_set (t, "island-lifetime", 0.5, NULL);
	lrg_destructible_step (LRG_DESTRUCTIBLE (t), 1.0);
	g_assert_cmpuint (lrg_destructible_terrain2d_get_island_count (t), ==, 0);
	/* without a world everything left goes */
	lrg_destructible_terrain2d_set_physics (t, NULL);
	g_assert_cmpuint (lrg_physics_world_get_body_count (w), ==, 0);
}

/* An explosion through the destruction world carves a crater sized by
 * the energy and the ground's toughness, then restore puts it back. */
static void
test_damage_and_restore (void)
{
	g_autoptr(LrgDestructionWorld)      world = lrg_destruction_world_new ();
	g_autoptr(LrgDestructibleTerrain2D) t = half_full ();
	g_autoptr(LrgDamageEvent)           big = NULL;
	g_autoptr(LrgDamageEvent)           small = NULL;
	g_autoptr(GError)                   error = NULL;
	gdouble                             at[3] = { 8.0, 4.0, 0.0 };
	guint                               full = lrg_destructible_terrain2d_get_solid_count (t);
	guint                               after_small;

	g_assert_true (lrg_destruction_world_add (world, LRG_DESTRUCTIBLE (t), &error));
	small = lrg_damage_event_new_explosion (at, 2.0, 2.0e4);
	big = lrg_damage_event_new_explosion (at, 2.0, 2.0e5);
	g_assert_cmpuint (lrg_destruction_world_apply_damage (world, small, &error), ==, 1);
	after_small = lrg_destructible_terrain2d_get_solid_count (t);
	g_assert_cmpuint (after_small, <, full);
	g_assert_cmpint (lrg_destructible_get_state (LRG_DESTRUCTIBLE (t)), ==, LRG_DESTRUCTIBLE_STATE_DAMAGED);
	lrg_destruction_world_apply_damage (world, big, &error);
	/* ten times the energy digs more */
	g_assert_cmpuint (full - lrg_destructible_terrain2d_get_solid_count (t), >, 3 * (full - after_small));
	lrg_destructible_restore (LRG_DESTRUCTIBLE (t));
	g_assert_cmpuint (lrg_destructible_terrain2d_get_solid_count (t), ==, full);
	g_assert_cmpint (lrg_destructible_get_state (LRG_DESTRUCTIBLE (t)), ==, LRG_DESTRUCTIBLE_STATE_INTACT);
}

/* The state round trips byte for byte; truncated and wrong-size states
 * are refused and change nothing. */
static void
test_state (void)
{
	g_autoptr(LrgDestructibleTerrain2D) t = half_full ();
	g_autoptr(LrgDestructibleTerrain2D) other = lrg_destructible_terrain2d_new ("ground", 10, 10, 0.1f, NULL);
	g_autoptr(LrgStateBuffer)           buf = lrg_state_buffer_new ();
	g_autoptr(LrgStateBuffer)           again = lrg_state_buffer_new ();
	g_autoptr(LrgStateBuffer)           in = NULL;
	g_autoptr(GError)                   error = NULL;
	guint                               carved;

	lrg_destructible_terrain2d_carve_circle (t, 5.0f, 4.0f, 1.0f);
	lrg_destructible_terrain2d_carve_circle (t, 10.0f, 5.0f, 0.5f);
	carved = lrg_destructible_terrain2d_get_solid_count (t);
	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (t), buf);
	lrg_destructible_restore (LRG_DESTRUCTIBLE (t));
	g_assert_cmpuint (lrg_destructible_terrain2d_get_solid_count (t), >, carved);
	in = lrg_state_buffer_new_from_data (lrg_state_buffer_get_data (buf, NULL), lrg_state_buffer_get_size (buf));
	g_assert_true (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (t), in, &error));
	g_assert_no_error (error);
	g_assert_cmpuint (lrg_destructible_terrain2d_get_solid_count (t), ==, carved);
	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (t), again);
	g_assert_cmpuint (lrg_state_buffer_get_size (again), ==, lrg_state_buffer_get_size (buf));
	g_assert_cmpint (memcmp (lrg_state_buffer_get_data (again, NULL), lrg_state_buffer_get_data (buf, NULL),
	                         lrg_state_buffer_get_size (buf)), ==, 0);
	/* the restore after a load still goes back to the authored picture */
	lrg_destructible_restore (LRG_DESTRUCTIBLE (t));
	g_assert_cmpuint (lrg_destructible_terrain2d_get_solid_count (t), ==, 160 * 40);
	{
		g_autoptr(LrgStateBuffer) re = lrg_state_buffer_new_from_data (lrg_state_buffer_get_data (buf, NULL),
		                                                               lrg_state_buffer_get_size (buf));

		g_assert_true (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (t), re, NULL));
	}
	{
		g_autoptr(LrgStateBuffer) cut = lrg_state_buffer_new_from_data (lrg_state_buffer_get_data (buf, NULL),
		                                                                lrg_state_buffer_get_size (buf) - 3);
		g_autoptr(LrgStateBuffer) wrong = lrg_state_buffer_new_from_data (lrg_state_buffer_get_data (buf, NULL),
		                                                                  lrg_state_buffer_get_size (buf));
		g_autoptr(GError)         e1 = NULL;
		g_autoptr(GError)         e2 = NULL;

		g_assert_false (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (t), cut, &e1));
		g_assert_error (e1, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_CORRUPT);
		g_assert_cmpuint (lrg_destructible_terrain2d_get_solid_count (t), ==, carved);
		g_assert_false (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (other), wrong, &e2));
		g_assert_error (e2, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_CORRUPT);
	}
}

/* ==========================================================================
 * LrgDestructibleTilemap
 * ========================================================================== */

/* a 12 x 10 map of 32-pixel tiles (32 units = 1 m): tile 1 stone, tile 2
 * its damaged stage, tile 3 rubble, tile 4 bedrock */
static LrgTilemap *
fortress_map (LrgTilemapLayer **out_layer)
{
	LrgTileset      *ts = lrg_tileset_new_empty (32, 32, 4, 8);
	LrgTilemap      *map = lrg_tilemap_new (ts);
	LrgTilemapLayer *layer = lrg_tilemap_layer_new (12, 10);

	lrg_tileset_set_tile_data (ts, 0, "damaged_tile", "2");
	lrg_tileset_set_tile_data (ts, 0, "destroyed_tile", "3");
	lrg_tileset_set_tile_data (ts, 0, "health", "100");
	lrg_tileset_set_tile_data (ts, 3, "indestructible", "true");
	lrg_tileset_set_tile_data (ts, 3, "anchor", "true");
	lrg_tilemap_add_layer (map, layer);
	g_object_unref (ts);
	*out_layer = layer;
	g_object_unref (layer);
	return map;
}

/* a T: a tower on the ground (column 5, rows 4-9) with an arm of five
 * tiles each side on row 4. Symmetric, so the tower carries only its
 * weight and the arm roots carry the bending:
 *   root moment = 5 x 2600 kg x 9.81 x 3 m = 383 kN m
 *   root tension = 6 M / A^1.5 = 2.3 MPa (stone: 5 MPa, load 0.46)
 *   foot compression = 16 tiles x 2600 x 9.81 / 1 m2 = 0.41 MPa */
static void
build_tower (LrgTilemapLayer *layer)
{
	gint y;
	gint x;

	for (y = 4; y < 10; y++)
		lrg_tilemap_layer_set_tile (layer, 5, (guint) y, 1);
	for (x = 0; x < 11; x++)
		lrg_tilemap_layer_set_tile (layer, (guint) x, 4, 1);
}

static void
test_tilemap_health_and_stages (void)
{
	LrgTilemapLayer                   *layer;
	g_autoptr(LrgTilemap)              map = fortress_map (&layer);
	g_autoptr(LrgDestructibleTilemap)  t = NULL;
	gint                               x;
	gint                               y;

	g_assert_null (lrg_destructible_tilemap_new ("t", map, 3, NULL));
	lrg_tilemap_layer_set_tile (layer, 5, 9, 1);
	lrg_tilemap_layer_set_tile (layer, 6, 9, 4);
	t = lrg_destructible_tilemap_new ("t", map, 0, NULL);
	g_assert_nonnull (t);
	g_assert_true (lrg_destructible_tilemap_get_tilemap (t) == map);
	g_object_set (t, "units-per-meter", 32.0, NULL);
	g_assert_cmpfloat (lrg_destructible_tilemap_get_health (t, 5, 9), ==, 100.0);
	g_assert_cmpfloat (lrg_destructible_tilemap_get_health (t, 0, 0), ==, 0.0);
	g_assert_cmpfloat (lrg_destructible_tilemap_get_health (t, -1, 0), ==, 0.0);
	/* a tile without health data: the material's for one cell, which
	 * follows units-per-meter (stone 500 kJ/m3 x 1 m x 1 m x 1 m deep,
	 * not the 32 m x 32 m of a unit-less map) */
	g_assert_cmpfloat_with_epsilon (lrg_destructible_tilemap_get_health (t, 6, 9), 5.0e5, 1e-3);
	g_object_set (t, "depth", 0.5, NULL);
	g_assert_cmpfloat_with_epsilon (lrg_destructible_tilemap_get_health (t, 6, 9), 2.5e5, 1e-3);
	g_object_set (t, "depth", 1.0, NULL);
	/* bedrock is never hurt */
	g_assert_false (lrg_destructible_tilemap_damage_tile (t, 6, 9, 1e12));
	g_assert_cmpuint (lrg_tilemap_layer_get_tile (layer, 6, 9), ==, 4);
	/* half health: the stage tile */
	g_assert_false (lrg_destructible_tilemap_damage_tile (t, 5, 9, 40.0));
	g_assert_cmpuint (lrg_tilemap_layer_get_tile (layer, 5, 9), ==, 1);
	g_assert_false (lrg_destructible_tilemap_damage_tile (t, 5, 9, 15.0));
	g_assert_cmpuint (lrg_tilemap_layer_get_tile (layer, 5, 9), ==, 2);
	g_assert_cmpfloat_with_epsilon (lrg_destructible_tilemap_get_health (t, 5, 9), 45.0, 1e-9);
	/* zero: rubble left behind */
	g_assert_true (lrg_destructible_tilemap_damage_tile (t, 5, 9, 100.0));
	g_assert_cmpuint (lrg_tilemap_layer_get_tile (layer, 5, 9), ==, 3);
	g_assert_cmpuint (lrg_destructible_tilemap_get_broken_count (t), ==, 1);
	g_assert_cmpint (lrg_destructible_get_state (LRG_DESTRUCTIBLE (t)), ==, LRG_DESTRUCTIBLE_STATE_DAMAGED);
	/* nodes map back to their cells */
	g_assert_true (lrg_destructible_tilemap_get_node_cell (t, 0, &x, &y));
	g_assert_cmpint (x, ==, 5);
	g_assert_cmpint (y, ==, 9);
	g_assert_false (lrg_destructible_tilemap_get_node_cell (t, 99, &x, &y));
	g_assert_cmpuint (lrg_stress_solver_get_node_count (lrg_destructible_tilemap_get_solver (t)), ==, 2);
	/* rebuild adopts a hand-edited layer as the new intact picture */
	lrg_tilemap_layer_set_tile (layer, 7, 9, 1);
	lrg_destructible_tilemap_rebuild (t);
	g_assert_cmpuint (lrg_destructible_tilemap_get_broken_count (t), ==, 0);
	g_assert_cmpfloat (lrg_destructible_tilemap_get_health (t, 7, 9), ==, 100.0);
	lrg_tilemap_layer_set_tile (layer, 7, 9, 0);
	lrg_tilemap_layer_set_tile (layer, 5, 9, 1);
	lrg_destructible_tilemap_rebuild (t);
	/* restore: the authored picture and full health */
	lrg_destructible_restore (LRG_DESTRUCTIBLE (t));
	g_assert_cmpuint (lrg_tilemap_layer_get_tile (layer, 5, 9), ==, 1);
	g_assert_cmpfloat (lrg_destructible_tilemap_get_health (t, 5, 9), ==, 100.0);
	g_assert_cmpuint (lrg_destructible_tilemap_get_broken_count (t), ==, 0);
}

/* Shooting out the tower's foot drops everything above it (no anchor
 * left), as debris bodies with physics. */
static void
test_tilemap_collapse (void)
{
	LrgTilemapLayer                   *layer;
	g_autoptr(LrgTilemap)              map = fortress_map (&layer);
	g_autoptr(LrgPhysicsWorld)         world = lrg_physics_world_new ();
	g_autoptr(LrgDestructibleTilemap)  t = NULL;
	guint                              i;

	build_tower (layer);
	t = lrg_destructible_tilemap_new ("t", map, 0, NULL);
	g_object_set (t, "units-per-meter", 32.0, NULL);
	lrg_destructible_tilemap_set_physics (t, world);
	/* it stands: steps break nothing */
	for (i = 0; i < 5; i++)
		lrg_destructible_step (LRG_DESTRUCTIBLE (t), 1.0 / 60.0);
	g_assert_cmpuint (lrg_destructible_tilemap_get_broken_count (t), ==, 0);
	g_assert_true (lrg_destructible_tilemap_damage_tile (t, 5, 9, 1000.0));
	for (i = 0; i < 5; i++)
		lrg_destructible_step (LRG_DESTRUCTIBLE (t), 1.0 / 60.0);
	/* the foot, the 5 tower tiles above it and both arms (10) */
	g_assert_cmpuint (lrg_destructible_tilemap_get_broken_count (t), ==, 16);
	g_assert_cmpuint (lrg_tilemap_layer_get_tile (layer, 5, 5), ==, 0);
	g_assert_cmpuint (lrg_tilemap_layer_get_tile (layer, 9, 4), ==, 0);
	/* the foot left its rubble; fallen tiles leave nothing */
	g_assert_cmpuint (lrg_tilemap_layer_get_tile (layer, 5, 9), ==, 3);
	g_assert_cmpuint (lrg_destructible_tilemap_get_debris_count (t), ==, 16);
	g_assert_cmpuint (lrg_physics_world_get_body_count (world), ==, 16);
	/* restore: the tower again, each standing tile a static box */
	g_object_set (t, "max-debris", 4u, NULL);
	lrg_destructible_restore (LRG_DESTRUCTIBLE (t));
	g_assert_cmpuint (lrg_destructible_tilemap_get_debris_count (t), ==, 0);
	g_assert_cmpuint (lrg_physics_world_get_body_count (world), ==, 16);
	{
		gboolean collision = FALSE;

		g_object_get (t, "collision", &collision, NULL);
		g_assert_true (collision);
		g_object_set (t, "collision", FALSE, NULL);
		g_assert_cmpuint (lrg_physics_world_get_body_count (world), ==, 0);
		g_object_set (t, "collision", TRUE, NULL);
		g_assert_cmpuint (lrg_physics_world_get_body_count (world), ==, 16);
	}
	/* budget and lifetime */
	g_assert_true (lrg_destructible_tilemap_damage_tile (t, 5, 9, 1000.0));
	lrg_destructible_step (LRG_DESTRUCTIBLE (t), 1.0 / 60.0);
	g_assert_cmpuint (lrg_destructible_tilemap_get_debris_count (t), ==, 4);
	g_object_set (t, "debris-lifetime", 0.1, NULL);
	lrg_destructible_step (LRG_DESTRUCTIBLE (t), 1.0);
	g_assert_cmpuint (lrg_destructible_tilemap_get_debris_count (t), ==, 0);
	/* without a world nothing is spawned and no box is left behind */
	lrg_destructible_tilemap_set_physics (t, NULL);
	g_assert_cmpuint (lrg_physics_world_get_body_count (world), ==, 0);
	lrg_destructible_restore (LRG_DESTRUCTIBLE (t));
	lrg_destructible_tilemap_damage_tile (t, 5, 9, 1000.0);
	lrg_destructible_step (LRG_DESTRUCTIBLE (t), 1.0 / 60.0);
	g_assert_cmpuint (lrg_destructible_tilemap_get_debris_count (t), ==, 0);
	/* no texture: drawing debris does nothing */
	lrg_destructible_tilemap_draw_debris (t);
}

/* The arm roots are the most loaded bonds (load 0.46 at full strength,
 * see build_tower()); at a fifth of the strength they snap (overload,
 * not lost support) and both arms fall while the tower (compression
 * load 0.02) stands. */
static void
test_tilemap_overload (void)
{
	LrgTilemapLayer                   *layer;
	g_autoptr(LrgTilemap)              map = fortress_map (&layer);
	g_autoptr(LrgDestructibleTilemap)  t = NULL;
	guint                              i;
	gboolean                           structural = FALSE;

	build_tower (layer);
	lrg_tilemap_layer_set_tile (layer, 10, 9, 1);
	t = lrg_destructible_tilemap_new ("t", map, 0, NULL);
	g_object_set (t, "units-per-meter", 32.0, "strength-scale", 0.2, NULL);
	g_object_get (t, "structural", &structural, NULL);
	g_assert_true (structural);
	/* the authored picture stands until something breaks: break a lone
	 * tile on the ground, and the structure is checked */
	lrg_destructible_step (LRG_DESTRUCTIBLE (t), 1.0 / 60.0);
	g_assert_cmpuint (lrg_tilemap_layer_get_tile (layer, 1, 4), ==, 1);
	g_assert_true (lrg_destructible_tilemap_damage_tile (t, 10, 9, 1.0e9));
	for (i = 0; i < 10; i++)
		lrg_destructible_step (LRG_DESTRUCTIBLE (t), 1.0 / 60.0);
	/* both arms (10 tiles) fell, the tower stands */
	g_assert_cmpuint (lrg_tilemap_layer_get_tile (layer, 1, 4), ==, 0);
	g_assert_cmpuint (lrg_tilemap_layer_get_tile (layer, 9, 4), ==, 0);
	g_assert_cmpuint (lrg_tilemap_layer_get_tile (layer, 5, 4), ==, 1);
	g_assert_cmpuint (lrg_tilemap_layer_get_tile (layer, 5, 9), ==, 1);
	g_assert_cmpuint (lrg_destructible_tilemap_get_broken_count (t), ==, 11);
	/* structure off: only hit tiles break */
	lrg_destructible_restore (LRG_DESTRUCTIBLE (t));
	g_object_set (t, "structural", FALSE, NULL);
	for (i = 0; i < 10; i++)
		lrg_destructible_step (LRG_DESTRUCTIBLE (t), 1.0 / 60.0);
	g_assert_cmpuint (lrg_destructible_tilemap_get_broken_count (t), ==, 0);
}

/* An explosion through the world breaks the tiles near it and not the
 * far ones; the state round trips and refuses bad data. */
static void
test_tilemap_explosion_and_state (void)
{
	LrgTilemapLayer                   *layer;
	g_autoptr(LrgTilemap)              map = fortress_map (&layer);
	g_autoptr(LrgDestructionWorld)     world = lrg_destruction_world_new ();
	g_autoptr(LrgDestructibleTilemap)  t = NULL;
	g_autoptr(LrgDamageEvent)          boom = NULL;
	g_autoptr(LrgStateBuffer)          buf = lrg_state_buffer_new ();
	g_autoptr(LrgStateBuffer)          again = lrg_state_buffer_new ();
	g_autoptr(GError)                  error = NULL;
	gdouble                            at[3] = { 32.0 * 7.5, 32.0 * 4.5, 0.0 };
	guint                              broken;
	guint                              i;

	build_tower (layer);
	t = lrg_destructible_tilemap_new ("t", map, 0, NULL);
	g_object_set (t, "units-per-meter", 32.0, NULL);
	g_assert_true (lrg_destruction_world_add (world, LRG_DESTRUCTIBLE (t), &error));
	boom = lrg_damage_event_new_explosion (at, 40.0, 1.0e3);
	g_assert_cmpuint (lrg_destruction_world_apply_damage (world, boom, &error), ==, 1);
	g_assert_no_error (error);
	/* the tile under the blast broke, the tower foot far away did not */
	g_assert_cmpfloat (lrg_destructible_tilemap_get_health (t, 7, 4), ==, 0.0);
	g_assert_cmpfloat (lrg_destructible_tilemap_get_health (t, 5, 9), ==, 100.0);
	for (i = 0; i < 5; i++)
		lrg_destruction_world_step (world, 1.0 / 60.0);
	broken = lrg_destructible_tilemap_get_broken_count (t);
	g_assert_cmpuint (broken, >=, 3);

	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (t), buf);
	lrg_destructible_restore (LRG_DESTRUCTIBLE (t));
	g_assert_cmpuint (lrg_destructible_tilemap_get_broken_count (t), ==, 0);
	{
		g_autoptr(LrgStateBuffer) in = lrg_state_buffer_new_from_data (lrg_state_buffer_get_data (buf, NULL),
		                                                               lrg_state_buffer_get_size (buf));

		g_assert_true (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (t), in, &error));
		g_assert_no_error (error);
	}
	g_assert_cmpuint (lrg_destructible_tilemap_get_broken_count (t), ==, broken);
	g_assert_cmpuint (lrg_tilemap_layer_get_tile (layer, 9, 4), ==, 0);
	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (t), again);
	g_assert_cmpuint (lrg_state_buffer_get_size (again), ==, lrg_state_buffer_get_size (buf));
	g_assert_cmpint (memcmp (lrg_state_buffer_get_data (again, NULL), lrg_state_buffer_get_data (buf, NULL),
	                         lrg_state_buffer_get_size (buf)), ==, 0);
	{
		g_autoptr(LrgStateBuffer) cut = lrg_state_buffer_new_from_data (lrg_state_buffer_get_data (buf, NULL),
		                                                                lrg_state_buffer_get_size (buf) - 5);
		g_autoptr(GError)         e = NULL;

		lrg_destructible_restore (LRG_DESTRUCTIBLE (t));
		g_assert_false (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (t), cut, &e));
		g_assert_error (e, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_CORRUPT);
		/* nothing changed */
		g_assert_cmpuint (lrg_destructible_tilemap_get_broken_count (t), ==, 0);
		g_assert_cmpuint (lrg_tilemap_layer_get_tile (layer, 9, 4), ==, 1);
	}
}

/* ==========================================================================
 * LrgSpriteShatter
 * ========================================================================== */

static gdouble
poly_area (const gfloat *p,
           guint         n)
{
	gdouble a = 0.0;
	guint   i;

	for (i = 0; i < n; i++)
		a += (gdouble) p[2 * i] * p[2 * ((i + 1) % n) + 1] - (gdouble) p[2 * ((i + 1) % n)] * p[2 * i + 1];
	return 0.5 * a;
}

/* The pieces tile the sprite: convex, counter-clockwise, inside it, and
 * their areas sum to its area; same seed and hit, same pieces. */
static void
test_shatter_pieces (void)
{
	g_autoptr(LrgSpriteShatter) a = lrg_sprite_shatter_new ("pane", 2.0f, 1.5f, NULL);
	g_autoptr(LrgSpriteShatter) b = lrg_sprite_shatter_new ("pane2", 2.0f, 1.5f, NULL);
	g_autoptr(LrgSpriteShatter) c = lrg_sprite_shatter_new ("pane3", 2.0f, 1.5f, NULL);
	gdouble                     total = 0.0;
	guint                       n;
	guint                       i;
	gboolean                    differ = FALSE;

	g_assert_null (lrg_sprite_shatter_new ("x", 0.0f, 1.0f, NULL));
	g_object_set (a, "pieces", 24u, "seed", (guint64) 7, NULL);
	g_object_set (b, "pieces", 24u, "seed", (guint64) 7, NULL);
	g_object_set (c, "pieces", 24u, "seed", (guint64) 8, NULL);
	lrg_sprite_shatter_set_transform (a, 10.0f, 5.0f, 0.3f);
	lrg_sprite_shatter_set_transform (b, 10.0f, 5.0f, 0.3f);
	lrg_sprite_shatter_set_transform (c, 10.0f, 5.0f, 0.3f);
	g_assert_false (lrg_sprite_shatter_is_broken (a));
	n = lrg_sprite_shatter_shatter (a, 10.2f, 5.1f, 3.0f);
	g_assert_true (lrg_sprite_shatter_is_broken (a));
	g_assert_cmpuint (n, >=, 12);
	g_assert_cmpuint (n, <=, 24);
	g_assert_cmpuint (lrg_sprite_shatter_shatter (a, 0.0f, 0.0f, 1.0f), ==, 0);
	lrg_sprite_shatter_shatter (b, 10.2f, 5.1f, 3.0f);
	lrg_sprite_shatter_shatter (c, 10.2f, 5.1f, 3.0f);
	g_assert_cmpuint (lrg_sprite_shatter_get_piece_count (b), ==, n);
	for (i = 0; i < n; i++)
	{
		guint         nf;
		guint         nb;
		const gfloat *p = lrg_sprite_shatter_get_piece (a, i, &nf);
		const gfloat *q = lrg_sprite_shatter_get_piece (b, i, &nb);
		guint         k;

		g_assert_cmpuint (nf, ==, nb);
		g_assert_cmpint (memcmp (p, q, nf * sizeof (gfloat)), ==, 0);
		g_assert_cmpfloat (poly_area (p, nf / 2), >, 0.0);
		total += poly_area (p, nf / 2);
		for (k = 0; k < nf / 2; k++)
		{
			const gfloat *u = p + 2 * k;
			const gfloat *v = p + 2 * ((k + 1) % (nf / 2));
			const gfloat *w = p + 2 * ((k + 2) % (nf / 2));

			g_assert_cmpfloat (fabsf (u[0]), <=, 1.0f + 1e-5f);
			g_assert_cmpfloat (fabsf (u[1]), <=, 0.75f + 1e-5f);
			g_assert_cmpfloat ((v[0] - u[0]) * (w[1] - v[1]) - (v[1] - u[1]) * (w[0] - v[0]), >=, -1e-6f);
		}
		/* no physics: no bodies */
		g_assert_null (lrg_sprite_shatter_get_piece_body (a, i));
	}
	g_assert_cmpfloat_with_epsilon (total, 3.0, 1e-4);
	g_assert_null (lrg_sprite_shatter_get_piece (a, 999, &i));
	for (i = 0; i < MIN (n, lrg_sprite_shatter_get_piece_count (c)) && !differ; i++)
	{
		guint nf;
		guint nc;
		const gfloat *p = lrg_sprite_shatter_get_piece (a, i, &nf);
		const gfloat *q = lrg_sprite_shatter_get_piece (c, i, &nc);

		differ = nf != nc || memcmp (p, q, nf * sizeof (gfloat)) != 0;
	}
	g_assert_true (differ);
	/* no window: drawing does nothing */
	lrg_sprite_shatter_set_texture (a, NULL, NULL);
	lrg_sprite_shatter_draw (a);
}

/* A round alpha mask drops the corner pieces. */
static void
test_shatter_alpha (void)
{
	g_autoptr(LrgSpriteShatter) s = lrg_sprite_shatter_new ("plate", 2.0f, 2.0f, NULL);
	guint8                      mask[64 * 64];
	gdouble                     total = 0.0;
	guint                       x;
	guint                       y;
	guint                       i;

	for (y = 0; y < 64; y++)
		for (x = 0; x < 64; x++)
		{
			gdouble dx = x + 0.5 - 32.0;
			gdouble dy = y + 0.5 - 32.0;

			mask[y * 64 + x] = dx * dx + dy * dy < 20.0 * 20.0 ? 255 : 0;
		}
	g_object_set (s, "pieces", 64u, NULL);
	lrg_sprite_shatter_set_alpha_mask (s, mask, sizeof (mask), 64, 64);
	lrg_sprite_shatter_shatter (s, 0.0f, 0.0f, 0.0f);
	for (i = 0; i < lrg_sprite_shatter_get_piece_count (s); i++)
	{
		guint         nf;
		const gfloat *p = lrg_sprite_shatter_get_piece (s, i, &nf);

		total += poly_area (p, nf / 2);
	}
	/* less than the square, at least the disc (radius 0.625 m) */
	g_assert_cmpfloat (total, <, 4.0 - 0.05);
	g_assert_cmpfloat (total, >, G_PI * 0.625 * 0.625);
	/* a mask of the wrong size is ignored */
	lrg_sprite_shatter_set_alpha_mask (s, mask, 10, 64, 64);
}

/* With physics, pieces are polygon bodies that fly away from the hit;
 * damage through the world breaks it only past its health; the state
 * rebuilds the same pieces; restore makes it whole. */
static void
test_shatter_physics_damage_state (void)
{
	g_autoptr(LrgPhysicsWorld)     phys = lrg_physics_world_new ();
	g_autoptr(LrgDestructionWorld) world = lrg_destruction_world_new ();
	g_autoptr(LrgSpriteShatter)    s = lrg_sprite_shatter_new ("window", 1.0f, 1.0f, NULL);
	g_autoptr(LrgDamageEvent)      tap = NULL;
	g_autoptr(LrgDamageEvent)      blast = NULL;
	g_autoptr(LrgStateBuffer)      buf = lrg_state_buffer_new ();
	g_autoptr(GError)              error = NULL;
	gdouble                        near[3] = { 0.2, 0.0, 0.0 };
	guint                          n;
	guint                          i;
	gfloat                         first[2];
	gdouble                        lifetime = 0.0;

	lrg_physics_world_set_gravity (phys, 0.0f, 0.0f);
	lrg_sprite_shatter_set_physics (s, phys);
	g_assert_true (lrg_destruction_world_add (world, LRG_DESTRUCTIBLE (s), &error));
	tap = lrg_damage_event_new_explosion (near, 1.0, 1e-3);
	blast = lrg_damage_event_new_explosion (near, 1.0, 5e4);
	lrg_destruction_world_apply_damage (world, tap, &error);
	g_assert_false (lrg_sprite_shatter_is_broken (s));
	g_assert_cmpint (lrg_destructible_get_state (LRG_DESTRUCTIBLE (s)), ==, LRG_DESTRUCTIBLE_STATE_INTACT);
	lrg_destruction_world_apply_damage (world, blast, &error);
	g_assert_true (lrg_sprite_shatter_is_broken (s));
	g_assert_cmpint (lrg_destructible_get_state (LRG_DESTRUCTIBLE (s)), ==, LRG_DESTRUCTIBLE_STATE_DESTROYED);
	n = lrg_sprite_shatter_get_piece_count (s);
	g_assert_cmpuint (lrg_physics_world_get_body_count (phys), ==, n);
	for (i = 0; i < n; i++)
	{
		LrgRigidBody *b = lrg_sprite_shatter_get_piece_body (s, i);
		gfloat        x;
		gfloat        y;
		gfloat        vx;
		gfloat        vy;

		g_assert_nonnull (b);
		g_assert_cmpint (lrg_rigid_body_get_shape_type (b), ==, LRG_COLLISION_SHAPE_POLYGON);
		lrg_rigid_body_get_position (b, &x, &y);
		lrg_rigid_body_get_velocity (b, &vx, &vy);
		/* away from the hit at (0.2, 0) */
		g_assert_cmpfloat ((x - 0.2f) * vx + y * vy, >=, 0.0f);
	}
	lrg_rigid_body_get_position (lrg_sprite_shatter_get_piece_body (s, 0), &first[0], &first[1]);

	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (s), buf);
	lrg_destructible_restore (LRG_DESTRUCTIBLE (s));
	g_assert_false (lrg_sprite_shatter_is_broken (s));
	g_assert_cmpuint (lrg_physics_world_get_body_count (phys), ==, 0);
	{
		g_autoptr(LrgStateBuffer) in = lrg_state_buffer_new_from_data (lrg_state_buffer_get_data (buf, NULL),
		                                                               lrg_state_buffer_get_size (buf));
		g_autoptr(LrgStateBuffer) cut = lrg_state_buffer_new_from_data (lrg_state_buffer_get_data (buf, NULL), 6);
		g_autoptr(GError)         e = NULL;
		gfloat                    again[2];

		g_assert_true (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (s), in, &error));
		g_assert_cmpuint (lrg_sprite_shatter_get_piece_count (s), ==, n);
		lrg_rigid_body_get_position (lrg_sprite_shatter_get_piece_body (s, 0), &again[0], &again[1]);
		g_assert_cmpfloat (again[0], ==, first[0]);
		g_assert_cmpfloat (again[1], ==, first[1]);
		g_assert_false (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (s), cut, &e));
		g_assert_error (e, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_CORRUPT);
		g_assert_cmpuint (lrg_sprite_shatter_get_piece_count (s), ==, n);
	}
	/* pieces go with their lifetime; moving to another world moves them */
	g_object_get (s, "piece-lifetime", &lifetime, NULL);
	g_assert_cmpfloat (lifetime, ==, 8.0);
	lrg_sprite_shatter_set_physics (s, NULL);
	g_assert_cmpuint (lrg_physics_world_get_body_count (phys), ==, 0);
	lrg_sprite_shatter_set_physics (s, phys);
	g_assert_cmpuint (lrg_physics_world_get_body_count (phys), ==, n);
	lrg_destructible_step (LRG_DESTRUCTIBLE (s), 9.0);
	g_assert_cmpuint (lrg_sprite_shatter_get_piece_count (s), ==, 0);
	g_assert_cmpuint (lrg_physics_world_get_body_count (phys), ==, 0);
}

/* ==========================================================================
 * Rollback with the physics world (transient pieces)
 * ========================================================================== */

typedef struct
{
	LrgStateBuffer *world;
	LrgStateBuffer *own;
} Snap;

static void
snap (LrgPhysicsWorld *w,
      LrgSimStateful  *d,
      Snap            *out)
{
	out->world = lrg_state_buffer_new ();
	out->own = lrg_state_buffer_new ();
	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (w), out->world);
	lrg_sim_stateful_save_state (d, out->own);
}

static gboolean
restore_snap (LrgPhysicsWorld *w,
              LrgSimStateful  *d,
              Snap            *in,
              gboolean         world_first)
{
	g_autoptr(LrgStateBuffer) a = lrg_state_buffer_new_from_data (lrg_state_buffer_get_data (in->world, NULL),
	                                                              lrg_state_buffer_get_size (in->world));
	g_autoptr(LrgStateBuffer) b = lrg_state_buffer_new_from_data (lrg_state_buffer_get_data (in->own, NULL),
	                                                              lrg_state_buffer_get_size (in->own));
	g_autoptr(GError)         error = NULL;
	gboolean                  ok;

	if (world_first)
		ok = lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (w), a, &error) && lrg_sim_stateful_load_state (d, b, &error);
	else
		ok = lrg_sim_stateful_load_state (d, b, &error) && lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (w), a, &error);
	g_assert_no_error (error);
	return ok;
}

static gint
compare_triple (gconstpointer a,
                gconstpointer b)
{
	const gfloat *x = a;
	const gfloat *y = b;
	guint         k;

	for (k = 0; k < 3; k++)
		if (x[k] != y[k])
			return x[k] < y[k] ? -1 : 1;
	return 0;
}

/* the positions of every dynamic body */
static GArray *
dynamic_positions (LrgPhysicsWorld *w)
{
	GArray    *out = g_array_new (FALSE, FALSE, sizeof (gfloat));
	GPtrArray *bodies = lrg_physics_world_get_bodies (w);
	guint      i;

	for (i = 0; i < bodies->len; i++)
	{
		LrgRigidBody *b = g_ptr_array_index (bodies, i);
		gfloat        p[3];

		if (lrg_rigid_body_get_body_type (b) != LRG_RIGID_BODY_DYNAMIC)
			continue;
		lrg_rigid_body_get_position (b, &p[0], &p[1]);
		p[2] = lrg_rigid_body_get_rotation (b);
		g_array_append_vals (out, p, 3);
	}
	/* as a set: recreated pieces may sit elsewhere in the world's list */
	qsort (out->data, out->len / 3, 3 * sizeof (gfloat), compare_triple);
	return out;
}

static void
run_steps (LrgPhysicsWorld *w,
           LrgDestructible *d,
           guint            n)
{
	guint i;

	for (i = 0; i < n; i++)
	{
		lrg_physics_world_step (w, 1.0f / 60.0f);
		lrg_destructible_step (d, 1.0 / 60.0);
	}
}

/* A rollback mid-fall replays the same fall, whichever loads first; a
 * plain box of the world's own (not transient) rides along. */
static void
test_rollback_terrain (void)
{
	g_autoptr(LrgPhysicsWorld)          w = lrg_physics_world_new ();
	g_autoptr(LrgDestructibleTerrain2D) t = lrg_destructible_terrain2d_new ("f", 100, 100, 0.1f, NULL);
	g_autoptr(LrgRigidBody)             ball = lrg_rigid_body_new (LRG_RIGID_BODY_DYNAMIC);
	g_autoptr(GArray)                   expect = NULL;
	Snap                                sn;
	guint                               order;

	g_object_set (w, "contact-solver", TRUE, NULL);
	lrg_rigid_body_set_circle_shape (ball, 0.3f);
	lrg_rigid_body_set_position (ball, 1.0f, 2.0f);
	lrg_physics_world_add_body (w, ball);
	g_assert_false (lrg_rigid_body_get_transient (ball));
	lrg_destructible_terrain2d_set_physics (t, w);
	lrg_destructible_terrain2d_fill_rect (t, 0, 80, 100, 20, 1);
	lrg_destructible_terrain2d_fill_rect (t, 45, 40, 4, 40, 1);
	lrg_destructible_terrain2d_fill_rect (t, 30, 30, 34, 10, 1);
	lrg_destructible_terrain2d_update (t);
	lrg_destructible_terrain2d_carve_circle (t, 4.7f, 6.0f, 0.5f);
	run_steps (w, LRG_DESTRUCTIBLE (t), 10);
	g_assert_cmpuint (lrg_destructible_terrain2d_get_island_count (t), ==, 1);
	snap (w, LRG_SIM_STATEFUL (t), &sn);
	run_steps (w, LRG_DESTRUCTIBLE (t), 40);
	expect = dynamic_positions (w);
	for (order = 0; order < 2; order++)
	{
		g_autoptr(GArray) got = NULL;

		g_assert_true (restore_snap (w, LRG_SIM_STATEFUL (t), &sn, order == 0));
		g_assert_cmpuint (lrg_destructible_terrain2d_get_island_count (t), ==, 1);
		run_steps (w, LRG_DESTRUCTIBLE (t), 40);
		got = dynamic_positions (w);
		g_assert_cmpuint (got->len, ==, expect->len);
		g_assert_cmpint (memcmp (got->data, expect->data, got->len * sizeof (gfloat)), ==, 0);
	}
	g_object_unref (sn.world);
	g_object_unref (sn.own);
}

/* Tilemap debris and sprite shards come back from a rollback too, even
 * after their lifetime had removed them. */
static void
test_rollback_tilemap_and_shatter (void)
{
	LrgTilemapLayer                   *layer;
	g_autoptr(LrgTilemap)              map = fortress_map (&layer);
	g_autoptr(LrgPhysicsWorld)         w = lrg_physics_world_new ();
	g_autoptr(LrgDestructibleTilemap)  t = NULL;
	g_autoptr(LrgSpriteShatter)        s = lrg_sprite_shatter_new ("pane", 32.0f, 32.0f, NULL);
	g_autoptr(GArray)                  expect = NULL;
	Snap                               st;
	Snap                               ss;
	guint                              order;

	g_object_set (w, "contact-solver", TRUE, NULL);
	lrg_physics_world_set_gravity (w, 0.0f, 300.0f);
	build_tower (layer);
	t = lrg_destructible_tilemap_new ("t", map, 0, NULL);
	g_object_set (t, "units-per-meter", 32.0, "debris-lifetime", 0.5, NULL);
	lrg_destructible_tilemap_set_physics (t, w);
	g_object_set (s, "units-per-meter", 32.0, "piece-lifetime", 0.5, NULL);
	lrg_sprite_shatter_set_transform (s, 100.0f, 50.0f, 0.0f);
	lrg_sprite_shatter_set_physics (s, w);
	lrg_destructible_tilemap_damage_tile (t, 5, 9, 1.0e9);
	lrg_sprite_shatter_shatter (s, 100.0f, 50.0f, 40.0f);
	run_steps (w, LRG_DESTRUCTIBLE (t), 3);
	snap (w, LRG_SIM_STATEFUL (t), &st);
	ss.world = NULL;
	ss.own = lrg_state_buffer_new ();
	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (s), ss.own);
	g_assert_cmpuint (lrg_destructible_tilemap_get_debris_count (t), ==, 16);
	run_steps (w, LRG_DESTRUCTIBLE (t), 20);
	expect = dynamic_positions (w);
	/* past their lifetimes: all gone */
	lrg_destructible_step (LRG_DESTRUCTIBLE (t), 1.0);
	lrg_destructible_step (LRG_DESTRUCTIBLE (s), 1.0);
	g_assert_cmpuint (lrg_destructible_tilemap_get_debris_count (t), ==, 0);
	g_assert_cmpuint (lrg_sprite_shatter_get_piece_count (s), ==, 0);
	for (order = 0; order < 2; order++)
	{
		g_autoptr(GArray)         got = NULL;
		g_autoptr(LrgStateBuffer) sb = lrg_state_buffer_new_from_data (lrg_state_buffer_get_data (ss.own, NULL),
		                                                               lrg_state_buffer_get_size (ss.own));

		g_assert_true (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (s), sb, NULL));
		g_assert_true (restore_snap (w, LRG_SIM_STATEFUL (t), &st, order == 0));
		g_assert_cmpuint (lrg_destructible_tilemap_get_debris_count (t), ==, 16);
		g_assert_cmpuint (lrg_sprite_shatter_get_piece_count (s), >, 0);
		run_steps (w, LRG_DESTRUCTIBLE (t), 20);
		got = dynamic_positions (w);
		g_assert_cmpuint (got->len, ==, expect->len);
		g_assert_cmpint (memcmp (got->data, expect->data, got->len * sizeof (gfloat)), ==, 0);
	}
	g_object_unref (st.world);
	g_object_unref (st.own);
	g_object_unref (ss.own);
}

/* Units, depth and strength set on an intact map never collapse what
 * was authored; bonds broken by overload stay broken across a rebuild. */
static void
test_tilemap_properties_keep_picture (void)
{
	LrgTilemapLayer                   *layer;
	g_autoptr(LrgTilemap)              map = fortress_map (&layer);
	g_autoptr(LrgDestructibleTilemap)  t = NULL;
	LrgStressSolver                   *solver;
	guint                              broken = 0;
	guint                              i;

	build_tower (layer);
	/* a floating tile, as a designer might draw one */
	lrg_tilemap_layer_set_tile (layer, 9, 1, 1);
	t = lrg_destructible_tilemap_new ("t", map, 0, NULL);
	g_object_set (t, "units-per-meter", 32.0, "depth", 2.0, "strength-scale", 0.2, "structural", TRUE, NULL);
	lrg_destructible_step (LRG_DESTRUCTIBLE (t), 1.0 / 60.0);
	g_assert_cmpuint (lrg_destructible_tilemap_get_broken_count (t), ==, 0);
	g_assert_cmpuint (lrg_tilemap_layer_get_tile (layer, 9, 1), ==, 1);
	/* a crack (a bond broken without separating anything) survives the
	 * rebuild a units or depth change makes */
	solver = lrg_destructible_tilemap_get_solver (t);
	for (i = 0; i < lrg_stress_solver_get_bond_count (solver); i++)
	{
		guint a;
		guint b;
		gint  ax;
		gint  ay;
		gint  bx;
		gint  by;

		lrg_stress_solver_get_bond_nodes (solver, i, &a, &b);
		lrg_destructible_tilemap_get_node_cell (t, a, &ax, &ay);
		lrg_destructible_tilemap_get_node_cell (t, b, &bx, &by);
		if (ax == 5 && ay == 6 && bx == 5 && by == 7)
		{
			lrg_stress_solver_break_bond (solver, i);
			broken++;
		}
	}
	g_assert_cmpuint (broken, ==, 1);
	g_object_set (t, "depth", 2.5, NULL);
	broken = 0;
	for (i = 0; i < lrg_stress_solver_get_bond_count (solver); i++)
	{
		guint a;
		guint b;
		gint  ax;
		gint  ay;
		gint  bx;
		gint  by;

		lrg_stress_solver_get_bond_nodes (solver, i, &a, &b);
		lrg_destructible_tilemap_get_node_cell (t, a, &ax, &ay);
		lrg_destructible_tilemap_get_node_cell (t, b, &bx, &by);
		if (lrg_stress_solver_is_bond_broken (solver, i))
		{
			g_assert_true (ax == 5 && ay == 6 && bx == 5 && by == 7);
			broken++;
		}
	}
	g_assert_cmpuint (broken, ==, 1);
}

/* Non-orthogonal maps are refused. */
static void
test_tilemap_orthogonal_only (void)
{
	LrgTilemapLayer       *layer;
	g_autoptr(LrgTilemap)  map = fortress_map (&layer);

	lrg_tilemap_set_orientation (map, LRG_TILEMAP_ORIENTATION_ISOMETRIC);
	g_assert_null (lrg_destructible_tilemap_new ("t", map, 0, NULL));
}

/* Carving with nonsense numbers carves nothing (and does not crash). */
static void
test_carve_nonsense (void)
{
	g_autoptr(LrgDestructibleTerrain2D) t = half_full ();
	const gfloat                        bad[6] = { 0.0f, 0.0f, INFINITY, 0.0f, 0.0f, 1.0f };

	g_assert_cmpuint (lrg_destructible_terrain2d_carve_circle (t, 1.0f, 1.0f, INFINITY), ==, 0);
	g_assert_cmpuint (lrg_destructible_terrain2d_carve_circle (t, NAN, 1.0f, 1.0f), ==, 0);
	g_assert_cmpuint (lrg_destructible_terrain2d_carve_polygon (t, bad, 6), ==, 0);
}

/* Damage stages authored in an .rtileset (the tileset editor's custom
 * data rows): the keys the destructible tilemap reads come through the
 * asset reader unchanged. */
static void
test_tilemap_rtileset_stages (void)
{
	static const gchar doc[] =
		"version: 1\n"
		"name: fort\n"
		"image: fort.png\n"
		"tile_size: [32, 32]\n"
		"columns: 4\n"
		"tile_count: 8\n"
		"tiles:\n"
		"  - id: 0\n"
		"    data: {damaged_tile: \"2\", destroyed_tile: \"3\", health: \"100\", material: wood}\n"
		"  - id: 3\n"
		"    data: {anchor: \"true\", indestructible: \"true\"}\n";
	g_autoptr(GError)                 error = NULL;
	g_autoptr(LrgTileset)             ts = lrg_tileset_new_from_asset_data (doc, -1, NULL, "fort.rtileset", FALSE, &error);
	g_autoptr(LrgTilemap)             map = NULL;
	g_autoptr(LrgTilemapLayer)        layer = lrg_tilemap_layer_new (4, 4);
	g_autoptr(LrgDestructibleTilemap) t = NULL;

	g_assert_no_error (error);
	g_assert_nonnull (ts);
	g_assert_cmpstr (lrg_tileset_get_tile_data (ts, 0, "damaged_tile"), ==, "2");
	map = lrg_tilemap_new (ts);
	lrg_tilemap_add_layer (map, layer);
	lrg_tilemap_layer_set_tile (layer, 1, 2, 1);   /* stone-like wall tile (id 0) */
	lrg_tilemap_layer_set_tile (layer, 1, 3, 4);   /* bedrock (id 3) */
	t = lrg_destructible_tilemap_new ("fort", map, 0, NULL);
	g_assert_nonnull (t);
	g_object_set (t, "units-per-meter", 32.0, NULL);
	g_assert_cmpfloat (lrg_destructible_tilemap_get_health (t, 1, 2), ==, 100.0);
	/* the cell's own material, wood: the stage tiles follow */
	g_assert_false (lrg_destructible_tilemap_damage_tile (t, 1, 2, 60.0));
	g_assert_cmpuint (lrg_tilemap_layer_get_tile (layer, 1, 2), ==, 2);   /* damaged_tile below half health */
	g_assert_true (lrg_destructible_tilemap_damage_tile (t, 1, 2, 60.0));
	g_assert_cmpuint (lrg_tilemap_layer_get_tile (layer, 1, 2), ==, 3);   /* destroyed_tile: the rubble */
	/* bedrock does not break */
	g_assert_false (lrg_destructible_tilemap_damage_tile (t, 1, 3, 1.0e12));
	g_assert_cmpuint (lrg_tilemap_layer_get_tile (layer, 1, 3), ==, 4);
}

/* Pixel terrain as an image asset: an image with two colours and holes
 * becomes a terrain with a two-entry palette, saves back to the same
 * pixels, and loads onto a game's palette by nearest colour. */
static void
test_terrain_image (void)
{
	g_autofree gchar                    *dir = g_dir_make_tmp ("lrg-t2d-XXXXXX", NULL);
	g_autofree gchar                    *a = g_build_filename (dir, "ground.png", NULL);
	g_autofree gchar                    *b = g_build_filename (dir, "again.png", NULL);
	g_autoptr(GrlColor)                  clear = grl_color_new (0, 0, 0, 0);
	g_autoptr(GrlColor)                  dirt = grl_color_new (120, 80, 40, 255);
	g_autoptr(GrlColor)                  rock = grl_color_new (90, 90, 100, 255);
	g_autoptr(GrlImage)                  img = grl_image_new_color (20, 10, clear);
	g_autoptr(LrgDestructibleTerrain2D)  t = NULL;
	g_autoptr(LrgDestructibleTerrain2D)  game = lrg_destructible_terrain2d_new ("g", 20, 10, 1.0f, NULL);
	g_autoptr(LrgDestructibleTerrain2D)  small = lrg_destructible_terrain2d_new ("s", 5, 5, 1.0f, NULL);
	g_autoptr(GError)                    error = NULL;
	const guint8                         game_rock[4] = { 92, 88, 104, 255 };
	const guint8                         game_dirt[4] = { 118, 82, 38, 255 };
	gint                                 x;
	gint                                 y;

	for (y = 5; y < 10; y++)
		for (x = 0; x < 20; x++)
			grl_image_draw_pixel (img, x, y, y < 8 ? dirt : rock);
	g_assert_true (grl_image_export (img, a));

	t = lrg_destructible_terrain2d_new_from_image ("t", a, 0.5f, NULL, &error);
	g_assert_no_error (error);
	g_assert_cmpint (lrg_destructible_terrain2d_get_width (t), ==, 20);
	g_assert_cmpuint (lrg_destructible_terrain2d_get_solid_count (t), ==, 100);
	g_assert_cmpuint (lrg_destructible_terrain2d_get_pixel (t, 3, 2), ==, 0);
	g_assert_cmpuint (lrg_destructible_terrain2d_get_pixel (t, 3, 6), ==, 1);   /* dirt came first */
	g_assert_cmpuint (lrg_destructible_terrain2d_get_pixel (t, 3, 9), ==, 2);
	/* save, read again: the same picture */
	g_assert_true (lrg_destructible_terrain2d_save_image (t, b, &error));
	{
		g_autoptr(LrgDestructibleTerrain2D) again = lrg_destructible_terrain2d_new_from_image ("a", b, 0.5f, NULL, &error);

		g_assert_no_error (error);
		for (y = 0; y < 10; y++)
			for (x = 0; x < 20; x++)
				g_assert_cmpuint (lrg_destructible_terrain2d_get_pixel (again, x, y), ==,
				                  lrg_destructible_terrain2d_get_pixel (t, x, y));
	}

	/* onto a game's palette: rock is index 7 (bedrock), dirt 3 */
	lrg_destructible_terrain2d_set_palette (game, 3, game_dirt, FALSE);
	lrg_destructible_terrain2d_set_palette (game, 7, game_rock, TRUE);
	g_assert_true (lrg_destructible_terrain2d_load_image (game, a, &error));
	g_assert_cmpuint (lrg_destructible_terrain2d_get_pixel (game, 3, 6), ==, 3);
	g_assert_cmpuint (lrg_destructible_terrain2d_get_pixel (game, 3, 9), ==, 7);
	g_assert_cmpuint (lrg_destructible_terrain2d_get_pixel (game, 3, 2), ==, 0);
	/* bedrock holds a carve */
	lrg_destructible_terrain2d_carve_circle (game, 10.0f, 9.0f, 3.0f);
	g_assert_cmpuint (lrg_destructible_terrain2d_get_pixel (game, 10, 9), ==, 7);
	g_assert_cmpuint (lrg_destructible_terrain2d_get_pixel (game, 10, 7), ==, 0);

	/* errors: another size, no file */
	g_assert_false (lrg_destructible_terrain2d_load_image (small, a, &error));
	g_assert_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_INVALID_ARGUMENT);
	g_clear_error (&error);
	g_assert_cmpuint (lrg_destructible_terrain2d_get_solid_count (small), ==, 0);
	g_assert_null (lrg_destructible_terrain2d_new_from_image ("n", "/nonexistent/x.png", 1.0f, NULL, &error));
	g_assert_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_IO);
	g_clear_error (&error);
	g_assert_false (lrg_destructible_terrain2d_save_image (t, "/nonexistent/dir/x.png", &error));
	g_assert_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_IO);
	g_clear_error (&error);

	g_unlink (a);
	g_unlink (b);
	g_rmdir (dir);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/destruction-2d/terrain/basics", test_basics);
	g_test_add_func ("/destruction-2d/terrain/carve-reference", test_carve_reference);
	g_test_add_func ("/destruction-2d/terrain/carve-polygon", test_carve_polygon);
	g_test_add_func ("/destruction-2d/terrain/outlines", test_outlines);
	g_test_add_func ("/destruction-2d/terrain/islands-dust-and-bedrock", test_islands_dust_and_bedrock);
	g_test_add_func ("/destruction-2d/terrain/island-falls-and-rests", test_island_falls_and_rests);
	g_test_add_func ("/destruction-2d/terrain/damage-and-restore", test_damage_and_restore);
	g_test_add_func ("/destruction-2d/terrain/state", test_state);
	g_test_add_func ("/destruction-2d/tilemap/health-and-stages", test_tilemap_health_and_stages);
	g_test_add_func ("/destruction-2d/tilemap/collapse", test_tilemap_collapse);
	g_test_add_func ("/destruction-2d/tilemap/overload", test_tilemap_overload);
	g_test_add_func ("/destruction-2d/tilemap/explosion-and-state", test_tilemap_explosion_and_state);
	g_test_add_func ("/destruction-2d/shatter/pieces", test_shatter_pieces);
	g_test_add_func ("/destruction-2d/shatter/alpha", test_shatter_alpha);
	g_test_add_func ("/destruction-2d/shatter/physics-damage-state", test_shatter_physics_damage_state);
	g_test_add_func ("/destruction-2d/rollback/terrain", test_rollback_terrain);
	g_test_add_func ("/destruction-2d/rollback/tilemap-and-shatter", test_rollback_tilemap_and_shatter);
	g_test_add_func ("/destruction-2d/tilemap/properties-keep-picture", test_tilemap_properties_keep_picture);
	g_test_add_func ("/destruction-2d/tilemap/orthogonal-only", test_tilemap_orthogonal_only);
	g_test_add_func ("/destruction-2d/terrain/carve-nonsense", test_carve_nonsense);
	g_test_add_func ("/destruction-2d/tilemap/rtileset-stages", test_tilemap_rtileset_stages);
	g_test_add_func ("/destruction-2d/terrain/image", test_terrain_image);
	return g_test_run ();
}
