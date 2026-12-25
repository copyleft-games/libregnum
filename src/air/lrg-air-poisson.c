/* lrg-air-poisson.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Multigrid and conjugate gradients for flow through partly open faces.
 *
 * Coarse cells join 2 x 2 x 2 finer ones, their faces add up those of the
 * finer: that keeps closed walls closed on every level.  The correction of a
 * whole block by one number is half as large as it should be on open ground,
 * hence the 0.5 on coarse faces.  Smoothing goes red, black down and black,
 * red up, which makes the cycle symmetric, as conjugate gradients need it.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-air-poisson-private.h"

typedef struct
{
	gint    n[3];
	gsize   total;
	gfloat *g[3];              /* to the next cell; 0 at the far sides */
	gfloat *side;              /* of open sides together, a cell */
	gfloat *inverse;           /* 1 / diagonal, 0 for closed cells */
	gfloat *x;
	gfloat *b;
	gfloat *r;
} Level;

struct _AirPoisson
{
	LrgWorkerTeam *team;
	guint          n_levels;
	Level         *levels;
	gfloat        *r;          /* of conjugate gradients */
	gfloat        *p;
	gfloat        *q;
	gdouble       *rows;       /* sums of each slice along z: added in their order, whoever made them */
	gboolean       floating;   /* no open side: x is known but for a constant */
};

typedef struct
{
	AirPoisson   *self;
	Level        *level;
	Level        *coarse;
	const gfloat *in;
	const gfloat *in2;
	gfloat       *out;
	gfloat       *out2;
	gfloat        k;
	gint          color;
} Job;

static void
run (AirPoisson    *self,
     gint           n,
     LrgWorkerFunc  func,
     Job           *job)
{
	job->self = self;
	if (self->team != NULL && n > 3 && job->level->total > 6000u)
		_lrg_worker_team_run (self->team, (guint) n, MAX (1u, (guint) n / (2u * _lrg_worker_team_get_n (self->team))), func, job);
	else
		func (0, (guint) n, 0, job);
}

static gdouble
total_of (const Job *job)
{
	gdouble sum = 0.0;
	guint   i;

	for (i = 0; i < (guint) job->level->n[2]; i++)
		sum += job->self->rows[i];
	return sum;
}

/* The sum of g x of the six neighbours. */
static inline gfloat
neighbours (const Level  *l,
            const gfloat *x,
            gsize         i,
            gint          cx,
            gint          cy,
            gint          cz)
{
	const gsize sy = (gsize) l->n[0];
	const gsize sz = sy * (gsize) l->n[1];
	gfloat      sum = 0.0f;

	if (cx > 0)
		sum += l->g[0][i - 1u] * x[i - 1u];
	if (cx + 1 < l->n[0])
		sum += l->g[0][i] * x[i + 1u];
	if (cy > 0)
		sum += l->g[1][i - sy] * x[i - sy];
	if (cy + 1 < l->n[1])
		sum += l->g[1][i] * x[i + sy];
	if (cz > 0)
		sum += l->g[2][i - sz] * x[i - sz];
	if (cz + 1 < l->n[2])
		sum += l->g[2][i] * x[i + sz];
	return sum;
}

static void
smooth_rows (guint    first,
             guint    last,
             guint    worker,
             gpointer data)
{
	Job   *job = data;
	Level *l = job->level;
	gint   z;
	gint   y;
	gint   x;

	for (z = (gint) first; z < (gint) last; z++)
		for (y = 0; y < l->n[1]; y++)
		{
			gsize row = (gsize) l->n[0] * ((gsize) y + (gsize) l->n[1] * (gsize) z);

			for (x = (y + z + job->color) & 1; x < l->n[0]; x += 2)
			{
				gsize i = row + (gsize) x;

				if (l->inverse[i] > 0.0f)
					job->out[i] = (neighbours (l, job->out, i, x, y, z) + job->in[i]) * l->inverse[i];
			}
		}
}

