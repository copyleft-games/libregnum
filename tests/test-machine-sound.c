/* test-machine-sound.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * How a machine on tracks sounds: the pump by its pistons, the chain by its shoes, and
 * machine-sound3d on the bulldozer and the excavator of data/vehicles, with an engine that
 * holds its speed, gives way under load and falls back to idle.
 */

#include <glib/gstdio.h>
#include <math.h>
#include <string.h>
#include <libregnum.h>

#define RATE    48000u
#define SECONDS 4u
#define FRAMES  (RATE * SECONDS)
#define STEP    (1.0f / 60.0f)

static gfloat *heard;         /* the last that was rendered, FRAMES of it */

/* ==========================================================================
 * Measuring
 * ========================================================================== */

/* The first of its seconds is for it to settle. */
static void
listen (gpointer source)
{
	memset (heard, 0, FRAMES * sizeof (gfloat));
	g_assert_true (lrg_audio_source_render (LRG_AUDIO_SOURCE (source), heard, FRAMES, 1, RATE));
}

/* dB of all but the first second, the most of it, and how far it is pushed to one side */
static gdouble
get_level (gdouble *most,
           gdouble *push)
{
	gdouble sum = 0.0, mean = 0.0, peak = 0.0;
	guint   i;

	for (i = RATE; i < FRAMES; i++)
	{
		g_assert_true (isfinite (heard[i]));
		sum += (gdouble) heard[i] * (gdouble) heard[i];
		mean += (gdouble) heard[i];
		peak = MAX (peak, fabs ((gdouble) heard[i]));
	}
	if (most != NULL)
		*most = peak;
	if (push != NULL)
		*push = sum > 0.0 ? fabs (mean) / (FRAMES - RATE) / sqrt (sum / (FRAMES - RATE)) : 0.0;
	return 10.0 * log10 (sum / (gdouble) (FRAMES - RATE) / 4e-10 + 1e-12);
}

/* Mean square of the part of @n samples that is at @hertz (Hann window) */
static gdouble
get_part (const gfloat *from,
          guint         n,
          gdouble       rate,
          gdouble       hertz)
{
	gdouble c = 0.0, s = 0.0;
	guint   i;

	for (i = 0; i < n; i++)
	{
		const gdouble window = 0.5 - 0.5 * cos (2.0 * G_PI * i / n);

		c += window * (gdouble) from[i] * cos (2.0 * G_PI * hertz * i / rate);
		s += window * (gdouble) from[i] * sin (2.0 * G_PI * hertz * i / rate);
	}
	return 8.0 * (c * c + s * s) / ((gdouble) n * n);
}

/* dB of a tone in all but the first second */
static gdouble
get_tone (gdouble hertz)
{
	return 10.0 * log10 (get_part (heard + RATE, FRAMES - RATE, RATE, hertz) / 4e-10 + 1e-12);
}

/* dB of what is above @hertz, with 12 dB for each octave below it */
static gdouble
get_above (gdouble hertz)
{
	const gdouble near = 1.0 - exp (-2.0 * G_PI * hertz / RATE);
	gdouble       sum = 0.0, low[2] = { 0.0, 0.0 };
	guint         i;

	for (i = 0; i < FRAMES; i++)
	{
		gdouble x = (gdouble) heard[i];

		low[0] += (x - low[0]) * near;
		x -= low[0];
		low[1] += (x - low[1]) * near;
		x -= low[1];
		if (i >= RATE)
			sum += x * x;
	}
	return 10.0 * log10 (sum / (FRAMES - RATE) / 4e-10 + 1e-12);
}

/* How often it is hit in a second: the strongest beat of its loudness above 300 Hz */
static gdouble
get_beat (gdouble from,
          gdouble to)
{
	const guint        each = RATE / 500u;
	const guint        n = FRAMES / each;
	const gdouble      near = 1.0 - exp (-2.0 * G_PI * 300.0 / RATE);
	g_autofree gfloat *loud = g_new0 (gfloat, n);
	gdouble            best = 0.0, most = -1.0, mean = 0.0, low = 0.0, hertz;
	guint              i;

	for (i = 0; i < n * each; i++)
	{
		low += ((gdouble) heard[i] - low) * near;
		loud[i / each] += (gfloat) fabs ((gdouble) heard[i] - low);
	}
	for (i = 0; i < n; i++)
		mean += (gdouble) loud[i] / n;
	for (i = 0; i < n; i++)
		loud[i] -= (gfloat) mean;
	for (hertz = from; hertz <= to; hertz += 0.05)
	{
		const gdouble part = get_part (loud, n, 500.0, hertz);

		if (part > most)
		{
			most = part;
			best = hertz;
		}
	}
	return best;
}

/* The greatest step from one sample to the next. */
static gdouble
get_step (guint from,
          guint to)
{
	gdouble most = 0.0;
	guint   i;

	for (i = from + 1; i < to; i++)
		most = MAX (most, fabs ((gdouble) heard[i] - (gdouble) heard[i - 1]));
	return most;
}

/* Renders half a second into heard at @at. */
static void
go_on (gpointer source,
       guint    at)
{
	lrg_audio_source_render (LRG_AUDIO_SOURCE (source), heard + at * RATE / 2, RATE / 2, 1, RATE);
}

/* ==========================================================================
 * The oil
 * ========================================================================== */

/* Nine knocks in each turn, and more of them. */
static void
test_pump_orders (void)
{
	static const gfloat speeds[] = { 900.0f, 1500.0f, 1900.0f };
	static const guint  pistons[] = { 7, 9 };
	guint               i, k, m;

	for (i = 0; i < G_N_ELEMENTS (speeds); i++)
		for (k = 0; k < G_N_ELEMENTS (pistons); k++)
		{
			g_autoptr(LrgHydraulicSound) sound = lrg_hydraulic_sound_new (RATE, 5);
			const gdouble                knocks = (gdouble) speeds[i] / 60.0 * pistons[k];

			lrg_hydraulic_sound_set_pump (sound, pistons[k], 1e5f);
			lrg_hydraulic_sound_set (sound, speeds[i], 2.5e7f, 0.0f);
			listen (sound);
			for (m = 1; m <= 4; m++)
				g_assert_cmpfloat (get_tone (m * knocks), >, get_tone ((m + 0.37) * knocks) + 15.0);
			/* a motor whines by its own speed */
			g_assert_cmpfloat (get_tone (2718.0 / 60.0 * pistons[k]), <, 50.0);
			lrg_hydraulic_sound_set_motor (sound, 1, -2718.0f, 3e4f);
			listen (sound);
			g_assert_cmpfloat (get_tone (2718.0 / 60.0 * pistons[k]), >, 60.0);
		}
}

