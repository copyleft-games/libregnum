/* lrg-hull-shape.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The walls of a hull as they are bent: where each of their points has gone, and
 * meshes of them, of their frames and of the cracks in them.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../audio/lrg-audio-dsp-private.h"
#include "../core/lrg-math3d.h"
#include "lrg-hull-component-private.h"

#define TAU     (2.0f * (gfloat) G_PI)
#define DIMPLES 14.0f              /* round a tube, of the skin between frames */
#define PETALS  5u
#define FRAME   56u                /* corners of a frame round about */
#define MOST_FRAMES 256u           /* that are drawn in a tube */

/* ==========================================================================
 * Where the points of a wall go
 * ========================================================================== */

void
_lrg_hull_bend_init (HullBend       *self,
                     const HullPart *part,
                     gfloat          scale,
                     gboolean        half)
{
	const LrgHullWall *w = &part->wall;
	gdouble            radius = 0.0;
	gdouble            length = 0.0;

	memset (self, 0, sizeof *self);
	self->wall = *w;
	self->half = half;
	self->bays = w->shape == LRG_HULL_CYLINDER && w->spacing > 0.0 ? (gfloat) CLAMP (floor (w->width / w->spacing + 0.5), 1.0, 1e6) : 1.0f;
	self->framed = self->bays > 1.0f && w->rib_height > 0.0 && w->rib_thickness > 0.0;
	self->fold = (gfloat) part->fold.x;
	self->lobes = part->strength.lobes;
	self->turned = (gfloat) part->cracks[2].way;
	self->torn = part->broken && !(part->fold.x > 0.0);
	self->dent = (gfloat) (part->pressure < 0.0 ? -part->dent : part->dent);
	if (!part->broken && part->open <= 0.0)
	{
		self->in = scale * (gfloat) lrg_hull_wall_get_deflection (w, part->pressure);
		(void) lrg_hull_wall_get_squeeze (w, part->pressure, &radius, &length);
		self->ring = scale * (gfloat) radius;
		self->shorter = scale * (gfloat) length;
		if (w->shape == LRG_HULL_CYLINDER)
		{
			const gdouble was = w->out_of_round > 0.0 ? w->out_of_round : 0.005 * w->radius / MAX (w->quality, 0.1);

			self->oval = (gfloat) (was + scale * MAX (part->oval - was, 0.0));
		}
	}
	if (part->driven > 0.0)
	{
		const gfloat *m = part->matrix;
		guint         k;

		for (k = 0; k < 3; k++)
			self->shift[k] = (gfloat) part->driven
			                 * (part->drive_way[0] * m[4 * k] + part->drive_way[1] * m[4 * k + 1] + part->drive_way[2] * m[4 * k + 2]);
	}
}

/* A number that says whether it looks different: metres. */
gfloat
_lrg_hull_bend_measure (const HullBend *self)
{
	return fabsf (self->in) + fabsf (self->dent) + self->oval + self->shorter + self->fold * (gfloat) self->wall.radius
	       + fabsf (self->shift[0]) + fabsf (self->shift[1]) + fabsf (self->shift[2]) + (self->torn ? 1.0f : 0.0f);
}

/* How far a tube that falls in has gone at a place, over its radius: valleys that
 * meet in the middle and ridges that stand out a little, held by its ends until
 * they tear. */
static gfloat
fold_at (const HullBend *self,
         gfloat          u,
         gfloat          turn)
{
	const gfloat x = self->fold;
	const gfloat hold = powf (MAX (sinf ((gfloat) G_PI * u), 0.0f), 0.45f);
	const gfloat freed = CLAMP ((x - 0.45f) / 0.35f, 0.0f, 1.0f);
	const gfloat along = hold + freed * (0.92f - 0.25f * fabsf (2.0f * u - 1.0f)) * (1.0f - hold);
	gfloat       valley;
	gfloat       crumple;

	if (self->lobes == 0)
		return x;
	valley = 0.5f + 0.5f * cosf ((gfloat) self->lobes * turn + self->turned);
	/* the ridges get sharp */
	valley = powf (valley, 1.0f - 0.45f * x);
	crumple = 0.05f * x * (sinf (11.0f * turn + 23.0f * u + self->turned) + 0.6f * sinf (19.0f * turn - 41.0f * u));
	return along * (x * (1.13f * valley - 0.13f) + crumple);
}

