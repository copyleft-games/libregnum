/* test-ground-shape.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgGroundShape: what each brush does, that shaped ground is nature for resets, books and
 * states, its file to the bit, damaged files, and `shaped` of ground3d.
 */

#include <glib/gstdio.h>
#include <libregnum.h>
#include <math.h>
#include <string.h>

typedef struct
{
	gdouble deep;           /* m of loam */
	gdouble slope;
	gdouble raised;         /* m that all of it was raised by */
} Place;

static void
cover (gdouble         x,
       gdouble         z,
       LrgGroundCover *out,
       gpointer        user_data)
{
	const Place *place = user_data;

	out->surface = (gfloat) (place->raised + place->slope * x);
	/* rock from 20 m on */
	out->n_layers = x < 20.0 && place->deep > 0.0 ? 1u : 0u;
	out->soils[0] = LRG_GROUND_SOIL_LOAM;
	out->thickness[0] = place->deep;
}

static LrgGround *
make (gdouble  cell,
      Place   *place)
{
	LrgGround *ground = lrg_ground_new (cell);
	guint      i;

	for (i = LRG_GROUND_SOIL_SAND; i <= LRG_GROUND_SOIL_SNOW; i++)
	{
		LrgGroundSoil soil;

		lrg_ground_soil_init (&soil, i);
		g_assert_true (lrg_ground_add_soil (ground, &soil, NULL, NULL));
	}
	lrg_ground_set_cover_func (ground, cover, place, NULL);
	return ground;
}

static GBytes *
state_of (LrgGround *ground)
{
	g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new ();

	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (ground), buffer);
	return lrg_state_buffer_to_bytes (buffer);
}

static void
assert_same (LrgGround *a,
             LrgGround *b)
{
	gint i;
	gint k;

	for (k = -60; k <= 60; k++)
		for (i = -60; i <= 60; i++)
		{
			LrgGroundLayer x[LRG_GROUND_LAYERS];
			LrgGroundLayer y[LRG_GROUND_LAYERS];
			const gdouble  at[2] = { 0.1 * i, 0.1 * k };
			const guint    n = lrg_ground_get_layers (a, at[0], at[1], x);

			g_assert_cmpuint (n, ==, lrg_ground_get_layers (b, at[0], at[1], y));
			g_assert_cmpmem (x, n * sizeof *x, y, n * sizeof *y);
			g_assert_cmpfloat (lrg_ground_get_height (a, at[0], at[1]), ==, lrg_ground_get_height (b, at[0], at[1]));
			g_assert_cmpfloat (lrg_ground_get_floor (a, at[0], at[1]), ==, lrg_ground_get_floor (b, at[0], at[1]));
		}
}

/* All tools, one after another */
static void
shape_some (LrgGround *ground)
{
	LrgGroundBrush brush;
	guint          i;

	lrg_ground_brush_init (&brush);
	for (i = 0; i < 12u; i++)
		g_assert_cmpuint (lrg_ground_dab (ground, &brush, -3.0 + 0.2 * i, -2.0), >, 0);
	brush.mode = LRG_GROUND_BRUSH_DIG;
	brush.depth = 0.3;
	g_assert_cmpuint (lrg_ground_dab (ground, &brush, 2.0, 2.0), >, 0);
	brush.mode = LRG_GROUND_BRUSH_PAINT;
	brush.soil = LRG_GROUND_SOIL_MUD;
	brush.depth = 0.15;
	g_assert_cmpuint (lrg_ground_dab (ground, &brush, 2.2, -2.0), >, 0);
	brush.mode = LRG_GROUND_BRUSH_POUR;
	brush.soil = LRG_GROUND_SOIL_SNOW;
	g_assert_cmpuint (lrg_ground_dab (ground, &brush, -2.0, 2.4), >, 0);
	brush.mode = LRG_GROUND_BRUSH_FLATTEN;
	brush.height = -0.05;
	g_assert_cmpuint (lrg_ground_dab (ground, &brush, 0.0, 0.0), >, 0);
	brush.mode = LRG_GROUND_BRUSH_SMOOTH;
	g_assert_cmpuint (lrg_ground_dab (ground, &brush, 1.6, 1.8), >, 0);
	g_assert_true (lrg_ground_balances (ground));
}

static LrgGroundShape *
keep (LrgGround *ground)
{
	g_autoptr(GError) error = NULL;
	LrgGroundShape   *shape = lrg_ground_shape_new_from_ground (ground, &error);

	g_assert_no_error (error);
	g_assert_nonnull (shape);
	return shape;
}

static gdouble
weigh (LrgGround *ground,
       guint      soil)
{
	LrgGroundLedger books;

	g_assert_true (lrg_ground_get_ledger (ground, soil, &books));
	return books.present;
}

/* ==== the brush ==== */