static gdouble
hear_pump (gfloat   rpm,
           gfloat   pressure,
           gfloat   relief,
           gdouble *high)
{
	g_autoptr(LrgHydraulicSound) sound = lrg_hydraulic_sound_new (RATE, 5);
	gdouble                      push, level;

	lrg_hydraulic_sound_set (sound, rpm, pressure, relief);
	listen (sound);
	level = get_level (NULL, &push);
	g_assert_cmpfloat (push, <, 0.01);
	if (high != NULL)
		*high = get_above (5000.0);
	return level;
}

static void
test_pump_level (void)
{
	gdouble shut, open;
	gdouble full = hear_pump (1800.0f, 3e7f, 0.0f, &shut), half = hear_pump (1800.0f, 1.5e7f, 0.0f, NULL);
	gdouble blows = hear_pump (1800.0f, 3e7f, 5e4f, &open);

	g_test_message ("a pump of 100 kW: %.1f dB, with half the pressure %.1f, with 50 kW in the relief valve %.1f", full, half, blows);
	/* what the header of its source says, but for where its housing rings */
	g_assert_cmpfloat_with_epsilon (full, 89.0, 4.0);
	g_assert_cmpfloat (full - half, >, 4.0);
	g_assert_cmpfloat (full - half, <, 6.5);
	g_assert_cmpfloat (hear_pump (900.0f, 3e7f, 0.0f, NULL), <, full - 9.0);
	g_assert_cmpfloat (open, >, shut + 15.0);
	g_assert_cmpfloat_with_epsilon (blows, 10.0 * log10 (pow (10.0, full / 10.0) + pow (10.0, 9.2)), 2.0);
	/* one that stands is silent */
	(void) hear_pump (0.0f, 3e7f, 0.0f, NULL);
	g_assert_cmpfloat (get_step (0, FRAMES), ==, 0.0);
}

/* ==========================================================================
 * The chain
 * ========================================================================== */

/* As many blows as shoes come to the sprocket. */
static void
test_track_clanks (void)
{
	static const gfloat speeds[] = { 0.6f, 1.2f, 2.0f, 2.9f };
	guint               i;

	for (i = 0; i < G_N_ELEMENTS (speeds); i++)
	{
		g_autoptr(LrgTrackSound) sound = lrg_track_sound_new (RATE, 5);
		const gdouble            clanks = (gdouble) speeds[i] / 0.2;
		gdouble                  beat;

		lrg_track_sound_set_ground (sound, 0.0f);
		lrg_track_sound_set (sound, -speeds[i], 9e4f, 0.0f);
		g_assert_cmpfloat_with_epsilon (lrg_track_sound_get_clank_frequency (sound), clanks, 1e-3);
		listen (sound);
		beat = get_beat (0.6 * clanks, 1.5 * clanks);
		g_test_message ("%.1f m/s: %.2f shoes a second, %.2f blows", (gdouble) speeds[i], clanks, beat);
		g_assert_cmpfloat_with_epsilon (beat, clanks, 0.05 * clanks);
	}
}

static gdouble
hear_track (gfloat   speed,
            gfloat   load,
            gfloat   slide,
            gfloat   hardness,
            gdouble *high)
{
	g_autoptr(LrgTrackSound) sound = lrg_track_sound_new (RATE, 5);
	gdouble                  push, level;

	lrg_track_sound_set_ground (sound, hardness);
	lrg_track_sound_set (sound, speed, load, slide);
	listen (sound);
	level = get_level (NULL, &push);
	g_assert_cmpfloat (push, <, 0.01);
	if (high != NULL)
		*high = get_above (1500.0);
	return level;
}

static void
test_track_level (void)
{
	gdouble       straight, dragged;
	const gdouble fast = hear_track (2.5f, 9e4f, 0.0f, 1.0f, NULL), slow = hear_track (0.5f, 9e4f, 0.0f, 1.0f, NULL);
	const gdouble soft = hear_track (2.5f, 9e4f, 0.0f, 0.0f, NULL), air = hear_track (2.5f, 0.0f, 0.0f, 1.0f, NULL);

	g_test_message ("a track at 2.5 m/s: %.1f dB on concrete, %.1f in soil, %.1f in the air; at 0.5 m/s %.1f", fast, soft, air, slow);
	/* 30 dB for ten times the speed, 21 for five times, the rumble less */
	g_assert_cmpfloat (fast - slow, >, 15.0);
	g_assert_cmpfloat (fast - slow, <, 25.0);
	g_assert_cmpfloat (fast, >, 95.0);
	g_assert_cmpfloat (fast, <, 103.0);
	g_assert_cmpfloat (fast, >, soft + 3.0);
	g_assert_cmpfloat (soft, >, air);
	/* pins squeak when it is dragged */
	(void) hear_track (0.8f, 9e4f, 0.0f, 0.0f, &straight);
	(void) hear_track (0.8f, 9e4f, 1.0f, 0.0f, &dragged);
	g_assert_cmpfloat (dragged, >, straight + 5.0);
	/* a chain that hangs still says nothing, whatever lies on it */
	(void) hear_track (0.0f, 9e4f, 2.0f, 1.0f, NULL);
	g_assert_cmpfloat (get_step (0, FRAMES), ==, 0.0);
}

/* ==========================================================================
 * What an audio thread asks of both
 * ========================================================================== */

static GObject *
make_busy (guint   kind,
           guint32 seed)
{
	if (kind == 0)
	{
		LrgHydraulicSound *sound = lrg_hydraulic_sound_new (RATE, seed);

		lrg_hydraulic_sound_set (sound, 1800.0f, 2e7f, 1e4f);
		lrg_hydraulic_sound_set_motor (sound, 0, 2000.0f, 2e4f);
		return G_OBJECT (sound);
	}
	else
	{
		LrgTrackSound *sound = lrg_track_sound_new (RATE, seed);

		lrg_track_sound_set (sound, 2.0f, 9e4f, 0.6f);
		return G_OBJECT (sound);
	}
}

