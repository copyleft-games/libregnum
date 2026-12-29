/* test-air-sound.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * How sound travels: losses in air, round edges and through walls against
 * published numbers, ways round corners and echoes against geometry, joined
 * rooms against the energy balance, kept responses against Eyring, room modes
 * and each other, and LrgAirSound: levels, octaves, pitch, ears, no clicks.
 * Runs on the processor, without a display or an audio device.
 */

#include <glib.h>
#include <glib/gstdio.h>
#include <math.h>
#include <string.h>
#include <libregnum.h>
#include "lrg-physics-check.h"
#include "lrg-test-pace.h"

#define RATE  48000u
#define SPEED 343.2

/* ==========================================================================
 * Places
 * ========================================================================== */

static guint
box (LrgAirGrid *grid,
     gfloat      x0,
     gfloat      y0,
     gfloat      z0,
     gfloat      x1,
     gfloat      y1,
     gfloat      z1,
     guint       material)
{
	const gfloat half[3] = { 0.5f * (x1 - x0), 0.5f * (y1 - y0), 0.5f * (z1 - z0) };
	gfloat       m[16];

	lrg_math3d_identity (m);
	m[12] = 0.5f * (x0 + x1);
	m[13] = 0.5f * (y0 + y1);
	m[14] = 0.5f * (z0 + z1);
	return lrg_air_grid_add_box (grid, half, m, material);
}

/* Slabs around the inside @a to @b. */
static void
room (LrgAirGrid   *grid,
      const gfloat *a,
      const gfloat *b,
      gfloat        t,
      guint         material)
{
	box (grid, a[0] - t, a[1] - t, a[2] - t, a[0], b[1] + t, b[2] + t, material);
	box (grid, b[0], a[1] - t, a[2] - t, b[0] + t, b[1] + t, b[2] + t, material);
	box (grid, a[0] - t, a[1] - t, a[2] - t, b[0] + t, a[1], b[2] + t, material);
	box (grid, a[0] - t, b[1], a[2] - t, b[0] + t, b[1] + t, b[2] + t, material);
	box (grid, a[0] - t, a[1] - t, a[2] - t, b[0] + t, b[1] + t, a[2], material);
	box (grid, a[0] - t, a[1] - t, b[2], b[0] + t, b[1] + t, b[2] + t, material);
}

static guint
flat_material (LrgAirGrid *grid,
               gfloat      absorption,
               gfloat      mass)
{
	g_autoptr(LrgAirMaterial) material = lrg_air_material_new ("test wall");
	gfloat                    bands[LRG_AIR_N_BANDS];
	guint                     b;

	for (b = 0; b < LRG_AIR_N_BANDS; b++)
		bands[b] = absorption;
	lrg_air_material_set_absorption (material, bands);
	lrg_air_material_set_wall_mass (material, mass);
	return lrg_air_grid_add_material (grid, material);
}

/* One closed room of 6 x 3 x 4.5 m inside, with walls that swallow the same
 * share of every octave. */
static LrgAirSnapshot *
one_room (gfloat absorption)
{
	const gfloat          min[3] = { 0.0f, 0.0f, 0.0f };
	const gfloat          size[3] = { 8.0f, 5.0f, 6.5f };
	const gfloat          a[3] = { 1.0f, 1.0f, 1.0f };
	const gfloat          b[3] = { 7.0f, 4.0f, 5.5f };
	g_autoptr(LrgAirGrid) grid = lrg_air_grid_new (min, size, 0.125f);

	/* nothing gets out of it: no layer round it that takes waves */
	lrg_air_grid_set_open_sides (grid, LRG_AIR_SIDE_NONE);
	room (grid, a, b, 0.25f, flat_material (grid, absorption, 200.0f));
	lrg_air_grid_update (grid);
	return lrg_air_grid_ref_snapshot (grid);
}

/* Two rooms of 5 x 2.5 x 4 m side by side along x, with a wall of 20 cm
 * between them and a door of 0.9 x 2 m in it at z = 1.45 to 2.35.  The leaf is
 * @out_door, switched off. */
static LrgAirGrid *
two_rooms (guint *out_door)
{
	const gfloat min[3] = { 0.0f, 0.0f, 0.0f };
	const gfloat size[3] = { 12.0f, 4.0f, 6.0f };
	const gfloat a[3] = { 0.8f, 0.5f, 1.0f };
	const gfloat b[3] = { 11.0f, 3.0f, 5.0f };
	LrgAirGrid  *grid = lrg_air_grid_new (min, size, 0.125f);
	const guint  wall = flat_material (grid, 0.1f, 240.0f);
	const guint  wood = flat_material (grid, 0.1f, 12.0f);

	room (grid, a, b, 0.25f, wall);
	box (grid, 5.8f, 0.5f, 1.0f, 6.0f, 3.0f, 1.45f, wall);
	box (grid, 5.8f, 0.5f, 2.35f, 6.0f, 3.0f, 5.0f, wall);
	box (grid, 5.8f, 2.5f, 1.45f, 6.0f, 3.0f, 2.35f, wall);
	*out_door = box (grid, 5.88f, 0.5f, 1.45f, 5.92f, 2.5f, 2.35f, wood);
	lrg_air_grid_set_shape_enabled (grid, *out_door, FALSE);
	lrg_air_grid_update (grid);
	return grid;
}

/* The furnished flat of examples/data/air. */
static LrgAirGrid *
furnished_flat (LrgWorld3D **out_world)
{
	const gfloat           min[3] = { -3.0f, -0.5f, -6.0f };
	const gfloat           size[3] = { 20.0f, 6.0f, 18.0f };
	g_autofree gchar      *path = NULL;
	g_autoptr(LrgLevel)    level = NULL;
	g_autoptr(GError)      error = NULL;
	LrgAirGrid            *grid;
	const gchar           *places[] = { "examples/data/air", "../examples/data/air", "../../../../examples/data/air" };
	guint                  i;

	for (i = 0; i < G_N_ELEMENTS (places) && path == NULL; i++)
	{
		g_autofree gchar *there = g_build_filename (places[i], "flat-furnished.rlevel", NULL);

		if (g_file_test (there, G_FILE_TEST_IS_REGULAR))
			path = g_steal_pointer (&there);
	}
	g_assert_nonnull (path);
	*out_world = lrg_world3d_new ();
	level = lrg_level_load_world3d (path, *out_world, &error);
	g_assert_no_error (error);
	grid = lrg_air_grid_new (min, size, 0.125f);
	lrg_air_grid_sync_world (grid, *out_world);
	lrg_air_grid_update (grid);
	return grid;
}

static const gfloat shot_at[3] = { 3.3f, 1.4f, 6.7f };

static const struct
{
	const gchar *name;
	gfloat       at[3];
} walk[4] = {
	{ "in the bathroom", { 2.5f, 1.6f, 6.1f } },
	{ "corridor, 4 m", { 6.4f, 1.6f, 4.8f } },
	{ "corridor, 8 m", { 11.2f, 1.6f, 4.8f } },
	{ "round the corner", { 13.2f, 1.6f, 1.6f } }
};

static const struct
{
	gfloat  at[3];
	guint   where;                 /* bathroom, corridor, round its corner, the next room */
	gdouble level[3];              /* 500 Hz, 1 and 2 kHz */
} ears[] = {
	{ { 2.5f, 1.6f, 6.1f }, 0, { 8.1, 6.6, 7.5 } },
	{ { 2.2f, 1.6f, 7.2f }, 0, { 3.8, 2.9, 2.7 } },
	{ { 2.7f, 1.2f, 6.6f }, 0, { 8.6, 5.2, 8.1 } },
	{ { 6.4f, 1.6f, 4.8f }, 1, { -2.1, -5.7, -8.0 } },
	{ { 11.2f, 1.6f, 4.8f }, 1, { -7.8, -12.4, -16.0 } },
	{ { 5.6f, 1.4f, 5.0f }, 1, { 0.7, -4.6, -6.0 } },
	{ { 7.2f, 1.7f, 4.6f }, 1, { -1.7, -7.4, -9.5 } },
	{ { 10.2f, 1.4f, 4.6f }, 1, { -4.8, -12.2, -14.9 } },
	{ { 12.2f, 1.7f, 5.0f }, 1, { -6.5, -12.1, -16.0 } },
	{ { 8.8f, 1.6f, 4.8f }, 1, { -4.7, -9.0, -10.6 } },
	{ { 13.2f, 1.6f, 1.6f }, 2, { -10.5, -17.6, -22.4 } },
	{ { 13.0f, 1.4f, 2.4f }, 2, { -8.8, -16.7, -20.3 } },
	{ { 12.9f, 1.5f, 3.2f }, 2, { -8.9, -16.2, -21.3 } },
	{ { 5.6f, 1.6f, 8.4f }, 3, { -10.4, -17.7, -22.3 } },
	{ { 4.8f, 1.4f, 7.6f }, 3, { -9.8, -17.3, -21.8 } }
};

/* The flat with what its waves say in cells of 12.5 cm times 2^@level, from the
 * shot to all ears (the places of the walk are among them): the work of half a
 * minute of one processor, kept for the tests that look at it. */
static LrgAirGrid *
measured_flat (guint             level,
               LrgAirResponses **out_responses)
{
	static LrgWorld3D      *world;
	static LrgAirGrid      *grid;
	static LrgAirResponses *stores[2];

	if (grid == NULL)
		grid = furnished_flat (&world);
	if (stores[level] == NULL)
	{
		g_autoptr(LrgAirSnapshot) snap = lrg_air_grid_ref_snapshot (grid);
		guint                     i;

		stores[level] = lrg_air_responses_new ();
		lrg_air_responses_add_place (stores[level], shot_at);
		for (i = 0; i < G_N_ELEMENTS (ears); i++)
			lrg_air_responses_add_place (stores[level], ears[i].at);
		g_assert_true (lrg_air_responses_measure (stores[level], snap, level, 0, 0.5f, 0.0f, LRG_AIR_BACKEND_CPU, NULL, NULL));
	}
	*out_responses = stores[level];
	return grid;
}

/* ==========================================================================
 * Measuring
 * ========================================================================== */

/* In place, @n a power of two. */
static void
fourier (gdouble *re,
         gdouble *im,
         guint    n)
{
	guint i;
	guint j = 0;
	guint length;

	for (i = 1; i < n; i++)
	{
		guint bit = n >> 1;

		for (; j & bit; bit >>= 1)
			j ^= bit;
		j ^= bit;
		if (i < j)
		{
			gdouble t = re[i];

			re[i] = re[j];
			re[j] = t;
			t = im[i];
			im[i] = im[j];
			im[j] = t;
		}
	}
	for (length = 2; length <= n; length *= 2)
	{
		const gdouble step = -2.0 * G_PI / length;

		for (j = 0; j < length / 2; j++)
		{
			const gdouble c = cos (step * j);
			const gdouble s = sin (step * j);

			for (i = j; i < n; i += length)
			{
				const guint   k = i + length / 2;
				const gdouble x = re[k] * c - im[k] * s;
				const gdouble y = re[k] * s + im[k] * c;

				re[k] = re[i] - x;
				im[k] = im[i] - y;
				re[i] += x;
				im[i] += y;
			}
		}
	}
}

/* The mean of |X|^2 in each octave from 63 Hz to 8 kHz, in decibels. */
static void
octaves (const gfloat *x,
         guint         n,
         gdouble      *out)
{
	const guint         size = 131072;
	g_autofree gdouble *re = g_new0 (gdouble, size);
	g_autofree gdouble *im = g_new0 (gdouble, size);
	guint               b;
	guint               i;

	for (i = 0; i < MIN (n, size); i++)
		re[i] = x[i];
	fourier (re, im, size);
	for (b = 0; b < LRG_AIR_N_BANDS; b++)
	{
		const gdouble f = 62.5 * (1u << b);
		const guint   first = (guint) ceil (f / G_SQRT2 * size / RATE);
		const guint   last = (guint) floor (f * G_SQRT2 * size / RATE);
		gdouble       sum = 0.0;

		for (i = first; i <= last; i++)
			sum += re[i] * re[i] + im[i] * im[i];
		out[b] = 10.0 * log10 (sum / (last - first + 1) + 1e-30);
	}
}

/* Decibels of the loudest @ms milliseconds. */
static gdouble
loudest (const gfloat *x,
         guint         n,
         guint         ms)
{
	const guint window = ms * RATE / 1000u;
	gdouble     sum = 0.0;
	gdouble     most = 0.0;
	guint       i;

	for (i = 0; i < n; i++)
	{
		sum += (gdouble) x[i] * x[i];
		if (i >= window)
			sum -= (gdouble) x[i - window] * x[i - window];
		most = MAX (most, sum);
	}
	return 10.0 * log10 (most / window + 1e-30);
}

/* Seconds for 60 dB, from the fall between -5 and -25 dB of what is left. */
static gdouble
decay_time (const gfloat *x,
            guint         n,
            gdouble       f)
{
	/* an octave, by two band-passes of the second order in a row */
	const gdouble       w = 2.0 * G_PI * f / RATE;
	const gdouble       alpha = sin (w) / (2.0 * 1.6);
	const gdouble       b0 = alpha / (1.0 + alpha);
	const gdouble       a1 = -2.0 * cos (w) / (1.0 + alpha);
	const gdouble       a2 = (1.0 - alpha) / (1.0 + alpha);
	g_autofree gdouble *y = g_new (gdouble, n);
	guint               pass;
	guint               i;
	guint               t5 = 0;
	guint               t25 = 0;

	for (i = 0; i < n; i++)
		y[i] = x[i];
	for (pass = 0; pass < 2; pass++)
	{
		gdouble x1 = 0.0;
		gdouble x2 = 0.0;
		gdouble y1 = 0.0;
		gdouble y2 = 0.0;

		for (i = 0; i < n; i++)
		{
			const gdouble in = y[i];
			const gdouble v = b0 * (in - x2) - a1 * y1 - a2 * y2;

			x2 = x1;
			x1 = in;
			y2 = y1;
			y1 = v;
			y[i] = v;
		}
	}
	for (i = n - 1u; i > 0; i--)
		y[i - 1u] = y[i - 1u] * y[i - 1u] + (i == n - 1u ? 0.0 : y[i]);
	for (i = 0; i < n - 1u; i++)
	{
		if (t5 == 0 && y[i] < y[0] * pow (10.0, -0.5))
			t5 = i;
		if (t25 == 0 && y[i] < y[0] * pow (10.0, -2.5))
			t25 = i;
	}
	g_assert_cmpuint (t25, >, t5);
	return (t25 - t5) * 3.0 / RATE;
}

/* The energy from 700 Hz on against what is below, in decibels: how bright it
 * is. */
static gdouble
brightness (const gdouble *level)
{
	gdouble sum[2] = { 0.0, 0.0 };
	guint   b;

	for (b = 0; b < LRG_AIR_N_BANDS; b++)
		sum[b / 4u] += pow (10.0, 0.1 * level[b]) * (1u << b);
	return 10.0 * log10 (sum[1] / sum[0]);
}

static LrgAirSound *
still_sound (LrgAirGrid      *grid,
             LrgAirResponses *responses,
             const gfloat    *listener,
             LrgAirEars       ears)
{
	LrgAirSound *sound = lrg_air_sound_new (RATE, 40);

	lrg_air_sound_set_offline (sound, TRUE);
	lrg_air_sound_set_live (sound, 0.0f, 0.5f, 12.0f, NULL);
	lrg_air_sound_set_grid (sound, grid);
	lrg_air_sound_set_responses (sound, responses);
	lrg_air_sound_set_ears (sound, ears);
	lrg_air_sound_set_listener (sound, listener, NULL, NULL);
	return sound;
}

/* What a click of 1 Pa s at @source is at the listener, one ear. */
static gfloat *
click_through (LrgAirSound  *sound,
               const gfloat *source,
               guint         n)
{
	const gfloat silence[1] = { 0.0f };
	const gfloat click[1] = { 1.0f };
	gfloat      *out = g_new0 (gfloat, n);

	/* the response is there before the click */
	g_assert_cmpuint (lrg_air_sound_play (sound, silence, 1, FALSE, source), >, 0);
	lrg_air_sound_update (sound);
	lrg_air_sound_render_pressure (sound, out, 40u * 256u, 1);
	memset (out, 0, n * sizeof (gfloat));
	g_assert_cmpuint (lrg_air_sound_play (sound, click, 1, FALSE, source), >, 0);
	lrg_air_sound_update (sound);
	lrg_air_sound_render_pressure (sound, out, n, 1);
	return out;
}

/* ==========================================================================
 * Losses
 * ========================================================================== */

/* ISO 9613-2, table 2, whose values come from ISO 9613-1. */
static void
test_air (void)
{
	static const struct
	{
		gfloat celsius;
		gfloat humidity;
		gfloat loss[8];        /* dB/km */
	} table[4] = {
		{ 10.0f, 0.7f, { 0.1f, 0.4f, 1.0f, 1.9f, 3.7f, 9.7f, 32.8f, 117.0f } },
		{ 20.0f, 0.7f, { 0.1f, 0.3f, 1.1f, 2.8f, 5.0f, 9.0f, 22.9f, 76.6f } },
		{ 30.0f, 0.7f, { 0.1f, 0.3f, 1.0f, 3.1f, 7.4f, 12.7f, 23.1f, 59.3f } },
		{ 15.0f, 0.5f, { 0.1f, 0.5f, 1.2f, 2.2f, 4.2f, 10.8f, 36.2f, 129.0f } }
	};
	guint i;
	guint b;

	for (i = 0; i < G_N_ELEMENTS (table); i++)
		for (b = 0; b < 8; b++)
		{
			/* the exact middle of the octave */
			const gfloat f = 1000.0f * powf (10.0f, 0.3f * ((gfloat) b - 4.0f));
			const gfloat found = 1000.0f * lrg_air_attenuation (f, 273.15f + table[i].celsius, table[i].humidity, 101325.0f);

			g_test_message ("%.0f C, %.0f %%, %.0f Hz: %.2f dB/km, table %.1f", (gdouble) table[i].celsius,
			                100.0 * (gdouble) table[i].humidity, (gdouble) f, (gdouble) found, (gdouble) table[i].loss[b]);
			physics_check ("sound", physics_words ("Loss in air of %.0f °C, %.0f %%, %.0f Hz", (gdouble) table[i].celsius, 100.0 * (gdouble) table[i].humidity, floor ((gdouble) lrg_air_band_frequency (b) + 0.5)), "ISO 9613-2, table 2", "dB/km", table[i].loss[b],
			               found, 0.051 + 0.005 * table[i].loss[b]);
			g_assert_cmpfloat (fabsf (found - table[i].loss[b]), <, 0.051f + 0.005f * table[i].loss[b]);
		}
}

