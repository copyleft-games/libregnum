/* lrg-ocean.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgOcean: sums what its parts say of the water at a point.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-ocean.h"
#include "lrg-ocean-private.h"
#include "lrg-sea-private.h"
#include "lrg-sea-patch-private.h"
#include "lrg-surf-private.h"
#include "../liquid/lrg-liquid-private.h"
#include "../graphics/lrg-water-sea-private.h"

#define TAU       (2.0 * G_PI)
#define FOAM_N    LRG_OCEAN_FOAM_CELLS
#define FOAM_CELL LRG_OCEAN_FOAM_CELL
#define FOAM_LIFE (3.85f)     /* s, of foam on salt water (Monahan and Zietlow 1969) */
#define FOAM_ROWS (8)        /* looked at a step */
#define CHURNS    (1.0)      /* m/s, from where on air gets into the water */

struct _LrgOcean
{
	GObject          parent_instance;

	LrgLiquid       *liquid;
	LrgSea          *sea;
	LrgSeaPatch     *patch;
	LrgSurf         *surf;

	LrgSurfGround    ground;
	gpointer         ground_data;
	GDestroyNotify   ground_free;
	LrgOceanDryFunc  dry;
	gpointer         dry_data;
	GDestroyNotify   dry_free;

	gdouble          time;
	gdouble          step;            /* of the last lrg_ocean_advance() */
	gfloat           level;
	gfloat           tide_range;
	gdouble          tide_period;
	gdouble          tide_phase;
	gfloat           current[2];
	gfloat           tide_current[2];
	gfloat           flow[2];         /* now */
	gdouble          shift[2];        /* the way of the current so far */
	gdouble          middle[2];

	gfloat          *foam;            /* where the water was at rest */
	gint64           foam_corner[2];  /* cells, in water that goes with the current */
	guint            foam_row;
	guint            foam_serial;
	gdouble          foam_left;

	gfloat           algae;
	gfloat           sediment;
	gfloat           lens;
	gfloat          *bed;             /* the ground around the camera, for drawing */
	gint64           bed_corner[2];
	guint            bed_serial;
	guint            bed_row;
	gfloat          *shallows;        /* the surf, for drawing */
	guint            shallows_n;
};

static void lrg_ocean_field_init (LrgLiquidFieldInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgOcean, lrg_ocean, G_TYPE_OBJECT, G_IMPLEMENT_INTERFACE (LRG_TYPE_LIQUID_FIELD, lrg_ocean_field_init))

/* ==========================================================================
 * The water at a point
 * ========================================================================== */

/* What a tide does now: from -1 (low) to 1, and how fast it comes in. */
static void
follow_tide (LrgOcean *self)
{
	const gdouble turn = TAU * self->tide_phase;
	gfloat        level = self->level + 0.5f * self->tide_range * (gfloat) cos (turn);
	const gfloat  in = (gfloat) -sin (turn);
	guint         k;

	for (k = 0; k < 2; k++)
		self->flow[k] = self->current[k] + in * self->tide_current[k];
	lrg_sea_set_level (self->sea, level);
}

/* The near water lies on the waves of the sea like a skin: it is told by where
 * the water was at rest, which waves and currents carry about.  So what drifts
 * with the water makes no wake in it. */
static void
find_skin (LrgOcean *self,
           gdouble   x,
           gdouble   z,
           gdouble  *out)
{
	_lrg_sea_find_rest (self->sea, x - self->shift[0], z - self->shift[1], &out[0], &out[1]);
}

gfloat
lrg_ocean_get_ground (LrgOcean *self,
                      gfloat    x,
                      gfloat    z)
{
	gfloat y;

	g_return_val_if_fail (LRG_IS_OCEAN (self), 0.0f);
	if (self->ground == NULL || !isfinite (x) || !isfinite (z))
		return self->level - lrg_sea_get_depth (self->sea);
	y = self->ground (x, z, self->ground_data);
	return isfinite (y) ? y : self->level - lrg_sea_get_depth (self->sea);
}

gfloat
_lrg_ocean_get_surface (LrgOcean *self,
                        gfloat    x,
                        gfloat    z,
                        gfloat   *out_depth)
{
	const gfloat ground = lrg_ocean_get_ground (self, x, z);
	const gfloat level = lrg_sea_get_level (self->sea);
	const gfloat share = _lrg_surf_share (level - ground, lrg_sea_get_significant_height (self->sea));
	gfloat       y = level;
	gfloat       more = 0.0f;

	if (share > 0.0f)
		y += share * (lrg_sea_get_height (self->sea, (gfloat) (x - self->shift[0]), (gfloat) (z - self->shift[1])) - level);
	if (self->surf != NULL)
	{
		gfloat       ys;
		const gfloat count = lrg_surf_sample (self->surf, x, z, &ys, NULL, NULL);

		y += count * (ys - y);
	}
	if (self->patch != NULL && share > 0.0f)
	{
		gdouble at[2];

		find_skin (self, x, z, at);
		(void) lrg_sea_patch_sample (self->patch, at[0], at[1], 0.0f, &more, NULL, NULL);
	}
	y += share * more;
	if (out_depth != NULL)
		*out_depth = MAX (y - ground, 0.0f);
	return y;
}

gfloat
lrg_ocean_get_height (LrgOcean *self,
                      gfloat    x,
                      gfloat    z)
{
	g_return_val_if_fail (LRG_IS_OCEAN (self), 0.0f);
	if (!isfinite (x) || !isfinite (z))
		return lrg_sea_get_level (self->sea);
	return _lrg_ocean_get_surface (self, x, z, NULL);
}