/* The same seed and calls give the same samples, in whatever pieces they are fetched. */
static void
test_same (void)
{
	static const guint sizes[] = { 1, 63, 480, 4096 };
	g_autofree gfloat *first = g_new0 (gfloat, RATE);
	g_autofree gfloat *again = g_new0 (gfloat, 2 * RATE);
	guint              kind, i, at;

	for (kind = 0; kind < 2; kind++)
	{
		g_autoptr(GObject) one = make_busy (kind, 7);
		g_autoptr(GObject) other = make_busy (kind, 8);

		memset (first, 0, RATE * sizeof (gfloat));
		lrg_audio_source_render (LRG_AUDIO_SOURCE (one), first, RATE, 1, RATE);
		for (i = 0; i < G_N_ELEMENTS (sizes); i++)
		{
			g_autoptr(GObject) twin = make_busy (kind, 7);

			memset (again, 0, 2 * RATE * sizeof (gfloat));
			for (at = 0; at < RATE; at += sizes[i])
				lrg_audio_source_render (LRG_AUDIO_SOURCE (twin), again + at, MIN (sizes[i], RATE - at), 1, RATE);
			g_assert_cmpmem (first, RATE * sizeof (gfloat), again, RATE * sizeof (gfloat));
		}
		lrg_audio_source_reset (LRG_AUDIO_SOURCE (one));
		for (i = 0; i < 2 * RATE; i++)
			again[i] = 1.0f;
		lrg_audio_source_render (LRG_AUDIO_SOURCE (one), again, RATE, 2, RATE);
		for (i = 0; i < RATE; i++)
		{
			g_assert_cmpfloat (again[2 * i], ==, 1.0f + first[i]);
			g_assert_cmpfloat (again[2 * i + 1], ==, again[2 * i]);
		}
		memset (again, 0, 2 * RATE * sizeof (gfloat));
		lrg_audio_source_render (LRG_AUDIO_SOURCE (other), again, RATE, 1, RATE);
		g_assert_cmpint (memcmp (first, again, RATE * sizeof (gfloat)), !=, 0);
	}
}

/* What jumps makes no greater step than what is loudest does anyway. */
static void
test_jumps (void)
{
	g_autoptr(LrgHydraulicSound) oil = lrg_hydraulic_sound_new (RATE, 3);
	g_autoptr(LrgTrackSound)     track = lrg_track_sound_new (RATE, 3);
	gdouble                      steady;

	memset (heard, 0, FRAMES * sizeof (gfloat));
	lrg_hydraulic_sound_set (oil, 1900.0f, 3e7f, 0.0f);
	go_on (oil, 0);
	go_on (oil, 1);
	go_on (oil, 2);
	steady = get_step (RATE / 2, 3 * RATE / 2);
	lrg_hydraulic_sound_set (oil, 0.0f, 0.0f, 0.0f);
	go_on (oil, 3);
	lrg_hydraulic_sound_set (oil, 1900.0f, 3e7f, 0.0f);
	go_on (oil, 4);
	lrg_hydraulic_sound_set (oil, 1900.0f, 1e6f, 0.0f);
	go_on (oil, 5);
	lrg_hydraulic_sound_set_pump (oil, 7, 1e5f);
	lrg_hydraulic_sound_set (oil, 1900.0f, 3e7f, 0.0f);
	go_on (oil, 6);
	lrg_hydraulic_sound_set (oil, 800.0f, 3e7f, 0.0f);
	go_on (oil, 7);
	g_assert_cmpfloat (get_step (3 * RATE / 2, FRAMES), <, 1.5 * steady);

	memset (heard, 0, FRAMES * sizeof (gfloat));
	lrg_track_sound_set (track, 2.9f, 9e4f, 0.0f);
	go_on (track, 0);
	go_on (track, 1);
	go_on (track, 2);
	steady = get_step (RATE / 2, 3 * RATE / 2);
	lrg_track_sound_set (track, 0.0f, 9e4f, 0.0f);
	go_on (track, 3);
	lrg_track_sound_set (track, 2.9f, 9e4f, 0.0f);
	go_on (track, 4);
	lrg_track_sound_set_ground (track, 0.0f);
	lrg_track_sound_set_chain (track, 0.1f, 0.3f, 80);
	go_on (track, 5);
	lrg_track_sound_set_chain (track, 0.2f, 0.56f, 40);
	lrg_track_sound_set (track, 2.9f, 0.0f, 0.0f);
	go_on (track, 6);
	lrg_track_sound_set (track, 0.1f, 9e4f, 0.0f);
	go_on (track, 7);
	g_assert_cmpfloat (get_step (3 * RATE / 2, FRAMES), <, 1.5 * steady);
}

/* The game's thread sets while another one renders. */
static gpointer
render_on (gpointer data)
{
	gpointer *both = data;
	gfloat    piece[480];
	guint     i, k, n;

	for (i = 0; i < 1000; i++)
		for (k = 0; k < 2; k++)
		{
			memset (piece, 0, sizeof piece);
			lrg_audio_source_render (LRG_AUDIO_SOURCE (both[k]), piece, 480, 1, RATE);
			for (n = 0; n < 480; n++)
				g_assert_true (isfinite (piece[n]));
		}
	return NULL;
}

static void
test_threads (void)
{
	g_autoptr(LrgHydraulicSound) oil = lrg_hydraulic_sound_new (RATE, 3);
	g_autoptr(LrgTrackSound)     track = lrg_track_sound_new (RATE, 3);
	gpointer                     both[2];
	GThread                     *thread;
	guint                        i;

	both[0] = oil;
	both[1] = track;
	thread = g_thread_new ("audio", render_on, both);
	for (i = 0; i < 20000; i++)
	{
		lrg_hydraulic_sound_set (oil, (gfloat) (i % 2000), 1e4f * (gfloat) (i % 3000), (gfloat) (i % 7) * 1e4f);
		lrg_hydraulic_sound_set_motor (oil, i % LRG_HYDRAULIC_SOUND_MOTORS, (gfloat) (i % 3000), 2e4f);
		lrg_track_sound_set (track, 0.01f * (gfloat) (i % 300), 9e4f, 0.1f * (gfloat) (i % 9));
		if (i % 50 == 0)
			lrg_track_sound_set_chain (track, 0.1f + 0.001f * (gfloat) (i / 50 % 200), 0.5f, i / 50 % 80);
	}
	g_thread_join (thread);
}

