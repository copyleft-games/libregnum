/* test-binaural-place.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Where a sound of a level is heard with measured ears: LrgAirSound with
 * LRG_AIR_EARS_BINAURAL, in the open, in a room, while the head turns, with more
 * sounds than there are filters.
 */

#include <glib.h>
#include <math.h>
#include <string.h>
#include <libregnum.h>

#define RATE  (48000u)
#define FRAME (800u)
#define SOUND (343.2)

static LrgHrtf *
head_of (const gchar *file)
{
	g_autoptr(GError)  error = NULL;
	g_autofree gchar  *path = g_test_build_filename (G_TEST_DIST, "..", "data", "hrtf", file, NULL);
	LrgHrtf           *head = lrg_hrtf_new_from_file (path, &error);

	g_assert_no_error (error);
	return head;
}

static LrgAirSound *
make (LrgHrtf *head)
{
	LrgAirSound *self = lrg_air_sound_new (RATE, 64);

	lrg_air_sound_set_offline (self, TRUE);
	lrg_air_sound_set_live (self, 0.0f, 0.5f, 12.0f, NULL);
	lrg_air_sound_set_ears (self, LRG_AIR_EARS_BINAURAL);
	lrg_air_sound_set_head (self, head);
	return self;
}

/* Noise that is the same each time. */
static void
noise (gfloat *x,
       guint   n)
{
	g_autoptr(GRand) rand = g_rand_new_with_seed (7);
	guint            i;

	for (i = 0; i < n; i++)
		x[i] = (gfloat) g_rand_double_range (rand, -1.0, 1.0);
}

static void
render (LrgAirSound  *self,
        const gfloat *forward,
        const gfloat *up,
        guint         frames,
        gfloat       *out)
{
	static const gfloat here[3] = { 0.0f, 0.0f, 0.0f };
	guint               i;

	memset (out, 0, 2 * FRAME * frames * sizeof (gfloat));
	for (i = 0; i < frames; i++)
	{
		lrg_air_sound_set_listener (self, here, forward, up);
		lrg_air_sound_update (self);
		lrg_air_sound_render_pressure (self, out + 2 * FRAME * i, FRAME, 2);
	}
}

/* Power around @f, a third of an octave, at an ear. */
static gdouble
power_at (const gfloat *out,
          guint         n,
          guint         ear,
          gdouble       f)
{
	gdouble sum = 0.0;
	guint   b, i;

	for (b = 0; b < 16; b++)
	{
		const gdouble w = 2.0 * G_PI * f * pow (2.0, (b / 15.0 - 0.5) / 3.0) / RATE;
		gdouble       re = 0.0, im = 0.0;

		for (i = 0; i < n; i++)
		{
			const gdouble window = 0.5 - 0.5 * cos (2.0 * G_PI * (i + 0.5) / n);

			re += window * out[2 * i + ear] * cos (w * i);
			im += window * out[2 * i + ear] * sin (w * i);
		}
		sum += re * re + im * im;
	}
	return sum;
}

/* Samples by which the left ear is later: the top of what both have in common. */
static gdouble
later (const gfloat *out,
       guint         n)
{
	gdouble best = -1.0;
	gint    at = 0, d;

	for (d = -60; d <= 60; d++)
	{
		gdouble sum = 0.0;
		guint   i;

		for (i = 100; i + 100 < n; i++)
			sum += (gdouble) out[2 * ((gint) i + d)] * out[2 * i + 1];
		if (sum > best)
		{
			best = sum;
			at = d;
		}
	}
	return at;
}

/* The same of the head itself: of its responses with their delays, over all tones or
 * at @tone alone. */