/* Kurze and Anderson's line through Maekawa's measurements. */
static void
test_bend (void)
{
	/* the Fresnel number is twice the detour in wavelengths */
	g_assert_cmpfloat_with_epsilon (lrg_air_bend_loss (0.0f, 0.5f), 5.0f, 0.01f);
	g_assert_cmpfloat_with_epsilon (lrg_air_bend_loss (0.25f, 0.5f), 13.1f, 0.15f);        /* N = 1 */
	g_assert_cmpfloat_with_epsilon (lrg_air_bend_loss (2.5f, 0.5f), 23.0f, 0.15f);         /* N = 10 */
	g_assert_cmpfloat_with_epsilon (lrg_air_bend_loss (50.0f, 0.5f), 24.0f, 0.01f);
}

/* The field-incidence mass law, 20 log (m f) - 47 dB, for a wall between two
 * rooms, a door in it, and both one after the other. */
static void
test_mass_law (void)
{
	guint                     door;
	g_autoptr(LrgAirGrid)     grid = two_rooms (&door);
	g_autoptr(LrgAirSnapshot) open = lrg_air_grid_ref_snapshot (grid);
	g_autoptr(LrgAirSnapshot) shut = NULL;
	const gfloat              left[3] = { 3.0f, 1.6f, 1.9f };
	const gfloat              right[3] = { 9.0f, 1.6f, 1.9f };
	const gfloat              left_wall[3] = { 3.0f, 1.6f, 4.0f };
	const gfloat              right_wall[3] = { 9.0f, 1.6f, 4.3f };
	const gfloat              outside[3] = { 9.0f, 1.6f, 5.6f };
	gfloat                    loss[LRG_AIR_N_BANDS];
	guint                     b;

	g_assert_cmpuint (lrg_air_snapshot_get_wall_loss (open, left, right, loss), ==, 0);
	g_assert_cmpfloat (loss[7], ==, 0.0f);
	g_assert_cmpuint (lrg_air_snapshot_get_wall_loss (open, left_wall, right_wall, loss), ==, 1);
	for (b = 0; b < LRG_AIR_N_BANDS; b++)
		g_assert_cmpfloat_with_epsilon (loss[b], 20.0f * log10f (240.0f * lrg_air_band_frequency (b)) - 47.0f, 0.02f);
	lrg_air_grid_set_shape_enabled (grid, door, TRUE);
	lrg_air_grid_update (grid);
	shut = lrg_air_grid_ref_snapshot (grid);
	/* a leaf of 4 cm, thinner than a cell */
	g_assert_cmpuint (lrg_air_snapshot_get_wall_loss (shut, left, right, loss), ==, 1);
	for (b = 0; b < LRG_AIR_N_BANDS; b++)
	{
		const gfloat law = MAX (20.0f * log10f (12.0f * lrg_air_band_frequency (b)) - 47.0f, 0.0f);

		g_test_message ("door of 12 kg/m2, %.0f Hz: %.1f dB, mass law %.1f", (gdouble) lrg_air_band_frequency (b), (gdouble) loss[b],
		                (gdouble) law);
		physics_check ("sound", physics_words ("Door of 12 kg/m², %.0f Hz", floor ((gdouble) lrg_air_band_frequency (b) + 0.5)), "mass law, 20 lg (m f) - 47", "dB", law,
		               loss[b], 0.02);
		g_assert_cmpfloat_with_epsilon (loss[b], law, 0.02f);
	}
	g_assert_cmpuint (lrg_air_snapshot_get_wall_loss (shut, left_wall, outside, loss), ==, 2);
	g_assert_cmpfloat_with_epsilon (loss[4], 2.0f * (20.0f * log10f (240.0f * lrg_air_band_frequency (4)) - 47.0f), 0.05f);
}

/* The same through the player: a closed door leaves what its mass lets
 * through, from room to room by the energy balance. */
static void
test_closed_door (void)
{
	guint                      door;
	g_autoptr(LrgAirGrid)      grid = two_rooms (&door);
	g_autoptr(LrgAirSnapshot)  shut = NULL;
	g_autoptr(LrgAirPaths)     paths = NULL;
	const gfloat               left[3] = { 2.0f, 1.6f, 4.0f };
	const gfloat               right[3] = { 10.0f, 1.6f, 4.0f };
	const guint                bins = 2000;
	g_autofree gfloat         *here = g_new (gfloat, LRG_AIR_N_BANDS * bins);
	g_autofree gfloat         *there = g_new (gfloat, LRG_AIR_N_BANDS * bins);
	LrgAirPath                 path;
	guint                      b;
	guint                      i;

	lrg_air_grid_set_shape_enabled (grid, door, TRUE);
	lrg_air_grid_update (grid);
	lrg_air_grid_update (grid);
	shut = lrg_air_grid_ref_snapshot (grid);
	paths = lrg_air_paths_new (shut);
	lrg_air_paths_set_listener (paths, right, 50.0f);
	g_assert_false (lrg_air_paths_find (paths, left, &path));
	lrg_air_paths_get_decay (paths, left, FALSE, 1e-3f, bins, there);
	for (i = 0; i < LRG_AIR_N_BANDS * bins; i++)
		g_assert_cmpfloat (there[i], <=, 0.0f);
	lrg_air_paths_get_decay (paths, left, TRUE, 1e-3f, bins, there);
	lrg_air_paths_set_listener (paths, left, 50.0f);
	lrg_air_paths_get_decay (paths, left, TRUE, 1e-3f, bins, here);
	for (b = 1; b < 6; b++)
	{
		const gdouble f = lrg_air_band_frequency (b);
		const gdouble tau_door = pow (10.0, -0.1 * MAX (20.0 * log10 (12.0 * f) - 47.0, 0.0));
		const gdouble tau_wall = pow (10.0, -0.1 * (20.0 * log10 (240.0 * f) - 47.0));
		/* 5 x 2.5 x 4 m, each wall swallows a tenth; Eyring */
		const gdouble surface = 2.0 * (5.0 * 2.5 + 5.0 * 4.0 + 2.5 * 4.0);
		const gdouble absorbs = -surface * log (0.9);
		const gdouble through = 1.8 * tau_door + 8.2 * tau_wall;
		const gdouble law = 10.0 * log10 (through / (absorbs + through));
		gdouble       a = 0.0;
		gdouble       c = 0.0;

		for (i = 0; i < bins; i++)
		{
			a += here[b * bins + i];
			c += there[b * bins + i];
		}
		g_test_message ("%.0f Hz: next room %.1f dB, balance %.1f", f, 10.0 * log10 (c / a), law);
		/* the share of the door is found by 400 rays */
		physics_check ("sound", physics_words ("Next room through a shut door, %.0f Hz", f), "energy balance", "dB", law,
		               10.0 * log10 (c / a), 1.5);
		g_assert_cmpfloat (fabs (10.0 * log10 (c / a) - law), <, 1.5);
	}
}

/* ==========================================================================
 * Ways
 * ========================================================================== */

static void
test_way (void)
{
	guint                     door;
	g_autoptr(LrgAirGrid)     grid = two_rooms (&door);
	g_autoptr(LrgAirSnapshot) snap = lrg_air_grid_ref_snapshot (grid);
	g_autoptr(LrgAirPaths)    paths = lrg_air_paths_new (snap);
	const gfloat              source[3] = { 3.0f, 1.6f, 4.5f };
	const gfloat              listener[3] = { 9.0f, 1.6f, 4.5f };
	const gfloat              seen[3] = { 7.0f, 1.6f, 4.5f };
	/* round both edges of the wall beside the door */
	const gdouble             length = hypot (2.8, 2.15) + 0.2 + hypot (3.0, 2.15);
	LrgAirPath                path;
	LrgAirPath                back;
	guint                     b;
	guint                     i;

	g_assert_true (lrg_air_paths_get_snapshot (paths) == snap);
	lrg_air_paths_set_air (paths, 293.15f, 0.5f, 101325.0f);
	lrg_air_paths_set_listener (paths, listener, 40.0f);
	g_assert_true (lrg_air_paths_find (paths, seen, &path));
	g_assert_true (path.in_sight);
	g_assert_cmpfloat_with_epsilon (path.length, 2.0f, 1e-3f);
	g_assert_cmpuint (path.n_bends, ==, 0);

	g_assert_true (lrg_air_paths_find (paths, source, &path));
	g_test_message ("way %.3f m, by hand %.3f, %u bends; from %.2f %.2f %.2f", (gdouble) path.length, length, path.n_bends,
	                (gdouble) path.toward[0], (gdouble) path.toward[1], (gdouble) path.toward[2]);
	g_assert_false (path.in_sight);
	physics_check ("sound", "Way round a wall", "geometry", "m", length,
	               path.length, 0.06);
	g_assert_cmpfloat (fabs (path.length - length), <, 0.06);
	/* through the door, not through the wall */
	g_assert_cmpfloat_with_epsilon (path.toward[0], (gfloat) (-3.0 / hypot (3.0, 2.15)), 0.03f);
	g_assert_cmpfloat_with_epsilon (path.toward[2], (gfloat) (-2.15 / hypot (3.0, 2.15)), 0.05f);
	g_assert_cmpfloat (path.away[2], <, -0.5f);
	for (b = 1; b < LRG_AIR_N_BANDS; b++)
		g_assert_cmpfloat (path.loss[b], >, path.loss[b - 1u]);
	/* the other way round it is the same */
	lrg_air_paths_set_listener (paths, source, 40.0f);
	g_assert_true (lrg_air_paths_find (paths, listener, &back));
	g_assert_cmpfloat_with_epsilon (back.length, path.length, 0.05f);

	/* every place of a floor has a way no shorter than the straight line and
	 * no longer than round by the door */
	for (i = 0; i < 40; i++)
	{
		const gfloat at[3] = { 1.2f + 0.235f * (gfloat) i, 1.0f, 1.3f + 0.08f * (gfloat) i };
		const gfloat straight = hypotf (hypotf (at[0] - source[0], at[1] - source[1]), at[2] - source[2]);
		const gfloat middle[3] = { 5.9f, 1.5f, 1.9f };
		const gfloat round = hypotf (hypotf (at[0] - middle[0], at[1] - middle[1]), at[2] - middle[2])
		                     + hypotf (hypotf (source[0] - middle[0], source[1] - middle[1]), source[2] - middle[2]);

		if (lrg_air_snapshot_get_room_at (snap, at) == 0)
			continue;
		g_assert_true (lrg_air_paths_find (paths, at, &path));
		g_assert_cmpfloat (path.length, >=, straight - 1e-3f);
		g_assert_cmpfloat (path.length, <=, MAX (round, straight) + 0.35f);
	}
	/* values copy */
	{
		LrgAirPath *copy = lrg_air_path_copy (&path);
		LrgAirEcho  echo = { 0 };
		LrgAirEcho *other;

		echo.length = 3.0f;
		other = lrg_air_echo_copy (&echo);
		g_assert_cmpfloat (copy->length, ==, path.length);
		g_assert_cmpfloat (other->length, ==, 3.0f);
		lrg_air_path_free (copy);
		lrg_air_echo_free (other);
	}
}

/* The six walls of a room against mirrored sources. */
static void
test_echoes (void)
{
	g_autoptr(LrgAirSnapshot) snap = one_room (0.19f);
	g_autoptr(LrgAirPaths)    paths = lrg_air_paths_new (snap);
	const gfloat              source[3] = { 2.0f, 2.2f, 2.0f };
	const gfloat              listener[3] = { 5.5f, 2.6f, 4.0f };
	const gfloat              walls[6] = { 1.0f, 7.0f, 1.0f, 4.0f, 1.0f, 5.5f };
	LrgAirEcho                echoes[8];
	gfloat                    lengths[6];
	guint                     n;
	guint                     i;
	guint                     k;

	lrg_air_paths_set_listener (paths, listener, 40.0f);
	n = lrg_air_paths_find_echoes (paths, source, echoes, 8);
	g_assert_cmpuint (n, ==, 6);
	for (i = 0; i < 6; i++)
	{
		gfloat image[3] = { source[0], source[1], source[2] };
		gfloat best = 1.0f;

		image[i / 2u] = 2.0f * walls[i] - image[i / 2u];
		lengths[i] = sqrtf ((image[0] - listener[0]) * (image[0] - listener[0]) + (image[1] - listener[1]) * (image[1] - listener[1])
		                    + (image[2] - listener[2]) * (image[2] - listener[2]));
		for (k = 0; k < n; k++)
			best = MIN (best, fabsf (echoes[k].length - lengths[i]));
		g_assert_cmpfloat (best, <, 2e-3f);
	}
	for (k = 0; k < n; k++)
	{
		/* 0.19 swallowed, and what is scattered is no echo */
		g_assert_cmpfloat (echoes[k].loss[3], >=, -10.0f * log10f (0.81f));
		if (k > 0)
			g_assert_cmpfloat (echoes[k].length, >=, echoes[k - 1u].length);
	}
	g_assert_cmpuint (lrg_air_paths_find_echoes (paths, source, echoes, 3), ==, 3);
}

/* One room: 16 pi / A in all, falling as Eyring says.  Two: in the steady
 * state the second has S / (A + S) of the first (Cremer and Mueller). */
static void
test_rooms (void)
{
	const guint                bins = 3000;
	g_autofree gfloat         *decay = g_new (gfloat, LRG_AIR_N_BANDS * bins);
	g_autofree gfloat         *there = g_new (gfloat, LRG_AIR_N_BANDS * bins);
	const gdouble              surface = 2.0 * (6.0 * 3.0 + 6.0 * 4.5 + 3.0 * 4.5);
	const gdouble              volume = 6.0 * 3.0 * 4.5;
	const gdouble              absorbs = -surface * log (1.0 - 0.15);
	guint                      i;

	{
		g_autoptr(LrgAirSnapshot) snap = one_room (0.15f);
		g_autoptr(LrgAirPaths)    paths = lrg_air_paths_new (snap);
		const gfloat              source[3] = { 2.0f, 2.2f, 2.0f };
		const gfloat              listener[3] = { 5.5f, 2.6f, 4.0f };
		gdouble                   sum = 0.0;
		gdouble                   rate;

		lrg_air_paths_set_listener (paths, listener, 40.0f);
		lrg_air_paths_get_decay (paths, source, FALSE, 1e-3f, bins, decay);
		for (i = 0; i < bins; i++)
			sum += decay[2u * bins + i] * 1e-3;
		rate = log ((gdouble) decay[2u * bins + 50u] / decay[2u * bins + 550u]) / 0.5;
		g_test_message ("one room: %.2f dB, 16 pi / A is %.2f less what is gone before the first arrival; T60 %.3f s, Eyring %.3f",
		                10.0 * log10 (sum), 10.0 * log10 (16.0 * G_PI / absorbs), 13.816 / rate, 55.26 * volume / (SPEED * absorbs));
		physics_check ("sound", "Reverberation of an even room, 250 Hz", "Eyring", "s", 55.26 * volume / (SPEED * absorbs),
		               13.816 / rate, 0.02 * 55.26 * volume / (SPEED * absorbs));
		g_assert_cmpfloat (fabs (13.816 / rate / (55.26 * volume / (SPEED * absorbs)) - 1.0), <, 0.02);
		g_assert_cmpfloat (fabs (sum / (16.0 * G_PI / absorbs * exp (-SPEED * absorbs / (4.0 * volume) * 4.06 / SPEED)) - 1.0), <, 0.05);
	}
	{
		guint                     door;
		g_autoptr(LrgAirGrid)     grid = two_rooms (&door);
		g_autoptr(LrgAirSnapshot) snap = lrg_air_grid_ref_snapshot (grid);
		g_autoptr(LrgAirPaths)    paths = lrg_air_paths_new (snap);
		/* both far off the door, so that its own light does not count */
		const gfloat              left[3] = { 1.2f, 1.6f, 4.6f };
		const gfloat              right[3] = { 10.6f, 1.6f, 4.6f };
		const gdouble             walls = -2.0 * (5.0 * 2.5 + 5.0 * 4.0 + 2.5 * 4.0) * log (0.9);
		const gdouble             law = 10.0 * log10 (1.8 / (walls + 1.8));
		gdouble                   a = 0.0;
		gdouble                   c = 0.0;

		lrg_air_paths_set_listener (paths, right, 40.0f);
		lrg_air_paths_get_decay (paths, left, FALSE, 1e-3f, bins, there);
		lrg_air_paths_set_listener (paths, left, 40.0f);
		lrg_air_paths_get_decay (paths, left, FALSE, 1e-3f, bins, decay);
		for (i = 0; i < bins; i++)
		{
			a += decay[2u * bins + i];
			c += there[2u * bins + i];
		}
		g_test_message ("two rooms: %.2f dB, balance %.2f", 10.0 * log10 (c / a), law);
		physics_check ("sound", "Next room through an open door", "S / (A + S)", "dB", law,
		               10.0 * log10 (c / a), 1.0);
		g_assert_cmpfloat (fabs (10.0 * log10 (c / a) - law), <, 1.0);
	}
}

/* ==========================================================================
 * Responses
 * ========================================================================== */

/* The sum of the modes of a box in one octave: what is left of a click at @s
 * heard at @r after each millisecond, for walls of a small real admittance.
 * Each mode is 4 pi c^2 psi(s) psi(r) / (V N w) sin (w t) and loses 2 c Y sum
 * (e / L) of its energy a second, e being 1 along the axes it does not vary on
 * and 2 along the others. */
static void
sum_of_modes (const gdouble *l,
              const gdouble *s,
              const gdouble *r,
              gdouble        admittance,
              gdouble        f,
              gfloat        *out,
              guint          n)
{
	gint x;
	gint y;
	gint z;

	memset (out, 0, n * sizeof (gfloat));
	for (z = 0; z < 24; z++)
		for (y = 0; y < 16; y++)
			for (x = 0; x < 32; x++)
			{
				const gint    m[3] = { x, y, z };
				gdouble       k2 = 0.0;
				gdouble       shape = 1.0;
				gdouble       rate = 0.0;
				gdouble       norm = l[0] * l[1] * l[2];
				gdouble       energy;
				gdouble       at;
				guint         k;
				guint         i;

				for (k = 0; k < 3; k++)
				{
					k2 += (m[k] / l[k]) * (m[k] / l[k]);
					shape *= cos (G_PI * m[k] * s[k] / l[k]) * cos (G_PI * m[k] * r[k] / l[k]);
					rate += 2.0 * SPEED * admittance * (m[k] == 0 ? 1.0 : 2.0) / l[k];
					norm *= m[k] == 0 ? 1.0 : 0.5;
				}
				at = 0.5 * SPEED * sqrt (k2);
				if (at < f / G_SQRT2 || at >= f * G_SQRT2)
					continue;
				energy = 4.0 * G_PI * SPEED * SPEED * shape / (norm * 2.0 * G_PI * at);
				energy = 0.5 * energy * energy;
				for (i = 0; i < n; i++)
					out[i] += (gfloat) (energy * exp (-rate * i * 1e-3) * 1e-3);
			}
}

/* Seconds for 60 dB of an echogram, between -5 and -25 dB. */
static gdouble
echogram_time (const gfloat *x,
               guint         n)
{
	gdouble total = 0.0;
	gdouble left;
	guint   t5 = 0;
	guint   t25 = 0;
	guint   i;

	for (i = 0; i < n; i++)
		total += x[i];
	left = total;
	for (i = 0; i < n && t25 == 0; i++)
	{
		left -= x[i];
		if (t5 == 0 && left < total * pow (10.0, -0.5))
			t5 = i;
		if (left < total * pow (10.0, -2.5))
			t25 = i;
	}
	return (t25 - t5) * 3e-3;
}

