/* lrg-ground-wheel.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * A wheel on ground that gives.
 *
 * Tire and ground are two springs on each other, and soft snow is far softer than a tire:
 * stepping one with what the other did last would swing.  So both are solved at once, for
 * how deep the ground gives, and only then the ground is pressed.
 *
 * What slows the wheel is the work of pressing.  It comes in lumps, a column at a time; it
 * is stored and given back over the next stretch, all of it.
 */

#include "../config.h"

#include "lrg-ground-wheel.h"
#include "lrg-ground-weather.h"
#include "lrg-ground-private.h"

#include <math.h>
#include <string.h>

#include "../core/lrg-detmath-private.h"

#define FRONT_SHARE  (0.5)      /* of the pressure where the tire rises out of its rut, on
                                 * average: it falls to nothing there.  A guess */
#define DIGS         (0.3)      /* part of what a tread that slides could carry that it does
                                 * throw; a guess */
#define THROWS       (1.2)      /* m of ground behind the wheel that it falls on; a guess */
#define THROWS_FROM  (0.3)      /* m behind where it touches that this begins */
#define ROLLS        (0.005)    /* m in a step from which on it rolls and does not stand */
#define SPREADS      (0.35)     /* m of way that work is given back over */
#define CLOSE 2e-5              /* m, how well the depth of a wheel is known */
#define WATER        (1000.0)   /* kg/m3 */
#define WADES        (1.0)      /* how water holds back a wheel, by its front below it; a guess */
#define LONGEST      (4.0)      /* m that a wheel presses in one step; farther it jumped */

static LrgGroundPrint
find_foot (const LrgGroundWheel *wheel,
           gdouble               back,
           gdouble               front,
           gdouble               width)
{
	LrgGroundPrint foot;

	foot.c = wheel->ahead[0];
	foot.s = wheel->ahead[1];
	foot.x = wheel->hub[0] + 0.5 * (front - back) * foot.c;
	foot.z = wheel->hub[2] + 0.5 * (front - back) * foot.s;
	foot.half[0] = 0.5 * (front + back);
	foot.half[1] = 0.5 * width;
	return foot;
}

/* m of a round thing that touch what stands @rise above its lowest point */
static gdouble
find_chord (const LrgGroundWheel *wheel,
            gdouble               rise)
{
	return rise > 0.0 ? sqrt (rise * (2.0 * wheel->radius - MIN (rise, wheel->radius))) : 0.0;
}

/* How a wheel would stand if the ground gave by @sunk.  @stands: m that the ground ahead of
 * it and behind it is above that below it now: a wheel in its own rut still leans on what
 * it has not pressed yet. */
static void
stand (const LrgGroundWheel *wheel,
       LrgGroundTireFunc     tire,
       gpointer              user_data,
       gdouble               deflection,
       gdouble               sunk,
       const gdouble        *stands,
       LrgGroundFooting     *out,
       LrgGroundPrint       *foot)
{
	gdouble back;
	gdouble load = 0.0;
	gdouble length = 0.0;
	gdouble width = 0.0;

	out->deflection = deflection - sunk;
	if (out->deflection > 0.0)
		tire (out->deflection, &load, &length, &width, user_data);
	length = length >= 0.02 ? length : 0.02;
	out->width = width >= 0.01 ? width : 0.01;
	out->load = load > 0.0 ? load : 0.0;
	out->front = MAX (0.5 * length, find_chord (wheel, stands[0] + sunk));
	back = MAX (0.5 * length, find_chord (wheel, stands[1] + sunk));
	out->length = back + out->front;
	/* where it rises out of the rut it bears less */
	back = 0.5 * length + FRONT_SHARE * (back - 0.5 * length);
	*foot = find_foot (wheel, back, 0.5 * length + FRONT_SHARE * (out->front - 0.5 * length), out->width);
	out->pressure = out->load / (2.0 * foot->half[0] * out->width);
	out->sunk = sunk;
}

