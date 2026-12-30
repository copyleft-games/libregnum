/* test-air-level.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * air3d in levels that are too large, broken, or taken apart while they run,
 * and saved games that are damaged.  What could take all memory or never end
 * runs in a child process with a limit for both.
 */

#include <glib.h>
#include <glib/gstdio.h>
#include <math.h>
#include <string.h>
#include <libregnum.h>
#ifdef G_OS_UNIX
#include <sys/resource.h>
#endif

#define STEP      (1.0f / 60.0f)
/* for what hangs, not for what is slow beside other programs */
#define MOST_TIME (900 * G_TIME_SPAN_SECOND)
#define MOST_DATA ((rlim_t) 3 << 30)

/* The rest of a test in a child: TRUE in the child. */
static gboolean
in_child (void)
{
	if (!g_test_subprocess ())
	{
		g_test_trap_subprocess (NULL, MOST_TIME, G_TEST_SUBPROCESS_DEFAULT);
		g_test_trap_assert_passed ();
		return FALSE;
	}
#if defined(G_OS_UNIX) && !defined(__SANITIZE_ADDRESS__)
	{
		struct rlimit limit = { MOST_DATA, MOST_DATA };

		g_assert_cmpint (setrlimit (RLIMIT_DATA, &limit), ==, 0);
	}
#endif
	return TRUE;
}

static void
run (LrgWorld3D *world,
     guint       steps)
{
	for (; steps > 0; steps--)
		lrg_world3d_step (world, STEP);
}

static void
add_box (LrgWorld3D *world,
         gfloat      x,
         gfloat      y,
         gfloat      z,
         gfloat      w,
         gfloat      h,
         gfloat      d)
{
	g_autoptr(LrgEntity3D)              entity = lrg_entity3d_new_with_name ("Wall");
	g_autoptr(LrgMeshRendererComponent) mesh = lrg_mesh_renderer_component_new_primitive (LRG_PRIMITIVE_CUBE);
	g_autoptr(LrgAirSurfaceComponent)   surface = lrg_air_surface_component_new ("concrete");
	const gfloat                        at[3] = { x + 0.5f * w, y + 0.5f * h, z + 0.5f * d };

	g_object_set (mesh, "size-x", w, "size-y", h, "size-z", d, NULL);
	lrg_entity3d_add_component (entity, LRG_COMPONENT (surface));
	lrg_entity3d_add_component (entity, LRG_COMPONENT (mesh));
	lrg_entity3d_set_position (entity, at);
	lrg_world3d_add_entity (world, entity);
}

/* A room of 4 x 2.5 x 4 m. */
static LrgWorld3D *
make_room (void)
{
	LrgWorld3D *world = lrg_world3d_new ();

	add_box (world, -0.2f, -0.2f, -0.2f, 4.4f, 0.2f, 4.4f);
	add_box (world, -0.2f, 2.5f, -0.2f, 4.4f, 0.2f, 4.4f);
	add_box (world, -0.2f, 0.0f, -0.2f, 0.2f, 2.5f, 4.4f);
	add_box (world, 4.0f, 0.0f, -0.2f, 0.2f, 2.5f, 4.4f);
	add_box (world, 0.0f, 0.0f, -0.2f, 4.0f, 2.5f, 0.2f);
	add_box (world, 0.0f, 0.0f, 4.0f, 4.0f, 2.5f, 0.2f);
	return world;
}

static LrgAirComponent *
add_air (LrgWorld3D   *world,
         const gchar  *name,
         const gfloat *size,
         LrgAirQuality quality)
{
	const gfloat               at[3] = { 2.0f, -1.0f, 2.0f };
	g_autoptr(LrgEntity3D)     entity = lrg_entity3d_new_with_name (name);
	g_autoptr(LrgAirComponent) air = lrg_air_component_new (quality);

	g_object_set (air, "size-x", size[0], "size-y", size[1], "size-z", size[2], NULL);
	lrg_entity3d_add_component (entity, LRG_COMPONENT (air));
	lrg_entity3d_set_position (entity, at);
	lrg_world3d_add_entity (world, entity);
	return air;
}

static const gfloat small[3] = { 8.0f, 5.0f, 8.0f };

/* A pane beside the room, made by a game: it has no GUID. */
static LrgAirPaneComponent *
add_pane (LrgWorld3D *world,
          gfloat      height,
          guint       shards)
{
	const gfloat                   at[3] = { 5.0f, 1.0f, 2.0f };
	g_autoptr(LrgEntity3D)         entity = lrg_entity3d_new_with_name ("Pane");
	g_autoptr(LrgAirPaneComponent) pane = lrg_air_pane_component_new ();

	g_object_set (pane, "size-x", 0.02f, "size-y", height, "size-z", 0.05f, "shards", shards, NULL);
	lrg_entity3d_add_component (entity, LRG_COMPONENT (pane));
	lrg_entity3d_set_position (entity, at);
	lrg_world3d_add_entity (world, entity);
	return pane;
}

/* Another thread makes the first grid, and on a machine that is slow or has much
 * to do it is not there yet: then this waits. */
static LrgAirFlow *
flow_of (LrgAirComponent *air)
{
	LrgAirFlowComponent *flow = lrg_air_component_get_flow_component (air);

	if (flow == NULL || lrg_air_flow_component_get_flow (flow) == NULL)
		g_assert_true (lrg_air_component_prepare (air));
	return lrg_air_flow_component_get_flow (lrg_air_component_get_flow_component (air));
}

static LrgAirSnapshot *
snapshot_of (LrgAirComponent *air)
{
	return lrg_air_grid_ref_snapshot (lrg_air_flow_get_grid (flow_of (air)));
}

/* A box of a kilometre in cells of 12.5 cm would take some 200 GB. */
static void
test_kilometres (void)
{
	const gfloat               size[3] = { 1000.0f, 32.0f, 1000.0f };
	g_autoptr(LrgWorld3D)      world = NULL;
	g_autoptr(LrgAirSnapshot)  snap = NULL;
	LrgAirComponent           *air;

	if (!in_child ())
		return;
	world = make_room ();
	air = add_air (world, "Air", size, LRG_AIR_QUALITY_HIGH);
	g_assert_true (lrg_air_component_prepare (air));
	run (world, 3);
	snap = snapshot_of (air);
	/* as fine as it can be, and all of it */
	g_assert_cmpfloat (lrg_air_snapshot_get_cell_size (snap, 0), >, 0.3f);
	g_assert_cmpfloat (lrg_air_snapshot_get_cell_size (snap, 0), <, 1.0f);
	{
		guint n[3];

		lrg_air_snapshot_get_n_cells (snap, 0, n);
		g_assert_cmpfloat (n[0] * lrg_air_snapshot_get_cell_size (snap, 0), >=, 999.0f);
	}
}

/* So would cells of a hundredth of a millimetre. */
static void
test_tiny_cells (void)
{
	g_autoptr(LrgWorld3D) world = NULL;
	LrgAirComponent      *air;

	if (!in_child ())
		return;
	world = make_room ();
	air = add_air (world, "Air", small, LRG_AIR_QUALITY_LOW);
	g_object_set (air, "cell", 1e-5f, NULL);
	g_assert_true (lrg_air_component_prepare (air));
	run (world, 2);
}

/* An entity that a game has put nowhere. */
static void
test_nowhere (void)
{
	static const gfloat places[][3] = { { NAN, 0.0f, 0.0f }, { INFINITY, -INFINITY, 0.0f }, { 1e30f, 0.0f, 0.0f }, { 0.0f, NAN, 1e7f } };
	guint               i;

	if (!in_child ())
		return;
	for (i = 0; i < G_N_ELEMENTS (places); i++)
	{
		g_autoptr(LrgWorld3D) world = make_room ();
		LrgAirComponent      *air = add_air (world, "Air", small, LRG_AIR_QUALITY_MEDIUM);

		lrg_entity3d_set_position (lrg_component_get_entity (LRG_COMPONENT (air)), places[i]);
		(void) lrg_air_component_prepare (air);
		run (world, 5);
	}
}