/* A bare room of 6 x 3 x 4.5 m: modes where they belong; where waves are kept
 * every octave has the level and the decay of its modes, above them those of
 * sound from everywhere, by Eyring. */
static void
test_room_response (void)
{
	g_autoptr(LrgAirSnapshot)  snap = one_room (0.12f);
	g_autoptr(LrgAirPaths)     paths = lrg_air_paths_new (snap);
	g_autoptr(LrgAirResponses) responses = lrg_air_responses_new ();
	g_autoptr(GError)          error = NULL;
	const gfloat               source[3] = { 1.4f, 1.4f, 1.4f };
	const gfloat               listener[3] = { 6.5f, 3.5f, 5.0f };
	const gdouble              surface = 2.0 * (6.0 * 3.0 + 6.0 * 4.5 + 3.0 * 4.5);
	const gdouble              volume = 6.0 * 3.0 * 4.5;
	g_autofree gfloat         *x = NULL;
	gdouble                    level[LRG_AIR_N_BANDS];
	gfloat                     top;
	guint                      n;
	guint                      b;

	lrg_air_responses_add_place (responses, source);
	lrg_air_responses_add_place (responses, listener);
	g_assert_true (lrg_air_responses_measure (responses, snap, 0, 0, 1.2f, 0.0f, LRG_AIR_BACKEND_CPU, NULL, &error));
	g_assert_no_error (error);
	g_assert_cmpuint (lrg_air_responses_get_n_pairs (responses), ==, 2);
	lrg_air_paths_set_listener (paths, listener, 40.0f);
	x = lrg_air_responses_make_response (responses, paths, source, RATE, 1.5f, &n, &top);
	g_assert_cmpfloat_with_epsilon (top, 353.6f, 1.0f);
	octaves (x, n, level);
	for (b = 0; b < LRG_AIR_N_BANDS; b++)
	{
		const gdouble f = lrg_air_band_frequency (b);
		const gdouble air = 4.0 * lrg_air_attenuation ((gfloat) f, 293.15f, 0.5f, 101325.0f) * 0.23026 * volume;
		const gdouble absorbs = -surface * log (1.0 - 0.12) + air;
		const gdouble eyring = 55.26 * volume / (SPEED * absorbs);
		const gdouble found = decay_time (x, n, f);
		const gdouble all = 10.0 * log10 (16.0 * G_PI / absorbs);

		if (b < 3)
		{
			const gdouble      l[3] = { 6.0, 3.0, 4.5 };
			const gdouble      s[3] = { 0.4, 0.4, 0.4 };
			const gdouble      r[3] = { 5.5, 2.5, 4.0 };
			g_autofree gfloat *modes = g_new (gfloat, 3000);
			gdouble            sum = 0.0;
			gdouble            time;
			guint              i;

			sum_of_modes (l, s, r, lrg_air_wall_admittance (0.12f), f, modes, 3000);
			/* nothing is heard before the first arrival, 7.0 m */
			for (i = 20; i < 3000; i++)
				sum += modes[i];
			/* over an octave of f / sqrt (2), both signs of frequency */
			sum = 10.0 * log10 (sum / (2.0 * f / G_SQRT2));
			time = echogram_time (modes, 3000);
			g_test_message ("%.0f Hz: T60 %.2f s, modes %.2f (Eyring %.2f); level %.1f dB, modes %.1f", f, found, time, eyring,
			                level[b], sum);
			physics_check ("sound", physics_words ("Bare room of 81 m³, reverberation, %.0f Hz", floor (f + 0.5)), "sum of its modes", "s", time,
			               found, 0.25 * time);
			physics_check ("sound", physics_words ("The same, level, %.0f Hz", floor (f + 0.5)), "sum of its modes", "dB", sum,
			               level[b], 3.0);
			g_assert_cmpfloat (fabs (found / time - 1.0), <, 0.25);
			g_assert_cmpfloat (fabs (level[b] - sum), <, 3.0);
		}
		else
		{
			/* what is gone before the first arrival, 7.0 m, is not heard (Barron
			 * and Lee, 1988) */
			const gdouble heard = all - 60.0 * sqrt (5.1 * 5.1 + 2.1 * 2.1 + 3.6 * 3.6) / SPEED / eyring;

			g_test_message ("%.0f Hz: T60 %.2f s, Eyring %.2f; level %.1f dB, diffuse %.1f", f, found, eyring, level[b], heard);
			physics_check ("sound", physics_words ("Bare room of 81 m³, reverberation, %.0f Hz", floor (f + 0.5)), "Eyring", "s", eyring,
			               found, 0.2 * eyring);
			physics_check ("sound", physics_words ("The same, level, %.0f Hz", floor (f + 0.5)), "16 pi / A, Barron and Lee", "dB", heard,
			               level[b], 2.0);
			g_assert_cmpfloat (fabs (found / eyring - 1.0), <, 0.2);
			g_assert_cmpfloat (fabs (level[b] - heard), <, 2.0);
		}
	}
	{
		/* the first modes are peaks of the spectrum */
		static const guint modes[5][3] = { { 1, 0, 0 }, { 0, 0, 1 }, { 1, 0, 1 }, { 2, 0, 0 }, { 0, 1, 0 } };
		const guint         size = 131072;
		g_autofree gdouble *re = g_new0 (gdouble, size);
		g_autofree gdouble *im = g_new0 (gdouble, size);
		guint               i;
		guint               k;

		for (i = 0; i < n; i++)
			re[i] = x[i];
		fourier (re, im, size);
		for (k = 0; k < 5; k++)
		{
			const gdouble f = 0.5 * SPEED * sqrt (pow (modes[k][0] / 6.0, 2) + pow (modes[k][1] / 3.0, 2) + pow (modes[k][2] / 4.5, 2));
			guint         best = 0;
			gdouble       most = 0.0;

			for (i = (guint) ((f - 3.0) * size / RATE); i < (guint) ((f + 3.0) * size / RATE); i++)
				if (re[i] * re[i] + im[i] * im[i] > most)
				{
					most = re[i] * re[i] + im[i] * im[i];
					best = i;
				}
			g_test_message ("mode %u %u %u: %.2f Hz, found %.2f", modes[k][0], modes[k][1], modes[k][2], f, best * (gdouble) RATE / size);
			g_assert_cmpfloat (fabs (best * (gdouble) RATE / size - f), <, 1.2);
		}
	}
}

/* Only what is between @from and @to Hz, so that a neighbour that rings longer
 * does not count. */
static gfloat *
between (const gfloat *x,
         guint         n,
         gdouble       from,
         gdouble       to)
{
	const guint         size = 131072;
	g_autofree gdouble *re = g_new0 (gdouble, size);
	g_autofree gdouble *im = g_new0 (gdouble, size);
	gfloat             *out = g_new (gfloat, n);
	guint               i;

	g_assert_cmpuint (n, <=, size);
	for (i = 0; i < n; i++)
		re[i] = x[i];
	fourier (re, im, size);
	for (i = 0; i < size; i++)
	{
		const gdouble f = MIN (i, size - i) * (gdouble) RATE / size;
		const gdouble edge = MIN (log2 (MAX (f, 1.0) / from), log2 (to / MAX (f, 1.0))) / 0.2;
		const gdouble g = edge <= 0.0 ? 0.0 : edge >= 1.0 ? 1.0 : 0.5 - 0.5 * cos (G_PI * edge);

		/* turned round, the transform goes back */
		re[i] *= g / size;
		im[i] *= -g / size;
	}
	fourier (re, im, size);
	for (i = 0; i < n; i++)
		out[i] = (gfloat) re[i];
	return out;
}

/* Curtains all round: they swallow four times as much at 250 Hz as an octave
 * below, which the walls of the solver cannot follow (0.11 for 0.31).  What is
 * kept of its waves has to fall as the table says all the same. */
static void
test_soft_room (void)
{
	const gfloat               min[3] = { 0.0f, 0.0f, 0.0f };
	const gfloat               size[3] = { 8.0f, 5.0f, 6.5f };
	const gfloat               lo[3] = { 1.0f, 1.0f, 1.0f };
	const gfloat               hi[3] = { 7.0f, 4.0f, 5.5f };
	const gfloat               source[3] = { 1.7f, 1.6f, 1.8f };
	const gfloat               ears[4][3] = { { 6.1f, 3.2f, 4.4f }, { 5.2f, 2.1f, 4.9f }, { 2.4f, 3.4f, 4.7f }, { 6.4f, 2.7f, 1.9f } };
	const gdouble              surface = 2.0 * (6.0 * 3.0 + 6.0 * 4.5 + 3.0 * 4.5);
	const gdouble              volume = 6.0 * 3.0 * 4.5;
	const gdouble              f = 250.0;
	g_autoptr(LrgAirGrid)      grid = lrg_air_grid_new (min, size, 0.125f);
	g_autoptr(LrgAirMaterial)  curtain = lrg_air_material_new_preset ("curtain");
	const gfloat               takes = lrg_air_material_get_absorption (curtain, 2);
	const gdouble              absorbs = -surface * log (1.0 - takes);
	const gdouble              eyring = 55.26 * volume / (SPEED * absorbs);
	g_autoptr(LrgAirSnapshot)  snap = NULL;
	g_autoptr(LrgAirPaths)     paths = NULL;
	g_autoptr(LrgAirResponses) responses = lrg_air_responses_new ();
	gdouble                    found = 0.0;
	gdouble                    law = 0.0;
	gdouble                    louder = 0.0;
	guint                      e;

	room (grid, lo, hi, 0.25f, lrg_air_grid_add_material (grid, curtain));
	lrg_air_grid_update (grid);
	snap = lrg_air_grid_ref_snapshot (grid);
	paths = lrg_air_paths_new (snap);
	lrg_air_responses_add_place (responses, source);
	for (e = 0; e < 4; e++)
		lrg_air_responses_add_place (responses, ears[e]);
	g_assert_true (lrg_air_responses_measure (responses, snap, 0, 0, 0.6f, 0.0f, LRG_AIR_BACKEND_CPU, NULL, NULL));
	for (e = 0; e < 4; e++)
	{
		const gdouble      l[3] = { 6.0, 3.0, 4.5 };
		g_autofree gfloat *modes = g_new (gfloat, 3000);
		g_autofree gfloat *x = NULL;
		g_autofree gfloat *y = NULL;
		gdouble            s[3];
		gdouble            r[3];
		gdouble            level[LRG_AIR_N_BANDS];
		gdouble            far = 0.0;
		gfloat             top;
		guint              n;
		guint              k;

		for (k = 0; k < 3; k++)
		{
			s[k] = source[k] - lo[k];
			r[k] = ears[e][k] - lo[k];
			far += (s[k] - r[k]) * (s[k] - r[k]);
		}
		lrg_air_paths_set_listener (paths, ears[e], 40.0f);
		x = lrg_air_responses_make_response (responses, paths, source, RATE, 1.0f, &n, &top);
		g_assert_cmpfloat (top, >, 350.0f);
		octaves (x, n, level);
		/* the middle of the octave: at its ends the table is between two */
		y = between (x, n, f / 1.2, f * 1.2);
		found += 0.25 * decay_time (y, n, f);
		sum_of_modes (l, s, r, lrg_air_wall_admittance (takes), f, modes, 3000);
		law += 0.25 * echogram_time (modes, 3000);
		/* against 16 pi / A less what is gone before the first arrival */
		louder += 0.25 * (level[2] - 10.0 * log10 (16.0 * G_PI / absorbs) + 60.0 * sqrt (far) / SPEED / eyring);
	}
	g_test_message ("curtains, 250 Hz, four places: T60 %.2f s, sum of modes %.2f, Eyring %.2f; level %+.1f dB of diffuse", found, law,
	                eyring, louder);
	g_assert_cmpfloat (fabs (found / law - 1.0), <, 0.25);
	g_assert_cmpfloat (fabs (louder), <, 3.0);
}

/* What was found out in one place does not hold in another, also when both have
 * changed as often: the serials of two grids say nothing about each other. */
static void
test_other_grid (void)
{
	const gfloat               min[3] = { 0.0f, 0.0f, 0.0f };
	const gfloat               size[3] = { 8.0f, 5.0f, 8.0f };
	const gfloat               at[3] = { 2.0f, 2.0f, 2.0f };
	g_autoptr(LrgAirResponses) store = lrg_air_responses_new ();
	LrgAirSnapshot            *snaps[2];
	guint                      i;

	for (i = 0; i < 2; i++)
	{
		g_autoptr(LrgAirGrid) grid = lrg_air_grid_new (min, size, 0.125f);
		const gfloat          a[3] = { 1.0f, 1.0f, 1.0f };
		const gfloat          b[3] = { i == 0 ? 3.0f : 7.0f, 4.0f, i == 0 ? 3.0f : 7.0f };

		lrg_air_grid_set_open_sides (grid, LRG_AIR_SIDE_NONE);
		room (grid, a, b, 0.25f, flat_material (grid, 0.3f, 200.0f));
		lrg_air_grid_update (grid);
		snaps[i] = lrg_air_grid_ref_snapshot (grid);
	}
	g_assert_cmpuint (lrg_air_snapshot_get_serial (snaps[0]), ==, lrg_air_snapshot_get_serial (snaps[1]));
	lrg_air_responses_add_place (store, at);
	g_assert_true (lrg_air_responses_measure (store, snaps[0], 1, 0, 0.1f, 0.0f, LRG_AIR_BACKEND_CPU, NULL, NULL));
	g_assert_true (lrg_air_responses_is_known (store, snaps[0], 0, 0.25f));
	g_assert_false (lrg_air_responses_is_known (store, snaps[1], 0, 0.25f));
	g_assert_true (lrg_air_responses_is_known (store, snaps[0], 0, 0.25f));
	lrg_air_snapshot_unref (snaps[0]);
	lrg_air_snapshot_unref (snaps[1]);
}

/* From A to B is as from B to A; saved and loaded it is the same; what is
 * damaged is refused; doors open and shut have responses of their own. */
static void
test_store (void)
{
	guint                      door;
	g_autoptr(LrgAirGrid)      grid = two_rooms (&door);
	g_autoptr(LrgAirSnapshot)  open = lrg_air_grid_ref_snapshot (grid);
	g_autoptr(LrgAirSnapshot)  shut = NULL;
	g_autoptr(LrgAirPaths)     paths = lrg_air_paths_new (open);
	g_autoptr(LrgAirResponses) one = lrg_air_responses_new ();
	g_autoptr(LrgAirResponses) two = lrg_air_responses_new ();
	g_autoptr(LrgAirResponses) again = NULL;
	g_autoptr(LrgAirResponses) bad = NULL;
	g_autoptr(GError)          error = NULL;
	const gfloat               a[3] = { 2.3f, 1.4f, 3.9f };
	const gfloat               b[3] = { 9.4f, 1.7f, 2.2f };
	g_autofree gfloat         *x = NULL;
	g_autofree gfloat         *y = NULL;
	g_autofree gfloat         *z = NULL;
	g_autofree gchar          *directory = g_dir_make_tmp ("air-XXXXXX", NULL);
	g_autofree gchar          *file = g_build_filename (directory, "two.rair", NULL);
	g_autofree gchar          *data = NULL;
	gfloat                     at[3];
	gsize                      length;
	gdouble                    sum = 0.0;
	gdouble                    off = 0.0;
	gfloat                     top;
	guint                      n;
	guint                      i;

	lrg_air_responses_add_place (one, a);
	lrg_air_responses_add_place (one, b);
	lrg_air_responses_add_place (two, a);
	lrg_air_responses_add_place (two, b);
	g_assert_true (lrg_air_responses_get_place (one, 1, at));
	g_assert_cmpfloat (at[0], ==, b[0]);
	g_assert_false (lrg_air_responses_get_place (one, 2, at));
	g_assert_false (lrg_air_responses_is_known (one, open, 0, 0.25f));
	g_assert_true (lrg_air_responses_measure (one, open, 1, 0, 0.5f, 0.0f, LRG_AIR_BACKEND_CPU, NULL, NULL));
	g_assert_true (lrg_air_responses_measure (two, open, 1, 1, 0.5f, 0.0f, LRG_AIR_BACKEND_CPU, NULL, NULL));
	g_assert_true (lrg_air_responses_is_known (one, open, 0, 0.25f));
	g_assert_false (lrg_air_responses_is_known (one, open, 0, 0.125f));

	lrg_air_paths_set_listener (paths, b, 40.0f);
	x = lrg_air_responses_make_response (one, paths, a, RATE, 0.6f, &n, &top);
	g_assert_cmpfloat_with_epsilon (top, 176.8f, 1.0f);
	y = lrg_air_responses_make_response (two, paths, a, RATE, 0.6f, &n, NULL);
	for (i = 0; i < n; i++)
	{
		sum += (gdouble) x[i] * x[i];
		off += ((gdouble) x[i] - y[i]) * ((gdouble) x[i] - y[i]);
	}
	g_test_message ("there and back differ by %.1f dB of the response", 10.0 * log10 (off / sum));
	g_assert_cmpfloat (10.0 * log10 (off / sum), <, -30.0);

	/* the file */
	g_assert_true (lrg_air_responses_save (one, file, &error));
	g_assert_no_error (error);
	again = lrg_air_responses_load (file, &error);
	g_assert_no_error (error);
	g_assert_cmpuint (lrg_air_responses_get_n_places (again), ==, 2);
	g_assert_cmpuint (lrg_air_responses_get_n_pairs (again), ==, 2);
	g_assert_true (lrg_air_responses_is_known (again, open, 0, 0.25f));
	z = lrg_air_responses_make_response (again, paths, a, RATE, 0.6f, &n, NULL);
	for (i = 0; i < n; i++)
		g_assert_cmpfloat (x[i], ==, z[i]);
	/* half a second to 177 Hz: 250 numbers and a little */
	g_assert_cmpuint (lrg_air_responses_get_memory (one), <, 2u * 6000u);
	g_assert_true (g_file_get_contents (file, &data, &length, NULL));
	for (i = 0; i < 60; i++)
	{
		g_autofree gchar *broken = g_memdup2 (data, length);
		g_autofree gchar *other = g_build_filename (directory, "bad.rair", NULL);

		if (i < 20)
			broken[(i * 37u) % MIN (length, 200u)] ^= (gchar) 0xff;
		g_assert_true (g_file_set_contents (other, broken, (gssize) (i < 20 ? length : length * (i - 20u) / 41u), NULL));
		g_clear_object (&bad);
		bad = lrg_air_responses_load (other, NULL);
		if (i >= 20)
			g_assert_null (bad);
		(void) g_unlink (other);
	}
	g_assert_null (lrg_air_responses_load ("/nowhere/at.all", &error));
	g_assert_nonnull (error);
	(void) g_unlink (file);
	(void) g_rmdir (directory);

	/* the door */
	lrg_air_grid_set_shape_enabled (grid, door, TRUE);
	lrg_air_grid_update (grid);
	lrg_air_grid_update (grid);
	shut = lrg_air_grid_ref_snapshot (grid);
	g_assert_false (lrg_air_responses_is_known (one, shut, 0, 0.25f));
	g_assert_true (lrg_air_responses_measure (one, shut, 1, 0, 0.3f, 0.0f, LRG_AIR_BACKEND_CPU, NULL, NULL));
	g_assert_true (lrg_air_responses_is_known (one, shut, 0, 0.25f));
	g_assert_true (lrg_air_responses_is_known (one, open, 0, 0.25f));
	/* with the door shut there is no way: the place itself is all */
	g_assert_cmpuint (lrg_air_responses_get_n_pairs (one), ==, 3);
}