static gdouble
head_later (LrgHrtf      *head,
            const gfloat *way,
            gdouble       tone)
{
	gfloat   response[2][LRG_HRTF_TAPS];
	gfloat   late[2];
	gdouble  re[256], im[256], best = -G_MAXDOUBLE;
	gint     at = 0, d;
	guint    k, i, ear;

	lrg_hrtf_sample (head, way[0], way[1], way[2], response[0], response[1], &late[0], &late[1]);
	for (k = 0; k < 256; k++)
	{
		const gdouble w = tone > 0.0 ? 2.0 * G_PI * tone / RATE : G_PI * (k + 0.5) / 256.0;
		gdouble       v[2][2] = { { 0.0 } };

		for (ear = 0; ear < 2; ear++)
			for (i = 0; i < LRG_HRTF_TAPS; i++)
			{
				v[ear][0] += response[ear][i] * cos (w * (i + late[ear]));
				v[ear][1] -= response[ear][i] * sin (w * (i + late[ear]));
			}
		re[k] = v[0][0] * v[1][0] + v[0][1] * v[1][1];
		im[k] = v[0][1] * v[1][0] - v[0][0] * v[1][1];
	}
	for (d = -60; d <= 60; d++)
	{
		gdouble sum = 0.0;

		for (k = 0; k < 256; k++)
		{
			const gdouble w = tone > 0.0 ? 2.0 * G_PI * tone / RATE : G_PI * (k + 0.5) / 256.0;

			sum += re[k] * cos (w * d) - im[k] * sin (w * d);
		}
		if (sum > best)
		{
			best = sum;
			at = d;
		}
	}
	return at;
}

/* A sound at 2 m in the direction @d, noise or a tone, heard by a head that is held
 * so; the last tenth of a second. */
static void
hear (LrgHrtf      *head,
      const gfloat *d,
      const gfloat *forward,
      const gfloat *up,
      guint         max_filters,
      gdouble       tone,
      gfloat       *last)
{
	g_autoptr(LrgAirSound) self = make (head);
	g_autofree gfloat     *x = g_new (gfloat, RATE);
	g_autofree gfloat     *out = g_new (gfloat, 2 * FRAME * 30);
	const gfloat           at[3] = { 2.0f * d[0], 2.0f * d[1], 2.0f * d[2] };
	guint                  i;

	noise (x, RATE);
	for (i = 0; i < RATE && tone > 0.0; i++)
		x[i] = (gfloat) sin (2.0 * G_PI * tone * i / RATE);
	lrg_air_sound_set_max_filters (self, max_filters);
	(void) lrg_air_sound_play (self, x, RATE, TRUE, at);
	render (self, forward, up, 30, out);
	memcpy (last, out + 2 * FRAME * 24, 2 * FRAME * 6 * sizeof (gfloat));
}

static const gfloat ahead[3] = { 0.0f, 0.0f, -1.0f };
static const gfloat upright[3] = { 0.0f, 1.0f, 0.0f };

/* The time from ear to ear and the level at each, as the head has them; and with
 * no filter to be had the shared field says the same of a deep tone.  Of high ones
 * it only has the level. */
static void
test_sides (void)
{
	g_autoptr(LrgHrtf) head = head_of ("ku100.rhrtf");
	guint              i, k, way;

	for (way = 0; way < 2; way++)
		for (i = 0; i < 12; i++)
		{
			const gdouble a = i * G_PI / 6.0;
			const gfloat  d[3] = { (gfloat) sin (a), 0.0f, (gfloat) -cos (a) };
			gfloat        last[2 * FRAME * 6];
			const gdouble tone = way == 0 ? 0.0 : 400.0;
			gdouble       time;

			hear (head, d, ahead, upright, way == 0 ? 16 : 0, tone, last);
			time = later (last, FRAME * 6);
			g_test_message ("%3u degrees: %.0f samples, the head says %.0f", i * 30, time, head_later (head, d, tone));
			g_assert_cmpfloat (fabs (time - head_later (head, d, tone)), <=, way == 0 ? 1.0 : 3.0);
			for (k = 0; k < 2 && way == 0; k++)
			{
				static const gdouble tones[2] = { 1000.0, 4000.0 };
				gfloat               l, r;
				gdouble              level;

				lrg_hrtf_get_gain (head, d[0], d[1], d[2], (gfloat) tones[k], &l, &r);
				level = 10.0 * log10 (power_at (last, FRAME * 6, 0, tones[k]) / power_at (last, FRAME * 6, 1, tones[k]));
				/* a third of an octave against one tone */
				if (fabsf (l - r) < 12.0f)
					g_assert_cmpfloat (fabs (level - (l - r)), <, 3.0);
			}
		}
}

