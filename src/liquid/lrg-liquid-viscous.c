/* lrg-liquid-viscous.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Friction inside of a liquid.  The velocities that come out make
 *
 *   sum m (u - u*)2 / 2 + dt sum mu (2 e:e) V / 2
 *
 * as small as it gets (Batty and Bridson 2008), with u* what goes in, e the
 * rate of strain, and V how full cells and edges are.  A surface then feels no
 * stress and a lump turns without friction by itself, which is what lets a
 * thread of honey coil.  At walls the liquid stands still.
 *
 * The equations are solved by conjugate gradients with one summation a round
 * (Chronopoulos and Gear 1989), until the forces left over are a small part of
 * the weight, whatever the viscosity.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-liquid-viscous-private.h"
#include "lrg-liquid-viscous-glsl.h"

/* A face has at least this mass, by that of a full cell; and one of air that
 * hangs on to liquid a hundredth of it, so that it has an equation but does not
 * hold up what falls. */
#define LEAST_MASS (1e-3f)
/* Thicker than this, by viscosity dt / (density dx2), numbers of single precision
 * cannot tell what is left over from what cancels: some 300000 Pa s in cells of
 * 4 mm at 60 steps a second.  It creeps like that then. */
#define THICKEST   (6e5f)
/* The same for the pressure that friction makes. */
#define HARD       (1e3f)

enum
{
	GPU_CELLS,
	GPU_EDGES,
	GPU_DIAGONAL,
	GPU_START,
	GPU_CLEAR,
	GPU_BEGIN,
	GPU_APPLY,
	GPU_MOVE,
	GPU_MARK,
	GPU_WAYS,
	GPU_VOLUME,
	GPU_PRESS_BEGIN,
	GPU_PRESS_APPLY,
	GPU_PRESS_MOVE,
	GPU_COUNT,
	GPU_STEP,
	N_GPU
};

enum
{
	KEEP_HOLD,
	KEEP_MASS,
	KEEP_DIAGONAL,
	KEEP_WAYS,
	KEEP_WAY,       /* what walls add; then the way to go */
	KEEP_WORK,
	KEEP_REST,
	KEEP_AHEAD,
	KEEP_SECOND,
	KEEP_SUMS,
	KEEP_STATE,
	N_KEEP
};

/* What the step of the card leaves: whom to call, and how it stands. */
typedef struct
{
	guint32 grid[4];
	guint32 one[4];
	gfloat  alpha;
	gfloat  beta;
	gfloat  gamma;
	gfloat  enough;
	gint32  rounds;
	gint32  done;
	gfloat  error;
	gint32  count;       /* blocks with liquid; which ones comes after this */
} CardState;

/* How many rounds to order: what the last solutions needed, and more. */
typedef struct
{
	LrgGpuBuffer *state;
	GQueue        told;          /* LrgGpuReadback */
	guint         order;
	guint         used;
	gfloat        error;
} Course;

struct _LiquidViscous
{
	gint           n[3];
	gsize          nodes;
	gint           busy[6];
	gfloat         tolerance;
	guint          rounds;

	/* processor: 4 numbers a node each */
	gfloat        *hold;
	gfloat        *pressed;       /* 1 a node: how thick a cell was whose pressure is kept */
	gfloat        *mass;
	gfloat        *wall;
	gfloat        *diagonal;
	gfloat        *r;
	gfloat        *p;
	gfloat        *s;
	gfloat        *w;
	gdouble       *sums;          /* 4 a layer: added in one order, so that threads change nothing */
	guint          last_rounds;
	gfloat         last_error;

	/* while the workers work */
	const gfloat  *u_in;
	gfloat        *cell;
	const gfloat  *blend;
	const gfloat  *fill;
	gfloat         most;
	gfloat         speed;
	const gfloat  *from;
	gfloat        *to;
	gfloat         give;
	gfloat        *x;
	gfloat         alpha;
	gfloat         beta;
	gfloat         push[3];        /* what weight gave in this step, */
	gboolean       fall;           /* and that is the first way to go */
	gboolean       pressure;       /* that is solved for: one number a node, the fourth */
	gfloat        *ways;           /* the first line above, for pressure */

	/* graphics card */
	LrgGpuCompute *compute;
	LiquidBox     *box;            /* of who has this */
	gboolean       blocks;         /* a guess for each block of nodes, not for each node */
	LrgGpuProgram *programs[N_GPU];
	LrgGpuBuffer  *buffers[N_KEEP];
	guint          size[3];        /* groups of nodes */
	Course         friction;
	Course         volume;
	Course         crowd;         /* the pressure that makes room */
};

/* The two other directions of each, and the edge along each pair: edge k runs
 * along k. */
static const gint other[3][2] = { { 1, 2 }, { 0, 2 }, { 0, 1 } };

#define LAYERS(self) ((guint) ((self)->busy[5] - (self)->busy[2]))

#define NODES(self) \
	for (z = (gint) first + (self)->busy[2]; z < (gint) last + (self)->busy[2]; z++) \
		for (y = (self)->busy[1]; y < (self)->busy[4]; y++) \
			for (x = (self)->busy[0]; x < (self)->busy[3]; x++)

LiquidViscous *
_lrg_liquid_viscous_new (const gint *n)
{
	LiquidViscous *self = g_new0 (LiquidViscous, 1);

	memcpy (self->n, n, sizeof self->n);
	self->nodes = (gsize) (n[0] + 1) * (gsize) (n[1] + 1) * (gsize) (n[2] + 1);
	self->tolerance = 0.002f;
	self->rounds = 300;
	self->hold = g_new0 (gfloat, self->nodes * 4);
	self->mass = g_new0 (gfloat, self->nodes * 4);
	self->pressed = g_new0 (gfloat, self->nodes);
	self->wall = g_new0 (gfloat, self->nodes * 4);
	self->diagonal = g_new0 (gfloat, self->nodes * 4);
	self->r = g_new0 (gfloat, self->nodes * 4);
	self->p = g_new0 (gfloat, self->nodes * 4);
	self->s = g_new0 (gfloat, self->nodes * 4);
	self->w = g_new0 (gfloat, self->nodes * 4);
	self->sums = g_new0 (gdouble, 4 * (gsize) (n[2] + 1));
	self->ways = g_new0 (gfloat, self->nodes * 4);
	return self;
}

