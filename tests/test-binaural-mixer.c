/* test-binaural-mixer.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Voices of an LrgAudioMixer that have a place: with a measured head, with the
 * balance alone, and going from one to the other.
 */

#include <glib.h>
#include <math.h>
#include <string.h>
#include <libregnum.h>

#define RATE (48000u)

static LrgBinaural *
head_of (const gchar *file)
{
	g_autoptr(GError)  error = NULL;
	g_autofree gchar  *path = g_test_build_filename (G_TEST_DIST, "..", "data", "hrtf", file, NULL);
	g_autoptr(LrgHrtf) head = lrg_hrtf_new_from_file (path, &error);
	LrgBinaural       *binaural;

	g_assert_no_error (error);
	binaural = lrg_binaural_new (head, RATE, 1, &error);
	g_assert_no_error (error);
	return binaural;
}

static LrgWaveData *
wave_of (const gfloat *samples,
         guint         n)
{
	return lrg_wave_data_new_from_samples (RATE, 32, 1, (const guint8 *) samples, n * sizeof (gfloat));
}

static void
noise (gfloat *x,
       guint   n)
{
	g_autoptr(GRand) rand = g_rand_new_with_seed (3);
	guint            i;

	for (i = 0; i < n; i++)
		x[i] = (gfloat) g_rand_double_range (rand, -0.2, 0.2);
}

/* Renders @frames in pieces of @piece. */
static void
render (LrgAudioMixer *mixer,
        guint          frames,
        guint          piece,
        gfloat        *out)
{
	guint done = 0;

	while (done < frames)
	{
		const guint        now = MIN (piece, frames - done);
		gsize              n = 0;
		g_autofree gfloat *some = lrg_audio_mixer_render (mixer, now, &n);

		g_assert_cmpuint (n, ==, 2 * now);
		memcpy (out + 2 * done, some, n * sizeof (gfloat));
		done += now;
	}
}

static gdouble
power (const gfloat *out,
       guint         frames,
       guint         ear)
{
	gdouble sum = 0.0;
	guint   i;

	for (i = 0; i < frames; i++)
		sum += (gdouble) out[2 * i + ear] * out[2 * i + ear];
	return sum;
}

static const gfloat here[3] = { 5.0f, 1.0f, 2.0f };
static const gfloat ahead[3] = { 0.0f, 0.0f, -1.0f };
static const gfloat upright[3] = { 0.0f, 1.0f, 0.0f };

/* A voice with a place is what LrgBinaural makes of it, sample for sample, and it
 * does not matter how many frames are asked for at a time. */
static void
test_like_binaural (void)
{
	static const guint         pieces[] = { 256, 2048, 100, 257, 1 };
	const gfloat               at[3] = { 6.0f, 2.0f, 1.0f };
	const gfloat               toward[3] = { 1.0f, 1.0f, -1.0f };
	g_autoptr(LrgBinaural)     binaural = head_of ("ku100.rhrtf");
	g_autofree gfloat         *x = g_new0 (gfloat, 256 * 20);
	g_autofree gfloat         *wanted = g_new0 (gfloat, 2 * 256 * 20);
	guint                      i, k;

	noise (x, 256 * 16);
	for (i = 0; i < 20; i++)
	{
		if (i < 16)
			lrg_binaural_add (binaural, 0, x + 256 * i, toward);
		(void) lrg_binaural_render (binaural, wanted + 2 * 256 * i);
	}
	g_assert_cmpfloat (power (wanted, 256 * 20, 0), >, 0.0);
	for (k = 0; k < G_N_ELEMENTS (pieces); k++)
	{
		g_autoptr(LrgAudioMixer) mixer = lrg_audio_mixer_new (RATE, 2);
		g_autoptr(LrgWaveData)   wave = wave_of (x, 256 * 16);
		g_autofree gfloat       *out = g_new0 (gfloat, 2 * 256 * 20);
		guint64                  id;

		lrg_audio_mixer_set_binaural (mixer, binaural);
		g_assert_true (lrg_audio_mixer_get_binaural (mixer) == binaural);
		lrg_audio_mixer_set_listener (mixer, here, ahead, upright);
		id = lrg_audio_mixer_play (mixer, wave, "master", 1.0, FALSE);
		g_assert_true (lrg_audio_mixer_set_voice_place (mixer, id, at));
		render (mixer, 256 * 20, pieces[k], out);
		g_assert_false (lrg_audio_mixer_has_voice (mixer, id));
		for (i = 0; i < 2 * 256 * 20; i++)
			g_assert_cmpfloat_with_epsilon (out[i], wanted[i], 1e-6);
	}
}

