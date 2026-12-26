/* test-condition.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgCondition and its store: that amounts stay, that one step is as good as many,
 * that looking changes nothing, what is forgotten first, saves and other players.
 * "test-condition -m perf" also prints what all of it costs.
 */

#include "lrg-condition-exact.h"
#include "lrg-physics-check.h"

#define WATER 1        /* number of the channel */
#define RUST  2
#define FILM  8

static LrgConditionSurface *
shirt_new (guint side)
{
	return lrg_condition_surface_new_grid (side, side, 0.8, 0.8);
}

static gdouble
total (const LrgCondition *condition,
       guint               channel)
{
	return lrg_condition_get (condition, channel) * lrg_condition_get_area (condition);
}

/* In it and on it. */
static gdouble
all_water (const LrgCondition *thing)
{
	return total (thing, WATER) + total (thing, FILM);
}

/* The amount as the spots have it, not as the record says. */
static gdouble
total_of_spots (const LrgCondition  *condition,
                LrgConditionSurface *surface,
                guint                channel)
{
	gdouble sum = 0.0;
	guint   i;

	for (i = 0; i < lrg_condition_surface_get_n_cells (surface); i++)
	{
		gdouble area;

		g_assert_true (lrg_condition_surface_get_cell (surface, i, NULL, &area));
		sum += area * lrg_condition_get_at (condition, channel, i);
	}
	return sum;
}

/* ==========================================================================
 * Kinds, places, shapes
 * ========================================================================== */

static gdouble
glow_law (gdouble                  value,
          const LrgConditionSpell *spell,
          gpointer                 user_data)
{
	return value * exp (-spell->duration / *(gdouble *) user_data) + spell->extra[0] * 1e-3;
}

static void
test_kinds (void)
{
	g_autoptr(LrgConditionKinds) kinds = lrg_condition_kinds_new ();
	g_autoptr(LrgCondition)      thing = NULL;
	g_autoptr(GError)            error = NULL;
	LrgConditionChannel          own = { "magic", "thaum", 0.0, 10.0, 1.0, 0.01, FALSE, FALSE, LRG_CONDITION_LAW_FADE, 100.0 };
	LrgConditionLayerKind        slime = { "slime", 1e-4, 2.0, 0.1, 0.05, 0.0 };
	LrgConditionTraits           traits;
	gint                         magic;
	gint                         wine;
	gint                         layer;
	guint                        kind;
	guint                        i;
	static const gchar * const   built_in[] = { LRG_CONDITION_TEMPERATURE, LRG_CONDITION_WATER, LRG_CONDITION_RUST, LRG_CONDITION_WEAR,
	                                            LRG_CONDITION_CHAR, LRG_CONDITION_ROT, LRG_CONDITION_DENT, LRG_CONDITION_CRACK };

	for (i = 0; i < G_N_ELEMENTS (built_in); i++)
		g_assert_cmpint (lrg_condition_kinds_find_channel (kinds, built_in[i]), ==, (gint) i);
	g_assert_cmpint (lrg_condition_kinds_find_channel (kinds, "nothing"), ==, -1);
	g_assert_cmpint (lrg_condition_kinds_find_channel (kinds, NULL), ==, -1);
	g_assert_true (g_type_is_a (LRG_TYPE_CONDITION_LAW, G_TYPE_ENUM));

	magic = lrg_condition_kinds_add_channel (kinds, &own, NULL, NULL, NULL, &error);
	g_assert_no_error (error);
	g_assert_cmpint (magic, >, 0);
	g_assert_cmpstr (lrg_condition_kinds_get_channel (kinds, (guint) magic)->unit, ==, "thaum");
	g_assert_null (lrg_condition_kinds_get_channel (kinds, 10000));

	/* nonsense is refused, and says why */
	own.name = "Magic";
	g_assert_cmpint (lrg_condition_kinds_add_channel (kinds, &own, NULL, NULL, NULL, &error), ==, -1);
	g_assert_error (error, LRG_CONDITION_ERROR, LRG_CONDITION_ERROR_INVALID);
	g_clear_error (&error);
	own.name = "other";
	own.precision = 0.0;
	g_assert_cmpint (lrg_condition_kinds_add_channel (kinds, &own, NULL, NULL, NULL, NULL), ==, -1);
	own.precision = 0.01;
	own.initial = NAN;
	g_assert_cmpint (lrg_condition_kinds_add_channel (kinds, &own, NULL, NULL, NULL, NULL), ==, -1);
	own.initial = 1.0;
	own.law = LRG_CONDITION_LAW_CUSTOM;
	g_assert_cmpint (lrg_condition_kinds_add_channel (kinds, &own, NULL, NULL, NULL, NULL), ==, -1);

	/* liquids: wine is not there, blood dries, oil never */
	g_assert_cmpint (lrg_condition_kinds_add_liquid (kinds, "unobtainium", &error), ==, -1);
	g_assert_error (error, LRG_CONDITION_ERROR, LRG_CONDITION_ERROR_INVALID);
	g_clear_error (&error);
	wine = lrg_condition_kinds_add_liquid (kinds, "ethanol", &error);
	g_assert_no_error (error);
	g_assert_cmpfloat (lrg_condition_kinds_get_channel (kinds, (guint) wine)->rate, >, 2.0);
	wine = lrg_condition_kinds_add_liquid (kinds, "oil", &error);
	g_assert_cmpfloat (lrg_condition_kinds_get_channel (kinds, (guint) wine)->rate, ==, 0.0);

	layer = lrg_condition_kinds_add_layer (kinds, &slime, &error);
	g_assert_no_error (error);
	g_assert_cmpint (lrg_condition_kinds_find_layer (kinds, "slime"), ==, layer);
	g_assert_cmpfloat (lrg_condition_kinds_get_layer (kinds, (guint) layer)->moisture, ==, 2.0);
	slime.wash = -1.0;
	g_assert_cmpint (lrg_condition_kinds_add_layer (kinds, &slime, NULL), ==, -1);

	/* what fades is half gone after its time; what a game adds is not kept while it is as at first */
	thing = lrg_condition_new (kinds, 2.0, 0.0);
	g_assert_true (lrg_condition_traits_init (&traits, NULL, (gpointer) "cotton", 4e-4));
	lrg_condition_set (thing, (guint) magic, 5.0);
	lrg_condition_advance (thing, &traits, NULL, 1.0, 100.0, NULL);
	g_assert_cmpfloat_with_epsilon (lrg_condition_get (thing, (guint) magic), 3.0, 1e-9);
	lrg_condition_add_layer (thing, (guint) layer, NULL, 0.0, 0.1, 1.0);
	g_assert_cmpfloat_with_epsilon (lrg_condition_get_layer (thing, 0, -1, &kind, NULL), 0.05, 1e-12);
	g_assert_cmpuint (kind, ==, (guint) layer);

	/* a law of the game's own, with a number of its own in the weather */
	{
		g_autoptr(LrgConditionHistory) history = lrg_condition_history_new (0.0);
		LrgConditionWeather            weather;
		gdouble                        slow = 50.0;
		gint                           glow;

		own.name = "glow";
		own.maximum = 1e9;
		own.initial = 0.0;
		glow = lrg_condition_kinds_add_channel (kinds, &own, glow_law, &slow, NULL, &error);
		g_assert_no_error (error);
		lrg_condition_weather_init (&weather);
		weather.extra[0] = 2.0;
		lrg_condition_history_set (history, 0.0, &weather);
		lrg_condition_advance (thing, &traits, history, 1.0, 200.0, NULL);
		g_assert_cmpfloat_with_epsilon (lrg_condition_get (thing, (guint) glow), 0.2, 1e-6);
	}
}

/* Ten years of weather that changes each ten minutes are 526000 numbers of each kind;
 * a place keeps some hundred pieces, and their sums are right. */
static void
test_history (void)
{
	g_autoptr(LrgConditionHistory)  history = lrg_condition_history_new (0.0);
	const guint                     n = (guint) (2.0 * EXACT_YEAR / EXACT_TICK);
	g_autofree LrgConditionWeather *all = exact_weather (n, 7);
	LrgConditionWeather             back;
	LrgConditionSpell               spell;
	gdouble                         rain = 0.0;
	gdouble                         warm = 0.0;
	guint                           i;

	exact_tell (history, all, 0, n);
	g_test_message ("two years: %u pieces", lrg_condition_history_get_n_spells (history));
	g_assert_cmpuint (lrg_condition_history_get_n_spells (history), <, 250);
	for (i = 0; i < n; i++)
	{
		rain += all[i].rain * EXACT_TICK;
		warm += all[i].temperature / n;
	}
	lrg_condition_history_sum (history, 0.0, n * EXACT_TICK, &spell);
	g_assert_cmpfloat_with_epsilon (spell.duration, n * EXACT_TICK, 1.0);
	g_assert_cmpfloat_with_epsilon (spell.rain, rain, 1e-3 * rain);
	g_assert_cmpfloat_with_epsilon (spell.temperature, warm, 0.05);
	g_assert_cmpfloat (spell.damp_time, >=, spell.rain_time);

	/* a rainy hour of yesterday is still there as such */
	for (i = n - 100; i < n - 1; i++)
	{
		LrgConditionSpell one;

		lrg_condition_history_sum (history, (n - 12) * EXACT_TICK, (n - 6) * EXACT_TICK, &one);
		g_assert_cmpfloat_with_epsilon (one.duration, 6 * EXACT_TICK, 1e-3);
	}
	lrg_condition_history_get_weather (history, &back);
	g_assert_cmpfloat (back.wind, ==, all[n - 1].wind);

	/* a room that stays as it is takes one piece, however often somebody says so */
	{
		g_autoptr(LrgConditionHistory) room = lrg_condition_history_new (0.0);

		lrg_condition_weather_init (&back);
		for (i = 0; i < 1000; i++)
			lrg_condition_history_set (room, i * 3600.0, &back);
		g_assert_cmpuint (lrg_condition_history_get_n_spells (room), <=, 2);
		/* backwards and nonsense */
		back.temperature = NAN;
		back.rain = -5.0;
		back.humidity = 1e30;
		lrg_condition_history_set (room, 5.0, &back);
		lrg_condition_history_set (room, NAN, &back);
		lrg_condition_history_get_weather (room, &back);
		g_assert_cmpfloat (back.temperature, ==, 293.15);
		g_assert_cmpfloat (back.rain, ==, 0.0);
		g_assert_cmpfloat (back.humidity, ==, 1.0);
		lrg_condition_history_sum (room, NAN, 5.0, &spell);
		g_assert_cmpfloat (spell.duration, ==, 0.0);
		lrg_condition_history_sum (room, -1000.0, 1e7, &spell);
		g_assert_cmpfloat_with_epsilon (spell.duration, 1e7 + 1000.0, 1.0);
	}

	/* the air of a room */
	{
		LrgAirSample air;

		lrg_air_sample_init_standard (&air, 101325.0, 300.0, 0.65);
		lrg_condition_weather_init_air (&back, &air, 0.2);
		g_assert_cmpfloat_with_epsilon (back.humidity, 0.65, 0.03);
		g_assert_cmpfloat_with_epsilon (back.temperature, 300.0, 1e-6);
	}
}

/* A box, with texture coordinates that are a map of it or with none. */
static void
box_mesh (gfloat   width,
          gfloat   height,
          gfloat   depth,
          gfloat  *positions,
          gfloat  *texcoords,
          guint32 *indices)
{
	guint face;
	guint i;

	for (face = 0; face < 6; face++)
	{
		const guint  axis = face / 2;
		const gfloat size[3] = { width, height, depth };

		for (i = 0; i < 4; i++)
		{
			const gfloat a = (i == 1 || i == 2) ? 1.0f : 0.0f;
			const gfloat b = i >= 2 ? 1.0f : 0.0f;
			gfloat      *p = positions + 3 * (4 * face + i);

			p[axis] = (face % 2 == 0 ? 0.5f : -0.5f) * size[axis];
			p[(axis + 1) % 3] = ((face % 2 == 0 ? a : 1.0f - a) - 0.5f) * size[(axis + 1) % 3];
			p[(axis + 2) % 3] = (b - 0.5f) * size[(axis + 2) % 3];
			texcoords[2 * (4 * face + i)] = ((gfloat) (face % 3) + 0.05f + 0.9f * a) / 3.0f;
			texcoords[2 * (4 * face + i) + 1] = ((gfloat) (face / 3) + 0.05f + 0.9f * b) / 2.0f;
		}
		indices[6 * face] = 4 * face;
		indices[6 * face + 1] = 4 * face + 1;
		indices[6 * face + 2] = 4 * face + 2;
		indices[6 * face + 3] = 4 * face;
		indices[6 * face + 4] = 4 * face + 2;
		indices[6 * face + 5] = 4 * face + 3;
	}
}