/* Metres that a point has gone, in the space of the wall. */
void
_lrg_hull_bend_at (const HullBend *self,
                   gfloat          u,
                   gfloat          v,
                   gfloat         *out)
{
	const LrgHullWall *w = &self->wall;
	const gfloat       turn = TAU * v;

	out[0] = out[1] = out[2] = 0.0f;
	switch (w->shape)
	{
	case LRG_HULL_PLATE:
		{
			const gfloat bulge = sinf ((gfloat) G_PI * u) * sinf ((gfloat) G_PI * v);

			out[2] = (self->in + self->dent) * bulge * bulge;
		}
		break;
	case LRG_HULL_DISC:
		{
			/* a ball's part when it is welded in; @u is the share of the area */
			const gfloat bulge = 1.0f - u;

			out[2] = (self->in + self->dent) * (w->clamped ? bulge * bulge : bulge);
		}
		break;
	case LRG_HULL_CYLINDER:
		{
			const gfloat place = self->bays * u;
			const gfloat bay = sinf ((gfloat) G_PI * place);
			const gfloat belly = bay * bay;
			const gfloat dimple = 0.5f + 0.5f * cosf (DIMPLES * turn + (gfloat) G_PI * floorf (MIN (place, self->bays - 0.001f)));
			const gfloat ends = sinf ((gfloat) G_PI * u);
			gfloat       in = self->ring + (self->in - self->ring) * belly + self->dent * belly * dimple * dimple
			                  + self->oval * cosf (2.0f * turn + self->turned) * MIN (3.0f * ends, 1.0f);

			if (self->fold > 0.0f)
				in = MIN (in + (gfloat) w->radius * fold_at (self, u, turn), 0.985f * (gfloat) w->radius);
			out[0] = -in * cosf (turn);
			out[2] = -in * sinf (turn);
			out[1] = -(u - 0.5f) * (self->shorter + 0.35f * self->fold * self->fold * (gfloat) w->width);
		}
		break;
	default:
		{
			const gfloat z = 2.0f * u - 1.0f;
			const gfloat ring = sqrtf (MAX (1.0f - z * z, 0.0f));
			gfloat       in = self->in;

			if (self->fold > 0.0f)
				in += (gfloat) w->radius * self->fold * (0.8f * powf (0.5f + 0.5f * (ring * cosf (turn) * 0.6f + 0.8f * z), 3.0f) + 0.15f);
			else
				in += self->dent * powf (0.5f + 0.5f * ring * cosf (5.0f * turn), 4.0f);
			out[0] = -in * ring * cosf (turn);
			out[1] = -in * z;
			out[2] = -in * ring * sinf (turn);
		}
		break;
	}
	out[0] += self->shift[0];
	out[1] += self->shift[1];
	out[2] += self->shift[2];
}

/* Where a point of the hull is on a wall: @out_u, @out_v; returns how far it is
 * from it. */
gfloat
_lrg_hull_find_on (const HullPart *part,
                   const gfloat   *at,
                   gfloat         *out_u,
                   gfloat         *out_v)
{
	const LrgHullWall *w = &part->wall;
	const gfloat      *m = part->matrix;
	const gfloat       d[3] = { at[0] - m[12], at[1] - m[13], at[2] - m[14] };
	gfloat             p[3];
	gfloat             r;
	gfloat             out = 0.0f;
	guint              k;

	for (k = 0; k < 3; k++)
		p[k] = m[4 * k] * d[0] + m[4 * k + 1] * d[1] + m[4 * k + 2] * d[2];
	switch (w->shape)
	{
	case LRG_HULL_PLATE:
		*out_u = p[0] / (gfloat) w->width + 0.5f;
		*out_v = p[1] / (gfloat) w->height + 0.5f;
		out = MAX (MAX (fabsf (*out_u - 0.5f) - 0.5f, 0.0f) * (gfloat) w->width, MAX (fabsf (*out_v - 0.5f) - 0.5f, 0.0f) * (gfloat) w->height);
		*out_u = CLAMP (*out_u, 0.0f, 1.0f);
		*out_v = CLAMP (*out_v, 0.0f, 1.0f);
		return hypotf (out, p[2]);
	case LRG_HULL_DISC:
		r = hypotf (p[0], p[1]) / (gfloat) w->radius;
		*out_u = MIN (r * r, 1.0f);
		*out_v = atan2f (p[1], p[0]) / TAU;
		return hypotf (MAX (r - 1.0f, 0.0f) * (gfloat) w->radius, p[2]);
	case LRG_HULL_CYLINDER:
		*out_u = p[1] / (gfloat) w->width + 0.5f;
		out = MAX (fabsf (*out_u - 0.5f) - 0.5f, 0.0f) * (gfloat) w->width;
		*out_u = CLAMP (*out_u, 0.0f, 1.0f);
		*out_v = atan2f (p[2], p[0]) / TAU;
		return hypotf (out, fabsf (hypotf (p[0], p[2]) - (gfloat) w->radius));
	default:
		r = sqrtf (p[0] * p[0] + p[1] * p[1] + p[2] * p[2]);
		*out_u = 0.5f + 0.5f * (r > 1e-6f ? p[1] / r : 0.0f);
		*out_v = atan2f (p[2], p[0]) / TAU;
		/* the half that is not there */
		return part->share < 0.75 && *out_u < 0.49f ? G_MAXFLOAT : fabsf (r - (gfloat) w->radius);
	}
}

