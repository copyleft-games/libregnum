/* lrg-bt-destruction.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The destruction leaves: three conditions over the keys of
 * LrgDestructionSense and the breach action. See lrg-bt-destruction.h.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-bt-destruction.h"
#include "lrg-bt-asset.h"

#define LRG_LOG_DOMAIN LRG_LOG_DOMAIN_AI
#include "../lrg-log.h"

/* room for a key plus a suffix */
#define KEY_BUFFER (160)
/* how far before and behind the obstacle the "still in the way?" trace runs */
#define THROUGH_MARGIN (0.05)

/* ==========================================================================
 * Blackboard helpers
 * ========================================================================== */

/* sub_key:
 * "@key@suffix" in @buffer. */
static const gchar *
sub_key (gchar       *buffer,
         const gchar *key,
         const gchar *suffix)
{
	g_snprintf (buffer, KEY_BUFFER, "%s%s", key, suffix);
	return buffer;
}

void
lrg_bt_destruction_set_vector (LrgBlackboard *blackboard,
                               const gchar   *key,
                               const gdouble *vector)
{
	gchar name[KEY_BUFFER];

	g_return_if_fail (LRG_IS_BLACKBOARD (blackboard));
	g_return_if_fail (key != NULL && vector != NULL);

	lrg_blackboard_set_float (blackboard, sub_key (name, key, ".x"), (gfloat) vector[0]);
	lrg_blackboard_set_float (blackboard, sub_key (name, key, ".y"), (gfloat) vector[1]);
	lrg_blackboard_set_float (blackboard, sub_key (name, key, ".z"), (gfloat) vector[2]);
}

gboolean
lrg_bt_destruction_get_vector (LrgBlackboard *blackboard,
                               const gchar   *key,
                               gdouble       *vector)
{
	static const gchar * const suffixes[3] = { ".x", ".y", ".z" };
	gchar name[KEY_BUFFER];
	guint k;

	g_return_val_if_fail (LRG_IS_BLACKBOARD (blackboard), FALSE);
	g_return_val_if_fail (key != NULL && vector != NULL, FALSE);

	for (k = 0; k < 3; k++)
	{
		sub_key (name, key, suffixes[k]);
		if (!lrg_blackboard_has_key (blackboard, name))
			return FALSE;
		vector[k] = (gdouble) lrg_blackboard_get_float (blackboard, name, 0.0f);
	}
	return TRUE;
}

void
lrg_bt_destruction_set_attacker (LrgBlackboard           *blackboard,
                                 const LrgBreachAttacker *attacker)
{
	gchar name[KEY_BUFFER];

	g_return_if_fail (LRG_IS_BLACKBOARD (blackboard));
	g_return_if_fail (attacker != NULL);

#define W(suffix) sub_key (name, LRG_BREACH_KEY_WEAPON, suffix)
	lrg_blackboard_set_int (blackboard, W (".kind"), (gint) attacker->kind);
	lrg_blackboard_set_int (blackboard, W (".type"), (gint) attacker->type);
	lrg_blackboard_set_int (blackboard, W (".falloff"), (gint) attacker->falloff);
	lrg_blackboard_set_int (blackboard, W (".instigator"), (gint) (attacker->instigator & 0x7fffffffu));
	lrg_blackboard_set_float (blackboard, W (".energy"), (gfloat) attacker->energy);
	lrg_blackboard_set_float (blackboard, W (".impulse"), (gfloat) attacker->impulse);
	lrg_blackboard_set_float (blackboard, W (".radius"), (gfloat) attacker->radius);
	lrg_blackboard_set_float (blackboard, W (".rate"), (gfloat) attacker->hits_per_second);
	lrg_blackboard_set_float (blackboard, W (".walk-speed"), (gfloat) attacker->walk_speed);
	lrg_blackboard_set_float (blackboard, W (".corridor-radius"), (gfloat) attacker->corridor_radius);
	lrg_blackboard_set_float (blackboard, W (".detour"), (gfloat) attacker->detour);
#undef W
}

