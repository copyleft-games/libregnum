/* test-destructible-occupancy.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The occupancy query of the LrgDestructible interface (0.17):
 * lrg_destructible_get_occupancy(), lrg_destructible_segment_matter()
 * and lrg_destructible_segment_blocked(), for a destructible without the
 * virtual method (the TestBox of destruction-fixture.h: its bounds box,
 * as before) and for every implementation in the library: fractured
 * mesh, tilemap, pixel terrain, terrain, heightfield, voxel world,
 * sprite, deformable mesh and vehicle.
 *
 * Each implementation is asked about an empty box, a full box and a half
 * box, gets a hole and is asked again where the hole is (0, although the
 * bounds still cover the place), reports the material of what it found,
 * and has a segment sent through the hole (clear) and through what still
 * stands (blocked). Everything is asked twice: the answers are pure.
 */

#include "destruction-fixture.h"

#define EPS (1.0e-9)

/* ask:
 * The occupancy of the box @x0 .. @z1, asked twice (the same answer and
 * the same material both times, or the test fails). */
static gdouble
ask (gpointer                 destructible,
     gdouble                  x0,
     gdouble                  y0,
     gdouble                  z0,
     gdouble                  x1,
     gdouble                  y1,
     gdouble                  z1,
     LrgDestructionMaterial **material)
{
	LrgDestructionMaterial *first = NULL;
	LrgDestructionMaterial *second = NULL;
	gdouble                 lo[3];
	gdouble                 hi[3];
	gdouble                 a;
	gdouble                 b;

	lo[0] = x0;
	lo[1] = y0;
	lo[2] = z0;
	hi[0] = x1;
	hi[1] = y1;
	hi[2] = z1;
	a = lrg_destructible_get_occupancy (LRG_DESTRUCTIBLE (destructible), lo, hi, &first);
	b = lrg_destructible_get_occupancy (LRG_DESTRUCTIBLE (destructible), lo, hi, &second);
	g_assert_cmpfloat (a, ==, b);
	g_assert_true (first == second);
	g_assert_cmpfloat (a, >=, 0.0);
	g_assert_cmpfloat (a, <=, 1.0);
	/* matter and its material come together (every fixture has one) */
	g_assert_true ((a > 0.0) == (first != NULL));
	/* the material is optional */
	g_assert_cmpfloat (lrg_destructible_get_occupancy (LRG_DESTRUCTIBLE (destructible), lo, hi, NULL), ==, a);
	if (material != NULL)
		*material = first;
	return a;
}

/* shoot:
 * A segment, asked both ways and twice; returns whether it is blocked,
 * the hit parameter and the thickness. */
static gboolean
shoot (gpointer  destructible,
       gdouble   x0,
       gdouble   y0,
       gdouble   z0,
       gdouble   x1,
       gdouble   y1,
       gdouble   z1,
       gdouble   radius,
       gdouble  *hit_t,
       gdouble  *thickness)
{
	gdouble  from[3];
	gdouble  to[3];
	gdouble  t1 = -1.0;
	gdouble  t2 = -1.0;
	gdouble  t3 = -1.0;
	gdouble  th1 = -1.0;
	gdouble  th2 = -1.0;
	gboolean a;
	gboolean b;
	gboolean c;

	from[0] = x0;
	from[1] = y0;
	from[2] = z0;
	to[0] = x1;
	to[1] = y1;
	to[2] = z1;
	a = lrg_destructible_segment_matter (LRG_DESTRUCTIBLE (destructible), from, to, radius, &t1, &th1);
	b = lrg_destructible_segment_matter (LRG_DESTRUCTIBLE (destructible), from, to, radius, &t2, &th2);
	c = lrg_destructible_segment_blocked (LRG_DESTRUCTIBLE (destructible), from, to, radius, &t3);
	g_assert_cmpint (a, ==, b);
	g_assert_cmpint (a, ==, c);
	g_assert_cmpfloat (t1, ==, t2);
	g_assert_cmpfloat (t1, ==, t3);
	g_assert_cmpfloat (th1, ==, th2);
	g_assert_cmpfloat (t1, >=, 0.0);
	g_assert_cmpfloat (t1, <=, 1.0);
	if (!a)
	{
		g_assert_cmpfloat (t1, ==, 0.0);
		g_assert_cmpfloat (th1, ==, 0.0);
	}
	/* the outputs are optional */
	g_assert_cmpint (lrg_destructible_segment_matter (LRG_DESTRUCTIBLE (destructible), from, to, radius, NULL, NULL),
	                 ==, a);
	g_assert_cmpint (lrg_destructible_segment_blocked (LRG_DESTRUCTIBLE (destructible), from, to, radius, NULL), ==, a);
	if (hit_t != NULL)
		*hit_t = t1;
	if (thickness != NULL)
		*thickness = th1;
	return a;
}

static const gchar *
name_of (LrgDestructionMaterial *material)
{
	return material != NULL ? lrg_destruction_material_get_name (material) : NULL;
}

/* ==========================================================================
 * A destructible without the virtual method: its bounds box
 * ========================================================================== */

