/* lrg-air-smoke.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgAirSmoke: the box, and the solver on the processor.
 *
 * Incompressible flow with the lift of warm air (Boussinesq), on cells whose
 * volumes and open faces are those of the shared grid.  In a step:
 *
 *   velocity goes with the flow (MacCormack, held between its neighbours),
 *   what is smaller than a cell mixes (Smagorinsky 1963),
 *   weight, sources, the wind at the sides, and swirl that the cells lose is
 *   put back (vorticity confinement, Fedkiw 2001),
 *   pressure makes it keep its volume again (multigrid),
 *   warmth and smoke go through the faces: what leaves one cell comes into
 *   the next, limited after van Leer, so none is lost or made.
 *
 * The outer ring of cells belongs to the air outside of the box: pressure 0,
 * and velocity, warmth and smoke from LrgAirFlow.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-air-smoke-private.h"
#include "lrg-air-gas-private.h"
#include "lrg-air-save-private.h"

#define GRAVITY   9.81f
#define SHARE_OUT 0.5f        /* of a cell that may leave it in one go */
#define MOST_GOES 32u
#define MOST_CELLS (1u << 22) /* of a box */
#define MOST_WAIT  4096u      /* puffs that wait for their turn */
#define FIRE_BALLS 40u        /* of SMOKE_SOURCES for a fire */
#define FASTEST    1000.0f    /* m/s that comes out of a source */
#define FAR        1000000    /* cells from the corner of the grid */
#define LATER      3u         /* steps until a new place is taken over */

G_DEFINE_FINAL_TYPE (LrgAirSmoke, lrg_air_smoke, G_TYPE_OBJECT)

enum
{
	PROP_0,
	PROP_SWIRL,
	PROP_MIXING,
	PROP_COOLING,
	PROP_FADING,
	PROP_CYCLES,
	N_PROPS
};

static GParamSpec *properties[N_PROPS];

typedef struct
{
	LrgAirSmoke     *self;
	gfloat           dt;
	const SmokeBall *balls;
	guint            n_balls;
	guint            pass;
	gfloat           slower;      /* 1, or less for heat and smoke */
	gfloat           most[64];
} Job;

static inline gsize
cell_of (const LrgAirSmoke *self,
         gint               x,
         gint               y,
         gint               z)
{
	return (gsize) x + (gsize) self->n[0] * ((gsize) y + (gsize) self->n[1] * (gsize) z);
}

/* ==========================================================================
 * The place
 * ========================================================================== */

/* TRUE for a cell of a box that went by @by cells whose numbers are known: the
 * ring of before was the air outside. */
static inline gboolean
was_in (const LrgAirSmoke *self,
        const gint        *c,
        const gint        *by)
{
	guint k;

	for (k = 0; k < 3; k++)
		if (c[k] + by[k] <= 0 || c[k] + by[k] >= self->n[k] - 1)
			return FALSE;
	return TRUE;
}

/* Reads cells @lo to @hi (exclusive) of the box from the grid; after a move
 * @by only those that were not in it. */
static void
read_place (LrgAirSmoke *self,
            const gint  *lo,
            const gint  *hi,
            const gint  *by)
{
	const LrgAirSides sides = lrg_air_snapshot_get_open_sides (self->snap);
	guint             size[3];
	gint              c[3];
	guint             k;

	lrg_air_snapshot_get_n_cells (self->snap, self->level, size);
	for (c[2] = lo[2]; c[2] < hi[2]; c[2]++)
		for (c[1] = lo[1]; c[1] < hi[1]; c[1]++)
			for (c[0] = lo[0]; c[0] < hi[0]; c[0]++)
			{
				gsize      i = cell_of (self, c[0], c[1], c[2]);
				LrgAirCell cell;
				gboolean   ring = FALSE;
				gint       at[3];

				for (k = 0; k < 3; k++)
				{
					at[k] = c[k] + self->first[k];
					ring = ring || c[k] == 0 || c[k] == self->n[k] - 1;
				}
				if (by != NULL && !ring && was_in (self, c, by))
					continue;
				if (!lrg_air_snapshot_get_cell (self->snap, self->level, at[0], at[1], at[2], &cell))
				{
					/* beyond the grid it goes on where that is open */
					gboolean open = TRUE;

					for (k = 0; k < 3; k++)
					{
						if (at[k] < 0 && !(sides & (LRG_AIR_SIDE_X_MIN << (2u * k))))
							open = FALSE;
						if (at[k] >= (gint) size[k] && !(sides & (LRG_AIR_SIDE_X_MAX << (2u * k))))
							open = FALSE;
					}
					memset (&cell, 0, sizeof cell);
					cell.volume = open ? 1.0f : 0.0f;
					cell.face[0] = cell.face[1] = cell.face[2] = cell.volume;
				}
				self->volume[i] = cell.volume <= 0.05f ? 0.0f : ring ? -1.0f : CLAMP (cell.volume, 0.5f, 2.0f);
				for (k = 0; k < 3; k++)
					self->g[k][i] = c[k] == self->n[k] - 1 || self->volume[i] == 0.0f ? 0.0f : cell.face[k];
			}
}

/* No way into something solid, and none along the ring. */
static void
close_place (LrgAirSmoke *self)
{
	const gsize   stride[3] = { 1u, (gsize) self->n[0], (gsize) self->n[0] * (gsize) self->n[1] };
	guint8       *fixed = g_new0 (guint8, self->total);
	gsize         i;
	guint         k;

	for (i = 0; i < self->total; i++)
	{
		fixed[i] = self->volume[i] <= 0.0f;
		for (k = 0; k < 3; k++)
			if (self->g[k][i] > 0.0f && (self->volume[i + stride[k]] == 0.0f
			                             || (self->volume[i] < 0.0f && self->volume[i + stride[k]] < 0.0f)))
				self->g[k][i] = 0.0f;
	}
	if (self->poisson != NULL)
		_lrg_air_poisson_set_faces (self->poisson, (const gfloat *const *) self->g, 0, fixed);
	g_free (fixed);
	self->place_new = TRUE;
}

/* The volumes and faces go along with a box that moves. */
static void
move_place (LrgAirSmoke *self,
            const gint  *by)
{
	guint k;

	for (k = 0; k < 4; k++)
	{
		gfloat **field = k < 3 ? &self->g[k] : &self->volume;
		gfloat  *out = g_new0 (gfloat, self->total);
		gsize    i = 0;
		gint     c[3];

		for (c[2] = 0; c[2] < self->n[2]; c[2]++)
			for (c[1] = 0; c[1] < self->n[1]; c[1]++)
				for (c[0] = 0; c[0] < self->n[0]; c[0]++, i++)
					if (was_in (self, c, by))
						out[i] = (*field)[cell_of (self, c[0] + by[0], c[1] + by[1], c[2] + by[2])];
		g_free (*field);
		*field = out;
	}
}

/* Takes over what changed in the grid, or @all of it. */
static void
look_at_place (LrgAirSmoke *self,
               gboolean     all)
{
	g_autoptr(LrgAirSnapshot) snap = lrg_air_grid_ref_snapshot (lrg_air_flow_get_grid (self->flow));
	gint                      lo[3] = { 0, 0, 0 };
	gint                      hi[3] = { self->n[0], self->n[1], self->n[2] };
	gfloat                    origin[3];
	gfloat                    min[3];
	gfloat                    max[3];
	guint                     k;

	if (!all && lrg_air_snapshot_get_serial (snap) == self->serial)
		return;
	if (!all)
	{
		gboolean any = lrg_air_snapshot_get_changed_box (snap, self->serial, min, max);

		lrg_air_snapshot_get_origin (snap, origin);
		for (k = 0; k < 3 && any; k++)
		{
			lo[k] = MAX ((gint) floorf ((min[k] - origin[k]) / self->h) - self->first[k] - 1, 0);
			hi[k] = MIN ((gint) ceilf ((max[k] - origin[k]) / self->h) - self->first[k] + 1, self->n[k]);
			any = lo[k] < hi[k];
		}
		if (!any)
			lo[0] = hi[0] = 0;
	}
	self->serial = lrg_air_snapshot_get_serial (snap);
	g_clear_pointer (&self->snap, lrg_air_snapshot_unref);
	self->snap = g_steal_pointer (&snap);
	if (lo[0] >= hi[0])
		return;
	read_place (self, lo, hi, NULL);
	close_place (self);
}

/* ==========================================================================
 * The air outside of the box
 * ========================================================================== */

static void
middle_of (const LrgAirSmoke *self,
           const gint        *c,
           gfloat            *out)
{
	guint k;

	lrg_air_snapshot_get_origin (self->snap, out);
	for (k = 0; k < 3; k++)
		out[k] += self->h * ((gfloat) (c[k] + self->first[k]) + 0.5f);
}

static void
add_patch (LrgAirSmoke        *self,
           gsize               cell,
           const LrgAirSample *air,
           gfloat              weight)
{
	SmokeEdge patch;

	patch.cell = (guint32) cell;
	patch.weight = weight;
	patch.heat = air->temperature - SMOKE_REFERENCE;
	patch.smoke = air->content[LRG_AIR_SOOT];
	memcpy (patch.velocity, air->velocity, sizeof air->velocity);
	patch.velocity[3] = 0.0f;
	g_array_append_val (self->patches, patch);
}

/* Asks the flow about every sixteenth cell of the ring (all with @all), and
 * about the openings between rooms: through them goes what pressure drives. */
static void
look_around (LrgAirSmoke *self,
             LrgAirState *state,
             gboolean     all)
{
	const guint stride = all ? 1u : 16u;
	guint       count = self->turn;
	g_autoptr(GHashTable) led = NULL;
	gint        c[3];
	guint       i;
	guint       k;

	g_array_set_size (self->patches, 0);
	for (c[2] = 0; c[2] < self->n[2]; c[2]++)
		for (c[1] = 0; c[1] < self->n[1]; c[1]++)
		{
			gboolean side = c[2] == 0 || c[2] == self->n[2] - 1 || c[1] == 0 || c[1] == self->n[1] - 1;
			gint     step = side ? 1 : self->n[0] - 1;

			LrgAirSample air;
			gint         had = -2;           /* where @air was */

			for (c[0] = 0; c[0] < self->n[0]; c[0] += step)
			{
				gfloat       at[3];
				gsize        cell = cell_of (self, c[0], c[1], c[2]);

				if (++count % stride != 0 || self->volume[cell] == 0.0f)
					continue;
				middle_of (self, c, at);
				/* for all of them at once every other one will do */
				if (had != c[0] - 1)
				{
					if (!_lrg_air_state_sample (state, at, AIR_NO_MOVER, TRUE, &air))
						continue;
					had = c[0];
				}
				add_patch (self, cell, &air, 0.3f);
			}
		}

	/* What the openings said before does not hold any more.  A cell has one patch:
	 * the graphics card takes them in any order. */
	led = g_hash_table_new (NULL, NULL);
	for (i = 0; i < self->openings->len; i++)
	{
		SmokeEdge none;

		memset (&none, 0, sizeof none);
		none.cell = g_array_index (self->openings, guint32, i);
		if (self->volume[none.cell] <= 0.0f || g_hash_table_contains (led, GUINT_TO_POINTER (none.cell + 1u)))
			continue;
		g_hash_table_insert (led, GUINT_TO_POINTER (none.cell + 1u), GUINT_TO_POINTER (self->patches->len));
		g_array_append_val (self->patches, none);
	}
	g_array_set_size (self->openings, 0);
	for (i = 0; i < lrg_air_snapshot_get_n_openings (self->snap); i++)
	{
		const LrgAirOpening *o = lrg_air_snapshot_get_opening (self->snap, i);
		gfloat               origin[3];
		gint                 lo[3];
		gint                 hi[3];
		gboolean             in = TRUE;
		guint                axis = 0;

		if (fabsf (o->normal[1]) > fabsf (o->normal[axis]))
			axis = 1;
		if (fabsf (o->normal[2]) > fabsf (o->normal[axis]))
			axis = 2;
		lrg_air_snapshot_get_origin (self->snap, origin);
		for (k = 0; k < 3; k++)
		{
			lo[k] = (gint) floorf ((o->min[k] - origin[k]) / self->h + (k == axis ? -0.5f : 0.01f)) - self->first[k];
			hi[k] = (gint) ceilf ((o->max[k] - origin[k]) / self->h + (k == axis ? 0.5f : -0.01f)) - self->first[k];
			lo[k] = MAX (lo[k], 1);
			hi[k] = MIN (hi[k], self->n[k] - 1);
			in = in && lo[k] < hi[k];
		}
		if (!in || self->openings->len > 4000u)
			continue;
		for (c[2] = lo[2]; c[2] < hi[2]; c[2]++)
			for (c[1] = lo[1]; c[1] < hi[1]; c[1]++)
				for (c[0] = lo[0]; c[0] < hi[0]; c[0]++)
				{
					LrgAirSample air;
					gfloat       at[3];
					gsize        cell = cell_of (self, c[0], c[1], c[2]);
					guint32      number = (guint32) cell;
					gpointer     known;
					gfloat       speed;

					if (self->volume[cell] <= 0.0f)
						continue;
					middle_of (self, c, at);
					if (!_lrg_air_state_sample (state, at, AIR_NO_MOVER, TRUE, &air) || air.outside)
						continue;
					speed = air.velocity[axis];
					/* a breath that warmth makes the box finds by itself */
					if (fabsf (speed) < 0.3f)
						continue;
					air.velocity[0] = air.velocity[1] = air.velocity[2] = 0.0f;
					air.velocity[axis] = speed;
					/* led before, or by the opening next to it: the last one says */
					if (g_hash_table_lookup_extended (led, GUINT_TO_POINTER (number + 1u), NULL, &known))
					{
						add_patch (self, cell, &air, 0.15f);
						g_array_index (self->patches, SmokeEdge, GPOINTER_TO_UINT (known)) =
							g_array_index (self->patches, SmokeEdge, self->patches->len - 1u);
						g_array_set_size (self->patches, self->patches->len - 1u);
					}
					else
					{
						g_hash_table_insert (led, GUINT_TO_POINTER (number + 1u), GUINT_TO_POINTER (self->patches->len));
						add_patch (self, cell, &air, 0.15f);
					}
					g_array_append_val (self->openings, number);
				}
	}
}

