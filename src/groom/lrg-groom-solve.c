/* lrg-groom-solve.c
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Each guide is one hair, clamped in the skin, that bends as its material does and keeps
 * its length.  It moves as one of the many round it: hairs that lie beside each other can
 * only bend together by sliding along each other, and that is dry friction.  It is what
 * brings a swinging tress to rest after two or three swings (measured: J. Cosmet. Sci. 69
 * (2018) 335), where air and the hair itself would let it swing for ten seconds.
 *
 * A step has many small parts.  In each, a strand first flies on, then what is not as it
 * has to be is mended: bending and friction with one look, lengths exactly, by a band of
 * equations along the strand, and last of all what lies in something is put on it.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-groom-solve-private.h"
#include "../core/lrg-math3d.h"

#define PARTNERS  (4u)        /* strands round a node that rub on it */
#define ROOTS     (0.07f)     /* m from the root to where its neighbours do not hold a hair up any more: a guess */
#define COMES_OUT (0.05f)     /* m/s, out of what it began a step in: a guess */
#define CAUGHT    (2u)        /* of a place that is in something */
#define WEDGED    (6u)        /* more turns of contact and length for a strand that is too long */
#define PAIRED    (2u)        /* steps for which it is good who is beside whom */
#define CELLS     (4096u)     /* of the table of places; a power of two */
#define FASTEST   (25.0f)     /* m/s of a hair: a whip is slower, a jump is not */
#define SAG_FROM  (0.010f)    /* m from the style at which it begins to let go (a guess) */
#define SAG_TO    (0.080f)    /* and carries nothing any more (a guess) */
#define HOLD_WAY  (0.020f)    /* m in which what draws back to the style is at its most */
#define FAST_SHEAR (20.0f)   /* 1/s */

/* ==========================================================================
 * What is near
 * ========================================================================== */

void
_lrg_groom_spots_add (GroomSpots       *spots,
                      guint             spot,
                      const GroomTouch *touch)
{
	const GroomV3 p = gv_load (spots->points + (gsize) spot * 3);
	const gfloat  over = touch->radius > 0.0f ?
	                     gv_len (gv_sub (p, gv_mad (touch->at, touch->normal, -touch->radius))) - touch->radius :
	                     gv_dot (gv_sub (p, touch->at), touch->normal);
	GroomTouch   *own = spots->touches + (gsize) spot * GROOM_TOUCHES;
	gfloat       *far = spots->over + (gsize) spot * GROOM_TOUCHES;
	guint         n = spots->many[spot], i;

	if (!(over < spots->reach[spot]) || !isfinite (over))
		return;
	/* the nearest first */
	for (i = n; i > 0 && far[i - 1] > over; i--)
		if (i < GROOM_TOUCHES)
		{
			own[i] = own[i - 1];
			far[i] = far[i - 1];
		}
	if (i >= GROOM_TOUCHES)
		return;
	own[i] = *touch;
	far[i] = over;
	spots->many[spot] = (guint8) MIN (n + 1, GROOM_TOUCHES);
}

void
_lrg_groom_spots_clear (GroomSpots *spots)
{
	g_free (spots->points);
	g_free (spots->from);
	g_free (spots->reach);
	g_free (spots->touches);
	g_free (spots->over);
	g_free (spots->many);
	g_free (spots->last);
	memset (spots, 0, sizeof *spots);
}

/* ==========================================================================
 * Strands
 * ========================================================================== */

GroomFrame
_lrg_groom_frame_from (const gfloat *m)
{
	GroomFrame    f;
	gfloat        r[3][3], t;
	const gfloat  size = cbrtf (fabsf (m[0] * (m[5] * m[10] - m[6] * m[9]) - m[4] * (m[1] * m[10] - m[2] * m[9]) + m[8] * (m[1] * m[6] - m[2] * m[5])));
	guint         i, j;

	f.scale = size > 1e-6f ? size : 1.0f;
	f.at = gv (m[12], m[13], m[14]);
	for (i = 0; i < 3; i++)
		for (j = 0; j < 3; j++)
			r[i][j] = m[4 * j + i] / f.scale;
	t = r[0][0] + r[1][1] + r[2][2];
	if (t > 0.0f)
	{
		const gfloat s = 2.0f * sqrtf (t + 1.0f);

		f.turn.w = 0.25f * s;
		f.turn.x = (r[2][1] - r[1][2]) / s;
		f.turn.y = (r[0][2] - r[2][0]) / s;
		f.turn.z = (r[1][0] - r[0][1]) / s;
	}
	else
	{
		gfloat q[4];
		gfloat s;

		i = r[1][1] > r[0][0] ? 1 : 0;
		if (r[2][2] > r[i][i])
			i = 2;
		j = (i + 1) % 3;
		{
			const guint k = (i + 2) % 3;

			s = 2.0f * sqrtf (MAX (1.0f + r[i][i] - r[j][j] - r[k][k], 1e-12f));
			q[i] = 0.25f * s;
			q[3] = (r[k][j] - r[j][k]) / s;
			q[j] = (r[j][i] + r[i][j]) / s;
			q[k] = (r[k][i] + r[i][k]) / s;
		}
		f.turn.x = q[0];
		f.turn.y = q[1];
		f.turn.z = q[2];
		f.turn.w = q[3];
	}
	f.turn = gq_unit (f.turn);
	return f;
}

/* the way of each piece at rest, and how it is bent from one to the next */
static void
find_ways (GroomSolve *self)
{
	const gsize all = (gsize) self->n * self->m;
	const guint m = self->m;
	gsize       i;

	for (i = 0; i < all; i++)
		if (i % m + 1 < m)
		{
			const GroomV3 way = gv_sub (self->rest[i + 1], self->rest[i]);

			self->ways[i] = gv_unit_or (way, i % m > 0 ? self->ways[i - 1] : gv (0.0f, 1.0f, 0.0f));
		}
		else
			self->ways[i] = self->ways[i - 1];
	for (i = 0; i < all; i++)
	{
		const gfloat cosine = i % m > 0 ? CLAMP (gv_dot (self->ways[i - 1], self->ways[i]), -1.0f, 1.0f) : 1.0f;

		self->kink[2 * i] = cosine;
		self->kink[2 * i + 1] = sqrtf (MAX (1.0f - cosine * cosine, 0.0f));
	}
}

GroomSolve *
_lrg_groom_solve_new (guint         n,
                      guint         m,
                      const gfloat *rest)
{
	GroomSolve *self = g_new0 (GroomSolve, 1);
	const gsize all = (gsize) n * m;
	gsize       i;

	self->n = self->some = n;
	self->lead = g_new0 (guint, MAX (n, 1u));
	self->near_root = g_new0 (gfloat, all);
	self->m = m;
	self->many = g_new (guint, n);
	self->of = g_new (guint, all);
	self->rest = g_new (GroomV3, all);
	self->ways = g_new0 (GroomV3, all);
	self->length = g_new0 (gfloat, all);
	self->kink = g_new0 (gfloat, 2 * all);
	self->carried = g_new0 (GroomV3, all);
	self->clear = g_new0 (gfloat, 2 * all);
	self->stiff = g_new (gfloat, n);
	self->heavy = g_new (gfloat, n);
	self->wet = g_new0 (gfloat, n);
	self->hold = g_new0 (gfloat, all);
	self->bound = g_new0 (gfloat, all);
	self->tail = g_new0 (guint32, all);
	self->tail_on = g_new0 (gfloat, all);
	self->x = g_new0 (GroomV3, all);
	self->v = g_new0 (GroomV3, all);
	self->was = g_new0 (GroomV3, all);
	self->seen = g_new0 (GroomV3, all);
	self->seen_v = g_new0 (GroomV3, all);
	self->turn = g_new0 (GroomQ, all);
	self->push = g_new0 (GroomV3, all);
	self->air = g_new0 (GroomV3, all);
	self->hold_air = g_new0 (gfloat, 2 * all);
	self->dense = g_new0 (gfloat, all);
	self->dense_rest = g_new0 (gfloat, all);
	self->pairs = g_array_new (FALSE, FALSE, sizeof (GroomPair));
	for (i = 0; i < n; i++)
	{
		self->many[i] = m;
		self->stiff[i] = self->heavy[i] = 1.0f;
	}
	for (i = 0; i < all; i++)
	{
		self->rest[i] = gv_load (rest + i * 3);
		self->of[i] = (guint) (i / m);
	}
	find_ways (self);
	return self;
}

