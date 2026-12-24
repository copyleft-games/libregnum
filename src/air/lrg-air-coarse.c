/* lrg-air-coarse.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The coarser levels of LrgAirGrid.  A brick is worked out in a window two
 * coarse cells wider than itself: a cell can give the part a wall cuts off to
 * a neighbour, and which neighbour takes it depends on that one's own parts.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-air-grid-private.h"

#define PAD       2                                /* coarse cells around the brick */
#define MAX_P     (AIR_L1 + 2 * PAD)               /* coarse cells along the window */
#define MAX_C     (2 * MAX_P)                      /* finer cells */
#define NOBODY    (-1)

/* The finer cells of the window. */
typedef struct
{
	gfloat volume[MAX_C * MAX_C * MAX_C];
	gfloat face[3][MAX_C * MAX_C * MAX_C];
	gfloat wall[MAX_C * MAX_C * MAX_C];
	guint8 mat[2][MAX_C * MAX_C * MAX_C];
	gfloat share[MAX_C * MAX_C * MAX_C];
	/* what each belongs to */
	gint   owner[MAX_C * MAX_C * MAX_C];
	guint8 part[MAX_C * MAX_C * MAX_C];            /* number inside its coarse cell */
	guint8 main[MAX_P * MAX_P * MAX_P];            /* the part that stays */
} Window;

typedef struct
{
	gfloat volume;
	gfloat face[3];
	gfloat wall[2];
	gfloat lost;                                   /* walls of a third material */
	guint8 mat[2];
} Sum;

static void
add_wall (Sum    *sum,
          guint8  mat,
          gfloat  area)
{
	guint k;

	if (area <= 0.0f)
		return;
	for (k = 0; k < 2; k++)
		if (sum->mat[k] == mat || sum->mat[k] == 0)
		{
			sum->mat[k] = mat;
			sum->wall[k] += area;
			return;
		}
	/* the two largest are kept by name, the area of all */
	k = sum->wall[0] < sum->wall[1] ? 0u : 1u;
	if (area > sum->wall[k])
	{
		sum->lost += sum->wall[k];
		sum->wall[k] = area;
		sum->mat[k] = mat;
	}
	else
		sum->lost += area;
}

static guint16
to_unit (gfloat value)
{
	return (guint16) CLAMP (value * AIR_UNIT + 0.5f, 0.0f, 65535.0f);
}

