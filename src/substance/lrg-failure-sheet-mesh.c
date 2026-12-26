/* lrg-failure-sheet-mesh.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The shape of a panel with scars.  Both faces are one and the same net of
 * triangles over the panel, fine near scars (a quadtree whose neighbours differ by one
 * level), cut where the panel is open, and moved: down into craters, along with
 * dents, round into petals.  Where the net has an edge, the faces are joined by a
 * wall.  So the shape is closed whatever overlaps whatever.
 */

#include "config.h"

#include <string.h>

#include "lrg-failure-sheet-private.h"
#include "lrg-failure-skin-private.h"

#define TAU          (2.0 * G_PI)
#define MOST_LEVELS  (12u)
#define MOST_LEAVES  (10000u)     /* some six triangles each */
#define PETAL_REACH  (1.6)       /* radii of the hole: where the sheet begins to bend */

/* ==========================================================================
 * Luck that stays the same
 * ========================================================================== */

static gdouble
hash_unit (guint64 seed,
           gint64  x,
           gint64  y)
{
	guint64 state = seed ^ ((guint64) x * G_GUINT64_CONSTANT (0x9e3779b185ebca87)) ^ ((guint64) y * G_GUINT64_CONSTANT (0xc2b2ae3d27d4eb4f));

	return failure_unit (&state);
}

/* smooth, -1 .. 1, a hill or so for each unit */
static gdouble
noise (guint64 seed,
       gdouble x,
       gdouble y)
{
	const gdouble fx = floor (x);
	const gdouble fy = floor (y);
	const gint64  ix = (gint64) CLAMP (fx, -1e15, 1e15);
	const gint64  iy = (gint64) CLAMP (fy, -1e15, 1e15);
	gdouble       u = x - fx;
	gdouble       v = y - fy;

	u = u * u * (3.0 - 2.0 * u);
	v = v * v * (3.0 - 2.0 * v);
	return 2.0 * ((1.0 - v) * ((1.0 - u) * hash_unit (seed, ix, iy) + u * hash_unit (seed, ix + 1, iy))
	              + v * ((1.0 - u) * hash_unit (seed, ix, iy + 1) + u * hash_unit (seed, ix + 1, iy + 1))) - 1.0;
}

/* a closed line round a middle: 1 more or less @much */
static gdouble
ragged (guint64 seed,
        gdouble x,
        gdouble y,
        gdouble much)
{
	const gdouble d = MAX (sqrt (x * x + y * y), 1e-12);

	return 1.0 + much * (0.65 * noise (seed, 1.7 * x / d + 7.0, 1.7 * y / d) + 0.35 * noise (seed + 1u, 5.0 * x / d, 5.0 * y / d + 3.0));
}

/* ==========================================================================
 * One scar
 * ========================================================================== */

static gboolean
has_petals (const FailureScar *scar)
{
	return scar->mark.petals > 0 && scar->mark.open_radius > 0.0;
}

static gdouble
petal_angle (const FailureScar *scar,
             guint              i)
{
	const gdouble n = scar->mark.petals;

	return TAU * ((i % scar->mark.petals) + 0.35 * (hash_unit (scar->seed, i % scar->mark.petals, 77) - 0.5) + hash_unit (scar->seed, 3, 3)) / n;
}

/* between which two slits @angle is: their angles, the second larger */
static void
find_petal (const FailureScar *scar,
            gdouble            angle,
            gdouble           *from,
            gdouble           *to)
{
	guint i;

	for (i = 0; i < scar->mark.petals; i++)
	{
		const gdouble a = petal_angle (scar, i);
		gdouble       b = petal_angle (scar, i + 1u);
		gdouble       at;

		while (b <= a)
			b += TAU;
		at = angle;
		while (at < a)
			at += TAU;
		while (at >= a + TAU)
			at -= TAU;
		if (at <= b)
		{
			*from = a + (angle - at);
			*to = b + (angle - at);
			return;
		}
	}
	*from = angle - 0.5;
	*to = angle + 0.5;
}

/* the way across the grain and along it */
static void
to_grain (const FailureShape *shape,
          gdouble             x,
          gdouble             y,
          gdouble            *along,
          gdouble            *across)
{
	*along = x * cos (shape->grain) + y * sin (shape->grain);
	*across = y * cos (shape->grain) - x * sin (shape->grain);
}

void
_lrg_failure_scar_prepare (FailureScar        *scar,
                           const FailureShape *shape)
{
	const LrgFailureMark *mark = &scar->mark;
	gdouble               reach = MAX (MAX (mark->crater_radius, mark->scab_radius), MAX (mark->exit_radius, mark->open_radius)) * 1.5;

	/* how fine it has to be: the hole, and what broke out round it */
	scar->core = mark->open_radius > 0.0 ? 0.2 * mark->open_radius : 0.0;
	if (mark->stuck && !mark->through && mark->depth > 2.0 * mark->radius)
		scar->core = 0.12 * mark->radius;
	scar->rim = 0.0;
	if (has_petals (scar))
	{
		reach = MAX (reach, PETAL_REACH * mark->open_radius);
		scar->core = 0.11 * mark->open_radius;
	}
	else if (mark->way == LRG_FAILURE_WAY_SPLINTER && mark->split_width > 0.0)
	{
		reach = MAX (reach, 0.6 * mark->split_length + mark->split_width);
		scar->rim = 0.13 * mark->split_width;
	}
	else
		scar->rim = 0.13 * MAX (mark->crater_radius, mark->scab_radius);
	if (scar->core > 0.0)
		scar->core = MAX (scar->core, 1e-4);
	if (scar->rim > 0.0)
		scar->rim = MAX (scar->rim, 1e-4);
	scar->reach = MAX (reach, mark->dent_radius);
	if (failure_scar_is_long (scar))
	{
		scar->reach += hypot (scar->line[0], scar->line[1]);
		scar->core *= scar->thin * MAX (scar->nose, 0.5);
	}
	scar->detail = 1.0;
}

/* m to the edge of its hole, below 0 inside; G_MAXDOUBLE without one */
static gdouble
scar_open (const FailureScar  *scar,
           const FailureShape *shape,
           gdouble             x,
           gdouble             y)
{
	const LrgFailureMark *mark = &scar->mark;
	gdouble               dx = x - scar->at[0];
	gdouble               dy = y - scar->at[1];
	const gdouble         a = mark->open_radius * failure_scar_along (scar, &dx, &dy);
	const gdouble         d = sqrt (dx * dx + dy * dy);

	if (!mark->through || !(a > 0.0))
		return G_MAXDOUBLE;
	if (has_petals (scar))
	{
		gdouble open = d - 0.12 * a;

		/* cut from the middle outwards, wider at the tips */
		if (d < 1.45 * a)
		{
			gdouble       from;
			gdouble       to;
			const gdouble angle = atan2 (dy, dx);
			const gdouble half = 0.05 * a * (1.0 - d / (1.6 * a));

			find_petal (scar, angle, &from, &to);
			open = MIN (open, d * sin (MIN (MIN (angle - from, to - angle), 0.5 * G_PI)) - half);
		}
		return open;
	}
	if (mark->way == LRG_FAILURE_WAY_SPLINTER)
	{
		gdouble u;
		gdouble v;

		to_grain (shape, dx, dy, &u, &v);
		u /= 1.2;
		return sqrt (u * u + v * v) - a * ragged (scar->seed, u, v, 0.12);
	}
	return d - a * ragged (scar->seed, dx, dy, shape->rough || mark->cracks > 0 ? 0.16 : 0.02);
}

/* How deep something broke out at @d from its middle: ragged at its rim, not all the way
 * in, for no break runs like the spokes of a wheel; and rough by the grains it went round
 * or through, which are as large in a small crater as in a large one. */
static gdouble
broken_out (const FailureShape *shape,
            guint64             seed,
            gdouble             x,
            gdouble             y,
            gdouble             d,
            gdouble             radius,
            gdouble             depth,
            gdouble             much)
{
	const gdouble in = MIN (d / radius, 1.0);
	const gdouble q = d / (radius * (1.0 + (ragged (seed, x, y, much) - 1.0) * in * in));
	const gdouble size = shape->rough ? CLAMP (0.35 * radius, 0.002, 0.009) : 0.3 * radius;
	const gdouble high = MIN (0.32 * depth, shape->rough ? 0.45 * size : 0.3 * depth);
	gdouble       bumps;

	if (q >= 1.0)
		return 0.0;
	/* steps where it went from one grain to the next */
	bumps = noise (seed + 9u, x / size, y / size);
	bumps = 0.6 * bumps + 0.4 * (bumps > 0.15 ? 1.0 : bumps < -0.25 ? -1.0 : 0.0);
	bumps += 0.45 * noise (seed + 10u, 2.7 * x / size, 2.7 * y / size) + 0.2 * noise (seed + 11u, 7.0 * x / size, 7.0 * y / size);
	return MAX (depth * (1.0 - pow (q, 1.6)) + high * bumps * MIN (4.0 * (1.0 - q), 1.0), 0.0);
}

