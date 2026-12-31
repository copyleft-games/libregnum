/* test-flame-room.c - fires in rooms: they catch, grow, starve, flash over and break windows
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * All of it without a graphics card: that only shows it.
 */

#include <math.h>
#include <string.h>
#include <glib/gstdio.h>
#include <libregnum.h>
#include "lrg-physics-check.h"

#define DT (1.0f / 60.0f)

typedef struct
{
	LrgWorld3D          *world;
	LrgFlameComponent   *sofa, *chair, *table;
	LrgAirPaneComponent *pane;
	LrgAirFlow          *flow;
	guint                caught;
	guint                starved;
	guint                gone;
	gdouble              broke;       /* s, or 0 */
} Room;

static void
on_caught (LrgFlameComponent *flame,
           Room              *room)
{
	g_assert_cmpint (lrg_flame_component_get_phase (flame), ==, LRG_BURN_PHASE_BURNING);
	room->caught++;
}

static void
on_out (LrgFlameComponent *flame,
        gboolean           burnt,
        Room              *room)
{
	(void) flame;
	if (burnt)
		room->gone++;
	else
		room->starved++;
}

static void
on_broke (LrgAirPaneComponent *pane,
          gdouble              pressure,
          Room                *room)
{
	(void) pane;
	(void) pressure;
	room->broke = lrg_world3d_get_fixed_time (room->world);
}

static LrgFlameComponent *
flame_of (LrgWorld3D  *world,
          const gchar *name)
{
	LrgEntity3D *entity = lrg_world3d_find_by_name (world, name);

	g_assert_nonnull (entity);
	return LRG_FLAME_COMPONENT (lrg_entity3d_get_component (entity, LRG_TYPE_FLAME_COMPONENT));
}

/* A room of 4 x 2.5 x 4 m with a window of 1 x 1 m at x = 4 and, when @door, a door that is
 * open at x = 0; a sofa that burns, and an armchair and a table that do not yet. */