/* Fills the window from the points of level 0. */
static void
fill_from_points (Window               *w,
                  const LrgAirSnapshot *snap,
                  const gint           *first,
                  gint                  size)
{
	gsize          total = (gsize) size * (gsize) size * (gsize) size;
	const gint     stride[3] = { 1, size, size * size };
	g_autofree gfloat *extent = g_new0 (gfloat, total * 3u);
	gint           c[3];
	gint           b[3];
	gint           b0[3];
	gint           b1[3];
	guint          k;
	gsize          i;

	memset (w->volume, 0, total * sizeof (gfloat));
	memset (w->wall, 0, total * sizeof (gfloat));
	memset (w->share, 0, total * sizeof (gfloat));
	for (k = 0; k < 3; k++)
	{
		memset (w->face[k], 0, total * sizeof (gfloat));
		/* one point earlier: its way leads into the window */
		b0[k] = MAX (first[k] - 1, 0) / AIR_B;
		b1[k] = MIN (first[k] + size - 1, snap->n[k] * AIR_B - 1) / AIR_B;
	}
	memset (w->mat[0], 0, total);
	memset (w->mat[1], 0, total);
	for (b[2] = b0[2]; b[2] <= b1[2]; b[2]++)
		for (b[1] = b0[1]; b[1] <= b1[1]; b[1]++)
			for (b[0] = b0[0]; b[0] <= b1[0]; b[0]++)
			{
				const AirFine *fine = air_fine (snap, air_brick_index (snap->n, b[0], b[1], b[2]));
				gint           lo[3];
				gint           hi[3];
				guint          l;

				for (k = 0; k < 3; k++)
				{
					lo[k] = MAX (first[k] - b[k] * AIR_B, 0);
					hi[k] = MIN (first[k] + size - b[k] * AIR_B, AIR_B);
				}
				for (c[2] = lo[2]; c[2] < hi[2]; c[2]++)
					for (c[1] = lo[1]; c[1] < hi[1]; c[1]++)
					{
						guint point = (guint) (AIR_B * (c[1] + AIR_B * c[2]));
						gint  at = (b[1] * AIR_B + c[1] - first[1]) * stride[1] + (b[2] * AIR_B + c[2] - first[2]) * stride[2]
						           + b[0] * AIR_B - first[0];

						for (c[0] = lo[0]; c[0] < hi[0]; c[0]++)
						{
							guint8 f = fine->flags[point + (guint) c[0]];

							if (f & AIR_SOLID)
								continue;
							w->volume[at + c[0]] = 1.0f;
							for (k = 0; k < 3; k++)
								if (!(f & AIR_BLOCKED (k)))
									w->face[k][at + c[0]] = 1.0f;
						}
					}
				/* the surfaces, for both ends of each way */
				for (l = 0; l < fine->n_links; l++)
				{
					const AirLink *link = &fine->links[l];
					gfloat         n[3];
					gint           p[3];
					guint          side;

					p[0] = b[0] * AIR_B + link->point % AIR_B - first[0];
					p[1] = b[1] * AIR_B + link->point / AIR_B % AIR_B - first[1];
					p[2] = b[2] * AIR_B + link->point / (AIR_B * AIR_B) - first[2];
					_lrg_air_normal_decode (link->normal, n);
					for (side = 0; side < 2; side++, p[link->axis]++)
					{
						gsize  at;
						gfloat t = (gfloat) (side == 0 ? link->near_t : link->far_t) / 255.0f;
						gfloat area = fabsf (n[link->axis]);
						guint8 mat = side == 0 ? link->near_mat : link->far_mat;
						gfloat before;

						if (p[0] < 0 || p[1] < 0 || p[2] < 0 || p[0] >= size || p[1] >= size || p[2] >= size)
							continue;
						at = (gsize) (p[0] + p[1] * stride[1] + p[2] * stride[2]);
						if (w->volume[at] <= 0.0f)
						{
							/* solid, or open in a brick this loop comes to later:
							 * keep it, solid cells drop it below */
							if (air_fine (snap, air_brick_index (snap->n, (p[0] + first[0]) / AIR_B, (p[1] + first[1]) / AIR_B,
							                                (p[2] + first[2]) / AIR_B))
							        ->flags[(p[0] + first[0]) % AIR_B
							                + AIR_B * ((p[1] + first[1]) % AIR_B + AIR_B * ((p[2] + first[2]) % AIR_B))]
							    & AIR_SOLID)
								continue;
						}
						extent[at * 3u + link->axis] += (t - 0.5f) * n[link->axis] * n[link->axis];
						before = w->wall[at] * w->share[at];
						if (w->mat[0][at] == 0 || w->mat[0][at] == mat)
						{
							w->mat[0][at] = mat;
							before += area;
						}
						else
							w->mat[1][at] = mat;
						w->wall[at] += area;
						w->share[at] = w->wall[at] > 0.0f ? before / w->wall[at] : 0.0f;
					}
				}
			}
	/* where a surface is nearer or farther than half a cell */
	for (i = 0; i < total; i++)
		if (w->volume[i] > 0.0f)
			w->volume[i] = CLAMP (1.0f + extent[i * 3u] + extent[i * 3u + 1u] + extent[i * 3u + 2u], 0.1f, 2.0f);
	for (k = 0; k < 3; k++)
	{
		const guint u = (k + 1u) % 3u;
		const guint v = (k + 2u) % 3u;

		for (i = 0; i < total; i++)
		{
			gsize  next = i + (gsize) stride[k];
			gfloat across;

			if (w->face[k][i] <= 0.0f)
				continue;
			across = 1.0f + extent[i * 3u + u] + extent[i * 3u + v];
			if ((gint) (i / (gsize) stride[k]) % size + 1 < size)
				across = 0.5f * (across + 1.0f + extent[next * 3u + u] + extent[next * 3u + v]);
			w->face[k][i] = CLAMP (across, 0.05f, 2.0f);
		}
	}
}

