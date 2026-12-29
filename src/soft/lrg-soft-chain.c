/* lrg-soft-chain.c
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The mechanics of one strand: a geometrically exact beam (Reissner, Simo) of two-node
 * pieces, each strained as at its middle, which makes a chain of 6 x 6 blocks that is
 * solved at once.
 *
 * Within a piece: R is the turn half way between its nodes, d = (x2 - x1) / l,
 *     stretch and shear  G = R^T d,          bend and twist  K = log (R1^T R2) / l.
 * With t the turn of a node by a small vector in the world and f = |K l|, u its axis:
 *     dG = R^T ((dx2 - dx1) / l + d x tm),   tm = (t1 + t2) / 2 - tan (f/4) / 2 u x (t2 - t1)
 *     dK = S R^T (t2 - t1) / l,              S = a I + (1 - a) u u^T, a = (f/2) / sin (f/2)
 * which is exact, so forces come from an energy and keep momentum and spin.
 */

#include "config.h"

#include "../core/lrg-detmath-private.h"
#include "lrg-soft-private.h"

/* ==== blocks ==== */

/* for the compiler to unroll where it knows how large they are */
#define UNROLL static inline __attribute__ ((always_inline))

UNROLL gboolean
factor (const gdouble *a,
        gdouble       *out,
        guint          n)
{
	guint i, j, k;

	for (i = 0; i < n; i++)
	{
		for (j = 0; j <= i; j++)
		{
			gdouble sum = a[n * i + j];

			for (k = 0; k < j; k++)
				sum -= out[n * i + k] * out[n * j + k];
			if (i != j)
				out[n * i + j] = sum * out[n * j + j];
			else if (sum > 0.0 && isfinite (sum))
				out[n * i + i] = 1.0 / sqrt (sum);     /* kept the other way up */
			else
				return FALSE;
		}
		for (; j < n; j++)
			out[n * i + j] = 0.0;
	}
	return TRUE;
}

gboolean
_lrg_soft_factor (const gdouble *a,
                  gdouble       *out,
                  guint          n)
{
	return factor (a, out, n);
}

UNROLL void
solve_down (const gdouble *l,
            guint          n,
            gdouble       *r,
            guint          columns)
{
	guint i, k, c;

	for (i = 0; i < n; i++)
	{
		for (k = 0; k < i; k++)
		{
			const gdouble by = l[n * i + k];

			for (c = 0; c < columns; c++)
				r[columns * i + c] -= by * r[columns * k + c];
		}
		for (c = 0; c < columns; c++)
			r[columns * i + c] *= l[n * i + i];
	}
}

UNROLL void
solve_up (const gdouble *l,
          guint          n,
          gdouble       *r,
          guint          columns)
{
	guint i, k, c;

	for (i = n; i-- > 0;)
	{
		for (k = i + 1u; k < n; k++)
		{
			const gdouble by = l[n * k + i];

			for (c = 0; c < columns; c++)
				r[columns * i + c] -= by * r[columns * k + c];
		}
		for (c = 0; c < columns; c++)
			r[columns * i + c] *= l[n * i + i];
	}
}

void
_lrg_soft_solve (const gdouble *l,
                 guint          n,
                 gdouble       *r,
                 guint          columns)
{
	solve_down (l, n, r, columns);
	solve_up (l, n, r, columns);
}

/* ==== one piece ==== */

typedef struct
{
	gdouble turn[9];         /* R */
	gdouble d[3];
	gdouble axis[3];         /* u, in the space of the piece */
	gdouble angle;
	gdouble strain[6];
} Piece;

static inline void
look_at_piece (const gdouble *x1,
               const gdouble *q1,
               const gdouble *x2,
               const gdouble *q2,
               gdouble        length,
               Piece         *out)
{
	const gdouble back[4] = { -q1[0], -q1[1], -q1[2], q1[3] };
	gdouble       between[4];
	gdouble       bend[3];
	gdouble       half[3];
	gdouble       by[4];
	gdouble       middle[4];
	guint         k;

	soft_quat_multiply (back, q2, between);
	soft_quat_log (between, bend);
	out->angle = soft_length (bend);
	for (k = 0; k < 3; k++)
	{
		half[k] = 0.5 * bend[k];
		out->axis[k] = out->angle > 1e-9 ? bend[k] / out->angle : 0.0;
		out->strain[3 + k] = bend[k] / length;
		out->d[k] = (x2[k] - x1[k]) / length;
	}
	soft_quat_exp (half, by);
	soft_quat_multiply (q1, by, middle);
	soft_quat_normalize (middle);
	soft_quat_to_matrix (middle, out->turn);
	soft_matrix_apply_back (out->turn, out->d, out->strain);
}

/* ==== getting ready ==== */

#define FOLDS (2.0)         /* radians between two nodes */
#define MOST_BENT (2.4)     /* that may stay */

/* Between two nodes a strand cannot be folded: at half a turn the way between them would jump
 * to the other side.  Up to 2 rad (or half a radian more than it is bent at rest) there is nothing; from
 * there it gets harder without end: U = c / l (angle - from)^3 / (pi - angle).  Thin hair in a
 * gust gets there, a wire that bends as wires do does not.  Gives U l / c, and its first and
 * second derivative. */
static inline gdouble
find_fold (const LrgSoftRods *self,
           guint              piece,
           gdouble            angle,
           gdouble           *out_first,
           gdouble           *out_second)
{
	const gdouble *made = self->made + 6 * piece, *set = self->set + 6 * piece;
	const gdouble  rest[3] = { made[3] + set[3], made[4] + set[4], made[5] + set[5] };
	const gdouble  from = CLAMP (soft_length (rest) * self->length[piece] + 0.5, FOLDS, 2.9);
	const gdouble  over = angle - from, left = MAX (G_PI - angle, 1e-6), by = over / left;

	*out_first = *out_second = 0.0;
	if (over <= 0.0)
		return 0.0;
	*out_first = over * by * (3.0 + by);
	*out_second = 2.0 * by * (3.0 + by * (3.0 + by));
	return over * over * by;
}

static inline gdouble
find_fold_firmness (const LrgSoftRods *self,
                    guint              piece)
{
	return MAX (self->stiff[6 * piece + 3], MAX (self->stiff[6 * piece + 4], self->stiff[6 * piece + 5]));
}

/* of the section half way along a piece: area and moments; [0] and [1] about x and y,
 * [2] about its own line */
static void
measure_section (const SoftStrand *strand,
                 gdouble           radius,
                 gdouble          *out_area,
                 gdouble          *out_moments)
{
	const gdouble a = radius * strand->flat;
	const gdouble b = radius;

	if (strand->boxed)
	{
		const gdouble s = b / a;

		*out_area = 4.0 * a * b;
		out_moments[0] = 4.0 / 3.0 * a * b * b * b;
		out_moments[1] = 4.0 / 3.0 * b * a * a * a;
		out_moments[2] = 16.0 * a * b * b * b * (1.0 / 3.0 - 0.21 * s * (1.0 - s * s * s * s / 12.0));
	}
	else
	{
		*out_area = G_PI * a * b;
		out_moments[0] = 0.25 * G_PI * a * b * b * b;
		out_moments[1] = 0.25 * G_PI * b * a * a * a;
		out_moments[2] = G_PI * a * a * a * b * b * b / (a * a + b * b);
	}
}

