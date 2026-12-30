/* test-ground-render.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgGroundRenderer and LrgGroundSpray: what is worked out needs no window; what is seen is
 * looked for in the pixels of a picture.
 */

#include <libregnum.h>
#include <raylib.h>
#include <rlgl.h>
#include <math.h>
#include <string.h>
#include <time.h>

#define CELL (0.05)
#define SIDE (CELL * LRG_GROUND_TILE)
#define WIDE (320)
#define HIGH (180)

/* ==== a ground ==== */

static void
cover (gdouble         x,
       gdouble         z,
       LrgGroundCover *out,
       gpointer        user_data)
{
	const guint *soil = user_data;

	out->surface = 0.02 * sin (x * 1.3) + 0.03 * x;
	out->n_layers = 1;
	out->soils[0] = soil != NULL ? *soil : LRG_GROUND_SOIL_LOAM;
	out->thickness[0] = 0.6;
}

static LrgGround *
make_ground (guint *soil)
{
	LrgGround *ground = lrg_ground_new (CELL);
	guint      i;

	for (i = LRG_GROUND_SOIL_SAND; i <= LRG_GROUND_SOIL_SNOW; i++)
	{
		LrgGroundSoil is;

		lrg_ground_soil_init (&is, (LrgGroundSoilKind) i);
		g_assert_true (lrg_ground_add_soil (ground, &is, NULL, NULL));
	}
	lrg_ground_set_cover_func (ground, cover, soil, NULL);
	return ground;
}

static void
dig (LrgGround *ground,
     gdouble    x,
     gdouble    z,
     gdouble    radius,
     gdouble    deep)
{
	g_assert_cmpfloat (lrg_ground_dig (ground, x, z, radius, lrg_ground_get_height (ground, x, z) - deep, NULL), >, 0.0);
}

/* A trench that goes over tiles at an angle. */
static void
trench (LrgGround *ground)
{
	gint i;

	for (i = -60; i <= 60; i++)
		dig (ground, i * 0.05, i * 0.021, 0.12, 0.10 - 0.0008 * abs (i));
}

static GBytes *
state_of (LrgGround *ground)
{
	g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new ();

	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (ground), buffer);
	return lrg_state_buffer_to_bytes (buffer);
}

static const gdouble middle[3] = { 0.0, 2.0, 0.0 };

static guint
update (LrgGroundRenderer *renderer)
{
	return lrg_ground_renderer_update (renderer, NULL, middle);
}

static gint
find (LrgGroundRenderer *renderer,
      gint               column,
      gint               row)
{
	guint i;

	for (i = 0; i < lrg_ground_renderer_get_n_tiles (renderer); i++)
	{
		gint c;
		gint r;

		g_assert_true (lrg_ground_renderer_get_tile (renderer, i, &c, &r, NULL));
		if (c == column && r == row)
			return (gint) i;
	}
	return -1;
}

/* All tiles beside each other have the same vertices where they meet, to the last bit. */
static guint
check_edges (LrgGroundRenderer *renderer)
{
	const guint n = lrg_ground_renderer_get_n_tiles (renderer);
	guint       met = 0;
	guint       i;

	for (i = 0; i < n; i++)
	{
		guint way;
		gint  column;
		gint  row;

		g_assert_true (lrg_ground_renderer_get_tile (renderer, i, &column, &row, NULL));
		for (way = 0; way < 2; way++)
		{
			const gint other = find (renderer, column + (way == 0 ? 32 : 0), row + (way == 0 ? 0 : 32));
			guint      k;

			if (other < 0)
				continue;
			for (k = 0; k <= LRG_GROUND_TILE; k++)
			{
				gdouble a[3];
				gdouble b[3];
				gfloat  na[3];
				gfloat  nb[3];
				gfloat  da;
				gfloat  db;

				g_assert_true (lrg_ground_renderer_get_vertex (renderer, i, way == 0 ? 32 : k, way == 0 ? k : 32, a, na, &da));
				g_assert_true (lrg_ground_renderer_get_vertex (renderer, (guint) other, way == 0 ? 0 : k, way == 0 ? k : 0, b, nb, &db));
				g_assert_cmpmem (a, sizeof a, b, sizeof b);
				g_assert_cmpmem (na, sizeof na, nb, sizeof nb);
				g_assert_cmpmem (&da, sizeof da, &db, sizeof db);
			}
			met++;
		}
	}
	return met;
}

/* ==== without a window ==== */

static void
test_nothing (void)
{
	g_autoptr(LrgGround)         ground = make_ground (NULL);
	g_autoptr(LrgGroundRenderer) renderer = lrg_ground_renderer_new (ground);
	guint64                      tiles;
	guint64                      columns;
	gdouble                      place[3];

	g_assert_true (lrg_ground_renderer_get_ground (renderer) == ground);
	g_assert_cmpuint (update (renderer), ==, 0);
	g_assert_cmpuint (lrg_ground_renderer_get_n_tiles (renderer), ==, 0);
	g_assert_false (lrg_ground_renderer_get_tile (renderer, 0, NULL, NULL, NULL));
	g_assert_false (lrg_ground_renderer_get_vertex (renderer, 0, 0, 0, place, NULL, NULL));
	lrg_ground_renderer_get_work (renderer, &tiles, &columns);
	g_assert_cmpuint (tiles, ==, 0);
	g_assert_cmpuint (columns, ==, 0);
	/* looking at it makes no tile */
	g_assert_cmpuint (lrg_ground_get_n_tiles (ground), ==, 0);
}

static void
test_edges (void)
{
	g_autoptr(LrgGround)         ground = make_ground (NULL);
	g_autoptr(LrgGroundRenderer) renderer = lrg_ground_renderer_new (ground);
	guint                        step;

	trench (ground);
	g_assert_cmpuint (update (renderer), >, 4);
	g_assert_cmpuint (check_edges (renderer), >, 4);
	/* and still when it changes bit by bit */
	for (step = 0; step < 30; step++)
	{
		dig (ground, 1.55 + 0.01 * step, 0.02 * step, 0.1, 0.02);
		(void) lrg_ground_step (ground, 1.0 / 60.0);
		(void) update (renderer);
		(void) check_edges (renderer);
	}
}

/* Where the ground ends and the terrain goes on it is as high as by nature. */
static void
test_border (void)
{
	g_autoptr(LrgGround)         ground = make_ground (NULL);
	g_autoptr(LrgGroundRenderer) renderer = lrg_ground_renderer_new (ground);
	guint                        between = 0;
	guint                        n;
	guint                        t;
	guint                        i;
	guint                        k;

	trench (ground);
	/* right at an edge of tiles: the next one has to be drawn too */
	dig (ground, SIDE * 2.0 - 0.13, SIDE * 2.5, 0.1, 0.1);
	(void) update (renderer);
	g_assert_cmpint (find (renderer, 64, 64), >=, 0);
	n = lrg_ground_renderer_get_n_tiles (renderer);
	for (t = 0; t < n; t++)
		for (k = 0; k <= LRG_GROUND_TILE; k++)
			for (i = 0; i <= LRG_GROUND_TILE; i++)
			{
				gdouble        place[3];
				gfloat         done;
				LrgGroundCover out;

				g_assert_true (lrg_ground_renderer_get_vertex (renderer, t, i, k, place, NULL, &done));
				if (done > 0.75f)
					continue;
				cover (place[0], place[2], &out, NULL);
				g_assert_cmpfloat (fabs (place[1] - out.surface), <, 0.0016);
				between += done > 0.0f;
				/* on the rim of all that is drawn the terrain is there: it is cut from 0.17 on */
				if ((i == 0 && find (renderer, (gint) lrint (place[0] / CELL) - 32, (gint) lrint (place[2] / CELL) - (gint) k) < 0) ||
				    (i == 32 && find (renderer, (gint) lrint (place[0] / CELL), (gint) lrint (place[2] / CELL) - (gint) k) < 0))
					g_assert_cmpfloat (done, <, 0.17);
			}
	g_assert_cmpuint (between, >, 100);
}

static void
test_revisions (void)
{
	g_autoptr(LrgGround)         ground = make_ground (NULL);
	g_autoptr(LrgGroundRenderer) renderer = lrg_ground_renderer_new (ground);
	guint64                      before[2];
	guint64                      after[2];
	guint                        n;

	trench (ground);
	g_assert_cmpuint (update (renderer), ==, lrg_ground_renderer_get_n_tiles (renderer));
	n = lrg_ground_renderer_get_n_tiles (renderer);
	g_assert_cmpuint (n, >, 4);
	g_assert_cmpuint (update (renderer), ==, 0);
	/* in the middle of a tile: that one, and not all of it */
	lrg_ground_renderer_get_work (renderer, &before[0], &before[1]);
	dig (ground, 0.8, 0.6, 0.08, 0.03);
	g_assert_cmpuint (update (renderer), ==, 1);
	lrg_ground_renderer_get_work (renderer, &after[0], &after[1]);
	g_assert_cmpuint (after[0] - before[0], ==, 1);
	g_assert_cmpuint (after[1] - before[1], <, 500);
	g_assert_cmpuint (update (renderer), ==, 0);
}

static void
test_budget (void)
{
	g_autoptr(LrgGround)         ground = make_ground (NULL);
	g_autoptr(LrgGroundRenderer) renderer = lrg_ground_renderer_new (ground);
	guint                        n;
	guint                        all = 0;

	trench (ground);
	lrg_ground_renderer_set_budget (renderer, 3);
	while ((n = update (renderer)) > 0)
	{
		g_assert_cmpuint (n, <=, 3);
		all += n;
	}
	g_assert_cmpuint (all, ==, lrg_ground_renderer_get_n_tiles (renderer));
}

