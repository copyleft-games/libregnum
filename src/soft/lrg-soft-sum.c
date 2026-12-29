/* lrg-soft-sum.c
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * All that acts on the corners of a cube as one matrix of 24 by 24, put together once for each look:
 * how stiff it is, turned as it is turned; what keeps its volume; the threads of a cover between
 * its corners; and whatever touches it.  A touch with a body has six columns beside it.  The rounds
 * of the solver, of which there are many for each look, then have a few long rows to go through and
 * nothing to look up.
 *
 * The clones for AVX2 give the same to the bit as the plain ones: they do not melt a product and a
 * sum into one.
 */

#include "config.h"

#include "lrg-soft-private.h"

/* clones need a loader that picks one (ifunc): GNU/Linux on x86-64, and not under the sanitizers, which
 * are not up yet when it picks */
#if defined (__x86_64__) && defined (__GNUC__) && !defined (__clang__) && defined (__gnu_linux__) && !defined (__SANITIZE_ADDRESS__) && !defined (__SANITIZE_THREAD__)
#define HOT __attribute__ ((optimize ("O3"), target_clones ("avx2", "default")))
#elif defined (__GNUC__) && !defined (__clang__)
#define HOT __attribute__ ((optimize ("O3")))
#else
#define HOT
#endif

/* eight by eight of a matrix of 24, rows for columns */
#if defined (__clang__)
static inline void
turn_over (const gfloat *from,
           gfloat       *to)
{
	guint i, k;

	for (i = 0; i < 8; i++)
		for (k = 0; k < 8; k++)
			to[24 * k + i] = from[24 * i + k];
}
#else
typedef gfloat Eight __attribute__ ((vector_size (32)));
typedef gint32 Which __attribute__ ((vector_size (32)));

static inline __attribute__ ((always_inline)) void
turn_over (const gfloat *from,
           gfloat       *to)
{
	static const Which low = { 0, 8, 1, 9, 4, 12, 5, 13 }, high = { 2, 10, 3, 11, 6, 14, 7, 15 };
	static const Which even = { 0, 1, 8, 9, 4, 5, 12, 13 }, odd = { 2, 3, 10, 11, 6, 7, 14, 15 };
	static const Which first = { 0, 1, 2, 3, 8, 9, 10, 11 }, last = { 4, 5, 6, 7, 12, 13, 14, 15 };
	Eight              r[8], a[8], b[8];
	guint              i;

	for (i = 0; i < 8; i++)
		memcpy (&r[i], from + 24 * i, sizeof r[i]);
	for (i = 0; i < 8; i += 2)
	{
		a[i] = __builtin_shuffle (r[i], r[i + 1], low);
		a[i + 1] = __builtin_shuffle (r[i], r[i + 1], high);
	}
	for (i = 0; i < 8; i += 4)
	{
		b[i] = __builtin_shuffle (a[i], a[i + 2], even);
		b[i + 1] = __builtin_shuffle (a[i], a[i + 2], odd);
		b[i + 2] = __builtin_shuffle (a[i + 1], a[i + 3], even);
		b[i + 3] = __builtin_shuffle (a[i + 1], a[i + 3], odd);
	}
	for (i = 0; i < 4; i++)
	{
		a[i] = __builtin_shuffle (b[i], b[i + 4], first);
		a[i + 4] = __builtin_shuffle (b[i], b[i + 4], last);
	}
	for (i = 0; i < 8; i++)
		memcpy (to + 24 * i, &a[i], sizeof a[i]);
}
#endif