void
_lrg_soft_rods_refresh (LrgSoftRods *self)
{
	const SoftNumbers *m = &self->numbers;
	const gdouble      dense = m->density * (1.0 + m->wetness);
	guint              s, i, k;

	for (s = 0; s < self->strands->len; s++)
	{
		SoftStrand   *strand = &g_array_index (self->strands, SoftStrand, s);
		const gdouble round = 6.0 * (1.0 + m->poisson) / (7.0 + 6.0 * m->poisson);
		const gdouble boxed = 10.0 * (1.0 + m->poisson) / (12.0 + 11.0 * m->poisson);
		const gdouble shear = m->shear * (strand->boxed ? boxed : round);
		gdouble       all = 0.0;
		gdouble       weight = 0.0;
		gdouble       bends = 0.0;

		for (i = strand->first; i < strand->first + strand->n; i++)
		{
			self->mass[i] = 0.0;
			for (k = 0; k < 3; k++)
				self->turns[3 * i + k] = 0.0;
		}
		for (i = strand->first; i + 1u < strand->first + strand->n; i++)
		{
			const gdouble l = self->length[i];
			gdouble      *c = self->stiff + 6 * i;
			gdouble       area;
			gdouble       moments[3];

			measure_section (strand, 0.5 * (self->radius[i] + self->radius[i + 1u]), &area, moments);
			/* soft against bending is soft against shearing as well, or a strand that stands
			 * for many would be lost in rounding */
			c[0] = c[1] = shear * area;
			c[2] = m->stiffness * area;
			c[3] = m->stiffness * moments[0] * strand->bending;
			c[4] = m->stiffness * moments[1] * strand->bending;
			c[5] = m->shear * moments[2] * strand->bending;
			for (k = 0; k < 2; k++)
			{
				self->mass[i + k] += 0.5 * l * (dense * area + self->extra[i + k]);
				self->turns[3 * (i + k)] += 0.5 * l * dense * moments[0];
				self->turns[3 * (i + k) + 1] += 0.5 * l * dense * moments[1];
				self->turns[3 * (i + k) + 2] += 0.5 * l * dense * (moments[0] + moments[1]);
			}
			all += l;
			weight += l * dense * area + 0.5 * l * (self->extra[i] + self->extra[i + 1u]);
			bends += l / MIN (c[3], c[4]);
		}
		/* its lowest note as a bar of even thickness held at one end: known, 1.875^2 */
		strand->lowest = strand->n > 1 ? 3.516 / (all * all) * sqrt (all / bends / (weight / all)) : 1.0;
		if (strand->pace <= 0.0)
			strand->pace = strand->lowest * strand->lowest;
	}
	self->told = FALSE;
}

/* ==== a substep ==== */

static void
place_held (LrgSoftRods      *self,
            const SoftStrand *strand,
            guint             end,
            const SoftStep   *step,
            gdouble          *out_x,
            gdouble          *out_q)
{
	const SoftHold *hold = &strand->hold[end];
	const SoftGuest *guest = strand->guest[end];
	gdouble         x[3] = { 0.0, 0.0, 0.0 };
	gdouble         q[4] = { 0.0, 0.0, 0.0, 1.0 };
	guint           k;

	if (hold->body != LRG_DYNAMICS_WORLD_BODY)
	{
		if (guest != NULL)
		{
			memcpy (x, guest->x, sizeof x);
			memcpy (q, guest->q, sizeof q);
		}
	}
	else if (hold->frame < self->frames->len)
	{
		const SoftFrame *frame = &g_array_index (self->frames, SoftFrame, hold->frame);

		if (frame->known)
		{
			gdouble way[3];

			soft_quat_between (frame->q, frame->q0, way);
			for (k = 0; k < 3; k++)
			{
				x[k] = frame->x0[k] + step->at * (frame->x[k] - frame->x0[k]);
				way[k] *= step->at;
			}
			memcpy (q, frame->q0, sizeof q);
			soft_quat_turn (q, way);
		}
	}
	soft_quat_apply (q, hold->x, out_x);
	for (k = 0; k < 3; k++)
		out_x[k] += x[k];
	soft_quat_multiply (q, hold->q, out_q);
	soft_quat_normalize (out_q);
}

void
_lrg_soft_strand_follow (LrgSoftRods    *self,
                         SoftStrand     *strand,
                         const SoftStep *step)
{
	guint end;

	for (end = 0; end < 2; end++)
	{
		const guint i = strand->first + (end == 0 ? 0u : strand->n - 1u);
		gdouble     x[3];
		gdouble     q[4];

		if (strand->hold[end].how == LRG_SOFT_HOLD_FREE || (strand->hold[end].body != LRG_DYNAMICS_WORLD_BODY && strand->guest[end] == NULL))
			continue;
		place_held (self, strand, end, step, x, q);
		memcpy (self->x + 3 * i, x, sizeof x);
		if (strand->hold[end].how == LRG_SOFT_HOLD_CLAMPED)
			memcpy (self->q + 4 * i, q, sizeof q);
	}
}

/* The places by the turns and by how each piece was stretched, from the end that is held. */
static void
string_up (LrgSoftRods      *self,
           const SoftStrand *strand)
{
	const guint    last = strand->first + strand->n - 1u;
	const gboolean back = strand->hold[0].how == LRG_SOFT_HOLD_FREE && strand->hold[1].how != LRG_SOFT_HOLD_FREE;
	guint          i, k;

	for (i = 0; i < strand->n - 1u; i++)
	{
		const guint   piece = back ? last - 1u - i : strand->first + i;
		const guint   from = back ? piece + 1u : piece, to = back ? piece : piece + 1u;
		const gdouble way = back ? -self->length[piece] : self->length[piece];
		Piece         p;
		gdouble       d[3];

		look_at_piece (self->x + 3 * from, self->q + 4 * piece, self->x + 3 * from, self->q + 4 * piece + 4, self->length[piece], &p);
		soft_matrix_apply (p.turn, self->strain1 + 6 * piece, d);
		for (k = 0; k < 3; k++)
			self->x[3 * to + k] = self->x[3 * from + k] + way * d[k];
	}
}

/* Where to begin: gone on as it went, the same with its pieces as long as they were, or where it
 * was, only that taken along by what holds it.  What is least is nearest to the end. */
static void
find_guess (LrgSoftRods    *self,
            SoftStrand     *strand,
            const SoftStep *step)
{
	const guint         n = strand->n, first = strand->first;
	g_autofree gdouble *kept = g_new (gdouble, 7 * n);
	gdouble             least = _lrg_soft_strand_potential (self, strand, step);
	guint               pass;

	memcpy (kept, self->x + 3 * first, 3 * n * sizeof *kept);
	memcpy (kept + 3 * n, self->q + 4 * first, 4 * n * sizeof *kept);
	for (pass = 0; pass < 2; pass++)
	{
		gdouble now;

		if (pass == 1)
		{
			memcpy (self->x + 3 * first, self->x1 + 3 * first, 3 * n * sizeof *kept);
			memcpy (self->q + 4 * first, self->q1 + 4 * first, 4 * n * sizeof *kept);
			_lrg_soft_strand_follow (self, strand, step);
		}
		string_up (self, strand);
		_lrg_soft_strand_follow (self, strand, step);
		now = _lrg_soft_strand_potential (self, strand, step);
		if (now < least)
		{
			least = now;
			memcpy (kept, self->x + 3 * first, 3 * n * sizeof *kept);
			memcpy (kept + 3 * n, self->q + 4 * first, 4 * n * sizeof *kept);
		}
	}
	memcpy (self->x + 3 * first, kept, 3 * n * sizeof *kept);
	memcpy (self->q + 4 * first, kept + 3 * n, 4 * n * sizeof *kept);
}