/* m missing at the face that was hit and at the other */
static void
scar_missing_raw (const FailureScar  *scar,
              const FailureShape *shape,
              gdouble             x,
              gdouble             y,
              gdouble            *hit,
              gdouble            *far)
{
	const LrgFailureMark *mark = &scar->mark;
	gdouble               dx = x - scar->at[0];
	gdouble               dy = y - scar->at[1];
	const gdouble         thin = failure_scar_along (scar, &dx, &dy);
	const gdouble         d = sqrt (dx * dx + dy * dy);

	*hit = *far = 0.0;
	if (d > scar->reach)
		return;
	if (mark->crater_radius > 0.0 && mark->crater_depth > 0.0)
	{
		if (shape->rough || mark->cracks > 0 || mark->way == LRG_FAILURE_WAY_SPLINTER)
		{
			*hit = broken_out (shape, scar->seed + 5u, dx, dy, d, mark->crater_radius, mark->crater_depth, 0.28);
		}
		else
		{
			/* a pit with a lip round it, which is what was in it */
			const gdouble q = d / mark->crater_radius;

			if (q < 1.0)
				*hit = mark->crater_depth * sqrt (1.0 - q * q) - 0.12 * mark->crater_depth * q * q * q * q;
			else if (q < 1.5)
				*hit = -0.12 * mark->crater_depth * pow ((1.5 - q) / 0.5, 2.0);
		}
	}
	/* the way in of one that is still in there */
	if (mark->stuck && !mark->through && mark->radius > 0.0 && d < thin * mark->radius)
		*hit = MAX (*hit, mark->depth * MIN ((thin * mark->radius - d) / (0.15 * thin * mark->radius), 1.0));
	if (mark->way == LRG_FAILURE_WAY_SPLINTER)
	{
		gdouble u;
		gdouble v;

		if (!(mark->scab_depth > 0.0) || !(mark->split_width > 0.0))
			return;
		to_grain (shape, dx, dy, &u, &v);
		v /= 0.5 * mark->split_width;
		if (fabs (v) < 1.0)
		{
			/* each fibre tears at another place */
			const gdouble streak = 0.5 * noise (scar->seed + 21u, 3.0 * v + 11.0, u > 0.0 ? 1.5 : 7.5) + 0.35 * noise (scar->seed + 22u, 9.0 * v, u > 0.0 ? 2.5 : 8.5);
			const gdouble longest = 0.5 * mark->split_length * CLAMP (0.62 + 0.6 * streak, 0.12, 1.0) * sqrt (1.0 - v * v);
			const gdouble q = fabs (u) / MAX (longest, 1e-9);

			if (q < 1.0)
				*far = mark->scab_depth * (1.0 - pow (q, 1.3)) * (1.0 - 0.6 * v * v) * (1.0 + 0.3 * noise (scar->seed + 23u, 14.0 * v, 0.3 * q));
			*far = MAX (*far, 0.0);
		}
		return;
	}
	if (mark->scab_radius > 0.0 && mark->scab_depth > 0.0)
	{
		*far = broken_out (shape, scar->seed + 6u, dx, dy, d, mark->scab_radius, mark->scab_depth, 0.3);
	}
	else if (mark->through && mark->cracks > 0 && mark->exit_radius > mark->open_radius)
	{
		/* the cone of Hertz */
		const gdouble wide = mark->exit_radius * ragged (scar->seed + 6u, dx, dy, 0.15);
		const gdouble edge = mark->open_radius;

		if (d < wide)
			*far = 0.92 * shape->thick * CLAMP ((wide - d) / MAX (wide - edge, 1e-9), 0.0, 1.0);
	}
}

/* the same; what did not get through leaves a wall, however ragged its craters are */
static void
scar_missing (const FailureScar  *scar,
              const FailureShape *shape,
              gdouble             x,
              gdouble             y,
              gdouble            *hit,
              gdouble            *far)
{
	/* a bore is as deep as the bullet got: what is left behind it may be as thin as it is wide */
	const gdouble left = scar->mark.stuck ? MIN (0.12 * shape->thick, 0.5 * scar->mark.radius) : 0.12 * shape->thick;

	scar_missing_raw (scar, shape, x, y, hit, far);
	if (!scar->mark.through && *hit + *far > shape->thick - left)
	{
		const gdouble scale = (shape->thick - left) / (*hit + *far);

		*hit *= scale;
		*far *= scale;
	}
}

/* how far a dent has moved the panel along the flight */
static gdouble
scar_dent (const FailureScar *scar,
           gdouble            x,
           gdouble            y)
{
	gdouble dx = x - scar->at[0];
	gdouble dy = y - scar->at[1];
	gdouble q;

	(void) failure_scar_along (scar, &dx, &dy);
	q = sqrt (dx * dx + dy * dy) / MAX (scar->mark.dent_radius, 1e-9);
	if (scar->mark.dent_depth == 0.0 || q >= 1.0)
		return 0.0;
	return scar->mark.dent_depth * (0.4 * pow (1.0 - q * q, 2.0) + 0.6 * pow (1.0 - q, 3.0) * (1.0 + 1.5 * q));
}

gdouble
_lrg_failure_scar_open (const FailureScar  *scar,
                        const FailureShape *shape,
                        gdouble             x,
                        gdouble             y)
{
	/* on a mesh there are no petals to stand up: the hole is round */
	if (has_petals (scar))
		return hypot (x - scar->at[0], y - scar->at[1]) - scar->mark.open_radius * ragged (scar->seed, x - scar->at[0], y - scar->at[1], 0.1);
	return scar_open (scar, shape, x, y);
}

void
_lrg_failure_scar_missing (const FailureScar  *scar,
                           const FailureShape *shape,
                           gdouble             x,
                           gdouble             y,
                           gdouble            *hit,
                           gdouble            *far)
{
	scar_missing (scar, shape, x, y, hit, far);
}

gdouble
_lrg_failure_scar_dent (const FailureScar *scar,
                        gdouble            x,
                        gdouble            y)
{
	return scar_dent (scar, x, y);
}

/* What is known of a place: what scars @upto did there. */
typedef struct
{
	gdouble holes;               /* m to the nearest edge of a hole */
	gdouble out[2];              /* m missing in front and behind */
	gdouble lip[2];              /* and what was thrown up there, below 0 */
	guint   upto;
} Known;

static void
know_nothing (Known *known)
{
	memset (known, 0, sizeof *known);
	known->holes = G_MAXDOUBLE;
}

static void
know_scar (Known              *known,
           const FailureScar  *scar,
           const FailureShape *shape,
           gdouble             x,
           gdouble             y)
{
	const gdouble dx = fabs (x - scar->at[0]);
	const gdouble dy = fabs (y - scar->at[1]);
	const guint   face = scar->side > 0.0 ? 0u : 1u;
	gdouble       hit;
	gdouble       far;

	if (scar->mark.through && dx < 2.0 * scar->reach && dy < 2.0 * scar->reach)
		known->holes = MIN (known->holes, scar_open (scar, shape, x, y));
	if (dx > scar->reach || dy > scar->reach)
		return;
	scar_missing (scar, shape, x, y, &hit, &far);
	/* what is gone is gone once */
	known->out[face] = MAX (known->out[face], hit);
	known->out[1u - face] = MAX (known->out[1u - face], far);
	known->lip[face] = MIN (known->lip[face], hit);
}

static void
tell (const Known        *known,
      const FailureShape *shape,
      gdouble            *open,
      gdouble            *front,
      gdouble            *back)
{
	*front = known->out[0] > 0.0 ? known->out[0] : known->lip[0];
	*back = known->out[1] > 0.0 ? known->out[1] : known->lip[1];
	/* where craters from both sides meet it is open too */
	*open = MIN (known->holes, *front + *back > 0.0 ? shape->thick - *front - *back : G_MAXDOUBLE);
}

gdouble
_lrg_failure_scars_open (const GArray       *scars,
                         const FailureShape *shape,
                         gdouble             x,
                         gdouble             y)
{
	Known   known;
	gdouble open;
	gdouble front;
	gdouble back;
	guint   i;

	know_nothing (&known);
	for (i = 0; i < scars->len; i++)
		know_scar (&known, &g_array_index (scars, FailureScar, i), shape, x, y);
	tell (&known, shape, &open, &front, &back);
	return open;
}

void
_lrg_failure_scars_missing (const GArray       *scars,
                            const FailureShape *shape,
                            gdouble             x,
                            gdouble             y,
                            gdouble            *front,
                            gdouble            *back)
{
	Known   known;
	gdouble open;
	guint   i;

	know_nothing (&known);
	for (i = 0; i < scars->len; i++)
		know_scar (&known, &g_array_index (scars, FailureScar, i), shape, x, y);
	tell (&known, shape, &open, front, back);
}

/* ---- what is kept from one mesh to the next ---- */

typedef struct
{
	gint64 x;                    /* billionths of a metre */
	gint64 y;
	Known  known;
	gboolean used;
} MemoEntry;

struct _FailureMemo
{
	MemoEntry *entries;
	gsize      mask;
	gsize      n;
};

FailureMemo *
_lrg_failure_memo_new (void)
{
	FailureMemo *self = g_new0 (FailureMemo, 1);

	self->mask = 8191u;
	self->entries = g_new0 (MemoEntry, self->mask + 1u);
	return self;
}

void
_lrg_failure_memo_free (FailureMemo *self)
{
	if (self == NULL)
		return;
	g_free (self->entries);
	g_free (self);
}

static MemoEntry *
memo_find (FailureMemo *self,
           gint64       x,
           gint64       y)
{
	gsize i = (gsize) ((((guint64) x * G_GUINT64_CONSTANT (0x9e3779b97f4a7c15)) ^ ((guint64) y * G_GUINT64_CONSTANT (0xc2b2ae3d27d4eb4f))) >> 22) & self->mask;

	while (self->entries[i].used && (self->entries[i].x != x || self->entries[i].y != y))
		i = (i + 1u) & self->mask;
	return &self->entries[i];
}

static MemoEntry *
memo_get (FailureMemo *self,
          gdouble      x,
          gdouble      y)
{
	const gint64 kx = (gint64) floor (x * 1e9 + 0.5);
	const gint64 ky = (gint64) floor (y * 1e9 + 0.5);
	MemoEntry   *entry;

	if (2u * (self->n + 1u) > self->mask)
	{
		MemoEntry  *old = self->entries;
		const gsize n_old = self->mask + 1u;
		gsize       i;

		/* What was finer once is not asked for again: with a million of places it
		 * begins anew. */
		self->mask = n_old < (1u << 20) ? 2u * n_old - 1u : self->mask;
		self->entries = g_new0 (MemoEntry, self->mask + 1u);
		for (i = 0; n_old < (1u << 20) && i < n_old; i++)
			if (old[i].used)
				*memo_find (self, old[i].x, old[i].y) = old[i];
		if (n_old >= (1u << 20))
			self->n = 0;
		g_free (old);
	}
	entry = memo_find (self, kx, ky);
	if (!entry->used)
	{
		entry->used = TRUE;
		entry->x = kx;
		entry->y = ky;
		know_nothing (&entry->known);
		self->n++;
	}
	return entry;
}

