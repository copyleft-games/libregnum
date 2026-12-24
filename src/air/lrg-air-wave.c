/* lrg-air-wave.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgAirWave.
 *
 * Finite volumes: each cell has a volume V and open faces G to its
 * neighbours, both from the shared grid, so that half open doors and walls
 * between the lattice planes count with their true size.  In time it is the
 * leapfrog scheme, written with pressure only:
 *
 *   p+ - 2 p + p- = k (sum of G (p_j - p)) - walls - layer,  k = l^2 / V
 *
 * with l = c dt / h = 0.57, below the limit 1 / sqrt 3 of a cubic grid.  With
 * G = V = 1 it is the well-known seven-point scheme.  It keeps a discrete
 * energy exactly (lrg_air_wave_get_energy()).
 *
 * Walls react locally: the flow into them is Y p.  Y = a + b / (1 + j w / wc)
 * has one state for a cell whatever the materials in it, because wc is the
 * same for all; with a >= 0 and a + b >= 0 it can only take energy.
 *
 * The layer at open sides is a stretch of air with friction and leakage: each
 * of its cells is longer than it looks, and takes from the pressure and from
 * the flow.  All of its numbers are positive, so it can only take energy,
 * whatever it is joined to.  A perfectly matched layer sends back far less in
 * the open, but it works against waves that die out with distance instead of
 * travelling, as in a corridor below its first cross mode: with walls around
 * it, such a field grows without end.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-air-wave.h"
#include "lrg-air-wave-private.h"
#include "../core/lrg-worker-team-private.h"

#define COURANT      0.57
#define WALL_CORNER  125.0           /* Hz, wc of every wall */
#define LAYER        7               /* cells of the absorbing layer */
#define EDGE         8               /* cells along a brick */
#define G_UNIT       16384.0f        /* of an open face */
#define RECORD_STEPS 1024            /* steps of recordings on the graphics card */
#define N_BINDINGS   13u             /* storage buffers bound at once */
#define MAX_INJECT   512             /* cells that sounds enter at */
#define MOST_CELLS   (1u << 26)      /* 56 bytes each: 3.5 GiB */
#define AT_ONCE      400000000u      /* cells times steps sent off in one go */

/* The layer, from the inside out: how much longer than a cell each is, how
 * much longer the way through the face before it, and what the middle and that
 * face take in a step.  Found by a search for the least largest reflection of
 * waves of 5.5 to 100 cells at angles up to 60 degrees, with the scheme's own
 * dispersion: a tenth of the pressure (-20 dB); a fifth at 70 degrees, 0.45 at
 * 78. */
static const gdouble layer_long[LAYER] = { 2.8126, 2.7007, 3.9835, 4.4330, 5.2430, 4.6044, 21.0855 };
static const gdouble layer_way[LAYER] = { 1.0231, 1.0706, 1.0066, 1.0175, 1.0023, 1.0043, 1.4992 };
static const gdouble layer_leak[LAYER] = { 0.0019, 0.0058, 0.0041, 0.0044, 0.0009, 0.0542, 0.0195 };
static const gdouble layer_friction[LAYER] = { 0.3492, 0.0060, 0.1148, 0.0287, 0.0510, 0.0081, 0.2198 };

/* Values of a cell along an axis. */
enum
{
	DAMP_MIDDLE,         /* what the pressure loses in a step */
	DAMP_FACE,           /* what the flow through the far face loses */
	DAMP_BACK,           /* how much less the near face counts, for its length */
	DAMP_AHEAD,          /* and the far one */
	DAMP
};

#define FLAG_OPEN    1u
#define FLAG_WALL    2u
#define FLAG_LAYER   4u

/* As the program on the graphics card reads it. */
typedef struct
{
	guint16 g[3];
	guint16 flags;
} Coef;

typedef struct
{
	guint32 cell[8];
	gfloat  weight[8];
} Point;

typedef struct
{
	Point   point;
	gfloat *samples;
	guint   n;
	guint64 start;
	gfloat  at[3];
} Sound;

typedef struct
{
	guint  brick;
	gfloat steps;        /* from when on it can hold sound */
} BrickTime;

/* What is in a brick decides how much of the work it needs. */
typedef enum
{
	BRICK_FREE,          /* nothing but whole open cells */
	BRICK_MIXED,         /* walls, corners, cells of other sizes */
	BRICK_LAYER,         /* some of the absorbing layer, and all else */
	N_BRICK_KINDS
} BrickKind;

struct _LrgAirWave
{
	GObject          parent_instance;

	LrgAirSnapshot  *snap;
	guint            level;
	LrgAirBackend    backend;
	gfloat           h;
	gdouble          c;
	gdouble          dt;
	gint             first[3];      /* the grid cell that field cell 0 is */
	gint             n[3];
	guint            total;
	gint             layer_lo[3];   /* cells of the layer at each end */
	gint             layer_hi[3];   /* first cell behind the place at the far end */
	gboolean         below[3];      /* whether there is a layer at each end */
	gboolean         above[3];

	Coef            *coef;
	gfloat          *k;
	gfloat          *wall;          /* 2 a cell */
	gfloat          *damp[3];       /* DAMP a cell of each axis */
	gfloat          *damp_all;

	/* bricks in the order sound gets to them */
	GArray          *times[N_BRICK_KINDS];      /* BrickTime */
	guint            first_brick[N_BRICK_KINDS];
	guint           *order;         /* all of them, kind after kind */
	gboolean         order_stale;

	GArray          *sounds;        /* Sound */
	GArray          *listeners;     /* Point */
	GPtrArray       *records;       /* GArray of gfloat, one a listener */
	guint64          step;
	guint            now;           /* which of p is the present */

	/* the processor */
	LrgWorkerTeam   *team;
	gfloat          *p[2];
	gfloat          *q;             /* state of the walls */
	gfloat          *phi[2];        /* 3 a cell, only in layers: what friction does
	                                 * to the flow through its far faces */

	/* the graphics card */
	LrgGpuCompute   *compute;
	LrgGpuProgram   *programs[N_BRICK_KINDS];
	LrgGpuProgram   *inject_program;
	LrgGpuProgram   *point_program;
	LrgGpuProgram   *clean_program;
	LrgGpuBuffer    *g_p[2];
	LrgGpuBuffer    *g_coef;
	LrgGpuBuffer    *g_k;
	LrgGpuBuffer    *g_wall;
	LrgGpuBuffer    *g_q;
	LrgGpuBuffer    *g_phi[2];
	LrgGpuBuffer    *g_damp;
	LrgGpuBuffer    *g_order;
	LrgGpuBuffer    *g_inject;      /* cells, then values of each step */
	LrgGpuBuffer    *g_listen;
	LrgGpuBuffer    *g_record;
	GQueue           pending;       /* Pending */
	gboolean         lost;          /* something of a recording did not come back */
};

typedef struct
{
	LrgGpuReadback *copy;
	guint           steps;
	guint           listeners;
} Pending;

G_DEFINE_FINAL_TYPE (LrgAirWave, lrg_air_wave, G_TYPE_OBJECT)

GType
lrg_air_backend_get_type (void)
{
	static gsize id = 0;

	if (g_once_init_enter (&id))
	{
		static const GEnumValue values[] = {
			{ LRG_AIR_BACKEND_AUTO, "LRG_AIR_BACKEND_AUTO", "auto" },
			{ LRG_AIR_BACKEND_CPU, "LRG_AIR_BACKEND_CPU", "cpu" },
			{ LRG_AIR_BACKEND_GPU, "LRG_AIR_BACKEND_GPU", "gpu" },
			{ 0, NULL, NULL }
		};
		GType t = g_enum_register_static ("LrgAirBackend", values);

		g_once_init_leave (&id, t);
	}
	return (GType) id;
}

/* ==========================================================================
 * Air and walls
 * ========================================================================== */

gfloat
lrg_air_speed_of_sound (gfloat kelvin)
{
	return 331.3f * sqrtf (MAX (kelvin, 1.0f) / 273.15f);
}

/* Absorption for sound from all directions of a real admittance. */
static gdouble
paris (gdouble y)
{
	const gdouble z = 1.0 / y;

	return 8.0 * y * (1.0 + 1.0 / (1.0 + z) - 2.0 * y * log (1.0 + z));
}

gfloat
lrg_air_wall_admittance (gfloat absorption)
{
	gdouble lo = 0.0;
	gdouble hi = 0.638;
	guint   i;

	if (absorption <= 0.0f)
		return 0.0f;
	if (absorption >= 0.951f)
		return (gfloat) hi;
	for (i = 0; i < 50; i++)
	{
		gdouble mid = 0.5 * (lo + hi);

		/* for a hard wall the formula takes the difference of large numbers */
		if ((mid < 1e-5 ? 8.0 * mid : paris (mid)) < absorption)
			lo = mid;
		else
			hi = mid;
	}
	return (gfloat) (0.5 * (lo + hi));
}

/* The a and b of a material that come nearest to its admittance at 63, 125
 * and 250 Hz.  Errors count in proportion: soft things let in ten times as
 * much at 250 Hz as an octave below, and a fit of the plain numbers would only
 * see that. */
static void
fit_wall (LrgAirMaterial *material,
          gdouble        *a,
          gdouble        *b)
{
	gdouble x[3];
	gdouble y[3];
	gdouble w[3];
	gdouble s = 0.0;
	gdouble sx = 0.0;
	gdouble sy = 0.0;
	gdouble sxx = 0.0;
	gdouble sxy = 0.0;
	guint   i;

	for (i = 0; i < 3; i++)
	{
		gdouble f = lrg_air_band_frequency (i) / WALL_CORNER;

		x[i] = 1.0 / (1.0 + f * f);
		y[i] = lrg_air_wall_admittance (lrg_air_material_get_absorption (material, i));
		w[i] = 1.0 / MAX (y[i] * y[i], 1e-8);
		s += w[i];
		sx += w[i] * x[i];
		sy += w[i] * y[i];
		sxx += w[i] * x[i] * x[i];
		sxy += w[i] * x[i] * y[i];
	}
	*b = (s * sxy - sx * sy) / (s * sxx - sx * sx);
	*a = (sy - *b * sx) / s;
	if (*a < 0.0)
	{
		*a = 0.0;
		*b = sxy / sxx;
	}
	else if (*a + *b < 0.0)
	{
		/* y = a (1 - x) */
		gdouble num = 0.0;
		gdouble den = 0.0;

		for (i = 0; i < 3; i++)
		{
			num += w[i] * y[i] * (1.0 - x[i]);
			den += w[i] * (1.0 - x[i]) * (1.0 - x[i]);
		}
		*a = num / den;
		*b = -*a;
	}
}