/* Decibels from 4 to 16 kHz, in thirds of octaves, both ears, less their mean. */
static void
colour_of (const gfloat *last,
           gdouble      *bands)
{
	gdouble middle = 0.0;
	guint   b;

	for (b = 0; b < 14; b++)
	{
		bands[b] = 10.0 * log10 (power_at (last, FRAME * 6, b / 7, 4000.0 * pow (2.0, (b % 7) / 3.0)));
		middle += bands[b] / 14.0;
	}
	for (b = 0; b < 14; b++)
		bands[b] -= middle;
}

static gdouble
apart (const gdouble *a,
       const gdouble *b)
{
	gdouble sum = 0.0;
	guint   i;

	for (i = 0; i < 14; i++)
		sum += (a[i] - b[i]) * (a[i] - b[i]);
	return sqrt (sum / 14.0);
}

/* What the old ears cannot do: front, back, above and below differ, by 3 dB and
 * more on average from 4 to 16 kHz.  A ball hears all four the same. */
static void
test_height (void)
{
	static const gfloat ways[4][3] = { { 0.0f, 0.0f, -1.0f }, { 0.0f, 0.0f, 1.0f }, { 0.0f, 1.0f, 0.0f }, { 0.0f, -0.7f, -0.7f } };
	g_autoptr(LrgHrtf)  head = head_of ("ku100.rhrtf");
	gdouble             colours[4][14];
	gfloat              last[2 * FRAME * 6];
	guint               i, k;

	for (i = 0; i < 4; i++)
	{
		hear (head, ways[i], ahead, upright, 16, 0.0, last);
		colour_of (last, colours[i]);
	}
	for (i = 0; i < 4; i++)
		for (k = i + 1; k < 4; k++)
		{
			g_test_message ("%u and %u: %.1f dB", i, k, apart (colours[i], colours[k]));
			g_assert_cmpfloat (apart (colours[i], colours[k]), >, 3.0);
		}
}

/* A head on its side: what was above is beside it. */
static void
test_roll (void)
{
	static const gfloat above[3] = { 0.0f, 1.0f, 0.0f };
	static const gfloat right[3] = { 1.0f, 0.0f, 0.0f };
	static const gfloat left[3] = { -1.0f, 0.0f, 0.0f };
	static const gfloat on_side[3] = { 1.0f, 0.0f, 0.0f };     /* the top of the head points right */
	g_autoptr(LrgHrtf)  head = head_of ("ku100.rhrtf");
	gfloat              a[2 * FRAME * 6];
	gfloat              b[2 * FRAME * 6];
	gdouble             x[14], y[14];

	hear (head, above, ahead, on_side, 16, 0.0, a);
	hear (head, left, ahead, upright, 16, 0.0, b);
	/* the left ear is up now */
	g_assert_cmpfloat (later (a, FRAME * 6), ==, later (b, FRAME * 6));
	g_assert_cmpfloat (later (a, FRAME * 6), <, -30.0);
	hear (head, right, ahead, on_side, 16, 0.0, a);
	hear (head, above, ahead, upright, 16, 0.0, b);
	colour_of (a, x);
	colour_of (b, y);
	g_assert_cmpfloat (apart (x, y), <, 0.5);
}

/* A turn of the head is heard without an update: the next block has it. */
static void
test_turn_now (void)
{
	static const gfloat    at[3] = { 0.0f, 0.0f, -2.0f };
	static const gfloat    here[3] = { 0.0f, 0.0f, 0.0f };
	static const gfloat    to_left[3] = { -1.0f, 0.0f, 0.0f };
	g_autoptr(LrgHrtf)     head = head_of ("ku100.rhrtf");
	g_autoptr(LrgAirSound) self = make (head);
	g_autofree gfloat     *x = g_new (gfloat, RATE);
	gfloat                 out[2 * FRAME * 30];

	noise (x, RATE);
	(void) lrg_air_sound_play (self, x, RATE, TRUE, at);
	render (self, ahead, upright, 30, out);
	g_assert_cmpfloat (fabs (later (out + 2 * FRAME * 20, 8000)), <, 2.0);
	lrg_air_sound_set_listener (self, here, to_left, upright);
	memset (out, 0, sizeof out);
	lrg_air_sound_render_pressure (self, out, 8000, 2);
	/* it looks to the left, so what was in front is at the right */
	g_assert_cmpfloat (later (out + 2 * 2048, 8000 - 2048), >, 25.0);
}

