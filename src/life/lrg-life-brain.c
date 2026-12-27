/* lrg-life-brain.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../ai/lrg-bt-asset.h"
#include "../ai/lrg-bt-destruction.h"
#include "../world3d/components/lrg-ai-component.h"
#include "../world3d/lrg-entity3d.h"
#include "lrg-creature-component.h"
#include "lrg-life-brain.h"

void
lrg_life_brain_set_creature (LrgBlackboard *blackboard,
                             LrgLife       *life,
                             guint          id)
{
	g_return_if_fail (LRG_IS_BLACKBOARD (blackboard) && LRG_IS_LIFE (life));

	lrg_blackboard_set_object (blackboard, LRG_LIFE_KEY_LIFE, G_OBJECT (life));
	lrg_blackboard_set_int (blackboard, LRG_LIFE_KEY_ID, (gint) id);
}

/* Whom the tree thinks for, alive or not. */
static LrgLife *
find_life (LrgBlackboard *blackboard,
           guint         *out_id)
{
	LrgLife *life = NULL;

	*out_id = 0;
	if (lrg_blackboard_has_key (blackboard, LRG_LIFE_KEY_LIFE))
	{
		GObject *object = lrg_blackboard_get_object (blackboard, LRG_LIFE_KEY_LIFE);

		life = LRG_IS_LIFE (object) ? LRG_LIFE (object) : NULL;
		*out_id = (guint) MAX (lrg_blackboard_get_int (blackboard, LRG_LIFE_KEY_ID, 0), 0);
	}
	else if (lrg_blackboard_has_key (blackboard, LRG_AI_COMPONENT_OWNER_KEY))
	{
		gpointer      owner = lrg_blackboard_get_pointer (blackboard, LRG_AI_COMPONENT_OWNER_KEY);
		LrgComponent *creature = LRG_IS_ENTITY3D (owner) ? lrg_entity3d_get_component (owner, LRG_TYPE_CREATURE_COMPONENT) : NULL;

		if (creature != NULL)
		{
			life = lrg_creature_component_get_life (LRG_CREATURE_COMPONENT (creature));
			*out_id = lrg_creature_component_get_id (LRG_CREATURE_COMPONENT (creature));
		}
	}
	return life;
}

/* The same, and how it is with them; NULL when there is nobody alive. */
static LrgLife *
find_creature (LrgBlackboard  *blackboard,
               guint          *out_id,
               LrgLifeReading *out)
{
	LrgLife *life = find_life (blackboard, out_id);

	return life != NULL && lrg_life_read (life, *out_id, out) && out->alive ? life : NULL;
}

/* ==========================================================================
 * life_needs
 * ========================================================================== */

struct _LrgBTLifeNeeds
{
	LrgBTNode   parent_instance;
	LrgLifeNeed need;
	gdouble     above;
};

G_DEFINE_FINAL_TYPE (LrgBTLifeNeeds, lrg_bt_life_needs, LRG_TYPE_BT_NODE)

enum
{
	NEEDS_PROP_0,
	NEEDS_PROP_NEED,
	NEEDS_PROP_ABOVE,
	NEEDS_N_PROPS
};

static GParamSpec *needs_props[NEEDS_N_PROPS];

static LrgBTStatus
lrg_bt_life_needs_tick (LrgBTNode     *node,
                        LrgBlackboard *blackboard,
                        gfloat         delta_time)
{
	LrgBTLifeNeeds *self = LRG_BT_LIFE_NEEDS (node);
	LrgLifeReading  now;
	guint           id;

	(void) delta_time;
	if (find_creature (blackboard, &id, &now) == NULL)
		return LRG_BT_STATUS_FAILURE;
	return now.needs[self->need] >= self->above ? LRG_BT_STATUS_SUCCESS : LRG_BT_STATUS_FAILURE;
}

