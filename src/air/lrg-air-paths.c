/* lrg-air-paths.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgAirPaths: a flood from the listener over a coarse level of the grid finds
 * the ways round corners, rays pull them tight; the energy balance of joined
 * rooms gives what stays in the air.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-air-grid-private.h"
#include "lrg-air-paths.h"
#include "lrg-air-wave-private.h"

#define SPEED        343.2f
#define LATTICE      0.25f        /* m, the cells of the flood */
#define MAX_LATTICE  16000000u    /* cells of a level that may be flooded */
#define MAX_FLOODED  200000u      /* cells visited in one flood: a large house, or 15 m around in the open */
#define FLOOD_REACH  60.0f        /* m; what is further is looked for by itself */
#define N_BUCKETS    18           /* more than the longest step */
#define SEARCHED     (1u << 20)   /* places in the table of a search */
#define MAX_SEARCHED 600000u      /* cells visited in one */
#define N_AHEAD      40           /* more than what a step adds to a cost and its rest */
#define N_FAR        64u
#define NEAR_DOORS   25.0f        /* m from the source or the listener: openings of the outside that count */
#define MAX_POINTS   24           /* corners of a way */
#define MAX_ROOMS    48           /* rooms in one energy balance */
#define WALL_RAYS    400u         /* for a room, to find what is behind its walls */
#define N_KNOWN      64u
#define THICKEST     1.0f         /* m: beyond that a wall lets nothing through */
#define BESIDE       0.6f         /* m around the line of sight that are looked at for edges */
#define TWILIGHT     0.35f        /* m to each side of the edge of sight in which one side becomes the other */

/* A way that was found, for the listener where it is. */
typedef struct
{
	gfloat     source[3];
	gboolean   found;
	LrgAirPath path;
	guint      n_way;
	gfloat     way[MAX_POINTS][3];
} Known;

/* A way that was searched for, for places it can be pulled to again. */
typedef struct
{
	gfloat   source[3];
	gfloat   listener[3];
	gboolean found;
	gfloat   length;
	guint    n;
	gfloat   way[MAX_POINTS][3];
	gboolean check;               /* made for an older snapshot */
} Far;

/* A cell a search has been to. */
typedef struct
{
	gint32  cell;                 /* -1: free */
	guint16 cost;
	gint8   from;
	guint8  done;
} Seen;

/* What a room hears through its walls. */
typedef struct
{
	guint  b;                         /* the room behind */
	gfloat area[LRG_AIR_N_BANDS];     /* m2 times transmission */
} WallJoint;

struct _LrgAirPaths
{
	GObject         parent_instance;

	LrgAirSnapshot *snapshot;
	gfloat          air[LRG_AIR_N_BANDS];     /* dB/m */

	/* the flood */
	guint           level;
	gfloat          h;
	gfloat          origin[3];
	guint           n[3];
	guint8         *open;                     /* 0xff: not looked at; bits: is air, joined along +x, +y, +z */
	gfloat          listener[3];
	gfloat          flooded_from[3];          /* where it was when the flood began */
	gfloat          reach;
	gboolean        has_listener;
	gboolean        flooding;                 /* begun, and more can come */
	gboolean        searched;                 /* the last way did not come from the flood */
	gint            box_min[3];
	gint            box_n[3];
	guint16        *cost;
	gint8          *from;                     /* the step it was reached by, 13: none */
	gsize           n_box;
	GArray         *buckets[N_BUCKETS];       /* gint32 cells of the box */
	guint           now;                      /* cost that is being worked on */
	guint           n_flooded;

	Known           known[N_KNOWN];           /* the same question comes several times */
	guint           n_known;

	Far             far[N_FAR];               /* what the flood does not get to */
	guint           n_far;
	Seen           *seen;                     /* SEARCHED; NULL until needed */
	guint           n_seen;
	GArray         *ahead[N_AHEAD];           /* gint32 cells */

	GHashTable     *joined;                   /* room -> number of what is joined by openings; NULL until asked for */
	GHashTable     *walls;                    /* room -> GArray of WallJoint, when asked for */
	GHashTable     *solver;                   /* room -> gfloat[8], m2 the solver's walls swallow; the same */
};

G_DEFINE_FINAL_TYPE (LrgAirPaths, lrg_air_paths, G_TYPE_OBJECT)

G_DEFINE_BOXED_TYPE (LrgAirPath, lrg_air_path, lrg_air_path_copy, lrg_air_path_free)
G_DEFINE_BOXED_TYPE (LrgAirEcho, lrg_air_echo, lrg_air_echo_copy, lrg_air_echo_free)

LrgAirPath *
lrg_air_path_copy (const LrgAirPath *path)
{
	return path != NULL ? g_memdup2 (path, sizeof *path) : NULL;
}

void
lrg_air_path_free (LrgAirPath *path)
{
	g_free (path);
}

LrgAirEcho *
lrg_air_echo_copy (const LrgAirEcho *echo)
{
	return echo != NULL ? g_memdup2 (echo, sizeof *echo) : NULL;
}

void
lrg_air_echo_free (LrgAirEcho *echo)
{
	g_free (echo);
}

/* ==========================================================================
 * Air, edges, walls
 * ========================================================================== */

gfloat
lrg_air_attenuation (gfloat frequency,
                     gfloat kelvin,
                     gfloat humidity,
                     gfloat pressure)
{
	const gdouble f2 = (gdouble) frequency * frequency;
	const gdouble t = kelvin / 293.15;
	const gdouble p = pressure / 101325.0;
	gdouble       h;
	gdouble       oxygen;
	gdouble       nitrogen;

	g_return_val_if_fail (kelvin > 0.0f && pressure > 0.0f, 0.0f);

	/* ISO 9613-1, equations 3 to 5 and B.3; h in per cent of molecules */
	h = 100.0 * CLAMP (humidity, 0.0f, 1.0f) * pow (10.0, -6.8346 * pow (273.16 / kelvin, 1.261) + 4.6151) / p;
	oxygen = p * (24.0 + 4.04e4 * h * (0.02 + h) / (0.391 + h));
	nitrogen = p / sqrt (t) * (9.0 + 280.0 * h * exp (-4.170 * (pow (t, -1.0 / 3.0) - 1.0)));
	return (gfloat) (8.686 * f2
	                 * (1.84e-11 / p * sqrt (t)
	                    + pow (t, -2.5)
	                      * (0.01275 * exp (-2239.1 / kelvin) / (oxygen + f2 / oxygen)
	                         + 0.1068 * exp (-3352.0 / kelvin) / (nitrogen + f2 / nitrogen))));
}

gfloat
lrg_air_bend_loss (gfloat detour,
                   gfloat wavelength)
{
	gdouble x;

	g_return_val_if_fail (wavelength > 0.0f, 0.0f);

	x = sqrt (2.0 * G_PI * 2.0 * MAX (detour, 0.0f) / wavelength);
	return (gfloat) MIN (5.0 + (x > 1e-4 ? 20.0 * log10 (x / tanh (x)) : 0.0), 24.0);
}

static gfloat
distance3 (const gfloat *a,
           const gfloat *b)
{
	return sqrtf ((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) + (a[2] - b[2]) * (a[2] - b[2]));
}

static gboolean
sees (LrgAirSnapshot *snap,
      const gfloat   *a,
      const gfloat   *b)
{
	const gfloat d[3] = { b[0] - a[0], b[1] - a[1], b[2] - a[2] };
	const gfloat length = distance3 (a, b);

	return length < 1e-4f || !lrg_air_snapshot_trace (snap, a, d, length, NULL);
}

/* From the surface @hit, met along the unit vector @d, to the air behind, and
 * the share of the sound that gets there in each octave.  What stands against
 * a wall, a shelf or a curtain, is one with it: when the two sides are of
 * different stuff both count.  Returns FALSE when there is no air within
 * @limit metres. */
static gboolean
behind_wall (LrgAirSnapshot  *snap,
             const LrgAirHit *hit,
             const gfloat    *d,
             gfloat           limit,
             gfloat          *out,
             gfloat          *passes)
{
	LrgAirMaterial *front = lrg_air_snapshot_get_material (snap, hit->material);
	guint           back = hit->material;
	const gfloat step = 1.5e-2f * snap->cell;
	const gfloat facing = fabsf (d[0] * hit->normal[0] + d[1] * hit->normal[1] + d[2] * hit->normal[2]);
	gfloat       gone = step / MAX (facing, 0.1f);
	guint        round;
	guint        b;
	guint        k;

	for (b = 0; b < LRG_AIR_N_BANDS; b++)
		passes[b] = front != NULL ? lrg_air_material_get_transmission (front, b) : 1e-6f;
	for (k = 0; k < 3; k++)
		out[k] = hit->position[k] + d[k] * gone;
	for (round = 0; round < 40 && gone <= limit; round++)
	{
		const AirInside inside = _lrg_air_snapshot_look (snap, out);
		LrgAirHit       exit;
		gfloat          more;

		if (inside == AIR_INSIDE_NOTHING)
		{
			LrgAirMaterial *behind = back != hit->material ? lrg_air_snapshot_get_material (snap, back) : NULL;

			for (b = 0; b < LRG_AIR_N_BANDS && behind != NULL; b++)
				passes[b] *= lrg_air_material_get_transmission (behind, b);
			return TRUE;
		}
		if (inside == AIR_INSIDE_THIN)
		{
			/* nothing to meet in there: feel for the other side */
			for (k = 0; k < 3; k++)
				out[k] += d[k] * 0.05f * snap->cell;
			gone += 0.05f * snap->cell;
			continue;
		}
		if (!lrg_air_snapshot_trace (snap, out, d, limit, &exit))
			return FALSE;
		back = exit.material;
		more = exit.distance + step / MAX (fabsf (d[0] * exit.normal[0] + d[1] * exit.normal[1] + d[2] * exit.normal[2]), 0.1f);
		gone += more;
		for (k = 0; k < 3; k++)
			out[k] += d[k] * more;
	}
	return FALSE;
}

