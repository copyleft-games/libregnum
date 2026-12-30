/* lrg-vehicle-replica.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The vehicles of a server on the machine of a player.
 *
 * The own vehicle: each tick has a number of this side.  Before a tick everything that can go
 * back in time is kept, after it a sum over the vehicle and where its body is.  The server
 * says "after your tick n it was here"; when that is not where it was here, tick n is loaded,
 * the server's word put over it, and the ticks since then are simulated again.
 *
 * The others: a few records with the server's ticks, and a clock that runs with the server's
 * and a little behind it.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../core/lrg-math3d.h"
#include "../net/lrg-squeeze-private.h"
#include "../replay/lrg-sim-stateful.h"
#include "lrg-vehicle-net-private.h"
#include "lrg-vehicle-replica.h"

#define KEPT        (128u)      /* ticks */
#define RECORDS     (16u)       /* of each other vehicle */
#define DELAY       (6u)
#define GUESSES     (15.0)      /* ticks that a vehicle goes on without news */
#define SMOOTH_GAP  (12u)       /* ticks: after a longer one that began at rest it stood */
#define CLOCK_JUMP  (30.0)      /* ticks */
#define CLOCK_PULL  (0.1)       /* share of the difference that each page takes away */

/* The own vehicle is left alone within these: the rounding of nobody, but the small
 * differences of two worlds.  Guesses. */
#define NEAR_PLACE  (0.02)      /* m */
#define NEAR_TURN   (0.01)      /* rad */
#define NEAR_SPEED  (0.1)       /* m/s */
#define NEAR_SPIN   (0.05)      /* rad/s */

#define ASK_SOON    (60u)       /* ticks from one whole state to the next, when it was put right */
#define ASK_LATER   (600u)      /* and when it only is not the same to the bit */

#define ASIDE_KEEPS (0.85)      /* share of what is seen of a correction from tick to tick */
#define ASIDE_MOST  (3.0)       /* m; more than that is seen to jump */

#define NEWEST      (G_MAXUINT32 - 256u)

typedef struct
{
	guint32         tick;
	LrgVehicleShown shown;
} Record;

typedef struct
{
	guint                     id;
	LrgMotorVehicleComponent *component;   /* NULL: nobody added it here */
	gboolean                  told;        /* "appeared" was emitted */
	Record                    records[RECORDS];
	guint                     n;
	guint32                   slow_tick;
	gboolean                  has_slow;
	LrgVehicleSlow            slow;        /* for a component that comes later */
	guint32                   gone;        /* the server's tick at which it had gone, 0: never */
	gdouble                   turned[LRG_VEHICLE_WIRE_WHEELS];
} Other;

typedef struct
{
	guint32       tick;                    /* 0: none */
	LrgMotorInput input;
	gdouble       clock;                   /* at which the others were shown */
	GBytes       *vehicle;                 /* after this tick */
	GBytes       *rest;
	guint32       sum;
	LrgBodyState  body;
	gboolean      has_body;
} Kept;

struct _LrgVehicleReplica
{
	GObject        parent_instance;
	LrgSimulation *simulation;
	GPtrArray     *others;                 /* Other, also the own one, by id */

	gdouble        clock;                  /* the server's tick now, as far as one can tell */
	gboolean       has_clock;
	guint          delay;

	guint32        newest;                 /* page */
	guint32        before;                 /* a bit for each of the 32 pages before that one */

	guint          own;
	guint32        own_tick;               /* the server's, of what is known of the own one */
	guint32        tick;                   /* of this side, the last that was simulated */
	guint32        acked;                  /* the last that the server has driven */
	LrgMotorInput  input;
	Kept           kept[KEPT];

	gboolean       has_word;               /* what the server said last waits for the next step */
	guint32        word_tick;
	guint32        word_sum;
	LrgBodyState   word;

	gboolean       wants;
	gboolean       ever;                   /* a whole state was put in */
	guint32        since;                  /* ticks since then */
	GByteArray    *whole;                  /* comes in parts */
	guint32        whole_input;
	guint32        whole_size;
	guint32        whole_part;
	guint32        whole_got;
	guint32        whole_done;             /* the input tick of the last one that was complete */
	GBytes        *ready;                  /* waits for the next step */

	gdouble        aside[3];
	gfloat         aside_turn[4];

	gdouble        error;
	guint64        n_corrections;
	guint64        n_replayed;
	guint64        n_exact;
};

