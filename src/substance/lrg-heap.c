/* lrg-heap.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgHeap.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-fastening.h"
#include "lrg-heap.h"
#include "lrg-make-private.h"

#define STARTS   (2.0 * G_PI / 180.0)   /* it begins to slide this much steeper than it stops */
#define PACKED   0.64                   /* of its room that grains fill when they are shaken: no more */
#define HARDENS  4.0                    /* how strength grows with density: guess, see crush() */
#define SLICES   16u
#define HIGHEST  1e4                    /* m */

typedef struct
{
	gdouble  mass;                  /* kg/m2 */
	gdouble  height;                /* m */
	gdouble  borne;                 /* Pa it has stood under */
	gdouble  roof;                  /* m up to what stands on it; 0: nothing does */
	gboolean moves;
} Column;

struct _LrgHeap
{
	GObject   parent_instance;

	LrgStuff *stuff;
	guint     n[2];
	gdouble   cell;
	Column   *columns;
	gdouble  *change;               /* kg/m2, while it slides */
	gdouble   scales[2];
	gdouble   gravity;
	gboolean  walls;
	gboolean  restless;             /* something may slide */
	gboolean  covered;
	gdouble   lost;                 /* kg */
	guint     revision;

	/* in the state it is in */
	gdouble   density;
	gdouble   tightest;             /* kg/m3 */
	gdouble   angle;
	gdouble   cohesion;
	gdouble   crushes;              /* Pa at @density */
	gdouble   thinnest;             /* m of a layer that flows */
};

G_DEFINE_FINAL_TYPE (LrgHeap, lrg_heap, G_TYPE_OBJECT)

static void
lrg_heap_finalize (GObject *object)
{
	LrgHeap *self = LRG_HEAP (object);

	lrg_stuff_free (self->stuff);
	g_free (self->columns);
	g_free (self->change);
	G_OBJECT_CLASS (lrg_heap_parent_class)->finalize (object);
}

static void
lrg_heap_class_init (LrgHeapClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_heap_finalize;
}

static void
lrg_heap_init (LrgHeap *self)
{
	self->scales[0] = self->scales[1] = 1.0;
	self->gravity = MAKE_GRAVITY;
}

static void
work_out (LrgHeap *self)
{
	const gdouble porosity = make_within (lrg_stuff_ask_or (self->stuff, "porosity", 0.4), 0.0, 0.99);

	self->density = make_within (lrg_stuff_ask_or (self->stuff, "density", 1600.0), 1.0, 3e4);
	self->tightest = MAX (self->density / (1.0 - porosity) * PACKED, self->density);
	self->angle = make_within (self->scales[0] * lrg_stuff_ask_or (self->stuff, "rest-angle", 34.0), 1.0, 80.0) * G_PI / 180.0;
	self->cohesion = make_within (lrg_stuff_ask_or (self->stuff, "cohesion", 0.0), 0.0, 1e8);
	self->crushes = make_within (self->scales[1] * lrg_stuff_ask_or (self->stuff, "compressive-strength", 2e5), 1.0, 1e12);
	self->thinnest = MAX (2.0 * make_within (lrg_stuff_ask_or (self->stuff, "grain-size", 5e-4), 0.0, 0.1), 0.004 * self->cell);
	self->restless = TRUE;
}

LrgHeap *
lrg_heap_new (const LrgStuff *stuff,
              guint           columns,
              guint           rows,
              gdouble         cell)
{
	LrgHeap *self;

	g_return_val_if_fail (stuff != NULL, NULL);
	self = g_object_new (LRG_TYPE_HEAP, NULL);
	self->stuff = lrg_stuff_copy (stuff);
	self->n[0] = CLAMP (columns, 2u, LRG_HEAP_MOST);
	self->n[1] = CLAMP (rows, 2u, LRG_HEAP_MOST);
	self->cell = make_within (cell, 1e-4, 1e3);
	self->columns = g_new0 (Column, self->n[0] * self->n[1]);
	self->change = g_new0 (gdouble, 2u * self->n[0] * self->n[1]);
	work_out (self);
	return self;
}