static void
test_raise (void)
{
	Place                place = { 0.5, 0.0, 0.0 };
	g_autoptr(LrgGround) ground = make (0.1, &place);
	LrgGroundBrush       brush;
	LrgGroundLayer       layers[LRG_GROUND_LAYERS];
	LrgGroundLedger      books;

	g_assert_true (G_TYPE_IS_ENUM (LRG_TYPE_GROUND_BRUSH_MODE));
	lrg_ground_brush_init (&brush);
	brush.strength = 1.0;
	g_assert_cmpuint (lrg_ground_dab (ground, &brush, 0.0, 0.0), >, 250);
	/* all of it in the middle, nothing at the rim, and as firm as what is there */
	g_assert_cmpfloat_with_epsilon (lrg_ground_get_height (ground, 0.0, 0.0), 0.1, 1e-6);
	g_assert_cmpfloat (lrg_ground_get_height (ground, 0.6, 0.0), <, 0.08);
	g_assert_cmpfloat (lrg_ground_get_height (ground, 1.0, 0.0), ==, 0.0);
	g_assert_cmpuint (lrg_ground_get_layers (ground, 0.0, 0.0, layers), ==, 1);
	g_assert_cmpfloat_with_epsilon (layers[0].density, 1500.0, 0.1);
	/* another soil is another layer */
	brush.soil = LRG_GROUND_SOIL_CLAY;
	lrg_ground_dab (ground, &brush, 0.0, 0.0);
	g_assert_cmpuint (lrg_ground_get_layers (ground, 0.0, 0.0, layers), ==, 2);
	g_assert_cmpuint (layers[1].soil, ==, LRG_GROUND_SOIL_CLAY);
	g_assert_cmpfloat_with_epsilon (layers[1].density, 1750.0, 0.1);
	g_assert_true (lrg_ground_get_ledger (ground, LRG_GROUND_SOIL_CLAY, &books));
	g_assert_cmpfloat (books.added, >, 0.0);
	g_assert_cmpfloat (books.added, ==, books.present);
	g_assert_true (lrg_ground_balances (ground));
	/* only where it may */
	brush.low[0] = brush.low[1] = 3.0;
	brush.high[0] = brush.high[1] = 4.0;
	g_assert_cmpuint (lrg_ground_dab (ground, &brush, 0.0, 0.0), ==, 0);
	g_assert_cmpuint (lrg_ground_dab (ground, &brush, 2.8, 3.5), >, 0);
	g_assert_cmpuint (lrg_ground_get_layers (ground, 2.9, 3.5, layers), ==, 1);
	g_assert_cmpuint (lrg_ground_get_layers (ground, 3.0, 3.5, layers), ==, 2);
	/* and what makes no sense does nothing */
	brush.soil = 200;
	g_assert_cmpuint (lrg_ground_dab (ground, &brush, 3.5, 3.5), ==, 0);
	lrg_ground_brush_init (&brush);
	g_assert_cmpuint (lrg_ground_dab (ground, &brush, NAN, 0.0), ==, 0);
	brush.strength = 0.0;
	g_assert_cmpuint (lrg_ground_dab (ground, &brush, 0.0, 0.0), ==, 0);
}

static void
test_dig_pour (void)
{
	Place                place = { 0.5, 0.0, 0.0 };
	g_autoptr(LrgGround) ground = make (0.1, &place);
	LrgGroundBrush       brush;
	const gdouble        kg = 0.3 * 0.5 * G_PI * 100.0;
	guint                i;

	lrg_ground_brush_init (&brush);
	brush.mode = LRG_GROUND_BRUSH_DIG;
	brush.strength = 1.0;
	brush.depth = 0.2;
	g_assert_cmpuint (lrg_ground_dab (ground, &brush, 0.0, 0.0), >, 0);
	g_assert_cmpfloat_with_epsilon (lrg_ground_get_height (ground, 0.0, 0.0), -0.2, 1e-4);
	/* never into the firm floor, and there is an end */
	for (i = 0; i < 10u; i++)
		lrg_ground_dab (ground, &brush, 0.0, 0.0);
	g_assert_cmpfloat_with_epsilon (lrg_ground_get_height (ground, 0.0, 0.0), -0.5, 1e-6);
	brush.radius = 0.2;
	g_assert_cmpuint (lrg_ground_dab (ground, &brush, 0.0, 0.0), ==, 0);
	/* the place of a cap of the radius and half as high: loose snow */
	brush.mode = LRG_GROUND_BRUSH_POUR;
	brush.radius = 1.0;
	brush.depth = 0.3;
	brush.soil = LRG_GROUND_SOIL_SNOW;
	g_assert_cmpuint (lrg_ground_dab (ground, &brush, 5.0, 0.0), >, 0);
	g_assert_cmpfloat_with_epsilon (weigh (ground, LRG_GROUND_SOIL_SNOW), kg, 1e-3);
	g_assert_true (lrg_ground_balances (ground));
}