/* ==========================================================================
 * Steps on the processor
 * ========================================================================== */

static void
run (LrgAirSmoke   *self,
     LrgWorkerFunc  func,
     Job           *job)
{
	_lrg_worker_team_run (self->team, (guint) self->n[2], 1, func, job);
}

/* A component of the velocity (its numbers lie on the faces to the next cell
 * along @k) at @at, in cells from the corner of the box. */
static inline gfloat
sample_face (const LrgAirSmoke *self,
             const gfloat      *field,
             guint              k,
             const gfloat      *at,
             gfloat            *out_lo,
             gfloat            *out_hi)
{
	const gsize sy = (gsize) self->n[0];
	const gsize sz = sy * (gsize) self->n[1];
	gint        c[3];
	gfloat      t[3];
	gfloat      v[8];
	gsize       i;
	guint       j;

	for (j = 0; j < 3; j++)
	{
		gfloat q = at[j] - (j == k ? 1.0f : 0.5f);

		/* whatever @at is, this stays in the box */
		q = q > 0.0f ? MIN (q, (gfloat) (self->n[j] - 1) - 1e-3f) : 0.0f;
		c[j] = (gint) q;
		t[j] = q - (gfloat) c[j];
	}
	i = cell_of (self, c[0], c[1], c[2]);
	v[0] = field[i];
	v[1] = field[i + 1u];
	v[2] = field[i + sy];
	v[3] = field[i + sy + 1u];
	v[4] = field[i + sz];
	v[5] = field[i + sz + 1u];
	v[6] = field[i + sz + sy];
	v[7] = field[i + sz + sy + 1u];
	if (out_lo != NULL)
	{
		*out_lo = *out_hi = v[0];
		for (j = 1; j < 8; j++)
		{
			*out_lo = MIN (*out_lo, v[j]);
			*out_hi = MAX (*out_hi, v[j]);
		}
	}
	v[0] += t[0] * (v[1] - v[0]);
	v[2] += t[0] * (v[3] - v[2]);
	v[4] += t[0] * (v[5] - v[4]);
	v[6] += t[0] * (v[7] - v[6]);
	v[0] += t[1] * (v[2] - v[0]);
	v[4] += t[1] * (v[6] - v[4]);
	return v[0] + t[2] * (v[4] - v[0]);
}

/* The flow at the face of cell @i to the next one along @k. */
static inline void
flow_at_face (const LrgAirSmoke *self,
              gsize              i,
              guint              k,
              gfloat            *out)
{
	const gsize s[3] = { 1u, (gsize) self->n[0], (gsize) self->n[0] * (gsize) self->n[1] };
	guint       a;

	for (a = 0; a < 3; a++)
	{
		const gfloat *u = self->u[a];

		out[a] = a == k ? u[i] : 0.25f * (u[i] + u[i - s[a]] + u[i + s[k]] + u[i + s[k] - s[a]]);
	}
}

/* Where the air at @at, which goes with @v, was @cells ago (dt / h), by the
 * middle of the way. */
static inline void
follow (const LrgAirSmoke *self,
        const gfloat      *at,
        const gfloat      *v,
        gfloat             cells,
        gfloat            *out)
{
	gfloat half[3];
	guint  k;

	for (k = 0; k < 3; k++)
		half[k] = at[k] - 0.5f * cells * v[k];
	for (k = 0; k < 3; k++)
		out[k] = at[k] - cells * sample_face (self, self->u[k], k, half, NULL, NULL);
}

/* Pass 0: u to w along the flow.  Pass 1: back again, and half of the
 * difference taken off, held between the numbers it came from: w to x. */
static void
carry_rows (guint    first,
            guint    last,
            guint    worker,
            gpointer data)
{
	Job         *job = data;
	LrgAirSmoke *self = job->self;
	const gfloat cells = job->dt / self->h;
	gint         c[3];
	guint        k;

	for (c[2] = (gint) first; c[2] < (gint) last; c[2]++)
		for (c[1] = 0; c[1] < self->n[1]; c[1]++)
			for (c[0] = 0; c[0] < self->n[0]; c[0]++)
			{
				gsize i = cell_of (self, c[0], c[1], c[2]);

				for (k = 0; k < 3; k++)
				{
					gfloat at[3] = { (gfloat) c[0] + 0.5f, (gfloat) c[1] + 0.5f, (gfloat) c[2] + 0.5f };
					gfloat from[3];
					gfloat v[3];
					gfloat lo;
					gfloat hi;

					if (self->g[k][i] <= 0.0f)
					{
						/* along the ring it stays what the outside said, and in
						 * walls what it is beside them */
						(job->pass == 0 ? self->w : self->x)[k][i] = self->u[k][i];
						continue;
					}
					at[k] += 0.5f;
					flow_at_face (self, i, k, v);
					follow (self, at, v, cells, from);
					if (job->pass == 0)
						self->w[k][i] = sample_face (self, self->u[k], k, from, NULL, NULL);
					else
					{
						gfloat to[3];
						gfloat back;

						follow (self, at, v, -cells, to);
						back = sample_face (self, self->w[k], k, to, NULL, NULL);
						(void) sample_face (self, self->u[k], k, from, &lo, &hi);
						back = self->w[k][i] + 0.5f * (self->u[k][i] - back);
						self->x[k][i] = CLAMP (back, lo, hi);
					}
				}
			}
}

/* The curl at the middle of each cell into w. */
static void
curl_rows (guint    first,
           guint    last,
           guint    worker,
           gpointer data)
{
	Job         *job = data;
	LrgAirSmoke *self = job->self;
	const gsize  s[3] = { 1u, (gsize) self->n[0], (gsize) self->n[0] * (gsize) self->n[1] };
	const gfloat scale = 0.25f / self->h;
	gint         c[3];
	guint        k;

	for (c[2] = (gint) first; c[2] < (gint) last; c[2]++)
		for (c[1] = 0; c[1] < self->n[1]; c[1]++)
			for (c[0] = 0; c[0] < self->n[0]; c[0]++)
			{
				gsize i = cell_of (self, c[0], c[1], c[2]);

				for (k = 0; k < 3; k++)
				{
					const guint   a = (k + 1u) % 3u;
					const guint   b = (k + 2u) % 3u;
					const gfloat *ua = self->x[a];
					const gfloat *ub = self->x[b];

					self->w[k][i] = self->volume[i] <= 0.0f ? 0.0f
					                : scale * ((ub[i + s[a]] + ub[i + s[a] - s[b]] - ub[i - s[a]] - ub[i - s[a] - s[b]])
					                           - (ua[i + s[b]] + ua[i + s[b] - s[a]] - ua[i - s[b]] - ua[i - s[b] - s[a]]));
				}
			}
}

static inline gfloat
size_of_curl (const LrgAirSmoke *self,
              gsize              i)
{
	return sqrtf (self->w[0][i] * self->w[0][i] + self->w[1][i] * self->w[1][i] + self->w[2][i] * self->w[2][i]);
}

/* What puts swirl back at the middle of cell @i. */
static inline void
push_of_curl (const LrgAirSmoke *self,
              gsize              i,
              gfloat            *out)
{
	const gsize s[3] = { 1u, (gsize) self->n[0], (gsize) self->n[0] * (gsize) self->n[1] };
	gfloat      n[3];
	gfloat      length = 1e-6f;
	guint       k;

	out[0] = out[1] = out[2] = 0.0f;
	if (self->volume[i] <= 0.0f)
		return;
	for (k = 0; k < 3; k++)
	{
		n[k] = size_of_curl (self, i + s[k]) - size_of_curl (self, i - s[k]);
		length += n[k] * n[k];
	}
	length = self->swirl * self->h / sqrtf (length);
	out[0] = length * (n[1] * self->w[2][i] - n[2] * self->w[1][i]);
	out[1] = length * (n[2] * self->w[0][i] - n[0] * self->w[2][i]);
	out[2] = length * (n[0] * self->w[1][i] - n[1] * self->w[0][i]);
}

/* How far cell middle @at is in a ball: 1 in the middle, 0 at its edge. */
static inline gfloat
in_ball (const SmokeBall *ball,
         gfloat           x,
         gfloat           y,
         gfloat           z)
{
	gfloat d[3] = { x - ball->center[0], y - ball->center[1], z - ball->center[2] };
	gfloat r = (d[0] * d[0] + d[1] * d[1] + d[2] * d[2]) / (ball->radius * ball->radius);

	return r < 1.0f ? (1.0f - r) * (1.0f - r) : 0.0f;
}

/* Heat and smoke of sources, and those of the air outside into the ring. */
static void
emit_rows (guint    first,
           guint    last,
           guint    worker,
           gpointer data)
{
	Job         *job = data;
	LrgAirSmoke *self = job->self;
	gint         c[3];
	guint        b;

	for (c[2] = (gint) first; c[2] < (gint) last; c[2]++)
		for (c[1] = 0; c[1] < self->n[1]; c[1]++)
			for (c[0] = 0; c[0] < self->n[0]; c[0]++)
			{
				gsize i = cell_of (self, c[0], c[1], c[2]);

				if (self->volume[i] < 0.0f)
				{
					self->heat[i] = self->edge[i].heat;
					self->smoke[i] = self->edge[i].smoke;
				}
				if (self->volume[i] <= 0.0f)
					continue;
				for (b = 0; b < job->n_balls; b++)
				{
					gfloat in = in_ball (&job->balls[b], (gfloat) c[0] + 0.5f, (gfloat) c[1] + 0.5f, (gfloat) c[2] + 0.5f);

					self->heat[i] = MIN (self->heat[i] + in * job->balls[b].heat, SMOKE_HOTTEST);
					self->smoke[i] += in * job->balls[b].smoke;
				}
			}
}