static void
make_room (Room        *room,
           gboolean     door,
           const gchar *flames,
           gdouble      glass)
{
	static const gdouble walls[][6] = {
		{ -0.2, -0.2, -0.2, 4.2, 0.0, 4.2 }, { -0.2, 2.5, -0.2, 4.2, 2.7, 4.2 }, { -0.2, 0.0, -0.2, 0.0, 2.5, 1.5 }, { -0.2, 0.0, 2.5, 0.0, 2.5, 4.2 }, { -0.2, 2.0, 1.5, 0.0, 2.5, 2.5 },
		{ 0.0, 0.0, -0.2, 4.2, 2.5, 0.0 }, { 0.0, 0.0, 4.0, 4.2, 2.5, 4.2 }, { 4.0, 0.0, 0.0, 4.2, 1.0, 4.0 },
		{ 4.0, 2.0, 0.0, 4.2, 2.5, 4.0 }, { 4.0, 1.0, 0.0, 4.2, 2.0, 1.5 }, { 4.0, 1.0, 2.5, 4.2, 2.0, 4.0 }, { -0.2, 0.0, 1.5, 0.0, 2.0, 2.5 }
	};
	GString             *s = g_string_new ("type: level\nname: room\ndefault_view: 3d\n");
	g_autofree gchar    *dir = g_dir_make_tmp ("fire-XXXXXX", NULL);
	g_autofree gchar    *path = g_build_filename (dir, "room.rlevel", NULL);
	g_autoptr(LrgLevel)  level = NULL;
	g_autoptr(GError)    error = NULL;
	guint                i;

	memset (room, 0, sizeof *room);
	room->world = lrg_world3d_new ();
	if (flames != NULL)
		g_string_append_printf (s, "materials: {flames: %s}\n", flames);
	g_string_append (s, "nodes:\n  - name: Air\n    transform: {location: [2, -1, 2]}\n    components:\n"
	                    "      - {type: air-flow3d, props: {size-x: 12, size-y: 6, size-z: 12, cell: 0.25, layers: true, wind-speed: 0}}\n");
	for (i = 0; i < G_N_ELEMENTS (walls) - (door ? 1u : 0u); i++)
	{
		const gdouble *w = walls[i];

		g_string_append_printf (s, "  - name: Wall %u\n    transform: {location: [%.3f, %.3f, %.3f]}\n"
		                           "    visual: {kind: primitive, primitive: cube, params: {size_x: %.3f, size_y: %.3f, size_z: %.3f}}\n"
		                           "    components:\n      - {type: air-surface3d, props: {material: concrete}}\n",
		                        i, 0.5 * (w[0] + w[3]), 0.5 * (w[1] + w[4]), 0.5 * (w[2] + w[5]), w[3] - w[0], w[4] - w[1], w[5] - w[2]);
	}
	g_string_append_printf (s, "  - name: Pane\n    transform: {location: [4.1, 1.5, 2]}\n"
	                           "    visual: {kind: primitive, primitive: cube, params: {size_x: 0.02, size_y: 1.0, size_z: 1.0}}\n"
	                           "    components:\n      - {type: air-surface3d, props: {material: glass}}\n"
	                           "      - {type: air-pane3d, props: {size-x: 0.02, size-y: 1.0, size-z: 1.0, thickness: 0.004, strength: %g, shards: 0}}\n", glass);
	g_string_append (s, "  - name: Sofa\n    transform: {location: [1.0, 0.4, 3.0]}\n    components:\n"
	                    "      - {type: flame3d, props: {material: polyurethane-foam, watts: 1500000, growth: 120, mass: 30, radius: 0.7, lit: true, cell: 0.2}}\n"
	                    "  - name: Chair\n    transform: {location: [3.2, 0.4, 3.2]}\n    components:\n"
	                    "      - {type: flame3d, props: {material: cotton, watts: 700000, growth: 100, mass: 12, radius: 0.4, lit: false, catches: true, cell: 0.2}}\n"
	                    "  - name: Table\n    transform: {location: [2.8, 0.6, 0.8]}\n    components:\n"
	                    "      - {type: flame3d, props: {material: oak, watts: 500000, growth: 200, mass: 25, radius: 0.5, lit: false, catches: true, cell: 0.2}}\n");
	g_assert_true (g_file_set_contents (path, s->str, -1, NULL));
	g_string_free (s, TRUE);
	lrg_engine_startup (lrg_engine_get_default (), NULL);
	lrg_registry_register_builtin (lrg_engine_get_registry (lrg_engine_get_default ()));
	level = lrg_level_load_world3d (path, room->world, &error);
	g_assert_no_error (error);
	g_remove (path);
	g_rmdir (dir);
	room->sofa = flame_of (room->world, "Sofa");
	room->chair = flame_of (room->world, "Chair");
	room->table = flame_of (room->world, "Table");
	room->pane = LRG_AIR_PANE_COMPONENT (lrg_entity3d_get_component (lrg_world3d_find_by_name (room->world, "Pane"), LRG_TYPE_AIR_PANE_COMPONENT));
	g_signal_connect (room->sofa, "went-out", G_CALLBACK (on_out), room);
	g_signal_connect (room->sofa, "caught", G_CALLBACK (on_caught), room);
	g_signal_connect (room->chair, "caught", G_CALLBACK (on_caught), room);
	g_signal_connect (room->table, "caught", G_CALLBACK (on_caught), room);
	g_signal_connect (room->pane, "broke", G_CALLBACK (on_broke), room);
}

static void
run (Room    *room,
     gdouble  seconds)
{
	guint i;

	for (i = 0; i < (guint) (seconds * 60.0 + 0.5); i++)
		lrg_world3d_step (room->world, DT);
	room->flow = lrg_air_flow_component_get_flow (lrg_air_flow_component_find (room->world));
}

/* The air in the middle of the room at @height */
static LrgAirSample
air_at (Room   *room,
        gfloat  height)
{
	const gfloat at[3] = { 2.0f, height, 2.0f };
	LrgAirSample out;

	g_assert_true (lrg_air_flow_sample (room->flow, at, &out));
	return out;
}