static void
test_reset (void)
{
	g_autoptr(LrgGround)         ground = make_ground (NULL);
	g_autoptr(LrgGroundRenderer) renderer = lrg_ground_renderer_new (ground);
	g_autoptr(GBytes)            state = NULL;
	g_autoptr(LrgStateBuffer)    buffer = NULL;
	guint                        n;

	trench (ground);
	(void) update (renderer);
	n = lrg_ground_renderer_get_n_tiles (renderer);
	state = state_of (ground);
	lrg_ground_clear (ground);
	(void) update (renderer);
	g_assert_cmpuint (lrg_ground_renderer_get_n_tiles (renderer), ==, 0);
	/* and back again */
	buffer = lrg_state_buffer_new_from_bytes (state);
	g_assert_true (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (ground), buffer, NULL));
	(void) update (renderer);
	g_assert_cmpuint (lrg_ground_renderer_get_n_tiles (renderer), ==, n);
	(void) check_edges (renderer);
	lrg_ground_reset (ground, 2.0, 0.8, 1.6, 1.6);
	(void) update (renderer);
	g_assert_cmpuint (lrg_ground_renderer_get_n_tiles (renderer), <, n);
	(void) check_edges (renderer);
}

static void
test_field (void)
{
	g_autoptr(LrgGround)         ground = make_ground (NULL);
	g_autoptr(LrgGroundRenderer) renderer = lrg_ground_renderer_new (ground);
	gdouble                      place[3];
	gfloat                       normal[3];
	gfloat                       done;
	gboolean                     whole;
	guint                        i;

	lrg_ground_renderer_set_field (renderer, 0.0, 0.0, 2.0 * SIDE, SIDE);
	(void) update (renderer);
	g_assert_cmpuint (lrg_ground_renderer_get_n_tiles (renderer), ==, 8);
	for (i = 0; i < 8; i++)
	{
		g_assert_true (lrg_ground_renderer_get_tile (renderer, i, NULL, NULL, &whole));
		g_assert_true (whole);
	}
	g_assert_cmpuint (check_edges (renderer), ==, 10);
	g_assert_true (lrg_ground_renderer_get_vertex (renderer, 5, 7, 9, place, normal, &done));
	g_assert_cmpfloat (done, >=, 1.0f);
	/* the slope of the cover, by its own formula */
	{
		const gdouble slope = 0.026 * cos (place[0] * 1.3) + 0.03;

		g_assert_cmpfloat (fabs (normal[0] + slope / sqrt (1.0 + slope * slope)), <, 0.001);
		g_assert_cmpfloat (fabsf (normal[2]), <, 0.001f);
	}
	/* a tile that was touched outside, then no field any more */
	dig (ground, 20.0, 20.0, 0.1, 0.1);
	(void) update (renderer);
	g_assert_cmpuint (lrg_ground_renderer_get_n_tiles (renderer), >, 8);
	lrg_ground_renderer_set_field (renderer, 0.0, 0.0, 0.0, 0.0);
	(void) update (renderer);
	g_assert_cmpuint (lrg_ground_renderer_get_n_tiles (renderer), <, 5);
	/* one too large is cut off */
	lrg_ground_renderer_set_budget (renderer, 1);
	lrg_ground_renderer_set_field (renderer, 0.0, 0.0, 9000.0, SIDE);
	(void) update (renderer);
	g_assert_cmpuint (lrg_ground_renderer_get_n_tiles (renderer), <=, 4100);
}

/* a field that ends in the middle of tiles is drawn up to there and no farther */
static void
test_field_edge (void)
{
	g_autoptr(LrgGround)         ground = make_ground (NULL);
	g_autoptr(LrgGroundRenderer) renderer = lrg_ground_renderer_new (ground);
	guint                        n, i, k, in = 0, out = 0;
	gint                         column, row;
	gboolean                     whole;

	lrg_ground_renderer_set_field (renderer, 0.0, 0.0, 5.0, 4.0);
	(void) update (renderer);
	g_assert_cmpuint (lrg_ground_renderer_get_n_tiles (renderer), ==, 48);
	for (n = 0; n < 48; n++)
	{
		g_assert_true (lrg_ground_renderer_get_tile (renderer, n, &column, &row, &whole));
		g_assert_true (whole == (column >= -96 && column < 96 && row >= -64 && row < 64));
		for (k = 0; k <= LRG_GROUND_TILE; k++)
			for (i = 0; i <= LRG_GROUND_TILE; i++)
			{
				const gint a = ABS (column + (gint) i), b = ABS (row + (gint) k);
				gdouble    place[3];
				gfloat     done;

				g_assert_true (lrg_ground_renderer_get_vertex (renderer, n, i, k, place, NULL, &done));
				g_assert_cmpfloat (done, ==, a <= 100 && b <= 80 ? 1.0f : 0.0f);
				if (done > 0.0f)
					in++;
				else
					out++;
			}
	}
	g_assert_cmpuint (in, >, 201u * 161u);
	g_assert_cmpuint (out, >, 0);
	/* what is done beside it is seen all the same */
	dig (ground, 5.6, 0.4, 0.2, 0.05);
	(void) update (renderer);
	for (n = 0, whole = FALSE; n < lrg_ground_renderer_get_n_tiles (renderer); n++)
	{
		gdouble place[3];
		gfloat  done;

		g_assert_true (lrg_ground_renderer_get_tile (renderer, n, &column, &row, NULL));
		if (column != 96 || row != 0)
			continue;
		g_assert_true (lrg_ground_renderer_get_vertex (renderer, n, 16, 8, place, NULL, &done));
		g_assert_cmpfloat (done, ==, 1.0f);
		whole = TRUE;
	}
	g_assert_true (whole);
}

static void
test_prints (void)
{
	g_autoptr(LrgGround)         ground = make_ground (NULL);
	g_autoptr(LrgGroundRenderer) renderer = lrg_ground_renderer_new (ground);
	const gdouble                from[2] = { 0.2, 0.8 };
	const gdouble                to[2] = { 1.2, 0.8 };
	const gdouble                ahead[2] = { 1.0, 0.0 };
	const gdouble                aside[2] = { 0.0, 1.0 };
	gfloat                       along;
	gfloat                       across;
	LrgGroundTread               tread;

	/* no ground there that was touched: nothing to print on */
	lrg_ground_renderer_add_print (renderer, from, to, ahead, 0.2, 0.2, 5.0, LRG_GROUND_TREAD_LUGS, 0.01);
	g_assert_cmpfloat (lrg_ground_renderer_get_print (renderer, 0.7, 0.8, NULL, NULL, NULL), <=, 0.0f);
	dig (ground, 0.7, 0.8, 0.2, 0.03);
	lrg_ground_renderer_add_print (renderer, from, to, ahead, 0.2, 0.2, 5.0, LRG_GROUND_TREAD_LUGS, 0.01);
	(void) update (renderer);
	g_assert_cmpfloat (fabsf (lrg_ground_renderer_get_print (renderer, 0.7, 0.85, &along, &across, &tread) - 0.01f), <, 0.0002f);
	g_assert_cmpint (tread, ==, LRG_GROUND_TREAD_LUGS);
	g_assert_cmpfloat (fabsf (across - 0.05f), <, 1e-5f);
	/* 0.5 m before the end of 5 m, and each 1.2 m it is the same */
	g_assert_cmpfloat (fabsf (along - (4.5f - 3.6f)), <, 1e-4f);
	/* beside it and before it there is none */
	g_assert_cmpfloat (lrg_ground_renderer_get_print (renderer, 0.7, 1.0, NULL, NULL, NULL), <=, 0.0f);
	g_assert_cmpfloat (lrg_ground_renderer_get_print (renderer, 1.45, 0.8, NULL, NULL, NULL), <=, 0.0f);
	/* one that slides aside, one that jumps, and nonsense: none of them prints */
	lrg_ground_renderer_clear_prints (renderer);
	lrg_ground_renderer_add_print (renderer, from, to, aside, 0.2, 0.2, 5.0, LRG_GROUND_TREAD_ROAD, 0.01);
	lrg_ground_renderer_add_print (renderer, from, to, ahead, 0.2, 0.2, 5.0, LRG_GROUND_TREAD_ROAD, -1.0);
	lrg_ground_renderer_add_print (renderer, from, to, ahead, NAN, 0.2, 5.0, LRG_GROUND_TREAD_ROAD, 0.01);
	g_assert_cmpfloat (lrg_ground_renderer_get_print (renderer, 0.7, 0.8, NULL, NULL, NULL), <=, 0.0f);
	/* what falls on a print hides it */
	dig (ground, 0.3, 0.8, 0.15, 0.03);
	lrg_ground_renderer_add_print (renderer, from, to, ahead, 0.2, 0.2, 5.0, LRG_GROUND_TREAD_ROAD, 0.01);
	(void) update (renderer);
	g_assert_cmpfloat (lrg_ground_renderer_get_print (renderer, 0.7, 0.8, NULL, NULL, NULL), >, 0.0f);
	(void) lrg_ground_pour (ground, 0.7, 0.8, 0.1, LRG_GROUND_SOIL_SAND, 5.0);
	(void) update (renderer);
	g_assert_cmpfloat (lrg_ground_renderer_get_print (renderer, 0.7, 0.8, NULL, NULL, NULL), <=, 0.0f);
	g_assert_cmpfloat (lrg_ground_renderer_get_print (renderer, 0.3, 0.8, NULL, NULL, NULL), >, 0.0f);
	/* ground that is as by nature again has none either: a part of it, and all */
	lrg_ground_renderer_set_field (renderer, 0.0, 0.0, 6.4, 6.4);
	dig (ground, 0.7, 0.8, 0.6, 0.03);
	dig (ground, 2.0, 2.0, 0.3, 0.03);
	lrg_ground_renderer_add_print (renderer, from, to, ahead, 0.2, 0.2, 5.0, LRG_GROUND_TREAD_ROAD, 0.01);
	(void) update (renderer);
	g_assert_cmpfloat (lrg_ground_renderer_get_print (renderer, 0.7, 0.8, NULL, NULL, NULL), >, 0.0f);
	lrg_ground_reset (ground, 0.7, 0.8, 0.8, 0.8);
	(void) update (renderer);
	g_assert_cmpfloat (lrg_ground_renderer_get_print (renderer, 0.7, 0.8, NULL, NULL, NULL), <=, 0.0f);
	dig (ground, 0.7, 0.8, 0.2, 0.03);
	lrg_ground_renderer_add_print (renderer, from, to, ahead, 0.2, 0.2, 5.0, LRG_GROUND_TREAD_ROAD, 0.01);
	(void) update (renderer);
	g_assert_cmpfloat (lrg_ground_renderer_get_print (renderer, 0.7, 0.8, NULL, NULL, NULL), >, 0.0f);
	lrg_ground_clear (ground);
	(void) update (renderer);
	g_assert_cmpfloat (lrg_ground_renderer_get_print (renderer, 0.7, 0.8, NULL, NULL, NULL), <=, 0.0f);
	/* made and forgotten with no picture between the two */
	dig (ground, 0.7, 0.8, 0.2, 0.03);
	lrg_ground_renderer_add_print (renderer, from, to, ahead, 0.2, 0.2, 5.0, LRG_GROUND_TREAD_ROAD, 0.01);
	lrg_ground_clear (ground);
	(void) update (renderer);
	g_assert_cmpfloat (lrg_ground_renderer_get_print (renderer, 0.7, 0.8, NULL, NULL, NULL), <=, 0.0f);
	/* and touched again beside it */
	dig (ground, 0.7, 0.8, 0.2, 0.03);
	lrg_ground_renderer_add_print (renderer, from, to, ahead, 0.2, 0.2, 5.0, LRG_GROUND_TREAD_ROAD, 0.01);
	lrg_ground_clear (ground);
	dig (ground, 2.0, 2.0, 0.2, 0.03);
	(void) update (renderer);
	g_assert_cmpfloat (lrg_ground_renderer_get_print (renderer, 0.7, 0.8, NULL, NULL, NULL), <=, 0.0f);
}

