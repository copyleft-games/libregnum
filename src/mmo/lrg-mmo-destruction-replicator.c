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
 *   a per-viewer Transfer and sent as parts on consecutive pages; one
 *   transfer runs per viewer, so a viewer pins at most
 *   max-split-snapshot-bytes, and viewers that start in the same tick
 *   share the bytes.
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

	/* split-snapshots only: the snapshot bytes of a state larger than
	 * max-snapshot-bytes (which has no shared record), kept for the
	 * transfers that start in the tick they were taken at */
	GBytes          *whole;
	guint64          whole_revision;
	guint64          whole_tick;
	guint64          whole_checksum;  /* FNV-1a of the bytes */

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
} Transfer;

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
	Transfer *transfer;               /* the snapshot being sent in parts, or NULL */
	gboolean  others_first;           /* the next page serves the others before the part */
	gboolean  pending_others_first;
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
	gboolean  part;                   /* a part of the viewer's transfer */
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
	guint64              sequence;

	guint                max_events;
	guint                max_snapshot_bytes;
	guint                max_viewers;
	gboolean             track_drift;
	guint                event_grace;
	gboolean             split_snapshots;
	guint                max_split_snapshot_bytes;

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
	g_clear_pointer (&viewer->transfer, transfer_free);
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

			if (viewer->transfer != NULL && viewer->transfer->serial == track->serial)
				g_clear_pointer (&viewer->transfer, transfer_free);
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

/* known_oversize:
 * Whether the state at the track's current revision was measured and is
 * empty or larger than max-snapshot-bytes (as the limit is now). */