/* Rubbish does no harm, and nothing of it stays. */
static void
test_nonsense (void)
{
	const gfloat                 odd[] = { NAN, INFINITY, -INFINITY, 1e30f, -1e30f, 0.0f, 1e-30f };
	g_autoptr(LrgHydraulicSound) oil = lrg_hydraulic_sound_new (0, 0);
	g_autoptr(LrgTrackSound)     track = lrg_track_sound_new (G_MAXUINT, G_MAXUINT32);
	g_autoptr(LrgHydraulicSound) plain = g_object_new (LRG_TYPE_HYDRAULIC_SOUND, NULL);
	g_autoptr(LrgTrackSound)     simple = g_object_new (LRG_TYPE_TRACK_SOUND, NULL);
	gdouble                      most;
	guint                        i, k, m;

	for (i = 0; i < G_N_ELEMENTS (odd); i++)
		for (k = 0; k < G_N_ELEMENTS (odd); k++)
		{
			lrg_hydraulic_sound_set_pump (oil, i * 1000, odd[k]);
			lrg_hydraulic_sound_set (oil, odd[i], odd[k], odd[(i + k) % G_N_ELEMENTS (odd)]);
			lrg_hydraulic_sound_set_motor (oil, i % LRG_HYDRAULIC_SOUND_MOTORS, odd[k], odd[i]);
			lrg_track_sound_set_chain (track, odd[i], odd[k], i * 1000);
			lrg_track_sound_set_ground (track, odd[k]);
			lrg_track_sound_set (track, odd[i], odd[k], odd[(i + k) % G_N_ELEMENTS (odd)]);
			g_assert_true (isfinite (lrg_track_sound_get_clank_frequency (track)));
			memset (heard, 0, FRAMES * sizeof (gfloat));
			go_on (oil, 0);
			go_on (track, 1);
			for (m = 0; m < RATE; m++)
				g_assert_true (isfinite (heard[m]) && fabsf (heard[m]) < 1e6f);
		}
	lrg_hydraulic_sound_set (oil, 0.0f, 0.0f, 0.0f);
	for (i = 0; i < LRG_HYDRAULIC_SOUND_MOTORS; i++)
		lrg_hydraulic_sound_set_motor (oil, i, 0.0f, 0.0f);
	lrg_track_sound_set (track, 0.0f, 0.0f, 0.0f);
	/* the second one runs at 192 kHz: a second of heard is a quarter of one for it */
	for (i = 0; i < 4; i++)
		listen (track);
	listen (track);
	(void) get_level (&most, NULL);
	g_assert_cmpfloat (most, ==, 0.0);
	listen (oil);
	listen (oil);
	(void) get_level (&most, NULL);
	g_assert_cmpfloat (most, ==, 0.0);
	listen (plain);
	(void) get_level (&most, NULL);
	g_assert_cmpfloat (most, ==, 0.0);
	listen (simple);
	(void) get_level (&most, NULL);
	g_assert_cmpfloat (most, ==, 0.0);
	for (i = 0; i < 2; i++)
	{
		g_autoptr(GObject) busy = make_busy (i, 1);
		const gint64       begin = g_get_monotonic_time ();

		listen (busy);
		g_test_message ("%s costs %.2f ms for a second", G_OBJECT_TYPE_NAME (busy), (gdouble) (g_get_monotonic_time () - begin) / 1000.0 / SECONDS);
	}
}

/* ==========================================================================
 * In a level
 * ========================================================================== */

typedef struct
{
	LrgWorld3D               *world;
	LrgEntity3D              *root;
	LrgMachineSoundComponent *sound;
	LrgAirSound              *air;
	LrgAudioMixer            *mixer;
} Yard;

/* What a level has of a machine when nobody draws it */
static gchar *
write_bare (const gchar *name)
{
	g_autofree gchar   *file = g_strconcat (name, ".rprefab", NULL);
	g_autofree gchar   *path = g_test_build_filename (G_TEST_DIST, "..", "data", "vehicles", name, file, NULL);
	g_autofree gchar   *text = NULL;
	g_autoptr(GString)  out = g_string_new (NULL);
	g_autoptr(GError)   error = NULL;
	g_auto(GStrv)       lines = NULL;
	gchar              *bare = NULL;
	gint                fd, i;

	g_assert_true (g_file_get_contents (path, &text, NULL, &error));
	g_assert_no_error (error);
	lines = g_strsplit (text, "\n", -1);
	for (i = 0; lines[i] != NULL; i++)
		if (strstr (lines[i], " visual: ") == NULL)
			g_string_append_printf (out, "%s\n", lines[i]);
	fd = g_file_open_tmp ("lrg-machine-XXXXXX.rprefab", &bare, &error);
	g_assert_no_error (error);
	g_close (fd, NULL);
	g_assert_true (g_file_set_contents (bare, out->str, -1, NULL));
	return bare;
}

static void
add_sound (Yard        *yard,
           LrgEntity3D *to)
{
	yard->sound = lrg_machine_sound_component_new ();
	g_assert_true (lrg_entity3d_add_component (to, LRG_COMPONENT (yard->sound)));
	g_object_unref (yard->sound);
}

/* Where the sound of the machine comes from: nowhere, a call, or the text of the level */
enum { NONE, CALLED, WRITTEN };

/* A machine on concrete or loam, with ears beside it or without */
static void
open_yard (Yard        *yard,
           const gchar *name,
           gboolean     soil,
           gboolean     air,
           guint        sound)
{
	g_autoptr(LrgLevelSerializer) serializer = lrg_level_serializer_new ();
	g_autoptr(LrgLevel)           level = NULL;
	g_autoptr(GError)             error = NULL;
	g_autofree gchar             *bare = write_bare (name);
	g_autofree gchar             *text = NULL;
	LrgAirSoundComponent         *listens;

	memset (yard, 0, sizeof *yard);
	text = g_strdup_printf ("type: level\nname: yard\nnodes:\n%s"
	                        "  - name: Field\n    guid: a2000000-0000-4000-8000-000000000001\n    components:\n      - %s\n"
	                        "  - name: Machine\n    guid: a2000000-0000-4000-8000-000000000002\n    prefab: {source: %s, storage: reference%s}\n%s",
	                        air ? "  - name: Air\n    transform: {location: [0, 2, 5]}\n    components:\n"
	                              "      - {type: air-sound3d, props: {size-x: 20, size-y: 10, size-z: 20, cell: 0.5, live-cell: 0}}\n" : "",
	                        soil ? "{type: ground3d, props: {size-x: 40, size-z: 24, soil: loam, depth: 3.0}}"
	                             : "{type: rigid-body3d, props: {body-kind: static}}\n      - {type: collider3d, props: {kind: box, half-extent-x: 60, half-extent-y: 0.5, half-extent-z: 60, offset-y: -0.5}}",
	                        bare, sound == WRITTEN ? ", overrides: [components/+machine-sound3d]" : "",
	                        sound == WRITTEN ? "    components:\n      - {type: machine-sound3d, props: {idle-after: 2.5, silencer: 0.7}}\n" : "");
	level = lrg_level_serializer_load_from_data (serializer, text, -1, &error);
	g_assert_no_error (error);
	yard->world = lrg_world3d_new ();
	lrg_world3d_ensure_physics (yard->world);
	g_assert_true (lrg_level_instantiate_3d (level, yard->world, NULL, &error));
	g_assert_no_error (error);
	(void) g_unlink (bare);
	yard->root = lrg_world3d_find_by_name (yard->world, "Machine");
	g_assert_nonnull (yard->root);
	if (sound == CALLED)
		add_sound (yard, yard->root);
	else if (sound == WRITTEN)
		yard->sound = LRG_MACHINE_SOUND_COMPONENT (lrg_entity3d_get_component (yard->root, LRG_TYPE_MACHINE_SOUND_COMPONENT));
	/* no audio device: the sound comes when it is asked for, as in a film */
	listens = lrg_air_sound_component_find (yard->world);
	g_assert_true ((listens != NULL) == air);
	if (listens != NULL)
	{
		yard->air = lrg_air_sound_component_get_sound (listens);
		yard->mixer = lrg_audio_mixer_new (RATE, 2);
		lrg_air_sound_set_offline (yard->air, TRUE);
		lrg_air_sound_component_set_mixer (listens, yard->mixer);
		lrg_world3d_set_audio_listener (yard->world, lrg_component_get_entity (LRG_COMPONENT (listens)));
	}
}

