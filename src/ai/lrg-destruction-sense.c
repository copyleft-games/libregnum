/* lrg-destruction-sense.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgDestructionSense: see lrg-destruction-sense.h.
 *
 * How it is put together:
 *
 *   - two handlers on the destruction world (event-applied,
 *     state-changed) append fixed-size records to one queue, so the order
 *     things happened in is kept; they do nothing else;
 *   - lrg_destruction_sense_step() drains the queue, updates each
 *     agent's facts (a plain struct), then writes to the blackboard only
 *     the facts whose value differs from what was last written (a
 *     blackboard write allocates, so an idle step writes nothing);
 *   - destructibles are named by interned id strings, never by pointer:
 *     records survive the destructible, compare by pointer, and need no
 *     allocation after an id was first seen;
 *   - the sense's own signals are emitted after every blackboard was
 *     written, from index loops that tolerate agents being added or
 *     removed by a handler.
 *
 * Simulation code: no clock, no random numbers, no hash-table order, no
 * libm transcendentals (sqrt is exactly rounded).
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-destruction-sense.h"
#include "lrg-breach-planner.h"
#include "../replay/lrg-sim-stateful.h"
#include "../replay/lrg-state-buffer.h"

#define LRG_LOG_DOMAIN LRG_LOG_DOMAIN_AI
#include "../lrg-log.h"

/* the saved form: magic "LDSN" and a version */
#define STATE_MAGIC   (0x4e53444cu)
#define STATE_VERSION (1u)
/* sanity caps on loaded state */
#define MAX_LOADED_PENDING (1u << 20)
#define MAX_MEMORY_SIZE    (4096u)
/* a slope below this is parallel to a slab */
#define TINY_SLOPE (1.0e-12)
/* crossings looked at when scoring cover */
#define COVER_CROSSINGS (16)

/* what the blackboard holds for one agent (or should hold) */
typedef struct
{
	gboolean     heard;
	gfloat       blast[3];
	gfloat       blast_energy;
	gfloat       blast_loudness;
	gint         blast_tick;
	gint         blast_kind;
	gfloat       threat;
	gboolean     cover_lost;
	gint         cover_state;
	gboolean     unsafe;
	const gchar *unsafe_id;     /* interned; "" when safe */
	gboolean     path_changed;
	const gchar *path_id;       /* interned; "" before the first */
} Facts;

/* one registered agent */
typedef struct
{
	guint64        id;
	LrgBlackboard *blackboard;
	gdouble        hearing;
	gdouble        position[3];
	gboolean       has_goal;
	gdouble        goal[3];
	const gchar   *cover_id;       /* interned, or NULL */
	gdouble        cover_position[3];
	gboolean       cover_dirty;    /* re-read the cover's state on the next step */
	gdouble        threat;         /* full precision; facts.threat is its float */
	Facts          facts;          /* what is true now */
	Facts          written;        /* what the blackboard was last told */
	gboolean       published;      /* @written is valid */
	gboolean       removed;        /* removed during a step: skip, compact later */
	gdouble        emit_heard;     /* loudest thing heard this step (0 = nothing) */
	gboolean       emit_cover_lost;
} Agent;

typedef enum
{
	PENDING_BLAST,
	PENDING_STATE
} PendingType;

/* one queued observation */
typedef struct
{
	PendingType           type;
	/* PENDING_BLAST */
	LrgDamageEvent        event;
	guint                 changed;
	/* PENDING_STATE */
	const gchar          *id;         /* interned destructible id */
	LrgDestructibleState  old_state;
	LrgDestructibleState  new_state;
	gboolean              box_valid;
	gboolean              flat;
	gdouble               lo[3];
	gdouble               hi[3];
} Pending;

/* a destructible that is damaged or broken: somewhere not to stand */
typedef struct
{
	const gchar *id;   /* interned */
	gboolean     flat;
	gdouble      lo[3];
	gdouble      hi[3];
} Unsafe;

struct _LrgDestructionSense
{
	GObject              parent_instance;

	LrgDestructionWorld *world;
	gulong               applied_handler;
	gulong               state_handler;

	GArray              *agents;        /* Agent, registration order */
	guint                hint;          /* where the last lookup found its agent */
	gboolean             stepping;
	gboolean             needs_compact;

	GArray              *pending;       /* Pending, in the order heard */
	GArray              *unsafe;        /* Unsafe */

	LrgDestructionSenseEvent *memory;   /* ring of memory_size events */
	guint                memory_size;
	guint                memory_count;
	guint                memory_next;   /* where the next event goes */

	gdouble              kind_loudness[LRG_DAMAGE_KIND_SLICE + 1];
	gdouble              threat_decay;
	gdouble              reference_energy;
	gdouble              unsafe_margin;
	gdouble              path_radius;
	gdouble              cover_reference;
};

static void lrg_destruction_sense_sim_stateful_init (LrgSimStatefulInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgDestructionSense, lrg_destruction_sense, G_TYPE_OBJECT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_SIM_STATEFUL,
                                                      lrg_destruction_sense_sim_stateful_init))

enum
{
	PROP_0,
	PROP_WORLD,
	PROP_MEMORY_SIZE,
	PROP_THREAT_DECAY,
	PROP_REFERENCE_ENERGY,
	PROP_UNSAFE_MARGIN,
	PROP_PATH_RADIUS,
	PROP_COVER_REFERENCE,
	N_PROPS
};

static GParamSpec *properties[N_PROPS];