static gboolean
count_runs (guint    done,
            guint    total,
            gpointer user_data)
{
	guint *runs = user_data;

	g_assert_cmpuint (done, <=, total);
	runs[0]++;
	/* stopped once, on the way */
	return runs[0] != 2;
}

static void
test_bake (void)
{
	guint                      door;
	g_autoptr(LrgAirGrid)      grid = two_rooms (&door);
	g_autoptr(LrgAirSnapshot)  snap = lrg_air_grid_ref_snapshot (grid);
	g_autoptr(LrgAirResponses) responses = lrg_air_responses_new ();
	g_autoptr(GError)          error = NULL;
	guint                      runs = 0;
	guint                      n;
	guint                      i;

	n = lrg_air_responses_add_places (responses, snap, NULL, 0.0f, 0.0f);
	g_test_message ("%u places in two rooms of 20 m2 and one opening", n);
	g_assert_cmpuint (n, >=, 6);
	g_assert_cmpuint (n, <=, 24);
	g_assert_cmpuint (lrg_air_responses_get_n_places (responses), ==, n);
	for (i = 0; i < n; i++)
	{
		gfloat at[3];

		lrg_air_responses_get_place (responses, i, at);
		g_assert_cmpuint (lrg_air_snapshot_get_room_at (snap, at), !=, 0);
	}
	/* a second time there is nothing to add */
	g_assert_cmpuint (lrg_air_responses_add_places (responses, snap, NULL, 0.0f, 0.0f), ==, 0);
	g_assert_false (lrg_air_responses_bake (responses, snap, 2, 0.2f, 0.0f, LRG_AIR_BACKEND_CPU, NULL, count_runs, &runs, &error));
	g_assert_error (error, G_IO_ERROR, G_IO_ERROR_CANCELLED);
	g_clear_error (&error);
	g_assert_true (lrg_air_responses_bake (responses, snap, 2, 0.2f, 0.0f, LRG_AIR_BACKEND_CPU, NULL, count_runs, &runs, &error));
	g_assert_no_error (error);
	for (i = 0; i < n; i++)
		g_assert_true (lrg_air_responses_is_known (responses, snap, i, 0.5f));
	g_test_message ("%u responses, %.1f KiB", lrg_air_responses_get_n_pairs (responses),
	                (gdouble) lrg_air_responses_get_memory (responses) / 1024.0);
}

/* What the user asked for, at one gain: loud and dense in the bathroom,
 * quieter at every step away and round the corner, and duller at every step.
 * Live waves (25 cm) are held against finer ones (12.5 cm). */
static void
test_flat (void)
{
	LrgAirResponses           *stores[2];
	LrgAirGrid                *grid = NULL;
	g_autoptr(LrgAirSnapshot)  snap = NULL;
	gdouble                    level[2][4][LRG_AIR_N_BANDS];
	gdouble                    loud[2][4];
	gdouble                    apart = 0.0;
	gdouble                    worst = 0.0;
	guint                      s;
	guint                      i;
	guint                      b;

	for (s = 0; s < 2; s++)
		grid = measured_flat (1u - s, &stores[s]);
	snap = lrg_air_grid_ref_snapshot (grid);

	for (s = 0; s < 2; s++)
		for (i = 0; i < 4; i++)
		{
			g_autoptr(LrgAirSound) sound = still_sound (grid, stores[s], walk[i].at, LRG_AIR_EARS_POINT);
			g_autofree gfloat     *x = click_through (sound, shot_at, RATE);

			octaves (x, RATE, level[s][i]);
			loud[s][i] = loudest (x, RATE, 50);
			g_test_message ("%s, %s: %.1f dB in the loudest 50 ms, octaves %.1f %.1f %.1f %.1f %.1f %.1f %.1f %.1f", s == 0 ? "live" : "fine",
			                walk[i].name, loud[s][i], level[s][i][0], level[s][i][1], level[s][i][2], level[s][i][3], level[s][i][4],
			                level[s][i][5], level[s][i][6], level[s][i][7]);
		}
	for (s = 0; s < 2; s++)
	{
		/* in the open it would be 0 dB at 1 m, in every octave */
		for (b = 2; b < 7; b++)
			g_assert_cmpfloat (level[s][0][b], >, 4.0);
		for (i = 1; i < 4; i++)
		{
			g_assert_cmpfloat (loud[s][i], <, loud[s][i - 1u] - 1.0);
			g_test_message ("%s, %s: brightness %.1f dB", s == 0 ? "live" : "fine", walk[i].name, brightness (level[s][i]));
			g_assert_cmpfloat (brightness (level[s][i]), <, brightness (level[s][i - 1u]) - 0.5);
		}
		g_assert_cmpfloat (level[s][3][5] - level[s][0][5], <, -25.0);
	}
	for (i = 0; i < 4; i++)
		for (b = 0; b < LRG_AIR_N_BANDS; b++)
		{
			apart += fabs (level[0][i][b] - level[1][i][b]) / (4 * LRG_AIR_N_BANDS);
			worst = MAX (worst, fabs (level[0][i][b] - level[1][i][b]));
		}
	g_test_message ("live against fine: %.1f dB on average, %.1f at worst", apart, worst);
	g_assert_cmpfloat (apart, <, 4.0);
	g_assert_cmpfloat (worst, <, 12.0);

	/* what is played is what was worked out */
	for (i = 0; i < 4; i++)
	{
		g_autoptr(LrgAirPaths)  paths = lrg_air_paths_new (snap);
		g_autofree gfloat      *x = NULL;
		gdouble                 exact[LRG_AIR_N_BANDS];
		guint                   n;

		lrg_air_paths_set_listener (paths, walk[i].at, 60.0f);
		x = lrg_air_responses_make_response (stores[1], paths, shot_at, RATE, 1.0f, &n, NULL);
		octaves (x, n, exact);
		for (b = 0; b < LRG_AIR_N_BANDS; b++)
			g_assert_cmpfloat (fabs (exact[b] - level[1][i][b]), <, 2.0);
	}
}

/* The octaves above the kept waves are a rule.  Here it is held against waves
 * that go higher: the same shot in the same furnished flat, by LrgAirWave with
 * cells of 6.25, 3.125 and 2 cm, once for each octave with walls that swallow in
 * every octave what the table gives for that one (examples/air-sound --finer).
 * Decibels of |H|^2, 0 for 1 m in the open; all at one gain. */
static void
test_finer_waves (gconstpointer data)
{
	static const gchar *const  names[4] = { "bathroom", "corridor", "round the corner", "next room" };
	const guint                s = GPOINTER_TO_UINT (data);
	LrgAirResponses           *store = NULL;
	LrgAirGrid                *grid = measured_flat (s, &store);
	g_autoptr(LrgAirSnapshot)  snap = lrg_air_grid_ref_snapshot (grid);
	gdouble                    sum[4] = { 0.0 };
	gdouble                    count[4] = { 0.0 };
	gdouble                    square = 0.0;
	gdouble                    all = 0.0;
	guint                      i;
	guint                      b;

	for (i = 0; i < G_N_ELEMENTS (ears); i++)
	{
		g_autoptr(LrgAirPaths) paths = lrg_air_paths_new (snap);
		g_autofree gfloat     *x = NULL;
		gdouble                level[LRG_AIR_N_BANDS];
		guint                  n;

		lrg_air_paths_set_listener (paths, ears[i].at, 60.0f);
		x = lrg_air_responses_make_response (store, paths, shot_at, RATE, 0.5f, &n, NULL);
		octaves (x, n, level);
		for (b = 0; b < 3; b++)
		{
			const gdouble off = level[b + 3u] - ears[i].level[b];

			sum[ears[i].where] += off;
			count[ears[i].where] += 1.0;
			square += off * off / (3 * G_N_ELEMENTS (ears));
			all += off / (3 * G_N_ELEMENTS (ears));
		}
	}
	for (i = 0; i < 4; i++)
		g_test_message ("waves of %s cm and the rule above them, %s: %+.1f dB", s == 0 ? "12.5" : "25", names[i], sum[i] / count[i]);
	g_test_message ("all: %+.1f dB, %.1f rms", all, sqrt (square));
	g_assert_cmpfloat (fabs (all), <, 2.5);
	g_assert_cmpfloat (sqrt (square), <, s == 0 ? 2.4 : 3.5);
	/* a small hard room does not ring louder than it is, nor does a room
	 * two doors away */
	g_assert_cmpfloat (fabs (sum[0] / count[0]), <, 2.5);
	g_assert_cmpfloat (sum[3] / count[3], <, s == 0 ? 3.0 : 4.5);
}

/* What is played before there are waves, by the paths alone, against waves, over
 * many pairs of places in and around the flat: not louder or quieter on the
 * whole.  And the same there and back. */
static void
test_paths_alone (void)
{
	g_autoptr(LrgWorld3D)      world = NULL;
	g_autoptr(LrgAirGrid)      grid = furnished_flat (&world);
	g_autoptr(LrgAirSnapshot)  snap = lrg_air_grid_ref_snapshot (grid);
	g_autoptr(LrgAirResponses) store = lrg_air_responses_new ();
	const guint                n = lrg_air_responses_add_places (store, snap, NULL, 0.0f, 0.0f);
	gdouble                    sum[2] = { 0.0, 0.0 };
	gdouble                    square[2] = { 0.0, 0.0 };
	guint                      pairs[2] = { 0, 0 };
	gdouble                    turned = 0.0;
	guint                      n_turned = 0;
	guint                      i;
	guint                      k;

	for (i = 0; i < n; i += 4)
	{
		g_autoptr(LrgAirPaths) paths = lrg_air_paths_new (snap);
		gfloat                 here[3];

		lrg_air_responses_get_place (store, i, here);
		g_assert_true (lrg_air_responses_measure (store, snap, 1, i, 0.4f, 0.0f, LRG_AIR_BACKEND_CPU, NULL, NULL));
		lrg_air_paths_set_listener (paths, here, 60.0f);
		for (k = 0; k < n; k++)
		{
			g_autofree gfloat *waves = NULL;
			g_autofree gfloat *alone = NULL;
			gfloat             there[3];
			gdouble            a[LRG_AIR_N_BANDS];
			gdouble            b[LRG_AIR_N_BANDS];
			LrgAirPath         path;
			guint              length;
			guint              hidden;

			lrg_air_responses_get_place (store, k, there);
			if (k == i || !lrg_air_paths_find (paths, there, &path))
				continue;
			waves = lrg_air_responses_make_response (store, paths, there, RATE, 0.6f, &length, NULL);
			octaves (waves, length, a);
			alone = lrg_air_responses_make_response (NULL, paths, there, RATE, 0.6f, &length, NULL);
			octaves (alone, length, b);
			hidden = path.in_sight ? 0 : 1;
			/* the octave of 125 Hz is in the waves and is no guess in the
			 * tables, as that of 63 is */
			sum[hidden] += b[1] - a[1];
			square[hidden] += (b[1] - a[1]) * (b[1] - a[1]);
			pairs[hidden]++;
			if (k % 5 == 0)
			{
				g_autoptr(LrgAirPaths) back = lrg_air_paths_new (snap);
				g_autofree gfloat     *other = NULL;

				lrg_air_paths_set_listener (back, there, 60.0f);
				other = lrg_air_responses_make_response (NULL, back, here, RATE, 0.6f, &length, NULL);
				octaves (other, length, a);
				turned += fabs (a[1] - b[1]);
				n_turned++;
			}
		}
	}
	for (i = 0; i < 2; i++)
	{
		g_test_message ("%s, %u pairs, 125 Hz: paths alone %+.1f dB of the waves on average, off by %.1f (rms)", i == 0 ? "in sight" : "hidden",
		                pairs[i], sum[i] / pairs[i], sqrt (square[i] / pairs[i]));
		g_assert_cmpuint (pairs[i], >, 10);
		g_assert_cmpfloat (fabs (sum[i] / pairs[i]), <, 4.0);
		g_assert_cmpfloat (sqrt (square[i] / pairs[i]), <, 7.0);
	}
	/* each is another piece of noise, 88 Hz wide and a tenth of a second long
	 * or so, which alone makes some 2 dB between two of them */
	g_test_message ("there and back: %.1f dB apart on average, %u pairs", turned / n_turned, n_turned);
	g_assert_cmpuint (n_turned, >, 10);
	g_assert_cmpfloat (turned / n_turned, <, 2.0);
}

/* ==========================================================================
 * Playing
 * ========================================================================== */

/* In the open: a quarter of the pressure at four metres, on time. */
static void
test_open_air (void)
{
	const gfloat           listener[3] = { 0.0f, 1.6f, 0.0f };
	const gfloat           source[3] = { 0.0f, 1.6f, -4.0f };
	g_autoptr(LrgAirSound) sound = lrg_air_sound_new (RATE, 0);
	g_autofree gfloat     *tone = g_new (gfloat, RATE);
	g_autofree gfloat     *out = g_new0 (gfloat, RATE);
	gdouble                c = 0.0;
	gdouble                s = 0.0;
	gdouble                phase;
	guint                  id;
	guint                  i;

	for (i = 0; i < RATE; i++)
		tone[i] = (gfloat) sin (2.0 * G_PI * 500.0 * i / RATE);
	lrg_air_sound_set_offline (sound, TRUE);
	lrg_air_sound_set_grid (sound, NULL);
	lrg_air_sound_set_ears (sound, LRG_AIR_EARS_POINT);
	lrg_air_sound_set_listener (sound, listener, NULL, NULL);
	id = lrg_air_sound_play (sound, tone, RATE, FALSE, source);
	lrg_air_sound_update (sound);
	/* nothing before it can be there, but for the filter's few samples */
	lrg_air_sound_render_pressure (sound, out, RATE, 1);
	for (i = 0; i < (guint) (4.0 / SPEED * RATE) - 8u; i++)
		g_assert_cmpfloat (fabsf (out[i]), <, 1e-6f);
	for (i = 4800; i < 4800 + 38400; i++)
	{
		c += out[i] * cos (2.0 * G_PI * 500.0 * i / RATE) / 19200.0;
		s += out[i] * sin (2.0 * G_PI * 500.0 * i / RATE) / 19200.0;
	}
	/* sin (w (t - r / c)) */
	phase = fmod (-atan2 (c, s) / (2.0 * G_PI) - 500.0 * 4.0 / SPEED + 10.5, 1.0) - 0.5;
	g_test_message ("4 m: %.4f of 1 m, %.1f us off", hypot (c, s), phase / 500.0 * 1e6);
	g_assert_cmpfloat (fabs (hypot (c, s) - 0.25), <, 0.003);
	g_assert_cmpfloat (fabs (phase) / 500.0, <, 5e-6);
	g_assert_true (lrg_air_sound_is_playing (sound, id));
	g_assert_cmpuint (lrg_air_sound_get_n_playing (sound), ==, 1);
	/* and it is over some time after its end */
	for (i = 0; i < 4; i++)
		lrg_air_sound_render_pressure (sound, out, RATE / 2u, 1);
	lrg_air_sound_update (sound);
	g_assert_false (lrg_air_sound_is_playing (sound, id));
	g_assert_cmpuint (lrg_air_sound_get_n_playing (sound), ==, 0);
}

/* A source that comes at 20 m/s is higher by 1 / (1 - v / c), one that goes
 * lower. */
static void
test_pitch (void)
{
	const gfloat           listener[3] = { 0.0f, 1.6f, 0.0f };
	g_autoptr(LrgAirSound) sound = lrg_air_sound_new (RATE, 4);
	g_autofree gfloat     *tone = g_new (gfloat, 48);
	guint                  way;
	guint                  i;

	for (i = 0; i < 48; i++)
		tone[i] = (gfloat) sin (2.0 * G_PI * i / 48.0);
	lrg_air_sound_set_offline (sound, TRUE);
	lrg_air_sound_set_ears (sound, LRG_AIR_EARS_POINT);
	lrg_air_sound_set_listener (sound, listener, NULL, NULL);
	for (way = 0; way < 2; way++)
	{
		const gdouble speed = way == 0 ? 20.0 : -20.0;       /* toward the listener */
		gfloat        at[3] = { 0.0f, 1.6f, way == 0 ? -45.0f : -5.0f };
		const guint   id = lrg_air_sound_play (sound, tone, 48, TRUE, at);
		gdouble       first = 0.0;
		gdouble       last = 0.0;
		guint         crossings = 0;
		gfloat        before = 0.0f;
		guint         block;

		for (block = 0; block < 300; block++)
		{
			gfloat out[256] = { 0.0f };

			at[2] += (gfloat) (speed * 256.0 / RATE);
			lrg_air_sound_move (sound, id, at, NULL);
			lrg_air_sound_update (sound);
			lrg_air_sound_render_pressure (sound, out, 256, 1);
			for (i = 0; i < 256 && block >= 100; i++)
			{
				if (before < 0.0f && out[i] >= 0.0f)
				{
					const gdouble when = block * 256.0 + i - out[i] / (out[i] - before);

					if (crossings++ == 0)
						first = when;
					last = when;
				}
				before = out[i];
			}
		}
		{
			const gdouble found = (crossings - 1u) / (last - first) * RATE;
			const gdouble law = 1000.0 / (1.0 - speed / SPEED);

			g_test_message ("%+.0f m/s: %.2f Hz, Doppler %.2f", speed, found, law);
			physics_check ("sound", physics_words ("1 kHz from a source at %+.0f m/s", speed), "Doppler", "Hz", law,
			               found, 1.0);
			g_assert_cmpfloat (fabs (found - law), <, 1.0);
		}
		lrg_air_sound_stop (sound, id);
		lrg_air_sound_update (sound);
	}
}

/* How far the loudest line beside a tone is below it, in decibels, looking 20 to
 * 300 Hz to both sides of it. */