/* m, how high the ground is on average at @along of the hub, both sides of the middle */
static gdouble
find_height (LrgGround            *self,
             const LrgGroundWheel *wheel,
             gdouble               along,
             gdouble               across,
             const LrgGroundPrint *foot,
             gdouble               pressure,
             gdouble              *leans)
{
	const gdouble x = wheel->hub[0] + along * wheel->ahead[0];
	const gdouble z = wheel->hub[2] + along * wheel->ahead[1];
	const gdouble a = _lrg_ground_get_pressed (self, x + across * wheel->ahead[1], z - across * wheel->ahead[0], foot, pressure);
	const gdouble b = _lrg_ground_get_pressed (self, x - across * wheel->ahead[1], z + across * wheel->ahead[0], foot, pressure);

	if (leans != NULL)
		*leans = (b - a) / (2.0 * across);
	return 0.5 * (a + b);
}

gboolean
lrg_ground_feel_wheel (LrgGround            *self,
                       const LrgGroundWheel *wheel,
                       LrgGroundTireFunc     tire,
                       gpointer              user_data,
                       LrgGroundFooting     *out)
{
	LrgGroundPrint foot;
	gdouble        across;
	gdouble        top;
	gdouble        low = 0.0;
	gdouble        high;
	gdouble        rises;
	gdouble        leans = 0.0;
	gdouble        size;
	gdouble        far;
	gdouble        stands[2] = { 0.0, 0.0 };
	guint          i;

	g_return_val_if_fail (LRG_IS_GROUND (self), FALSE);
	g_return_val_if_fail (wheel != NULL && tire != NULL && out != NULL, FALSE);
	memset (out, 0, sizeof *out);
	out->normal[1] = 1.0;
	out->soil = G_MAXUINT;
	if (!isfinite (wheel->hub[0] + wheel->hub[1] + wheel->hub[2]) || !(wheel->radius > 0.0) ||
	    !(fabs (wheel->ahead[0] * wheel->ahead[0] + wheel->ahead[1] * wheel->ahead[1] - 1.0) < 1e-3))
		return FALSE;
	{
		gdouble load = 0.0;
		gdouble length = 0.0;
		gdouble width = 0.0;

		/* as wide as it is when it is well pressed */
		tire (0.1 * wheel->radius, &load, &length, &width, user_data);
		across = 0.3 * MAX (width, 0.02);
	}
	memset (&foot, 0, sizeof foot);
	top = find_height (self, wheel, 0.0, across, &foot, 0.0, NULL);
	high = wheel->radius - (wheel->hub[1] - top);
	out->height = top;
	out->deflection = high;
	if (!(high > 0.0))
		return FALSE;
	/* more than all of the wheel is below: it has been put there */
	high = MIN (high, 2.0 * wheel->radius);
	far = high;
	stand (wheel, tire, user_data, far, 0.0, stands, out, &foot);
	/* Which way the ground leans, pressed everywhere as it is here: ground that is flat
	 * and soft is flat for the wheel, and what it has to climb is what lies in it. */
	{
		const gdouble goes = CLAMP (wheel->way / ROLLS, -1.0, 1.0);
		const gdouble side = goes < 0.0 ? -0.5 * wheel->radius : 0.5 * wheel->radius;
		const gdouble next = find_height (self, wheel, side, across, &foot, out->pressure, NULL);

		rises = (next - find_height (self, wheel, -side, across, &foot, out->pressure, NULL)) / (2.0 * side);
		/* A wheel that rolls leans on what comes, by two places that it has not been to
		 * yet: what slides into its rut behind it does not push it on, and ground that is
		 * still to sink is no way down. */
		if (goes != 0.0)
			rises += fabs (goes) * ((find_height (self, wheel, 2.0 * side, across, &foot, out->pressure, NULL) - next) / side - rises);
	}
	rises = CLAMP (rises, -1.5, 1.5);
	for (i = 0; i < 2u; i++)
	{
		const gdouble at = i == 0 ? wheel->radius : -wheel->radius;

		stands[i] = find_height (self, wheel, at, across, &foot, 0.0, NULL) - rises * at - top;
		/* what it came over since is not pressed yet, but will be */
		if (stands[i] > 0.0 && (i == 0 ? wheel->way < 0.0 : wheel->way > 0.0))
			stands[i] *= MAX (1.0 - 10.0 * fabs (wheel->way), 0.0);
	}
	/* How much deeper the ground gives than the wheel is in it: falls as it goes in, and with
	 * all of the wheel's bulge in the ground nothing presses.  Found by a line through both
	 * ends (Illinois), which takes about five steps where halving takes fourteen. */
	{
		gdouble over_high = -high;
		gdouble over_low;
		gint    kept = 0;

		stand (wheel, tire, user_data, far, 0.0, stands, out, &foot);
		over_low = top - find_height (self, wheel, 0.0, across, &foot, out->pressure, NULL);
		if (!(over_low > 0.0))
			high = 0.0;
		for (i = 0; i < 24u && high - low > CLOSE; i++)
		{
			gdouble at = low + (high - low) * over_low / (over_low - over_high);
			gdouble over;

			/* never so near to an end that nothing is learned */
			at = CLAMP (at, low + 0.4 * CLOSE, high - 0.4 * CLOSE);
			stand (wheel, tire, user_data, far, at, stands, out, &foot);
			over = top - find_height (self, wheel, 0.0, across, &foot, out->pressure, NULL) - at;
			if (over > 0.0)
			{
				low = at;
				over_low = over;
				if (kept == 1)
					over_high *= 0.5;
				kept = 1;
			}
			else
			{
				high = at;
				over_high = over;
				if (kept == -1)
					over_low *= 0.5;
				kept = -1;
				if (over > -0.5 * CLOSE)
					break;
			}
		}
	}
	/* the side on which the ground bears it */
	stand (wheel, tire, user_data, far, high, stands, out, &foot);
	out->height = top - high;

	(void) find_height (self, wheel, 0.0, across, &foot, out->pressure, &leans);
	leans = CLAMP (leans, -1.0, 1.0);
	/* aside is (-ahead z, ahead x) */
	out->normal[0] = -rises * wheel->ahead[0] + leans * wheel->ahead[1];
	out->normal[2] = -rises * wheel->ahead[1] - leans * wheel->ahead[0];
	size = sqrt (1.0 + out->normal[0] * out->normal[0] + out->normal[2] * out->normal[2]);
	out->normal[0] /= size;
	out->normal[1] = 1.0 / size;
	out->normal[2] /= size;

	/* the tread holds on to what its lugs reach */
	{
		LrgGroundSoil soil;

		if (out->load > 0.0 && _lrg_ground_get_tread (self, wheel->hub[0], wheel->hub[2], &foot, out->pressure, out->sunk, wheel->lug, &out->soil, &soil))
		{
			out->shear = soil.cohesion / out->pressure + lrg_det_tan (soil.angle);
			out->give = soil.shear;
		}
		else
			out->soil = G_MAXUINT;
	}
	return out->load > 0.0;
}

