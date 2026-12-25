/* lrg-deck-water.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgDeckWater: a level surface that follows the swing of the lowest wave a basin
 * has, w2 = pi g / L tanh (pi h / L), over a flat floor.  Over the sides it goes
 * as over a broad weir, through holes as through orifices.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-deck-water.h"

#define COLUMNS (10)      /* a side */
#define SIDES   (8)       /* places along each side */

struct _LrgDeckWater
{
	GObject parent_instance;

	gdouble min[3];
	gdouble max[3];
	gdouble scuppers;
	gdouble pump;

	gdouble volume;
	gdouble slope[2];     /* of the surface, along x and z of the boat */
	gdouble swing[2];     /* its speed */
	gdouble middle;       /* height of the surface's plane at the middle */
	gdouble center[3];
	gdouble over;
	gdouble through;
	gdouble off;
	gdouble inflow;
	gdouble place[3];
	gdouble beside[4];    /* the level outside each side, in the boat's frame */
	gboolean afloat;      /* there is water at some side */
	gboolean under;       /* and over all of the rim */
	gboolean tipped;      /* on its side or upside down: a room that holds nothing */
	gboolean wet;         /* the middle of the room is below the water outside */
};

G_DEFINE_FINAL_TYPE (LrgDeckWater, lrg_deck_water, G_TYPE_OBJECT)

static void
lrg_deck_water_class_init (LrgDeckWaterClass *klass)
{
	(void) klass;
}

static void
lrg_deck_water_init (LrgDeckWater *self)
{
	(void) self;
}

static gdouble
size_of (LrgDeckWater *self,
         guint         axis)
{
	return self->max[axis] - self->min[axis];
}

static gdouble
room (LrgDeckWater *self)
{
	return size_of (self, 0) * size_of (self, 1) * size_of (self, 2);
}

/* Depth of the water in the middle of a column when the plane is at @middle. */
static gdouble
column (LrgDeckWater *self,
        guint         i,
        guint         j,
        gdouble       middle)
{
	const gdouble x = ((i + 0.5) / COLUMNS - 0.5) * size_of (self, 0);
	const gdouble z = ((j + 0.5) / COLUMNS - 0.5) * size_of (self, 2);

	return MAX (middle + self->slope[0] * x + self->slope[1] * z, 0.0);
}

/* The height of the plane that holds the volume, and the middle of the water. */
static void
settle (LrgDeckWater *self)
{
	const gdouble area = size_of (self, 0) * size_of (self, 2);
	const gdouble part = area / (COLUMNS * COLUMNS);
	const gdouble most = fabs (self->slope[0]) * size_of (self, 0) + fabs (self->slope[1]) * size_of (self, 2);
	gdouble       lo = -most;
	gdouble       hi = self->volume / area + most;
	gdouble       sum = 0.0;
	guint         round;
	guint         i, j;

	for (round = 0; round < 28; round++)
	{
		const gdouble h = 0.5 * (lo + hi);
		gdouble       v = 0.0;

		for (j = 0; j < COLUMNS; j++)
			for (i = 0; i < COLUMNS; i++)
				v += column (self, i, j, h);
		if (v * part > self->volume)
			hi = h;
		else
			lo = h;
	}
	self->middle = 0.5 * (lo + hi);
	memset (self->center, 0, sizeof self->center);
	for (j = 0; j < COLUMNS; j++)
		for (i = 0; i < COLUMNS; i++)
		{
			const gdouble d = column (self, i, j, self->middle);

			sum += d;
			self->center[0] += d * ((i + 0.5) / COLUMNS - 0.5) * size_of (self, 0);
			self->center[1] += 0.5 * d * d;
			self->center[2] += d * ((j + 0.5) / COLUMNS - 0.5) * size_of (self, 2);
		}
	if (sum > 0.0)
		for (i = 0; i < 3; i++)
			self->center[i] /= sum;
	self->center[0] += 0.5 * (self->min[0] + self->max[0]);
	self->center[1] += self->min[1];
	self->center[2] += 0.5 * (self->min[2] + self->max[2]);
}