static void
test_surface (void)
{
	gfloat                         positions[72];
	gfloat                         texcoords[48];
	guint32                        indices[36];
	const gdouble                  area = 2.0 * (0.4 * 0.6 + 0.6 * 0.1 + 0.1 * 0.4);
	g_autoptr(GError)              error = NULL;
	g_autoptr(LrgConditionKinds)   kinds = lrg_condition_kinds_new ();
	guint                          way;
	guint                          i;

	g_assert_null (lrg_condition_surface_new_grid (1, 10, 1.0, 1.0));
	g_assert_null (lrg_condition_surface_new_grid (100000, 100000, 1.0, 1.0));
	g_assert_null (lrg_condition_surface_new_grid (10, 10, NAN, 1.0));
	box_mesh (0.4f, 0.6f, 0.1f, positions, texcoords, indices);

	for (way = 0; way < 3; way++)
	{
		g_autoptr(LrgConditionSurface) box = NULL;
		g_autoptr(LrgCondition)        thing = NULL;
		LrgConditionTraits             cotton;
		const gfloat                   edge[3] = { 0.2f, 0.0f, 0.05f };
		gfloat                         at[3];
		gdouble                        sum = 0.0;
		gdouble                        there;
		gdouble                        around = 0.0;

		/* a map, none, and one that lies over itself, which is found out */
		if (way == 2)
			for (i = 0; i < 48; i++)
				texcoords[i] = i % 2 == 0 ? fmodf (texcoords[i] * 3.0f, 1.0f) : fmodf (texcoords[i] * 2.0f, 1.0f);
		box = lrg_condition_surface_new_mesh (positions, 72, way == 1 ? NULL : texcoords, indices, 36, 2000, &error);
		g_assert_no_error (error);
		g_assert_cmpint (lrg_condition_surface_has_texcoords (box), ==, way == 0);
		g_test_message ("way %u: %u spots, %" G_GSIZE_FORMAT " bytes", way, lrg_condition_surface_get_n_cells (box),
		                lrg_condition_surface_get_memory (box));
		g_assert_cmpuint (lrg_condition_surface_get_n_cells (box), >, 1000);
		g_assert_cmpuint (lrg_condition_surface_get_n_cells (box), <, 4000);
		g_assert_cmpfloat_with_epsilon (lrg_condition_surface_get_area (box), area, 1e-4);
		for (i = 0; lrg_condition_surface_get_cell (box, i, at, &there); i++)
			sum += there;
		g_assert_cmpfloat_with_epsilon (sum, area, 1e-4);
		g_assert_cmpuint (i, ==, lrg_condition_surface_get_n_cells (box));
		i = lrg_condition_surface_find_cell (box, edge);
		g_assert_true (lrg_condition_surface_get_cell (box, i, at, NULL));
		g_assert_cmpfloat (fabsf (at[0] - edge[0]) + fabsf (at[1] - edge[1]) + fabsf (at[2] - edge[2]), <, 0.05f);

		/* water at an edge goes round it, over the seam of the texture */
		g_assert_true (lrg_condition_traits_init (&cotton, NULL, (gpointer) "cotton", 4e-4));
		thing = lrg_condition_new_on (kinds, box, 0.0);
		{
			const gfloat front[3] = { 0.18f, 0.0f, 0.05f };

			(void) lrg_condition_add (thing, WATER, front, 0.012, 2e-3);
		}
		lrg_condition_advance (thing, &cotton, NULL, 1.0, 120.0, NULL);
		for (i = 0; lrg_condition_surface_get_cell (box, i, at, &there); i++)
			if (at[0] > 0.199f)
				around += there * lrg_condition_get_at (thing, WATER, i);
		g_test_message ("way %u: %.3f of %.3f g on the other side of the edge", way, around * 1e3, total (thing, WATER) * 1e3);
		g_assert_cmpfloat (around, >, 1e-5);
	}

	indices[5] = 99;
	g_assert_null (lrg_condition_surface_new_mesh (positions, 72, NULL, indices, 36, 2000, &error));
	g_assert_error (error, LRG_CONDITION_ERROR, LRG_CONDITION_ERROR_INVALID);
	g_clear_error (&error);
	indices[5] = 0;
	positions[4] = INFINITY;
	g_assert_null (lrg_condition_surface_new_mesh (positions, 72, NULL, indices, 36, 2000, &error));
	g_clear_error (&error);
	g_assert_null (lrg_condition_surface_new_mesh (positions, 72, NULL, indices, 0, 2000, &error));
}

/* ==========================================================================
 * Detail
 * ========================================================================== */

/* A litre stays a litre, however often somebody comes and goes. */
static void
test_detail_keeps_amounts (void)
{
	g_autoptr(LrgConditionKinds)   kinds = lrg_condition_kinds_new ();
	g_autoptr(LrgConditionSurface) shirt = shirt_new (64);
	g_autoptr(LrgCondition)        thing = lrg_condition_new_on (kinds, shirt, 0.0);
	static const guint             ladder[] = { 1024, 256, 64, 16, 1, 16, 4096, 1, 4096, 300, 7, 100000 };
	const gfloat                   at[3] = { 0.3f, -0.3f, 0.0f };
	gdouble                        cover;
	guint                          round;
	guint                          i;

	g_assert_cmpuint (lrg_condition_get_detail (thing), ==, 4096);
	g_assert_cmpuint (lrg_condition_get_memory (thing), <, 200);
	g_assert_cmpfloat_with_epsilon (lrg_condition_add (thing, WATER, at, 0.15, 1.0), 1.0, 1e-6);
	lrg_condition_add_layer (thing, 2, at, 0.1, 0.010, 0.5);
	cover = lrg_condition_get_cover (thing, WATER);
	g_assert_cmpfloat (cover, <, 0.12);
	for (round = 0; round < 50; round++)
		for (i = 0; i < G_N_ELEMENTS (ladder); i++)
		{
			gdouble wet;

			lrg_condition_set_detail (thing, ladder[i]);
			g_assert_cmpfloat_with_epsilon (total (thing, WATER), 1.0, 1e-5);
			g_assert_cmpfloat_with_epsilon (total_of_spots (thing, shirt, WATER), 1.0, 2e-4);
			g_assert_cmpfloat_with_epsilon (lrg_condition_get_layer (thing, 0, -1, NULL, &wet) * 0.64, 0.010, 1e-6);
			g_assert_cmpfloat_with_epsilon (wet, 0.5, 1e-3);
		}
	g_assert_cmpuint (lrg_condition_get_detail (thing), ==, 4096);

	/* one record knows on how much of it the water was, and makes a stain like that */
	{
		g_autoptr(LrgCondition) again = lrg_condition_new_on (kinds, shirt, 0.0);

		(void) lrg_condition_add (again, WATER, at, 0.15, 0.05);
		cover = lrg_condition_get_cover (again, WATER);
		lrg_condition_set_detail (again, 1);
		g_assert_cmpfloat_with_epsilon (lrg_condition_get_cover (again, WATER), cover, 1e-6);
		lrg_condition_set_detail (again, 4096);
		g_assert_cmpfloat_with_epsilon (lrg_condition_get_cover (again, WATER), cover, 0.02);
		g_assert_cmpfloat (lrg_condition_get_memory (again), >, 16384);
	}
}

/* What a camera gets of it: wet cloth is darker, but no more than half; each pixel is
 * the mean of what is in it. */
static gdouble
shade (gdouble water,
       gdouble capacity)
{
	return 0.8 * (1.0 - 0.5 * (1.0 - exp (-4.0 * water / capacity)));
}

/*
 * The difference in a picture of @side pixels between a thing as it is and as it is
 * kept, in steps of 255: as a shader draws it, from a texture that is smooth between
 * spots, each pixel the mean of what is in it.
 */
static gdouble
picture_difference (const LrgCondition *fine,
                    const LrgCondition *kept,
                    guint               side,
                    gdouble             capacity,
                    gdouble            *mean)
{
	g_autofree guint8 *a = g_malloc (256 * 256);
	g_autofree guint8 *b = g_malloc (256 * 256);
	const guint        block = 256 / side;
	const gdouble      cover = lrg_condition_get_cover (kept, WATER);
	const gdouble      whole = cover * shade (lrg_condition_get (kept, WATER) / cover, capacity) + (1.0 - cover) * shade (0.0, capacity);
	gdouble            most = 0.0;
	guint              x;
	guint              y;
	guint              i;

	*mean = 0.0;
	lrg_condition_fill_texture (fine, WATER, 1.5 * capacity, 1.0, 256, 256, a);
	lrg_condition_fill_texture (kept, WATER, 1.5 * capacity, 1.0, 256, 256, b);
	for (y = 0; y < side; y++)
		for (x = 0; x < side; x++)
		{
			gdouble sum = 0.0;

			for (i = 0; i < block * block; i++)
			{
				const guint at = (y * block + i / block) * 256 + x * block + i % block;

				sum += shade (a[at] / 255.0 * 1.5 * capacity, capacity);
				sum -= lrg_condition_get_detail (kept) == 1 ? whole : shade (b[at] / 255.0 * 1.5 * capacity, capacity);
			}
			sum = fabs (sum) / (block * block) * 255.0;
			most = MAX (most, sum);
			*mean += sum / (side * side);
		}
	return most;
}

/* At the distance where a detail is dropped nobody can tell: a spot is a pixel then. */
static void
test_detail_cannot_be_told (void)
{
	g_autoptr(LrgConditionKinds)   kinds = lrg_condition_kinds_new ();
	g_autoptr(LrgConditionSurface) shirt = shirt_new (64);
	LrgConditionTraits             cotton;
	const gfloat                   at[3] = { 0.3f, -0.35f, 0.0f };
	const gfloat                   small[3] = { 0.62f, -0.6f, 0.0f };
	static const struct
	{
		guint detail;
		guint side;        /* pixels of the shirt where it is taken */
	} steps[] = { { 1024, 32 }, { 1024, 16 }, { 256, 16 }, { 256, 8 }, { 64, 8 }, { 64, 4 }, { 16, 4 }, { 16, 2 }, { 1, 2 }, { 1, 1 } };
	guint                          when;
	guint                          i;

	g_assert_true (lrg_condition_traits_init (&cotton, NULL, (gpointer) "cotton", 4e-4));
	for (when = 0; when < 3; when++)
	{
		g_autoptr(LrgCondition) fine = lrg_condition_new_on (kinds, shirt, 0.0);

		/* as full in the middle as it can be */
		(void) lrg_condition_add (fine, WATER, at, 0.12, 0.015 * cotton.capacity);
		(void) lrg_condition_add (fine, WATER, small, 0.03, 0.001 * cotton.capacity);
		lrg_condition_advance (fine, &cotton, NULL, 1.0, 1.0 + when * 900.0, NULL);
		for (i = 0; i < G_N_ELEMENTS (steps); i++)
		{
			g_autoptr(LrgCondition) kept = lrg_condition_copy (fine);
			gdouble                 difference;
			gdouble                 mean;

			lrg_condition_set_detail (kept, steps[i].detail);
			difference = picture_difference (fine, kept, steps[i].side, cotton.capacity, &mean);
			g_test_message ("after %4.0f s, %4u spots on %2u^2 pixels: most %.2f, mean %.2f of 255", 1.0 + when * 900.0, steps[i].detail,
			                steps[i].side, difference, mean);
			/* two spots to a pixel, as the store has it: only the rim of a stain
			 * differs a little */
			if (steps[i].detail > steps[i].side * steps[i].side)
				g_assert_cmpfloat (difference, <, 20.0);
			g_assert_cmpfloat (mean, <, 6.0);
		}
	}
}

/* ==========================================================================
 * Time
 * ========================================================================== */

/*
 * A shirt on a line and a steel plate through a year of weather, by each minute of it
 * and in one step; and in 7, 60 and 500 steps of uneven length, as if somebody had
 * come by so often.
 */
static void
test_time_in_one_step (void)
{
	const guint                     n = (guint) (EXACT_YEAR / EXACT_TICK);
	g_autofree LrgConditionWeather *all = exact_weather (n, 3);
	g_autofree gdouble             *drying = g_new (gdouble, n);
	g_autoptr(LrgConditionKinds)    kinds = lrg_condition_kinds_new ();
	static const guint              visits[] = { 1, 7, 60, 500 };
	static const gchar * const      stuffs[] = { "cotton", "mild-steel" };
	guint                           stuff;
	guint                           v;
	guint                           i;
	guint                           k;
	guint                           end;

	for (i = 0; i < n; i++)
		drying[i] = exact_drying (&all[i], 1.0);
	for (stuff = 0; stuff < 2; stuff++)
	{
		gdouble            worst_water = 0.0;
		gdouble            worst_rust = 0.0;
		ExactSpot          exact = { 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0 };
		LrgConditionTraits traits;
		guint              done = 0;
		guint              told = 0;
		g_autoptr(LrgConditionHistory) history = lrg_condition_history_new (0.0);

		g_assert_true (lrg_condition_traits_init (&traits, NULL, (gpointer) stuffs[stuff], stuff == 0 ? 4e-4 : 2e-3));
		/* looked at ten times, half of them an hour or some after rain */
		for (k = 9; k < 10; k--)
		{
			end = n - 1 - k * 1000;
			if (k % 2 == 0)
			{
				while (all[end].rain <= 0.0)
					end--;
				end += 1 + 3 * k;
			}
			exact_spot (&exact, &traits, all, drying, done, end, 5);
			done = end;
			exact_tell (history, all, told, end + 1);
			told = end + 1;
			for (v = 0; v < G_N_ELEMENTS (visits); v++)
			{
				g_autoptr(LrgCondition) thing = lrg_condition_new (kinds, 1.0, 0.0);
				gdouble                 water;
				gdouble                 rust;

				for (i = 1; i <= visits[v]; i++)
					lrg_condition_advance (thing, &traits, history, 0.0, end * EXACT_TICK * pow ((gdouble) i / visits[v], 0.7), NULL);
				water = fabs (lrg_condition_get (thing, WATER) + lrg_condition_get (thing, FILM) - exact.water - exact.film) / (traits.capacity + traits.film);
				rust = exact.rust > 0.0 ? fabs (lrg_condition_get (thing, RUST) / exact.rust - 1.0) : 0.0;
				worst_water = MAX (worst_water, water);
				worst_rust = MAX (worst_rust, rust);
				if (k == 2)
					g_test_message ("%s in %3u steps: water %.4f (exact %.4f of %.3f) kg/m2, rust %.2f (exact %.2f) um", stuffs[stuff],
					                visits[v], lrg_condition_get (thing, WATER), exact.water, traits.capacity,
					                lrg_condition_get (thing, RUST) * 1e6, exact.rust * 1e6);
			}
		}
		g_test_message ("%s: worst of 40: water %.2f %% of what it holds, rust %.2f %%", stuffs[stuff], 100.0 * worst_water, 100.0 * worst_rust);
		g_assert_cmpfloat (worst_water, <, 0.06);
		g_assert_cmpfloat (worst_rust, <, 0.08);
	}
}

/* Steel outdoors rusts as ISO 9223 and 9224 say: 25 to 50 um in the first year where
 * it is damp for some 4000 hours (C3), and after ten and twenty years as t^0.523. */
