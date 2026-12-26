/* test-blood.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Drops, stains and pools of blood, without a level.
 */

#include <libregnum.h>
#include <string.h>

#include "lrg-physics-check.h"

static const gfloat origin[3] = { 0.0f, 0.0f, 0.0f };
static const gfloat up[3] = { 0.0f, 1.0f, 0.0f };

/* ==========================================================================
 * Published relations
 * ========================================================================== */

static void
test_drops (void)
{
	static const struct { gdouble feet, wide; } seen[] = { { 1.0, 13.8 }, { 2.0, 15.6 }, { 4.0, 17.0 }, { 8.0, 18.1 }, { 20.0, 19.2 } };
	gdouble width;
	gdouble length;
	guint   i;

	for (i = 0; i < G_N_ELEMENTS (seen); i++)
	{
		const gdouble v = lrg_blood_get_fall_speed (0.0506e-6, 0.3048 * seen[i].feet);

		lrg_blood_get_stain (0.0506e-6, v, G_PI_2, &width, &length);
		physics_check ("wounds", physics_words ("stain of a drop of 0.05 ml that fell %.0f feet on something smooth", seen[i].feet),
		               "MacDonell and Bialousz 1971, figure 3; law of Pasandideh-Fard et al. 1996", "mm", seen[i].wide, 1e3 * width, 0.1 * seen[i].wide);
		g_assert_cmpfloat (fabs (length - width), <, 1e-9);
	}
	/* the table of the law itself, and Tate's formula: no proof */
	g_assert_cmpfloat (fabs (lrg_blood_get_fall_speed (0.0506e-6, 200.0) - 7.65), <, 0.15);
	g_assert_cmpfloat (fabs (1e9 * lrg_blood_get_drop_volume (0.002) - 41.2), <, 0.5);
	/* aslant: width by length is the sine */
	lrg_blood_get_stain (0.03e-6, 4.0, G_PI / 6.0, &width, &length);
	g_assert_cmpfloat (fabs (width / length - 0.5), <, 0.001);
}

static void
test_fade (void)
{
	/* at 22 degrees three parts in ten go within an hour or two, the rest within a week */
	g_assert_cmpfloat (lrg_blood_get_fade (NULL, 0.0), ==, 0.0);
	g_assert_cmpfloat (lrg_blood_get_fade (NULL, 3600.0), >, 0.15);
	g_assert_cmpfloat (lrg_blood_get_fade (NULL, 3600.0), <, 0.30);
	g_assert_cmpfloat (lrg_blood_get_fade (NULL, 86400.0), >, 0.35);
	g_assert_cmpfloat (lrg_blood_get_fade (NULL, 60.0 * 86400.0), >, 0.99);
	{
		const gfloat white[3] = { 0.8f, 0.8f, 0.8f };
		const gfloat black[3] = { 0.01f, 0.01f, 0.01f };
		gfloat       thin[3];
		gfloat       thick[3];
		gfloat       hidden[3];
		gfloat       fresh[3];
		gfloat       old[3];

		lrg_blood_get_color (NULL, 0.15, 1.0, 0.0, white, fresh);
		lrg_blood_get_color (NULL, 0.02, 1.0, 0.0, white, thin);
		lrg_blood_get_color (NULL, 1.5, 1.0, 0.0, white, thick);
		lrg_blood_get_color (NULL, 0.15, 1.0, 0.0, black, hidden);
		lrg_blood_get_color (NULL, 0.15, 0.0, 0.8, white, old);
		g_assert_cmpfloat (thin[0], >, 3.0f * thick[0]);
		g_assert_cmpfloat (thick[0], <, 0.10f);
		g_assert_cmpfloat (hidden[0], <, 0.05f);
		/* brown: less red by its green than fresh */
		g_assert_cmpfloat (old[0] / old[1], <, 0.5f * fresh[0] / fresh[1]);
	}
}

static LrgWoundTrack
track_of (gdouble energy)
{
	LrgWoundTrack track;

	memset (&track, 0, sizeof track);
	track.outcome = LRG_WOUND_OUTCOME_THROUGH;
	track.entry[2] = 0.1f;
	track.energy_body = energy;
	track.speed_skin = 350.0;
	track.speed_out = 300.0;
	track.hole_in = 0.0040;
	track.hole_out = 0.0056;
	return track;
}