/* ==========================================================================
 * Meshes
 * ========================================================================== */

typedef struct
{
	const HullBend *bend;
	LrgMeshData    *mesh;
	guint           axis[3];           /* of the entity: which is the wall's x, y, z */
	gfloat          scale[3];
	gfloat          thick;             /* m that are drawn */
	gfloat        (*wet)[3];           /* points of leaking cracks, in the space of the wall */
	guint           n_wet;
	gfloat          down[3];           /* there as well */
	/* grids that are filled and made into triangles */
	GArray         *positions;
	GArray         *uvs;
	GArray         *colors;
	GArray         *indices;
} Maker;

static void
put_vertex (Maker        *self,
            const gfloat *wall,
            gfloat        s,
            gfloat        t,
            gfloat        shade,
            gboolean      inside)
{
	gfloat p[3];
	gfloat uv[2] = { s, t };
	gfloat color[4] = { shade, shade, shade, 1.0f };
	guint  i;
	guint  k;

	for (k = 0; k < 3; k++)
		p[self->axis[k]] = wall[k] * self->scale[self->axis[k]];
	/* what is wet is darker: round a crack, and where it runs down from it */
	if (inside)
	{
		gfloat wet = 0.0f;

		for (i = 0; i < self->n_wet; i++)
		{
			gfloat d[3];
			gfloat below = 0.0f;
			gfloat aside = 0.0f;

			for (k = 0; k < 3; k++)
			{
				d[k] = wall[k] - self->wet[i][k];
				below += d[k] * self->down[k];
			}
			for (k = 0; k < 3; k++)
			{
				const gfloat off = d[k] - below * self->down[k];

				aside += off * off;
			}
			/* far away: nothing, and nothing to work out */
			if (aside > 0.15f || below < -0.4f)
				continue;
			if (below > 0.0f)
				wet = MAX (wet, exp2f (-aside / (0.02f + 0.03f * below)) * exp2f (-0.4f * below));
			else
				wet = MAX (wet, exp2f (-(aside + below * below) / 0.012f));
		}
		color[0] *= 1.0f - 0.50f * wet;
		color[1] *= 1.0f - 0.44f * wet;
		color[2] *= 1.0f - 0.40f * wet;
	}
	g_array_append_vals (self->positions, p, 3);
	g_array_append_vals (self->uvs, uv, 2);
	g_array_append_vals (self->colors, color, 4);
}

static void
put_grid (Maker    *self,
          guint     first,
          guint     nu,
          guint     nv,
          gboolean  turned)
{
	guint i;
	guint j;

	for (i = 0; i < nu; i++)
		for (j = 0; j < nv; j++)
		{
			const guint32 a = first + i * (nv + 1u) + j;
			const guint32 b = a + nv + 1u;
			const guint32 one[6] = { a, b, b + 1u, a, b + 1u, a + 1u };
			const guint32 two[6] = { a, b + 1u, b, a, a + 1u, b + 1u };

			g_array_append_vals (self->indices, turned ? two : one, 6);
		}
}

/* Rings along a tube: six for each bay, so that a belly between two frames is
 * round. */
static guint
tube_steps (const HullBend *bend)
{
	return (guint) CLAMP (bend->bays * 6.0f, 24.0f, bend->fold > 0.0f ? 48.0f : 96.0f);
}

