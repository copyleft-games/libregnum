/* lrg-liquid-mix.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Several liquids in one place.
 *
 * Those of different families are phases that part.  Particles of both in one
 * cell stand for drops smaller than a cell: they move past each other with the
 * speed at which such drops rise in a crowd (Richardson and Zaki 1954), and
 * run together along the slope of how much there is of each, as drops that
 * touch do.  Both ways carry as much volume there as back.  Where the phases
 * meet pulls the tension between them (Brackbill, Kothe and Zemach 1992).
 *
 * Those of one family are one phase.  Every particle knows its shares of the
 * liquids, what matter it carries and how warm it is.  In each cell the
 * particles even out, as fast as diffusion and the stirring of the flow have
 * it, and cells give to their neighbours what they take from them, so that
 * nothing is made or lost.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-liquid-mix-private.h"
#include "lrg-liquid-private.h"
#include "lrg-liquid-particles.h"

#define PER_CELL    (LRG_LIQUID_PARTICLES_PER_CELL)
#define CELSIUS     (273.15f)
#define STEFAN      (5.670374e-8f)
#define GRID        (0.0289f)     /* Smagorinsky's constant squared, 0.17 */
#define MIX_SUM     (12)          /* numbers summed over the particles of a cell */
#define LARGEST     (0.003f)      /* m: drops in a cell are not larger */
#define FASTEST_WAY (0.4f)        /* of a cell that parting moves in a step */

enum
{
	SUM_N,           /* particles of the phase there is most of */
	SUM_SHARE,       /* 4 */
	SUM_MATTER = 5,  /* 3 */
	SUM_HEAT = 8,    /* of these particles */
	SUM_ROOM,        /* their heat capacity */
	SUM_ALL_HEAT,    /* and of all particles */
	SUM_ALL_ROOM
};

typedef struct
{
	gfloat  center[3];
	gfloat  radius;
	gint    matter;
	gdouble amount;
} Gift;

/* A cell's liquid, by the phase there is most of. */
typedef struct
{
	gfloat n;                /* particles of it; 0: no liquid at all */
	gfloat load[8];          /* the last: how warm, C, with the heat of melting */
	gfloat heat;             /* a particle's, J/m3 */
	gfloat t;                /* K, of all in the cell */
	gfloat room;             /* J/(m3 K), summed over all */
	gfloat conductivity;
	gfloat shine;
	gfloat thickness;        /* Pa s */
	gfloat shear;            /* 1/s */
	gfloat sink[LIQUID_MIX_MATTERS];
	guint  phase;
} CellMean;

struct _LiquidMix
{
	gint                 n[3];
	gsize                nodes;
	gfloat               origin[3];
	gfloat               dx;
	guint                max;

	LrgLiquid * const   *liquids;
	guint                n_liquids;
	guint                phase_of[LIQUID_MIX_LIQUIDS];
	guint                n_phases;
	LrgLiquidMatter     *matters[LIQUID_MIX_MATTERS];
	guint                n_matters;
	LiquidMixAround      around;
	gboolean             loaded;
	gboolean             around_set;

	/* from the above */
	gfloat               weight;                                          /* m/s2, for which @rise is */
	gfloat               rise[LIQUID_MIX_LIQUIDS][LIQUID_MIX_LIQUIDS];    /* of drops of one phase in another, up */
	gfloat               power[LIQUID_MIX_LIQUIDS][LIQUID_MIX_LIQUIDS];
	gfloat               tension[LIQUID_MIX_LIQUIDS][LIQUID_MIX_LIQUIDS];
	gfloat               join[LIQUID_MIX_LIQUIDS][LIQUID_MIX_LIQUIDS];    /* how fast drops run together, m/s */
	gfloat               pair[LIQUID_MIX_LIQUIDS][LIQUID_MIX_LIQUIDS][4]; /* how blends thicken; the fourth: whose share */
	gfloat               room[LIQUID_MIX_LIQUIDS];        /* heat capacity, J/(m3 K) */

	GArray              *gifts;

	/* processor */
	gfloat              *load;       /* LIQUID_MIX_LOAD a particle: shares, matter, degrees Celsius with the heat of melting */
	gfloat              *drift;      /* 3 a particle */
	gfloat              *count;      /* 4 a node: particles of each phase */
	gfloat              *part;       /* 4 a node: the share of each phase, evened out */
	gfloat              *sum;
	gfloat              *change;     /* like @sum: what a cell gets, and in SUM_N how fast it evens out */
	CellMean            *mean;       /* one a node */
	gfloat              *skin;       /* N/m */
	const LiquidMixStep *step;
	gfloat              *u;
	const gfloat        *blend;
	const gint          *busy;
	gfloat               dt;
};

/* ==========================================================================
 * What it is told
 * ========================================================================== */

LiquidMix *
_lrg_liquid_mix_new (const gint    *n,
                     const gfloat  *origin,
                     gfloat         dx,
                     guint          max,
                     LrgGpuCompute *compute,
                     GError       **error)
{
	LiquidMix *self = g_new0 (LiquidMix, 1);

	memcpy (self->n, n, sizeof self->n);
	memcpy (self->origin, origin, sizeof self->origin);
	self->nodes = (gsize) (n[0] + 1) * (gsize) (n[1] + 1) * (gsize) (n[2] + 1);
	self->dx = dx;
	self->max = max;
	self->gifts = g_array_new (FALSE, FALSE, sizeof (Gift));
	self->around.air_temperature = self->around.wall_temperature = 293.15f;
	return self;
}