void
_lrg_liquid_viscous_free (LiquidViscous *self)
{
	guint i;

	if (self == NULL)
		return;
	g_free (self->hold);
	g_free (self->mass);
	g_free (self->pressed);
	g_free (self->wall);
	g_free (self->diagonal);
	g_free (self->r);
	g_free (self->p);
	g_free (self->s);
	g_free (self->w);
	g_free (self->sums);
	g_free (self->ways);
	for (i = 0; i < N_GPU; i++)
		g_clear_object (&self->programs[i]);
	for (i = 0; i < N_KEEP; i++)
		g_clear_object (&self->buffers[i]);
	g_queue_clear_full (&self->friction.told, g_object_unref);
	g_queue_clear_full (&self->volume.told, g_object_unref);
	g_queue_clear_full (&self->crowd.told, g_object_unref);
	g_clear_object (&self->friction.state);
	g_clear_object (&self->volume.state);
	g_clear_object (&self->compute);
	g_free (self);
}

void
_lrg_liquid_viscous_set_quality (LiquidViscous *self,
                                 gfloat         tolerance,
                                 guint          rounds)
{
	self->tolerance = CLAMP (tolerance, 1e-6f, 0.5f);
	self->rounds = CLAMP (rounds, 1u, 10000u);
}

const gfloat *
_lrg_liquid_viscous_get_hold (LiquidViscous *self)
{
	return self->hold;
}

/* ==========================================================================
 * On the processor
 * ========================================================================== */

static inline gint
node_at (const LiquidViscous *self,
         gint                 x,
         gint                 y,
         gint                 z)
{
	return x + (self->n[0] + 1) * (y + (self->n[1] + 1) * z);
}

/* Thickness times filling of each cell. */
static void
hold_cells (guint    first,
            guint    last,
            guint    worker,
            gpointer data)
{
	LiquidViscous *self = data;
	gint           x;
	gint           y;
	gint           z;

	NODES (self)
	{
		const gint   i = node_at (self, x, y, z) * 4;
		const gfloat thick = CLAMP (self->blend[i + 2], 1e-12f, THICKEST);
		gfloat       full = 0.0f;

		if (x < self->n[0] && y < self->n[1] && z < self->n[2] && self->cell[i + 2] > 0.5f)
			/* evened out over the cells around, or a slice of a thread with
			 * a particle less would count as thinner, stretch more and tear */
			full = self->cell[i + 3] > 0.0f ? MIN (MAX (self->cell[i + 3], self->fill[i]), 1.0f) : 0.0f;
		/* What melts lets go of the pressure that friction alone made in it;
		 * it would shoot apart.  A cell that no particle is in for a step keeps
		 * its pressure, which holds its neighbours, and what it was made in: thin
		 * liquid may come there next. */
		if (full > 0.0f && full * thick < 0.3f * self->pressed[i >> 2])
			self->cell[i] *= full * thick / self->pressed[i >> 2];
		/* And none has more than depth and speed make of it, and friction at
		 * that speed.  Hard liquid that is squeezed would go on until the
		 * speeds that friction has to take back have no digits left. */
		self->cell[i] = CLAMP (self->cell[i], -self->most - 8.0f * MIN (thick, HARD) * self->speed, self->most + 8.0f * MIN (thick, HARD) * self->speed);
		if (full > 0.0f)
			self->pressed[i >> 2] = full * thick;
		self->hold[i] = full * thick;
		/* its mass, for the faces */
		self->hold[i + 1] = full * self->blend[i + 1];
		self->hold[i + 2] = full;
		self->hold[i + 3] = full / thick;
	}
}

/* Edges and faces.  An edge that lies in a wall holds the liquid beside it,
 * half a cell away: that goes to the faces. */
static void
hold_edges (guint    first,
            guint    last,
            guint    worker,
            gpointer data)
{
	LiquidViscous *self = data;
	const gint     step[3] = { 1, self->n[0] + 1, (self->n[0] + 1) * (self->n[1] + 1) };
	const gfloat  *u = self->u_in;
	gint           x;
	gint           y;
	gint           z;

	NODES (self)
	{
		const gint c[3] = { x, y, z };
		const gint i = node_at (self, x, y, z);
		const gint bits = (gint) u[i * 4 + 3];
		gint       k;

		/* edge k: between directions a and b, at the lower side of both */
		self->w[i * 4] = self->hold[i * 4];
		for (k = 0; k < 3; k++)
		{
			const gint a = other[k][0];
			const gint b = other[k][1];
			gfloat     full;
			gfloat     thin;
			gint       ab;
			gint       aa;
			gint       bb;

			self->w[i * 4 + 1 + k] = 0.0f;
			if (c[k] >= self->n[k] || c[a] == 0 || c[b] == 0 || c[a] >= self->n[a] || c[b] >= self->n[b])
				continue;
			aa = i - step[a];
			bb = i - step[b];
			ab = aa - step[b];
			/* a wall across a, or across b */
			if (((bits & LIQUID_SHUT (a)) && ((gint) u[bb * 4 + 3] & LIQUID_SHUT (a))) ||
			    ((bits & LIQUID_SHUT (b)) && ((gint) u[aa * 4 + 3] & LIQUID_SHUT (b))))
				continue;
			/* thin liquid beside thick gives way: the harmonic mean, by how
			 * full the four are */
			full = self->hold[i * 4 + 2] + self->hold[aa * 4 + 2] + self->hold[bb * 4 + 2] + self->hold[ab * 4 + 2];
			thin = self->hold[i * 4 + 3] + self->hold[aa * 4 + 3] + self->hold[bb * 4 + 3] + self->hold[ab * 4 + 3];
			self->w[i * 4 + 1 + k] = full > 0.0f ? 0.25f * full * full / thin : 0.0f;
		}
		for (k = 0; k < 3; k++)
		{
			const gint  j = i - step[k];
			gfloat      m;
			gfloat      held = 0.0f;
			gfloat      pull = 0.0f;
			gfloat      hold;
			gint        e;

			self->mass[i * 4 + k] = 0.0f;
			self->wall[i * 4 + k] = 0.0f;
			if ((bits & LIQUID_SHUT (k)) || c[k] == 0 || c[0] >= self->n[0] || c[1] >= self->n[1] || c[2] >= self->n[2])
				continue;
			hold = 0.5f * (self->hold[i * 4] + self->hold[j * 4]);
			m = bits & LIQUID_VALID (k) ? MAX (0.5f * (self->hold[i * 4 + 1] + self->hold[j * 4 + 1]), LEAST_MASS) : 0.01f * LEAST_MASS;
			for (e = 0; e < 4; e++)
			{
				/* the edges around the face: up or down along d */
				const gint d = other[k][e >> 1];
				const gint up = e & 1;
				const gint edge = up ? i + step[d] : i;
				gfloat     speed = 0.0f;

				if (up ? c[d] + 1 < self->n[d] : c[d] > 0)
				{
					const gint o = up ? i + step[d] : i - step[d];

					if (!((gint) u[edge * 4 + 3] & LIQUID_SHUT (d)) || !((gint) u[(edge - step[k]) * 4 + 3] & LIQUID_SHUT (d)))
						continue;
					if ((gint) u[o * 4 + 3] & LIQUID_SHUT (k))
						speed = u[o * 4 + k];
				}
				held += 2.0f * hold;
				pull += 2.0f * hold * speed;
			}
			self->mass[i * 4 + k] = m + held;
			self->wall[i * 4 + k] = pull;
			/* only its own mass, for what comes in */
			self->s[i * 4 + k] = m;
		}
	}
}

