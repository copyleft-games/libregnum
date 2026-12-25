/* lrg-sessile.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Drops on something solid.  The shapes are those of Young and Laplace: the
 * curve of a round drop is followed from its top until it meets the surface at
 * the angle, for drops from a thousandth to a thousand cubic capillary lengths,
 * and kept as a table against the piece of a ball that has the same volume.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-sessile.h"

#define ANGLES    (24)            /* from FIRST to LAST degrees */
#define FIRST     (2.0)
#define LAST      (178.0)
#define VOLUMES   (57)            /* of lying drops, by volume in cubic capillary lengths, evenly in its logarithm */
#define LEAST     (-4.0)          /* powers of ten */
#define MOST      (3.0)
#define HANGING   (33)            /* of hanging ones, by the share of the most, from HANG_LEAST powers of ten */
#define HANG_LEAST (-4.0)
#define CURVES    (220)

typedef struct
{
	gfloat radius;                /* against the piece of a ball */
	gfloat height;
} Shape;

static Shape  lying[ANGLES][VOLUMES];
static Shape  hanging[ANGLES][HANGING];
static gdouble most_hanging[ANGLES];    /* cubic capillary lengths */

static gdouble
cap_volume (gdouble angle)        /* of a piece of a ball that covers a circle of radius 1 */
{
	const gdouble c = cos (angle);
	const gdouble s = sin (angle);

	return angle < 0.02 ? 0.25 * G_PI * angle : G_PI * (1.0 - c) * (1.0 - c) * (2.0 + c) / (3.0 * s * s * s);
}

typedef struct
{
	gdouble volume;
	gdouble radius;
	gdouble height;
} Point;

/* Follows a drop whose top has the curvature @b, in capillary lengths, and
 * tells for every angle where it has it: the first time, and for one that hangs
 * the second, above its belly.  @k is 1 for one that lies, -1 for one that
 * hangs. */
static void
follow (gdouble  b,
        gdouble  k,
        Point   (*out)[2],
        guint   *found)
{
	const gdouble grid = (LAST - FIRST) / (ANGLES - 1) * G_PI / 180.0;
	const gdouble least = FIRST * G_PI / 180.0;
	gdouble       r = 0.0;
	gdouble       z = 0.0;
	gdouble       p = 0.0;
	gdouble       v = 0.0;
	guint         i;

	memset (found, 0, ANGLES * sizeof *found);
	for (i = 0; i < 40000; i++)
	{
		gdouble dp = r > 1e-9 ? 2.0 * b + k * z - sin (p) / r : b;
		/* a hundredth of the bend, and of what bends it */
		const gdouble step = MIN (0.004 / MAX (fabs (dp), 0.02), 0.02);
		const gdouble pm = p + 0.5 * step * dp;
		const gdouble rm = r + 0.5 * step * cos (p);
		const gdouble zm = z + 0.5 * step * sin (p);
		gdouble       next;
		gdouble       rn;
		gdouble       zn;
		gdouble       vn;
		gint          a;

		dp = 2.0 * b + k * zm - sin (pm) / rm;
		next = p + step * dp;
		rn = r + step * cos (pm);
		zn = z + step * sin (pm);
		vn = v + G_PI * rm * rm * step * sin (pm);
		for (a = MAX ((gint) ((MIN (p, next) - least) / grid), 0); a < ANGLES && least + a * grid <= MAX (p, next); a++)
		{
			const gdouble angle = least + a * grid;

			if ((p < angle) != (next < angle) && found[a] < 2)
			{
				const gdouble t = (angle - p) / (next - p);
				Point        *o = &out[a][found[a]++];

				o->volume = v + t * (vn - v);
				o->radius = r + t * (rn - r);
				o->height = z + t * (zn - z);
			}
		}
		if (rn <= 0.0 || next < 0.0 || next > G_PI || zn > 60.0)
			break;
		p = next;
		r = rn;
		z = zn;
		v = vn;
	}
}

static Shape
against_ball (const Point *p,
              gdouble      angle)
{
	const gdouble radius = cbrt (p->volume / cap_volume (angle));
	Shape         s;

	s.radius = (gfloat) (p->radius / radius);
	s.height = (gfloat) (p->height / (radius * tan (0.5 * angle)));
	return s;
}

