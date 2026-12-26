/* lrg-soft-cage.c
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The mechanics of a soft body: cubes of eight corners.  Each is strained in the space of
 * its own turn (corotational), by the matrix of a cube with nine incompatible modes that
 * are condensed out (known: Wilson; Taylor, Beresford and Wilson), so that it bends and
 * keeps its volume without locking.  What swells a cube evenly is taken out of that matrix
 * and done by its true volume J instead, since a corotational cube loses volume when it is
 * strained far.
 */

#include "config.h"

#include "lrg-soft-private.h"

#define FILM_ON_FILM (0.25)         /* of its volume, a guess */
#define FILM_STOPS  (2e5)          /* Pa by the square of what is beyond that: some 10 kPa when it is flat; chosen */
#define CRUMPLES    (4.0)          /* loss factor of film without gas behind it, a guess */
#define LIMP_BELOW  (500.0)        /* Pa */
#define BRACE (1.0)

typedef gfloat Four __attribute__ ((vector_size (16)));

/* ==== the matrix of a cube ==== */

/* derivatives of the shapes of the corners at a place of the unit cube */
static void
find_slopes (const gdouble *at,
             gdouble      (*out)[3])
{
	guint c, k;

	for (c = 0; c < 8; c++)
	{
		gdouble value[3], slope[3];

		for (k = 0; k < 3; k++)
		{
			const gboolean high = (c >> k & 1u) != 0;

			value[k] = high ? at[k] : 1.0 - at[k];
			slope[k] = high ? 1.0 : -1.0;
		}
		out[c][0] = slope[0] * value[1] * value[2];
		out[c][1] = value[0] * slope[1] * value[2];
		out[c][2] = value[0] * value[1] * slope[2];
	}
}

/* six strains (xx yy zz, and yz zx xy twice) from a displacement whose slopes are @s */
static void
fill_strain (const gdouble *s,
             gdouble      (*b)[33],
             guint          column)
{
	b[0][column] = s[0];
	b[1][column + 1] = s[1];
	b[2][column + 2] = s[2];
	b[3][column + 1] = s[2];
	b[3][column + 2] = s[1];
	b[4][column] = s[2];
	b[4][column + 2] = s[0];
	b[5][column] = s[1];
	b[5][column + 1] = s[0];
}

static void
make_cube (gdouble  poisson,
           gdouble *out)
{
	const gdouble lame = poisson / ((1.0 + poisson) * (1.0 - 2.0 * poisson));
	const gdouble shear = 0.5 / (1.0 + poisson);
	const gdouble off = 0.5 / sqrt (3.0);
	gdouble       k[33][33] = { { 0.0 } };
	gdouble       inner[81], factor[81], back[9 * 24];
	guint         g, i, j, m;

	for (g = 0; g < 8; g++)
	{
		const gdouble at[3] = { 0.5 + ((g & 1u) != 0 ? off : -off), 0.5 + ((g & 2u) != 0 ? off : -off), 0.5 + ((g & 4u) != 0 ? off : -off) };
		gdouble       slopes[8][3];
		gdouble       b[6][33] = { { 0.0 } };
		gdouble       db[6][33];

		find_slopes (at, slopes);
		for (i = 0; i < 8; i++)
			fill_strain (slopes[i], b, 3 * i);
		for (i = 0; i < 3; i++)
		{
			gdouble s[3] = { 0.0, 0.0, 0.0 };

			/* 1 - (2 x - 1)^2, whose mean slope is 0 */
			s[i] = -4.0 * (2.0 * at[i] - 1.0);
			fill_strain (s, b, 24 + 3 * i);
		}
		for (j = 0; j < 33; j++)
		{
			const gdouble even = lame * (b[0][j] + b[1][j] + b[2][j]);

			for (i = 0; i < 6; i++)
				db[i][j] = i < 3 ? even + 2.0 * shear * b[i][j] : shear * b[i][j];
		}
		for (i = 0; i < 33; i++)
			for (j = 0; j < 33; j++)
				for (m = 0; m < 6; m++)
					k[i][j] += b[m][i] * db[m][j] / 8.0;
	}
	for (i = 0; i < 9; i++)
	{
		for (j = 0; j < 9; j++)
			inner[9 * i + j] = k[24 + i][24 + j];
		for (j = 0; j < 24; j++)
			back[24 * i + j] = k[24 + i][j];
	}
	if (_lrg_soft_factor (inner, factor, 9))
		_lrg_soft_solve (factor, 9, back, 24);
	for (i = 0; i < 24; i++)
		for (j = 0; j < 24; j++)
		{
			const gdouble gi = (((i / 3u) >> (i % 3u)) & 1u) != 0 ? 0.25 : -0.25;
			const gdouble gj = (((j / 3u) >> (j % 3u)) & 1u) != 0 ? 0.25 : -0.25;
			gdouble       sum = k[i][j] - lame * gi * gj;

			for (m = 0; m < 9; m++)
				sum -= k[i][24 + m] * back[24 * m + j];
			out[24 * i + j] = sum;
		}
}

/* +1 or -1: corner @c in mode @m; bit 0 of a mode is a difference along x, and so on */
static inline gdouble
sign_of (guint m,
         guint c)
{
	const guint lows = m & ~c;

	return ((lows ^ lows >> 1 ^ lows >> 2) & 1u) != 0 ? -1.0 : 1.0;
}

/* A cube looks the same from all sides, so among sums and differences of its corners nearly
 * all of its matrix is 0. */
static void
thin_out (LrgSoftBody   *self,
          const gdouble *cube)
{
	guint i, j, c, d;

	self->n_cube = 0;
	self->corner[0] = (gfloat) cube[0];
	self->corner[1] = (gfloat) cube[1];
	for (i = 0; i < 24; i++)
		for (j = 0; j < 24; j++)
		{
			gdouble sum = 0.0;

			for (c = 0; c < 8; c++)
				for (d = 0; d < 8; d++)
					sum += sign_of (i / 3u, c) * sign_of (j / 3u, d) * cube[24 * (3 * c + i % 3u) + 3 * d + j % 3u] / 64.0;
			if (fabs (sum) < 1e-9)
				continue;
			g_assert (self->n_cube < SOFT_CUBE_MOST);
			self->cube[self->n_cube] = (gfloat) sum;
			self->cube_at[2 * self->n_cube] = (guint8) i;
			self->cube_at[2 * self->n_cube + 1] = (guint8) j;
			self->n_cube++;
		}
}

void
_lrg_soft_body_refresh (LrgSoftBody *self)
{
	const SoftNumbers *m = &self->numbers;
	/* nearer to a half than this the conjugate gradients take too long */
	const gdouble      poisson = CLAMP (m->poisson, 0.0, SOFT_MOST_POISSON);
	const gdouble      dense = m->density * (1.0 + m->wetness);
	const gdouble      cube = self->size * self->size * self->size;
	gdouble            longest = 0.0;
	gdouble            whole[576];
	guint              c, i, k;

	if (self->stuffed != NULL)
	{
		_lrg_soft_stuffed_refresh (self);
		make_cube (0.0, whole);
		thin_out (self, whole);
		self->lame = 0.0;
		goto notes;
	}
	make_cube (poisson, whole);
	thin_out (self, whole);
	self->lame = m->stiffness * poisson / ((1.0 + poisson) * (1.0 - 2.0 * poisson));
	memset (self->mass, 0, self->n * sizeof *self->mass);
	for (c = 0; c < self->n_cells; c++)
		for (k = 0; k < 8; k++)
			self->mass[self->cells[8 * c + k]] += 0.125 * dense * cube * (self->film != NULL ? self->film[c] : self->ways != NULL ? MAX (self->solid[c], 0.02f) : self->fill[c]);
notes:
	for (k = 0; k < 3; k++)
	{
		gdouble low = G_MAXDOUBLE, high = -G_MAXDOUBLE;

		for (i = 0; i < self->n; i++)
		{
			low = MIN (low, self->rest[3 * i + k]);
			high = MAX (high, self->rest[3 * i + k]);
		}
		longest = MAX (longest, high - low);
	}
	self->lowest = G_PI / longest * sqrt (m->stiffness / (self->stuffed != NULL ? m->density : dense));
	if (self->pace <= 0.0)
		self->pace = self->lowest * self->lowest;
	/* a foam yields when it is only pressed together, others when their shape changes; and
	 * what stretches far without tearing comes back from it: both are guesses */
	self->crumples = m->porosity > 0.5;
	self->recovers = self->crumples && m->strain >= 1.0;
	self->told = FALSE;
}