static void
test_default (void)
{
	const gdouble           mn[3] = { 0.0, 0.0, 0.0 };
	const gdouble           mx[3] = { 4.0, 2.0, 1.0 };
	const gdouble           inside_out_lo[3] = { 1.0, 1.0, 0.2 };
	const gdouble           inside_out_hi[3] = { 0.0, 1.5, 0.8 };
	const gdouble           nan_lo[3] = { NAN, 0.0, 0.0 };
	g_autoptr(TestBox)      box = test_box_new ("box", mn, mx, "wood");
	g_autoptr(TestBox)      flat = test_box_new_flat ("flat", 0.0, 0.0, 4.0, 2.0);
	LrgDestructionMaterial *material = NULL;
	gdouble                 t;
	gdouble                 thickness;

	g_assert_null (LRG_DESTRUCTIBLE_GET_IFACE (box)->occupancy);

	/* empty, full, half, a corner */
	g_assert_cmpfloat (ask (box, 5.0, 0.0, 0.0, 6.0, 1.0, 1.0, &material), ==, 0.0);
	g_assert_null (material);
	g_assert_cmpfloat (ask (box, 1.0, 0.5, 0.2, 2.0, 1.5, 0.8, &material), ==, 1.0);
	g_assert_cmpstr (name_of (material), ==, "wood");
	g_assert_true (material == lrg_destructible_get_material (LRG_DESTRUCTIBLE (box)));
	g_assert_cmpfloat_with_epsilon (ask (box, 3.0, 0.0, 0.0, 5.0, 2.0, 1.0, NULL), 0.5, EPS);
	g_assert_cmpfloat_with_epsilon (ask (box, -1.0, -1.0, -1.0, 1.0, 1.0, 1.0, NULL), 0.125, EPS);
	/* a box that only touches shares nothing */
	g_assert_cmpfloat (ask (box, 4.0, 0.0, 0.0, 5.0, 2.0, 1.0, NULL), ==, 0.0);
	/* a point (widened by the wrapper), inside and outside */
	g_assert_cmpfloat (ask (box, 1.0, 1.0, 0.5, 1.0, 1.0, 0.5, NULL), ==, 1.0);
	g_assert_cmpfloat (ask (box, 9.0, 1.0, 0.5, 9.0, 1.0, 0.5, NULL), ==, 0.0);
	/* inside out, not a number */
	g_assert_cmpfloat (lrg_destructible_get_occupancy (LRG_DESTRUCTIBLE (box), inside_out_lo, inside_out_hi, &material),
	                   ==, 0.0);
	g_assert_null (material);
	g_assert_cmpfloat (lrg_destructible_get_occupancy (LRG_DESTRUCTIBLE (box), nan_lo, mx, NULL), ==, 0.0);

	/* 2D: Z does not matter, neither the box's nor the bounds' (0 .. 0) */
	g_assert_cmpfloat (ask (flat, 1.0, 0.5, 100.0, 2.0, 1.5, 200.0, &material), ==, 1.0);
	g_assert_cmpstr (name_of (material), ==, "brick");
	g_assert_cmpfloat_with_epsilon (ask (flat, 3.0, 0.0, -7.0, 5.0, 2.0, -6.0, NULL), 0.5, EPS);
	g_assert_cmpfloat (ask (flat, 5.0, 0.0, 0.0, 6.0, 1.0, 0.0, NULL), ==, 0.0);

	/* segments: answered exactly from the box. Through the middle along
	 * X: enters at x = 0 (t = 0.25 of -2 .. 6), 4 m thick */
	g_assert_true (shoot (box, -2.0, 1.0, 0.5, 6.0, 1.0, 0.5, 0.0, &t, &thickness));
	g_assert_cmpfloat_with_epsilon (t, 0.25, EPS);
	g_assert_cmpfloat_with_epsilon (thickness, 4.0, EPS);
	/* past it */
	g_assert_false (shoot (box, -2.0, 3.0, 0.5, 6.0, 3.0, 0.5, 0.0, NULL, NULL));
	/* a corridor that only grazes it: blocked from where the grown box
	 * starts, by the box's thinnest side */
	g_assert_true (shoot (box, -2.0, 2.3, 0.5, 6.0, 2.3, 0.5, 0.5, &t, &thickness));
	g_assert_cmpfloat_with_epsilon (t, 1.5 / 8.0, EPS);
	g_assert_cmpfloat_with_epsilon (thickness, 1.0, EPS);
	/* the flat box blocks in XY whatever the Z */
	g_assert_true (shoot (flat, -2.0, 1.0, 50.0, 6.0, 1.0, 60.0, 0.0, NULL, NULL));
	/* a negative radius, a segment that is not a number */
	g_assert_false (shoot (box, -2.0, 1.0, 0.5, 6.0, 1.0, 0.5, -1.0, NULL, NULL));
	g_assert_false (shoot (box, NAN, 1.0, 0.5, 6.0, 1.0, 0.5, 0.0, NULL, NULL));

	/* destroyed: nothing is left, as fire and the planner assumed */
	box->state = LRG_DESTRUCTIBLE_STATE_DESTROYED;
	g_assert_cmpfloat (ask (box, 1.0, 0.5, 0.2, 2.0, 1.5, 0.8, NULL), ==, 0.0);
	g_assert_false (shoot (box, -2.0, 1.0, 0.5, 6.0, 1.0, 0.5, 0.0, NULL, NULL));
}

/* ==========================================================================
 * LrgDestructibleMesh
 * ========================================================================== */

/* a 4 x 3 x 0.3 m brick wall standing on y = 0, centred on x and z */
static LrgDestructibleMesh *
brick_wall (const gchar *id)
{
	g_autoptr(LrgFracture)            f = lrg_fracture_new ();
	g_autoptr(LrgDestructionMaterial) brick = lrg_destruction_material_new_preset ("brick", NULL);
	LrgDestructibleMesh              *mesh = lrg_destructible_mesh_new (id);
	const gfloat                      half[3] = { 2.0f, 1.5f, 0.15f };
	gfloat                            m[16];

	g_assert_true (lrg_fracture_set_box (f, half, NULL));
	g_object_set (f, "chunk-count", 24, "seed", 3, "seed-mode", LRG_FRACTURE_SEED_GRID, "grid-jitter", 0.3f, NULL);
	g_assert_true (lrg_fracture_build (f, NULL));
	lrg_math3d_identity (m);
	m[13] = 1.5f;
	g_assert_cmpuint (lrg_destructible_mesh_add_part (mesh, f, brick, m, NULL), ==, 0);
	return mesh;
}