void
_lrg_soft_strand_predict (LrgSoftRods    *self,
                          SoftStrand     *strand,
                          const SoftStep *step)
{
	const gdouble b = step->b;
	/* how long this step is by the one before: what was before is moved there */
	const gdouble other = strand->h > 0.0 ? step->h / strand->h : 1.0;
	const gdouble third = other / 3.0;
	gdouble       wild = 0.0;
	guint         i, k;

	strand->h = step->h;
	for (i = strand->first; i < strand->first + strand->n; i++)
	{
		gdouble *x = self->x + 3 * i, *q = self->q + 4 * i, *v = self->v + 3 * i, *w = self->w + 3 * i;
		gdouble *x1 = self->x1 + 3 * i, *q1 = self->q1 + 4 * i, *v1 = self->v1 + 3 * i, *w1 = self->w1 + 3 * i;
		gdouble *xs = self->xs + 3 * i, *qs = self->qs + 4 * i, *vh = self->vh + 3 * i, *wh = self->wh + 3 * i;
		gdouble  turn[3], more[3], more_w[3];

		if (step->first)
		{
			memcpy (xs, x, 3 * sizeof *xs);
			memcpy (qs, q, 4 * sizeof *qs);
			memcpy (vh, v, 3 * sizeof *vh);
			memcpy (wh, w, 3 * sizeof *wh);
		}
		else
		{
			soft_quat_between (q, q1, turn);
			for (k = 0; k < 3; k++)
			{
				xs[k] = x[k] + (x[k] - x1[k]) * third;
				vh[k] = v[k] + (v[k] - v1[k]) * third;
				wh[k] = w[k] + (w[k] - w1[k]) * third;
				turn[k] *= third;
			}
			memcpy (qs, q, 4 * sizeof *qs);
			soft_quat_turn (qs, turn);
		}
		/* the first guess: it gets faster as it did, which is right at rest and in the air */
		for (k = 0; k < 3; k++)
		{
			more[k] = step->first && !step->known ? step->gravity[k] : (v[k] - v1[k]) * other / step->h;
			/* how the spin of a thin strand changed says nothing: it weighs next to nothing
			 * about itself.  To go on with that folded some (measured) */
			more_w[k] = 0.0;
		}
		memcpy (x1, x, 3 * sizeof *x1);
		memcpy (q1, q, 4 * sizeof *q1);
		memcpy (v1, v, 3 * sizeof *v1);
		memcpy (w1, w, 3 * sizeof *w1);
		for (k = 0; k < 3; k++)
		{
			x[k] = xs[k] + b * (vh[k] + b * more[k]);
			turn[k] = b * (wh[k] + b * more_w[k]);
		}
		wild = MAX (wild, MAX (soft_length (turn), b * b * soft_length (more) / self->length[i + 1u < strand->first + strand->n ? i : i - 1u]));
		memcpy (q, qs, 4 * sizeof *q);
		soft_quat_turn (q, turn);
	}
	/* one that is nearly folded somewhere has to be led round that, however slowly it goes */
	strand->folds = FALSE;
	for (i = strand->first; i + 1u < strand->first + strand->n; i++)
		strand->folds = strand->folds || self->length[i] * soft_length (self->strain + 6 * i + 3) > FOLDS;
	/* how it was strained, by the same differences */
	for (i = strand->first; i + 1u < strand->first + strand->n; i++)
	{
		gdouble *now = self->strain + 6 * i, *before = self->strain1 + 6 * i;

		for (k = 0; k < 6; k++)
		{
			const gdouble star = step->first ? now[k] : now[k] + (now[k] - before[k]) * third;

			before[k] = now[k];
			now[k] = star;       /* e*, until it is finished */
		}
	}
	_lrg_soft_strand_follow (self, strand, step);
	/* one that sways goes on as it went */
	if (wild > SOFT_WILD || strand->folds)
		find_guess (self, strand, step);
}

/* the third axis of a node: the way along the strand */
static inline void
get_way (const gdouble *q,
         gdouble       *out)
{
	gdouble r[9];

	soft_quat_to_matrix (q, r);
	out[0] = r[2];
	out[1] = r[5];
	out[2] = r[8];
}

/* a += by (c c^T) or so: small sums that are needed often */
static inline void
add_block (gdouble       *a,
           guint          row,
           guint          column,
           const gdouble *m,
           gdouble        by)
{
	guint i, j;

	for (i = 0; i < 3; i++)
		for (j = 0; j < 3; j++)
			a[6 * (row + i) + column + j] += by * m[3 * i + j];
}

static inline void
add_block_turned (gdouble       *a,
                  guint          row,
                  guint          column,
                  const gdouble *m,
                  gdouble        by)
{
	guint i, j;

	for (i = 0; i < 3; i++)
		for (j = 0; j < 3; j++)
			a[6 * (row + i) + column + j] += by * m[3 * j + i];
}