static void
make_diagonal (guint    first,
               guint    last,
               guint    worker,
               gpointer data)
{
	LiquidViscous *self = data;
	const gint     step[3] = { 1, self->n[0] + 1, (self->n[0] + 1) * (self->n[1] + 1) };
	gint           x;
	gint           y;
	gint           z;

	NODES (self)
	{
		const gint i = node_at (self, x, y, z);
		gint       a;

		for (a = 0; a < 4; a++)
			self->hold[i * 4 + a] = self->w[i * 4 + a];
		for (a = 0; a < 3; a++)
		{
			const gint b = other[a][0];
			const gint d = other[a][1];
			gfloat     sum = self->mass[i * 4 + a];

			self->diagonal[i * 4 + a] = 0.0f;
			if (sum <= 0.0f)
				continue;
			/* the edge between a and b runs along d */
			sum += 2.0f * (self->w[i * 4] + self->w[(i - step[a]) * 4]);
			sum += self->w[i * 4 + 1 + d] + self->w[(i + step[b]) * 4 + 1 + d];
			sum += self->w[i * 4 + 1 + b] + self->w[(i + step[d]) * 4 + 1 + b];
			/* air that touches no liquid is left out */
			if (sum <= self->mass[i * 4 + a] * 1.00001f)
				self->mass[i * 4 + a] = 0.0f;
			else
				self->diagonal[i * 4 + a] = 1.0f / sum;
		}
	}
}

void
_lrg_liquid_viscous_prepare (LiquidViscous *self,
                             LrgWorkerTeam *team,
                             const gint    *busy,
                             const gfloat  *u,
                             gfloat        *cell,
                             const gfloat  *blend,
                             const gfloat  *fill,
                             gfloat         most,
                             gfloat         speed)
{
	self->fill = fill;
	self->most = most;
	self->speed = speed;
	memcpy (self->busy, busy, sizeof self->busy);
	self->u_in = u;
	self->cell = cell;
	self->blend = blend;
	_lrg_worker_team_run (team, LAYERS (self), 2, hold_cells, self);
	_lrg_worker_team_run (team, LAYERS (self), 2, hold_edges, self);
	_lrg_worker_team_run (team, LAYERS (self), 2, make_diagonal, self);
}

/* What friction and mass make of the velocities @v at a node. */
static inline void
apply_at (const LiquidViscous *self,
          const gfloat        *v,
          const gint          *step,
          gint                 i,
          gfloat              *out)
{
	const gfloat *k = self->hold;
	const gint    X = step[0] * 4;
	const gint    Y = step[1] * 4;
	const gint    Z = step[2] * 4;
	const gfloat *c = &v[i * 4];
	const gfloat *h = &k[i * 4];
	const gfloat *m = &self->mass[i * 4];

	out[0] = out[1] = out[2] = 0.0f;
	/* edges at this node; those one further are the same with a shift.  Where
	 * nothing holds there may be no neighbour either */
#define YZ(o) (h[(o) + 1] > 0.0f ? h[(o) + 1] * (c[(o) + 1] - c[(o) - Z + 1] + c[(o) + 2] - c[(o) - Y + 2]) : 0.0f)
#define XZ(o) (h[(o) + 2] > 0.0f ? h[(o) + 2] * (c[(o)] - c[(o) - Z] + c[(o) + 2] - c[(o) - X + 2]) : 0.0f)
#define XY(o) (h[(o) + 3] > 0.0f ? h[(o) + 3] * (c[(o)] - c[(o) - Y] + c[(o) + 1] - c[(o) - X + 1]) : 0.0f)
	if (m[0] > 0.0f)
		out[0] = m[0] * c[0] - 2.0f * (h[0] * (c[X] - c[0]) - h[-X] * (c[0] - c[-X])) - (XY (Y) - XY (0)) - (XZ (Z) - XZ (0));
	if (m[1] > 0.0f)
		out[1] = m[1] * c[1] - 2.0f * (h[0] * (c[Y + 1] - c[1]) - h[-Y] * (c[1] - c[-Y + 1])) - (XY (X) - XY (0)) - (YZ (Z) - YZ (0));
	if (m[2] > 0.0f)
		out[2] = m[2] * c[2] - 2.0f * (h[0] * (c[Z + 2] - c[2]) - h[-Z] * (c[2] - c[-Z + 2])) - (XZ (X) - XZ (0)) - (YZ (Y) - YZ (0));
#undef YZ
#undef XZ
#undef XY
}