void
_lrg_groom_solve_free (GroomSolve *self)
{
	if (self == NULL)
		return;
	g_free (self->many);
	g_free (self->of);
	g_free (self->rest);
	g_free (self->ways);
	g_free (self->length);
	g_free (self->kink);
	g_free (self->carried);
	g_free (self->clear);
	g_free (self->stiff);
	g_free (self->heavy);
	g_free (self->wet);
	g_free (self->hold);
	g_free (self->bound);
	g_free (self->tail);
	g_free (self->tail_on);
	g_free (self->x);
	g_free (self->v);
	g_free (self->was);
	g_free (self->lead);
	g_free (self->near_root);
	g_free (self->seen);
	g_free (self->seen_v);
	g_free (self->turn);
	g_free (self->push);
	g_free (self->air);
	g_free (self->hold_air);
	g_free (self->dense);
	g_free (self->dense_rest);
	g_array_unref (self->pairs);
	g_free (self);
}

void
_lrg_groom_solve_publish (GroomSolve *self)
{
	const gsize all = (gsize) self->n * self->m;

	memcpy (self->seen, self->x, all * sizeof *self->x);
	memcpy (self->seen_v, self->v, all * sizeof *self->v);
	memcpy (self->seen_from, self->origin, sizeof self->seen_from);
	self->is_seen = TRUE;
}

static inline GroomV3
in_frame (const GroomFrame *f,
          GroomV3           p)
{
	return gv_add (f->at, gv_scale (gq_turn (f->turn, p), f->scale));
}

/* Solves lengths: how far each node goes along the pieces beside it, for pieces that are
 * @wrong too long.  @w: 1 / mass of each node, by that of a whole piece. */
static void
solve_band (const GroomV3 *u,
            const gfloat  *w,
            const gfloat  *wrong,
            guint          pieces,
            GroomV3       *out)
{
	gfloat up[64], right[64], s[64];
	guint  j;

	for (j = 0; j < pieces; j++)
	{
		const gfloat under = j > 0 ? -w[j] * gv_dot (u[j - 1], u[j]) : 0.0f;
		const gfloat by = w[j] + w[j + 1] + 1e-7f - (j > 0 ? under * up[j - 1] : 0.0f);

		up[j] = j + 1 < pieces ? -w[j + 1] * gv_dot (u[j], u[j + 1]) / by : 0.0f;
		right[j] = (wrong[j] - (j > 0 ? under * right[j - 1] : 0.0f)) / by;
	}
	for (j = pieces; j-- > 0;)
		s[j] = right[j] - (j + 1 < pieces ? up[j] * s[j + 1] : 0.0f);
	for (j = 0; j <= pieces; j++)
	{
		GroomV3 d = gv (0.0f, 0.0f, 0.0f);

		if (j < pieces)
			d = gv_mad (d, u[j], w[j] * s[j]);
		if (j > 0)
			d = gv_mad (d, u[j - 1], -w[j] * s[j - 1]);
		out[j] = d;
	}
}

static inline gfloat
weight_of (guint node,
           guint nodes)
{
	/* the last one has half a piece; the root does not move */
	return node == 0 ? 0.0f : node + 1 == nodes ? 2.0f : 1.0f;
}

/* What the style carries: that part of the weight that would bend the hair away from how it
 * was combed.  Along the hair it hangs on its root, but no hair stands on it: what points up
 * is carried whole. */
static void
find_carried (GroomSolve *self,
              guint       strand)
{
	const guint nodes = self->many[strand];
	const gsize first = (gsize) strand * self->m;
	GroomV3     pull = gv (0.0f, 0.0f, 0.0f);     /* of all below a node, by the mass of a whole one */
	guint       j;

	self->carried[first] = gv (0.0f, 0.0f, 0.0f);
	for (j = nodes; j-- > 1;)
	{
		const gfloat  mass = 1.0f / weight_of (j, nodes);
		const GroomV3 u = self->ways[first + j - 1], all = gv_mad (pull, self->down_rest, mass);

		pull = gv_scale (u, MAX (gv_dot (all, u), 0.0f));
		self->carried[first + j] = gv_scale (gv_sub (pull, all), 1.0f / mass);
	}
}

void
_lrg_groom_solve_comb (GroomSolve        *self,
                       const gfloat      *rest,
                       const GroomField3 *field)
{
	guint i, j;

	for (i = 0; i < self->n * self->m; i++)
		self->rest[i] = gv_load (rest + (gsize) i * 3);
	find_ways (self);
	self->quiet = 0;
	for (i = 0; i < self->n; i++)
	{
		for (j = 0; j < self->m; j++)
		{
			const gsize at = (gsize) i * self->m + j;
			gfloat      skin[4];

			self->length[at] = j + 1 < self->m ? gv_len (gv_sub (self->rest[at + 1], self->rest[at])) * self->frame.scale : 0.0f;
			self->clear[2 * at] = _lrg_groom_field_at (field, self->rest[at], skin) ? skin[3] * self->frame.scale : G_MAXFLOAT;
			self->clear[2 * at + 1] = j + 1 < self->m && _lrg_groom_field_at (field, gv_mix (self->rest[at], self->rest[at + 1], 0.5f), skin) ?
			                          skin[3] * self->frame.scale : G_MAXFLOAT;
		}
		find_carried (self, i);
	}
}

void
_lrg_groom_solve_place (GroomSolve        *self,
                        const GroomFrame  *frame,
                        const GroomLaws   *laws,
                        const GroomField3 *field)
{
	const GroomV3 down = gv ((gfloat) laws->gravity[0], (gfloat) laws->gravity[1], (gfloat) laws->gravity[2]);
	guint         i, j;

	self->origin[0] = frame->at.x;
	self->origin[1] = frame->at.y;
	self->origin[2] = frame->at.z;
	self->frame = *frame;
	self->down_rest = gq_turn (gq_back (frame->turn), down);
	self->quiet = 0;
	for (i = 0; i < self->n; i++)
	{
		gfloat from_root = 0.0f;

		for (j = 0; j < self->m; j++)
		{
			const gsize at = (gsize) i * self->m + j;
			gfloat      skin[4];

			self->x[at] = gv_scale (gq_turn (frame->turn, self->rest[at]), frame->scale);
			self->v[at] = gv (0.0f, 0.0f, 0.0f);
			self->turn[at] = frame->turn;
			self->length[at] = j + 1 < self->m ? gv_len (gv_sub (self->rest[at + 1], self->rest[at])) * frame->scale : 0.0f;
			from_root = j > 0 ? from_root + self->length[at - 1] : 0.0f;
			self->near_root[at] = expf (-(from_root / ROOTS) * (from_root / ROOTS));
			self->clear[2 * at] = _lrg_groom_field_at (field, self->rest[at], skin) ? skin[3] * frame->scale : G_MAXFLOAT;
			self->clear[2 * at + 1] = j + 1 < self->m && _lrg_groom_field_at (field, gv_mix (self->rest[at], self->rest[at + 1], 0.5f), skin) ?
			                          skin[3] * frame->scale : G_MAXFLOAT;
		}
		self->many[i] = self->m;
		find_carried (self, i);
	}
}