static void
test_looks (void)
{
	g_autoptr(LrgGround)         ground = make_ground (NULL);
	g_autoptr(LrgGroundRenderer) renderer = lrg_ground_renderer_new (ground);
	LrgGroundLook                look;
	LrgGroundSoil                soil;
	guint                        i;

	/* each soil is taken for what it is */
	for (i = LRG_GROUND_SOIL_SAND; i <= LRG_GROUND_SOIL_SNOW; i++)
	{
		LrgGroundLook known;

		lrg_ground_look_init (&known, (LrgGroundSoilKind) i);
		g_assert_true (lrg_ground_renderer_get_look (renderer, i, &look));
		g_assert_cmpint (look.grain, ==, i);
		g_assert_cmpfloat (fabsf (look.color[0] - known.color[0]), <, 1e-6f);
	}
	g_assert_false (lrg_ground_renderer_get_look (renderer, 6, &look));
	/* one that comes later too */
	lrg_ground_soil_init (&soil, LRG_GROUND_SOIL_SNOW);
	soil.density *= 1.1;
	g_assert_true (lrg_ground_add_soil (ground, &soil, NULL, NULL));
	g_assert_true (lrg_ground_renderer_get_look (renderer, 6, &look));
	g_assert_cmpint (look.grain, ==, LRG_GROUND_SOIL_SNOW);
	look.color[0] = 7.0f;
	look.roughness = -1.0f;
	look.wetness = NAN;
	lrg_ground_renderer_set_look (renderer, 6, &look);
	g_assert_true (lrg_ground_renderer_get_look (renderer, 6, &look));
	g_assert_cmpfloat (look.color[0], <=, 1.0f);
	g_assert_cmpfloat (look.roughness, >, 0.0f);
	g_assert_cmpfloat (look.wetness, <=, 0.0f);
}

/* The ground is the same whether somebody looks at it or not. */
static void
test_only_looks (void)
{
	g_autoptr(LrgGround)         ground = make_ground (NULL);
	g_autoptr(LrgGround)         alone = make_ground (NULL);
	g_autoptr(LrgGroundRenderer) renderer = lrg_ground_renderer_new (ground);
	g_autoptr(LrgGroundSpray)    spray = lrg_ground_spray_new (renderer);
	const gdouble                place[3] = { 0.0, 0.1, 0.0 };
	const gdouble                velocity[3] = { 2.0, 3.0, 0.5 };
	const gdouble                ahead[2] = { 1.0, 0.0 };
	g_autoptr(GBytes)            a = NULL;
	g_autoptr(GBytes)            b = NULL;
	guint                        i;

	lrg_ground_renderer_set_field (renderer, 0.0, 0.0, 5.0, 5.0);
	for (i = 0; i < 60; i++)
	{
		const gdouble from[2] = { 0.02 * i, 0.0 };
		const gdouble to[2] = { 0.02 * i + 0.02, 0.0 };

		(void) lrg_ground_dig (ground, to[0], 0.0, 0.12, -0.05, NULL);
		(void) lrg_ground_dig (alone, to[0], 0.0, 0.12, -0.05, NULL);
		lrg_ground_renderer_add_print (renderer, from, to, ahead, 0.2, 0.2, to[0], LRG_GROUND_TREAD_ROAD, 0.01);
		lrg_ground_spray_throw (spray, place, velocity, 0.1, LRG_GROUND_SOIL_LOAM);
		lrg_ground_spray_step (spray, 1.0 / 60.0);
		(void) lrg_ground_step (ground, 1.0 / 60.0);
		(void) lrg_ground_step (alone, 1.0 / 60.0);
		(void) update (renderer);
	}
	a = state_of (ground);
	b = state_of (alone);
	g_assert_true (g_bytes_equal (a, b));
}

static void
test_spray (void)
{
	g_autoptr(LrgGround)         ground = make_ground (NULL);
	g_autoptr(LrgGroundRenderer) renderer = lrg_ground_renderer_new (ground);
	g_autoptr(LrgGroundSpray)    spray = lrg_ground_spray_new (renderer);
	const gdouble                place[3] = { 0.0, 0.1, 0.0 };
	const gdouble                velocity[3] = { -3.0, 4.0, 0.0 };
	const gdouble                odd[3] = { NAN, 0.0, 0.0 };
	const gfloat                 wind[3] = { 2.0f, 0.0f, 0.0f };
	guint                        flying;
	guint                        lying;
	guint                        puffs;
	guint                        i;

	lrg_ground_spray_step (spray, 0.01);
	lrg_ground_spray_count (spray, &flying, &lying, &puffs);
	g_assert_cmpuint (flying + lying + puffs, ==, 0);
	lrg_ground_spray_set_seed (spray, 7);
	lrg_ground_spray_set_wind (spray, wind);
	/* nonsense throws nothing */
	lrg_ground_spray_throw (spray, odd, velocity, 1.0, LRG_GROUND_SOIL_LOAM);
	lrg_ground_spray_throw (spray, place, velocity, -1.0, LRG_GROUND_SOIL_LOAM);
	lrg_ground_spray_throw (spray, place, velocity, 1.0, 99);
	lrg_ground_spray_count (spray, &flying, NULL, NULL);
	g_assert_cmpuint (flying, ==, 0);
	for (i = 0; i < 20; i++)
		lrg_ground_spray_throw (spray, place, velocity, 0.2, i % 2 == 0 ? LRG_GROUND_SOIL_SAND : LRG_GROUND_SOIL_MUD);
	lrg_ground_spray_count (spray, &flying, &lying, &puffs);
	g_assert_cmpuint (flying, >, 20);
	g_assert_cmpuint (lying, ==, 0);
	/* of the sand alone */
	g_assert_cmpuint (puffs, >, 3);
	for (i = 0; i < 300; i++)
		lrg_ground_spray_step (spray, 1.0 / 60.0);
	lrg_ground_spray_count (spray, NULL, &lying, &puffs);
	g_assert_cmpuint (lying, ==, flying);
	g_assert_cmpuint (puffs, ==, 0);
	/* no more than there is room for */
	lrg_ground_spray_set_room (spray, 50, 0);
	for (i = 0; i < 40; i++)
		lrg_ground_spray_throw (spray, place, velocity, 0.5, LRG_GROUND_SOIL_SAND);
	lrg_ground_spray_count (spray, &flying, &lying, &puffs);
	g_assert_cmpuint (flying + lying, ==, 50);
	g_assert_cmpuint (puffs, ==, 0);
	lrg_ground_spray_clear (spray);
	lrg_ground_spray_count (spray, &flying, &lying, NULL);
	g_assert_cmpuint (flying + lying, ==, 0);
	lrg_ground_spray_set_room (spray, 0, 10);
	lrg_ground_spray_throw (spray, place, velocity, 1.0, LRG_GROUND_SOIL_CLAY);
	lrg_ground_spray_step (spray, 0.01);
	lrg_ground_spray_count (spray, &flying, NULL, NULL);
	g_assert_cmpuint (flying, ==, 0);
}