static void
test_rust_by_the_standard (void)
{
	g_autoptr(LrgConditionKinds)   kinds = lrg_condition_kinds_new ();
	g_autoptr(LrgConditionHistory) history = lrg_condition_history_new (0.0);
	g_autoptr(LrgCondition)        plate = lrg_condition_new (kinds, 1.0, 0.0);
	LrgConditionTraits             steel;
	LrgConditionWeather            weather;
	gdouble                        first;
	guint                          i;

	g_assert_true (lrg_condition_traits_init (&steel, NULL, (gpointer) "mild-steel", 5e-3));
	lrg_condition_weather_init (&weather);
	weather.temperature = 283.15;
	/* damp for 11 hours of each day: 4000 in a year */
	for (i = 0; i < 366; i++)
	{
		weather.humidity = 0.9;
		lrg_condition_history_set (history, i * EXACT_DAY, &weather);
		weather.humidity = 0.6;
		lrg_condition_history_set (history, i * EXACT_DAY + 11.0 * EXACT_HOUR, &weather);
	}
	lrg_condition_advance (plate, &steel, history, 1.0, EXACT_YEAR, NULL);
	first = lrg_condition_get (plate, RUST);
	/* 1.77 Pd^0.52 exp (0.020 RH) + 0.102 Sd^0.62 exp (0.033 RH + 0.040 T) at 10 C, 75 %,
	 * 5 mg SO2 and 3 mg chloride by day and m2 */
	physics_check ("condition", "Steel that is damp 4000 hours of its first year loses", "ISO 9223 equation 1, country", "um", 21.9, first * 1e6, 4.0);
	g_assert_cmpfloat_with_epsilon (lrg_condition_get_thickness (plate, 5e-3, -1), 5e-3 - first, 1e-12);

	/* always the same air from now on: B = 1 at a year, 3.33 at ten, 4.79 at twenty */
	{
		g_autoptr(LrgConditionHistory) damp = lrg_condition_history_new (0.0);
		g_autoptr(LrgCondition)        other = lrg_condition_new (kinds, 1.0, 0.0);
		gdouble                        one;

		weather.humidity = 0.9;
		lrg_condition_history_set (damp, 0.0, &weather);
		lrg_condition_advance (other, &steel, damp, 1.0, EXACT_YEAR, NULL);
		one = lrg_condition_get (other, RUST);
		lrg_condition_advance (other, &steel, damp, 1.0, 10.0 * EXACT_YEAR, NULL);
		physics_check ("condition", "Rust of ten years by that of the first, worked out in one step", "ISO 9224, t^0.523", "", 3.334,
		               lrg_condition_get (other, RUST) / one, 0.01);
		for (i = 11; i <= 20; i++)
			lrg_condition_advance (other, &steel, damp, 1.0, i * EXACT_YEAR, NULL);
		physics_check ("condition", "Rust of twenty years, in ten steps more", "the same", "", 4.791, lrg_condition_get (other, RUST) / one, 0.02);
	}

	/* a thin sheet is gone, and no more than gone */
	weather.humidity = 0.9;
	lrg_condition_history_set (history, 366.0 * EXACT_DAY, &weather);
	steel.thickness = 5e-5;
	lrg_condition_advance (plate, &steel, history, 1.0, 1000.0 * EXACT_YEAR, NULL);
	g_assert_cmpfloat (lrg_condition_get_thickness (plate, 5e-5, -1), ==, 0.0);
	g_assert_cmpfloat (lrg_condition_get (plate, RUST), <=, 5.001e-5);
}

/* Paint keeps it off, and where the paint is scratched it begins. */
static void
test_rust_under_paint (void)
{
	g_autoptr(LrgConditionKinds)   kinds = lrg_condition_kinds_new ();
	g_autoptr(LrgConditionSurface) sheet = shirt_new (64);
	g_autoptr(LrgConditionHistory) history = lrg_condition_history_new (0.0);
	g_autoptr(LrgCondition)        plate = lrg_condition_new_on (kinds, sheet, 0.0);
	LrgConditionTraits             steel;
	LrgConditionWeather            weather;
	const gfloat                   scratch[3] = { 0.4f, -0.4f, 0.0f };
	const gfloat                   away[3] = { 0.1f, -0.1f, 0.0f };
	gdouble                        there;
	gdouble                        elsewhere;

	g_assert_true (lrg_condition_traits_init (&steel, NULL, (gpointer) "mild-steel", 2e-3));
	lrg_condition_weather_init (&weather);
	weather.humidity = 0.95;
	lrg_condition_history_set (history, 0.0, &weather);
	lrg_condition_add_layer (plate, (guint) lrg_condition_kinds_find_layer (kinds, "paint"), NULL, 0.0, 0.1 * 0.64, 0.0);
	g_assert_cmpfloat (lrg_condition_wipe (plate, scratch, 0.05, 1.0), >, 1e-4);
	lrg_condition_advance (plate, &steel, history, 1.0, 5.0 * EXACT_YEAR, NULL);
	there = lrg_condition_get_at (plate, RUST, lrg_condition_surface_find_cell (sheet, scratch));
	elsewhere = lrg_condition_get_at (plate, RUST, lrg_condition_surface_find_cell (sheet, away));
	g_test_message ("five years: %.0f um in the scratch, %.1f um under the paint", there * 1e6, elsewhere * 1e6);
	/* that of bare steel, damp all the time (ISO 9224) */
	g_assert_cmpfloat_with_epsilon (there, steel.corrosion * pow (5.0, 0.523), 1e-6);
	g_assert_cmpfloat (elsewhere, <, 1e-9);
}

/* A splash on cotton: spreads, stops, drips when it is too much, dries; what came is
 * what is there and what left. */
static void
test_splash (void)
{
	g_autoptr(LrgConditionKinds)   kinds = lrg_condition_kinds_new ();
	g_autoptr(LrgConditionSurface) shirt = shirt_new (64);
	const gfloat                   at[3] = { 0.4f, -0.3f, 0.0f };
	LrgConditionTraits             cotton;
	guint                          full;

	g_assert_true (lrg_condition_traits_init (&cotton, NULL, (gpointer) "cotton", 4e-4));
	for (full = 0; full < 2; full++)
	{
		g_autoptr(LrgCondition) thing = lrg_condition_new_on (kinds, shirt, 0.0);
		const gdouble           amount = full != 0 ? 0.200 : 0.010;
		gdouble                 dripped = 0.0;
		gdouble                 dried = 0.0;
		gdouble                 early;
		guint                   i;

		(void) lrg_condition_add (thing, WATER, at, 0.08, amount);
		early = lrg_condition_get_cover (thing, WATER);
		for (i = 1; i <= 60 * 60 * 3; i++)
		{
			LrgConditionFlows flows;

			lrg_condition_advance (thing, &cotton, NULL, 1.0, i / 60.0, &flows);
			dripped += flows.dripped;
			dried += flows.dried;
			if (i % 600 == 0)
				g_assert_cmpfloat_with_epsilon (all_water (thing) + dripped + dried, amount, 2e-4 * amount);
		}
		g_test_message ("%.0f g after 3 min: %.1f g there on %.0f %% (at first %.0f %%), %.1f g dripped, %.2f g dried", amount * 1e3,
		                all_water (thing) * 1e3, 100.0 * lrg_condition_get_cover (thing, WATER), 100.0 * early, dripped * 1e3, dried * 1e3);
		g_assert_cmpfloat (lrg_condition_get_cover (thing, WATER), >, 1.2 * early);
		if (full != 0)
			g_assert_cmpfloat (dripped, >, 0.02);
		else
			g_assert_cmpfloat (dripped, ==, 0.0);
		for (i = 1; i <= 24; i++)
		{
			LrgConditionFlows flows;

			lrg_condition_advance (thing, &cotton, NULL, 1.0, 180.0 + i * EXACT_HOUR, &flows);
			dripped += flows.dripped;
			dried += flows.dried;
		}
		g_assert_cmpfloat_with_epsilon (all_water (thing) + dripped + dried, amount, 1e-3 * amount);
		g_assert_cmpfloat (all_water (thing), <, 1e-5);
	}
}

/* The same against the slow way, in frames and in a few long steps. */
static void
test_splash_against_the_slow_way (void)
{
	g_autoptr(LrgConditionKinds)   kinds = lrg_condition_kinds_new ();
	g_autoptr(LrgConditionSurface) shirt = shirt_new (32);
	g_autofree gdouble            *exact = g_new0 (gdouble, 1024);
	const gfloat                   at[3] = { 0.4f, -0.4f, 0.0f };
	static const gdouble           parts[] = { 0.1, 60.0, 600.0, 1800.0 };
	LrgConditionTraits             cotton;
	g_autoptr(LrgCondition)        first = lrg_condition_new_on (kinds, shirt, 0.0);
	const gdouble                  until = 1800.0;
	gdouble                        whole = 0.0;
	guint                          i;
	guint                          k;

	g_assert_true (lrg_condition_traits_init (&cotton, NULL, (gpointer) "cotton", 4e-4));
	(void) lrg_condition_add (first, WATER, at, 0.15, 0.005);
	for (i = 0; i < 1024; i++)
	{
		gfloat p[3];

		(void) lrg_condition_surface_get_cell (shirt, i, p, NULL);
		exact[(guint) (-p[1] / 0.025f) * 32 + (guint) (p[0] / 0.025f)] = lrg_condition_get_at (first, WATER, i);
	}
	exact_grid (exact, 32, 32, 0.025, &cotton, 3e-5, until, 0.25);
	for (i = 0; i < 1024; i++)
		whole += exact[i] * 0.025 * 0.025;
	for (k = 0; k < G_N_ELEMENTS (parts); k++)
	{
		g_autoptr(LrgCondition) thing = lrg_condition_copy (first);
		gdouble                 off = 0.0;
		gdouble                 t;

		for (t = parts[k]; t < until + 1e-6; t += parts[k])
			lrg_condition_advance (thing, &cotton, NULL, 1.0, t, NULL);
		for (i = 0; i < 1024; i++)
		{
			gfloat p[3];

			(void) lrg_condition_surface_get_cell (shirt, i, p, NULL);
			off += fabs (exact[(guint) (-p[1] / 0.025f) * 32 + (guint) (p[0] / 0.025f)] - lrg_condition_get_at (thing, WATER, i)) * 0.025 * 0.025;
		}
		g_test_message ("half an hour in steps of %6.1f s: %.3f g (exact %.3f g), %.1f %% of it elsewhere", parts[k],
		                total (thing, WATER) * 1e3, whole * 1e3, 50.0 * off / whole);
		g_assert_cmpfloat_with_epsilon (total (thing, WATER) / whole, 1.0, 0.05);
		g_assert_cmpfloat (0.5 * off / whole, <, 0.15);
	}
}

/* ==========================================================================
 * Layers
 * ========================================================================== */

static void
test_layers (void)
{
	g_autoptr(LrgConditionKinds)   kinds = lrg_condition_kinds_new ();
	g_autoptr(LrgConditionSurface) skin = shirt_new (32);
	g_autoptr(LrgCondition)        thing = lrg_condition_new_on (kinds, skin, 0.0);
	g_autoptr(LrgConditionHistory) history = lrg_condition_history_new (0.0);
	const guint                    dust = (guint) lrg_condition_kinds_find_layer (kinds, "dust");
	const guint                    mud = (guint) lrg_condition_kinds_find_layer (kinds, "mud");
	const guint                    blood = (guint) lrg_condition_kinds_find_layer (kinds, "blood");
	const gfloat                   here[3] = { 0.3f, -0.3f, 0.0f };
	const gfloat                   there[3] = { 0.7f, -0.7f, 0.0f };
	LrgConditionTraits             traits;
	LrgConditionWeather            rainy;
	LrgConditionFlows              flows;
	gdouble                        before;
	gdouble                        sum = 0.0;
	gdouble                        wet;
	guint                          kind;
	guint                          i;

	/* blood, mud over it, blood over that: three layers, in that order; blood beside
	 * the mud goes to the first, for nothing lies on it there */
	lrg_condition_add_layer (thing, blood, here, 0.1, 0.004, 1.0);
	lrg_condition_add_layer (thing, mud, here, 0.1, 0.050, 1.0);
	lrg_condition_add_layer (thing, blood, there, 0.05, 0.001, 1.0);
	g_assert_cmpuint (lrg_condition_get_n_layers (thing), ==, 2);
	lrg_condition_add_layer (thing, blood, here, 0.05, 0.001, 1.0);
	g_assert_cmpuint (lrg_condition_get_n_layers (thing), ==, 3);
	(void) lrg_condition_get_layer (thing, 0, -1, &kind, NULL);
	g_assert_cmpuint (kind, ==, blood);
	(void) lrg_condition_get_layer (thing, 1, -1, &kind, NULL);
	g_assert_cmpuint (kind, ==, mud);
	(void) lrg_condition_get_layer (thing, 2, -1, &kind, &wet);
	g_assert_cmpuint (kind, ==, blood);
	g_assert_cmpfloat_with_epsilon (wet, 1.0, 1e-6);

	/* it weighs what lies on it: 6 g of blood with four times as much water, 50 g of mud
	 * with 0.35 of it */
	g_assert_cmpfloat_with_epsilon (lrg_condition_get_added_mass (thing, 1000.0), 0.006 * 5.0 + 0.050 * 1.35, 1e-5);

	/* what is thin melts into its neighbour, and nothing gets lost */
	lrg_condition_add_layer (thing, dust, NULL, 0.0, 0.001, 0.0);
	lrg_condition_add_layer (thing, mud, NULL, 0.0, 0.010, 0.5);
	lrg_condition_add_layer (thing, dust, NULL, 0.0, 0.0005, 0.0);
	lrg_condition_add_layer (thing, mud, NULL, 0.0, 0.010, 0.5);
	lrg_condition_add_layer (thing, dust, NULL, 0.0, 0.002, 0.0);
	g_assert_cmpuint (lrg_condition_get_n_layers (thing), ==, LRG_CONDITION_MAX_LAYERS);
	for (i = 0; i < LRG_CONDITION_MAX_LAYERS; i++)
		sum += lrg_condition_get_layer (thing, i, -1, NULL, NULL) * 0.64;
	g_assert_cmpfloat_with_epsilon (sum, 0.004 + 0.050 + 0.001 + 0.001 + 0.001 + 0.010 + 0.0005 + 0.010 + 0.002, 1e-6);

	/* to wipe takes the upper ones first */
	{
		g_autoptr(LrgCondition) face = lrg_condition_new_on (kinds, skin, 0.0);
		gdouble                 off;

		lrg_condition_add_layer (face, blood, NULL, 0.0, 0.010, 0.0);
		lrg_condition_add_layer (face, dust, NULL, 0.0, 0.010, 0.0);
		off = lrg_condition_wipe (face, NULL, 0.0, 0.012 / 0.64);
		g_assert_cmpfloat_with_epsilon (off, 0.012, 1e-6);
		g_assert_cmpuint (lrg_condition_get_n_layers (face), ==, 1);
		(void) lrg_condition_get_layer (face, 0, -1, &kind, NULL);
		g_assert_cmpuint (kind, ==, blood);
		off = lrg_condition_wipe (face, here, 0.1, 1.0);
		g_assert_cmpfloat (off, >, 1e-4);
		g_assert_cmpfloat (lrg_condition_get_layer (face, 0, (gint) lrg_condition_surface_find_cell (skin, here), NULL, NULL), ==, 0.0);
	}

	/* blood dries within hours; rain takes fresh blood and leaves old */
	g_assert_true (lrg_condition_traits_init (&traits, NULL, (gpointer) "skin", 2e-3));
	lrg_condition_weather_init (&rainy);
	rainy.rain = 4.0 / 3600.0;
	lrg_condition_history_set (history, 0.0, &rainy);
	for (i = 0; i < 2; i++)
	{
		g_autoptr(LrgCondition) stain = lrg_condition_new_on (kinds, skin, i == 0 ? 0.0 : -EXACT_DAY);

		lrg_condition_add_layer (stain, blood, here, 0.1, 0.004, 1.0);
		if (i == 1)
		{
			lrg_condition_advance (stain, &traits, NULL, 1.0, 0.0, NULL);
			(void) lrg_condition_get_layer (stain, 0, -1, NULL, &wet);
			g_assert_cmpfloat (wet, <, 0.01);
		}
		before = lrg_condition_get_layer (stain, 0, -1, NULL, NULL);
		lrg_condition_advance (stain, &traits, history, 0.0, 1800.0, &flows);
		g_test_message ("half an hour of rain leaves %.0f %% of %s blood", 100.0 * lrg_condition_get_layer (stain, 0, -1, NULL, NULL) / before,
		                i == 0 ? "fresh" : "old");
		g_assert_cmpfloat_with_epsilon (flows.washed, (before - lrg_condition_get_layer (stain, 0, -1, NULL, NULL)) * 0.64, 1e-9);
		if (i == 0)
			g_assert_cmpfloat (lrg_condition_get_layer (stain, 0, -1, NULL, NULL), <, 0.75 * before);
		else
			g_assert_cmpfloat (lrg_condition_get_layer (stain, 0, -1, NULL, NULL), >, 0.85 * before);
	}
}