static void
test_spatter (void)
{
	const LrgWoundTrack track = track_of (120.0);
	const gfloat        in[3] = { 0.0f, 0.0f, 1.0f };
	const gfloat        out[3] = { 0.0f, 0.0f, -1.0f };
	g_autoptr(GArray)   drops = lrg_blood_make_spatter (NULL, &track, in, out, 7, 200);
	g_autoptr(GArray)   again = lrg_blood_make_spatter (NULL, &track, in, out, 7, 200);
	gdouble             fastest[2] = { 0.0, 0.0 };
	guint               n[2] = { 0, 0 };
	gdouble             volume = 0.0;
	guint               i;

	g_assert_cmpuint (drops->len, ==, again->len);
	g_assert_cmpint (memcmp (drops->data, again->data, drops->len * sizeof (LrgBloodDrop)), ==, 0);
	for (i = 0; i < drops->len; i++)
	{
		LrgBloodDrop *drop = &g_array_index (drops, LrgBloodDrop, i);
		const guint   back = drop->velocity[2] > 0.0f;
		const gdouble v = sqrt (drop->velocity[0] * drop->velocity[0] + drop->velocity[1] * drop->velocity[1] + drop->velocity[2] * drop->velocity[2]);

		n[back]++;
		fastest[back] = MAX (fastest[back], v);
		volume += drop->volume;
	}
	g_test_message ("%u forward up to %.0f m/s, %u back up to %.0f, %.2f ul", n[0], fastest[0], n[1], fastest[1], volume * 1e9);
	g_assert_cmpuint (n[0], >, n[1]);
	g_assert_cmpuint (n[1], >, 0);
	g_assert_cmpfloat (fastest[0], <=, 47.0 + 1e-6);
	g_assert_cmpfloat (fastest[1], <=, 24.0 + 1e-6);
	/* a drop of 0.3 mm at 30 m/s gets a metre far, not ten */
	{
		LrgBloodDrop fine = { { 0.0f, 1.5f, 0.0f }, { 30.0f, 0.0f, 0.0f }, 1.4e-11f };

		lrg_blood_drop_advance (&fine, NULL, 1.0);
		g_assert_cmpfloat (fine.position[0], <, 2.0f);
		g_assert_cmpfloat (fine.position[0], >, 0.1f);
	}
}

/* ==========================================================================
 * Floors
 * ========================================================================== */

static void
check_sum (LrgBloodFloor *floor)
{
	LrgBloodTotals t;

	lrg_blood_floor_get_totals (floor, &t);
	g_assert_cmpfloat (fabs (t.added - t.pools - t.stains - t.sunk - t.dried - t.taken), <, 2e-4 * t.added + 1e-9);
}

static void
test_pool (void)
{
	g_autoptr(LrgBloodFloor) floor = lrg_blood_floor_new (origin, up);
	const gfloat             at[3] = { 0.33f, 0.0f, 0.64f };
	gdouble                  area = 0.0;
	gdouble                  depth = 0.0;
	gdouble                  before;
	guint                    i;

	/* 50 ml within a minute, on tile */
	for (i = 0; i < 1200; i++)
	{
		lrg_blood_floor_pour (floor, at, 0.01, 50e-6 / 1200.0);
		lrg_blood_floor_advance (floor, 0.05);
	}
	for (i = 0; i < 600; i++)
		lrg_blood_floor_advance (floor, 0.05);
	lrg_blood_floor_get_pool (floor, &area, &depth);
	check_sum (floor);
	/* Smith, Nicloux and Brutin 2020: 1.44 +- 0.19 mm, 30 pools; pool-angle is fitted to it: no proof */
	g_test_message ("%.2f mm deep", 1e3 * depth);
	g_assert_cmpfloat (fabs (1e3 * depth - 1.44), <, 0.19);
	g_test_message ("%.0f cm2", 1e4 * area);
	before = area;
	/* its edge holds, then it has set */
	for (i = 0; i < 600; i++)
		lrg_blood_floor_advance (floor, 1.0);
	lrg_blood_floor_get_pool (floor, &area, NULL);
	g_assert_cmpfloat (fabs (area - before), <, 0.12 * before);
	check_sum (floor);
}

static void
test_drying (void)
{
	g_autoptr(LrgBloodFloor) floor = lrg_blood_floor_new (origin, up);
	const gfloat             at[3] = { 0.32f, 0.0f, 0.32f };
	LrgBloodTotals           t;
	gdouble                  hours = 0.0;
	guint                    i;

	/* the room of the paper: 23 degrees, a fifth as damp as it can be */
	lrg_blood_floor_set_air (floor, lrg_surface_drops_get_vapour_difference (296.0, 296.0, 0.20), 0.003);
	lrg_blood_floor_pour (floor, at, 0.05, 15e-6);
	for (i = 0; i < 100; i++)
		lrg_blood_floor_advance (floor, 0.1);
	do
	{
		lrg_blood_floor_advance (floor, 60.0);
		hours += 1.0 / 60.0;
		lrg_blood_floor_get_totals (floor, &t);
	}
	while (t.dried < 0.97 * 0.77 * t.added && hours < 100.0);
	physics_check ("wounds", "hours until a pool on a smooth floor is dry, 23 degrees, 20 % damp", "Smith, Nicloux and Brutin 2020: 8 h 37 min", "h", 8.6, hours, 2.6);
	lrg_blood_floor_advance (floor, 1e6);
	lrg_blood_floor_get_totals (floor, &t);
	/* put in, not worked out */
	g_assert_cmpfloat (fabs (100.0 * (t.pools + t.sunk) / t.added - 23.0), <, 1.0);
	check_sum (floor);
}

/* Minutes until so much blood on 1 cm2 of plastic is dry. */
static gdouble
minutes_dry (gdouble volume,
             gdouble temperature,
             gdouble humidity,
             gdouble transfer)
{
	g_autoptr(LrgBloodFloor) floor = lrg_blood_floor_new (origin, up);
	const gfloat             at[3] = { 0.32f, 0.0f, 0.32f };
	LrgBloodTotals           t;
	gdouble                  minutes = 0.0;

	lrg_blood_floor_set_air (floor, lrg_surface_drops_get_vapour_difference (temperature, temperature, humidity), transfer);
	lrg_blood_floor_pour (floor, at, 0.00564, volume);
	do
	{
		lrg_blood_floor_advance (floor, 15.0);
		minutes += 0.25;
		lrg_blood_floor_get_totals (floor, &t);
	}
	while (t.dried < 0.97 * 0.77 * t.added && minutes < 3000.0);
	return minutes;
}