/* It stays on its bus: fader, mute and sends are those of the bus. */
static void
test_buses (void)
{
	const gfloat             right[3] = { 7.0f, 1.0f, 2.0f };
	const gfloat             left[3] = { 3.0f, 1.0f, 2.0f };
	g_autoptr(LrgBinaural)   binaural = head_of ("ku100.rhrtf");
	g_autoptr(LrgAudioMixer) mixer = lrg_audio_mixer_new (RATE, 2);
	g_autofree gfloat       *x = g_new (gfloat, RATE);
	g_autofree gfloat       *out = g_new (gfloat, 2 * 4096);
	g_autoptr(LrgWaveData)   wave = NULL;
	gdouble                  full;

	noise (x, RATE);
	wave = wave_of (x, RATE);
	lrg_audio_mixer_set_binaural (mixer, binaural);
	lrg_audio_mixer_set_listener (mixer, here, ahead, upright);
	g_assert_true (lrg_audio_mixer_add_bus (mixer, "a", "master"));
	g_assert_true (lrg_audio_mixer_add_bus (mixer, "b", "master"));
	g_assert_true (lrg_audio_mixer_set_voice_place (mixer, lrg_audio_mixer_play (mixer, wave, "a", 1.0, TRUE), right));
	g_assert_true (lrg_audio_mixer_set_voice_place (mixer, lrg_audio_mixer_play (mixer, wave, "b", 1.0, TRUE), left));
	g_assert_true (lrg_audio_mixer_set_bus (mixer, "b", 1.0, TRUE));
	render (mixer, 4096, 2048, out);
	g_assert_cmpfloat (power (out, 4096, 1), >, 4.0 * power (out, 4096, 0));
	full = power (out + 2 * 2048, 2048, 1);
	g_assert_true (lrg_audio_mixer_set_bus (mixer, "a", 0.0, FALSE));
	g_assert_true (lrg_audio_mixer_set_bus (mixer, "b", 1.0, FALSE));
	render (mixer, 4096, 2048, out);
	g_assert_cmpfloat (power (out, 4096, 0), >, 4.0 * power (out, 4096, 1));
	g_assert_cmpfloat (fabs (10.0 * log10 (power (out + 2 * 2048, 2048, 0) / full)), <, 1.5);
}