/* ==========================================================================
 * Bytes
 * ========================================================================== */

static LrgCondition *
been_through_a_lot (LrgConditionKinds   *kinds,
                    LrgConditionSurface *shape,
                    guint                detail)
{
	LrgCondition *thing = lrg_condition_new_on (kinds, shape, 12345.5);
	const gfloat  at[3] = { 0.3f, -0.3f, 0.0f };
	const gfloat  there[3] = { 0.6f, -0.5f, 0.0f };

	lrg_condition_set_seed (thing, 77);
	lrg_condition_set (thing, 0, 280.0);
	(void) lrg_condition_add (thing, WATER, at, 0.1, 0.02);
	(void) lrg_condition_add (thing, 6, there, 0.05, -0.004);
	lrg_condition_add_layer (thing, 2, there, 0.05, 0.002, 1.0);
	lrg_condition_add_layer (thing, 1, NULL, 0.0, 0.02, 0.0);
	lrg_condition_set_detail (thing, detail);
	return thing;
}

static void
test_bytes (void)
{
	g_autoptr(LrgConditionKinds)   kinds = lrg_condition_kinds_new ();
	g_autoptr(LrgConditionSurface) shape = shirt_new (64);
	static const guint             details[] = { 1, 16, 64, 256, 1024, 4096 };
	g_autoptr(GError)              error = NULL;
	guint32                        state = 99;
	guint                          i;
	guint                          j;

	for (i = 0; i < G_N_ELEMENTS (details); i++)
	{
		g_autoptr(LrgCondition) thing = been_through_a_lot (kinds, shape, details[i]);
		g_autoptr(LrgCondition) other = NULL;
		g_autoptr(LrgCondition) flat = NULL;
		g_autoptr(GBytes)       bytes = lrg_condition_to_bytes (thing);
		g_autoptr(GBytes)       again = NULL;
		const guint8           *data;
		gsize                   size;

		other = lrg_condition_new_from_bytes (kinds, shape, 0.0, bytes, &error);
		g_assert_no_error (error);
		g_test_message ("%4u spots: %5" G_GSIZE_FORMAT " bytes", details[i], g_bytes_get_size (bytes));
		g_assert_cmpfloat (lrg_condition_get_time (other), ==, 12345.5);
		g_assert_cmpfloat_with_epsilon (total (other, WATER), 0.02, 1e-4);
		g_assert_cmpfloat_with_epsilon (total_of_spots (other, shape, WATER), total_of_spots (thing, shape, WATER), 1e-4);
		g_assert_cmpfloat_with_epsilon (lrg_condition_get (other, 0), 280.0, 0.11);
		g_assert_cmpuint (lrg_condition_get_n_layers (other), ==, 2);
		g_assert_cmpfloat_with_epsilon (lrg_condition_get_layer (other, 0, -1, NULL, NULL) * 0.64, 0.002, 1e-5);

		/* to save what was loaded gives the same bytes: nothing creeps */
		again = lrg_condition_to_bytes (other);
		g_assert_cmpfloat_with_epsilon ((gdouble) g_bytes_get_size (again), (gdouble) g_bytes_get_size (bytes), 0.05 * g_bytes_get_size (bytes) + 1.0);

		/* without its shape the amounts are still right */
		flat = lrg_condition_new_from_bytes (kinds, NULL, 0.64, bytes, &error);
		g_assert_no_error (error);
		g_assert_cmpfloat_with_epsilon (total (flat, WATER), 0.02, 1e-4);

		/* whatever is broken is refused or harmless */
		data = g_bytes_get_data (bytes, &size);
		for (j = 0; j < 400; j++)
		{
			g_autofree guint8      *bad = g_memdup2 (data, size);
			g_autoptr(GBytes)       wrapped = NULL;
			g_autoptr(LrgCondition) read = NULL;
			gsize                   length = size;

			if (j < 100)
				length = j * size / 100;
			else
				bad[exact_random (&state) % MIN (size, 200)] = (guint8) exact_random (&state);
			wrapped = g_bytes_new (bad, length);
			read = lrg_condition_new_from_bytes (kinds, shape, 0.0, wrapped, j < 100 ? &error : NULL);
			if (j < 100)
			{
				g_assert_null (read);
				g_assert_error (error, LRG_CONDITION_ERROR, LRG_CONDITION_ERROR_CORRUPT);
				g_clear_error (&error);
			}
			if (read != NULL)
			{
				g_assert_true (isfinite (lrg_condition_get (read, WATER)));
				lrg_condition_set_detail (read, 4096);
				g_assert_true (isfinite (total_of_spots (read, shape, WATER)));
			}
		}
	}

	/* half a step of the precision, a thousand times saved: it must not be lost */
	{
		g_autoptr(LrgCondition) thing = lrg_condition_new (kinds, 1.0, 0.0);

		for (i = 0; i < 1000; i++)
		{
			g_autoptr(GBytes) bytes = NULL;

			(void) lrg_condition_add (thing, 3, NULL, 0.0, 0.3e-6);
			lrg_condition_advance (thing, &(LrgConditionTraits) { 1e-2, 1e3, 0.0, 0.0, 0.05, 0.05, 0.0, 0.0, 0.3, 0.0, 0.5, 1.0, 1.0 }, NULL, 1.0, i + 1.0, NULL);
			bytes = lrg_condition_to_bytes (thing);
			g_clear_pointer (&thing, lrg_condition_free);
			thing = lrg_condition_new_from_bytes (kinds, NULL, 1.0, bytes, &error);
			g_assert_no_error (error);
		}
		g_test_message ("a thousand times 0.3 um and a save: %.0f um", lrg_condition_get (thing, 3) * 1e6);
		g_assert_cmpfloat_with_epsilon (lrg_condition_get (thing, 3), 300e-6, 50e-6);
	}
}

/* A plank with a stain breaks in two: each half has what was on it. */
static void
test_pieces (void)
{
	gfloat                         positions[72];
	gfloat                         texcoords[48];
	guint32                        indices[36];
	g_autoptr(GError)              error = NULL;
	g_autoptr(LrgConditionKinds)   kinds = lrg_condition_kinds_new ();
	g_autoptr(LrgConditionSurface) plank = NULL;
	g_autoptr(LrgConditionSurface) half = NULL;
	g_autoptr(LrgCondition)        whole = NULL;
	g_autoptr(LrgCondition)        left = NULL;
	g_autoptr(LrgCondition)        right = NULL;
	const gfloat                   stain[3] = { -0.3f, 0.0f, 0.02f };
	const gfloat                   to_left[3] = { -0.25f, 0.0f, 0.0f };
	const gfloat                   to_right[3] = { 0.25f, 0.0f, 0.0f };
	const gfloat                   cut[3] = { 0.25f, 0.0f, 0.0f };

	box_mesh (1.0f, 0.2f, 0.04f, positions, texcoords, indices);
	plank = lrg_condition_surface_new_mesh (positions, 72, NULL, indices, 36, 2000, &error);
	g_assert_no_error (error);
	box_mesh (0.5f, 0.2f, 0.04f, positions, texcoords, indices);
	half = lrg_condition_surface_new_mesh (positions, 72, NULL, indices, 36, 1000, &error);
	g_assert_no_error (error);
	whole = lrg_condition_new_on (kinds, plank, 0.0);
	lrg_condition_add_layer (whole, 2, stain, 0.08, 0.005, 1.0);
	(void) lrg_condition_add (whole, WATER, NULL, 0.0, 0.1);
	left = lrg_condition_new_piece (whole, half, to_left, 1.0);
	right = lrg_condition_new_piece (whole, half, to_right, 0.0);
	g_assert_cmpfloat_with_epsilon (lrg_condition_get_layer (left, 0, -1, NULL, NULL) * lrg_condition_get_area (left), 0.005, 1e-6);
	g_assert_cmpuint (lrg_condition_get_n_layers (right), ==, 0);
	g_clear_pointer (&left, lrg_condition_free);
	g_clear_pointer (&right, lrg_condition_free);

	left = lrg_condition_new_piece (whole, half, to_left, 0.5);
	right = lrg_condition_new_piece (whole, half, to_right, 0.5);
	g_assert_cmpfloat_with_epsilon (total (left, WATER) + total (right, WATER), 0.1, 1e-6);
	/* it is where it was, and not on the new face */
	{
		const gfloat same[3] = { -0.05f, 0.0f, 0.02f };

		g_assert_cmpfloat (lrg_condition_get_layer (left, 0, (gint) lrg_condition_surface_find_cell (half, same), NULL, NULL), >, 0.01);
		g_assert_cmpfloat (lrg_condition_get_layer (left, 0, (gint) lrg_condition_surface_find_cell (half, cut), NULL, NULL), ==, 0.0);
	}
}

static void
test_texture (void)
{
	g_autoptr(LrgConditionKinds)   kinds = lrg_condition_kinds_new ();
	g_autoptr(LrgConditionSurface) shape = shirt_new (64);
	g_autoptr(LrgCondition)        thing = lrg_condition_new_on (kinds, shape, 0.0);
	const gfloat                   at[3] = { 0.2f, -0.6f, 0.0f };
	guint8                         a[128 * 128];
	guint8                         b[128 * 128];
	guint                          detail;
	guint                          i;

	lrg_condition_fill_texture (thing, WATER, 1.0, 1.0, 128, 128, a);
	g_assert_cmpuint (a[0], ==, 0);
	(void) lrg_condition_add (thing, WATER, at, 0.1, 0.01);
	lrg_condition_add_layer (thing, 0, at, 0.1, 0.01, 0.0);
	lrg_condition_fill_texture (thing, WATER, 0.5, 1.0, 128, 128, a);
	g_assert_cmpuint (a[96 * 128 + 32], >, 200);
	g_assert_cmpuint (a[32 * 128 + 96], ==, 0);
	lrg_condition_fill_texture (thing, -1, 0.5, 1.0, 128, 128, b);
	g_assert_cmpuint (b[96 * 128 + 32], >, 200);
	lrg_condition_fill_texture (thing, -5, 0.5, 1.0, 128, 128, b);
	g_assert_cmpuint (b[96 * 128 + 32], ==, 0);

	/* faded out, a detail looks as the next one does: nothing jumps when it goes */
	for (detail = 4096; detail > 1; detail = lrg_condition_get_detail (thing))
	{
		static const guint next[][2] = { { 4096, 1024 }, { 1024, 256 }, { 256, 64 }, { 64, 16 }, { 16, 1 } };
		guint              most = 0;

		lrg_condition_fill_texture (thing, WATER, 0.5, 0.0, 128, 128, a);
		for (i = 0; i < G_N_ELEMENTS (next); i++)
			if (next[i][0] == detail)
				break;
		g_assert_cmpuint (i, <, G_N_ELEMENTS (next));
		lrg_condition_set_detail (thing, next[i][1]);
		lrg_condition_fill_texture (thing, WATER, 0.5, 1.0, 128, 128, b);
		for (i = 0; i < 128 * 128; i++)
			most = MAX (most, (guint) ABS ((gint) a[i] - (gint) b[i]));
		g_assert_cmpuint (most, <=, 1);
	}
}