enum
{
	SIGNAL_HEARD,
	SIGNAL_COVER_LOST,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

/* ==========================================================================
 * Helpers
 * ========================================================================== */

static gboolean
finite3 (const gdouble *v)
{
	return isfinite (v[0]) && isfinite (v[1]) && isfinite (v[2]);
}

static Agent *
agent_at (LrgDestructionSense *self,
          guint                index)
{
	return &g_array_index (self->agents, Agent, index);
}

/* agent_clear:
 * Releases what an agent owns (the array's clear function). */
static void
agent_clear (gpointer data)
{
	Agent *a = data;

	g_clear_object (&a->blackboard);
}

/* find_agent:
 * The index of the live agent with @id, or -1. Games usually walk their
 * agents in the order they registered them, so the slot after the last
 * hit is tried first; otherwise a plain scan. */
static gint
find_agent (LrgDestructionSense *self,
            guint64              id)
{
	guint n = self->agents->len;
	guint i;

	for (i = 0; i < n; i++)
	{
		guint  at = (self->hint + i) % n;
		Agent *a = agent_at (self, at);

		if (a->id == id && !a->removed)
		{
			self->hint = at + 1;
			return (gint) at;
		}
	}
	return -1;
}

/* facts_reset:
 * An agent that noticed nothing yet. */
static void
facts_reset (Facts *f)
{
	memset (f, 0, sizeof (*f));
	f->blast_kind = -1;
	f->cover_state = -1;
	f->unsafe_id = g_intern_static_string ("");
	f->path_id = f->unsafe_id;
}

/* publish:
 * Writes to the blackboard every fact that differs from what was written
 * last (everything on the first call, or when @force). Blackboard writes
 * allocate, so this is what keeps an idle step free. */
static void
publish (Agent    *a,
         gboolean  force)
{
	const Facts   *f = &a->facts;
	const Facts   *w = &a->written;
	LrgBlackboard *bb = a->blackboard;
	gboolean       all = force || !a->published;

	if (all || f->heard != w->heard)
		lrg_blackboard_set_bool (bb, LRG_DESTRUCTION_KEY_HEARD, f->heard);
	if (all || f->blast[0] != w->blast[0])
		lrg_blackboard_set_float (bb, LRG_DESTRUCTION_KEY_BLAST_X, f->blast[0]);
	if (all || f->blast[1] != w->blast[1])
		lrg_blackboard_set_float (bb, LRG_DESTRUCTION_KEY_BLAST_Y, f->blast[1]);
	if (all || f->blast[2] != w->blast[2])
		lrg_blackboard_set_float (bb, LRG_DESTRUCTION_KEY_BLAST_Z, f->blast[2]);
	if (all || f->blast_energy != w->blast_energy)
		lrg_blackboard_set_float (bb, LRG_DESTRUCTION_KEY_BLAST_ENERGY, f->blast_energy);
	if (all || f->blast_loudness != w->blast_loudness)
		lrg_blackboard_set_float (bb, LRG_DESTRUCTION_KEY_BLAST_LOUDNESS, f->blast_loudness);
	if (all || f->blast_tick != w->blast_tick)
		lrg_blackboard_set_int (bb, LRG_DESTRUCTION_KEY_BLAST_TICK, f->blast_tick);
	if (all || f->blast_kind != w->blast_kind)
		lrg_blackboard_set_int (bb, LRG_DESTRUCTION_KEY_BLAST_KIND, f->blast_kind);
	if (all || f->threat != w->threat)
		lrg_blackboard_set_float (bb, LRG_DESTRUCTION_KEY_THREAT, f->threat);
	if (all || f->cover_lost != w->cover_lost)
		lrg_blackboard_set_bool (bb, LRG_DESTRUCTION_KEY_COVER_LOST, f->cover_lost);
	if (all || f->cover_state != w->cover_state)
		lrg_blackboard_set_int (bb, LRG_DESTRUCTION_KEY_COVER_STATE, f->cover_state);
	if (all || f->unsafe != w->unsafe)
		lrg_blackboard_set_bool (bb, LRG_DESTRUCTION_KEY_UNSAFE, f->unsafe);
	/* ids are interned: equal text is the same pointer */
	if (all || f->unsafe_id != w->unsafe_id)
		lrg_blackboard_set_string (bb, LRG_DESTRUCTION_KEY_UNSAFE_ID, f->unsafe_id);
	if (all || f->path_changed != w->path_changed)
		lrg_blackboard_set_bool (bb, LRG_DESTRUCTION_KEY_PATH_CHANGED, f->path_changed);
	if (all || f->path_id != w->path_id)
		lrg_blackboard_set_string (bb, LRG_DESTRUCTION_KEY_PATH_CHANGED_ID, f->path_id);

	a->written = a->facts;
	a->published = TRUE;
}

/* segment_hits_box:
 * Whether the segment @a -> @b passes through the box @lo .. @hi grown
 * by @grow (the slab test; XY only when @flat). Touching counts. */
static gboolean
segment_hits_box (const gdouble *a,
                  const gdouble *b,
                  const gdouble *lo,
                  const gdouble *hi,
                  gboolean       flat,
                  gdouble        grow)
{
	gdouble t0 = 0.0;
	gdouble t1 = 1.0;
	guint   axes = flat ? 2 : 3;
	guint   k;

	for (k = 0; k < axes; k++)
	{
		gdouble d = b[k] - a[k];
		gdouble mn = lo[k] - grow;
		gdouble mx = hi[k] + grow;

		if (fabs (d) < TINY_SLOPE)
		{
			if (a[k] < mn || a[k] > mx)
				return FALSE;
		}
		else
		{
			gdouble ta = (mn - a[k]) / d;
			gdouble tb = (mx - a[k]) / d;

			if (ta > tb)
			{
				gdouble swap = ta;

				ta = tb;
				tb = swap;
			}
			t0 = MAX (t0, ta);
			t1 = MIN (t1, tb);
			if (t0 > t1)
				return FALSE;
		}
	}
	return TRUE;
}

/* read_box:
 * A destructible's bounds, and whether they describe a box. */
static gboolean
read_box (LrgDestructible *d,
          gdouble         *lo,
          gdouble         *hi,
          gboolean        *flat)
{
	guint axes;
	guint k;

	lrg_destructible_get_bounds (d, lo, hi);
	*flat = lrg_destructible_get_dimension (d) == LRG_DESTRUCTION_DIMENSION_2D;
	axes = *flat ? 2 : 3;
	for (k = 0; k < axes; k++)
	{
		if (!isfinite (lo[k]) || !isfinite (hi[k]) || lo[k] > hi[k])
			return FALSE;
	}
	return TRUE;
}

static gboolean
state_is_unsafe (LrgDestructibleState state)
{
	return state == LRG_DESTRUCTIBLE_STATE_DAMAGED || state == LRG_DESTRUCTIBLE_STATE_BROKEN;
}

/* unsafe_set:
 * Puts the destructible with the interned @id on the unsafe list when it
 * is in the world and damaged or broken, and takes it off otherwise. */
static void
unsafe_set (LrgDestructionSense *self,
            const gchar         *id)
{
	LrgDestructible *d = lrg_destruction_world_lookup (self->world, id);
	Unsafe           u;
	gboolean         want;
	guint            i;

	memset (&u, 0, sizeof (u));
	u.id = id;
	want = d != NULL && state_is_unsafe (lrg_destructible_get_state (d)) &&
	       read_box (d, u.lo, u.hi, &u.flat);

	for (i = 0; i < self->unsafe->len; i++)
	{
		if (g_array_index (self->unsafe, Unsafe, i).id == id)
			break;
	}
	if (i < self->unsafe->len)
	{
		if (want)
			g_array_index (self->unsafe, Unsafe, i) = u;
		else
			g_array_remove_index (self->unsafe, i);
	}
	else if (want)
		g_array_append_val (self->unsafe, u);
}

/* unsafe_refresh:
 * Re-reads every listed destructible once a step: its box may have
 * shrunk, it may have been destroyed without a signal reaching us (a
 * state load) or removed from the world. */
static void
unsafe_refresh (LrgDestructionSense *self)
{
	guint i = 0;

	while (i < self->unsafe->len)
	{
		const gchar *id = g_array_index (self->unsafe, Unsafe, i).id;
		guint        before = self->unsafe->len;

		unsafe_set (self, id);
		if (self->unsafe->len == before)
			i++;   /* kept (updated in place); otherwise the next one moved here */
	}
}

/* unsafe_at:
 * The id of the unsafe destructible that @p stands in, or "" for none.
 * With several, the smallest id (bytewise): a choice that does not
 * depend on the order they became unsafe in. */
static const gchar *
unsafe_at (LrgDestructionSense *self,
           const gdouble       *p)
{
	const gchar *best = NULL;
	guint        i;

	for (i = 0; i < self->unsafe->len; i++)
	{
		const Unsafe *u = &g_array_index (self->unsafe, Unsafe, i);
		guint         axes = u->flat ? 2 : 3;
		gboolean      inside = TRUE;
		guint         k;

		for (k = 0; k < axes; k++)
		{
			if (p[k] < u->lo[k] - self->unsafe_margin || p[k] > u->hi[k] + self->unsafe_margin)
				inside = FALSE;
		}
		if (inside && (best == NULL || strcmp (u->id, best) < 0))
			best = u->id;
	}
	return best != NULL ? best : g_intern_static_string ("");
}

/* source_loudness:
 * How loud an event is where it happens: the kind's loudness scaled by
 * its energy against the reference, at most the kind's loudness. */
static gdouble
source_loudness (LrgDestructionSense  *self,
                 const LrgDamageEvent *event)
{
	gdouble share;

	if ((guint) event->kind > LRG_DAMAGE_KIND_SLICE || !isfinite (event->energy) || event->energy <= 0.0)
		return 0.0;
	share = event->energy / self->reference_energy;
	if (share > 1.0)
		share = 1.0;
	return self->kind_loudness[event->kind] * share;
}

/* remember:
 * Adds one applied event to the ring, overwriting the oldest. */
static void
remember (LrgDestructionSense *self,
          const Pending       *p)
{
	LrgDestructionSenseEvent *m = &self->memory[self->memory_next];

	m->tick = p->event.tick;
	m->kind = p->event.kind;
	memcpy (m->position, p->event.position, sizeof (m->position));
	m->energy = p->event.energy;
	m->source_loudness = source_loudness (self, &p->event);
	m->changed = p->changed;
	self->memory_next = (self->memory_next + 1) % self->memory_size;
	if (self->memory_count < self->memory_size)
		self->memory_count++;
}

/* ==========================================================================
 * World signal handlers: queue, nothing else
 * ========================================================================== */

static void
on_event_applied (LrgDestructionWorld  *world,
                  const LrgDamageEvent *event,
                  guint                 changed,
                  gpointer              user_data)
{
	LrgDestructionSense *self = LRG_DESTRUCTION_SENSE (user_data);
	Pending              p;

	memset (&p, 0, sizeof (p));
	p.type = PENDING_BLAST;
	p.event = *event;
	p.changed = changed;
	g_array_append_val (self->pending, p);
}

static void
on_state_changed (LrgDestructionWorld  *world,
                  LrgDestructible      *destructible,
                  LrgDestructibleState  old_state,
                  LrgDestructibleState  new_state,
                  gpointer              user_data)
{
	LrgDestructionSense *self = LRG_DESTRUCTION_SENSE (user_data);
	Pending              p;

	memset (&p, 0, sizeof (p));
	p.type = PENDING_STATE;
	p.id = g_intern_string (lrg_destructible_get_destructible_id (destructible));
	p.old_state = old_state;
	p.new_state = new_state;
	/* the box now: by the time the step runs the destructible may be gone */
	p.box_valid = read_box (destructible, p.lo, p.hi, &p.flat);
	g_array_append_val (self->pending, p);
}

/* ==========================================================================
 * The step
 * ========================================================================== */

/* hear:
 * One applied damage event reaches every agent in range. */
static void
hear (LrgDestructionSense *self,
      const Pending       *p,
      guint                n_agents)
{
	guint i;

	remember (self, p);
	for (i = 0; i < n_agents; i++)
	{
		Agent  *a = agent_at (self, i);
		gdouble loud;

		if (a->removed)
			continue;
		loud = lrg_destruction_sense_loudness (self, &p->event, a->position, a->hearing);
		if (loud <= 0.0)
			continue;

		a->facts.heard = TRUE;
		a->facts.blast[0] = (gfloat) p->event.position[0];
		a->facts.blast[1] = (gfloat) p->event.position[1];
		a->facts.blast[2] = (gfloat) p->event.position[2];
		a->facts.blast_energy = (gfloat) p->event.energy;
		a->facts.blast_loudness = (gfloat) loud;
		a->facts.blast_tick = (gint) (p->event.tick & G_GUINT64_CONSTANT (0x7fffffff));
		a->facts.blast_kind = (gint) p->event.kind;
		a->threat = MIN (1.0, a->threat + loud);
		a->emit_heard = MAX (a->emit_heard, loud);
	}
}

/* state_changed:
 * One destructible changed state: the unsafe list, covers and paths. */
static void
state_changed (LrgDestructionSense *self,
               const Pending       *p,
               guint                n_agents)
{
	guint i;

	unsafe_set (self, p->id);
	for (i = 0; i < n_agents; i++)
	{
		Agent *a = agent_at (self, i);

		if (a->removed)
			continue;
		if (a->cover_id == p->id)
			a->cover_dirty = TRUE;
		if (a->has_goal && p->box_valid &&
		    segment_hits_box (a->position, a->goal, p->lo, p->hi, p->flat, self->path_radius))
		{
			a->facts.path_changed = TRUE;
			a->facts.path_id = p->id;
		}
	}
}

/* check_cover:
 * Reads the state of an agent's cover from the world. */
static void
check_cover (LrgDestructionSense *self,
             Agent               *a)
{
	LrgDestructible *d;
	gboolean         lost;

	a->cover_dirty = FALSE;
	if (a->cover_id == NULL)
	{
		a->facts.cover_lost = FALSE;
		a->facts.cover_state = -1;
		return;
	}
	d = lrg_destruction_world_lookup (self->world, a->cover_id);
	/* cover that is not in the world is as good as destroyed */
	a->facts.cover_state = d != NULL ? (gint) lrg_destructible_get_state (d)
	                                 : (gint) LRG_DESTRUCTIBLE_STATE_DESTROYED;
	lost = a->facts.cover_state == (gint) LRG_DESTRUCTIBLE_STATE_DESTROYED;
	if (lost && !a->facts.cover_lost)
		a->emit_cover_lost = TRUE;
	a->facts.cover_lost = lost;
}

/* compact:
 * Drops the agents removed during a step, keeping the order. */
static void
compact (LrgDestructionSense *self)
{
	guint i = 0;

	while (i < self->agents->len)
	{
		if (agent_at (self, i)->removed)
			g_array_remove_index (self->agents, i);
		else
			i++;
	}
	self->needs_compact = FALSE;
	self->hint = 0;
}

void
lrg_destruction_sense_step (LrgDestructionSense *self,
                            gdouble              dt)
{
	guint n_agents;
	guint n_pending;
	guint i;

	g_return_if_fail (LRG_IS_DESTRUCTION_SENSE (self));
	g_return_if_fail (isfinite (dt) && dt >= 0.0);
	g_return_if_fail (!self->stepping);

	/* agents and records added by a signal handler during this step wait
	 * for the next one: only what exists now is looked at */
	self->stepping = TRUE;
	n_agents = self->agents->len;
	n_pending = self->pending->len;

	/* 1. time passes: threats fade (linearly: no exp() needed, and a
	 *    fixed time to calm down from the top) */
	for (i = 0; i < n_agents; i++)
	{
		Agent *a = agent_at (self, i);

		a->facts.heard = FALSE;
		a->emit_heard = 0.0;
		a->emit_cover_lost = FALSE;
		if (a->threat > 0.0)
			a->threat = MAX (0.0, a->threat - self->threat_decay * dt);
	}

	/* 2. what happened, in the order it happened */
	for (i = 0; i < n_pending; i++)
	{
		const Pending *p = &g_array_index (self->pending, Pending, i);

		if (p->type == PENDING_BLAST)
			hear (self, p, n_agents);
		else
			state_changed (self, p, n_agents);
	}
	if (n_pending > 0)
		g_array_remove_range (self->pending, 0, n_pending);

	/* 3. standing facts, then the blackboards */
	unsafe_refresh (self);
	for (i = 0; i < n_agents; i++)
	{
		Agent *a = agent_at (self, i);

		if (a->removed)
			continue;
		if (a->cover_dirty)
			check_cover (self, a);
		a->facts.unsafe_id = unsafe_at (self, a->position);
		a->facts.unsafe = a->facts.unsafe_id[0] != '\0';
		a->facts.threat = (gfloat) a->threat;
		publish (a, FALSE);
	}

	/* 4. signals, once every blackboard is up to date. A handler may add
	 *    or remove agents (the array may move): work by index and look
	 *    the agent up again after every emission */
	for (i = 0; i < n_agents; i++)
	{
		Agent *a = agent_at (self, i);

		if (!a->removed && a->emit_heard > 0.0)
		{
			g_signal_emit (self, signals[SIGNAL_HEARD], 0, a->id, a->emit_heard);
			a = agent_at (self, i);
		}
		if (!a->removed && a->emit_cover_lost)
			g_signal_emit (self, signals[SIGNAL_COVER_LOST], 0, a->id, a->cover_id);
	}

	self->stepping = FALSE;
	if (self->needs_compact)
		compact (self);
}

/* ==========================================================================
 * LrgSimStateful
 * ========================================================================== */

static const gchar *
sense_get_state_id (LrgSimStateful *stateful)
{
	return "destruction-sense";
}

static void
write_vec3 (LrgStateBuffer *b,
            const gdouble  *v)
{
	lrg_state_buffer_write_double (b, v[0]);
	lrg_state_buffer_write_double (b, v[1]);
	lrg_state_buffer_write_double (b, v[2]);
}

static void
read_vec3 (LrgStateBuffer *b,
           gdouble        *v)
{
	v[0] = lrg_state_buffer_read_double (b);
	v[1] = lrg_state_buffer_read_double (b);
	v[2] = lrg_state_buffer_read_double (b);
}

/* read_id:
 * A saved id, interned (%NULL when the read failed). */
static const gchar *
read_id (LrgStateBuffer *b)
{
	g_autofree gchar *text = lrg_state_buffer_read_string (b);

	return text != NULL ? g_intern_string (text) : NULL;
}

static void
sense_save_state (LrgSimStateful *stateful,
                  LrgStateBuffer *b)
{
	LrgDestructionSense *self = LRG_DESTRUCTION_SENSE (stateful);
	guint                live = 0;
	guint                i;
	guint                k;

	lrg_state_buffer_write_uint32 (b, STATE_MAGIC);
	lrg_state_buffer_write_uint32 (b, STATE_VERSION);

	/* the memory, oldest first */
	lrg_state_buffer_write_uint32 (b, self->memory_count);
	for (i = 0; i < self->memory_count; i++)
	{
		guint at = (self->memory_next + self->memory_size - self->memory_count + i) % self->memory_size;
		const LrgDestructionSenseEvent *m = &self->memory[at];

		lrg_state_buffer_write_uint64 (b, m->tick);
		lrg_state_buffer_write_uint32 (b, (guint32) m->kind);
		write_vec3 (b, m->position);
		lrg_state_buffer_write_double (b, m->energy);
		lrg_state_buffer_write_double (b, m->source_loudness);
		lrg_state_buffer_write_uint32 (b, m->changed);
	}

	/* the queue, in order */
	lrg_state_buffer_write_uint32 (b, self->pending->len);
	for (i = 0; i < self->pending->len; i++)
	{
		const Pending *p = &g_array_index (self->pending, Pending, i);

		lrg_state_buffer_write_uint8 (b, (guint8) p->type);
		if (p->type == PENDING_BLAST)
		{
			g_autoptr(GBytes) bytes = lrg_damage_event_to_bytes (&p->event);

			/* the event's own checksummed record */
			lrg_state_buffer_write_data (b, g_bytes_get_data (bytes, NULL), LRG_DAMAGE_EVENT_BYTES);
			lrg_state_buffer_write_uint32 (b, p->changed);
		}
		else
		{
			lrg_state_buffer_write_string (b, p->id);
			lrg_state_buffer_write_uint32 (b, (guint32) p->old_state);
			lrg_state_buffer_write_uint32 (b, (guint32) p->new_state);
			lrg_state_buffer_write_boolean (b, p->box_valid);
			lrg_state_buffer_write_boolean (b, p->flat);
			write_vec3 (b, p->lo);
			write_vec3 (b, p->hi);
		}
	}

	/* the agents (never the blackboards: those are rewritten on load) */
	for (i = 0; i < self->agents->len; i++)
		if (!agent_at (self, i)->removed)
			live++;
	lrg_state_buffer_write_uint32 (b, live);
	for (i = 0; i < self->agents->len; i++)
	{
		const Agent *a = agent_at (self, i);

		if (a->removed)
			continue;
		lrg_state_buffer_write_uint64 (b, a->id);
		write_vec3 (b, a->position);
		lrg_state_buffer_write_boolean (b, a->has_goal);
		write_vec3 (b, a->goal);
		lrg_state_buffer_write_string (b, a->cover_id != NULL ? a->cover_id : "");
		write_vec3 (b, a->cover_position);
		lrg_state_buffer_write_boolean (b, a->cover_dirty);
		lrg_state_buffer_write_double (b, a->threat);
		lrg_state_buffer_write_boolean (b, a->facts.heard);
		for (k = 0; k < 3; k++)
			lrg_state_buffer_write_float (b, a->facts.blast[k]);
		lrg_state_buffer_write_float (b, a->facts.blast_energy);
		lrg_state_buffer_write_float (b, a->facts.blast_loudness);
		lrg_state_buffer_write_int32 (b, a->facts.blast_tick);
		lrg_state_buffer_write_int32 (b, a->facts.blast_kind);
		lrg_state_buffer_write_boolean (b, a->facts.cover_lost);
		lrg_state_buffer_write_int32 (b, a->facts.cover_state);
		lrg_state_buffer_write_boolean (b, a->facts.unsafe);
		lrg_state_buffer_write_string (b, a->facts.unsafe_id);
		lrg_state_buffer_write_boolean (b, a->facts.path_changed);
		lrg_state_buffer_write_string (b, a->facts.path_id);
	}
}

/* bad_state:
 * Sets the error of a refused load. */
static gboolean
bad_state (GError      **error,
           const gchar  *what)
{
	g_set_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_CORRUPT,
	             "destruction sense state: %s", what);
	return FALSE;
}