void
lrg_ground_roll_wheel (LrgGround              *self,
                       const LrgGroundWheel   *wheel,
                       const LrgGroundFooting *footing,
                       gdouble                 slide_ahead,
                       gdouble                 slide_aside,
                       gdouble                 seconds,
                       LrgGroundTrack         *track)
{
	LrgGroundPrint foot;
	LrgGroundPrint strip;
	gdouble        way;
	gdouble        aside;
	gdouble        far;
	gdouble        slide;
	gdouble        given;

	g_return_if_fail (LRG_IS_GROUND (self));
	g_return_if_fail (wheel != NULL && track != NULL);
	track->thrown = 0.0;
	if (footing == NULL || !(footing->load > 0.0) || !(seconds > 0.0) || !isfinite (slide_ahead) || !isfinite (slide_aside))
	{
		memset (track, 0, sizeof *track);
		return;
	}
	way = track->on ? (wheel->hub[0] - track->x) * wheel->ahead[0] + (wheel->hub[2] - track->z) * wheel->ahead[1] : 0.0;
	aside = track->on ? (wheel->hub[2] - track->z) * wheel->ahead[0] - (wheel->hub[0] - track->x) * wheel->ahead[1] : 0.0;
	far = sqrt (way * way + aside * aside);
	if (!(far <= LONGEST))
	{
		/* it was put somewhere else */
		way = aside = far = 0.0;
		track->work = 0.0;
	}

	foot = find_foot (wheel, footing->length - footing->front, footing->front, footing->width);
	strip = foot;
	/* all the way from where it was; what lies between is pressed once */
	strip.x -= 0.5 * way * strip.c;
	strip.z -= 0.5 * way * strip.s;
	strip.half[0] += 0.5 * fabs (way);
	if (fabs (aside) > 0.5 * footing->width)
	{
		/* it slides across: a strip that wide lies between */
		strip.x += 0.5 * aside * strip.s;
		strip.z -= 0.5 * aside * strip.c;
		strip.half[1] += 0.5 * fabs (aside);
	}
	/* what the front of it rises over is pressed by less: the flat part counts */
	{
		LrgGroundPrint load = foot;

		load.half[0] = MAX (0.5 * footing->load / (footing->pressure * footing->width), 0.01);
		track->work += _lrg_ground_press_strip (self, &strip, &load, footing->pressure);
	}
	{
		/* Sinking on the spot is paid by its weight and not by its way: never more than it
		 * takes to press down what stands before it. */
		const gdouble to = way < 0.0 ? footing->front - footing->length : footing->front;
		const gdouble x = wheel->hub[0] + (to + (way < 0.0 ? -1.0 : 1.0) * lrg_ground_get_cell (self)) * wheel->ahead[0];
		const gdouble z = wheel->hub[2] + (to + (way < 0.0 ? -1.0 : 1.0) * lrg_ground_get_cell (self)) * wheel->ahead[1];
		const gdouble rise = _lrg_ground_get_pressed (self, x, z, &foot, 0.0) - footing->height;

		track->work = MIN (track->work, (SPREADS + far) * footing->width * footing->pressure * MAX (rise, 0.0));
	}
	given = track->work * far / (far + SPREADS);
	track->drag = far > 1e-9 ? given / far : track->work / SPREADS;
	track->work -= given;
	{
		/* the water that it has to push aside */
		const gdouble water = lrg_ground_get_water (self, wheel->hub[0], wheel->hub[2]);

		if (water > 0.0)
			track->drag += 0.5 * WATER * WADES * footing->width * MIN (water, wheel->radius) * lrg_det_square (far / seconds);
	}

	slide = sqrt (slide_ahead * slide_ahead + slide_aside * slide_aside);
	{
		/* never more than its lugs in a step */
		const gdouble deep = MIN (DIGS * wheel->lug * slide * seconds / footing->length, wheel->lug);

		if (deep > 1e-5)
		{
			LrgGroundPrint to = foot;
			const gdouble  x = (slide_ahead * wheel->ahead[0] - slide_aside * wheel->ahead[1]) / slide;
			const gdouble  z = (slide_ahead * wheel->ahead[1] + slide_aside * wheel->ahead[0]) / slide;

			/* The tread carries it the way that it slides. */
			to.c = x;
			to.s = z;
			to.half[0] = 0.5 * THROWS;
			to.half[1] = 0.75 * footing->width;
			to.x = wheel->hub[0] + x * (0.5 * THROWS + THROWS_FROM + 0.5 * footing->length);
			to.z = wheel->hub[2] + z * (0.5 * THROWS + THROWS_FROM + 0.5 * footing->length);
			track->thrown = _lrg_ground_throw (self, &foot, &to, deep);
		}
	}
	track->on = TRUE;
	track->x = wheel->hub[0];
	track->z = wheel->hub[2];
}