/* Where the point @x, @y of the face at @up (+1 or -1) is now. */
static void
place_known (const GArray       *scars,
             const FailureShape *shape,
             gdouble             x,
             gdouble             y,
             gdouble             front,
             gdouble             back,
             gdouble             up,
             gfloat             *out)
{
	gdouble at[3];
	gdouble dent = 0.0;
	guint   i;

	at[0] = x;
	at[1] = y;
	at[2] = up > 0.0 ? 0.5 * shape->thick - MIN (front, shape->thick) : MIN (back, shape->thick) - 0.5 * shape->thick;
	/* the faces do not pass each other */
	if (front + back > shape->thick)
	{
		const gdouble middle = 0.5 * shape->thick - shape->thick * front / (front + back);

		at[2] = middle;
	}
	for (i = 0; i < scars->len; i++)
	{
		const FailureScar *scar = &g_array_index (scars, FailureScar, i);
		const gdouble      a = scar->mark.open_radius;
		const gdouble      dx = x - scar->at[0];
		const gdouble      dy = y - scar->at[1];
		const gdouble      d = sqrt (dx * dx + dy * dy);

		if (d > scar->reach)
			continue;
		dent -= scar->side * scar_dent (scar, x, y);
		if (has_petals (scar) && d < PETAL_REACH * a && d > 1e-9)
		{
			/* the sheet bends round a quarter of a circle and goes on straight;
			 * a petal gets narrower to its tip and so stays as large as it was */
			const gdouble bend = 0.5 * a;
			const gdouble most = (1.25 + 0.35 * hash_unit (scar->seed, 5, 5)) * (1.0 - scar->folded);
			const gdouble length = PETAL_REACH * a - d;
			const gdouble first = 0.1 * a;
			const gdouble turn = CLAMP ((length - first) / bend, 0.0, most);
			const gdouble rest = MAX (length - first - bend * most, 0.0);
			const gdouble r = PETAL_REACH * a - MIN (length, first) - bend * sin (turn) - rest * cos (most);
			const gdouble deep = bend * (1.0 - cos (turn)) + rest * sin (most);
			const gdouble half = up * scar->side * 0.5 * shape->thick * (1.0 - 0.35 * length / (PETAL_REACH * a));
			const gdouble angle = atan2 (dy, dx);
			gdouble       from;
			gdouble       to;
			gdouble       now;
			gdouble       wide;

			find_petal (scar, angle, &from, &to);
			wide = MIN (1.08 * d / MAX (r, 1e-9), 1.0);
			/* it folds at its root as it always was */
			wide = 1.0 + (wide - 1.0) * MIN (turn / 0.8, 1.0);
			now = 0.5 * (from + to) + (angle - 0.5 * (from + to)) * wide;
			at[0] = scar->at[0] + (r - half * sin (turn)) * cos (now);
			at[1] = scar->at[1] + (r - half * sin (turn)) * sin (now);
			at[2] = -scar->side * (deep - half * cos (turn));
		}
	}
	out[0] = (gfloat) at[0];
	out[1] = (gfloat) at[1];
	out[2] = (gfloat) (at[2] + dent);
}

static void
place (const GArray       *scars,
       const FailureShape *shape,
       gdouble             x,
       gdouble             y,
       gdouble             up,
       gfloat             *out)
{
	gdouble front;
	gdouble back;

	_lrg_failure_scars_missing (scars, shape, x, y, &front, &back);
	place_known (scars, shape, x, y, front, back, up, out);
}

/* ==========================================================================
 * The net
 * ========================================================================== */

/* A table of 64-bit keys, none of them 0, and numbers.  A mesh has a hundred thousand
 * edges: a GHashTable of those would take a block of memory for each. */
typedef struct
{
	guint64 *keys;
	guint32 *values;
	gsize    mask;
	gsize    n;
} PairTable;

static void
pairs_init (PairTable *self,
            gsize      room)
{
	gsize size = 64;

	while (size < 2u * room)
		size *= 2u;
	self->keys = g_new0 (guint64, size);
	self->values = g_new (guint32, size);
	self->mask = size - 1u;
	self->n = 0;
}

static void
pairs_clear (PairTable *self)
{
	g_free (self->keys);
	g_free (self->values);
}

static gsize
pairs_find (const PairTable *self,
            guint64          key)
{
	gsize i = (gsize) ((key * G_GUINT64_CONSTANT (0x9e3779b97f4a7c15)) >> 20) & self->mask;

	while (self->keys[i] != 0 && self->keys[i] != key)
		i = (i + 1u) & self->mask;
	return i;
}

/* 0 for none */
static guint32
pairs_get (const PairTable *self,
           guint64          key)
{
	const gsize i = pairs_find (self, key);

	return self->keys[i] == key ? self->values[i] : 0u;
}

static void
pairs_set (PairTable *self,
           guint64    key,
           guint32    value)
{
	gsize i;

	if (2u * (self->n + 1u) > self->mask)
	{
		PairTable larger;

		pairs_init (&larger, self->mask + 1u);
		for (i = 0; i <= self->mask; i++)
			if (self->keys[i] != 0)
				pairs_set (&larger, self->keys[i], self->values[i]);
		pairs_clear (self);
		*self = larger;
	}
	i = pairs_find (self, key);
	self->n += self->keys[i] == 0;
	self->keys[i] = key;
	self->values[i] = value;
}

static guint64
pair_of (guint a,
         guint b)
{
	return ((guint64) (a + 1u) << 32) | (b + 1u);
}

typedef struct
{
	gdouble x;
	gdouble y;
	gdouble open;
	gdouble missing[2];          /* in front and behind */
	guint8  gone[2];             /* 1: something broke out of that face there, 2: at its rim */
} NetPoint;

/* Few scars reach any one place: each bucket of the panel has those that do. */
#define BUCKETS (16u)

typedef struct
{
	const GArray       *scars;
	const FailureShape *shape;
	FailureMemo        *memo;
	gboolean            has_rims;
	GArray            **buckets;       /* BUCKETS x BUCKETS of FailureScar */
	gdouble             detail;
	guint               levels;        /* the finest one */
	guint               roots[2];
	gint64              n[2];          /* finest cells */
	GHashTable         *leaves;        /* Leaf set */
	PairTable           numbers;       /* of finest corners: key + 1 -> number + 1 */
	PairTable           cuts;          /* of cut edges */
	GArray             *points;        /* NetPoint */
	GArray             *triangles;     /* guint32 */
} Net;

typedef struct
{
	gint64 x;       /* finest cells */
	gint64 y;
	guint  level;
} Leaf;

static GArray **
fill_buckets (const GArray       *scars,
              const FailureShape *shape)
{
	GArray **buckets = g_new (GArray *, BUCKETS * BUCKETS);
	guint    i;
	guint    k;

	for (i = 0; i < BUCKETS * BUCKETS; i++)
	{
		const gdouble x0 = ((i % BUCKETS) / (gdouble) BUCKETS - 0.5) * shape->width;
		const gdouble y0 = ((i / BUCKETS) / (gdouble) BUCKETS - 0.5) * shape->height;

		buckets[i] = g_array_new (FALSE, FALSE, sizeof (FailureScar));
		for (k = 0; k < scars->len; k++)
		{
			const FailureScar *scar = &g_array_index (scars, FailureScar, k);
			/* an open one is asked for a little beyond its reach */
			const gdouble      reach = 2.0 * scar->reach + 0.01 * MIN (shape->width, shape->height) / BUCKETS;

			if (scar->at[0] + reach >= x0 && scar->at[0] - reach <= x0 + shape->width / BUCKETS && scar->at[1] + reach >= y0
			    && scar->at[1] - reach <= y0 + shape->height / BUCKETS)
				g_array_append_val (buckets[i], *scar);
		}
	}
	return buckets;
}

static const GArray *
scars_near (const Net *net,
            gdouble    x,
            gdouble    y)
{
	const guint i = (guint) CLAMP ((x / net->shape->width + 0.5) * BUCKETS, 0.0, BUCKETS - 1.0);
	const guint k = (guint) CLAMP ((y / net->shape->height + 0.5) * BUCKETS, 0.0, BUCKETS - 1.0);

	return net->buckets[k * BUCKETS + i];
}

static guint
leaf_hash (gconstpointer data)
{
	const Leaf *leaf = data;

	return (guint) (leaf->x * 73856093) ^ (guint) (leaf->y * 19349663) ^ (leaf->level * 83492791u);
}

static gboolean
leaf_equal (gconstpointer a,
            gconstpointer b)
{
	const Leaf *l = a;
	const Leaf *r = b;

	return l->x == r->x && l->y == r->y && l->level == r->level;
}

static gint64
leaf_size (const Net *net,
           guint      level)
{
	return (gint64) 1 << (net->levels - level);
}

static gdouble
net_x (const Net *net,
       gint64     i)
{
	return ((gdouble) i / (gdouble) net->n[0] - 0.5) * net->shape->width;
}

static gdouble
net_y (const Net *net,
       gint64     i)
{
	return ((gdouble) i / (gdouble) net->n[1] - 0.5) * net->shape->height;
}

/* how large a cell may be there */
static gdouble
wanted (const Net *net,
        gdouble    x0,
        gdouble    y0,
        gdouble    x1,
        gdouble    y1)
{
	/* a small cell has only those of its bucket near it */
	const GArray *scars = x1 - x0 < net->shape->width / BUCKETS && y1 - y0 < net->shape->height / BUCKETS ? scars_near (net, 0.5 * (x0 + x1), 0.5 * (y0 + y1)) : net->scars;
	gdouble       want = G_MAXDOUBLE;
	guint         i;

	for (i = 0; i < scars->len; i++)
	{
		const FailureScar    *scar = &g_array_index (scars, FailureScar, i);
		const LrgFailureMark *mark = &scar->mark;
		const gdouble         detail = net->detail * scar->detail;
		const gdouble         dx = MAX (MAX (x0 - scar->at[0], scar->at[0] - x1), 0.0);
		const gdouble         dy = MAX (MAX (y0 - scar->at[1], scar->at[1] - y1), 0.0);
		gdouble               d = sqrt (dx * dx + dy * dy);

		if (d > 1.05 * scar->reach + (x1 - x0))
			continue;
		if (failure_scar_is_long (scar))
		{
			gdouble u = 0.5 * (x0 + x1) - scar->at[0];
			gdouble v = 0.5 * (y0 + y1) - scar->at[1];

			(void) failure_scar_along (scar, &u, &v);
			d = MAX (sqrt (u * u + v * v) - 0.75 * (x1 - x0), 0.0);
		}
		if (scar->core > 0.0)
			want = MIN (want, scar->core / MAX (detail, 0.4 * net->detail) + 0.35 / MIN (detail, 1.0) * MAX (d - (has_petals (scar) ? PETAL_REACH : 1.2) * MAX (mark->open_radius, mark->through ? 0.0 : mark->radius), 0.0));
		if (scar->rim > 0.0)
		{
			gdouble inner = MAX (mark->crater_radius, mark->scab_radius) * 1.3;

			if (mark->way == LRG_FAILURE_WAY_SPLINTER && mark->split_length > 0.0)
			{
				/* a long patch: the way to its line */
				gdouble u;
				gdouble v;

				to_grain (net->shape, 0.5 * (x0 + x1) - scar->at[0], 0.5 * (y0 + y1) - scar->at[1], &u, &v);
				u = MAX (fabs (u) - 0.5 * mark->split_length, 0.0);
				d = MAX (sqrt (u * u + v * v) - 0.75 * (x1 - x0), 0.0);
				inner = 0.5 * mark->split_width;
			}
			want = MIN (want, scar->rim / detail + 0.35 / MIN (detail, 1.0) * MAX (d - inner, 0.0));
		}
		if (mark->dent_depth > 0.0 && d < mark->dent_radius)
			want = MIN (want, (0.04 * mark->dent_radius + 0.12 * d) / detail);
	}
	return want;
}