/* Both sides of the skin of a tube or ball, and its frames. */
static void
make_shell (Maker *self)
{
	const HullBend    *bend = self->bend;
	const LrgHullWall *w = &bend->wall;
	const gboolean     tube = w->shape == LRG_HULL_CYLINDER;
	const gboolean     folding = bend->fold > 0.0f;
	const guint        nu = tube ? tube_steps (bend) : 28u;
	const guint        nv = tube ? (folding ? 80u : 72u) : 48u;
	const gfloat       r = (gfloat) w->radius;
	const gfloat       round = MAX (floorf (TAU * r + 0.5f), 1.0f);     /* metres of texture round about, whole ones */
	guint              side;
	guint              i;
	guint              j;
	guint              k;

	for (side = 0; side < 2; side++)
	{
		const guint  first = self->positions->len / 3u;
		const gfloat off = side == 0 ? 0.5f * self->thick : -0.5f * self->thick;

		for (i = 0; i <= nu; i++)
			for (j = 0; j <= nv; j++)
			{
				const gfloat share = (gfloat) i / (gfloat) nu;
				const gfloat v = (gfloat) j / (gfloat) nv;
				/* rings of a ball at even angles */
				const gfloat down = (bend->half ? 0.5f : 1.0f) * (gfloat) G_PI * share;
				const gfloat u = tube ? share : 0.5f + 0.5f * cosf (down);
				const gfloat c = cosf (TAU * v);
				const gfloat s = sinf (TAU * v);
				gfloat       p[3];
				gfloat       move[3];

				_lrg_hull_bend_at (bend, u, v, move);
				if (tube)
				{
					p[0] = (r + off) * c;
					p[1] = (gfloat) w->width * (u - 0.5f);
					p[2] = (r + off) * s;
				}
				else
				{
					p[0] = (r + off) * sinf (down) * c;
					p[1] = (r + off) * cosf (down);
					p[2] = (r + off) * sinf (down) * s;
				}
				for (k = 0; k < 3; k++)
					p[k] += move[k];
				put_vertex (self, p, v * round, tube ? (gfloat) w->width * u : r * down, 1.0f, side == 1);
			}
		put_grid (self, first, nu, nv, (side == 0) != tube);
	}
	if (!bend->framed || !tube)
		return;
	{
		/* a frame is a T that stands on the skin: its outline, each side of it with
		 * corners of its own */
		const gfloat high = (gfloat) w->rib_height;
		const gfloat web = 0.5f * MAX ((gfloat) w->rib_thickness, 0.004f);
		const gfloat wide = MAX (0.35f * high, 2.0f * web);
		const gfloat flange = MIN (MAX (2.0f * web, 0.006f), 0.3f * high);
		const gfloat outline[8][2] = { { -web, 0.0f }, { -web, high - flange }, { -wide, high - flange }, { -wide, high },
		                               { wide, high }, { wide, high - flange }, { web, high - flange }, { web, 0.0f } };
		const guint  nr = FRAME;
		const guint  n = (guint) bend->bays;
		/* frames that stand closer than anybody can tell apart are not all drawn: a level may
		 * ask for a million */
		const guint  every = (n + MOST_FRAMES - 1u) / MOST_FRAMES;
		guint        b;

		for (b = every; b < n; b += every)
		{
			const gfloat u = (gfloat) b / bend->bays;
			gfloat       moves[FRAME + 1u][3];

			for (j = 0; j <= nr; j++)
				_lrg_hull_bend_at (bend, u, (gfloat) j / (gfloat) nr, moves[j]);
			for (i = 0; i < 7; i++)
			{
				const guint first = self->positions->len / 3u;

				for (k = 0; k < 2; k++)
					for (j = 0; j <= nr; j++)
					{
						const gfloat v = (gfloat) j / (gfloat) nr;
						const gfloat at = r - 0.5f * self->thick - outline[i + k][1];
						gfloat       p[3];

						/* it buckles as a whole with what it stands on */
						/* a frame has no room to go through the middle */
						p[0] = at * cosf (TAU * v) + moves[j][0] * (bend->fold > 0.0f ? at / r : 1.0f);
						p[1] = (gfloat) w->width * (u - 0.5f) + outline[i + k][0] + moves[j][1];
						p[2] = at * sinf (TAU * v) + moves[j][2] * (bend->fold > 0.0f ? at / r : 1.0f);
						put_vertex (self, p, v * round, (gfloat) w->width * u + 0.7f * outline[i + k][0] + outline[i + k][1], 0.92f, TRUE);
					}
				put_grid (self, first, 1, nr, TRUE);
			}
		}
	}
}