static void
lrg_bt_life_needs_get_property (GObject    *object,
                                guint       prop_id,
                                GValue     *value,
                                GParamSpec *pspec)
{
	LrgBTLifeNeeds *self = LRG_BT_LIFE_NEEDS (object);

	switch (prop_id)
	{
	case NEEDS_PROP_NEED:  g_value_set_enum (value, (gint) self->need); break;
	case NEEDS_PROP_ABOVE: g_value_set_double (value, self->above); break;
	default: G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_bt_life_needs_set_property (GObject      *object,
                                guint         prop_id,
                                const GValue *value,
                                GParamSpec   *pspec)
{
	LrgBTLifeNeeds *self = LRG_BT_LIFE_NEEDS (object);

	switch (prop_id)
	{
	case NEEDS_PROP_NEED:  self->need = (LrgLifeNeed) g_value_get_enum (value); break;
	case NEEDS_PROP_ABOVE: self->above = g_value_get_double (value); break;
	default: G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_bt_life_needs_class_init (LrgBTLifeNeedsClass *klass)
{
	GObjectClass     *object_class = G_OBJECT_CLASS (klass);
	const GParamFlags rw = G_PARAM_READWRITE | G_PARAM_CONSTRUCT | G_PARAM_STATIC_STRINGS;

	object_class->get_property = lrg_bt_life_needs_get_property;
	object_class->set_property = lrg_bt_life_needs_set_property;
	LRG_BT_NODE_CLASS (klass)->tick = lrg_bt_life_needs_tick;

	/**
	 * LrgBTLifeNeeds:need:
	 *
	 * Which need.
	 *
	 * Since: 0.43
	 */
	needs_props[NEEDS_PROP_NEED] = g_param_spec_enum ("need", NULL, "Which need", LRG_TYPE_LIFE_NEED, LRG_LIFE_NEED_FOOD, rw);

	/**
	 * LrgBTLifeNeeds:above:
	 *
	 * How urgent it has to be.
	 *
	 * Since: 0.43
	 */
	needs_props[NEEDS_PROP_ABOVE] = g_param_spec_double ("above", NULL, "How urgent it has to be", 0.0, 1.0, 0.5, rw);
	g_object_class_install_properties (object_class, NEEDS_N_PROPS, needs_props);
}

static void
lrg_bt_life_needs_init (LrgBTLifeNeeds *self)
{
	(void) self;
}

LrgBTLifeNeeds *
lrg_bt_life_needs_new (LrgLifeNeed need,
                       gdouble     above)
{
	g_return_val_if_fail ((guint) need < LRG_LIFE_N_NEEDS && above >= 0.0 && above <= 1.0, NULL);
	return g_object_new (LRG_TYPE_BT_LIFE_NEEDS, "need", need, "above", above, NULL);
}

/* ==========================================================================
 * life_knows
 * ========================================================================== */

struct _LrgBTLifeKnows
{
	LrgBTNode  parent_instance;
	gchar     *kind;
	gdouble    certainty;
};

G_DEFINE_FINAL_TYPE (LrgBTLifeKnows, lrg_bt_life_knows, LRG_TYPE_BT_NODE)

enum
{
	KNOWS_PROP_0,
	KNOWS_PROP_KIND,
	KNOWS_PROP_CERTAINTY,
	KNOWS_N_PROPS
};

static GParamSpec *knows_props[KNOWS_N_PROPS];

static LrgBTStatus
lrg_bt_life_knows_tick (LrgBTNode     *node,
                        LrgBlackboard *blackboard,
                        gfloat         delta_time)
{
	LrgBTLifeKnows *self = LRG_BT_LIFE_KNOWS (node);
	LrgLifePercept  all[16];
	LrgLifeReading  now;
	LrgLife        *life;
	guint           id;
	guint           n;
	guint           i;

	(void) delta_time;
	life = find_creature (blackboard, &id, &now);
	n = life != NULL ? lrg_life_get_percepts (life, id, all, G_N_ELEMENTS (all)) : 0;
	for (i = 0; i < n; i++)
	{
		if (all[i].certainty < self->certainty || (self->kind != NULL && *self->kind != '\0' && strcmp (all[i].kind, self->kind) != 0))
			continue;
		lrg_bt_destruction_set_vector (blackboard, LRG_LIFE_KEY_WHERE, all[i].position);
		lrg_blackboard_set_int (blackboard, LRG_LIFE_KEY_WHO, (gint) all[i].who);
		return LRG_BT_STATUS_SUCCESS;
	}
	return LRG_BT_STATUS_FAILURE;
}

static void
lrg_bt_life_knows_get_property (GObject    *object,
                                guint       prop_id,
                                GValue     *value,
                                GParamSpec *pspec)
{
	LrgBTLifeKnows *self = LRG_BT_LIFE_KNOWS (object);

	switch (prop_id)
	{
	case KNOWS_PROP_KIND:      g_value_set_string (value, self->kind); break;
	case KNOWS_PROP_CERTAINTY: g_value_set_double (value, self->certainty); break;
	default: G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_bt_life_knows_set_property (GObject      *object,
                                guint         prop_id,
                                const GValue *value,
                                GParamSpec   *pspec)
{
	LrgBTLifeKnows *self = LRG_BT_LIFE_KNOWS (object);

	switch (prop_id)
	{
	case KNOWS_PROP_KIND:      (void) g_set_str (&self->kind, g_value_get_string (value)); break;
	case KNOWS_PROP_CERTAINTY: self->certainty = g_value_get_double (value); break;
	default: G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_bt_life_knows_finalize (GObject *object)
{
	g_free (LRG_BT_LIFE_KNOWS (object)->kind);
	G_OBJECT_CLASS (lrg_bt_life_knows_parent_class)->finalize (object);
}

static void
lrg_bt_life_knows_class_init (LrgBTLifeKnowsClass *klass)
{
	GObjectClass     *object_class = G_OBJECT_CLASS (klass);
	const GParamFlags rw = G_PARAM_READWRITE | G_PARAM_CONSTRUCT | G_PARAM_STATIC_STRINGS;

	object_class->get_property = lrg_bt_life_knows_get_property;
	object_class->set_property = lrg_bt_life_knows_set_property;
	object_class->finalize = lrg_bt_life_knows_finalize;
	LRG_BT_NODE_CLASS (klass)->tick = lrg_bt_life_knows_tick;

	/**
	 * LrgBTLifeKnows:kind:
	 *
	 * What it is to know of: a species or a word; empty for anything.
	 *
	 * Since: 0.43
	 */
	knows_props[KNOWS_PROP_KIND] = g_param_spec_string ("kind", NULL, "What it is to know of", NULL, rw);

	/**
	 * LrgBTLifeKnows:certainty:
	 *
	 * How sure it has to be.
	 *
	 * Since: 0.43
	 */
	knows_props[KNOWS_PROP_CERTAINTY] = g_param_spec_double ("certainty", NULL, "How sure it has to be", 0.0, 1.0, 0.25, rw);
	g_object_class_install_properties (object_class, KNOWS_N_PROPS, knows_props);
}

static void
lrg_bt_life_knows_init (LrgBTLifeKnows *self)
{
	(void) self;
}

LrgBTLifeKnows *
lrg_bt_life_knows_new (const gchar *kind,
                       gdouble      certainty)
{
	g_return_val_if_fail (certainty >= 0.0 && certainty <= 1.0, NULL);
	return g_object_new (LRG_TYPE_BT_LIFE_KNOWS, "kind", kind, "certainty", certainty, NULL);
}

/* ==========================================================================
 * life_go
 * ========================================================================== */

struct _LrgBTLifeGo
{
	LrgBTNode parent_instance;
	gchar    *key;
	gdouble   pace;
	gdouble   keep;
	/* whom it sent, until they are let go */
	LrgLife  *life;
	guint     id;
};

G_DEFINE_FINAL_TYPE (LrgBTLifeGo, lrg_bt_life_go, LRG_TYPE_BT_NODE)

enum
{
	GO_PROP_0,
	GO_PROP_KEY,
	GO_PROP_PACE,
	GO_PROP_KEEP,
	GO_N_PROPS
};

static GParamSpec *go_props[GO_N_PROPS];

static void
let_go (LrgBTNode *node)
{
	LrgBTLifeGo *self = LRG_BT_LIFE_GO (node);

	if (self->life != NULL)
		(void) lrg_life_send (self->life, self->id, NULL, 0.0);
	g_clear_object (&self->life);
	self->id = 0;
}

static void
lrg_bt_life_go_reset (LrgBTNode *node)
{
	let_go (node);
	LRG_BT_NODE_CLASS (lrg_bt_life_go_parent_class)->reset (node);
}

static void
lrg_bt_life_go_abort (LrgBTNode *node)
{
	let_go (node);
	LRG_BT_NODE_CLASS (lrg_bt_life_go_parent_class)->abort (node);
}

/* The creature has its orders from the state of its life: here is only whether they are
 * from this node, which lets it go one day. */
static void
lrg_bt_life_go_save_state (LrgBTNode      *node,
                           LrgStateBuffer *buffer)
{
	lrg_state_buffer_write_boolean (buffer, LRG_BT_LIFE_GO (node)->life != NULL);
}

static gboolean
lrg_bt_life_go_load_state (LrgBTNode      *node,
                           LrgBlackboard  *blackboard,
                           LrgStateBuffer *buffer)
{
	LrgBTLifeGo    *self = LRG_BT_LIFE_GO (node);
	const gboolean  sent = lrg_state_buffer_read_boolean (buffer);
	guint           id = 0;
	LrgLife        *life = sent ? find_life (blackboard, &id) : NULL;

	(void) g_set_object (&self->life, life);
	self->id = id;
	return TRUE;
}

static LrgBTStatus
lrg_bt_life_go_tick (LrgBTNode     *node,
                     LrgBlackboard *blackboard,
                     gfloat         delta_time)
{
	LrgBTLifeGo    *self = LRG_BT_LIFE_GO (node);
	LrgLifeReading  now;
	LrgLife        *life;
	gdouble         goal[3];
	gdouble         x;
	gdouble         z;
	gdouble         far;
	guint           id;

	(void) delta_time;
	life = find_creature (blackboard, &id, &now);
	if (life == NULL || !lrg_bt_destruction_get_vector (blackboard, self->key != NULL && *self->key != '\0' ? self->key : LRG_LIFE_KEY_WHERE, goal))
	{
		let_go (node);
		return LRG_BT_STATUS_FAILURE;
	}
	if (self->life != NULL && (self->life != life || self->id != id))
		let_go (node);
	x = now.position[0] - goal[0];
	z = now.position[2] - goal[2];
	far = sqrt (x * x + z * z);
	/* a large one stops earlier; lrg_life_step() goes by the same.  With a distance to keep: anywhere on that circle, and not back when it is nearer */
	if (fabs (far - self->keep) <= 0.6 + 0.5 * lrg_species_get_number (lrg_life_get_species (life, now.species), "length"))
	{
		let_go (node);
		return LRG_BT_STATUS_SUCCESS;
	}
	if (self->keep > 0.0)
	{
		goal[0] += self->keep * (far > 1e-6 ? x / far : 1.0);
		goal[2] += self->keep * (far > 1e-6 ? z / far : 0.0);
	}
	if (!lrg_life_send (life, id, goal, self->pace))
	{
		let_go (node);
		return LRG_BT_STATUS_FAILURE;
	}
	(void) g_set_object (&self->life, life);
	self->id = id;
	return LRG_BT_STATUS_RUNNING;
}

static void
lrg_bt_life_go_get_property (GObject    *object,
                             guint       prop_id,
                             GValue     *value,
                             GParamSpec *pspec)
{
	LrgBTLifeGo *self = LRG_BT_LIFE_GO (object);

	switch (prop_id)
	{
	case GO_PROP_KEY:  g_value_set_string (value, self->key); break;
	case GO_PROP_PACE: g_value_set_double (value, self->pace); break;
	case GO_PROP_KEEP: g_value_set_double (value, self->keep); break;
	default: G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_bt_life_go_set_property (GObject      *object,
                             guint         prop_id,
                             const GValue *value,
                             GParamSpec   *pspec)
{
	LrgBTLifeGo *self = LRG_BT_LIFE_GO (object);

	switch (prop_id)
	{
	case GO_PROP_KEY:  (void) g_set_str (&self->key, g_value_get_string (value)); break;
	case GO_PROP_PACE: self->pace = g_value_get_double (value); break;
	case GO_PROP_KEEP: self->keep = g_value_get_double (value); break;
	default: G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_bt_life_go_finalize (GObject *object)
{
	LrgBTLifeGo *self = LRG_BT_LIFE_GO (object);

	let_go (LRG_BT_NODE (self));
	g_free (self->key);
	G_OBJECT_CLASS (lrg_bt_life_go_parent_class)->finalize (object);
}

static void
lrg_bt_life_go_class_init (LrgBTLifeGoClass *klass)
{
	GObjectClass     *object_class = G_OBJECT_CLASS (klass);
	LrgBTNodeClass   *node_class = LRG_BT_NODE_CLASS (klass);
	const GParamFlags rw = G_PARAM_READWRITE | G_PARAM_CONSTRUCT | G_PARAM_STATIC_STRINGS;

	object_class->get_property = lrg_bt_life_go_get_property;
	object_class->set_property = lrg_bt_life_go_set_property;
	object_class->finalize = lrg_bt_life_go_finalize;
	node_class->tick = lrg_bt_life_go_tick;
	node_class->reset = lrg_bt_life_go_reset;
	node_class->abort = lrg_bt_life_go_abort;
	node_class->save_state = lrg_bt_life_go_save_state;
	node_class->load_state = lrg_bt_life_go_load_state;

	/**
	 * LrgBTLifeGo:key:
	 *
	 * The vector on the blackboard to go to; empty for %LRG_LIFE_KEY_WHERE.
	 *
	 * Since: 0.43
	 */
	go_props[GO_PROP_KEY] = g_param_spec_string ("key", NULL, "The vector to go to", NULL, rw);

	/**
	 * LrgBTLifeGo:pace:
	 *
	 * How fast, m/s; 0 for a walk.
	 *
	 * Since: 0.43
	 */
	go_props[GO_PROP_PACE] = g_param_spec_double ("pace", NULL, "How fast, m/s", 0.0, 1000.0, 0.0, rw);

	/**
	 * LrgBTLifeGo:keep:
	 *
	 * How far from there it stays, m: who is nearer goes back.
	 *
	 * Since: 0.43
	 */
	go_props[GO_PROP_KEEP] = g_param_spec_double ("keep", NULL, "How far from there it stays, m", 0.0, 1e6, 0.0, rw);
	g_object_class_install_properties (object_class, GO_N_PROPS, go_props);
}

static void
lrg_bt_life_go_init (LrgBTLifeGo *self)
{
	(void) self;
}

LrgBTLifeGo *
lrg_bt_life_go_new (const gchar *key,
                    gdouble      pace,
                    gdouble      keep)
{
	g_return_val_if_fail (pace >= 0.0 && pace <= 1000.0 && keep >= 0.0 && keep <= 1e6, NULL);
	return g_object_new (LRG_TYPE_BT_LIFE_GO, "key", key, "pace", pace, "keep", keep, NULL);
}

/* ==========================================================================
 * life_free
 * ========================================================================== */

struct _LrgBTLifeFree
{
	LrgBTNode parent_instance;
};

G_DEFINE_FINAL_TYPE (LrgBTLifeFree, lrg_bt_life_free, LRG_TYPE_BT_NODE)

static LrgBTStatus
lrg_bt_life_free_tick (LrgBTNode     *node,
                       LrgBlackboard *blackboard,
                       gfloat         delta_time)
{
	LrgLifeReading  now;
	LrgLife        *life;
	guint           id;

	(void) node;
	(void) delta_time;
	life = find_creature (blackboard, &id, &now);
	return life != NULL && lrg_life_send (life, id, NULL, 0.0) ? LRG_BT_STATUS_SUCCESS : LRG_BT_STATUS_FAILURE;
}

static void
lrg_bt_life_free_class_init (LrgBTLifeFreeClass *klass)
{
	LRG_BT_NODE_CLASS (klass)->tick = lrg_bt_life_free_tick;
}

static void
lrg_bt_life_free_init (LrgBTLifeFree *self)
{
	(void) self;
}

LrgBTLifeFree *
lrg_bt_life_free_new (void)
{
	return g_object_new (LRG_TYPE_BT_LIFE_FREE, NULL);
}

void
lrg_life_brain_register_node_types (void)
{
	(void) lrg_bt_register_node_type ("life_needs", LRG_TYPE_BT_LIFE_NEEDS);
	(void) lrg_bt_register_node_type ("life_knows", LRG_TYPE_BT_LIFE_KNOWS);
	(void) lrg_bt_register_node_type ("life_go", LRG_TYPE_BT_LIFE_GO);
	(void) lrg_bt_register_node_type ("life_free", LRG_TYPE_BT_LIFE_FREE);
}