static void
test_tread_type (void)
{
	g_autoptr(GEnumClass) klass = g_type_class_ref (LRG_TYPE_GROUND_TREAD);

	g_assert_cmpuint (klass->n_values, ==, 5);
	g_assert_cmpint (g_enum_get_value_by_nick (klass, "bars")->value, ==, LRG_GROUND_TREAD_BARS);
}

/* us that this thread has worked: what others do at the same time is not in it */
static gint64
worked (void)
{
#ifdef CLOCK_THREAD_CPUTIME_ID
	struct timespec now;

	if (clock_gettime (CLOCK_THREAD_CPUTIME_ID, &now) == 0)
		return (gint64) now.tv_sec * 1000000 + now.tv_nsec / 1000;
#endif
	return g_get_monotonic_time ();
}

/* How long a car's four wheels take in each picture.  Only told: the machine may be busy. */
static void
test_cost (void)
{
	g_autoptr(LrgGround)         ground = make_ground (NULL);
	g_autoptr(LrgGroundRenderer) renderer = lrg_ground_renderer_new (ground);
	g_autoptr(LrgLightSet)       lights = lrg_light_set_new ();
	g_autoptr(GrlVector3)        sun = grl_vector3_new (-0.8f, -0.3f, -0.5f);
	gdouble                      sum = 0.0;
	gdouble                      worst = 0.0;
	guint64                      tiles;
	guint64                      columns;
	guint                        i;
	const guint                  n = 200;

	lrg_light_set_set_directional_rgb (lights, sun, 1.0f, 1.0f, 1.0f);
	for (i = 0; i < n; i++)
	{
		const gdouble x = 0.1 * i;
		guint         w;
		gint64        began;
		gdouble       took;

		for (w = 0; w < 4; w++)
		{
			const gdouble from[2] = { x - 0.1 + (w / 2) * 2.6, 0.31 * i * 0.02 + (w % 2) * 1.5 };
			const gdouble to[2] = { x + (w / 2) * 2.6, 0.31 * (i + 1) * 0.02 + (w % 2) * 1.5 };
			const gdouble ahead[2] = { 0.998, 0.062 };

			(void) lrg_ground_dig (ground, to[0], to[1], 0.12, lrg_ground_get_height (ground, to[0], to[1]) - 0.03, NULL);
			lrg_ground_renderer_add_print (renderer, from, to, ahead, 0.2, 0.2, x, LRG_GROUND_TREAD_ROAD, 0.01);
		}
		began = worked ();
		(void) lrg_ground_renderer_update (renderer, lights, middle);
		took = (gdouble) (worked () - began) * 1e-3;
		sum += took;
		worst = MAX (worst, took);
	}
	lrg_ground_renderer_get_work (renderer, &tiles, &columns);
	g_test_message ("a car at 6 m/s: %.3f ms a picture, at most %.3f ms; %.1f tiles and %.0f columns of them", sum / n, worst,
	                (gdouble) tiles / n, (gdouble) columns / n);
	g_assert_cmpuint (columns / n, <, 8000);
}

/* ==== with a window ==== */

static gboolean have_window = FALSE;

typedef struct
{
	LrgLightSet     *lights;
	RenderTexture2D  canvas;
	Camera3D         camera;
} Stage;

static void
stage_open (Stage *stage)
{
	g_autoptr(GrlColor)   ambient = grl_color_new (110, 120, 140, 255);
	g_autoptr(GrlVector3) sun = grl_vector3_new (-0.80f, -0.40f, -0.45f);

	memset (stage, 0, sizeof *stage);
	stage->lights = lrg_light_set_new ();
	lrg_light_set_set_ambient (stage->lights, ambient);
	lrg_light_set_set_directional_rgb (stage->lights, sun, 1.3f, 1.2f, 1.0f);
	stage->canvas = LoadRenderTexture (WIDE, HIGH);
	stage->camera.position = (Vector3) { 0.8f, 2.6f, -1.4f };
	stage->camera.target = (Vector3) { 0.8f, 0.0f, 0.4f };
	stage->camera.up = (Vector3) { 0.0f, 1.0f, 0.0f };
	stage->camera.fovy = 45.0f;
	stage->camera.projection = CAMERA_PERSPECTIVE;
}

static void
stage_close (Stage *stage)
{
	UnloadRenderTexture (stage->canvas);
	g_clear_object (&stage->lights);
}

typedef void (*BeforeFunc) (gpointer data);

/* A picture on magenta: what nothing is drawn on is seen. */
static Color *
take (Stage             *stage,
      LrgGroundRenderer *renderer,
      LrgGroundSpray    *spray,
      BeforeFunc         before,
      gpointer           data)
{
	const Vector3 at = stage->camera.position;
	const gdouble eye[3] = { (gdouble) at.x, (gdouble) at.y, (gdouble) at.z };
	Image         image;
	Color        *pixels;

	(void) lrg_ground_renderer_update (renderer, stage->lights, eye);
	(void) lrg_light_set_apply (stage->lights, eye[0], eye[1], eye[2]);
	BeginTextureMode (stage->canvas);
	ClearBackground (MAGENTA);
	BeginMode3D (stage->camera);
	if (before != NULL)
		before (data);
	(void) lrg_ground_renderer_draw (renderer, stage->lights);
	if (spray != NULL)
		lrg_ground_spray_draw (spray, stage->lights);
	EndMode3D ();
	EndTextureMode ();
	g_assert_cmpuint (rlGetShaderIdDefault (), !=, 0);
	image = LoadImageFromTexture (stage->canvas.texture);
	pixels = LoadImageColors (image);
	UnloadImage (image);
	return pixels;
}

static guint
count_empty (const Color *pixels)
{
	guint n = 0;
	guint i;

	for (i = 0; i < WIDE * HIGH; i++)
		n += pixels[i].r > 250 && pixels[i].g < 5 && pixels[i].b > 250;
	return n;
}

static guint
count_other (const Color *a,
             const Color *b,
             gint         by)
{
	guint n = 0;
	guint i;

	for (i = 0; i < WIDE * HIGH; i++)
		n += abs (a[i].r - b[i].r) > by || abs (a[i].g - b[i].g) > by || abs (a[i].b - b[i].b) > by;
	return n;
}

static gdouble
mean (const Color *pixels)
{
	gdouble sum = 0.0;
	guint   i;

	for (i = 0; i < WIDE * HIGH; i++)
		sum += pixels[i].r + pixels[i].g + pixels[i].b;
	return sum / (3.0 * WIDE * HIGH);
}

static void
test_draw_field (void)
{
	guint                        soil = LRG_GROUND_SOIL_SAND;
	g_autoptr(LrgGround)         ground = NULL;
	g_autoptr(LrgGroundRenderer) renderer = NULL;
	Stage                        stage;
	Color                       *flat;
	Color                       *cut;
	Color                       *wet;

	if (!have_window)
	{
		g_test_skip ("no window");
		return;
	}
	stage_open (&stage);
	ground = make_ground (&soil);
	renderer = lrg_ground_renderer_new (ground);
	lrg_ground_renderer_set_field (renderer, 0.0, 0.0, 12.0, 12.0);
	lrg_ground_renderer_set_budget (renderer, 4096);
	flat = take (&stage, renderer, NULL, NULL, NULL);
	/* no crack: not one pixel of what is behind */
	g_assert_cmpuint (count_empty (flat), ==, 0);
	trench (ground);
	cut = take (&stage, renderer, NULL, NULL, NULL);
	g_assert_cmpuint (count_empty (cut), ==, 0);
	g_assert_cmpuint (count_other (flat, cut, 20), >, WIDE * HIGH / 50);
	/* water makes it darker */
	lrg_ground_renderer_set_wetness (renderer, 0.6f);
	wet = take (&stage, renderer, NULL, NULL, NULL);
	g_assert_cmpfloat (mean (wet), <, 0.9 * mean (cut));
	UnloadImageColors (flat);
	UnloadImageColors (cut);
	UnloadImageColors (wet);
	lrg_ground_renderer_release_gpu (renderer);
	stage_close (&stage);
}

/* What wheels throw over snow is there from the first grain, but a film of some hundredths of
 * a millimetre is not seen; a layer is. */
static void
test_draw_film (void)
{
	guint                        snow = LRG_GROUND_SOIL_SNOW;
	g_autoptr(LrgGround)         ground = NULL;
	g_autoptr(LrgGroundRenderer) renderer = NULL;
	LrgGroundLayer               layers[4];
	LrgGroundSoil                gravel;
	Stage                        stage;
	Color                       *clean;
	Color                       *film;
	Color                       *layer;
	guint                        n;

	if (!have_window)
	{
		g_test_skip ("no window");
		return;
	}
	stage_open (&stage);
	ground = make_ground (&snow);
	renderer = lrg_ground_renderer_new (ground);
	lrg_ground_renderer_set_field (renderer, 0.0, 0.0, 12.0, 12.0);
	lrg_ground_renderer_set_budget (renderer, 4096);
	clean = take (&stage, renderer, NULL, NULL, NULL);
	g_assert_true (lrg_ground_get_soil (ground, LRG_GROUND_SOIL_GRAVEL, &gravel));
	/* 0.03 mm over a place of 1 m */
	g_assert_cmpfloat (lrg_ground_pour (ground, 0.8, 0.4, 1.0, LRG_GROUND_SOIL_GRAVEL, G_PI * 3e-5 * gravel.density), >, 0.0);
	n = lrg_ground_get_layers (ground, 0.8, 0.4, layers);
	g_assert_cmpuint (n, ==, 2);
	g_assert_cmpuint (layers[1].soil, ==, LRG_GROUND_SOIL_GRAVEL);
	g_assert_cmpfloat (layers[1].thickness, <, 5e-4);
	film = take (&stage, renderer, NULL, NULL, NULL);
	g_assert_cmpuint (count_other (clean, film, 12), <, WIDE * HIGH / 200);
	/* 3 cm */
	(void) lrg_ground_pour (ground, 0.8, 0.4, 1.0, LRG_GROUND_SOIL_GRAVEL, G_PI * 0.03 * gravel.density);
	layer = take (&stage, renderer, NULL, NULL, NULL);
	g_assert_cmpuint (count_other (clean, layer, 40), >, WIDE * HIGH / 10);
	UnloadImageColors (clean);
	UnloadImageColors (film);
	UnloadImageColors (layer);
	lrg_ground_renderer_release_gpu (renderer);
	stage_close (&stage);
}

