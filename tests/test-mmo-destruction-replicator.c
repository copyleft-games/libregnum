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
 * page back; a real LrgDeformableMesh; determinism; and a fuzz loop of
 * random damage, moves, lost acknowledgements, steps and removals that
 * must end in equal checksums (LRG_TEST_FUZZ_ROUNDS for a deeper run).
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
		g_autoptr(GVariant) p_version = craft (2, ZONE, 900, "b0", 0, 2, 3, rec, 128, TRUE, NULL);
		g_autoptr(GVariant) p_zone = craft (1, "other", 900, "b0", 0, 2, 3, rec, 128, TRUE, NULL);
		g_autoptr(GVariant) p_sequence = craft (1, ZONE, 0, "b0", 0, 2, 3, rec, 128, TRUE, NULL);
		g_autoptr(GVariant) p_unknown = craft (1, ZONE, 900, "nobody", 0, 0, 1, rec, 128, TRUE, NULL);
		g_autoptr(GVariant) p_empty_id = craft (1, ZONE, 900, "", 0, 0, 1, rec, 128, TRUE, NULL);
		g_autoptr(GVariant) p_gap = craft (1, ZONE, 900, "b0", 0, 1, 3, rec, 128, TRUE, NULL);
		g_autoptr(GVariant) p_ahead = craft (1, ZONE, 900, "b0", 0, 5, 6, rec, 128, TRUE, NULL);
		g_autoptr(GVariant) p_backward = craft (1, ZONE, 900, "b0", 0, 2, 2, rec, 128, TRUE, NULL);
		g_autoptr(GVariant) p_too_many = craft (1, ZONE, 900, "b0", 0, 2, 3, two, 256, TRUE, NULL);
		g_autoptr(GVariant) p_check = craft (1, ZONE, 900, "b0", 0, 2, 3, rec, 128, FALSE, NULL);
		g_autoptr(GVariant) p_size = craft (1, ZONE, 900, "b0", 0, 2, 3, rec, 127, TRUE, NULL);
		g_autoptr(GVariant) p_none = craft (1, ZONE, 900, "b0", 0, 2, 3, rec, 0, TRUE, NULL);
		g_autoptr(GVariant) p_kind = craft (1, ZONE, 900, "b0", 7, 2, 3, rec, 128, TRUE, NULL);
		g_autoptr(GVariant) p_old_snap = craft (1, ZONE, 900, "b0", 1, 0, 2, raw, state_size, TRUE, NULL);
		g_autoptr(GVariant) p_snap_base = craft (1, ZONE, 900, "b0", 1, 2, 9, raw, state_size, TRUE, NULL);
		g_autoptr(GVariant) p_snap_cut = craft (1, ZONE, 900, "b0", 1, 0, 9, raw, state_size - 3, TRUE, NULL);
		g_autoptr(GVariant) p_snap_junk = craft (1, ZONE, 900, "b0", 1, 0, 9, rec, 128, TRUE, NULL);
		g_autoptr(GVariant) p_both = craft (1, ZONE, 900, "b0", 0, 2, 3, rec, 128, TRUE, "b0");
		g_autoptr(GVariant) p_bad_removal = craft (1, ZONE, 900, NULL, 0, 0, 0, NULL, 0, TRUE, "");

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
		page = craft (1, ZONE, 900, "b0", 0, 2, 3, bad, 128, TRUE, NULL);
		expect_refused (client, page, G_IO_ERROR_INVALID_DATA);
	}

	/* --- a snapshot over the client's limit --- */
	{
		g_autoptr(GVariant) page = craft (1, ZONE, 900, "b0", 1, 0, 9, raw, state_size, TRUE, NULL);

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
 * Determinism and the fuzz loop
 * ========================================================================== */

/* one client of the scripted session */
typedef struct
{
	LrgDestructionWorld      *world;
	LrgMmoDestructionReplica *replica;
	guint64                   viewer;
	gdouble                   x;
	gboolean                  connected;
} Peer;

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

#define SESSION_BOXES (24)
#define SESSION_PEERS (4)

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
	g_autoptr(LrgMmoDestructionReplicator) server = lrg_mmo_destruction_replicator_new (world, ZONE);
	GRand                                 *rng = g_rand_new_with_seed (seed);
	Peer                                   peers[SESSION_PEERS];
	guint64                                digest = G_GUINT64_CONSTANT (0xcbf29ce484222325);
	guint64                                next_viewer = 1;
	guint64                                next_seed = 1;
	guint                                  round;
	guint                                  i;

	g_object_set (server, "max-events-per-destructible", 6u, NULL);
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
		lrg_destruction_world_step (world, 1.0 / 60.0);
		lrg_mmo_destruction_replicator_refresh (server);
	}
	g_assert_cmpuint (lrg_mmo_destruction_replicator_refresh (server), ==, 0);
	for (i = 0; i < SESSION_PEERS; i++)
	{
		PumpStats stats;

		if (!peers[i].connected)
			continue;
		pump (server, peers[i].replica, peers[i].viewer, 100.0, 10000.0, 2048, &stats);
		g_assert_true (worlds_equal (world, peers[i].world));
		digest = (digest ^ lrg_sim_stateful_checksum (LRG_SIM_STATEFUL (peers[i].world))) * G_GUINT64_CONSTANT (0x100000001b3);
		peer_disconnect (&peers[i]);
	}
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
	for (i = 0; i < sessions; i++)
		run_session (7000 + i, rounds);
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
	g_test_add_func ("/mmo-destruction/determinism", test_determinism);
	g_test_add_func ("/mmo-destruction/fuzz", test_fuzz);
	return g_test_run ();
}
