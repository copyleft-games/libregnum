/* test-hrtf-fitting.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgHrtfFitting against listeners who are reckoned: each has the ears of one head,
 * and points to where that head would hear what another one plays.
 */

#include <glib.h>
#include <math.h>
#include <string.h>
#include <libregnum.h>

#define N_BANDS (14u)          /* thirds of octaves from 800 Hz to 16 kHz */

/* What a head hears from every direction of the grid. */
typedef struct
{
	gchar  *name;
	guint   n;
	gfloat *to;                /* three for each */
	gfloat *heard;             /* 2 * N_BANDS decibels and the time between the ears */
} Listener;

#define FACTS (2u * N_BANDS + 1u)

static void
hear (LrgHrtf      *head,
      const gfloat *to,
      gfloat       *facts)
{
	gfloat left, right;
	guint  b;

	for (b = 0; b < N_BANDS; b++)
		lrg_hrtf_get_gain (head, to[0], to[1], to[2], 800.0f * powf (2.0f, (gfloat) b / 3.0f),
		                   &facts[2u * b], &facts[2u * b + 1u]);
	lrg_hrtf_sample (head, to[0], to[1], to[2], NULL, NULL, &left, &right);
	facts[2u * N_BANDS] = (left - right) * 1e6f / (gfloat) lrg_hrtf_get_rate (head);
}

static void
listener_init (Listener    *who,
               const gchar *name)
{
	g_autoptr(GError)  error = NULL;
	g_autoptr(LrgHrtf) head = lrg_hrtf_new_named (name, &error);
	guint              i;

	g_assert_no_error (error);
	who->name = g_strdup (name);
	who->n = lrg_hrtf_get_n_directions (head);
	who->to = g_new (gfloat, 3u * who->n);
	who->heard = g_new (gfloat, FACTS * who->n);
	for (i = 0; i < who->n; i++)
	{
		lrg_hrtf_get_direction (head, i, &who->to[3u * i], &who->to[3u * i + 1u], &who->to[3u * i + 2u]);
		hear (head, &who->to[3u * i], &who->heard[FACTS * i]);
	}
}

static void
listener_clear (Listener *who)
{
	g_free (who->name);
	g_free (who->to);
	g_free (who->heard);
}

/* Where @who hears what @plays has from @to: the direction that is most alike, when
 * an ear is off by 3 dB in a band and by 30 us. */
static void
point_at (const Listener *who,
          LrgHrtf        *plays,
          const gfloat   *to,
          GRand          *rand,
          gfloat         *out)
{
	gfloat  facts[FACTS];
	gdouble least = G_MAXDOUBLE;
	guint   i, k;

	hear (plays, to, facts);
	for (k = 0; k < FACTS; k++)
		facts[k] += (gfloat) ((k < 2u * N_BANDS ? 3.0 : 30.0)
		                      * (g_rand_double (rand) + g_rand_double (rand) + g_rand_double (rand) - 1.5) * 2.0);
	for (i = 0; i < who->n; i++)
	{
		const gfloat *known = &who->heard[FACTS * i];
		gdouble       off = 0.0;

		for (k = 0; k < FACTS; k++)
		{
			const gdouble d = (known[k] - facts[k]) / (k < 2u * N_BANDS ? 3.0 : 30.0);

			off += d * d;
		}
		if (off < least)
		{
			least = off;
			memcpy (out, &who->to[3u * i], 3u * sizeof (gfloat));
		}
	}
}

