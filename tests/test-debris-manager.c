/* test-debris-manager.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgDebrisManager against a real LrgDynamicsWorld: piece bookkeeping
 * (ids, owners, tags, lookups), the fade curve and removal after
 * lifetime + fade (the body leaves the dynamics world), the budget
 * (oldest first), settling (a resting body is frozen and announced),
 * distance culling, bodies evicted by the world's bounds, owners,
 * clearing, removal signals, time without a dynamics world, and the
 * rollback state (round trip, every truncation and inconsistent records
 * refused without changes), and the per-owner records a destructible's
 * snapshot carries (0.17: round trip between two managers, every
 * truncation and every flipped byte refused with nothing changed,
 * inconsistent records, an unknown owner, a load onto pieces the manager
 * already has, and the rollback state's layout left alone).
 */

#include <math.h>
#include <string.h>
#include <libregnum.h>

/* make_dynamics:
 * A world with a floor at y = 0 and quick sleeping. */
static LrgDynamicsWorld *
make_dynamics (void)
{
	LrgDynamicsWorld *dyn = lrg_dynamics_world_new ();
	const gfloat      up[3] = { 0.0f, 1.0f, 0.0f };
	guint             plane;

	g_assert_true (lrg_dynamics_world_add_plane (dyn, up, 0.0f, &plane, NULL));
	g_assert_true (lrg_dynamics_world_set_sleep (dyn, 0.01f, 10, NULL));
	return dyn;
}

/* add_ball:
 * A dynamic ball at height @y; returns its body id. */
static guint
add_ball (LrgDynamicsWorld *dyn,
          gfloat            x,
          gfloat            y)
{
	const gfloat p[3] = { x, y, 0.0f };
	guint body = 0;

	g_assert_true (lrg_dynamics_world_add_sphere (dyn, LRG_DYNAMICS_BODY_DYNAMIC, 1.0f, 0.2f, p, NULL, &body, NULL));
	return body;
}

/* body_exists:
 * Whether the dynamics world still knows @body. */
static gboolean
body_exists (LrgDynamicsWorld *dyn,
             guint             body)
{
	gfloat p[3];

	return lrg_dynamics_world_get_position (dyn, body, p, NULL);
}

static void
count_removed (LrgDebrisManager *m,
               guint             piece,
               guint             body,
               gpointer          user_data)
{
	(*(guint *) user_data)++;
}

static void
test_bookkeeping (void)
{
	g_autoptr(LrgDebrisManager) m = lrg_debris_manager_new ();
	g_autoptr(GArray) ids = NULL;
	guint a;
	guint b;

	g_assert_null (lrg_debris_manager_get_dynamics (m));
	a = lrg_debris_manager_add_piece (m, 10, 0.5, 3.0, "wall", 4);
	b = lrg_debris_manager_add_piece (m, 11, -1.0, NAN, "door", 9);
	g_assert_cmpuint (a, ==, 1);
	g_assert_cmpuint (b, ==, 2);
	g_assert_cmpuint (lrg_debris_manager_get_piece_count (m), ==, 2);
	g_assert_true (lrg_debris_manager_has_piece (m, a));
	g_assert_false (lrg_debris_manager_has_piece (m, 99));
	g_assert_cmpuint (lrg_debris_manager_get_piece_body (m, a), ==, 10);
	g_assert_cmpuint (lrg_debris_manager_get_piece_body (m, 99), ==, G_MAXUINT);
	g_assert_cmpstr (lrg_debris_manager_get_piece_owner (m, b), ==, "door");
	g_assert_null (lrg_debris_manager_get_piece_owner (m, 99));
	g_assert_cmpuint (lrg_debris_manager_get_piece_tag (m, a), ==, 4);
	g_assert_cmpuint (lrg_debris_manager_get_piece_tag (m, 99), ==, G_MAXUINT);
	/* bad volumes and lifetimes become 0 */
	g_assert_cmpfloat (lrg_debris_manager_get_piece_volume (m, a), ==, 0.5);
	g_assert_cmpfloat (lrg_debris_manager_get_piece_volume (m, b), ==, 0.0);
	g_assert_cmpfloat (lrg_debris_manager_get_piece_volume (m, 99), ==, 0.0);
	g_assert_cmpfloat (lrg_debris_manager_get_total_volume (m), ==, 0.5);
	g_assert_cmpuint (lrg_debris_manager_find_piece (m, "door", 9), ==, b);
	g_assert_cmpuint (lrg_debris_manager_find_piece (m, "door", 8), ==, 0);
	g_assert_cmpfloat (lrg_debris_manager_get_piece_age (m, 99), ==, -1.0);
	g_assert_false (lrg_debris_manager_is_piece_settled (m, 99));
	ids = lrg_debris_manager_get_piece_ids (m);
	g_assert_cmpuint (ids->len, ==, 2);
	g_assert_cmpuint (g_array_index (ids, guint, 0), ==, a);
	g_assert_cmpuint (g_array_index (ids, guint, 1), ==, b);

	/* without dynamics the manager only keeps time */
	lrg_debris_manager_update (m, 1.0, NULL);
	g_assert_cmpfloat (lrg_debris_manager_get_piece_age (m, a), ==, 1.0);
	lrg_debris_manager_update (m, NAN, NULL);
	g_assert_cmpfloat (lrg_debris_manager_get_piece_age (m, a), ==, 1.0);
	g_assert_true (lrg_debris_manager_remove_piece (m, a, FALSE));
	g_assert_false (lrg_debris_manager_remove_piece (m, a, FALSE));
	/* ids never come back */
	g_assert_cmpuint (lrg_debris_manager_add_piece (m, 12, 1.0, 0.0, "x", 0), ==, 3);
}