/* Small pieces sent one after the other make the same picture as all at once. */
static void
test_draw_pieces (void)
{
	g_autoptr(LrgGround)         ground = NULL;
	g_autoptr(LrgGroundRenderer) bit_by_bit = NULL;
	g_autoptr(LrgGroundRenderer) at_once = NULL;
	Stage                        stage;
	Color                       *a;
	Color                       *b;
	Color                       *c;
	gint                         i;

	if (!have_window)
	{
		g_test_skip ("no window");
		return;
	}
	stage_open (&stage);
	ground = make_ground (NULL);
	bit_by_bit = lrg_ground_renderer_new (ground);
	for (i = 0; i <= 60; i++)
	{
		dig (ground, i * 0.05 - 0.6, i * 0.021 - 0.2, 0.12, 0.06);
		(void) lrg_ground_step (ground, 1.0 / 60.0);
		a = take (&stage, bit_by_bit, NULL, NULL, NULL);
		UnloadImageColors (a);
	}
	a = take (&stage, bit_by_bit, NULL, NULL, NULL);
	at_once = lrg_ground_renderer_new (ground);
	b = take (&stage, at_once, NULL, NULL, NULL);
	g_assert_cmpuint (count_empty (a), >, 0);
	g_assert_cmpuint (count_empty (a), <, WIDE * HIGH * 9 / 10);
	g_assert_cmpuint (count_other (a, b, 0), ==, 0);
	/* all is there again after the chip was given back */
	lrg_ground_renderer_release_gpu (at_once);
	c = take (&stage, at_once, NULL, NULL, NULL);
	g_assert_cmpuint (count_other (a, c, 0), ==, 0);
	UnloadImageColors (a);
	UnloadImageColors (b);
	UnloadImageColors (c);
	lrg_ground_renderer_release_gpu (bit_by_bit);
	lrg_ground_renderer_release_gpu (at_once);
	stage_close (&stage);
}

/* ---- a terrain with a cut ---- */

typedef struct
{
	GrlShader         *shader;
	Mesh               mesh;
	LrgGroundRenderer *renderer;
} Terrain;

static void
terrain_open (Terrain *terrain)
{
	static const gchar vs[] =
		"#version 330 core\nin vec3 vertexPosition;\nuniform mat4 mvp;\nout vec3 fragPosition;\n"
		"void main() { fragPosition = vertexPosition; gl_Position = mvp * vec4(vertexPosition, 1.0); }\n";
	g_autofree gchar *fs = g_strconcat ("#version 330 core\nin vec3 fragPosition;\nout vec4 finalColor;\n", lrg_ground_renderer_get_cut_glsl (),
	                                    "void main() { if (lrg_ground_cut(fragPosition)) discard; finalColor = vec4(0.0, 1.0, 0.0, 1.0); }\n", NULL);
	g_autoptr(GError) error = NULL;
	const gint        n = 120;
	gint              i;
	gint              k;

	memset (terrain, 0, sizeof *terrain);
	terrain->shader = lrg_glsl_shader_new_from_memory (vs, fs, &error);
	g_assert_no_error (error);
	terrain->mesh.vertexCount = (n + 1) * (n + 1);
	terrain->mesh.triangleCount = n * n * 2;
	terrain->mesh.vertices = MemAlloc ((unsigned int) (terrain->mesh.vertexCount * 3) * sizeof (float));
	terrain->mesh.indices = MemAlloc ((unsigned int) (terrain->mesh.triangleCount * 3) * sizeof (unsigned short));
	for (k = 0; k <= n; k++)
		for (i = 0; i <= n; i++)
		{
			float         *v = &terrain->mesh.vertices[(k * (n + 1) + i) * 3];
			LrgGroundCover out;

			cover ((i - n / 2) * 0.15, 0.0, &out, NULL);
			v[0] = (float) (i - n / 2) * 0.15f;
			v[1] = (float) out.surface;
			v[2] = (float) (k - n / 2) * 0.15f;
			if (i < n && k < n)
			{
				unsigned short      *t = &terrain->mesh.indices[(k * n + i) * 6];
				const unsigned short a = (unsigned short) (k * (n + 1) + i);

				t[0] = a;
				t[1] = t[4] = (unsigned short) (a + n + 1);
				t[2] = t[3] = (unsigned short) (a + 1);
				t[5] = (unsigned short) (a + n + 2);
			}
		}
	UploadMesh (&terrain->mesh, false);
}

static void
terrain_draw (gpointer data)
{
	Terrain     *terrain = data;
	Material     material = LoadMaterialDefault ();
	const Matrix one = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };

	material.shader = *(const Shader *) grl_shader_get_handle (terrain->shader);
	lrg_ground_renderer_bind_cut (terrain->renderer, material.shader.id, 8);
	DrawMesh (terrain->mesh, material, one);
	MemFree (material.maps);
}

static guint
count_green (const Color *pixels)
{
	guint n = 0;
	guint i;

	for (i = 0; i < WIDE * HIGH; i++)
		n += pixels[i].g > 250 && pixels[i].r < 5 && pixels[i].b < 5;
	return n;
}

static void
test_draw_cut (void)
{
	g_autoptr(LrgGround)         ground = NULL;
	g_autoptr(LrgGroundRenderer) renderer = NULL;
	Stage                        stage;
	Terrain                      terrain;
	Color                       *pixels;
	guint                        green;
	guint                        i;

	if (!have_window)
	{
		g_test_skip ("no window");
		return;
	}
	stage_open (&stage);
	terrain_open (&terrain);
	ground = make_ground (NULL);
	renderer = lrg_ground_renderer_new (ground);
	/* no one to cut: all of it */
	pixels = take (&stage, renderer, NULL, terrain_draw, &terrain);
	g_assert_cmpuint (count_green (pixels), ==, WIDE * HIGH);
	UnloadImageColors (pixels);
	terrain.renderer = renderer;
	pixels = take (&stage, renderer, NULL, terrain_draw, &terrain);
	g_assert_cmpuint (count_green (pixels), ==, WIDE * HIGH);
	UnloadImageColors (pixels);
	trench (ground);
	pixels = take (&stage, renderer, NULL, terrain_draw, &terrain);
	green = count_green (pixels);
	/* a hole in the green, and all of it filled */
	g_assert_cmpuint (count_empty (pixels), ==, 0);
	g_assert_cmpuint (green, <, WIDE * HIGH * 95 / 100);
	g_assert_cmpuint (green, >, WIDE * HIGH / 4);
	UnloadImageColors (pixels);
	/* low over the ground and from all sides */
	for (i = 0; i < 8; i++)
	{
		stage.camera.position = (Vector3) { 0.8f + 1.6f * cosf ((gfloat) i * 0.785f), 0.45f, 0.3f + 1.6f * sinf ((gfloat) i * 0.785f) };
		stage.camera.target = (Vector3) { 0.8f, -0.45f, 0.3f };
		pixels = take (&stage, renderer, NULL, terrain_draw, &terrain);
		g_assert_cmpuint (count_empty (pixels), ==, 0);
		UnloadImageColors (pixels);
	}
	/* for a terrain that cannot be cut it lies flat, and is seen all the same */
	stage.camera.position = (Vector3) { 0.8f, 2.6f, -1.4f };
	stage.camera.target = (Vector3) { 0.8f, 0.0f, 0.4f };
	lrg_ground_renderer_set_flat_from (renderer, 0.0f);
	pixels = take (&stage, renderer, NULL, terrain_draw, &terrain);
	g_assert_cmpuint (count_empty (pixels), ==, 0);
	g_assert_cmpuint (count_green (pixels), <, WIDE * HIGH * 97 / 100);
	UnloadImageColors (pixels);
	g_object_unref (terrain.shader);
	UnloadMesh (terrain.mesh);
	lrg_ground_renderer_release_gpu (renderer);
	stage_close (&stage);
}