/* ==== a cell ==== */

/* F, the mean of dx/dX in a cell, by rows */
void
_lrg_soft_find_stretch (const LrgSoftBody *self,
                        guint              cell,
                        gdouble           *out)
{
	guint c, i, j;

	memset (out, 0, 9 * sizeof *out);
	for (c = 0; c < 8; c++)
	{
		const gdouble *x = self->x + 3 * self->cells[8 * cell + c];

		for (i = 0; i < 3; i++)
			for (j = 0; j < 3; j++)
				out[3 * i + j] += (c >> j & 1u) != 0 ? x[i] : -x[i];
	}
	for (i = 0; i < 9; i++)
		out[i] *= 0.25 / self->size;
}

/* the turn in F: Müller, Bender, Chentanez and Macklin 2016, A robust method to extract the
 * rotational part of deformations (known, not looked up again) */
void
_lrg_soft_find_turn (const gdouble *f,
                     gdouble       *q)
{
	guint i, k;

	for (i = 0; i < 12; i++)
	{
		gdouble r[9], way[3] = { 0.0, 0.0, 0.0 };
		gdouble along = 0.0, size;

		soft_quat_to_matrix (q, r);
		for (k = 0; k < 3; k++)
		{
			const gdouble a[3] = { r[k], r[3 + k], r[6 + k] }, b[3] = { f[k], f[3 + k], f[6 + k] };
			gdouble       t[3];

			soft_cross (a, b, t);
			way[0] += t[0];
			way[1] += t[1];
			way[2] += t[2];
			along += soft_dot (a, b);
		}
		for (k = 0; k < 3; k++)
			way[k] /= fabs (along) + 1e-9;
		size = soft_dot (way, way);
		if (size > 1e-4)
			soft_quat_turn (q, way);
		else if (size > 0.0)
		{
			const gdouble by[4] = { 0.5 * way[0], 0.5 * way[1], 0.5 * way[2], 1.0 };

			soft_quat_multiply (by, q, q);
			soft_quat_normalize (q);
		}
		/* each round leaves a small part of this */
		if (size < 1e-13)
			break;
	}
}

#define DEFINE_CUBE_TIMES(name, Number) \
	static inline void \
	name##_sums (Number *v) \
	{ \
		guint s, c, k; \
		for (s = 1; s < 8; s <<= 1) \
			for (c = 0; c < 8; c++) \
				if ((c & s) == 0) \
					for (k = 0; k < 3; k++) \
					{ \
						const Number a = v[3 * c + k], b = v[3 * (c + s) + k]; \
						v[3 * c + k] = a + b; \
						v[3 * (c + s) + k] = b - a; \
					} \
	} \
	static inline void \
	name##_back (Number *v) \
	{ \
		guint s, c, k; \
		for (s = 1; s < 8; s <<= 1) \
			for (c = 0; c < 8; c++) \
				if ((c & s) == 0) \
					for (k = 0; k < 3; k++) \
					{ \
						const Number a = v[3 * c + k], b = v[3 * (c + s) + k]; \
						v[3 * c + k] = a - b; \
						v[3 * (c + s) + k] = a + b; \
					} \
	}

DEFINE_CUBE_TIMES (one, gfloat)
DEFINE_CUBE_TIMES (four, Four)

/* the push of a cube of stiffness 1 whose corners are off by @v */
static void
cube_times (const LrgSoftBody *self,
            const gfloat      *v,
            gfloat            *out)
{
	gfloat modes[24];
	guint  i;

	memcpy (modes, v, sizeof modes);
	one_sums (modes);
	memset (out, 0, 24 * sizeof *out);
	for (i = 0; i < self->n_cube; i++)
		out[self->cube_at[2 * i]] += self->cube[i] * modes[self->cube_at[2 * i + 1]];
	one_back (out);
}

/* the corners of a cell in its own space, less its shape at rest */
static void
find_strained (const LrgSoftBody *self,
               guint              cell,
               gfloat            *out)
{
	const gdouble *set = self->set + 6 * cell;
	const gdouble *base = self->x + 3 * self->cells[8 * cell];
	const gfloat  *r = self->matrix + 9 * cell;
	const gdouble  s = self->size;
	guint          c, k;

	for (c = 0; c < 8; c++)
	{
		const gdouble *x = self->x + 3 * self->cells[8 * cell + c];
		const gdouble  d[3] = { x[0] - base[0], x[1] - base[1], x[2] - base[2] };
		const gdouble  o[3] = { (c & 1u) != 0 ? s : 0.0, (c & 2u) != 0 ? s : 0.0, (c & 4u) != 0 ? s : 0.0 };
		const gdouble  stay[3] = { set[0] * o[0] + set[5] * o[1] + set[4] * o[2], set[5] * o[0] + set[1] * o[1] + set[3] * o[2], set[4] * o[0] + set[3] * o[1] + set[2] * o[2] };

		for (k = 0; k < 3; k++)
			out[3 * c + k] = (gfloat) (r[k] * d[0] + r[3 + k] * d[1] + r[6 + k] * d[2] - o[k] - stay[k]);
	}
}

/* ==== a substep ==== */

/* What a ball loses by its pressure.  Allen and Allen 2022: it comes back with the speed e of
 * that before, e^2 = (p + keeps) / (p + eats), for the gas gives back what the skin does not.
 * The gas is no part of what is damped here, so that the skin has to lose all of it: how much
 * that is, was measured with balls of this solver. */
static gdouble
find_loss (const LrgSoftBody *self)
{
	const gdouble p = MAX (self->press, 0.0);

	/* crumpled film eats nearly all of it: more, the slacker it is */
	if (self->film != NULL && self->eats <= 0.0)
		return self->numbers.damping + CRUMPLES * MAX (1.0 - p / LIMP_BELOW, 0.0);
	if (self->eats <= 0.0 || self->shell <= 0.0)
		return self->numbers.damping;
	return CLAMP ((-log ((p + self->keeps) / (p + self->eats)) - SOFT_BALL_FREE) / SOFT_BALL_LOSS, 0.0, 3.0);
}

static gdouble measure_volume (LrgSoftBody *self, gdouble *out_way);

/* Pa in it at a volume: p V^1.4 stays; 1.013 bar outside (known) */
static gdouble
find_gas (const LrgSoftBody *self,
          gdouble            volume)
{
	return (101325.0 + self->pressure) * self->gas * pow (self->volume / MAX (volume, 0.05 * self->volume), 1.4);
}

/* the volume of a cube by that at rest */
static gdouble
find_even (const LrgSoftBody *self,
           guint              cell)
{
	gdouble f[9];

	_lrg_soft_find_stretch (self, cell, f);
	return f[0] * (f[4] * f[8] - f[5] * f[7]) - f[1] * (f[3] * f[8] - f[5] * f[6]) + f[2] * (f[3] * f[7] - f[4] * f[6]);
}

