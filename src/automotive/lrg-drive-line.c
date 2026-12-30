/* lrg-drive-line.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The way that somebody drives.
 *
 * It is a row of places that are evenly far apart, about a metre.  They come from a
 * Catmull-Rom curve through the points that were given, in its centripetal form (Yuksel and
 * others, "Parameterization and applications of Catmull-Rom curves", 2011), which makes no
 * loops.  Its bend is that of the circle through three places.
 *
 * A racing line is the one that bends the least between the edges: the places move to the
 * sides until the sum of the squares of their second differences is as small as it gets.
 * That is worked out with few places first and then with more, or a long bend would take
 * thousands of rounds.
 *
 * Nothing here uses more than square roots, so each machine drives the same line.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-drive-line.h"

#define PIECE   32u             /* places come in such groups: a racing line begins with one of each */
#define MOST    65536u          /* places */
#define LONGEST 200000.0        /* m */
#define FARTHEST 1e7            /* m: more is no place */
#define ROUNDS  240u            /* of a racing line, for each fineness: within 2 % of what 4000 make of an oval */
#define LOOKS   25.0            /* m around the last place */
#define GRAVITY 9.80665

typedef struct
{
	gdouble at[3];
	gdouble way[2];         /* x and z */
	gdouble bend;
	gdouble width;
	gdouble limit;          /* m/s; 0: none */
	gdouble speed;
} Place;

struct _LrgDriveLine
{
	GObject  parent_instance;
	Place   *places;
	guint    n;             /* of a closed one: without the first once more */
	gboolean closed;
	gboolean planned;
	gdouble  step;          /* m */
};

G_DEFINE_QUARK (lrg-drive-line-error-quark, lrg_drive_line_error)
G_DEFINE_FINAL_TYPE (LrgDriveLine, lrg_drive_line, G_TYPE_OBJECT)

/* what a point brings along: x, y, z, width, limit */
#define PARTS 5u

/* the place @i, round and round or held at the ends */
static guint
get_index (const LrgDriveLine *self,
           gint                i)
{
	const gint n = (gint) self->n;

	if (self->closed)
		return (guint) (((i % n) + n) % n);
	return (guint) CLAMP (i, 0, n - 1);
}

/* directions and bends, once the places are where they are */
static void
measure (LrgDriveLine *self)
{
	g_autofree gdouble *bends = g_new0 (gdouble, self->n);
	guint               i;

	for (i = 0; i < self->n; i++)
	{
		const Place  *a = &self->places[get_index (self, (gint) i - 2)];
		const Place  *b = &self->places[i];
		const Place  *c = &self->places[get_index (self, (gint) i + 2)];
		const gdouble ab[2] = { b->at[0] - a->at[0], b->at[2] - a->at[2] };
		const gdouble bc[2] = { c->at[0] - b->at[0], c->at[2] - b->at[2] };
		const gdouble ac[2] = { c->at[0] - a->at[0], c->at[2] - a->at[2] };
		const gdouble long_ac = sqrt (ac[0] * ac[0] + ac[1] * ac[1]);
		const gdouble all = sqrt (ab[0] * ab[0] + ab[1] * ab[1]) * sqrt (bc[0] * bc[0] + bc[1] * bc[1]) * long_ac;

		if (long_ac > 1e-9)
		{
			self->places[i].way[0] = ac[0] / long_ac;
			self->places[i].way[1] = ac[1] / long_ac;
		}
		else if (i > 0)
			memcpy (self->places[i].way, self->places[i - 1].way, sizeof self->places[i].way);
		bends[i] = all > 1e-12 ? 2.0 * (ab[0] * bc[1] - ab[1] * bc[0]) / all : 0.0;
	}
	if (!self->closed && self->n > 4u)
	{
		/* the ends have no circle of their own */
		bends[0] = bends[1] = bends[2];
		bends[self->n - 1] = bends[self->n - 2] = bends[self->n - 3];
	}
	for (i = 0; i < self->n; i++)
		self->places[i].bend = 0.25 * bends[get_index (self, (gint) i - 1)] + 0.5 * bends[i] + 0.25 * bends[get_index (self, (gint) i + 1)];
}

/* Evenly spaced places along a row of points that are straight lines apart; the first one is
 * not repeated at the end of a closed row.  @fits: how long a step is to be. */