guint
lrg_air_snapshot_get_wall_loss (LrgAirSnapshot *self,
                                const gfloat   *from,
                                const gfloat   *to,
                                gfloat         *out_loss)
{
	gfloat p[3];
	gfloat d[3];
	gfloat left;
	guint  walls = 0;
	guint  b;
	guint  k;

	g_return_val_if_fail (self != NULL && from != NULL && to != NULL && out_loss != NULL, 0);

	memset (out_loss, 0, LRG_AIR_N_BANDS * sizeof (gfloat));
	left = distance3 (from, to);
	if (left < 1e-4f)
		return 0;
	for (k = 0; k < 3; k++)
	{
		p[k] = from[k];
		d[k] = (to[k] - from[k]) / left;
	}
	while (left > 0.0f && walls < 64)
	{
		LrgAirHit hit;
		gfloat    passes[LRG_AIR_N_BANDS];
		gfloat    q[3];
		gboolean  through;

		if (!lrg_air_snapshot_trace (self, p, d, left, &hit))
			break;
		walls++;
		through = behind_wall (self, &hit, d, left - hit.distance, q, passes);
		for (b = 0; b < LRG_AIR_N_BANDS; b++)
			out_loss[b] -= 10.0f * log10f (MAX (passes[b], 1e-12f));
		/* else the other end is inside something */
		if (!through)
			break;
		left -= distance3 (p, q);
		memcpy (p, q, sizeof p);
	}
	return walls;
}

/* ==========================================================================
 * The object
 * ========================================================================== */

static void
lrg_air_paths_finalize (GObject *object)
{
	LrgAirPaths *self = LRG_AIR_PATHS (object);
	guint        i;

	g_clear_pointer (&self->snapshot, lrg_air_snapshot_unref);
	g_free (self->open);
	g_free (self->cost);
	g_free (self->from);
	for (i = 0; i < N_BUCKETS; i++)
		g_array_unref (self->buckets[i]);
	for (i = 0; i < N_AHEAD; i++)
		g_array_unref (self->ahead[i]);
	g_free (self->seen);
	g_clear_pointer (&self->joined, g_hash_table_unref);
	g_hash_table_unref (self->walls);
	g_clear_pointer (&self->solver, g_hash_table_unref);
	G_OBJECT_CLASS (lrg_air_paths_parent_class)->finalize (object);
}

static void
lrg_air_paths_class_init (LrgAirPathsClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_air_paths_finalize;
}

static void
lrg_air_paths_init (LrgAirPaths *self)
{
	guint i;

	for (i = 0; i < N_BUCKETS; i++)
		self->buckets[i] = g_array_new (FALSE, FALSE, sizeof (gint32));
	for (i = 0; i < N_AHEAD; i++)
		self->ahead[i] = g_array_new (FALSE, FALSE, sizeof (gint32));
	self->walls = g_hash_table_new_full (NULL, NULL, NULL, (GDestroyNotify) g_array_unref);
}

LrgAirPaths *
lrg_air_paths_new (LrgAirSnapshot *snapshot)
{
	LrgAirPaths *self;
	gsize        total;

	g_return_val_if_fail (snapshot != NULL, NULL);

	self = g_object_new (LRG_TYPE_AIR_PATHS, NULL);
	self->snapshot = lrg_air_snapshot_ref (snapshot);
	while (self->level + 1u < LRG_AIR_N_LEVELS && lrg_air_snapshot_get_cell_size (snapshot, self->level) < 0.8f * LATTICE)
		self->level++;
	for (;; self->level++)
	{
		lrg_air_snapshot_get_n_cells (snapshot, self->level, self->n);
		total = (gsize) self->n[0] * self->n[1] * self->n[2];
		if (total <= MAX_LATTICE || self->level + 1u >= LRG_AIR_N_LEVELS)
			break;
	}
	self->h = lrg_air_snapshot_get_cell_size (snapshot, self->level);
	lrg_air_snapshot_get_origin (snapshot, self->origin);
	self->open = g_malloc (total);
	memset (self->open, 0xff, total);
	lrg_air_paths_set_air (self, 293.15f, 0.5f, 101325.0f);
	return self;
}

void
_lrg_air_paths_take_over (LrgAirPaths *self,
                          LrgAirPaths *old)
{
	GHashTableIter iter;
	gpointer       key;
	gpointer       value;
	gfloat         lo[3];
	gfloat         hi[3];
	gboolean       changed;
	guint          i;
	guint          k;

	if (memcmp (self->origin, old->origin, sizeof self->origin) != 0 || memcmp (self->n, old->n, sizeof self->n) != 0
	    || self->h != old->h)
		return;
	changed = lrg_air_snapshot_get_changed_box (self->snapshot, lrg_air_snapshot_get_serial (old->snapshot), lo, hi);
	/* the cells, but for those that changed */
	{
		guint8 *open = self->open;
		gint    a[3];
		gint    b[3];
		gint    y;
		gint    z;

		self->open = old->open;
		old->open = open;
		for (k = 0; k < 3; k++)
		{
			a[k] = CLAMP ((gint) floorf ((lo[k] - self->origin[k]) / self->h) - 1, 0, (gint) self->n[k]);
			b[k] = CLAMP ((gint) ceilf ((hi[k] - self->origin[k]) / self->h) + 1, 0, (gint) self->n[k]);
		}
		for (z = a[2]; changed && z < b[2]; z++)
			for (y = a[1]; y < b[1]; y++)
				memset (self->open + (gsize) a[0] + (gsize) self->n[0] * ((gsize) y + (gsize) self->n[1] * (gsize) z), 0xff,
				        (gsize) MAX (b[0] - a[0], 0));
	}
	/* what is behind the walls of rooms that are not near it */
	g_hash_table_iter_init (&iter, old->walls);
	while (g_hash_table_iter_next (&iter, &key, &value))
	{
		const LrgAirRoom *room = lrg_air_snapshot_find_room (self->snapshot, GPOINTER_TO_UINT (key));
		const LrgAirRoom *was = lrg_air_snapshot_find_room (old->snapshot, GPOINTER_TO_UINT (key));
		gboolean          apart = !changed;

		if (room == NULL || was == NULL || room->outside != was->outside)
			continue;
		for (k = 0; k < 3; k++)
			apart |= room->max[k] + THICKEST + 0.5f < lo[k] || room->min[k] - THICKEST - 0.5f > hi[k];
		if (apart || room->outside)
			g_hash_table_insert (self->walls, key, g_array_ref (value));
	}
	/* ways, to be looked at once more; one there was not there may be now */
	for (i = 0; i < MIN (old->n_far, N_FAR); i++)
	{
		if (!old->far[i].found)
			continue;
		self->far[self->n_far] = old->far[i];
		self->far[self->n_far++].check = TRUE;
	}
}

LrgAirSnapshot *
lrg_air_paths_get_snapshot (LrgAirPaths *self)
{
	g_return_val_if_fail (LRG_IS_AIR_PATHS (self), NULL);
	return self->snapshot;
}

void
lrg_air_paths_set_air (LrgAirPaths *self,
                       gfloat       kelvin,
                       gfloat       humidity,
                       gfloat       pressure)
{
	guint b;

	g_return_if_fail (LRG_IS_AIR_PATHS (self));
	for (b = 0; b < LRG_AIR_N_BANDS; b++)
		self->air[b] = lrg_air_attenuation (lrg_air_band_frequency (b), kelvin, humidity, pressure);
	self->n_known = 0;
}

/* ==========================================================================
 * The flood
 * ========================================================================== */

/* Whether cell @c is air, and joined to the next along each axis. */
static guint8
look_at (LrgAirPaths *self,
         const gint  *c)
{
	const gsize i = (gsize) c[0] + (gsize) self->n[0] * ((gsize) c[1] + (gsize) self->n[1] * (gsize) c[2]);

	if (self->open[i] == 0xff)
	{
		LrgAirCell cell;
		guint8     bits = 0;
		guint      k;

		lrg_air_snapshot_get_cell (self->snapshot, self->level, c[0], c[1], c[2], &cell);
		if (cell.volume > 0.0f)
		{
			bits = 1;
			for (k = 0; k < 3; k++)
				if (cell.face[k] > 0.0f)
					bits |= (guint8) (2u << k);
		}
		self->open[i] = bits;
	}
	return self->open[i];
}

/* Whether there is a way from @c one cell along @axis. */
static gboolean
goes_on (LrgAirPaths *self,
         const gint  *c,
         guint        axis,
         gint         s)
{
	gint next[3] = { c[0], c[1], c[2] };

	next[axis] += s;
	if (next[axis] < 0 || next[axis] >= (gint) self->n[axis])
		return FALSE;
	return (look_at (self, s > 0 ? c : next) & (2u << axis)) != 0 && (look_at (self, next) & 1u) != 0;
}

/* A diagonal needs every way round along the axes, or it would cut a corner. */
static gboolean
goes_across (LrgAirPaths *self,
             const gint  *c,
             const gint  *d)
{
	guint k;

	for (k = 0; k < 3; k++)
	{
		gint next[3] = { c[0], c[1], c[2] };
		gint rest[3] = { d[0], d[1], d[2] };

		if (d[k] == 0)
			continue;
		if (!goes_on (self, c, k, d[k]))
			return FALSE;
		next[k] += d[k];
		rest[k] = 0;
		if ((rest[0] | rest[1] | rest[2]) != 0 && !goes_across (self, next, rest))
			return FALSE;
	}
	return TRUE;
}

static inline gint32
box_index (const LrgAirPaths *self,
           const gint        *c)
{
	return (c[0] - self->box_min[0])
	       + self->box_n[0] * ((c[1] - self->box_min[1]) + self->box_n[1] * (c[2] - self->box_min[2]));
}