/* The largest second difference against what @out has where nothing changes. */
static gdouble
steepest (const gfloat *out,
          guint         n)
{
	gdouble worst = 0.0;
	guint   i;

	for (i = 4; i < 2 * n; i++)
		worst = MAX (worst, fabs (out[i] - 2.0 * out[i - 2] + out[i - 4]));
	return worst;
}

/* Ears of every kind after each other, sounds that take filters from others: a
 * deep tone never gets a kink. */
static void
test_changes (void)
{
	static const LrgAirEars kinds[] = { LRG_AIR_EARS_BINAURAL, LRG_AIR_EARS_HEADPHONES, LRG_AIR_EARS_BINAURAL, LRG_AIR_EARS_POINT,
		                            LRG_AIR_EARS_BINAURAL, LRG_AIR_EARS_SPEAKERS, LRG_AIR_EARS_BINAURAL };
	static const gfloat     here[3] = { 0.0f, 0.0f, 0.0f };
	g_autoptr(LrgHrtf)      head = head_of ("ku100.rhrtf");
	g_autoptr(LrgAirSound)  self = make (head);
	g_autofree gfloat      *x = g_new (gfloat, RATE);
	g_autofree gfloat      *out = g_new0 (gfloat, 2 * FRAME * 140);
	const gdouble           own = pow (2.0 * G_PI * 200.0 / RATE, 2.0);
	gdouble                 peak = 0.0;
	guint                   ids[6];
	guint                   i, k;

	for (i = 0; i < RATE; i++)
		x[i] = (gfloat) sin (2.0 * G_PI * 200.0 * i / RATE);
	lrg_air_sound_set_max_filters (self, 2);
	for (k = 0; k < 6; k++)
	{
		const gfloat at[3] = { 2.0f * sinf ((gfloat) k), 0.5f, 2.0f * cosf ((gfloat) k) };

		ids[k] = lrg_air_sound_play (self, x, RATE, TRUE, at);
	}
	for (i = 0; i < 140; i++)
	{
		/* another is the loudest every 10 frames */
		for (k = 0; k < 6; k++)
			lrg_air_sound_set_gain (self, ids[k], (i / 10) % 6 == k ? 1.0f : 0.1f);
		lrg_air_sound_set_ears (self, kinds[i / 20]);
		lrg_air_sound_set_listener (self, here, ahead, upright);
		lrg_air_sound_update (self);
		lrg_air_sound_render_pressure (self, out + 2 * FRAME * i, FRAME, 2);
	}
	for (i = 0; i < 2 * FRAME * 140; i++)
		peak = MAX (peak, fabs (out[i]));
	g_test_message ("%.1f times the tone's own", steepest (out + 2 * FRAME * 5, FRAME * 135) / (own * peak));
	/* a jump of a hundredth of the peak would be 15 */
	g_assert_cmpfloat (steepest (out + 2 * FRAME * 5, FRAME * 135), <, 8.0 * own * peak);
}

/* What the shared field makes of many is as loud as filters for each. */
static void
test_many (void)
{
	g_autoptr(LrgHrtf) head = head_of ("ku100.rhrtf");
	gdouble            power[2] = { 0.0, 0.0 };
	guint              way, i, k;

	for (way = 0; way < 2; way++)
	{
		g_autoptr(LrgAirSound) self = make (head);
		g_autofree gfloat     *x = g_new (gfloat, RATE);
		g_autofree gfloat     *out = g_new (gfloat, 2 * FRAME * 30);

		lrg_air_sound_set_max_filters (self, way == 0 ? 64 : 0);
		noise (x, RATE);
		for (i = 0; i < 40; i++)
		{
			const gdouble y = 1.0 - 2.0 * (i + 0.5) / 40.0;
			const gdouble a = i * 2.399963;
			const gfloat  at[3] = { (gfloat) (3.0 * sqrt (1.0 - y * y) * cos (a)), (gfloat) (3.0 * y), (gfloat) (3.0 * sqrt (1.0 - y * y) * sin (a)) };

			(void) lrg_air_sound_play (self, x + 1000 * i, 8000, TRUE, at);
		}
		render (self, ahead, upright, 30, out);
		for (k = 2 * FRAME * 10; k < 2 * FRAME * 30; k++)
			power[way] += out[k] * out[k];
	}
	g_test_message ("%.2f dB apart", 10.0 * log10 (power[1] / power[0]));
	g_assert_cmpfloat (fabs (10.0 * log10 (power[1] / power[0])), <, 1.0);
}

