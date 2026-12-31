/* test-gelatin.c - blocks of ballistic gelatine, alone and in a level
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include <math.h>
#include <string.h>
#include <libregnum.h>

static const gdouble before[3] = { 0.0, 0.0, 1.0 };
static const gdouble ahead[3] = { 0.0, 0.0, -1.0 };

static LrgLoad
make (const gchar *name,
      gdouble      speed)
{
	g_autoptr(GError)        error = NULL;
	g_autoptr(LrgProjectile) one = lrg_projectile_find (name, &error);
	LrgLoad                  load;

	g_assert_no_error (error);
	lrg_projectile_make_load (one, speed, &load);
	load.seed = 5;
	return load;
}

/* What is in the block is what the law of tissue says. */
static void
test_depth (void)
{
	g_autoptr(LrgGelatin) block = lrg_gelatin_new (0.15, 0.15, 0.6);
	LrgLoad               load = make ("45-jhp-230", 265.0), alone = load;
	LrgGelatinTrack       track;
	LrgGelatinSample      sample, last;
	gdouble               yaw = 0.02, deep = 0.0, energy = 0.0, width;
	guint                 i;

	lrg_gelatin_get_size (block, &width, NULL, NULL);
	g_assert_cmpfloat_with_epsilon (width, 0.15, 1e-12);
	g_assert_cmpint (lrg_gelatin_shoot (block, NULL, before, ahead, 2.0, &load, NULL), ==, 0);
	g_assert_true (lrg_gelatin_get_track (block, 0, &track));
	g_assert_false (lrg_gelatin_get_track (block, 1, &track));
	(void) lrg_gelatin_get_track (block, 0, &track);
	for (i = 0; i < 400u && alone.speed > 0.0; i++)
		deep += lrg_load_go_through_tissue (&alone, NULL, LRG_TISSUE_MUSCLE, 0.005, &yaw);
	g_assert_cmpfloat_with_epsilon (track.depth, deep, 1e-9);
	g_assert_false (track.through);
	g_assert_cmpfloat (load.speed, ==, 0.0);
	g_assert_cmpfloat_with_epsilon (track.from[2], 0.3, 1e-9);
	g_assert_cmpfloat (track.diameter, >, 1.4 * track.diameter_in);
	g_assert_cmpfloat (2.0 * track.widest, >, 0.05);
	g_assert_cmpfloat (2.0 * track.widest, <, 0.11);
	/* all of its energy is somewhere on the way, and time goes on along it */
	memset (&last, 0, sizeof last);
	for (i = 0; lrg_gelatin_get_sample (block, 0, i, &sample); i++)
	{
		g_assert_cmpfloat (sample.depth, >, last.depth);
		g_assert_cmpfloat (sample.time, >, last.time);
		energy += sample.energy * 2.0 * (sample.depth - last.depth - (i > 0 ? 0.0 : 0.0)) * (i == 0 ? 1.0 : 0.5);
		last = sample;
	}
	g_assert_cmpuint (i, ==, track.n_samples);
	g_assert_cmpfloat_with_epsilon (energy, 0.5 * 0.0149 * 265.0 * 265.0, 12.0);
}

/* The hollow opens, falls shut and is gone; the skin goes out by as much, and comes back. */
static void
test_hollow (void)
{
	g_autoptr(LrgGelatin) block = lrg_gelatin_new (0.15, 0.15, 0.4);
	LrgLoad               load = make ("5-56-fmj-55", 960.0);
	LrgGelatinTrack       track;
	gdouble               most = 0.0, out = 0.0, t, at_most = 0.0;
	guint                 i, near = 0;

	(void) lrg_gelatin_shoot (block, NULL, before, ahead, 1.0, &load, NULL);
	(void) lrg_gelatin_get_track (block, 0, &track);
	for (i = 0; i < track.n_samples; i++)
	{
		LrgGelatinSample sample;

		(void) lrg_gelatin_get_sample (block, 0, i, &sample);
		if (fabs (sample.depth - track.widest_at) < 1e-9)
			near = i;
	}
	g_assert_cmpfloat (lrg_gelatin_get_hollow (block, 0, near, 0.9), ==, 0.0);
	for (t = 1.0; t < 1.06; t += 1e-4)
	{
		const gdouble wide = lrg_gelatin_get_hollow (block, 0, near, t);
		gdouble       skin[3] = { 0.075, 0.0, 0.2 - track.widest_at };

		if (wide > most)
		{
			most = wide;
			at_most = t - 1.0;
		}
		lrg_gelatin_displace (block, t, skin);
		g_assert_cmpfloat (skin[0], >=, 0.075);
		out = MAX (out, skin[0] - 0.075);
	}
	g_test_message ("%.1f cm wide after %.1f ms, the skin goes out by %.1f cm", 200.0 * most, 1e3 * at_most, 100.0 * out);
	g_assert_cmpfloat_with_epsilon (most, track.widest, 0.02 * track.widest);
	g_assert_cmpfloat (at_most, >, 0.001);
	g_assert_cmpfloat (at_most, <, 0.008);
	/* a ring at 75 mm goes to the root of the sum of the squares */
	g_assert_cmpfloat_with_epsilon (out, sqrt (0.075 * 0.075 + most * most) - 0.075, 0.003);
	g_assert_true (lrg_gelatin_is_moving (block, 1.004));
	g_assert_false (lrg_gelatin_is_moving (block, 2.0));
	g_assert_cmpfloat (lrg_gelatin_get_hollow (block, 0, near, 2.0), ==, 0.0);
	lrg_gelatin_clear (block);
	g_assert_cmpuint (lrg_gelatin_get_n_tracks (block), ==, 0);
	g_assert_false (lrg_gelatin_is_moving (block, 1.004));
}