enum
{
	SIGNAL_APPEARED,
	SIGNAL_LEFT,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

G_DEFINE_FINAL_TYPE (LrgVehicleReplica, lrg_vehicle_replica, G_TYPE_OBJECT)

/* ----------------------------------------------------------------- who there is ---- */

static void
other_free (gpointer data)
{
	Other *self = (Other *) data;

	g_clear_object (&self->component);
	g_free (self);
}

static Other *
find_other (LrgVehicleReplica *self,
            guint              id,
            gboolean           make)
{
	guint  low = 0, high = self->others->len;
	Other *other;

	while (low < high)
	{
		const guint middle = (low + high) / 2u;

		if (((Other *) g_ptr_array_index (self->others, middle))->id < id)
			low = middle + 1u;
		else
			high = middle;
	}
	if (low < self->others->len && ((Other *) g_ptr_array_index (self->others, low))->id == id)
		return (Other *) g_ptr_array_index (self->others, low);
	if (!make)
		return NULL;
	other = g_new0 (Other, 1);
	other->id = id;
	g_ptr_array_insert (self->others, (gint) low, other);
	return other;
}

static LrgMotorVehicleComponent *
own_vehicle (LrgVehicleReplica *self)
{
	const Other *other = self->own != 0 ? find_other (self, self->own, FALSE) : NULL;

	return other != NULL ? other->component : NULL;
}

static void
drop_whole (LrgVehicleReplica *self)
{
	g_clear_pointer (&self->whole, g_byte_array_unref);
	self->whole_input = self->whole_got = 0;
}

static void
forget_kept (LrgVehicleReplica *self)
{
	guint i;

	for (i = 0; i < KEPT; i++)
	{
		g_clear_pointer (&self->kept[i].vehicle, g_bytes_unref);
		g_clear_pointer (&self->kept[i].rest, g_bytes_unref);
		self->kept[i].tick = 0;
	}
}

static void
no_aside (LrgVehicleReplica *self)
{
	memset (self->aside, 0, sizeof self->aside);
	self->aside_turn[0] = self->aside_turn[1] = self->aside_turn[2] = 0.0f;
	self->aside_turn[3] = 1.0f;
}

/* The player got into another vehicle, or out. */
static void
set_own (LrgVehicleReplica *self,
         guint              id)
{
	LrgMotorVehicleComponent *was = own_vehicle (self), *is;

	if (id == self->own)
		return;
	if (was != NULL)
	{
		_lrg_motor_vehicle_component_set_aside (was, NULL, NULL);
		_lrg_motor_vehicle_component_set_guided (was, TRUE);
	}
	self->own = id;
	is = own_vehicle (self);
	if (is != NULL)
		_lrg_motor_vehicle_component_set_guided (is, FALSE);
	forget_kept (self);
	drop_whole (self);
	no_aside (self);
	g_clear_pointer (&self->ready, g_bytes_unref);
	self->tick = self->acked = self->whole_done = 0;
	self->has_word = FALSE;
	self->wants = id != 0;
	self->ever = FALSE;
	self->since = 0;
	self->error = 0.0;
	lrg_motor_input_init (&self->input);
}

gboolean
lrg_vehicle_replica_add (LrgVehicleReplica        *self,
                         guint                     id,
                         LrgMotorVehicleComponent *vehicle)
{
	Other *other;

	g_return_val_if_fail (LRG_IS_VEHICLE_REPLICA (self), FALSE);
	g_return_val_if_fail (id != 0, FALSE);
	g_return_val_if_fail (LRG_IS_MOTOR_VEHICLE_COMPONENT (vehicle), FALSE);

	other = find_other (self, id, TRUE);
	if (other->component != NULL)
		return FALSE;
	other->component = (LrgMotorVehicleComponent *) g_object_ref (vehicle);
	_lrg_motor_vehicle_component_set_guided (vehicle, id != self->own);
	if (other->has_slow && id != self->own)
		_lrg_motor_vehicle_component_put_slow (vehicle, &other->slow);
	return TRUE;
}

gboolean
lrg_vehicle_replica_remove (LrgVehicleReplica *self,
                            guint              id)
{
	Other *other;

	g_return_val_if_fail (LRG_IS_VEHICLE_REPLICA (self), FALSE);

	other = find_other (self, id, FALSE);
	if (other == NULL || other->component == NULL)
		return FALSE;
	_lrg_motor_vehicle_component_set_aside (other->component, NULL, NULL);
	_lrg_motor_vehicle_component_set_guided (other->component, FALSE);
	g_clear_object (&other->component);
	if (id == self->own)
		forget_kept (self);
	return TRUE;
}

/* --------------------------------------------------------------- the others ---- */

static gboolean
is_at_rest (const LrgVehicleShown *shown)
{
	guint i;

	for (i = 0; i < 3; i++)
		if (fabs (shown->speed[i]) > 0.05 || fabs (shown->spin[i]) > 0.05)
			return FALSE;
	return TRUE;
}

/* Puts a record where its tick belongs. */
static void
keep_record (Other                 *other,
             guint32                tick,
             const LrgVehicleShown *shown)
{
	guint at = other->n;

	while (at > 0 && other->records[at - 1u].tick > tick)
		at--;
	if (at > 0 && other->records[at - 1u].tick == tick)
		return;
	if (other->n == RECORDS)
	{
		/* older than all that are kept */
		if (at == 0)
			return;
		memmove (&other->records[0], &other->records[1], (RECORDS - 1u) * sizeof (Record));
		other->n--;
		at--;
	}
	memmove (&other->records[at + 1u], &other->records[at], (other->n - at) * sizeof (Record));
	other->records[at].tick = tick;
	other->records[at].shown = *shown;
	other->n++;
}

static gdouble
between (gdouble a,
         gdouble b,
         gdouble share)
{
	return a + (b - a) * share;
}

/* How a vehicle was at a tick of the server. */
static gboolean
look_up (const Other     *other,
         gdouble          tick,
         LrgVehicleShown *out)
{
	const LrgVehicleShown *a, *b;
	gdouble                share, span, from;
	guint                  i = 0, k;
	gfloat                 one[4], two[4], turn[4];

	if (other->n == 0)
		return FALSE;
	while (i < other->n && (gdouble) other->records[i].tick <= tick)
		i++;
	if (i == 0)
	{
		*out = other->records[0].shown;
		return TRUE;
	}
	a = &other->records[i - 1u].shown;
	from = (gdouble) other->records[i - 1u].tick;
	if (i == other->n)
	{
		/* no news: on as it went, for a while */
		const gdouble seconds = MIN (tick - from, GUESSES) / 60.0;
		gfloat        spun[3], over[4];
		gdouble       size;

		*out = *a;
		if (is_at_rest (a))
			return TRUE;
		for (k = 0; k < 3; k++)
		{
			out->at[k] += a->speed[k] * seconds;
			spun[k] = (gfloat) (a->spin[k] * seconds * 0.5);
		}
		size = sqrt (1.0 + (gdouble) (spun[0] * spun[0] + spun[1] * spun[1] + spun[2] * spun[2]));
		for (k = 0; k < 3; k++)
			over[k] = (gfloat) ((gdouble) spun[k] / size);
		over[3] = (gfloat) (1.0 / size);
		for (k = 0; k < 4; k++)
			one[k] = (gfloat) a->turn[k];
		lrg_math3d_quat_multiply (over, one, turn);
		for (k = 0; k < 4; k++)
			out->turn[k] = (gdouble) turn[k];
		return TRUE;
	}

	b = &other->records[i].shown;
	span = (gdouble) (other->records[i].tick - other->records[i - 1u].tick);
	/* what stands is not said again: it stood until just before the news */
	if (span > SMOOTH_GAP && is_at_rest (a))
	{
		from = (gdouble) other->records[i].tick - 3.0;
		if (tick <= from)
		{
			*out = *a;
			return TRUE;
		}
		span = 3.0;
	}
	share = CLAMP ((tick - from) / span, 0.0, 1.0);
	/* what does not lie between two is that of the nearer one */
	*out = share < 0.5 ? *a : *b;
	{
		const gdouble s = share, seconds = span / 60.0;
		const gdouble h1 = (2.0 * s - 3.0) * s * s + 1.0, h2 = ((s - 2.0) * s + 1.0) * s, h3 = (3.0 - 2.0 * s) * s * s, h4 = (s - 1.0) * s * s;

		for (k = 0; k < 3; k++)
		{
			out->at[k] = h1 * a->at[k] + h2 * seconds * a->speed[k] + h3 * b->at[k] + h4 * seconds * b->speed[k];
			out->speed[k] = between (a->speed[k], b->speed[k], s);
			out->spin[k] = between (a->spin[k], b->spin[k], s);
		}
	}
	for (k = 0; k < 4; k++)
	{
		one[k] = (gfloat) a->turn[k];
		two[k] = (gfloat) b->turn[k];
	}
	lrg_math3d_quat_slerp (one, two, (gfloat) share, turn);
	for (k = 0; k < 4; k++)
		out->turn[k] = (gdouble) turn[k];
	out->rack = between (a->rack, b->rack, share);
	out->rpm = between (a->rpm, b->rpm, share);
	for (k = 0; k < MIN (a->n_wheels, b->n_wheels); k++)
	{
		LrgVehicleShownWheel       *wheel = &out->wheels[k];
		const LrgVehicleShownWheel *wa = &a->wheels[k], *wb = &b->wheels[k];

		wheel->height = between (wa->height, wb->height, share);
		wheel->spin = between (wa->spin, wb->spin, share);
		wheel->slides = between (wa->slides, wb->slides, share);
		wheel->load = between (wa->load, wb->load, share);
		wheel->thrown = between (wa->thrown, wb->thrown, share);
	}
	return TRUE;
}

/* Tells all others where to be at a tick of the server. */
static void
show_others (LrgVehicleReplica *self,
             gdouble            tick,
             gboolean           forward)
{
	const gdouble seconds = lrg_simulation_get_fixed_step (self->simulation);
	guint         i, k;

	for (i = 0; i < self->others->len; i++)
	{
		Other          *other = (Other *) g_ptr_array_index (self->others, i);
		LrgVehicleShown shown;

		if (other->component == NULL || other->id == self->own || !look_up (other, tick, &shown))
			continue;
		for (k = 0; k < shown.n_wheels; k++)
		{
			if (forward)
				other->turned[k] = fmod (other->turned[k] + shown.wheels[k].spin * seconds, 2.0 * G_PI);
			shown.wheels[k].turned = other->turned[k];
		}
		_lrg_motor_vehicle_component_show (other->component, &shown);
	}
}

/* ------------------------------------------------------------------ the own one ---- */

/* One tick, and what is to be known of it later. */
static void
run_tick (LrgVehicleReplica        *self,
          LrgMotorVehicleComponent *own,
          Kept                     *kept,
          gboolean                  forward)
{
	show_others (self, kept->clock, forward);
	if (own != NULL)
		lrg_motor_input_apply (&kept->input, own);
	lrg_simulation_step (self->simulation, NULL, 0);
	g_clear_pointer (&kept->vehicle, g_bytes_unref);
	g_clear_pointer (&kept->rest, g_bytes_unref);
	kept->has_body = FALSE;
	if (own == NULL)
		return;
	{
		g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new ();
		gconstpointer             data;
		gsize                     size = 0;

		lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (own), buffer);
		kept->vehicle = lrg_state_buffer_to_bytes (buffer);
		data = g_bytes_get_data (kept->vehicle, &size);
		kept->sum = (guint32) (lrg_state_hash_data ((const guint8 *) data, size, 0) & G_MAXUINT32);
	}
	kept->rest = lrg_simulation_save_bytes (self->simulation);
	kept->has_body = _lrg_motor_vehicle_component_get_body (own, &kept->body);
}