static inline gboolean
in_box (const LrgAirPaths *self,
        const gint        *c)
{
	guint k;

	for (k = 0; k < 3; k++)
		if (c[k] < self->box_min[k] || c[k] >= self->box_min[k] + self->box_n[k])
			return FALSE;
	return TRUE;
}

/* The cell of a place, or an open one beside it. */
static gboolean
cell_of (LrgAirPaths  *self,
         const gfloat *point,
         gint         *out)
{
	gint   c[3];
	gfloat best = G_MAXFLOAT;
	gint   x;
	gint   y;
	gint   z;
	guint  k;

	for (k = 0; k < 3; k++)
	{
		const gfloat at = (point[k] - self->origin[k]) / self->h;

		/* what is no number, or far outside, is no gint either */
		if (!(at >= -1.0f && at < (gfloat) self->n[k] + 1.0f))
			return FALSE;
		c[k] = (gint) floorf (at);
	}
	for (z = -1; z <= 1; z++)
		for (y = -1; y <= 1; y++)
			for (x = -1; x <= 1; x++)
			{
				const gint q[3] = { c[0] + x, c[1] + y, c[2] + z };
				gfloat     middle[3];
				gfloat     far;

				for (k = 0; k < 3; k++)
				{
					if (q[k] < 0 || q[k] >= (gint) self->n[k])
						break;
					middle[k] = self->origin[k] + self->h * ((gfloat) q[k] + 0.5f);
				}
				if (k < 3 || !(look_at (self, q) & 1u))
					continue;
				far = distance3 (middle, point);
				/* the other side of a wall is no neighbour */
				if ((x | y | z) != 0 && !_lrg_air_snapshot_is_solid (self->snapshot, middle)
				    && !sees (self->snapshot, middle, point))
					far += 10.0f;
				if (far < best)
				{
					best = far;
					memcpy (out, q, sizeof q);
				}
			}
	return best < G_MAXFLOAT;
}

static void
begin_flood (LrgAirPaths *self)
{
	gsize total = 1;
	gint  c[3];
	guint i;
	guint k;

	for (i = 0; i < N_BUCKETS; i++)
		g_array_set_size (self->buckets[i], 0);
	self->now = 0;
	self->n_flooded = 0;
	self->flooding = TRUE;
	memcpy (self->flooded_from, self->listener, sizeof self->flooded_from);
	for (k = 0; k < 3; k++)
	{
		const gfloat reach = MIN (self->reach, FLOOD_REACH);
		gint         lo = (gint) floorf ((self->listener[k] - reach - self->origin[k]) / self->h);
		gint         hi = (gint) ceilf ((self->listener[k] + reach - self->origin[k]) / self->h);

		self->box_min[k] = CLAMP (lo, 0, (gint) self->n[k] - 1);
		self->box_n[k] = CLAMP (hi, self->box_min[k] + 1, (gint) self->n[k]) - self->box_min[k];
		total *= (gsize) self->box_n[k];
	}
	if (total != self->n_box)
	{
		self->n_box = total;
		self->cost = g_renew (guint16, self->cost, total);
		self->from = g_renew (gint8, self->from, total);
	}
	memset (self->cost, 0xff, total * sizeof (guint16));
	if (cell_of (self, self->listener, c) && in_box (self, c))
	{
		const gint32 at = box_index (self, c);

		self->cost[at] = 0;
		self->from[at] = 13;
		g_array_append_val (self->buckets[0], at);
	}
}

/* Lets the flood go on until it has settled @target, or all there is. */
static gboolean
flood_to (LrgAirPaths *self,
          gint32       target)
{
	const guint far = (guint) (1.6f * MIN (self->reach, FLOOD_REACH) / self->h * 10.0f);
	guint       empty = 0;

	while (self->flooding && !(self->cost[target] != 0xffff && self->cost[target] < self->now))
	{
		GArray *bucket = self->buckets[self->now % N_BUCKETS];
		guint   i;

		if (bucket->len == 0)
			empty++;
		else
			empty = 0;
		for (i = 0; i < bucket->len; i++)
		{
			const gint32 at = g_array_index (bucket, gint32, i);
			const gint   c[3] = { self->box_min[0] + at % self->box_n[0],
				                  self->box_min[1] + at / self->box_n[0] % self->box_n[1],
				                  self->box_min[2] + at / self->box_n[0] / self->box_n[1] };
			gint         s;

			if (self->cost[at] != self->now)
				continue;
			self->n_flooded++;
			for (s = 0; s < 27; s++)
			{
				static const guint8 way[4] = { 0, 10, 14, 17 };
				const gint          d[3] = { s % 3 - 1, s / 3 % 3 - 1, s / 9 - 1 };
				const gint          q[3] = { c[0] + d[0], c[1] + d[1], c[2] + d[2] };
				guint               cost;
				gint32              to;

				if (s == 13 || !in_box (self, q))
					continue;
				to = box_index (self, q);
				cost = self->now + way[ABS (d[0]) + ABS (d[1]) + ABS (d[2])];
				if (cost >= self->cost[to] || !goes_across (self, c, d))
					continue;
				self->cost[to] = (guint16) cost;
				self->from[to] = (gint8) s;
				g_array_append_val (self->buckets[cost % N_BUCKETS], to);
			}
		}
		g_array_set_size (bucket, 0);
		self->now++;
		if (empty >= N_BUCKETS || self->now > MIN (far, 60000u) || self->n_flooded > MAX_FLOODED)
			self->flooding = FALSE;
	}
	return self->cost[target] != 0xffff;
}

void
lrg_air_paths_set_listener (LrgAirPaths  *self,
                            const gfloat *point,
                            gfloat        reach)
{
	g_return_if_fail (LRG_IS_AIR_PATHS (self));
	g_return_if_fail (point != NULL && reach > 0.0f);

	if (self->has_listener && self->reach == reach && memcmp (self->listener, point, sizeof self->listener) == 0)
		return;
	self->n_known = 0;
	/* a step to the side needs no new flood: the ways are pulled tight to where
	 * it is now */
	if (self->has_listener && self->reach == reach && self->n_flooded > 0 && distance3 (self->flooded_from, point) < 0.6f
	    && sees (self->snapshot, self->flooded_from, point))
	{
		memcpy (self->listener, point, sizeof self->listener);
		return;
	}
	memcpy (self->listener, point, sizeof self->listener);
	self->reach = reach;
	self->has_listener = TRUE;
	/* begun when the first source is out of sight */
	self->flooding = FALSE;
	self->n_flooded = 0;
	self->now = 0;
}

void
_lrg_air_paths_get_listener (LrgAirPaths *self,
                             gfloat      *out)
{
	memcpy (out, self->listener, sizeof self->listener);
}

/* An open place in a cell, near its middle. */
static void
place_in (LrgAirPaths *self,
          const gint  *c,
          gfloat      *out)
{
	static const gfloat tries[9][3] = {
		{ 0.5f, 0.5f, 0.5f }, { 0.25f, 0.25f, 0.25f }, { 0.75f, 0.25f, 0.25f }, { 0.25f, 0.75f, 0.25f }, { 0.75f, 0.75f, 0.25f },
		{ 0.25f, 0.25f, 0.75f }, { 0.75f, 0.25f, 0.75f }, { 0.25f, 0.75f, 0.75f }, { 0.75f, 0.75f, 0.75f }
	};
	guint i;
	guint k;

	for (i = 0; i < 9; i++)
	{
		for (k = 0; k < 3; k++)
			out[k] = self->origin[k] + self->h * ((gfloat) c[k] + tries[i][k]);
		if (!_lrg_air_snapshot_is_solid (self->snapshot, out))
			return;
	}
}

/* ==========================================================================
 * Ways
 * ========================================================================== */

/* Moves the corner @b of a way toward the line from @a to @c as far as the air
 * allows, and returns how far. */
static gfloat
pull (LrgAirSnapshot *snap,
      const gfloat   *a,
      gfloat         *b,
      const gfloat   *c)
{
	gfloat  target[3];
	gfloat  ac[3];
	gfloat  t = 0.0f;
	gfloat  l2 = 0.0f;
	gfloat  moved = 0.0f;
	guint   axis;
	guint   i;
	guint   k;

	for (k = 0; k < 3; k++)
	{
		ac[k] = c[k] - a[k];
		l2 += ac[k] * ac[k];
		t += (b[k] - a[k]) * ac[k];
	}
	t = l2 > 0.0f ? CLAMP (t / l2, 0.0f, 1.0f) : 0.0f;
	for (k = 0; k < 3; k++)
		target[k] = a[k] + ac[k] * t;
	/* straight there, then along each axis: a corner lets it slide along the
	 * edge */
	for (axis = 0; axis < 4; axis++)
	{
		gfloat to[3] = { b[0], b[1], b[2] };
		gfloat lo = 0.0f;
		gfloat hi = 1.0f;

		if (axis == 0)
			memcpy (to, target, sizeof to);
		else
			to[axis - 1u] = target[axis - 1u];
		if (distance3 (b, to) < 2e-3f)
			continue;
		for (i = 0; i < 6; i++)
		{
			const gfloat at = i == 0 ? 1.0f : 0.5f * (lo + hi);
			gfloat       x[3];

			for (k = 0; k < 3; k++)
				x[k] = b[k] + (to[k] - b[k]) * at;
			if (!_lrg_air_snapshot_is_solid (snap, x) && sees (snap, a, x) && sees (snap, x, c))
			{
				lo = at;
				if (i == 0)
					break;
			}
			else
				hi = at;
		}
		moved += lo * distance3 (b, to);
		for (k = 0; k < 3; k++)
			b[k] += (to[k] - b[k]) * lo;
	}
	return moved;
}

static void
direction (const gfloat *from,
           const gfloat *to,
           gfloat       *out)
{
	const gfloat length = distance3 (from, to);
	guint        k;

	for (k = 0; k < 3; k++)
		out[k] = length > 1e-5f ? (to[k] - from[k]) / length : 0.0f;
	if (length <= 1e-5f)
		out[2] = -1.0f;
}

