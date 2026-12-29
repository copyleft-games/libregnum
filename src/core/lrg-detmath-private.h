/* lrg-detmath-private.h - Math functions that give the same bits everywhere
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The C library's cbrt(), exp(), log(), pow(), sin(), cos() and atan2()
 * are not correctly rounded, and glibc's aarch64 build (with FMA) and its
 * x86-64 build disagree in the last bit for some arguments: enough to
 * part a simulation on the two machines (a destructible wall's chunk
 * inertia from cbrt() did, found by the cross-architecture golden).
 * These versions use only +, -, *, / and sqrt(), which IEEE 754 rounds
 * exactly, in a fixed order (the build has -ffp-contract=off), so they
 * give identical results on every machine. Accuracy is a few ulp in
 * double: plenty for simulation, not a libm replacement. Simulation code
 * (anything a replay, a rollback or a golden checksum sees) uses these;
 * drawing code may keep libm.
 */

#pragma once

#include <math.h>
#include <glib.h>

#define LRG_DET_LN2_HI  (6.93147180369123816490e-01)
#define LRG_DET_LN2_LO  (1.90821492927058770002e-10)
#define LRG_DET_PIO2_HI (1.57079632673412561417e+00)
#define LRG_DET_PIO2_LO (6.07710050650619224932e-11)
#define LRG_DET_PI      (3.14159265358979311600e+00)
#define LRG_DET_PIO2    (1.57079632679489655800e+00)

/* scales by 2^e exactly (the result in range) */
static inline gdouble
lrg_det_ldexp (gdouble x,
               gint    e)
{
	while (e > 0)
	{
		gint s = MIN (e, 1000);

		x *= ldexp (1.0, s);   /* a power of two: exact on every libm */
		e -= s;
	}
	while (e < 0)
	{
		gint s = MIN (-e, 1000);

		x /= ldexp (1.0, s);
		e += s;
	}
	return x;
}

/* the cube root: Newton's method from a range-reduced start */
static inline gdouble
lrg_det_cbrt (gdouble x)
{
	gdouble m;
	gdouble y;
	gint    e;
	gint    r;
	gint    k;
	gboolean neg = x < 0.0;

	if (x == 0.0 || !isfinite (x))
		return x;
	m = frexp (neg ? -x : x, &e);   /* exact: m in [0.5, 1) */
	r = ((e % 3) + 3) % 3;
	m = lrg_det_ldexp (m, r);       /* m in [0.5, 4) */
	e -= r;
	y = 0.6 + 0.4 * m;              /* a start within a factor of two */
	for (k = 0; k < 8; k++)
		y = (2.0 * y + m / (y * y)) / 3.0;
	y = lrg_det_ldexp (y, e / 3);
	return neg ? -y : y;
}

/* e^x: x = k ln2 + r, |r| <= ln2 / 2, a degree-14 Taylor sum */
static inline gdouble
lrg_det_exp (gdouble x)
{
	gdouble k;
	gdouble r;
	gdouble sum = 1.0;
	gdouble term = 1.0;
	gint    i;

	if (isnan (x))
		return x;
	if (x > 709.0)
		return HUGE_VAL;
	if (x < -745.0)
		return 0.0;
	k = floor (x / (LRG_DET_LN2_HI + LRG_DET_LN2_LO) + 0.5);
	r = (x - k * LRG_DET_LN2_HI) - k * LRG_DET_LN2_LO;
	for (i = 1; i <= 14; i++)
	{
		term = term * r / (gdouble) i;
		sum += term;
	}
	return lrg_det_ldexp (sum, (gint) k);
}

/* e^x - 1, exact to a few ulp near 0 too, where the 1 would eat the digits */
static inline gdouble
lrg_det_expm1 (gdouble x)
{
	gdouble sum = 0.0;
	gdouble term = 1.0;
	gint    i;

	if (!(fabs (x) < 0.35))
		return lrg_det_exp (x) - 1.0;
	for (i = 1; i <= 14; i++)
	{
		term = term * x / (gdouble) i;
		sum += term;
	}
	return sum;
}

/* ln x: x = m 2^e with m in [sqrt(1/2), sqrt(2)), the atanh series */
static inline gdouble
lrg_det_log (gdouble x)
{
	gdouble m;
	gdouble s;
	gdouble s2;
	gdouble sum = 0.0;
	gdouble p;
	gint    e;
	gint    i;

	if (isnan (x) || x < 0.0)
		return NAN;
	if (x == 0.0)
		return -HUGE_VAL;
	if (!isfinite (x))
		return x;
	m = frexp (x, &e);
	if (m < 0.70710678118654752440)
	{
		m *= 2.0;
		e--;
	}
	s = (m - 1.0) / (m + 1.0);
	s2 = s * s;
	p = s;
	for (i = 1; i <= 41; i += 2)
	{
		sum += p / (gdouble) i;
		p *= s2;
	}
	return 2.0 * sum + (gdouble) e * LRG_DET_LN2_HI + (gdouble) e * LRG_DET_LN2_LO;
}

/* x^y for x > 0 (0^y = 0 for y > 0) */
static inline gdouble
lrg_det_pow (gdouble x,
             gdouble y)
{
	if (y == 0.0)
		return 1.0;
	if (x == 0.0)
		return y > 0.0 ? 0.0 : HUGE_VAL;
	if (x < 0.0)
		return NAN;
	return lrg_det_exp (y * lrg_det_log (x));
}