LrgDeckWater *
lrg_deck_water_new (const gfloat *min,
                    const gfloat *max)
{
	LrgDeckWater *self;
	guint         k;

	g_return_val_if_fail (min != NULL && max != NULL, NULL);
	self = g_object_new (LRG_TYPE_DECK_WATER, NULL);
	for (k = 0; k < 3; k++)
	{
		const gdouble a = isfinite (min[k]) ? CLAMP (min[k], -1e4f, 1e4f) : 0.0;
		const gdouble b = isfinite (max[k]) ? CLAMP (max[k], -1e4f, 1e4f) : 0.0;

		self->min[k] = MIN (a, b);
		self->max[k] = MAX (MAX (a, b), self->min[k] + 0.01);
	}
	settle (self);
	return self;
}

void
lrg_deck_water_set_openings (LrgDeckWater *self,
                             gfloat        scuppers,
                             gfloat        pump)
{
	g_return_if_fail (LRG_IS_DECK_WATER (self));
	self->scuppers = isfinite (scuppers) ? CLAMP (scuppers, 0.0f, 100.0f) : 0.0;
	self->pump = isfinite (pump) ? CLAMP (pump, 0.0f, 100.0f) : 0.0;
}

void
lrg_deck_water_add (LrgDeckWater *self,
                    gdouble       volume)
{
	g_return_if_fail (LRG_IS_DECK_WATER (self));
	if (!isfinite (volume))
		return;
	self->volume = CLAMP (self->volume + volume, 0.0, room (self));
	settle (self);
}

/* Broad weir: 1.705 h^1.5 a metre, m3/s (critical flow, (2/3)^1.5 g^1/2). */
static gdouble
weir (gdouble h)
{
	return h > 0.0 ? 1.705 * h * sqrt (h) : 0.0;
}