void
_lrg_soft_body_predict (LrgSoftBody    *self,
                        const SoftStep *step)
{
	const gdouble third = (self->h > 0.0 ? step->h / self->h : 1.0) / 3.0;
	gdouble       more;
	guint         i, k;

	self->h = step->h;
	self->b = step->b;
	self->back = step->first ? step->back : 0.0;
	if (self->back > 0.0)
	{
		if (self->shell > 0.0)
			self->was_press = find_gas (self, measure_volume (self, NULL)) - 101325.0;
		for (i = 0; i < self->n_cells; i++)
		{
			const gdouble even = find_even (self, i), strain = 1.0 - even + self->set[6 * i] + self->set[6 * i + 1] + self->set[6 * i + 2];
			gdouble       slope;

			self->was_even[i] = self->stuffed == NULL ? even : _lrg_soft_stuffed_ask (self->stuffed, i, strain, 1.0 - even, &slope) - self->stuffed->soft[i] * strain;
		}
	}
	if (self->stuffed != NULL)
		self->stuffed->fresh = TRUE;
	/* what is too hard for the steps there are is taken for softer than it is, or it would
	 * fly apart: sound may go through SOFT_MOST_CELLS cubes in one of them */
	self->tame = MIN (pow (SOFT_MOST_CELLS * self->size / step->h, 2.0) * self->numbers.density / self->numbers.stiffness, 1.0);
	for (i = 0; i < 3 * self->n; i++)
	{
		self->xs[i] = step->first ? self->x[i] : self->x[i] + (self->x[i] - self->x1[i]) * third;
		self->vh[i] = step->first ? self->v[i] : self->v[i] + (self->v[i] - self->v1[i]) * third;
		/* the first guess: it gets faster as it did */
		more = step->first && !step->known ? step->gravity[i % 3u] : 3.0 * third * (self->v[i] - self->v1[i]) / step->h;
		self->x1[i] = self->x[i];
		self->v1[i] = self->v[i];
		self->x[i] = self->xs[i] + step->b * (self->vh[i] + step->b * more);
	}
	for (i = 0; i < 24 * self->n_cells; i++)
	{
		const gfloat now = self->strained[i];

		self->strained[i] = step->first ? now : now + (now - self->strained1[i]) * (gfloat) third;
		self->strained1[i] = now;
	}
	for (i = 0; i < self->n; i++)
	{
		const SoftFrame *frame;
		gdouble          way[3], q[4];

		if (self->held[i] == SOFT_NO_FRAME)
			continue;
		if (self->held[i] >= self->frames->len || !g_array_index (self->frames, SoftFrame, self->held[i]).known)
		{
			memcpy (self->x + 3 * i, self->held_at + 3 * i, 3 * sizeof (gdouble));
			continue;
		}
		frame = &g_array_index (self->frames, SoftFrame, self->held[i]);
		soft_quat_between (frame->q, frame->q0, way);
		for (k = 0; k < 3; k++)
			way[k] *= step->at;
		memcpy (q, frame->q0, sizeof q);
		soft_quat_turn (q, way);
		soft_quat_apply (q, self->held_at + 3 * i, way);
		for (k = 0; k < 3; k++)
			self->x[3 * i + k] = way[k] + frame->x0[k] + step->at * (frame->x[k] - frame->x0[k]);
	}
	self->slow = soft_find_slow (step, find_loss (self), self->pace) + (self->stuffed != NULL && step->first ? step->back : 0.0);
	/* what is lost beyond that, see pay_back () */
	self->refund = 0.0;
	if (self->back > 0.0)
	{
		/* What trembles faster than the whole of it can swing is noise, of threads that get tight
		 * and loose again: given back, a pillow hummed for ever and burst its seam. */
		const gdouble whole = MIN (self->lowest * self->lowest / MAX (self->pace, 1e-12), 1.0);
		const gdouble taken = sqrt (MAX (self->pace, 1e-12)) * step->b * (1.0 + self->slow);

		/* a filling has its loss in its curve, and what its shape loses is put in whole */
		self->refund = whole * whole * (self->stuffed != NULL ? 1.0 : CLAMP (2.0 * (1.0 + self->slow) * (1.0 - step->damping * find_loss (self) / taken), 0.0, 1.0));
	}
}

/* volume within the mesh, and which way each corner of the cage makes it larger */
static gdouble
measure_volume (LrgSoftBody *self,
                gdouble     *out_way)
{
	g_autofree gdouble *points = g_new (gdouble, 3 * self->n_vertices);
	gdouble             volume = 0.0;
	guint               i, c, k;

	for (i = 0; i < self->n_vertices; i++)
	{
		const guint *corners = self->cells + 8 * self->in_cell[i];

		for (k = 0; k < 3; k++)
		{
			gdouble sum = 0.0;

			for (c = 0; c < 8; c++)
				sum += self->shares[8 * i + c] * (self->x[3 * corners[c] + k] - self->x[k]);
			points[3 * i + k] = sum;
		}
	}
	if (out_way != NULL)
		memset (out_way, 0, 3 * self->n * sizeof *out_way);
	for (i = 0; i < self->n_triangles; i++)
	{
		const guint *t = self->triangles + 3 * i;
		guint        j;

		for (j = 0; j < 3; j++)
		{
			const guint    v = t[j];
			const guint   *corners = self->cells + 8 * self->in_cell[v];
			gdouble        way[3];

			soft_cross (points + 3 * t[(j + 1u) % 3u], points + 3 * t[(j + 2u) % 3u], way);
			if (j == 0)
				volume += soft_dot (points + 3 * v, way) / 6.0;
			for (c = 0; out_way != NULL && c < 8; c++)
				for (k = 0; k < 3; k++)
					out_way[3 * corners[c] + k] += self->shares[8 * v + c] * way[k] / 6.0;
		}
	}
	return volume;
}

gdouble
_lrg_soft_body_measure_volume (LrgSoftBody *self)
{
	return measure_volume (self, NULL);
}