/* How long small stains take, by how thick they are and by the air (Van Oorshot, McArdle,
 * Goodwin and others: 15 and 30 ul on 1 cm2 of plastic). */
static void
test_small (void)
{
	const gdouble thin = minutes_dry (15e-9, 295.0, 0.60, 0.003);
	const gdouble thick = minutes_dry (30e-9, 295.0, 0.60, 0.003);
	const gdouble cold = minutes_dry (15e-9, 277.0, 0.60, 0.003);
	const gdouble hot = minutes_dry (15e-9, 313.0, 0.40, 0.003);
	const gdouble windy = minutes_dry (15e-9, 295.0, 0.60, 0.02);

	g_test_message ("15 ul %.0f min, 30 ul %.0f, cold %.0f, hot %.0f, in wind %.0f", thin, thick, cold, hot, windy);
	physics_check ("wounds", "minutes until 15 ul of blood on 1 cm2 are dry, 22 degrees, 60 % damp", "van Oorshot et al., DNA transfer: 54.1 to 73.1", "min", 63.6, thin, 19.0);
	physics_check ("wounds", "the same at 4 degrees, by that", "van Oorshot et al.: half times 19.7 (13.5 to 36.1) by 8.3 min", "", 2.37, cold / thin, 1.2);
	physics_check ("wounds", "the same at 40 degrees, 40 % damp, by that", "van Oorshot et al.: half times 4.2 (2.8 to 8.1) by 8.3 min", "", 0.51, hot / thin, 0.3);
	/* from as large a face as much water goes in a time: twice as much blood takes twice as
	 * long here, and hardly longer there */
	physics_off ("wounds", "30 ul on as much, by 15 ul", "van Oorshot et al.: 63.1 to 81.7 by 54.1 to 73.1 min", "", 1.14, thick / thin, 0.25, 0.9);
	/* damper air is slower, wind faster */
	g_assert_cmpfloat (minutes_dry (15e-9, 295.0, 0.90, 0.003), >, 2.0 * thin);
	g_assert_cmpfloat (windy, <, 0.5 * thin);
}

/* Tile lets it stand, soil drinks it, carpet is between them. */
static void
test_floors (void)
{
	static const gchar *const names[] = { "tile", "oak", "carpet", "soil" };
	gdouble                   sunk[4];
	gdouble                   area[4];
	guint                     i;
	guint                     k;

	for (i = 0; i < 4; i++)
	{
		g_autoptr(LrgBloodFloor) floor = lrg_blood_floor_new (origin, up);
		const gfloat             at[3] = { 0.30f, 0.0f, 0.30f };
		LrgBloodTotals           t;

		g_assert_true (lrg_blood_floor_set_material (floor, names[i]));
		for (k = 0; k < 600; k++)
		{
			lrg_blood_floor_pour (floor, at, 0.01, 20e-6 / 600.0);
			lrg_blood_floor_advance (floor, 0.1);
		}
		lrg_blood_floor_advance (floor, 60.0);
		lrg_blood_floor_get_totals (floor, &t);
		lrg_blood_floor_get_pool (floor, &area[i], NULL);
		sunk[i] = t.sunk / t.added;
		g_test_message ("%s: %.0f %% sunk, %.0f cm2 of pool", names[i], 100.0 * sunk[i], 1e4 * area[i]);
		check_sum (floor);
	}
	g_assert_cmpfloat (sunk[0], <, 0.05);
	g_assert_cmpfloat (sunk[1], <, sunk[2]);
	g_assert_cmpfloat (sunk[1], <, sunk[3]);
	g_assert_cmpfloat (sunk[2], >, 0.3);
	g_assert_cmpfloat (sunk[3], >, 0.3);
	{
		/* boards: it runs along their joints; a wall has stains and no pools */
		g_autoptr(LrgBloodFloor) boards = lrg_blood_floor_new (origin, up);
		g_autoptr(LrgBloodFloor) wall = lrg_blood_floor_new (origin, (const gfloat[3]) { 0.0f, 0.0f, 1.0f });
		const gfloat             at[3] = { 0.30f, 0.0f, 0.30f };
		const gfloat             fast[3] = { 1.0f, 0.0f, -6.0f };
		const gfloat             spacing[2] = { 0.0f, 0.0625f };
		LrgSubstance            *oak = lrg_substance_library_get (lrg_substance_library_get_default (), "oak", NULL);
		gfloat                   corner[3];
		gfloat                   along[3];
		guint                    version = 0;
		gdouble                  pool = 1.0;

		lrg_blood_floor_set_substance (boards, lrg_substance_ask, oak);
		lrg_blood_floor_set_joints (boards, spacing, 0.002, 0.002);
		lrg_blood_floor_pour (boards, at, 0.02, 10e-6);
		lrg_blood_floor_advance (boards, 5.0);
		check_sum (boards);
		g_assert_cmpuint (lrg_blood_floor_get_n_tiles (boards), >=, 1);
		g_assert_true (lrg_blood_floor_get_tile (boards, 0, corner, along, &version));
		g_assert_cmpuint (version, >, 0);
		g_assert_cmpfloat (along[0], ==, 1.0f);
		g_assert_false (lrg_blood_floor_get_tile (boards, 1000, NULL, NULL, NULL));
		for (k = 0; k < 10; k++)
			lrg_blood_floor_add_drop (wall, at, fast, 40e-9);
		lrg_blood_floor_advance (wall, 5.0);
		lrg_blood_floor_get_pool (wall, &pool, NULL);
		g_assert_cmpfloat (pool, ==, 0.0);
		g_assert_cmpuint (lrg_blood_floor_get_n_stains (wall), ==, 10);
		check_sum (wall);
	}
	{
		g_autoptr(LrgBloodFloor) floor = lrg_blood_floor_new (origin, up);

		g_assert_false (lrg_blood_floor_set_material (floor, "cheese of the moon"));
	}
}