gboolean
lrg_bt_destruction_get_attacker (LrgBlackboard     *blackboard,
                                 LrgBreachAttacker *attacker)
{
	g_autoptr(LrgBreachAttacker) defaults = NULL;
	gchar name[KEY_BUFFER];
	gint  kind;
	gint  type;

	g_return_val_if_fail (LRG_IS_BLACKBOARD (blackboard), FALSE);
	g_return_val_if_fail (attacker != NULL, FALSE);

#define W(suffix) sub_key (name, LRG_BREACH_KEY_WEAPON, suffix)
	if (!lrg_blackboard_has_key (blackboard, W (".kind")) ||
	    !lrg_blackboard_has_key (blackboard, W (".type")) ||
	    !lrg_blackboard_has_key (blackboard, W (".energy")) ||
	    !lrg_blackboard_has_key (blackboard, W (".radius")) ||
	    !lrg_blackboard_has_key (blackboard, W (".rate")))
		return FALSE;

	kind = lrg_blackboard_get_int (blackboard, W (".kind"), -1);
	type = lrg_blackboard_get_int (blackboard, W (".type"), -1);
	if (kind < 0 || kind > (gint) LRG_DAMAGE_KIND_SLICE || type < 0 || type >= LRG_DAMAGE_TYPE_COUNT)
		return FALSE;

	/* the defaults of the constructor, then whatever the blackboard has */
	defaults = lrg_breach_attacker_new ((LrgDamageKind) kind, (LrgDamageType) type,
	                                    (gdouble) lrg_blackboard_get_float (blackboard, W (".energy"), 0.0f),
	                                    (gdouble) lrg_blackboard_get_float (blackboard, W (".radius"), 0.0f),
	                                    (gdouble) lrg_blackboard_get_float (blackboard, W (".rate"), 0.0f));
	*attacker = *defaults;
	attacker->falloff = (LrgDamageFalloff) lrg_blackboard_get_int (blackboard, W (".falloff"),
	                                                               (gint) defaults->falloff);
	attacker->instigator = (guint64) MAX (0, lrg_blackboard_get_int (blackboard, W (".instigator"), 0));
	attacker->impulse = (gdouble) lrg_blackboard_get_float (blackboard, W (".impulse"),
	                                                        (gfloat) defaults->impulse);
	attacker->walk_speed = (gdouble) lrg_blackboard_get_float (blackboard, W (".walk-speed"),
	                                                           (gfloat) defaults->walk_speed);
	attacker->corridor_radius = (gdouble) lrg_blackboard_get_float (blackboard, W (".corridor-radius"),
	                                                                (gfloat) defaults->corridor_radius);
	attacker->detour = (gdouble) lrg_blackboard_get_float (blackboard, W (".detour"),
	                                                       (gfloat) defaults->detour);
#undef W
	return lrg_breach_attacker_validate (attacker, NULL);
}

/* ==========================================================================
 * LrgBTHeardBlast
 * ========================================================================== */

struct _LrgBTHeardBlast
{
	LrgBTNode parent_instance;

	gfloat    threshold;
};

G_DEFINE_FINAL_TYPE (LrgBTHeardBlast, lrg_bt_heard_blast, LRG_TYPE_BT_NODE)

enum
{
	HEARD_PROP_0,
	HEARD_PROP_THRESHOLD,
	HEARD_N_PROPS
};

static GParamSpec *heard_properties[HEARD_N_PROPS];

static LrgBTStatus
lrg_bt_heard_blast_tick (LrgBTNode     *node,
                         LrgBlackboard *blackboard,
                         gfloat         delta_time)
{
	LrgBTHeardBlast *self = LRG_BT_HEARD_BLAST (node);

	/* no key: no sense serves this agent, so it heard nothing */
	if (!lrg_blackboard_has_key (blackboard, LRG_DESTRUCTION_KEY_THREAT))
		return LRG_BT_STATUS_FAILURE;
	return lrg_blackboard_get_float (blackboard, LRG_DESTRUCTION_KEY_THREAT, 0.0f) >= self->threshold
	       ? LRG_BT_STATUS_SUCCESS : LRG_BT_STATUS_FAILURE;
}