gfloat
_lrg_air_wave_wall_absorption (LrgAirMaterial *material,
                               gfloat          frequency)
{
	const gdouble x = frequency / WALL_CORNER;
	gdouble       a;
	gdouble       b;
	gdouble       re;
	gdouble       im;
	gdouble       sum = 0.0;
	guint         i;

	fit_wall (material, &a, &b);
	re = a + b / (1.0 + x * x);
	im = -b * x / (1.0 + x * x);
	/* over all angles, by Paris */
	for (i = 0; i < 64; i++)
	{
		const gdouble mu = (i + 0.5) / 64.0;

		sum += 2.0 * mu * 4.0 * mu * re / ((mu + re) * (mu + re) + im * im) / 64.0;
	}
	return (gfloat) CLAMP (sum, 0.0, 1.0);
}

/* ==========================================================================
 * Coefficients
 * ========================================================================== */

typedef struct
{
	LrgAirWave *self;
	gint        z0;
	gint        lo[3];       /* the cells to work out */
	gint        hi[3];
	gdouble     wall_a[256];
	gdouble     wall_b[256];
} CoefJob;

/* The grid cell a field cell stands for: beyond the grid the last one goes
 * on, ground and walls alike.  Returns whether it is in the grid. */
static gboolean
grid_cell (LrgAirWave *self,
           const guint *size,
           const gint  *c,
           LrgAirCell  *out)
{
	gint     g[3];
	gboolean inside = TRUE;
	guint    k;

	for (k = 0; k < 3; k++)
	{
		g[k] = self->first[k] + c[k];
		if (g[k] < 0 || g[k] >= (gint) size[k])
		{
			inside = FALSE;
			g[k] = CLAMP (g[k], 0, (gint) size[k] - 1);
		}
	}
	lrg_air_snapshot_get_cell (self->snap, self->level, g[0], g[1], g[2], out);
	return inside;
}

/* Whether a field cell is one of the closed shell around everything. */
static gboolean
in_shell (LrgAirWave *self,
          const gint *c)
{
	guint k;

	for (k = 0; k < 3; k++)
		if (c[k] < self->layer_lo[k] - (self->below[k] ? LAYER : 0)
		    || c[k] >= self->layer_hi[k] + (self->above[k] ? LAYER : 0))
			return TRUE;
	return FALSE;
}

static void
coef_range (guint    first,
            guint    last,
            guint    worker,
            gpointer data)
{
	const CoefJob *job = data;
	LrgAirWave    *self = job->self;
	const gfloat   l2 = (gfloat) (COURANT * COURANT);
	const gfloat   kq = (gfloat) (G_PI * WALL_CORNER * self->dt);
	guint          size[3];
	gint           c[3];
	guint          k;

	lrg_air_snapshot_get_n_cells (self->snap, self->level, size);
	for (c[2] = job->z0 + (gint) first; c[2] < job->z0 + (gint) last; c[2]++)
		for (c[1] = job->lo[1]; c[1] < job->hi[1]; c[1]++)
			for (c[0] = job->lo[0]; c[0] < job->hi[0]; c[0]++)
			{
				guint      at = (guint) c[0] + (guint) self->n[0] * ((guint) c[1] + (guint) self->n[1] * (guint) c[2]);
				Coef      *coef = &self->coef[at];
				LrgAirCell cell;
				gboolean   inside;
				gdouble    a;
				gdouble    b;
				gfloat     w;

				memset (coef, 0, sizeof *coef);
				self->k[at] = 0.0f;
				self->wall[at * 2u] = self->wall[at * 2u + 1u] = 0.0f;
				if (in_shell (self, c))
					continue;
				inside = grid_cell (self, size, c, &cell);
				if (cell.volume <= 0.0f)
					continue;
				coef->flags = FLAG_OPEN;
				self->k[at] = l2 / cell.volume;
				for (k = 0; k < 3; k++)
				{
					gint       d[3] = { c[0], c[1], c[2] };
					LrgAirCell next;
					gboolean   both;
					gfloat     open;

					d[k]++;
					if (in_shell (self, d))
						continue;
					both = grid_cell (self, size, d, &next) && inside;
					open = both || (self->first[k] + c[k] >= 0 && self->first[k] + d[k] < (gint) size[k])
					       ? cell.face[k] : MIN (MIN (cell.volume, next.volume), 1.0f);
					coef->g[k] = (guint16) CLAMP (open * G_UNIT + 0.5f, 0.0f, 65535.0f);
				}
				for (k = 0; k < 3; k++)
					if (self->damp[k][c[k] * DAMP + DAMP_FACE] > 0.0f || self->damp[k][c[k] * DAMP + DAMP_BACK] < 1.0f
					    || self->damp[k][c[k] * DAMP + DAMP_AHEAD] < 1.0f)
						coef->flags |= FLAG_LAYER;
				if (cell.wall_area <= 0.0f)
					continue;
				a = job->wall_a[cell.material] * cell.share + job->wall_a[cell.material2] * (1.0 - cell.share);
				b = job->wall_b[cell.material] * cell.share + job->wall_b[cell.material2] * (1.0 - cell.share);
				if (a == 0.0 && b == 0.0)
					continue;
				w = (gfloat) COURANT * cell.wall_area / cell.volume;
				self->wall[at * 2u] = w * (gfloat) (a + b * kq / (1.0 + kq));
				self->wall[at * 2u + 1u] = w * (gfloat) (b / (1.0 + kq));
				coef->flags |= FLAG_WALL;
			}
}

/* The step is only stable when no cell has more open faces than its volume
 * can feed (Gershgorin's bound of the operator): such slivers count as a
 * little larger than they are. */
static void
limit_range (guint    first,
             guint    last,
             guint    worker,
             gpointer data)
{
	const CoefJob *job = data;
	LrgAirWave    *self = job->self;
	const guint    row = (guint) self->n[0];
	const guint    plane = row * (guint) self->n[1];
	guint          at;

	for (at = (guint) (job->z0 + (gint) first) * plane; at < (guint) (job->z0 + (gint) last) * plane; at++)
	{
		const Coef *c = &self->coef[at];
		gfloat      sum;
		gfloat      most;

		if (!(c->flags & FLAG_OPEN))
			continue;
		sum = (gfloat) ((guint) c->g[0] + c->g[1] + c->g[2] + self->coef[at - 1u].g[0] + self->coef[at - row].g[1]
		                + self->coef[at - plane].g[2]) / G_UNIT;
		most = 1.98f / MAX (sum, 1e-6f);
		if (self->k[at] > most)
		{
			self->wall[at * 2u] *= most / self->k[at];
			self->wall[at * 2u + 1u] *= most / self->k[at];
			self->k[at] = most;
		}
	}
}

/* Works out the coefficients of field cells @lo to @hi (not in it). */
static void
make_coefficients (LrgAirWave *self,
                   const gint *lo,
                   const gint *hi)
{
	CoefJob job;
	guint   i;
	guint   k;

	memset (&job, 0, sizeof job);
	job.self = self;
	for (k = 0; k < 3; k++)
	{
		job.lo[k] = MAX (lo[k], 0);
		job.hi[k] = MIN (hi[k], self->n[k]);
	}
	for (i = 1; i < 256; i++)
	{
		LrgAirMaterial *material = lrg_air_snapshot_get_material (self->snap, i);

		if (material != NULL)
			fit_wall (material, &job.wall_a[i], &job.wall_b[i]);
	}
	job.z0 = job.lo[2];
	if (job.hi[2] <= job.lo[2])
		return;
	_lrg_worker_team_run (self->team, (guint) (job.hi[2] - job.lo[2]), 1, coef_range, &job);
	/* a cell's neighbours count too */
	job.z0 = MAX (job.lo[2] - 1, 1);
	_lrg_worker_team_run (self->team, (guint) (MIN (job.hi[2] + 1, self->n[2] - 1) - job.z0), 1, limit_range, &job);
	self->order_stale = TRUE;
}

/* The layer number of cell @i along axis @k, from 0 inside; -1 for none. */
static gint
layer_of (LrgAirWave *self,
          guint       k,
          gint        i)
{
	gint depth = -1;

	if (self->below[k] && i < self->layer_lo[k])
		depth = self->layer_lo[k] - 1 - i;
	else if (self->above[k] && i >= self->layer_hi[k])
		depth = i - self->layer_hi[k];
	return depth < LAYER ? depth : -1;
}

static void
make_layers (LrgAirWave *self)
{
	guint k;
	gint  i;

	self->damp_all = g_new0 (gfloat, (gsize) (self->n[0] + self->n[1] + self->n[2]) * DAMP);
	self->damp[0] = self->damp_all;
	self->damp[1] = self->damp[0] + self->n[0] * DAMP;
	self->damp[2] = self->damp[1] + self->n[1] * DAMP;
	for (k = 0; k < 3; k++)
	{
		for (i = 0; i < self->n[k]; i++)
		{
			gint here = layer_of (self, k, i);
			gint next = i + 1 < self->n[k] ? layer_of (self, k, i + 1) : -1;
			gint face = MAX (here, next);    /* the one between belongs to the outer cell */

			self->damp[k][i * DAMP + DAMP_MIDDLE] = here >= 0 ? (gfloat) layer_leak[here] : 0.0f;
			self->damp[k][i * DAMP + DAMP_FACE] = face >= 0 ? (gfloat) layer_friction[face] : 0.0f;
			self->damp[k][i * DAMP + DAMP_AHEAD] = (gfloat) (1.0 / ((here >= 0 ? layer_long[here] : 1.0)
			                                                        * (face >= 0 ? layer_way[face] : 1.0)));
		}
		for (i = 0; i < self->n[k]; i++)
		{
			gint here = layer_of (self, k, i);
			gint face = MAX (here, i > 0 ? layer_of (self, k, i - 1) : -1);

			self->damp[k][i * DAMP + DAMP_BACK] = (gfloat) (1.0 / ((here >= 0 ? layer_long[here] : 1.0)
			                                                       * (face >= 0 ? layer_way[face] : 1.0)));
		}
	}
}

