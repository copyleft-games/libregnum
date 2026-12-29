/* test-liquid-life.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Liquids in levels that come and go: loaded and dropped hundreds of times,
 * saved and loaded, switched off, moved to another level, and played for hours
 * in frames of every length.
 */

#include <math.h>
#include <string.h>
#include <libregnum.h>

static void
add_wall (LrgWorld3D  *world,
          const gchar *name,
          gfloat       x0,
          gfloat       y0,
          gfloat       z0,
          gfloat       x1,
          gfloat       y1,
          gfloat       z1)
{
	g_autoptr(LrgEntity3D)            entity = lrg_entity3d_new ();
	g_autoptr(LrgColliderComponent3D) shape = NULL;
	g_autoptr(LrgRigidBodyComponent)  body = lrg_rigid_body_component_new (LRG_DYNAMICS_BODY_STATIC);
	const gfloat                      p[3] = { 0.5f * (x0 + x1), 0.5f * (y0 + y1), 0.5f * (z0 + z1) };

	shape = g_object_new (LRG_TYPE_COLLIDER_COMPONENT3D, "kind", LRG_COLLIDER3D_BOX, "half-extent-x", 0.5f * (x1 - x0),
	                      "half-extent-y", 0.5f * (y1 - y0), "half-extent-z", 0.5f * (z1 - z0), NULL);
	lrg_entity3d_set_name (entity, name);
	lrg_entity3d_set_position (entity, p);
	lrg_entity3d_add_component (entity, LRG_COMPONENT (body));
	lrg_entity3d_add_component (entity, LRG_COMPONENT (shape));
	lrg_world3d_add_entity (world, entity);
}

static LrgEntity3D *
find (LrgWorld3D  *world,
      const gchar *name)
{
	g_autoptr(GPtrArray) all = lrg_entity3d_get_children (lrg_world3d_get_root (world));
	guint                i;

	for (i = 0; i < all->len; i++)
		if (g_strcmp0 (lrg_entity3d_get_name (g_ptr_array_index (all, i)), name) == 0)
			return g_ptr_array_index (all, i);
	return NULL;
}

/* A basin of 4 x 3 m with walls of 1.5 m, 1 m of water, and a crate of 60 kg. */
static LrgWorld3D *
pool_new (gfloat cell)
{
	LrgWorld3D                         *world = lrg_world3d_new ();
	g_autoptr(LrgEntity3D)              flood = lrg_entity3d_new ();
	g_autoptr(LrgEntity3D)              bath = lrg_entity3d_new ();
	g_autoptr(LrgEntity3D)              crate = lrg_entity3d_new ();
	g_autoptr(LrgLiquidComponent)       liquid = lrg_liquid_component_new (NULL, 6.0f, 3.0f, 6.0f);
	g_autoptr(LrgLiquidSourceComponent) source = lrg_liquid_source_component_new (0.0f, 0.3f);
	g_autoptr(LrgRigidBodyComponent)    body = lrg_rigid_body_component_new (LRG_DYNAMICS_BODY_DYNAMIC);
	g_autoptr(LrgColliderComponent3D)   shape = NULL;
	const gfloat                        middle[3] = { 0.0f, 1.0f, 0.0f };
	const gfloat                        low[3] = { 0.0f, 0.1f, 0.0f };
	const gfloat                        above[3] = { 0.5f, 1.3f, 0.2f };

	add_wall (world, "Floor", -3.0f, -0.5f, -3.0f, 3.0f, 0.0f, 3.0f);
	add_wall (world, "West", -2.5f, 0.0f, -2.0f, -2.0f, 1.5f, 2.0f);
	add_wall (world, "East", 2.0f, 0.0f, -2.0f, 2.5f, 1.5f, 2.0f);
	add_wall (world, "North", -2.5f, 0.0f, -2.0f, 2.5f, 1.5f, -1.5f);
	add_wall (world, "South", -2.5f, 0.0f, 1.5f, 2.5f, 1.5f, 2.0f);
	shape = g_object_new (LRG_TYPE_COLLIDER_COMPONENT3D, "kind", LRG_COLLIDER3D_BOX, "half-extent-x", 0.25f, "half-extent-y",
	                      0.25f, "half-extent-z", 0.25f, NULL);
	g_object_set (liquid, "cell", cell, NULL);
	g_object_set (source, "fill", 0.9f, NULL);
	lrg_rigid_body_component_set_mass (body, 60.0f);
	lrg_entity3d_set_name (flood, "Flood");
	lrg_entity3d_set_name (bath, "Bath");
	lrg_entity3d_set_name (crate, "Crate");
	lrg_entity3d_set_position (flood, middle);
	lrg_entity3d_set_position (bath, low);
	lrg_entity3d_set_position (crate, above);
	lrg_entity3d_add_component (flood, LRG_COMPONENT (liquid));
	lrg_entity3d_add_component (bath, LRG_COMPONENT (source));
	lrg_entity3d_add_component (crate, LRG_COMPONENT (body));
	lrg_entity3d_add_component (crate, LRG_COMPONENT (shape));
	lrg_world3d_add_entity (world, flood);
	lrg_world3d_add_entity (world, bath);
	lrg_world3d_add_entity (world, crate);
	lrg_world3d_ensure_physics (world);
	return world;
}

static LrgLiquidComponent *
liquid_of (LrgWorld3D *world)
{
	return LRG_LIQUID_COMPONENT (lrg_entity3d_get_component (find (world, "Flood"), LRG_TYPE_LIQUID_COMPONENT));
}

static gdouble
crate_height (LrgWorld3D *world)
{
	gfloat p[3];

	lrg_entity3d_get_world_position (find (world, "Crate"), p);
	return p[1];
}

static void
run (LrgWorld3D *world,
     gdouble     seconds)
{
	guint n = (guint) (seconds * 60.0 + 0.5);

	while (n-- > 0)
		lrg_world3d_step (world, 1.0f / 60.0f);
}

/* A number of /proc/self/status, or files that are open. */
static guint
look_up (const gchar *what)
{
	g_autofree gchar *text = NULL;
	const gchar      *at;

#ifdef G_OS_WIN32
	/* Wine shows the host's, where "self" is the server that all programs share */
	return 0;
#endif
	if (g_str_equal (what, "files"))
	{
		g_autoptr(GDir) dir = g_dir_open ("/proc/self/fd", 0, NULL);
		guint           n = 0;

		while (dir != NULL && g_dir_read_name (dir) != NULL)
			n++;
		return n;
	}
	if (!g_file_get_contents ("/proc/self/status", &text, NULL, NULL))
		return 0;
	at = strstr (text, what);
	return at != NULL ? (guint) g_ascii_strtoull (at + strlen (what), NULL, 10) : 0;
}

/* Threads that were told to stop may need a moment. */
static guint
threads_settle (guint want)
{
	guint i;

	for (i = 0; i < 2000 && look_up ("Threads:") > want; i++)
		g_usleep (10000);
	return look_up ("Threads:");
}