/* Who has the ears of one of the heads is given that head, at least nine times of ten. */
static void
test_finds (void)
{
	g_auto(GStrv)     names = lrg_hrtf_list_names ();
	const guint       n = g_strv_length (names);
	g_autofree gdouble *off = g_new0 (gdouble, n);
	LrgHrtf         **heads = g_new0 (LrgHrtf *, n);
	guint             right = 0;
	guint             total = 0;
	guint             longest = 0;
	guint             i, k;

	g_assert_cmpuint (n, ==, 6);
	for (i = 0; i < n; i++)
		heads[i] = lrg_hrtf_new_named (names[i], NULL);
	for (i = 0; i < n; i++)
	{
		Listener who;
		guint    seed;

		listener_init (&who, names[i]);
		for (seed = 0; seed < (g_test_perf () ? 50u : 5u); seed++)
		{
			g_autoptr(GError)         error = NULL;
			g_autoptr(LrgHrtfFitting) fitting = lrg_hrtf_fitting_new (NULL, 100 * i + seed, &error);
			g_autoptr(GRand)          rand = g_rand_new_with_seed (7 * i + seed);
			const gchar              *plays;
			gdouble                   certainty;
			gdouble                   angle, front_back, up_down;
			gfloat                    to[3], at[3];

			g_assert_no_error (error);
			while ((plays = lrg_hrtf_fitting_get_trial (fitting, to)) != NULL)
			{
				for (k = 0; strcmp (names[k], plays) != 0; k++)
					;
				point_at (&who, heads[k], to, rand, at);
				(void) lrg_hrtf_fitting_answer (fitting, at);
			}
			total++;
			longest = MAX (longest, lrg_hrtf_fitting_get_n_answers (fitting));
			(void) lrg_hrtf_fitting_get_score (fitting, names[i], &angle, &front_back, &up_down);
			if (strcmp (lrg_hrtf_fitting_get_best (fitting, &certainty), names[i]) == 0)
				right++;
			g_test_message ("%s, seed %u: %s, %.0f %% sure, after %u; with their own %.0f degrees, front and back %.0f %%, up and down %.0f %%",
			                names[i], seed, lrg_hrtf_fitting_get_best (fitting, NULL), 100.0 * certainty,
			                lrg_hrtf_fitting_get_n_answers (fitting), angle, 100.0 * front_back, 100.0 * up_down);
			g_assert_cmpfloat (certainty, >=, 0.5);
			g_assert_cmpfloat (certainty, <=, 1.0);
		}
		listener_clear (&who);
	}
	g_test_message ("%u of %u got their own head, after %u answers at most", right, total, longest);
	/* an ear that is this uncertain can be wrong about two heads that are much alike */
	g_assert_cmpuint (right * 10, >=, total * 9);
	g_assert_cmpuint (longest, <=, 90);
	for (i = 0; i < n; i++)
		g_object_unref (heads[i]);
	g_free (heads);
}

/* Who hears everything right with every head, or nothing with any: the first of the
 * list, and nobody claims to be sure.  All the answers that were announced are asked
 * for, and no more. */
static void
test_ties (void)
{
	guint kind;

	for (kind = 0; kind < 2; kind++)
	{
		g_autoptr(LrgHrtfFitting) fitting = lrg_hrtf_fitting_new (NULL, 3, NULL);
		guint                     left = lrg_hrtf_fitting_get_n_left (fitting);
		gdouble                   certainty, angle, front_back, up_down;
		gfloat                    to[3];

		g_assert_cmpuint (left, ==, 90);
		while (lrg_hrtf_fitting_get_trial (fitting, to) != NULL)
		{
			g_assert_cmpfloat_with_epsilon (to[0] * to[0] + to[1] * to[1] + to[2] * to[2], 1.0, 1e-5);
			g_assert_cmpuint (lrg_hrtf_fitting_get_n_left (fitting), ==, left);
			g_assert_true (lrg_hrtf_fitting_answer (fitting, kind == 0 ? to : NULL) == (left > 1));
			left--;
		}
		g_assert_cmpuint (left, ==, 0);
		g_assert_cmpuint (lrg_hrtf_fitting_get_n_left (fitting), ==, 0);
		g_assert_cmpuint (lrg_hrtf_fitting_get_n_answers (fitting), ==, 90);
		g_assert_cmpstr (lrg_hrtf_fitting_get_best (fitting, &certainty), ==, "ku100");
		g_assert_cmpfloat_with_epsilon (certainty, 0.5, 1e-9);
		g_assert_cmpuint (lrg_hrtf_fitting_get_score (fitting, "ku100", &angle, &front_back, &up_down), ==, 30);
		g_assert_cmpfloat_with_epsilon (angle, kind == 0 ? 0.0 : 90.0, 0.1);
		g_assert_cmpfloat (front_back, ==, kind == 0 ? 0.0 : 1.0);
		g_assert_cmpfloat (up_down, ==, kind == 0 ? 0.0 : 1.0);
		/* over: nothing is asked, played or taken any more */
		g_assert_false (lrg_hrtf_fitting_answer (fitting, to));
		g_assert_null (lrg_hrtf_fitting_render (fitting, 48000));
		g_assert_cmpuint (lrg_hrtf_fitting_get_n_answers (fitting), ==, 90);
		g_assert_cmpuint (lrg_hrtf_fitting_get_score (fitting, "nobody", NULL, NULL, NULL), ==, 0);
	}
}

