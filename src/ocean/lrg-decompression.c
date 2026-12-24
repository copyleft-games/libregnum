/* lrg-decompression.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgDecompression: Haldane's exponentials with the numbers of Buehlmann,
 * ZHL-16C (A. A. Buehlmann, Tauchmedizin, 1995).
 */

#include "config.h"

#include <math.h>

#include "lrg-decompression.h"

#define ATMOSPHERE (101325.0)
#define VAPOUR     (6270.0)       /* Pa of water in the lungs at 37 degrees */
#define N          LRG_DECOMPRESSION_TISSUES

/* half-time in minutes, a in bar, b */
static const gdouble nitrogen[N][3] = {
	{ 5.0, 1.1696, 0.5578 }, { 8.0, 1.0000, 0.6514 }, { 12.5, 0.8618, 0.7222 }, { 18.5, 0.7562, 0.7825 },
	{ 27.0, 0.6200, 0.8126 }, { 38.3, 0.5043, 0.8434 }, { 54.3, 0.4410, 0.8693 }, { 77.0, 0.4000, 0.8910 },
	{ 109.0, 0.3750, 0.9092 }, { 146.0, 0.3500, 0.9222 }, { 187.0, 0.3295, 0.9319 }, { 239.0, 0.3065, 0.9403 },
	{ 305.0, 0.2835, 0.9477 }, { 390.0, 0.2610, 0.9544 }, { 498.0, 0.2480, 0.9602 }, { 635.0, 0.2327, 0.9653 }
};

static const gdouble helium[N][3] = {
	{ 1.88, 1.6189, 0.4770 }, { 3.02, 1.3830, 0.5747 }, { 4.72, 1.1919, 0.6527 }, { 6.99, 1.0458, 0.7223 },
	{ 10.21, 0.9220, 0.7582 }, { 14.48, 0.8205, 0.7957 }, { 20.53, 0.7305, 0.8279 }, { 29.11, 0.6502, 0.8553 },
	{ 41.20, 0.5950, 0.8757 }, { 55.19, 0.5545, 0.8903 }, { 70.69, 0.5333, 0.8997 }, { 90.34, 0.5189, 0.9073 },
	{ 115.29, 0.5181, 0.9122 }, { 147.42, 0.5176, 0.9171 }, { 188.24, 0.5172, 0.9217 }, { 240.03, 0.5119, 0.9267 }
};

struct _LrgDecompression
{
	GObject parent_instance;

	gdouble n2[N];
	gdouble he[N];
	gdouble safety;
};

G_DEFINE_FINAL_TYPE (LrgDecompression, lrg_decompression, G_TYPE_OBJECT)

static void
lrg_decompression_class_init (LrgDecompressionClass *klass)
{
	(void) klass;
}

static void
lrg_decompression_init (LrgDecompression *self)
{
	guint i;

	self->safety = 1.0;
	for (i = 0; i < N; i++)
		self->n2[i] = 0.7902 * (ATMOSPHERE - VAPOUR);
}

LrgDecompression *
lrg_decompression_new (void)
{
	return g_object_new (LRG_TYPE_DECOMPRESSION, NULL);
}

void
lrg_decompression_set_safety (LrgDecompression *self,
                              gfloat            share)
{
	g_return_if_fail (LRG_IS_DECOMPRESSION (self));
	if (isfinite (share))
		self->safety = CLAMP (share, 0.1f, 1.0f);
}

/* What is breathed in of a gas of which there is @share. */
static gdouble
breathed (gdouble pressure,
          gdouble share)
{
	return MAX (pressure - VAPOUR, 0.0) * share;
}

static void
clean_gas (gdouble *pressure,
           gdouble *oxygen,
           gdouble *he)
{
	*pressure = isfinite (*pressure) ? CLAMP (*pressure, 0.0, 1e9) : ATMOSPHERE;
	*oxygen = isfinite (*oxygen) ? CLAMP (*oxygen, 0.0, 1.0) : 0.2098;
	*he = isfinite (*he) ? CLAMP (*he, 0.0, 1.0 - *oxygen) : 0.0;
}

void
lrg_decompression_advance (LrgDecompression *self,
                           gdouble           pressure,
                           gdouble           oxygen,
                           gdouble           helium_share,
                           gdouble           seconds)
{
	guint i;

	g_return_if_fail (LRG_IS_DECOMPRESSION (self));
	if (!(seconds > 0.0))
		return;
	clean_gas (&pressure, &oxygen, &helium_share);
	seconds = MIN (seconds, 1e9);
	for (i = 0; i < N; i++)
	{
		const gdouble in_n2 = breathed (pressure, 1.0 - oxygen - helium_share);
		const gdouble in_he = breathed (pressure, helium_share);

		self->n2[i] += (in_n2 - self->n2[i]) * -expm1 (-G_LN2 * seconds / (60.0 * nitrogen[i][0]));
		self->he[i] += (in_he - self->he[i]) * -expm1 (-G_LN2 * seconds / (60.0 * helium[i][0]));
	}
}