static void
test_reload (void)
{
	guint threads = 0;
	guint files = 0;
	guint memory = 0;
	guint i;

	for (i = 0; i < 300; i++)
	{
		g_autoptr(LrgWorld3D) world = pool_new (0.25f);

		run (world, 0.2);
		g_assert_nonnull (lrg_liquid_component_get_flow (liquid_of (world)));
		if (i == 50)
		{
			threads = look_up ("Threads:");
			files = look_up ("files");
			memory = look_up ("VmRSS:");
		}
	}
	g_test_message ("threads %u to %u, files %u to %u, memory %u to %u kB", threads, threads_settle (threads), files,
	                look_up ("files"), memory, look_up ("VmRSS:"));
	g_assert_cmpuint (threads_settle (threads), <=, threads);
	g_assert_cmpuint (look_up ("files"), <=, files);
	/* 250 levels: a leak of a kilobyte each would not show, one of the floors
	 * would be 100 MB */
	if (g_getenv ("LRG_TEST_MEMCHECK") == NULL)
		g_assert_cmpuint (look_up ("VmRSS:"), <, memory + 12000u);
}

/* The level goes while a thread reads its floors. */
static void
test_drop_early (void)
{
	const guint threads = look_up ("Threads:");
	guint       i;

	for (i = 0; i < 40; i++)
	{
		g_autoptr(LrgWorld3D) world = pool_new (0.25f);
		LrgLiquidComponent   *liquid = liquid_of (world);

		g_object_set (liquid, "size-x", 60.0f, "size-z", 60.0f, "size-y", 6.0f, NULL);
		lrg_world3d_step (world, 1.0f / 60.0f);
		g_usleep (i * 1500);
		if (i % 4 == 1)
			g_object_set (liquid, "cell", 0.3f, NULL);
		else if (i % 4 == 2)
			lrg_component_set_enabled (LRG_COMPONENT (liquid), FALSE);
		else if (i % 4 == 3)
			lrg_entity3d_remove_component (find (world, "Flood"), LRG_COMPONENT (liquid));
		lrg_world3d_step (world, 1.0f / 60.0f);
	}
	g_assert_cmpuint (threads_settle (threads + 2u), <=, threads + 2u);
}

/* A large level does not stop the game while it is read, and what a game that
 * waits gets is the same. */
static void
test_background (void)
{
	g_autoptr(LrgWorld3D) world = pool_new (0.25f);
	g_autoptr(LrgWorld3D) waits = pool_new (0.25f);
	LrgLiquidComponent   *liquid = liquid_of (world);
	gdouble               worst = 0.0;
	gint64                begun = g_get_monotonic_time ();
	guint                 frames = 0;
	guint                 cells;
	guint                 same;

	g_object_set (liquid, "size-x", 100.0f, "size-z", 100.0f, "size-y", 6.0f, NULL);
	while (lrg_liquid_component_get_flow (liquid) == NULL && g_get_monotonic_time () < begun + 60 * G_USEC_PER_SEC)
	{
		const gint64 t = g_get_monotonic_time ();

		lrg_world3d_step (world, 1.0f / 60.0f);
		worst = MAX (worst, (gdouble) (g_get_monotonic_time () - t) * 1e-3);
		frames++;
		g_usleep (2000);
	}
	g_assert_nonnull (lrg_liquid_component_get_flow (liquid));
	g_test_message ("floors of 100 x 100 m after %.2f s, %u frames, none longer than %.1f ms",
	                (gdouble) (g_get_monotonic_time () - begun) * 1e-6, frames, worst);
	g_assert_cmpuint (frames, >, 3);
	run (world, 1.0);
	g_assert_cmpfloat (lrg_liquid_flow_get_volume (lrg_liquid_component_get_flow (liquid)), >, 11.0);

	liquid = liquid_of (waits);
	g_object_set (liquid, "size-x", 100.0f, "size-z", 100.0f, "size-y", 6.0f, NULL);
	g_assert_true (lrg_liquid_component_prepare (liquid));
	g_assert_nonnull (lrg_liquid_component_get_flow (liquid));
	/* the bath is full when the first frame begins */
	g_assert_cmpfloat_with_epsilon (lrg_liquid_flow_get_volume (lrg_liquid_component_get_flow (liquid)), 12.0, 0.2);
	(void) lrg_liquid_flow_get_n_wet (lrg_liquid_component_get_flow (liquid), &cells);
	(void) lrg_liquid_flow_get_n_wet (lrg_liquid_component_get_flow (liquid_of (world)), &same);
	g_assert_cmpuint (cells, ==, same);
}

/* An entity that is switched off holds nothing up, and does again. */
static void
test_inactive (void)
{
	g_autoptr(LrgWorld3D) world = pool_new (0.25f);
	gdouble               afloat;

	run (world, 10.0);
	afloat = crate_height (world);
	g_assert_cmpfloat_with_epsilon (afloat, 1.0 + 0.25 - 60.0 / 998.2 / 0.25, 0.03);
	lrg_entity3d_set_active (find (world, "Flood"), FALSE);
	run (world, 3.0);
	g_test_message ("crate at %.3f, without water at %.3f", afloat, crate_height (world));
	g_assert_cmpfloat_with_epsilon (crate_height (world), 0.25, 0.02);
	lrg_entity3d_set_active (find (world, "Flood"), TRUE);
	run (world, 15.0);
	g_assert_cmpfloat_with_epsilon (crate_height (world), afloat, 0.01);
}

/* Taken from one level to another, it is not the flood of the first. */
static void
test_other_level (void)
{
	g_autoptr(LrgWorld3D)         a = pool_new (0.25f);
	g_autoptr(LrgWorld3D)         b = lrg_world3d_new ();
	g_autoptr(LrgLiquidComponent) liquid = g_object_ref (liquid_of (a));
	g_autoptr(LrgEntity3D)        entity = lrg_entity3d_new ();
	const gfloat                  far[3] = { 20.0f, 1.0f, 0.0f };

	run (a, 1.0);
	g_assert_cmpfloat (lrg_liquid_flow_get_volume (lrg_liquid_component_get_flow (liquid)), >, 11.0);
	/* out and in again: the water is still there */
	lrg_entity3d_remove_component (find (a, "Flood"), LRG_COMPONENT (liquid));
	lrg_entity3d_add_component (find (a, "Flood"), LRG_COMPONENT (liquid));
	run (a, 0.5);
	g_assert_cmpfloat (lrg_liquid_flow_get_volume (lrg_liquid_component_get_flow (liquid)), >, 11.0);
	lrg_entity3d_remove_component (find (a, "Flood"), LRG_COMPONENT (liquid));
	add_wall (b, "Floor", 15.0f, -0.5f, -5.0f, 25.0f, 0.0f, 5.0f);
	lrg_entity3d_set_position (entity, far);
	lrg_entity3d_add_component (entity, LRG_COMPONENT (liquid));
	lrg_world3d_add_entity (b, entity);
	run (b, 0.5);
	g_assert_nonnull (lrg_liquid_component_get_flow (liquid));
	g_assert_cmpfloat (lrg_liquid_flow_get_volume (lrg_liquid_component_get_flow (liquid)), ==, 0.0);
	g_assert_cmpfloat (lrg_liquid_flow_add_volume (lrg_liquid_component_get_flow (liquid), far, 0.5f, 0.1f, NULL), >, 0.09f);
	run (a, 0.5);
}