static void
lrg_bt_heard_blast_get_property (GObject    *object,
                                 guint       prop_id,
                                 GValue     *value,
                                 GParamSpec *pspec)
{
	LrgBTHeardBlast *self = LRG_BT_HEARD_BLAST (object);

	switch (prop_id)
	{
	case HEARD_PROP_THRESHOLD:
		g_value_set_float (value, self->threshold);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
		break;
	}
}

static void
lrg_bt_heard_blast_set_property (GObject      *object,
                                 guint         prop_id,
                                 const GValue *value,
                                 GParamSpec   *pspec)
{
	LrgBTHeardBlast *self = LRG_BT_HEARD_BLAST (object);

	switch (prop_id)
	{
	case HEARD_PROP_THRESHOLD:
		self->threshold = g_value_get_float (value);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
		break;
	}
}

static void
lrg_bt_heard_blast_class_init (LrgBTHeardBlastClass *klass)
{
	GObjectClass   *object_class = G_OBJECT_CLASS (klass);
	LrgBTNodeClass *node_class = LRG_BT_NODE_CLASS (klass);

	object_class->get_property = lrg_bt_heard_blast_get_property;
	object_class->set_property = lrg_bt_heard_blast_set_property;
	node_class->tick = lrg_bt_heard_blast_tick;

	/**
	 * LrgBTHeardBlast:threshold:
	 *
	 * The threat level (0 .. 1) at or above which the condition
	 * succeeds.
	 *
	 * Since: 0.17
	 */
	heard_properties[HEARD_PROP_THRESHOLD] =
		g_param_spec_float ("threshold", NULL, NULL, 0.0f, 1.0f, 0.1f,
		                    G_PARAM_READWRITE | G_PARAM_CONSTRUCT | G_PARAM_STATIC_STRINGS);
	g_object_class_install_properties (object_class, HEARD_N_PROPS, heard_properties);
}

static void
lrg_bt_heard_blast_init (LrgBTHeardBlast *self)
{
}

LrgBTHeardBlast *
lrg_bt_heard_blast_new (gfloat threshold)
{
	return g_object_new (LRG_TYPE_BT_HEARD_BLAST, "threshold", CLAMP (threshold, 0.0f, 1.0f), NULL);
}

gfloat
lrg_bt_heard_blast_get_threshold (LrgBTHeardBlast *self)
{
	g_return_val_if_fail (LRG_IS_BT_HEARD_BLAST (self), 0.0f);

	return self->threshold;
}

void
lrg_bt_heard_blast_set_threshold (LrgBTHeardBlast *self,
                                  gfloat           threshold)
{
	g_return_if_fail (LRG_IS_BT_HEARD_BLAST (self));

	g_object_set (self, "threshold", CLAMP (threshold, 0.0f, 1.0f), NULL);
}

/* ==========================================================================
 * LrgBTCoverIntact
 * ========================================================================== */

struct _LrgBTCoverIntact
{
	LrgBTNode parent_instance;

	gint      max_state;
};

G_DEFINE_FINAL_TYPE (LrgBTCoverIntact, lrg_bt_cover_intact, LRG_TYPE_BT_NODE)

enum
{
	COVER_PROP_0,
	COVER_PROP_MAX_STATE,
	COVER_N_PROPS
};

static GParamSpec *cover_properties[COVER_N_PROPS];

static LrgBTStatus
lrg_bt_cover_intact_tick (LrgBTNode     *node,
                          LrgBlackboard *blackboard,
                          gfloat         delta_time)
{
	LrgBTCoverIntact *self = LRG_BT_COVER_INTACT (node);
	gint              state;

	/* -1: no cover registered (or no sense at all) */
	state = lrg_blackboard_get_int (blackboard, LRG_DESTRUCTION_KEY_COVER_STATE, -1);
	if (state < 0 || state > self->max_state)
		return LRG_BT_STATUS_FAILURE;
	if (lrg_blackboard_get_bool (blackboard, LRG_DESTRUCTION_KEY_COVER_LOST, TRUE))
		return LRG_BT_STATUS_FAILURE;
	return LRG_BT_STATUS_SUCCESS;
}