void
_lrg_liquid_mix_free (LiquidMix *self)
{
	guint i;

	if (self == NULL)
		return;
	for (i = 0; i < self->n_matters; i++)
		lrg_liquid_matter_free (self->matters[i]);
	g_array_unref (self->gifts);
	g_free (self->load);
	g_free (self->drift);
	g_free (self->count);
	g_free (self->part);
	g_free (self->sum);
	g_free (self->change);
	g_free (self->mean);
	g_free (self->skin);
	g_free (self);
}

static void
make_room (LiquidMix *self)
{
	if (self->count != NULL)
		return;
	self->count = g_new0 (gfloat, self->nodes * 4);
	self->part = g_new0 (gfloat, self->nodes * 4);
	self->skin = g_new0 (gfloat, self->nodes);
	self->drift = g_new0 (gfloat, (gsize) self->max * 3);
}

static void
set_first_load (LiquidMix    *self,
                guint         liquid,
                gfloat        temperature,
                const gfloat *matter,
                gfloat       *load)
{
	guint i;

	memset (load, 0, sizeof (gfloat) * LIQUID_MIX_LOAD);
	load[liquid] = 1.0f;
	for (i = 0; matter != NULL && i < LIQUID_MIX_MATTERS; i++)
		load[4 + i] = matter[i];
	load[7] = _lrg_liquid_heat_of (self->liquids[liquid], temperature) - CELSIUS;
}

void
_lrg_liquid_mix_set_loaded (LiquidMix *self)
{
	if (self->loaded)
		return;
	self->loaded = TRUE;
	make_room (self);
	self->load = g_new0 (gfloat, (gsize) self->max * LIQUID_MIX_LOAD);
	self->sum = g_new0 (gfloat, self->nodes * MIX_SUM);
	self->change = g_new0 (gfloat, self->nodes * MIX_SUM);
	self->mean = g_new0 (CellMean, self->nodes);
}

gboolean
_lrg_liquid_mix_is_loaded (LiquidMix *self)
{
	return self->loaded;
}

guint
_lrg_liquid_mix_get_n_phases (LiquidMix *self)
{
	return self->n_phases;
}

void
_lrg_liquid_mix_set_liquids (LiquidMix         *self,
                             LrgLiquid * const *liquids,
                             guint              n)
{
	gboolean blends = FALSE;
	guint    i;
	guint    j;

	self->liquids = liquids;
	self->n_liquids = n;
	self->n_phases = 0;
	for (i = 0; i < n; i++)
	{
		for (j = 0; j < i && !lrg_liquid_mixes_with (liquids[i], liquids[j]); j++)
			;
		self->phase_of[i] = j < i ? self->phase_of[j] : self->n_phases++;
		blends |= j < i || liquids[i]->yield_stress > 0.1f;
		self->room[i] = liquids[i]->density * liquids[i]->heat_capacity;
	}
	for (i = 0; i < n; i++)
		for (j = 0; j < n; j++)
		{
			const LrgLiquid *a = liquids[i];         /* drops of it ... */
			const LrgLiquid *b = liquids[j];         /* ... in this */
			const guint      p = self->phase_of[i];
			const guint      q = self->phase_of[j];

			if (_lrg_liquid_get_pair (a, b, self->pair[i][j]))
				self->pair[i][j][3] = 1.0f;
			else
				self->pair[i][j][3] = 0.0f;
			if (p == q)
				continue;
			self->tension[p][q] = lrg_liquid_get_interfacial_tension (a, b);
			/* what tension does against friction, but no faster than a few
			 * cells a second: films between drops take their time */
			self->join[p][q] = MIN (self->tension[p][q] / (a->viscosity + b->viscosity), 4.0f * self->dx);
		}
	self->weight = -1.0f;
	if (self->n_phases > 1)
		make_room (self);
	if (blends)
		_lrg_liquid_mix_set_loaded (self);
}

/* How fast small drops of each phase rise in each other. */
static void
weigh (LiquidMix    *self,
       const gfloat *gravity)
{
	const gfloat g = sqrtf (gravity[0] * gravity[0] + gravity[1] * gravity[1] + gravity[2] * gravity[2]);
	const gfloat d = MIN (self->dx, LARGEST);
	guint        i;
	guint        j;

	if (fabsf (g - self->weight) < 1e-3f * g)
		return;
	self->weight = g;
	for (i = 0; i < self->n_liquids; i++)
		for (j = 0; j < self->n_liquids; j++)
		{
			const guint p = self->phase_of[i];
			const guint q = self->phase_of[j];
			gdouble     re;

			if (p == q)
				continue;
			self->rise[p][q] = g > 0.0f ? -lrg_liquid_settling_speed (self->liquids[j], d, self->liquids[i]->density, g) : 0.0f;
			re = self->liquids[j]->density * fabs (self->rise[p][q]) * d / MAX (self->liquids[j]->viscosity, 1e-7f);
			self->power[p][q] = _lrg_liquid_crowd_power (re);
		}
}

guint
_lrg_liquid_mix_add_matter (LiquidMix             *self,
                            const LrgLiquidMatter *matter)
{
	if (self->n_matters >= LIQUID_MIX_MATTERS)
		return G_MAXUINT;
	self->matters[self->n_matters] = _lrg_liquid_matter_copy_checked (matter);
	return self->n_matters++;
}

const LrgLiquidMatter *
_lrg_liquid_mix_get_matter (LiquidMix *self,
                            guint      number)
{
	return number < self->n_matters ? self->matters[number] : NULL;
}

guint
_lrg_liquid_mix_get_n_matters (LiquidMix *self)
{
	return self->n_matters;
}

void
_lrg_liquid_mix_set_around (LiquidMix             *self,
                            const LiquidMixAround *around)
{
	self->around = *around;
	self->around_set = TRUE;
}

