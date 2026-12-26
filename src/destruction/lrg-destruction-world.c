/* lrg-destruction-world.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgDestructionWorld: registration, the loose grid index, immediate and
 * queued damage delivery, contact damage, the event log, debris
 * forwarding and the rollback / save state.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-destruction-world.h"
#include "lrg-destructible-private.h"
#include "lrg-destruction-private.h"
#include "../replay/lrg-sim-stateful.h"
#include "../replay/lrg-state-buffer.h"
#include "../save/lrg-saveable.h"
#include "../save/lrg-save-context.h"

/* grid cells: 21 bits per axis, clamped */
#define CELL_BITS     (21)
#define CELL_LIMIT    ((1 << (CELL_BITS - 1)) - 1)
/* items spanning more cells than this live in the oversized list */
#define MAX_ITEM_CELLS (4096)
/* a query spanning more cells than this scans every item instead */
#define MAX_QUERY_CELLS (4096)
/* sanity caps on loaded state */
#define MAX_LOADED_EVENTS (1u << 20)

/* one registered destructible */
typedef struct
{
	LrgDestructible *destructible;
	gchar           *id;
	guint64          serial;          /* registration order */
	gboolean         flat;            /* 2D: indexed in XY only */
	gdouble          bmin[3];
	gdouble          bmax[3];
	gboolean         oversized;       /* in self->oversized, not the grid */
	gint64           cmin[3];         /* indexed cell range */
	gint64           cmax[3];
	gulong           state_handler;
	gulong           debris_handler;
} Item;

struct _LrgDestructionWorld
{
	GObject           parent_instance;

	GPtrArray        *items;          /* Item*, registration order */
	GHashTable       *by_id;          /* id -> Item* */
	GHashTable       *grid;           /* packed cell -> GPtrArray of Item* */
	GPtrArray        *oversized;      /* Item* too big for the grid */
	GHashTable       *bodies;         /* body id -> Item* */
	guint64           next_serial;

	GPtrArray        *queue;          /* LrgDamageEvent* */
	GPtrArray        *log;            /* LrgDamageEvent* */
	gboolean          recording;
	guint             event_budget;
	guint64           tick;

	LrgDynamicsWorld *dynamics;
	gulong            contact_handler;
	gboolean          contact_damage;
	gdouble           contact_threshold;
	gdouble           contact_scale;
	gdouble           contact_radius;

	LrgDebrisManager *debris;
	gboolean          has_viewer;
	gdouble           viewer[3];
	gdouble           cell_size;
};

static void lrg_destruction_world_sim_stateful_init (LrgSimStatefulInterface *iface);
static void lrg_destruction_world_saveable_init (LrgSaveableInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgDestructionWorld, lrg_destruction_world, G_TYPE_OBJECT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_SIM_STATEFUL,
                                                      lrg_destruction_world_sim_stateful_init)
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_SAVEABLE,
                                                      lrg_destruction_world_saveable_init))

enum
{
	PROP_0,
	PROP_DYNAMICS,
	PROP_CONTACT_DAMAGE,
	PROP_CONTACT_THRESHOLD,
	PROP_CONTACT_SCALE,
	PROP_CONTACT_RADIUS,
	PROP_EVENT_BUDGET,
	PROP_RECORDING,
	PROP_CELL_SIZE,
	N_PROPS
};

static GParamSpec *properties[N_PROPS];

