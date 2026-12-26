/* lrg-groom-body.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * How a body of hair looks to the light, which is not how one hair does.  The
 * density of a grown layer is put on a grid.  From that each point of a strand
 * gets two things that stay with it, however it moves later: which way the
 * body faces there (against the gradient of the density), and how much of the
 * light from outside comes as deep as it lies.  So a tail is round, a braid
 * has its grooves and a lock throws its shade on the one below, which shadow
 * maps are too coarse for.
 *
 * Shortcuts: it is worked out once, as the hair was combed.  Hair that is
 * parted by a hand shows what lay below as dark as it was.  How deep light
 * gets is a property (body-depth), for light that goes from hair to hair is
 * not followed.
 */

#include "lrg-groom-private.h"

#define MOST_CELLS (192u)      /* along the longest side */
#define WAYS       (7u)
#define STEPS      (9u)
#define DARKEST    (0.10f)     /* what gets everywhere: hair lets light through */

typedef struct
{
	GroomCoatLayer *layer;
	gfloat          low[3];
	gfloat          cell;
	guint           n[3];
	gfloat         *density;    /* 1 / m: what light meets on a way of 1 m, by the mean of all hair */
	gfloat         *soft;       /* the same, blurred */
	gfloat          depth;
} Body;

static inline gfloat
value_at (const Body   *b,
          const gfloat *of,
          GroomV3       p)
{
	const gfloat x = (p.x - b->low[0]) / b->cell - 0.5f, y = (p.y - b->low[1]) / b->cell - 0.5f, z = (p.z - b->low[2]) / b->cell - 0.5f;
	const gint   i = (gint) floorf (x), j = (gint) floorf (y), k = (gint) floorf (z);
	const gfloat u = x - (gfloat) i, v = y - (gfloat) j, w = z - (gfloat) k;
	gsize        at;
	gsize        row = b->n[0], sheet = (gsize) b->n[0] * b->n[1];

	if (i < 0 || j < 0 || k < 0 || i + 1 >= (gint) b->n[0] || j + 1 >= (gint) b->n[1] || k + 1 >= (gint) b->n[2])
		return 0.0f;
	at = (gsize) k * sheet + (gsize) j * row + (gsize) i;
#define ROW(o) (of[(o)] * (1.0f - u) + of[(o) + 1] * u)
	return (ROW (at) * (1.0f - v) + ROW (at + row) * v) * (1.0f - w) + (ROW (at + sheet) * (1.0f - v) + ROW (at + sheet + row) * v) * w;
#undef ROW
}

static void
splat (Body    *b,
       GroomV3  p,
       gfloat   much)
{
	const gfloat x = (p.x - b->low[0]) / b->cell - 0.5f, y = (p.y - b->low[1]) / b->cell - 0.5f, z = (p.z - b->low[2]) / b->cell - 0.5f;
	const gint   i = (gint) floorf (x), j = (gint) floorf (y), k = (gint) floorf (z);
	const gfloat u = x - (gfloat) i, v = y - (gfloat) j, w = z - (gfloat) k;
	guint        c;

	if (i < 0 || j < 0 || k < 0 || i + 1 >= (gint) b->n[0] || j + 1 >= (gint) b->n[1] || k + 1 >= (gint) b->n[2])
		return;
	for (c = 0; c < 8; c++)
		b->density[((gsize) k + (c >> 2)) * b->n[0] * b->n[1] + ((gsize) j + ((c >> 1) & 1u)) * b->n[0] + (gsize) i + (c & 1u)] +=
			much * ((c & 1u) ? u : 1.0f - u) * (((c >> 1) & 1u) ? v : 1.0f - v) * ((c >> 2) ? w : 1.0f - w);
}

/* 1 2 1 along each side, @times over */
static void
blur (const Body *b,
      gfloat     *of,
      guint       times)
{
	const gsize        stride[3] = { 1, b->n[0], (gsize) b->n[0] * b->n[1] };
	const gsize        all = stride[2] * b->n[2];
	g_autofree gfloat *copy = g_new (gfloat, all);
	guint              t, a;
	gsize              i;

	for (t = 0; t < times; t++)
		for (a = 0; a < 3; a++)
		{
			memcpy (copy, of, all * sizeof *of);
			for (i = stride[a]; i + stride[a] < all; i++)
				of[i] = 0.25f * (copy[i - stride[a]] + copy[i + stride[a]]) + 0.5f * copy[i];
		}
}