static void
test_flatten (void)
{
	Place                place = { 0.5, 0.0, 0.0 };
	g_autoptr(LrgGround) ground = make (0.1, &place);
	LrgGroundBrush       brush;
	LrgGroundLayer       layers[LRG_GROUND_LAYERS];
	gdouble              all;
	guint                i;

	/* pressed a little: nothing goes, it is denser, and it has borne something */
	lrg_ground_brush_init (&brush);
	brush.mode = LRG_GROUND_BRUSH_FLATTEN;
	brush.strength = 1.0;
	brush.height = -0.05;
	lrg_ground_pour (ground, 3.0, 3.0, 0.1, LRG_GROUND_SOIL_LOAM, 1.0);
	lrg_ground_dig (ground, 0.0, 0.0, 0.1, -0.2, NULL);
	all = weigh (ground, LRG_GROUND_SOIL_LOAM);
	lrg_ground_dab (ground, &brush, -0.5, 0.0);
	for (i = 0; i < 6u; i++)
		lrg_ground_dab (ground, &brush, 0.0, 0.0);
	g_assert_cmpfloat_with_epsilon (lrg_ground_get_height (ground, 0.5, 0.0), -0.05, 2e-4);
	/* the hole is filled up to there */
	g_assert_cmpfloat_with_epsilon (lrg_ground_get_height (ground, 0.0, 0.0), -0.05, 2e-4);
	g_assert_cmpuint (lrg_ground_get_layers (ground, 0.5, 0.0, layers), ==, 1);
	g_assert_cmpfloat_with_epsilon (layers[0].density, 1500.0 * 0.5 / 0.45, 1.0);
	g_assert_cmpfloat (layers[0].borne, >, 1e4);
	g_assert_cmpfloat (weigh (ground, LRG_GROUND_SOIL_LOAM), >, all);
	/* what presses less than it has borne does not sink */
	g_assert_cmpfloat (lrg_ground_press (ground, 0.5, 0.0, 0.2, 0.2, 0.0, 0.16 * 0.5 * layers[0].borne), ==, 0.0);
	/* far: no tighter than it can be, the rest is taken */
	brush.height = -0.4;
	all = weigh (ground, LRG_GROUND_SOIL_LOAM);
	for (i = 0; i < 4u; i++)
		lrg_ground_dab (ground, &brush, 0.0, 0.0);
	g_assert_cmpfloat_with_epsilon (lrg_ground_get_height (ground, 0.3, 0.0), -0.4, 2e-4);
	lrg_ground_get_layers (ground, 0.3, 0.0, layers);
	g_assert_cmpfloat_with_epsilon (layers[0].density, 1900.0, 1.0);
	g_assert_cmpfloat (weigh (ground, LRG_GROUND_SOIL_LOAM), <, all);
	g_assert_true (lrg_ground_balances (ground));
	/* on rock it lays its own */
	brush.height = 0.1;
	brush.soil = LRG_GROUND_SOIL_GRAVEL;
	g_assert_cmpuint (lrg_ground_dab (ground, &brush, 25.0, 0.0), >, 0);
	g_assert_cmpuint (lrg_ground_get_layers (ground, 25.0, 0.0, layers), ==, 1);
	g_assert_cmpuint (layers[0].soil, ==, LRG_GROUND_SOIL_GRAVEL);
}

static void
test_smooth (void)
{
	Place                place = { 0.8, 0.0, 0.0 };
	g_autoptr(LrgGround) ground = make (0.1, &place);
	LrgGroundBrush       brush;
	gdouble              was = 0.0;
	gdouble              is = 0.0;
	guint                i;
	gint                 k;

	lrg_ground_dig (ground, 0.0, 0.0, 0.35, -0.4, NULL);
	for (k = -10; k < 10; k++)
		was = MAX (was, fabs (lrg_ground_get_height (ground, 0.1 * k, 0.0) - lrg_ground_get_height (ground, 0.1 * k + 0.1, 0.0)));
	lrg_ground_brush_init (&brush);
	brush.mode = LRG_GROUND_BRUSH_SMOOTH;
	brush.radius = 1.5;
	brush.strength = 1.0;
	for (i = 0; i < 5u; i++)
		g_assert_cmpuint (lrg_ground_dab (ground, &brush, 0.0, 0.0), >, 0);
	for (k = -10; k < 10; k++)
		is = MAX (is, fabs (lrg_ground_get_height (ground, 0.1 * k, 0.0) - lrg_ground_get_height (ground, 0.1 * k + 0.1, 0.0)));
	g_assert_cmpfloat (is, <, 0.25 * was);
	g_assert_true (lrg_ground_balances (ground));
	/* even ground stays, to the bit */
	g_assert_cmpuint (lrg_ground_dab (ground, &brush, 8.0, 8.0), ==, 0);
}