/* ==========================================================================
 * Bricks
 * ========================================================================== */

static gint
compare_times (gconstpointer a,
               gconstpointer b)
{
	const BrickTime *x = a;
	const BrickTime *y = b;

	if (x->steps != y->steps)
		return x->steps < y->steps ? -1 : 1;
	return x->brick < y->brick ? -1 : x->brick > y->brick ? 1 : 0;
}

/* What kind of brick begins at cell @at; FALSE when all of it is solid. */
static gboolean
kind_of_brick (LrgAirWave *self,
               gint        at,
               BrickKind  *kind)
{
	const gint   sy = self->n[0];
	const gint   sz = self->n[0] * self->n[1];
	const gfloat k = (gfloat) (COURANT * COURANT);
	const guint  whole = (guint) G_UNIT;
	gboolean     open = FALSE;
	gint         x;
	gint         y;
	gint         z;

	*kind = BRICK_FREE;
	for (z = 0; z < EDGE; z++)
		for (y = 0; y < EDGE; y++)
			for (x = 0; x < EDGE; x++)
			{
				const gint  cell = at + x + sy * y + sz * z;
				const Coef *c = &self->coef[cell];

				open = open || (c->flags & FLAG_OPEN);
				if (c->flags & FLAG_LAYER)
				{
					*kind = BRICK_LAYER;
					return TRUE;
				}
				/* the shell is closed, so the cells before it exist */
				if (*kind == BRICK_FREE
				    && (c->flags != FLAG_OPEN || self->k[cell] != k || c->g[0] != whole || c->g[1] != whole || c->g[2] != whole
				        || self->coef[cell - 1].g[0] != whole || self->coef[cell - sy].g[1] != whole
				        || self->coef[cell - sz].g[2] != whole))
					*kind = BRICK_MIXED;
			}
	return open;
}

/* Puts the bricks that have air in the order in which sound arrives. */
static void
order_bricks (LrgAirWave *self)
{
	const gint b[3] = { self->n[0] / EDGE, self->n[1] / EDGE, self->n[2] / EDGE };
	guint      total = 0;
	guint      i;
	guint      kind;
	gint       c[3];

	if (!self->order_stale)
		return;
	self->order_stale = FALSE;
	for (kind = 0; kind < N_BRICK_KINDS; kind++)
		g_array_set_size (self->times[kind], 0);
	for (c[2] = 0; c[2] < b[2]; c[2]++)
		for (c[1] = 0; c[1] < b[1]; c[1]++)
			for (c[0] = 0; c[0] < b[0]; c[0]++)
			{
				BrickTime time;
				BrickKind what;

				if (!kind_of_brick (self, EDGE * (c[0] + self->n[0] * (c[1] + self->n[1] * c[2])), &what))
					continue;
				time.brick = (guint) (c[0] + b[0] * (c[1] + b[1] * c[2]));
				time.steps = G_MAXFLOAT;
				for (i = 0; i < self->sounds->len; i++)
				{
					const Sound *sound = &g_array_index (self->sounds, Sound, i);
					gdouble      far = 0.0;
					guint        k;

					for (k = 0; k < 3; k++)
					{
						gdouble lo = c[k] * EDGE - sound->at[k];
						gdouble d = MAX (MAX (lo, -lo - EDGE), 0.0);

						far += d * d;
					}
					/* two cells early: where the sound enters is that wide */
					time.steps = MIN (time.steps, (gfloat) ((gdouble) sound->start + (sqrt (far) - 2.0) / COURANT));
				}
				g_array_append_val (self->times[what], time);
			}
	for (kind = 0; kind < N_BRICK_KINDS; kind++)
	{
		self->first_brick[kind] = total;
		total += self->times[kind]->len;
		g_array_sort (self->times[kind], compare_times);
	}
	self->order = g_renew (guint, self->order, MAX (total, 1u));
	for (kind = 0; kind < N_BRICK_KINDS; kind++)
		for (i = 0; i < self->times[kind]->len; i++)
			self->order[self->first_brick[kind] + i] = g_array_index (self->times[kind], BrickTime, i).brick;
	if (self->g_order != NULL && total > 0)
		lrg_gpu_buffer_write (self->g_order, 0, self->order, total * sizeof (guint));
}

/* How many of a kind count at @step. */
static guint
count_bricks (LrgAirWave *self,
              BrickKind   kind,
              guint64     step)
{
	guint lo = 0;
	guint hi = self->times[kind]->len;

	while (lo < hi)
	{
		guint mid = (lo + hi) / 2u;

		if (g_array_index (self->times[kind], BrickTime, mid).steps <= (gfloat) step)
			lo = mid + 1u;
		else
			hi = mid;
	}
	return lo;
}

/* ==========================================================================
 * Points
 * ========================================================================== */

/* The cells around @point it can be seen from, and how near they are. */
static gboolean
find_point (LrgAirWave   *self,
            const gfloat *point,
            Point        *out,
            gfloat       *out_cell)
{
	gfloat  origin[3];
	gfloat  at[3];
	gint    base[3];
	gfloat  sum = 0.0f;
	gfloat  nearest = G_MAXFLOAT;
	guint   n = 0;
	guint   i;
	guint   k;

	memset (out, 0, sizeof *out);
	lrg_air_wave_get_origin (self, origin);
	for (k = 0; k < 3; k++)
	{
		at[k] = (point[k] - origin[k]) / self->h;
		if (out_cell != NULL)
			out_cell[k] = at[k];
		/* also false for what is no number */
		if (!(at[k] >= 1.0f && at[k] <= (gfloat) (self->n[k] - 1)))
			return FALSE;
		base[k] = (gint) floorf (at[k] - 0.5f);
	}
	for (i = 0; i < 8; i++)
	{
		gfloat weight = 1.0f;
		gfloat center[3];
		gfloat way[3];
		gfloat length = 0.0f;
		guint  cell;
		gint   c[3];

		for (k = 0; k < 3; k++)
		{
			gfloat f = at[k] - 0.5f - (gfloat) base[k];

			c[k] = base[k] + (gint) (i >> k & 1u);
			weight *= i >> k & 1u ? f : 1.0f - f;
			center[k] = origin[k] + ((gfloat) c[k] + 0.5f) * self->h;
			way[k] = center[k] - point[k];
			length += way[k] * way[k];
		}
		length = sqrtf (length);
		cell = (guint) (c[0] + self->n[0] * (c[1] + self->n[1] * c[2]));
		if (weight <= 0.0f || !(self->coef[cell].flags & FLAG_OPEN))
			continue;
		/* not through a wall */
		if (length > 1e-4f && lrg_air_snapshot_trace (self->snap, point, way, length, NULL))
			continue;
		out->cell[n] = cell;
		out->weight[n++] = weight;
		sum += weight;
	}
	if (n > 0 && sum > 1e-3f)
	{
		for (i = 0; i < n; i++)
			out->weight[i] /= sum;
		return TRUE;
	}
	/* in the part of a cell that belongs to a neighbour: the nearest one that
	 * can be seen, else none */
	memset (out, 0, sizeof *out);
	for (i = 0; i < 27; i++)
	{
		gint   c[3] = { (gint) floorf (at[0]) + (gint) (i % 3u) - 1, (gint) floorf (at[1]) + (gint) (i / 3u % 3u) - 1,
			            (gint) floorf (at[2]) + (gint) (i / 9u) - 1 };
		gfloat way[3];
		gfloat length = 0.0f;
		guint  cell;

		for (k = 0; k < 3; k++)
		{
			way[k] = origin[k] + ((gfloat) c[k] + 0.5f) * self->h - point[k];
			length += way[k] * way[k];
		}
		length = sqrtf (length);
		cell = (guint) (c[0] + self->n[0] * (c[1] + self->n[1] * c[2]));
		if (cell >= self->total || !(self->coef[cell].flags & FLAG_OPEN) || length >= nearest || length < 1e-4f
		    || lrg_air_snapshot_trace (self->snap, point, way, length, NULL))
			continue;
		nearest = length;
		out->cell[0] = cell;
		out->weight[0] = 1.0f;
	}
	return nearest < G_MAXFLOAT;
}

/* ==========================================================================
 * The processor
 * ========================================================================== */

typedef struct
{
	LrgAirWave   *self;
	const gfloat *now;
	gfloat       *next;      /* holds the past */
	const gfloat *flow;      /* of the layer, half a step ago */
	gfloat       *new_flow;
	const guint  *bricks;
	BrickKind     kind;
} StepJob;

/* Wider registers where the processor has them; without fused operations, so
 * that every processor gives the same numbers. */
#if defined(__x86_64__) && defined(__linux__) && defined(__GNUC__) && !defined(__clang__)
#define WIDE __attribute__ ((target_clones ("avx2", "default"), optimize ("O3")))
#else
#define WIDE
#endif

static void
brick_corner (LrgAirWave *self,
              guint       brick,
              gint       *c)
{
	const guint bx = (guint) self->n[0] / EDGE;
	const guint by = (guint) self->n[1] / EDGE;

	c[0] = (gint) (brick % bx) * EDGE;
	c[1] = (gint) (brick / bx % by) * EDGE;
	c[2] = (gint) (brick / bx / by) * EDGE;
}

/* Bricks of open air: the seven-point scheme. */
WIDE static void
free_bricks (const guint  *corners,
             guint         n,
             const gfloat *__restrict__ now,
             gfloat       *__restrict__ next,
             gint          sy,
             gint          sz)
{
	const gfloat k = (gfloat) (COURANT * COURANT);
	guint        i;

	for (i = 0; i < n; i++)
	{
		gint y;
		gint z;

		for (z = 0; z < EDGE; z++)
			for (y = 0; y < EDGE; y++)
			{
				const gfloat *p = now + corners[i] + sy * y + sz * z;
				gfloat       *out = next + corners[i] + sy * y + sz * z;
				gint          x;

				for (x = 0; x < EDGE; x++)
				{
					gfloat sum = (p[x + 1] - p[x]) + (p[x - 1] - p[x]) + (p[x + sy] - p[x]) + (p[x - sy] - p[x])
					             + (p[x + sz] - p[x]) + (p[x - sz] - p[x]);

					out[x] = 2.0f * p[x] - out[x] + k * sum;
				}
			}
	}
}

