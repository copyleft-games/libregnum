/* lrg-air-responses.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgAirResponses.  A run from one place gives the responses to up to 64
 * others, and by reciprocity from them.  In sight the direct sound is taken
 * out: a second run in empty space, on the same cells, is subtracted, so what
 * is kept is the room alone, and a place also has a response to itself.
 *
 * Kept is the part the cells carry, at a low rate, in blocks of 32 samples
 * with a common exponent: 2000 bytes for a second to 707 Hz.  What is above is
 * noise that follows the envelope of the highest octave of the waves, times
 * what LrgAirPaths says that rooms, air and corners take from each octave
 * more than from that one.
 */

#include "config.h"

#include <glib/gstdio.h>
#include <math.h>
#include <string.h>

#include "lrg-air-convolver-private.h"
#include "lrg-air-grid-private.h"
#include "lrg-air-responses-private.h"
#include "lrg-air-wave-private.h"

#define SPEED        343.2f
#define EDGE         88.388f      /* Hz, the upper end of the octave of 62.5 */
#define MAX_WAVE     4u           /* octaves waves are kept for */
#define TRUSTED      2u           /* octaves the walls of the solver are right in, whatever they are of */
#define SEEN         6u           /* places around a point that are looked at */
#define PACK         32u
#define MAX_STATES   6u           /* sets of doors kept for a place */
#define MAX_HOLES    64u
#define NOISE        131072u      /* samples */
#define LIVE_BYTES   (64u << 20)  /* of what was worked out while playing: some 400 places at 25 cm */
#define BEND_TIME    0.012f       /* s: what comes later has gone many ways */
#define BEND_FROM    354.0f       /* Hz: below, waves go round corners as if there were none */
/* What a place has more or less in the highest octave of the waves than rooms
 * and ways alone would give it is a matter of a few modes.  In the octaves above
 * this much of it is left, in decibels: by waves worked out to 2.8 kHz between
 * 60 pairs of places in the flat, furnished and bare (docs/modules/air/sound.org).
 * Taking all of it made small rooms 4 dB too loud at 1 kHz. */
#define CARRIED      0.5f
/* And with two octaves, a handful of modes, this much of what the lower one has
 * more of it than the higher one, which is why it is less: 63 Hz is a guess in
 * every table. */
#define CARRIED_LOW  0.3f
/* and this much more of both in the very next octave */
#define CARRIED_NEXT 0.2f

/* ==========================================================================
 * Types
 * ========================================================================== */

/* An opening as it was: middle and area. */
typedef struct
{
	gfloat at[3];
	gfloat area;
} Hole;

/* What one run found out, and what the place was like then. */
typedef struct
{
	guint    id;
	guint    place;
	guint    bands;           /* octaves the waves carry */
	gfloat   room[2];         /* volume and surface of its room */
	GArray  *holes;           /* Hole */
	gfloat   reach;
	guint64  serial;          /* the number of the snapshot @valid was found with */
	gboolean valid;
	guint64  used;
	gboolean live;            /* made while playing: goes when there are too many */
	gsize    bytes;           /* what its responses take when they are in use */
} Run;

typedef struct
{
	guint    run;
	guint    bands;
	gboolean in_sight;
	gfloat   model[LRG_AIR_N_BANDS];     /* what the paths said, all energy */
	guint    n;                          /* samples */
	guint8  *data;                       /* per block an exponent and PACK signed bytes */
	/* made when it is first used */
	gfloat  *low;
	gfloat   octave[MAX_WAVE];           /* energy in each */
	gfloat   tail[MAX_WAVE];             /* of each at the end, |H|^2 a second */
	gfloat  *envelope;                   /* of the highest, |H|^2 a second, for each ms from the first arrival */
	guint    n_envelope;
} Pair;

struct _LrgAirResponses
{
	GObject     parent_instance;

	GMutex      lock;
	GArray     *places;       /* gfloat[3] */
	GPtrArray  *runs;         /* Run */
	GHashTable *pairs;        /* guint64 -> GPtrArray of Pair */
	guint       next_run;
	guint64     stamp;
	guint64     uses;
	gsize       live_bytes;   /* the most that is kept of what was made live */
};

G_DEFINE_FINAL_TYPE (LrgAirResponses, lrg_air_responses, G_TYPE_OBJECT)

static void
run_free (gpointer data)
{
	Run *run = data;

	g_array_unref (run->holes);
	g_free (run);
}

static void
pair_free (gpointer data)
{
	Pair *pair = data;

	g_free (pair->data);
	g_free (pair->low);
	g_free (pair->envelope);
	g_free (pair);
}

static void
pairs_free (gpointer data)
{
	g_ptr_array_unref (data);
}

static guint64
key_of (guint a,
        guint b)
{
	return (guint64) MIN (a, b) << 32 | MAX (a, b);
}

static gfloat
top_of (guint bands)
{
	return bands > 0 ? EDGE * (gfloat) (1u << (bands - 1u)) : 0.0f;
}

/* The rate waves of so many octaves are kept at. */
static gfloat
rate_of (guint bands)
{
	return 2.8284f * top_of (bands);
}

static gfloat
lead_of (guint bands)
{
	return bands > 0 ? 1.2f / top_of (bands) : 0.0f;
}

