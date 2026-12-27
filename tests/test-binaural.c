/* test-binaural.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Sound for headphones, against what the head itself says: a click goes in, and
 * the spectrum of what comes out is compared with the response and the delay that
 * LrgHrtf gives for that direction, by a plain sum.
 */

#include <glib.h>
#include <math.h>
#include <string.h>
#if defined (__GLIBC__)
#include <malloc.h>
#endif
#include <libregnum.h>

#include "audio/lrg-binaural-private.h"

#define RATE  (48000u)
#define BLOCK (LRG_BINAURAL_BLOCK)
#define LONG  (4 * BLOCK)

static LrgHrtf *
head_of (const gchar *file)
{
	g_autoptr(GError)  error = NULL;
	g_autofree gchar  *path = g_test_build_filename (G_TEST_DIST, "..", "data", "hrtf", file, NULL);
	LrgHrtf           *head = lrg_hrtf_new_from_file (path, &error);

	g_assert_no_error (error);
	return head;
}

static LrgHrtf *
ku100 (void)
{
	return head_of ("ku100.rhrtf");
}

static LrgBinaural *
make (LrgHrtf *head,
      guint    n)
{
	g_autoptr(GError) error = NULL;
	LrgBinaural      *self = lrg_binaural_new (head, RATE, n, &error);

	g_assert_no_error (error);
	return self;
}

/* Directions spread evenly. */
static void
spread (guint   i,
        guint   n,
        gfloat *d)
{
	const gdouble y = 1.0 - 2.0 * (i + 0.5) / n;
	const gdouble a = i * 2.399963229728653;

	d[0] = (gfloat) (sqrt (1.0 - y * y) * cos (a));
	d[1] = (gfloat) y;
	d[2] = (gfloat) (sqrt (1.0 - y * y) * sin (a));
}

/* A click from @d, by a filter of its own or by the field. */
static void
click (LrgBinaural  *self,
       gboolean      own,
       const gfloat *d,
       gfloat       *out)
{
	gfloat x[BLOCK] = { 0 };
	guint  b;

	lrg_binaural_clear (self);
	memset (out, 0, 2 * LONG * sizeof (gfloat));
	x[0] = 1.0f;
	if (own)
		lrg_binaural_add (self, 0, x, d);
	else
		lrg_binaural_add_around (self, x, d, d);
	for (b = 0; b < LONG / BLOCK; b++)
		(void) lrg_binaural_render (self, out + 2 * b * BLOCK);
}

/* One value of a spectrum. */
static void
value_of (const gfloat *x,
          guint         n,
          guint         stride,
          gdouble       f,
          gdouble      *re,
          gdouble      *im)
{
	guint i;

	*re = *im = 0.0;
	for (i = 0; i < n; i++)
	{
		*re += x[i * stride] * cos (2.0 * G_PI * f * i / RATE);
		*im -= x[i * stride] * sin (2.0 * G_PI * f * i / RATE);
	}
}

static gdouble
level_of (gdouble re,
          gdouble im)
{
	return 10.0 * log10 (re * re + im * im + 1e-12);
}

/* What the head says about a direction, as late as @self is. */
static void
wanted (LrgBinaural  *self,
        LrgHrtf      *head,
        const gfloat *d,
        guint         ear,
        gdouble       f,
        gdouble      *re,
        gdouble      *im)
{
	gfloat  response[2][LRG_HRTF_TAPS];
	gfloat  late[2];
	gdouble a, b, turn;

	lrg_hrtf_sample (head, d[0], d[1], d[2], response[0], response[1], &late[0], &late[1]);
	value_of (response[ear], LRG_HRTF_TAPS, 1, f, &a, &b);
	turn = -2.0 * G_PI * f / RATE * (late[ear] + lrg_binaural_get_delay (self));
	*re = a * cos (turn) - b * sin (turn);
	*im = a * sin (turn) + b * cos (turn);
}

static void
test_basics (void)
{
	g_autoptr(LrgHrtf)     head = ku100 ();
	g_autoptr(LrgBinaural) self = make (head, 3);
	g_autoptr(LrgHrtf)     again = lrg_binaural_get_head (self);

	g_assert_true (again == head);
	g_assert_cmpuint (lrg_binaural_get_rate (self), ==, RATE);
	g_assert_cmpuint (lrg_binaural_get_n_sources (self), ==, 3);
	g_assert_cmpuint (lrg_binaural_get_delay (self), ==, 28);
}

