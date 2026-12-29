/* test-mixer-thread.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * An LrgAudioMixer that renders on a thread of its own: the same sound, the game
 * may change anything meanwhile, and what the game gave comes back on its thread.
 * The device is played by the test.
 */

#include <glib.h>
#include <math.h>
#include <string.h>
#include <libregnum.h>

#include "audio/lrg-mixer-thread-private.h"

#define RATE (48000u)

static LrgWaveData *
noise (guint n)
{
	g_autoptr(GRand)   rand = g_rand_new_with_seed (5);
	g_autofree gfloat *x = g_new (gfloat, n);
	guint              i;

	for (i = 0; i < n; i++)
		x[i] = (gfloat) g_rand_double_range (rand, -0.2, 0.2);
	return lrg_wave_data_new_from_samples (RATE, 32, 1, (const guint8 *) x, n * sizeof (gfloat));
}

/* Waits until something is ready, a minute at most. */
static void
wait_ready (LrgMixerThread *thread,
            gfloat         *out,
            guint           frames)
{
	guint i;

	for (i = 0; i < 60000u; i++)
	{
		const guint before = _lrg_mixer_thread_get_missed (thread);

		memset (out, 0, 2 * sizeof (gfloat) * frames);
		_lrg_mixer_thread_take (thread, out, frames);
		if (_lrg_mixer_thread_get_missed (thread) == before && (out[0] != 0.0f || out[1] != 0.0f))
			return;
		g_usleep (1000);
	}
	g_assert_not_reached ();
}

/* What the device gets is what a render gives, in pieces of any size, across the
 * end of the ring. */
static void
test_same (void)
{
	g_autoptr(LrgWaveData)   wave = noise (RATE);
	g_autoptr(LrgAudioMixer) one = lrg_audio_mixer_new (RATE, 2);
	g_autoptr(LrgAudioMixer) two = lrg_audio_mixer_new (RATE, 2);
	g_autoptr(GRand)         rand = g_rand_new_with_seed (9);
	g_autofree gfloat       *wanted = NULL;
	g_autofree gfloat       *got = g_new0 (gfloat, 2 * 40000);
	LrgMixerThread          *thread;
	gsize                    n;
	guint                    done = 0;

	(void) lrg_audio_mixer_play (one, wave, "master", 1.0, TRUE);
	(void) lrg_audio_mixer_play (two, wave, "master", 1.0, TRUE);
	wanted = lrg_audio_mixer_render (one, 40000, &n);
	thread = _lrg_mixer_thread_new (two);
	/* the first block, whenever it comes: nothing is missed before it */
	do
	{
		g_usleep (1000);
		_lrg_mixer_thread_take (thread, got, 1);
	}
	while (got[0] == 0.0f);
	done = 1;
	while (done < 40000)
	{
		const guint any = (guint) g_rand_int_range (rand, 1, 600);      /* MIN() would draw twice */
		const guint piece = MIN (any, 40000 - done);
		const guint before = _lrg_mixer_thread_get_missed (thread);
		guint       missed;

		_lrg_mixer_thread_take (thread, got + 2 * done, piece);
		/* those that were not ready come next */
		missed = _lrg_mixer_thread_get_missed (thread) - before;
		done += piece - missed;
		if (missed > 0)
			g_usleep (1000);
	}
	_lrg_mixer_thread_free (thread);
	g_assert_cmpmem (got, 2 * 40000 * sizeof (gfloat), wanted, 2 * 40000 * sizeof (gfloat));
}

/* A device that asks for more than is ready gets silence, once or twice; then so
 * much is kept that it never happens again. */
