/* test-mmo-destruction-replicator.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgMmoDestructionReplicator and LrgMmoDestructionReplica: a server
 * world and client worlds holding the same destructibles. A near viewer
 * gets events and matches the server's checksums; a far viewer gets
 * nothing, then moves near and catches up (events while they are
 * retained, a snapshot after); a late joiner catches up by snapshots;
 * the pending page stays the same until acknowledged; the byte budget
 * holds (but for the documented lone snapshot), everything arrives and
 * the round-robin is fair; snapshot encodings are shared; removals;
 * forget; a blast on three destructibles is applied once to each; drift
 * and unexplained state changes become snapshots; hostile pages are
 * refused with the client untouched; a failing destructible rolls the
 * page back; a real LrgDeformableMesh; a voxel destructible whose late
 * joiner gets the holes (the snapshot carries the edited chunks) within
 * the snapshot size limits; fractured meshes whose late joiner equals
 * the server on the tick its snapshots are applied and stays equal
 * through the rubble's freezing, fading and removal (the snapshot carries
 * the debris records and the bodies' exact poses); the 2D destructibles
 * and the heightfield end to end; determinism; and a fuzz loop of random
 * damage, moves, lost acknowledgements, steps and removals, over boxes
 * and a voxel hedge, that must end in equal checksums and equal voxels
 * (LRG_TEST_FUZZ_ROUNDS for a deeper run). With split-snapshots
 * (0.24.1): a voxel snapshot several pages big reaches a late joiner in
 * parts within the budget, pinned while the destructible changes, fair
 * to the others, dropped cleanly when interrupted, every forged part
 * refused, and off is byte for byte what it was. Since 0.25.1: parts go
 * only to viewers declared to read them, and a server with the property
 * on builds the bytes of one with it off while none is; a transfer cut
 * short goes on at the offset the client holds, and no stale, wrong or
 * lying claim loads a wrong block; several transfers run at once, in
 * slots, within the budget, every block equal to its source; and a fuzz
 * of truncated, corrupted and reordered part pages. With the server's
 * debris manager writing other owners' rubble into every snapshot
 * (cross-owner-order): a snapshot too large while that rubble lies
 * around is sent once it is gone, and a client that gets two owners'
 * snapshots of different ticks ends as the server's copy.
 */

#include <math.h>
#include <string.h>
#include <libregnum.h>

#define ZONE "test-zone"

/* ==========================================================================
 * RepBox: a small destructible whose whole behaviour is visible
 *
 * An axis-aligned box with health. An event's energy at the box lowers
 * the health, counts a hit and folds the event's seed and tick into a
 * hash, so applying an event twice, or two events in the other order,
 * gives another state. With `settle_steps` the box also "settles" for
 * that many steps after each hit (its sag counter grows while stepped):
 * state that moves with time, like pieces in flight. `pad` extra state
 * bytes make its snapshot as large as a test needs.
 * ========================================================================== */

#define REP_TYPE_BOX (rep_box_get_type ())
G_DECLARE_FINAL_TYPE (RepBox, rep_box, REP, BOX, GObject)

struct _RepBox
{
	GObject              parent_instance;

	gchar               *id;
	gdouble              bmin[3];
	gdouble              bmax[3];
	gboolean             flat;
	gdouble              max_health;
	gdouble              health;
	guint32              hits;
	guint64              hash;
	LrgDestructibleState state;
	guint32              settle_steps;   /* configuration */
	guint32              settle;         /* steps of settling left */
	guint32              sag;            /* grows while settling */
	guint32              pad;            /* extra state bytes */
	gboolean             fail_next;      /* apply_damage fails once */
	gboolean             fail_load;      /* load_state fails */
};

static void rep_box_destructible_init (LrgDestructibleInterface *iface);
static void rep_box_sim_stateful_init (LrgSimStatefulInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (RepBox, rep_box, G_TYPE_OBJECT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_SIM_STATEFUL, rep_box_sim_stateful_init)
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_DESTRUCTIBLE, rep_box_destructible_init))

static void
rep_box_finalize (GObject *object)
{
	g_free (REP_BOX (object)->id);
	G_OBJECT_CLASS (rep_box_parent_class)->finalize (object);
}

static void
rep_box_class_init (RepBoxClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = rep_box_finalize;
}

static void
rep_box_init (RepBox *self)
{
}

static RepBox *
rep_box_new (const gchar *id,
             gdouble      x,
             gdouble      y,
             gdouble      z,
             gdouble      half)
{
	RepBox *self = g_object_new (REP_TYPE_BOX, NULL);

	self->id = g_strdup (id);
	self->bmin[0] = x - half;
	self->bmin[1] = y - half;
	self->bmin[2] = z - half;
	self->bmax[0] = x + half;
	self->bmax[1] = y + half;
	self->bmax[2] = z + half;
	self->max_health = 1000.0;
	self->health = self->max_health;
	return self;
}

static const gchar *
rep_get_id (LrgDestructible *d)
{
	return REP_BOX (d)->id;
}

static LrgDestructionDimension
rep_get_dimension (LrgDestructible *d)
{
	return REP_BOX (d)->flat ? LRG_DESTRUCTION_DIMENSION_2D : LRG_DESTRUCTION_DIMENSION_3D;
}

static void
rep_get_bounds (LrgDestructible *d,
                gdouble         *min,
                gdouble         *max)
{
	RepBox *self = REP_BOX (d);

	memcpy (min, self->bmin, sizeof (self->bmin));
	memcpy (max, self->bmax, sizeof (self->bmax));
}

static LrgDestructibleState
rep_get_state (LrgDestructible *d)
{
	return REP_BOX (d)->state;
}

static gboolean
rep_apply_damage (LrgDestructible       *d,
                  const LrgDamageEvent  *event,
                  LrgDamageResult       *result,
                  GError               **error)
{
	RepBox *self = REP_BOX (d);
	gdouble p[3];
	gdouble energy;
	guint   i;

	if (self->fail_next)
	{
		self->fail_next = FALSE;
		g_set_error_literal (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_FAILED, "test failure");
		return FALSE;
	}
	if (self->state == LRG_DESTRUCTIBLE_STATE_DESTROYED)
		return TRUE;
	/* the event centre pulled into the box: the point it hits */
	for (i = 0; i < 3; i++)
		p[i] = CLAMP (event->position[i], self->bmin[i], self->bmax[i]);
	energy = lrg_damage_event_energy_at (event, p);
	if (energy <= 0.0)
		return TRUE;

	result->energy_absorbed = MIN (energy, self->health);
	result->hit = TRUE;
	self->health -= energy;
	self->hits++;
	self->hash = (self->hash ^ event->seed ^ (event->tick * 0x9e3779b97f4a7c15ull)) * 0x100000001b3ull + self->hits;
	self->settle = self->settle_steps;
	if (self->health <= 0.0)
	{
		self->health = 0.0;
		self->state = LRG_DESTRUCTIBLE_STATE_DESTROYED;
		result->pieces_broken = 1;
	}
	else
	{
		self->state = LRG_DESTRUCTIBLE_STATE_DAMAGED;
		result->pieces_damaged = 1;
	}
	return TRUE;
}

static void
rep_step (LrgDestructible *d,
          gdouble          dt)
{
	RepBox *self = REP_BOX (d);

	if (self->settle > 0)
	{
		self->settle--;
		self->sag += 3;
	}
}

static void
rep_restore (LrgDestructible *d)
{
	RepBox *self = REP_BOX (d);

	self->health = self->max_health;
	self->hits = 0;
	self->hash = 0;
	self->settle = 0;
	self->sag = 0;
	self->state = LRG_DESTRUCTIBLE_STATE_INTACT;
}

static void
rep_box_destructible_init (LrgDestructibleInterface *iface)
{
	iface->get_destructible_id = rep_get_id;
	iface->get_dimension = rep_get_dimension;
	iface->get_bounds = rep_get_bounds;
	iface->get_state = rep_get_state;
	iface->apply_damage = rep_apply_damage;
	iface->step = rep_step;
	iface->restore = rep_restore;
}

static const gchar *
rep_state_id (LrgSimStateful *s)
{
	return REP_BOX (s)->id;
}

static void
rep_save_state (LrgSimStateful *s,
                LrgStateBuffer *b)
{
	RepBox *self = REP_BOX (s);
	guint32 i;

	lrg_state_buffer_write_uint32 (b, 0x52424f58u);
	lrg_state_buffer_write_double (b, self->health);
	lrg_state_buffer_write_uint32 (b, self->hits);
	lrg_state_buffer_write_uint64 (b, self->hash);
	lrg_state_buffer_write_uint32 (b, (guint32) self->state);
	lrg_state_buffer_write_uint32 (b, self->settle);
	lrg_state_buffer_write_uint32 (b, self->sag);
	lrg_state_buffer_write_uint32 (b, self->pad);
	for (i = 0; i < self->pad; i++)
		lrg_state_buffer_write_uint8 (b, (guint8) (i * 7 + self->hits));
}

static gboolean
rep_load_state (LrgSimStateful  *s,
                LrgStateBuffer  *b,
                GError         **error)
{
	RepBox  *self = REP_BOX (s);
	guint32  magic;
	gdouble  health;
	guint32  hits;
	guint64  hash;
	guint32  state;
	guint32  settle;
	guint32  sag;
	guint32  pad;
	guint32  i;

	if (self->fail_load)
	{
		g_set_error_literal (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_CORRUPT, "test load failure");
		return FALSE;
	}
	magic = lrg_state_buffer_read_uint32 (b);
	health = lrg_state_buffer_read_double (b);
	hits = lrg_state_buffer_read_uint32 (b);
	hash = lrg_state_buffer_read_uint64 (b);
	state = lrg_state_buffer_read_uint32 (b);
	settle = lrg_state_buffer_read_uint32 (b);
	sag = lrg_state_buffer_read_uint32 (b);
	pad = lrg_state_buffer_read_uint32 (b);
	if (!lrg_state_buffer_check (b, error))
		return FALSE;
	/* everything is checked before anything is taken */
	if (magic != 0x52424f58u || state > LRG_DESTRUCTIBLE_STATE_DESTROYED || !isfinite (health) ||
	    health < 0.0 || health > self->max_health || pad != self->pad)
	{
		g_set_error_literal (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_CORRUPT, "bad box state");
		return FALSE;
	}
	for (i = 0; i < pad; i++)
		(void) lrg_state_buffer_read_uint8 (b);
	if (!lrg_state_buffer_check (b, error))
		return FALSE;
	{
		LrgDestructibleState old = self->state;

		self->health = health;
		self->hits = hits;
		self->hash = hash;
		self->state = (LrgDestructibleState) state;
		self->settle = settle;
		self->sag = sag;
		lrg_destructible_emit_state_changed (LRG_DESTRUCTIBLE (self), old, self->state);
	}
	return TRUE;
}

static void
rep_box_sim_stateful_init (LrgSimStatefulInterface *iface)
{
	iface->get_state_id = rep_state_id;
	iface->save_state = rep_save_state;
	iface->load_state = rep_load_state;
}

/* ==========================================================================
 * Helpers
 * ========================================================================== */

/* spacing of the boxes of make_world() along X */
#define SPACING (10.0)

/* make_world:
 * A world of @n boxes "b0" .. along X, @SPACING apart. Called twice it
 * gives a server and a client built from the same level. */
static LrgDestructionWorld *
make_world (guint n)
{
	LrgDestructionWorld *world = lrg_destruction_world_new ();
	guint                i;

	for (i = 0; i < n; i++)
	{
		g_autofree gchar  *id = g_strdup_printf ("b%u", i);
		g_autoptr(RepBox)  box = rep_box_new (id, i * SPACING, 0.0, 0.0, 1.0);

		g_assert_true (lrg_destruction_world_add (world, LRG_DESTRUCTIBLE (box), NULL));
	}
	return world;
}

static RepBox *
box_of (LrgDestructionWorld *world,
        const gchar         *id)
{
	LrgDestructible *d = lrg_destruction_world_lookup (world, id);

	g_assert_nonnull (d);
	return REP_BOX (d);
}

/* hit:
 * A blast of @energy J and radius @radius at (x, 0, 0) through the
 * world (the authoritative path), with a seed of its own. */
static guint
hit_radius (LrgDestructionWorld *world,
            gdouble              x,
            gdouble              radius,
            gdouble              energy,
            guint64              seed)
{
	const gdouble             p[3] = { x, 0.0, 0.0 };
	g_autoptr(LrgDamageEvent) event = lrg_damage_event_new_explosion (p, radius, energy);
	g_autoptr(GError)         error = NULL;
	guint                     changed;

	g_assert_nonnull (event);
	event->seed = seed;
	changed = lrg_destruction_world_apply_damage (world, event, &error);
	g_assert_no_error (error);
	return changed;
}

static guint
hit (LrgDestructionWorld *world,
     guint                box,
     guint64              seed)
{
	return hit_radius (world, box * SPACING, 3.0, 50.0, seed);
}

/* checksum_of:
 * The state checksum of one destructible. */
static guint64
checksum_of (LrgDestructionWorld *world,
             const gchar         *id)
{
	return lrg_sim_stateful_checksum (LRG_SIM_STATEFUL (lrg_destruction_world_lookup (world, id)));
}

/* worlds_equal:
 * Whether every destructible of @a has the same state in @b. */
static gboolean
worlds_equal (LrgDestructionWorld *a,
              LrgDestructionWorld *b)
{
	guint i;

	if (lrg_destruction_world_get_count (a) != lrg_destruction_world_get_count (b))
		return FALSE;
	for (i = 0; i < lrg_destruction_world_get_count (a); i++)
	{
		const gchar *id = lrg_destructible_get_destructible_id (lrg_destruction_world_get_nth (a, i));

		if (lrg_destruction_world_lookup (b, id) == NULL || checksum_of (a, id) != checksum_of (b, id))
			return FALSE;
	}
	return TRUE;
}

/* reads_parts:
 * What a host does when a client of 0.24.1 or later connects: declares
 * that the viewer's client reads pages with a snapshot part, one
 * transfer at a time. Since 0.25.1 only such a viewer is sent parts;
 * forget() drops the declaration with the viewer. */
static void
reads_parts (LrgMmoDestructionReplicator *server,
             guint64                      viewer)
{
	lrg_mmo_destruction_replicator_set_viewer_protocol (server, viewer, LRG_MMO_DESTRUCTION_PROTOCOL_VERSION_PARTS, 1);
}

/* page_counts:
 * The sequence, update count and removal count of a page. */
static guint64
page_counts (GVariant *page,
             gsize    *n_updates,
             gsize    *n_removals)
{
	g_autoptr(GVariant) updates = NULL;
	g_autoptr(GVariant) removals = NULL;
	guint64             sequence = 0;

	g_assert_true (g_variant_is_of_type (page, G_VARIANT_TYPE (LRG_MMO_DESTRUCTION_PAGE_TYPE)));
	g_variant_get (page, "(u&stt@a(sytttay)@as)", NULL, NULL, &sequence, NULL, &updates, &removals);
	if (n_updates != NULL)
		*n_updates = g_variant_n_children (updates);
	if (n_removals != NULL)
		*n_removals = g_variant_n_children (removals);
	return sequence;
}

/* update_at:
 * The fields of update @index of a page (the id is owned by the page). */
static void
update_at (GVariant     *page,
           gsize         index,
           const gchar **id,
           guchar       *kind,
           guint64      *base,
           guint64      *revision,
           gsize        *payload_size)
{
	g_autoptr(GVariant) updates = g_variant_get_child_value (page, 4);
	g_autoptr(GVariant) payload = NULL;
	const gchar        *the_id = NULL;
	guchar              the_kind = 0;
	guint64             the_base = 0;
	guint64             the_revision = 0;

	g_assert_cmpuint (index, <, g_variant_n_children (updates));
	g_variant_get_child (updates, index, "(&syttt@ay)", &the_id, &the_kind, &the_base, &the_revision, NULL, &payload);
	if (id != NULL)
		*id = the_id;
	if (kind != NULL)
		*kind = the_kind;
	if (base != NULL)
		*base = the_base;
	if (revision != NULL)
		*revision = the_revision;
	if (payload_size != NULL)
		*payload_size = g_variant_get_size (payload);
}

/* what a pump saw */
typedef struct
{
	guint pages;            /* pages that carried something */
	guint over_budget;      /* pages larger than the budget */
	guint lone_snapshots;   /* of those, pages with exactly one snapshot and nothing else */
	gsize largest;
} PumpStats;

/* pump:
 * The client loop: build, send as bytes, apply, acknowledge, until a
 * page is empty and nothing remains. Checks every page against the
 * budget rule on the way. */
static void
pump (LrgMmoDestructionReplicator *server,
      LrgMmoDestructionReplica    *client,
      guint64                      viewer,
      gdouble                      x,
      gdouble                      radius,
      guint                        budget,
      PumpStats                   *stats)
{
	guint guard;

	if (stats != NULL)
		memset (stats, 0, sizeof (*stats));
	for (guard = 0; guard < 100000; guard++)
	{
		g_autoptr(GError)   error = NULL;
		g_autoptr(GVariant) page = NULL;
		g_autoptr(GBytes)   wire = NULL;
		gboolean            more = TRUE;
		guint64             sequence = 0;
		gsize               n_updates = 0;
		gsize               n_removals = 0;
		gsize               size;
		guint64             built_before = 0;
		guint64             built_after = 0;

		lrg_mmo_destruction_replicator_get_counters (server, &built_before, NULL, NULL, NULL, NULL);
		page = lrg_mmo_destruction_replicator_build_page (server, viewer, x, 0.0, 0.0, radius, budget, &more, &error);
		g_assert_no_error (error);
		g_assert_nonnull (page);
		lrg_mmo_destruction_replicator_get_counters (server, &built_after, NULL, NULL, NULL, NULL);
		page_counts (page, &n_updates, &n_removals);
		size = g_variant_get_size (page);
		/* a pending page sent again was built for an earlier request,
		 * with that request's budget: not this pump's to judge */
		if (built_after == built_before)
			size = 0;
		if (stats != NULL && n_updates + n_removals > 0)
		{
			stats->pages++;
			stats->largest = MAX (stats->largest, size);
			if (size > budget)
			{
				guchar kind = 0;

				stats->over_budget++;
				/* the only page allowed over the budget: one snapshot, alone */
				g_assert_cmpuint (n_updates, ==, 1);
				g_assert_cmpuint (n_removals, ==, 0);
				update_at (page, 0, NULL, &kind, NULL, NULL, NULL);
				g_assert_cmpuint (kind, ==, LRG_MMO_DESTRUCTION_UPDATE_SNAPSHOT);
				stats->lone_snapshots++;
			}
		}
		else if (size > budget)
			g_assert_not_reached ();

		wire = g_variant_get_data_as_bytes (page);
		g_assert_true (lrg_mmo_destruction_replica_apply_bytes (client, wire, &sequence, &error));
		g_assert_no_error (error);
		g_assert_true (lrg_mmo_destruction_replicator_acknowledge (server, viewer, sequence, &error));
		g_assert_no_error (error);
		/* a page that carries nothing and says nothing remains is the
		 * end, unless it is the first one: that may be an older pending
		 * page, built for another position, that was never acknowledged */
		if (guard > 0 && !more && n_updates == 0 && n_removals == 0)
			return;
	}
	g_assert_not_reached ();
}

/* ==========================================================================
 * Construction and getters
 * ========================================================================== */

static void
test_basics (void)
{
	g_autoptr(LrgDestructionWorld)         world = make_world (2);
	g_autoptr(LrgDestructionWorld)         cworld = make_world (2);
	g_autoptr(LrgMmoDestructionReplicator) server = lrg_mmo_destruction_replicator_new (world, ZONE);
	g_autoptr(LrgMmoDestructionReplica)    client = lrg_mmo_destruction_replica_new (cworld, ZONE);
	g_autoptr(LrgDestructionWorld)         got = NULL;
	g_autofree gchar                      *zone = NULL;
	g_autofree gchar                      *long_zone = g_strnfill (129, 'z');
	g_autoptr(GError)                      error = NULL;
	guint                                  max_events = 0;
	guint                                  max_snapshot = 0;
	guint                                  max_viewers = 0;
	gboolean                               drift = FALSE;
	guint64                                a = 1, b = 1, c = 1, d = 1, e = 1;

	g_assert_nonnull (server);
	g_assert_nonnull (client);
	g_assert_null (lrg_mmo_destruction_replicator_new (world, ""));
	g_assert_null (lrg_mmo_destruction_replicator_new (world, NULL));
	g_assert_null (lrg_mmo_destruction_replicator_new (world, long_zone));
	g_assert_null (lrg_mmo_destruction_replica_new (cworld, ""));
	g_assert_null (lrg_mmo_destruction_replica_new (cworld, long_zone));

	g_assert_true (lrg_mmo_destruction_replicator_get_world (server) == world);
	g_assert_cmpstr (lrg_mmo_destruction_replicator_get_zone (server), ==, ZONE);
	g_assert_true (lrg_mmo_destruction_replica_get_world (client) == cworld);
	g_assert_cmpstr (lrg_mmo_destruction_replica_get_zone (client), ==, ZONE);

	g_object_get (server, "world", &got, "zone", &zone, "max-events-per-destructible", &max_events,
	              "max-snapshot-bytes", &max_snapshot, "max-viewers", &max_viewers, "track-drift", &drift, NULL);
	g_assert_true (got == world);
	g_assert_cmpstr (zone, ==, ZONE);
	g_assert_cmpuint (max_events, ==, 64);
	g_assert_cmpuint (max_snapshot, ==, 8 * 1024 * 1024);
	g_assert_cmpuint (max_viewers, ==, 4096);
	g_assert_true (drift);
	g_clear_object (&got);
	g_clear_pointer (&zone, g_free);
	g_object_get (client, "world", &got, "zone", &zone, "max-snapshot-bytes", &max_snapshot, NULL);
	g_assert_true (got == cworld);
	g_assert_cmpstr (zone, ==, ZONE);
	g_assert_cmpuint (max_snapshot, ==, 8 * 1024 * 1024);

	/* nothing happened yet */
	g_assert_cmpuint (lrg_mmo_destruction_replicator_get_revision (server, "b0"), ==, 0);
	g_assert_cmpuint (lrg_mmo_destruction_replicator_get_revision (server, "nobody"), ==, 0);
	g_assert_cmpuint (lrg_mmo_destruction_replicator_get_retained_events (server, "b0"), ==, 0);
	g_assert_cmpuint (lrg_mmo_destruction_replicator_get_viewer_revision (server, 1, "b0"), ==, 0);
	g_assert_cmpuint (lrg_mmo_destruction_replica_get_revision (client, "b0"), ==, 0);
	g_assert_cmpuint (lrg_mmo_destruction_replica_get_last_sequence (client), ==, 0);
	g_assert_cmpuint (lrg_mmo_destruction_replica_get_server_tick (client), ==, 0);
	lrg_mmo_destruction_replicator_get_counters (server, &a, &b, &c, &d, &e);
	g_assert_cmpuint (a + b + c + d + e, ==, 0);
	lrg_mmo_destruction_replicator_get_counters (server, NULL, NULL, NULL, NULL, NULL);
	lrg_mmo_destruction_replica_get_counters (client, &a, &b, &c, &d);
	g_assert_cmpuint (a + b + c + d, ==, 0);
	lrg_mmo_destruction_replica_get_counters (client, NULL, NULL, NULL, NULL);

	/* argument checks of a build */
	g_assert_null (lrg_mmo_destruction_replicator_build_page (server, 0, 0, 0, 0, 10, 4096, NULL, &error));
	g_assert_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT);
	g_clear_error (&error);
	g_assert_null (lrg_mmo_destruction_replicator_build_page (server, 1, NAN, 0, 0, 10, 4096, NULL, &error));
	g_assert_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT);
	g_clear_error (&error);
	g_assert_null (lrg_mmo_destruction_replicator_build_page (server, 1, 0, 0, 0, -1, 4096, NULL, &error));
	g_assert_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT);
	g_clear_error (&error);
	g_assert_null (lrg_mmo_destruction_replicator_build_page (server, 1, 0, 0, 0, 10,
	                                                          LRG_MMO_DESTRUCTION_MIN_BUDGET - 1, NULL, &error));
	g_assert_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT);
	g_clear_error (&error);
	g_assert_null (lrg_mmo_destruction_replicator_build_page (server, 1, 0, 0, 0, 10,
	                                                          LRG_MMO_DESTRUCTION_MAX_BUDGET + 1, NULL, &error));
	g_assert_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT);
	g_clear_error (&error);
	/* an acknowledgement nobody is waiting for */
	g_assert_false (lrg_mmo_destruction_replicator_acknowledge (server, 9, 1, &error));
	g_assert_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA);
}

static void
test_viewer_limit (void)
{
	g_autoptr(LrgDestructionWorld)         world = make_world (1);
	g_autoptr(LrgMmoDestructionReplicator) server = lrg_mmo_destruction_replicator_new (world, ZONE);
	g_autoptr(GVariant)                    p1 = NULL;
	g_autoptr(GVariant)                    p2 = NULL;
	g_autoptr(GVariant)                    p3 = NULL;
	g_autoptr(GError)                      error = NULL;

	g_object_set (server, "max-viewers", 2u, NULL);
	p1 = lrg_mmo_destruction_replicator_build_page (server, 1, 0, 0, 0, 10, 4096, NULL, &error);
	p2 = lrg_mmo_destruction_replicator_build_page (server, 2, 0, 0, 0, 10, 4096, NULL, &error);
	g_assert_nonnull (p1);
	g_assert_nonnull (p2);
	g_assert_null (lrg_mmo_destruction_replicator_build_page (server, 3, 0, 0, 0, 10, 4096, NULL, &error));
	g_assert_error (error, G_IO_ERROR, G_IO_ERROR_NO_SPACE);
	g_clear_error (&error);
	/* a forgotten viewer frees its place */
	lrg_mmo_destruction_replicator_forget (server, 1);
	p3 = lrg_mmo_destruction_replicator_build_page (server, 3, 0, 0, 0, 10, 4096, NULL, &error);
	g_assert_no_error (error);
	g_assert_nonnull (p3);
}

/* ==========================================================================
 * Near, far, late
 * ========================================================================== */

static void
test_near_viewer_gets_events (void)
{
	g_autoptr(LrgDestructionWorld)         world = make_world (12);
	g_autoptr(LrgDestructionWorld)         cworld = make_world (12);
	g_autoptr(LrgMmoDestructionReplicator) server = lrg_mmo_destruction_replicator_new (world, ZONE);
	g_autoptr(LrgMmoDestructionReplica)    client = lrg_mmo_destruction_replica_new (cworld, ZONE);
	g_autoptr(GVariant)                    page = NULL;
	g_autoptr(GError)                      error = NULL;
	const gchar                           *id = NULL;
	guchar                                 kind = 9;
	guint64                                base = 9;
	guint64                                revision = 0;
	guint64                                sequence = 0;
	guint64                                pages, events, snapshots, encodings, bytes;
	gsize                                  n_updates = 0;
	gsize                                  n_removals = 0;
	gsize                                  payload = 0;
	gboolean                               more = TRUE;

	g_assert_cmpuint (hit (world, 0, 11), ==, 1);
	g_assert_cmpuint (hit (world, 0, 12), ==, 1);
	g_assert_cmpuint (hit (world, 0, 13), ==, 1);
	/* far away: box 10 at x = 100 */
	g_assert_cmpuint (hit (world, 10, 14), ==, 1);
	g_assert_cmpuint (lrg_mmo_destruction_replicator_get_revision (server, "b0"), ==, 3);
	g_assert_cmpuint (lrg_mmo_destruction_replicator_get_revision (server, "b10"), ==, 4);
	g_assert_cmpuint (lrg_mmo_destruction_replicator_get_retained_events (server, "b0"), ==, 3);

	page = lrg_mmo_destruction_replicator_build_page (server, 1, 0, 0, 0, 20, 4096, &more, &error);
	g_assert_no_error (error);
	g_assert_false (more);
	page_counts (page, &n_updates, &n_removals);
	g_assert_cmpuint (n_updates, ==, 1);
	g_assert_cmpuint (n_removals, ==, 0);
	update_at (page, 0, &id, &kind, &base, &revision, &payload);
	g_assert_cmpstr (id, ==, "b0");
	g_assert_cmpuint (kind, ==, LRG_MMO_DESTRUCTION_UPDATE_EVENTS);
	g_assert_cmpuint (base, ==, 0);
	g_assert_cmpuint (revision, ==, 3);
	g_assert_cmpuint (payload, ==, 3 * LRG_DAMAGE_EVENT_BYTES);
	g_assert_cmpuint (g_variant_get_size (page), <=, 4096);

	g_assert_true (checksum_of (world, "b0") != checksum_of (cworld, "b0"));
	g_assert_true (lrg_mmo_destruction_replica_apply_page (client, page, &sequence, &error));
	g_assert_no_error (error);
	g_assert_cmpuint (sequence, ==, 1);
	g_assert_cmpuint (lrg_mmo_destruction_replica_get_last_sequence (client), ==, 1);
	g_assert_cmpuint (lrg_mmo_destruction_replica_get_revision (client, "b0"), ==, 3);
	g_assert_cmpuint (box_of (cworld, "b0")->hits, ==, 3);
	g_assert_true (checksum_of (world, "b0") == checksum_of (cworld, "b0"));
	/* the far box was not sent */
	g_assert_cmpuint (box_of (cworld, "b10")->hits, ==, 0);
	g_assert_cmpuint (lrg_mmo_destruction_replica_get_revision (client, "b10"), ==, 0);

	/* until the acknowledgement the server does not count it as known */
	g_assert_cmpuint (lrg_mmo_destruction_replicator_get_viewer_revision (server, 1, "b0"), ==, 0);
	g_assert_true (lrg_mmo_destruction_replicator_acknowledge (server, 1, sequence, &error));
	g_assert_cmpuint (lrg_mmo_destruction_replicator_get_viewer_revision (server, 1, "b0"), ==, 3);

	lrg_mmo_destruction_replicator_get_counters (server, &pages, &events, &snapshots, &encodings, &bytes);
	g_assert_cmpuint (pages, ==, 1);
	g_assert_cmpuint (events, ==, 3);
	g_assert_cmpuint (snapshots, ==, 0);
	g_assert_cmpuint (encodings, ==, 0);
	g_assert_cmpuint (bytes, ==, g_variant_get_size (page));

	/* nothing more to say: an empty page */
	g_clear_pointer (&page, g_variant_unref);
	page = lrg_mmo_destruction_replicator_build_page (server, 1, 0, 0, 0, 20, 4096, &more, &error);
	page_counts (page, &n_updates, &n_removals);
	g_assert_cmpuint (n_updates + n_removals, ==, 0);
	g_assert_false (more);
}

static void
test_far_viewer_then_near (void)
{
	g_autoptr(LrgDestructionWorld)         world = make_world (12);
	g_autoptr(LrgDestructionWorld)         c_events = make_world (12);
	g_autoptr(LrgDestructionWorld)         c_snap = make_world (12);
	g_autoptr(LrgMmoDestructionReplicator) server = lrg_mmo_destruction_replicator_new (world, ZONE);
	g_autoptr(LrgMmoDestructionReplica)    r_events = lrg_mmo_destruction_replica_new (c_events, ZONE);
	g_autoptr(LrgMmoDestructionReplica)    r_snap = lrg_mmo_destruction_replica_new (c_snap, ZONE);
	guint64                                pages, events, snapshots;
	PumpStats                              stats;
	guint                                  i;

	g_object_set (server, "max-events-per-destructible", 8u, NULL);
	for (i = 0; i < 4; i++)
		hit (world, 0, 100 + i);

	/* both viewers stand far away (x = 500, radius 20): nothing arrives */
	pump (server, r_events, 1, 500.0, 20.0, 4096, &stats);
	g_assert_cmpuint (stats.pages, ==, 0);
	pump (server, r_snap, 2, 500.0, 20.0, 4096, &stats);
	g_assert_cmpuint (stats.pages, ==, 0);
	g_assert_cmpuint (box_of (c_events, "b0")->hits, ==, 0);

	/* viewer 1 walks up while the four events are still retained */
	pump (server, r_events, 1, 5.0, 20.0, 4096, &stats);
	g_assert_cmpuint (stats.pages, ==, 1);
	lrg_mmo_destruction_replica_get_counters (r_events, &pages, &events, &snapshots, NULL);
	g_assert_cmpuint (events, ==, 4);
	g_assert_cmpuint (snapshots, ==, 0);
	g_assert_true (checksum_of (world, "b0") == checksum_of (c_events, "b0"));

	/* more damage than is retained: viewer 2's revision 0 fell off the run */
	for (i = 0; i < 12; i++)
		hit (world, 0, 200 + i);
	g_assert_cmpuint (lrg_mmo_destruction_replicator_get_retained_events (server, "b0"), <=, 8);
	g_assert_cmpuint (lrg_mmo_destruction_replicator_get_retained_events (server, "b0"), >=, 4);
	pump (server, r_snap, 2, 5.0, 20.0, 4096, &stats);
	lrg_mmo_destruction_replica_get_counters (r_snap, &pages, &events, &snapshots, NULL);
	g_assert_cmpuint (events, ==, 0);
	g_assert_cmpuint (snapshots, ==, 1);
	g_assert_true (checksum_of (world, "b0") == checksum_of (c_snap, "b0"));
	g_assert_cmpuint (box_of (c_snap, "b0")->hits, ==, 16);

	/* viewer 1 fell 12 events behind: more than is retained, a snapshot */
	pump (server, r_events, 1, 5.0, 20.0, 4096, &stats);
	lrg_mmo_destruction_replica_get_counters (r_events, &pages, &events, &snapshots, NULL);
	g_assert_cmpuint (events, ==, 4);
	g_assert_cmpuint (snapshots, ==, 1);
	g_assert_true (worlds_equal (world, c_events));
	g_assert_true (worlds_equal (world, c_snap));
}

static void
test_late_joiner (void)
{
	g_autoptr(LrgDestructionWorld)         world = make_world (30);
	g_autoptr(LrgDestructionWorld)         cworld = make_world (30);
	g_autoptr(LrgMmoDestructionReplicator) server = lrg_mmo_destruction_replicator_new (world, ZONE);
	g_autoptr(LrgMmoDestructionReplica)    client = lrg_mmo_destruction_replica_new (cworld, ZONE);
	guint64                                events = 0;
	guint64                                snapshots = 0;
	PumpStats                              stats;
	guint                                  i;

	g_object_set (server, "max-events-per-destructible", 4u, NULL);
	/* states of 340 bytes: larger than an event, so one missing event
	 * travels as an event and not as a snapshot */
	for (i = 0; i < 30; i++)
	{
		g_autofree gchar *id = g_strdup_printf ("b%u", i);

		box_of (world, id)->pad = 300;
		box_of (cworld, id)->pad = 300;
	}
	/* a long fight before the client connects: 400 hits over 30 boxes,
	 * a few boxes hit only once or twice */
	for (i = 0; i < 400; i++)
		hit (world, (i * 7) % 27, 1000 + i);
	hit (world, 28, 5000);
	hit (world, 29, 5001);
	hit (world, 29, 5002);

	g_assert_false (worlds_equal (world, cworld));
	pump (server, client, 7, 150.0, 1000.0, 2048, &stats);
	g_assert_true (worlds_equal (world, cworld));
	g_assert_cmpuint (stats.over_budget, ==, 0);
	lrg_mmo_destruction_replica_get_counters (client, NULL, &events, &snapshots, NULL);
	/* the busy boxes came as snapshots, the quiet ones as their events */
	g_assert_cmpuint (snapshots, ==, 27);
	g_assert_cmpuint (events, ==, 3);
	/* far cheaper than the 400 events it replaces */
	g_assert_cmpuint (stats.largest, <=, 2048);

	/* from here on it follows event by event */
	hit (world, 3, 6000);
	pump (server, client, 7, 150.0, 1000.0, 2048, &stats);
	lrg_mmo_destruction_replica_get_counters (client, NULL, &events, &snapshots, NULL);
	g_assert_cmpuint (events, ==, 4);
	g_assert_cmpuint (snapshots, ==, 27);
	g_assert_true (worlds_equal (world, cworld));
}

/* ==========================================================================
 * Pending pages and acknowledgements
 * ========================================================================== */

static void
test_pending_until_ack (void)
{
	g_autoptr(LrgDestructionWorld)         world = make_world (3);
	g_autoptr(LrgDestructionWorld)         cworld = make_world (3);
	g_autoptr(LrgMmoDestructionReplicator) server = lrg_mmo_destruction_replicator_new (world, ZONE);
	g_autoptr(LrgMmoDestructionReplica)    client = lrg_mmo_destruction_replica_new (cworld, ZONE);
	g_autoptr(GVariant)                    first = NULL;
	g_autoptr(GVariant)                    again = NULL;
	g_autoptr(GVariant)                    next = NULL;
	g_autoptr(GError)                      error = NULL;
	guint64                                pages = 0;
	guint64                                sequence = 0;
	guint64                                checksum;
	gsize                                  n_updates = 0;
	gboolean                               more = FALSE;

	hit (world, 0, 1);
	first = lrg_mmo_destruction_replicator_build_page (server, 1, 0, 0, 0, 50, 4096, &more, &error);
	g_assert_no_error (error);

	/* the world moves on; the unacknowledged viewer still gets its page,
	 * byte for byte, wherever it stands and whatever budget it asks for */
	hit (world, 0, 2);
	hit (world, 1, 3);
	again = lrg_mmo_destruction_replicator_build_page (server, 1, 900, 0, 0, 1, 1024, &more, &error);
	g_assert_no_error (error);
	g_assert_true (g_variant_equal (first, again));
	g_assert_cmpuint (page_counts (first, NULL, NULL), ==, page_counts (again, NULL, NULL));
	lrg_mmo_destruction_replicator_get_counters (server, &pages, NULL, NULL, NULL, NULL);
	g_assert_cmpuint (pages, ==, 1);
	g_assert_cmpuint (lrg_mmo_destruction_replicator_get_viewer_revision (server, 1, "b0"), ==, 0);

	/* wrong acknowledgements change nothing */
	g_assert_false (lrg_mmo_destruction_replicator_acknowledge (server, 1, 99, &error));
	g_assert_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA);
	g_clear_error (&error);
	g_assert_false (lrg_mmo_destruction_replicator_acknowledge (server, 2, 1, &error));
	g_clear_error (&error);

	/* the client applies the page; applying the resent copy again is a
	 * no-op that asks for the same acknowledgement */
	g_assert_true (lrg_mmo_destruction_replica_apply_page (client, first, &sequence, &error));
	g_assert_cmpuint (sequence, ==, 1);
	checksum = checksum_of (cworld, "b0");
	sequence = 0;
	g_assert_true (lrg_mmo_destruction_replica_apply_page (client, again, &sequence, &error));
	g_assert_no_error (error);
	g_assert_cmpuint (sequence, ==, 1);
	g_assert_cmpuint (checksum_of (cworld, "b0"), ==, checksum);
	g_assert_cmpuint (box_of (cworld, "b0")->hits, ==, 1);
	lrg_mmo_destruction_replica_get_counters (client, &pages, NULL, NULL, NULL);
	g_assert_cmpuint (pages, ==, 1);

	g_assert_true (lrg_mmo_destruction_replicator_acknowledge (server, 1, 1, &error));
	/* acknowledging twice fails: nothing is pending */
	g_assert_false (lrg_mmo_destruction_replicator_acknowledge (server, 1, 1, &error));
	g_clear_error (&error);

	/* now the rest comes: b0's second event and b1 */
	next = lrg_mmo_destruction_replicator_build_page (server, 1, 0, 0, 0, 50, 4096, &more, &error);
	g_assert_cmpuint (page_counts (next, &n_updates, NULL), ==, 2);
	g_assert_cmpuint (n_updates, ==, 2);
	g_assert_true (lrg_mmo_destruction_replica_apply_page (client, next, &sequence, &error));
	g_assert_no_error (error);
	g_assert_true (worlds_equal (world, cworld));
}

/* ==========================================================================
 * Budget, order and fairness
 * ========================================================================== */

static void
test_budget (void)
{
	g_autoptr(LrgDestructionWorld)         world = make_world (40);
	g_autoptr(LrgDestructionWorld)         c_events = make_world (40);
	g_autoptr(LrgDestructionWorld)         c_snap = make_world (40);
	g_autoptr(LrgMmoDestructionReplicator) server = lrg_mmo_destruction_replicator_new (world, ZONE);
	g_autoptr(LrgMmoDestructionReplica)    r_events = lrg_mmo_destruction_replica_new (c_events, ZONE);
	g_autoptr(LrgMmoDestructionReplica)    r_snap = lrg_mmo_destruction_replica_new (c_snap, ZONE);
	PumpStats                              stats;
	guint                                  i;

	/* states of very different sizes: three boxes larger than a page */
	for (i = 0; i < 40; i++)
	{
		guint32 pad = (i % 13 == 5) ? 3000 : (i * 37) % 400;

		box_of (world, lrg_destructible_get_destructible_id (lrg_destruction_world_get_nth (world, i)))->pad = pad;
		box_of (c_events, lrg_destructible_get_destructible_id (lrg_destruction_world_get_nth (c_events, i)))->pad = pad;
		box_of (c_snap, lrg_destructible_get_destructible_id (lrg_destruction_world_get_nth (c_snap, i)))->pad = pad;
	}
	for (i = 0; i < 300; i++)
		hit (world, (i * 11) % 40, 300 + i);

	/* events (all retained: at most 8 per box), 1 KiB pages: never over */
	pump (server, r_events, 1, 200.0, 1000.0, LRG_MMO_DESTRUCTION_MIN_BUDGET, &stats);
	g_assert_true (worlds_equal (world, c_events));
	g_assert_cmpuint (stats.over_budget, ==, 0);
	g_assert_cmpuint (stats.largest, <=, LRG_MMO_DESTRUCTION_MIN_BUDGET);
	g_assert_cmpuint (stats.pages, >=, 300 / 7);

	/* snapshots: every box marked changed, so events cannot be used */
	for (i = 0; i < 40; i++)
		g_assert_true (lrg_mmo_destruction_replicator_mark_changed (
			server, lrg_destructible_get_destructible_id (lrg_destruction_world_get_nth (world, i))));
	pump (server, r_snap, 2, 200.0, 1000.0, LRG_MMO_DESTRUCTION_MIN_BUDGET, &stats);
	g_assert_true (worlds_equal (world, c_snap));
	/* exactly the three 3000-byte boxes went over, each alone */
	g_assert_cmpuint (stats.over_budget, ==, 3);
	g_assert_cmpuint (stats.lone_snapshots, ==, 3);
	g_assert_cmpuint (stats.largest, <=, 3000 + 512 + 64);

	/* with a budget that holds them, nothing goes over */
	for (i = 0; i < 40; i++)
		lrg_mmo_destruction_replicator_mark_changed (
			server, lrg_destructible_get_destructible_id (lrg_destruction_world_get_nth (world, i)));
	pump (server, r_snap, 2, 200.0, 1000.0, 8192, &stats);
	g_assert_cmpuint (stats.over_budget, ==, 0);
	g_assert_cmpuint (stats.largest, <=, 8192);
	g_assert_true (worlds_equal (world, c_snap));
}

static void
test_oversized_state (void)
{
	g_autoptr(LrgDestructionWorld)         world = make_world (3);
	g_autoptr(LrgDestructionWorld)         cworld = make_world (3);
	g_autoptr(LrgMmoDestructionReplicator) server = lrg_mmo_destruction_replicator_new (world, ZONE);
	g_autoptr(LrgMmoDestructionReplica)    client = lrg_mmo_destruction_replica_new (cworld, ZONE);
	guint64                                encodings = 0;
	PumpStats                              stats;

	/* b1's state (5040 bytes) is over the server's snapshot limit and it
	 * needs a snapshot: it is left out, the others still arrive, and
	 * the pages do not claim that more is coming */
	box_of (world, "b1")->pad = 5000;
	box_of (cworld, "b1")->pad = 5000;
	g_object_set (server, "max-snapshot-bytes", 1000u, "max-events-per-destructible", 0u, NULL);
	hit (world, 0, 1);
	hit (world, 1, 2);
	hit (world, 2, 3);
	pump (server, client, 1, 10.0, 100.0, 2048, &stats);
	g_assert_true (checksum_of (world, "b0") == checksum_of (cworld, "b0"));
	g_assert_true (checksum_of (world, "b2") == checksum_of (cworld, "b2"));
	g_assert_true (checksum_of (world, "b1") != checksum_of (cworld, "b1"));
	g_assert_cmpuint (lrg_mmo_destruction_replica_get_revision (client, "b1"), ==, 0);
	g_assert_cmpuint (stats.over_budget, ==, 0);
	/* it was measured once, not once per page */
	pump (server, client, 1, 10.0, 100.0, 2048, &stats);
	lrg_mmo_destruction_replicator_get_counters (server, NULL, NULL, NULL, &encodings, NULL);
	g_assert_cmpuint (encodings, ==, 2);

	/* with the limit raised it goes out, alone in its page */
	g_object_set (server, "max-snapshot-bytes", 8000u, NULL);
	pump (server, client, 1, 10.0, 100.0, 2048, &stats);
	g_assert_cmpuint (stats.lone_snapshots, ==, 1);
	g_assert_true (worlds_equal (world, cworld));
}

static void
test_split_events (void)
{
	g_autoptr(LrgDestructionWorld)         world = make_world (1);
	g_autoptr(LrgDestructionWorld)         cworld = make_world (1);
	g_autoptr(LrgMmoDestructionReplicator) server = lrg_mmo_destruction_replicator_new (world, ZONE);
	g_autoptr(LrgMmoDestructionReplica)    client = lrg_mmo_destruction_replica_new (cworld, ZONE);
	g_autoptr(GVariant)                    page = NULL;
	guint64                                revision = 0;
	gsize                                  payload = 0;
	gboolean                               more = FALSE;
	PumpStats                              stats;
	guint                                  i;

	/* 18 small hits (the box survives): 2304 bytes of events, 1 KiB pages */
	for (i = 0; i < 18; i++)
		hit_radius (world, 0.0, 3.0, 5.0, 40 + i);
	page = lrg_mmo_destruction_replicator_build_page (server, 1, 0, 0, 0, 10, 1024, &more, NULL);
	update_at (page, 0, NULL, NULL, NULL, &revision, &payload);
	/* a prefix of the run: the page says more remains, and its revision
	 * is the one after its last event */
	g_assert_true (more);
	g_assert_cmpuint (payload, <, 18 * LRG_DAMAGE_EVENT_BYTES);
	g_assert_cmpuint (revision, ==, payload / LRG_DAMAGE_EVENT_BYTES);
	g_assert_cmpuint (g_variant_get_size (page), <=, 1024);

	pump (server, client, 1, 0.0, 10.0, 1024, &stats);
	g_assert_cmpuint (stats.pages, >=, 3);
	g_assert_cmpuint (stats.over_budget, ==, 0);
	g_assert_cmpuint (box_of (cworld, "b0")->hits, ==, 18);
	g_assert_true (worlds_equal (world, cworld));
}

static void
test_order_and_focus (void)
{
	g_autoptr(LrgDestructionWorld)         world = make_world (8);
	g_autoptr(LrgMmoDestructionReplicator) server = lrg_mmo_destruction_replicator_new (world, ZONE);
	g_autoptr(GVariant)                    page = NULL;
	g_autoptr(GVariant)                    focused = NULL;
	const gchar                           *id = NULL;
	gsize                                  n_updates = 0;
	guint                                  i;

	/* first changes in the order b5, b2, b7, b0, b3 (their round-robin
	 * order); b3 changed three times */
	hit (world, 5, 1);
	hit (world, 2, 2);
	hit (world, 7, 3);
	hit (world, 0, 4);
	hit (world, 3, 5);
	hit (world, 3, 6);
	hit (world, 3, 7);

	/* the viewer stands at b3 (x = 30). The page: the round-robin head
	 * (b5, the first to change), then nearest first: b3 (0 m), b2 (8 m),
	 * b0 (28 m), b7 (38 m) */
	page = lrg_mmo_destruction_replicator_build_page (server, 1, 30, 0, 0, 100, 8192, NULL, NULL);
	page_counts (page, &n_updates, NULL);
	g_assert_cmpuint (n_updates, ==, 5);
	{
		static const gchar *const want[5] = { "b5", "b3", "b2", "b0", "b7" };

		for (i = 0; i < 5; i++)
		{
			update_at (page, i, &id, NULL, NULL, NULL, NULL);
			g_assert_cmpstr (id, ==, want[i]);
		}
	}

	/* another viewer with a focus on b7: it leads the page */
	lrg_mmo_destruction_replicator_set_focus (server, 2, "b7");
	lrg_mmo_destruction_replicator_set_focus (server, 2, "b7");
	focused = lrg_mmo_destruction_replicator_build_page (server, 2, 30, 0, 0, 100, 8192, NULL, NULL);
	update_at (focused, 0, &id, NULL, NULL, NULL, NULL);
	g_assert_cmpstr (id, ==, "b7");
	update_at (focused, 1, &id, NULL, NULL, NULL, NULL);
	g_assert_cmpstr (id, ==, "b5");

	/* clearing a focus and focusing something unknown are harmless */
	lrg_mmo_destruction_replicator_set_focus (server, 2, NULL);
	lrg_mmo_destruction_replicator_set_focus (server, 3, "nobody");
	lrg_mmo_destruction_replicator_set_focus (server, 3, "");
}

static void
test_fairness (void)
{
	g_autoptr(LrgDestructionWorld)         world = make_world (6);
	g_autoptr(LrgDestructionWorld)         cworld = make_world (6);
	g_autoptr(LrgMmoDestructionReplicator) server = lrg_mmo_destruction_replicator_new (world, ZONE);
	g_autoptr(LrgMmoDestructionReplica)    client = lrg_mmo_destruction_replica_new (cworld, ZONE);
	guint                                  served[6] = { 0, 0, 0, 0, 0, 0 };
	guint                                  round;
	guint                                  i;

	/* b0, where the viewer stands and which is its focus, has a state
	 * four pages big and changes before every page; nothing is retained,
	 * so every update is a snapshot. The others are small and far */
	g_object_set (server, "max-events-per-destructible", 0u, NULL);
	box_of (world, "b0")->pad = 4000;
	box_of (cworld, "b0")->pad = 4000;
	box_of (world, "b0")->max_health = box_of (world, "b0")->health = 1.0e9;
	box_of (cworld, "b0")->max_health = box_of (cworld, "b0")->health = 1.0e9;
	lrg_mmo_destruction_replicator_set_focus (server, 1, "b0");
	for (i = 1; i < 6; i++)
		hit (world, i, 70 + i);

	for (round = 0; round < 12; round++)
	{
		g_autoptr(GVariant) page = NULL;
		g_autoptr(GError)   error = NULL;
		guint64             sequence = 0;
		gsize               n_updates = 0;
		gsize               k;

		hit (world, 0, 500 + round);
		page = lrg_mmo_destruction_replicator_build_page (server, 1, 0, 0, 0, 100, 1024, NULL, &error);
		g_assert_no_error (error);
		page_counts (page, &n_updates, NULL);
		for (k = 0; k < n_updates; k++)
		{
			const gchar *id = NULL;

			update_at (page, k, &id, NULL, NULL, NULL, NULL);
			served[g_ascii_strtoull (id + 1, NULL, 10)]++;
		}
		g_assert_true (lrg_mmo_destruction_replica_apply_page (client, page, &sequence, &error));
		g_assert_no_error (error);
		g_assert_true (lrg_mmo_destruction_replicator_acknowledge (server, 1, sequence, &error));
	}
	/* the huge focus did not starve the small ones, and they did not
	 * starve it: it alternates with the round-robin */
	for (i = 1; i < 6; i++)
		g_assert_cmpuint (served[i], ==, 1);
	g_assert_cmpuint (served[0], >=, 5);
	for (i = 1; i < 6; i++)
	{
		g_autofree gchar *id = g_strdup_printf ("b%u", i);

		g_assert_true (checksum_of (world, id) == checksum_of (cworld, id));
	}
}

/* ==========================================================================
 * Shared encodings
 * ========================================================================== */

static void
test_shared_encodings (void)
{
	g_autoptr(LrgDestructionWorld)         world = make_world (4);
	g_autoptr(LrgMmoDestructionReplicator) server = lrg_mmo_destruction_replicator_new (world, ZONE);
	guint64                                snapshots = 0;
	guint64                                encodings = 0;
	guint64                                viewer;
	guint                                  i;

	g_object_set (server, "max-events-per-destructible", 0u, NULL);
	for (i = 0; i < 4; i++)
		hit (world, i, 9 + i);

	/* ten viewers, the same four snapshots: four encodings */
	for (viewer = 1; viewer <= 10; viewer++)
	{
		g_autoptr(GVariant) page = lrg_mmo_destruction_replicator_build_page (server, viewer, 0, 0, 0, 100, 65536,
		                                                                      NULL, NULL);
		gsize               n_updates = 0;

		g_assert_true (lrg_mmo_destruction_replicator_acknowledge (server, viewer, page_counts (page, &n_updates, NULL),
		                                                           NULL));
		g_assert_cmpuint (n_updates, ==, 4);
	}
	lrg_mmo_destruction_replicator_get_counters (server, NULL, NULL, &snapshots, &encodings, NULL);
	g_assert_cmpuint (snapshots, ==, 40);
	g_assert_cmpuint (encodings, ==, 4);

	/* a new revision of one box: one more encoding, however many read it */
	hit (world, 2, 77);
	for (viewer = 1; viewer <= 10; viewer++)
	{
		g_autoptr(GVariant) page = lrg_mmo_destruction_replicator_build_page (server, viewer, 0, 0, 0, 100, 65536,
		                                                                      NULL, NULL);

		g_assert_true (lrg_mmo_destruction_replicator_acknowledge (server, viewer, page_counts (page, NULL, NULL), NULL));
	}
	lrg_mmo_destruction_replicator_get_counters (server, NULL, NULL, &snapshots, &encodings, NULL);
	g_assert_cmpuint (snapshots, ==, 50);
	g_assert_cmpuint (encodings, ==, 5);
}

/* ==========================================================================
 * Removal and forget
 * ========================================================================== */

static void
on_removed (LrgMmoDestructionReplica *replica,
            const gchar              *id,
            gpointer                  user_data)
{
	LrgDestructionWorld *world = lrg_mmo_destruction_replica_get_world (replica);
	LrgDestructible     *d = lrg_destruction_world_lookup (world, id);

	g_ptr_array_add (user_data, g_strdup (id));
	if (d != NULL)
		g_assert_true (lrg_destruction_world_remove (world, d));
}

static void
test_removal (void)
{
	g_autoptr(LrgDestructionWorld)         world = make_world (5);
	g_autoptr(LrgDestructionWorld)         cworld = make_world (5);
	g_autoptr(LrgDestructionWorld)         lworld = make_world (5);
	g_autoptr(LrgMmoDestructionReplicator) server = lrg_mmo_destruction_replicator_new (world, ZONE);
	g_autoptr(LrgMmoDestructionReplica)    client = lrg_mmo_destruction_replica_new (cworld, ZONE);
	g_autoptr(LrgMmoDestructionReplica)    late = lrg_mmo_destruction_replica_new (lworld, ZONE);
	g_autoptr(GPtrArray)                   gone = g_ptr_array_new_with_free_func (g_free);
	g_autoptr(GPtrArray)                   late_gone = g_ptr_array_new_with_free_func (g_free);
	g_autoptr(GVariant)                    page = NULL;
	g_autoptr(GVariant)                    removals = NULL;
	const gchar                           *id = NULL;
	gsize                                  n_updates = 0;
	gsize                                  n_removals = 0;
	PumpStats                              stats;

	g_signal_connect (client, "removed", G_CALLBACK (on_removed), gone);
	g_signal_connect (late, "removed", G_CALLBACK (on_removed), late_gone);
	hit (world, 1, 1);
	hit (world, 2, 2);
	pump (server, client, 1, 0.0, 100.0, 4096, &stats);
	g_assert_cmpuint (lrg_mmo_destruction_replica_get_revision (client, "b1"), ==, 1);

	/* still registered: not a removal */
	g_assert_false (lrg_mmo_destruction_replicator_remove (server, "b1"));
	g_assert_false (lrg_mmo_destruction_replicator_remove (server, "b4"));
	g_assert_false (lrg_mmo_destruction_replicator_remove (server, ""));

	/* b1 (changed) and b4 (never changed) leave, announced; b2 (changed)
	 * leaves unannounced and refresh() finds it */
	g_assert_true (lrg_destruction_world_remove (world, lrg_destruction_world_lookup (world, "b1")));
	g_assert_true (lrg_destruction_world_remove (world, lrg_destruction_world_lookup (world, "b4")));
	g_assert_true (lrg_mmo_destruction_replicator_remove (server, "b1"));
	g_assert_true (lrg_mmo_destruction_replicator_remove (server, "b4"));
	g_assert_false (lrg_mmo_destruction_replicator_remove (server, "b1"));
	g_assert_false (lrg_mmo_destruction_replicator_remove (server, "b4"));
	g_assert_true (lrg_destruction_world_remove (world, lrg_destruction_world_lookup (world, "b2")));
	g_assert_cmpuint (lrg_mmo_destruction_replicator_refresh (server), ==, 1);
	g_assert_cmpuint (lrg_mmo_destruction_replicator_refresh (server), ==, 0);
	g_assert_cmpuint (lrg_mmo_destruction_replicator_get_revision (server, "b1"), ==, 0);
	hit (world, 3, 3);

	/* the page: the three removals, before the update, in removal order,
	 * whatever the viewer's radius */
	page = lrg_mmo_destruction_replicator_build_page (server, 1, 0, 0, 0, 100, 4096, NULL, NULL);
	page_counts (page, &n_updates, &n_removals);
	g_assert_cmpuint (n_removals, ==, 3);
	g_assert_cmpuint (n_updates, ==, 1);
	removals = g_variant_get_child_value (page, 5);
	g_variant_get_child (removals, 0, "&s", &id);
	g_assert_cmpstr (id, ==, "b1");
	g_variant_get_child (removals, 1, "&s", &id);
	g_assert_cmpstr (id, ==, "b4");
	g_variant_get_child (removals, 2, "&s", &id);
	g_assert_cmpstr (id, ==, "b2");

	pump (server, client, 1, 0.0, 100.0, 4096, &stats);
	g_assert_cmpuint (gone->len, ==, 3);
	g_assert_cmpstr (g_ptr_array_index (gone, 0), ==, "b1");
	g_assert_cmpuint (lrg_mmo_destruction_replica_get_revision (client, "b1"), ==, 0);
	g_assert_cmpuint (lrg_destruction_world_get_count (cworld), ==, 2);
	g_assert_true (worlds_equal (world, cworld));
	/* acknowledged: not sent again */
	g_clear_pointer (&page, g_variant_unref);
	page = lrg_mmo_destruction_replicator_build_page (server, 1, 0, 0, 0, 100, 4096, NULL, NULL);
	page_counts (page, &n_updates, &n_removals);
	g_assert_cmpuint (n_removals + n_updates, ==, 0);

	/* a client that connects later, with the level as it shipped, far
	 * from everything, still learns what is gone */
	pump (server, late, 2, 5000.0, 1.0, 4096, &stats);
	g_assert_cmpuint (late_gone->len, ==, 3);
	g_assert_cmpuint (lrg_destruction_world_get_count (lworld), ==, 2);
}

static void
test_forget (void)
{
	g_autoptr(LrgDestructionWorld)         world = make_world (3);
	g_autoptr(LrgDestructionWorld)         cworld = make_world (3);
	g_autoptr(LrgMmoDestructionReplicator) server = lrg_mmo_destruction_replicator_new (world, ZONE);
	g_autoptr(LrgMmoDestructionReplica)    client = lrg_mmo_destruction_replica_new (cworld, ZONE);
	g_autoptr(GVariant)                    page = NULL;
	g_autoptr(GError)                      error = NULL;
	guint64                                sequence = 0;
	PumpStats                              stats;

	hit (world, 0, 1);
	hit (world, 1, 2);
	lrg_mmo_destruction_replicator_set_focus (server, 1, "b1");
	pump (server, client, 1, 0.0, 100.0, 4096, &stats);
	g_assert_cmpuint (lrg_mmo_destruction_replicator_get_viewer_revision (server, 1, "b1"), ==, 2);

	/* the connection drops: the server forgets the viewer */
	lrg_mmo_destruction_replicator_forget (server, 1);
	lrg_mmo_destruction_replicator_forget (server, 1);
	g_assert_cmpuint (lrg_mmo_destruction_replicator_get_viewer_revision (server, 1, "b1"), ==, 0);

	/* a client that reconnects without starting over is told so: the
	 * server sends from revision 0, the replica is at revision 1 */
	page = lrg_mmo_destruction_replicator_build_page (server, 1, 0, 0, 0, 100, 4096, NULL, NULL);
	g_assert_false (lrg_mmo_destruction_replica_apply_page (client, page, &sequence, &error));
	g_assert_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA);
	g_clear_error (&error);
	g_assert_true (worlds_equal (world, cworld));

	/* the right way: level-load state, reset, then the pages */
	lrg_destruction_world_restore_all (cworld);
	lrg_mmo_destruction_replica_reset (client);
	g_assert_cmpuint (lrg_mmo_destruction_replica_get_revision (client, "b0"), ==, 0);
	g_assert_cmpuint (lrg_mmo_destruction_replica_get_last_sequence (client), ==, 0);
	g_assert_false (worlds_equal (world, cworld));
	pump (server, client, 1, 0.0, 100.0, 4096, &stats);
	g_assert_true (worlds_equal (world, cworld));
}

/* ==========================================================================
 * One event, three destructibles
 * ========================================================================== */

static guint damaged_signals = 0;

static void
on_replica_damaged (LrgMmoDestructionReplica *replica,
                    LrgDestructible          *destructible,
                    const LrgDamageEvent     *event,
                    const LrgDamageResult    *result,
                    gpointer                  user_data)
{
	g_assert_true (LRG_IS_DESTRUCTIBLE (destructible));
	g_assert_nonnull (event);
	g_assert_true (lrg_damage_result_changed (result));
	damaged_signals++;
}

static void
test_multi_target (void)
{
	g_autoptr(LrgDestructionWorld)         world = make_world (5);
	g_autoptr(LrgDestructionWorld)         cworld = make_world (5);
	g_autoptr(LrgDestructionWorld)         reference = make_world (5);
	g_autoptr(LrgMmoDestructionReplicator) server = lrg_mmo_destruction_replicator_new (world, ZONE);
	g_autoptr(LrgMmoDestructionReplica)    client = lrg_mmo_destruction_replica_new (cworld, ZONE);
	g_autoptr(GVariant)                    page = NULL;
	guint64                                events = 0;
	gsize                                  n_updates = 0;
	PumpStats                              stats;
	guint                                  i;

	g_signal_connect (client, "damaged", G_CALLBACK (on_replica_damaged), NULL);
	damaged_signals = 0;

	/* one blast at b1 wide enough for b0, b1 and b2 (not b3: its near
	 * face is 19 m away, the radius is 14) */
	g_assert_cmpuint (hit_radius (world, 10.0, 14.0, 300.0, 4242), ==, 3);
	g_assert_cmpuint (hit_radius (reference, 10.0, 14.0, 300.0, 4242), ==, 3);

	/* the page carries the event once per destructible it changed */
	page = lrg_mmo_destruction_replicator_build_page (server, 1, 10, 0, 0, 100, 8192, NULL, NULL);
	page_counts (page, &n_updates, NULL);
	g_assert_cmpuint (n_updates, ==, 3);
	for (i = 0; i < 3; i++)
	{
		gsize payload = 0;

		update_at (page, i, NULL, NULL, NULL, NULL, &payload);
		g_assert_cmpuint (payload, ==, LRG_DAMAGE_EVENT_BYTES);
	}
	lrg_mmo_destruction_replicator_acknowledge (server, 1, page_counts (page, NULL, NULL), NULL);
	g_assert_true (lrg_mmo_destruction_replica_apply_page (client, page, NULL, NULL));

	/* each of the three was hit exactly once, as on the server, and as
	 * in a world that simply got the one event */
	for (i = 0; i < 5; i++)
	{
		g_autofree gchar *id = g_strdup_printf ("b%u", i);

		g_assert_cmpuint (box_of (cworld, id)->hits, ==, i < 3 ? 1 : 0);
		g_assert_cmpuint (box_of (cworld, id)->hits, ==, box_of (world, id)->hits);
		g_assert_true (box_of (cworld, id)->health == box_of (world, id)->health);
	}
	g_assert_true (worlds_equal (world, cworld));
	g_assert_true (worlds_equal (reference, cworld));
	g_assert_cmpuint (damaged_signals, ==, 3);
	lrg_mmo_destruction_replica_get_counters (client, NULL, &events, NULL, NULL);
	g_assert_cmpuint (events, ==, 3);

	/* a viewer that sees only b2 gets the blast for b2 only */
	{
		g_autoptr(LrgDestructionWorld)      nworld = make_world (5);
		g_autoptr(LrgMmoDestructionReplica) narrow = lrg_mmo_destruction_replica_new (nworld, ZONE);

		pump (server, narrow, 2, 22.0, 3.0, 4096, &stats);
		g_assert_cmpuint (box_of (nworld, "b2")->hits, ==, 1);
		g_assert_cmpuint (box_of (nworld, "b1")->hits, ==, 0);
		g_assert_cmpuint (box_of (nworld, "b0")->hits, ==, 0);
		g_assert_true (checksum_of (nworld, "b2") == checksum_of (world, "b2"));
	}
}

/* ==========================================================================
 * State that moves without an event
 * ========================================================================== */

static guint snapshot_signals = 0;

static void
on_snapshot_applied (LrgMmoDestructionReplica *replica,
                     LrgDestructible          *destructible,
                     guint64                   revision,
                     gpointer                  user_data)
{
	g_assert_true (LRG_IS_DESTRUCTIBLE (destructible));
	g_assert_cmpuint (revision, ==,
	                  lrg_mmo_destruction_replica_get_revision (replica,
	                                                            lrg_destructible_get_destructible_id (destructible)));
	snapshot_signals++;
}

static void
test_drift (void)
{
	g_autoptr(LrgDestructionWorld)         world = make_world (3);
	g_autoptr(LrgDestructionWorld)         cworld = make_world (3);
	g_autoptr(LrgMmoDestructionReplicator) server = lrg_mmo_destruction_replicator_new (world, ZONE);
	g_autoptr(LrgMmoDestructionReplica)    client = lrg_mmo_destruction_replica_new (cworld, ZONE);
	guint64                                events = 0;
	guint64                                snapshots = 0;
	guint64                                revision;
	PumpStats                              stats;
	guint                                  i;

	g_signal_connect (client, "snapshot-applied", G_CALLBACK (on_snapshot_applied), NULL);
	snapshot_signals = 0;
	/* exact mode: once a state moved, only its snapshot is sent */
	g_object_set (server, "event-grace", 0u, NULL);
	/* b0 settles for 4 steps after a hit; b1 changes only when hit */
	box_of (world, "b0")->settle_steps = 4;
	box_of (cworld, "b0")->settle_steps = 4;

	hit (world, 0, 1);
	hit (world, 1, 2);
	/* right after the events nothing drifted: refresh finds nothing, and
	 * the client would be exact from the events alone */
	g_assert_cmpuint (lrg_mmo_destruction_replicator_refresh (server), ==, 0);
	revision = lrg_mmo_destruction_replicator_get_revision (server, "b0");
	g_assert_cmpuint (lrg_mmo_destruction_replicator_get_retained_events (server, "b0"), ==, 1);

	/* the server steps: b0 sags, b1 does not. Each refresh that sees b0
	 * moved gives it a new revision and drops its events */
	lrg_destruction_world_step (world, 1.0 / 60.0);
	g_assert_cmpuint (lrg_mmo_destruction_replicator_refresh (server), ==, 1);
	g_assert_cmpuint (lrg_mmo_destruction_replicator_get_revision (server, "b0"), >, revision);
	g_assert_cmpuint (lrg_mmo_destruction_replicator_get_retained_events (server, "b0"), ==, 0);
	g_assert_cmpuint (lrg_mmo_destruction_replicator_get_retained_events (server, "b1"), ==, 1);

	/* a client served now gets b0 as a snapshot (mid-settle) and b1 as
	 * its event, and holds exactly the server's state of this tick */
	pump (server, client, 1, 0.0, 100.0, 4096, &stats);
	lrg_mmo_destruction_replica_get_counters (client, NULL, &events, &snapshots, NULL);
	g_assert_cmpuint (events, ==, 1);
	g_assert_cmpuint (snapshots, ==, 1);
	g_assert_cmpuint (snapshot_signals, ==, 1);
	g_assert_true (worlds_equal (world, cworld));

	/* the server settles (3 more steps, then rest); refreshes follow it
	 * and stop finding anything once it stands still */
	for (i = 0; i < 3; i++)
	{
		lrg_destruction_world_step (world, 1.0 / 60.0);
		g_assert_cmpuint (lrg_mmo_destruction_replicator_refresh (server), ==, 1);
	}
	lrg_destruction_world_step (world, 1.0 / 60.0);
	g_assert_cmpuint (lrg_mmo_destruction_replicator_refresh (server), ==, 0);
	lrg_destruction_world_step (world, 1.0 / 60.0);
	g_assert_cmpuint (lrg_mmo_destruction_replicator_refresh (server), ==, 0);
	pump (server, client, 1, 0.0, 100.0, 4096, &stats);
	g_assert_true (worlds_equal (world, cworld));
	g_assert_cmpuint (box_of (cworld, "b0")->sag, ==, 12);

	/* at rest again, the next hit travels as an event */
	hit (world, 1, 3);
	pump (server, client, 1, 0.0, 100.0, 4096, &stats);
	lrg_mmo_destruction_replica_get_counters (client, NULL, &events, NULL, NULL);
	g_assert_cmpuint (events, ==, 2);
	g_assert_true (worlds_equal (world, cworld));

	/* a hit on a destructible that was hit in an earlier tick and not
	 * yet found at rest starts a new run: its two events must not be
	 * replayed back to back, something may have moved in between */
	hit (world, 2, 30);
	lrg_destruction_world_step (world, 1.0 / 60.0);
	hit (world, 2, 31);
	g_assert_cmpuint (lrg_mmo_destruction_replicator_get_retained_events (server, "b2"), ==, 1);
	/* two hits in one tick are one run */
	hit (world, 2, 32);
	g_assert_cmpuint (lrg_mmo_destruction_replicator_get_retained_events (server, "b2"), ==, 2);
	lrg_destruction_world_step (world, 1.0 / 60.0);
	g_assert_cmpuint (lrg_mmo_destruction_replicator_refresh (server), ==, 0);
	pump (server, client, 1, 0.0, 100.0, 4096, &stats);
	lrg_mmo_destruction_replica_get_counters (client, NULL, &events, &snapshots, NULL);
	g_assert_cmpuint (snapshots, ==, 3);
	g_assert_true (worlds_equal (world, cworld));

	/* with drift tracking off, refresh only looks for removals */
	g_object_set (server, "track-drift", FALSE, NULL);
	hit (world, 0, 4);
	lrg_destruction_world_step (world, 1.0 / 60.0);
	g_assert_cmpuint (lrg_mmo_destruction_replicator_refresh (server), ==, 0);
	g_object_set (server, "track-drift", TRUE, NULL);
}

static void
test_event_grace (void)
{
	g_autoptr(LrgDestructionWorld)         world = make_world (2);
	g_autoptr(LrgDestructionWorld)         live_world = make_world (2);
	g_autoptr(LrgDestructionWorld)         late_world = make_world (2);
	g_autoptr(LrgMmoDestructionReplicator) server = lrg_mmo_destruction_replicator_new (world, ZONE);
	g_autoptr(LrgMmoDestructionReplica)    live = lrg_mmo_destruction_replica_new (live_world, ZONE);
	g_autoptr(LrgMmoDestructionReplica)    late = lrg_mmo_destruction_replica_new (late_world, ZONE);
	g_autoptr(GVariant)                    page = NULL;
	g_autoptr(GVariant)                    next = NULL;
	guint                                  grace = 0;
	guint64                                events = 0;
	guint64                                snapshots = 0;
	guint64                                sequence = 0;
	guchar                                 kind = 9;
	gboolean                               more = FALSE;
	PumpStats                              stats;
	guint                                  i;

	g_object_get (server, "event-grace", &grace, NULL);
	g_assert_cmpuint (grace, ==, 30);
	g_object_set (server, "event-grace", 10u, NULL);
	/* b0 keeps settling for 6 steps after a hit */
	box_of (world, "b0")->settle_steps = 6;
	box_of (live_world, "b0")->settle_steps = 6;
	box_of (late_world, "b0")->settle_steps = 6;
	/* (a state larger than an event, or one event would go as a snapshot) */
	box_of (world, "b0")->pad = 200;
	box_of (live_world, "b0")->pad = 200;
	box_of (late_world, "b0")->pad = 200;

	/* a hit, two steps: the state has moved, but the event is fresh. A
	 * viewer watching live gets the event first (and is told more is
	 * coming), then the snapshot of the state as it is */
	hit (world, 0, 1);
	for (i = 0; i < 2; i++)
	{
		lrg_destruction_world_step (world, 1.0 / 60.0);
		lrg_mmo_destruction_replicator_refresh (server);
	}
	g_assert_cmpuint (lrg_mmo_destruction_replicator_get_retained_events (server, "b0"), ==, 1);
	page = lrg_mmo_destruction_replicator_build_page (server, 1, 0, 0, 0, 100, 4096, &more, NULL);
	update_at (page, 0, NULL, &kind, NULL, NULL, NULL);
	g_assert_cmpuint (kind, ==, LRG_MMO_DESTRUCTION_UPDATE_EVENTS);
	g_assert_true (more);
	g_assert_true (lrg_mmo_destruction_replica_apply_page (live, page, &sequence, NULL));
	g_assert_cmpuint (box_of (live_world, "b0")->hits, ==, 1);
	/* the hit is there, the settling the server did since is not yet */
	g_assert_true (checksum_of (world, "b0") != checksum_of (live_world, "b0"));
	g_assert_true (lrg_mmo_destruction_replicator_acknowledge (server, 1, sequence, NULL));
	next = lrg_mmo_destruction_replicator_build_page (server, 1, 0, 0, 0, 100, 4096, &more, NULL);
	update_at (next, 0, NULL, &kind, NULL, NULL, NULL);
	g_assert_cmpuint (kind, ==, LRG_MMO_DESTRUCTION_UPDATE_SNAPSHOT);
	g_assert_false (more);
	g_assert_true (lrg_mmo_destruction_replica_apply_page (live, next, &sequence, NULL));
	g_assert_true (lrg_mmo_destruction_replicator_acknowledge (server, 1, sequence, NULL));
	g_assert_true (checksum_of (world, "b0") == checksum_of (live_world, "b0"));

	/* the server settles and rests; long after the grace a late viewer
	 * gets no stale event, only the snapshot */
	for (i = 0; i < 20; i++)
	{
		lrg_destruction_world_step (world, 1.0 / 60.0);
		lrg_mmo_destruction_replicator_refresh (server);
	}
	pump (server, late, 2, 0.0, 100.0, 4096, &stats);
	lrg_mmo_destruction_replica_get_counters (late, NULL, &events, &snapshots, NULL);
	g_assert_cmpuint (events, ==, 0);
	g_assert_cmpuint (snapshots, ==, 1);
	pump (server, live, 1, 0.0, 100.0, 4096, &stats);
	g_assert_true (worlds_equal (world, live_world));
	g_assert_true (worlds_equal (world, late_world));

	/* the next hit starts a new run from the revision both hold */
	hit (world, 0, 2);
	g_assert_cmpuint (lrg_mmo_destruction_replicator_get_retained_events (server, "b0"), ==, 1);
	pump (server, late, 2, 0.0, 100.0, 4096, &stats);
	lrg_mmo_destruction_replica_get_counters (late, NULL, &events, &snapshots, NULL);
	g_assert_cmpuint (events, ==, 1);
	g_assert_true (worlds_equal (world, late_world));
}

static void
test_unexplained_change (void)
{
	g_autoptr(LrgDestructionWorld)         world = make_world (2);
	g_autoptr(LrgDestructionWorld)         cworld = make_world (2);
	g_autoptr(LrgMmoDestructionReplicator) server = lrg_mmo_destruction_replicator_new (world, ZONE);
	g_autoptr(LrgMmoDestructionReplica)    client = lrg_mmo_destruction_replica_new (cworld, ZONE);
	g_autoptr(LrgDamageEvent)              event = NULL;
	const gdouble                          at[3] = { 0.0, 0.0, 0.0 };
	guint64                                events = 0;
	guint64                                snapshots = 0;
	guint64                                revision;
	PumpStats                              stats;

	g_object_set (server, "event-grace", 0u, NULL);
	hit (world, 0, 1);
	hit (world, 0, 2);
	pump (server, client, 1, 0.0, 100.0, 4096, &stats);
	revision = lrg_mmo_destruction_replicator_get_revision (server, "b0");

	/* a restore is a state change no event made: a new revision, the
	 * events dropped; the client gets the intact box as a snapshot */
	lrg_destructible_restore (lrg_destruction_world_lookup (world, "b0"));
	g_assert_cmpuint (lrg_mmo_destruction_replicator_get_revision (server, "b0"), >, revision);
	g_assert_cmpuint (lrg_mmo_destruction_replicator_get_retained_events (server, "b0"), ==, 0);
	pump (server, client, 1, 0.0, 100.0, 4096, &stats);
	lrg_mmo_destruction_replica_get_counters (client, NULL, &events, &snapshots, NULL);
	g_assert_cmpuint (events, ==, 2);
	g_assert_cmpuint (snapshots, ==, 1);
	g_assert_cmpuint (box_of (cworld, "b0")->hits, ==, 0);
	g_assert_true (worlds_equal (world, cworld));

	/* a host edit nobody signals: mark_changed() */
	box_of (world, "b1")->health = 123.0;
	g_assert_true (lrg_mmo_destruction_replicator_mark_changed (server, "b1"));
	g_assert_false (lrg_mmo_destruction_replicator_mark_changed (server, "nobody"));
	pump (server, client, 1, 0.0, 100.0, 4096, &stats);
	g_assert_true (box_of (cworld, "b1")->health == 123.0);
	g_assert_true (worlds_equal (world, cworld));

	/* damage applied past the world (straight to the destructible) that
	 * changes the coarse state is caught the same way */
	event = lrg_damage_event_new_explosion (at, 3.0, 50.0);
	g_assert_true (lrg_destructible_apply_damage (lrg_destruction_world_lookup (world, "b0"), event, NULL, NULL));
	pump (server, client, 1, 0.0, 100.0, 4096, &stats);
	g_assert_true (worlds_equal (world, cworld));
	lrg_mmo_destruction_replica_get_counters (client, NULL, &events, &snapshots, NULL);
	g_assert_cmpuint (events, ==, 2);
	g_assert_cmpuint (snapshots, ==, 3);
}

/* ==========================================================================
 * Hostile pages
 * ========================================================================== */

static guint64
fnv (const guint8 *data,
     gsize         len)
{
	guint64 h = G_GUINT64_CONSTANT (0xcbf29ce484222325);
	gsize   i;

	for (i = 0; i < len; i++)
	{
		h ^= data[i];
		h *= G_GUINT64_CONSTANT (0x100000001b3);
	}
	return h;
}

/* craft:
 * A page with one update, every field chosen by the test. */
static GVariant *
craft (guint32       version,
       const gchar  *zone,
       guint64       sequence,
       const gchar  *id,
       guchar        kind,
       guint64       base,
       guint64       revision,
       const guint8 *payload,
       gsize         size,
       gboolean      good_check,
       const gchar  *removal)
{
	GVariantBuilder updates;
	GVariantBuilder removals;

	g_variant_builder_init (&updates, G_VARIANT_TYPE ("a(sytttay)"));
	g_variant_builder_init (&removals, G_VARIANT_TYPE ("as"));
	if (id != NULL)
		g_variant_builder_add (&updates, "(syttt@ay)", id, kind, base, revision,
		                       good_check ? fnv (payload, size) : fnv (payload, size) + 1,
		                       g_variant_new_fixed_array (G_VARIANT_TYPE_BYTE, payload, size, 1));
	if (removal != NULL)
		g_variant_builder_add (&removals, "s", removal);
	return g_variant_ref_sink (g_variant_new ("(ustt@a(sytttay)@as)", version, zone, sequence, (guint64) 0,
	                                          g_variant_builder_end (&updates), g_variant_builder_end (&removals)));
}

/* expect_refused:
 * The page must be refused, with the client's world, revisions and
 * sequence exactly as they were. */
static void
expect_refused (LrgMmoDestructionReplica *client,
                GVariant                 *page,
                gint                      code)
{
	LrgDestructionWorld *world = lrg_mmo_destruction_replica_get_world (client);
	g_autoptr(GError)    error = NULL;
	guint64              before = lrg_sim_stateful_checksum (LRG_SIM_STATEFUL (world));
	guint64              revision = lrg_mmo_destruction_replica_get_revision (client, "b0");
	guint64              last = lrg_mmo_destruction_replica_get_last_sequence (client);
	guint64              rejected = 0;
	guint64              rejected_after = 0;
	guint64              sequence = 77;

	lrg_mmo_destruction_replica_get_counters (client, NULL, NULL, NULL, &rejected);
	g_assert_false (lrg_mmo_destruction_replica_apply_page (client, page, &sequence, &error));
	g_assert_nonnull (error);
	if (code >= 0)
		g_assert_error (error, G_IO_ERROR, code);
	g_assert_cmpuint (sequence, ==, 0);
	g_assert_cmpuint (lrg_sim_stateful_checksum (LRG_SIM_STATEFUL (world)), ==, before);
	g_assert_cmpuint (lrg_mmo_destruction_replica_get_revision (client, "b0"), ==, revision);
	g_assert_cmpuint (lrg_mmo_destruction_replica_get_last_sequence (client), ==, last);
	lrg_mmo_destruction_replica_get_counters (client, NULL, NULL, NULL, &rejected_after);
	g_assert_cmpuint (rejected_after, ==, rejected + 1);
}

static void
test_hostile_pages (void)
{
	g_autoptr(LrgDestructionWorld)         world = make_world (3);
	g_autoptr(LrgDestructionWorld)         cworld = make_world (3);
	g_autoptr(LrgMmoDestructionReplicator) server = lrg_mmo_destruction_replicator_new (world, ZONE);
	g_autoptr(LrgMmoDestructionReplica)    client = lrg_mmo_destruction_replica_new (cworld, ZONE);
	g_autoptr(LrgDamageEvent)              event = NULL;
	g_autoptr(GBytes)                      record = NULL;
	g_autoptr(GBytes)                      state = NULL;
	g_autoptr(GVariant)                    good = NULL;
	g_autoptr(GBytes)                      wire = NULL;
	g_autoptr(GError)                      error = NULL;
	const gdouble                          at[3] = { 0.0, 0.0, 0.0 };
	const guint8                          *rec;
	const guint8                          *raw;
	guint8                                 two[2 * LRG_DAMAGE_EVENT_BYTES];
	guint8                                 bad[LRG_DAMAGE_EVENT_BYTES];
	gsize                                  raw_size = 0;
	gsize                                  state_size = 0;
	guint64                                sequence = 0;
	PumpStats                              stats;
	gsize                                  cut;
	gsize                                  refused = 0;
	guint                                  i;

	/* the client already follows the server (b0 at revision 2) */
	hit (world, 0, 1);
	hit (world, 0, 2);
	pump (server, client, 1, 0.0, 100.0, 4096, &stats);
	g_assert_cmpuint (lrg_mmo_destruction_replica_get_revision (client, "b0"), ==, 2);

	/* material for the forgeries: a valid event record, a valid state */
	event = lrg_damage_event_new_explosion (at, 3.0, 50.0);
	record = lrg_damage_event_to_bytes (event);
	rec = g_bytes_get_data (record, NULL);
	memcpy (two, rec, LRG_DAMAGE_EVENT_BYTES);
	memcpy (two + LRG_DAMAGE_EVENT_BYTES, rec, LRG_DAMAGE_EVENT_BYTES);
	{
		g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new ();

		lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (lrg_destruction_world_lookup (world, "b0")), buffer);
		state = lrg_state_buffer_to_bytes (buffer);
	}

	/* a real page the server would send next, to cut and corrupt */
	hit (world, 0, 3);
	hit (world, 1, 4);
	good = lrg_mmo_destruction_replicator_build_page (server, 1, 0, 0, 0, 100, 4096, NULL, NULL);
	wire = g_variant_get_data_as_bytes (good);
	raw = g_bytes_get_data (wire, &raw_size);

	/* --- not a page at all --- */
	{
		g_autoptr(GVariant) wrong = g_variant_ref_sink (g_variant_new ("(ts)", (guint64) 5, "hello"));
		g_autoptr(GVariant) entity = g_variant_ref_sink (g_variant_new_parsed ("(@t 5, @a(ttddday) [], @at [])"));

		expect_refused (client, wrong, G_IO_ERROR_INVALID_DATA);
		expect_refused (client, entity, G_IO_ERROR_INVALID_DATA);
	}
	g_assert_false (lrg_mmo_destruction_replica_apply_bytes (client, NULL, &sequence, &error));
	g_assert_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA);
	g_clear_error (&error);

	/* --- truncated at every length --- */
	for (cut = 0; cut < raw_size; cut++)
	{
		g_autoptr(GBytes) part = g_bytes_new (raw, cut);
		guint64           before = lrg_sim_stateful_checksum (LRG_SIM_STATEFUL (cworld));

		sequence = 5;
		g_assert_false (lrg_mmo_destruction_replica_apply_bytes (client, part, &sequence, &error));
		g_assert_nonnull (error);
		g_clear_error (&error);
		g_assert_cmpuint (sequence, ==, 0);
		g_assert_cmpuint (lrg_sim_stateful_checksum (LRG_SIM_STATEFUL (cworld)), ==, before);
	}

	/* --- one byte flipped anywhere, each time against a fresh client
	 * that stands where the real one does (b0 at revision 2). The page
	 * is refused and changes nothing, or it is still a valid page (the
	 * flip hit the sequence, the server tick or a revision, which only
	 * authentication could protect) and then does what the good page
	 * does --- */
	for (i = 0; i < raw_size; i++)
	{
		g_autoptr(LrgDestructionWorld)      fworld = make_world (3);
		g_autoptr(LrgMmoDestructionReplica) fresh = lrg_mmo_destruction_replica_new (fworld, ZONE);
		g_autoptr(GVariant)                 start = NULL;
		g_autoptr(GBytes)                   flipped = NULL;
		g_autofree guint8                  *copy = g_memdup2 (raw, raw_size);
		const guint8                       *data;
		gsize                               size = 0;
		guint64                             before;

		data = g_bytes_get_data (state, &size);
		start = craft (LRG_MMO_DESTRUCTION_PROTOCOL_VERSION, ZONE, 1, "b0", LRG_MMO_DESTRUCTION_UPDATE_SNAPSHOT,
		               0, 2, data, size, TRUE, NULL);
		g_assert_true (lrg_mmo_destruction_replica_apply_page (fresh, start, NULL, NULL));
		g_assert_true (checksum_of (fworld, "b0") == checksum_of (cworld, "b0"));
		before = lrg_sim_stateful_checksum (LRG_SIM_STATEFUL (fworld));

		copy[i] ^= 0x5a;
		flipped = g_bytes_new (copy, raw_size);
		if (!lrg_mmo_destruction_replica_apply_bytes (fresh, flipped, &sequence, &error))
		{
			g_assert_nonnull (error);
			g_clear_error (&error);
			g_assert_cmpuint (lrg_sim_stateful_checksum (LRG_SIM_STATEFUL (fworld)), ==, before);
			g_assert_cmpuint (lrg_mmo_destruction_replica_get_revision (fresh, "b0"), ==, 2);
			g_assert_cmpuint (lrg_mmo_destruction_replica_get_last_sequence (fresh), ==, 1);
			refused++;
		}
		else
			g_assert_true (worlds_equal (world, fworld));
	}
	/* nearly every flip is caught */
	g_assert_cmpuint (refused, >=, raw_size - 40);

	/* --- forged pages, one wrong thing each --- */
	rec = g_bytes_get_data (record, NULL);
	raw = g_bytes_get_data (state, &state_size);
	{
		/* (what, page, expected code) */
		g_autoptr(GVariant) p_version = craft (LRG_MMO_DESTRUCTION_PROTOCOL_VERSION + 1, ZONE, 900, "b0", 0, 2, 3, rec,
		                                       128, TRUE, NULL);
		/* protocol 1: the same layout, but its snapshots are not ours */
		g_autoptr(GVariant) p_version_old = craft (1, ZONE, 900, "b0", 0, 2, 3, rec, 128, TRUE, NULL);
		g_autoptr(GVariant) p_zone = craft (LRG_MMO_DESTRUCTION_PROTOCOL_VERSION, "other", 900, "b0", 0, 2, 3, rec, 128, TRUE, NULL);
		g_autoptr(GVariant) p_sequence = craft (LRG_MMO_DESTRUCTION_PROTOCOL_VERSION, ZONE, 0, "b0", 0, 2, 3, rec, 128, TRUE, NULL);
		g_autoptr(GVariant) p_unknown = craft (LRG_MMO_DESTRUCTION_PROTOCOL_VERSION, ZONE, 900, "nobody", 0, 0, 1, rec, 128, TRUE, NULL);
		g_autoptr(GVariant) p_empty_id = craft (LRG_MMO_DESTRUCTION_PROTOCOL_VERSION, ZONE, 900, "", 0, 0, 1, rec, 128, TRUE, NULL);
		g_autoptr(GVariant) p_gap = craft (LRG_MMO_DESTRUCTION_PROTOCOL_VERSION, ZONE, 900, "b0", 0, 1, 3, rec, 128, TRUE, NULL);
		g_autoptr(GVariant) p_ahead = craft (LRG_MMO_DESTRUCTION_PROTOCOL_VERSION, ZONE, 900, "b0", 0, 5, 6, rec, 128, TRUE, NULL);
		g_autoptr(GVariant) p_backward = craft (LRG_MMO_DESTRUCTION_PROTOCOL_VERSION, ZONE, 900, "b0", 0, 2, 2, rec, 128, TRUE, NULL);
		g_autoptr(GVariant) p_too_many = craft (LRG_MMO_DESTRUCTION_PROTOCOL_VERSION, ZONE, 900, "b0", 0, 2, 3, two, 256, TRUE, NULL);
		g_autoptr(GVariant) p_check = craft (LRG_MMO_DESTRUCTION_PROTOCOL_VERSION, ZONE, 900, "b0", 0, 2, 3, rec, 128, FALSE, NULL);
		g_autoptr(GVariant) p_size = craft (LRG_MMO_DESTRUCTION_PROTOCOL_VERSION, ZONE, 900, "b0", 0, 2, 3, rec, 127, TRUE, NULL);
		g_autoptr(GVariant) p_none = craft (LRG_MMO_DESTRUCTION_PROTOCOL_VERSION, ZONE, 900, "b0", 0, 2, 3, rec, 0, TRUE, NULL);
		g_autoptr(GVariant) p_kind = craft (LRG_MMO_DESTRUCTION_PROTOCOL_VERSION, ZONE, 900, "b0", 7, 2, 3, rec, 128, TRUE, NULL);
		g_autoptr(GVariant) p_old_snap = craft (LRG_MMO_DESTRUCTION_PROTOCOL_VERSION, ZONE, 900, "b0", 1, 0, 2, raw, state_size, TRUE, NULL);
		g_autoptr(GVariant) p_snap_base = craft (LRG_MMO_DESTRUCTION_PROTOCOL_VERSION, ZONE, 900, "b0", 1, 2, 9, raw, state_size, TRUE, NULL);
		g_autoptr(GVariant) p_snap_cut = craft (LRG_MMO_DESTRUCTION_PROTOCOL_VERSION, ZONE, 900, "b0", 1, 0, 9, raw, state_size - 3, TRUE, NULL);
		g_autoptr(GVariant) p_snap_junk = craft (LRG_MMO_DESTRUCTION_PROTOCOL_VERSION, ZONE, 900, "b0", 1, 0, 9, rec, 128, TRUE, NULL);
		g_autoptr(GVariant) p_both = craft (LRG_MMO_DESTRUCTION_PROTOCOL_VERSION, ZONE, 900, "b0", 0, 2, 3, rec, 128, TRUE, "b0");
		g_autoptr(GVariant) p_bad_removal = craft (LRG_MMO_DESTRUCTION_PROTOCOL_VERSION, ZONE, 900, NULL, 0, 0, 0, NULL, 0, TRUE, "");
		expect_refused (client, p_version, G_IO_ERROR_INVALID_DATA);
		expect_refused (client, p_version_old, G_IO_ERROR_INVALID_DATA);
		expect_refused (client, p_version, G_IO_ERROR_INVALID_DATA);
		expect_refused (client, p_zone, G_IO_ERROR_INVALID_DATA);
		expect_refused (client, p_sequence, G_IO_ERROR_INVALID_DATA);
		expect_refused (client, p_unknown, G_IO_ERROR_NOT_FOUND);
		expect_refused (client, p_empty_id, G_IO_ERROR_INVALID_DATA);
		/* revision continuity: behind, ahead, not advancing, and more
		 * events than revisions between base and revision */
		expect_refused (client, p_gap, G_IO_ERROR_INVALID_DATA);
		expect_refused (client, p_ahead, G_IO_ERROR_INVALID_DATA);
		expect_refused (client, p_backward, G_IO_ERROR_INVALID_DATA);
		expect_refused (client, p_too_many, G_IO_ERROR_INVALID_DATA);
		/* payloads */
		expect_refused (client, p_check, G_IO_ERROR_INVALID_DATA);
		expect_refused (client, p_size, G_IO_ERROR_INVALID_DATA);
		expect_refused (client, p_none, G_IO_ERROR_INVALID_DATA);
		expect_refused (client, p_kind, G_IO_ERROR_INVALID_DATA);
		/* snapshots: not newer, with a base, truncated state (the
		 * destructible's own loader refuses), junk state */
		expect_refused (client, p_old_snap, G_IO_ERROR_INVALID_DATA);
		expect_refused (client, p_snap_base, G_IO_ERROR_INVALID_DATA);
		expect_refused (client, p_snap_cut, -1);
		expect_refused (client, p_snap_junk, -1);
		/* removed and updated at once; an empty removal */
		expect_refused (client, p_both, G_IO_ERROR_INVALID_DATA);
		expect_refused (client, p_bad_removal, G_IO_ERROR_INVALID_DATA);
	}

	/* --- corrupted event bytes behind a checksum the attacker fixed:
	 * the record's own checksum and field checks refuse it --- */
	for (i = 0; i < LRG_DAMAGE_EVENT_BYTES; i += 3)
	{
		g_autoptr(GVariant) page = NULL;

		memcpy (bad, rec, LRG_DAMAGE_EVENT_BYTES);
		bad[i] ^= 0x41;
		page = craft (LRG_MMO_DESTRUCTION_PROTOCOL_VERSION, ZONE, 900, "b0", 0, 2, 3, bad, 128, TRUE, NULL);
		expect_refused (client, page, G_IO_ERROR_INVALID_DATA);
	}

	/* --- a snapshot over the client's limit --- */
	{
		g_autoptr(GVariant) page = craft (LRG_MMO_DESTRUCTION_PROTOCOL_VERSION, ZONE, 900, "b0", 1, 0, 9, raw, state_size, TRUE, NULL);

		g_object_set (client, "max-snapshot-bytes", (guint) (state_size - 1), NULL);
		expect_refused (client, page, G_IO_ERROR_INVALID_DATA);
		g_object_set (client, "max-snapshot-bytes", 8u * 1024u * 1024u, NULL);
	}

	/* after all that the real page still applies, and the client matches */
	g_assert_true (lrg_mmo_destruction_replica_apply_bytes (client, wire, &sequence, &error));
	g_assert_no_error (error);
	g_assert_true (worlds_equal (world, cworld));
}

static void
test_rollback (void)
{
	g_autoptr(LrgDestructionWorld)         world = make_world (4);
	g_autoptr(LrgDestructionWorld)         cworld = make_world (4);
	g_autoptr(LrgMmoDestructionReplicator) server = lrg_mmo_destruction_replicator_new (world, ZONE);
	g_autoptr(LrgMmoDestructionReplica)    client = lrg_mmo_destruction_replica_new (cworld, ZONE);
	g_autoptr(GVariant)                    page = NULL;
	g_autoptr(GVariant)                    snaps = NULL;
	g_autoptr(GError)                      error = NULL;
	guint64                                before;
	guint64                                sequence = 0;
	gsize                                  n_updates = 0;

	/* a page with events for b0, b1, b2 (in that order: b0 is the
	 * round-robin head, the viewer stands at b1) */
	hit (world, 0, 1);
	hit (world, 0, 2);
	hit (world, 1, 3);
	hit (world, 2, 4);
	page = lrg_mmo_destruction_replicator_build_page (server, 1, 10, 0, 0, 100, 8192, NULL, NULL);
	page_counts (page, &n_updates, NULL);
	g_assert_cmpuint (n_updates, ==, 3);

	/* the last destructible of the page refuses its event: the two
	 * before it, already changed, are put back */
	before = lrg_sim_stateful_checksum (LRG_SIM_STATEFUL (cworld));
	box_of (cworld, "b2")->fail_next = TRUE;
	g_assert_false (lrg_mmo_destruction_replica_apply_page (client, page, &sequence, &error));
	g_assert_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_FAILED);
	g_assert_nonnull (strstr (error->message, "b2"));
	g_clear_error (&error);
	g_assert_cmpuint (lrg_sim_stateful_checksum (LRG_SIM_STATEFUL (cworld)), ==, before);
	g_assert_cmpuint (box_of (cworld, "b0")->hits, ==, 0);
	g_assert_cmpuint (lrg_mmo_destruction_replica_get_revision (client, "b0"), ==, 0);
	g_assert_cmpuint (lrg_mmo_destruction_replica_get_last_sequence (client), ==, 0);

	/* the same page again, now that b2 behaves: applied */
	g_assert_true (lrg_mmo_destruction_replica_apply_page (client, page, &sequence, &error));
	g_assert_no_error (error);
	g_assert_true (lrg_mmo_destruction_replicator_acknowledge (server, 1, sequence, NULL));
	g_assert_true (worlds_equal (world, cworld));

	/* the same with snapshots: the second load fails, the first is undone */
	lrg_mmo_destruction_replicator_mark_changed (server, "b0");
	lrg_mmo_destruction_replicator_mark_changed (server, "b1");
	box_of (world, "b0")->health = 500.0;
	box_of (world, "b1")->health = 400.0;
	snaps = lrg_mmo_destruction_replicator_build_page (server, 1, 10, 0, 0, 100, 8192, NULL, NULL);
	before = lrg_sim_stateful_checksum (LRG_SIM_STATEFUL (cworld));
	box_of (cworld, "b1")->fail_load = TRUE;
	g_assert_false (lrg_mmo_destruction_replica_apply_page (client, snaps, &sequence, &error));
	g_assert_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_CORRUPT);
	g_clear_error (&error);
	box_of (cworld, "b1")->fail_load = FALSE;
	g_assert_cmpuint (lrg_sim_stateful_checksum (LRG_SIM_STATEFUL (cworld)), ==, before);
	g_assert_true (lrg_mmo_destruction_replica_apply_page (client, snaps, &sequence, &error));
	g_assert_no_error (error);
	g_assert_true (worlds_equal (world, cworld));
}

/* ==========================================================================
 * A real destructible: LrgDeformableMesh
 * ========================================================================== */

static LrgDestructionWorld *
make_car_world (void)
{
	LrgDestructionWorld *world = lrg_destruction_world_new ();
	const gfloat         half[3] = { 2.0f, 0.6f, 1.0f };
	guint                i;

	for (i = 0; i < 2; i++)
	{
		g_autofree gchar                 *id = g_strdup_printf ("car%u", i);
		g_autoptr(LrgDestructionMaterial) metal = lrg_destruction_material_new_preset ("metal", NULL);
		g_autoptr(LrgDeformableMesh)      car = lrg_deformable_mesh_new (id, metal);
		gfloat                            m[16];

		g_assert_true (lrg_deformable_mesh_set_box (car, half, 6, NULL));
		lrg_math3d_identity (m);
		m[12] = (gfloat) (i * 20.0);
		m[13] = 0.6f;
		lrg_deformable_mesh_set_transform (car, m);
		g_assert_true (lrg_destruction_world_add (world, LRG_DESTRUCTIBLE (car), NULL));
	}
	return world;
}

static void
test_deformable_mesh (void)
{
	g_autoptr(LrgDestructionWorld)         world = make_car_world ();
	g_autoptr(LrgDestructionWorld)         near_world = make_car_world ();
	g_autoptr(LrgDestructionWorld)         late_world = make_car_world ();
	g_autoptr(LrgMmoDestructionReplicator) server = lrg_mmo_destruction_replicator_new (world, ZONE);
	g_autoptr(LrgMmoDestructionReplica)    near_client = lrg_mmo_destruction_replica_new (near_world, ZONE);
	g_autoptr(LrgMmoDestructionReplica)    late_client = lrg_mmo_destruction_replica_new (late_world, ZONE);
	const gdouble                          down[3] = { 0.0, -1.0, 0.0 };
	guint64                                events = 0;
	guint64                                snapshots = 0;
	PumpStats                              stats;
	guint                                  changed = 0;
	guint                                  i;

	g_object_set (server, "max-events-per-destructible", 4u, NULL);
	/* blows on the roof of car0, followed as they happen by the near client */
	for (i = 0; i < 10; i++)
	{
		const gdouble             p[3] = { -1.5 + 0.3 * i, 1.2, 0.2 };
		g_autoptr(LrgDamageEvent) event = lrg_damage_event_new_impact (p, down, 4000.0, 12.0, 0.8);
		g_autoptr(GError)         error = NULL;

		event->seed = 900 + i;
		changed += lrg_destruction_world_apply_damage (world, event, &error);
		g_assert_no_error (error);
		lrg_destruction_world_step (world, 1.0 / 60.0);
		lrg_mmo_destruction_replicator_refresh (server);
		pump (server, near_client, 1, 0.0, 50.0, 4096, &stats);
		g_assert_true (checksum_of (world, "car0") == checksum_of (near_world, "car0"));
	}
	g_assert_cmpuint (changed, >, 0);
	g_assert_cmpfloat (lrg_deformable_mesh_get_max_displacement (
		LRG_DEFORMABLE_MESH (lrg_destruction_world_lookup (near_world, "car0"))), >, 0.0);
	lrg_mmo_destruction_replica_get_counters (near_client, NULL, &events, &snapshots, NULL);
	g_assert_cmpuint (events, ==, changed);
	g_assert_cmpuint (snapshots, ==, 0);

	/* the late client gets the dented car as one snapshot */
	pump (server, late_client, 2, 0.0, 50.0, 65536, &stats);
	lrg_mmo_destruction_replica_get_counters (late_client, NULL, &events, &snapshots, NULL);
	g_assert_cmpuint (events, ==, 0);
	g_assert_cmpuint (snapshots, ==, 1);
	g_assert_true (worlds_equal (world, near_world));
	g_assert_true (worlds_equal (world, late_world));
}

/* ==========================================================================
 * Voxels: LrgVoxelDestructible keeps its voxels in an LrgVoxelWorld, so a
 * snapshot must carry the edited chunks too
 * ========================================================================== */

/* one side's voxel level: a bedrock floor, a stone wall and a tower */
typedef struct
{
	LrgVoxelWorld        *voxels;
	LrgDynamicsWorld     *dynamics;
	LrgDestructionWorld  *world;
	LrgVoxelDestructible *vd;
} VoxelSide;

#define VOXEL_ID "ground"
/* the box every voxel comparison walks */
#define VOXEL_LO (-14)
#define VOXEL_HI (14)
#define VOXEL_TOP (14)

static void
voxel_side_init (VoxelSide *side)
{
	LrgVoxelBlockRegistry *registry;
	guint16                stone;
	guint16                bedrock;
	gint                   x;
	gint                   y;
	gint                   z;

	memset (side, 0, sizeof (*side));
	side->voxels = lrg_voxel_world_new ();
	registry = lrg_voxel_world_get_registry (side->voxels);
	stone = lrg_voxel_block_registry_add (registry, "stone", NULL);
	bedrock = lrg_voxel_block_registry_add (registry, "bedrock", NULL);
	for (x = -12; x <= 12; x++)
		for (z = -12; z <= 12; z++)
			lrg_voxel_world_set_voxel (side->voxels, x, 0, z, bedrock);
	/* a wall along X, two thick, and a tower beside it */
	for (x = -8; x <= 8; x++)
		for (y = 1; y <= 6; y++)
			for (z = 0; z <= 1; z++)
				lrg_voxel_world_set_voxel (side->voxels, x, y, z, stone);
	for (x = 4; x <= 6; x++)
		for (y = 1; y <= 10; y++)
			for (z = 5; z <= 7; z++)
				lrg_voxel_world_set_voxel (side->voxels, x, y, z, stone);
	/* the level as loaded is the baseline: only later edits are
	 * "modified" chunks */
	{
		g_autoptr(GArray) coords = lrg_voxel_world_get_modified_chunks (side->voxels);
		guint             i;

		for (i = 0; i + 2 < coords->len; i += 3)
			lrg_voxel_world_set_chunk_modified (side->voxels, g_array_index (coords, gint, i),
			                                    g_array_index (coords, gint, i + 1),
			                                    g_array_index (coords, gint, i + 2), FALSE);
		lrg_voxel_world_forget_history (side->voxels);
	}
	side->dynamics = lrg_dynamics_world_new ();
	side->world = lrg_destruction_world_new ();
	lrg_destruction_world_set_dynamics (side->world, side->dynamics);
	side->vd = lrg_voxel_destructible_new (VOXEL_ID, side->voxels, NULL);
	lrg_voxel_destructible_set_block_indestructible (side->vd, bedrock, TRUE);
	g_assert_true (lrg_destruction_world_add (side->world, LRG_DESTRUCTIBLE (side->vd), NULL));
}

static void
voxel_side_clear (VoxelSide *side)
{
	g_clear_object (&side->vd);
	g_clear_object (&side->world);
	g_clear_object (&side->dynamics);
	g_clear_object (&side->voxels);
}

static void
voxel_side_step (VoxelSide *side,
                 guint      n)
{
	guint i;

	for (i = 0; i < n; i++)
	{
		lrg_dynamics_world_step (side->dynamics, 1.0f / 60.0f, NULL, NULL);
		lrg_destruction_world_step (side->world, 1.0 / 60.0);
	}
}

/* voxel_differences:
 * How many voxels (ids or densities) of the compared box differ. */
static guint
voxel_differences (LrgVoxelWorld *a,
                   LrgVoxelWorld *b)
{
	guint differences = 0;
	gint  x;
	gint  y;
	gint  z;

	for (x = VOXEL_LO; x <= VOXEL_HI; x++)
		for (y = 0; y <= VOXEL_TOP; y++)
			for (z = VOXEL_LO; z <= VOXEL_HI; z++)
				if (lrg_voxel_world_get_voxel (a, x, y, z) != lrg_voxel_world_get_voxel (b, x, y, z) ||
				    lrg_voxel_world_get_density (a, x, y, z) != lrg_voxel_world_get_density (b, x, y, z))
					differences++;
	return differences;
}

static guint
voxel_count (LrgVoxelWorld *world)
{
	guint count = 0;
	gint  x;
	gint  y;
	gint  z;

	for (x = VOXEL_LO; x <= VOXEL_HI; x++)
		for (y = 0; y <= VOXEL_TOP; y++)
			for (z = VOXEL_LO; z <= VOXEL_HI; z++)
				if (lrg_voxel_world_get_voxel (world, x, y, z) != 0)
					count++;
	return count;
}

static void
voxel_blast (VoxelSide *side,
             gdouble    x,
             gdouble    y,
             gdouble    z,
             guint64    seed)
{
	const gdouble             p[3] = { x, y, z };
	g_autoptr(LrgDamageEvent) event = lrg_damage_event_new_explosion (p, 3.0, 4.0e7);
	g_autoptr(GError)         error = NULL;

	event->seed = seed;
	lrg_destruction_world_apply_damage (side->world, event, &error);
	g_assert_no_error (error);
}

/* A viewer that joins after the holes were blown gets them: one snapshot
 * and its voxel world equals the server's, voxel by voxel and by
 * checksum. (Before 0.18.0 the snapshot was the destructible's own state
 * only and the late joiner's wall stayed whole.) */
static void
test_voxel_late_joiner (void)
{
	VoxelSide                              server_side;
	VoxelSide                              late_side;
	g_autoptr(LrgMmoDestructionReplicator) server = NULL;
	g_autoptr(LrgMmoDestructionReplica)    late = NULL;
	guint64                                snapshots = 0;
	guint64                                events = 0;
	guint                                  intact;
	PumpStats                              stats;
	guint                                  i;

	voxel_side_init (&server_side);
	voxel_side_init (&late_side);
	g_object_set (late_side.world, "contact-damage", FALSE, NULL);
	intact = voxel_count (server_side.voxels);
	g_assert_cmpuint (voxel_differences (server_side.voxels, late_side.voxels), ==, 0);
	server = lrg_mmo_destruction_replicator_new (server_side.world, ZONE);
	/* nothing retained: whoever comes later needs the snapshot */
	g_object_set (server, "max-events-per-destructible", 0u, NULL);

	/* holes in the wall and the tower's foot; the server lives on */
	voxel_blast (&server_side, -4.0, 3.5, 0.5, 11);
	voxel_side_step (&server_side, 4);
	voxel_blast (&server_side, 5.5, 1.5, 6.5, 12);
	for (i = 0; i < 30; i++)
	{
		voxel_side_step (&server_side, 1);
		lrg_mmo_destruction_replicator_refresh (server);
	}
	g_assert_cmpuint (voxel_count (server_side.voxels), <, intact);
	g_assert_cmpuint (voxel_differences (server_side.voxels, late_side.voxels), >, 0);
	/* the tower is in flight: a piece the snapshot has to carry too */
	g_assert_cmpuint (lrg_voxel_destructible_get_body_count (server_side.vd), >, 0);

	late = lrg_mmo_destruction_replica_new (late_side.world, ZONE);
	pump (server, late, 7, 0.0, 100.0, 1 << 20, &stats);
	lrg_mmo_destruction_replica_get_counters (late, NULL, &events, &snapshots, NULL);
	g_assert_cmpuint (events, ==, 0);
	g_assert_cmpuint (snapshots, ==, 1);

	/* the destructible's own state, and the voxels it stands for */
	g_assert_cmpuint (checksum_of (server_side.world, VOXEL_ID), ==, checksum_of (late_side.world, VOXEL_ID));
	g_assert_cmpuint (voxel_differences (server_side.voxels, late_side.voxels), ==, 0);
	g_assert_cmpuint (lrg_voxel_world_checksum (server_side.voxels), ==, lrg_voxel_world_checksum (late_side.voxels));
	g_assert_cmpuint (lrg_voxel_destructible_get_body_count (server_side.vd), ==,
	                  lrg_voxel_destructible_get_body_count (late_side.vd));

	/* and both go on alike: pieces fall, settle back as voxels */
	for (i = 0; i < 240; i++)
	{
		voxel_side_step (&server_side, 1);
		voxel_side_step (&late_side, 1);
		g_assert_cmpuint (checksum_of (server_side.world, VOXEL_ID), ==, checksum_of (late_side.world, VOXEL_ID));
		g_assert_cmpuint (lrg_voxel_world_checksum (server_side.voxels), ==,
		                  lrg_voxel_world_checksum (late_side.voxels));
	}
	g_assert_cmpuint (voxel_differences (server_side.voxels, late_side.voxels), ==, 0);

	g_clear_object (&late);
	g_clear_object (&server);
	voxel_side_clear (&late_side);
	voxel_side_clear (&server_side);
}

/* The voxel snapshot is bounded like every other: one larger than
 * max-snapshot-bytes is never sent (the viewer keeps its wall), and is
 * sent once the limit allows it; the replica's own limit refuses a page
 * that carries more. */
static void
test_voxel_snapshot_limit (void)
{
	VoxelSide                              server_side;
	VoxelSide                              late_side;
	g_autoptr(LrgMmoDestructionReplicator) server = NULL;
	g_autoptr(LrgMmoDestructionReplica)    late = NULL;
	g_autoptr(GBytes)                      snapshot = NULL;
	g_autoptr(GVariant)                    page = NULL;
	g_autoptr(GError)                      error = NULL;
	guint64                                snapshots = 0;
	guint64                                rejected = 0;
	guint64                                sequence = 0;
	PumpStats                              stats;
	gsize                                  size;

	voxel_side_init (&server_side);
	voxel_side_init (&late_side);
	server = lrg_mmo_destruction_replicator_new (server_side.world, ZONE);
	g_object_set (server, "max-events-per-destructible", 0u, NULL);
	voxel_blast (&server_side, -4.0, 3.5, 0.5, 11);
	voxel_side_step (&server_side, 30);
	lrg_mmo_destruction_replicator_refresh (server);
	snapshot = lrg_destructible_save_snapshot (LRG_DESTRUCTIBLE (server_side.vd));
	size = g_bytes_get_size (snapshot);
	/* it carries the chunks the blast edited besides the destructible's
	 * own state (0.18.1: those chunks only, as runs, a few hundred bytes
	 * here; 0.18.0 sent every modified chunk of the world in its storage
	 * form and this was over 512 bytes) */
	g_assert_cmpuint (lrg_voxel_destructible_get_edited_chunk_count (server_side.vd), >, 0);
	g_assert_cmpuint (size, >, 28 + 13 * lrg_voxel_destructible_get_edited_chunk_count (server_side.vd));

	/* one byte too small: not sent, the late joiner's wall stays whole */
	g_object_set (server, "max-snapshot-bytes", (guint) size - 1, NULL);
	late = lrg_mmo_destruction_replica_new (late_side.world, ZONE);
	pump (server, late, 5, 0.0, 100.0, 1 << 20, &stats);
	lrg_mmo_destruction_replica_get_counters (late, NULL, NULL, &snapshots, NULL);
	g_assert_cmpuint (snapshots, ==, 0);
	g_assert_cmpuint (voxel_differences (server_side.voxels, late_side.voxels), >, 0);

	/* the replica's own limit: the page that carries it is refused whole
	 * and the voxels are untouched */
	g_object_set (server, "max-snapshot-bytes", (guint) size, NULL);
	g_object_set (late, "max-snapshot-bytes", (guint) size - 1, NULL);
	page = lrg_mmo_destruction_replicator_build_page (server, 5, 0.0, 0.0, 0.0, 100.0, 1 << 20, NULL, &error);
	g_assert_no_error (error);
	g_assert_false (lrg_mmo_destruction_replica_apply_page (late, page, &sequence, &error));
	g_assert_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA);
	g_clear_error (&error);
	lrg_mmo_destruction_replica_get_counters (late, NULL, NULL, &snapshots, &rejected);
	g_assert_cmpuint (snapshots, ==, 0);
	g_assert_cmpuint (rejected, ==, 1);
	g_assert_cmpuint (voxel_differences (server_side.voxels, late_side.voxels), >, 0);

	/* both limits at its size: it arrives */
	g_object_set (late, "max-snapshot-bytes", (guint) size, NULL);
	pump (server, late, 5, 0.0, 100.0, 1 << 20, &stats);
	lrg_mmo_destruction_replica_get_counters (late, NULL, NULL, &snapshots, NULL);
	g_assert_cmpuint (snapshots, ==, 1);
	g_assert_cmpuint (voxel_differences (server_side.voxels, late_side.voxels), ==, 0);
	g_assert_cmpuint (lrg_voxel_world_checksum (server_side.voxels), ==, lrg_voxel_world_checksum (late_side.voxels));

	g_clear_object (&late);
	g_clear_object (&server);
	voxel_side_clear (&late_side);
	voxel_side_clear (&server_side);
}

/* ==========================================================================
 * Fractured meshes: the pieces' debris records travel with the snapshot
 * ========================================================================== */

#define MESH_THINGS (2)
static const gchar *const mesh_ids[MESH_THINGS] = { "pillar", "tower" };

/* one side's level: a brick pillar and a stone tower on a ground plane */
typedef struct
{
	LrgDynamicsWorld    *dynamics;
	LrgDestructionWorld *world;
	LrgDestructibleMesh *things[MESH_THINGS];
} MeshSide;

static void
mesh_add_box (LrgDestructibleMesh    *mesh,
              LrgDestructionMaterial *material,
              gfloat                  hx,
              gfloat                  hy,
              gfloat                  hz,
              gfloat                  x,
              gfloat                  y,
              guint                   chunks,
              guint                   seed)
{
	g_autoptr(LrgFracture) fracture = lrg_fracture_new ();
	g_autoptr(GError)      error = NULL;
	const gfloat           half[3] = { hx, hy, hz };
	gfloat                 m[16];

	g_assert_true (lrg_fracture_set_box (fracture, half, &error));
	g_object_set (fracture, "pattern", LRG_FRACTURE_PATTERN_VORONOI, "chunk-count", chunks, "seed", seed,
	              "seed-mode", LRG_FRACTURE_SEED_GRID, "grid-jitter", 0.35f, NULL);
	g_assert_true (lrg_fracture_build (fracture, &error));
	g_assert_no_error (error);
	lrg_math3d_identity (m);
	m[12] = x;
	m[13] = y;
	g_assert_cmpuint (lrg_destructible_mesh_add_part (mesh, fracture, material, m, &error), !=, LRG_STRESS_SOLVER_NONE);
	g_assert_no_error (error);
}

/* mesh_side_init:
 * @lifetime: seconds a loose piece lives before it fades (the debris
 * manager then removes it over one more second). */
static void
mesh_side_init (MeshSide *side,
                gdouble   lifetime)
{
	g_autoptr(LrgDestructionMaterial) brick = lrg_destruction_material_new_preset ("brick", NULL);
	g_autoptr(LrgDestructionMaterial) stone = lrg_destruction_material_new_preset ("stone", NULL);
	const gfloat                      up[3] = { 0.0f, 1.0f, 0.0f };
	const gfloat                      gravity[3] = { 0.0f, -9.81f, 0.0f };
	guint                             plane = 0;
	guint                             i;

	memset (side, 0, sizeof (*side));
	g_object_set (brick, "debris-lifetime", lifetime, NULL);
	g_object_set (stone, "debris-lifetime", lifetime, NULL);
	side->dynamics = lrg_dynamics_world_new ();
	lrg_dynamics_world_set_gravity (side->dynamics, gravity, NULL);
	/* rough ground: the rubble comes to rest within a second or two */
	g_assert_true (lrg_dynamics_world_set_material (side->dynamics, 0.0f, 0.9f, NULL));
	lrg_dynamics_world_add_plane (side->dynamics, up, 0.0f, &plane, NULL);
	side->world = lrg_destruction_world_new ();
	lrg_destruction_world_set_dynamics (side->world, side->dynamics);
	/* neither side originates damage after the shells: what is compared
	 * is the simulation that follows a snapshot, not new events */
	g_object_set (side->world, "contact-damage", FALSE, NULL);

	side->things[0] = lrg_destructible_mesh_new (mesh_ids[0]);
	mesh_add_box (side->things[0], brick, 0.5f, 2.0f, 0.5f, 0.0f, 2.0f, 12, 41);
	g_object_set (side->things[0], "strength-scale", 0.2, NULL);
	side->things[1] = lrg_destructible_mesh_new (mesh_ids[1]);
	mesh_add_box (side->things[1], stone, 0.6f, 3.0f, 0.6f, 8.0f, 3.0f, 16, 42);
	g_object_set (side->things[1], "strength-scale", 0.1, NULL);
	for (i = 0; i < MESH_THINGS; i++)
	{
		g_autoptr(GError) error = NULL;

		g_assert_true (lrg_destruction_world_add (side->world, LRG_DESTRUCTIBLE (side->things[i]), &error));
		g_assert_no_error (error);
	}
}

static void
mesh_side_clear (MeshSide *side)
{
	guint i;

	g_clear_object (&side->world);
	for (i = 0; i < MESH_THINGS; i++)
		g_clear_object (&side->things[i]);
	g_clear_object (&side->dynamics);
}

static void
mesh_side_step (MeshSide *side)
{
	lrg_dynamics_world_step (side->dynamics, 1.0f / 60.0f, NULL, NULL);
	lrg_destruction_world_step (side->world, 1.0 / 60.0);
}

static void
mesh_blast (MeshSide *side,
            gdouble   x,
            gdouble   y,
            gdouble   radius,
            gdouble   energy,
            guint64   seed)
{
	const gdouble             p[3] = { x, y, 0.3 };
	g_autoptr(LrgDamageEvent) event = lrg_damage_event_new_explosion (p, radius, energy);
	g_autoptr(GError)         error = NULL;

	event->seed = seed;
	lrg_destruction_world_apply_damage (side->world, event, &error);
	g_assert_no_error (error);
}

/* mesh_owner_records:
 * The debris manager's records of one mesh's pieces. */
static GBytes *
mesh_owner_records (MeshSide *side,
                    guint     i)
{
	return lrg_debris_manager_save_owner (lrg_destruction_world_get_debris_manager (side->world), mesh_ids[i]);
}

/* mesh_settled:
 * How many of a side's debris pieces were frozen after resting. */
static guint
mesh_settled (MeshSide *side)
{
	LrgDebrisManager  *debris = lrg_destruction_world_get_debris_manager (side->world);
	g_autoptr(GArray)  ids = lrg_debris_manager_get_piece_ids (debris);
	guint              n = 0;
	guint              i;

	for (i = 0; i < ids->len; i++)
		if (lrg_debris_manager_is_piece_settled (debris, g_array_index (ids, guint, i)))
			n++;
	return n;
}

/* mesh_all_asleep:
 * Whether every debris piece's body sleeps (or is frozen): nothing of
 * this side moves any more. */
static gboolean
mesh_all_asleep (MeshSide *side)
{
	LrgDebrisManager  *debris = lrg_destruction_world_get_debris_manager (side->world);
	g_autoptr(GArray)  ids = lrg_debris_manager_get_piece_ids (debris);
	guint              i;

	for (i = 0; i < ids->len; i++)
	{
		guint    body = lrg_debris_manager_get_piece_body (debris, g_array_index (ids, guint, i));
		gboolean sleeping = FALSE;

		if (!lrg_dynamics_world_get_sleeping (side->dynamics, body, &sleeping, NULL) || !sleeping)
			return FALSE;
	}
	return TRUE;
}

/* mesh_sides_equal:
 * Both meshes' state checksums and both owners' debris records. */
static gboolean
mesh_sides_equal (MeshSide *a,
                  MeshSide *b)
{
	guint k;

	for (k = 0; k < MESH_THINGS; k++)
	{
		g_autoptr(GBytes) theirs = mesh_owner_records (a, k);
		g_autoptr(GBytes) ours = mesh_owner_records (b, k);

		if (checksum_of (a->world, mesh_ids[k]) != checksum_of (b->world, mesh_ids[k]) ||
		    !g_bytes_equal (theirs, ours))
			return FALSE;
	}
	return TRUE;
}

/* The property that was missing before 0.18.0, and the one that was
 * still missing in it. A fractured mesh's snapshot carries its pieces'
 * debris records (age, sleep time, settled, lifetime; 0.18.0) and the
 * dynamics world's contact state of its bodies (the persistent manifolds
 * and their warm-start impulses, which body of a pair is A, the solve
 * order, sleep groups; 0.18.1), so:
 *
 * 1. a late joiner that loads the snapshots while rubble is in the air
 *    and landing holds the server's state on that very tick: the
 *    destructibles' checksums and the debris records beside them;
 * 2. from that tick on it needs NO further page. It stays equal step for
 *    step while the rubble is still moving in contact (0.18.0 parted
 *    here in the low bits, and the server sent a page every step until
 *    the pile slept), while it comes to rest, while the pieces are
 *    frozen by the debris manager, fade and are removed;
 * 3. the same holds for a viewer that joins later, mid-motion, and for
 *    one that joins at rest; a page that does arrive changes nothing. */
static void
test_mesh_late_joiner (void)
{
	MeshSide                               server_side;
	MeshSide                               late_side;
	MeshSide                               mid_side;
	MeshSide                               later_side;
	g_autoptr(LrgMmoDestructionReplicator) server = NULL;
	g_autoptr(LrgMmoDestructionReplica)    late = NULL;
	g_autoptr(LrgMmoDestructionReplica)    mid = NULL;
	g_autoptr(LrgMmoDestructionReplica)    later = NULL;
	LrgDebrisManager                      *server_debris;
	LrgDebrisManager                      *late_debris;
	guint64                                snapshots = 0;
	guint64                                events = 0;
	PumpStats                              stats;
	guint                                  pieces_at_join;
	guint                                  pieces_at_rest;
	guint                                  steps_moving = 0;
	guint                                  steps_with_debris = 0;
	guint                                  most_settled = 0;
	guint                                  i;

	/* pieces live 8 s and fade for 1 s (the manager's default); a piece
	 * is frozen after 2 s asleep */
	mesh_side_init (&server_side, 8.0);
	mesh_side_init (&late_side, 8.0);
	mesh_side_init (&mid_side, 8.0);
	mesh_side_init (&later_side, 8.0);
	server_debris = lrg_destruction_world_get_debris_manager (server_side.world);
	late_debris = lrg_destruction_world_get_debris_manager (late_side.world);
	server = lrg_mmo_destruction_replicator_new (server_side.world, ZONE);
	g_object_set (server, "max-events-per-destructible", 0u, NULL);

	/* the tower loses its foot, topples and breaks up on the ground;
	 * then the pillar's foot goes. Two thirds of a second later rubble
	 * of both is in the air and on the ground */
	mesh_blast (&server_side, 8.0, 1.0, 1.8, 5.0e5, 71);
	for (i = 0; i < 50; i++)
		mesh_side_step (&server_side);
	mesh_blast (&server_side, 0.0, 0.8, 1.5, 2.0e5, 72);
	for (i = 0; i < 40; i++)
	{
		mesh_side_step (&server_side);
		lrg_mmo_destruction_replicator_refresh (server);
	}
	pieces_at_join = lrg_debris_manager_get_piece_count (server_debris);
	g_assert_cmpuint (pieces_at_join, >=, 8);
	g_assert_false (mesh_all_asleep (&server_side));
	/* the rubble is in contact, not only in flight: the server's dynamics
	 * world holds manifolds, which is what 0.18.0 did not carry */
	g_assert_cmpuint (lrg_dynamics_world_get_manifold_count (server_side.dynamics), >=, 4);
	/* pieces of different ages are in play (the tower's fell first) */
	{
		g_autoptr(GArray) ids = lrg_debris_manager_get_piece_ids (server_debris);
		gdouble           youngest = G_MAXDOUBLE;
		gdouble           oldest = 0.0;

		for (i = 0; i < ids->len; i++)
		{
			gdouble age = lrg_debris_manager_get_piece_age (server_debris, g_array_index (ids, guint, i));

			youngest = MIN (youngest, age);
			oldest = MAX (oldest, age);
		}
		g_assert_cmpfloat (youngest, >, 0.0);
		g_assert_cmpfloat (oldest - youngest, >, 0.2);
	}

	/* --- 1. the late joiner: two snapshots, and it holds the server's
	 *        state on this tick, debris records included --- */
	late = lrg_mmo_destruction_replica_new (late_side.world, ZONE);
	pump (server, late, 9, 0.0, 100.0, 1 << 20, &stats);
	lrg_mmo_destruction_replica_get_counters (late, NULL, &events, &snapshots, NULL);
	g_assert_cmpuint (events, ==, 0);
	g_assert_cmpuint (snapshots, ==, MESH_THINGS);
	g_assert_cmpuint (lrg_debris_manager_get_piece_count (late_debris), ==, pieces_at_join);
	g_assert_true (mesh_sides_equal (&server_side, &late_side));
	/* every rebuilt piece has a live body in the client's dynamics world */
	{
		g_autoptr(GArray) ids = lrg_debris_manager_get_piece_ids (late_debris);

		for (i = 0; i < ids->len; i++)
		{
			guint    body = lrg_debris_manager_get_piece_body (late_debris, g_array_index (ids, guint, i));
			gboolean active = FALSE;

			g_assert_cmpuint (body, !=, G_MAXUINT);
			g_assert_true (lrg_dynamics_world_body_is_active (late_side.dynamics, body, &active, NULL));
			g_assert_true (active);
		}
	}
	/* and its dynamics world holds the server's contacts */
	g_assert_cmpuint (lrg_dynamics_world_get_manifold_count (late_side.dynamics), ==,
	                  lrg_dynamics_world_get_manifold_count (server_side.dynamics));

	/* --- 2. while the rubble moves: both simulate, NO page goes to the
	 *        client, and it is the server's copy after every step. A
	 *        second viewer joins 25 steps in, mid-motion, and is as
	 *        exact from its own join on --- */
	for (i = 0; i < 900 && !mesh_all_asleep (&server_side); i++)
	{
		if (i == 25)
		{
			guint64 mid_snapshots = 0;

			g_assert_false (mesh_all_asleep (&server_side));
			mid = lrg_mmo_destruction_replica_new (mid_side.world, ZONE);
			pump (server, mid, 11, 0.0, 100.0, 1 << 20, &stats);
			lrg_mmo_destruction_replica_get_counters (mid, NULL, NULL, &mid_snapshots, NULL);
			g_assert_cmpuint (mid_snapshots, ==, MESH_THINGS);
			g_assert_true (mesh_sides_equal (&server_side, &mid_side));
		}
		mesh_side_step (&server_side);
		lrg_mmo_destruction_replicator_refresh (server);
		mesh_side_step (&late_side);
		if (!mesh_sides_equal (&server_side, &late_side))
			g_error ("the client parted from the server %u steps after it joined, the rubble still moving", i + 1);
		if (mid != NULL)
		{
			mesh_side_step (&mid_side);
			if (!mesh_sides_equal (&server_side, &mid_side))
				g_error ("the second client parted from the server %u steps after it joined, the rubble still moving",
				         i - 24);
		}
		steps_moving++;
	}
	g_assert_true (mesh_all_asleep (&server_side));
	g_assert_true (mesh_all_asleep (&late_side));
	g_assert_nonnull (mid);
	/* the comparison did cover rubble in motion, for a good while */
	g_assert_cmpuint (steps_moving, >=, 60);
	pieces_at_rest = lrg_debris_manager_get_piece_count (server_debris);
	g_assert_cmpuint (pieces_at_rest, >=, 8);
	g_assert_cmpuint (mesh_settled (&server_side), ==, 0);
	/* the first client saw no page since it joined */
	lrg_mmo_destruction_replica_get_counters (late, NULL, &events, &snapshots, NULL);
	g_assert_cmpuint (events, ==, 0);
	g_assert_cmpuint (snapshots, ==, MESH_THINGS);

	/* the server did see its rubble move (its state changed every step):
	 * the page it now has for the client is a snapshot of a state the
	 * client already holds, and applying it changes nothing */
	pump (server, late, 9, 0.0, 100.0, 1 << 20, &stats);
	lrg_mmo_destruction_replica_get_counters (late, NULL, NULL, &snapshots, NULL);
	g_assert_cmpuint (snapshots, >, MESH_THINGS);
	g_assert_true (mesh_sides_equal (&server_side, &late_side));

	/* --- 3. at rest: ten seconds of the worlds on their own, through
	 *        freezing, fading and removal --- */
	for (i = 0; i < 600; i++)
	{
		/* a third viewer joins a second into the rest, at a revision
		 * the first was already sent: it must get the rubble's ages as
		 * they are now, not the bytes serialized for the first (the
		 * record is shared within a tick, never across ticks) */
		if (i == 60)
		{
			guint64 encodings_before = 0;
			guint64 encodings_after = 0;

			lrg_mmo_destruction_replicator_get_counters (server, NULL, NULL, NULL, &encodings_before, NULL);
			later = lrg_mmo_destruction_replica_new (later_side.world, ZONE);
			pump (server, later, 10, 0.0, 100.0, 1 << 20, &stats);
			lrg_mmo_destruction_replicator_get_counters (server, NULL, NULL, NULL, &encodings_after, NULL);
			g_assert_cmpuint (encodings_after - encodings_before, ==, MESH_THINGS);
			g_assert_cmpuint (lrg_mmo_destruction_replica_get_revision (later, mesh_ids[0]), ==,
			                  lrg_mmo_destruction_replica_get_revision (late, mesh_ids[0]));
			g_assert_true (mesh_sides_equal (&server_side, &later_side));
		}
		mesh_side_step (&server_side);
		mesh_side_step (&late_side);
		mesh_side_step (&mid_side);
		if (later != NULL)
		{
			mesh_side_step (&later_side);
			if (!mesh_sides_equal (&server_side, &later_side))
				g_error ("the third late joiner parted from the server %u steps after it joined", i - 59);
		}
		if (!mesh_sides_equal (&server_side, &late_side) || !mesh_sides_equal (&server_side, &mid_side))
			g_error ("a client parted from the server %u steps into the rest (%u of %u pieces left, %u frozen)",
			         i + 1, lrg_debris_manager_get_piece_count (server_debris), pieces_at_rest,
			         mesh_settled (&server_side));
		g_assert_cmpuint (lrg_debris_manager_get_piece_count (server_debris), ==,
		                  lrg_debris_manager_get_piece_count (late_debris));
		g_assert_cmpuint (mesh_settled (&server_side), ==, mesh_settled (&late_side));
		if (lrg_debris_manager_get_piece_count (server_debris) > 0)
			steps_with_debris++;
		most_settled = MAX (most_settled, mesh_settled (&server_side));
	}
	/* the comparison did cover living debris, every piece frozen, and
	 * all of them removed at the end of their lives */
	g_assert_cmpuint (steps_with_debris, >=, 240);
	g_assert_cmpuint (most_settled, ==, pieces_at_rest);
	g_assert_cmpuint (lrg_debris_manager_get_piece_count (server_debris), ==, 0);
	g_assert_true (worlds_equal (server_side.world, late_side.world));
	g_assert_true (worlds_equal (server_side.world, mid_side.world));
	g_assert_true (worlds_equal (server_side.world, later_side.world));

	g_clear_object (&later);
	g_clear_object (&mid);
	g_clear_object (&late);
	g_clear_object (&server);
	mesh_side_clear (&later_side);
	mesh_side_clear (&mid_side);
	mesh_side_clear (&late_side);
	mesh_side_clear (&server_side);
}

/* mesh_fnv1a:
 * The checksum that ends a mesh snapshot (64-bit FNV-1a). */
static guint64
mesh_fnv1a (const guint8 *data,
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

/* mesh_snapshot_as_0_18_0:
 * The snapshot 0.18.0 would have written for the state @snapshot holds:
 * magic, version 1, own state, debris records, exact poses, checksum;
 * no contacts block. Made from the fields of a snapshot of now. */
static GBytes *
mesh_snapshot_as_0_18_0 (GBytes *snapshot)
{
	g_autoptr(LrgStateBuffer) in = lrg_state_buffer_new_from_bytes (snapshot);
	g_autoptr(LrgStateBuffer) out = lrg_state_buffer_new ();
	g_autoptr(GBytes)         own = NULL;
	g_autoptr(GBytes)         records = NULL;
	const guint8             *data;
	gsize                     size = 0;
	guint32                   n_poses;
	guint                     i;

	g_assert_cmpuint (lrg_state_buffer_read_uint32 (in), ==, 0x534d524cu);   /* "LRMS" */
	g_assert_cmpuint (lrg_state_buffer_read_uint32 (in), ==, 2);
	own = lrg_state_buffer_read_data (in);
	records = lrg_state_buffer_read_data (in);
	n_poses = lrg_state_buffer_read_uint32 (in);
	g_assert_nonnull (own);
	g_assert_nonnull (records);

	lrg_state_buffer_write_uint32 (out, 0x534d524cu);
	lrg_state_buffer_write_uint32 (out, 1);
	data = g_bytes_get_data (own, &size);
	lrg_state_buffer_write_data (out, data, size);
	data = g_bytes_get_data (records, &size);
	lrg_state_buffer_write_data (out, data, size);
	lrg_state_buffer_write_uint32 (out, n_poses);
	for (i = 0; i < n_poses; i++)
	{
		guint k;

		lrg_state_buffer_write_uint32 (out, lrg_state_buffer_read_uint32 (in));
		for (k = 0; k < 7; k++)
			lrg_state_buffer_write_float (out, lrg_state_buffer_read_float (in));
	}
	g_assert_true (lrg_state_buffer_check (in, NULL));
	data = lrg_state_buffer_get_data (out, &size);
	lrg_state_buffer_write_uint64 (out, mesh_fnv1a (data, size));
	return lrg_state_buffer_to_bytes (out);
}

/* A mesh snapshot in the form 0.18.0 wrote (no contacts block) still
 * loads, and does what it did in 0.18.0: the client holds the server's
 * state on that tick, and parts from it in the low bits while the rubble
 * moves in contact. (That it parts is the reason for the contacts block;
 * that it loads is what a micro release owes.) A snapshot of now with a
 * damaged contacts block is refused whole and changes nothing. */
static void
test_mesh_snapshot_0_18_0 (void)
{
	MeshSide          server_side;
	MeshSide          old_side;
	MeshSide          new_side;
	g_autoptr(GError) error = NULL;
	guint             parted = 0;
	guint             i;
	guint             k;

	mesh_side_init (&server_side, 8.0);
	mesh_side_init (&old_side, 8.0);
	mesh_side_init (&new_side, 8.0);
	mesh_blast (&server_side, 8.0, 1.0, 1.8, 5.0e5, 71);
	for (i = 0; i < 50; i++)
		mesh_side_step (&server_side);
	mesh_blast (&server_side, 0.0, 0.8, 1.5, 2.0e5, 72);
	for (i = 0; i < 40; i++)
		mesh_side_step (&server_side);
	g_assert_false (mesh_all_asleep (&server_side));

	for (k = 0; k < MESH_THINGS; k++)
	{
		g_autoptr(GBytes)  now = lrg_destructible_save_snapshot (LRG_DESTRUCTIBLE (server_side.things[k]));
		g_autoptr(GBytes)  old = mesh_snapshot_as_0_18_0 (now);
		g_autofree guint8 *damaged = NULL;
		gsize              size = 0;
		const guint8      *data = g_bytes_get_data (now, &size);
		guint64            before = checksum_of (new_side.world, mesh_ids[k]);
		guint              pieces_before =
			lrg_debris_manager_get_piece_count (lrg_destruction_world_get_debris_manager (new_side.world));
		guint              bodies_before = lrg_dynamics_world_get_body_count (new_side.dynamics);
		gsize              cut;

		/* the old form is the new one without its contacts block */
		g_assert_cmpuint (g_bytes_get_size (old), <, size);
		g_test_message ("%s: snapshot %u bytes, %u of them the contacts block", mesh_ids[k], (guint) size,
		                (guint) (size - g_bytes_get_size (old)));

		/* the new form, damaged: a flipped bit inside the contacts block
		 * (the last bytes before the checksum), a truncated end, and a
		 * block cut out with the checksum made right again (so only the
		 * block's own checks can refuse it) */
		damaged = g_memdup2 (data, size);
		damaged[size - 12] ^= 0x10;
		{
			g_autoptr(GBytes) bad = g_bytes_new (damaged, size);

			g_assert_false (lrg_destructible_load_snapshot (LRG_DESTRUCTIBLE (new_side.things[k]), bad, &error));
			g_assert_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_CORRUPT);
			g_clear_error (&error);
		}
		for (cut = 1; cut <= 64 && cut < size; cut += 7)
		{
			g_autoptr(GBytes) bad = g_bytes_new (data, size - cut);

			g_assert_false (lrg_destructible_load_snapshot (LRG_DESTRUCTIBLE (new_side.things[k]), bad, &error));
			g_assert_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_CORRUPT);
			g_clear_error (&error);
		}
		for (cut = 4; cut <= 40; cut += 12)
		{
			g_autofree guint8 *shorter = g_memdup2 (data, size - cut);
			guint64            sum = GUINT64_TO_LE (mesh_fnv1a (shorter, size - cut - 8));
			g_autoptr(GBytes)  bad = NULL;

			memcpy (shorter + size - cut - 8, &sum, 8);
			bad = g_bytes_new (shorter, size - cut);
			g_assert_false (lrg_destructible_load_snapshot (LRG_DESTRUCTIBLE (new_side.things[k]), bad, &error));
			g_assert_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_CORRUPT);
			g_clear_error (&error);
		}
		g_assert_cmpuint (checksum_of (new_side.world, mesh_ids[k]), ==, before);
		g_assert_cmpuint (lrg_debris_manager_get_piece_count (lrg_destruction_world_get_debris_manager (new_side.world)),
		                  ==, pieces_before);
		g_assert_cmpuint (lrg_dynamics_world_get_body_count (new_side.dynamics), ==, bodies_before);

		/* both forms load */
		g_assert_true (lrg_destructible_load_snapshot (LRG_DESTRUCTIBLE (old_side.things[k]), old, &error));
		g_assert_no_error (error);
		g_assert_true (lrg_destructible_load_snapshot (LRG_DESTRUCTIBLE (new_side.things[k]), now, &error));
		g_assert_no_error (error);
	}
	/* on the tick of the snapshot both clients are the server's copy */
	g_assert_true (mesh_sides_equal (&server_side, &old_side));
	g_assert_true (mesh_sides_equal (&server_side, &new_side));
	/* the 0.18.0 form brought no contacts: that pile starts cold */
	g_assert_cmpuint (lrg_dynamics_world_get_manifold_count (old_side.dynamics), ==, 0);
	g_assert_cmpuint (lrg_dynamics_world_get_manifold_count (new_side.dynamics), ==,
	                  lrg_dynamics_world_get_manifold_count (server_side.dynamics));

	for (i = 0; i < 900 && !mesh_all_asleep (&server_side); i++)
	{
		mesh_side_step (&server_side);
		mesh_side_step (&old_side);
		mesh_side_step (&new_side);
		g_assert_true (mesh_sides_equal (&server_side, &new_side));
		if (parted == 0 && !mesh_sides_equal (&server_side, &old_side))
			parted = i + 1;
	}
	g_assert_true (mesh_all_asleep (&server_side));
	/* as in 0.18.0: without the contacts the moving rubble parts */
	g_assert_cmpuint (parted, >, 0);
	g_test_message ("a 0.18.0 snapshot parts from the server %u steps after it loaded", parted);

	mesh_side_clear (&new_side);
	mesh_side_clear (&old_side);
	mesh_side_clear (&server_side);
}

/* ==========================================================================
 * Vehicles: the loose parts travel with the snapshot (0.18.1)
 * ========================================================================== */

/* one side's road: a car on rough ground */
typedef struct
{
	LrgDynamicsWorld    *dynamics;
	LrgDestructionWorld *world;
	LrgVehicle          *vehicle;   /* borrowed from the damage model */
	LrgVehicleDamage    *damage;
} CarSide;

static void
car_side_init (CarSide *side)
{
	g_autoptr(LrgDestructionMaterial) metal = lrg_destruction_material_new_preset ("metal", NULL);
	g_autoptr(LrgVehicle)             vehicle = lrg_vehicle_new ();
	g_autoptr(GError)                 error = NULL;
	const gfloat                      up[3] = { 0.0f, 1.0f, 0.0f };
	const gfloat                      gravity[3] = { 0.0f, -9.81f, 0.0f };
	guint                             plane = 0;

	memset (side, 0, sizeof (*side));
	/* loose parts live 8 s and fade for 1 s */
	g_object_set (metal, "debris-lifetime", 8.0, NULL);
	side->dynamics = lrg_dynamics_world_new ();
	lrg_dynamics_world_set_gravity (side->dynamics, gravity, NULL);
	g_assert_true (lrg_dynamics_world_set_material (side->dynamics, 0.0f, 0.9f, NULL));
	lrg_dynamics_world_add_plane (side->dynamics, up, 0.0f, &plane, NULL);
	side->world = lrg_destruction_world_new ();
	lrg_destruction_world_set_dynamics (side->world, side->dynamics);
	g_object_set (side->world, "contact-damage", FALSE, NULL);

	lrg_vehicle_setup_standard_wheels (vehicle, 2.5f, 1.6f, 0.35f);
	side->damage = lrg_vehicle_damage_new_box_body ("car", vehicle, metal, NULL, 10, &error);
	g_assert_no_error (error);
	g_assert_nonnull (side->damage);
	side->vehicle = vehicle;
	lrg_vehicle_set_position (side->vehicle, 0.0f, 0.35f, 0.0f);
	lrg_vehicle_damage_sync_pose (side->damage);
	g_assert_true (lrg_destruction_world_add (side->world, LRG_DESTRUCTIBLE (side->damage), &error));
	g_assert_no_error (error);
}

static void
car_side_clear (CarSide *side)
{
	lrg_destruction_world_remove (side->world, LRG_DESTRUCTIBLE (side->damage));
	g_clear_object (&side->damage);
	g_clear_object (&side->world);
	g_clear_object (&side->dynamics);
}

static void
car_side_step (CarSide *side)
{
	lrg_vehicle_damage_sync_pose (side->damage);
	lrg_dynamics_world_step (side->dynamics, 1.0f / 60.0f, NULL, NULL);
	lrg_destruction_world_step (side->world, 1.0 / 60.0);
}

/* car_sides_equal:
 * The car's state checksum (health, flags, dents, every loose part's
 * pose, velocity and rest), its parts' debris records, and each loose
 * part where the other side has it: the same transform, bit for bit. */
static gboolean
car_sides_equal (CarSide *a,
                 CarSide *b)
{
	g_autoptr(GBytes) theirs =
		lrg_debris_manager_save_owner (lrg_destruction_world_get_debris_manager (a->world), "car");
	g_autoptr(GBytes) ours = lrg_debris_manager_save_owner (lrg_destruction_world_get_debris_manager (b->world), "car");
	guint             i;

	if (checksum_of (a->world, "car") != checksum_of (b->world, "car") || !g_bytes_equal (theirs, ours))
		return FALSE;
	for (i = 0; i < lrg_vehicle_damage_get_n_parts (a->damage); i++)
	{
		gfloat ma[16];
		gfloat mb[16];
		gfloat ha[3];
		gfloat hb[3];

		if (lrg_vehicle_damage_is_part_detached (a->damage, i) != lrg_vehicle_damage_is_part_detached (b->damage, i))
			return FALSE;
		g_assert_true (lrg_vehicle_damage_get_part_transform (a->damage, i, ma, ha));
		g_assert_true (lrg_vehicle_damage_get_part_transform (b->damage, i, mb, hb));
		if (memcmp (ma, mb, sizeof (ma)) != 0)
			return FALSE;
	}
	return TRUE;
}

/* A crashed car, replicated. Before 0.18.1 a vehicle's snapshot was its
 * state alone: the late joiner's loose parts started a new debris life
 * and were solved from a cold contact cache. Now the viewer that joins
 * while the parts are tumbling on the road sees every detached part where
 * the server has it, and stays the server's copy after every step with
 * no further page, until the parts are frozen, fade and are removed. */
static void
test_vehicle_late_joiner (void)
{
	CarSide                                server_side;
	CarSide                                late_side;
	g_autoptr(LrgMmoDestructionReplicator) server = NULL;
	g_autoptr(LrgMmoDestructionReplica)    late = NULL;
	LrgDebrisManager                      *server_debris;
	LrgDebrisManager                      *late_debris;
	const gdouble                          front[3] = { 0.0, 0.9, 2.3 };
	const gdouble                          inward[3] = { 0.0, 0.0, -1.0 };
	const gdouble                          beside[3] = { -1.8, 0.8, -0.3 };
	guint64                                snapshots = 0;
	guint64                                events = 0;
	PumpStats                              stats;
	guint                                  loose_at_join = 0;
	guint                                  awake_at_join = 0;
	guint                                  steps_with_parts = 0;
	guint                                  most_settled = 0;
	guint                                  i;

	car_side_init (&server_side);
	car_side_init (&late_side);
	server_debris = lrg_destruction_world_get_debris_manager (server_side.world);
	late_debris = lrg_destruction_world_get_debris_manager (late_side.world);
	server = lrg_mmo_destruction_replicator_new (server_side.world, ZONE);
	g_object_set (server, "max-events-per-destructible", 0u, NULL);

	/* two head-on crashes, then a blast beside the car: bumper, doors
	 * and more leave it. Half a second later they are on the road, moving */
	for (i = 0; i < 72; i++)
	{
		if (i == 3)
			lrg_vehicle_damage_report_collision (server_side.damage, front, inward, 9.0, 0.0);
		if (i == 20)
			lrg_vehicle_damage_report_collision (server_side.damage, front, inward, 14.0, 0.0);
		if (i == 40)
		{
			g_autoptr(LrgDamageEvent) blast = lrg_damage_event_new_explosion (beside, 3.0, 250.0e3);

			lrg_destruction_world_queue_damage (server_side.world, blast, NULL);
		}
		car_side_step (&server_side);
		lrg_mmo_destruction_replicator_refresh (server);
	}
	{
		g_autoptr(GArray) ids = lrg_debris_manager_get_piece_ids (server_debris);

		loose_at_join = ids->len;
		for (i = 0; i < ids->len; i++)
		{
			gboolean sleeping = TRUE;

			if (lrg_dynamics_world_get_sleeping (server_side.dynamics,
			                                     lrg_debris_manager_get_piece_body (server_debris,
			                                                                        g_array_index (ids, guint, i)),
			                                     &sleeping, NULL) && !sleeping)
				awake_at_join++;
		}
	}
	g_assert_cmpuint (loose_at_join, >=, 3);
	g_assert_cmpuint (awake_at_join, >=, 2);
	g_assert_cmpuint (lrg_dynamics_world_get_manifold_count (server_side.dynamics), >=, 2);
	g_assert_false (car_sides_equal (&server_side, &late_side));

	/* the late joiner: one snapshot, and the parts are where the server
	 * has them */
	late = lrg_mmo_destruction_replica_new (late_side.world, ZONE);
	pump (server, late, 12, 0.0, 100.0, 1 << 20, &stats);
	lrg_mmo_destruction_replica_get_counters (late, NULL, &events, &snapshots, NULL);
	g_assert_cmpuint (events, ==, 0);
	g_assert_cmpuint (snapshots, ==, 1);
	g_assert_cmpuint (lrg_debris_manager_get_piece_count (late_debris), ==, loose_at_join);
	g_assert_true (car_sides_equal (&server_side, &late_side));
	g_assert_cmpuint (lrg_dynamics_world_get_manifold_count (late_side.dynamics), ==,
	                  lrg_dynamics_world_get_manifold_count (server_side.dynamics));

	/* eleven seconds of both on their own: no page */
	for (i = 0; i < 660; i++)
	{
		guint settled = 0;
		guint k;

		car_side_step (&server_side);
		car_side_step (&late_side);
		if (!car_sides_equal (&server_side, &late_side))
			g_error ("the client's car parted from the server's %u steps after it joined (%u of %u parts left)", i + 1,
			         lrg_debris_manager_get_piece_count (server_debris), loose_at_join);
		g_assert_cmpuint (lrg_debris_manager_get_piece_count (server_debris), ==,
		                  lrg_debris_manager_get_piece_count (late_debris));
		{
			g_autoptr(GArray) ids = lrg_debris_manager_get_piece_ids (server_debris);

			for (k = 0; k < ids->len; k++)
				if (lrg_debris_manager_is_piece_settled (server_debris, g_array_index (ids, guint, k)))
					settled++;
			if (ids->len > 0)
				steps_with_parts++;
		}
		most_settled = MAX (most_settled, settled);
	}
	lrg_mmo_destruction_replica_get_counters (late, NULL, &events, &snapshots, NULL);
	g_assert_cmpuint (events, ==, 0);
	g_assert_cmpuint (snapshots, ==, 1);
	/* the comparison covered moving parts, frozen parts and their removal */
	g_assert_cmpuint (steps_with_parts, >=, 300);
	g_assert_cmpuint (most_settled, >=, 3);
	g_assert_cmpuint (lrg_debris_manager_get_piece_count (server_debris), ==, 0);

	g_clear_object (&late);
	g_clear_object (&server);
	car_side_clear (&late_side);
	car_side_clear (&server_side);
}

/* ==========================================================================
 * The 2D destructibles and the heightfield, end to end
 * ========================================================================== */

/* one side's flat level: pixel terrain, a tile fortress and a pane of
 * glass in one 2D physics world, 32 units to the metre for the tiles */
typedef struct
{
	LrgPhysicsWorld          *physics;
	LrgDestructionWorld      *world;
	LrgDestructibleTerrain2D *ground;
	LrgTilemap               *map;
	LrgTilemapLayer          *layer;
	LrgDestructibleTilemap   *fortress;
	LrgSpriteShatter         *pane;
} FlatSide;

#define FLAT_TILES_X (12)
#define FLAT_TILES_Y (10)

static void
flat_side_init (FlatSide *side)
{
	LrgTileset *tileset = lrg_tileset_new_empty (32, 32, 4, 8);
	guint       x;
	guint       y;

	memset (side, 0, sizeof (*side));
	side->physics = lrg_physics_world_new ();
	g_object_set (side->physics, "contact-solver", TRUE, NULL);
	side->world = lrg_destruction_world_new ();

	/* pixel terrain far to the left: 16 m x 8 m of 0.1 m pixels, the
	 * lower half solid, a pillar holding a slab above it */
	side->ground = lrg_destructible_terrain2d_new ("ground", 160, 80, 0.1f, NULL);
	lrg_destructible_terrain2d_fill_rect (side->ground, 0, 40, 160, 40, 1);
	lrg_destructible_terrain2d_fill_rect (side->ground, 78, 20, 4, 20, 1);
	lrg_destructible_terrain2d_fill_rect (side->ground, 60, 12, 40, 8, 1);
	lrg_destructible_terrain2d_set_physics (side->ground, side->physics);

	/* the tile fortress: a T (tower on the ground, an arm each side) */
	lrg_tileset_set_tile_data (tileset, 0, "damaged_tile", "2");
	lrg_tileset_set_tile_data (tileset, 0, "destroyed_tile", "3");
	lrg_tileset_set_tile_data (tileset, 0, "health", "100");
	side->map = lrg_tilemap_new (tileset);
	side->layer = lrg_tilemap_layer_new (FLAT_TILES_X, FLAT_TILES_Y);
	lrg_tilemap_add_layer (side->map, side->layer);
	g_object_unref (tileset);
	for (y = 4; y < FLAT_TILES_Y; y++)
		lrg_tilemap_layer_set_tile (side->layer, 5, y, 1);
	for (x = 0; x < 11; x++)
		lrg_tilemap_layer_set_tile (side->layer, x, 4, 1);
	side->fortress = lrg_destructible_tilemap_new ("fortress", side->map, 0, NULL);
	g_object_set (side->fortress, "units-per-meter", 32.0, NULL);
	lrg_destructible_tilemap_set_physics (side->fortress, side->physics);

	/* the pane, off to the right of everything */
	side->pane = lrg_sprite_shatter_new ("pane", 2.0f, 1.5f, NULL);
	lrg_sprite_shatter_set_transform (side->pane, 900.0f, 5.0f, 0.3f);
	lrg_sprite_shatter_set_physics (side->pane, side->physics);

	g_assert_true (lrg_destruction_world_add (side->world, LRG_DESTRUCTIBLE (side->ground), NULL));
	g_assert_true (lrg_destruction_world_add (side->world, LRG_DESTRUCTIBLE (side->fortress), NULL));
	g_assert_true (lrg_destruction_world_add (side->world, LRG_DESTRUCTIBLE (side->pane), NULL));
}

static void
flat_side_clear (FlatSide *side)
{
	g_clear_object (&side->world);
	g_clear_object (&side->pane);
	g_clear_object (&side->fortress);
	g_clear_object (&side->layer);
	g_clear_object (&side->map);
	g_clear_object (&side->ground);
	g_clear_object (&side->physics);
}

static void
flat_side_step (FlatSide *side)
{
	lrg_physics_world_step (side->physics, 1.0f / 60.0f);
	lrg_destruction_world_step (side->world, 1.0 / 60.0);
}

static void
flat_blast (FlatSide *side,
            gdouble   x,
            gdouble   y,
            gdouble   radius,
            gdouble   energy,
            guint64   seed)
{
	const gdouble             p[3] = { x, y, 0.0 };
	g_autoptr(LrgDamageEvent) event = lrg_damage_event_new_explosion (p, radius, energy);
	g_autoptr(GError)         error = NULL;

	event->seed = seed;
	lrg_destruction_world_apply_damage (side->world, event, &error);
	g_assert_no_error (error);
}

/* flat_sides_equal:
 * The three state checksums and what they stand for: every pixel, every
 * tile, the shards. */
static gboolean
flat_sides_equal (FlatSide *a,
                  FlatSide *b)
{
	gint  x;
	gint  y;

	if (!worlds_equal (a->world, b->world))
		return FALSE;
	for (y = 0; y < 80; y++)
		for (x = 0; x < 160; x++)
			if (lrg_destructible_terrain2d_get_pixel (a->ground, x, y) !=
			    lrg_destructible_terrain2d_get_pixel (b->ground, x, y))
				return FALSE;
	for (y = 0; y < FLAT_TILES_Y; y++)
		for (x = 0; x < FLAT_TILES_X; x++)
			if (lrg_tilemap_layer_get_tile (a->layer, (guint) x, (guint) y) !=
			    lrg_tilemap_layer_get_tile (b->layer, (guint) x, (guint) y))
				return FALSE;
	return lrg_destructible_terrain2d_get_island_count (a->ground) ==
	       lrg_destructible_terrain2d_get_island_count (b->ground) &&
	       lrg_destructible_tilemap_get_debris_count (a->fortress) ==
	       lrg_destructible_tilemap_get_debris_count (b->fortress) &&
	       lrg_sprite_shatter_is_broken (a->pane) == lrg_sprite_shatter_is_broken (b->pane) &&
	       lrg_sprite_shatter_get_piece_count (a->pane) == lrg_sprite_shatter_get_piece_count (b->pane);
}

/* LrgDestructibleTerrain2D, LrgDestructibleTilemap and LrgSpriteShatter
 * keep their loose pieces themselves (their state holds each piece's
 * body, age and pose), so their default snapshot, the LrgSimStateful
 * bytes, is complete. A follower gets them by events and stays exact
 * page by page; a late joiner gets them as three snapshots while pieces
 * are in the air, equals the server on that tick, pixel for pixel and
 * tile for tile, and then runs on with it. */
static void
test_flat_types (void)
{
	FlatSide                               server_side;
	FlatSide                               near_side;
	FlatSide                               late_side;
	g_autoptr(LrgMmoDestructionReplicator) server = NULL;
	g_autoptr(LrgMmoDestructionReplica)    near_client = NULL;
	g_autoptr(LrgMmoDestructionReplica)    late = NULL;
	guint64                                events = 0;
	guint64                                snapshots = 0;
	PumpStats                              stats;
	guint                                  i;

	flat_side_init (&server_side);
	flat_side_init (&near_side);
	flat_side_init (&late_side);
	g_object_set (near_side.world, "contact-damage", FALSE, NULL);
	g_object_set (late_side.world, "contact-damage", FALSE, NULL);
	server = lrg_mmo_destruction_replicator_new (server_side.world, ZONE);
	near_client = lrg_mmo_destruction_replica_new (near_side.world, ZONE);
	late = lrg_mmo_destruction_replica_new (late_side.world, ZONE);

	/* the pillar under the slab is blown out (the slab becomes a falling
	 * island), the fortress loses the tile under its left arm's root,
	 * the pane is shattered; the follower is served after every step */
	for (i = 0; i < 40; i++)
	{
		if (i == 2)
			flat_blast (&server_side, 8.0, 3.0, 1.2, 4.0e5, 301);
		if (i == 6)
			flat_blast (&server_side, 32.0 * 4.5, 32.0 * 4.5, 40.0, 1.0e3, 302);
		if (i == 9)
			flat_blast (&server_side, 900.2, 5.1, 1.0, 5.0e4, 303);
		flat_side_step (&server_side);
		lrg_mmo_destruction_replicator_refresh (server);
		flat_side_step (&near_side);
		pump (server, near_client, 1, 0.0, 5000.0, 1 << 20, &stats);
		g_assert_true (flat_sides_equal (&server_side, &near_side));
	}
	/* all three did break, and things are loose */
	g_assert_cmpuint (lrg_destructible_terrain2d_get_solid_count (server_side.ground), <,
	                  lrg_destructible_terrain2d_get_solid_count (late_side.ground));
	g_assert_cmpuint (lrg_destructible_tilemap_get_broken_count (server_side.fortress), >, 0);
	g_assert_true (lrg_sprite_shatter_is_broken (server_side.pane));
	g_assert_cmpuint (lrg_sprite_shatter_get_piece_count (server_side.pane), >, 1);
	g_assert_cmpuint (lrg_destructible_terrain2d_get_island_count (server_side.ground), >, 0);
	g_assert_cmpuint (lrg_destructible_tilemap_get_debris_count (server_side.fortress), >, 0);
	lrg_mmo_destruction_replica_get_counters (near_client, NULL, &events, &snapshots, NULL);
	g_assert_cmpuint (events, >=, 3);

	/* the late joiner: one snapshot each */
	g_assert_false (flat_sides_equal (&server_side, &late_side));
	g_object_set (server, "max-events-per-destructible", 0u, NULL);
	lrg_mmo_destruction_replicator_mark_changed (server, "ground");
	lrg_mmo_destruction_replicator_mark_changed (server, "fortress");
	lrg_mmo_destruction_replicator_mark_changed (server, "pane");
	pump (server, late, 2, 0.0, 5000.0, 1 << 20, &stats);
	lrg_mmo_destruction_replica_get_counters (late, NULL, &events, &snapshots, NULL);
	g_assert_cmpuint (events, ==, 0);
	g_assert_cmpuint (snapshots, ==, 3);
	g_assert_true (flat_sides_equal (&server_side, &late_side));

	/* and page by page afterwards, while the pieces fall and expire */
	for (i = 0; i < 120; i++)
	{
		flat_side_step (&server_side);
		lrg_mmo_destruction_replicator_refresh (server);
		flat_side_step (&late_side);
		pump (server, late, 2, 0.0, 5000.0, 1 << 20, &stats);
		g_assert_true (flat_sides_equal (&server_side, &late_side));
	}

	g_clear_object (&late);
	g_clear_object (&near_client);
	g_clear_object (&server);
	flat_side_clear (&late_side);
	flat_side_clear (&near_side);
	flat_side_clear (&server_side);
}

/* one side's hill: a heightfield terrain asset */
typedef struct
{
	LrgTerrainAsset            *asset;
	LrgDestructibleHeightfield *field;
	LrgDestructionWorld        *world;
} HillSide;

static void
hill_side_init (HillSide *side)
{
	side->asset = lrg_terrain_asset_new (16, 16.0f, 2, 2);
	side->field = lrg_destructible_heightfield_new ("hill", side->asset, NULL);
	side->world = lrg_destruction_world_new ();
	g_assert_true (lrg_destruction_world_add (side->world, LRG_DESTRUCTIBLE (side->field), NULL));
}

static void
hill_side_clear (HillSide *side)
{
	g_clear_object (&side->world);
	g_clear_object (&side->field);
	g_clear_object (&side->asset);
}

/* hill_differences:
 * How many height samples of the two assets differ. */
static guint
hill_differences (HillSide *a,
                  HillSide *b)
{
	guint differences = 0;
	guint x;
	guint z;

	for (z = 0; z <= 32; z++)
		for (x = 0; x <= 32; x++)
			if (lrg_terrain_asset_get_height (a->asset, x, z) != lrg_terrain_asset_get_height (b->asset, x, z))
				differences++;
	return differences;
}

/* LrgDestructibleHeightfield: the heights live in the LrgTerrainAsset,
 * and the destructible's state carries every height it changed, so its
 * default snapshot is complete too. A follower digs the same craters
 * from the events; a late joiner gets them in one snapshot, sample for
 * sample. */
static void
test_heightfield (void)
{
	HillSide                               server_side;
	HillSide                               near_side;
	HillSide                               late_side;
	g_autoptr(LrgMmoDestructionReplicator) server = NULL;
	g_autoptr(LrgMmoDestructionReplica)    near_client = NULL;
	g_autoptr(LrgMmoDestructionReplica)    late = NULL;
	guint64                                events = 0;
	guint64                                snapshots = 0;
	PumpStats                              stats;
	guint                                  i;

	hill_side_init (&server_side);
	hill_side_init (&near_side);
	hill_side_init (&late_side);
	server = lrg_mmo_destruction_replicator_new (server_side.world, ZONE);
	g_object_set (server, "max-events-per-destructible", 2u, NULL);
	near_client = lrg_mmo_destruction_replica_new (near_side.world, ZONE);
	late = lrg_mmo_destruction_replica_new (late_side.world, ZONE);

	for (i = 0; i < 5; i++)
	{
		const gdouble             p[3] = { 6.0 + 5.0 * i, 0.5, 10.0 + 3.0 * i };
		g_autoptr(LrgDamageEvent) blast = lrg_damage_event_new_explosion (p, 3.0, 5.0e6);
		g_autoptr(GError)         error = NULL;

		blast->seed = 500 + i;
		g_assert_cmpuint (lrg_destruction_world_apply_damage (server_side.world, blast, &error), ==, 1);
		g_assert_no_error (error);
		lrg_destruction_world_step (server_side.world, 1.0 / 60.0);
		lrg_mmo_destruction_replicator_refresh (server);
		pump (server, near_client, 1, 16.0, 200.0, 1 << 20, &stats);
		g_assert_cmpuint (checksum_of (server_side.world, "hill"), ==, checksum_of (near_side.world, "hill"));
		g_assert_cmpuint (hill_differences (&server_side, &near_side), ==, 0);
	}
	g_assert_cmpuint (lrg_destructible_heightfield_get_crater_count (server_side.field), ==, 5);
	g_assert_cmpuint (lrg_destructible_heightfield_get_crater_count (near_side.field), ==, 5);
	lrg_mmo_destruction_replica_get_counters (near_client, NULL, &events, &snapshots, NULL);
	g_assert_cmpuint (events, ==, 5);
	g_assert_cmpuint (snapshots, ==, 0);

	/* the late joiner: the run kept two events, it needs five */
	g_assert_cmpuint (hill_differences (&server_side, &late_side), >, 0);
	pump (server, late, 2, 16.0, 200.0, 1 << 20, &stats);
	lrg_mmo_destruction_replica_get_counters (late, NULL, &events, &snapshots, NULL);
	g_assert_cmpuint (events, ==, 0);
	g_assert_cmpuint (snapshots, ==, 1);
	g_assert_cmpuint (checksum_of (server_side.world, "hill"), ==, checksum_of (late_side.world, "hill"));
	g_assert_cmpuint (hill_differences (&server_side, &late_side), ==, 0);
	g_assert_cmpfloat (lrg_terrain_asset_get_height (late_side.asset, 6, 10), <, 0.0f);

	g_clear_object (&late);
	g_clear_object (&near_client);
	g_clear_object (&server);
	hill_side_clear (&late_side);
	hill_side_clear (&near_side);
	hill_side_clear (&server_side);
}

/* ==========================================================================
 * Determinism and the fuzz loop
 * ========================================================================== */

/* one client of the scripted session */
typedef struct
{
	LrgDestructionWorld      *world;
	LrgVoxelWorld            *voxels;     /* the voxel hedge's world */
	LrgDynamicsWorld         *dynamics;   /* where its loose pieces fall */
	LrgMmoDestructionReplica *replica;
	guint64                   viewer;
	gdouble                   x;
	gboolean                  connected;
} Peer;

#define HEDGE_ID "hedge"

/* add_hedge:
 * Adds a voxel destructible to a session world: a soft hedge three
 * voxels high along the first boxes, one voxel behind them, over a
 * bedrock strip, so the session's small blasts at (x, 0, 0) eat into
 * it, and its loose pieces fall in @dynamics. Its snapshot carries
 * voxel chunks and pieces in flight, the page budget of the session is
 * smaller than it (the lone-snapshot path), and the session restores
 * and removes it like any box. */
static void
add_hedge (LrgDestructionWorld  *world,
           LrgVoxelWorld       **out_voxels,
           LrgDynamicsWorld    **out_dynamics)
{
	g_autoptr(LrgDestructionMaterial) leaves = lrg_destruction_material_new ("leaves");
	g_autoptr(LrgVoxelDestructible)   hedge = NULL;
	LrgVoxelWorld                    *voxels = lrg_voxel_world_new ();
	LrgDynamicsWorld                 *dynamics = lrg_dynamics_world_new ();
	LrgVoxelBlockRegistry            *registry = lrg_voxel_world_get_registry (voxels);
	const gfloat                      up[3] = { 0.0f, 1.0f, 0.0f };
	g_autoptr(GArray)                 coords = NULL;
	guint16                           leaf;
	guint16                           bedrock;
	guint                             plane = 0;
	guint                             i;
	gint                              x;
	gint                              y;

	/* a few joules a voxel: the session's 5 .. 120 J blasts break some */
	g_object_set (leaves, "toughness", 4.0, "density", 50.0, NULL);
	leaf = lrg_voxel_block_registry_add (registry, "leaf", NULL);
	bedrock = lrg_voxel_block_registry_add (registry, "bedrock", NULL);
	for (x = -4; x < 100; x++)
	{
		lrg_voxel_world_set_voxel (voxels, x, -2, 1, bedrock);
		for (y = -1; y <= 1; y++)
			lrg_voxel_world_set_voxel (voxels, x, y, 1, leaf);
	}
	coords = lrg_voxel_world_get_modified_chunks (voxels);
	for (i = 0; i + 2 < coords->len; i += 3)
		lrg_voxel_world_set_chunk_modified (voxels, g_array_index (coords, gint, i), g_array_index (coords, gint, i + 1),
		                                    g_array_index (coords, gint, i + 2), FALSE);
	lrg_voxel_world_forget_history (voxels);

	lrg_dynamics_world_add_plane (dynamics, up, -1.5f, &plane, NULL);
	lrg_destruction_world_set_dynamics (world, dynamics);
	hedge = lrg_voxel_destructible_new (HEDGE_ID, voxels, leaves);
	/* few rays: the session's wide blasts stay cheap */
	g_object_set (hedge, "rays", 48u, NULL);
	lrg_voxel_destructible_set_block_indestructible (hedge, bedrock, TRUE);
	g_assert_true (lrg_destruction_world_add (world, LRG_DESTRUCTIBLE (hedge), NULL));
	*out_voxels = voxels;
	*out_dynamics = dynamics;
}

static void
on_peer_removed (LrgMmoDestructionReplica *replica,
                 const gchar              *id,
                 gpointer                  user_data)
{
	LrgDestructionWorld *world = lrg_mmo_destruction_replica_get_world (replica);
	LrgDestructible     *d = lrg_destruction_world_lookup (world, id);

	if (d != NULL)
		lrg_destruction_world_remove (world, d);
}

/* sessions in which the server's hedge lost voxels (so the fuzz can say
 * it did exercise voxel replication) */
static guint session_hedges_changed;

#define SESSION_BOXES (24)
#define SESSION_PEERS (4)

static guint    session_part_pages = 0;
static gboolean part_of (GVariant *page, const gchar **id, guint64 *revision, guint64 *offset, guint64 *total,
                         gsize *len);

/* set by the parts-fuzz test: the session's server sends snapshots in
 * parts (split-snapshots) and may send none whole above 300 bytes */
static gboolean session_split = FALSE;

static void
peer_connect (Peer    *peer,
              guint64  viewer)
{
	guint i;

	peer->world = make_world (SESSION_BOXES);
	for (i = 0; i < SESSION_BOXES; i++)
	{
		g_autofree gchar *id = g_strdup_printf ("b%u", i);

		box_of (peer->world, id)->settle_steps = i % 3 == 0 ? 3 : 0;
		box_of (peer->world, id)->pad = (i * 53) % 700;
	}
	add_hedge (peer->world, &peer->voxels, &peer->dynamics);
	g_object_set (peer->world, "contact-damage", FALSE, NULL);
	peer->replica = lrg_mmo_destruction_replica_new (peer->world, ZONE);
	g_signal_connect (peer->replica, "removed", G_CALLBACK (on_peer_removed), NULL);
	peer->viewer = viewer;
	peer->connected = TRUE;
}

static void
peer_disconnect (Peer *peer)
{
	g_clear_object (&peer->replica);
	g_clear_object (&peer->world);
	g_clear_object (&peer->voxels);
	g_clear_object (&peer->dynamics);
	peer->connected = FALSE;
}

/* run_session:
 * A scripted session driven by a seeded generator: random damage (some
 * blasts wide enough for several boxes), server steps with refresh,
 * restores, removals, viewers that move, connect late, disconnect and
 * come back, pages that are lost (not applied, not acknowledged) and
 * acknowledgements that are lost (applied, resent, applied again as a
 * duplicate). Ends with a drain of every connected viewer and returns a
 * hash of every page built; the worlds must then be equal. */
static guint64
run_session (guint32 seed,
             guint   rounds)
{
	g_autoptr(LrgDestructionWorld)         world = make_world (SESSION_BOXES);
	g_autoptr(LrgMmoDestructionReplicator) server = NULL;
	g_autoptr(LrgVoxelWorld)               voxels = NULL;
	g_autoptr(LrgDynamicsWorld)            dynamics = NULL;
	GRand                                 *rng = g_rand_new_with_seed (seed);
	Peer                                   peers[SESSION_PEERS];
	guint                                  hedge_voxels;
	guint64                                digest = G_GUINT64_CONSTANT (0xcbf29ce484222325);
	guint64                                next_viewer = 1;
	guint64                                next_seed = 1;
	guint                                  round;
	guint                                  i;

	/* the hedge joins before the replicator is made: it is part of the
	 * level, like the boxes */
	add_hedge (world, &voxels, &dynamics);
	hedge_voxels = (guint) lrg_voxel_world_checksum (voxels);
	server = lrg_mmo_destruction_replicator_new (world, ZONE);
	g_object_set (server, "max-events-per-destructible", 6u, NULL);
	if (session_split)
		g_object_set (server, "split-snapshots", TRUE, "max-snapshot-bytes", 300u, NULL);
	for (i = 0; i < SESSION_BOXES; i++)
	{
		g_autofree gchar *id = g_strdup_printf ("b%u", i);

		box_of (world, id)->settle_steps = i % 3 == 0 ? 3 : 0;
		box_of (world, id)->pad = (i * 53) % 700;
	}
	memset (peers, 0, sizeof (peers));
	for (i = 0; i < 2; i++)
	{
		peer_connect (&peers[i], next_viewer++);
		if (session_split)
			reads_parts (server, peers[i].viewer);
		peers[i].x = g_rand_double_range (rng, 0.0, SESSION_BOXES * SPACING);
	}

	for (round = 0; round < rounds; round++)
	{
		guint what = (guint) g_rand_int_range (rng, 0, 100);

		if (what < 55)
		{
			/* damage: mostly one box, sometimes a wide blast */
			gdouble x = g_rand_double_range (rng, 0.0, SESSION_BOXES * SPACING);
			gdouble radius = g_rand_int_range (rng, 0, 6) == 0 ? 25.0 : 4.0;

			hit_radius (world, x, radius, g_rand_double_range (rng, 5.0, 120.0), next_seed++);
		}
		else if (what < 70)
		{
			lrg_dynamics_world_step (dynamics, 1.0f / 60.0f, NULL, NULL);
			lrg_destruction_world_step (world, 1.0 / 60.0);
			lrg_mmo_destruction_replicator_refresh (server);
		}
		else if (what < 73)
		{
			/* a box respawns */
			guint            n = lrg_destruction_world_get_count (world);
			LrgDestructible *d = lrg_destruction_world_get_nth (world, (guint) g_rand_int_range (rng, 0, (gint32) n));

			lrg_destructible_restore (d);
		}
		else if (what < 75 && lrg_destruction_world_get_count (world) > SESSION_BOXES / 2)
		{
			/* a box is removed, half of the time without telling */
			guint             n = lrg_destruction_world_get_count (world);
			LrgDestructible  *d = lrg_destruction_world_get_nth (world, (guint) g_rand_int_range (rng, 0, (gint32) n));
			g_autofree gchar *id = g_strdup (lrg_destructible_get_destructible_id (d));

			lrg_destruction_world_remove (world, d);
			if (g_rand_boolean (rng))
				g_assert_true (lrg_mmo_destruction_replicator_remove (server, id));
			else
				lrg_mmo_destruction_replicator_remove (server, id), lrg_mmo_destruction_replicator_refresh (server);
		}
		else if (what < 80)
		{
			/* a viewer walks, far or near */
			Peer *peer = &peers[g_rand_int_range (rng, 0, SESSION_PEERS)];

			peer->x = g_rand_double_range (rng, -100.0, SESSION_BOXES * SPACING + 100.0);
		}
		else if (what < 83)
		{
			/* connect late, or drop and come back from scratch */
			Peer *peer = &peers[g_rand_int_range (rng, 0, SESSION_PEERS)];

			if (peer->connected)
			{
				lrg_mmo_destruction_replicator_forget (server, peer->viewer);
				peer_disconnect (peer);
			}
			else
			{
				peer_connect (peer, next_viewer++);
				if (session_split)
					reads_parts (server, peer->viewer);
				peer->x = g_rand_double_range (rng, 0.0, SESSION_BOXES * SPACING);
			}
		}
		else
		{
			/* one page for one viewer, over a bad line */
			Peer               *peer = &peers[g_rand_int_range (rng, 0, SESSION_PEERS)];
			g_autoptr(GVariant) page = NULL;
			g_autoptr(GBytes)   wire = NULL;
			g_autoptr(GError)   error = NULL;
			guint64             sequence = 0;
			guint               budget = (guint) g_rand_int_range (rng, 1024, 3000);
			guint               fate = (guint) g_rand_int_range (rng, 0, 10);

			if (!peer->connected)
				continue;
			page = lrg_mmo_destruction_replicator_build_page (server, peer->viewer, peer->x, 0.0, 0.0, 60.0, budget,
			                                                  NULL, &error);
			g_assert_no_error (error);
			wire = g_variant_get_data_as_bytes (page);
			digest = (digest ^ g_bytes_hash (wire)) * G_GUINT64_CONSTANT (0x100000001b3);
			if (session_split)
			{
				/* no page over the budget (a pending page was built for an
				 * earlier request's budget: at most the session's largest) */
				g_assert_cmpuint (g_bytes_get_size (wire), <=, 3000);
				if (part_of (page, NULL, NULL, NULL, NULL, NULL))
					session_part_pages++;
			}
			if (fate < 2)
				continue;                       /* the page is lost */
			g_assert_true (lrg_mmo_destruction_replica_apply_bytes (peer->replica, wire, &sequence, &error));
			g_assert_no_error (error);
			if (fate < 4)
				continue;                       /* the acknowledgement is lost */
			g_assert_true (lrg_mmo_destruction_replicator_acknowledge (server, peer->viewer, sequence, &error));
			g_assert_no_error (error);
		}
	}

	/* the server comes to rest, then everybody drains with the whole
	 * world in range: every client must hold the server's world */
	for (i = 0; i < 8; i++)
	{
		lrg_dynamics_world_step (dynamics, 1.0f / 60.0f, NULL, NULL);
		lrg_destruction_world_step (world, 1.0 / 60.0);
		lrg_mmo_destruction_replicator_refresh (server);
	}
	/* the hedge's loose pieces may still be falling (they settle back
	 * into the voxels after seconds): step until nothing moves */
	for (i = 0; i < 2000 && lrg_mmo_destruction_replicator_refresh (server) != 0; i++)
	{
		lrg_dynamics_world_step (dynamics, 1.0f / 60.0f, NULL, NULL);
		lrg_destruction_world_step (world, 1.0 / 60.0);
	}
	g_assert_cmpuint (lrg_mmo_destruction_replicator_refresh (server), ==, 0);
	for (i = 0; i < SESSION_PEERS; i++)
	{
		PumpStats stats;

		if (!peers[i].connected)
			continue;
		pump (server, peers[i].replica, peers[i].viewer, 100.0, 10000.0, 2048, &stats);
		if (session_split)
			g_assert_cmpuint (stats.over_budget, ==, 0);
		g_assert_true (worlds_equal (world, peers[i].world));
		/* the hedge, when the session did not remove it: the same
		 * voxels as the server's, not only the same damage map */
		if (lrg_destruction_world_lookup (world, HEDGE_ID) != NULL)
			g_assert_cmpuint (lrg_voxel_world_checksum (voxels), ==, lrg_voxel_world_checksum (peers[i].voxels));
		digest = (digest ^ lrg_voxel_world_checksum (peers[i].voxels)) * G_GUINT64_CONSTANT (0x100000001b3);
		digest = (digest ^ lrg_sim_stateful_checksum (LRG_SIM_STATEFUL (peers[i].world))) * G_GUINT64_CONSTANT (0x100000001b3);
		peer_disconnect (&peers[i]);
	}
	/* how many sessions ate into the hedge is checked by the callers */
	if (hedge_voxels != (guint) lrg_voxel_world_checksum (voxels))
		session_hedges_changed++;
	g_rand_free (rng);
	return digest;
}

static void
test_determinism (void)
{
	/* the same session twice: the same pages, byte for byte */
	guint64 a = run_session (1234, 600);
	guint64 b = run_session (1234, 600);
	guint64 c = run_session (1235, 600);

	g_assert_cmpuint (a, ==, b);
	g_assert_cmpuint (a, !=, c);
}

static void
test_fuzz (void)
{
	guint sessions = 40;
	guint rounds = 800;
	guint i;

	/* LRG_TEST_FUZZ_ROUNDS asks for a deeper run (by hand); valgrind
	 * (LRG_TEST_MEMCHECK) gets a shorter one */
	if (g_getenv ("LRG_TEST_FUZZ_ROUNDS") != NULL)
		sessions = (guint) g_ascii_strtoull (g_getenv ("LRG_TEST_FUZZ_ROUNDS"), NULL, 10);
	else if (g_getenv ("LRG_TEST_MEMCHECK") != NULL)
		sessions = 4;
	session_hedges_changed = 0;
	for (i = 0; i < sessions; i++)
		run_session (7000 + i, rounds);
	/* the voxel hedge was hit, replicated and compared in most sessions */
	g_assert_cmpuint (session_hedges_changed, >=, sessions / 2);
}

/* ==========================================================================
 * Snapshots in parts (split-snapshots, 0.24.1)
 * ========================================================================== */

/* page_version:
 * The protocol version a page carries. */
static guint32
page_version (GVariant *page)
{
	guint32 version = 0;

	g_variant_get_child (page, 0, "u", &version);
	return version;
}

/* part_of:
 * Whether a page carries a snapshot part, and the part's fields. A page
 * with a part must be version 3 and carry exactly one; a page without
 * one must be version 2. */
static gboolean
part_of (GVariant     *page,
         const gchar **id,
         guint64      *revision,
         guint64      *offset,
         guint64      *total,
         gsize        *len)
{
	g_autoptr(GVariant) updates = g_variant_get_child_value (page, 4);
	gsize               n = g_variant_n_children (updates);
	guint               parts = 0;
	gsize               i;

	for (i = 0; i < n; i++)
	{
		g_autoptr(GVariant) payload = NULL;
		const gchar        *the_id = NULL;
		const guint8       *data;
		guchar              kind = 0;
		guint64             base = 0;
		guint64             the_revision = 0;
		guint64             check = 0;
		guint64             field;
		guint32             magic;
		gsize               size;

		g_variant_get_child (updates, i, "(&syttt@ay)", &the_id, &kind, &base, &the_revision, &check, &payload);
		if (kind != LRG_MMO_DESTRUCTION_UPDATE_SNAPSHOT_PART)
			continue;
		parts++;
		data = g_variant_get_fixed_array (payload, &size, 1);
		g_assert_cmpuint (size, >, LRG_MMO_DESTRUCTION_PART_HEADER_BYTES);
		g_assert_cmpuint (base, ==, 0);
		g_assert_cmpuint (check, ==, fnv (data, size));
		memcpy (&magic, data, 4);
		g_assert_cmpuint (GUINT32_FROM_LE (magic), ==, LRG_MMO_DESTRUCTION_PART_MAGIC);
		if (id != NULL)
			*id = the_id;
		if (revision != NULL)
			*revision = the_revision;
		memcpy (&field, data + 16, 8);
		if (offset != NULL)
			*offset = GUINT64_FROM_LE (field);
		memcpy (&field, data + 24, 8);
		if (total != NULL)
			*total = GUINT64_FROM_LE (field);
		if (len != NULL)
			*len = size - LRG_MMO_DESTRUCTION_PART_HEADER_BYTES;
	}
	g_assert_cmpuint (parts, <=, 1);
	g_assert_cmpuint (page_version (page), ==,
	                  parts == 1 ? LRG_MMO_DESTRUCTION_PROTOCOL_VERSION_PARTS : LRG_MMO_DESTRUCTION_PROTOCOL_VERSION);
	return parts == 1;
}

/* one_page:
 * One round trip: build (the page must be within the budget), send as
 * bytes, apply, acknowledge. Returns the page. */
static GVariant *
one_page (LrgMmoDestructionReplicator *server,
          LrgMmoDestructionReplica    *client,
          guint64                      viewer,
          gdouble                      x,
          gdouble                      radius,
          guint                        budget,
          gboolean                    *more)
{
	g_autoptr(GError) error = NULL;
	g_autoptr(GBytes) wire = NULL;
	GVariant         *page;
	guint64           sequence = 0;

	page = lrg_mmo_destruction_replicator_build_page (server, viewer, x, 0.0, 0.0, radius, budget, more, &error);
	g_assert_no_error (error);
	g_assert_nonnull (page);
	g_assert_cmpuint (g_variant_get_size (page), <=, budget);
	wire = g_variant_get_data_as_bytes (page);
	g_assert_true (lrg_mmo_destruction_replica_apply_bytes (client, wire, &sequence, &error));
	g_assert_no_error (error);
	g_assert_true (lrg_mmo_destruction_replicator_acknowledge (server, viewer, sequence, &error));
	g_assert_no_error (error);
	return page;
}

/* craft_part:
 * A page with one snapshot part, every field chosen by the test. */
static GVariant *
craft_part (guint32       version,
            guint64       sequence,
            const gchar  *id,
            guint64       base,
            guint64       revision,
            guint32       magic,
            guint32       flags,
            guint64       tick,
            guint64       offset,
            guint64       total,
            guint64       whole,
            const guint8 *data,
            gsize         len)
{
	g_autofree guint8 *payload = NULL;
	guint64            field;

	/* the compiler does not know that it is no more than this */
	g_assert_cmpuint (len, <, 1u << 30);
	payload = g_malloc (LRG_MMO_DESTRUCTION_PART_HEADER_BYTES + len);
	magic = GUINT32_TO_LE (magic);
	flags = GUINT32_TO_LE (flags);
	memcpy (payload, &magic, 4);
	memcpy (payload + 4, &flags, 4);
	field = GUINT64_TO_LE (tick);
	memcpy (payload + 8, &field, 8);
	field = GUINT64_TO_LE (offset);
	memcpy (payload + 16, &field, 8);
	field = GUINT64_TO_LE (total);
	memcpy (payload + 24, &field, 8);
	field = GUINT64_TO_LE (whole);
	memcpy (payload + 32, &field, 8);
	if (len > 0)
		memcpy (payload + LRG_MMO_DESTRUCTION_PART_HEADER_BYTES, data, len);
	return craft (version, ZONE, sequence, id, LRG_MMO_DESTRUCTION_UPDATE_SNAPSHOT_PART, base, revision, payload,
	              LRG_MMO_DESTRUCTION_PART_HEADER_BYTES + len, TRUE, NULL);
}

/* rough_side_init:
 * A voxel level whose chunks do not compress: a bedrock floor and a
 * thick wall of three kinds of block mixed like noise. A voxel
 * snapshot carries the edited chunks as rows of runs, or bit-packed
 * where that is shorter, so a few shells into this wall make it several
 * kilobytes (the plain wall of voxel_side_init() is a few hundred bytes
 * however it is shelled). */
static void
rough_side_init (VoxelSide *side)
{
	LrgVoxelBlockRegistry *registry;
	guint16                blocks[3];
	guint16                bedrock;
	gint                   x;
	gint                   y;
	gint                   z;

	memset (side, 0, sizeof (*side));
	side->voxels = lrg_voxel_world_new ();
	registry = lrg_voxel_world_get_registry (side->voxels);
	blocks[0] = lrg_voxel_block_registry_add (registry, "stone", NULL);
	bedrock = lrg_voxel_block_registry_add (registry, "bedrock", NULL);
	blocks[1] = lrg_voxel_block_registry_add (registry, "brick", NULL);
	blocks[2] = lrg_voxel_block_registry_add (registry, "slate", NULL);
	for (x = -12; x <= 12; x++)
		for (z = -12; z <= 12; z++)
			lrg_voxel_world_set_voxel (side->voxels, x, 0, z, bedrock);
	for (x = -12; x <= 12; x++)
		for (y = 1; y <= 12; y++)
			for (z = -6; z <= 11; z++)
			{
				/* an integer hash of the cell: the same on every side,
				 * and no two rows alike */
				guint32 h = (guint32) (x + 64) * 73856093u ^ (guint32) y * 19349663u ^ (guint32) (z + 64) * 83492791u;

				h ^= h >> 13;
				h *= 0x5bd1e995u;
				h ^= h >> 15;
				lrg_voxel_world_set_voxel (side->voxels, x, y, z, blocks[h % 3u]);
			}
	{
		g_autoptr(GArray) coords = lrg_voxel_world_get_modified_chunks (side->voxels);
		guint             i;

		for (i = 0; i + 2 < coords->len; i += 3)
			lrg_voxel_world_set_chunk_modified (side->voxels, g_array_index (coords, gint, i),
			                                    g_array_index (coords, gint, i + 1),
			                                    g_array_index (coords, gint, i + 2), FALSE);
		lrg_voxel_world_forget_history (side->voxels);
	}
	side->dynamics = lrg_dynamics_world_new ();
	side->world = lrg_destruction_world_new ();
	lrg_destruction_world_set_dynamics (side->world, side->dynamics);
	side->vd = lrg_voxel_destructible_new (VOXEL_ID, side->voxels, NULL);
	lrg_voxel_destructible_set_block_indestructible (side->vd, bedrock, TRUE);
	g_assert_true (lrg_destruction_world_add (side->world, LRG_DESTRUCTIBLE (side->vd), NULL));
}

/* The gap this closes: a voxel destructible whose snapshot is several
 * pages big and larger than max-snapshot-bytes. Without split-snapshots
 * a late joiner never gets it; with it the snapshot arrives in parts,
 * no page over the budget, and the joiner's voxels equal the server's
 * after the last part. A second joiner's transfer is overtaken by new
 * damage and still ends equal. */
static void
test_parts_voxel_late_joiner (void)
{
	VoxelSide                              server_side;
	VoxelSide                              off_side;
	VoxelSide                              late_side;
	VoxelSide                              busy_side;
	g_autoptr(LrgMmoDestructionReplicator) server = NULL;
	g_autoptr(LrgMmoDestructionReplica)    off = NULL;
	g_autoptr(LrgMmoDestructionReplica)    late = NULL;
	g_autoptr(LrgMmoDestructionReplica)    busy = NULL;
	g_autoptr(GBytes)                      snapshot = NULL;
	const guint                            budget = LRG_MMO_DESTRUCTION_MIN_BUDGET;
	guint64                                snapshots = 0;
	guint64                                events = 0;
	guint64                                sent_before = 0;
	guint64                                sent_after = 0;
	guint64                                encodings_before = 0;
	guint64                                encodings_after = 0;
	guint64                                received = 0;
	guint64                                total = 0;
	gboolean                               more = TRUE;
	gboolean                               split = TRUE;
	guint                                  max_split = 0;
	guint                                  part_pages = 0;
	PumpStats                              stats;
	gsize                                  size;
	guint                                  i;

	rough_side_init (&server_side);
	rough_side_init (&off_side);
	rough_side_init (&late_side);
	rough_side_init (&busy_side);
	g_object_set (late_side.world, "contact-damage", FALSE, NULL);
	g_object_set (busy_side.world, "contact-damage", FALSE, NULL);
	server = lrg_mmo_destruction_replicator_new (server_side.world, ZONE);
	g_object_set (server, "max-events-per-destructible", 0u, NULL);

	/* shell the wall on both sides of the chunk border and let it all
	 * come to rest */
	voxel_blast (&server_side, -7.0, 12.0, 6.5, 40);
	voxel_side_step (&server_side, 3);
	voxel_blast (&server_side, 7.0, 12.0, 5.5, 41);
	voxel_side_step (&server_side, 3);
	voxel_blast (&server_side, 6.0, 11.0, -5.5, 42);
	voxel_blast (&server_side, -8.0, 12.0, -4.5, 43);
	for (i = 0; i < 400; i++)
	{
		voxel_side_step (&server_side, 1);
		lrg_mmo_destruction_replicator_refresh (server);
	}
	snapshot = lrg_destructible_save_snapshot (LRG_DESTRUCTIBLE (server_side.vd));
	size = g_bytes_get_size (snapshot);
	g_test_message ("the shelled level's snapshot: %" G_GSIZE_FORMAT " bytes, %u-byte pages", size, budget);
	/* several times the page budget, and over the snapshot limit */
	g_assert_cmpuint (size, >, 4 * budget);
	g_object_set (server, "max-snapshot-bytes", 2u * budget, NULL);

	/* the properties: off by default, 64 MiB */
	g_object_get (server, "split-snapshots", &split, "max-split-snapshot-bytes", &max_split, NULL);
	g_assert_false (split);
	g_assert_cmpuint (max_split, ==, 64u * 1024u * 1024u);

	/* off: as before, it is never sent */
	off = lrg_mmo_destruction_replica_new (off_side.world, ZONE);
	pump (server, off, 5, 0.0, 100.0, budget, &stats);
	lrg_mmo_destruction_replica_get_counters (off, NULL, NULL, &snapshots, NULL);
	g_assert_cmpuint (snapshots, ==, 0);
	g_assert_cmpuint (voxel_differences (server_side.voxels, off_side.voxels), >, 0);
	g_assert_false (lrg_mmo_destruction_replica_get_transfer (off, NULL, NULL, NULL));

	/* on, but the split limit below its size: still never sent */
	g_object_set (server, "split-snapshots", TRUE, "max-split-snapshot-bytes", (guint) size - 1, NULL);
	reads_parts (server, 5);
	reads_parts (server, 7);
	reads_parts (server, 9);
	g_object_get (server, "split-snapshots", &split, "max-split-snapshot-bytes", &max_split, NULL);
	g_assert_true (split);
	g_assert_cmpuint (max_split, ==, size - 1);
	pump (server, off, 5, 0.0, 100.0, budget, &stats);
	lrg_mmo_destruction_replica_get_counters (off, NULL, NULL, &snapshots, NULL);
	g_assert_cmpuint (snapshots, ==, 0);
	g_assert_cmpuint (stats.pages, ==, 0);

	/* at its size: in parts, page by page */
	g_object_set (server, "max-split-snapshot-bytes", (guint) size, NULL);
	late = lrg_mmo_destruction_replica_new (late_side.world, ZONE);
	g_object_get (late, "max-split-snapshot-bytes", &max_split, NULL);
	g_assert_cmpuint (max_split, ==, 64u * 1024u * 1024u);
	lrg_mmo_destruction_replicator_get_counters (server, NULL, NULL, &sent_before, &encodings_before, NULL);
	for (i = 0; more; i++)
	{
		g_autoptr(GVariant) page = one_page (server, late, 7, 0.0, 100.0, budget, &more);
		const gchar        *id = NULL;
		guint64             offset = 0;
		guint64             part_total = 0;
		gsize               len = 0;

		g_assert_cmpuint (i, <, 1000);
		g_assert_true (part_of (page, &id, NULL, &offset, &part_total, &len));
		g_assert_cmpstr (id, ==, VOXEL_ID);
		g_assert_cmpuint (part_total, ==, size);
		g_assert_cmpuint (offset, ==, received);
		part_pages++;
		received += len;
		if (received < size)
		{
			const gchar *open_id = NULL;
			guint64      have = 0;

			/* still on its way: kept, nothing applied */
			g_assert_true (more);
			g_assert_true (lrg_mmo_destruction_replica_get_transfer (late, &open_id, &have, &total));
			g_assert_cmpstr (open_id, ==, VOXEL_ID);
			g_assert_cmpuint (have, ==, received);
			g_assert_cmpuint (total, ==, size);
			g_assert_cmpuint (lrg_mmo_destruction_replica_get_revision (late, VOXEL_ID), ==, 0);
			g_assert_cmpuint (voxel_differences (off_side.voxels, late_side.voxels), ==, 0);
			lrg_mmo_destruction_replica_get_counters (late, NULL, NULL, &snapshots, NULL);
			g_assert_cmpuint (snapshots, ==, 0);
		}
	}
	g_assert_cmpuint (received, ==, size);
	g_assert_cmpuint (part_pages, >=, 5);
	g_assert_false (lrg_mmo_destruction_replica_get_transfer (late, NULL, NULL, NULL));
	lrg_mmo_destruction_replica_get_counters (late, NULL, &events, &snapshots, NULL);
	g_assert_cmpuint (events, ==, 0);
	g_assert_cmpuint (snapshots, ==, 1);
	/* one snapshot sent, one serialization, however many parts */
	lrg_mmo_destruction_replicator_get_counters (server, NULL, NULL, &sent_after, &encodings_after, NULL);
	g_assert_cmpuint (sent_after, ==, sent_before + 1);
	g_assert_cmpuint (encodings_after, ==, encodings_before + 1);
	g_assert_cmpuint (lrg_mmo_destruction_replicator_get_viewer_revision (server, 7, VOXEL_ID), ==,
	                  lrg_mmo_destruction_replicator_get_revision (server, VOXEL_ID));

	/* the joiner holds the server's level */
	g_assert_cmpuint (checksum_of (server_side.world, VOXEL_ID), ==, checksum_of (late_side.world, VOXEL_ID));
	g_assert_cmpuint (voxel_differences (server_side.voxels, late_side.voxels), ==, 0);
	g_assert_cmpuint (lrg_voxel_world_checksum (server_side.voxels), ==, lrg_voxel_world_checksum (late_side.voxels));
	for (i = 0; i < 60; i++)
	{
		voxel_side_step (&server_side, 1);
		voxel_side_step (&late_side, 1);
		g_assert_cmpuint (checksum_of (server_side.world, VOXEL_ID), ==, checksum_of (late_side.world, VOXEL_ID));
	}
	g_assert_cmpuint (lrg_voxel_world_checksum (server_side.voxels), ==, lrg_voxel_world_checksum (late_side.voxels));
	lrg_mmo_destruction_replicator_refresh (server);

	/* another joiner; three parts in, the server's level is shelled
	 * again and steps on. The transfer in flight stays the snapshot it
	 * started as (same total, consecutive offsets), is applied, and the
	 * newer state follows in a second transfer */
	g_object_set (server, "max-split-snapshot-bytes", 64u * 1024u * 1024u, NULL);
	busy = lrg_mmo_destruction_replica_new (busy_side.world, ZONE);
	snapshot_signals = 0;
	g_signal_connect (busy, "snapshot-applied", G_CALLBACK (on_snapshot_applied), NULL);
	received = 0;
	for (i = 0; i < 3; i++)
	{
		g_autoptr(GVariant) page = one_page (server, busy, 9, 0.0, 100.0, budget, &more);
		guint64             offset = 0;
		gsize               len = 0;

		g_assert_true (part_of (page, NULL, NULL, &offset, &total, &len));
		g_assert_cmpuint (offset, ==, received);
		received += len;
	}
	g_assert_cmpuint (snapshot_signals, ==, 0);
	voxel_blast (&server_side, -3.0, 12.0, 0.5, 70);
	voxel_blast (&server_side, 12.0, 7.0, 2.5, 71);
	for (i = 0; i < 200; i++)
	{
		voxel_side_step (&server_side, 1);
		lrg_mmo_destruction_replicator_refresh (server);
	}
	g_assert_cmpuint (voxel_differences (server_side.voxels, late_side.voxels), >, 0);
	while (snapshot_signals == 0)
	{
		g_autoptr(GVariant) page = one_page (server, busy, 9, 0.0, 100.0, budget, &more);
		guint64             offset = 0;
		guint64             part_total = 0;
		gsize               len = 0;

		g_assert_true (part_of (page, NULL, NULL, &offset, &part_total, &len));
		g_assert_cmpuint (part_total, ==, total);
		g_assert_cmpuint (offset, ==, received);
		received += len;
	}
	/* what arrived is the level as it was when the transfer started:
	 * the first joiner's, which was not sent the new shells yet */
	g_assert_cmpuint (received, ==, total);
	g_assert_cmpuint (voxel_differences (late_side.voxels, busy_side.voxels), ==, 0);
	g_assert_cmpuint (voxel_differences (server_side.voxels, busy_side.voxels), >, 0);
	g_assert_true (more);
	pump (server, busy, 9, 0.0, 100.0, budget, &stats);
	g_assert_cmpuint (stats.over_budget, ==, 0);
	g_assert_cmpuint (snapshot_signals, ==, 2);
	g_assert_cmpuint (checksum_of (server_side.world, VOXEL_ID), ==, checksum_of (busy_side.world, VOXEL_ID));
	g_assert_cmpuint (voxel_differences (server_side.voxels, busy_side.voxels), ==, 0);
	g_assert_cmpuint (lrg_voxel_world_checksum (server_side.voxels), ==, lrg_voxel_world_checksum (busy_side.voxels));
	/* and the first joiner catches up the same way */
	pump (server, late, 7, 0.0, 100.0, budget, &stats);
	g_assert_cmpuint (stats.over_budget, ==, 0);
	g_assert_cmpuint (voxel_differences (server_side.voxels, late_side.voxels), ==, 0);

	g_clear_object (&busy);
	g_clear_object (&late);
	g_clear_object (&off);
	g_clear_object (&server);
	voxel_side_clear (&busy_side);
	voxel_side_clear (&late_side);
	voxel_side_clear (&off_side);
	voxel_side_clear (&server_side);
}

/* parts_world:
 * make_world() with b0's state @pad bytes larger. */
static LrgDestructionWorld *
parts_world (guint   n,
             guint32 pad)
{
	LrgDestructionWorld *world = make_world (n);

	box_of (world, "b0")->pad = pad;
	box_of (world, "b0")->max_health = box_of (world, "b0")->health = 1.0e9;
	return world;
}

/* The bytes in flight are pinned. Events that hit the destructible
 * during the transfer do not reach the client before the last part
 * (it has no baseline they could continue), the last part gives it the
 * state the transfer started from, and then the events follow, from
 * exactly that revision. An unexplained change is followed by a newer
 * snapshot instead. */
static void
test_parts_change_during_transfer (void)
{
	g_autoptr(LrgDestructionWorld)         world = parts_world (3, 6000);
	g_autoptr(LrgDestructionWorld)         cworld = parts_world (3, 6000);
	g_autoptr(LrgMmoDestructionReplicator) server = lrg_mmo_destruction_replicator_new (world, ZONE);
	g_autoptr(LrgMmoDestructionReplica)    client = lrg_mmo_destruction_replica_new (cworld, ZONE);
	guint64                                intact = checksum_of (cworld, "b0");
	guint64                                pinned_sum;
	guint64                                pinned_revision;
	guint64                                held = 0;
	guint64                                snapshots = 0;
	guint64                                events = 0;
	gboolean                               more = TRUE;
	gboolean                               done = FALSE;
	guint                                  pages = 0;
	guint                                  round;

	/* (boxes that only change when hit: without drift tracking a hit
	 * after an unexplained change continues the run from it) */
	g_object_set (server, "split-snapshots", TRUE, "event-grace", 0u, "track-drift", FALSE, NULL);
	reads_parts (server, 1);
	hit (world, 0, 1);
	hit (world, 0, 2);
	/* an unexplained change: only a snapshot reaches this revision */
	g_assert_true (lrg_mmo_destruction_replicator_mark_changed (server, "b0"));
	pinned_sum = checksum_of (world, "b0");
	pinned_revision = lrg_mmo_destruction_replicator_get_revision (server, "b0");

	for (round = 0; round < 2; round++)
	{
		/* two parts, then the box is hit (and its neighbour) */
		while (!done)
		{
			g_autoptr(GVariant) page = one_page (server, client, 1, 0.0, 100.0, 1024, &more);
			gsize               n_updates = 0;
			gsize               k;
			guint64             revision = 0;
			guint64             offset = 0;
			guint64             total = 0;
			gsize               len = 0;

			pages++;
			g_assert_cmpuint (pages, <, 100);
			/* nothing else is sent for b0 while its snapshot is on the way */
			page_counts (page, &n_updates, NULL);
			for (k = 0; k < n_updates; k++)
			{
				const gchar *id = NULL;
				guchar       kind = 0;

				update_at (page, k, &id, &kind, NULL, NULL, NULL);
				if (strcmp (id, "b0") == 0)
					g_assert_cmpuint (kind, ==, LRG_MMO_DESTRUCTION_UPDATE_SNAPSHOT_PART);
			}
			if (!part_of (page, NULL, &revision, &offset, &total, &len))
				continue;
			g_assert_cmpuint (revision, ==, pinned_revision);
			g_assert_cmpuint (total, ==, 6040);
			if (offset + len == total)
				done = TRUE;
			else
			{
				g_assert_cmpuint (checksum_of (cworld, "b0"), ==, intact);
				g_assert_cmpuint (lrg_mmo_destruction_replica_get_revision (client, "b0"), ==, held);
				g_assert_cmpuint (lrg_mmo_destruction_replicator_get_viewer_revision (server, 1, "b0"), ==, held);
			}
			if (pages == 2 && round == 0)
			{
				hit (world, 0, 3);
				hit (world, 1, 4);
				hit (world, 0, 5);
			}
			if (pages == 2 && round == 1)
			{
				hit (world, 0, 6);
				g_assert_true (lrg_mmo_destruction_replicator_mark_changed (server, "b0"));
			}
		}
		/* the last part is in: the client holds the pinned state, not
		 * the server's of now */
		g_assert_cmpuint (checksum_of (cworld, "b0"), ==, pinned_sum);
		g_assert_cmpuint (checksum_of (world, "b0"), !=, pinned_sum);
		g_assert_cmpuint (lrg_mmo_destruction_replica_get_revision (client, "b0"), ==, pinned_revision);
		g_assert_cmpuint (lrg_mmo_destruction_replicator_get_viewer_revision (server, 1, "b0"), ==, pinned_revision);
		g_assert_true (more);
		lrg_mmo_destruction_replica_get_counters (client, NULL, &events, &snapshots, NULL);
		if (round == 0)
		{
			g_autoptr(GVariant) page = NULL;
			const gchar        *id = NULL;
			guchar              kind = 9;
			guint64             base = 0;
			gsize               n_updates = 0;
			gsize               k;
			gboolean            found = FALSE;

			/* the two hits since: as events, continuing the pinned revision */
			page = one_page (server, client, 1, 0.0, 100.0, 1024, &more);
			page_counts (page, &n_updates, NULL);
			for (k = 0; k < n_updates; k++)
			{
				update_at (page, k, &id, &kind, &base, NULL, NULL);
				if (strcmp (id, "b0") != 0)
					continue;
				found = TRUE;
				g_assert_cmpuint (kind, ==, LRG_MMO_DESTRUCTION_UPDATE_EVENTS);
				g_assert_cmpuint (base, ==, pinned_revision);
			}
			g_assert_true (found);
			g_assert_true (worlds_equal (world, cworld));
			lrg_mmo_destruction_replica_get_counters (client, NULL, &events, NULL, NULL);
			g_assert_cmpuint (events, >=, 2);

			/* second round: a new unexplained change, a new transfer,
			 * overtaken by another one */
			g_assert_true (lrg_mmo_destruction_replicator_mark_changed (server, "b0"));
			pinned_sum = checksum_of (world, "b0");
			pinned_revision = lrg_mmo_destruction_replicator_get_revision (server, "b0");
			intact = checksum_of (cworld, "b0");
			held = lrg_mmo_destruction_replica_get_revision (client, "b0");
			pages = 0;
			done = FALSE;
		}
	}
	/* the newer snapshot follows, again in parts */
	{
		PumpStats stats;
		guint64   before = snapshots;

		pump (server, client, 1, 0.0, 100.0, 1024, &stats);
		g_assert_cmpuint (stats.over_budget, ==, 0);
		lrg_mmo_destruction_replica_get_counters (client, NULL, NULL, &snapshots, NULL);
		g_assert_cmpuint (snapshots, ==, before + 1);
	}
	g_assert_true (worlds_equal (world, cworld));
}

/* A long transfer starves nobody, and nobody starves it: one box's
 * state is twenty pages big, is the viewer's focus and changes before
 * every page, and five other boxes keep changing, one of them with a
 * snapshot that needs most of a page. No page is over the budget, none
 * of the five waits more than ten pages (twice their number), and the
 * big one's snapshot arrives. */
static void
test_parts_fairness (void)
{
	g_autoptr(LrgDestructionWorld)         world = parts_world (6, 20000);
	g_autoptr(LrgDestructionWorld)         cworld = parts_world (6, 20000);
	g_autoptr(LrgMmoDestructionReplicator) server = lrg_mmo_destruction_replicator_new (world, ZONE);
	g_autoptr(LrgMmoDestructionReplica)    client = lrg_mmo_destruction_replica_new (cworld, ZONE);
	guint                                  served[6] = { 0, 0, 0, 0, 0, 0 };
	guint                                  waited[6] = { 0, 0, 0, 0, 0, 0 };
	guint                                  longest_wait = 0;
	guint                                  longest_wide = 0;
	guint                                  part_pages = 0;
	guint                                  first_done = 0;
	guint                                  round;
	guint                                  i;

	g_object_set (server, "split-snapshots", TRUE, "max-events-per-destructible", 0u, NULL);
	reads_parts (server, 1);
	lrg_mmo_destruction_replicator_set_focus (server, 1, "b0");
	/* b5's snapshot needs most of a page for itself: it only fits a page
	 * that serves the others before the part */
	box_of (world, "b5")->pad = 760;
	box_of (cworld, "b5")->pad = 760;

	for (round = 0; round < 120; round++)
	{
		g_autoptr(GVariant) page = NULL;
		gsize               n_updates = 0;
		gsize               k;

		hit (world, 0, 900 + round);
		hit (world, 1 + round % 5, 1100 + round);
		page = one_page (server, client, 1, 0.0, 100.0, 1024, NULL);
		if (part_of (page, NULL, NULL, NULL, NULL, NULL))
			part_pages++;
		page_counts (page, &n_updates, NULL);
		for (k = 0; k < n_updates; k++)
		{
			const gchar *id = NULL;
			guchar       kind = 0;

			update_at (page, k, &id, &kind, NULL, NULL, NULL);
			if (kind != LRG_MMO_DESTRUCTION_UPDATE_SNAPSHOT_PART)
				served[g_ascii_strtoull (id + 1, NULL, 10)]++;
		}
		/* how long each small box has been behind */
		for (i = 1; i < 6; i++)
		{
			g_autofree gchar *id = g_strdup_printf ("b%u", i);

			if (checksum_of (world, id) == checksum_of (cworld, id))
				waited[i] = 0;
			else
				waited[i]++;
			if (i == 5)
				longest_wide = MAX (longest_wide, waited[i]);
			else
				longest_wait = MAX (longest_wait, waited[i]);
		}
		if (first_done == 0 && lrg_mmo_destruction_replica_get_revision (client, "b0") != 0)
			first_done = round + 1;
	}
	g_test_message ("parts fairness: %u part pages of 120, first transfer done after %u pages, longest wait %u, "
	                "of the page-wide one %u", part_pages, first_done, longest_wait, longest_wide);
	/* the others: each was hit 24 times. Every second page serves the
	 * round-robin head first with the whole page, so none of the five
	 * waits longer than ten pages, the page-wide one included (measured:
	 * 3 pages for the small ones, 7 for the wide one) */
	g_assert_cmpuint (longest_wait, <=, 10);
	g_assert_cmpuint (longest_wide, <=, 10);
	for (i = 1; i < 6; i++)
		g_assert_cmpuint (served[i], >=, 12);
	/* the big one: 20040 bytes in parts of at most 861 need 24 pages
	 * alone; leaving every second page to the others first it still
	 * arrives within 60 */
	g_assert_cmpuint (first_done, >, 0);
	g_assert_cmpuint (first_done, <=, 60);
	g_assert_cmpuint (part_pages, >=, 60);
	g_assert_cmpuint (served[0], ==, 0);
}

/* What ends a transfer early: the viewer forgotten, the destructible
 * removed, the viewer out of range, split-snapshots turned off, the
 * replica reset. Nothing of it is applied, both ends drop what they
 * hold, and what follows works. */
static void
test_parts_interrupted (void)
{
	g_autoptr(LrgDestructionWorld)         world = parts_world (3, 5000);
	g_autoptr(LrgDestructionWorld)         cworld = parts_world (3, 5000);
	g_autoptr(LrgMmoDestructionReplicator) server = lrg_mmo_destruction_replicator_new (world, ZONE);
	g_autoptr(LrgMmoDestructionReplica)    client = lrg_mmo_destruction_replica_new (cworld, ZONE);
	g_autoptr(GVariant)                    kept = NULL;
	g_autoptr(GError)                      error = NULL;
	const guint64                          intact = checksum_of (cworld, "b0");
	guint64                                offset = 0;
	guint64                                received = 0;
	guint64                                sequence = 0;
	guint64                                rejected = 0;
	gsize                                  n_removals = 0;
	gboolean                               more = FALSE;
	PumpStats                              stats;
	guint                                  i;

	g_object_set (server, "split-snapshots", TRUE, "max-events-per-destructible", 0u, NULL);
	reads_parts (server, 1);
	hit (world, 0, 1);

	/* --- the viewer moves out of range and comes back --- */
	for (i = 0; i < 2; i++)
	{
		g_autoptr(GVariant) page = one_page (server, client, 1, 0.0, 30.0, 1024, &more);

		g_assert_true (part_of (page, NULL, NULL, &offset, NULL, NULL));
	}
	g_assert_cmpuint (offset, >, 0);
	{
		/* far away: no part, nothing remains for it there */
		g_autoptr(GVariant) page = one_page (server, client, 1, 5000.0, 30.0, 1024, &more);

		g_assert_false (part_of (page, NULL, NULL, NULL, NULL, NULL));
		g_assert_false (more);
		/* the client still holds what it got, applied nothing */
		g_assert_true (lrg_mmo_destruction_replica_get_transfer (client, NULL, &received, NULL));
		g_assert_cmpuint (received, >, 0);
		g_assert_cmpuint (checksum_of (cworld, "b0"), ==, intact);
	}
	{
		/* back: the transfer starts over, and the client's old parts go */
		g_autoptr(GVariant) page = one_page (server, client, 1, 0.0, 30.0, 1024, &more);
		gsize               len = 0;

		g_assert_true (part_of (page, NULL, NULL, &offset, NULL, &len));
		g_assert_cmpuint (offset, ==, 0);
		g_assert_true (lrg_mmo_destruction_replica_get_transfer (client, NULL, &received, NULL));
		g_assert_cmpuint (received, ==, len);
	}

	/* --- the server forgets the viewer mid-transfer --- */
	kept = lrg_mmo_destruction_replicator_build_page (server, 1, 0, 0, 0, 30, 1024, NULL, &error);
	g_assert_no_error (error);
	g_assert_true (part_of (kept, NULL, NULL, &offset, NULL, NULL));
	g_assert_cmpuint (offset, >, 0);
	lrg_mmo_destruction_replicator_forget (server, 1);
	g_assert_false (lrg_mmo_destruction_replicator_acknowledge (server, 1, page_counts (kept, NULL, NULL), NULL));
	/* the client starts over, as a reconnect does: its parts are gone,
	 * and the page of the old connection no longer continues anything */
	lrg_destruction_world_restore_all (cworld);
	lrg_mmo_destruction_replica_reset (client);
	g_assert_false (lrg_mmo_destruction_replica_get_transfer (client, NULL, &received, NULL));
	g_assert_cmpuint (received, ==, 0);
	lrg_mmo_destruction_replica_get_counters (client, NULL, NULL, NULL, &rejected);
	g_assert_false (lrg_mmo_destruction_replica_apply_page (client, kept, &sequence, &error));
	g_assert_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA);
	g_clear_error (&error);
	g_assert_false (lrg_mmo_destruction_replica_get_transfer (client, NULL, NULL, NULL));
	g_assert_cmpuint (checksum_of (cworld, "b0"), ==, intact);
	{
		guint64 after = 0;

		lrg_mmo_destruction_replica_get_counters (client, NULL, NULL, NULL, &after);
		g_assert_cmpuint (after, ==, rejected + 1);
	}
	/* the new connection's transfer starts at 0 and completes (the
	 * declaration went with the old connection: the host makes it again) */
	reads_parts (server, 1);
	pump (server, client, 1, 0.0, 30.0, 1024, &stats);
	g_assert_cmpuint (stats.over_budget, ==, 0);
	g_assert_true (worlds_equal (world, cworld));

	/* --- split-snapshots turned off mid-transfer: the rest of it is not
	 * sent; the snapshot goes the old way, alone in its page --- */
	hit (world, 0, 2);
	for (i = 0; i < 2; i++)
	{
		g_autoptr(GVariant) page = one_page (server, client, 1, 0.0, 30.0, 1024, &more);

		g_assert_true (part_of (page, NULL, NULL, NULL, NULL, NULL));
	}
	g_assert_true (lrg_mmo_destruction_replica_get_transfer (client, NULL, NULL, NULL));
	g_object_set (server, "split-snapshots", FALSE, NULL);
	pump (server, client, 1, 0.0, 30.0, 1024, &stats);
	g_assert_cmpuint (stats.lone_snapshots, ==, 1);
	g_assert_false (lrg_mmo_destruction_replica_get_transfer (client, NULL, NULL, NULL));
	g_assert_true (worlds_equal (world, cworld));
	g_object_set (server, "split-snapshots", TRUE, NULL);

	/* --- the destructible leaves the world mid-transfer --- */
	hit (world, 0, 3);
	for (i = 0; i < 2; i++)
	{
		g_autoptr(GVariant) page = one_page (server, client, 1, 0.0, 30.0, 1024, &more);

		g_assert_true (part_of (page, NULL, NULL, NULL, NULL, NULL));
	}
	g_assert_true (lrg_mmo_destruction_replica_get_transfer (client, NULL, NULL, NULL));
	hit (world, 1, 4);
	{
		const guint64       before = checksum_of (cworld, "b0");
		g_autoptr(GVariant) pending = NULL;
		g_autoptr(GVariant) page = NULL;

		/* (a page with the next part is already built and unacknowledged
		 * when it leaves: its acknowledgement must find nothing to advance) */
		pending = lrg_mmo_destruction_replicator_build_page (server, 1, 0, 0, 0, 30, 1024, NULL, &error);
		g_assert_no_error (error);
		g_assert_true (part_of (pending, NULL, NULL, NULL, NULL, NULL));
		g_assert_true (lrg_destruction_world_remove (world, lrg_destruction_world_lookup (world, "b0")));
		g_assert_true (lrg_mmo_destruction_replicator_remove (server, "b0"));
		g_assert_true (lrg_mmo_destruction_replica_apply_page (client, pending, &sequence, &error));
		g_assert_no_error (error);
		g_assert_true (lrg_mmo_destruction_replicator_acknowledge (server, 1, sequence, &error));
		g_assert_no_error (error);

		/* the removal, no part; the client drops its parts */
		page = one_page (server, client, 1, 0.0, 30.0, 1024, &more);
		g_assert_false (part_of (page, NULL, NULL, NULL, NULL, NULL));
		page_counts (page, NULL, &n_removals);
		g_assert_cmpuint (n_removals, ==, 1);
		g_assert_false (lrg_mmo_destruction_replica_get_transfer (client, NULL, NULL, NULL));
		g_assert_cmpuint (lrg_mmo_destruction_replica_get_revision (client, "b0"), ==, 0);
		g_assert_cmpuint (checksum_of (cworld, "b0"), ==, before);
	}
	pump (server, client, 1, 0.0, 30.0, 1024, &stats);
	g_assert_cmpuint (checksum_of (world, "b1"), ==, checksum_of (cworld, "b1"));
	g_assert_cmpuint (lrg_mmo_destruction_replicator_get_viewer_revision (server, 1, "b0"), ==, 0);

	/* --- both ends are finalized with a transfer open (valgrind) --- */
	box_of (world, "b2")->pad = 4000;
	box_of (cworld, "b2")->pad = 4000;
	hit (world, 2, 5);
	{
		g_autoptr(GVariant) page = one_page (server, client, 1, 0.0, 30.0, 1024, &more);
		g_autoptr(GVariant) pending = NULL;

		g_assert_true (part_of (page, NULL, NULL, NULL, NULL, NULL));
		g_assert_true (more);
		pending = lrg_mmo_destruction_replicator_build_page (server, 1, 0, 0, 0, 30, 1024, NULL, NULL);
		g_assert_true (lrg_mmo_destruction_replica_get_transfer (client, NULL, NULL, NULL));
	}
}

static guint parts_scenario_over;

/* parts_scenario:
 * A fixed session (hits, unexplained changes, a far and a near viewer,
 * a late joiner, small pages) with split-snapshots on or off; with
 * @big one box's state is larger than a page. Returns the pages, each
 * as its serialized bytes. */
static GPtrArray *
parts_scenario (gboolean split,
                gboolean big)
{
	g_autoptr(LrgDestructionWorld)         world = parts_world (12, big ? 3000 : 300);
	g_autoptr(LrgDestructionWorld)         cworld = parts_world (12, big ? 3000 : 300);
	g_autoptr(LrgDestructionWorld)         lworld = parts_world (12, big ? 3000 : 300);
	g_autoptr(LrgMmoDestructionReplicator) server = lrg_mmo_destruction_replicator_new (world, ZONE);
	g_autoptr(LrgMmoDestructionReplica)    client = lrg_mmo_destruction_replica_new (cworld, ZONE);
	g_autoptr(LrgMmoDestructionReplica)    late = lrg_mmo_destruction_replica_new (lworld, ZONE);
	GPtrArray                             *pages = g_ptr_array_new_with_free_func ((GDestroyNotify) g_bytes_unref);
	guint                                  round;

	g_object_set (server, "max-events-per-destructible", 4u, NULL);
	if (split)
	{
		g_object_set (server, "split-snapshots", TRUE, NULL);
		reads_parts (server, 1);
		reads_parts (server, 2);
	}
	lrg_mmo_destruction_replicator_set_focus (server, 1, "b3");
	for (round = 0; round < 200; round++)
	{
		LrgMmoDestructionReplica *replica = round % 3 == 2 && round > 60 ? late : client;
		guint64                   viewer = replica == late ? 2 : 1;
		g_autoptr(GVariant)       page = NULL;
		g_autoptr(GError)         error = NULL;
		guint64                   sequence = 0;

		hit (world, (round * 7) % 12, 2000 + round);
		if (round % 9 == 4)
			hit (world, 0, 3000 + round);
		if (round % 17 == 5)
			lrg_mmo_destruction_replicator_mark_changed (server, round % 2 ? "b0" : "b5");
		page = lrg_mmo_destruction_replicator_build_page (server, viewer, (round / 40) * 20.0, 0, 0, 60.0, 1024,
		                                                  NULL, &error);
		g_assert_no_error (error);
		if (g_variant_get_size (page) > 1024)
			parts_scenario_over++;
		g_ptr_array_add (pages, g_variant_get_data_as_bytes (page));
		/* every seventh page is lost on the way */
		if (round % 7 == 3)
			continue;
		g_assert_true (lrg_mmo_destruction_replica_apply_page (replica, page, &sequence, &error));
		g_assert_no_error (error);
		/* every eleventh acknowledgement too */
		if (round % 11 != 6)
			g_assert_true (lrg_mmo_destruction_replicator_acknowledge (server, viewer, sequence, NULL));
	}
	return pages;
}

/* Off is 0.24.0, and on changes nothing where nothing needs parts: a
 * session whose snapshots all fit a page gives the same pages, byte for
 * byte, with split-snapshots on and off; one with a state larger than a
 * page has pages over the budget off and none on. (That "off" builds
 * what 0.24.0 built is what every test above this section checks, none
 * of them changed.) */
static void
test_parts_off_is_unchanged (void)
{
	g_autoptr(GPtrArray) off = NULL;
	g_autoptr(GPtrArray) on = NULL;
	g_autoptr(GPtrArray) big_off = NULL;
	g_autoptr(GPtrArray) big_on = NULL;
	guint                version3 = 0;
	guint                i;

	parts_scenario_over = 0;
	off = parts_scenario (FALSE, FALSE);
	on = parts_scenario (TRUE, FALSE);
	g_assert_cmpuint (parts_scenario_over, ==, 0);
	g_assert_cmpuint (off->len, ==, on->len);
	for (i = 0; i < off->len; i++)
	{
		const guint8 *bytes = g_bytes_get_data (g_ptr_array_index (on, i), NULL);
		guint32       version;

		g_assert_true (g_bytes_equal (g_ptr_array_index (off, i), g_ptr_array_index (on, i)));
		/* a page's first field is its version */
		memcpy (&version, bytes, 4);
		g_assert_cmpuint (GUINT32_FROM_LE (version), ==, LRG_MMO_DESTRUCTION_PROTOCOL_VERSION);
	}

	big_off = parts_scenario (FALSE, TRUE);
	g_assert_cmpuint (parts_scenario_over, >, 0);
	parts_scenario_over = 0;
	big_on = parts_scenario (TRUE, TRUE);
	g_assert_cmpuint (parts_scenario_over, ==, 0);
	for (i = 0; i < big_off->len; i++)
	{
		guint32 version;

		memcpy (&version, g_bytes_get_data (g_ptr_array_index (big_off, i), NULL), 4);
		g_assert_cmpuint (GUINT32_FROM_LE (version), ==, LRG_MMO_DESTRUCTION_PROTOCOL_VERSION);
		memcpy (&version, g_bytes_get_data (g_ptr_array_index (big_on, i), NULL), 4);
		if (GUINT32_FROM_LE (version) == LRG_MMO_DESTRUCTION_PROTOCOL_VERSION_PARTS)
			version3++;
		else
			g_assert_cmpuint (GUINT32_FROM_LE (version), ==, LRG_MMO_DESTRUCTION_PROTOCOL_VERSION);
	}
	g_assert_cmpuint (version3, >, 0);
	/* the two runs are the same session until the first snapshot that
	 * needs parts */
	for (i = 0; i < big_off->len; i++)
		if (!g_bytes_equal (g_ptr_array_index (big_off, i), g_ptr_array_index (big_on, i)))
			break;
	g_assert_cmpuint (i, >, 0);
	g_assert_cmpuint (i, <, big_off->len);
	g_assert_cmpuint (g_bytes_get_size (g_ptr_array_index (big_off, i)), >, 1024);
}

/* expect_part_refused:
 * expect_refused(), and the open transfer is exactly as it was. */
static void
expect_part_refused (LrgMmoDestructionReplica *client,
                     GVariant                 *page)
{
	const gchar      *id = NULL;
	g_autofree gchar *id_before = NULL;
	guint64           received = 0;
	guint64           total = 0;
	guint64           received_after = 0;
	guint64           total_after = 0;
	gboolean          open = lrg_mmo_destruction_replica_get_transfer (client, &id, &received, &total);

	id_before = g_strdup (id);
	expect_refused (client, page, G_IO_ERROR_INVALID_DATA);
	g_assert_true (lrg_mmo_destruction_replica_get_transfer (client, &id, &received_after, &total_after) == open);
	g_assert_cmpstr (id, ==, id_before);
	g_assert_cmpuint (received_after, ==, received);
	g_assert_cmpuint (total_after, ==, total);
}

/* Every way a page with a snapshot part can be wrong: refused, with the
 * world, the revisions, the sequence and the open transfer unchanged.
 * Then the same snapshot, sent right, is applied. */
static void
test_parts_hostile (void)
{
	g_autoptr(LrgDestructionWorld)      world = parts_world (3, 260);
	g_autoptr(LrgDestructionWorld)      cworld = parts_world (3, 260);
	g_autoptr(LrgMmoDestructionReplica) client = lrg_mmo_destruction_replica_new (cworld, ZONE);
	g_autoptr(GBytes)                   state = NULL;
	g_autoptr(GBytes)                   other = NULL;
	g_autoptr(GError)                   error = NULL;
	const guint8                       *raw;
	const guint8                       *raw1;
	guint8                              junk[300];
	guint64                             sum;
	guint64                             junk_sum;
	guint64                             sequence = 0;
	guint64                             received = 0;
	guint64                             total = 0;
	guint64                             snapshots = 0;
	const gchar                        *open_id = NULL;
	gsize                               size = 0;
	gsize                               size1 = 0;
	const guint32                       v3 = LRG_MMO_DESTRUCTION_PROTOCOL_VERSION_PARTS;
	const guint32                       magic = LRG_MMO_DESTRUCTION_PART_MAGIC;
	guint                               limit = 0;

	/* the server's b0 and b1 after a hit each; the client's are intact */
	hit (world, 0, 1);
	hit (world, 1, 2);
	state = lrg_destructible_save_snapshot (lrg_destruction_world_lookup (world, "b0"));
	other = lrg_destructible_save_snapshot (lrg_destruction_world_lookup (world, "b1"));
	raw = g_bytes_get_data (state, &size);
	raw1 = g_bytes_get_data (other, &size1);
	g_assert_cmpuint (size, ==, 300);
	g_assert_cmpuint (size1, ==, 40);
	sum = fnv (raw, size);
	memset (junk, 0x5a, sizeof (junk));
	junk_sum = fnv (junk, sizeof (junk));
	snapshot_signals = 0;
	g_signal_connect (client, "snapshot-applied", G_CALLBACK (on_snapshot_applied), NULL);

	/* the replica's own bound: 300 bytes in parts, no more */
	g_object_set (client, "max-snapshot-bytes", 100u, "max-split-snapshot-bytes", 300u, NULL);
	g_object_get (client, "max-split-snapshot-bytes", &limit, NULL);
	g_assert_cmpuint (limit, ==, 300);

	/* --- with no transfer open --- */
	{
		/* a part in a version 2 page, and a version 3 page without one */
		g_autoptr(GVariant) p_v2 = craft_part (LRG_MMO_DESTRUCTION_PROTOCOL_VERSION, 10, "b0", 0, 5, magic, 0, 9, 0, size, sum, raw, 100);
		g_autoptr(GVariant) p_v3_snapshot = craft (v3, ZONE, 10, "b0", LRG_MMO_DESTRUCTION_UPDATE_SNAPSHOT, 0, 5, raw, 100, TRUE, NULL);
		g_autoptr(GVariant) p_v3_empty = craft (v3, ZONE, 10, NULL, 0, 0, 0, NULL, 0, TRUE, NULL);
		/* a version no replica reads (4 is a version since 0.25.1) */
		g_autoptr(GVariant) p_v5 = craft_part (v3 + 2, 10, "b0", 0, 5, magic, 0, 9, 0, size, sum, raw, 100);
		/* the header */
		g_autoptr(GVariant) p_magic = craft_part (v3, 10, "b0", 0, 5, magic + 1, 0, 9, 0, size, sum, raw, 100);
		g_autoptr(GVariant) p_flags = craft_part (v3, 10, "b0", 0, 5, magic, 1, 9, 0, size, sum, raw, 100);
		g_autoptr(GVariant) p_no_data = craft_part (v3, 10, "b0", 0, 5, magic, 0, 9, 0, size, sum, raw, 0);
		g_autoptr(GVariant) p_short = craft (v3, ZONE, 10, "b0", LRG_MMO_DESTRUCTION_UPDATE_SNAPSHOT_PART, 0, 5, raw, 39, TRUE, NULL);
		g_autoptr(GVariant) p_check = NULL;
		/* the declared size */
		g_autoptr(GVariant) p_total_0 = craft_part (v3, 10, "b0", 0, 5, magic, 0, 9, 0, 0, sum, raw, 100);
		g_autoptr(GVariant) p_total_big = craft_part (v3, 10, "b0", 0, 5, magic, 0, 9, 0, size + 1, sum, raw, 100);
		g_autoptr(GVariant) p_total_huge = craft_part (v3, 10, "b0", 0, 5, magic, 0, 9, 0, G_MAXUINT64, sum, raw, 100);
		g_autoptr(GVariant) p_past_end = craft_part (v3, 10, "b0", 0, 5, magic, 0, 9, 0, 99, sum, raw, 100);
		g_autoptr(GVariant) p_offset_end = craft_part (v3, 10, "b0", 0, 5, magic, 0, 9, size, size, sum, raw, 1);
		g_autoptr(GVariant) p_offset_wrap = craft_part (v3, 10, "b0", 0, 5, magic, 0, 9, G_MAXUINT64 - 10, size, sum, raw, 100);
		/* the revisions */
		g_autoptr(GVariant) p_base = craft_part (v3, 10, "b0", 1, 5, magic, 0, 9, 0, size, sum, raw, 100);
		g_autoptr(GVariant) p_revision_0 = craft_part (v3, 10, "b0", 0, 0, magic, 0, 9, 0, size, sum, raw, 100);
		/* the destructible */
		g_autoptr(GVariant) p_unknown = craft_part (v3, 10, "nobody", 0, 5, magic, 0, 9, 0, size, sum, raw, 100);
		/* nothing is open to continue */
		g_autoptr(GVariant) p_orphan = craft_part (v3, 10, "b0", 0, 5, magic, 0, 9, 100, size, sum, raw + 100, 100);
		/* complete in one part, but not what its checksum says, or not a
		 * state the destructible takes */
		g_autoptr(GVariant) p_one_bad_sum = craft_part (v3, 10, "b0", 0, 5, magic, 0, 9, 0, size, sum + 1, raw, size);
		g_autoptr(GVariant) p_one_junk = craft_part (v3, 10, "b0", 0, 5, magic, 0, 9, 0, sizeof (junk), junk_sum, junk, sizeof (junk));

		{
			/* a payload whose own checksum is wrong */
			guint8 payload[LRG_MMO_DESTRUCTION_PART_HEADER_BYTES + 100];
			g_autoptr(GVariant) ok = craft_part (v3, 10, "b0", 0, 5, magic, 0, 9, 0, size, sum, raw, 100);
			g_autoptr(GVariant) updates = g_variant_get_child_value (ok, 4);
			g_autoptr(GVariant) payload_v = NULL;
			gsize               n = 0;

			g_variant_get_child (updates, 0, "(&syttt@ay)", NULL, NULL, NULL, NULL, NULL, &payload_v);
			memcpy (payload, g_variant_get_fixed_array (payload_v, &n, 1), sizeof (payload));
			g_assert_cmpuint (n, ==, sizeof (payload));
			p_check = craft (v3, ZONE, 10, "b0", LRG_MMO_DESTRUCTION_UPDATE_SNAPSHOT_PART, 0, 5, payload,
			                 sizeof (payload), FALSE, NULL);
		}
		expect_part_refused (client, p_v2);
		expect_part_refused (client, p_v3_snapshot);
		expect_part_refused (client, p_v3_empty);
		expect_part_refused (client, p_v5);
		expect_part_refused (client, p_magic);
		expect_part_refused (client, p_flags);
		expect_part_refused (client, p_no_data);
		expect_part_refused (client, p_short);
		expect_part_refused (client, p_check);
		expect_part_refused (client, p_total_0);
		expect_part_refused (client, p_total_big);
		expect_part_refused (client, p_total_huge);
		expect_part_refused (client, p_past_end);
		expect_part_refused (client, p_offset_end);
		expect_part_refused (client, p_offset_wrap);
		expect_part_refused (client, p_base);
		expect_part_refused (client, p_revision_0);
		expect_refused (client, p_unknown, G_IO_ERROR_NOT_FOUND);
		expect_part_refused (client, p_orphan);
		expect_part_refused (client, p_one_bad_sum);
		/* the destructible's own loader refuses it: its error, rolled back */
		expect_refused (client, p_one_junk, -1);
		g_assert_false (lrg_mmo_destruction_replica_get_transfer (client, NULL, NULL, NULL));
	}
	{
		/* two parts in one page */
		GVariantBuilder     updates;
		g_autoptr(GVariant) one = craft_part (v3, 10, "b0", 0, 5, magic, 0, 9, 0, size, sum, raw, 100);
		g_autoptr(GVariant) two = craft_part (v3, 10, "b1", 0, 6, magic, 0, 9, 0, size1, fnv (raw1, size1), raw1, 20);
		g_autoptr(GVariant) u1 = g_variant_get_child_value (one, 4);
		g_autoptr(GVariant) u2 = g_variant_get_child_value (two, 4);
		g_autoptr(GVariant) c1 = g_variant_get_child_value (u1, 0);
		g_autoptr(GVariant) c2 = g_variant_get_child_value (u2, 0);
		g_autoptr(GVariant) page = NULL;

		g_variant_builder_init (&updates, G_VARIANT_TYPE ("a(sytttay)"));
		g_variant_builder_add_value (&updates, c1);
		g_variant_builder_add_value (&updates, c2);
		page = g_variant_ref_sink (g_variant_new ("(ustt@a(sytttay)@as)", v3, ZONE, (guint64) 10, (guint64) 0,
		                                          g_variant_builder_end (&updates),
		                                          g_variant_new_strv (NULL, 0)));
		expect_part_refused (client, page);
		g_assert_false (lrg_mmo_destruction_replica_get_transfer (client, NULL, NULL, NULL));
	}

	/* --- a transfer of b0 (revision 5, tick 9) opened by its first 100 bytes --- */
	{
		g_autoptr(GVariant) p_first = craft_part (v3, 11, "b0", 0, 5, magic, 0, 9, 0, size, sum, raw, 100);

		g_assert_true (lrg_mmo_destruction_replica_apply_page (client, p_first, &sequence, &error));
		g_assert_no_error (error);
		g_assert_cmpuint (sequence, ==, 11);
	}
	g_assert_true (lrg_mmo_destruction_replica_get_transfer (client, &open_id, &received, &total));
	g_assert_cmpstr (open_id, ==, "b0");
	g_assert_cmpuint (received, ==, 100);
	g_assert_cmpuint (total, ==, 300);
	/* kept, not applied */
	g_assert_cmpuint (lrg_mmo_destruction_replica_get_revision (client, "b0"), ==, 0);
	g_assert_cmpuint (checksum_of (cworld, "b0"), !=, checksum_of (world, "b0"));
	{
		/* out of order, overlapping, the same part again under a new sequence */
		g_autoptr(GVariant) p_gap = craft_part (v3, 12, "b0", 0, 5, magic, 0, 9, 200, size, sum, raw + 200, 100);
		g_autoptr(GVariant) p_overlap = craft_part (v3, 12, "b0", 0, 5, magic, 0, 9, 50, size, sum, raw + 50, 100);
		g_autoptr(GVariant) p_behind = craft_part (v3, 12, "b0", 0, 5, magic, 0, 9, 1, size, sum, raw + 1, 100);
		/* another revision, tick, size, checksum, destructible */
		g_autoptr(GVariant) p_revision = craft_part (v3, 12, "b0", 0, 6, magic, 0, 9, 100, size, sum, raw + 100, 100);
		g_autoptr(GVariant) p_tick = craft_part (v3, 12, "b0", 0, 5, magic, 0, 10, 100, size, sum, raw + 100, 100);
		g_autoptr(GVariant) p_total = craft_part (v3, 12, "b0", 0, 5, magic, 0, 9, 100, size - 1, sum, raw + 100, 100);
		g_autoptr(GVariant) p_sum = craft_part (v3, 12, "b0", 0, 5, magic, 0, 9, 100, size, sum + 1, raw + 100, 100);
		g_autoptr(GVariant) p_other = craft_part (v3, 12, "b1", 0, 5, magic, 0, 9, 100, size, sum, raw + 100, 100);
		/* the rest in one part, one byte of it wrong: every part passes
		 * its own checksum, the whole does not */
		g_autoptr(GVariant) p_mixed = NULL;
		/* events for a destructible this replica has no baseline for:
		 * they would continue revision 5, it holds revision 0 */
		g_autoptr(LrgDamageEvent) event = NULL;
		g_autoptr(GBytes)         record = NULL;
		g_autoptr(GVariant)       p_events = NULL;
		const gdouble             at[3] = { 0.0, 0.0, 0.0 };
		guint8                    rest[200];

		memcpy (rest, raw + 100, 200);
		rest[77] ^= 0x10;
		p_mixed = craft_part (v3, 12, "b0", 0, 5, magic, 0, 9, 100, size, sum, rest, 200);
		event = lrg_damage_event_new_explosion (at, 3.0, 50.0);
		record = lrg_damage_event_to_bytes (event);
		p_events = craft (LRG_MMO_DESTRUCTION_PROTOCOL_VERSION, ZONE, 12, "b0", LRG_MMO_DESTRUCTION_UPDATE_EVENTS, 5, 6,
		                  g_bytes_get_data (record, NULL), 128, TRUE, NULL);

		expect_part_refused (client, p_gap);
		expect_part_refused (client, p_overlap);
		expect_part_refused (client, p_behind);
		expect_part_refused (client, p_revision);
		expect_part_refused (client, p_tick);
		expect_part_refused (client, p_total);
		expect_part_refused (client, p_sum);
		expect_part_refused (client, p_other);
		expect_part_refused (client, p_mixed);
		expect_part_refused (client, p_events);
	}
	{
		/* the page already applied, sent again (its acknowledgement was
		 * lost): nothing is kept twice */
		g_autoptr(GVariant) p_first = craft_part (v3, 11, "b0", 0, 5, magic, 0, 9, 0, size, sum, raw, 100);

		g_assert_true (lrg_mmo_destruction_replica_apply_page (client, p_first, &sequence, &error));
		g_assert_cmpuint (sequence, ==, 11);
		g_assert_true (lrg_mmo_destruction_replica_get_transfer (client, NULL, &received, NULL));
		g_assert_cmpuint (received, ==, 100);
	}
	{
		/* a first part of another destructible: the server gave the open
		 * transfer up. One transfer is open at a time */
		g_autoptr(GVariant) p_b1 = craft_part (v3, 13, "b1", 0, 7, magic, 0, 9, 0, size1, fnv (raw1, size1), raw1, 25);
		g_autoptr(GVariant) p_b0_rest = craft_part (v3, 14, "b0", 0, 5, magic, 0, 9, 100, size, sum, raw + 100, 200);

		g_assert_true (lrg_mmo_destruction_replica_apply_page (client, p_b1, &sequence, &error));
		g_assert_no_error (error);
		g_assert_true (lrg_mmo_destruction_replica_get_transfer (client, &open_id, &received, &total));
		g_assert_cmpstr (open_id, ==, "b1");
		g_assert_cmpuint (received, ==, 25);
		g_assert_cmpuint (total, ==, size1);
		/* b0's rest no longer continues anything */
		expect_part_refused (client, p_b0_rest);
	}
	{
		/* a removal of the destructible drops its parts */
		g_autoptr(GVariant) p_removed = craft (LRG_MMO_DESTRUCTION_PROTOCOL_VERSION, ZONE, 15, NULL, 0, 0, 0, NULL, 0, TRUE, "b1");

		g_assert_true (lrg_mmo_destruction_replica_apply_page (client, p_removed, &sequence, &error));
		g_assert_no_error (error);
		g_assert_false (lrg_mmo_destruction_replica_get_transfer (client, NULL, NULL, NULL));
	}

	/* --- the same snapshot, sent right: three parts, then it is b0's state --- */
	{
		g_autoptr(GVariant) p1 = craft_part (v3, 20, "b0", 0, 5, magic, 0, 9, 0, size, sum, raw, 100);
		g_autoptr(GVariant) p2 = craft_part (v3, 21, "b0", 0, 5, magic, 0, 9, 100, size, sum, raw + 100, 150);
		g_autoptr(GVariant) p3 = craft_part (v3, 22, "b0", 0, 5, magic, 0, 9, 250, size, sum, raw + 250, 50);
		g_autoptr(GVariant) p3_again = craft_part (v3, 23, "b0", 0, 5, magic, 0, 9, 250, size, sum, raw + 250, 50);
		g_autoptr(GVariant) p_restart = craft_part (v3, 24, "b0", 0, 5, magic, 0, 9, 0, size, sum, raw, 100);

		g_assert_true (lrg_mmo_destruction_replica_apply_page (client, p1, &sequence, &error));
		g_assert_true (lrg_mmo_destruction_replica_apply_page (client, p2, &sequence, &error));
		g_assert_cmpuint (snapshot_signals, ==, 0);
		g_assert_cmpuint (checksum_of (cworld, "b0"), !=, checksum_of (world, "b0"));
		g_assert_true (lrg_mmo_destruction_replica_apply_page (client, p3, &sequence, &error));
		g_assert_no_error (error);
		g_assert_cmpuint (sequence, ==, 22);
		g_assert_cmpuint (snapshot_signals, ==, 1);
		g_assert_cmpuint (checksum_of (cworld, "b0"), ==, checksum_of (world, "b0"));
		g_assert_cmpuint (lrg_mmo_destruction_replica_get_revision (client, "b0"), ==, 5);
		g_assert_false (lrg_mmo_destruction_replica_get_transfer (client, NULL, NULL, NULL));
		lrg_mmo_destruction_replica_get_counters (client, NULL, NULL, &snapshots, NULL);
		g_assert_cmpuint (snapshots, ==, 1);
		/* after it: its last part again, or the same snapshot from the
		 * start, is not newer than what the replica holds */
		expect_part_refused (client, p3_again);
		expect_part_refused (client, p_restart);
	}
	{
		/* a whole snapshot of a destructible ends a transfer of it */
		g_autoptr(GVariant) p1 = craft_part (v3, 30, "b1", 0, 8, magic, 0, 9, 0, size1, fnv (raw1, size1), raw1, 20);
		g_autoptr(GVariant) p_whole = craft (LRG_MMO_DESTRUCTION_PROTOCOL_VERSION, ZONE, 31, "b1", LRG_MMO_DESTRUCTION_UPDATE_SNAPSHOT, 0, 9, raw1, size1, TRUE, NULL);

		g_assert_cmpuint (size1, <=, 100);
		g_assert_true (lrg_mmo_destruction_replica_apply_page (client, p1, &sequence, &error));
		g_assert_true (lrg_mmo_destruction_replica_get_transfer (client, NULL, NULL, NULL));
		g_assert_true (lrg_mmo_destruction_replica_apply_page (client, p_whole, &sequence, &error));
		g_assert_no_error (error);
		g_assert_false (lrg_mmo_destruction_replica_get_transfer (client, NULL, NULL, NULL));
		g_assert_cmpuint (checksum_of (cworld, "b1"), ==, checksum_of (world, "b1"));
	}
}

/* The session of the determinism and fuzz tests (random damage, steps,
 * restores, removals, viewers that move, join late, drop and come back,
 * lost pages, lost acknowledgements, over boxes and a voxel hedge) with
 * split-snapshots on and nothing over 300 bytes sent whole: every
 * session ends in equal worlds and equal voxels, no page is over the
 * budget, and the same session twice gives the same pages. */
static void
test_parts_fuzz (void)
{
	guint   sessions = 40;
	guint64 a;
	guint64 b;
	guint64 off;
	guint   i;

	if (g_getenv ("LRG_TEST_FUZZ_ROUNDS") != NULL)
		sessions = (guint) g_ascii_strtoull (g_getenv ("LRG_TEST_FUZZ_ROUNDS"), NULL, 10);
	else if (g_getenv ("LRG_TEST_MEMCHECK") != NULL)
		sessions = 4;
	off = run_session (1234, 600);
	session_split = TRUE;
	session_part_pages = 0;
	a = run_session (1234, 600);
	b = run_session (1234, 600);
	g_assert_cmpuint (a, ==, b);
	g_assert_cmpuint (a, !=, off);
	for (i = 0; i < sessions; i++)
		run_session (9000 + i, 800);
	session_split = FALSE;
	g_test_message ("parts fuzz: %u pages carried a part", session_part_pages);
	g_assert_cmpuint (session_part_pages, >, 10 * sessions);
}

/* A replica as 0.24.0 had it refuses the pages that carry a part and
 * misreads none: what it checked is the version number, then the update
 * kind. The pages of a transfer are version 3 and their update is kind
 * 2, in the layout 0.24.0 knew; pages without a part are version 2. */
static void
test_parts_old_replica (void)
{
	g_autoptr(LrgDestructionWorld)         world = parts_world (2, 3000);
	g_autoptr(LrgDestructionWorld)         cworld = parts_world (2, 3000);
	g_autoptr(LrgMmoDestructionReplicator) server = lrg_mmo_destruction_replicator_new (world, ZONE);
	g_autoptr(LrgMmoDestructionReplica)    client = lrg_mmo_destruction_replica_new (cworld, ZONE);
	g_autoptr(GVariant)                    page = NULL;
	g_autoptr(GVariant)                    as_v2 = NULL;
	g_autoptr(GVariant)                    updates = NULL;
	g_autoptr(GVariant)                    removals = NULL;
	g_autoptr(GError)                      error = NULL;
	const gchar                           *zone = NULL;
	guint32                                version = 0;
	guint64                                sequence = 0;
	guint64                                tick = 0;
	guchar                                 kind = 0;

	g_assert_cmpuint (LRG_MMO_DESTRUCTION_PROTOCOL_VERSION, ==, 2);
	g_assert_cmpuint (LRG_MMO_DESTRUCTION_PROTOCOL_VERSION_PARTS, ==, 3);
	g_assert_cmpuint (LRG_MMO_DESTRUCTION_UPDATE_SNAPSHOT_PART, ==, 2);
	g_object_set (server, "split-snapshots", TRUE, "max-events-per-destructible", 0u, NULL);
	reads_parts (server, 1);
	hit (world, 0, 1);
	page = lrg_mmo_destruction_replicator_build_page (server, 1, 0, 0, 0, 30, 1024, NULL, &error);
	g_assert_no_error (error);
	/* the page type did not change, the version did, the kind is new */
	g_assert_true (g_variant_is_of_type (page, G_VARIANT_TYPE ("(ustta(sytttay)as)")));
	g_variant_get (page, "(u&stt@a(sytttay)@as)", &version, &zone, &sequence, &tick, &updates, &removals);
	g_assert_cmpuint (version, ==, 3);
	g_assert_cmpuint (g_variant_n_children (updates), ==, 1);
	update_at (page, 0, NULL, &kind, NULL, NULL, NULL);
	g_assert_cmpuint (kind, ==, 2);
	/* and even with the version an old replica accepts, the kind is one
	 * it refuses (as this one does: a part belongs in a version 3 page) */
	as_v2 = g_variant_ref_sink (g_variant_new ("(ustt@a(sytttay)@as)", (guint32) 2, zone, sequence, tick, updates,
	                                           removals));
	expect_refused (client, as_v2, G_IO_ERROR_INVALID_DATA);
}

/* ==========================================================================
 * 0.25.1: negotiation, resume, several transfers at once
 * ========================================================================== */

/* one snapshot part of a page */
typedef struct
{
	const gchar *id;                  /* owned by the page */
	guint64      revision;
	guint64      tick;
	guint64      offset;
	guint64      total;
	guint64      checksum;
	guint32      slot;
	gsize        len;
} PartInfo;

/* parts_in:
 * The snapshot parts a page carries, in page order (at most @max are
 * stored; all are counted). Checks the rule for the page's version: no
 * part, version 2; one part in slot 0, version 3 (the 0.24.1 page);
 * several parts or a part in another slot, version 4. */
static guint
parts_in (GVariant *page,
          PartInfo *out,
          guint     max)
{
	g_autoptr(GVariant) updates = g_variant_get_child_value (page, 4);
	gsize               n = g_variant_n_children (updates);
	guint               parts = 0;
	gboolean            beyond = FALSE;
	gsize               i;

	for (i = 0; i < n; i++)
	{
		g_autoptr(GVariant) payload = NULL;
		const gchar        *id = NULL;
		const guint8       *data;
		guchar              kind = 0;
		guint64             base = 0;
		guint64             revision = 0;
		guint64             check = 0;
		guint64             field;
		guint32             word;
		gsize               size;

		g_variant_get_child (updates, i, "(&syttt@ay)", &id, &kind, &base, &revision, &check, &payload);
		if (kind != LRG_MMO_DESTRUCTION_UPDATE_SNAPSHOT_PART)
			continue;
		data = g_variant_get_fixed_array (payload, &size, 1);
		g_assert_cmpuint (size, >, LRG_MMO_DESTRUCTION_PART_HEADER_BYTES);
		g_assert_cmpuint (base, ==, 0);
		g_assert_cmpuint (check, ==, fnv (data, size));
		memcpy (&word, data, 4);
		g_assert_cmpuint (GUINT32_FROM_LE (word), ==, LRG_MMO_DESTRUCTION_PART_MAGIC);
		memcpy (&word, data + 4, 4);
		if (GUINT32_FROM_LE (word) != 0)
			beyond = TRUE;
		if (parts < max)
		{
			out[parts].id = id;
			out[parts].revision = revision;
			out[parts].slot = GUINT32_FROM_LE (word);
			memcpy (&field, data + 8, 8);
			out[parts].tick = GUINT64_FROM_LE (field);
			memcpy (&field, data + 16, 8);
			out[parts].offset = GUINT64_FROM_LE (field);
			memcpy (&field, data + 24, 8);
			out[parts].total = GUINT64_FROM_LE (field);
			memcpy (&field, data + 32, 8);
			out[parts].checksum = GUINT64_FROM_LE (field);
			out[parts].len = size - LRG_MMO_DESTRUCTION_PART_HEADER_BYTES;
		}
		parts++;
	}
	g_assert_cmpuint (page_version (page), ==,
	                  parts == 0 ? LRG_MMO_DESTRUCTION_PROTOCOL_VERSION
	                  : parts > 1 || beyond ? LRG_MMO_DESTRUCTION_PROTOCOL_VERSION_TRANSFERS
	                  : LRG_MMO_DESTRUCTION_PROTOCOL_VERSION_PARTS);
	return parts;
}

/* hello:
 * What a host does when a 0.25.1 client connects: the client's replica
 * says which pages it reads and how many transfers it keeps, and the
 * server is told. */
static void
hello (LrgMmoDestructionReplicator *server,
       LrgMmoDestructionReplica    *client,
       guint64                      viewer)
{
	guint max = 0;

	g_object_get (client, "max-open-transfers", &max, NULL);
	lrg_mmo_destruction_replicator_set_viewer_protocol (server, viewer,
	                                                    lrg_mmo_destruction_replica_get_protocol_version (client), max);
}

/* snapshots_equal:
 * Whether a destructible's snapshot block is the same bytes in both
 * worlds. */
static gboolean
snapshots_equal (LrgDestructionWorld *a,
                 LrgDestructionWorld *b,
                 const gchar         *id)
{
	g_autoptr(GBytes) sa = lrg_destructible_save_snapshot (lrg_destruction_world_lookup (a, id));
	g_autoptr(GBytes) sb = lrg_destructible_save_snapshot (lrg_destruction_world_lookup (b, id));

	return g_bytes_equal (sa, sb);
}

/* negotiation_session:
 * Two replicators watch one world, @plain with split-snapshots off and
 * @split with it on, and serve viewers 1 to 3 in the same order over
 * 1 KiB pages while boxes are hit: b0's state is larger than a page, b1's
 * larger than max-snapshot-bytes. Viewers 1 and 3 are old clients on
 * both servers (their hosts declared nothing, or "version 2"); their
 * pages from @split are applied to @old_client (viewer 1's) and must
 * never carry a part. With @new_client viewer 2 is a 0.25.1 client on
 * @split, declared from its replica, and gets its pages; without, it is
 * an old client too, and then every page of @split must be, byte for
 * byte, the page @plain builds. Returns through the counters what was
 * seen. */
static void
negotiation_session (LrgDestructionWorld         *world,
                     LrgMmoDestructionReplicator *plain,
                     LrgMmoDestructionReplicator *split,
                     LrgMmoDestructionReplica    *old_client,
                     LrgMmoDestructionReplica    *new_client,
                     guint                       *compared,
                     guint                       *lone,
                     guint                       *part_pages)
{
	g_autoptr(GError) error = NULL;
	guint             round;
	guint             v;

	*compared = 0;
	*lone = 0;
	*part_pages = 0;
	for (round = 0; round < 240; round++)
	{
		hit (world, (round * 3) % 5, 100 + round);
		if (round % 6 == 0)
			hit (world, 0, 5000 + round);
		if (round % 13 == 7)
		{
			lrg_mmo_destruction_replicator_mark_changed (plain, round % 2 ? "b0" : "b1");
			lrg_mmo_destruction_replicator_mark_changed (split, round % 2 ? "b0" : "b1");
		}
		for (v = 1; v <= 3; v++)
		{
			g_autoptr(GVariant) p_plain = NULL;
			g_autoptr(GVariant) p_split = NULL;
			PartInfo            part;
			guint               n_parts;
			guint64             sequence = 0;

			p_plain = lrg_mmo_destruction_replicator_build_page (plain, v, 0, 0, 0, 100, 1024, NULL, &error);
			g_assert_no_error (error);
			p_split = lrg_mmo_destruction_replicator_build_page (split, v, 0, 0, 0, 100, 1024, NULL, &error);
			g_assert_no_error (error);
			n_parts = parts_in (p_split, &part, 1);
			if (v != 2 || new_client == NULL)
			{
				/* an old client's page: never a part, never another
				 * version, and the lone snapshot where it is due */
				g_assert_cmpuint (n_parts, ==, 0);
				g_assert_cmpuint (page_version (p_split), ==, LRG_MMO_DESTRUCTION_PROTOCOL_VERSION);
				if (g_variant_get_size (p_split) > 1024)
					(*lone)++;
				if (new_client == NULL)
				{
					/* with old clients only: the bytes a server without
					 * the property builds */
					g_autoptr(GBytes) a = g_variant_get_data_as_bytes (p_plain);
					g_autoptr(GBytes) b = g_variant_get_data_as_bytes (p_split);

					g_assert_true (g_bytes_equal (a, b));
					(*compared)++;
				}
			}
			else
			{
				g_assert_cmpuint (g_variant_get_size (p_split), <=, 1024);
				*part_pages += n_parts;
			}
			/* a page in seven to an old client is lost; the others are
			 * applied (viewer 1, and a new viewer 2, have a client
			 * here) and acknowledged, each server its own page */
			if ((v != 2 || new_client == NULL) && (round + v) % 7 == 3)
				continue;
			if (v == 1)
				g_assert_true (lrg_mmo_destruction_replica_apply_page (old_client, p_split, &sequence, &error));
			else if (v == 2 && new_client != NULL)
				g_assert_true (lrg_mmo_destruction_replica_apply_page (new_client, p_split, &sequence, &error));
			g_assert_no_error (error);
			g_assert_true (lrg_mmo_destruction_replicator_acknowledge (plain, v, page_counts (p_plain, NULL, NULL), NULL));
			g_assert_true (lrg_mmo_destruction_replicator_acknowledge (split, v, page_counts (p_split, NULL, NULL), NULL));
		}
	}
}

/* The gap this closes: split-snapshots on while old and new clients are
 * connected. A viewer nothing was declared for, or "version 2", is
 * served as by a server with the property off: with only such viewers
 * the two servers build the same bytes, page for page. With a 0.25.1
 * client among them, declared from its replica, the old clients still
 * get no part and no other version (and their lone snapshots), while
 * the new one gets parts within the budget and also the state that is
 * too large to send whole. */
static void
test_negotiation_mixed (void)
{
	guint mode;

	g_assert_cmpuint (LRG_MMO_DESTRUCTION_PROTOCOL_VERSION_TRANSFERS, ==, 4);
	for (mode = 0; mode < 2; mode++)
	{
		g_autoptr(LrgDestructionWorld)         world = parts_world (5, 3000);
		g_autoptr(LrgDestructionWorld)         old_world = parts_world (5, 3000);
		g_autoptr(LrgDestructionWorld)         new_world = parts_world (5, 3000);
		g_autoptr(LrgMmoDestructionReplicator) plain = NULL;
		g_autoptr(LrgMmoDestructionReplicator) split = NULL;
		g_autoptr(LrgMmoDestructionReplica)    old_client = lrg_mmo_destruction_replica_new (old_world, ZONE);
		g_autoptr(LrgMmoDestructionReplica)    new_client = lrg_mmo_destruction_replica_new (new_world, ZONE);
		guint                                  compared = 0;
		guint                                  lone = 0;
		guint                                  part_pages = 0;
		PumpStats                              stats;

		/* b1: larger than max-snapshot-bytes, so only parts can carry it */
		box_of (world, "b1")->pad = box_of (old_world, "b1")->pad = box_of (new_world, "b1")->pad = 9000;
		plain = lrg_mmo_destruction_replicator_new (world, ZONE);
		split = lrg_mmo_destruction_replicator_new (world, ZONE);
		g_object_set (plain, "max-events-per-destructible", 4u, "max-snapshot-bytes", 8000u, NULL);
		g_object_set (split, "max-events-per-destructible", 4u, "max-snapshot-bytes", 8000u, "split-snapshots", TRUE,
		              NULL);
		/* the highest version a 0.25.1 replica reads */
		g_assert_cmpuint (lrg_mmo_destruction_replica_get_protocol_version (new_client), ==, 4);
		lrg_mmo_destruction_replicator_set_viewer_protocol (split, 3, LRG_MMO_DESTRUCTION_PROTOCOL_VERSION, 0);
		/* a declaration on the server without the property changes nothing */
		lrg_mmo_destruction_replicator_set_viewer_protocol (plain, 1, 4, 8);
		if (mode == 1)
			hello (split, new_client, 2);

		negotiation_session (world, plain, split, old_client, mode == 1 ? new_client : NULL, &compared, &lone,
		                     &part_pages);
		/* the old clients did get lone snapshots over the budget */
		g_assert_cmpuint (lone, >, 0);
		if (mode == 0)
		{
			g_assert_cmpuint (compared, ==, 720);
			g_assert_cmpuint (part_pages, ==, 0);
		}
		else
			g_assert_cmpuint (part_pages, >, 20);

		/* drained: an old client holds everything but the state no whole
		 * snapshot may carry, as without the property */
		pump (split, old_client, 1, 0.0, 100.0, 1024, &stats);
		g_assert_cmpuint (checksum_of (world, "b0"), ==, checksum_of (old_world, "b0"));
		g_assert_cmpuint (checksum_of (world, "b2"), ==, checksum_of (old_world, "b2"));
		g_assert_cmpuint (checksum_of (world, "b1"), !=, checksum_of (old_world, "b1"));
		g_assert_false (lrg_mmo_destruction_replica_get_transfer (old_client, NULL, NULL, NULL));
		if (mode == 0)
			continue;

		/* the new client holds everything, and no page was over the budget */
		pump (split, new_client, 2, 0.0, 100.0, 1024, &stats);
		g_assert_cmpuint (stats.over_budget, ==, 0);
		g_assert_true (worlds_equal (world, new_world));

		/* a declaration taken back mid-transfer ends the transfer: no
		 * part follows, and nothing was applied. Made again, the
		 * transfer starts over and completes */
		lrg_mmo_destruction_replicator_mark_changed (split, "b1");
		{
			g_autoptr(GVariant) page = one_page (split, new_client, 2, 0.0, 100.0, 1024, NULL);
			PartInfo            part;
			guint64             before = checksum_of (new_world, "b1");

			g_assert_cmpuint (parts_in (page, &part, 1), ==, 1);
			g_assert_cmpuint (part.offset, ==, 0);
			g_clear_pointer (&page, g_variant_unref);
			lrg_mmo_destruction_replicator_set_viewer_protocol (split, 2, LRG_MMO_DESTRUCTION_PROTOCOL_VERSION, 1);
			page = one_page (split, new_client, 2, 0.0, 100.0, 1024, NULL);
			g_assert_cmpuint (parts_in (page, &part, 1), ==, 0);
			g_assert_cmpuint (checksum_of (new_world, "b1"), ==, before);
			g_clear_pointer (&page, g_variant_unref);
			hello (split, new_client, 2);
			page = one_page (split, new_client, 2, 0.0, 100.0, 1024, NULL);
			g_assert_cmpuint (parts_in (page, &part, 1), ==, 1);
			g_assert_cmpuint (part.offset, ==, 0);
		}
		pump (split, new_client, 2, 0.0, 100.0, 1024, &stats);
		g_assert_cmpuint (stats.over_budget, ==, 0);
		g_assert_true (worlds_equal (world, new_world));
	}
}

/* what a resume scenario holds */
typedef struct
{
	LrgDestructionWorld         *world;
	LrgDestructionWorld         *cworld;
	LrgMmoDestructionReplicator *server;
	LrgMmoDestructionReplica    *client;
	GBytes                      *source;     /* the server's snapshot of b0 when the transfer started */
	guint64                      intact;     /* the client's b0 before anything */
	/* what the client reports of its open transfer when the line drops */
	gchar                       *id;
	guint64                      revision;
	guint64                      tick;
	guint64                      received;
	guint64                      total;
	guint64                      checksum;
} Resume;

#define RESUME_PAD (20000)

/* resume_begin:
 * A transfer of a 20 KiB snapshot that loses its connection after
 * @pages pages: the server stepped in between (the tick moved on), an
 * unacknowledged page is lost, the server forgets the viewer. The
 * client then does what a reconnecting client does with @keep: it reads
 * what it holds, puts its world back and resets, keeping its parts or
 * not. */
static void
resume_begin (Resume   *r,
              guint     pages,
              gboolean  keep)
{
	g_autoptr(GVariant) lost = NULL;
	g_autoptr(GError)   error = NULL;
	const gchar        *id = NULL;
	guint               i;

	memset (r, 0, sizeof (*r));
	r->world = parts_world (3, RESUME_PAD);
	r->cworld = parts_world (3, RESUME_PAD);
	r->server = lrg_mmo_destruction_replicator_new (r->world, ZONE);
	r->client = lrg_mmo_destruction_replica_new (r->cworld, ZONE);
	r->intact = checksum_of (r->cworld, "b0");
	g_object_set (r->server, "split-snapshots", TRUE, "max-events-per-destructible", 0u, NULL);
	hello (r->server, r->client, 1);
	hit (r->world, 0, 1);
	r->source = lrg_destructible_save_snapshot (lrg_destruction_world_lookup (r->world, "b0"));
	for (i = 0; i < pages; i++)
	{
		g_autoptr(GVariant) page = one_page (r->server, r->client, 1, 0.0, 30.0, 1024, NULL);
		PartInfo            part;

		g_assert_cmpuint (parts_in (page, &part, 1), ==, 1);
		/* the world goes on while the transfer runs */
		lrg_destruction_world_step (r->world, 1.0 / 60.0);
	}
	/* one more page leaves and never arrives */
	lost = lrg_mmo_destruction_replicator_build_page (r->server, 1, 0, 0, 0, 30, 1024, NULL, &error);
	g_assert_no_error (error);
	lrg_mmo_destruction_replicator_forget (r->server, 1);

	g_assert_cmpuint (lrg_mmo_destruction_replica_get_n_transfers (r->client), ==, 1);
	g_assert_true (lrg_mmo_destruction_replica_get_transfer_info (r->client, 0, &id, &r->revision, &r->tick,
	                                                              &r->received, &r->total, &r->checksum));
	r->id = g_strdup (id);
	g_assert_cmpstr (r->id, ==, "b0");
	g_assert_cmpuint (r->total, ==, g_bytes_get_size (r->source));
	g_assert_cmpuint (r->checksum, ==, fnv (g_bytes_get_data (r->source, NULL), g_bytes_get_size (r->source)));
	g_assert_cmpuint (r->received, >, 0);
	g_assert_cmpuint (r->received, <, r->total);
	lrg_destruction_world_restore_all (r->cworld);
	if (keep)
	{
		guint64 received = 0;

		lrg_mmo_destruction_replica_reset_keeping_transfers (r->client);
		/* the revisions and the sequence are gone, the parts are not */
		g_assert_cmpuint (lrg_mmo_destruction_replica_get_last_sequence (r->client), ==, 0);
		g_assert_true (lrg_mmo_destruction_replica_get_transfer (r->client, &id, &received, NULL));
		g_assert_cmpstr (id, ==, "b0");
		g_assert_cmpuint (received, ==, r->received);
	}
	else
	{
		lrg_mmo_destruction_replica_reset (r->client);
		g_assert_cmpuint (lrg_mmo_destruction_replica_get_n_transfers (r->client), ==, 0);
	}
	g_assert_cmpuint (checksum_of (r->cworld, "b0"), ==, r->intact);
	/* the new connection's hello */
	hello (r->server, r->client, 1);
}

static void
resume_end (Resume *r)
{
	g_clear_object (&r->server);
	g_clear_object (&r->client);
	g_clear_object (&r->world);
	g_clear_object (&r->cworld);
	g_clear_pointer (&r->source, g_bytes_unref);
	g_clear_pointer (&r->id, g_free);
}

/* resume_drain:
 * Pages until the transfer is through: returns the snapshot bytes the
 * parts carried, and through @first_offset where the first part was.
 * Nothing is applied before the last part. */
static guint64
resume_drain (Resume  *r,
              guint64 *first_offset)
{
	guint64 sent = 0;
	guint   guard;

	*first_offset = G_MAXUINT64;
	for (guard = 0; guard < 200; guard++)
	{
		g_autoptr(GVariant) page = one_page (r->server, r->client, 1, 0.0, 30.0, 1024, NULL);
		PartInfo            part;

		if (parts_in (page, &part, 1) == 0)
			break;
		if (*first_offset == G_MAXUINT64)
			*first_offset = part.offset;
		sent += part.len;
		if (part.offset + part.len == part.total)
			break;
		g_assert_cmpuint (checksum_of (r->cworld, "b0"), ==, r->intact);
	}
	g_assert_cmpuint (guard, <, 200);
	return sent;
}

/* The gap this closes: a transfer that ends early goes on where the
 * client stands instead of at zero, when the server still holds the
 * snapshot it was sending; and a claim that is stale, wrong or a lie
 * never puts a wrong state on the client. */
static void
test_parts_resume (void)
{
	static const guint cuts[] = { 1, 2, 5, 11, 19 };
	Resume             r;
	guint64            first = 0;
	guint64            sent;
	guint              c;

	/* --- resumed at several offsets: only the missing bytes travel --- */
	for (c = 0; c < G_N_ELEMENTS (cuts); c++)
	{
		guint64 snapshots_before = 0;
		guint64 snapshots_after = 0;
		guint64 encodings_before = 0;
		guint64 encodings_after = 0;

		resume_begin (&r, cuts[c], TRUE);
		lrg_mmo_destruction_replicator_get_counters (r.server, NULL, NULL, &snapshots_before, &encodings_before, NULL);
		g_assert_true (lrg_mmo_destruction_replicator_resume_transfer (r.server, 1, r.id, r.revision, r.tick, r.total,
		                                                               r.checksum, r.received));
		sent = resume_drain (&r, &first);
		g_assert_cmpuint (first, ==, r.received);
		g_assert_cmpuint (sent, ==, r.total - r.received);
		/* the block the client loaded is the server's, byte for byte */
		g_assert_cmpuint (checksum_of (r.cworld, "b0"), ==, checksum_of (r.world, "b0"));
		{
			g_autoptr(GBytes) loaded = lrg_destructible_save_snapshot (lrg_destruction_world_lookup (r.cworld, "b0"));

			g_assert_true (g_bytes_equal (loaded, r.source));
		}
		g_assert_cmpuint (lrg_mmo_destruction_replica_get_n_transfers (r.client), ==, 0);
		g_assert_cmpuint (lrg_mmo_destruction_replicator_get_viewer_revision (r.server, 1, "b0"), ==, r.revision);
		/* neither counted nor serialized a second time */
		lrg_mmo_destruction_replicator_get_counters (r.server, NULL, NULL, &snapshots_after, &encodings_after, NULL);
		g_assert_cmpuint (snapshots_after, ==, snapshots_before);
		g_assert_cmpuint (encodings_after, ==, encodings_before);
		resume_end (&r);
	}

	/* --- another viewer started a transfer of the same state at a later
	 * tick in between: both can go on, each under its own tick --- */
	{
		g_autoptr(LrgDestructionWorld)      world2 = parts_world (3, RESUME_PAD);
		g_autoptr(LrgMmoDestructionReplica) client2 = lrg_mmo_destruction_replica_new (world2, ZONE);
		guint64                             tick2 = 0;
		guint64                             received2 = 0;
		guint64                             revision2 = 0;
		guint                               i;

		resume_begin (&r, 4, TRUE);
		hello (r.server, client2, 2);
		for (i = 0; i < 3; i++)
			g_variant_unref (one_page (r.server, client2, 2, 0.0, 30.0, 1024, NULL));
		g_assert_true (lrg_mmo_destruction_replica_get_transfer_info (client2, 0, NULL, &revision2, &tick2, &received2,
		                                                              NULL, NULL));
		g_assert_cmpuint (tick2, >, r.tick);
		g_assert_cmpuint (revision2, ==, r.revision);
		lrg_mmo_destruction_replicator_forget (r.server, 2);
		lrg_mmo_destruction_replica_reset_keeping_transfers (client2);
		hello (r.server, client2, 2);
		g_assert_true (lrg_mmo_destruction_replicator_resume_transfer (r.server, 2, "b0", revision2, tick2, r.total,
		                                                               r.checksum, received2));
		g_assert_true (lrg_mmo_destruction_replicator_resume_transfer (r.server, 1, r.id, r.revision, r.tick, r.total,
		                                                               r.checksum, r.received));
		sent = resume_drain (&r, &first);
		g_assert_cmpuint (first, ==, r.received);
		g_assert_cmpuint (sent, ==, r.total - r.received);
		g_assert_true (snapshots_equal (r.world, r.cworld, "b0"));
		{
			g_autoptr(GVariant) page = one_page (r.server, client2, 2, 0.0, 30.0, 1024, NULL);
			PartInfo            part;
			PumpStats           stats;

			g_assert_cmpuint (parts_in (page, &part, 1), ==, 1);
			g_assert_cmpuint (part.offset, ==, received2);
			g_assert_cmpuint (part.tick, ==, tick2);
			pump (r.server, client2, 2, 0.0, 30.0, 1024, &stats);
			g_assert_true (snapshots_equal (r.world, world2, "b0"));
		}
		resume_end (&r);
	}

	/* --- claims that are not kept: the transfer starts at 0 --- */
	resume_begin (&r, 5, TRUE);
	/* another snapshot than the one the server holds */
	g_assert_false (lrg_mmo_destruction_replicator_resume_transfer (r.server, 1, r.id, r.revision + 1, r.tick, r.total,
	                                                                r.checksum, r.received));
	g_assert_false (lrg_mmo_destruction_replicator_resume_transfer (r.server, 1, r.id, r.revision, r.tick + 1000, r.total,
	                                                                r.checksum, r.received));
	g_assert_false (lrg_mmo_destruction_replicator_resume_transfer (r.server, 1, r.id, r.revision, r.tick, r.total - 1,
	                                                                r.checksum, r.received));
	g_assert_false (lrg_mmo_destruction_replicator_resume_transfer (r.server, 1, r.id, r.revision, r.tick, r.total,
	                                                                r.checksum ^ 1, r.received));
	/* no place inside it */
	g_assert_false (lrg_mmo_destruction_replicator_resume_transfer (r.server, 1, r.id, r.revision, r.tick, r.total,
	                                                                r.checksum, 0));
	g_assert_false (lrg_mmo_destruction_replicator_resume_transfer (r.server, 1, r.id, r.revision, r.tick, r.total,
	                                                                r.checksum, r.total));
	g_assert_false (lrg_mmo_destruction_replicator_resume_transfer (r.server, 1, r.id, r.revision, r.tick, r.total,
	                                                                r.checksum, G_MAXUINT64));
	/* a destructible that never changed, one that does not exist, an id
	 * that is none, a viewer nothing was declared for */
	g_assert_false (lrg_mmo_destruction_replicator_resume_transfer (r.server, 1, "b1", r.revision, r.tick, r.total,
	                                                                r.checksum, r.received));
	g_assert_false (lrg_mmo_destruction_replicator_resume_transfer (r.server, 1, "nobody", r.revision, r.tick, r.total,
	                                                                r.checksum, r.received));
	g_assert_false (lrg_mmo_destruction_replicator_resume_transfer (r.server, 1, "", r.revision, r.tick, r.total,
	                                                                r.checksum, r.received));
	g_assert_false (lrg_mmo_destruction_replicator_resume_transfer (r.server, 77, r.id, r.revision, r.tick, r.total,
	                                                                r.checksum, r.received));
	/* a refused claim also takes back the one made before it */
	g_assert_true (lrg_mmo_destruction_replicator_resume_transfer (r.server, 1, r.id, r.revision, r.tick, r.total,
	                                                               r.checksum, r.received));
	g_assert_false (lrg_mmo_destruction_replicator_resume_transfer (r.server, 1, r.id, r.revision, r.tick, r.total,
	                                                                r.checksum ^ 1, r.received));
	sent = resume_drain (&r, &first);
	g_assert_cmpuint (first, ==, 0);
	g_assert_cmpuint (sent, ==, r.total);
	g_assert_true (snapshots_equal (r.world, r.cworld, "b0"));
	resume_end (&r);

	/* --- the destructible changed while the client was away --- */
	resume_begin (&r, 5, TRUE);
	hit (r.world, 0, 2);
	g_assert_false (lrg_mmo_destruction_replicator_resume_transfer (r.server, 1, r.id, r.revision, r.tick, r.total,
	                                                                r.checksum, r.received));
	sent = resume_drain (&r, &first);
	g_assert_cmpuint (first, ==, 0);
	/* the first part of the new snapshot replaced what the client held */
	g_assert_true (snapshots_equal (r.world, r.cworld, "b0"));
	{
		g_autoptr(GBytes) now = lrg_destructible_save_snapshot (lrg_destruction_world_lookup (r.cworld, "b0"));

		g_assert_false (g_bytes_equal (now, r.source));
	}
	resume_end (&r);

	/* --- it changed after the claim was kept: void when the page is built --- */
	resume_begin (&r, 5, TRUE);
	g_assert_true (lrg_mmo_destruction_replicator_resume_transfer (r.server, 1, r.id, r.revision, r.tick, r.total,
	                                                               r.checksum, r.received));
	g_assert_true (lrg_mmo_destruction_replicator_mark_changed (r.server, "b0"));
	sent = resume_drain (&r, &first);
	g_assert_cmpuint (first, ==, 0);
	g_assert_cmpuint (sent, ==, r.total);
	g_assert_true (snapshots_equal (r.world, r.cworld, "b0"));
	resume_end (&r);

	/* --- split-snapshots off: no claim, and the old way --- */
	resume_begin (&r, 5, TRUE);
	g_object_set (r.server, "split-snapshots", FALSE, NULL);
	g_assert_false (lrg_mmo_destruction_replicator_resume_transfer (r.server, 1, r.id, r.revision, r.tick, r.total,
	                                                                r.checksum, r.received));
	{
		g_autoptr(GError)   error = NULL;
		g_autoptr(GVariant) page = lrg_mmo_destruction_replicator_build_page (r.server, 1, 0, 0, 0, 30, 1024, NULL, &error);
		guint64             sequence = 0;
		PartInfo            part;

		/* the lone snapshot; it ends the client's open transfer */
		g_assert_no_error (error);
		g_assert_cmpuint (parts_in (page, &part, 1), ==, 0);
		g_assert_cmpuint (g_variant_get_size (page), >, 1024);
		g_assert_true (lrg_mmo_destruction_replica_apply_page (r.client, page, &sequence, &error));
		g_assert_no_error (error);
		g_assert_cmpuint (lrg_mmo_destruction_replica_get_n_transfers (r.client), ==, 0);
		g_assert_true (snapshots_equal (r.world, r.cworld, "b0"));
	}
	resume_end (&r);

	/* --- a claim that lies about how much the client holds (more, then
	 * less): the part does not continue the open transfer, the page is
	 * refused, nothing is applied, the kept bytes are as they were. The
	 * client starts over and ends equal --- */
	for (c = 0; c < 2; c++)
	{
		g_autoptr(GError)   error = NULL;
		g_autoptr(GVariant) page = NULL;
		guint64             lie;
		guint64             received = 0;
		guint64             sequence = 0;
		PartInfo            part;
		PumpStats           stats;

		resume_begin (&r, 6, TRUE);
		lie = c == 0 ? r.received + 10 : r.received - 10;
		g_assert_true (lrg_mmo_destruction_replicator_resume_transfer (r.server, 1, r.id, r.revision, r.tick, r.total,
		                                                               r.checksum, lie));
		page = lrg_mmo_destruction_replicator_build_page (r.server, 1, 0, 0, 0, 30, 1024, NULL, &error);
		g_assert_no_error (error);
		g_assert_cmpuint (parts_in (page, &part, 1), ==, 1);
		g_assert_cmpuint (part.offset, ==, lie);
		g_assert_false (lrg_mmo_destruction_replica_apply_page (r.client, page, &sequence, &error));
		g_assert_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA);
		g_clear_error (&error);
		g_assert_cmpuint (checksum_of (r.cworld, "b0"), ==, r.intact);
		g_assert_true (lrg_mmo_destruction_replica_get_transfer (r.client, NULL, &received, NULL));
		g_assert_cmpuint (received, ==, r.received);
		/* stuck on that page: the client gives up its parts and reconnects */
		lrg_mmo_destruction_replicator_forget (r.server, 1);
		lrg_mmo_destruction_replica_reset (r.client);
		hello (r.server, r.client, 1);
		pump (r.server, r.client, 1, 0.0, 30.0, 1024, &stats);
		g_assert_cmpuint (stats.over_budget, ==, 0);
		g_assert_true (snapshots_equal (r.world, r.cworld, "b0"));
		resume_end (&r);
	}

	/* --- the client dropped its parts (a plain reset) and the host
	 * passes the old claim all the same: refused, nothing applied --- */
	{
		g_autoptr(GError)   error = NULL;
		g_autoptr(GVariant) page = NULL;
		guint64             sequence = 0;
		PumpStats           stats;

		resume_begin (&r, 6, FALSE);
		g_assert_true (lrg_mmo_destruction_replicator_resume_transfer (r.server, 1, r.id, r.revision, r.tick, r.total,
		                                                               r.checksum, r.received));
		page = lrg_mmo_destruction_replicator_build_page (r.server, 1, 0, 0, 0, 30, 1024, NULL, &error);
		g_assert_no_error (error);
		g_assert_false (lrg_mmo_destruction_replica_apply_page (r.client, page, &sequence, &error));
		g_assert_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA);
		g_clear_error (&error);
		g_assert_cmpuint (checksum_of (r.cworld, "b0"), ==, r.intact);
		g_assert_cmpuint (lrg_mmo_destruction_replica_get_n_transfers (r.client), ==, 0);
		lrg_mmo_destruction_replicator_forget (r.server, 1);
		hello (r.server, r.client, 1);
		pump (r.server, r.client, 1, 0.0, 30.0, 1024, &stats);
		g_assert_true (snapshots_equal (r.world, r.cworld, "b0"));
		resume_end (&r);
	}

	/* --- the client holds other bytes under the snapshot's name (a
	 * forged first part: right revision, tick, size and checksum, wrong
	 * content). The server goes on from there in good faith; every part
	 * is accepted but the last, whose assembled block fails the checksum:
	 * refused, and the wrong block is never loaded --- */
	{
		g_autoptr(GError)   error = NULL;
		g_autoptr(GVariant) forged = NULL;
		g_autofree guint8  *junk = NULL;
		guint64             sequence = 0;
		guint64             received = 0;
		gboolean            refused = FALSE;
		guint               guard;
		PumpStats           stats;

		resume_begin (&r, 3, FALSE);
		junk = g_memdup2 (g_bytes_get_data (r.source, NULL), 500);
		junk[250] ^= 0x40;
		forged = craft_part (LRG_MMO_DESTRUCTION_PROTOCOL_VERSION_PARTS, 1, "b0", 0, r.revision,
		                     LRG_MMO_DESTRUCTION_PART_MAGIC, 0, r.tick, 0, r.total, r.checksum, junk, 500);
		g_assert_true (lrg_mmo_destruction_replica_apply_page (r.client, forged, &sequence, &error));
		g_assert_no_error (error);
		g_assert_true (lrg_mmo_destruction_replicator_resume_transfer (r.server, 1, r.id, r.revision, r.tick, r.total,
		                                                               r.checksum, 500));
		for (guard = 0; guard < 200 && !refused; guard++)
		{
			g_autoptr(GVariant) page = lrg_mmo_destruction_replicator_build_page (r.server, 1, 0, 0, 0, 30, 1024,
			                                                                      NULL, &error);
			PartInfo            part;

			g_assert_no_error (error);
			g_assert_cmpuint (parts_in (page, &part, 1), ==, 1);
			if (lrg_mmo_destruction_replica_apply_page (r.client, page, &sequence, &error))
			{
				/* never the last part */
				g_assert_cmpuint (part.offset + part.len, <, part.total);
				g_assert_true (lrg_mmo_destruction_replicator_acknowledge (r.server, 1, sequence, NULL));
			}
			else
			{
				g_assert_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA);
				g_clear_error (&error);
				g_assert_cmpuint (part.offset + part.len, ==, part.total);
				refused = TRUE;
			}
			g_assert_cmpuint (checksum_of (r.cworld, "b0"), ==, r.intact);
			g_assert_cmpuint (lrg_mmo_destruction_replica_get_revision (r.client, "b0"), ==, 0);
		}
		g_assert_true (refused);
		/* the kept bytes are still there, short of the last part */
		g_assert_true (lrg_mmo_destruction_replica_get_transfer (r.client, NULL, &received, NULL));
		g_assert_cmpuint (received, <, r.total);
		lrg_mmo_destruction_replicator_forget (r.server, 1);
		lrg_mmo_destruction_replica_reset (r.client);
		hello (r.server, r.client, 1);
		pump (r.server, r.client, 1, 0.0, 30.0, 1024, &stats);
		g_assert_true (snapshots_equal (r.world, r.cworld, "b0"));
		resume_end (&r);
	}
}

#define MULTI_BOXES (6)

/* multi_world:
 * Six boxes 10 apart; b0, b1 and b2 have states of several pages, b4's
 * is larger than a page too, b3 and b5 are small. */
static LrgDestructionWorld *
multi_world (void)
{
	static const guint32  pads[MULTI_BOXES] = { 6000, 9000, 4000, 200, 2500, 0 };
	LrgDestructionWorld  *world = make_world (MULTI_BOXES);
	guint                 i;

	for (i = 0; i < MULTI_BOXES; i++)
	{
		g_autofree gchar *id = g_strdup_printf ("b%u", i);

		box_of (world, id)->pad = pads[i];
		box_of (world, id)->max_health = box_of (world, id)->health = 1.0e9;
	}
	return world;
}

/* what a run of multi_scenario() saw */
typedef struct
{
	GPtrArray *pages;                 /* GBytes, every page built */
	guint      most_open;             /* on the replica */
	guint      most_parts;            /* in one page */
	guint      shared_pages;          /* pages with two or more parts of at least 256 bytes each */
	guint      version3;
	guint      version4;
	guint      highest_slot;
} MultiRun;

/* multi_scenario:
 * A late joiner to a world in which five boxes changed, four of them
 * with states that need a transfer, over 1 KiB pages; the server allows
 * @server_cap transfers per viewer and the client keeps @client_cap
 * (declared as @version). Pages until nothing remains; every page
 * within the budget; nothing of a snapshot applied before its last
 * part; at the end every block the client holds is the server's. */
static void
multi_scenario (guint     server_cap,
                guint     client_cap,
                guint     version,
                MultiRun *run)
{
	g_autoptr(LrgDestructionWorld)         world = multi_world ();
	g_autoptr(LrgDestructionWorld)         cworld = multi_world ();
	g_autoptr(LrgMmoDestructionReplicator) server = lrg_mmo_destruction_replicator_new (world, ZONE);
	g_autoptr(LrgMmoDestructionReplica)    client = lrg_mmo_destruction_replica_new (cworld, ZONE);
	guint64                                intact[MULTI_BOXES];
	guint                                  cap = 0;
	guint                                  guard;
	guint                                  i;

	memset (run, 0, sizeof (*run));
	run->pages = g_ptr_array_new_with_free_func ((GDestroyNotify) g_bytes_unref);
	g_object_set (server, "split-snapshots", TRUE, "max-events-per-destructible", 0u, "max-open-transfers", server_cap,
	              NULL);
	g_object_set (client, "max-open-transfers", client_cap, NULL);
	g_object_get (server, "max-open-transfers", &cap, NULL);
	g_assert_cmpuint (cap, ==, server_cap);
	g_object_get (client, "max-open-transfers", &cap, NULL);
	g_assert_cmpuint (cap, ==, client_cap);
	lrg_mmo_destruction_replicator_set_viewer_protocol (server, 1, version, client_cap);
	for (i = 0; i < 5; i++)
		hit (world, i, 1 + i);
	for (i = 0; i < MULTI_BOXES; i++)
	{
		g_autofree gchar *id = g_strdup_printf ("b%u", i);

		intact[i] = checksum_of (cworld, id);
	}

	for (guard = 0; guard < 400; guard++)
	{
		g_autoptr(GVariant) page = NULL;
		PartInfo            parts[8];
		gboolean            more = FALSE;
		gsize               n_updates = 0;
		guint               n;
		guint               open;
		guint               k;

		page = one_page (server, client, 1, 0.0, 100.0, 1024, &more);
		g_ptr_array_add (run->pages, g_variant_get_data_as_bytes (page));
		page_counts (page, &n_updates, NULL);
		n = parts_in (page, parts, G_N_ELEMENTS (parts));
		run->most_parts = MAX (run->most_parts, n);
		if (page_version (page) == LRG_MMO_DESTRUCTION_PROTOCOL_VERSION_PARTS)
			run->version3++;
		if (page_version (page) == LRG_MMO_DESTRUCTION_PROTOCOL_VERSION_TRANSFERS)
			run->version4++;
		{
			guint full = 0;

			for (k = 0; k < n; k++)
				if (parts[k].len >= 256)
					full++;
			if (full >= 2)
				run->shared_pages++;
		}
		for (k = 0; k < n; k++)
		{
			guint j;

			run->highest_slot = MAX (run->highest_slot, parts[k].slot);
			/* each part in a slot of its own, below both caps */
			g_assert_cmpuint (parts[k].slot, <, MIN (server_cap, client_cap));
			for (j = 0; j < k; j++)
				g_assert_cmpuint (parts[j].slot, !=, parts[k].slot);
		}
		/* what is open on the client: no more than both ends allow,
		 * listed by slot, each destructible once, none of them applied */
		open = lrg_mmo_destruction_replica_get_n_transfers (client);
		run->most_open = MAX (run->most_open, open);
		g_assert_cmpuint (open, <=, MIN (server_cap, client_cap));
		for (k = 0; k < open; k++)
		{
			const gchar *id = NULL;
			const gchar *other = NULL;
			guint64      received = 0;
			guint64      total = 0;
			guint        j;

			g_assert_true (lrg_mmo_destruction_replica_get_transfer_info (client, k, &id, NULL, NULL, &received, &total,
			                                                              NULL));
			g_assert_cmpuint (received, <, total);
			g_assert_cmpuint (checksum_of (cworld, id), ==, intact[id[1] - '0']);
			g_assert_cmpuint (lrg_mmo_destruction_replica_get_revision (client, id), ==, 0);
			for (j = 0; j < k; j++)
			{
				g_assert_true (lrg_mmo_destruction_replica_get_transfer_info (client, j, &other, NULL, NULL, NULL, NULL,
				                                                              NULL));
				g_assert_cmpstr (other, !=, id);
			}
		}
		/* past the end: nothing, zeroes */
		{
			const gchar *id = "x";
			guint64      total = 1;

			g_assert_false (lrg_mmo_destruction_replica_get_transfer_info (client, open, &id, NULL, NULL, NULL, &total,
			                                                               NULL));
			g_assert_null (id);
			g_assert_cmpuint (total, ==, 0);
		}
		if (!more && n_updates == 0)
			break;
	}
	g_assert_cmpuint (guard, <, 400);
	g_assert_cmpuint (lrg_mmo_destruction_replica_get_n_transfers (client), ==, 0);
	g_assert_true (worlds_equal (world, cworld));
	for (i = 0; i < MULTI_BOXES; i++)
	{
		g_autofree gchar *id = g_strdup_printf ("b%u", i);

		g_assert_true (snapshots_equal (world, cworld, id));
	}
}

static void
multi_run_clear (MultiRun *run)
{
	g_clear_pointer (&run->pages, g_ptr_array_unref);
}

static gboolean
multi_runs_equal (const MultiRun *a,
                  const MultiRun *b)
{
	guint i;

	if (a->pages->len != b->pages->len)
		return FALSE;
	for (i = 0; i < a->pages->len; i++)
		if (!g_bytes_equal (g_ptr_array_index (a->pages, i), g_ptr_array_index (b->pages, i)))
			return FALSE;
	return TRUE;
}

/* The gap this closes: several snapshots on their way to one viewer at
 * the same time, interleaved within the budget, each loaded whole and
 * equal to its source; and what the default of one transfer keeps. */
static void
test_parts_concurrent (void)
{
	MultiRun one;
	MultiRun one_again;
	MultiRun three;
	MultiRun three_again;
	MultiRun capped;
	MultiRun old;
	MultiRun raised;

	/* the defaults: one transfer at a time on both ends */
	{
		g_autoptr(LrgDestructionWorld)         world = make_world (1);
		g_autoptr(LrgMmoDestructionReplicator) server = lrg_mmo_destruction_replicator_new (world, ZONE);
		g_autoptr(LrgMmoDestructionReplica)    client = lrg_mmo_destruction_replica_new (world, ZONE);
		guint                                  cap = 0;

		g_object_get (server, "max-open-transfers", &cap, NULL);
		g_assert_cmpuint (cap, ==, 1);
		g_object_get (client, "max-open-transfers", &cap, NULL);
		g_assert_cmpuint (cap, ==, 1);
	}

	/* one at a time (what 0.24.1 did): every part page is version 3 */
	multi_scenario (1, 1, LRG_MMO_DESTRUCTION_PROTOCOL_VERSION_TRANSFERS, &one);
	g_assert_cmpuint (one.most_open, ==, 1);
	g_assert_cmpuint (one.most_parts, ==, 1);
	g_assert_cmpuint (one.version4, ==, 0);
	g_assert_cmpuint (one.version3, >, 20);

	/* three at a time: they do run together and share pages */
	multi_scenario (3, 3, LRG_MMO_DESTRUCTION_PROTOCOL_VERSION_TRANSFERS, &three);
	g_assert_cmpuint (three.most_open, ==, 3);
	g_assert_cmpuint (three.most_parts, >=, 2);
	g_assert_cmpuint (three.highest_slot, ==, 2);
	g_assert_cmpuint (three.version4, >, 0);
	g_test_message ("concurrent: one at a time %u pages, three at a time %u pages (%u of version 4, %u shared)",
	                one.pages->len, three.pages->len, three.version4, three.shared_pages);
	/* a page the parts lead is shared: on about every second page two
	 * transfers get a part of 256 bytes or more (three such parts and
	 * their headers do not fit 1 KiB) */
	g_assert_cmpuint (three.shared_pages, >=, 6);
	g_assert_cmpuint (one.shared_pages, ==, 0);

	/* the same session twice gives the same pages */
	multi_scenario (1, 1, LRG_MMO_DESTRUCTION_PROTOCOL_VERSION_TRANSFERS, &one_again);
	multi_scenario (3, 3, LRG_MMO_DESTRUCTION_PROTOCOL_VERSION_TRANSFERS, &three_again);
	g_assert_true (multi_runs_equal (&one, &one_again));
	g_assert_true (multi_runs_equal (&three, &three_again));
	g_assert_false (multi_runs_equal (&one, &three));

	/* the smaller of the two ends counts: a server that allows 8 and a
	 * client that keeps 2; a server that allows 1 */
	multi_scenario (8, 2, LRG_MMO_DESTRUCTION_PROTOCOL_VERSION_TRANSFERS, &capped);
	g_assert_cmpuint (capped.most_open, ==, 2);
	g_assert_cmpuint (capped.highest_slot, ==, 1);
	multi_run_clear (&capped);
	multi_scenario (1, 8, LRG_MMO_DESTRUCTION_PROTOCOL_VERSION_TRANSFERS, &capped);
	g_assert_cmpuint (capped.most_open, ==, 1);
	g_assert_true (multi_runs_equal (&one, &capped));

	/* a client that reads version 3 only (0.24.1) gets one at a time
	 * whatever the server allows, and exactly the pages a server with
	 * the default gives it: raising max-open-transfers changes no byte
	 * for it */
	multi_scenario (1, 1, LRG_MMO_DESTRUCTION_PROTOCOL_VERSION_PARTS, &old);
	multi_scenario (8, 1, LRG_MMO_DESTRUCTION_PROTOCOL_VERSION_PARTS, &raised);
	g_assert_cmpuint (raised.version4, ==, 0);
	g_assert_cmpuint (raised.most_open, ==, 1);
	g_assert_true (multi_runs_equal (&old, &raised));
	/* and the declared version alone changes none either */
	g_assert_true (multi_runs_equal (&old, &one));

	multi_run_clear (&one);
	multi_run_clear (&one_again);
	multi_run_clear (&three);
	multi_run_clear (&three_again);
	multi_run_clear (&capped);
	multi_run_clear (&old);
	multi_run_clear (&raised);

	/* --- one of several ends early and starts again; the others go on --- */
	{
		g_autoptr(LrgDestructionWorld)         world = multi_world ();
		g_autoptr(LrgDestructionWorld)         cworld = multi_world ();
		g_autoptr(LrgMmoDestructionReplicator) server = lrg_mmo_destruction_replicator_new (world, ZONE);
		g_autoptr(LrgMmoDestructionReplica)    client = lrg_mmo_destruction_replica_new (cworld, ZONE);
		const gchar                           *id = NULL;
		guint64                                b0_before = 0;
		guint64                                b0_after = 0;
		guint64                                b1_received = 0;
		guint                                  i;
		PumpStats                              stats;

		g_object_set (server, "split-snapshots", TRUE, "max-events-per-destructible", 0u, "max-open-transfers", 2u, NULL);
		g_object_set (client, "max-open-transfers", 2u, NULL);
		hello (server, client, 1);
		hit (world, 0, 1);
		hit (world, 1, 2);
		/* radius 15 from x = 0: b0 and b1 */
		for (i = 0; i < 4; i++)
			g_variant_unref (one_page (server, client, 1, 0.0, 15.0, 1024, NULL));
		g_assert_cmpuint (lrg_mmo_destruction_replica_get_n_transfers (client), ==, 2);
		g_assert_true (lrg_mmo_destruction_replica_get_transfer_info (client, 0, &id, NULL, NULL, &b0_before, NULL, NULL));
		g_assert_cmpstr (id, ==, "b0");
		g_assert_true (lrg_mmo_destruction_replica_get_transfer_info (client, 1, &id, NULL, NULL, &b1_received, NULL, NULL));
		g_assert_cmpstr (id, ==, "b1");
		g_assert_cmpuint (b1_received, >, 0);
		/* radius 5: b1 is out of range, its transfer ends on the server;
		 * b0's goes on, alone and in slot 0, so in version 3 pages */
		for (i = 0; i < 2; i++)
		{
			g_autoptr(GVariant) page = one_page (server, client, 1, 0.0, 5.0, 1024, NULL);
			PartInfo            part;

			g_assert_cmpuint (parts_in (page, &part, 1), ==, 1);
			g_assert_cmpstr (part.id, ==, "b0");
			g_assert_cmpuint (page_version (page), ==, LRG_MMO_DESTRUCTION_PROTOCOL_VERSION_PARTS);
		}
		g_assert_true (lrg_mmo_destruction_replica_get_transfer_info (client, 0, &id, NULL, NULL, &b0_after, NULL, NULL));
		g_assert_cmpstr (id, ==, "b0");
		g_assert_cmpuint (b0_after, >, b0_before);
		/* the client still holds b1's parts (nothing told it otherwise) */
		g_assert_cmpuint (lrg_mmo_destruction_replica_get_n_transfers (client), ==, 2);
		/* back in range: b1 starts again at 0, in its old slot, and
		 * replaces them; both complete */
		{
			gboolean restarted = FALSE;

			for (i = 0; i < 6 && !restarted; i++)
			{
				g_autoptr(GVariant) page = one_page (server, client, 1, 0.0, 15.0, 1024, NULL);
				PartInfo            parts[2];
				guint               n = parts_in (page, parts, 2);
				guint               k;

				for (k = 0; k < n; k++)
					if (strcmp (parts[k].id, "b1") == 0)
					{
						g_assert_cmpuint (parts[k].offset, ==, 0);
						g_assert_cmpuint (parts[k].slot, ==, 1);
						restarted = TRUE;
					}
			}
			g_assert_true (restarted);
		}
		g_assert_cmpuint (lrg_mmo_destruction_replica_get_n_transfers (client), <=, 2);
		pump (server, client, 1, 0.0, 15.0, 1024, &stats);
		g_assert_cmpuint (stats.over_budget, ==, 0);
		g_assert_true (snapshots_equal (world, cworld, "b0"));
		g_assert_true (snapshots_equal (world, cworld, "b1"));

		/* a cap lowered mid-flight on the server ends the transfers in
		 * the slots that go; on the client it drops what those slots hold */
		hit (world, 0, 3);
		hit (world, 1, 4);
		for (i = 0; i < 3; i++)
			g_variant_unref (one_page (server, client, 1, 0.0, 15.0, 1024, NULL));
		g_assert_cmpuint (lrg_mmo_destruction_replica_get_n_transfers (client), ==, 2);
		g_object_set (client, "max-open-transfers", 1u, NULL);
		g_assert_cmpuint (lrg_mmo_destruction_replica_get_n_transfers (client), ==, 1);
		g_object_set (server, "max-open-transfers", 1u, NULL);
		pump (server, client, 1, 0.0, 15.0, 1024, &stats);
		g_assert_cmpuint (stats.over_budget, ==, 0);
		g_assert_true (worlds_equal (world, cworld));
	}

	/* --- what the replica refuses of version 4, and what a slot means --- */
	{
		g_autoptr(LrgDestructionWorld)      world = parts_world (3, 260);
		g_autoptr(LrgDestructionWorld)      cworld = parts_world (3, 260);
		g_autoptr(LrgMmoDestructionReplica) client = lrg_mmo_destruction_replica_new (cworld, ZONE);
		g_autoptr(GBytes)                   s0 = NULL;
		g_autoptr(GBytes)                   s1 = NULL;
		g_autoptr(GBytes)                   s2 = NULL;
		g_autoptr(GError)                   error = NULL;
		const guint8                       *r0;
		const guint8                       *r1;
		const guint8                       *r2;
		const gchar                        *id = NULL;
		gsize                               n0 = 0;
		gsize                               n1 = 0;
		gsize                               n2 = 0;
		guint64                             sequence = 0;
		guint64                             received = 0;
		const guint32                       v4 = LRG_MMO_DESTRUCTION_PROTOCOL_VERSION_TRANSFERS;
		const guint32                       magic = LRG_MMO_DESTRUCTION_PART_MAGIC;

		hit (world, 0, 1);
		hit (world, 1, 2);
		hit (world, 2, 3);
		s0 = lrg_destructible_save_snapshot (lrg_destruction_world_lookup (world, "b0"));
		s1 = lrg_destructible_save_snapshot (lrg_destruction_world_lookup (world, "b1"));
		s2 = lrg_destructible_save_snapshot (lrg_destruction_world_lookup (world, "b2"));
		r0 = g_bytes_get_data (s0, &n0);
		r1 = g_bytes_get_data (s1, &n1);
		r2 = g_bytes_get_data (s2, &n2);
		g_object_set (client, "max-open-transfers", 2u, NULL);
		{
			/* a slot the replica does not have; version 4 without a part */
			g_autoptr(GVariant) p_slot = craft_part (v4, 10, "b0", 0, 5, magic, 2, 9, 0, n0, fnv (r0, n0), r0, 100);
			g_autoptr(GVariant) p_slot_huge = craft_part (v4, 10, "b0", 0, 5, magic, G_MAXUINT32, 9, 0, n0, fnv (r0, n0), r0, 100);
			g_autoptr(GVariant) p_empty = craft (v4, ZONE, 10, NULL, 0, 0, 0, NULL, 0, TRUE, NULL);
			g_autoptr(GVariant) p_snapshot = craft (v4, ZONE, 10, "b0", LRG_MMO_DESTRUCTION_UPDATE_SNAPSHOT, 0, 5, r0, n0, TRUE, NULL);
			/* two parts in one slot */
			g_autoptr(GVariant) a = craft_part (v4, 10, "b0", 0, 5, magic, 1, 9, 0, n0, fnv (r0, n0), r0, 100);
			g_autoptr(GVariant) b = craft_part (v4, 10, "b1", 0, 6, magic, 1, 9, 0, n1, fnv (r1, n1), r1, 20);
			g_autoptr(GVariant) ua = g_variant_get_child_value (a, 4);
			g_autoptr(GVariant) ub = g_variant_get_child_value (b, 4);
			g_autoptr(GVariant) ca = g_variant_get_child_value (ua, 0);
			g_autoptr(GVariant) cb = g_variant_get_child_value (ub, 0);
			g_autoptr(GVariant) p_same_slot = NULL;
			GVariantBuilder     updates;

			g_variant_builder_init (&updates, G_VARIANT_TYPE ("a(sytttay)"));
			g_variant_builder_add_value (&updates, ca);
			g_variant_builder_add_value (&updates, cb);
			p_same_slot = g_variant_ref_sink (g_variant_new ("(ustt@a(sytttay)@as)", v4, ZONE, (guint64) 10, (guint64) 0,
			                                                 g_variant_builder_end (&updates),
			                                                 g_variant_new_strv (NULL, 0)));
			expect_part_refused (client, p_slot);
			expect_part_refused (client, p_slot_huge);
			expect_part_refused (client, p_empty);
			expect_part_refused (client, p_snapshot);
			expect_part_refused (client, p_same_slot);
			g_assert_cmpuint (lrg_mmo_destruction_replica_get_n_transfers (client), ==, 0);
		}
		{
			/* b0 opens in slot 0, b1 in slot 1; a first part of b2 in
			 * slot 1 replaces b1 only; a first part of b0 in slot 1
			 * replaces b2 (the slot) and the old b0 (the destructible) */
			g_autoptr(GVariant) p0 = craft_part (v4, 11, "b0", 0, 5, magic, 0, 9, 0, n0, fnv (r0, n0), r0, 100);
			g_autoptr(GVariant) p1 = craft_part (v4, 12, "b1", 0, 6, magic, 1, 9, 0, n1, fnv (r1, n1), r1, 20);
			g_autoptr(GVariant) p2 = craft_part (v4, 13, "b2", 0, 7, magic, 1, 9, 0, n2, fnv (r2, n2), r2, 10);
			g_autoptr(GVariant) p0b = craft_part (v4, 14, "b0", 0, 5, magic, 1, 9, 0, n0, fnv (r0, n0), r0, 60);
			/* a continuation names the destructible; its slot may have
			 * moved (the server numbers anew after a reconnect) */
			g_autoptr(GVariant) p0c = craft_part (v4, 15, "b0", 0, 5, magic, 0, 9, 60, n0, fnv (r0, n0), r0 + 60, 100);
			g_autoptr(GVariant) p0_last = craft_part (LRG_MMO_DESTRUCTION_PROTOCOL_VERSION_PARTS, 16, "b0", 0, 5, magic, 0,
			                                          9, 160, n0, fnv (r0, n0), r0 + 160, n0 - 160);

			g_assert_true (lrg_mmo_destruction_replica_apply_page (client, p0, &sequence, &error));
			g_assert_no_error (error);
			g_assert_true (lrg_mmo_destruction_replica_apply_page (client, p1, &sequence, &error));
			g_assert_no_error (error);
			g_assert_cmpuint (lrg_mmo_destruction_replica_get_n_transfers (client), ==, 2);
			g_assert_true (lrg_mmo_destruction_replica_apply_page (client, p2, &sequence, &error));
			g_assert_no_error (error);
			g_assert_cmpuint (lrg_mmo_destruction_replica_get_n_transfers (client), ==, 2);
			g_assert_true (lrg_mmo_destruction_replica_get_transfer_info (client, 0, &id, NULL, NULL, &received, NULL, NULL));
			g_assert_cmpstr (id, ==, "b0");
			g_assert_cmpuint (received, ==, 100);
			g_assert_true (lrg_mmo_destruction_replica_get_transfer_info (client, 1, &id, NULL, NULL, &received, NULL, NULL));
			g_assert_cmpstr (id, ==, "b2");
			g_assert_cmpuint (received, ==, 10);
			g_assert_true (lrg_mmo_destruction_replica_apply_page (client, p0b, &sequence, &error));
			g_assert_no_error (error);
			g_assert_cmpuint (lrg_mmo_destruction_replica_get_n_transfers (client), ==, 1);
			g_assert_true (lrg_mmo_destruction_replica_get_transfer (client, &id, &received, NULL));
			g_assert_cmpstr (id, ==, "b0");
			g_assert_cmpuint (received, ==, 60);
			g_assert_true (lrg_mmo_destruction_replica_apply_page (client, p0c, &sequence, &error));
			g_assert_no_error (error);
			g_assert_true (lrg_mmo_destruction_replica_get_transfer (client, &id, &received, NULL));
			g_assert_cmpuint (received, ==, 160);
			g_assert_cmpuint (checksum_of (cworld, "b0"), !=, checksum_of (world, "b0"));
			/* the last part, in a version 3 page: the block is whole */
			g_assert_true (lrg_mmo_destruction_replica_apply_page (client, p0_last, &sequence, &error));
			g_assert_no_error (error);
			g_assert_cmpuint (lrg_mmo_destruction_replica_get_n_transfers (client), ==, 0);
			g_assert_true (snapshots_equal (world, cworld, "b0"));
			g_assert_cmpuint (lrg_mmo_destruction_replica_get_revision (client, "b0"), ==, 5);
		}
	}
}

/* "Never a wrong block": a client that is fed a transfer of three
 * snapshots at once as a hostile line would deliver it. The right pages
 * are recorded first; then thousands of deliveries are drawn from a
 * seeded generator: the next right page, any page out of order, a page
 * cut short, a page with bytes flipped, a page whose parts changed
 * places. After every delivery, accepted or not, each destructible is
 * either as the level loaded it or holds exactly the server's block.
 * Then the same client, reset, takes the right pages in order. */
static void
test_parts_transfer_fuzz (void)
{
	g_autoptr(LrgDestructionWorld)         world = multi_world ();
	g_autoptr(LrgDestructionWorld)         ref_world = multi_world ();
	g_autoptr(LrgDestructionWorld)         cworld = multi_world ();
	g_autoptr(LrgMmoDestructionReplicator) server = lrg_mmo_destruction_replicator_new (world, ZONE);
	g_autoptr(LrgMmoDestructionReplica)    reference = lrg_mmo_destruction_replica_new (ref_world, ZONE);
	g_autoptr(LrgMmoDestructionReplica)    client = lrg_mmo_destruction_replica_new (cworld, ZONE);
	g_autoptr(GPtrArray)                   pages = g_ptr_array_new_with_free_func ((GDestroyNotify) g_bytes_unref);
	GRand                                 *rng = g_rand_new_with_seed (20241);
	guint64                                intact[MULTI_BOXES];
	guint64                                right[MULTI_BOXES];
	guint                                  deliveries = 4000;
	guint                                  accepted = 0;
	guint                                  refused = 0;
	guint                                  loaded = 0;
	guint                                  next = 0;
	guint                                  guard;
	guint                                  round;
	guint                                  i;

	if (g_getenv ("LRG_TEST_FUZZ_ROUNDS") != NULL)
		deliveries = 100 * (guint) g_ascii_strtoull (g_getenv ("LRG_TEST_FUZZ_ROUNDS"), NULL, 10);
	else if (g_getenv ("LRG_TEST_MEMCHECK") != NULL)
		deliveries = 600;

	g_object_set (server, "split-snapshots", TRUE, "max-events-per-destructible", 0u, "max-open-transfers", 3u, NULL);
	g_object_set (reference, "max-open-transfers", 3u, NULL);
	g_object_set (client, "max-open-transfers", 3u, NULL);
	hello (server, reference, 1);
	for (i = 0; i < 5; i++)
		hit (world, i, 1 + i);
	for (i = 0; i < MULTI_BOXES; i++)
	{
		g_autofree gchar *id = g_strdup_printf ("b%u", i);

		intact[i] = checksum_of (cworld, id);
		right[i] = checksum_of (world, id);
	}
	/* the right pages */
	for (guard = 0; guard < 400; guard++)
	{
		g_autoptr(GVariant) page = NULL;
		gboolean            more = FALSE;
		gsize               n_updates = 0;

		page = one_page (server, reference, 1, 0.0, 100.0, 1024, &more);
		page_counts (page, &n_updates, NULL);
		if (n_updates != 0)
			g_ptr_array_add (pages, g_variant_get_data_as_bytes (page));
		if (!more && n_updates == 0)
			break;
	}
	g_assert_true (worlds_equal (world, ref_world));
	g_assert_cmpuint (pages->len, >, 20);

	for (round = 0; round < deliveries; round++)
	{
		g_autoptr(GBytes) wire = NULL;
		g_autoptr(GError) error = NULL;
		guint             what = (guint) g_rand_int_range (rng, 0, 100);
		guint             pick = (guint) g_rand_int_range (rng, 0, (gint32) pages->len);
		GBytes           *page = g_ptr_array_index (pages, pick);
		gsize             size = g_bytes_get_size (page);
		guint64           snapshots_before = 0;
		guint64           snapshots_after = 0;
		guint64           sequence = 0;

		if (what < 12 && next < pages->len)
		{
			/* the next right page (some of these arrive after their
			 * sequence was overtaken, and are taken for duplicates) */
			wire = g_bytes_ref (g_ptr_array_index (pages, next++));
		}
		else if (what < 40)
			wire = g_bytes_ref (page);                              /* out of order, or again */
		else if (what < 60)
			wire = g_bytes_new_from_bytes (page, 0, (gsize) g_rand_int_range (rng, 0, (gint32) size));
		else if (what < 92)
		{
			/* one to four bytes changed */
			guint8 *copy = g_memdup2 (g_bytes_get_data (page, NULL), size);
			guint   flips = (guint) g_rand_int_range (rng, 1, 5);
			guint   k;

			for (k = 0; k < flips; k++)
				copy[g_rand_int_range (rng, 0, (gint32) size)] ^= (guint8) (1u << g_rand_int_range (rng, 0, 8));
			wire = g_bytes_new_take (copy, size);
		}
		else
		{
			/* the page's updates in reverse order, under a later sequence */
			g_autoptr(GVariant) v = g_variant_new_from_bytes (G_VARIANT_TYPE (LRG_MMO_DESTRUCTION_PAGE_TYPE), page, TRUE);
			g_autoptr(GVariant) updates = NULL;
			g_autoptr(GVariant) removals = NULL;
			g_autoptr(GVariant) turned = NULL;
			const gchar        *zone = NULL;
			guint32             version = 0;
			guint64             seq = 0;
			guint64             tick = 0;
			GVariantBuilder     b;
			gsize               n;

			g_variant_ref_sink (v);
			g_variant_get (v, "(u&stt@a(sytttay)@as)", &version, &zone, &seq, &tick, &updates, &removals);
			g_variant_builder_init (&b, G_VARIANT_TYPE ("a(sytttay)"));
			for (n = g_variant_n_children (updates); n > 0; n--)
			{
				g_autoptr(GVariant) child = g_variant_get_child_value (updates, n - 1);

				g_variant_builder_add_value (&b, child);
			}
			turned = g_variant_ref_sink (g_variant_new ("(ustt@a(sytttay)@as)", version, zone, seq + 100000 + round, tick,
			                                            g_variant_builder_end (&b), removals));
			wire = g_variant_get_data_as_bytes (turned);
		}

		lrg_mmo_destruction_replica_get_counters (client, NULL, NULL, &snapshots_before, NULL);
		if (lrg_mmo_destruction_replica_apply_bytes (client, wire, &sequence, &error))
			accepted++;
		else
		{
			g_assert_nonnull (error);
			refused++;
		}
		lrg_mmo_destruction_replica_get_counters (client, NULL, NULL, &snapshots_after, NULL);
		loaded += (guint) (snapshots_after - snapshots_before);
		/* the invariant: as loaded, or the server's block */
		for (i = 0; i < MULTI_BOXES; i++)
		{
			g_autofree gchar *id = g_strdup_printf ("b%u", i);
			guint64           now = checksum_of (cworld, id);

			if (now != intact[i])
			{
				g_assert_cmpuint (now, ==, right[i]);
				g_assert_true (snapshots_equal (world, cworld, id));
			}
		}
		g_assert_cmpuint (lrg_mmo_destruction_replica_get_n_transfers (client), <=, 3);
		/* now and then the client starts over, with or without its parts */
		if (round % 257 == 256)
		{
			lrg_destruction_world_restore_all (cworld);
			if (round % 2 == 0)
				lrg_mmo_destruction_replica_reset (client);
			else
				lrg_mmo_destruction_replica_reset_keeping_transfers (client);
			next = 0;
		}
	}
	g_test_message ("transfer fuzz: %u deliveries, %u accepted, %u refused, %u snapshots loaded", deliveries, accepted,
	                refused, loaded);
	g_assert_cmpuint (accepted, >, deliveries / 20);
	g_assert_cmpuint (refused, >, deliveries / 4);
	g_rand_free (rng);

	/* after all that: reset, the right pages in order, the server's world */
	lrg_destruction_world_restore_all (cworld);
	lrg_mmo_destruction_replica_reset (client);
	for (i = 0; i < pages->len; i++)
	{
		g_autoptr(GError) error = NULL;
		guint64           sequence = 0;

		g_assert_true (lrg_mmo_destruction_replica_apply_bytes (client, g_ptr_array_index (pages, i), &sequence, &error));
		g_assert_no_error (error);
	}
	g_assert_true (worlds_equal (world, cworld));
	g_assert_cmpuint (lrg_mmo_destruction_replica_get_n_transfers (client), ==, 0);
}

/* ==========================================================================
 * 0.25.1: LrgDebrisManager:cross-owner-order on the server
 * ========================================================================== */

/* snapshot_size_of:
 * The size of one mesh's snapshot now. */
static gsize
snapshot_size_of (MeshSide *side,
                  guint     i)
{
	g_autoptr(GBytes) snapshot = lrg_destructible_save_snapshot (LRG_DESTRUCTIBLE (side->things[i]));

	return g_bytes_get_size (snapshot);
}

/* update_of:
 * The kind of the update a page carries for @id, or -1. */
static gint
update_of (GVariant    *page,
           const gchar *id)
{
	gsize n = 0;
	gsize i;

	page_counts (page, &n, NULL);
	for (i = 0; i < n; i++)
	{
		const gchar *the_id = NULL;
		guchar       kind = 0;

		update_at (page, i, &the_id, &kind, NULL, NULL, NULL);
		if (strcmp (the_id, id) == 0)
			return (gint) kind;
	}
	return -1;
}

/* With cross-owner-order a mesh's snapshot carries where every other
 * owner's rubble stands, so its size moves while its own revision
 * stands still. A snapshot found too large while another mesh's rubble
 * lay around must be sent once that rubble is gone: the verdict is not
 * kept for the revision. */
static void
test_cross_owner_oversize (void)
{
	MeshSide                               server_side;
	MeshSide                               client_side;
	g_autoptr(LrgMmoDestructionReplicator) server = NULL;
	g_autoptr(LrgMmoDestructionReplica)    client = NULL;
	g_autoptr(GError)                      error = NULL;
	gsize                                  alone;
	gsize                                  with;
	guint64                                revision;
	guint64                                sequence = 0;
	guint                                  limit;
	guint                                  i;

	mesh_side_init (&server_side, 60.0);
	mesh_side_init (&client_side, 60.0);
	g_object_set (lrg_destruction_world_get_debris_manager (server_side.world), "cross-owner-order", TRUE, NULL);
	server = lrg_mmo_destruction_replicator_new (server_side.world, ZONE);
	client = lrg_mmo_destruction_replica_new (client_side.world, ZONE);
	g_object_set (server, "max-events-per-destructible", 0u, NULL);

	/* the first mesh is shelled and its rubble comes to rest */
	mesh_blast (&server_side, 0.0, 0.8, 1.5, 2.0e5, 72);
	for (i = 0; i < 3000; i++)
	{
		mesh_side_step (&server_side);
		if (lrg_mmo_destruction_replicator_refresh (server) == 0 && mesh_all_asleep (&server_side))
			break;
	}
	g_assert_cmpuint (i, <, 3000);
	mesh_side_step (&server_side);
	g_assert_cmpuint (lrg_mmo_destruction_replicator_refresh (server), ==, 0);
	alone = snapshot_size_of (&server_side, 0);
	revision = lrg_mmo_destruction_replicator_get_revision (server, mesh_ids[0]);
	g_assert_cmpuint (revision, >, 0);

	/* the second is shelled: its rubble is in every snapshot now */
	mesh_blast (&server_side, 8.0, 1.0, 1.8, 5.0e5, 71);
	for (i = 0; i < 5; i++)
	{
		mesh_side_step (&server_side);
		lrg_mmo_destruction_replicator_refresh (server);
	}
	with = snapshot_size_of (&server_side, 0);
	g_test_message ("cross-owner: the first mesh's snapshot is %" G_GSIZE_FORMAT " bytes alone, %" G_GSIZE_FORMAT
	                " with the other's rubble", alone, with);
	g_assert_cmpuint (with, >, alone + 100);
	/* its own state did not move */
	g_assert_cmpuint (lrg_mmo_destruction_replicator_get_revision (server, mesh_ids[0]), ==, revision);

	/* a limit between the two: too large now */
	limit = (guint) (alone + (with - alone) / 2);
	g_object_set (server, "max-snapshot-bytes", limit, NULL);
	for (i = 0; i < 3; i++)
	{
		g_autoptr(GVariant) page = lrg_mmo_destruction_replicator_build_page (server, 1, 0, 0, 0, 100, 1 << 20, NULL,
		                                                                      &error);

		g_assert_no_error (error);
		g_assert_cmpint (update_of (page, mesh_ids[0]), ==, -1);
		g_assert_true (lrg_mmo_destruction_replica_apply_page (client, page, &sequence, &error));
		g_assert_no_error (error);
		g_assert_true (lrg_mmo_destruction_replicator_acknowledge (server, 1, sequence, NULL));
		g_assert_cmpuint (snapshot_size_of (&server_side, 0), >, limit);
		mesh_side_step (&server_side);
		lrg_mmo_destruction_replicator_refresh (server);
	}
	g_assert_cmpuint (lrg_mmo_destruction_replica_get_revision (client, mesh_ids[0]), ==, 0);

	/* the second mesh is put back: its rubble goes, the first mesh's
	 * snapshot fits, and its revision is still the one that was refused */
	lrg_destructible_restore (LRG_DESTRUCTIBLE (server_side.things[1]));
	mesh_side_step (&server_side);
	lrg_mmo_destruction_replicator_refresh (server);
	g_assert_cmpuint (snapshot_size_of (&server_side, 0), <=, limit);
	g_assert_cmpuint (lrg_mmo_destruction_replicator_get_revision (server, mesh_ids[0]), ==, revision);
	{
		g_autoptr(GVariant) page = lrg_mmo_destruction_replicator_build_page (server, 1, 0, 0, 0, 100, 1 << 20, NULL,
		                                                                      &error);

		g_assert_no_error (error);
		g_assert_cmpint (update_of (page, mesh_ids[0]), ==, LRG_MMO_DESTRUCTION_UPDATE_SNAPSHOT);
		g_assert_true (lrg_mmo_destruction_replica_apply_page (client, page, &sequence, &error));
		g_assert_no_error (error);
		g_assert_true (lrg_mmo_destruction_replicator_acknowledge (server, 1, sequence, NULL));
	}
	g_assert_cmpuint (lrg_mmo_destruction_replica_get_revision (client, mesh_ids[0]), ==, revision);
	g_assert_cmpuint (checksum_of (client_side.world, mesh_ids[0]), ==, checksum_of (server_side.world, mesh_ids[0]));

	g_clear_object (&server);
	g_clear_object (&client);
	mesh_side_clear (&server_side);
	mesh_side_clear (&client_side);
}

/* staggered_join:
 * Two meshes are shelled; a client joins over 1 KiB pages, so each
 * snapshot is a page of its own: the first mesh's of one tick, then,
 * @gap steps later (both sides stepping, the first mesh's rubble still
 * moving), the second mesh's of that later tick. No page after that.
 * Returns on how many of the @steps steps that follow (from the second
 * on: a mesh's own state can differ on the step of a load) the client
 * was not the server's copy: the meshes' state checksums, both owners'
 * debris records, or the debris manager's state. */
static guint
staggered_join (gboolean cross_owner,
                guint    gap,
                guint    steps)
{
	MeshSide                               server_side;
	MeshSide                               client_side;
	g_autoptr(LrgMmoDestructionReplicator) server = NULL;
	g_autoptr(LrgMmoDestructionReplica)    client = NULL;
	g_autoptr(GError)                      error = NULL;
	LrgSimStateful                        *server_debris;
	LrgSimStateful                        *client_debris;
	guint64                                sequence = 0;
	guint                                  off = 0;
	guint                                  k;
	guint                                  i;

	mesh_side_init (&server_side, 3.0);
	mesh_side_init (&client_side, 3.0);
	server_debris = LRG_SIM_STATEFUL (lrg_destruction_world_get_debris_manager (server_side.world));
	client_debris = LRG_SIM_STATEFUL (lrg_destruction_world_get_debris_manager (client_side.world));
	/* the server's switch; the client needs none */
	g_object_set (server_debris, "cross-owner-order", cross_owner, NULL);
	server = lrg_mmo_destruction_replicator_new (server_side.world, ZONE);
	client = lrg_mmo_destruction_replica_new (client_side.world, ZONE);
	g_object_set (server, "max-events-per-destructible", 0u, NULL);

	mesh_blast (&server_side, 8.0, 1.0, 1.8, 5.0e5, 71);
	mesh_blast (&server_side, 0.0, 0.8, 1.5, 2.0e5, 72);
	for (i = 0; i < 20; i++)
	{
		mesh_side_step (&server_side);
		lrg_mmo_destruction_replicator_refresh (server);
	}
	for (k = 0; k < 2; k++)
	{
		g_autoptr(GVariant) page = lrg_mmo_destruction_replicator_build_page (server, 1, 4, 0, 0, 100, 1024, NULL, &error);
		const gchar        *id = NULL;
		guchar              kind = 0;
		gsize               n = 0;

		/* one snapshot, alone: the round-robin head */
		g_assert_no_error (error);
		page_counts (page, &n, NULL);
		g_assert_cmpuint (n, ==, 1);
		update_at (page, 0, &id, &kind, NULL, NULL, NULL);
		g_assert_cmpuint (kind, ==, LRG_MMO_DESTRUCTION_UPDATE_SNAPSHOT);
		g_assert_cmpstr (id, ==, mesh_ids[k == 0 ? 1 : 0]);
		g_assert_true (lrg_mmo_destruction_replica_apply_page (client, page, &sequence, &error));
		g_assert_no_error (error);
		g_assert_true (lrg_mmo_destruction_replicator_acknowledge (server, 1, sequence, NULL));
		if (k == 1)
			break;
		/* the client holds one mesh of this tick and the other intact */
		for (i = 0; i < gap; i++)
		{
			mesh_side_step (&server_side);
			mesh_side_step (&client_side);
			lrg_mmo_destruction_replicator_refresh (server);
		}
	}
	/* from here on the client is on its own */
	mesh_side_step (&server_side);
	mesh_side_step (&client_side);
	for (i = 0; i < steps; i++)
	{
		mesh_side_step (&server_side);
		mesh_side_step (&client_side);
		/* (the owners' record blocks themselves are not compared: the
		 * server's are version 3, the client's manager writes version 2;
		 * what they hold is in the manager's state) */
		if (checksum_of (server_side.world, mesh_ids[0]) != checksum_of (client_side.world, mesh_ids[0]) ||
		    checksum_of (server_side.world, mesh_ids[1]) != checksum_of (client_side.world, mesh_ids[1]) ||
		    lrg_sim_stateful_checksum (server_debris) != lrg_sim_stateful_checksum (client_debris))
			off++;
	}
	g_clear_object (&server);
	g_clear_object (&client);
	mesh_side_clear (&server_side);
	mesh_side_clear (&client_side);
	return off;
}

/* What tests/test-debris-order.c asserts of the manager (staggered),
 * through the replicator and the replica: a client that gets two
 * owners' snapshots on different pages, of different ticks, and steps
 * in between is the server's copy from the step after the last load on,
 * while the rubble moves, rests, is frozen, fades and is removed. */
static void
test_cross_owner_staggered (void)
{
	static const guint gaps[] = { 1, 7, 25 };
	guint              g;

	for (g = 0; g < G_N_ELEMENTS (gaps); g++)
	{
		guint off = staggered_join (FALSE, gaps[g], 420);
		guint on = staggered_join (TRUE, gaps[g], 420);

		g_test_message ("staggered join, %u steps apart: %u of 420 steps differ without cross-owner-order, %u with",
		                gaps[g], off, on);
		g_assert_cmpuint (on, ==, 0);
		/* and it is this property that does it: 25 steps apart the
		 * client of a server without it never is the server's copy */
		if (gaps[g] == 25)
			g_assert_cmpuint (off, ==, 420);
	}
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);

	g_test_add_func ("/mmo-destruction/basics", test_basics);
	g_test_add_func ("/mmo-destruction/viewer-limit", test_viewer_limit);
	g_test_add_func ("/mmo-destruction/near-viewer-gets-events", test_near_viewer_gets_events);
	g_test_add_func ("/mmo-destruction/far-viewer-then-near", test_far_viewer_then_near);
	g_test_add_func ("/mmo-destruction/late-joiner", test_late_joiner);
	g_test_add_func ("/mmo-destruction/pending-until-ack", test_pending_until_ack);
	g_test_add_func ("/mmo-destruction/budget", test_budget);
	g_test_add_func ("/mmo-destruction/oversized-state", test_oversized_state);
	g_test_add_func ("/mmo-destruction/split-events", test_split_events);
	g_test_add_func ("/mmo-destruction/order-and-focus", test_order_and_focus);
	g_test_add_func ("/mmo-destruction/fairness", test_fairness);
	g_test_add_func ("/mmo-destruction/shared-encodings", test_shared_encodings);
	g_test_add_func ("/mmo-destruction/removal", test_removal);
	g_test_add_func ("/mmo-destruction/forget", test_forget);
	g_test_add_func ("/mmo-destruction/multi-target", test_multi_target);
	g_test_add_func ("/mmo-destruction/drift", test_drift);
	g_test_add_func ("/mmo-destruction/event-grace", test_event_grace);
	g_test_add_func ("/mmo-destruction/unexplained-change", test_unexplained_change);
	g_test_add_func ("/mmo-destruction/hostile-pages", test_hostile_pages);
	g_test_add_func ("/mmo-destruction/rollback", test_rollback);
	g_test_add_func ("/mmo-destruction/deformable-mesh", test_deformable_mesh);
	g_test_add_func ("/mmo-destruction/voxel-late-joiner", test_voxel_late_joiner);
	g_test_add_func ("/mmo-destruction/voxel-snapshot-limit", test_voxel_snapshot_limit);
	g_test_add_func ("/mmo-destruction/mesh-late-joiner", test_mesh_late_joiner);
	g_test_add_func ("/mmo-destruction/mesh-snapshot-0-18-0", test_mesh_snapshot_0_18_0);
	g_test_add_func ("/mmo-destruction/vehicle-late-joiner", test_vehicle_late_joiner);
	g_test_add_func ("/mmo-destruction/flat-types", test_flat_types);
	g_test_add_func ("/mmo-destruction/heightfield", test_heightfield);
	g_test_add_func ("/mmo-destruction/parts-voxel-late-joiner", test_parts_voxel_late_joiner);
	g_test_add_func ("/mmo-destruction/parts-change-during-transfer", test_parts_change_during_transfer);
	g_test_add_func ("/mmo-destruction/parts-fairness", test_parts_fairness);
	g_test_add_func ("/mmo-destruction/parts-interrupted", test_parts_interrupted);
	g_test_add_func ("/mmo-destruction/parts-off-is-unchanged", test_parts_off_is_unchanged);
	g_test_add_func ("/mmo-destruction/parts-hostile", test_parts_hostile);
	g_test_add_func ("/mmo-destruction/parts-old-replica", test_parts_old_replica);
	g_test_add_func ("/mmo-destruction/parts-fuzz", test_parts_fuzz);
	g_test_add_func ("/mmo-destruction/negotiation-mixed", test_negotiation_mixed);
	g_test_add_func ("/mmo-destruction/parts-resume", test_parts_resume);
	g_test_add_func ("/mmo-destruction/parts-concurrent", test_parts_concurrent);
	g_test_add_func ("/mmo-destruction/parts-transfer-fuzz", test_parts_transfer_fuzz);
	g_test_add_func ("/mmo-destruction/cross-owner-oversize", test_cross_owner_oversize);
	g_test_add_func ("/mmo-destruction/cross-owner-staggered", test_cross_owner_staggered);
	g_test_add_func ("/mmo-destruction/determinism", test_determinism);
	g_test_add_func ("/mmo-destruction/fuzz", test_fuzz);
	return g_test_run ();
}