/* Fills the window from level 1 of bricks that are done. */
static void
fill_from_cells (Window               *w,
                 const LrgAirSnapshot *snap,
                 const gint           *first,
                 gint                  size)
{
	gint c[3];
	gint at = 0;

	for (c[2] = first[2]; c[2] < first[2] + size; c[2]++)
		for (c[1] = first[1]; c[1] < first[1] + size; c[1]++)
			for (c[0] = first[0]; c[0] < first[0] + size; c[0]++, at++)
			{
				const AirCoarseCell *cell;
				guint                k;

				w->volume[at] = 0.0f;
				w->wall[at] = 0.0f;
				w->mat[0][at] = w->mat[1][at] = 0;
				w->share[at] = 0.0f;
				w->face[0][at] = w->face[1][at] = w->face[2][at] = 0.0f;
				if (c[0] < 0 || c[1] < 0 || c[2] < 0 || c[0] >= snap->n[0] * AIR_L1 || c[1] >= snap->n[1] * AIR_L1
				    || c[2] >= snap->n[2] * AIR_L1)
					continue;
				cell = &air_coarse (snap, air_brick_index (snap->n, c[0] / AIR_L1, c[1] / AIR_L1, c[2] / AIR_L1))
				            ->cells[c[0] % AIR_L1 + AIR_L1 * (c[1] % AIR_L1 + AIR_L1 * (c[2] % AIR_L1))];
				w->volume[at] = (gfloat) cell->volume / AIR_UNIT;
				w->wall[at] = (gfloat) cell->wall / AIR_UNIT;
				w->mat[0][at] = cell->mat[0];
				w->mat[1][at] = cell->mat[1];
				w->share[at] = (gfloat) cell->share / 255.0f;
				for (k = 0; k < 3; k++)
					w->face[k][at] = (gfloat) cell->face[k] / AIR_UNIT;
			}
}