static void
test_ahead (void)
{
	g_autoptr(LrgWaveData)   wave = noise (RATE);
	g_autoptr(LrgAudioMixer) mixer = lrg_audio_mixer_new (RATE, 2);
	g_autofree gfloat       *out = g_new (gfloat, 2 * 8192);
	LrgMixerThread          *thread;
	guint                    first, i;

	(void) lrg_audio_mixer_play (mixer, wave, "master", 1.0, TRUE);
	thread = _lrg_mixer_thread_new (mixer);
	first = _lrg_mixer_thread_get_ahead (thread);
	g_assert_cmpuint (first, ==, 768);
	wait_ready (thread, out, 64);
	g_assert_cmpuint (_lrg_mixer_thread_get_ahead (thread), ==, first);
	for (i = 0; i < 100; i++)
	{
		g_usleep (20000);
		_lrg_mixer_thread_take (thread, out, 1024);
	}
	g_assert_cmpuint (_lrg_mixer_thread_get_missed (thread), >, 0);
	g_assert_cmpuint (_lrg_mixer_thread_get_ahead (thread), >=, 1024);
	/* and never more than there is room for */
	for (i = 0; i < 100; i++)
		_lrg_mixer_thread_take (thread, out, 8192);
	g_assert_cmpuint (_lrg_mixer_thread_get_ahead (thread), ==, 4096);
	_lrg_mixer_thread_free (thread);
}

/* A source that ends at once and says on which thread it is freed. */
#define TEST_TYPE_SHORT (test_short_get_type ())
G_DECLARE_FINAL_TYPE (TestShort, test_short, TEST, SHORT, GObject)
struct _TestShort { GObject parent_instance; };

static GThread *game;
static gint     n_freed;
static gint     n_wrong;
static gint     n_asked;

static gboolean
short_render (LrgAudioSource *source,
              gfloat         *out,
              guint           frames,
              guint           channels,
              guint           rate)
{
	(void) source;
	(void) rate;
	memset (out, 0, sizeof (gfloat) * frames * channels);
	g_atomic_int_inc (&n_asked);
	return FALSE;
}

static void
short_source_init (LrgAudioSourceInterface *iface)
{
	iface->render = short_render;
}

G_DEFINE_TYPE_WITH_CODE (TestShort, test_short, G_TYPE_OBJECT,
                         G_IMPLEMENT_INTERFACE (LRG_TYPE_AUDIO_SOURCE, short_source_init))

static void
test_short_finalize (GObject *object)
{
	g_atomic_int_inc (&n_freed);
	if (g_thread_self () != game)
		g_atomic_int_inc (&n_wrong);
	G_OBJECT_CLASS (test_short_parent_class)->finalize (object);
}

static void
test_short_class_init (TestShortClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = test_short_finalize;
}

static void
test_short_init (TestShort *self)
{
	(void) self;
}

static void
test_freed_by_the_game (void)
{
	g_autoptr(LrgAudioMixer) mixer = lrg_audio_mixer_new (RATE, 2);
	gfloat                   out[2 * 256];
	LrgMixerThread          *thread;
	guint                    i;

	game = g_thread_self ();
	thread = _lrg_mixer_thread_new (mixer);
	for (i = 0; i < 200; i++)
	{
		TestShort *source = g_object_new (TEST_TYPE_SHORT, NULL);

		g_assert_cmpuint (lrg_audio_mixer_play_source (mixer, LRG_AUDIO_SOURCE (source), "master", 1.0), !=, 0);
		g_object_unref (source);
		_lrg_mixer_thread_take (thread, out, 256);
		g_usleep (500);
		if (i % 10 == 0)
			_lrg_audio_mixer_sweep (mixer);
	}
	/* each is asked once more than it lives, and gone by itself */
	for (i = 0; i < 60000u && lrg_audio_mixer_get_voice_count (mixer) > 0; i++)
	{
		_lrg_mixer_thread_take (thread, out, 256);
		g_usleep (1000);
	}
	g_assert_cmpuint (lrg_audio_mixer_get_voice_count (mixer), ==, 0);
	g_assert_cmpint (g_atomic_int_get (&n_asked), ==, 200);
	_lrg_mixer_thread_free (thread);
	g_assert_cmpint (g_atomic_int_get (&n_freed), ==, 200);
	g_assert_cmpint (g_atomic_int_get (&n_wrong), ==, 0);
}

static void
note_thread (gpointer  data,
             GObject  *gone G_GNUC_UNUSED)
{
	*(GThread **) data = g_thread_self ();
}