/* It breaks as it turns, its pieces weigh what it lost, and the bullet is seen on its way. */
static void
test_pieces (void)
{
	g_autoptr(LrgGelatin) block = lrg_gelatin_new (0.3, 0.3, 0.8);
	LrgLoad               load = make ("5-56-fmj-55", 960.0);
	const gdouble         mass = load.mass;
	LrgGelatinTrack       track;
	LrgGelatinSample      now;
	gdouble               sum = 0.0, was = -1.0, t;
	guint                 i;

	(void) lrg_gelatin_shoot (block, NULL, before, ahead, 0.0, &load, NULL);
	g_assert_cmpuint (lrg_gelatin_get_n_tracks (block), >, 4);
	for (i = 0; lrg_gelatin_get_track (block, i, &track); i++)
	{
		g_assert_cmpint (track.piece, ==, i > 0);
		sum += track.mass;
	}
	g_assert_cmpfloat_with_epsilon (sum, mass, 1e-9);
	g_assert_false (lrg_gelatin_get_bullet (block, 0, -0.1, &now));
	for (t = 0.0; t < 0.004; t += 2e-5)
	{
		g_assert_true (lrg_gelatin_get_bullet (block, 0, t, &now));
		g_assert_cmpfloat (now.depth, >=, was);
		was = now.depth;
	}
	(void) lrg_gelatin_get_track (block, 0, &track);
	g_assert_cmpfloat_with_epsilon (now.depth, track.depth, 1e-6);
}

/* Misses, thin blocks, and what is no bullet. */
static void
test_edges (void)
{
	g_autoptr(LrgGelatin) block = lrg_gelatin_new (0.15, 0.15, 0.1);
	const gdouble         beside[3] = { 0.2, 0.0, 1.0 };
	const gdouble         none[3] = { 0.0, 0.0, 0.0 };
	LrgLoad               load = make ("7-62-ap-166", 850.0);
	LrgGelatinTrack       track;

	g_assert_cmpint (lrg_gelatin_shoot (block, NULL, beside, ahead, 0.0, &load, NULL), ==, -1);
	g_assert_cmpint (lrg_gelatin_shoot (block, NULL, before, none, 0.0, &load, NULL), ==, -1);
	load.speed = NAN;
	g_assert_cmpint (lrg_gelatin_shoot (block, NULL, before, ahead, 0.0, &load, NULL), ==, -1);
	load.speed = 850.0;
	g_assert_cmpint (lrg_gelatin_shoot (block, NULL, before, ahead, 0.0, &load, NULL), ==, 0);
	(void) lrg_gelatin_get_track (block, 0, &track);
	g_assert_true (track.through);
	g_assert_cmpfloat_with_epsilon (track.depth, 0.1, 1e-9);
	g_assert_cmpfloat (load.speed, ==, track.speed_out);
	g_assert_cmpfloat (load.speed, >, 700.0);
}