static void
lrg_bt_cover_intact_get_property (GObject    *object,
                                  guint       prop_id,
                                  GValue     *value,
                                  GParamSpec *pspec)
{
	LrgBTCoverIntact *self = LRG_BT_COVER_INTACT (object);

	switch (prop_id)
	{
	case COVER_PROP_MAX_STATE:
		g_value_set_int (value, self->max_state);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
		break;
	}
}

static void
lrg_bt_cover_intact_set_property (GObject      *object,
                                  guint         prop_id,
                                  const GValue *value,
                                  GParamSpec   *pspec)
{
	LrgBTCoverIntact *self = LRG_BT_COVER_INTACT (object);

	switch (prop_id)
	{
	case COVER_PROP_MAX_STATE:
		self->max_state = g_value_get_int (value);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
		break;
	}
}

static void
lrg_bt_cover_intact_class_init (LrgBTCoverIntactClass *klass)
{
	GObjectClass   *object_class = G_OBJECT_CLASS (klass);
	LrgBTNodeClass *node_class = LRG_BT_NODE_CLASS (klass);

	object_class->get_property = lrg_bt_cover_intact_get_property;
	object_class->set_property = lrg_bt_cover_intact_set_property;
	node_class->tick = lrg_bt_cover_intact_tick;

	/**
	 * LrgBTCoverIntact:max-state:
	 *
	 * The worst #LrgDestructibleState (0 intact, 1 damaged, 2 broken)
	 * the agent's cover may be in for the condition to succeed.
	 *
	 * Since: 0.17
	 */
	cover_properties[COVER_PROP_MAX_STATE] =
		g_param_spec_int ("max-state", NULL, NULL, 0, (gint) LRG_DESTRUCTIBLE_STATE_BROKEN,
		                  (gint) LRG_DESTRUCTIBLE_STATE_BROKEN,
		                  G_PARAM_READWRITE | G_PARAM_CONSTRUCT | G_PARAM_STATIC_STRINGS);
	g_object_class_install_properties (object_class, COVER_N_PROPS, cover_properties);
}

static void
lrg_bt_cover_intact_init (LrgBTCoverIntact *self)
{
}

LrgBTCoverIntact *
lrg_bt_cover_intact_new (void)
{
	return g_object_new (LRG_TYPE_BT_COVER_INTACT, NULL);
}

gint
lrg_bt_cover_intact_get_max_state (LrgBTCoverIntact *self)
{
	g_return_val_if_fail (LRG_IS_BT_COVER_INTACT (self), 0);

	return self->max_state;
}

void
lrg_bt_cover_intact_set_max_state (LrgBTCoverIntact *self,
                                   gint              max_state)
{
	g_return_if_fail (LRG_IS_BT_COVER_INTACT (self));

	g_object_set (self, "max-state", CLAMP (max_state, 0, (gint) LRG_DESTRUCTIBLE_STATE_BROKEN), NULL);
}

/* ==========================================================================
 * LrgBTIsUnsafe
 * ========================================================================== */

struct _LrgBTIsUnsafe
{
	LrgBTNode parent_instance;
};

G_DEFINE_FINAL_TYPE (LrgBTIsUnsafe, lrg_bt_is_unsafe, LRG_TYPE_BT_NODE)

static LrgBTStatus
lrg_bt_is_unsafe_tick (LrgBTNode     *node,
                       LrgBlackboard *blackboard,
                       gfloat         delta_time)
{
	return lrg_blackboard_get_bool (blackboard, LRG_DESTRUCTION_KEY_UNSAFE, FALSE)
	       ? LRG_BT_STATUS_SUCCESS : LRG_BT_STATUS_FAILURE;
}

static void
lrg_bt_is_unsafe_class_init (LrgBTIsUnsafeClass *klass)
{
	LRG_BT_NODE_CLASS (klass)->tick = lrg_bt_is_unsafe_tick;
}

static void
lrg_bt_is_unsafe_init (LrgBTIsUnsafe *self)
{
}