/* Without the waves of the near water for a body that it answers itself. */
static gboolean
sample (LrgOcean        *self,
        const gfloat    *point,
        gboolean         near,
        LrgLiquidSample *out)
{
	const gfloat level = lrg_sea_get_level (self->sea);
	const gfloat high = lrg_sea_get_significant_height (self->sea);
	gfloat       ground;
	gfloat       share;
	gfloat       deep;
	LrgSeaPoint  at;
	gdouble      skin[2] = { 0.0, 0.0 };
	guint        k;

	if (!isfinite (point[0]) || !isfinite (point[2]) || (self->dry != NULL && self->dry (point, self->dry_data)))
		return FALSE;
	ground = lrg_ocean_get_ground (self, point[0], point[2]);
	/* land that no wave reaches */
	if (ground > level + 3.0f * high + 1.0f)
		return FALSE;
	share = _lrg_surf_share (level - ground, high);
	out->floor = ground;
	out->density = self->liquid->density;
	out->viscosity = self->liquid->viscosity;
	out->surface = level;
	out->excess = 0.0f;
	memset (out->velocity, 0, sizeof out->velocity);
	memset (out->acceleration, 0, sizeof out->acceleration);
	if (share > 0.0f)
	{
		const gfloat p[3] = { (gfloat) (point[0] - self->shift[0]), point[1], (gfloat) (point[2] - self->shift[1]) };

		_lrg_sea_sample_rest (self->sea, p, &at, skin);
		out->surface += share * (at.surface - level);
		out->excess = share * (at.surface - at.head);
		for (k = 0; k < 3; k++)
		{
			out->velocity[k] = share * at.velocity[k];
			out->acceleration[k] = share * at.acceleration[k];
		}
	}
	if (self->surf != NULL)
	{
		gfloat       y, depth, v[2];
		const gfloat count = lrg_surf_sample (self->surf, point[0], point[2], &y, &depth, v);

		if (count > 0.0f)
		{
			out->surface += count * (y - out->surface);
			out->excess *= 1.0f - count;
			for (k = 0; k < 3; k++)
			{
				out->velocity[k] *= 1.0f - count;
				out->acceleration[k] *= 1.0f - count;
			}
			out->velocity[0] += count * v[0];
			out->velocity[2] += count * v[1];
			if (depth <= 0.003f && count > 0.5f)
				return FALSE;
		}
	}
	deep = out->surface - (isfinite (point[1]) ? point[1] : out->surface);
	if (near && self->patch != NULL && share > 0.0f)
	{
		gfloat felt;
		gfloat v[3];

		if (lrg_sea_patch_sample (self->patch, skin[0], skin[1], deep, NULL, &felt, v))
		{
			out->surface += share * felt;
			for (k = 0; k < 3; k++)
				out->velocity[k] += share * v[k];
		}
	}
	if (self->flow[0] != 0.0f || self->flow[1] != 0.0f)
	{
		/* the power law of a stream over a ground: its mean is the current */
		const gfloat depth = MAX (out->surface - ground, 0.01f);
		const gfloat up = CLAMP (1.0f - deep / depth, 0.0f, 1.0f);
		const gfloat f = 8.0f / 7.0f * powf (up, 1.0f / 7.0f) * MIN (depth / 0.5f, 1.0f);

		out->velocity[0] += f * self->flow[0];
		out->velocity[2] += f * self->flow[1];
	}
	return out->surface > ground + 0.002f;
}

static gboolean
lrg_ocean_sample (LrgLiquidField  *field,
                  const gfloat    *point,
                  LrgLiquidSample *out)
{
	return sample (LRG_OCEAN (field), point, TRUE, out);
}

static gboolean
lrg_ocean_sample_for (LrgLiquidField  *field,
                      guint64          key,
                      const gfloat    *point,
                      LrgLiquidSample *out)
{
	LrgOcean *self = LRG_OCEAN (field);

	return sample (self, point, self->patch == NULL || !_lrg_sea_patch_holds (self->patch, key), out);
}

/* Foam around a place in the water at rest. */
static void
stamp_foam (LrgOcean *self,
            gdouble   a,
            gdouble   b,
            gfloat    radius,
            gfloat    amount)
{
	gint i, j;
	gint reach;

	amount = MIN (amount, 1.0f);
	radius = CLAMP (radius, 0.7f * FOAM_CELL, 0.25f * FOAM_N * FOAM_CELL);
	a = a / FOAM_CELL - (gdouble) self->foam_corner[0];
	b = b / FOAM_CELL - (gdouble) self->foam_corner[1];
	if (!(a > -FOAM_N && b > -FOAM_N && a < 2.0 * FOAM_N && b < 2.0 * FOAM_N))
		return;
	reach = (gint) ceilf (radius / FOAM_CELL);
	for (j = (gint) b - reach; j <= (gint) b + reach + 1; j++)
		for (i = (gint) a - reach; i <= (gint) a + reach + 1; i++)
		{
			const gfloat r = (gfloat) hypot (i - a, j - b) * FOAM_CELL / radius;

			if (i < 0 || j < 0 || i >= FOAM_N || j >= FOAM_N || r >= 1.0f)
				continue;
			self->foam[j * FOAM_N + i] = MAX (self->foam[j * FOAM_N + i], amount * (1.0f - r * r));
		}
}

/* Water that runs along something faster than about a metre a second takes air
 * in (Chanson 1996); four times as fast it is white.  @at is where the body is in
 * the water at rest, @last where it was: so what drifts along has no such wake. */