/* R K R^T for the eight corners, times @by, and @full s s^T; all of it is symmetric */
HOT static void
turn_cube (const gfloat *cube,
           const gfloat *r,
           gfloat        by,
           const gfloat *swell,
           gfloat        full,
           gfloat       *out)
{
	gfloat rows[576] __attribute__ ((aligned (32))), over[576] __attribute__ ((aligned (32)));
	guint  i, a, k, m;

	for (i = 0; i < 24; i += 3)
		for (a = 0; a < 3; a++)
		{
			const gfloat  x = by * r[3 * a], y = by * r[3 * a + 1], z = by * r[3 * a + 2];
			const gfloat *from = cube + 24 * i;
			gfloat       *to = rows + 24 * (i + a);

			for (k = 0; k < 24; k++)
				to[k] = x * from[k] + y * from[24 + k] + z * from[48 + k];
		}
	for (m = 0; m < 24; m += 8)
		for (k = 0; k < 24; k += 8)
			turn_over (rows + 24 * m + k, over + 24 * k + m);
	for (i = 0; i < 24; i += 3)
		for (a = 0; a < 3; a++)
		{
			const gfloat  x = r[3 * a], y = r[3 * a + 1], z = r[3 * a + 2], s = full * swell[i + a];
			const gfloat *from = over + 24 * i;
			gfloat       *to = out + 24 * (i + a);

			for (k = 0; k < 24; k++)
				to[k] = x * from[k] + y * from[24 + k] + z * from[48 + k] + s * swell[k];
		}
}

/* w w^T by h */
HOT static void
add_touch (const gfloat  *w,
           const gdouble *h,
           gfloat        *out)
{
	gfloat row[3][24];
	guint  c, i, a, k;

	for (a = 0; a < 3; a++)
		for (c = 0; c < 8; c++)
			for (k = 0; k < 3; k++)
				row[a][3 * c + k] = w[c] * (gfloat) h[3 * a + k];
	for (i = 0; i < 8; i++)
		for (a = 0; a < 3; a++)
			for (k = 0; k < 24; k++)
				out[24 * (3 * i + a) + k] += w[i] * row[a][k];
}

HOT static void
times (const gfloat *m,
       const gfloat *v,
       gfloat       *out)
{
	guint i, k;

	for (k = 0; k < 24; k++)
		out[k] = m[k] * v[0];
	for (i = 1; i < 24; i++)
		for (k = 0; k < 24; k++)
			out[k] += m[24 * i + k] * v[i];
}

/* the six columns of a body beside a cube: what its going does to the corners, and back */
HOT static void
times_beside (const gfloat *m,
              const gfloat *v,
              const gfloat *q,
              gfloat       *out,
              gfloat       *back)
{
	guint i, k, j;

	for (i = 0; i < 6; i++)
	{
		gfloat part[8] = { 0.0f };

		for (k = 0; k < 24; k++)
			out[k] += m[24 * i + k] * q[i];
		for (k = 0; k < 24; k += 8)
			for (j = 0; j < 8; j++)
				part[j] += m[24 * i + k + j] * v[k + j];
		back[i] = ((part[0] + part[4]) + (part[1] + part[5])) + ((part[2] + part[6]) + (part[3] + part[7]));
	}
}

/* the push of a cube of stiffness 1 whose corners are off by @v */
void
_lrg_soft_body_push_cube (const LrgSoftBody *self,
                          const gfloat      *v,
                          gfloat            *out)
{
	times (self->whole_cube, v, out);
}

static gfloat *
matrix_of (const LrgSoftBody *self,
           guint              cell)
{
	/* 32 bytes, as wide as they are read */
	return (gfloat *) (((gsize) self->sums + 31u) & ~(gsize) 31u) + 576 * (gsize) cell;
}