static void
say (Room *room)
{
	const LrgAirSample high = air_at (room, 2.3f), low = air_at (room, 0.4f);
	gdouble            flux, air, burnt, watts = lrg_flame_component_get_heat (room->sofa, &flux, &air, &burnt), on_chair, on_table;
	gdouble            chair = lrg_flame_component_get_heat (room->chair, &on_chair, NULL, NULL), table = lrg_flame_component_get_heat (room->table, &on_table, NULL, NULL);

	g_test_message ("%4.0f s: %4.0f C at the ceiling, %4.0f C low, oxygen %4.1f and %4.1f %%; sofa %d %4.0f kW air %.2f %4.1f kg; chair %d %4.0f kW under %4.1f kW/m2; table %d %4.0f kW under %4.1f",
	                lrg_world3d_get_fixed_time (room->world), (gdouble) high.temperature - 273.15, (gdouble) low.temperature - 273.15,
	                100.0 * lrg_air_sample_get_fraction (&high, LRG_AIR_OXYGEN), 100.0 * lrg_air_sample_get_fraction (&low, LRG_AIR_OXYGEN),
	                lrg_flame_component_get_phase (room->sofa), 1e-3 * watts, air, burnt, lrg_flame_component_get_phase (room->chair), 1e-3 * chair, 1e-3 * on_chair,
	                lrg_flame_component_get_phase (room->table), 1e-3 * table, 1e-3 * on_table);
}

/* With a door to feed it: smoke gathers under the ceiling, the window cracks, and when that shines
 * down with 20 kW/m2 all that can burn does. */
static void
test_flashover (void)
{
	Room    room;
	gdouble at_20 = 0.0, caught = 0.0, hot = 0.0;
	guint   i;

	make_room (&room, TRUE, "on", 45.0);
	for (i = 0; i < 15; i++)
	{
		gdouble flux;
		guint   k;

		for (k = 0; k < 20; k++)
		{
			run (&room, 0.5);
			(void) lrg_flame_component_get_heat (room.chair, &flux, NULL, NULL);
			if (at_20 == 0.0 && flux > 20e3)
			{
				at_20 = lrg_world3d_get_fixed_time (room.world);
				hot = (gdouble) air_at (&room, 2.3f).temperature - 273.15;
			}
		}
		say (&room);
		if (caught == 0.0 && room.caught > 0)
			caught = lrg_world3d_get_fixed_time (room.world);
		if (i == 5)
		{
			/* a minute: two layers, and somebody on the floor could still get out */
			g_assert_cmpfloat (air_at (&room, 2.3f).temperature, >, 450.0f);
			g_assert_cmpfloat (air_at (&room, 0.4f).temperature, <, 340.0f);
			g_assert_cmpuint (room.caught, ==, 0);
		}
	}
	g_test_message ("20 kW/m2 at %.0f s, the first caught by %.0f, window at %.0f", at_20, caught, room.broke);
	physics_check ("fire", "under the ceiling when 20 kW/m2 reach the furniture", "500 to 700 C in tests of rooms (Drysdale, quoted)", "C", 600.0, hot, 100.0);
	g_assert_cmpfloat (at_20, >, 60.0);
	g_assert_cmpfloat (at_20, <, 130.0);
	g_assert_cmpfloat (caught, >, 0.0);
	g_assert_cmpfloat (caught - at_20, <, 30.0);
	g_assert_cmpfloat (room.broke, >, 50.0);
	g_assert_cmpfloat (room.broke, <, 130.0);
	/* a room that has flashed over is 600 to 1200 C hot */
	g_assert_cmpfloat (air_at (&room, 2.3f).temperature, >, 873.0f);
	g_assert_cmpfloat (air_at (&room, 2.3f).temperature, <, 1500.0f);
	g_object_unref (room.world);
}

/* Shut in it starves, glows and gives off gas.  The door that is opened then lets in air. */
static void
test_starved (void)
{
	Room         room;
	LrgAirSample air;
	gdouble      before, hottest = 0.0;
	gboolean     again = FALSE;
	guint        i;

	make_room (&room, FALSE, "on", 10000.0);
	run (&room, 170.0);
	say (&room);
	g_assert_cmpuint (room.starved, >, 0);
	g_assert_cmpfloat (room.broke, ==, 0.0);
	air = air_at (&room, 1.2f);
	g_assert_cmpint (lrg_flame_component_get_phase (room.sofa), ==, LRG_BURN_PHASE_STARVED);
	g_assert_cmpfloat (lrg_air_sample_get_fraction (&air, LRG_AIR_OXYGEN), <, 0.15);
	/* what could not burn is in the air of the room */
	g_assert_cmpfloat (air.content[LRG_AIR_CARBON_MONOXIDE] / air.density, >, 0.01f);
	before = (gdouble) air_at (&room, 2.3f).temperature;
	lrg_world3d_remove_entity (room.world, lrg_world3d_find_by_name (room.world, "Wall 11"));
	for (i = 0; i < 60; i++)
	{
		run (&room, 1.0);
		if (i % 5u == 0)
			say (&room);
		hottest = MAX (hottest, (gdouble) air_at (&room, 1.2f).temperature);
		again = again || lrg_flame_component_get_phase (room.sofa) == LRG_BURN_PHASE_BURNING;
	}
	g_test_message ("%.0f K before the door was opened, up to %.0f after", before, hottest);
	g_assert_true (again);
	g_assert_cmpfloat (hottest, >, before + 200.0);
	g_object_unref (room.world);
}