static void
churn (LrgOcean               *self,
       const LrgLiquidFloater *floater,
       const gdouble          *at,
       const gdouble          *last)
{
	const gdouble way[2] = { at[0] - last[0], at[1] - last[1] };
	const gdouble far = hypot (way[0], way[1]);
	const gdouble speed = self->step > 0.0 ? far / self->step : 0.0;
	const gfloat  white = (gfloat) CLAMP ((speed - CHURNS) / (3.0 * CHURNS), 0.0, 1.0);
	gfloat        length;
	gfloat        width;
	gfloat        along;

	/* faster than that nothing floats: it was put there */
	if (white <= 0.0f || speed > 60.0)
		return;
	/* half of the outline along its way and across it */
	along = (gfloat) fabs ((way[0] * cosf (floater->heading) + way[1] * sinf (floater->heading)) / far);
	length = along * floater->half[0] + (1.0f - along) * floater->half[1];
	width = along * floater->half[1] + (1.0f - along) * floater->half[0];
	/* behind it, where the water closes, and less of it where it parts */
	stamp_foam (self, at[0] - way[0] / far * length, at[1] - way[1] / far * length, 0.9f * width, white);
	stamp_foam (self, at[0] + way[0] / far * length, at[1] + way[1] / far * length, 0.6f * width, 0.5f * white);
}

static gboolean
lrg_ocean_hold (LrgLiquidField         *field,
                guint64                 key,
                const LrgLiquidFloater *floater,
                gfloat                 *out_force,
                gfloat                 *out_torque)
{
	LrgOcean     *self = LRG_OCEAN (field);
	gdouble          corner[2];
	gdouble          p[2];
	gdouble          side;
	gdouble          edge;
	gfloat           cell;
	LrgSeaPoint      sea;
	LrgLiquidFloater there;
	gfloat           felt = 1.0f;

	if (self->patch == NULL)
		return FALSE;
	cell = lrg_sea_patch_get_cell_size (self->patch);
	side = (gdouble) lrg_sea_patch_get_n_cells (self->patch) * cell;
	lrg_sea_patch_get_corner (self->patch, &corner[0], &corner[1]);
	/* It has to be large enough for the cells, and not in the sides that fade;
	 * what has begun goes on a little longer. */
	edge = side * (_lrg_sea_patch_holds (self->patch, key) ? 0.15 : 0.2);
	if (floater != NULL)
	{
		const gfloat at[3] = { (gfloat) (floater->point[0] - self->shift[0]), 1e6f, (gfloat) (floater->point[2] - self->shift[1]) };

		_lrg_sea_sample_rest (self->sea, at, &sea, p);
		/* What is under water altogether presses on nothing: the water has closed over it.
		 * While it goes down the surface feels it less and less, as waves as long as it is
		 * wide are felt less with depth. */
		if (floater->waterplane < 1e-3f * floater->half[0] * floater->half[1] && floater->volume > 0.0f)
		{
			const gfloat wide = MAX (MIN (floater->half[0], floater->half[1]), 0.1f);
			const gfloat high = floater->volume / (4.0f * MAX (floater->half[0], 0.1f) * wide);
			const gfloat over = sea.surface - floater->point[1] - 0.5f * high;

			felt = expf (-MAX (over, 0.0f) / wide);
		}
	}
	if (floater == NULL || !(floater->volume > 0.0f) || felt < 0.01f || MIN (floater->half[0], floater->half[1]) < cell || p[0] < corner[0] + edge ||
	    p[0] > corner[0] + side - edge || p[1] < corner[1] + edge || p[1] > corner[1] + side - edge)
	{
		lrg_sea_patch_hold (self->patch, key, 0.0, 0.0, 0.0f, 0.0f, 0.0f, 0.0f);
		return FALSE;
	}
	/* first what the last step gave, then where it is for the next */
	there = *floater;
	there.volume *= felt;
	{
		/* on a slope of the sea a deck that lies with it is level */
		guint k;

		for (k = 0; k < 2; k++)
		{
			there.tilt[k] -= sea.slope[k];
			there.next_tilt[k] -= sea.slope[k];
		}
	}
	(void) _lrg_sea_patch_answer (self->patch, key, &there, out_force, out_torque);
	{
		gdouble last[2];

		if (_lrg_sea_patch_where (self->patch, key, last))
			churn (self, floater, p, last);
	}
	lrg_sea_patch_hold (self->patch, key, p[0], p[1], floater->half[0], floater->half[1], floater->heading, felt * floater->next_volume);
	_lrg_sea_patch_tilt (self->patch, key, there.next_tilt, floater->waterplane);
	return TRUE;
}

void
_lrg_ocean_strike (LrgOcean     *self,
                   const gfloat *point,
                   gfloat        radius,
                   gfloat        impulse)
{
	gdouble at[2];

	if (self->patch == NULL || !isfinite (point[0]) || !isfinite (point[2]))
		return;
	find_skin (self, point[0], point[2], at);
	lrg_sea_patch_push (self->patch, at[0], at[1], radius, impulse, 0.0f);
}

static void
lrg_ocean_field_init (LrgLiquidFieldInterface *iface)
{
	iface->sample = lrg_ocean_sample;
	iface->sample_for = lrg_ocean_sample_for;
	iface->hold = lrg_ocean_hold;
}

/* ==========================================================================
 * Foam
 * ========================================================================== */

static void
move_foam (LrgOcean *self)
{
	const gint64 to[2] = { (gint64) floor ((self->middle[0] - self->shift[0]) / FOAM_CELL + 0.5) - FOAM_N / 2,
	                       (gint64) floor ((self->middle[1] - self->shift[1]) / FOAM_CELL + 0.5) - FOAM_N / 2 };
	const gint64 dx = to[0] - self->foam_corner[0];
	const gint64 dz = to[1] - self->foam_corner[1];
	guint        row;

	if (ABS (dx) < 2 && ABS (dz) < 2)
		return;
	self->foam_corner[0] = to[0];
	self->foam_corner[1] = to[1];
	if (ABS (dx) >= FOAM_N || ABS (dz) >= FOAM_N)
	{
		memset (self->foam, 0, FOAM_N * FOAM_N * sizeof (gfloat));
		return;
	}
	for (row = 0; row < FOAM_N; row++)
	{
		const gint64 z = dz >= 0 ? (gint64) row : (gint64) FOAM_N - 1 - row;
		const gint64 from = z + dz;
		gfloat      *line = self->foam + z * FOAM_N;
		const gsize  keep = (gsize) (FOAM_N - ABS (dx));

		if (from < 0 || from >= FOAM_N)
			memset (line, 0, FOAM_N * sizeof (gfloat));
		else if (dx >= 0)
		{
			memmove (line, self->foam + from * FOAM_N + dx, keep * sizeof (gfloat));
			memset (line + keep, 0, (gsize) dx * sizeof (gfloat));
		}
		else
		{
			memmove (line - dx, self->foam + from * FOAM_N, keep * sizeof (gfloat));
			memset (line, 0, (gsize) -dx * sizeof (gfloat));
		}
	}
}