void
_lrg_soft_body_assemble (LrgSoftBody    *self,
                         const SoftStep *step)
{
	const SoftNumbers *m = &self->numbers;
	const gdouble      by = 1.0 / (step->b * step->b);
	const gdouble      firm = self->tame * m->stiffness * self->size;
	const gdouble      lame = self->tame * self->lame;
	const gdouble      cube = self->size * self->size * self->size;
	const gdouble      locked = m->porosity > 0.3 ? MIN ((1.0 - m->porosity) / 0.6, 0.9) : 0.0;     /* Ashby 2006 */
	guint              i, j, c, k;

	for (i = 0; i < self->n; i++)
	{
		memset (self->block + 9 * i, 0, 9 * sizeof (gdouble));
		for (k = 0; k < 3; k++)
		{
			self->g[3 * i + k] = self->mass[i] * (by * (self->x[3 * i + k] - self->xs[3 * i + k] - step->b * self->vh[3 * i + k]) - step->gravity[k]);
			self->block[9 * i + 4 * k] = self->mass[i] * by;
		}
	}
	if (self->shell > 0.0)
	{
		const gdouble volume = MAX (measure_volume (self, self->gas_way), 0.05 * self->volume);
		const gdouble all = find_gas (self, volume);

		self->press = all - 101325.0;
		self->gas_firm = 1.4 * all / volume;
		self->gas_firm *= 1.0 - self->back;
		for (i = 0; i < 3 * self->n; i++)
			self->g[i] -= (self->press + self->back * (self->was_press - self->press)) * self->gas_way[i];
	}
	for (c = 0; c < self->n_cells; c++)
	{
		const guint *corners = self->cells + 8 * c;
		gfloat      *r = self->matrix + 9 * c, *swell = self->swell + 24 * c;
		gdouble      f[9], turn[9], cofactor[9];
		gfloat       u[24], push[24];
		gdouble      even, press;

		_lrg_soft_find_stretch (self, c, f);
		_lrg_soft_find_turn (f, self->turn + 4 * c);
		soft_quat_to_matrix (self->turn + 4 * c, turn);
		for (k = 0; k < 9; k++)
			r[k] = (gfloat) turn[k];
		find_strained (self, c, u);
		for (k = 0; k < 24; k++)
			u[k] += (gfloat) self->slow * (u[k] - self->strained[24 * c + k]);
		cube_times (self, u, push);
		/* the true volume */
		for (i = 0; i < 3; i++)
			for (j = 0; j < 3; j++)
				cofactor[3 * i + j] = f[3 * ((i + 1u) % 3u) + (j + 1u) % 3u] * f[3 * ((i + 2u) % 3u) + (j + 2u) % 3u] -
				                      f[3 * ((i + 1u) % 3u) + (j + 2u) % 3u] * f[3 * ((i + 2u) % 3u) + (j + 1u) % 3u];
		even = f[0] * cofactor[0] + f[1] * cofactor[1] + f[2] * cofactor[2];
		press = lame * (even + self->back * (self->was_even[c] - even) - 1.0 - self->set[6 * c] - self->set[6 * c + 1] - self->set[6 * c + 2]);
		self->firm[c] = (gfloat) ((1.0 - self->back) * lame * cube * self->fill[c]);
		if (self->stuffed != NULL)
		{
			/* what is in it pushes back by a curve; the matrix has a part of that already */
			const gdouble strain = 1.0 - even + self->set[6 * c] + self->set[6 * c + 1] + self->set[6 * c + 2];
			gdouble       slope;
			/* air has to get out of it, and in again: by how fast it goes */
			const gdouble breath = self->stuffed->gasps > 0.0 && even >= 1.0 - self->stuffed->last[c] ? 0.0 : self->stuffed->air[c] / step->h;
			const gdouble own = self->stuffed->soft[c];
			const gdouble alone = _lrg_soft_stuffed_ask (self->stuffed, c, strain, 1.0 - even, &slope);
			const gdouble whole = alone + self->back * (self->was_even[c] - alone + own * strain) + breath * (1.0 - even - self->stuffed->last[c]);

			press = -self->tame * (whole - own * strain) * cube * self->solid[c];
			self->firm[c] = (gfloat) (self->tame * MAX ((1.0 - self->back) * (slope - own) + breath, 0.0) * cube * self->solid[c]);
			/* What a push does when its cube turns and shears is left out of the matrix, as it can
			 * be negative.  Where that is more than the shape is stiff the looks would go to and
			 * fro for ever: so much is put in its place, which only makes them shorter. */
			self->stuffed->brace[c] = (gfloat) (self->fill[c] + BRACE * fabs (whole) / m->stiffness * self->solid[c]);
		}
		else if (even < locked)
		{
			/* its cells touch: as stiff as what they are made of, or nearly */
			press += 20.0 * self->tame * m->stiffness * (even - locked);
			self->firm[c] += (gfloat) (20.0 * self->tame * m->stiffness * cube * self->fill[c]);
		}
		if (self->stuffed == NULL)
			press *= cube * self->fill[c];
		if (self->film != NULL && even < FILM_ON_FILM)
		{
			/* its gas is gone and film lies on film: without a stop it went through itself */
			press -= cube * FILM_STOPS * (FILM_ON_FILM - even) * (FILM_ON_FILM - even);
			self->firm[c] += (gfloat) (cube * 2.0 * FILM_STOPS * (FILM_ON_FILM - even));
		}
		for (k = 0; k < 8; k++)
			for (i = 0; i < 3; i++)
			{
				gdouble sum = 0.0;

				for (j = 0; j < 3; j++)
					sum += (k >> j & 1u) != 0 ? cofactor[3 * i + j] : -cofactor[3 * i + j];
				swell[3 * k + i] = (gfloat) (0.25 * sum / self->size);
			}
		for (k = 0; k < 8; k++)
		{
			gdouble      *g = self->g + 3 * corners[k], *block = self->block + 9 * corners[k];
			const gdouble a = firm * self->fill[c], braced = self->stuffed != NULL ? firm * self->stuffed->brace[c] : a;

			for (i = 0; i < 3; i++)
				g[i] += a * (r[3 * i] * push[3 * k] + r[3 * i + 1] * push[3 * k + 1] + r[3 * i + 2] * push[3 * k + 2]) + press * swell[3 * k + i];
			{
				/* R (a I + b s s^T) R^T, with s which corner it is */
				const gdouble at[3] = { (k & 1u) != 0 ? 1.0 : -1.0, (k & 2u) != 0 ? 1.0 : -1.0, (k & 4u) != 0 ? 1.0 : -1.0 };
				const gdouble stay = braced * (1.0 + self->slow), between = stay * self->corner[1], own = stay * self->corner[0] - between;
				gdouble       way[3];

				for (i = 0; i < 3; i++)
					way[i] = r[3 * i] * at[0] + r[3 * i + 1] * at[1] + r[3 * i + 2] * at[2];
				for (i = 0; i < 3; i++)
					for (j = 0; j < 3; j++)
						block[3 * i + j] += (i == j ? own : 0.0) + between * way[i] * way[j] + self->firm[c] * swell[3 * k + i] * swell[3 * k + j];
			}
		}
	}
	if (self->stuffed != NULL)
		_lrg_soft_stuffed_assemble_links (self);
	if (self->lifts)
	{
		/* the air it pushes away less the gas in it, and what brakes it, on all alike */
		const gdouble volume = MAX (_lrg_soft_body_measure_volume (self), 0.0);
		const gdouble gas = self->shell > 0.0 ? self->gas_density * (101325.0 + self->pressure) / 101325.0 * self->gas * self->volume : 0.0;
		const gdouble wide = G_PI * pow (3.0 * volume / (4.0 * G_PI), 2.0 / 3.0);
		gdouble       all = 0.0, by_mass, v[3] = { 0.0, 0.0, 0.0 };

		for (i = 0; i < self->n; i++)
		{
			all += self->mass[i];
			for (k = 0; k < 3; k++)
				v[k] += self->mass[i] * self->v[3 * i + k];
		}
		for (k = 0; k < 3; k++)
			v[k] = self->blown[k] - v[k] / all;
		by_mass = 0.5 * step->air * self->drag * wide * soft_length (v) / all;
		/* light things: no more than stops them in this step */
		by_mass = by_mass / (1.0 + by_mass * step->b);
		for (i = 0; i < self->n; i++)
			for (k = 0; k < 3; k++)
				self->g[3 * i + k] += self->mass[i] * ((step->air * volume - gas) / all * step->gravity[k] - by_mass * v[k]);
	}
	for (i = 0; i < self->n; i++)
		if (self->held[i] != SOFT_NO_FRAME)
			memset (self->g + 3 * i, 0, 3 * sizeof (gdouble));
	if (self->shell > 0.0)
		for (i = 0; i < self->n; i++)
			for (k = 0; k < 3; k++)
				self->block[9 * i + 4 * k] += self->gas_firm * self->gas_way[3 * i + k] * self->gas_way[3 * i + k];
}

gboolean
_lrg_soft_body_factor (LrgSoftBody *self)
{
	guint i, k;

	for (i = 0; i < self->n; i++)
	{
		gdouble *b = self->block + 9 * i;
		gdouble  l[9];
		gdouble  one[9] = { 1.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 1.0 };

		if (self->held[i] != SOFT_NO_FRAME)
		{
			memset (b, 0, 9 * sizeof *b);
			continue;
		}
		if (!_lrg_soft_factor (b, l, 3))
			return FALSE;
		_lrg_soft_solve (l, 3, one, 3);
		for (k = 0; k < 9; k++)
			b[k] = one[k];
	}
	return TRUE;
}

void
_lrg_soft_body_precondition (LrgSoftBody   *self,
                             const gdouble *r,
                             gdouble       *out)
{
	guint i;

	for (i = 0; i < self->n; i++)
		soft_matrix_apply (self->block + 9 * i, r + 3 * i, out + 3 * i);
}