/* A room full of hot gas that finds no air, and something that glows in it: the door lets air in
 * below, and where both meet it goes off. */
static void
test_backdraft (void)
{
	Room          room;
	LrgAirLayers *layers;
	guint         i, number;
	gdouble       hottest = 0.0, fastest = 0.0, was;
	LrgAirSample  air;

	make_room (&room, FALSE, "on", 10000.0);
	run (&room, 170.0);
	g_assert_cmpint (lrg_flame_component_get_phase (room.sofa), ==, LRG_BURN_PHASE_STARVED);
	layers = lrg_air_flow_get_layers (room.flow);
	number = air_at (&room, 1.2f).room;
	/* what a smouldering bed gives off in an hour */
	for (i = 0; i < lrg_air_layers_get_n_layers (layers, number); i++)
	{
		gdouble low, high;

		g_assert_true (lrg_air_layers_get_layer (layers, number, i, NULL, &low, &high, NULL));
		(void) lrg_air_layers_release (layers, number, 0.5 * (low + high), LRG_AIR_CARBON_MONOXIDE, 1.0, 700.0);
		(void) lrg_air_layers_release (layers, number, 0.5 * (low + high), LRG_AIR_METHANE, 0.5, 700.0);
	}
	lrg_world3d_remove_entity (room.world, lrg_world3d_find_by_name (room.world, "Wall 11"));
	run (&room, 1.0);
	was = (gdouble) air_at (&room, 1.2f).temperature;
	for (i = 0; i < 40 * 4; i++)
	{
		run (&room, 0.25);
		air = air_at (&room, 1.2f);
		if (i % 8u == 0)
			say (&room);
		hottest = MAX (hottest, (gdouble) air.temperature);
		fastest = MAX (fastest, ((gdouble) air.temperature - was) / 0.25);
		was = (gdouble) air.temperature;
	}
	g_test_message ("up to %.0f K, by %.0f K/s", hottest, fastest);
	g_assert_cmpfloat (hottest, >, 1100.0);
	g_assert_cmpfloat (fastest, >, 300.0);
	g_object_unref (room.world);
}

/* Without the switch the glass does not mind, as before 0.54. */
static void
test_off (void)
{
	Room room;

	make_room (&room, TRUE, "off", 45.0);
	run (&room, 110.0);
	g_assert_cmpfloat (room.broke, ==, 0.0);
	g_object_unref (room.world);
}