static void
test_paint (void)
{
	Place                place = { 0.5, 0.0, 0.0 };
	g_autoptr(LrgGround) ground = make (0.1, &place);
	LrgGroundBrush       brush;
	LrgGroundLayer       layers[LRG_GROUND_LAYERS];
	guint                i;

	lrg_ground_brush_init (&brush);
	brush.mode = LRG_GROUND_BRUSH_PAINT;
	brush.strength = 1.0;
	brush.soil = LRG_GROUND_SOIL_MUD;
	brush.depth = 0.2;
	g_assert_cmpuint (lrg_ground_dab (ground, &brush, 0.0, 0.0), >, 0);
	g_assert_cmpfloat_with_epsilon (lrg_ground_get_height (ground, 0.0, 0.0), 0.0, 1e-6);
	g_assert_cmpuint (lrg_ground_get_layers (ground, 0.0, 0.0, layers), ==, 2);
	g_assert_cmpuint (layers[1].soil, ==, LRG_GROUND_SOIL_MUD);
	g_assert_cmpfloat_with_epsilon (layers[1].thickness, 0.2, 1e-6);
	g_assert_cmpfloat_with_epsilon (layers[0].thickness, 0.3, 1e-6);
	/* painted already */
	g_assert_cmpuint (lrg_ground_dab (ground, &brush, 0.0, 0.0), ==, 0);
	/* a deeper coat goes on from there, and one deeper than it is takes all of it */
	brush.depth = 2.0;
	lrg_ground_dab (ground, &brush, 0.0, 0.0);
	g_assert_cmpuint (lrg_ground_get_layers (ground, 0.0, 0.0, layers), ==, 1);
	g_assert_cmpfloat_with_epsilon (layers[0].thickness, 0.5, 1e-6);
	/* six soils on each other: there are four layers, and the height stays */
	for (i = LRG_GROUND_SOIL_SAND; i <= LRG_GROUND_SOIL_SNOW; i++)
	{
		brush.soil = i;
		brush.depth = 0.3 - 0.04 * i;
		lrg_ground_dab (ground, &brush, 0.0, 0.0);
		g_assert_cmpfloat_with_epsilon (lrg_ground_get_height (ground, 0.0, 0.0), 0.0, 1e-5);
		g_assert_cmpuint (lrg_ground_get_layers (ground, 0.0, 0.0, layers), <=, LRG_GROUND_LAYERS);
	}
	g_assert_cmpuint (layers[lrg_ground_get_layers (ground, 0.0, 0.0, layers) - 1u].soil, ==, LRG_GROUND_SOIL_SNOW);
	g_assert_true (lrg_ground_balances (ground));
}

/* ==== shapes ==== */

/* What was shaped is nature: the same ground to the bit, that begins with it. */
static void
test_nature (void)
{
	Place                     place = { 0.5, 0.0, 0.0 };
	g_autoptr(LrgGround)      hand = make (0.1, &place);
	g_autoptr(LrgGround)      ground = make (0.1, &place);
	g_autoptr(LrgGround)      plain = make (0.1, &place);
	g_autoptr(LrgGroundShape) shape = NULL;
	g_autoptr(LrgGroundShape) again = NULL;
	g_autoptr(GBytes)         a = NULL;
	g_autoptr(GBytes)         b = NULL;
	g_autoptr(GError)         error = NULL;
	LrgGroundLedger           books;
	gdouble                   e[4];

	shape_some (hand);
	shape = keep (hand);
	g_assert_cmpuint (lrg_ground_shape_get_n_columns (shape), >, 1000);
	g_assert_cmpfloat (lrg_ground_shape_get_cell (shape), ==, 0.1);
	g_assert_true (lrg_ground_shape_get_extent (shape, &e[0], &e[1], &e[2], &e[3]));
	g_assert_cmpfloat (e[0], <, -3.0);
	g_assert_cmpfloat (e[2], >, 2.5);
	g_assert_cmpfloat (e[1], <, -2.0);
	g_assert_cmpfloat (e[3], >, 2.0);
	g_assert_null (lrg_ground_get_shape (ground));
	g_assert_true (lrg_ground_set_shape (ground, shape, &error));
	g_assert_no_error (error);
	g_assert_true (lrg_ground_get_shape (ground) == shape);
	assert_same (hand, ground);
	/* looking at it makes nothing */
	g_assert_cmpuint (lrg_ground_get_n_tiles (ground), ==, 0);

	/* play, and a reset goes back to it, not to the flat ground */
	lrg_ground_press (ground, 2.0, 2.0, 0.3, 0.2, 0.0, 9000.0);
	lrg_ground_dig (ground, -2.0, -2.0, 0.6, -0.3, NULL);
	g_assert_true (lrg_ground_balances (ground));
	g_assert_true (lrg_ground_get_ledger (ground, LRG_GROUND_SOIL_LOAM, &books));
	g_assert_cmpfloat (books.natural, >, 0.0);
	g_assert_cmpfloat (books.added, ==, 0.0);
	lrg_ground_reset (ground, 0.0, 0.0, 1.95, 10.0);
	g_assert_true (lrg_ground_balances (ground));
	lrg_ground_reset (ground, 0.0, 0.0, 20.0, 20.0);
	g_assert_cmpuint (lrg_ground_get_n_tiles (ground), ==, 0);
	g_assert_true (lrg_ground_balances (ground));
	assert_same (hand, ground);
	lrg_ground_dig (ground, -2.0, -2.0, 0.6, -0.3, NULL);
	lrg_ground_clear (ground);
	assert_same (hand, ground);

	/* nothing done: the same shape */
	again = keep (ground);
	a = lrg_ground_shape_to_bytes (shape);
	b = lrg_ground_shape_to_bytes (again);
	g_assert_true (g_bytes_equal (a, b));
	/* and without it the ground is as ever, to the bit */
	g_assert_true (lrg_ground_set_shape (ground, NULL, &error));
	lrg_ground_dig (ground, 0.0, 0.0, 0.6, -0.3, NULL);
	lrg_ground_dig (plain, 0.0, 0.0, 0.6, -0.3, NULL);
	g_clear_pointer (&a, g_bytes_unref);
	g_clear_pointer (&b, g_bytes_unref);
	a = state_of (ground);
	b = state_of (plain);
	g_assert_true (g_bytes_equal (a, b));
}

