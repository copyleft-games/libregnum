/* lrg-shock.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Sources and guesses stand at each table; docs/modules/electric/water-and-shock.org
 * lists them.
 */

#include "config.h"

#include <math.h>

#include "../core/lrg-detmath-private.h"
#include "lrg-shock.h"

#define FELT       0.5e-3       /* A: IEC 479-1, 4.1 */
#define LET_GO     10e-3        /* A: 4.2 */
#define NO_BREATH  20e-3        /* A: cramp of the chest, 18 to 22 mA in textbooks */
#define BEAT       0.8          /* s: after this long the heart has forgotten */

G_DEFINE_BOXED_TYPE (LrgShock, lrg_shock, lrg_shock_copy, lrg_shock_free)

GType
lrg_shock_path_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GEnumValue values[] = {
			{ LRG_SHOCK_PATH_LEFT_HAND_TO_FEET, "LRG_SHOCK_PATH_LEFT_HAND_TO_FEET", "left-hand-to-feet" },
			{ LRG_SHOCK_PATH_RIGHT_HAND_TO_FEET, "LRG_SHOCK_PATH_RIGHT_HAND_TO_FEET", "right-hand-to-feet" },
			{ LRG_SHOCK_PATH_HANDS_TO_FEET, "LRG_SHOCK_PATH_HANDS_TO_FEET", "hands-to-feet" },
			{ LRG_SHOCK_PATH_HAND_TO_HAND, "LRG_SHOCK_PATH_HAND_TO_HAND", "hand-to-hand" },
			{ LRG_SHOCK_PATH_CHEST_TO_LEFT_HAND, "LRG_SHOCK_PATH_CHEST_TO_LEFT_HAND", "chest-to-left-hand" },
			{ LRG_SHOCK_PATH_CHEST_TO_RIGHT_HAND, "LRG_SHOCK_PATH_CHEST_TO_RIGHT_HAND", "chest-to-right-hand" },
			{ LRG_SHOCK_PATH_BACK_TO_LEFT_HAND, "LRG_SHOCK_PATH_BACK_TO_LEFT_HAND", "back-to-left-hand" },
			{ LRG_SHOCK_PATH_BACK_TO_RIGHT_HAND, "LRG_SHOCK_PATH_BACK_TO_RIGHT_HAND", "back-to-right-hand" },
			{ LRG_SHOCK_PATH_SEAT_TO_HAND, "LRG_SHOCK_PATH_SEAT_TO_HAND", "seat-to-hand" },
			{ LRG_SHOCK_PATH_FOOT_TO_FOOT, "LRG_SHOCK_PATH_FOOT_TO_FOOT", "foot-to-foot" },
			{ 0, NULL, NULL }
		};
		GType registered = g_enum_register_static ("LrgShockPath", values);

		g_once_init_leave (&type, registered);
	}
	return type;
}

LrgShock *
lrg_shock_new (void)
{
	return g_new0 (LrgShock, 1);
}

LrgShock *
lrg_shock_copy (const LrgShock *self)
{
	return self != NULL ? g_memdup2 (self, sizeof *self) : NULL;
}

void
lrg_shock_free (LrgShock *self)
{
	g_free (self);
}

/* ==========================================================================
 * The body
 * ========================================================================== */