static guint
bands_of_cell (gfloat cell)
{
	const gfloat highest = SPEED / (6.0f * cell);
	guint        bands = 0;

	while (bands < MAX_WAVE && EDGE * (gfloat) (1u << bands) <= highest * 1.01f)
		bands++;
	return bands;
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

static void
lrg_air_responses_finalize (GObject *object)
{
	LrgAirResponses *self = LRG_AIR_RESPONSES (object);

	g_array_unref (self->places);
	g_ptr_array_unref (self->runs);
	g_hash_table_unref (self->pairs);
	g_mutex_clear (&self->lock);
	G_OBJECT_CLASS (lrg_air_responses_parent_class)->finalize (object);
}

static void
lrg_air_responses_class_init (LrgAirResponsesClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_air_responses_finalize;
}

static void
lrg_air_responses_init (LrgAirResponses *self)
{
	g_mutex_init (&self->lock);
	self->places = g_array_new (FALSE, FALSE, 3 * sizeof (gfloat));
	self->runs = g_ptr_array_new_with_free_func (run_free);
	self->pairs = g_hash_table_new_full (g_int64_hash, g_int64_equal, g_free, pairs_free);
	self->next_run = 1;
	self->stamp = 1;
	self->live_bytes = LIVE_BYTES;
}

LrgAirResponses *
lrg_air_responses_new (void)
{
	return g_object_new (LRG_TYPE_AIR_RESPONSES, NULL);
}

/* ==========================================================================
 * Places
 * ========================================================================== */

static const gfloat *
place_at (LrgAirResponses *self,
          guint            place)
{
	return (const gfloat *) (void *) self->places->data + 3u * place;
}

guint
lrg_air_responses_add_place (LrgAirResponses *self,
                             const gfloat    *point)
{
	guint number;

	g_return_val_if_fail (LRG_IS_AIR_RESPONSES (self) && point != NULL, G_MAXUINT);
	g_return_val_if_fail (isfinite (point[0]) && isfinite (point[1]) && isfinite (point[2]), G_MAXUINT);

	g_mutex_lock (&self->lock);
	g_array_append_vals (self->places, point, 1);
	number = self->places->len - 1u;
	self->stamp++;
	g_mutex_unlock (&self->lock);
	return number;
}

guint
lrg_air_responses_get_n_places (LrgAirResponses *self)
{
	guint n;

	g_return_val_if_fail (LRG_IS_AIR_RESPONSES (self), 0);
	g_mutex_lock (&self->lock);
	n = self->places->len;
	g_mutex_unlock (&self->lock);
	return n;
}

gboolean
lrg_air_responses_get_place (LrgAirResponses *self,
                             guint            place,
                             gfloat          *out)
{
	gboolean found;

	g_return_val_if_fail (LRG_IS_AIR_RESPONSES (self) && out != NULL, FALSE);
	g_mutex_lock (&self->lock);
	found = place < self->places->len;
	if (found)
		memcpy (out, place_at (self, place), 3 * sizeof (gfloat));
	g_mutex_unlock (&self->lock);
	return found;
}

/* Up to @max places @point sees, nearest first, with their distances. */
static guint
find_places (LrgAirResponses *self,
             LrgAirSnapshot  *snap,
             const gfloat    *point,
             gfloat           radius,
             guint           *out,
             gfloat          *out_far,
             guint            max)
{
	guint  near_n = 0;
	guint  near_id[12];
	gfloat near_far[12];
	guint  n = 0;
	guint  i;
	guint  k;

	g_mutex_lock (&self->lock);
	for (i = 0; i < self->places->len; i++)
	{
		const gfloat far = distance3 (point, place_at (self, i));

		if (far > radius || (near_n == G_N_ELEMENTS (near_id) && far >= near_far[near_n - 1u]))
			continue;
		k = MIN (near_n, (guint) G_N_ELEMENTS (near_id) - 1u);
		for (; k > 0 && near_far[k - 1u] > far; k--)
		{
			near_far[k] = near_far[k - 1u];
			near_id[k] = near_id[k - 1u];
		}
		near_far[k] = far;
		near_id[k] = i;
		near_n = MIN (near_n + 1u, (guint) G_N_ELEMENTS (near_id));
	}
	g_mutex_unlock (&self->lock);
	for (i = 0; i < near_n && n < max; i++)
	{
		gfloat at[3];

		if (!lrg_air_responses_get_place (self, near_id[i], at) || !sees (snap, point, at))
			continue;
		out[n] = near_id[i];
		out_far[n++] = near_far[i];
	}
	return n;
}

gint
_lrg_air_responses_find_place (LrgAirResponses *self,
                               LrgAirSnapshot  *snapshot,
                               const gfloat    *point,
                               gfloat           radius)
{
	guint  place;
	gfloat far;

	return find_places (self, snapshot, point, radius, &place, &far, 1) > 0 ? (gint) place : -1;
}

guint64
_lrg_air_responses_get_stamp (LrgAirResponses *self)
{
	guint64 stamp;

	g_mutex_lock (&self->lock);
	stamp = self->stamp;
	g_mutex_unlock (&self->lock);
	return stamp;
}

/* A place for a head above the floor below @point; FALSE without one or where
 * it is too narrow. */
static gboolean
stand (LrgAirSnapshot *snap,
       const gfloat   *point,
       gfloat         *out)
{
	const gfloat down[3] = { 0.0f, -1.0f, 0.0f };
	const gfloat up[3] = { 0.0f, 1.0f, 0.0f };
	LrgAirHit    floor;
	LrgAirHit    roof;
	gfloat       from[3];
	gfloat       high = 1.6f;
	guint        i;

	if (!lrg_air_snapshot_trace (snap, point, down, 20.0f, &floor) || floor.normal[1] < 0.5f)
		return FALSE;
	memcpy (from, floor.position, sizeof from);
	from[1] += 0.02f;
	if (lrg_air_snapshot_trace (snap, from, up, 3.0f, &roof))
		high = MIN (high, 0.6f * (roof.distance + 0.02f));
	if (high < 0.3f)
		return FALSE;
	memcpy (out, floor.position, 3 * sizeof (gfloat));
	out[1] += high;
	for (i = 0; i < 4; i++)
	{
		const gfloat aside[3] = { i == 0 ? 1.0f : i == 1 ? -1.0f : 0.0f, 0.0f, i == 2 ? 1.0f : i == 3 ? -1.0f : 0.0f };

		if (lrg_air_snapshot_trace (snap, out, aside, 0.25f, NULL))
			return FALSE;
	}
	return TRUE;
}

/* Whether nothing within @spacing sees @point yet. */
static gboolean
is_new (LrgAirResponses *self,
        LrgAirSnapshot  *snap,
        const gfloat    *point,
        gfloat           spacing)
{
	guint  id;
	gfloat far;

	return find_places (self, snap, point, spacing, &id, &far, 1) == 0;
}

guint
lrg_air_responses_add_places (LrgAirResponses *self,
                              LrgAirSnapshot  *snapshot,
                              const gfloat    *center,
                              gfloat           radius,
                              gfloat           spacing)
{
	guint added = 0;
	guint r;
	guint i;
	guint k;

	g_return_val_if_fail (LRG_IS_AIR_RESPONSES (self) && snapshot != NULL, 0);

	if (spacing <= 0.0f)
		spacing = 2.5f;
	/* the openings first: every way goes through them */
	for (i = 0; i < lrg_air_snapshot_get_n_openings (snapshot); i++)
	{
		const LrgAirOpening *o = lrg_air_snapshot_get_opening (snapshot, i);
		gint                 side;

		if (center != NULL && distance3 (o->center, center) > radius)
			continue;
		for (side = -1; side <= 1; side += 2)
		{
			gfloat p[3];
			gfloat q[3];

			for (k = 0; k < 3; k++)
				p[k] = o->center[k] + o->normal[k] * 0.8f * (gfloat) side;
			if (sees (snapshot, o->center, p) && stand (snapshot, p, q) && sees (snapshot, p, q)
			    && is_new (self, snapshot, q, 0.8f))
			{
				lrg_air_responses_add_place (self, q);
				added++;
			}
		}
	}
	for (r = 0; r < lrg_air_snapshot_get_n_rooms (snapshot); r++)
	{
		const LrgAirRoom *room = lrg_air_snapshot_get_room (snapshot, r);
		const gfloat      apart = room->outside ? 2.0f * spacing : spacing;
		const gfloat      step = 0.5f * apart;
		const guint       before = added;
		gfloat            lo[3];
		gfloat            hi[3];
		gfloat            p[3];
		guint             storey;

		memcpy (lo, room->min, sizeof lo);
		memcpy (hi, room->max, sizeof hi);
		if (center != NULL)
			for (k = 0; k < 3; k++)
			{
				lo[k] = MAX (lo[k], center[k] - radius);
				hi[k] = MIN (hi[k], center[k] + radius);
			}
		if (lo[0] >= hi[0] || lo[1] >= hi[1] || lo[2] >= hi[2])
			continue;
		/* a line down from every two metres finds each floor once */
		for (storey = 0; storey < 1u + (guint) ((hi[1] - lo[1]) / 2.0f); storey++)
			for (p[2] = lo[2] + 0.5f * MIN (step, hi[2] - lo[2]); p[2] < hi[2]; p[2] += step)
				for (p[0] = lo[0] + 0.5f * MIN (step, hi[0] - lo[0]); p[0] < hi[0]; p[0] += step)
				{
					gfloat q[3];

					p[1] = MIN (lo[1] + 1.0f + 2.0f * (gfloat) storey, hi[1] - 0.05f);
					if (lrg_air_snapshot_get_room_at (snapshot, p) != room->id || !stand (snapshot, p, q)
					    || lrg_air_snapshot_get_room_at (snapshot, q) != room->id)
						continue;
					if (room->outside)
					{
						/* only where it is heard from inside */
						for (i = 0; i < lrg_air_snapshot_get_n_openings (snapshot); i++)
						{
							const LrgAirOpening *o = lrg_air_snapshot_get_opening (snapshot, i);

							if ((o->room_a == room->id || o->room_b == room->id) && distance3 (o->center, q) < 9.0f)
								break;
						}
						if (i == lrg_air_snapshot_get_n_openings (snapshot))
							continue;
					}
					if (!is_new (self, snapshot, q, 0.8f * apart))
						continue;
					lrg_air_responses_add_place (self, q);
					added++;
				}
		if (added == before && !room->outside && room->volume > 1.0f && center == NULL)
		{
			/* too narrow for the lattice: its middle, if that is air */
			if (lrg_air_snapshot_get_room_at (snapshot, room->center) == room->id && is_new (self, snapshot, room->center, apart))
			{
				lrg_air_responses_add_place (self, room->center);
				added++;
			}
		}
	}
	return added;
}

/* ==========================================================================
 * Doors: whether a run still counts
 * ========================================================================== */

static GArray *
holes_near (LrgAirSnapshot *snap,
            const gfloat   *point,
            gfloat          reach)
{
	GArray *holes = g_array_new (FALSE, FALSE, sizeof (Hole));
	guint   i;

	for (i = 0; i < lrg_air_snapshot_get_n_openings (snap) && holes->len < MAX_HOLES; i++)
	{
		const LrgAirOpening *o = lrg_air_snapshot_get_opening (snap, i);
		Hole                 hole;

		if (reach > 0.0f && distance3 (o->center, point) > reach)
			continue;
		memcpy (hole.at, o->center, sizeof hole.at);
		hole.area = o->area;
		g_array_append_val (holes, hole);
	}
	return holes;
}

/* Each hole of @a in @b, not much larger or smaller. */
static gboolean
holes_in (const GArray *a,
          const GArray *b)
{
	guint i;
	guint k;

	for (i = 0; i < a->len; i++)
	{
		const Hole *x = &g_array_index (a, Hole, i);

		for (k = 0; k < b->len; k++)
		{
			const Hole *y = &g_array_index (b, Hole, k);

			if (distance3 (x->at, y->at) < 0.5f && fabsf (x->area - y->area) < MAX (0.15f, 0.2f * MAX (x->area, y->area)))
				break;
		}
		if (k == b->len)
			return FALSE;
	}
	return TRUE;
}

/* With the lock. */
static gboolean
run_is_valid (LrgAirResponses *self,
              Run             *run,
              LrgAirSnapshot  *snap)
{
	const guint64      serial = _lrg_air_snapshot_get_number (snap);
	const gfloat      *at = place_at (self, run->place);
	g_autoptr(GArray)  holes = NULL;
	const LrgAirRoom  *room;

	if (run->serial == serial)
		return run->valid;
	run->serial = serial;
	holes = holes_near (snap, at, run->reach);
	room = lrg_air_snapshot_find_room (snap, lrg_air_snapshot_get_room_at (snap, at));
	run->valid = room != NULL && fabsf (room->volume - run->room[0]) < 0.08f * run->room[0]
	             && fabsf (room->surface - run->room[1]) < 0.12f * run->room[1] && holes_in (holes, run->holes)
	             && holes_in (run->holes, holes);
	return run->valid;
}

static Run *
find_run (LrgAirResponses *self,
          guint            id)
{
	guint i;

	for (i = 0; i < self->runs->len; i++)
	{
		Run *run = g_ptr_array_index (self->runs, i);

		if (run->id == id)
			return run;
	}
	return NULL;
}

gboolean
lrg_air_responses_is_known (LrgAirResponses *self,
                            LrgAirSnapshot  *snapshot,
                            guint            place,
                            gfloat           cell)
{
	gboolean known = FALSE;
	guint    i;

	g_return_val_if_fail (LRG_IS_AIR_RESPONSES (self) && snapshot != NULL && cell > 0.0f, FALSE);

	g_mutex_lock (&self->lock);
	for (i = 0; i < self->runs->len && !known; i++)
	{
		Run *run = g_ptr_array_index (self->runs, i);

		known = run->place == place && run->bands >= bands_of_cell (cell) && run_is_valid (self, run, snapshot);
	}
	g_mutex_unlock (&self->lock);
	return known;
}

guint
lrg_air_responses_get_n_pairs (LrgAirResponses *self)
{
	GHashTableIter iter;
	gpointer       list;
	guint          n = 0;

	g_return_val_if_fail (LRG_IS_AIR_RESPONSES (self), 0);
	g_mutex_lock (&self->lock);
	g_hash_table_iter_init (&iter, self->pairs);
	while (g_hash_table_iter_next (&iter, NULL, &list))
		n += ((GPtrArray *) list)->len;
	g_mutex_unlock (&self->lock);
	return n;
}

static gsize
packed_size (guint n)
{
	return (gsize) ((n + PACK - 1u) / PACK) * (PACK + 1u);
}

gsize
lrg_air_responses_get_memory (LrgAirResponses *self)
{
	GHashTableIter iter;
	gpointer       value;
	gsize          total = 0;
	guint          i;

	g_return_val_if_fail (LRG_IS_AIR_RESPONSES (self), 0);
	g_mutex_lock (&self->lock);
	g_hash_table_iter_init (&iter, self->pairs);
	while (g_hash_table_iter_next (&iter, NULL, &value))
	{
		GPtrArray *list = value;

		for (i = 0; i < list->len; i++)
		{
			Pair *pair = g_ptr_array_index (list, i);

			total += sizeof *pair + packed_size (pair->n);
			if (pair->low != NULL)
				total += (pair->n + pair->n_envelope) * sizeof (gfloat);
		}
	}
	g_mutex_unlock (&self->lock);
	return total;
}

void
lrg_air_responses_set_live_memory (LrgAirResponses *self,
                                   gsize            bytes)
{
	g_return_if_fail (LRG_IS_AIR_RESPONSES (self));
	g_mutex_lock (&self->lock);
	self->live_bytes = bytes;
	g_mutex_unlock (&self->lock);
}

/* With the lock: takes a run and what it found away. */
static void
drop_run (LrgAirResponses *self,
          guint            id)
{
	GHashTableIter iter;
	gpointer       value;
	guint          i;

	g_hash_table_iter_init (&iter, self->pairs);
	while (g_hash_table_iter_next (&iter, NULL, &value))
	{
		GPtrArray *list = value;

		for (i = list->len; i > 0; i--)
			if (((Pair *) g_ptr_array_index (list, i - 1u))->run == id)
				g_ptr_array_remove_index_fast (list, i - 1u);
		if (list->len == 0)
			g_hash_table_iter_remove (&iter);
	}
	for (i = 0; i < self->runs->len; i++)
		if (((Run *) g_ptr_array_index (self->runs, i))->id == id)
		{
			g_ptr_array_remove_index (self->runs, i);
			break;
		}
}

/* With the lock: what was made while playing takes, and the run of it that is
 * furthest from @point, but for the one with the number @but. */
static gsize
live_bytes (LrgAirResponses *self,
            const gfloat    *point,
            guint            but,
            const Run      **out_run,
            gfloat          *out_far)
{
	gsize total = 0;
	guint i;

	*out_run = NULL;
	*out_far = -1.0f;
	for (i = 0; i < self->runs->len; i++)
	{
		const Run *run = g_ptr_array_index (self->runs, i);
		gfloat     far;

		if (!run->live)
			continue;
		total += run->bytes;
		far = distance3 (place_at (self, run->place), point);
		if (run->id != but && far > *out_far)
		{
			*out_far = far;
			*out_run = run;
		}
	}
	return total;
}

/* With the lock: somebody who runs through a town all day must not fill the
 * memory.  Of what was made while playing, not of what was baked, the runs
 * furthest from the new one go; they are made again when they are needed. */
static void
forget_live (LrgAirResponses *self,
             const Run       *made)
{
	const Run *run;
	gfloat     far;

	while (made->live && live_bytes (self, place_at (self, made->place), made->id, &run, &far) > self->live_bytes && run != NULL)
		drop_run (self, run->id);
}

gboolean
_lrg_air_responses_has_room (LrgAirResponses *self,
                             const gfloat    *point,
                             gfloat           radius)
{
	const Run *run;
	gfloat     far;
	gboolean   room;

	g_mutex_lock (&self->lock);
	room = live_bytes (self, point, 0, &run, &far) < self->live_bytes / 10u * 9u || far > radius;
	g_mutex_unlock (&self->lock);
	return room;
}

static void
add_pair (LrgAirResponses *self,
          guint            a,
          guint            b,
          Pair            *pair)
{
	const guint64 key = key_of (a, b);
	GPtrArray    *list = g_hash_table_lookup (self->pairs, &key);

	if (list == NULL)
	{
		list = g_ptr_array_new_with_free_func (pair_free);
		g_hash_table_insert (self->pairs, g_memdup2 (&key, sizeof key), list);
	}
	g_ptr_array_add (list, pair);
}

/* ==========================================================================
 * Samples in few bytes
 * ========================================================================== */

/* Blocks of a common scale, 2^(-e / 4) of 16: what is quiet at the end of a
 * response is as fine as its beginning. */
static guint8 *
pack (const gfloat *x,
      guint         n)
{
	guint8 *out = g_malloc0 (MAX (packed_size (n), 1u));
	guint   i;
	guint   k;

	for (i = 0; i * PACK < n; i++)
	{
		guint8 *block = out + (gsize) i * (PACK + 1u);
		gfloat  peak = 0.0f;
		gfloat  scale;
		gint    e;

		for (k = 0; k < PACK && i * PACK + k < n; k++)
			peak = MAX (peak, fabsf (x[i * PACK + k]));
		e = peak > 0.0f ? (gint) floorf (-4.0f * log2f (peak / 16.0f)) : 255;
		e = CLAMP (e, 0, 255);
		block[0] = (guint8) e;
		scale = 16.0f * powf (2.0f, -0.25f * (gfloat) e);
		for (k = 0; k < PACK && i * PACK + k < n; k++)
			block[1u + k] = (guint8) (gint8) CLAMP (roundf (x[i * PACK + k] / scale * 127.0f), -127.0f, 127.0f);
	}
	return out;
}

static gfloat *
unpack (const guint8 *data,
        guint         n)
{
	gfloat *out = g_new (gfloat, MAX (n, 1u));
	guint   i;

	for (i = 0; i < n; i++)
	{
		const guint8 *block = data + (gsize) (i / PACK) * (PACK + 1u);
		static gfloat scales[256];
		static gsize  ready = 0;

		if (g_once_init_enter (&ready))
		{
			guint e;

			for (e = 0; e < 256; e++)
				scales[e] = 16.0f * powf (2.0f, -0.25f * (gfloat) e) / 127.0f;
			g_once_init_leave (&ready, 1);
		}
		out[i] = scales[block[0]] * (gfloat) (gint8) block[1u + i % PACK];
	}
	return out;
}

/* ==========================================================================
 * Runs
 * ========================================================================== */

typedef struct
{
	guint    place;
	gint     listener;        /* of the field */
	gint     open_listener;   /* of the one without walls, -1 for none */
	gboolean in_sight;
	gfloat   length;
	gfloat   at[3];           /* the middle of its cell */
	gfloat   model[LRG_AIR_N_BANDS];
} Target;

struct _AirRun
{
	LrgAirResponses *store;
	LrgAirSnapshot  *snapshot;
	LrgAirWave      *wave;
	LrgAirWave      *open;
	guint            n_started;     /* of the two */
	gboolean         lost;          /* what was heard is not whole */
	Run             *run;
	GArray          *targets;       /* Target */
	guint            delay;         /* samples of the click before its middle */
	guint            open_delay;
	guint            left;
	guint            open_left;
	gfloat           seconds;
	gfloat           cell;
	guint            level;
	gfloat           reach;
	gfloat           at[3];
	gfloat           farthest;      /* target in sight */
	LrgAirSnapshot  *empty;
	GPtrArray       *heard;         /* GArray of gfloat, two for each target; NULL until all is recorded */
	gdouble          rate;
};

void
_lrg_air_run_free (AirRun *run)
{
	if (run == NULL)
		return;
	g_clear_object (&run->wave);
	g_clear_object (&run->open);
	g_clear_pointer (&run->snapshot, lrg_air_snapshot_unref);
	g_clear_pointer (&run->empty, lrg_air_snapshot_unref);
	g_clear_pointer (&run->heard, g_ptr_array_unref);
	g_clear_object (&run->store);
	g_clear_pointer (&run->run, run_free);
	g_array_unref (run->targets);
	g_free (run);
}

/* The middle of the cell of the waves a place is in: between cells the highest
 * notes are up to 2 dB too quiet, which is more than some centimetres make. */
static void
snap_to_cell (LrgAirSnapshot *snap,
              guint           level,
              gfloat         *point)
{
	const gfloat h = lrg_air_snapshot_get_cell_size (snap, level);
	gfloat       origin[3];
	gfloat       middle[3];
	guint        k;

	lrg_air_snapshot_get_origin (snap, origin);
	for (k = 0; k < 3; k++)
		middle[k] = origin[k] + h * (floorf ((point[k] - origin[k]) / h) + 0.5f);
	if (sees (snap, point, middle))
		memcpy (point, middle, sizeof middle);
}

static gint
by_length (gconstpointer a,
           gconstpointer b)
{
	const Target *x = a;
	const Target *y = b;

	return (x->length > y->length) - (x->length < y->length);
}

/* A path at the edge of sight from the other side of it: there an edge takes 5
 * dB. */
static void
see_as (LrgAirPath *path,
        gboolean    in_sight)
{
	guint b;

	for (b = 0; b < LRG_AIR_N_BANDS && path->in_sight && !in_sight; b++)
		path->loss[b] += 5.0f;
	path->in_sight = in_sight;
}

/* All the energy between @at and the listener that is kept in responses, as the
 * paths know it: what the rooms hold, in the same time whoever asks, and what
 * comes first, which is louder close by.  In sight those are the echoes, as the
 * direct sound is not kept, else the way round the corner.  @decay: what the
 * rooms hold in @n ms, when it is known already.  @as: 1 as if it were in sight,
 * 0 as if not, -1 as it is. */
static void
sum_model (LrgAirPaths  *paths,
           const gfloat *at,
           const gfloat *decay,
           guint         n,
           gint          as,
           gfloat       *out)
{
	enum { STEPS = 64, STEP = 20 };         /* ms */
	gfloat     coarse[LRG_AIR_N_BANDS * STEPS];
	gfloat     spread[LRG_AIR_N_BANDS];
	LrgAirPath path;
	LrgAirEcho echoes[AIR_MAX_ECHOES];
	guint      n_echoes;
	guint      b;
	guint      i;

	memset (out, 0, LRG_AIR_N_BANDS * sizeof (gfloat));
	if (decay != NULL && n >= STEPS * STEP)
	{
		for (b = 0; b < LRG_AIR_N_BANDS; b++)
			for (i = 0; i < STEPS * STEP; i++)
				out[b] += decay[(gsize) b * n + i] * 1e-3f;
	}
	else
	{
		lrg_air_paths_get_decay (paths, at, FALSE, 1e-3f * STEP, STEPS, coarse);
		for (b = 0; b < LRG_AIR_N_BANDS; b++)
			for (i = 0; i < STEPS; i++)
				out[b] += coarse[b * STEPS + i] * 1e-3f * STEP;
	}
	/* long rooms are quieter further in */
	_lrg_air_paths_get_spread (paths, at, spread);
	for (b = 0; b < LRG_AIR_N_BANDS; b++)
		out[b] *= spread[b];
	if (!lrg_air_paths_find (paths, at, &path))
		return;
	if (as >= 0)
		see_as (&path, as != 0);
	n_echoes = path.in_sight ? lrg_air_paths_find_echoes (paths, at, echoes, AIR_MAX_ECHOES) : 0;
	for (b = 0; b < LRG_AIR_N_BANDS; b++)
	{
		for (i = 0; i < n_echoes; i++)
			out[b] += powf (10.0f, -0.1f * echoes[i].loss[b]) / (echoes[i].length * echoes[i].length);
		if (!path.in_sight)
			out[b] += powf (10.0f, -0.1f * path.loss[b]) / (path.length * path.length);
	}
}

/* A place that may listen, and how far it is in a straight line. */
typedef struct
{
	guint  place;
	gfloat at[3];
	gfloat far;
} Near;

static gint
by_far (gconstpointer a,
        gconstpointer b)
{
	const Near *x = a;
	const Near *y = b;

	return (x->far > y->far) - (x->far < y->far);
}

/* Empty space with the same cells as @snap, large enough that nothing comes
 * back from its sides while the targets in sight hear the direct sound. */
static LrgAirSnapshot *
open_space (LrgAirSnapshot *snap,
            const gfloat   *lo,
            const gfloat   *hi)
{
	const gfloat          cell = lrg_air_snapshot_get_cell_size (snap, 0);
	const gfloat          brick = cell * (gfloat) LRG_AIR_BRICK;
	g_autoptr(LrgAirGrid) grid = NULL;
	gfloat                origin[3];
	gfloat                size[3];
	guint                 k;

	lrg_air_snapshot_get_origin (snap, origin);
	for (k = 0; k < 3; k++)
	{
		const gfloat first = floorf ((lo[k] - origin[k]) / brick);
		const gfloat last = ceilf ((hi[k] - origin[k]) / brick);

		origin[k] += first * brick;
		size[k] = (last - first) * brick - 0.5f * cell;
	}
	grid = lrg_air_grid_new (origin, size, cell);
	lrg_air_grid_set_open_sides (grid, LRG_AIR_SIDE_ALL);
	lrg_air_grid_update (grid);
	return lrg_air_grid_ref_snapshot (grid);
}

AirRun *
_lrg_air_run_prepare (LrgAirResponses  *store,
                      LrgAirSnapshot   *snapshot,
                      guint             level,
                      guint             place,
                      gfloat            seconds,
                      gfloat            reach,
                      GError          **error)
{
	AirRun                 *run = g_new0 (AirRun, 1);
	g_autoptr(LrgAirPaths)  paths = NULL;
	g_autoptr(GArray)       near = NULL;
	const LrgAirRoom       *room;
	const gfloat            cell = lrg_air_snapshot_get_cell_size (snapshot, level);
	const gfloat            margin = 3.0f;
	gfloat                  lo[3];
	gfloat                  hi[3];
	guint                   n_places;
	guint                   i;
	guint                   k;

	run->targets = g_array_new (FALSE, FALSE, sizeof (Target));
	run->store = g_object_ref (store);
	run->snapshot = lrg_air_snapshot_ref (snapshot);
	run->seconds = seconds;
	run->cell = cell;
	run->level = level;
	run->reach = reach;
	if (!lrg_air_responses_get_place (store, place, run->at))
	{
		g_set_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT, "There is no place %u", place);
		goto fail;
	}
	snap_to_cell (snapshot, level, run->at);
	if (bands_of_cell (cell) == 0)
	{
		g_set_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT, "Cells of %.2f m are too large for sound", (gdouble) cell);
		goto fail;
	}

	/* who listens: every place there is a way to, the nearest first */
	paths = lrg_air_paths_new (snapshot);
	lrg_air_paths_set_listener (paths, run->at, reach > 0.0f ? 1.5f * reach : 200.0f);
	n_places = lrg_air_responses_get_n_places (store);
	near = g_array_new (FALSE, FALSE, sizeof (Near));
	for (i = 0; i < n_places; i++)
	{
		Near one;

		if (!lrg_air_responses_get_place (store, i, one.at))
			break;
		snap_to_cell (snapshot, level, one.at);
		if (reach > 0.0f && (fabsf (one.at[0] - run->at[0]) > reach - 1.0f || fabsf (one.at[1] - run->at[1]) > reach - 1.0f
		                     || fabsf (one.at[2] - run->at[2]) > reach - 1.0f))
			continue;
		one.place = i;
		one.far = i == place ? 0.0f : distance3 (one.at, run->at);
		g_array_append_val (near, one);
	}
	g_array_sort (near, by_far);
	for (i = 0; i < near->len; i++)
	{
		const Near *one = &g_array_index (near, Near, i);
		LrgAirPath  path;
		Target      target;

		/* no way is shorter than the straight line, so what comes now is
		 * further than all there is room for */
		if (run->targets->len >= LRG_AIR_WAVE_MAX_POINTS)
		{
			g_array_sort (run->targets, by_length);
			g_array_set_size (run->targets, LRG_AIR_WAVE_MAX_POINTS);
			if (one->far > g_array_index (run->targets, Target, LRG_AIR_WAVE_MAX_POINTS - 1u).length)
				break;
		}
		if (!lrg_air_paths_find (paths, one->at, &path))
			continue;
		memset (&target, 0, sizeof target);
		target.place = one->place;
		target.in_sight = path.in_sight;
		target.length = one->place == place ? 0.0f : path.length;
		target.listener = -1;
		target.open_listener = -1;
		memcpy (target.at, one->at, sizeof target.at);
		g_array_append_val (run->targets, target);
	}
	g_array_sort (run->targets, by_length);
	if (run->targets->len > LRG_AIR_WAVE_MAX_POINTS)
		g_array_set_size (run->targets, LRG_AIR_WAVE_MAX_POINTS);
	for (k = 0; k < 3; k++)
	{
		lo[k] = run->at[k] - margin;
		hi[k] = run->at[k] + margin;
	}
	for (i = 0; i < run->targets->len; i++)
	{
		Target *target = &g_array_index (run->targets, Target, i);

		sum_model (paths, target->at, NULL, 0, -1, target->model);
		if (!target->in_sight)
			continue;
		run->farthest = MAX (run->farthest, target->length);
		for (k = 0; k < 3; k++)
		{
			lo[k] = MIN (lo[k], target->at[k] - margin);
			hi[k] = MAX (hi[k], target->at[k] + margin);
		}
	}
	run->empty = open_space (snapshot, lo, hi);

	run->run = g_new0 (Run, 1);
	run->run->place = place;
	run->run->bands = bands_of_cell (cell);
	run->run->reach = reach;
	run->run->holes = holes_near (snapshot, run->at, reach);
	room = lrg_air_snapshot_find_room (snapshot, lrg_air_snapshot_get_room_at (snapshot, run->at));
	if (room != NULL)
	{
		run->run->room[0] = room->volume;
		run->run->room[1] = room->surface;
	}
	return run;