/* Where the rim of a flat wall is in a direction. */
static gfloat
rim_of (const LrgHullWall *w,
        gfloat             turn)
{
	if (w->shape == LRG_HULL_DISC)
		return (gfloat) w->radius;
	return 1.0f / MAX (fabsf (cosf (turn)) / (0.5f * (gfloat) w->width), fabsf (sinf (turn)) / (0.5f * (gfloat) w->height));
}

/* A flat wall that has torn from its middle: pieces that are bent away from the
 * water and hang at the rim. */
static void
make_petals (Maker *self)
{
	const LrgHullWall *w = &self->bend->wall;
	const gfloat       sign = self->bend->dent < 0.0f ? -1.0f : 1.0f;
	guint              piece;
	guint              side;
	guint              i;
	guint              j;

	for (piece = 0; piece < PETALS; piece++)
		for (side = 0; side < 2; side++)
		{
			const guint  first = self->positions->len / 3u;
			const gfloat bent = (1.1f + 0.5f * sinf (2.0f * (gfloat) piece + self->bend->turned)) / (w->shape == LRG_HULL_DISC ? (gfloat) w->radius
			                    : 0.5f * (gfloat) MIN (w->width, w->height));

			for (i = 0; i <= 12; i++)
				for (j = 0; j <= 12; j++)
				{
					const gfloat turn = TAU * ((gfloat) piece + 0.02f + 0.96f * (gfloat) j / 12.0f) / (gfloat) PETALS + self->bend->turned;
					const gfloat rim = rim_of (w, turn);
					const gfloat ragged = 0.94f + 0.06f * sinf (9.0f * turn + (gfloat) i);
					const gfloat way = rim * ragged * (gfloat) i / 12.0f;
					const gfloat in = rim - sinf (bent * way) / bent;
					gfloat       p[3];

					p[0] = in * cosf (turn);
					p[1] = in * sinf (turn);
					p[2] = sign * (1.0f - cosf (bent * way)) / bent + (side == 0 ? 0.5f : -0.5f) * self->thick;
					put_vertex (self, p, (rim - way) * cosf (turn), (rim - way) * sinf (turn), 0.9f, FALSE);
				}
			put_grid (self, first, 12, 12, side == 0);
		}
}

static void
make_flat (Maker *self)
{
	const HullBend    *bend = self->bend;
	const LrgHullWall *w = &bend->wall;
	const gboolean     disc = w->shape == LRG_HULL_DISC;
	const guint        nu = disc ? 24u : 40u;
	const guint        nv = disc ? 64u : 40u;
	guint              side;
	guint              i;
	guint              j;
	guint              k;

	if (bend->torn)
	{
		make_petals (self);
		return;
	}
	for (side = 0; side < 3; side++)
	{
		const guint first = self->positions->len / 3u;
		/* the rim, a band round about */
		const guint n = side < 2 ? nu : 1u;
		const guint across = side < 2 ? nv : disc ? nv : 4u * nv;

		for (i = 0; i <= n; i++)
			for (j = 0; j <= across; j++)
			{
				gfloat off = side == 0 ? 0.5f : -0.5f;
				gfloat u = (gfloat) i / (gfloat) n;
				gfloat v = (gfloat) j / (gfloat) across;
				gfloat p[3];
				gfloat move[3];

				if (side == 2)
				{
					off = i == 0 ? 0.5f : -0.5f;
					u = 1.0f;
					if (!disc)
					{
						const gfloat where = 4.0f * v;
						const guint  edge = MIN ((guint) where, 3u);
						const gfloat along = where - (gfloat) edge;

						u = edge == 0 ? along : edge == 1 ? 1.0f : edge == 2 ? 1.0f - along : 0.0f;
						v = edge == 0 ? 0.0f : edge == 1 ? along : edge == 2 ? 1.0f : 1.0f - along;
					}
				}
				if (disc)
				{
					const gfloat r = u * (gfloat) w->radius;

					p[0] = r * cosf (TAU * v);
					p[1] = r * sinf (TAU * v);
					_lrg_hull_bend_at (bend, u * u, v, move);
				}
				else
				{
					p[0] = (gfloat) w->width * (u - 0.5f);
					p[1] = (gfloat) w->height * (v - 0.5f);
					_lrg_hull_bend_at (bend, u, v, move);
				}
				p[2] = off * self->thick;
				for (k = 0; k < 3; k++)
					p[k] += move[k];
				put_vertex (self, p, p[0], p[1], 1.0f, side < 2);
			}
		put_grid (self, first, n, across, side == 0 ? FALSE : side == 1 ? TRUE : FALSE);
	}
}