void
lrg_heap_set_walls (LrgHeap  *self,
                    gboolean  walls)
{
	g_return_if_fail (LRG_IS_HEAP (self));
	self->walls = !!walls;
	self->restless = TRUE;
}

void
lrg_heap_set_state (LrgHeap *self,
                    gdouble  temperature,
                    gdouble  wetness)
{
	gdouble was[2];
	gdouble now[2];

	g_return_if_fail (LRG_IS_HEAP (self));
	lrg_stuff_get_state (self->stuff, &was[0], &was[1], NULL);
	lrg_stuff_set_state (self->stuff, temperature, wetness, NAN);
	lrg_stuff_get_state (self->stuff, &now[0], &now[1], NULL);
	if (was[0] != now[0] || was[1] != now[1])
		work_out (self);
}

void
lrg_heap_set_scales (LrgHeap *self,
                     gdouble  angle,
                     gdouble  bearing)
{
	g_return_if_fail (LRG_IS_HEAP (self));
	self->scales[0] = make_within (angle, 0.01, 10.0);
	self->scales[1] = make_within (bearing, 1e-6, 1e6);
	work_out (self);
}

void
lrg_heap_set_gravity (LrgHeap *self,
                      gdouble  gravity)
{
	g_return_if_fail (LRG_IS_HEAP (self));
	self->gravity = make_within (gravity, 0.0, 1e4);
	self->restless = TRUE;
}

void
lrg_heap_get_size (LrgHeap *self,
                   guint   *out_columns,
                   guint   *out_rows,
                   gdouble *out_cell)
{
	g_return_if_fail (LRG_IS_HEAP (self));
	if (out_columns != NULL)
		*out_columns = self->n[0];
	if (out_rows != NULL)
		*out_rows = self->n[1];
	if (out_cell != NULL)
		*out_cell = self->cell;
}

/* ==== more and less of it ==== */

/* Puts @mass, kg/m2, on a column, as loose as it comes, or takes it from there. */
static void
put (LrgHeap *self,
     Column  *c,
     gdouble  mass)
{
	if (mass >= 0.0)
	{
		const gdouble all = c->mass + mass;

		c->height += mass / self->density;
		/* what is new on it has not borne anything */
		c->borne = all > 0.0 ? c->borne * c->mass / all : 0.0;
		c->mass = all;
		return;
	}
	if (-mass >= c->mass * (1.0 - 1e-12))
	{
		c->mass = c->height = c->borne = 0.0;
		return;
	}
	c->height *= (c->mass + mass) / c->mass;
	c->mass += mass;
	if (!(c->mass > 0.0) || !(c->height > 0.0))
		c->mass = c->height = c->borne = 0.0;
}

static void
touched (LrgHeap *self)
{
	self->restless = TRUE;
	self->revision++;
}

void
lrg_heap_fill (LrgHeap *self,
               gdouble  height)
{
	guint i;

	g_return_if_fail (LRG_IS_HEAP (self));
	height = make_within (height, 0.0, HIGHEST);
	for (i = 0; i < self->n[0] * self->n[1]; i++)
		put (self, &self->columns[i], height * self->density);
	touched (self);
}

static gdouble
place_x (const LrgHeap *self,
         guint          column)
{
	return ((gdouble) column - 0.5 * (self->n[0] - 1u)) * self->cell;
}

static gdouble
place_z (const LrgHeap *self,
         guint          row)
{
	return ((gdouble) row - 0.5 * (self->n[1] - 1u)) * self->cell;
}