static gboolean
sense_load_state (LrgSimStateful  *stateful,
                  LrgStateBuffer  *b,
                  GError         **error)
{
	LrgDestructionSense *self = LRG_DESTRUCTION_SENSE (stateful);
	g_autofree LrgDestructionSenseEvent *memory = NULL;
	g_autoptr(GArray) pending = NULL;
	g_autoptr(GArray) agents = NULL;   /* Agent copies without blackboards */
	guint32 n_memory;
	guint32 n_pending;
	guint32 n_agents;
	guint   live = 0;
	guint   i;
	guint   j;
	guint   k;

	/* everything is read into temporaries and checked; the live sense is
	 * only touched when all of it is good */
	if (lrg_state_buffer_read_uint32 (b) != STATE_MAGIC || lrg_state_buffer_read_uint32 (b) != STATE_VERSION)
	{
		if (!lrg_state_buffer_check (b, error))
			return FALSE;
		return bad_state (error, "wrong magic or version");
	}

	n_memory = lrg_state_buffer_read_uint32 (b);
	if (!lrg_state_buffer_check (b, error))
		return FALSE;
	if (n_memory > self->memory_size)
		return bad_state (error, "more remembered events than this sense holds");
	memory = g_new0 (LrgDestructionSenseEvent, self->memory_size);
	for (i = 0; i < n_memory; i++)
	{
		LrgDestructionSenseEvent *m = &memory[i];

		m->tick = lrg_state_buffer_read_uint64 (b);
		m->kind = (LrgDamageKind) lrg_state_buffer_read_uint32 (b);
		read_vec3 (b, m->position);
		m->energy = lrg_state_buffer_read_double (b);
		m->source_loudness = lrg_state_buffer_read_double (b);
		m->changed = lrg_state_buffer_read_uint32 (b);
		if (!lrg_state_buffer_check (b, error))
			return FALSE;
		if ((guint) m->kind > LRG_DAMAGE_KIND_SLICE || !finite3 (m->position) ||
		    !isfinite (m->energy) || !isfinite (m->source_loudness))
			return bad_state (error, "a remembered event is out of range");
	}

	n_pending = lrg_state_buffer_read_uint32 (b);
	if (!lrg_state_buffer_check (b, error))
		return FALSE;
	if (n_pending > MAX_LOADED_PENDING)
		return bad_state (error, "impossible queue length");
	pending = g_array_new (FALSE, TRUE, sizeof (Pending));
	for (i = 0; i < n_pending; i++)
	{
		Pending p;
		guint8  type = lrg_state_buffer_read_uint8 (b);

		memset (&p, 0, sizeof (p));
		if (!lrg_state_buffer_check (b, error))
			return FALSE;
		if (type == PENDING_BLAST)
		{
			g_autoptr(LrgDamageEvent) event = NULL;
			g_autoptr(GBytes)         bytes = lrg_state_buffer_read_data (b);

			if (bytes == NULL || !lrg_state_buffer_check (b, error))
			{
				if (error != NULL && *error == NULL)
					bad_state (error, "truncated event");
				return FALSE;
			}
			/* the event's own reader checks size, magic, checksum, ranges */
			event = lrg_damage_event_new_from_bytes (bytes, error);
			if (event == NULL)
				return FALSE;
			p.type = PENDING_BLAST;
			p.event = *event;
			p.changed = lrg_state_buffer_read_uint32 (b);
		}
		else if (type == PENDING_STATE)
		{
			guint32 old_state;
			guint32 new_state;

			p.type = PENDING_STATE;
			p.id = read_id (b);
			old_state = lrg_state_buffer_read_uint32 (b);
			new_state = lrg_state_buffer_read_uint32 (b);
			p.box_valid = lrg_state_buffer_read_boolean (b);
			p.flat = lrg_state_buffer_read_boolean (b);
			read_vec3 (b, p.lo);
			read_vec3 (b, p.hi);
			if (!lrg_state_buffer_check (b, error))
				return FALSE;
			if (p.id == NULL || old_state > LRG_DESTRUCTIBLE_STATE_DESTROYED ||
			    new_state > LRG_DESTRUCTIBLE_STATE_DESTROYED ||
			    (p.box_valid && (!finite3 (p.lo) || !finite3 (p.hi))))
				return bad_state (error, "a queued state change is out of range");
			p.old_state = (LrgDestructibleState) old_state;
			p.new_state = (LrgDestructibleState) new_state;
		}
		else
			return bad_state (error, "unknown queue record");
		if (!lrg_state_buffer_check (b, error))
			return FALSE;
		g_array_append_val (pending, p);
	}

	/* the agents must be the ones registered now, in the same order: the
	 * bytes do not hold blackboards */
	for (i = 0; i < self->agents->len; i++)
		if (!agent_at (self, i)->removed)
			live++;
	n_agents = lrg_state_buffer_read_uint32 (b);
	if (!lrg_state_buffer_check (b, error))
		return FALSE;
	if (n_agents != live)
		return bad_state (error, "saved with a different set of agents");
	agents = g_array_sized_new (FALSE, TRUE, sizeof (Agent), n_agents);
	for (i = 0, j = 0; i < n_agents; i++, j++)
	{
		g_autofree gchar *cover = NULL;
		Agent             a;

		while (agent_at (self, j)->removed)
			j++;
		memset (&a, 0, sizeof (a));
		a.id = lrg_state_buffer_read_uint64 (b);
		read_vec3 (b, a.position);
		a.has_goal = lrg_state_buffer_read_boolean (b);
		read_vec3 (b, a.goal);
		cover = lrg_state_buffer_read_string (b);
		read_vec3 (b, a.cover_position);
		a.cover_dirty = lrg_state_buffer_read_boolean (b);
		a.threat = lrg_state_buffer_read_double (b);
		a.facts.heard = lrg_state_buffer_read_boolean (b);
		for (k = 0; k < 3; k++)
			a.facts.blast[k] = lrg_state_buffer_read_float (b);
		a.facts.blast_energy = lrg_state_buffer_read_float (b);
		a.facts.blast_loudness = lrg_state_buffer_read_float (b);
		a.facts.blast_tick = lrg_state_buffer_read_int32 (b);
		a.facts.blast_kind = lrg_state_buffer_read_int32 (b);
		a.facts.cover_lost = lrg_state_buffer_read_boolean (b);
		a.facts.cover_state = lrg_state_buffer_read_int32 (b);
		a.facts.unsafe = lrg_state_buffer_read_boolean (b);
		a.facts.unsafe_id = read_id (b);
		a.facts.path_changed = lrg_state_buffer_read_boolean (b);
		a.facts.path_id = read_id (b);
		if (!lrg_state_buffer_check (b, error))
			return FALSE;
		if (a.id != agent_at (self, j)->id)
			return bad_state (error, "saved with a different set of agents");
		if (cover == NULL || a.facts.unsafe_id == NULL || a.facts.path_id == NULL ||
		    !finite3 (a.position) || !finite3 (a.goal) || !finite3 (a.cover_position) ||
		    !isfinite (a.threat) || a.threat < 0.0 || a.threat > 1.0 ||
		    !isfinite (a.facts.blast[0]) || !isfinite (a.facts.blast[1]) || !isfinite (a.facts.blast[2]) ||
		    !isfinite (a.facts.blast_energy) || !isfinite (a.facts.blast_loudness) ||
		    a.facts.blast_kind < -1 || a.facts.blast_kind > (gint) LRG_DAMAGE_KIND_SLICE ||
		    a.facts.cover_state < -1 || a.facts.cover_state > (gint) LRG_DESTRUCTIBLE_STATE_DESTROYED ||
		    a.facts.unsafe != (a.facts.unsafe_id[0] != '\0'))
			return bad_state (error, "an agent record is out of range");
		a.cover_id = cover[0] != '\0' ? g_intern_string (cover) : NULL;
		a.facts.threat = (gfloat) a.threat;
		g_array_append_val (agents, a);
	}

	/* all good: take it over */
	memcpy (self->memory, memory, sizeof (LrgDestructionSenseEvent) * self->memory_size);
	self->memory_count = n_memory;
	self->memory_next = n_memory % self->memory_size;
	g_array_set_size (self->pending, 0);
	g_array_append_vals (self->pending, pending->data, pending->len);
	for (i = 0, j = 0; i < agents->len; i++, j++)
	{
		const Agent *src = &g_array_index (agents, Agent, i);
		Agent       *a;

		while (agent_at (self, j)->removed)
			j++;
		a = agent_at (self, j);
		memcpy (a->position, src->position, sizeof (a->position));
		a->has_goal = src->has_goal;
		memcpy (a->goal, src->goal, sizeof (a->goal));
		a->cover_id = src->cover_id;
		memcpy (a->cover_position, src->cover_position, sizeof (a->cover_position));
		a->cover_dirty = src->cover_dirty;
		a->threat = src->threat;
		a->facts = src->facts;
		a->emit_heard = 0.0;
		a->emit_cover_lost = FALSE;
		/* the blackboard goes back to what it held at the save */
		publish (a, TRUE);
	}

	/* the unsafe list is derived from the world (load the world first) */
	g_array_set_size (self->unsafe, 0);
	for (i = 0; i < lrg_destruction_world_get_count (self->world); i++)
	{
		LrgDestructible *d = lrg_destruction_world_get_nth (self->world, i);

		unsafe_set (self, g_intern_string (lrg_destructible_get_destructible_id (d)));
	}
	return TRUE;
}