/* Things that fell out of the level or were put there by a broken file: their
 * cells have numbers beyond an integer, and searching those took for ever. */
static void
test_far_things (void)
{
	static const gfloat   far[] = { 4294967296.0f, -4294967296.0f, 1e20f, 3e37f, 3e9f };
	g_autoptr(LrgWorld3D) world = NULL;
	LrgAirComponent      *air;
	guint                 i;

	if (!in_child ())
		return;
	world = make_room ();
	for (i = 0; i < G_N_ELEMENTS (far); i++)
	{
		add_box (world, far[i], 1.0f, 1.0f, 1.0f, 1.0f, 1.0f);
		add_box (world, 1.0f, far[i], 1.0f, 1.0f, 1.0f, 1.0f);
		add_box (world, 1.0f, 1.0f, far[i], 1.0f, 1.0f, 1.0f);
		/* and one that reaches from there to here */
		add_box (world, 1.0f, -3.0f, 1.0f, 1.0f, 1.0f, fabsf (far[i]));
	}
	air = add_air (world, "Air", small, LRG_AIR_QUALITY_LOW);
	g_assert_true (lrg_air_component_prepare (air));
	run (world, 3);
}

/* One runs, the other waits and takes over. */
static void
test_two (void)
{
	g_autoptr(LrgWorld3D)  world = make_room ();
	g_autoptr(LrgEntity3D) entity = NULL;
	LrgAirComponent       *first = add_air (world, "First", small, LRG_AIR_QUALITY_LOW);
	LrgAirComponent       *second = add_air (world, "Second", small, LRG_AIR_QUALITY_LOW);

	g_test_expect_message (NULL, G_LOG_LEVEL_WARNING, "*a level has one air: \"Second\" waits*");
	run (world, 2);
	g_test_assert_expected_messages ();
	g_assert_nonnull (lrg_air_component_get_sound_component (first));
	g_assert_null (lrg_air_component_get_sound_component (second));
	g_assert_null (lrg_air_component_get_flow_component (second));

	/* what is asked of the second does nothing to the first */
	{
		LrgAirGrid *grid = lrg_air_sound_component_get_grid (lrg_air_component_get_sound_component (first));

		g_object_set (second, "size-z", 6.0f, NULL);
		run (world, 2);
		g_assert_true (lrg_air_sound_component_get_grid (lrg_air_component_get_sound_component (first)) == grid);
	}
	entity = g_object_ref (lrg_component_get_entity (LRG_COMPONENT (first)));
	g_assert_true (lrg_world3d_remove_entity (world, entity));
	g_assert_true (lrg_air_component_find (world) == second);
	run (world, 2);
	g_assert_nonnull (lrg_air_component_get_sound_component (second));
	g_assert_true (lrg_air_sound_component_find (world) == lrg_air_component_get_sound_component (second));
	g_assert_true (lrg_air_flow_component_find (world) == lrg_air_component_get_flow_component (second));
}

/* Its parts are components that anybody can take out of the level. */
static void
test_taken_apart (void)
{
	g_autoptr(LrgWorld3D) world = make_room ();
	LrgAirComponent      *air = add_air (world, "Air", small, LRG_AIR_QUALITY_MEDIUM);
	LrgEntity3D          *entity = lrg_component_get_entity (LRG_COMPONENT (air));
	LrgAirFlowComponent  *flow;
	guint                 i;

	/* a slow machine has the grid of another thread later than after two steps */
	g_object_set (air, "background", FALSE, NULL);
	run (world, 2);
	for (i = 0; i < 3; i++)
	{
		g_assert_true (lrg_entity3d_remove_component (entity, i == 1 ? LRG_COMPONENT (lrg_air_component_get_sound_component (air))
		                                                             : LRG_COMPONENT (lrg_air_component_get_flow_component (air))));
		run (world, 2);
		flow = lrg_air_flow_component_find (world);
		g_assert_nonnull (flow);
		g_assert_true (flow == lrg_air_component_get_flow_component (air));
		g_assert_nonnull (lrg_air_flow_component_get_flow (flow));
		g_assert_nonnull (lrg_air_sound_component_find (world));
	}
	/* the same settings once more change nothing */
	flow = lrg_air_component_get_flow_component (air);
	g_object_set (air, "quality", LRG_AIR_QUALITY_MEDIUM, "size-x", small[0], "smoke", TRUE, "responses-path", NULL, NULL);
	g_assert_true (lrg_air_component_get_flow_component (air) == flow);
}

/* The light of a shot and of a blast is no wall. */
static void
test_flashes (void)
{
	const gfloat                     at[3] = { 2.0f, 1.2f, 2.0f };
	g_autoptr(LrgWorld3D)            world = make_room ();
	g_autoptr(LrgEntity3D)           gun_entity = lrg_entity3d_new_with_name ("Gun");
	g_autoptr(LrgEntity3D)           bomb = lrg_entity3d_new_with_name ("Bomb");
	g_autoptr(LrgAirGunComponent)    gun = g_object_new (LRG_TYPE_AIR_GUN_COMPONENT, NULL);
	g_autoptr(LrgAirChargeComponent) charge = lrg_air_charge_component_new (0.1, "tnt");
	LrgAirComponent                 *air = add_air (world, "Air", small, LRG_AIR_QUALITY_MEDIUM);
	guint64                          serial;
	guint                            turn;

	lrg_entity3d_add_component (gun_entity, LRG_COMPONENT (gun));
	lrg_entity3d_set_position (gun_entity, at);
	lrg_world3d_add_entity (world, gun_entity);
	lrg_entity3d_add_component (bomb, LRG_COMPONENT (charge));
	lrg_entity3d_set_position (bomb, at);
	lrg_world3d_add_entity (world, bomb);
	run (world, 5);
	for (turn = 0; turn < 2; turn++)
	{
		g_autoptr(LrgAirSnapshot) before = snapshot_of (air);
		g_autoptr(LrgAirSnapshot) after = NULL;

		serial = lrg_air_snapshot_get_serial (before);
		if (turn == 0)
			(void) lrg_air_gun_component_fire (gun, 1, 0.0);
		else
			g_assert_true (lrg_air_charge_component_detonate (charge, 0.0));
		run (world, 1);
		g_assert_nonnull (lrg_world3d_find_by_name (world, turn == 0 ? "Muzzle flash" : "Explosion"));
		run (world, 10);
		after = snapshot_of (air);
		g_assert_cmpuint (lrg_air_snapshot_get_serial (after), ==, serial);
	}
}

static void
count_blasts (LrgAirSoundBus *bus,
              LrgAirPulse    *sound,
              guint          *n)
{
	*n += 1u;
}

/* A charge in the open sends out one sound more when hills answer, and none more else. */
static void
test_echo (void)
{
	guint heard[2] = { 0, 0 };
	guint turn;

	for (turn = 0; turn < 2u; turn++)
	{
		g_autoptr(LrgWorld3D)            world = lrg_world3d_new ();
		g_autoptr(LrgEntity3D)           bomb = lrg_entity3d_new_with_name ("Bomb");
		g_autoptr(LrgAirChargeComponent) charge = lrg_air_charge_component_new (1.0, "tnt");
		gdouble                          echo = -1.0;

		lrg_world3d_ensure_physics (world);
		g_object_get (charge, "echo", &echo, NULL);
		g_assert_cmpfloat (echo, ==, 0.0);
		if (turn == 1u)
			g_object_set (charge, "echo", 0.8, NULL);
		lrg_entity3d_add_component (bomb, LRG_COMPONENT (charge));
		lrg_world3d_add_entity (world, bomb);
		g_signal_connect (lrg_air_sound_bus_get (world), "sound", G_CALLBACK (count_blasts), &heard[turn]);
		run (world, 5);
		g_assert_true (lrg_air_charge_component_detonate (charge, 0.0));
		run (world, 5);
	}
	g_assert_cmpuint (heard[0], >, 0);
	g_assert_cmpuint (heard[1], ==, heard[0] + 1u);
}