static gboolean
known_oversize (LrgMmoDestructionReplicator *self,
                const Track                 *track)
{
	return track->measured && track->snapshot_revision == track->revision &&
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
 * cannot reach a viewer at all: empty, or larger than the limit (with
 * split-snapshots the limit of a transfer in parts). Without
 * split-snapshots this is known_oversize(). */
static gboolean
unsendable (LrgMmoDestructionReplicator *self,
            const Track                 *track)
{
	if (!self->split_snapshots)
		return known_oversize (self, track);
	return track->measured && track->snapshot_revision == track->revision &&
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
	return track->snapshot != NULL && track->snapshot_revision == track->revision &&
	       (self->world == NULL || track->snapshot_tick == lrg_destruction_world_get_tick (self->world));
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
	if (track->snapshot_revision == track->revision && track->snapshot == NULL && known_oversize (self, track))
		return NULL;
	/* the destructible's self-contained snapshot (protocol 2): its own
	 * state plus what it keeps elsewhere (voxel chunks, debris records);
	 * for most types exactly its LrgSimStateful bytes */
	state = lrg_destructible_save_snapshot (track->destructible);
	data = g_bytes_get_data (state, &size);
	track->snapshot_revision = track->revision;
	track->snapshot_tick = self->world != NULL ? lrg_destruction_world_get_tick (self->world) : 0;
	track->snapshot_size = size;
	track->measured = TRUE;
	g_clear_pointer (&track->snapshot, g_variant_unref);
	g_clear_pointer (&track->whole, g_bytes_unref);
	if (self->split_snapshots && known_oversize (self, track) && !unsendable (self, track))
	{
		/* too large to send whole, but not to send in parts: keep the
		 * bytes that were just taken for the transfer that starts now */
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

	if (track->whole != NULL && track->whole_revision == track->revision && track->whole_tick == tick)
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
	if (unsendable (self, track))
		return NULL;
	if (track->whole == NULL || track->whole_revision != track->revision || track->whole_tick != tick)
	{
		/* measured in an earlier tick: the bytes as they are now */
		g_autoptr(GBytes) state = lrg_destructible_save_snapshot (track->destructible);
		gsize             size = 0;
		const guint8     *data = g_bytes_get_data (state, &size);

		g_clear_pointer (&track->whole, g_bytes_unref);
		track->snapshot_tick = tick;
		track->snapshot_size = size;
		if (unsendable (self, track) || !known_oversize (self, track))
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
	 * %LRG_MMO_DESTRUCTION_PROTOCOL_VERSION_PARTS, which a replica older
	 * than 0.24.1 refuses: turn it on only when every client is 0.24.1
	 * or later (a client that refuses a page never acknowledges it and
	 * gets nothing more).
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
	self->scratch_candidates = g_array_new (FALSE, TRUE, sizeof (Candidate));
	self->scratch_placements = g_array_new (FALSE, TRUE, sizeof (Placement));
	self->max_events = 64;
	self->max_snapshot_bytes = 8 * 1024 * 1024;
	self->max_viewers = 4096;
	self->track_drift = TRUE;
	self->event_grace = 30;
	self->max_split_snapshot_bytes = 64 * 1024 * 1024;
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
 * split-snapshots: whether a candidate that can only be sent as a
 * snapshot will, going by the last snapshot taken of it, need a
 * transfer in parts: it is larger than max-snapshot-bytes, or does not
 * fit a page with @room bytes. A guess (the size may be of an older
 * revision), used only to leave such a candidate alone while another
 * transfer runs. */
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
 * Puts the next part of the viewer's transfer on a page with @room
 * bytes left: as many snapshot bytes as fit, at least PART_MIN_DATA
 * unless fewer remain. Returns the bytes it takes, 0 when it does not
 * fit. */
static gsize
place_part (Viewer    *viewer,
            Track     *track,
            gsize      room,
            Placement *out)
{
	Transfer *transfer = viewer->transfer;
	gsize     fixed = UPDATE_OVERHEAD + transfer->id_len + LRG_MMO_DESTRUCTION_PART_HEADER_BYTES;
	gsize     left = transfer->total - transfer->offset;

	if (room < fixed + MIN (left, (gsize) PART_MIN_DATA))
		return 0;
	memset (out, 0, sizeof (*out));
	out->track = track;
	out->part = TRUE;
	out->revision = transfer->revision;
	transfer->pending = MIN (left, room - fixed);
	return fixed + transfer->pending;
}

/* start_transfer:
 * split-snapshots: pins a candidate's snapshot as the viewer's transfer
 * and places its first part. One transfer runs per viewer: while
 * another is in flight the candidate waits. Returns the bytes the part
 * takes, 0 when nothing was placed. */
static gsize
start_transfer (LrgMmoDestructionReplicator *self,
                Viewer                      *viewer,
                Candidate                   *cand,
                gsize                        room,
                Placement                   *out)
{
	Track             *track = cand->track;
	g_autoptr(GBytes)  bytes = NULL;
	Transfer          *transfer;
	guint64            checksum = 0;
	gsize              total = 0;
	gsize              cost;

	if (viewer->transfer != NULL)
		return 0;
	bytes = track_whole (self, track, &checksum);
	if (bytes == NULL)
	{
		if (unsendable (self, track))
			cand->dead = TRUE;
		return 0;
	}
	transfer = g_new0 (Transfer, 1);
	transfer->id = g_strdup (track->id);
	transfer->id_len = track->id_len;
	transfer->serial = track->serial;
	transfer->data = g_bytes_get_data (bytes, &total);
	transfer->bytes = g_steal_pointer (&bytes);
	transfer->total = total;
	transfer->revision = track->revision;
	transfer->tick = self->world != NULL ? lrg_destruction_world_get_tick (self->world) : 0;
	transfer->checksum = checksum;
	viewer->transfer = transfer;
	cost = place_part (viewer, track, room, out);
	if (cost == 0)
		g_clear_pointer (&viewer->transfer, transfer_free);
	return cost;
}

/* try_place:
 * Decides what a page with @room bytes left carries for a candidate:
 * the snapshot when it is wanted (or the only way) and fits, otherwise
 * as many of the missing events as fit. With @page_empty a snapshot
 * that fits no page of this budget is placed anyway and @lone is set;
 * with split-snapshots its first part is placed instead (and that of a
 * snapshot larger than max-snapshot-bytes), which starts the viewer's
 * transfer. Returns the bytes it takes, 0 when nothing was placed. */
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

		/* one transfer per viewer: what would need another waits, and is
		 * not serialized just to find that out again */
		if (self->split_snapshots && viewer->transfer != NULL && needs_transfer_guess (self, cand, room))
			return 0;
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
				if (cost > room && self->split_snapshots)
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
			if (self->split_snapshots && !unsendable (self, track))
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
	gboolean             transfer_in_range = FALSE;
	gboolean             part_first = FALSE;
	gboolean             has_part = FALSE;
	Track               *transfer_track = NULL;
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
		g_hash_table_insert (self->viewers, key, viewer);
	}
	resolve_pending (self);
	tick = lrg_destruction_world_get_tick (self->world);
	g_array_set_size (viewer->pending_updates, 0);
	if (viewer->transfer != NULL)
	{
		/* nothing of it is on a page now; split-snapshots turned off
		 * ends it */
		viewer->transfer->pending = 0;
		if (!self->split_snapshots)
			g_clear_pointer (&viewer->transfer, transfer_free);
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
			if (viewer->transfer != NULL && viewer->transfer->serial == track->serial)
			{
				/* its snapshot is on its way in parts: until the last
				 * part is acknowledged nothing else is sent for it (the
				 * client has no baseline that events could continue) */
				if (bounds_distance2 (destructible, pos) <= radius * radius)
				{
					transfer_in_range = TRUE;
					transfer_track = track;
				}
				continue;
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

	/* 2b. the transfer in flight (split-snapshots). It ends without its
	 * last part when its destructible left the world or the viewer's
	 * range: the client drops what it has when the removal or the next
	 * transfer's first part arrives. Otherwise this page carries its
	 * next part: first, with the whole page, on every second page; on
	 * the pages between, the others are served first by the usual rules
	 * and the part gets the room they leave, so a long transfer starves
	 * nobody and nobody starves it */
	if (viewer->transfer != NULL && !removals_left)
	{
		if (!transfer_in_range)
			g_clear_pointer (&viewer->transfer, transfer_free);
		else if (!viewer->others_first)
		{
			Placement placement;
			gsize     cost = place_part (viewer, transfer_track, room, &placement);

			if (cost != 0)
			{
				room -= cost;
				page_empty = FALSE;
				part_first = TRUE;
				has_part = TRUE;
				g_array_append_val (placements, placement);
			}
		}
	}

	/* 3. the two reserved places: the focus and the round-robin head.
	 * The head is the changed destructible that comes next after the
	 * cursor; one whose state is too large to send is passed over, and
	 * so is one that needs a transfer while another runs (it stays a
	 * candidate for the rest of the page, and for later pages) */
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
		if (head != NULL && self->split_snapshots && viewer->transfer != NULL &&
		    !unsendable (self, head->track) && needs_transfer_guess (self, head, room))
		{
			head->deferred = TRUE;
			continue;
		}
		if (head == NULL || head->events_valid || !unsendable (self, head->track))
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
			/* a transfer started here: its first part leads this page */
			part_first = TRUE;
			has_part = TRUE;
		}
		page_empty = FALSE;
		cand->placed = TRUE;
		if (cand == head)
			head_placed = TRUE;
		g_array_append_val (placements, placement);
	}

	/* 4. the rest, nearest first, while anything can still fit */
	if (!lone_page && cands->len + (has_part && transfer_track != NULL ? 1 : 0) > placements->len)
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
			cand->placed = TRUE;
			g_array_append_val (placements, placement);
		}
	}

	/* 4b. the transfer's part on a page that served the others first:
	 * whatever room they left */
	if (viewer->transfer != NULL && !has_part && transfer_in_range && !removals_left && !lone_page)
	{
		Placement placement;

		if (place_part (viewer, transfer_track, room, &placement) != 0)
		{
			has_part = TRUE;
			g_array_append_val (placements, placement);
		}
	}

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
			const Transfer   *transfer = viewer->transfer;
			gsize             size = LRG_MMO_DESTRUCTION_PART_HEADER_BYTES + transfer->pending;
			g_autofree guint8 *payload = g_malloc (size);
			guint32           magic = GUINT32_TO_LE (LRG_MMO_DESTRUCTION_PART_MAGIC);
			guint32           flags = 0;
			guint64           field;

			memcpy (payload, &magic, 4);
			memcpy (payload + 4, &flags, 4);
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
	if (viewer->transfer != NULL && !has_part)
		remaining = TRUE;

	/* only a page with a part has the other version number: an older
	 * replica refuses it whole, and every other page is what it was */
	page = g_variant_ref_sink (g_variant_new ("(ustt@a(sytttay)@as)",
	                                          (guint32) (has_part ? LRG_MMO_DESTRUCTION_PROTOCOL_VERSION_PARTS
	                                                              : LRG_MMO_DESTRUCTION_PROTOCOL_VERSION),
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
	/* after a page the part led, the others lead the next one */
	viewer->pending_others_first = viewer->transfer != NULL && part_first;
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
	if (viewer->transfer != NULL)
	{
		/* the part the page carried has arrived; after the last one the
		 * transfer is over (the baseline took its revision above) */
		viewer->transfer->offset += viewer->transfer->pending;
		viewer->transfer->pending = 0;
		if (viewer->transfer->offset >= viewer->transfer->total)
		{
			g_clear_pointer (&viewer->transfer, transfer_free);
			viewer->others_first = FALSE;
		}
	}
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