/* Whether openings lead from the room of @source to the listener's: a cheap
 * question that saves looking everywhere for a way there is not. */
static gboolean
may_be_joined (LrgAirPaths  *self,
               const gfloat *source)
{
	LrgAirSnapshot *snap = self->snapshot;
	const guint     from = lrg_air_snapshot_get_room_at (snap, source);
	const guint     to = lrg_air_snapshot_get_room_at (snap, self->listener);
	gpointer        a;
	gpointer        b;
	guint           i;

	if (from == 0 || to == 0 || from == to)
		return TRUE;
	if (self->joined == NULL)
	{
		const guint n = lrg_air_snapshot_get_n_openings (snap);
		gboolean    changed = TRUE;

		/* each room is as good as the lowest number it is joined to */
		self->joined = g_hash_table_new (NULL, NULL);
		while (changed)
		{
			changed = FALSE;
			for (i = 0; i < n; i++)
			{
				const LrgAirOpening *o = lrg_air_snapshot_get_opening (snap, i);
				guint                x = GPOINTER_TO_UINT (g_hash_table_lookup (self->joined, GUINT_TO_POINTER (o->room_a)));
				guint                y = GPOINTER_TO_UINT (g_hash_table_lookup (self->joined, GUINT_TO_POINTER (o->room_b)));
				guint                least;

				if (x != 0 && x == y)
					continue;
				x = x != 0 ? x : o->room_a;
				y = y != 0 ? y : o->room_b;
				least = MIN (x, y);
				g_hash_table_insert (self->joined, GUINT_TO_POINTER (o->room_a), GUINT_TO_POINTER (least));
				g_hash_table_insert (self->joined, GUINT_TO_POINTER (o->room_b), GUINT_TO_POINTER (least));
				changed = TRUE;
			}
		}
	}
	a = g_hash_table_lookup (self->joined, GUINT_TO_POINTER (from));
	b = g_hash_table_lookup (self->joined, GUINT_TO_POINTER (to));
	return a != NULL && a == b;
}

/* The way as places in cells, from the source to the listener, out of the
 * flood; NULL when it does not get there. */
static GArray *
cells_by_flood (LrgAirPaths  *self,
                const gfloat *source)
{
	GArray *cells;
	gint    c[3];
	gint32  at;

	self->searched = FALSE;
	if (!cell_of (self, source, c))
		return NULL;
	if (!self->flooding && self->n_flooded == 0)
		begin_flood (self);
	if (!in_box (self, c))
		return NULL;
	at = box_index (self, c);
	if (!flood_to (self, at))
		return NULL;
	cells = g_array_new (FALSE, FALSE, 3 * sizeof (gfloat));
	g_array_append_vals (cells, source, 1);
	while (self->from[at] != 13)
	{
		const gint s = self->from[at];
		gfloat     p[3];

		place_in (self, c, p);
		g_array_append_vals (cells, p, 1);
		c[0] -= s % 3 - 1;
		c[1] -= s / 3 % 3 - 1;
		c[2] -= s / 9 - 1;
		at = box_index (self, c);
	}
	if (memcmp (self->flooded_from, self->listener, sizeof self->listener) != 0)
		g_array_append_vals (cells, self->flooded_from, 1);
	g_array_append_vals (cells, self->listener, 1);
	return cells;
}

/* Where @cell is in the table of a search, or would be. */
static Seen *
seen_at (LrgAirPaths *self,
         gint32       cell)
{
	guint i = ((guint) cell * 2654435761u) >> 12;

	while (self->seen[i].cell >= 0 && self->seen[i].cell != cell)
		i = (i + 1u) & (SEARCHED - 1u);
	return &self->seen[i];
}

/* What it costs at least from @c to @to. */
static guint
rest_of_way (const gint *c,
             const gint *to)
{
	const gint x = ABS (c[0] - to[0]);
	const gint y = ABS (c[1] - to[1]);
	const gint z = ABS (c[2] - to[2]);
	const gint most = MAX (x, MAX (y, z));
	const gint least = MIN (x, MIN (y, z));
	const gint middle = x + y + z - most - least;

	return (guint) (17 * least + 14 * (middle - least) + 10 * (most - middle));
}

/* The same for one source far away, toward which alone it looks (A*): round a
 * house in the open a flood would fill the sky first. */
static GArray *
cells_by_search (LrgAirPaths  *self,
                 const gfloat *source)
{
	static const guint8 way[4] = { 0, 10, 14, 17 };
	GArray             *cells;
	gint                from[3];
	gint                to[3];
	gint                c[3];
	gint32              target;
	gint32              at;
	Seen               *seen;
	guint               now;
	guint               visited = 0;
	guint               empty = 0;
	guint               i;

	self->searched = TRUE;
	self->n_seen = 1;
	if (!cell_of (self, self->listener, from) || !cell_of (self, source, to))
		return NULL;
	if (self->seen == NULL)
		self->seen = g_new (Seen, SEARCHED);
	memset (self->seen, 0xff, SEARCHED * sizeof (Seen));
	for (i = 0; i < N_AHEAD; i++)
		g_array_set_size (self->ahead[i], 0);
#define CELL(p) ((gint32) ((guint) (p)[0] + self->n[0] * ((guint) (p)[1] + self->n[1] * (guint) (p)[2])))
	target = CELL (to);
	at = CELL (from);
	seen = seen_at (self, at);
	seen->cell = at;
	seen->cost = 0;
	seen->from = 13;
	seen->done = 0;
	now = rest_of_way (from, to);
	g_array_append_val (self->ahead[now % N_AHEAD], at);
	while (at != target || !seen->done)
	{
		GArray    *bucket = self->ahead[now % N_AHEAD];
		guint      cost;
		gint       s;

		if (bucket->len == 0)
		{
			now++;
			if (++empty > N_AHEAD)
				return NULL;
			continue;
		}
		empty = 0;
		/* the last one first: it is the furthest on */
		at = g_array_index (bucket, gint32, bucket->len - 1u);
		g_array_set_size (bucket, bucket->len - 1u);
		seen = seen_at (self, at);
		c[0] = at % (gint) self->n[0];
		c[1] = at / (gint) self->n[0] % (gint) self->n[1];
		c[2] = at / (gint) self->n[0] / (gint) self->n[1];
		if (seen->done || seen->cost + rest_of_way (c, to) != now)
			continue;
		seen->done = 1;
		if (at == target)
			break;
		if (++visited > MAX_SEARCHED)
			return NULL;
		cost = seen->cost;
		for (s = 0; s < 27; s++)
		{
			const gint d[3] = { s % 3 - 1, s / 3 % 3 - 1, s / 9 - 1 };
			const gint q[3] = { c[0] + d[0], c[1] + d[1], c[2] + d[2] };
			guint      more;
			gint32     next;
			Seen      *other;

			if (s == 13 || q[0] < 0 || q[1] < 0 || q[2] < 0 || q[0] >= (gint) self->n[0] || q[1] >= (gint) self->n[1]
			    || q[2] >= (gint) self->n[2])
				continue;
			more = cost + way[ABS (d[0]) + ABS (d[1]) + ABS (d[2])];
			next = CELL (q);
			other = seen_at (self, next);
			if (more > 60000u || (other->cell >= 0 && (other->done || other->cost <= more)) || !goes_across (self, c, d))
				continue;
			/* never full: a cell is put in by one that was visited, and only
			 * those at the edge are not visited themselves */
			if (other->cell < 0 && ++self->n_seen > SEARCHED / 4u * 3u)
				return NULL;
			other->cell = next;
			other->cost = (guint16) more;
			other->from = (gint8) s;
			other->done = 0;
			g_array_append_val (self->ahead[(more + rest_of_way (q, to)) % N_AHEAD], next);
		}
	}
	cells = g_array_new (FALSE, FALSE, 3 * sizeof (gfloat));
	g_array_append_vals (cells, source, 1);
	while (seen->from != 13)
	{
		const gint s = seen->from;
		gfloat     p[3];

		place_in (self, c, p);
		g_array_append_vals (cells, p, 1);
		c[0] -= s % 3 - 1;
		c[1] -= s / 3 % 3 - 1;
		c[2] -= s / 9 - 1;
		seen = seen_at (self, CELL (c));
	}
#undef CELL
	g_array_append_vals (cells, self->listener, 1);
	return cells;
}

/* A way that was searched for from about here to about there: pulled tight it
 * is that of now.  NULL when it has to be looked for. */
static Far *
far_before (LrgAirPaths  *self,
            const gfloat *source)
{
	Far   *best = NULL;
	gfloat least = G_MAXFLOAT;
	guint  i;

	for (i = 0; i < MIN (self->n_far, N_FAR); i++)
	{
		Far         *far = &self->far[i];
		const gfloat moved = distance3 (far->source, source) + distance3 (far->listener, self->listener);

		if (moved < least && moved < (far->found ? MAX (1.0f, 0.08f * far->length) : 1.0f))
		{
			least = moved;
			best = far;
		}
	}
	if (best == NULL || !best->found)
		return best;
	if (!sees (self->snapshot, source, best->way[1]) || !sees (self->snapshot, best->way[best->n - 2u], self->listener))
		return NULL;
	for (i = 1; best->check && i + 2u < best->n; i++)
		if (!sees (self->snapshot, best->way[i], best->way[i + 1u]))
			return NULL;
	best->check = FALSE;
	return best;
}

static void
keep_far (LrgAirPaths  *self,
          const gfloat *source,
          gfloat      (*way)[3],
          guint         n,
          gfloat        length)
{
	Far *far = &self->far[self->n_far % N_FAR];

	self->n_far = self->n_far + 1u >= 2u * N_FAR ? N_FAR : self->n_far + 1u;
	memcpy (far->source, source, sizeof far->source);
	memcpy (far->listener, self->listener, sizeof far->listener);
	far->found = n > 0;
	far->length = length;
	far->n = n;
	far->check = FALSE;
	if (n > 0)
		memcpy (far->way, way, n * 3u * sizeof (gfloat));
}