/* How much of the velocity @there that the air outside has goes into @v, the
 * velocity through the side of the box; @in is 1 or -1, the way into it.  Air
 * that comes in has the total pressure of that outside: with p = 0 alone what
 * comes in faster would bring its speed for nothing, and that without end.
 *   du / dt = (U^2 - u^2) / (2 h),
 * and in one step no further than to 0 */
static inline gfloat
from_outside (gfloat weight,
              gfloat v,
              gfloat there,
              gfloat in,
              gfloat cells)
{
	gfloat pull = 0.5f * cells * (v * v - there * there);

	if (v * in <= 0.0f || weight <= 0.0f || pull <= 0.0f)
		return weight;
	return MAX (weight, MIN (pull, fabsf (v)) / MAX (fabsf (v - there), 1e-3f));
}

/* x to u with everything that pushes. */
static void
push_rows (guint    first,
           guint    last,
           guint    worker,
           gpointer data)
{
	Job         *job = data;
	LrgAirSmoke *self = job->self;
	const gsize  s[3] = { 1u, (gsize) self->n[0], (gsize) self->n[0] * (gsize) self->n[1] };
	gint         c[3];
	guint        k;
	guint        b;

	for (c[2] = (gint) first; c[2] < (gint) last; c[2]++)
		for (c[1] = 0; c[1] < self->n[1]; c[1]++)
			for (c[0] = 0; c[0] < self->n[0]; c[0]++)
			{
				gsize  i = cell_of (self, c[0], c[1], c[2]);
				gfloat here[3] = { 0.0f, 0.0f, 0.0f };

				if (self->swirl > 0.0f)
					push_of_curl (self, i, here);
				for (k = 0; k < 3; k++)
				{
					gfloat v = self->x[k][i];
					gsize  j = i + s[k];

					if (self->volume[i] < 0.0f && self->g[k][i] <= 0.0f)
					{
						v += self->edge[i].weight * (self->edge[i].velocity[k] - v);
						self->u[k][i] = v;
						continue;
					}
					if (self->g[k][i] <= 0.0f)
					{
						self->u[k][i] = 0.0f;
						continue;
					}
					if (self->mixing > 0.0f)
					{
						/* eddies smaller than a cell drag at each other:
						 * (C h)^2 |S|, with the curl for the strain */
						gfloat sum = -6.0f * v;
						guint  a;

						for (a = 0; a < 3; a++)
							sum += self->x[k][i - (c[a] > 0 ? s[a] : 0u)] + self->x[k][i + (c[a] < self->n[a] - 1 ? s[a] : 0u)];
						v += MIN (job->dt * self->mixing * self->mixing * 0.5f * (size_of_curl (self, i) + size_of_curl (self, j)), 0.15f)
						     * sum;
					}
					if (self->swirl > 0.0f)
					{
						gfloat there[3];

						push_of_curl (self, j, there);
						v += job->dt * 0.5f * (here[k] + there[k]);
					}
					if (k == 1)
					{
						/* a kilogram of soot in a cubic metre weighs as much
						 * as air that is 250 K colder */
						gfloat warm = 0.5f * (self->heat[i] + self->heat[j]);
						gfloat soot = 0.5f * (self->smoke[i] + self->smoke[j]);

						v += job->dt * GRAVITY * (warm / MAX (SMOKE_REFERENCE + warm, 50.0f) - soot / 1.2f);
					}
					for (b = 0; b < job->n_balls; b++)
						if (job->balls[b].blend > 0.0f)
						{
							gfloat at[3] = { (gfloat) c[0] + 0.5f, (gfloat) c[1] + 0.5f, (gfloat) c[2] + 0.5f };

							at[k] += 0.5f;
							v += job->balls[b].blend * MIN (4.0f * in_ball (&job->balls[b], at[0], at[1], at[2]), 1.0f)
							     * (job->balls[b].velocity[k] - v);
						}
					{
						const SmokeEdge *e = &self->edge[i];
						gfloat           part = self->volume[i] < 0.0f
						                        ? from_outside (e->weight, v, e->velocity[k], 1.0f, job->dt / self->h) : e->weight;

						v += part * (e->velocity[k] - v);
					}
					if (self->volume[j] < 0.0f)
						v += from_outside (self->edge[j].weight, v, self->edge[j].velocity[k], -1.0f, job->dt / self->h)
						     * (self->edge[j].velocity[k] - v);
					self->u[k][i] = v;
				}
			}
}

static void
outflow_rows (guint    first,
              guint    last,
              guint    worker,
              gpointer data)
{
	Job         *job = data;
	LrgAirSmoke *self = job->self;
	const gsize  s[3] = { 1u, (gsize) self->n[0], (gsize) self->n[0] * (gsize) self->n[1] };
	gint         c[3];
	guint        k;

	for (c[2] = (gint) first; c[2] < (gint) last; c[2]++)
		for (c[1] = 0; c[1] < self->n[1]; c[1]++)
			for (c[0] = 0; c[0] < self->n[0]; c[0]++)
			{
				gsize  i = cell_of (self, c[0], c[1], c[2]);
				gfloat sum = 0.0f;

				for (k = 0; k < 3; k++)
				{
					sum += self->g[k][i] * self->u[k][i];
					if (c[k] > 0)
						sum -= self->g[k][i - s[k]] * self->u[k][i - s[k]];
				}
				for (k = 0; k < job->n_balls; k++)
					if (job->balls[k].swells != 0.0f)
						sum -= self->volume[i] * self->h * job->balls[k].swells * in_ball (&job->balls[k], (gfloat) c[0] + 0.5f, (gfloat) c[1] + 0.5f, (gfloat) c[2] + 0.5f);
				self->rhs[i] = self->volume[i] > 0.0f ? sum : 0.0f;
			}
}

/* What the pressure does to the velocity; and how fast air leaves a cell. */
static void
correct_rows (guint    first,
              guint    last,
              guint    worker,
              gpointer data)
{
	Job         *job = data;
	LrgAirSmoke *self = job->self;
	const gsize  s[3] = { 1u, (gsize) self->n[0], (gsize) self->n[0] * (gsize) self->n[1] };
	gint         c[3];
	guint        k;

	for (c[2] = (gint) first; c[2] < (gint) last; c[2]++)
		for (c[1] = 0; c[1] < self->n[1]; c[1]++)
			for (c[0] = 0; c[0] < self->n[0]; c[0]++)
			{
				gsize i = cell_of (self, c[0], c[1], c[2]);

				for (k = 0; k < 3; k++)
					if (self->g[k][i] > 0.0f)
						self->u[k][i] += self->pressure[i + s[k]] - self->pressure[i];
			}
}

/* Air slides along walls: their layer of slow air is far thinner than a cell.
 * So what is read inside of a wall is the velocity beside it. */
static void
extend_rows (guint    first,
             guint    last,
             guint    worker,
             gpointer data)
{
	Job         *job = data;
	LrgAirSmoke *self = job->self;
	const gsize  s[3] = { 1u, (gsize) self->n[0], (gsize) self->n[0] * (gsize) self->n[1] };
	gint         c[3];
	guint        k;
	guint        j;

	for (c[2] = (gint) first; c[2] < (gint) last; c[2]++)
		for (c[1] = 0; c[1] < self->n[1]; c[1]++)
			for (c[0] = 0; c[0] < self->n[0]; c[0]++)
			{
				gsize i = cell_of (self, c[0], c[1], c[2]);

				if (self->volume[i] != 0.0f)
					continue;
				for (k = 0; k < 3; k++)
				{
					gfloat sum = 0.0f;
					gfloat all = 0.0f;

					if (c[k] == self->n[k] - 1 || self->volume[i + s[k]] != 0.0f)
						continue;
					for (j = 1; j < 3; j++)
					{
						const guint a = (k + j) % 3u;

						if (c[a] > 0 && self->g[k][i - s[a]] > 0.0f)
						{
							sum += self->u[k][i - s[a]];
							all += 1.0f;
						}
						if (c[a] < self->n[a] - 1 && self->g[k][i + s[a]] > 0.0f)
						{
							sum += self->u[k][i + s[a]];
							all += 1.0f;
						}
					}
					self->u[k][i] = all > 0.0f ? sum / all : 0.0f;
				}
			}
}

static void
fastest_rows (guint    first,
              guint    last,
              guint    worker,
              gpointer data)
{
	Job         *job = data;
	LrgAirSmoke *self = job->self;
	const gsize  s[3] = { 1u, (gsize) self->n[0], (gsize) self->n[0] * (gsize) self->n[1] };
	gint         c[3];
	guint        k;

	for (c[2] = (gint) first; c[2] < (gint) last; c[2]++)
		for (c[1] = 0; c[1] < self->n[1]; c[1]++)
			for (c[0] = 0; c[0] < self->n[0]; c[0]++)
			{
				gsize  i = cell_of (self, c[0], c[1], c[2]);
				gfloat out = 0.0f;

				if (self->volume[i] <= 0.0f)
					continue;
				for (k = 0; k < 3; k++)
					out += MAX (self->g[k][i] * self->u[k][i], 0.0f) + MAX (-self->g[k][i - s[k]] * self->u[k][i - s[k]], 0.0f);
				job->most[worker] = MAX (job->most[worker], out / self->volume[i]);
			}
}

/* What goes through the face from cell @i to the next along a stride @s, in
 * units of a full cell. */
static inline gfloat
through (const LrgAirSmoke *self,
         const gfloat      *field,
         const gfloat      *g,
         const gfloat      *u,
         gsize              i,
         gsize              s,
         gboolean           has_before,
         gboolean           has_after,
         gfloat             cells,
         gfloat             mix)
{
	gfloat c = u[i] * cells;
	gfloat ahead;
	gfloat behind;
	gfloat value;

	if (g[i] <= 0.0f)
		return 0.0f;
	ahead = field[i + s] - field[i];
	if (c >= 0.0f)
	{
		value = field[i];
		behind = has_before && g[i - s] > 0.0f ? field[i] - field[i - s] : 0.0f;
		if (ahead * behind > 0.0f)
			value += (1.0f - c) * ahead * behind / (ahead + behind);
	}
	else
	{
		value = field[i + s];
		behind = has_after && g[i + s] > 0.0f ? field[i + 2u * s] - field[i + s] : 0.0f;
		if (ahead * behind > 0.0f)
			value -= (1.0f + c) * ahead * behind / (ahead + behind);
	}
	return g[i] * (c * value - mix * ahead);
}

/* No more than a tenth of the smaller of two cells; the ring has -1. */
static inline gfloat
room_to_mix (const LrgAirSmoke *self,
             gsize              a,
             gsize              b)
{
	return 0.1f * MIN (MIN (fabsf (self->volume[a]), fabsf (self->volume[b])), 1.0f);
}