/* A filter of its own: the head's response to within a hundredth to 16 kHz, in
 * level and phase, at both ears, from all sides. */
static void
test_own (void)
{
	g_autoptr(LrgHrtf)     head = ku100 ();
	g_autoptr(LrgBinaural) self = make (head, 1);
	static const gdouble   tones[] = { 60, 250, 1000, 3000, 6000, 9000, 12000, 16000 };
	gfloat                 out[2 * LONG];
	gdouble                worst = 0.0;
	guint                  i, k, ear;

	for (i = 0; i < 100; i++)
	{
		gfloat d[3];

		spread (i, 100, d);
		click (self, TRUE, d, out);
		for (ear = 0; ear < 2; ear++)
			for (k = 0; k < G_N_ELEMENTS (tones); k++)
			{
				gdouble re, im, to_re, to_im;

				value_of (out + ear, LONG, 2, tones[k], &re, &im);
				wanted (self, head, d, ear, tones[k], &to_re, &to_im);
				worst = MAX (worst, hypot (re - to_re, im - to_im) / MAX (hypot (to_re, to_im), 0.05));
			}
	}
	g_test_message ("furthest from the head: %.4f of its size", worst);
	g_assert_cmpfloat (worst, <, 0.01);
}

/* The field: below 1 kHz as good as a filter of its own; above only the level, and
 * that on average over all directions. */
static void
test_field (void)
{
	g_autoptr(LrgHrtf)     head = ku100 ();
	g_autoptr(LrgBinaural) self = make (head, 1);
	static const gdouble   tones[] = { 100, 250, 500, 1000, 2000, 4000, 8000, 12000, 16000 };
	gdouble                apart[G_N_ELEMENTS (tones)] = { 0 };
	gdouble                level[G_N_ELEMENTS (tones)] = { 0 };
	gdouble                power[G_N_ELEMENTS (tones)][2] = { { 0 } };
	gfloat                 out[2 * LONG];
	guint                  i, k, ear;

	for (i = 0; i < 200; i++)
	{
		gfloat d[3];

		spread (i, 200, d);
		click (self, FALSE, d, out);
		for (ear = 0; ear < 2; ear++)
			for (k = 0; k < G_N_ELEMENTS (tones); k++)
			{
				gdouble re, im, to_re, to_im;

				value_of (out + ear, LONG, 2, tones[k], &re, &im);
				wanted (self, head, d, ear, tones[k], &to_re, &to_im);
				apart[k] += ((re - to_re) * (re - to_re) + (im - to_im) * (im - to_im)) / 400.0;
				level[k] += fabs (level_of (re, im) - level_of (to_re, to_im)) / 400.0;
				power[k][0] += re * re + im * im;
				power[k][1] += to_re * to_re + to_im * to_im;
			}
	}
	for (k = 0; k < G_N_ELEMENTS (tones); k++)
		g_test_message ("%5.0f Hz: %.3f apart, level %.2f dB apart on average, all together %+.2f dB", tones[k],
		                sqrt (apart[k] / (power[k][1] / 400.0)), level[k], 10.0 * log10 (power[k][0] / power[k][1]));
	for (k = 0; k < 4; k++)
		g_assert_cmpfloat (sqrt (apart[k] / (power[k][1] / 400.0)), <, 0.1);
	for (k = 0; k < G_N_ELEMENTS (tones); k++)
		g_assert_cmpfloat (fabs (10.0 * log10 (power[k][0] / power[k][1])), <, 3.0);
}