fail:
	_lrg_air_run_free (run);
	return NULL;
}

gboolean
_lrg_air_run_begin (AirRun         *run,
                    guint           threads,
                    GError        **error)
{
	g_autofree gfloat *click = NULL;
	guint              n_click;
	gfloat             lo[3];
	gfloat             hi[3];
	guint              i;
	guint              k;

	for (k = 0; k < 3; k++)
	{
		lo[k] = run->at[k] - run->reach;
		hi[k] = run->at[k] + run->reach;
	}
	run->wave = _lrg_air_wave_new_still (run->snapshot, run->level, run->reach > 0.0f ? lo : NULL, run->reach > 0.0f ? hi : NULL, SPEED,
	                                     threads, error);
	if (run->wave == NULL)
		return FALSE;
	/* the same without walls */
	run->open = _lrg_air_wave_new_still (run->empty, run->level, NULL, NULL, SPEED, threads, error);
	if (run->open == NULL)
		return FALSE;
	run->rate = lrg_air_wave_get_rate (run->wave);
	/* higher than the cells are good for, so that the click takes nothing from
	 * what is kept; the rest is filtered out afterwards */
	click = lrg_air_wave_make_impulse (run->wave, 2.0f * lrg_air_wave_get_max_frequency (run->wave), &n_click, &run->delay);
	if (!lrg_air_wave_play (run->wave, run->at, click, n_click))
	{
		g_set_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT, "Place %u is not in open space", run->run->place);
		return FALSE;
	}
	(void) lrg_air_wave_play (run->open, run->at, click, n_click);
	for (i = 0; i < run->targets->len; i++)
	{
		Target *target = &g_array_index (run->targets, Target, i);

		target->listener = lrg_air_wave_add_listener (run->wave, target->at);
		if (target->in_sight)
			target->open_listener = lrg_air_wave_add_listener (run->open, target->at);
	}
	run->left = (guint) ceil ((run->seconds + run->farthest / SPEED) * run->rate) + 2u * run->delay;
	run->open_left = MIN ((guint) ceil ((1.05f * run->farthest / SPEED + 0.008f) * run->rate) + 2u * run->delay, run->left);
	return TRUE;
}

