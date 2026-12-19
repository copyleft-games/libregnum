/* lrg-mmo-destruction-replicator.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgMmoDestructionReplicator: revisions and retained damage events per
 * destructible, per-viewer acknowledged baselines, budgeted pages of
 * events or snapshots, removals, drift detection and counters.
 *
 * How the work stays bounded (docs/modules/mmo/destruction-replication.org):
 *
 * - Only destructibles that ever changed have a record (a Track); a
 *   level of ten thousand intact walls costs nothing.
 * - A track keeps at most max-events-per-destructible damage events, as
 *   128-byte records in one byte array, so the events a viewer misses
 *   are one contiguous slice.
 * - A viewer's baseline is a flat open-addressing table of (track
 *   serial, revision) pairs, like LrgMmoReplicator's; a page remembers
 *   only its own changes, so an acknowledgement costs the page.
 * - A snapshot is serialized once per revision and world tick into a
 *   shared wire record that every page built in that tick references
 *   (a snapshot holds values that move with time, such as the ages of
 *   a mesh's rubble: a later tick's viewer gets them as they are then).
 * - A build visits the destructibles the world's grid index returns for
 *   the viewer's box, never the whole world.
 * - With split-snapshots a snapshot too large for one page is pinned in
 *   a per-viewer Transfer and sent as parts on consecutive pages, to the
 *   viewers whose host declared that their client reads parts
 *   (set_viewer_protocol(); every other viewer is served as if the
 *   property were off). At most max-open-transfers run per viewer (1 by
 *   default), so a viewer pins at most that many times
 *   max-split-snapshot-bytes, and viewers that start in the same tick
 *   share the bytes.
 * - The bytes a destructible's last transfer pinned stay referenced by
 *   its track until it changes (0.24.2), so a viewer that comes back
 *   with part of them (resume_transfer()) gets the rest instead of
 *   everything again.
 */

#include <math.h>
#include <string.h>

#include "lrg-mmo-destruction-replicator.h"
#include "../lrg-log.h"
#include "../replay/lrg-sim-stateful.h"
#include "../replay/lrg-state-buffer.h"

/* conservative wire costs, in bytes (see "Budget accounting" in the docs):
 * a page's fixed part without its zone string, one update without its id
 * and payload, one removal without its id */
#define PAGE_OVERHEAD    (48)
#define UPDATE_OVERHEAD  (64)
#define REMOVAL_OVERHEAD (8)
/* longest zone id */
#define MAX_ZONE_LENGTH  (128)
/* the fewest snapshot bytes a part carries unless it is the last one: a
 * part is not squeezed into a corner of a page that is nearly full */
#define PART_MIN_DATA    (256)
/* the most transfers in parts one viewer can have open (the range of
 * max-open-transfers and of what a host may declare for a client); also
 * the most resume claims kept for a viewer */
#define MAX_OPEN_TRANSFERS (32)
/* how many start ticks are remembered for one pinned snapshot */
#define PINNED_TICKS (8)
/* initial capacity of a baseline table (a power of two) */
#define ID_MAP_MIN_CAPACITY (64u)
/* 64-bit FNV-1a */
#define FNV_BASIS (G_GUINT64_CONSTANT (0xcbf29ce484222325))
#define FNV_PRIME (G_GUINT64_CONSTANT (0x100000001b3))

/* one destructible that changed at least once */
typedef struct
{
	gchar           *id;
	gsize            id_len;
	LrgDestructible *destructible;    /* referenced */
	guint64          serial;          /* order of first change; never 0 */

	guint64          revision;        /* current */
	guint64          run_base;        /* revision the retained run starts from */
	GArray          *event_revs;      /* guint64: revision after each retained event */
	GByteArray      *event_bytes;     /* LRG_DAMAGE_EVENT_BYTES per retained event */
	gboolean         sealed;          /* the state moved after the run's last event */
	guint64          last_event_tick; /* world tick of the run's last event */

	GVariant        *snapshot;        /* shared (sytttay) record, or NULL */
	guint64          snapshot_revision;
	guint64          snapshot_tick;   /* world tick the record was serialized at */
	gsize            snapshot_size;   /* state bytes of the last snapshot; 0 = never taken */
	gboolean         measured;        /* snapshot_size is the size at snapshot_revision */
	guint64          snapshot_stamp;  /* the replicator's change counter when it was taken */

	/* split-snapshots only: the snapshot bytes of a state larger than
	 * max-snapshot-bytes (which has no shared record), kept for the
	 * transfers that start in the tick they were taken at */
	GBytes          *whole;
	guint64          whole_revision;
	guint64          whole_tick;
	guint64          whole_checksum;  /* FNV-1a of the bytes */

	/* split-snapshots only: the bytes the last transfer of this track
	 * pinned (the same buffer, referenced), kept while the revision
	 * stands so that a viewer that lost its connection mid-transfer can
	 * be sent the rest (resume_transfer()). Unlike @whole and @snapshot
	 * they are not replaced when a later tick's snapshot is serialized:
	 * only by a transfer that starts with other bytes, or by a change.
	 * @pinned_ticks are the ticks transfers of exactly these bytes
	 * started at (a state that stands still serializes to the same
	 * bytes tick after tick): the ticks a client may name them by */
	GBytes          *pinned;
	guint64          pinned_revision;
	guint64          pinned_checksum;
	guint64          pinned_ticks[PINNED_TICKS];
	guint            n_pinned_ticks;

	/* a state-changed not yet matched with a damaged */
	gboolean             pending;
	LrgDestructibleState pending_old;
	LrgDestructibleState pending_new;

	/* drift detection */
	gboolean         watched;         /* in self->watched */
	gboolean         touched;         /* in self->touched */
	gboolean         checksum_valid;
	guint64          checksum;        /* state checksum right after the last change */
	guint64          checksum_tick;   /* the world tick it was taken at */
} Track;

/* a destructible that left the world */
typedef struct
{
	gchar   *id;
	guint64  serial;                  /* its track's serial, 0 when it never changed */
} Removed;

/*
 * IdMap: linear-probing table of track serial -> revision. Serial 0 marks
 * an empty slot; deletion shifts later entries back, so there are no
 * tombstones.
 */
typedef struct
{
	guint64 *ids;
	guint64 *revisions;
	guint    capacity;
	guint    size;
	guint    shift;
} IdMap;

/* one update a pending page carries: the revision it gives the baseline */
typedef struct
{
	guint64 serial;
	guint64 revision;
} Change;

/*
 * Transfer: one snapshot on its way to one viewer in parts
 * (split-snapshots). The bytes are pinned: they are the snapshot as it
 * was when the transfer started, whatever the destructible does since.
 * @offset moves only when a page is acknowledged; @pending is what the
 * unacknowledged page carries.
 */
typedef struct
{
	gchar        *id;                 /* the destructible */
	gsize         id_len;
	guint64       serial;             /* its track's serial */
	GBytes       *bytes;              /* the pinned snapshot */
	const guint8 *data;
	gsize         total;
	guint64       revision;           /* the revision the snapshot is of */
	guint64       tick;               /* the world tick it was taken at */
	guint64       checksum;           /* FNV-1a of all of it */
	gsize         offset;             /* bytes the viewer acknowledged */
	gsize         pending;            /* bytes on the page being built or pending */
	guint         slot;               /* which of the viewer's transfers it is, on the wire */
	/* valid during one build only */
	Track        *track;              /* its track, when in range */
	gboolean      in_range;
} Transfer;

/*
 * Claim: what a client said it still holds of a transfer that ended
 * early (resume_transfer()): the identity of the snapshot and how many
 * of its bytes arrived. Used once, when the replicator would start a
 * transfer of that destructible for that viewer.
 */
typedef struct
{
	gchar   *id;
	guint64  revision;
	guint64  tick;
	guint64  total;
	guint64  checksum;
	guint64  received;
} Claim;

/*
 * Hello: what the host declared for a viewer from its client's hello
 * (set_viewer_protocol(), resume_transfer()). Kept apart from the Viewer
 * because it is set before the viewer's first page; forget() drops it.
 */
typedef struct
{
	guint      version;               /* highest page version the client reads */
	guint      max_transfers;         /* transfers the client keeps open at once */
	GPtrArray *claims;                /* Claim*, or NULL */
} Hello;

typedef struct
{
	IdMap     baseline;
	GArray   *pending_updates;        /* Change */
	GVariant *pending;                /* the unacknowledged page */
	guint64   sequence;               /* its sequence */
	gboolean  more;
	gboolean  pending_empty;          /* the last page built carried nothing */
	guint64   cursor;                 /* serial the round-robin last reached */
	guint64   pending_cursor;
	gboolean  owed;                   /* the round-robin head goes before the focus */
	gboolean  pending_owed;
	guint     removed_cursor;         /* removals before this index are acknowledged */
	guint     pending_removed_cursor;
	GPtrArray *transfers;             /* Transfer*: the snapshots being sent in parts, in start order */
	gboolean  others_first;           /* the next page serves the others before the parts */
	gboolean  pending_others_first;
	guint     part_turn;              /* which transfer is offered room first (rotates) */
	guint     pending_part_turn;
	/* valid during one build only: what the viewer's declaration allows */
	gboolean  split;                  /* it is sent snapshots in parts */
	guint     cap;                    /* transfers it may have open */
	Hello    *hello;                  /* its declaration, or NULL */
} Viewer;

/* a changed destructible in range of the viewer being served */
typedef struct
{
	Track    *track;
	gdouble   dist2;                  /* squared distance viewer -> bounds */
	guint64   gap;                    /* revision - base */
	guint64   base;                   /* the viewer's acknowledged revision */
	guint64   rank;                   /* place in the round-robin */
	guint     first;                  /* first missing retained event */
	guint     n_missing;              /* retained events the viewer lacks */
	gboolean  events_valid;           /* base lies on the retained run */
	gboolean  want_snapshot;          /* the snapshot is expected to be smaller */
	gboolean  dead;                   /* cannot be sent at all (oversized state) */
	gboolean  deferred;               /* needs a transfer while another runs: not the head */
	gboolean  placed;
} Candidate;

/* what a page carries for one destructible */
typedef struct
{
	Track    *track;
	gboolean  snapshot;
	gboolean  part;                   /* a part of one of the viewer's transfers */
	Transfer *transfer;               /* that transfer */
	guint     first;
	guint     n;
	guint64   base;
	guint64   revision;
} Placement;

struct _LrgMmoDestructionReplicator
{
	GObject              parent_instance;

	LrgDestructionWorld *world;
	gchar               *zone;
	gulong               damaged_handler;
	gulong               state_handler;
	gulong               applied_handler;

	GHashTable          *by_object;       /* LrgDestructible* -> Track* (owns) */
	GHashTable          *by_id;           /* id -> Track* */
	GPtrArray           *removed;         /* Removed*, in removal order */
	GHashTable          *removed_ids;     /* ids in @removed */
	GPtrArray           *pending_tracks;  /* Track* with ->pending */
	GPtrArray           *touched;         /* Track* damaged by the event being delivered */
	GPtrArray           *watched;         /* Track* checked for drift */
	guint64              next_serial;
	guint64              revision;        /* the change counter */

	GHashTable          *viewers;         /* guint64* -> Viewer* */
	GHashTable          *focus;           /* guint64* -> gchar* */
	GHashTable          *hellos;          /* guint64* -> Hello* */
	guint64              sequence;

	guint                max_events;
	guint                max_snapshot_bytes;
	guint                max_viewers;
	gboolean             track_drift;
	guint                event_grace;
	gboolean             split_snapshots;
	guint                max_split_snapshot_bytes;
	guint                max_open_transfers;

	/* set at the start of every build (note_world()): whether a
	 * snapshot's bytes depend on more than its own destructible (the
	 * debris manager's cross-owner-order), and the world's tick */
	gboolean             foreign_bytes;
	guint64              now_tick;

	/* reused by every build */
	GArray              *scratch_candidates;
	GArray              *scratch_placements;

	guint64              pages_built;
	guint64              events_sent;
	guint64              snapshots_sent;
	guint64              encodings_built;
	guint64              bytes_built;
};

G_DEFINE_FINAL_TYPE (LrgMmoDestructionReplicator, lrg_mmo_destruction_replicator, G_TYPE_OBJECT)

enum
{
	PROP_0,
	PROP_WORLD,
	PROP_ZONE,
	PROP_MAX_EVENTS_PER_DESTRUCTIBLE,
	PROP_MAX_SNAPSHOT_BYTES,
	PROP_MAX_VIEWERS,
	PROP_TRACK_DRIFT,
	PROP_EVENT_GRACE,
	PROP_SPLIT_SNAPSHOTS,
	PROP_MAX_SPLIT_SNAPSHOT_BYTES,
	PROP_MAX_OPEN_TRANSFERS,
	N_PROPS
};

static GParamSpec *properties[N_PROPS];