static void
pass_rows (guint    first,
           guint    last,
           guint    worker,
           gpointer data)
{
	Job         *job = data;
	LrgAirSmoke *self = job->self;
	const gsize  s[3] = { 1u, (gsize) self->n[0], (gsize) self->n[0] * (gsize) self->n[1] };
	const gfloat cells = job->slower * job->dt / self->h;
	const gfloat keep = expf (-self->fading * job->dt);
	const gfloat cool = 1.0f - expf (-self->cooling * job->dt);
	gint         c[3];
	guint        k;

	for (c[2] = (gint) first; c[2] < (gint) last; c[2]++)
		for (c[1] = 0; c[1] < self->n[1]; c[1]++)
			for (c[0] = 0; c[0] < self->n[0]; c[0]++)
			{
				gsize  i = cell_of (self, c[0], c[1], c[2]);
				gfloat heat = 0.0f;
				gfloat smoke = 0.0f;

				if (self->volume[i] <= 0.0f)
				{
					self->heat2[i] = self->heat[i];
					self->smoke2[i] = self->smoke[i];
					continue;
				}
				/* every cell with volume is one in from the sides */
				for (k = 0; k < 3; k++)
				{
					const gboolean before = c[k] > 1;
					const gboolean after = c[k] + 2 < self->n[k];
					/* warmth and smoke mix twice as fast as velocity does */
					const gfloat   eddies = job->dt * self->mixing * self->mixing * size_of_curl (self, i);
					const gfloat   low = MIN (eddies + job->dt * self->mixing * self->mixing * size_of_curl (self, i - s[k]), room_to_mix (self, i, i - s[k]));
					/* Rounds of the pressure leave a little that flows in and not
					 * out again.  Smoke that comes with it stays, but warmth is
					 * counted from the reference: that of the cell has to go, or
					 * even air would get colder or hotter where flows meet. */
					const gfloat   net = cells * (self->g[k][i - s[k]] * self->u[k][i - s[k]] - self->g[k][i] * self->u[k][i]);
					const gfloat   high = MIN (eddies + job->dt * self->mixing * self->mixing * size_of_curl (self, i + s[k]), room_to_mix (self, i, i + s[k]));

					heat += through (self, self->heat, self->g[k], self->u[k], i - s[k], s[k], before, TRUE, cells, low)
					        - through (self, self->heat, self->g[k], self->u[k], i, s[k], TRUE, after, cells, high)
					        - net * self->heat[i];
					smoke += through (self, self->smoke, self->g[k], self->u[k], i - s[k], s[k], before, TRUE, cells, low)
					         - through (self, self->smoke, self->g[k], self->u[k], i, s[k], TRUE, after, cells, high);
				}
				heat = self->heat[i] + heat / self->volume[i];
				/* hot smoke shines its heat away */
				if (heat > 0.0f)
					heat -= cool * heat * MIN (heat / 400.0f, 1.0f);
				self->heat2[i] = heat;
				self->smoke2[i] = MAX ((self->smoke[i] + smoke / self->volume[i]) * keep, 0.0f);
			}
}

static void
swap_pointers (gfloat **a,
               gfloat **b)
{
	gfloat *t = *a;

	*a = *b;
	*b = t;
}

static void
step_on_processor (LrgAirSmoke     *self,
                   gfloat           dt,
                   const SmokeBall *balls,
                   guint            n_balls)
{
	Job   job;
	guint goes;
	guint i;

	memset (&job, 0, sizeof job);
	job.self = self;
	job.dt = dt;
	job.balls = balls;
	job.n_balls = n_balls;
	for (i = 0; i < self->patches->len; i++)
	{
		const SmokeEdge *patch = &g_array_index (self->patches, SmokeEdge, i);

		self->edge[patch->cell] = *patch;
	}
	run (self, emit_rows, &job);
	run (self, carry_rows, &job);
	job.pass = 1;
	run (self, carry_rows, &job);
	run (self, curl_rows, &job);
	run (self, push_rows, &job);
	run (self, outflow_rows, &job);
	(void) _lrg_air_poisson_solve (self->poisson, self->rhs, self->pressure, 1e-3, 30, NULL);
	run (self, correct_rows, &job);
	run (self, extend_rows, &job);
	run (self, fastest_rows, &job);
	self->fastest = 0.0f;
	for (i = 0; i < 64; i++)
		self->fastest = MAX (self->fastest, job.most[i]);
	goes = CLAMP ((guint) ceilf (self->fastest * dt / self->h / SHARE_OUT), 1u, MOST_GOES);
	job.dt = dt / (gfloat) goes;
	/* too fast even for that: heat and smoke go slower than the air, all by the
	 * same share, so that nothing piles up and no cell gives more than it has */
	job.slower = MIN (1.0f, SHARE_OUT / MAX (self->fastest * job.dt / self->h, 1e-6f));
	for (i = 0; i < goes; i++)
	{
		run (self, pass_rows, &job);
		swap_pointers (&self->heat, &self->heat2);
		swap_pointers (&self->smoke, &self->smoke2);
	}
}

/* ==========================================================================
 * LrgAirSmoke
 * ========================================================================== */

/* The air as LrgAirFlow has it, 5 numbers a cell (velocity, heat, smoke), in
 * the cells that are not known from before a move by @by (NULL: in all).  In
 * walls it is as warm as in the mean: that is what a hole begins with when one
 * breaks. */
static gfloat *
air_around (LrgAirSmoke *self,
            LrgAirState *state,
            const gint  *by)
{
	gfloat *out = g_new0 (gfloat, 5u * self->total);
	gdouble warm = 0.0;
	gsize   open = 0;
	gsize   i;
	gint    c[3];
	gint    d[3];
	guint   k;

	/* rooms are even inside: a look for each 2 x 2 x 2 will do */
	for (c[2] = 0; c[2] < self->n[2]; c[2] += 2)
		for (c[1] = 0; c[1] < self->n[1]; c[1] += 2)
			for (c[0] = 0; c[0] < self->n[0]; c[0] += 2)
			{
				LrgAirSample air;
				gboolean     known = FALSE;

				/* n is a multiple of 8 */
				for (i = 0; i < 8; i++)
				{
					gsize  cell;
					gfloat at[3];

					for (k = 0; k < 3; k++)
						d[k] = c[k] + (gint) (i >> k & 1u);
					cell = cell_of (self, d[0], d[1], d[2]);
					if (self->volume[cell] == 0.0f || (by != NULL && was_in (self, d, by)))
						continue;
					if (!known)
					{
						middle_of (self, d, at);
						known = _lrg_air_state_sample (state, at, AIR_NO_MOVER, TRUE, &air);
					}
					if (!known)
						continue;
					for (k = 0; k < 3; k++)
						out[5u * cell + k] = self->g[k][cell] > 0.0f ? air.velocity[k] : 0.0f;
					out[5u * cell + 3u] = air.temperature - SMOKE_REFERENCE;
					out[5u * cell + 4u] = air.content[LRG_AIR_SOOT];
					warm += out[5u * cell + 3u];
					open++;
				}
			}
	for (i = 0; open > 0 && i < self->total; i++)
		if (self->volume[i] == 0.0f)
			out[5u * i + 3u] = (gfloat) (warm / (gdouble) open);
	return out;
}

static void
tell_flow (LrgAirSmoke *self,
           gboolean     now)
{
	AirDetail *detail = g_atomic_rc_box_new0 (AirDetail);
	gfloat     origin[3];
	guint      k;
	gsize      i;

	lrg_air_snapshot_get_origin (self->snap, origin);
	for (k = 0; k < 3; k++)
	{
		detail->origin[k] = origin[k] + self->h * (gfloat) self->first[k];
		detail->n[k] = self->n[k];
	}
	detail->h = self->h;
	detail->data = g_new (gfloat, 5u * self->total);
	if (self->backend == LRG_AIR_BACKEND_GPU)
		_lrg_air_smoke_gpu_read (self, now, detail->data);
	else
	{
		const gsize s[3] = { 1u, (gsize) self->n[0], (gsize) self->n[0] * (gsize) self->n[1] };
		gint        c[3];

		for (i = 0, c[2] = 0; c[2] < self->n[2]; c[2]++)
			for (c[1] = 0; c[1] < self->n[1]; c[1]++)
				for (c[0] = 0; c[0] < self->n[0]; c[0]++, i++)
				{
					for (k = 0; k < 3; k++)
						detail->data[5u * i + k] = c[k] > 0 ? 0.5f * (self->u[k][i] + self->u[k][i - s[k]]) : self->u[k][i];
					detail->data[5u * i + 3u] = self->heat[i];
					detail->data[5u * i + 4u] = self->smoke[i];
				}
	}
	for (i = 0; i < self->total; i++)
		detail->data[5u * i + 3u] = self->volume[i] != 0.0f ? detail->data[5u * i + 3u] + SMOKE_REFERENCE : 0.0f;
	_lrg_air_flow_set_detail (self->flow, self, detail);
}

/* Moves the numbers of a field by @by cells.  Those that were not in the box
 * come from number @which of @fresh, 5 a cell; without it they are 0. */
static void
move_field (const LrgAirSmoke *self,
            gfloat           **field,
            const gint        *by,
            const gfloat      *fresh,
            guint              which)
{
	gfloat *out = g_new0 (gfloat, self->total);
	gsize   i = 0;
	gint    c[3];

	for (c[2] = 0; c[2] < self->n[2]; c[2]++)
		for (c[1] = 0; c[1] < self->n[1]; c[1]++)
			for (c[0] = 0; c[0] < self->n[0]; c[0]++, i++)
			{
				if (was_in (self, c, by))
					out[i] = (*field)[cell_of (self, c[0] + by[0], c[1] + by[1], c[2] + by[2])];
				else if (fresh != NULL)
					out[i] = fresh[5u * i + which];
				if (which < 3u && self->g[which][i] <= 0.0f)
					out[i] = 0.0f;
			}
	g_free (*field);
	*field = out;
}

/* The new place of a box, @first and all that is read from the grid and the
 * flow.  @there is no object: a copy of the numbers of the box with a place, a
 * snapshot and patches of its own, which is what looking at a place needs. */
struct _SmokeMove
{
	LrgAirSmoke  there;
	LrgAirState *state;
	gint         by[3];
	gfloat      *fresh;
	gfloat      *prepared;            /* for the graphics card */
	guint        age;                 /* steps */
	GThread     *thread;
};

static gpointer
look_there (gpointer data)
{
	SmokeMove   *move = data;
	LrgAirSmoke *there = &move->there;

	move_place (there, move->by);
	{
		const gint lo[3] = { 0, 0, 0 };

		read_place (there, lo, there->n, move->by);
	}
	close_place (there);
	move->fresh = air_around (there, move->state, move->by);
	look_around (there, move->state, TRUE);
	if (there->backend == LRG_AIR_BACKEND_GPU)
		move->prepared = _lrg_air_smoke_gpu_prepare_place (there);
	return NULL;
}

static void
begin_move (LrgAirSmoke *self,
            LrgAirState *state,
            gboolean     alone)
{
	SmokeMove   *move = g_new0 (SmokeMove, 1);
	LrgAirSmoke *there = &move->there;
	guint        k;

	there->n[0] = self->n[0];
	there->n[1] = self->n[1];
	there->n[2] = self->n[2];
	there->total = self->total;
	there->h = self->h;
	there->level = self->level;
	there->backend = self->backend;
	there->gpu = self->gpu;
	there->snap = lrg_air_grid_ref_snapshot (lrg_air_flow_get_grid (self->flow));
	there->serial = lrg_air_snapshot_get_serial (there->snap);
	there->patches = g_array_new (FALSE, FALSE, sizeof (SmokeEdge));
	there->openings = g_array_new (FALSE, FALSE, sizeof (guint32));
	for (k = 0; k < 3; k++)
	{
		move->by[k] = self->shift[k];
		there->first[k] = self->first[k] + self->shift[k];
		self->shift[k] = 0;
		there->g[k] = g_memdup2 (self->g[k], self->total * sizeof (gfloat));
	}
	there->volume = g_memdup2 (self->volume, self->total * sizeof (gfloat));
	move->state = lrg_air_state_ref (state);
	if (alone)
		move->thread = g_thread_try_new ("lrg-smoke", look_there, move, NULL);
	if (move->thread == NULL)
		(void) look_there (move);
	self->moving = move;
}

static void
end_move (SmokeMove *move)
{
	guint k;

	if (move->thread != NULL)
		(void) g_thread_join (move->thread);
	for (k = 0; k < 3; k++)
		g_free (move->there.g[k]);
	g_free (move->there.volume);
	g_clear_pointer (&move->there.snap, lrg_air_snapshot_unref);
	g_array_unref (move->there.patches);
	g_array_unref (move->there.openings);
	lrg_air_state_unref (move->state);
	g_free (move->fresh);
	g_free (move->prepared);
	g_free (move);
}

#define SWAP(type, a, b) G_STMT_START { type swap_ = (a); (a) = (b); (b) = swap_; } G_STMT_END