/* What is dark round a place, as a picture of 2 mm to a pixel: how far it reaches to the
 * four sides, m, and its outline by that of a circle as large.  LRG_TEST_BLOOD_ROUND names
 * a file for the eye. */
static gdouble
outline_of (LrgBloodFloor *blood,
            const gfloat  *at,
            guint          number,
            gdouble       *far)
{
	const guint        side = 512;
	const guint        all = 640;
	const gdouble      pixel = LRG_BLOOD_TILE / side;
	g_autofree guint8 *dark = g_malloc0 (all * all);
	g_autofree guint8 *rgb = g_malloc (3 * all * all);
	guint              area = 0;
	guint              edge = 0;
	guint              t;
	gint               x;
	gint               y;

	memset (rgb, 205, 3 * all * all);
	memset (far, 0, 4 * sizeof (gdouble));
	for (t = 0; t < lrg_blood_floor_get_n_tiles (blood); t++)
	{
		g_autofree guint8 *color = g_malloc0 (4 * side * side);
		gfloat             corner[3];

		lrg_blood_floor_get_tile (blood, t, corner, NULL, NULL);
		lrg_blood_floor_draw_tile (blood, t, side, 0, side, color, NULL, NULL);
		for (y = 0; y < (gint) side; y++)
			for (x = 0; x < (gint) side; x++)
			{
				const guint8 *c = color + 4 * (y * side + x);
				const gint    px = (gint) floor ((corner[0] - at[0]) / pixel) + x + (gint) all / 2;
				const gint    py = (gint) floor ((corner[2] - at[2]) / pixel) + y + (gint) all / 2;
				guint         k;

				if (px < 0 || py < 0 || px >= (gint) all || py >= (gint) all)
					continue;
				for (k = 0; k < 3; k++)
					rgb[3 * (py * all + px) + k] = (guint8) ((c[3] * c[k] + (255 - c[3]) * 205) / 255);
				dark[py * all + px] = c[3] > 100;
			}
	}
	for (y = 1; y < (gint) all - 1; y++)
		for (x = 1; x < (gint) all - 1; x++)
		{
			const guint8 *d = dark + y * all + x;

			if (!*d)
				continue;
			area++;
			edge += (d[1] == 0) + (d[-1] == 0) + (d[all] == 0) + (d[-(gint) all] == 0);
			far[0] = MAX (far[0], (x - (gint) all / 2) * pixel);
			far[1] = MAX (far[1], ((gint) all / 2 - x) * pixel);
			far[2] = MAX (far[2], (y - (gint) all / 2) * pixel);
			far[3] = MAX (far[3], ((gint) all / 2 - y) * pixel);
		}
	if (g_getenv ("LRG_TEST_BLOOD_ROUND") != NULL)
	{
		g_autofree gchar *path = g_strdup_printf ("%s-%u.ppm", g_getenv ("LRG_TEST_BLOOD_ROUND"), number);
		FILE             *file = fopen (path, "wb");

		g_assert_nonnull (file);
		fprintf (file, "P6 %u %u 255\n", all, all);
		fwrite (rgb, 3, all * all, file);
		fclose (file);
	}
	/* stairs along a circle are 8 r long */
	return area > 0 ? edge / (8.0 * sqrt (area / G_PI)) : 0.0;
}

/* Blood goes to all sides alike, also over the border of two tiles of ours; and a pool on
 * tiles with joints is round and no star.
 *
 * No floor is level: ours has hills of half a millimetre, and a pool is one and a half
 * deep, so that one pool alone may reach twice as far to one side as to the other, on tile
 * as on carpet.  Over many places there must be no side it likes better: the mean of that
 * is nought within what chance leaves: 2.6 standard errors, one in a hundred. */