static void
test_mesh (void)
{
	g_autoptr(LrgDestructibleMesh) mesh = brick_wall ("wall");
	g_autoptr(LrgDamageEvent)      ev = NULL;
	LrgDestructionMaterial        *material = NULL;
	const gdouble                  at[3] = { 0.0, 1.5, 0.0 };
	gdouble                        lo[3];
	gdouble                        hi[3];
	gdouble                        t;
	gdouble                        thickness;
	guint                          gone = 0;
	guint                          i;

	/* before preparing: the bounds of its parts, like the default */
	g_assert_cmpfloat (ask (mesh, -0.5, 1.0, -0.1, 0.5, 2.0, 0.1, &material), ==, 1.0);
	g_assert_cmpstr (name_of (material), ==, "brick");
	g_assert_cmpfloat_with_epsilon (ask (mesh, 1.0, 0.0, -0.15, 3.0, 3.0, 0.15, NULL), 0.5, 1e-6);

	g_assert_true (lrg_destructible_mesh_prepare (mesh, NULL));
	g_assert_nonnull (LRG_DESTRUCTIBLE_GET_IFACE (mesh)->occupancy);

	/* empty: beside the wall, and in front of it */
	g_assert_cmpfloat (ask (mesh, 3.0, 0.0, -0.1, 4.0, 1.0, 0.1, &material), ==, 0.0);
	g_assert_null (material);
	g_assert_cmpfloat (ask (mesh, -0.5, 1.0, 0.5, 0.5, 2.0, 1.0, NULL), ==, 0.0);
	/* full: a box in the middle of the wall, across several chunks */
	g_assert_cmpfloat_with_epsilon (ask (mesh, -1.0, 0.5, -0.1, 1.0, 2.5, 0.1, &material), 1.0, 0.03);
	g_assert_cmpstr (name_of (material), ==, "brick");
	/* the whole wall in a box of twice its volume: exact chunk volumes */
	g_assert_cmpfloat_with_epsilon (ask (mesh, -2.0, 0.0, -0.15, 2.0, 3.0, 0.45, NULL), 0.5, 1e-4);
	/* half: a box that sticks out of the front face by half its depth
	 * (chunks cut by the box are estimated: a few percent) */
	g_assert_cmpfloat_with_epsilon (ask (mesh, -1.0, 0.5, 0.05, 1.0, 2.5, 0.25, NULL), 0.5, 0.03);
	/* and one that sticks out of its end */
	g_assert_cmpfloat_with_epsilon (ask (mesh, 1.5, 0.5, -0.1, 2.5, 2.5, 0.1, NULL), 0.5, 0.03);
	/* a probe much smaller than a chunk */
	g_assert_cmpfloat (ask (mesh, -0.01, 1.49, -0.01, 0.01, 1.51, 0.01, NULL), ==, 1.0);

	/* a line through the middle: blocked at the front face, 0.3 m thick */
	g_assert_true (shoot (mesh, 0.0, 1.5, -5.0, 0.0, 1.5, 5.0, 0.0, &t, &thickness));
	g_assert_cmpfloat_with_epsilon (t, 4.85 / 10.0, 1e-6);
	g_assert_cmpfloat_with_epsilon (thickness, 0.3, 0.01);
	/* a walker's corridor beside the wall's end does not touch it; one
	 * that overlaps the end does */
	g_assert_false (shoot (mesh, 2.6, 1.0, -5.0, 2.6, 1.0, 5.0, 0.4, NULL, NULL));
	g_assert_true (shoot (mesh, 2.3, 1.0, -5.0, 2.3, 1.0, 5.0, 0.4, NULL, NULL));

	/* a blast in the middle makes a hole */
	ev = lrg_damage_event_new_explosion (at, 0.8, 1.0e8);
	g_assert_true (lrg_destructible_apply_damage (LRG_DESTRUCTIBLE (mesh), ev, NULL, NULL));
	g_assert_cmpint (lrg_destructible_get_state (LRG_DESTRUCTIBLE (mesh)), ==, LRG_DESTRUCTIBLE_STATE_BROKEN);
	lrg_destructible_get_bounds (LRG_DESTRUCTIBLE (mesh), lo, hi);
	/* the bounds still span the middle */
	g_assert_cmpfloat (lo[0], <, -1.0);
	g_assert_cmpfloat (hi[0], >, 1.0);
	g_assert_cmpfloat (lo[1], <, 1.0);
	g_assert_cmpfloat (hi[1], >, 2.0);

	/* but the hole is air: at its centre ... */
	g_assert_cmpfloat (ask (mesh, -0.1, 1.4, -0.1, 0.1, 1.6, 0.1, &material), ==, 0.0);
	g_assert_null (material);
	/* ... and round the middle of every chunk that left */
	for (i = 0; i < lrg_destructible_mesh_get_chunk_count (mesh); i++)
	{
		const LrgFractureChunk *c = lrg_destructible_mesh_get_chunk (mesh, i, NULL);
		gfloat                  com[3];

		lrg_fracture_chunk_get_center_of_mass (c, com);
		if (lrg_destructible_mesh_get_chunk_state (mesh, i) == LRG_DESTRUCTION_CHUNK_ATTACHED)
		{
			/* what stands is still matter */
			g_assert_cmpfloat (ask (mesh, com[0] - 0.01, com[1] + 1.5 - 0.01, com[2] - 0.01,
			                        com[0] + 0.01, com[1] + 1.5 + 0.01, com[2] + 0.01, NULL), ==, 1.0);
			continue;
		}
		gone++;
		g_assert_cmpfloat (ask (mesh, com[0] - 0.01, com[1] + 1.5 - 0.01, com[2] - 0.01,
		                        com[0] + 0.01, com[1] + 1.5 + 0.01, com[2] + 0.01, NULL), ==, 0.0);
	}
	g_assert_cmpuint (gone, >, 0);
	g_assert_cmpuint (gone, <, lrg_destructible_mesh_get_chunk_count (mesh));

	/* the line through the hole is clear; one through what stands is not */
	g_assert_false (shoot (mesh, 0.0, 1.5, -5.0, 0.0, 1.5, 5.0, 0.0, NULL, NULL));
	g_assert_true (shoot (mesh, 1.8, 0.2, -5.0, 1.8, 0.2, 5.0, 0.0, &t, &thickness));
	g_assert_cmpfloat_with_epsilon (thickness, 0.3, 0.01);

	/* restored: matter again */
	lrg_destructible_restore (LRG_DESTRUCTIBLE (mesh));
	g_assert_cmpfloat (ask (mesh, -0.1, 1.4, -0.1, 0.1, 1.6, 0.1, NULL), ==, 1.0);
	g_assert_true (shoot (mesh, 0.0, 1.5, -5.0, 0.0, 1.5, 5.0, 0.0, NULL, NULL));
}

/* ==========================================================================
 * LrgDestructibleTilemap
 * ========================================================================== */

static void
test_tilemap (void)
{
	g_autoptr(LrgTileset)             ts = lrg_tileset_new_empty (32, 32, 4, 8);
	g_autoptr(LrgTilemap)             map = lrg_tilemap_new (ts);
	g_autoptr(LrgTilemapLayer)        layer = lrg_tilemap_layer_new (12, 10);
	g_autoptr(LrgDestructibleTilemap) t = NULL;
	LrgDestructionMaterial           *material = NULL;
	gdouble                           lo[3];
	gdouble                           hi[3];
	gdouble                           thickness;
	guint                             x;

	/* a wall of stone along row 4 (y = 128 .. 160), one wooden tile in it */
	lrg_tileset_set_tile_data (ts, 0, "health", "100");
	lrg_tileset_set_tile_data (ts, 1, "health", "100");
	lrg_tileset_set_tile_data (ts, 1, "material", "wood");
	lrg_tilemap_add_layer (map, layer);
	for (x = 0; x < 12; x++)
		lrg_tilemap_layer_set_tile (layer, x, 4, x == 9 ? 2 : 1);
	t = lrg_destructible_tilemap_new ("tiles", map, 0, NULL);
	g_assert_nonnull (t);
	g_object_set (t, "units-per-meter", 32.0, NULL);
	g_assert_cmpint (lrg_destructible_get_dimension (LRG_DESTRUCTIBLE (t)), ==, LRG_DESTRUCTION_DIMENSION_2D);

	/* empty (a row without tiles), full (inside a tile), half (across
	 * the wall's top edge), a quarter (a corner of the map) */
	g_assert_cmpfloat (ask (t, 64.0, 32.0, 0.0, 96.0, 64.0, 0.0, &material), ==, 0.0);
	g_assert_null (material);
	g_assert_cmpfloat (ask (t, 70.0, 130.0, 0.0, 90.0, 150.0, 0.0, &material), ==, 1.0);
	g_assert_cmpstr (name_of (material), ==, "stone");
	g_assert_cmpfloat_with_epsilon (ask (t, 64.0, 112.0, 0.0, 128.0, 144.0, 0.0, NULL), 0.5, EPS);
	g_assert_cmpfloat_with_epsilon (ask (t, -16.0, 112.0, 0.0, 16.0, 144.0, 0.0, NULL), 0.25, EPS);
	/* the wooden tile is told apart */
	g_assert_cmpfloat (ask (t, 290.0, 130.0, 0.0, 310.0, 150.0, 0.0, &material), ==, 1.0);
	g_assert_cmpstr (name_of (material), ==, "wood");
	/* Z is ignored */
	g_assert_cmpfloat (ask (t, 70.0, 130.0, 500.0, 90.0, 150.0, 900.0, NULL), ==, 1.0);

	/* down through the wall at column 3: 32 units of it */
	g_assert_true (shoot (t, 112.0, 0.0, 0.0, 112.0, 320.0, 0.0, 0.0, NULL, &thickness));
	g_assert_cmpfloat_with_epsilon (thickness, 32.0, 0.01);

	/* a pickaxe takes tile (3, 4) out */
	g_assert_true (lrg_destructible_tilemap_damage_tile (t, 3, 4, 1000.0));
	lrg_destructible_get_bounds (LRG_DESTRUCTIBLE (t), lo, hi);
	g_assert_cmpfloat (lo[0], <=, 96.0);
	g_assert_cmpfloat (hi[0], >=, 128.0);
	g_assert_cmpfloat (lo[1], <=, 128.0);
	g_assert_cmpfloat (hi[1], >=, 160.0);
	g_assert_cmpfloat (ask (t, 96.0, 128.0, 0.0, 128.0, 160.0, 0.0, &material), ==, 0.0);
	g_assert_null (material);
	/* its neighbours stand */
	g_assert_cmpfloat (ask (t, 64.0, 128.0, 0.0, 96.0, 160.0, 0.0, NULL), ==, 1.0);
	g_assert_cmpfloat_with_epsilon (ask (t, 64.0, 128.0, 0.0, 128.0, 160.0, 0.0, NULL), 0.5, EPS);
	/* the same line is clear now; one column further it is not */
	g_assert_false (shoot (t, 112.0, 0.0, 0.0, 112.0, 320.0, 0.0, 0.0, NULL, NULL));
	g_assert_true (shoot (t, 144.0, 0.0, 0.0, 144.0, 320.0, 0.0, 0.0, NULL, NULL));
	/* a body 20 units wide does not fit through a 32-unit gap off centre */
	g_assert_false (shoot (t, 112.0, 0.0, 0.0, 112.0, 320.0, 0.0, 10.0, NULL, NULL));
	g_assert_true (shoot (t, 120.0, 0.0, 0.0, 120.0, 320.0, 0.0, 10.0, NULL, NULL));
}