/* out = b - A x */
static void
residual_rows (guint    first,
               guint    last,
               guint    worker,
               gpointer data)
{
	Job   *job = data;
	Level *l = job->level;
	gint   z;
	gint   y;
	gint   x;

	for (z = (gint) first; z < (gint) last; z++)
		for (y = 0; y < l->n[1]; y++)
		{
			gsize i = (gsize) l->n[0] * ((gsize) y + (gsize) l->n[1] * (gsize) z);

			for (x = 0; x < l->n[0]; x++, i++)
				job->out[i] = l->inverse[i] > 0.0f
				              ? job->in[i] + neighbours (l, job->in2, i, x, y, z) - job->in2[i] / l->inverse[i] : 0.0f;
		}
}

/* out = A x, and the sum of x out */
static void
apply_rows (guint    first,
            guint    last,
            guint    worker,
            gpointer data)
{
	Job    *job = data;
	Level  *l = job->level;
	gint    z;
	gint    y;
	gint    x;

	for (z = (gint) first; z < (gint) last; z++)
	{
		gdouble sum = 0.0;

		for (y = 0; y < l->n[1]; y++)
		{
			gsize i = (gsize) l->n[0] * ((gsize) y + (gsize) l->n[1] * (gsize) z);

			for (x = 0; x < l->n[0]; x++, i++)
			{
				job->out[i] = l->inverse[i] > 0.0f
				              ? job->in[i] / l->inverse[i] - neighbours (l, job->in, i, x, y, z) : 0.0f;
				sum += (gdouble) job->out[i] * job->in[i];
			}
		}
		job->self->rows[z] = sum;
	}
}

static void
smooth (AirPoisson   *self,
        Level        *l,
        gfloat       *x,
        const gfloat *b,
        gint          color)
{
	Job job;

	job.self = self;
	job.level = l;
	job.in = b;
	job.out = x;
	job.color = color;
	run (self, l->n[2], smooth_rows, &job);
}

static void
restrict_rows (guint    first,
               guint    last,
               guint    worker,
               gpointer data)
{
	Job   *job = data;
	Level *f = job->level;
	Level *c = job->coarse;
	gint   z;
	gint   y;
	gint   x;

	for (z = (gint) first; z < (gint) last; z++)
		for (y = 0; y < c->n[1]; y++)
			for (x = 0; x < c->n[0]; x++)
			{
				gfloat sum = 0.0f;
				guint  k;

				for (k = 0; k < 8; k++)
				{
					gint fx = 2 * x + (gint) (k & 1u);
					gint fy = 2 * y + (gint) (k >> 1 & 1u);
					gint fz = 2 * z + (gint) (k >> 2);

					if (fx < f->n[0] && fy < f->n[1] && fz < f->n[2])
						sum += f->r[(gsize) fx + (gsize) f->n[0] * ((gsize) fy + (gsize) f->n[1] * (gsize) fz)];
				}
				c->b[(gsize) x + (gsize) c->n[0] * ((gsize) y + (gsize) c->n[1] * (gsize) z)] = sum;
			}
}

static void
prolong_rows (guint    first,
              guint    last,
              guint    worker,
              gpointer data)
{
	Job   *job = data;
	Level *f = job->level;
	Level *c = job->coarse;
	gint   z;
	gint   y;
	gint   x;

	for (z = (gint) first; z < (gint) last; z++)
		for (y = 0; y < f->n[1]; y++)
		{
			gsize         i = (gsize) f->n[0] * ((gsize) y + (gsize) f->n[1] * (gsize) z);
			const gfloat *from = c->x + (gsize) c->n[0] * ((gsize) (y / 2) + (gsize) c->n[1] * (gsize) (z / 2));

			for (x = 0; x < f->n[0]; x++)
				if (f->inverse[i + (gsize) x] > 0.0f)
					job->out[i + (gsize) x] += from[x / 2];
		}
}