gfloat
_lrg_liquid_mix_get_most_dt (LiquidMix *self)
{
	gdouble most = G_MAXFLOAT;
	guint   i;
	guint   j;

	for (i = 0; i < self->n_liquids; i++)
		for (j = 0; j < i; j++)
		{
			const gdouble s = self->tension[self->phase_of[i]][self->phase_of[j]];

			/* the shortest ripple between the two must not go further than a
			 * cell; wider cells do not see tension */
			if (self->phase_of[i] != self->phase_of[j] && s > 0.0 && self->dx < 0.02f)
				most = MIN (most, sqrt ((self->liquids[i]->density + self->liquids[j]->density) * pow (self->dx, 3.0) / (4.0 * G_PI * s)));
		}
	return (gfloat) most;
}

void
_lrg_liquid_mix_put_fresh (LiquidMix    *self,
                           guint         slot,
                           guint         liquid,
                           gfloat        temperature,
                           const gfloat *matter)
{
	if (self->loaded)
		set_first_load (self, liquid, temperature, matter, &self->load[(gsize) slot * LIQUID_MIX_LOAD]);
}

void
_lrg_liquid_mix_give (LiquidMix    *self,
                      const gfloat *center,
                      gfloat        radius,
                      gint          matter,
                      gdouble       amount)
{
	Gift gift;

	memcpy (gift.center, center, sizeof gift.center);
	gift.radius = radius;
	gift.matter = matter;
	gift.amount = amount;
	/* somebody who gives heat every frame where there is no liquid */
	if (self->gifts->len < 256)
		g_array_append_val (self->gifts, gift);
}

/* ==========================================================================
 * On the processor
 * ========================================================================== */

static inline gint
node_at (const LiquidMix *self,
         gint             x,
         gint             y,
         gint             z)
{
	return x + (self->n[0] + 1) * (y + (self->n[1] + 1) * z);
}

static inline gint
cell_of (const LiquidMix *self,
         const gfloat    *q,
         gint            *c)
{
	guint k;

	for (k = 0; k < 3; k++)
		c[k] = CLAMP ((gint) ((q[k] - self->origin[k]) / self->dx), 0, self->n[k] - 1);
	return node_at (self, c[0], c[1], c[2]);
}

/* How warm a load is, and how much heat a degree of it takes. */
static inline void
warmth_of (const LiquidMix *self,
           const gfloat    *load,
           gfloat          *out_temperature,
           gfloat          *out_room)
{
	gfloat room = 0.0f;
	guint  most = 0;
	guint  i;

	for (i = 0; i < self->n_liquids; i++)
	{
		room += load[i] * self->room[i];
		if (load[i] > load[most])
			most = i;
	}
	*out_room = MAX (room, 1.0f);
	/* what sets does so while most of it is that liquid */
	*out_temperature = load[most] > 2.0f / 3.0f ? _lrg_liquid_temperature_of (self->liquids[most], load[7] + CELSIUS) : load[7] + CELSIUS;
}

/* Gifts to those in reach; what finds nobody waits. */
static void
hand_out (LiquidMix           *self,
          const LiquidMixStep *step)
{
	const gfloat one = self->dx * self->dx * self->dx / PER_CELL;
	guint        g;

	for (g = 0; g < self->gifts->len;)
	{
		const Gift *gift = &g_array_index (self->gifts, Gift, g);
		const gfloat r2 = gift->radius * gift->radius;
		guint       n = 0;
		guint       pass;
		guint       i;

		for (pass = 0; pass < 2; pass++)
			for (i = 0; i < step->slots && (pass == 0 || n > 0); i++)
			{
				const gfloat *q = &step->particles[(gsize) i * LIQUID_MIX_STRIDE];
				gfloat       *load = &self->load[(gsize) i * LIQUID_MIX_LOAD];
				gfloat        t;
				gfloat        room;

				if (q[3] < 0.0f || (q[0] - gift->center[0]) * (q[0] - gift->center[0]) + (q[1] - gift->center[1]) * (q[1] - gift->center[1]) +
				                   (q[2] - gift->center[2]) * (q[2] - gift->center[2]) > r2)
					continue;
				if (pass == 0)
				{
					n++;
					continue;
				}
				if (gift->matter >= 0)
				{
					load[4 + gift->matter] = MAX (load[4 + gift->matter] + (gfloat) (gift->amount / (n * (gdouble) one)), 0.0f);
					continue;
				}
				warmth_of (self, load, &t, &room);
				load[7] = MAX (load[7] + (gfloat) (gift->amount / (n * (gdouble) one * room)), 1.0f - CELSIUS - 1e5f);
			}
		if (n > 0)
			g_array_remove_index_fast (self->gifts, g);
		else
			g++;
	}
}

/* Counts of a layer of cells, and sums over the particles of the phase there
 * is most of. */