/* A shape between those of a list by volume, for a volume. */
static Shape
pick (const Point *list,
      guint        n,
      gdouble      volume,
      gdouble      angle)
{
	guint i;

	if (n == 0)
	{
		const Shape same = { 1.0f, 1.0f };

		return same;
	}
	for (i = 1; i < n && list[i].volume < volume; i++)
		;
	if (i >= n)
		return against_ball (&list[n - 1], angle);
	{
		const Shape   a = against_ball (&list[i - 1], angle);
		const Shape   b = against_ball (&list[i], angle);
		const gdouble t = CLAMP (log (volume / list[i - 1].volume) / log (list[i].volume / list[i - 1].volume), 0.0, 1.0);
		Shape         s;

		s.radius = (gfloat) (a.radius + t * (b.radius - a.radius));
		s.height = (gfloat) (a.height + t * (b.height - a.height));
		return s;
	}
}

static gpointer
make_tables (gpointer unused)
{
	Point (*lie)[ANGLES][2] = g_malloc0 (sizeof (Point) * CURVES * ANGLES * 2);
	Point (*hang)[ANGLES][2] = g_malloc0 (sizeof (Point) * CURVES * ANGLES * 2);
	guint (*lies)[ANGLES] = g_malloc0 (sizeof (guint) * CURVES * ANGLES);
	guint (*hangs)[ANGLES] = g_malloc0 (sizeof (guint) * CURVES * ANGLES);
	Point  *list = g_new (Point, 2 * CURVES);
	guint   a;
	guint   i;

	/* the sharper the top, the smaller the drop; that of a puddle is as flat
	 * as e to its radius */
	for (i = 0; i < CURVES; i++)
	{
		const gdouble t = (gdouble) i / (CURVES - 1);

		follow (pow (10.0, 2.2 - 5.0 * t - 25.0 * t * t * t), 1.0, lie[i], lies[i]);
		follow (pow (10.0, 1.7 - 3.0 * t), -1.0, hang[i], hangs[i]);
	}
	for (a = 0; a < ANGLES; a++)
	{
		const gdouble angle = (FIRST + (LAST - FIRST) * a / (ANGLES - 1)) * G_PI / 180.0;
		guint         n = 0;

		for (i = 0; i < CURVES; i++)
			if (lies[i][a] > 0 && (n == 0 || lie[i][a][0].volume > list[n - 1].volume))
				list[n++] = lie[i][a][0];
		for (i = 0; i < VOLUMES; i++)
			lying[a][i] = pick (list, n, pow (10.0, LEAST + (MOST - LEAST) * i / (VOLUMES - 1)), angle);

		/* those that hang: from the smallest up to the first of the most
		 * volume, over the flattest top that still has the angle */
		n = 0;
		for (i = 0; i < CURVES; i++)
		{
			if (hangs[i][a] == 0)
				continue;
			if (n > 0 && hang[i][a][0].volume <= list[n - 1].volume)
				break;
			list[n++] = hang[i][a][0];
		}
		for (i = CURVES; i-- > 0;)
			if (hangs[i][a] > 1 && (n == 0 || hang[i][a][1].volume > list[n - 1].volume))
				list[n++] = hang[i][a][1];
		most_hanging[a] = n > 0 ? list[n - 1].volume : 1.0;
		for (i = 0; i < HANGING; i++)
			hanging[a][i] = pick (list, n, most_hanging[a] * pow (10.0, HANG_LEAST * (1.0 - (gdouble) i / (HANGING - 1))), angle);
	}
	g_free (lie);
	g_free (hang);
	g_free (lies);
	g_free (hangs);
	g_free (list);
	return GINT_TO_POINTER (1);
}

static void
need_tables (void)
{
	static GOnce once = G_ONCE_INIT;

	g_once (&once, make_tables, NULL);
}

static gdouble
between_angles (gdouble  angle,
                guint   *out)
{
	const gdouble x = (CLAMP (angle, FIRST, LAST) - FIRST) / (LAST - FIRST) * (ANGLES - 1);

	*out = MIN ((guint) x, ANGLES - 2);
	return x - *out;
}

static gdouble
sane (gdouble x,
      gdouble least,
      gdouble most,
      gdouble otherwise)
{
	return isfinite (x) ? CLAMP (x, least, most) : otherwise;
}

