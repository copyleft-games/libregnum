/* test-hrtf.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Measured heads: made from responses that were reckoned here, so that what has
 * to come out is known.
 */

#include <glib.h>
#include <glib/gstdio.h>
#include <math.h>
#include <string.h>
#include <libregnum.h>

#define N_SAMPLES (256u)
#define RATE      (48000.0)
#define EAR       (0.0875)         /* metres from the middle of the head */
#define SOUND     (343.0)
#define START     (40.0)           /* samples before anything arrives */

/* ==========================================================================
 * A head that is reckoned: a ball, with a notch that climbs with the elevation
 * ========================================================================== */

/* Seconds by which the ear at @side (-1 left, 1 right) hears it later than the
 * middle of the head would: Woodworth's formula. */
static gdouble
arrival (const gdouble *d,
         gdouble        side)
{
	const gdouble c = CLAMP (side * d[0], -1.0, 1.0);

	return c >= 0.0 ? -EAR / SOUND * c : EAR / SOUND * asin (-c);
}

/* Decibels from the side where the ear is to the other: 6 at 4 kHz and above */
static gdouble
shade (const gdouble *d,
       gdouble        side)
{
	return 0.5 * (1.0 + side * d[0]);
}

static void
direction_of (gdouble  azimuth,
              gdouble  elevation,
              gdouble *d)
{
	const gdouble a = azimuth * G_PI / 180.0;
	const gdouble e = elevation * G_PI / 180.0;

	d[0] = cos (e) * sin (a);
	d[1] = sin (e);
	d[2] = -cos (e) * cos (a);
}

/* A windowed sinc @late samples on, and through one pole when it is shaded. */
static void
respond (const gdouble *d,
         gdouble        side,
         gdouble        rate,
         gfloat        *out)
{
	const gdouble late = START + arrival (d, side) * rate;
	const gdouble open = shade (d, side);
	const gdouble pole = exp (-2.0 * G_PI * (1500.0 + 14000.0 * open) / rate);
	gdouble       was = 0.0;
	guint         i;

	for (i = 0; i < N_SAMPLES; i++)
	{
		const gdouble t = i - late;
		const gdouble window = fabs (t) < 32.0 ? 0.5 + 0.5 * cos (G_PI * t / 32.0) : 0.0;
		const gdouble x = (fabs (t) < 1e-9 ? 1.0 : sin (G_PI * t) / (G_PI * t)) * window;

		was = (1.0 - pole) * x + pole * was;
		out[i] = (gfloat) was;
	}
}

typedef struct
{
	guint   n;
	gfloat *directions;
	gfloat *responses;
} Lab;

/* Every @step degrees, as such rooms do. */
static Lab *
lab_new (gdouble step,
         gdouble rate,
         gdouble lowest)
{
	Lab    *lab = g_new0 (Lab, 1);
	GArray *all = g_array_new (FALSE, FALSE, 3u * sizeof (gdouble));
	gdouble a, e;
	guint   i;

	for (e = lowest; e <= 90.001; e += step)
		for (a = 0.0; a < 359.999; a += step)
		{
			gdouble d[3];

			direction_of (a, e, d);
			if (fabs (e) < 89.999 || a == 0.0)
				g_array_append_val (all, d);
		}
	lab->n = all->len;
	lab->directions = g_new (gfloat, 3u * lab->n);
	lab->responses = g_new (gfloat, 2u * lab->n * N_SAMPLES);
	for (i = 0; i < lab->n; i++)
	{
		const gdouble *d = (const gdouble *) (gpointer) (all->data + i * 3u * sizeof (gdouble));
		guint          k;

		for (k = 0; k < 3u; k++)
			lab->directions[3u * i + k] = (gfloat) (1.2 * d[k]);
		respond (d, -1.0, rate, lab->responses + 2u * i * N_SAMPLES);
		respond (d, 1.0, rate, lab->responses + (2u * i + 1u) * N_SAMPLES);
	}
	g_array_unref (all);
	return lab;
}

static void
lab_free (Lab *lab)
{
	g_free (lab->directions);
	g_free (lab->responses);
	g_free (lab);
}

G_DEFINE_AUTOPTR_CLEANUP_FUNC (Lab, lab_free)

static LrgHrtf *
make_head (gdouble step,
           gdouble rate)
{
	g_autoptr(Lab)    lab = lab_new (step, rate, -90.0);
	g_autoptr(GError) error = NULL;
	LrgHrtf          *head;

	head = lrg_hrtf_new_from_measurements ("ball", rate, lab->n, lab->directions, N_SAMPLES, lab->responses, NULL, LRG_HRTF_TAPS, &error);
	g_assert_no_error (error);
	return head;
}

/* Seconds from ear to ear. */
static gdouble
between (LrgHrtf *head,
         gdouble  x,
         gdouble  y,
         gdouble  z)
{
	gfloat left = 0.0f, right = 0.0f;

	lrg_hrtf_sample (head, (gfloat) x, (gfloat) y, (gfloat) z, NULL, NULL, &left, &right);
	return (left - right) / (gdouble) lrg_hrtf_get_rate (head);
}