LrgBTIsUnsafe *
lrg_bt_is_unsafe_new (void)
{
	return g_object_new (LRG_TYPE_BT_IS_UNSAFE, NULL);
}

/* ==========================================================================
 * LrgBTBreach
 * ========================================================================== */

struct _LrgBTBreach
{
	LrgBTNode            parent_instance;

	gfloat               max_hits_factor;

	/* one run */
	gboolean             running;
	LrgDestructionWorld *world;          /* referenced while running */
	gulong               damaged_handler;
	LrgBreachPlan       *plan;           /* kept after the run for overlays */
	LrgBreachAttacker    attacker;
	guint                hits_fired;
	guint                hit_limit;
	gdouble              cooldown;       /* seconds until the next hit */
	gdouble              removed;        /* volume the target lost since the start */
};

G_DEFINE_FINAL_TYPE (LrgBTBreach, lrg_bt_breach, LRG_TYPE_BT_NODE)

enum
{
	BREACH_PROP_0,
	BREACH_PROP_MAX_HITS_FACTOR,
	BREACH_N_PROPS
};

static GParamSpec *breach_properties[BREACH_N_PROPS];

/* on_damaged:
 * Adds up what the target lost. Only bookkeeping: damage is never
 * applied from a signal handler. */
static void
on_damaged (LrgDestructionWorld   *world,
            LrgDestructible       *destructible,
            const LrgDamageEvent  *event,
            const LrgDamageResult *result,
            gpointer               user_data)
{
	LrgBTBreach *self = LRG_BT_BREACH (user_data);

	if (self->plan != NULL && self->plan->obstacle_id != NULL &&
	    g_strcmp0 (lrg_destructible_get_destructible_id (destructible), self->plan->obstacle_id) == 0)
		self->removed += result->volume_removed;
}

/* breach_stop:
 * Ends a run: lets go of the world. The plan stays for overlays. */
static void
breach_stop (LrgBTBreach *self)
{
	if (self->world != NULL)
		g_clear_signal_handler (&self->damaged_handler, self->world);
	g_clear_object (&self->world);
	self->running = FALSE;
}

/* write_plan:
 * The plan and the run's counters on the blackboard. */
static void
write_plan (LrgBTBreach   *self,
            LrgBlackboard *blackboard)
{
	const LrgBreachPlan *plan = self->plan;

	lrg_blackboard_set_int (blackboard, LRG_BREACH_KEY_DECISION, (gint) plan->decision);
	lrg_blackboard_set_string (blackboard, LRG_BREACH_KEY_TARGET_ID,
	                           plan->obstacle_id != NULL ? plan->obstacle_id : "");
	lrg_bt_destruction_set_vector (blackboard, LRG_BREACH_KEY_TARGET, plan->point);
	lrg_bt_destruction_set_vector (blackboard, LRG_BREACH_KEY_VIA, plan->via);
	lrg_blackboard_set_float (blackboard, LRG_BREACH_KEY_TIME, (gfloat) plan->breach_time);
	lrg_blackboard_set_float (blackboard, LRG_BREACH_KEY_AROUND_TIME, (gfloat) plan->around_time);
}

/* write_hits:
 * The counters that move with every shot. */
static void
write_hits (LrgBTBreach   *self,
            LrgBlackboard *blackboard)
{
	guint planned = self->plan != NULL && self->plan->decision == LRG_BREACH_DECISION_BREACH
	                ? self->plan->hits : 0;

	lrg_blackboard_set_int (blackboard, LRG_BREACH_KEY_HITS_FIRED, (gint) self->hits_fired);
	lrg_blackboard_set_int (blackboard, LRG_BREACH_KEY_HITS_LEFT,
	                        planned > self->hits_fired ? (gint) (planned - self->hits_fired) : 0);
}

/* breach_begin:
 * The first tick of a run: read the inputs, plan, decide. Returns the
 * status to report; RUNNING means the run started. */