/* Far from 0 it looks as it does there. */
static void
test_draw_origin (void)
{
	g_autoptr(LrgGround)         ground = NULL;
	g_autoptr(LrgGroundRenderer) renderer = NULL;
	Stage                        stage;
	Color                       *a;
	Color                       *b;
	const gdouble                eye[3] = { 0.8, 2.6, -1.4 };

	if (!have_window)
	{
		g_test_skip ("no window");
		return;
	}
	stage_open (&stage);
	ground = make_ground (NULL);
	renderer = lrg_ground_renderer_new (ground);
	trench (ground);
	a = take (&stage, renderer, NULL, NULL, NULL);
	lrg_ground_renderer_set_origin (renderer, 100.0, 5.0, -40.0);
	lrg_light_set_set_origin (stage.lights, 100.0, 5.0, -40.0);
	stage.camera.position = (Vector3) { (float) eye[0] - 100.0f, (float) eye[1] - 5.0f, (float) eye[2] + 40.0f };
	stage.camera.target = (Vector3) { 0.8f - 100.0f, -5.0f, 0.4f + 40.0f };
	(void) lrg_ground_renderer_update (renderer, stage.lights, eye);
	(void) lrg_light_set_apply (stage.lights, eye[0], eye[1], eye[2]);
	BeginTextureMode (stage.canvas);
	ClearBackground (MAGENTA);
	BeginMode3D (stage.camera);
	g_assert_cmpuint (lrg_ground_renderer_draw (renderer, stage.lights), >, 0);
	EndMode3D ();
	EndTextureMode ();
	{
		Image image = LoadImageFromTexture (stage.canvas.texture);

		b = LoadImageColors (image);
		UnloadImage (image);
	}
	g_assert_cmpuint (count_other (a, b, 24), <, WIDE * HIGH / 50);
	/* and what is behind the eye is not drawn */
	stage.camera.target.z = stage.camera.position.z - 20.0f;
	stage.camera.target.y = stage.camera.position.y + 2.0f;
	BeginTextureMode (stage.canvas);
	BeginMode3D (stage.camera);
	g_assert_cmpuint (lrg_ground_renderer_draw (renderer, stage.lights), ==, 0);
	EndMode3D ();
	EndTextureMode ();
	UnloadImageColors (a);
	UnloadImageColors (b);
	lrg_ground_renderer_release_gpu (renderer);
	stage_close (&stage);
}

static void
test_draw_print (void)
{
	guint                        soil = LRG_GROUND_SOIL_CLAY;
	g_autoptr(LrgGround)         ground = NULL;
	g_autoptr(LrgGroundRenderer) renderer = NULL;
	Stage                        stage;
	Color                       *plain;
	Color                       *print;
	Color                       *picture;
	const gdouble                from[2] = { 0.0, 0.3 };
	const gdouble                to[2] = { 1.6, 0.3 };
	const gdouble                ahead[2] = { 1.0, 0.0 };
	guint                        i;

	if (!have_window)
	{
		g_test_skip ("no window");
		return;
	}
	stage_open (&stage);
	stage.camera.position = (Vector3) { 0.8f, 1.1f, -0.3f };
	stage.camera.target = (Vector3) { 0.8f, 0.0f, 0.3f };
	ground = make_ground (&soil);
	renderer = lrg_ground_renderer_new (ground);
	lrg_ground_renderer_set_field (renderer, 0.0, 0.0, 5.0, 5.0);
	plain = take (&stage, renderer, NULL, NULL, NULL);
	for (i = LRG_GROUND_TREAD_ROAD; i <= LRG_GROUND_TREAD_BARS; i++)
	{
		lrg_ground_renderer_clear_prints (renderer);
		lrg_ground_renderer_add_print (renderer, from, to, ahead, 0.2, 0.24, 1.6, (LrgGroundTread) i, 0.01);
		print = take (&stage, renderer, NULL, NULL, NULL);
		g_assert_cmpuint (count_other (plain, print, 12), >, WIDE * HIGH / 100);
		/* it has a border: most is as before */
		g_assert_cmpuint (count_other (plain, print, 12), <, WIDE * HIGH / 2);
		UnloadImageColors (print);
	}
	lrg_ground_renderer_clear_prints (renderer);
	print = take (&stage, renderer, NULL, NULL, NULL);
	g_assert_cmpuint (count_other (plain, print, 0), ==, 0);
	/* a picture of its own */
	{
		g_autoptr(GrlColor) red = grl_color_new (255, 40, 40, 255);
		g_autoptr(GrlImage) image = grl_image_new_color (32, 32, red);

		lrg_ground_renderer_set_image (renderer, LRG_GROUND_SOIL_CLAY, image, 0.5f);
	}
	picture = take (&stage, renderer, NULL, NULL, NULL);
	g_assert_cmpuint (count_other (plain, picture, 20), >, WIDE * HIGH / 2);
	UnloadImageColors (plain);
	UnloadImageColors (print);
	UnloadImageColors (picture);
	lrg_ground_renderer_release_gpu (renderer);
	stage_close (&stage);
}

static void
test_draw_shadow (void)
{
	guint                        soil = LRG_GROUND_SOIL_SAND;
	g_autoptr(LrgGround)         ground = NULL;
	g_autoptr(LrgGroundRenderer) renderer = NULL;
	g_autoptr(LrgGroundSpray)    spray = NULL;
	g_autoptr(LrgShadowRenderer) shadows = NULL;
	Stage                        stage;
	Color                       *without;
	Color                       *with;
	const gfloat                 camera[3] = { 0.8f, 2.6f, -1.4f };
	const gfloat                 forward[3] = { 0.0f, -0.822f, 0.569f };
	const gfloat                 up[3] = { 0.0f, 1.0f, 0.0f };
	const gdouble                eye[3] = { 0.8, 2.6, -1.4 };
	guint                        i;

	if (!have_window)
	{
		g_test_skip ("no window");
		return;
	}
	stage_open (&stage);
	ground = make_ground (&soil);
	renderer = lrg_ground_renderer_new (ground);
	spray = lrg_ground_spray_new (renderer);
	lrg_ground_renderer_set_field (renderer, 0.0, 0.0, 6.0, 6.0);
	/* without weight it stands as a tower, which throws a longer shadow than a heap */
	lrg_ground_set_gravity (ground, 0.0);
	for (i = 0; i < 60; i++)
	{
		(void) lrg_ground_pour (ground, 1.5, 0.9, 0.2, LRG_GROUND_SOIL_GRAVEL, 8.0);
		(void) lrg_ground_step (ground, 1.0 / 60.0);
	}
	without = take (&stage, renderer, NULL, NULL, NULL);
	shadows = lrg_shadow_renderer_new ();
	lrg_shadow_renderer_set_sun (shadows, 1024, 1, 12.0f, 0.5f);
	lrg_light_set_set_shadow_renderer (stage.lights, shadows);
	(void) lrg_ground_renderer_update (renderer, stage.lights, eye);
	g_assert_cmpuint (lrg_shadow_renderer_update (shadows, stage.lights, camera, forward, up, 45.0f, 16.0f / 9.0f, 0.05f), >, 0);
	for (i = 0; i < lrg_shadow_renderer_get_pass_count (shadows); i++)
	{
		g_assert_true (lrg_shadow_renderer_begin_pass (shadows, i));
		g_assert_cmpuint (lrg_ground_renderer_draw_depth (renderer, shadows), >, 0);
		lrg_ground_spray_draw_depth (spray, shadows);
		lrg_shadow_renderer_end_pass (shadows);
	}
	with = take (&stage, renderer, NULL, NULL, NULL);
	/* the heap throws one farther than the ground's own go, and all else is not in shadow */
	g_assert_cmpfloat (mean (with), <, mean (without) - 0.3);
	g_assert_cmpuint (count_other (without, with, 20), >, WIDE * HIGH / 400);
	g_assert_cmpuint (count_other (without, with, 20), <, WIDE * HIGH / 2);
	UnloadImageColors (with);
	/* before the picture: normals as colours, and up is what most of it shows */
	BeginTextureMode (stage.canvas);
	ClearBackground (BLACK);
	BeginMode3D (stage.camera);
	g_assert_cmpuint (lrg_ground_renderer_draw_depth (renderer, NULL), >, 0);
	EndMode3D ();
	EndTextureMode ();
	{
		Image       image = LoadImageFromTexture (stage.canvas.texture);
		const Color middle_one = GetImageColor (image, WIDE / 4, HIGH / 2);

		/* seen from above and behind: it looks at the eye */
		g_assert_cmpint (middle_one.b, >, 180);
		UnloadImage (image);
	}
	UnloadImageColors (without);
	lrg_light_set_set_shadow_renderer (stage.lights, NULL);
	lrg_shadow_renderer_release_gpu (shadows);
	lrg_ground_spray_release_gpu (spray);
	lrg_ground_renderer_release_gpu (renderer);
	stage_close (&stage);
}

static void
test_draw_spray (void)
{
	guint                        soil = LRG_GROUND_SOIL_SAND;
	g_autoptr(LrgGround)         ground = NULL;
	g_autoptr(LrgGroundRenderer) renderer = NULL;
	g_autoptr(LrgGroundSpray)    spray = NULL;
	Stage                        stage;
	Color                       *without;
	Color                       *lumps;
	Color                       *dust;
	const gdouble                place[3] = { 0.8, 0.1, 0.2 };
	const gdouble                velocity[3] = { 0.6, 2.0, 0.3 };
	guint                        i;

	if (!have_window)
	{
		g_test_skip ("no window");
		return;
	}
	stage_open (&stage);
	ground = make_ground (&soil);
	renderer = lrg_ground_renderer_new (ground);
	spray = lrg_ground_spray_new (renderer);
	g_assert_true (lrg_prewarmable_prewarm (LRG_PREWARMABLE (renderer)));
	g_assert_true (lrg_prewarmable_prewarm (LRG_PREWARMABLE (spray)));
	lrg_ground_renderer_set_field (renderer, 0.0, 0.0, 6.0, 6.0);
	without = take (&stage, renderer, spray, NULL, NULL);
	lrg_ground_spray_set_room (spray, 1000, 0);
	for (i = 0; i < 12; i++)
	{
		lrg_ground_spray_throw (spray, place, velocity, 0.6, LRG_GROUND_SOIL_MUD);
		lrg_ground_spray_step (spray, 1.0 / 60.0);
	}
	lumps = take (&stage, renderer, spray, NULL, NULL);
	g_assert_cmpuint (count_other (without, lumps, 25), >, 60);
	lrg_ground_spray_set_room (spray, 0, 300);
	for (i = 0; i < 20; i++)
	{
		lrg_ground_spray_throw (spray, place, velocity, 0.3, LRG_GROUND_SOIL_SNOW);
		lrg_ground_spray_step (spray, 1.0 / 60.0);
	}
	dust = take (&stage, renderer, spray, NULL, NULL);
	g_assert_cmpuint (count_other (without, dust, 6), >, WIDE * HIGH / 100);
	g_assert_cmpuint (count_empty (dust), ==, 0);
	UnloadImageColors (without);
	UnloadImageColors (lumps);
	UnloadImageColors (dust);
	lrg_ground_spray_release_gpu (spray);
	lrg_ground_renderer_release_gpu (renderer);
	stage_close (&stage);
}

