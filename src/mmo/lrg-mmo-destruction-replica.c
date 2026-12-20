/* lrg-mmo-destruction-replica.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgMmoDestructionReplica: validates a server page completely, then
 * applies its removals, damage events and snapshots to the client's
 * destruction world, all or nothing, and records the revisions. A
 * snapshot that arrives in parts (0.24.1) is kept in a bounded buffer
 * and loaded, whole, with its last part; until then it changes nothing.
 * Up to max-open-transfers such buffers exist at once (0.25.1), one per
 * slot the server names, and they can outlive a reset so that a
 * reconnecting client goes on with what it has.
 */

#include <string.h>

#include "lrg-mmo-destruction-replica.h"
#include "lrg-mmo-destruction-replicator.h"
#include "../lrg-log.h"
#include "../replay/lrg-sim-stateful.h"
#include "../replay/lrg-state-buffer.h"

/* longest zone id */
#define MAX_ZONE_LENGTH (128)
/* most updates, removals and events per update a page may carry */
#define MAX_PAGE_ENTRIES (65536)
/* the range of max-open-transfers */
#define MAX_OPEN_TRANSFERS (32)
/* 64-bit FNV-1a */
#define FNV_BASIS (G_GUINT64_CONSTANT (0xcbf29ce484222325))
#define FNV_PRIME (G_GUINT64_CONSTANT (0x100000001b3))

/* a snapshot that is arriving in parts. At most one per slot and one
 * per destructible */
typedef struct
{
	gchar      *id;
	guint       slot;                 /* the server's name for the transfer */
	gboolean    keep;                 /* during a commit: a part of the page continues it */
	guint64     revision;
	guint64     tick;
	guint64     total;
	guint64     checksum;             /* FNV-1a of the whole snapshot */
	GByteArray *data;                 /* the bytes received so far, in order */
} Incoming;

/* one checked update of the page being applied */
typedef struct
{
	gchar           *id;
	LrgDestructible *destructible;    /* referenced */
	gboolean         snapshot;
	guint64          revision;
	GPtrArray       *events;          /* LrgDamageEvent*, for an events update */
	GBytes          *state;           /* for a snapshot */
	GBytes          *backup;          /* the destructible's state before the page */

	/* a part of a snapshot (kind 2). The last part also is a snapshot:
	 * @state holds the assembled bytes */
	gboolean         part;
	gboolean         part_last;
	guint64          part_tick;
	guint64          part_offset;
	guint64          part_total;
	guint64          part_checksum;
	guint            part_slot;
	Incoming        *part_incoming;   /* the open transfer it continues (borrowed), or NULL */
	GBytes          *part_data;       /* this part's slice */
} Update;

/* one damage the page did, reported after the page is in */
typedef struct
{
	LrgDestructible *destructible;    /* borrowed from its Update */
	LrgDamageEvent  *event;           /* borrowed from its Update */
	LrgDamageResult  result;
} Applied;

struct _LrgMmoDestructionReplica
{
	GObject              parent_instance;

	LrgDestructionWorld *world;
	gchar               *zone;
	GHashTable          *revisions;       /* id -> guint64* */
	guint64              last_sequence;
	guint64              server_tick;
	guint                max_snapshot_bytes;
	guint                max_split_snapshot_bytes;
	guint                max_open_transfers;
	GPtrArray           *incoming;        /* Incoming*: the open transfers in parts, by slot */

	guint64              pages_applied;
	guint64              events_applied;
	guint64              snapshots_applied;
	guint64              pages_rejected;
};

G_DEFINE_FINAL_TYPE (LrgMmoDestructionReplica, lrg_mmo_destruction_replica, G_TYPE_OBJECT)

enum
{
	PROP_0,
	PROP_WORLD,
	PROP_ZONE,
	PROP_MAX_SNAPSHOT_BYTES,
	PROP_MAX_SPLIT_SNAPSHOT_BYTES,
	PROP_MAX_OPEN_TRANSFERS,
	N_PROPS
};

static GParamSpec *properties[N_PROPS];