/* Some rows of the map a step: what falls over there makes foam. */
static void
make_foam (LrgOcean *self)
{
	const gfloat  breaks = _lrg_sea_get_breaks (self->sea);
	const gfloat *near = self->patch != NULL && !lrg_sea_patch_is_calm (self->patch) ? _lrg_sea_patch_get_breaking (self->patch) : NULL;
	gfloat        fold[FOAM_N];
	gdouble       pc[2] = { 0.0, 0.0 };
	gfloat        cell = 1.0f;
	gint          n = 0;
	guint         i;
	guint         x;

	if (near != NULL)
	{
		cell = lrg_sea_patch_get_cell_size (self->patch);
		n = (gint) lrg_sea_patch_get_n_cells (self->patch);
		lrg_sea_patch_get_corner (self->patch, &pc[0], &pc[1]);
	}
	for (i = 0; i < FOAM_ROWS; i++)
	{
		const guint   z = self->foam_row;
		const gdouble b = (gdouble) (self->foam_corner[1] + z) * FOAM_CELL;
		gfloat       *row = self->foam + z * FOAM_N;

		self->foam_row = (self->foam_row + 1) % FOAM_N;
		if (breaks > -0.5f)
		{
			_lrg_sea_fold_row (self->sea, (gdouble) self->foam_corner[0] * FOAM_CELL, b, FOAM_CELL, FOAM_N, fold);
			for (x = 0; x < FOAM_N; x++)
			{
				/* only what falls over just now, about a tenth of what is white
				 * (Monahan and Lu 1990); the rest is what it leaves behind */
				const gfloat s = CLAMP ((breaks - 0.03f - fold[x]) / 0.12f, 0.0f, 1.0f);

				row[x] = MAX (row[x], s);
			}
		}
		if (near != NULL)
		{
			for (x = 0; x < FOAM_N; x++)
			{
				const gdouble cx = ((gdouble) (self->foam_corner[0] + x) * FOAM_CELL - pc[0]) / cell;
				const gdouble cz = (b - pc[1]) / cell;

				if (cx > 0.0 && cz > 0.0 && cx < n - 1 && cz < n - 1)
					row[x] = MAX (row[x], near[(gsize) cz * (gsize) n + (gsize) cx]);
			}
		}
	}
}

static void
age_foam (LrgOcean *self,
          gfloat    dt)
{
	const gfloat keep = expf (-dt / FOAM_LIFE);
	guint        i;

	for (i = 0; i < FOAM_N * FOAM_N; i++)
		self->foam[i] = self->foam[i] > 1e-4f ? self->foam[i] * keep : 0.0f;
	self->foam_serial++;
}

gfloat
lrg_ocean_get_foam (LrgOcean *self,
                    gfloat    x,
                    gfloat    z)
{
	gdouble a, b;

	g_return_val_if_fail (LRG_IS_OCEAN (self), 0.0f);
	if (!isfinite (x) || !isfinite (z))
		return 0.0f;
	_lrg_sea_find_rest (self->sea, x - self->shift[0], z - self->shift[1], &a, &b);
	a = a / FOAM_CELL - (gdouble) self->foam_corner[0];
	b = b / FOAM_CELL - (gdouble) self->foam_corner[1];
	if (!(a >= 0.0 && b >= 0.0 && a < FOAM_N - 1.0 && b < FOAM_N - 1.0))
		return 0.0f;
	{
		const gfloat *f = self->foam + (gsize) b * FOAM_N + (gsize) a;
		const gfloat  u = (gfloat) (a - floor (a));
		const gfloat  v = (gfloat) (b - floor (b));

		return (1.0f - v) * ((1.0f - u) * f[0] + u * f[1]) + v * ((1.0f - u) * f[FOAM_N] + u * f[FOAM_N + 1]);
	}
}

void
lrg_ocean_add_foam (LrgOcean *self,
                    gfloat    x,
                    gfloat    z,
                    gfloat    radius,
                    gfloat    amount)
{
	gdouble a, b;

	g_return_if_fail (LRG_IS_OCEAN (self));
	if (!isfinite (x) || !isfinite (z) || !isfinite (radius) || !(amount > 0.0f))
		return;
	_lrg_sea_find_rest (self->sea, x - self->shift[0], z - self->shift[1], &a, &b);
	stamp_foam (self, a, b, radius, amount);
}

const gfloat *
_lrg_ocean_get_foam_map (LrgOcean *self,
                         gdouble  *out_corner,
                         guint    *out_serial)
{
	out_corner[0] = (gdouble) self->foam_corner[0] * FOAM_CELL + self->shift[0];
	out_corner[1] = (gdouble) self->foam_corner[1] * FOAM_CELL + self->shift[1];
	*out_serial = self->foam_serial;
	return self->foam;
}

/* ==========================================================================
 * The object
 * ========================================================================== */

static void
lrg_ocean_dispose (GObject *object)
{
	LrgOcean *self = LRG_OCEAN (object);

	/* the surf asks the ground */
	g_clear_object (&self->surf);
	if (self->ground_free != NULL)
		self->ground_free (self->ground_data);
	self->ground = NULL;
	self->ground_free = NULL;
	if (self->dry_free != NULL)
		self->dry_free (self->dry_data);
	self->dry = NULL;
	self->dry_free = NULL;
	G_OBJECT_CLASS (lrg_ocean_parent_class)->dispose (object);
}