/* One shape on another, and that the last tool takes all of them away */
static void
test_more (void)
{
	Place                     place = { 0.5, 0.05, 0.0 };
	g_autoptr(LrgGround)      ground = make (0.1, &place);
	g_autoptr(LrgGround)      plain = make (0.1, &place);
	g_autoptr(LrgGroundShape) first = NULL;
	g_autoptr(LrgGroundShape) second = NULL;
	g_autoptr(LrgGroundShape) none = NULL;
	LrgGroundBrush            brush;
	gdouble                   kept;
	guint                     i;

	shape_some (ground);
	first = keep (ground);
	g_assert_true (lrg_ground_set_shape (ground, first, NULL));
	kept = lrg_ground_get_height (ground, 2.0, 2.0);
	lrg_ground_brush_init (&brush);
	brush.soil = LRG_GROUND_SOIL_SAND;
	lrg_ground_dab (ground, &brush, 5.0, -5.0);
	lrg_ground_dab (ground, &brush, -2.0, -2.0);
	second = keep (ground);
	g_assert_cmpuint (lrg_ground_shape_get_n_columns (second), >, lrg_ground_shape_get_n_columns (first));
	g_assert_true (lrg_ground_set_shape (ground, second, NULL));
	g_assert_cmpfloat (lrg_ground_get_height (ground, 2.0, 2.0), ==, kept);
	g_assert_cmpfloat (lrg_ground_get_height (ground, 5.0, -5.0), >, 0.29);
	/* the first one is as it was */
	g_assert_true (lrg_ground_set_shape (ground, first, NULL));
	g_assert_cmpfloat (lrg_ground_get_height (ground, 5.0, -5.0), <, 0.26);

	brush.mode = LRG_GROUND_BRUSH_RESTORE;
	brush.radius = 12.0;
	for (i = 0; i < 2u; i++)
		lrg_ground_dab (ground, &brush, 0.0, 0.0);
	g_assert_true (lrg_ground_balances (ground));
	assert_same (ground, plain);
	none = keep (ground);
	g_assert_cmpuint (lrg_ground_shape_get_n_columns (none), ==, 0);
	g_assert_false (lrg_ground_shape_get_extent (none, NULL, NULL, NULL, NULL));
}

/* Where the terrain is raised later the shape goes along, and the depth round it is its own */
static void
test_moved (void)
{
	Place                     place = { 0.5, 0.0, 0.0 };
	Place                     high = { 0.25, 0.0, 3.0 };
	g_autoptr(LrgGround)      hand = make (0.1, &place);
	g_autoptr(LrgGround)      ground = make (0.1, &high);
	g_autoptr(LrgGroundShape) shape = NULL;

	shape_some (hand);
	shape = keep (hand);
	g_assert_true (lrg_ground_set_shape (ground, shape, NULL));
	g_assert_cmpfloat_with_epsilon (lrg_ground_get_height (ground, 2.0, 2.0), 3.0 + lrg_ground_get_height (hand, 2.0, 2.0), 1e-5);
	g_assert_cmpfloat_with_epsilon (lrg_ground_get_floor (ground, 2.0, 2.0), 2.5, 1e-5);
	g_assert_cmpfloat_with_epsilon (lrg_ground_get_floor (ground, 8.0, 8.0), 2.75, 1e-5);
}