/* A strip of glass falls in as many pieces as were asked for, also when its
 * entity has no GUID. */
static void
test_strip (void)
{
	g_autoptr(LrgWorld3D) world = NULL;
	LrgAirPaneComponent  *pane;
	guint                 before;

	if (!in_child ())
		return;
	world = lrg_world3d_new ();
	pane = add_pane (world, 100.0f, 30);
	before = lrg_world3d_get_entity_count (world);
	lrg_air_pane_component_break (pane);
	g_assert_cmpuint (lrg_world3d_get_entity_count (world) - before, <=, 30);
	g_assert_cmpuint (lrg_world3d_get_entity_count (world) - before, >=, 20);
	run (world, 3);
}

/* Lets the game go on until it has a newer grid than @was, which another thread
 * makes. */
static void
wait_for_newer (LrgWorld3D           *world,
                LrgAirComponent      *air,
                LrgAirSnapshot       *was)
{
	const gint64 until = g_get_monotonic_time () + 10 * G_TIME_SPAN_SECOND;

	for (;;)
	{
		g_autoptr(LrgAirSnapshot) now = snapshot_of (air);

		if (lrg_air_snapshot_get_serial (now) > lrg_air_snapshot_get_serial (was))
			return;
		g_assert_cmpint (g_get_monotonic_time (), <, until);
		run (world, 1);
		g_usleep (1000);
	}
}

/* What nobody touched is not described anew in each step: what was touched is,
 * and a material that got another name without telling, a while later. */
static void
test_changes_seen (void)
{
	g_autoptr(LrgWorld3D)     world = make_room ();
	g_autoptr(LrgMaterial)    paint = lrg_material_new ();
	LrgAirComponent          *air = add_air (world, "Air", small, LRG_AIR_QUALITY_LOW);
	g_autoptr(LrgAirSnapshot) was = NULL;
	LrgComponent             *mesh;
	LrgComponent             *surface;
	guint                     steps;
	guint                     i;

	add_box (world, 1.0f, 0.0f, 1.0f, 1.0f, 1.0f, 1.0f);
	{
		LrgEntity3D *root = lrg_world3d_get_root (world);
		LrgEntity3D *box = lrg_entity3d_get_child (root, lrg_entity3d_get_n_children (root) - 1u);

		mesh = lrg_entity3d_get_component (box, LRG_TYPE_MESH_RENDERER_COMPONENT);
		surface = lrg_entity3d_get_component (box, LRG_TYPE_AIR_SURFACE_COMPONENT);
	}
	lrg_mesh_renderer_component_set_material (LRG_MESH_RENDERER_COMPONENT (mesh), G_OBJECT (paint));
	run (world, 5);
	for (i = 0; i < 4; i++)
	{
		was = snapshot_of (air);
		if (i == 0)
			g_object_set (mesh, "size-y", 1.5f, NULL);
		else if (i == 1)
			g_object_set (surface, "material", "carpet", NULL);
		else if (i == 2)
			lrg_air_surface_component_set_solid (LRG_AIR_SURFACE_COMPONENT (surface), FALSE);
		else
			lrg_component_set_enabled (surface, FALSE);      /* and solid again */
		wait_for_newer (world, air, was);
		g_clear_pointer (&was, lrg_air_snapshot_unref);
		/* the rooms come with one more */
		for (steps = 0; steps < 10; steps++)
		{
			run (world, 1);
			g_usleep (2000);
		}
	}
	was = snapshot_of (air);
	lrg_material_set_name (paint, "Glass");
	wait_for_newer (world, air, was);
}

/* How high the ground is, by a ray from above. */
static gfloat
ground_at (LrgAirGrid *grid,
           gfloat      x,
           gfloat      z)
{
	const gfloat              from[3] = { x, 7.0f, z };
	const gfloat              down[3] = { 0.0f, -1.0f, 0.0f };
	g_autoptr(LrgAirSnapshot) snap = lrg_air_grid_ref_snapshot (grid);
	LrgAirHit                 hit;

	return lrg_air_snapshot_trace (snap, from, down, 30.0f, &hit) ? 7.0f - hit.distance : -1000.0f;
}

/* A crater in a large terrain: only the pieces it lies in are read again, and
 * the grid is what a new one would be. */
static void
test_terrain_craters (void)
{
	const gfloat                   min[3] = { -20.0f, -6.0f, -20.0f };
	const gfloat                   size[3] = { 40.0f, 16.0f, 40.0f };
	g_autoptr(LrgAirGrid)          grid = lrg_air_grid_new (min, size, 0.25f);
	g_autoptr(LrgWorld3D)          world = lrg_world3d_new ();
	g_autoptr(LrgTerrainAsset)     asset = lrg_terrain_asset_new (16, 16.0f, 12, 12);
	g_autoptr(LrgTerrainComponent) terrain = lrg_terrain_component_new_with_asset (asset);
	g_autoptr(LrgEntity3D)         entity = lrg_entity3d_new_with_name ("Hills");
	guint                          turn;
	guint                          i;

	lrg_entity3d_add_component (entity, LRG_COMPONENT (terrain));
	lrg_world3d_add_entity (world, entity);
	g_assert_cmpuint (lrg_air_grid_sync_world (grid, world), >, 0);
	while (lrg_air_grid_update (grid))
		;
	for (turn = 0; turn < 5; turn++)
	{
		g_autoptr(LrgAirGrid) fresh = lrg_air_grid_new (min, size, 0.25f);
		g_autoptr(GRand)      random = g_rand_new_with_seed (turn);
		gfloat                deepest = 100.0f;

		if (turn < 3)
			/* across the borders of pieces, and one that nobody can see */
			for (i = 0; i < 7 * 7; i++)
				lrg_terrain_asset_set_height (asset, 93 + i % 7 + turn * 5, turn == 2 ? 4 + i / 7 : 93 + i / 7, -2.0f - 0.5f * (gfloat) turn);
		else if (turn == 3)
		{
			const gfloat at[3] = { 5.0f, 1.0f, -3.0f };

			lrg_entity3d_set_position (entity, at);
		}
		(void) lrg_air_grid_sync_world (grid, world);
		while (lrg_air_grid_update (grid))
			;
		(void) lrg_air_grid_sync_world (fresh, world);
		while (lrg_air_grid_update (fresh))
			;
		for (i = 0; i < 400; i++)
		{
			const gfloat x = (gfloat) g_rand_double_range (random, -19.0, 19.0);
			const gfloat z = (gfloat) g_rand_double_range (random, -19.0, 19.0);
			const gfloat h = ground_at (grid, x, z);

			g_assert_cmpfloat_with_epsilon (h, ground_at (fresh, x, z), 1e-3f);
			deepest = MIN (deepest, h);
		}
		g_assert_cmpfloat (deepest, <, turn < 3 ? -1.5f : -0.5f);
		g_assert_cmpuint (lrg_air_grid_sync_world (grid, world), ==, 0);
	}
}

/* Rooms that a wall parts are found on another thread while the game goes on,
 * whatever happens meanwhile, and are those that waiting would have found. */