static void
test_round (void)
{
	static const struct { const gchar *material; gfloat joint; gdouble volume; guint n; } floors[] = {
		{ "tile", 0.0f, 60e-6, 12 }, { "carpet", 0.0f, 60e-6, 12 }, { "tile", 0.0f, 300e-6, 1 }, { "tile", 0.2f, 300e-6, 1 }
	};
	gboolean good = TRUE;
	guint    i;
	guint    j;
	guint    k;

	for (i = 0; i < G_N_ELEMENTS (floors); i++)
	{
		gdouble sum[2] = { 0.0, 0.0 };
		gdouble squares[2] = { 0.0, 0.0 };
		gdouble worst = 0.0;

		for (j = 0; j < floors[i].n; j++)
		{
			g_autoptr(LrgBloodFloor) floor = lrg_blood_floor_new (origin, up);
			/* the first is on a border */
			const gfloat             at[3] = { 0.64f + 0.83f * (gfloat) j, 0.0f, 0.30f + 0.47f * (gfloat) (j % 5) };
			const gfloat             joints[2] = { floors[i].joint, floors[i].joint };
			gdouble                  far[4];
			gdouble                  outline;

			lrg_blood_floor_set_material (floor, floors[i].material);
			if (floors[i].joint > 0.0f)
				lrg_blood_floor_set_joints (floor, joints, 0.004, 0.002);
			for (k = 0; k < 120; k++)
			{
				lrg_blood_floor_pour (floor, at, 0.02, floors[i].volume / 120.0);
				lrg_blood_floor_advance (floor, 0.5);
			}
			lrg_blood_floor_advance (floor, 60.0);
			outline = outline_of (floor, at, 100 * i + j, far);
			worst = MAX (worst, outline);
			for (k = 0; k < 2; k++)
			{
				const gdouble more = log (far[2 * k] / far[2 * k + 1]);

				sum[k] += more;
				squares[k] += more * more;
			}
			check_sum (floor);
		}
		g_test_message ("%s, joints %.1f: %u pools, the raggedest outline %.2f of a circle's", floors[i].material, floors[i].joint, floors[i].n, worst);
		good = good && worst < 1.25;
		for (k = 0; k < 2 && floors[i].n > 1; k++)
		{
			const gdouble n = floors[i].n;
			const gdouble mean = sum[k] / n;
			const gdouble error = sqrt ((squares[k] / n - mean * mean) / (n - 1.0));

			g_test_message ("  further to one side by %+.0f %%, chance leaves %.0f %%", 100.0 * mean, 100.0 * error);
			good = good && fabs (mean) < 2.6 * error;
		}
	}
	g_assert_true (good);
}

static void
test_marks (void)
{
	g_autoptr(LrgBloodFloor)    floor = lrg_blood_floor_new (origin, up);
	g_autoptr(LrgWoundSettings) few = lrg_wound_settings_new ();
	const gfloat                fall[3] = { 0.0f, -4.0f, 0.0f };
	gfloat                      at[3] = { 0.1f, 0.0f, 0.1f };
	const gfloat                ahead[3] = { 1.0f, 0.0f, 0.0f };
	const gfloat                size[2] = { 0.29f, 0.105f };
	gdouble                     carried = 0.0;
	gdouble                     last;
	guint                       i;

	lrg_blood_floor_add_drop (floor, at, fall, 40e-9);
	g_assert_cmpuint (lrg_blood_floor_get_n_stains (floor), ==, 1);
	/* drop by drop at one place: a pool */
	for (i = 0; i < 20; i++)
	{
		lrg_blood_floor_add_drop (floor, at, fall, 40e-9);
		lrg_blood_floor_advance (floor, 0.5);
	}
	lrg_blood_floor_get_pool (floor, &last, NULL);
	g_assert_cmpfloat (last, >, 1e-4);
	check_sum (floor);
	/* through a pool, and then steps that get fainter */
	at[0] = 0.5f;
	lrg_blood_floor_pour (floor, at, 0.08, 30e-6);
	lrg_blood_floor_advance (floor, 1.0);
	lrg_blood_floor_press (floor, LRG_BLOOD_PRINT_SOLE, at, ahead, size, &carried);
	g_assert_cmpfloat (carried, >, 1e-4);
	last = carried;
	for (i = 0; i < 4; i++)
	{
		at[0] += 0.7f;
		lrg_blood_floor_press (floor, LRG_BLOOD_PRINT_SOLE, at, ahead, size, &carried);
		g_assert_cmpfloat (carried, <, last);
		last = carried;
	}
	g_assert_cmpuint (lrg_blood_floor_get_n_stains (floor), >=, 5);
	check_sum (floor);
	/* the oldest go first */
	g_object_set (few, "most-stains", 16, NULL);
	{
		g_autoptr(LrgBloodFloor) small = lrg_blood_floor_new (origin, up);

		lrg_blood_floor_set_settings (small, few);
		for (i = 0; i < 100; i++)
		{
			at[0] = 0.05f * (gfloat) i;
			lrg_blood_floor_add_drop (small, at, fall, 10e-9);
		}
		g_assert_cmpuint (lrg_blood_floor_get_n_stains (small), ==, 16);
		check_sum (small);
	}
}

/* A step of a millisecond and one of half a second come to about the same. */
static void
test_steps (void)
{
	static const gdouble steps[] = { 0.001, 1.0 / 60.0, 0.5 };
	gdouble              area[3];
	guint                i;

	for (i = 0; i < 3; i++)
	{
		g_autoptr(LrgBloodFloor) floor = lrg_blood_floor_new (origin, up);
		const gfloat             at[3] = { 0.3f, 0.0f, 0.3f };
		gdouble                  t;

		for (t = 0.0; t < 6.0 - 1e-9; t += steps[i])
		{
			lrg_blood_floor_pour (floor, at, 0.01, 10e-6 * steps[i] / 6.0);
			lrg_blood_floor_advance (floor, steps[i]);
		}
		for (t = 0.0; t < 4.0; t += 0.1)
			lrg_blood_floor_advance (floor, 0.1);
		lrg_blood_floor_get_pool (floor, &area[i], NULL);
		g_test_message ("step %g s: %.1f cm2", steps[i], 1e4 * area[i]);
	}
	g_assert_cmpfloat (fabs (area[2] - area[1]), <, 0.25 * area[1]);
	g_assert_cmpfloat (fabs (area[0] - area[1]), <, 0.25 * area[1]);
}