static gdouble
beside_tone (const gfloat *x,
             guint         n,
             gdouble       f)
{
	gdouble tone = 0.0;
	gdouble most = 0.0;
	gint    k;

	for (k = -150; k <= 150; k++)
	{
		const gdouble w = 2.0 * G_PI * (f + 2.0 * k) / RATE;
		gdouble       re = 0.0;
		gdouble       im = 0.0;
		gdouble       e;
		guint         i;

		for (i = 0; i < n; i++)
		{
			/* Blackman and Harris: what leaks is below -92 dB */
			const gdouble p = 2.0 * G_PI * i / n;
			const gdouble v = x[i] * (0.35875 - 0.48829 * cos (p) + 0.14128 * cos (2.0 * p) - 0.01168 * cos (3.0 * p));

			re += v * cos (w * i);
			im += v * sin (w * i);
		}
		e = re * re + im * im;
		if (ABS (k) <= 8)
			tone = MAX (tone, e);
		else if (ABS (k) >= 10)
			most = MAX (most, e);
	}
	return 10.0 * log10 (most / tone);
}

typedef struct
{
	LrgAirSound *sound;
	gfloat      *out;
	guint        n;
	gint         done;
} Device;

/* What an audio device does: 1024 samples at once, 47 times a second. */
static gpointer
play_device (gpointer data)
{
	Device      *device = data;
	const gint64 begin = g_get_monotonic_time ();
	guint        at;

	for (at = 0; at + 1024u <= device->n; at += 1024u)
	{
		const gint64 due = begin + (gint64) at * 1000000 / (gint64) RATE;
		const gint64 now = g_get_monotonic_time ();

		if (due > now)
			g_usleep ((gulong) (due - now));
		lrg_air_sound_render_pressure (device->sound, device->out + at, 1024, 1);
	}
	g_atomic_int_set (&device->done, 1);
	return NULL;
}

/* What comes at 20 m/s is one tone, not one that warbles with the frames of the
 * game: with 60 frames a second, with frames of uneven length, and live with a
 * device that takes 21 ms at once.  The right mean pitch does not show that. */
static void
test_steady_pitch (void)
{
	const gfloat           listener[3] = { 0.0f, 1.6f, 0.0f };
	const guint            n = 2u * RATE;
	const gdouble          pitch = 1000.0 / (1.0 - 20.0 / SPEED);
	gfloat                 tone[48];
	guint                  way;
	guint                  i;

	for (i = 0; i < 48; i++)
		tone[i] = (gfloat) sin (2.0 * G_PI * i / 48.0);
	/* the device keeps to the clock, and other programs may hold it or the game
	 * up: up to five tries for one that nobody disturbed */
	for (way = 0; way < 7; way++)
	{
		g_autoptr(LrgAirSound) sound = lrg_air_sound_new (RATE, 4);
		g_autoptr(GRand)       rand = g_rand_new_with_seed (3);
		g_autofree gfloat     *out = g_new0 (gfloat, n);
		gfloat                 at[3] = { 0.0f, 1.6f, -60.0f };
		gdouble                found;
		guint                  id;

		if (way >= 2 && g_getenv ("LRG_TEST_MEMCHECK") != NULL)
			break;
		lrg_air_sound_set_offline (sound, way < 2);
		lrg_air_sound_set_live (sound, 0.0f, 0.5f, 12.0f, NULL);
		lrg_air_sound_set_ears (sound, LRG_AIR_EARS_POINT);
		lrg_air_sound_set_listener (sound, listener, NULL, NULL);
		id = lrg_air_sound_play (sound, tone, 48, TRUE, at);
		lrg_air_sound_update (sound);
		if (way < 2)
		{
			guint done = 0;

			while (done < n)
			{
				const guint frame = MIN (way == 0 ? 800u : (guint) g_rand_int_range (rand, 300, 1700), n - done);

				at[2] = -60.0f + 20.0f * (gfloat) done / (gfloat) RATE;
				lrg_air_sound_move (sound, id, at, NULL);
				lrg_air_sound_update (sound);
				lrg_air_sound_render_pressure (sound, out + done, frame, 1);
				done += frame;
			}
		}
		else
		{
			Device       device = { sound, out, n, 0 };
			GThread     *thread = g_thread_new ("device", play_device, &device);
			const gint64 begin = g_get_monotonic_time ();

			while (!g_atomic_int_get (&device.done))
			{
				at[2] = -60.0f + 20.0f * (gfloat) (g_get_monotonic_time () - begin) * 1e-6f;
				lrg_air_sound_move (sound, id, at, NULL);
				lrg_air_sound_update (sound);
				g_usleep (16600);
			}
			g_thread_join (thread);
		}
		found = beside_tone (out + RATE, 24000, pitch);
		g_test_message ("%s: loudest line beside the tone %.1f dB", way == 0 ? "60 frames a second" : way == 1 ? "uneven frames" : "live",
		                found);
		if (way < 2)
			g_assert_cmpfloat (found, <, -40.0);
		else if (found < -30.0)
			break;
		else
			g_assert_cmpuint (way, <, 6);
	}
}

/* Out in the open behind a house: there is a way over its roof, however far off
 * the source is, and at most 25 dB are lost at its two edges (ISO 9613-2). */
static void
test_far_ways (void)
{
	const gfloat              min[3] = { 0.0f, -1.0f, 0.0f };
	const gfloat              size[3] = { 128.0f, 32.0f, 128.0f };
	const gfloat              listener[3] = { 64.0f, 1.6f, 20.0f };
	const gfloat              shut_in[3] = { 20.0f, 1.6f, 100.0f };
	g_autoptr(LrgAirGrid)     grid = lrg_air_grid_new (min, size, 0.25f);
	const guint               wall = flat_material (grid, 0.05f, 240.0f);
	g_autoptr(LrgAirSnapshot) snap = NULL;
	g_autoptr(LrgAirPaths)    paths = NULL;
	LrgAirPath                path;
	guint                     i;

	box (grid, 0.0f, -1.0f, 0.0f, 128.0f, 0.0f, 128.0f, wall);
	box (grid, 34.0f, 0.0f, 24.0f, 94.0f, 6.0f, 30.0f, wall);
	{
		const gfloat a[3] = { 18.0f, 0.25f, 98.0f };
		const gfloat b[3] = { 22.0f, 3.0f, 102.0f };

		room (grid, a, b, 0.25f, wall);
	}
	lrg_air_grid_update (grid);
	lrg_air_grid_update (grid);
	snap = lrg_air_grid_ref_snapshot (grid);
	paths = lrg_air_paths_new (snap);
	lrg_air_paths_set_listener (paths, listener, 200.0f);
	for (i = 0; i < 12; i++)
	{
		const gfloat  source[3] = { 64.0f, 1.6f, 34.0f + 8.0f * (gfloat) i };
		const gdouble law = hypot (4.0, 4.4) + 6.0 + hypot (source[2] - 30.0, 4.4);
		guint         b;

		g_assert_true (lrg_air_paths_find (paths, source, &path));
		g_assert_false (path.in_sight);
		g_test_message ("%.0f m away: way %.2f m, by hand %.2f; %.1f dB at 1 kHz", (gdouble) (source[2] - listener[2]), (gdouble) path.length,
		                law, (gdouble) path.loss[4]);
		physics_check ("sound", physics_words ("Way over a house, %.0f m apart", (gdouble) (source[2] - listener[2])), "geometry", "m", law,
		               path.length, 0.02 * law);
		g_assert_cmpfloat (fabs (path.length - law), <, 0.02 * law);
		for (b = 0; b < LRG_AIR_N_BANDS; b++)
			g_assert_cmpfloat (path.loss[b] - lrg_air_attenuation (lrg_air_band_frequency (b), 293.15f, 0.5f, 101325.0f) * path.length, <,
			                   25.01f);
	}
	/* nothing gets out of a closed room */
	g_assert_false (lrg_air_paths_find (paths, shut_in, &path));
}

/* From further away than a sound can be late, and nearer again: it is faint, and
 * what is read stays inside of what is kept of it.  When it starts to move
 * decides which part of that is at hand, so there are many moments. */
static void
test_too_far (void)
{
	static const gfloat cases[3][2] = { { 400.0f, 80.0f }, { 600.0f, 250.0f }, { 1000.0f, 300.0f } };     /* m, m/s */
	const gfloat        listener[3] = { 0.0f, 1.6f, 0.0f };
	gfloat              tone[240];
	guint               c;
	guint               start;
	guint               i;

	for (i = 0; i < 240; i++)
		tone[i] = 10.0f * (gfloat) sin (2.0 * G_PI * i / 240.0);
	for (c = 0; c < G_N_ELEMENTS (cases); c++)
	{
		gfloat peak = 0.0f;

		for (start = 0; start < 48; start++)
		{
			g_autoptr(LrgAirSound) sound = lrg_air_sound_new (RATE, 2);
			gfloat                 at[3] = { 0.0f, 1.6f, -cases[c][0] };
			guint                  id;
			guint                  frame;

			lrg_air_sound_set_offline (sound, TRUE);
			lrg_air_sound_set_ears (sound, LRG_AIR_EARS_POINT);
			lrg_air_sound_set_listener (sound, listener, NULL, NULL);
			id = lrg_air_sound_play (sound, tone, 240, TRUE, at);
			for (frame = 0; frame < start + 30u; frame++)
			{
				gfloat out[800] = { 0.0f };

				if (frame > start)
					at[2] += cases[c][1] / 60.0f;
				lrg_air_sound_move (sound, id, at, NULL);
				lrg_air_sound_update (sound);
				lrg_air_sound_render_pressure (sound, out, 800, 1);
				for (i = 0; i < 800; i++)
				{
					g_assert_true (isfinite (out[i]));
					peak = MAX (peak, fabsf (out[i]));
				}
			}
		}
		g_test_message ("from %.0f m at %.0f m/s: %.4f Pa at most", (gdouble) cases[c][0], (gdouble) cases[c][1], (gdouble) peak);
		/* 10 Pa at 1 m, never nearer than 270 m */
		g_assert_cmpfloat (peak, <, 0.05f);
	}
}

/* One that a language binding makes, without lrg_air_sound_new(). */
static void
test_made_by_type (void)
{
	const gfloat           listener[3] = { 0.0f, 1.6f, 0.0f };
	const gfloat           source[3] = { 0.0f, 1.6f, -1.0f };
	const gfloat           click[1] = { 1.0f };
	g_autoptr(LrgAirSound) sound = g_object_new (LRG_TYPE_AIR_SOUND, NULL);
	g_autoptr(LrgAirSound) small = lrg_air_sound_new (44100, 3);
	gfloat                 out[2400] = { 0.0f };
	gfloat                 peak = 0.0f;
	guint                  rate;
	guint                  most;
	guint                  i;

	g_object_get (sound, "rate", &rate, "max-sources", &most, NULL);
	g_assert_cmpuint (rate, ==, 48000);
	g_assert_cmpuint (most, ==, 32);
	g_object_get (small, "rate", &rate, "max-sources", &most, NULL);
	g_assert_cmpuint (rate, ==, 44100);
	g_assert_cmpuint (most, ==, 3);
	lrg_air_sound_set_offline (sound, TRUE);
	lrg_air_sound_set_listener (sound, listener, NULL, NULL);
	g_assert_cmpuint (lrg_air_sound_play (sound, click, 1, TRUE, source), !=, 0);
	lrg_air_sound_update (sound);
	lrg_air_sound_render_pressure (sound, out, 2400, 1);
	for (i = 0; i < 2400; i++)
		peak = MAX (peak, fabsf (out[i]));
	g_assert_cmpfloat (peak, >, 0.1f);
}

/* Ears: later by Woodworth's way round the head, duller by its shadow, and
 * the same in front. */
static void
test_ears (void)
{
	const gfloat           listener[3] = { 0.0f, 1.6f, 0.0f };
	const gfloat           click[1] = { 1.0f };
	const gfloat           degrees[4] = { 0.0f, 30.0f, 60.0f, 90.0f };
	g_autoptr(LrgAirSound) sound = lrg_air_sound_new (RATE, 4);
	guint                  a;

	lrg_air_sound_set_offline (sound, TRUE);
	lrg_air_sound_set_listener (sound, listener, NULL, NULL);
	for (a = 0; a < 4; a++)
	{
		const gdouble      angle = degrees[a] * G_PI / 180.0;
		const gfloat       source[3] = { 3.0f * (gfloat) sin (angle), 1.6f, -3.0f * (gfloat) cos (angle) };
		g_autofree gfloat *out = g_new0 (gfloat, 2u * RATE);
		g_autofree gfloat *left = g_new (gfloat, RATE);
		g_autofree gfloat *right = g_new (gfloat, RATE);
		gdouble            in_left[LRG_AIR_N_BANDS];
		gdouble            in_right[LRG_AIR_N_BANDS];
		gdouble            when[2] = { 0.0, 0.0 };
		const gdouble      law = 0.0875 / SPEED * (angle + sin (angle)) * 1e6;
		guint              i;

		lrg_air_sound_play (sound, click, 1, FALSE, source);
		lrg_air_sound_update (sound);
		lrg_air_sound_render_pressure (sound, out, RATE, 2);
		for (i = 0; i < RATE; i++)
		{
			left[i] = out[2u * i];
			right[i] = out[2u * i + 1u];
		}
		octaves (left, RATE, in_left);
		octaves (right, RATE, in_right);
		{
			/* when half of its high notes are there: the delay of 2 kHz */
			guint ear;

			for (ear = 0; ear < 2; ear++)
			{
				const gfloat *x = ear == 0 ? left : right;
				gdouble       top = 0.0;

				for (i = 0; i < RATE; i++)
					top = MAX (top, fabs (x[i]));
				for (i = 1; i < RATE && fabsf (x[i]) < 0.5 * top; i++)
					;
				when[ear] = i - 1u + (0.5 * top - fabs (x[i - 1u])) / (fabs (x[i]) - fabs (x[i - 1u]));
			}
		}
		g_test_message ("%.0f degrees: %.0f us between the ears, Woodworth %.0f; 63 Hz %+.1f dB, 4 kHz %+.1f dB", (gdouble) degrees[a],
		                (when[0] - when[1]) / RATE * 1e6, law, in_right[0] - in_left[0], in_right[6] - in_left[6]);
		physics_check ("sound", physics_words ("Between the ears, %.0f degrees to the side", (gdouble) degrees[a]), "Woodworth", "us", law,
		               (when[0] - when[1]) / RATE * 1e6, 25.0);
		g_assert_cmpfloat (fabs ((when[0] - when[1]) / RATE * 1e6 - law), <, 25.0);
		if (a == 0)
			g_assert_cmpfloat (fabs (in_right[6] - in_left[6]), <, 0.1);
		else
			g_assert_cmpfloat (in_right[6] - in_left[6], >, 3.0 * a);
		/* long waves do not see a head */
		g_assert_cmpfloat (fabs (in_right[0] - in_left[0]), <, 1.0);
	}
}

/* A tone that goes on while its source, the listener and a door move: what is
 * left when the tone is taken out must stay small.  A step anywhere would
 * stand out in it. */
static void
test_no_clicks (void)
{
	guint                      door;
	g_autoptr(LrgAirGrid)      grid = two_rooms (&door);
	g_autoptr(LrgAirResponses) responses = lrg_air_responses_new ();
	g_autoptr(LrgAirSnapshot)  snap = lrg_air_grid_ref_snapshot (grid);
	const gfloat               start[3] = { 9.0f, 1.6f, 3.0f };
	g_autoptr(LrgAirSound)     sound = NULL;
	g_autofree gfloat         *tone = g_new (gfloat, 480);
	const guint                blocks = 940;                 /* 5 s */
	g_autofree gfloat         *all = g_new0 (gfloat, blocks * 256u);
	const gdouble              turn = 2.0 * cos (2.0 * G_PI * 200.0 / RATE);
	gdouble                    most = 0.0;
	gdouble                    worst = 0.0;
	guint                      worst_at = 0;
	guint                      id = 0;
	guint                      block;
	guint                      i;

	for (i = 0; i < 480; i++)
		tone[i] = (gfloat) sin (2.0 * G_PI * i / 240.0);
	(void) lrg_air_responses_add_places (responses, snap, NULL, 0.0f, 0.0f);
	g_assert_true (lrg_air_responses_bake (responses, snap, 1, 0.3f, 0.0f, LRG_AIR_BACKEND_CPU, NULL, NULL, NULL, NULL));
	sound = still_sound (grid, responses, start, LRG_AIR_EARS_POINT);
	for (block = 0; block < blocks; block++)
	{
		const gdouble t = block * 256.0 / RATE;
		/* the source from one room into the other and back, the listener a
		 * few steps to the side */
		const gfloat  source[3] = { (gfloat) (5.9 + 3.0 * cos (2.0 * t)), 1.5f, 1.9f };
		const gfloat  listener[3] = { 9.0f, 1.6f, (gfloat) (3.0 + 1.2 * sin (1.3 * t)) };

		if (block == 0)
			id = lrg_air_sound_play (sound, tone, 480, TRUE, source);
		if (block % 3 == 0)
		{
			lrg_air_sound_move (sound, id, source, NULL);
			lrg_air_sound_set_listener (sound, listener, NULL, NULL);
			lrg_air_sound_update (sound);
		}
		if (block == 600 || block == 760)
		{
			lrg_air_grid_set_shape_enabled (grid, door, block == 600);
			lrg_air_grid_update (grid);
			lrg_air_grid_update (grid);
		}
		lrg_air_sound_render_pressure (sound, all + block * 256u, 256, 1);
	}
	for (i = 24000; i < blocks * 256u; i++)
	{
		const gdouble rest = all[i] - turn * all[i - 1u] + all[i - 2u];

		g_assert_true (isfinite (all[i]));
		most = MAX (most, fabs (all[i]));
		if (fabs (rest) > worst)
		{
			worst = fabs (rest);
			worst_at = i;
		}
	}
	/* a step of a hundredth of the tone, or a corner in it that sharp */
	g_test_message ("loudest %.3f Pa, largest step %.5f (%.1f dB) at %.3f s", most, worst, 20.0 * log10 (worst / most),
	                worst_at / (gdouble) RATE);
	g_assert_cmpfloat (worst, <, 0.01 * most);
}

/* Whether checks that take most of the time are compiled in or run beside. */
static gboolean
is_watched (void)
{
#ifdef __SANITIZE_ADDRESS__
	return TRUE;
#else
	return g_getenv ("LRG_TEST_MEMCHECK") != NULL;
#endif
}

/* Seconds to wait for what takes at most @seconds when nothing slows it. */
static gdouble
patience (gdouble seconds)
{
	return is_watched () ? 40.0 * seconds : seconds;
}

/* More sounds than responses: they share, nothing is lost, and the block is
 * done long before the next. */