/* ==========================================================================
 * Small helpers
 * ========================================================================== */

/* fnv1a:
 * 64-bit FNV-1a of @len bytes: the checksum every update carries, so a
 * payload damaged on the wire is refused before it is parsed. */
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

static guint
id_map_home (const IdMap *map,
             guint64      id)
{
	/* Fibonacci hashing: the top bits of the product spread sequential serials */
	return (guint) ((id * G_GUINT64_CONSTANT (0x9E3779B97F4A7C15)) >> map->shift);
}

static void
id_map_clear (IdMap *map)
{
	g_clear_pointer (&map->ids, g_free);
	g_clear_pointer (&map->revisions, g_free);
	map->capacity = 0;
	map->size = 0;
	map->shift = 0;
}

/* id_map_get:
 * The revision stored for @id, or 0. */
static guint64
id_map_get (const IdMap *map,
            guint64      id)
{
	guint mask;
	guint i;

	if (map->size == 0)
		return 0;
	mask = map->capacity - 1;
	for (i = id_map_home (map, id); map->ids[i] != 0; i = (i + 1) & mask)
		if (map->ids[i] == id)
			return map->revisions[i];
	return 0;
}

static void id_map_set (IdMap *map, guint64 id, guint64 revision);

static void
id_map_grow (IdMap *map)
{
	IdMap bigger = { NULL, NULL, 0, 0, 0 };
	guint bits = 0;
	guint i;

	bigger.capacity = map->capacity != 0 ? map->capacity * 2 : ID_MAP_MIN_CAPACITY;
	while ((1u << bits) < bigger.capacity)
		bits++;
	bigger.shift = 64 - bits;
	bigger.ids = g_new0 (guint64, bigger.capacity);
	bigger.revisions = g_new (guint64, bigger.capacity);
	for (i = 0; i < map->capacity; i++)
		if (map->ids[i] != 0)
			id_map_set (&bigger, map->ids[i], map->revisions[i]);
	id_map_clear (map);
	*map = bigger;
}

/* id_map_set:
 * Inserts @id or replaces its revision. */
static void
id_map_set (IdMap   *map,
            guint64  id,
            guint64  revision)
{
	guint mask;
	guint i;

	/* keep the load at most 5/8 so probe chains stay short */
	if ((map->size + 1) * 8 > map->capacity * 5)
		id_map_grow (map);
	mask = map->capacity - 1;
	for (i = id_map_home (map, id); map->ids[i] != 0; i = (i + 1) & mask)
		if (map->ids[i] == id)
		{
			map->revisions[i] = revision;
			return;
		}
	map->ids[i] = id;
	map->revisions[i] = revision;
	map->size++;
}

/* id_map_remove:
 * Removes @id if present, shifting its probe chain back. */
static void
id_map_remove (IdMap   *map,
               guint64  id)
{
	guint mask;
	guint i;
	guint j;

	if (map->size == 0)
		return;
	mask = map->capacity - 1;
	for (i = id_map_home (map, id); map->ids[i] != id; i = (i + 1) & mask)
		if (map->ids[i] == 0)
			return;
	j = i;
	for (;;)
	{
		guint home;

		j = (j + 1) & mask;
		if (map->ids[j] == 0)
			break;
		home = id_map_home (map, map->ids[j]);
		/* an entry whose home lies cyclically in (i, j] cannot move to i */
		if (i <= j ? (i < home && home <= j) : (i < home || home <= j))
			continue;
		map->ids[i] = map->ids[j];
		map->revisions[i] = map->revisions[j];
		i = j;
	}
	map->ids[i] = 0;
	map->size--;
}

static void
track_free (gpointer data)
{
	Track *track = data;

	g_free (track->id);
	g_clear_object (&track->destructible);
	g_array_unref (track->event_revs);
	g_byte_array_unref (track->event_bytes);
	g_clear_pointer (&track->snapshot, g_variant_unref);
	g_clear_pointer (&track->whole, g_bytes_unref);
	g_clear_pointer (&track->pinned, g_bytes_unref);
	g_free (track);
}

static void
transfer_free (gpointer data)
{
	Transfer *transfer = data;

	g_free (transfer->id);
	g_bytes_unref (transfer->bytes);
	g_free (transfer);
}

static void
claim_free (gpointer data)
{
	Claim *claim = data;

	g_free (claim->id);
	g_free (claim);
}

static void
hello_free (gpointer data)
{
	Hello *hello = data;

	g_clear_pointer (&hello->claims, g_ptr_array_unref);
	g_free (hello);
}

static void
removed_free (gpointer data)
{
	Removed *removed = data;

	g_free (removed->id);
	g_free (removed);
}

static void
viewer_free (gpointer data)
{
	Viewer *viewer = data;

	id_map_clear (&viewer->baseline);
	g_array_unref (viewer->pending_updates);
	g_clear_pointer (&viewer->pending, g_variant_unref);
	g_ptr_array_unref (viewer->transfers);
	g_free (viewer);
}

/* valid_id:
 * Whether a destructible id can go on the wire. */
static gboolean
valid_id (const gchar *id)
{
	gsize len;

	if (id == NULL)
		return FALSE;
	len = strlen (id);
	return len >= 1 && len <= LRG_MMO_DESTRUCTION_MAX_ID_LENGTH && g_utf8_validate (id, (gssize) len, NULL);
}

/* ==========================================================================
 * Tracks: revisions, retained events, snapshots
 * ========================================================================== */

/* watch_track:
 * Puts a track on the drift list. */
static void
watch_track (LrgMmoDestructionReplicator *self,
             Track                       *track)
{
	if (!self->track_drift || track->watched)
		return;
	track->watched = TRUE;
	g_ptr_array_add (self->watched, track);
}

/* break_run:
 * A change no event explains (the state moved with time, a restore, a
 * host edit): a new revision that only a snapshot reaches. With an
 * event grace the run is kept but sealed: for a short while its events
 * are still sent to viewers that lack them, who then see the hit at
 * once and simulate what follows themselves until the snapshot corrects
 * them. Without one the run is dropped. */
static void
break_run (LrgMmoDestructionReplicator *self,
           Track                       *track)
{
	track->revision = ++self->revision;
	if (self->event_grace == 0 || track->event_revs->len == 0)
	{
		track->run_base = track->revision;
		g_array_set_size (track->event_revs, 0);
		g_byte_array_set_size (track->event_bytes, 0);
		track->sealed = FALSE;
	}
	else
		track->sealed = TRUE;
	g_clear_pointer (&track->snapshot, g_variant_unref);
	g_clear_pointer (&track->whole, g_bytes_unref);
	g_clear_pointer (&track->pinned, g_bytes_unref);
	track->checksum_valid = FALSE;
	watch_track (self, track);
}

/* retire_track:
 * The track's destructible left the world: records the removal and
 * frees the track. */
static void
retire_track (LrgMmoDestructionReplicator *self,
              Track                       *track)
{
	Removed *removed = g_new0 (Removed, 1);

	removed->id = g_strdup (track->id);
	removed->serial = track->serial;
	g_ptr_array_add (self->removed, removed);
	g_hash_table_add (self->removed_ids, removed->id);

	if (track->pending)
		g_ptr_array_remove_fast (self->pending_tracks, track);
	if (track->touched)
		g_ptr_array_remove_fast (self->touched, track);
	if (track->watched)
		g_ptr_array_remove_fast (self->watched, track);
	if (self->split_snapshots)
	{
		GHashTableIter it;
		gpointer       value;

		/* a snapshot of it on its way to a viewer in parts is not worth
		 * finishing: the removal goes out instead (only freeing, so the
		 * hash order does not matter). A page already built stays as it
		 * is; its acknowledgement finds no transfer to advance */
		g_hash_table_iter_init (&it, self->viewers);
		while (g_hash_table_iter_next (&it, NULL, &value))
		{
			Viewer *viewer = value;
			guint   k;

			for (k = viewer->transfers->len; k > 0; k--)
			{
				Transfer *transfer = g_ptr_array_index (viewer->transfers, k - 1);

				if (transfer->serial == track->serial)
					g_ptr_array_remove_index (viewer->transfers, k - 1);
			}
		}
	}
	g_hash_table_remove (self->by_id, track->id);
	g_hash_table_remove (self->by_object, track->destructible);   /* frees it */
}

/* ensure_track:
 * The track of a destructible, created at its first change. NULL when
 * its id cannot be replicated. */
static Track *
ensure_track (LrgMmoDestructionReplicator *self,
              LrgDestructible             *destructible)
{
	Track       *track = g_hash_table_lookup (self->by_object, destructible);
	Track       *other;
	const gchar *id;

	if (track != NULL)
		return track;
	id = lrg_destructible_get_destructible_id (destructible);
	if (!valid_id (id))
	{
		lrg_debug (LRG_LOG_DOMAIN_DESTRUCTION,
		           "destruction replicator: a destructible's id is empty, not UTF-8 or longer than %d bytes; not replicated",
		           LRG_MMO_DESTRUCTION_MAX_ID_LENGTH);
		return NULL;
	}
	/* another object changed under this id before: it left the world
	 * without a remove() call */
	other = g_hash_table_lookup (self->by_id, id);
	if (other != NULL)
		retire_track (self, other);

	track = g_new0 (Track, 1);
	track->id = g_strdup (id);
	track->id_len = strlen (id);
	track->destructible = g_object_ref (destructible);
	track->serial = ++self->next_serial;
	track->event_revs = g_array_new (FALSE, FALSE, sizeof (guint64));
	track->event_bytes = g_byte_array_new ();
	g_hash_table_insert (self->by_object, destructible, track);
	g_hash_table_insert (self->by_id, track->id, track);
	return track;
}

/* resolve_pending:
 * Every state change still waiting for its damage event was not caused
 * by one (a collapse during a step, a restore): break those runs. */
static void
resolve_pending (LrgMmoDestructionReplicator *self)
{
	guint i;

	for (i = 0; i < self->pending_tracks->len; i++)
	{
		Track *track = g_ptr_array_index (self->pending_tracks, i);

		track->pending = FALSE;
		break_run (self, track);
	}
	g_ptr_array_set_size (self->pending_tracks, 0);
}

/* append_event:
 * Adds one applied event to a track's run and gives the track its new
 * revision; trims the run to the configured length. */
static void
append_event (LrgMmoDestructionReplicator *self,
              Track                       *track,
              const LrgDamageEvent        *event)
{
	g_autoptr(GBytes) record = lrg_damage_event_to_bytes (event);
	gsize             size = 0;
	gconstpointer     data = g_bytes_get_data (record, &size);

	g_return_if_fail (size == LRG_DAMAGE_EVENT_BYTES);

	if (track->sealed)
	{
		/* the state moved after the kept run: this event does not
		 * continue it. A new run starts at the current revision */
		track->run_base = track->revision;
		g_array_set_size (track->event_revs, 0);
		g_byte_array_set_size (track->event_bytes, 0);
		track->sealed = FALSE;
	}
	track->last_event_tick = event->tick;
	track->revision = ++self->revision;
	g_clear_pointer (&track->snapshot, g_variant_unref);
	g_clear_pointer (&track->whole, g_bytes_unref);
	g_clear_pointer (&track->pinned, g_bytes_unref);
	if (self->max_events == 0)
	{
		/* nothing is retained: every change is a snapshot */
		track->run_base = track->revision;
		return;
	}
	g_array_append_val (track->event_revs, track->revision);
	g_byte_array_append (track->event_bytes, data, (guint) size);
	if (track->event_revs->len > self->max_events)
	{
		/* drop the older half in one move (amortised O(1) per event), so
		 * between half and all of max-events stay retained; the run now
		 * starts at the last dropped event's revision */
		guint keep = (self->max_events + 1) / 2;
		guint drop = track->event_revs->len - keep;

		track->run_base = g_array_index (track->event_revs, guint64, drop - 1);
		g_array_remove_range (track->event_revs, 0, drop);
		g_byte_array_remove_range (track->event_bytes, 0, drop * LRG_DAMAGE_EVENT_BYTES);
	}
}

/* note_world:
 * Reads what a build needs to know about the world once: its tick, and
 * whether its debris manager writes other owners' rubble into every
 * owner's records (LrgDebrisManager:cross-owner-order, 0.24.2). With
 * that set a mesh's or a vehicle's snapshot changes, in content and in
 * size, when another destructible's rubble moves, appears or goes,
 * while its own revision stands still: "same revision, same tick" no
 * longer means "same bytes". */
static void
note_world (LrgMmoDestructionReplicator *self)
{
	LrgDebrisManager *debris = self->world != NULL ? lrg_destruction_world_get_debris_manager (self->world) : NULL;
	gboolean          foreign = FALSE;

	if (debris != NULL)
		g_object_get (debris, "cross-owner-order", &foreign, NULL);
	self->foreign_bytes = foreign;
	self->now_tick = self->world != NULL ? lrg_destruction_world_get_tick (self->world) : 0;
}