static void
test_state (void)
{
	g_autoptr(LrgGelatin)     a = lrg_gelatin_new (0.15, 0.15, 0.4);
	g_autoptr(LrgGelatin)     b = lrg_gelatin_new (0.15, 0.15, 0.4);
	g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new ();
	g_autoptr(LrgStateBuffer) from = NULL;
	g_autoptr(GBytes)         bytes = NULL;
	g_autoptr(GError)         error = NULL;
	LrgLoad                   load = make ("5-56-fmj-55", 960.0);
	guint                     i, k;

	(void) lrg_gelatin_shoot (a, NULL, before, ahead, 0.0, &load, NULL);
	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (a), buffer);
	bytes = lrg_state_buffer_to_bytes (buffer);
	for (i = 0; i < g_bytes_get_size (bytes); i += 97u)
	{
		g_autoptr(GBytes)         part = g_bytes_new_from_bytes (bytes, 0, i);
		g_autoptr(LrgStateBuffer) cut = lrg_state_buffer_new_from_bytes (part);
		g_autoptr(GError)         told = NULL;

		g_assert_false (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (b), cut, &told));
		g_assert_nonnull (told);
	}
	g_assert_cmpuint (lrg_gelatin_get_n_tracks (b), ==, 0);
	from = lrg_state_buffer_new_from_bytes (bytes);
	g_assert_true (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (b), from, &error));
	g_assert_no_error (error);
	g_assert_cmpuint (lrg_gelatin_get_n_tracks (b), ==, lrg_gelatin_get_n_tracks (a));
	for (i = 0; i < lrg_gelatin_get_n_tracks (a); i++)
		for (k = 0;; k++)
		{
			LrgGelatinSample one, other;
			const gboolean   there = lrg_gelatin_get_sample (a, i, k, &one);

			g_assert_cmpint (there, ==, lrg_gelatin_get_sample (b, i, k, &other));
			if (!there)
				break;
			g_assert_cmpmem (&one, sizeof one, &other, sizeof other);
		}
}

static void
on_shot (LrgGelatinComponent *block,
         guint                track,
         guint               *count)
{
	(void) block;
	(void) track;
	(*count)++;
}

/* A gun and two blocks, one behind the other: what comes out of the first goes into the second,
 * in time and at once, and a save game has it. */