static gboolean
load_vehicle (LrgMotorVehicleComponent *own,
              GBytes                   *bytes)
{
	g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new_from_bytes (bytes);
	g_autoptr(GError)         error = NULL;

	if (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (own), buffer, &error))
		return TRUE;
	g_debug ("LrgVehicleReplica: %s", error->message);
	return FALSE;
}

static gdouble
gap (const gfloat *a,
     const gfloat *b,
     guint         n)
{
	gdouble sum = 0.0;
	guint   i;

	for (i = 0; i < n; i++)
		sum += ((gdouble) a[i] - (gdouble) b[i]) * ((gdouble) a[i] - (gdouble) b[i]);
	return sqrt (sum);
}

/* Whether two states of a body are the same for a player.  Also says how far apart they are. */
static gboolean
is_near (const LrgBodyState *a,
         const LrgBodyState *b,
         gdouble            *away)
{
	const gfloat *p = a->numbers, *q = b->numbers;
	gfloat        other[4];
	gdouble       turn;
	guint         i;

	for (i = 0; i < 4; i++)
		other[i] = -q[3 + i];
	/* a turn and its negative are one; for small angles the angle is twice the gap */
	turn = 2.0 * MIN (gap (&p[3], &q[3], 4), gap (&p[3], other, 4));
	*away = gap (p, q, 3);
	return *away <= NEAR_PLACE && turn <= NEAR_TURN && gap (&p[7], &q[7], 3) <= NEAR_SPEED && gap (&p[10], &q[10], 3) <= NEAR_SPIN;
}