/* A head that is much better ends it early, and a player can stop when they like. */
static void
test_early (void)
{
	const gchar *const        two[] = { "h10", "h19", NULL };
	g_autoptr(LrgHrtfFitting) fitting = lrg_hrtf_fitting_new (two, 5, NULL);
	const gchar              *plays;
	gdouble                   certainty, front_back, up_down, angle;
	gfloat                    to[3], mirrored[3];

	g_assert_cmpuint (lrg_hrtf_fitting_get_n_left (fitting), ==, 36);
	/* nobody answered: the first, and not sure */
	g_assert_cmpstr (lrg_hrtf_fitting_get_best (fitting, &certainty), ==, "h10");
	g_assert_cmpfloat (certainty, ==, 0.5);
	while ((plays = lrg_hrtf_fitting_get_trial (fitting, to)) != NULL)
	{
		mirrored[0] = 5.0f * to[0];
		mirrored[1] = 5.0f * to[1];
		mirrored[2] = -5.0f * to[2];
		(void) lrg_hrtf_fitting_answer (fitting, strcmp (plays, "h19") == 0 ? to : mirrored);
		if (lrg_hrtf_fitting_get_n_answers (fitting) == 9)
			g_assert_cmpstr (lrg_hrtf_fitting_get_best (fitting, NULL), ==, "h19");
	}
	g_assert_cmpuint (lrg_hrtf_fitting_get_n_answers (fitting), ==, 12);
	g_assert_cmpstr (lrg_hrtf_fitting_get_best (fitting, &certainty), ==, "h19");
	g_assert_cmpfloat (certainty, >, 0.97);
	g_assert_cmpuint (lrg_hrtf_fitting_get_score (fitting, "h10", &angle, &front_back, &up_down), ==, 6);
	g_assert_cmpfloat (front_back, ==, 1.0);
	g_assert_cmpfloat (up_down, ==, 0.0);
	g_assert_cmpfloat (angle, >, 60.0);
}

static gfloat *
samples_of (LrgWaveData *wave,
            guint       *n)
{
	gsize size = 0;

	*n = lrg_wave_data_get_frame_count (wave) * lrg_wave_data_get_channels (wave);
	return lrg_wave_data_get_samples (wave, &size);
}

/* The same seed asks and plays the same; what is played can be heard again, is as loud
 * with every head and comes from its side. */
static void
test_sound (void)
{
	g_autoptr(LrgHrtfFitting) a = lrg_hrtf_fitting_new (NULL, 12, NULL);
	g_autoptr(LrgHrtfFitting) b = lrg_hrtf_fitting_new (NULL, 12, NULL);
	g_autoptr(LrgHrtfFitting) c = lrg_hrtf_fitting_new (NULL, 13, NULL);
	g_autofree gfloat        *before = NULL;
	gboolean                  other = FALSE;
	guint                     sides = 0;
	guint                     i, k;

	for (i = 0; i < 24; i++)
	{
		const guint            rate = i % 5 == 4 ? 44100 : 48000;
		g_autoptr(LrgWaveData) first = lrg_hrtf_fitting_render (a, rate);
		g_autoptr(LrgWaveData) again = lrg_hrtf_fitting_render (a, rate);
		g_autoptr(LrgWaveData) twin = lrg_hrtf_fitting_render (b, rate);
		g_autofree gfloat     *x = NULL;
		g_autofree gfloat     *y = NULL;
		g_autofree gfloat     *z = NULL;
		guint                  n, m;
		gdouble                side[2] = { 0.0, 0.0 };
		gfloat                 to[3], to_b[3], to_c[3];

		g_assert_cmpstr (lrg_hrtf_fitting_get_trial (a, to), ==, lrg_hrtf_fitting_get_trial (b, to_b));
		g_assert_cmpmem (to, sizeof to, to_b, sizeof to_b);
		if (strcmp (lrg_hrtf_fitting_get_trial (a, NULL), lrg_hrtf_fitting_get_trial (c, to_c)) != 0
		    || memcmp (to, to_c, sizeof to) != 0)
			other = TRUE;
		x = samples_of (first, &n);
		y = samples_of (again, &m);
		g_assert_cmpmem (x, n * sizeof (gfloat), y, m * sizeof (gfloat));
		z = samples_of (twin, &m);
		g_assert_cmpmem (x, n * sizeof (gfloat), z, m * sizeof (gfloat));
		g_assert_cmpuint (lrg_wave_data_get_sample_rate (first), ==, rate);
		g_assert_cmpfloat_with_epsilon ((gdouble) n / 2.0 / rate, 1.0, 0.02);
		for (k = 0; k < n; k++)
			side[k % 2] += (gdouble) x[k] * x[k];
		g_assert_cmpfloat_with_epsilon (10.0 * log10 ((side[0] + side[1]) / n / (0.06 * 0.06)), 0.0, 0.1);
		if (fabsf (to[0]) > 0.4f)
		{
			g_assert_cmpfloat ((side[1] - side[0]) * to[0], >, 0.0);
			sides++;
		}
		/* other noise each time */
		if (before != NULL)
			g_assert_cmpint (memcmp (before, x, 4096), !=, 0);
		g_free (before);
		before = g_steal_pointer (&x);
		(void) lrg_hrtf_fitting_answer (a, to);
		(void) lrg_hrtf_fitting_answer (b, to);
		(void) lrg_hrtf_fitting_answer (c, to);
	}
	g_assert_true (other);
	g_assert_cmpuint (sides, >, 0);
}