void
_lrg_groom_solve_drape (GroomSolve       *self,
                        const GroomLaws  *laws,
                        guint             node,
                        const GroomSpots *spots)
{
	const guint   per = 2u * self->m - 1u;
	const GroomV3 down = gv_unit_or (gv ((gfloat) laws->gravity[0], (gfloat) laws->gravity[1], (gfloat) laws->gravity[2]), gv (0.0f, -1.0f, 0.0f));
	const gfloat  above = (gfloat) laws->above;
	guint         i, j, t, turn;

	for (i = 0; i < self->n; i++)
	{
		const gsize  first = (gsize) i * self->m;
		const guint  spot = i * per + 2u * node;
		const gfloat l = self->length[first + node - 1];
		GroomV3      from = self->x[first + node - 1], p = self->x[first + node], way;
		gboolean     any = FALSE;

		if (self->bound[first + node] >= 1.0f)
			continue;
		for (turn = 0; turn < 3; turn++)
			for (t = 0; t < spots->many[spot]; t++)
			{
				const GroomTouch *touch = spots->touches + (gsize) spot * GROOM_TOUCHES + t;
				const GroomV3     at = gv ((gfloat) (touch->at.x - self->origin[0]), (gfloat) (touch->at.y - self->origin[1]), (gfloat) (touch->at.z - self->origin[2]));
				const gfloat      deep = above - gv_dot (gv_sub (p, at), touch->normal);

				if (!(deep > 0.0f))
					continue;
				any = TRUE;
				p = gv_mad (p, touch->normal, deep);
				p = gv_mad (from, gv_unit_or (gv_sub (p, from), touch->normal), l);
			}
		if (!any)
			continue;
		self->x[first + node] = p;
		/* and from there on it goes on as it lies now, more and more down */
		way = gv_unit_or (gv_sub (p, from), down);
		for (j = node + 1; j < self->m; j++)
		{
			way = gv_unit_or (gv_mad (way, down, 0.5f), down);
			self->x[first + j] = gv_mad (self->x[first + j - 1], way, self->length[first + j - 1]);
		}
	}
}

void
_lrg_groom_solve_jump (GroomSolve       *self,
                       const GroomFrame *frame)
{
	const GroomQ by = gq_mul (frame->turn, gq_back (self->frame.turn));
	const GroomV3 off = gv ((gfloat) (self->frame.at.x - self->origin[0]), (gfloat) (self->frame.at.y - self->origin[1]), (gfloat) (self->frame.at.z - self->origin[2]));
	gsize        i;

	for (i = 0; i < (gsize) self->n * self->m; i++)
	{
		self->x[i] = gq_turn (by, gv_sub (self->x[i], off));
		self->turn[i] = gq_unit (gq_mul (by, self->turn[i]));
		self->v[i] = gv (0.0f, 0.0f, 0.0f);
	}
	self->origin[0] = frame->at.x;
	self->origin[1] = frame->at.y;
	self->origin[2] = frame->at.z;
	self->frame = *frame;
	self->quiet = 0;
}

/* ==========================================================================
 * Hair on hair
 * ========================================================================== */

static inline guint
cell_at (gint x,
         gint y,
         gint z)
{
	return ((guint) x * 73856093u ^ (guint) y * 19349663u ^ (guint) z * 83492791u) & (CELLS - 1u);
}

static inline gfloat
square (GroomV3 a)
{
	return gv_dot (a, a);
}

/* Who is beside whom: for each node the nearest places on the strands round it. */
static void
find_pairs (GroomSolve      *self,
            const GroomLaws *laws)
{
	const gsize       all = (gsize) self->some * self->m;
	const gfloat      reach = self->reach > 0.0f ? self->reach : (gfloat) MAX (1.2 * laws->apart, MAX (1.2 * laws->room, 0.004));
	const gfloat      size = reach;
	g_autofree guint *first = g_new0 (guint, CELLS + 1u), *listed = g_new (guint, MAX (all, 1u)), *in = g_new (guint, MAX (all, 1u));
	gsize             a;
	guint             i;

	g_array_set_size (self->pairs, 0);
	for (a = 0; a < all; a++)
	{
		in[a] = a % self->m >= self->many[a / self->m] ? CELLS :
		        cell_at ((gint) floorf (self->x[a].x / size), (gint) floorf (self->x[a].y / size), (gint) floorf (self->x[a].z / size));
		if (in[a] < CELLS)
			first[in[a] + 1u]++;
	}
	for (i = 0; i < CELLS; i++)
		first[i + 1u] += first[i];
	for (a = all; a-- > 0;)
		if (in[a] < CELLS)
			listed[--first[in[a] + 1u]] = (guint) a;
	/* each first is that of the cell before now */
	for (i = 0; i < CELLS; i++)
		first[i] = first[i + 1u];
	first[CELLS] = 0;
	for (a = 0; a < all; a++)
		if (in[a] < CELLS)
			first[CELLS]++;
	for (a = 0; a < all; a++)
	{
		const guint strand = (guint) (a / self->m);
		const gint  at[3] = { (gint) floorf (self->x[a].x / size), (gint) floorf (self->x[a].y / size), (gint) floorf (self->x[a].z / size) };
		guint       seen[27], n_seen = 0, who[PARTNERS], n = 0, c, k;
		gfloat      far[PARTNERS], sum = 0.0f;

		self->dense[a] = 0.0f;
		if (in[a] == CELLS || a % self->m == 0)
			continue;
		for (c = 0; c < 27; c++)
		{
			const guint cell = cell_at (at[0] + (gint) (c % 3u) - 1, at[1] + (gint) (c / 3u % 3u) - 1, at[2] + (gint) (c / 9u) - 1);

			/* two places may share a cell of the table */
			for (k = 0; k < n_seen && seen[k] != cell; k++)
				;
			if (k < n_seen)
				continue;
			seen[n_seen++] = cell;
			for (i = first[cell]; i < first[cell + 1u]; i++)
			{
				const guint  b = listed[i], other = self->of[b];
				const gfloat d = square (gv_sub (self->x[a], self->x[b]));
				guint        j;

				if (!(d < reach * reach) || other == strand)
					continue;
				sum += (1.0f - d / (reach * reach)) * (1.0f - d / (reach * reach));
				for (j = 0; j < n && self->of[who[j]] != other; j++)
					;
				if (j < n && far[j] <= d)
					continue;
				if (j == n)
				{
					if (n < PARTNERS)
						n++;
					else if (far[PARTNERS - 1u] <= d)
						continue;
					j = n - 1u;
				}
				for (; j > 0 && far[j - 1u] > d; j--)
				{
					who[j] = who[j - 1u];
					far[j] = far[j - 1u];
				}
				who[j] = b;
				far[j] = d;
			}
		}
		self->dense[a] = sum;
		for (k = 0; k < n; k++)
		{
			const guint b = who[k], nodes = self->many[b / self->m], j = b % self->m;
			GroomPair   pair = { (guint) a, b, 0.0f, 0.0f, 0.0f, 0.0f };
			GroomV3     r = gv_sub (self->x[a], self->x[b]);
			gfloat      d, t, rest;

			/* on the piece before or after that node, whichever it is beside */
			if (j + 1u < nodes)
			{
				const GroomV3 e = gv_sub (self->x[b + 1u], self->x[b]);

				t = gv_dot (r, e) / MAX (square (e), 1e-12f);
				if (t > 0.0f)
				{
					pair.t = MIN (t, 1.0f);
					r = gv_mad (r, e, -pair.t);
				}
			}
			if (!(pair.t > 0.0f) && j > 0)
			{
				const GroomV3 e = gv_sub (self->x[b], self->x[b - 1u]), s = gv_sub (self->x[a], self->x[b - 1u]);

				t = CLAMP (gv_dot (s, e) / MAX (square (e), 1e-12f), 0.0f, 1.0f);
				pair.b = b - 1u;
				pair.t = t;
				r = gv_mad (s, e, -t);
			}
			d = gv_len (r);
			/* those that were combed closer than a lock is wide may stay so */
			rest = gv_len (gv_sub (self->rest[a], gv_mix (self->rest[pair.b], self->rest[MIN (pair.b + 1u, (pair.b / self->m + 1u) * self->m - 1u)], pair.t))) * self->frame.scale;
			pair.room = MIN ((gfloat) laws->room, 0.9f * rest);
			{
				const gfloat ratio = self->dense_mean > 0.0f ? CLAMP (sum / MAX (MAX (self->dense_rest[a], self->dense_mean), 1e-6f), 0.0f, 2.0f) : 1.0f;

				/* two of the four are beside it, two before and behind.  What presses them
				 * goes by the third power of how dense they are (van Wyk) */
				const gfloat far_ = MAX (d, MAX ((gfloat) laws->room, 1e-4f));
				const gfloat much = (2.0f / (gfloat) PARTNERS) * ratio * ratio * ratio / far_ * (1.0f + ((gfloat) laws->rub_wet - 1.0f) * self->wet[strand]);

				pair.rub = (gfloat) laws->rub * much;
				pair.drags = (gfloat) laws->drags * much / far_;
			}
			g_array_append_val (self->pairs, pair);
		}
	}
}