/* ==========================================================================
 * LrgDestructibleTerrain2D
 * ========================================================================== */

static void
test_terrain2d (void)
{
	g_autoptr(LrgDestructibleTerrain2D) t = lrg_destructible_terrain2d_new ("ground", 160, 80, 0.1f, NULL);
	LrgDestructionMaterial             *material = NULL;
	gdouble                             thickness;

	/* 16 x 8 units of 0.1-unit pixels; the lower half (y >= 4) is ground */
	g_assert_nonnull (t);
	lrg_destructible_terrain2d_fill_rect (t, 0, 40, 160, 40, 1);

	g_assert_cmpfloat (ask (t, 2.0, 1.0, 0.0, 3.0, 2.0, 0.0, &material), ==, 0.0);
	g_assert_null (material);
	g_assert_cmpfloat_with_epsilon (ask (t, 2.0, 5.0, 0.0, 3.0, 6.0, 0.0, &material), 1.0, 1e-5);
	g_assert_true (material == lrg_destructible_get_material (LRG_DESTRUCTIBLE (t)));
	g_assert_cmpfloat_with_epsilon (ask (t, 2.0, 3.5, 0.0, 3.0, 4.5, 0.0, NULL), 0.5, 1e-5);
	/* part of a pixel counts by its part: a box a third of a pixel deep
	 * into the ground */
	g_assert_cmpfloat_with_epsilon (ask (t, 2.0, 3.95, 0.0, 3.0, 4.05, 0.0, NULL), 0.5, 1e-5);
	/* Z is ignored */
	g_assert_cmpfloat_with_epsilon (ask (t, 2.0, 5.0, 40.0, 3.0, 6.0, 50.0, NULL), 1.0, 1e-5);

	/* across the ground: 16 units of it */
	g_assert_true (shoot (t, -1.0, 6.0, 0.0, 17.0, 6.0, 0.0, 0.0, NULL, &thickness));
	g_assert_cmpfloat_with_epsilon (thickness, 16.0, 0.05);

	/* a crater of radius 1 at (8, 6) */
	g_assert_cmpuint (lrg_destructible_terrain2d_carve_circle (t, 8.0f, 6.0f, 1.0f), >, 0);
	g_assert_cmpfloat (ask (t, 7.7, 5.7, 0.0, 8.3, 6.3, 0.0, &material), ==, 0.0);
	g_assert_null (material);
	g_assert_cmpfloat_with_epsilon (ask (t, 2.0, 5.0, 0.0, 3.0, 6.0, 0.0, NULL), 1.0, 1e-5);
	/* the same line now lacks the crater's 2 units */
	g_assert_true (shoot (t, -1.0, 6.0, 0.0, 17.0, 6.0, 0.0, 0.0, NULL, &thickness));
	g_assert_cmpfloat_with_epsilon (thickness, 14.0, 0.2);
	/* a short line inside the crater is clear, though inside the bounds */
	g_assert_false (shoot (t, 7.5, 6.0, 0.0, 8.5, 6.0, 0.0, 0.0, NULL, NULL));
	g_assert_true (shoot (t, 7.5, 7.5, 0.0, 8.5, 7.5, 0.0, 0.0, NULL, NULL));
}

/* ==========================================================================
 * LrgDestructibleTerrain and LrgDestructibleHeightfield
 * ========================================================================== */

#define RES  (16)
#define SIZE (16.0f)

static void
test_terrain (void)
{
	g_autoptr(LrgTerrain)             terrain = lrg_terrain_new (RES, SIZE);
	g_autoptr(LrgDestructibleTerrain) d = NULL;
	LrgDestructionMaterial           *material = NULL;
	gfloat                            heights[(RES + 1) * (RES + 1)];
	guint                             mats[RES * RES];
	gdouble                           t;
	gint                              cx;
	gint                              cz;

	/* 2 x 2 chunks of 16 m, flat at height 0 */
	memset (heights, 0, sizeof (heights));
	memset (mats, 0, sizeof (mats));
	for (cz = 0; cz < 2; cz++)
		for (cx = 0; cx < 2; cx++)
			g_assert_true (lrg_terrain_set_chunk (terrain, cx, cz, heights, G_N_ELEMENTS (heights), mats, NULL, NULL));
	d = lrg_destructible_terrain_new ("ground", terrain, NULL);

	/* air above, ground below, half across the surface */
	g_assert_cmpfloat (ask (d, 15.0, 0.5, 15.0, 17.0, 1.5, 17.0, &material), ==, 0.0);
	g_assert_null (material);
	g_assert_cmpfloat (ask (d, 15.0, -1.0, 15.0, 17.0, -0.2, 17.0, &material), ==, 1.0);
	g_assert_true (material == lrg_destructible_get_material (LRG_DESTRUCTIBLE (d)));
	g_assert_cmpfloat_with_epsilon (ask (d, 15.0, -0.5, 15.0, 17.0, 0.5, 17.0, NULL), 0.5, EPS);
	g_assert_cmpfloat_with_epsilon (ask (d, 15.0, -0.25, 15.0, 17.0, 0.75, 17.0, NULL), 0.25, EPS);
	/* half over the edge of the loaded chunks: no ground out there */
	g_assert_cmpfloat_with_epsilon (ask (d, 31.0, -1.0, 15.0, 33.0, -0.2, 17.0, NULL), 0.5, EPS);

	/* a shot into the ground from above hits the surface half way */
	g_assert_true (shoot (d, 16.0, 1.0, 16.0, 16.0, -1.0, 16.0, 0.0, &t, NULL));
	g_assert_cmpfloat_with_epsilon (t, 0.5, 0.02);
	/* a line along the ground, a little above it, is clear */
	g_assert_false (shoot (d, 4.0, 0.3, 16.0, 28.0, 0.3, 16.0, 0.0, NULL, NULL));
	/* and a little under it is not */
	g_assert_true (shoot (d, 4.0, -0.3, 16.0, 28.0, -0.3, 16.0, 0.0, NULL, NULL));

	/* a crater 3 m wide and 2 m deep: its middle is air down to -2 */
	g_assert_cmpuint (lrg_destructible_terrain_crater (d, 16.0, 16.0, 3.0, 2.0), >, 0);
	g_assert_cmpfloat (ask (d, 15.9, -1.0, 15.9, 16.1, -0.2, 16.1, &material), ==, 0.0);
	g_assert_null (material);
	g_assert_cmpfloat (ask (d, 15.9, -3.0, 15.9, 16.1, -2.2, 16.1, NULL), ==, 1.0);
	/* away from it nothing changed */
	g_assert_cmpfloat (ask (d, 4.0, -1.0, 4.0, 6.0, -0.2, 6.0, NULL), ==, 1.0);
	/* the line under the old surface now crosses the crater's air: a
	 * short piece of it in the middle is clear */
	g_assert_false (shoot (d, 15.5, -0.3, 16.0, 16.5, -0.3, 16.0, 0.0, NULL, NULL));
	g_assert_true (shoot (d, 4.0, -0.3, 16.0, 28.0, -0.3, 16.0, 0.0, NULL, NULL));
}