static void
test_many (void)
{
	guint                      door;
	g_autoptr(LrgAirGrid)      grid = two_rooms (&door);
	g_autoptr(LrgAirResponses) responses = lrg_air_responses_new ();
	const gfloat               listener[3] = { 9.0f, 1.6f, 3.0f };
	g_autofree gfloat         *noise = g_new (gfloat, RATE);
	g_autofree gfloat         *out = g_new (gfloat, 2u * RATE);
	static const guint         counts[3] = { 1, 8, 32 };
	gdouble                    power[2] = { 0.0, 0.0 };
	gdouble                    one = 0.0;
	guint                      c;
	guint                      i;

	{
		g_autoptr(GRand) rand = g_rand_new_with_seed (5);

		for (i = 0; i < RATE; i++)
			noise[i] = (gfloat) g_rand_double_range (rand, -0.1, 0.1);
	}
	for (c = 0; c < 4; c++)
	{
		/* the last round has a response for each */
		const guint            n = counts[MIN (c, 2u)];
		g_autoptr(LrgAirSound) sound = still_sound (grid, responses, listener, LRG_AIR_EARS_HEADPHONES);
		gdouble                mean;
		gdouble                worst;

		lrg_air_sound_set_max_responses (sound, c == 3 ? 32 : 8);
		for (i = 0; i < n; i++)
		{
			const gfloat at[3] = { 1.3f + 0.27f * (gfloat) i + (i > 16 ? 0.4f : 0.0f), 1.5f, 1.4f + 0.4f * (gfloat) (i % 8) };

			/* each another part of the noise, so that they add up as powers */
			g_assert_cmpuint (lrg_air_sound_play (sound, noise + 1000u * i, RATE - 1000u * i, TRUE, at), >, 0);
		}
		lrg_air_sound_update (sound);
		memset (out, 0, 2u * RATE * sizeof (gfloat));
		lrg_air_sound_render_pressure (sound, out, RATE, 2);
		lrg_air_sound_get_load (sound, NULL, NULL);
		memset (out, 0, 2u * RATE * sizeof (gfloat));
		lrg_air_sound_render_pressure (sound, out, RATE, 2);
		lrg_air_sound_get_load (sound, &mean, &worst);
		/* another program can have had the core for this one alone: then again */
		for (i = 0; i < 8 && c > 0 && mean >= 2.0 * n * one && !is_watched (); i++)
		{
			gdouble again;

			memset (out, 0, 2u * RATE * sizeof (gfloat));
			lrg_air_sound_render_pressure (sound, out, RATE, 2);
			lrg_air_sound_get_load (sound, &again, &worst);
			mean = MIN (mean, again);
		}
		if (c == 0)
			one = mean;
		g_test_message ("%u sounds, %u responses: %.0f us a block of 5333, %.0f at worst", n, c == 3 ? 32 : 8, mean, worst);
		if (c >= 2)
			for (i = 0; i < 2u * RATE; i++)
				power[c - 2u] += (gdouble) out[i] * out[i];
		if (!is_watched ())
			/* against one sound, not the clock: another program on the machine
			 * does not decide whether this passes */
			g_assert_cmpfloat (mean, <, 2.0 * n * one);
	}
	g_test_message ("shared against each its own: %.2f dB", 10.0 * log10 (power[0] / power[1]));
	g_assert_cmpfloat (fabs (10.0 * log10 (power[0] / power[1])), <, 1.5);
}

/* A mouth: behind it the high notes are gone. */
static void
test_directivity (void)
{
	const gfloat           listener[3] = { 0.0f, 1.6f, 0.0f };
	const gfloat           source[3] = { 0.0f, 1.6f, -3.0f };
	const gfloat           click[1] = { 1.0f };
	gfloat                 table[LRG_AIR_N_BANDS * LRG_AIR_N_ANGLES];
	gdouble                level[2][LRG_AIR_N_BANDS];
	g_autoptr(LrgAirSound) sound = lrg_air_sound_new (RATE, 4);
	guint                  way;
	guint                  b;
	guint                  a;

	for (b = 0; b < LRG_AIR_N_BANDS; b++)
		for (a = 0; a < LRG_AIR_N_ANGLES; a++)
			table[b * LRG_AIR_N_ANGLES + a] = -2.0f * (gfloat) b * (gfloat) a / (gfloat) (LRG_AIR_N_ANGLES - 1);
	lrg_air_sound_set_offline (sound, TRUE);
	lrg_air_sound_set_ears (sound, LRG_AIR_EARS_POINT);
	lrg_air_sound_set_listener (sound, listener, NULL, NULL);
	for (way = 0; way < 2; way++)
	{
		const gfloat       forward[3] = { 0.0f, 0.0f, way == 0 ? 1.0f : -1.0f };
		g_autofree gfloat *out = g_new0 (gfloat, RATE);
		const guint        id = lrg_air_sound_play (sound, click, 1, FALSE, source);

		lrg_air_sound_set_directivity (sound, id, table);
		lrg_air_sound_set_gain (sound, id, 2.0f);
		lrg_air_sound_move (sound, id, source, forward);
		lrg_air_sound_update (sound);
		lrg_air_sound_render_pressure (sound, out, RATE, 1);
		octaves (out, RATE, level[way]);
	}
	for (b = 0; b < LRG_AIR_N_BANDS; b++)
	{
		g_test_message ("%.0f Hz: front %.1f dB, behind %.1f less", (gdouble) lrg_air_band_frequency (b), level[0][b],
		                level[0][b] - level[1][b]);
		g_assert_cmpfloat (fabs (level[0][b] - 20.0 * log10 (2.0 / 3.0)), <, 0.6);
		g_assert_cmpfloat (fabs (level[0][b] - level[1][b] - 2.0 * b), <, 1.6);
	}
}

/* A beep for as long as it is asked. */
#define TEST_TYPE_BEEP (test_beep_get_type ())
G_DECLARE_FINAL_TYPE (TestBeep, test_beep, TEST, BEEP, GObject)

struct _TestBeep
{
	GObject parent_instance;
	guint   left;
};

static gboolean
test_beep_render (LrgAudioSource *source,
                  gfloat         *out,
                  guint           frames,
                  guint           channels,
                  guint           sample_rate)
{
	TestBeep *self = TEST_BEEP (source);
	guint     i;

	g_assert_cmpuint (channels, ==, 1);
	g_assert_cmpuint (sample_rate, ==, RATE);
	for (i = 0; i < frames && self->left > 0; i++, self->left--)
		out[i] += (self->left / 24u) & 1u ? 0.5f : -0.5f;
	return self->left > 0;
}

static void
test_beep_source_init (LrgAudioSourceInterface *iface)
{
	iface->render = test_beep_render;
}

G_DEFINE_FINAL_TYPE_WITH_CODE (TestBeep, test_beep, G_TYPE_OBJECT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_AUDIO_SOURCE, test_beep_source_init))

static void
test_beep_class_init (TestBeepClass *klass)
{
	(void) klass;
}

static void
test_beep_init (TestBeep *self)
{
	self->left = 24000;
}

static void
half (gfloat   *samples,
      guint     frames,
      guint     channels,
      guint     rate,
      gpointer  user_data)
{
	guint *calls = user_data;
	guint  i;

	g_assert_cmpuint (rate, ==, RATE);
	(*calls)++;
	for (i = 0; i < frames * channels; i++)
		samples[i] = 0.5f;
}

/* Through the mixer: 94 dB are 1 Pa, and a sample of 1 with that full scale;
 * another ear takes the built-in one's place. */
static void
test_mixer (void)
{
	const gfloat             listener[3] = { 0.0f, 1.6f, 0.0f };
	const gfloat             source[3] = { 0.0f, 1.6f, -1.0f };
	g_autoptr(LrgAudioMixer) mixer = lrg_audio_mixer_new (RATE, 2);
	g_autoptr(LrgAirSound)   sound = lrg_air_sound_new (RATE, 4);
	g_autoptr(TestBeep)      beep = g_object_new (TEST_TYPE_BEEP, NULL);
	g_autoptr(LrgWaveData)   wave = NULL;
	gfloat                   recorded[2400];
	guint                    calls = 0;
	guint                    id;
	guint                    round;
	guint                    i;

	lrg_air_sound_set_offline (sound, TRUE);
	lrg_air_sound_set_ears (sound, LRG_AIR_EARS_SPEAKERS);
	lrg_air_sound_set_full_scale (sound, 20.0f * log10f (4.0f / 20e-6f));       /* 4 Pa */
	lrg_air_sound_set_listener (sound, listener, NULL, NULL);
	g_assert_cmpuint (lrg_audio_mixer_play_source (mixer, LRG_AUDIO_SOURCE (sound), "master", 1.0), >, 0);
	/* half a sample of 6 dB more than 1 Pa: 1 Pa, a quarter of full */
	id = lrg_air_sound_play_source (sound, LRG_AUDIO_SOURCE (beep), 20.0f * log10f (2.0f / 20e-6f), source);
	g_assert_cmpuint (id, >, 0);
	for (round = 0; round < 3; round++)
	{
		g_autofree gfloat *out = NULL;
		gfloat             peak = 0.0f;
		gsize              n;

		lrg_air_sound_update (sound);
		out = lrg_audio_mixer_render (mixer, 9600, &n);
		for (i = 4000; i < n; i++)
			peak = MAX (peak, fabsf (out[i]));
		g_test_message ("round %u: peak %.3f", round, (gdouble) peak);
		if (round < 2)
			/* a square wave overshoots where its highest notes are missing */
			g_assert_cmpfloat (fabsf (peak - 0.25f), <, 0.05f);
	}
	lrg_air_sound_stop (sound, id);
	for (i = 0; i < 2400; i++)
		recorded[i] = (gfloat) sin (2.0 * G_PI * i / 48.0);
	wave = lrg_wave_data_new_from_samples (RATE, 32, 1, (const guint8 *) recorded, sizeof recorded);
	id = lrg_air_sound_play_wave (sound, wave, 94.0f, TRUE, source);
	g_assert_cmpuint (id, >, 0);
	for (round = 0; round < 4; round++)
	{
		g_autofree gfloat *out = NULL;
		gsize              n;

		lrg_air_sound_update (sound);
		if (round == 3)
			lrg_air_sound_set_ear_func (sound, half, &calls, NULL);
		out = lrg_audio_mixer_render (mixer, 9600, &n);
		if (round == 2)
		{
			gfloat peak = 0.0f;

			for (i = 0; i < n; i++)
				peak = MAX (peak, fabsf (out[i]));
			g_assert_cmpfloat (fabsf (peak - 0.25f), <, 0.01f);
		}
		if (round == 3)
			g_assert_cmpfloat (out[n - 1u], ==, 0.5f);
	}
	g_assert_cmpuint (calls, >, 0);
	/* one that plays and one that has not begun */
	lrg_air_sound_play_wave (sound, wave, 94.0f, TRUE, source);
	lrg_audio_source_reset (LRG_AUDIO_SOURCE (sound));
	for (round = 0; round < 8; round++)
	{
		g_autofree gfloat *out = NULL;
		gsize              n;

		lrg_air_sound_update (sound);
		out = lrg_audio_mixer_render (mixer, 9600, &n);
	}
	lrg_air_sound_update (sound);
	g_assert_cmpuint (lrg_air_sound_get_n_playing (sound), ==, 0);
	g_type_ensure (LRG_TYPE_AIR_EARS);
}

/* As in a game: threads work, nothing is known at first, then waves are; a
 * door shuts and the answer is there at once, and better a moment later. */
static void
test_live (void)
{
	guint                  door;
	g_autoptr(LrgAirGrid)  grid = two_rooms (&door);
	const gfloat           listener[3] = { 9.0f, 1.6f, 3.0f };
	const gfloat           source[3] = { 3.0f, 1.6f, 2.0f };
	g_autoptr(LrgAirSound) sound = lrg_air_sound_new (RATE, 8);
	g_autofree gfloat     *noise = g_new (gfloat, 9600);
	gdouble                power[3] = { 0.0, 0.0, 0.0 };
	guint                  stage;
	guint                  id;
	guint                  i;

	{
		g_autoptr(GRand) rand = g_rand_new_with_seed (5);

		for (i = 0; i < 9600; i++)
			noise[i] = (gfloat) g_rand_double_range (rand, -1.0, 1.0);
	}
	lrg_air_sound_set_live (sound, 0.5f, 0.2f, 12.0f, NULL);
	lrg_air_sound_set_grid (sound, grid);
	lrg_air_sound_set_listener (sound, listener, NULL, NULL);
	id = lrg_air_sound_play (sound, noise, 9600, TRUE, source);
	for (stage = 0; stage < 3; stage++)
	{
		const gint64 begin = g_get_monotonic_time ();
		gfloat       top = 0.0f;
		gdouble      quality = 0.0;

		if (stage > 0)
		{
			lrg_air_grid_set_shape_enabled (grid, door, stage == 1);
			lrg_air_grid_update (grid);
			lrg_air_grid_update (grid);
		}
		/* until what is played rests on waves again, or with the door shut
		 * until nothing more can come */
		while ((gdouble) (g_get_monotonic_time () - begin) * 1e-6 < (stage == 1 ? 1.5 : 1.0) * patience (stage == 1 ? 1.0 : 60.0))
		{
			gfloat out[2 * 256] = { 0.0f };

			lrg_air_sound_update (sound);
			lrg_air_sound_render_pressure (sound, out, 256, 2);
			g_usleep (3000);
			quality = lrg_air_sound_get_quality (sound, id, &top);
			if (stage != 1 && quality >= 0.99 && (gdouble) (g_get_monotonic_time () - begin) * 1e-6 > 0.6)
				break;
		}
		if (stage != 1)
		{
			g_assert_cmpfloat (quality, >=, 0.99);
			g_assert_cmpfloat (top, >, 80.0f);
		}
		for (i = 0; i < 400; i++)
		{
			gfloat out[2 * 256] = { 0.0f };
			guint  k;

			if (i % 8 == 0)
				lrg_air_sound_update (sound);
			lrg_air_sound_render_pressure (sound, out, 256, 2);
			for (k = 0; k < 512 && i >= 200; k++)
				power[stage] += (gdouble) out[k] * out[k];
		}
		g_test_message ("stage %u: quality %.2f, waves to %.0f Hz, %.1f dB after %.2f s", stage, quality, (gdouble) top,
		                10.0 * log10 (power[stage]), (gdouble) (g_get_monotonic_time () - begin) * 1e-6);
	}
	/* the door of 12 kg/m2 */
	g_assert_cmpfloat (10.0 * log10 (power[1] / power[0]), <, -10.0);
	g_assert_cmpfloat (10.0 * log10 (power[1] / power[0]), >, -45.0);
	g_assert_cmpfloat (fabs (10.0 * log10 (power[2] / power[0])), <, 1.5);
	{
		LrgAirResponses *store = lrg_air_sound_get_responses (sound);
		const gint64     begin = g_get_monotonic_time ();
		const gfloat     elsewhere[3] = { 1.6f, 1.6f, 4.3f };

		/* what is made while playing does not grow for ever: with room for
		 * nothing only the last run stays, good for one pair to each place */
		g_assert_cmpuint (lrg_air_responses_get_n_pairs (store), >, lrg_air_responses_get_n_places (store));
		lrg_air_responses_set_live_memory (store, 1);
		/* half open: a state nothing is known of, or there may be nothing to
		 * work out any more on a fast machine */
		{
			gfloat matrix[16];

			lrg_math3d_identity (matrix);
			matrix[12] = 5.9f;
			matrix[13] = 1.5f;
			matrix[14] = 1.45f;
			lrg_air_grid_set_shape_matrix (grid, door, matrix);
		}
		lrg_air_grid_set_shape_enabled (grid, door, TRUE);
		lrg_air_grid_update (grid);
		lrg_air_grid_update (grid);
		lrg_air_sound_set_listener (sound, elsewhere, NULL, NULL);
		while (lrg_air_responses_get_n_pairs (store) > lrg_air_responses_get_n_places (store)
		       && g_get_monotonic_time () - begin < 60 * G_USEC_PER_SEC)
		{
			lrg_air_sound_update (sound);
			g_usleep (5000);
		}
		g_assert_cmpuint (lrg_air_responses_get_n_pairs (store), <=, lrg_air_responses_get_n_places (store));
		g_assert_cmpuint (lrg_air_responses_get_n_pairs (store), >, 0);
	}
}