static void
test_rooms_later (void)
{
	g_autoptr(LrgWorld3D) world = make_room ();
	LrgAirComponent      *air = add_air (world, "Air", small, LRG_AIR_QUALITY_LOW);
	const gfloat          left[3] = { 0.6f, 1.2f, 2.0f };
	const gfloat          right[3] = { 3.4f, 1.2f, 2.0f };
	LrgEntity3D          *wall;
	guint                 i;

	run (world, 5);
	add_box (world, 1.9f, 0.0f, 0.0f, 0.2f, 2.5f, 4.0f);
	wall = lrg_entity3d_get_child (lrg_world3d_get_root (world), lrg_entity3d_get_n_children (lrg_world3d_get_root (world)) - 1u);
	for (i = 0; i < 40; i++)
	{
		const gfloat at[3] = { 2.0f, i % 4u == 3u ? 1.25f : 6.0f, 2.0f };

		lrg_entity3d_set_position (wall, at);
		run (world, 1u + i % 3u);
	}
	for (i = 0; i < 2; i++)
	{
		const gint64 until = g_get_monotonic_time () + 10 * G_TIME_SPAN_SECOND;
		const gfloat at[3] = { 2.0f, i == 0 ? 1.25f : 6.0f, 2.0f };
		gboolean     parted = i == 1;

		lrg_entity3d_set_position (wall, at);
		while (parted == (i == 1) && g_get_monotonic_time () < until)
		{
			g_autoptr(LrgAirSnapshot) snap = NULL;

			run (world, 1);
			g_usleep (1000);
			snap = snapshot_of (air);
			g_assert_cmpuint (lrg_air_snapshot_get_room_at (snap, left), !=, 0);
			parted = lrg_air_snapshot_get_room_at (snap, left) != lrg_air_snapshot_get_room_at (snap, right);
		}
		g_assert_cmpint (parted, ==, i == 0);
		if (i == 0)
		{
			g_autoptr(LrgAirSnapshot) snap = snapshot_of (air);
			const LrgAirRoom         *a = lrg_air_snapshot_find_room (snap, lrg_air_snapshot_get_room_at (snap, left));
			const LrgAirRoom         *b = lrg_air_snapshot_find_room (snap, lrg_air_snapshot_get_room_at (snap, right));

			g_assert_cmpfloat_with_epsilon (a->volume, 1.9f * 2.5f * 4.0f, 0.3f);
			g_assert_cmpfloat_with_epsilon (b->volume, 1.9f * 2.5f * 4.0f, 0.3f);
		}
	}
	/* gone in the middle of it */
	{
		const gfloat at[3] = { 2.0f, 1.25f, 2.0f };

		lrg_entity3d_set_position (wall, at);
		run (world, 2);
	}
}

/* On the processor live smoke has cells of twice the size, films do not. */
static void
test_processor_smoke (void)
{
	g_autoptr(LrgWorld3D) world = make_room ();
	LrgAirComponent      *air = add_air (world, "Air", small, LRG_AIR_QUALITY_HIGH);
	guint                 turn;

	for (turn = 0; turn < 2; turn++)
	{
		LrgAirSmoke *smoke;
		gfloat       lo[3];
		gfloat       hi[3];
		gfloat       cell = 0.0f;

		lrg_air_component_set_offline (air, turn == 1);
		if (turn == 0)
			g_assert_true (lrg_air_component_prepare (air));
		run (world, 2);
		smoke = lrg_air_flow_component_get_smoke (lrg_air_component_get_flow_component (air));
		g_assert_nonnull (smoke);
		lrg_air_smoke_get_box (smoke, lo, hi, &cell);
		if (lrg_air_smoke_get_backend (smoke) == LRG_AIR_BACKEND_CPU && turn == 0)
			g_assert_cmpfloat_with_epsilon (cell, 0.25f, 1e-6f);
		else
			g_assert_cmpfloat_with_epsilon (cell, 0.125f, 1e-6f);
	}
}

/* What lrg_air_component_prepare() did is not left for the first step. */
static void
test_prepared (void)
{
	const gfloat                  at[3] = { 2.0f, 1.0f, 2.0f };
	g_autoptr(LrgWorld3D)         world = make_room ();
	g_autoptr(LrgEntity3D)        entity = lrg_entity3d_new_with_name ("Water");
	g_autoptr(LrgLiquidComponent) liquid = g_object_new (LRG_TYPE_LIQUID_COMPONENT, NULL);
	LrgAirComponent              *air = add_air (world, "Air", small, LRG_AIR_QUALITY_MEDIUM);

	g_object_set (liquid, "size-x", 4.0f, "size-y", 2.0f, "size-z", 4.0f, NULL);
	lrg_entity3d_add_component (entity, LRG_COMPONENT (liquid));
	lrg_entity3d_set_position (entity, at);
	lrg_world3d_add_entity (world, entity);
	g_assert_null (lrg_liquid_component_get_flow (liquid));
	g_assert_true (lrg_air_component_prepare (air));
	g_assert_nonnull (lrg_liquid_component_get_flow (liquid));
	run (world, 2);
}

/* Each temperature has a rate of its own for responses, and noise of 8 MB for
 * each of those was kept for good: a fire filled the memory with a gigabyte.
 * 50 of them in 250 MB. */
static void
test_many_temperatures (void)
{
	const gfloat               ear[3] = { 1.0f, 1.2f, 1.0f };
	const gfloat               from[3] = { 3.0f, 1.2f, 3.0f };
	g_autoptr(LrgWorld3D)      world = NULL;
	g_autoptr(LrgAirSnapshot)  snap = NULL;
	g_autoptr(LrgAirPaths)     paths = NULL;
	LrgAirComponent           *air;
	guint                      i;

	if (!in_child ())
		return;
#if defined(G_OS_UNIX) && !defined(__SANITIZE_ADDRESS__)
	{
		struct rlimit limit = { (rlim_t) 250 << 20, (rlim_t) 250 << 20 };

		g_assert_cmpint (setrlimit (RLIMIT_DATA, &limit), ==, 0);
	}
#endif
	world = make_room ();
	air = add_air (world, "Air", small, LRG_AIR_QUALITY_LOW);
	g_object_set (air, "sound", FALSE, NULL);
	g_assert_true (lrg_air_component_prepare (air));
	snap = snapshot_of (air);
	paths = lrg_air_paths_new (snap);
	lrg_air_paths_set_listener (paths, ear, 20.0f);
	for (i = 0; i < 50; i++)
	{
		guint             n = 0;
		g_autofree gfloat *x = lrg_air_responses_make_response (NULL, paths, from, 24000u + 480u * i, 0.3f, &n, NULL);

		g_assert_nonnull (x);
		g_assert_cmpuint (n, >, 0);
	}
}

/* One of its properties gets a value it may have: an end of its range, what it
 * was made with, something between, or a wrong one, which it refuses. */
static void
set_something (GObject *object,
               GRand   *random)
{
	guint                   n = 0;
	g_autofree GParamSpec **all = g_object_class_list_properties (G_OBJECT_GET_CLASS (object), &n);
	GParamSpec             *spec = all[g_rand_int_range (random, 0, (gint32) n)];
	const gint              way = g_rand_int_range (random, 0, 4);
	const gdouble           part = g_rand_double (random);
	GValue                  value = G_VALUE_INIT;

	if ((spec->flags & G_PARAM_WRITABLE) == 0 || (spec->flags & G_PARAM_CONSTRUCT_ONLY) != 0)
		return;
	g_value_init (&value, spec->value_type);
	g_param_value_set_default (spec, &value);
	if (way != 0 && G_IS_PARAM_SPEC_FLOAT (spec))
	{
		const GParamSpecFloat *f = G_PARAM_SPEC_FLOAT (spec);
		/* boxes of kilometres have a test of their own */
		const gfloat           most = g_str_has_prefix (spec->name, "size") ? 12.0f : f->maximum;

		g_value_set_float (&value, way == 1 ? f->minimum : way == 2 ? most : f->minimum + (gfloat) part * (most - f->minimum));
		if (strstr (spec->name, "cell") != NULL)
			g_value_set_float (&value, MAX (g_value_get_float (&value), 0.125f));
	}
	else if (way != 0 && G_IS_PARAM_SPEC_DOUBLE (spec))
	{
		const GParamSpecDouble *d = G_PARAM_SPEC_DOUBLE (spec);

		g_value_set_double (&value, way == 1 ? d->minimum : way == 2 ? d->maximum : d->minimum + part * (d->maximum - d->minimum));
	}
	else if (way != 0 && G_IS_PARAM_SPEC_UINT (spec))
	{
		const GParamSpecUInt *u = G_PARAM_SPEC_UINT (spec);

		g_value_set_uint (&value, way == 1 ? u->minimum : way == 2 ? u->maximum : u->minimum + (guint) (part * (u->maximum - u->minimum)));
	}
	else if (way != 0 && G_IS_PARAM_SPEC_ENUM (spec))
	{
		GEnumClass *klass = G_PARAM_SPEC_ENUM (spec)->enum_class;

		g_value_set_enum (&value, klass->values[(guint) (part * klass->n_values)].value);
	}
	else if (way != 0 && G_IS_PARAM_SPEC_BOOLEAN (spec))
		g_value_set_boolean (&value, way == 1);
	else if (way != 0 && G_IS_PARAM_SPEC_STRING (spec))
		g_value_set_string (&value, way == 1 ? "" : way == 2 ? "glass" : "\xc3\xa4 / ../ %s");
	g_object_set_property (object, spec->name, &value);
	g_value_unset (&value);
}