void
_lrg_soft_body_apply (LrgSoftBody    *self,
                      const gdouble  *p,
                      gdouble        *out)
{
	const gdouble by = 1.0 / (self->b * self->b);
	const gfloat  firm = (gfloat) (self->tame * self->numbers.stiffness * self->size * (1.0 + self->slow));
	const gfloat *fill = self->stuffed != NULL ? self->stuffed->brace : self->fill;
	guint         c, i, k;

	for (i = 0; i < 3 * self->n; i++)
		out[i] += self->mass[i / 3u] * by * p[i];
	/* four cells at a time */
	for (c = 0; c < self->n_cells; c += 4)
	{
		const guint n = MIN (self->n_cells - c, 4u);
		Four        v[24], own[24], push[24] = { { 0.0f } }, r[9], swell[24], even = { 0.0f }, a = { 0.0f }, full = { 0.0f };
		guint       j;

		memset (v, 0, sizeof v);
		memset (r, 0, sizeof r);
		memset (swell, 0, sizeof swell);
		for (j = 0; j < n; j++)
		{
			const guint  *corners = self->cells + 8 * (c + j);
			const gfloat *m = self->matrix + 9 * (c + j), *w = self->swell + 24 * (c + j);

			for (k = 0; k < 8; k++)
			{
				const gdouble *q = p + 3 * corners[k];

				v[3 * k][j] = (gfloat) q[0];
				v[3 * k + 1][j] = (gfloat) q[1];
				v[3 * k + 2][j] = (gfloat) q[2];
			}
			for (k = 0; k < 9; k++)
				r[k][j] = m[k];
			for (k = 0; k < 24; k++)
				swell[k][j] = w[k];
			a[j] = firm * fill[c + j];
			full[j] = self->firm[c + j];
		}
		for (k = 0; k < 24; k += 3)
		{
			own[k] = r[0] * v[k] + r[3] * v[k + 1] + r[6] * v[k + 2];
			own[k + 1] = r[1] * v[k] + r[4] * v[k + 1] + r[7] * v[k + 2];
			own[k + 2] = r[2] * v[k] + r[5] * v[k + 1] + r[8] * v[k + 2];
			even += swell[k] * v[k] + swell[k + 1] * v[k + 1] + swell[k + 2] * v[k + 2];
		}
		four_sums (own);
		for (i = 0; i < self->n_cube; i++)
		{
			const gfloat one = self->cube[i];
			const Four   by = { one, one, one, one };

			push[self->cube_at[2 * i]] += by * own[self->cube_at[2 * i + 1]];
		}
		four_back (push);
		even *= full;
		for (k = 0; k < 24; k += 3)
		{
			v[k] = a * (r[0] * push[k] + r[1] * push[k + 1] + r[2] * push[k + 2]) + even * swell[k];
			v[k + 1] = a * (r[3] * push[k] + r[4] * push[k + 1] + r[5] * push[k + 2]) + even * swell[k + 1];
			v[k + 2] = a * (r[6] * push[k] + r[7] * push[k + 1] + r[8] * push[k + 2]) + even * swell[k + 2];
		}
		for (j = 0; j < n; j++)
		{
			const guint *corners = self->cells + 8 * (c + j);

			for (k = 0; k < 8; k++)
			{
				gdouble *to = out + 3 * corners[k];

				to[0] += v[3 * k][j];
				to[1] += v[3 * k + 1][j];
				to[2] += v[3 * k + 2][j];
			}
		}
	}
	if (self->shell > 0.0)
	{
		gdouble sum = 0.0;

		for (i = 0; i < 3 * self->n; i++)
			sum += self->gas_way[i] * p[i];
		sum *= self->gas_firm;
		for (i = 0; i < 3 * self->n; i++)
			out[i] += sum * self->gas_way[i];
	}
	if (self->stuffed != NULL)
		_lrg_soft_stuffed_apply_links (self, p, out);
	for (i = 0; i < self->n; i++)
		if (self->held[i] != SOFT_NO_FRAME)
			memset (out + 3 * i, 0, 3 * sizeof *out);
}

gdouble
_lrg_soft_body_move (LrgSoftBody   *self,
                     const gdouble *by)
{
	gdouble largest = 0.0;
	guint   i;

	for (i = 0; i < 3 * self->n; i++)
	{
		self->x[i] += by[i];
		largest = MAX (largest, fabs (by[i]));
	}
	return largest / self->size;
}

/* ==== after it ==== */

static void
let_yield (LrgSoftBody    *self,
           const SoftStep *step,
           guint           cell)
{
	const SoftNumbers *m = &self->numbers;
	gdouble           *set = self->set + 6 * cell;
	const gfloat      *r = self->matrix + 9 * cell;
	gdouble            f[9], e[6], s[6];
	gdouble            even, much;
	guint              i, j, k;

	if (self->stuffed != NULL)
	{
		/* a part of a dent comes and goes slowly; the rest follows its curve */
		const SoftStuffed *in = self->stuffed;
		const gdouble      now = in->time[cell] > 0.0 && step->comes_back > 0.0 ? -expm1 (-step->h / in->time[cell]) : 1.0;
		const gdouble      most = step->comes_back > 0.0 ? in->slow[cell] : 0.0;
		gdouble            whole[6];

		_lrg_soft_find_stretch (self, cell, f);
		for (k = 0; k < 6; k++)
		{
			static const guint at[6][2] = { { 0, 0 }, { 1, 1 }, { 2, 2 }, { 1, 2 }, { 2, 0 }, { 0, 1 } };

			i = at[k][0];
			j = at[k][1];
			whole[k] = 0.5 * (r[i] * f[j] + r[3 + i] * f[3 + j] + r[6 + i] * f[6 + j]) + 0.5 * (r[j] * f[i] + r[3 + j] * f[3 + i] + r[6 + j] * f[6 + i]) - (k < 3 ? 1.0 : 0.0);
			set[k] = CLAMP (set[k] + (most * whole[k] - (k == 1u ? in->sunk[cell] : 0.0) - set[k]) * (k == 1u && in->sunk[cell] > 0.0 ? MIN (now, step->h / 0.5) : now), -0.95, 5.0);
		}
		even = f[0] * (f[4] * f[8] - f[5] * f[7]) - f[1] * (f[3] * f[8] - f[5] * f[6]) + f[2] * (f[3] * f[7] - f[4] * f[6]);
		much = CLAMP (1.0 - even, -50.0, 2.0);
		if (_lrg_soft_thing_look (LRG_SOFT_THING (self))->heat != NULL)
		{
			/* What it pushes with above what it will give back on the way out, and the air that is pressed
			 * through it.  Turning round it may give a little of that back. */
			const gdouble goes = much - in->last[cell], way = _lrg_soft_stuffed_turn (in, cell, much);
			gdouble       slope;
			const gdouble pushes = MAX (_lrg_soft_stuffed_ask (in, cell, much + set[0] + set[1] + set[2], much, &slope), 0.0);
			const gdouble keeps = (1.0 - in->loss[cell]) / (1.0 - 0.5 * in->loss[cell] * (1.0 - way));
			const gdouble air = in->gasps > 0.0 && goes <= 0.0 ? 0.0 : in->air[cell] / step->h * goes;

			_lrg_soft_heat_add (_lrg_soft_thing_look (LRG_SOFT_THING (self))->heat, cell, SOFT_LOST_DAMPED,
			                    (pushes * (1.0 - keeps) + air) * goes * self->tame * pow (self->size, 3.0) * self->solid[cell]);
		}
		in->way[cell] = _lrg_soft_stuffed_turn (in, cell, much);
		in->last[cell] = much;
		_lrg_soft_stuffed_stiffen (self, cell, much + set[0] + set[1] + set[2], step->h);
		return;
	}
	if (self->recovers && step->comes_back > 0.0)
	{
		const gdouble stays = exp (-step->h / step->comes_back);

		for (k = 0; k < 6; k++)
			set[k] *= stays;
	}
	if (step->yielding <= 0.0 || m->yields >= G_MAXDOUBLE)
		return;
	_lrg_soft_find_stretch (self, cell, f);
	for (k = 0; k < 6; k++)
	{
		static const guint at[6][2] = { { 0, 0 }, { 1, 1 }, { 2, 2 }, { 1, 2 }, { 2, 0 }, { 0, 1 } };
		gdouble            sum = 0.0;

		i = at[k][0];
		j = at[k][1];
		sum += 0.5 * (r[i] * f[j] + r[3 + i] * f[3 + j] + r[6 + i] * f[6 + j]);
		sum += 0.5 * (r[j] * f[i] + r[3 + j] * f[3 + i] + r[6 + j] * f[6 + i]);
		e[k] = sum - (k < 3 ? 1.0 : 0.0) - set[k];
	}
	even = e[0] + e[1] + e[2];
	if (!self->crumples)
		for (k = 0; k < 3; k++)
			e[k] -= even / 3.0;
	for (k = 0; k < 6; k++)
		s[k] = self->tame * (2.0 * m->shear * e[k] + (self->crumples && k < 3 ? self->lame * even : 0.0));
	much = s[0] * s[0] + s[1] * s[1] + s[2] * s[2] + 2.0 * (s[3] * s[3] + s[4] * s[4] + s[5] * s[5]);
	much = sqrt (self->crumples ? much : 1.5 * much);       /* von Mises, for what does not crumple */
	if (much <= m->yields)
		return;
	much = step->yielding * (1.0 - m->yields / much);
	if (_lrg_soft_thing_look (LRG_SOFT_THING (self))->heat != NULL)
	{
		/* what was strained before less what is after: s e / 2 of each, those of shear twice */
		gdouble all = 0.0;

		for (k = 0; k < 6; k++)
			all += (k < 3 ? 1.0 : 2.0) * s[k] * e[k];
		_lrg_soft_heat_add (_lrg_soft_thing_look (LRG_SOFT_THING (self))->heat, cell, SOFT_LOST_BENT,
		                    0.5 * all * (1.0 - (1.0 - much) * (1.0 - much)) * pow (self->size, 3.0) * self->fill[cell]);
	}
	/* no further than half its size at once */
	for (k = 0; k < 6; k++)
		set[k] = CLAMP (set[k] + much * e[k], -0.95, 5.0);
}