static void
test_refused (void)
{
	const gchar *const one[] = { "h10", NULL };
	const gchar *const twice[] = { "h10", "h11", "h10", NULL };
	const gchar *const missing[] = { "h10", "nobody", NULL };
	g_autofree gchar  *path = g_build_filename (g_getenv ("LRG_HRTF_PATH"), "h13.rhrtf", NULL);
	const gchar       *files[] = { "h10", path, NULL };
	g_autoptr(LrgHrtfFitting) fitting = NULL;
	g_autoptr(GError)  error = NULL;

	g_assert_null (lrg_hrtf_fitting_new (one, 0, &error));
	g_assert_error (error, LRG_HRTF_ERROR, LRG_HRTF_ERROR_INVALID);
	g_clear_error (&error);
	g_assert_null (lrg_hrtf_fitting_new (twice, 0, &error));
	g_assert_error (error, LRG_HRTF_ERROR, LRG_HRTF_ERROR_INVALID);
	g_clear_error (&error);
	g_assert_null (lrg_hrtf_fitting_new (missing, 0, &error));
	g_assert_error (error, LRG_HRTF_ERROR, LRG_HRTF_ERROR_NOT_FOUND);
	g_clear_error (&error);
	g_assert_null (lrg_hrtf_fitting_new (missing, 0, NULL));

	/* a file of one's own is called by its path */
	fitting = lrg_hrtf_fitting_new (files, 0, &error);
	g_assert_no_error (error);
	g_assert_cmpuint (lrg_hrtf_fitting_get_score (fitting, path, NULL, NULL, NULL), ==, 0);
	/* no direction at all, and one that is none, are "cannot say" */
	{
		const gfloat nothing[3] = { 0.0f, 0.0f, 0.0f };
		const gfloat odd[3] = { NAN, 0.0f, 1.0f };
		const gchar *head = lrg_hrtf_fitting_get_trial (fitting, NULL);
		gdouble      angle = 0.0;

		g_assert_true (lrg_hrtf_fitting_answer (fitting, nothing));
		g_assert_cmpuint (lrg_hrtf_fitting_get_score (fitting, head, &angle, NULL, NULL), ==, 1);
		g_assert_cmpfloat (angle, ==, 90.0);
		g_assert_true (lrg_hrtf_fitting_answer (fitting, odd));
		g_assert_cmpuint (lrg_hrtf_fitting_get_n_answers (fitting), ==, 2);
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
	g_test_add_func ("/hrtf-fitting/finds", test_finds);
	g_test_add_func ("/hrtf-fitting/ties", test_ties);
	g_test_add_func ("/hrtf-fitting/early", test_early);
	g_test_add_func ("/hrtf-fitting/sound", test_sound);
	g_test_add_func ("/hrtf-fitting/refused", test_refused);
	return g_test_run ();
}