static void
lrg_destruction_sense_sim_stateful_init (LrgSimStatefulInterface *iface)
{
	iface->get_state_id = sense_get_state_id;
	iface->save_state = sense_save_state;
	iface->load_state = sense_load_state;
}

/* ==========================================================================
 * GObject
 * ========================================================================== */

static void
lrg_destruction_sense_constructed (GObject *object)
{
	LrgDestructionSense *self = LRG_DESTRUCTION_SENSE (object);

	G_OBJECT_CLASS (lrg_destruction_sense_parent_class)->constructed (object);

	self->memory = g_new0 (LrgDestructionSenseEvent, self->memory_size);
	if (self->world != NULL)
	{
		self->applied_handler = g_signal_connect (self->world, "event-applied",
		                                          G_CALLBACK (on_event_applied), self);
		self->state_handler = g_signal_connect (self->world, "state-changed",
		                                        G_CALLBACK (on_state_changed), self);
		lrg_destruction_sense_resync (self);
	}
}

static void
lrg_destruction_sense_dispose (GObject *object)
{
	LrgDestructionSense *self = LRG_DESTRUCTION_SENSE (object);

	if (self->world != NULL)
	{
		g_clear_signal_handler (&self->applied_handler, self->world);
		g_clear_signal_handler (&self->state_handler, self->world);
	}
	g_clear_object (&self->world);
	if (self->agents != NULL)
		g_array_set_size (self->agents, 0);   /* drops the blackboards */

	G_OBJECT_CLASS (lrg_destruction_sense_parent_class)->dispose (object);
}