gdouble
lrg_heap_pour (LrgHeap *self,
               gdouble  x,
               gdouble  z,
               gdouble  radius,
               gdouble  mass)
{
	const gdouble area = self != NULL ? self->cell * self->cell : 0.0;
	gdouble       sum = 0.0;
	gdouble       moved = 0.0;
	guint         pass;
	guint         i;
	guint         j;

	g_return_val_if_fail (LRG_IS_HEAP (self), 0.0);
	if (!isfinite (x) || !isfinite (z) || !isfinite (mass) || mass == 0.0)
		return 0.0;
	mass = CLAMP (mass, -1e12, 1e12);
	radius = make_within (radius, 0.75 * self->cell, 1e4);
	/* the shares of the columns first, then what each gets: to the kilogram */
	for (pass = 0; pass < 2; pass++)
		for (j = 0; j < self->n[1]; j++)
			for (i = 0; i < self->n[0]; i++)
			{
				const gdouble r = hypot (place_x (self, i) - x, place_z (self, j) - z) / radius;
				const gdouble share = MAX (1.0 - r * r, 0.0);
				Column       *c = &self->columns[j * self->n[0] + i];
				gdouble       more;

				if (share <= 0.0)
					continue;
				if (pass == 0)
				{
					sum += share;
					continue;
				}
				more = MAX (mass * share / (sum * area), -c->mass);
				put (self, c, more);
				moved += more * area;
			}
	if (moved != 0.0)
		touched (self);
	return moved;
}

/* ==== standing on it ==== */

gdouble
lrg_heap_get_bearing (LrgHeap *self,
                      gdouble  half_x,
                      gdouble  half_z,
                      gdouble  depth)
{
	gdouble b;
	gdouble l;
	gdouble t;
	gdouble kp;
	gdouble nq;
	gdouble nc;
	gdouble ng;

	g_return_val_if_fail (LRG_IS_HEAP (self), 0.0);
	b = 2.0 * make_within (MIN (half_x, half_z), 1e-4, 1e4);
	l = 2.0 * make_within (MAX (half_x, half_z), 1e-4, 1e4);
	depth = make_within (depth, 0.0, 1e4);
	t = tan (self->angle);
	kp = pow (tan (0.25 * G_PI + 0.5 * self->angle), 2.0);
	nq = exp (G_PI * t) * kp;                               /* Prandtl, Reissner 1924 */
	nc = (nq - 1.0) / t;
	ng = (nq - 1.0) * tan (MIN (1.4 * self->angle, 1.5));   /* Meyerhof 1963 */
	return self->scales[1] * (self->cohesion * nc * (1.0 + 0.2 * kp * b / l) +
	                          self->density * self->gravity * (depth * nq + 0.5 * b * ng) * (1.0 + 0.1 * kp * b / l));
}

/* How much of a column of @height is squeezed out of it by @pressure at its top.  The
 * load spreads downwards by one in two on each side.  Stuff that is light is as strong as
 * its density: (rho / rho0)^4 is of the size snow has it, from 60 to 500 kg/m3. */
static gdouble
crush (const LrgHeap *self,
       const Column  *c,
       gdouble        pressure,
       gdouble        half_x,
       gdouble        half_z)
{
	const gdouble slice = c->height / SLICES;
	const gdouble now = c->height > 0.0 ? c->mass / c->height : self->density;
	gdouble       gives = 0.0;
	guint         i;

	for (i = 0; i < SLICES; i++)
	{
		const gdouble z = (i + 0.5) * slice;
		const gdouble p = pressure * 4.0 * half_x * half_z / ((2.0 * half_x + z) * (2.0 * half_z + z));
		const gdouble needs = MIN (self->density * pow (MAX (p / self->crushes, 1.0), 1.0 / HARDENS), self->tightest);

		if (needs > now)
			gives += slice * (1.0 - now / needs);
	}
	return gives;
}

typedef struct
{
	gdouble x;
	gdouble z;
	gdouble c;
	gdouble s;
	gdouble half[2];
} Print;

/* How far outside of the print a column is, m; below 0: within */
static gdouble
beside (const LrgHeap *self,
        const Print   *print,
        guint          column,
        guint          row)
{
	const gdouble dx = place_x (self, column) - print->x;
	const gdouble dz = place_z (self, row) - print->z;
	const gdouble u = fabs (dx * print->c + dz * print->s) - print->half[0];
	const gdouble v = fabs (dz * print->c - dx * print->s) - print->half[1];

	return u > 0.0 && v > 0.0 ? hypot (u, v) : MAX (u, v);
}