/* What was put right is not to be seen as a jump. */
static void
hide_jump (LrgVehicleReplica  *self,
           const LrgBodyState *before,
           const LrgBodyState *after)
{
	gfloat  back[4], over[4], all[4];
	gdouble size = 0.0;
	guint   i;

	for (i = 0; i < 3; i++)
	{
		self->aside[i] += (gdouble) before->numbers[i] - (gdouble) after->numbers[i];
		size += self->aside[i] * self->aside[i];
	}
	if (!(sqrt (size) <= ASIDE_MOST))
	{
		no_aside (self);
		return;
	}
	lrg_math3d_quat_invert (&after->numbers[3], back);
	lrg_math3d_quat_multiply (&before->numbers[3], back, over);
	lrg_math3d_quat_multiply (self->aside_turn, over, all);
	memcpy (self->aside_turn, all, sizeof all);
}

/* How far beside where it is the own vehicle is drawn in the next step, and less after that. */
static void
fade_aside (LrgVehicleReplica        *self,
            LrgMotorVehicleComponent *own)
{
	const gfloat none[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
	gfloat       offset[3], turn[4];
	gdouble      size = 0.0;
	guint        i;

	for (i = 0; i < 3; i++)
	{
		size += fabs (self->aside[i]);
		offset[i] = (gfloat) self->aside[i];
		self->aside[i] *= ASIDE_KEEPS;
	}
	if (size < 0.0005 && fabs ((gdouble) self->aside_turn[3]) > 0.9999999)
	{
		no_aside (self);
		_lrg_motor_vehicle_component_set_aside (own, NULL, NULL);
		return;
	}
	_lrg_motor_vehicle_component_set_aside (own, offset, self->aside_turn);
	lrg_math3d_quat_slerp (none, self->aside_turn, (gfloat) ASIDE_KEEPS, turn);
	memcpy (self->aside_turn, turn, sizeof turn);
}

/* Back to a tick, the server's word over it, and forward again. */
static void
put_right (LrgVehicleReplica        *self,
           LrgMotorVehicleComponent *own,
           guint32                   tick,
           const LrgBodyState       *body,
           GBytes                   *whole)
{
	Kept         *kept = &self->kept[tick % KEPT];
	LrgBodyState  before, after;
	const gboolean had = _lrg_motor_vehicle_component_get_body (own, &before);
	guint32       k;

	self->n_corrections++;
	if (kept->tick == tick && kept->vehicle != NULL && load_vehicle (own, kept->vehicle))
	{
		g_autoptr(GError) error = NULL;

		/* something may have come into the level since then, or left it: then only the vehicle
		 * goes back */
		if (!lrg_simulation_load_bytes (self->simulation, kept->rest, &error))
		{
			g_debug ("LrgVehicleReplica: %s", error->message);
			(void) load_vehicle (own, kept->vehicle);
		}
	}
	else
		/* nothing is known of that tick: from there on */
		tick = MAX (tick, self->tick);

	if (whole != NULL && load_vehicle (own, whole))
	{
		self->ever = TRUE;
		self->since = 0;
	}
	else if (body != NULL)
		(void) _lrg_motor_vehicle_component_put_body (own, body);
	self->tick = MAX (self->tick, tick);
	for (k = tick + 1u; k <= self->tick; k++)
	{
		Kept *next = &self->kept[k % KEPT];

		if (next->tick != k)
			break;
		run_tick (self, own, next, FALSE);
		self->n_replayed++;
	}
	if (had && _lrg_motor_vehicle_component_get_body (own, &after))
		hide_jump (self, &before, &after);
}

/* What the server said since the last step. */
static void
heed (LrgVehicleReplica        *self,
      LrgMotorVehicleComponent *own)
{
	if (self->ready != NULL)
	{
		g_autoptr(GBytes) whole = g_steal_pointer (&self->ready);

		/* it is not newer than the word, which is looked at next */
		put_right (self, own, self->whole_done, NULL, whole);
	}
	if (self->has_word)
	{
		const Kept *kept = &self->kept[self->word_tick % KEPT];
		gdouble     away = 0.0;

		self->has_word = FALSE;
		if (kept->tick == self->word_tick && kept->vehicle != NULL && kept->sum == self->word_sum)
		{
			self->error = 0.0;
			self->n_exact++;
			self->wants = FALSE;
			drop_whole (self);
			return;
		}
		if (kept->tick == self->word_tick && kept->has_body && is_near (&kept->body, &self->word, &away))
		{
			self->error = away;
			if (!self->ever || self->since >= ASK_LATER)
				self->wants = TRUE;
			return;
		}
		self->error = kept->tick == self->word_tick && kept->has_body ? away : gap (self->word.numbers, kept->body.numbers, 3);
		put_right (self, own, self->word_tick, &self->word, NULL);
		if (!self->ever || self->since >= ASK_SOON)
			self->wants = TRUE;
	}
}

void
lrg_vehicle_replica_step (LrgVehicleReplica   *self,
                          const LrgMotorInput *input)
{
	LrgMotorVehicleComponent *own;
	Kept                     *kept;

	g_return_if_fail (LRG_IS_VEHICLE_REPLICA (self));

	if (input != NULL)
	{
		self->input = *input;
		lrg_motor_input_round (&self->input);
	}
	own = own_vehicle (self);
	if (own != NULL)
	{
		LrgBodyState there;

		/* what is said of a body waits until there is one */
		if (_lrg_motor_vehicle_component_get_body (own, &there))
			heed (self, own);
		self->since = MIN (self->since + 1u, ASK_LATER);
	}
	if (self->has_clock)
		self->clock += 1.0;
	kept = &self->kept[++self->tick % KEPT];
	kept->tick = self->tick;
	kept->input = self->input;
	kept->clock = self->clock - (gdouble) self->delay;
	/* before the step, which ends with what is drawn */
	if (own != NULL)
		fade_aside (self, own);
	run_tick (self, own, kept, TRUE);
}

/* ------------------------------------------------------------------- messages ---- */

typedef struct
{
	guint           id;
	guint           flags;                 /* 1 shown, 2 slow, 4 gone */
	LrgVehicleShown shown;
	LrgVehicleSlow  slow;
} Said;

static gboolean
refuse (GError **error)
{
	g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA, "This is no message of a server about vehicles");
	return FALSE;
}