static void
lrg_destruction_sense_finalize (GObject *object)
{
	LrgDestructionSense *self = LRG_DESTRUCTION_SENSE (object);

	g_clear_pointer (&self->agents, g_array_unref);
	g_clear_pointer (&self->pending, g_array_unref);
	g_clear_pointer (&self->unsafe, g_array_unref);
	g_clear_pointer (&self->memory, g_free);

	G_OBJECT_CLASS (lrg_destruction_sense_parent_class)->finalize (object);
}

static void
lrg_destruction_sense_get_property (GObject    *object,
                                    guint       prop_id,
                                    GValue     *value,
                                    GParamSpec *pspec)
{
	LrgDestructionSense *self = LRG_DESTRUCTION_SENSE (object);

	switch (prop_id)
	{
	case PROP_WORLD:            g_value_set_object (value, self->world); break;
	case PROP_MEMORY_SIZE:      g_value_set_uint (value, self->memory_size); break;
	case PROP_THREAT_DECAY:     g_value_set_double (value, self->threat_decay); break;
	case PROP_REFERENCE_ENERGY: g_value_set_double (value, self->reference_energy); break;
	case PROP_UNSAFE_MARGIN:    g_value_set_double (value, self->unsafe_margin); break;
	case PROP_PATH_RADIUS:      g_value_set_double (value, self->path_radius); break;
	case PROP_COVER_REFERENCE:  g_value_set_double (value, self->cover_reference); break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
		break;
	}
}