static gboolean
find_way (LrgAirPaths  *self,
          const gfloat *source,
          LrgAirPath   *out,
          gfloat      (*way)[3],
          guint        *n_way)
{
	g_autoptr(GArray) cells = NULL;
	Far              *far = NULL;
	gfloat            moved = 1.0f;
	gfloat            bends = 0.0f;
	guint             n = 0;
	guint             b;
	guint             i;
	guint             round;

	memset (out, 0, sizeof *out);
	direction (self->listener, source, out->toward);
	direction (source, self->listener, out->away);
	if (sees (self->snapshot, source, self->listener))
	{
		memcpy (way[0], source, 3u * sizeof (gfloat));
		memcpy (way[1], self->listener, 3u * sizeof (gfloat));
		*n_way = 2;
		out->in_sight = TRUE;
		out->length = MAX (distance3 (source, self->listener), 0.01f);
		for (b = 0; b < LRG_AIR_N_BANDS; b++)
			out->loss[b] = self->air[b] * out->length;
		return TRUE;
	}
	if (distance3 (source, self->listener) > self->reach || !may_be_joined (self, source))
		return FALSE;
	cells = cells_by_flood (self, source);
	if (cells == NULL)
	{
		far = far_before (self, source);
		if (far == NULL)
			cells = cells_by_search (self, source);
		else if (!far->found)
			return FALSE;
	}
	if (far != NULL)
	{
		n = far->n;
		memcpy (way, far->way, n * 3u * sizeof (gfloat));
		memcpy (way[0], source, 3u * sizeof (gfloat));
		memcpy (way[n - 1u], self->listener, 3u * sizeof (gfloat));
	}
	else if (cells != NULL)
	{
		/* from each corner to the last cell it sees */
		i = 0;
		memcpy (way[n++], source, 3u * sizeof (gfloat));
		while (i + 1u < cells->len && n < MAX_POINTS)
		{
			guint lo = i + 1u;
			guint next;

			for (next = cells->len - 1u; next > lo; next = next > i + 12u ? next - 3u : next - 1u)
				if (sees (self->snapshot, (gfloat *) (void *) cells->data + 3u * i, (gfloat *) (void *) cells->data + 3u * next))
					break;
			i = next;
			memcpy (way[n++], (gfloat *) (void *) cells->data + 3u * i, 3u * sizeof (gfloat));
		}
		if (i + 1u < cells->len)
			memcpy (way[n - 1u], self->listener, 3u * sizeof (gfloat));
	}
	if (n == 0)
	{
		keep_far (self, source, NULL, 0, 0.0f);
		return FALSE;
	}

	/* tight round the corners, and none that is not needed */
	for (round = 0; round < 6 && moved > 0.02f; round++)
	{
		moved = 0.0f;
		for (i = 1; i + 1u < n; )
		{
			if (sees (self->snapshot, way[i - 1u], way[i + 1u]))
			{
				memmove (way[i], way[i + 1u], (n - i - 1u) * 3u * sizeof (gfloat));
				n--;
				continue;
			}
			moved = MAX (moved, pull (self->snapshot, way[i - 1u], way[i], way[i + 1u]));
			i++;
		}
	}

	for (i = 1; i < n; i++)
		out->length += distance3 (way[i - 1u], way[i]);
	out->n_bends = n - 2u;
	*n_way = n;
	if (far == NULL && self->searched)
		keep_far (self, source, way, n, out->length);
	direction (self->listener, way[n - 2u], out->toward);
	direction (source, way[1], out->away);
	for (b = 0; b < LRG_AIR_N_BANDS; b++)
	{
		const gfloat wavelength = SPEED / lrg_air_band_frequency (b);

		bends = 0.0f;
		for (i = 1; i + 1u < n; i++)
			bends += lrg_air_bend_loss (distance3 (way[i - 1u], way[i]) + distance3 (way[i], way[i + 1u])
			                            - distance3 (way[i - 1u], way[i + 1u]), wavelength);
		/* Two edges in a row, a house or a thick wall, take no more than 25
		 * dB in any octave (ISO 9613-2, 7.4): the wind and the ground bring
		 * the rest. */
		out->loss[b] = self->air[b] * out->length + MIN (bends, 12.5f * (gfloat) MAX (n - 2u, 2u));
	}
	return TRUE;
}

gboolean
lrg_air_paths_find (LrgAirPaths  *self,
                    const gfloat *source,
                    LrgAirPath   *out)
{
	Known *known;
	guint  i;

	g_return_val_if_fail (LRG_IS_AIR_PATHS (self), FALSE);
	g_return_val_if_fail (source != NULL && out != NULL && self->has_listener, FALSE);

	for (i = 0; i < MIN (self->n_known, N_KNOWN); i++)
		if (memcmp (self->known[i].source, source, sizeof self->known[i].source) == 0)
		{
			*out = self->known[i].path;
			return self->known[i].found;
		}
	known = &self->known[self->n_known % N_KNOWN];
	/* stays below twice the ring, so that it is full once it was */
	self->n_known = self->n_known + 1u >= 2u * N_KNOWN ? N_KNOWN : self->n_known + 1u;
	memcpy (known->source, source, sizeof known->source);
	known->n_way = 0;
	known->found = find_way (self, source, &known->path, known->way, &known->n_way);
	*out = known->path;
	return known->found;
}

gfloat *
lrg_air_paths_get_way (LrgAirPaths  *self,
                       const gfloat *source,
                       guint        *out_n)
{
	LrgAirPath path;
	guint      i;

	g_return_val_if_fail (out_n != NULL, NULL);

	*out_n = 0;
	if (!lrg_air_paths_find (self, source, &path))
		return NULL;
	for (i = 0; i < MIN (self->n_known, N_KNOWN); i++)
		if (memcmp (self->known[i].source, source, sizeof self->known[i].source) == 0)
		{
			*out_n = 3u * self->known[i].n_way;
			return g_memdup2 (self->known[i].way, *out_n * sizeof (gfloat));
		}
	return NULL;
}

/* Decibels an edge takes that is beside the line of sight and not in it, by
 * Kurze and Anderson (1971): 5 where the line touches it, as lrg_air_bend_loss()
 * begins with, and nothing from a Fresnel number of 0.19 on. */
static gfloat
beside_loss (gfloat detour,
             gfloat wavelength)
{
	const gdouble x = sqrt (2.0 * G_PI * 2.0 * MAX (detour, 0.0f) / wavelength);

	return (gfloat) CLAMP (5.0 + (x > 1e-3 ? 20.0 * log10 (x / tan (MIN (x, 1.55))) : 0.0), 0.0, 5.0);
}

/* The nearest edge beside the line of sight from @source: its distance from the
 * line, at most BESIDE, and where along the line it is. */
static gfloat
nearest_edge (LrgAirPaths  *self,
              const gfloat *source,
              gfloat       *out_along)
{
	const gfloat length = distance3 (source, self->listener);
	gfloat       d[3];
	gfloat       u[3];
	gfloat       v[3];
	gfloat       least = BESIDE;
	guint        i;
	guint        k;

	*out_along = 0.5f * length;
	if (length < 0.2f)
		return least;
	direction (source, self->listener, d);
	/* two ways across it */
	u[0] = fabsf (d[1]) < 0.9f ? -d[2] : 1.0f;
	u[1] = 0.0f;
	u[2] = fabsf (d[1]) < 0.9f ? d[0] : 0.0f;
	{
		const gfloat along = u[0] * d[0] + u[2] * d[2];
		gfloat       size;

		for (k = 0; k < 3; k++)
			u[k] -= along * d[k];
		size = MAX (sqrtf (u[0] * u[0] + u[1] * u[1] + u[2] * u[2]), 1e-6f);
		for (k = 0; k < 3; k++)
			u[k] /= size;
	}
	v[0] = d[1] * u[2] - d[2] * u[1];
	v[1] = d[2] * u[0] - d[0] * u[2];
	v[2] = d[0] * u[1] - d[1] * u[0];
	for (i = 0; i < 8; i++)
	{
		const gfloat c = cosf (0.25f * (gfloat) G_PI * (gfloat) i);
		const gfloat s = sinf (0.25f * (gfloat) G_PI * (gfloat) i);
		LrgAirHit    hit;
		gfloat       p[3];
		gfloat       way[3];
		gfloat       along = 0.0f;
		gfloat       lo = 0.0f;
		gfloat       hi;
		guint        round;

		/* by a point beside the middle: that is wide in the middle and narrow at
		 * the ends, as the zone is that counts */
		for (k = 0; k < 3; k++)
			p[k] = source[k] + 0.5f * length * d[k] + BESIDE * (c * u[k] + s * v[k]);
		direction (source, p, way);
		if (!lrg_air_snapshot_trace (self->snapshot, source, way, distance3 (source, p), &hit))
		{
			direction (self->listener, p, way);
			if (!lrg_air_snapshot_trace (self->snapshot, self->listener, way, distance3 (self->listener, p), &hit))
				continue;
		}
		for (k = 0; k < 3; k++)
			along += (hit.position[k] - source[k]) * d[k];
		along = CLAMP (along, 0.02f * length, 0.98f * length);
		/* how far out the line may go there */
		hi = MIN (BESIDE * 2.0f * MIN (along, length - along) / length, least);
		for (round = 0; round < 7; round++)
		{
			const gfloat h = round == 0 ? hi : 0.5f * (lo + hi);

			for (k = 0; k < 3; k++)
				p[k] = source[k] + along * d[k] + h * (c * u[k] + s * v[k]);
			if (!_lrg_air_snapshot_is_solid (self->snapshot, p) && sees (self->snapshot, source, p) && sees (self->snapshot, p, self->listener))
				lo = h;
			else
				hi = h;
			if (round == 0 && lo >= hi)
				break;
		}
		if (lo >= least)
			continue;
		/* The floor and a wall along the way are no edges: they go on to both
		 * sides.  Behind an edge there is air. */
		{
			const gfloat out = lo + 0.06f;
			gfloat       before[3];
			gfloat       after[3];

			for (k = 0; k < 3; k++)
			{
				before[k] = source[k] + MAX (along - 0.5f, 0.0f) * d[k] + out * (c * u[k] + s * v[k]);
				after[k] = source[k] + MIN (along + 0.5f, length) * d[k] + out * (c * u[k] + s * v[k]);
			}
			if (!sees (self->snapshot, source, before) || !sees (self->snapshot, self->listener, after))
				continue;
		}
		least = lo;
		*out_along = along;
	}
	return least;
}

