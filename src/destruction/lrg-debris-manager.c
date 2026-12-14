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
#include <string.h>

#include "lrg-debris-manager.h"
#include "../replay/lrg-sim-stateful.h"
#include "../replay/lrg-state-buffer.h"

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