/* A part of the whole state of the own vehicle. */
static gboolean
take_part (LrgVehicleReplica  *self,
           LrgVehicleReader   *in,
           GError            **error)
{
	const guint   id = _lrg_vehicle_reader_get_count (in);
	const guint32 input = (guint32) _lrg_vehicle_reader_get (in, 4);
	const guint32 size = (guint32) _lrg_vehicle_reader_get (in, 4);
	const guint32 small = (guint32) _lrg_vehicle_reader_get (in, 4);
	const guint32 part = (guint32) _lrg_vehicle_reader_get (in, 2);
	const guint32 number = (guint32) _lrg_vehicle_reader_get (in, 1);
	guint32       n;

	if (in->bad || id == 0 || input == 0 || input > NEWEST || size == 0 || size > LRG_VEHICLE_WIRE_BIGGEST || small == 0 || part == 0 || small > part * 32u)
		return refuse (error);
	n = (small + part - 1u) / part;
	if (number >= n || in->size - in->at != MIN (part, small - number * part))
		return refuse (error);
	if (id != self->own || !self->wants || input <= self->whole_done || input < self->whole_input || self->ready != NULL)
		return TRUE;
	if (self->whole == NULL || input != self->whole_input)
	{
		drop_whole (self);
		self->whole = g_byte_array_new ();
		g_byte_array_set_size (self->whole, small);
		self->whole_input = input;
		self->whole_size = size;
		self->whole_part = part;
	}
	/* two that say different things about one state */
	if (self->whole->len != small || self->whole_size != size || self->whole_part != part)
		return refuse (error);
	memcpy (self->whole->data + number * part, in->data + in->at, in->size - in->at);
	self->whole_got |= 1u << number;
	if (self->whole_got == (n == 32u ? G_MAXUINT32 : (1u << n) - 1u))
	{
		g_autoptr(GByteArray) all = _lrg_unsqueeze (self->whole->data, small, size);

		drop_whole (self);
		if (all == NULL)
			return refuse (error);
		self->whole_done = input;
		self->ready = g_byte_array_free_to_bytes (g_steal_pointer (&all));
		self->wants = FALSE;
	}
	return TRUE;
}