static void
test_fade_and_lifetime (void)
{
	g_autoptr(LrgDebrisManager) m = lrg_debris_manager_new ();
	g_autoptr(LrgDynamicsWorld) dyn = make_dynamics ();
	guint body = add_ball (dyn, 0.0f, 0.2f);
	guint forever = add_ball (dyn, 3.0f, 0.2f);
	guint piece;
	guint keeper;
	guint removed = 0;

	lrg_debris_manager_set_dynamics (m, dyn);
	g_object_set (m, "fade-time", 2.0, "freeze-delay", 0.0, NULL);
	g_signal_connect (m, "piece-removed", G_CALLBACK (count_removed), &removed);
	piece = lrg_debris_manager_add_piece (m, body, 0.1, 5.0, "o", 0);
	keeper = lrg_debris_manager_add_piece (m, forever, 0.1, 0.0, "o", 1);

	/* opaque through the lifetime, then a linear fade over fade-time */
	lrg_debris_manager_update (m, 5.0, NULL);
	g_assert_cmpfloat (lrg_debris_manager_get_piece_fade (m, piece), ==, 1.0);
	lrg_debris_manager_update (m, 0.5, NULL);
	g_assert_cmpfloat_with_epsilon (lrg_debris_manager_get_piece_fade (m, piece), 0.75, 1e-12);
	lrg_debris_manager_update (m, 1.0, NULL);
	g_assert_cmpfloat_with_epsilon (lrg_debris_manager_get_piece_fade (m, piece), 0.25, 1e-12);
	g_assert_cmpuint (removed, ==, 0);
	/* past lifetime + fade: gone, and so is its body */
	lrg_debris_manager_update (m, 0.5, NULL);
	g_assert_false (lrg_debris_manager_has_piece (m, piece));
	g_assert_cmpfloat (lrg_debris_manager_get_piece_fade (m, piece), ==, 0.0);
	g_assert_false (body_exists (dyn, body));
	g_assert_cmpuint (removed, ==, 1);
	/* a piece without a lifetime stays */
	g_assert_cmpfloat (lrg_debris_manager_get_piece_fade (m, keeper), ==, 1.0);
	g_assert_true (body_exists (dyn, forever));
}

static void
test_budget (void)
{
	g_autoptr(LrgDebrisManager) m = lrg_debris_manager_new ();
	g_autoptr(LrgDynamicsWorld) dyn = make_dynamics ();
	guint bodies[10];
	guint pieces[10];
	guint i;

	lrg_debris_manager_set_dynamics (m, dyn);
	g_object_set (m, "max-pieces", 4u, NULL);
	for (i = 0; i < 10; i++)
	{
		bodies[i] = add_ball (dyn, (gfloat) i, 1.0f);
		pieces[i] = lrg_debris_manager_add_piece (m, bodies[i], 0.01, 0.0, "pile", i);
	}
	/* over budget only matters at the next update: then the oldest go */
	g_assert_cmpuint (lrg_debris_manager_get_piece_count (m), ==, 10);
	lrg_debris_manager_update (m, 0.0, NULL);
	g_assert_cmpuint (lrg_debris_manager_get_piece_count (m), ==, 4);
	for (i = 0; i < 10; i++)
	{
		g_assert_cmpint (lrg_debris_manager_has_piece (m, pieces[i]), ==, i >= 6);
		g_assert_cmpint (body_exists (dyn, bodies[i]), ==, i >= 6);
	}
	/* 0 = no limit */
	g_object_set (m, "max-pieces", 0u, NULL);
	for (i = 0; i < 6; i++)
		lrg_debris_manager_add_piece (m, add_ball (dyn, (gfloat) i, 2.0f), 0.01, 0.0, "more", i);
	lrg_debris_manager_update (m, 0.0, NULL);
	g_assert_cmpuint (lrg_debris_manager_get_piece_count (m), ==, 10);
}

static void
count_settled (LrgDebrisManager *m,
               guint             piece,
               guint             body,
               gpointer          user_data)
{
	(*(guint *) user_data)++;
}

static void
test_settle (void)
{
	g_autoptr(LrgDebrisManager) m = lrg_debris_manager_new ();
	g_autoptr(LrgDynamicsWorld) dyn = make_dynamics ();
	guint body = add_ball (dyn, 0.0f, 0.5f);
	guint piece;
	guint settled = 0;
	guint i;
	gfloat before[3];
	gfloat after[3];

	lrg_debris_manager_set_dynamics (m, dyn);
	g_object_set (m, "freeze-delay", 0.5, NULL);
	g_signal_connect (m, "piece-settled", G_CALLBACK (count_settled), &settled);
	piece = lrg_debris_manager_add_piece (m, body, 0.01, 0.0, "o", 0);

	/* let it fall onto the floor and fall asleep */
	for (i = 0; i < 600 && !lrg_debris_manager_is_piece_settled (m, piece); i++)
	{
		lrg_dynamics_world_step (dyn, 1.0f / 60.0f, NULL, NULL);
		lrg_debris_manager_update (m, 1.0 / 60.0, NULL);
	}
	g_assert_true (lrg_debris_manager_is_piece_settled (m, piece));
	g_assert_cmpuint (settled, ==, 1);

	/* frozen: a push does not move it */
	lrg_dynamics_world_get_position (dyn, body, before, NULL);
	lrg_dynamics_world_set_linear_velocity (dyn, body, (gfloat[3]) { 5.0f, 0.0f, 0.0f }, NULL);
	for (i = 0; i < 30; i++)
		lrg_dynamics_world_step (dyn, 1.0f / 60.0f, NULL, NULL);
	lrg_dynamics_world_get_position (dyn, body, after, NULL);
	g_assert_cmpfloat (fabsf (after[0] - before[0]), <, 1e-4f);
	/* announced once */
	lrg_debris_manager_update (m, 1.0, NULL);
	g_assert_cmpuint (settled, ==, 1);
}