/* Normals of what has shared corners, by area; seams of tubes are closed, for the
 * first and last corner of a ring are the same place. */
static gfloat *
make_normals (const gfloat  *p,
              guint          n,
              const guint32 *index,
              guint          n_index)
{
	gfloat *out = g_new0 (gfloat, 3u * n);
	guint   i;
	guint   k;

	for (i = 0; i + 2u < n_index; i += 3u)
	{
		const gfloat *a = p + 3u * index[i];
		const gfloat *b = p + 3u * index[i + 1u];
		const gfloat *c = p + 3u * index[i + 2u];
		const gfloat  e[3] = { b[0] - a[0], b[1] - a[1], b[2] - a[2] };
		const gfloat  f[3] = { c[0] - a[0], c[1] - a[1], c[2] - a[2] };
		const gfloat  g[3] = { e[1] * f[2] - e[2] * f[1], e[2] * f[0] - e[0] * f[2], e[0] * f[1] - e[1] * f[0] };

		for (k = 0; k < 3; k++)
		{
			out[3u * index[i] + k] += g[k];
			out[3u * index[i + 1u] + k] += g[k];
			out[3u * index[i + 2u] + k] += g[k];
		}
	}
	return out;
}

void
_lrg_hull_smooth (LrgMeshData *mesh)
{
	gsize              n_floats;
	gsize              n_indices;
	const gfloat      *p = lrg_mesh_data_get_positions (mesh, &n_floats);
	const guint32     *index = lrg_mesh_data_get_indices (mesh, &n_indices);
	g_autofree gfloat *normals = NULL;
	guint              i;

	if (p == NULL || index == NULL || n_floats < 9)
		return;
	normals = make_normals (p, (guint) (n_floats / 3u), index, (guint) n_indices);
	for (i = 0; i + 2u < n_floats; i += 3u)
	{
		gfloat      *g = normals + i;
		const gfloat length = sqrtf (g[0] * g[0] + g[1] * g[1] + g[2] * g[2]);

		g[0] = length > 1e-20f ? g[0] / length : 0.0f;
		g[1] = length > 1e-20f ? g[1] / length : 1.0f;
		g[2] = length > 1e-20f ? g[2] / length : 0.0f;
	}
	(void) lrg_mesh_data_set_normals (mesh, normals, n_floats);
}

static void
close_seam (gfloat *normals,
            guint   first,
            guint   nu,
            guint   nv)
{
	guint i;
	guint k;

	for (i = 0; i <= nu; i++)
	{
		gfloat *a = normals + 3u * (first + i * (nv + 1u));
		gfloat *b = a + 3u * nv;

		for (k = 0; k < 3; k++)
			a[k] = b[k] = a[k] + b[k];
	}
}

