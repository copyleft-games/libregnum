/* test-binaural-off.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The three kinds of ears there were before 0.41 sound as they did in 0.40.  The
 * numbers below were taken from that version, with this very scene: the loudness
 * at each ear in every tenth of a second.  Processors round differently, so the
 * sums are compared to a hundred thousandth and not to the bit; the SHA-256 of the
 * samples is in the messages, for a comparison on one machine.
 */

#include <glib.h>
#include <math.h>
#include <string.h>
#include <libregnum.h>

#define RATE     (48000u)
#define FRAME    (800u)            /* 60 a second */
#define FRAMES   (120u)
#define N_PARTS  (20u)

static const gfloat reference[3][N_PARTS][2] = {
#include "golden/binaural-off.inc"
};

static void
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
	(void) lrg_air_grid_add_box (grid, half, m, material);
}

/* A room with a wall across it that leaves a gap. */
static LrgAirGrid *
place (void)
{
	const gfloat              min[3] = { 0.0f, 0.0f, 0.0f };
	const gfloat              size[3] = { 12.0f, 4.0f, 6.0f };
	LrgAirGrid               *grid = lrg_air_grid_new (min, size, 0.125f);
	g_autoptr(LrgAirMaterial) material = lrg_air_material_new ("wall");
	gfloat                    bands[LRG_AIR_N_BANDS];
	guint                     b, wall;

	for (b = 0; b < LRG_AIR_N_BANDS; b++)
		bands[b] = 0.1f + 0.03f * (gfloat) b;
	lrg_air_material_set_absorption (material, bands);
	lrg_air_material_set_wall_mass (material, 40.0f);
	wall = lrg_air_grid_add_material (grid, material);
	box (grid, 0.5f, 0.2f, 0.5f, 11.5f, 0.5f, 5.5f, wall);
	box (grid, 0.5f, 3.0f, 0.5f, 11.5f, 3.3f, 5.5f, wall);
	box (grid, 0.5f, 0.5f, 0.5f, 0.8f, 3.0f, 5.5f, wall);
	box (grid, 11.2f, 0.5f, 0.5f, 11.5f, 3.0f, 5.5f, wall);
	box (grid, 0.8f, 0.5f, 0.5f, 11.2f, 3.0f, 0.8f, wall);
	box (grid, 0.8f, 0.5f, 5.2f, 11.2f, 3.0f, 5.5f, wall);
	box (grid, 5.8f, 0.5f, 0.8f, 6.0f, 3.0f, 3.5f, wall);
	lrg_air_grid_update (grid);
	return grid;
}

/* Two seconds: one that hums and stands still, one that walks through the gap, a
 * knock behind the wall, and a head that turns; written into @parts. */
static gchar *
listen (LrgAirEars   ears,
        gfloat     (*parts)[2])
{
	g_autoptr(LrgAirGrid)  grid = place ();
	g_autoptr(LrgAirSound) sound = lrg_air_sound_new (RATE, 8);
	g_autofree gfloat     *hum = g_new (gfloat, RATE);
	g_autofree gfloat     *knock = g_new0 (gfloat, 2000);
	g_autofree gfloat     *out = g_new0 (gfloat, 2 * FRAME * FRAMES);
	const gfloat           stands[3] = { 8.0f, 1.5f, 2.0f };
	const gfloat           behind[3] = { 3.0f, 1.0f, 1.5f };
	const gfloat           up[3] = { 0.0f, 1.0f, 0.0f };
	guint                  i, k, walks;

	for (i = 0; i < RATE; i++)
		hum[i] = 0.3f * sinf (2.0f * (gfloat) G_PI * 220.0f * (gfloat) i / RATE) + ((i / 60) % 7 < 3 ? 0.1f : -0.075f);
	for (i = 0; i < 2000; i++)
		knock[i] = expf (-0.005f * (gfloat) i) * sinf (0.12f * (gfloat) i);
	lrg_air_sound_set_offline (sound, TRUE);
	lrg_air_sound_set_live (sound, 0.0f, 0.5f, 12.0f, NULL);
	lrg_air_sound_set_grid (sound, grid);
	lrg_air_sound_set_ears (sound, ears);
	(void) lrg_air_sound_play (sound, hum, RATE, TRUE, stands);
	walks = lrg_air_sound_play (sound, hum, RATE, TRUE, behind);
	for (i = 0; i < FRAMES; i++)
	{
		const gfloat t = (gfloat) i / 60.0f;
		const gfloat here[3] = { 9.0f, 1.6f, 4.0f + 0.3f * t };
		const gfloat faces[3] = { sinf (2.0f * t), 0.0f, -cosf (2.0f * t) };
		const gfloat at[3] = { 3.0f + 3.0f * t, 1.2f, 4.3f };

		if (i == 50)
			(void) lrg_air_sound_play (sound, knock, 2000, FALSE, behind);
		lrg_air_sound_move (sound, walks, at, NULL);
		lrg_air_sound_set_listener (sound, here, faces, up);
		lrg_air_sound_update (sound);
		lrg_air_sound_render_pressure (sound, out + 2 * FRAME * i, FRAME, 2);
	}
	for (i = 0; i < N_PARTS; i++)
	{
		const guint n = FRAME * FRAMES / N_PARTS;
		gdouble     sum[2] = { 0.0, 0.0 };

		for (k = 0; k < 2 * n; k++)
			sum[k & 1] += (gdouble) out[2 * n * i + k] * out[2 * n * i + k];
		parts[i][0] = (gfloat) sqrt (sum[0] / n);
		parts[i][1] = (gfloat) sqrt (sum[1] / n);
	}
	return g_compute_checksum_for_data (G_CHECKSUM_SHA256, (const guint8 *) out, 2 * FRAME * FRAMES * sizeof (gfloat));
}

static void
test_old_ears (gconstpointer data)
{
	const LrgAirEars  ears = (LrgAirEars) GPOINTER_TO_UINT (data);
	gfloat            parts[N_PARTS][2];
	g_autofree gchar *sum = listen (ears, parts);
	guint             i, k;

	g_test_message ("samples %s", sum);
	if (g_getenv ("LRG_UPDATE_GOLDEN") != NULL)
	{
		g_print ("# golden {");
		for (i = 0; i < N_PARTS; i++)
			g_print (" { %.8gf, %.8gf },", parts[i][0], parts[i][1]);
		g_print (" },\n");
		return;
	}
	for (i = 0; i < N_PARTS; i++)
		for (k = 0; k < 2; k++)
			g_assert_cmpfloat_with_epsilon (parts[i][k], reference[ears][i][k], 1e-5f * MAX (reference[ears][i][k], 1e-3f));
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_data_func ("/binaural-off/headphones", GUINT_TO_POINTER (LRG_AIR_EARS_HEADPHONES), test_old_ears);
	g_test_add_data_func ("/binaural-off/speakers", GUINT_TO_POINTER (LRG_AIR_EARS_SPEAKERS), test_old_ears);
	g_test_add_data_func ("/binaural-off/point", GUINT_TO_POINTER (LRG_AIR_EARS_POINT), test_old_ears);
	return g_test_run ();
}