/* The box is there now, with what was in it. */
static void
take_move (LrgAirSmoke *self)
{
	SmokeMove   *move = g_steal_pointer (&self->moving);
	LrgAirSmoke *there = &move->there;
	guint        k;

	if (move->thread != NULL)
		(void) g_thread_join (g_steal_pointer (&move->thread));
	for (k = 0; k < 3; k++)
	{
		self->first[k] = there->first[k];
		SWAP (gfloat *, self->g[k], there->g[k]);
	}
	SWAP (gfloat *, self->volume, there->volume);
	SWAP (LrgAirSnapshot *, self->snap, there->snap);
	SWAP (GArray *, self->patches, there->patches);
	SWAP (GArray *, self->openings, there->openings);
	/* a change since then is read by the next look */
	self->serial = there->serial;
	memset (self->edge, 0, self->total * sizeof *self->edge);
	if (self->backend == LRG_AIR_BACKEND_GPU)
		_lrg_air_smoke_gpu_move (self, move->by, move->fresh, move->prepared);
	else
	{
		close_place (self);
		for (k = 0; k < 3; k++)
			move_field (self, &self->u[k], move->by, move->fresh, k);
		move_field (self, &self->heat, move->by, move->fresh, 3);
		move_field (self, &self->smoke, move->by, move->fresh, 4);
		move_field (self, &self->pressure, move->by, NULL, 5);
	}
	end_move (move);
	if (self->has_wish)
	{
		self->has_wish = FALSE;
		lrg_air_smoke_set_center (self, self->wish);
	}
}

/* TRUE when it moved, and patches for all of the new ring are there. */
static gboolean
move_box (LrgAirSmoke *self,
          LrgAirState *state)
{
	if (self->moving == NULL)
	{
		if (self->shift[0] == 0 && self->shift[1] == 0 && self->shift[2] == 0)
			return FALSE;
		begin_move (self, state, self->live);
		if (self->live)
			return FALSE;
	}
	else if (++self->moving->age < LATER)
		return FALSE;
	take_move (self);
	return TRUE;
}

void
_lrg_air_smoke_set_live (LrgAirSmoke *self,
                         gboolean     live)
{
	self->live = live;
}

void
_lrg_air_smoke_set_offline (LrgAirSmoke *self,
                            gboolean     offline)
{
	self->offline = offline;
}

static gboolean
are_numbers (const gfloat *v)
{
	return isfinite (v[0]) && isfinite (v[1]) && isfinite (v[2]);
}

static gint
cell_at (gfloat at,
         gfloat origin,
         gfloat h)
{
	return (gint) CLAMP (floorf ((at - origin) / h), (gfloat) -FAR, (gfloat) FAR);
}

void
lrg_air_smoke_set_center (LrgAirSmoke  *self,
                          const gfloat *center)
{
	gfloat origin[3];
	guint  k;

	g_return_if_fail (LRG_IS_AIR_SMOKE (self) && center != NULL);

	g_return_if_fail (are_numbers (center));

	if (self->moving != NULL)
	{
		self->has_wish = TRUE;
		memcpy (self->wish, center, sizeof self->wish);
		return;
	}
	lrg_air_snapshot_get_origin (self->snap, origin);
	for (k = 0; k < 3; k++)
	{
		gint at = cell_at (center[k], origin[k], self->h) - self->n[k] / 2 - self->first[k];

		self->shift[k] = ABS (at) > SMOKE_BLOCK ? at / SMOKE_BLOCK * SMOKE_BLOCK : 0;
	}
}

/* Sources as balls in cells, with what they give in this step.  FALSE when there
 * is no room for more of them. */
static gboolean
add_ball (LrgAirSmoke *self,
          GArray      *balls,
          const gfloat *point,
          gfloat       radius,
          const gfloat *velocity,
          gfloat       blend,
          gfloat       smoke,
          gfloat       joules,
          gfloat       volume)
{
	SmokeBall ball;
	gfloat    origin[3];
	gfloat    sum = 0.0f;
	gint      lo[3];
	gint      hi[3];
	gint      c[3];
	guint     k;

	if (balls->len >= SMOKE_SOURCES)
		return FALSE;
	memset (&ball, 0, sizeof ball);
	lrg_air_snapshot_get_origin (self->snap, origin);
	ball.radius = MAX (radius / self->h, 1.0f);
	for (k = 0; k < 3; k++)
	{
		ball.center[k] = (point[k] - origin[k]) / self->h - (gfloat) self->first[k];
		ball.velocity[k] = velocity != NULL ? velocity[k] : 0.0f;
		lo[k] = (gint) CLAMP (floorf (ball.center[k] - ball.radius), 1.0f, (gfloat) self->n[k]);
		hi[k] = (gint) CLAMP (ceilf (ball.center[k] + ball.radius), 0.0f, (gfloat) (self->n[k] - 1));
	}
	ball.blend = blend;
	/* the same mass and energy wherever its middle lies between the cells */
	for (c[2] = lo[2]; c[2] < hi[2]; c[2]++)
		for (c[1] = lo[1]; c[1] < hi[1]; c[1]++)
			for (c[0] = lo[0]; c[0] < hi[0]; c[0]++)
			{
				gfloat volume = self->volume[cell_of (self, c[0], c[1], c[2])];

				if (volume > 0.0f)
					sum += volume * in_ball (&ball, (gfloat) c[0] + 0.5f, (gfloat) c[1] + 0.5f, (gfloat) c[2] + 0.5f);
			}
	if (sum <= 0.0f)
		return TRUE;
	sum *= self->h * self->h * self->h;
	/* a grain of soot in each cubic centimetre is black enough */
	ball.smoke = CLAMP (smoke / sum, -100.0f, 100.0f);
	ball.heat = CLAMP (joules / (1.2f * 1005.0f * sum), -200.0f, SMOKE_HOTTEST);
	ball.swells = CLAMP (volume / sum, -120.0f, 400.0f);
	g_array_append_val (balls, ball);
	return TRUE;
}

typedef struct
{
	LrgAirSmoke *self;
	GArray      *balls;
	gfloat       dt;
	guint        n;            /* cells that burn */
	guint        stride;       /* one of so many is a source in this step, for all of them */
	guint        count;
} FireJob;

static void
count_cell (const gdouble *position,
            gdouble        temperature,
            gdouble        fuel_fraction,
            gboolean       burning,
            gpointer       user_data)
{
	((FireJob *) user_data)->n += burning;
}

static void
burn_cell (const gdouble *position,
           gdouble        temperature,
           gdouble        fuel_fraction,
           gboolean       burning,
           gpointer       user_data)
{
	FireJob     *job = user_data;
	const gfloat at[3] = { (gfloat) position[0], (gfloat) position[1] + 0.25f, (gfloat) position[2] };
	guint        turn;
	gfloat       share;

	if (!burning)
		return;
	turn = job->count++;
	if ((turn + job->self->turn) % job->stride != 0)
		return;
	/* how many are taken in this step stands for all */
	share = job->dt * (gfloat) job->n / (gfloat) ((job->n + job->stride - 1u - (job->stride - job->self->turn % job->stride) % job->stride) / job->stride);
	(void) add_ball (job->self, job->balls, at, 0.45f, NULL, 0.0f, job->self->fire_smoke * share, job->self->fire_watts * share, 0.0f);
}

static gboolean
is_inside (LrgAirSmoke  *self,
           const gfloat *point)
{
	gfloat min[3];
	gfloat max[3];
	guint  k;

	lrg_air_smoke_get_box (self, min, max, NULL);
	for (k = 0; k < 3; k++)
		if (point[k] < min[k] || point[k] > max[k])
			return FALSE;
	return TRUE;
}

/* The room a source gives to.  What lies on a floor or hangs on a wall can be in
 * a cell that is solid: then it is that of the air beside it, above first. */
static gboolean
find_room (LrgAirSmoke  *self,
           LrgAirState  *state,
           const gfloat *point,
           LrgAirSample *out)
{
	static const gint8 way[][3] = { { 0, 0, 0 }, { 0, 1, 0 }, { 1, 0, 0 }, { -1, 0, 0 }, { 0, 0, 1 }, { 0, 0, -1 }, { 0, -1, 0 } };
	guint              i;
	guint              k;

	for (i = 0; i < G_N_ELEMENTS (way); i++)
	{
		gfloat at[3];

		for (k = 0; k < 3; k++)
			at[k] = point[k] + (gfloat) way[i][k] * self->h;
		if (lrg_air_state_sample (state, at, out))
			return TRUE;
	}
	return FALSE;
}

/* What swells in this step. */
static void
add_bursts (LrgAirSmoke *self,
            GArray      *balls,
            gfloat       dt)
{
	guint i;

	for (i = self->bursts->len; i > 0; i--)
	{
		SmokeBurst  *burst = &g_array_index (self->bursts, SmokeBurst, i - 1u);
		const gfloat now = burst->left > dt ? burst->volume * dt / burst->left : burst->volume;

		(void) add_ball (self, balls, burst->point, burst->radius, NULL, 0.0f, 0.0f, 0.0f, now / dt);
		/* as fast as it comes out of the ball: the passes of the smoke go by it */
		self->fastest = MAX (self->fastest, 1.5f * fabsf (now) / dt / (4.0f * (gfloat) G_PI * burst->radius * burst->radius));
		burst->volume -= now;
		burst->left -= dt;
		if (!(burst->left > 0.0f))
			g_array_remove_index (self->bursts, i - 1u);
	}
}

/* The threads get older; a new one takes air along, once. */
static void
add_wakes (LrgAirSmoke *self,
           GArray      *balls,
           gfloat       dt)
{
	guint i, j, k;

	_lrg_smoke_threads_step (self->wakes, NULL, dt);
	for (i = self->wakes->len; i > 0; i--)
	{
		SmokeThread *wake = &g_array_index (self->wakes, SmokeThread, i - 1u);

		if (wake->dragged)
			continue;
		wake->dragged = TRUE;
		/* what the drag leaves in the air: half rho A Cd v for each metre, shared by the air of
		 * a cell across; 0.3 and 700 m/s stand for all bullets */
		for (j = 0; j < 8u && balls->len + 12u < SMOKE_SOURCES; j++)
		{
			gfloat       at[3], goes[3], length = 0.0f;
			const gfloat much = MIN (0.5f * 0.3f * (gfloat) G_PI * wake->radius * wake->radius * 700.0f / (self->h * self->h), 3.0f);

			for (k = 0; k < 3; k++)
			{
				goes[k] = wake->to[k] - wake->from[k];
				length += goes[k] * goes[k];
				at[k] = wake->from[k] + goes[k] * ((gfloat) j + 0.5f) / 8.0f;
			}
			for (k = 0; k < 3; k++)
				goes[k] *= much / sqrtf (MAX (length, 1e-6f));
			(void) add_ball (self, balls, at, 1.2f * self->h, goes, 0.5f, 0.0f, 0.0f, 0.0f);
		}
	}
}

void
lrg_air_smoke_burst (LrgAirSmoke  *self,
                     const gfloat *point,
                     gfloat        radius,
                     gfloat        volume,
                     gfloat        seconds)
{
	SmokeBurst burst;

	g_return_if_fail (LRG_IS_AIR_SMOKE (self));
	g_return_if_fail (point != NULL);
	if (!are_numbers (point) || !(radius > 0.0f) || !isfinite (radius) || !isfinite (volume) || !(seconds > 0.0f) || !isfinite (seconds) || self->bursts->len >= 16u)
		return;
	memcpy (burst.point, point, sizeof burst.point);
	burst.radius = radius;
	burst.volume = volume;
	burst.left = seconds;
	g_array_append_val (self->bursts, burst);
}

void
lrg_air_smoke_wake (LrgAirSmoke  *self,
                    const gfloat *from,
                    const gfloat *to,
                    gfloat        radius)
{
	gfloat low[3], high[3];

	g_return_if_fail (LRG_IS_AIR_SMOKE (self));
	g_return_if_fail (from != NULL && to != NULL);
	lrg_air_smoke_get_box (self, low, high, NULL);
	_lrg_smoke_threads_add (self->wakes, low, high, from, to, radius);
}

guint
lrg_air_smoke_get_n_wakes (LrgAirSmoke *self)
{
	g_return_val_if_fail (LRG_IS_AIR_SMOKE (self), 0);
	return self->wakes->len;
}

