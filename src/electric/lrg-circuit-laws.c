/* lrg-circuit-laws.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * How long fuses and breakers bear a current, and what filaments and batteries do.
 */

#include "../core/lrg-detmath-private.h"
#include "lrg-circuit-private.h"

/* IEC 269-1 (1986), table III: a gG fuse for so many amperes holds the second
 * number for 10 s at least and the fourth for 0.1 s; it melts at the third within
 * 5 s and at the fifth within 0.1 s. */
static const gdouble gates[][5] = {
	{ 16, 33, 65, 85, 150 }, { 20, 42, 85, 110, 200 }, { 25, 52, 110, 150, 260 }, { 32, 75, 150, 200, 350 },
	{ 40, 95, 190, 260, 450 }, { 50, 125, 250, 350, 610 }, { 63, 160, 320, 450, 820 }, { 80, 215, 425, 610, 1100 },
	{ 100, 290, 580, 820, 1450 }, { 125, 355, 715, 1100, 1910 }, { 160, 460, 950, 1450, 2590 }, { 200, 610, 1250, 1910, 3420 },
	{ 250, 750, 1650, 2590, 4500 }, { 315, 1050, 2200, 3420, 6000 }, { 400, 1420, 2840, 4500, 8060 }, { 500, 1780, 3800, 6000, 10600 },
	{ 630, 2200, 5100, 8060, 14140 }, { 800, 3060, 7000, 10600, 19000 }
};

/* The amperes, by the rated ones, that melt it in 7.07 s and in 0.1 s: the middle
 * of what the gates leave free.  Between two sizes as between them, beyond them as
 * the last. */
static void
middle_of_gates (gdouble  rated,
                 gdouble *slow,
                 gdouble *quick)
{
	guint   i;
	gdouble s[2];
	gdouble q[2];
	gdouble t;

	for (i = 0; i + 2 < G_N_ELEMENTS (gates) && rated > gates[i + 1][0]; i++)
		;
	t = CLAMP ((rated - gates[i][0]) / (gates[i + 1][0] - gates[i][0]), 0.0, 1.0);
	s[0] = sqrt (gates[i][1] * gates[i][2]) / gates[i][0];
	s[1] = sqrt (gates[i + 1][1] * gates[i + 1][2]) / gates[i + 1][0];
	q[0] = sqrt (gates[i][3] * gates[i][4]) / gates[i][0];
	q[1] = sqrt (gates[i + 1][3] * gates[i + 1][4]) / gates[i + 1][0];
	*slow = s[0] + (s[1] - s[0]) * t;
	*quick = q[0] + (q[1] - q[0]) * t;
}

GType
lrg_circuit_curve_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GEnumValue values[] = {
			{ LRG_CIRCUIT_CURVE_GG, "LRG_CIRCUIT_CURVE_GG", "gg" },
			{ LRG_CIRCUIT_CURVE_B, "LRG_CIRCUIT_CURVE_B", "b" },
			{ LRG_CIRCUIT_CURVE_C, "LRG_CIRCUIT_CURVE_C", "c" },
			{ LRG_CIRCUIT_CURVE_D, "LRG_CIRCUIT_CURVE_D", "d" },
			{ 0, NULL, NULL }
		};

		g_once_init_leave (&type, g_enum_register_static ("LrgCircuitCurve", values));
	}
	return type;
}

/* On the line through two points of a diagram with logarithmic scales. */
static gdouble
between (gdouble x,
         gdouble x0,
         gdouble y0,
         gdouble x1,
         gdouble y1)
{
	const gdouble share = lrg_det_log (x / x0) / lrg_det_log (x1 / x0);

	return y0 * lrg_det_exp (share * lrg_det_log (y1 / y0));
}