/* ==== weather ==== */

static LrgGround *
make_sky (guint *soil)
{
	LrgGround *ground = make_ground (soil);
	guint      i;

	for (i = LRG_GROUND_SOIL_SAND; i <= LRG_GROUND_SOIL_MUD; i++)
	{
		LrgGroundWetting wetting;

		lrg_ground_wetting_init (&wetting, (LrgGroundSoilKind) i);
		g_assert_true (lrg_ground_set_wetting (ground, i, &wetting, NULL));
	}
	g_assert_true (lrg_ground_set_snow (ground, LRG_GROUND_SOIL_SNOW, NULL));
	return ground;
}

static void
weather (LrgGround *ground,
         gdouble    celsius,
         gdouble    rain,
         gdouble    snow,
         guint      minutes)
{
	LrgGroundWeather now;
	guint            i;

	lrg_ground_weather_init (&now);
	now.temperature = 273.15 + celsius;
	now.rain = rain / 3.6e6;
	now.snowfall = snow / 3.6e6;
	for (i = 0; i < minutes; i++)
	{
		(void) lrg_ground_weather_step (ground, &now, 60.0);
		while (lrg_ground_weather_step (ground, &now, 0.0))
			;
	}
}

/* Sends only what weather has changed, and for ground that nothing touched nothing at all. */
static void
test_weather (void)
{
	guint                        soil = LRG_GROUND_SOIL_CLAY;
	g_autoptr(LrgGround)         ground = make_sky (&soil);
	g_autoptr(LrgGroundRenderer) renderer = lrg_ground_renderer_new (ground);
	const guint                  whole = 35u * 35u;
	guint64                      tiles;
	guint64                      columns;
	guint64                      before;
	guint                        all;
	guint                        i;

	lrg_ground_renderer_set_budget (renderer, 4096);
	lrg_ground_renderer_set_field (renderer, 0.0, 0.0, 8.0, 8.0);
	all = update (renderer);
	g_assert_cmpuint (all, >=, 100);
	/* it begins: all go over to texels with weather in them, once */
	weather (ground, 10.0, 0.0, 0.0, 1);
	g_assert_cmpuint (update (renderer), ==, all);
	g_assert_cmpuint (update (renderer), ==, 0);
	/* hours of rain on a field that nothing touched */
	lrg_ground_renderer_get_work (renderer, NULL, &before);
	weather (ground, 10.0, 20.0, 0.0, 120);
	for (i = 0; i < 100; i++)
		(void) update (renderer);
	lrg_ground_renderer_get_work (renderer, NULL, &columns);
	g_assert_cmpuint (columns, ==, before);

	/* a hole of 0.5 m in it: the rest of its tile is as it was, and stays */
	dig (ground, 0.8, 0.8, 0.25, 0.10);
	for (i = 0; i < 100; i++)
		(void) update (renderer);
	lrg_ground_renderer_get_work (renderer, &tiles, &before);
	weather (ground, 10.0, 20.0, 0.0, 3);
	for (i = 0; i < 100; i++)
		(void) update (renderer);
	lrg_ground_renderer_get_work (renderer, NULL, &columns);
	g_test_message ("three minutes of rain: %u columns", (guint) (columns - before));
	g_assert_cmpuint (columns, >, before);
	g_assert_cmpuint (columns - before, <, whole / 2u);
	/* nothing falls and the air is as wet as can be: nothing is sent */
	{
		LrgGroundWeather still;

		lrg_ground_weather_init (&still);
		still.humidity = 1.0;
		still.wind = 0.0;
		/* until the water has come to rest */
		for (i = 0; i < 4000; i++)
			(void) lrg_ground_weather_step (ground, &still, 0.05);
		for (i = 0; i < 100; i++)
			(void) update (renderer);
		lrg_ground_renderer_get_work (renderer, NULL, &before);
		for (i = 0; i < 40; i++)
			(void) lrg_ground_weather_step (ground, &still, 0.05);
		(void) update (renderer);
		lrg_ground_renderer_get_work (renderer, NULL, &columns);
		g_assert_cmpuint (columns, ==, before);
	}

	/* snow lifts all of the field: some tiles in each picture, and in the end all lie as high */
	weather (ground, -5.0, 0.0, 1.0, 30);
	g_assert_cmpuint (update (renderer), <, all / 2u);
	for (i = 0; i < 200; i++)
		(void) update (renderer);
	for (i = 0; i < lrg_ground_renderer_get_n_tiles (renderer); i++)
	{
		gdouble at[3];

		g_assert_true (lrg_ground_renderer_get_vertex (renderer, i, 9, 11, at, NULL, NULL));
		g_assert_cmpfloat (fabs (at[1] - lrg_ground_get_height (ground, at[0], at[2])), <, 0.003);
	}
	(void) check_edges (renderer);
	/* a night of it at once is no weather, and is there in the next picture */
	weather (ground, -5.0, 0.0, 5.0, 120);
	g_assert_cmpuint (update (renderer), >=, all);

	/* and it ends */
	lrg_ground_stop_weather (ground);
	g_assert_cmpuint (update (renderer), >=, all);
	g_assert_cmpuint (update (renderer), ==, 0);
}

/* How blue a picture is: the light of the sky */
static gdouble
blueness (const Color *pixels)
{
	gdouble sum = 0.0;
	guint   i;

	for (i = 0; i < WIDE * HIGH; i++)
		sum += (gdouble) pixels[i].b - pixels[i].r;
	return sum / (WIDE * HIGH);
}

static void
test_draw_weather (void)
{
	guint                        soil = LRG_GROUND_SOIL_LOAM;
	g_autoptr(LrgGround)         ground = NULL;
	g_autoptr(LrgGroundRenderer) renderer = NULL;
	Stage                        stage;
	Color                       *dry;
	Color                       *same;
	Color                       *wet;
	Color                       *drops;
	Color                       *frost;
	Color                       *snow;
	Color                       *after;
	guint                        i;

	if (!have_window)
	{
		g_test_skip ("no window");
		return;
	}
	stage_open (&stage);
	stage.camera.position = (Vector3) { 0.8f, 1.1f, -0.7f };
	ground = make_sky (&soil);
	trench (ground);
	/* one that water does not run out of */
	dig (ground, 0.8, 0.3, 0.30, 0.15);
	renderer = lrg_ground_renderer_new (ground);
	lrg_ground_renderer_set_field (renderer, 0.0, 0.0, 12.0, 12.0);
	lrg_ground_renderer_set_budget (renderer, 4096);
	/* what rain does to water is said without any: no pixel moves */
	dry = take (&stage, renderer, NULL, NULL, NULL);
	lrg_ground_renderer_set_rain (renderer, 40.0f, 3.0);
	same = take (&stage, renderer, NULL, NULL, NULL);
	g_assert_cmpuint (count_other (dry, same, 0), ==, 0);
	lrg_ground_renderer_set_rain (renderer, 0.0f, 0.0);
	UnloadImageColors (same);
	/* weather in which nothing happens: about the same */
	weather (ground, 10.0, 0.0, 0.0, 1);
	same = take (&stage, renderer, NULL, NULL, NULL);
	g_assert_cmpuint (count_empty (same), ==, 0);
	g_test_message ("mean: dry %.1f, with weather %.1f", mean (dry), mean (same));
	g_assert_cmpfloat (fabs (mean (same) - mean (dry)), <, 0.04 * mean (dry));

	weather (ground, 10.0, 60.0, 0.0, 90);
	wet = take (&stage, renderer, NULL, NULL, NULL);
	g_assert_cmpuint (count_empty (wet), ==, 0);
	g_assert_cmpfloat (mean (wet), <, 0.92 * mean (same));
	/* rings on the water, that move, and nowhere else */
	lrg_ground_renderer_set_rain (renderer, 40.0f, 3.0);
	drops = take (&stage, renderer, NULL, NULL, NULL);
	i = count_other (wet, drops, 0);
	g_test_message ("mean: wet %.1f; %u pixels with rings", mean (wet), i);
	g_assert_cmpuint (i, >, 50);
	g_assert_cmpuint (i, <, WIDE * HIGH / 2);
	lrg_ground_renderer_set_rain (renderer, 0.0f, 0.0);

	weather (ground, -15.0, 0.0, 0.0, 600);
	frost = take (&stage, renderer, NULL, NULL, NULL);
	g_assert_cmpfloat (mean (frost), >, 1.15 * mean (wet));
	g_assert_cmpfloat (blueness (frost), >, blueness (wet) + 5.0);
	weather (ground, -15.0, 0.0, 8.0, 60);
	snow = take (&stage, renderer, NULL, NULL, NULL);
	g_assert_cmpuint (count_empty (snow), ==, 0);
	g_test_message ("mean: frost %.1f, snow %.1f", mean (frost), mean (snow));
	g_assert_cmpfloat (mean (snow), >, 1.2 * mean (frost));

	/* no weather any more: the picture of a renderer that never saw any, to the pixel */
	lrg_ground_stop_weather (ground);
	after = take (&stage, renderer, NULL, NULL, NULL);
	{
		g_autoptr(LrgGroundRenderer) other = lrg_ground_renderer_new (ground);
		Color                       *there;

		lrg_ground_renderer_set_field (other, 0.0, 0.0, 12.0, 12.0);
		lrg_ground_renderer_set_budget (other, 4096);
		there = take (&stage, other, NULL, NULL, NULL);
		g_assert_cmpuint (count_other (after, there, 0), ==, 0);
		UnloadImageColors (there);
		lrg_ground_renderer_release_gpu (other);
	}
	UnloadImageColors (dry);
	UnloadImageColors (same);
	UnloadImageColors (wet);
	UnloadImageColors (drops);
	UnloadImageColors (frost);
	UnloadImageColors (snow);
	UnloadImageColors (after);
	lrg_ground_renderer_release_gpu (renderer);
	stage_close (&stage);
}