void
_lrg_groom_solve_learn (GroomSolve      *self,
                        const GroomLaws *laws)
{
	const gsize all = (gsize) self->some * self->m;
	gfloat      mean = 0.0f, sum = 0.0f;
	guint       over = 0;
	gsize       i;

	self->dense_mean = 0.0f;
	self->reach = 0.0f;
	find_pairs (self, laws);
	/* long hair comes together from all of the head: as far as there are some ten beside each */
	for (;;)
	{
		const gfloat now = self->reach > 0.0f ? self->reach : (gfloat) MAX (1.2 * laws->apart, MAX (1.2 * laws->room, 0.004));

		mean = 0.0f;
		for (i = 0; i < all; i++)
			mean += self->dense[i] / (gfloat) all;
		if (mean < 3.0f || now < 0.004f)
			break;
		self->reach = 0.8f * now;
		find_pairs (self, laws);
	}
	mean = 0.0f;
	memcpy (self->dense_rest, self->dense, all * sizeof *self->dense);
	for (i = 0; i < all; i++)
		mean += self->dense[i] / (gfloat) all;
	/* where hair lies on hair: the denser half */
	for (i = 0; i < all; i++)
		if (self->dense[i] > mean)
		{
			sum += self->dense[i];
			over++;
		}
	self->dense_mean = over > 0 ? sum / (gfloat) over : 0.0f;
}

/* ==========================================================================
 * A step
 * ========================================================================== */

void
_lrg_groom_solve_ask (GroomSolve       *self,
                      const GroomFrame *frame,
                      gfloat            dt,
                      GroomSpots       *spots)
{
	const guint  per = 2u * self->m - 1u;
	const GroomV3 went = gv_sub (frame->at, self->frame.at);
	const GroomQ by = gq_mul (frame->turn, gq_back (self->frame.turn));
	const GroomV3 from = gv ((gfloat) (self->frame.at.x - self->origin[0]), (gfloat) (self->frame.at.y - self->origin[1]), (gfloat) (self->frame.at.z - self->origin[2]));
	guint        i, j, k;

	if (spots->points == NULL)
	{
		spots->n = self->n * per;
		spots->per = per;
		spots->points = g_new0 (gfloat, (gsize) spots->n * 3);
		spots->from = g_new0 (gfloat, (gsize) spots->n * 3);
		spots->reach = g_new0 (gfloat, spots->n);
		spots->touches = g_new0 (GroomTouch, (gsize) spots->n * GROOM_TOUCHES);
		spots->over = g_new0 (gfloat, (gsize) spots->n * GROOM_TOUCHES);
		spots->many = g_new0 (guint8, spots->n);
		spots->last = g_new0 (GroomV3, spots->n);
	}
	spots->n = self->some * per;
	for (k = 0; k < 3; k++)
	{
		spots->low[k] = G_MAXFLOAT;
		spots->high[k] = -G_MAXFLOAT;
	}
	for (i = 0; i < spots->n; i++)
		spots->last[i] = spots->many[i] > 0 ? spots->touches[(gsize) i * GROOM_TOUCHES].normal : gv (0.0f, 0.0f, 0.0f);
	memset (spots->many, 0, spots->n);
	spots->turn++;
	for (i = 0; i < self->some; i++)
		for (j = 0; j < per; j++)
		{
			const guint   nodes = self->many[i];
			const gsize   a = (gsize) i * self->m + MIN (j / 2u, nodes - 1u), b = (gsize) i * self->m + MIN ((j + 1u) / 2u, nodes - 1u);
			const guint   at = i * per + j;
			const GroomV3 p = gv_mix (self->x[a], self->x[b], 0.5f);
			/* as it flies on by itself, and as the skin takes it along: somewhere between */
			const GroomV3 off = gv_sub (p, from);
			const GroomV3 taken = gv_add (gv_sub (gq_turn (by, off), off), went);
			const GroomV3 own = gv_scale (gv_mix (self->v[a], self->v[b], 0.5f), dt);
			const GroomV3 next = gv_mad (p, gv_add (own, taken), 0.5f);
			gfloat       *out = spots->points + (gsize) at * 3;

			out[0] = (gfloat) (next.x + self->origin[0]);
			out[1] = (gfloat) (next.y + self->origin[1]);
			out[2] = (gfloat) (next.z + self->origin[2]);
			spots->from[(gsize) at * 3] = (gfloat) (p.x + self->origin[0]);
			spots->from[(gsize) at * 3 + 1] = (gfloat) (p.y + self->origin[1]);
			spots->from[(gsize) at * 3 + 2] = (gfloat) (p.z + self->origin[2]);
			/* those that follow a guide are as far from it as this */
			spots->reach[at] = 0.045f + 0.6f * (gv_len (own) + gv_len (taken));
			for (k = 0; k < 3; k++)
			{
				spots->low[k] = MIN (spots->low[k], out[k] - spots->reach[at]);
				spots->high[k] = MAX (spots->high[k], out[k] + spots->reach[at]);
			}
		}
}

typedef struct
{
	gfloat     all;          /* s, of the whole step */
	GroomFrame frame;        /* of the skin at the end of this part, from the origin */
	GroomFrame before;
	GroomQ     by;           /* turned since */
	GroomV3    down;
	GroomV3    down_own;     /* in the space of the skin, how much of it is as at rest */
	gfloat     upright;
	gfloat     h;
	gfloat     left;         /* s to the end of the step */
} Part;

/* Dry friction: takes away as much of @slid as @most allows. */
static inline GroomV3
stop (GroomV3 slid,
      gfloat  most)
{
	const gfloat l = gv_len (slid);

	return l <= most ? slid : gv_scale (slid, most / l);
}

/* The same between hairs, where a share of what is left goes as well: @drags is how much
 * of it for each that stays. */
static inline GroomV3
rub_off (GroomV3 slid,
         gfloat  most,
         gfloat  drags)
{
	const gfloat l = gv_len (slid);

	return l <= most ? slid : gv_scale (slid, (most + (l - most) * drags / (1.0f + drags)) / l);
}