static void
test_odd (void)
{
	static const gdouble     odd[] = { 0.0, -1.0, 1e-30, 1e30, NAN, INFINITY };
	g_autoptr(LrgBloodFloor) floor = lrg_blood_floor_new (origin, up);
	const gfloat             nowhere[3] = { NAN, 0.0f, 0.0f };
	const gfloat             fall[3] = { 0.0f, -4.0f, 0.0f };
	const gfloat             at[3] = { -1000.0f, 0.0f, 1000.0f };
	guint                    i;

	for (i = 0; i < G_N_ELEMENTS (odd); i++)
	{
		gdouble      carried = odd[i];
		gfloat       bent[3];
		const gfloat size[2] = { (gfloat) odd[i], 0.1f };
		gdouble      w;
		gdouble      l;

		bent[0] = bent[1] = bent[2] = (gfloat) odd[i];
		lrg_blood_floor_add_drop (floor, at, fall, odd[i] > 1.0 ? 1e-9 : odd[i]);
		lrg_blood_floor_add_drop (floor, nowhere, fall, 1e-8);
		lrg_blood_floor_add_drop (floor, at, bent, 1e-8);
		lrg_blood_floor_pour (floor, at, odd[i], 1e-9);
		lrg_blood_floor_press (floor, LRG_BLOOD_PRINT_SMEAR, at, bent, size, &carried);
		lrg_blood_floor_advance (floor, odd[i]);
		lrg_blood_get_stain (odd[i], odd[i], odd[i], &w, &l);
		g_assert_true (isfinite (w) && isfinite (l));
		g_assert_true (isfinite (lrg_blood_get_fall_speed (odd[i], odd[i])));
		g_assert_true (isfinite (lrg_blood_get_drop_volume (odd[i])));
	}
	check_sum (floor);
}

static void
test_save (void)
{
	g_autoptr(LrgBloodFloor) a = lrg_blood_floor_new (origin, up);
	g_autoptr(LrgBloodFloor) b = lrg_blood_floor_new (origin, up);
	const gfloat             at[3] = { 0.01f, 0.0f, 0.3f };
	const gfloat             fall[3] = { 1.0f, -4.0f, 0.5f };
	g_autoptr(GBytes)        bytes = NULL;
	g_autoptr(GError)        error = NULL;
	LrgBloodTotals           one;
	LrgBloodTotals           two;
	const guint8            *data;
	gsize                    size;
	guint                    i;

	lrg_blood_floor_pour (a, at, 0.03, 12e-6);
	lrg_blood_floor_add_drop (a, up, fall, 20e-9);
	for (i = 0; i < 20; i++)
		lrg_blood_floor_advance (a, 0.1);
	bytes = lrg_blood_floor_save (a);
	data = g_bytes_get_data (bytes, &size);
	g_test_message ("%" G_GSIZE_FORMAT " bytes", size);
	g_assert_true (lrg_blood_floor_load (b, bytes, &error));
	g_assert_no_error (error);
	lrg_blood_floor_advance (a, 100.0);
	lrg_blood_floor_advance (b, 100.0);
	lrg_blood_floor_get_totals (a, &one);
	lrg_blood_floor_get_totals (b, &two);
	g_assert_cmpfloat (fabs (one.pools - two.pools), <, 0.01 * one.pools);
	g_assert_cmpfloat (fabs (one.stains - two.stains), <, 1e-9);
	for (i = 0; i < size; i += MAX (size / 200, 1))
	{
		g_autofree guint8 *copy = g_memdup2 (data, size);
		g_autoptr(GBytes)  odd = NULL;

		copy[i] ^= 0x55;
		odd = g_bytes_new (copy, i % 3 == 0 ? i : size);
		if (lrg_blood_floor_load (b, odd, NULL))
			lrg_blood_floor_advance (b, 0.1);
	}
}

#define FLOOR_FORMAT "(yddddda(iiayayayayay)a(dddddddddyyu))"

static gboolean
load_parts (LrgBloodFloor   *floor,
            GVariantBuilder *tiles,
            GVariantBuilder *stains)
{
	g_autoptr(GVariant) all = g_variant_ref_sink (g_variant_new (FLOOR_FORMAT, (guchar) 1, 0.0, 0.0, 0.0, 0.0, 0.0, tiles, stains));
	g_autoptr(GBytes)   bytes = g_variant_get_data_as_bytes (all);

	return lrg_blood_floor_load (floor, bytes, NULL);
}

/* A save that nobody wrote: a stain of a kilometre would be gone through for minutes with
 * the first rain, and two tiles of one place counted twice. */