/* Joins 2 x 2 x 2 cells of the window and writes those of the brick. */
static void
join (Window               *w,
      const LrgAirSnapshot *snap,
      const gint           *first,       /* of the window, in finer cells */
      gint                  n,           /* coarse cells along the brick */
      gint                  finer,       /* finer cells along a brick */
      AirCoarseCell        *out)
{
	const gint      np = n + 2 * PAD;
	const gint      nc = 2 * np;
	const gint      stride[3] = { 1, nc, nc * nc };
	const gint      pstride[3] = { 1, np, np * np };
	g_autofree Sum *sums = g_new0 (Sum, (gsize) np * (gsize) np * (gsize) np);
	gint            p[3];
	gint            c[3];
	guint           k;

	/* 1. the parts of each cell, and the largest */
	for (p[2] = 0; p[2] < np; p[2]++)
		for (p[1] = 0; p[1] < np; p[1]++)
			for (p[0] = 0; p[0] < np; p[0]++)
			{
				gint     base = 2 * (p[0] + p[1] * stride[1] + p[2] * stride[2]);
				gint     cell = p[0] + p[1] * pstride[1] + p[2] * pstride[2];
				gint     child[8];
				guint8   label[8];
				gfloat   volume[8] = { 0.0f, };
				gboolean again = TRUE;
				guint    best = 0;
				guint    i;

				for (i = 0; i < 8; i++)
				{
					child[i] = base + (gint) (i & 1u) + (gint) (i >> 1 & 1u) * stride[1] + (gint) (i >> 2) * stride[2];
					label[i] = (guint8) i;
				}
				/* most cells are one part */
				for (i = 0; i < 8 && again; i++)
					again = w->volume[child[i]] > 0.0f && (i & 1u || w->face[0][child[i]] > 0.0f)
					        && (i & 2u || w->face[1][child[i]] > 0.0f) && (i & 4u || w->face[2][child[i]] > 0.0f);
				if (again)
				{
					w->main[cell] = 0;
					for (i = 0; i < 8; i++)
					{
						w->part[child[i]] = 0;
						w->owner[child[i]] = cell;
					}
					continue;
				}
				again = TRUE;
				while (again)
				{
					again = FALSE;
					for (i = 0; i < 8; i++)
						for (k = 0; k < 3; k++)
						{
							guint j = i | 1u << k;

							if (j == i || w->face[k][child[i]] <= 0.0f || label[i] == label[j])
								continue;
							label[i] = label[j] = MIN (label[i], label[j]);
							again = TRUE;
						}
				}
				for (i = 0; i < 8; i++)
					volume[label[i]] += w->volume[child[i]];
				for (i = 1; i < 8; i++)
					if (volume[i] > volume[best] + 1e-4f)
						best = i;
				w->main[cell] = (guint8) best;
				for (i = 0; i < 8; i++)
				{
					w->part[child[i]] = label[i];
					w->owner[child[i]] = w->volume[child[i]] > 0.0f && label[i] == best ? cell : NOBODY;
				}
			}

	/* 2. parts that were cut off go where most of their open area leads */
	for (p[2] = 1; p[2] < np - 1; p[2]++)
		for (p[1] = 1; p[1] < np - 1; p[1]++)
			for (p[0] = 1; p[0] < np - 1; p[0]++)
			{
				gint   base = 2 * (p[0] + p[1] * stride[1] + p[2] * stride[2]);
				gint   cell = p[0] + p[1] * pstride[1] + p[2] * pstride[2];
				gfloat toward[8][6];
				guint  i;
				guint  j;

				for (i = 0, j = 0; i < 8; i++)
				{
					gint at = base + (gint) (i & 1u) + (gint) (i >> 1 & 1u) * stride[1] + (gint) (i >> 2) * stride[2];

					j += w->volume[at] > 0.0f && w->part[at] != w->main[cell] ? 1u : 0u;
				}
				if (j == 0)
					continue;
				memset (toward, 0, sizeof toward);
				for (i = 0; i < 8; i++)
				{
					gint at = base + (gint) (i & 1u) + (gint) (i >> 1 & 1u) * stride[1] + (gint) (i >> 2) * stride[2];

					if (w->volume[at] <= 0.0f || w->part[at] == w->main[cell])
						continue;
					for (k = 0; k < 3; k++)
					{
						gboolean up = (i >> k & 1u) != 0;
						gint     other = up ? at + stride[k] : at - stride[k];
						gint     neighbour = up ? cell + pstride[k] : cell - pstride[k];

						if (w->part[other] == w->main[neighbour] && w->volume[other] > 0.0f)
							toward[w->part[at]][2u * k + (up ? 1u : 0u)] += w->face[k][up ? at : other];
					}
				}
				for (i = 0; i < 8; i++)
				{
					gint  at = base + (gint) (i & 1u) + (gint) (i >> 1 & 1u) * stride[1] + (gint) (i >> 2) * stride[2];
					guint best = 0;

					if (w->volume[at] <= 0.0f || w->part[at] == w->main[cell])
						continue;
					for (j = 1; j < 6; j++)
						if (toward[w->part[at]][j] > toward[w->part[at]][best] + 1e-4f)
							best = j;
					if (toward[w->part[at]][best] > 0.0f)
						w->owner[at] = -10 - (cell + (best & 1u ? 1 : -1) * pstride[best / 2u]);
				}
			}
	/* only now: the pass above asks who is a main part */
	for (c[2] = 0; c[2] < nc * nc * nc; c[2]++)
		if (w->owner[c[2]] <= -10)
			w->owner[c[2]] = -10 - w->owner[c[2]];

	/* 3. add it all up */
	for (c[2] = 2; c[2] < nc - 2; c[2]++)
		for (c[1] = 2; c[1] < nc - 2; c[1]++)
			for (c[0] = 2; c[0] < nc - 2; c[0]++)
			{
				gint at = c[0] + c[1] * stride[1] + c[2] * stride[2];
				gint me = w->owner[at];
				Sum *sum;

				if (me < 0)
					continue;
				sum = &sums[me];
				sum->volume += w->volume[at] * 0.125f;
				add_wall (sum, w->mat[0][at], w->wall[at] * w->share[at] * 0.25f);
				add_wall (sum, w->mat[1][at], w->wall[at] * (1.0f - w->share[at]) * 0.25f);
				for (k = 0; k < 3; k++)
				{
					gint next;

					if (w->face[k][at] <= 0.0f)
						continue;
					if (first[k] + c[k] == snap->n[k] * finer - 1)
					{
						/* the way out of the grid */
						if (me % (pstride[k] * np) / pstride[k] == c[k] / 2)
							sum->face[k] += w->face[k][at] * 0.25f;
						continue;
					}
					next = w->owner[at + stride[k]];
					if (next == me + pstride[k])
						sum->face[k] += w->face[k][at] * 0.25f;
				}
			}
	for (p[2] = 0; p[2] < n; p[2]++)
		for (p[1] = 0; p[1] < n; p[1]++)
			for (p[0] = 0; p[0] < n; p[0]++, out++)
			{
				const Sum *sum = &sums[p[0] + PAD + (p[1] + PAD) * pstride[1] + (p[2] + PAD) * pstride[2]];
				guint      first_mat = sum->wall[0] >= sum->wall[1] ? 0u : 1u;
				gfloat     wall = sum->wall[0] + sum->wall[1];

				memset (out, 0, sizeof *out);
				if (sum->volume <= 0.0f)
					continue;
				out->volume = to_unit (sum->volume);
				for (k = 0; k < 3; k++)
					out->face[k] = to_unit (sum->face[k]);
				out->wall = to_unit (wall + sum->lost);
				out->mat[0] = sum->mat[first_mat];
				out->mat[1] = sum->mat[1u - first_mat];
				out->share = wall > 0.0f ? (guint8) lrintf (sum->wall[first_mat] / wall * 255.0f) : 0;
			}
}