/* A room that is saved and loaded burns on as the one that was not. */
static void
test_save (void)
{
	Room                      a, b;
	LrgFlameComponent        *of[2][3];
	guint                     i, k;

	make_room (&a, TRUE, "on", 45.0);
	make_room (&b, TRUE, "on", 45.0);
	of[0][0] = a.sofa; of[0][1] = a.chair; of[0][2] = a.table;
	of[1][0] = b.sofa; of[1][1] = b.chair; of[1][2] = b.table;
	run (&a, 100.0);
	run (&b, 40.0);
	for (k = 0; k < 3; k++)
	{
		g_autoptr(LrgStateBuffer) out = lrg_state_buffer_new (), again = lrg_state_buffer_new ();
		g_autoptr(LrgStateBuffer) in = NULL, bad = NULL;
		g_autoptr(GBytes)         bytes = NULL, bytes_again = NULL, broken = NULL;
		g_autoptr(GError)         error = NULL;
		gdouble                   watts[2], flux[2], burnt[2];

		lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (of[0][k]), out);
		bytes = lrg_state_buffer_to_bytes (out);
		in = lrg_state_buffer_new_from_bytes (bytes);
		g_assert_true (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (of[1][k]), in, &error));
		g_assert_no_error (error);
		lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (of[1][k]), again);
		bytes_again = lrg_state_buffer_to_bytes (again);
		g_assert_true (g_bytes_equal (bytes, bytes_again));
		for (i = 0; i < 2; i++)
			watts[i] = lrg_flame_component_get_heat (of[i][k], &flux[i], NULL, &burnt[i]);
		g_assert_cmpfloat (watts[0], ==, watts[1]);
		g_assert_cmpfloat (flux[0], ==, flux[1]);
		g_assert_cmpfloat (burnt[0], ==, burnt[1]);
		g_assert_cmpint (lrg_flame_component_get_phase (of[0][k]), ==, lrg_flame_component_get_phase (of[1][k]));

		/* what is cut short is refused and changes nothing */
		broken = g_bytes_new_from_bytes (bytes, 0, g_bytes_get_size (bytes) - 5u);
		bad = lrg_state_buffer_new_from_bytes (broken);
		g_assert_false (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (of[1][k]), bad, &error));
		g_assert_nonnull (error);
		g_assert_cmpfloat (lrg_flame_component_get_heat (of[1][k], NULL, NULL, NULL), ==, watts[0]);
	}
	g_object_unref (a.world);
	g_object_unref (b.world);
}

/* Two runs are the same to the bit. */
static void
test_same (void)
{
	gdouble watts[2][3];
	guint   i;

	for (i = 0; i < 2; i++)
	{
		Room room;

		make_room (&room, TRUE, "on", 45.0);
		run (&room, 100.0);
		watts[i][0] = lrg_flame_component_get_heat (room.sofa, &watts[i][1], NULL, &watts[i][2]);
		g_object_unref (room.world);
	}
	g_assert_cmpmem (watts[0], sizeof watts[0], watts[1], sizeof watts[1]);
}

/* A thing by itself, by the laws alone */
static void
test_burn (void)
{
	LrgBurnSpec  spec;
	LrgBurnState state;
	gdouble      seconds = 0.0, joules = 0.0;
	guint        i;

	g_assert_true (lrg_burn_spec_init (&spec, lrg_substance_library_get (lrg_substance_library_get_default (), "acrylic", NULL), 1e5, 0.0));
	/* within a quarter of what Tewarson measured for acrylic and polyethylene */
	physics_check ("fire", "how slowly acrylic catches fire (TRP)", "Tewarson, SFPE Handbook (quoted)", "kW s^1/2/m2", 274.0, 1e-3 * spec.response, 70.0);
	g_assert_true (isinf (lrg_burn_spec_get_ignition_time (&spec, 5e3)));
	/* cone calorimeter, 50 kW/m2: some 30 to 40 s (quoted) */
	g_assert_cmpfloat (lrg_burn_spec_get_ignition_time (&spec, 50e3), >, 20.0);
	g_assert_cmpfloat (lrg_burn_spec_get_ignition_time (&spec, 50e3), <, 50.0);
	g_assert_true (lrg_burn_spec_init (&spec, lrg_substance_library_get (lrg_substance_library_get_default (), "polyethylene", NULL), 1e5, 0.0));
	physics_check ("fire", "how slowly polyethylene catches fire (TRP)", "Tewarson, SFPE Handbook (quoted)", "kW s^1/2/m2", 454.0, 1e-3 * spec.response, 115.0);
	g_assert_false (lrg_burn_spec_init (&spec, lrg_substance_library_get (lrg_substance_library_get_default (), "granite", NULL), 1e5, 0.0));

	/* steps reach what the formula says */
	g_assert_true (lrg_burn_spec_init (&spec, lrg_substance_library_get (lrg_substance_library_get_default (), "pine", NULL), 1e5, 0.0));
	physics_check ("fire", "how slowly pine catches fire (TRP)", "Tewarson, SFPE Handbook, for fir (quoted)", "kW s^1/2/m2", 138.0, 1e-3 * spec.response, 35.0);
	g_assert_true (lrg_burn_spec_init (&spec, NULL, 1e5, 0.0));
	lrg_burn_state_init (&state, FALSE);
	g_assert_cmpfloat (lrg_burn_want (&state, &spec, 30e3), ==, 0.0);
	while (!lrg_burn_step (&state, &spec, 30e3, 1.0, 0.01))
		seconds += 0.01;
	g_assert_cmpint (state.phase, ==, LRG_BURN_PHASE_BURNING);
	g_assert_cmpfloat_with_epsilon (seconds, lrg_burn_spec_get_ignition_time (&spec, 30e3), 0.05);

	/* all of its mass gives its heat, and then it is out for good */
	spec.mass = 2.0;
	spec.growth = 60.0;
	for (i = 0; i < 200000u && state.phase != LRG_BURN_PHASE_OUT; i++)
	{
		joules += lrg_burn_want (&state, &spec, 0.0) * 0.05;
		(void) lrg_burn_step (&state, &spec, 0.0, 1.0, 0.05);
	}
	g_assert_cmpint (state.phase, ==, LRG_BURN_PHASE_OUT);
	g_assert_cmpfloat_with_epsilon (joules, 2.0 * spec.heat, 0.02 * 2.0 * spec.heat);
	g_assert_false (lrg_burn_light (&state));

	/* nonsense changes nothing bad */
	lrg_burn_state_init (&state, TRUE);
	(void) lrg_burn_step (&state, &spec, NAN, NAN, 0.1);
	(void) lrg_burn_step (&state, &spec, -5.0, 7.0, NAN);
	g_assert_true (isfinite (state.burnt) && isfinite (state.grown));

	/* a third of 100 kW from 2 m away */
	g_assert_cmpfloat_with_epsilon (lrg_burn_get_flux (1e5, 2.0), 656.5, 1.0);
	g_assert_cmpfloat (lrg_burn_get_flux (1e7, 0.1), ==, 60e3);
	/* 600 C, 1 m deep, black with soot: the 20 kW/m2 of a flashover and somewhat more */
	g_assert_cmpfloat (lrg_burn_get_layer_flux (873.0, 1.0, 1e-3), >, 20e3);
	g_assert_cmpfloat (lrg_burn_get_layer_flux (873.0, 1.0, 1e-3), <, 33e3);
	g_assert_cmpfloat (lrg_burn_get_layer_share (0.0, 1.0), ==, 1.0);
	g_assert_cmpfloat (lrg_burn_get_layer_share (1.0, 1e-3), <, 0.3);
}