gdouble
lrg_shock_get_body_ohms (gdouble volts,
                         gdouble wetness,
                         gdouble share)
{
	/* IEC 479-1 (1984), table I: hand to hand, dry, large contacts; what 5, 50 and
	 * 95 % of people do not reach */
	static const gdouble at[] = { 25.0, 50.0, 75.0, 100.0, 125.0, 220.0, 700.0, 1000.0 };
	static const gdouble ohms[][3] = {
		{ 1750.0, 3250.0, 6100.0 },
		{ 1450.0, 2625.0, 4375.0 },
		{ 1250.0, 2200.0, 3500.0 },
		{ 1200.0, 1875.0, 3200.0 },
		{ 1125.0, 1625.0, 2875.0 },
		{ 1000.0, 1350.0, 2125.0 },
		{ 750.0, 1100.0, 1550.0 },
		{ 700.0, 1050.0, 1500.0 },
	};
	const gdouble v = isfinite (volts) ? fabs (volts) : 0.0;
	const gdouble wet = wetness > 0.0 ? MIN (wetness, 1.0) : 0.0;
	const gdouble who = isfinite (share) ? CLAMP (share, 0.05, 0.95) : 0.5;
	const guint   side = who > 0.5 ? 1 : 0;
	const gdouble part = (who - (side ? 0.5 : 0.05)) / 0.45;
	gdouble       both[2];
	gdouble       t = 0.0;
	guint         i;
	guint         k;

	for (i = 0; i + 2 < G_N_ELEMENTS (at) && v > at[i + 1]; i++)
		;
	t = CLAMP ((v - at[i]) / (at[i + 1] - at[i]), 0.0, 1.0);
	for (k = 0; k < 2; k++)
		both[k] = ohms[i][side + k] + t * (ohms[i + 1][side + k] - ohms[i][side + k]);
	/* solutions that conduct halve it below 50 V, where it is mostly skin; how that
	 * fades up to 220 V is a guess */
	return (both[0] + part * (both[1] - both[0])) * (1.0 - 0.5 * wet * CLAMP ((220.0 - v) / 170.0, 0.0, 1.0));
}

gdouble
lrg_shock_path_get_factor (LrgShockPath path)
{
	/* IEC 479-1, table III; foot to foot of the edition of 2005 */
	static const gdouble factors[] = { 1.0, 0.8, 1.0, 0.4, 1.5, 1.3, 0.7, 0.3, 0.7, 0.04 };

	return (guint) path < G_N_ELEMENTS (factors) ? factors[path] : 1.0;
}

/* ==========================================================================
 * The curves
 * ========================================================================== */

typedef struct
{
	gdouble seconds;
	gdouble amps;
} Place;

/* Between two places of a curve as on the double logarithmic paper it was drawn on. */
static gdouble
read_curve (const Place *curve,
            guint        n,
            gdouble      seconds)
{
	guint   i;
	gdouble t;

	if (seconds <= curve[0].seconds)
		return curve[0].amps;
	for (i = 1; i < n && seconds > curve[i].seconds; i++)
		;
	if (i == n)
		return curve[n - 1].amps;
	t = lrg_det_log (seconds / curve[i - 1].seconds) / lrg_det_log (curve[i].seconds / curve[i - 1].seconds);
	return curve[i - 1].amps * lrg_det_pow (curve[i].amps / curve[i - 1].amps, t);
}

/* From here on muscles cramp: 10 mA when it lasts; the short end is read off the figure. */
static const Place curve_b[] = { { 0.01, 0.2 }, { 2.0, LET_GO } };
/* Up to here the heart is safe: 500 mA for 100 ms is a point the standard names, the
 * others are read off its figure. */
static const Place curve_c1[] = { { 0.1, 0.5 }, { 0.2, 0.4 }, { 0.5, 0.1 }, { 1.0, 0.05 }, { 3.0, 0.04 } };
/* One in twenty: the values EN 50522 tabulates for this curve. */
static const Place curve_c2[] = {
	{ 0.05, 0.9 }, { 0.1, 0.75 }, { 0.2, 0.6 }, { 0.5, 0.2 }, { 1.0, 0.08 }, { 2.0, 0.06 }, { 5.0, 0.051 }, { 10.0, 0.05 }
};

guint
lrg_shock_get_zone (gdouble amps,
                    gdouble seconds)
{
	if (!(amps >= FELT) || !(seconds > 0.0))
		return 1;
	if (amps < read_curve (curve_b, G_N_ELEMENTS (curve_b), seconds))
		return 2;
	return amps < read_curve (curve_c1, G_N_ELEMENTS (curve_c1), seconds) ? 3 : 4;
}