void
lrg_deck_water_advance (LrgDeckWater     *self,
                        const gfloat     *matrix,
                        const gfloat     *velocity,
                        const gfloat     *acceleration,
                        gfloat            gravity,
                        LrgDeckWaterFunc  around,
                        gpointer          user_data,
                        gfloat            dt)
{
	const gfloat *m = matrix;
	gdouble       felt[3];
	gdouble       in = 0.0;
	gdouble       out = 0.0;
	gdouble       outside = 0.0;
	guint         n_outside = 0;
	guint         wet_sides = 0;
	guint         n_under = 0;
	guint         k, i, side;

	g_return_if_fail (LRG_IS_DECK_WATER (self));
	g_return_if_fail (matrix != NULL && velocity != NULL && acceleration != NULL);
	if (!(dt > 0.0f) || !isfinite (dt))
		return;
	dt = MIN (dt, 0.25f);
	for (k = 0; k < 16; k++)
		if (!isfinite (m[k]))
			return;
	gravity = isfinite (gravity) ? CLAMP (gravity, 0.1f, 100.0f) : 9.81f;

	/* what pulls at the water, seen from the boat */
	for (k = 0; k < 3; k++)
	{
		gdouble a = 0.0;

		for (i = 0; i < 3; i++)
			a += m[k * 4 + i] * ((i == 1 ? -gravity : 0.0) - (isfinite (acceleration[i]) ? CLAMP (acceleration[i], -50.0f, 50.0f) : 0.0));
		felt[k] = a;
	}
	for (k = 0; k < 2; k++)
	{
		const guint   axis = k * 2;
		const gdouble length = size_of (self, axis);
		const gdouble deep = MAX (self->volume / (size_of (self, 0) * size_of (self, 2)), 0.005);
		const gdouble down = MAX (-felt[1], 0.2 * gravity);
		/* a surface stands square to what pulls */
		const gdouble want = CLAMP (felt[axis] / down, -2.0, 2.0);
		const gdouble w2 = G_PI * down / length * tanh (G_PI * deep / length);
		const gdouble damp = 0.3 * sqrt (w2);     /* bores and walls take it in some swings: an estimate */

		self->swing[k] = (self->swing[k] + dt * w2 * (want - self->slope[k])) / (1.0 + dt * damp + dt * dt * w2);
		self->slope[k] = CLAMP (self->slope[k] + dt * self->swing[k], -2.0, 2.0);
	}
	settle (self);

	/* over the sides */
	self->inflow = 0.0;
	memset (self->place, 0, sizeof self->place);
	for (side = 0; side < 4; side++)
	{
		const guint   across = side < 2 ? 0 : 2;
		const guint   along = 2 - across;
		const gdouble sign = side % 2 ? 1.0 : -1.0;
		const gdouble width = size_of (self, along) / SIDES;
		gdouble       level = 0.0;
		guint         n = 0;

		for (i = 0; i < SIDES; i++)
		{
			gdouble local[3];
			gfloat  world[3];
			gfloat  v[3] = { 0.0f, 0.0f, 0.0f };
			gdouble inside;
			gdouble q;
			gdouble y;

			local[1] = self->max[1];
			/* just outside */
			local[across] = side % 2 ? self->max[across] + 0.02 : self->min[across] - 0.02;
			local[along] = self->min[along] + (i + 0.5) * width;
			for (k = 0; k < 3; k++)
				world[k] = (gfloat) (m[k] * local[0] + m[4 + k] * local[1] + m[8 + k] * local[2] + m[12 + k]);
			inside = lrg_deck_water_get_level (self, (gfloat) local[0], (gfloat) local[2]) - self->max[1];
			y = around != NULL ? around (world, v, user_data) : -G_MAXFLOAT;
			if (y > -1e6 && isfinite (y))
			{
				gdouble run = 0.0;
				gdouble head;

				outside += y;
				n_outside++;
				n_under += y > world[1] ? 1 : 0;
				/* straight up in the boat, as far as it is not on its side */
				level += self->max[1] + CLAMP ((y - world[1]) / MAX (m[5], 0.3f), -1e4, 1e4);
				n++;
				/* water that runs at the side climbs it by v2 / 2g */
				for (k = 0; k < 3; k++)
					run += -sign * m[across * 4 + k] * ((isfinite (v[k]) ? v[k] : 0.0f) - (isfinite (velocity[k]) ? velocity[k] : 0.0f));
				head = y - world[1] + (y > world[1] - 0.5 && run > 0.0 ? MIN (run * run / (2.0 * gravity), 1.0) : 0.0);
				q = weir (head) - weir (MAX (inside, 0.0));
				if (q > 0.0)
				{
					in += q * width;
					for (k = 0; k < 3; k++)
						self->place[k] += q * width * local[k];
				}
				else
					out -= q * width;
			}
			else
				out += weir (inside) * width;
		}
		self->beside[side] = n > 0 ? level / n : self->min[1] - 1.0;
		wet_sides += n > 0 ? 1 : 0;
	}
	self->under = n_under == 4 * SIDES;
	self->afloat = wet_sides > 0 && m[5] > 0.2f;
	{
		gdouble middle = m[13];

		for (k = 0; k < 3; k++)
			middle += 0.5 * m[k * 4 + 1] * (self->min[k] + self->max[k]);
		self->wet = n_outside > 0 && outside / n_outside > middle;
	}
	/* A boat on its side keeps nothing out, and nothing in: the water of the sea
	 * goes through it.  What is still in it when it tips runs off. */
	if (m[5] <= 0.2f)
	{
		self->tipped = TRUE;
		in = 0.0;
		out = self->volume / 0.5;
	}
	else if (self->tipped)
	{
		/* turned up again under water, it is full of it */
		self->tipped = FALSE;
		if (self->under)
		{
			self->over += room (self) - self->volume;
			self->volume = room (self);
		}
	}
	if (in > 0.0)
		for (k = 0; k < 3; k++)
			self->place[k] /= in;
	{
		const gdouble before = self->volume;
		gdouble       come = MIN (in * dt, room (self) - self->volume);
		gdouble       hole = 0.0;
		gdouble       gone;

		self->inflow = in;
		self->volume += come;
		self->over += come;
		if (self->scuppers > 0.0 && !self->tipped)
		{
			const gdouble floor_y = m[1] * 0.5 * (self->min[0] + self->max[0]) + m[5] * self->min[1] + m[9] * 0.5 * (self->min[2] + self->max[2]) + m[13];
			const gdouble own = floor_y + MAX (self->middle, 0.0);
			const gdouble other = n_outside > 0 ? MAX (outside / n_outside, floor_y) : floor_y;
			const gdouble area = size_of (self, 0) * size_of (self, 2);
			/* an orifice, no further than to the same height */
			const gdouble q = 0.62 * self->scuppers * sqrt (2.0 * gravity * fabs (other - own)) * dt;

			hole = other > own ? MIN (q, (other - own) * area) : -MIN (q, (own - other) * area);
			hole = CLAMP (hole, -self->volume, room (self) - self->volume);
			self->volume += hole;
			if (hole > 0.0)
				self->through += hole;
		}
		gone = MIN ((out + self->pump) * dt, self->volume);
		self->volume -= gone;
		self->off += gone + MAX (-hole, 0.0);
		if (self->volume != before)
			settle (self);
	}
}