static void
split_cell (Net    *net,
            gint64  x,
            gint64  y,
            guint   level)
{
	const gint64  size = leaf_size (net, level);
	const gdouble x0 = net_x (net, x);
	const gdouble x1 = net_x (net, x + size);
	const gdouble y0 = net_y (net, y);
	const gdouble y1 = net_y (net, y + size);

	if (level < net->levels && g_hash_table_size (net->leaves) < MOST_LEAVES && MAX (x1 - x0, y1 - y0) > wanted (net, x0, y0, x1, y1))
	{
		const gint64 half = size / 2;

		split_cell (net, x, y, level + 1u);
		split_cell (net, x + half, y, level + 1u);
		split_cell (net, x, y + half, level + 1u);
		split_cell (net, x + half, y + half, level + 1u);
		return;
	}
	{
		Leaf *leaf = g_new (Leaf, 1);

		leaf->x = x;
		leaf->y = y;
		leaf->level = level;
		g_hash_table_add (net->leaves, leaf);
	}
}

/* the leaf that has the finest cell @x, @y; NULL beside the panel.  @hint: a level it
 * is likely near */
static Leaf *
leaf_at (const Net *net,
         gint64     x,
         gint64     y,
         guint      hint)
{
	guint i;

	if (x < 0 || y < 0 || x >= net->n[0] || y >= net->n[1])
		return NULL;
	for (i = 0; i <= net->levels; i++)
	{
		/* from there to the coarsest, then the finer ones */
		const guint  level = i <= hint ? hint - i : i;
		const gint64 size = leaf_size (net, level);
		const Leaf   key = { x / size * size, y / size * size, level };
		Leaf        *leaf = g_hash_table_lookup (net->leaves, &key);

		if (leaf != NULL)
			return leaf;
	}
	return NULL;
}

/* no two neighbours differ by more than one level */
static void
balance (Net *net)
{
	g_autoptr(GQueue) todo = g_queue_new ();
	GHashTableIter    iter;
	gpointer          key;

	g_hash_table_iter_init (&iter, net->leaves);
	while (g_hash_table_iter_next (&iter, &key, NULL))
		g_queue_push_tail (todo, g_memdup2 (key, sizeof (Leaf)));
	while (!g_queue_is_empty (todo))
	{
		g_autofree Leaf *leaf = g_queue_pop_head (todo);
		const gint64     size = leaf_size (net, leaf->level);
		guint            side;

		if (leaf->level < 2 || !g_hash_table_contains (net->leaves, leaf))
			continue;
		for (side = 0; side < 4; side++)
		{
			const gint64 x = leaf->x + (side == 0 ? -1 : side == 1 ? size : size / 2);
			const gint64 y = leaf->y + (side == 2 ? -1 : side == 3 ? size : size / 2);
			Leaf        *other = leaf_at (net, x, y, leaf->level);
			guint        i;

			if (other == NULL || other->level + 1u >= leaf->level)
				continue;
			{
				const Leaf   old = *other;
				const gint64 half = leaf_size (net, old.level) / 2;

				g_hash_table_remove (net->leaves, &old);
				for (i = 0; i < 4; i++)
				{
					Leaf *child = g_new (Leaf, 1);

					child->x = old.x + ((i & 1u) ? half : 0);
					child->y = old.y + ((i & 2u) ? half : 0);
					child->level = old.level + 1u;
					g_hash_table_add (net->leaves, child);
					g_queue_push_tail (todo, g_memdup2 (child, sizeof *child));
				}
			}
			/* perhaps not enough yet */
			g_queue_push_tail (todo, g_memdup2 (leaf, sizeof *leaf));
			break;
		}
	}
}

/* all that scars did there; those that were looked at for an earlier mesh are known */
static void
look_at (const Net *net,
         gdouble    x,
         gdouble    y,
         gdouble   *open,
         gdouble   *front,
         gdouble   *back)
{
	const GArray *near_by = scars_near (net, x, y);
	MemoEntry    *entry = memo_get (net->memo, x, y);
	guint         i;

	/* in a bucket they are in the order they came */
	for (i = near_by->len; i > 0 && g_array_index (near_by, FailureScar, i - 1u).number >= entry->known.upto; i--)
		know_scar (&entry->known, &g_array_index (near_by, FailureScar, i - 1u), net->shape, x, y);
	entry->known.upto = net->scars->len > 0 ? g_array_index (net->scars, FailureScar, net->scars->len - 1u).number + 1u : 0u;
	tell (&entry->known, net->shape, open, front, back);
}

/* Where a line of the net is cut, 0 to 1 on its way, from an earlier mesh; NULL when a scar
 * has come since.  @what: 1 at a hole, 2 and 3 at a rim in front and behind. */
static gdouble *
cut_before (const Net *net,
            gdouble    x0,
            gdouble    y0,
            gdouble    x1,
            gdouble    y1,
            guint      what,
            gboolean  *is_new)
{
	const gdouble x = 0.5 * (x0 + x1);
	const gdouble y = 0.5 * (y0 + y1);
	const GArray *near_by = scars_near (net, x, y);
	/* beside the panel, where no place is; which of two crossing lines it is, too */
	MemoEntry    *entry = memo_get (net->memo, x + 1e5 * (what + (fabs (x1 - x0) > fabs (y1 - y0) ? 0.0 : 4.0) + ((x1 - x0) * (y1 - y0) > 0.0 ? 8.0 : 0.0)), y);
	const guint   upto = net->scars->len > 0 ? g_array_index (net->scars, FailureScar, net->scars->len - 1u).number + 1u : 0u;
	const gdouble size = fabs (x1 - x0) + fabs (y1 - y0);
	guint         i;

	/* another line round the same middle */
	*is_new = entry->known.upto == 0 || fabs (entry->known.out[1] - size) > 1e-9;
	for (i = near_by->len; !*is_new && i > 0; i--)
	{
		const FailureScar *scar = &g_array_index (near_by, FailureScar, i - 1u);

		if (scar->number < entry->known.upto)
			break;
		*is_new = fabs (x - scar->at[0]) < 2.0 * scar->reach + size && fabs (y - scar->at[1]) < 2.0 * scar->reach + size;
	}
	entry->known.upto = upto;
	entry->known.out[1] = size;
	return &entry->known.out[0];
}

/* m that have to be missing for a face to be broken */
static gdouble
gone_from (const Net *net)
{
	return MIN (0.02 * net->shape->thick, 2e-4);
}

static guint
add_point (Net    *net,
           gdouble x,
           gdouble y)
{
	NetPoint point;

	point.x = x;
	point.y = y;
	look_at (net, x, y, &point.open, &point.missing[0], &point.missing[1]);
	point.gone[0] = point.missing[0] > gone_from (net) ? 1u : 0u;
	point.gone[1] = point.missing[1] > gone_from (net) ? 1u : 0u;
	g_array_append_val (net->points, point);
	return net->points->len - 1u;
}

/* corners at half cells of the finest level are the middles of leaves */
static guint
corner (Net    *net,
        gint64  x2,
        gint64  y2,
        gboolean make,
        gboolean *there)
{
	const guint64 key = (guint64) (y2 * (2 * net->n[0] + 1) + x2) + 1u;
	const guint32 found = pairs_get (&net->numbers, key);
	guint         number;

	if (there != NULL)
		*there = found != 0;
	if (found != 0 || !make)
		return found != 0 ? found - 1u : 0u;
	number = add_point (net, ((gdouble) x2 / (gdouble) (2 * net->n[0]) - 0.5) * net->shape->width,
	                    ((gdouble) y2 / (gdouble) (2 * net->n[1]) - 0.5) * net->shape->height);
	pairs_set (&net->numbers, key, number + 1u);
	return number;
}

/* the point where the edge goes into a hole */
static guint
cut_edge (Net  *net,
          guint a,
          guint b)
{
	const guint64 key = pair_of (MIN (a, b), MAX (a, b));
	const guint32 found = pairs_get (&net->cuts, key);
	NetPoint      in;
	NetPoint      out;
	gdouble       low = 0.0;
	gdouble       high = 1.0;
	gdouble      *kept;
	gboolean      is_new;
	guint         number;
	guint         i;

	if (found != 0)
		return found - 1u;
	in = g_array_index (net->points, NetPoint, a);
	out = g_array_index (net->points, NetPoint, b);
	if (in.open < 0.0)
	{
		const NetPoint swap = in;

		in = out;
		out = swap;
	}
	kept = cut_before (net, in.x, in.y, out.x, out.y, 1u, &is_new);
	if (!is_new)
		low = in.x + in.y < out.x + out.y ? *kept : 1.0 - *kept;
	for (i = 0; is_new && i < 8; i++)
	{
		const gdouble t = 0.5 * (low + high);
		const gdouble x = in.x + t * (out.x - in.x);
		const gdouble y = in.y + t * (out.y - in.y);

		if (_lrg_failure_scars_open (scars_near (net, x, y), net->shape, x, y) >= 0.0)
			low = t;
		else
			high = t;
	}
	*kept = in.x + in.y < out.x + out.y ? low : 1.0 - low;
	number = add_point (net, in.x + low * (out.x - in.x), in.y + low * (out.y - in.y));
	g_array_index (net->points, NetPoint, number).open = 0.0;
	pairs_set (&net->cuts, key, number + 1u);
	return number;
}