/* measure_holds:
 * Whether what was last measured or serialized of a track still stands
 * for its state now. Always, for the same revision, unless snapshots
 * carry other owners' rubble (note_world()): then only within the tick
 * it was taken at and while no destructible changed since (the change
 * counter stood still), so a track is measured anew at most once per
 * tick and change, and a verdict "too large" taken while much foreign
 * rubble lay around does not outlive that rubble. */
static gboolean
measure_holds (LrgMmoDestructionReplicator *self,
               const Track                 *track)
{
	if (track->snapshot_revision != track->revision)
		return FALSE;
	return !self->foreign_bytes ||
	       (track->snapshot_tick == self->now_tick && track->snapshot_stamp == self->revision);
}

/* known_oversize:
 * Whether the state at the track's current revision was measured and is
 * empty or larger than max-snapshot-bytes (as the limit is now). */
static gboolean
known_oversize (LrgMmoDestructionReplicator *self,
                const Track                 *track)
{
	return track->measured && measure_holds (self, track) &&
	       (track->snapshot_size == 0 || track->snapshot_size > self->max_snapshot_bytes);
}

/* split_limit:
 * The largest snapshot that is sent in parts: max-split-snapshot-bytes,
 * and never less than what may be sent whole. */
static gsize
split_limit (LrgMmoDestructionReplicator *self)
{
	return (gsize) MAX (self->max_split_snapshot_bytes, self->max_snapshot_bytes);
}

/* unsendable:
 * Whether the state at the track's current revision was measured and
 * cannot reach a viewer at all: empty, or larger than the limit (for a
 * viewer that is sent snapshots in parts, @split, the limit of a
 * transfer in parts). Without @split this is known_oversize(). */
static gboolean
unsendable (LrgMmoDestructionReplicator *self,
            const Track                 *track,
            gboolean                     split)
{
	if (!split)
		return known_oversize (self, track);
	return track->measured && measure_holds (self, track) &&
	       (track->snapshot_size == 0 || track->snapshot_size > split_limit (self));
}

/* snapshot_is_current:
 * Whether the track's serialized record can go on a page built now: it
 * is of the current revision and was taken at the world's current tick.
 * A snapshot holds values that move with time while the revision stands
 * still (the ages and sleep times of a mesh's rubble, pieces the debris
 * manager froze or removed after the replicator saw the mesh at rest):
 * every viewer that already holds the revision moves them along itself,
 * step by step, but a viewer that gets the snapshot now must get them
 * as they are now, not as they were when another viewer was served. */
static gboolean
snapshot_is_current (LrgMmoDestructionReplicator *self,
                     const Track                 *track)
{
	/* (with other owners' rubble in the bytes, also: nothing changed
	 * anywhere since it was taken) */
	return track->snapshot != NULL && track->snapshot_revision == track->revision &&
	       (self->world == NULL || track->snapshot_tick == lrg_destruction_world_get_tick (self->world)) &&
	       (!self->foreign_bytes || track->snapshot_stamp == self->revision);
}

/* track_snapshot:
 * The shared wire record of a track's state at its current revision,
 * serialized on first use in a tick and shared by every page built in
 * that tick. NULL when the state is larger than max-snapshot-bytes. */
static GVariant *
track_snapshot (LrgMmoDestructionReplicator *self,
                Track                       *track)
{
	g_autoptr(GBytes)  state = NULL;
	gsize              size = 0;
	const guint8      *data;

	if (snapshot_is_current (self, track))
		return track->snapshot;
	if (track->snapshot == NULL && known_oversize (self, track))
		return NULL;
	/* the destructible's self-contained snapshot (protocol 2): its own
	 * state plus what it keeps elsewhere (voxel chunks, debris records);
	 * for most types exactly its LrgSimStateful bytes */
	state = lrg_destructible_save_snapshot (track->destructible);
	data = g_bytes_get_data (state, &size);
	track->snapshot_revision = track->revision;
	track->snapshot_tick = self->world != NULL ? lrg_destruction_world_get_tick (self->world) : 0;
	track->snapshot_size = size;
	track->snapshot_stamp = self->revision;
	track->measured = TRUE;
	g_clear_pointer (&track->snapshot, g_variant_unref);
	g_clear_pointer (&track->whole, g_bytes_unref);
	if (self->split_snapshots && known_oversize (self, track) && !unsendable (self, track, TRUE))
	{
		/* too large to send whole, but not to send in parts: keep the
		 * bytes that were just taken for the transfer that starts now
		 * (if the viewer being served is one that gets parts) */
		track->whole = g_bytes_ref (state);
		track->whole_revision = track->revision;
		track->whole_tick = track->snapshot_tick;
		track->whole_checksum = fnv1a (data, size);
		self->encodings_built++;
		return NULL;
	}
	if (known_oversize (self, track))
	{
		lrg_debug (LRG_LOG_DOMAIN_DESTRUCTION,
		           "destruction replicator: the state of '%s' is %" G_GSIZE_FORMAT " bytes (limit %u); not sent",
		           track->id, size, self->max_snapshot_bytes);
		return NULL;
	}
	track->snapshot = g_variant_ref_sink (
		g_variant_new ("(syttt@ay)", track->id, (guchar) LRG_MMO_DESTRUCTION_UPDATE_SNAPSHOT,
		               (guint64) 0, track->revision, fnv1a (data, size),
		               g_variant_new_from_bytes (G_VARIANT_TYPE_BYTESTRING, state, TRUE)));
	/* serialize now, so every page copies the bytes instead of
	 * serializing the record again */
	(void) g_variant_get_data (track->snapshot);
	self->encodings_built++;
	return track->snapshot;
}

/* track_whole:
 * split-snapshots: the snapshot bytes of a track at its current
 * revision, as of the world's current tick, for a transfer in parts.
 * Viewers that start a transfer in the same tick share them (the shared
 * record's payload, or the bytes kept for a state larger than
 * max-snapshot-bytes). NULL when the state cannot be sent at all. */
static GBytes *
track_whole (LrgMmoDestructionReplicator *self,
             Track                       *track,
             guint64                     *checksum)
{
	guint64   tick = self->world != NULL ? lrg_destruction_world_get_tick (self->world) : 0;
	GVariant *record;

	if (track->whole != NULL && track->whole_revision == track->revision && track->whole_tick == tick &&
	    (!self->foreign_bytes || track->snapshot_stamp == self->revision))
	{
		*checksum = track->whole_checksum;
		return g_bytes_ref (track->whole);
	}
	/* a state that may be sent whole has a shared record: its payload.
	 * (For a larger state this measures it and keeps its bytes.) */
	record = track_snapshot (self, track);
	if (record != NULL)
	{
		g_autoptr(GVariant) payload = g_variant_get_child_value (record, 5);

		g_variant_get_child (record, 4, "t", checksum);
		return g_variant_get_data_as_bytes (payload);
	}
	if (unsendable (self, track, TRUE))
		return NULL;
	if (track->whole == NULL || track->whole_revision != track->revision || track->whole_tick != tick ||
	    (self->foreign_bytes && track->snapshot_stamp != self->revision))
	{
		/* measured in an earlier tick: the bytes as they are now */
		g_autoptr(GBytes) state = lrg_destructible_save_snapshot (track->destructible);
		gsize             size = 0;
		const guint8     *data = g_bytes_get_data (state, &size);

		g_clear_pointer (&track->whole, g_bytes_unref);
		track->snapshot_tick = tick;
		track->snapshot_size = size;
		track->snapshot_stamp = self->revision;
		if (unsendable (self, track, TRUE) || !known_oversize (self, track))
			return NULL;   /* it grew past the limit, or shrank: decided anew on the next page */
		track->whole = g_bytes_ref (state);
		track->whole_revision = track->revision;
		track->whole_tick = tick;
		track->whole_checksum = fnv1a (data, size);
		self->encodings_built++;
	}
	*checksum = track->whole_checksum;
	return g_bytes_ref (track->whole);
}

/* ==========================================================================
 * World signals
 * ========================================================================== */

static void
on_state_changed (LrgDestructionWorld  *world,
                  LrgDestructible      *destructible,
                  LrgDestructibleState  old_state,
                  LrgDestructibleState  new_state,
                  gpointer              user_data)
{
	LrgMmoDestructionReplicator *self = LRG_MMO_DESTRUCTION_REPLICATOR (user_data);
	Track                       *track = ensure_track (self, destructible);

	if (track == NULL)
		return;
	/* whether an event caused this is known only when (and if) the
	 * world's damaged signal follows: remember it until then */
	if (track->pending)
	{
		track->pending_new = new_state;
		return;
	}
	track->pending = TRUE;
	track->pending_old = old_state;
	track->pending_new = new_state;
	g_ptr_array_add (self->pending_tracks, track);
}

static void
on_damaged (LrgDestructionWorld   *world,
            LrgDestructible       *destructible,
            const LrgDamageEvent  *event,
            const LrgDamageResult *result,
            gpointer               user_data)
{
	LrgMmoDestructionReplicator *self = LRG_MMO_DESTRUCTION_REPLICATOR (user_data);
	Track                       *track = ensure_track (self, destructible);

	if (track == NULL)
		return;
	if (track->pending)
	{
		/* the state change this event made is part of the event; any
		 * other one (an earlier collapse, a restore) is not, and the
		 * event must not be replayed across it */
		gboolean explained = track->pending_old == result->state_before &&
		                     track->pending_new == result->state_after;

		track->pending = FALSE;
		g_ptr_array_remove_fast (self->pending_tracks, track);
		if (!explained)
			break_run (self, track);
	}
	else if (self->track_drift && track->watched &&
	         (!track->checksum_valid || track->checksum_tick < lrg_destruction_world_get_tick (world)))
	{
		/* its last change is from an earlier tick and no refresh() has
		 * found it at rest since: it may have moved in between (pieces
		 * falling, a structure settling), and a client that replayed
		 * the retained events back to back would hit a structure that
		 * has not moved. Start a new run: viewers behind get a snapshot */
		break_run (self, track);
	}
	append_event (self, track, event);
	track->checksum_valid = FALSE;
	watch_track (self, track);
	if (!track->touched)
	{
		track->touched = TRUE;
		g_ptr_array_add (self->touched, track);
	}
}

static void
on_event_applied (LrgDestructionWorld  *world,
                  const LrgDamageEvent *event,
                  guint                 changed,
                  gpointer              user_data)
{
	LrgMmoDestructionReplicator *self = LRG_MMO_DESTRUCTION_REPLICATOR (user_data);
	guint                        i;

	/* delivery is over and no destructible has stepped yet: the state of
	 * everything the event changed is exactly "events applied", the
	 * reference refresh() measures drift against */
	for (i = 0; i < self->touched->len; i++)
	{
		Track *track = g_ptr_array_index (self->touched, i);

		track->touched = FALSE;
		if (self->track_drift)
		{
			track->checksum = lrg_sim_stateful_checksum (LRG_SIM_STATEFUL (track->destructible));
			track->checksum_tick = lrg_destruction_world_get_tick (world);
			track->checksum_valid = TRUE;
		}
	}
	g_ptr_array_set_size (self->touched, 0);
	/* state changes of this delivery that no damaged signal claimed */
	resolve_pending (self);
}

/* ==========================================================================
 * GObject
 * ========================================================================== */

static void
lrg_mmo_destruction_replicator_constructed (GObject *object)
{
	LrgMmoDestructionReplicator *self = LRG_MMO_DESTRUCTION_REPLICATOR (object);

	G_OBJECT_CLASS (lrg_mmo_destruction_replicator_parent_class)->constructed (object);
	if (self->zone == NULL)
		self->zone = g_strdup ("zone");
	if (self->world == NULL)
		return;
	self->damaged_handler = g_signal_connect (self->world, "damaged", G_CALLBACK (on_damaged), self);
	self->state_handler = g_signal_connect (self->world, "state-changed", G_CALLBACK (on_state_changed), self);
	self->applied_handler = g_signal_connect (self->world, "event-applied", G_CALLBACK (on_event_applied), self);
}

static void
lrg_mmo_destruction_replicator_dispose (GObject *object)
{
	LrgMmoDestructionReplicator *self = LRG_MMO_DESTRUCTION_REPLICATOR (object);

	if (self->world != NULL)
	{
		if (self->damaged_handler != 0)
			g_signal_handler_disconnect (self->world, self->damaged_handler);
		if (self->state_handler != 0)
			g_signal_handler_disconnect (self->world, self->state_handler);
		if (self->applied_handler != 0)
			g_signal_handler_disconnect (self->world, self->applied_handler);
	}
	self->damaged_handler = 0;
	self->state_handler = 0;
	self->applied_handler = 0;
	g_clear_object (&self->world);
	G_OBJECT_CLASS (lrg_mmo_destruction_replicator_parent_class)->dispose (object);
}