/* One cycle for A x = b from x = 0. */
static void
cycle (AirPoisson   *self,
       guint         number,
       const gfloat *b,
       gfloat       *x)
{
	Level *l = &self->levels[number];
	Job    job;
	guint  i;

	memset (x, 0, l->total * sizeof *x);
	if (number + 1u == self->n_levels)
	{
		for (i = 0; i < 12; i++)
		{
			smooth (self, l, x, b, 0);
			smooth (self, l, x, b, 1);
		}
		for (i = 0; i < 12; i++)
		{
			smooth (self, l, x, b, 1);
			smooth (self, l, x, b, 0);
		}
		return;
	}
	for (i = 0; i < 2; i++)
	{
		smooth (self, l, x, b, 0);
		smooth (self, l, x, b, 1);
	}
	job.self = self;
	job.level = l;
	job.in = b;
	job.in2 = x;
	job.out = l->r;
	run (self, l->n[2], residual_rows, &job);
	job.coarse = &self->levels[number + 1u];
	run (self, job.coarse->n[2], restrict_rows, &job);
	cycle (self, number + 1u, job.coarse->b, job.coarse->x);
	job.out = x;
	run (self, l->n[2], prolong_rows, &job);
	for (i = 0; i < 2; i++)
	{
		smooth (self, l, x, b, 1);
		smooth (self, l, x, b, 0);
	}
}

static void
dot_rows (guint    first,
          guint    last,
          guint    worker,
          gpointer data)
{
	Job        *job = data;
	const gsize row = (gsize) job->level->n[0] * (gsize) job->level->n[1];
	guint       z;
	gsize       i;

	for (z = first; z < last; z++)
	{
		gdouble sum = 0.0;

		for (i = z * row; i < (z + 1u) * row; i++)
			sum += (gdouble) job->in[i] * job->in2[i];
		job->self->rows[z] = sum;
	}
}

static gdouble
dot (AirPoisson   *self,
     const gfloat *a,
     const gfloat *b)
{
	Job job;

	job.level = &self->levels[0];
	job.in = a;
	job.in2 = b;
	run (self, job.level->n[2], dot_rows, &job);
	return total_of (&job);
}

/* out += k in, or with out2 p = z + k p */
static void
add_rows (guint    first,
          guint    last,
          guint    worker,
          gpointer data)
{
	Job        *job = data;
	const gsize row = (gsize) job->level->n[0] * (gsize) job->level->n[1];
	gsize       i;

	if (job->out2 != NULL)
		for (i = first * row; i < last * row; i++)
			job->out2[i] = job->in[i] + job->k * job->out2[i];
	else
		for (i = first * row; i < last * row; i++)
			job->out[i] += job->k * job->in[i];
}

static void
add (AirPoisson   *self,
     gfloat       *out,
     gdouble       k,
     const gfloat *in,
     gfloat       *direction)
{
	Job job;

	job.level = &self->levels[0];
	job.in = in;
	job.out = out;
	job.out2 = direction;
	job.k = (gfloat) k;
	run (self, job.level->n[2], add_rows, &job);
}

/* With no open side what comes in has to go out. */
static void
balance (AirPoisson *self,
         gfloat     *b)
{
	const Level *l = &self->levels[0];
	gdouble      sum = 0.0;
	gsize        n = 0;
	gsize        i;

	if (!self->floating)
		return;
	for (i = 0; i < l->total; i++)
		if (l->inverse[i] > 0.0f)
		{
			sum += b[i];
			n++;
		}
	for (i = 0; n > 0 && i < l->total; i++)
		if (l->inverse[i] > 0.0f)
			b[i] -= (gfloat) (sum / (gdouble) n);
}