static void
test_cull_and_eviction (void)
{
	g_autoptr(LrgDebrisManager) m = lrg_debris_manager_new ();
	g_autoptr(LrgDynamicsWorld) dyn = make_dynamics ();
	const gfloat bmin[3] = { -50.0f, -50.0f, -50.0f };
	const gfloat bmax[3] = { 50.0f, 50.0f, 50.0f };
	const gdouble viewer[3] = { 0.0, 0.0, 0.0 };
	guint near = add_ball (dyn, 1.0f, 1.0f);
	guint far = add_ball (dyn, 30.0f, 1.0f);
	guint fly = add_ball (dyn, -1.0f, 1.0f);
	guint p_near;
	guint p_far;
	guint p_fly;
	guint i;

	lrg_debris_manager_set_dynamics (m, dyn);
	g_object_set (m, "cull-distance", 20.0, "freeze-delay", 0.0, NULL);
	p_near = lrg_debris_manager_add_piece (m, near, 0.01, 0.0, "o", 0);
	p_far = lrg_debris_manager_add_piece (m, far, 0.01, 0.0, "o", 1);
	p_fly = lrg_debris_manager_add_piece (m, fly, 0.01, 0.0, "o", 2);

	/* no viewer, no culling */
	lrg_debris_manager_update (m, 0.0, NULL);
	g_assert_cmpuint (lrg_debris_manager_get_piece_count (m), ==, 3);
	lrg_debris_manager_update (m, 0.0, viewer);
	g_assert_true (lrg_debris_manager_has_piece (m, p_near));
	g_assert_false (lrg_debris_manager_has_piece (m, p_far));
	g_assert_false (body_exists (dyn, far));

	/* a body thrown out of the world's bounds is evicted: the piece goes */
	g_assert_true (lrg_dynamics_world_set_bounds (dyn, bmin, bmax, NULL));
	lrg_dynamics_world_set_linear_velocity (dyn, fly, (gfloat[3]) { 0.0f, 3000.0f, 0.0f }, NULL);
	for (i = 0; i < 10; i++)
		lrg_dynamics_world_step (dyn, 1.0f / 60.0f, NULL, NULL);
	g_object_set (m, "cull-distance", 0.0, NULL);
	lrg_debris_manager_update (m, 1.0 / 60.0, viewer);
	g_assert_false (lrg_debris_manager_has_piece (m, p_fly));
	g_assert_true (lrg_debris_manager_has_piece (m, p_near));
}

static void
test_owner_and_clear (void)
{
	g_autoptr(LrgDebrisManager) m = lrg_debris_manager_new ();
	g_autoptr(LrgDynamicsWorld) dyn = make_dynamics ();
	guint removed = 0;
	guint i;

	lrg_debris_manager_set_dynamics (m, dyn);
	g_signal_connect (m, "piece-removed", G_CALLBACK (count_removed), &removed);
	for (i = 0; i < 6; i++)
		lrg_debris_manager_add_piece (m, add_ball (dyn, (gfloat) i, 1.0f), 0.01, 0.0, i % 2 ? "odd" : "even", i);
	g_assert_cmpuint (lrg_debris_manager_remove_owner (m, "odd"), ==, 3);
	g_assert_cmpuint (lrg_debris_manager_remove_owner (m, "odd"), ==, 0);
	g_assert_cmpuint (lrg_debris_manager_get_piece_count (m), ==, 3);
	g_assert_cmpuint (removed, ==, 3);
	lrg_debris_manager_clear (m);
	g_assert_cmpuint (lrg_debris_manager_get_piece_count (m), ==, 0);
	g_assert_cmpuint (removed, ==, 6);
	/* only the floor plane is left */
	g_assert_cmpuint (lrg_dynamics_world_get_body_count (dyn), ==, 1);
}

/* ==========================================================================
 * Rollback state
 * ========================================================================== */

static GBytes *
save (LrgDebrisManager *m)
{
	g_autoptr(LrgStateBuffer) b = lrg_state_buffer_new ();

	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (m), b);
	return lrg_state_buffer_to_bytes (b);
}

static void
test_state (void)
{
	g_autoptr(LrgDebrisManager) m = lrg_debris_manager_new ();
	g_autoptr(GBytes) saved = NULL;
	g_autoptr(GError) error = NULL;
	guint64 sum;
	gsize   n;
	gsize   cut;
	guint   i;

	g_assert_cmpstr (lrg_sim_stateful_get_state_id (LRG_SIM_STATEFUL (m)), ==, "debris-manager");
	for (i = 0; i < 5; i++)
		lrg_debris_manager_add_piece (m, 100 + i, 0.1 * i, 2.0, "o", i);
	lrg_debris_manager_update (m, 0.75, NULL);
	saved = save (m);
	sum = lrg_sim_stateful_checksum (LRG_SIM_STATEFUL (m));

	/* change everything, then roll back */
	lrg_debris_manager_remove_piece (m, 2, FALSE);
	lrg_debris_manager_add_piece (m, 7, 1.0, 1.0, "new", 0);
	lrg_debris_manager_update (m, 0.5, NULL);
	{
		g_autoptr(LrgStateBuffer) b = lrg_state_buffer_new_from_bytes (saved);

		g_assert_true (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (m), b, &error));
		g_assert_no_error (error);
	}
	g_assert_cmpuint (lrg_sim_stateful_checksum (LRG_SIM_STATEFUL (m)), ==, sum);
	g_assert_cmpfloat (lrg_debris_manager_get_piece_age (m, 3), ==, 0.75);
	/* body ids are not state: a piece the manager already had keeps its
	 * body; rebinding gives it a new one and keeps everything else */
	g_assert_cmpuint (lrg_debris_manager_get_piece_body (m, 3), ==, 102);
	g_assert_true (lrg_debris_manager_rebind_piece (m, 3, 555));
	g_assert_cmpuint (lrg_debris_manager_get_piece_body (m, 3), ==, 555);
	g_assert_cmpfloat (lrg_debris_manager_get_piece_age (m, 3), ==, 0.75);
	g_assert_cmpuint (lrg_debris_manager_get_piece_tag (m, 3), ==, 2);
	g_assert_cmpuint (lrg_sim_stateful_checksum (LRG_SIM_STATEFUL (m)), ==, sum);
	g_assert_false (lrg_debris_manager_rebind_piece (m, 99, 1));
	/* the id counter came back too: the next piece is 6 */
	g_assert_cmpuint (lrg_debris_manager_add_piece (m, 1, 1.0, 0.0, "o", 0), ==, 6);
	lrg_debris_manager_remove_piece (m, 6, FALSE);
	/* (that probe moved the id counter on: it is part of the state) */
	sum = lrg_sim_stateful_checksum (LRG_SIM_STATEFUL (m));

	/* a load that drops pieces tells listeners which ones */
	{
		g_autoptr(LrgDebrisManager) fresh = lrg_debris_manager_new ();
		g_autoptr(GBytes) empty = save (fresh);
		g_autoptr(LrgStateBuffer) b = lrg_state_buffer_new_from_bytes (empty);
		g_autoptr(GBytes) back = save (m);
		g_autoptr(LrgStateBuffer) b2 = lrg_state_buffer_new_from_bytes (back);
		guint removed = 0;
		gulong h = g_signal_connect (m, "piece-removed", G_CALLBACK (count_removed), &removed);

		g_assert_true (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (m), b, NULL));
		g_assert_cmpuint (removed, ==, 5);
		g_signal_handler_disconnect (m, h);
		g_assert_true (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (m), b2, NULL));
	}

	/* every truncation fails and changes nothing */
	g_bytes_get_data (saved, &n);
	for (cut = 0; cut < n; cut++)
	{
		g_autoptr(GBytes) part = g_bytes_new_from_bytes (saved, 0, cut);
		g_autoptr(LrgStateBuffer) b = lrg_state_buffer_new_from_bytes (part);

		g_assert_false (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (m), b, &error));
		g_clear_error (&error);
		g_assert_cmpuint (lrg_sim_stateful_checksum (LRG_SIM_STATEFUL (m)), ==, sum);
	}
}