static void
close_yard (Yard *yard)
{
	g_clear_object (&yard->world);
	g_clear_object (&yard->mixer);
}

static void
play (Yard    *yard,
      gdouble  seconds)
{
	gint i;

	for (i = 0; i < (gint) (seconds * 60.0 + 0.5); i++)
		lrg_world3d_step (yard->world, STEP);
}

/* Some seconds with their sound; the mean loudness of it, and all of it when wanted. */
static gdouble
hear (Yard    *yard,
      gdouble  seconds,
      GArray  *all)
{
	gdouble sum = 0.0;
	gsize   n = 0;
	gint    left;

	for (left = (gint) (seconds * 60.0 + 0.5); left > 0; left--)
	{
		g_autofree gfloat *out = NULL;
		gsize              got, i;

		lrg_world3d_step (yard->world, STEP);
		out = lrg_audio_mixer_render (yard->mixer, RATE / 60, &got);
		for (i = 0; i < got; i++)
		{
			g_assert_true (isfinite (out[i]));
			sum += (gdouble) out[i] * (gdouble) out[i];
		}
		if (all != NULL)
			g_array_append_vals (all, out, got);
		n += got;
	}
	return sqrt (sum / (gdouble) MAX (n, 1));
}

static gpointer
part (Yard        *yard,
      const gchar *name,
      GType        type)
{
	LrgEntity3D *entity = lrg_world3d_find_by_name (yard->world, name);
	gpointer     found = entity != NULL ? lrg_entity3d_get_component (entity, type) : NULL;

	if (found == NULL)
		g_error ("%s has no %s", name, g_type_name (type));
	return found;
}

static void
drive (Yard   *yard,
       gfloat  left,
       gfloat  right)
{
	g_object_set (part (yard, "Machine", LRG_TYPE_TRACK_DRIVE_COMPONENT), "left", left, "right", right, NULL);
}

static void
lift (Yard   *yard,
      gfloat  to)
{
	g_object_set (part (yard, "lift-cylinder-left-barrel", LRG_TYPE_CYLINDER_COMPONENT), "lever", to, NULL);
	g_object_set (part (yard, "lift-cylinder-right-barrel", LRG_TYPE_CYLINDER_COMPONENT), "lever", to, NULL);
}

static LrgMachineSoundReading
read_now (Yard *yard)
{
	LrgMachineSoundReading now;

	g_assert_true (lrg_machine_sound_component_read (yard->sound, &now));
	return now;
}

static void
test_types (void)
{
	const GType        type = lrg_registry_lookup (lrg_engine_get_registry (lrg_engine_get_default ()), "machine-sound3d");
	g_autoptr(GObject) sound = NULL;

	g_assert_cmpuint (type, ==, LRG_TYPE_MACHINE_SOUND_COMPONENT);
	sound = g_object_new (type, NULL);
	g_assert_true (LRG_IS_COMPONENT (sound));
	g_assert_true (g_type_is_a (LRG_TYPE_HYDRAULIC_SOUND, LRG_TYPE_AUDIO_SOURCE));
	g_assert_true (g_type_is_a (LRG_TYPE_TRACK_SOUND, LRG_TYPE_AUDIO_SOURCE));
}

/* The engine: idle, working speed, droop, and back; without anything to play it. */
static void
test_engine (void)
{
	Yard                        yard;
	LrgMachineSoundReading      now;
	LrgMachineSoundTrackReading left, right;
	gfloat                      free, most = 0.0f, least = 1e6f;
	gint                        i;

	open_yard (&yard, "bulldozer", FALSE, FALSE, CALLED);
	play (&yard, 1.0);
	now = read_now (&yard);
	g_assert_true (now.running);
	g_assert_true (now.idles);
	g_assert_cmpfloat_with_epsilon (now.rpm, 800.0f, 1.0f);
	g_assert_cmpuint (now.n_tracks, ==, 2);
	g_assert_cmpuint (now.n_playing, ==, 0);
	g_assert_true (lrg_machine_sound_component_read_track (yard.sound, 0, &left));
	g_assert_true (lrg_machine_sound_component_read_track (yard.sound, 1, &right));
	g_assert_false (lrg_machine_sound_component_read_track (yard.sound, 2, &right));
	g_assert_true (lrg_machine_sound_component_read_track (yard.sound, 1, &right));
	/* it stands on both, each on its side */
	g_assert_cmpfloat_with_epsilon (left.load + right.load, 18000.0f * 9.81f, 12000.0f);
	g_assert_cmpfloat (left.speed, <, 0.02f);
	g_assert_cmpfloat (left.position[2], <, -0.5f);
	g_assert_cmpfloat (right.position[2], >, 0.5f);
	g_assert_cmpfloat (left.hardness, ==, 1.0f);

	/* a lever, and it comes up; it lags */
	lift (&yard, -0.02f);
	play (&yard, 0.2);
	now = read_now (&yard);
	g_assert_false (now.idles);
	g_assert_cmpfloat (now.rpm, >, 820.0f);
	g_assert_cmpfloat (now.rpm, <, 1500.0f);
	play (&yard, 3.0);
	free = read_now (&yard).rpm;
	g_assert_cmpfloat (free, >, 1800.0f);
	g_assert_cmpfloat (free, <=, 1901.0f);
	lift (&yard, 0.0f);

	/* off it goes: work for the engine, which gives way */
	drive (&yard, 1.0f, 1.0f);
	for (i = 0; i < 180; i++)
	{
		play (&yard, STEP);
		now = read_now (&yard);
		most = MAX (most, now.load);
		if (i > 6)
			least = MIN (least, now.rpm);
	}
	g_test_message ("free %.0f a minute, at least %.0f with a load of %.2f; %.0f kW at the tracks", (gdouble) free, (gdouble) least, (gdouble) most, (gdouble) now.tracks / 1000.0);
	g_assert_cmpfloat (most, >, 0.2f);
	g_assert_cmpfloat (most, <=, 1.0f);
	g_assert_cmpfloat (least, <, free - 15.0f);
	g_assert_cmpfloat (least, >, 0.91f * 1900.0f);
	g_assert_true (lrg_machine_sound_component_read_track (yard.sound, 0, &left));
	g_assert_cmpfloat (left.speed, >, 2.5f);
	/* the shoes of its file are 0.203 m apart */
	g_assert_cmpfloat_with_epsilon (left.clanks, left.speed / 0.203f, 0.01f);
	g_object_set (yard.sound, "shoe-pitch", 0.1f, NULL);
	play (&yard, STEP);
	g_assert_true (lrg_machine_sound_component_read_track (yard.sound, 0, &left));
	g_assert_cmpfloat_with_epsilon (left.clanks, left.speed / 0.1f, 0.01f);
	g_assert_cmpfloat (left.slide, <, 0.1f);

	/* on the spot its tracks are dragged */
	drive (&yard, 0.4f, -0.4f);
	play (&yard, 2.0);
	g_assert_true (lrg_machine_sound_component_read_track (yard.sound, 0, &left));
	g_assert_cmpfloat (left.slide, >, 0.4f);
	drive (&yard, 0.0f, 0.0f);

	/* nobody at the levers: after 4 s it falls back */
	play (&yard, 3.0);
	g_assert_cmpfloat (read_now (&yard).rpm, >, 1800.0f);
	play (&yard, 4.0);
	now = read_now (&yard);
	g_assert_true (now.idles);
	g_assert_cmpfloat_with_epsilon (now.rpm, 800.0f, 5.0f);
	/* who does not want that has it at work all the time */
	g_object_set (yard.sound, "idle-after", 0.0f, NULL);
	play (&yard, 4.0);
	now = read_now (&yard);
	g_assert_false (now.idles);
	g_assert_cmpfloat_with_epsilon (now.rpm, 1900.0f, 10.0f);

	/* the pump under the blade: pressed down it needs all its pressure */
	lift (&yard, 1.0f);
	play (&yard, 3.0);
	now = read_now (&yard);
	g_test_message ("the blade pressed down: %.0f bar, the pump takes %.1f kW", (gdouble) now.pressure / 1e5, (gdouble) now.pump / 1e3);
	g_assert_cmpfloat (now.pressure, >, 1e7f);
	close_yard (&yard);
}