static void
add_triangle (Net  *net,
              guint a,
              guint b,
              guint c)
{
	const guint32 t[3] = { a, b, c };

	if (a != b && b != c && a != c)
		g_array_append_vals (net->triangles, t, 3);
}

/* a triangle without its part in a hole */
static void
clip_triangle (Net  *net,
               guint a,
               guint b,
               guint c)
{
	const guint t[3] = { a, b, c };
	guint       kept[4];
	guint       n = 0;
	guint       i;

	for (i = 0; i < 3; i++)
	{
		const guint    here = t[i];
		const guint    next = t[(i + 1u) % 3u];
		const gboolean is_in = g_array_index (net->points, NetPoint, here).open >= 0.0;
		const gboolean next_in = g_array_index (net->points, NetPoint, next).open >= 0.0;

		if (is_in)
			kept[n++] = here;
		if (is_in != next_in)
			kept[n++] = cut_edge (net, here, next);
	}
	if (n >= 3)
		add_triangle (net, kept[0], kept[1], kept[2]);
	if (n == 4)
		add_triangle (net, kept[0], kept[2], kept[3]);
}

static gint
compare_leaves (gconstpointer a,
                gconstpointer b)
{
	const Leaf *l = *(const Leaf *const *) a;
	const Leaf *r = *(const Leaf *const *) b;

	if (l->y != r->y)
		return l->y < r->y ? -1 : 1;
	return l->x < r->x ? -1 : l->x > r->x;
}

static void
build_net (Net                *net,
           const GArray       *scars,
           const FailureShape *shape,
           gdouble             detail)
{
	const gdouble        root = MIN (MIN (shape->width, shape->height), MAX (shape->width, shape->height) / 2.0);
	g_autoptr(GPtrArray) list = NULL;
	gdouble              finest = G_MAXDOUBLE;
	guint                i;
	guint                k;

	net->scars = scars;
	net->shape = shape;
	net->detail = detail;
	net->roots[0] = (guint) CLAMP (shape->width / root + 0.5, 1.0, 64.0);
	net->roots[1] = (guint) CLAMP (shape->height / root + 0.5, 1.0, 64.0);
	for (i = 0; i < scars->len; i++)
	{
		const FailureScar *scar = &g_array_index (scars, FailureScar, i);

		if (scar->core > 0.0)
			finest = MIN (finest, scar->core / (detail * MAX (scar->detail, 0.4)));
		if (scar->rim > 0.0)
			finest = MIN (finest, scar->rim / (detail * scar->detail));
		if (scar->mark.dent_radius > 0.0)
			finest = MIN (finest, 0.04 * scar->mark.dent_radius / (detail * scar->detail));
	}
	net->levels = 0;
	while (net->levels < MOST_LEVELS && MAX (shape->width / net->roots[0], shape->height / net->roots[1]) / (gdouble) (1u << net->levels) > finest)
		net->levels++;
	net->n[0] = (gint64) net->roots[0] << net->levels;
	net->n[1] = (gint64) net->roots[1] << net->levels;
	net->leaves = g_hash_table_new_full (leaf_hash, leaf_equal, g_free, NULL);
	pairs_init (&net->numbers, 1024);
	pairs_init (&net->cuts, 256);
	net->points = g_array_new (FALSE, FALSE, sizeof (NetPoint));
	net->triangles = g_array_new (FALSE, FALSE, sizeof (guint32));
	for (i = 0; i < net->roots[1]; i++)
		for (k = 0; k < net->roots[0]; k++)
			split_cell (net, (gint64) k * leaf_size (net, 0), (gint64) i * leaf_size (net, 0), 0);
	balance (net);
	if (g_hash_table_size (net->leaves) >= MOST_LEAVES && detail >= 0.05)
		return;

	/* corners first, so that a leaf finds those of finer neighbours on its edges;
	 * in an order that is always the same */
	list = g_hash_table_get_keys_as_ptr_array (net->leaves);
	g_ptr_array_sort (list, compare_leaves);
	for (i = 0; i < list->len; i++)
	{
		const Leaf  *leaf = g_ptr_array_index (list, i);
		const gint64 s = leaf_size (net, leaf->level);

		for (k = 0; k < 4; k++)
			(void) corner (net, 2 * (leaf->x + ((k & 1u) ? s : 0)), 2 * (leaf->y + ((k & 2u) ? s : 0)), TRUE, NULL);
	}
	for (i = 0; i < list->len; i++)
	{
		const Leaf  *leaf = g_ptr_array_index (list, i);
		const gint64 s = leaf_size (net, leaf->level);
		const gint64 x = 2 * leaf->x;
		const gint64 y = 2 * leaf->y;
		const gint64 ring[8][2] = { { 0, 0 }, { s, 0 }, { 2 * s, 0 }, { 2 * s, s }, { 2 * s, 2 * s }, { s, 2 * s }, { 0, 2 * s }, { 0, s } };
		guint        around[8];
		guint        n = 0;
		guint        middle;

		for (k = 0; k < 8; k++)
		{
			gboolean    there = TRUE;
			const guint number = corner (net, x + ring[k][0], y + ring[k][1], FALSE, &there);

			if (there)
				around[n++] = number;
		}
		/* a cell with nothing across it is two triangles, turned about in turn */
		if (n == 4 && g_array_index (net->points, NetPoint, around[0]).open >= 0.0 && g_array_index (net->points, NetPoint, around[1]).open >= 0.0
		    && g_array_index (net->points, NetPoint, around[2]).open >= 0.0 && g_array_index (net->points, NetPoint, around[3]).open >= 0.0)
		{
			const guint odd = (guint) ((leaf->x / s + leaf->y / s) & 1);

			add_triangle (net, around[odd], around[1u + odd], around[2u + odd]);
			add_triangle (net, around[odd], around[2u + odd], around[(3u + odd) % 4u]);
			continue;
		}
		/* the middle of a finest cell is a corner of nobody */
		middle = add_point (net, 0.5 * (net_x (net, leaf->x) + net_x (net, leaf->x + s)), 0.5 * (net_y (net, leaf->y) + net_y (net, leaf->y + s)));
		for (k = 0; k < n; k++)
			clip_triangle (net, middle, around[k], around[(k + 1u) % n]);
	}
}

/* whether something is gone from the face at @up there */
static gboolean
is_gone (const Net *net,
         gdouble    x,
         gdouble    y,
         gdouble    up)
{
	gdouble front;
	gdouble back;

	_lrg_failure_scars_missing (scars_near (net, x, y), net->shape, x, y, &front, &back);
	return (up > 0.0 ? front : back) > gone_from (net);
}

/* Cuts triangles in two where the rim of a crater goes through them, or it would run in
 * steps from cell to cell. */
static void
cut_rims (Net     *net,
          gdouble  up)
{
	g_autoptr(GArray)  old = net->triangles;
	const guint32     *t = (const guint32 *) old->data;
	const guint        n_points = net->points->len;
	const guint        face = up > 0.0 ? 0u : 1u;
	g_autofree guint8 *gone = g_new (guint8, MAX (n_points, 1u));
	guint              i;
	guint              k;

	for (i = 0; i < n_points; i++)
		gone[i] = g_array_index (net->points, NetPoint, i).gone[face];
	net->triangles = g_array_sized_new (FALSE, FALSE, sizeof (guint32), old->len);
	pairs_clear (&net->cuts);
	pairs_init (&net->cuts, 256);
	for (i = 0; i + 2u < old->len; i += 3u)
	{
		guint32 c[3] = { t[i], t[i + 1u], t[i + 2u] };
		guint   middle[2];
		guint   odd = 3;

		for (k = 0; k < 3; k++)
			if (gone[c[k]] != gone[c[(k + 1u) % 3u]] && gone[c[k]] != gone[c[(k + 2u) % 3u]])
				odd = k;
		if (odd == 3)
		{
			g_array_append_vals (net->triangles, c, 3);
			continue;
		}
		for (k = 0; k < 2; k++)
		{
			const guint   from = c[odd];
			const guint   to = c[(odd + 1u + k) % 3u];
			const guint64 key = pair_of (MIN (from, to), MAX (from, to));
			guint32       found = pairs_get (&net->cuts, key);

			if (found == 0)
			{
				const NetPoint a = g_array_index (net->points, NetPoint, MIN (from, to));
				const NetPoint b = g_array_index (net->points, NetPoint, MAX (from, to));
				const gboolean first = gone[MIN (from, to)] != 0;
				gdouble        low = 0.0;
				gdouble        high = 1.0;
				guint          round;
				gdouble       *kept;
				gboolean       is_new;

				kept = cut_before (net, a.x, a.y, b.x, b.y, 2u + face, &is_new);
				for (round = 0; is_new && round < 8; round++)
				{
					const gdouble at = 0.5 * (low + high);

					if (is_gone (net, a.x + at * (b.x - a.x), a.y + at * (b.y - a.y), up) == first)
						low = at;
					else
						high = at;
				}
				/* never so near a corner that a triangle has no area */
				low = is_new ? CLAMP (0.5 * (low + high), 0.03, 0.97) : a.x + a.y < b.x + b.y ? *kept : 1.0 - *kept;
				*kept = a.x + a.y < b.x + b.y ? low : 1.0 - low;
				found = add_point (net, a.x + low * (b.x - a.x), a.y + low * (b.y - a.y)) + 1u;
				/* both ends are there, so it is too */
				{
					NetPoint *made = &g_array_index (net->points, NetPoint, found - 1u);

					made->open = 0.0;
					made->gone[face] = 2u;
					/* on the other face it is like its ends */
					if (a.gone[1u - face] == b.gone[1u - face] || a.gone[1u - face] == 2u || b.gone[1u - face] == 2u)
						made->gone[1u - face] = a.gone[1u - face] == 2u ? b.gone[1u - face] : a.gone[1u - face];
				}
				pairs_set (&net->cuts, key, found);
			}
			middle[k] = found - 1u;
		}
		add_triangle (net, c[odd], middle[0], middle[1]);
		add_triangle (net, middle[0], c[(odd + 1u) % 3u], c[(odd + 2u) % 3u]);
		add_triangle (net, middle[0], c[(odd + 2u) % 3u], middle[1]);
	}
}