enum
{
	SIGNAL_DAMAGED,
	SIGNAL_STATE_CHANGED,
	SIGNAL_DEBRIS_SPAWNED,
	SIGNAL_EVENT_APPLIED,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

static void update_contact_handler (LrgDestructionWorld *self);

/* ==========================================================================
 * Grid index
 * ========================================================================== */

/* cell_of:
 * The clamped grid cell of a coordinate. */
static gint64
cell_of (gdouble v,
         gdouble cell)
{
	gdouble c;

	if (!isfinite (v))
		return v > 0.0 ? CELL_LIMIT : -CELL_LIMIT;
	c = floor (v / cell);
	if (c > CELL_LIMIT)
		return CELL_LIMIT;
	if (c < -CELL_LIMIT)
		return -CELL_LIMIT;
	return (gint64) c;
}

/* pack_cell:
 * One 64-bit key for a cell; 2D items use z = 0 in a separate key space
 * (the top bit). */
static gint64
pack_cell (gint64   x,
           gint64   y,
           gint64   z,
           gboolean flat)
{
	guint64 m = (G_GUINT64_CONSTANT (1) << CELL_BITS) - 1;
	guint64 k;

	k = (((guint64) x) & m) | ((((guint64) y) & m) << CELL_BITS) |
	    ((((guint64) z) & m) << (2 * CELL_BITS));
	if (flat)
		k |= G_GUINT64_CONSTANT (1) << 63;
	return (gint64) k;
}

/* cell_count:
 * Cells in a range, saturating. */
static guint64
cell_count (const gint64 *cmin,
            const gint64 *cmax,
            guint         axes)
{
	guint64 n = 1;
	guint   i;

	for (i = 0; i < axes; i++)
	{
		n *= (guint64) (cmax[i] - cmin[i] + 1);
		if (n > G_GUINT64_CONSTANT (1) << 40)
			return n;
	}
	return n;
}

/* item_cells:
 * The cell range of an item's cached bounds. */
static void
item_cells (LrgDestructionWorld *self,
            Item                *item)
{
	guint i;

	for (i = 0; i < 3; i++)
	{
		item->cmin[i] = cell_of (item->bmin[i], self->cell_size);
		item->cmax[i] = cell_of (item->bmax[i], self->cell_size);
	}
	if (item->flat)
	{
		item->cmin[2] = 0;
		item->cmax[2] = 0;
	}
}

/* index_insert:
 * Adds the item to its cells (or the oversized list). */
static void
index_insert (LrgDestructionWorld *self,
              Item                *item)
{
	gint64 x;
	gint64 y;
	gint64 z;

	item_cells (self, item);
	item->oversized = cell_count (item->cmin, item->cmax, 3) > MAX_ITEM_CELLS;
	if (item->oversized)
	{
		g_ptr_array_add (self->oversized, item);
		return;
	}
	for (z = item->cmin[2]; z <= item->cmax[2]; z++)
		for (y = item->cmin[1]; y <= item->cmax[1]; y++)
			for (x = item->cmin[0]; x <= item->cmax[0]; x++)
			{
				gint64     key = pack_cell (x, y, z, item->flat);
				GPtrArray *cell = g_hash_table_lookup (self->grid, &key);

				if (cell == NULL)
				{
					gint64 *k = g_new (gint64, 1);

					*k = key;
					cell = g_ptr_array_new ();
					g_hash_table_insert (self->grid, k, cell);
				}
				g_ptr_array_add (cell, item);
			}
}

/* index_remove:
 * Takes the item out of its cells (or the oversized list). */
static void
index_remove (LrgDestructionWorld *self,
              Item                *item)
{
	gint64 x;
	gint64 y;
	gint64 z;

	if (item->oversized)
	{
		g_ptr_array_remove (self->oversized, item);
		return;
	}
	for (z = item->cmin[2]; z <= item->cmax[2]; z++)
		for (y = item->cmin[1]; y <= item->cmax[1]; y++)
			for (x = item->cmin[0]; x <= item->cmax[0]; x++)
			{
				gint64     key = pack_cell (x, y, z, item->flat);
				GPtrArray *cell = g_hash_table_lookup (self->grid, &key);

				if (cell == NULL)
					continue;
				g_ptr_array_remove (cell, item);
				if (cell->len == 0)
					g_hash_table_remove (self->grid, &key);
			}
}

/* refresh_bounds:
 * Re-reads an item's bounds and re-indexes it when they moved. */
static void
refresh_bounds (LrgDestructionWorld *self,
                Item                *item)
{
	gdouble bmin[3];
	gdouble bmax[3];

	lrg_destructible_get_bounds (item->destructible, bmin, bmax);
	if (memcmp (bmin, item->bmin, sizeof (bmin)) == 0 && memcmp (bmax, item->bmax, sizeof (bmax)) == 0)
		return;
	index_remove (self, item);
	memcpy (item->bmin, bmin, sizeof (bmin));
	memcpy (item->bmax, bmax, sizeof (bmax));
	index_insert (self, item);
}

/* overlaps:
 * Exact box test against an item's cached bounds. */
static gboolean
overlaps (const Item    *item,
          const gdouble *min,
          const gdouble *max)
{
	guint axes = item->flat ? 2 : 3;
	guint i;

	for (i = 0; i < axes; i++)
	{
		if (max[i] < item->bmin[i] || min[i] > item->bmax[i])
			return FALSE;
	}
	return TRUE;
}

static gint
compare_serial (gconstpointer a,
                gconstpointer b)
{
	const Item *ia = *(Item *const *) a;
	const Item *ib = *(Item *const *) b;

	return ia->serial < ib->serial ? -1 : (ia->serial > ib->serial ? 1 : 0);
}

/* collect_cells:
 * Adds the items of every cell in the query's range to @seen. */
static void
collect_cells (LrgDestructionWorld *self,
               const gint64        *cmin,
               const gint64        *cmax,
               gboolean             flat,
               GHashTable          *seen)
{
	gint64 x;
	gint64 y;
	gint64 z;

	for (z = cmin[2]; z <= cmax[2]; z++)
		for (y = cmin[1]; y <= cmax[1]; y++)
			for (x = cmin[0]; x <= cmax[0]; x++)
			{
				gint64     key = pack_cell (x, y, z, flat);
				GPtrArray *cell = g_hash_table_lookup (self->grid, &key);
				guint      i;

				if (cell == NULL)
					continue;
				for (i = 0; i < cell->len; i++)
					g_hash_table_add (seen, g_ptr_array_index (cell, i));
			}
}

/* query_items:
 * Items whose bounds overlap the box, in registration order. */
static GPtrArray *
query_items (LrgDestructionWorld *self,
             const gdouble       *min,
             const gdouble       *max)
{
	g_autoptr(GHashTable) seen = NULL;
	GPtrArray *out = g_ptr_array_new ();
	gint64     cmin[3];
	gint64     cmax[3];
	guint      i;

	for (i = 0; i < 3; i++)
	{
		cmin[i] = cell_of (min[i], self->cell_size);
		cmax[i] = cell_of (max[i], self->cell_size);
	}

	/* huge queries (a level-wide blast) simply scan everything */
	if (cell_count (cmin, cmax, 3) > MAX_QUERY_CELLS)
	{
		for (i = 0; i < self->items->len; i++)
		{
			Item *item = g_ptr_array_index (self->items, i);

			if (overlaps (item, min, max))
				g_ptr_array_add (out, item);
		}
		return out;
	}

	seen = g_hash_table_new (g_direct_hash, g_direct_equal);
	collect_cells (self, cmin, cmax, FALSE, seen);
	cmin[2] = 0;
	cmax[2] = 0;
	collect_cells (self, cmin, cmax, TRUE, seen);
	for (i = 0; i < self->oversized->len; i++)
		g_hash_table_add (seen, g_ptr_array_index (self->oversized, i));

	{
		GHashTableIter it;
		gpointer       key;

		g_hash_table_iter_init (&it, seen);
		while (g_hash_table_iter_next (&it, &key, NULL))
		{
			if (overlaps (key, min, max))
				g_ptr_array_add (out, key);
		}
	}
	/* hash order is not deterministic: registration order is */
	g_ptr_array_sort (out, compare_serial);
	return out;
}

/* ==========================================================================
 * Item life cycle
 * ========================================================================== */

/* on_item_state_changed:
 * Forwards a destructible's state change and re-indexes it. */
static void
on_item_state_changed (LrgDestructible      *destructible,
                       LrgDestructibleState  old_state,
                       LrgDestructibleState  new_state,
                       gpointer              user_data)
{
	LrgDestructionWorld *self = LRG_DESTRUCTION_WORLD (user_data);
	Item *item = g_hash_table_lookup (self->by_id, lrg_destructible_get_destructible_id (destructible));

	if (item != NULL)
		refresh_bounds (self, item);
	g_signal_emit (self, signals[SIGNAL_STATE_CHANGED], 0, destructible, old_state, new_state);
}

/* on_item_debris:
 * Registers a new debris piece with the manager and forwards it. */
static void
on_item_debris (LrgDestructible *destructible,
                guint            body_id,
                gdouble          volume,
                guint            tag,
                gpointer         user_data)
{
	LrgDestructionWorld    *self = LRG_DESTRUCTION_WORLD (user_data);
	LrgDestructionMaterial *material = lrg_destructible_get_material (destructible);
	gdouble                 lifetime = material != NULL ? lrg_destruction_material_get_debris_lifetime (material) : 0.0;
	guint                   piece;

	piece = lrg_debris_manager_add_piece (self->debris, body_id, volume, lifetime,
	                                      lrg_destructible_get_destructible_id (destructible), tag);
	g_signal_emit (self, signals[SIGNAL_DEBRIS_SPAWNED], 0, destructible, body_id, volume, piece);
}

static void
item_free (gpointer data)
{
	Item *item = data;

	if (item->state_handler != 0)
		g_signal_handler_disconnect (item->destructible, item->state_handler);
	if (item->debris_handler != 0)
		g_signal_handler_disconnect (item->destructible, item->debris_handler);
	g_clear_object (&item->destructible);
	g_free (item->id);
	g_free (item);
}

/* unbind_item_bodies:
 * Drops every body binding that points at @item. */
static void
unbind_item_bodies (LrgDestructionWorld *self,
                    Item                *item)
{
	GHashTableIter it;
	gpointer       value;

	g_hash_table_iter_init (&it, self->bodies);
	while (g_hash_table_iter_next (&it, NULL, &value))
	{
		if (value == item)
			g_hash_table_iter_remove (&it);
	}
}

/* ==========================================================================
 * GObject
 * ========================================================================== */

static void
lrg_destruction_world_dispose (GObject *object)
{
	LrgDestructionWorld *self = LRG_DESTRUCTION_WORLD (object);

	if (self->contact_handler != 0 && self->dynamics != NULL)
		g_signal_handler_disconnect (self->dynamics, self->contact_handler);
	self->contact_handler = 0;

	/* detach in reverse registration order */
	if (self->items != NULL)
	{
		while (self->items->len > 0)
			lrg_destruction_world_remove (self, ((Item *) g_ptr_array_index (self->items, self->items->len - 1))->destructible);
	}
	g_clear_object (&self->debris);
	g_clear_object (&self->dynamics);
	G_OBJECT_CLASS (lrg_destruction_world_parent_class)->dispose (object);
}

static void
lrg_destruction_world_finalize (GObject *object)
{
	LrgDestructionWorld *self = LRG_DESTRUCTION_WORLD (object);

	g_clear_pointer (&self->bodies, g_hash_table_unref);
	g_clear_pointer (&self->grid, g_hash_table_unref);
	g_clear_pointer (&self->oversized, g_ptr_array_unref);
	g_clear_pointer (&self->by_id, g_hash_table_unref);
	g_clear_pointer (&self->items, g_ptr_array_unref);
	g_clear_pointer (&self->queue, g_ptr_array_unref);
	g_clear_pointer (&self->log, g_ptr_array_unref);
	G_OBJECT_CLASS (lrg_destruction_world_parent_class)->finalize (object);
}

static void
lrg_destruction_world_get_property (GObject    *object,
                                    guint       prop_id,
                                    GValue     *value,
                                    GParamSpec *pspec)
{
	LrgDestructionWorld *self = LRG_DESTRUCTION_WORLD (object);

	switch (prop_id)
	{
	case PROP_DYNAMICS:          g_value_set_object (value, self->dynamics); break;
	case PROP_CONTACT_DAMAGE:    g_value_set_boolean (value, self->contact_damage); break;
	case PROP_CONTACT_THRESHOLD: g_value_set_double (value, self->contact_threshold); break;
	case PROP_CONTACT_SCALE:     g_value_set_double (value, self->contact_scale); break;
	case PROP_CONTACT_RADIUS:    g_value_set_double (value, self->contact_radius); break;
	case PROP_EVENT_BUDGET:      g_value_set_uint (value, self->event_budget); break;
	case PROP_RECORDING:         g_value_set_boolean (value, self->recording); break;
	case PROP_CELL_SIZE:         g_value_set_double (value, self->cell_size); break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

/* reindex_all:
 * Rebuilds the grid (after a cell size change). */
static void
reindex_all (LrgDestructionWorld *self)
{
	guint i;

	g_hash_table_remove_all (self->grid);
	g_ptr_array_set_size (self->oversized, 0);
	for (i = 0; i < self->items->len; i++)
		index_insert (self, g_ptr_array_index (self->items, i));
}

static void
lrg_destruction_world_set_property (GObject      *object,
                                    guint         prop_id,
                                    const GValue *value,
                                    GParamSpec   *pspec)
{
	LrgDestructionWorld *self = LRG_DESTRUCTION_WORLD (object);

	switch (prop_id)
	{
	case PROP_DYNAMICS:
		lrg_destruction_world_set_dynamics (self, g_value_get_object (value));
		break;
	case PROP_CONTACT_DAMAGE:
		self->contact_damage = g_value_get_boolean (value);
		update_contact_handler (self);
		break;
	case PROP_CONTACT_THRESHOLD:
		self->contact_threshold = g_value_get_double (value);
		break;
	case PROP_CONTACT_SCALE:
		self->contact_scale = g_value_get_double (value);
		break;
	case PROP_CONTACT_RADIUS:
		self->contact_radius = g_value_get_double (value);
		break;
	case PROP_EVENT_BUDGET:
		self->event_budget = g_value_get_uint (value);
		break;
	case PROP_RECORDING:
		self->recording = g_value_get_boolean (value);
		break;
	case PROP_CELL_SIZE:
		self->cell_size = g_value_get_double (value);
		reindex_all (self);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_destruction_world_class_init (LrgDestructionWorldClass *klass)
{
	GObjectClass *object_class = G_OBJECT_CLASS (klass);

	object_class->dispose = lrg_destruction_world_dispose;
	object_class->finalize = lrg_destruction_world_finalize;
	object_class->get_property = lrg_destruction_world_get_property;
	object_class->set_property = lrg_destruction_world_set_property;

	/**
	 * LrgDestructionWorld:dynamics:
	 *
	 * The 3D physics world debris lives in.
	 *
	 * Since: 0.16
	 */
	properties[PROP_DYNAMICS] =
		g_param_spec_object ("dynamics", "Dynamics", "Dynamics world",
		                     LRG_TYPE_DYNAMICS_WORLD,
		                     G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

	/**
	 * LrgDestructionWorld:contact-damage:
	 *
	 * Whether hard contacts on bound bodies queue impact events.
	 *
	 * Since: 0.16
	 */
	properties[PROP_CONTACT_DAMAGE] =
		g_param_spec_boolean ("contact-damage", "Contact damage", "Contacts become impacts", TRUE,
		                      G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

	/**
	 * LrgDestructionWorld:contact-threshold:
	 *
	 * The normal impulse in N·s a contact needs to become an impact.
	 *
	 * Since: 0.16
	 */
	properties[PROP_CONTACT_THRESHOLD] =
		g_param_spec_double ("contact-threshold", "Contact threshold", "N·s", 0.0, G_MAXDOUBLE, 50.0,
		                     G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

	/**
	 * LrgDestructionWorld:contact-scale:
	 *
	 * Times the damage contacts do: their impulse is taken by it before it is held
	 * against #LrgDestructionWorld:contact-threshold.  Bodies that weigh what they are
	 * made of hit as hard as they are heavy; this makes them more or less harmful.
	 *
	 * Since: 0.38
	 */
	properties[PROP_CONTACT_SCALE] =
		g_param_spec_double ("contact-scale", "Contact scale", "Times the impulse of contacts", 0.0, 1e6, 1.0,
		                     G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

	/**
	 * LrgDestructionWorld:contact-radius:
	 *
	 * The radius in m of the impact events contacts make.
	 *
	 * Since: 0.16
	 */
	properties[PROP_CONTACT_RADIUS] =
		g_param_spec_double ("contact-radius", "Contact radius", "m", 0.001, 1000.0, 0.5,
		                     G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

	/**
	 * LrgDestructionWorld:event-budget:
	 *
	 * Queued events applied per step at most (0 = all).
	 *
	 * Since: 0.16
	 */
	properties[PROP_EVENT_BUDGET] =
		g_param_spec_uint ("event-budget", "Event budget", "Events per step", 0, G_MAXUINT, 0,
		                   G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

	/**
	 * LrgDestructionWorld:recording:
	 *
	 * Whether applied events are logged.
	 *
	 * Since: 0.16
	 */
	properties[PROP_RECORDING] =
		g_param_spec_boolean ("recording", "Recording", "Log applied events", FALSE,
		                      G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

	/**
	 * LrgDestructionWorld:cell-size:
	 *
	 * Edge length in m of the grid index's cells. Pick roughly the size
	 * of a typical destructible.
	 *
	 * Since: 0.16
	 */
	properties[PROP_CELL_SIZE] =
		g_param_spec_double ("cell-size", "Cell size", "m", 0.01, 1.0e6, 16.0,
		                     G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

	g_object_class_install_properties (object_class, N_PROPS, properties);

	/**
	 * LrgDestructionWorld::damaged:
	 * @self: the world
	 * @destructible: the destructible that changed
	 * @event: the event
	 * @result: what it did
	 *
	 * An event changed a destructible (energy absorbed, pieces damaged
	 * or removed, or a state change). Effects hook in here.
	 *
	 * Since: 0.16
	 */
	signals[SIGNAL_DAMAGED] =
		g_signal_new ("damaged", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST,
		              0, NULL, NULL, NULL, G_TYPE_NONE, 3,
		              LRG_TYPE_DESTRUCTIBLE,
		              LRG_TYPE_DAMAGE_EVENT | G_SIGNAL_TYPE_STATIC_SCOPE,
		              LRG_TYPE_DAMAGE_RESULT | G_SIGNAL_TYPE_STATIC_SCOPE);

	/**
	 * LrgDestructionWorld::state-changed:
	 * @self: the world
	 * @destructible: the destructible
	 * @old_state: its previous #LrgDestructibleState
	 * @new_state: its new #LrgDestructibleState
	 *
	 * A registered destructible changed state.
	 *
	 * Since: 0.16
	 */
	signals[SIGNAL_STATE_CHANGED] =
		g_signal_new ("state-changed", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST,
		              0, NULL, NULL, NULL, G_TYPE_NONE, 3,
		              LRG_TYPE_DESTRUCTIBLE, LRG_TYPE_DESTRUCTIBLE_STATE, LRG_TYPE_DESTRUCTIBLE_STATE);

	/**
	 * LrgDestructionWorld::debris-spawned:
	 * @self: the world
	 * @destructible: where the piece came from
	 * @body_id: the piece's dynamics body
	 * @volume: its volume
	 * @piece_id: its id in the debris manager
	 *
	 * A loose piece was registered with the debris manager.
	 *
	 * Since: 0.16
	 */
	signals[SIGNAL_DEBRIS_SPAWNED] =
		g_signal_new ("debris-spawned", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST,
		              0, NULL, NULL, NULL, G_TYPE_NONE, 4,
		              LRG_TYPE_DESTRUCTIBLE, G_TYPE_UINT, G_TYPE_DOUBLE, G_TYPE_UINT);

	/**
	 * LrgDestructionWorld::event-applied:
	 * @self: the world
	 * @event: the event, stamped with its tick
	 * @changed: how many destructibles it changed
	 *
	 * An event was delivered (also when it changed nothing). Network
	 * code sends the event's bytes from here.
	 *
	 * Since: 0.16
	 */
	signals[SIGNAL_EVENT_APPLIED] =
		g_signal_new ("event-applied", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST,
		              0, NULL, NULL, NULL, G_TYPE_NONE, 2,
		              LRG_TYPE_DAMAGE_EVENT | G_SIGNAL_TYPE_STATIC_SCOPE, G_TYPE_UINT);
}

static void
lrg_destruction_world_init (LrgDestructionWorld *self)
{
	self->items = g_ptr_array_new_with_free_func (item_free);
	self->by_id = g_hash_table_new (g_str_hash, g_str_equal);
	self->grid = g_hash_table_new_full (g_int64_hash, g_int64_equal, g_free,
	                                    (GDestroyNotify) g_ptr_array_unref);
	self->oversized = g_ptr_array_new ();
	self->bodies = g_hash_table_new (g_direct_hash, g_direct_equal);
	self->queue = g_ptr_array_new_with_free_func ((GDestroyNotify) lrg_damage_event_free);
	self->log = g_ptr_array_new_with_free_func ((GDestroyNotify) lrg_damage_event_free);
	self->contact_damage = TRUE;
	self->contact_threshold = 50.0;
	self->contact_scale = 1.0;
	self->contact_radius = 0.5;
	self->cell_size = 16.0;
	self->debris = lrg_debris_manager_new ();
}

/* ==========================================================================
 * Contacts
 * ========================================================================== */

/* queue_contact_impact:
 * One impact event on @item from a contact, aimed along @dir. */
static void
queue_contact_impact (LrgDestructionWorld      *self,
                      const LrgDynamicsContact *c,
                      Item                     *item,
                      gdouble                   sign)
{
	g_autoptr(LrgDamageEvent) ev = NULL;
	gdouble pos[3];
	gdouble dir[3];
	guint64 h;
	guint   i;

	for (i = 0; i < 3; i++)
	{
		pos[i] = (gdouble) c->point[i];
		dir[i] = sign * (gdouble) c->normal[i];
	}
	ev = lrg_damage_event_new_impact (pos, dir, (gdouble) c->normal_impulse * self->contact_scale,
	                                  MAX ((gdouble) c->relative_speed, 0.1), self->contact_radius);
	if (ev == NULL)
		return;
	/* the seed names the pair and the tick: deterministic per contact */
	h = lrg_destruction_fnv1a (LRG_DESTRUCTION_FNV_BASIS, &c->body_a, sizeof (c->body_a));
	h = lrg_destruction_fnv1a (h, &c->body_b, sizeof (c->body_b));
	h = lrg_destruction_fnv1a (h, &self->tick, sizeof (self->tick));
	h = lrg_destruction_fnv1a (h, &sign, sizeof (sign));
	ev->seed = lrg_destruction_mix64 (h);
	/* the event goes through the normal queue so it reaches neighbours too */
	g_ptr_array_add (self->queue, g_steal_pointer (&ev));
	(void) item;
}

static void
on_contact_added (LrgDynamicsWorld   *dynamics,
                  LrgDynamicsContact *contact,
                  gpointer            user_data)
{
	LrgDestructionWorld *self = LRG_DESTRUCTION_WORLD (user_data);
	Item *a;
	Item *b;

	if (!self->contact_damage || contact->normal_impulse * self->contact_scale < self->contact_threshold)
		return;
	a = g_hash_table_lookup (self->bodies, GUINT_TO_POINTER (contact->body_a));
	b = g_hash_table_lookup (self->bodies, GUINT_TO_POINTER (contact->body_b));
	/* one event per contact: it is delivered by area, so it reaches both
	 * bodies when both are bound (two events would hit each twice). The
	 * normal points from A to B: aim into B when B is bound, into A when
	 * only A is. */
	if (b != NULL)
		queue_contact_impact (self, contact, b, 1.0);
	else if (a != NULL)
		queue_contact_impact (self, contact, a, -1.0);
}

/* update_contact_handler:
 * Connects to contact-added only while it can matter (the dynamics
 * world computes contact info only while someone listens). */
static void
update_contact_handler (LrgDestructionWorld *self)
{
	gboolean want = self->dynamics != NULL && self->contact_damage &&
	                g_hash_table_size (self->bodies) > 0;

	if (want && self->contact_handler == 0)
		self->contact_handler = g_signal_connect (self->dynamics, "contact-added",
		                                          G_CALLBACK (on_contact_added), self);
	else if (!want && self->contact_handler != 0)
	{
		if (self->dynamics != NULL)
			g_signal_handler_disconnect (self->dynamics, self->contact_handler);
		self->contact_handler = 0;
	}
}

/* ==========================================================================
 * Public API
 * ========================================================================== */

LrgDestructionWorld *
lrg_destruction_world_new (void)
{
	return g_object_new (LRG_TYPE_DESTRUCTION_WORLD, NULL);
}

void
lrg_destruction_world_set_dynamics (LrgDestructionWorld *self,
                                    LrgDynamicsWorld    *dynamics)
{
	g_return_if_fail (LRG_IS_DESTRUCTION_WORLD (self));
	g_return_if_fail (dynamics == NULL || LRG_IS_DYNAMICS_WORLD (dynamics));

	if (dynamics == self->dynamics)
		return;
	/* every destructible lets go of its bodies while the old world is
	 * still current (body ids belong to one dynamics world: kept, they
	 * would name unrelated bodies of the new one), the debris goes with
	 * the old world, then everything attaches again to the new one */
	{
		g_autoptr(GPtrArray) snap = g_ptr_array_new_with_free_func (g_object_unref);
		guint                i;

		for (i = 0; i < self->items->len; i++)
			g_ptr_array_add (snap, g_object_ref (((Item *) g_ptr_array_index (self->items, i))->destructible));
		for (i = 0; i < snap->len; i++)
			lrg_destructible_detach_private (g_ptr_array_index (snap, i), self);
		lrg_debris_manager_clear (self->debris);
		if (self->contact_handler != 0 && self->dynamics != NULL)
			g_signal_handler_disconnect (self->dynamics, self->contact_handler);
		self->contact_handler = 0;
		g_hash_table_remove_all (self->bodies);
		g_set_object (&self->dynamics, dynamics);
		lrg_debris_manager_set_dynamics (self->debris, dynamics);
		for (i = 0; i < snap->len; i++)
			lrg_destructible_attach_private (g_ptr_array_index (snap, i), self);
	}
	update_contact_handler (self);
	g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_DYNAMICS]);
}

LrgDynamicsWorld *
lrg_destruction_world_get_dynamics (LrgDestructionWorld *self)
{
	g_return_val_if_fail (LRG_IS_DESTRUCTION_WORLD (self), NULL);
	return self->dynamics;
}

LrgDebrisManager *
lrg_destruction_world_get_debris_manager (LrgDestructionWorld *self)
{
	g_return_val_if_fail (LRG_IS_DESTRUCTION_WORLD (self), NULL);
	return self->debris;
}

gboolean
lrg_destruction_world_add (LrgDestructionWorld  *self,
                           LrgDestructible      *destructible,
                           GError              **error)
{
	g_autofree gchar *id_copy = NULL;
	const gchar      *id;
	Item             *item;

	g_return_val_if_fail (LRG_IS_DESTRUCTION_WORLD (self), FALSE);
	g_return_val_if_fail (LRG_IS_DESTRUCTIBLE (destructible), FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

	id = lrg_destructible_get_destructible_id (destructible);
	if (id == NULL || *id == '\0')
	{
		g_set_error_literal (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_INVALID_ARGUMENT,
		                     "a destructible needs a non-empty id");
		return FALSE;
	}
	if (g_hash_table_contains (self->by_id, id))
	{
		g_set_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_DUPLICATE,
		             "a destructible with id '%s' is already registered", id);
		return FALSE;
	}

	id_copy = g_strdup (id);
	item = g_new0 (Item, 1);
	item->destructible = g_object_ref (destructible);
	item->id = g_strdup (id);
	item->serial = self->next_serial++;
	item->flat = lrg_destructible_get_dimension (destructible) == LRG_DESTRUCTION_DIMENSION_2D;
	lrg_destructible_get_bounds (destructible, item->bmin, item->bmax);
	g_ptr_array_add (self->items, item);
	g_hash_table_insert (self->by_id, item->id, item);
	index_insert (self, item);

	item->state_handler = g_signal_connect (destructible, "state-changed",
	                                        G_CALLBACK (on_item_state_changed), self);
	item->debris_handler = g_signal_connect (destructible, "debris-spawned",
	                                         G_CALLBACK (on_item_debris), self);
	lrg_destructible_attach_private (destructible, self);
	/* the attach hook may have built geometry: read the bounds again (look
	 * the item up anew: a handler may have removed it meanwhile) */
	item = g_hash_table_lookup (self->by_id, id_copy);
	if (item != NULL && item->destructible == destructible)
		refresh_bounds (self, item);
	return TRUE;
}

gboolean
lrg_destruction_world_remove (LrgDestructionWorld *self,
                              LrgDestructible     *destructible)
{
	Item *item;

	g_return_val_if_fail (LRG_IS_DESTRUCTION_WORLD (self), FALSE);
	g_return_val_if_fail (LRG_IS_DESTRUCTIBLE (destructible), FALSE);

	item = g_hash_table_lookup (self->by_id, lrg_destructible_get_destructible_id (destructible));
	if (item == NULL || item->destructible != destructible)
		return FALSE;

	lrg_destructible_detach_private (destructible, self);
	unbind_item_bodies (self, item);
	update_contact_handler (self);
	index_remove (self, item);
	g_hash_table_remove (self->by_id, item->id);
	g_ptr_array_remove (self->items, item);   /* frees the item */
	return TRUE;
}

guint
lrg_destruction_world_get_count (LrgDestructionWorld *self)
{
	g_return_val_if_fail (LRG_IS_DESTRUCTION_WORLD (self), 0);
	return self->items->len;
}

LrgDestructible *
lrg_destruction_world_get_nth (LrgDestructionWorld *self,
                               guint                index)
{
	g_return_val_if_fail (LRG_IS_DESTRUCTION_WORLD (self), NULL);

	if (index >= self->items->len)
		return NULL;
	return ((Item *) g_ptr_array_index (self->items, index))->destructible;
}

LrgDestructible *
lrg_destruction_world_lookup (LrgDestructionWorld *self,
                              const gchar         *id)
{
	Item *item;

	g_return_val_if_fail (LRG_IS_DESTRUCTION_WORLD (self), NULL);
	g_return_val_if_fail (id != NULL, NULL);

	item = g_hash_table_lookup (self->by_id, id);
	return item != NULL ? item->destructible : NULL;
}

void
lrg_destruction_world_refresh_private (LrgDestructionWorld *world,
                                       LrgDestructible     *destructible)
{
	Item *item;

	g_return_if_fail (LRG_IS_DESTRUCTION_WORLD (world));
	item = g_hash_table_lookup (world->by_id, lrg_destructible_get_destructible_id (destructible));
	if (item != NULL && item->destructible == destructible)
		refresh_bounds (world, item);
}

GPtrArray *
lrg_destruction_world_query_box (LrgDestructionWorld *self,
                                 const gdouble       *min,
                                 const gdouble       *max)
{
	g_autoptr(GPtrArray) items = NULL;
	GPtrArray *out;
	guint      i;

	g_return_val_if_fail (LRG_IS_DESTRUCTION_WORLD (self), NULL);
	g_return_val_if_fail (min != NULL && max != NULL, NULL);

	items = query_items (self, min, max);
	out = g_ptr_array_sized_new (items->len);
	for (i = 0; i < items->len; i++)
		g_ptr_array_add (out, ((Item *) g_ptr_array_index (items, i))->destructible);
	return out;
}

/* snapshot_destructibles:
 * Every registered destructible, referenced, in registration order. */
static GPtrArray *
snapshot_destructibles (LrgDestructionWorld *self)
{
	GPtrArray *snap = g_ptr_array_new_full (self->items->len, g_object_unref);
	guint      i;

	for (i = 0; i < self->items->len; i++)
		g_ptr_array_add (snap, g_object_ref (((Item *) g_ptr_array_index (self->items, i))->destructible));
	return snap;
}

/* deliver:
 * Applies a validated, tick-stamped event to everything it reaches. */
static guint
deliver (LrgDestructionWorld   *self,
         const LrgDamageEvent  *event,
         GError               **error)
{
	g_autoptr(GPtrArray) items = NULL;
	g_autoptr(GPtrArray) targets = NULL;
	gdouble emin[3];
	gdouble emax[3];
	guint   changed = 0;
	guint   i;

	lrg_damage_event_get_bounds (event, emin, emax);
	items = query_items (self, emin, emax);
	/* hold the destructibles themselves, referenced: a handler may remove
	 * any of them (freeing its Item) while we deliver */
	targets = g_ptr_array_new_full (items->len, g_object_unref);
	for (i = 0; i < items->len; i++)
		g_ptr_array_add (targets, g_object_ref (((Item *) g_ptr_array_index (items, i))->destructible));
	g_clear_pointer (&items, g_ptr_array_unref);

	for (i = 0; i < targets->len; i++)
	{
		LrgDestructible  *d = g_ptr_array_index (targets, i);
		g_autoptr(GError) local = NULL;
		LrgDamageResult   result;
		Item             *item;

		/* skip destructibles removed by an earlier handler */
		item = g_hash_table_lookup (self->by_id, lrg_destructible_get_destructible_id (d));
		if (item == NULL || item->destructible != d)
			continue;
		if (!lrg_destructible_apply_damage (d, event, &result, &local))
		{
			/* report the first failure; the others still get the event */
			if (error != NULL && *error == NULL)
				g_propagate_error (error, g_steal_pointer (&local));
			continue;
		}
		if (lrg_damage_result_changed (&result))
		{
			changed++;
			/* the apply may have removed it too: look it up again */
			item = g_hash_table_lookup (self->by_id, lrg_destructible_get_destructible_id (d));
			if (item != NULL && item->destructible == d)
				refresh_bounds (self, item);
			g_signal_emit (self, signals[SIGNAL_DAMAGED], 0, d, event, &result);
		}
	}

	if (self->recording)
		g_ptr_array_add (self->log, lrg_damage_event_copy (event));
	g_signal_emit (self, signals[SIGNAL_EVENT_APPLIED], 0, event, changed);
	return changed;
}

guint
lrg_destruction_world_apply_damage (LrgDestructionWorld   *self,
                                    const LrgDamageEvent  *event,
                                    GError               **error)
{
	LrgDamageEvent stamped;

	g_return_val_if_fail (LRG_IS_DESTRUCTION_WORLD (self), 0);
	g_return_val_if_fail (event != NULL, 0);
	g_return_val_if_fail (error == NULL || *error == NULL, 0);

	if (!lrg_damage_event_validate (event, error))
		return 0;
	stamped = *event;
	stamped.tick = self->tick;
	return deliver (self, &stamped, error);
}

gboolean
lrg_destruction_world_queue_damage (LrgDestructionWorld   *self,
                                    const LrgDamageEvent  *event,
                                    GError               **error)
{
	g_return_val_if_fail (LRG_IS_DESTRUCTION_WORLD (self), FALSE);
	g_return_val_if_fail (event != NULL, FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

	if (!lrg_damage_event_validate (event, error))
		return FALSE;
	g_ptr_array_add (self->queue, lrg_damage_event_copy (event));
	return TRUE;
}

guint
lrg_destruction_world_get_pending_count (LrgDestructionWorld *self)
{
	g_return_val_if_fail (LRG_IS_DESTRUCTION_WORLD (self), 0);
	return self->queue->len;
}

void
lrg_destruction_world_step (LrgDestructionWorld *self,
                            gdouble              dt)
{
	g_autoptr(GPtrArray) batch = NULL;
	guint n;
	guint i;

	g_return_if_fail (LRG_IS_DESTRUCTION_WORLD (self));

	if (!isfinite (dt) || dt < 0.0)
		dt = 0.0;

	/* 1. queued events, oldest first, within the budget; events queued
	 * while these apply wait for the next step */
	n = self->queue->len;
	if (self->event_budget > 0 && n > self->event_budget)
		n = self->event_budget;
	if (n > 0)
	{
		batch = g_ptr_array_new_with_free_func ((GDestroyNotify) lrg_damage_event_free);
		for (i = 0; i < n; i++)
			g_ptr_array_add (batch, g_ptr_array_index (self->queue, i));
		/* steal the batch's entries out of the queue without freeing them */
		g_ptr_array_set_free_func (self->queue, NULL);
		g_ptr_array_remove_range (self->queue, 0, n);
		g_ptr_array_set_free_func (self->queue, (GDestroyNotify) lrg_damage_event_free);
		for (i = 0; i < batch->len; i++)
		{
			LrgDamageEvent *ev = g_ptr_array_index (batch, i);

			ev->tick = self->tick;
			deliver (self, ev, NULL);
		}
	}

	/* 2. time-based work of every destructible, in registration order
	 * (over a referenced snapshot: a step's signals may remove some) */
	{
		g_autoptr(GPtrArray) snap = snapshot_destructibles (self);

		for (i = 0; i < snap->len; i++)
		{
			LrgDestructible *d = g_ptr_array_index (snap, i);

			if (lrg_destruction_world_lookup (self, lrg_destructible_get_destructible_id (d)) == d)
				lrg_destructible_step (d, dt);
		}
	}
	for (i = 0; i < self->items->len; i++)
		refresh_bounds (self, g_ptr_array_index (self->items, i));

	/* 3. debris */
	lrg_debris_manager_update (self->debris, dt, self->has_viewer ? self->viewer : NULL);

	self->tick++;
}

guint64
lrg_destruction_world_get_tick (LrgDestructionWorld *self)
{
	g_return_val_if_fail (LRG_IS_DESTRUCTION_WORLD (self), 0);
	return self->tick;
}

void
lrg_destruction_world_set_viewer (LrgDestructionWorld *self,
                                  const gdouble       *position)
{
	g_return_if_fail (LRG_IS_DESTRUCTION_WORLD (self));

	if (position == NULL || !lrg_destruction_all_finite (position, 3))
	{
		self->has_viewer = FALSE;
		return;
	}
	memcpy (self->viewer, position, sizeof (self->viewer));
	self->has_viewer = TRUE;
}

void
lrg_destruction_world_bind_body (LrgDestructionWorld *self,
                                 guint                body_id,
                                 LrgDestructible     *destructible)
{
	Item *item;

	g_return_if_fail (LRG_IS_DESTRUCTION_WORLD (self));
	g_return_if_fail (LRG_IS_DESTRUCTIBLE (destructible));

	item = g_hash_table_lookup (self->by_id, lrg_destructible_get_destructible_id (destructible));
	g_return_if_fail (item != NULL && item->destructible == destructible);

	g_hash_table_replace (self->bodies, GUINT_TO_POINTER (body_id), item);
	update_contact_handler (self);
}

gboolean
lrg_destruction_world_unbind_body (LrgDestructionWorld *self,
                                   guint                body_id)
{
	gboolean removed;

	g_return_val_if_fail (LRG_IS_DESTRUCTION_WORLD (self), FALSE);

	removed = g_hash_table_remove (self->bodies, GUINT_TO_POINTER (body_id));
	update_contact_handler (self);
	return removed;
}

LrgDestructible *
lrg_destruction_world_get_body_owner (LrgDestructionWorld *self,
                                      guint                body_id)
{
	Item *item;

	g_return_val_if_fail (LRG_IS_DESTRUCTION_WORLD (self), NULL);

	item = g_hash_table_lookup (self->bodies, GUINT_TO_POINTER (body_id));
	return item != NULL ? item->destructible : NULL;
}

void
lrg_destruction_world_set_recording (LrgDestructionWorld *self,
                                     gboolean             recording)
{
	g_return_if_fail (LRG_IS_DESTRUCTION_WORLD (self));

	recording = !!recording;
	if (self->recording == recording)
		return;
	self->recording = recording;
	g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_RECORDING]);
}

GPtrArray *
lrg_destruction_world_get_log (LrgDestructionWorld *self)
{
	g_return_val_if_fail (LRG_IS_DESTRUCTION_WORLD (self), NULL);
	return self->log;
}

void
lrg_destruction_world_clear_log (LrgDestructionWorld *self)
{
	g_return_if_fail (LRG_IS_DESTRUCTION_WORLD (self));
	g_ptr_array_set_size (self->log, 0);
}

void
lrg_destruction_world_restore_all (LrgDestructionWorld *self)
{
	guint i;

	g_return_if_fail (LRG_IS_DESTRUCTION_WORLD (self));

	g_ptr_array_set_size (self->queue, 0);
	lrg_debris_manager_clear (self->debris);
	{
		g_autoptr(GPtrArray) snap = snapshot_destructibles (self);

		for (i = 0; i < snap->len; i++)
			lrg_destructible_restore (g_ptr_array_index (snap, i));
	}
	for (i = 0; i < self->items->len; i++)
		refresh_bounds (self, g_ptr_array_index (self->items, i));
	self->tick = 0;
}

guint64
lrg_destruction_world_checksum (LrgDestructionWorld *self)
{
	g_return_val_if_fail (LRG_IS_DESTRUCTION_WORLD (self), 0);
	return lrg_sim_stateful_checksum (LRG_SIM_STATEFUL (self));
}

/* ==========================================================================
 * LrgSimStateful
 *
 * tick, queued events (as wire records), the debris manager's state and
 * every destructible's state, each as a length-prefixed block in
 * registration order with its id.
 * ========================================================================== */

/* save_nested:
 * Writes @stateful's state as one data block. */
static void
save_nested (LrgStateBuffer *buffer,
             LrgSimStateful *stateful)
{
	g_autoptr(LrgStateBuffer) inner = lrg_state_buffer_new ();
	const guint8 *data;
	gsize         size = 0;

	lrg_sim_stateful_save_state (stateful, inner);
	data = lrg_state_buffer_get_data (inner, &size);
	lrg_state_buffer_write_data (buffer, data, size);
}

/* load_nested:
 * Loads @stateful from a data block. */
static gboolean
load_nested (GBytes          *block,
             LrgSimStateful  *stateful,
             GError         **error)
{
	g_autoptr(LrgStateBuffer) inner = lrg_state_buffer_new_from_bytes (block);

	return lrg_sim_stateful_load_state (stateful, inner, error);
}

/* corrupt_block:
 * A data block that is missing (a truncated buffer) or a null block (the
 * state buffer's NULL marker, never written by world_save_state): either
 * way the state is unusable. */
static gboolean
corrupt_block (LrgStateBuffer  *buffer,
               const gchar     *what,
               GError         **error)
{
	if (!lrg_state_buffer_check (buffer, error))
		return FALSE;
	g_set_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_CORRUPT,
	             "destruction world state: the %s block is missing", what);
	return FALSE;
}

static const gchar *
world_get_state_id (LrgSimStateful *stateful)
{
	return "destruction-world";
}

static void
world_save_state (LrgSimStateful *stateful,
                  LrgStateBuffer *buffer)
{
	LrgDestructionWorld *self = LRG_DESTRUCTION_WORLD (stateful);
	guint i;

	lrg_state_buffer_write_uint64 (buffer, self->tick);
	lrg_state_buffer_write_uint32 (buffer, self->queue->len);
	for (i = 0; i < self->queue->len; i++)
	{
		g_autoptr(GBytes) b = lrg_damage_event_to_bytes (g_ptr_array_index (self->queue, i));
		gsize             n = 0;
		gconstpointer     d = g_bytes_get_data (b, &n);

		lrg_state_buffer_write_data (buffer, d, n);
	}
	save_nested (buffer, LRG_SIM_STATEFUL (self->debris));
	lrg_state_buffer_write_uint32 (buffer, self->items->len);
	for (i = 0; i < self->items->len; i++)
	{
		Item *item = g_ptr_array_index (self->items, i);

		lrg_state_buffer_write_string (buffer, item->id);
		save_nested (buffer, LRG_SIM_STATEFUL (item->destructible));
	}
}

/* snapshot:
 * The current state of @stateful as bytes (to roll back a failed load). */
static GBytes *
snapshot (LrgSimStateful *stateful)
{
	g_autoptr(LrgStateBuffer) b = lrg_state_buffer_new ();

	lrg_sim_stateful_save_state (stateful, b);
	return lrg_state_buffer_to_bytes (b);
}

static gboolean
world_load_state (LrgSimStateful  *stateful,
                  LrgStateBuffer  *buffer,
                  GError         **error)
{
	LrgDestructionWorld  *self = LRG_DESTRUCTION_WORLD (stateful);
	g_autoptr(GPtrArray)  events = g_ptr_array_new_with_free_func ((GDestroyNotify) lrg_damage_event_free);
	g_autoptr(GPtrArray)  blocks = g_ptr_array_new_with_free_func ((GDestroyNotify) g_bytes_unref);
	g_autoptr(GPtrArray)  saved = g_ptr_array_new_with_free_func ((GDestroyNotify) g_bytes_unref);
	g_autoptr(GBytes)     debris_block = NULL;
	g_autoptr(GBytes)     debris_saved = NULL;
	guint64 tick;
	guint32 n_events;
	guint32 n_items;
	guint   i;

	/* --- read and check everything before touching anything --- */
	tick = lrg_state_buffer_read_uint64 (buffer);
	n_events = lrg_state_buffer_read_uint32 (buffer);
	if (!lrg_state_buffer_check (buffer, error))
		return FALSE;
	if (n_events > MAX_LOADED_EVENTS)
	{
		g_set_error_literal (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_CORRUPT,
		                     "destruction world state: impossible queue length");
		return FALSE;
	}
	for (i = 0; i < n_events; i++)
	{
		g_autoptr(GBytes) b = lrg_state_buffer_read_data (buffer);
		LrgDamageEvent   *ev;

		if (b == NULL)
			return corrupt_block (buffer, "queued event", error);
		ev = lrg_damage_event_new_from_bytes (b, error);
		if (ev == NULL)
			return FALSE;
		g_ptr_array_add (events, ev);
	}
	debris_block = lrg_state_buffer_read_data (buffer);
	if (debris_block == NULL)
		return corrupt_block (buffer, "debris manager", error);
	n_items = lrg_state_buffer_read_uint32 (buffer);
	if (!lrg_state_buffer_check (buffer, error))
		return FALSE;
	if (n_items != self->items->len)
	{
		g_set_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_CORRUPT,
		             "destruction world state has %u destructibles, the world has %u",
		             n_items, self->items->len);
		return FALSE;
	}
	for (i = 0; i < n_items; i++)
	{
		Item             *item = g_ptr_array_index (self->items, i);
		g_autofree gchar *id = lrg_state_buffer_read_string (buffer);
		GBytes           *block = lrg_state_buffer_read_data (buffer);

		if (!lrg_state_buffer_check (buffer, error))
		{
			g_clear_pointer (&block, g_bytes_unref);
			return FALSE;
		}
		if (block == NULL)
			return corrupt_block (buffer, "destructible", error);
		if (g_strcmp0 (id, item->id) != 0)
		{
			g_clear_pointer (&block, g_bytes_unref);
			g_set_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_CORRUPT,
			             "destruction world state: destructible %u is '%s', expected '%s'",
			             i, id != NULL ? id : "(none)", item->id);
			return FALSE;
		}
		g_ptr_array_add (blocks, block);
	}

	/* --- snapshot, then load; a failure puts every part back --- */
	debris_saved = snapshot (LRG_SIM_STATEFUL (self->debris));
	for (i = 0; i < n_items; i++)
		g_ptr_array_add (saved, snapshot (LRG_SIM_STATEFUL (((Item *) g_ptr_array_index (self->items, i))->destructible)));

	if (!load_nested (debris_block, LRG_SIM_STATEFUL (self->debris), error))
	{
		load_nested (debris_saved, LRG_SIM_STATEFUL (self->debris), NULL);
		return FALSE;
	}
	for (i = 0; i < n_items; i++)
	{
		Item *item = g_ptr_array_index (self->items, i);

		if (!load_nested (g_ptr_array_index (blocks, i), LRG_SIM_STATEFUL (item->destructible), error))
		{
			guint j;

			/* roll back in the load order: the debris records first, so
			 * owners that respawn bodies re-register them against it */
			load_nested (debris_saved, LRG_SIM_STATEFUL (self->debris), NULL);
			for (j = 0; j <= i; j++)
				load_nested (g_ptr_array_index (saved, j),
				             LRG_SIM_STATEFUL (((Item *) g_ptr_array_index (self->items, j))->destructible),
				             NULL);
			return FALSE;
		}
	}

	/* --- commit --- */
	g_ptr_array_set_size (self->queue, 0);
	for (i = 0; i < events->len; i++)
		g_ptr_array_add (self->queue, lrg_damage_event_copy (g_ptr_array_index (events, i)));
	self->tick = tick;
	for (i = 0; i < self->items->len; i++)
		refresh_bounds (self, g_ptr_array_index (self->items, i));
	return TRUE;
}

static void
lrg_destruction_world_sim_stateful_init (LrgSimStatefulInterface *iface)
{
	iface->get_state_id = world_get_state_id;
	iface->save_state = world_save_state;
	iface->load_state = world_load_state;
}

/* ==========================================================================
 * LrgSaveable: the simulation state as base64 under the key "state"
 * ========================================================================== */

static const gchar *
world_get_save_id (LrgSaveable *saveable)
{
	return "destruction-world";
}

static gboolean
world_save (LrgSaveable     *saveable,
            LrgSaveContext  *context,
            GError         **error)
{
	g_autoptr(LrgStateBuffer) b = lrg_state_buffer_new ();
	g_autofree gchar *text = NULL;
	const guint8 *data;
	gsize         size = 0;

	world_save_state (LRG_SIM_STATEFUL (saveable), b);
	data = lrg_state_buffer_get_data (b, &size);
	text = g_base64_encode (data, size);
	lrg_save_context_write_uint (context, "version", LRG_DESTRUCTION_FORMAT_VERSION);
	lrg_save_context_write_string (context, "state", text);
	return TRUE;
}

static gboolean
world_load (LrgSaveable     *saveable,
            LrgSaveContext  *context,
            GError         **error)
{
	g_autoptr(LrgStateBuffer) b = NULL;
	g_autofree guchar *data = NULL;
	const gchar       *text;
	gsize              size = 0;
	guint64            version;

	version = lrg_save_context_read_uint (context, "version", 0);
	if (version != LRG_DESTRUCTION_FORMAT_VERSION)
	{
		g_set_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_VERSION,
		             "saved destruction state version %" G_GUINT64_FORMAT " is not supported",
		             version);
		return FALSE;
	}
	text = lrg_save_context_read_string (context, "state", NULL);
	if (text == NULL)
	{
		g_set_error_literal (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_CORRUPT,
		                     "saved destruction state is missing");
		return FALSE;
	}
	data = g_base64_decode (text, &size);
	b = lrg_state_buffer_new_from_data (data, size);
	return world_load_state (LRG_SIM_STATEFUL (saveable), b, error);
}

static void
lrg_destruction_world_saveable_init (LrgSaveableInterface *iface)
{
	iface->get_save_id = world_get_save_id;
	iface->save = world_save;
	iface->load = world_load;
}