static void
lrg_destruction_sense_set_property (GObject      *object,
                                    guint         prop_id,
                                    const GValue *value,
                                    GParamSpec   *pspec)
{
	LrgDestructionSense *self = LRG_DESTRUCTION_SENSE (object);

	switch (prop_id)
	{
	case PROP_WORLD:            self->world = g_value_dup_object (value); break;
	case PROP_MEMORY_SIZE:      self->memory_size = g_value_get_uint (value); break;
	case PROP_THREAT_DECAY:     self->threat_decay = g_value_get_double (value); break;
	case PROP_REFERENCE_ENERGY: self->reference_energy = g_value_get_double (value); break;
	case PROP_UNSAFE_MARGIN:    self->unsafe_margin = g_value_get_double (value); break;
	case PROP_PATH_RADIUS:      self->path_radius = g_value_get_double (value); break;
	case PROP_COVER_REFERENCE:  self->cover_reference = g_value_get_double (value); break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
		break;
	}
}

static void
lrg_destruction_sense_class_init (LrgDestructionSenseClass *klass)
{
	GObjectClass *object_class = G_OBJECT_CLASS (klass);

	object_class->constructed = lrg_destruction_sense_constructed;
	object_class->dispose = lrg_destruction_sense_dispose;
	object_class->finalize = lrg_destruction_sense_finalize;
	object_class->get_property = lrg_destruction_sense_get_property;
	object_class->set_property = lrg_destruction_sense_set_property;

	/**
	 * LrgDestructionSense:world:
	 *
	 * The destruction world listened to.
	 *
	 * Since: 0.17
	 */
	properties[PROP_WORLD] =
		g_param_spec_object ("world", NULL, NULL, LRG_TYPE_DESTRUCTION_WORLD,
		                     G_PARAM_READWRITE | G_PARAM_CONSTRUCT_ONLY | G_PARAM_STATIC_STRINGS);

	/**
	 * LrgDestructionSense:memory-size:
	 *
	 * How many damage events the sense remembers
	 * (lrg_destruction_sense_get_recent()).
	 *
	 * Since: 0.17
	 */
	properties[PROP_MEMORY_SIZE] =
		g_param_spec_uint ("memory-size", NULL, NULL, 1, MAX_MEMORY_SIZE, 32,
		                   G_PARAM_READWRITE | G_PARAM_CONSTRUCT_ONLY | G_PARAM_STATIC_STRINGS);

	/**
	 * LrgDestructionSense:threat-decay:
	 *
	 * How much threat an agent loses a second (linear): at the default
	 * 0.25 an agent at full alert is calm again after 4 s of silence.
	 *
	 * Since: 0.17
	 */
	properties[PROP_THREAT_DECAY] =
		g_param_spec_double ("threat-decay", NULL, NULL, 0.0, G_MAXDOUBLE, 0.25,
		                     G_PARAM_READWRITE | G_PARAM_CONSTRUCT | G_PARAM_STATIC_STRINGS);

	/**
	 * LrgDestructionSense:reference-energy:
	 *
	 * The event energy in J that sounds at a kind's full loudness;
	 * weaker events are proportionally quieter.
	 *
	 * Since: 0.17
	 */
	properties[PROP_REFERENCE_ENERGY] =
		g_param_spec_double ("reference-energy", NULL, NULL, G_MINDOUBLE, G_MAXDOUBLE, 1.0e6,
		                     G_PARAM_READWRITE | G_PARAM_CONSTRUCT | G_PARAM_STATIC_STRINGS);

	/**
	 * LrgDestructionSense:unsafe-margin:
	 *
	 * How far outside a damaged destructible's bounds an agent still
	 * counts as standing in it, in world units.
	 *
	 * Since: 0.17
	 */
	properties[PROP_UNSAFE_MARGIN] =
		g_param_spec_double ("unsafe-margin", NULL, NULL, 0.0, G_MAXDOUBLE, 0.5,
		                     G_PARAM_READWRITE | G_PARAM_CONSTRUCT | G_PARAM_STATIC_STRINGS);

	/**
	 * LrgDestructionSense:path-radius:
	 *
	 * Half the width of the corridor from an agent to its goal that a
	 * changed destructible must touch to raise the path-changed fact.
	 *
	 * Since: 0.17
	 */
	properties[PROP_PATH_RADIUS] =
		g_param_spec_double ("path-radius", NULL, NULL, 0.0, G_MAXDOUBLE, 0.5,
		                     G_PARAM_READWRITE | G_PARAM_CONSTRUCT | G_PARAM_STATIC_STRINGS);

	/**
	 * LrgDestructionSense:cover-reference:
	 *
	 * The areal toughness in J/m² (toughness times thickness) that
	 * scores 1 in lrg_destruction_sense_evaluate_cover(). The default,
	 * 90 000, is 30 cm of the concrete preset.
	 *
	 * Since: 0.17
	 */
	properties[PROP_COVER_REFERENCE] =
		g_param_spec_double ("cover-reference", NULL, NULL, G_MINDOUBLE, G_MAXDOUBLE, 9.0e4,
		                     G_PARAM_READWRITE | G_PARAM_CONSTRUCT | G_PARAM_STATIC_STRINGS);

	g_object_class_install_properties (object_class, N_PROPS, properties);

	/**
	 * LrgDestructionSense::heard:
	 * @self: the sense
	 * @agent_id: the agent
	 * @loudness: the loudest event it heard in this step, 0 .. 1
	 *
	 * An agent heard at least one damage event in this step. Emitted
	 * from lrg_destruction_sense_step() after every blackboard was
	 * written; handlers may add and remove agents.
	 *
	 * Since: 0.17
	 */
	signals[SIGNAL_HEARD] =
		g_signal_new ("heard", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST,
		              0, NULL, NULL, NULL, G_TYPE_NONE, 2, G_TYPE_UINT64, G_TYPE_DOUBLE);

	/**
	 * LrgDestructionSense::cover-lost:
	 * @self: the sense
	 * @agent_id: the agent
	 * @destructible_id: the id of the cover that is gone
	 *
	 * An agent's registered cover was destroyed. Emitted once per loss
	 * from lrg_destruction_sense_step() after every blackboard was
	 * written; handlers may add and remove agents and register new
	 * cover.
	 *
	 * Since: 0.17
	 */
	signals[SIGNAL_COVER_LOST] =
		g_signal_new ("cover-lost", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST,
		              0, NULL, NULL, NULL, G_TYPE_NONE, 2, G_TYPE_UINT64, G_TYPE_STRING);
}