void
_lrg_soft_strand_assemble (LrgSoftRods    *self,
                           SoftStrand     *strand,
                           const SoftStep *step)
{
	const guint   first = strand->first;
	const guint   end = first + strand->n;
	const gdouble by = 1.0 / (step->b * step->b);
	const gdouble slow = soft_find_slow (step, self->numbers.damping, strand->pace);
	guint         i, j, k;

	memset (self->d + 36 * first, 0, 36 * strand->n * sizeof (gdouble));
	memset (self->e + 36 * first, 0, 36 * strand->n * sizeof (gdouble));
	for (i = first; i < end; i++)
	{
		const gdouble *x = self->x + 3 * i, *xs = self->xs + 3 * i, *vh = self->vh + 3 * i, *wh = self->wh + 3 * i;
		gdouble       *g = self->g + 6 * i, *d = self->d + 36 * i;
		const gdouble  m = self->mass[i] * by;
		const gdouble  l = 0.5 * ((i > first ? self->length[i - 1u] : 0.0) + (i + 1u < end ? self->length[i] : 0.0));
		const gdouble  across = self->drags[2 * i], along = self->drags[2 * i + 1];
		gdouble        r[9], turn[3], back[3], spin[3];

		soft_quat_to_matrix (self->q + 4 * i, r);
		soft_quat_between (self->q + 4 * i, self->qs + 4 * i, turn);
		for (k = 0; k < 3; k++)
		{
			g[k] = m * (x[k] - xs[k] - step->b * vh[k]) - self->mass[i] * step->gravity[k] - l * self->force[3 * i + k];
			d[7 * k] = m;
			turn[k] = by * (turn[k] - step->b * wh[k]);
		}
		/* spin: R J R^T */
		soft_matrix_apply_back (r, turn, back);
		for (k = 0; k < 3; k++)
			back[k] *= self->turns[3 * i + k];
		soft_matrix_apply (r, back, spin);
		for (k = 0; k < 3; k++)
		{
			g[3 + k] = spin[k];
			for (j = 0; j < 3; j++)
				d[6 * (3 + k) + 3 + j] = by * (r[3 * k] * self->turns[3 * i] * r[3 * j] + r[3 * k + 1] * self->turns[3 * i + 1] * r[3 * j + 1] +
				                               r[3 * k + 2] * self->turns[3 * i + 2] * r[3 * j + 2]);
		}
		if (across > 0.0)
		{
			/* the way it had when the substep began: what brakes it is worked out for that */
			gdouble way[3], wind[3], with;

			get_way (self->q1 + 4 * i, way);
			for (k = 0; k < 3; k++)
				wind[k] = (x[k] - xs[k]) / step->b - self->air[3 * i + k];
			with = soft_dot (wind, way);
			for (k = 0; k < 3; k++)
			{
				g[k] += across * wind[k] + (along - across) * with * way[k];
				for (j = 0; j < 3; j++)
					d[6 * k + j] += ((k == j ? across : 0.0) + (along - across) * way[k] * way[j]) / step->b;
			}
		}
	}
	for (i = first; i + 1u < end; i++)
	{
		const gdouble  l = self->length[i];
		const gdouble *c = self->stiff + 6 * i;
		gdouble       *ga = self->g + 6 * i, *gb = ga + 6;
		gdouble       *da = self->d + 36 * i, *db = da + 36, *e = self->e + 36 * (i + 1u);
		Piece          p;
		gdouble        s[6], pull[3], bend[3], arm[3], axis[3], twist[3];
		gdouble        a[9], m[2][9], am[2][9], mam[3][9], w[9], rs[9];
		guint          n;
		gdouble        spread, tight, stay, t[3], size, fold[2];

		look_at_piece (self->x + 3 * i, self->q + 4 * i, self->x + 3 * i + 3, self->q + 4 * i + 4, l, &p);
		for (k = 0; k < 6; k++)
		{
			const gdouble rest = (k >= 3 ? strand->curl : 1.0) * self->made[6 * i + k] + self->set[6 * i + k];

			s[k] = c[k] * (p.strain[k] - rest + slow * (p.strain[k] - self->strain[6 * i + k]));
			self->stress[6 * i + k] = s[k];
		}
		(void) find_fold (self, i, p.angle, &fold[0], &fold[1]);
		if (fold[0] > 0.0)
			for (k = 0; k < 3; k++)
				s[3 + k] += find_fold_firmness (self, i) / l * fold[0] * p.axis[k];
		/* forces */
		soft_matrix_apply (p.turn, s, pull);
		spread = p.angle < 1e-4 ? 1.0 + p.angle * p.angle / 24.0 : 0.5 * p.angle / lrg_det_sin (0.5 * p.angle);
		size = (1.0 - spread) * soft_dot (p.axis, s + 3);
		for (k = 0; k < 3; k++)
			t[k] = spread * s[3 + k] + size * p.axis[k];
		soft_matrix_apply (p.turn, t, bend);
		soft_cross (pull, p.d, arm);
		soft_matrix_apply (p.turn, p.axis, axis);
		soft_cross (axis, arm, twist);
		tight = 0.5 * l * lrg_det_tan (0.25 * p.angle);
		for (k = 0; k < 3; k++)
		{
			ga[k] -= pull[k];
			gb[k] += pull[k];
			ga[3 + k] += 0.5 * l * arm[k] - tight * twist[k] - bend[k];
			gb[3 + k] += 0.5 * l * arm[k] + tight * twist[k] + bend[k];
		}
		/* A = R C R^T, and W = R S C S R^T */
		stay = 1.0 + slow;
		for (k = 0; k < 3; k++)
			for (j = 0; j < 3; j++)
				rs[3 * k + j] = spread * p.turn[3 * k + j] + (1.0 - spread) * axis[k] * p.axis[j];
		for (k = 0; k < 3; k++)
			for (j = 0; j <= k; j++)
			{
				a[3 * k + j] = a[3 * j + k] = stay * (p.turn[3 * k] * c[0] * p.turn[3 * j] + p.turn[3 * k + 1] * c[1] * p.turn[3 * j + 1] + p.turn[3 * k + 2] * c[2] * p.turn[3 * j + 2]);
				w[3 * k + j] = w[3 * j + k] = stay * (rs[3 * k] * c[3] * rs[3 * j] + rs[3 * k + 1] * c[4] * rs[3 * j + 1] + rs[3 * k + 2] * c[5] * rs[3 * j + 2]);
			}
		if (fold[0] > 0.0)
			for (k = 0; k < 3; k++)
				for (j = 0; j < 3; j++)
					w[3 * k + j] += find_fold_firmness (self, i) * (fold[1] * axis[k] * axis[j] + fold[0] / p.angle * spread * spread * ((k == j ? 1.0 : 0.0) - axis[k] * axis[j]));
		/* what the turns of its two nodes do to it: M v = d x tm, one for each node, and
		 * A M.  The small part with the tangent is not small beside bending: a piece is ten
		 * thousand times as stiff along itself. */
		for (n = 0; n < 2; n++)
		{
			const gdouble t0 = (n == 0 ? 0.5 : -0.5) * lrg_det_tan (0.25 * p.angle);

			for (j = 0; j < 3; j++)
			{
				gdouble one[3] = { 0.0, 0.0, 0.0 }, half[3], way[3];

				one[j] = 1.0;
				soft_cross (axis, one, half);
				for (k = 0; k < 3; k++)
					half[k] = 0.5 * one[k] + t0 * half[k];
				soft_cross (p.d, half, way);
				for (k = 0; k < 3; k++)
					m[n][3 * k + j] = way[k];
			}
			for (k = 0; k < 3; k++)
				for (j = 0; j < 3; j++)
					am[n][3 * k + j] = a[3 * k] * m[n][j] + a[3 * k + 1] * m[n][3 + j] + a[3 * k + 2] * m[n][6 + j];
		}
		for (n = 0; n < 3; n++)
		{
			/* the first, the second, and the second with the first */
			const gdouble *one = m[n == 0 ? 0 : 1], *other = am[n == 1 ? 1 : 0];

			for (k = 0; k < 3; k++)
				for (j = 0; j < 3; j++)
					mam[n][3 * k + j] = one[k] * other[j] + one[3 + k] * other[3 + j] + one[6 + k] * other[6 + j];
		}
		/* a strand that is pulled is stiff across: the part of the true matrix that is
		 * positive; what presses is left out */
		size = soft_dot (p.d, p.d);
		tight = size > 0.0 ? soft_dot (pull, p.d) / size : 0.0;
		if (tight > 0.0)
			for (k = 0; k < 3; k++)
				for (j = 0; j < 3; j++)
					a[3 * k + j] += tight * ((k == j ? 1.0 : 0.0) - p.d[k] * p.d[j] / size);
		add_block (da, 0, 0, a, 1.0 / l);
		add_block (db, 0, 0, a, 1.0 / l);
		add_block (e, 0, 0, a, -1.0 / l);
		add_block (da, 0, 3, am[0], -1.0);
		add_block_turned (da, 3, 0, am[0], -1.0);
		add_block (db, 0, 3, am[1], 1.0);
		add_block_turned (db, 3, 0, am[1], 1.0);
		add_block (e, 0, 3, am[0], 1.0);            /* place of the second, turn of the first */
		add_block_turned (e, 3, 0, am[1], -1.0);    /* turn of the second, place of the first */
		add_block (da, 3, 3, mam[0], l);
		add_block (db, 3, 3, mam[1], l);
		add_block (e, 3, 3, mam[2], l);
		add_block (da, 3, 3, w, 1.0 / l);
		add_block (db, 3, 3, w, 1.0 / l);
		add_block (e, 3, 3, w, -1.0 / l);
	}
}

/* ==== solving ==== */

gboolean
_lrg_soft_strand_factor (LrgSoftRods *self,
                         SoftStrand  *strand)
{
	guint i, j, k, c;

	for (i = 0; i < strand->n; i++)
	{
		const guint    at = strand->first + i;
		const guint    own = _lrg_soft_strand_free (strand, i);
		const guint    before = i > 0 ? _lrg_soft_strand_free (strand, i - 1u) : 0u;
		const gdouble *d = self->d + 36 * at, *e = self->e + 36 * at;
		gdouble       *l = self->l + 36 * at;
		gdouble        a[36];
		gdouble        back[36];

		for (j = 0; j < 6; j++)
			for (k = 0; k < 6; k++)
			{
				const gboolean both = (own & (j < 3 ? 1u : 2u)) != 0 && (own & (k < 3 ? 1u : 2u)) != 0;

				a[6 * j + k] = both ? d[6 * j + k] : (j == k ? 1.0 : 0.0);
				/* by columns, to be solved: E^T */
				back[6 * k + j] = i > 0 && (own & (j < 3 ? 1u : 2u)) != 0 && (before & (k < 3 ? 1u : 2u)) != 0 ? e[6 * j + k] : 0.0;
			}
		if (i > 0)
		{
			/* L E^T: then D - (.)^T (.) */
			solve_down (self->f + 36 * (at - 1u), 6, back, 6);
			for (j = 0; j < 6; j++)
				for (k = 0; k <= j; k++)
				{
					gdouble sum = 0.0;

					for (c = 0; c < 6; c++)
						sum += back[6 * c + j] * back[6 * c + k];
					a[6 * j + k] -= sum;
				}
		}
		memcpy (l, back, sizeof back);
		if (!factor (a, self->f + 36 * at, 6))
			return FALSE;
	}
	return TRUE;
}

