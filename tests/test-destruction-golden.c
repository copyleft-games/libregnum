/* test-destruction-golden.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Destruction as a function of its event stream (0.16): a server applies
 * a stream of damage events to a scene (a fractured wall, a voxel tower,
 * 2D pixel terrain), sending each event to a client replica as an
 * LrgNetMessage carrying the event's 128-byte record. The client must
 * reach the server's checksums tick by tick; a replica loaded from a
 * mid-stream save must go on exactly as the run that made it; and the
 * final checksum is a golden (LRG_UPDATE_GOLDEN=1 rewrites it).
 */

#include <glib.h>
#include <math.h>
#include <string.h>
#include <libregnum.h>

#define GOLDEN_NAME "destruction-stream.golden"
#define TICKS       (90)
#define STEP        (1.0 / 60.0)

typedef struct
{
	LrgDynamicsWorld         *dyn;
	LrgDestructionWorld      *world;
	LrgVoxelWorld            *voxels;
	LrgPhysicsWorld          *physics;
	LrgDestructibleMesh      *wall;
	LrgVoxelDestructible     *vd;
	LrgDestructibleTerrain2D *ground;
} Replica;

static void
replica_init (Replica *r)
{
	g_autoptr(LrgFracture)            f = lrg_fracture_new ();
	g_autoptr(LrgDestructionMaterial) brick = lrg_destruction_material_new_preset ("brick", NULL);
	const gfloat                      half[3] = { 2.0f, 1.5f, 0.15f };
	const gfloat                      up[3] = { 0.0f, 1.0f, 0.0f };
	gfloat                            m[16];
	guint                             plane = 0;
	guint16                           stone;
	gint                              x;
	gint                              y;
	gint                              z;

	memset (r, 0, sizeof (*r));
	r->dyn = lrg_dynamics_world_new ();
	g_assert_true (lrg_dynamics_world_add_plane (r->dyn, up, 0.0f, &plane, NULL));
	r->world = lrg_destruction_world_new ();
	lrg_destruction_world_set_dynamics (r->world, r->dyn);

	/* a fractured brick wall, its foot on y = 0 */
	g_assert_true (lrg_fracture_set_box (f, half, NULL));
	g_object_set (f, "chunk-count", 20u, "seed", 5u, "seed-mode", LRG_FRACTURE_SEED_GRID, "grid-jitter", 0.3f, NULL);
	g_assert_true (lrg_fracture_build (f, NULL));
	r->wall = lrg_destructible_mesh_new ("wall");
	lrg_math3d_identity (m);
	m[13] = 1.5f;
	g_assert_cmpuint (lrg_destructible_mesh_add_part (r->wall, f, brick, m, NULL), !=, LRG_STRESS_SOLVER_NONE);
	g_object_set (r->wall, "strength-scale", 0.3, NULL);
	g_assert_true (lrg_destruction_world_add (r->world, LRG_DESTRUCTIBLE (r->wall), NULL));

	/* a voxel tower at x = 10 */
	r->voxels = lrg_voxel_world_new ();
	stone = lrg_voxel_block_registry_add (lrg_voxel_world_get_registry (r->voxels), "stone", NULL);
	for (x = 8; x <= 12; x++)
		for (z = -2; z <= 2; z++)
			lrg_voxel_world_set_voxel (r->voxels, x, 0, z, stone);
	for (x = 10; x <= 11; x++)
		for (y = 1; y <= 8; y++)
			for (z = 0; z <= 1; z++)
				lrg_voxel_world_set_voxel (r->voxels, x, y, z, stone);
	r->vd = lrg_voxel_destructible_new ("voxels", r->voxels, NULL);
	g_assert_true (lrg_destruction_world_add (r->world, LRG_DESTRUCTIBLE (r->vd), NULL));

	/* 2D ground with a slab on a pillar at z = 0, x = 20 .. 30 (2D
	 * events only reach the 2D ground) */
	r->physics = lrg_physics_world_new ();
	g_object_set (r->physics, "contact-solver", TRUE, NULL);
	r->ground = lrg_destructible_terrain2d_new ("ground", 100, 60, 0.1f, NULL);
	lrg_destructible_terrain2d_set_origin (r->ground, 20.0f, 0.0f);
	lrg_destructible_terrain2d_fill_rect (r->ground, 0, 40, 100, 20, 1);
	lrg_destructible_terrain2d_fill_rect (r->ground, 45, 20, 4, 20, 1);
	lrg_destructible_terrain2d_fill_rect (r->ground, 30, 14, 34, 6, 1);
	lrg_destructible_terrain2d_set_physics (r->ground, r->physics);
	lrg_destructible_terrain2d_update (r->ground);
	g_assert_true (lrg_destruction_world_add (r->world, LRG_DESTRUCTIBLE (r->ground), NULL));
}