/* The settings, in every order, give one flow with all of them. */
static void
test_order (void)
{
	const gchar *names[] = { "size-x", "size-y", "size-z", "cell", "rain", "water-depth" };
	const gfloat values[] = { 6.0f, 3.0f, 6.0f, 0.5f, 10.0f, 3.0f };
	guint        i;
	guint        k;

	for (i = 0; i < 60; i++)
	{
		g_autoptr(LrgWorld3D) world = pool_new (0.25f);
		LrgLiquidComponent   *liquid = liquid_of (world);

		g_object_set (liquid, "size-x", 0.0f, NULL);
		for (k = 0; k < 6; k++)
		{
			const guint j = (k * (1u + i % 5u * 0u) + i) % 6u;

			g_object_set (liquid, names[j], values[j], NULL);
			if (i % 3 == k % 3)
				run (world, 0.05);
		}
		run (world, 0.1);
		g_assert_nonnull (lrg_liquid_component_get_flow (liquid));
		g_assert_cmpfloat_with_epsilon (lrg_air_snapshot_get_cell_size (lrg_liquid_flow_get_snapshot (lrg_liquid_component_get_flow (liquid)), 1),
		                                0.5f, 1e-6f);
	}
	/* what is set to what it is loses nothing */
	{
		g_autoptr(LrgWorld3D) world = pool_new (0.25f);
		LrgLiquidFlow        *flow;

		run (world, 0.5);
		flow = lrg_liquid_component_get_flow (liquid_of (world));
		g_object_set (liquid_of (world), "liquid", "water", "size-x", 6.0f, "cell", 0.25f, NULL);
		g_assert_true (lrg_liquid_component_get_flow (liquid_of (world)) == flow);
		lrg_liquid_component_set_grid (liquid_of (world), NULL, 0);
		run (world, 0.5);
		g_assert_nonnull (lrg_liquid_component_get_flow (liquid_of (world)));
	}
}

static gchar *
save (LrgWorld3D *world)
{
	g_autoptr(LrgSaveContext) context = lrg_save_context_new_for_save ();
	g_autoptr(GError)         error = NULL;
	gchar                    *text;

	g_assert_true (lrg_saveable_save (LRG_SAVEABLE (liquid_of (world)), context, &error));
	g_assert_no_error (error);
	text = lrg_save_context_to_string (context, &error);
	g_assert_no_error (error);
	return text;
}

static void
load (LrgWorld3D  *world,
      const gchar *text)
{
	g_autoptr(GError)         error = NULL;
	g_autoptr(LrgSaveContext) context = lrg_save_context_new_for_load (text, &error);

	g_assert_no_error (error);
	g_assert_true (lrg_saveable_load (LRG_SAVEABLE (liquid_of (world)), context, &error));
	g_assert_no_error (error);
}

/* Saved and loaded again and again, in the same game and in new ones, there is
 * as much water as there was: what the crate displaces is not water. */
static void
test_save (void)
{
	g_autoptr(LrgWorld3D) world = pool_new (0.25f);
	g_autofree gchar     *text = NULL;
	gdouble               before;
	gdouble               height;
	guint                 i;

	run (world, 10.0);
	before = lrg_liquid_flow_get_volume (lrg_liquid_component_get_flow (liquid_of (world)));
	height = crate_height (world);
	for (i = 0; i < 20; i++)
	{
		g_autofree gchar *mine = save (world);

		load (world, mine);
		run (world, 0.5);
	}
	g_test_message ("%.5f m3, after 20 loads %.5f; crate at %.4f and %.4f", before,
	                lrg_liquid_flow_get_volume (lrg_liquid_component_get_flow (liquid_of (world))), height, crate_height (world));
	g_assert_cmpfloat_with_epsilon (lrg_liquid_flow_get_volume (lrg_liquid_component_get_flow (liquid_of (world))), before, 1e-4);
	/* it still bobs a little, as waves in a basin go on for minutes */
	g_assert_cmpfloat_with_epsilon (crate_height (world), height, 0.02);

	text = save (world);
	for (i = 0; i < 10; i++)
	{
		g_autoptr(LrgWorld3D) next = pool_new (0.25f);
		g_autofree gchar     *early = NULL;

		load (next, text);
		/* saved again before the floors were there */
		early = save (next);
		g_assert_cmpstr (early, ==, text);
		run (next, 3.0);
		g_assert_cmpfloat_with_epsilon (lrg_liquid_flow_get_volume (lrg_liquid_component_get_flow (liquid_of (next))), before, 1e-3);
		g_free (text);
		text = save (next);
	}

	/* the level was changed since: other cells, and a larger box */
	{
		g_autoptr(LrgWorld3D) finer = pool_new (0.2f);
		g_autoptr(LrgWorld3D) wider = pool_new (0.25f);

		load (finer, text);
		run (finer, 3.0);
		g_test_message ("in cells of 0.2 m %.4f m3", lrg_liquid_flow_get_volume (lrg_liquid_component_get_flow (liquid_of (finer))));
		g_assert_cmpfloat_with_epsilon (lrg_liquid_flow_get_volume (lrg_liquid_component_get_flow (liquid_of (finer))), before, 0.02 * before);
		g_object_set (liquid_of (wider), "size-x", 9.0f, NULL);
		load (wider, text);
		run (wider, 3.0);
		g_assert_cmpfloat_with_epsilon (lrg_liquid_flow_get_volume (lrg_liquid_component_get_flow (liquid_of (wider))), before, 1e-3);
	}
}