LrgMeshData *
_lrg_hull_bend_make_mesh (const HullBend *self,
                          const HullPart *part,
                          const guint    *axis,
                          const gfloat   *scale,
                          gfloat          thick,
                          const gfloat   *down)
{
	LrgMeshData       *out = lrg_mesh_data_new ();
	g_autofree gfloat *normals = NULL;
	gfloat             wet[HULL_CRACKS * 9u][3];
	Maker              maker;
	guint              n;
	guint              i;
	guint              k;

	memset (&maker, 0, sizeof maker);
	maker.bend = self;
	maker.thick = thick;
	maker.wet = wet;
	memcpy (maker.axis, axis, sizeof maker.axis);
	memcpy (maker.scale, scale, sizeof maker.scale);
	maker.positions = g_array_sized_new (FALSE, FALSE, sizeof (gfloat), 60000);
	maker.uvs = g_array_sized_new (FALSE, FALSE, sizeof (gfloat), 40000);
	maker.colors = g_array_sized_new (FALSE, FALSE, sizeof (gfloat), 80000);
	maker.indices = g_array_sized_new (FALSE, FALSE, sizeof (guint32), 100000);
	for (k = 0; k < 3; k++)
		maker.down[k] = part->matrix[4 * k] * down[0] + part->matrix[4 * k + 1] * down[1] + part->matrix[4 * k + 2] * down[2];
	for (i = 0; i < HULL_CRACKS && !part->broken; i++)
	{
		const HullCrack *crack = &part->cracks[i];
		const gdouble    length = _lrg_hull_crack_length (crack);
		guint            j;

		if (!(length > 0.0) || !_lrg_hull_crack_leaks (part, crack))
			continue;
		for (j = 0; j < 9; j++)
		{
			gfloat at[3];

			_lrg_hull_crack_at (part, crack, -crack->reach[0] + length * j / 8.0, at);
			for (k = 0; k < 3; k++)
				at[k] -= part->matrix[12 + k];
			for (k = 0; k < 3; k++)
				wet[maker.n_wet][k] = part->matrix[4 * k] * at[0] + part->matrix[4 * k + 1] * at[1] + part->matrix[4 * k + 2] * at[2];
			maker.n_wet++;
		}
	}
	if (self->wall.shape == LRG_HULL_CYLINDER || self->wall.shape == LRG_HULL_SPHERE)
		make_shell (&maker);
	else
		make_flat (&maker);
	n = maker.positions->len / 3u;
	normals = make_normals ((const gfloat *) (gpointer) maker.positions->data, n, (const guint32 *) (gpointer) maker.indices->data, maker.indices->len);
	/* the grids begin one after the other */
	if (self->wall.shape == LRG_HULL_CYLINDER || self->wall.shape == LRG_HULL_SPHERE)
	{
		const gboolean tube = self->wall.shape == LRG_HULL_CYLINDER;
		const guint    nu = tube ? tube_steps (self) : 28u;
		const guint    nv = tube ? (self->fold > 0.0f ? 80u : 72u) : 48u;
		guint          at;

		close_seam (normals, 0, nu, nv);
		close_seam (normals, (nu + 1u) * (nv + 1u), nu, nv);
		for (at = 2u * (nu + 1u) * (nv + 1u); at < n; at += 2u * (FRAME + 1u))
			close_seam (normals, at, 1, FRAME);
	}
	for (i = 0; i < n; i++)
	{
		gfloat      *g = normals + 3u * i;
		const gfloat length = sqrtf (g[0] * g[0] + g[1] * g[1] + g[2] * g[2]);

		for (k = 0; k < 3; k++)
			g[k] = length > 1e-20f ? g[k] / length : (k == 1 ? 1.0f : 0.0f);
	}
	(void) lrg_mesh_data_set_positions (out, (const gfloat *) (gpointer) maker.positions->data, maker.positions->len);
	(void) lrg_mesh_data_set_indices (out, (const guint32 *) (gpointer) maker.indices->data, maker.indices->len);
	(void) lrg_mesh_data_set_normals (out, normals, 3u * n);
	(void) lrg_mesh_data_set_uvs (out, (const gfloat *) (gpointer) maker.uvs->data, maker.uvs->len);
	(void) lrg_mesh_data_set_colors (out, (const gfloat *) (gpointer) maker.colors->data, maker.colors->len);
	g_array_unref (maker.positions);
	g_array_unref (maker.uvs);
	g_array_unref (maker.colors);
	g_array_unref (maker.indices);
	return out;
}

/* ==========================================================================
 * Cracks
 * ========================================================================== */

/* All cracks of a hull, in its space, as bands on both sides of its walls: the dark
 * gap, torn bright steel beside it. */