/* Sinks a print under @pressure; @most: m it may go in.  Returns m it went. */
static gdouble
sink (LrgHeap *self,
      gdouble  x,
      gdouble  z,
      gdouble  half_x,
      gdouble  half_z,
      gdouble  turn,
      gdouble  pressure)
{
	Print   print;
	gdouble top = 0.0;
	gdouble sum = 0.0;
	gdouble pushed = 0.0;           /* kg/m2 of columns that go sideways */
	gdouble ring = 0.0;
	gdouble went = 0.0;
	gdouble shoves = 0.0;
	gdouble wide;
	guint   low[2];
	guint   high[2];
	guint   n = 0;
	guint   i;
	guint   j;
	guint   pass;

	if (!isfinite (x) || !isfinite (z) || !isfinite (turn) || !(pressure > 0.0))
		return 0.0;
	print.x = x;
	print.z = z;
	print.c = cos (turn);
	print.s = sin (turn);
	/* nothing is smaller than a column */
	print.half[0] = make_within (half_x, 0.5 * self->cell, 1e4);
	print.half[1] = make_within (half_z, 0.5 * self->cell, 1e4);
	pressure *= make_within (half_x, 1e-4, 1e4) * make_within (half_z, 1e-4, 1e4) / (print.half[0] * print.half[1]);
	/* what is pushed out lies as far round it as it is wide */
	wide = MAX (2.0 * MIN (print.half[0], print.half[1]), 1.5 * self->cell);
	for (i = 0; i < 2; i++)
	{
		const gdouble middle = (i == 0 ? x : z) / self->cell + 0.5 * (self->n[i] - 1u);
		const gdouble reach = (hypot (print.half[0], print.half[1]) + wide) / self->cell + 2.0;

		low[i] = (guint) CLAMP (floor (middle - reach), 0.0, self->n[i]);
		high[i] = (guint) CLAMP (ceil (middle + reach) + 1.0, 0.0, self->n[i]);
	}
	for (j = low[1]; j < high[1]; j++)
		for (i = low[0]; i < high[0]; i++)
			if (beside (self, &print, i, j) <= 1e-9)
			{
				const Column *c = &self->columns[j * self->n[0] + i];

				top = MAX (top, c->height);
				sum += c->height;
				n++;
			}
	if (n == 0 || top <= 0.0)
		return 0.0;
	/* A foot is flat: it stands on what is highest under it.  How deep it already is
	 * against what is round it helps to bear it. */
	{
		gdouble rim = 0.0;
		guint   m = 0;
		gdouble in;
		gdouble bears;
		gdouble more;

		for (j = low[1]; j < high[1]; j++)
			for (i = low[0]; i < high[0]; i++)
			{
				const gdouble d = beside (self, &print, i, j);

				if (d > 1e-9 && d <= wide)
				{
					rim += self->columns[j * self->n[0] + i].height;
					m++;
				}
			}
		in = m > 0 ? MAX (rim / m - sum / n, 0.0) : 0.0;
		bears = lrg_heap_get_bearing (self, print.half[0], print.half[1], in);
		more = lrg_heap_get_bearing (self, print.half[0], print.half[1], in + 1.0) - bears;
		if (pressure > bears && more > 0.0)
			/* half of what it needs comes from what is pushed up round it */
			shoves = 0.5 * (pressure - bears) / more;
	}
	for (j = low[1]; j < high[1]; j++)
		for (i = low[0]; i < high[0]; i++)
		{
			Column       *c = &self->columns[j * self->n[0] + i];
			gdouble       flat;
			gdouble       gives = 0.0;
			gdouble       out;

			if (beside (self, &print, i, j) > 1e-9 || c->height <= 0.0)
				continue;
			flat = c->height;
			if (pressure > c->borne)
			{
				gives = crush (self, c, pressure, print.half[0], print.half[1]);
				/* it cannot be squeezed to nothing */
				c->height -= MIN (gives, c->height * (1.0 - self->density / self->tightest * 0.999));
				c->borne = pressure;
			}
			/* the rest is shoved out, but for what it is squeezed */
			out = CLAMP (shoves - gives, 0.0, c->height);
			if (out > 0.0)
			{
				const gdouble mass = c->mass * out / c->height;

				c->mass = MAX (c->mass - mass, 0.0);
				c->height = c->mass > 0.0 ? MAX (c->height - out, 0.0) : 0.0;
				if (c->height <= 0.0)
					c->mass = 0.0;
				pushed += mass;
			}
			went += flat - c->height;
		}
	/* round it, most right beside it */
	for (pass = 0; pass < 2 && pushed > 0.0; pass++)
	{
		for (j = low[1]; j < high[1]; j++)
			for (i = low[0]; i < high[0]; i++)
			{
				const gdouble d = beside (self, &print, i, j);
				/* not on the column next to it, or it would stand on what it has pushed up */
				const gdouble share = d > 1.01 * self->cell && d <= wide + self->cell ? 1.0 - (d - self->cell) / (1.5 * wide) : 0.0;

				if (share <= 0.0)
					continue;
				if (pass == 0)
					ring += share;
				else
					put (self, &self->columns[j * self->n[0] + i], pushed * share / ring);
			}
		if (ring <= 0.0)
		{
			/* at the edge there is nowhere to go but over it */
			self->lost += pushed * self->cell * self->cell;
			break;
		}
	}
	went /= n;
	if (went > 1e-9)
		touched (self);
	return went;
}