/* What a flood carries is saved with it: mud, warmth, oil on top. */
static void
test_save_cargo (void)
{
	g_autoptr(LrgWorld3D)      world = pool_new (0.25f);
	g_autoptr(LrgWorld3D)      next = pool_new (0.25f);
	g_autoptr(LrgLiquid)       oil = lrg_liquid_new_preset ("oil");
	g_autoptr(LrgLiquidMatter) mud = lrg_liquid_matter_new_preset ("mud");
	g_autofree gchar          *text = NULL;
	LrgLiquidFlow             *flow;
	LrgLiquidTotals            before;
	LrgLiquidTotals            after;
	gfloat                     p[3];

	run (world, 3.0);
	flow = lrg_liquid_component_get_flow (liquid_of (world));
	lrg_entity3d_get_world_position (lrg_component_get_entity (LRG_COMPONENT (liquid_of (world))), p);
	lrg_liquid_flow_add_matter (flow, mud);
	g_assert_cmpfloat (lrg_liquid_flow_give_matter (flow, p, 1.0f, 0, 2.5), ==, 2.5);
	g_assert_cmpfloat (lrg_liquid_flow_give_heat (flow, p, 1.0f, 1e6), >, 0.99e6);
	g_assert_cmpfloat (lrg_liquid_flow_add_film (flow, oil, p, 1.0f, 0.002), ==, 0.002);
	run (world, 0.5);
	lrg_liquid_flow_get_totals (flow, &before, NULL);
	text = save (world);
	load (next, text);
	run (next, 3.0);
	flow = lrg_liquid_component_get_flow (liquid_of (next));
	lrg_liquid_flow_get_totals (flow, &after, NULL);
	g_assert_cmpfloat_with_epsilon (after.matter[0], before.matter[0], 1e-4 * before.matter[0]);
	g_assert_cmpfloat_with_epsilon (after.volume[1], before.volume[1], 1e-4 * before.volume[1]);
	g_assert_cmpfloat_with_epsilon (after.temperature, before.temperature, 0.01);
}

/* Files that were cut short or spoiled change nothing and end nothing. */
static LrgLiquidSourceComponent *
add_matter_source (LrgWorld3D  *world,
                   const gchar *matter,
                   gfloat       rate)
{
	g_autoptr(LrgLiquidSourceComponent) source = lrg_liquid_source_component_new (0.0f, 0.3f);

	g_object_set (source, "matter", matter, "matter-rate", rate, NULL);
	lrg_entity3d_add_component (find (world, "Bath"), LRG_COMPONENT (source));
	return source;
}

/* Mud is mud after a load, whoever pours what then. */
static void
test_save_kinds (void)
{
	g_autoptr(LrgWorld3D)      world = pool_new (0.25f);
	g_autoptr(LrgWorld3D)      next = pool_new (0.25f);
	g_autoptr(LrgLiquid)       oil = lrg_liquid_new_preset ("oil");
	g_autoptr(LrgLiquidMatter) mud = lrg_liquid_matter_new_preset ("mud");
	g_autoptr(LrgLiquidMatter) salt = lrg_liquid_matter_new_preset ("salt");
	g_autoptr(LrgLiquidMatter) own = lrg_liquid_matter_new_preset ("sand");
	g_autofree gchar          *text = NULL;
	LrgLiquidSourceComponent  *source;
	LrgLiquidFlow             *flow;
	LrgLiquidTotals            t;
	gfloat                     p[3];

	own->diameter = 0.001f;
	run (world, 1.0);
	source = add_matter_source (world, "mud", 1.0f);
	run (world, 2.0);
	g_object_set (source, "matter-rate", 0.0f, NULL);
	flow = lrg_liquid_component_get_flow (liquid_of (world));
	lrg_entity3d_get_world_position (find (world, "Flood"), p);
	/* and one that no preset is */
	g_assert_cmpuint (lrg_liquid_flow_add_matter (flow, own), ==, 1);
	g_assert_cmpfloat (lrg_liquid_flow_give_matter (flow, p, 1.0f, 1, 7.0), ==, 7.0);
	g_assert_cmpfloat (lrg_liquid_flow_add_film (flow, oil, p, 0.3f, 0.002), ==, 0.002);
	text = save (world);

	/* here salt comes first */
	source = add_matter_source (next, "salt", 0.5f);
	run (next, 1.0);
	g_object_set (source, "matter-rate", 0.0f, NULL);
	load (next, text);
	run (next, 2.0);
	flow = lrg_liquid_component_get_flow (liquid_of (next));
	lrg_liquid_flow_get_totals (flow, &t, NULL);
	g_assert_cmpuint (lrg_liquid_flow_add_matter (flow, salt), ==, 0);
	g_assert_cmpuint (lrg_liquid_flow_add_matter (flow, mud), ==, 1);
	g_assert_cmpuint (lrg_liquid_flow_add_matter (flow, own), ==, 2);
	g_assert_cmpfloat (t.matter[0], ==, 0.0);
	g_assert_cmpfloat_with_epsilon (t.matter[1], 2.0, 0.05);
	g_assert_cmpfloat_with_epsilon (t.matter[2], 7.0, 1e-3);
	g_assert_cmpfloat_with_epsilon (t.volume[1], 0.002, 1e-5);
	g_assert_nonnull (lrg_liquid_flow_get_film (flow));
	g_assert_cmpfloat (lrg_liquid_flow_get_film (flow)->density, ==, oil->density);
}

/* What lies on floors that dried is saved, and what lay there before a load is
 * not there after it. */
static void
test_save_dry (void)
{
	g_autoptr(LrgWorld3D)      world = pool_new (0.25f);
	g_autoptr(LrgWorld3D)      next = pool_new (0.25f);
	g_autoptr(LrgLiquidMatter) sand = lrg_liquid_matter_new_preset ("sand");
	g_autofree gchar          *clean = NULL;
	g_autofree gchar          *text = NULL;
	LrgLiquidFlow             *flow;
	LrgLiquidTotals            before;
	LrgLiquidTotals            t;
	gdouble                    in;
	gdouble                    out;
	gdouble                    spilled;
	gfloat                     p[3];
	guint                      i;

	run (world, 1.0);
	clean = save (world);
	flow = lrg_liquid_component_get_flow (liquid_of (world));
	lrg_entity3d_get_world_position (find (world, "Bath"), p);
	lrg_liquid_flow_add_matter (flow, sand);
	g_assert_cmpfloat (lrg_liquid_flow_give_matter (flow, p, 1.0f, 0, 2.5), ==, 2.5);
	run (world, 20.0);
	for (i = 0; i < 300; i++)
	{
		lrg_liquid_flow_add_volume (flow, p, 5.0f, -100.0f, NULL);
		run (world, 0.05);
	}
	lrg_liquid_flow_get_totals (flow, &before, NULL);
	g_assert_cmpfloat (before.volume[0], <, 0.05);
	g_assert_cmpfloat (before.matter[0], >, 1.0);
	text = save (world);
	load (next, text);
	run (next, 0.5);
	flow = lrg_liquid_component_get_flow (liquid_of (next));
	lrg_liquid_flow_get_totals (flow, &t, NULL);
	g_assert_cmpfloat_with_epsilon (t.matter[0], before.matter[0], 1e-3);
	/* and back to where there was none, with a crate in it */
	load (next, clean);
	run (next, 0.5);
	lrg_liquid_flow_get_totals (flow, &t, NULL);
	g_assert_cmpfloat (t.matter[0], ==, 0.0);
	g_assert_cmpfloat_with_epsilon (t.volume[0], 12.0, 0.2);
	load (next, clean);
	run (next, 0.5);
	lrg_liquid_flow_get_passed_volume (flow, &in, &out, &spilled);
	g_assert_cmpfloat_with_epsilon (lrg_liquid_flow_get_volume (flow), in - out - spilled, 1e-3);
}