static void
fly (GroomSolve      *self,
     const GroomLaws *laws,
     const Part      *part,
     guint            strand)
{
	const guint nodes = self->many[strand];
	const gsize first = (gsize) strand * self->m;
	guint       j;

	for (j = 0; j < nodes; j++)
	{
		const gsize   i = first + j;
		const GroomV3 style = in_frame (&part->frame, self->rest[i]);
		GroomV3       a, v, away;
		gfloat        far;

		self->was[i] = self->x[i];
		if (j == 0)
		{
			self->x[i] = style;
			continue;
		}
		away = gv_sub (style, self->x[i]);
		far = gv_len (away);
		a = gv_add (part->down, gv_add (self->push[i], self->air[i]));
		if (part->upright > 0.0f)
		{
			/* What it does is the slope of a potential, the work against it times how much of it
			 * is left there: one that only got weaker with the way would drive hair round in
			 * circles for ever. */
			const GroomV3 up = gv_scale (gq_turn (part->frame.turn, self->carried[i]), part->upright * (gfloat) laws->comb);
			const gfloat  t = CLAMP ((far - SAG_FROM) / (SAG_TO - SAG_FROM), 0.0f, 1.0f);

			a = gv_mad (a, up, 1.0f - t * t * (3.0f - 2.0f * t));
			if (t > 0.0f && t < 1.0f)
				a = gv_mad (a, away, gv_dot (up, away) * -6.0f * t * (1.0f - t) / ((SAG_TO - SAG_FROM) * far));
		}
		if (self->hold[i] > 0.0f && far > 1e-6f)
			a = gv_mad (a, away, self->hold[i] * MIN (far / HOLD_WAY, 1.0f) / far);
		v = gv_mad (self->v[i], a, part->h);
		/* drag, across the hair and along it, however hard it blows */
		{
			const GroomV3 e = gv_unit_or (gv_sub (self->x[i], self->x[i - 1]), self->ways[i]);
			const gfloat  along = gv_dot (v, e);
			const GroomV3 across = gv_mad (v, e, -along);

			v = gv_mad (gv_scale (across, 1.0f / (1.0f + part->h * self->hold_air[2 * i])), e, along / (1.0f + part->h * self->hold_air[2 * i + 1]));
		}
		far = gv_len (v);
		if (far > FASTEST)
			v = gv_scale (v, FASTEST / far);
		self->x[i] = gv_mad (self->x[i], v, part->h);
		if (self->bound[i] > 0.0f)
			self->x[i] = gv_mix (self->x[i], style, self->bound[i]);
	}
}

/* Bending of the hair, from the root on, and what lies beside it rubbing along it.  At each
 * node a hair remembers how much it is bent there, not to which side: for that one would have
 * to know how it is twisted, and one that is taken to know it moves for ever. */
static void
bend (GroomSolve      *self,
      const GroomLaws *laws,
      const Part      *part,
      guint            strand)
{
	const guint  nodes = self->many[strand];
	const gsize  first = (gsize) strand * self->m;
	const gfloat line = (gfloat) laws->line * self->heavy[strand];
	const gfloat stiff = (gfloat) laws->bends * self->stiff[strand] * part->h * part->h;
	const gfloat more = 1.0f + ((gfloat) laws->rub_wet - 1.0f) * self->wet[strand];
	const gfloat rub = (gfloat) laws->rub * more * part->h * part->h, drags = (gfloat) laws->drags * more * part->h;
	GroomV3      last = gq_turn (part->frame.turn, self->ways[first]);
	gfloat       before = 0.0f;
	guint        j;

	for (j = 0; j + 1 < nodes; j++)
	{
		const gsize   i = first + j;
		const gfloat  l = MAX (self->length[i], 1e-5f), by = 1.0f / l;
		const gfloat  mass = line * l;
		const gfloat  w0 = weight_of (j, nodes) / mass, w1 = weight_of (j + 1, nodes) / mass, wb = j > 1 ? 1.0f / mass : 0.0f;
		const gfloat  other = j > 0 ? 1.0f / before : 0.0f;
		const gfloat  w = w1 * by * by + w0 * (by + other) * (by + other) + wb * other * other;
		/* half a piece to where it is clamped */
		const gfloat  soft = 0.5f * (l + before) / MAX (stiff, 1e-30f);
		GroomV3       e = gv_scale (gv_sub (self->x[i + 1], self->x[i]), by), went, to = last, s, back;

		if (self->kink[2 * i + 1] > 0.02f)
		{
			const GroomV3 aside = gv_reject (e, last);
			const gfloat  much = gv_len (aside), sine = self->kink[2 * i + 1];

			/* one that is straight for a moment has no side to bend to */
			to = gv_mad (gv_scale (last, self->kink[2 * i]), aside, sine / MAX (much, 0.3f * sine));
		}
		s = gv_scale (gv_sub (e, to), -1.0f / (w + soft));
		back = self->kink[2 * i + 1] > 0.02f ? gv_carry (s, gv_unit_or (to, last), last) : s;
		self->x[i + 1] = gv_mad (self->x[i + 1], s, w1 * by);
		self->x[i] = gv_sub (gv_mad (self->x[i], s, -w0 * by), gv_scale (back, w0 * other));
		if (j > 0)
			self->x[i - 1] = gv_mad (self->x[i - 1], back, wb * other);
		/* Hairs that lie side by side slide along each other when they bend: all of a lock is
		 * sheared by the angle to its root.  On a piece that is a couple. */
		e = gv_sub (self->x[i + 1], self->x[i]);
		last = gv_unit_or (e, last);
		went = gv_reject (gv_sub (e, gq_turn (part->by, gv_sub (self->was[i + 1], self->was[i]))), last);
		{
			const gfloat both = weight_of (j, nodes) + weight_of (j + 1, nodes), fast = gv_len (went) * by / part->h;

			/* faster than FAST_SHEAR it holds on no better (a guess) */
			went = rub_off (went, rub * by * both, drags * both * by * by / (1.0f + fast / FAST_SHEAR));
			self->x[i + 1] = gv_mad (self->x[i + 1], went, -weight_of (j + 1, nodes) / both);
			self->x[i] = gv_mad (self->x[i], went, weight_of (j, nodes) / both);
		}
		before = l;
	}
}

static void
rub_and_push (GroomSolve      *self,
              const GroomLaws *laws,
              const Part      *part)
{
	const gfloat hh = part->h * part->h;
	guint        i;

	for (i = 0; i < self->pairs->len; i++)
	{
		const GroomPair *pair = &g_array_index (self->pairs, GroomPair, i);
		const guint      sa = self->of[pair->a], sb = self->of[pair->b], nodes = self->many[sb], ja = pair->a - sa * self->m, jb = pair->b - sb * self->m;
		const guint      next = jb + 1u < nodes ? pair->b + 1u : pair->b;
		/* what is fastened gives no way */
		const gfloat     wa = weight_of (ja, self->many[sa]) * (1.0f - self->bound[pair->a]);
		const gfloat     w0 = weight_of (jb, nodes) * (1.0f - pair->t) * (1.0f - self->bound[pair->b]), w1 = next != pair->b ? weight_of (jb + 1u, nodes) * pair->t * (1.0f - self->bound[next]) : 0.0f;
		const gfloat     w = wa + w0 * (1.0f - pair->t) + w1 * pair->t;
		const GroomV3    other = gv_mix (self->x[pair->b], self->x[next], pair->t), was = gv_mix (self->was[pair->b], self->was[next], pair->t);
		const GroomV3    way = gv_sub (self->x[pair->a], other), e = gv_unit_or (gv_sub (self->x[next], self->x[pair->b]), gv (0.0f, 1.0f, 0.0f));
		GroomV3          slid = gv_sub (gv_sub (self->x[pair->a], self->was[pair->a]), gv_sub (other, was));
		const gfloat     d = gv_len (way);
		GroomV3          by;

		if (!(w > 1e-3f))
			continue;
		/* along each other they rub by how they bend, see bend () */
		slid = gv_reject (slid, e);
		by = gv_scale (rub_off (slid, pair->rub * hh * w, pair->drags * part->h * w), -1.0f);
		/* what is tied up together has its distance from that */
		if (d < pair->room && d > 1e-6f && !(self->tail[pair->a] != 0 && self->tail[pair->a] == self->tail[pair->b]))
		{
			/* two locks in the room of one are twice as dense, and pressed together by the
			 * third power of that */
			const gfloat ratio = 2.0f - d / pair->room;
			const gfloat push = (gfloat) laws->press / MAX (pair->room, 1e-4f) * (ratio * ratio * ratio - 1.0f) * hh * w;

			by = gv_mad (by, way, MIN (push, 0.2f * (pair->room - d)) / d);
		}
		by = gv_scale (by, 1.0f / w);
		self->x[pair->a] = gv_mad (self->x[pair->a], by, wa);
		self->x[pair->b] = gv_mad (self->x[pair->b], by, -w0);
		if (next != pair->b)
			self->x[next] = gv_mad (self->x[next], by, -w1);
	}
}