static void
lrg_ocean_finalize (GObject *object)
{
	LrgOcean *self = LRG_OCEAN (object);

	g_clear_object (&self->sea);
	g_clear_object (&self->patch);
	lrg_liquid_free (self->liquid);
	g_free (self->foam);
	g_free (self->bed);
	g_free (self->shallows);
	G_OBJECT_CLASS (lrg_ocean_parent_class)->finalize (object);
}

static void
lrg_ocean_class_init (LrgOceanClass *klass)
{
	G_OBJECT_CLASS (klass)->dispose = lrg_ocean_dispose;
	G_OBJECT_CLASS (klass)->finalize = lrg_ocean_finalize;
}

static void
lrg_ocean_init (LrgOcean *self)
{
	self->sea = lrg_sea_new ();
	self->tide_period = 44714.0;
	self->algae = 0.1f;
	self->foam = g_new0 (gfloat, FOAM_N * FOAM_N);
	self->foam_corner[0] = self->foam_corner[1] = -FOAM_N / 2;
}

LrgOcean *
lrg_ocean_new (const LrgLiquid *liquid)
{
	LrgOcean *self = g_object_new (LRG_TYPE_OCEAN, NULL);

	self->liquid = liquid != NULL ? _lrg_liquid_copy_checked (liquid) : lrg_liquid_new_preset ("sea-water");
	lrg_ocean_set_patch (self, 128, 0.5f);
	return self;
}

LrgSea *
lrg_ocean_get_sea (LrgOcean *self)
{
	g_return_val_if_fail (LRG_IS_OCEAN (self), NULL);
	return self->sea;
}

LrgSeaPatch *
lrg_ocean_get_patch (LrgOcean *self)
{
	g_return_val_if_fail (LRG_IS_OCEAN (self), NULL);
	return self->patch;
}

LrgSurf *
lrg_ocean_get_surf (LrgOcean *self)
{
	g_return_val_if_fail (LRG_IS_OCEAN (self), NULL);
	return self->surf;
}

const LrgLiquid *
lrg_ocean_get_liquid (LrgOcean *self)
{
	g_return_val_if_fail (LRG_IS_OCEAN (self), NULL);
	return self->liquid;
}

void
lrg_ocean_set_patch (LrgOcean *self,
                     guint     n_cells,
                     gfloat    cell)
{
	g_return_if_fail (LRG_IS_OCEAN (self));
	if (self->patch != NULL && n_cells == lrg_sea_patch_get_n_cells (self->patch) && cell == lrg_sea_patch_get_cell_size (self->patch))
		return;
	g_clear_object (&self->patch);
	if (n_cells == 0)
		return;
	self->patch = lrg_sea_patch_new (n_cells, cell);
	lrg_sea_patch_set_water (self->patch, lrg_sea_get_depth (self->sea), self->liquid->density);
	lrg_sea_patch_move_to (self->patch, self->middle[0] - self->shift[0], self->middle[1] - self->shift[1]);
}

/* The surf asks through here, so that it never holds data that was freed. */
static gfloat
ground_for_surf (gfloat   x,
                 gfloat   z,
                 gpointer data)
{
	return lrg_ocean_get_ground (data, x, z);
}

void
lrg_ocean_set_surf (LrgOcean *self,
                    guint     n_cells,
                    gfloat    cell)
{
	g_return_if_fail (LRG_IS_OCEAN (self));
	if (self->surf != NULL && n_cells == lrg_surf_get_n_cells (self->surf) && cell == lrg_surf_get_cell_size (self->surf))
		return;
	g_clear_object (&self->surf);
	if (n_cells == 0)
		return;
	self->surf = lrg_surf_new (n_cells, cell);
	_lrg_surf_set_shift (self->surf, self->shift[0], self->shift[1]);
	lrg_surf_set_sea (self->surf, self->sea);
	lrg_surf_move_to (self->surf, self->middle[0], self->middle[1]);
	if (self->ground != NULL)
		lrg_surf_set_ground (self->surf, ground_for_surf, self, NULL);
}

void
lrg_ocean_set_ground (LrgOcean       *self,
                      LrgSurfGround   func,
                      gpointer        user_data,
                      GDestroyNotify  destroy)
{
	g_return_if_fail (LRG_IS_OCEAN (self));
	if (self->ground_free != NULL && (self->ground_data != user_data || self->ground_free != destroy))
		self->ground_free (self->ground_data);
	self->ground = func;
	self->ground_data = user_data;
	self->ground_free = destroy;
	if (self->surf != NULL)
		lrg_surf_set_ground (self->surf, func != NULL ? ground_for_surf : NULL, self, NULL);
}

gboolean
_lrg_ocean_has_ground (LrgOcean *self)
{
	return self->ground != NULL;
}

void
lrg_ocean_set_dry_func (LrgOcean        *self,
                        LrgOceanDryFunc  func,
                        gpointer         user_data,
                        GDestroyNotify   destroy)
{
	g_return_if_fail (LRG_IS_OCEAN (self));
	if (self->dry_free != NULL && (self->dry_data != user_data || self->dry_free != destroy))
		self->dry_free (self->dry_data);
	self->dry = func;
	self->dry_data = user_data;
	self->dry_free = destroy;
}

void
lrg_ocean_set_level (LrgOcean *self,
                     gfloat    level)
{
	g_return_if_fail (LRG_IS_OCEAN (self));
	if (!isfinite (level) || level == self->level)
		return;
	self->level = level;
	follow_tide (self);
}

gfloat
lrg_ocean_get_level (LrgOcean *self)
{
	g_return_val_if_fail (LRG_IS_OCEAN (self), 0.0f);
	return lrg_sea_get_level (self->sea);
}