/* the sine and cosine series on [-pi/4, pi/4] */
static inline gdouble
lrg_det_sin_kernel (gdouble r)
{
	gdouble r2 = r * r;
	gdouble term = r;
	gdouble sum = r;
	gint    i;

	for (i = 1; i <= 9; i++)
	{
		term = -term * r2 / (gdouble) ((2 * i) * (2 * i + 1));
		sum += term;
	}
	return sum;
}

static inline gdouble
lrg_det_cos_kernel (gdouble r)
{
	gdouble r2 = r * r;
	gdouble term = 1.0;
	gdouble sum = 1.0;
	gint    i;

	for (i = 1; i <= 9; i++)
	{
		term = -term * r2 / (gdouble) ((2 * i - 1) * (2 * i));
		sum += term;
	}
	return sum;
}

/* quadrant q of x and the remainder (two-part pi/2: good for |x| up to
 * about 1e6) */
static inline gdouble
lrg_det_reduce (gdouble  x,
                gint    *q)
{
	gdouble k = floor (x / (LRG_DET_PIO2_HI + LRG_DET_PIO2_LO) + 0.5);

	*q = (gint) fmod (k, 4.0);
	if (*q < 0)
		*q += 4;
	return (x - k * LRG_DET_PIO2_HI) - k * LRG_DET_PIO2_LO;
}

static inline gdouble
lrg_det_sin (gdouble x)
{
	gint    q;
	gdouble r;

	if (!isfinite (x))
		return NAN;
	r = lrg_det_reduce (x, &q);
	switch (q)
	{
	case 0:
		return lrg_det_sin_kernel (r);
	case 1:
		return lrg_det_cos_kernel (r);
	case 2:
		return -lrg_det_sin_kernel (r);
	default:
		return -lrg_det_cos_kernel (r);
	}
}

static inline gdouble
lrg_det_cos (gdouble x)
{
	gint    q;
	gdouble r;

	if (!isfinite (x))
		return NAN;
	r = lrg_det_reduce (x, &q);
	switch (q)
	{
	case 0:
		return lrg_det_cos_kernel (r);
	case 1:
		return -lrg_det_sin_kernel (r);
	case 2:
		return -lrg_det_cos_kernel (r);
	default:
		return lrg_det_sin_kernel (r);
	}
}

/* atan for |x| <= 1: two half-angle steps, then the series */
static inline gdouble
lrg_det_atan_small (gdouble x)
{
	gdouble t = x;
	gdouble t2;
	gdouble p;
	gdouble sum = 0.0;
	gint    i;
	gint    sign = 1;

	t = t / (1.0 + sqrt (1.0 + t * t));
	t = t / (1.0 + sqrt (1.0 + t * t));   /* |t| <= tan (pi/16) */
	t2 = t * t;
	p = t;
	for (i = 1; i <= 31; i += 2)
	{
		sum += (gdouble) sign * p / (gdouble) i;
		p *= t2;
		sign = -sign;
	}
	return 4.0 * sum;
}

static inline gdouble
lrg_det_atan (gdouble x)
{
	if (isnan (x))
		return x;
	if (x > 1.0)
		return LRG_DET_PIO2 - lrg_det_atan_small (1.0 / x);
	if (x < -1.0)
		return -LRG_DET_PIO2 - lrg_det_atan_small (1.0 / x);
	return lrg_det_atan_small (x);
}

static inline gdouble
lrg_det_atan2 (gdouble y,
               gdouble x)
{
	if (isnan (x) || isnan (y))
		return NAN;
	if (x > 0.0)
		return lrg_det_atan (y / x);
	if (x < 0.0)
		return y >= 0.0 ? lrg_det_atan (y / x) + LRG_DET_PI : lrg_det_atan (y / x) - LRG_DET_PI;
	if (y > 0.0)
		return LRG_DET_PIO2;
	if (y < 0.0)
		return -LRG_DET_PIO2;
	return 0.0;
}

/* acos on [-1, 1] through atan2 */
static inline gdouble
lrg_det_acos (gdouble x)
{
	if (x >= 1.0)
		return 0.0;
	if (x <= -1.0)
		return LRG_DET_PI;
	return lrg_det_atan2 (sqrt ((1.0 - x) * (1.0 + x)), x);
}

/* asin on [-1, 1] through atan2 */
static inline gdouble
lrg_det_asin (gdouble x)
{
	if (x >= 1.0)
		return LRG_DET_PIO2;
	if (x <= -1.0)
		return -LRG_DET_PIO2;
	return lrg_det_atan2 (x, sqrt ((1.0 - x) * (1.0 + x)));
}

static inline gdouble
lrg_det_tan (gdouble x)
{
	return lrg_det_sin (x) / lrg_det_cos (x);
}

static inline gdouble
lrg_det_log10 (gdouble x)
{
	return lrg_det_log (x) * 4.34294481903251827651e-01;
}

/* for lengths and forces, whose squares are in range */
static inline gdouble
lrg_det_hypot (gdouble x,
               gdouble y)
{
	return sqrt (x * x + y * y);
}

/* small whole powers, of negative numbers too */
static inline gdouble
lrg_det_square (gdouble x)
{
	return x * x;
}

static inline gdouble
lrg_det_cube (gdouble x)
{
	return x * x * x;
}