/* A step that begins afresh loses at least m |v' - v|^2 / 2 of what swings (the springs' part is more
 * or nothing).  What of that no material took goes back into the swing, in the same step: all speeds
 * grow alike, so that there is never more than there was before it.  What it has as a whole, along
 * and round, is left alone, unless it stands on something: then all that moves there is meant,
 * see pay_back_all () of lrg-soft-world.c. */
static void
pay_back (LrgSoftBody    *self,
          const SoftStep *step)
{
	gdouble lost = 0.0, swings = 0.0, mass = 0.0, more;
	gdouble mean[3] = { 0.0, 0.0, 0.0 }, middle[3] = { 0.0, 0.0, 0.0 }, was[3] = { 0.0, 0.0, 0.0 };
	gdouble spin[3] = { 0.0, 0.0, 0.0 }, turns[9] = { 0.0 }, l[9];
	guint   i, j, k;

	self->eaten = self->owed = 0.0;
	if (!self->leans || step->back <= 0.0)
		return;
	for (i = 0; i < self->n; i++)
	{
		mass += self->mass[i];
		for (k = 0; k < 3; k++)
		{
			mean[k] += self->mass[i] * self->v[3 * i + k];
			was[k] += self->mass[i] * self->v1[3 * i + k];
			middle[k] += self->mass[i] * self->x[3 * i + k];
		}
	}
	for (k = 0; k < 3; k++)
	{
		mean[k] /= mass;
		was[k] /= mass;
		middle[k] /= mass;
	}
	for (i = 0; i < self->n; i++)
	{
		gdouble by[3];

		for (k = 0; k < 3; k++)
			by[k] = self->v[3 * i + k] - self->v1[3 * i + k] - (self->aloft ? mean[k] - was[k] : 0.0);
		lost += 0.5 * self->mass[i] * soft_dot (by, by);
	}
	self->eaten = (1.0 - self->refund) * lost;
	if (!(self->refund > 0.0))
		return;
	if (!self->aloft)
	{
		/* with what lies on it */
		self->owed = self->refund * lost;
		return;
	}
	for (i = 0; i < self->n; i++)
	{
		gdouble off[3], own[3], t[3];

		for (k = 0; k < 3; k++)
		{
			off[k] = self->x[3 * i + k] - middle[k];
			own[k] = self->v[3 * i + k] - mean[k];
		}
		soft_cross (off, own, t);
		for (k = 0; k < 3; k++)
		{
			spin[k] += self->mass[i] * t[k];
			for (j = 0; j < 3; j++)
				turns[3 * k + j] += self->mass[i] * ((k == j ? soft_dot (off, off) : 0.0) - off[k] * off[j]);
		}
	}
	if (!_lrg_soft_factor (turns, l, 3))
		return;
	_lrg_soft_solve (l, 3, spin, 1);
	for (j = 0, more = 0.0; j < 2; j++)
	{
		for (i = 0; i < self->n; i++)
		{
			gdouble off[3], own[3];

			for (k = 0; k < 3; k++)
				off[k] = self->x[3 * i + k] - middle[k];
			soft_cross (spin, off, own);
			for (k = 0; k < 3; k++)
			{
				own[k] = self->v[3 * i + k] - mean[k] - own[k];
				if (j == 1)
					self->v[3 * i + k] += more * own[k];
			}
			swings += 0.5 * self->mass[i] * soft_dot (own, own);
		}
		if (j == 0 && !(swings > 0.5 * mass * SOFT_SWINGS * SOFT_SWINGS))
			return;
		if (j == 0)
			more = MIN (sqrt (1.0 + self->refund * lost / swings) - 1.0, SOFT_MOST_BACK);
	}
}