static void
count_layers (guint    first,
              guint    last,
              guint    worker,
              gpointer data)
{
	LiquidMix           *self = data;
	const LiquidMixStep *step = self->step;
	const gsize          layer = (gsize) (self->n[0] + 1) * (gsize) (self->n[1] + 1);
	guint                z;

	for (z = first; z < last; z++)
	{
		guint i;

		memset (&self->count[z * layer * 4], 0, sizeof (gfloat) * 4 * layer);
		if (self->loaded)
			memset (&self->sum[z * layer * MIX_SUM], 0, sizeof (gfloat) * MIX_SUM * layer);
		if (z >= (guint) self->n[2])
			continue;
		for (i = step->layer[z]; i < step->layer[z + 1]; i++)
		{
			const gfloat *q = &step->particles[(gsize) step->order[i] * LIQUID_MIX_STRIDE];
			gint          c[3];

			self->count[cell_of (self, q, c) * 4 + (gint) self->phase_of[(guint) q[3]]] += 1.0f;
		}
		for (i = step->layer[z]; i < step->layer[z + 1] && self->loaded; i++)
		{
			const guint   slot = step->order[i];
			const gfloat *q = &step->particles[(gsize) slot * LIQUID_MIX_STRIDE];
			const gfloat *load = &self->load[(gsize) slot * LIQUID_MIX_LOAD];
			const guint   phase = self->phase_of[(guint) q[3]];
			gint          c[3];
			const gint    at = cell_of (self, q, c);
			const gfloat *n = &self->count[at * 4];
			gfloat       *s = &self->sum[at * MIX_SUM];
			gfloat        t;
			gfloat        room;
			guint         most = 0;
			guint         k;

			for (k = 1; k < self->n_phases; k++)
				if (n[k] > n[most])
					most = k;
			warmth_of (self, load, &t, &room);
			s[SUM_ALL_HEAT] += room * load[7];
			s[SUM_ALL_ROOM] += room;
			if (phase != most)
				continue;
			s[SUM_N] += 1.0f;
			for (k = 0; k < 7; k++)
				s[SUM_SHARE + k] += load[k];
			s[SUM_HEAT] += room * load[7];
			s[SUM_ROOM] += room;
		}
	}
}

/* Shares of the phases, evened out over the cells around; and of the tension
 * against air. */