/* What drives air through the far face of @cell along @axis now: the pressure
 * and the friction, the mean of the half steps around; @out gets the new one. */
static inline gfloat
layer_flow (const StepJob *job,
            gint           cell,
            const gint    *c,
            guint          axis,
            gint           stride,
            gfloat        *out)
{
	const gfloat z = job->self->damp[axis][c[axis] * DAMP + DAMP_FACE];
	const gfloat push = job->now[cell + stride] - job->now[cell];
	const gfloat was = job->flow[cell * 3 + (gint) axis];
	const gfloat is = ((1.0f - 0.5f * z) * was - z * push) / (1.0f + 0.5f * z);

	if (out != NULL)
		*out = is;
	return push + 0.5f * (was + is);
}

static void
step_cell (const StepJob *job,
           gint           cell,
           const gint    *c,
           gfloat         kq)
{
	LrgAirWave   *self = job->self;
	const gint    stride[3] = { 1, self->n[0], self->n[0] * self->n[1] };
	const guint   flags = self->coef[cell].flags;
	const gfloat  p = job->now[cell];
	const gfloat  past = job->next[cell];
	gfloat        sum = 0.0f;
	gfloat        right = 2.0f * p;
	gfloat        loss = 0.0f;
	gfloat        next;
	guint         k;

	if (!(flags & FLAG_OPEN))
	{
		job->next[cell] = 0.0f;
		return;
	}
	if (flags & FLAG_LAYER)
		for (k = 0; k < 3; k++)
		{
			const gfloat *damp = &self->damp[k][c[k] * DAMP];
			gint          d[3] = { c[0], c[1], c[2] };
			gfloat        ahead = layer_flow (job, cell, c, k, stride[k], &job->new_flow[cell * 3 + (gint) k]);
			gfloat        back;

			d[k]--;
			back = layer_flow (job, cell - stride[k], d, k, stride[k], NULL);
			sum += (gfloat) self->coef[cell].g[k] / G_UNIT * damp[DAMP_AHEAD] * ahead
			       - (gfloat) self->coef[cell - stride[k]].g[k] / G_UNIT * damp[DAMP_BACK] * back;
			loss += damp[DAMP_MIDDLE];
		}
	else
		for (k = 0; k < 3; k++)
			sum += (gfloat) self->coef[cell].g[k] / G_UNIT * (job->now[cell + stride[k]] - p)
			       + (gfloat) self->coef[cell - stride[k]].g[k] / G_UNIT * (job->now[cell - stride[k]] - p);
	if (flags & FLAG_WALL)
	{
		loss += self->wall[cell * 2];
		right -= self->wall[cell * 2 + 1] * self->q[cell];
	}
	right += self->k[cell] * sum;
	next = (right - past * (1.0f - 0.5f * loss)) / (1.0f + 0.5f * loss);
	if (flags & FLAG_WALL)
		self->q[cell] = 2.0f * (self->q[cell] + kq * 0.5f * (next - past)) / (1.0f + kq) - self->q[cell];
	job->next[cell] = next;
}

static void
step_range (guint    first,
            guint    last,
            guint    worker,
            gpointer data)
{
	const StepJob *job = data;
	LrgAirWave    *self = job->self;
	const gint     sy = self->n[0];
	const gint     sz = self->n[0] * self->n[1];
	const gfloat   kq = (gfloat) (G_PI * WALL_CORNER * self->dt);
	guint          i;

	for (i = first; i < last; i++)
	{
		gint  b[3];
		gint  c[3];
		guint corner;

		brick_corner (self, job->bricks[i], b);
		corner = (guint) (b[0] + sy * b[1] + sz * b[2]);
		if (job->kind == BRICK_FREE)
		{
			free_bricks (&corner, 1, job->now, job->next, sy, sz);
			continue;
		}
		for (c[2] = b[2]; c[2] < b[2] + EDGE; c[2]++)
			for (c[1] = b[1]; c[1] < b[1] + EDGE; c[1]++)
				for (c[0] = b[0]; c[0] < b[0] + EDGE; c[0]++)
					step_cell (job, c[0] + sy * c[1] + sz * c[2], c, kq);
	}
}

/* ==========================================================================
 * The graphics card
 * ========================================================================== */

/* KIND is that of the bricks: open air needs two buffers, walls six, and only
 * the layer needs all. */
static const gchar *run_source =
	"layout(local_size_x = 8, local_size_y = 8, local_size_z = 8) in;\n"
	"layout(std430, binding = 0) readonly buffer Now { float now[]; };\n"
	"layout(std430, binding = 1) buffer Next { float next[]; };\n"
	"layout(std430, binding = 9) readonly buffer Orders { uint order[]; };\n"
	"uniform ivec3 u_size;\n"
	"uniform int u_first;\n"
	"uniform int u_bricks;\n"
	"uniform float u_k;\n"
	"#if KIND > 0\n"
	"struct Cell { uint gxy; uint gzf; };\n"
	"layout(std430, binding = 2) readonly buffer Coefs { Cell cells[]; };\n"
	"layout(std430, binding = 3) readonly buffer Ks { float k[]; };\n"
	"layout(std430, binding = 4) readonly buffer Walls { vec2 wall[]; };\n"
	"layout(std430, binding = 5) buffer States { float q[]; };\n"
	"uniform float u_kq;\n"
	"const float unit = 1.0 / 16384.0;\n"
	"#endif\n"
	"#if KIND > 1\n"
	"layout(std430, binding = 6) readonly buffer Flows { vec4 flow[]; };\n"
	"layout(std430, binding = 7) writeonly buffer NewFlows { vec4 new_flow[]; };\n"
	"layout(std430, binding = 8) readonly buffer Damps { float damp[]; };\n"
	"int base (int axis) { return axis == 0 ? 0 : axis == 1 ? 4 * u_size.x : 4 * (u_size.x + u_size.y); }\n"
	"vec4 along (int axis, int i) { int at = base (axis) + 4 * i; return vec4 (damp[at], damp[at + 1], damp[at + 2], damp[at + 3]); }\n"
	/* what friction makes of the flow through a face */
	"vec3 rub (vec3 was, vec3 push, vec3 z) { return ((1.0 - 0.5 * z) * was - z * push) / (1.0 + 0.5 * z); }\n"
	"#endif\n"
	"void main ()\n"
	"{\n"
	"	uint number = gl_WorkGroupID.x + 32768u * gl_WorkGroupID.y;\n"
	"	if (number >= uint (u_bricks))\n"
	"		return;\n"
	"	ivec3 n = u_size / 8;\n"
	"	int b = int (order[uint (u_first) + number]);\n"
	"	ivec3 c = ivec3 (b % n.x, b / n.x % n.y, b / n.x / n.y) * 8 + ivec3 (gl_LocalInvocationID);\n"
	"	int sy = u_size.x;\n"
	"	int sz = u_size.x * u_size.y;\n"
	"	int at = c.x + sy * c.y + sz * c.z;\n"
	"#if KIND == 0\n"
	"	float p = now[at];\n"
	"	float sum = (now[at + 1] - p) + (now[at - 1] - p) + (now[at + sy] - p) + (now[at - sy] - p)\n"
	"	          + (now[at + sz] - p) + (now[at - sz] - p);\n"
	"	next[at] = 2.0 * p - next[at] + u_k * sum;\n"
	"#else\n"
	"	Cell cell = cells[at];\n"
	"	uint f = cell.gzf >> 16;\n"
	"	if (f == 0u)\n"
	"	{\n"
	"		next[at] = 0.0;\n"
	"		return;\n"
	"	}\n"
	"	float p = now[at];\n"
	"	vec3 a = vec3 (cell.gxy & 0xffffu, cell.gxy >> 16, cell.gzf & 0xffffu) * unit;\n"
	"	vec3 o = vec3 (cells[at - 1].gxy & 0xffffu, cells[at - sy].gxy >> 16, cells[at - sz].gzf & 0xffffu) * unit;\n"
	"	float sum = dot (a, vec3 (now[at + 1], now[at + sy], now[at + sz]) - p)\n"
	"	          + dot (o, vec3 (now[at - 1], now[at - sy], now[at - sz]) - p);\n"
	"	float past = next[at];\n"
	"	float right = 2.0 * p;\n"
	"	float loss = 0.0;\n"
	"#if KIND > 1\n"
	"	if ((f & 4u) != 0u)\n"
	"	{\n"
	"		vec4 dx = along (0, c.x);\n"
	"		vec4 dy = along (1, c.y);\n"
	"		vec4 dz = along (2, c.z);\n"
	"		vec3 push = vec3 (now[at + 1], now[at + sy], now[at + sz]) - p;\n"
	"		vec3 pull = p - vec3 (now[at - 1], now[at - sy], now[at - sz]);\n"
	"		vec3 was = flow[at].xyz;\n"
	"		vec3 old = vec3 (flow[at - 1].x, flow[at - sy].y, flow[at - sz].z);\n"
	"		vec3 is = rub (was, push, vec3 (dx.y, dy.y, dz.y));\n"
	"		vec3 back = rub (old, pull, vec3 (along (0, c.x - 1).y, along (1, c.y - 1).y, along (2, c.z - 1).y));\n"
	"		sum = dot (a * vec3 (dx.w, dy.w, dz.w), push + 0.5 * (was + is))\n"
	"		    - dot (o * vec3 (dx.z, dy.z, dz.z), pull + 0.5 * (old + back));\n"
	"		loss += dx.x + dy.x + dz.x;\n"
	"		new_flow[at] = vec4 (is, 0.0);\n"
	"	}\n"
	"#endif\n"
	"	vec2 w = vec2 (0.0);\n"
	"	float state = 0.0;\n"
	"	if ((f & 2u) != 0u)\n"
	"	{\n"
	"		w = wall[at];\n"
	"		state = q[at];\n"
	"		loss += w.x;\n"
	"		right -= w.y * state;\n"
	"	}\n"
	"	right += k[at] * sum;\n"
	"	float ahead = (right - past * (1.0 - 0.5 * loss)) / (1.0 + 0.5 * loss);\n"
	"	if ((f & 2u) != 0u)\n"
	"		q[at] = 2.0 * (state + u_kq * 0.5 * (ahead - past)) / (1.0 + u_kq) - state;\n"
	"	next[at] = ahead;\n"
	"#endif\n"
	"}\n";