gboolean
_lrg_air_run_start (AirRun           *run,
                    LrgAirBackend     backend,
                    LrgGpuCompute    *compute,
                    AirWavePrograms  *programs,
                    gboolean         *out_done,
                    GError          **error)
{
	/* one of the two in a call: a frame has little time */
	*out_done = run->n_started > 0;
	return _lrg_air_wave_start (run->n_started++ == 0 ? run->open : run->wave, backend, compute, programs, error);
}

/* A recording as the response from the first arrival on, at the rate it is
 * kept at.  @x and @y (without walls, or NULL) begin with the click. */
static Pair *
make_pair (AirRun       *run,
           const Target *target,
           const gfloat *x,
           const gfloat *y,
           guint         n_y,
           guint         n_x)
{
	const guint        bands = run->run->bands;
	const gdouble      rate = run->rate;
	const gdouble      low_rate = rate_of (bands);
	const gdouble      ratio = rate / low_rate;
	const gdouble      cut = 0.46 / ratio;                     /* of the samples of @x */
	const gint         half = (gint) ceil (10.0 * ratio);
	const guint        n = (guint) ((run->seconds + lead_of (bands)) * low_rate);
	const gdouble      first = run->delay + (target->length / SPEED - lead_of (bands)) * rate;
	g_autofree gfloat *out = g_new0 (gfloat, n);
	Pair              *pair = g_new0 (Pair, 1);
	guint              i;

	for (i = 0; i < n; i++)
	{
		const gdouble at = first + i * ratio;
		const gint    base = (gint) floor (at);
		gdouble       sum = 0.0;
		gint          k;

		for (k = MAX (base - half + 1, 0); k <= base + half && k < (gint) n_x; k++)
		{
			const gdouble d = at - k;
			const gdouble w = d / half;
			gdouble       v = x[k];

			if (y != NULL && k < (gint) n_y)
				v -= y[k];
			sum += v * (fabs (d) < 1e-9 ? 2.0 * cut : sin (2.0 * G_PI * cut * d) / (G_PI * d)) * (0.5 + 0.5 * cos (G_PI * w));
		}
		/* a click of 1 at its own rate, and here too */
		out[i] = (gfloat) (sum * ratio);
	}
	{
		/* the pressure a click leaves in a closed room is no sound */
		const gdouble w = tan (G_PI * 15.0 / low_rate);
		const gdouble norm = 1.0 / (1.0 + G_SQRT2 * w + w * w);
		const gdouble a1 = 2.0 * (w * w - 1.0) * norm;
		const gdouble a2 = (1.0 - G_SQRT2 * w + w * w) * norm;
		gdouble       x1 = 0.0;
		gdouble       x2 = 0.0;
		gdouble       y1 = 0.0;
		gdouble       y2 = 0.0;

		for (i = 0; i < n; i++)
		{
			const gdouble in = out[i];
			const gdouble v = norm * (in - 2.0 * x1 + x2) - a1 * y1 - a2 * y2;

			x2 = x1;
			x1 = in;
			y2 = y1;
			y1 = v;
			out[i] = (gfloat) v;
		}
	}
	{
		/* what is 70 dB below all of it at the end is not kept */
		gdouble total = 0.0;
		gdouble tail = 0.0;
		guint   keep = n;

		for (i = 0; i < n; i++)
			total += (gdouble) out[i] * out[i];
		while (keep > PACK && tail + (gdouble) out[keep - 1u] * out[keep - 1u] < 1e-7 * total)
		{
			tail += (gdouble) out[keep - 1u] * out[keep - 1u];
			keep--;
		}
		pair->n = keep;
	}
	pair->data = pack (out, pair->n);
	pair->bands = bands;
	pair->in_sight = target->in_sight;
	memcpy (pair->model, target->model, sizeof pair->model);
	return pair;
}

/* A recording of its own. */
static GArray *
keep_recording (LrgAirWave *wave,
                gint        listener)
{
	GArray *out = g_array_new (FALSE, FALSE, sizeof (gfloat));

	if (listener >= 0)
	{
		guint         n;
		const gfloat *x = lrg_air_wave_get_recording (wave, (guint) listener, TRUE, &n);

		g_array_append_vals (out, x, n);
	}
	return out;
}

gboolean
_lrg_air_run_step (AirRun   *run,
                   guint     steps,
                   gboolean  wait)
{
	guint n;
	guint i;

	if (run->heard != NULL)
		return TRUE;
	if (run->open_left > 0)
	{
		n = MIN (steps, run->open_left);
		lrg_air_wave_run (run->open, n);
		run->open_left -= n;
		steps -= n;
	}
	if (steps > 0 && run->left > 0)
	{
		n = MIN (steps, run->left);
		lrg_air_wave_run (run->wave, n);
		run->left -= n;
	}
	if (run->left > 0 || run->open_left > 0)
		return FALSE;
	if (run->targets->len > 0)
	{
		(void) lrg_air_wave_get_recording (run->wave, 0, wait, &n);
		if (n < (guint) lrg_air_wave_get_step (run->wave))
			return FALSE;
	}
	run->heard = g_ptr_array_new_with_free_func ((GDestroyNotify) g_array_unref);
	for (i = 0; i < run->targets->len; i++)
	{
		const Target *target = &g_array_index (run->targets, Target, i);

		g_ptr_array_add (run->heard, keep_recording (run->wave, target->listener));
		g_ptr_array_add (run->heard, keep_recording (run->open, target->open_listener));
	}
	run->lost = _lrg_air_wave_is_lost (run->wave) || _lrg_air_wave_is_lost (run->open);
	/* here, where they were made */
	g_clear_object (&run->wave);
	g_clear_object (&run->open);
	return TRUE;
}

void
_lrg_air_run_set_live (AirRun *run)
{
	run->run->live = TRUE;
}

guint
_lrg_air_run_get_place (AirRun *run,
                        guint  *out_level)
{
	*out_level = run->level;
	return run->run->place;
}

gboolean
_lrg_air_run_is_recorded (AirRun *run)
{
	return run->heard != NULL;
}

gboolean
_lrg_air_run_finish (AirRun *run)
{
	LrgAirResponses     *store = run->store;
	g_autoptr(GPtrArray) made = g_ptr_array_new ();
	Run                 *made_run;
	guint                i;

	/* silence would be kept for a room that has none */
	if (run->lost)
		return FALSE;
	for (i = 0; i < run->targets->len; i++)
	{
		const Target *target = &g_array_index (run->targets, Target, i);
		const GArray *x = g_ptr_array_index (run->heard, 2u * i);
		const GArray *y = g_ptr_array_index (run->heard, 2u * i + 1u);

		g_ptr_array_add (made, x->len == 0 ? NULL
		                       : make_pair (run, target, (const gfloat *) (void *) x->data,
		                                    y->len > 0 ? (const gfloat *) (void *) y->data : NULL, y->len, x->len));
	}

	g_mutex_lock (&store->lock);
	run->run->id = store->next_run++;
	run->run->used = ++store->uses;
	run->run->serial = _lrg_air_snapshot_get_number (run->snapshot);
	run->run->valid = TRUE;
	{
		/* a coarser run with the same doors is worth nothing now; of many
		 * sets of doors the one not used for longest goes */
		guint   states = 0;
		guint   oldest = 0;
		guint64 when = G_MAXUINT64;

		for (i = store->runs->len; i > 0; i--)
		{
			const Run *other = g_ptr_array_index (store->runs, i - 1u);

			if (other->place != run->run->place)
				continue;
			if (holes_in (other->holes, run->run->holes) && holes_in (run->run->holes, other->holes)
			    && other->bands <= run->run->bands)
			{
				drop_run (store, other->id);
				continue;
			}
			states++;
			if (other->used < when)
			{
				when = other->used;
				oldest = other->id;
			}
		}
		if (states >= MAX_STATES)
			drop_run (store, oldest);
	}
	for (i = 0; i < run->targets->len; i++)
	{
		const Target *target = &g_array_index (run->targets, Target, i);
		Pair         *pair = g_ptr_array_index (made, i);

		if (pair == NULL)
			continue;
		pair->run = run->run->id;
		run->run->bytes += sizeof *pair + packed_size (pair->n) + (pair->n + pair->n) * sizeof (gfloat);
		add_pair (store, run->run->place, target->place, pair);
	}
	made_run = g_steal_pointer (&run->run);
	g_ptr_array_add (store->runs, made_run);
	forget_live (store, made_run);
	store->stamp++;
	g_mutex_unlock (&store->lock);
	return TRUE;
}

gboolean
lrg_air_responses_measure (LrgAirResponses  *self,
                           LrgAirSnapshot   *snapshot,
                           guint             level,
                           guint             place,
                           gfloat            seconds,
                           gfloat            reach,
                           LrgAirBackend     backend,
                           LrgGpuCompute    *compute,
                           GError          **error)
{
	AirRun  *run;
	gboolean done;
	gboolean ready = FALSE;

	g_return_val_if_fail (LRG_IS_AIR_RESPONSES (self) && snapshot != NULL && level < LRG_AIR_N_LEVELS && seconds > 0.0f, FALSE);

	run = _lrg_air_run_prepare (self, snapshot, level, place, seconds, reach, error);
	if (run == NULL)
		return FALSE;
	done = _lrg_air_run_begin (run, 0, error);
	while (done && !ready)
		done = _lrg_air_run_start (run, backend, compute, NULL, &ready, error);
	if (done)
	{
		while (!_lrg_air_run_step (run, 512, TRUE))
			;
		done = _lrg_air_run_finish (run);
		if (!done)
			g_set_error (error, LRG_GPU_COMPUTE_ERROR, LRG_GPU_COMPUTE_ERROR_NO_CONTEXT, "The graphics card did not give back what it worked out");
	}
	_lrg_air_run_free (run);
	return done;
}

gboolean
lrg_air_responses_bake (LrgAirResponses     *self,
                        LrgAirSnapshot      *snapshot,
                        guint                level,
                        gfloat               seconds,
                        gfloat               reach,
                        LrgAirBackend        backend,
                        LrgGpuCompute       *compute,
                        LrgAirBakeProgress   progress,
                        gpointer             user_data,
                        GError             **error)
{
	guint n;
	guint i;

	g_return_val_if_fail (LRG_IS_AIR_RESPONSES (self) && snapshot != NULL && level < LRG_AIR_N_LEVELS && seconds > 0.0f, FALSE);

	n = lrg_air_responses_get_n_places (self);
	for (i = 0; i < n; i++)
	{
		if (!lrg_air_responses_is_known (self, snapshot, i, lrg_air_snapshot_get_cell_size (snapshot, level))
		    && !lrg_air_responses_measure (self, snapshot, level, i, seconds, reach, backend, compute, error))
			return FALSE;
		if (progress != NULL && !progress (i + 1u, n, user_data))
		{
			g_set_error (error, G_IO_ERROR, G_IO_ERROR_CANCELLED, "Stopped after %u of %u places", i + 1u, n);
			return FALSE;
		}
	}
	return TRUE;
}

/* ==========================================================================
 * Files
 * ========================================================================== */

#define MAGIC "LRGAIRS2"

static void
put_u32 (GByteArray *out,
         guint32     v)
{
	const guint32 le = GUINT32_TO_LE (v);

	g_byte_array_append (out, (const guint8 *) &le, 4);
}

static void
put_float (GByteArray *out,
           gfloat      v)
{
	guint32 bits;

	memcpy (&bits, &v, 4);
	put_u32 (out, bits);
}

typedef struct
{
	const guint8 *data;
	gsize         left;
	gboolean      bad;
} Reader;

static guint32
get_u32 (Reader *in)
{
	guint32 v = 0;

	if (in->left < 4)
	{
		in->bad = TRUE;
		return 0;
	}
	memcpy (&v, in->data, 4);
	in->data += 4;
	in->left -= 4;
	return GUINT32_FROM_LE (v);
}

static gfloat
get_float (Reader *in)
{
	const guint32 bits = get_u32 (in);
	gfloat        v;

	memcpy (&v, &bits, 4);
	if (!isfinite (v) || fabsf (v) > 1e12f)
	{
		in->bad = TRUE;
		return 0.0f;
	}
	return v;
}