/* Off and on again, by itself or with the pump. */
static void
test_running (void)
{
	Yard yard;
	gint way;

	open_yard (&yard, "bulldozer", FALSE, TRUE, CALLED);
	(void) hear (&yard, 0.5, NULL);
	g_assert_cmpuint (lrg_air_sound_get_n_playing (yard.air), ==, 2);
	for (way = 0; way < 2; way++)
	{
		gpointer of = way == 0 ? (gpointer) yard.sound : part (&yard, "Machine", LRG_TYPE_HYDRAULICS_COMPONENT);

		g_object_set (of, "running", FALSE, NULL);
		(void) hear (&yard, 4.0, NULL);
		g_assert_false (read_now (&yard).running);
		g_assert_cmpfloat (read_now (&yard).rpm, ==, 0.0f);
		g_assert_cmpuint (lrg_air_sound_get_n_playing (yard.air), ==, 0);
		g_assert_cmpfloat (hear (&yard, 0.2, NULL), ==, 0.0);
		g_object_set (of, "running", TRUE, NULL);
		(void) hear (&yard, 0.5, NULL);
		/* the starter */
		g_assert_false (read_now (&yard).running);
		g_assert_cmpfloat (read_now (&yard).rpm, >, 100.0f);
		g_assert_cmpfloat (read_now (&yard).rpm, <, 400.0f);
		(void) hear (&yard, 2.5, NULL);
		g_assert_true (read_now (&yard).running);
		g_assert_cmpfloat_with_epsilon (read_now (&yard).rpm, 800.0f, 5.0f);
		g_assert_cmpuint (lrg_air_sound_get_n_playing (yard.air), ==, 2);
	}
	close_yard (&yard);
}

/* What one hears of it: louder at work, louder still as it drives, and each part can go. */
static void
test_heard (void)
{
	Yard              yard;
	g_autoptr(GArray) all = g_array_new (FALSE, FALSE, sizeof (gfloat));
	gdouble           idle, free, loaded, push = 0.0;
	guint             i;

	open_yard (&yard, "bulldozer", FALSE, TRUE, CALLED);
	(void) hear (&yard, 1.0, NULL);
	idle = hear (&yard, 1.0, all);
	for (i = 0; i < all->len; i++)
		push += (gdouble) g_array_index (all, gfloat, i);
	g_assert_cmpfloat (fabs (push / all->len), <, 0.05 * idle);
	g_assert_cmpfloat (idle, >, 1e-5);
	g_assert_cmpuint (lrg_air_sound_get_n_playing (yard.air), ==, 2);

	/* only the engine: its working speed with nothing to do, then with the blade to push down */
	g_object_set (yard.sound, "hydraulic-volume", 0.0f, "track-volume", 0.0f, "idle-after", 0.0f, "power", 20.0f, "displacement", 8.0f, NULL);
	(void) hear (&yard, 3.0, NULL);
	g_assert_cmpuint (lrg_air_sound_get_n_playing (yard.air), ==, 1);
	free = hear (&yard, 0.5, NULL);
	lift (&yard, -1.0f);
	(void) hear (&yard, 0.5, NULL);
	g_test_message ("load %.2f, the pump takes %.1f kW", (gdouble) read_now (&yard).load, (gdouble) read_now (&yard).pump / 1e3);
	loaded = hear (&yard, 0.5, NULL);
	g_test_message ("idle %.1f dB, free %.1f more, loaded %.1f more", 20.0 * log10 (idle), 20.0 * log10 (free / idle), 20.0 * log10 (loaded / free));
	g_assert_cmpfloat (loaded, >, 1.4 * free);
	lift (&yard, 0.0f);

	/* the tracks alone */
	g_object_set (yard.sound, "engine-volume", 0.0f, "track-volume", 1.0f, NULL);
	(void) hear (&yard, 0.5, NULL);
	g_assert_cmpuint (lrg_air_sound_get_n_playing (yard.air), ==, 0);
	drive (&yard, 0.5f, 0.5f);
	(void) hear (&yard, 1.0, NULL);
	g_assert_cmpuint (lrg_air_sound_get_n_playing (yard.air), ==, 2);
	g_assert_cmpfloat (hear (&yard, 0.5, NULL), >, 1e-5);
	drive (&yard, 0.0f, 0.0f);
	/* what has nothing to say is taken out */
	(void) hear (&yard, 2.5, NULL);
	g_assert_cmpuint (lrg_air_sound_get_n_playing (yard.air), ==, 0);
	close_yard (&yard);
}

