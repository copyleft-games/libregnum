/* lrg-snuff.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../core/lrg-detmath-private.h"
#include "lrg-snuff.h"

#define AIR_PRESSURE 101325.0
#define SOUND        343.2
#define BALL         1.75      /* m for a kg^(1/3): the fireball of high explosives (quoted by Baker 1983) */

void
lrg_snuff_fire_init (LrgSnuffFire *self,
                     gdouble       watts,
                     gdouble       width)
{
	g_return_if_fail (self != NULL);
	self->watts = isfinite (watts) ? MAX (watts, 0.0) : 0.0;
	self->width = isfinite (width) ? MAX (width, 0.0) : 0.0;
	self->hottest = 0.0;
	/* crude oil lights by itself at some 260 C, methane at 540 (SFPE Handbook) */
	self->lights = 533.0;
}

gboolean
lrg_snuff_blast (const LrgSnuffFire *fire,
                 gdouble             tnt,
                 gdouble             distance,
                 LrgBlastBurst       burst,
                 LrgSnuffing        *out)
{
	LrgBlastWave wave;
	gdouble      strength, high, kilowatts, ball, b;

	g_return_val_if_fail (fire != NULL && out != NULL, FALSE);
	memset (out, 0, sizeof *out);
	if (!(tnt > 0.0) || !isfinite (tnt) || !isfinite (distance))
		return FALSE;
	distance = MAX (distance, 0.0);
	kilowatts = 1e-3 * MAX (fire->watts, 1.0);
	/* as fast as the flames rise themselves (McCaffrey 1979), and half as much again; that it takes
	 * more than that is a guess */
	out->needs_speed = 1.5 * 1.9 * lrg_det_pow (kilowatts, 0.2);
	/* off what they stand on, and a tenth of their height besides: a guess */
	high = MAX (0.235 * lrg_det_pow (kilowatts, 0.4) - 1.02 * fire->width, 0.5 * fire->width);
	out->needs_way = 0.5 * fire->width + 0.1 * high;

	(void) lrg_blast_wave_init (&wave, tnt, MAX (distance, 0.02), burst);
	strength = wave.peak / AIR_PRESSURE;
	/* the air behind the front, by Rankine and Hugoniot */
	out->speed = SOUND * 5.0 / 7.0 * strength / sqrt (1.0 + 6.0 / 7.0 * strength);
	/* and how far it goes while the pressure falls: Friedlander's curve added up */
	b = MAX (wave.decay, 1e-3);
	out->way = out->speed * wave.duration * (1.0 / b - (1.0 - lrg_det_exp (-b)) / (b * b));
	/* within the fireball there is burnt gas instead, which pushes everything to its edge */
	ball = BALL * lrg_det_cbrt (tnt);
	if (distance < ball)
		out->way = MAX (out->way, ball - distance);
	out->oxygen = 0.74 * tnt;
	/* of a ball that the wind has mixed with the air round it: a cubic metre of air holds 0.28 kg */
	{
		const gdouble r = ball + out->way;

		out->lacks = distance < r ? CLAMP (out->oxygen / (0.28 * 4.0 / 3.0 * G_PI * r * r * r * (burst == LRG_BLAST_BURST_GROUND ? 0.5 : 1.0)) + (distance < ball ? 0.5 : 0.0), 0.0, 1.0) : 0.0;
	}
	out->out = fire->watts > 0.0 && out->speed > out->needs_speed && out->way > out->needs_way;
	/* a hot wall has to be some 180 K over what lights the gas in a closed vessel (API RP 2216) */
	out->again = out->out && fire->hottest > fire->lights + 180.0;
	return out->out && !out->again;
}

gdouble
lrg_snuff_get_charge (const LrgSnuffFire *fire,
                      gdouble             distance,
                      LrgBlastBurst       burst)
{
	LrgSnuffing what;
	gdouble     low = 1e-4, high = 1e4;
	guint       i;

	g_return_val_if_fail (fire != NULL, 0.0);
	(void) lrg_snuff_blast (fire, high, distance, burst, &what);
	if (!what.out)
		return 0.0;
	for (i = 0; i < 50u; i++)
	{
		const gdouble middle = sqrt (low * high);

		(void) lrg_snuff_blast (fire, middle, distance, burst, &what);
		if (what.out)
			high = middle;
		else
			low = middle;
	}
	return high;
}