gboolean
_lrg_soft_body_finish (LrgSoftBody    *self,
                       const SoftStep *step)
{
	gdouble  mean[3] = { 0.0, 0.0, 0.0 };
	gdouble  middle[3] = { 0.0, 0.0, 0.0 };
	gdouble  spin[3] = { 0.0, 0.0, 0.0 };
	gdouble  mass = 0.0;
	gdouble  moving = self->ridden;
	gdouble  strained = 0.0;
	gboolean held = self->leans;
	gboolean good = TRUE;
	SoftHeat *const heat = _lrg_soft_thing_look (LRG_SOFT_THING (self))->heat;
	const gdouble   brakes = heat != NULL ? step->damping * find_loss (self) / sqrt (MAX (self->pace, 1e-12)) : 0.0;     /* s */
	guint    i, c, k;

	for (i = 0; i < self->n; i++)
	{
		for (k = 0; k < 3; k++)
		{
			self->v[3 * i + k] = (self->x[3 * i + k] - self->xs[3 * i + k]) / step->b;
			good = good && isfinite (self->v[3 * i + k]) && fabs (self->v[3 * i + k]) < 1e4;
			mean[k] += self->mass[i] * self->v[3 * i + k];
			middle[k] += self->mass[i] * self->x[3 * i + k];
		}
		mass += self->mass[i];
		held = held || self->held[i] != SOFT_NO_FRAME;
	}
	if (!good)
	{
		/* What broke was broken before it showed: as it was a step ago it would stay a wreck.
		 * So it gets the shape back that it was made in, where it lies. */
		gdouble was[3] = { 0.0, 0.0, 0.0 }, own[3] = { 0.0, 0.0, 0.0 }, q[4] = { 0.0, 0.0, 0.0, 1.0 };
		const gdouble *turn = self->turn + 4 * (self->n_cells / 2u);

		if (fabs (turn[0] * turn[0] + turn[1] * turn[1] + turn[2] * turn[2] + turn[3] * turn[3] - 1.0) < 1e-3)
			memcpy (q, turn, sizeof q);
		for (i = 0, mass = 0.0; i < self->n; i++)
		{
			for (k = 0; k < 3; k++)
			{
				was[k] += self->mass[i] * self->x1[3 * i + k];
				own[k] += self->mass[i] * self->rest[3 * i + k];
			}
			mass += self->mass[i];
		}
		for (i = 0; i < self->n; i++)
		{
			gdouble off[3], at[3];

			for (k = 0; k < 3; k++)
				off[k] = self->rest[3 * i + k] - own[k] / mass;
			soft_quat_apply (q, off, at);
			for (k = 0; k < 3; k++)
				self->x[3 * i + k] = at[k] + was[k] / mass;
		}
		memset (self->v, 0, 3 * self->n * sizeof (gdouble));
		memset (self->strained, 0, 24 * self->n_cells * sizeof (gfloat));
		self->fresh = TRUE;
		return FALSE;
	}
	for (k = 0; k < 3; k++)
	{
		mean[k] = held ? 0.0 : mean[k] / mass;
		middle[k] /= mass;
	}
	if (!held)
	{
		/* its own spin does not count as a swing */
		gdouble turns[9] = { 0.0 }, l[9], h[3] = { 0.0, 0.0, 0.0 };

		for (i = 0; i < self->n; i++)
		{
			gdouble a[3], v[3], t[3];
			guint   j;

			for (k = 0; k < 3; k++)
			{
				a[k] = self->x[3 * i + k] - middle[k];
				v[k] = self->v[3 * i + k] - mean[k];
			}
			soft_cross (a, v, t);
			for (k = 0; k < 3; k++)
			{
				h[k] += self->mass[i] * t[k];
				for (j = 0; j < 3; j++)
					turns[3 * k + j] += self->mass[i] * ((k == j ? soft_dot (a, a) : 0.0) - a[k] * a[j]);
			}
		}
		if (_lrg_soft_factor (turns, l, 3))
		{
			_lrg_soft_solve (l, 3, h, 1);
			memcpy (spin, h, sizeof spin);
		}
	}
	for (i = 0; i < self->n; i++)
	{
		gdouble a[3], own[3];

		for (k = 0; k < 3; k++)
			a[k] = self->x[3 * i + k] - middle[k];
		soft_cross (spin, a, own);
		for (k = 0; k < 3; k++)
			own[k] = self->v[3 * i + k] - mean[k] - own[k];
		moving += self->mass[i] * soft_dot (own, own);
	}
	for (c = 0; c < self->n_cells; c++)
	{
		gfloat  now[24], rate[24], push[24];
		gfloat  sum = 0.0f;

		find_strained (self, c, now);
		for (k = 0; k < 24; k++)
			rate[k] = (now[k] - self->strained[24 * c + k]) / (gfloat) step->b;
		cube_times (self, rate, push);
		for (k = 0; k < 24; k++)
			sum += rate[k] * push[k];
		strained += self->fill[c] * sum;
		/* its material by itself: the loss factor and how fast it is strained.  Not by what the step was
		 * given to brake with, which leaves out what the step loses anyway. */
		if (heat != NULL)
		{
			gdouble goes = step->h * brakes;

			/* What is stuffed gets back all that a step with a touch took of its speeds (pay_back ()), the
			 * part for this damping too: then its shape lost no more than its springs did. */
			if (self->stuffed != NULL && step->first)
				goes = MIN (goes, MAX (self->slow + 0.5, 0.0) * step->b * step->b);
			_lrg_soft_heat_add (heat, c, SOFT_LOST_DAMPED, goes * self->tame * self->numbers.stiffness * self->size * self->fill[c] * sum);
		}
		memcpy (self->strained + 24 * c, now, sizeof now);
		let_yield (self, step, c);
	}
	strained *= self->tame * self->numbers.stiffness * self->size;
	/* something begins to hold it: all of its motion counts from now on, and nothing is
	 * strained yet.  It starts with the pace of a body that stands on a small part of itself,
	 * 0.4 of its lowest note (between a ball, 0.33, and a block, 0.5), less for what lies on it. */
	if (self->leans && !self->leant)
	{
		self->swing[1] = moving;
		self->swing[0] = 0.16 * self->lowest * self->lowest * moving * (moving - self->ridden) / MAX (moving, 1e-300);
	}
	self->leant = self->leans;
	self->pace = soft_find_pace (self->swing, strained, moving, self->lowest);
	pay_back (self, step);
	if (self->shell > 0.0 && self->leak > 0.0)
		self->gas *= exp (-self->leak * step->h * CLAMP (self->press / MAX (self->pressure, 1.0), 0.0, 10.0));
	self->fresh = FALSE;
	return TRUE;
}

gdouble
_lrg_soft_body_measure_energy (LrgSoftBody *self)
{
	const gdouble cube = self->size * self->size * self->size;
	gdouble       all = 0.0;
	guint         c, k;

	for (c = 0; c < self->n_cells; c++)
	{
		gfloat  now[24], push[24];
		gfloat  sum = 0.0f;
		gdouble f[9], even;

		find_strained (self, c, now);
		cube_times (self, now, push);
		for (k = 0; k < 24; k++)
			sum += now[k] * push[k];
		_lrg_soft_find_stretch (self, c, f);
		even = f[0] * (f[4] * f[8] - f[5] * f[7]) - f[1] * (f[3] * f[8] - f[5] * f[6]) + f[2] * (f[3] * f[7] - f[4] * f[6]) - 1.0 -
		       self->set[6 * c] - self->set[6 * c + 1] - self->set[6 * c + 2];
		all += 0.5 * self->tame * self->fill[c] * (self->numbers.stiffness * self->size * sum + self->lame * cube * even * even);
	}
	if (self->stuffed != NULL)
		all += _lrg_soft_stuffed_measure_energy (self);
	if (self->shell > 0.0)
	{
		/* what the gas can still do against the air outside, from the volume it had at first */
		const gdouble volume = MAX (measure_volume (self, NULL), 0.05 * self->volume);
		const gdouble inner = (101325.0 + self->pressure) * self->gas;

		all += inner * self->volume / 0.4 * (pow (self->volume / volume, 0.4) - 1.0) + 101325.0 * (volume - self->volume);
	}
	return all;
}

/* ==== a place against it ==== */

void
_lrg_soft_body_sort_cells (LrgSoftBody *self)
{
	guint c, i, k;

	for (k = 0; k < 3; k++)
	{
		self->low[k] = G_MAXDOUBLE;
		self->high[k] = -G_MAXDOUBLE;
	}
	for (c = 0; c < self->n_cells; c++)
	{
		gfloat *box = self->boxes + 6 * c;

		for (k = 0; k < 3; k++)
		{
			gdouble low = G_MAXDOUBLE, high = -G_MAXDOUBLE;

			for (i = 0; i < 8; i++)
			{
				const gdouble x = self->x[3 * self->cells[8 * c + i] + k];

				low = MIN (low, x);
				high = MAX (high, x);
			}
			box[k] = (gfloat) low;
			box[3 + k] = (gfloat) high;
			self->low[k] = MIN (self->low[k], low);
			self->high[k] = MAX (self->high[k], high);
		}
	}
}

/* how deep a place of the shape at rest is within it, and the way out */
static gdouble
sample_inside (const LrgSoftBody *self,
               const gdouble     *rest,
               gdouble           *out_way)
{
	gint    at[3];
	gdouble t[3];
	gdouble value = 0.0;
	guint   c, k;

	for (k = 0; k < 3; k++)
	{
		const gdouble p = CLAMP ((rest[k] - self->origin[k]) / self->grain, 0.0, (gdouble) self->room[k] - 1.001);

		at[k] = (gint) p;
		t[k] = p - at[k];
		out_way[k] = 0.0;
	}
	for (c = 0; c < 8; c++)
	{
		const gint    x = at[0] + (gint) (c & 1u), y = at[1] + (gint) (c >> 1 & 1u), z = at[2] + (gint) (c >> 2 & 1u);
		const gdouble v = self->inside[x + self->room[0] * (y + self->room[1] * z)];
		gdouble       w[3];

		for (k = 0; k < 3; k++)
			w[k] = (c >> k & 1u) != 0 ? t[k] : 1.0 - t[k];
		value += w[0] * w[1] * w[2] * v;
		for (k = 0; k < 3; k++)
			out_way[k] -= ((c >> k & 1u) != 0 ? 1.0 : -1.0) * w[(k + 1u) % 3u] * w[(k + 2u) % 3u] * v;
	}
	return value;
}