static void
keep_lengths (GroomSolve *self,
              guint       strand,
              guint       looks)
{
	const guint nodes = self->many[strand];
	GroomV3    *x = self->x + (gsize) strand * self->m;
	gfloat      w[64], wrong[64];
	GroomV3     u[64], d[64];
	guint       j;

	for (j = 0; j < nodes; j++)
		w[j] = weight_of (j, nodes);
	while (looks-- > 0)
	{
		gfloat most = 0.0f;

		for (j = 0; j + 1 < nodes; j++)
		{
			const GroomV3 e = gv_sub (x[j + 1], x[j]);
			const gfloat  l = gv_len (e), is = self->length[(gsize) strand * self->m + j];

			u[j] = l > 1e-9f ? gv_scale (e, 1.0f / l) : gq_turn (self->turn[(gsize) strand * self->m + j], self->ways[(gsize) strand * self->m + j]);
			wrong[j] = l - is;
			most = MAX (most, fabsf (wrong[j]) / MAX (is, 1e-6f));
		}
		if (most < 2e-4f)
			break;
		solve_band (u, w, wrong, nodes - 1u, d);
		for (j = 1; j < nodes; j++)
			x[j] = gv_add (x[j], d[j]);
	}
}

/* whether a strand is longer than it is by more than 1 % */
static gboolean
too_long (const GroomSolve *self,
          guint             strand)
{
	const GroomV3 *x = self->x + (gsize) strand * self->m;
	const gfloat  *length = self->length + (gsize) strand * self->m;
	gfloat         is = 0.0f, was = 0.0f;
	guint          j;

	for (j = 0; j + 1 < self->many[strand]; j++)
	{
		is += gv_len (gv_sub (x[j + 1], x[j]));
		was += length[j];
	}
	return is > 1.01f * was;
}

/* Puts a place of a strand, a node or the middle of a piece, elsewhere by @d. */
static inline void
shift_spot (GroomSolve *self,
            GroomV3    *x,
            gsize       a,
            gsize       b,
            GroomV3     d)
{
	const guint  j = (guint) (a % self->m);
	const gfloat wa = j > 0 ? 1.0f : 0.0f, wb = 1.0f;

	if (a == b)
		x[a] = gv_add (x[a], d);
	else
	{
		/* both ends alike; beside the root all of it is on the far end */
		const gfloat w = 0.5f * (wa + wb);

		x[a] = gv_mad (x[a], d, wa / w);
		x[b] = gv_mad (x[b], d, wb / w);
	}
}

static void
touch_all (GroomSolve        *self,
           const GroomLaws   *laws,
           const Part        *part,
           const GroomField3 *field,
           const GroomSpots  *spots,
           const gfloat      *safe,       /* m that each place may go without a look at the skin */
           gfloat            *went,       /* and how far it has gone */
           guint8            *met,        /* whether it met something in this part */
           guint              strand,
           gboolean           rubs)
{
	const guint   nodes = self->many[strand], per = 2u * self->m - 1u;
	const gsize   first = (gsize) strand * self->m;
	const GroomQ  back = gq_back (part->frame.turn);
	guint         i, t;

	for (i = 1; i + 1 < 2u * nodes; i++)
	{
		const gsize  a = first + i / 2u, b = first + (i + 1u) / 2u;
		const guint  spot = strand * per + i;
		const gfloat above = (gfloat) laws->above;
		GroomV3      p = gv_mix (self->x[a], self->x[b], 0.5f);
		GroomV3      was = gv_mix (self->was[a], self->was[b], 0.5f), pressed = gv (0.0f, 0.0f, 0.0f);
		const GroomV3 taken = gv_add (part->frame.at, gq_turn (part->by, gv_sub (was, part->before.at)));

		if (self->bound[a] >= 1.0f && self->bound[b] >= 1.0f)
			continue;
		/* a place beside one that was moved may be in something now, too */
		if (!rubs && !met[i] && !met[i - 1] && !(i + 2u < 2u * nodes && met[i + 1]))
			continue;
		if (rubs)
			met[i] = FALSE;
		for (t = 0; spots != NULL && t < spots->many[spot]; t++)
		{
			const GroomTouch *touch = spots->touches + (gsize) spot * GROOM_TOUCHES + t;
			/* where it is in this part of the step */
			const GroomV3     at = gv_mad (gv ((gfloat) (touch->at.x - self->origin[0]), (gfloat) (touch->at.y - self->origin[1]), (gfloat) (touch->at.z - self->origin[2])),
			                               touch->velocity, -part->left);
			GroomV3           n = touch->normal, slid;
			gfloat            deep;

			if (touch->radius > 0.0f)
			{
				const GroomV3 off = gv_sub (p, gv_mad (at, touch->normal, -touch->radius));

				n = gv_unit_or (off, touch->normal);
				deep = above + touch->radius - gv_dot (off, n);
			}
			else
				deep = above - gv_dot (gv_sub (p, at), n);
			/* One that was in it, or nearer than it should be, when the step began comes out at its
			 * leisure, however often it is asked: thrown out at once, what is caught at a collar
			 * would never come to rest.  What only now runs into it is stopped at once. */
			{
				const GroomV3 start = gv_load (spots->from + 3 * (gsize) spot);
				const GroomV3 then = gv_mad (touch->at, touch->velocity, -part->all);
				const gfloat  began = touch->radius > 0.0f ?
				                      gv_len (gv_sub (start, gv_mad (then, touch->normal, -touch->radius))) - touch->radius :
				                      gv_dot (gv_sub (start, then), touch->normal);

				/* It lies across an edge, and what was the way out a step ago is the way in now:
				 * until that is settled it goes nowhere but along. */
				if (began < 0.0f && gv_dot (touch->normal, spots->last[spot]) < 0.0f)
				{
					met[i] = CAUGHT;
					if (rubs)
					{
						slid = gv_sub (gv_mad (was, touch->velocity, part->h), p);
						p = gv_add (p, slid);
						shift_spot (self, self->x, a, b, slid);
					}
					continue;
				}
				if (began < 0.0f)
					met[i] = CAUGHT;
				deep -= MAX (above - began - COMES_OUT * (part->all - part->left), 0.0f);
			}
			if (!(deep > 0.0f))
				continue;
			self->deepest = MAX (self->deepest, deep);
			met[i] = MAX (met[i], TRUE);
			pressed = gv_add (pressed, n);
			p = gv_mad (p, n, deep);
			shift_spot (self, self->x, a, b, gv_scale (n, deep));
			/* what stops it is a push; what only takes it out of there is no speed */
			{
				const gfloat came = gv_dot (gv_mad (gv_sub (p, was), touch->velocity, -part->h), n);

				if (came > 0.0f)
					shift_spot (self, self->was, a, b, gv_scale (n, MIN (came, deep)));
			}
			if (!rubs)
				continue;
			was = gv_mix (self->was[a], self->was[b], 0.5f);
			slid = gv_reject (gv_mad (gv_sub (p, was), touch->velocity, -part->h), n);
			slid = gv_scale (stop (slid, touch->grip * deep), -1.0f);
			p = gv_add (p, slid);
			shift_spot (self, self->x, a, b, slid);
		}
		/* the skin it grew on, last: nothing gets into that */
		if (field->data != NULL)
		{
			const GroomV3 moved = gv_sub (p, gv_add (part->frame.at, gq_turn (part->by, gv_sub (was, part->before.at))));
			const gfloat  keep = MIN (above, self->clear[2u * first + i]);
			gfloat        skin[4], deep;
			GroomV3       n, slid;

			if (rubs)
				went[i] += gv_len (moved);
			if (went[i] < safe[i])
				continue;
			if (!_lrg_groom_field_at (field, gv_scale (gq_turn (back, gv_sub (p, part->frame.at)), 1.0f / part->frame.scale), skin))
				continue;
			deep = keep - skin[3] * part->frame.scale;
			if (!(deep > 0.0f))
				continue;
			met[i] = MAX (met[i], TRUE);
			n = gq_turn (part->frame.turn, gv_unit_or (gv_load (skin), gv (0.0f, 1.0f, 0.0f)));
			if (rubs && gv_dot (pressed, n) < -0.3f)
			{
				/* Caught between the head and a pillow, or a hand: it goes neither to and fro nor
				 * out at the side, but where the head goes. */
				shift_spot (self, self->x, a, b, gv_sub (taken, p));
				continue;
			}
			shift_spot (self, self->x, a, b, gv_scale (n, deep));
			{
				const gfloat came = gv_dot (moved, n) + deep;

				if (came > 0.0f)
					shift_spot (self, self->was, a, b, gv_scale (n, MIN (came, deep)));
			}
			if (!rubs)
				continue;
			slid = gv_reject (gv_mad (moved, n, deep), n);
			shift_spot (self, self->x, a, b, gv_scale (stop (slid, (gfloat) laws->grip * deep), -1.0f));
		}
	}
}