static void
test_file (void)
{
	Place                     place = { 0.5, 0.03, 0.0 };
	g_autoptr(LrgGround)      hand = make (0.1, &place);
	g_autoptr(LrgGround)      ground = make (0.1, &place);
	g_autoptr(LrgGround)      coarse = make (0.2, &place);
	g_autoptr(LrgGround)      poor = lrg_ground_new (0.1);
	g_autoptr(LrgGroundShape) shape = NULL;
	g_autoptr(LrgGroundShape) back = NULL;
	g_autoptr(GBytes)         bytes = NULL;
	g_autoptr(GBytes)         twice = NULL;
	g_autoptr(GError)         error = NULL;
	g_autofree gchar         *dir = g_dir_make_tmp ("lrg-ground-shape-XXXXXX", &error);
	g_autofree gchar         *path = g_build_filename (dir, "yard.rground", NULL);
	const guint8             *data;
	gsize                     size;
	gsize                     i;
	const gsize               every = g_getenv ("LRG_TEST_MEMCHECK") != NULL ? 997u : 1u;

	shape_some (hand);
	shape = keep (hand);
	g_assert_true (lrg_ground_shape_save_to_file (shape, path, &error));
	g_assert_no_error (error);
	back = lrg_ground_shape_new_from_file (path, &error);
	g_assert_no_error (error);
	bytes = lrg_ground_shape_to_bytes (shape);
	twice = lrg_ground_shape_to_bytes (back);
	g_assert_true (g_bytes_equal (bytes, twice));
	g_assert_true (lrg_ground_set_shape (ground, back, &error));
	assert_same (hand, ground);

	/* cells of another size, fewer soils: refused, and the ground stays as it is */
	g_assert_false (lrg_ground_set_shape (coarse, back, &error));
	g_assert_error (error, LRG_GROUND_ERROR, LRG_GROUND_ERROR_STATE);
	g_clear_error (&error);
	g_assert_null (lrg_ground_get_shape (coarse));
	g_assert_false (lrg_ground_set_shape (poor, back, &error));
	g_assert_error (error, LRG_GROUND_ERROR, LRG_GROUND_ERROR_STATE);
	g_clear_error (&error);

	/* no bit of it may be wrong, and nothing may be missing or too much */
	data = g_bytes_get_data (bytes, &size);
	for (i = 0; i < size; i += i < 64u ? 1u : every)
	{
		g_autofree guint8        *bad = g_memdup2 (data, size);
		g_autoptr(GBytes)         wrong = NULL;
		g_autoptr(LrgGroundShape) none = NULL;

		bad[i] ^= (guint8) (1u << (i % 8u));
		wrong = g_bytes_new (bad, size);
		none = lrg_ground_shape_new_from_bytes (wrong, &error);
		g_assert_null (none);
		g_assert_nonnull (error);
		g_clear_error (&error);
	}
	for (i = 0; i < size; i += i < 40u ? 1u : 97u)
	{
		g_autoptr(GBytes) part = g_bytes_new (data, i);

		g_assert_null (lrg_ground_shape_new_from_bytes (part, &error));
		g_assert_nonnull (error);
		g_clear_error (&error);
	}
	{
		g_autofree guint8 *more = g_malloc0 (size + 1u);
		g_autoptr(GBytes)  longer = NULL;

		memcpy (more, data, size);
		longer = g_bytes_new (more, size + 1u);
		g_assert_null (lrg_ground_shape_new_from_bytes (longer, &error));
		g_assert_nonnull (error);
		g_clear_error (&error);
	}
	g_assert_null (lrg_ground_shape_new_from_file ("/nowhere/at/all.rground", &error));
	g_assert_error (error, G_FILE_ERROR, G_FILE_ERROR_NOENT);
	(void) g_unlink (path);
	(void) g_rmdir (dir);
}

/* A sum that is right says nothing of what is in it: whoever writes such a file can do so. */
static void
test_hostile (void)
{
	Place                     place = { 0.5, 0.0, 0.0 };
	g_autoptr(LrgGround)      hand = make (0.1, &place);
	g_autoptr(LrgGroundShape) shape = NULL;
	g_autoptr(GRand)          random = g_rand_new_with_seed (11);
	g_autoptr(GBytes)         bytes = NULL;
	const guint8             *data;
	gsize                     size;
	guint                     i;
	guint                     taken = 0;

	lrg_ground_dig (hand, 0.0, 0.0, 0.5, -0.2, NULL);
	shape = keep (hand);
	bytes = lrg_ground_shape_to_bytes (shape);
	data = g_bytes_get_data (bytes, &size);
	for (i = 0; i < 3000u; i++)
	{
		g_autofree guint8        *bad = g_memdup2 (data, size);
		g_autoptr(LrgStateBuffer) rest = NULL;
		g_autoptr(GBytes)         whole = NULL;
		g_autoptr(GBytes)         part = NULL;
		g_autoptr(LrgGroundShape) got = NULL;
		guint64                   sum;

		bad[g_rand_int_range (random, 16, (gint) size)] = (guint8) g_rand_int_range (random, 0, 256);
		part = g_bytes_new (bad + 16, size - 16u);
		rest = lrg_state_buffer_new_from_bytes (part);
		sum = GUINT64_TO_LE (lrg_state_buffer_checksum (rest));
		memcpy (bad + 8, &sum, sizeof sum);
		whole = g_bytes_new (bad, size);
		got = lrg_ground_shape_new_from_bytes (whole, NULL);
		if (got != NULL)
		{
			g_autoptr(LrgGround) ground = make (0.1, &place);

			taken++;
			if (lrg_ground_set_shape (ground, got, NULL))
			{
				lrg_ground_dig (ground, 0.0, 0.0, 0.7, -0.3, NULL);
				g_assert_true (lrg_ground_balances (ground));
			}
		}
	}
	g_test_message ("%u of 3000 were still right", taken);
}