gdouble
lrg_circuit_get_trip_time (LrgCircuitCurve curve,
                           gdouble         rated,
                           gdouble         amps)
{
	const gdouble x = fabs (amps) / rated;

	g_return_val_if_fail (rated > 0.0, INFINITY);

	if (isnan (x))
		return INFINITY;
	if (curve == LRG_CIRCUIT_CURVE_GG)
	{
		gdouble slow;
		gdouble quick;

		/* it holds 1.25 times for hours and melts at 1.6 within one (table II) */
		if (x <= 1.25)
			return INFINITY;
		middle_of_gates (rated, &slow, &quick);
		if (x < slow)
			return between (x, 1.45, 3600.0, slow, 7.0710678);
		if (x < quick)
			return between (x, slow, 7.0710678, quick, 0.1);
		/* no time for the heat to go anywhere: always the same amperes squared by
		 * seconds */
		return 0.1 * (quick / x) * (quick / x);
	}
	/* IEC 60898-1 (2002), table 7: never at 1.13, within an hour at 1.45, within 1 to
	 * 60 s at 2.55; at once between 3 and 5, 5 and 10, 10 and 20.  The middle of each. */
	if (x >= (curve == LRG_CIRCUIT_CURVE_B ? 3.8729833 : curve == LRG_CIRCUIT_CURVE_C ? 7.0710678 : 14.142136))
		return 0.01;
	if (x <= 1.13)
		return INFINITY;
	if (x < 2.55)
		return between (x, 1.45, 1800.0, 2.55, 7.7459667);
	/* quicker than its strip of two metals can pass the heat on */
	return 7.7459667 * (2.55 / x) * (2.55 / x);
}

gdouble
lrg_circuit_get_residual_time (gdouble rated,
                               gdouble amps)
{
	const gdouble x = fabs (amps) / rated;

	g_return_val_if_fail (rated > 0.0, INFINITY);

	/* IEC 61008-1, table 1: not at half, within 0.3 s at one, 0.15 s at two and 0.04 s
	 * at five times.  Real ones open at about 0.75 and take half of that: a guess. */
	if (!(x >= 0.75))
		return INFINITY;
	if (x < 2.0)
		return between (MAX (x, 1.0), 1.0, 0.15, 2.0, 0.075);
	if (x < 5.0)
		return between (x, 2.0, 0.075, 5.0, 0.025);
	return 0.025;
}

/* A lead battery of 12 V has 11.8 V when empty and 12.7 V when full. */
gdouble
_lrg_circuit_battery_volts (gdouble level)
{
	return (11.8 + 0.9 * level) / 12.0;
}

#define GLOWS 2700.0      /* K of a filament at the volts it is made for */
#define ROOM  293.15

/* Tungsten resists as T^1.2: 5.6e-8 ohm m at 293 K, 8.0e-7 at 2700 K. */
gdouble
_lrg_circuit_filament_ohms (gdouble kelvin)
{
	return lrg_det_pow (kelvin / GLOWS, 1.2);
}

/* What it takes is V^2 by its resistance; what it gives off goes as T^4.6, as its
 * surface shines better the hotter it is.  Current then goes as V^0.59 (makers give
 * 0.55 to 0.6).  Its heat is what it takes in 0.06 s: a guess, for half of the light
 * after a twentieth of a second. */
gdouble
_lrg_circuit_filament_step (gdouble kelvin,
                            gdouble volts,
                            gdouble seconds)
{
	/* (293.15 / 2700)^4.6 */
	const gdouble room = 3.6665e-5;
	const gdouble pace = seconds / 0.06;
	const gdouble was = kelvin / GLOWS;
	gdouble       low = 0.6;
	gdouble       high = 1.2;
	guint         i;

	/* Where it will be, not where it is, says what goes in and out: that settles
	 * at any length of step.  What is left over falls all the way, so halving finds
	 * the only zero.  With u for the fifth root of the temperature, T^1.2 is u^6
	 * and T^4.6 is u^23. */
	for (i = 0; i < 48; i++)
	{
		const gdouble u = 0.5 * (low + high);
		const gdouble u2 = u * u;
		const gdouble u3 = u2 * u;
		const gdouble u6 = u3 * u3;
		const gdouble u23 = u6 * u6 * u6 * u3 * u2;

		if (was + pace * (volts * volts / u6 - u23 + room) - u3 * u2 > 0.0)
			low = u;
		else
			high = u;
	}
	low = 0.5 * (low + high);
	return MAX (low * low * low * low * low * GLOWS, ROOM);
}