void
lrg_air_smoke_step (LrgAirSmoke *self,
                    gfloat       dt)
{
	g_autoptr(LrgAirState) state = NULL;
	g_autoptr(GArray)      balls = g_array_new (FALSE, FALSE, sizeof (SmokeBall));
	gint64                 start = g_get_monotonic_time ();
	guint                  n_sources;
	guint                  i;

	g_return_if_fail (LRG_IS_AIR_SMOKE (self));
	if (!(dt > 0.0f))
		return;
	dt = MIN (dt, 0.1f);

	state = lrg_air_flow_ref_state (self->flow);
	look_at_place (self, FALSE);
	/* the ring of a new place knows nothing yet: ask about all of it, or air of
	 * 20 degrees would come in from it until its turn comes */
	if (!move_box (self, state))
		look_around (self, state, self->turn == 0);
	/* more of them than there are balls take turns, and give then what they
	 * have not given yet */
	n_sources = self->sources->len;
	for (i = 0; i < n_sources; i++)
	{
		SmokeSource *source = &g_array_index (self->sources, SmokeSource, i);

		if (source->id != 0)
		{
			source->owed_smoke += dt * source->smoke;
			source->owed_heat += dt * source->watts;
		}
	}
	for (i = 0; i < n_sources; i++)
	{
		SmokeSource *source = &g_array_index (self->sources, SmokeSource, (self->next_source + i) % n_sources);
		LrgAirSample air;

		if (self->fire != NULL && balls->len >= SMOKE_SOURCES - FIRE_BALLS)
			break;
		/* the box is on its way to a shot */
		if (source->id == 0 && self->moving != NULL && !is_inside (self, source->point))
			continue;
		if (!add_ball (self, balls, source->point, source->radius, source->velocity, source->blows ? 1.0f : 0.0f,
		               source->owed_smoke, source->owed_heat, 0.0f))
			break;
		/* the room gets it too */
		if (!source->seen && find_room (self, state, source->point, &air) && !air.outside)
		{
			LrgAirGas    *gas = lrg_air_flow_get_gas (self->flow);
			LrgAirLayers *layers = lrg_air_flow_get_layers (self->flow);

			/* where the rooms have layers it goes in at the height it came out
			 * at, and rises or sinks from there by its own weight */
			if (source->owed_smoke != 0.0f && layers != NULL)
				(void) lrg_air_layers_release (layers, air.room, (gdouble) source->point[1], LRG_AIR_SOOT,
				                               source->owed_smoke, air.temperature);
			else if (source->owed_smoke != 0.0f)
				(void) lrg_air_gas_release (gas, air.room, LRG_AIR_SOOT, source->owed_smoke, air.temperature);
			if (source->owed_heat != 0.0f && layers != NULL)
				lrg_air_layers_heat (layers, air.room, (gdouble) source->point[1], source->owed_heat);
			else if (source->owed_heat != 0.0f)
				lrg_air_gas_heat (gas, air.room, source->owed_heat);
		}
		source->owed_smoke = source->owed_heat = 0.0f;
		source->done = TRUE;
	}
	self->next_source = n_sources > 0 ? (self->next_source + i) % n_sources : 0;
	for (i = self->sources->len; i > 0; i--)
	{
		SmokeSource *source = &g_array_index (self->sources, SmokeSource, i - 1u);

		if (source->id == 0 && source->done)
		{
			g_array_remove_index (self->sources, i - 1u);
			/* whose turn it is stays */
			if (self->next_source >= i)
				self->next_source--;
		}
	}
	if (self->fire != NULL)
	{
		FireJob job = { self, balls, dt, 0, 1, 0 };

		lrg_fire_system_foreach_cell (self->fire, count_cell, &job);
		if (job.n > 0)
		{
			job.stride = MIN ((job.n + FIRE_BALLS - 1u) / FIRE_BALLS, job.n);
			lrg_fire_system_foreach_cell (self->fire, burn_cell, &job);
		}
	}
	/* things that move push the air along */
	for (i = 0; i < _lrg_air_state_get_n_movers (state); i++)
	{
		gfloat center[3];
		gfloat velocity[3];
		gfloat radius = _lrg_air_state_get_mover (state, i, center, velocity);

		if (radius > 0.5f * self->h)
			(void) add_ball (self, balls, center, radius, velocity, 1.0f, 0.0f, 0.0f, 0.0f);
	}
	add_bursts (self, balls, dt);
	add_wakes (self, balls, dt);
	if (self->backend == LRG_AIR_BACKEND_GPU)
		_lrg_air_smoke_gpu_step (self, dt, (const SmokeBall *) (gpointer) balls->data, balls->len);
	else
		step_on_processor (self, dt, (const SmokeBall *) (gpointer) balls->data, balls->len);
	self->place_new = FALSE;
	self->turn++;
	self->version++;
	/* the card gives its numbers some steps later */
	if (self->backend == LRG_AIR_BACKEND_CPU || self->turn % 4u == 1u)
		tell_flow (self, self->offline);
	if (self->backend == LRG_AIR_BACKEND_CPU)
		self->ms = 0.9 * self->ms + 0.1 * (gdouble) (g_get_monotonic_time () - start) / 1000.0;
}

gfloat *
lrg_air_smoke_read (LrgAirSmoke *self,
                    guint       *n_cells)
{
	gfloat *out;
	gsize   i;
	guint   k;

	g_return_val_if_fail (LRG_IS_AIR_SMOKE (self) && n_cells != NULL, NULL);

	lrg_air_smoke_finish (self);
	tell_flow (self, TRUE);
	for (k = 0; k < 3; k++)
		n_cells[k] = (guint) self->n[k];
	out = _lrg_air_flow_copy_detail (self->flow, self);
	for (i = 0; i < self->total; i++)
		if (self->volume[i] == 0.0f)
			out[5u * i + 3u] = out[5u * i + 4u] = 0.0f;
	return out;
}

void
lrg_air_smoke_finish (LrgAirSmoke *self)
{
	g_return_if_fail (LRG_IS_AIR_SMOKE (self));
	if (self->gpu != NULL)
		lrg_gpu_compute_finish (_lrg_air_smoke_gpu_compute (self->gpu));
}

LrgAirBackend
lrg_air_smoke_get_backend (LrgAirSmoke *self)
{
	g_return_val_if_fail (LRG_IS_AIR_SMOKE (self), LRG_AIR_BACKEND_CPU);
	return self->backend;
}

gdouble
lrg_air_smoke_get_time (LrgAirSmoke *self)
{
	g_return_val_if_fail (LRG_IS_AIR_SMOKE (self), 0.0);
	return self->gpu != NULL ? lrg_gpu_compute_get_time (_lrg_air_smoke_gpu_compute (self->gpu), "air.smoke") * 1.0 : self->ms;
}

void
lrg_air_smoke_get_box (LrgAirSmoke *self,
                       gfloat      *out_min,
                       gfloat      *out_max,
                       gfloat      *out_cell)
{
	guint k;

	g_return_if_fail (LRG_IS_AIR_SMOKE (self) && out_min != NULL && out_max != NULL);

	lrg_air_snapshot_get_origin (self->snap, out_min);
	for (k = 0; k < 3; k++)
	{
		out_min[k] += self->h * (gfloat) self->first[k];
		out_max[k] = out_min[k] + self->h * (gfloat) self->n[k];
	}
	if (out_cell != NULL)
		*out_cell = self->h;
}

static guint
add_source (LrgAirSmoke  *self,
            guint         id,
            const gfloat *point,
            gfloat        radius,
            const gfloat *velocity,
            gfloat        smoke,
            gfloat        watts)
{
	SmokeSource source;
	gfloat      speed;
	guint       k;

	memset (&source, 0, sizeof source);
	source.id = id;
	memcpy (source.point, point, sizeof source.point);
	source.radius = radius;
	source.blows = velocity != NULL;
	if (velocity != NULL)
	{
		speed = hypotf (hypotf (velocity[0], velocity[1]), velocity[2]);
		for (k = 0; k < 3; k++)
			source.velocity[k] = velocity[k] * (speed > FASTEST ? FASTEST / speed : 1.0f);
	}
	if (id != 0)
	{
		source.smoke = smoke;
		source.watts = watts;
	}
	else
	{
		source.owed_smoke = smoke;
		source.owed_heat = watts;
	}
	g_array_append_val (self->sources, source);
	return id;
}

guint
lrg_air_smoke_add_source (LrgAirSmoke  *self,
                          const gfloat *point,
                          gfloat        radius,
                          const gfloat *velocity,
                          gfloat        smoke,
                          gfloat        watts)
{
	g_return_val_if_fail (LRG_IS_AIR_SMOKE (self) && point != NULL, 0);
	g_return_val_if_fail (are_numbers (point) && isfinite (radius) && isfinite (smoke) && isfinite (watts), 0);
	g_return_val_if_fail (velocity == NULL || are_numbers (velocity), 0);

	return add_source (self, ++self->next_id, point, radius, velocity, smoke, watts);
}

void
lrg_air_smoke_set_source (LrgAirSmoke  *self,
                          guint         source,
                          const gfloat *point,
                          gfloat        smoke,
                          gfloat        watts)
{
	guint i;

	g_return_if_fail (LRG_IS_AIR_SMOKE (self) && point != NULL && source != 0);
	g_return_if_fail (are_numbers (point) && isfinite (smoke) && isfinite (watts));
	for (i = 0; i < self->sources->len; i++)
	{
		SmokeSource *s = &g_array_index (self->sources, SmokeSource, i);

		if (s->id != source)
			continue;
		memcpy (s->point, point, sizeof s->point);
		s->smoke = smoke;
		s->watts = watts;
	}
}

void
lrg_air_smoke_remove_source (LrgAirSmoke *self,
                             guint        source)
{
	guint i;

	g_return_if_fail (LRG_IS_AIR_SMOKE (self) && source != 0);
	for (i = self->sources->len; i > 0; i--)
		if (g_array_index (self->sources, SmokeSource, i - 1u).id == source)
			g_array_remove_index (self->sources, i - 1u);
}

void
lrg_air_smoke_puff (LrgAirSmoke  *self,
                    const gfloat *point,
                    gfloat        radius,
                    const gfloat *velocity,
                    gfloat        smoke,
                    gfloat        joules)
{
	guint i;

	g_return_if_fail (LRG_IS_AIR_SMOKE (self) && point != NULL);
	g_return_if_fail (are_numbers (point) && isfinite (radius) && isfinite (smoke) && isfinite (joules));
	g_return_if_fail (velocity == NULL || are_numbers (velocity));

	/* what smokes gives a puff in each step of the level, and the box may take
	 * longer steps: from the same place it is the same puff */
	for (i = self->sources->len; i > 0; i--)
	{
		SmokeSource *s = &g_array_index (self->sources, SmokeSource, i - 1u);

		if (s->id != 0 || s->seen || s->blows != (velocity != NULL) || s->radius != radius || memcmp (s->point, point, sizeof s->point) != 0
		    || (velocity != NULL && memcmp (s->velocity, velocity, sizeof s->velocity) != 0))
			continue;
		s->owed_smoke += smoke;
		s->owed_heat += joules;
		return;
	}
	/* nobody steps it */
	if (self->sources->len >= MOST_WAIT)
		return;
	(void) add_source (self, 0, point, radius, velocity, smoke, joules);
}

void
_lrg_air_smoke_show (LrgAirSmoke  *self,
                     const gfloat *point,
                     gfloat        radius,
                     const gfloat *velocity,
                     gfloat        smoke,
                     gfloat        joules,
                     const gfloat *color)
{
	guint k;

	if (!are_numbers (point) || !are_numbers (velocity) || !isfinite (radius) || !isfinite (smoke) || !isfinite (joules) || self->sources->len >= MOST_WAIT)
		return;
	(void) add_source (self, 0, point, radius, velocity, smoke, joules);
	g_array_index (self->sources, SmokeSource, self->sources->len - 1u).seen = TRUE;
	for (k = 0; k < 3; k++)
		self->color[k] += 0.02f * (CLAMP (color[k], 0.0f, 1.0f) - self->color[k]);
}

