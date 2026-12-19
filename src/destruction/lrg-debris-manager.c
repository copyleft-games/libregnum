/* lrg-debris-manager.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgDebrisManager: ageing, settling, fading, culling and budgeting of
 * loose destruction pieces; deterministic and rollback-safe
 * (LrgSimStateful).
 */

#include "config.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "lrg-debris-manager.h"
#include "../replay/lrg-sim-stateful.h"
#include "../replay/lrg-state-buffer.h"
#include "../physics/lrg-dynamics-private.h"

/* one managed piece; the array is kept sorted by id (ids only grow) */
typedef struct
{
	guint    id;
	guint    body;
	gdouble  volume;
	gdouble  lifetime;
	gdouble  age;
	gdouble  sleep_time;
	gboolean settled;
	gchar   *owner;
	guint    tag;
} Piece;

struct _LrgDebrisManager
{
	GObject           parent_instance;

	LrgDynamicsWorld *dynamics;
	GArray           *pieces;        /* Piece, ascending id */
	guint             next_id;
	guint             max_pieces;
	gdouble           fade_time;
	gdouble           freeze_delay;
	gdouble           cull_distance;
	/* owner blocks carry the order among all owners (block version 3) */
	gboolean          cross_owner_order;
	/* owners whose pieces came from a block with ids (version 2 or 3):
	 * their ids are a sender's. A set of names, only looked up, never
	 * iterated. Not part of the LrgSimStateful state: it says where this
	 * manager's pieces come from, not what they are */
	GHashTable       *followed;
};

static void lrg_debris_manager_sim_stateful_init (LrgSimStatefulInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgDebrisManager, lrg_debris_manager, G_TYPE_OBJECT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_SIM_STATEFUL,
                                                      lrg_debris_manager_sim_stateful_init))

enum
{
	PROP_0,
	PROP_DYNAMICS,
	PROP_MAX_PIECES,
	PROP_FADE_TIME,
	PROP_FREEZE_DELAY,
	PROP_CULL_DISTANCE,
	PROP_CROSS_OWNER_ORDER,
	N_PROPS
};

static GParamSpec *properties[N_PROPS];