/* Tails and braids: hair that is tied up is one mass.  Each slice of it keeps its shape about its
 * middle, turned as the tail is there, as firmly as it is held at that place: at once round,
 * and open towards the ends.  What it does to one hair the others do back. */
static void
keep_slices (GroomSolve *self,
             const Part *part,
             guint32     tail)
{
	const guint slices = self->m;
	guint       j, i;

	for (j = 1; j < slices; j++)
	{
		GroomV3 middle = gv (0.0f, 0.0f, 0.0f), combed = middle, way = middle, was = middle;
		GroomQ  turn;
		guint   n = 0;

		for (i = 0; i < self->some; i++)
		{
			const gsize at = (gsize) i * self->m + j;

			if (self->tail[at] != tail || j >= self->many[i])
				continue;
			middle = gv_add (middle, self->x[at]);
			combed = gv_add (combed, self->rest[at]);
			way = gv_add (way, gv_sub (self->x[at], self->x[at - 1u]));
			was = gv_add (was, gv_sub (self->rest[at], self->rest[at - 1u]));
			n++;
		}
		if (n < 3)
			continue;
		middle = gv_scale (middle, 1.0f / (gfloat) n);
		combed = gv_scale (combed, 1.0f / (gfloat) n);
		was = gv_unit_or (gq_turn (part->frame.turn, was), gv (0.0f, -1.0f, 0.0f));
		way = gv_unit_or (way, was);
		turn = gq_unit (gq_mul (gq_between (was, way), part->frame.turn));
		for (i = 0; i < self->some; i++)
		{
			const gsize at = (gsize) i * self->m + j;
			GroomV3     to;

			if (self->tail[at] != tail || j >= self->many[i])
				continue;
			to = gv_add (middle, gv_scale (gq_turn (turn, gv_sub (self->rest[at], combed)), part->frame.scale));
			to = gv_sub (to, self->x[at]);
			/* a braid cannot slide along itself; the hairs of a tail can, and are not of one
			 * length: a slice as thick as that differs would make a stick of it */
			self->x[at] = gv_mad (self->x[at], self->tail_on[at] < 1.0f ? gv_reject (to, way) : to, 0.35f * self->tail_on[at]);
		}
	}
}

void
_lrg_groom_solve_thin (GroomSolve      *self,
                       guint            some,
                       const GroomLaws *laws)
{
	const guint half = self->m / 2u;
	GroomV3    *x = self->x;
	guint       i, k;

	some = CLAMP (some, 1u, self->n);
	if (some == self->some)
		return;
	self->some = some;
	for (i = some; i < self->n; i++)
	{
		gfloat best = G_MAXFLOAT;

		for (k = 0; k < some; k++)
		{
			const GroomV3 at_root = gv_sub (self->rest[(gsize) i * self->m], self->rest[(gsize) k * self->m]);
			const GroomV3 below = gv_sub (self->rest[(gsize) i * self->m + half], self->rest[(gsize) k * self->m + half]);
			const gfloat  d = square (at_root) + square (below);

			if (d < best)
			{
				best = d;
				self->lead[i] = k;
			}
		}
	}
	/* fewer stand for as many: how dense they are is learned anew, as they were combed */
	self->x = self->rest;
	_lrg_groom_solve_learn (self, laws);
	self->x = x;
	g_array_set_size (self->pairs, 0);
	self->paired = 0;
}

/* The strands that are not worked out go to where they were combed beside their lead, turned
 * with it; not at once, or hair would jump when somebody comes near. */
static void
lay_beside (GroomSolve       *self,
            const GroomFrame *frame,
            gfloat            dt)
{
	const GroomQ by = gq_mul (frame->turn, gq_back (self->frame.turn));
	guint        i, j;

	for (i = self->some; i < self->n; i++)
	{
		const gsize to = (gsize) i * self->m, from = (gsize) self->lead[i] * self->m;
		const guint nodes = self->many[self->lead[i]];

		self->x[to] = in_frame (frame, self->rest[to]);
		self->v[to] = gv (0.0f, 0.0f, 0.0f);
		for (j = 1; j < self->m; j++)
		{
			const guint   at = MIN (j, nodes - 1u);
			const GroomQ  before = self->turn[from + at - 1u];
			const GroomV3 off = gv_scale (gv_sub (self->rest[to + j], self->rest[from + at]), frame->scale);
			/* its turn is that of the step before, taken along */
			const GroomV3 want = gv_add (self->x[from + at], gq_turn (gq_mul (by, before), off));
			const GroomV3 was = gv_add (frame->at, gq_turn (by, gv_sub (self->x[to + j], gv ((gfloat) (self->frame.at.x - self->origin[0]), (gfloat) (self->frame.at.y - self->origin[1]), (gfloat) (self->frame.at.z - self->origin[2])))));

			self->v[to + j] = self->v[from + at];
			self->x[to + j] = gv_mix (was, want, MIN (12.0f * dt, 1.0f));
		}
	}
}