/* Saved in a game with a shape: right with the same one, refused with another nature */
static void
test_state (void)
{
	Place                     place = { 0.5, 0.0, 0.0 };
	g_autoptr(LrgGround)      hand = make (0.1, &place);
	g_autoptr(LrgGround)      ground = make (0.1, &place);
	g_autoptr(LrgGround)      copy = make (0.1, &place);
	g_autoptr(LrgGround)      flat = make (0.1, &place);
	g_autoptr(LrgGroundShape) shape = NULL;
	g_autoptr(GBytes)         bytes = NULL;
	g_autoptr(GBytes)         again = NULL;
	g_autoptr(LrgStateBuffer) from = NULL;
	g_autoptr(LrgStateBuffer) other = NULL;
	g_autoptr(GError)         error = NULL;

	shape_some (hand);
	shape = keep (hand);
	g_assert_true (lrg_ground_set_shape (ground, shape, NULL));
	g_assert_true (lrg_ground_set_shape (copy, shape, NULL));
	lrg_ground_press (ground, 2.0, 2.0, 0.3, 0.2, 0.0, 9000.0);
	bytes = state_of (ground);
	from = lrg_state_buffer_new_from_bytes (bytes);
	g_assert_true (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (copy), from, &error));
	g_assert_no_error (error);
	again = state_of (copy);
	g_assert_true (g_bytes_equal (bytes, again));
	lrg_ground_reset (copy, 0.0, 0.0, 20.0, 20.0);
	assert_same (copy, hand);
	other = lrg_state_buffer_new_from_bytes (bytes);
	g_assert_false (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (flat), other, &error));
	g_assert_error (error, LRG_GROUND_ERROR, LRG_GROUND_ERROR_STATE);
}

/* Weather comes to shaped ground as to any; but it is not shaped under weather. */
static void
test_weather (void)
{
	Place                     place = { 0.5, 0.0, 0.0 };
	g_autoptr(LrgGround)      hand = make (0.1, &place);
	g_autoptr(LrgGround)      ground = make (0.1, &place);
	g_autoptr(LrgGroundShape) shape = NULL;
	g_autoptr(GError)         error = NULL;
	LrgGroundWetting          wetting;
	LrgGroundWeather          weather;
	LrgGroundBrush            brush;
	guint                     i;

	shape_some (hand);
	shape = keep (hand);
	for (i = LRG_GROUND_SOIL_SAND; i < LRG_GROUND_SOIL_SNOW; i++)
	{
		lrg_ground_wetting_init (&wetting, i);
		g_assert_true (lrg_ground_set_wetting (ground, i, &wetting, &error));
		g_assert_no_error (error);
	}
	g_assert_true (lrg_ground_set_shape (ground, shape, NULL));
	g_assert_true (lrg_ground_set_snow (ground, LRG_GROUND_SOIL_SNOW, NULL));
	lrg_ground_dig (ground, 2.0, 2.0, 0.6, -0.3, NULL);
	lrg_ground_weather_init (&weather);
	weather.rain = 2.8e-6;
	(void) lrg_ground_weather_step (ground, &weather, 600.0);
	while (lrg_ground_weather_step (ground, &weather, 0.0))
		;
	lrg_ground_dig (ground, -2.0, -2.0, 0.6, -0.3, NULL);
	g_assert_true (lrg_ground_water_balances (ground));
	g_assert_true (lrg_ground_balances (ground));
	lrg_ground_brush_init (&brush);
	g_assert_cmpuint (lrg_ground_dab (ground, &brush, 0.0, 0.0), ==, 0);
	g_assert_null (lrg_ground_shape_new_from_ground (ground, &error));
	g_assert_error (error, LRG_GROUND_ERROR, LRG_GROUND_ERROR_VALUE);
}

/* ==== in a level ==== */

static LrgWorld3D *
open_level (const gchar         *dir,
            const gchar         *shaped,
            LrgGroundComponent **out)
{
	g_autoptr(LrgLevelSerializer) serializer = lrg_level_serializer_new ();
	g_autoptr(GError)             error = NULL;
	g_autofree gchar             *text = g_strdup_printf ("type: level\nname: yard\nnodes:\n  - name: Yard\n    components:\n"
	                                                      "      - {type: ground3d, props: {size-x: 12, size-z: 12, soil: loam, depth: 0.5%s%s, drawn: touched}}\n",
	                                                      shaped != NULL ? ", shaped: " : "", shaped != NULL ? shaped : "");
	g_autoptr(LrgLevel)           level = lrg_level_serializer_load_from_data (serializer, text, -1, &error);
	LrgWorld3D                   *world = lrg_world3d_new ();

	g_assert_no_error (error);
	lrg_world3d_ensure_physics (world);
	g_assert_true (lrg_level_instantiate_3d_with_base_dir (level, world, NULL, dir, &error));
	g_assert_no_error (error);
	*out = LRG_GROUND_COMPONENT (lrg_entity3d_get_component (lrg_world3d_find_by_name (world, "Yard"), LRG_TYPE_GROUND_COMPONENT));
	return world;
}