static void
test_load_limits (void)
{
	static const struct { gdouble u; gdouble half; guint kind; gboolean good; } marks[] = {
		{ 0.1, 0.004, 0, TRUE }, { 0.1, 1e4, 0, FALSE }, { 0.1, 0.0, 0, FALSE }, { 1e30, 0.004, 0, FALSE }, { 0.1, 1e4, 1, FALSE }, { 0.1, -1.0, 0, FALSE }
	};
	g_autoptr(LrgBloodFloor) floor = lrg_blood_floor_new (origin, up);
	const gfloat             at[3] = { 0.3f, 0.0f, 0.3f };
	GVariantBuilder          tiles;
	GVariantBuilder          stains;
	guint                    i;

	for (i = 0; i < G_N_ELEMENTS (marks); i++)
	{
		g_variant_builder_init (&tiles, G_VARIANT_TYPE ("a(iiayayayayay)"));
		g_variant_builder_init (&stains, G_VARIANT_TYPE ("a(dddddddddyyu)"));
		g_variant_builder_add (&stains, "(dddddddddyyu)", marks[i].u, 0.1, marks[i].half, marks[i].half, 0.0, 1e-3, 1e-3, 0.0, 1.0, (guchar) marks[i].kind, (guchar) 0, 1u);
		g_assert_cmpint (load_parts (floor, &tiles, &stains), ==, marks[i].good);
	}
	lrg_blood_floor_pour (floor, at, 0.01, 1e-6);
	{
		g_autoptr(GBytes)       bytes = lrg_blood_floor_save (floor);
		g_autoptr(GVariant)     all = g_variant_ref_sink (g_variant_new_from_bytes (G_VARIANT_TYPE (FLOOR_FORMAT), bytes, FALSE));
		g_autoptr(GVariant)     list = g_variant_get_child_value (all, 6);
		g_autoptr(GVariant)     tile = g_variant_get_child_value (list, 0);

		for (i = 1; i < 3; i++)
		{
			guint k;

			g_variant_builder_init (&tiles, G_VARIANT_TYPE ("a(iiayayayayay)"));
			g_variant_builder_init (&stains, G_VARIANT_TYPE ("a(dddddddddyyu)"));
			for (k = 0; k < i; k++)
				g_variant_builder_add_value (&tiles, tile);
			g_assert_cmpint (load_parts (floor, &tiles, &stains), ==, i == 1);
		}
	}
}

/* There is room for so many tiles; what was washed away gives its own back, and when all
 * are taken the oldest goes, never what lies there since just now. */
static void
test_reuse (void)
{
	g_autoptr(LrgBloodFloor) floor = lrg_blood_floor_new (origin, up);
	const gfloat             fall[3] = { 0.0f, -3.0f, 0.0f };
	const gfloat             middle[3] = { 25.0f, 0.0f, 25.0f };
	gfloat                   corner[3];
	gfloat                   last[3] = { 0.0f, 0.0f, 0.0f };
	gboolean                 found = FALSE;
	guint                    most;
	guint                    i;

	for (i = 0; i < 1000; i++)
	{
		last[0] = 1.28f * (gfloat) (i % 40) + 0.3f;
		last[2] = 1.28f * (gfloat) (i / 40) + 0.3f;
		lrg_blood_floor_add_drop (floor, last, fall, 5e-8);
	}
	most = lrg_blood_floor_get_n_tiles (floor);
	g_assert_cmpuint (most, <=, 256);
	for (i = 0; i < most && !found; i++)
	{
		g_assert_true (lrg_blood_floor_get_tile (floor, i, corner, NULL, NULL));
		found = last[0] >= corner[0] - 0.65f && last[0] <= corner[0] + 0.65f && last[2] >= corner[2] - 0.65f && last[2] <= corner[2] + 0.65f;
	}
	g_assert_true (found);
	check_sum (floor);
	for (i = 0; i < 100; i++)
		lrg_blood_floor_rain (floor, middle, 100.0, 0.01);
	for (i = 0; i < 20; i++)
		lrg_blood_floor_advance (floor, 1.0);
	g_test_message ("%u tiles and %u stains after the rain, of %u", lrg_blood_floor_get_n_tiles (floor), lrg_blood_floor_get_n_stains (floor), most);
	g_assert_cmpuint (lrg_blood_floor_get_n_tiles (floor), ==, 0);
	g_assert_cmpuint (lrg_blood_floor_get_n_stains (floor), ==, 0);
	check_sum (floor);
}

/* A picture is painted again when its version is another one: not for ever, once all is dry. */
static void
test_still (void)
{
	g_autoptr(LrgBloodFloor) floor = lrg_blood_floor_new (origin, up);
	const gfloat             at[3] = { 0.3f, 0.0f, 0.3f };
	const gfloat             fall[3] = { 0.0f, -4.0f, 0.0f };
	guint                    first = 0;
	guint                    second = 0;
	guint                    i;

	lrg_blood_floor_add_drop (floor, at, fall, 20e-9);
	lrg_blood_floor_pour (floor, at, 0.02, 2e-6);
	for (i = 0; i < 400; i++)
		lrg_blood_floor_advance (floor, 3600.0);
	g_assert_true (lrg_blood_floor_get_tile (floor, 0, NULL, NULL, &first));
	/* it is looked at again every twenty seconds */
	for (i = 0; i < 200; i++)
		lrg_blood_floor_advance (floor, 1.0);
	g_assert_true (lrg_blood_floor_get_tile (floor, 0, NULL, NULL, &second));
	g_assert_cmpuint (first, ==, second);
}