static void
test_heightfield (void)
{
	g_autoptr(LrgTerrainAsset)            asset = lrg_terrain_asset_new (16, 16.0f, 2, 2);
	g_autoptr(LrgDestructibleHeightfield) hf = lrg_destructible_heightfield_new ("hf", asset, NULL);
	LrgDestructionMaterial               *material = NULL;
	gfloat                                m[16];
	gdouble                               t;

	/* the 32 x 32 m asset moved to x = 100 .. 132, y = 5 */
	lrg_math3d_identity (m);
	m[12] = 100.0f;
	m[13] = 5.0f;
	lrg_destructible_heightfield_set_transform (hf, m);

	g_assert_cmpfloat (ask (hf, 115.0, 5.5, 15.0, 117.0, 6.5, 17.0, &material), ==, 0.0);
	g_assert_null (material);
	g_assert_cmpfloat (ask (hf, 115.0, 4.0, 15.0, 117.0, 4.8, 17.0, &material), ==, 1.0);
	g_assert_true (material == lrg_destructible_get_material (LRG_DESTRUCTIBLE (hf)));
	g_assert_cmpfloat_with_epsilon (ask (hf, 115.0, 4.5, 15.0, 117.0, 5.5, 17.0, NULL), 0.5, EPS);
	/* where the asset is not (x < 100), nothing */
	g_assert_cmpfloat (ask (hf, 10.0, 4.0, 15.0, 12.0, 4.8, 17.0, NULL), ==, 0.0);
	/* half off its edge */
	g_assert_cmpfloat_with_epsilon (ask (hf, 99.0, 4.0, 15.0, 101.0, 4.8, 17.0, NULL), 0.5, EPS);

	g_assert_true (shoot (hf, 116.0, 6.0, 16.0, 116.0, 4.0, 16.0, 0.0, &t, NULL));
	g_assert_cmpfloat_with_epsilon (t, 0.5, 0.02);
	g_assert_false (shoot (hf, 104.0, 5.3, 16.0, 128.0, 5.3, 16.0, 0.0, NULL, NULL));

	/* a crater: air where ground was */
	g_assert_cmpuint (lrg_destructible_heightfield_crater (hf, 116.0, 16.0, 3.0, 2.0), >, 0);
	g_assert_cmpfloat (ask (hf, 115.9, 4.0, 15.9, 116.1, 4.8, 16.1, &material), ==, 0.0);
	g_assert_null (material);
	g_assert_cmpfloat (ask (hf, 115.9, 2.0, 15.9, 116.1, 2.8, 16.1, NULL), ==, 1.0);
	g_assert_cmpfloat (ask (hf, 104.0, 4.0, 4.0, 106.0, 4.8, 6.0, NULL), ==, 1.0);
	g_assert_false (shoot (hf, 115.5, 4.7, 16.0, 116.5, 4.7, 16.0, 0.0, NULL, NULL));
}

/* ==========================================================================
 * LrgVoxelDestructible
 * ========================================================================== */

static void
test_voxel (void)
{
	g_autoptr(LrgVoxelWorld)          world = lrg_voxel_world_new ();
	g_autoptr(LrgDestructionMaterial) wood = lrg_destruction_material_new_preset ("wood", NULL);
	g_autoptr(LrgVoxelDestructible)   vd = NULL;
	LrgVoxelBlockRegistry            *reg = lrg_voxel_world_get_registry (world);
	LrgDestructionMaterial           *material = NULL;
	guint16                           stone = lrg_voxel_block_registry_add (reg, "stone", NULL);
	guint16                           planks = lrg_voxel_block_registry_add (reg, "planks", NULL);
	gdouble                           lo[3];
	gdouble                           hi[3];
	gdouble                           t;
	gdouble                           thickness;
	gint                              x;
	gint                              y;
	gint                              z;

	/* a wall 8 wide, 4 high and 2 thick (x 0 .. 8, y 0 .. 4, z 0 .. 2),
	 * its top row of planks */
	for (x = 0; x < 8; x++)
		for (y = 0; y < 4; y++)
			for (z = 0; z < 2; z++)
				lrg_voxel_world_set_voxel (world, x, y, z, y == 3 ? planks : stone);
	vd = lrg_voxel_destructible_new ("voxels", world, NULL);
	lrg_voxel_destructible_set_block_material (vd, planks, wood);

	/* the bounds say "everywhere" ... */
	lrg_destructible_get_bounds (LRG_DESTRUCTIBLE (vd), lo, hi);
	g_assert_cmpfloat (lo[0], <, -1.0e6);
	g_assert_cmpfloat (hi[0], >, 1.0e6);
	/* ... the occupancy says where */
	g_assert_cmpfloat (ask (vd, 20.0, 0.0, 0.0, 21.0, 1.0, 1.0, &material), ==, 0.0);
	g_assert_null (material);
	g_assert_cmpfloat (ask (vd, 2.0, 1.0, 0.0, 4.0, 3.0, 2.0, &material), ==, 1.0);
	g_assert_true (material == lrg_destructible_get_material (LRG_DESTRUCTIBLE (vd)));
	g_assert_cmpfloat_with_epsilon (ask (vd, 2.0, 1.0, 1.0, 4.0, 3.0, 3.0, NULL), 0.5, EPS);
	/* a box that cuts voxels: the parts count */
	g_assert_cmpfloat_with_epsilon (ask (vd, 2.5, 1.5, 1.75, 3.5, 2.5, 2.25, NULL), 0.5, EPS);
	/* the plank row answers with its own material; a box that is mostly
	 * stone with the stone's */
	g_assert_cmpfloat (ask (vd, 2.0, 3.0, 0.0, 4.0, 4.0, 2.0, &material), ==, 1.0);
	g_assert_cmpstr (name_of (material), ==, "wood");
	g_assert_cmpfloat (ask (vd, 2.0, 0.0, 0.0, 4.0, 4.0, 2.0, &material), ==, 1.0);
	g_assert_true (material == lrg_destructible_get_material (LRG_DESTRUCTIBLE (vd)));
	/* a box far larger than 64 voxels a side is sampled: the wall is
	 * 64 of 200^3 voxels; the samples find some of it or none, never
	 * more than a sliver */
	g_assert_cmpfloat (ask (vd, -96.0, -98.0, -99.0, 104.0, 102.0, 101.0, NULL), <, 1.0e-3);

	/* a line through the wall: 2 units of it, entered at z = 0 */
	g_assert_true (shoot (vd, 4.5, 1.5, -4.0, 4.5, 1.5, 6.0, 0.0, &t, &thickness));
	g_assert_cmpfloat_with_epsilon (t, 0.4, 0.01);
	g_assert_cmpfloat_with_epsilon (thickness, 2.0, 1e-6);
	/* over the wall */
	g_assert_false (shoot (vd, 4.5, 5.5, -4.0, 4.5, 5.5, 6.0, 0.0, NULL, NULL));

	/* a hole 2 x 2 through it */
	for (x = 4; x < 6; x++)
		for (y = 1; y < 3; y++)
			for (z = 0; z < 2; z++)
				lrg_voxel_world_set_voxel (world, x, y, z, 0);
	g_assert_cmpfloat (ask (vd, 4.0, 1.0, 0.0, 6.0, 3.0, 2.0, &material), ==, 0.0);
	g_assert_null (material);
	g_assert_cmpfloat (ask (vd, 2.0, 1.0, 0.0, 4.0, 3.0, 2.0, NULL), ==, 1.0);
	g_assert_false (shoot (vd, 4.5, 1.5, -4.0, 4.5, 1.5, 6.0, 0.0, NULL, NULL));
	g_assert_true (shoot (vd, 2.5, 1.5, -4.0, 2.5, 1.5, 6.0, 0.0, NULL, NULL));
	/* a body of radius 0.8 fits through the middle of the 2 x 2 hole,
	 * one of radius 1.2 does not */
	g_assert_false (shoot (vd, 5.0, 2.0, -4.0, 5.0, 2.0, 6.0, 0.8, NULL, NULL));
	g_assert_true (shoot (vd, 5.0, 2.0, -4.0, 5.0, 2.0, 6.0, 1.2, NULL, NULL));
}