gdouble
_lrg_air_poisson_solve (AirPoisson   *self,
                        const gfloat *b,
                        gfloat       *x,
                        gdouble       tolerance,
                        guint         most,
                        guint        *out_turns)
{
	Level  *l = &self->levels[0];
	gfloat *z = l->x;
	Job     job;
	gdouble size;
	gdouble rho;
	gdouble left;
	gsize   i;
	guint   turn;

	for (i = 0; i < l->total; i++)
		l->b[i] = l->inverse[i] > 0.0f ? b[i] : 0.0f;
	balance (self, l->b);
	size = dot (self, l->b, l->b);
	if (out_turns != NULL)
		*out_turns = 0;
	if (size <= 0.0)
	{
		memset (x, 0, l->total * sizeof *x);
		return 0.0;
	}
	job.self = self;
	job.level = l;
	job.in = l->b;
	job.in2 = x;
	job.out = self->r;
	run (self, l->n[2], residual_rows, &job);
	left = dot (self, self->r, self->r);
	if (left > size)
	{
		/* the guess is worse than none */
		memset (x, 0, l->total * sizeof *x);
		memcpy (self->r, l->b, l->total * sizeof *x);
		left = size;
	}
	rho = 0.0;
	for (turn = 0; turn < most && left > tolerance * tolerance * size; turn++)
	{
		gdouble next;
		gdouble alpha;

		cycle (self, 0, self->r, z);
		next = dot (self, self->r, z);
		if (turn == 0)
			memcpy (self->p, z, l->total * sizeof *z);
		else
			add (self, NULL, next / rho, z, self->p);
		rho = next;
		job.in = self->p;
		job.out = self->q;
		run (self, l->n[2], apply_rows, &job);
		alpha = total_of (&job);
		if (alpha <= 0.0 || rho <= 0.0)
			break;
		alpha = rho / alpha;
		add (self, x, alpha, self->p, NULL);
		add (self, self->r, -alpha, self->q, NULL);
		left = dot (self, self->r, self->r);
	}
	if (out_turns != NULL)
		*out_turns = turn;
	return sqrt (left / size);
}

static void
close_level (Level *l)
{
	const gsize sy = (gsize) l->n[0];
	const gsize sz = sy * (gsize) l->n[1];
	gsize       i = 0;
	gint        x;
	gint        y;
	gint        z;

	for (z = 0; z < l->n[2]; z++)
		for (y = 0; y < l->n[1]; y++)
			for (x = 0; x < l->n[0]; x++, i++)
			{
				gfloat d = l->side[i] + l->g[0][i] + l->g[1][i] + l->g[2][i];

				if (x > 0)
					d += l->g[0][i - 1u];
				if (y > 0)
					d += l->g[1][i - sy];
				if (z > 0)
					d += l->g[2][i - sz];
				l->inverse[i] = d > 1e-6f ? 1.0f / d : 0.0f;
			}
}