void
_lrg_soft_body_sum (LrgSoftBody *self)
{
	const gfloat  by = (gfloat) (self->tame * self->numbers.stiffness * self->size * (1.0 + self->slow));
	const gfloat *fill = self->stuffed != NULL ? self->stuffed->brace : self->fill;
	guint         c, i, k, j;

	if (self->sums == NULL)
	{
		self->sums = g_malloc (576 * (gsize) self->n_cells * sizeof (gfloat) + 32u);
		self->first_beside = g_new (gint, self->n_cells);
		self->besides = g_array_new (FALSE, FALSE, sizeof (SoftBeside));
	}
	for (c = 0; c < self->n_cells; c++)
	{
		turn_cube (self->whole_cube, self->matrix + 9 * c, by * fill[c], self->swell + 24 * c, self->firm[c], matrix_of (self, c));
		self->first_beside[c] = -1;
	}
	g_array_set_size (self->besides, 0);
	for (i = 0; self->stuffed != NULL && i < self->stuffed->n_links; i++)
	{
		const SoftLink *link = &self->stuffed->links[i];
		gfloat         *m;

		if (!link->on || link->cell < 0)
			continue;
		m = matrix_of (self, (guint) link->cell);
		for (k = 0; k < 3; k++)
			for (j = 0; j < 3; j++)
			{
				const gfloat h = (gfloat) ((link->along - link->side) * link->way[k] * link->way[j] + (k == j ? link->side : 0.0));
				const guint  a = 3u * link->at[0], b = 3u * link->at[1];

				m[24 * (a + k) + a + j] += h;
				m[24 * (b + k) + b + j] += h;
				m[24 * (a + k) + b + j] -= h;
				m[24 * (b + k) + a + j] -= h;
			}
	}
}

void
_lrg_soft_body_sum_touch (LrgSoftBody   *self,
                          guint          cell,
                          const gfloat  *shares,
                          const gdouble *h,
                          guint          at,
                          const gdouble *arm)
{
	SoftBeside *beside = NULL;
	gdouble     way[6][3], push[3];
	gint        i;
	guint       k, c, j;

	add_touch (shares, h, matrix_of (self, cell));
	if (at == G_MAXUINT)
		return;
	for (i = self->first_beside[cell]; i >= 0; i = g_array_index (self->besides, SoftBeside, i).next)
		if (g_array_index (self->besides, SoftBeside, i).at == at)
			beside = &g_array_index (self->besides, SoftBeside, i);
	if (beside == NULL)
	{
		const SoftBeside empty = { at, self->first_beside[cell], { 0.0f } };

		self->first_beside[cell] = (gint) self->besides->len;
		g_array_append_val (self->besides, empty);
		beside = &g_array_index (self->besides, SoftBeside, self->besides->len - 1u);
	}
	/* how its place at @arm goes with each of its six */
	for (k = 0; k < 3; k++)
	{
		gdouble one[3] = { 0.0, 0.0, 0.0 };

		one[k] = 1.0;
		memcpy (way[k], one, sizeof one);
		soft_cross (one, arm, way[3 + k]);
	}
	for (k = 0; k < 6; k++)
	{
		soft_matrix_apply (h, way[k], push);
		for (c = 0; c < 8; c++)
			for (j = 0; j < 3; j++)
				beside->m[24 * k + 3 * c + j] -= shares[c] * (gfloat) push[j];
	}
}

void
_lrg_soft_body_sum_apply (const LrgSoftBody *self,
                          const gdouble     *all,
                          gdouble           *out)
{
	const gdouble *p = all + self->at;
	gdouble       *to = out + self->at;
	guint          c, k;
	gint           i;

	for (c = 0; c < self->n_cells; c++)
	{
		const guint *corners = self->cells + 8 * c;
		gfloat       v[24] __attribute__ ((aligned (32))), push[24] __attribute__ ((aligned (32)));

		for (k = 0; k < 8; k++)
		{
			const gdouble *q = p + 3 * corners[k];

			v[3 * k] = (gfloat) q[0];
			v[3 * k + 1] = (gfloat) q[1];
			v[3 * k + 2] = (gfloat) q[2];
		}
		times (matrix_of (self, c), v, push);
		for (i = self->first_beside[c]; i >= 0;)
		{
			const SoftBeside *beside = &g_array_index (self->besides, SoftBeside, i);
			gfloat            q[6], back[6];

			for (k = 0; k < 6; k++)
				q[k] = (gfloat) all[beside->at + k];
			times_beside (beside->m, v, q, push, back);
			for (k = 0; k < 6; k++)
				out[beside->at + k] += back[k];
			i = beside->next;
		}
		for (k = 0; k < 8; k++)
		{
			gdouble *t = to + 3 * corners[k];

			t[0] += push[3 * k];
			t[1] += push[3 * k + 1];
			t[2] += push[3 * k + 2];
		}
	}
}