/* The text of the floors in a save, and one with that text changed. */
static guchar *
floors_of (const gchar  *text,
           gsize        *size,
           const gchar **at,
           const gchar **end)
{
	g_autofree gchar *packed = NULL;

	*at = strstr (text, "floors");
	g_assert_nonnull (*at);
	*at += strlen ("floors");
	*at += strcspn (*at, "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz");
	*end = *at + strspn (*at, "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/=");
	packed = g_strndup (*at, *end - *at);
	return g_base64_decode (packed, size);
}

/* Depths no level has, from a damaged file or a host that means harm. */
static void
test_impossible (void)
{
	const struct { gfloat cell; gfloat deep; gboolean taken; } all[] = {
		{ 0.25f, 9e4f, TRUE }, { 5000.0f, 1.0f, TRUE }, { 5000.0f, 9e4f, FALSE }, { 0.25f, 2e5f, FALSE },
		{ 0.25f, -1.0f, FALSE }, { 0.25f, NAN, FALSE }
	};
	g_autoptr(LrgWorld3D) world = pool_new (0.25f);
	g_autofree gchar     *text = NULL;
	guint                 i;

	run (world, 1.0);
	text = save (world);
	for (i = 0; i < G_N_ELEMENTS (all); i++)
	{
		const gchar      *at;
		const gchar      *end;
		gsize             size;
		g_autofree guchar *data = floors_of (text, &size, &at, &end);
		g_autofree gchar *packed = NULL;
		g_autofree gchar *bad = NULL;
		gdouble           volume;

		/* the cell in the head, and the depth in the first row behind it */
		memcpy (data + 12, &all[i].cell, sizeof (gfloat));
		memcpy (data + 48 + 12, &all[i].deep, sizeof (gfloat));
		packed = g_base64_encode (data, size);
		bad = g_strdup_printf ("%.*s%s%s", (gint) (at - text), text, packed, end);
		load (world, text);
		run (world, 0.1);
		load (world, bad);
		run (world, 1.0 / 60.0);
		volume = lrg_liquid_flow_get_volume (lrg_liquid_component_get_flow (liquid_of (world)));
		g_test_message ("cell %g m, %g m deep: %g m3", all[i].cell, all[i].deep, volume);
		/* no more than twice the box, which is open above, or all as it was */
		g_assert_cmpfloat (volume, <=, 216.0);
		if (!all[i].taken)
			g_assert_cmpfloat_with_epsilon (volume, 12.0, 0.2);
	}
}

/* A hose that somebody carries away takes its water along. */
static void
test_hose (void)
{
	g_autoptr(LrgWorld3D)               world = pool_new (0.25f);
	g_autoptr(LrgLiquidSourceComponent) hose = lrg_liquid_source_component_new (0.01f, 0.1f);
	g_autoptr(LrgEntity3D)              holder = lrg_entity3d_new ();
	const gfloat                        here[3] = { 0.0f, 0.5f, 0.0f };
	const gfloat                        away[3] = { 100.0f, 1.0f, 0.0f };
	LrgLiquidFlow                      *flow;
	gdouble                             before;

	lrg_entity3d_set_position (holder, here);
	lrg_entity3d_add_component (holder, LRG_COMPONENT (hose));
	lrg_world3d_add_entity (world, holder);
	run (world, 1.0);
	flow = lrg_liquid_component_get_flow (liquid_of (world));
	lrg_entity3d_set_position (holder, away);
	run (world, 1.0 / 60.0);
	before = lrg_liquid_flow_get_volume (flow);
	run (world, 5.0);
	g_assert_cmpfloat_with_epsilon (lrg_liquid_flow_get_volume (flow), before, 1e-3);
	lrg_entity3d_set_position (holder, here);
	run (world, 5.0);
	g_assert_cmpfloat_with_epsilon (lrg_liquid_flow_get_volume (flow), before + 0.05, 1e-3);
	/* what floats does not come out of a hose for water */
	g_object_set (hose, "liquid", "oil", NULL);
	run (world, 1.0);
	g_assert_cmpfloat_with_epsilon (lrg_liquid_flow_get_volume (flow), before + 0.05, 1e-3);
}