void
lrg_ocean_set_tide (LrgOcean *self,
                    gfloat    range,
                    gfloat    period,
                    gfloat    phase)
{
	g_return_if_fail (LRG_IS_OCEAN (self));
	self->tide_range = isfinite (range) ? CLAMP (range, 0.0f, 1e3f) : 0.0f;
	self->tide_period = isfinite (period) ? MAX (period, 1.0f) : 44714.0;
	self->tide_phase = isfinite (phase) ? fmod (phase, 1.0) : 0.0;
	follow_tide (self);
}

void
lrg_ocean_set_current (LrgOcean *self,
                       gfloat    x,
                       gfloat    z,
                       gfloat    tide_x,
                       gfloat    tide_z)
{
	g_return_if_fail (LRG_IS_OCEAN (self));
	if (!isfinite (x) || !isfinite (z) || !isfinite (tide_x) || !isfinite (tide_z))
		return;
	self->current[0] = CLAMP (x, -20.0f, 20.0f);
	self->current[1] = CLAMP (z, -20.0f, 20.0f);
	self->tide_current[0] = CLAMP (tide_x, -20.0f, 20.0f);
	self->tide_current[1] = CLAMP (tide_z, -20.0f, 20.0f);
	follow_tide (self);
}

void
lrg_ocean_get_current (LrgOcean *self,
                       gfloat   *out)
{
	g_return_if_fail (LRG_IS_OCEAN (self));
	g_return_if_fail (out != NULL);
	out[0] = self->flow[0];
	out[1] = self->flow[1];
}

void
lrg_ocean_move_to (LrgOcean *self,
                   gdouble   x,
                   gdouble   z)
{
	g_return_if_fail (LRG_IS_OCEAN (self));
	if (!(fabs (x) < 1e9) || !(fabs (z) < 1e9))
		return;
	self->middle[0] = x;
	self->middle[1] = z;
	if (self->patch != NULL)
	{
		lrg_sea_patch_move_to (self->patch, x - self->shift[0], z - self->shift[1]);
		if (self->ground != NULL)
			lrg_sea_patch_set_water (self->patch, MAX (lrg_sea_get_level (self->sea) - lrg_ocean_get_ground (self, (gfloat) x, (gfloat) z), 0.3f),
			                         self->liquid->density);
	}
	if (self->surf != NULL)
		lrg_surf_move_to (self->surf, x, z);
}

void
lrg_ocean_advance (LrgOcean *self,
                   gdouble   dt)
{
	guint k;

	g_return_if_fail (LRG_IS_OCEAN (self));
	if (!(dt > 0.0) || !isfinite (dt))
		return;
	self->time += dt;
	self->step = dt;
	self->tide_phase = fmod (self->tide_phase + fmod (dt / self->tide_period, 1.0), 1.0);
	follow_tide (self);
	for (k = 0; k < 2; k++)
		self->shift[k] += dt * self->flow[k];
	lrg_sea_advance (self->sea, dt);
	if (self->ground == NULL && self->patch != NULL)
		lrg_sea_patch_set_water (self->patch, lrg_sea_get_depth (self->sea), self->liquid->density);
	if (self->patch != NULL)
		(void) lrg_sea_patch_advance (self->patch, dt);
	if (self->surf != NULL)
	{
		_lrg_surf_set_shift (self->surf, self->shift[0], self->shift[1]);
		(void) lrg_surf_advance (self->surf, dt);
	}
	move_foam (self);
	self->foam_left = MIN (self->foam_left + dt, 0.25);
	age_foam (self, (gfloat) MIN (dt, 60.0));
	while (self->foam_left > 1.0 / 61.0)
	{
		self->foam_left -= 1.0 / 60.0;
		make_foam (self);
	}
}

gdouble
lrg_ocean_get_time (LrgOcean *self)
{
	g_return_val_if_fail (LRG_IS_OCEAN (self), 0.0);
	return self->time;
}

void
_lrg_ocean_get_shift (LrgOcean *self,
                      gdouble  *out)
{
	out[0] = self->shift[0];
	out[1] = self->shift[1];
}

/* ==========================================================================
 * Light, and what is drawn
 * ========================================================================== */

#define BED_N    (128)
#define BED_CELL (8.0f)       /* m: half a kilometre to each side */

void
lrg_ocean_set_murk (LrgOcean *self,
                    gfloat    algae,
                    gfloat    sediment)
{
	g_return_if_fail (LRG_IS_OCEAN (self));
	self->algae = isfinite (algae) ? CLAMP (algae, 0.0f, 500.0f) : 0.1f;
	self->sediment = isfinite (sediment) ? CLAMP (sediment, 0.0f, 1e5f) : 0.0f;
}

void
lrg_ocean_get_optics (LrgOcean *self,
                      gfloat   *out_absorb,
                      gfloat   *out_scatter,
                      gfloat   *out_fade)
{
	/* 650, 550 and 450 nm.  Water: Pope and Fry 1997, and Morel 1974 for what it
	 * scatters.  Algae: 0.06 A C^0.65 (Morel 1991) with A after Prieur and
	 * Sathyendranath 1981, yellow matter that goes with them a fifth of all at
	 * 440 nm; they scatter 0.3 C^0.62 at 550 nm (Gordon and Morel 1983).  Sand and
	 * mud: about 0.5 m2 of cross section a gram, a tenth of it black, more so for
	 * blue (Babin and others 2003). */
	static const gfloat water[3] = { 0.340f, 0.0565f, 0.00922f };
	static const gfloat clear[3] = { 0.0010f, 0.0019f, 0.0045f };
	static const gfloat green[3] = { 0.45f, 0.36f, 0.95f };
	static const gfloat yellow[3] = { 0.02f, 0.10f, 0.40f };
	static const gfloat mud[3] = { 0.008f, 0.02f, 0.045f };
	static const gfloat wave[3] = { 650.0f, 550.0f, 450.0f };
	const gboolean      sea = LRG_IS_OCEAN (self) && self->liquid->density > 990.0f && self->liquid->density < 1100.0f && self->liquid->absorption[0] < 2.0f;
	guint               k;

	g_return_if_fail (LRG_IS_OCEAN (self));
	for (k = 0; k < 3; k++)
	{
		const gfloat pigment = 0.06f * powf (self->algae, 0.65f);
		const gfloat a = (sea ? water[k] : self->liquid->absorption[k]) + pigment * (green[k] + yellow[k] * 0.5f) + mud[k] * self->sediment;
		const gfloat b = clear[k] + (0.30f * powf (self->algae, 0.62f) + 0.5f * self->sediment) * 550.0f / wave[k];

		if (out_absorb != NULL)
			out_absorb[k] = a;
		if (out_scatter != NULL)
			out_scatter[k] = b;
		if (out_fade != NULL)
			out_fade[k] = sqrtf (a * a + 0.256f * a * b);
	}
}