/* Everything of the air in one room, its properties set in any order while it
 * runs, and parts of it switched off, taken out and put in again. */
static void
test_any_order (void)
{
	const gfloat          at[3] = { 2.0f, 0.4f, 2.0f };
	const GType           types[] = { LRG_TYPE_AIR_COMPONENT, LRG_TYPE_AIR_FLOW_COMPONENT, LRG_TYPE_AIR_SOUND_COMPONENT,
		                              LRG_TYPE_AIR_SMOKE_COMPONENT, LRG_TYPE_AIR_PANE_COMPONENT, LRG_TYPE_AIR_SURFACE_COMPONENT,
		                              LRG_TYPE_AIR_FOLLOW_COMPONENT, LRG_TYPE_AIR_GUN_COMPONENT, LRG_TYPE_AIR_CHARGE_COMPONENT };
	g_autoptr(LrgWorld3D) world = NULL;
	g_autoptr(GRand)      random = g_rand_new_with_seed (3);
	LrgEntity3D          *entities[G_N_ELEMENTS (types)];
	LrgComponent         *components[G_N_ELEMENTS (types)];
	guint                 i;

	if (!in_child ())
		return;
	/* values that are refused say so */
	g_log_set_always_fatal (G_LOG_FATAL_MASK);
	world = make_room ();
	for (i = 0; i < G_N_ELEMENTS (types); i++)
	{
		entities[i] = lrg_entity3d_new_with_name ("Thing");
		components[i] = g_object_new (types[i], NULL);
		lrg_entity3d_add_component (entities[i], components[i]);
		lrg_entity3d_set_position (entities[i], at);
		lrg_world3d_add_entity (world, entities[i]);
	}
	for (i = 0; i < 400; i++)
	{
		const guint which = (guint) g_rand_int_range (random, 0, G_N_ELEMENTS (types));

		if (i % 4u != 3u)
			set_something (G_OBJECT (components[which]), random);
		else if (g_rand_boolean (random))
			lrg_component_set_enabled (components[which], g_rand_boolean (random));
		else if (lrg_entity3d_get_world (entities[which]) != NULL)
			(void) lrg_world3d_remove_entity (world, entities[which]);
		else
			lrg_world3d_add_entity (world, entities[which]);
		if (i % 2u == 0)
			lrg_world3d_step (world, (gfloat) g_rand_double_range (random, 0.001, 0.05));
	}
	for (i = 0; i < G_N_ELEMENTS (types); i++)
	{
		if (i % 2u == 0 && lrg_entity3d_get_world (entities[i]) != NULL)
			(void) lrg_world3d_remove_entity (world, entities[i]);
		g_object_unref (components[i]);
		g_object_unref (entities[i]);
	}
	run (world, 2);
}

static gchar *
save_air (LrgAirComponent *air)
{
	g_autoptr(LrgSaveContext) context = lrg_save_context_new_for_save ();
	g_autoptr(GError)         error = NULL;
	gchar                    *text;

	g_assert_true (lrg_saveable_save (LRG_SAVEABLE (air), context, &error));
	g_assert_no_error (error);
	text = lrg_save_context_to_string (context, &error);
	g_assert_no_error (error);
	return text;
}

static gboolean
load_air (LrgAirComponent *air,
          const gchar     *text)
{
	g_autoptr(LrgSaveContext) context = lrg_save_context_new_for_load (text, NULL);

	return context != NULL && lrg_saveable_load (LRG_SAVEABLE (air), context, NULL);
}

/* A level made in code has no GUIDs: it is found again all the same, and what
 * broke after the game was saved is whole again without its shards. */
static void
test_save_from_code (void)
{
	g_autofree gchar *whole = NULL;
	g_autofree gchar *broken = NULL;
	g_autofree gchar *id = NULL;
	guint             turn;

	for (turn = 0; turn < 2; turn++)
	{
		g_autoptr(LrgWorld3D) world = make_room ();
		LrgAirComponent      *air = add_air (world, "Air", small, LRG_AIR_QUALITY_LOW);
		LrgAirPaneComponent  *pane = add_pane (world, 1.0f, 8);
		LrgEntity3D          *entity = lrg_component_get_entity (LRG_COMPONENT (pane));
		guint                 n;

		run (world, 2);
		if (turn == 1)
		{
			g_assert_cmpstr (lrg_saveable_get_save_id (LRG_SAVEABLE (air)), ==, id);
			g_assert_true (load_air (air, broken));
			g_assert_false (lrg_entity3d_get_active (entity));
			continue;
		}
		id = g_strdup (lrg_saveable_get_save_id (LRG_SAVEABLE (air)));
		n = lrg_world3d_get_entity_count (world);
		whole = save_air (air);
		lrg_air_pane_component_break (pane);
		run (world, 3);
		g_assert_cmpuint (lrg_world3d_get_entity_count (world), >, n);
		broken = save_air (air);
		g_assert_true (load_air (air, whole));
		g_assert_true (lrg_entity3d_get_active (entity));
		g_assert_cmpuint (lrg_world3d_get_entity_count (world), ==, n);
		run (world, 3);
	}
}

/* Files that lost their end, or have other numbers in them. */
static void
test_save_damaged (void)
{
	static const gchar *const wrong[] = { "nan", "inf", "-1", "1e30", "1e-30", "99999999999999999999", "", "x" };
	g_autoptr(LrgWorld3D)     world = NULL;
	g_autoptr(GRand)          random = g_rand_new_with_seed (7);
	g_autofree gchar         *text = NULL;
	LrgAirComponent          *air;
	guint                     i;

	if (!in_child ())
		return;
	world = make_room ();
	air = add_air (world, "Air", small, LRG_AIR_QUALITY_LOW);
	run (world, 2);
	text = save_air (air);
	for (i = 0; i < 300; i++)
	{
		g_autoptr(GString) bad = g_string_new (text);
		const gfloat       middle[3] = { 2.0f, 1.2f, 2.0f };
		LrgAirSample       sample;
		guint              k;

		if (i % 3u == 0)
			g_string_truncate (bad, (gsize) g_rand_int_range (random, 0, (gint32) bad->len));
		else if (i % 3u == 1)
			bad->str[g_rand_int_range (random, 0, (gint32) bad->len)] = (gchar) g_rand_int_range (random, 32, 127);
		else
		{
			/* one of the numbers */
			gsize at = (gsize) g_rand_int_range (random, 0, (gint32) bad->len);
			gsize end;

			while (at < bad->len && !g_ascii_isdigit (bad->str[at]))
				at++;
			for (end = at; end < bad->len && strchr ("0123456789.e+-", bad->str[end]) != NULL; end++)
				;
			g_string_erase (bad, (gssize) at, (gssize) (end - at));
			g_string_insert (bad, (gssize) at, wrong[g_rand_int_range (random, 0, G_N_ELEMENTS (wrong))]);
		}
		(void) load_air (air, bad->str);
		run (world, 1);
		(void) lrg_air_flow_sample (flow_of (air), middle, &sample);
		if (!(isfinite (sample.pressure) && isfinite (sample.temperature)))
			g_error ("%s\ngives %g Pa, %g K", bad->str, sample.pressure, (gdouble) sample.temperature);
		for (k = 0; k < LRG_AIR_N_SPECIES; k++)
			g_assert_true (isfinite (sample.content[k]));
	}
	/* and the right one still works */
	g_assert_true (load_air (air, text));
}