static void
replica_clear (Replica *r)
{
	g_clear_object (&r->ground);
	g_clear_object (&r->vd);
	g_clear_object (&r->wall);
	g_clear_object (&r->world);
	g_clear_object (&r->physics);
	g_clear_object (&r->voxels);
	g_clear_object (&r->dyn);
}

static void
replica_step (Replica *r)
{
	lrg_dynamics_world_step (r->dyn, (gfloat) STEP, NULL, NULL);
	lrg_physics_world_step (r->physics, (gfloat) STEP);
	lrg_destruction_world_step (r->world, STEP);
}

/* the whole replica's checksum: the destruction world (every
 * destructible), the voxels and the 2D world */
static guint64
replica_checksum (Replica *r)
{
	return lrg_sim_stateful_checksum (LRG_SIM_STATEFUL (r->world)) ^
	       (lrg_sim_stateful_checksum (LRG_SIM_STATEFUL (r->voxels)) * 0x9e3779b97f4a7c15ull) ^
	       (lrg_sim_stateful_checksum (LRG_SIM_STATEFUL (r->physics)) * 0xc2b2ae3d27d4eb4full);
}

/* the event stream: (tick, event) */
static LrgDamageEvent *
stream_event (guint tick)
{
	switch (tick)
	{
	case 5:
		{
			const gdouble p[3] = { -1.2, 0.3, 0.0 };

			return lrg_damage_event_new_explosion (p, 1.5, 3.0e7);
		}
	case 20:
		{
			const gdouble p[3] = { 10.5, 1.5, 0.5 };

			return lrg_damage_event_new_explosion (p, 2.5, 3.0e7);
		}
	case 30:
		{
			const gdouble p[3] = { 24.7, 3.0, 0.0 };

			return lrg_damage_event_new_explosion (p, 0.6, 2.0e5);
		}
	case 50:
		{
			const gdouble p[3] = { 1.0, 1.5, -1.0 };
			const gdouble d[3] = { 0.0, 0.0, 1.0 };

			return lrg_damage_event_new_impact (p, d, 3.0e4, 30.0, 0.6);
		}
	default:
		return NULL;
	}
}

/* over the wire: the event's record in a DATA message and back */
static LrgDamageEvent *
send_and_receive (const LrgDamageEvent *event)
{
	g_autoptr(GBytes)  record = lrg_damage_event_to_bytes (event);
	LrgNetMessage     *out = lrg_net_message_new (LRG_NET_MESSAGE_TYPE_DATA, 1, 2, record);
	g_autoptr(GBytes)  wire = lrg_net_message_serialize (out);
	LrgNetMessage     *in = NULL;
	LrgDamageEvent    *e;

	lrg_net_message_free (out);
	in = lrg_net_message_deserialize (wire, NULL);
	g_assert_nonnull (in);
	e = lrg_damage_event_new_from_bytes (lrg_net_message_get_payload (in), NULL);
	lrg_net_message_free (in);
	g_assert_nonnull (e);
	return e;
}

static void
apply (Replica              *r,
       const LrgDamageEvent *e)
{
	g_autoptr(GError) error = NULL;

	lrg_destruction_world_apply_damage (r->world, e, &error);
	g_assert_no_error (error);
}

/* save / load every stateful piece of a replica */
static LrgStateBuffer *
replica_save (Replica *r)
{
	LrgStateBuffer *b = lrg_state_buffer_new ();

	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (r->voxels), b);
	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (r->physics), b);
	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (r->world), b);
	return b;
}