gfloat
lrg_ocean_get_sight (LrgOcean *self)
{
	gfloat a[3], b[3];

	g_return_val_if_fail (LRG_IS_OCEAN (self), 0.0f);
	lrg_ocean_get_optics (self, a, b, NULL);
	/* 4.8 lengths of the beam at 532 nm */
	return 4.8f / (a[1] + b[1]);
}

void
_lrg_ocean_set_lens (LrgOcean *self,
                     gfloat    lens)
{
	self->lens = lens;
}

/* The ground around the camera, a row a frame and at first all of it.  Where the
 * camera goes the map goes too, sixteen places at a time: what is new in it is
 * half a kilometre away and may be read a second later. */
static void
read_bed (LrgOcean     *self,
          const gfloat *eye)
{
	const gint64 to[2] = { (gint64) floor (eye[0] / BED_CELL / 16.0 + 0.5) * 16 - BED_N / 2, (gint64) floor (eye[2] / BED_CELL / 16.0 + 0.5) * 16 - BED_N / 2 };
	guint        rows = 1;
	guint        x;

	if (self->bed == NULL || ABS (to[0] - self->bed_corner[0]) >= BED_N / 2 || ABS (to[1] - self->bed_corner[1]) >= BED_N / 2)
	{
		if (self->bed == NULL)
			self->bed = g_new0 (gfloat, BED_N * BED_N);
		rows = BED_N;
	}
	else if (to[0] != self->bed_corner[0] || to[1] != self->bed_corner[1])
	{
		const gint64       by[2] = { to[0] - self->bed_corner[0], to[1] - self->bed_corner[1] };
		g_autofree gfloat *old = g_memdup2 (self->bed, BED_N * BED_N * sizeof (gfloat));
		gint64             i, j;

		for (j = 0; j < BED_N; j++)
			for (i = 0; i < BED_N; i++)
				self->bed[j * BED_N + i] = old[CLAMP (j + by[1], 0, BED_N - 1) * BED_N + CLAMP (i + by[0], 0, BED_N - 1)];
		self->bed_serial++;
		/* the new ones first */
		if (by[1] != 0)
			self->bed_row = by[1] > 0 ? (guint) (BED_N - by[1]) : 0u;
	}
	self->bed_corner[0] = to[0];
	self->bed_corner[1] = to[1];
	while (rows-- > 0)
	{
		gfloat  *row = self->bed + self->bed_row * BED_N;
		gboolean other = FALSE;

		for (x = 0; x < BED_N; x++)
		{
			const gfloat y = lrg_ocean_get_ground (self, (gfloat) (self->bed_corner[0] + x) * BED_CELL, (gfloat) (self->bed_corner[1] + self->bed_row) * BED_CELL);

			other = other || y != row[x];
			row[x] = y;
		}
		if (other)
			self->bed_serial++;
		self->bed_row = (self->bed_row + 1) % BED_N;
	}
}