/* Listeners record the present field while the next one is made; sounds enter
 * that afterwards.  So sample i of either is the time i dt. */
static const gchar *point_source =
	"layout(local_size_x = 64) in;\n"
	"struct Point { uint cell[8]; float weight[8]; };\n"
	"layout(std430, binding = 0) readonly buffer Now { float now[]; };\n"
	"layout(std430, binding = 11) readonly buffer Listens { Point points[]; };\n"
	"layout(std430, binding = 12) writeonly buffer Records { float record[]; };\n"
	"uniform int u_step;\n"
	"uniform int u_n;\n"
	"void main ()\n"
	"{\n"
	"	int me = int (gl_LocalInvocationIndex);\n"
	"	if (me >= u_n)\n"
	"		return;\n"
	"	float sum = 0.0;\n"
	"	for (int i = 0; i < 8; i++)\n"
	"		sum += points[me].weight[i] * now[points[me].cell[i]];\n"
	"	record[u_step * 64 + me] = sum;\n"
	"}\n";

static const gchar *inject_source =
	"layout(local_size_x = 64) in;\n"
	"layout(std430, binding = 1) buffer Next { float next[]; };\n"
	"layout(std430, binding = 10) readonly buffer Injects { uint inject[]; };\n"
	"uniform int u_step;\n"
	"uniform int u_n;\n"
	"void main ()\n"
	"{\n"
	"	for (int i = int (gl_LocalInvocationIndex); i < u_n; i += 64)\n"
	"		next[inject[i]] += uintBitsToFloat (inject[512 + u_step * 512 + i]);\n"
	"}\n";

/* Takes the sound out of what is solid now, and the memory out of walls that
 * are gone: neither may come back when they do. */
static const gchar *clean_source =
	"layout(local_size_x = 8, local_size_y = 8, local_size_z = 8) in;\n"
	"layout(std430, binding = 0) buffer Now { float now[]; };\n"
	"layout(std430, binding = 1) buffer Next { float next[]; };\n"
	"struct Cell { uint gxy; uint gzf; };\n"
	"layout(std430, binding = 2) readonly buffer Coefs { Cell cells[]; };\n"
	"layout(std430, binding = 5) buffer States { float q[]; };\n"
	"layout(std430, binding = 6) buffer Flows { vec4 flow[]; };\n"
	"layout(std430, binding = 7) buffer NewFlows { vec4 new_flow[]; };\n"
	"uniform ivec3 u_size;\n"
	"uniform ivec3 u_from;\n"
	"void main ()\n"
	"{\n"
	"	ivec3 c = u_from + ivec3 (gl_GlobalInvocationID);\n"
	"	int at = c.x + u_size.x * (c.y + u_size.y * c.z);\n"
	"	uint f = cells[at].gzf >> 16;\n"
	"	if ((f & 1u) == 0u)\n"
	"	{\n"
	"		now[at] = 0.0;\n"
	"		next[at] = 0.0;\n"
	"		flow[at] = vec4 (0.0);\n"
	"		new_flow[at] = vec4 (0.0);\n"
	"	}\n"
	"	if ((f & 2u) == 0u)\n"
	"		q[at] = 0.0;\n"
	"}\n";

struct _AirWavePrograms
{
	LrgGpuCompute *compute;                    /* ref */
	LrgGpuProgram *kinds[N_BRICK_KINDS];
	LrgGpuProgram *points;
	LrgGpuProgram *inject;
	LrgGpuProgram *clean;
};

void
_lrg_air_wave_programs_free (AirWavePrograms *self)
{
	guint i;

	if (self == NULL)
		return;
	for (i = 0; i < N_BRICK_KINDS; i++)
		g_clear_object (&self->kinds[i]);
	g_clear_object (&self->points);
	g_clear_object (&self->inject);
	g_clear_object (&self->clean);
	g_clear_object (&self->compute);
	g_free (self);
}

AirWavePrograms *
_lrg_air_wave_programs_new (LrgGpuCompute  *compute,
                            GError        **error)
{
	static const gchar *const kinds[N_BRICK_KINDS] = { "KIND 0", "KIND 1", "KIND 2" };
	AirWavePrograms          *self = g_new0 (AirWavePrograms, 1);
	gboolean                  fine = TRUE;
	guint                     i;

	self->compute = g_object_ref (compute);
	for (i = 0; i < N_BRICK_KINDS && fine; i++)
	{
		const gchar *defines[] = { kinds[i], NULL };

		self->kinds[i] = lrg_gpu_program_new (compute, "air wave", run_source, defines, error);
		fine = self->kinds[i] != NULL;
	}
	if (fine)
		self->points = lrg_gpu_program_new (compute, "air wave listeners", point_source, NULL, error);
	if (self->points != NULL)
		self->inject = lrg_gpu_program_new (compute, "air wave sounds", inject_source, NULL, error);
	if (self->inject != NULL)
		self->clean = lrg_gpu_program_new (compute, "air wave changes", clean_source, NULL, error);
	if (self->clean == NULL)
		g_clear_pointer (&self, _lrg_air_wave_programs_free);
	return self;
}

static gboolean
make_gpu (LrgAirWave       *self,
          AirWavePrograms  *shared,
          GError          **error)
{
	const gsize      n = self->total;
	guint            bricks = self->total / (EDGE * EDGE * EDGE);
	AirWavePrograms *programs = shared;
	guint            i;

	/* ten in one program, but bound at 0 to 12 */
	if (lrg_gpu_compute_get_max_buffers (self->compute) < N_BINDINGS)
	{
		g_set_error (error, LRG_GPU_COMPUTE_ERROR, LRG_GPU_COMPUTE_ERROR_LIMIT,
		             "the wave program needs %u storage buffers, the driver allows %u", N_BINDINGS,
		             lrg_gpu_compute_get_max_buffers (self->compute));
		return FALSE;
	}
	/* compiling them takes longer than all else */
	if (programs == NULL)
		programs = _lrg_air_wave_programs_new (self->compute, error);
	if (programs == NULL)
		return FALSE;
	for (i = 0; i < N_BRICK_KINDS; i++)
		self->programs[i] = g_object_ref (programs->kinds[i]);
	self->point_program = g_object_ref (programs->points);
	self->inject_program = g_object_ref (programs->inject);
	self->clean_program = g_object_ref (programs->clean);
	if (shared == NULL)
		_lrg_air_wave_programs_free (programs);
#define BUFFER(field, size, data) \
	do { \
		self->field = lrg_gpu_buffer_new (self->compute, size, data, error); \
		if (self->field == NULL) \
			return FALSE; \
	} while (0)
	for (i = 0; i < 2; i++)
	{
		BUFFER (g_p[i], n * sizeof (gfloat), NULL);
		BUFFER (g_phi[i], n * 4u * sizeof (gfloat), NULL);
	}
	BUFFER (g_coef, n * sizeof (Coef), self->coef);
	BUFFER (g_k, n * sizeof (gfloat), self->k);
	BUFFER (g_wall, n * 2u * sizeof (gfloat), self->wall);
	BUFFER (g_q, n * sizeof (gfloat), NULL);
	BUFFER (g_damp, (gsize) (self->n[0] + self->n[1] + self->n[2]) * DAMP * sizeof (gfloat), self->damp_all);
	BUFFER (g_order, bricks * sizeof (guint), NULL);
	BUFFER (g_inject, (gsize) MAX_INJECT * (RECORD_STEPS + 1u) * sizeof (guint32), NULL);
	BUFFER (g_listen, LRG_AIR_WAVE_MAX_POINTS * sizeof (Point), NULL);
	BUFFER (g_record, (gsize) RECORD_STEPS * LRG_AIR_WAVE_MAX_POINTS * sizeof (gfloat), NULL);
#undef BUFFER
	return TRUE;
}

/* ==========================================================================
 * Object
 * ========================================================================== */

static void
pending_free (gpointer data)
{
	g_clear_object (&((Pending *) data)->copy);
	g_free (data);
}

static void
sound_clear (gpointer data)
{
	g_free (((Sound *) data)->samples);
}

/* Forgets the graphics card. */
static void
drop_gpu (LrgAirWave *self)
{
	guint i;

	g_queue_clear_full (&self->pending, pending_free);
	for (i = 0; i < 2; i++)
	{
		g_clear_object (&self->g_p[i]);
		g_clear_object (&self->g_phi[i]);
	}
	for (i = 0; i < N_BRICK_KINDS; i++)
		g_clear_object (&self->programs[i]);
	g_clear_object (&self->g_coef);
	g_clear_object (&self->g_k);
	g_clear_object (&self->g_wall);
	g_clear_object (&self->g_q);
	g_clear_object (&self->g_damp);
	g_clear_object (&self->g_order);
	g_clear_object (&self->g_inject);
	g_clear_object (&self->g_listen);
	g_clear_object (&self->g_record);
	g_clear_object (&self->point_program);
	g_clear_object (&self->inject_program);
	g_clear_object (&self->clean_program);
	g_clear_object (&self->compute);
}

static void
lrg_air_wave_finalize (GObject *object)
{
	LrgAirWave *self = LRG_AIR_WAVE (object);
	guint       i;

	drop_gpu (self);
	for (i = 0; i < 2; i++)
	{
		g_free (self->p[i]);
		g_free (self->phi[i]);
	}
	for (i = 0; i < N_BRICK_KINDS; i++)
		g_array_unref (self->times[i]);
	g_free (self->q);
	g_free (self->coef);
	g_free (self->k);
	g_free (self->wall);
	g_free (self->damp_all);
	g_free (self->order);
	g_array_unref (self->sounds);
	g_array_unref (self->listeners);
	g_ptr_array_unref (self->records);
	g_clear_pointer (&self->team, _lrg_worker_team_free);
	g_clear_pointer (&self->snap, lrg_air_snapshot_unref);
	G_OBJECT_CLASS (lrg_air_wave_parent_class)->finalize (object);
}