/* A turned head hears what one that is not does when the world is turned. */
static void
test_turned (void)
{
	g_autoptr(LrgHrtf)     head = ku100 ();
	g_autoptr(LrgBinaural) still = make (head, 1);
	g_autoptr(LrgBinaural) turned = make (head, 1);
	gfloat                 a[2 * LONG];
	gfloat                 b[2 * LONG];
	guint                  i, k, own;

	for (i = 0; i < 40; i++)
	{
		gfloat  forward[3], up[3], right[3], d[3], here[3];
		gdouble length = 0.0, along = 0.0;

		spread (i, 40, forward);
		spread ((i * 7 + 3) % 40, 40, up);
		spread ((i * 11 + 5) % 40, 40, d);
		for (k = 0; k < 3; k++)
			along += forward[k] * up[k];
		for (k = 0; k < 3; k++)
			up[k] -= (gfloat) along * forward[k];
		for (k = 0; k < 3; k++)
			length += up[k] * up[k];
		if (length < 0.01)
			continue;
		for (k = 0; k < 3; k++)
			up[k] /= (gfloat) sqrt (length);
		right[0] = forward[1] * up[2] - forward[2] * up[1];
		right[1] = forward[2] * up[0] - forward[0] * up[2];
		right[2] = forward[0] * up[1] - forward[1] * up[0];
		here[0] = here[1] = here[2] = 0.0f;
		for (k = 0; k < 3; k++)
		{
			here[0] += right[k] * d[k];
			here[1] += up[k] * d[k];
			here[2] -= forward[k] * d[k];
		}
		lrg_binaural_turn (turned, forward, up);
		/* the turn takes a block */
		memset (a, 0, sizeof a);
		(void) lrg_binaural_render (turned, a);
		for (own = 0; own < 2; own++)
		{
			gdouble apart = 0.0, size = 0.0;

			click (turned, own == 1, d, a);
			click (still, own == 1, here, b);
			for (k = 0; k < 2 * LONG; k++)
			{
				apart += (a[k] - b[k]) * (a[k] - b[k]);
				size += b[k] * b[k];
			}
			g_assert_cmpfloat (sqrt (apart / size), <, 1e-3);
		}
	}
}

/* What is no direction leaves the head as it is. */
static void
test_turned_nowhere (void)
{
	static const gfloat    none[3] = { 0.0f, 0.0f, 0.0f };
	static const gfloat    ahead[3] = { 0.0f, 0.0f, -1.0f };
	static const gfloat    up[3] = { 0.0f, 1.0f, 0.0f };
	const gfloat           broken[3] = { NAN, 0.0f, -1.0f };
	const gfloat           endless[3] = { 0.0f, INFINITY, 0.0f };
	static const gfloat    d[3] = { 1.0f, 0.5f, 0.2f };
	g_autoptr(LrgHrtf)     head = ku100 ();
	g_autoptr(LrgBinaural) self = make (head, 1);
	gfloat                 a[2 * LONG];
	gfloat                 b[2 * LONG];

	click (self, TRUE, d, a);
	lrg_binaural_turn (self, none, up);
	lrg_binaural_turn (self, ahead, none);
	lrg_binaural_turn (self, ahead, ahead);
	lrg_binaural_turn (self, broken, up);
	lrg_binaural_turn (self, ahead, endless);
	click (self, TRUE, d, b);
	g_assert_cmpmem (a, sizeof a, b, sizeof b);
	/* sounds from nowhere are not heard as noise either */
	click (self, TRUE, none, a);
	click (self, FALSE, broken, b);
	g_assert_true (isfinite (a[100]) && isfinite (b[100]));
}

/* The largest second difference of a tone, against its own. */
static gdouble
roughest (const gfloat *out,
          guint         n,
          gdouble       f)
{
	const gdouble own = pow (2.0 * G_PI * f / RATE, 2.0);
	gdouble       worst = 0.0, peak = 0.0;
	guint         i;

	for (i = 0; i < 2 * n; i++)
		peak = MAX (peak, fabs (out[i]));
	for (i = 4; i < 2 * n; i++)
		worst = MAX (worst, fabs (out[i] - 2.0 * out[i - 2] + out[i - 4]));
	return worst / (own * peak);
}

/* 500 Hz while the head turns three times a second, and while it gets another
 * head: a click would be a kink, far steeper than the tone. */
static void
test_no_clicks (void)
{
	static const gfloat    up[3] = { 0.0f, 1.0f, 0.0f };
	static const gfloat    d[3] = { 1.0f, 0.3f, -0.5f };
	const guint            n = 100;
	g_autoptr(LrgHrtf)     head = ku100 ();
	g_autoptr(LrgHrtf)     other = head_of ("h19.rhrtf");
	g_autofree gfloat     *out = g_new (gfloat, 2 * n * BLOCK);
	guint                  way, b, i;

	for (way = 0; way < 4; way++)
	{
		g_autoptr(LrgBinaural) self = make (head, 1);
		gdouble                rough;

		memset (out, 0, 2 * n * BLOCK * sizeof (gfloat));
		for (b = 0; b < n; b++)
		{
			const gdouble a = 2.0 * G_PI * 3.0 * b * BLOCK / RATE;
			const gfloat  forward[3] = { (gfloat) sin (a), 0.0f, (gfloat) -cos (a) };
			gfloat        x[BLOCK];

			for (i = 0; i < BLOCK; i++)
				x[i] = (gfloat) sin (2.0 * G_PI * 500.0 * (b * BLOCK + i) / RATE);
			if (way < 2)
				lrg_binaural_turn (self, forward, up);
			else if (b % 20 == 10)
				lrg_binaural_set_head (self, b % 40 == 10 ? other : head);
			if (way & 1)
				lrg_binaural_add (self, 0, x, d);
			else
				lrg_binaural_add_around (self, x, d, d);
			g_assert_true (lrg_binaural_render (self, out + 2 * b * BLOCK));
		}
		rough = roughest (out + 8 * BLOCK, n - 4, 500.0);
		g_test_message ("way %u: %.2f times the tone's own", way, rough);
		g_assert_cmpfloat (rough, <, 2.0);
	}
}