static LrgDriveLine *
new_from_row (const gdouble  *row,
              guint           n,
              gboolean        closed,
              gdouble         fits,
              GError        **error)
{
	g_autofree gdouble *far_along = g_new0 (gdouble, n + 1u);
	LrgDriveLine       *self;
	const guint         pieces = closed ? n : n - 1u;
	gdouble             length, count;
	guint               i, k, at = 0;

	for (i = 0; i < pieces; i++)
	{
		const gdouble *a = &row[PARTS * i], *b = &row[PARTS * ((i + 1u) % n)];
		const gdouble  dx = b[0] - a[0], dz = b[2] - a[2];

		far_along[i + 1u] = far_along[i] + sqrt (dx * dx + dz * dz);
	}
	length = far_along[pieces];
	if (!(length >= 1.0) || length > LONGEST)
	{
		g_set_error (error, LRG_DRIVE_LINE_ERROR, LRG_DRIVE_LINE_ERROR_BOUNDS, "a line of %g m: it has to be 1 to %g m long", length, LONGEST);
		return NULL;
	}
	count = floor (length / fits / PIECE + 0.5);
	count = CLAMP (count, 2.0, (gdouble) (MOST / PIECE));

	self = (LrgDriveLine *) g_object_new (LRG_TYPE_DRIVE_LINE, NULL);
	self->closed = closed;
	self->n = (guint) count * PIECE + (closed ? 0u : 1u);
	self->step = length / (count * PIECE);
	self->places = g_new0 (Place, self->n);
	for (i = 0; i < self->n; i++)
	{
		const gdouble  want = MIN (self->step * i, length);
		const gdouble *a, *b;
		gdouble        share;

		while (at + 1u < pieces && far_along[at + 1u] < want)
			at++;
		a = &row[PARTS * at];
		b = &row[PARTS * ((at + 1u) % n)];
		share = far_along[at + 1u] > far_along[at] ? CLAMP ((want - far_along[at]) / (far_along[at + 1u] - far_along[at]), 0.0, 1.0) : 0.0;
		for (k = 0; k < 3; k++)
			self->places[i].at[k] = a[k] + share * (b[k] - a[k]);
		self->places[i].width = a[3] + share * (b[3] - a[3]);
		/* a limit holds up to the next point */
		self->places[i].limit = a[4];
	}
	measure (self);
	return self;
}