/* A room: what comes back from it is as loud as with the old ears, and the head
 * can be changed while it rings. */
static void
test_room (void)
{
	const gfloat              min[3] = { -4.0f, -2.0f, -4.0f };
	const gfloat              size[3] = { 8.0f, 5.0f, 8.0f };
	g_autoptr(LrgAirGrid)     grid = lrg_air_grid_new (min, size, 0.125f);
	g_autoptr(LrgAirMaterial) material = lrg_air_material_new ("wall");
	g_autoptr(LrgHrtf)        head = head_of ("ku100.rhrtf");
	g_autoptr(LrgHrtf)        other = head_of ("h19.rhrtf");
	g_autofree gfloat        *x = g_new (gfloat, RATE);
	gfloat                    bands[LRG_AIR_N_BANDS];
	gdouble                   power[2] = { 0.0, 0.0 };
	guint                     wall, i, k, way;

	for (i = 0; i < LRG_AIR_N_BANDS; i++)
		bands[i] = 0.1f;
	lrg_air_material_set_absorption (material, bands);
	lrg_air_material_set_wall_mass (material, 100.0f);
	wall = lrg_air_grid_add_material (grid, material);
	for (i = 0; i < 3; i++)
		for (k = 0; k < 2; k++)
		{
			gfloat half[3] = { 3.2f, 1.7f, 3.2f };
			gfloat m[16];
			gfloat at[3] = { 0.0f, 0.4f, 0.0f };

			at[i] += (k == 0 ? -1.0f : 1.0f) * (half[i] - 0.1f);
			half[i] = 0.1f;
			lrg_math3d_identity (m);
			memcpy (m + 12, at, sizeof at);
			(void) lrg_air_grid_add_box (grid, half, m, wall);
		}
	lrg_air_grid_update (grid);
	noise (x, RATE);
	for (way = 0; way < 2; way++)
	{
		static const gfloat    at[3] = { 1.5f, 0.3f, -2.0f };
		g_autoptr(LrgAirSound) self = make (head);
		g_autofree gfloat     *out = g_new (gfloat, 2 * FRAME * 60);

		lrg_air_sound_set_grid (self, grid);
		if (way == 1)
			lrg_air_sound_set_ears (self, LRG_AIR_EARS_HEADPHONES);
		(void) lrg_air_sound_play (self, x, RATE, TRUE, at);
		render (self, ahead, upright, 60, out);
		for (k = 2 * FRAME * 30; k < 2 * FRAME * 60; k++)
			power[way] += out[k] * out[k];
		lrg_air_sound_set_head (self, other);
		render (self, ahead, upright, 20, out);
		for (k = 0; k < 2 * FRAME * 20; k++)
			g_assert_true (isfinite (out[k]));
	}
	g_test_message ("%.2f dB louder than with a ball for a head", 10.0 * log10 (power[0] / power[1]));
	g_assert_cmpfloat (fabs (10.0 * log10 (power[0] / power[1])), <, 3.0);
}

/* The head that was set is the one that is given back; none is "ku100". */
static void
test_head (void)
{
	g_autoptr(LrgHrtf)     head = head_of ("h10.rhrtf");
	g_autoptr(LrgAirSound) self = lrg_air_sound_new (RATE, 4);
	g_autoptr(LrgHrtf)     now = NULL;

	g_assert_null (lrg_air_sound_get_head (self));
	lrg_air_sound_set_head (self, head);
	now = lrg_air_sound_get_head (self);
	g_assert_true (now == head);
	lrg_air_sound_set_head (self, NULL);
	g_assert_null (lrg_air_sound_get_head (self));
}