/* Whether @brick and all around it have no surface. */
static gboolean
nothing_near (const LrgAirSnapshot *snap,
              gint                  bx,
              gint                  by,
              gint                  bz)
{
	gint x;
	gint y;
	gint z;

	for (z = MAX (bz - 1, 0); z <= MIN (bz + 1, snap->n[2] - 1); z++)
		for (y = MAX (by - 1, 0); y <= MIN (by + 1, snap->n[1] - 1); y++)
			for (x = MAX (bx - 1, 0); x <= MIN (bx + 1, snap->n[0] - 1); x++)
				if (air_fine (snap, air_brick_index (snap->n, x, y, z)) != _lrg_air_fine_open ())
					return FALSE;
	return TRUE;
}

AirCoarse *
_lrg_air_coarse_build (const LrgAirSnapshot *snap,
                       gint                  bx,
                       gint                  by,
                       gint                  bz)
{
	const gint  b[3] = { bx, by, bz };
	gsize       index = air_brick_index (snap->n, bx, by, bz);
	AirCoarse  *out;
	Window     *w;
	gint        first[3];
	guint       k;

	if (nothing_near (snap, bx, by, bz))
		return g_atomic_rc_box_acquire (_lrg_air_coarse_open ());
	if (air_fine (snap, index) == _lrg_air_fine_solid ())
		return g_atomic_rc_box_acquire (_lrg_air_coarse_solid ());
	w = g_new (Window, 1);
	out = g_atomic_rc_box_new0 (AirCoarse);
	for (k = 0; k < 3; k++)
		first[k] = b[k] * AIR_B - 2 * PAD;
	fill_from_points (w, snap, first, 2 * (AIR_L1 + 2 * PAD));
	join (w, snap, first, AIR_L1, AIR_B, out->cells);
	g_free (w);
	return out;
}

void
_lrg_air_coarse_finish (const LrgAirSnapshot *snap,
                        gint                  bx,
                        gint                  by,
                        gint                  bz,
                        AirCoarse            *out)
{
	const gint  b[3] = { bx, by, bz };
	Window     *w;
	gint        first[3];
	guint       k;

	if (out == _lrg_air_coarse_open () || out == _lrg_air_coarse_solid ())
		return;
	w = g_new (Window, 1);
	for (k = 0; k < 3; k++)
		first[k] = b[k] * AIR_L1 - 2 * PAD;
	fill_from_cells (w, snap, first, 2 * (AIR_L2 + 2 * PAD));
	join (w, snap, first, AIR_L2, AIR_L1, out->cells + AIR_N1);
	g_free (w);
}