static gfloat
hit_down (LrgWorld3D *world,
          gfloat      x,
          gfloat      z)
{
	const gfloat      from[3] = { x, 5.0f, z };
	const gfloat      down[3] = { 0.0f, -1.0f, 0.0f };
	LrgRayHit    hit;

	if (!lrg_dynamics_world_raycast (lrg_world3d_get_physics (world), from, down, 10.0f, 0xffffffffu, G_MAXUINT, &hit))
		return NAN;
	return hit.point[1];
}

static void
test_level (void)
{
	g_autoptr(GError)         error = NULL;
	g_autofree gchar         *dir = g_dir_make_tmp ("lrg-ground-level-XXXXXX", &error);
	g_autofree gchar         *path = g_build_filename (dir, "yard.rground", NULL);
	g_autoptr(LrgWorld3D)     world = NULL;
	g_autoptr(LrgWorld3D)     shaped = NULL;
	g_autoptr(LrgWorld3D)     broken = NULL;
	g_autoptr(LrgGroundShape) shape = NULL;
	g_autofree gchar         *named = NULL;
	LrgGroundComponent       *yard;
	LrgGroundBrush            brush;
	gdouble                   high;
	guint                     i;

	world = open_level (dir, NULL, &yard);
	lrg_ground_brush_init (&brush);
	brush.strength = 1.0;
	for (i = 0; i < 5u; i++)
		lrg_ground_dab (lrg_ground_component_get_ground (yard), &brush, 2.0, 1.0);
	shape = keep (lrg_ground_component_get_ground (yard));
	g_assert_true (lrg_ground_shape_save_to_file (shape, path, &error));
	high = lrg_ground_get_height (lrg_ground_component_get_ground (yard), 2.0, 1.0);
	g_assert_cmpfloat_with_epsilon (high, 0.5, 1e-5);

	/* beside its level, and there before the first step: for bodies too */
	shaped = open_level (dir, "yard.rground", &yard);
	g_object_get (yard, "shaped", &named, NULL);
	g_assert_true (g_path_is_absolute (named));
	lrg_world3d_step (shaped, 1.0f / 60.0f);
	g_assert_cmpfloat (lrg_ground_get_height (lrg_ground_component_get_ground (yard), 2.0, 1.0), ==, high);
	g_assert_cmpfloat_with_epsilon (hit_down (shaped, 2.0f, 1.0f), (gfloat) high, 1e-3f);
	lrg_ground_dig (lrg_ground_component_get_ground (yard), 2.0, 1.0, 1.5, -0.2, NULL);
	lrg_world3d_step (shaped, 1.0f / 60.0f);
	g_assert_cmpfloat_with_epsilon (hit_down (shaped, 2.0f, 1.0f), -0.2f, 1e-3f);
	lrg_ground_component_reset (yard);
	lrg_world3d_step (shaped, 1.0f / 60.0f);
	g_assert_cmpfloat (lrg_ground_get_height (lrg_ground_component_get_ground (yard), 2.0, 1.0), ==, high);
	g_assert_cmpfloat_with_epsilon (hit_down (shaped, 2.0f, 1.0f), (gfloat) high, 1e-3f);

	/* a damaged one is said, and the ground is as its component says */
	g_assert_true (g_file_set_contents (path, "LRGSHAPE and then nothing of use", -1, &error));
	broken = open_level (dir, "yard.rground", &yard);
	g_test_expect_message (NULL, G_LOG_LEVEL_WARNING, "*not shaped*damaged*");
	g_assert_cmpfloat (lrg_ground_get_height (lrg_ground_component_get_ground (yard), 2.0, 1.0), ==, 0.0);
	g_test_assert_expected_messages ();
	(void) g_unlink (path);
	(void) g_rmdir (dir);
}

int
main (int    argc,
      char **argv)
{
	g_test_init (&argc, &argv, NULL);
	g_assert_true (lrg_engine_startup (lrg_engine_get_default (), NULL));
	g_test_add_func ("/ground-shape/raise", test_raise);
	g_test_add_func ("/ground-shape/dig-pour", test_dig_pour);
	g_test_add_func ("/ground-shape/flatten", test_flatten);
	g_test_add_func ("/ground-shape/smooth", test_smooth);
	g_test_add_func ("/ground-shape/paint", test_paint);
	g_test_add_func ("/ground-shape/nature", test_nature);
	g_test_add_func ("/ground-shape/more", test_more);
	g_test_add_func ("/ground-shape/moved", test_moved);
	g_test_add_func ("/ground-shape/file", test_file);
	g_test_add_func ("/ground-shape/hostile", test_hostile);
	g_test_add_func ("/ground-shape/state", test_state);
	g_test_add_func ("/ground-shape/weather", test_weather);
	g_test_add_func ("/ground-shape/level", test_level);
	return g_test_run ();
}