/* ==========================================================================
 * LrgSpriteShatter
 * ========================================================================== */

static void
test_sprite (void)
{
	g_autoptr(LrgSpriteShatter) pane = lrg_sprite_shatter_new ("pane", 4.0f, 2.0f, NULL);
	g_autoptr(LrgSpriteShatter) masked = lrg_sprite_shatter_new ("masked", 4.0f, 2.0f, NULL);
	LrgDestructionMaterial     *material = NULL;
	/* the left half of the mask is transparent */
	const guint8                alpha[8] = { 0, 0, 255, 255, 0, 0, 255, 255 };
	gdouble                     lo[3];
	gdouble                     hi[3];

	/* a 4 x 2 pane centred on (10, 5): x 8 .. 12, y 4 .. 6 */
	lrg_sprite_shatter_set_transform (pane, 10.0f, 5.0f, 0.0f);
	g_assert_cmpfloat (ask (pane, 20.0, 4.0, 0.0, 21.0, 5.0, 0.0, &material), ==, 0.0);
	g_assert_null (material);
	g_assert_cmpfloat (ask (pane, 9.0, 4.5, 0.0, 11.0, 5.5, 0.0, &material), ==, 1.0);
	g_assert_true (material == lrg_destructible_get_material (LRG_DESTRUCTIBLE (pane)));
	g_assert_cmpfloat_with_epsilon (ask (pane, 11.0, 4.5, 0.0, 13.0, 5.5, 0.0, NULL), 0.5, EPS);
	/* Z is ignored */
	g_assert_cmpfloat (ask (pane, 9.0, 4.5, 70.0, 11.0, 5.5, 80.0, NULL), ==, 1.0);
	/* the bounds are the circle round the pane: above it they are air */
	lrg_destructible_get_bounds (LRG_DESTRUCTIBLE (pane), lo, hi);
	g_assert_cmpfloat (hi[1], >, 7.0);
	g_assert_cmpfloat (ask (pane, 9.5, 6.5, 0.0, 10.5, 7.0, 0.0, NULL), ==, 0.0);
	g_assert_false (shoot (pane, 0.0, 6.8, 0.0, 20.0, 6.8, 0.0, 0.0, NULL, NULL));
	g_assert_true (shoot (pane, 0.0, 5.0, 0.0, 20.0, 5.0, 0.0, 0.0, NULL, NULL));

	/* turned a quarter: now x 9 .. 11, y 3 .. 7 */
	lrg_sprite_shatter_set_transform (pane, 10.0f, 5.0f, (gfloat) (G_PI / 2.0));
	g_assert_cmpfloat (ask (pane, 9.5, 6.2, 0.0, 10.5, 6.8, 0.0, NULL), ==, 1.0);
	g_assert_cmpfloat (ask (pane, 11.2, 4.5, 0.0, 11.8, 5.5, 0.0, NULL), ==, 0.0);

	/* an alpha mask: only the opaque half is matter */
	lrg_sprite_shatter_set_transform (masked, 10.0f, 5.0f, 0.0f);
	lrg_sprite_shatter_set_alpha_mask (masked, alpha, sizeof (alpha), 4, 2);
	g_assert_cmpfloat (ask (masked, 8.5, 4.5, 0.0, 9.5, 5.5, 0.0, NULL), ==, 0.0);
	g_assert_cmpfloat (ask (masked, 10.5, 4.5, 0.0, 11.5, 5.5, 0.0, NULL), ==, 1.0);
	g_assert_cmpfloat_with_epsilon (ask (masked, 9.0, 4.5, 0.0, 11.0, 5.5, 0.0, NULL), 0.5, EPS);

	/* shattered: the pieces are bodies, nothing of the sprite is left */
	lrg_sprite_shatter_set_transform (pane, 10.0f, 5.0f, 0.0f);
	g_assert_cmpfloat (ask (pane, 9.0, 4.5, 0.0, 11.0, 5.5, 0.0, NULL), ==, 1.0);
	g_assert_cmpuint (lrg_sprite_shatter_shatter (pane, 10.2f, 5.1f, 3.0f), >, 0);
	lrg_destructible_get_bounds (LRG_DESTRUCTIBLE (pane), lo, hi);
	g_assert_cmpfloat (lo[0], <, 9.0);
	g_assert_cmpfloat (hi[0], >, 11.0);
	g_assert_cmpfloat (ask (pane, 9.0, 4.5, 0.0, 11.0, 5.5, 0.0, &material), ==, 0.0);
	g_assert_null (material);
	g_assert_false (shoot (pane, 0.0, 5.0, 0.0, 20.0, 5.0, 0.0, 0.0, NULL, NULL));
}