/* Rain takes it away: fresh blood first, what has set last; on a wall as on a floor. */
static void
test_rain (void)
{
	static const gdouble ages[] = { 5.0, 3600.0 };
	const gfloat         at[3] = { 0.30f, 0.0f, 0.30f };
	gdouble              left[2];
	guint                i;
	guint                k;

	for (i = 0; i < G_N_ELEMENTS (ages); i++)
	{
		g_autoptr(LrgBloodFloor) floor = lrg_blood_floor_new (origin, up);
		LrgBloodTotals           t;

		for (k = 0; k < 200; k++)
		{
			lrg_blood_floor_pour (floor, at, 0.01, 20e-6 / 200.0);
			lrg_blood_floor_advance (floor, 0.05);
		}
		lrg_blood_floor_advance (floor, ages[i]);
		/* a shower of 5 mm, in millimetres */
		for (k = 0; k < 5; k++)
		{
			lrg_blood_floor_rain (floor, at, 0.5, 1e-3);
			lrg_blood_floor_advance (floor, 60.0);
		}
		lrg_blood_floor_get_totals (floor, &t);
		left[i] = (t.pools + t.sunk) / t.added;
		g_test_message ("%.0f s old: %.0f %% left after 5 mm of rain", ages[i], 100.0 * left[i]);
		check_sum (floor);
	}
	g_assert_cmpfloat (left[0], <, 0.25);
	g_assert_cmpfloat (left[1], >, left[0]);
	{
		/* nothing it does not reach, and nothing odd */
		g_autoptr(LrgBloodFloor) floor = lrg_blood_floor_new (origin, up);
		const gfloat             far[3] = { 40.0f, 0.0f, 40.0f };
		LrgBloodTotals           t;

		lrg_blood_floor_pour (floor, at, 0.02, 10e-6);
		lrg_blood_floor_advance (floor, 1.0);
		lrg_blood_floor_rain (floor, far, 0.5, 2e-3);
		lrg_blood_floor_rain (floor, at, 0.5, 0.0);
		lrg_blood_floor_rain (floor, at, -1.0, 1e-3);
		lrg_blood_floor_rain (floor, at, NAN, NAN);
		lrg_blood_floor_get_totals (floor, &t);
		g_assert_cmpfloat (t.taken, <, 1e-9);
		check_sum (floor);
	}
}

/* A picture for the eye: LRG_TEST_BLOOD_PICTURE names the file. */
static void
test_picture (void)
{
	g_autoptr(LrgBloodFloor) floor = lrg_blood_floor_new (origin, up);
	const gchar             *path = g_getenv ("LRG_TEST_BLOOD_PICTURE");
	const guint              side = 256;
	g_autofree guint8       *color = g_malloc0 (4 * side * side);
	const gfloat             at[3] = { 0.35f, 0.0f, 0.4f };
	gfloat                   fall[3] = { 0.0f, -4.5f, 0.0f };
	guint                    i;
	guint                    covered = 0;

	lrg_blood_floor_set_material (floor, g_getenv ("LRG_TEST_BLOOD_FLOOR") != NULL ? g_getenv ("LRG_TEST_BLOOD_FLOOR") : "tile");
	for (i = 0; i < 300; i++)
	{
		lrg_blood_floor_pour (floor, at, 0.01, 40e-6 / 300.0);
		lrg_blood_floor_advance (floor, 0.1);
	}
	for (i = 0; i < 9; i++)
	{
		const gfloat p[3] = { 0.08f + 0.06f * (gfloat) i, 0.0f, 0.10f + 0.03f * (gfloat) (i % 3) };

		fall[0] = 1.2f * (gfloat) i;
		lrg_blood_floor_add_drop (floor, p, fall, 45e-9);
	}
	if (g_getenv ("LRG_TEST_BLOOD_AGE") != NULL)
		lrg_blood_floor_advance (floor, g_ascii_strtod (g_getenv ("LRG_TEST_BLOOD_AGE"), NULL));
	{
		const guint  big = path != NULL ? 1024 : side;
		const gint64 begin = g_get_monotonic_time ();

		g_free (color);
		color = g_malloc0 (4 * big * big);
		lrg_blood_floor_draw_tile (floor, 0, big, 0, big, color, NULL, NULL);
		g_test_message ("%u x %u in %.1f ms", big, big, 1e-3 * (gdouble) (g_get_monotonic_time () - begin));
		for (i = 0; i < big * big; i++)
			covered += color[4 * i + 3] > 128;
		g_assert_cmpfloat ((gdouble) covered / (big * big), >, 0.02);
		g_assert_cmpfloat ((gdouble) covered / (big * big), <, 0.5);
		if (path != NULL)
		{
			FILE *file = fopen (path, "wb");

			g_assert_nonnull (file);
			fprintf (file, "P6 %u %u 255\n", big, big);
			for (i = 0; i < big * big; i++)
			{
				const gfloat a = (gfloat) color[4 * i + 3] / 255.0f;
				guint        k;

				for (k = 0; k < 3; k++)
					fputc ((gint) (a * (gfloat) color[4 * i + k] + (1.0f - a) * 205.0f), file);
			}
			fclose (file);
		}
	}
}

int
main (int    argc,
      char **argv)
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/blood/drops", test_drops);
	g_test_add_func ("/blood/fade", test_fade);
	g_test_add_func ("/blood/spatter", test_spatter);
	g_test_add_func ("/blood/pool", test_pool);
	g_test_add_func ("/blood/drying", test_drying);
	g_test_add_func ("/blood/small", test_small);
	g_test_add_func ("/blood/floors", test_floors);
	g_test_add_func ("/blood/round", test_round);
	g_test_add_func ("/blood/rain", test_rain);
	g_test_add_func ("/blood/marks", test_marks);
	g_test_add_func ("/blood/steps", test_steps);
	g_test_add_func ("/blood/odd", test_odd);
	g_test_add_func ("/blood/save", test_save);
	g_test_add_func ("/blood/load-limits", test_load_limits);
	g_test_add_func ("/blood/reuse", test_reuse);
	g_test_add_func ("/blood/still", test_still);
	g_test_add_func ("/blood/picture", test_picture);
	return g_test_run ();
}