/* What the pressures @v make of a cell. */
static inline gfloat
press_at (const LiquidViscous *self,
          const gfloat        *v,
          const gint          *step,
          gint                 i)
{
	const gfloat *b = &self->ways[i * 4];
	gfloat        sum = b[3] * self->give * v[i * 4 + 3];
	gint          a;

	for (a = 0; a < 3; a++)
	{
		/* where nothing goes through there may be no neighbour */
		if (b[a] > 0.0f)
			sum -= b[a] * v[(i - step[a]) * 4 + 3];
		if (self->ways[(i + step[a]) * 4 + a] > 0.0f)
			sum -= self->ways[(i + step[a]) * 4 + a] * v[(i + step[a]) * 4 + 3];
	}
	return sum;
}

/* r = m u* + walls - A u*; and the size of the masses */
static void
start_layers (guint    first,
              guint    last,
              guint    worker,
              gpointer data)
{
	LiquidViscous *self = data;
	const gint     step[3] = { 1, self->n[0] + 1, (self->n[0] + 1) * (self->n[1] + 1) };
	gint           x;
	gint           y;
	gint           z;

	for (z = (gint) first + self->busy[2]; z < (gint) last + self->busy[2]; z++)
	{
		gdouble *sum = &self->sums[z * 4];

		sum[0] = sum[1] = sum[2] = sum[3] = 0.0;
		for (y = self->busy[1]; y < self->busy[4]; y++)
			for (x = self->busy[0]; x < self->busy[3]; x++)
			{
				const gint    i = node_at (self, x, y, z);
				const gfloat *m = &self->mass[i * 4];
				gfloat        a[3] = { 0.0f, 0.0f, 0.0f };
				gint          k;

				if (m[0] > 0.0f || m[1] > 0.0f || m[2] > 0.0f)
					apply_at (self, self->x, step, i, a);
				for (k = 0; k < 3; k++)
				{
					gfloat r = 0.0f;

					if (m[k] > 0.0f)
					{
						const gfloat own = self->s[i * 4 + k];

						r = own * self->x[i * 4 + k] + self->wall[i * 4 + k] - a[k];
						sum[3] += (gdouble) own * own;
						sum[2] += (gdouble) own * own * self->x[i * 4 + k] * self->x[i * 4 + k];
					}
					self->r[i * 4 + k] = r;
					sum[1] += (gdouble) r * r;
					self->p[i * 4 + k] = 0.0f;
				}
				self->r[i * 4 + 3] = self->p[i * 4 + 3] = 0.0f;
			}
	}
}

/* w = A z with z = r / diagonal, which @to holds, and the three sums. */
static void
precondition_layers (guint    first,
                     guint    last,
                     guint    worker,
                     gpointer data)
{
	LiquidViscous *self = data;
	gint           x;
	gint           y;
	gint           z;

	NODES (self)
	{
		const gint i = node_at (self, x, y, z) * 4;
		gint       k;

		if (self->pressure)
			self->to[i + 3] = self->ways[i + 3] > 0.0f ? self->r[i + 3] / self->ways[i + 3] : 0.0f;
		else
			for (k = 0; k < 3; k++)
				self->to[i + k] = self->diagonal[i + k] <= 0.0f ? 0.0f : self->fall ? self->push[k] : self->r[i + k] * self->diagonal[i + k];
	}
}

static void
apply_layers (guint    first,
              guint    last,
              guint    worker,
              gpointer data)
{
	LiquidViscous *self = data;
	const gint     step[3] = { 1, self->n[0] + 1, (self->n[0] + 1) * (self->n[1] + 1) };
	gint           x;
	gint           y;
	gint           z;

	for (z = (gint) first + self->busy[2]; z < (gint) last + self->busy[2]; z++)
	{
		gdouble *sum = &self->sums[z * 4];

		sum[0] = sum[1] = sum[2] = 0.0;
		for (y = self->busy[1]; y < self->busy[4]; y++)
			for (x = self->busy[0]; x < self->busy[3]; x++)
			{
				const gint    i = node_at (self, x, y, z);
				const gfloat *m = &self->mass[i * 4];
				gfloat       *w = &self->w[i * 4];
				gint          k;

				if (self->pressure)
				{
					const gdouble r = self->r[i * 4 + 3];
					const gdouble q = self->from[i * 4 + 3];

					w[3] = 0.0f;
					if (self->ways[i * 4 + 3] <= 0.0f)
						continue;
					w[3] = press_at (self, self->from, step, i);
					sum[0] += r * q;
					sum[1] += w[3] * q;
					sum[2] += r * r;
					continue;
				}
				if (m[0] <= 0.0f && m[1] <= 0.0f && m[2] <= 0.0f)
				{
					w[0] = w[1] = w[2] = 0.0f;
					continue;
				}
				apply_at (self, self->from, step, i, w);
				for (k = 0; k < 3; k++)
				{
					const gdouble r = self->r[i * 4 + k];
					const gdouble q = self->from[i * 4 + k];

					sum[0] += r * q;
					sum[1] += w[k] * q;
					sum[2] += r * r;
				}
			}
	}
}

static void
move_layers (guint    first,
             guint    last,
             guint    worker,
             gpointer data)
{
	LiquidViscous *self = data;
	const gfloat   alpha = self->alpha;
	const gfloat   beta = self->beta;
	gint           x;
	gint           y;
	gint           z;

	NODES (self)
	{
		const gint i = node_at (self, x, y, z) * 4;
		gint       k;

		if (self->pressure)
		{
			k = i + 3;
			if (self->ways[k] <= 0.0f)
				continue;
			self->p[k] = self->from[k] + beta * self->p[k];
			self->s[k] = self->w[k] + beta * self->s[k];
			self->x[k] += alpha * self->p[k];
			self->r[k] -= alpha * self->s[k];
			self->to[k] = self->r[k] / self->ways[k];
			continue;
		}
		for (k = i; k < i + 3; k++)
		{
			self->p[k] = self->from[k] + beta * self->p[k];
			self->s[k] = self->w[k] + beta * self->s[k];
			self->x[k] += alpha * self->p[k];
			self->r[k] -= alpha * self->s[k];
			self->to[k] = self->r[k] * self->diagonal[k];
		}
	}
}