UNROLL void
solve_chain (const LrgSoftRods *self,
             const SoftStrand  *strand,
             gdouble           *r,
             guint              columns)
{
	guint i, j, k, c;

	for (i = 0; i < strand->n; i++)
	{
		const guint    at = strand->first + i;
		const guint    own = _lrg_soft_strand_free (strand, i);
		const gdouble *l = self->l + 36 * at;
		gdouble       *row = r + 6 * columns * i;

		for (j = 0; j < 6; j++)
			if ((own & (j < 3 ? 1u : 2u)) == 0)
				memset (row + columns * j, 0, columns * sizeof *row);
		if (i > 0)
			for (k = 0; k < 6; k++)
				for (j = 0; j < 6; j++)
				{
					const gdouble by = l[6 * k + j];

					for (c = 0; c < columns; c++)
						row[columns * j + c] -= by * (row - 6 * columns)[columns * k + c];
				}
		solve_down (self->f + 36 * at, 6, row, columns);
	}
	for (i = strand->n; i-- > 0;)
	{
		const guint at = strand->first + i;
		gdouble    *row = r + 6 * columns * i;

		if (i + 1u < strand->n)
		{
			const gdouble *l = self->l + 36 * (at + 1u);

			for (k = 0; k < 6; k++)
				for (j = 0; j < 6; j++)
				{
					const gdouble by = l[6 * k + j];

					for (c = 0; c < columns; c++)
						row[columns * k + c] -= by * row[columns * j + c + 6 * columns];
				}
		}
		solve_up (self->f + 36 * at, 6, row, columns);
	}
}

void
_lrg_soft_strand_solve (const LrgSoftRods *self,
                        const SoftStrand  *strand,
                        gdouble           *r,
                        guint              columns)
{
	if (columns == 1u)
		solve_chain (self, strand, r, 1);
	else
		solve_chain (self, strand, r, 6);
}

/* out += m v, or m^T v */
static inline void
multiply_add (const gdouble *m,
              const gdouble *v,
              gboolean       turned,
              gdouble       *out)
{
	guint i, j;

	for (i = 0; i < 6; i++)
		for (j = 0; j < 6; j++)
			out[i] += (turned ? m[6 * j + i] : m[6 * i + j]) * v[j];
}

/* the unknowns of the body into those of the node it holds: x + t x arm, t */
static void
spread_body (const LrgSoftRods *self,
             const SoftStrand  *strand,
             guint              end,
             const gdouble     *body,
             gdouble           *out)
{
	const SoftGuest *guest = strand->guest[end];
	const guint      i = strand->first + (end == 0 ? 0u : strand->n - 1u);
	gdouble          arm[3];
	gdouble          t[3];
	guint            k;

	for (k = 0; k < 3; k++)
		arm[k] = self->x[3 * i + k] - guest->x[k];
	soft_cross (body + 3, arm, t);
	for (k = 0; k < 3; k++)
	{
		out[k] = body[k] + t[k];
		if (strand->hold[end].how == LRG_SOFT_HOLD_CLAMPED)
			out[3 + k] = body[3 + k];
	}
}

static void
gather_body (const LrgSoftRods *self,
             const SoftStrand  *strand,
             guint              end,
             const gdouble     *node,
             gdouble           *out)
{
	const SoftGuest *guest = strand->guest[end];
	const guint      i = strand->first + (end == 0 ? 0u : strand->n - 1u);
	gdouble          arm[3];
	gdouble          t[3];
	guint            k;

	for (k = 0; k < 3; k++)
		arm[k] = self->x[3 * i + k] - guest->x[k];
	soft_cross (arm, node, t);
	for (k = 0; k < 3; k++)
	{
		out[k] += node[k];
		out[3 + k] += t[k] + (strand->hold[end].how == LRG_SOFT_HOLD_CLAMPED ? node[3 + k] : 0.0);
	}
}

static inline gboolean
is_carried (const SoftStrand *strand,
            guint             end)
{
	return strand->hold[end].how != LRG_SOFT_HOLD_FREE && strand->guest[end] != NULL && strand->guest[end]->moves;
}

void
_lrg_soft_strand_load (LrgSoftRods *self,
                       SoftStrand  *strand)
{
	guint end, c, k;

	for (end = 0; end < 2; end++)
	{
		const guint i = strand->first + (end == 0 ? 0u : strand->n - 1u);

		if (!is_carried (strand, end))
			continue;
		gather_body (self, strand, end, self->g + 6 * i, strand->guest[end]->g);
		for (c = 0; c < 6; c++)
		{
			gdouble one[6] = { 0 }, node[6] = { 0 }, f[6] = { 0 }, back[6] = { 0 };

			one[c] = 1.0;
			spread_body (self, strand, end, one, node);
			multiply_add (self->d + 36 * i, node, FALSE, f);
			gather_body (self, strand, end, f, back);
			for (k = 0; k < 6; k++)
				strand->guest[end]->d[6 * k + c] += back[k];
		}
	}
}

/* one vector of all its nodes, with those that are held where they are carried to */
static void
expand (const LrgSoftRods *self,
        const SoftStrand  *strand,
        const gdouble     *p,
        const gdouble     *bodies[2],
        gdouble           *out)
{
	guint end, j;

	memcpy (out, p, 6 * strand->n * sizeof *out);
	for (end = 0; end < 2; end++)
	{
		const guint i = end == 0 ? 0u : strand->n - 1u;
		const guint own = _lrg_soft_strand_free (strand, i);

		if (own == 3u)
			continue;
		for (j = 0; j < 6; j++)
			if ((own & (j < 3 ? 1u : 2u)) == 0)
				out[6 * i + j] = 0.0;
		if (is_carried (strand, end) && bodies[end] != NULL)
			spread_body (self, strand, end, bodies[end], out + 6 * i);
	}
}

void
_lrg_soft_strand_apply (const LrgSoftRods *self,
                        const SoftStrand  *strand,
                        const gdouble     *p,
                        const gdouble     *bodies[2],
                        gdouble           *out,
                        gdouble           *out_bodies[2])
{
	g_autofree gdouble *all = g_new (gdouble, 12 * strand->n);
	gdouble            *sum = all + 6 * strand->n;
	guint               i, j, end;

	expand (self, strand, p, bodies, all);
	memset (sum, 0, 6 * strand->n * sizeof *sum);
	for (i = 0; i < strand->n; i++)
	{
		multiply_add (self->d + 36 * (strand->first + i), all + 6 * i, FALSE, sum + 6 * i);
		if (i > 0)
		{
			multiply_add (self->e + 36 * (strand->first + i), all + 6 * (i - 1u), FALSE, sum + 6 * i);
			multiply_add (self->e + 36 * (strand->first + i), all + 6 * i, TRUE, sum + 6 * (i - 1u));
		}
	}
	for (end = 0; end < 2; end++)
	{
		const guint at = end == 0 ? 0u : strand->n - 1u;
		const guint own = _lrg_soft_strand_free (strand, at);

		if (own == 3u)
			continue;
		if (is_carried (strand, end) && out_bodies[end] != NULL)
		{
			/* what the node adds to its own block is in the block of the body already */
			gdouble only[6] = { 0 }, less[6] = { 0 };

			spread_body (self, strand, end, bodies[end], only);
			multiply_add (self->d + 36 * (strand->first + at), only, FALSE, less);
			for (j = 0; j < 6; j++)
				less[j] = sum[6 * at + j] - less[j];
			gather_body (self, strand, end, less, out_bodies[end]);
		}
		for (j = 0; j < 6; j++)
			if ((own & (j < 3 ? 1u : 2u)) == 0)
				sum[6 * at + j] = 0.0;
	}
	for (i = 0; i < 6 * strand->n; i++)
		out[i] += sum[i];
}