/* Somebody lights it, somebody puts it out. */
static void
test_light (void)
{
	Room room;

	make_room (&room, TRUE, "on", 45.0);
	lrg_flame_component_put_out (room.sofa);
	run (&room, 5.0);
	g_assert_cmpint (lrg_flame_component_get_phase (room.sofa), ==, LRG_BURN_PHASE_COLD);
	g_assert_cmpfloat (lrg_flame_component_get_heat (room.sofa, NULL, NULL, NULL), ==, 0.0);
	g_assert_true (lrg_flame_component_light (room.table));
	run (&room, 30.0);
	g_assert_cmpfloat (lrg_flame_component_get_heat (room.table, NULL, NULL, NULL), >, 5e3);
	g_object_unref (room.world);
}

static LrgWorld3D *
load (const gchar *nodes)
{
	g_autofree gchar   *dir = g_dir_make_tmp ("fire-XXXXXX", NULL);
	g_autofree gchar   *path = g_build_filename (dir, "field.rlevel", NULL);
	g_autofree gchar   *text = g_strconcat ("type: level\nname: field\ndefault_view: 3d\nmaterials: {flames: on}\nnodes:\n", nodes, NULL);
	g_autoptr(LrgLevel) level = NULL;
	g_autoptr(GError)   error = NULL;
	LrgWorld3D         *world = lrg_world3d_new ();

	lrg_engine_startup (lrg_engine_get_default (), NULL);
	lrg_registry_register_builtin (lrg_engine_get_registry (lrg_engine_get_default ()));
	g_assert_true (g_file_set_contents (path, text, -1, NULL));
	level = lrg_level_load_world3d (path, world, &error);
	g_assert_no_error (error);
	g_remove (path);
	g_rmdir (dir);
	return world;
}