/* What hangs on to the liquid now has a velocity that can be used. */
static void
mark_layers (guint    first,
             guint    last,
             guint    worker,
             gpointer data)
{
	LiquidViscous *self = data;
	gint           x;
	gint           y;
	gint           z;

	NODES (self)
	{
		const gint i = node_at (self, x, y, z) * 4;
		gint       bits = (gint) self->x[i + 3];
		gint       k;

		for (k = 0; k < 3; k++)
			if (self->mass[i + k] > 0.0f && self->mass[i + k] * self->diagonal[i + k] < 0.99f)
				bits |= LIQUID_VALID (k);
		self->x[i + 3] = (gfloat) bits;
	}
}

static void
add_layers (LiquidViscous *self,
            gdouble       *out)
{
	gint z;
	gint k;

	out[0] = out[1] = out[2] = out[3] = 0.0;
	for (z = self->busy[2]; z < self->busy[5]; z++)
		for (k = 0; k < 4; k++)
			out[k] += self->sums[z * 4 + k];
}

/* Conjugate gradients from r on, until the sum of its squares is @enough. */
static guint
go_down (LiquidViscous *self,
         LrgWorkerTeam *team,
         gdouble        enough)
{
	const guint layers = LAYERS (self);
	gdouble     sum[4];
	gdouble     gamma;
	gdouble     alpha;
	gdouble     least = G_MAXDOUBLE;
	guint       i;

	/* z goes where nobody needs the walls any longer */
	self->to = self->wall;
	self->from = self->wall;
	self->beta = 0.0f;
	if (self->fall)
	{
		/* What hangs on a wall has not fallen, what flies has: go as far back
		 * along the weight as leaves the least, and begin from there. */
		_lrg_worker_team_run (team, layers, 2, precondition_layers, self);
		_lrg_worker_team_run (team, layers, 2, apply_layers, self);
		add_layers (self, sum);
		self->fall = FALSE;
		self->alpha = sum[1] > 0.0 ? (gfloat) (sum[0] / sum[1]) : 0.0f;
		_lrg_worker_team_run (team, layers, 2, move_layers, self);
	}
	_lrg_worker_team_run (team, layers, 2, precondition_layers, self);
	_lrg_worker_team_run (team, layers, 2, apply_layers, self);
	add_layers (self, sum);
	gamma = sum[0];
	alpha = sum[1] > 0.0 ? gamma / sum[1] : 0.0;
	for (i = 0; i < self->rounds && sum[2] > enough && isfinite (alpha) && alpha > 0.0; i++)
	{
		gdouble beta;
		gdouble below;

		self->alpha = (gfloat) alpha;
		_lrg_worker_team_run (team, layers, 2, move_layers, self);
		_lrg_worker_team_run (team, layers, 2, apply_layers, self);
		add_layers (self, sum);
		if (!(sum[0] > 0.0))
			break;
		beta = sum[0] / gamma;
		below = sum[1] - beta * sum[0] / alpha;
		/* What the last way made of the equations is carried on and not reckoned
		 * anew, which goes wrong slowly, and then fast where set liquid lies in
		 * thin.  Who climbs forgets the way he came. */
		least = MIN (least, sum[2]);
		if (sum[2] > 100.0 * least || !(below > 0.0))
		{
			least = sum[2];
			beta = 0.0;
			below = sum[1];
		}
		gamma = sum[0];
		alpha = below > 0.0 ? gamma / below : 0.0;
		self->beta = (gfloat) beta;
	}
	self->last_rounds = i;
	self->last_error = (gfloat) (self->tolerance * sqrt (sum[2] / enough));
	return i;
}

guint
_lrg_liquid_viscous_solve (LiquidViscous *self,
                           LrgWorkerTeam *team,
                           gfloat        *u,
                           const gfloat  *push,
                           gfloat         speed)
{
	const gfloat scale = sqrtf (push[0] * push[0] + push[1] * push[1] + push[2] * push[2]);
	const guint layers = LAYERS (self);
	gdouble     sum[4];
	gdouble     enough;
	gdouble     mass;
	guint       i;

	self->pressure = FALSE;
	self->x = u;
	_lrg_worker_team_run (team, layers, 2, start_layers, self);
	add_layers (self, sum);
	mass = sum[3];
	self->last_rounds = 0;
	self->last_error = 0.0f;
	if (mass <= 0.0)
		return 0;
	/* against the weight; and where that is carried by the pressure, against
	 * the friction there is, which is what is left over at first.  Speeds count
	 * as they were before the pressure, which in hard liquid throws them far
	 * for friction to bring them back */
	enough = scale + 0.01 * MIN (sqrt (sum[2] / mass), (gdouble) speed) + 1e-7;
	enough = enough * enough * mass;
	enough = self->tolerance * self->tolerance * CLAMP (sum[1], 1e-6 * enough, enough);
	memcpy (self->push, push, sizeof self->push);
	self->fall = scale > 0.0f;
	i = go_down (self, team, enough);
	_lrg_worker_team_run (team, layers, 2, mark_layers, self);
	return i;
}

/* How the cells hang together for the pressure: liquid beside liquid, and what
 * is lost to the air, whose surface may lie between two cells. */