/* what each corner has of all that by itself, for the preconditioner: after all touches */
void
_lrg_soft_body_sum_blocks (LrgSoftBody *self)
{
	guint c, k, i, j;

	for (c = 0; c < self->n_cells; c++)
	{
		const gfloat *m = matrix_of (self, c);

		for (k = 0; k < 8; k++)
		{
			gdouble *block = self->block + 9 * self->cells[8 * c + k];

			for (i = 0; i < 3; i++)
				for (j = 0; j < 3; j++)
					block[3 * i + j] += m[24 * (3 * k + i) + 3 * k + j];
		}
	}
}

/* ==== the rounds ==== */

/* in four lanes, whatever the machine has: always the same sum */
HOT gdouble
_lrg_soft_sum_products (const gdouble *a,
                        const gdouble *b,
                        guint          n)
{
	gdouble lane[4] = { 0.0, 0.0, 0.0, 0.0 };
	guint   i, k;

	for (i = 0; i + 4u <= n; i += 4u)
		for (k = 0; k < 4; k++)
			lane[k] += a[i + k] * b[i + k];
	for (; i < n; i++)
		lane[i & 3u] += a[i] * b[i];
	return (lane[0] + lane[2]) + (lane[1] + lane[3]);
}

/* x += by p, r -= by ap */
HOT void
_lrg_soft_go_on (gdouble       *x,
                 gdouble       *r,
                 const gdouble *p,
                 const gdouble *ap,
                 gdouble        by,
                 guint          n)
{
	guint i;

	for (i = 0; i < n; i++)
	{
		x[i] += by * p[i];
		r[i] -= by * ap[i];
	}
}

/* p = z + by p */
HOT void
_lrg_soft_turn_way (gdouble       *p,
                    const gdouble *z,
                    gdouble        by,
                    guint          n)
{
	guint i;

	for (i = 0; i < n; i++)
		p[i] = z[i] + by * p[i];
}

HOT gdouble
_lrg_soft_find_largest (const gdouble *a,
                        guint          n)
{
	gdouble lane[4] = { 0.0, 0.0, 0.0, 0.0 };
	guint   i, k;

	for (i = 0; i + 4u <= n; i += 4u)
		for (k = 0; k < 4; k++)
		{
			const gdouble v = a[i + k] < 0.0 ? -a[i + k] : a[i + k];

			lane[k] = v > lane[k] ? v : lane[k];
		}
	for (; i < n; i++)
		lane[0] = MAX (lane[0], fabs (a[i]));
	return MAX (MAX (lane[0], lane[1]), MAX (lane[2], lane[3]));
}

/* three by three for each corner */
HOT void
_lrg_soft_times_blocks (const gdouble *blocks,
                        const gdouble *r,
                        gdouble       *out,
                        guint          n)
{
	guint i;

	for (i = 0; i < n; i++)
	{
		const gdouble *b = blocks + 9 * i, x = r[3 * i], y = r[3 * i + 1], z = r[3 * i + 2];

		out[3 * i] = b[0] * x + b[1] * y + b[2] * z;
		out[3 * i + 1] = b[3] * x + b[4] * y + b[5] * z;
		out[3 * i + 2] = b[6] * x + b[7] * y + b[8] * z;
	}
}

/* what weighs, by b^-2 */
HOT void
_lrg_soft_add_weights (const gdouble *mass,
                       gdouble        by,
                       const gdouble *p,
                       gdouble       *out,
                       guint          n)
{
	guint i;

	for (i = 0; i < n; i++)
	{
		const gdouble m = mass[i] * by;

		out[3 * i] += m * p[3 * i];
		out[3 * i + 1] += m * p[3 * i + 1];
		out[3 * i + 2] += m * p[3 * i + 2];
	}
}