static LrgBTStatus
breach_begin (LrgBTBreach   *self,
              LrgBlackboard *blackboard)
{
	g_autoptr(GError) error = NULL;
	GObject          *world;
	gdouble           start[3];
	gdouble           goal[3];
	gdouble           around = -1.0;

	world = lrg_blackboard_get_object (blackboard, LRG_BREACH_KEY_WORLD);
	if (world == NULL || !LRG_IS_DESTRUCTION_WORLD (world))
	{
		lrg_debug (LRG_LOG_DOMAIN_AI, "breach: no destruction world on the blackboard");
		return LRG_BT_STATUS_FAILURE;
	}
	if (!lrg_bt_destruction_get_vector (blackboard, LRG_BREACH_KEY_START, start) ||
	    !lrg_bt_destruction_get_vector (blackboard, LRG_BREACH_KEY_GOAL, goal) ||
	    !lrg_bt_destruction_get_attacker (blackboard, &self->attacker))
	{
		lrg_debug (LRG_LOG_DOMAIN_AI, "breach: start, goal or weapon missing or invalid");
		return LRG_BT_STATUS_FAILURE;
	}
	if (lrg_blackboard_has_key (blackboard, LRG_BREACH_KEY_AROUND_LENGTH))
		around = (gdouble) lrg_blackboard_get_float (blackboard, LRG_BREACH_KEY_AROUND_LENGTH, -1.0f);

	g_clear_pointer (&self->plan, lrg_breach_plan_free);
	self->plan = lrg_breach_planner_plan (LRG_DESTRUCTION_WORLD (world), start, goal, &self->attacker,
	                                      around, &error);
	self->hits_fired = 0;
	if (self->plan == NULL)
	{
		lrg_debug (LRG_LOG_DOMAIN_AI, "breach: %s", error->message);
		return LRG_BT_STATUS_FAILURE;
	}
	write_plan (self, blackboard);
	write_hits (self, blackboard);

	switch (self->plan->decision)
	{
	case LRG_BREACH_DECISION_CLEAR:
		return LRG_BT_STATUS_SUCCESS;
	case LRG_BREACH_DECISION_BREACH:
		break;
	case LRG_BREACH_DECISION_GO_AROUND:
	case LRG_BREACH_DECISION_IMPOSSIBLE:
	default:
		return LRG_BT_STATUS_FAILURE;
	}

	/* the run: allow some more hits than planned (the estimate is an
	 * estimate), but not for ever */
	self->world = LRG_DESTRUCTION_WORLD (g_object_ref (world));
	self->damaged_handler = g_signal_connect (self->world, "damaged", G_CALLBACK (on_damaged), self);
	self->hit_limit = (guint) ceil ((gdouble) self->max_hits_factor * (gdouble) self->plan->hits);
	self->hit_limit = MAX (self->hit_limit, self->plan->hits);
	self->cooldown = 0.0;
	self->removed = 0.0;
	self->running = TRUE;
	return LRG_BT_STATUS_RUNNING;
}

/* breach_through:
 * Whether the target no longer stands in the way. */
static gboolean
breach_through (LrgBTBreach *self)
{
	const LrgBreachPlan *plan = self->plan;
	LrgBreachCrossing    crossings[LRG_BREACH_MAX_OBSTACLES];
	LrgDestructible     *target;
	gdouble              from[3];
	gdouble              to[3];
	guint                n;
	guint                i;
	guint                k;

	target = lrg_destruction_world_lookup (self->world, plan->obstacle_id);
	if (target == NULL || lrg_destructible_get_state (target) == LRG_DESTRUCTIBLE_STATE_DESTROYED)
		return TRUE;
	/* a destructible that cannot say where its matter is (no occupancy
	 * query: it is only a bounds box) would block the trace below until
	 * the whole of it is gone; for those, and only those, the old
	 * estimate stands in: a hole of the planned size was made, wherever
	 * the rest still stands */
	if (LRG_DESTRUCTIBLE_GET_IFACE (target)->occupancy == NULL &&
	    plan->plug_volume > 0.0 && self->removed >= plan->plug_volume)
		return TRUE;

	/* is its matter still across the corridor where the plan goes
	 * through? The trace marches the corridor through what really
	 * stands, so this is "the hole is open", not "enough was removed" */
	for (k = 0; k < 3; k++)
	{
		from[k] = plan->point[k] - plan->direction[k] * THROUGH_MARGIN;
		to[k] = plan->point[k] + plan->direction[k] * (plan->thickness + THROUGH_MARGIN);
	}
	n = lrg_breach_planner_trace (self->world, from, to, self->attacker.corridor_radius, crossings,
	                              LRG_BREACH_MAX_OBSTACLES);
	n = MIN (n, (guint) LRG_BREACH_MAX_OBSTACLES);
	for (i = 0; i < n; i++)
	{
		if (crossings[i].destructible == target)
			return FALSE;
	}
	return TRUE;
}