enum
{
	SIGNAL_DAMAGED,
	SIGNAL_SNAPSHOT_APPLIED,
	SIGNAL_REMOVED,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

/* fnv1a:
 * 64-bit FNV-1a of @len bytes (the checksum of an update's payload). */
static guint64
fnv1a (const guint8 *data,
       gsize         len)
{
	guint64 h = FNV_BASIS;
	gsize   i;

	for (i = 0; i < len; i++)
	{
		h ^= (guint64) data[i];
		h *= FNV_PRIME;
	}
	return h;
}

static void
update_free (gpointer data)
{
	Update *update = data;

	g_free (update->id);
	g_clear_object (&update->destructible);
	g_clear_pointer (&update->events, g_ptr_array_unref);
	g_clear_pointer (&update->state, g_bytes_unref);
	g_clear_pointer (&update->backup, g_bytes_unref);
	g_clear_pointer (&update->part_data, g_bytes_unref);
	g_free (update);
}

static void
incoming_free (gpointer data)
{
	Incoming *incoming = data;

	g_free (incoming->id);
	g_byte_array_unref (incoming->data);
	g_free (incoming);
}

/* find_incoming:
 * The open transfer of @id, or NULL. */
static Incoming *
find_incoming (LrgMmoDestructionReplica *self,
               const gchar              *id)
{
	guint k;

	for (k = 0; k < self->incoming->len; k++)
	{
		Incoming *incoming = g_ptr_array_index (self->incoming, k);

		if (strcmp (incoming->id, id) == 0)
			return incoming;
	}
	return NULL;
}

/* drop_incoming:
 * Drops the open transfer of @id, if there is one. */
static void
drop_incoming (LrgMmoDestructionReplica *self,
               const gchar              *id)
{
	Incoming *incoming = find_incoming (self, id);

	if (incoming != NULL)
		g_ptr_array_remove (self->incoming, incoming);
}

static gint
compare_incoming_slot (gconstpointer a,
                       gconstpointer b)
{
	const Incoming *ia = *(Incoming *const *) a;
	const Incoming *ib = *(Incoming *const *) b;

	return (ia->slot > ib->slot) - (ia->slot < ib->slot);
}

/* read_le64:
 * A little-endian u64 at @p (unaligned). */
static guint64
read_le64 (const guint8 *p)
{
	guint64 v;

	memcpy (&v, p, 8);
	return GUINT64_FROM_LE (v);
}

/* current_revision:
 * The revision this replica holds for @id (0 = level-load state). */
static guint64
current_revision (LrgMmoDestructionReplica *self,
                  const gchar              *id)
{
	const guint64 *revision = g_hash_table_lookup (self->revisions, id);

	return revision != NULL ? *revision : 0;
}

/* ==========================================================================
 * GObject
 * ========================================================================== */

static void
lrg_mmo_destruction_replica_dispose (GObject *object)
{
	LrgMmoDestructionReplica *self = LRG_MMO_DESTRUCTION_REPLICA (object);

	g_clear_object (&self->world);
	G_OBJECT_CLASS (lrg_mmo_destruction_replica_parent_class)->dispose (object);
}

static void
lrg_mmo_destruction_replica_finalize (GObject *object)
{
	LrgMmoDestructionReplica *self = LRG_MMO_DESTRUCTION_REPLICA (object);

	g_hash_table_unref (self->revisions);
	g_ptr_array_unref (self->incoming);
	g_free (self->zone);
	G_OBJECT_CLASS (lrg_mmo_destruction_replica_parent_class)->finalize (object);
}

static void
lrg_mmo_destruction_replica_get_property (GObject    *object,
                                          guint       prop_id,
                                          GValue     *value,
                                          GParamSpec *pspec)
{
	LrgMmoDestructionReplica *self = LRG_MMO_DESTRUCTION_REPLICA (object);

	switch (prop_id)
	{
	case PROP_WORLD:              g_value_set_object (value, self->world); break;
	case PROP_ZONE:               g_value_set_string (value, self->zone); break;
	case PROP_MAX_SNAPSHOT_BYTES: g_value_set_uint (value, self->max_snapshot_bytes); break;
	case PROP_MAX_SPLIT_SNAPSHOT_BYTES: g_value_set_uint (value, self->max_split_snapshot_bytes); break;
	case PROP_MAX_OPEN_TRANSFERS: g_value_set_uint (value, self->max_open_transfers); break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_mmo_destruction_replica_set_property (GObject      *object,
                                          guint         prop_id,
                                          const GValue *value,
                                          GParamSpec   *pspec)
{
	LrgMmoDestructionReplica *self = LRG_MMO_DESTRUCTION_REPLICA (object);

	switch (prop_id)
	{
	case PROP_WORLD:
		self->world = g_value_dup_object (value);
		break;
	case PROP_ZONE:
		g_free (self->zone);
		self->zone = g_value_dup_string (value);
		break;
	case PROP_MAX_SNAPSHOT_BYTES:
		self->max_snapshot_bytes = g_value_get_uint (value);
		break;
	case PROP_MAX_SPLIT_SNAPSHOT_BYTES:
		self->max_split_snapshot_bytes = g_value_get_uint (value);
		break;
	case PROP_MAX_OPEN_TRANSFERS:
		{
			guint k;

			self->max_open_transfers = g_value_get_uint (value);
			/* what is kept in a slot that no longer exists goes */
			for (k = self->incoming->len; k > 0; k--)
				if (((const Incoming *) g_ptr_array_index (self->incoming, k - 1))->slot >= self->max_open_transfers)
					g_ptr_array_remove_index (self->incoming, k - 1);
		}
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_mmo_destruction_replica_class_init (LrgMmoDestructionReplicaClass *klass)
{
	GObjectClass *object_class = G_OBJECT_CLASS (klass);

	object_class->dispose = lrg_mmo_destruction_replica_dispose;
	object_class->finalize = lrg_mmo_destruction_replica_finalize;
	object_class->get_property = lrg_mmo_destruction_replica_get_property;
	object_class->set_property = lrg_mmo_destruction_replica_set_property;

	/**
	 * LrgMmoDestructionReplica:world:
	 *
	 * The client's destruction world.
	 *
	 * Since: 0.17
	 */
	properties[PROP_WORLD] =
		g_param_spec_object ("world", "World", "The client's destruction world",
		                     LRG_TYPE_DESTRUCTION_WORLD,
		                     G_PARAM_READWRITE | G_PARAM_CONSTRUCT_ONLY | G_PARAM_STATIC_STRINGS);

	/**
	 * LrgMmoDestructionReplica:zone:
	 *
	 * The zone id pages must carry.
	 *
	 * Since: 0.17
	 */
	properties[PROP_ZONE] =
		g_param_spec_string ("zone", "Zone", "Zone or instance id", NULL,
		                     G_PARAM_READWRITE | G_PARAM_CONSTRUCT_ONLY | G_PARAM_STATIC_STRINGS);

	/**
	 * LrgMmoDestructionReplica:max-snapshot-bytes:
	 *
	 * The largest snapshot in bytes a page may carry; a page with a
	 * larger one is refused. Keep it at least as large as the server's
	 * #LrgMmoDestructionReplicator:max-snapshot-bytes.
	 *
	 * Since: 0.17
	 */
	properties[PROP_MAX_SNAPSHOT_BYTES] =
		g_param_spec_uint ("max-snapshot-bytes", "Max snapshot bytes", "Largest snapshot accepted",
		                   1, LRG_MMO_DESTRUCTION_MAX_BUDGET - 1024, 8 * 1024 * 1024,
		                   G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

	/**
	 * LrgMmoDestructionReplica:max-split-snapshot-bytes:
	 *
	 * The largest snapshot in bytes that may arrive in parts
	 * (%LRG_MMO_DESTRUCTION_UPDATE_SNAPSHOT_PART); a part that declares
	 * a larger total is refused with its page. This is the most the
	 * replica keeps of one snapshot that is not complete; it keeps up to
	 * #LrgMmoDestructionReplica:max-open-transfers of them (1 by
	 * default). A value below
	 * #LrgMmoDestructionReplica:max-snapshot-bytes acts as that value.
	 * Keep it at least as large as the server's
	 * #LrgMmoDestructionReplicator:max-split-snapshot-bytes.
	 *
	 * Since: 0.24
	 */
	properties[PROP_MAX_SPLIT_SNAPSHOT_BYTES] =
		g_param_spec_uint ("max-split-snapshot-bytes", "Max split snapshot bytes",
		                   "Largest snapshot accepted in parts", 1, 1024 * 1024 * 1024, 64 * 1024 * 1024,
		                   G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

	/**
	 * LrgMmoDestructionReplica:max-open-transfers:
	 *
	 * How many snapshots may be arriving in parts at the same time. A
	 * part names its transfer's slot (always 0 in a page of version
	 * %LRG_MMO_DESTRUCTION_PROTOCOL_VERSION_PARTS); a page with a part
	 * in a slot at or above this value is refused. Together with
	 * #LrgMmoDestructionReplica:max-split-snapshot-bytes it bounds what
	 * the replica keeps of incomplete snapshots (the product of the
	 * two), which is why the default is 1. Send the value to the server
	 * with the protocol version
	 * (lrg_mmo_destruction_replicator_set_viewer_protocol()): the server
	 * then opens no more transfers than the client keeps. Lowering it
	 * drops what is kept in the slots that go.
	 *
	 * Since: 0.25
	 */
	properties[PROP_MAX_OPEN_TRANSFERS] =
		g_param_spec_uint ("max-open-transfers", "Max open transfers",
		                   "Snapshots that may arrive in parts at once", 1, MAX_OPEN_TRANSFERS, 1,
		                   G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

	g_object_class_install_properties (object_class, N_PROPS, properties);

	/**
	 * LrgMmoDestructionReplica::damaged:
	 * @self: the replica
	 * @destructible: the destructible an event of a page changed
	 * @event: the event
	 * @result: what it did
	 *
	 * A replicated damage event was applied to a destructible. Events
	 * applied by the replica go to one destructible directly, so the
	 * world's own #LrgDestructionWorld::damaged is not emitted for them:
	 * connect effects (dust, sound, decals) here.
	 *
	 * Since: 0.17
	 */
	signals[SIGNAL_DAMAGED] =
		g_signal_new ("damaged", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST,
		              0, NULL, NULL, NULL, G_TYPE_NONE, 3,
		              LRG_TYPE_DESTRUCTIBLE,
		              LRG_TYPE_DAMAGE_EVENT | G_SIGNAL_TYPE_STATIC_SCOPE,
		              LRG_TYPE_DAMAGE_RESULT | G_SIGNAL_TYPE_STATIC_SCOPE);

	/**
	 * LrgMmoDestructionReplica::snapshot-applied:
	 * @self: the replica
	 * @destructible: the destructible whose state was replaced
	 * @revision: the server revision it is at now
	 *
	 * A snapshot replaced a destructible's state. Rebuild whatever was
	 * derived from the old state (meshes, decals, navigation).
	 *
	 * Since: 0.17
	 */
	signals[SIGNAL_SNAPSHOT_APPLIED] =
		g_signal_new ("snapshot-applied", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST,
		              0, NULL, NULL, NULL, G_TYPE_NONE, 2,
		              LRG_TYPE_DESTRUCTIBLE, G_TYPE_UINT64);

	/**
	 * LrgMmoDestructionReplica::removed:
	 * @self: the replica
	 * @id: the id of a destructible that left the server's world
	 *
	 * The server removed a destructible. The replica forgot its
	 * revision; removing it from the client's world (when it is still
	 * there) is the handler's job.
	 *
	 * Since: 0.17
	 */
	signals[SIGNAL_REMOVED] =
		g_signal_new ("removed", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST,
		              0, NULL, NULL, NULL, G_TYPE_NONE, 1, G_TYPE_STRING);
}

static void
lrg_mmo_destruction_replica_init (LrgMmoDestructionReplica *self)
{
	self->revisions = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, g_free);
	self->max_snapshot_bytes = 8 * 1024 * 1024;
	self->max_split_snapshot_bytes = 64 * 1024 * 1024;
	self->max_open_transfers = 1;
	self->incoming = g_ptr_array_new_with_free_func (incoming_free);
}

/* ==========================================================================
 * Applying a page
 * ========================================================================== */

/* refuse:
 * Counts a refused page and sets the error. Always returns FALSE. */
static gboolean
refuse (LrgMmoDestructionReplica  *self,
        GError                   **error,
        gint                       code,
        const gchar               *format,
        ...) G_GNUC_PRINTF (4, 5);

static gboolean
refuse (LrgMmoDestructionReplica  *self,
        GError                   **error,
        gint                       code,
        const gchar               *format,
        ...)
{
	va_list args;

	self->pages_rejected++;
	if (error != NULL)
	{
		va_start (args, format);
		*error = g_error_new_valist (G_IO_ERROR, code, format, args);
		va_end (args);
		/* an expected failure path: debug, never a warning */
		lrg_debug (LRG_LOG_DOMAIN_DESTRUCTION, "destruction replica: page refused: %s", (*error)->message);
	}
	return FALSE;
}

/* save_destructible:
 * A destructible's whole snapshot as bytes: its own state and what it
 * keeps elsewhere (voxels, debris records), so a rollback puts those
 * back too. */
static GBytes *
save_destructible (LrgDestructible *destructible)
{
	return lrg_destructible_save_snapshot (destructible);
}

/* load_destructible:
 * Replaces a destructible's state with a snapshot (the destructible's
 * loader validates the bytes and changes nothing when it refuses). */
static gboolean
load_destructible (LrgDestructible  *destructible,
                   GBytes           *state,
                   GError          **error)
{
	return lrg_destructible_load_snapshot (destructible, state, error);
}

/* roll_back:
 * Puts the first @n updates' destructibles back as they were before the
 * page (those with a backup, i.e. those the apply loop reached). */
static void
roll_back (GPtrArray *updates,
           guint      n)
{
	guint i;

	for (i = 0; i < n; i++)
	{
		Update           *update = g_ptr_array_index (updates, i);
		g_autoptr(GError) local = NULL;

		if (update->backup == NULL)
			continue;
		if (!load_destructible (update->destructible, update->backup, &local))
			lrg_debug (LRG_LOG_DOMAIN_DESTRUCTION,
			           "destruction replica: '%s' did not take its own state back: %s",
			           update->id, local->message);
	}
}

/* check_update:
 * Validates one update of the page and turns it into an Update (parsed
 * events, the snapshot bytes, or a part of a snapshot checked against
 * the open transfer). Nothing is applied and nothing is kept. Returns
 * NULL with @error set (and the page counted as refused). */
static Update *
check_update (LrgMmoDestructionReplica  *self,
              GVariant                  *child,
              GHashTable                *seen,
              guint32                    version,
              GError                   **error)
{
	g_autoptr(GVariant) payload_v = NULL;
	g_autoptr(GBytes)   payload = NULL;
	Update             *update;
	LrgDestructible    *destructible;
	const gchar        *id = NULL;
	const guint8       *data;
	guchar              kind = 0;
	guint64             base = 0;
	guint64             revision = 0;
	guint64             check = 0;
	guint64             have;
	gsize               size = 0;

	g_variant_get (child, "(&syttt@ay)", &id, &kind, &base, &revision, &check, &payload_v);
	payload = g_variant_get_data_as_bytes (payload_v);
	data = g_bytes_get_data (payload, &size);

	if (*id == '\0' || strlen (id) > LRG_MMO_DESTRUCTION_MAX_ID_LENGTH)
	{
		refuse (self, error, G_IO_ERROR_INVALID_DATA, "an update has an empty or overlong id");
		return NULL;
	}
	if (!g_hash_table_add (seen, (gpointer) id))
	{
		refuse (self, error, G_IO_ERROR_INVALID_DATA, "'%s' appears twice in one page", id);
		return NULL;
	}
	destructible = lrg_destruction_world_lookup (self->world, id);
	if (destructible == NULL)
	{
		refuse (self, error, G_IO_ERROR_NOT_FOUND, "the world has no destructible '%s'", id);
		return NULL;
	}
	if (size == 0 || fnv1a (data, size) != check)
	{
		refuse (self, error, G_IO_ERROR_INVALID_DATA, "the payload of '%s' is empty or fails its checksum", id);
		return NULL;
	}
	have = current_revision (self, id);

	if (kind == LRG_MMO_DESTRUCTION_UPDATE_SNAPSHOT)
	{
		/* a snapshot replaces the state: it only has to be newer */
		if (base != 0 || revision <= have)
		{
			refuse (self, error, G_IO_ERROR_INVALID_DATA,
			        "the snapshot of '%s' (revision %" G_GUINT64_FORMAT ") is not newer than revision %" G_GUINT64_FORMAT,
			        id, revision, have);
			return NULL;
		}
		if (size > self->max_snapshot_bytes)
		{
			refuse (self, error, G_IO_ERROR_INVALID_DATA,
			        "the snapshot of '%s' is %" G_GSIZE_FORMAT " bytes (limit %u)",
			        id, size, self->max_snapshot_bytes);
			return NULL;
		}
		update = g_new0 (Update, 1);
		update->id = g_strdup (id);
		update->destructible = g_object_ref (destructible);
		update->snapshot = TRUE;
		update->revision = revision;
		update->state = g_bytes_ref (payload);
		return update;
	}
	if (kind == LRG_MMO_DESTRUCTION_UPDATE_EVENTS)
	{
		gsize n = size / LRG_DAMAGE_EVENT_BYTES;
		gsize i;

		/* events continue exactly where this replica stands; each event
		 * advanced the server's revision by at least one */
		if (size % LRG_DAMAGE_EVENT_BYTES != 0 || n > MAX_PAGE_ENTRIES)
		{
			refuse (self, error, G_IO_ERROR_INVALID_DATA, "the events of '%s' have an impossible size", id);
			return NULL;
		}
		if (base != have || revision <= base || revision - base < n)
		{
			refuse (self, error, G_IO_ERROR_INVALID_DATA,
			        "the events of '%s' start at revision %" G_GUINT64_FORMAT " and end at %" G_GUINT64_FORMAT
			        ", this replica is at %" G_GUINT64_FORMAT,
			        id, base, revision, have);
			return NULL;
		}
		update = g_new0 (Update, 1);
		update->id = g_strdup (id);
		update->destructible = g_object_ref (destructible);
		update->revision = revision;
		update->events = g_ptr_array_new_with_free_func ((GDestroyNotify) lrg_damage_event_free);
		for (i = 0; i < n; i++)
		{
			g_autoptr(GBytes) record = g_bytes_new_from_bytes (payload, i * LRG_DAMAGE_EVENT_BYTES,
			                                                   LRG_DAMAGE_EVENT_BYTES);
			g_autoptr(GError) local = NULL;
			LrgDamageEvent   *event = lrg_damage_event_new_from_bytes (record, &local);

			if (event == NULL)
			{
				refuse (self, error, G_IO_ERROR_INVALID_DATA, "event %" G_GSIZE_FORMAT " of '%s' is invalid: %s",
				        i, id, local->message);
				update_free (update);
				return NULL;
			}
			g_ptr_array_add (update->events, event);
		}
		return update;
	}
	if (kind == LRG_MMO_DESTRUCTION_UPDATE_SNAPSHOT_PART &&
	    (version == LRG_MMO_DESTRUCTION_PROTOCOL_VERSION_PARTS ||
	     version == LRG_MMO_DESTRUCTION_PROTOCOL_VERSION_TRANSFERS))
	{
		Incoming       *incoming = find_incoming (self, id);
		guint64         limit = (guint64) MAX (self->max_split_snapshot_bytes, self->max_snapshot_bytes);
		guint32         magic = 0;
		guint32         flags = 0;
		guint64         part_tick;
		guint64         offset;
		guint64         total;
		guint64         whole;
		guint64         len;

		/* the header, then at least one byte of the snapshot */
		if (size <= LRG_MMO_DESTRUCTION_PART_HEADER_BYTES)
		{
			refuse (self, error, G_IO_ERROR_INVALID_DATA, "the snapshot part of '%s' is too short", id);
			return NULL;
		}
		memcpy (&magic, data, 4);
		memcpy (&flags, data + 4, 4);
		part_tick = read_le64 (data + 8);
		offset = read_le64 (data + 16);
		total = read_le64 (data + 24);
		whole = read_le64 (data + 32);
		len = (guint64) size - LRG_MMO_DESTRUCTION_PART_HEADER_BYTES;
		/* the u32 after the magic is the transfer's slot. In a version 3
		 * page there is one transfer and the field is 0 (0.24.1 called it
		 * flags); in a version 4 page it must name a slot this replica
		 * has */
		flags = GUINT32_FROM_LE (flags);
		if (GUINT32_FROM_LE (magic) != LRG_MMO_DESTRUCTION_PART_MAGIC ||
		    (version == LRG_MMO_DESTRUCTION_PROTOCOL_VERSION_PARTS && flags != 0))
		{
			refuse (self, error, G_IO_ERROR_INVALID_DATA, "the snapshot part of '%s' has a bad header", id);
			return NULL;
		}
		if (flags >= self->max_open_transfers)
		{
			refuse (self, error, G_IO_ERROR_INVALID_DATA,
			        "the snapshot part of '%s' is in slot %u; this replica keeps %u transfers",
			        id, flags, self->max_open_transfers);
			return NULL;
		}
		/* the bound on what is kept: checked on every part, before any
		 * byte is stored */
		if (total == 0 || total > limit)
		{
			refuse (self, error, G_IO_ERROR_INVALID_DATA,
			        "the snapshot of '%s' arriving in parts is %" G_GUINT64_FORMAT " bytes (limit %" G_GUINT64_FORMAT ")",
			        id, total, limit);
			return NULL;
		}
		if (offset >= total || len > total - offset)
		{
			refuse (self, error, G_IO_ERROR_INVALID_DATA, "the snapshot part of '%s' lies outside its snapshot", id);
			return NULL;
		}
		/* like a snapshot: it replaces the state, so it has to be newer */
		if (base != 0 || revision <= have)
		{
			refuse (self, error, G_IO_ERROR_INVALID_DATA,
			        "the snapshot part of '%s' (revision %" G_GUINT64_FORMAT ") is not newer than revision %" G_GUINT64_FORMAT,
			        id, revision, have);
			return NULL;
		}
		/* a part at offset 0 starts a transfer (and drops what was open
		 * in its slot or for its destructible: the server gave that up).
		 * Any other must continue the open transfer of this destructible
		 * exactly where it stands: no other revision, tick, size or
		 * checksum, no gap, no overlap, no part twice. Its slot may
		 * differ from the one the bytes arrived in: after a reconnect
		 * the server numbers its transfers anew */
		if (offset != 0 &&
		    (incoming == NULL || incoming->revision != revision ||
		     incoming->tick != part_tick || incoming->total != total || incoming->checksum != whole ||
		     (guint64) incoming->data->len != offset))
		{
			refuse (self, error, G_IO_ERROR_INVALID_DATA,
			        "the snapshot part of '%s' at offset %" G_GUINT64_FORMAT " does not continue the open transfer",
			        id, offset);
			return NULL;
		}
		update = g_new0 (Update, 1);
		update->id = g_strdup (id);
		update->destructible = g_object_ref (destructible);
		update->revision = revision;
		update->part = TRUE;
		update->part_tick = part_tick;
		update->part_offset = offset;
		update->part_total = total;
		update->part_checksum = whole;
		update->part_slot = flags;
		update->part_incoming = offset != 0 ? incoming : NULL;
		update->part_data = g_bytes_new_from_bytes (payload, LRG_MMO_DESTRUCTION_PART_HEADER_BYTES, (gsize) len);
		if (offset + len == total)
		{
			/* the last part: put the snapshot together and check it
			 * against the checksum every part named. From here on it is
			 * a snapshot like any other */
			GByteArray *all = g_byte_array_sized_new ((guint) total);

			if (offset != 0)
				g_byte_array_append (all, incoming->data->data, incoming->data->len);
			g_byte_array_append (all, data + LRG_MMO_DESTRUCTION_PART_HEADER_BYTES, (guint) len);
			update->state = g_byte_array_free_to_bytes (all);
			update->part_last = TRUE;
			update->snapshot = TRUE;
			if (fnv1a (g_bytes_get_data (update->state, NULL), (gsize) total) != whole)
			{
				refuse (self, error, G_IO_ERROR_INVALID_DATA,
				        "the snapshot of '%s' put together from its parts fails its checksum", id);
				update_free (update);
				return NULL;
			}
		}
		return update;
	}
	refuse (self, error, G_IO_ERROR_INVALID_DATA, "'%s' has an unknown update kind %u", id, (guint) kind);
	return NULL;
}

gboolean
lrg_mmo_destruction_replica_apply_page (LrgMmoDestructionReplica  *self,
                                        GVariant                  *page,
                                        guint64                   *sequence,
                                        GError                   **error)
{
	g_autoptr(GVariant)   keep = NULL;
	g_autoptr(GVariant)   updates_v = NULL;
	g_autoptr(GVariant)   removals_v = NULL;
	g_autoptr(GPtrArray)  updates = NULL;
	g_autoptr(GHashTable) seen = NULL;
	g_autoptr(GArray)     applied = NULL;
	const gchar          *zone = NULL;
	guint32               version = 0;
	guint64               page_sequence = 0;
	guint64               server_tick = 0;
	gsize                 n_updates;
	gsize                 n_removals;
	gsize                 i;
	guint                 n_parts = 0;
	guint32               slots_seen = 0;
	guint                 k;

	g_return_val_if_fail (LRG_IS_MMO_DESTRUCTION_REPLICA (self), FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

	if (sequence != NULL)
		*sequence = 0;
	if (self->world == NULL || page == NULL)
		return refuse (self, error, G_IO_ERROR_INVALID_DATA, "no page or no world");
	keep = g_variant_ref_sink (page);

	/* ---- 1. check everything; nothing changes in this part ---- */

	/* the right shape, in normal form: every offset, string and padding
	 * byte is where a well-formed page has it */
	if (!g_variant_is_of_type (page, G_VARIANT_TYPE (LRG_MMO_DESTRUCTION_PAGE_TYPE)) ||
	    !g_variant_is_normal_form (page))
		return refuse (self, error, G_IO_ERROR_INVALID_DATA, "the page is not a well-formed %s",
		               LRG_MMO_DESTRUCTION_PAGE_TYPE);
	g_variant_get (page, "(u&stt@a(sytttay)@as)", &version, &zone, &page_sequence, &server_tick,
	               &updates_v, &removals_v);
	/* version 3 is version 2 with exactly one snapshot-part update;
	 * version 4 is version 3 with one or more, each in a slot of its own */
	if (version != LRG_MMO_DESTRUCTION_PROTOCOL_VERSION && version != LRG_MMO_DESTRUCTION_PROTOCOL_VERSION_PARTS &&
	    version != LRG_MMO_DESTRUCTION_PROTOCOL_VERSION_TRANSFERS)
		return refuse (self, error, G_IO_ERROR_INVALID_DATA, "protocol version %u is not supported", version);
	if (strcmp (zone, self->zone) != 0)
		return refuse (self, error, G_IO_ERROR_INVALID_DATA, "the page is for another zone");
	if (page_sequence == 0)
		return refuse (self, error, G_IO_ERROR_INVALID_DATA, "the page has no sequence");
	n_updates = g_variant_n_children (updates_v);
	n_removals = g_variant_n_children (removals_v);
	if (n_updates > MAX_PAGE_ENTRIES || n_removals > MAX_PAGE_ENTRIES)
		return refuse (self, error, G_IO_ERROR_INVALID_DATA, "the page has too many entries");

	/* a page already applied (its acknowledgement was lost): done */
	if (page_sequence <= self->last_sequence)
	{
		if (sequence != NULL)
			*sequence = page_sequence;
		return TRUE;
	}

	seen = g_hash_table_new (g_str_hash, g_str_equal);
	for (i = 0; i < n_removals; i++)
	{
		const gchar *id = NULL;

		g_variant_get_child (removals_v, i, "&s", &id);
		if (*id == '\0' || strlen (id) > LRG_MMO_DESTRUCTION_MAX_ID_LENGTH || !g_hash_table_add (seen, (gpointer) id))
			return refuse (self, error, G_IO_ERROR_INVALID_DATA, "a removal is empty, overlong or repeated");
	}
	updates = g_ptr_array_new_with_free_func (update_free);
	for (i = 0; i < n_updates; i++)
	{
		g_autoptr(GVariant) child = g_variant_get_child_value (updates_v, i);
		Update             *update = check_update (self, child, seen, version, error);

		if (update == NULL)
			return FALSE;
		g_ptr_array_add (updates, update);
		if (!update->part)
			continue;
		/* version 3: one transfer is open at a time, so one part a page.
		 * Version 4: one part per slot (slots are below 32, checked with
		 * the part) */
		if (n_parts++ > 0 && version == LRG_MMO_DESTRUCTION_PROTOCOL_VERSION_PARTS)
			return refuse (self, error, G_IO_ERROR_INVALID_DATA, "the page carries more than one snapshot part");
		if ((slots_seen & ((guint32) 1 << update->part_slot)) != 0)
			return refuse (self, error, G_IO_ERROR_INVALID_DATA, "the page carries two snapshot parts in slot %u",
			               update->part_slot);
		slots_seen |= (guint32) 1 << update->part_slot;
	}
	/* versions 3 and 4 say "this page carries a snapshot part" and
	 * nothing else: without one it is not a page any server builds */
	if (version != LRG_MMO_DESTRUCTION_PROTOCOL_VERSION && n_parts == 0)
		return refuse (self, error, G_IO_ERROR_INVALID_DATA, "protocol version %u without a snapshot part", version);

	/* ---- 2. apply the updates; a failure puts everything back ---- */

	applied = g_array_new (FALSE, FALSE, sizeof (Applied));
	for (k = 0; k < updates->len; k++)
	{
		Update           *update = g_ptr_array_index (updates, k);
		g_autoptr(GError) local = NULL;
		gboolean          ok = TRUE;
		guint             e;

		/* a part that is not the last is only kept (in the commit below):
		 * it touches no destructible */
		if (update->part && !update->part_last)
			continue;
		update->backup = save_destructible (update->destructible);
		if (update->snapshot)
			ok = load_destructible (update->destructible, update->state, &local);
		/* each event goes to this one destructible only: the server
		 * already decided whom it reached, and sends it once per
		 * destructible it changed */
		for (e = 0; ok && update->events != NULL && e < update->events->len; e++)
		{
			Applied one;

			one.destructible = update->destructible;
			one.event = g_ptr_array_index (update->events, e);
			ok = lrg_destructible_apply_damage (update->destructible, one.event, &one.result, &local);
			if (ok)
				g_array_append_val (applied, one);
		}
		if (!ok)
		{
			roll_back (updates, k + 1);
			self->pages_rejected++;
			g_propagate_prefixed_error (error, g_steal_pointer (&local), "destructible '%s' refused the page: ",
			                            update->id);
			return FALSE;
		}
	}

	/* ---- 3. commit ---- */

	for (i = 0; i < n_removals; i++)
	{
		const gchar *id = NULL;

		g_variant_get_child (removals_v, i, "&s", &id);
		g_hash_table_remove (self->revisions, id);
		/* what arrived of its snapshot is of no use any more */
		drop_incoming (self, id);
	}
	if (n_parts != 0)
	{
		/* the page's parts decide what is kept. In two steps, so that
		 * the result does not depend on the order of the parts: first
		 * the transfers a part continues are marked; then every other
		 * transfer that sits in a slot a part names, or is of a
		 * destructible a part names, goes (the server gave it up and
		 * uses the slot, or starts that destructible's snapshot anew) */
		for (k = 0; k < updates->len; k++)
		{
			const Update *update = g_ptr_array_index (updates, k);

			if (update->part && update->part_incoming != NULL)
				update->part_incoming->keep = TRUE;
		}
		for (k = 0; k < updates->len; k++)
		{
			const Update *update = g_ptr_array_index (updates, k);
			guint         j;

			if (!update->part)
				continue;
			for (j = self->incoming->len; j > 0; j--)
			{
				const Incoming *incoming = g_ptr_array_index (self->incoming, j - 1);

				if (!incoming->keep && (incoming->slot == update->part_slot || strcmp (incoming->id, update->id) == 0))
					g_ptr_array_remove_index (self->incoming, j - 1);
			}
		}
	}
	for (k = 0; k < updates->len; k++)
	{
		const Update *update = g_ptr_array_index (updates, k);
		guint64      *revision;

		if (update->part && !update->part_last)
		{
			gsize         len = 0;
			const guint8 *slice = g_bytes_get_data (update->part_data, &len);

			Incoming     *incoming = update->part_incoming;

			/* keep the part: a first part opens the transfer (what it
			 * replaces went above), a later one extends it, in the slot
			 * the server has it in now */
			if (incoming == NULL)
			{
				incoming = g_new0 (Incoming, 1);
				incoming->id = g_strdup (update->id);
				incoming->revision = update->revision;
				incoming->tick = update->part_tick;
				incoming->total = update->part_total;
				incoming->checksum = update->part_checksum;
				incoming->data = g_byte_array_new ();
				g_ptr_array_add (self->incoming, incoming);
			}
			incoming->slot = update->part_slot;
			incoming->keep = FALSE;
			g_byte_array_append (incoming->data, slice, (guint) len);
			continue;
		}
		/* an update that changed the destructible (events, a snapshot,
		 * the last part) ends a transfer of it (a complete transfer of
		 * one part dropped what was in its slot above, as a first part
		 * does) */
		drop_incoming (self, update->id);
		revision = g_new (guint64, 1);
		*revision = update->revision;
		g_hash_table_replace (self->revisions, g_strdup (update->id), revision);
		if (update->snapshot)
			self->snapshots_applied++;
		else
			self->events_applied += update->events->len;
	}
	/* enumeration order: by slot */
	if (n_parts != 0)
		g_ptr_array_sort (self->incoming, compare_incoming_slot);
	self->last_sequence = page_sequence;
	self->server_tick = server_tick;
	self->pages_applied++;
	if (sequence != NULL)
		*sequence = page_sequence;

	/* ---- 4. tell the game, now that the page is in ---- */

	g_object_ref (self);
	for (i = 0; i < n_removals; i++)
	{
		const gchar *id = NULL;

		g_variant_get_child (removals_v, i, "&s", &id);
		g_signal_emit (self, signals[SIGNAL_REMOVED], 0, id);
	}
	{
		guint next = 0;

		/* in page order: a snapshot's signal, or its events' signals */
		for (k = 0; k < updates->len; k++)
		{
			const Update *update = g_ptr_array_index (updates, k);
			guint         e;

			if (update->part && !update->part_last)
				continue;
			if (update->snapshot)
			{
				g_signal_emit (self, signals[SIGNAL_SNAPSHOT_APPLIED], 0, update->destructible, update->revision);
				continue;
			}
			for (e = 0; e < update->events->len; e++, next++)
			{
				const Applied *one = &g_array_index (applied, Applied, next);

				if (lrg_damage_result_changed (&one->result))
					g_signal_emit (self, signals[SIGNAL_DAMAGED], 0, one->destructible, one->event, &one->result);
			}
		}
	}
	g_object_unref (self);
	return TRUE;
}

gboolean
lrg_mmo_destruction_replica_apply_bytes (LrgMmoDestructionReplica  *self,
                                         GBytes                    *bytes,
                                         guint64                   *sequence,
                                         GError                   **error)
{
	GVariant *page;

	g_return_val_if_fail (LRG_IS_MMO_DESTRUCTION_REPLICA (self), FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

	if (sequence != NULL)
		*sequence = 0;
	if (bytes == NULL)
		return refuse (self, error, G_IO_ERROR_INVALID_DATA, "no page bytes");
	/* untrusted: apply_page checks the normal form before reading */
	page = g_variant_new_from_bytes (G_VARIANT_TYPE (LRG_MMO_DESTRUCTION_PAGE_TYPE), bytes, FALSE);
	return lrg_mmo_destruction_replica_apply_page (self, page, sequence, error);
}

/* ==========================================================================
 * Public API: the rest
 * ========================================================================== */

LrgMmoDestructionReplica *
lrg_mmo_destruction_replica_new (LrgDestructionWorld *world,
                                 const gchar         *zone)
{
	g_return_val_if_fail (LRG_IS_DESTRUCTION_WORLD (world), NULL);

	if (zone == NULL || *zone == '\0' || strlen (zone) > MAX_ZONE_LENGTH || !g_utf8_validate (zone, -1, NULL))
		return NULL;
	return g_object_new (LRG_TYPE_MMO_DESTRUCTION_REPLICA, "world", world, "zone", zone, NULL);
}

LrgDestructionWorld *
lrg_mmo_destruction_replica_get_world (LrgMmoDestructionReplica *self)
{
	g_return_val_if_fail (LRG_IS_MMO_DESTRUCTION_REPLICA (self), NULL);
	return self->world;
}

const gchar *
lrg_mmo_destruction_replica_get_zone (LrgMmoDestructionReplica *self)
{
	g_return_val_if_fail (LRG_IS_MMO_DESTRUCTION_REPLICA (self), NULL);
	return self->zone;
}

guint64
lrg_mmo_destruction_replica_get_revision (LrgMmoDestructionReplica *self,
                                          const gchar              *id)
{
	g_return_val_if_fail (LRG_IS_MMO_DESTRUCTION_REPLICA (self), 0);
	g_return_val_if_fail (id != NULL, 0);
	return current_revision (self, id);
}

guint64
lrg_mmo_destruction_replica_get_last_sequence (LrgMmoDestructionReplica *self)
{
	g_return_val_if_fail (LRG_IS_MMO_DESTRUCTION_REPLICA (self), 0);
	return self->last_sequence;
}

guint64
lrg_mmo_destruction_replica_get_server_tick (LrgMmoDestructionReplica *self)
{
	g_return_val_if_fail (LRG_IS_MMO_DESTRUCTION_REPLICA (self), 0);
	return self->server_tick;
}

void
lrg_mmo_destruction_replica_reset (LrgMmoDestructionReplica *self)
{
	g_return_if_fail (LRG_IS_MMO_DESTRUCTION_REPLICA (self));

	g_hash_table_remove_all (self->revisions);
	g_ptr_array_set_size (self->incoming, 0);
	self->last_sequence = 0;
	self->server_tick = 0;
}

void
lrg_mmo_destruction_replica_reset_keeping_transfers (LrgMmoDestructionReplica *self)
{
	g_return_if_fail (LRG_IS_MMO_DESTRUCTION_REPLICA (self));

	/* the bytes of an incomplete snapshot do not depend on anything
	 * else this replica holds: they are a slice of a block that names
	 * itself (revision, tick, size, checksum) and is checked whole
	 * before it is loaded */
	g_hash_table_remove_all (self->revisions);
	self->last_sequence = 0;
	self->server_tick = 0;
}

guint
lrg_mmo_destruction_replica_get_protocol_version (LrgMmoDestructionReplica *self)
{
	g_return_val_if_fail (LRG_IS_MMO_DESTRUCTION_REPLICA (self), 0);
	return LRG_MMO_DESTRUCTION_PROTOCOL_VERSION_TRANSFERS;
}

guint
lrg_mmo_destruction_replica_get_n_transfers (LrgMmoDestructionReplica *self)
{
	g_return_val_if_fail (LRG_IS_MMO_DESTRUCTION_REPLICA (self), 0);
	return self->incoming->len;
}

gboolean
lrg_mmo_destruction_replica_get_transfer_info (LrgMmoDestructionReplica  *self,
                                               guint                      index,
                                               const gchar              **id,
                                               guint64                   *revision,
                                               guint64                   *tick,
                                               guint64                   *received,
                                               guint64                   *total,
                                               guint64                   *checksum)
{
	const Incoming *incoming;

	g_return_val_if_fail (LRG_IS_MMO_DESTRUCTION_REPLICA (self), FALSE);

	incoming = index < self->incoming->len ? g_ptr_array_index (self->incoming, index) : NULL;
	if (id != NULL)
		*id = incoming != NULL ? incoming->id : NULL;
	if (revision != NULL)
		*revision = incoming != NULL ? incoming->revision : 0;
	if (tick != NULL)
		*tick = incoming != NULL ? incoming->tick : 0;
	if (received != NULL)
		*received = incoming != NULL ? (guint64) incoming->data->len : 0;
	if (total != NULL)
		*total = incoming != NULL ? incoming->total : 0;
	if (checksum != NULL)
		*checksum = incoming != NULL ? incoming->checksum : 0;
	return incoming != NULL;
}

gboolean
lrg_mmo_destruction_replica_get_transfer (LrgMmoDestructionReplica  *self,
                                          const gchar              **id,
                                          guint64                   *received,
                                          guint64                   *total)
{
	g_return_val_if_fail (LRG_IS_MMO_DESTRUCTION_REPLICA (self), FALSE);

	/* the first open transfer (the one in the lowest slot): with the
	 * default of one transfer at a time, the open transfer */
	return lrg_mmo_destruction_replica_get_transfer_info (self, 0, id, NULL, NULL, received, total, NULL);
}

void
lrg_mmo_destruction_replica_get_counters (LrgMmoDestructionReplica *self,
                                          guint64                  *pages,
                                          guint64                  *events,
                                          guint64                  *snapshots,
                                          guint64                  *rejected)
{
	g_return_if_fail (LRG_IS_MMO_DESTRUCTION_REPLICA (self));

	if (pages != NULL)
		*pages = self->pages_applied;
	if (events != NULL)
		*events = self->events_applied;
	if (snapshots != NULL)
		*snapshots = self->snapshots_applied;
	if (rejected != NULL)
		*rejected = self->pages_rejected;
}