/* Without a head the balance does it, by where the listener looks. */
static void
test_balance (void)
{
	const gfloat             right[3] = { 9.0f, 1.0f, 2.0f };
	const gfloat             half[3] = { 5.0f + 1.0f, 1.0f, 2.0f - 1.7320508f };
	const gfloat             around[3] = { 0.0f, 0.0f, 1.0f };
	const gfloat             one = 1.0f;
	const gfloat             none[3] = { 0.0f, 0.0f, 0.0f };
	g_autoptr(LrgAudioMixer) mixer = lrg_audio_mixer_new (RATE, 2);
	g_autoptr(LrgWaveData)   wave = wave_of (&one, 1);
	gfloat                   out[2 * 4096];
	guint64                  id;

	lrg_audio_mixer_set_listener (mixer, here, ahead, upright);
	id = lrg_audio_mixer_play (mixer, wave, "master", 0.5, TRUE);
	g_assert_true (lrg_audio_mixer_set_voice_place (mixer, id, right));
	render (mixer, 256, 256, out);
	g_assert_cmpfloat_with_epsilon (out[0], 0.0, 1e-6);
	g_assert_cmpfloat_with_epsilon (out[1], 0.5, 1e-6);
	g_assert_true (lrg_audio_mixer_set_voice_place (mixer, id, half));
	render (mixer, 4096, 4096, out);
	g_assert_cmpfloat_with_epsilon (out[2 * 4095], 0.25, 1e-6);
	g_assert_cmpfloat_with_epsilon (out[2 * 4095 + 1], 0.5, 1e-6);
	/* turned round, right is left */
	lrg_audio_mixer_set_listener (mixer, here, around, upright);
	render (mixer, 4096, 4096, out);
	g_assert_cmpfloat_with_epsilon (out[2 * 4095], 0.5, 1e-6);
	g_assert_cmpfloat_with_epsilon (out[2 * 4095 + 1], 0.25, 1e-6);
	/* a direction that is none leaves it as it is */
	lrg_audio_mixer_set_listener (mixer, here, none, upright);
	render (mixer, 4096, 4096, out);
	g_assert_cmpfloat_with_epsilon (out[2 * 4095 + 1], 0.25, 1e-6);
	/* at the listener itself, and nowhere: both alike */
	g_assert_true (lrg_audio_mixer_set_voice_place (mixer, id, here));
	render (mixer, 4096, 4096, out);
	g_assert_cmpfloat_with_epsilon (out[2 * 4095 + 1], 0.5, 1e-6);
	g_assert_true (lrg_audio_mixer_set_voice_place (mixer, id, NULL));
	render (mixer, 4096, 4096, out);
	g_assert_cmpfloat_with_epsilon (out[2 * 4095], 0.5, 1e-6);
}

/* A place comes, moves and goes, heads come and go, and the pieces are of any size:
 * a deep tone never gets a kink. */
static void
test_changes (void)
{
	g_autoptr(LrgBinaural)   one = head_of ("ku100.rhrtf");
	g_autoptr(LrgBinaural)   other = head_of ("h19.rhrtf");
	g_autoptr(LrgAudioMixer) mixer = lrg_audio_mixer_new (RATE, 2);
	g_autoptr(GRand)         rand = g_rand_new_with_seed (17);
	g_autofree gfloat       *x = g_new (gfloat, RATE);
	g_autofree gfloat       *out = g_new0 (gfloat, 2 * 1000 * 200);
	g_autoptr(LrgWaveData)   wave = NULL;
	const gdouble            own = pow (2.0 * G_PI * 200.0 / RATE, 2.0);
	gdouble                  peak = 0.0, worst = 0.0;
	guint64                  id;
	guint                    done = 0, i;

	for (i = 0; i < RATE; i++)
		x[i] = (gfloat) (0.3 * sin (2.0 * G_PI * 200.0 * i / RATE));
	wave = wave_of (x, RATE);
	id = lrg_audio_mixer_play (mixer, wave, "master", 1.0, TRUE);
	for (i = 0; i < 200; i++)
	{
		const guint  piece = (guint) g_rand_int_range (rand, 1, 1000);
		const gfloat at[3] = { 5.0f + 2.0f * cosf (0.02f * (gfloat) i), 2.0f, 2.0f + 2.0f * sinf (0.02f * (gfloat) i) };

		lrg_audio_mixer_set_listener (mixer, here, ahead, upright);
		if (i % 23 == 5)
			lrg_audio_mixer_set_binaural (mixer, one);
		if (i % 23 == 12)
			lrg_audio_mixer_set_binaural (mixer, other);
		if (i % 23 == 19)
			lrg_audio_mixer_set_binaural (mixer, NULL);
		g_assert_true (lrg_audio_mixer_set_voice_place (mixer, id, i / 30 % 2 == 1 ? at : NULL));
		render (mixer, piece, piece, out + 2 * done);
		done += piece;
	}
	for (i = 4; i < 2 * done; i++)
	{
		peak = MAX (peak, fabs (out[i]));
		worst = MAX (worst, fabs (out[i] - 2.0 * out[i - 2] + out[i - 4]));
	}
	g_test_message ("%.1f times the tone's own", worst / (own * peak));
	g_assert_cmpfloat (worst, <, 8.0 * own * peak);
	/* and it was there all the time */
	for (i = 0; i + 480 < done; i += 480)
		g_assert_cmpfloat (power (out + 2 * i, 480, 0) + power (out + 2 * i, 480, 1), >, 1.0);
}