/* Another head is another sound, and just the one a new renderer would make. */
static void
test_another_head (void)
{
	static const gfloat    d[3] = { 0.7f, 0.6f, -0.3f };
	g_autoptr(LrgHrtf)     head = ku100 ();
	g_autoptr(LrgHrtf)     other = head_of ("h14.rhrtf");
	g_autoptr(LrgBinaural) self = make (head, 1);
	g_autoptr(LrgBinaural) fresh = make (other, 1);
	g_autoptr(LrgHrtf)     now = NULL;
	gfloat                 a[2 * LONG];
	gfloat                 b[2 * LONG];
	guint                  own, i;

	/* often, and faster than it is rendered: nothing leaks and the last one counts */
	for (i = 0; i < 5; i++)
		lrg_binaural_set_head (self, i % 2 == 0 ? other : head);
	now = lrg_binaural_get_head (self);
	g_assert_true (now == other);
	memset (a, 0, sizeof a);
	(void) lrg_binaural_render (self, a);
	for (own = 0; own < 2; own++)
	{
		click (self, own == 1, d, a);
		click (fresh, own == 1, d, b);
		g_assert_cmpmem (a, sizeof a, b, sizeof b);
	}
}

/* Rings out, then costs nothing and adds nothing. */
static void
test_silence (void)
{
	static const gfloat    d[3] = { 1.0f, 0.0f, 0.0f };
	g_autoptr(LrgHrtf)     head = ku100 ();
	g_autoptr(LrgBinaural) self = make (head, 2);
	gfloat                 x[BLOCK] = { 0 };
	gfloat                 out[2 * BLOCK] = { 0 };
	guint                  b, i;

	g_assert_false (lrg_binaural_render (self, out));
	lrg_binaural_add (self, 1, x, d);
	lrg_binaural_add_around (self, x, d, d);
	g_assert_false (lrg_binaural_render (self, out));
	g_assert_true (lrg_binaural_is_idle (self, 1));
	x[BLOCK - 1] = 1.0f;
	lrg_binaural_add (self, 1, x, d);
	lrg_binaural_add_around (self, x, d, d);
	g_assert_false (lrg_binaural_is_idle (self, 1));
	g_assert_true (lrg_binaural_is_idle (self, 0));
	for (b = 0; b < 100 && lrg_binaural_render (self, out); b++)
		;
	g_assert_cmpuint (b, >, 1);
	g_assert_cmpuint (b, <, 10);
	g_assert_true (lrg_binaural_is_idle (self, 1));
	memset (out, 0, sizeof out);
	g_assert_false (lrg_binaural_render (self, out));
	for (i = 0; i < 2 * BLOCK; i++)
		g_assert_true (out[i] == 0.0f);
}

/* It adds to what is there. */
static void
test_adds (void)
{
	static const gfloat    d[3] = { -1.0f, 0.0f, 0.4f };
	g_autoptr(LrgHrtf)     head = ku100 ();
	g_autoptr(LrgBinaural) self = make (head, 1);
	gfloat                 x[BLOCK];
	gfloat                 a[2 * BLOCK] = { 0 };
	gfloat                 b[2 * BLOCK];
	guint                  i;

	for (i = 0; i < BLOCK; i++)
		x[i] = i % 32 < 16 ? 0.5f : -0.5f;
	for (i = 0; i < 2 * BLOCK; i++)
		b[i] = 1.0f;
	lrg_binaural_add (self, 0, x, d);
	(void) lrg_binaural_render (self, a);
	lrg_binaural_clear (self);
	lrg_binaural_add (self, 0, x, d);
	(void) lrg_binaural_render (self, b);
	for (i = 0; i < 2 * BLOCK; i++)
		g_assert_cmpfloat_with_epsilon (b[i], a[i] + 1.0f, 1e-5f);
}