/* Nothing, nonsense and too much. */
static void
test_extremes (void)
{
	g_autoptr(LrgConditionKinds)   kinds = lrg_condition_kinds_new ();
	g_autoptr(LrgConditionSurface) shape = shirt_new (16);
	g_autoptr(LrgConditionHistory) history = lrg_condition_history_new (0.0);
	static const gdouble           odd[] = { 0.0, -1.0, 1e-300, 1e300, INFINITY, -INFINITY, NAN };
	const gfloat                   nowhere[3] = { NAN, 0.0f, INFINITY };
	const gfloat                   far_off[3] = { 1e5f, 1e5f, 0.0f };
	LrgConditionTraits             steel;
	LrgConditionTraits             broken;
	LrgConditionFlows              flows;
	guint                          i;
	guint                          j;
	guint                          shaped;

	g_assert_true (lrg_condition_traits_init (&steel, NULL, (gpointer) "mild-steel", 1e-3));
	g_assert_false (lrg_condition_traits_init (&broken, NULL, (gpointer) "no-such-stuff", NAN));
	g_assert_true (isfinite (broken.warmth) && broken.warmth > 0.0);
	for (shaped = 0; shaped < 2; shaped++)
	{
		g_autoptr(LrgCondition) thing = shaped != 0 ? lrg_condition_new_on (kinds, shape, 0.0) : lrg_condition_new (kinds, 0.0, NAN);

		for (i = 0; i < G_N_ELEMENTS (odd); i++)
		{
			(void) lrg_condition_add (thing, WATER, NULL, 0.0, odd[i]);
			(void) lrg_condition_add (thing, WATER, nowhere, odd[i], 0.1);
			(void) lrg_condition_add (thing, 0, far_off, odd[i], odd[i]);
			(void) lrg_condition_add (thing, 1000, NULL, 0.0, 1.0);
			lrg_condition_set (thing, 0, odd[i]);
			lrg_condition_add_layer (thing, 0, far_off, odd[i], odd[i], odd[i]);
			lrg_condition_add_layer (thing, 1000, NULL, 0.0, 1.0, 0.0);
			(void) lrg_condition_wipe (thing, nowhere, odd[i], odd[i]);
			for (j = 0; j < G_N_ELEMENTS (odd); j++)
			{
				broken.capacity = broken.spread = broken.warmth = broken.corrosion = broken.thickness = odd[j];
				broken.uptake = broken.film = broken.puddle = broken.climb = broken.corrosion_power = odd[j];
				broken.sides = broken.critical = odd[j];
				lrg_condition_advance (thing, &broken, history, odd[j], lrg_condition_get_time (thing) + 1.0, &flows);
				g_assert_true (isfinite (flows.dried) && isfinite (flows.dripped));
			}
			lrg_condition_advance (thing, &steel, history, 0.0, odd[i], NULL);
			lrg_condition_set_detail (thing, i * 50);
			for (j = 0; j < 9; j++)
				g_assert_true (isfinite (lrg_condition_get (thing, j)));
			g_assert_cmpfloat (lrg_condition_get (thing, WATER), >=, 0.0);
			g_assert_true (isfinite (lrg_condition_get_thickness (thing, 1.0, 3)));
		}
	}
}

/* ==========================================================================
 * A world
 * ========================================================================== */

typedef struct
{
	LrgConditionKinds   *kinds;
	LrgConditionSurface *shirt;
	LrgConditionStore   *store;
	LrgConditionTraits   cotton;
	LrgConditionTraits   steel;
	guint                street;
} World;

static void
world_init (World   *world,
            gdouble  time)
{
	world->kinds = lrg_condition_kinds_new ();
	world->shirt = shirt_new (64);
	world->store = lrg_condition_store_new (world->kinds, time);
	world->street = lrg_condition_store_add_place (world->store);
	g_assert_true (lrg_condition_traits_init (&world->cotton, NULL, (gpointer) "cotton", 4e-4));
	g_assert_true (lrg_condition_traits_init (&world->steel, NULL, (gpointer) "mild-steel", 2e-3));
}

static void
world_clear (World *world)
{
	g_clear_object (&world->store);
	g_clear_object (&world->shirt);
	g_clear_object (&world->kinds);
}

static void
world_add (World    *world,
           guint32   id,
           gfloat    x,
           gfloat    z,
           gboolean  shirt,
           gboolean  open)
{
	LrgConditionThing thing = { 0 };

	thing.surface = world->shirt;
	thing.traits = shirt ? world->cotton : world->steel;
	thing.place = open ? world->street : 0;
	thing.shelter = open ? 0.0 : 1.0;
	thing.position[0] = x;
	thing.position[2] = z;
	lrg_condition_store_add (world->store, id, &thing);
}

/* A stain, seen from near, from afar, from near again; and a second one like it that
 * nobody ever looks at: in the end they are the same. */
static void
test_store_looking_changes_nothing (void)
{
	World                   world;
	const gfloat            at[3] = { 0.3f, -0.3f, 0.0f };
	gfloat                  eye[3] = { 0.0f, 0.0f, 1.0f };
	LrgConditionStats       stats;
	const LrgCondition     *seen;
	g_autoptr(LrgCondition) near_by = NULL;
	gdouble                 t = 0.0;
	guint                   i;

	world_init (&world, 0.0);
	world_add (&world, 5, 0.0f, 0.0f, TRUE, FALSE);
	world_add (&world, 6, 5000.0f, 0.0f, TRUE, FALSE);
	for (i = 0; i < 60; i++)
		lrg_condition_store_update (world.store, t += 1.0 / 60.0, eye, 3);
	for (i = 5; i <= 6; i++)
	{
		g_assert_cmpfloat_with_epsilon (lrg_condition_store_happen (world.store, i, WATER, at, 0.1, 0.012), 0.012, 1e-6);
		lrg_condition_store_add_layer (world.store, i, 2, at, 0.05, 0.002, 1.0);
	}
	g_assert_null (lrg_condition_store_look (world.store, 99));
	g_assert_cmpfloat (lrg_condition_store_happen (world.store, 99, WATER, at, 0.1, 0.012), ==, 0.0);

	/* it lands as finely as he sees it, at once: not in blocks */
	g_assert_cmpuint (lrg_condition_get_detail (lrg_condition_store_look (world.store, 5)), ==, 4096);
	g_assert_cmpuint (lrg_condition_get_detail (lrg_condition_store_look (world.store, 6)), ==, 64);
	for (i = 0; i < 60 * 20; i++)
		lrg_condition_store_update (world.store, t += 1.0 / 60.0, eye, 3);
	seen = lrg_condition_store_look (world.store, 5);
	g_assert_cmpuint (lrg_condition_get_detail (seen), ==, 4096);
	near_by = lrg_condition_copy (seen);

	/* he goes away, the detail goes, and he comes back after five minutes */
	for (i = 0; i < 60 * 60; i++)
	{
		eye[2] += 0.2f;
		lrg_condition_store_update (world.store, t += 1.0 / 60.0, eye, 3);
	}
	lrg_condition_store_get_stats (world.store, &stats);
	g_assert_cmpuint (stats.remembered, ==, 2);
	eye[2] = 5000.0f;
	for (i = 0; i < 100; i++)
		lrg_condition_store_update (world.store, t += 1.0, eye, 3);
	lrg_condition_store_get_stats (world.store, &stats);
	g_assert_cmpuint (stats.awake, ==, 0);
	eye[2] = 1.0f;
	for (i = 0; i < 120; i++)
		lrg_condition_store_update (world.store, t += 1.0 / 60.0, eye, 3);
	seen = lrg_condition_store_look (world.store, 5);
	g_assert_cmpuint (lrg_condition_get_detail (seen), ==, 4096);
	g_assert_cmpfloat (lrg_condition_store_get_fade (world.store, 5), >, 0.9);
	{
		/* the stain is where it was: the blood does not run */
		gdouble off = 0.0;
		gdouble all = 0.0;

		for (i = 0; i < 4096; i++)
		{
			off += fabs (lrg_condition_get_layer (seen, 0, (gint) i, NULL, NULL) - lrg_condition_get_layer (near_by, 0, (gint) i, NULL, NULL));
			all += lrg_condition_get_layer (near_by, 0, (gint) i, NULL, NULL);
		}
		g_test_message ("%.1f %% of the blood is elsewhere after coming back", 50.0 * off / all);
		g_assert_cmpfloat (0.5 * off / all, <, 0.08);
	}

	/* and the one nobody saw has as much of all of it; a little more water, for one
	 * record does not know that a stain grows */
	g_assert_cmpfloat_with_epsilon (all_water (lrg_condition_store_look (world.store, 6)),
	                                all_water (lrg_condition_store_look (world.store, 5)), 1.3e-3);
	g_assert_cmpfloat_with_epsilon (lrg_condition_get_layer (lrg_condition_store_look (world.store, 6), 0, -1, NULL, NULL),
	                                lrg_condition_get_layer (lrg_condition_store_look (world.store, 5), 0, -1, NULL, NULL), 3e-5);
	world_clear (&world);
}

/* Water leaves nothing: after a day nothing is remembered of it.  Blood stays. */
static void
test_store_forgets_what_time_explains (void)
{
	World             world;
	gfloat            eye[3] = { 0.0f, 0.0f, 3.0f };
	const gfloat      at[3] = { 0.3f, -0.3f, 0.0f };
	LrgConditionStats stats;
	gdouble           t = 0.0;
	guint             i;

	world_init (&world, 0.0);
	for (i = 0; i < 20; i++)
		world_add (&world, i, (gfloat) i * 0.1f, 0.0f, TRUE, FALSE);
	for (i = 0; i < 20; i++)
	{
		(void) lrg_condition_store_happen (world.store, i, WATER, at, 0.1, 0.012);
		if (i % 4 == 0)
			lrg_condition_store_add_layer (world.store, i, 2, at, 0.05, 0.002, 1.0);
	}
	for (i = 0; i < 400; i++)
		lrg_condition_store_update (world.store, t += 0.1, eye, 3);
	lrg_condition_store_get_stats (world.store, &stats);
	g_assert_cmpuint (stats.remembered, ==, 20);
	for (i = 0; i < 48; i++)
		lrg_condition_store_update (world.store, t += 1800.0, eye, 3);
	for (i = 0; i < 200; i++)
		lrg_condition_store_update (world.store, t += 1.0, eye, 3);
	lrg_condition_store_get_stats (world.store, &stats);
	g_test_message ("a day later %u of 20 are remembered, %" G_GUINT64_FORMAT " let go", stats.remembered, stats.explained);
	g_assert_cmpuint (stats.remembered, ==, 5);
	world_clear (&world);
}

/* Too little room: the oldest and largest go first, by steps, and what must be kept is. */
static void
test_store_budget (void)
{
	World             world;
	const gfloat      at[3] = { 0.3f, -0.3f, 0.0f };
	LrgConditionStats stats;
	gdouble           t = 0.0;
	guint             i;
	guint             k;

	world_init (&world, 0.0);
	lrg_condition_store_set_budget (world.store, 20000, 65536);
	for (i = 1; i <= 400; i++)
	{
		gfloat eye[3] = { 0.0f, 0.0f, 0.0f };

		eye[0] = (gfloat) i * 20.0f;
		world_add (&world, i, eye[0], 1.5f, TRUE, FALSE);
		for (k = 0; k < 4; k++)
			lrg_condition_store_update (world.store, t += 0.05, eye, 3);
		lrg_condition_store_add_layer (world.store, i, 2, at, 0.1, 0.004, 1.0);
		for (k = 0; k < 30; k++)
			lrg_condition_store_update (world.store, t += 0.1, eye, 3);
		if (i == 3)
			g_assert_true (lrg_condition_store_set_keep (world.store, 3, TRUE));
	}
	g_assert_false (lrg_condition_store_set_keep (world.store, 9999, TRUE));
	lrg_condition_store_get_stats (world.store, &stats);
	g_test_message ("%u remembered in %" G_GSIZE_FORMAT " bytes; %" G_GUINT64_FORMAT " made coarser, %" G_GUINT64_FORMAT " forgotten",
	                stats.remembered, stats.memory_bytes, stats.coarsened, stats.forgotten);
	g_assert_cmpuint (stats.memory_bytes, <, 20000 + 20 * stats.remembered + 2000);
	g_assert_cmpuint (stats.coarsened, >, 100);
	/* the last one is as it was, the first is not, the one to keep is */
	g_assert_cmpfloat_with_epsilon (lrg_condition_get_layer (lrg_condition_store_look (world.store, 400), 0, -1, NULL, NULL) * 0.64, 0.004, 1e-5);
	g_assert_cmpfloat_with_epsilon (lrg_condition_get_layer (lrg_condition_store_look (world.store, 3), 0, -1, NULL, NULL) * 0.64, 0.004, 1e-5);
	world_clear (&world);
}

/* Parts of the level go and come back; a save is loaded before or after them, without
 * a mod, or broken. */