static void
test_state_inconsistent (void)
{
	g_autoptr(LrgDebrisManager) m = lrg_debris_manager_new ();
	g_autoptr(GError) error = NULL;
	guint64 sum = lrg_sim_stateful_checksum (LRG_SIM_STATEFUL (m));
	guint   variant;

	/* hand-made states that read fine but make no sense */
	for (variant = 0; variant < 4; variant++)
	{
		g_autoptr(LrgStateBuffer) b = lrg_state_buffer_new ();

		lrg_state_buffer_write_uint32 (b, variant == 0 ? 0 : 5);      /* next id 0 is impossible */
		lrg_state_buffer_write_uint32 (b, variant == 3 ? 0xffffffffu : 2);
		/* piece 3, then piece (variant 1: 3 again; 2: 9 >= next id) */
		lrg_state_buffer_write_uint32 (b, 3);
		lrg_state_buffer_write_uint32 (b, 1);
		lrg_state_buffer_write_double (b, 0.1);
		lrg_state_buffer_write_double (b, 0.0);
		lrg_state_buffer_write_double (b, 0.0);
		lrg_state_buffer_write_double (b, 0.0);
		lrg_state_buffer_write_boolean (b, FALSE);
		lrg_state_buffer_write_string (b, "o");
		lrg_state_buffer_write_uint32 (b, 0);
		lrg_state_buffer_write_uint32 (b, variant == 1 ? 3 : 9);
		lrg_state_buffer_write_uint32 (b, 2);
		lrg_state_buffer_write_double (b, 0.1);
		lrg_state_buffer_write_double (b, 0.0);
		lrg_state_buffer_write_double (b, NAN);
		lrg_state_buffer_write_double (b, 0.0);
		lrg_state_buffer_write_boolean (b, FALSE);
		lrg_state_buffer_write_string (b, "o");
		lrg_state_buffer_write_uint32 (b, 0);
		lrg_state_buffer_rewind (b);
		g_assert_false (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (m), b, &error));
		g_assert_nonnull (error);
		g_clear_error (&error);
		g_assert_cmpuint (lrg_sim_stateful_checksum (LRG_SIM_STATEFUL (m)), ==, sum);
	}
}

/* ==========================================================================
 * Per-owner records (0.17)
 * ========================================================================== */

/* fnv64:
 * The checksum an owner block ends with (64-bit FNV-1a). */