void
lrg_air_smoke_set_fire (LrgAirSmoke   *self,
                        LrgFireSystem *fire,
                        gfloat         watts,
                        gfloat         smoke)
{
	g_return_if_fail (LRG_IS_AIR_SMOKE (self) && (fire == NULL || LRG_IS_FIRE_SYSTEM (fire)));
	g_return_if_fail (isfinite (watts) && isfinite (smoke));
	g_set_object (&self->fire, fire);
	self->fire_watts = watts;
	self->fire_smoke = smoke;
}

void
lrg_air_smoke_set_look (LrgAirSmoke *self,
                        gfloat       r,
                        gfloat       g,
                        gfloat       b,
                        guint        steps)
{
	g_return_if_fail (LRG_IS_AIR_SMOKE (self));
	self->color[0] = CLAMP (r, 0.0f, 1.0f);
	self->color[1] = CLAMP (g, 0.0f, 1.0f);
	self->color[2] = CLAMP (b, 0.0f, 1.0f);
	self->steps = CLAMP (steps, 16u, 128u);
}

LrgAirSmoke *
lrg_air_smoke_new (LrgAirFlow     *flow,
                   const gfloat   *center,
                   const gfloat   *size,
                   guint           level,
                   LrgAirBackend   backend,
                   LrgGpuCompute  *compute,
                   GError        **error)
{
	LrgAirSmoke           *self;
	g_autoptr(LrgAirState) state = NULL;
	g_autofree gfloat     *fresh = NULL;
	gfloat                 origin[3];
	guint                  k;
	gsize                  i;

	g_return_val_if_fail (LRG_IS_AIR_FLOW (flow) && center != NULL && size != NULL && level < LRG_AIR_N_LEVELS, NULL);
	g_return_val_if_fail (are_numbers (center) && are_numbers (size), NULL);

	if (lrg_air_flow_get_grid (flow) == NULL)
	{
		g_set_error (error, LRG_GPU_COMPUTE_ERROR, LRG_GPU_COMPUTE_ERROR_UNSUPPORTED, "Smoke needs a flow with a grid");
		return NULL;
	}
	self = g_object_new (LRG_TYPE_AIR_SMOKE, NULL);
	self->flow = g_object_ref (flow);
	self->level = level;
	self->snap = lrg_air_grid_ref_snapshot (lrg_air_flow_get_grid (flow));
	self->serial = lrg_air_snapshot_get_serial (self->snap);
	self->h = lrg_air_snapshot_get_cell_size (self->snap, level);
	lrg_air_snapshot_get_origin (self->snap, origin);
	for (k = 0; k < 3; k++)
		self->n[k] = (gint) CLAMP (ceilf (size[k] / self->h / 8.0f - 1e-3f), 1.0f, 32.0f) * 8;
	/* 256 cells along all three sides would take gigabytes */
	while ((gsize) self->n[0] * (gsize) self->n[1] * (gsize) self->n[2] > MOST_CELLS)
	{
		guint longest = self->n[0] >= self->n[2] ? 0 : 2;

		if (self->n[1] > self->n[longest])
			longest = 1;
		self->n[longest] -= 8;
	}
	self->total = (gsize) self->n[0] * (gsize) self->n[1] * (gsize) self->n[2];
	for (k = 0; k < 3; k++)
		self->first[k] = cell_at (center[k] + 0.5f * self->h, origin[k], self->h) - self->n[k] / 2;
	self->backend = LRG_AIR_BACKEND_CPU;
	if (backend != LRG_AIR_BACKEND_CPU)
	{
		g_autoptr(GError)        problem = NULL;
		g_autoptr(LrgGpuCompute) card = compute != NULL ? g_object_ref (compute) : lrg_gpu_compute_new (&problem);

		if (card != NULL && (backend == LRG_AIR_BACKEND_GPU || !lrg_gpu_compute_is_software (card)))
		{
			self->gpu = _lrg_air_smoke_gpu_new (self, card, &problem);
			if (self->gpu != NULL)
				self->backend = LRG_AIR_BACKEND_GPU;
		}
		if (self->gpu == NULL && backend == LRG_AIR_BACKEND_GPU)
		{
			g_propagate_error (error, g_steal_pointer (&problem));
			g_object_unref (self);
			return NULL;
		}
	}
	for (k = 0; k < 3; k++)
		self->g[k] = g_new0 (gfloat, self->total);
	self->volume = g_new0 (gfloat, self->total);
	self->edge = g_new0 (SmokeEdge, self->total);
	if (self->backend == LRG_AIR_BACKEND_CPU)
	{
		self->heat = g_new0 (gfloat, self->total);
		self->smoke = g_new0 (gfloat, self->total);
		self->team = _lrg_worker_team_new (0);
		self->poisson = _lrg_air_poisson_new (self->n, self->team);
		for (k = 0; k < 3; k++)
		{
			self->u[k] = g_new0 (gfloat, self->total);
			self->w[k] = g_new0 (gfloat, self->total);
			self->x[k] = g_new0 (gfloat, self->total);
		}
		self->heat2 = g_new0 (gfloat, self->total);
		self->smoke2 = g_new0 (gfloat, self->total);
		self->pressure = g_new0 (gfloat, self->total);
		self->rhs = g_new0 (gfloat, self->total);
	}
	look_at_place (self, TRUE);
	state = lrg_air_flow_ref_state (flow);
	fresh = air_around (self, state, NULL);
	if (self->backend == LRG_AIR_BACKEND_GPU)
		_lrg_air_smoke_gpu_fill (self, fresh);
	else
		for (i = 0; i < self->total; i++)
		{
			for (k = 0; k < 3; k++)
				self->u[k][i] = fresh[5u * i + k];
			self->heat[i] = fresh[5u * i + 3u];
			self->smoke[i] = fresh[5u * i + 4u];
		}
	return self;
}

/* ==========================================================================
 * Saved games
 * ========================================================================== */

/* Packed: this head, then 5 half floats a cell: velocity in m/s, kelvin over the
 * reference, smoke in g/m3.  All of it is little endian: see turn_head(). */
typedef struct
{
	guint32 magic;
	gint32  n[3];
	gfloat  h;
	gfloat  origin[3];
} SmokeHead;

#define SMOKE_MAGIC 0x314b4d53u        /* SMK1 */

static guint16
to_half (gfloat v)
{
	union { gfloat f; guint32 u; } in;
	guint32 sign;
	gint    e;
	guint32 m;

	in.f = isfinite (v) ? CLAMP (v, -65504.0f, 65504.0f) : 0.0f;
	sign = in.u >> 16 & 0x8000u;
	e = (gint) (in.u >> 23 & 0xffu) - 112;
	m = in.u & 0x7fffffu;
	if (e <= 0)
	{
		if (e < -10)
			return (guint16) sign;
		m |= 0x800000u;
		return (guint16) (sign | (m + (1u << (13 - e))) >> (14 - e));
	}
	return (guint16) (sign | MIN (((guint32) e << 10) + ((m + 0x1000u) >> 13), 0x7bffu));
}

static gfloat
from_half (guint16 h)
{
	const gint   e = h >> 10 & 31;
	const gfloat m = (gfloat) (h & 0x3ffu) / 1024.0f;
	const gfloat v = e == 0 ? ldexpf (m, -14) : e == 31 ? 0.0f : ldexpf (1.0f + m, e - 15);

	return h & 0x8000u ? -v : v;
}

/* Between the order of this machine and that of a file. */
static void
turn_head (SmokeHead *head)
{
	guint32 word[sizeof *head / sizeof (guint32)];
	guint   i;

	G_STATIC_ASSERT (sizeof *head == 8 * sizeof (guint32));
	memcpy (word, head, sizeof word);
	for (i = 0; i < G_N_ELEMENTS (word); i++)
		word[i] = GUINT32_TO_LE (word[i]);
	memcpy (head, word, sizeof word);
}

static GBytes *
convert (GConverter    *converter,
         gconstpointer  data,
         gsize          size,
         gsize          most)
{
	g_autoptr(GInputStream) raw = g_memory_input_stream_new_from_data (data, (gssize) size, NULL);
	g_autoptr(GInputStream) in = g_converter_input_stream_new (raw, converter);
	g_autoptr(GByteArray)   out = g_byte_array_new ();
	guint8                  part[16384];
	gssize                  n;

	while ((n = g_input_stream_read (in, part, sizeof part, NULL, NULL)) > 0 && out->len + (gsize) n <= most)
		g_byte_array_append (out, part, (guint) n);
	return n == 0 ? g_byte_array_free_to_bytes (g_steal_pointer (&out)) : NULL;
}

gchar *
_lrg_air_smoke_to_text (LrgAirSmoke *self)
{
	guint                      n[3];
	g_autofree gfloat         *air = lrg_air_smoke_read (self, n);
	const gsize                size = sizeof (SmokeHead) + 5u * sizeof (guint16) * self->total;
	g_autofree guint8         *data = NULL;
	g_autoptr(GZlibCompressor) zip = NULL;
	g_autoptr(GBytes)          bytes = NULL;
	SmokeHead                 *head;
	guint16                   *out;
	gfloat                     max[3];
	gfloat                     most = 0.0f;
	gfloat                     low = G_MAXFLOAT;
	gfloat                     high = 0.0f;
	gsize                      i;
	guint                      k;

	for (i = 0; i < self->total; i++)
	{
		if (air[5u * i + 3u] <= 0.0f)
			continue;
		most = MAX (most, air[5u * i + 4u]);
		low = MIN (low, air[5u * i + 3u]);
		high = MAX (high, air[5u * i + 3u]);
	}
	/* a microgram in a cubic metre and a degree are not worth it: the rooms know */
	if (most < 1e-9f && high - low < 1.0f)
		return NULL;
	data = g_malloc0 (size);
	head = (SmokeHead *) (gpointer) data;
	out = (guint16 *) (gpointer) (data + sizeof *head);
	head->magic = SMOKE_MAGIC;
	for (k = 0; k < 3; k++)
		head->n[k] = self->n[k];
	lrg_air_smoke_get_box (self, head->origin, max, &head->h);
	turn_head (head);
	for (i = 0; i < self->total; i++)
	{
		const gfloat *c = air + 5u * i;
		const gboolean solid = c[3] <= 0.0f;

		for (k = 0; k < 3; k++)
			out[5u * i + k] = GUINT16_TO_LE (to_half (solid ? 0.0f : c[k]));
		/* what is solid has no air: said by a heat nothing has */
		out[5u * i + 3u] = GUINT16_TO_LE (to_half (solid ? -65504.0f : c[3] - SMOKE_REFERENCE));
		out[5u * i + 4u] = GUINT16_TO_LE (to_half (solid ? 0.0f : 1000.0f * c[4]));
	}
	zip = g_zlib_compressor_new (G_ZLIB_COMPRESSOR_FORMAT_ZLIB, 1);
	bytes = convert (G_CONVERTER (zip), data, size, 2u * size + 1024u);
	if (bytes == NULL)
		return NULL;
	return g_base64_encode (g_bytes_get_data (bytes, NULL), g_bytes_get_size (bytes));
}

/* Air and smoke of a saved game, 5 numbers a cell as air_around() gives them. */
static void
fill_with (LrgAirSmoke  *self,
           const gfloat *fresh)
{
	gsize i;
	guint k;

	if (self->backend == LRG_AIR_BACKEND_GPU)
		_lrg_air_smoke_gpu_fill (self, fresh);
	else
		for (i = 0; i < self->total; i++)
		{
			for (k = 0; k < 3; k++)
				self->u[k][i] = fresh[5u * i + k];
			self->heat[i] = fresh[5u * i + 3u];
			self->smoke[i] = fresh[5u * i + 4u];
			self->pressure[i] = 0.0f;
		}
	/* puffs of the moments before; what a game keeps smoking goes on */
	for (i = self->sources->len; i > 0; i--)
		if (g_array_index (self->sources, SmokeSource, i - 1u).id == 0)
			g_array_remove_index (self->sources, (guint) i - 1u);
	self->turn = 0;
	self->version++;
	tell_flow (self, TRUE);
}