/* More than there are filters; one that ends leaves its filter. */
static void
test_many (void)
{
	g_autoptr(LrgBinaural)   binaural = head_of ("ku100.rhrtf");
	g_autoptr(LrgAudioMixer) mixer = lrg_audio_mixer_new (RATE, 2);
	g_autofree gfloat       *x = g_new (gfloat, 4096);
	g_autofree gfloat       *out = g_new (gfloat, 2 * 8192);
	g_autoptr(LrgWaveData)   wave = NULL;
	const gfloat             right[3] = { 7.0f, 1.0f, 2.0f };
	gdouble                  first = 0.0;
	guint                    round, i;

	noise (x, 4096);
	wave = wave_of (x, 4096);
	lrg_audio_mixer_set_binaural (mixer, binaural);
	lrg_audio_mixer_set_listener (mixer, here, ahead, upright);
	for (round = 0; round < 30; round++)
	{
		guint64 id = lrg_audio_mixer_play (mixer, wave, "master", 1.0, FALSE);

		g_assert_true (lrg_audio_mixer_set_voice_place (mixer, id, right));
		render (mixer, 8192, 2048, out);
		if (round == 0)
			first = power (out, 8192, 1);
		g_assert_cmpfloat_with_epsilon (power (out, 8192, 1), first, 1e-3 * first);
		g_assert_cmpuint (lrg_audio_mixer_get_voice_count (mixer), ==, 0);
	}
	/* 40 at once, all the same: 40 times as strong, some of them in the field */
	for (i = 0; i < 40; i++)
		g_assert_true (lrg_audio_mixer_set_voice_place (mixer, lrg_audio_mixer_play (mixer, wave, "master", 0.025, FALSE), right));
	render (mixer, 8192, 2048, out);
	g_assert_cmpfloat (fabs (10.0 * log10 (power (out, 8192, 1) / first)), <, 2.0);
	g_assert_cmpfloat (power (out, 8192, 1), >, 4.0 * power (out, 8192, 0));
}

/* What cannot be done is refused, and changes nothing. */
static void
test_refused (void)
{
	const gfloat             at[3] = { 1.0f, 0.0f, 0.0f };
	const gfloat             no_number[3] = { NAN, 0.0f, 0.0f };
	const gfloat             endless[3] = { INFINITY, 0.0f, 0.0f };
	const gfloat             one = 1.0f;
	g_autoptr(LrgAudioMixer) mono = lrg_audio_mixer_new (RATE, 1);
	g_autoptr(LrgAudioMixer) mixer = lrg_audio_mixer_new (RATE, 2);
	g_autoptr(LrgWaveData)   wave = wave_of (&one, 1);
	gfloat                   out[2 * 256];
	guint64                  id = lrg_audio_mixer_play (mono, wave, "master", 1.0, TRUE);

	g_assert_false (lrg_audio_mixer_set_voice_place (mono, id, at));
	g_assert_false (lrg_audio_mixer_set_voice_place (mixer, 77, at));
	id = lrg_audio_mixer_play (mixer, wave, "master", 1.0, TRUE);
	g_assert_false (lrg_audio_mixer_set_voice_place (mixer, id, no_number));
	g_assert_false (lrg_audio_mixer_set_voice_place (mixer, id, endless));
	g_assert_null (lrg_audio_mixer_get_binaural (mixer));
	lrg_audio_mixer_set_listener (mixer, no_number, ahead, upright);
	render (mixer, 256, 256, out);
	g_assert_cmpfloat (out[0], ==, 1.0f);
	g_assert_cmpfloat (out[1], ==, 1.0f);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/binaural-mixer/like-binaural", test_like_binaural);
	g_test_add_func ("/binaural-mixer/buses", test_buses);
	g_test_add_func ("/binaural-mixer/balance", test_balance);
	g_test_add_func ("/binaural-mixer/changes", test_changes);
	g_test_add_func ("/binaural-mixer/many", test_many);
	g_test_add_func ("/binaural-mixer/refused", test_refused);
	return g_test_run ();
}