/* Which pages have arrived.  FALSE for one that has already, or is too old to say. */
static gboolean
note_page (LrgVehicleReplica *self,
           guint32            number)
{
	if (number > self->newest)
	{
		const guint32 over = number - self->newest;

		self->before = over > 32u ? 0 : (over == 32u ? 0 : self->before << over) | (self->newest != 0 ? 1u << (over - 1u) : 0);
		self->newest = number;
		return TRUE;
	}
	if (number == self->newest || self->newest - number > 32u || (self->before >> (self->newest - number - 1u) & 1u) != 0)
		return FALSE;
	self->before |= 1u << (self->newest - number - 1u);
	return TRUE;
}

/* The server's clock as it is heard here. */
static void
note_time (LrgVehicleReplica *self,
           guint32            tick)
{
	const gdouble over = (gdouble) tick - self->clock;

	if (!self->has_clock || fabs (over) > CLOCK_JUMP)
		self->clock = (gdouble) tick;
	else
		self->clock += over * CLOCK_PULL;
	self->has_clock = TRUE;
}

static void
take_record (LrgVehicleReplica *self,
             guint32            tick,
             const Said        *said)
{
	Other *other = find_other (self, said->id, (said->flags & 3u) != 0);

	if (other == NULL)
		return;
	if ((said->flags & 4u) != 0)
	{
		if (tick <= other->gone || (other->n > 0 && other->records[other->n - 1u].tick > tick))
			return;
		other->gone = tick;
		other->n = 0;
		other->has_slow = FALSE;
		if (other->told)
		{
			other->told = FALSE;
			g_signal_emit (self, signals[SIGNAL_LEFT], 0, said->id);
		}
		return;
	}
	/* a page from before it went */
	if (tick <= other->gone)
		return;
	if ((said->flags & 1u) != 0)
		keep_record (other, tick, &said->shown);
	if ((said->flags & 2u) != 0 && tick > other->slow_tick)
	{
		other->slow_tick = tick;
		other->slow = said->slow;
		other->has_slow = TRUE;
		if (other->component != NULL && said->id != self->own)
			_lrg_motor_vehicle_component_put_slow (other->component, &said->slow);
	}
	if (!other->told)
	{
		other->told = TRUE;
		if (other->component == NULL)
			g_signal_emit (self, signals[SIGNAL_APPEARED], 0, said->id);
	}
}