void
_lrg_air_poisson_set_faces (AirPoisson           *self,
                            const gfloat *const  *g,
                            guint                 open_sides,
                            const guint8         *solid)
{
	Level *l = &self->levels[0];
	guint  number;
	guint  k;
	gint   c[3];
	gsize  i = 0;

	self->floating = open_sides == 0;
	for (k = 0; k < 3; k++)
		memcpy (l->g[k], g[k], l->total * sizeof (gfloat));
	for (c[2] = 0; c[2] < l->n[2]; c[2]++)
		for (c[1] = 0; c[1] < l->n[1]; c[1]++)
			for (c[0] = 0; c[0] < l->n[0]; c[0]++, i++)
			{
				l->side[i] = 0.0f;
				for (k = 0; k < 3; k++)
				{
					if (c[k] + 1 == l->n[k])
						l->g[k][i] = 0.0f;
					if (solid != NULL && solid[i])
						continue;
					if (c[k] == 0 && open_sides & (1u << (2u * k)))
						l->side[i] += 1.0f;
					if (c[k] + 1 == l->n[k] && open_sides & (2u << (2u * k)))
						l->side[i] += 1.0f;
				}
			}
	/* x is 0 in solid cells that have open faces: they lie outside */
	if (solid != NULL)
	{
		const gsize stride[3] = { 1u, (gsize) l->n[0], (gsize) l->n[0] * (gsize) l->n[1] };

		for (i = 0; i < l->total; i++)
			for (k = 0; k < 3; k++)
			{
				gfloat open = l->g[k][i];

				if (open <= 0.0f || !(solid[i] || solid[i + stride[k]]))
					continue;
				l->g[k][i] = 0.0f;
				if (solid[i] && solid[i + stride[k]])
					continue;
				l->side[solid[i] ? i + stride[k] : i] += open;
				self->floating = FALSE;
			}
	}
	close_level (l);
	for (number = 1; number < self->n_levels; number++)
	{
		const Level *f = &self->levels[number - 1u];

		l = &self->levels[number];
		for (k = 0; k < 3; k++)
			memset (l->g[k], 0, l->total * sizeof (gfloat));
		memset (l->side, 0, l->total * sizeof (gfloat));
		i = 0;
		for (c[2] = 0; c[2] < f->n[2]; c[2]++)
			for (c[1] = 0; c[1] < f->n[1]; c[1]++)
				for (c[0] = 0; c[0] < f->n[0]; c[0]++, i++)
				{
					gsize to = (gsize) (c[0] / 2) + (gsize) l->n[0] * ((gsize) (c[1] / 2) + (gsize) l->n[1] * (gsize) (c[2] / 2));

					for (k = 0; k < 3; k++)
						if (c[k] & 1)
							l->g[k][to] += 0.5f * f->g[k][i];
					l->side[to] += 0.5f * f->side[i];
				}
		close_level (l);
	}
}

AirPoisson *
_lrg_air_poisson_new (const gint    *n,
                      LrgWorkerTeam *team)
{
	AirPoisson *self = g_new0 (AirPoisson, 1);
	gint        size[3] = { n[0], n[1], n[2] };
	guint       i;
	guint       k;

	self->team = team;
	self->levels = g_new0 (Level, 16);
	for (i = 0; i < 16; i++)
	{
		Level *l = &self->levels[i];

		memcpy (l->n, size, sizeof size);
		l->total = (gsize) size[0] * (gsize) size[1] * (gsize) size[2];
		for (k = 0; k < 3; k++)
			l->g[k] = g_new0 (gfloat, l->total);
		l->side = g_new0 (gfloat, l->total);
		l->inverse = g_new0 (gfloat, l->total);
		l->x = g_new0 (gfloat, l->total);
		l->b = g_new0 (gfloat, l->total);
		l->r = g_new0 (gfloat, l->total);
		self->n_levels++;
		if (MAX (MAX (size[0], size[1]), size[2]) <= 4)
			break;
		for (k = 0; k < 3; k++)
			size[k] = (size[k] + 1) / 2;
	}
	self->r = g_new0 (gfloat, self->levels[0].total);
	self->p = g_new0 (gfloat, self->levels[0].total);
	self->q = g_new0 (gfloat, self->levels[0].total);
	self->rows = g_new0 (gdouble, MAX (n[2], 1));
	return self;
}

void
_lrg_air_poisson_free (AirPoisson *self)
{
	guint i;
	guint k;

	if (self == NULL)
		return;
	for (i = 0; i < self->n_levels; i++)
	{
		for (k = 0; k < 3; k++)
			g_free (self->levels[i].g[k]);
		g_free (self->levels[i].side);
		g_free (self->levels[i].inverse);
		g_free (self->levels[i].x);
		g_free (self->levels[i].b);
		g_free (self->levels[i].r);
	}
	g_free (self->levels);
	g_free (self->rows);
	g_free (self->r);
	g_free (self->p);
	g_free (self->q);
	g_free (self);
}