/* What burned after the game was saved does not burn in the loaded one. */
static void
test_load_without_smoke (void)
{
	const gfloat          middle[3] = { 2.0f, 1.2f, 2.0f };
	g_autoptr(LrgWorld3D) world = make_room ();
	LrgAirComponent      *air = add_air (world, "Air", small, LRG_AIR_QUALITY_HIGH);
	g_autofree gchar     *text = NULL;
	gdouble               kg[2] = { 0.0, 0.0 };
	guint                 turn;

	g_assert_true (lrg_air_component_prepare (air));
	run (world, 2);
	text = save_air (air);
	g_assert_null (strstr (text, "smoke:"));
	for (turn = 0; turn < 2; turn++)
	{
		LrgAirSmoke       *smoke = lrg_air_flow_component_get_smoke (lrg_air_component_get_flow_component (air));
		g_autofree gfloat *cells = NULL;
		guint              n[3];
		gsize              i;

		if (turn == 0)
		{
			lrg_air_smoke_puff (smoke, middle, 0.4f, NULL, 0.01f, 1000.0f);
			run (world, 3);
		}
		else
			g_assert_true (load_air (air, text));
		cells = lrg_air_smoke_read (smoke, n);
		for (i = 0; i < (gsize) n[0] * n[1] * n[2]; i++)
			kg[turn] += cells[5u * i + 4u] * pow (0.125, 3.0);
	}
	g_test_message ("%.5f kg of soot, %.7f in the loaded game", kg[0], kg[1]);
	g_assert_cmpfloat (kg[0], >, 0.001);
	g_assert_cmpfloat (kg[1], <, 1e-4 * kg[0]);
}

/* A manager loads its objects in any order: a wall that another one puts back
 * after the air was loaded is there when the rooms are filled. */
static void
test_load_order (void)
{
	static const gfloat       sides[2][3] = { { 0.9f, 1.2f, 2.0f }, { 3.1f, 1.2f, 2.0f } };
	const gfloat              up[3] = { 2.0f, 30.0f, 2.0f };
	g_autoptr(LrgWorld3D)     world = make_room ();
	g_autoptr(GPtrArray)      walls = NULL;
	LrgEntity3D              *wall;
	LrgAirComponent          *air;
	LrgAirFlow               *flow;
	g_autofree gchar         *text = NULL;
	g_autoptr(LrgSaveContext) context = NULL;
	g_autoptr(GError)         error = NULL;
	LrgAirSample              sample;
	gfloat                    home[3];
	gfloat                    warm[2];
	guint                     i;

	/* two rooms of it */
	add_box (world, 1.8f, 0.0f, 0.0f, 0.4f, 2.5f, 4.0f);
	walls = lrg_entity3d_get_children (lrg_world3d_get_root (world));
	wall = g_ptr_array_index (walls, walls->len - 1u);
	air = add_air (world, "Air", small, LRG_AIR_QUALITY_LOW);
	/* no other thread: each step has seen what moved */
	lrg_air_component_set_offline (air, TRUE);
	run (world, 2);
	flow = flow_of (air);
	{
		g_autoptr(LrgAirSnapshot) snap = snapshot_of (air);

		g_assert_cmpuint (lrg_air_snapshot_get_room_at (snap, sides[0]), !=, lrg_air_snapshot_get_room_at (snap, sides[1]));
		g_assert_true (lrg_air_flow_sample (flow, sides[0], &sample));
		sample.temperature = 330.0f;
		g_assert_true (lrg_air_gas_fill (lrg_air_flow_get_gas (flow), lrg_air_snapshot_get_room_at (snap, sides[0]), &sample));
	}
	run (world, 1);
	for (i = 0; i < 2; i++)
	{
		g_assert_true (lrg_air_flow_sample (flow, sides[i], &sample) && !sample.outside);
		warm[i] = sample.temperature;
	}
	g_assert_cmpfloat (warm[0], >, warm[1] + 30.0f);
	text = save_air (air);

	/* without the wall there is one room */
	lrg_entity3d_get_position (wall, home);
	lrg_entity3d_set_position (wall, up);
	run (world, 240);
	for (i = 0; i < 2; i++)
	{
		g_assert_true (lrg_air_flow_sample (flow, sides[i], &sample));
		g_test_message ("side %u without a wall: %.2f K", i, (gdouble) sample.temperature);
		g_assert_cmpfloat (fabsf (sample.temperature - warm[i]), >, 5.0f);
	}

	context = lrg_save_context_new_for_load (text, &error);
	g_assert_no_error (error);
	lrg_saveable_begin_load (LRG_SAVEABLE (air));
	g_assert_true (lrg_saveable_load (LRG_SAVEABLE (air), context, &error));
	lrg_entity3d_set_position (wall, home);
	lrg_saveable_end_load (LRG_SAVEABLE (air));
	for (i = 0; i < 2; i++)
	{
		g_assert_true (lrg_air_flow_sample (flow, sides[i], &sample));
		g_test_message ("side %u: %.2f K saved, %.2f loaded", i, (gdouble) warm[i], (gdouble) sample.temperature);
		g_assert_cmpfloat (fabsf (sample.temperature - warm[i]), <, 1.0f);
	}
	/* and nothing is kept for a second time */
	lrg_saveable_begin_load (LRG_SAVEABLE (air));
	lrg_saveable_end_load (LRG_SAVEABLE (air));
	run (world, 2);
}

/* Another file for a landscape is another ground for the air. */
static void
test_other_land (void)
{
	static const gchar *const texts[2] = {
		"type: landscape\nseed: 5\ncells: 256\ncell-size: 2\nhills: 0\nrim: 0\n",
		"type: landscape\nseed: 9\ncells: 256\ncell-size: 2\nhills: 30\nhill-size: 60\ncalm: 0\ncalm-border: 1\nrim: 0\n"
	};
	const gfloat              min[3] = { -16.0f, -40.0f, -16.0f };
	const gfloat              size[3] = { 32.0f, 80.0f, 32.0f };
	const gfloat              down[3] = { 0.0f, -1.0f, 0.0f };
	g_autoptr(LrgAirGrid)     grid = lrg_air_grid_new (min, size, 0.5f);
	g_autoptr(LrgWorld3D)     world = lrg_world3d_new ();
	g_autoptr(LrgEntity3D)    entity = lrg_entity3d_new_with_name ("Land");
	g_autoptr(LrgComponent)   land = NULL;
	g_autofree gchar         *dir = g_dir_make_tmp ("air-XXXXXX", NULL);
	gfloat                    y[2];
	guint                     i;

	lrg_world3d_add_entity (world, entity);
	for (i = 0; i < 2; i++)
	{
		g_autofree gchar         *path = g_strdup_printf ("%s/%u.landscape.yaml", dir, i);
		g_autoptr(LrgAirSnapshot) snap = NULL;
		gfloat                    above[3] = { 0.5f, 0.0f, 0.5f };
		LrgAirHit                 hit;
		guint                     k;

		g_assert_true (g_file_set_contents (path, texts[i], -1, NULL));
		if (i == 0)
		{
			land = LRG_COMPONENT (lrg_landscape_component_new (path));
			lrg_entity3d_add_component (entity, land);
		}
		else
			g_object_set (land, "landscape-path", path, NULL);
		/* somewhere else than before */
		for (k = 0; k < 28; k++)
		{
			above[0] = -14.5f + (gfloat) k;
			g_assert_true (lrg_landscape_component_height_at (LRG_LANDSCAPE_COMPONENT (land), above[0], above[2], &y[i]));
			if (i == 0 || (fabsf (y[1] - y[0]) > 3.0f && fabsf (y[1]) < 35.0f))
				break;
		}
		g_assert_cmpuint (k, <, 28);
		(void) lrg_air_grid_sync_world (grid, world);
		while (lrg_air_grid_update (grid))
			;
		snap = lrg_air_grid_ref_snapshot (grid);
		above[1] = y[i] + 4.0f;
		g_test_message ("ground at %.2f", (gdouble) y[i]);
		g_assert_true (lrg_air_snapshot_trace (snap, above, down, 60.0f, &hit));
		g_assert_cmpfloat (fabsf (hit.position[1] - y[i]), <, 1.0f);
		g_unlink (path);
	}
	g_rmdir (dir);
}