/* a curve through points with their parts */
static LrgDriveLine *
new_through (const gdouble  *points,
             guint           n,
             gboolean        closed,
             GError        **error)
{
	g_autoptr(GArray) row = g_array_new (FALSE, FALSE, sizeof (gdouble));
	const guint       pieces = closed ? n : n - 1u;
	guint             i, j, k;

	if (n < (closed ? 3u : 2u))
	{
		g_set_error (error, LRG_DRIVE_LINE_ERROR, LRG_DRIVE_LINE_ERROR_POINTS, "%u points: a line needs 2, and one that is closed 3", n);
		return NULL;
	}
	for (i = 0; i < n; i++)
	{
		for (k = 0; k < 3; k++)
			if (!isfinite (points[PARTS * i + k]) || fabs (points[PARTS * i + k]) > FARTHEST)
			{
				g_set_error (error, LRG_DRIVE_LINE_ERROR, LRG_DRIVE_LINE_ERROR_POINTS, "point %u is no place", i);
				return NULL;
			}
		if (!(points[PARTS * i + 3] >= 0.5) || points[PARTS * i + 3] > 1000.0)
		{
			g_set_error (error, LRG_DRIVE_LINE_ERROR, LRG_DRIVE_LINE_ERROR_BOUNDS, "a width of %g m at point %u: it has to be 0.5 to 1000 m", points[PARTS * i + 3], i);
			return NULL;
		}
		if (!isfinite (points[PARTS * i + 4]) || points[PARTS * i + 4] < 0.0)
		{
			g_set_error (error, LRG_DRIVE_LINE_ERROR, LRG_DRIVE_LINE_ERROR_BOUNDS, "a limit of %g m/s at point %u", points[PARTS * i + 4], i);
			return NULL;
		}
	}
	for (i = 0; i < pieces; i++)
	{
		const gdouble *p[4];
		gdouble        t[4], ends[2][PARTS], length;
		guint          steps;

		p[1] = &points[PARTS * i];
		p[2] = &points[PARTS * ((i + 1u) % n)];
		length = sqrt ((p[2][0] - p[1][0]) * (p[2][0] - p[1][0]) + (p[2][2] - p[1][2]) * (p[2][2] - p[1][2]));
		if (length < 0.01)
		{
			g_set_error (error, LRG_DRIVE_LINE_ERROR, LRG_DRIVE_LINE_ERROR_POINTS, "point %u is where the next one is", i);
			return NULL;
		}
		if (length > LONGEST)
		{
			g_set_error (error, LRG_DRIVE_LINE_ERROR, LRG_DRIVE_LINE_ERROR_BOUNDS, "%g m from point %u to the next", length, i);
			return NULL;
		}
		/* beyond an open end it goes on as it came */
		for (k = 0; k < PARTS; k++)
		{
			ends[0][k] = 2.0 * p[1][k] - p[2][k];
			ends[1][k] = 2.0 * p[2][k] - p[1][k];
		}
		p[0] = closed || i > 0 ? &points[PARTS * ((i + n - 1u) % n)] : ends[0];
		p[3] = closed || i + 2u < n ? &points[PARTS * ((i + 2u) % n)] : ends[1];
		t[0] = 0.0;
		for (j = 1; j < 4; j++)
		{
			const gdouble dx = p[j][0] - p[j - 1][0], dz = p[j][2] - p[j - 1][2];

			t[j] = t[j - 1] + MAX (sqrt (sqrt (dx * dx + dz * dz)), 0.05);
		}
		steps = (guint) CLAMP (ceil (length / 0.25), 8.0, 4096.0);
		for (j = 0; j < steps; j++)
		{
			const gdouble u = t[1] + (t[2] - t[1]) * j / steps;
			gdouble       place[PARTS];

			for (k = 0; k < 3; k++)
			{
				const gdouble a1 = ((t[1] - u) * p[0][k] + (u - t[0]) * p[1][k]) / (t[1] - t[0]);
				const gdouble a2 = ((t[2] - u) * p[1][k] + (u - t[1]) * p[2][k]) / (t[2] - t[1]);
				const gdouble a3 = ((t[3] - u) * p[2][k] + (u - t[2]) * p[3][k]) / (t[3] - t[2]);
				const gdouble b1 = ((t[2] - u) * a1 + (u - t[0]) * a2) / (t[2] - t[0]);
				const gdouble b2 = ((t[3] - u) * a2 + (u - t[1]) * a3) / (t[3] - t[1]);

				place[k] = ((t[2] - u) * b1 + (u - t[1]) * b2) / (t[2] - t[1]);
			}
			place[3] = p[1][3] + (p[2][3] - p[1][3]) * j / steps;
			place[4] = p[1][4];
			g_array_append_vals (row, place, PARTS);
		}
	}
	if (!closed)
		g_array_append_vals (row, &points[PARTS * (n - 1u)], PARTS);
	return new_from_row ((const gdouble *) (gconstpointer) row->data, row->len / PARTS, closed, 1.0, error);
}