gfloat
_lrg_air_paths_get_sight (LrgAirPaths  *self,
                          const gfloat *source,
                          gfloat       *out_loss)
{
	LrgAirPath  path;
	gfloat      along;
	gfloat      far;
	gfloat      length;
	guint       b;

	memset (out_loss, 0, LRG_AIR_N_BANDS * sizeof (gfloat));
	if (!lrg_air_paths_find (self, source, &path))
		return 0.0f;
	length = MAX (distance3 (source, self->listener), 0.01f);
	if (!path.in_sight)
	{
		const Known *known = NULL;
		guint        i;

		if (path.n_bends != 1)
			return 0.0f;
		for (i = 0; i < MIN (self->n_known, N_KNOWN) && known == NULL; i++)
			if (memcmp (self->known[i].source, source, sizeof self->known[i].source) == 0)
				known = &self->known[i];
		if (known == NULL || known->n_way != 3)
			return 0.0f;
		/* how far the corner is from the straight line */
		{
			const gfloat a = distance3 (known->way[0], known->way[1]);
			const gfloat c = distance3 (known->way[1], known->way[2]);
			const gfloat half = 0.5f * (a + c + length);

			far = 2.0f * sqrtf (MAX (half * (half - a) * (half - c) * (half - length), 0.0f)) / length;
		}
		return MAX (0.5f - 0.5f * far / TWILIGHT, 0.0f);
	}
	far = nearest_edge (self, source, &along);
	for (b = 0; b < LRG_AIR_N_BANDS && far < BESIDE; b++)
	{
		const gfloat rest = length - along;
		const gfloat detour = sqrtf (along * along + far * far) + sqrtf (rest * rest + far * far) - length;

		/* the zone of long waves is wider than what was looked at */
		out_loss[b] = beside_loss (detour, SPEED / lrg_air_band_frequency (b)) * MIN ((BESIDE - far) / (0.4f * BESIDE), 1.0f);
	}
	return MIN (0.5f + 0.5f * far / TWILIGHT, 1.0f);
}

/* The room of a place, or of one close by: a cell that a wall cuts may have no
 * number.  What the place sees comes first, or it could be the other side. */
static guint
room_of (LrgAirSnapshot *snap,
         const gfloat   *point)
{
	guint room = lrg_air_snapshot_get_room_at (snap, point);
	guint i;

	for (i = 0; i < 36 && room == 0; i++)
	{
		const gfloat step = i % 18u < 6 ? 0.15f : i % 18u < 12 ? 0.3f : 0.6f;
		gfloat       q[3] = { point[0], point[1], point[2] };

		q[i % 6u / 2u] += i & 1u ? step : -step;
		if (i >= 18 || sees (snap, point, q))
			room = lrg_air_snapshot_get_room_at (snap, q);
	}
	return room;
}

/* ==========================================================================
 * Along a room
 * ========================================================================== */

/* The level at one place of a long room against its mean, by the diffusion
 * equation for sound in rooms (Picaut, Simon and Polack, 1997): it spreads with
 * D = c l / 3, l being the mean free path, and is swallowed on the way, so it
 * falls by cosh ((L - x) / d) with d^2 = D / rate. */
static void
along_room (LrgAirPaths *self,
            guint        id,
            gfloat       x,
            gfloat      *out)
{
	const LrgAirRoom *room = lrg_air_snapshot_find_room (self->snapshot, id);
	gfloat            open = 0.0f;
	gfloat            length;
	guint             b;
	guint             i;

	if (room == NULL || room->outside || x <= 0.0f)
		return;
	for (i = 0; i < lrg_air_snapshot_get_n_openings (self->snapshot); i++)
	{
		const LrgAirOpening *o = lrg_air_snapshot_get_opening (self->snapshot, i);

		if (o->room_a == id || o->room_b == id)
			open += o->area;
	}
	length = MAX (hypotf (room->max[0] - room->min[0], room->max[2] - room->min[2]), room->max[1] - room->min[1]);
	x = MIN (x, length);
	for (b = 0; b < LRG_AIR_N_BANDS; b++)
	{
		const gfloat surface = MAX (room->surface, 0.1f);
		const gfloat takes = -surface * logf (1.0f - MIN (room->absorption[b] / surface, 0.99f)) + open
		                     + 4.0f * self->air[b] * 0.23026f * room->volume;
		const gfloat rate = SPEED * takes / (4.0f * MAX (room->volume, 0.05f));
		const gfloat spread = SPEED * 4.0f * room->volume / surface / 3.0f;
		const gfloat d = sqrtf (spread / MAX (rate, 1e-3f));
		const gfloat l = MIN (length / d, 30.0f);

		/* nearer than the mean free path it says too much: what is louder
		 * there comes first, and is counted by itself */
		out[b] *= MIN (l * coshf (l * (1.0f - x / length)) / sinhf (l), 1.0f);
	}
}

void
_lrg_air_paths_get_spread (LrgAirPaths  *self,
                           const gfloat *source,
                           gfloat       *out)
{
	const Known *known = NULL;
	LrgAirPath   path;
	guint        rooms[MAX_POINTS];
	gfloat       far[MAX_POINTS];
	guint        n = 0;
	guint        i;
	guint        b;

	for (b = 0; b < LRG_AIR_N_BANDS; b++)
		out[b] = 1.0f;
	if (!lrg_air_paths_find (self, source, &path))
		return;
	for (i = 0; i < MIN (self->n_known, N_KNOWN) && known == NULL; i++)
		if (memcmp (self->known[i].source, source, sizeof self->known[i].source) == 0)
			known = &self->known[i];
	for (i = 0; known != NULL && i + 1u < known->n_way; i++)
	{
		const gfloat *a = known->way[i];
		const gfloat *c = known->way[i + 1u];
		const gfloat  length = distance3 (a, c);
		const guint   steps = MAX ((guint) (length / 0.25f), 1u);
		guint         s;

		for (s = 0; s < steps; s++)
		{
			const gfloat t = ((gfloat) s + 0.5f) / (gfloat) steps;
			const gfloat p[3] = { a[0] + (c[0] - a[0]) * t, a[1] + (c[1] - a[1]) * t, a[2] + (c[2] - a[2]) * t };
			const guint  here = room_of (self->snapshot, p);
			guint        r;

			/* all that lies in a room together: a way along a door frame
			 * goes in and out, and from the other end it is the same */
			for (r = 0; r < n && rooms[r] != here; r++)
				;
			if (here == 0 || r == MAX_POINTS)
				continue;
			if (r == n)
			{
				rooms[n] = here;
				far[n++] = 0.0f;
			}
			far[r] += length / (gfloat) steps;
		}
	}
	for (i = 0; i < n; i++)
		along_room (self, rooms[i], far[i], out);
}

/* ==========================================================================
 * Echoes
 * ========================================================================== */

static gint
by_loudness (gconstpointer a,
             gconstpointer b)
{
	const LrgAirEcho *x = a;
	const LrgAirEcho *y = b;
	const gfloat      lx = x->loss[4] + 20.0f * log10f (x->length);
	const gfloat      ly = y->loss[4] + 20.0f * log10f (y->length);

	return (lx > ly) - (lx < ly);
}

guint
lrg_air_paths_find_echoes (LrgAirPaths  *self,
                           const gfloat *source,
                           LrgAirEcho   *out,
                           guint         max)
{
	gfloat     planes[28][4];
	guint      n_planes = 0;
	LrgAirEcho found[28];
	guint      n = 0;
	guint      i;
	guint      b;
	guint      k;

	g_return_val_if_fail (LRG_IS_AIR_PATHS (self), 0);
	g_return_val_if_fail (source != NULL && out != NULL && self->has_listener, 0);

	/* flat surfaces around the two */
	for (i = 0; i < 28; i++)
	{
		const gfloat *from = i < 14 ? self->listener : source;
		const guint   j = i % 14u;
		gfloat        d[3] = { 0.0f, 0.0f, 0.0f };
		gfloat        offset;
		LrgAirHit     hit;

		if (j < 6)
			d[j / 2u] = j & 1u ? 1.0f : -1.0f;
		else
			for (k = 0; k < 3; k++)
				d[k] = (j - 6u) >> k & 1u ? 1.0f : -1.0f;
		if (!lrg_air_snapshot_trace (self->snapshot, from, d, 40.0f, &hit))
			continue;
		offset = hit.normal[0] * hit.position[0] + hit.normal[1] * hit.position[1] + hit.normal[2] * hit.position[2];
		for (k = 0; k < n_planes; k++)
			if (planes[k][0] * hit.normal[0] + planes[k][1] * hit.normal[1] + planes[k][2] * hit.normal[2] > 0.99f
			    && fabsf (planes[k][3] - offset) < 0.05f)
				break;
		if (k < n_planes)
			continue;
		memcpy (planes[n_planes], hit.normal, 3 * sizeof (gfloat));
		planes[n_planes++][3] = offset;
	}
	for (i = 0; i < n_planes; i++)
	{
		const gfloat   *plane = planes[i];
		const gfloat    ds = plane[0] * source[0] + plane[1] * source[1] + plane[2] * source[2] - plane[3];
		const gfloat    dl = plane[0] * self->listener[0] + plane[1] * self->listener[1] + plane[2] * self->listener[2] - plane[3];
		LrgAirMaterial *material;
		LrgAirEcho     *echo = &found[n];
		LrgAirHit       hit;
		gfloat          image[3];
		gfloat          point[3];

		if (ds <= 0.01f || dl <= 0.01f)
			continue;
		for (k = 0; k < 3; k++)
			image[k] = source[k] - 2.0f * ds * plane[k];
		echo->length = distance3 (image, self->listener);
		direction (self->listener, image, echo->toward);
		if (!lrg_air_snapshot_trace (self->snapshot, self->listener, echo->toward, echo->length, &hit))
			continue;
		/* it has to be that surface, and to see the source */
		if (fabsf (plane[0] * hit.position[0] + plane[1] * hit.position[1] + plane[2] * hit.position[2] - plane[3]) > 0.03f
		    || hit.normal[0] * plane[0] + hit.normal[1] * plane[1] + hit.normal[2] * plane[2] < 0.98f)
			continue;
		for (k = 0; k < 3; k++)
			point[k] = hit.position[k] + hit.normal[k] * 5e-3f;
		if (!sees (self->snapshot, point, source))
			continue;
		direction (source, hit.position, echo->away);
		material = lrg_air_snapshot_get_material (self->snapshot, hit.material);
		for (b = 0; b < LRG_AIR_N_BANDS; b++)
		{
			gfloat stays = 1.0f;

			if (material != NULL)
				stays = lrg_air_material_get_reflection (material, b) * (1.0f - lrg_air_material_get_scattering (material, b));
			echo->loss[b] = self->air[b] * echo->length - 10.0f * log10f (MAX (stays, 1e-6f));
		}
		n++;
	}
	qsort (found, n, sizeof found[0], by_loudness);
	n = MIN (n, max);
	memcpy (out, found, n * sizeof found[0]);
	return n;
}