/* ==========================================================================
 * LrgDeformableMesh and LrgVehicleDamage
 * ========================================================================== */

static void
test_deformable (void)
{
	g_autoptr(LrgDestructionMaterial) metal = lrg_destruction_material_new_preset ("metal", NULL);
	g_autoptr(LrgDeformableMesh)      box = lrg_deformable_mesh_new ("box", metal);
	LrgDestructionMaterial           *material = NULL;
	const gfloat                      half[3] = { 1.0f, 0.5f, 0.5f };
	const gdouble                     hit[3] = { 10.0, 0.5, 0.0 };
	const gdouble                     down[3] = { 0.0, -1.0, 0.0 };
	gfloat                            m[16];
	gdouble                           t;
	gdouble                           thickness;
	gdouble                           before;
	gdouble                           after;

	/* without a mesh there is nothing */
	g_assert_cmpfloat (ask (box, -1.0, -1.0, -1.0, 1.0, 1.0, 1.0, NULL), ==, 0.0);

	/* a 2 x 1 x 1 box at x = 10 */
	g_assert_true (lrg_deformable_mesh_set_box (box, half, 4, NULL));
	lrg_math3d_identity (m);
	m[12] = 10.0f;
	lrg_deformable_mesh_set_transform (box, m);

	g_assert_cmpfloat (ask (box, 0.0, -0.5, -0.5, 1.0, 0.5, 0.5, &material), ==, 0.0);
	g_assert_null (material);
	g_assert_cmpfloat (ask (box, 9.5, -0.25, -0.25, 10.5, 0.25, 0.25, &material), ==, 1.0);
	g_assert_cmpstr (name_of (material), ==, "metal");
	g_assert_cmpfloat_with_epsilon (ask (box, 10.5, -0.25, -0.25, 11.5, 0.25, 0.25, NULL), 0.5, EPS);
	/* a big box round it: the mesh's 2 m^3 of 64 */
	g_assert_cmpfloat_with_epsilon (ask (box, 8.0, -2.0, -2.0, 12.0, 2.0, 2.0, NULL), 2.0 / 64.0, 1e-6);

	g_assert_true (shoot (box, 5.0, 0.0, 0.0, 15.0, 0.0, 0.0, 0.0, &t, &thickness));
	g_assert_cmpfloat_with_epsilon (t, 0.4, 0.01);
	g_assert_cmpfloat_with_epsilon (thickness, 2.0, 0.05);
	g_assert_false (shoot (box, 5.0, 0.8, 0.0, 15.0, 0.8, 0.0, 0.0, NULL, NULL));

	/* a dent in its top takes matter away under the dent: the bounds
	 * keep the box's corners, the place just under the old top is air */
	before = ask (box, 9.9, 0.3, -0.1, 10.1, 0.5, 0.1, NULL);
	g_assert_cmpfloat (before, ==, 1.0);
	g_assert_cmpuint (lrg_deformable_mesh_dent (box, hit, down, 0.6, 0.4), >, 0);
	after = ask (box, 9.9, 0.3, -0.1, 10.1, 0.5, 0.1, NULL);
	g_assert_cmpfloat (after, <, 0.5);
	/* deep inside it is still solid */
	g_assert_cmpfloat (ask (box, 9.9, -0.4, -0.1, 10.1, -0.2, 0.1, NULL), ==, 1.0);
}

static void
test_vehicle (void)
{
	g_autoptr(LrgVehicle)        vehicle = lrg_vehicle_new ();
	g_autoptr(LrgVehicleDamage)  bare = lrg_vehicle_damage_new ("bare", vehicle, NULL, NULL);
	g_autoptr(LrgVehicle)        car = lrg_vehicle_new ();
	g_autoptr(LrgVehicleDamage)  shell = NULL;
	LrgDestructionMaterial      *material = NULL;
	const gdouble                cab_lo[3] = { -0.5, 0.0, -0.5 };
	const gdouble                cab_hi[3] = { 0.5, 1.0, 0.5 };
	const gdouble                door_lo[3] = { 0.5, 0.0, -0.5 };
	const gdouble                door_hi[3] = { 0.7, 1.0, 0.5 };
	const gfloat                 half[3] = { 1.0f, 0.5f, 2.0f };
	gdouble                      lo[3];
	gdouble                      hi[3];

	/* parts only, at (3, 1, -2): a cab and a door on its +X side */
	lrg_vehicle_set_position (vehicle, 3.0f, 1.0f, -2.0f);
	g_assert_cmpint (lrg_vehicle_damage_add_part (bare, "cab", cab_lo, cab_hi, 1000.0, LRG_VEHICLE_PART_NONE, 0, NULL),
	                 ==, 0);
	g_assert_cmpint (lrg_vehicle_damage_add_part (bare, "door", door_lo, door_hi, 10.0, LRG_VEHICLE_PART_DETACHABLE, 0,
	                                               NULL), ==, 1);

	g_assert_cmpfloat (ask (bare, 10.0, 1.0, -2.5, 11.0, 2.0, -1.5, &material), ==, 0.0);
	g_assert_null (material);
	g_assert_cmpfloat (ask (bare, 2.5, 1.0, -2.5, 3.5, 2.0, -1.5, &material), ==, 1.0);
	g_assert_true (material == lrg_destructible_get_material (LRG_DESTRUCTIBLE (bare)));
	g_assert_cmpfloat_with_epsilon (ask (bare, 2.0, 1.0, -2.5, 3.0, 2.0, -1.5, NULL), 0.5, EPS);
	/* the door */
	g_assert_cmpfloat (ask (bare, 3.52, 1.2, -2.3, 3.68, 1.8, -1.7, NULL), ==, 1.0);
	g_assert_true (shoot (bare, 3.6, 1.5, -6.0, 3.6, 1.5, 2.0, 0.0, NULL, NULL));

	/* the door comes off: its place is air, the bounds shrink to the cab,
	 * the cab is untouched */
	g_assert_true (lrg_vehicle_damage_damage_part (bare, "door", 1.0e6));
	g_assert_true (lrg_vehicle_damage_is_part_detached (bare, 1));
	g_assert_cmpfloat (ask (bare, 3.52, 1.2, -2.3, 3.68, 1.8, -1.7, &material), ==, 0.0);
	g_assert_null (material);
	g_assert_cmpfloat (ask (bare, 2.5, 1.0, -2.5, 3.5, 2.0, -1.5, NULL), ==, 1.0);
	g_assert_false (shoot (bare, 3.6, 1.5, -6.0, 3.6, 1.5, 2.0, 0.0, NULL, NULL));
	g_assert_true (shoot (bare, 3.0, 1.5, -6.0, 3.0, 1.5, 2.0, 0.0, NULL, NULL));

	/* a box shell (2 x 1 x 4 m) with a rack box on top of it that comes
	 * off. Where the shell sits on the vehicle is the model's business:
	 * its bounds say */
	shell = lrg_vehicle_damage_new_box_body ("car", car, NULL, half, 4, NULL);
	g_assert_nonnull (shell);
	lrg_vehicle_set_position (car, 0.0f, 0.5f, 0.0f);
	lrg_destructible_get_bounds (LRG_DESTRUCTIBLE (shell), lo, hi);
	g_assert_cmpfloat_with_epsilon (hi[0] - lo[0], 2.0, 1e-4);
	g_assert_cmpfloat_with_epsilon (hi[1] - lo[1], 1.0, 1e-4);
	{
		/* the rack: 1 x 0.5 x 1 m on the shell's roof, in the body frame,
		 * whose origin is the shell's middle (the roof is at +0.5) */
		const gdouble rack_lo[3] = { -0.5, 0.5, -0.5 };
		const gdouble rack_hi[3] = { 0.5, 1.0, 0.5 };

		g_assert_cmpint (lrg_vehicle_damage_add_part (shell, "rack", rack_lo, rack_hi, 10.0,
		                                               LRG_VEHICLE_PART_DETACHABLE, 0, NULL), >=, 0);
	}
	/* inside the shell, and half out of its side */
	g_assert_cmpfloat (ask (shell, -0.5, lo[1] + 0.25, -1.0, 0.5, lo[1] + 0.75, 1.0, &material), ==, 1.0);
	g_assert_nonnull (material);
	g_assert_cmpfloat_with_epsilon (ask (shell, 0.5, lo[1] + 0.25, -1.0, 1.5, lo[1] + 0.75, 1.0, NULL), 0.5, 1e-4);
	/* the rack above the shell's roof */
	g_assert_cmpfloat (ask (shell, -0.4, hi[1] + 0.1, -0.4, 0.4, hi[1] + 0.4, 0.4, NULL), ==, 1.0);
	g_assert_true (shoot (shell, -5.0, hi[1] + 0.25, 0.0, 5.0, hi[1] + 0.25, 0.0, 0.0, NULL, NULL));
	g_assert_true (lrg_vehicle_damage_damage_part (shell, "rack", 1.0e6));
	g_assert_cmpfloat (ask (shell, -0.4, hi[1] + 0.1, -0.4, 0.4, hi[1] + 0.4, 0.4, NULL), ==, 0.0);
	g_assert_false (shoot (shell, -5.0, hi[1] + 0.25, 0.0, 5.0, hi[1] + 0.25, 0.0, 0.0, NULL, NULL));
	/* the shell still stands */
	g_assert_cmpfloat (ask (shell, -0.5, lo[1] + 0.25, -1.0, 0.5, lo[1] + 0.75, 1.0, NULL), ==, 1.0);
	g_assert_true (shoot (shell, -5.0, lo[1] + 0.5, 0.0, 5.0, lo[1] + 0.5, 0.0, 0.0, NULL, NULL));
}