static void
lrg_air_wave_class_init (LrgAirWaveClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_air_wave_finalize;
}

static void
lrg_air_wave_init (LrgAirWave *self)
{
	guint i;

	for (i = 0; i < N_BRICK_KINDS; i++)
		self->times[i] = g_array_new (FALSE, FALSE, sizeof (BrickTime));
	self->sounds = g_array_new (FALSE, TRUE, sizeof (Sound));
	g_array_set_clear_func (self->sounds, sound_clear);
	self->listeners = g_array_new (FALSE, TRUE, sizeof (Point));
	self->records = g_ptr_array_new_with_free_func ((GDestroyNotify) g_array_unref);
	g_queue_init (&self->pending);
}

/* The place, without anything to run it on: _lrg_air_wave_start(). */
LrgAirWave *
_lrg_air_wave_new_still (LrgAirSnapshot  *snapshot,
                         guint            level,
                         const gfloat    *min,
                         const gfloat    *max,
                         gfloat           speed,
                         guint            threads,
                         GError         **error)
{
	g_autoptr(LrgAirWave) self = NULL;
	gfloat                origin[3];
	guint                 size[3];
	const gint            zero[3] = { 0, 0, 0 };
	LrgAirSides           sides;
	gdouble               cells = 1.0;
	guint                 k;

	g_return_val_if_fail (snapshot != NULL && level < LRG_AIR_N_LEVELS, NULL);

	self = g_object_new (LRG_TYPE_AIR_WAVE, NULL);
	self->snap = lrg_air_snapshot_ref (snapshot);
	self->level = level;
	self->h = lrg_air_snapshot_get_cell_size (snapshot, level);
	self->c = speed >= 1.0f && speed <= 1e5f ? speed : 343.2;
	self->dt = COURANT * self->h / self->c;
	lrg_air_snapshot_get_origin (snapshot, origin);
	lrg_air_snapshot_get_n_cells (snapshot, level, size);
	sides = lrg_air_snapshot_get_open_sides (snapshot);
	for (k = 0; k < 3; k++)
	{
		/* bounds in floats: a corner may be further away than a gint counts */
		const gfloat last = (gfloat) size[k];
		gint         from = min != NULL && min[k] > origin[k] ? (gint) MIN (floorf ((min[k] - origin[k]) / self->h + 1e-3f), last - 1.0f) : 0;
		gint         to = max != NULL && max[k] < origin[k] + self->h * last
		                  ? (gint) MAX (ceilf ((max[k] - origin[k]) / self->h - 1e-3f), 0.0f) : (gint) size[k];

		to = CLAMP (to, from + 1, (gint) size[k]);

		/* a layer where space goes on, also where only the part ends */
		self->below[k] = from > 0 || (sides & (LRG_AIR_SIDE_X_MIN << (2u * k)) ? TRUE : FALSE);
		self->above[k] = to < (gint) size[k] || (sides & (LRG_AIR_SIDE_X_MAX << (2u * k)) ? TRUE : FALSE);

		/* and one closed cell around all of it */
		self->layer_lo[k] = 1 + (self->below[k] ? LAYER : 0);
		self->layer_hi[k] = self->layer_lo[k] + to - from;
		self->first[k] = from - self->layer_lo[k];
		self->n[k] = (self->layer_hi[k] + (self->above[k] ? LAYER : 0) + 1 + EDGE - 1) / EDGE * EDGE;
		cells *= self->n[k];
	}
	if (cells > MOST_CELLS)
	{
		g_set_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
		             "%d x %d x %d cells are more than the %u of a field: take a coarser level or a part of the place", self->n[0],
		             self->n[1], self->n[2], MOST_CELLS);
		return NULL;
	}
	self->total = (guint) cells;
	self->team = _lrg_worker_team_new (MIN (threads, 16u));
	self->coef = g_new0 (Coef, self->total);
	self->k = g_new0 (gfloat, self->total);
	self->wall = g_new0 (gfloat, (gsize) self->total * 2u);
	make_layers (self);
	make_coefficients (self, zero, self->n);

	self->backend = LRG_AIR_BACKEND_CPU;
	return g_steal_pointer (&self);
}

/* Gives it something to run on.  Sounds and listeners may be there already. */
gboolean
_lrg_air_wave_start (LrgAirWave       *self,
                     LrgAirBackend     backend,
                     LrgGpuCompute    *compute,
                     AirWavePrograms  *programs,
                     GError          **error)
{
	if (backend != LRG_AIR_BACKEND_CPU)
	{
		g_autoptr(GError) problem = NULL;

		self->compute = compute != NULL ? g_object_ref (compute) : lrg_gpu_compute_new (&problem);
		if (self->compute != NULL && backend == LRG_AIR_BACKEND_AUTO && lrg_gpu_compute_is_software (self->compute))
			g_clear_object (&self->compute);
		if (self->compute != NULL && make_gpu (self, programs, &problem))
		{
			self->backend = LRG_AIR_BACKEND_GPU;
			if (self->listeners->len > 0)
				lrg_gpu_buffer_write (self->g_listen, 0, self->listeners->data, self->listeners->len * sizeof (Point));
			self->order_stale = TRUE;
			return TRUE;
		}
		drop_gpu (self);
		if (backend == LRG_AIR_BACKEND_GPU)
		{
			g_propagate_error (error, g_steal_pointer (&problem));
			return FALSE;
		}
	}
	self->p[0] = g_new0 (gfloat, self->total);
	self->p[1] = g_new0 (gfloat, self->total);
	self->q = g_new0 (gfloat, self->total);
	self->phi[0] = g_new0 (gfloat, (gsize) self->total * 3u);
	self->phi[1] = g_new0 (gfloat, (gsize) self->total * 3u);
	return TRUE;
}

LrgAirWave *
lrg_air_wave_new (LrgAirSnapshot  *snapshot,
                  guint            level,
                  const gfloat    *min,
                  const gfloat    *max,
                  gfloat           speed,
                  LrgAirBackend    backend,
                  LrgGpuCompute   *compute,
                  GError         **error)
{
	g_autoptr(LrgAirWave) self = NULL;

	g_return_val_if_fail (compute == NULL || LRG_IS_GPU_COMPUTE (compute), NULL);

	self = _lrg_air_wave_new_still (snapshot, level, min, max, speed, 0, error);
	if (self == NULL || !_lrg_air_wave_start (self, backend, compute, NULL, error))
		return NULL;
	return g_steal_pointer (&self);
}

gboolean
_lrg_air_wave_is_lost (LrgAirWave *self)
{
	return self->lost;
}

LrgAirBackend
lrg_air_wave_get_backend (LrgAirWave *self)
{
	g_return_val_if_fail (LRG_IS_AIR_WAVE (self), LRG_AIR_BACKEND_CPU);
	return self->backend;
}

gdouble
lrg_air_wave_get_rate (LrgAirWave *self)
{
	g_return_val_if_fail (LRG_IS_AIR_WAVE (self), 0.0);
	return 1.0 / self->dt;
}

gfloat
lrg_air_wave_get_max_frequency (LrgAirWave *self)
{
	g_return_val_if_fail (LRG_IS_AIR_WAVE (self), 0.0f);
	return (gfloat) (self->c / (6.0 * self->h));
}

guint
lrg_air_wave_get_n_cells (LrgAirWave *self,
                          guint      *out)
{
	guint k;

	g_return_val_if_fail (LRG_IS_AIR_WAVE (self), 0);
	for (k = 0; out != NULL && k < 3; k++)
		out[k] = (guint) self->n[k];
	return self->total;
}

gfloat
lrg_air_wave_get_origin (LrgAirWave *self,
                         gfloat     *out)
{
	guint k;

	g_return_val_if_fail (LRG_IS_AIR_WAVE (self), 0.0f);
	lrg_air_snapshot_get_origin (self->snap, out);
	for (k = 0; k < 3; k++)
		out[k] += (gfloat) self->first[k] * self->h;
	return self->h;
}

/* What clean_source does, for cells @from to @to. */
static void
clean_cpu (LrgAirWave *self,
           const gint *from,
           const gint *to)
{
	gint  c[3];
	guint i;

	for (c[2] = from[2]; c[2] < to[2]; c[2]++)
		for (c[1] = from[1]; c[1] < to[1]; c[1]++)
			for (c[0] = from[0]; c[0] < to[0]; c[0]++)
			{
				gsize at = (gsize) c[0] + (gsize) self->n[0] * ((gsize) c[1] + (gsize) self->n[1] * (gsize) c[2]);
				guint flags = self->coef[at].flags;

				if (!(flags & FLAG_WALL))
					self->q[at] = 0.0f;
				if (flags & FLAG_OPEN)
					continue;
				for (i = 0; i < 2; i++)
				{
					self->p[i][at] = 0.0f;
					memset (&self->phi[i][at * 3u], 0, 3u * sizeof (gfloat));
				}
			}
}

static void
clean_gpu (LrgAirWave *self,
           const gint *from,
           const gint *to)
{
	gint  corner[3];
	guint groups[3];
	guint k;

	for (k = 0; k < 3; k++)
	{
		corner[k] = from[k] / EDGE * EDGE;
		groups[k] = (guint) ((to[k] - corner[k] + EDGE - 1) / EDGE);
	}
	lrg_gpu_program_set_ints (self->clean_program, "u_size", self->n, 3);
	lrg_gpu_program_set_ints (self->clean_program, "u_from", corner, 3);
	lrg_gpu_buffer_bind (self->g_p[self->now], 0);
	lrg_gpu_buffer_bind (self->g_p[1u - self->now], 1);
	lrg_gpu_buffer_bind (self->g_coef, 2);
	lrg_gpu_buffer_bind (self->g_q, 5);
	lrg_gpu_buffer_bind (self->g_phi[0], 6);
	lrg_gpu_buffer_bind (self->g_phi[1], 7);
	lrg_gpu_compute_dispatch (self->compute, self->clean_program, groups[0], groups[1], groups[2]);
	lrg_gpu_compute_barrier (self->compute, LRG_GPU_BARRIER_STORAGE);
}