/* From a level file: air, a source that goes through it, and the mixer. */
static void
test_level (void)
{
	static const gchar *text =
		"type: level\n"
		"name: air\n"
		"default_view: 3d\n"
		"nodes:\n"
		"  - name: Air\n"
		"    guid: a1000000-0000-4000-8000-000000000001\n"
		"    transform: {location: [0, 2, 0]}\n"
		"    components:\n"
		"      - {type: air-sound3d, props: {size-x: 12, size-y: 6, size-z: 12, cell: 0.25, live-cell: 0, full-scale: 100}}\n"
		"  - name: Floor\n"
		"    guid: a1000000-0000-4000-8000-000000000002\n"
		"    transform: {location: [0, -0.25, 0]}\n"
		"    visual: {kind: primitive, primitive: cube, params: {size_x: 12, size_y: 0.5, size_z: 12}}\n"
		"    components:\n"
		"      - {type: air-surface3d, props: {material: concrete}}\n"
		"  - name: Radio\n"
		"    guid: a1000000-0000-4000-8000-000000000003\n"
		"    transform: {location: [2, 1, 0]}\n"
		"    components:\n"
		"      - {type: audio-source, props: {air-level: 94, loop: true}}\n";
	g_autoptr(LrgWorld3D)      world = lrg_world3d_new ();
	g_autoptr(LrgLevel)        level = NULL;
	g_autoptr(GError)          error = NULL;
	g_autofree gchar          *directory = g_dir_make_tmp ("air-XXXXXX", NULL);
	g_autofree gchar          *file = g_build_filename (directory, "air.rlevel", NULL);
	g_autoptr(LrgAudioMixer)   mixer = lrg_audio_mixer_new (RATE, 2);
	g_autoptr(LrgWaveData)     wave = NULL;
	g_autofree gfloat         *out = NULL;
	LrgAirSoundComponent      *air;
	LrgEntity3D               *radio;
	LrgAudioSourceComponent   *source;
	gfloat                     recorded[4800];
	gfloat                     left = 0.0f;
	gfloat                     right = 0.0f;
	gsize                      n;
	guint                      i;
	guint                      k;

	g_assert_null (lrg_air_sound_component_find (world));
	g_assert_true (g_file_set_contents (file, text, -1, NULL));
	level = lrg_level_load_world3d (file, world, &error);
	g_assert_no_error (error);
	air = lrg_air_sound_component_find (world);
	g_assert_nonnull (air);
	g_assert_null (lrg_air_sound_component_get_grid (air));
	lrg_air_sound_component_set_mixer (air, mixer);
	lrg_air_sound_set_offline (lrg_air_sound_component_get_sound (air), TRUE);
	/* a listener beside the active camera is not needed */
	lrg_world3d_set_audio_listener (world, lrg_component_get_entity (LRG_COMPONENT (air)));
	lrg_air_sound_component_sync (air);
	g_assert_nonnull (lrg_air_sound_component_get_grid (air));

	radio = lrg_world3d_find_by_name (world, "Radio");
	g_assert_nonnull (radio);
	source = LRG_AUDIO_SOURCE_COMPONENT (lrg_entity3d_get_component (radio, LRG_TYPE_AUDIO_SOURCE_COMPONENT));
	g_assert_nonnull (source);
	for (i = 0; i < 4800; i++)
		recorded[i] = (gfloat) sin (2.0 * G_PI * i / 16.0);
	wave = lrg_wave_data_new_from_samples (RATE, 32, 1, (const guint8 *) recorded, sizeof recorded);
	lrg_audio_source_component_set_wave (source, wave);
	g_assert_cmpuint (lrg_audio_source_component_play (source), >, 0);
	g_assert_true (lrg_audio_source_component_is_playing (source));
	g_assert_cmpuint (lrg_air_sound_get_n_playing (lrg_air_sound_component_get_sound (air)), ==, 1);
	lrg_world3d_late_update (world, 1.0f / 60.0f);
	out = lrg_audio_mixer_render (mixer, 24000, &n);
	for (i = 12000; i < 24000; i++)
	{
		left = MAX (left, fabsf (out[2u * i]));
		right = MAX (right, fabsf (out[2u * i + 1u]));
	}
	g_test_message ("left %.3f, right %.3f", (gdouble) left, (gdouble) right);
	/* 1 Pa at 1 m is half full scale; it is 2.2 m to the right */
	g_assert_cmpfloat (right, >, 0.1f);
	g_assert_cmpfloat (right, >, 1.5f * left);
	/* in the shadow of the head 0.09 of the direct sound and 0.05 of the
	 * floor's echo are left, and nothing rings in the open */
	g_assert_cmpfloat (left, <, 0.15f);
	lrg_audio_source_component_stop (source);
	g_assert_false (lrg_audio_source_component_is_playing (source));
	/* its pitch counts: an octave down is half as many waves.  It goes no lower
	 * than three octaves, as with a device. */
	for (k = 0; k < 2; k++)
	{
		g_autofree gfloat *low = NULL;
		guint              crossings = 0;

		g_object_set (source, "pitch", k == 0 ? 0.5f : 0.01f, NULL);
		g_assert_cmpuint (lrg_audio_source_component_play (source), >, 0);
		lrg_world3d_late_update (world, 1.0f / 60.0f);
		low = lrg_audio_mixer_render (mixer, 48000, &n);
		for (i = 24001; i < 48000; i++)
			crossings += low[2u * i - 1u] < 0.0f && low[2u * i + 1u] >= 0.0f;
		g_test_message ("%u waves in half a second at %s of the pitch", crossings, k == 0 ? "half" : "a hundredth");
		g_assert_cmpfloat (fabs ((gdouble) crossings - (k == 0 ? 750.0 : 187.5)), <, 8.0);
		lrg_audio_source_component_stop (source);
	}
	/* another size takes another grid */
	g_object_set (air, "size-x", 10.0f, NULL);
	g_assert_null (lrg_air_sound_component_get_grid (air));
	lrg_air_sound_component_sync (air);
	g_assert_nonnull (lrg_air_sound_component_get_grid (air));
	/* baked into a file, and loaded by the level the next time */
	{
		g_autofree gchar *baked = g_build_filename (directory, "air.rair", NULL);
		g_autofree gchar *text2 = NULL;
		g_auto(GStrv)     parts = g_strsplit (text, "live-cell: 0,", 2);
		guint             runs[2] = { 0, 0 };
		guint             places;

		g_assert_false (lrg_air_sound_component_bake (air, NULL, 1, 0.1f, LRG_AIR_BACKEND_CPU, NULL, NULL, NULL, &error));
		g_assert_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT);
		g_clear_error (&error);
		/* a floor in the open has no openings: one place is given by hand */
		{
			g_autoptr(LrgAirResponses) begun = lrg_air_responses_new ();
			const gfloat               at[2][3] = { { 0.0f, 1.6f, 0.0f }, { 2.0f, 1.0f, 0.5f } };

			lrg_air_responses_add_place (begun, at[0]);
			lrg_air_responses_add_place (begun, at[1]);
			g_assert_true (lrg_air_responses_save (begun, baked, NULL));
		}
		/* count_runs stops it at the second place; what was done is kept */
		(void) lrg_air_sound_component_bake (air, baked, 1, 0.1f, LRG_AIR_BACKEND_CPU, NULL, count_runs, runs, NULL);
		g_assert_true (lrg_air_sound_component_bake (air, baked, 1, 0.1f, LRG_AIR_BACKEND_CPU, NULL, count_runs, runs, &error));
		g_assert_no_error (error);
		places = lrg_air_responses_get_n_places (lrg_air_sound_get_responses (lrg_air_sound_component_get_sound (air)));
		g_assert_cmpuint (places, >=, 2);
		text2 = g_strconcat (parts[0], "live-cell: 0, responses-path: air.rair,", parts[1], NULL);
		g_assert_true (g_file_set_contents (file, text2, -1, NULL));
		{
			g_autoptr(LrgWorld3D) again = lrg_world3d_new ();
			g_autoptr(LrgLevel)   other = lrg_level_load_world3d (file, again, &error);
			LrgAirResponses      *loaded;

			g_assert_no_error (error);
			g_assert_nonnull (other);
			loaded = lrg_air_sound_get_responses (lrg_air_sound_component_get_sound (lrg_air_sound_component_find (again)));
			g_assert_cmpuint (lrg_air_responses_get_n_places (loaded), ==, places);
			g_assert_cmpuint (lrg_air_responses_get_n_pairs (loaded), >, 0);
		}
		(void) g_unlink (baked);
	}
	{
		g_autoptr(LrgAirSoundComponent) alone = lrg_air_sound_component_new ();

		/* without a world nothing happens */
		lrg_air_sound_component_sync (alone);
		g_assert_null (lrg_air_sound_component_get_grid (alone));
	}
	(void) g_unlink (file);
	(void) g_rmdir (directory);
}

/* What is left behind a half plane, energy over an octave, by Fresnel's
 * integral: @h metres into the shadow (below 0 in the light), @a and @b metres
 * before and behind the edge. */
static gdouble
half_plane (gdouble h,
            gdouble a,
            gdouble b,
            gdouble f)
{
	gdouble sum = 0.0;
	guint   line;

	for (line = 0; line < 20; line++)
	{
		const gdouble lambda = SPEED / (f * pow (2.0, (line + 0.5) / 20.0 - 0.5));
		const gdouble v = h * sqrt (2.0 * (a + b) / (lambda * a * b));
		gdouble       re = 0.5;
		gdouble       im = 0.5;
		guint         i;

		/* from v on: half of all less what is before it */
		for (i = 0; i < 4000; i++)
		{
			const gdouble t = v * (i + 0.5) / 4000.0;

			re -= cos (0.5 * G_PI * t * t) * v / 4000.0;
			im -= sin (0.5 * G_PI * t * t) * v / 4000.0;
		}
		sum += 0.5 * (re * re + im * im) / 20.0;
	}
	return 10.0 * log10 (sum);
}

/* A source that walks behind the end of a wall.  In the open what is left is
 * that of a half plane, on both sides of the edge of sight; in rooms with waves of
 * 25 and 12.5 cm nothing goes in a step. */
static void
test_edge_of_sight (void)
{
	const gfloat min[3] = { 0.0f, 0.0f, 0.0f };
	const gfloat size[3] = { 12.0f, 8.0f, 8.0f };
	guint        cells;
	guint        i;
	guint        b;

	{
		g_autoptr(LrgAirGrid)     grid = lrg_air_grid_new (min, size, 0.125f);
		const gfloat              ear[3] = { 3.0f, 4.0f, 5.0f };
		g_autoptr(LrgAirSnapshot) snap = NULL;
		g_autoptr(LrgAirPaths)    paths = NULL;
		gdouble                   before[LRG_AIR_N_BANDS] = { 0.0 };
		gdouble                   square = 0.0;
		guint                     n = 0;

		lrg_air_grid_set_open_sides (grid, LRG_AIR_SIDE_ALL);
		/* what little comes back from it is swallowed */
		box (grid, 5.95f, 0.0f, 0.0f, 6.05f, 8.0f, 4.0f, flat_material (grid, 0.99f, 1000.0f));
		lrg_air_grid_update (grid);
		snap = lrg_air_grid_ref_snapshot (grid);
		paths = lrg_air_paths_new (snap);
		lrg_air_paths_set_listener (paths, ear, 60.0f);
		for (i = 0; i <= 40; i++)
		{
			const gfloat       at[3] = { 9.0f, 4.0f, 4.0f - 0.05f * (gfloat) i };
			const gdouble      length = sqrt (36.0 + (at[2] - 5.0) * (at[2] - 5.0));
			/* how far the end of the wall reaches over the line */
			const gdouble      h = (4.0 - 0.5 * (at[2] + 5.0)) * 6.0 / length;
			g_autofree gfloat *x = NULL;
			gdouble            level[LRG_AIR_N_BANDS];
			guint              got;

			x = lrg_air_responses_make_response (NULL, paths, at, RATE, 0.1f, &got, NULL);
			octaves (x, got, level);
			for (b = 3; b < 7; b++)
			{
				const gdouble f = lrg_air_band_frequency (b);
				const gdouble want = half_plane (h, 0.5 * length, 0.5 * length, f);
				const gdouble is = level[b] + 20.0 * log10 (length) + lrg_air_attenuation ((gfloat) f, 293.15f, 0.5f, 101325.0f) * length;

				if (i % 5 == 0 && b == 4)
					g_test_message ("%+.2f m into the shadow, 1 kHz: %.1f dB, half plane %.1f", h, is, want);
				/* a real half plane ripples in the light: 1 dB */
				g_assert_cmpfloat (fabs (is - want), <, 3.0);
				square += (is - want) * (is - want);
				n++;
				if (i > 0)
					g_assert_cmpfloat (fabs (level[b] - before[b]), <, 2.0);
				before[b] = level[b];
			}
		}
		g_test_message ("%.2f dB rms over 500 Hz to 4 kHz", sqrt (square / n));
		g_assert_cmpfloat (sqrt (square / n), <, 1.5);
	}
	for (cells = 0; cells < 2; cells++)
	{
		guint                      door;
		g_autoptr(LrgAirGrid)      grid = two_rooms (&door);
		g_autoptr(LrgAirSnapshot)  snap = lrg_air_grid_ref_snapshot (grid);
		g_autoptr(LrgAirPaths)     paths = lrg_air_paths_new (snap);
		g_autoptr(LrgAirResponses) store = lrg_air_responses_new ();
		const gfloat               ear[3] = { 3.0f, 1.6f, 1.9f };
		gdouble                    before[LRG_AIR_N_BANDS] = { 0.0 };
		gdouble                    first[LRG_AIR_N_BANDS] = { 0.0 };
		gdouble                    worst = 0.0;
		gdouble                    where = 0.0;
		gboolean                   was = TRUE;

		(void) lrg_air_responses_add_places (store, snap, NULL, 0.0f, 0.0f);
		(void) lrg_air_responses_add_place (store, ear);
		g_assert_true (lrg_air_responses_measure (store, snap, 1u - cells, lrg_air_responses_get_n_places (store) - 1u, 0.4f, 0.0f,
		                                          LRG_AIR_BACKEND_CPU, NULL, NULL));
		lrg_air_paths_set_listener (paths, ear, 60.0f);
		for (i = 0; i < 46; i++)
		{
			const gfloat       at[3] = { 9.0f, 1.6f, 1.9f + 0.05f * (gfloat) i };
			g_autofree gfloat *x = NULL;
			gdouble            level[LRG_AIR_N_BANDS];
			LrgAirPath         path;
			guint              n;

			g_assert_true (lrg_air_paths_find (paths, at, &path));
			x = lrg_air_responses_make_response (store, paths, at, RATE, 0.6f, &n, NULL);
			octaves (x, n, level);
			for (b = 1; b < LRG_AIR_N_BANDS; b++)
			{
				if (i == 0)
					first[b] = level[b];
				else if (fabs (level[b] - before[b]) > worst)
				{
					worst = fabs (level[b] - before[b]);
					where = at[2];
				}
				before[b] = level[b];
			}
			was = path.in_sight;
		}
		g_assert_false (was);
		g_test_message ("waves of %s cm, two rooms: %.1f dB at most in 5 cm (z = %.2f); 1 and 4 kHz %.1f and %.1f dB less out of sight",
		                cells == 0 ? "25" : "12.5", worst, where, first[4] - before[4], first[6] - before[6]);
		g_assert_cmpfloat (worst, <, 2.5);
		g_assert_cmpfloat (first[6] - before[6], >, 2.0);
	}
}

/* What of @x (every @stride-th) is a tone of @f Hz: its size, and that of all
 * else, by least squares. */
static gdouble
tone_in (const gfloat *x,
         guint         n,
         guint         stride,
         gdouble       f,
         gdouble       rate,
         gdouble      *out_rest,
         gdouble      *out_phase)
{
	gdouble re = 0.0;
	gdouble im = 0.0;
	gdouble rest = 0.0;
	guint   i;

	for (i = 0; i < n; i++)
	{
		re += x[i * stride] * cos (2.0 * G_PI * f * i / rate) * 2.0 / n;
		im += x[i * stride] * sin (2.0 * G_PI * f * i / rate) * 2.0 / n;
	}
	for (i = 0; i < n; i++)
	{
		const gdouble left = x[i * stride] - re * cos (2.0 * G_PI * f * i / rate) - im * sin (2.0 * G_PI * f * i / rate);

		rest += left * left * 2.0 / n;
	}
	*out_rest = sqrt (rest);
	*out_phase = atan2 (im, re);
	return hypot (re, im);
}

/* A mixer with any rate gets the sound: in tune, as loud, and nothing folded
 * back into it. */
static void
test_other_rates (void)
{
	static const guint rates[] = { 8000, 11025, 22050, 32000, 44100, 48000, 88200, 96000, 192000 };
	const gfloat       listener[3] = { 0.0f, 1.6f, 0.0f };
	const gfloat       source[3] = { 0.0f, 1.6f, -1.0f };
	gfloat             low[48];
	gfloat             high[16];
	guint              r;
	guint              i;

	for (i = 0; i < 48; i++)
		low[i] = (gfloat) sin (2.0 * G_PI * i / 48.0);
	for (i = 0; i < 16; i++)
		high[i] = (gfloat) sin (2.0 * G_PI * 5.0 * i / 16.0);
	for (r = 0; r < G_N_ELEMENTS (rates); r++)
	{
		const guint              rate = rates[r];
		g_autoptr(LrgAudioMixer) mixer = lrg_audio_mixer_new (rate, 2);
		g_autoptr(LrgAirSound)   sound = lrg_air_sound_new (RATE, 4);
		gdouble                  begins = 0.0;
		guint                    round;
		guint                    id;

		lrg_air_sound_set_offline (sound, TRUE);
		lrg_air_sound_set_ears (sound, LRG_AIR_EARS_POINT);
		lrg_air_sound_set_full_scale (sound, 20.0f * log10f (4.0f / 20e-6f));
		lrg_air_sound_set_listener (sound, listener, NULL, NULL);
		(void) lrg_audio_mixer_play_source (mixer, LRG_AUDIO_SOURCE (sound), "master", 1.0);
		id = lrg_air_sound_play (sound, low, 48, TRUE, source);
		/* 12 s in pieces of odd sizes */
		for (round = 0; round < 12; round++)
		{
			g_autofree gfloat *out = g_new0 (gfloat, 2 * rate);
			guint              done = 0;
			gdouble            rest;
			gdouble            phase;
			gdouble            size;

			while (done < rate)
			{
				const guint        n = MIN (rate - done, 37u + 211u * (done % 7u));
				g_autofree gfloat *piece = NULL;
				gsize              got;

				lrg_air_sound_update (sound);
				piece = lrg_audio_mixer_render (mixer, n, &got);
				memcpy (out + 2 * done, piece, 2 * n * sizeof (gfloat));
				done += n;
			}
			if (round == 0)
				continue;
			size = tone_in (out, rate, 2, 1000.0, rate, &rest, &phase);
			if (round == 1)
				begins = phase;
			if (round == 1 || round == 11)
				g_test_message ("%u Hz, second %u: 1 kHz with %.4f, all else %.1f dB below, %.4f of a turn off", rate, round, size,
				                20.0 * log10 (size / MAX (rest, 1e-9)), (phase - begins) / (2.0 * G_PI));
			g_assert_cmpfloat (fabs (size - 0.25), <, 0.0025);
			g_assert_cmpfloat (rest, <, 1e-3 * size);
			/* a whole second is a whole number of its waves */
			g_assert_cmpfloat (fabs (remainder (phase - begins, 2.0 * G_PI)), <, 0.01);
		}
		if (rate > 24000)
			continue;
		/* 15 kHz has no place in there */
		lrg_air_sound_stop (sound, id);
		(void) lrg_air_sound_play (sound, high, 16, TRUE, source);
		for (round = 0; round < 3; round++)
		{
			g_autofree gfloat *out = NULL;
			gsize              got;
			gfloat             peak = 0.0f;

			lrg_air_sound_update (sound);
			out = lrg_audio_mixer_render (mixer, rate / 2u, &got);
			for (i = 0; round == 2 && i < got; i++)
				peak = MAX (peak, fabsf (out[i]));
			if (round == 2)
				g_test_message ("%u Hz: %.1f dB are left of 15 kHz", rate, 20.0 * log10 (MAX (peak, 1e-9f) / 0.25));
			g_assert_cmpfloat (peak, <, 0.25f * 1e-3f);
		}
	}
}

/* Live waves on a graphics card, here one of software: the same responses come,
 * and when there is no card any more the processor goes on. */
static void
test_live_card (void)
{
	g_autoptr(LrgGpuCompute) compute = lrg_gpu_compute_new_windowless (NULL);
	guint                    door;
	g_autoptr(LrgAirGrid)    grid = two_rooms (&door);
	g_autoptr(LrgAirSound)   sound = lrg_air_sound_new (RATE, 4);
	const gfloat             ear[3] = { 2.0f, 1.6f, 2.0f };
	const gfloat             there[3] = { 4.5f, 1.6f, 4.0f };
	const gfloat             click[1] = { 1.0f };
	guint                    round;

	if (compute == NULL || lrg_gpu_compute_get_max_buffers (compute) < 13)
	{
		g_test_skip ("no OpenGL without a window");
		return;
	}
	lrg_air_sound_set_grid (sound, grid);
	lrg_air_sound_set_listener (sound, ear, NULL, NULL);
	(void) lrg_air_sound_play (sound, click, 1, TRUE, there);
	for (round = 0; round < 2; round++)
	{
		const gint64     start = g_get_monotonic_time ();
		LrgAirResponses *store;

		lrg_air_sound_set_responses (sound, NULL);
		lrg_air_sound_set_live (sound, 0.5f, 0.1f, 6.0f, round == 0 ? compute : NULL);
		store = lrg_air_sound_get_responses (sound);
		while (lrg_air_responses_get_n_pairs (store) < 2 && (gdouble) (g_get_monotonic_time () - start) * 1e-6 < patience (60.0))
		{
			lrg_air_sound_update (sound);
			g_usleep (2000);
		}
		g_test_message ("%s: %u responses after %.2f s", round == 0 ? "card" : "processor", lrg_air_responses_get_n_pairs (store),
		                (gdouble) (g_get_monotonic_time () - start) * 1e-6);
		g_assert_cmpuint (lrg_air_responses_get_n_pairs (store), >=, 2);
	}
	/* it still has the card when it is dropped */
	lrg_air_sound_set_live (sound, 0.5f, 0.1f, 6.0f, compute);
	lrg_air_sound_set_responses (sound, NULL);
	for (round = 0; round < 20; round++)
	{
		lrg_air_sound_update (sound);
		g_usleep (3000);
	}
}