/* Kss is that of the unknowns of the strand.  A strand of two nodes that are both held has
 * none; what goes from one body to the other directly is in no column then, and
 * _lrg_soft_strand_apply() has it. */
void
_lrg_soft_strand_port (const LrgSoftRods *self,
                       const SoftStrand  *strand,
                       guint              end,
                       gdouble           *out)
{
	const guint at = end == 0 ? 0u : strand->n - 1u;
	const guint beside = end == 0 ? 1u : strand->n - 2u;
	guint       c, j;

	memset (out, 0, 36 * strand->n * sizeof *out);
	for (c = 0; c < 6; c++)
	{
		gdouble one[6] = { 0 }, node[6] = { 0 }, here[6] = { 0 }, there[6] = { 0 };

		one[c] = 1.0;
		spread_body (self, strand, end, one, node);
		multiply_add (self->d + 36 * (strand->first + at), node, FALSE, here);
		if (end == 0)
			multiply_add (self->e + 36 * (strand->first + 1u), node, FALSE, there);
		else
			multiply_add (self->e + 36 * (strand->first + at), node, TRUE, there);
		for (j = 0; j < 6; j++)
		{
			if ((_lrg_soft_strand_free (strand, at) & (j < 3 ? 1u : 2u)) != 0)
				out[6 * (6 * at + j) + c] = here[j];
			if ((_lrg_soft_strand_free (strand, beside) & (j < 3 ? 1u : 2u)) != 0)
				out[6 * (6 * beside + j) + c] = there[j];
		}
	}
}

void
_lrg_soft_strand_port_back (const LrgSoftRods *self,
                            const SoftStrand  *strand,
                            guint              end,
                            const gdouble     *u,
                            guint              columns,
                            gdouble           *out)
{
	const guint at = end == 0 ? 0u : strand->n - 1u;
	const guint beside = end == 0 ? 1u : strand->n - 2u;
	guint       c, j;

	for (c = 0; c < columns; c++)
	{
		gdouble here[6], there[6], f[6] = { 0 }, back[6] = { 0 };

		for (j = 0; j < 6; j++)
		{
			here[j] = u[columns * (6 * at + j) + c];
			there[j] = u[columns * (6 * beside + j) + c];
		}
		multiply_add (self->d + 36 * (strand->first + at), here, FALSE, f);
		if (end == 0)
			multiply_add (self->e + 36 * (strand->first + 1u), there, TRUE, f);
		else
			multiply_add (self->e + 36 * (strand->first + at), there, FALSE, f);
		gather_body (self, strand, end, f, back);
		for (j = 0; j < 6; j++)
			out[columns * j + c] += back[j];
	}
}

gdouble
_lrg_soft_strand_get_fold (const LrgSoftRods *self,
                           guint              piece)
{
	const gdouble l = self->length[piece];
	gdouble       slope[2];

	return find_fold_firmness (self, piece) / l * find_fold (self, piece, l * soft_length (self->strain + 6 * piece + 3), &slope[0], &slope[1]);
}

gdouble
_lrg_soft_strand_potential (const LrgSoftRods *self,
                            const SoftStrand  *strand,
                            const SoftStep    *step)
{
	const guint   first = strand->first, end = strand->first + strand->n;
	const gdouble slow = soft_find_slow (step, self->numbers.damping, strand->pace);
	gdouble       all = 0.0;
	guint         i, k;

	for (i = first; i < end; i++)
	{
		const gdouble *x = self->x + 3 * i, *xs = self->xs + 3 * i;
		const gdouble  l = 0.5 * ((i > first ? self->length[i - 1u] : 0.0) + (i + 1u < end ? self->length[i] : 0.0));
		const gdouble  across = self->drags[2 * i], along = self->drags[2 * i + 1];
		gdouble        r[9], turn[3], back[3], wind[3], along_it[3], off = 0.0, spin = 0.0, blow = 0.0, with = 0.0;

		soft_quat_to_matrix (self->q + 4 * i, r);
		soft_quat_between (self->q + 4 * i, self->qs + 4 * i, turn);
		get_way (self->q1 + 4 * i, along_it);
		for (k = 0; k < 3; k++)
		{
			const gdouble way = x[k] - xs[k];

			off += lrg_det_square (way - step->b * self->vh[3 * i + k]);
			all -= (self->mass[i] * step->gravity[k] + l * self->force[3 * i + k]) * way;
			turn[k] -= step->b * self->wh[3 * i + k];
			wind[k] = way / step->b - self->air[3 * i + k];
			blow += wind[k] * wind[k];
			with += wind[k] * along_it[k];
		}
		soft_matrix_apply_back (r, turn, back);
		for (k = 0; k < 3; k++)
			spin += self->turns[3 * i + k] * back[k] * back[k];
		all += 0.5 * (self->mass[i] * off + spin) / (step->b * step->b) + 0.5 * step->b * (across * blow + (along - across) * with * with);
	}
	for (i = first; i + 1u < end; i++)
	{
		Piece   p;
		gdouble fold[2];

		look_at_piece (self->x + 3 * i, self->q + 4 * i, self->x + 3 * i + 3, self->q + 4 * i + 4, self->length[i], &p);
		all += find_fold_firmness (self, i) / self->length[i] * find_fold (self, i, p.angle, &fold[0], &fold[1]);
		for (k = 0; k < 6; k++)
		{
			const gdouble rest = (k >= 3 ? strand->curl : 1.0) * self->made[6 * i + k] + self->set[6 * i + k];

			all += 0.5 * self->length[i] * self->stiff[6 * i + k] * (lrg_det_square (p.strain[k] - rest) + slow * lrg_det_square (p.strain[k] - self->strain[6 * i + k]));
		}
	}
	return all;
}

/* The solution is a linear one.  Taken as it is, each piece that turns would get longer by
 * the square of that, and a hair is ten thousand times as stiff along itself as across: it
 * would fly apart.  So nodes turn as they are told, each piece is stretched as the solution
 * has it, and the strand is put together again from those, from the end that is held.  With
 * both held, what is missing at the other end is spread over its length. */