enum
{
	SIGNAL_PIECE_REMOVED,
	SIGNAL_PIECE_SETTLED,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

/* sanity cap on what a state load may claim */
#define MAX_LOADED_PIECES (1u << 20)

static void
piece_clear (gpointer data)
{
	Piece *p = data;

	g_clear_pointer (&p->owner, g_free);
}

/* find_index:
 * Binary search for @id; G_MAXUINT when absent. */
static guint
find_index (LrgDebrisManager *self,
            guint             id)
{
	guint lo = 0;
	guint hi = self->pieces->len;

	while (lo < hi)
	{
		guint  mid = lo + (hi - lo) / 2;
		Piece *p = &g_array_index (self->pieces, Piece, mid);

		if (p->id == id)
			return mid;
		if (p->id < id)
			lo = mid + 1;
		else
			hi = mid;
	}
	return G_MAXUINT;
}

/* piece_at:
 * The piece with @id, or NULL. */
static Piece *
piece_at (LrgDebrisManager *self,
          guint             id)
{
	guint i = find_index (self, id);

	return i == G_MAXUINT ? NULL : &g_array_index (self->pieces, Piece, i);
}

/* remove_index:
 * Emits piece-removed, optionally removes the body, drops the entry. */
static void
remove_index (LrgDebrisManager *self,
              guint             index,
              gboolean          remove_body)
{
	Piece *p = &g_array_index (self->pieces, Piece, index);
	guint  id = p->id;
	guint  body = p->body;

	/* listeners drop their render data while the body still exists */
	g_signal_emit (self, signals[SIGNAL_PIECE_REMOVED], 0, id, body);

	/* the handler may have removed pieces itself: find ours again */
	index = find_index (self, id);
	if (index == G_MAXUINT)
		return;
	if (remove_body && self->dynamics != NULL)
		lrg_dynamics_world_remove_body (self->dynamics, body, NULL);
	g_array_remove_index (self->pieces, index);
}

/* ==========================================================================
 * GObject
 * ========================================================================== */

static void
lrg_debris_manager_dispose (GObject *object)
{
	LrgDebrisManager *self = LRG_DEBRIS_MANAGER (object);

	g_clear_object (&self->dynamics);
	G_OBJECT_CLASS (lrg_debris_manager_parent_class)->dispose (object);
}

static void
lrg_debris_manager_finalize (GObject *object)
{
	LrgDebrisManager *self = LRG_DEBRIS_MANAGER (object);

	g_clear_pointer (&self->pieces, g_array_unref);
	g_clear_pointer (&self->followed, g_hash_table_unref);
	G_OBJECT_CLASS (lrg_debris_manager_parent_class)->finalize (object);
}

static void
lrg_debris_manager_get_property (GObject    *object,
                                 guint       prop_id,
                                 GValue     *value,
                                 GParamSpec *pspec)
{
	LrgDebrisManager *self = LRG_DEBRIS_MANAGER (object);

	switch (prop_id)
	{
	case PROP_DYNAMICS:      g_value_set_object (value, self->dynamics); break;
	case PROP_MAX_PIECES:    g_value_set_uint (value, self->max_pieces); break;
	case PROP_FADE_TIME:     g_value_set_double (value, self->fade_time); break;
	case PROP_FREEZE_DELAY:  g_value_set_double (value, self->freeze_delay); break;
	case PROP_CULL_DISTANCE: g_value_set_double (value, self->cull_distance); break;
	case PROP_CROSS_OWNER_ORDER: g_value_set_boolean (value, self->cross_owner_order); break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_debris_manager_set_property (GObject      *object,
                                 guint         prop_id,
                                 const GValue *value,
                                 GParamSpec   *pspec)
{
	LrgDebrisManager *self = LRG_DEBRIS_MANAGER (object);

	switch (prop_id)
	{
	case PROP_DYNAMICS:      lrg_debris_manager_set_dynamics (self, g_value_get_object (value)); break;
	case PROP_MAX_PIECES:    self->max_pieces = g_value_get_uint (value); break;
	case PROP_FADE_TIME:     self->fade_time = g_value_get_double (value); break;
	case PROP_FREEZE_DELAY:  self->freeze_delay = g_value_get_double (value); break;
	case PROP_CULL_DISTANCE: self->cull_distance = g_value_get_double (value); break;
	case PROP_CROSS_OWNER_ORDER: self->cross_owner_order = g_value_get_boolean (value); break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_debris_manager_class_init (LrgDebrisManagerClass *klass)
{
	GObjectClass *object_class = G_OBJECT_CLASS (klass);

	object_class->dispose = lrg_debris_manager_dispose;
	object_class->finalize = lrg_debris_manager_finalize;
	object_class->get_property = lrg_debris_manager_get_property;
	object_class->set_property = lrg_debris_manager_set_property;

	/**
	 * LrgDebrisManager:dynamics:
	 *
	 * The dynamics world the pieces' bodies live in.
	 *
	 * Since: 0.16
	 */
	properties[PROP_DYNAMICS] =
		g_param_spec_object ("dynamics", "Dynamics", "Dynamics world",
		                     LRG_TYPE_DYNAMICS_WORLD,
		                     G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

	/**
	 * LrgDebrisManager:max-pieces:
	 *
	 * The budget: past it the oldest pieces are removed (0 = no limit).
	 *
	 * Since: 0.16
	 */
	properties[PROP_MAX_PIECES] =
		g_param_spec_uint ("max-pieces", "Max pieces", "Piece budget", 0, G_MAXUINT, 256,
		                   G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

	/**
	 * LrgDebrisManager:fade-time:
	 *
	 * Seconds a piece takes to fade out after its lifetime.
	 *
	 * Since: 0.16
	 */
	properties[PROP_FADE_TIME] =
		g_param_spec_double ("fade-time", "Fade time", "s", 0.0, 3600.0, 1.0,
		                     G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

	/**
	 * LrgDebrisManager:freeze-delay:
	 *
	 * Seconds a piece must sleep before it is frozen in place (0 =
	 * never freeze).
	 *
	 * Since: 0.16
	 */
	properties[PROP_FREEZE_DELAY] =
		g_param_spec_double ("freeze-delay", "Freeze delay", "s", 0.0, 3600.0, 2.0,
		                     G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

	/**
	 * LrgDebrisManager:cull-distance:
	 *
	 * Pieces farther than this from the viewer are removed (0 = off).
	 *
	 * Since: 0.16
	 */
	properties[PROP_CULL_DISTANCE] =
		g_param_spec_double ("cull-distance", "Cull distance", "m", 0.0, G_MAXDOUBLE, 0.0,
		                     G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

	/**
	 * LrgDebrisManager:cross-owner-order:
	 *
	 * Whether lrg_debris_manager_save_owner() also writes where the
	 * pieces of every OTHER owner stand (block version 3): their ids and
	 * the dynamics world's order of their bodies. Set it on the side
	 * whose snapshots are sent out (a server) when receivers load the
	 * snapshots of different owners at different ticks and step in
	 * between; lrg_debris_manager_load_owner() then also puts the pieces
	 * of owners it loaded earlier where the sender has them now. Off
	 * (the default) the block is version 2, byte for byte what 0.24.1
	 * wrote, which is all a receiver needs that loads every owner's
	 * snapshot of one tick. A receiver needs no setting: it loads what
	 * it is given. Releases before 0.24.2 refuse a version 3 block.
	 *
	 * Since: 0.24
	 */
	properties[PROP_CROSS_OWNER_ORDER] =
		g_param_spec_boolean ("cross-owner-order", "Cross-owner order",
		                      "Owner blocks carry the order among all owners", FALSE,
		                      G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

	g_object_class_install_properties (object_class, N_PROPS, properties);

	/**
	 * LrgDebrisManager::piece-removed:
	 * @self: the manager
	 * @piece_id: the piece
	 * @body_id: its body (still in the dynamics world during the
	 *   emission)
	 *
	 * A piece is about to be removed (faded, culled, over budget,
	 * restored or removed by a call). Drop its render data here.
	 *
	 * Since: 0.16
	 */
	signals[SIGNAL_PIECE_REMOVED] =
		g_signal_new ("piece-removed", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST,
		              0, NULL, NULL, NULL, G_TYPE_NONE, 2, G_TYPE_UINT, G_TYPE_UINT);

	/**
	 * LrgDebrisManager::piece-settled:
	 * @self: the manager
	 * @piece_id: the piece
	 * @body_id: its body, now frozen
	 *
	 * A piece came to rest and was frozen: owners may bake it into static
	 * geometry.
	 *
	 * Since: 0.16
	 */
	signals[SIGNAL_PIECE_SETTLED] =
		g_signal_new ("piece-settled", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST,
		              0, NULL, NULL, NULL, G_TYPE_NONE, 2, G_TYPE_UINT, G_TYPE_UINT);
}

static void
lrg_debris_manager_init (LrgDebrisManager *self)
{
	self->pieces = g_array_new (FALSE, FALSE, sizeof (Piece));
	g_array_set_clear_func (self->pieces, piece_clear);
	self->next_id = 1;
	self->max_pieces = 256;
	self->fade_time = 1.0;
	self->freeze_delay = 2.0;
	self->cull_distance = 0.0;
	self->followed = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, NULL);
}

/* ==========================================================================
 * Public API
 * ========================================================================== */

LrgDebrisManager *
lrg_debris_manager_new (void)
{
	return g_object_new (LRG_TYPE_DEBRIS_MANAGER, NULL);
}

void
lrg_debris_manager_set_dynamics (LrgDebrisManager *self,
                                 LrgDynamicsWorld *dynamics)
{
	g_return_if_fail (LRG_IS_DEBRIS_MANAGER (self));
	g_return_if_fail (dynamics == NULL || LRG_IS_DYNAMICS_WORLD (dynamics));

	if (g_set_object (&self->dynamics, dynamics))
		g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_DYNAMICS]);
}

LrgDynamicsWorld *
lrg_debris_manager_get_dynamics (LrgDebrisManager *self)
{
	g_return_val_if_fail (LRG_IS_DEBRIS_MANAGER (self), NULL);
	return self->dynamics;
}

guint
lrg_debris_manager_add_piece (LrgDebrisManager *self,
                              guint             body_id,
                              gdouble           volume,
                              gdouble           lifetime,
                              const gchar      *owner_id,
                              guint             tag)
{
	Piece p;

	g_return_val_if_fail (LRG_IS_DEBRIS_MANAGER (self), 0);
	g_return_val_if_fail (owner_id != NULL, 0);
	g_return_val_if_fail (self->next_id < G_MAXUINT, 0);

	memset (&p, 0, sizeof (p));
	p.id = self->next_id++;
	p.body = body_id;
	p.volume = isfinite (volume) && volume > 0.0 ? volume : 0.0;
	p.lifetime = isfinite (lifetime) && lifetime > 0.0 ? lifetime : 0.0;
	p.owner = g_strdup (owner_id);
	p.tag = tag;
	g_array_append_val (self->pieces, p);
	return p.id;
}

gboolean
lrg_debris_manager_remove_piece (LrgDebrisManager *self,
                                 guint             piece_id,
                                 gboolean          remove_body)
{
	guint i;

	g_return_val_if_fail (LRG_IS_DEBRIS_MANAGER (self), FALSE);

	i = find_index (self, piece_id);
	if (i == G_MAXUINT)
		return FALSE;
	remove_index (self, i, remove_body);
	return TRUE;
}

guint
lrg_debris_manager_remove_owner (LrgDebrisManager *self,
                                 const gchar      *owner_id)
{
	g_autoptr(GArray) ids = NULL;
	guint removed = 0;
	guint i;

	g_return_val_if_fail (LRG_IS_DEBRIS_MANAGER (self), 0);
	g_return_val_if_fail (owner_id != NULL, 0);

	/* collect first: signal handlers may change the array */
	ids = g_array_new (FALSE, FALSE, sizeof (guint));
	for (i = 0; i < self->pieces->len; i++)
	{
		Piece *p = &g_array_index (self->pieces, Piece, i);

		if (g_strcmp0 (p->owner, owner_id) == 0)
			g_array_append_val (ids, p->id);
	}
	for (i = 0; i < ids->len; i++)
	{
		if (lrg_debris_manager_remove_piece (self, g_array_index (ids, guint, i), TRUE))
			removed++;
	}
	return removed;
}

void
lrg_debris_manager_clear (LrgDebrisManager *self)
{
	g_return_if_fail (LRG_IS_DEBRIS_MANAGER (self));

	/* from the newest, so every removal is a cheap tail removal */
	while (self->pieces->len > 0)
		remove_index (self, self->pieces->len - 1, TRUE);
	/* nothing is anybody's any more */
	g_hash_table_remove_all (self->followed);
}

/* body_alive:
 * TRUE when @body is still simulated by the dynamics world. */
static gboolean
body_alive (LrgDebrisManager *self,
            guint             body)
{
	gboolean active = FALSE;

	if (self->dynamics == NULL)
		return TRUE;
	if (!lrg_dynamics_world_body_is_active (self->dynamics, body, &active, NULL))
		return FALSE;
	return active;
}

void
lrg_debris_manager_update (LrgDebrisManager *self,
                           gdouble           dt,
                           const gdouble    *viewer)
{
	g_autoptr(GArray) doomed = NULL;
	g_autoptr(GArray) settled = NULL;
	guint i;

	g_return_if_fail (LRG_IS_DEBRIS_MANAGER (self));

	if (!isfinite (dt) || dt < 0.0)
		dt = 0.0;
	doomed = g_array_new (FALSE, FALSE, sizeof (guint));
	settled = g_array_new (FALSE, FALSE, sizeof (guint));

	/* pass 1: age, settle, decide removals (in id order) */
	for (i = 0; i < self->pieces->len; i++)
	{
		Piece *p = &g_array_index (self->pieces, Piece, i);

		p->age += dt;

		/* a body that left the world (evicted, removed elsewhere) */
		if (!body_alive (self, p->body))
		{
			g_array_append_val (doomed, p->id);
			continue;
		}

		/* past lifetime and fade */
		if (p->lifetime > 0.0 && p->age >= p->lifetime + self->fade_time)
		{
			g_array_append_val (doomed, p->id);
			continue;
		}

		if (self->dynamics != NULL)
		{
			gboolean sleeping = FALSE;

			/* beyond the cull distance from the viewer */
			if (viewer != NULL && self->cull_distance > 0.0)
			{
				gfloat pos[3];

				if (lrg_dynamics_world_get_position (self->dynamics, p->body, pos, NULL))
				{
					gdouble dx = (gdouble) pos[0] - viewer[0];
					gdouble dy = (gdouble) pos[1] - viewer[1];
					gdouble dz = (gdouble) pos[2] - viewer[2];

					if (dx * dx + dy * dy + dz * dz > self->cull_distance * self->cull_distance)
					{
						g_array_append_val (doomed, p->id);
						continue;
					}
				}
			}

			/* freeze pieces that slept long enough */
			if (!p->settled && self->freeze_delay > 0.0 &&
			    lrg_dynamics_world_get_sleeping (self->dynamics, p->body, &sleeping, NULL))
			{
				p->sleep_time = sleeping ? p->sleep_time + dt : 0.0;
				if (p->sleep_time >= self->freeze_delay)
				{
					lrg_dynamics_world_set_frozen (self->dynamics, p->body, TRUE, NULL);
					p->settled = TRUE;
					g_array_append_val (settled, p->id);
				}
			}
		}
	}

	/* settle signals after the scan: handlers may change the array */
	for (i = 0; i < settled->len; i++)
	{
		Piece *p = piece_at (self, g_array_index (settled, guint, i));

		if (p != NULL)
			g_signal_emit (self, signals[SIGNAL_PIECE_SETTLED], 0, p->id, p->body);
	}

	/* pass 2: removals */
	for (i = 0; i < doomed->len; i++)
		lrg_debris_manager_remove_piece (self, g_array_index (doomed, guint, i), TRUE);

	/* pass 3: the budget, oldest first */
	while (self->max_pieces > 0 && self->pieces->len > self->max_pieces)
		remove_index (self, 0, TRUE);
}

guint
lrg_debris_manager_get_piece_count (LrgDebrisManager *self)
{
	g_return_val_if_fail (LRG_IS_DEBRIS_MANAGER (self), 0);
	return self->pieces->len;
}

GArray *
lrg_debris_manager_get_piece_ids (LrgDebrisManager *self)
{
	GArray *ids;
	guint   i;

	g_return_val_if_fail (LRG_IS_DEBRIS_MANAGER (self), NULL);

	ids = g_array_sized_new (FALSE, FALSE, sizeof (guint), self->pieces->len);
	for (i = 0; i < self->pieces->len; i++)
		g_array_append_val (ids, g_array_index (self->pieces, Piece, i).id);
	return ids;
}

gboolean
lrg_debris_manager_has_piece (LrgDebrisManager *self,
                              guint             piece_id)
{
	g_return_val_if_fail (LRG_IS_DEBRIS_MANAGER (self), FALSE);
	return find_index (self, piece_id) != G_MAXUINT;
}

guint
lrg_debris_manager_find_piece (LrgDebrisManager *self,
                               const gchar      *owner_id,
                               guint             tag)
{
	guint i;

	g_return_val_if_fail (LRG_IS_DEBRIS_MANAGER (self), 0);
	g_return_val_if_fail (owner_id != NULL, 0);

	for (i = 0; i < self->pieces->len; i++)
	{
		Piece *p = &g_array_index (self->pieces, Piece, i);

		if (p->tag == tag && g_strcmp0 (p->owner, owner_id) == 0)
			return p->id;
	}
	return 0;
}

gboolean
lrg_debris_manager_rebind_piece (LrgDebrisManager *self,
                                 guint             piece_id,
                                 guint             body_id)
{
	Piece *p;

	g_return_val_if_fail (LRG_IS_DEBRIS_MANAGER (self), FALSE);
	p = piece_at (self, piece_id);
	if (p == NULL)
		return FALSE;
	p->body = body_id;
	return TRUE;
}

guint
lrg_debris_manager_get_piece_body (LrgDebrisManager *self,
                                   guint             piece_id)
{
	Piece *p;

	g_return_val_if_fail (LRG_IS_DEBRIS_MANAGER (self), G_MAXUINT);
	p = piece_at (self, piece_id);
	return p != NULL ? p->body : G_MAXUINT;
}

const gchar *
lrg_debris_manager_get_piece_owner (LrgDebrisManager *self,
                                    guint             piece_id)
{
	Piece *p;

	g_return_val_if_fail (LRG_IS_DEBRIS_MANAGER (self), NULL);
	p = piece_at (self, piece_id);
	return p != NULL ? p->owner : NULL;
}

guint
lrg_debris_manager_get_piece_tag (LrgDebrisManager *self,
                                  guint             piece_id)
{
	Piece *p;

	g_return_val_if_fail (LRG_IS_DEBRIS_MANAGER (self), G_MAXUINT);
	p = piece_at (self, piece_id);
	return p != NULL ? p->tag : G_MAXUINT;
}

gdouble
lrg_debris_manager_get_piece_volume (LrgDebrisManager *self,
                                     guint             piece_id)
{
	Piece *p;

	g_return_val_if_fail (LRG_IS_DEBRIS_MANAGER (self), 0.0);
	p = piece_at (self, piece_id);
	return p != NULL ? p->volume : 0.0;
}

gdouble
lrg_debris_manager_get_piece_age (LrgDebrisManager *self,
                                  guint             piece_id)
{
	Piece *p;

	g_return_val_if_fail (LRG_IS_DEBRIS_MANAGER (self), -1.0);
	p = piece_at (self, piece_id);
	return p != NULL ? p->age : -1.0;
}

gdouble
lrg_debris_manager_get_piece_fade (LrgDebrisManager *self,
                                   guint             piece_id)
{
	Piece  *p;
	gdouble past;

	g_return_val_if_fail (LRG_IS_DEBRIS_MANAGER (self), 0.0);
	p = piece_at (self, piece_id);
	if (p == NULL)
		return 0.0;
	if (p->lifetime <= 0.0 || p->age <= p->lifetime)
		return 1.0;
	if (self->fade_time <= 0.0)
		return 0.0;
	past = (p->age - p->lifetime) / self->fade_time;
	return CLAMP (1.0 - past, 0.0, 1.0);
}

gboolean
lrg_debris_manager_is_piece_settled (LrgDebrisManager *self,
                                     guint             piece_id)
{
	Piece *p;

	g_return_val_if_fail (LRG_IS_DEBRIS_MANAGER (self), FALSE);
	p = piece_at (self, piece_id);
	return p != NULL && p->settled;
}

gdouble
lrg_debris_manager_get_total_volume (LrgDebrisManager *self)
{
	gdouble total = 0.0;
	guint   i;

	g_return_val_if_fail (LRG_IS_DEBRIS_MANAGER (self), 0.0);

	for (i = 0; i < self->pieces->len; i++)
		total += g_array_index (self->pieces, Piece, i).volume;
	return total;
}

/* ==========================================================================
 * Per-owner records (0.17): what a destructible's snapshot carries so a
 * late joiner's pieces age, settle and fade with the server's. Separate
 * from the LrgSimStateful state below, whose layout it does not touch.
 * ========================================================================== */

#define OWNER_MAGIC           (0x4f44524cu)   /* "LRDO", little-endian */
#define OWNER_VERSION_PLAIN   (1u)            /* 0.18.0 .. 0.24.0: no ids */
#define OWNER_VERSION_IDS     (2u)            /* 0.24.1: ids and the id counter */
#define OWNER_VERSION_ORDER   (3u)            /* 0.24.2, cross-owner-order: the other owners too */
#define OWNER_HEADER_BYTES    (12u)           /* magic, version, count */
#define OWNER_COUNTER_BYTES   (4u)            /* version 2: the next id */
#define OWNER_RECORD_BYTES    (37u)           /* tag, 4 doubles, settled */
#define OWNER_ID_BYTES        (4u)            /* version 2: the piece id, per record */
#define OWNER_TAIL_BYTES      (8u)            /* FNV-1a 64 */
#define OWNER_OTHER_BYTES     (42u)           /* version 3: another owner's piece: a version 2 record and a flag */
#define OWNER_BODY_BYTES      (58u)           /* version 3: a listed piece's body: 13 floats and its rest */
#define OWNER_OTHER_MIN_BYTES (4u + 4u + OWNER_OTHER_BYTES + 4u)   /* name length, count, a piece, contacts length */

G_STATIC_ASSERT (LRG_DEBRIS_OWNER_STATE_VERSION == 2);

/* one validated record of an owner block */
typedef struct
{
	guint    id;          /* version 2 and 3; 0 in a version 1 block */
	guint    tag;
	gdouble  volume;
	gdouble  lifetime;
	gdouble  age;
	gdouble  sleep_time;
	gboolean settled;
} OwnerRecord;

/* a piece of ANOTHER owner, as a version 3 block names it */
typedef struct
{
	OwnerRecord record;   /* as the sender's manager holds it, id included */
	gboolean    listed;   /* the sender's dynamics world holds its body: the rest is set */
	gfloat      pose[13]; /* centre of mass and orientation as stored, linear and angular velocity */
	guint       quiet;    /* the body's rest: quiet substeps, asleep, frozen */
	gboolean    sleeping;
	gboolean    frozen;
} OtherPiece;

/* another owner in a version 3 block */
typedef struct
{
	gchar  *name;
	GArray *pieces;       /* OtherPiece, ascending id */
	guint   n_listed;
	GBytes *contacts;     /* lrg_dyn_save_contact_state() of the listed pieces' bodies */
} OtherOwner;

/* a piece's id before a load changed or dropped it, and its body: what
 * piece-removed is emitted with once the load is complete */
typedef struct
{
	guint id;
	guint body;
} OwnerNotice;

static void
other_owner_free (gpointer data)
{
	OtherOwner *o = data;

	g_free (o->name);
	g_clear_pointer (&o->pieces, g_array_unref);
	g_clear_pointer (&o->contacts, g_bytes_unref);
	g_free (o);
}

/* owner_fnv1a:
 * 64-bit FNV-1a: detects truncation and damage, not forgery. */
static guint64
owner_fnv1a (const guint8 *data,
             gsize         size)
{
	guint64 h = G_GUINT64_CONSTANT (0xcbf29ce484222325);
	gsize   i;

	for (i = 0; i < size; i++)
	{
		h ^= data[i];
		h *= G_GUINT64_CONSTANT (0x100000001b3);
	}
	return h;
}

static gint
compare_guint (gconstpointer a,
               gconstpointer b)
{
	guint x = *(const guint *) a;
	guint y = *(const guint *) b;

	return x < y ? -1 : (x > y ? 1 : 0);
}

/* compare_piece_ids:
 * Array order of two pieces: ascending id. */
static gint
compare_piece_ids (gconstpointer a,
                   gconstpointer b)
{
	const Piece *x = a;
	const Piece *y = b;

	return x->id < y->id ? -1 : (x->id > y->id ? 1 : 0);
}

/* has_twice:
 * Sorts @values and says whether one is there twice. */
static gboolean
has_twice (guint *values,
           guint  n)
{
	guint i;

	/* fewer than two: nothing to sort (and no array to hand to qsort()) */
	if (n < 2)
		return FALSE;
	qsort (values, n, sizeof (guint), compare_guint);
	for (i = 1; i < n; i++)
		if (values[i] == values[i - 1])
			return TRUE;
	return FALSE;
}

/* owner_read_record:
 * One piece record: the id (versions 2 and 3; @with_id), tag, volume,
 * lifetime, age, sleep time and settled flag. FALSE for values that
 * add_piece() and update() cannot produce: an id of 0, times or a volume
 * that are not finite or negative, a flag that is not 0 or 1. */
static gboolean
owner_read_record (LrgStateBuffer *buffer,
                   gboolean        with_id,
                   OwnerRecord    *r)
{
	guint8 settled;

	r->id = with_id ? lrg_state_buffer_read_uint32 (buffer) : 0;
	r->tag = lrg_state_buffer_read_uint32 (buffer);
	r->volume = lrg_state_buffer_read_double (buffer);
	r->lifetime = lrg_state_buffer_read_double (buffer);
	r->age = lrg_state_buffer_read_double (buffer);
	r->sleep_time = lrg_state_buffer_read_double (buffer);
	settled = lrg_state_buffer_read_uint8 (buffer);
	r->settled = settled != 0;
	return (!with_id || r->id != 0) && isfinite (r->volume) && r->volume >= 0.0 && isfinite (r->lifetime) &&
	       r->lifetime >= 0.0 && isfinite (r->age) && r->age >= 0.0 && isfinite (r->sleep_time) &&
	       r->sleep_time >= 0.0 && settled <= 1;
}

/* owner_write_record:
 * The same record, written. */
static void
owner_write_record (LrgStateBuffer *buffer,
                    const Piece    *p)
{
	lrg_state_buffer_write_uint32 (buffer, p->id);
	lrg_state_buffer_write_uint32 (buffer, p->tag);
	lrg_state_buffer_write_double (buffer, p->volume);
	lrg_state_buffer_write_double (buffer, p->lifetime);
	lrg_state_buffer_write_double (buffer, p->age);
	lrg_state_buffer_write_double (buffer, p->sleep_time);
	lrg_state_buffer_write_uint8 (buffer, p->settled ? 1 : 0);
}

/* owner_parse_others:
 * The part of a version 3 block after the records: the pieces of every
 * other owner. @ids holds the record ids already (every id of a block
 * names one piece). FALSE for anything a sender cannot have written. */
static gboolean
owner_parse_others (LrgStateBuffer *buffer,
                    guint32         next_id,
                    GArray         *ids,
                    GPtrArray      *others)
{
	g_autoptr(GHashTable) names = g_hash_table_new (g_str_hash, g_str_equal);
	g_autoptr(GArray)     tags = g_array_new (FALSE, FALSE, sizeof (guint));
	guint32               n_owners;
	guint                 total = 0;
	guint                 k;
	guint                 i;

	n_owners = lrg_state_buffer_read_uint32 (buffer);
	/* the bytes left bound the count before anything is allocated for it */
	if (!lrg_state_buffer_check (buffer, NULL) ||
	    lrg_state_buffer_get_remaining (buffer) / OWNER_OTHER_MIN_BYTES < n_owners)
		return FALSE;
	for (k = 0; k < n_owners; k++)
	{
		OtherOwner *o = g_new0 (OtherOwner, 1);
		guint32     n;

		o->pieces = g_array_new (FALSE, FALSE, sizeof (OtherPiece));
		g_ptr_array_add (others, o);
		/* a name, once (the names stay alive in @others) */
		o->name = lrg_state_buffer_read_string (buffer);
		if (o->name == NULL || !g_hash_table_add (names, o->name))
			return FALSE;
		/* an owner is named for its pieces: at least one, no more than
		 * the bytes hold or a manager may load */
		n = lrg_state_buffer_read_uint32 (buffer);
		if (!lrg_state_buffer_check (buffer, NULL) || n == 0 || n > MAX_LOADED_PIECES - total ||
		    lrg_state_buffer_get_remaining (buffer) / OWNER_OTHER_BYTES < n)
			return FALSE;
		total += n;
		g_array_set_size (tags, 0);
		for (i = 0; i < n; i++)
		{
			OtherPiece piece;
			guint8     listed;

			memset (&piece, 0, sizeof (piece));
			/* ids as a manager holds them: from 1, below its counter,
			 * ascending within the owner; the rest as in a record of the
			 * owner's own block */
			if (!owner_read_record (buffer, TRUE, &piece.record) || piece.record.id >= next_id ||
			    (i > 0 && piece.record.id <= g_array_index (o->pieces, OtherPiece, i - 1).record.id))
				return FALSE;
			listed = lrg_state_buffer_read_uint8 (buffer);
			if (listed > 1)
				return FALSE;
			piece.listed = listed != 0;
			if (piece.listed)
				o->n_listed++;
			g_array_append_val (o->pieces, piece);
			g_array_append_val (ids, piece.record.id);
			g_array_append_val (tags, piece.record.tag);
		}
		/* find_piece() looks pieces up by (owner, tag) */
		if (has_twice ((guint *) (gpointer) tags->data, tags->len))
			return FALSE;
		/* the listed pieces' bodies, in the same order: finite, and the
		 * orientation a rotation up to rounding (NaN fails both tests) */
		if (lrg_state_buffer_get_remaining (buffer) / OWNER_BODY_BYTES < o->n_listed)
			return FALSE;
		for (i = 0; i < n; i++)
		{
			OtherPiece *piece = &g_array_index (o->pieces, OtherPiece, i);
			gdouble     length2 = 0.0;
			guint8      sleeping;
			guint8      frozen;
			guint       f;

			if (!piece->listed)
				continue;
			for (f = 0; f < 13; f++)
			{
				piece->pose[f] = lrg_state_buffer_read_float (buffer);
				if (!isfinite (piece->pose[f]))
					return FALSE;
			}
			for (f = 3; f < 7; f++)
				length2 += (gdouble) piece->pose[f] * piece->pose[f];
			piece->quiet = lrg_state_buffer_read_uint32 (buffer);
			sleeping = lrg_state_buffer_read_uint8 (buffer);
			frozen = lrg_state_buffer_read_uint8 (buffer);
			if (!(length2 > 0.9995 && length2 < 1.0005) || sleeping > 1 || frozen > 1)
				return FALSE;
			piece->sleeping = sleeping != 0;
			piece->frozen = frozen != 0;
		}
		/* the dynamics world's own bytes for those bodies, checked by it
		 * now (for that many bodies); none listed, none written */
		o->contacts = lrg_state_buffer_read_data (buffer);
		if (o->contacts == NULL || !lrg_state_buffer_check (buffer, NULL))
			return FALSE;
		if (o->n_listed == 0)
		{
			if (g_bytes_get_size (o->contacts) != 0)
				return FALSE;
		}
		else
		{
			gsize         size = 0;
			const guint8 *data = g_bytes_get_data (o->contacts, &size);

			if (data == NULL || size == 0 || !lrg_dyn_check_contact_state (data, size, o->n_listed))
				return FALSE;
		}
	}
	/* an id names one piece of the manager, whoever owns it */
	return !has_twice ((guint *) (gpointer) ids->data, ids->len);
}

/* owner_parse:
 * Reads and validates a whole owner block of any version. Returns the
 * records (in the block's order, oldest first) or NULL with an error;
 * nothing else is touched. @version_out gets the block's version,
 * @next_id_out the sender's id counter (0 for a version 1 block, which
 * has none) and @others_out the other owners of a version 3 block
 * (OtherOwner; NULL for versions 1 and 2). */
static GArray *
owner_parse (GBytes     *bytes,
             guint      *version_out,
             guint      *next_id_out,
             GPtrArray **others_out,
             GError    **error)
{
	g_autoptr(LrgStateBuffer) buffer = NULL;
	g_autoptr(GArray)         records = NULL;
	g_autoptr(GPtrArray)      others = NULL;
	g_autofree guint         *tags = NULL;
	const guint8             *data;
	gsize                     size = 0;
	gsize                     header;
	gsize                     record;
	guint32                   magic;
	guint32                   version;
	guint32                   n;
	guint32                   next_id = 0;
	guint64                   sum;
	guint                     i;

	data = bytes != NULL ? g_bytes_get_data (bytes, &size) : NULL;
	if (data == NULL || size < OWNER_HEADER_BYTES + OWNER_TAIL_BYTES)
		goto corrupt;
	buffer = lrg_state_buffer_new_from_bytes (bytes);
	magic = lrg_state_buffer_read_uint32 (buffer);
	version = lrg_state_buffer_read_uint32 (buffer);
	n = lrg_state_buffer_read_uint32 (buffer);
	if (magic != OWNER_MAGIC ||
	    (version != OWNER_VERSION_PLAIN && version != OWNER_VERSION_IDS && version != OWNER_VERSION_ORDER) ||
	    n > MAX_LOADED_PIECES)
		goto corrupt;
	/* version 2 has the id counter after the count and an id in front of
	 * every record; the rest is version 1's, field for field. Version 3
	 * is version 2 with the other owners between the records and the
	 * checksum */
	header = OWNER_HEADER_BYTES + (version != OWNER_VERSION_PLAIN ? OWNER_COUNTER_BYTES : 0u);
	record = OWNER_RECORD_BYTES + (version != OWNER_VERSION_PLAIN ? OWNER_ID_BYTES : 0u);
	/* the count decides the length (versions 1 and 2: exactly; version
	 * 3: at least, with the count of other owners): checked before
	 * anything is allocated for it */
	if (version == OWNER_VERSION_ORDER
	        ? size < header + (gsize) n * record + 4u + OWNER_TAIL_BYTES
	        : size != header + (gsize) n * record + OWNER_TAIL_BYTES)
		goto corrupt;
	if (version != OWNER_VERSION_PLAIN)
	{
		/* a manager's counter starts at 1 and only grows */
		next_id = lrg_state_buffer_read_uint32 (buffer);
		if (next_id == 0)
			goto corrupt;
	}

	records = g_array_sized_new (FALSE, FALSE, sizeof (OwnerRecord), n);
	tags = g_new (guint, MAX (n, 1u));
	for (i = 0; i < n; i++)
	{
		OwnerRecord r;

		/* what a manager holds: ids from 1, below its counter, and the
		 * array (so the block) in strictly ascending id order; values
		 * that add_piece() and update() can produce */
		if (!owner_read_record (buffer, version != OWNER_VERSION_PLAIN, &r) ||
		    (version != OWNER_VERSION_PLAIN &&
		     (r.id >= next_id || (i > 0 && r.id <= g_array_index (records, OwnerRecord, i - 1).id))))
			goto corrupt;
		tags[i] = r.tag;
		g_array_append_val (records, r);
	}
	if (version == OWNER_VERSION_ORDER)
	{
		g_autoptr(GArray) ids = g_array_sized_new (FALSE, FALSE, sizeof (guint), n);

		for (i = 0; i < n; i++)
			g_array_append_val (ids, g_array_index (records, OwnerRecord, i).id);
		others = g_ptr_array_new_with_free_func (other_owner_free);
		if (!owner_parse_others (buffer, next_id, ids, others))
			goto corrupt;
	}
	sum = lrg_state_buffer_read_uint64 (buffer);
	if (!lrg_state_buffer_check (buffer, NULL) || lrg_state_buffer_get_remaining (buffer) != 0 ||
	    sum != owner_fnv1a (data, size - OWNER_TAIL_BYTES))
		goto corrupt;

	/* find_piece() looks pieces up by (owner, tag): a tag twice would
	 * make two records fight over one piece */
	if (has_twice (tags, n))
		goto corrupt;
	if (version_out != NULL)
		*version_out = version;
	if (next_id_out != NULL)
		*next_id_out = next_id;
	if (others_out != NULL)
		*others_out = g_steal_pointer (&others);
	return g_steal_pointer (&records);

corrupt:
	g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA,
	                     "debris owner records are truncated, garbled or of another version");
	return NULL;
}

/* body_read:
 * The whole of a body as the dynamics world holds it: the stored pose
 * (centre of mass and orientation), the velocities and the rest. FALSE
 * when @body is not a body of the world (there is none, the piece has
 * none yet, or the body was removed). */
static gboolean
body_read (LrgDebrisManager *self,
           guint             body,
           gfloat           *pose,
           guint            *quiet,
           gboolean         *sleeping,
           gboolean         *frozen)
{
	return self->dynamics != NULL && body != G_MAXUINT &&
	       lrg_dyn_get_body_exact_pose (self->dynamics, body, pose, pose + 3) &&
	       lrg_dynamics_world_get_linear_velocity (self->dynamics, body, pose + 7, NULL) &&
	       lrg_dynamics_world_get_angular_velocity (self->dynamics, body, pose + 10, NULL) &&
	       lrg_dyn_get_body_rest (self->dynamics, body, quiet, sleeping, frozen);
}

/* body_in_world:
 * TRUE when @body is a body the dynamics world holds (moving, asleep or
 * frozen). */
static gboolean
body_in_world (LrgDebrisManager *self,
               guint             body)
{
	gfloat   pose[13];
	guint    quiet = 0;
	gboolean sleeping = FALSE;
	gboolean frozen = FALSE;

	return body_read (self, body, pose, &quiet, &sleeping, &frozen);
}

/* owner_write_others:
 * The version 3 part of a block for @owner_id: every OTHER owner with
 * pieces, in the order of each owner's oldest piece, and per owner
 *
 * - its pieces in id order: the record of each (as in that owner's own
 *   block) and whether its body is listed;
 * - the listed bodies as the dynamics world holds them (stored pose,
 *   velocities, rest), in the same order;
 * - the dynamics world's contact state of the listed bodies.
 *
 * A receiver that loaded those owners at an earlier tick and stepped
 * since is off in what it could not know: it numbered the pieces they
 * made from its own counter, kept pieces this manager's budget removed
 * for pieces it did not hold, ranked their new bodies from its own
 * allocator (which the solver's order follows) and never saw what this
 * owner's rubble did to theirs. The records give the ids and what the
 * manager knows of each piece, the bodies put the rubble where it is
 * here, and the contact state gives every listed body its rank, its
 * sleep group and its manifolds. */
static void
owner_write_others (LrgDebrisManager *self,
                    const gchar      *owner_id,
                    LrgStateBuffer   *buffer)
{
	g_autoptr(GPtrArray)  names = g_ptr_array_new ();
	g_autoptr(GHashTable) seen = g_hash_table_new (g_str_hash, g_str_equal);
	guint                 k;
	guint                 i;
	guint                 f;

	/* the other owners, by their oldest piece (the names are the pieces') */
	for (i = 0; i < self->pieces->len; i++)
	{
		const Piece *p = &g_array_index (self->pieces, Piece, i);

		if (g_strcmp0 (p->owner, owner_id) != 0 && g_hash_table_add (seen, p->owner))
			g_ptr_array_add (names, p->owner);
	}
	lrg_state_buffer_write_uint32 (buffer, names->len);
	for (k = 0; k < names->len; k++)
	{
		const gchar           *name = g_ptr_array_index (names, k);
		g_autoptr(GArray)      bodies = g_array_new (FALSE, FALSE, sizeof (guint));
		g_autoptr(GByteArray)  contacts = g_byte_array_new ();
		guint                  count = 0;
		gboolean               listed;

		for (i = 0; i < self->pieces->len; i++)
		{
			const Piece *p = &g_array_index (self->pieces, Piece, i);

			if (g_strcmp0 (p->owner, name) != 0)
				continue;
			count++;
			if (body_in_world (self, p->body))
				g_array_append_val (bodies, p->body);
		}
		/* all the bodies or none: a list the dynamics world refuses (one
		 * body under two pieces) travels as no list */
		listed = bodies->len > 0 &&
		         lrg_dyn_save_contact_state (self->dynamics, (const guint *) (gpointer) bodies->data, bodies->len,
		                                     NULL, NULL, contacts);
		if (!listed)
			g_byte_array_set_size (contacts, 0);

		lrg_state_buffer_write_string (buffer, name);
		lrg_state_buffer_write_uint32 (buffer, count);
		for (i = 0; i < self->pieces->len; i++)
		{
			const Piece *p = &g_array_index (self->pieces, Piece, i);

			if (g_strcmp0 (p->owner, name) != 0)
				continue;
			owner_write_record (buffer, p);
			lrg_state_buffer_write_uint8 (buffer, listed && body_in_world (self, p->body) ? 1 : 0);
		}
		for (i = 0; listed && i < self->pieces->len; i++)
		{
			const Piece *p = &g_array_index (self->pieces, Piece, i);
			gfloat       pose[13];
			guint        quiet = 0;
			gboolean     sleeping = FALSE;
			gboolean     frozen = FALSE;

			if (g_strcmp0 (p->owner, name) != 0 || !body_read (self, p->body, pose, &quiet, &sleeping, &frozen))
				continue;
			for (f = 0; f < 13; f++)
				lrg_state_buffer_write_float (buffer, pose[f]);
			lrg_state_buffer_write_uint32 (buffer, quiet);
			lrg_state_buffer_write_uint8 (buffer, sleeping ? 1 : 0);
			lrg_state_buffer_write_uint8 (buffer, frozen ? 1 : 0);
		}
		lrg_state_buffer_write_data (buffer, contacts->data, contacts->len);
	}
}

GBytes *
lrg_debris_manager_save_owner (LrgDebrisManager *self,
                               const gchar      *owner_id)
{
	g_autoptr(LrgStateBuffer) buffer = NULL;
	const guint8             *data;
	gsize                     size = 0;
	guint                     count = 0;
	guint                     i;

	g_return_val_if_fail (LRG_IS_DEBRIS_MANAGER (self), NULL);
	g_return_val_if_fail (owner_id != NULL, NULL);

	for (i = 0; i < self->pieces->len; i++)
		if (g_strcmp0 (g_array_index (self->pieces, Piece, i).owner, owner_id) == 0)
			count++;

	buffer = lrg_state_buffer_new ();
	lrg_state_buffer_write_uint32 (buffer, OWNER_MAGIC);
	lrg_state_buffer_write_uint32 (buffer, self->cross_owner_order ? OWNER_VERSION_ORDER : OWNER_VERSION_IDS);
	lrg_state_buffer_write_uint32 (buffer, count);
	/* the id the next piece of ANY owner gets: a manager that loaded
	 * every owner's block numbers its later pieces as this one does */
	lrg_state_buffer_write_uint32 (buffer, self->next_id);
	/* ascending id = oldest first. The id is the piece's place among the
	 * pieces of all owners: everything the manager does in piece order
	 * (settling, removals, the budget) follows it */
	for (i = 0; i < self->pieces->len; i++)
	{
		const Piece *p = &g_array_index (self->pieces, Piece, i);

		if (g_strcmp0 (p->owner, owner_id) != 0)
			continue;
		owner_write_record (buffer, p);
	}
	if (self->cross_owner_order)
		owner_write_others (self, owner_id, buffer);
	data = lrg_state_buffer_get_data (buffer, &size);
	lrg_state_buffer_write_uint64 (buffer, owner_fnv1a (data, size));
	return lrg_state_buffer_to_bytes (buffer);
}

gboolean
lrg_debris_manager_check_owner_state (GBytes  *bytes,
                                      guint   *n_pieces,
                                      GError **error)
{
	g_autoptr(GArray)    records = NULL;
	g_autoptr(GPtrArray) others = NULL;

	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

	if (n_pieces != NULL)
		*n_pieces = 0;
	records = owner_parse (bytes, NULL, NULL, &others, error);
	if (records == NULL)
		return FALSE;
	if (n_pieces != NULL)
		*n_pieces = records->len;
	return TRUE;
}

/* owner_load_plain:
 * A version 1 block (0.18.0 .. 0.24.0), loaded exactly as those versions
 * loaded it: pieces the manager has keep their ids, new ones take the
 * manager's next ids in the block's order. */
static gboolean
owner_load_plain (LrgDebrisManager  *self,
                  const gchar       *owner_id,
                  GArray            *records,
                  GError           **error)
{
	g_autoptr(GArray)     gone = NULL;
	g_autoptr(GHashTable) wanted = NULL;
	guint                 i;

	/* ids only grow: refuse rather than wrap when the block cannot fit */
	if (records->len > G_MAXUINT - self->next_id)
	{
		g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA,
		                     "debris owner records: the manager has no piece ids left");
		return FALSE;
	}

	/* tag -> record index + 1; only looked up, never iterated */
	wanted = g_hash_table_new (g_direct_hash, g_direct_equal);
	for (i = 0; i < records->len; i++)
		g_hash_table_insert (wanted, GUINT_TO_POINTER (g_array_index (records, OwnerRecord, i).tag),
		                     GUINT_TO_POINTER (i + 1));

	/* 1. the owner's pieces of now: those the block has take its record
	 *    (id and body kept), the others are noted to be dropped */
	gone = g_array_new (FALSE, FALSE, sizeof (guint));
	for (i = 0; i < self->pieces->len; i++)
	{
		Piece *p = &g_array_index (self->pieces, Piece, i);
		guint  at;

		if (g_strcmp0 (p->owner, owner_id) != 0)
			continue;
		at = GPOINTER_TO_UINT (g_hash_table_lookup (wanted, GUINT_TO_POINTER (p->tag)));
		if (at == 0)
		{
			g_array_append_val (gone, p->id);
			continue;
		}
		{
			const OwnerRecord *r = &g_array_index (records, OwnerRecord, at - 1);

			p->volume = r->volume;
			p->lifetime = r->lifetime;
			p->age = r->age;
			p->sleep_time = r->sleep_time;
			p->settled = r->settled;
		}
		/* served: what is left in the table afterwards is new */
		g_hash_table_remove (wanted, GUINT_TO_POINTER (p->tag));
	}

	/* 2. records without a piece, in the block's order (oldest first);
	 *    no body yet: the owner rebinds the one it rebuilds */
	for (i = 0; i < records->len; i++)
	{
		const OwnerRecord *r = &g_array_index (records, OwnerRecord, i);
		Piece              p;

		if (!g_hash_table_contains (wanted, GUINT_TO_POINTER (r->tag)))
			continue;
		memset (&p, 0, sizeof (p));
		p.id = self->next_id++;
		p.body = G_MAXUINT;
		p.volume = r->volume;
		p.lifetime = r->lifetime;
		p.age = r->age;
		p.sleep_time = r->sleep_time;
		p.settled = r->settled;
		p.owner = g_strdup (owner_id);
		p.tag = r->tag;
		g_array_append_val (self->pieces, p);
	}

	/* 3. the dropped ones, last: handlers may change the array. The
	 *    bodies stay (remove_body FALSE): the owner removes its own, and
	 *    a handle it already freed may name another body by now */
	for (i = 0; i < gone->len; i++)
	{
		guint index = find_index (self, g_array_index (gone, guint, i));

		if (index != G_MAXUINT)
			remove_index (self, index, FALSE);
	}
	return TRUE;
}

/* what a load does with a piece of another owner */
enum
{
	OTHER_STAYS,       /* keeps its id */
	OTHER_TAKES_ID,    /* the block names it: it takes the sender's id */
	OTHER_DISPLACED,   /* sits on an id the block gives away: renumbered above all */
	OTHER_GONE         /* the sender's manager no longer holds it: removed */
};

typedef struct
{
	guint              what;
	const OwnerRecord *record;   /* OTHER_TAKES_ID: the sender's record of the piece */
} OtherPlan;

/* owner_load_bodies:
 * The last step of a version 3 load: the bodies of the other owners'
 * pieces. For each owner this manager follows (its pieces came from
 * blocks, so they are the sender's pieces) whose listed pieces are all
 * here with a body in the world:
 *
 * - a body that is not, to the bit, the sender's (pose, velocities,
 *   rest) is made so. A receiver in step has none and nothing is set;
 *   one that stepped while it lacked another owner's rubble has bodies
 *   that are off in the low bits or lie where that rubble would have
 *   stopped them;
 * - the contact state is loaded for those bodies in the block's order:
 *   each takes the rank it has in the sender's world, sleepers their
 *   sleep group, and the pairs their manifolds (the receiver's own when
 *   it is in step).
 *
 * An owner that is not followed, or of which a listed piece or its body
 * is missing, is left as it is: its bodies are not the sender's. Values
 * the dynamics world refuses change nothing there. */
static void
owner_load_bodies (LrgDebrisManager *self,
                   GPtrArray        *others)
{
	guint k;
	guint i;

	for (k = 0; self->dynamics != NULL && k < others->len; k++)
	{
		const OtherOwner  *o = g_ptr_array_index (others, k);
		g_autoptr(GArray)  bodies = NULL;
		g_autoptr(GArray)  listed = NULL;
		gsize              size = 0;
		const guint8      *data = g_bytes_get_data (o->contacts, &size);

		if (o->n_listed == 0 || data == NULL || size == 0 || !g_hash_table_contains (self->followed, o->name))
			continue;
		bodies = g_array_sized_new (FALSE, FALSE, sizeof (guint), o->n_listed);
		listed = g_array_sized_new (FALSE, FALSE, sizeof (const OtherPiece *), o->n_listed);
		for (i = 0; i < o->pieces->len; i++)
		{
			const OtherPiece *op = &g_array_index (o->pieces, OtherPiece, i);
			const Piece      *p;

			if (!op->listed)
				continue;
			/* looked up anew: piece-removed handlers ran since the ids
			 * were set */
			p = piece_at (self, op->record.id);
			if (p == NULL || p->tag != op->record.tag || g_strcmp0 (p->owner, o->name) != 0 ||
			    !body_in_world (self, p->body))
				break;
			g_array_append_val (bodies, p->body);
			g_array_append_val (listed, op);
		}
		if (bodies->len != o->n_listed)
			continue;

		/* poses and velocities first, rest after all of them: setting a
		 * velocity wakes a sleeper */
		for (i = 0; i < bodies->len; i++)
		{
			const OtherPiece *op = g_array_index (listed, const OtherPiece *, i);
			guint             body = g_array_index (bodies, guint, i);
			gfloat            pose[13];
			guint             quiet = 0;
			gboolean          sleeping = FALSE;
			gboolean          frozen = FALSE;

			if (!body_read (self, body, pose, &quiet, &sleeping, &frozen))
				continue;
			if (memcmp (pose, op->pose, 7 * sizeof (gfloat)) != 0)
				lrg_dyn_set_body_exact_pose (self->dynamics, body, op->pose, op->pose + 3);
			if (memcmp (pose + 7, op->pose + 7, 3 * sizeof (gfloat)) != 0)
				lrg_dynamics_world_set_linear_velocity (self->dynamics, body, op->pose + 7, NULL);
			if (memcmp (pose + 10, op->pose + 10, 3 * sizeof (gfloat)) != 0)
				lrg_dynamics_world_set_angular_velocity (self->dynamics, body, op->pose + 10, NULL);
		}
		for (i = 0; i < bodies->len; i++)
		{
			const OtherPiece *op = g_array_index (listed, const OtherPiece *, i);
			guint             body = g_array_index (bodies, guint, i);
			gfloat            pose[13];
			guint             quiet = 0;
			gboolean          sleeping = FALSE;
			gboolean          frozen = FALSE;

			if (body_read (self, body, pose, &quiet, &sleeping, &frozen) &&
			    (quiet != op->quiet || sleeping != op->sleeping || frozen != op->frozen))
				lrg_dyn_set_body_rest (self->dynamics, body, op->quiet, op->sleeping, op->frozen);
		}
		lrg_dyn_load_contact_state (self->dynamics, (const guint *) (gpointer) bodies->data, bodies->len, data, size,
		                            NULL, NULL, NULL, NULL);
	}
}

/* owner_load_ids:
 * A version 2 or 3 block: the owner's pieces become the block's, under
 * the SENDER'S ids, and the id counter follows the sender's.
 *
 * Why ids: the array is in id order and everything update() does goes in
 * array order (which body is frozen first, which is removed first, which
 * piece the budget evicts). Bodies removed in another order leave the
 * dynamics world's free list in another order, so the bodies made next
 * are numbered differently: a manager whose ids are not the sender's
 * parts from it at the first step that removes two owners' pieces. With
 * the sender's ids the array is a function of the blocks loaded, not of
 * the order they were loaded in.
 *
 * An id the block gives this owner may be held here by a piece of
 * ANOTHER owner (a manager that loads the owners one by one is, between
 * two loads, a mix of old numbering and new). The sender says the id is
 * this owner's, so the other piece is renumbered above every id either
 * manager uses; its own owner's block puts it where it belongs.
 *
 * Version 3 (@others is not NULL) says where the other owners' pieces
 * belong too, which matters when their own blocks were loaded at an
 * earlier tick and this manager stepped since:
 *
 * - a piece the block names (by owner and tag) takes the sender's id.
 *   This is a piece its owner made since its own block was loaded,
 *   numbered here from this manager's counter while the sender's counter
 *   also served owners this manager did not hold yet;
 * - a piece of a FOLLOWED owner (one whose pieces came from a block with
 *   ids) that the block does not name, with an id below the sender's
 *   counter, is one the sender removed since: its budget evicted it for
 *   pieces this manager did not hold. It goes, body included, before the
 *   order of the bodies is loaded. The id rule keeps pieces made after
 *   the block was written (a block that arrives late); owners that are
 *   not followed (this side's own debris) are never touched;
 * - last, the dynamics world's order of the other owners' bodies
 *   (owner_load_bodies()).
 *
 * Nothing changes before everything is known to fit; signals are emitted
 * once the array is whole again. */
static gboolean
owner_load_ids (LrgDebrisManager  *self,
                const gchar       *owner_id,
                GArray            *records,
                guint              sender_next_id,
                GPtrArray         *others,
                GError           **error)
{
	g_autoptr(GArray)     notices = NULL;
	g_autoptr(GArray)     doomed = NULL;
	g_autoptr(GArray)     gone_bodies = NULL;
	g_autoptr(GHashTable) by_tag = NULL;
	g_autoptr(GHashTable) taken = NULL;
	g_autoptr(GHashTable) other_by_name = NULL;
	g_autoptr(GPtrArray)  other_by_tag = NULL;
	g_autofree guint8    *served = NULL;
	g_autofree OtherPlan *plan = NULL;
	guint                 top;
	guint                 n_displaced = 0;
	guint                 highest = 0;
	guint                 k;
	guint                 i;

	/* tag -> record index + 1, and the set of ids the block gives away
	 * (this owner's and, in version 3, the other owners'); all only
	 * looked up, never iterated */
	by_tag = g_hash_table_new (g_direct_hash, g_direct_equal);
	taken = g_hash_table_new (g_direct_hash, g_direct_equal);
	for (i = 0; i < records->len; i++)
	{
		const OwnerRecord *r = &g_array_index (records, OwnerRecord, i);

		g_hash_table_insert (by_tag, GUINT_TO_POINTER (r->tag), GUINT_TO_POINTER (i + 1));
		g_hash_table_add (taken, GUINT_TO_POINTER (r->id));
	}
	/* version 3: owner name -> index + 1 into @other_by_tag, whose tables
	 * map a tag to the sender's record of that piece. An entry is removed
	 * when a piece takes it, so a second piece of that tag does not */
	other_by_name = g_hash_table_new (g_str_hash, g_str_equal);
	other_by_tag = g_ptr_array_new_with_free_func ((GDestroyNotify) g_hash_table_unref);
	for (k = 0; others != NULL && k < others->len; k++)
	{
		const OtherOwner *o = g_ptr_array_index (others, k);
		GHashTable       *tags = g_hash_table_new (g_direct_hash, g_direct_equal);

		g_ptr_array_add (other_by_tag, tags);
		for (i = 0; i < o->pieces->len; i++)
		{
			const OtherPiece *op = &g_array_index (o->pieces, OtherPiece, i);

			g_hash_table_add (taken, GUINT_TO_POINTER (op->record.id));
			g_hash_table_insert (tags, GUINT_TO_POINTER (op->record.tag), (gpointer) &op->record);
		}
		/* a block that names the owner it is loaded for among the others
		 * (no sender does) only keeps those ids free: the records decide */
		if (g_strcmp0 (o->name, owner_id) != 0)
			g_hash_table_insert (other_by_name, o->name, GUINT_TO_POINTER (k + 1));
	}

	/* 1. dry run over the other owners' pieces: what becomes of each,
	 *    how many must move to the top, and the highest id that stays
	 *    where it is. Every id the block gives away is below the
	 *    sender's counter, so only pieces that stay can be above it */
	plan = g_new0 (OtherPlan, MAX (self->pieces->len, 1u));
	for (i = 0; i < self->pieces->len; i++)
	{
		const Piece *p = &g_array_index (self->pieces, Piece, i);
		guint        at;

		if (g_strcmp0 (p->owner, owner_id) == 0)
			continue;
		at = GPOINTER_TO_UINT (g_hash_table_lookup (other_by_name, p->owner));
		if (at != 0)
		{
			GHashTable *tags = g_ptr_array_index (other_by_tag, at - 1);
			const OwnerRecord *r = g_hash_table_lookup (tags, GUINT_TO_POINTER (p->tag));

			if (r != NULL)
			{
				g_hash_table_remove (tags, GUINT_TO_POINTER (p->tag));
				plan[i].what = OTHER_TAKES_ID;
				plan[i].record = r;
				continue;
			}
		}
		if (others != NULL && p->id < sender_next_id && g_hash_table_contains (self->followed, p->owner))
			plan[i].what = OTHER_GONE;
		else if (g_hash_table_contains (taken, GUINT_TO_POINTER (p->id)))
		{
			plan[i].what = OTHER_DISPLACED;
			n_displaced++;
		}
		else if (p->id > highest)
			highest = p->id;
	}
	/* displaced pieces go above the sender's counter and above every id
	 * that stays; refuse rather than wrap when they cannot fit */
	top = MAX (sender_next_id, highest < G_MAXUINT ? highest + 1u : G_MAXUINT);
	if (n_displaced >= G_MAXUINT - top)
	{
		g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA,
		                     "debris owner records: the manager has no piece ids left");
		return FALSE;
	}

	/* 2. the pieces of now, in place. The owner's: one the block has
	 *    takes its record and the sender's id (its body stays), one it
	 *    does not have is marked to go. Another owner's piece does what
	 *    the dry run decided; the displaced ones move to the top in the
	 *    order they were in */
	notices = g_array_new (FALSE, FALSE, sizeof (OwnerNotice));
	doomed = g_array_new (FALSE, FALSE, sizeof (guint));
	gone_bodies = g_array_new (FALSE, FALSE, sizeof (guint));
	served = g_new0 (guint8, MAX (records->len, 1u));
	for (i = 0; i < self->pieces->len; i++)
	{
		Piece       *p = &g_array_index (self->pieces, Piece, i);
		OwnerNotice  notice;
		guint        at;

		notice.id = p->id;
		notice.body = p->body;
		if (g_strcmp0 (p->owner, owner_id) != 0)
		{
			switch (plan[i].what)
			{
			case OTHER_TAKES_ID:
				/* a followed owner's piece is the sender's piece: what the
				 * manager knows of it is the sender's too (the same values
				 * when this side is in step) */
				if (g_hash_table_contains (self->followed, p->owner))
				{
					p->volume = plan[i].record->volume;
					p->lifetime = plan[i].record->lifetime;
					p->age = plan[i].record->age;
					p->sleep_time = plan[i].record->sleep_time;
					p->settled = plan[i].record->settled;
				}
				if (p->id != plan[i].record->id)
				{
					p->id = plan[i].record->id;
					g_array_append_val (notices, notice);
				}
				break;
			case OTHER_DISPLACED:
				p->id = top++;
				g_array_append_val (notices, notice);
				break;
			case OTHER_GONE:
				g_array_append_val (doomed, i);
				g_array_append_val (notices, notice);
				g_array_append_val (gone_bodies, p->body);
				break;
			default:
				break;
			}
			continue;
		}
		at = GPOINTER_TO_UINT (g_hash_table_lookup (by_tag, GUINT_TO_POINTER (p->tag)));
		if (at == 0 || served[at - 1])
		{
			/* not in the block (or a second piece of a tag, which
			 * find_piece() never sees): dropped */
			g_array_append_val (doomed, i);
			g_array_append_val (notices, notice);
			continue;
		}
		{
			const OwnerRecord *r = &g_array_index (records, OwnerRecord, at - 1);

			served[at - 1] = 1;
			p->volume = r->volume;
			p->lifetime = r->lifetime;
			p->age = r->age;
			p->sleep_time = r->sleep_time;
			p->settled = r->settled;
			if (p->id != r->id)
			{
				p->id = r->id;
				g_array_append_val (notices, notice);
			}
		}
	}

	/* 3. the dropped ones leave, from the back so the indices hold. The
	 *    owner's bodies stay: the owner removes its own, and a handle it
	 *    already freed may name another body by now */
	for (i = doomed->len; i > 0; i--)
		g_array_remove_index (self->pieces, g_array_index (doomed, guint, i - 1));

	/* 4. records without a piece: new pieces under the sender's ids, no
	 *    body yet (the owner rebinds the one it rebuilds) */
	for (i = 0; i < records->len; i++)
	{
		const OwnerRecord *r = &g_array_index (records, OwnerRecord, i);
		Piece              p;

		if (served[i])
			continue;
		memset (&p, 0, sizeof (p));
		p.id = r->id;
		p.body = G_MAXUINT;
		p.volume = r->volume;
		p.lifetime = r->lifetime;
		p.age = r->age;
		p.sleep_time = r->sleep_time;
		p.settled = r->settled;
		p.owner = g_strdup (owner_id);
		p.tag = r->tag;
		g_array_append_val (self->pieces, p);
	}

	/* 5. back in id order (ids are distinct: the block's are, the ones
	 *    that stayed are not given away, the displaced ones are above
	 *    both), and the counter: the sender's, or past a piece of another
	 *    owner that is above it. Not this manager's old counter: pieces
	 *    the owner made while it rebuilt its bodies took ids from it, and
	 *    those are renumbered now */
	g_array_sort (self->pieces, compare_piece_ids);
	self->next_id = top;
	/* this owner's pieces are the sender's from here on */
	if (!g_hash_table_contains (self->followed, owner_id))
		g_hash_table_add (self->followed, g_strdup (owner_id));

	/* 6. piece-removed for every id that no longer names what it named:
	 *    dropped pieces and renumbered ones, in the old id order */
	for (i = 0; i < notices->len; i++)
	{
		const OwnerNotice *notice = &g_array_index (notices, OwnerNotice, i);

		g_signal_emit (self, signals[SIGNAL_PIECE_REMOVED], 0, notice->id, notice->body);
	}

	/* 7. version 3: the bodies of the other owners' pieces that went
	 *    (their owners see the pieces gone at their next step, as after
	 *    an eviction), then the order of the bodies that are left. The
	 *    bodies go first: the contact state brings the sender's rank
	 *    allocator, in which their ranks are free already */
	for (i = 0; self->dynamics != NULL && i < gone_bodies->len; i++)
	{
		guint body = g_array_index (gone_bodies, guint, i);

		if (body_in_world (self, body))
			lrg_dynamics_world_remove_body (self->dynamics, body, NULL);
	}
	if (others != NULL)
		owner_load_bodies (self, others);
	return TRUE;
}

gboolean
lrg_debris_manager_load_owner (LrgDebrisManager  *self,
                               const gchar       *owner_id,
                               GBytes            *bytes,
                               GError           **error)
{
	g_autoptr(GArray)    records = NULL;
	g_autoptr(GPtrArray) others = NULL;
	guint                version = 0;
	guint                sender_next_id = 0;

	g_return_val_if_fail (LRG_IS_DEBRIS_MANAGER (self), FALSE);
	g_return_val_if_fail (owner_id != NULL, FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

	/* everything is checked before the first piece changes */
	records = owner_parse (bytes, &version, &sender_next_id, &others, error);
	if (records == NULL)
		return FALSE;
	if (version == OWNER_VERSION_PLAIN)
	{
		/* local ids from here on: not a sender's any more */
		if (!owner_load_plain (self, owner_id, records, error))
			return FALSE;
		g_hash_table_remove (self->followed, owner_id);
		return TRUE;
	}
	return owner_load_ids (self, owner_id, records, sender_next_id, others, error);
}

/* ==========================================================================
 * LrgSimStateful
 * ========================================================================== */

static const gchar *
debris_get_state_id (LrgSimStateful *stateful)
{
	return "debris-manager";
}

static void
debris_save_state (LrgSimStateful *stateful,
                   LrgStateBuffer *buffer)
{
	LrgDebrisManager *self = LRG_DEBRIS_MANAGER (stateful);
	guint i;

	lrg_state_buffer_write_uint32 (buffer, self->next_id);
	lrg_state_buffer_write_uint32 (buffer, self->pieces->len);
	for (i = 0; i < self->pieces->len; i++)
	{
		Piece *p = &g_array_index (self->pieces, Piece, i);

		/* not the body: a handle is an allocation detail of the dynamics
		 * world (peers and rollbacks hand out different ones); owners
		 * re-register their pieces' bodies when they load */
		lrg_state_buffer_write_uint32 (buffer, p->id);
		lrg_state_buffer_write_double (buffer, p->volume);
		lrg_state_buffer_write_double (buffer, p->lifetime);
		lrg_state_buffer_write_double (buffer, p->age);
		lrg_state_buffer_write_double (buffer, p->sleep_time);
		lrg_state_buffer_write_boolean (buffer, p->settled);
		lrg_state_buffer_write_string (buffer, p->owner);
		lrg_state_buffer_write_uint32 (buffer, p->tag);
	}
}

static gboolean
debris_load_state (LrgSimStateful  *stateful,
                   LrgStateBuffer  *buffer,
                   GError         **error)
{
	LrgDebrisManager *self = LRG_DEBRIS_MANAGER (stateful);
	g_autoptr(GArray) loaded = NULL;
	guint32 next_id;
	guint32 n;
	guint   i;

	/* read everything into a fresh array; swap only when it all checks */
	next_id = lrg_state_buffer_read_uint32 (buffer);
	n = lrg_state_buffer_read_uint32 (buffer);
	if (!lrg_state_buffer_check (buffer, error))
		return FALSE;
	if (n > MAX_LOADED_PIECES || next_id == 0)
	{
		g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA,
		                     "debris manager state: impossible piece count");
		return FALSE;
	}

	loaded = g_array_sized_new (FALSE, FALSE, sizeof (Piece), n);
	g_array_set_clear_func (loaded, piece_clear);
	for (i = 0; i < n; i++)
	{
		Piece p;

		memset (&p, 0, sizeof (p));
		p.id = lrg_state_buffer_read_uint32 (buffer);
		p.body = G_MAXUINT;
		p.volume = lrg_state_buffer_read_double (buffer);
		p.lifetime = lrg_state_buffer_read_double (buffer);
		p.age = lrg_state_buffer_read_double (buffer);
		p.sleep_time = lrg_state_buffer_read_double (buffer);
		p.settled = lrg_state_buffer_read_boolean (buffer);
		p.owner = lrg_state_buffer_read_string (buffer);
		p.tag = lrg_state_buffer_read_uint32 (buffer);
		if (!lrg_state_buffer_check (buffer, error))
		{
			piece_clear (&p);
			return FALSE;
		}
		/* ids strictly ascending and below next_id; finite times */
		if (p.owner == NULL || p.id == 0 || p.id >= next_id ||
		    (i > 0 && p.id <= g_array_index (loaded, Piece, i - 1).id) ||
		    !isfinite (p.volume) || !isfinite (p.lifetime) || !isfinite (p.age) ||
		    !isfinite (p.sleep_time))
		{
			piece_clear (&p);
			g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA,
			                     "debris manager state: inconsistent piece record");
			return FALSE;
		}
		g_array_append_val (loaded, p);
	}

	/* pieces that the loaded state does not have any more: tell their
	 * owners (the bodies belong to the dynamics world's own state) */
	{
		g_autoptr(GArray) gone = g_array_new (FALSE, FALSE, sizeof (guint) * 2);
		guint             j = 0;

		for (i = 0; i < self->pieces->len; i++)
		{
			Piece *p = &g_array_index (self->pieces, Piece, i);
			guint  pair[2];

			while (j < loaded->len && g_array_index (loaded, Piece, j).id < p->id)
				j++;
			if (j < loaded->len && g_array_index (loaded, Piece, j).id == p->id)
				continue;
			pair[0] = p->id;
			pair[1] = p->body;
			g_array_append_vals (gone, pair, 1);
		}
		/* a piece that lives on keeps its body */
		for (i = 0, j = 0; i < loaded->len; i++)
		{
			Piece *lp = &g_array_index (loaded, Piece, i);

			while (j < self->pieces->len && g_array_index (self->pieces, Piece, j).id < lp->id)
				j++;
			if (j < self->pieces->len && g_array_index (self->pieces, Piece, j).id == lp->id)
				lp->body = g_array_index (self->pieces, Piece, j).body;
		}
		g_array_unref (self->pieces);
		self->pieces = g_steal_pointer (&loaded);
		self->next_id = next_id;
		for (i = 0; i < gone->len; i++)
		{
			const guint *pair = (const guint *) (gone->data + i * 2 * sizeof (guint));

			g_signal_emit (self, signals[SIGNAL_PIECE_REMOVED], 0, pair[0], pair[1]);
		}
	}
	return TRUE;
}

static void
lrg_debris_manager_sim_stateful_init (LrgSimStatefulInterface *iface)
{
	iface->get_state_id = debris_get_state_id;
	iface->save_state = debris_save_state;
	iface->load_state = debris_load_state;
}