gdouble
lrg_sessile_get_angle_of (const LrgLiquid *liquid,
                          gdouble          water_angle)
{
	const gdouble beta = 0.0001247;       /* (m2/mJ)2 */
	const gdouble water = 72.8;
	const gdouble want = cos (sane (water_angle, 0.0, 180.0, 60.0) * G_PI / 180.0);
	const gdouble own = MAX (liquid != NULL ? liquid->surface_tension * 1e3 : water, 0.01);
	gdouble       low = 0.0;
	gdouble       high = water;
	guint         i;

	if (fabs (own - water) < 0.3)
		return acos (want) * 180.0 / G_PI;
	for (i = 0; i < 40; i++)
	{
		const gdouble s = 0.5 * (low + high);

		if (-1.0 + 2.0 * sqrt (s / water) * exp (-beta * (water - s) * (water - s)) < want)
			low = s;
		else
			high = s;
	}
	{
		const gdouble s = 0.5 * (low + high);
		const gdouble c = own <= s ? 1.0 : -1.0 + 2.0 * sqrt (s / own) * exp (-beta * (own - s) * (own - s));

		return acos (CLAMP (c, -1.0, 1.0)) * 180.0 / G_PI;
	}
}

gdouble
lrg_sessile_get_capillary_length (const LrgLiquid *liquid,
                                  gdouble          gravity)
{
	g_return_val_if_fail (liquid != NULL, 1.0);
	gravity = fabs (sane (gravity, -1e6, 1e6, 0.0));
	return sqrt (MAX (liquid->surface_tension, 1e-6) / (MAX (liquid->density, 1e-3) * MAX (gravity, 1e-6)));
}

void
lrg_sessile_get_shape (gdouble  volume,
                       gdouble  angle,
                       gdouble  capillary_length,
                       gdouble *out_radius,
                       gdouble *out_height)
{
	const gdouble l = MAX (fabs (sane (capillary_length, -1e6, 1e6, 1e6)), 1e-9);
	gdouble       radius;
	gdouble       height;
	gdouble       v;
	gdouble       x;
	gdouble       ta;
	gdouble       t;
	guint         a;
	guint         i;
	Shape         s;

	need_tables ();
	volume = sane (volume, 0.0, 1e9, 0.0);
	angle = sane (angle, FIRST, LAST, 90.0);
	ta = between_angles (angle, &a);
	angle *= G_PI / 180.0;
	radius = cbrt (volume / cap_volume (angle));
	height = radius * tan (0.5 * angle);
	v = volume / (l * l * l);
	if (v > 1e-9)
	{
		const Shape *here;
		const Shape *there;

		if (capillary_length < 0.0)
		{
			const gdouble most = most_hanging[a] + ta * (most_hanging[a + 1] - most_hanging[a]);

			x = (1.0 - log10 (MIN (v / most, 1.0)) / HANG_LEAST) * (HANGING - 1);
			here = hanging[a];
			there = hanging[a + 1];
			x = CLAMP (x, 0.0, HANGING - 1.0);
			i = MIN ((guint) x, HANGING - 2);
		}
		else
		{
			x = (log10 (v) - LEAST) / (MOST - LEAST) * (VOLUMES - 1);
			here = lying[a];
			there = lying[a + 1];
			x = CLAMP (x, 0.0, VOLUMES - 1.0);
			i = MIN ((guint) x, VOLUMES - 2);
		}
		t = x - i;
		s.radius = (gfloat) ((1.0 - ta) * (here[i].radius + t * (here[i + 1].radius - here[i].radius)) +
		                     ta * (there[i].radius + t * (there[i + 1].radius - there[i].radius)));
		s.height = (gfloat) ((1.0 - ta) * (here[i].height + t * (here[i + 1].height - here[i].height)) +
		                     ta * (there[i].height + t * (there[i + 1].height - there[i].height)));
		/* below the table weight counts as the square of the size */
		if (capillary_length > 0.0 && v < pow (10.0, LEAST))
		{
			const gdouble less = pow (v / pow (10.0, LEAST), 2.0 / 3.0);

			s.radius = (gfloat) (1.0 + (s.radius - 1.0) * less);
			s.height = (gfloat) (1.0 + (s.height - 1.0) * less);
		}
		radius *= s.radius;
		height *= s.height;
		/* beyond the table a puddle only gets wider, and as high as a straight
		 * edge has it, by one over its radius */
		if (capillary_length > 0.0 && v > pow (10.0, MOST))
		{
			const gdouble more = v / pow (10.0, MOST);
			const gdouble flat = 2.0 * l * sin (0.5 * angle);
			const gdouble last = height / cbrt (more);
			const gdouble now = flat + (last - flat) / sqrt (more);

			radius = radius / cbrt (more) * sqrt (more * last / now);
			height = now;
		}
	}
	if (out_radius != NULL)
		*out_radius = radius;
	if (out_height != NULL)
		*out_height = height;
}