static void
open_ways (guint    first,
           guint    last,
           guint    worker,
           gpointer data)
{
	LiquidViscous *self = data;
	const gfloat  *u = self->u_in;
	const gint     step[3] = { 1, self->n[0] + 1, (self->n[0] + 1) * (self->n[1] + 1) };
	gint           x;
	gint           y;
	gint           z;

	for (z = (gint) first + self->busy[2]; z < (gint) last + self->busy[2]; z++)
	{
		gdouble *sum = &self->sums[z * 4];

		sum[0] = sum[1] = sum[2] = sum[3] = 0.0;
		for (y = self->busy[1]; y < self->busy[4]; y++)
			for (x = self->busy[0]; x < self->busy[3]; x++)
			{
				const gint c[3] = { x, y, z };
				const gint i = node_at (self, x, y, z);
				gfloat    *b = &self->ways[i * 4];
				gint       k;

				b[0] = b[1] = b[2] = b[3] = 0.0f;
				self->p[i * 4 + 3] = self->s[i * 4 + 3] = self->r[i * 4 + 3] = self->x[i * 4 + 3] = 0.0f;
				if (c[0] >= self->n[0] || c[1] >= self->n[1] || c[2] >= self->n[2] || self->cell[i * 4 + 2] != 2.0f)
					continue;
				for (k = 0; k < 6; k++)
				{
					const gint a = k >> 1;
					const gint j = k & 1 ? i + step[a] : i - step[a];

					if ((gint) u[(k & 1 ? j : i) * 4 + 3] & LIQUID_SHUT (a))
						continue;
					if (self->cell[j * 4 + 2] == 2.0f)
					{
						const gfloat w = 2.0f / (self->blend[i * 4 + 1] + self->blend[j * 4 + 1]);

						b[3] += w;
						if (!(k & 1))
							b[a] = w;
					}
					else if (self->cell[j * 4 + 2] == 1.0f)
					{
						sum[0] += 1.0;
						b[3] += 1.0f / (self->blend[i * 4 + 1] * _lrg_liquid_share_of (self->blend[i * 4 + 2], self->blend[j * 4 + 2]));
					}
				}
				if (b[3] <= 0.0f)
					continue;
				self->r[i * 4 + 3] = self->cell[i * 4 + 1];
				sum[3] += 1.0;
				sum[1] += (gdouble) self->cell[i * 4 + 1] * self->cell[i * 4 + 1];
				for (k = 0; k < 3; k++)
					sum[2] += (gdouble) u[i * 4 + k] * u[i * 4 + k];
			}
	}
}

guint
_lrg_liquid_viscous_press (LiquidViscous *self,
                           LrgWorkerTeam *team,
                           const gint    *busy,
                           const gfloat  *u,
                           gfloat        *cell,
                           gfloat        *blend,
                           gfloat         loose)
{
	gdouble sum[4];
	gdouble enough;
	guint   i;

	memcpy (self->busy, busy, sizeof self->busy);
	self->pressure = TRUE;
	self->fall = FALSE;
	self->u_in = u;
	self->cell = cell;
	self->blend = blend;
	self->x = blend;
	_lrg_worker_team_run (team, LAYERS (self), 2, open_ways, self);
	add_layers (self, sum);
	if (sum[3] <= 0.0)
		return 0;
	/* a box that is full and closed has no pressure of its own: a trace of give
	 * ends the climbing.  With a surface it would let deep liquid sag. */
	self->give = sum[0] > 0.0 ? 1.0f : 1.000002f;
	/* what runs together or apart, against how fast it is */
	enough = MAX (self->tolerance * self->tolerance * MAX (sum[2] / 3.0, 1e-14 * sum[3]), (gdouble) loose * loose * sum[1]);
	i = go_down (self, team, enough);
	return i;
}

/* ==========================================================================
 * On the graphics card
 * ========================================================================== */

LiquidViscous *
_lrg_liquid_viscous_new_gpu (LrgGpuCompute  *compute,
                             const gint     *n,
                             LiquidBox      *box,
                             GError        **error)
{
	/* those that go over nodes, not over blocks that are listed */
	static const gboolean over[N_GPU] = { [GPU_CELLS] = TRUE, [GPU_EDGES] = TRUE, [GPU_DIAGONAL] = TRUE, [GPU_CLEAR] = TRUE, [GPU_MARK] = TRUE,
	                                      [GPU_WAYS] = TRUE };
	static const gchar * const press[] = { "PRESS 1", NULL };
	static const gchar * const blocks[] = { "BLOCKS 1", "SWEEPS 6", "LEAST 0.15", NULL };
	const struct { const gchar *name; const gchar *source; gboolean press; } sources[N_GPU] = {
		{ "liquid cells", viscous_cells_glsl, FALSE }, { "liquid edges", viscous_edges_glsl, FALSE },
		{ "liquid diagonal", viscous_diagonal_glsl, FALSE }, { "liquid start", viscous_start_glsl, FALSE },
		{ "liquid clear", viscous_clear_glsl, FALSE }, { "liquid begin", viscous_begin_glsl, FALSE }, { "liquid friction", viscous_apply_glsl, FALSE }, { "liquid move", viscous_move_glsl, FALSE },
		{ "liquid mark", viscous_mark_glsl, FALSE }, { "liquid ways", viscous_ways_glsl, FALSE }, { "liquid volume", viscous_volume_glsl, FALSE },
		{ "liquid press begin", viscous_begin_glsl, TRUE }, { "liquid press", viscous_apply_glsl, TRUE }, { "liquid press on", viscous_move_glsl, TRUE },
		{ "liquid count", viscous_count_glsl, FALSE }, { "liquid step", viscous_step_glsl, FALSE }
	};
	LiquidViscous *self = g_new0 (LiquidViscous, 1);
	guint          groups;
	guint          i;

	memcpy (self->n, n, sizeof self->n);
	self->nodes = (gsize) (n[0] + 1) * (gsize) (n[1] + 1) * (gsize) (n[2] + 1);
	self->tolerance = 0.005f;
	self->rounds = 300;
	self->compute = g_object_ref (compute);
	self->box = box;
	/* one buffer more than everybody has */
	self->blocks = lrg_gpu_compute_get_max_buffers (compute) >= 9;
	self->friction.order = self->volume.order = self->crowd.order = self->rounds;
	g_queue_init (&self->friction.told);
	g_queue_init (&self->volume.told);
	g_queue_init (&self->crowd.told);
	for (i = 0; i < 3; i++)
		self->size[i] = (guint) (n[i] + 4) / 4;
	groups = self->size[0] * self->size[1] * self->size[2];
	for (i = 0; i < N_GPU; i++)
	{
		const gchar * const *defines = sources[i].press ? press : self->blocks && (i == GPU_BEGIN || i == GPU_MOVE) ? blocks : NULL;

		self->programs[i] = _lrg_liquid_box_program (over[i] ? box : NULL, compute, sources[i].name, sources[i].source, defines, error);
		if (self->programs[i] == NULL)
			goto failed;
		if (i < GPU_COUNT)
			lrg_gpu_program_set_ints (self->programs[i], "n", n, 3);
	}
	for (i = 0; i < N_KEEP; i++)
	{
		const gsize size = i == KEEP_STATE ? sizeof (CardState) + 4 * (gsize) groups : i == KEEP_SUMS ? 16 * (gsize) (groups + 255) : 16 * self->nodes;

		self->buffers[i] = lrg_gpu_buffer_new (compute, size, NULL, error);
		if (self->buffers[i] == NULL)
			goto failed;
		lrg_gpu_buffer_clear (self->buffers[i]);
	}
	/* one state is the friction's, the other the pressure's */
	self->friction.state = g_object_ref (self->buffers[KEEP_STATE]);
	self->volume.state = lrg_gpu_buffer_new (compute, sizeof (CardState) + 4 * (gsize) groups, NULL, error);
	if (self->volume.state == NULL)
		goto failed;
	return self;
failed:
	_lrg_liquid_viscous_free (self);
	return NULL;
}