static void
test_store_saves (void)
{
	World                        world;
	g_autoptr(GBytes)            save = NULL;
	g_autoptr(GBytes)            again = NULL;
	g_autoptr(GError)            error = NULL;
	const gfloat                 at[3] = { 0.3f, -0.3f, 0.0f };
	LrgConditionWeather          rainy;
	LrgConditionChannel          own = { "magic", "thaum", 0.0, 10.0, 1.0, 0.01, FALSE, FALSE, LRG_CONDITION_LAW_NONE, 0.0 };
	gdouble                      rust;
	gdouble                      water;
	gint                         magic;
	guint32                      state = 5;
	guint                        i;
	guint                        way;

	world_init (&world, 1000.0);
	magic = lrg_condition_kinds_add_channel (world.kinds, &own, NULL, NULL, NULL, &error);
	g_assert_no_error (error);
	lrg_condition_weather_init (&rainy);
	rainy.rain = 1e-3;
	rainy.humidity = 0.95;
	lrg_condition_store_set_weather (world.store, world.street, &rainy);
	for (i = 0; i < 50; i++)
		world_add (&world, 1000 + 7 * i, (gfloat) i, 0.0f, i % 2 == 0, i % 3 == 0);
	lrg_condition_store_update (world.store, 1600.0, NULL, 0);
	rainy.rain = 0.0;
	lrg_condition_store_set_weather (world.store, world.street, &rainy);
	for (i = 0; i < 50; i += 5)
	{
		(void) lrg_condition_store_happen (world.store, 1000 + 7 * i, WATER, at, 0.1, 0.012);
		(void) lrg_condition_store_happen (world.store, 1000 + 7 * i, (guint) magic, at, 0.1, 0.5);
	}
	lrg_condition_store_update (world.store, 30000.0, NULL, 0);
	rust = lrg_condition_get (lrg_condition_store_look (world.store, 1000 + 7 * 3), RUST);
	water = lrg_condition_get (lrg_condition_store_look (world.store, 1000 + 7 * 10), WATER);
	g_assert_cmpfloat (rust, >, 1e-7);

	g_assert_cmpuint (lrg_condition_history_get_n_spells (lrg_condition_store_get_history (world.store, world.street)), >=, 2);
	g_assert_null (lrg_condition_store_get_history (world.store, 12345));

	/* a part of the level goes */
	lrg_condition_store_remove (world.store, 1000 + 7 * 10, FALSE);
	g_assert_null (lrg_condition_store_look (world.store, 1000 + 7 * 10));
	world_add (&world, 1000 + 7 * 10, 10.0f, 0.0f, TRUE, FALSE);
	g_assert_cmpfloat_with_epsilon (lrg_condition_get (lrg_condition_store_look (world.store, 1000 + 7 * 10), WATER), water, 2e-4);
	lrg_condition_store_remove (world.store, 1000 + 7 * 10, FALSE);

	save = lrg_condition_store_save (world.store);
	g_test_message ("a save of 10 things and 2 places: %" G_GSIZE_FORMAT " bytes", g_bytes_get_size (save));

	for (way = 0; way < 3; way++)
	{
		World other;

		/* the things first, the save first, and a game without the channel, but with
		 * another one in its place */
		world_init (&other, 0.0);
		if (way == 2)
		{
			LrgConditionChannel new = own;

			new.name = "sorrow";
			g_assert_cmpint (lrg_condition_kinds_add_channel (other.kinds, &new, NULL, NULL, NULL, NULL), ==, magic);
		}
		for (i = 0; i < 50 && way != 1; i++)
			world_add (&other, 1000 + 7 * i, (gfloat) i, 0.0f, i % 2 == 0, i % 3 == 0);
		g_assert_true (lrg_condition_store_load (other.store, save, &error));
		g_assert_no_error (error);
		for (i = 0; i < 50 && way == 1; i++)
			world_add (&other, 1000 + 7 * i, (gfloat) i, 0.0f, i % 2 == 0, i % 3 == 0);
		if (way == 0)
			g_assert_cmpfloat_with_epsilon (lrg_condition_get (lrg_condition_store_look (other.store, 1000 + 7 * 3), RUST), rust, 1e-8);
		g_assert_cmpfloat_with_epsilon (lrg_condition_get (lrg_condition_store_look (other.store, 1000 + 7 * 10), WATER), water, 3e-4);
		i = (guint) lrg_condition_kinds_find_channel (other.kinds, "magic");
		g_assert_cmpfloat (lrg_condition_get (lrg_condition_store_look (other.store, 1000 + 7 * 10), i), >, 1.5);
		if (way == 2)
			g_assert_cmpfloat (lrg_condition_get (lrg_condition_store_look (other.store, 1000 + 7 * 10), (guint) magic), ==, 1.0);
		if (way == 0)
		{
			again = lrg_condition_store_save (other.store);
			g_assert_cmpfloat_with_epsilon ((gdouble) g_bytes_get_size (again), (gdouble) g_bytes_get_size (save), 40.0);
		}
		world_clear (&other);
	}

	/* broken ones change nothing */
	{
		gsize         size;
		const guint8 *data = g_bytes_get_data (save, &size);

		for (i = 0; i < 600; i++)
		{
			g_autofree guint8 *bad = g_memdup2 (data, size);
			g_autoptr(GBytes)  wrapped = NULL;
			gsize              length = i < 200 ? i * size / 200 : size;

			if (i >= 200)
				bad[exact_random (&state) % size] ^= (guint8) (1 + exact_random (&state) % 255);
			wrapped = g_bytes_new (bad, length);
			if (!lrg_condition_store_load (world.store, wrapped, &error))
			{
				g_assert_error (error, LRG_CONDITION_ERROR, LRG_CONDITION_ERROR_CORRUPT);
				g_clear_error (&error);
			}
			else
			{
				g_assert_cmpuint (i, >=, 200);
			}
			(void) lrg_condition_store_look (world.store, 1000);
		}
	}
	world_clear (&world);
}

/* A host, one who was there from the beginning, one who comes late. */
static void
test_store_players (void)
{
	World               host;
	World               first;
	World               late;
	guint64             had_first = 0;
	guint64             had_late = 0;
	const gfloat        eye[3] = { 10.0f, 0.0f, 3.0f };
	LrgConditionWeather rainy;
	guint32             state = 11;
	gdouble             t = 0.0;
	gsize               sent = 0;
	g_autoptr(GBytes)   joined = NULL;
	g_autoptr(GError)   error = NULL;
	guint               frame;
	guint               i;

	world_init (&host, 0.0);
	world_init (&first, 0.0);
	world_init (&late, 0.0);
	for (i = 0; i < 40; i++)
	{
		world_add (&host, i, (gfloat) i * 0.5f, 0.0f, i % 2 == 0, TRUE);
		world_add (&first, i, (gfloat) i * 0.5f, 0.0f, i % 2 == 0, TRUE);
		world_add (&late, i, (gfloat) i * 0.5f, 0.0f, i % 2 == 0, TRUE);
	}
	joined = lrg_condition_store_write_around (host.store, eye, 100.0, &had_first);
	g_assert_true (lrg_condition_store_apply (first.store, joined, &error));
	g_clear_pointer (&joined, g_bytes_unref);
	lrg_condition_weather_init (&rainy);
	rainy.rain = 5.0 / 3600.0;
	rainy.humidity = 0.9;
	lrg_condition_store_set_weather (host.store, host.street, &rainy);

	for (frame = 0; frame < 60 * 60; frame++)
	{
		t += 1.0 / 60.0;
		lrg_condition_store_update (host.store, t, eye, 3);
		lrg_condition_store_update (first.store, t, eye, 3);
		/* what still runs down is somewhere else for each of them: twenty seconds */
		if (exact_random (&state) % 40 == 0 && frame < 40 * 60)
		{
			const gfloat at[3] = { (exact_random (&state) % 80) / 100.0f, -(gfloat) (exact_random (&state) % 80) / 100.0f, 0.0f };

			if (exact_random (&state) % 3 == 0)
				lrg_condition_store_add_layer (host.store, exact_random (&state) % 40, 1, at, 0.05, 0.003, 1.0);
			else if (exact_random (&state) % 5 == 0)
				(void) lrg_condition_store_wipe (host.store, exact_random (&state) % 40, at, 0.05, 0.1);
			else
				(void) lrg_condition_store_happen (host.store, exact_random (&state) % 40, WATER, at, 0.06, 0.008);
		}
		if (frame % 6 == 0)
		{
			g_autoptr(GBytes) news = lrg_condition_store_write_news (host.store, eye, 100.0, &had_first);

			if (news != NULL)
			{
				sent += g_bytes_get_size (news);
				g_assert_true (lrg_condition_store_apply (first.store, news, &error));
				g_assert_no_error (error);
			}
		}
	}
	joined = lrg_condition_store_write_around (host.store, eye, 100.0, &had_late);
	g_assert_true (lrg_condition_store_load (late.store, joined, &error));
	g_assert_no_error (error);
	g_assert_null (lrg_condition_store_write_news (host.store, eye, 100.0, &had_late));
	g_test_message ("a minute with some fifty splashes: %" G_GSIZE_FORMAT " bytes; who comes then gets %" G_GSIZE_FORMAT, sent,
	                g_bytes_get_size (joined));
	for (i = 0; i < 40; i++)
	{
		const LrgCondition *a = lrg_condition_store_look (host.store, i);
		const LrgCondition *b = lrg_condition_store_look (first.store, i);
		const LrgCondition *c = lrg_condition_store_look (late.store, i);
		guint               k;

		/* who works it out in a long step has not the film that is running down in the
		 * rain: at the foot (3 nu q / g)^(1/3) thick (Nusselt), 0.055 mm */
		const gdouble       running = 1e3 * cbrt (3.0 * 1e-6 * rainy.rain * 0.8 * 1e-3 / 9.81);

		g_assert_cmpfloat_with_epsilon (all_water (b), all_water (a), 0.05 * all_water (a) + 0.64 * running);
		g_assert_cmpfloat_with_epsilon (all_water (c), all_water (a), 0.05 * all_water (a) + 0.64 * running);
		g_assert_cmpfloat_with_epsilon (lrg_condition_get (b, WATER), lrg_condition_get (a, WATER), 0.08 * lrg_condition_get (a, WATER) + 3e-4);
		g_assert_cmpuint (lrg_condition_get_n_layers (a), ==, lrg_condition_get_n_layers (b));
		g_assert_cmpuint (lrg_condition_get_n_layers (a), ==, lrg_condition_get_n_layers (c));
		for (k = 0; k < lrg_condition_get_n_layers (a); k++)
			g_assert_cmpfloat_with_epsilon (lrg_condition_get_layer (a, k, -1, NULL, NULL), lrg_condition_get_layer (b, k, -1, NULL, NULL), 4e-4);
	}

	/* nonsense from the wire */
	for (i = 0; i < 3000; i++)
	{
		guint8            bad[40];
		g_autoptr(GBytes) wrapped = NULL;
		guint             k;

		for (k = 0; k < sizeof bad; k++)
			bad[k] = (guint8) exact_random (&state);
		bad[0] = (guint8) "WCALO"[i % 5];
		wrapped = g_bytes_new (bad, 1 + i % sizeof bad);
		if (!lrg_condition_store_apply (late.store, wrapped, &error))
		{
			g_assert_nonnull (error);
			g_clear_error (&error);
		}
	}
	for (i = 0; i < 40; i++)
		g_assert_true (isfinite (lrg_condition_get (lrg_condition_store_look (late.store, i), WATER)));
	world_clear (&host);
	world_clear (&first);
	world_clear (&late);
}

/* The nearest spot of a grid, of the six sides of a box and of a surface without room for
 * boxes is the one that is found by looking at each, from near and from far. */
static void
test_surface_nearest (void)
{
	gfloat                         positions[72];
	gfloat                         texcoords[48];
	guint32                        indices[36];
	guint                          shape;
	GRand                         *rand = g_rand_new_with_seed (17);

	box_mesh (0.4f, 0.6f, 0.1f, positions, texcoords, indices);
	for (shape = 0; shape < 4; shape++)
	{
		g_autoptr(GError)              error = NULL;
		g_autoptr(LrgConditionSurface) surface = NULL;
		guint                          n;
		guint                          round;

		surface = shape == 0 ? lrg_condition_surface_new_grid (64, 64, 0.8, 0.8)
		          : shape == 1 ? lrg_condition_surface_new_grid (2, 200, 1e-3, 3.0)
		          : shape == 2 ? lrg_condition_surface_new_grid (2, 2, 1.0, 1.0)
		                       : lrg_condition_surface_new_mesh (positions, 72, NULL, indices, 36, 3000, &error);
		g_assert_no_error (error);
		g_assert_nonnull (surface);
		n = lrg_condition_surface_get_n_cells (surface);
		for (round = 0; round < 400; round++)
		{
			const gdouble reach = round % 4 == 0 ? 50.0 : round % 4 == 1 ? 1.0 : 0.4;
			gfloat        at[3];
			gfloat        nearest = G_MAXFLOAT;
			guint         best = 0;
			guint         i;

			for (i = 0; i < 3; i++)
				at[i] = (gfloat) g_rand_double_range (rand, -reach, reach);
			/* just as near to two of them, or to four */
			if (round % 8 == 7)
				at[0] = at[1] = at[2] = 0.0f;
			for (i = 0; i < n; i++)
			{
				gfloat p[3];
				gfloat d;

				g_assert_true (lrg_condition_surface_get_cell (surface, i, p, NULL));
				d = (p[0] - at[0]) * (p[0] - at[0]) + (p[1] - at[1]) * (p[1] - at[1]) + (p[2] - at[2]) * (p[2] - at[2]);
				if (d < nearest)
				{
					nearest = d;
					best = i;
				}
			}
			g_assert_cmpuint (lrg_condition_surface_find_cell (surface, at), ==, best);
		}
		{
			const gfloat odd[3] = { NAN, INFINITY, 1e30f };

			g_assert_cmpuint (lrg_condition_surface_find_cell (surface, odd), <, n);
		}
	}
	g_rand_free (rand);
}

/* A host that loads another world: who plays with him forgets the one that was, and has its
 * time; and what was on its way of the old one is not told any more. */