/* Rain on many ruts: what a picture costs then */
static void
test_weather_cost (void)
{
	guint                        soil = LRG_GROUND_SOIL_LOAM;
	g_autoptr(LrgGround)         ground = make_sky (&soil);
	g_autoptr(LrgGroundRenderer) renderer = lrg_ground_renderer_new (ground);
	LrgGroundWeather             now;
	gdouble                      sum = 0.0;
	gdouble                      worst = 0.0;
	guint                        i;
	const guint                  n = 1200;

	for (i = 0; i < 400; i++)
		dig (ground, -6.0 + (i % 100) * 0.12, (i / 100) * 1.7 - 3.0, 0.12, 0.08);
	lrg_ground_renderer_set_field (renderer, 0.0, 0.0, 12.0, 12.0);
	lrg_ground_set_weather_budget (ground, 192);
	lrg_ground_weather_init (&now);
	now.rain = 30.0 / 3.6e6;
	for (i = 0; i < n + 60; i++)
	{
		gint64 began;

		(void) lrg_ground_weather_step (ground, &now, 1.0);
		began = worked ();
		(void) update (renderer);
		if (i >= 60)
		{
			const gdouble took = (gdouble) (worked () - began) * 1e-3;

			sum += took;
			worst = MAX (worst, took);
		}
	}
	g_test_message ("rain on %u tiles with ruts, 60 times as fast: %.3f ms a picture to send, %.2f at worst", lrg_ground_get_n_tiles (ground), sum / n, worst);
	g_assert_cmpfloat (sum / n, <, 5.0);
}

/* The text for telephones: their dialect is what a desktop's driver reads too. */
static void
test_draw_es (void)
{
	g_autoptr(LrgGround)         ground = NULL;
	g_autoptr(LrgGroundRenderer) renderer = NULL;
	g_autoptr(LrgGroundSpray)    spray = NULL;

	if (!have_window)
	{
		g_test_skip ("no window");
		return;
	}
	ground = make_sky (NULL);
	weather (ground, 10.0, 10.0, 0.0, 1);
	renderer = lrg_ground_renderer_new (ground);
	spray = lrg_ground_spray_new (renderer);
	lrg_glsl_set_dialect (LRG_GLSL_DIALECT_GLSL_ES_300);
	g_assert_true (lrg_prewarmable_prewarm (LRG_PREWARMABLE (renderer)));
	g_assert_true (lrg_prewarmable_prewarm (LRG_PREWARMABLE (spray)));
	lrg_glsl_set_dialect (LRG_GLSL_DIALECT_AUTO);
	lrg_ground_spray_release_gpu (spray);
	lrg_ground_renderer_release_gpu (renderer);
}

/* A driver with 16 units for textures. */
static void
test_draw_few_units (void)
{
	if (g_test_subprocess ())
	{
		test_draw_field ();
		test_draw_weather ();
		return;
	}
	if (!have_window)
	{
		g_test_skip ("no window");
		return;
	}
	g_setenv ("LRG_GPU_TEXTURE_UNITS", "16", TRUE);
	g_test_trap_subprocess (NULL, 0, G_TEST_SUBPROCESS_DEFAULT);
	g_unsetenv ("LRG_GPU_TEXTURE_UNITS");
	g_test_trap_assert_passed ();
}

/* How long it takes with the chip.  Only told. */
static void
test_draw_cost (void)
{
	g_autoptr(LrgGround)         ground = NULL;
	g_autoptr(LrgGroundRenderer) renderer = NULL;
	Stage                        stage;
	RenderTexture2D              canvas;
	gdouble                      sent = 0.0;
	gdouble                      busy = 0.0;
	gdouble                      drawn = 0.0;
	guint                        i;
	const guint                  n = 100;

	if (!have_window)
	{
		g_test_skip ("no window");
		return;
	}
	stage_open (&stage);
	canvas = LoadRenderTexture (1920, 1080);
	ground = make_ground (NULL);
	renderer = lrg_ground_renderer_new (ground);
	lrg_ground_renderer_set_budget (renderer, 4096);
	lrg_ground_renderer_set_field (renderer, 0.0, 0.0, 24.0, 24.0);
	for (i = 0; i < n + 10; i++)
	{
		const Vector3 at = stage.camera.position;
		const gdouble eye[3] = { (gdouble) at.x, (gdouble) at.y, (gdouble) at.z };
		guint         w;
		gint64        began;
		gint64        middle_time;
		gint64        before;

		for (w = 0; w < 4; w++)
			(void) lrg_ground_dig (ground, 0.02 * i + (w / 2) * 2.6, (w % 2) * 1.5, 0.12, -0.05, NULL);
		began = g_get_monotonic_time ();
		before = worked ();
		(void) lrg_ground_renderer_update (renderer, stage.lights, eye);
		before = worked () - before;
		middle_time = g_get_monotonic_time ();
		(void) lrg_light_set_apply (stage.lights, eye[0], eye[1], eye[2]);
		BeginTextureMode (canvas);
		ClearBackground (MAGENTA);
		BeginMode3D (stage.camera);
		(void) lrg_ground_renderer_draw (renderer, stage.lights);
		EndMode3D ();
		EndTextureMode ();
		{
			/* waits until all of it is there */
			void (*finish) (void) = (void (*) (void)) rlGetProcAddress ("glFinish");

			finish ();
		}
		if (i >= 10)
		{
			busy += (gdouble) before * 1e-3;
			sent += (gdouble) (middle_time - began) * 1e-3;
			drawn += (gdouble) (g_get_monotonic_time () - middle_time) * 1e-3;
		}
	}
	g_test_message ("four wheels: %.3f ms to send (%.3f ms of work); 1920 by 1080 full of ground: %.3f ms to draw, with waiting for it", sent / n, busy / n, drawn / n);
	UnloadRenderTexture (canvas);
	lrg_ground_renderer_release_gpu (renderer);
	stage_close (&stage);
}

int
main (int    argc,
      char **argv)
{
	g_autoptr(GrlWindow) window = NULL;
	int                  result;

	g_test_init (&argc, &argv, NULL);
	if (g_getenv ("DISPLAY") != NULL || grl_window_set_offscreen (TRUE))
	{
		SetTraceLogLevel (LOG_WARNING);
		if (!grl_window_set_offscreen (TRUE))
			SetConfigFlags (FLAG_WINDOW_HIDDEN);
		window = grl_window_new (320, 180, "test-ground-render");
		have_window = grl_window_is_ready (window);
	}
	g_test_add_func ("/ground/render/nothing", test_nothing);
	g_test_add_func ("/ground/render/edges", test_edges);
	g_test_add_func ("/ground/render/border", test_border);
	g_test_add_func ("/ground/render/revisions", test_revisions);
	g_test_add_func ("/ground/render/budget", test_budget);
	g_test_add_func ("/ground/render/reset", test_reset);
	g_test_add_func ("/ground/render/field", test_field);
	g_test_add_func ("/ground/render/field/edge", test_field_edge);
	g_test_add_func ("/ground/render/prints", test_prints);
	g_test_add_func ("/ground/render/looks", test_looks);
	g_test_add_func ("/ground/render/only-looks", test_only_looks);
	g_test_add_func ("/ground/render/spray", test_spray);
	g_test_add_func ("/ground/render/tread-type", test_tread_type);
	g_test_add_func ("/ground/render/cost", test_cost);
	g_test_add_func ("/ground/render/weather", test_weather);
	g_test_add_func ("/ground/render/weather-cost", test_weather_cost);
	g_test_add_func ("/ground/render/draw/field", test_draw_field);
	g_test_add_func ("/ground/render/draw/film", test_draw_film);
	g_test_add_func ("/ground/render/draw/pieces", test_draw_pieces);
	g_test_add_func ("/ground/render/draw/cut", test_draw_cut);
	g_test_add_func ("/ground/render/draw/origin", test_draw_origin);
	g_test_add_func ("/ground/render/draw/print", test_draw_print);
	g_test_add_func ("/ground/render/draw/shadow", test_draw_shadow);
	g_test_add_func ("/ground/render/draw/spray", test_draw_spray);
	g_test_add_func ("/ground/render/draw/weather", test_draw_weather);
	g_test_add_func ("/ground/render/draw/es", test_draw_es);
	g_test_add_func ("/ground/render/draw/few-units", test_draw_few_units);
	g_test_add_func ("/ground/render/draw/cost", test_draw_cost);
	result = g_test_run ();
	return result;
}