static void
add_smoke (LrgWorld3D  *world,
           const gchar *name,
           gfloat       x,
           gfloat       y,
           gfloat       z)
{
	const gfloat                    at[3] = { x, y, z };
	g_autoptr(LrgEntity3D)          entity = lrg_entity3d_new_with_name (name);
	g_autoptr(LrgAirSmokeComponent) smoke = lrg_air_smoke_component_new ();

	g_object_set (smoke, "soot", 0.05f, "watts", 2000.0f, NULL);
	lrg_entity3d_add_component (entity, LRG_COMPONENT (smoke));
	lrg_entity3d_set_position (entity, at);
	lrg_world3d_add_entity (world, entity);
}

/* A fire warms its room and fills it with soot also where nobody sees smoke: at
 * low quality, and without it. */
static void
test_unseen_smoke (void)
{
	gdouble warm[3];
	gdouble soot[3];
	guint   i;

	for (i = 0; i < 3; i++)
	{
		g_autoptr(LrgWorld3D)     world = make_room ();
		LrgAirComponent          *air = add_air (world, "Air", small, i == 0 ? LRG_AIR_QUALITY_LOW : LRG_AIR_QUALITY_MEDIUM);
		const gfloat              at[3] = { 1.0f, 1.2f, 3.0f };
		g_autoptr(LrgAirSnapshot) snap = NULL;
		LrgAirSample              sample;

		g_object_set (air, "sound", FALSE, "smoke", i != 1, NULL);
		/* in the floor, as the middle of a hearth is */
		add_smoke (world, "Fire", 2.0f, -0.05f, 2.0f);
		g_assert_true (lrg_air_component_prepare (air));
		run (world, 300);
		/* of the room, not of the box of smoke */
		snap = snapshot_of (air);
		g_assert_true (lrg_air_gas_get_room (lrg_air_flow_get_gas (flow_of (air)), lrg_air_snapshot_get_room_at (snap, at), &sample));
		warm[i] = sample.temperature - 293.15;
		soot[i] = sample.content[LRG_AIR_SOOT] * 40.0;
		g_test_message ("%s: %.2f K warmer, %.4f g of soot", i == 0 ? "low" : i == 1 ? "no smoke" : "smoke", warm[i], soot[i] * 1e3);
	}
	/* 0.05 g a second for five; and 10 kJ in 48 kg of air of 718 J/(kg K), less what
	 * the walls have by then */
	for (i = 0; i < 3; i++)
	{
		g_assert_cmpfloat (fabs (soot[i] * 1e3 / 0.25 - 1.0), <, 0.1);
		g_assert_cmpfloat (warm[i], <, 10000.0 / (48.0 * 718.0) + 0.01);
		g_assert_cmpfloat (warm[i], >, 0.7 * 10000.0 / (48.0 * 718.0));
		g_assert_cmpfloat (fabs (warm[i] / warm[0] - 1.0), <, 0.1);
	}
}

/* Two fires that no box can hold together: the box is at the one that is nearer to
 * the ears of the level, not between them. */
static void
test_two_fires (void)
{
	g_autoptr(LrgWorld3D)  world = lrg_world3d_new ();
	const gfloat           size[3] = { 80.0f, 8.0f, 12.0f };
	LrgAirComponent       *air = add_air (world, "Air", size, LRG_AIR_QUALITY_MEDIUM);
	g_autoptr(LrgEntity3D) ears = lrg_entity3d_new_with_name ("Ears");
	guint                  i;

	add_box (world, -38.0f, -0.5f, -4.0f, 80.0f, 0.5f, 12.0f);
	g_object_set (air, "sound", FALSE, NULL);
	add_smoke (world, "West", -28.0f, 0.5f, 2.0f);
	add_smoke (world, "East", 32.0f, 0.5f, 2.0f);
	add_smoke (world, "East too", 33.0f, 0.5f, 2.0f);
	lrg_world3d_add_entity (world, ears);
	lrg_world3d_set_audio_listener (world, ears);
	for (i = 0; i < 4; i++)
	{
		/* past the middle by a little it stays where it is */
		static const gfloat x[4] = { -20.0f, 3.5f, 20.0f, 0.5f };
		const gfloat        at[3] = { x[i], 1.7f, 2.0f };
		const gfloat        fire = i < 2 ? -28.0f : 32.0f;
		gfloat              min[3];
		gfloat              max[3];

		lrg_entity3d_set_position (ears, at);
		if (i == 0)
			g_assert_true (lrg_air_component_prepare (air));
		run (world, 60);
		lrg_air_smoke_get_box (lrg_air_flow_component_get_smoke (lrg_air_component_get_flow_component (air)), min, max, NULL);
		g_test_message ("ears at %.1f: the box is from %.1f to %.1f", (gdouble) x[i], (gdouble) min[0], (gdouble) max[0]);
		g_assert_cmpfloat (min[0] + 1.0f, <, fire);
		g_assert_cmpfloat (max[0] - 0.9f, >, fire + (i < 2 ? 0.0f : 1.0f));
	}
}

/* A radio that plays from the beginning sounds through the air also when the
 * first frames are too short for a fixed step, and goes on when the player chooses
 * another quality. */
static void
test_radio (void)
{
	g_autoptr(LrgWorld3D)              world = make_room ();
	LrgAirComponent                   *air = add_air (world, "Air", small, LRG_AIR_QUALITY_MEDIUM);
	g_autoptr(LrgEntity3D)             radio = lrg_entity3d_new_with_name ("Radio");
	g_autoptr(LrgAudioSourceComponent) source = lrg_audio_source_component_new ();
	g_autoptr(LrgWaveData)             wave = NULL;
	const gfloat                       at[3] = { 1.0f, 1.0f, 1.0f };
	gfloat                             samples[480];
	LrgAirSound                       *first;
	LrgAirSound                       *second;
	guint                              i;

	for (i = 0; i < G_N_ELEMENTS (samples); i++)
		samples[i] = sinf (2.0f * (gfloat) G_PI * (gfloat) i / 48.0f);
	wave = lrg_wave_data_new_from_samples (48000, 32, 1, (const guint8 *) samples, sizeof samples);
	g_object_set (air, "smoke", FALSE, NULL);
	lrg_audio_source_component_set_wave (source, wave);
	g_object_set (source, "air-level", 70.0f, "loop", TRUE, "autoplay", TRUE, NULL);
	lrg_entity3d_add_component (radio, LRG_COMPONENT (source));
	lrg_entity3d_set_position (radio, at);
	lrg_world3d_add_entity (world, radio);

	lrg_world3d_step (world, 1.0f / 240.0f);
	g_assert_nonnull (lrg_air_component_get_sound_component (air));
	first = lrg_air_sound_component_get_sound (lrg_air_component_get_sound_component (air));
	g_assert_cmpuint (lrg_air_sound_get_n_playing (first), ==, 1);
	g_assert_true (lrg_audio_source_component_is_playing (source));

	g_object_ref (first);
	g_object_set (air, "quality", LRG_AIR_QUALITY_LOW, NULL);
	run (world, 3);
	second = lrg_air_sound_component_get_sound (lrg_air_component_get_sound_component (air));
	g_assert_true (second != first);
	g_assert_cmpuint (lrg_air_sound_get_n_playing (second), ==, 1);
	g_object_unref (first);
	/* what is not to go on does not */
	g_object_set (source, "loop", FALSE, NULL);
	g_object_set (air, "quality", LRG_AIR_QUALITY_MEDIUM, NULL);
	run (world, 3);
	second = lrg_air_sound_component_get_sound (lrg_air_component_get_sound_component (air));
	g_assert_cmpuint (lrg_air_sound_get_n_playing (second), ==, 0);
	g_assert_false (lrg_audio_source_component_is_playing (source));
}