static void
test_store_host_loads (void)
{
	const gfloat      eye[3] = { 0.0f, 0.0f, 3.0f };
	const gfloat      at[3] = { 0.0f, 0.0f, 0.0f };
	World             host;
	World             guest;
	guint64           since = 0;
	g_autoptr(GBytes) old = NULL;
	g_autoptr(GBytes) sent = NULL;
	g_autoptr(GError) error = NULL;
	guint             i;

	world_init (&host, 0.0);
	world_init (&guest, 0.0);
	for (i = 0; i < 3; i++)
	{
		world_add (&host, i, 0.0f, 0.0f, FALSE, FALSE);
		world_add (&guest, i, 0.0f, 0.0f, FALSE, FALSE);
	}
	/* a save in which only the first one is worn */
	g_assert_cmpfloat (lrg_condition_store_happen (host.store, 0, 3, at, 0.1, 1e-5), >, 0.0);
	lrg_condition_store_update (host.store, 10.0, eye, 3);
	old = lrg_condition_store_save (host.store);
	/* then the second one, and the third after the guest came */
	(void) lrg_condition_store_happen (host.store, 1, 3, at, 0.1, 1e-5);
	lrg_condition_store_update (host.store, 100.0, eye, 3);
	sent = lrg_condition_store_write_around (host.store, eye, 100.0, &since);
	g_assert_true (lrg_condition_store_apply (guest.store, sent, &error));
	g_clear_pointer (&sent, g_bytes_unref);
	g_assert_cmpfloat (total (lrg_condition_store_look (guest.store, 1), 3), >, 0.0);
	(void) lrg_condition_store_happen (host.store, 2, 3, at, 0.1, 1e-5);

	g_assert_true (lrg_condition_store_load (host.store, old, &error));
	for (i = 1; i < 60; i++)
	{
		lrg_condition_store_update (host.store, 10.0 + i * 0.1, eye, 3);
		sent = lrg_condition_store_write_news (host.store, eye, 100.0, &since);
		if (sent != NULL)
			g_assert_true (lrg_condition_store_apply (guest.store, sent, &error));
		g_assert_no_error (error);
		g_clear_pointer (&sent, g_bytes_unref);
	}
	for (i = 0; i < 3; i++)
	{
		const gdouble his = total (lrg_condition_store_look (host.store, i), 3);
		const gdouble mine = total (lrg_condition_store_look (guest.store, i), 3);

		g_assert_cmpfloat ((his > 0.0), ==, (i == 0));
		g_assert_cmpfloat (fabs (his - mine), <=, 1e-3 * his);
	}
	/* once is enough */
	sent = lrg_condition_store_write_news (host.store, eye, 100.0, &since);
	g_assert_null (sent);
	world_clear (&host);
	world_clear (&guest);
}

/* What another player is told goes on here by the numbers of this game: where nothing dries
 * for the host, nothing dries for him. */
static void
test_store_settle (void)
{
	g_autoptr(LrgConditionSettings) settings = lrg_condition_settings_new ();
	const gfloat                    eye[3] = { 0.0f, 0.0f, 3.0f };
	const gfloat                    at[3] = { 0.0f, 0.0f, 0.0f };
	World                           host;
	World                           guest;
	guint64                         since = 0;
	g_autoptr(GError)               error = NULL;
	gdouble                         his;
	guint                           told = 0;
	guint                           i;

	world_init (&host, 0.0);
	world_init (&guest, 0.0);
	g_assert_true (lrg_condition_settings_apply_data (settings, "drying-speed: 0\n", -1, &error));
	lrg_condition_store_set_settings (host.store, settings);
	lrg_condition_store_set_settings (guest.store, settings);
	world_add (&host, 1, 0.0f, 0.0f, TRUE, FALSE);
	world_add (&guest, 1, 0.0f, 0.0f, TRUE, FALSE);
	(void) lrg_condition_store_happen (host.store, 1, FILM, at, 0.3, 0.005);
	/* the first word of it is lost: what comes is what it settled to */
	{
		g_autoptr(GBytes) lost = lrg_condition_store_write_news (host.store, eye, 100.0, &since);

		g_assert_nonnull (lost);
	}
	for (i = 1; i < 7200; i++)
	{
		g_autoptr(GBytes) news = NULL;

		lrg_condition_store_update (host.store, i * 0.5, eye, 3);
		lrg_condition_store_update (guest.store, i * 0.5, eye, 3);
		news = lrg_condition_store_write_news (host.store, eye, 100.0, &since);
		if (news == NULL)
			continue;
		g_assert_true (lrg_condition_store_apply (guest.store, news, &error));
		told++;
	}
	his = all_water (lrg_condition_store_look (host.store, 1));
	g_test_message ("told %u times; %.4f kg of water, and %.4f for the other", told, his, all_water (lrg_condition_store_look (guest.store, 1)));
	g_assert_cmpuint (told, >, 0);
	g_assert_cmpfloat (his, >, 0.004);
	g_assert_cmpfloat (fabs (all_water (lrg_condition_store_look (guest.store, 1)) - his), <, 0.02 * his);
	world_clear (&host);
	world_clear (&guest);
}

static void
count_gone (gpointer  count,
            GObject  *was)
{
	(void) was;
	(*(guint *) count)++;
}

/* A thing told anew again and again, each time with settings of its own: the store holds
 * those of the last time, and two things with the same ones do not lose them when one goes. */
static void
test_store_natures (void)
{
	World             world;
	LrgConditionThing thing = { 0 };
	guint             gone = 0;
	guint             i;

	world_init (&world, 0.0);
	thing.surface = world.shirt;
	thing.traits = world.cotton;
	for (i = 0; i < 200; i++)
	{
		g_autoptr(LrgConditionSettings) own = lrg_condition_settings_new ();

		g_object_set (own, "drying-speed", 1.0 + i, NULL);
		g_object_weak_ref (G_OBJECT (own), count_gone, &gone);
		thing.settings = own;
		lrg_condition_store_add (world.store, 1, &thing);
		lrg_condition_store_add (world.store, 2, &thing);
	}
	g_assert_cmpuint (gone, ==, 199);
	lrg_condition_store_remove (world.store, 1, FALSE);
	g_assert_cmpuint (gone, ==, 199);
	g_assert_cmpfloat (lrg_condition_store_happen (world.store, 2, FILM, NULL, 0.1, 0.05), >, 0.0);
	lrg_condition_store_update (world.store, 10.0, NULL, 0);
	lrg_condition_store_remove (world.store, 2, FALSE);
	g_assert_cmpuint (gone, ==, 200);
	world_clear (&world);
}

static GBytes *
zip (GByteArray *plain,
     gboolean    expand)
{
	g_autoptr(GConverter) converter = expand ? G_CONVERTER (g_zlib_decompressor_new (G_ZLIB_COMPRESSOR_FORMAT_RAW))
	                                         : G_CONVERTER (g_zlib_compressor_new (G_ZLIB_COMPRESSOR_FORMAT_RAW, 9));
	g_autoptr(GBytes)     in = g_byte_array_free_to_bytes (plain);
	g_autoptr(GError)     error = NULL;
	GBytes               *out = g_converter_convert_bytes (converter, in, &error);

	g_assert_no_error (error);
	return out;
}

static void
put_number (GByteArray *out,
            guint64     v)
{
	guint8 byte;

	for (; v >= 128; v >>= 7)
	{
		byte = (guint8) (v | 128);
		g_byte_array_append (out, &byte, 1);
	}
	byte = (guint8) v;
	g_byte_array_append (out, &byte, 1);
}

/* A small file that says the weather changed a hundred thousand times would take a hundred
 * times its size of memory: it is refused, and nothing is changed.  The same with a few
 * changes is taken, so that it is the number that is refused. */
static void
test_store_too_much (void)
{
	guint way;

	for (way = 0; way < 2; way++)
	{
		const guint            pieces = way == 0 ? 3 : 100000;
		const gsize            tail = 1 + 4 * (4 + LRG_CONDITION_N_EXTRA) + 1;
		World                  world;
		g_autoptr(GBytes)      saved = NULL;
		g_autoptr(GBytes)      plain = NULL;
		g_autoptr(GBytes)      small = NULL;
		g_autoptr(GBytes)      file = NULL;
		g_autoptr(GError)      error = NULL;
		GByteArray            *out = g_byte_array_new ();
		const guint8          *data;
		guint32                sum = 2166136261u;
		gsize                  size;
		gsize                  i;

		world_init (&world, 0.0);
		saved = lrg_condition_store_save (world.store);
		data = g_bytes_get_data (saved, &size);
		g_byte_array_append (out, data + 9, (guint) size - 9);
		plain = zip (out, TRUE);
		data = g_bytes_get_data (plain, &size);
		/* it ends with the last place: where it begins, no pieces, how it is now; and
		 * nothing that is remembered */
		g_assert_cmpuint (data[size - tail - 1], ==, 0);
		out = g_byte_array_new ();
		g_byte_array_append (out, data, (guint) (size - tail - 1));
		put_number (out, pieces);
		for (i = 1; i <= pieces; i++)
		{
			static const guint8 rest[13] = { 0 };

			put_number (out, 2 * i);
			g_byte_array_append (out, rest, sizeof rest);
		}
		g_byte_array_append (out, data + size - tail, (guint) tail);
		small = zip (out, FALSE);
		data = g_bytes_get_data (small, &size);
		for (i = 0; i < size; i++)
			sum = (sum ^ data[i]) * 16777619u;
		sum = GUINT32_TO_LE (sum);
		out = g_byte_array_new ();
		g_byte_array_append (out, g_bytes_get_data (saved, NULL), 5);
		g_byte_array_append (out, (const guint8 *) &sum, 4);
		g_byte_array_append (out, data, (guint) size);
		file = g_byte_array_free_to_bytes (out);
		g_assert_cmpint (lrg_condition_store_load (world.store, file, &error), ==, way == 0);
		if (way == 1)
			g_assert_error (error, LRG_CONDITION_ERROR, LRG_CONDITION_ERROR_CORRUPT);
		world_clear (&world);
	}
}

/* A thing that is new when an older save is loaded was there then: it dries from the first
 * second on, and not only when the time has come to where it was. */
static void
test_store_load_goes_back (void)
{
	const gfloat      at[3] = { 0.0f, 0.0f, 0.0f };
	World             world;
	g_autoptr(GBytes) old = NULL;
	gdouble           was;

	world_init (&world, 0.0);
	old = lrg_condition_store_save (world.store);
	lrg_condition_store_update (world.store, 1e6, NULL, 0);
	{
		LrgConditionThing thing = { 0 };

		thing.surface = world.shirt;
		thing.traits = world.cotton;
		thing.born = 1e6;
		lrg_condition_store_add (world.store, 1, &thing);
	}
	g_assert_true (lrg_condition_store_load (world.store, old, NULL));
	(void) lrg_condition_store_happen (world.store, 1, FILM, at, 0.1, 0.05);
	was = all_water (lrg_condition_store_look (world.store, 1));
	g_assert_cmpfloat (was, >, 0.0);
	lrg_condition_store_update (world.store, 36000.0, NULL, 0);
	g_assert_cmpfloat (all_water (lrg_condition_store_look (world.store, 1)), <, 0.5 * was);
	world_clear (&world);
}

/* ==========================================================================
 * What it costs (-m perf): numbers for docs/modules/substance/condition.org
 * ========================================================================== */

static gdouble
microseconds (gint64 since,
              guint  times)
{
	return (gdouble) (g_get_monotonic_time () - since) / times;
}

static void
perf_one (void)
{
	g_autoptr(LrgConditionKinds)    kinds = lrg_condition_kinds_new ();
	g_autoptr(LrgConditionHistory)  history = lrg_condition_history_new (0.0);
	const guint                     n = (guint) (EXACT_YEAR / EXACT_TICK);
	g_autofree LrgConditionWeather *all = exact_weather (n, 3);
	static const guint              sides[] = { 32, 64, 128 };
	LrgConditionTraits              cotton;
	LrgConditionTraits              steel;
	const gfloat                    at[3] = { 0.3f, -0.3f, 0.0f };
	guint                           i;
	guint                           k;
	gint64                          t0;

	(void) lrg_condition_traits_init (&cotton, NULL, (gpointer) "cotton", 4e-4);
	(void) lrg_condition_traits_init (&steel, NULL, (gpointer) "mild-steel", 2e-3);
	t0 = g_get_monotonic_time ();
	exact_tell (history, all, 0, n);
	g_print ("weather: a change %.1f us; a year in %u pieces\n", microseconds (t0, n), lrg_condition_history_get_n_spells (history));
	for (k = 0; k < G_N_ELEMENTS (sides); k++)
	{
		g_autoptr(LrgConditionSurface) shirt = shirt_new (sides[k]);
		g_autoptr(LrgCondition)        wet = lrg_condition_new_on (kinds, shirt, 0.0);
		g_autoptr(LrgCondition)        plain = lrg_condition_new_on (kinds, shirt, 0.0);
		g_autofree guint8             *pixels = g_malloc (256 * 256);
		static const guint             details[] = { 1, 64, 1024, 1u << 30 };

		(void) lrg_condition_add (wet, WATER, at, 0.1, 0.05);
		t0 = g_get_monotonic_time ();
		for (i = 1; i <= 500; i++)
			lrg_condition_advance (wet, &cotton, NULL, 1.0, i * 0.1, NULL);
		g_print ("%5u spots: memory without a stain %" G_GSIZE_FORMAT ", with %" G_GSIZE_FORMAT ", shape %" G_GSIZE_FORMAT
		         " bytes; a step of 0.1 s %.1f us\n", sides[k] * sides[k], lrg_condition_get_memory (plain), lrg_condition_get_memory (wet),
		         lrg_condition_surface_get_memory (shirt), microseconds (t0, 500));
		lrg_condition_add_layer (wet, 2, at, 0.08, 0.005, 1.0);
		t0 = g_get_monotonic_time ();
		for (i = 1; i <= 200; i++)
			lrg_condition_advance (wet, &cotton, NULL, 1.0, 50.0 + i * 0.1, NULL);
		g_print ("# ... with blood %.1f us\n", microseconds (t0, 200));
		t0 = g_get_monotonic_time ();
		for (i = 0; i < 100; i++)
			lrg_condition_fill_texture (wet, WATER, 1.0, 1.0, sides[k], sides[k], pixels);
		g_print ("# ... its picture %.1f us\n", microseconds (t0, 100));
		for (i = 0; i < G_N_ELEMENTS (details) && sides[k] == 64; i++)
		{
			g_autoptr(LrgCondition) kept = lrg_condition_copy (wet);
			g_autoptr(GBytes)       bytes = NULL;
			guint                   j;
			gdouble                 day;
			gdouble                 year;

			lrg_condition_set_detail (kept, details[i]);
			bytes = lrg_condition_to_bytes (kept);
			t0 = g_get_monotonic_time ();
			for (j = 0; j < 50; j++)
			{
				g_autoptr(LrgCondition) back = lrg_condition_new_from_bytes (kinds, shirt, 0.0, bytes, NULL);

				lrg_condition_advance (back, &steel, history, 0.0, EXACT_DAY, NULL);
			}
			day = microseconds (t0, 50);
			t0 = g_get_monotonic_time ();
			for (j = 0; j < 50; j++)
			{
				g_autoptr(LrgCondition) back = lrg_condition_new_from_bytes (kinds, shirt, 0.0, bytes, NULL);

				lrg_condition_advance (back, &steel, history, 0.0, EXACT_YEAR - 1e4, NULL);
			}
			year = microseconds (t0, 50);
			g_print ("   remembered in %4u spots: %" G_GSIZE_FORMAT " bytes; met again after a day %.1f us, after a year %.1f us\n",
			         lrg_condition_get_detail (kept), g_bytes_get_size (bytes), day, year);
		}
	}
}