/* How much of a normal distribution lies below @z: Abramowitz and Stegun 26.2.17, right
 * to 1e-7. */
static gdouble
below (gdouble z)
{
	const gdouble a = fabs (z);
	const gdouble t = 1.0 / (1.0 + 0.2316419 * a);
	const gdouble tail = 0.3989422804014327 * lrg_det_exp (-0.5 * a * a) *
	                     t * (0.319381530 + t * (-0.356563782 + t * (1.781477937 + t * (-1.821255978 + t * 1.330274429))));

	return z > 0.0 ? 1.0 - tail : tail;
}

gdouble
lrg_shock_get_chance (gdouble amps,
                      gdouble seconds)
{
	/* 5 % on curve c2 and 0.14 % at 500 mA for 100 ms make a log-normal law of it; that
	 * puts one in two at 1.64 times the current, where the figure has it for long times */
	const gdouble steep = (2.989 - 1.645) / 0.405465;

	if (!(amps >= FELT) || !(seconds > 0.0) || !isfinite (amps))
		return 0.0;
	return below (steep * lrg_det_log (amps / read_curve (curve_c2, G_N_ELEMENTS (curve_c2), seconds)) - 1.645);
}

/* ==========================================================================
 * Time
 * ========================================================================== */

gboolean
lrg_shock_step (LrgShock     *self,
                gdouble       amps,
                gdouble       volts,
                LrgShockPath  path,
                gdouble       resilience,
                gdouble       step)
{
	gboolean fell = FALSE;
	gdouble  heart;

	g_return_val_if_fail (self != NULL, FALSE);

	if (!(step > 0.0) || !isfinite (step))
		return FALSE;
	amps = isfinite (amps) ? fabs (amps) : 0.0;
	self->amps = amps;
	self->held = amps >= LET_GO;
	/* breath comes back when the cramp ends, if the heart still beats */
	if (amps >= NO_BREATH || self->fibrillating)
		self->breathless += step;
	else
		self->breathless = 0.0;
	if (self->fibrillating)
		self->lost += step;
	if (amps < FELT)
	{
		self->zone = amps > 0.0 ? 1 : 0;
		self->pause += step;
		if (self->pause >= BEAT)
			self->seconds = self->square = 0.0;
		return FALSE;
	}
	self->pause = 0.0;
	if (isfinite (volts))
		self->joules += amps * fabs (volts) * step;
	heart = amps * lrg_shock_path_get_factor (path);
	/* a tingle before does not make a blow weaker */
	if (self->seconds > 0.0 && heart * heart > 4.0 * self->square / self->seconds)
		self->seconds = self->square = 0.0;
	self->seconds += step;
	self->square += heart * heart * step;
	heart = sqrt (self->square / self->seconds);
	/* cramps are of what flows, the heart of its share */
	self->zone = lrg_shock_get_zone (heart, self->seconds);
	if (self->zone < 4)
		self->zone = MIN (lrg_shock_get_zone (amps, self->seconds), 3);
	self->worst = MAX (self->worst, self->zone);
	if (!self->fibrillating && lrg_shock_get_chance (heart, self->seconds) > CLAMP (resilience, 0.0, 1.0))
	{
		self->fibrillating = TRUE;
		self->lost = 0.0;
		fell = TRUE;
	}
	return fell;
}

gboolean
lrg_shock_is_awake (const LrgShock *self)
{
	/* 10 s without blood in the brain is what textbooks say; a minute is a guess */
	g_return_val_if_fail (self != NULL, FALSE);
	return !(self->fibrillating && self->lost >= 10.0) && self->breathless < 60.0;
}

void
lrg_shock_revive (LrgShock *self)
{
	g_return_if_fail (self != NULL);
	self->fibrillating = FALSE;
	self->lost = self->breathless = 0.0;
	self->seconds = self->square = 0.0;
}