static void
lrg_destruction_sense_init (LrgDestructionSense *self)
{
	self->agents = g_array_new (FALSE, TRUE, sizeof (Agent));
	g_array_set_clear_func (self->agents, agent_clear);
	self->pending = g_array_new (FALSE, TRUE, sizeof (Pending));
	self->unsafe = g_array_new (FALSE, TRUE, sizeof (Unsafe));
	self->memory_size = 32;

	self->kind_loudness[LRG_DAMAGE_KIND_IMPACT] = 0.6;
	self->kind_loudness[LRG_DAMAGE_KIND_EXPLOSION] = 1.0;
	self->kind_loudness[LRG_DAMAGE_KIND_PROJECTILE] = 0.5;
	self->kind_loudness[LRG_DAMAGE_KIND_CRUSH] = 0.3;
	self->kind_loudness[LRG_DAMAGE_KIND_SLICE] = 0.2;
}

/* ==========================================================================
 * Public API
 * ========================================================================== */

LrgDestructionSense *
lrg_destruction_sense_new (LrgDestructionWorld *world)
{
	g_return_val_if_fail (LRG_IS_DESTRUCTION_WORLD (world), NULL);

	return g_object_new (LRG_TYPE_DESTRUCTION_SENSE, "world", world, NULL);
}

LrgDestructionWorld *
lrg_destruction_sense_get_world (LrgDestructionSense *self)
{
	g_return_val_if_fail (LRG_IS_DESTRUCTION_SENSE (self), NULL);

	return self->world;
}

gboolean
lrg_destruction_sense_add_agent (LrgDestructionSense  *self,
                                 guint64               agent_id,
                                 LrgBlackboard        *blackboard,
                                 gdouble               hearing_radius,
                                 GError              **error)
{
	Agent a;

	g_return_val_if_fail (LRG_IS_DESTRUCTION_SENSE (self), FALSE);
	g_return_val_if_fail (LRG_IS_BLACKBOARD (blackboard), FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

	if (!isfinite (hearing_radius) || hearing_radius <= 0.0)
	{
		g_set_error_literal (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_INVALID_ARGUMENT,
		                     "destruction sense: the hearing radius must be a finite number above 0");
		return FALSE;
	}
	if (find_agent (self, agent_id) >= 0)
	{
		g_set_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_DUPLICATE,
		             "destruction sense: agent %" G_GUINT64_FORMAT " is already registered", agent_id);
		return FALSE;
	}

	memset (&a, 0, sizeof (a));
	a.id = agent_id;
	a.blackboard = g_object_ref (blackboard);
	a.hearing = hearing_radius;
	facts_reset (&a.facts);
	g_array_append_val (self->agents, a);
	return TRUE;
}

gboolean
lrg_destruction_sense_remove_agent (LrgDestructionSense *self,
                                    guint64              agent_id)
{
	gint at;

	g_return_val_if_fail (LRG_IS_DESTRUCTION_SENSE (self), FALSE);

	at = find_agent (self, agent_id);
	if (at < 0)
		return FALSE;
	if (self->stepping)
	{
		/* the step is walking the array: mark now, drop when it is done */
		agent_at (self, (guint) at)->removed = TRUE;
		self->needs_compact = TRUE;
	}
	else
	{
		g_array_remove_index (self->agents, (guint) at);
		self->hint = 0;
	}
	return TRUE;
}

gboolean
lrg_destruction_sense_has_agent (LrgDestructionSense *self,
                                 guint64              agent_id)
{
	g_return_val_if_fail (LRG_IS_DESTRUCTION_SENSE (self), FALSE);

	return find_agent (self, agent_id) >= 0;
}

guint
lrg_destruction_sense_get_agent_count (LrgDestructionSense *self)
{
	guint n = 0;
	guint i;

	g_return_val_if_fail (LRG_IS_DESTRUCTION_SENSE (self), 0);

	for (i = 0; i < self->agents->len; i++)
		if (!agent_at (self, i)->removed)
			n++;
	return n;
}

gboolean
lrg_destruction_sense_set_agent_position (LrgDestructionSense *self,
                                          guint64              agent_id,
                                          const gdouble       *position)
{
	gint at;

	g_return_val_if_fail (LRG_IS_DESTRUCTION_SENSE (self), FALSE);
	g_return_val_if_fail (position != NULL, FALSE);

	at = find_agent (self, agent_id);
	if (at < 0 || !finite3 (position))
		return FALSE;
	memcpy (agent_at (self, (guint) at)->position, position, sizeof (gdouble) * 3);
	return TRUE;
}

gboolean
lrg_destruction_sense_set_agent_goal (LrgDestructionSense *self,
                                      guint64              agent_id,
                                      const gdouble       *goal)
{
	Agent *a;
	gint   at;

	g_return_val_if_fail (LRG_IS_DESTRUCTION_SENSE (self), FALSE);

	at = find_agent (self, agent_id);
	if (at < 0 || (goal != NULL && !finite3 (goal)))
		return FALSE;
	a = agent_at (self, (guint) at);
	a->has_goal = goal != NULL;
	if (goal != NULL)
		memcpy (a->goal, goal, sizeof (a->goal));
	/* a new goal is a new path: nothing on it changed yet (the id of the
	 * last change stays for whoever wants to know what it was) */
	a->facts.path_changed = FALSE;
	return TRUE;
}