/* As the page about it says to write it */
static void
test_written (void)
{
	Yard   yard;
	gfloat after;

	open_yard (&yard, "bulldozer", FALSE, TRUE, WRITTEN);
	g_assert_nonnull (yard.sound);
	g_object_get (yard.sound, "idle-after", &after, NULL);
	g_assert_cmpfloat (after, ==, 2.5f);
	g_assert_cmpfloat (hear (&yard, 1.0, NULL), >, 1e-5);
	g_assert_cmpuint (read_now (&yard).n_tracks, ==, 2);
	close_yard (&yard);
}

/* In soil the shoes thud. */
static void
test_soil (void)
{
	Yard                        yard;
	LrgMachineSoundTrackReading is;

	open_yard (&yard, "bulldozer", TRUE, FALSE, CALLED);
	drive (&yard, 0.5f, 0.5f);
	play (&yard, 2.0);
	g_assert_true (lrg_machine_sound_component_read_track (yard.sound, 0, &is));
	g_assert_cmpfloat (is.speed, >, 1.0f);
	g_assert_cmpfloat (is.hardness, ==, 0.0f);
	close_yard (&yard);
}

/* A swing has no oil of its own here, but it is work, and it whines. */
static void
test_swing (void)
{
	Yard     yard;
	gpointer upper;

	open_yard (&yard, "excavator", FALSE, FALSE, CALLED);
	play (&yard, 1.0);
	g_assert_true (read_now (&yard).idles);
	upper = part (&yard, "upper", LRG_TYPE_JOINT_COMPONENT);
	g_object_set (upper, "motor-velocity", 0.6f, NULL);
	play (&yard, 2.0);
	g_assert_false (read_now (&yard).idles);
	g_assert_cmpfloat (read_now (&yard).load, >, 0.05f);
	g_object_set (upper, "motor-velocity", 0.0f, NULL);
	play (&yard, 7.0);
	g_assert_true (read_now (&yard).idles);
	close_yard (&yard);
}

/* Without a machine, and without anything that plays it, it is silent and does no harm. */
static void
test_silence (void)
{
	Yard                        yard;
	LrgMachineSoundReading      now;
	LrgMachineSoundTrackReading track;
	LrgEntity3D                *seat = lrg_entity3d_new ();

	open_yard (&yard, "bulldozer", FALSE, TRUE, NONE);
	add_sound (&yard, seat);
	lrg_world3d_add_entity (yard.world, seat);
	g_assert_cmpfloat (hear (&yard, 1.0, NULL), ==, 0.0);
	g_assert_false (lrg_machine_sound_component_read (yard.sound, &now));
	g_assert_cmpfloat (now.rpm, ==, 0.0f);
	g_assert_cmpuint (now.n_playing, ==, 0);
	g_assert_false (lrg_machine_sound_component_read_track (yard.sound, 0, &track));
	g_assert_cmpuint (lrg_air_sound_get_n_playing (yard.air), ==, 0);
	/* on an entity below the machine it finds it */
	g_assert_true (lrg_world3d_remove_entity (yard.world, seat));
	lrg_entity3d_add_child (lrg_world3d_find_by_name (yard.world, "blade"), seat);
	(void) hear (&yard, 1.0, NULL);
	g_assert_true (lrg_machine_sound_component_read (yard.sound, &now));
	g_assert_cmpuint (now.n_tracks, ==, 2);
	g_assert_cmpuint (now.n_playing, ==, 2);
	g_object_unref (seat);
	close_yard (&yard);

	/* and on one above it, whose machine comes later */
	open_yard (&yard, "bulldozer", FALSE, FALSE, NONE);
	seat = lrg_entity3d_new ();
	add_sound (&yard, seat);
	lrg_world3d_add_entity (yard.world, seat);
	play (&yard, 0.1);
	g_assert_false (lrg_machine_sound_component_read (yard.sound, &now));
	g_object_ref (yard.root);
	g_assert_true (lrg_world3d_remove_entity (yard.world, yard.root));
	lrg_entity3d_add_child (seat, yard.root);
	g_object_unref (yard.root);
	play (&yard, 1.0);
	g_assert_true (lrg_machine_sound_component_read (yard.sound, &now));
	g_assert_cmpuint (now.n_playing, ==, 0);
	g_object_unref (seat);
	close_yard (&yard);
}

/* However it goes away, nothing of it goes on, and nobody holds it. */
static void
test_goes_away (void)
{
	guint way;

	for (way = 0; way < 8; way++)
	{
		Yard                   yard;
		LrgMachineSoundReading now;
		gpointer               sound;

		open_yard (&yard, "bulldozer", FALSE, TRUE, CALLED);
		drive (&yard, 0.6f, 0.4f);
		(void) hear (&yard, 1.0, NULL);
		g_assert_cmpuint (lrg_air_sound_get_n_playing (yard.air), ==, 4);
		sound = yard.sound;
		g_object_add_weak_pointer (G_OBJECT (sound), &sound);
		if (way == 0)
			g_assert_true (lrg_world3d_remove_entity (yard.world, yard.root));
		else if (way == 1)
			lrg_component_set_enabled (LRG_COMPONENT (yard.sound), FALSE);
		else if (way == 2)
			lrg_entity3d_set_active (yard.root, FALSE);
		else if (way == 3)
			g_assert_true (lrg_entity3d_remove_component (yard.root, LRG_COMPONENT (yard.sound)));
		else if (way == 4)
		{
			g_assert_true (lrg_entity3d_remove_component (yard.root, part (&yard, "Machine", LRG_TYPE_TRACK_DRIVE_COMPONENT)));
			g_assert_true (lrg_entity3d_remove_component (yard.root, part (&yard, "Machine", LRG_TYPE_HYDRAULICS_COMPONENT)));
		}
		else if (way == 5)
			/* it stands on nothing then, but its pump still turns */
			g_assert_true (lrg_entity3d_remove_component (yard.root, part (&yard, "Machine", LRG_TYPE_TRACK_DRIVE_COMPONENT)));
		else if (way == 6)
			lrg_component_set_enabled (LRG_COMPONENT (lrg_air_sound_component_find (yard.world)), FALSE);
		if (way == 0 || way == 3)
			g_assert_null (sound);
		/* the last one goes with its level, in the middle of it */
		if (way < 7)
			(void) hear (&yard, 1.5, NULL);
		if (sound != NULL && way < 7)
		{
			g_assert_true (lrg_machine_sound_component_read (yard.sound, &now) || way == 4);
			g_assert_cmpuint (now.n_playing, ==, way == 5 ? 2 : 0);
			if (way == 5)
				g_assert_cmpuint (now.n_tracks, ==, 0);
		}
		if (way < 6)
			g_assert_cmpuint (lrg_air_sound_get_n_playing (yard.air), ==, way == 5 ? 2 : 0);
		close_yard (&yard);
		g_assert_null (sound);
	}
}