gdouble
lrg_heap_press (LrgHeap *self,
                gdouble  x,
                gdouble  z,
                gdouble  half_x,
                gdouble  half_z,
                gdouble  turn,
                gdouble  force)
{
	g_return_val_if_fail (LRG_IS_HEAP (self), 0.0);
	if (!(force > 0.0) || !(half_x > 0.0) || !(half_z > 0.0) || !isfinite (half_x) || !isfinite (half_z))
		return 0.0;
	return sink (self, x, z, half_x, half_z, turn, MIN (force, 1e15) / (4.0 * MAX (half_x, 1e-4) * MAX (half_z, 1e-4)));
}

gdouble
lrg_heap_strike (LrgHeap *self,
                 gdouble  x,
                 gdouble  z,
                 gdouble  half_x,
                 gdouble  half_z,
                 gdouble  turn,
                 gdouble  energy)
{
	gdouble area;
	gdouble went = 0.0;
	gdouble pressure;
	guint   i;

	g_return_val_if_fail (LRG_IS_HEAP (self), 0.0);
	if (!(energy > 0.0) || !isfinite (energy) || !(half_x > 0.0) || !(half_z > 0.0) || !isfinite (half_x) || !isfinite (half_z))
		return 0.0;
	area = 4.0 * MAX (half_x, 1e-4) * MAX (half_z, 1e-4);
	/* ever harder, until force by way has eaten what it came with */
	pressure = MIN (0.5 * self->crushes, 0.5 * lrg_heap_get_bearing (self, half_x, half_z, 0.0));
	for (i = 0; i < 64u && energy > 0.0; i++)
	{
		const gdouble in = sink (self, x, z, half_x, half_z, turn, pressure);

		went += in;
		energy -= in * pressure * area;
		pressure *= 1.25;
	}
	return went;
}