/* Gas in a room, the pressure of a tank and a radio are the game's and not that
 * of the graphics settings. */
static void
test_other_quality (void)
{
	static const LrgAirQuality order[] = { LRG_AIR_QUALITY_LOW, LRG_AIR_QUALITY_HIGH, LRG_AIR_QUALITY_OFF, LRG_AIR_QUALITY_MEDIUM };
	g_autoptr(LrgWorld3D)          world = make_room ();
	LrgAirComponent               *air = add_air (world, "Air", small, LRG_AIR_QUALITY_MEDIUM);
	g_autoptr(LrgEntity3D)         bottle = lrg_entity3d_new_with_name ("Bottle");
	g_autoptr(LrgAirTankComponent) tank = lrg_air_tank_component_new ("carbon-dioxide", 0.01f, 2.0e6f);
	const gfloat                   at[3] = { 1.0f, 1.0f, 1.0f };
	LrgAirFlow                    *flow;
	LrgAirSample                   there;
	LrgAirSample                   first;
	LrgAirSample                   now;
	gdouble                        left[2];
	guint                          i;

	g_object_set (air, "smoke", FALSE, "sound", FALSE, NULL);
	g_object_set (tank, "hole", 0.005f, "open", TRUE, NULL);
	lrg_entity3d_add_component (bottle, LRG_COMPONENT (tank));
	lrg_entity3d_set_position (bottle, at);
	lrg_world3d_add_entity (world, bottle);
	g_assert_true (lrg_air_component_prepare (air));
	run (world, 60);
	g_object_set (tank, "open", FALSE, NULL);
	run (world, 2);
	flow = flow_of (air);
	g_assert_true (lrg_air_flow_sample (flow, at, &first));
	(void) lrg_air_tank_component_get_content (tank, &there);
	left[0] = there.pressure;
	g_assert_cmpfloat (first.content[LRG_AIR_CARBON_DIOXIDE], >, 0.002f);
	for (i = 0; i < G_N_ELEMENTS (order); i++)
	{
		guint wait;

		g_object_set (air, "quality", order[i], NULL);
		run (world, 10);
		if (order[i] == LRG_AIR_QUALITY_OFF)
			continue;
		for (wait = 0; wait < 5000 && lrg_air_flow_component_get_flow (lrg_air_component_get_flow_component (air)) == NULL; wait++)
		{
			run (world, 1);
			g_usleep (1000);
		}
		run (world, 2);
		flow = flow_of (air);
		g_assert_true (lrg_air_flow_sample (flow, at, &now));
		(void) lrg_air_tank_component_get_content (tank, &there);
		left[1] = there.pressure;
		g_test_message ("%u: CO2 %.5f of %.5f kg/m3, %.0f of %.0f Pa, bottle at %.4g of %.4g Pa", i, (gdouble) now.content[LRG_AIR_CARBON_DIOXIDE],
		                (gdouble) first.content[LRG_AIR_CARBON_DIOXIDE], (gdouble) now.pressure, (gdouble) first.pressure, left[1], left[0]);
		/* cells of another size measure the room a little otherwise */
		g_assert_cmpfloat (fabsf (now.content[LRG_AIR_CARBON_DIOXIDE] / first.content[LRG_AIR_CARBON_DIOXIDE] - 1.0f), <, 0.03f);
		g_assert_cmpfloat (fabs (left[1] / left[0] - 1.0), <, 0.01);
	}

	/* a menu over a level that stands still: one quality after the other without a
	 * step between them, and a game that is saved between two */
	for (i = 0; i < 2; i++)
	{
		g_object_set (air, "quality", LRG_AIR_QUALITY_LOW, NULL);
		if (i == 0)
		{
			g_assert_true (lrg_air_component_prepare (air));
			g_object_set (air, "quality", LRG_AIR_QUALITY_MEDIUM, NULL);
		}
		else
		{
			g_autoptr(LrgWorld3D) other = make_room ();
			LrgAirComponent      *elsewhere = add_air (other, "Air", small, LRG_AIR_QUALITY_MEDIUM);
			g_autofree gchar     *text = save_air (air);

			g_object_set (elsewhere, "smoke", FALSE, "sound", FALSE, NULL);
			g_assert_true (load_air (elsewhere, text));
			g_assert_true (lrg_air_flow_sample (flow_of (elsewhere), at, &now));
			g_test_message ("saved in between: CO2 %.5f of %.5f kg/m3", (gdouble) now.content[LRG_AIR_CARBON_DIOXIDE],
			                (gdouble) first.content[LRG_AIR_CARBON_DIOXIDE]);
			g_assert_cmpfloat (fabsf (now.content[LRG_AIR_CARBON_DIOXIDE] / first.content[LRG_AIR_CARBON_DIOXIDE] - 1.0f), <, 0.03f);
		}
		g_assert_true (lrg_air_component_prepare (air));
		g_assert_true (lrg_air_flow_sample (flow_of (air), at, &now));
		g_test_message ("in a hurry %u: CO2 %.5f of %.5f kg/m3", i, (gdouble) now.content[LRG_AIR_CARBON_DIOXIDE],
		                (gdouble) first.content[LRG_AIR_CARBON_DIOXIDE]);
		g_assert_cmpfloat (fabsf (now.content[LRG_AIR_CARBON_DIOXIDE] / first.content[LRG_AIR_CARBON_DIOXIDE] - 1.0f), <, 0.03f);
		run (world, 2);
	}
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	lrg_engine_startup (lrg_engine_get_default (), NULL);
	lrg_registry_register_builtin (lrg_engine_get_registry (lrg_engine_get_default ()));
	g_test_add_func ("/air/level/kilometres", test_kilometres);
	g_test_add_func ("/air/level/tiny-cells", test_tiny_cells);
	g_test_add_func ("/air/level/nowhere", test_nowhere);
	g_test_add_func ("/air/level/far-things", test_far_things);
	g_test_add_func ("/air/level/two", test_two);
	g_test_add_func ("/air/level/taken-apart", test_taken_apart);
	g_test_add_func ("/air/level/flashes", test_flashes);
	g_test_add_func ("/air/level/strip", test_strip);
	g_test_add_func ("/air/level/echo", test_echo);
	g_test_add_func ("/air/level/changes-seen", test_changes_seen);
	g_test_add_func ("/air/level/terrain-craters", test_terrain_craters);
	g_test_add_func ("/air/level/rooms-later", test_rooms_later);
	g_test_add_func ("/air/level/processor-smoke", test_processor_smoke);
	g_test_add_func ("/air/level/prepared", test_prepared);
	g_test_add_func ("/air/level/many-temperatures", test_many_temperatures);
	g_test_add_func ("/air/level/any-order", test_any_order);
	g_test_add_func ("/air/level/save-from-code", test_save_from_code);
	g_test_add_func ("/air/level/save-damaged", test_save_damaged);
	g_test_add_func ("/air/level/load-without-smoke", test_load_without_smoke);
	g_test_add_func ("/air/level/load-order", test_load_order);
	g_test_add_func ("/air/level/other-land", test_other_land);
	g_test_add_func ("/air/level/unseen-smoke", test_unseen_smoke);
	g_test_add_func ("/air/level/two-fires", test_two_fires);
	g_test_add_func ("/air/level/radio", test_radio);
	g_test_add_func ("/air/level/other-quality", test_other_quality);
	return g_test_run ();
}