static GArray *
record (guint seed)
{
	Yard    yard;
	GArray *all = g_array_new (FALSE, FALSE, sizeof (gfloat));

	open_yard (&yard, "bulldozer", FALSE, TRUE, CALLED);
	g_object_set (yard.sound, "seed", seed, NULL);
	drive (&yard, 0.6f, 0.2f);
	(void) hear (&yard, 1.0, all);
	lift (&yard, 1.0f);
	(void) hear (&yard, 1.0, all);
	close_yard (&yard);
	return all;
}

/* A film has the same sound each time it is made. */
static void
test_again (void)
{
	g_autoptr(GArray) first = record (3);
	g_autoptr(GArray) second = record (3);
	g_autoptr(GArray) third = record (4);

	g_assert_cmpmem (first->data, first->len * sizeof (gfloat), second->data, second->len * sizeof (gfloat));
	g_assert_cmpint (memcmp (first->data, third->data, first->len * sizeof (gfloat)), !=, 0);
}

/* The machine does not feel that it is heard. */
static void
test_not_felt (void)
{
	static const gchar *const nodes[] = { "Machine", "blade", "ripper" };
	gfloat                    stands[2][3][16];
	guint                     i, k;

	for (i = 0; i < 2; i++)
	{
		Yard yard;

		open_yard (&yard, "bulldozer", FALSE, i == 1, i == 1 ? CALLED : NONE);
		drive (&yard, 0.8f, 0.5f);
		lift (&yard, -0.5f);
		play (&yard, 2.0);
		for (k = 0; k < 3; k++)
			lrg_entity3d_get_world_matrix (lrg_world3d_find_by_name (yard.world, nodes[k]), stands[i][k]);
		close_yard (&yard);
	}
	g_assert_cmpmem (stands[0], sizeof stands[0], stands[1], sizeof stands[1]);
}

/* What is no number is refused, and what stood there stays. */
static void
test_properties (void)
{
	const gfloat               odd[] = { NAN, INFINITY, -INFINITY };
	g_autoptr(LrgComponent)    sound = LRG_COMPONENT (lrg_machine_sound_component_new ());
	g_autofree GParamSpec    **all = NULL;
	guint                      n, i, k, numbers = 0;

	all = g_object_class_list_properties (G_OBJECT_GET_CLASS (sound), &n);
	for (i = 0; i < n; i++)
	{
		gfloat was, is;

		if (all[i]->owner_type != LRG_TYPE_MACHINE_SOUND_COMPONENT || !G_IS_PARAM_SPEC_FLOAT (all[i]))
			continue;
		numbers++;
		g_object_get (sound, all[i]->name, &was, NULL);
		g_assert_cmpfloat (was, ==, G_PARAM_SPEC_FLOAT (all[i])->default_value);
		for (k = 0; k < G_N_ELEMENTS (odd); k++)
		{
			g_test_expect_message ("GLib-GObject", G_LOG_LEVEL_CRITICAL, "*out of range for property*");
			g_object_set (sound, all[i]->name, odd[k], NULL);
			g_test_assert_expected_messages ();
			g_object_get (sound, all[i]->name, &is, NULL);
			g_assert_cmpfloat (is, ==, was);
		}
	}
	g_assert_cmpuint (numbers, ==, 11);

	/* the ends of all of them at once, while it plays */
	for (k = 0; k < 2; k++)
	{
		Yard yard;

		open_yard (&yard, "bulldozer", FALSE, TRUE, CALLED);
		for (i = 0; i < n; i++)
			if (all[i]->owner_type == LRG_TYPE_MACHINE_SOUND_COMPONENT && G_IS_PARAM_SPEC_FLOAT (all[i]))
				g_object_set (yard.sound, all[i]->name, k == 0 ? G_PARAM_SPEC_FLOAT (all[i])->minimum : G_PARAM_SPEC_FLOAT (all[i])->maximum, NULL);
		g_object_set (yard.sound, "cylinders", k == 0 ? 1u : (guint) LRG_COMBUSTION_SOUND_CYLINDERS, "engine-volume", 1.0f, "hydraulic-volume", 1.0f, "track-volume", 1.0f, NULL);
		drive (&yard, 1.0f, -1.0f);
		(void) hear (&yard, 2.0, NULL);
		g_assert_true (isfinite (read_now (&yard).rpm));
		close_yard (&yard);
	}
}

int
main (int   argc,
      char *argv[])
{
	g_autofree gchar *data = NULL;
	int               status;

	g_test_init (&argc, &argv, NULL);
	data = g_test_build_filename (G_TEST_DIST, "..", "data", "vehicles", NULL);
	g_setenv ("LRG_VEHICLE_PATH", data, TRUE);
	(void) lrg_engine_startup (lrg_engine_get_default (), NULL);
	heard = g_new0 (gfloat, FRAMES);
	g_test_add_func ("/machine-sound/types", test_types);
	g_test_add_func ("/machine-sound/pump/orders", test_pump_orders);
	g_test_add_func ("/machine-sound/pump/level", test_pump_level);
	g_test_add_func ("/machine-sound/track/clanks", test_track_clanks);
	g_test_add_func ("/machine-sound/track/level", test_track_level);
	g_test_add_func ("/machine-sound/same", test_same);
	g_test_add_func ("/machine-sound/jumps", test_jumps);
	g_test_add_func ("/machine-sound/threads", test_threads);
	g_test_add_func ("/machine-sound/nonsense", test_nonsense);
	g_test_add_func ("/machine-sound/level/engine", test_engine);
	g_test_add_func ("/machine-sound/level/running", test_running);
	g_test_add_func ("/machine-sound/level/heard", test_heard);
	g_test_add_func ("/machine-sound/level/written", test_written);
	g_test_add_func ("/machine-sound/level/soil", test_soil);
	g_test_add_func ("/machine-sound/level/swing", test_swing);
	g_test_add_func ("/machine-sound/level/silence", test_silence);
	g_test_add_func ("/machine-sound/level/goes-away", test_goes_away);
	g_test_add_func ("/machine-sound/level/again", test_again);
	g_test_add_func ("/machine-sound/level/not-felt", test_not_felt);
	g_test_add_func ("/machine-sound/level/properties", test_properties);
	status = g_test_run ();
	g_free (heard);
	return status;
}