gboolean
lrg_air_responses_save (LrgAirResponses  *self,
                        const gchar      *path,
                        GError          **error)
{
	g_autoptr(GByteArray) out = NULL;
	GHashTableIter        iter;
	gpointer              key;
	gpointer              value;
	guint32               n = 0;
	guint                 count_at;
	guint                 i;
	guint                 k;

	g_return_val_if_fail (LRG_IS_AIR_RESPONSES (self) && path != NULL, FALSE);

	out = g_byte_array_new ();
	g_byte_array_append (out, (const guint8 *) MAGIC, 8);
	g_mutex_lock (&self->lock);
	put_u32 (out, self->places->len);
	for (i = 0; i < self->places->len * 3u; i++)
		put_float (out, ((const gfloat *) (void *) self->places->data)[i]);
	put_u32 (out, self->runs->len);
	for (i = 0; i < self->runs->len; i++)
	{
		const Run *run = g_ptr_array_index (self->runs, i);

		put_u32 (out, run->id);
		put_u32 (out, run->place);
		put_u32 (out, run->bands);
		put_float (out, run->room[0]);
		put_float (out, run->room[1]);
		put_float (out, run->reach);
		put_u32 (out, run->holes->len);
		for (k = 0; k < run->holes->len * 4u; k++)
			put_float (out, ((const gfloat *) (void *) run->holes->data)[k]);
	}
	count_at = out->len;
	put_u32 (out, 0);
	g_hash_table_iter_init (&iter, self->pairs);
	while (g_hash_table_iter_next (&iter, &key, &value))
	{
		const guint64 both = *(const guint64 *) key;
		GPtrArray    *list = value;

		for (i = 0; i < list->len; i++)
		{
			const Pair *pair = g_ptr_array_index (list, i);

			put_u32 (out, (guint32) (both >> 32));
			put_u32 (out, (guint32) both);
			put_u32 (out, pair->run);
			put_u32 (out, pair->in_sight ? 1 : 0);
			for (k = 0; k < LRG_AIR_N_BANDS; k++)
				put_float (out, pair->model[k]);
			put_u32 (out, pair->n);
			g_byte_array_append (out, pair->data, (guint) packed_size (pair->n));
			n++;
		}
	}
	g_mutex_unlock (&self->lock);
	n = GUINT32_TO_LE (n);
	memcpy (out->data + count_at, &n, 4);
	return g_file_set_contents (path, (const gchar *) out->data, out->len, error);
}

gboolean
_lrg_air_responses_is_ours (const gchar *path)
{
	gchar    head[8] = { 0 };
	FILE    *file = g_fopen (path, "rb");
	gsize    n;

	if (file == NULL)
		return FALSE;
	n = fread (head, 1, sizeof head, file);
	(void) fclose (file);
	/* of any version; an empty one holds nothing that could be lost */
	return n == 0 || memcmp (head, MAGIC, 7) == 0;
}

LrgAirResponses *
lrg_air_responses_load (const gchar  *path,
                        GError      **error)
{
	g_autoptr(LrgAirResponses) self = NULL;
	g_autofree gchar          *data = NULL;
	gsize                      length;
	Reader                     in;
	guint32                    n;
	guint                      i;
	guint                      k;

	g_return_val_if_fail (path != NULL, NULL);

	if (!g_file_get_contents (path, &data, &length, error))
		return NULL;
	self = lrg_air_responses_new ();
	in.data = (const guint8 *) data + 8;
	in.left = length >= 8 ? length - 8 : 0;
	in.bad = length < 8 || memcmp (data, MAGIC, 8) != 0;
	n = get_u32 (&in);
	in.bad |= n > in.left / 12u;
	for (i = 0; i < n && !in.bad; i++)
	{
		gfloat at[3];

		for (k = 0; k < 3; k++)
			at[k] = get_float (&in);
		g_array_append_vals (self->places, at, 1);
	}
	n = get_u32 (&in);
	in.bad |= n > in.left / 28u;
	for (i = 0; i < n && !in.bad; i++)
	{
		Run    *run = g_new0 (Run, 1);
		guint32 holes;

		run->holes = g_array_new (FALSE, FALSE, sizeof (Hole));
		g_ptr_array_add (self->runs, run);
		run->id = get_u32 (&in);
		run->place = get_u32 (&in);
		run->bands = get_u32 (&in);
		run->room[0] = get_float (&in);
		run->room[1] = get_float (&in);
		run->reach = get_float (&in);
		run->serial = G_MAXUINT64;
		holes = get_u32 (&in);
		in.bad |= holes > MAX_HOLES || run->place >= self->places->len || run->bands == 0 || run->bands > MAX_WAVE;
		for (k = 0; k < holes && !in.bad; k++)
		{
			Hole hole;

			hole.at[0] = get_float (&in);
			hole.at[1] = get_float (&in);
			hole.at[2] = get_float (&in);
			hole.area = get_float (&in);
			g_array_append_val (run->holes, hole);
		}
		if (run->id < G_MAXUINT32)
			self->next_run = MAX (self->next_run, run->id + 1u);
	}
	n = get_u32 (&in);
	in.bad |= n > in.left / 52u;
	for (i = 0; i < n && !in.bad; i++)
	{
		const guint32 a = get_u32 (&in);
		const guint32 b = get_u32 (&in);
		Pair         *pair = g_new0 (Pair, 1);
		const Run    *run;

		pair->run = get_u32 (&in);
		pair->in_sight = get_u32 (&in) != 0;
		for (k = 0; k < LRG_AIR_N_BANDS; k++)
			pair->model[k] = get_float (&in);
		pair->n = get_u32 (&in);
		run = find_run (self, pair->run);
		if (in.bad || run == NULL || a >= self->places->len || b >= self->places->len || pair->n > 1000000u
		    || packed_size (pair->n) > in.left)
		{
			in.bad = TRUE;
			pair_free (pair);
			break;
		}
		pair->bands = run->bands;
		pair->data = g_memdup2 (in.data, MAX (packed_size (pair->n), 1u));
		in.data += packed_size (pair->n);
		in.left -= packed_size (pair->n);
		add_pair (self, a, b, pair);
	}
	if (in.bad)
	{
		g_set_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA, "%s is not a file of air responses, or it is damaged", path);
		return NULL;
	}
	return g_steal_pointer (&self);
}

/* ==========================================================================
 * Octaves
 * ========================================================================== */

/* The share of the energy at @f above @edge. */
static gfloat
above (gfloat f,
       gfloat edge)
{
	const gfloat x = MIN (f / edge, 8.0f);      /* 1 from there on */
	const gfloat x4 = x * x * x * x;
	const gfloat x8 = x4 * x4;
	const gfloat x16 = x8 * x8;

	return x16 / (1.0f + x16);
}

/* The share of the energy at @f that is octave @b: over all octaves it adds up
 * to 1.  The first and the last take the rest. */
static gfloat
share_of (gfloat f,
          guint  b)
{
	const gfloat lower = b == 0 ? 1.0f : above (f, EDGE * (gfloat) (1u << (b - 1u)));
	const gfloat upper = b + 1u == LRG_AIR_N_BANDS ? 0.0f : above (f, EDGE * (gfloat) (1u << b));

	return MAX (lower - upper, 0.0f);
}

/* Noise for each octave and ear, white where the octave is, one after the
 * other without a seam.  The two ears hear the same low notes and other high
 * ones, as two points 17 cm apart do in a field from everywhere. */
typedef struct
{
	guint   rate;
	gfloat *band[LRG_AIR_N_BANDS][2];
} Noise;

/* 8 MB each.  Every room has the rate of its temperature, in steps of 1 %, and
 * all of those there can be would be a gigabyte: the last ones are kept. */
#define MOST_NOISES 6u

static void
noise_clear (gpointer data)
{
	Noise *noise = data;
	guint  b;
	guint  ear;

	for (b = 0; b < LRG_AIR_N_BANDS; b++)
		for (ear = 0; ear < 2; ear++)
			g_free (noise->band[b][ear]);
}

static void
noise_release (Noise *noise)
{
	g_atomic_rc_box_release_full (noise, noise_clear);
}

/* noise_release() it. */
static Noise *
noise_for (guint rate)
{
	static GMutex      lock;
	static GPtrArray  *all = NULL;
	Noise             *noise = NULL;
	guint              i;
	g_autofree gfloat *white = NULL;
	g_autofree gfloat *re = NULL;
	g_autofree gfloat *im = NULL;
	g_autofree gfloat *work = NULL;
	g_autofree gfloat *re2 = NULL;
	g_autofree gfloat *im2 = NULL;
	AirFft            *fft;
	guint              b;
	guint              ear;

	g_mutex_lock (&lock);
	if (all == NULL)
		all = g_ptr_array_new_with_free_func ((GDestroyNotify) noise_release);
	for (i = 0; i < all->len; i++)
		if (((Noise *) g_ptr_array_index (all, i))->rate == rate)
		{
			/* the one used last is the last */
			noise = g_ptr_array_steal_index (all, i);
			g_ptr_array_add (all, noise);
			(void) g_atomic_rc_box_acquire (noise);
			g_mutex_unlock (&lock);
			return noise;
		}
	noise = g_atomic_rc_box_new0 (Noise);
	noise->rate = rate;
	fft = _lrg_air_fft_new (NOISE);
	white = g_new (gfloat, NOISE);
	re = g_new (gfloat, NOISE / 2u + 1u);
	im = g_new (gfloat, NOISE / 2u + 1u);
	re2 = g_new (gfloat, NOISE / 2u + 1u);
	im2 = g_new (gfloat, NOISE / 2u + 1u);
	work = g_new (gfloat, 2u * NOISE);
	for (ear = 0; ear < 2; ear++)
	{
		g_autoptr(GRand) rand = g_rand_new_with_seed (1009u + ear);

		for (i = 0; i < NOISE; i += 2)
		{
			const gdouble r = sqrt (-2.0 * log (1.0 - g_rand_double (rand)));
			const gdouble a = g_rand_double_range (rand, 0.0, 2.0 * G_PI);

			white[i] = (gfloat) (r * cos (a));
			white[i + 1u] = (gfloat) (r * sin (a));
		}
		_lrg_air_fft_forward (fft, white, re, im, work);
		for (b = 0; b < LRG_AIR_N_BANDS; b++)
		{
			noise->band[b][ear] = g_new (gfloat, NOISE);
			for (i = 0; i <= NOISE / 2u; i++)
			{
				const gfloat f = (gfloat) i * (gfloat) rate / (gfloat) NOISE;
				/* nothing below hearing */
				const gfloat g = sqrtf (share_of (f, b) * above (f, 20.0f));

				re2[i] = re[i] * g;
				im2[i] = im[i] * g;
			}
			_lrg_air_fft_inverse (fft, re2, im2, noise->band[b][ear], work);
			if (ear == 1)
			{
				const gfloat x = 2.0f * (gfloat) G_PI * lrg_air_band_frequency (b) * 0.17f / SPEED;
				const gfloat same = x < (gfloat) G_PI ? sinf (x) / x : 0.0f;
				const gfloat other = sqrtf (1.0f - same * same);

				for (i = 0; i < NOISE; i++)
					noise->band[b][1][i] = same * noise->band[b][0][i] + other * noise->band[b][1][i];
			}
		}
	}
	_lrg_air_fft_free (fft);
	if (all->len >= MOST_NOISES)
		g_ptr_array_remove_index (all, 0);
	g_ptr_array_add (all, noise);
	(void) g_atomic_rc_box_acquire (noise);
	g_mutex_unlock (&lock);
	return noise;
}

/* With the lock: the samples of a pair, the energy of its octaves and the
 * envelope of the highest. */
static void
prepare (Pair *pair)
{
	const gfloat       rate = rate_of (pair->bands);
	const guint        lead = (guint) (lead_of (pair->bands) * rate);
	const gfloat       width = pair->bands > 1 ? 0.5f * top_of (pair->bands) : 0.5f * EDGE;
	guint              size = 64;
	AirFft            *fft;
	g_autofree gfloat *re = NULL;
	g_autofree gfloat *im = NULL;
	g_autofree gfloat *re2 = NULL;
	g_autofree gfloat *im2 = NULL;
	g_autofree gfloat *time = NULL;
	g_autofree gfloat *work = NULL;
	guint              b;
	guint              i;

	if (pair->low != NULL)
		return;
	pair->low = unpack (pair->data, pair->n);
	while (size < pair->n + 64u)
		size *= 2u;
	fft = _lrg_air_fft_new (size);
	re = g_new (gfloat, size / 2u + 1u);
	im = g_new (gfloat, size / 2u + 1u);
	re2 = g_new (gfloat, size / 2u + 1u);
	im2 = g_new (gfloat, size / 2u + 1u);
	time = g_new0 (gfloat, size);
	work = g_new (gfloat, 2u * size);
	memcpy (time, pair->low, pair->n * sizeof (gfloat));
	_lrg_air_fft_forward (fft, time, re, im, work);
	for (b = 0; b < pair->bands; b++)
	{
		const gfloat wide = b == 0 ? 0.5f * EDGE : 0.5f * top_of (b + 1u);

		for (i = 0; i <= size / 2u; i++)
		{
			const gfloat f = (gfloat) i * rate / (gfloat) size;
			const gfloat g = share_of (f, b);

			pair->octave[b] += (i == 0 || i == size / 2u ? 1.0f : 2.0f) * g * (re[i] * re[i] + im[i] * im[i]);
			re2[i] = re[i] * sqrtf (g);
			im2[i] = im[i] * sqrtf (g);
		}
		/* the mean of |H|^2 over the octave */
		pair->octave[b] *= rate / (2.0f * wide) / (gfloat) size;
		_lrg_air_fft_inverse (fft, re2, im2, time, work);
		/* from 90 to 10 ms before the end */
		{
			const guint last = pair->n - MIN ((guint) (0.01f * rate), pair->n);
			const guint first = last - MIN ((guint) (0.08f * rate), last);

			for (i = first; i < last; i++)
				pair->tail[b] += time[i] * time[i];
			pair->tail[b] *= rate * rate / (2.0f * wide) / (gfloat) MAX (last - first, 1u);
		}
	}
	_lrg_air_fft_free (fft);
	{
		/* squares, smoothed over half a wave of the octave or so */
		const gfloat seconds = 0.53f / width;
		const gint   half = MAX ((gint) roundf (0.5f * seconds * rate), 1);

		pair->n_envelope = pair->n > lead ? (guint) ((gfloat) (pair->n - lead) / rate * 1000.0f) : 0;
		pair->envelope = g_new0 (gfloat, pair->n_envelope + 1u);
		for (i = 0; i < pair->n_envelope; i++)
		{
			const gint middle = (gint) lead + (gint) roundf (((gfloat) i + 0.5f) * 1e-3f * rate);
			gfloat     sum = 0.0f;
			gfloat     all = 0.0f;
			gint       k;

			for (k = -half; k <= half; k++)
			{
				const gfloat w = 0.5f + 0.5f * cosf ((gfloat) G_PI * (gfloat) k / (gfloat) (half + 1));

				all += w;
				if (middle + k >= 0 && middle + k < (gint) pair->n)
					sum += w * time[middle + k] * time[middle + k];
			}
			pair->envelope[i] = sum / all * rate * rate / (2.0f * width);
		}
	}
}