void
lrg_heap_cover (LrgHeap *self,
                gdouble  x,
                gdouble  z,
                gdouble  half_x,
                gdouble  half_z,
                gdouble  turn,
                gdouble  height)
{
	Print   print;
	guint   i;
	guint   j;

	g_return_if_fail (LRG_IS_HEAP (self));
	if (!isfinite (x) || !isfinite (z) || !isfinite (turn) || !(half_x > 0.0) || !(half_z > 0.0) || !isfinite (height))
		return;
	print.x = x;
	print.z = z;
	print.c = cos (turn);
	print.s = sin (turn);
	print.half[0] = make_within (half_x, 0.5 * self->cell, 1e4);
	print.half[1] = make_within (half_z, 0.5 * self->cell, 1e4);
	for (j = 0; j < self->n[1]; j++)
	{
		if (fabs (place_z (self, j) - z) > hypot (print.half[0], print.half[1]) + self->cell)
			continue;
		for (i = 0; i < self->n[0]; i++)
			if (beside (self, &print, i, j) <= 1e-9)
				self->columns[j * self->n[0] + i].roof = MAX (height, 1e-9);
	}
	self->covered = TRUE;
}

void
lrg_heap_uncover (LrgHeap *self)
{
	guint i;

	g_return_if_fail (LRG_IS_HEAP (self));
	if (!self->covered)
		return;
	for (i = 0; i < self->n[0] * self->n[1]; i++)
		if (self->columns[i].roof > 0.0)
		{
			self->columns[i].roof = 0.0;
			/* the walls of the print may come down now */
			self->restless = TRUE;
		}
	self->covered = FALSE;
}

/* ==== sliding ==== */

gdouble
lrg_heap_get_angle (LrgHeap *self)
{
	g_return_val_if_fail (LRG_IS_HEAP (self), 0.0);
	return self->angle;
}

gdouble
lrg_heap_get_steepest (LrgHeap *self)
{
	g_return_val_if_fail (LRG_IS_HEAP (self), 0.0);
	/* Rankine: a cut stands to 4 c / (rho g) tan (45 + phi / 2) */
	return self->gravity > 0.0 ? MIN (4.0 * self->cohesion / (self->density * self->gravity) * tan (0.25 * G_PI + 0.5 * self->angle), 1e6) : 1e6;
}