/* ==========================================================================
 * Rooms
 * ========================================================================== */

/* The room on the side of a surface that @n points to.  Rooms are kept in cells
 * twice as large as the finest, and one that a wall cuts belongs to one side:
 * look a little further in. */
static guint
room_beside (LrgAirSnapshot *snap,
             const gfloat   *surface,
             const gfloat   *n,
             gfloat          sign)
{
	gfloat close[3];
	gfloat further[3];
	guint  k;

	for (k = 0; k < 3; k++)
	{
		close[k] = surface[k] + sign * n[k] * 0.02f * snap->cell;
		further[k] = surface[k] + sign * n[k] * 2.0f * snap->cell;
	}
	return lrg_air_snapshot_get_room_at (snap, sees (snap, close, further) ? further : close);
}

/* What is behind the walls of a room, by rays from places in it: they meet its
 * walls evenly, so each stands for the same share of them.  Kept until the
 * room changes. */
static const GArray *
walls_of (LrgAirPaths *self,
          guint        id)
{
	LrgAirSnapshot   *snap = self->snapshot;
	const LrgAirRoom *room = lrg_air_snapshot_find_room (snap, id);
	GArray           *joints = g_hash_table_lookup (self->walls, GUINT_TO_POINTER (id));
	g_autoptr(GRand)  rand = NULL;
	guint             rays = 0;
	guint             tries;
	guint             i;
	guint             b;

	if (joints != NULL)
		return joints;
	joints = g_array_new (FALSE, TRUE, sizeof (WallJoint));
	g_hash_table_insert (self->walls, GUINT_TO_POINTER (id), joints);
	if (room == NULL || room->outside)
		return joints;
	rand = g_rand_new_with_seed (id);
	for (tries = 0; tries < 12u * WALL_RAYS && rays < WALL_RAYS; tries++)
	{
		LrgAirHit hit;
		gfloat    passes[LRG_AIR_N_BANDS];
		gfloat    p[3];
		gfloat    d[3];
		gfloat    q[3];
		gfloat    z;
		gfloat    a;
		guint     other;
		guint     k;

		for (k = 0; k < 3; k++)
			p[k] = (gfloat) g_rand_double_range (rand, room->min[k], room->max[k]);
		if (lrg_air_snapshot_get_room_at (snap, p) != id)
			continue;
		z = (gfloat) g_rand_double_range (rand, -1.0, 1.0);
		a = (gfloat) g_rand_double_range (rand, 0.0, 2.0 * G_PI);
		d[0] = sqrtf (1.0f - z * z) * cosf (a);
		d[1] = z;
		d[2] = sqrtf (1.0f - z * z) * sinf (a);
		if (!lrg_air_snapshot_trace (snap, p, d, 100.0f, &hit))
			continue;
		/* through a door into the next room and to its wall */
		if (room_beside (snap, hit.position, hit.normal, 1.0f) != id)
			continue;
		rays++;
		if (!behind_wall (snap, &hit, d, THICKEST, q, passes))
			continue;
		other = room_beside (snap, q, hit.normal, -1.0f);
		if (other == 0 || other == id)
			continue;
		for (i = 0; i < joints->len; i++)
			if (g_array_index (joints, WallJoint, i).b == other)
				break;
		if (i == joints->len)
		{
			WallJoint joint;

			memset (&joint, 0, sizeof joint);
			joint.b = other;
			g_array_append_val (joints, joint);
		}
		for (b = 0; b < LRG_AIR_N_BANDS; b++)
			g_array_index (joints, WallJoint, i).area[b] += room->surface * passes[b];
	}
	for (i = 0; i < joints->len; i++)
		for (b = 0; b < LRG_AIR_N_BANDS; b++)
			g_array_index (joints, WallJoint, i).area[b] /= (gfloat) MAX (rays, 1u);
	return joints;
}

/* Whether an opening of @room counts: a town has hundreds that lead outside,
 * and only those near the two matter. */
static gboolean
is_near_enough (LrgAirPaths         *self,
                const LrgAirOpening *o,
                guint                room,
                const gfloat        *source)
{
	const LrgAirRoom *r = lrg_air_snapshot_find_room (self->snapshot, room);

	return r == NULL || !r->outside || distance3 (o->center, source) < NEAR_DOORS || distance3 (o->center, self->listener) < NEAR_DOORS;
}

typedef struct
{
	guint    a;
	guint    b;
	gboolean wall;          /* @a is the room it was found from */
	gfloat   area[LRG_AIR_N_BANDS];
} Flow;

static guint
number_of (const guint *rooms,
           guint        n,
           guint        id)
{
	guint i;

	for (i = 0; i < n; i++)
		if (rooms[i] == id)
			return i;
	return G_MAXUINT;
}

/* What the walls of the solver swallow in each room. */
static void
find_solver_walls (LrgAirPaths *self)
{
	LrgAirSnapshot *snap = self->snapshot;
	const gfloat    face = 4.0f * snap->cell * snap->cell;
	gfloat          share[256][LRG_AIR_N_BANDS];
	gsize           page;
	guint           i;
	guint           b;

	self->solver = g_hash_table_new_full (NULL, NULL, NULL, g_free);
	memset (share, 0, sizeof share);
	for (i = 0; i < snap->materials->len && i < 255u; i++)
		for (b = 0; b < LRG_AIR_N_BANDS; b++)
			share[i + 1u][b] = _lrg_air_wave_wall_absorption (g_ptr_array_index (snap->materials, i), lrg_air_band_frequency (b));
	for (page = 0; page < air_n_pages (snap->n); page++)
	{
		const GArray *shares = snap->pages[page]->shares;

		for (i = 0; shares != NULL && i < shares->len; i++)
		{
			const AirRoomShare *room = &g_array_index (shares, AirRoomShare, i);
			gfloat             *sum = g_hash_table_lookup (self->solver, GUINT_TO_POINTER ((guint) room->room));
			guint               w;

			if (sum == NULL)
			{
				sum = g_new0 (gfloat, LRG_AIR_N_BANDS);
				g_hash_table_insert (self->solver, GUINT_TO_POINTER ((guint) room->room), sum);
			}
			for (w = 0; w < room->walls->len; w++)
			{
				const AirWallShare *wall = &g_array_index (room->walls, AirWallShare, w);

				for (b = 0; b < LRG_AIR_N_BANDS; b++)
					sum[b] += wall->area * face * share[wall->material][b];
			}
		}
	}
}

/* How much of what a place gives off goes straight through an opening of its
 * room, and, which is the same, how much of the sound behind it a place gets
 * straight from there: the opening as a lamp, area cos / (4 pi d^2).  From
 * @outside, where nothing else is left of it, also round a corner: 13 dB less,
 * as over an edge with a Fresnel number of 1. */
static gfloat
through_opening (LrgAirSnapshot      *snap,
                 const LrgAirOpening *o,
                 const gfloat        *point,
                 gboolean             outside)
{
	const gfloat d = MAX (distance3 (o->center, point), 0.3f);
	gfloat       facing = 0.0f;
	gfloat       hidden = 1.0f;
	gfloat       q[3];
	guint        k;

	for (k = 0; k < 3; k++)
	{
		facing += o->normal[k] * (point[k] - o->center[k]) / d;
		q[k] = o->center[k] + (point[k] - o->center[k]) * MIN (0.15f / d, 0.5f);
	}
	if (!sees (snap, q, point))
		hidden = outside ? 0.05f : 0.0f;
	return hidden * MIN (o->area * MAX (fabsf (facing), 0.15f) / (4.0f * (gfloat) G_PI * d * d), 0.5f);
}

/* What a square metre of a room's walls gets of what is given off at a place
 * outside, 1 / (4 pi d^2); half the walls face it, and those at a slant. */
static gfloat
from_room (LrgAirSnapshot *snap,
           guint           id,
           const gfloat   *point)
{
	const LrgAirRoom *room = lrg_air_snapshot_find_room (snap, id);
	gfloat            d2 = 0.0f;
	guint             k;

	for (k = 0; k < 3 && room != NULL; k++)
	{
		const gfloat d = MAX (MAX (room->min[k] - point[k], point[k] - room->max[k]), 0.0f);

		d2 += d * d;
	}
	return 0.25f / (4.0f * (gfloat) G_PI * MAX (d2, 1.0f));
}