/* ==========================================================================
 * A response for two points
 * ========================================================================== */

void
_lrg_air_impulse_free (AirImpulse *impulse)
{
	if (impulse == NULL)
		return;
	g_free (impulse->early);
	g_free (impulse->left);
	g_free (impulse->right);
	g_free (impulse);
}

/* What the waves of the places around two points say. */
typedef struct
{
	guint   bands;                         /* 0: nothing */
	gfloat *low;                           /* of the pair that counts most, gains of the octaves done */
	gfloat *upper[MAX_WAVE];               /* its octaves from @TRUSTED on, which are not in @low, or NULL */
	guint   n_low;
	gfloat *envelope;                      /* |H|^2 a second for each ms */
	gfloat  tail[MAX_WAVE];                /* the same for each octave, 50 ms before the end */
	guint   n_envelope;
	guint   end;                           /* ms the samples last */
	gfloat  lift;                          /* of two octaves alone: the root of how much more apart the lower one is */
	gfloat  hidden;                        /* 0 .. 1: how much of it is out of sight */
	gfloat  fresh;                         /* how much is for the doors as they are */
} Waves;

typedef struct
{
	Pair    *pair;
	gfloat   weight;
	gboolean valid;
	gboolean other;        /* for places in another room */
	Run     *run;
} Choice;

/* What the energy of a response is to be multiplied with to stand for another
 * place, or for doors that have moved: as the rooms alone say. */
static gfloat
as_here (const Choice *choice,
         const gfloat *model,
         guint         band)
{
	const gfloat ratio = (model[band] + 1e-9f) / (choice->pair->model[band] + 1e-9f);

	if (choice->valid)
		return CLAMP (ratio, 0.05f, choice->other ? 4.0f : 2.0f);
	return CLAMP (ratio, 1e-12f, 4.0f);
}

/* Which of the places are in another room than @point. */
static void
keep_to_room (LrgAirResponses *store,
              LrgAirSnapshot  *snap,
              const gfloat    *point,
              const guint     *places,
              gboolean        *out_other,
              guint            n)
{
	const guint room = lrg_air_snapshot_get_room_at (snap, point);
	guint       i;

	for (i = 0; i < n; i++)
	{
		gfloat at[3];

		out_other[i] = room != 0 && lrg_air_responses_get_place (store, places[i], at) && lrg_air_snapshot_get_room_at (snap, at) != room;
	}
}

static void
find_waves (LrgAirResponses *store,
            LrgAirPaths     *paths,
            const gfloat    *source,
            const gfloat    *listener,
            gboolean         in_sight,
            const gfloat    *model,
            Waves           *out)
{
	LrgAirSnapshot    *snap = lrg_air_paths_get_snapshot (paths);
	guint              at_source[SEEN];
	guint              at_listener[SEEN];
	gfloat             far_source[SEEN];
	gfloat             far_listener[SEEN];
	gboolean           other_source[SEEN];
	gboolean           other_listener[SEEN];
	Choice             choices[SEEN * SEEN];
	guint              n_choices = 0;
	guint              n_source;
	guint              n_listener;
	gfloat             most = 0.0f;
	gfloat             total = 0.0f;
	guint              best = 0;
	gfloat             gain[LRG_AIR_N_BANDS];
	guint              i;
	guint              k;
	guint              b;

	memset (out, 0, sizeof *out);
	if (store == NULL)
		return;
	n_source = find_places (store, snap, source, 5.0f, at_source, far_source, SEEN);
	n_listener = find_places (store, snap, listener, 5.0f, at_listener, far_listener, SEEN);
	keep_to_room (store, snap, source, at_source, other_source, n_source);
	keep_to_room (store, snap, listener, at_listener, other_listener, n_listener);
	g_mutex_lock (&store->lock);
	for (i = 0; i < n_source; i++)
		for (k = 0; k < n_listener; k++)
		{
			const guint64 key = key_of (at_source[i], at_listener[k]);
			GPtrArray    *list = g_hash_table_lookup (store->pairs, &key);
			Choice        choice = { NULL, 0.0f, FALSE, FALSE, NULL };
			guint         j;

			for (j = 0; list != NULL && j < list->len; j++)
			{
				Pair          *pair = g_ptr_array_index (list, j);
				Run           *run = find_run (store, pair->run);
				const gboolean valid = run != NULL && run_is_valid (store, run, snap);

				if (choice.pair == NULL || valid > choice.valid || (valid == choice.valid && pair->bands > choice.pair->bands))
				{
					choice.pair = pair;
					choice.valid = valid;
					choice.run = run;
				}
			}
			if (choice.pair == NULL)
				continue;
			choice.weight = 1.0f / ((far_source[i] * far_source[i] + 0.04f) * (far_listener[k] * far_listener[k] + 0.04f));
			/* Through a door much changes in a step: places of the next room,
			 * and those that see each other when these two do not, or do not
			 * when these do, are for want of better ones. */
			choice.other = other_source[i] || other_listener[k];
			if (other_source[i])
				choice.weight *= 0.03f;
			if (other_listener[k])
				choice.weight *= 0.03f;
			if (choice.pair->in_sight != in_sight)
				choice.weight *= 0.03f;
			/* and what is for other doors only when there is nothing else */
			if (!choice.valid)
				choice.weight *= 1e-6f;
			choices[n_choices++] = choice;
		}
	/* An octave more from the waves is worth going half again as far for, not
	 * more.  All that are used go equally high. */
	{
		gfloat top = 0.0f;

		for (i = 0; i < n_choices; i++)
		{
			const gfloat worth = choices[i].weight * powf (5.0f, (gfloat) choices[i].pair->bands);

			if (worth > top)
			{
				top = worth;
				out->bands = choices[i].pair->bands;
				most = choices[i].weight;
			}
		}
	}
	for (i = 0, k = 0; i < n_choices; i++)
		if (choices[i].weight >= 0.1f * most && choices[i].pair->bands == out->bands)
		{
			choices[k++] = choices[i];
			total += choices[k - 1u].weight;
			if (choices[k - 1u].weight > choices[best].weight)
				best = k - 1u;
		}
	n_choices = k;
	if (n_choices == 0)
	{
		out->bands = 0;
		g_mutex_unlock (&store->lock);
		return;
	}
	for (i = 0; i < n_choices; i++)
	{
		prepare (choices[i].pair);
		choices[i].weight /= total;
		if (choices[i].run != NULL)
			choices[i].run->used = ++store->uses;
		out->n_envelope = MAX (out->n_envelope, choices[i].pair->n_envelope);
		out->hidden += choices[i].pair->in_sight ? 0.0f : choices[i].weight;
		out->fresh += choices[i].valid ? choices[i].weight : 0.0f;
	}
	/* weights add up to 1 but for rounding */
	out->hidden = MIN (out->hidden, 1.0f);
	/* levels between places go in decibels, octave by octave; the samples are
	 * those of the pair that counts most, so nothing cancels */
	for (b = 0; b < out->bands; b++)
	{
		gfloat sum = 0.0f;

		for (i = 0; i < n_choices; i++)
		{
			gfloat e = MAX (choices[i].pair->octave[b], 1e-20f);

			e *= as_here (&choices[i], model, b);
			sum += choices[i].weight * logf (e);
		}
		gain[b] = sqrtf (expf (sum) / MAX (choices[best].pair->octave[b], 1e-20f));
		out->tail[b] = choices[best].pair->tail[b] * gain[b] * gain[b];
	}
	/* Two octaves of a room are a few modes, and a listener may stand where
	 * the highest of them is silent: what is above then goes by both. */
	out->lift = 1.0f;
	if (out->bands == 2)
	{
		gfloat apart[2];

		for (b = 0; b < 2; b++)
			apart[b] = logf (MAX (choices[best].pair->octave[b] * gain[b] * gain[b], 1e-20f) / MAX (model[b], 1e-20f));
		out->lift = expf (CLAMP (0.5f * (apart[0] - apart[1]), -2.0f, 2.0f));
	}
	out->end = choices[best].pair->n_envelope;
	out->envelope = g_new0 (gfloat, out->n_envelope + 1u);
	for (k = 0; k < out->n_envelope; k++)
	{
		gfloat sum = 0.0f;

		for (i = 0; i < n_choices; i++)
		{
			const Pair *pair = choices[i].pair;
			gfloat      e = 1e-20f;

			if (pair->n_envelope > 0)
				e = MAX (pair->envelope[MIN (k, pair->n_envelope - 1u)], 1e-20f);
			/* past its end it goes on falling */
			if (k >= pair->n_envelope)
				e *= expf (-0.05f * (gfloat) (k - pair->n_envelope));
			e *= as_here (&choices[i], model, out->bands - 1u);
			sum += choices[i].weight * logf (e);
		}
		out->envelope[k] = expf (sum);
	}
	{
		/* the gains of the octaves, and nothing above the highest */
		const Pair        *pair = choices[best].pair;
		const gfloat       rate = rate_of (pair->bands);
		guint              size = 64;
		AirFft            *fft;
		g_autofree gfloat *re = NULL;
		g_autofree gfloat *im = NULL;
		g_autofree gfloat *re2 = NULL;
		g_autofree gfloat *im2 = NULL;
		g_autofree gfloat *work = NULL;
		guint              part;

		while (size < pair->n + 64u)
			size *= 2u;
		fft = _lrg_air_fft_new (size);
		out->low = g_new0 (gfloat, size);
		out->n_low = pair->n;
		memcpy (out->low, pair->low, pair->n * sizeof (gfloat));
		re = g_new (gfloat, size / 2u + 1u);
		im = g_new (gfloat, size / 2u + 1u);
		re2 = g_new (gfloat, size / 2u + 1u);
		im2 = g_new (gfloat, size / 2u + 1u);
		work = g_new (gfloat, 2u * size);
		/* noise takes over in the last 30 ms */
		{
			const guint fade = MIN ((guint) (0.03f * rate), pair->n);

			for (i = 0; i < fade; i++)
				out->low[pair->n - 1u - i] *= sqrtf ((gfloat) i / (gfloat) fade);
		}
		_lrg_air_fft_forward (fft, out->low, re, im, work);
		/* parted so that the parts add up to what they were: what the walls
		 * of the solver are right in, and each octave above */
		for (part = MIN (TRUSTED, out->bands) - 1u; part < out->bands; part++)
		{
			for (i = 0; i <= size / 2u; i++)
			{
				const gfloat f = (gfloat) i * rate / (gfloat) size;
				gfloat       g = 0.0f;
				gfloat       all = 0.0f;
				gfloat       mine = 0.0f;

				for (b = 0; b < out->bands; b++)
				{
					const gfloat share = share_of (f, b);

					g += share * gain[b];
					all += share;
					if (b == part || (b < part && part < TRUSTED))
						mine += share;
				}
				g = all > 0.0f ? g / all * sqrtf (1.0f - above (f, top_of (out->bands))) * mine / all : 0.0f;
				re2[i] = re[i] * g;
				im2[i] = im[i] * g;
			}
			if (part >= TRUSTED)
				out->upper[part] = g_new (gfloat, size);
			_lrg_air_fft_inverse (fft, re2, im2, part < TRUSTED ? out->low : out->upper[part], work);
		}
		_lrg_air_fft_free (fft);
	}
	g_mutex_unlock (&store->lock);
}