/* What the wind carries lights what lies downwind, too far for the heat of the fire itself. */
static void
test_brands (void)
{
	LrgWorld3D        *world = load ("  - name: Air\n    transform: {location: [0, -0.5, 0]}\n    components:\n"
	                                 "      - {type: air-flow3d, props: {size-x: 24, size-y: 10, size-z: 12, cell: 0.5, wind-speed: 5, wind-heading: 0, turbulence: 0}}\n"
	                                 "  - name: Pyre\n    transform: {location: [-4, 0.3, 0]}\n    components:\n"
	                                 "      - {type: flame3d, props: {material: pine, watts: 400000, radius: 0.5, cell: 0.2}}\n"
	                                 "  - name: Hay\n    transform: {location: [1, 0.3, 0]}\n    components:\n"
	                                 "      - {type: flame3d, props: {material: straw, watts: 200000, growth: 30, radius: 1.0, lit: false, catches: true, cell: 0.2}}\n"
	                                 "  - name: Behind\n    transform: {location: [-9, 0.3, 0]}\n    components:\n"
	                                 "      - {type: flame3d, props: {material: straw, watts: 200000, growth: 30, radius: 1.0, lit: false, catches: true, cell: 0.2}}\n");
	LrgFlameComponent *hay = flame_of (world, "Hay"), *behind = flame_of (world, "Behind");
	gdouble            flux;
	guint              i;

	for (i = 0; i < 60u * 180u && lrg_flame_component_get_phase (hay) == LRG_BURN_PHASE_COLD; i++)
	{
		lrg_world3d_step (world, DT);
		(void) lrg_flame_component_get_heat (hay, &flux, NULL, NULL);
		g_assert_cmpfloat (flux, <, 5e3);
	}
	g_test_message ("the hay burns after %.0f s", (gdouble) i / 60.0);
	g_assert_cmpint (lrg_flame_component_get_phase (hay), ==, LRG_BURN_PHASE_BURNING);
	g_assert_cmpint (lrg_flame_component_get_phase (behind), ==, LRG_BURN_PHASE_COLD);
	g_object_unref (world);
}

/* Pockets without oxygen: none of it is lost but by thinning, wind takes them away. */
static void
test_open_air (void)
{
	g_autoptr(LrgOpenAir)     air = lrg_open_air_new ();
	g_autoptr(LrgOpenAir)     other = lrg_open_air_new ();
	g_autoptr(LrgStateBuffer) out = lrg_state_buffer_new (), again = lrg_state_buffer_new ();
	g_autoptr(LrgStateBuffer) in = NULL, bad = NULL;
	g_autoptr(GBytes)         bytes = NULL, bytes_again = NULL, broken = NULL;
	g_autoptr(GError)         error = NULL;
	g_autoptr(GRand)          rand = g_rand_new_with_seed (7);
	const gfloat              at[3] = { 0.0f, 1.0f, 0.0f }, still[3] = { 0.0f, 0.0f, 0.0f }, wind[3] = { 4.0f, 0.0f, 0.0f };
	const gfloat              downwind[3] = { 3.0f, 1.0f, 0.0f };
	gdouble                   least = 1.0, all = 0.0;
	guint                     i;

	g_assert_cmpfloat (lrg_open_air_get_share (air, at), ==, 1.0);
	/* a kg of TNT: a ball of a metre and more is without air */
	lrg_open_air_take (air, at, 0.1, 3.0, 0.0);
	g_assert_cmpuint (lrg_open_air_get_count (air), ==, 1);
	g_assert_cmpfloat (lrg_open_air_get_share (air, at), <, 0.05);
	g_assert_cmpfloat_with_epsilon (lrg_open_air_get_missing (air), 3.0, 1e-9);
	for (i = 0; i < 60; i++)
		lrg_open_air_step (air, still, 1.0 / 60.0);
	g_assert_cmpfloat_with_epsilon (lrg_open_air_get_missing (air), 3.0, 1e-9);
	/* the wind brings new air within two seconds or so, and somebody downwind notices */
	for (i = 0; i < 180; i++)
	{
		lrg_open_air_step (air, wind, 1.0 / 60.0);
		least = MIN (least, lrg_open_air_get_share (air, downwind));
	}
	g_assert_cmpfloat (lrg_open_air_get_share (air, at), >, 0.98);
	g_assert_cmpfloat (least, <, 0.9);
	for (i = 0; i < 60 * 120; i++)
		lrg_open_air_step (air, wind, 1.0 / 60.0);
	g_assert_cmpuint (lrg_open_air_get_count (air), ==, 0);

	/* many of them are joined and not lost */
	for (i = 0; i < 1000; i++)
	{
		const gfloat p[3] = { (gfloat) g_rand_double_range (rand, -50, 50), (gfloat) g_rand_double_range (rand, 0, 20), (gfloat) g_rand_double_range (rand, -50, 50) };
		const gdouble volume = g_rand_double_range (rand, 0.01, 5.0);

		lrg_open_air_take (air, p, g_rand_double_range (rand, 0.0, 2.0), volume, g_rand_double_range (rand, 0.0, 5.0));
		all += volume;
		g_assert_cmpuint (lrg_open_air_get_count (air), <=, LRG_OPEN_AIR_MOST);
		g_assert_cmpfloat (lrg_open_air_get_share (air, p), >=, 0.0);
	}
	g_assert_cmpfloat_with_epsilon (lrg_open_air_get_missing (air), all, 1e-6 * all);
	lrg_open_air_take (air, at, NAN, NAN, NAN);
	lrg_open_air_take (air, at, 1.0, -3.0, 0.0);
	g_assert_cmpfloat_with_epsilon (lrg_open_air_get_missing (air), all, 1e-6 * all);

	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (air), out);
	bytes = lrg_state_buffer_to_bytes (out);
	in = lrg_state_buffer_new_from_bytes (bytes);
	g_assert_true (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (other), in, &error));
	g_assert_no_error (error);
	for (i = 0; i < 30; i++)
	{
		lrg_open_air_step (air, wind, 1.0 / 60.0);
		lrg_open_air_step (other, wind, 1.0 / 60.0);
	}
	g_assert_cmpfloat (lrg_open_air_get_share (air, at), ==, lrg_open_air_get_share (other, at));
	g_assert_cmpfloat (lrg_open_air_get_missing (air), ==, lrg_open_air_get_missing (other));
	broken = g_bytes_new_from_bytes (bytes, 0, g_bytes_get_size (bytes) / 2u);
	bad = lrg_state_buffer_new_from_bytes (broken);
	g_assert_false (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (other), bad, &error));
	g_assert_cmpfloat (lrg_open_air_get_missing (air), ==, lrg_open_air_get_missing (other));
}