LrgDriveLine *
lrg_drive_line_new (const gfloat  *points,
                    gsize          n_floats,
                    gboolean       closed,
                    gdouble        width,
                    GError       **error)
{
	g_autofree gdouble *all = NULL;
	gsize               i, k;

	g_return_val_if_fail (points != NULL || n_floats == 0, NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	if (n_floats % 3u != 0 || n_floats / 3u > MOST)
	{
		g_set_error (error, LRG_DRIVE_LINE_ERROR, LRG_DRIVE_LINE_ERROR_POINTS, "%" G_GSIZE_FORMAT " numbers are no points: 3 for each, and %u points at most", n_floats, MOST);
		return NULL;
	}
	all = g_new0 (gdouble, n_floats / 3u * PARTS + 1u);
	for (i = 0; i < n_floats / 3u; i++)
	{
		for (k = 0; k < 3; k++)
			all[PARTS * i + k] = (gdouble) points[3u * i + k];
		all[PARTS * i + 3] = width;
	}
	return new_through (all, (guint) (n_floats / 3u), closed, error);
}

LrgDriveLine *
lrg_drive_line_new_from_road (const LrgRoad  *road,
                              GError        **error)
{
	g_autofree gdouble *all = NULL;
	guint               n, i;

	g_return_val_if_fail (road != NULL, NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	n = lrg_road_get_waypoint_count (road);
	all = g_new0 (gdouble, (gsize) n * PARTS + 1u);
	for (i = 0; i < n; i++)
	{
		const LrgRoadWaypoint *point = lrg_road_get_waypoint (road, i);

		all[PARTS * i + 0] = (gdouble) point->x;
		all[PARTS * i + 1] = (gdouble) point->y;
		all[PARTS * i + 2] = (gdouble) point->z;
		all[PARTS * i + 3] = (gdouble) point->width;
		all[PARTS * i + 4] = (gdouble) point->speed_limit;
	}
	return new_through (all, n, FALSE, error);
}

/* the same line with its places moved to the right by @aside of each; evenly spaced again */
static LrgDriveLine *
new_moved (LrgDriveLine  *self,
           const gdouble *aside)
{
	g_autofree gdouble *row = g_new0 (gdouble, (gsize) self->n * PARTS);
	LrgDriveLine       *moved;
	guint               i;

	for (i = 0; i < self->n; i++)
	{
		const Place *place = &self->places[i];

		row[PARTS * i + 0] = place->at[0] - place->way[1] * aside[i];
		row[PARTS * i + 1] = place->at[1];
		row[PARTS * i + 2] = place->at[2] + place->way[0] * aside[i];
		row[PARTS * i + 3] = place->width;
		row[PARTS * i + 4] = place->limit;
	}
	moved = new_from_row (row, self->n, self->closed, self->step, NULL);
	/* pushed together to nothing: there is no such line */
	return moved != NULL ? moved : (LrgDriveLine *) g_object_ref (self);
}

LrgDriveLine *
lrg_drive_line_copy (LrgDriveLine *self)
{
	LrgDriveLine *copy;

	g_return_val_if_fail (LRG_IS_DRIVE_LINE (self), NULL);

	copy = (LrgDriveLine *) g_object_new (LRG_TYPE_DRIVE_LINE, NULL);
	copy->places = (Place *) g_memdup2 (self->places, sizeof (Place) * self->n);
	copy->n = self->n;
	copy->closed = self->closed;
	copy->planned = self->planned;
	copy->step = self->step;
	return copy;
}

LrgDriveLine *
lrg_drive_line_new_racing (LrgDriveLine *self,
                           gdouble       margin)
{
	g_autofree gdouble *aside = NULL;
	guint               every;

	g_return_val_if_fail (LRG_IS_DRIVE_LINE (self), NULL);
	g_return_val_if_fail (isfinite (margin), NULL);

	aside = g_new0 (gdouble, self->n);
	for (every = PIECE; every > 0; every /= 2u)
	{
		const gint  jump = (gint) every;
		guint       round, i, k;

		for (round = 0; round < ROUNDS; round++)
			for (i = self->closed ? 0u : every; i < (self->closed ? self->n : self->n - every); i += every)
			{
				const Place *place = &self->places[i];
				const gdouble most = MAX (0.5 * place->width - margin, 0.0);
				gdouble       want[2] = { 0.0, 0.0 };

				for (k = 0; k < 4; k++)
				{
					static const gint    steps[4] = { -1, 1, -2, 2 };
					static const gdouble share[4] = { 4.0 / 6.0, 4.0 / 6.0, -1.0 / 6.0, -1.0 / 6.0 };
					const guint          j = get_index (self, (gint) i + steps[k] * jump);
					const Place         *other = &self->places[j];

					want[0] += share[k] * (other->at[0] - other->way[1] * aside[j]);
					want[1] += share[k] * (other->at[2] + other->way[0] * aside[j]);
				}
				/* only the way to the side counts */
				aside[i] = CLAMP ((want[1] - place->at[2]) * place->way[0] - (want[0] - place->at[0]) * place->way[1], -most, most);
			}
		/* those between begin where the line of their neighbours is */
		if (every > 1u)
			for (i = every / 2u; i < self->n; i += every)
			{
				const gdouble most = MAX (0.5 * self->places[i].width - margin, 0.0);

				aside[i] = CLAMP (0.5 * (aside[i - every / 2u] + aside[get_index (self, (gint) (i + every / 2u))]), -most, most);
			}
	}
	return new_moved (self, aside);
}

LrgDriveLine *
lrg_drive_line_new_beside (LrgDriveLine *self,
                           gdouble       right)
{
	g_autofree gdouble *aside = NULL;
	guint               i;

	g_return_val_if_fail (LRG_IS_DRIVE_LINE (self), NULL);
	g_return_val_if_fail (isfinite (right), NULL);

	aside = g_new0 (gdouble, self->n);
	for (i = 0; i < self->n; i++)
	{
		const gdouble bend = self->places[i].bend;

		/* on the inside of a bend never beyond its middle, where the line would turn back */
		aside[i] = bend * right > 0.9 ? 0.9 / bend : right;
	}
	return new_moved (self, aside);
}

gdouble
lrg_drive_line_get_length (LrgDriveLine *self)
{
	g_return_val_if_fail (LRG_IS_DRIVE_LINE (self), 0.0);

	return self->step * (self->closed ? self->n : self->n - 1u);
}

gboolean
lrg_drive_line_get_closed (LrgDriveLine *self)
{
	g_return_val_if_fail (LRG_IS_DRIVE_LINE (self), FALSE);

	return self->closed;
}

/* a distance on the line: round and round, or from one end to the other */
static gdouble
wrap (LrgDriveLine *self,
      gdouble       distance)
{
	const gdouble length = lrg_drive_line_get_length (self);

	if (!isfinite (distance))
		return 0.0;
	if (!self->closed)
		return CLAMP (distance, 0.0, length);
	distance -= floor (distance / length) * length;
	return distance < length ? distance : 0.0;
}

void
lrg_drive_line_sample (LrgDriveLine      *self,
                       gdouble            distance,
                       LrgDriveLinePoint *out)
{
	const Place *a, *b;
	gdouble      share, size;
	guint        i, k;

	g_return_if_fail (LRG_IS_DRIVE_LINE (self));
	g_return_if_fail (out != NULL);

	memset (out, 0, sizeof *out);
	out->distance = distance = wrap (self, distance);
	i = MIN ((guint) (distance / self->step), self->n - 1u);
	share = CLAMP (distance / self->step - i, 0.0, 1.0);
	a = &self->places[i];
	b = &self->places[get_index (self, (gint) i + 1)];
	for (k = 0; k < 3; k++)
		out->position[k] = a->at[k] + share * (b->at[k] - a->at[k]);
	out->way[0] = a->way[0] + share * (b->way[0] - a->way[0]);
	out->way[2] = a->way[1] + share * (b->way[1] - a->way[1]);
	size = sqrt (out->way[0] * out->way[0] + out->way[2] * out->way[2]);
	if (size > 1e-9)
	{
		out->way[0] /= size;
		out->way[2] /= size;
	}
	out->bend = a->bend + share * (b->bend - a->bend);
	out->width = a->width + share * (b->width - a->width);
	out->speed = a->speed + share * (b->speed - a->speed);
}

gdouble
lrg_drive_line_find (LrgDriveLine *self,
                     gdouble       x,
                     gdouble       z,
                     gdouble       last,
                     gdouble      *right)
{
	const Place *best = NULL;
	gdouble      closest = G_MAXDOUBLE, found = 0.0, aside = 0.0;
	gint         from = 0, to, i;

	if (right != NULL)
		*right = 0.0;
	g_return_val_if_fail (LRG_IS_DRIVE_LINE (self), 0.0);
	g_return_val_if_fail (isfinite (x) && isfinite (z), 0.0);

	to = (gint) (self->closed ? self->n : self->n - 1u);
	if (last >= 0.0)
	{
		const gint around = (gint) ceil (LOOKS / self->step), middle = (gint) (wrap (self, last) / self->step);

		if (2 * around + 1 < to)
		{
			from = self->closed ? middle - around : MAX (middle - around, 0);
			to = self->closed ? middle + around + 1 : MIN (middle + around + 1, to);
		}
	}
	for (i = from; i < to; i++)
	{
		const guint   index = get_index (self, i);
		const Place  *a = &self->places[index], *b = &self->places[get_index (self, (gint) index + 1)];
		const gdouble along[2] = { b->at[0] - a->at[0], b->at[2] - a->at[2] };
		const gdouble size = along[0] * along[0] + along[1] * along[1];
		const gdouble share = size > 0.0 ? CLAMP (((x - a->at[0]) * along[0] + (z - a->at[2]) * along[1]) / size, 0.0, 1.0) : 0.0;
		const gdouble off[2] = { x - a->at[0] - share * along[0], z - a->at[2] - share * along[1] };
		const gdouble away = off[0] * off[0] + off[1] * off[1];

		if (away < closest)
		{
			closest = away;
			best = a;
			found = (index + share) * self->step;
			aside = along[0] * off[1] - along[1] * off[0];
		}
	}
	if (right != NULL && best != NULL)
		*right = aside < 0.0 ? -sqrt (closest) : sqrt (closest);
	return wrap (self, found);
}

void
lrg_drive_line_limit (LrgDriveLine *self,
                      gdouble       from,
                      gdouble       to,
                      gdouble       speed)
{
	guint i;

	g_return_if_fail (LRG_IS_DRIVE_LINE (self));
	g_return_if_fail (isfinite (from) && isfinite (to));
	g_return_if_fail (speed > 0.0 && isfinite (speed));

	from = wrap (self, from);
	to = wrap (self, to);
	for (i = 0; i < self->n; i++)
	{
		const gdouble at = self->step * i;

		if (from <= to ? at >= from && at <= to : self->closed && (at >= from || at <= to))
			self->places[i].limit = speed;
	}
}

/* m/s2 that are left along the line of @all, with what a bend takes at that speed; two
 * directions share a circle */
static gdouble
get_rest (gdouble all,
          gdouble aside,
          gdouble bend,
          gdouble square)
{
	const gdouble takes = MIN (square * fabs (bend) / aside, 1.0);

	return all * sqrt (1.0 - takes * takes);
}

void
lrg_drive_line_plan (LrgDriveLine *self,
                     gdouble       aside,
                     gdouble       faster,
                     gdouble       slower,
                     gdouble       most)
{
	g_autofree gdouble *squares = NULL;
	const guint         rounds = 2u;
	guint               i, round;

	g_return_if_fail (LRG_IS_DRIVE_LINE (self));
	g_return_if_fail (aside > 0.0 && isfinite (aside));
	g_return_if_fail (faster > 0.0 && isfinite (faster));
	g_return_if_fail (slower > 0.0 && isfinite (slower));
	g_return_if_fail (most > 0.0 && isfinite (most));

	/* the squares of the speeds: they grow evenly with the way */
	squares = g_new0 (gdouble, self->n);
	for (i = 0; i < self->n; i++)
	{
		const Place *place = &self->places[i];

		squares[i] = most * most;
		if (fabs (place->bend) * squares[i] > aside)
			squares[i] = aside / fabs (place->bend);
		if (place->limit > 0.0)
			squares[i] = MIN (squares[i], place->limit * place->limit);
	}
	if (!self->closed)
		squares[self->n - 1u] = 0.0;
	/* from the end: what can still be braked; round a closed line it takes a second round */
	for (round = 0; round < (self->closed ? rounds : 1u); round++)
		for (i = self->closed ? self->n : self->n - 1u; i-- > 0;)
		{
			const guint   next = get_index (self, (gint) i + 1);
			const gdouble falls = (self->places[i].at[1] - self->places[next].at[1]) / self->step;
			const gdouble brakes = MAX (get_rest (slower, aside, self->places[next].bend, squares[next]) - GRAVITY * falls, 0.1 * slower);

			squares[i] = MIN (squares[i], squares[next] + 2.0 * brakes * self->step);
		}
	/* and from the beginning: how fast it can have become */
	for (round = 0; round < (self->closed ? rounds : 1u); round++)
		for (i = self->closed ? 0u : 1u; i < self->n; i++)
		{
			const guint   before = get_index (self, (gint) i - 1);
			const gdouble falls = (self->places[before].at[1] - self->places[i].at[1]) / self->step;
			const gdouble pulls = MAX (get_rest (faster, aside, self->places[before].bend, squares[before]) + GRAVITY * falls, 0.1 * faster);

			/* it may come to the beginning of an open line at any speed */
			squares[i] = MIN (squares[i], squares[before] + 2.0 * pulls * self->step);
		}
	for (i = 0; i < self->n; i++)
		self->places[i].speed = sqrt (squares[i]);
	self->planned = TRUE;
}

gdouble
lrg_drive_line_get_time (LrgDriveLine *self)
{
	gdouble time = 0.0;
	guint   i;

	g_return_val_if_fail (LRG_IS_DRIVE_LINE (self), 0.0);

	if (!self->planned)
		return 0.0;
	for (i = 0; i < (self->closed ? self->n : self->n - 1u); i++)
	{
		const gdouble both = self->places[i].speed + self->places[get_index (self, (gint) i + 1)].speed;

		/* both stand only where there is nothing between them */
		time += both > 0.0 ? 2.0 * self->step / both : 0.0;
	}
	return time;
}

static void
lrg_drive_line_finalize (GObject *object)
{
	g_free (LRG_DRIVE_LINE (object)->places);
	G_OBJECT_CLASS (lrg_drive_line_parent_class)->finalize (object);
}

static void
lrg_drive_line_class_init (LrgDriveLineClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_drive_line_finalize;
}

static void
lrg_drive_line_init (LrgDriveLine *self)
{
	(void) self;
}