LrgMeshData *
_lrg_hull_make_cracks_mesh (LrgHull *self,
                            gfloat   scale)
{
	static const gfloat colors[4][3] = { { 0.55f, 0.56f, 0.55f }, { 0.004f, 0.005f, 0.006f }, { 0.004f, 0.005f, 0.006f }, { 0.50f, 0.51f, 0.50f } };
	LrgMeshData        *out = lrg_mesh_data_new ();
	g_autoptr(GArray)   tints = g_array_new (FALSE, FALSE, sizeof (gfloat));
	guint               i;

	for (i = 0; i < self->parts->len; i++)
	{
		const HullPart *part = g_ptr_array_index (self->parts, i);
		HullBend        bend;
		guint           c;

		if (part->broken)
			continue;
		_lrg_hull_bend_init (&bend, part, scale, part->share < 0.75);
		for (c = 0; c < HULL_CRACKS; c++)
		{
			const HullCrack *crack = &part->cracks[c];
			const gdouble    length = _lrg_hull_crack_length (crack);
			const gdouble    gap = _lrg_hull_crack_gap (part, crack);
			const guint      n = (guint) CLAMP (length / 0.012, 3.0, 160.0);
			const gboolean   brittle = part->wall.material.stretch <= 0.0;
			gfloat           before[3] = { 0.0f, 0.0f, 0.0f };
			guint            side;
			guint            j;
			guint            k;
			guint            l;

			if (!(length > 0.0))
				continue;
			for (side = 0; side < 2; side++)
				for (j = 0; j <= n; j++)
				{
					const gdouble s = -crack->reach[0] + length * j / n;
					const gdouble x = 2.0 * j / n - 1.0;
					/* as wide as it gapes, and as a hair where that is less */
					const gfloat  half = (gfloat) MAX (0.5 * gap * sqrt (MAX (1.0 - x * x, 0.0)), 0.0007 * (1.0 - x * x) + 0.0001);
					const gfloat  edge = brittle ? 0.0004f : (0.0022f + 0.0012f * sinf (113.0f * (gfloat) s)) * (gfloat) (1.0 - 0.8 * x * x);
					gdouble       u[2];
					gdouble       v[2];
					gfloat        at[2][3];
					gfloat        way[3];
					gfloat        in[3];
					gfloat        across[3];
					gfloat        size = 0.0f;
					guint         first = 0;

					for (k = 0; k < 2; k++)
					{
						gfloat move[3];
						gfloat turned[3];

						_lrg_hull_crack_uv (part, crack, s + (k == 0 ? 0.0 : 0.004), &u[k], &v[k]);
						_lrg_hull_point_on (part, u[k], v[k], at[k]);
						_lrg_hull_bend_at (&bend, (gfloat) u[k], (gfloat) v[k], move);
						for (l = 0; l < 3; l++)
							turned[l] = part->matrix[l] * move[0] + part->matrix[4 + l] * move[1] + part->matrix[8 + l] * move[2];
						for (l = 0; l < 3; l++)
							at[k][l] += turned[l];
					}
					_lrg_hull_way_in (part, at[0], in);
					for (l = 0; l < 3; l++)
						way[l] = at[1][l] - at[0][l];
					across[0] = way[1] * in[2] - way[2] * in[1];
					across[1] = way[2] * in[0] - way[0] * in[2];
					across[2] = way[0] * in[1] - way[1] * in[0];
					size = sqrtf (across[0] * across[0] + across[1] * across[1] + across[2] * across[2]);
					for (l = 0; l < 3; l++)
					{
						across[l] = size > 1e-9f ? across[l] / size : before[l];
						before[l] = across[l];
					}
					for (k = 0; k < 4; k++)
					{
						const gfloat aside = k == 0 ? -half - edge : k == 1 ? -half : k == 2 ? half : half + edge;
						/* off the wall by half of what is drawn of it */
						const gfloat off = (side == 0 ? 1.0f : -1.0f) * ((gfloat) MAX (0.5 * part->wall.thickness, 0.003) + (k == 1 || k == 2 ? 0.0016f : 0.0010f));
						const gfloat p[3] = { at[0][0] + aside * across[0] + off * in[0], at[0][1] + aside * across[1] + off * in[1],
						                      at[0][2] + aside * across[2] + off * in[2] };
						const gfloat tint[4] = { colors[k][0], colors[k][1], colors[k][2], 1.0f };
						const guint  vertex = lrg_mesh_data_add_vertex (out, p[0], p[1], p[2]);

						g_array_append_vals (tints, tint, 4);
						if (k == 0)
							first = vertex;
					}
					for (k = 0; k < 3 && j > 0; k++)
						lrg_mesh_data_add_quad (out, first + k, first + k + 1u, first + k - 3u, first + k - 4u);
				}
		}
	}
	if (tints->len > 0)
		(void) lrg_mesh_data_set_colors (out, (const gfloat *) (gpointer) tints->data, tints->len);
	return out;
}