static void
clear_net (Net *net)
{
	g_hash_table_unref (net->leaves);
	pairs_clear (&net->numbers);
	pairs_clear (&net->cuts);
	g_array_unref (net->points);
	g_array_unref (net->triangles);
}

static guint
find_root (guint *up,
           guint  i)
{
	while (up[i] != i)
	{
		up[i] = up[up[i]];
		i = up[i];
	}
	return i;
}

/* what hangs on nothing any more falls: triangles without a way to the edge */
static void
drop_islands (Net *net)
{
	const guint       n = net->points->len;
	g_autofree guint *up = g_new (guint, n + 1u);
	guint32          *t = (guint32 *) net->triangles->data;
	guint             i;
	guint             kept = 0;

	/* number n is the frame */
	for (i = 0; i <= n; i++)
		up[i] = i;
	for (i = 0; i < n; i++)
	{
		const NetPoint *point = &g_array_index (net->points, NetPoint, i);

		if (fabs (point->x) > 0.4999999 * net->shape->width || fabs (point->y) > 0.4999999 * net->shape->height)
			up[find_root (up, i)] = find_root (up, n);
	}
	for (i = 0; i + 2u < net->triangles->len; i += 3u)
	{
		up[find_root (up, t[i])] = find_root (up, t[i + 1u]);
		up[find_root (up, t[i + 1u])] = find_root (up, t[i + 2u]);
	}
	for (i = 0; i + 2u < net->triangles->len; i += 3u)
		if (find_root (up, t[i]) == find_root (up, n))
		{
			memmove (t + kept, t + i, 3u * sizeof *t);
			kept += 3u;
		}
	g_array_set_size (net->triangles, kept);
}

/* ==========================================================================
 * The mesh
 * ========================================================================== */

typedef struct
{
	GArray *positions;      /* gfloat */
	GArray *normals;
	GArray *uvs;
	GArray *colors;
	gfloat  light;          /* of the next corners, 1 in the open */
	GArray *indices[3];     /* guint32 for each slot */
} Out;

static guint
out_vertex (Out          *out,
            const gfloat *position,
            const gfloat *normal,
            gfloat        u,
            gfloat        v)
{
	const gfloat uv[2] = { u, v };

	g_array_append_vals (out->positions, position, 3);
	g_array_append_vals (out->normals, normal, 3);
	g_array_append_vals (out->uvs, uv, 2);
	{
		const gfloat color[4] = { out->light, out->light, out->light, 1.0f };

		g_array_append_vals (out->colors, color, 4);
	}
	return out->positions->len / 3u - 1u;
}

static void
face_normal (const gfloat *a,
             const gfloat *b,
             const gfloat *c,
             gfloat       *out)
{
	const gdouble e[3] = { b[0] - a[0], b[1] - a[1], b[2] - a[2] };
	const gdouble f[3] = { c[0] - a[0], c[1] - a[1], c[2] - a[2] };

	out[0] = (gfloat) (e[1] * f[2] - e[2] * f[1]);
	out[1] = (gfloat) (e[2] * f[0] - e[0] * f[2]);
	out[2] = (gfloat) (e[0] * f[1] - e[1] * f[0]);
}

static void
make_unit (gfloat *v,
           gfloat  otherwise)
{
	const gdouble length = sqrt ((gdouble) v[0] * v[0] + (gdouble) v[1] * v[1] + (gdouble) v[2] * v[2]);

	if (length > 1e-30)
	{
		v[0] = (gfloat) (v[0] / length);
		v[1] = (gfloat) (v[1] / length);
		v[2] = (gfloat) (v[2] / length);
	}
	else
	{
		v[0] = v[1] = 0.0f;
		v[2] = otherwise;
	}
}

static void
out_flat (Out          *out,
          guint         slot,
          const gfloat *a,
          const gfloat *b,
          const gfloat *c)
{
	const gfloat *p[3] = { a, b, c };
	gfloat        n[3];
	guint         k;

	face_normal (a, b, c, n);
	if (n[0] == 0.0f && n[1] == 0.0f && n[2] == 0.0f)
		return;
	make_unit (n, 1.0f);
	for (k = 0; k < 3; k++)
	{
		/* as large on the wall as on the face */
		const guint32 i = out_vertex (out, p[k], n, p[k][0] * 2.0f + p[k][2] * 2.0f, p[k][1] * 2.0f + p[k][2]);

		g_array_append_val (out->indices[slot], i);
	}
}

/* what a triangle of the net shows on the face at @up */
static guint
slot_of (const Net     *net,
         const guint32 *t,
         gdouble        x,
         gdouble        y,
         gdouble        up)
{
	const guint         face = up > 0.0 ? 0u : 1u;
	gboolean            gone = FALSE;
	gboolean            known = FALSE;
	const FailureShape *shape = net->shape;
	const GArray       *near_by = scars_near (net, x, y);
	guint               i;

	/* rims run along edges: any corner that is not on one tells for all of it */
	for (i = 0; net->has_rims && !known && i < 3; i++)
	{
		const guint8 here = g_array_index (net->points, NetPoint, t[i]).gone[face];

		known = here != 2u;
		gone = here == 1u;
	}
	if (known ? gone : is_gone (net, x, y, up))
	{
		/* crushed glass is white */
		for (i = 0; !shape->rough && i < near_by->len; i++)
		{
			const FailureScar *scar = &g_array_index (near_by, FailureScar, i);

			if (scar->mark.cracks > 0 && hypot (x - scar->at[0], y - scar->at[1]) < scar->reach)
				return LRG_FAILURE_SHEET_SLOT_CRACK;
		}
		return LRG_FAILURE_SHEET_SLOT_INSIDE;
	}
	return LRG_FAILURE_SHEET_SLOT_SKIN;
}

/* How much light gets to a place that is @deep in something @wide: that of the part of the
 * sky one sees from there. */
static gfloat
light_in (gdouble deep,
          gdouble wide)
{
	const gdouble t = MAX (deep, 0.0) / MAX (0.9 * wide, 1e-6);

	return (gfloat) MAX (1.0 / (1.0 + t * t), 0.002);
}

/* What a triangle with so much light at its corners has: that of its middle.  The wall of
 * a bore is one from the day at its mouth to the dark at its end, and most of it is dark. */
gfloat
_lrg_failure_light_of (gfloat a,
                       gfloat b,
                       gfloat c)
{
	const gfloat t = (sqrtf (MAX (1.0f / MAX (a, 0.002f) - 1.0f, 0.0f)) + sqrtf (MAX (1.0f / MAX (b, 0.002f) - 1.0f, 0.0f)) +
	                  sqrtf (MAX (1.0f / MAX (c, 0.002f) - 1.0f, 0.0f))) / 3.0f;

	return MAX (1.0f / (1.0f + t * t), 0.015f);
}

/* the same for what is gone from the face at @up at @point of the net */
static gfloat
light_at (const Net *net,
          guint      point,
          gdouble    up)
{
	const NetPoint *p = &g_array_index (net->points, NetPoint, point);
	const GArray   *near_by = scars_near (net, p->x, p->y);
	const gdouble   deep = p->missing[up > 0.0 ? 0 : 1];
	gdouble         wide = 0.0;
	guint           i;

	if (!(deep > 1e-4))
		return 1.0f;
	for (i = 0; i < near_by->len; i++)
	{
		const FailureScar    *scar = &g_array_index (near_by, FailureScar, i);
		const LrgFailureMark *mark = &scar->mark;
		const gboolean        hit = scar->side * up > 0.0;
		gdouble               own;

		if (hypot (p->x - scar->at[0], p->y - scar->at[1]) > scar->reach)
			continue;
		own = hit ? mark->crater_radius : MAX (mark->scab_radius, mark->exit_radius);
		/* a bore goes on where the crater ends */
		if (hit && mark->stuck && !mark->through && deep > 1.05 * mark->crater_depth)
			own = mark->radius;
		wide = MAX (wide, own);
	}
	return wide > 0.0 ? light_in (deep, wide) : 1.0f;
}

static void
build_faces (Net     *net,
             Out     *out,
             gfloat **places)
{
	const guint32 *t = (const guint32 *) net->triangles->data;
	const guint    n = net->points->len;
	const guint    n_triangles = net->triangles->len / 3u;
	guint          face;
	guint          i;
	guint          k;

	for (face = 0; face < 2; face++)
	{
		const gdouble       up = face == 0 ? 1.0 : -1.0;
		gfloat             *p = places[face];
		g_autofree guint8  *slots = g_new (guint8, MAX (n_triangles, 1u));
		guint               slot;

		for (i = 0; i < n_triangles; i++)
		{
			gdouble x = 0.0;
			gdouble y = 0.0;

			for (k = 0; k < 3; k++)
			{
				x += g_array_index (net->points, NetPoint, t[3u * i + k]).x / 3.0;
				y += g_array_index (net->points, NetPoint, t[3u * i + k]).y / 3.0;
			}
			slots[i] = (guint8) slot_of (net, t + 3u * i, x, y, up);
		}
		for (slot = 0; slot < 3; slot++)
		{
			const gboolean     flat = slot != LRG_FAILURE_SHEET_SLOT_SKIN && net->shape->rough;
			g_autofree gfloat *normals = flat ? NULL : g_new0 (gfloat, 3u * MAX (n, 1u));
			g_autofree guint  *numbers = flat ? NULL : g_new0 (guint, MAX (n, 1u));

			for (i = 0; !flat && i < n_triangles; i++)
			{
				const guint32 a = t[3u * i];
				const guint32 b = t[3u * i + (face == 0 ? 1u : 2u)];
				const guint32 c = t[3u * i + (face == 0 ? 2u : 1u)];
				gfloat        normal[3];

				if (slots[i] != slot)
					continue;
				face_normal (p + 3u * a, p + 3u * b, p + 3u * c, normal);
				for (k = 0; k < 3; k++)
				{
					normals[3u * a + k] += normal[k];
					normals[3u * b + k] += normal[k];
					normals[3u * c + k] += normal[k];
				}
			}
			for (i = 0; i < n_triangles; i++)
			{
				const guint32 c[3] = { t[3u * i], t[3u * i + (face == 0 ? 1u : 2u)], t[3u * i + (face == 0 ? 2u : 1u)] };
				gboolean      dark;

				if (slots[i] != slot)
					continue;
				out->light = slot == LRG_FAILURE_SHEET_SLOT_SKIN ? 1.0f : _lrg_failure_light_of (light_at (net, c[0], up), light_at (net, c[1], up), light_at (net, c[2], up));
				if (flat)
				{
					out_flat (out, slot, p + 3u * c[0], p + 3u * c[1], p + 3u * c[2]);
					continue;
				}
				/* one in the dark shares no corner with one in the light */
				dark = out->light < 0.5f;
				for (k = 0; k < 3; k++)
				{
					const guint at = c[k];
					guint32     index;

					if (dark || numbers[at] == 0)
					{
						const NetPoint *point = &g_array_index (net->points, NetPoint, at);

						make_unit (normals + 3u * at, (gfloat) up);
						if (!dark && slot != LRG_FAILURE_SHEET_SLOT_SKIN)
							out->light = MAX (light_at (net, at, up), 0.015f);
						index = out_vertex (out, p + 3u * at, normals + 3u * at, (gfloat) (up * point->x / net->shape->width + 0.5),
						                          (gfloat) (0.5 - point->y / net->shape->height));
						if (!dark)
							numbers[at] = index + 1u;
					}
					else
						index = numbers[at] - 1u;
					g_array_append_val (out->indices[slot], index);
				}
			}
		}
	}
}