static LrgBTStatus
lrg_bt_breach_tick (LrgBTNode     *node,
                    LrgBlackboard *blackboard,
                    gfloat         delta_time)
{
	LrgBTBreach    *self = LRG_BT_BREACH (node);
	LrgDamageEvent  event;

	if (!self->running)
	{
		LrgBTStatus status = breach_begin (self, blackboard);

		if (status != LRG_BT_STATUS_RUNNING)
			return status;
	}
	else if (isfinite (delta_time) && delta_time > 0.0f)
		self->cooldown -= (gdouble) delta_time;

	/* hits queued on earlier ticks were applied by the world's step since */
	if (breach_through (self))
	{
		breach_stop (self);
		return LRG_BT_STATUS_SUCCESS;
	}
	if (self->cooldown > 0.0)
		return LRG_BT_STATUS_RUNNING;   /* reloading */

	if (self->hits_fired >= self->hit_limit)
	{
		lrg_debug (LRG_LOG_DOMAIN_AI, "breach: %u hits did not open %s", self->hits_fired,
		           self->plan->obstacle_id);
		breach_stop (self);
		return LRG_BT_STATUS_FAILURE;
	}

	/* one hit, queued: the world applies it on its next fixed step */
	if (!lrg_breach_plan_make_event (self->plan, &self->attacker, self->hits_fired, &event) ||
	    !lrg_destruction_world_queue_damage (self->world, &event, NULL))
	{
		lrg_debug (LRG_LOG_DOMAIN_AI, "breach: the hit could not be queued");
		breach_stop (self);
		return LRG_BT_STATUS_FAILURE;
	}
	self->hits_fired++;
	self->cooldown += 1.0 / self->attacker.hits_per_second;
	/* a long frame must not bank several shots */
	if (self->cooldown < 0.0)
		self->cooldown = 0.0;
	write_hits (self, blackboard);
	return LRG_BT_STATUS_RUNNING;
}

static void
lrg_bt_breach_reset (LrgBTNode *node)
{
	breach_stop (LRG_BT_BREACH (node));
	if (LRG_BT_NODE_CLASS (lrg_bt_breach_parent_class)->reset != NULL)
		LRG_BT_NODE_CLASS (lrg_bt_breach_parent_class)->reset (node);
}

static void
lrg_bt_breach_abort (LrgBTNode *node)
{
	breach_stop (LRG_BT_BREACH (node));
	if (LRG_BT_NODE_CLASS (lrg_bt_breach_parent_class)->abort != NULL)
		LRG_BT_NODE_CLASS (lrg_bt_breach_parent_class)->abort (node);
}

static void
lrg_bt_breach_dispose (GObject *object)
{
	breach_stop (LRG_BT_BREACH (object));

	G_OBJECT_CLASS (lrg_bt_breach_parent_class)->dispose (object);
}

static void
lrg_bt_breach_finalize (GObject *object)
{
	LrgBTBreach *self = LRG_BT_BREACH (object);

	g_clear_pointer (&self->plan, lrg_breach_plan_free);

	G_OBJECT_CLASS (lrg_bt_breach_parent_class)->finalize (object);
}

static void
lrg_bt_breach_get_property (GObject    *object,
                            guint       prop_id,
                            GValue     *value,
                            GParamSpec *pspec)
{
	LrgBTBreach *self = LRG_BT_BREACH (object);

	switch (prop_id)
	{
	case BREACH_PROP_MAX_HITS_FACTOR:
		g_value_set_float (value, self->max_hits_factor);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
		break;
	}
}