/* A frame of a level, and the loudest that comes out of its mixer meanwhile. */
static gfloat
play_frame (LrgWorld3D    *world,
            LrgAudioMixer *mixer,
            guint          frames)
{
	g_autofree gfloat *out = NULL;
	gfloat             peak = 0.0f;
	gsize              n;
	gsize              i;

	lrg_world3d_late_update (world, 1.0f / 60.0f);
	out = lrg_audio_mixer_render (mixer, frames, &n);
	for (i = 0; i < n; i++)
		peak = MAX (peak, fabsf (out[i]));
	return peak;
}

/* Air that is switched off carries nothing, and keeps nothing for later; a source
 * that loops goes on without it, and comes back to it. */
static void
test_switched_off (void)
{
	const gfloat                       near[3] = { 0.0f, 0.0f, -1.0f };
	g_autoptr(LrgWorld3D)              world = lrg_world3d_new ();
	g_autoptr(LrgAudioMixer)           mixer = lrg_audio_mixer_new (RATE, 2);
	g_autoptr(LrgEntity3D)             middle = lrg_entity3d_new ();
	g_autoptr(LrgEntity3D)             radio = lrg_entity3d_new ();
	g_autoptr(LrgEntity3D)             bell = lrg_entity3d_new ();
	g_autoptr(LrgAirSoundComponent)    air = lrg_air_sound_component_new ();
	g_autoptr(LrgAudioSourceComponent) source = lrg_audio_source_component_new ();
	g_autoptr(LrgAudioSourceComponent) rings = lrg_audio_source_component_new ();
	g_autoptr(LrgWaveData)             wave = NULL;
	LrgAirSound                       *sound = lrg_air_sound_component_get_sound (air);
	gfloat                             tone[4800];
	guint                              id;
	guint                              i;

	for (i = 0; i < 4800; i++)
		tone[i] = (gfloat) sin (2.0 * G_PI * i / 48.0);
	wave = lrg_wave_data_new_from_samples (RATE, 32, 1, (const guint8 *) tone, sizeof tone);
	g_object_set (air, "size-x", 8.0f, "size-y", 8.0f, "size-z", 8.0f, "cell", 0.25f, "live-cell", 0.0f, "full-scale", 100.0f, NULL);
	lrg_air_sound_component_set_mixer (air, mixer);
	lrg_air_sound_set_offline (sound, TRUE);
	lrg_entity3d_add_component (middle, LRG_COMPONENT (air));
	g_object_set (source, "wave", wave, "mixer", mixer, "air-level", 94.0f, "loop", TRUE, NULL);
	lrg_entity3d_set_position_xyz (radio, 1.0f, 0.0f, 0.0f);
	lrg_entity3d_add_component (radio, LRG_COMPONENT (source));
	lrg_world3d_add_entity (world, middle);
	lrg_world3d_add_entity (world, radio);
	lrg_world3d_set_audio_listener (world, middle);
	lrg_air_sound_component_sync (air);

	g_assert_cmpuint (lrg_audio_source_component_play (source), !=, 0);
	id = lrg_air_sound_play (sound, tone, 4800, TRUE, near);
	g_assert_cmpuint (lrg_air_sound_get_n_playing (sound), ==, 2);
	g_assert_cmpfloat (play_frame (world, mixer, 9600), >, 0.1f);

	/* off: nothing plays in it, nothing gets in, and the radio needs no air */
	lrg_component_set_enabled (LRG_COMPONENT (air), FALSE);
	g_assert_false (lrg_air_sound_is_playing (sound, id));
	g_assert_cmpuint (lrg_air_sound_get_n_playing (sound), ==, 0);
	g_assert_cmpuint (lrg_air_sound_play (sound, tone, 4800, TRUE, near), ==, 0);
	g_assert_cmpfloat (play_frame (world, mixer, 9600), >, 0.1f);
	g_assert_true (lrg_audio_source_component_is_playing (source));
	g_assert_cmpuint (lrg_air_sound_get_n_playing (sound), ==, 0);

	/* on: it is back in the air */
	lrg_component_set_enabled (LRG_COMPONENT (air), TRUE);
	(void) play_frame (world, mixer, 9600);
	g_assert_true (lrg_audio_source_component_is_playing (source));
	g_assert_cmpuint (lrg_air_sound_get_n_playing (sound), ==, 1);

	/* off and on between two frames */
	lrg_component_set_enabled (LRG_COMPONENT (air), FALSE);
	lrg_component_set_enabled (LRG_COMPONENT (air), TRUE);
	for (i = 0; i < 3; i++)
		(void) play_frame (world, mixer, 800);
	g_assert_true (lrg_audio_source_component_is_playing (source));
	g_assert_cmpuint (lrg_air_sound_get_n_playing (sound), ==, 1);

	/* what played before is not heard when it is on again */
	(void) lrg_air_sound_play (sound, tone, 4800, TRUE, near);
	g_assert_cmpfloat (play_frame (world, mixer, 9600), >, 0.1f);
	lrg_audio_source_component_stop (source);
	lrg_component_set_enabled (LRG_COMPONENT (air), FALSE);
	g_assert_cmpfloat (play_frame (world, mixer, 9600), <, 1e-6f);
	lrg_component_set_enabled (LRG_COMPONENT (air), TRUE);
	g_assert_cmpfloat (play_frame (world, mixer, 9600), <, 1e-6f);
	/* and what is new is */
	g_assert_cmpuint (lrg_air_sound_play (sound, tone, 4800, TRUE, near), !=, 0);
	g_assert_cmpfloat (play_frame (world, mixer, 9600), >, 0.1f);

	/* one that begins by itself, and is stopped before it did, does not begin */
	g_object_set (rings, "wave", wave, "mixer", mixer, "air-level", 94.0f, "autoplay", TRUE, NULL);
	lrg_entity3d_add_component (bell, LRG_COMPONENT (rings));
	lrg_world3d_add_entity (world, bell);
	lrg_audio_source_component_stop (rings);
	(void) play_frame (world, mixer, 800);
	g_assert_false (lrg_audio_source_component_is_playing (rings));
}

/* As long as there is no mixer, shots do not wait for one. */
static void
test_nobody_listens (void)
{
	const gfloat                    at[3] = { 0.0f, 0.0f, -1.0f };
	const gfloat                    samples[4] = { 1.0f, -1.0f, 0.5f, 0.0f };
	g_autoptr(LrgWorld3D)           world = lrg_world3d_new ();
	g_autoptr(LrgAudioMixer)        mixer = lrg_audio_mixer_new (RATE, 2);
	g_autoptr(LrgEntity3D)          middle = lrg_entity3d_new ();
	g_autoptr(LrgAirSoundComponent) air = lrg_air_sound_component_new ();
	g_autoptr(LrgAirPulse)          shot = lrg_air_pulse_new (LRG_AIR_PULSE_OTHER, samples, 4, at, 0.0);
	LrgAirSound                    *sound = lrg_air_sound_component_get_sound (air);
	guint                           i;

	g_object_set (air, "size-x", 8.0f, "size-y", 8.0f, "size-z", 8.0f, "cell", 0.25f, "live-cell", 0.0f, NULL);
	lrg_air_sound_set_offline (sound, TRUE);
	lrg_entity3d_add_component (middle, LRG_COMPONENT (air));
	lrg_world3d_add_entity (world, middle);
	lrg_world3d_set_audio_listener (world, middle);
	for (i = 0; i < 30; i++)
		lrg_world3d_late_update (world, 1.0f / 60.0f);
	lrg_air_sound_bus_emit (lrg_air_sound_bus_get (world), shot);
	g_assert_cmpuint (lrg_air_sound_get_n_playing (sound), ==, 0);
	lrg_air_sound_component_set_mixer (air, mixer);
	(void) play_frame (world, mixer, 800);
	lrg_air_sound_bus_emit (lrg_air_sound_bus_get (world), shot);
	g_assert_cmpuint (lrg_air_sound_get_n_playing (sound), ==, 1);
}

/* A device, on a thread of its own. */
typedef struct
{
	LrgAirSound *sound;
	gint         stop;
	guint        blocks;
	gfloat       worst;
	gboolean     broken;
} Stormed;

static gpointer
play_through (gpointer data)
{
	Stormed *device = data;
	gfloat  x[2u * 512u];
	guint   i;

	while (!g_atomic_int_get (&device->stop))
	{
		memset (x, 0, sizeof x);
		lrg_audio_source_render (LRG_AUDIO_SOURCE (device->sound), x, 512, 2, RATE);
		for (i = 0; i < G_N_ELEMENTS (x); i++)
		{
			device->broken |= !isfinite (x[i]);
			device->worst = MAX (device->worst, fabsf (x[i]));
		}
		device->blocks++;
		g_usleep (4000);
	}
	return NULL;
}

static gint
compare_times (gconstpointer a,
               gconstpointer b)
{
	const gdouble x = *(const gdouble *) a;
	const gdouble y = *(const gdouble *) b;

	return x < y ? -1 : x > y;
}

/* Everything that can be set is, in any order, while planner, solver and device
 * are at work; no call waits for them; and then it goes, in the middle. */
static void
test_storm (void)
{
	guint                  door;
	LrgAirGrid            *grids[2] = { two_rooms (&door), NULL };
	const gfloat           at[4][3] = { { 2.0f, 1.6f, 2.0f }, { 4.5f, 1.6f, 4.0f }, { 8.0f, 1.6f, 3.0f }, { 10.0f, 1.6f, 2.0f } };
	g_autoptr(GRand)       rand = g_rand_new_with_seed (77);
	gfloat                 tone[4800];
	gdouble                longest = 0.0;
	gdouble                sum = 0.0;
	gdouble                times[6 * 150];
	const gchar           *who = "";
	guint                  round;
	guint                  n = 0;
	guint                  i;

	{
		guint other;

		grids[1] = two_rooms (&other);
	}
	for (i = 0; i < G_N_ELEMENTS (tone); i++)
		tone[i] = 0.2f * sinf (0.05f * (gfloat) i);
	for (round = 0; round < 6; round++)
	{
		LrgAirSound *sound = lrg_air_sound_new (RATE, 12);
		Stormed      device = { sound, 0, 0, 0.0f, FALSE };
		GThread     *thread;
		guint        ids[4] = { 0, 0, 0, 0 };

		lrg_air_sound_set_grid (sound, grids[0]);
		lrg_air_sound_set_live (sound, 0.25f, 0.2f, 8.0f, NULL);
		lrg_air_sound_set_listener (sound, at[0], NULL, NULL);
		thread = g_thread_new ("device", play_through, &device);
		for (i = 0; i < 150; i++)
		{
			const guint     what = (guint) g_rand_int_range (rand, 0, 12);
			const guint     k = (guint) g_rand_int_range (rand, 0, 4);
			const gfloat   *there = at[g_rand_int_range (rand, 0, 4)];
			gint64          start;
			gdouble         took;
			const gchar    *name = "";

			start = g_get_monotonic_time ();
			switch (what)
			{
			case 0: ids[k] = lrg_air_sound_play (sound, tone, 4800, TRUE, there); name = "play"; break;
			case 1: lrg_air_sound_stop (sound, ids[k]); name = "stop"; break;
			case 2: lrg_air_sound_move (sound, ids[k], there, NULL); name = "move"; break;
			case 3: lrg_air_sound_set_grid (sound, g_rand_boolean (rand) ? grids[k % 2u] : NULL); name = "grid"; break;
			case 4: lrg_air_sound_set_responses (sound, NULL); name = "responses"; break;
			case 5: lrg_air_sound_set_live (sound, k == 0 ? 0.0f : 0.25f, 0.2f, 8.0f, NULL); name = "live"; break;
			case 6: lrg_air_sound_set_max_responses (sound, 1u + 3u * k); name = "max-responses"; break;
			case 7: lrg_air_sound_set_ears (sound, (LrgAirEars) (k % 3u)); name = "ears"; break;
			case 8: lrg_air_sound_set_listener (sound, there, NULL, NULL); name = "listener"; break;
			case 9:
				lrg_air_grid_set_shape_enabled (grids[0], door, k % 2u == 0);
				lrg_air_grid_update (grids[0]);
				/* that is not the sound's */
				start = g_get_monotonic_time ();
				break;
			case 10: if (k == 0) lrg_audio_source_reset (LRG_AUDIO_SOURCE (sound)); name = "reset"; break;
			default: lrg_air_sound_set_gain (sound, ids[k], (gfloat) k); name = "gain"; break;
			}
			lrg_air_sound_update (sound);
			took = (gdouble) (g_get_monotonic_time () - start) * 1e-3;
			sum += took;
			times[n++] = took;
			if (took > longest)
			{
				longest = took;
				who = name;
			}
			g_usleep (2000);
		}
		g_atomic_int_set (&device.stop, 1);
		g_thread_join (thread);
		g_assert_false (device.broken);
		g_assert_cmpuint (device.blocks, >, 20);
		{
			const gint64 start = g_get_monotonic_time ();

			g_object_unref (sound);
			g_test_message ("gone after %.1f ms, %u blocks, at most %.3f of full scale", (gdouble) (g_get_monotonic_time () - start) * 1e-3,
			                device.blocks, (gdouble) device.worst);
		}
	}
	qsort (times, n, sizeof *times, compare_times);
	g_test_message ("%u calls: %.3f ms on average, %.3f in the middle, %.2f at most (%s), one in fifty above %.2f", n, sum / n, times[n / 2u],
	                longest, who, times[n - n / 50u]);
	/* other programs may hold it up now and then */
	g_assert_cmpfloat (times[n / 2u], <, 1.0 * lrg_test_pace ());
	g_assert_cmpfloat (times[n - n / 50u], <, 20.0 * lrg_test_pace ());
	g_object_unref (grids[0]);
	g_object_unref (grids[1]);
}

/* A place whose cell is full at one size of the waves is given up, and others
 * have their turn: a store that forgets everything, and a listener beside a
 * post, end. */
static void
test_solver_ends (void)
{
	const gfloat               min[3] = { 0.0f, 0.0f, 0.0f };
	const gfloat               size[3] = { 8.0f, 4.0f, 8.0f };
	const gfloat               a[3] = { 1.0f, 0.5f, 1.0f };
	const gfloat               b[3] = { 7.0f, 3.0f, 7.0f };
	const gfloat               here[3] = { 2.0f, 1.6f, 2.0f };
	const gfloat               sources[3][3] = { { 6.0f, 1.6f, 6.0f }, { 2.0f, 1.6f, 6.0f }, { 6.0f, 1.6f, 2.0f } };
	const gfloat               click[1] = { 1.0f };
	g_autoptr(LrgAirGrid)      grid = lrg_air_grid_new (min, size, 0.125f);
	g_autoptr(LrgAirResponses) store = lrg_air_responses_new ();
	g_autoptr(LrgAirSound)     sound = lrg_air_sound_new (RATE, 8);
	const gint64               start = g_get_monotonic_time ();
	guint                      i;

	room (grid, a, b, 0.25f, flat_material (grid, 0.2f, 200.0f));
	lrg_air_grid_update (grid);
	lrg_air_responses_set_live_memory (store, 0);
	lrg_air_sound_set_offline (sound, TRUE);
	lrg_air_sound_set_grid (sound, grid);
	lrg_air_sound_set_responses (sound, store);
	lrg_air_sound_set_live (sound, 0.5f, 0.05f, 8.0f, NULL);
	lrg_air_sound_set_listener (sound, here, NULL, NULL);
	for (i = 0; i < 3; i++)
		g_assert_cmpuint (lrg_air_sound_play (sound, click, 1, TRUE, sources[i]), !=, 0);
	lrg_air_sound_update (sound);
	g_test_message ("%.1f s with no memory for responses", (gdouble) (g_get_monotonic_time () - start) * 1e-6);
}

int
main (int   argc,
      char *argv[])
{
	if (g_getenv ("LRG_TEST_REAL_GPU") == NULL)
		g_setenv ("LIBGL_ALWAYS_SOFTWARE", "1", TRUE);
	g_test_init (&argc, &argv, NULL);
	lrg_engine_startup (lrg_engine_get_default (), NULL);
	lrg_registry_register_builtin (lrg_engine_get_registry (lrg_engine_get_default ()));

	g_test_add_func ("/air-sound/air", test_air);
	g_test_add_func ("/air-sound/bend", test_bend);
	g_test_add_func ("/air-sound/mass-law", test_mass_law);
	g_test_add_func ("/air-sound/closed-door", test_closed_door);
	g_test_add_func ("/air-sound/way", test_way);
	g_test_add_func ("/air-sound/echoes", test_echoes);
	g_test_add_func ("/air-sound/rooms", test_rooms);
	g_test_add_func ("/air-sound/room-response", test_room_response);
	g_test_add_func ("/air-sound/soft-room", test_soft_room);
	g_test_add_func ("/air-sound/store", test_store);
	g_test_add_func ("/air-sound/other-grid", test_other_grid);
	g_test_add_func ("/air-sound/bake", test_bake);
	g_test_add_func ("/air-sound/flat", test_flat);
	g_test_add_data_func ("/air-sound/finer-waves/25-cm", GUINT_TO_POINTER (1), test_finer_waves);
	g_test_add_data_func ("/air-sound/finer-waves/12-cm", GUINT_TO_POINTER (0), test_finer_waves);
	g_test_add_func ("/air-sound/paths-alone", test_paths_alone);
	g_test_add_func ("/air-sound/open-air", test_open_air);
	g_test_add_func ("/air-sound/pitch", test_pitch);
	g_test_add_func ("/air-sound/steady-pitch", test_steady_pitch);
	g_test_add_func ("/air-sound/far-ways", test_far_ways);
	g_test_add_func ("/air-sound/too-far", test_too_far);
	g_test_add_func ("/air-sound/made-by-type", test_made_by_type);
	g_test_add_func ("/air-sound/ears", test_ears);
	g_test_add_func ("/air-sound/no-clicks", test_no_clicks);
	g_test_add_func ("/air-sound/many", test_many);
	g_test_add_func ("/air-sound/directivity", test_directivity);
	g_test_add_func ("/air-sound/mixer", test_mixer);
	g_test_add_func ("/air-sound/other-rates", test_other_rates);
	g_test_add_func ("/air-sound/edge-of-sight", test_edge_of_sight);
	g_test_add_func ("/air-sound/live", test_live);
	g_test_add_func ("/air-sound/live-card", test_live_card);
	g_test_add_func ("/air-sound/level", test_level);
	g_test_add_func ("/air-sound/switched-off", test_switched_off);
	g_test_add_func ("/air-sound/nobody-listens", test_nobody_listens);
	g_test_add_func ("/air-sound/storm", test_storm);
	g_test_add_func ("/air-sound/solver-ends", test_solver_ends);
	return g_test_run ();
}