static void
random_direction (GRand   *rand,
                  gdouble *d)
{
	gdouble length;

	do
	{
		d[0] = g_rand_double_range (rand, -1.0, 1.0);
		d[1] = g_rand_double_range (rand, -1.0, 1.0);
		d[2] = g_rand_double_range (rand, -1.0, 1.0);
		length = sqrt (d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
	} while (length > 1.0 || length < 0.1);
	d[0] /= length;
	d[1] /= length;
	d[2] /= length;
}

/* ==========================================================================
 * Cases
 * ========================================================================== */

static void
test_basics (void)
{
	g_autoptr(LrgHrtf) head = make_head (10.0, RATE);
	guint              i;

	g_assert_cmpstr (lrg_hrtf_get_name (head), ==, "ball");
	lrg_hrtf_set_name (head, "round one");
	g_assert_cmpstr (lrg_hrtf_get_name (head), ==, "round one");
	g_assert_cmpstr (lrg_hrtf_get_origin (head), ==, "");
	lrg_hrtf_set_origin (head, "reckoned, AGPL");
	g_assert_cmpstr (lrg_hrtf_get_origin (head), ==, "reckoned, AGPL");
	lrg_hrtf_set_origin (head, NULL);
	g_assert_cmpstr (lrg_hrtf_get_origin (head), ==, "");

	/* no text is longer than a file may hold, and it ends between two letters */
	{
		g_autofree gchar  *longer = g_strnfill (70000, 'n');
		g_autoptr(GBytes)  bytes = NULL;
		g_autoptr(LrgHrtf) again = NULL;
		g_autoptr(GError)  error = NULL;

		memcpy (longer + 1023, "\303\244", 2);
		lrg_hrtf_set_name (head, longer);
		lrg_hrtf_set_origin (head, longer);
		g_assert_cmpuint (strlen (lrg_hrtf_get_name (head)), ==, 1023);
		g_assert_cmpuint (strlen (lrg_hrtf_get_origin (head)), ==, 65536);
		bytes = lrg_hrtf_to_bytes (head);
		again = lrg_hrtf_new_from_bytes (bytes, &error);
		g_assert_no_error (error);
		g_assert_cmpstr (lrg_hrtf_get_name (again), ==, lrg_hrtf_get_name (head));
		lrg_hrtf_set_name (head, "round one");
	}
	g_assert_cmpuint (lrg_hrtf_get_rate (head), ==, LRG_HRTF_RATE);
	g_assert_cmpuint (lrg_hrtf_get_n_taps (head), ==, LRG_HRTF_TAPS);
	g_assert_cmpuint (lrg_hrtf_get_n_directions (head), ==, 812);
	for (i = 0; i < 812u; i++)
	{
		gfloat x, y, z;

		lrg_hrtf_get_direction (head, i, &x, &y, &z);
		g_assert_cmpfloat_with_epsilon (x * x + y * y + z * z, 1.0f, 1e-6f);
	}
}

/* The times come out as they went in, to 10 microseconds, which is about what a
 * person can hear.  Straight beside an ear the formula has a point like that of a
 * cone, which no grid can follow: there it may miss by what the formula changes
 * from one direction of the grid to the next, 31 microseconds. */
static void
test_time (void)
{
	g_autoptr(LrgHrtf) head = make_head (5.0, RATE);
	g_autoptr(GRand)   rand = g_rand_new_with_seed (1);
	gdouble            worst = 0.0, worst_beside = 0.0;
	guint              i;

	for (i = 0; i < 2000u; i++)
	{
		gdouble d[3], wanted, error;

		random_direction (rand, d);
		wanted = arrival (d, -1.0) - arrival (d, 1.0);
		error = fabs (between (head, d[0], d[1], d[2]) - wanted);
		if (fabs (d[0]) > cos (10.0 * G_PI / 180.0))
			worst_beside = MAX (worst_beside, error);
		else
			worst = MAX (worst, error);
	}
	g_test_message ("worst: %.2f microseconds, beside an ear %.2f", worst * 1e6, worst_beside * 1e6);
	g_assert_cmpfloat (worst, <, 10e-6);
	g_assert_cmpfloat (worst_beside, <, 7.05 * G_PI / 180.0 * EAR / SOUND);
}

/* How loud the far ear is beside the near one stays what was put in; what is the
 * same from everywhere is taken out, so only the difference can be compared. */
static void
test_level (void)
{
	g_autoptr(LrgHrtf) head = make_head (5.0, RATE);
	static const gdouble frequencies[] = { 1000.0, 2000.0, 5000.0, 10000.0 };
	g_autoptr(GRand)   rand = g_rand_new_with_seed (2);
	gdouble            worst = 0.0;
	guint              i, k;

	for (i = 0; i < 500u; i++)
		for (k = 0; k < G_N_ELEMENTS (frequencies); k++)
		{
			gdouble d[3], wanted = 0.0;
			gfloat  left, right;
			gint    side;

			random_direction (rand, d);
			for (side = -1; side <= 1; side += 2)
			{
				const gdouble pole = exp (-2.0 * G_PI * (1500.0 + 14000.0 * shade (d, side)) / RATE);
				const gdouble w = 2.0 * G_PI * frequencies[k] / RATE;

				wanted += side * 10.0 * log10 ((1.0 - pole) * (1.0 - pole) / (1.0 - 2.0 * pole * cos (w) + pole * pole));
			}
			lrg_hrtf_get_gain (head, (gfloat) d[0], (gfloat) d[1], (gfloat) d[2], (gfloat) frequencies[k], &left, &right);
			worst = MAX (worst, fabs (right - left - wanted));
		}
	g_test_message ("worst: %.2f dB", worst);
	/* a person hears a difference of about 1 dB */
	g_assert_cmpfloat (worst, <, 1.0);
}

/* At a direction of the grid it is the response of the grid, however long the
 * vector is; halfway to a neighbour it is half of each. */
static void
test_between (void)
{
	g_autoptr(LrgHrtf) head = make_head (10.0, RATE);
	gfloat             a[LRG_HRTF_TAPS], b[LRG_HRTF_TAPS], c[LRG_HRTF_TAPS];
	guint              i, k;

	for (i = 0; i < lrg_hrtf_get_n_directions (head); i += 7u)
	{
		gfloat x, y, z, near[3] = { 0 }, best = -2.0f, late[3];
		guint  j;

		lrg_hrtf_get_direction (head, i, &x, &y, &z);
		lrg_hrtf_sample (head, x, y, z, a, NULL, &late[0], NULL);
		lrg_hrtf_sample (head, 1000.0f * x, 1000.0f * y, 1000.0f * z, b, NULL, &late[1], NULL);
		for (k = 0; k < LRG_HRTF_TAPS; k++)
			g_assert_cmpfloat_with_epsilon (a[k], b[k], 1e-5f);
		g_assert_cmpfloat_with_epsilon (late[0], late[1], 1e-3f);
		for (j = 0; j < lrg_hrtf_get_n_directions (head); j++)
		{
			gfloat u, v, w;

			lrg_hrtf_get_direction (head, j, &u, &v, &w);
			if (j != i && u * x + v * y + w * z > best)
			{
				best = u * x + v * y + w * z;
				near[0] = u;
				near[1] = v;
				near[2] = w;
			}
		}
		lrg_hrtf_sample (head, near[0], near[1], near[2], b, NULL, &late[1], NULL);
		lrg_hrtf_sample (head, 0.5f * (x + near[0]), 0.5f * (y + near[1]), 0.5f * (z + near[2]), c, NULL, &late[2], NULL);
		/* half to within 4 %: the edges of the faces are not quite straight on the sphere */
		g_assert_cmpfloat_with_epsilon (late[2], 0.5f * (late[0] + late[1]), 0.04f * fabsf (late[0] - late[1]) + 1e-3f);
		for (k = 0; k < LRG_HRTF_TAPS; k++)
			g_assert_cmpfloat_with_epsilon (c[k], 0.5f * (a[k] + b[k]), 0.04f * fabsf (a[k] - b[k]) + 1e-5f);
	}
}

/* No jump on the way around the head, over the poles and across the back. */
static void
test_continuous (void)
{
	g_autoptr(LrgHrtf) head = make_head (10.0, RATE);
	guint              ring, i, k;

	for (ring = 0; ring < 3u; ring++)
	{
		gfloat was[LRG_HRTF_TAPS] = { 0 }, was_late = 0.0f;

		for (i = 0; i <= 36000u; i++)
		{
			const gdouble angle = i * G_PI / 18000.0;
			const gfloat  s = (gfloat) sin (angle), c = (gfloat) cos (angle);
			gfloat        now[LRG_HRTF_TAPS], late;

			lrg_hrtf_sample (head, ring == 0 ? s : 0.0f, ring == 0 ? 0.0f : ring == 1 ? s : c, ring == 2 ? s : -c, now, NULL, &late, NULL);
			if (i > 0)
			{
				/* a hundredth of a degree: no more than 0.1 of the 12 samples from ear to ear */
				g_assert_cmpfloat_with_epsilon (late, was_late, 0.02f);
				for (k = 0; k < LRG_HRTF_TAPS; k++)
					g_assert_cmpfloat_with_epsilon (now[k], was[k], 0.005f);
			}
			memcpy (was, now, sizeof was);
			was_late = late;
		}
	}
}

/* No direction, or one that is no number, is the front. */
static void
test_nowhere (void)
{
	g_autoptr(LrgHrtf) head = make_head (10.0, RATE);
	gfloat             front[LRG_HRTF_TAPS], other[LRG_HRTF_TAPS];

	lrg_hrtf_sample (head, 0.0f, 0.0f, -1.0f, front, NULL, NULL, NULL);
	lrg_hrtf_sample (head, 0.0f, 0.0f, 0.0f, other, NULL, NULL, NULL);
	g_assert_cmpmem (front, sizeof front, other, sizeof other);
	lrg_hrtf_sample (head, NAN, 0.0f, 1.0f, other, NULL, NULL, NULL);
	g_assert_true (isfinite (other[0]));
	lrg_hrtf_sample (head, INFINITY, 0.0f, 1.0f, other, NULL, NULL, NULL);
	g_assert_cmpmem (front, sizeof front, other, sizeof other);
	lrg_hrtf_sample (head, 1e-30f, 0.0f, 0.0f, front, NULL, NULL, NULL);
	lrg_hrtf_sample (head, 1.0f, 0.0f, 0.0f, other, NULL, NULL, NULL);
	g_assert_cmpmem (front, sizeof front, other, sizeof other);
}

/* The ball is the same on both sides. */
static void
test_mirror (void)
{
	g_autoptr(LrgHrtf) head = make_head (5.0, RATE);
	g_autoptr(GRand)   rand = g_rand_new_with_seed (3);
	guint              i;

	for (i = 0; i < 300u; i++)
	{
		gdouble d[3];
		gfloat  l, r, l2, r2;

		random_direction (rand, d);
		g_assert_cmpfloat_with_epsilon (between (head, d[0], d[1], d[2]), -between (head, -d[0], d[1], d[2]), 3e-6);
		lrg_hrtf_get_gain (head, (gfloat) d[0], (gfloat) d[1], (gfloat) d[2], 3000.0f, &l, &r);
		lrg_hrtf_get_gain (head, (gfloat) -d[0], (gfloat) d[1], (gfloat) d[2], 3000.0f, &l2, &r2);
		g_assert_cmpfloat_with_epsilon (l, r2, 0.3f);
		g_assert_cmpfloat_with_epsilon (r, l2, 0.3f);
	}
}

/* What all directions have in common goes: a loudspeaker that is weak in the
 * bass and an echo in the microphone change nothing. */
static void
test_colour (void)
{
	g_autoptr(Lab)     lab = lab_new (10.0, RATE, -90.0);
	g_autoptr(LrgHrtf) plain = make_head (10.0, RATE);
	g_autoptr(LrgHrtf) coloured = NULL;
	guint              i, k;
	gfloat             f;

	for (i = 0; i < 2u * lab->n; i++)
	{
		gfloat *r = lab->responses + i * N_SAMPLES;

		for (k = N_SAMPLES - 1u; k > 0; k--)
			r[k] = 3.0f * (r[k] - 0.5f * r[k - 1u]);
		r[0] *= 3.0f;
	}
	coloured = lrg_hrtf_new_from_measurements ("ball", RATE, lab->n, lab->directions, N_SAMPLES, lab->responses, NULL, LRG_HRTF_TAPS, NULL);
	g_assert_nonnull (coloured);
	for (f = 250.0f; f < 16000.0f; f *= 1.26f)
		for (i = 0; i < 812u; i += 29u)
		{
			gfloat x, y, z, a, b;

			lrg_hrtf_get_direction (plain, i, &x, &y, &z);
			lrg_hrtf_get_gain (plain, x, y, z, f, &a, NULL);
			lrg_hrtf_get_gain (coloured, x, y, z, f, &b, NULL);
			g_assert_cmpfloat_with_epsilon (a, b, 0.5f);
		}
}

/* Responses of 44100 and 96000 samples a second make the same head. */
static void
test_rates (void)
{
	g_autoptr(LrgHrtf)   head = make_head (10.0, RATE);
	static const gdouble rates[] = { 44100.0, 96000.0 };
	g_autoptr(GRand)     rand = g_rand_new_with_seed (4);
	guint                k, i;

	for (k = 0; k < 2u; k++)
	{
		g_autoptr(LrgHrtf) other = make_head (10.0, rates[k]);

		g_assert_cmpuint (lrg_hrtf_get_rate (other), ==, LRG_HRTF_RATE);
		for (i = 0; i < 200u; i++)
		{
			gdouble d[3];
			gfloat  a, b;

			random_direction (rand, d);
			g_assert_cmpfloat_with_epsilon (between (head, d[0], d[1], d[2]), between (other, d[0], d[1], d[2]), 5e-6);
			lrg_hrtf_get_gain (head, (gfloat) d[0], (gfloat) d[1], (gfloat) d[2], 5000.0f, &a, NULL);
			lrg_hrtf_get_gain (other, (gfloat) d[0], (gfloat) d[1], (gfloat) d[2], 5000.0f, &b, NULL);
			g_assert_cmpfloat_with_epsilon (a, b, 1.0f);
		}
	}
}

/* And a head can be had for sound of any rate. */
static void
test_resampled (void)
{
	g_autoptr(LrgHrtf)  head = make_head (10.0, RATE);
	static const guint  rates[] = { 8000, 22050, 44100, 96000, 192000 };
	g_autoptr(LrgHrtf)  same = lrg_hrtf_resampled (head, 48000);
	g_autoptr(GRand)    rand = g_rand_new_with_seed (5);
	guint               k, i;

	g_assert_true (same == head);
	for (k = 0; k < G_N_ELEMENTS (rates); k++)
	{
		g_autoptr(LrgHrtf) other = lrg_hrtf_resampled (head, rates[k]);

		g_assert_cmpuint (lrg_hrtf_get_rate (other), ==, rates[k]);
		g_assert_cmpstr (lrg_hrtf_get_name (other), ==, "ball");
		for (i = 0; i < 200u; i++)
		{
			gdouble d[3];
			gfloat  a, b;

			random_direction (rand, d);
			g_assert_cmpfloat_with_epsilon (between (head, d[0], d[1], d[2]), between (other, d[0], d[1], d[2]), 1e-7);
			lrg_hrtf_get_gain (head, (gfloat) d[0], (gfloat) d[1], (gfloat) d[2], 2000.0f, &a, NULL);
			lrg_hrtf_get_gain (other, (gfloat) d[0], (gfloat) d[1], (gfloat) d[2], 2000.0f, &b, NULL);
			g_assert_cmpfloat_with_epsilon (a, b, 1.0f);
		}
	}
}

/* Nothing below the horizon, as in many rooms: still a whole head. */
static void
test_hole (void)
{
	g_autoptr(Lab)     lab = lab_new (10.0, RATE, -30.0);
	g_autoptr(LrgHrtf) head = NULL;
	g_autoptr(GError)  error = NULL;
	gfloat             a, b;

	head = lrg_hrtf_new_from_measurements ("ball", RATE, lab->n, lab->directions, N_SAMPLES, lab->responses, NULL, LRG_HRTF_TAPS, &error);
	g_assert_no_error (error);
	lrg_hrtf_get_gain (head, 0.0f, -1.0f, 0.0f, 3000.0f, &a, &b);
	g_assert_cmpfloat (fabsf (a), <, 12.0f);
	g_assert_cmpfloat (fabsf (a - b), <, 6.0f);
	g_assert_cmpfloat (fabs (between (head, 0.0, -1.0, 0.0)), <, 700e-6);
}

/* Delays that are told beside the responses count like those in them. */
static void
test_told_delays (void)
{
	g_autoptr(Lab)     lab = lab_new (10.0, RATE, -90.0);
	g_autofree gfloat *delays = g_new0 (gfloat, 2u * lab->n);
	g_autoptr(LrgHrtf) plain = make_head (10.0, RATE);
	g_autoptr(LrgHrtf) told = NULL;
	guint              i;

	for (i = 0; i < lab->n; i++)
		delays[2u * i] = 7.0f;
	told = lrg_hrtf_new_from_measurements ("ball", RATE, lab->n, lab->directions, N_SAMPLES, lab->responses, delays, LRG_HRTF_TAPS, NULL);
	g_assert_nonnull (told);
	g_assert_cmpfloat_with_epsilon (between (told, 0.3, 0.2, -1.0), between (plain, 0.3, 0.2, -1.0) + 7.0 / RATE, 1e-7);
}

/* ==========================================================================
 * Files
 * ========================================================================== */

static void
test_round_trip (void)
{
	g_autoptr(LrgHrtf) head = make_head (10.0, RATE);
	g_autoptr(LrgHrtf) back = NULL;
	g_autoptr(GBytes)  first = NULL;
	g_autoptr(GBytes)  second = NULL;
	g_autoptr(GError)  error = NULL;
	g_autofree gchar  *dir = g_dir_make_tmp ("lrg-hrtf-XXXXXX", NULL);
	g_autofree gchar  *path = g_build_filename (dir, "ball.rhrtf", NULL);
	g_autofree gchar  *nowhere = g_build_filename (dir, "no", "ball.rhrtf", NULL);
	guint              i, k;

	lrg_hrtf_set_origin (head, "Überall gemessen");
	g_assert_true (lrg_hrtf_save (head, path, &error));
	g_assert_no_error (error);
	back = lrg_hrtf_new_from_file (path, &error);
	g_assert_no_error (error);
	g_assert_cmpstr (lrg_hrtf_get_name (back), ==, "ball");
	g_assert_cmpstr (lrg_hrtf_get_origin (back), ==, "Überall gemessen");
	for (i = 0; i < 812u; i++)
	{
		gfloat x, y, z, a[LRG_HRTF_TAPS], b[LRG_HRTF_TAPS], most = 0.0f, la, lb;

		lrg_hrtf_get_direction (head, i, &x, &y, &z);
		lrg_hrtf_sample (head, x, y, z, a, NULL, &la, NULL);
		lrg_hrtf_sample (back, x, y, z, b, NULL, &lb, NULL);
		g_assert_cmpfloat (la, ==, lb);
		for (k = 0; k < LRG_HRTF_TAPS; k++)
			most = MAX (most, fabsf (a[k]));
		for (k = 0; k < LRG_HRTF_TAPS; k++)
			g_assert_cmpfloat_with_epsilon (a[k], b[k], most / 32767.0f);
	}
	/* once rounded, it stays */
	first = lrg_hrtf_to_bytes (back);
	g_clear_object (&back);
	back = lrg_hrtf_new_from_bytes (first, &error);
	g_assert_no_error (error);
	second = lrg_hrtf_to_bytes (back);
	g_assert_true (g_bytes_equal (first, second));

	g_assert_false (lrg_hrtf_save (head, nowhere, &error));
	g_assert_error (error, G_FILE_ERROR, G_FILE_ERROR_NOENT);
	g_clear_error (&error);
	g_assert_null (lrg_hrtf_new_from_file (nowhere, &error));
	g_assert_error (error, G_FILE_ERROR, G_FILE_ERROR_NOENT);
	g_unlink (path);
	g_rmdir (dir);
}

static void
refuse (const guint8 *data,
        gsize         size,
        gint          code)
{
	g_autoptr(GBytes)  bytes = g_bytes_new (data, size);
	g_autoptr(GError)  error = NULL;
	g_autoptr(LrgHrtf) head = lrg_hrtf_new_from_bytes (bytes, &error);

	g_assert_null (head);
	g_assert_error (error, LRG_HRTF_ERROR, code);
}

/* The checksum over a file that was changed on purpose. */
static void
sign (guint8 *data,
      gsize   size)
{
	g_autoptr(GChecksum) sum = g_checksum_new (G_CHECKSUM_SHA256);
	gsize                length = 32;

	g_checksum_update (sum, data, (gssize) (size - 32u));
	g_checksum_get_digest (sum, data + size - 32u, &length);
}

static void
test_damaged (void)
{
	static const struct { gsize at; guint32 value; gint code; } fields[] = {
		{ 4, 2, LRG_HRTF_ERROR_UNSUPPORTED },   { 4, 0, LRG_HRTF_ERROR_UNSUPPORTED },
		{ 8, 0, LRG_HRTF_ERROR_DAMAGED },       { 8, 7999, LRG_HRTF_ERROR_DAMAGED },  { 8, 4000000000u, LRG_HRTF_ERROR_DAMAGED },
		{ 12, 0, LRG_HRTF_ERROR_DAMAGED },      { 12, 129, LRG_HRTF_ERROR_DAMAGED },  { 12, 513, LRG_HRTF_ERROR_DAMAGED },
		{ 16, 0, LRG_HRTF_ERROR_DAMAGED },      { 16, 8, LRG_HRTF_ERROR_DAMAGED },    { 16, 65536, LRG_HRTF_ERROR_DAMAGED },
		{ 20, 811, LRG_HRTF_ERROR_DAMAGED },    { 20, 0xffffffffu, LRG_HRTF_ERROR_DAMAGED },
		{ 24, 0xffffffffu, LRG_HRTF_ERROR_DAMAGED }, { 24, 5, LRG_HRTF_ERROR_DAMAGED },
		{ 32, 0xffffffffu, LRG_HRTF_ERROR_DAMAGED },
		/* the first delay and the first scale: not a number, and too much */
		{ 36, 0x7fc00000u, LRG_HRTF_ERROR_DAMAGED }, { 36, 0x4f000000u, LRG_HRTF_ERROR_DAMAGED },
		{ 40, 0x7f800000u, LRG_HRTF_ERROR_DAMAGED }, { 40, 0xbf800000u, LRG_HRTF_ERROR_DAMAGED }
	};
	g_autoptr(LrgHrtf) head = make_head (10.0, RATE);
	g_autoptr(GBytes)  bytes = lrg_hrtf_to_bytes (head);
	g_autoptr(GRand)   rand = g_rand_new_with_seed (6);
	g_autofree guint8 *copy = NULL;
	const guint8      *data;
	gsize              size;
	guint              i;

	data = (const guint8 *) g_bytes_get_data (bytes, &size);
	copy = g_memdup2 (data, size);
	/* cut off: all short lengths, and some of the others */
	for (i = 0; i < 600u; i++)
		refuse (data, i, LRG_HRTF_ERROR_DAMAGED);
	for (i = 0; i < 60u; i++)
		refuse (data, (gsize) g_rand_int_range (rand, 600, (gint32) size), LRG_HRTF_ERROR_DAMAGED);
	/* any bit, and the checksum tells */
	for (i = 0; i < 200u; i++)
	{
		const gsize at = (gsize) g_rand_int_range (rand, 8, (gint32) size);

		copy[at] ^= (guint8) (1u << g_rand_int_range (rand, 0, 8));
		refuse (copy, size, LRG_HRTF_ERROR_DAMAGED);
		copy[at] = data[at];
	}
	/* wrong on purpose, with the right checksum */
	for (i = 0; i < G_N_ELEMENTS (fields); i++)
	{
		const guint32 value = GUINT32_TO_LE (fields[i].value);

		g_test_message ("field %u", i);
		memcpy (copy + fields[i].at, &value, 4);
		sign (copy, size);
		refuse (copy, size, fields[i].code);
		memcpy (copy, data, size);
	}
	/* a name that is no text */
	copy[28] = 0xff;
	sign (copy, size);
	refuse (copy, size, LRG_HRTF_ERROR_DAMAGED);
	refuse ((const guint8 *) "RIFF and so on", 14, LRG_HRTF_ERROR_DAMAGED);
	refuse ((const guint8 *) "", 0, LRG_HRTF_ERROR_DAMAGED);
}

/* Measurements that make no head. */
static void
test_invalid (void)
{
	g_autoptr(Lab)    lab = lab_new (20.0, RATE, -90.0);
	g_autofree gfloat *delays = g_new0 (gfloat, 2u * lab->n);
	guint             kind;

	for (kind = 0; kind < 11u; kind++)
	{
		g_autoptr(GError)  error = NULL;
		g_autoptr(LrgHrtf) head = NULL;
		g_autofree gfloat *directions = g_memdup2 (lab->directions, 3u * lab->n * sizeof (gfloat));
		g_autofree gfloat *responses = g_memdup2 (lab->responses, 2u * lab->n * N_SAMPLES * sizeof (gfloat));
		gdouble            rate = RATE;
		guint              n = lab->n, n_samples = N_SAMPLES;

		delays[3] = 0.0f;
		switch (kind)
		{
		case 0: n = 15; break;
		case 1: n = 0; break;
		case 2: n_samples = 15; break;
		case 3: rate = 0.0; break;
		case 4: rate = NAN; break;
		case 5: directions[4] = NAN; break;
		case 6: responses[1000] = INFINITY; break;
		case 7: delays[3] = NAN; break;
		case 8: memset (directions + 30, 0, 3u * sizeof (gfloat)); break;
		case 9: memset (responses + 2u * 5u * N_SAMPLES, 0, N_SAMPLES * sizeof (gfloat)); break;
		default: delays[3] = 4000.0f; break;
		}
		g_test_message ("kind %u", kind);
		head = lrg_hrtf_new_from_measurements ("no", rate, n, directions, n_samples, responses, delays, LRG_HRTF_TAPS, &error);
		g_assert_null (head);
		g_assert_error (error, LRG_HRTF_ERROR, LRG_HRTF_ERROR_INVALID);
	}
}

/* Heads by name: what the user has goes before what is installed, and no name
 * leads out of the folders. */
static void
test_named (void)
{
	static const gchar *const bad[] = { "", ".", "..", "../ball", "a/ball", "a\\ball", "C:ball", "nobody" };
	g_autoptr(LrgHrtf) head = make_head (10.0, RATE);
	g_autoptr(LrgHrtf) found = NULL;
	g_autoptr(GError)  error = NULL;
	g_autofree gchar  *one = g_dir_make_tmp ("lrg-hrtf-XXXXXX", NULL);
	g_autofree gchar  *two = g_dir_make_tmp ("lrg-hrtf-XXXXXX", NULL);
	g_autofree gchar  *both = g_strconcat (one, G_SEARCHPATH_SEPARATOR_S, two, NULL);
	g_autofree gchar  *a = g_build_filename (one, "ball.rhrtf", NULL);
	g_autofree gchar  *b = g_build_filename (two, "ball.rhrtf", NULL);
	g_autofree gchar  *c = g_build_filename (two, "another.rhrtf", NULL);
	g_autofree gchar  *d = g_build_filename (two, "notes.txt", NULL);
	g_auto(GStrv)      names = NULL;
	guint              i;

	lrg_hrtf_set_origin (head, "first");
	g_assert_true (lrg_hrtf_save (head, a, NULL));
	lrg_hrtf_set_origin (head, "second");
	g_assert_true (lrg_hrtf_save (head, b, NULL));
	g_assert_true (lrg_hrtf_save (head, c, NULL));
	g_assert_true (g_file_set_contents (d, "x", 1, NULL));
	g_setenv ("LRG_HRTF_PATH", both, TRUE);
	found = lrg_hrtf_new_named ("ball", &error);
	g_assert_no_error (error);
	g_assert_cmpstr (lrg_hrtf_get_origin (found), ==, "first");
	names = lrg_hrtf_list_names ();
	g_assert_true (g_strv_contains ((const gchar * const *) names, "ball"));
	g_assert_true (g_strv_contains ((const gchar * const *) names, "another"));
	g_assert_false (g_strv_contains ((const gchar * const *) names, "notes"));
	for (i = 1; names[i] != NULL; i++)
		g_assert_cmpstr (names[i - 1u], <, names[i]);
	for (i = 0; i < G_N_ELEMENTS (bad); i++)
	{
		g_assert_null (lrg_hrtf_new_named (bad[i], &error));
		g_assert_error (error, LRG_HRTF_ERROR, LRG_HRTF_ERROR_NOT_FOUND);
		g_clear_error (&error);
	}
	/* one that is there and damaged is told, not skipped */
	g_assert_true (g_file_set_contents (a, "LRHR", 4, NULL));
	g_assert_null (lrg_hrtf_new_named ("ball", &error));
	g_assert_error (error, LRG_HRTF_ERROR, LRG_HRTF_ERROR_DAMAGED);
	g_assert_nonnull (strstr (error->message, "ball.rhrtf"));
	g_unsetenv ("LRG_HRTF_PATH");
	g_unlink (a);
	g_unlink (b);
	g_unlink (c);
	g_unlink (d);
	g_rmdir (one);
	g_rmdir (two);
}

/* The heads that come with the engine: each is there under its name, says where
 * it is from, and has two ears that sit where ears do. */
static void
test_shipped (void)
{
	static const gchar *const names[] = { "h10", "h11", "h13", "h14", "h19", "ku100" };
	g_auto(GStrv)             found = NULL;
	g_autofree gchar         *folder = g_test_build_filename (G_TEST_DIST, "..", "data", "hrtf", NULL);
	guint                     i;

	g_setenv ("LRG_HRTF_PATH", folder, TRUE);
	found = lrg_hrtf_list_names ();
	for (i = 0; i < G_N_ELEMENTS (names); i++)
	{
		g_autoptr(GError)  error = NULL;
		g_autoptr(LrgHrtf) head = lrg_hrtf_new_named (names[i], &error);
		gfloat             left, right, l, r;
		gdouble            wide;

		g_assert_no_error (error);
		g_assert_true (g_strv_contains ((const gchar *const *) found, names[i]));
		g_assert_cmpstr (lrg_hrtf_get_name (head), ==, names[i]);
		g_assert_nonnull (strstr (lrg_hrtf_get_origin (head), "Apache-2.0"));
		g_assert_cmpuint (lrg_hrtf_get_rate (head), ==, LRG_HRTF_RATE);
		g_assert_cmpuint (lrg_hrtf_get_n_taps (head), ==, LRG_HRTF_TAPS);
		/* from the right the right ear is first, and louder; heads are 12.5 to 20 cm wide */
		lrg_hrtf_sample (head, 1.0f, 0.0f, 0.0f, NULL, NULL, &left, &right);
		wide = (left - right) * 1e6 / LRG_HRTF_RATE;
		g_assert_cmpfloat (wide, >, 450.0);
		g_assert_cmpfloat (wide, <, 850.0);
		lrg_hrtf_get_gain (head, 1.0f, 0.0f, 0.0f, 5000.0f, &l, &r);
		g_assert_cmpfloat (r, >, l + 8.0f);
	}
	g_unsetenv ("LRG_HRTF_PATH");
}

/* The time from ear to ear of low tones, response and delay together, against what
 * the measurement itself says: D1 of SADIE II, from the right at 1.2 m. */
static void
test_low_tones (void)
{
	static const gdouble tones[] = { 200.0, 300.0, 400.0 };
	static const gdouble measured[] = { 894.0, 899.0, 885.0 };      /* us */
	g_autoptr(GError)    error = NULL;
	g_autofree gchar    *path = g_test_build_filename (G_TEST_DIST, "..", "data", "hrtf", "ku100.rhrtf", NULL);
	g_autoptr(LrgHrtf)   head = lrg_hrtf_new_from_file (path, &error);
	gfloat               response[2][LRG_HRTF_TAPS];
	gfloat               late[2];
	guint                i, k, ear;

	g_assert_no_error (error);
	lrg_hrtf_sample (head, -1.0f, 0.0f, 0.0f, response[0], response[1], &late[0], &late[1]);
	for (i = 0; i < G_N_ELEMENTS (tones); i++)
	{
		const gdouble w = 2.0 * G_PI * tones[i] / LRG_HRTF_RATE;
		gdouble       phase[2], time;

		for (ear = 0; ear < 2; ear++)
		{
			gdouble re = 0.0, im = 0.0;

			for (k = 0; k < LRG_HRTF_TAPS; k++)
			{
				re += response[ear][k] * cos (w * (k + late[ear]));
				im -= response[ear][k] * sin (w * (k + late[ear]));
			}
			phase[ear] = atan2 (im, re);
		}
		time = remainder (phase[0] - phase[1], 2.0 * G_PI) / (2.0 * G_PI * tones[i]) * 1e6;
		g_test_message ("%.0f Hz: %.0f us, measured %.0f", tones[i], time, measured[i]);
		g_assert_cmpfloat_with_epsilon (time, measured[i], 0.04 * measured[i]);
	}
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/hrtf/basics", test_basics);
	g_test_add_func ("/hrtf/time", test_time);
	g_test_add_func ("/hrtf/level", test_level);
	g_test_add_func ("/hrtf/between", test_between);
	g_test_add_func ("/hrtf/continuous", test_continuous);
	g_test_add_func ("/hrtf/nowhere", test_nowhere);
	g_test_add_func ("/hrtf/mirror", test_mirror);
	g_test_add_func ("/hrtf/colour", test_colour);
	g_test_add_func ("/hrtf/rates", test_rates);
	g_test_add_func ("/hrtf/resampled", test_resampled);
	g_test_add_func ("/hrtf/hole", test_hole);
	g_test_add_func ("/hrtf/told-delays", test_told_delays);
	g_test_add_func ("/hrtf/round-trip", test_round_trip);
	g_test_add_func ("/hrtf/damaged", test_damaged);
	g_test_add_func ("/hrtf/invalid", test_invalid);
	g_test_add_func ("/hrtf/named", test_named);
	g_test_add_func ("/hrtf/shipped", test_shipped);
	g_test_add_func ("/hrtf/low-tones", test_low_tones);
	return g_test_run ();
}