/* The numbers a and b of a tissue with both gases in it. */
static void
limits_of (guint    i,
           gdouble  n2,
           gdouble  he,
           gdouble *a,
           gdouble *b)
{
	const gdouble all = MAX (n2 + he, 1e-9);

	*a = 1e5 * (nitrogen[i][1] * n2 + helium[i][1] * he) / all;
	*b = (nitrogen[i][2] * n2 + helium[i][2] * he) / all;
}

gdouble
lrg_decompression_get_ceiling (LrgDecompression *self)
{
	gdouble most = 0.0;
	guint   i;

	g_return_val_if_fail (LRG_IS_DECOMPRESSION (self), 0.0);
	for (i = 0; i < N; i++)
	{
		const gdouble p = self->n2[i] + self->he[i];
		gdouble       a, b;

		limits_of (i, self->n2[i], self->he[i], &a, &b);
		/* of the way from the pressure around to what it stands only a share */
		most = MAX (most, (p - a * self->safety) / (self->safety / b + 1.0 - self->safety));
	}
	return most;
}

gfloat
lrg_decompression_get_strain (LrgDecompression *self,
                              gdouble           pressure)
{
	gdouble most = 0.0;
	guint   i;

	g_return_val_if_fail (LRG_IS_DECOMPRESSION (self), 0.0f);
	if (!isfinite (pressure))
		return 0.0f;
	pressure = MAX (pressure, 0.0);
	for (i = 0; i < N; i++)
	{
		gdouble a, b;

		limits_of (i, self->n2[i], self->he[i], &a, &b);
		most = MAX (most, (self->n2[i] + self->he[i] - pressure) / (a + pressure / b - pressure));
	}
	return (gfloat) most;
}

gdouble
lrg_decompression_get_time_left (LrgDecompression *self,
                                 gdouble           pressure,
                                 gdouble           oxygen,
                                 gdouble           helium_share,
                                 gdouble           surface)
{
	gdouble least = G_MAXDOUBLE;
	guint   i;

	g_return_val_if_fail (LRG_IS_DECOMPRESSION (self), 0.0);
	clean_gas (&pressure, &oxygen, &helium_share);
	surface = isfinite (surface) ? CLAMP (surface, 0.0, 1e9) : ATMOSPHERE;
	for (i = 0; i < N; i++)
	{
		const gdouble in_n2 = breathed (pressure, 1.0 - oxygen - helium_share);
		const gdouble in_he = breathed (pressure, helium_share);
		gdouble       lo = 0.0;
		gdouble       hi = 48.0 * 3600.0;
		guint         round;

		/* with two gases there is no formula: halve the time until it fits */
		for (round = 0; round < 40; round++)
		{
			const gdouble t = round == 0 ? hi : 0.5 * (lo + hi);
			const gdouble n2 = in_n2 + (self->n2[i] - in_n2) * exp (-G_LN2 * t / (60.0 * nitrogen[i][0]));
			const gdouble he = in_he + (self->he[i] - in_he) * exp (-G_LN2 * t / (60.0 * helium[i][0]));
			gdouble       a, b;

			limits_of (i, n2, he, &a, &b);
			if (n2 + he > surface + self->safety * (a + surface / b - surface))
				hi = t;
			else if (round == 0)
			{
				hi = G_MAXDOUBLE;
				break;
			}
			else
				lo = t;
		}
		least = MIN (least, hi);
	}
	return least < 0.5 ? 0.0 : least;
}

gboolean
lrg_decompression_get_tissue (LrgDecompression *self,
                              guint             index,
                              gdouble          *out_nitrogen,
                              gdouble          *out_helium)
{
	g_return_val_if_fail (LRG_IS_DECOMPRESSION (self), FALSE);
	if (index >= N)
		return FALSE;
	if (out_nitrogen != NULL)
		*out_nitrogen = self->n2[index];
	if (out_helium != NULL)
		*out_helium = self->he[index];
	return TRUE;
}

void
lrg_decompression_set_tissue (LrgDecompression *self,
                              guint             index,
                              gdouble           nitrogen_pressure,
                              gdouble           helium_pressure)
{
	g_return_if_fail (LRG_IS_DECOMPRESSION (self));
	if (index >= N || !isfinite (nitrogen_pressure) || !isfinite (helium_pressure))
		return;
	self->n2[index] = CLAMP (nitrogen_pressure, 0.0, 1e9);
	self->he[index] = CLAMP (helium_pressure, 0.0, 1e9);
}