gboolean
_lrg_air_smoke_from_text (LrgAirSmoke *self,
                          const gchar *text)
{
	const gsize                  most = sizeof (SmokeHead) + 5u * sizeof (guint16) * 256u * 256u * 256u;
	g_autoptr(GZlibDecompressor) zip = g_zlib_decompressor_new (G_ZLIB_COMPRESSOR_FORMAT_ZLIB);
	gsize                        packed = 0;
	g_autofree guchar           *raw = g_base64_decode (text, &packed);
	g_autoptr(GBytes)            bytes = convert (G_CONVERTER (zip), raw, packed, most);
	g_autoptr(LrgAirState)       state = NULL;
	g_autofree gfloat           *fresh = NULL;
	g_autofree gfloat           *middle = NULL;
	SmokeHead                    head;
	const guint8                *in;
	gfloat                       center[3];
	gfloat                       origin[3];
	gsize                        total = 1;
	gsize                        i;
	gint                         c[3];
	guint                        k;

	if (bytes == NULL || g_bytes_get_size (bytes) < sizeof head)
		return FALSE;
	in = g_bytes_get_data (bytes, NULL);
	memcpy (&head, in, sizeof head);
	turn_head (&head);
	in += sizeof head;
	if (head.magic != SMOKE_MAGIC || !(head.h > 0.001f && head.h < 100.0f))
		return FALSE;
	for (k = 0; k < 3; k++)
	{
		if (head.n[k] < 1 || head.n[k] > 256 || !(fabsf (head.origin[k]) < 1e7f))
			return FALSE;
		total *= (gsize) head.n[k];
		center[k] = head.origin[k] + 0.5f * head.h * (gfloat) head.n[k];
	}
	if (g_bytes_get_size (bytes) != sizeof head + 5u * sizeof (guint16) * total)
		return FALSE;

	/* the box stands where it stood, at once */
	lrg_air_snapshot_get_origin (self->snap, origin);
	for (k = 0; k < 3; k++)
	{
		self->first[k] = (gint) floorf ((center[k] - origin[k]) / self->h + 0.5f) - self->n[k] / 2;
		self->shift[k] = 0;
	}
	/* wherever it was going */
	g_clear_pointer (&self->moving, end_move);
	self->has_wish = FALSE;
	look_at_place (self, TRUE);
	g_array_set_size (self->openings, 0);
	memset (self->edge, 0, self->total * sizeof *self->edge);
	state = lrg_air_flow_ref_state (self->flow);
	fresh = air_around (self, state, NULL);
	middle = g_new0 (gfloat, 5u * self->total);
	for (i = 0, c[2] = 0; c[2] < self->n[2]; c[2]++)
		for (c[1] = 0; c[1] < self->n[1]; c[1]++)
			for (c[0] = 0; c[0] < self->n[0]; c[0]++, i++)
			{
				gfloat at[3];
				gfloat sum = 0.0f;
				gint   base[3];
				gfloat part[3];
				guint  corner;

				middle_of (self, c, at);
				for (k = 0; k < 3; k++)
				{
					at[k] = (at[k] - head.origin[k]) / head.h - 0.5f;
					base[k] = (gint) floorf (at[k] + 1e-3f);
					part[k] = CLAMP (at[k] - (gfloat) base[k], 0.0f, 1.0f);
					/* the same cells give the same numbers */
					if (part[k] < 2e-3f)
						part[k] = 0.0f;
				}
				/* another quality has other cells: between those around */
				for (corner = 0; corner < 8; corner++)
				{
					gfloat  weight = 1.0f;
					gsize   from = 0;
					gint    f[3];
					guint16 h[5];

					for (k = 0; k < 3; k++)
					{
						f[k] = base[k] + (gint) (corner >> k & 1u);
						weight *= corner >> k & 1u ? part[k] : 1.0f - part[k];
						if (f[k] < 0 || f[k] >= head.n[k])
							weight = 0.0f;
					}
					if (weight <= 0.0f)
						continue;
					from = (gsize) f[0] + (gsize) head.n[0] * ((gsize) f[1] + (gsize) head.n[1] * (gsize) f[2]);
					memcpy (h, in + 5u * sizeof (guint16) * from, sizeof h);
					if (from_half (GUINT16_FROM_LE (h[3])) < -60000.0f)
						continue;
					sum += weight;
					for (k = 0; k < 5; k++)
						middle[5u * i + k] += weight * from_half (GUINT16_FROM_LE (h[k])) * (k == 4 ? 1e-3f : 1.0f);
				}
				if (sum <= 0.01f || self->volume[i] == 0.0f)
				{
					memcpy (middle + 5u * i, fresh + 5u * i, 5u * sizeof (gfloat));
					continue;
				}
				for (k = 0; k < 5; k++)
					middle[5u * i + k] /= sum;
				middle[5u * i + 4u] = MAX (middle[5u * i + 4u], 0.0f);
			}
	/* what was said of the middles goes to the faces */
	for (i = 0, c[2] = 0; c[2] < self->n[2]; c[2]++)
		for (c[1] = 0; c[1] < self->n[1]; c[1]++)
			for (c[0] = 0; c[0] < self->n[0]; c[0]++, i++)
			{
				const gsize s[3] = { 1u, (gsize) self->n[0], (gsize) self->n[0] * (gsize) self->n[1] };

				for (k = 0; k < 3; k++)
					fresh[5u * i + k] = self->g[k][i] > 0.0f && c[k] + 1 < self->n[k]
					                    ? 0.5f * (middle[5u * i + k] + middle[5u * (i + s[k]) + k]) : 0.0f;
				fresh[5u * i + 3u] = middle[5u * i + 3u];
				fresh[5u * i + 4u] = middle[5u * i + 4u];
			}
	fill_with (self, fresh);
	return TRUE;
}

void
_lrg_air_smoke_clear (LrgAirSmoke *self)
{
	g_autoptr(LrgAirState) state = lrg_air_flow_ref_state (self->flow);
	g_autofree gfloat     *fresh = air_around (self, state, NULL);

	fill_with (self, fresh);
}

static void
lrg_air_smoke_finalize (GObject *object)
{
	LrgAirSmoke *self = LRG_AIR_SMOKE (object);
	guint        k;

	g_clear_pointer (&self->moving, end_move);
	if (self->flow != NULL)
		_lrg_air_flow_set_detail (self->flow, self, NULL);
	_lrg_air_smoke_draw_free (self);
	g_clear_pointer (&self->gpu, _lrg_air_smoke_gpu_free);
	g_clear_pointer (&self->poisson, _lrg_air_poisson_free);
	g_clear_pointer (&self->team, _lrg_worker_team_free);
	g_clear_pointer (&self->snap, lrg_air_snapshot_unref);
	g_clear_object (&self->flow);
	g_clear_object (&self->fire);
	for (k = 0; k < 3; k++)
	{
		g_free (self->g[k]);
		g_free (self->u[k]);
		g_free (self->w[k]);
		g_free (self->x[k]);
	}
	g_free (self->volume);
	g_free (self->edge);
	g_free (self->heat);
	g_free (self->smoke);
	g_free (self->heat2);
	g_free (self->smoke2);
	g_free (self->pressure);
	g_free (self->rhs);
	g_array_unref (self->patches);
	g_array_unref (self->openings);
	g_array_unref (self->sources);
	g_array_unref (self->bursts);
	g_array_unref (self->wakes);
	G_OBJECT_CLASS (lrg_air_smoke_parent_class)->finalize (object);
}

static void
lrg_air_smoke_get_property (GObject    *object,
                            guint       prop_id,
                            GValue     *value,
                            GParamSpec *pspec)
{
	LrgAirSmoke *self = LRG_AIR_SMOKE (object);

	switch (prop_id)
	{
	case PROP_SWIRL:   g_value_set_float (value, self->swirl); break;
	case PROP_MIXING:  g_value_set_float (value, self->mixing); break;
	case PROP_COOLING: g_value_set_float (value, self->cooling); break;
	case PROP_FADING:  g_value_set_float (value, self->fading); break;
	case PROP_CYCLES:  g_value_set_uint (value, self->cycles); break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_air_smoke_set_property (GObject      *object,
                            guint         prop_id,
                            const GValue *value,
                            GParamSpec   *pspec)
{
	LrgAirSmoke *self = LRG_AIR_SMOKE (object);

	switch (prop_id)
	{
	case PROP_SWIRL:   self->swirl = g_value_get_float (value); break;
	case PROP_MIXING:  self->mixing = g_value_get_float (value); break;
	case PROP_COOLING: self->cooling = g_value_get_float (value); break;
	case PROP_FADING:  self->fading = g_value_get_float (value); break;
	case PROP_CYCLES:  self->cycles = g_value_get_uint (value); break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_air_smoke_class_init (LrgAirSmokeClass *klass)
{
	GObjectClass     *object_class = G_OBJECT_CLASS (klass);
	const GParamFlags flags = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS;

	object_class->finalize = lrg_air_smoke_finalize;
	object_class->get_property = lrg_air_smoke_get_property;
	object_class->set_property = lrg_air_smoke_set_property;

	/**
	 * LrgAirSmoke:swirl:
	 *
	 * How much of the small swirls that cells lose is put back: 0 is what the
	 * equations give, 0.3 is lively.
	 *
	 * Since: 0.36
	 */
	properties[PROP_SWIRL] = g_param_spec_float ("swirl", NULL, "Vorticity confinement", 0.0f, 2.0f, 0.15f, flags);

	/**
	 * LrgAirSmoke:mixing:
	 *
	 * Smagorinsky's constant: how much eddies that are smaller than a cell
	 * mix; 0.2 is usual for smoke of fires.
	 *
	 * Since: 0.36
	 */
	properties[PROP_MIXING] = g_param_spec_float ("mixing", NULL, "Smagorinsky's constant", 0.0f, 1.0f, 0.2f, flags);

	/**
	 * LrgAirSmoke:cooling:
	 *
	 * The share of its warmth that smoke of 700 K shines away in a second;
	 * less when it is colder.
	 *
	 * Since: 0.36
	 */
	properties[PROP_COOLING] = g_param_spec_float ("cooling", NULL, "Heat lost, 1/s", 0.0f, 10.0f, 0.3f, flags);

	/**
	 * LrgAirSmoke:fading:
	 *
	 * The share of the smoke that is gone in a second, for games that want to
	 * see again.  Real soot stays: 0.
	 *
	 * Since: 0.36
	 */
	properties[PROP_FADING] = g_param_spec_float ("fading", NULL, "Smoke lost, 1/s", 0.0f, 10.0f, 0.0f, flags);

	/**
	 * LrgAirSmoke:cycles:
	 *
	 * Rounds of the pressure on the graphics card in a step: with 1 smoke lies
	 * 2 % elsewhere after 1.5 s than with the right one, with 2 0.2 %.  The processor
	 * goes on until it is right to a thousandth.
	 *
	 * Since: 0.36
	 */
	properties[PROP_CYCLES] = g_param_spec_uint ("cycles", NULL, "Pressure cycles", 1, 20, 1, flags);
	g_object_class_install_properties (object_class, N_PROPS, properties);
}

static void
lrg_air_smoke_init (LrgAirSmoke *self)
{
	self->patches = g_array_new (FALSE, FALSE, sizeof (SmokeEdge));
	self->openings = g_array_new (FALSE, FALSE, sizeof (guint32));
	self->sources = g_array_new (FALSE, FALSE, sizeof (SmokeSource));
	self->bursts = g_array_new (FALSE, FALSE, sizeof (SmokeBurst));
	self->wakes = _lrg_smoke_threads_new ();
	self->swirl = 0.15f;
	self->mixing = 0.2f;
	self->cooling = 0.3f;
	self->cycles = 1;
	self->color[0] = self->color[1] = self->color[2] = 0.75f;
	self->steps = 48;
}