static void
replica_load (Replica        *r,
              LrgStateBuffer *b)
{
	g_autoptr(LrgStateBuffer) in = lrg_state_buffer_new_from_data (lrg_state_buffer_get_data (b, NULL),
	                                                               lrg_state_buffer_get_size (b));
	g_autoptr(GError)         error = NULL;

	g_assert_true (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (r->voxels), in, &error));
	g_assert_true (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (r->physics), in, &error));
	g_assert_true (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (r->world), in, &error));
	g_assert_no_error (error);
}

/* The client mirrors the server tick by tick from the wire alone. */
static void
test_stream_mirrors (void)
{
	Replica server;
	Replica client;
	guint   tick;
	guint64 start;

	replica_init (&server);
	replica_init (&client);
	start = replica_checksum (&server);
	g_assert_cmpuint (start, ==, replica_checksum (&client));
	for (tick = 0; tick < TICKS; tick++)
	{
		g_autoptr(LrgDamageEvent) e = stream_event (tick);

		if (e != NULL)
		{
			g_autoptr(LrgDamageEvent) got = send_and_receive (e);

			apply (&server, e);
			apply (&client, got);
		}
		replica_step (&server);
		replica_step (&client);
		g_assert_cmpuint (replica_checksum (&server), ==, replica_checksum (&client));
	}
	/* something happened */
	g_assert_cmpuint (replica_checksum (&server), !=, start);
	g_assert_cmpuint (lrg_destructible_mesh_count_chunks (server.wall, LRG_DESTRUCTION_CHUNK_ATTACHED), <,
	                  lrg_destructible_mesh_get_chunk_count (server.wall));
	g_assert_cmpuint (lrg_voxel_world_get_voxel (server.voxels, 10, 1, 0), ==, 0);
	replica_clear (&server);
	replica_clear (&client);
}

/* A replica loaded from a mid-stream save goes on exactly as the run
 * that saved it, and both exactly as a run that never loaded (a
 * rollback must not part a peer from one that did not roll back: body
 * ids, debris ages and the dynamics world's rest state all come back);
 * the end is the golden. */
static void
test_save_load_and_golden (void)
{
	Replica                   a;
	Replica                   b;
	Replica                   c;
	g_autoptr(LrgStateBuffer) mid = NULL;
	g_autofree gchar         *text = NULL;
	g_autofree gchar         *golden = NULL;
	g_autofree gchar         *expected = NULL;
	guint                     tick;

	replica_init (&a);
	replica_init (&b);
	replica_init (&c);
	for (tick = 0; tick < 25; tick++)
	{
		g_autoptr(LrgDamageEvent) e = stream_event (tick);

		if (e != NULL)
		{
			apply (&a, e);
			apply (&c, e);
		}
		replica_step (&a);
		replica_step (&c);
	}
	mid = replica_save (&a);
	replica_load (&a, mid);
	replica_load (&b, mid);
	g_assert_cmpuint (replica_checksum (&a), ==, replica_checksum (&b));
	g_assert_cmpuint (replica_checksum (&a), ==, replica_checksum (&c));
	for (tick = 25; tick < TICKS; tick++)
	{
		g_autoptr(LrgDamageEvent) e = stream_event (tick);

		if (e != NULL)
		{
			apply (&a, e);
			apply (&b, e);
			apply (&c, e);
		}
		replica_step (&a);
		replica_step (&b);
		replica_step (&c);
		g_assert_cmpuint (replica_checksum (&a), ==, replica_checksum (&b));
		g_assert_cmpuint (replica_checksum (&a), ==, replica_checksum (&c));
	}

	text = g_strdup_printf ("%016" G_GINT64_MODIFIER "x\n", replica_checksum (&a));
	golden = g_test_build_filename (G_TEST_DIST, "golden", GOLDEN_NAME, NULL);
	if (g_getenv ("LRG_UPDATE_GOLDEN") != NULL)
		g_assert_true (g_file_set_contents (golden, text, -1, NULL));
	g_assert_true (g_file_get_contents (golden, &expected, NULL, NULL));
	g_assert_cmpstr (text, ==, expected);
	replica_clear (&a);
	replica_clear (&b);
	replica_clear (&c);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/destruction-golden/stream-mirrors", test_stream_mirrors);
	g_test_add_func ("/destruction-golden/save-load-and-golden", test_save_load_and_golden);
	return g_test_run ();
}