/* ==========================================================================
 * The step rule
 * ========================================================================== */

/* The march in numbers, on a voxel wall (exact occupancy, unbounded
 * bounds: the whole segment is marched). */
static void
test_step_rule (void)
{
	g_autoptr(LrgVoxelWorld)        world = lrg_voxel_world_new ();
	g_autoptr(LrgVoxelDestructible) vd = NULL;
	LrgVoxelBlockRegistry          *reg = lrg_voxel_world_get_registry (world);
	guint16                         stone = lrg_voxel_block_registry_add (reg, "stone", NULL);
	gdouble                         t;
	gdouble                         thickness;
	gint                            x;
	gint                            y;

	/* a slab one voxel thick at z = 0 .. 1 */
	for (x = -8; x < 8; x++)
		for (y = -8; y < 8; y++)
			lrg_voxel_world_set_voxel (world, x, y, 0, stone);
	vd = lrg_voxel_destructible_new ("voxels", world, NULL);

	/* a line of sight of length 12.8: 128 probes of 0.1. The slab is met
	 * by the probe that starts at z = 0, i.e. t = 6.4 / 12.8 */
	g_assert_true (shoot (vd, 0.5, 0.5, -6.4, 0.5, 0.5, 6.4, 0.0, &t, &thickness));
	g_assert_cmpfloat_with_epsilon (t, 0.5, 1e-9);
	g_assert_cmpfloat_with_epsilon (thickness, 1.0, 1e-9);
	/* the slab not aligned with the probes: the thickness still adds up,
	 * because partly filled probes count by their share */
	g_assert_true (shoot (vd, 0.5, 0.5, -6.43, 0.5, 0.5, 6.37, 0.0, &t, &thickness));
	g_assert_cmpfloat_with_epsilon (thickness, 1.0, 1e-9);
	g_assert_cmpfloat_with_epsilon (t, 6.4 / 12.8, 1e-9);
	/* backwards: the same matter, met from the other side */
	g_assert_true (shoot (vd, 0.5, 0.5, 6.4, 0.5, 0.5, -6.4, 0.0, &t, &thickness));
	g_assert_cmpfloat_with_epsilon (t, 5.4 / 12.8, 1e-9);
	g_assert_cmpfloat_with_epsilon (thickness, 1.0, 1e-9);
	/* oblique through the slab: longer inside it by the slope */
	g_assert_true (shoot (vd, -3.0, 0.5, -4.0, 3.0, 0.5, 4.0, 0.0, NULL, &thickness));
	g_assert_cmpfloat_with_epsilon (thickness, 10.0 / 8.0, 0.05);

	/* a corridor of radius 0.5 along the slab's face, 0.6 in front of
	 * it, is clear; 0.4 in front of it, it scrapes the slab */
	g_assert_false (shoot (vd, -4.0, 0.5, -0.6, 4.0, 0.5, -0.6, 0.5, NULL, NULL));
	g_assert_true (shoot (vd, -4.0, 0.5, -0.4, 4.0, 0.5, -0.4, 0.5, &t, NULL));
	g_assert_cmpfloat (t, ==, 0.0);
	/* a segment of no length is one probe at its point */
	g_assert_true (shoot (vd, 0.5, 0.5, 0.5, 0.5, 0.5, 0.5, 0.0, &t, &thickness));
	g_assert_cmpfloat (thickness, ==, 0.0);
	g_assert_false (shoot (vd, 0.5, 0.5, 2.5, 0.5, 0.5, 2.5, 0.0, NULL, NULL));

	/* the limits the documentation names */
	g_assert_cmpuint (LRG_DESTRUCTIBLE_SEGMENT_STEPS, ==, 128);
	g_assert_cmpfloat (LRG_DESTRUCTIBLE_BLOCKING_FRACTION, ==, 1.0e-3);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);

	g_test_add_func ("/destructible/occupancy/default", test_default);
	g_test_add_func ("/destructible/occupancy/mesh", test_mesh);
	g_test_add_func ("/destructible/occupancy/tilemap", test_tilemap);
	g_test_add_func ("/destructible/occupancy/terrain2d", test_terrain2d);
	g_test_add_func ("/destructible/occupancy/terrain", test_terrain);
	g_test_add_func ("/destructible/occupancy/heightfield", test_heightfield);
	g_test_add_func ("/destructible/occupancy/voxel", test_voxel);
	g_test_add_func ("/destructible/occupancy/sprite", test_sprite);
	g_test_add_func ("/destructible/occupancy/deformable", test_deformable);
	g_test_add_func ("/destructible/occupancy/vehicle", test_vehicle);
	g_test_add_func ("/destructible/occupancy/step-rule", test_step_rule);

	return g_test_run ();
}