gdouble
_lrg_soft_strand_move (LrgSoftRods    *self,
                       SoftStrand     *strand,
                       const gdouble  *by,
                       const SoftStep *step)
{
	const guint first = strand->first, last = strand->first + strand->n - 1u;
	gdouble     largest = 0.0;
	gdouble     mass = 0.0, length = 0.0, gone = 0.0;
	gdouble     goal[2][3], miss[3] = { 0.0, 0.0, 0.0 };
	gboolean    held[2];
	guint       i, k, end;

	/* where the nodes go by the solution, into the room of x* of the next step */
	for (i = first; i <= last; i++)
	{
		const gdouble *d = by + 6 * (i - first);
		const guint    own = _lrg_soft_strand_free (strand, i - first);
		gdouble       *way = self->move + 6 * i;

		for (k = 0; k < 6; k++)
			way[k] = (own & (k < 3 ? 1u : 2u)) != 0 ? d[k] : 0.0;
	}
	for (end = 0; end < 2; end++)
	{
		const guint at = end == 0 ? first : last;
		gdouble     q[4], turn[3];

		held[end] = strand->hold[end].how != LRG_SOFT_HOLD_FREE;
		if (!held[end])
			continue;
		place_held (self, strand, end, step, goal[end], q);
		for (k = 0; k < 3; k++)
			self->move[6 * at + k] = goal[end][k] - self->x[3 * at + k];
		if (strand->hold[end].how == LRG_SOFT_HOLD_CLAMPED)
		{
			soft_quat_between (q, self->q + 4 * at, turn);
			memcpy (self->move + 6 * at + 3, turn, sizeof turn);
		}
	}
	/* how each piece is stretched then */
	for (i = first; i < last; i++)
	{
		const gdouble *a = self->move + 6 * i, *b = a + 6;
		Piece          p;
		gdouble        turn[3], other[3], axis[3], twist[3], way[3], arm[3], change[3];
		gdouble        tight;

		look_at_piece (self->x + 3 * i, self->q + 4 * i, self->x + 3 * i + 3, self->q + 4 * i + 4, self->length[i], &p);
		soft_matrix_apply (p.turn, p.axis, axis);
		for (k = 0; k < 3; k++)
			other[k] = b[3 + k] - a[3 + k];
		soft_cross (axis, other, twist);
		tight = 0.5 * lrg_det_tan (0.25 * p.angle);
		for (k = 0; k < 3; k++)
			turn[k] = 0.5 * (a[3 + k] + b[3 + k]) - tight * twist[k];
		soft_cross (p.d, turn, arm);
		for (k = 0; k < 3; k++)
			way[k] = (b[k] - a[k]) / self->length[i] + arm[k];
		soft_matrix_apply_back (p.turn, way, change);
		for (k = 0; k < 3; k++)
			self->stress[6 * i + k] = p.strain[k] + change[k];
		length += self->length[i];
	}
	for (i = first; i <= last; i++)
	{
		gdouble *way = self->move + 6 * i;
		gdouble  size = soft_length (way + 3), turn[3];

		/* no more than a radian at once */
		for (k = 0; k < 3; k++)
			turn[k] = way[3 + k] * (size > 1.0 ? 1.0 / size : 1.0);
		soft_quat_turn (self->q + 4 * i, turn);
		largest = MAX (largest, size);
		size = soft_length (way) / self->length[i < last ? i : i - 1u];
		largest = MAX (largest, size);
		/* the place by the solution itself */
		for (k = 0; k < 3; k++)
			way[k] += self->x[3 * i + k];
	}
	/* from one end to the other */
	memcpy (self->x + 3 * (held[0] || !held[1] ? first : last), self->move + 6 * (held[0] || !held[1] ? first : last), 3 * sizeof (gdouble));
	for (i = 0; i < strand->n - 1u; i++)
	{
		const guint   piece = held[0] || !held[1] ? first + i : last - 1u - i;
		const gdouble way = held[0] || !held[1] ? self->length[piece] : -self->length[piece];
		const guint   from = held[0] || !held[1] ? piece : piece + 1u, to = held[0] || !held[1] ? piece + 1u : piece;
		Piece         p;
		gdouble       d[3];

		look_at_piece (self->x + 3 * from, self->q + 4 * piece, self->x + 3 * from, self->q + 4 * piece + 4, self->length[piece], &p);
		soft_matrix_apply (p.turn, self->stress + 6 * piece, d);
		for (k = 0; k < 3; k++)
			self->x[3 * to + k] = self->x[3 * from + k] + way * d[k];
	}
	if (held[0] && held[1])
		for (k = 0; k < 3; k++)
			miss[k] = goal[1][k] - self->x[3 * last + k];
	else if (!held[0] && !held[1])
	{
		/* its middle stays where the solution has it */
		for (i = first; i <= last; i++)
		{
			mass += self->mass[i];
			for (k = 0; k < 3; k++)
				miss[k] += self->mass[i] * (self->move[6 * i + k] - self->x[3 * i + k]);
		}
		for (k = 0; k < 3; k++)
			miss[k] /= mass;
	}
	for (i = first; i <= last; i++)
	{
		const gdouble share = held[0] && held[1] ? gone / length : 1.0;

		if (!(held[0] && held[1]) && (held[0] || held[1]))
			break;
		for (k = 0; k < 3; k++)
			self->x[3 * i + k] += share * miss[k];
		if (i < last)
			gone += self->length[i];
	}
	return largest;
}

/* ==== after it ==== */

/* the radius, by what holds it, at which it stays bent: a section that yields all through
 * (known: 16 / (3 pi), 4 / 3; 3/2 and 3/2 for a board) */
static void
let_yield (LrgSoftRods      *self,
           SoftStrand       *strand,
           const SoftStep   *step,
           guint             i,
           const Piece      *piece)
{
	const SoftNumbers *m = &self->numbers;
	const gdouble      radius = 0.5 * (self->radius[i] + self->radius[i + 1u]);
	const gdouble     *c = self->stiff + 6 * i;
	gdouble            limit[6];
	gdouble            area;
	gdouble            moments[3];
	gdouble            much = 0.0;
	gdouble            gone[6];
	guint              k;

	if (step->yielding <= 0.0 || m->yields >= G_MAXDOUBLE)
		return;
	measure_section (strand, radius, &area, moments);
	limit[0] = limit[1] = G_MAXDOUBLE;
	limit[2] = m->yields * area;
	limit[3] = (strand->boxed ? 1.5 : 16.0 / (3.0 * G_PI)) * m->yields * moments[0] / radius;
	limit[4] = (strand->boxed ? 1.5 : 16.0 / (3.0 * G_PI)) * m->yields * moments[1] / (radius * strand->flat);
	limit[5] = (strand->boxed ? 1.5 : 4.0 / 3.0) * m->yields / sqrt (3.0) * moments[2] / (strand->boxed && strand->flat > 1.0 ? 2.0 * radius : radius);
	if (strand->boxed && strand->flat <= 1.0)
		limit[5] *= 1.0 / 1.35;
	for (k = 2; k < 6; k++)
	{
		const gdouble rest = (k >= 3 ? strand->curl : 1.0) * self->made[6 * i + k] + self->set[6 * i + k];

		gone[k] = piece->strain[k] - rest;
		much += lrg_det_square (c[k] * gone[k] / (limit[k] * (k >= 3 ? strand->bending : 1.0)));
	}
	if (much <= 1.0)
		return;
	much = step->yielding * (1.0 - 1.0 / sqrt (much));
	if (_lrg_soft_thing_look (LRG_SOFT_THING (self))->heat != NULL)
	{
		/* what was strained before less what is after */
		gdouble all = 0.0;

		for (k = 2; k < 6; k++)
			all += 0.5 * self->length[i] * c[k] * gone[k] * gone[k];
		_lrg_soft_heat_add (_lrg_soft_thing_look (LRG_SOFT_THING (self))->heat, i, SOFT_LOST_BENT, all * (1.0 - (1.0 - much) * (1.0 - much)));
	}
	for (k = 2; k < 6; k++)
		self->set[6 * i + k] += much * gone[k];
	/* no blow presses it to less than half its length for good, or bends it round within one
	 * piece: what is beyond that has to spring back */
	self->set[6 * i + 2] = CLAMP (self->set[6 * i + 2], -0.5, 1.0);
	much = soft_length (self->set + 6 * i + 3) * self->length[i];
	for (k = 3; k < 6 && much > MOST_BENT; k++)
		self->set[6 * i + k] *= MOST_BENT / much;
	/* and tears when what stayed is more than it can bear */
	if (lrg_det_hypot (self->set[6 * i + 3] , self->set[6 * i + 4] * strand->flat) * radius + fabs (self->set[6 * i + 2]) > m->strain)
	{
		strand->snaps = TRUE;
		strand->snap_at = i - strand->first;
	}
}

/* the brittle, and all that is pulled further than it can be: the largest stress in the
 * outermost fibre */
static gdouble
find_stress (const LrgSoftRods *self,
             const SoftStrand  *strand,
             guint              i,
             const gdouble     *stress)
{
	const gdouble radius = 0.5 * (self->radius[i] + self->radius[i + 1u]);
	gdouble       area;
	gdouble       moments[3];
	gdouble       pull;
	gdouble       shear;

	measure_section (strand, radius, &area, moments);
	pull = fabs (stress[2]) / area;
	if (strand->boxed)
		pull += fabs (stress[3]) * radius / moments[0] + fabs (stress[4]) * radius * strand->flat / moments[1];
	else
		pull += lrg_det_hypot (stress[3] * radius / moments[0], stress[4] * radius * strand->flat / moments[1]);
	shear = fabs (stress[5]) * (strand->flat > 1.0 ? 2.0 * radius : radius) / moments[2];
	return sqrt (pull * pull + 3.0 * shear * shear);
}