gdouble
_lrg_soft_body_get_inside (const LrgSoftBody *self,
                           const gdouble     *p)
{
	gdouble way[3];

	return sample_inside (self, p, way);
}

void
_lrg_soft_body_find_way_out (const LrgSoftBody *self,
                             const gdouble     *rest,
                             gfloat            *out)
{
	gdouble way[3], size;
	guint   k;

	(void) sample_inside (self, rest, way);
	size = soft_length (way);
	for (k = 0; k < 3; k++)
		out[k] = size > 1e-9 ? (gfloat) (way[k] / size) : 0.0f;
}

gboolean
_lrg_soft_body_probe (LrgSoftBody   *self,
                      const gdouble *place,
                      gdouble        reach,
                      gint           not_near,
                      gboolean       within,
                      gboolean       nearest,
                      guint         *out_cell,
                      gfloat        *out_shares,
                      gdouble       *out_depth,
                      gdouble       *out_normal)
{
	const gfloat p[3] = { (gfloat) place[0], (gfloat) place[1], (gfloat) place[2] };
	const gfloat r = (gfloat) reach;
	gboolean     found = FALSE;
	gdouble      beside = G_MAXDOUBLE;       /* m to the nearest cube so far; 0: it is in one */
	guint        c, i, j, k;

	for (k = 0; k < 3; k++)
		if (place[k] < self->low[k] - reach || place[k] > self->high[k] + reach)
			return FALSE;
	for (c = 0; c < self->n_cells; c++)
	{
		const gfloat *box = self->boxes + 6 * c;
		gdouble       at[3] = { 0.5, 0.5, 0.5 };
		gdouble       rest[3], way[3], normal[3];
		gdouble       depth, size, whole = 0.0, cofactor[9] = { 0.0 }, out_of = 0.0;
		gboolean      good = TRUE;

		if (p[0] < box[0] - r || p[0] > box[3] + r || p[1] < box[1] - r || p[1] > box[4] + r || p[2] < box[2] - r || p[2] > box[5] + r)
			continue;
		if (not_near >= 0 && self->skin_cell[not_near] == c)
			continue;
		/* where in the cell */
		for (i = 0; i < 6 && good; i++)
		{
			gdouble f[9] = { 0.0 }, off[3] = { -place[0], -place[1], -place[2] }, slopes[8][3], step[3];

			find_slopes (at, slopes);
			for (j = 0; j < 8; j++)
			{
				const gdouble *x = self->x + 3 * self->cells[8 * c + j];
				const gdouble  share = ((j & 1u) != 0 ? at[0] : 1.0 - at[0]) * ((j & 2u) != 0 ? at[1] : 1.0 - at[1]) * ((j & 4u) != 0 ? at[2] : 1.0 - at[2]);

				for (k = 0; k < 3; k++)
				{
					off[k] += share * x[k];
					f[3 * k] += x[k] * slopes[j][0];
					f[3 * k + 1] += x[k] * slopes[j][1];
					f[3 * k + 2] += x[k] * slopes[j][2];
				}
			}
			for (j = 0; j < 3; j++)
				for (k = 0; k < 3; k++)
					cofactor[3 * j + k] = f[3 * ((j + 1u) % 3u) + (k + 1u) % 3u] * f[3 * ((j + 2u) % 3u) + (k + 2u) % 3u] -
					                      f[3 * ((j + 1u) % 3u) + (k + 2u) % 3u] * f[3 * ((j + 2u) % 3u) + (k + 1u) % 3u];
			whole = f[0] * cofactor[0] + f[1] * cofactor[1] + f[2] * cofactor[2];
			if (fabs (whole) < 1e-3 * self->size * self->size * self->size)
				good = FALSE;
			else
			{
				soft_matrix_apply_back (cofactor, off, step);
				for (k = 0; k < 3; k++)
					at[k] = CLAMP (at[k] - step[k] / whole, -1.0, 2.0);
			}
		}
		/* a cell further off does not know; the one beside does */
		for (k = 0; k < 3; k++)
			good = good && at[k] > -0.999 && at[k] < 1.999 && at[k] > -1e-3 - reach / self->size && at[k] < 1.0 + 1e-3 + reach / self->size;
		if (!good)
			continue;
		/* The cube it is in knows best.  One beside it only carries its own stretch on, and where they
		 * are bent that is off by as much as a cube: once the deepest of all was taken, and what
		 * lay on a mattress was told to leave it by the underside. */
		for (k = 0; k < 3; k++)
			out_of = MAX (out_of, MAX (-at[k], at[k] - 1.0));
		/* Outside of all of them the nearest one knows, in metres: that below it carried on upwards
		 * said of a limb over a mattress that it was in it, and that the way out was down. */
		if (!within || out_of < 1e-3)
			out_of = 0.0;
		else if (!nearest)
			/* the skin of a rope or of cloth lies so close that neighbours take turns in being nearer, and
			 * it crept: there the deepest answer counts */
			out_of = 1.0;
		else
		{
			gdouble off[3] = { -place[0], -place[1], -place[2] };

			for (j = 0; j < 8; j++)
			{
				gdouble share = 1.0;

				for (k = 0; k < 3; k++)
					share *= (j >> k & 1u) != 0 ? CLAMP (at[k], 0.0, 1.0) : 1.0 - CLAMP (at[k], 0.0, 1.0);
				for (k = 0; k < 3; k++)
					off[k] += share * self->x[3 * self->cells[8 * c + j] + k];
			}
			out_of = MAX (soft_length (off), 1e-9);
		}
		if (out_of > beside + (beside > 0.0 ? 0.02 * self->size : 0.0))
			continue;
		for (k = 0; k < 3; k++)
			rest[k] = self->rest[3 * self->cells[8 * c] + k] + self->size * at[k];
		if (not_near >= 0)
		{
			gdouble mine[3] = { 0.0, 0.0, 0.0 };

			for (j = 0; j < 8; j++)
				for (k = 0; k < 3; k++)
					mine[k] += self->skin_shares[8 * not_near + j] * self->rest[3 * self->cells[8 * self->skin_cell[not_near] + j] + k];
			for (k = 0; k < 3; k++)
				mine[k] -= rest[k];
			if (soft_length (mine) < 2.5 * self->size)
				continue;
		}
		depth = sample_inside (self, rest, way);
		size = soft_length (way);
		if (size < 1e-9)
			continue;
		/* That was in the shape it was made in.  What is pressed to a fifth has its skin five
		 * times as near: taken as it was, a foot in a mattress was thrown out by the whole of it,
		 * with energy out of nothing.  A plane goes along by the inverse of how its cube is
		 * stretched, turned over. */
		for (k = 0; k < 3; k++)
			normal[k] = (cofactor[3 * k] * way[0] + cofactor[3 * k + 1] * way[1] + cofactor[3 * k + 2] * way[2]) / (size * whole);
		size = soft_length (normal);
		if (whole <= 0.0 || size < 1e-9)
			continue;
		depth /= size * self->size;
		if (depth < -reach || (found && out_of >= beside - (out_of > 0.0 ? 0.02 * self->size : 0.0) && depth <= *out_depth))
			continue;
		for (k = 0; k < 3; k++)
			normal[k] /= size;
		found = TRUE;
		beside = MIN (beside, out_of);
		*out_depth = depth;
		*out_cell = c;
		memcpy (out_normal, normal, sizeof normal);
		for (j = 0; j < 8; j++)
			out_shares[j] = (gfloat) (((j & 1u) != 0 ? at[0] : 1.0 - at[0]) * ((j & 2u) != 0 ? at[1] : 1.0 - at[1]) * ((j & 4u) != 0 ? at[2] : 1.0 - at[2]));
	}
	return found;
}