gdouble
lrg_sessile_get_angle (gdouble volume,
                       gdouble radius,
                       gdouble capillary_length)
{
	const gdouble l = fabs (sane (capillary_length, -1e6, 1e6, 1e6));
	gdouble       angle;
	gdouble       low = FIRST;
	gdouble       high = LAST;
	gdouble       aim;
	guint         i;

	if (!(volume > 0.0))
		return FIRST;
	if (!(radius > 0.0))
		return LAST;
	volume = MIN (volume, 1e9);
	radius = CLAMP (radius, 1e-12, 1e9);
	/* the piece of a ball, V = pi h (3 r2 + h2) / 6, by Cardano; then what
	 * weight makes of it */
	aim = radius;
	angle = 90.0;
	for (i = 0; i < 24; i++)
	{
		const gdouble q = 3.0 * volume / (G_PI * aim * aim * aim);
		const gdouble w = sqrt (q * q + 1.0);
		const gdouble h = cbrt (q + w) - cbrt (w - q);
		gdouble       r;

		angle = CLAMP (2.0 * atan (h) * 180.0 / G_PI, FIRST, LAST);
		if (i > 4 || (i > 0 && (angle <= low || angle >= high)))
			angle = 0.5 * (low + high);
		if (volume < 1e-7 * l * l * l)
			break;
		lrg_sessile_get_shape (volume, angle, capillary_length, &r, NULL);
		if (fabs (r - radius) < 1e-4 * radius || high - low < 0.05)
			break;
		if (r > radius)
			low = angle;
		else
			high = angle;
		aim *= radius / r;
	}
	return angle;
}

gdouble
lrg_sessile_get_most_hanging (gdouble angle,
                              gdouble capillary_length)
{
	const gdouble l = fabs (sane (capillary_length, -1e6, 1e6, 1e6));
	gdouble       t;
	guint         a;

	need_tables ();
	t = between_angles (sane (angle, FIRST, LAST, 90.0), &a);
	return (most_hanging[a] + t * (most_hanging[a + 1] - most_hanging[a])) * l * l * l;
}

gdouble
lrg_sessile_get_falling_share (gdouble radius,
                               gdouble volume)
{
	gdouble x;

	if (!(volume > 0.0) || !(radius > 0.0))
		return 1.0;
	/* the fit is for up to 1.2 */
	x = MIN (radius / cbrt (volume), 1.2);
	return CLAMP (1.0 + x * (-0.9121 + x * (-2.109 + x * (13.38 + x * (-27.29 + x * (27.53 + x * (-13.58 + x * 2.593)))))), 0.5, 1.0);
}

gdouble
lrg_sessile_get_grip (gdouble tension,
                      gdouble width,
                      gdouble receding,
                      gdouble advancing)
{
	const gdouble r = sane (receding, 0.0, 180.0, 0.0) * G_PI / 180.0;
	const gdouble a = sane (advancing, 0.0, 180.0, 0.0) * G_PI / 180.0;

	return MAX (tension * width * (cos (r) - cos (a)), 0.0);
}

gdouble
lrg_sessile_get_drying (gdouble radius,
                        gdouble angle,
                        gdouble difference)
{
	const gdouble air = 2.5e-5;           /* m2/s, of vapour in air at 20 degrees */
	const gdouble t = sane (angle, 0.0, 180.0, 90.0) * G_PI / 180.0;

	/* their fit ends at 90 degrees, where it has 1.97 for 2; beyond, a ball
	 * that hardly touches has 4 ln 2 of its own radius */
	if (t <= 0.5 * G_PI)
		return G_PI * radius * air * difference * (0.27 * t * t + 1.30);
	{
		const gdouble ball = radius / MAX (sin (t), 0.02);
		const gdouble u = (t - 0.5 * G_PI) / (0.5 * G_PI);

		return G_PI * ball * air * difference * (1.966 + u * (4.0 * G_LN2 - 1.966));
	}
}