/* An effect that left its bus while one of its values still moved goes on the
 * game's thread, too. */
static void
test_ramp_freed_by_the_game (void)
{
	g_autoptr(LrgAudioMixer) mixer = lrg_audio_mixer_new (RATE, 2);
	LrgAudioEffectChain     *chain = lrg_audio_mixer_get_bus_chain (mixer, "master");
	LrgAudioEffect          *effect = LRG_AUDIO_EFFECT (lrg_low_pass_new (4000.0f));
	LrgMixerThread          *thread;
	GThread                 *freed_on = NULL;
	gfloat                   out[2 * 256];
	guint                    i;

	lrg_audio_effect_chain_add (chain, effect);
	g_assert_true (lrg_audio_mixer_ramp_effect_param (mixer, "master", 0, "cutoff", 900.0, 0.05));
	g_object_weak_ref (G_OBJECT (effect), note_thread, &freed_on);
	lrg_audio_effect_chain_remove (chain, effect);
	g_object_unref (effect);

	thread = _lrg_mixer_thread_new (mixer);
	for (i = 0; i < 60000u && lrg_audio_mixer_is_ramping (mixer); i++)
	{
		_lrg_mixer_thread_take (thread, out, 256);
		g_usleep (1000);
	}
	g_assert_false (lrg_audio_mixer_is_ramping (mixer));
	g_assert_null (freed_on);
	_lrg_audio_mixer_sweep (mixer);
	g_assert_true (freed_on == g_thread_self ());
	_lrg_mixer_thread_free (thread);
}

static gpointer
device (gpointer data)
{
	gpointer *both = data;
	gfloat    out[2 * 480];

	while (!g_atomic_int_get ((gint *) both[1]))
	{
		_lrg_mixer_thread_take (both[0], out, 480);
		g_usleep (200);
	}
	return NULL;
}

/* More sound than there is time for does not stop the game: it used to wait for
 * the mixer for as long as that was behind. */
static void
test_too_much (void)
{
	g_autoptr(LrgWaveData)   wave = noise (3000);
	g_autoptr(LrgAudioMixer) mixer = lrg_audio_mixer_new (RATE, 2);
	const guint              voices = g_getenv ("LRG_TEST_MEMCHECK") != NULL ? 20 : 400;
	LrgMixerThread          *thread;
	GThread                 *plays;
	gpointer                 both[2];
	gint                     ends = 0;
	gint64                   longest = 0;
	guint                    i;

	for (i = 0; i < voices; i++)
		(void) lrg_audio_mixer_play (mixer, wave, "master", 0.001, TRUE);
	thread = _lrg_mixer_thread_new (mixer);
	both[0] = thread;
	both[1] = &ends;
	/* it takes fifty times as much as there is */
	plays = g_thread_new ("device", device, both);
	g_usleep (20000);
	for (i = 0; i < 200; i++)
	{
		const gint64 began = g_get_monotonic_time ();

		g_assert_cmpuint (lrg_audio_mixer_get_voice_count (mixer), ==, voices);
		longest = MAX (longest, g_get_monotonic_time () - began);
	}
	g_atomic_int_set (&ends, 1);
	g_thread_join (plays);
	_lrg_mixer_thread_free (thread);
	g_test_message ("%.1f ms at most for a call", (gdouble) longest / 1000.0);
	g_assert_cmpint (longest, <, 250000);
}