void
lrg_ocean_update_surface (LrgOcean        *self,
                          LrgWaterSurface *surface,
                          const gfloat    *eye,
                          gfloat           quality)
{
	g_autofree WaterSeaInput *in = NULL;
	gfloat                    waves;
	gfloat                    all;
	gfloat                    x, z;
	guint                     k;

	g_return_if_fail (LRG_IS_OCEAN (self));
	g_return_if_fail (LRG_IS_WATER_SURFACE (surface));
	g_return_if_fail (eye != NULL);
	if (!isfinite (eye[0]) || !isfinite (eye[1]) || !isfinite (eye[2]) || fabsf (eye[0]) > 1e8f || fabsf (eye[2]) > 1e8f)
		return;
	quality = isfinite (quality) ? CLAMP (quality, 0.0f, 1.0f) : 0.5f;
	in = g_new0 (WaterSeaInput, 1);
	in->origin[0] = floor (eye[0] / 64.0 + 0.5) * 64.0;
	in->origin[1] = floor (eye[2] / 64.0 + 0.5) * 64.0;
	in->n_waves = _lrg_sea_upload (self->sea, in->origin[0] - self->shift[0], in->origin[1] - self->shift[1], in->a, in->b);
	in->level = lrg_sea_get_level (self->sea);
	in->lift = _lrg_sea_get_lift (self->sea);
	in->significant = lrg_sea_get_significant_height (self->sea);
	in->breaks = _lrg_sea_get_breaks (self->sea);
	lrg_sea_get_wind (self->sea, &x, &z);
	in->wind = hypotf (x, z);
	/* what the waves lack of the slope that wind gives to a sea; a texel of the
	 * ripples has a mean square slope of about 0.06 */
	all = lrg_sea_get_mean_square_slope (self->sea, &waves);
	in->ripples = CLAMP (sqrtf (MAX (all - waves, 0.0015f) / 0.12f), 0.05f, 0.9f);
	if (self->patch != NULL && !lrg_sea_patch_is_calm (self->patch))
	{
		gdouble corner[2];

		lrg_sea_patch_get_corner (self->patch, &corner[0], &corner[1]);
		in->near.data = lrg_sea_patch_get_heights (self->patch, NULL);
		in->near.n = lrg_sea_patch_get_n_cells (self->patch);
		in->near.cell = lrg_sea_patch_get_cell_size (self->patch);
		in->near.corner[0] = corner[0] + self->shift[0];
		in->near.corner[1] = corner[1] + self->shift[1];
		in->near.serial = _lrg_sea_patch_get_serial (self->patch);
	}
	if (self->patch != NULL)
	{
		gdouble hulls[8][6];
		guint   i;

		in->n_hulls = _lrg_sea_patch_get_outlines (self->patch, hulls, 8);
		for (i = 0; i < in->n_hulls; i++)
		{
			gfloat move[3];

			_lrg_sea_move (self->sea, hulls[i][0], hulls[i][1], move);
			in->hulls[i * 4] = (gfloat) (hulls[i][0] + move[0] + self->shift[0] - in->origin[0]);
			in->hulls[i * 4 + 1] = (gfloat) (hulls[i][1] + move[2] + self->shift[1] - in->origin[1]);
			/* the seam lies inside the hull */
			in->hulls[i * 4 + 2] = (gfloat) (0.93 * hulls[i][2]);
			in->hulls[i * 4 + 3] = (gfloat) (0.93 * hulls[i][3]);
			in->hull_way[i * 4] = (gfloat) hulls[i][4];
			in->hull_way[i * 4 + 1] = (gfloat) hulls[i][5];
		}
	}
	in->foam.data = _lrg_ocean_get_foam_map (self, in->foam.corner, &in->foam.serial);
	in->foam.n = FOAM_N;
	in->foam.cell = FOAM_CELL;
	if (self->surf != NULL && lrg_surf_is_near (self->surf))
	{
		const guint n = lrg_surf_get_n_cells (self->surf);

		if (self->shallows_n != n)
		{
			self->shallows = g_renew (gfloat, self->shallows, (gsize) n * n * 4);
			self->shallows_n = n;
		}
		_lrg_surf_write (self->surf, self->shallows);
		in->surf.data = self->shallows;
		in->surf.n = n;
		in->surf.cell = lrg_surf_get_cell_size (self->surf);
		in->surf.serial = _lrg_surf_get_serial (self->surf);
		lrg_surf_get_corner (self->surf, &in->surf.corner[0], &in->surf.corner[1]);
	}
	if (self->ground != NULL)
	{
		read_bed (self, eye);
		in->has_ground = TRUE;
		in->ground.data = self->bed;
		in->ground.n = BED_N;
		in->ground.cell = BED_CELL;
		in->ground.serial = self->bed_serial;
		for (k = 0; k < 2; k++)
			in->ground.corner[k] = (gdouble) self->bed_corner[k] * BED_CELL;
	}
	lrg_ocean_get_optics (self, in->absorb, in->scatter, NULL);
	in->refraction = CLAMP (self->liquid->refraction, 1.01f, 3.0f);
	in->radius = 6000.0f;
	in->cell = 0.5f - 0.3f * quality;
	in->caustics = 1.0f;
	in->lens = self->lens;
	in->time = self->time;
	/* as far to each side as a face is wide */
	in->eye[0] = eye[0];
	in->eye[1] = eye[2];
	in->eye_plane[0] = (lrg_ocean_get_height (self, eye[0] + 0.25f, eye[2]) - lrg_ocean_get_height (self, eye[0] - 0.25f, eye[2])) / 0.5f;
	in->eye_plane[1] = (lrg_ocean_get_height (self, eye[0], eye[2] + 0.25f) - lrg_ocean_get_height (self, eye[0], eye[2] - 0.25f)) / 0.5f;
	in->eye_plane[2] = lrg_ocean_get_height (self, eye[0], eye[2]);
	_lrg_water_surface_set_sea (surface, in);
}

/* ==========================================================================
 * Saving
 * ========================================================================== */

gchar *
_lrg_ocean_to_text (LrgOcean *self)
{
	const gdouble     all[4] = { self->time, self->tide_phase, self->shift[0], self->shift[1] };
	g_autofree gchar *sea = _lrg_sea_to_text (self->sea);
	GString          *text = g_string_new ("ocean1");
	gchar             number[G_ASCII_DTOSTR_BUF_SIZE];
	guint             i;

	for (i = 0; i < 4; i++)
		g_string_append_printf (text, " %s", g_ascii_dtostr (number, sizeof number, all[i]));
	g_string_append_printf (text, "|%s", sea);
	return g_string_free (text, FALSE);
}

gboolean
_lrg_ocean_from_text (LrgOcean    *self,
                      const gchar *text)
{
	g_auto(GStrv) halves = g_strsplit (text, "|", 2);
	g_auto(GStrv) parts = NULL;
	gdouble       all[4];
	guint         i;

	if (g_strv_length (halves) != 2)
		return FALSE;
	parts = g_strsplit (halves[0], " ", -1);
	if (g_strv_length (parts) != 5 || strcmp (parts[0], "ocean1") != 0)
		return FALSE;
	for (i = 0; i < 4; i++)
	{
		all[i] = g_ascii_strtod (parts[i + 1], NULL);
		if (!isfinite (all[i]) || fabs (all[i]) > 1e12)
			return FALSE;
	}
	if (!_lrg_sea_from_text (self->sea, halves[1]))
		return FALSE;
	self->time = all[0];
	self->tide_phase = fmod (all[1], 1.0);
	self->shift[0] = all[2];
	self->shift[1] = all[3];
	follow_tide (self);
	return TRUE;
}