gdouble
lrg_deck_water_get_volume (LrgDeckWater *self)
{
	g_return_val_if_fail (LRG_IS_DECK_WATER (self), 0.0);
	return self->volume;
}

void
lrg_deck_water_get_passed (LrgDeckWater *self,
                           gdouble      *out_over,
                           gdouble      *out_through,
                           gdouble      *out_off)
{
	g_return_if_fail (LRG_IS_DECK_WATER (self));
	if (out_over != NULL)
		*out_over = self->over;
	if (out_through != NULL)
		*out_through = self->through;
	if (out_off != NULL)
		*out_off = self->off;
}

gfloat
lrg_deck_water_get_inflow (LrgDeckWater *self,
                           gfloat       *out_place)
{
	guint k;

	g_return_val_if_fail (LRG_IS_DECK_WATER (self), 0.0f);
	if (out_place != NULL)
		for (k = 0; k < 3; k++)
			out_place[k] = (gfloat) self->place[k];
	return (gfloat) self->inflow;
}

gboolean
lrg_deck_water_get_center (LrgDeckWater *self,
                           gfloat       *out)
{
	guint k;

	g_return_val_if_fail (LRG_IS_DECK_WATER (self), FALSE);
	g_return_val_if_fail (out != NULL, FALSE);
	for (k = 0; k < 3; k++)
		out[k] = (gfloat) self->center[k];
	return self->volume > 0.0;
}

gdouble
lrg_deck_water_get_kept_out (LrgDeckWater *self,
                             gfloat       *out)
{
	const gdouble part = LRG_IS_DECK_WATER (self) ? size_of (self, 0) * size_of (self, 2) / (COLUMNS * COLUMNS) : 0.0;
	gdouble       sum = 0.0;
	gdouble       c[3] = { 0.0, 0.0, 0.0 };
	guint         i, j, k;

	g_return_val_if_fail (LRG_IS_DECK_WATER (self), 0.0);
	g_return_val_if_fail (out != NULL, 0.0);
	out[0] = out[1] = out[2] = 0.0f;
	if (self->under || self->tipped)
	{
		/* Under water what is in it weighs nothing; and tipped over there is only
		 * the rest that runs off. */
		if (self->tipped)
		{
			for (k = 0; k < 3; k++)
				out[k] = (gfloat) self->center[k];
			return self->wet ? self->volume : 0.0;
		}
		for (k = 0; k < 3; k++)
			out[k] = (gfloat) (0.5 * (self->min[k] + self->max[k]));
		return room (self);
	}
	if (!self->afloat)
		return 0.0;
	for (j = 0; j < COLUMNS; j++)
		for (i = 0; i < COLUMNS; i++)
		{
			const gdouble u = (i + 0.5) / COLUMNS;
			const gdouble v = (j + 0.5) / COLUMNS;
			const gdouble mean = 0.25 * (self->beside[0] + self->beside[1] + self->beside[2] + self->beside[3]);
			const gdouble level = mean + (self->beside[1] - self->beside[0]) * (u - 0.5) + (self->beside[3] - self->beside[2]) * (v - 0.5);
			const gdouble d = CLAMP (level - self->min[1], 0.0, size_of (self, 1));

			sum += d;
			c[0] += d * (self->min[0] + u * size_of (self, 0));
			c[1] += d * (self->min[1] + 0.5 * d);
			c[2] += d * (self->min[2] + v * size_of (self, 2));
		}
	if (!(sum > 0.0))
		return 0.0;
	for (k = 0; k < 3; k++)
		out[k] = (gfloat) (c[k] / sum);
	return sum * part;
}

gfloat
lrg_deck_water_get_level (LrgDeckWater *self,
                          gfloat        x,
                          gfloat        z)
{
	gdouble y;

	g_return_val_if_fail (LRG_IS_DECK_WATER (self), 0.0f);
	if (!isfinite (x) || !isfinite (z) || !(self->volume > 0.0))
		return (gfloat) self->min[1];
	y = self->middle + self->slope[0] * (x - 0.5 * (self->min[0] + self->max[0])) + self->slope[1] * (z - 0.5 * (self->min[2] + self->max[2]));
	return (gfloat) (self->min[1] + MAX (y, 0.0));
}