/* A place with @n things on it, @people of them walking shirts; a share of the things
 * has been through something; @players look on.  A day of play, and what it costs. */
static void
on_saved (GObject      *source,
          GAsyncResult *result,
          gpointer      user_data)
{
	g_autoptr(GBytes) save = lrg_condition_store_save_finish (LRG_CONDITION_STORE (source), result, NULL);

	*(gboolean *) user_data = save != NULL;
}

static void
perf_world (const gchar *name,
            guint        n,
            guint        people,
            guint        players)
{
	gboolean done = FALSE;
	World             world;
	const guint       rooms = n / 40;
	const gfloat      side = sqrtf ((gfloat) n) * 2.5f;
	g_autofree gfloat *eyes = g_new0 (gfloat, 3 * players);
	guint32           state = 4;
	LrgConditionStats stats;
	LrgConditionWeather weather;
	gdouble           t = 0.0;
	gdouble           sum = 0.0;
	gint64            worst = 0;
	gint64            t0;
	guint             i;
	guint             hour;
	guint             happened = 0;
	g_autoptr(GBytes) save = NULL;
	g_autoptr(GError) error = NULL;

	world_init (&world, 0.0);
	for (i = 0; i < rooms; i++)
		(void) lrg_condition_store_add_place (world.store);
	for (i = 0; i < n + people; i++)
	{
		LrgConditionThing thing = { 0 };

		thing.surface = world.shirt;
		thing.traits = i % 3 == 0 ? world.steel : world.cotton;
		thing.place = i % 4 == 0 ? world.street : 2 + i % rooms;
		thing.shelter = i % 4 == 0 ? 0.0 : 1.0;
		thing.position[0] = (gfloat) (exact_random (&state) % 10000) / 10000.0f * side;
		thing.position[2] = (gfloat) (exact_random (&state) % 10000) / 10000.0f * side;
		lrg_condition_store_add (world.store, i, &thing);
	}
	for (i = 0; i < players; i++)
	{
		eyes[3 * i] = side * 0.5f + (gfloat) (i % 4) * 2.0f;
		eyes[3 * i + 2] = side * 0.5f + (gfloat) (i / 4) * 2.0f;
	}
	/* a day: each minute something happens to somebody, somewhere */
	for (hour = 0; hour < 24 * 6; hour++)
	{
		lrg_condition_weather_init (&weather);
		weather.temperature += 5.0 * sin (hour / 23.0);
		weather.rain = hour % 40 < 6 ? 1e-3 : 0.0;
		weather.humidity = hour % 40 < 6 ? 0.95 : 0.6;
		lrg_condition_store_set_weather (world.store, world.street, &weather);
		for (i = 0; i < rooms / 4; i++)
		{
			weather.temperature = 293.15 + (exact_random (&state) % 100) / 50.0;
			weather.rain = 0.0;
			lrg_condition_store_set_weather (world.store, 2 + exact_random (&state) % rooms, &weather);
		}
		for (i = 0; i < 10 * players; i++)
		{
			const guint  who = exact_random (&state) % 8 == 0 ? exact_random (&state) % (n + people) : exact_random (&state) % ((n + people) / 10);
			const gfloat at[3] = { (exact_random (&state) % 80) / 100.0f, -(gfloat) (exact_random (&state) % 80) / 100.0f, 0.0f };

			if (exact_random (&state) % 2 == 0)
				(void) lrg_condition_store_happen (world.store, who, WATER, at, 0.1, 0.02);
			else
				lrg_condition_store_add_layer (world.store, who, exact_random (&state) % 3, at, 0.08, 0.004, 1.0);
			happened++;
		}
		/* the players wander, so most of what happened is seen */
		for (i = 0; i < 40; i++)
		{
			guint k;

			for (k = 0; k < players; k++)
			{
				eyes[3 * k] = CLAMP (eyes[3 * k] + (gfloat) (exact_random (&state) % 100) / 10.0f - 4.95f, 0.0f, side);
				eyes[3 * k + 2] = CLAMP (eyes[3 * k + 2] + (gfloat) (exact_random (&state) % 100) / 10.0f - 4.95f, 0.0f, side);
			}
			lrg_condition_store_update (world.store, t += 15.0, eyes, 3 * players);
		}
	}
	lrg_condition_store_get_stats (world.store, &stats);
	g_print ("%s: %u things, %u people, %u players, %u places; %u things happened in a day\n", name, n, people, players, rooms + 2, happened);
	g_print ("  things %.0f kB (%.0f each), %u remembered in %.0f kB (%.0f each), %u awake in %.0f kB, weather %.0f kB\n",
	         stats.thing_bytes / 1e3, (gdouble) stats.thing_bytes / stats.things, stats.remembered, stats.memory_bytes / 1e3,
	         (gdouble) stats.memory_bytes / MAX (stats.remembered, 1), stats.awake, stats.awake_bytes / 1e3, stats.place_bytes / 1e3);
	g_print ("  %" G_GUINT64_FORMAT " let go because time undid it, %" G_GUINT64_FORMAT " made coarser, %" G_GUINT64_FORMAT " forgotten\n",
	         stats.explained, stats.coarsened, stats.forgotten);

	/* frames at 60 a second, in the rain, everybody walking */
	weather.rain = 1e-3;
	weather.humidity = 0.95;
	lrg_condition_store_set_weather (world.store, world.street, &weather);
	for (i = 0; i < 120; i++)
		lrg_condition_store_update (world.store, t += 1.0 / 60.0, eyes, 3 * players);
	for (i = 0; i < 1200; i++)
	{
		guint  k;
		gint64 took;

		for (k = 0; k < players; k++)
			eyes[3 * k] += 1.5f / 60.0f;
		if (i % 60 == 0)
			for (k = 0; k < players; k++)
			{
				const gfloat at[3] = { 0.4f, -0.4f, 0.0f };

				(void) lrg_condition_store_happen (world.store, exact_random (&state) % (n + people), WATER, at, 0.1, 0.02);
			}
		t0 = g_get_monotonic_time ();
		lrg_condition_store_update (world.store, t += 1.0 / 60.0, eyes, 3 * players);
		took = g_get_monotonic_time () - t0;
		sum += (gdouble) took;
		worst = MAX (worst, took);
	}
	lrg_condition_store_get_stats (world.store, &stats);
	g_print ("  a frame with %u awake in %.1f MB: %.0f us, worst %.0f us\n", stats.awake, (gdouble) stats.awake_bytes / 1e6, sum / 1200.0, (gdouble) worst);
	/* the rain makes two thousand of them wet, and all are drawn: asked in each frame */
	t0 = g_get_monotonic_time ();
	for (i = 0; i < 300; i++)
	{
		guint k;

		t += 1.0 / 60.0;
		lrg_condition_store_update (world.store, t, eyes, 3 * players);
		for (k = 0; k < 2000; k++)
			sum += lrg_condition_get (lrg_condition_store_look (world.store, k), WATER);
	}
	g_print ("  a frame that asks for 2000 of them in the rain: %.0f us\n", microseconds (t0, 300));
	for (i = 0; i < 3 * players; i++)
		eyes[i] = 1e6f;
	for (i = 0; i < 200; i++)
		lrg_condition_store_update (world.store, t += 1.0 / 60.0, eyes, 3 * players);
	t0 = g_get_monotonic_time ();
	for (i = 0; i < 600; i++)
		lrg_condition_store_update (world.store, t += 1.0 / 60.0, eyes, 3 * players);
	g_print ("  a frame with nobody near: %.1f us\n", microseconds (t0, 600));

	t0 = g_get_monotonic_time ();
	save = lrg_condition_store_save (world.store);
	g_print ("  save: %.1f kB in %.1f ms\n", g_bytes_get_size (save) / 1e3, microseconds (t0, 1000));
	t0 = g_get_monotonic_time ();
	lrg_condition_store_save_async (world.store, NULL, on_saved, &done);
	g_print ("  save on another thread: %.1f ms until the game goes on\n", microseconds (t0, 1000));
	while (!done)
		(void) g_main_context_iteration (NULL, TRUE);
	t0 = g_get_monotonic_time ();
	g_assert_true (lrg_condition_store_load (world.store, save, &error));
	g_print ("  loaded in %.1f ms\n", microseconds (t0, 1000));
	world_clear (&world);
}

/* 16 players in one street in the rain, who splash, bleed and wipe. */
static void
perf_network (void)
{
	World                host;
	guint64              had[16] = { 0 };
	gfloat               eyes[48];
	gsize                sent = 0;
	gsize                most = 0;
	gsize                joined = 0;
	guint32              state = 9;
	gdouble              t = 0.0;
	LrgConditionWeather  weather;
	guint                happened = 0;
	guint                frame;
	guint                i;

	world_init (&host, 0.0);
	for (i = 0; i < 700; i++)
		world_add (&host, i, (gfloat) (i % 100), (gfloat) (i / 100) * 2.0f, i % 2 == 0, TRUE);
	for (i = 0; i < 16; i++)
	{
		eyes[3 * i] = 30.0f + 2.0f * (gfloat) i;
		eyes[3 * i + 1] = 1.7f;
		eyes[3 * i + 2] = 6.0f;
	}
	lrg_condition_weather_init (&weather);
	weather.rain = 2e-3;
	weather.humidity = 0.95;
	for (frame = 0; frame < 60 * 120; frame++)
	{
		gsize second = 0;

		t += 1.0 / 60.0;
		/* the weather is told each ten seconds: more than any weather needs */
		if (frame % 600 == 0)
		{
			weather.wind = 1.0 + (exact_random (&state) % 100) / 50.0;
			lrg_condition_store_set_weather (host.store, host.street, &weather);
		}
		/* each player does something to something each two seconds */
		if (frame % 8 == 0 && exact_random (&state) % 16 < 16)
		{
			const gfloat at[3] = { (exact_random (&state) % 80) / 100.0f, -(gfloat) (exact_random (&state) % 80) / 100.0f, 0.0f };
			const guint  who = 230 + exact_random (&state) % 60;

			if (exact_random (&state) % 2 == 0)
				(void) lrg_condition_store_happen (host.store, who, WATER, at, 0.08, 0.02);
			else
				lrg_condition_store_add_layer (host.store, who, exact_random (&state) % 3, at, 0.05, 0.003, 1.0);
			happened++;
		}
		lrg_condition_store_update (host.store, t, eyes, 48);
		if (frame % 6 != 0)
			continue;
		for (i = 0; i < 16; i++)
		{
			g_autoptr(GBytes) news = lrg_condition_store_write_news (host.store, eyes + 3 * i, 60.0, &had[i]);

			if (news != NULL)
				second += g_bytes_get_size (news);
		}
		sent += second;
		most = MAX (most, second);
	}
	{
		g_autoptr(GBytes) late = lrg_condition_store_write_around (host.store, eyes, 60.0, NULL);

		joined = g_bytes_get_size (late);
	}
	g_print ("network: 16 players in the rain, %.1f things a second: %.0f bytes/s to each, %.1f kB/s from the host; most in a tenth of a "
	         "second %.0f bytes to each; who comes late gets %.1f kB\n", happened / 120.0, sent / 120.0 / 16.0, sent / 120.0 / 1e3, most / 16.0,
	         joined / 1e3);
	world_clear (&host);
}

static void
perf_all (void)
{
	if (!g_test_perf ())
	{
		g_test_skip ("prints what it costs with -m perf");
		return;
	}
	perf_one ();
	perf_world ("level", 2000, 20, 1);
	perf_world ("town", 20000, 200, 1);
	perf_world ("town", 20000, 200, 16);
	perf_network ();
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);

	/* a store takes what is switched on */
	g_assert_true (lrg_substance_parts_set_text (lrg_substance_parts_get_default (), "soaking, decay, heat, breaking", NULL));
	g_test_add_func ("/condition/kinds", test_kinds);
	g_test_add_func ("/condition/history", test_history);
	g_test_add_func ("/condition/surface", test_surface);
	g_test_add_func ("/condition/detail/amounts", test_detail_keeps_amounts);
	g_test_add_func ("/condition/detail/looks", test_detail_cannot_be_told);
	g_test_add_func ("/condition/time/one-step", test_time_in_one_step);
	g_test_add_func ("/condition/time/rust", test_rust_by_the_standard);
	g_test_add_func ("/condition/time/paint", test_rust_under_paint);
	g_test_add_func ("/condition/time/splash", test_splash);
	g_test_add_func ("/condition/time/slow-way", test_splash_against_the_slow_way);
	g_test_add_func ("/condition/layers", test_layers);
	g_test_add_func ("/condition/bytes", test_bytes);
	g_test_add_func ("/condition/pieces", test_pieces);
	g_test_add_func ("/condition/texture", test_texture);
	g_test_add_func ("/condition/extremes", test_extremes);
	g_test_add_func ("/condition/store/looking", test_store_looking_changes_nothing);
	g_test_add_func ("/condition/store/explained", test_store_forgets_what_time_explains);
	g_test_add_func ("/condition/store/budget", test_store_budget);
	g_test_add_func ("/condition/store/saves", test_store_saves);
	g_test_add_func ("/condition/store/players", test_store_players);
	g_test_add_func ("/condition/surface/nearest", test_surface_nearest);
	g_test_add_func ("/condition/store/host-loads", test_store_host_loads);
	g_test_add_func ("/condition/store/settle", test_store_settle);
	g_test_add_func ("/condition/store/natures", test_store_natures);
	g_test_add_func ("/condition/store/too-much", test_store_too_much);
	g_test_add_func ("/condition/store/load-goes-back", test_store_load_goes_back);
	g_test_add_func ("/condition/costs", perf_all);

	return g_test_run ();
}