static guint64
fnv64 (const guint8 *data,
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

/* owner_block:
 * A hand-made owner block in the version 1 layout (0.18.0 to 0.24.0: no
 * ids) of @n records (tag, volume, lifetime, age, sleep time, settled
 * per record in @v, six doubles each) with a correct checksum: for
 * records that are well-formed but make no sense. Version 2's own
 * hostile blocks are in tests/test-debris-order.c. */
static GBytes *
owner_block (guint32        magic,
             guint32        version,
             guint32        count,
             guint          n,
             const gdouble *v)
{
	g_autoptr(LrgStateBuffer) b = lrg_state_buffer_new ();
	const guint8             *data;
	gsize                     size = 0;
	guint                     i;

	lrg_state_buffer_write_uint32 (b, magic);
	lrg_state_buffer_write_uint32 (b, version);
	lrg_state_buffer_write_uint32 (b, count);
	for (i = 0; i < n; i++)
	{
		lrg_state_buffer_write_uint32 (b, (guint32) v[6 * i]);
		lrg_state_buffer_write_double (b, v[6 * i + 1]);
		lrg_state_buffer_write_double (b, v[6 * i + 2]);
		lrg_state_buffer_write_double (b, v[6 * i + 3]);
		lrg_state_buffer_write_double (b, v[6 * i + 4]);
		lrg_state_buffer_write_uint8 (b, (guint8) v[6 * i + 5]);
	}
	data = lrg_state_buffer_get_data (b, &size);
	lrg_state_buffer_write_uint64 (b, fnv64 (data, size));
	return lrg_state_buffer_to_bytes (b);
}

#define OWNER_MAGIC (0x4f44524cu)

/* owner_plain:
 * The block 0.18.0 to 0.24.0 wrote for the same pieces: a version 2
 * block (16 bytes, 41 a piece, checksum) without its id counter and its
 * ids, as version 1 (12 bytes, 37 a piece, checksum). */
static GBytes *
owner_plain (GBytes *block)
{
	GByteArray   *out = g_byte_array_new ();
	gsize         n = 0;
	const guint8 *d = g_bytes_get_data (block, &n);
	guint32       count;
	guint64       sum;
	guint8        tail[8];
	guint         i;

	g_assert_cmpuint (n, >=, 24);
	g_assert_cmpuint (d[4], ==, 2);
	count = (guint32) d[8] | ((guint32) d[9] << 8) | ((guint32) d[10] << 16) | ((guint32) d[11] << 24);
	g_assert_cmpuint (n, ==, 16 + 41 * (gsize) count + 8);
	g_byte_array_append (out, d, 12);
	out->data[4] = 1;
	for (i = 0; i < count; i++)
		g_byte_array_append (out, d + 16 + 41 * (gsize) i + 4, 37);
	sum = fnv64 (out->data, out->len);
	for (i = 0; i < 8; i++)
		tail[i] = (guint8) (sum >> (8 * i));
	g_byte_array_append (out, tail, 8);
	return g_byte_array_free_to_bytes (out);
}

/* The records of one owner travel from a manager to another: ages,
 * sleep times, settled flags, lifetimes and volumes arrive, bodies stay
 * local, and the rollback state's layout does not change. With a
 * version 2 block (0.24.1) the pieces arrive under the sender's ids and
 * another owner's piece on one of those ids is renumbered; with a
 * version 1 block (@data non-NULL: what 0.18.0 to 0.24.0 wrote) ids stay
 * local and other owners are left alone, as it was. */
static void
test_owner_round_trip (gconstpointer data)
{
	gboolean                    plain = data != NULL;
	g_autoptr(LrgDebrisManager) a = lrg_debris_manager_new ();
	g_autoptr(LrgDebrisManager) b = lrg_debris_manager_new ();
	g_autoptr(GBytes)           block = NULL;
	g_autoptr(GBytes)           again = NULL;
	g_autoptr(GBytes)           other = NULL;
	g_autoptr(GBytes)           state_before = NULL;
	g_autoptr(GBytes)           state_after = NULL;
	g_autoptr(GError)           error = NULL;
	guint                       count = 99;
	guint                       piece;
	guint                       i;

	/* a: two owners interleaved; "wall" has tags 10, 11, 12 */
	lrg_debris_manager_add_piece (a, 100, 0.5, 4.0, "wall", 10);
	lrg_debris_manager_add_piece (a, 200, 9.0, 1.0, "tower", 10);
	lrg_debris_manager_update (a, 0.25, NULL);
	lrg_debris_manager_add_piece (a, 101, 0.25, 0.0, "wall", 11);
	lrg_debris_manager_update (a, 0.5, NULL);
	lrg_debris_manager_add_piece (a, 102, 0.125, 8.0, "wall", 12);
	lrg_debris_manager_update (a, 0.125, NULL);

	/* saving is not a change: the rollback state is byte for byte what
	 * it was (its layout has no owner block in it) */
	state_before = save (a);
	block = lrg_debris_manager_save_owner (a, "wall");
	state_after = save (a);
	g_assert_true (g_bytes_equal (state_before, state_after));
	/* header 16 + 3 records of 41 + checksum 8 */
	g_assert_cmpuint (g_bytes_get_size (block), ==, 16 + 3 * 41 + 8);
	if (plain)
	{
		GBytes *old = owner_plain (block);

		g_bytes_unref (block);
		block = old;
		/* header 12 + 3 records of 37 + checksum 8 */
		g_assert_cmpuint (g_bytes_get_size (block), ==, 12 + 3 * 37 + 8);
	}
	g_assert_true (lrg_debris_manager_check_owner_state (block, &count, &error));
	g_assert_no_error (error);
	g_assert_cmpuint (count, ==, 3);
	g_assert_true (lrg_debris_manager_check_owner_state (block, NULL, NULL));
	/* the same pieces twice give the same bytes */
	again = lrg_debris_manager_save_owner (a, "wall");
	if (plain)
	{
		GBytes *old = owner_plain (again);

		g_bytes_unref (again);
		again = old;
	}
	g_assert_true (g_bytes_equal (block, again));

	/* b: another history (other ids), nothing of "wall" yet */
	for (i = 0; i < 7; i++)
		lrg_debris_manager_add_piece (b, 900 + i, 1.0, 3.0, "tower", i);
	other = lrg_debris_manager_save_owner (b, "tower");
	g_assert_true (lrg_debris_manager_load_owner (b, "wall", block, &error));
	g_assert_no_error (error);
	g_assert_cmpuint (lrg_debris_manager_get_piece_count (b), ==, 10);
	for (i = 0; i < 3; i++)
	{
		guint in_a = lrg_debris_manager_find_piece (a, "wall", 10 + i);

		piece = lrg_debris_manager_find_piece (b, "wall", 10 + i);
		g_assert_cmpuint (piece, !=, 0);
		/* new pieces, no body. Version 1: after everything b had, oldest
		 * first. Version 2: under a's ids (1, 3, 4) */
		g_assert_cmpuint (piece, ==, plain ? 8 + i : in_a);
		g_assert_cmpuint (lrg_debris_manager_get_piece_body (b, piece), ==, G_MAXUINT);
		g_assert_cmpstr (lrg_debris_manager_get_piece_owner (b, piece), ==, "wall");
		g_assert_cmpfloat (lrg_debris_manager_get_piece_age (b, piece), ==,
		                   lrg_debris_manager_get_piece_age (a, in_a));
		g_assert_cmpfloat (lrg_debris_manager_get_piece_volume (b, piece), ==,
		                   lrg_debris_manager_get_piece_volume (a, in_a));
		g_assert_cmpfloat (lrg_debris_manager_get_piece_fade (b, piece), ==,
		                   lrg_debris_manager_get_piece_fade (a, in_a));
	}
	g_assert_cmpfloat (lrg_debris_manager_get_piece_age (b, plain ? 8 : 1), ==, 0.875);
	g_assert_cmpfloat (lrg_debris_manager_get_piece_age (b, plain ? 10 : 4), ==, 0.125);
	/* the owner hands each piece its rebuilt body */
	g_assert_true (lrg_debris_manager_rebind_piece (b, plain ? 8 : 1, 41));
	g_assert_cmpuint (lrg_debris_manager_get_piece_body (b, plain ? 8 : 1), ==, 41);
	/* the other owner's records and bodies were not touched, and what b
	 * now holds for "wall" is what a holds. Version 1: the other owner's
	 * ids neither. Version 2: its pieces on the ids the block gave to
	 * "wall" (1, 3, 4: tags 0, 2, 3) moved above every id in use (8, 9,
	 * 10), and the next piece comes after them */
	{
		g_autoptr(GBytes) other_after = lrg_debris_manager_save_owner (b, "tower");
		g_autoptr(GBytes) arrived = lrg_debris_manager_save_owner (b, "wall");
		g_autoptr(GBytes) other_plain = owner_plain (other);
		g_autoptr(GBytes) other_after_plain = owner_plain (other_after);
		g_autoptr(GBytes) arrived_plain = owner_plain (arrived);
		g_autoptr(GBytes) sent = lrg_debris_manager_save_owner (a, "wall");
		g_autoptr(GBytes) sent_plain = owner_plain (sent);
		static const guint moved[7] = { 8, 2, 9, 10, 5, 6, 7 };

		/* (version 1 terms: the blocks now carry the manager's counter,
		 * which the three new pieces moved) */
		g_assert_true (g_bytes_equal (other_plain, other_after_plain) == plain);
		g_assert_false (g_bytes_equal (other, other_after));
		g_assert_true (g_bytes_equal (sent_plain, arrived_plain));
		for (i = 0; i < 7; i++)
		{
			piece = lrg_debris_manager_find_piece (b, "tower", i);
			g_assert_cmpuint (piece, ==, plain ? i + 1 : moved[i]);
			g_assert_cmpuint (lrg_debris_manager_get_piece_body (b, piece), ==, 900 + i);
		}
		if (!plain)
		{
			/* the same records for the three that moved, apart from
			 * their ids: tags 1, 4, 5, 6 come first now (ids 2, 5, 6, 7) */
			g_assert_cmpuint (g_bytes_get_size (other_plain), ==, g_bytes_get_size (other_after_plain));
			g_assert_cmpfloat (lrg_debris_manager_get_piece_volume (b, 8), ==, 1.0);
			g_assert_cmpfloat (lrg_debris_manager_get_piece_age (b, 9), ==, 0.0);
		}
		g_assert_cmpuint (lrg_debris_manager_add_piece (b, 7, 1.0, 1.0, "next", 0), ==, 11);
		g_assert_true (lrg_debris_manager_remove_piece (b, 11, FALSE));
	}
	/* and both age alike from here */
	lrg_debris_manager_update (a, 0.5, NULL);
	lrg_debris_manager_update (b, 0.5, NULL);
	{
		g_autoptr(GBytes) in_a = lrg_debris_manager_save_owner (a, "wall");
		g_autoptr(GBytes) in_b = lrg_debris_manager_save_owner (b, "wall");
		g_autoptr(GBytes) plain_a = owner_plain (in_a);
		g_autoptr(GBytes) plain_b = owner_plain (in_b);

		g_assert_true (g_bytes_equal (plain_a, plain_b));
	}
}

/* An owner the manager has never seen: saving gives a valid empty block;
 * loading an empty block onto an owner with pieces drops them (bodies
 * stay); loading for an unknown owner creates its pieces. */
static void
test_owner_unknown (void)
{
	g_autoptr(LrgDynamicsWorld) dyn = make_dynamics ();
	g_autoptr(LrgDebrisManager) m = lrg_debris_manager_new ();
	g_autoptr(GBytes)           empty = NULL;
	g_autoptr(GBytes)           full = NULL;
	g_autoptr(GError)           error = NULL;
	guint                       count = 99;
	guint                       removed = 0;
	guint                       body;

	lrg_debris_manager_set_dynamics (m, dyn);
	body = add_ball (dyn, 0.0f, 1.0f);
	lrg_debris_manager_add_piece (m, body, 1.0, 0.0, "crate", 0);
	lrg_debris_manager_add_piece (m, add_ball (dyn, 2.0f, 1.0f), 1.0, 0.0, "barrel", 0);

	empty = lrg_debris_manager_save_owner (m, "nobody");
	g_assert_cmpuint (g_bytes_get_size (empty), ==, 16 + 8);
	g_assert_true (lrg_debris_manager_check_owner_state (empty, &count, &error));
	g_assert_no_error (error);
	g_assert_cmpuint (count, ==, 0);
	full = lrg_debris_manager_save_owner (m, "crate");

	/* an empty block for an owner without pieces: nothing happens */
	g_signal_connect (m, "piece-removed", G_CALLBACK (count_removed), &removed);
	g_assert_true (lrg_debris_manager_load_owner (m, "nobody", empty, &error));
	g_assert_no_error (error);
	g_assert_cmpuint (lrg_debris_manager_get_piece_count (m), ==, 2);
	g_assert_cmpuint (removed, ==, 0);

	/* an empty block for "crate": its piece goes, announced; the body is
	 * the owner's and stays in the dynamics world */
	g_assert_true (lrg_debris_manager_load_owner (m, "crate", empty, &error));
	g_assert_no_error (error);
	g_assert_cmpuint (removed, ==, 1);
	g_assert_cmpuint (lrg_debris_manager_get_piece_count (m), ==, 1);
	g_assert_cmpuint (lrg_debris_manager_find_piece (m, "crate", 0), ==, 0);
	g_assert_true (body_exists (dyn, body));
	g_assert_cmpuint (lrg_debris_manager_find_piece (m, "barrel", 0), !=, 0);

	/* crate's old records for an owner the manager does not know: a new
	 * piece under the id the block names (crate's, 1), no body */
	g_assert_true (lrg_debris_manager_load_owner (m, "stranger", full, &error));
	g_assert_no_error (error);
	g_assert_cmpuint (lrg_debris_manager_find_piece (m, "stranger", 0), ==, 1);
	g_assert_cmpuint (lrg_debris_manager_get_piece_body (m, 1), ==, G_MAXUINT);
	g_assert_cmpuint (lrg_debris_manager_find_piece (m, "barrel", 0), ==, 2);
	/* nobody rebinds it: the next update finds no body and removes it */
	lrg_debris_manager_update (m, 1.0 / 60.0, NULL);
	g_assert_cmpuint (lrg_debris_manager_find_piece (m, "stranger", 0), ==, 0);
	g_assert_cmpuint (removed, ==, 2);
	g_signal_handlers_disconnect_by_func (m, G_CALLBACK (count_removed), &removed);
}

/* A load onto a manager that already has pieces for that owner: the
 * same tags keep their body and take the record; tags the block does
 * not have are dropped; tags only the block has are created. Version 2:
 * every piece ends up under the block's id, and the other owner's piece
 * that sat on one of them is renumbered. Version 1 (@data non-NULL):
 * the same tags keep their id, new pieces take the next ids, the other
 * owner's piece is as it was. */
static void
test_owner_merge (gconstpointer data)
{
	gboolean                    plain = data != NULL;
	g_autoptr(LrgDebrisManager) src = lrg_debris_manager_new ();
	g_autoptr(LrgDebrisManager) dst = lrg_debris_manager_new ();
	g_autoptr(GBytes)           block = NULL;
	g_autoptr(GBytes)           arrived = NULL;
	g_autoptr(GError)           error = NULL;
	guint                       removed = 0;

	/* the sender: tags 1, 2, 3, two seconds old, tag 2 a second younger */
	lrg_debris_manager_add_piece (src, 10, 1.0, 5.0, "house", 1);
	lrg_debris_manager_add_piece (src, 11, 2.0, 5.0, "house", 3);
	lrg_debris_manager_update (src, 1.0, NULL);
	lrg_debris_manager_add_piece (src, 12, 3.0, 6.0, "house", 2);
	lrg_debris_manager_update (src, 1.0, NULL);
	block = lrg_debris_manager_save_owner (src, "house");
	if (plain)
	{
		GBytes *old = owner_plain (block);

		g_bytes_unref (block);
		block = old;
	}

	/* the receiver: tags 0 and 3 of "house" (new), another owner between */
	g_assert_cmpuint (lrg_debris_manager_add_piece (dst, 70, 9.0, 1.0, "house", 0), ==, 1);
	g_assert_cmpuint (lrg_debris_manager_add_piece (dst, 80, 9.0, 1.0, "shed", 3), ==, 2);
	g_assert_cmpuint (lrg_debris_manager_add_piece (dst, 71, 9.0, 1.0, "house", 3), ==, 3);
	g_signal_connect (dst, "piece-removed", G_CALLBACK (count_removed), &removed);
	g_assert_true (lrg_debris_manager_load_owner (dst, "house", block, &error));
	g_assert_no_error (error);
	g_signal_handlers_disconnect_by_func (dst, G_CALLBACK (count_removed), &removed);

	if (plain)
	{
		/* tag 0 is gone; tag 3 kept id 3 and body 71 with the sender's record */
		g_assert_cmpuint (removed, ==, 1);
		g_assert_false (lrg_debris_manager_has_piece (dst, 1));
		g_assert_cmpuint (lrg_debris_manager_find_piece (dst, "house", 3), ==, 3);
		g_assert_cmpuint (lrg_debris_manager_get_piece_body (dst, 3), ==, 71);
		g_assert_cmpfloat (lrg_debris_manager_get_piece_age (dst, 3), ==, 2.0);
		g_assert_cmpfloat (lrg_debris_manager_get_piece_volume (dst, 3), ==, 2.0);
		/* tags 1 and 2 are new, in the block's order, without bodies */
		g_assert_cmpuint (lrg_debris_manager_find_piece (dst, "house", 1), ==, 4);
		g_assert_cmpuint (lrg_debris_manager_find_piece (dst, "house", 2), ==, 5);
		g_assert_cmpuint (lrg_debris_manager_get_piece_body (dst, 4), ==, G_MAXUINT);
		g_assert_cmpfloat (lrg_debris_manager_get_piece_age (dst, 5), ==, 1.0);
		/* the shed's piece is as it was */
		g_assert_cmpuint (lrg_debris_manager_get_piece_body (dst, 2), ==, 80);
		g_assert_cmpfloat (lrg_debris_manager_get_piece_volume (dst, 2), ==, 9.0);
	}
	else
	{
		/* the sender's ids: tag 1 is 1, tag 3 is 2, tag 2 is 3. Announced:
		 * tag 0 (dropped), the shed's piece (it sat on 2: now 4, past the
		 * sender's counter) and tag 3 (renumbered 3 -> 2) */
		g_assert_cmpuint (removed, ==, 3);
		g_assert_cmpuint (lrg_debris_manager_find_piece (dst, "house", 0), ==, 0);
		/* tag 3 kept body 71 and took the sender's record and id */
		g_assert_cmpuint (lrg_debris_manager_find_piece (dst, "house", 3), ==, 2);
		g_assert_cmpuint (lrg_debris_manager_get_piece_body (dst, 2), ==, 71);
		g_assert_cmpfloat (lrg_debris_manager_get_piece_age (dst, 2), ==, 2.0);
		g_assert_cmpfloat (lrg_debris_manager_get_piece_volume (dst, 2), ==, 2.0);
		/* tags 1 and 2 are new, without bodies */
		g_assert_cmpuint (lrg_debris_manager_find_piece (dst, "house", 1), ==, 1);
		g_assert_cmpuint (lrg_debris_manager_find_piece (dst, "house", 2), ==, 3);
		g_assert_cmpuint (lrg_debris_manager_get_piece_body (dst, 1), ==, G_MAXUINT);
		g_assert_cmpfloat (lrg_debris_manager_get_piece_age (dst, 3), ==, 1.0);
		/* the shed's piece: another id, nothing else */
		g_assert_cmpuint (lrg_debris_manager_find_piece (dst, "shed", 3), ==, 4);
		g_assert_cmpuint (lrg_debris_manager_get_piece_body (dst, 4), ==, 80);
		g_assert_cmpfloat (lrg_debris_manager_get_piece_volume (dst, 4), ==, 9.0);
		/* what "house" holds is the sender's block, id for id (the
		 * counter aside, which is past the shed's piece here) */
		{
			g_autoptr(GBytes) got = lrg_debris_manager_save_owner (dst, "house");
			gsize             n = g_bytes_get_size (block);

			g_assert_cmpuint (g_bytes_get_size (got), ==, n);
			g_assert_cmpmem ((const guint8 *) g_bytes_get_data (got, NULL) + 16, n - 24,
			                 (const guint8 *) g_bytes_get_data (block, NULL) + 16, n - 24);
		}
	}
	g_assert_cmpuint (lrg_debris_manager_get_piece_count (dst), ==, 4);

	/* the same records as the sender's, whatever the id order here; a
	 * second load of the same block changes nothing */
	g_assert_true (lrg_debris_manager_check_owner_state (block, NULL, NULL));
	{
		guint64 sum = lrg_sim_stateful_checksum (LRG_SIM_STATEFUL (dst));

		g_assert_true (lrg_debris_manager_load_owner (dst, "house", block, &error));
		g_assert_no_error (error);
		g_assert_cmpuint (lrg_sim_stateful_checksum (LRG_SIM_STATEFUL (dst)), ==, sum);
	}
	arrived = lrg_debris_manager_save_owner (dst, "house");
	if (plain)
	{
		GBytes *old = owner_plain (arrived);

		g_bytes_unref (arrived);
		arrived = old;
	}
	g_assert_cmpuint (g_bytes_get_size (arrived), ==, g_bytes_get_size (block));
}

/* Hostile blocks: every truncation, every single flipped byte, bytes
 * after the end, and well-formed records that make no sense. Each is
 * refused, and the manager is exactly as it was. */
static void
test_owner_hostile (void)
{
	g_autoptr(LrgDebrisManager) src = lrg_debris_manager_new ();
	g_autoptr(LrgDebrisManager) m = lrg_debris_manager_new ();
	g_autoptr(GBytes)           block = NULL;
	g_autoptr(GBytes)           before = NULL;
	g_autoptr(GError)           error = NULL;
	const guint8               *data;
	guint                       removed = 0;
	guint                       count = 7;
	gsize                       n = 0;
	gsize                       i;
	guint                       variant;

	lrg_debris_manager_add_piece (src, 1, 1.0, 5.0, "w", 4);
	lrg_debris_manager_add_piece (src, 2, 2.0, 5.0, "w", 5);
	lrg_debris_manager_update (src, 0.5, NULL);
	block = lrg_debris_manager_save_owner (src, "w");
	data = g_bytes_get_data (block, &n);

	/* the target has pieces of the same owner that a load would change */
	lrg_debris_manager_add_piece (m, 30, 7.0, 1.0, "w", 4);
	lrg_debris_manager_add_piece (m, 31, 7.0, 1.0, "w", 9);
	lrg_debris_manager_add_piece (m, 32, 7.0, 1.0, "x", 4);
	before = save (m);
	g_signal_connect (m, "piece-removed", G_CALLBACK (count_removed), &removed);

#define REFUSED(bytes) \
	G_STMT_START { \
		g_autoptr(GBytes) now_ = NULL; \
		g_assert_false (lrg_debris_manager_check_owner_state ((bytes), &count, &error)); \
		g_assert_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA); \
		g_clear_error (&error); \
		g_assert_cmpuint (count, ==, 0); \
		count = 7; \
		g_assert_false (lrg_debris_manager_load_owner (m, "w", (bytes), &error)); \
		g_assert_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA); \
		g_clear_error (&error); \
		now_ = save (m); \
		g_assert_true (g_bytes_equal (before, now_)); \
		g_assert_cmpuint (removed, ==, 0); \
	} G_STMT_END

	/* every truncation, the empty block included */
	for (i = 0; i < n; i++)
	{
		g_autoptr(GBytes) part = g_bytes_new_from_bytes (block, 0, i);

		REFUSED (part);
	}
	/* every byte flipped, one at a time: the checksum (or the length
	 * rule, for the count) catches each */
	for (i = 0; i < n; i++)
	{
		g_autofree guint8 *copy = g_memdup2 (data, n);
		g_autoptr(GBytes)  bad = NULL;

		copy[i] ^= 0x40;
		bad = g_bytes_new (copy, n);
		REFUSED (bad);
	}
	/* a byte after the end */
	{
		g_autofree guint8 *copy = g_malloc0 (n + 1);
		g_autoptr(GBytes)  bad = NULL;

		memcpy (copy, data, n);
		bad = g_bytes_new (copy, n + 1);
		REFUSED (bad);
	}
	/* no bytes at all */
	g_assert_false (lrg_debris_manager_check_owner_state (NULL, NULL, &error));
	g_assert_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA);
	g_clear_error (&error);

	/* well-formed, correctly summed, senseless */
	for (variant = 0; variant < 10; variant++)
	{
		/* tag, volume, lifetime, age, sleep time, settled */
		gdouble           v[12] = { 4, 1.0, 5.0, 0.5, 0.0, 0,   5, 2.0, 5.0, 0.5, 0.25, 1 };
		guint32           magic = OWNER_MAGIC;
		guint32           version = 1;
		guint32           claimed = 2;
		g_autoptr(GBytes) bad = NULL;

		switch (variant)
		{
		case 0: magic ^= 1; break;                 /* another magic */
		case 1: version = LRG_DEBRIS_OWNER_STATE_VERSION + 1; break;   /* a later version */
		case 2: claimed = 3; break;                /* more than it holds */
		case 3: claimed = 0xffffffffu; break;      /* an impossible count */
		case 4: v[6] = 4; break;                   /* a tag twice */
		case 5: v[1] = NAN; break;                 /* volume */
		case 6: v[2] = -1.0; break;                /* lifetime */
		case 7: v[3] = INFINITY; break;            /* age */
		case 8: v[10] = -0.5; break;               /* sleep time */
		default: v[11] = 2; break;                 /* settled is 0 or 1 */
		}
		bad = owner_block (magic, version, claimed, 2, v);
		REFUSED (bad);
	}