static void
run_nodes (LiquidViscous *self,
           guint          program)
{
	_lrg_liquid_box_run (self->box, self->compute, self->programs[program], self->n);
}

static void
bind (LiquidViscous *self,
      guint          buffer,
      guint          where)
{
	lrg_gpu_buffer_bind (self->buffers[buffer], where);
}

/* The sums of all nodes, and what follows from them. */
static void
sum_up (LiquidViscous *self,
        Course        *course,
        gint           phase,
        gfloat         scale)
{
	LrgGpuProgram *p = self->programs[GPU_STEP];

	bind (self, KEEP_SUMS, 7);
	lrg_gpu_buffer_bind (course->state, 6);
	lrg_gpu_program_set_int (p, "phase", phase);
	if (phase < 2)
	{
		lrg_gpu_program_set_float (p, "scale", scale);
		lrg_gpu_program_set_float (p, "tolerance", self->tolerance);
	}
	lrg_gpu_compute_dispatch_indirect (self->compute, p, course->state, G_STRUCT_OFFSET (CardState, one));
	/* only the end of a round says who is called next: to wait for that costs
	 * as much as the round */
	lrg_gpu_compute_barrier (self->compute, phase == 3 ? LRG_GPU_BARRIER_STORAGE : LRG_GPU_BARRIER_STORAGE | LRG_GPU_BARRIER_VERTEX);
}

/* A program that lists the blocks with liquid runs between these two. */
static void
begin_list (LiquidViscous *self,
            Course        *course)
{
	static const CardState none;

	lrg_gpu_buffer_write (course->state, 0, &none, sizeof none);
	lrg_gpu_buffer_bind (course->state, 7);
}

static void
end_list (LiquidViscous *self,
          Course        *course)
{
	lrg_gpu_compute_dispatch (self->compute, self->programs[GPU_COUNT], 1, 1, 1);
	lrg_gpu_compute_barrier (self->compute, LRG_GPU_BARRIER_STORAGE | LRG_GPU_BARRIER_VERTEX);
}

/* A program for these blocks. */
static void
run_listed (LiquidViscous *self,
            Course        *course,
            guint          program)
{
	lrg_gpu_buffer_bind (course->state, 6);
	bind (self, KEEP_SUMS, 7);
	lrg_gpu_compute_dispatch_indirect (self->compute, self->programs[program], course->state, 0);
	lrg_gpu_compute_barrier (self->compute, LRG_GPU_BARRIER_STORAGE);
}

/* How it went some steps ago. */
static void
hear (LiquidViscous *self,
      Course        *course,
      gboolean       wait)
{
	LrgGpuReadback *told;

	while ((told = g_queue_peek_head (&course->told)) != NULL &&
	       (wait || g_queue_get_length (&course->told) > 64 || lrg_gpu_readback_is_ready (told)))
	{
		GBytes *bytes = lrg_gpu_readback_get_bytes (told);

		if (bytes != NULL)
		{
			const CardState *s = g_bytes_get_data (bytes, NULL);
			const guint      used = (guint) MAX (s->rounds, 0);

			course->used = used;
			course->error = s->error;
			/* what is ordered and not needed costs little, what is missing
			 * is made up for later: take back slowly */
			if (!s->done)
				course->order = self->rounds;
			else
				course->order = CLAMP (MAX (used + used / 4 + 4, course->order * 3 / 4), 6, self->rounds);
		}
		g_object_unref (g_queue_pop_head (&course->told));
	}
}

static void
begin_gpu (LiquidViscous *self,
           Course        *course,
           gboolean       pressure,
           gboolean       fall)
{
	const guint begin = pressure ? GPU_PRESS_BEGIN : GPU_BEGIN;

	bind (self, KEEP_WAY, 0);
	bind (self, pressure ? KEEP_WAYS : KEEP_DIAGONAL, 1);
	bind (self, KEEP_REST, 2);
	lrg_gpu_program_set_int (self->programs[begin], "fall", fall ? 1 : 0);
	run_listed (self, course, begin);
	sum_up (self, course, 2, 0.0f);
}

/* go_down() for numbers of single precision: two summations a round, which do
 * not drift.  First along the weight, then by the rules from there. */