/* Between the samples of @x, whose rate is low, with 16 of them. */
static void
interpolate (const gfloat *x,
             guint         n,
             gdouble       ratio,
             gfloat        gain,
             gfloat       *out,
             guint         n_out)
{
	enum { TAPS = 16, PHASES = 256 };
	static gfloat table[PHASES + 1][TAPS];
	static gsize  ready = 0;
	guint         i;

	if (g_once_init_enter (&ready))
	{
		guint p;
		gint  k;

		for (p = 0; p <= PHASES; p++)
			for (k = 0; k < TAPS; k++)
			{
				const gdouble d = (gdouble) p / PHASES + TAPS / 2 - 1 - k;
				const gdouble w = d / (TAPS / 2);

				table[p][k] = (gfloat) ((fabs (d) < 1e-9 ? 1.0 : sin (G_PI * d) / (G_PI * d))
				                        * (fabs (w) < 1.0 ? 0.42 + 0.5 * cos (G_PI * w) + 0.08 * cos (2.0 * G_PI * w) : 0.0));
			}
		g_once_init_leave (&ready, 1);
	}
	for (i = 0; i < n_out; i++)
	{
		const gdouble at = i * ratio;
		const gint    base = (gint) at;
		const gdouble phase = (at - base) * PHASES;
		const guint   p = (guint) phase;
		const gfloat  t = (gfloat) (phase - p);
		gfloat        sum = 0.0f;
		gint          k;

		for (k = 0; k < TAPS; k++)
		{
			const gint j = base - TAPS / 2 + 1 + k;

			if (j >= 0 && j < (gint) n)
				sum += x[j] * (table[p][k] + t * (table[p + 1u][k] - table[p][k]));
		}
		out[i] += sum * gain;
	}
}

/* How fast an echogram of milliseconds falls, a second, between 5 and 25 dB
 * below all of it, when it falls by @more on top; 0 when it is too short to
 * tell. */
static gfloat
fall_of (const gfloat *energy,
         guint         n,
         gfloat        more)
{
	const gdouble step = exp (-0.001 * more);
	gdouble       scale = 1.0;
	gdouble total = 0.0;
	gdouble left;
	gint    t5 = -1;
	gint    t25 = -1;
	guint   i;

	for (i = 0; i < n; i++, scale *= step)
		total += energy[i] * scale;
	left = total;
	scale = 1.0;
	for (i = 0; i < n && t25 < 0; i++, scale *= step)
	{
		left -= energy[i] * scale;
		if (t5 < 0 && left < total * 0.31623)
			t5 = (gint) i;
		if (left < total * 0.0031623)
			t25 = (gint) i;
	}
	/* the end of the recording is no decay */
	return t25 > t5 && t25 < (gint) n - 20 ? 4605.2f / (gfloat) (t25 - t5) : 0.0f;
}

/* What the energy of the waves in an octave, @bin ms after the first arrival, is
 * to be multiplied with: the walls of the table against those of the solver.
 * @rest: what is there and was in no room, which walls do not take from. */
static gfloat
as_table (const gfloat *table,
          const gfloat *solver,
          const gfloat *rest,
          guint         bin)
{
	return CLAMP ((table[bin] + rest[bin]) / MAX (solver[bin] + rest[bin], 1e-25f), 0.0f, 4.0f);
}

/* What the octaves above the waves are to be multiplied with, because only a
 * part of what @found, the energy in the highest octave of the waves, is apart
 * from the rooms (@solver, with its own walls, and @spread) and what comes first
 * goes on in them. */
static void
carried_on (const AirImpulse *impulse,
            const Waves      *waves,
            const gfloat     *solver,
            gfloat            spread,
            guint             n_bins,
            gfloat           *out)
{
	const guint t = waves->bands - 1u;
	gdouble     found = 0.0;
	gdouble     rooms = 0.0;
	guint       i;

	for (i = 0; i < n_bins; i++)
	{
		found += 1e-3 * (i < waves->n_envelope ? waves->envelope[i] : 0.0f);
		rooms += 1e-3 * solver[i] * spread;
	}
	for (i = 0; i < impulse->n_echoes; i++)
		rooms += pow (10.0, -0.1 * impulse->echoes[i].loss[t]) / ((gdouble) impulse->echoes[i].length * impulse->echoes[i].length);
	if (!impulse->path.in_sight)
		rooms += pow (10.0, -0.1 * impulse->path.loss[t]) / ((gdouble) impulse->path.length * impulse->path.length);
	/* the next octave still knows more of it */
	for (i = 0; i < 2; i++)
		out[i] = (gfloat) pow (CLAMP (found / MAX (rooms, 1e-20), 0.05, 20.0), CARRIED + (i == 0 ? CARRIED_NEXT : 0.0f) - 1.0f)
		         * powf (waves->lift, CARRIED_LOW + (i == 0 ? CARRIED_NEXT : 0.0f));
}

/* Whether a place is outside, where no sound stays. */
static gboolean
is_outside (LrgAirSnapshot *snap,
            const gfloat   *point)
{
	const LrgAirRoom *room = lrg_air_snapshot_find_room (snap, lrg_air_snapshot_get_room_at (snap, point));

	return room != NULL && room->outside;
}

/* The response as it is when the two see each other, or as it is when they do
 * not. */
static AirImpulse *
make_impulse (LrgAirResponses *store,
              LrgAirPaths     *paths,
              const gfloat    *source,
              const gfloat    *listener,
              guint            rate,
              gfloat           seconds,
              gboolean         in_sight)
{
	AirImpulse        *impulse = g_new0 (AirImpulse, 1);
	LrgAirSnapshot    *snap = lrg_air_paths_get_snapshot (paths);
	Noise             *noise = noise_for (rate);
	const guint        n_bins = MAX ((guint) (seconds * 1000.0f), 16u);
	g_autofree gfloat *open = g_new (gfloat, (gsize) LRG_AIR_N_BANDS * n_bins);
	g_autofree gfloat *all = g_new (gfloat, (gsize) LRG_AIR_N_BANDS * n_bins);
	g_autofree gfloat *energy = g_new0 (gfloat, (gsize) LRG_AIR_N_BANDS * n_bins);
	g_autofree gfloat *solver = NULL;      /* of the octaves of the waves */
	g_autofree gfloat *rest = g_new0 (gfloat, n_bins);
	gfloat            *mono[2];
	gfloat             model[LRG_AIR_N_BANDS] = { 0.0f };
	gfloat             spread[LRG_AIR_N_BANDS];
	gfloat             faster = 0.0f;
	gfloat             carried[2] = { 1.0f, 1.0f };     /* in the next octave, in those after it */
	Waves              waves;
	guint              used = n_bins;
	guint              lead;
	guint              n;
	guint              b;
	guint              e;
	guint              i;

	impulse->stamp = store != NULL ? _lrg_air_responses_get_stamp (store) : 0;
	impulse->has_path = lrg_air_paths_find (paths, source, &impulse->path);
	impulse->distance = MAX (distance3 (source, listener), 0.05f);
	if (impulse->has_path)
		see_as (&impulse->path, in_sight);
	if (!impulse->has_path || !impulse->path.in_sight)
		impulse->n_walls = lrg_air_snapshot_get_wall_loss (snap, source, listener, impulse->wall_loss);
	if (impulse->has_path)
		lrg_air_paths_get_decay (paths, source, FALSE, 1e-3f, n_bins, open);
	else
		memset (open, 0, (gsize) LRG_AIR_N_BANDS * n_bins * sizeof (gfloat));
	lrg_air_paths_get_decay (paths, source, TRUE, 1e-3f, n_bins, all);
	if (impulse->has_path)
		sum_model (paths, source, open, n_bins, in_sight ? 1 : 0, model);
	memset (&waves, 0, sizeof waves);
	if (impulse->has_path)
		find_waves (store, paths, source, listener, impulse->path.in_sight, model, &waves);
	impulse->top = top_of (waves.bands);
	if (waves.bands > 0)
	{
		const gfloat *highest;

		solver = g_new (gfloat, (gsize) waves.bands * n_bins);
		_lrg_air_paths_get_decay_of_waves (paths, source, waves.bands, 1e-3f, n_bins, solver);
		highest = solver + (gsize) (waves.bands - 1u) * n_bins;
		if (is_outside (snap, source) && is_outside (snap, listener))
			for (i = 0; i < waves.n_envelope && i < n_bins; i++)
				rest[i] = MAX (waves.envelope[i] - highest[i], 0.0f);
		/* Low modes along one axis ring longer than sound from everywhere
		 * would.  High notes are scattered by whatever is in a room, so
		 * above the waves it falls as fast as the rooms say. */
		{
			const gfloat found = fall_of (waves.envelope, waves.n_envelope, 0.0f);
			const gfloat even = fall_of (highest, n_bins, 0.0f);
			gfloat       step = 0.5f * (even - found);

			/* it falls fast at first and slowly at the end, so by trying */
			for (i = 0; found > 0.0f && even > found && i < 7; i++, step *= 0.5f)
				if (fall_of (waves.envelope, waves.n_envelope, faster + step) < even)
					faster += step;
		}
	}
	impulse->quality = waves.bands > 0 ? waves.fresh : 0.0f;
	/* out of sight the waves have the first arrival in them */
	impulse->arrival_gain = !impulse->has_path ? 0.0f : impulse->path.in_sight || waves.bands == 0 ? 1.0f : sqrtf (1.0f - waves.hidden);
	impulse->hidden_gain = in_sight ? 0.0f : impulse->arrival_gain;
	if (impulse->has_path && impulse->path.in_sight)
		impulse->n_echoes = lrg_air_paths_find_echoes (paths, source, impulse->echoes, AIR_MAX_ECHOES);

	_lrg_air_paths_get_spread (paths, source, spread);
	/* outside there are no rooms to hold it against */
	if (waves.bands > 0 && !(is_outside (snap, source) && is_outside (snap, listener)))
		carried_on (impulse, &waves, solver + (gsize) (waves.bands - 1u) * n_bins, spread[waves.bands - 1u], n_bins, carried);
	for (b = 0; b < LRG_AIR_N_BANDS; b++)
	{
		gfloat *out = energy + (gsize) b * n_bins;

		if (waves.bands == 0)
			for (i = 0; i < n_bins; i++)
				out[i] = open[(gsize) b * n_bins + i] * spread[b];
		else
		{
			const guint   t = waves.bands - 1u;
			const gfloat *mine = open + (gsize) b * n_bins;
			const gfloat *highest = solver + (gsize) t * n_bins;
			const guint   end = waves.n_envelope > 0 ? waves.n_envelope - 1u : 0;
			const guint   fade = 30;
			/* dB a metre that air takes more of this octave */
			const gfloat  thinner = MAX (lrg_air_attenuation (lrg_air_band_frequency (b), 293.15f, 0.5f, 101325.0f)
			                             - lrg_air_attenuation (lrg_air_band_frequency (t), 293.15f, 0.5f, 101325.0f), 0.0f);
			const guint   from = MIN (waves.end > 50u ? waves.end - 50u : 0, n_bins - 1u);
			const gfloat  tail = b <= t ? waves.tail[b] * (b >= TRUSTED ? as_table (mine, solver + (gsize) b * n_bins, rest, from) : 1.0f) : 0.0f;

			for (i = 0; i < n_bins; i++)
			{
				gfloat v;

				if (b <= t)
				{
					/* the waves have it, to their end; then it goes on from
					 * there as its room does */
					if (i + fade < waves.end)
						continue;
					v = tail * mine[i] / MAX (mine[from], 1e-25f);
					if (i < waves.end)
						v *= (gfloat) (i + fade - waves.end) / (gfloat) fade;
				}
				else
				{
					const gfloat s = MIN (0.7071f * MAX (impulse->top, BEND_FROM) / lrg_air_band_frequency (b), 1.0f);
					const gfloat first = expf (-((gfloat) i + 0.5f) * 1e-3f / BEND_TIME);
					const gfloat bend = s * first + (1.0f - first) * powf (s, 0.35f);

					if (i <= end)
						/* what is in no room only loses to the air */
						v = waves.envelope[i]
						    * (mine[i] + rest[i] * powf (10.0f, -0.1f * thinner * (impulse->path.length + 1e-3f * SPEED * (gfloat) i)))
						    / MAX (highest[i] + rest[i], 1e-25f);
					else
						v = waves.envelope[end] * mine[i] / MAX (highest[MIN (end, n_bins - 1u)], 1e-25f);
					v *= carried[b == t + 1u ? 0 : 1] * expf (-faster * 1e-3f * (gfloat) MIN (i, end)) * (1.0f - waves.hidden + waves.hidden * bend);
				}
				out[i] = v;
			}
		}
		/* echoes that are played apart are not in it a second time */
		if (b >= waves.bands)
			for (e = 0; e < impulse->n_echoes; e++)
			{
				const LrgAirEcho *echo = &impulse->echoes[e];
				const gint        at = (gint) ((echo->length - impulse->path.length) / SPEED * 1000.0f);
				gfloat            part = 1000.0f * powf (10.0f, -0.1f * echo->loss[b]) / (echo->length * echo->length) / 3.0f;
				gint              k;

				for (k = MAX (at - 1, 0); k <= at + 1 && k < (gint) n_bins; k++)
					out[k] = MAX (out[k] - part, 0.1f * out[k]);
			}
		for (i = 0; i < n_bins; i++)
			out[i] += MAX (all[b * n_bins + i] - open[b * n_bins + i], 0.0f);
	}

	/* what is 65 dB below all of it is left out */
	{
		gdouble total = 0.0;
		gdouble tail = 0.0;

		for (b = 0; b < LRG_AIR_N_BANDS; b++)
			for (i = 0; i < n_bins; i++)
				total += energy[b * n_bins + i];
		for (i = 0; i < waves.n_envelope && i < n_bins; i++)
			total += waves.envelope[i] * waves.bands;
		while (used > 16)
		{
			for (b = 0; b < LRG_AIR_N_BANDS; b++)
				tail += energy[b * n_bins + used - 1u];
			if (used <= waves.n_envelope)
				tail += waves.envelope[used - 1u] * waves.bands;
			if (tail > 3e-7 * total)
				break;
			used--;
		}
		if (total <= 0.0)
			used = 0;
	}

	impulse->lead = MIN (lead_of (waves.bands), impulse->path.length / SPEED);
	lead = (guint) (impulse->lead * (gfloat) rate);
	impulse->lead = (gfloat) lead / (gfloat) rate;
	n = used > 0 ? lead + (guint) ((gfloat) used * 1e-3f * (gfloat) rate) : 0;
	mono[0] = g_new0 (gfloat, n + 1u);
	mono[1] = g_new0 (gfloat, n + 1u);
	if (waves.bands > 0 && n > 0)
	{
		const gfloat low_rate = rate_of (waves.bands);
		const guint  skip = (guint) ((lead_of (waves.bands) - impulse->lead) * low_rate);

		/* the walls of the solver are one curve through 63, 125 and 250 Hz,
		 * which soft things are too steep for: from 250 Hz on each octave is
		 * brought to what the table takes */
		for (b = TRUSTED; b < waves.bands; b++)
			for (i = 0; i < waves.n_low; i++)
			{
				const gint  at = (gint) (((gfloat) i / low_rate - lead_of (waves.bands)) * 1000.0f);
				const guint bin = (guint) CLAMP (at, 0, (gint) n_bins - 1);

				waves.low[i] += waves.upper[b][i] * sqrtf (as_table (open + (gsize) b * n_bins, solver + (gsize) b * n_bins, rest, bin));
			}
		if (skip < waves.n_low)
			interpolate (waves.low + skip, waves.n_low - skip, (gdouble) low_rate / rate, low_rate / (gfloat) rate, mono[0], n);
		memcpy (mono[1], mono[0], n * sizeof (gfloat));
	}
	for (b = 0; b < LRG_AIR_N_BANDS && n > 0; b++)
	{
		const gfloat *out = energy + (gsize) b * n_bins;
		const gfloat  per_bin = (gfloat) rate * 1e-3f;
		guint         ear;
		guint         bin;

		for (bin = 0; bin < used; bin++)
		{
			const gfloat g0 = sqrtf (out[bin] / (gfloat) rate);
			const gfloat g1 = sqrtf (out[MIN (bin + 1u, n_bins - 1u)] / (gfloat) rate);
			const guint  first = lead + (guint) ((gfloat) bin * per_bin);
			const guint  last = MIN (lead + (guint) ((gfloat) (bin + 1u) * per_bin), n);

			if (g0 <= 0.0f && g1 <= 0.0f)
				continue;
			for (ear = 0; ear < 2; ear++)
				for (i = first; i < last; i++)
					mono[ear][i] += noise->band[b][ear][i % NOISE] * (g0 + (g1 - g0) * (gfloat) (i - first) / per_bin);
		}
	}

	/* the first 10 ms belong to the direction it comes from, 20 ms do not */
	{
		const guint full = lead + (guint) (0.010f * (gfloat) rate);
		const guint none = lead + (guint) (0.020f * (gfloat) rate);
		const guint tail = MIN ((guint) (0.02f * (gfloat) rate), n);

		impulse->n_late = n;
		impulse->n_early = MIN (none, n);
		impulse->early = g_new0 (gfloat, impulse->n_early + 1u);
		for (i = 0; i < tail; i++)
		{
			mono[0][n - 1u - i] *= (gfloat) i / (gfloat) tail;
			mono[1][n - 1u - i] *= (gfloat) i / (gfloat) tail;
		}
		for (i = 0; i < impulse->n_early; i++)
		{
			const gfloat w = i < full ? 1.0f : 1.0f - (gfloat) (i - full) / (gfloat) (none - full);

			impulse->early[i] = mono[0][i] * w;
			mono[0][i] *= 1.0f - w;
			mono[1][i] *= 1.0f - w;
		}
		impulse->left = mono[0];
		impulse->right = mono[1];
	}
	g_free (waves.low);
	for (b = 0; b < MAX_WAVE; b++)
		g_free (waves.upper[b]);
	g_free (waves.envelope);
	noise_release (noise);
	return impulse;
}