/* The game does everything it can while it plays: what TSan and ASan look at. */
static void
test_all_at_once (void)
{
	g_autofree gchar        *path = g_test_build_filename (G_TEST_DIST, "..", "data", "hrtf", "ku100.rhrtf", NULL);
	g_autoptr(LrgHrtf)       head = lrg_hrtf_new_from_file (path, NULL);
	g_autoptr(LrgBinaural)   binaural = lrg_binaural_new (head, RATE, 1, NULL);
	g_autoptr(LrgWaveData)   wave = noise (3000);
	g_autoptr(LrgAudioMixer) mixer = lrg_audio_mixer_new (RATE, 2);
	g_autoptr(GRand)         rand = g_rand_new_with_seed (21);
	LrgMixerThread          *thread;
	GThread                 *plays;
	gpointer                 both[2];
	guint64                  ids[16] = { 0 };
	gint                     ends = 0;
	guint                    i;

	g_assert_nonnull (binaural);
	thread = _lrg_mixer_thread_new (mixer);
	both[0] = thread;
	both[1] = &ends;
	plays = g_thread_new ("device", device, both);
	for (i = 0; i < 4000; i++)
	{
		const guint  k = (guint) g_rand_int_range (rand, 0, 16);
		const gfloat at[3] = { (gfloat) g_rand_double_range (rand, -5, 5), (gfloat) g_rand_double_range (rand, -5, 5), (gfloat) g_rand_double_range (rand, -5, 5) };
		const gfloat up[3] = { 0.0f, 1.0f, 0.0f };
		const gfloat zero[3] = { 0.0f, 0.0f, 0.0f };

		switch (g_rand_int_range (rand, 0, 10))
		{
		case 0: ids[k] = lrg_audio_mixer_play (mixer, wave, "master", 0.1, k % 2 == 0); break;
		case 1: (void) lrg_audio_mixer_stop_voice (mixer, ids[k]); break;
		case 2: (void) lrg_audio_mixer_set_voice_place (mixer, ids[k], k % 5 == 0 ? NULL : at); break;
		case 3: lrg_audio_mixer_set_listener (mixer, zero, at, up); break;
		case 4: lrg_audio_mixer_set_binaural (mixer, k % 3 == 0 ? NULL : binaural); break;
		case 5: (void) lrg_audio_mixer_set_voice_gain (mixer, ids[k], 0.05, 0.01); break;
		case 6:
			{
				g_autofree gchar *name = g_strdup_printf ("bus%u", k);

				(void) lrg_audio_mixer_add_bus (mixer, name, "master");
			}
			break;
		case 7: _lrg_audio_mixer_sweep (mixer); break;
		case 8:
			lrg_audio_mixer_lock (mixer);
			lrg_audio_mixer_lock (mixer);
			(void) lrg_audio_mixer_get_voice_count (mixer);
			lrg_audio_mixer_unlock (mixer);
			lrg_audio_mixer_unlock (mixer);
			break;
		default: (void) lrg_audio_mixer_pause_voice (mixer, ids[k], k % 4 == 0); break;
		}
		if (i % 64 == 0)
			g_usleep (500);
	}
	g_atomic_int_set (&ends, 1);
	g_thread_join (plays);
	_lrg_mixer_thread_free (thread);
}

/* The manager without a device: it is only remembered. */
static void
test_manager (void)
{
	g_autoptr(LrgAudioManager) manager = g_object_new (LRG_TYPE_AUDIO_MANAGER, NULL);
	g_autoptr(LrgAudioMixer)   mixer = lrg_audio_mixer_new (RATE, 2);
	guint                      missed = 7;

	g_assert_false (lrg_audio_manager_get_mixer_thread (manager));
	lrg_audio_manager_set_mixer_thread (manager, TRUE);
	g_assert_true (lrg_audio_manager_get_mixer_thread (manager));
	lrg_audio_manager_set_mixer (manager, mixer);
	g_assert_cmpfloat (lrg_audio_manager_get_mixer_latency (manager, &missed), ==, 0.0);
	g_assert_cmpuint (missed, ==, 0);
	lrg_audio_manager_set_mixer_thread (manager, FALSE);
	g_assert_false (lrg_audio_manager_get_mixer_thread (manager));
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/mixer-thread/same", test_same);
	g_test_add_func ("/mixer-thread/ahead", test_ahead);
	g_test_add_func ("/mixer-thread/freed-by-the-game", test_freed_by_the_game);
	g_test_add_func ("/mixer-thread/ramp-freed-by-the-game", test_ramp_freed_by_the_game);
	g_test_add_func ("/mixer-thread/too-much", test_too_much);
	g_test_add_func ("/mixer-thread/all-at-once", test_all_at_once);
	g_test_add_func ("/mixer-thread/manager", test_manager);
	return g_test_run ();
}