static void
go_down_gpu (LiquidViscous *self,
             Course        *course,
             gboolean       pressure,
             LrgGpuBuffer  *x)
{
	const guint     apply = pressure ? GPU_PRESS_APPLY : GPU_APPLY;
	const guint     move = pressure ? GPU_PRESS_MOVE : GPU_MOVE;
	LrgGpuReadback *told;
	guint           i;

	hear (self, course, FALSE);
	if (self->blocks && !pressure)
		bind (self, KEEP_HOLD, 8);
	bind (self, KEEP_WAY, 0);
	bind (self, KEEP_AHEAD, 1);
	bind (self, KEEP_SECOND, 2);
	run_nodes (self, GPU_CLEAR);
	begin_gpu (self, course, pressure, !pressure);
	for (i = 0; i <= course->order; i++)
	{
		if (i == 1 && !pressure)
			begin_gpu (self, course, FALSE, FALSE);
		bind (self, KEEP_WAY, 0);
		bind (self, pressure ? KEEP_WAYS : KEEP_HOLD, 1);
		bind (self, i & 1 ? KEEP_SECOND : KEEP_AHEAD, 2);
		bind (self, KEEP_MASS, 3);
		bind (self, KEEP_WORK, 4);
		bind (self, i & 1 ? KEEP_AHEAD : KEEP_SECOND, 5);
		run_listed (self, course, apply);
		sum_up (self, course, 3, 0.0f);
		bind (self, pressure ? KEEP_WAYS : KEEP_DIAGONAL, 1);
		bind (self, KEEP_REST, 2);
		lrg_gpu_buffer_bind (x, 3);
		run_listed (self, course, move);
		sum_up (self, course, 4, 0.0f);
	}
	lrg_gpu_compute_barrier (self->compute, LRG_GPU_BARRIER_TRANSFER);
	told = lrg_gpu_buffer_read_later (course->state, 0, sizeof (CardState));
	if (told != NULL)
		g_queue_push_tail (&course->told, told);
}

void
_lrg_liquid_viscous_prepare_gpu (LiquidViscous *self,
                                 LrgGpuBuffer  *u,
                                 LrgGpuBuffer  *cell,
                                 LrgGpuBuffer  *blend,
                                 LrgGpuBuffer  *fill,
                                 LrgGpuBuffer  *pressure,
                                 gfloat         most,
                                 gfloat         speed,
                                 gboolean       again)
{
	lrg_gpu_program_set_int (self->programs[GPU_CELLS], "again", again ? 1 : 0);
	lrg_gpu_program_set_float (self->programs[GPU_CELLS], "most", most);
	lrg_gpu_program_set_float (self->programs[GPU_CELLS], "speed", speed);
	bind (self, KEEP_HOLD, 1);
	lrg_gpu_buffer_bind (pressure, 2);
	/* the work's buffer holds for a moment what cells are, and the second's the
	 * faces' own mass */
	bind (self, KEEP_WORK, 0);
	lrg_gpu_buffer_bind (cell, 3);
	lrg_gpu_buffer_bind (blend, 6);
	lrg_gpu_buffer_bind (fill, 7);
	run_nodes (self, GPU_CELLS);
	bind (self, KEEP_HOLD, 1);
	lrg_gpu_buffer_bind (u, 2);
	bind (self, KEEP_MASS, 3);
	bind (self, KEEP_WAY, 4);
	bind (self, KEEP_SECOND, 5);
	run_nodes (self, GPU_EDGES);
	bind (self, KEEP_DIAGONAL, 4);
	begin_list (self, &self->friction);
	run_nodes (self, GPU_DIAGONAL);
	end_list (self, &self->friction);
}

void
_lrg_liquid_viscous_solve_gpu (LiquidViscous *self,
                               LrgGpuBuffer  *u,
                               const gfloat  *push,
                               gfloat         speed)
{
	const gfloat scale = sqrtf (push[0] * push[0] + push[1] * push[1] + push[2] * push[2]);

	lrg_gpu_buffer_bind (u, 0);
	bind (self, KEEP_HOLD, 1);
	bind (self, KEEP_REST, 2);
	bind (self, KEEP_MASS, 3);
	bind (self, KEEP_WAY, 4);
	bind (self, KEEP_SECOND, 5);
	lrg_gpu_program_set_floats (self->programs[GPU_BEGIN], "push", push, 3);
	lrg_gpu_program_set_float (self->programs[GPU_STEP], "speed", speed);
	run_listed (self, &self->friction, GPU_START);
	sum_up (self, &self->friction, 0, scale);
	go_down_gpu (self, &self->friction, FALSE, u);
	bind (self, KEEP_DIAGONAL, 1);
	bind (self, KEEP_MASS, 3);
	lrg_gpu_buffer_bind (u, 7);
	run_nodes (self, GPU_MARK);
}

void
_lrg_liquid_viscous_press_gpu (LiquidViscous *self,
                               LrgGpuBuffer  *u,
                               LrgGpuBuffer  *cell,
                               LrgGpuBuffer  *blend,
                               LrgGpuBuffer  *pressure,
                               gfloat         loose)
{
	Course *course = loose > 0.0f ? &self->crowd : &self->volume;

	/* one state is enough for both, but not one memory of how long it takes */
	course->state = self->volume.state;
	lrg_gpu_buffer_bind (pressure, 0);
	bind (self, KEEP_WAYS, 1);
	lrg_gpu_buffer_bind (u, 2);
	lrg_gpu_buffer_bind (cell, 3);
	bind (self, KEEP_REST, 4);
	lrg_gpu_buffer_bind (blend, 6);
	begin_list (self, course);
	run_nodes (self, GPU_WAYS);
	end_list (self, course);
	bind (self, KEEP_REST, 2);
	run_listed (self, course, GPU_VOLUME);
	lrg_gpu_program_set_float (self->programs[GPU_STEP], "loose", loose);
	sum_up (self, course, 1, 0.0f);
	go_down_gpu (self, course, TRUE, pressure);
}

LrgGpuBuffer *
_lrg_liquid_viscous_get_hold_gpu (LiquidViscous *self)
{
	return self->buffers[KEEP_HOLD];
}

void
_lrg_liquid_viscous_get_result (LiquidViscous *self,
                                guint         *out_rounds,
                                gfloat        *out_error)
{
	if (self->compute != NULL)
		hear (self, &self->friction, TRUE);
	*out_rounds = self->compute != NULL ? self->friction.used : self->last_rounds;
	*out_error = self->compute != NULL ? self->friction.error : self->last_error;
}