void
lrg_air_wave_set_snapshot (LrgAirWave     *self,
                           LrgAirSnapshot *snapshot)
{
	gfloat lo[3];
	gfloat hi[3];
	gfloat origin[3];
	gint   from[3];
	gint   to[3];
	guint  before[3];
	guint  after[3];
	gsize  plane;
	gsize  first;
	gsize  n;
	guint  k;

	g_return_if_fail (LRG_IS_AIR_WAVE (self));
	g_return_if_fail (snapshot != NULL);
	lrg_air_snapshot_get_n_cells (self->snap, self->level, before);
	lrg_air_snapshot_get_n_cells (snapshot, self->level, after);
	g_return_if_fail (memcmp (before, after, sizeof before) == 0);

	if (snapshot == self->snap
	    || !lrg_air_snapshot_get_changed_box (snapshot, lrg_air_snapshot_get_serial (self->snap), lo, hi))
		return;
	lrg_air_snapshot_unref (self->snap);
	self->snap = lrg_air_snapshot_ref (snapshot);
	lrg_air_wave_get_origin (self, origin);
	for (k = 0; k < 3; k++)
	{
		from[k] = MAX ((gint) floorf ((lo[k] - origin[k]) / self->h) - 1, 0);
		to[k] = MIN ((gint) ceilf ((hi[k] - origin[k]) / self->h) + 1, self->n[k]);
		/* the layer repeats the cells at the edge */
		if (from[k] <= self->layer_lo[k])
			from[k] = 0;
		if (to[k] >= self->layer_hi[k])
			to[k] = self->n[k];
		if (from[k] >= to[k])
			return;
	}
	make_coefficients (self, from, to);
	if (self->backend != LRG_AIR_BACKEND_GPU)
	{
		clean_cpu (self, from, to);
		return;
	}
	plane = (gsize) self->n[0] * (gsize) self->n[1];
	first = (gsize) MAX (from[2] - 1, 0) * plane;
	n = (gsize) MIN (to[2] + 1, self->n[2]) * plane - first;
	lrg_gpu_buffer_write (self->g_coef, first * sizeof (Coef), &self->coef[first], n * sizeof (Coef));
	lrg_gpu_buffer_write (self->g_k, first * sizeof (gfloat), &self->k[first], n * sizeof (gfloat));
	lrg_gpu_buffer_write (self->g_wall, first * 2u * sizeof (gfloat), &self->wall[first * 2u], n * 2u * sizeof (gfloat));
	clean_gpu (self, from, to);
}

gboolean
lrg_air_wave_play (LrgAirWave   *self,
                   const gfloat *point,
                   const gfloat *pressure,
                   guint         n)
{
	Sound sound;
	guint i;

	g_return_val_if_fail (LRG_IS_AIR_WAVE (self), FALSE);
	g_return_val_if_fail (point != NULL && pressure != NULL, FALSE);

	/* those that have ended leave their place, not their wake: the order of
	 * the bricks still counts them */
	if (self->sounds->len >= LRG_AIR_WAVE_MAX_POINTS || n == 0)
		return FALSE;
	memset (&sound, 0, sizeof sound);
	if (!find_point (self, point, &sound.point, sound.at))
		return FALSE;
	for (i = 0; i < 8; i++)
	{
		guint  cell = sound.point.cell[i];
		gfloat loss = self->wall[cell * 2u];
		guint  k;
		gint   c[3];

		if (sound.point.weight[i] <= 0.0f)
			continue;
		c[0] = (gint) (cell % (guint) self->n[0]);
		c[1] = (gint) (cell / (guint) self->n[0] % (guint) self->n[1]);
		c[2] = (gint) (cell / (guint) self->n[0] / (guint) self->n[1]);
		for (k = 0; k < 3; k++)
			loss += self->damp[k][c[k] * DAMP + DAMP_MIDDLE];
		/* p = rho Q' / (4 pi r): a source of 4 pi p(1 m) spread over a cell */
		sound.point.weight[i] *= self->k[cell] * 4.0f * (gfloat) G_PI / self->h / (1.0f + 0.5f * loss);
	}
	sound.samples = g_memdup2 (pressure, n * sizeof (gfloat));
	/* one of them would fill the field and stay */
	for (i = 0; i < n; i++)
		if (!(fabsf (sound.samples[i]) < 1e12f))
			sound.samples[i] = 0.0f;
	sound.n = n;
	sound.start = self->step;
	g_array_append_val (self->sounds, sound);
	self->order_stale = TRUE;
	return TRUE;
}

gfloat *
lrg_air_wave_make_impulse (LrgAirWave *self,
                           gfloat      cutoff,
                           guint      *out_n,
                           guint      *out_delay)
{
	gfloat *out;
	gdouble f;
	gdouble sum = 0.0;
	guint   half;
	guint   i;

	g_return_val_if_fail (LRG_IS_AIR_WAVE (self), NULL);
	g_return_val_if_fail (out_n != NULL && out_delay != NULL, NULL);

	if (cutoff <= 0.0f)
		cutoff = lrg_air_wave_get_max_frequency (self);
	f = cutoff * self->dt;
	half = (guint) ceil (1.4 / f);
	out = g_new (gfloat, half * 2u + 1u);
	for (i = 0; i <= half * 2u; i++)
	{
		gdouble x = (gdouble) i - (gdouble) half;
		gdouble w = x / (half + 1.0);
		gdouble window = 0.42 + 0.5 * cos (G_PI * w) + 0.08 * cos (2.0 * G_PI * w);

		out[i] = (gfloat) (window * (i == half ? 2.0 * f : sin (2.0 * G_PI * f * x) / (G_PI * x)));
		sum += out[i];
	}
	for (i = 0; i <= half * 2u; i++)
		out[i] = (gfloat) (out[i] / sum);
	*out_n = half * 2u + 1u;
	*out_delay = half;
	return out;
}

gint
lrg_air_wave_add_listener (LrgAirWave   *self,
                           const gfloat *point)
{
	Point   place;
	GArray *record;
	guint64 i;

	g_return_val_if_fail (LRG_IS_AIR_WAVE (self), -1);
	g_return_val_if_fail (point != NULL, -1);

	if (self->listeners->len >= LRG_AIR_WAVE_MAX_POINTS || !find_point (self, point, &place, NULL))
		return -1;
	/* recordings all begin when the field was still */
	record = g_array_new (FALSE, TRUE, sizeof (gfloat));
	if (self->backend == LRG_AIR_BACKEND_GPU)
	{
		guint n;

		(void) lrg_air_wave_get_recording (self, 0, TRUE, &n);
	}
	for (i = 0; i < self->step; i++)
	{
		const gfloat zero = 0.0f;

		g_array_append_val (record, zero);
	}
	g_ptr_array_add (self->records, record);
	g_array_append_val (self->listeners, place);
	if (self->g_listen != NULL)
		lrg_gpu_buffer_write (self->g_listen, 0, self->listeners->data, self->listeners->len * sizeof (Point));
	return (gint) self->listeners->len - 1;
}

/* The cells sounds enter at and what each gets in the steps to come.  Returns
 * how many there are; @values has MAX_INJECT for each step. */
static guint
gather_sounds (LrgAirWave *self,
               guint       steps,
               guint32    *cells,
               gfloat     *values)
{
	guint n = 0;
	guint i;
	guint j;
	guint k;
	guint s;

	for (i = 0; i < self->sounds->len; i++)
	{
		const Sound *sound = &g_array_index (self->sounds, Sound, i);

		if (self->step >= sound->start + sound->n)
			continue;
		for (j = 0; j < 8; j++)
		{
			if (sound->point.weight[j] <= 0.0f)
				continue;
			for (k = 0; k < n && cells[k] != sound->point.cell[j]; k++)
				;
			if (k == n)
			{
				if (n == MAX_INJECT)
					continue;
				cells[n++] = sound->point.cell[j];
				for (s = 0; s < steps; s++)
					values[(gsize) s * MAX_INJECT + k] = 0.0f;
			}
			for (s = 0; s < steps; s++)
			{
				guint64 at = self->step + s - sound->start;

				if (at < sound->n)
					values[(gsize) s * MAX_INJECT + k] += sound->point.weight[j] * sound->samples[at];
			}
		}
	}
	return n;
}

static void
run_cpu (LrgAirWave *self,
         guint       steps)
{
	guint32            cells[MAX_INJECT];
	g_autofree gfloat *values = g_new (gfloat, (gsize) steps * MAX_INJECT);
	guint              n_cells = gather_sounds (self, steps, cells, values);
	guint              s;
	guint              i;
	guint              k;

	for (s = 0; s < steps; s++)
	{
		StepJob job;

		job.self = self;
		job.now = self->p[self->now];
		job.next = self->p[1u - self->now];
		job.flow = self->phi[self->now];
		job.new_flow = self->phi[1u - self->now];
		for (i = 0; i < N_BRICK_KINDS; i++)
		{
			job.kind = (BrickKind) i;
			job.bricks = self->order + self->first_brick[i];
			_lrg_worker_team_run (self->team, count_bricks (self, job.kind, self->step), i == BRICK_FREE ? 16 : 4, step_range, &job);
		}
		for (i = 0; i < n_cells; i++)
			job.next[cells[i]] += values[(gsize) s * MAX_INJECT + i];
		for (i = 0; i < self->listeners->len; i++)
		{
			const Point *point = &g_array_index (self->listeners, Point, i);
			gfloat       sum = 0.0f;

			for (k = 0; k < 8; k++)
				sum += point->weight[k] * job.now[point->cell[k]];
			g_array_append_val ((GArray *) g_ptr_array_index (self->records, i), sum);
		}
		self->now = 1u - self->now;
		self->step++;
	}
}