gboolean
lrg_vehicle_replica_take (LrgVehicleReplica  *self,
                          GBytes             *message,
                          GError            **error)
{
	LrgVehicleReader  in;
	g_autoptr(GArray) all = NULL;
	guint32           number, tick, word_tick = 0, word_sum = 0;
	guint8            kind, drives, n;
	guint             own = 0, i;
	LrgBodyState      word;

	g_return_val_if_fail (LRG_IS_VEHICLE_REPLICA (self), FALSE);
	g_return_val_if_fail (message != NULL, FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

	if (!_lrg_vehicle_wire_check (message, &kind, error))
		return FALSE;
	_lrg_vehicle_reader_init (&in, message);
	if (kind == LRG_VEHICLE_WIRE_WHOLE)
		return take_part (self, &in, error);
	if (kind != LRG_VEHICLE_WIRE_PAGE)
		return refuse (error);

	/* all of it is read before any of it counts */
	number = (guint32) _lrg_vehicle_reader_get (&in, 4);
	tick = (guint32) _lrg_vehicle_reader_get (&in, 4);
	drives = (guint8) _lrg_vehicle_reader_get (&in, 1);
	if (in.bad || number == 0 || number > NEWEST || tick > NEWEST || drives > 2)
		return refuse (error);
	memset (&word, 0, sizeof word);
	if (drives != 0)
		own = _lrg_vehicle_reader_get_count (&in);
	if (drives == 1)
	{
		guint8 flags;

		word_tick = (guint32) _lrg_vehicle_reader_get (&in, 4);
		flags = (guint8) _lrg_vehicle_reader_get (&in, 1);
		word.sleeping = (flags & 1u) != 0;
		word.frozen = (flags & 2u) != 0;
		word.quiet = _lrg_vehicle_reader_get_count (&in);
		for (i = 0; i < G_N_ELEMENTS (word.numbers); i++)
		{
			const guint32 bits = (guint32) _lrg_vehicle_reader_get (&in, 4);

			memcpy (&word.numbers[i], &bits, sizeof bits);
		}
		word_sum = (guint32) _lrg_vehicle_reader_get (&in, 4);
		if (in.bad || flags > 3u || word_tick == 0 || word_tick > NEWEST || !_lrg_body_state_is_sane (&word))
			return refuse (error);
	}
	if (in.bad || (drives != 0 && own == 0))
		return refuse (error);
	n = (guint8) _lrg_vehicle_reader_get (&in, 1);
	all = g_array_new (FALSE, FALSE, sizeof (Said));
	for (i = 0; i < n && !in.bad; i++)
	{
		Said said;

		memset (&said, 0, sizeof said);
		said.id = _lrg_vehicle_reader_get_count (&in);
		said.flags = (guint) _lrg_vehicle_reader_get (&in, 1);
		if (in.bad || said.id == 0 || said.flags == 0 || said.flags > 4u ||
		    ((said.flags & 1u) != 0 && !_lrg_vehicle_shown_read (&said.shown, &in)) ||
		    ((said.flags & 2u) != 0 && !_lrg_vehicle_slow_read (&said.slow, &in)))
			return refuse (error);
		g_array_append_val (all, said);
	}
	if (in.bad || in.at != in.size)
		return refuse (error);

	if (!note_page (self, number))
		return TRUE;
	note_time (self, tick);
	if (tick >= self->own_tick)
	{
		self->own_tick = tick;
		set_own (self, own);
		if (drives == 1 && word_tick >= self->acked)
		{
			self->has_word = TRUE;
			self->word = word;
			self->word_tick = word_tick;
			self->word_sum = word_sum;
			self->acked = word_tick;
			/* the server knows of ticks from before this side began anew */
			if (word_tick > self->tick)
				self->tick = word_tick;
		}
	}
	/* somebody may drop the last reference in a handler */
	g_object_ref (self);
	if (own != 0 && own == self->own)
	{
		Other *other = find_other (self, own, TRUE);

		if (!other->told)
		{
			other->told = TRUE;
			if (other->component == NULL)
				g_signal_emit (self, signals[SIGNAL_APPEARED], 0, own);
		}
	}
	for (i = 0; i < all->len; i++)
		take_record (self, tick, &g_array_index (all, Said, i));
	g_object_unref (self);
	return TRUE;
}

GBytes *
lrg_vehicle_replica_make_report (LrgVehicleReplica *self)
{
	GByteArray *out;
	guint32     first, k;
	guint       n_at, n_runs = 0;
	gboolean    says;

	g_return_val_if_fail (LRG_IS_VEHICLE_REPLICA (self), NULL);

	out = g_byte_array_new ();
	_lrg_vehicle_wire_begin (out, LRG_VEHICLE_WIRE_REPORT);
	_lrg_vehicle_wire_put (out, self->newest, 4);
	_lrg_vehicle_wire_put (out, self->before, 4);
	says = self->whole != NULL;
	_lrg_vehicle_wire_put (out, (self->wants && self->own != 0 ? 1u : 0u) | (says ? 2u : 0u), 1);
	if (says)
	{
		_lrg_vehicle_wire_put (out, self->whole_input, 4);
		_lrg_vehicle_wire_put (out, self->whole_got, 4);
	}

	/* all inputs that the server has not driven yet, and still knows what to do with */
	first = self->own != 0 && self->tick > 0 ? MAX (self->acked + 1u, self->tick >= LRG_VEHICLE_WIRE_INPUTS ? self->tick - LRG_VEHICLE_WIRE_INPUTS + 1u : 1u) : 0;
	while (first != 0 && first <= self->tick && self->kept[first % KEPT].tick != first)
		first++;
	if (first > self->tick)
		first = 0;
	_lrg_vehicle_wire_put (out, first, 4);
	n_at = out->len;
	_lrg_vehicle_wire_put (out, 0, 1);
	for (k = first; first != 0 && k <= self->tick;)
	{
		const LrgMotorInput *input = &self->kept[k % KEPT].input;
		guint8               data[LRG_MOTOR_INPUT_SIZE];
		guint                run = 0;

		while (k <= self->tick && lrg_motor_input_equal (input, &self->kept[k % KEPT].input))
		{
			k++;
			run++;
		}
		_lrg_vehicle_wire_put (out, run, 1);
		lrg_motor_input_pack (input, data);
		g_byte_array_append (out, data, sizeof data);
		n_runs++;
	}
	out->data[n_at] = (guint8) n_runs;
	return g_byte_array_free_to_bytes (out);
}

/* -------------------------------------------------------------------- questions ---- */

guint
lrg_vehicle_replica_get_own (LrgVehicleReplica *self)
{
	g_return_val_if_fail (LRG_IS_VEHICLE_REPLICA (self), 0);
	return self->own;
}

void
lrg_vehicle_replica_set_delay (LrgVehicleReplica *self,
                               guint              ticks)
{
	g_return_if_fail (LRG_IS_VEHICLE_REPLICA (self));
	self->delay = MIN (ticks, 60u);
}

guint
lrg_vehicle_replica_get_delay (LrgVehicleReplica *self)
{
	g_return_val_if_fail (LRG_IS_VEHICLE_REPLICA (self), 0);
	return self->delay;
}

gdouble
lrg_vehicle_replica_get_shown_tick (LrgVehicleReplica *self)
{
	g_return_val_if_fail (LRG_IS_VEHICLE_REPLICA (self), 0.0);
	return self->has_clock ? self->clock - (gdouble) self->delay : 0.0;
}

gdouble
lrg_vehicle_replica_get_error (LrgVehicleReplica *self)
{
	g_return_val_if_fail (LRG_IS_VEHICLE_REPLICA (self), 0.0);
	return self->error;
}

void
lrg_vehicle_replica_get_counters (LrgVehicleReplica *self,
                                  guint64           *corrections,
                                  guint64           *replayed,
                                  guint64           *exact)
{
	g_return_if_fail (LRG_IS_VEHICLE_REPLICA (self));

	if (corrections != NULL)
		*corrections = self->n_corrections;
	if (replayed != NULL)
		*replayed = self->n_replayed;
	if (exact != NULL)
		*exact = self->n_exact;
}

/* ------------------------------------------------------------------ the object ---- */

static void
lrg_vehicle_replica_dispose (GObject *object)
{
	LrgVehicleReplica *self = LRG_VEHICLE_REPLICA (object);
	guint              i;

	/* the vehicles of the level live on, and by themselves */
	for (i = 0; self->others != NULL && i < self->others->len; i++)
	{
		Other *other = (Other *) g_ptr_array_index (self->others, i);

		if (other->component == NULL)
			continue;
		_lrg_motor_vehicle_component_set_aside (other->component, NULL, NULL);
		_lrg_motor_vehicle_component_set_guided (other->component, FALSE);
	}
	g_clear_pointer (&self->others, g_ptr_array_unref);
	forget_kept (self);
	drop_whole (self);
	g_clear_pointer (&self->ready, g_bytes_unref);
	g_clear_object (&self->simulation);

	G_OBJECT_CLASS (lrg_vehicle_replica_parent_class)->dispose (object);
}

static void
lrg_vehicle_replica_class_init (LrgVehicleReplicaClass *klass)
{
	G_OBJECT_CLASS (klass)->dispose = lrg_vehicle_replica_dispose;

	/**
	 * LrgVehicleReplica::appeared:
	 * @self: the replica
	 * @id: number of a vehicle
	 *
	 * The server shows a vehicle that nobody has added here.  Make it, and add it with
	 * lrg_vehicle_replica_add(), now or later.
	 *
	 * Since: 0.50
	 */
	signals[SIGNAL_APPEARED] =
		g_signal_new ("appeared", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST,
		              0, NULL, NULL, NULL,
		              G_TYPE_NONE, 1, G_TYPE_UINT);

	/**
	 * LrgVehicleReplica::left:
	 * @self: the replica
	 * @id: number of a vehicle
	 *
	 * A vehicle is no longer shown: it is far away, or there is none any more.  Hide it, or
	 * remove it with lrg_vehicle_replica_remove() and take it out of the level.
	 *
	 * Since: 0.50
	 */
	signals[SIGNAL_LEFT] =
		g_signal_new ("left", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST,
		              0, NULL, NULL, NULL,
		              G_TYPE_NONE, 1, G_TYPE_UINT);
}

static void
lrg_vehicle_replica_init (LrgVehicleReplica *self)
{
	self->others = g_ptr_array_new_with_free_func (other_free);
	self->delay = DELAY;
	lrg_motor_input_init (&self->input);
	no_aside (self);
}

LrgVehicleReplica *
lrg_vehicle_replica_new (LrgSimulation *simulation)
{
	LrgVehicleReplica *self;

	g_return_val_if_fail (LRG_IS_SIMULATION (simulation), NULL);

	self = (LrgVehicleReplica *) g_object_new (LRG_TYPE_VEHICLE_REPLICA, NULL);
	self->simulation = (LrgSimulation *) g_object_ref (simulation);
	return self;
}