void
_lrg_groom_solve_step (GroomSolve        *self,
                       const GroomFrame  *frame,
                       const GroomLaws   *laws,
                       const GroomField3 *field,
                       const GroomSpots  *spots,
                       gfloat             dt)
{
	const guint        parts = MAX (laws->parts, 1u), per = 2u * self->m - 1u;
	const gsize        all = (gsize) self->n * self->m, some = (gsize) self->some * self->m;
	g_autofree gfloat *safe = g_new0 (gfloat, (gsize) self->n * per), *went = g_new0 (gfloat, (gsize) self->n * per);
	g_autofree guint8 *met = g_new0 (guint8, (gsize) self->n * per);
	g_autofree GroomV3 *began = NULL;
	GroomFrame         from = self->frame, now = *frame;
	const GroomV3      down = gv ((gfloat) laws->gravity[0], (gfloat) laws->gravity[1], (gfloat) laws->gravity[2]);
	const gfloat       pull = MAX (gv_len (down), 1e-6f);
	Part               part;
	GroomQ             back;
	guint              s, i, j;
	guint32            tails = 0, tail;
	gsize              a;

	/* all of it from where the skin will be: far from the middle of the world numbers are coarse */
	{
		const GroomV3 off = gv ((gfloat) (self->origin[0] - frame->at.x), (gfloat) (self->origin[1] - frame->at.y), (gfloat) (self->origin[2] - frame->at.z));

		if (gv_dot (off, off) > 0.0f)
			for (a = 0; a < all; a++)
				self->x[a] = gv_add (self->x[a], off);
		self->origin[0] = frame->at.x;
		self->origin[1] = frame->at.y;
		self->origin[2] = frame->at.z;
	}
	began = g_memdup2 (self->x, some * sizeof *self->x);
	from.at = gv_sub (from.at, frame->at);
	now.at = gv (0.0f, 0.0f, 0.0f);
	/* the short way round */
	if (from.turn.x * now.turn.x + from.turn.y * now.turn.y + from.turn.z * now.turn.z + from.turn.w * now.turn.w < 0.0f)
	{
		now.turn.x = -now.turn.x;
		now.turn.y = -now.turn.y;
		now.turn.z = -now.turn.z;
		now.turn.w = -now.turn.w;
	}
	/* who is beside whom changes slowly */
	if (self->paired == 0 || self->pairs->len == 0)
		find_pairs (self, laws);
	self->paired = (self->paired + 1u) % PAIRED;
	for (a = 0; a < some; a++)
		tails = MAX (tails, self->tail[a]);
	/* places that are far from the skin need no look at it in each part */
	back = gq_back (from.turn);
	for (i = 0; field->data != NULL && i < self->some; i++)
		for (j = 1; j + 1 < 2u * self->many[i]; j++)
		{
			const GroomV3 p = gv_mix (self->x[(gsize) i * self->m + j / 2u], self->x[(gsize) i * self->m + (j + 1u) / 2u], 0.5f);
			gfloat        skin[4];

			safe[i * per + j] = _lrg_groom_field_at (field, gv_scale (gq_turn (back, gv_sub (p, from.at)), 1.0f / from.scale), skin) ?
			                    0.7f * (skin[3] * from.scale - (gfloat) laws->above) - 0.004f : 0.0f;
		}
	part.h = dt / (gfloat) parts;
	part.down = down;
	part.all = dt;
	part.before = from;
	self->deepest = 0.0f;
	for (s = 0; s < parts; s++)
	{
		const gfloat f = (gfloat) (s + 1u) / (gfloat) parts;
		GroomQ       q;
		guint        t;

		q.x = from.turn.x + (now.turn.x - from.turn.x) * f;
		q.y = from.turn.y + (now.turn.y - from.turn.y) * f;
		q.z = from.turn.z + (now.turn.z - from.turn.z) * f;
		q.w = from.turn.w + (now.turn.w - from.turn.w) * f;
		part.frame.turn = gq_unit (q);
		part.frame.at = gv_mix (from.at, now.at, f);
		part.frame.scale = now.scale;
		part.by = gq_mul (part.frame.turn, gq_back (part.before.turn));
		part.left = dt * (1.0f - f);
		part.down_own = gq_turn (gq_back (part.frame.turn), down);
		/* upside down the hair below carries nothing */
		part.upright = CLAMP (gv_dot (part.down_own, self->down_rest) / (pull * pull), 0.0f, 1.0f);
		for (i = 0; i < self->some; i++)
		{
			fly (self, laws, &part, i);
			/* what hangs is held first: friction is only on what moves in the end */
			keep_lengths (self, i, 1);
			bend (self, laws, &part, i);
		}
		rub_and_push (self, laws, &part);
		for (tail = 1; tail <= tails; tail++)
			keep_slices (self, &part, tail);
		for (i = 0; i < self->some; i++)
		{
			keep_lengths (self, i, 1);
			touch_all (self, laws, &part, field, spots, safe + (gsize) i * per, went + (gsize) i * per, met + (gsize) i * per, i, TRUE);
			keep_lengths (self, i, 2);
			touch_all (self, laws, &part, field, spots, safe + (gsize) i * per, went + (gsize) i * per, met + (gsize) i * per, i, FALSE);
			/* what is wedged in, as in a collar, takes more turns to find a way that is no longer than it is */
			for (t = 0; t < WEDGED && too_long (self, i); t++)
			{
				keep_lengths (self, i, 2);
				touch_all (self, laws, &part, field, spots, safe + (gsize) i * per, went + (gsize) i * per, met + (gsize) i * per, i, FALSE);
			}
		}
		self->fastest = 0.0f;
		for (a = 0; a < some; a++)
		{
			gfloat fast;

			if (a % self->m >= self->many[a / self->m])
			{
				/* what was cut off: where it ends now */
				self->x[a] = self->x[a - 1];
				self->v[a] = self->v[a - 1];
				continue;
			}
			if (self->bound[a] >= 1.0f)
				self->x[a] = in_frame (&part.frame, self->rest[a]);
			self->v[a] = gv_scale (gv_sub (self->x[a], self->was[a]), 1.0f / part.h);
			/* what is caught gets no swing from being let out: it goes with the head */
			{
				const guint8 *at = met + (a / self->m) * per + 2u * (a % self->m);
				const guint   j_own = (guint) (a % self->m);

				if (j_own > 0 && (at[0] == CAUGHT || at[-1] == CAUGHT || (j_own + 1u < self->many[a / self->m] && at[1] == CAUGHT)))
					self->v[a] = gv_scale (gv_sub (gv_add (part.frame.at, gq_turn (part.by, gv_sub (self->x[a], part.before.at))), self->x[a]), 1.0f / part.h);
			}
			fast = gv_dot (self->v[a], self->v[a]);
			if (!isfinite (fast))
			{
				self->x[a] = in_frame (&part.frame, self->rest[a]);
				self->v[a] = gv (0.0f, 0.0f, 0.0f);
				fast = 0.0f;
			}
			self->fastest = MAX (self->fastest, fast);
		}
		self->fastest = sqrtf (self->fastest);
		part.before = part.frame;
	}
	/* how fast it went beside the head, over all of the step */
	{
		const GroomQ by = gq_mul (now.turn, gq_back (from.turn));

		self->busy = 0.0f;
		for (a = 0; a < some; a++)
		{
			const GroomV3 beside = gv_sub (self->x[a], gv_add (now.at, gq_turn (by, gv_sub (began[a], from.at))));

			self->busy += gv_dot (beside, beside);
		}
		self->busy = sqrtf (self->busy / (gfloat) MAX (some, 1u)) / dt;
	}
	lay_beside (self, &part.frame, dt);
	/* what is handed on is turned as the hair lies in the end */
	for (i = 0; i < self->n; i++)
	{
		GroomQ turn = part.frame.turn;

		for (j = 0; j + 1u < self->many[i]; j++)
		{
			const gsize   at = (gsize) i * self->m + j;
			const GroomV3 to = gq_turn (turn, self->ways[at]);

			turn = gq_unit (gq_mul (gq_between (to, gv_unit_or (gv_sub (self->x[at + 1], self->x[at]), to)), turn));
			self->turn[at] = turn;
		}
		for (; j < self->m; j++)
			self->turn[(gsize) i * self->m + j] = turn;
	}
	self->frame = *frame;
}