/* Bands @first to @last; @waves: with the walls the solver has. */
static void
work_out_decay (LrgAirPaths  *self,
                const gfloat *source,
                gboolean      through_walls,
                gboolean      waves,
                guint         first,
                guint         last,
                gfloat        bin,
                guint         n_bins,
                gfloat       *out)
{
	LrgAirSnapshot   *snap;
	g_autoptr(GArray) flows = NULL;
	LrgAirPath        path;
	guint             rooms[MAX_ROOMS];
	gfloat            loss[MAX_ROOMS][LRG_AIR_N_BANDS];     /* m2 */
	gfloat            volume[MAX_ROOMS];
	gboolean          open_air[MAX_ROOMS];                  /* sound there goes away: nothing stays */
	gfloat            energy[MAX_ROOMS];
	gfloat            into[MAX_ROOMS];
	gfloat            leaves[MAX_ROOMS];
	gfloat            light[MAX_ROOMS];                     /* @shine, and what comes through walls */
	gfloat            shine[MAX_ROOMS];                     /* of each room, through an opening, at the listener */
	gfloat            given[MAX_ROOMS];                     /* what the source gives each straight, of 1 */
	gfloat            delay;
	gfloat            all_given = 0.0f;
	guint             n = 0;
	guint             from;
	guint             to;
	guint             b;
	guint             i;
	guint             k;
	guint             steps;
	guint             here;
	gfloat            dt;

	memset (out, 0, (gsize) (last - first + 1u) * n_bins * sizeof (gfloat));
	if (waves && self->solver == NULL)
		find_solver_walls (self);
	snap = self->snapshot;
	from = room_of (snap, source);
	to = room_of (snap, self->listener);
	if (from == 0 || to == 0 || n_bins == 0)
		return;

	/* the two rooms and those around them, joined ones first */
	rooms[n++] = from;
	if (to != from)
		rooms[n++] = to;
	flows = g_array_new (FALSE, FALSE, sizeof (Flow));
	for (k = 0; k < n; k++)
	{
		for (i = 0; i < lrg_air_snapshot_get_n_openings (snap) && n < MAX_ROOMS; i++)
		{
			const LrgAirOpening *o = lrg_air_snapshot_get_opening (snap, i);
			const guint          other = o->room_a == rooms[k] ? o->room_b : o->room_b == rooms[k] ? o->room_a : 0;

			if (other != 0 && number_of (rooms, n, other) == G_MAXUINT && is_near_enough (self, o, rooms[k], source))
				rooms[n++] = other;
		}
		if (through_walls)
		{
			const GArray *walls = walls_of (self, rooms[k]);

			for (i = 0; i < walls->len && n < MAX_ROOMS; i++)
			{
				const guint other = g_array_index (walls, WallJoint, i).b;

				if (number_of (rooms, n, other) == G_MAXUINT)
					rooms[n++] = other;
			}
		}
	}
	for (i = 0; i < n; i++)
	{
		const LrgAirRoom *room = lrg_air_snapshot_find_room (snap, rooms[i]);
		const gfloat      surface = room != NULL ? MAX (room->surface, 0.1f) : 1.0f;
		gfloat            open = 0.0f;

		volume[i] = room != NULL ? MAX (room->volume, 0.05f) : 1.0f;
		if (room != NULL && room->outside)
			/* the sides that are open: what goes there is gone */
			open = (room->max[0] - room->min[0]) * (room->max[1] - room->min[1])
			       + 2.0f * (room->max[1] - room->min[1]) * (room->max[0] - room->min[0] + room->max[2] - room->min[2]);
		for (b = 0; b < LRG_AIR_N_BANDS; b++)
		{
			const gfloat *other = waves ? g_hash_table_lookup (self->solver, GUINT_TO_POINTER (rooms[i])) : NULL;
			const gfloat  share = room != NULL ? MIN ((other != NULL ? other[b] : room->absorption[b]) / surface, 0.99f) : 0.0f;

			/* Eyring, and the air as if it were wall: 4 m V */
			loss[i][b] = -surface * logf (1.0f - share) + open
			             + (waves ? 0.0f : 4.0f * self->air[b] * 0.23026f * volume[i]);
		}
		open_air[i] = room != NULL && room->outside;
		shine[i] = 0.0f;
		given[i] = 0.0f;
	}
	for (i = 0; i < lrg_air_snapshot_get_n_openings (snap); i++)
	{
		const LrgAirOpening *o = lrg_air_snapshot_get_opening (snap, i);
		Flow                 flow;

		flow.wall = FALSE;
		flow.a = number_of (rooms, n, o->room_a);
		flow.b = number_of (rooms, n, o->room_b);
		if (flow.a == G_MAXUINT || flow.b == G_MAXUINT)
			continue;
		for (b = 0; b < LRG_AIR_N_BANDS; b++)
			flow.area[b] = o->area;
		g_array_append_val (flows, flow);
		if (o->room_a == to || o->room_b == to)
			shine[o->room_a == to ? flow.b : flow.a] += through_opening (snap, o, self->listener, open_air[number_of (rooms, n, to)]);
		if (o->room_a == from || o->room_b == from)
			given[o->room_a == from ? flow.b : flow.a] += through_opening (snap, o, source, open_air[0]);
	}
	for (k = 0; k < n && through_walls; k++)
	{
		const GArray *walls = walls_of (self, rooms[k]);

		for (i = 0; i < walls->len; i++)
		{
			const WallJoint  *j = &g_array_index (walls, WallJoint, i);
			const LrgAirRoom *other = lrg_air_snapshot_find_room (snap, j->b);
			Flow              flow;

			flow.wall = TRUE;
			flow.a = k;
			flow.b = number_of (rooms, n, j->b);
			if (flow.b == G_MAXUINT)
				continue;
			/* seen from both sides it is the same wall: half from each */
			for (b = 0; b < LRG_AIR_N_BANDS; b++)
				flow.area[b] = j->area[b] * (other != NULL && !other->outside ? 0.5f : 1.0f);
			g_array_append_val (flows, flow);
		}
	}

	for (k = 1; k < n; k++)
		all_given += given[k];
	for (k = 1; k < n && all_given > 0.8f; k++)
		given[k] *= 0.8f / all_given;
	all_given = MIN (all_given, 0.8f);
	here = number_of (rooms, n, to);
	delay = lrg_air_paths_find (self, source, &path) ? path.length / SPEED : distance3 (source, self->listener) / SPEED;
	steps = MAX ((guint) ceilf (bin / 0.001f), 1u);
	dt = bin / (gfloat) steps;
	for (b = first; b <= last; b++)
	{
		const gfloat rate = SPEED / 4.0f;
		gfloat       t = 0.0f;

		/* |H|^2 of a click: 16 pi / A in all, falling at c A / 4 V */
		for (k = 0; k < n; k++)
			energy[k] = open_air[k] ? 0.0f : (k == 0 ? 1.0f - all_given : given[k]) * 4.0f * (gfloat) G_PI * SPEED / volume[k];
		/* through walls to and from the open: each as an opening as large as
		 * what it lets through */
		for (k = 0; k < n; k++)
			light[k] = shine[k];
		for (i = 0; i < flows->len; i++)
		{
			const Flow *flow = &g_array_index (flows, Flow, i);

			if (!flow->wall || !open_air[flow->b] || open_air[flow->a])
				continue;
			if (flow->b == 0)
				energy[flow->a] += from_room (snap, rooms[flow->a], source) * flow->area[b] * 4.0f * (gfloat) G_PI * SPEED / volume[flow->a];
			if (flow->b == here)
				light[flow->a] += from_room (snap, rooms[flow->a], self->listener) * flow->area[b];
		}
		for (k = 0; k < n; k++)
			leaves[k] = loss[k][b];
		for (i = 0; i < flows->len; i++)
		{
			const Flow *flow = &g_array_index (flows, Flow, i);

			leaves[flow->a] += flow->area[b];
			leaves[flow->b] += flow->area[b];
		}
		for (i = 0; ; )
		{
			gfloat  sum = energy[here];
			gfloat  part = dt;
			guint   f;

			for (k = 0; k < n; k++)
				sum += light[k] * energy[k];
			if (t >= delay)
			{
				out[(gsize) (b - first) * n_bins + i / steps] += sum / (gfloat) steps;
				if (++i >= n_bins * steps)
					break;
			}
			else
				part = MIN (dt, delay - t + 1e-6f);
			memset (into, 0, sizeof into);
			for (f = 0; f < flows->len; f++)
			{
				const Flow *flow = &g_array_index (flows, Flow, f);

				into[flow->a] += flow->area[b] * energy[flow->b];
				into[flow->b] += flow->area[b] * energy[flow->a];
			}
			for (k = 0; k < n; k++)
			{
				const gfloat q = part * rate / volume[k];

				/* implicit in what leaves, so that a cupboard is stable */
				energy[k] = open_air[k] ? 0.0f : (energy[k] + q * into[k]) / (1.0f + q * leaves[k]);
			}
			t += part;
		}
	}
}

void
lrg_air_paths_get_decay (LrgAirPaths  *self,
                         const gfloat *source,
                         gboolean      through_walls,
                         gfloat        bin,
                         guint         n_bins,
                         gfloat       *out)
{
	g_return_if_fail (LRG_IS_AIR_PATHS (self));
	g_return_if_fail (source != NULL && out != NULL && bin > 0.0f && self->has_listener);
	work_out_decay (self, source, through_walls, FALSE, 0, LRG_AIR_N_BANDS - 1u, bin, n_bins, out);
}

void
_lrg_air_paths_get_decay_of_waves (LrgAirPaths  *self,
                                   const gfloat *source,
                                   guint         n_bands,
                                   gfloat        bin,
                                   guint         n_bins,
                                   gfloat       *out)
{
	work_out_decay (self, source, FALSE, TRUE, 0, n_bands - 1u, bin, n_bins, out);
}
