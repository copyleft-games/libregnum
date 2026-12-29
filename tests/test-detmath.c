/* test-detmath.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The deterministic math of lrg-detmath-private.h (0.16.1): within a
 * few ulp of libm over the ranges simulation uses, the special cases,
 * and fixed bit patterns for a few arguments (the same on every
 * machine: these are what the cross-architecture run checks).
 */

#include <glib.h>
#include <math.h>
#include <string.h>
#include "core/lrg-detmath-private.h"

/* the bits of test_bits (): set from LRG_UPDATE_GOLDEN=1 output */
#define DETMATH_BITS "2753137efbdf35e6dab8eb82539084a114c90d74ad7c4b665938fc97cc2f9206"

static void
close_to (gdouble got,
          gdouble want,
          gdouble rel)
{
	gdouble tol = rel * MAX (fabs (want), 1.0e-300) + 1.0e-300;

	if (!(fabs (got - want) <= tol))
		g_error ("got %.17g, want %.17g (rel %g)", got, want, fabs (got - want) / MAX (fabs (want), 1e-300));
}

/* against libm over seeded random arguments */
static void
test_against_libm (void)
{
	GRand *rng = g_rand_new_with_seed (42);
	guint  i;

	for (i = 0; i < 20000; i++)
	{
		gdouble x = g_rand_double_range (rng, -1.0e3, 1.0e3);
		gdouble p = g_rand_double_range (rng, 1.0e-6, 1.0e6);
		gdouble a = g_rand_double_range (rng, -60.0, 60.0);
		gdouble y = g_rand_double_range (rng, -10.0, 10.0);

		close_to (lrg_det_cbrt (x), cbrt (x), 2e-15);
		close_to (lrg_det_exp (a), exp (a), 2e-15);
		close_to (lrg_det_log (p), log (p), 2e-15);
		close_to (lrg_det_pow (p, 0.37), pow (p, 0.37), 4e-14);
		close_to (lrg_det_sin (x), sin (x), 1e-12);
		close_to (lrg_det_cos (x), cos (x), 1e-12);
		close_to (lrg_det_atan2 (y, x), atan2 (y, x), 2e-15);
		close_to (lrg_det_acos (y / 10.0), acos (y / 10.0), 1e-14);
		close_to (lrg_det_asin (y / 10.0), asin (y / 10.0), 1e-12);
		close_to (lrg_det_expm1 (y), expm1 (y), 1e-14);
		close_to (lrg_det_expm1 (y * 1e-6), expm1 (y * 1e-6), 1e-14);
		close_to (lrg_det_tan (0.15 * y), tan (0.15 * y), 1e-12);
		close_to (lrg_det_log10 (10.0 * p + 10.0), log10 (10.0 * p + 10.0), 4e-15);
		close_to (lrg_det_hypot (x, y), hypot (x, y), 1e-15);
		close_to (lrg_det_square (x), pow (x, 2.0), 1e-15);
		close_to (lrg_det_cube (x), pow (x, 3.0), 1e-15);
	}
	g_rand_free (rng);
}

/* the edges: zeros, signs, infinities, NaN, exact powers */
static void
test_special (void)
{
	g_assert_cmpfloat (lrg_det_cbrt (0.0), ==, 0.0);
	close_to (lrg_det_cbrt (27.0), 3.0, 1e-15);
	close_to (lrg_det_cbrt (-8.0), -2.0, 1e-15);
	close_to (lrg_det_cbrt (1.0e-300), cbrt (1.0e-300), 2e-15);
	g_assert_true (isinf (lrg_det_cbrt (INFINITY)));
	g_assert_cmpfloat (lrg_det_exp (0.0), ==, 1.0);
	g_assert_true (isinf (lrg_det_exp (1000.0)));
	g_assert_cmpfloat (lrg_det_exp (-1000.0), ==, 0.0);
	g_assert_true (isnan (lrg_det_exp (NAN)));
	g_assert_cmpfloat (lrg_det_log (1.0), ==, 0.0);
	g_assert_true (isnan (lrg_det_log (-1.0)));
	g_assert_true (isinf (lrg_det_log (0.0)));
	g_assert_cmpfloat (lrg_det_pow (5.0, 0.0), ==, 1.0);
	g_assert_cmpfloat (lrg_det_pow (0.0, 2.0), ==, 0.0);
	g_assert_true (isnan (lrg_det_pow (-2.0, 0.5)));
	g_assert_cmpfloat (lrg_det_sin (0.0), ==, 0.0);
	g_assert_cmpfloat (lrg_det_cos (0.0), ==, 1.0);
	g_assert_true (isnan (lrg_det_sin (INFINITY)));
	g_assert_cmpfloat (lrg_det_atan2 (0.0, 0.0), ==, 0.0);
	close_to (lrg_det_atan2 (1.0, 0.0), G_PI / 2.0, 1e-16);
	close_to (lrg_det_atan2 (0.0, -1.0), G_PI, 1e-16);
	close_to (lrg_det_atan2 (-1.0, -1.0), -0.75 * G_PI, 1e-16);
	g_assert_cmpfloat (lrg_det_acos (1.0), ==, 0.0);
	close_to (lrg_det_acos (-1.0), G_PI, 1e-16);
	g_assert_cmpfloat (lrg_det_ldexp (3.0, 900), ==, ldexp (3.0, 900));
	g_assert_cmpfloat (lrg_det_ldexp (3.0, -1060), ==, ldexp (3.0, -1060));
}

/* bit patterns: the same on x86-64 and aarch64 (a change of the
 * algorithms changes these: update them with the goldens) */
static void
test_bits (void)
{
	const gdouble args[6] = { 0.123, 2.5, 7.75, 31.0, 0.001, 123.456 };
	GChecksum    *sum = g_checksum_new (G_CHECKSUM_SHA256);
	guint         i;

	for (i = 0; i < G_N_ELEMENTS (args); i++)
	{
		gdouble v[8];

		v[0] = lrg_det_cbrt (args[i]);
		v[1] = lrg_det_exp (args[i] / 10.0);
		v[2] = lrg_det_log (args[i]);
		v[3] = lrg_det_pow (args[i], 1.6);
		v[4] = lrg_det_sin (args[i]);
		v[5] = lrg_det_cos (args[i]);
		v[6] = lrg_det_atan2 (args[i], 3.0);
		v[7] = lrg_det_acos (args[i] / 200.0);
		g_checksum_update (sum, (const guchar *) v, sizeof (v));
	}
	g_test_message ("detmath bits: %s", g_checksum_get_string (sum));
	if (g_getenv ("LRG_UPDATE_GOLDEN") == NULL)
		g_assert_cmpstr (g_checksum_get_string (sum), ==, DETMATH_BITS);
	g_checksum_free (sum);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/detmath/against-libm", test_against_libm);
	g_test_add_func ("/detmath/special", test_special);
	g_test_add_func ("/detmath/bits", test_bits);
	return g_test_run ();
}