static void
look_range (guint    first,
            guint    end,
            gpointer data)
{
	Body           *b = data;
	GroomCoatLayer *l = b->layer;
	const gfloat    h = b->cell, step = 0.55f * b->depth;
	guint           i, j, w, s;

	for (i = first; i < end; i++)
		for (j = 0; j < l->n_points; j++)
		{
			const gsize   at = (gsize) i * l->n_points + j;
			const GroomV3 p = l->points[at];
			const GroomV3 slope = gv ((value_at (b, b->soft, gv (p.x - h, p.y, p.z)) - value_at (b, b->soft, gv (p.x + h, p.y, p.z))),
			                          (value_at (b, b->soft, gv (p.x, p.y - h, p.z)) - value_at (b, b->soft, gv (p.x, p.y + h, p.z))),
			                          (value_at (b, b->soft, gv (p.x, p.y, p.z - h)) - value_at (b, b->soft, gv (p.x, p.y, p.z + h))));
			const GroomV3 n = gv_unit_or (slope, l->strands[i].normal), x = gv_perp (n), y = gv_cross (n, x);
			gfloat        light = 0.0f, sum = 0.0f;

			for (w = 0; w < WAYS; w++)
			{
				/* straight out, and six ways round that at 55 degrees */
				const gfloat  a = 1.0471976f * (gfloat) w, share = w == 0 ? 1.0f : 0.574f;
				const GroomV3 way = w == 0 ? n : gv_add (gv_scale (n, 0.574f), gv_add (gv_scale (x, 0.819f * cosf (a)), gv_scale (y, 0.819f * sinf (a))));
				gfloat        met = 0.0f;

				for (s = 1; s <= STEPS; s++)
					met += value_at (b, b->density, gv_mad (p, way, step * ((gfloat) s - 0.5f)));
				light += share * expf (-met * step);
				sum += share;
			}
			l->looks[4 * at] = n.x;
			l->looks[4 * at + 1] = n.y;
			l->looks[4 * at + 2] = n.z;
			l->looks[4 * at + 3] = DARKEST + (1.0f - DARKEST) * light / sum;
		}
}

/* Works out l->looks, for strands that lie where they will. @depth: m that light gets into
 * hair as dense as this is in the mean. */
void
_lrg_groom_look_at_body (GroomCoatLayer *l,
                         gfloat          depth)
{
	const gsize points = (gsize) l->n_strands * l->n_points;
	Body        b;
	gfloat      high[3], longest = 0.0f;
	gdouble     sum = 0.0, squares = 0.0;
	gsize       i, all;
	guint       j, k;

	g_clear_pointer (&l->looks, g_free);
	if (points == 0)
		return;
	memset (&b, 0, sizeof b);
	b.layer = l;
	b.depth = MAX (depth, 1e-5f);
	for (k = 0; k < 3; k++)
	{
		b.low[k] = G_MAXFLOAT;
		high[k] = -G_MAXFLOAT;
	}
	for (i = 0; i < points; i++)
	{
		gfloat p[3];

		gv_store (p, l->points[i]);
		for (k = 0; k < 3; k++)
		{
			b.low[k] = MIN (b.low[k], p[k]);
			high[k] = MAX (high[k], p[k]);
		}
	}
	for (k = 0; k < 3; k++)
		longest = MAX (longest, high[k] - b.low[k]);
	b.cell = MAX (0.7f * b.depth, longest / (gfloat) (MOST_CELLS - 8u));
	for (k = 0; k < 3; k++)
	{
		b.low[k] -= 3.0f * b.cell;
		b.n[k] = (guint) ((high[k] - b.low[k]) / b.cell) + 5u;
	}
	all = (gsize) b.n[0] * b.n[1] * b.n[2];
	b.density = g_new0 (gfloat, all);
	/* what a piece of a strand stands in the way: its length by its width */
	for (i = 0; i < l->n_strands; i++)
		for (j = 0; j + 1u < l->n_points; j++)
		{
			const GroomV3 from = l->points[i * l->n_points + j], to = l->points[i * l->n_points + j + 1u];
			const gfloat  length = gv_len (gv_sub (to, from));
			const guint   parts = CLAMP ((guint) (length / b.cell) + 1u, 1u, 16u);

			for (k = 0; k < parts; k++)
				splat (&b, gv_mix (from, to, ((gfloat) k + 0.5f) / (gfloat) parts), l->strands[i].width * length / (gfloat) parts);
		}
	for (i = 0; i < all; i++)
	{
		sum += b.density[i];
		squares += (gdouble) b.density[i] * b.density[i];
	}
	/* in hair of the mean density light gets @depth deep */
	for (i = 0; i < all && squares > 0.0; i++)
		b.density[i] = (gfloat) (b.density[i] * sum / squares) / b.depth;
	b.soft = g_memdup2 (b.density, all * sizeof (gfloat));
	blur (&b, b.soft, 2);
	l->looks = g_new (gfloat, points * 4);
	_lrg_groom_parallel (l->n_strands, 128, look_range, &b);
	g_free (b.density);
	g_free (b.soft);
}