/* In a level: a fire dies in a pocket without air and lives on when that has gone; without the
 * switch it does not mind. */
static void
test_outdoors (void)
{
	guint k;

	for (k = 0; k < 2; k++)
	{
		const gfloat       at[3] = { 0.0f, 0.3f, 0.0f };
		g_autofree gchar  *nodes = g_strdup_printf ("  - name: Fire\n    transform: {location: [0, 0.3, 0]}\n    components:\n%s"
		                                            "      - {type: flame3d, props: {material: pine, watts: 60000, radius: 0.2, cell: 0.2}}\n",
		                                            k == 0 ? "      - {type: material-parts3d, props: {parts: \"air-outdoors: on\"}}\n" : "");
		LrgWorld3D        *world = load (nodes);
		LrgFlameComponent *fire = flame_of (world, "Fire");
		gdouble            before, after;
		guint              i;

		for (i = 0; i < 60; i++)
			lrg_world3d_step (world, DT);
		before = lrg_flame_component_get_heat (fire, NULL, NULL, NULL);
		g_assert_cmpfloat (before, >, 59e3);
		lrg_open_air_take (lrg_open_air_of (world), at, 1.0, 5.0, 0.0);
		lrg_world3d_step (world, DT);
		after = lrg_flame_component_get_heat (fire, NULL, NULL, NULL);
		if (k == 0)
			g_assert_cmpfloat (after, <, 1e3);
		else
			g_assert_cmpfloat (after, ==, before);
		g_object_unref (world);
	}
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/flame-room/burn", test_burn);
	g_test_add_func ("/flame-room/light", test_light);
	g_test_add_func ("/flame-room/flashover", test_flashover);
	g_test_add_func ("/flame-room/starved", test_starved);
	g_test_add_func ("/flame-room/backdraft", test_backdraft);
	g_test_add_func ("/flame-room/off", test_off);
	g_test_add_func ("/flame-room/save", test_save);
	g_test_add_func ("/flame-room/same", test_same);
	g_test_add_func ("/flame-room/brands", test_brands);
	g_test_add_func ("/flame-room/open-air", test_open_air);
	g_test_add_func ("/flame-room/outdoors", test_outdoors);
	return g_test_run ();
}