static void
test_damaged (void)
{
	g_autoptr(LrgWorld3D) world = pool_new (0.25f);
	g_autofree gchar     *text = NULL;
	g_autoptr(GRand)      rand = g_rand_new_with_seed (3);
	gchar                *at;
	gsize                 n;
	guint                 i;

	run (world, 1.0);
	text = save (world);
	at = strstr (text, "floors");
	g_assert_nonnull (at);
	at += 8;
	n = strlen (at);
	for (i = 0; i < 300; i++)
	{
		g_autofree gchar *bad = g_strdup (text);
		gchar            *q = bad + (at - text);
		gdouble           volume;
		guint             k;

		if (i % 3 == 0)
		{
			/* cut short, in the value alone */
			const gsize keep = (gsize) g_rand_int_range (rand, 4, (gint32) n - 8);

			memmove (q + keep, q + n - 2, 3);
		}
		else
		{
			static const gchar letters[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

			for (k = 0; k < (i % 3 == 1 ? 1u : 200u); k++)
				q[g_rand_int_range (rand, i % 2 == 0 ? 4 : 60, (gint32) n - 8)] = letters[g_rand_int_range (rand, 0, 64)];
		}
		{
			g_autoptr(LrgSaveContext) context = lrg_save_context_new_for_load (bad, NULL);

			if (context == NULL)
				continue;
			(void) lrg_saveable_load (LRG_SAVEABLE (liquid_of (world)), context, NULL);
		}
		run (world, 0.05);
		volume = lrg_liquid_flow_get_volume (lrg_liquid_component_get_flow (liquid_of (world)));
		if (!isfinite (volume) || volume < -0.1)
			g_error ("spoiled file %u: %g m3", i, volume);
	}
	load (world, text);
	run (world, 1.0);
	g_assert_cmpfloat_with_epsilon (lrg_liquid_flow_get_volume (lrg_liquid_component_get_flow (liquid_of (world))), 12.0, 0.2);
}

/* Taps that come and go, are turned and opened wider. */
static void
test_taps (void)
{
	g_autoptr(LrgWorld3D) world = pool_new (0.25f);
	LrgLiquidFlow        *flow;
	gdouble               before;
	guint                 i;

	run (world, 1.0);
	flow = lrg_liquid_component_get_flow (liquid_of (world));
	before = lrg_liquid_flow_get_volume (flow);
	for (i = 0; i < 400; i++)
	{
		g_autoptr(LrgLiquidSourceComponent) tap = lrg_liquid_source_component_new (0.06f, 0.2f);

		lrg_entity3d_add_component (find (world, "Bath"), LRG_COMPONENT (tap));
		run (world, 1.0 / 60.0);
		lrg_entity3d_remove_component (find (world, "Bath"), LRG_COMPONENT (tap));
		run (world, 1.0 / 60.0);
	}
	/* 400 taps of 0.06 m3/s, a sixtieth of a second each */
	g_assert_cmpfloat_with_epsilon (lrg_liquid_flow_get_volume (flow) - before, 0.4, 0.002);
	/* and their numbers are used again: this one is among the first */
	{
		const gfloat p[3] = { 0.0f, 0.5f, 0.0f };

		g_assert_cmpuint (lrg_liquid_flow_add_source (flow, p, 0.1f, 0.0f, NULL), <, 4);
	}
}

/* An hour of play in frames of 1 ms to half a second, with pauses, taps and
 * drains: the books close, nothing grows, and still water is still. */
static void
test_hour (void)
{
	g_autoptr(LrgWorld3D) world = pool_new (0.25f);
	g_autoptr(GRand)      rand = g_rand_new_with_seed (11);
	LrgLiquidFlow        *flow;
	LrgComponent         *tap = lrg_entity3d_get_component (find (world, "Bath"), LRG_TYPE_LIQUID_SOURCE_COMPONENT);
	gdouble               played = 0.0;
	gdouble               added;
	gdouble               left;
	gdouble               worst = 0.0;
	guint                 memory = 0;
	guint                 n = 0;

	run (world, 5.0);
	flow = lrg_liquid_component_get_flow (liquid_of (world));
	while (played < (g_test_slow () ? 3600.0 : 600.0))
	{
		const gfloat dt = (gfloat) (0.001 * pow (500.0, g_rand_double (rand)));
		gint64       t;

		if (n % 97 == 0)
			g_object_set (tap, "rate", (gfloat) g_rand_double_range (rand, -0.02, 0.02), NULL);
		if (n % 301 == 0)
			lrg_world3d_step (world, 0.0f);
		t = g_get_monotonic_time ();
		lrg_world3d_step (world, dt);
		worst = MAX (worst, (gdouble) (g_get_monotonic_time () - t) * 1e-3);
		played += dt;
		if (++n == 2000)
			memory = look_up ("VmRSS:");
	}
	g_object_set (tap, "rate", 0.0f, NULL);
	lrg_liquid_flow_get_passed_volume (flow, &added, &left, NULL);
	g_test_message ("%.0f s in %u frames: %.3f m3 came, %.3f went, %.3f there, worst frame %.1f ms", played, n, added, left,
	                lrg_liquid_flow_get_volume (flow), worst);
	g_assert_cmpfloat_with_epsilon (lrg_liquid_flow_get_volume (flow), added - left, 1e-6);
	if (g_getenv ("LRG_TEST_MEMCHECK") == NULL)
		g_assert_cmpuint (look_up ("VmRSS:"), <, memory + 8000u);
	/* without the tap the waves only get smaller */
	run (world, 60.0);
	{
		const gfloat    p[3] = { -1.5f, 0.5f, 0.1f };
		LrgLiquidSample s;

		g_assert_true (lrg_liquid_field_sample (LRG_LIQUID_FIELD (flow), p, &s));
		g_test_message ("a minute later %.4f m/s", hypot (s.velocity[0], s.velocity[2]));
		g_assert_cmpfloat (hypot (s.velocity[0], s.velocity[2]), <, 0.03);
	}
}

/* A box of 3D water: a jet pushes a crate along, a wall that goes lets the water
 * through, and what is switched off takes nothing from the flood. */
static void
test_particles (void)
{
	g_autoptr(LrgWorld3D)                  world = pool_new (0.25f);
	g_autoptr(LrgEntity3D)                 zone = lrg_entity3d_new ();
	g_autoptr(LrgEntity3D)                 hose = lrg_entity3d_new ();
	g_autoptr(LrgLiquidSourceComponent)    jet = lrg_liquid_source_component_new (1.0f, 0.05f);
	g_autoptr(LrgLiquidParticlesComponent) water = NULL;
	const gfloat                           at[3] = { -0.4f, 0.3f, 0.2f };
	const gfloat                           middle[3] = { 0.4f, 0.75f, 0.2f };
	gfloat                                 p[3];
	guint                                  i;

	/* no water in the pool: the crate lies on the floor */
	lrg_entity3d_set_active (find (world, "Bath"), FALSE);
	run (world, 2.0);
	g_assert_cmpfloat_with_epsilon (crate_height (world), 0.25, 0.03);
	water = g_object_new (LRG_TYPE_LIQUID_PARTICLES_COMPONENT, "size-x", 2.4f, "size-y", 1.5f, "size-z", 1.2f, "cell", 0.05f,
	                      "max-particles", 30000, NULL);
	lrg_entity3d_set_name (zone, "Zone");
	lrg_entity3d_set_position (zone, middle);
	lrg_entity3d_add_component (zone, LRG_COMPONENT (water));
	lrg_world3d_add_entity (world, zone);
	g_object_set (jet, "jet", TRUE, "velocity-x", 12.0f, NULL);
	lrg_entity3d_set_position (hose, at);
	lrg_entity3d_add_component (hose, LRG_COMPONENT (jet));
	lrg_world3d_add_entity (world, hose);
	run (world, 1.0);
	lrg_entity3d_get_world_position (find (world, "Crate"), p);
	/* 1130 N on 60 kg, less what it rubs */
	g_test_message ("the jet has pushed the crate from 0.5 to %.2f m", p[0]);
	g_assert_cmpfloat (p[0], >, 0.8f);
	g_assert_cmpfloat (p[1], <, 0.6f);

	/* what lands is in the flood, and nothing comes from a box that is off */
	lrg_entity3d_remove_component (hose, LRG_COMPONENT (jet));
	run (world, 2.0);
	{
		LrgLiquidFlow *flow = lrg_liquid_component_get_flow (liquid_of (world));
		const gfloat   high[3] = { 0.4f, 1.0f, 0.2f };
		gdouble        spilled;
		gdouble        before;

		g_assert_cmpfloat (lrg_liquid_flow_get_volume (flow), >, 0.05);
		g_assert_cmpuint (lrg_liquid_particles_get_count (lrg_liquid_particles_component_get_particles (water)), <, 200);
		lrg_component_set_enabled (LRG_COMPONENT (water), FALSE);
		lrg_liquid_flow_get_passed_volume (flow, NULL, NULL, &before);
		(void) lrg_liquid_flow_add_volume (flow, high, 0.3f, 0.2f, NULL);
		run (world, 1.0);
		lrg_liquid_flow_get_passed_volume (flow, NULL, NULL, &spilled);
		g_assert_cmpfloat (spilled, ==, before);
		lrg_component_set_enabled (LRG_COMPONENT (water), TRUE);
	}

	/* settings again and again, and the box taken out and put back */
	for (i = 0; i < 40; i++)
	{
		g_object_set (water, "cell", i % 2 ? 0.05f : 0.08f, "fill", 0.2f, NULL);
		run (world, 0.05);
		if (i % 5 == 0)
		{
			lrg_entity3d_remove_component (zone, LRG_COMPONENT (water));
			run (world, 0.05);
			lrg_entity3d_add_component (zone, LRG_COMPONENT (water));
		}
	}
	g_assert_nonnull (lrg_liquid_particles_component_get_particles (water));
}

/* A dam between tanks of particles goes. */
static void
test_dam (void)
{
	g_autoptr(LrgWorld3D)                  world = lrg_world3d_new ();
	g_autoptr(LrgEntity3D)                 zone = lrg_entity3d_new ();
	g_autoptr(LrgEntity3D)                 floors = lrg_entity3d_new ();
	g_autoptr(LrgLiquidComponent)          liquid = lrg_liquid_component_new (NULL, 4.0f, 2.0f, 2.0f);
	g_autoptr(LrgLiquidParticlesComponent) water = NULL;
	const gfloat                           middle[3] = { 0.0f, 0.75f, 0.0f };
	const gfloat                           lo[3] = { -0.9f, 0.5f, -0.4f };
	const gfloat                           hi[3] = { -0.4f, 1.1f, 0.4f };
	LrgLiquidParticles                    *p;
	const gfloat                          *q;
	guint                                  n;
	guint                                  i;
	gfloat                                 far;

	add_wall (world, "Floor", -2.0f, -0.5f, -1.0f, 2.0f, 0.0f, 1.0f);
	add_wall (world, "Dam", -0.25f, 0.0f, -1.0f, 0.0f, 1.5f, 1.0f);
	g_object_set (liquid, "cell", 0.25f, NULL);
	lrg_entity3d_set_position (floors, middle);
	lrg_entity3d_add_component (floors, LRG_COMPONENT (liquid));
	lrg_world3d_add_entity (world, floors);
	water = g_object_new (LRG_TYPE_LIQUID_PARTICLES_COMPONENT, "size-x", 2.0f, "size-y", 1.4f, "size-z", 1.0f, "cell", 0.05f,
	                      "max-particles", 30000, NULL);
	lrg_entity3d_set_position (zone, middle);
	lrg_entity3d_add_component (zone, LRG_COMPONENT (water));
	lrg_world3d_add_entity (world, zone);
	run (world, 0.1);
	for (i = 0; i < 2; i++)
	{
		const gfloat fast[3] = { 5.0f, 0.0f, 0.0f };
		guint        k;

		p = lrg_liquid_particles_component_get_particles (water);
		g_assert_cmpuint (lrg_liquid_particles_add_box (p, 0, lo, hi, fast), >, 1000);
		run (world, 0.15);
		q = lrg_liquid_particles_read (p, &n);
		for (k = 0, far = -9.0f; k < n; k += 8)
			far = MAX (far, q[k]);
		g_test_message ("%s the dam it comes to %.2f m", i == 0 ? "with" : "without", far);
		if (i == 0)
			g_assert_cmpfloat (far, <, -0.2f);
		else
			g_assert_cmpfloat (far, >, 0.1f);
		lrg_entity3d_set_active (find (world, "Dam"), FALSE);
		run (world, 1.5);
	}
}

/* A pot in the pool: what the heat boils away comes out as steam, to the gram,
 * and is in the air of the room; a hose gives bubbles; both may come and go. */
static void
test_boiling (void)
{
	g_autoptr(LrgWorld3D)                world = pool_new (0.25f);
	g_autoptr(LrgEntity3D)               fire = lrg_entity3d_new ();
	g_autoptr(LrgEntity3D)               air = lrg_entity3d_new ();
	g_autoptr(LrgLiquidBubblesComponent) pot = lrg_liquid_bubbles_component_new (0.0f, 20000.0f);
	g_autoptr(LrgAirFlowComponent)       flow = g_object_new (LRG_TYPE_AIR_FLOW_COMPONENT, "size-x", 6.0f, "size-y", 4.0f, "size-z", 6.0f, NULL);
	const gfloat                         low[3] = { -1.0f, 0.1f, 0.0f };
	const gfloat                         bottom[3] = { 0.0f, -0.5f, 0.0f };
	LrgAirGas                           *gas;
	gdouble                              boiled;
	gfloat                               temperature;
	guint                                n;
	guint                                i;
	LrgAirSample                         room;
	gdouble                              before;
	const gfloat                         above[3] = { -1.0f, 1.8f, 0.5f };

	/* a lid, so that what is over the pool is a room */
	add_wall (world, "Lid", -3.0f, 3.0f, -3.0f, 3.0f, 3.4f, 3.0f);
	add_wall (world, "A", -3.0f, 0.0f, -3.0f, -2.75f, 3.0f, 3.0f);
	add_wall (world, "B", 2.75f, 0.0f, -3.0f, 3.0f, 3.0f, 3.0f);
	add_wall (world, "C", -3.0f, 0.0f, -3.0f, 3.0f, 3.0f, -2.75f);
	add_wall (world, "D", -3.0f, 0.0f, 2.75f, 3.0f, 3.0f, 3.0f);
	lrg_entity3d_set_position (air, bottom);
	lrg_entity3d_add_component (air, LRG_COMPONENT (flow));
	lrg_world3d_add_entity (world, air);
	run (world, 1.0);
	g_assert_nonnull (lrg_air_flow_component_get_flow (flow));
	gas = lrg_air_flow_get_gas (lrg_air_flow_component_get_flow (flow));
	g_assert_true (lrg_air_flow_sample (lrg_air_flow_component_get_flow (flow), above, &room));
	g_assert_false (room.outside);
	before = room.content[LRG_AIR_WATER_VAPOUR];
	g_object_set (pot, "mass", 10.0f, "temperature", 373.15f, NULL);
	lrg_entity3d_set_position (fire, low);
	lrg_entity3d_add_component (fire, LRG_COMPONENT (pot));
	lrg_world3d_add_entity (world, fire);
	run (world, 10.0);
	/* the fire goes out, and the last bubbles come up */
	g_object_set (pot, "power", 0.0f, NULL);
	run (world, 10.0);
	boiled = 20000.0 * 10.0 / 2.257e6;
	(void) lrg_liquid_bubbles_get (lrg_liquid_bubbles_component_get_bubbles (pot), &n);
	g_assert_true (lrg_air_flow_sample (lrg_air_flow_component_get_flow (flow), above, &room));
	g_assert_true (lrg_air_gas_get_room (gas, room.room, &room));
	g_object_get (pot, "temperature", &temperature, NULL);
	g_test_message ("%.2f g of steam, true %.2f, %u bubbles left; the room has %.3f g/m3 more; %.2f K", 1000.0 * lrg_liquid_bubbles_component_get_steam (pot),
	                1000.0 * boiled, n / 4, 1000.0 * (room.content[LRG_AIR_WATER_VAPOUR] - before), temperature);
	g_assert_cmpuint (n, ==, 0);
	g_assert_cmpfloat_with_epsilon (lrg_liquid_bubbles_component_get_steam (pot), boiled, 0.01 * boiled);
	g_assert_cmpfloat (room.content[LRG_AIR_WATER_VAPOUR] - before, >, 0.2 * boiled / 90.0);
	g_assert_cmpfloat (room.content[LRG_AIR_WATER_VAPOUR] - before, <, 2.0 * boiled / 60.0);
	g_assert_cmpfloat_with_epsilon (temperature, 373.15f, 0.01f);

	/* a hose: a tenth of a litre a second */
	g_object_set (pot, "rate", 0.0001f, "diameter", 0.006f, NULL);
	run (world, 2.0);
	(void) lrg_liquid_bubbles_get (lrg_liquid_bubbles_component_get_bubbles (pot), &n);
	g_test_message ("%u bubbles of a hose", n / 4);
	g_assert_cmpuint (n, >, 100);
	for (i = 0; i < 60; i++)
	{
		if (i % 4 == 0)
			lrg_entity3d_remove_component (fire, LRG_COMPONENT (pot));
		else if (i % 4 == 1)
			lrg_entity3d_add_component (fire, LRG_COMPONENT (pot));
		else if (i % 4 == 2)
			lrg_component_set_enabled (LRG_COMPONENT (pot), FALSE);
		else
			lrg_component_set_enabled (LRG_COMPONENT (pot), TRUE);
		if (i == 30)
			lrg_entity3d_remove_component (find (world, "Flood"), LRG_COMPONENT (liquid_of (world)));
		run (world, 0.05);
	}
}

static void
note_thread (gpointer  data,
             GObject  *object)
{
	(void) object;
	*(GThread **) data = g_thread_self ();
}

/* A level read by a liquid that a thread still prepares, for it is large. */
static LrgWorld3D *
level_in_the_making (LrgLiquidComponent **out_liquid,
                     GObject            **out_wall)
{
	LrgWorld3D             *world = lrg_world3d_new ();
	g_autoptr(LrgEntity3D)  pond = lrg_entity3d_new ();
	LrgLiquidComponent     *liquid = lrg_liquid_component_new (NULL, 48.0f, 8.0f, 48.0f);

	add_wall (world, "Floor", -20.0f, -4.0f, -20.0f, 20.0f, -3.0f, 20.0f);
	lrg_entity3d_add_component (pond, LRG_COMPONENT (liquid));
	lrg_world3d_add_entity (world, pond);
	g_object_unref (liquid);
	*out_liquid = liquid;
	*out_wall = G_OBJECT (lrg_entity3d_get_component (find (world, "Floor"), LRG_TYPE_COLLIDER_COMPONENT3D));
	return world;
}

/* The components of a level hold models and more that only its own thread may
 * free, whoever still works on what was read from them. */
static void
test_whose_thread (void)
{
	LrgWorld3D         *world;
	LrgLiquidComponent *liquid;
	GObject            *wall;
	GThread            *by = NULL;
	guint               refs;

	world = level_in_the_making (&liquid, &wall);
	g_object_weak_ref (wall, note_thread, &by);
	lrg_world3d_step (world, 1.0f / 60.0f);
	g_object_unref (world);
	g_assert_true (by == g_thread_self ());

	/* begun again */
	world = level_in_the_making (&liquid, &wall);
	refs = g_atomic_int_get (&wall->ref_count);
	lrg_world3d_step (world, 1.0f / 60.0f);
	lrg_liquid_component_set_grid (liquid, NULL, 1);
	g_assert_cmpuint (g_atomic_int_get (&wall->ref_count), ==, refs);
	/* and one that is there */
	g_assert_true (lrg_liquid_component_prepare (liquid));
	g_assert_cmpuint (g_atomic_int_get (&wall->ref_count), >, refs);
	by = NULL;
	g_object_weak_ref (wall, note_thread, &by);
	g_object_unref (world);
	g_assert_true (by == g_thread_self ());
}

/* The grid of a liquid finds rooms only once, and they can be asked for after. */
static void
test_rooms_stay (void)
{
	g_autoptr(LrgWorld3D) world = pool_new (0.25f);
	LrgLiquidComponent   *liquid = liquid_of (world);
	LrgAirSnapshot       *snap;
	guint64               serial;
	guint                 rooms;
	guint                 openings;
	guint                 walls;

	g_assert_true (lrg_liquid_component_prepare (liquid));
	snap = lrg_liquid_flow_get_snapshot (lrg_liquid_component_get_flow (liquid));
	serial = lrg_air_snapshot_get_serial (snap);
	rooms = lrg_air_snapshot_get_n_rooms (snap);
	openings = lrg_air_snapshot_get_n_openings (snap);
	walls = lrg_air_snapshot_get_n_walls (snap);
	g_assert_cmpuint (rooms, >, 0);
	lrg_entity3d_set_position_xyz (find (world, "East"), 2.5f, 0.75f, 0.0f);
	lrg_world3d_step (world, 1.0f / 60.0f);
	snap = lrg_liquid_flow_get_snapshot (lrg_liquid_component_get_flow (liquid));
	g_assert_cmpuint (lrg_air_snapshot_get_serial (snap), >, serial);
	g_assert_cmpuint (lrg_air_snapshot_get_n_rooms (snap), ==, rooms);
	g_assert_nonnull (lrg_air_snapshot_get_room (snap, 0));
	g_assert_cmpuint (lrg_air_snapshot_get_n_openings (snap), ==, openings);
	g_assert_cmpuint (lrg_air_snapshot_get_n_walls (snap), ==, walls);
}

int
main (int   argc,
      char *argv[])
{
	g_autoptr(GError) error = NULL;

	g_test_init (&argc, &argv, NULL);
	g_assert_true (lrg_engine_startup (lrg_engine_get_default (), &error));
	g_test_add_func ("/liquid/life/reload", test_reload);
	g_test_add_func ("/liquid/life/drop-early", test_drop_early);
	g_test_add_func ("/liquid/life/background", test_background);
	g_test_add_func ("/liquid/life/whose-thread", test_whose_thread);
	g_test_add_func ("/liquid/life/rooms-stay", test_rooms_stay);
	g_test_add_func ("/liquid/life/inactive", test_inactive);
	g_test_add_func ("/liquid/life/other-level", test_other_level);
	g_test_add_func ("/liquid/life/order", test_order);
	g_test_add_func ("/liquid/life/save", test_save);
	g_test_add_func ("/liquid/life/save-cargo", test_save_cargo);
	g_test_add_func ("/liquid/life/save-kinds", test_save_kinds);
	g_test_add_func ("/liquid/life/save-dry", test_save_dry);
	g_test_add_func ("/liquid/life/impossible", test_impossible);
	g_test_add_func ("/liquid/life/hose", test_hose);
	g_test_add_func ("/liquid/life/damaged", test_damaged);
	g_test_add_func ("/liquid/life/taps", test_taps);
	g_test_add_func ("/liquid/life/hour", test_hour);
	g_test_add_func ("/liquid/life/particles", test_particles);
	g_test_add_func ("/liquid/life/dam", test_dam);
	g_test_add_func ("/liquid/life/boiling", test_boiling);
	return g_test_run ();
}