static void
run_gpu (LrgAirWave *self,
         guint       steps)
{
	guint32             cells[MAX_INJECT];
	g_autofree gfloat  *values = g_new (gfloat, (gsize) steps * MAX_INJECT);
	guint               n_cells = gather_sounds (self, steps, cells, values);
	guint               last[N_BRICK_KINDS] = { G_MAXUINT, G_MAXUINT, G_MAXUINT };
	guint               s;
	guint               i;

	if (n_cells > 0)
	{
		lrg_gpu_buffer_write (self->g_inject, 0, cells, n_cells * sizeof (guint32));
		lrg_gpu_buffer_write (self->g_inject, MAX_INJECT * sizeof (guint32), values,
		                      (gsize) steps * MAX_INJECT * sizeof (gfloat));
	}
	for (i = 0; i < N_BRICK_KINDS; i++)
	{
		lrg_gpu_program_set_ints (self->programs[i], "u_size", self->n, 3);
		lrg_gpu_program_set_int (self->programs[i], "u_first", (gint) self->first_brick[i]);
		lrg_gpu_program_set_float (self->programs[i], "u_k", (gfloat) (COURANT * COURANT));
		lrg_gpu_program_set_float (self->programs[i], "u_kq", (gfloat) (G_PI * WALL_CORNER * self->dt));
	}
	lrg_gpu_program_set_int (self->point_program, "u_n", (gint) self->listeners->len);
	lrg_gpu_program_set_int (self->inject_program, "u_n", (gint) n_cells);
	lrg_gpu_buffer_bind (self->g_coef, 2);
	lrg_gpu_buffer_bind (self->g_k, 3);
	lrg_gpu_buffer_bind (self->g_wall, 4);
	lrg_gpu_buffer_bind (self->g_q, 5);
	lrg_gpu_buffer_bind (self->g_damp, 8);
	lrg_gpu_buffer_bind (self->g_order, 9);
	lrg_gpu_buffer_bind (self->g_inject, 10);
	lrg_gpu_buffer_bind (self->g_listen, 11);
	lrg_gpu_buffer_bind (self->g_record, 12);
	lrg_gpu_compute_begin_timer (self->compute, "air wave");
	for (s = 0; s < steps; s++)
	{
		lrg_gpu_buffer_bind (self->g_p[self->now], 0);
		lrg_gpu_buffer_bind (self->g_p[1u - self->now], 1);
		lrg_gpu_buffer_bind (self->g_phi[self->now], 6);
		lrg_gpu_buffer_bind (self->g_phi[1u - self->now], 7);
		/* all of these only read what is there and write what is to come */
		for (i = 0; i < N_BRICK_KINDS; i++)
		{
			guint n = count_bricks (self, (BrickKind) i, self->step);

			if (n == 0)
				continue;
			if (n != last[i])
				lrg_gpu_program_set_int (self->programs[i], "u_bricks", (gint) n);
			last[i] = n;
			/* more than 65535 groups along x are not allowed */
			lrg_gpu_compute_dispatch (self->compute, self->programs[i], MIN (n, 32768u), (n + 32767u) / 32768u, 1);
		}
		if (self->listeners->len > 0)
		{
			lrg_gpu_program_set_int (self->point_program, "u_step", (gint) s);
			lrg_gpu_compute_dispatch (self->compute, self->point_program, 1, 1, 1);
		}
		lrg_gpu_compute_barrier (self->compute, LRG_GPU_BARRIER_STORAGE);
		if (n_cells > 0)
		{
			lrg_gpu_program_set_int (self->inject_program, "u_step", (gint) s);
			lrg_gpu_compute_dispatch (self->compute, self->inject_program, 1, 1, 1);
			lrg_gpu_compute_barrier (self->compute, LRG_GPU_BARRIER_STORAGE);
		}
		self->now = 1u - self->now;
		self->step++;
	}
	lrg_gpu_compute_end_timer (self->compute, "air wave");
	if (self->listeners->len > 0)
	{
		Pending *p = g_new (Pending, 1);

		p->copy = lrg_gpu_buffer_read_later (self->g_record, 0,
		                                     (gsize) steps * LRG_AIR_WAVE_MAX_POINTS * sizeof (gfloat));
		p->steps = steps;
		p->listeners = self->listeners->len;
		g_queue_push_tail (&self->pending, p);
	}
	else
		lrg_gpu_compute_flush (self->compute);
}

void
lrg_air_wave_run (LrgAirWave *self,
                  guint       steps)
{
	g_return_if_fail (LRG_IS_AIR_WAVE (self));

	order_bricks (self);
	while (steps > 0)
	{
		guint n = MIN (steps, RECORD_STEPS);

		/* Work that takes the graphics card longer than some seconds is taken
		 * for a hang: the kernel throws it away, nobody is told, and the
		 * field stands still for so many steps.  So large ones go in parts of
		 * some tenths of a second. */
		if (self->backend == LRG_AIR_BACKEND_GPU)
			n = MIN (n, MAX (AT_ONCE / self->total, 1u));

		if (self->backend == LRG_AIR_BACKEND_GPU)
			run_gpu (self, n);
		else
			run_cpu (self, n);
		steps -= n;
	}
}

guint64
lrg_air_wave_get_step (LrgAirWave *self)
{
	g_return_val_if_fail (LRG_IS_AIR_WAVE (self), 0);
	return self->step;
}

const gfloat *
lrg_air_wave_get_recording (LrgAirWave *self,
                            guint       listener,
                            gboolean    wait,
                            guint      *out_n)
{
	GArray *record;

	g_return_val_if_fail (LRG_IS_AIR_WAVE (self), NULL);
	g_return_val_if_fail (out_n != NULL, NULL);

	while (!g_queue_is_empty (&self->pending))
	{
		Pending      *p = g_queue_peek_head (&self->pending);
		GBytes       *bytes;
		const gfloat *values;
		guint         s;
		guint         i;

		if (!wait && p->copy != NULL && !lrg_gpu_readback_is_ready (p->copy))
			break;
		bytes = p->copy != NULL ? lrg_gpu_readback_get_bytes (p->copy) : NULL;
		values = bytes != NULL ? g_bytes_get_data (bytes, NULL) : NULL;
		self->lost |= values == NULL;
		for (i = 0; i < p->listeners; i++)
			for (s = 0; s < p->steps; s++)
			{
				gfloat v = values != NULL ? values[s * LRG_AIR_WAVE_MAX_POINTS + i] : 0.0f;

				g_array_append_val ((GArray *) g_ptr_array_index (self->records, i), v);
			}
		pending_free (g_queue_pop_head (&self->pending));
	}
	*out_n = 0;
	if (listener >= self->records->len)
		return NULL;
	record = g_ptr_array_index (self->records, listener);
	*out_n = record->len;
	return (const gfloat *) record->data;
}

void
lrg_air_wave_read_pressure (LrgAirWave *self,
                            gfloat     *out)
{
	g_return_if_fail (LRG_IS_AIR_WAVE (self));
	g_return_if_fail (out != NULL);

	if (self->backend == LRG_AIR_BACKEND_GPU)
		lrg_gpu_buffer_read (self->g_p[self->now], 0, (gsize) self->total * sizeof (gfloat), out);
	else
		memcpy (out, self->p[self->now], (gsize) self->total * sizeof (gfloat));
}

gdouble
lrg_air_wave_get_energy (LrgAirWave *self)
{
	const gint         stride[3] = { 1, self->n[0], self->n[0] * self->n[1] };
	const gdouble      kq = G_PI * WALL_CORNER * self->dt;
	g_autofree gfloat *copies = NULL;
	const gfloat      *now;
	const gfloat      *past;
	const gfloat      *q;
	gdouble            sum = 0.0;
	guint              at;
	guint              k;

	g_return_val_if_fail (LRG_IS_AIR_WAVE (self), 0.0);

	if (self->backend == LRG_AIR_BACKEND_GPU)
	{
		gsize size = (gsize) self->total * sizeof (gfloat);

		copies = g_new (gfloat, (gsize) self->total * 3u);
		lrg_gpu_buffer_read (self->g_p[self->now], 0, size, copies);
		lrg_gpu_buffer_read (self->g_p[1u - self->now], 0, size, copies + self->total);
		lrg_gpu_buffer_read (self->g_q, 0, size, copies + (gsize) self->total * 2u);
		now = copies;
		past = copies + self->total;
		q = copies + (gsize) self->total * 2u;
	}
	else
	{
		now = self->p[self->now];
		past = self->p[1u - self->now];
		q = self->q;
	}
	for (at = 0; at < self->total; at++)
	{
		const Coef *c = &self->coef[at];
		gdouble     change;

		if (!(c->flags & FLAG_OPEN) || (c->flags & FLAG_LAYER))
			continue;
		change = (gdouble) now[at] - past[at];
		sum += 0.5 * change * change / self->k[at];
		for (k = 0; k < 3; k++)
			if (c->g[k] > 0 && !(self->coef[at + (guint) stride[k]].flags & FLAG_LAYER))
				sum += 0.5 * c->g[k] / (gdouble) G_UNIT * ((gdouble) now[at + (guint) stride[k]] - now[at])
				       * ((gdouble) past[at + (guint) stride[k]] - past[at]);
		if (c->flags & FLAG_WALL)
			sum += fabs ((gdouble) self->wall[at * 2u + 1u]) * (1.0 + kq) / (4.0 * kq * self->k[at]) * q[at] * q[at];
	}
	return sum;
}

void
lrg_air_wave_reset (LrgAirWave *self)
{
	guint i;

	g_return_if_fail (LRG_IS_AIR_WAVE (self));

	g_queue_clear_full (&self->pending, pending_free);
	g_array_set_size (self->sounds, 0);
	for (i = 0; i < self->records->len; i++)
		g_array_set_size (g_ptr_array_index (self->records, i), 0);
	self->step = 0;
	self->order_stale = TRUE;
	if (self->backend == LRG_AIR_BACKEND_GPU)
	{
		lrg_gpu_buffer_clear (self->g_p[0]);
		lrg_gpu_buffer_clear (self->g_p[1]);
		lrg_gpu_buffer_clear (self->g_q);
		lrg_gpu_buffer_clear (self->g_phi[0]);
		lrg_gpu_buffer_clear (self->g_phi[1]);
		return;
	}
	memset (self->p[0], 0, (gsize) self->total * sizeof (gfloat));
	memset (self->p[1], 0, (gsize) self->total * sizeof (gfloat));
	memset (self->q, 0, (gsize) self->total * sizeof (gfloat));
	memset (self->phi[0], 0, (gsize) self->total * 3u * sizeof (gfloat));
	memset (self->phi[1], 0, (gsize) self->total * 3u * sizeof (gfloat));
}