static void
lrg_mmo_destruction_replicator_finalize (GObject *object)
{
	LrgMmoDestructionReplicator *self = LRG_MMO_DESTRUCTION_REPLICATOR (object);

	g_hash_table_unref (self->viewers);
	g_hash_table_unref (self->focus);
	g_hash_table_unref (self->hellos);
	g_ptr_array_unref (self->pending_tracks);
	g_ptr_array_unref (self->touched);
	g_ptr_array_unref (self->watched);
	g_hash_table_unref (self->removed_ids);
	g_ptr_array_unref (self->removed);
	g_hash_table_unref (self->by_id);
	g_hash_table_unref (self->by_object);
	g_array_unref (self->scratch_candidates);
	g_array_unref (self->scratch_placements);
	g_free (self->zone);
	G_OBJECT_CLASS (lrg_mmo_destruction_replicator_parent_class)->finalize (object);
}

static void
lrg_mmo_destruction_replicator_get_property (GObject    *object,
                                             guint       prop_id,
                                             GValue     *value,
                                             GParamSpec *pspec)
{
	LrgMmoDestructionReplicator *self = LRG_MMO_DESTRUCTION_REPLICATOR (object);

	switch (prop_id)
	{
	case PROP_WORLD:                       g_value_set_object (value, self->world); break;
	case PROP_ZONE:                        g_value_set_string (value, self->zone); break;
	case PROP_MAX_EVENTS_PER_DESTRUCTIBLE: g_value_set_uint (value, self->max_events); break;
	case PROP_MAX_SNAPSHOT_BYTES:          g_value_set_uint (value, self->max_snapshot_bytes); break;
	case PROP_MAX_VIEWERS:                 g_value_set_uint (value, self->max_viewers); break;
	case PROP_TRACK_DRIFT:                 g_value_set_boolean (value, self->track_drift); break;
	case PROP_EVENT_GRACE:                 g_value_set_uint (value, self->event_grace); break;
	case PROP_SPLIT_SNAPSHOTS:             g_value_set_boolean (value, self->split_snapshots); break;
	case PROP_MAX_SPLIT_SNAPSHOT_BYTES:    g_value_set_uint (value, self->max_split_snapshot_bytes); break;
	case PROP_MAX_OPEN_TRANSFERS:          g_value_set_uint (value, self->max_open_transfers); break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_mmo_destruction_replicator_set_property (GObject      *object,
                                             guint         prop_id,
                                             const GValue *value,
                                             GParamSpec   *pspec)
{
	LrgMmoDestructionReplicator *self = LRG_MMO_DESTRUCTION_REPLICATOR (object);

	switch (prop_id)
	{
	case PROP_WORLD:
		self->world = g_value_dup_object (value);
		break;
	case PROP_ZONE:
		g_free (self->zone);
		self->zone = g_value_dup_string (value);
		break;
	case PROP_MAX_EVENTS_PER_DESTRUCTIBLE:
		self->max_events = g_value_get_uint (value);
		break;
	case PROP_MAX_SNAPSHOT_BYTES:
		self->max_snapshot_bytes = g_value_get_uint (value);
		break;
	case PROP_MAX_VIEWERS:
		self->max_viewers = g_value_get_uint (value);
		break;
	case PROP_TRACK_DRIFT:
		self->track_drift = g_value_get_boolean (value);
		if (!self->track_drift)
		{
			guint i;

			/* nothing is watched while drift tracking is off */
			for (i = 0; i < self->watched->len; i++)
				((Track *) g_ptr_array_index (self->watched, i))->watched = FALSE;
			g_ptr_array_set_size (self->watched, 0);
		}
		break;
	case PROP_EVENT_GRACE:
		self->event_grace = g_value_get_uint (value);
		break;
	case PROP_SPLIT_SNAPSHOTS:
		/* turned off, a transfer in flight is dropped when its viewer's
		 * next page is built */
		self->split_snapshots = g_value_get_boolean (value);
		break;
	case PROP_MAX_SPLIT_SNAPSHOT_BYTES:
		self->max_split_snapshot_bytes = g_value_get_uint (value);
		break;
	case PROP_MAX_OPEN_TRANSFERS:
		/* lowered, transfers in slots at or above it are dropped when
		 * their viewer's next page is built */
		self->max_open_transfers = g_value_get_uint (value);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_mmo_destruction_replicator_class_init (LrgMmoDestructionReplicatorClass *klass)
{
	GObjectClass *object_class = G_OBJECT_CLASS (klass);

	object_class->constructed = lrg_mmo_destruction_replicator_constructed;
	object_class->dispose = lrg_mmo_destruction_replicator_dispose;
	object_class->finalize = lrg_mmo_destruction_replicator_finalize;
	object_class->get_property = lrg_mmo_destruction_replicator_get_property;
	object_class->set_property = lrg_mmo_destruction_replicator_set_property;

	/**
	 * LrgMmoDestructionReplicator:world:
	 *
	 * The authoritative destruction world.
	 *
	 * Since: 0.17
	 */
	properties[PROP_WORLD] =
		g_param_spec_object ("world", "World", "The authoritative destruction world",
		                     LRG_TYPE_DESTRUCTION_WORLD,
		                     G_PARAM_READWRITE | G_PARAM_CONSTRUCT_ONLY | G_PARAM_STATIC_STRINGS);

	/**
	 * LrgMmoDestructionReplicator:zone:
	 *
	 * The zone or instance id written into every page.
	 *
	 * Since: 0.17
	 */
	properties[PROP_ZONE] =
		g_param_spec_string ("zone", "Zone", "Zone or instance id", NULL,
		                     G_PARAM_READWRITE | G_PARAM_CONSTRUCT_ONLY | G_PARAM_STATIC_STRINGS);

	/**
	 * LrgMmoDestructionReplicator:max-events-per-destructible:
	 *
	 * How many damage events are kept per destructible. When one more
	 * arrives the older half is dropped, so a viewer at most half this
	 * many events behind always gets events; viewers further behind get
	 * a snapshot. 0 keeps none: every update is a snapshot.
	 *
	 * Since: 0.17
	 */
	properties[PROP_MAX_EVENTS_PER_DESTRUCTIBLE] =
		g_param_spec_uint ("max-events-per-destructible", "Max events per destructible",
		                   "Retained damage events per destructible", 0, 65536, 64,
		                   G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

	/**
	 * LrgMmoDestructionReplicator:max-snapshot-bytes:
	 *
	 * The largest snapshot in bytes that is sent
	 * (lrg_destructible_save_snapshot(): for a voxel destructible that
	 * includes its voxel world's modified chunks). A destructible whose
	 * snapshot is larger is not sent as a snapshot at all (viewers that
	 * need one never converge on it; the debug log names it), unless
	 * #LrgMmoDestructionReplicator:split-snapshots is on: then it is
	 * sent in parts, up to
	 * #LrgMmoDestructionReplicator:max-split-snapshot-bytes.
	 *
	 * Since: 0.17
	 */
	properties[PROP_MAX_SNAPSHOT_BYTES] =
		g_param_spec_uint ("max-snapshot-bytes", "Max snapshot bytes", "Largest snapshot sent",
		                   1, LRG_MMO_DESTRUCTION_MAX_BUDGET - 1024, 8 * 1024 * 1024,
		                   G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

	/**
	 * LrgMmoDestructionReplicator:max-viewers:
	 *
	 * How many viewers may have a baseline at once.
	 *
	 * Since: 0.17
	 */
	properties[PROP_MAX_VIEWERS] =
		g_param_spec_uint ("max-viewers", "Max viewers", "Viewers with a baseline", 1, G_MAXUINT, 4096,
		                   G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

	/**
	 * LrgMmoDestructionReplicator:track-drift:
	 *
	 * Whether the state checksum of every destructible an event changed
	 * is taken right after the event and compared by
	 * lrg_mmo_destruction_replicator_refresh(). Turn it off for worlds
	 * whose destructibles change only when hit: it saves one state
	 * checksum per event and destructible.
	 *
	 * Since: 0.17
	 */
	properties[PROP_TRACK_DRIFT] =
		g_param_spec_boolean ("track-drift", "Track drift", "Detect state that moves between events", TRUE,
		                      G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

	/**
	 * LrgMmoDestructionReplicator:event-grace:
	 *
	 * For how many world ticks after a destructible's last damage event
	 * its events are still sent although its state has moved since (a
	 * collapse in progress). A viewer that gets them sees the hit at
	 * the cost of 128 bytes and simulates what follows on its own copy;
	 * the page says more remains, and the snapshot that follows makes it
	 * exact. 0 sends only what is exact: once the state moved, viewers
	 * get the snapshot and nothing before it.
	 *
	 * Since: 0.17
	 */
	properties[PROP_EVENT_GRACE] =
		g_param_spec_uint ("event-grace", "Event grace", "Ticks stale events are still sent", 0, G_MAXUINT, 30,
		                   G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

	/**
	 * LrgMmoDestructionReplicator:split-snapshots:
	 *
	 * Whether a snapshot that is too large for one page is sent in
	 * parts over consecutive pages (a transfer) instead of alone in one
	 * oversized page, and whether a snapshot larger than
	 * #LrgMmoDestructionReplicator:max-snapshot-bytes is sent at all (in
	 * parts, up to
	 * #LrgMmoDestructionReplicator:max-split-snapshot-bytes). With it on
	 * no page exceeds its budget.
	 *
	 * Off (the default) every page is what 0.24.0 built. On, the pages
	 * that carry a part have version
	 * %LRG_MMO_DESTRUCTION_PROTOCOL_VERSION_PARTS (or
	 * %LRG_MMO_DESTRUCTION_PROTOCOL_VERSION_TRANSFERS), which a replica
	 * older than 0.24.1 refuses. Since 0.24.2 they are sent only to
	 * viewers for which the host declared, with
	 * lrg_mmo_destruction_replicator_set_viewer_protocol(), that their
	 * client reads them; every other viewer gets exactly the pages it
	 * would get with the property off, so the property can be on while
	 * old and new clients are connected. (0.24.1 sent parts to every
	 * viewer.)
	 *
	 * Since: 0.24
	 */
	properties[PROP_SPLIT_SNAPSHOTS] =
		g_param_spec_boolean ("split-snapshots", "Split snapshots", "Send large snapshots in parts", FALSE,
		                      G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

	/**
	 * LrgMmoDestructionReplicator:max-split-snapshot-bytes:
	 *
	 * With #LrgMmoDestructionReplicator:split-snapshots, the largest
	 * snapshot in bytes that is sent in parts; a larger one is never
	 * sent. It is what one viewer's transfer keeps in memory at most
	 * (viewers that start in the same tick share the bytes). A value
	 * below #LrgMmoDestructionReplicator:max-snapshot-bytes acts as that
	 * value. Keep the replicas'
	 * #LrgMmoDestructionReplica:max-split-snapshot-bytes at least as
	 * large.
	 *
	 * Since: 0.24
	 */
	properties[PROP_MAX_SPLIT_SNAPSHOT_BYTES] =
		g_param_spec_uint ("max-split-snapshot-bytes", "Max split snapshot bytes",
		                   "Largest snapshot sent in parts", 1, 1024 * 1024 * 1024, 64 * 1024 * 1024,
		                   G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

	/**
	 * LrgMmoDestructionReplicator:max-open-transfers:
	 *
	 * With #LrgMmoDestructionReplicator:split-snapshots, how many
	 * snapshots may be on their way in parts to one viewer at the same
	 * time. A viewer gets the smaller of this and what the host declared
	 * for its client
	 * (lrg_mmo_destruction_replicator_set_viewer_protocol(); a client
	 * that reads only %LRG_MMO_DESTRUCTION_PROTOCOL_VERSION_PARTS gets
	 * one). It bounds what a viewer pins: this many times
	 * #LrgMmoDestructionReplicator:max-split-snapshot-bytes.
	 *
	 * The default, 1, is what 0.24.1 did, and it keeps the memory a
	 * viewer can pin where it was. Raising it changes no page that
	 * carries a part of one transfer in slot 0; a page with a part in
	 * another slot, or with several parts, has version
	 * %LRG_MMO_DESTRUCTION_PROTOCOL_VERSION_TRANSFERS.
	 *
	 * Since: 0.24
	 */
	properties[PROP_MAX_OPEN_TRANSFERS] =
		g_param_spec_uint ("max-open-transfers", "Max open transfers",
		                   "Snapshots in parts on their way to one viewer at once", 1, MAX_OPEN_TRANSFERS, 1,
		                   G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

	g_object_class_install_properties (object_class, N_PROPS, properties);
}

static void
lrg_mmo_destruction_replicator_init (LrgMmoDestructionReplicator *self)
{
	self->by_object = g_hash_table_new_full (g_direct_hash, g_direct_equal, NULL, track_free);
	self->by_id = g_hash_table_new (g_str_hash, g_str_equal);
	self->removed = g_ptr_array_new_with_free_func (removed_free);
	self->removed_ids = g_hash_table_new (g_str_hash, g_str_equal);
	self->pending_tracks = g_ptr_array_new ();
	self->touched = g_ptr_array_new ();
	self->watched = g_ptr_array_new ();
	self->viewers = g_hash_table_new_full (g_int64_hash, g_int64_equal, g_free, viewer_free);
	self->focus = g_hash_table_new_full (g_int64_hash, g_int64_equal, g_free, g_free);
	self->hellos = g_hash_table_new_full (g_int64_hash, g_int64_equal, g_free, hello_free);
	self->scratch_candidates = g_array_new (FALSE, TRUE, sizeof (Candidate));
	self->scratch_placements = g_array_new (FALSE, TRUE, sizeof (Placement));
	self->max_events = 64;
	self->max_snapshot_bytes = 8 * 1024 * 1024;
	self->max_viewers = 4096;
	self->track_drift = TRUE;
	self->event_grace = 30;
	self->max_split_snapshot_bytes = 64 * 1024 * 1024;
	self->max_open_transfers = 1;
}

/* ==========================================================================
 * Public API: state
 * ========================================================================== */

LrgMmoDestructionReplicator *
lrg_mmo_destruction_replicator_new (LrgDestructionWorld *world,
                                    const gchar         *zone)
{
	g_return_val_if_fail (LRG_IS_DESTRUCTION_WORLD (world), NULL);

	if (zone == NULL || *zone == '\0' || strlen (zone) > MAX_ZONE_LENGTH || !g_utf8_validate (zone, -1, NULL))
		return NULL;
	return g_object_new (LRG_TYPE_MMO_DESTRUCTION_REPLICATOR, "world", world, "zone", zone, NULL);
}

LrgDestructionWorld *
lrg_mmo_destruction_replicator_get_world (LrgMmoDestructionReplicator *self)
{
	g_return_val_if_fail (LRG_IS_MMO_DESTRUCTION_REPLICATOR (self), NULL);
	return self->world;
}

const gchar *
lrg_mmo_destruction_replicator_get_zone (LrgMmoDestructionReplicator *self)
{
	g_return_val_if_fail (LRG_IS_MMO_DESTRUCTION_REPLICATOR (self), NULL);
	return self->zone;
}

guint64
lrg_mmo_destruction_replicator_get_revision (LrgMmoDestructionReplicator *self,
                                             const gchar                 *id)
{
	Track *track;

	g_return_val_if_fail (LRG_IS_MMO_DESTRUCTION_REPLICATOR (self), 0);
	g_return_val_if_fail (id != NULL, 0);

	resolve_pending (self);
	track = g_hash_table_lookup (self->by_id, id);
	return track != NULL ? track->revision : 0;
}

guint
lrg_mmo_destruction_replicator_get_retained_events (LrgMmoDestructionReplicator *self,
                                                    const gchar                 *id)
{
	Track *track;

	g_return_val_if_fail (LRG_IS_MMO_DESTRUCTION_REPLICATOR (self), 0);
	g_return_val_if_fail (id != NULL, 0);

	resolve_pending (self);
	track = g_hash_table_lookup (self->by_id, id);
	return track != NULL ? track->event_revs->len : 0;
}

gboolean
lrg_mmo_destruction_replicator_mark_changed (LrgMmoDestructionReplicator *self,
                                             const gchar                 *id)
{
	LrgDestructible *destructible;
	Track           *track;

	g_return_val_if_fail (LRG_IS_MMO_DESTRUCTION_REPLICATOR (self), FALSE);
	g_return_val_if_fail (id != NULL, FALSE);

	resolve_pending (self);
	destructible = self->world != NULL ? lrg_destruction_world_lookup (self->world, id) : NULL;
	if (destructible == NULL)
		return FALSE;
	track = ensure_track (self, destructible);
	if (track == NULL)
		return FALSE;
	break_run (self, track);
	return TRUE;
}

gboolean
lrg_mmo_destruction_replicator_remove (LrgMmoDestructionReplicator *self,
                                       const gchar                 *id)
{
	Track *track;

	g_return_val_if_fail (LRG_IS_MMO_DESTRUCTION_REPLICATOR (self), FALSE);
	g_return_val_if_fail (id != NULL, FALSE);

	resolve_pending (self);
	if (!valid_id (id) || self->world == NULL)
		return FALSE;
	track = g_hash_table_lookup (self->by_id, id);
	if (track != NULL)
	{
		/* still registered (the same object): not removed */
		if (lrg_destruction_world_lookup (self->world, id) == track->destructible)
			return FALSE;
		retire_track (self, track);
		return TRUE;
	}
	if (lrg_destruction_world_lookup (self->world, id) != NULL || g_hash_table_contains (self->removed_ids, id))
		return FALSE;
	{
		/* it never changed: there is no track, only the removal */
		Removed *removed = g_new0 (Removed, 1);

		removed->id = g_strdup (id);
		g_ptr_array_add (self->removed, removed);
		g_hash_table_add (self->removed_ids, removed->id);
	}
	return TRUE;
}

static gint
compare_track_serial (gconstpointer a,
                      gconstpointer b)
{
	const Track *ta = *(Track *const *) a;
	const Track *tb = *(Track *const *) b;

	return (ta->serial > tb->serial) - (ta->serial < tb->serial);
}

guint
lrg_mmo_destruction_replicator_refresh (LrgMmoDestructionReplicator *self)
{
	g_autoptr(GPtrArray) gone = NULL;
	GHashTableIter       it;
	gpointer             value;
	guint64              tick;
	guint                found = 0;
	guint                i;

	g_return_val_if_fail (LRG_IS_MMO_DESTRUCTION_REPLICATOR (self), 0);

	if (self->world == NULL)
		return 0;
	resolve_pending (self);

	/* 1. changed destructibles that are no longer registered. Hash order
	 * is arbitrary, so they are retired by serial: the removal list (and
	 * with it every page) is the same on every run */
	gone = g_ptr_array_new ();
	g_hash_table_iter_init (&it, self->by_id);
	while (g_hash_table_iter_next (&it, NULL, &value))
	{
		Track *track = value;

		if (lrg_destruction_world_lookup (self->world, track->id) != track->destructible)
			g_ptr_array_add (gone, track);
	}
	g_ptr_array_sort (gone, compare_track_serial);
	for (i = 0; i < gone->len; i++)
		retire_track (self, g_ptr_array_index (gone, i));
	found += gone->len;

	/* 2. drift: the state now against the state right after the last
	 * change. Walk backwards: unwatching swaps the last entry in */
	tick = lrg_destruction_world_get_tick (self->world);
	for (i = self->watched->len; i > 0; i--)
	{
		Track   *track = g_ptr_array_index (self->watched, i - 1);
		guint64  sum = lrg_sim_stateful_checksum (LRG_SIM_STATEFUL (track->destructible));

		if (!track->checksum_valid)
		{
			/* changed without an event (mark_changed, a collapse): this
			 * is the first look at it; compare from the next refresh on */
			track->checksum = sum;
			track->checksum_tick = tick;
			track->checksum_valid = TRUE;
		}
		else if (sum != track->checksum)
		{
			/* it moved with time: a new revision, a new run, and the
			 * state as it is now becomes the reference */
			break_run (self, track);
			track->checksum = sum;
			track->checksum_tick = tick;
			track->checksum_valid = TRUE;
			found++;
		}
		else if (tick > track->checksum_tick)
		{
			/* the world stepped and it stood still: at rest, nothing to
			 * check until its next change. (Without a step in between
			 * nothing could have moved yet, so it stays watched.) */
			track->watched = FALSE;
			g_ptr_array_remove_index_fast (self->watched, i - 1);
		}
	}
	return found;
}

/* ==========================================================================
 * Public API: viewers and pages
 * ========================================================================== */

void
lrg_mmo_destruction_replicator_set_focus (LrgMmoDestructionReplicator *self,
                                          guint64                      viewer_id,
                                          const gchar                 *id)
{
	guint64 *key;

	g_return_if_fail (LRG_IS_MMO_DESTRUCTION_REPLICATOR (self));
	g_return_if_fail (viewer_id != 0);

	if (id == NULL || !valid_id (id))
	{
		g_hash_table_remove (self->focus, &viewer_id);
		return;
	}
	/* setting the same focus again (every cycle, usually) costs a lookup */
	if (g_strcmp0 (g_hash_table_lookup (self->focus, &viewer_id), id) == 0)
		return;
	key = g_new (guint64, 1);
	*key = viewer_id;
	g_hash_table_replace (self->focus, key, g_strdup (id));
}

/* bounds_distance2:
 * The squared distance from @p to a destructible's bounds box (0
 * inside); a 2D destructible is measured in XY only. */
static gdouble
bounds_distance2 (LrgDestructible *destructible,
                  const gdouble   *p)
{
	gdouble bmin[3];
	gdouble bmax[3];
	gdouble d2 = 0.0;
	guint   axes = lrg_destructible_get_dimension (destructible) == LRG_DESTRUCTION_DIMENSION_2D ? 2 : 3;
	guint   i;

	lrg_destructible_get_bounds (destructible, bmin, bmax);
	for (i = 0; i < axes; i++)
	{
		gdouble d = 0.0;

		if (p[i] < bmin[i])
			d = bmin[i] - p[i];
		else if (p[i] > bmax[i])
			d = p[i] - bmax[i];
		d2 += d * d;
	}
	return d2;
}

/* find_run_index:
 * The index of the first retained event a viewer at @base lacks, or
 * G_MAXUINT when @base does not lie on the track's run (it is older
 * than the run, or falls between two of its revisions). */
static guint
find_run_index (const Track *track,
                guint64      base)
{
	guint lo = 0;
	guint hi = track->event_revs->len;

	if (base == track->run_base)
		return 0;
	if (base < track->run_base)
		return G_MAXUINT;
	/* binary search for the event that produced @base */
	while (lo < hi)
	{
		guint   mid = lo + (hi - lo) / 2;
		guint64 rev = g_array_index (track->event_revs, guint64, mid);

		if (rev == base)
			return mid + 1;
		if (rev < base)
			lo = mid + 1;
		else
			hi = mid;
	}
	return G_MAXUINT;
}

/* compare_nearest:
 * Nearest first; among equally near ones the most changed, then the
 * oldest track, so the order never depends on memory layout. */
static gint
compare_nearest (gconstpointer a,
                 gconstpointer b)
{
	const Candidate *ca = *(Candidate *const *) a;
	const Candidate *cb = *(Candidate *const *) b;

	if (ca->dist2 != cb->dist2)
		return ca->dist2 < cb->dist2 ? -1 : 1;
	if (ca->gap != cb->gap)
		return ca->gap > cb->gap ? -1 : 1;
	return (ca->track->serial > cb->track->serial) - (ca->track->serial < cb->track->serial);
}

/* needs_transfer_guess:
 * For a viewer that is sent parts: whether a candidate that can only be sent as a
 * snapshot will, going by the last snapshot taken of it, need a
 * transfer in parts: it is larger than max-snapshot-bytes, or does not
 * fit a page with @room bytes. A guess (the size may be of an older
 * revision), used only to leave such a candidate alone while the
 * viewer's transfers are all taken. */
static gboolean
needs_transfer_guess (LrgMmoDestructionReplicator *self,
                      const Candidate             *cand,
                      gsize                        room)
{
	const Track *track = cand->track;

	return !cand->events_valid && track->snapshot_size > 0 &&
	       (track->snapshot_size > self->max_snapshot_bytes ||
	        UPDATE_OVERHEAD + track->id_len + track->snapshot_size > room);
}

/* place_part:
 * Puts the next part of a transfer on a page with @room bytes left: as
 * many snapshot bytes as fit, at least PART_MIN_DATA unless fewer
 * remain. Returns the bytes it takes, 0 when it does not fit. */
static gsize
place_part (Transfer  *transfer,
            gsize      room,
            Placement *out)
{
	gsize fixed = UPDATE_OVERHEAD + transfer->id_len + LRG_MMO_DESTRUCTION_PART_HEADER_BYTES;
	gsize left = transfer->total - transfer->offset;

	if (room < fixed + MIN (left, (gsize) PART_MIN_DATA))
		return 0;
	memset (out, 0, sizeof (*out));
	out->track = transfer->track;
	out->part = TRUE;
	out->transfer = transfer;
	out->revision = transfer->revision;
	transfer->pending = MIN (left, room - fixed);
	return fixed + transfer->pending;
}

/* place_open_parts:
 * Puts the next part of every open transfer that is in range and has
 * none on this page yet into @room, and appends the placements. The
 * room is shared evenly: each transfer is offered the room that is left
 * divided by the transfers still to serve (what one does not need goes
 * to those after it). When that share is too small for a part it is
 * offered the room divided by one transfer fewer, and so on down to all
 * of it: a small page is shared by as many transfers as it has room for
 * and the rest wait. Who is offered first rotates with every page that
 * carried a part (part_turn), so those that waited are first next time.
 * With one open transfer this is place_part() with the whole room.
 * Returns how many parts were placed. */
static guint
place_open_parts (Viewer *viewer,
                  gsize  *room,
                  GArray *placements)
{
	guint len = viewer->transfers->len;
	guint waiting = 0;
	guint placed = 0;
	guint k;

	for (k = 0; k < len; k++)
	{
		const Transfer *transfer = g_ptr_array_index (viewer->transfers, k);

		if (transfer->in_range && transfer->pending == 0)
			waiting++;
	}
	for (k = 0; k < len && waiting > 0; k++)
	{
		Transfer  *transfer = g_ptr_array_index (viewer->transfers, (viewer->part_turn + k) % len);
		Placement  placement;
		gsize      cost = 0;
		guint      among;

		if (!transfer->in_range || transfer->pending != 0)
			continue;
		for (among = waiting; among > 0 && cost == 0; among--)
			cost = place_part (transfer, *room / among, &placement);
		waiting--;
		if (cost == 0)
			continue;
		*room -= cost;
		placed++;
		g_array_append_val (placements, placement);
	}
	return placed;
}

/* open_transfer:
 * Makes @bytes (taken over) a transfer of @track's snapshot to the
 * viewer, starting at @offset, in the viewer's lowest free slot, and
 * places its first part on a page with @room bytes left. Returns the
 * bytes the part takes; 0 when it does not fit, and then no transfer was
 * opened. The caller has checked that the viewer may open one more. */
static gsize
open_transfer (Viewer    *viewer,
               Track     *track,
               GBytes    *bytes,
               guint64    checksum,
               guint64    tick,
               gsize      offset,
               gsize      room,
               Placement *out)
{
	Transfer *transfer = g_new0 (Transfer, 1);
	gsize     total = 0;
	gsize     cost;
	guint     slot = 0;
	guint     k;

	/* the lowest slot no open transfer has: the client keeps what it
	 * received by slot, and a first part in a slot replaces what the
	 * client still held there of a transfer this side gave up */
	for (k = 0; k < viewer->transfers->len; k++)
	{
		const Transfer *other = g_ptr_array_index (viewer->transfers, k);

		if (other->slot == slot)
		{
			slot++;
			k = (guint) -1;   /* look again from the start */
		}
	}
	transfer->id = g_strdup (track->id);
	transfer->id_len = track->id_len;
	transfer->serial = track->serial;
	transfer->data = g_bytes_get_data (bytes, &total);
	transfer->bytes = bytes;
	transfer->total = total;
	transfer->revision = track->revision;
	transfer->tick = tick;
	transfer->checksum = checksum;
	transfer->offset = offset;
	transfer->slot = slot;
	transfer->track = track;
	transfer->in_range = TRUE;
	g_ptr_array_add (viewer->transfers, transfer);
	cost = place_part (transfer, room, out);
	if (cost == 0)
		g_ptr_array_remove_index (viewer->transfers, viewer->transfers->len - 1);
	return cost;
}

/* start_transfer:
 * split-snapshots: pins a candidate's snapshot as a transfer of the
 * viewer and places its first part. At most the viewer's cap of
 * transfers run at once: beyond it the candidate waits. Returns the
 * bytes the part takes, 0 when nothing was placed. */
static gsize
start_transfer (LrgMmoDestructionReplicator *self,
                Viewer                      *viewer,
                Candidate                   *cand,
                gsize                        room,
                Placement                   *out)
{
	Track             *track = cand->track;
	g_autoptr(GBytes)  bytes = NULL;
	guint64            checksum = 0;
	guint64            tick = self->world != NULL ? lrg_destruction_world_get_tick (self->world) : 0;
	gsize              cost;

	if (viewer->transfers->len >= viewer->cap)
		return 0;
	bytes = track_whole (self, track, &checksum);
	if (bytes == NULL)
	{
		if (unsendable (self, track, TRUE))
			cand->dead = TRUE;
		return 0;
	}
	cost = open_transfer (viewer, track, g_bytes_ref (bytes), checksum, tick, 0, room, out);
	if (cost != 0)
	{
		/* what a viewer that loses its connection mid-transfer can be
		 * sent the rest of: the same buffer, until the track changes or
		 * a transfer of it starts with other bytes. When these bytes are
		 * the pinned ones again (compared, not only by checksum) the
		 * pinned buffer stays and this tick becomes another name for it,
		 * so that viewers that started at different ticks can all go on */
		if (track->pinned != NULL && track->pinned_revision == track->revision &&
		    track->pinned_checksum == checksum && g_bytes_equal (track->pinned, bytes))
		{
			guint k;

			for (k = 0; k < track->n_pinned_ticks && track->pinned_ticks[k] != tick; k++)
				;
			if (k == track->n_pinned_ticks)
			{
				/* full: the oldest name goes */
				if (track->n_pinned_ticks == PINNED_TICKS)
				{
					memmove (track->pinned_ticks, track->pinned_ticks + 1, (PINNED_TICKS - 1) * sizeof (guint64));
					track->n_pinned_ticks--;
				}
				track->pinned_ticks[track->n_pinned_ticks++] = tick;
			}
		}
		else
		{
			g_clear_pointer (&track->pinned, g_bytes_unref);
			track->pinned = g_steal_pointer (&bytes);
			track->pinned_revision = track->revision;
			track->pinned_checksum = checksum;
			track->pinned_ticks[0] = tick;
			track->n_pinned_ticks = 1;
		}
	}
	return cost;
}

/* find_claim:
 * The index of the resume claim a viewer's declaration holds for @id,
 * or -1. */
static gint
find_claim (const Hello *hello,
            const gchar *id)
{
	guint k;

	if (hello == NULL || hello->claims == NULL)
		return -1;
	for (k = 0; k < hello->claims->len; k++)
	{
		const Claim *claim = g_ptr_array_index (hello->claims, k);

		if (strcmp (claim->id, id) == 0)
			return (gint) k;
	}
	return -1;
}

/* claim_matches:
 * Whether the snapshot a client holds part of is the one the track's
 * last transfer pinned, and the track has not changed since: the same
 * revision, size and checksum, a tick a transfer of exactly these bytes
 * started at, and a place inside it to go on from. Then the bytes the
 * client lacks are bytes of that same block.
 * (A claim that names these four values by chance or by malice for
 * other bytes costs the client a refused last part, never a wrong
 * state: the replica checks the assembled block against the checksum.) */
static gboolean
claim_matches (const Track *track,
               const Claim *claim)
{
	guint k;

	if (track->pinned == NULL ||
	    track->pinned_revision != track->revision || claim->revision != track->revision ||
	    claim->total != (guint64) g_bytes_get_size (track->pinned) ||
	    claim->checksum != track->pinned_checksum ||
	    claim->received == 0 || claim->received >= claim->total)
		return FALSE;
	for (k = 0; k < track->n_pinned_ticks; k++)
		if (track->pinned_ticks[k] == claim->tick)
			return TRUE;
	return FALSE;
}

/* drop_claim:
 * Forgets the resume claim for @id, if any: it was used, or what was
 * sent instead makes it void. */
static void
drop_claim (Hello       *hello,
            const gchar *id)
{
	gint at = find_claim (hello, id);

	if (at >= 0)
		g_ptr_array_remove_index (hello->claims, (guint) at);
}

/* try_place:
 * Decides what a page with @room bytes left carries for a candidate:
 * the snapshot when it is wanted (or the only way) and fits, otherwise
 * as many of the missing events as fit. With @page_empty a snapshot
 * that fits no page of this budget is placed anyway and @lone is set;
 * for a viewer that is sent parts its first part is placed instead (and
 * that of a snapshot larger than max-snapshot-bytes), which starts a
 * transfer of the viewer's. Returns the bytes it takes, 0 when nothing was placed. */
static gsize
try_place (LrgMmoDestructionReplicator *self,
           Viewer                      *viewer,
           Candidate                   *cand,
           gsize                        room,
           gboolean                     page_empty,
           Placement                   *out,
           gboolean                    *lone)
{
	Track *track = cand->track;
	gsize  fixed = UPDATE_OVERHEAD + track->id_len;
	guint  n;

	*lone = FALSE;
	memset (out, 0, sizeof (*out));
	out->track = track;
	out->base = cand->base;

	if (cand->want_snapshot || !cand->events_valid)
	{
		gboolean encoded = snapshot_is_current (self, track);
		gboolean must = !cand->events_valid && page_empty;

		/* the viewer's transfers are all taken: what would need another
		 * waits, and is not serialized just to find that out again */
		if (viewer->split && viewer->transfers->len >= viewer->cap && needs_transfer_guess (self, cand, room))
			return 0;
		/* resume (0.24.2): the client still holds the first bytes of the
		 * snapshot this track's last transfer pinned, and the track has
		 * not changed. Go on from where the client stands, with those
		 * bytes, instead of serializing the state anew and sending all of
		 * it. Like any transfer it starts on an empty page. Looked at
		 * before track_snapshot() below, which would not touch the pinned
		 * bytes but is not needed then */
		if (viewer->split && !cand->events_valid)
		{
			gint at = find_claim (viewer->hello, track->id);

			if (at >= 0 && claim_matches (track, g_ptr_array_index (viewer->hello->claims, (guint) at)))
			{
				const Claim *claim = g_ptr_array_index (viewer->hello->claims, (guint) at);

				if (!page_empty || viewer->transfers->len >= viewer->cap)
					return 0;
				/* under the tick the client knows the snapshot by */
				return open_transfer (viewer, track, g_bytes_ref (track->pinned), track->pinned_checksum,
				                      claim->tick, (gsize) claim->received, room, out);
			}
			/* a claim for another snapshot (the destructible changed, or
			 * another transfer replaced the pinned bytes) is void: the
			 * transfer starts at offset 0, which makes the client drop
			 * what it held */
			if (at >= 0)
				g_ptr_array_remove_index (viewer->hello->claims, (guint) at);
		}
		if (!encoded && !must && track->snapshot_size > 0 && fixed + track->snapshot_size > room)
		{
			/* its last snapshot would not have fitted here: do not
			 * serialize a new one only to find out the same. It gets
			 * its turn on an empty page as the round-robin head */
			if (!cand->events_valid)
				return 0;
		}
		else if (track_snapshot (self, track) != NULL)
		{
			gsize cost = fixed + track->snapshot_size;

			if (cost <= room || (!cand->events_valid && page_empty))
			{
				/* an empty page has the whole budget: a snapshot that
				 * does not fit it fits no page, and goes alone; or, with
				 * split-snapshots, in parts within the budget */
				if (cost > room && viewer->split)
					return start_transfer (self, viewer, cand, room, out);
				*lone = cost > room;
				out->snapshot = TRUE;
				out->revision = track->revision;
				return cost;
			}
			if (!cand->events_valid)
				return 0;
			/* the snapshot would be smaller but does not fit here: events */
		}
		else if (!cand->events_valid)
		{
			/* larger than max-snapshot-bytes: with split-snapshots it
			 * goes in parts, starting on an empty page like the lone
			 * snapshot it replaces */
			if (viewer->split && !unsendable (self, track, TRUE))
				return page_empty ? start_transfer (self, viewer, cand, room, out) : 0;
			cand->dead = TRUE;
			return 0;
		}
	}

	if (room < fixed + LRG_DAMAGE_EVENT_BYTES)
		return 0;
	n = (guint) MIN ((gsize) cand->n_missing, (room - fixed) / LRG_DAMAGE_EVENT_BYTES);
	out->first = cand->first;
	out->n = n;
	out->revision = g_array_index (track->event_revs, guint64, cand->first + n - 1);
	return fixed + (gsize) n * LRG_DAMAGE_EVENT_BYTES;
}

GVariant *
lrg_mmo_destruction_replicator_build_page (LrgMmoDestructionReplicator  *self,
                                           guint64                       viewer_id,
                                           gdouble                       x,
                                           gdouble                       y,
                                           gdouble                       z,
                                           gdouble                       radius,
                                           guint                         budget,
                                           gboolean                     *more,
                                           GError                      **error)
{
	g_autoptr(GPtrArray) in_range = NULL;
	g_autoptr(GPtrArray) rest = NULL;
	GVariantBuilder      updates;
	GVariantBuilder      removals;
	Viewer              *viewer;
	GArray              *cands;
	GArray              *placements;
	Candidate           *head = NULL;
	Candidate           *focus = NULL;
	Candidate           *slots[2];
	const gchar         *focus_id;
	GVariant            *page;
	gdouble              pos[3];
	gdouble              bmin[3];
	gdouble              bmax[3];
	gsize                room;
	guint                removal_end;
	gboolean             removals_left = FALSE;
	gboolean             page_empty;
	gboolean             lone_page = FALSE;
	gboolean             head_placed = FALSE;
	gboolean             remaining = FALSE;
	gboolean             part_first = FALSE;
	gboolean             parts_led = FALSE;
	gboolean             slot_beyond_first = FALSE;
	guint                n_parts = 0;
	guint                n_led = 0;
	guint64              tick;
	guint                i;

	g_return_val_if_fail (LRG_IS_MMO_DESTRUCTION_REPLICATOR (self), NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	if (more != NULL)
		*more = FALSE;
	if (self->world == NULL || viewer_id == 0 || !isfinite (x) || !isfinite (y) || !isfinite (z) ||
	    !isfinite (radius) || radius < 0.0 ||
	    budget < LRG_MMO_DESTRUCTION_MIN_BUDGET || budget > LRG_MMO_DESTRUCTION_MAX_BUDGET ||
	    self->sequence == G_MAXUINT64)
	{
		g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
		                     "Invalid viewer, position, radius or budget");
		return NULL;
	}

	/* the same page until it is acknowledged */
	viewer = g_hash_table_lookup (self->viewers, &viewer_id);
	if (viewer != NULL && viewer->pending != NULL)
	{
		if (more != NULL)
			*more = viewer->more;
		return g_variant_ref (viewer->pending);
	}
	if (viewer == NULL)
	{
		guint64 *key;

		if (g_hash_table_size (self->viewers) >= self->max_viewers)
		{
			g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_NO_SPACE, "Viewer capacity reached");
			return NULL;
		}
		key = g_new (guint64, 1);
		*key = viewer_id;
		viewer = g_new0 (Viewer, 1);
		viewer->pending_updates = g_array_new (FALSE, FALSE, sizeof (Change));
		viewer->transfers = g_ptr_array_new_with_free_func (transfer_free);
		g_hash_table_insert (self->viewers, key, viewer);
	}
	resolve_pending (self);
	note_world (self);
	tick = lrg_destruction_world_get_tick (self->world);
	g_array_set_size (viewer->pending_updates, 0);
	/* what this viewer's client reads, as its host declared it: parts
	 * only for a client that said so (an old client refuses a page with
	 * one and is stuck on it), several transfers at once only for one
	 * that keeps them apart. Undeclared, the viewer is served exactly as
	 * with split-snapshots off */
	viewer->hello = g_hash_table_lookup (self->hellos, &viewer_id);
	viewer->split = self->split_snapshots && viewer->hello != NULL &&
	                viewer->hello->version >= LRG_MMO_DESTRUCTION_PROTOCOL_VERSION_PARTS;
	viewer->cap = !viewer->split ? 0
	            : viewer->hello->version >= LRG_MMO_DESTRUCTION_PROTOCOL_VERSION_TRANSFERS
	              ? MIN (self->max_open_transfers, viewer->hello->max_transfers)
	              : 1;
	for (i = viewer->transfers->len; i > 0; i--)
	{
		Transfer *transfer = g_ptr_array_index (viewer->transfers, i - 1);

		/* nothing of it is on a page now; split-snapshots turned off (or
		 * a declaration taken back) ends it, and so does a cap lowered
		 * to or below its slot */
		transfer->pending = 0;
		transfer->in_range = FALSE;
		transfer->track = NULL;
		if (transfer->slot >= viewer->cap)
			g_ptr_array_remove_index (viewer->transfers, i - 1);
	}
	focus_id = g_hash_table_lookup (self->focus, &viewer_id);
	room = (gsize) budget - PAGE_OVERHEAD - strlen (self->zone);

	/* 1. removals first: every destructible that left since the last
	 * acknowledged page, as many as fit */
	g_variant_builder_init (&removals, G_VARIANT_TYPE ("as"));
	for (removal_end = viewer->removed_cursor; removal_end < self->removed->len; removal_end++)
	{
		const Removed *removed = g_ptr_array_index (self->removed, removal_end);
		gsize          cost = REMOVAL_OVERHEAD + strlen (removed->id);

		if (cost > room)
		{
			removals_left = TRUE;
			break;
		}
		room -= cost;
		g_variant_builder_add (&removals, "s", removed->id);
	}
	page_empty = removal_end == viewer->removed_cursor;

	cands = self->scratch_candidates;
	placements = self->scratch_placements;
	g_array_set_size (cands, 0);
	g_array_set_size (placements, 0);

	/* 2. the interest query: changed destructibles whose bounds lie
	 * within the radius and whose revision the viewer does not have. A
	 * page still full of removals carries no updates */
	if (!removals_left)
	{
		pos[0] = x;
		pos[1] = y;
		pos[2] = z;
		for (i = 0; i < 3; i++)
		{
			bmin[i] = pos[i] - radius;
			bmax[i] = pos[i] + radius;
		}
		in_range = lrg_destruction_world_query_box (self->world, bmin, bmax);
		for (i = 0; i < in_range->len; i++)
		{
			LrgDestructible *destructible = g_ptr_array_index (in_range, i);
			Track           *track = g_hash_table_lookup (self->by_object, destructible);
			Candidate        cand;

			if (track == NULL)
				continue;
			if (viewer->transfers->len > 0)
			{
				Transfer *transfer = NULL;
				guint     k;

				/* at most the cap of them (32): no table needed */
				for (k = 0; k < viewer->transfers->len && transfer == NULL; k++)
					if (((Transfer *) g_ptr_array_index (viewer->transfers, k))->serial == track->serial)
						transfer = g_ptr_array_index (viewer->transfers, k);
				if (transfer != NULL)
				{
					/* its snapshot is on its way in parts: until the last
					 * part is acknowledged nothing else is sent for it
					 * (the client has no baseline that events could
					 * continue) */
					if (bounds_distance2 (destructible, pos) <= radius * radius)
					{
						transfer->in_range = TRUE;
						transfer->track = track;
					}
					continue;
				}
			}
			memset (&cand, 0, sizeof (cand));
			cand.track = track;
			cand.base = id_map_get (&viewer->baseline, track->serial);
			if (cand.base == track->revision)
				continue;
			cand.dist2 = bounds_distance2 (destructible, pos);
			if (cand.dist2 > radius * radius)
				continue;
			cand.gap = track->revision - cand.base;
			/* serials after the cursor come first, wrapping */
			cand.rank = track->serial - viewer->cursor - 1;
			cand.first = find_run_index (track, cand.base);
			cand.events_valid = cand.first != G_MAXUINT;
			if (cand.events_valid)
			{
				cand.n_missing = track->event_revs->len - cand.first;
				/* a sealed run ends before the current revision: its
				 * events are worth sending only while they are fresh,
				 * and a viewer that has them all needs the snapshot */
				if (track->sealed &&
				    (cand.n_missing == 0 || tick - track->last_event_tick > self->event_grace))
					cand.events_valid = FALSE;
			}
			if (cand.events_valid)
			{
				/* the last snapshot taken of it tells how big one is;
				 * until one was taken, events are the cheap guess */
				cand.want_snapshot = track->snapshot_size > 0 &&
				                     track->snapshot_size < (gsize) cand.n_missing * LRG_DAMAGE_EVENT_BYTES;
			}
			g_array_append_val (cands, cand);
		}
	}

	/* 2b. the transfers in flight (split-snapshots). One ends without
	 * its last part when its destructible left the world or the viewer's
	 * range: the client drops what it has when the removal arrives or its
	 * slot is used again. Otherwise this page carries its next part:
	 * first, with the whole page (shared with the viewer's other
	 * transfers), on every second page; on the pages between, the others
	 * are served first by the usual rules and the parts get the room they
	 * leave, so a long transfer starves nobody and nobody starves it */
	if (viewer->transfers->len > 0 && !removals_left)
	{
		for (i = viewer->transfers->len; i > 0; i--)
			if (!((Transfer *) g_ptr_array_index (viewer->transfers, i - 1))->in_range)
				g_ptr_array_remove_index (viewer->transfers, i - 1);
		if (viewer->transfers->len > 0 && !viewer->others_first)
		{
			n_led = place_open_parts (viewer, &room, placements);
			if (n_led != 0)
			{
				n_parts += n_led;
				page_empty = FALSE;
				part_first = TRUE;
				parts_led = TRUE;
			}
		}
	}

	/* 3. the two reserved places: the focus and the round-robin head.
	 * The head is the changed destructible that comes next after the
	 * cursor; one whose state is too large to send is passed over, and
	 * so is one that needs a transfer while the viewer's are all taken (it
	 * stays a candidate for the rest of the page, and for later pages) */
	for (;;)
	{
		head = NULL;
		focus = NULL;
		for (i = 0; i < cands->len; i++)
		{
			Candidate *cand = &g_array_index (cands, Candidate, i);

			if (cand->dead)
				continue;
			if (focus_id != NULL && strcmp (cand->track->id, focus_id) == 0)
				focus = cand;
			else if (!cand->deferred && (head == NULL || cand->rank < head->rank))
				head = cand;
		}
		if (head != NULL && viewer->split && viewer->transfers->len >= viewer->cap &&
		    !unsendable (self, head->track, TRUE) && needs_transfer_guess (self, head, room))
		{
			head->deferred = TRUE;
			continue;
		}
		if (head == NULL || head->events_valid || !unsendable (self, head->track, viewer->split))
			break;
		head->dead = TRUE;
	}
	/* normally the focus goes first; when the head was crowded off the
	 * last page it goes first, so a focus that changes every tick cannot
	 * starve the others */
	slots[0] = viewer->owed ? head : focus;
	slots[1] = viewer->owed ? focus : head;
	for (i = 0; i < 2 && !lone_page; i++)
	{
		Candidate *cand = slots[i];
		Placement  placement;
		gsize      cost;

		if (cand == NULL)
			continue;
		cost = try_place (self, viewer, cand, room, page_empty, &placement, &lone_page);
		if (cost == 0)
			continue;
		room = lone_page ? 0 : room - cost;
		if (placement.part)
		{
			/* a transfer started (or went on after a reconnect) here: its
			 * first part leads this page */
			part_first = TRUE;
			n_parts++;
		}
		/* whatever the viewer claimed to hold of this destructible's
		 * snapshot is used up or void now */
		drop_claim (viewer->hello, cand->track->id);
		page_empty = FALSE;
		cand->placed = TRUE;
		if (cand == head)
			head_placed = TRUE;
		g_array_append_val (placements, placement);
	}

	/* 4. the rest, nearest first, while anything can still fit */
	if (!lone_page && cands->len + n_led > placements->len)
	{
		rest = g_ptr_array_new ();
		for (i = 0; i < cands->len; i++)
		{
			Candidate *cand = &g_array_index (cands, Candidate, i);

			if (!cand->placed && !cand->dead && cand != head && cand != focus)
				g_ptr_array_add (rest, cand);
		}
		g_ptr_array_sort (rest, compare_nearest);
		for (i = 0; i < rest->len && room >= UPDATE_OVERHEAD + 1 + LRG_DAMAGE_EVENT_BYTES; i++)
		{
			Candidate *cand = g_ptr_array_index (rest, i);
			Placement  placement;
			gboolean   lone = FALSE;
			gsize      cost = try_place (self, viewer, cand, room, FALSE, &placement, &lone);

			if (cost == 0)
				continue;
			room -= cost;
			drop_claim (viewer->hello, cand->track->id);
			cand->placed = TRUE;
			g_array_append_val (placements, placement);
		}
	}

	/* 4b. the transfers' parts on a page that served the others first:
	 * whatever room they left (a transfer that started on this page has
	 * its part already) */
	if (viewer->transfers->len > 0 && !parts_led && !removals_left && !lone_page)
		n_parts += place_open_parts (viewer, &room, placements);

	/* 5. the page */
	g_variant_builder_init (&updates, G_VARIANT_TYPE ("a(sytttay)"));
	for (i = 0; i < placements->len; i++)
	{
		const Placement *placement = &g_array_index (placements, Placement, i);
		Track           *track = placement->track;
		Change           change;

		if (placement->part)
		{
			/* a slice of the pinned snapshot behind its header: where it
			 * belongs (offset, total), which snapshot it is of (revision
			 * in the update, tick and whole checksum here) */
			const Transfer   *transfer = placement->transfer;
			gsize             size = LRG_MMO_DESTRUCTION_PART_HEADER_BYTES + transfer->pending;
			g_autofree guint8 *payload = g_malloc (size);
			guint32           magic = GUINT32_TO_LE (LRG_MMO_DESTRUCTION_PART_MAGIC);
			guint32           slot = GUINT32_TO_LE ((guint32) transfer->slot);
			guint64           field;

			/* the slot: 0 for a viewer with one transfer at a time, which
			 * is the flags field of 0.24.1, always 0 */
			if (transfer->slot != 0)
				slot_beyond_first = TRUE;
			memcpy (payload, &magic, 4);
			memcpy (payload + 4, &slot, 4);
			field = GUINT64_TO_LE (transfer->tick);
			memcpy (payload + 8, &field, 8);
			field = GUINT64_TO_LE ((guint64) transfer->offset);
			memcpy (payload + 16, &field, 8);
			field = GUINT64_TO_LE ((guint64) transfer->total);
			memcpy (payload + 24, &field, 8);
			field = GUINT64_TO_LE (transfer->checksum);
			memcpy (payload + 32, &field, 8);
			memcpy (payload + LRG_MMO_DESTRUCTION_PART_HEADER_BYTES, transfer->data + transfer->offset,
			        transfer->pending);
			g_variant_builder_add (&updates, "(syttt@ay)", transfer->id,
			                       (guchar) LRG_MMO_DESTRUCTION_UPDATE_SNAPSHOT_PART,
			                       (guint64) 0, transfer->revision, fnv1a (payload, size),
			                       g_variant_new_fixed_array (G_VARIANT_TYPE_BYTE, payload, size, 1));
			/* a snapshot sent in parts counts once, at its first part */
			if (transfer->offset == 0)
				self->snapshots_sent++;
			if (transfer->offset + transfer->pending < transfer->total)
			{
				remaining = TRUE;
				continue;
			}
			/* the last part: acknowledged, the viewer holds the pinned
			 * snapshot's revision; what happened to the destructible
			 * since follows by the usual rules */
			if (track != NULL && track->revision != transfer->revision)
				remaining = TRUE;
			change.serial = transfer->serial;
			change.revision = transfer->revision;
			g_array_append_val (viewer->pending_updates, change);
			continue;
		}
		change.serial = track->serial;
		change.revision = placement->revision;
		g_array_append_val (viewer->pending_updates, change);
		if (placement->snapshot)
		{
			g_variant_builder_add_value (&updates, track->snapshot);
			self->snapshots_sent++;
		}
		else
		{
			const guint8 *data = track->event_bytes->data + (gsize) placement->first * LRG_DAMAGE_EVENT_BYTES;
			gsize         size = (gsize) placement->n * LRG_DAMAGE_EVENT_BYTES;

			g_variant_builder_add (&updates, "(syttt@ay)", track->id,
			                       (guchar) LRG_MMO_DESTRUCTION_UPDATE_EVENTS,
			                       placement->base, placement->revision, fnv1a (data, size),
			                       g_variant_new_fixed_array (G_VARIANT_TYPE_BYTE, data, size, 1));
			self->events_sent += placement->n;
			/* part of the run is still to come, or the snapshot that
			 * follows a sealed run */
			if (placement->first + placement->n < track->event_revs->len || track->sealed)
				remaining = TRUE;
		}
	}
	for (i = 0; i < cands->len; i++)
	{
		const Candidate *cand = &g_array_index (cands, Candidate, i);

		if (!cand->placed && !cand->dead)
			remaining = TRUE;
	}
	remaining = remaining || removals_left;
	/* a transfer that got no part on this page goes on with the next */
	for (i = 0; i < viewer->transfers->len; i++)
		if (((const Transfer *) g_ptr_array_index (viewer->transfers, i))->pending == 0)
			remaining = TRUE;

	/* only a page with a part has another version number: an older
	 * replica refuses it whole, and every other page is what it was.
	 * One part in slot 0 is the page 0.24.1 built (version 3); several
	 * parts, or a part in another slot, need a replica that keeps
	 * transfers apart by slot (version 4) */
	page = g_variant_ref_sink (g_variant_new ("(ustt@a(sytttay)@as)",
	                                          (guint32) (n_parts == 0 ? LRG_MMO_DESTRUCTION_PROTOCOL_VERSION
	                                                     : n_parts > 1 || slot_beyond_first
	                                                       ? LRG_MMO_DESTRUCTION_PROTOCOL_VERSION_TRANSFERS
	                                                       : LRG_MMO_DESTRUCTION_PROTOCOL_VERSION_PARTS),
	                                          self->zone, ++self->sequence,
	                                          lrg_destruction_world_get_tick (self->world),
	                                          g_variant_builder_end (&updates),
	                                          g_variant_builder_end (&removals)));
	viewer->sequence = self->sequence;
	viewer->more = remaining;
	/* a page that carries nothing changes no baseline: it is not kept
	 * pending, so the next request is answered with what happened since
	 * instead of waiting a round trip for an acknowledgement of nothing */
	viewer->pending_empty = placements->len == 0 && removal_end == viewer->removed_cursor;
	if (!viewer->pending_empty)
		viewer->pending = g_variant_ref (page);
	viewer->pending_removed_cursor = removal_end;
	/* the round-robin resumes after the head it served; a head that did
	 * not get on the page is owed the first place of the next one */
	viewer->pending_cursor = head_placed ? head->track->serial : viewer->cursor;
	viewer->pending_owed = head != NULL && !head_placed && !head->dead;
	if (viewer->pending_empty)
		viewer->owed = viewer->pending_owed;
	/* after a page the parts led, the others lead the next one */
	viewer->pending_others_first = viewer->transfers->len > 0 && part_first;
	/* and another transfer is offered room first */
	viewer->pending_part_turn = viewer->part_turn + (n_parts != 0 ? 1 : 0);
	if (more != NULL)
		*more = remaining;
	self->pages_built++;
	self->bytes_built += g_variant_get_size (page);
	return page;
}

gboolean
lrg_mmo_destruction_replicator_acknowledge (LrgMmoDestructionReplicator  *self,
                                            guint64                       viewer_id,
                                            guint64                       sequence,
                                            GError                      **error)
{
	Viewer *viewer;
	guint   i;

	g_return_val_if_fail (LRG_IS_MMO_DESTRUCTION_REPLICATOR (self), FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

	viewer = g_hash_table_lookup (self->viewers, &viewer_id);
	/* the last page was empty and is not pending: nothing to do */
	if (viewer != NULL && viewer->pending == NULL && viewer->pending_empty && viewer->sequence == sequence)
		return TRUE;
	if (viewer == NULL || viewer->pending == NULL || viewer->sequence != sequence)
	{
		g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA, "No matching pending page");
		return FALSE;
	}
	/* the baseline takes exactly the page's own changes: removed tracks
	 * leave it, updated ones get the revision the page brought */
	for (i = viewer->removed_cursor; i < viewer->pending_removed_cursor; i++)
	{
		const Removed *removed = g_ptr_array_index (self->removed, i);

		if (removed->serial != 0)
			id_map_remove (&viewer->baseline, removed->serial);
	}
	for (i = 0; i < viewer->pending_updates->len; i++)
	{
		const Change *change = &g_array_index (viewer->pending_updates, Change, i);

		id_map_set (&viewer->baseline, change->serial, change->revision);
	}
	g_array_set_size (viewer->pending_updates, 0);
	viewer->removed_cursor = viewer->pending_removed_cursor;
	viewer->cursor = viewer->pending_cursor;
	viewer->owed = viewer->pending_owed;
	viewer->others_first = viewer->pending_others_first;
	viewer->part_turn = viewer->pending_part_turn;
	for (i = viewer->transfers->len; i > 0; i--)
	{
		Transfer *transfer = g_ptr_array_index (viewer->transfers, i - 1);

		/* the part the page carried has arrived; after the last one the
		 * transfer is over (the baseline took its revision above) */
		transfer->offset += transfer->pending;
		transfer->pending = 0;
		if (transfer->offset >= transfer->total)
			g_ptr_array_remove_index (viewer->transfers, i - 1);
	}
	/* with no transfer left nothing alternates */
	if (viewer->transfers->len == 0)
		viewer->others_first = FALSE;
	g_clear_pointer (&viewer->pending, g_variant_unref);
	return TRUE;
}

void
lrg_mmo_destruction_replicator_forget (LrgMmoDestructionReplicator *self,
                                       guint64                      viewer_id)
{
	g_return_if_fail (LRG_IS_MMO_DESTRUCTION_REPLICATOR (self));

	g_hash_table_remove (self->viewers, &viewer_id);
	g_hash_table_remove (self->focus, &viewer_id);
	/* the declaration was the old connection's: the next one's client
	 * may be another build */
	g_hash_table_remove (self->hellos, &viewer_id);
}

void
lrg_mmo_destruction_replicator_set_viewer_protocol (LrgMmoDestructionReplicator *self,
                                                    guint64                      viewer_id,
                                                    guint                        version,
                                                    guint                        max_transfers)
{
	Hello *hello;

	g_return_if_fail (LRG_IS_MMO_DESTRUCTION_REPLICATOR (self));
	g_return_if_fail (viewer_id != 0);

	hello = g_hash_table_lookup (self->hellos, &viewer_id);
	if (version < LRG_MMO_DESTRUCTION_PROTOCOL_VERSION_PARTS)
	{
		/* no parts: the same as never declared. Transfers in flight end
		 * when the viewer's next page is built */
		if (hello != NULL)
			g_hash_table_remove (self->hellos, &viewer_id);
		return;
	}
	if (hello == NULL)
	{
		guint64 *key = g_new (guint64, 1);

		*key = viewer_id;
		hello = g_new0 (Hello, 1);
		g_hash_table_insert (self->hellos, key, hello);
	}
	hello->version = version;
	hello->max_transfers = CLAMP (max_transfers, 1, MAX_OPEN_TRANSFERS);
}

gboolean
lrg_mmo_destruction_replicator_resume_transfer (LrgMmoDestructionReplicator *self,
                                                guint64                      viewer_id,
                                                const gchar                 *id,
                                                guint64                      revision,
                                                guint64                      tick,
                                                guint64                      total,
                                                guint64                      checksum,
                                                guint64                      received)
{
	Hello  *hello;
	Track  *track;
	Claim  *claim;
	Claim   probe;
	Viewer *viewer;
	guint   k;

	g_return_val_if_fail (LRG_IS_MMO_DESTRUCTION_REPLICATOR (self), FALSE);
	g_return_val_if_fail (id != NULL, FALSE);

	/* only for a viewer whose client reads parts, and only for a snapshot
	 * this replicator still holds as its last transfer pinned it: any
	 * other claim is not kept, and the transfer will start at offset 0 */
	hello = g_hash_table_lookup (self->hellos, &viewer_id);
	if (hello == NULL || !self->split_snapshots || !valid_id (id))
		return FALSE;
	resolve_pending (self);
	track = g_hash_table_lookup (self->by_id, id);
	memset (&probe, 0, sizeof (probe));
	probe.revision = revision;
	probe.tick = tick;
	probe.total = total;
	probe.checksum = checksum;
	probe.received = received;
	drop_claim (hello, id);
	if (track == NULL || !claim_matches (track, &probe))
		return FALSE;
	/* a transfer of it is already running for this viewer: nothing to
	 * resume */
	viewer = g_hash_table_lookup (self->viewers, &viewer_id);
	for (k = 0; viewer != NULL && k < viewer->transfers->len; k++)
		if (((const Transfer *) g_ptr_array_index (viewer->transfers, k))->serial == track->serial)
			return FALSE;
	if (hello->claims == NULL)
		hello->claims = g_ptr_array_new_with_free_func (claim_free);
	if (hello->claims->len >= MAX_OPEN_TRANSFERS)
		return FALSE;
	claim = g_new0 (Claim, 1);
	*claim = probe;
	claim->id = g_strdup (id);
	g_ptr_array_add (hello->claims, claim);
	return TRUE;
}

guint64
lrg_mmo_destruction_replicator_get_viewer_revision (LrgMmoDestructionReplicator *self,
                                                    guint64                      viewer_id,
                                                    const gchar                 *id)
{
	Viewer *viewer;
	Track  *track;

	g_return_val_if_fail (LRG_IS_MMO_DESTRUCTION_REPLICATOR (self), 0);
	g_return_val_if_fail (id != NULL, 0);

	viewer = g_hash_table_lookup (self->viewers, &viewer_id);
	track = g_hash_table_lookup (self->by_id, id);
	if (viewer == NULL || track == NULL)
		return 0;
	return id_map_get (&viewer->baseline, track->serial);
}

void
lrg_mmo_destruction_replicator_get_counters (LrgMmoDestructionReplicator *self,
                                             guint64                     *pages,
                                             guint64                     *events,
                                             guint64                     *snapshots,
                                             guint64                     *encodings,
                                             guint64                     *bytes)
{
	g_return_if_fail (LRG_IS_MMO_DESTRUCTION_REPLICATOR (self));

	if (pages != NULL)
		*pages = self->pages_built;
	if (events != NULL)
		*events = self->events_sent;
	if (snapshots != NULL)
		*snapshots = self->snapshots_sent;
	if (encodings != NULL)
		*encodings = self->encodings_built;
	if (bytes != NULL)
		*bytes = self->bytes_built;
}