#undef REFUSED
	g_signal_handlers_disconnect_by_func (m, G_CALLBACK (count_removed), &removed);

	/* the control: the hand-made block without a fault loads */
	{
		const gdouble     v[12] = { 4, 1.0, 5.0, 0.5, 0.0, 0,   5, 2.0, 5.0, 0.5, 0.25, 1 };
		g_autoptr(GBytes) good = owner_block (OWNER_MAGIC, 1, 2, 2, v);

		g_assert_true (lrg_debris_manager_load_owner (m, "w", good, &error));
		g_assert_no_error (error);
		g_assert_true (lrg_debris_manager_is_piece_settled (m, lrg_debris_manager_find_piece (m, "w", 5)));
		g_assert_cmpuint (lrg_debris_manager_find_piece (m, "w", 9), ==, 0);
		g_assert_cmpfloat (lrg_debris_manager_get_piece_volume (m, lrg_debris_manager_find_piece (m, "w", 4)), ==, 1.0);
	}
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);

	g_test_add_func ("/destruction/debris/bookkeeping", test_bookkeeping);
	g_test_add_func ("/destruction/debris/fade-and-lifetime", test_fade_and_lifetime);
	g_test_add_func ("/destruction/debris/budget", test_budget);
	g_test_add_func ("/destruction/debris/settle", test_settle);
	g_test_add_func ("/destruction/debris/cull-and-eviction", test_cull_and_eviction);
	g_test_add_func ("/destruction/debris/owner-and-clear", test_owner_and_clear);
	g_test_add_func ("/destruction/debris/state", test_state);
	g_test_add_func ("/destruction/debris/state-inconsistent", test_state_inconsistent);
	g_test_add_data_func ("/destruction/debris/owner-round-trip", NULL, test_owner_round_trip);
	g_test_add_data_func ("/destruction/debris/owner-round-trip-version-1", GINT_TO_POINTER (1), test_owner_round_trip);
	g_test_add_func ("/destruction/debris/owner-unknown", test_owner_unknown);
	g_test_add_data_func ("/destruction/debris/owner-merge", NULL, test_owner_merge);
	g_test_add_data_func ("/destruction/debris/owner-merge-version-1", GINT_TO_POINTER (1), test_owner_merge);
	g_test_add_func ("/destruction/debris/owner-hostile", test_owner_hostile);

	return g_test_run ();
}