/* Any rate a mixer has: the time from ear to ear stays the same in seconds. */
static void
test_rates (void)
{
	static const guint  rates[] = { 8000, 22050, 44100, 48000, 96000, 192000 };
	static const gfloat d[3] = { 1.0f, 0.0f, 0.0f };
	g_autoptr(LrgHrtf)  head = ku100 ();
	guint               i, own;

	for (i = 0; i < G_N_ELEMENTS (rates); i++)
	{
		g_autoptr(GError)      error = NULL;
		g_autoptr(LrgBinaural) self = lrg_binaural_new (head, rates[i], 1, &error);

		g_assert_no_error (error);
		for (own = 0; own < 2; own++)
		{
			gfloat  out[2 * LONG];
			gdouble re, im, phase[2], late, f = 400.0 * RATE / rates[i];
			guint   ear;

			click (self, own == 1, d, out);
			for (ear = 0; ear < 2; ear++)
			{
				value_of (out + ear, LONG, 2, f, &re, &im);
				phase[ear] = atan2 (im, re);
				g_assert_cmpfloat (hypot (re, im), >, 0.3);
				g_assert_cmpfloat (hypot (re, im), <, 3.0);
			}
			late = remainder (phase[1] - phase[0], 2.0 * G_PI) / (2.0 * G_PI * 400.0) * 1e6;
			g_test_message ("%u Hz, %s: %.0f us", rates[i], own ? "own" : "field", late);
			/* measured: 878 us */
			g_assert_cmpfloat_with_epsilon (late, 878.0, 88.0);
		}
	}
}

typedef struct
{
	LrgBinaural *self;
	gint         stop;
} Turner;

static gpointer
keep_turning (gpointer data)
{
	Turner             *turner = data;
	static const gfloat up[3] = { 0.0f, 1.0f, 0.0f };
	guint               i;

	for (i = 0; !g_atomic_int_get (&turner->stop); i++)
	{
		const gfloat forward[3] = { sinf (0.01f * (gfloat) i), 0.0f, cosf (0.01f * (gfloat) i) };

		lrg_binaural_turn (turner->self, forward, up);
	}
	return NULL;
}

/* Another thread turns the head as fast as it can: every block is of a head that
 * was held somehow, so no louder than any other. */
static void
test_threads (void)
{
	static const gfloat    d[3] = { 1.0f, 0.0f, 0.0f };
	g_autoptr(LrgHrtf)     head = ku100 ();
	g_autoptr(LrgBinaural) self = make (head, 1);
	Turner                 turner = { self, 0 };
	GThread               *thread = g_thread_new ("turner", keep_turning, &turner);
	gfloat                 x[BLOCK];
	guint                  b, i;

	for (b = 0; b < 2000; b++)
	{
		gfloat out[2 * BLOCK] = { 0 };

		for (i = 0; i < BLOCK; i++)
			x[i] = (gfloat) sin (2.0 * G_PI * 375.0 * i / RATE);
		lrg_binaural_add (self, 0, x, d);
		lrg_binaural_add_around (self, x, d, d);
		(void) lrg_binaural_render (self, out);
		for (i = 0; i < 2 * BLOCK; i++)
			g_assert_cmpfloat (fabsf (out[i]), <, 8.0f);
	}
	g_atomic_int_set (&turner.stop, 1);
	g_thread_join (thread);
}

typedef struct
{
	LrgBinaural *self;
	gint         stop;
	gint         rounds;
} Player;

static gpointer
keep_playing (gpointer data)
{
	Player             *player = data;
	static const gfloat d[3] = { 1.0f, 0.0f, 0.0f };
	gfloat              x[BLOCK] = { 1.0f };

	while (!g_atomic_int_get (&player->stop))
	{
		gfloat out[2 * BLOCK] = { 0 };

		lrg_binaural_add (player->self, 0, x, d);
		lrg_binaural_add_around (player->self, x, d, d);
		(void) lrg_binaural_render (player->self, out);
		g_atomic_int_inc (&player->rounds);
	}
	return NULL;
}

/* A head that is set while the one before it comes to sound is heard, too: it
 * used to wait until yet another was set. */