gboolean
lrg_heap_step (LrgHeap *self,
               gdouble  seconds)
{
	static const gint ways[8][2] = { { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 }, { 1, 1 }, { 1, -1 }, { -1, 1 }, { -1, -1 } };
	const guint       n = self != NULL ? self->n[0] * self->n[1] : 0;
	gdouble           speed;
	gdouble           stops;
	gdouble           starts;
	gdouble           upright;
	gdouble           left;
	gboolean          any = FALSE;
	guint             pass;
	guint             i;

	g_return_val_if_fail (LRG_IS_HEAP (self), FALSE);
	if (!self->restless || !(seconds > 0.0) || !isfinite (seconds) || self->gravity <= 0.0)
		return FALSE;
	/* as fast as what has slid down half a metre, or a column if that is more */
	speed = sqrt (2.0 * self->gravity * MAX (self->cell, 0.5) * sin (self->angle));
	stops = tan (self->angle);
	starts = tan (MIN (self->angle + STARTS, 1.5));
	upright = lrg_heap_get_steepest (self);
	left = MIN (seconds * speed / self->cell, 512.0);
	for (pass = 0; pass < 512u && left > 0.0; pass++)
	{
		const gdouble part = MIN (left, 1.0);
		gboolean      moved = FALSE;
		gdouble       most = 0.0;

		left -= part;
		memset (self->change, 0, 2u * n * sizeof (gdouble));
		for (i = 0; i < n; i++)
		{
			Column       *c = &self->columns[i];
			const gint    x = (gint) (i % self->n[0]);
			const gint    z = (gint) (i / self->n[0]);
			gdouble       over[8];
			gdouble       worst = 0.0;
			gdouble       sum = 0.0;
			gdouble       density;
			gdouble       goes;
			gboolean      begins = FALSE;
			guint         w;

			if (c->mass <= 0.0)
				continue;
			for (w = 0; w < 8; w++)
			{
				const gint    nx = x + ways[w][0];
				const gint    nz = z + ways[w][1];
				const gdouble d = self->cell * (w < 4 ? 1.0 : G_SQRT2);
				const gboolean out = nx < 0 || nz < 0 || nx >= (gint) self->n[0] || nz >= (gint) self->n[1];
				gdouble       drop;

				over[w] = 0.0;
				if (out && self->walls)
					continue;
				if (!out)
				{
					const Column *to = &self->columns[(guint) nz * self->n[0] + (guint) nx];

					/* nothing runs in under what stands there */
					if (to->roof > 0.0 && to->height >= to->roof - 0.002)
						continue;
				}
				drop = c->height - (out ? 0.0 : self->columns[(guint) nz * self->n[0] + (guint) nx].height);
				/* what sticks together stands upright as high as that; when it goes it
				 * goes to the slope of dry stuff */
				if (drop > MAX (starts * d + 2.5 * self->thinnest, upright))
					begins = TRUE;
				over[w] = MAX (drop - stops * d, 0.0);
				worst = MAX (worst, over[w]);
				sum += over[w];
			}
			if (!begins && !(c->moves && worst > 0.01 * self->cell && upright < self->cell))
			{
				c->moves = FALSE;
				continue;
			}
			c->moves = TRUE;
			/* half of the step makes it even; what goes several ways goes to each by
			 * its share */
			goes = MIN (0.45 * worst * part, c->height);
			most = MAX (most, goes / part);
			density = c->mass / c->height;
			for (w = 0; w < 8; w++)
			{
				const gint    nx = x + ways[w][0];
				const gint    nz = z + ways[w][1];
				const gdouble kg = goes * density * over[w] / sum;

				if (over[w] <= 0.0)
					continue;
				self->change[2u * i] -= kg;
				if (nx < 0 || nz < 0 || nx >= (gint) self->n[0] || nz >= (gint) self->n[1])
					self->lost += kg * self->cell * self->cell;
				else
				{
					const guint to = (guint) nz * self->n[0] + (guint) nx;

					self->change[2u * to + 1u] += kg;
					self->columns[to].moves = TRUE;
				}
			}
			moved = TRUE;
		}
		if (!moved)
		{
			self->restless = FALSE;
			break;
		}
		any = TRUE;
		for (i = 0; i < n; i++)
		{
			if (self->change[2u * i] < 0.0)
				put (self, &self->columns[i], self->change[2u * i]);
			if (self->change[2u * i + 1u] > 0.0)
				put (self, &self->columns[i], self->change[2u * i + 1u]);
		}
		if (most < self->thinnest)
		{
			/* what is thinner than two grains does not flow */
			for (i = 0; i < n; i++)
				self->columns[i].moves = FALSE;
			self->restless = FALSE;
			break;
		}
	}
	if (any)
		self->revision++;
	return any;
}

/* ==== asking ==== */

gdouble
lrg_heap_get_column (LrgHeap *self,
                     guint    column,
                     guint    row,
                     gdouble *out_mass)
{
	if (out_mass != NULL)
		*out_mass = 0.0;
	g_return_val_if_fail (LRG_IS_HEAP (self), 0.0);
	if (column >= self->n[0] || row >= self->n[1])
		return 0.0;
	if (out_mass != NULL)
		*out_mass = self->columns[row * self->n[0] + column].mass;
	return self->columns[row * self->n[0] + column].height;
}

gdouble
lrg_heap_get_height (LrgHeap *self,
                     gdouble  x,
                     gdouble  z)
{
	gdouble u;
	gdouble v;
	guint   i;
	guint   j;

	g_return_val_if_fail (LRG_IS_HEAP (self), 0.0);
	u = x / self->cell + 0.5 * (self->n[0] - 1u);
	v = z / self->cell + 0.5 * (self->n[1] - 1u);
	if (!(u >= 0.0 && v >= 0.0 && u <= self->n[0] - 1u && v <= self->n[1] - 1u))
		return 0.0;
	i = MIN ((guint) u, self->n[0] - 2u);
	j = MIN ((guint) v, self->n[1] - 2u);
	u -= i;
	v -= j;
	return (1.0 - v) * ((1.0 - u) * lrg_heap_get_column (self, i, j, NULL) + u * lrg_heap_get_column (self, i + 1u, j, NULL)) +
	       v * ((1.0 - u) * lrg_heap_get_column (self, i, j + 1u, NULL) + u * lrg_heap_get_column (self, i + 1u, j + 1u, NULL));
}