/* A head by its name and by its file is that head; one that is not there is said,
 * and "ku100" hears. */
static void
test_head_name (void)
{
	static const gfloat at[3] = { 2.0f, 0.5f, 0.0f };
	g_autofree gchar   *path = g_test_build_filename (G_TEST_DIST, "..", "data", "hrtf", "h19.rhrtf", NULL);
	g_autoptr(LrgHrtf)  usual = head_of ("ku100.rhrtf");
	g_autoptr(LrgHrtf)  other = head_of ("h19.rhrtf");
	g_autofree gfloat  *x = g_new (gfloat, RATE);
	gfloat              out[5][2 * FRAME * 10];
	guint               way;

	noise (x, RATE);
	for (way = 0; way < 5; way++)
	{
		g_autoptr(LrgAirSound) self = make (way == 0 ? other : way == 1 ? usual : NULL);

		if (way == 2)
			lrg_air_sound_set_head_name (self, "h19");
		if (way == 3)
			lrg_air_sound_set_head_name (self, path);
		if (way == 4)
		{
			lrg_air_sound_set_head_name (self, "nobody");
			g_test_expect_message (NULL, G_LOG_LEVEL_WARNING, "*nobody*ku100*");
		}
		(void) lrg_air_sound_play (self, x, RATE, TRUE, at);
		render (self, ahead, upright, 10, out[way]);
		if (way == 4)
			g_test_assert_expected_messages ();
	}
	g_assert_cmpmem (out[2], sizeof out[2], out[0], sizeof out[0]);
	g_assert_cmpmem (out[3], sizeof out[3], out[0], sizeof out[0]);
	g_assert_cmpmem (out[4], sizeof out[4], out[1], sizeof out[1]);
	g_assert_true (memcmp (out[0], out[1], sizeof out[0]) != 0);
}

/* Everything ends at once, and what is played next has its filter from the start. */
static void
test_hush (void)
{
	static const gfloat    at[3] = { 1.0f, 0.0f, 0.0f };
	g_autoptr(LrgHrtf)     head = head_of ("ku100.rhrtf");
	g_autoptr(LrgAirSound) self = make (head);
	gfloat                 x[FRAME];
	gfloat                 a[2 * FRAME * 10];
	gfloat                 b[2 * FRAME * 10];
	guint                  round, i;

	noise (x, FRAME);
	for (round = 0; round < 40; round++)
	{
		(void) lrg_air_sound_play (self, x, FRAME, FALSE, at);
		render (self, ahead, upright, 10, round == 0 ? a : b);
	}
	/* 40 sounds after each other through 16 filters: the last like the first */
	{
		gdouble p = 0.0, q = 0.0;

		for (i = 0; i < 2 * FRAME * 10; i++)
		{
			p += a[i] * a[i];
			q += b[i] * b[i];
		}
		g_assert_cmpfloat (p, >, 0.0);
		g_assert_cmpfloat (fabs (10.0 * log10 (q / p)), <, 0.5);
	}
}

int
main (int   argc,
      char *argv[])
{
	g_autofree gchar *heads = NULL;

	g_test_init (&argc, &argv, NULL);
	heads = g_test_build_filename (G_TEST_DIST, "..", "data", "hrtf", NULL);
	g_setenv ("LRG_HRTF_PATH", heads, TRUE);
	g_test_add_func ("/binaural-place/sides", test_sides);
	g_test_add_func ("/binaural-place/height", test_height);
	g_test_add_func ("/binaural-place/roll", test_roll);
	g_test_add_func ("/binaural-place/turn-now", test_turn_now);
	g_test_add_func ("/binaural-place/changes", test_changes);
	g_test_add_func ("/binaural-place/many", test_many);
	g_test_add_func ("/binaural-place/room", test_room);
	g_test_add_func ("/binaural-place/head", test_head);
	g_test_add_func ("/binaural-place/head-name", test_head_name);
	g_test_add_func ("/binaural-place/after-each-other", test_hush);
	return g_test_run ();
}