gboolean
_lrg_soft_strand_finish (LrgSoftRods    *self,
                         SoftStrand     *strand,
                         const SoftStep *step)
{
	const guint first = strand->first;
	const guint end = first + strand->n;
	gdouble     strained = 0.0;
	gdouble     moving = 0.0;
	gdouble     mean[3] = { 0.0, 0.0, 0.0 };
	gdouble     spin[3] = { 0.0, 0.0, 0.0 };
	gdouble     about[3] = { 0.0, 0.0, 0.0 };
	gdouble     mass = 0.0;
	guint       i, k;
	gboolean    good = TRUE;
	SoftHeat *const heat = _lrg_soft_thing_look (LRG_SOFT_THING (self))->heat;
	const gdouble   brakes = heat != NULL ? step->damping * self->numbers.damping / sqrt (MAX (strand->pace, 1e-12)) : 0.0;

	for (i = first; i < end; i++)
	{
		gdouble turn[3];

		soft_quat_between (self->q + 4 * i, self->qs + 4 * i, turn);
		for (k = 0; k < 3; k++)
		{
			self->v[3 * i + k] = (self->x[3 * i + k] - self->xs[3 * i + k]) / step->b;
			self->w[3 * i + k] = turn[k] / step->b;
			good = good && isfinite (self->v[3 * i + k]) && fabs (self->v[3 * i + k]) < 1e4 && isfinite (self->w[3 * i + k]);
		}
	}
	if (!good)
	{
		/* put it back where it was, at rest */
		for (i = first; i < end; i++)
		{
			memcpy (self->x + 3 * i, self->x1 + 3 * i, 3 * sizeof (gdouble));
			memcpy (self->q + 4 * i, self->q1 + 4 * i, 4 * sizeof (gdouble));
			memset (self->v + 3 * i, 0, 3 * sizeof (gdouble));
			memset (self->w + 3 * i, 0, 3 * sizeof (gdouble));
		}
		for (i = first; i + 1u < end; i++)
			memcpy (self->strain + 6 * i, self->strain1 + 6 * i, 6 * sizeof (gdouble));
		strand->fresh = TRUE;
		return FALSE;
	}
	/* how it moves beside how it is carried: by what holds it, or by itself */
	if (strand->hold[0].how == LRG_SOFT_HOLD_CLAMPED)
	{
		memcpy (mean, self->v + 3 * first, sizeof mean);
		memcpy (spin, self->w + 3 * first, sizeof spin);
		memcpy (about, self->x + 3 * first, sizeof about);
	}
	else if (strand->hold[1].how == LRG_SOFT_HOLD_CLAMPED)
	{
		memcpy (mean, self->v + 3 * (end - 1u), sizeof mean);
		memcpy (spin, self->w + 3 * (end - 1u), sizeof spin);
		memcpy (about, self->x + 3 * (end - 1u), sizeof about);
	}
	else if (strand->hold[0].how == LRG_SOFT_HOLD_FREE && strand->hold[1].how == LRG_SOFT_HOLD_FREE)
	{
		for (i = first; i < end; i++)
		{
			mass += self->mass[i];
			for (k = 0; k < 3; k++)
				mean[k] += self->mass[i] * self->v[3 * i + k];
		}
		for (k = 0; k < 3; k++)
			mean[k] /= mass;
	}
	for (i = first; i < end; i++)
	{
		gdouble arm[3], own[3];

		for (k = 0; k < 3; k++)
			arm[k] = self->x[3 * i + k] - about[k];
		soft_cross (spin, arm, own);
		for (k = 0; k < 3; k++)
			own[k] = self->v[3 * i + k] - mean[k] - own[k];
		moving += self->mass[i] * soft_dot (own, own);
	}
	for (k = 0; k < 2; k++)
		if (is_carried (strand, k) && !(k == 0 && strand->hold[0].how == LRG_SOFT_HOLD_CLAMPED))
		{
			gdouble own[3];

			for (i = 0; i < 3; i++)
				own[i] = strand->guest[k]->v[i] - mean[i];
			moving += strand->guest[k]->mass * soft_dot (own, own);
		}
	for (i = first; i + 1u < end; i++)
	{
		Piece         p;
		gdouble       stress[6];
		const gdouble l = self->length[i];

		look_at_piece (self->x + 3 * i, self->q + 4 * i, self->x + 3 * i + 3, self->q + 4 * i + 4, l, &p);
		for (k = 0; k < 6; k++)
		{
			const gdouble rate = (p.strain[k] - self->strain[6 * i + k]) / step->b;
			const gdouble rest = (k >= 3 ? strand->curl : 1.0) * self->made[6 * i + k] + self->set[6 * i + k];

			strained += l * self->stiff[6 * i + k] * rate * rate;
			if (heat != NULL)
				_lrg_soft_heat_add (heat, i, SOFT_LOST_DAMPED, step->h * brakes * l * self->stiff[6 * i + k] * rate * rate);
			stress[k] = self->stiff[6 * i + k] * (p.strain[k] - rest);
		}
		let_yield (self, strand, step, i, &p);
		if (self->numbers.breaks < G_MAXDOUBLE && step->yielding > 0.0 && self->numbers.yields >= self->numbers.breaks &&
		    find_stress (self, strand, i, stress) > self->numbers.breaks)
		{
			strand->snaps = TRUE;
			strand->snap_at = i - first;
		}
		memcpy (self->strain + 6 * i, p.strain, sizeof p.strain);
	}
	strand->pace = soft_find_pace (strand->swing, strained, moving, strand->lowest);
	strand->fresh = FALSE;
	return TRUE;
}

/* ==== asking ==== */

gdouble
lrg_soft_rods_get_load (LrgSoftRods *self,
                        guint        strand,
                        gdouble      at,
                        gdouble     *out_force,
                        gdouble     *out_moment)
{
	const SoftStrand *s;
	guint             i, k;
	Piece             p;
	gdouble           stress[6], pull[3], bend[3];

	g_return_val_if_fail (LRG_IS_SOFT_RODS (self), 0.0);
	for (k = 0; k < 3; k++)
	{
		if (out_force != NULL)
			out_force[k] = 0.0;
		if (out_moment != NULL)
			out_moment[k] = 0.0;
	}
	if (strand >= self->strands->len || g_array_index (self->strands, SoftStrand, strand).n == 0)
		return 0.0;
	s = &g_array_index (self->strands, SoftStrand, strand);
	for (i = s->first; i + 2u < s->first + s->n && at > self->length[i]; i++)
		at -= self->length[i];
	look_at_piece (self->x + 3 * i, self->q + 4 * i, self->x + 3 * i + 3, self->q + 4 * i + 4, self->length[i], &p);
	for (k = 0; k < 6; k++)
		stress[k] = self->stiff[6 * i + k] * (p.strain[k] - (k >= 3 ? s->curl : 1.0) * self->made[6 * i + k] - self->set[6 * i + k]);
	soft_matrix_apply (p.turn, stress, pull);
	soft_matrix_apply (p.turn, stress + 3, bend);
	for (k = 0; k < 3; k++)
	{
		if (out_force != NULL)
			out_force[k] = pull[k];
		if (out_moment != NULL)
			out_moment[k] = bend[k];
	}
	return find_stress (self, s, i, stress) / MIN (self->numbers.yields, self->numbers.breaks);
}

void
_lrg_soft_measure_piece (const gdouble *x1,
                         const gdouble *q1,
                         const gdouble *x2,
                         const gdouble *q2,
                         gdouble        length,
                         gdouble       *out)
{
	Piece p;

	look_at_piece (x1, q1, x2, q2, length, &p);
	memcpy (out, p.strain, sizeof p.strain);
}