static void
test_level (void)
{
	guint way;

	for (way = 0; way < 3u; way++)
	{
		static const gchar *const materials[3] = { "projectiles: true, trajectory: true", "projectiles: true", "projectiles: true, ballistics: true" };
		g_autoptr(LrgLevelSerializer) serializer = lrg_level_serializer_new ();
		g_autoptr(GError)             error = NULL;
		g_autoptr(LrgLevel)           level = NULL;
		g_autoptr(LrgWorld3D)         world = lrg_world3d_new ();
		g_autoptr(LrgSaveContext)     context = NULL;
		g_autoptr(LrgGelatinComponent) other = lrg_gelatin_component_new ();
		LrgGelatinComponent          *blocks[2];
		LrgFirearmComponent          *gun;
		LrgGelatinTrack               track;
		LrgMeshRendererComponent     *look;
		guint                         i, n[2] = { 0, 0 }, tracks;
		g_autofree gchar             *yaml = g_strdup_printf (
			"type: level\n"
			"name: gelatine\n"
			"materials: {%s}\n"
			"nodes:\n"
			"  - name: One\n"
			"    transform: {location: [0, 1.5, -2]}\n"
			"    components:\n"
			"      - {type: gelatin3d, props: {size-z: 0.2}}\n"
			"      - {type: rigid-body3d, props: {body-kind: static}}\n"
			"      - {type: collider3d, props: {kind: box, half-extent-x: 0.075, half-extent-y: 0.075, half-extent-z: 0.1}}\n"
			"  - name: Two\n"
			"    transform: {location: [0, 1.5, -2.5]}\n"
			"    components:\n"
			"      - {type: gelatin3d, props: {size-z: 0.6}}\n"
			"      - {type: rigid-body3d, props: {body-kind: static}}\n"
			"      - {type: collider3d, props: {kind: box, half-extent-x: 0.075, half-extent-y: 0.075, half-extent-z: 0.3}}\n"
			"  - name: Gun\n"
			"    transform: {location: [0, 1.5, 0]}\n"
			"    components:\n"
			"      - {type: firearm3d, props: {firearm: pistol-1911, cartridge: 45-acp-fmj}}\n"
			"    children:\n"
			"      - name: Muzzle\n"
			"        components:\n"
			"          - {type: air-gun3d}\n", materials[way]);

		level = lrg_level_serializer_load_from_data (serializer, yaml, -1, &error);
		g_assert_no_error (error);
		(void) lrg_world3d_ensure_physics (world);
		g_assert_true (lrg_level_instantiate_3d (level, world, NULL, &error));
		g_assert_no_error (error);
		blocks[0] = LRG_GELATIN_COMPONENT (lrg_entity3d_get_component (lrg_world3d_find_by_name (world, "One"), LRG_TYPE_GELATIN_COMPONENT));
		blocks[1] = LRG_GELATIN_COMPONENT (lrg_entity3d_get_component (lrg_world3d_find_by_name (world, "Two"), LRG_TYPE_GELATIN_COMPONENT));
		gun = LRG_FIREARM_COMPONENT (lrg_entity3d_get_component (lrg_world3d_find_by_name (world, "Gun"), LRG_TYPE_FIREARM_COMPONENT));
		g_signal_connect (blocks[0], "shot", G_CALLBACK (on_shot), &n[0]);
		g_signal_connect (blocks[1], "shot", G_CALLBACK (on_shot), &n[1]);
		for (i = 0; i < 60u; i++)
		{
			lrg_firearm_component_set_trigger (gun, i > 5u && i < 15u);
			lrg_world3d_step (world, 1.0f / 60.0f);
		}
		g_assert_cmpuint (n[0], ==, 1);
		g_assert_cmpuint (n[1], ==, 1);
		g_assert_true (lrg_gelatin_get_track (lrg_gelatin_component_get_gelatin (blocks[0]), 0, &track));
		g_assert_true (track.through);
		{
			const gdouble left = track.speed_out;

			g_assert_true (lrg_gelatin_get_track (lrg_gelatin_component_get_gelatin (blocks[1]), 0, &track));
			g_assert_false (track.through);
			g_assert_cmpfloat_with_epsilon (track.speed_in, left, 3.0);
			g_test_message ("%s: %.0f m/s between them, and %.1f cm in all", materials[way], left, 100.0 * (0.2 + track.depth));
		}
		g_object_get (blocks[1], "tracks", &tracks, NULL);
		g_assert_cmpuint (tracks, ==, 1);
		/* the track and the bullet have shapes */
		look = LRG_MESH_RENDERER_COMPONENT (lrg_entity3d_get_component (lrg_world3d_find_by_name (world, "Tracks"), LRG_TYPE_MESH_RENDERER_COMPONENT));
		g_assert_nonnull (look);
		g_assert_nonnull (lrg_mesh_renderer_component_get_mesh_data (look));

		context = lrg_save_context_new_for_save ();
		lrg_save_context_begin_section (context, "block");
		g_assert_true (lrg_saveable_save (LRG_SAVEABLE (blocks[1]), context, &error));
		lrg_save_context_end_section (context);
		{
			g_autofree gchar *text = lrg_save_context_to_string (context, &error);

			g_assert_no_error (error);
			g_clear_object (&context);
			context = lrg_save_context_new_for_load (text, &error);
			g_assert_no_error (error);
			g_assert_true (lrg_save_context_enter_section (context, "block"));
			g_assert_true (lrg_saveable_load (LRG_SAVEABLE (other), context, &error));
			g_assert_no_error (error);
			g_object_get (other, "tracks", &tracks, NULL);
			g_assert_cmpuint (tracks, ==, 1);
		}
		lrg_gelatin_component_clear (blocks[1]);
		g_object_get (blocks[1], "tracks", &tracks, NULL);
		g_assert_cmpuint (tracks, ==, 0);
		{
			/* from code, at a place in the world */
			const gfloat from[3] = { 0.0f, 1.5f, 0.0f }, to[3] = { 0.0f, 0.0f, -1.0f }, off[3] = { 1.0f, 0.0f, 0.0f };
			LrgLoad      load = make ("9mm-jhp-124", 350.0);

			g_assert_cmpint (lrg_gelatin_component_strike (blocks[1], from, off, &load, NULL), ==, -1);
			g_assert_cmpint (lrg_gelatin_component_strike (blocks[1], from, to, &load, NULL), ==, 0);
			g_assert_cmpfloat (load.speed, ==, 0.0);
		}
	}
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	(void) lrg_engine_startup (lrg_engine_get_default (), NULL);
	g_test_add_func ("/gelatin/depth", test_depth);
	g_test_add_func ("/gelatin/hollow", test_hollow);
	g_test_add_func ("/gelatin/pieces", test_pieces);
	g_test_add_func ("/gelatin/edges", test_edges);
	g_test_add_func ("/gelatin/state", test_state);
	g_test_add_func ("/gelatin/level", test_level);
	return g_test_run ();
}