/* Adds @part of what @from has to @to, whose first arrival is @later samples
 * further on. */
static void
add_part (gfloat      **to,
          guint        *n_to,
          const gfloat *from,
          guint         n_from,
          gint          later,
          gfloat        rest,
          gfloat        part)
{
	const guint n = (guint) MAX (MAX ((gint) *n_to, (gint) n_from + later), 0);
	gfloat     *out = g_new0 (gfloat, n + 1u);
	gdouble     energy[2] = { 0.0, 0.0 };
	gdouble     got = 0.0;
	guint       i;

	for (i = 0; i < n; i++)
	{
		const gint   k = (gint) i - later;
		const gfloat a = i < *n_to ? (*to)[i] : 0.0f;
		const gfloat b = k >= 0 && k < (gint) n_from ? from[k] : 0.0f;

		out[i] = rest * a + part * b;
		energy[0] += (gdouble) a * a;
		energy[1] += (gdouble) b * b;
		got += (gdouble) out[i] * out[i];
	}
	/* the two are alike in part: the energy goes from one to the other */
	if (got > 0.0)
	{
		const gfloat scale = (gfloat) sqrt ((rest * energy[0] + part * energy[1]) / got);

		for (i = 0; i < n; i++)
			out[i] *= scale;
	}
	g_free (*to);
	*to = out;
	*n_to = n;
}

AirImpulse *
_lrg_air_impulse_new (LrgAirResponses *store,
                      LrgAirPaths     *paths,
                      const gfloat    *source,
                      const gfloat    *listener,
                      guint            rate,
                      gfloat           seconds)
{
	gfloat       beside[LRG_AIR_N_BANDS];
	const gfloat sight = _lrg_air_paths_get_sight (paths, source, beside);
	AirImpulse  *seen = NULL;
	AirImpulse  *hidden = NULL;
	AirImpulse  *impulse;
	AirImpulse  *other;
	LrgAirPath   path;
	guint        i;
	guint        b;

	if (sight > 0.0f)
		seen = make_impulse (store, paths, source, listener, rate, seconds, TRUE);
	if (sight < 1.0f)
		hidden = make_impulse (store, paths, source, listener, rate, seconds, FALSE);
	if (seen == NULL)
		return hidden;
	/* At the edge of sight nothing changes in a step.  What is known of the
	 * rooms is for places that see each other and for others that do not, and
	 * one goes over into the other.  The one that begins earlier is added to. */
	impulse = hidden == NULL || seen->lead >= hidden->lead ? seen : hidden;
	other = impulse == seen ? hidden : seen;
	if (other != NULL)
	{
		const gint   later = (gint) roundf ((impulse->lead - other->lead) * (gfloat) rate);
		const gfloat part = other == seen ? sight : 1.0f - sight;
		guint        n_right = impulse->n_late;

		add_part (&impulse->early, &impulse->n_early, other->early, other->n_early, later, 1.0f - part, part);
		add_part (&impulse->right, &n_right, other->right, other->n_late, later, 1.0f - part, part);
		add_part (&impulse->left, &impulse->n_late, other->left, other->n_late, later, 1.0f - part, part);
		impulse->quality = sight * seen->quality + (1.0f - sight) * hidden->quality;
		impulse->top = MAX (seen->top, hidden->top);
		impulse->hidden_gain = hidden->arrival_gain;
		impulse->arrival_gain = sight + (1.0f - sight) * hidden->arrival_gain;
		impulse->n_walls = hidden->n_walls;
		memcpy (impulse->wall_loss, hidden->wall_loss, sizeof impulse->wall_loss);
		impulse->n_echoes = seen->n_echoes;
		if (impulse != seen)
			memcpy (impulse->echoes, seen->echoes, sizeof impulse->echoes);
		for (i = 0; i < impulse->n_echoes; i++)
			for (b = 0; b < LRG_AIR_N_BANDS; b++)
				impulse->echoes[i].loss[b] -= 20.0f * log10f (sight);
	}
	/* the path as it is, with what an edge beside it takes; waves know of that */
	(void) lrg_air_paths_find (paths, source, &path);
	impulse->path = path;
	if (path.in_sight)
		impulse->n_walls = 0;
	for (b = 0; b < LRG_AIR_N_BANDS; b++)
		if (lrg_air_band_frequency (b) > impulse->top)
			impulse->path.loss[b] += beside[b];
	_lrg_air_impulse_free (other);
	return impulse;
}

/* ==========================================================================
 * All of it for one ear without a head
 * ========================================================================== */

/* Adds an arrival to a spectrum: @length metres late, with the loss of each
 * octave, and only above @from Hz. */
static void
add_arrival (gfloat       *re,
             gfloat       *im,
             guint         size,
             guint         rate,
             gfloat        length,
             const gfloat *loss,
             gfloat        gain,
             gfloat        from)
{
	const gdouble delay = length / SPEED;
	guint         i;

	for (i = 0; i <= size / 2u; i++)
	{
		const gfloat  f = (gfloat) i * (gfloat) rate / (gfloat) size;
		const gfloat  octave = CLAMP (log2f (MAX (f, 1.0f) / 62.5f), 0.0f, 7.0f);
		const guint   b = MIN ((guint) octave, LRG_AIR_N_BANDS - 2u);
		const gfloat  t = octave - (gfloat) b;
		const gfloat  db = loss[b] + (loss[b + 1u] - loss[b]) * t;
		const gdouble phase = -2.0 * G_PI * fmod (f * delay, 1.0);
		gfloat        g = gain * powf (10.0f, -0.05f * db) / length;

		if (from > 0.0f)
			g *= sqrtf (above (f, from));
		re[i] += g * (gfloat) cos (phase);
		im[i] += g * (gfloat) sin (phase);
	}
}

gfloat *
lrg_air_responses_make_response (LrgAirResponses *self,
                                 LrgAirPaths     *paths,
                                 const gfloat    *source,
                                 guint            rate,
                                 gfloat           seconds,
                                 guint           *out_n,
                                 gfloat          *out_top)
{
	AirImpulse        *impulse;
	gfloat             listener[3];
	guint              size = 1024;
	guint              n;
	guint              start;
	AirFft            *fft;
	g_autofree gfloat *re = NULL;
	g_autofree gfloat *im = NULL;
	g_autofree gfloat *work = NULL;
	gfloat            *out;
	guint              e;
	guint              i;

	g_return_val_if_fail (self == NULL || LRG_IS_AIR_RESPONSES (self), NULL);
	g_return_val_if_fail (LRG_IS_AIR_PATHS (paths) && source != NULL && out_n != NULL, NULL);
	g_return_val_if_fail (rate >= 8000 && rate <= 192000 && seconds > 0.0f && seconds <= 20.0f, NULL);

	_lrg_air_paths_get_listener (paths, listener);
	impulse = _lrg_air_impulse_new (self, paths, source, listener, rate, seconds);
	n = (guint) (seconds * (gfloat) rate);
	while (size < n + rate / 4u)
		size *= 2u;
	fft = _lrg_air_fft_new (size);
	re = g_new0 (gfloat, size / 2u + 1u);
	im = g_new0 (gfloat, size / 2u + 1u);
	work = g_new (gfloat, 2u * size);
	out = g_new (gfloat, size);
	if (impulse->arrival_gain > 0.0f)
		add_arrival (re, im, size, rate, impulse->path.length, impulse->path.loss, impulse->arrival_gain, 0.0f);
	for (e = 0; e < impulse->n_echoes; e++)
		add_arrival (re, im, size, rate, impulse->echoes[e].length, impulse->echoes[e].loss, 1.0f, impulse->top);
	if (impulse->n_walls > 0)
		add_arrival (re, im, size, rate, impulse->distance, impulse->wall_loss, 1.0f, 0.0f);
	_lrg_air_fft_inverse (fft, re, im, out, work);
	_lrg_air_fft_free (fft);
	/* the rest from its first arrival on */
	start = (guint) (MAX ((impulse->has_path ? impulse->path.length : impulse->distance) / SPEED - impulse->lead, 0.0f) * (gfloat) rate);
	for (i = 0; i < impulse->n_late && start + i < n; i++)
		out[start + i] += impulse->left[i] + (i < impulse->n_early ? impulse->early[i] : 0.0f);
	if (out_top != NULL)
		*out_top = impulse->top;
	_lrg_air_impulse_free (impulse);
	*out_n = n;
	return out;
}