/* where the net ends the two faces are joined */
static void
build_walls (Net     *net,
             Out     *out,
             gfloat **places)
{
	const guint32        *t = (const guint32 *) net->triangles->data;
	PairTable             seen;
	gdouble               wide_hole = 0.005;
	guint                 i;
	guint                 k;

	for (i = 0; i < net->scars->len; i++)
		wide_hole = MAX (wide_hole, MAX (g_array_index (net->scars, FailureScar, i).mark.open_radius, g_array_index (net->scars, FailureScar, i).mark.exit_radius));
	pairs_init (&seen, net->triangles->len + 1u);
	for (i = 0; i < net->triangles->len; i += 3u)
		for (k = 0; k < 3; k++)
			pairs_set (&seen, pair_of (t[i + k], t[i + (k + 1u) % 3u]), 1u);
	for (i = 0; i < net->triangles->len; i += 3u)
		for (k = 0; k < 3; k++)
		{
			const guint32   a = t[i + k];
			const guint32   b = t[i + (k + 1u) % 3u];
			const NetPoint *pa = &g_array_index (net->points, NetPoint, a);
			const NetPoint *pb = &g_array_index (net->points, NetPoint, b);
			const gfloat   *top = places[0];
			const gfloat   *low = places[1];
			guint           slot = LRG_FAILURE_SHEET_SLOT_INSIDE;

			if (pairs_get (&seen, pair_of (b, a)) != 0)
				continue;
			if ((fabs (pa->x) > 0.4999999 * net->shape->width && fabs (pb->x) > 0.4999999 * net->shape->width)
			    || (fabs (pa->y) > 0.4999999 * net->shape->height && fabs (pb->y) > 0.4999999 * net->shape->height))
				slot = LRG_FAILURE_SHEET_SLOT_SKIN;
			/* half way through a hole */
			out->light = slot == LRG_FAILURE_SHEET_SLOT_SKIN ? 1.0f : light_in (0.3 * net->shape->thick, wide_hole);
			out_flat (out, slot, top + 3u * a, low + 3u * a, low + 3u * b);
			out_flat (out, slot, top + 3u * a, low + 3u * b, top + 3u * b);
			out->light = 1.0f;
		}
	pairs_clear (&seen);
}

/* ==========================================================================
 * Cracks
 * ========================================================================== */

typedef struct
{
	gdouble a[2];
	gdouble b[2];
	gdouble wide;       /* m at a */
	gfloat  low[2];     /* its box */
	gfloat  high[2];
	guint   scar;
} Crack;

/* where a - b meets c - d, as a share of a - b; above 1 for nowhere */
static gdouble
meet (const gdouble *a,
      const gdouble *b,
      const gdouble *c,
      const gdouble *d)
{
	const gdouble r[2] = { b[0] - a[0], b[1] - a[1] };
	const gdouble s[2] = { d[0] - c[0], d[1] - c[1] };
	const gdouble cross = r[0] * s[1] - r[1] * s[0];
	gdouble       t;
	gdouble       u;

	if (fabs (cross) < 1e-18)
		return 2.0;
	t = ((c[0] - a[0]) * s[1] - (c[1] - a[1]) * s[0]) / cross;
	u = ((c[0] - a[0]) * r[1] - (c[1] - a[1]) * r[0]) / cross;
	return t > 1e-9 && t <= 1.0 && u >= 0.0 && u <= 1.0 ? t : 2.0;
}

/* Adds a piece of a crack.  It ends at an older one, for there is nothing across
 * that it could pull at: that is how one tells which shot came first.  Returns whether
 * it goes on. */
static gboolean
add_crack (const Net     *net,
           GArray        *cracks,
           guint          n_older,
           const gdouble *a,
           const gdouble *b,
           gdouble        wide,
           guint          scar)
{
	const gdouble corners[4][2] = {
		{ -0.5 * net->shape->width, -0.5 * net->shape->height }, { 0.5 * net->shape->width, -0.5 * net->shape->height },
		{ 0.5 * net->shape->width, 0.5 * net->shape->height }, { -0.5 * net->shape->width, 0.5 * net->shape->height }
	};
	const gdouble low[2] = { MIN (a[0], b[0]), MIN (a[1], b[1]) };
	const gdouble high[2] = { MAX (a[0], b[0]), MAX (a[1], b[1]) };
	gdouble       best = 2.0;
	Crack         crack;
	guint         i;

	for (i = 0; i < 4; i++)
		best = MIN (best, meet (a, b, corners[i], corners[(i + 1u) % 4u]));
	for (i = 0; i < n_older; i++)
	{
		const Crack *old = &g_array_index (cracks, Crack, i);

		if (old->low[0] > high[0] || old->high[0] < low[0] || old->low[1] > high[1] || old->high[1] < low[1])
			continue;
		best = MIN (best, meet (a, b, old->a, old->b));
	}
	crack.a[0] = a[0];
	crack.a[1] = a[1];
	crack.b[0] = a[0] + MIN (best, 1.0) * (b[0] - a[0]);
	crack.b[1] = a[1] + MIN (best, 1.0) * (b[1] - a[1]);
	for (i = 0; i < 2; i++)
	{
		crack.low[i] = (gfloat) MIN (crack.a[i], crack.b[i]) - 1e-6f;
		crack.high[i] = (gfloat) MAX (crack.a[i], crack.b[i]) + 1e-6f;
	}
	crack.wide = wide;
	crack.scar = scar;
	/* it is not drawn over a hole */
	if (_lrg_failure_scars_open (scars_near (net, 0.5 * (crack.a[0] + crack.b[0]), 0.5 * (crack.a[1] + crack.b[1])), net->shape,
	                             0.5 * (crack.a[0] + crack.b[0]), 0.5 * (crack.a[1] + crack.b[1])) > 0.0)
		g_array_append_val (cracks, crack);
	return best > 1.0;
}

#define CRACK_STEPS (14u)

/* one of long ago is drawn in fewer pieces */
static guint
crack_steps (const FailureScar *scar)
{
	return scar->detail >= 0.99 ? CRACK_STEPS : scar->detail > 0.5 ? 9u : 6u;
}

static void
crack_scar (const Net         *net,
            const FailureScar *scar,
            guint              number,
            GArray            *cracks)
{
	const LrgFailureMark *mark = &scar->mark;
	const guint           n = MIN (mark->cracks, 48u);
	const guint           steps = crack_steps (scar);
	const guint           n_older = cracks->len;
	const gdouble         begin = MAX (MAX (mark->open_radius, mark->crater_radius) * 0.8, 1e-4);
	const gdouble         wide = net->shape->rough ? 6e-4 : 5e-4;
	g_autofree gdouble   *ends = g_new0 (gdouble, 2u * MAX (n, 1u) * (steps + 1u));
	g_autofree guint     *lasts = g_new0 (guint, MAX (n, 1u));
	guint64               luck = scar->seed ^ 0x6372616bu;
	const gdouble         turn = TAU * failure_unit (&luck);
	guint                 i;
	guint                 k;

	if (n == 0 || !(mark->crack_length > begin))
		return;
	for (i = 0; i < n; i++)
	{
		const gdouble length = mark->crack_length * (0.45 + 0.55 * failure_unit (&luck));
		gdouble       heading = turn + TAU * (i + 0.55 * (failure_unit (&luck) - 0.5)) / n;
		gdouble       at[2] = { scar->at[0] + begin * cos (heading), scar->at[1] + begin * sin (heading) };

		gdouble       gone = 0.0;

		ends[2u * i * (steps + 1u)] = at[0];
		ends[2u * i * (steps + 1u) + 1u] = at[1];
		for (k = 0; k < steps; k++)
		{
			/* short steps near the hole, long ones further out */
			gdouble       step = (length - begin) * (2.0 * k + 1.0) / (steps * steps);
			gdouble       to[2];
			gboolean      on;
			gboolean      last = FALSE;

			/* it has not come further yet */
			if (scar->grown > 0.0 && gone + step > scar->grown)
			{
				step = MAX (scar->grown - gone, 1e-6);
				last = TRUE;
			}
			gone += step;

			heading += (net->shape->rough ? 0.55 : 0.12) * (failure_unit (&luck) - 0.5);
			to[0] = at[0] + step * cos (heading);
			to[1] = at[1] + step * sin (heading);
			on = add_crack (net, cracks, n_older, at, to, wide * (1.0 - 0.7 * k / steps), number);
			memcpy (at, to, sizeof at);
			memcpy (ends + 2u * (i * (steps + 1u) + k + 1u), at, sizeof at);
			lasts[i] = k + 1u;
			if (!on || last)
				break;
		}
	}
	/* The sectors between them bend like tongues and break across: straight pieces
	 * from one crack to the next, not circles. */
	for (k = 0; k < mark->rings && n >= 3 && !net->shape->rough; k++)
	{
		const guint at = MIN (3u + 2u * k, steps);

		for (i = 0; i < n; i++)
		{
			const guint    next = (i + 1u) % n;
			const gint     off = (gint) (failure_random (&luck) % 3u) - 1;
			const guint    here = (guint) CLAMP ((gint) at + off, 1, (gint) steps);
			const gdouble *a = ends + 2u * (i * (steps + 1u) + here);
			const gdouble *b = ends + 2u * (next * (steps + 1u) + at);

			if (failure_unit (&luck) < 0.3 || here > lasts[i] || at > lasts[next])
				continue;
			(void) add_crack (net, cracks, n_older, a, b, 0.6 * wide, number);
		}
	}
}