static void
blur_layers (guint    first,
             guint    last,
             guint    worker,
             gpointer data)
{
	LiquidMix *self = data;
	gint       x;
	gint       y;
	gint       z;

	for (z = (gint) first; z < (gint) last; z++)
		for (y = 0; y < self->n[1]; y++)
			for (x = 0; x < self->n[0]; x++)
			{
				const gint at = node_at (self, x, y, z);
				gfloat     s[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
				gfloat     all;
				gfloat     pull = 0.0f;
				gint       i;
				gint       j;
				gint       k;
				guint      p;

				for (k = MAX (z - 1, 0); k <= MIN (z + 1, self->n[2] - 1); k++)
					for (j = MAX (y - 1, 0); j <= MIN (y + 1, self->n[1] - 1); j++)
						for (i = MAX (x - 1, 0); i <= MIN (x + 1, self->n[0] - 1); i++)
						{
							const gfloat *c = &self->count[node_at (self, i, j, k) * 4];
							const gfloat  f = (gfloat) ((2 - ABS (i - x)) * (2 - ABS (j - y)) * (2 - ABS (k - z)));

							for (p = 0; p < self->n_phases; p++)
								s[p] += f * c[p];
						}
				all = s[0] + s[1] + s[2] + s[3];
				for (p = 0; p < 4; p++)
				{
					self->part[at * 4 + p] = all > 0.0f ? s[p] / all : 0.0f;
					if (p < self->n_phases)
						pull += self->part[at * 4 + p] * self->liquids[self->n_phases == self->n_liquids ? p : 0]->surface_tension;
				}
				self->skin[at] = all > 0.0f ? pull : 0.0f;
			}
}

/* How the flow stirs a cell, 1/s. */
static gfloat
shear_at (const LiquidMix *self,
          gint             x,
          gint             y,
          gint             z)
{
	const gint    at = node_at (self, x, y, z);
	const gint    step[3] = { 1, self->n[0] + 1, (self->n[0] + 1) * (self->n[1] + 1) };
	const gint    c[3] = { x, y, z };
	const gfloat *u = self->step->u;
	gfloat        sum = 0.0f;
	guint         a;
	guint         b;

	for (a = 0; a < 3; a++)
	{
		const gfloat own = u[(at + step[a]) * 4 + (gint) a] - u[at * 4 + (gint) a];

		sum += 2.0f * own * own;
		for (b = a + 1; b < 3; b++)
		{
			/* over the four edges around, where there are cells on both sides */
			gfloat d = 0.0f;

			if (c[b] > 0 && c[b] + 1 < self->n[b])
				d += 0.25f * (u[(at + step[b]) * 4 + (gint) a] + u[(at + step[b] + step[a]) * 4 + (gint) a] -
				              u[(at - step[b]) * 4 + (gint) a] - u[(at - step[b] + step[a]) * 4 + (gint) a]);
			if (c[a] > 0 && c[a] + 1 < self->n[a])
				d += 0.25f * (u[(at + step[a]) * 4 + (gint) b] + u[(at + step[a] + step[b]) * 4 + (gint) b] -
				              u[(at - step[a]) * 4 + (gint) b] - u[(at - step[a] + step[b]) * 4 + (gint) b]);
			sum += d * d;
		}
	}
	return sqrtf (sum) / self->dx;
}

/* Of a load: density by that of the first liquid, the logarithm of its
 * viscosity while the flow shears it so, its tension. */
static void
traits_of (const LiquidMix *self,
           const gfloat    *load,
           gfloat           shear,
           gfloat          *out_weight,
           gfloat          *out_thick,
           gfloat          *out_tension)
{
	gfloat  logs[LIQUID_MIX_LIQUIDS];
	gfloat  own[LIQUID_MIX_LIQUIDS];
	gfloat  density = 0.0f;
	gfloat  tension = 0.0f;
	gfloat  yield = 0.0f;
	gdouble thick = 0.0;
	gfloat  grains = 0.0f;
	gfloat  packing = 0.6f;
	gfloat  t;
	gfloat  room;
	guint   i;
	guint   j;

	warmth_of (self, load, &t, &room);
	for (i = 0; i < self->n_liquids; i++)
	{
		const LrgLiquid *l = self->liquids[i];

		own[i] = 0.0f;
		if (load[i] <= 0.0f)
			continue;
		own[i] = load[i] * (gfloat) _lrg_liquid_density_at (l, t);
		/* what is thinned with something else by more than a third sets no more */
		logs[i] = (gfloat) _lrg_liquid_log_viscosity (l, load[i] > 2.0f / 3.0f ? t : MAX (t, l->freezing_point));
		density += own[i];
		tension += load[i] * MAX (l->surface_tension + l->tension_slope * (t - l->temperature), 0.0f);
		yield += load[i] * load[i] * l->yield_stress;
	}
	density = MAX (density, 1.0f);
	for (i = 0; i < self->n_liquids; i++)
	{
		if (own[i] <= 0.0f)
			continue;
		own[i] /= density;
		thick += own[i] * logs[i];
	}
	for (i = 0; i < self->n_liquids; i++)
		for (j = i + 1; j < self->n_liquids; j++)
		{
			const gfloat both = own[i] + own[j];
			const gfloat mine = self->pair[i][j][3] > 0.5f ? own[i] : own[j];
			const gfloat more = self->pair[i][j][3] > 0.5f ? logs[i] - logs[j] : logs[j] - logs[i];

			if (own[i] > 0.0f && own[j] > 0.0f)
				thick += both * _lrg_liquid_blend_extra (self->pair[i][j], mine / both, more);
		}
	for (i = 0; i < self->n_matters; i++)
	{
		const LrgLiquidMatter *m = self->matters[i];

		density += load[4 + i] * (1.0f - density * (1.0f - m->contraction) / m->density);
		if (m->diameter <= 0.0f)
			continue;
		grains += load[4 + i] / m->density;
		packing = m->packing;
	}
	if (grains > 0.0f)
		/* Krieger and Dougherty 1959 */
		thick -= 2.5 * packing * log (MAX (1.0f - grains / packing, 0.02f));
	if (yield > 0.0f)
	{
		/* Casson: roots of viscosity add up */
		const gdouble root = exp (0.5 * thick) + sqrt (yield / (shear + 1e-3f));

		thick = 2.0 * log (root);
	}
	*out_weight = density / self->liquids[0]->density;
	*out_thick = (gfloat) MIN (thick, LIQUID_LOG_HARD);
	*out_tension = tension;
}

static void
mean_layers (guint    first,
             guint    last,
             guint    worker,
             gpointer data)
{
	LiquidMix   *self = data;
	const gfloat pull = self->weight;
	gint         x;
	gint         y;
	gint         z;

	for (z = (gint) first; z < (gint) last; z++)
		for (y = 0; y < self->n[1]; y++)
			for (x = 0; x < self->n[0]; x++)
			{
				const gint    at = node_at (self, x, y, z);
				const gfloat *s = &self->sum[at * MIX_SUM];
				const gfloat *n = &self->count[at * 4];
				CellMean     *m = &self->mean[at];
				gfloat        weight;
				gfloat        thick;
				gfloat        tension;
				guint         k;

				memset (m, 0, sizeof *m);
				if (s[SUM_ALL_ROOM] <= 0.0f)
					continue;
				for (k = 1; k < self->n_phases; k++)
					if (n[k] > n[m->phase])
						m->phase = k;
				m->n = s[SUM_N];
				m->room = s[SUM_ALL_ROOM];
				for (k = 0; k < 7; k++)
					m->load[k] = s[SUM_SHARE + k] / m->n;
				m->heat = s[SUM_HEAT] / m->n;
				m->load[7] = s[SUM_ALL_HEAT] / s[SUM_ALL_ROOM];
				warmth_of (self, m->load, &m->t, &weight);
				m->shear = shear_at (self, x, y, z);
				for (k = 0; k < self->n_liquids; k++)
				{
					m->conductivity += m->load[k] * self->liquids[k]->conductivity;
					m->shine += m->load[k] * self->liquids[k]->emissivity;
				}
				traits_of (self, m->load, 1e6f, &weight, &thick, &tension);
				m->thickness = expf (thick);
				for (k = 0; k < self->n_matters; k++)
					m->sink[k] = _lrg_liquid_grain_speed (self->matters[k], weight * self->liquids[0]->density, m->thickness, m->load[4 + k], pull);
			}
}

/* What each cell gets from its six neighbours, the air and the walls: the same
 * as they give, for both reckon alike. */
static void
trade_layers (guint    first,
              guint    last,
              guint    worker,
              gpointer data)
{
	LiquidMix           *self = data;
	const LiquidMixStep *step = self->step;
	const gint           way[3] = { 1, self->n[0] + 1, (self->n[0] + 1) * (self->n[1] + 1) };
	const gfloat         dt = step->dt;
	const gfloat         dx = self->dx;
	const gfloat         area = dt / (dx * dx);
	gint                 x;
	gint                 y;
	gint                 z;

	for (z = (gint) first; z < (gint) last; z++)
		for (y = 0; y < self->n[1]; y++)
			for (x = 0; x < self->n[0]; x++)
			{
				const gint      c[3] = { x, y, z };
				const gint      at = node_at (self, x, y, z);
				const CellMean *me = &self->mean[at];
				gfloat         *d = &self->change[at * MIX_SUM];
				gint            e;
				guint           k;

				memset (d, 0, sizeof (gfloat) * MIX_SUM);
				if (me->n <= 0.0f)
					continue;
				for (e = 0; e < 6; e++)
				{
					const gint      a = e >> 1;
					const gboolean  up = (e & 1) != 0;
					const gboolean  edge = up ? c[a] + 1 >= self->n[a] : c[a] == 0;
					const gint      j = edge ? at : up ? at + way[a] : at - way[a];
					const CellMean *it = &self->mean[j];
					gboolean        shut = edge || (step->solid[up ? j : at] & (2 << a)) != 0;
					gfloat          stir;
					gfloat          flow;
					gfloat          both;

					/* a thing that stands there now */
					if (!shut && it->n <= 0.0f && step->u[j * 4 + 3] != 0.0f && step->cell[j * 4 + 2] < 0.5f)
						shut = TRUE;
					if (shut || it->n <= 0.0f)
					{
						/* A wall or the air: heat goes half a cell through the
						 * liquid to get there, and what is hot shines. */
						const gfloat to = shut ? self->around.wall_temperature : self->around.air_temperature;
						gfloat       w = shut ? self->around.wall_transfer : self->around.air_transfer;

						if (w <= 0.0f)
							continue;
						if (!shut)
							w += me->shine * STEFAN * (me->t * me->t + to * to) * (me->t + to);
						w = 1.0f / (1.0f / w + 0.5f * dx / MAX (me->conductivity, 1e-3f));
						d[SUM_ALL_HEAT] += MIN (PER_CELL * w * dt / dx, me->room / 7.0f) * (to - me->t);
						continue;
					}
					flow = 2.0f * me->conductivity * it->conductivity / MAX (me->conductivity + it->conductivity, 1e-6f);
					d[SUM_ALL_HEAT] += MIN (PER_CELL * flow * area, MIN (me->room, it->room) / 7.0f) * (it->t - me->t);
					if (me->phase != it->phase)
						continue;
					both = MIN (me->n, it->n);
					stir = GRID / 0.7f * dx * dx * 0.5f * (me->shear + it->shear);
					flow = MIN ((stir + 1e-9f) * area, 1.0f / 7.0f);
					/* a cell evens out at least as fast as it trades, or some
					 * particle would owe more than it has */
					d[SUM_N] += flow * both / me->n;
					for (k = 0; k < self->n_liquids; k++)
						d[SUM_SHARE + k] += flow * both * (it->load[k] - me->load[k]);
					d[SUM_HEAT] += flow * both * (it->heat - me->heat);
					for (k = 0; k < self->n_matters; k++)
					{
						const LrgLiquidMatter *m = self->matters[k];
						const gfloat           thin = 1e-3f / MAX (0.5f * (me->thickness + it->thickness), 1e-3f);
						const gfloat           down = self->weight > 0.0f ? (up ? 1.0f : -1.0f) * step->gravity[a] / self->weight : 0.0f;
						const gfloat           spread = MIN ((stir + m->diffusivity * thin) * area, 1.0f / 7.0f);

						d[SUM_MATTER + k] += spread * both * (it->load[4 + k] - me->load[4 + k]);
						d[SUM_N] += MAX (spread - flow, 0.0f) * both / me->n;
						if (m->diameter > 0.0f && down != 0.0f)
						{
							/* out of the upper of both, into what room the lower
							 * has */
							const gboolean  out = down * me->sink[k] > 0.0f;
							const CellMean *from = out ? me : it;
							const CellMean *into = out ? it : me;
							const gfloat    left = MAX (m->packing * m->density - into->load[4 + k], 0.0f);
							gfloat          q = MIN (fabsf (down * from->sink[k]) * dt / dx, 0.16f) * from->load[4 + k] * from->n;

							q = MIN (q, left * into->n * 0.16f);
							d[SUM_MATTER + k] += out ? -q : q;
							if (out && from->load[4 + k] > 0.0f)
								d[SUM_N] += q / (from->load[4 + k] * from->n);
						}
					}
				}
			}
}

/* Back to the particles: a cell's own even out, and share what it got. */
static void
load_layers (guint    first,
             guint    last,
             guint    worker,
             gpointer data)
{
	LiquidMix           *self = data;
	const LiquidMixStep *step = self->step;
	guint                i;

	for (i = step->layer[first]; i < step->layer[last]; i++)
	{
		const guint     slot = step->order[i];
		gfloat         *q = &step->particles[(gsize) slot * LIQUID_MIX_STRIDE];
		gfloat         *load = &self->load[(gsize) slot * LIQUID_MIX_LOAD];
		gint            c[3];
		const gint      at = cell_of (self, q, c);
		const CellMean *m = &self->mean[at];
		const gfloat   *d = &self->change[at * MIX_SUM];
		gfloat          room = 0.0f;
		gfloat          grown = 0.0f;
		gfloat          was = 0.0f;
		gfloat          even;
		guint           k;

		/* stirring, and diffusion over half a cell */
		even = 1.0f - expf (-step->dt * (0.4f * m->shear + 4e-8f / (self->dx * self->dx)));
		even = CLAMP (MAX (even, d[SUM_N]), 0.0f, 1.0f);
		for (k = 0; k < self->n_liquids; k++)
			was += load[k] * self->room[k];
		if (self->phase_of[(guint) q[3]] == m->phase)
		{
			const gfloat heat = was * load[7];

			for (k = 0; k < 7; k++)
				load[k] = MAX (load[k] + even * (m->load[k] - load[k]) + d[SUM_SHARE + k] / m->n, 0.0f);
			for (k = 0; k < self->n_liquids; k++)
				room += load[k] * self->room[k];
			load[7] = (heat + even * (m->heat - heat) + d[SUM_HEAT] / m->n) / MAX (room, 1.0f);
		}
		for (k = 0; k < self->n_liquids; k++)
			grown += d[SUM_SHARE + k] * self->room[k];
		{
			/* heat evens out by itself too, among all */
			const gfloat all = MAX (m->room + grown, 1.0f);
			const gfloat mean = (m->load[7] * m->room + d[SUM_HEAT]) / all;
			const gfloat warm = 1.0f - expf (-step->dt * (0.4f * m->shear + 40.0f * m->conductivity * m->n / (m->room * self->dx * self->dx)));

			load[7] += warm * (mean - load[7]) + d[SUM_ALL_HEAT] / all;
		}
		traits_of (self, load, m->shear, &q[LIQUID_MIX_WEIGHT], &q[LIQUID_MIX_THICK], &q[LIQUID_MIX_TENSION]);
	}
}

/* How the shares of the phases change around a point, 1/m. */
static void
slope_at (const LiquidMix *self,
          const gfloat    *q,
          gfloat           (*out)[3])
{
	gint   b[3];
	gfloat f[3];
	guint  k;
	guint  p;

	for (k = 0; k < 3; k++)
	{
		const gfloat x = CLAMP ((q[k] - self->origin[k]) / self->dx - 0.5f, 0.0f, (gfloat) self->n[k] - 1.001f);

		b[k] = (gint) x;
		f[k] = x - (gfloat) b[k];
	}
	memset (out, 0, sizeof (gfloat) * 12);
	for (k = 0; k < 8; k++)
	{
		const gint    o[3] = { (gint) (k & 1), (gint) (k >> 1 & 1), (gint) (k >> 2) };
		const gfloat *v = &self->part[node_at (self, b[0] + o[0], b[1] + o[1], b[2] + o[2]) * 4];
		const gfloat  t[3] = { o[0] ? f[0] : 1.0f - f[0], o[1] ? f[1] : 1.0f - f[1], o[2] ? f[2] : 1.0f - f[2] };

		for (p = 0; p < self->n_phases; p++)
		{
			out[p][0] += (o[0] ? v[p] : -v[p]) * t[1] * t[2] / self->dx;
			out[p][1] += (o[1] ? v[p] : -v[p]) * t[0] * t[2] / self->dx;
			out[p][2] += (o[2] ? v[p] : -v[p]) * t[0] * t[1] / self->dx;
		}
	}
}

/* Where a particle goes among those of other phases: up or down as drops do,
 * and to its own. */
static void
part_layers (guint    first,
             guint    last,
             guint    worker,
             gpointer data)
{
	LiquidMix           *self = data;
	const LiquidMixStep *step = self->step;
	const gfloat         most = FASTEST_WAY * self->dx;
	guint                i;

	for (i = step->layer[first]; i < step->layer[last]; i++)
	{
		const guint   slot = step->order[i];
		const gfloat *q = &step->particles[(gsize) slot * LIQUID_MIX_STRIDE];
		gfloat       *out = &self->drift[(gsize) slot * 3];
		const guint   p = self->phase_of[(guint) q[3]];
		gint          c[3];
		const gint    at = cell_of (self, q, c);
		const gfloat *n = &self->count[at * 4];
		const gfloat  all = n[0] + n[1] + n[2] + n[3];
		gfloat        slope[4][3];
		gfloat        far = 0.0f;
		guint         j;
		guint         k;

		out[0] = out[1] = out[2] = 0.0f;
		if (n[p] >= all)
			continue;
		slope_at (self, q, slope);
		for (j = 0; j < self->n_phases; j++)
		{
			const gfloat share = n[j] / all;
			gfloat       way[3];
			gfloat       len;

			if (j == p || share <= 0.0f)
				continue;
			for (k = 0; k < 3; k++)
				way[k] = slope[p][k] - slope[j][k];
			len = sqrtf (way[0] * way[0] + way[1] * way[1] + way[2] * way[2]);
			{
				/* the rarer of the two are the drops */
				const gboolean drops = self->part[at * 4 + p] < self->part[at * 4 + j];
				const gfloat   few = MIN (self->part[at * 4 + p], self->part[at * 4 + j]);
				const gfloat   up = drops ? self->rise[p][j] : -self->rise[j][p];
				const gfloat   v = up * powf (1.0f - few, (drops ? self->power[p][j] : self->power[j][p]) - 1.0f);

				for (k = 0; k < 3; k++)
				{
					if (self->weight > 0.0f)
						out[k] -= share * v * step->gravity[k] / self->weight;
					if (len > 1e-3f / self->dx)
						out[k] += share * self->join[p][j] * way[k] / len;
				}
			}
		}
		for (k = 0; k < 3; k++)
		{
			out[k] *= step->dt;
			far += out[k] * out[k];
		}
		far = sqrtf (far);
		if (far > most)
			for (k = 0; k < 3; k++)
				out[k] *= most / far;
	}
}

void
_lrg_liquid_mix_step (LiquidMix           *self,
                      const LiquidMixStep *step)
{
	const guint layers = (guint) self->n[2];

	self->step = step;
	weigh (self, step->gravity);
	if (self->loaded && self->gifts->len > 0)
		hand_out (self, step);
	_lrg_worker_team_run (step->team, layers + 1, 1, count_layers, self);
	if (self->n_phases > 1)
	{
		_lrg_worker_team_run (step->team, layers, 1, blur_layers, self);
		_lrg_worker_team_run (step->team, layers, 1, part_layers, self);
	}
	if (self->loaded)
	{
		_lrg_worker_team_run (step->team, layers, 1, mean_layers, self);
		_lrg_worker_team_run (step->team, layers, 1, trade_layers, self);
		_lrg_worker_team_run (step->team, layers, 1, load_layers, self);
	}
}

const gfloat *
_lrg_liquid_mix_get_drift (LiquidMix *self)
{
	return self->n_phases > 1 ? self->drift : NULL;
}

const gfloat *
_lrg_liquid_mix_get_tension (LiquidMix *self)
{
	return self->n_phases > 1 ? self->skin : NULL;
}

/* How the surface between two phases is bent at a cell. */
static gfloat
bend_at (const LiquidMix *self,
         const gint      *c,
         guint            p,
         guint            q)
{
	gfloat sum = 0.0f;
	gint   a;
	gint   e;

	for (a = 0; a < 3; a++)
		for (e = -1; e <= 1; e += 2)
		{
			gint   d[3] = { c[0], c[1], c[2] };
			gfloat m[3];
			gfloat len = 0.0f;
			gint   k;

			d[a] = CLAMP (d[a] + e, 0, self->n[a] - 1);
			for (k = 0; k < 3; k++)
			{
				gint          f[3] = { d[0], d[1], d[2] };
				gint          b[3] = { d[0], d[1], d[2] };
				const gfloat *u;
				const gfloat *v;

				f[k] = MIN (f[k] + 1, self->n[k] - 1);
				b[k] = MAX (b[k] - 1, 0);
				u = &self->part[node_at (self, f[0], f[1], f[2]) * 4];
				v = &self->part[node_at (self, b[0], b[1], b[2]) * 4];
				m[k] = (u[p] - u[q]) - (v[p] - v[q]);
				len += m[k] * m[k];
			}
			len = sqrtf (len);
			if (len > 1e-3f)
				sum -= 0.5f * (gfloat) e * m[a] / len;
		}
	return sum / self->dx;
}

static void
pull_layers (guint    first,
             guint    last,
             guint    worker,
             gpointer data)
{
	LiquidMix   *self = data;
	const gint   way[3] = { 1, self->n[0] + 1, (self->n[0] + 1) * (self->n[1] + 1) };
	const gfloat most = 1.0f / self->dx;
	gint         x;
	gint         y;
	gint         z;

	for (z = (gint) first + self->busy[2]; z < MIN ((gint) last + self->busy[2], self->n[2]); z++)
		for (y = self->busy[1]; y < MIN (self->busy[4], self->n[1]); y++)
			for (x = self->busy[0]; x < MIN (self->busy[3], self->n[0]); x++)
			{
				const gint c[3] = { x, y, z };
				const gint at = node_at (self, x, y, z);
				guint      p;
				guint      q;
				gint       a;

				for (a = 0; a < 3; a++)
				{
					const gint    j = at - way[a];
					const gfloat *here = &self->part[at * 4];
					const gfloat *there = &self->part[j * 4];
					gint          d[3] = { x, y, z };

					d[a]--;
					if (c[a] == 0 || (((gint) self->u[at * 4 + 3]) & (9 << a)) != (1 << a))
						continue;
					for (p = 0; p < self->n_phases; p++)
						for (q = p + 1; q < self->n_phases; q++)
						{
							const gfloat jump = 0.5f * ((here[q] + there[q]) * (here[p] - there[p]) - (here[p] + there[p]) * (here[q] - there[q]));
							gfloat       bend;
							gfloat       density;

							if (fabsf (jump) < 1e-3f)
								continue;
							bend = CLAMP (0.5f * (bend_at (self, c, p, q) + bend_at (self, d, p, q)), -most, most);
							density = 0.5f * (self->blend[at * 4 + 1] + self->blend[j * 4 + 1]) * self->liquids[0]->density;
							self->u[at * 4 + a] += self->dt * self->tension[p][q] * bend * jump / (self->dx * density);
						}
				}
			}
}

void
_lrg_liquid_mix_pull (LiquidMix     *self,
                      LrgWorkerTeam *team,
                      const gint    *busy,
                      gfloat        *u,
                      const gfloat  *blend,
                      gfloat         dt)
{
	/* wider cells do not see the curves that matter */
	if (self->n_phases < 2 || self->dx >= 0.02f)
		return;
	self->busy = busy;
	self->u = u;
	self->blend = blend;
	self->dt = dt;
	_lrg_worker_team_run (team, (guint) (busy[5] - busy[2]), 2, pull_layers, self);
}

/* ==========================================================================
 * What it says
 * ========================================================================== */

gboolean
_lrg_liquid_mix_fetch (LiquidMix *self,
                       guint      slots)
{
	return TRUE;
}

void
_lrg_liquid_mix_get_load (LiquidMix *self,
                          guint      slot,
                          gfloat    *out)
{
	const gfloat *load = &self->load[(gsize) slot * LIQUID_MIX_LOAD];
	gfloat        room;

	memcpy (out, load, 7 * sizeof (gfloat));
	warmth_of (self, load, &out[7], &room);
}

gdouble
_lrg_liquid_mix_get_heat (LiquidMix *self,
                          guint      slot)
{
	const gfloat *load = &self->load[(gsize) slot * LIQUID_MIX_LOAD];
	gdouble       room = 0.0;
	guint         i;

	for (i = 0; i < self->n_liquids; i++)
		room += (gdouble) load[i] * self->room[i];
	return room * load[7];
}

void
_lrg_liquid_mix_get_look (LiquidMix    *self,
                          const gfloat *load,
                          gfloat       *out_absorption,
                          gfloat       *out_color)
{
	gfloat all = 0.0f;
	guint  i;
	guint  k;

	for (k = 0; k < 3; k++)
		out_absorption[k] = out_color[k] = 0.0f;
	/* colours count by how much light their matter takes */
	for (i = 0; i < self->n_liquids + self->n_matters; i++)
	{
		const gboolean liquid = i < self->n_liquids;
		const gfloat  *a = liquid ? self->liquids[i]->absorption : self->matters[i - self->n_liquids]->absorption;
		const gfloat  *c = liquid ? self->liquids[i]->color : self->matters[i - self->n_liquids]->color;
		const gfloat   much = liquid ? load[i] : load[4 + i - self->n_liquids];
		const gfloat   w = much * (a[0] + a[1] + a[2]) + (liquid ? 1e-3f * much : 0.0f);

		for (k = 0; k < 3; k++)
		{
			out_absorption[k] += much * a[k];
			out_color[k] += w * c[k];
		}
		all += w;
	}
	for (k = 0; k < 3 && all > 0.0f; k++)
		out_color[k] /= all;
}