gboolean
lrg_destruction_sense_set_cover (LrgDestructionSense *self,
                                 guint64              agent_id,
                                 const gchar         *destructible_id,
                                 const gdouble       *cover_position)
{
	Agent *a;
	gint   at;

	g_return_val_if_fail (LRG_IS_DESTRUCTION_SENSE (self), FALSE);

	at = find_agent (self, agent_id);
	if (at < 0 || (destructible_id != NULL && destructible_id[0] == '\0') ||
	    (cover_position != NULL && !finite3 (cover_position)))
		return FALSE;
	a = agent_at (self, (guint) at);
	a->cover_id = destructible_id != NULL ? g_intern_string (destructible_id) : NULL;
	if (cover_position != NULL)
		memcpy (a->cover_position, cover_position, sizeof (a->cover_position));
	else
		memset (a->cover_position, 0, sizeof (a->cover_position));
	/* new cover: not lost until the next step says so (and a loss of the
	 * new cover is a new loss, signalled again) */
	a->facts.cover_lost = FALSE;
	a->cover_dirty = TRUE;
	return TRUE;
}

const gchar *
lrg_destruction_sense_get_cover (LrgDestructionSense *self,
                                 guint64              agent_id,
                                 gdouble             *cover_position)
{
	Agent *a;
	gint   at;

	g_return_val_if_fail (LRG_IS_DESTRUCTION_SENSE (self), NULL);

	at = find_agent (self, agent_id);
	if (at < 0)
		return NULL;
	a = agent_at (self, (guint) at);
	if (cover_position != NULL)
		memcpy (cover_position, a->cover_position, sizeof (a->cover_position));
	return a->cover_id;
}

gdouble
lrg_destruction_sense_get_threat (LrgDestructionSense *self,
                                  guint64              agent_id)
{
	gint at;

	g_return_val_if_fail (LRG_IS_DESTRUCTION_SENSE (self), 0.0);

	at = find_agent (self, agent_id);
	return at >= 0 ? agent_at (self, (guint) at)->threat : 0.0;
}

void
lrg_destruction_sense_set_kind_loudness (LrgDestructionSense *self,
                                         LrgDamageKind        kind,
                                         gdouble              loudness)
{
	g_return_if_fail (LRG_IS_DESTRUCTION_SENSE (self));
	g_return_if_fail ((guint) kind <= LRG_DAMAGE_KIND_SLICE);
	g_return_if_fail (isfinite (loudness) && loudness >= 0.0 && loudness <= 1.0);

	self->kind_loudness[kind] = loudness;
}

gdouble
lrg_destruction_sense_get_kind_loudness (LrgDestructionSense *self,
                                         LrgDamageKind        kind)
{
	g_return_val_if_fail (LRG_IS_DESTRUCTION_SENSE (self), 0.0);
	g_return_val_if_fail ((guint) kind <= LRG_DAMAGE_KIND_SLICE, 0.0);

	return self->kind_loudness[kind];
}

gdouble
lrg_destruction_sense_loudness (LrgDestructionSense  *self,
                                const LrgDamageEvent *event,
                                const gdouble        *listener,
                                gdouble               hearing_radius)
{
	gdouble d[3];
	gdouble distance;
	gdouble source;

	g_return_val_if_fail (LRG_IS_DESTRUCTION_SENSE (self), 0.0);
	g_return_val_if_fail (event != NULL && listener != NULL, 0.0);

	if (!isfinite (hearing_radius) || hearing_radius <= 0.0)
		return 0.0;
	source = source_loudness (self, event);
	if (source <= 0.0)
		return 0.0;
	d[0] = listener[0] - event->position[0];
	d[1] = listener[1] - event->position[1];
	d[2] = listener[2] - event->position[2];
	distance = sqrt (d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
	if (!(distance < hearing_radius))
		return 0.0;
	return source * (1.0 - distance / hearing_radius);
}

guint
lrg_destruction_sense_get_pending_count (LrgDestructionSense *self)
{
	g_return_val_if_fail (LRG_IS_DESTRUCTION_SENSE (self), 0);

	return self->pending->len;
}

guint
lrg_destruction_sense_get_recent (LrgDestructionSense      *self,
                                  LrgDestructionSenseEvent *events,
                                  guint                     max_events)
{
	guint n;
	guint i;

	g_return_val_if_fail (LRG_IS_DESTRUCTION_SENSE (self), 0);
	g_return_val_if_fail (events != NULL || max_events == 0, 0);

	n = MIN (max_events, self->memory_count);
	for (i = 0; i < n; i++)
	{
		/* newest first: walk back from the slot before the next write */
		guint at = (self->memory_next + self->memory_size - 1 - i) % self->memory_size;

		events[i] = self->memory[at];
	}
	return self->memory_count;
}

void
lrg_destruction_sense_clear_memory (LrgDestructionSense *self)
{
	g_return_if_fail (LRG_IS_DESTRUCTION_SENSE (self));

	self->memory_count = 0;
	self->memory_next = 0;
}

void
lrg_destruction_sense_resync (LrgDestructionSense *self)
{
	guint i;

	g_return_if_fail (LRG_IS_DESTRUCTION_SENSE (self));

	g_array_set_size (self->unsafe, 0);
	for (i = 0; i < lrg_destruction_world_get_count (self->world); i++)
	{
		LrgDestructible *d = lrg_destruction_world_get_nth (self->world, i);

		unsafe_set (self, g_intern_string (lrg_destructible_get_destructible_id (d)));
	}
	for (i = 0; i < self->agents->len; i++)
		agent_at (self, i)->cover_dirty = TRUE;
}

gboolean
lrg_destruction_sense_line_blocked (LrgDestructionSense *self,
                                    const gdouble       *from,
                                    const gdouble       *to)
{
	g_return_val_if_fail (LRG_IS_DESTRUCTION_SENSE (self), FALSE);
	g_return_val_if_fail (from != NULL && to != NULL, FALSE);

	return lrg_breach_planner_trace (self->world, from, to, 0.0, NULL, 0) > 0;
}

gdouble
lrg_destruction_sense_evaluate_cover (LrgDestructionSense  *self,
                                      const gdouble        *position,
                                      const gdouble        *threat_position,
                                      const gchar         **cover_id,
                                      GError              **error)
{
	LrgBreachCrossing crossings[COVER_CROSSINGS];
	gdouble           areal = 0.0;
	guint             n;
	guint             i;

	g_return_val_if_fail (LRG_IS_DESTRUCTION_SENSE (self), -1.0);
	g_return_val_if_fail (position != NULL && threat_position != NULL, -1.0);
	g_return_val_if_fail (error == NULL || *error == NULL, -1.0);

	if (cover_id != NULL)
		*cover_id = NULL;
	if (!finite3 (position) || !finite3 (threat_position))
	{
		g_set_error_literal (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_INVALID_ARGUMENT,
		                     "destruction sense: cover positions must be finite");
		return -1.0;
	}

	/* traced from the agent outwards, so the first crossing is the cover
	 * it stands behind */
	n = lrg_breach_planner_trace (self->world, position, threat_position, 0.0, crossings, COVER_CROSSINGS);
	n = MIN (n, (guint) COVER_CROSSINGS);
	for (i = 0; i < n; i++)
	{
		LrgDestructible        *d = crossings[i].destructible;
		LrgDestructionMaterial *material = lrg_destructible_get_material (d);

		if (i == 0 && cover_id != NULL)
			*cover_id = lrg_destructible_get_destructible_id (d);
		if (material == NULL)
			continue;
		/* J/m^3 * m = J/m^2: what a square metre of hole through it costs */
		areal += lrg_destruction_material_get_toughness (material) * crossings[i].thickness *
		         lrg_breach_state_factor (lrg_destructible_get_state (d));
	}
	return MIN (1.0, areal / self->cover_reference);
}