/* a crack is a gap between two faces like the skin, and glints as glass does */
static void
two_sided (Out          *out,
           const gfloat *a,
           const gfloat *b,
           const gfloat *c,
           const gfloat *d)
{
	out_flat (out, LRG_FAILURE_SHEET_SLOT_SKIN, a, b, c);
	out_flat (out, LRG_FAILURE_SHEET_SLOT_SKIN, a, c, d);
	out_flat (out, LRG_FAILURE_SHEET_SLOT_SKIN, a, c, b);
	out_flat (out, LRG_FAILURE_SHEET_SLOT_SKIN, a, d, c);
}

/* Each piece of a crack is held against all that were there before it, so twice as many
 * take four times as long.  Four hundred stars of 24 cracks and three rings stay below. */
#define MOST_CRACKS (90000u)

/* the first scar whose cracks are drawn: of too many the old ones do without */
static guint
first_with_cracks (const GArray *scars)
{
	guint64 sum = 0;
	guint   i;

	for (i = scars->len; i > 0; i--)
	{
		const FailureScar *scar = &g_array_index (scars, FailureScar, i - 1u);

		sum += (guint64) MIN (scar->mark.cracks, 48u) * (crack_steps (scar) + scar->mark.rings);
		if (sum > MOST_CRACKS)
			return i;
	}
	return 0;
}

static void
build_cracks (const Net *net,
              Out       *out)
{
	g_autoptr(GArray) cracks = g_array_new (FALSE, FALSE, sizeof (Crack));
	guint             i;
	guint             face;

	out->light = 1.0f;
	for (i = first_with_cracks (net->scars); i < net->scars->len; i++)
		crack_scar (net, &g_array_index (net->scars, FailureScar, i), i, cracks);
	for (i = 0; i < cracks->len; i++)
	{
		const Crack       *crack = &g_array_index (cracks, Crack, i);
		const FailureScar *scar = &g_array_index (net->scars, FailureScar, crack->scar);
		const gdouble      dx = crack->b[0] - crack->a[0];
		const gdouble      dy = crack->b[1] - crack->a[1];
		const gdouble      length = MAX (sqrt (dx * dx + dy * dy), 1e-12);
		const gdouble      nx = -dy / length;
		const gdouble      ny = dx / length;
		const gdouble      half = 0.5 * crack->wide;
		gfloat             q[2][4][3];
		gboolean           whole = TRUE;

		if (length < 1e-9)
			continue;
		for (face = 0; face < 2; face++)
		{
			const gdouble up = face == 0 ? 1.0 : -1.0;
			guint         k;

			/* the hit face alone where it is not seen through */
			if (net->shape->rough && up * scar->side < 0.0 && !scar->mark.through)
				continue;
			place (scars_near (net, crack->a[0], crack->a[1]), net->shape, crack->a[0] - nx * half, crack->a[1] - ny * half, up, q[face][0]);
			place (scars_near (net, crack->b[0], crack->b[1]), net->shape, crack->b[0] - nx * half * 0.9, crack->b[1] - ny * half * 0.9, up, q[face][1]);
			place (scars_near (net, crack->b[0], crack->b[1]), net->shape, crack->b[0] + nx * half * 0.9, crack->b[1] + ny * half * 0.9, up, q[face][2]);
			place (scars_near (net, crack->a[0], crack->a[1]), net->shape, crack->a[0] + nx * half, crack->a[1] + ny * half, up, q[face][3]);
			for (k = 0; k < 4; k++)
				q[face][k][2] += (gfloat) (up * 1.5e-4);
			if (up > 0.0)
			{
				out_flat (out, LRG_FAILURE_SHEET_SLOT_CRACK, q[face][0], q[face][1], q[face][2]);
				out_flat (out, LRG_FAILURE_SHEET_SLOT_CRACK, q[face][0], q[face][2], q[face][3]);
			}
			else
			{
				out_flat (out, LRG_FAILURE_SHEET_SLOT_CRACK, q[face][0], q[face][2], q[face][1]);
				out_flat (out, LRG_FAILURE_SHEET_SLOT_CRACK, q[face][0], q[face][3], q[face][2]);
			}
		}
		/* in glass one sees the crack go through, a little aslant */
		if (!net->shape->rough && scar->detail > 0.5 && whole)
		{
			/* by the place alone, so that each piece goes on where the last ended */
			const gdouble la = 0.25 * net->shape->thick * noise (scar->seed, 14.0 * crack->a[0], 14.0 * crack->a[1]);
			const gdouble lb = 0.25 * net->shape->thick * noise (scar->seed, 14.0 * crack->b[0], 14.0 * crack->b[1]);
			gfloat        a[3];
			gfloat        b[3];
			gfloat        c[3];
			gfloat        d[3];

			place (scars_near (net, crack->a[0], crack->a[1]), net->shape, crack->a[0], crack->a[1], 1.0, a);
			place (scars_near (net, crack->b[0], crack->b[1]), net->shape, crack->b[0], crack->b[1], 1.0, b);
			place (scars_near (net, crack->b[0], crack->b[1]), net->shape, crack->b[0] + nx * lb, crack->b[1] + ny * lb, -1.0, c);
			place (scars_near (net, crack->a[0], crack->a[1]), net->shape, crack->a[0] + nx * la, crack->a[1] + ny * la, -1.0, d);
			two_sided (out, a, b, c, d);
		}
	}
}

LrgMeshData *
_lrg_failure_scars_make_mesh (const GArray       *scars,
                              const FailureShape *shape,
                              gdouble             detail,
                              FailureMemo        *memo)
{
	static const gchar *const names[3] = { "skin", "inside", "crack" };
	LrgMeshData              *mesh = lrg_mesh_data_new ();
	g_autoptr(GArray)         own = g_array_copy ((GArray *) scars);
	g_autofree gfloat        *top = NULL;
	g_autofree gfloat        *low = NULL;

	gfloat                   *places[2];
	Net                       net;
	Out                       out;
	guint                     i;
	guint                     slot;
	const gboolean            cracks = detail >= 0.5;

	memset (&net, 0, sizeof net);
	net.memo = memo != NULL ? memo : _lrg_failure_memo_new ();
	detail = CLAMP (detail, 0.02, 4.0);
	/* The last ones are looked at; those before them are drawn with less, each four times
	 * as many a little coarser, or a wall that was shot at for an hour would be nothing
	 * but triangles. */
	for (i = 0; i < own->len; i++)
	{
		const guint age = own->len - 1u - i;

		g_array_index (own, FailureScar, i).detail = age < 3u ? 1.0 : age < 12u ? 0.55 : age < 48u ? 0.35 : age < 160u ? 0.22 : 0.15;
	}
	scars = own;
	net.buckets = fill_buckets (scars, shape);
	for (;;)
	{
		build_net (&net, scars, shape, detail);
		/* many scars are drawn a little coarser each, or what came last would not
		 * be drawn at all */
		if (g_hash_table_size (net.leaves) < MOST_LEAVES || detail < 0.05)
			break;
		clear_net (&net);
		detail *= 0.75;
	}
	drop_islands (&net);
	/* what is far off or only for bodies does without */
	if (cracks)
	{
		cut_rims (&net, 1.0);
		cut_rims (&net, -1.0);
		net.has_rims = TRUE;
	}
	top = g_new (gfloat, 3u * MAX (net.points->len, 1u));
	low = g_new (gfloat, 3u * MAX (net.points->len, 1u));
	for (i = 0; i < net.points->len; i++)
	{
		const NetPoint *point = &g_array_index (net.points, NetPoint, i);

		const GArray   *near_by = scars_near (&net, point->x, point->y);

		place_known (near_by, shape, point->x, point->y, point->missing[0], point->missing[1], 1.0, top + 3u * i);
		place_known (near_by, shape, point->x, point->y, point->missing[0], point->missing[1], -1.0, low + 3u * i);
	}
	places[0] = top;
	places[1] = low;
	out.positions = g_array_new (FALSE, FALSE, sizeof (gfloat));
	out.normals = g_array_new (FALSE, FALSE, sizeof (gfloat));
	out.uvs = g_array_new (FALSE, FALSE, sizeof (gfloat));
	out.colors = g_array_new (FALSE, FALSE, sizeof (gfloat));
	out.light = 1.0f;
	for (slot = 0; slot < 3; slot++)
		out.indices[slot] = g_array_new (FALSE, FALSE, sizeof (guint32));
	build_faces (&net, &out, places);
	build_walls (&net, &out, places);
	/* far off nobody sees them, and nothing bumps into them */
	if (cracks)
		build_cracks (&net, &out);

	(void) lrg_mesh_data_add_vertices (mesh, (const gfloat *) out.positions->data, out.positions->len);
	(void) lrg_mesh_data_set_normals (mesh, (const gfloat *) out.normals->data, out.normals->len);
	(void) lrg_mesh_data_set_uvs (mesh, (const gfloat *) out.uvs->data, out.uvs->len);
	(void) lrg_mesh_data_set_colors (mesh, (const gfloat *) out.colors->data, out.colors->len);
	for (slot = 0; slot < 3; slot++)
	{
		if (out.indices[slot]->len > 0)
		{
			(void) lrg_mesh_data_begin_submesh (mesh, names[slot], slot);
			(void) lrg_mesh_data_add_indices (mesh, (const guint32 *) out.indices[slot]->data, out.indices[slot]->len);
		}
		lrg_mesh_data_set_material_slot_name (mesh, slot, names[slot]);
		g_array_unref (out.indices[slot]);
	}
	g_array_unref (out.positions);
	g_array_unref (out.normals);
	g_array_unref (out.uvs);
	g_array_unref (out.colors);
	clear_net (&net);
	for (i = 0; i < BUCKETS * BUCKETS; i++)
		g_array_unref (net.buckets[i]);
	g_free (net.buckets);
	if (memo == NULL)
		_lrg_failure_memo_free (net.memo);
	return mesh;
}