static void
test_last_head (void)
{
	static const gfloat    d[3] = { 0.7f, 0.6f, -0.3f };
	g_autoptr(LrgHrtf)     usual = ku100 ();
	g_autoptr(LrgHrtf)     other = head_of ("h14.rhrtf");
	g_autoptr(LrgBinaural) self = make (usual, 1);
	g_autoptr(LrgBinaural) one = make (usual, 1);
	g_autoptr(LrgBinaural) two = make (other, 1);
	Player                 player = { self, 0, 0 };
	GThread               *thread = g_thread_new ("player", keep_playing, &player);
	const guint            rounds = g_getenv ("LRG_TEST_MEMCHECK") != NULL ? 200 : 4000;
	gfloat                 a[2 * LONG];
	gfloat                 b[2 * LONG];
	guint                  i;

	for (i = 0; i < rounds; i++)
	{
		gint then;

		_lrg_binaural_take_head (self, one);
		/* just when it is taken */
		while (!_lrg_binaural_is_settled (self))
			;
		_lrg_binaural_take_head (self, two);
		then = g_atomic_int_get (&player.rounds);
		while (g_atomic_int_get (&player.rounds) < then + 4)
			g_thread_yield ();
		g_assert_true (_lrg_binaural_is_settled (self));
	}
	g_atomic_int_set (&player.stop, 1);
	g_thread_join (thread);
	click (self, TRUE, d, a);
	click (two, TRUE, d, b);
	g_assert_cmpmem (a, sizeof a, b, sizeof b);
}

/* The audio thread neither takes memory nor gives any back. */
static void
test_no_memory (void)
{
#if defined (__GLIBC__) && !defined (__SANITIZE_ADDRESS__)
	static const gfloat    d[3] = { 1.0f, 0.2f, 0.0f };
	static const gfloat    up[3] = { 0.0f, 1.0f, 0.0f };
	g_autoptr(LrgHrtf)     head = ku100 ();
	g_autoptr(LrgHrtf)     other = head_of ("h10.rhrtf");
	g_autoptr(LrgBinaural) self = make (head, 4);
	gfloat                 out[2 * BLOCK] = { 0 };
	gfloat                 x[BLOCK];
	struct mallinfo2       before, after;
	guint                  b, i;

	for (i = 0; i < BLOCK; i++)
		x[i] = i % 64 < 32 ? 1.0f : -1.0f;
	lrg_binaural_set_head (self, other);
	before = mallinfo2 ();
	for (b = 0; b < 50; b++)
	{
		const gfloat forward[3] = { sinf (0.1f * (gfloat) b), 0.0f, -cosf (0.1f * (gfloat) b) };

		lrg_binaural_turn (self, forward, up);
		for (i = 0; i < 4 && b < 40; i++)
			lrg_binaural_add (self, i, x, d);
		lrg_binaural_add_around (self, x, d, forward);
		(void) lrg_binaural_render (self, out);
	}
	lrg_binaural_clear (self);
	after = mallinfo2 ();
	g_assert_cmpuint (before.uordblks, ==, after.uordblks);
	g_assert_cmpuint (before.fordblks, ==, after.fordblks);
#else
	g_test_skip ("this C library does not say");
#endif
}

static void
test_no_head (void)
{
	g_autoptr(GError)      error = NULL;
	g_autoptr(LrgBinaural) self = NULL;
	g_autoptr(LrgHrtf)     named = NULL;
	g_autofree gchar      *folder = g_test_build_filename (G_TEST_DIST, "..", "data", "hrtf", NULL);

	/* with none given it is ku100, or a clear answer that there is none */
	g_setenv ("LRG_HRTF_PATH", folder, TRUE);
	self = lrg_binaural_new (NULL, RATE, 0, &error);
	g_unsetenv ("LRG_HRTF_PATH");
	g_assert_no_error (error);
	named = lrg_binaural_get_head (self);
	g_assert_cmpstr (lrg_hrtf_get_name (named), ==, "ku100");
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/binaural/basics", test_basics);
	g_test_add_func ("/binaural/own", test_own);
	g_test_add_func ("/binaural/field", test_field);
	g_test_add_func ("/binaural/turned", test_turned);
	g_test_add_func ("/binaural/turned-nowhere", test_turned_nowhere);
	g_test_add_func ("/binaural/no-clicks", test_no_clicks);
	g_test_add_func ("/binaural/another-head", test_another_head);
	g_test_add_func ("/binaural/silence", test_silence);
	g_test_add_func ("/binaural/adds", test_adds);
	g_test_add_func ("/binaural/rates", test_rates);
	g_test_add_func ("/binaural/threads", test_threads);
	g_test_add_func ("/binaural/last-head", test_last_head);
	g_test_add_func ("/binaural/no-memory", test_no_memory);
	g_test_add_func ("/binaural/default-head", test_no_head);
	return g_test_run ();
}