static void
lrg_bt_breach_set_property (GObject      *object,
                            guint         prop_id,
                            const GValue *value,
                            GParamSpec   *pspec)
{
	LrgBTBreach *self = LRG_BT_BREACH (object);

	switch (prop_id)
	{
	case BREACH_PROP_MAX_HITS_FACTOR:
		self->max_hits_factor = g_value_get_float (value);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
		break;
	}
}

/* A plan holds on to the world as it was: whoever loads in the middle of a breach plans it
 * again from where it stands, with the walls as they are then. */
static gboolean
lrg_bt_breach_load_state (LrgBTNode      *node,
                          LrgBlackboard  *blackboard,
                          LrgStateBuffer *buffer)
{
	(void) blackboard;
	(void) buffer;
	breach_stop (LRG_BT_BREACH (node));
	return TRUE;
}

static void
lrg_bt_breach_class_init (LrgBTBreachClass *klass)
{
	GObjectClass   *object_class = G_OBJECT_CLASS (klass);
	LrgBTNodeClass *node_class = LRG_BT_NODE_CLASS (klass);

	object_class->dispose = lrg_bt_breach_dispose;
	object_class->finalize = lrg_bt_breach_finalize;
	object_class->get_property = lrg_bt_breach_get_property;
	object_class->set_property = lrg_bt_breach_set_property;
	node_class->tick = lrg_bt_breach_tick;
	node_class->reset = lrg_bt_breach_reset;
	node_class->abort = lrg_bt_breach_abort;
	node_class->load_state = lrg_bt_breach_load_state;

	/**
	 * LrgBTBreach:max-hits-factor:
	 *
	 * How many times the planned number of hits the action may fire
	 * before it fails.
	 *
	 * Since: 0.17
	 */
	breach_properties[BREACH_PROP_MAX_HITS_FACTOR] =
		g_param_spec_float ("max-hits-factor", NULL, NULL, 1.0f, 1000.0f, 3.0f,
		                    G_PARAM_READWRITE | G_PARAM_CONSTRUCT | G_PARAM_STATIC_STRINGS);
	g_object_class_install_properties (object_class, BREACH_N_PROPS, breach_properties);
}

static void
lrg_bt_breach_init (LrgBTBreach *self)
{
}

LrgBTBreach *
lrg_bt_breach_new (void)
{
	return g_object_new (LRG_TYPE_BT_BREACH, NULL);
}

const LrgBreachPlan *
lrg_bt_breach_get_plan (LrgBTBreach *self)
{
	g_return_val_if_fail (LRG_IS_BT_BREACH (self), NULL);

	return self->plan;
}

guint
lrg_bt_breach_get_hits_fired (LrgBTBreach *self)
{
	g_return_val_if_fail (LRG_IS_BT_BREACH (self), 0);

	return self->hits_fired;
}

gfloat
lrg_bt_breach_get_max_hits_factor (LrgBTBreach *self)
{
	g_return_val_if_fail (LRG_IS_BT_BREACH (self), 0.0f);

	return self->max_hits_factor;
}

void
lrg_bt_breach_set_max_hits_factor (LrgBTBreach *self,
                                   gfloat       factor)
{
	g_return_if_fail (LRG_IS_BT_BREACH (self));

	g_object_set (self, "max-hits-factor", CLAMP (factor, 1.0f, 1000.0f), NULL);
}

/* ==========================================================================
 * Tree assets
 * ========================================================================== */

void
lrg_bt_destruction_register_node_types (void)
{
	lrg_bt_register_node_type ("heard_blast", LRG_TYPE_BT_HEARD_BLAST);
	lrg_bt_register_node_type ("cover_intact", LRG_TYPE_BT_COVER_INTACT);
	lrg_bt_register_node_type ("is_unsafe", LRG_TYPE_BT_IS_UNSAFE);
	lrg_bt_register_node_type ("breach", LRG_TYPE_BT_BREACH);
}