gdouble
lrg_heap_get_mass (LrgHeap *self,
                   gdouble *out_lost)
{
	gdouble sum = 0.0;
	guint   i;

	g_return_val_if_fail (LRG_IS_HEAP (self), 0.0);
	for (i = 0; i < self->n[0] * self->n[1]; i++)
		sum += self->columns[i].mass;
	if (out_lost != NULL)
		*out_lost = self->lost;
	return sum * self->cell * self->cell;
}

guint
lrg_heap_get_revision (LrgHeap *self)
{
	g_return_val_if_fail (LRG_IS_HEAP (self), 0);
	return self->revision;
}

/* ==== its past ==== */

void
lrg_heap_save_state (LrgHeap        *self,
                     LrgStateBuffer *buffer)
{
	guint i;

	g_return_if_fail (LRG_IS_HEAP (self) && LRG_IS_STATE_BUFFER (buffer));
	lrg_state_buffer_write_uint32 (buffer, self->n[0]);
	lrg_state_buffer_write_uint32 (buffer, self->n[1]);
	lrg_state_buffer_write_double (buffer, self->lost);
	/* a fiftieth of a millimetre and of a kilogram are as fine as anybody sees */
	for (i = 0; i < self->n[0] * self->n[1]; i++)
	{
		lrg_state_buffer_write_float (buffer, (gfloat) self->columns[i].mass);
		lrg_state_buffer_write_float (buffer, (gfloat) self->columns[i].height);
		lrg_state_buffer_write_float (buffer, (gfloat) self->columns[i].borne);
	}
}

gboolean
lrg_heap_load_state (LrgHeap         *self,
                     LrgStateBuffer  *buffer,
                     GError         **error)
{
	g_autofree Column *columns = NULL;
	gdouble            lost;
	gboolean           good = TRUE;
	guint              n[2];
	guint              i;

	g_return_val_if_fail (LRG_IS_HEAP (self) && LRG_IS_STATE_BUFFER (buffer), FALSE);
	n[0] = lrg_state_buffer_read_uint32 (buffer);
	n[1] = lrg_state_buffer_read_uint32 (buffer);
	lost = lrg_state_buffer_read_double (buffer);
	if (!lrg_state_buffer_check (buffer, error))
		return FALSE;
	if (n[0] == self->n[0] && n[1] == self->n[1])
	{
		columns = g_new0 (Column, n[0] * n[1]);
		for (i = 0; i < n[0] * n[1]; i++)
		{
			columns[i].mass = lrg_state_buffer_read_float (buffer);
			columns[i].height = lrg_state_buffer_read_float (buffer);
			columns[i].borne = lrg_state_buffer_read_float (buffer);
			/* no higher than lrg_heap_fill() goes, of nothing denser than there is */
			good = good && columns[i].mass >= 0.0 && columns[i].height >= 0.0 && columns[i].borne >= 0.0 && columns[i].mass <= 1e9 &&
			       columns[i].height <= HIGHEST && isfinite (columns[i].borne) && (columns[i].mass > 0.0) == (columns[i].height > 0.0);
		}
		if (!lrg_state_buffer_check (buffer, error))
			return FALSE;
	}
	if (columns == NULL || !good || !isfinite (lost))
	{
		g_set_error_literal (error, LRG_FASTENING_ERROR, LRG_FASTENING_ERROR_INVALID, "this is not the state of such a heap");
		return FALSE;
	}
	memcpy (self->columns, columns, n[0] * n[1] * sizeof (Column));
	self->lost = lost;
	touched (self);
	return TRUE;
}
