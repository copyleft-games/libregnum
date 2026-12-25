/* test-air-pane.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Windows that break when the air presses too hard, and people it moves.
 */

#include <glib.h>
#include <glib/gstdio.h>
#include <math.h>
#include <string.h>
#include <libregnum.h>
#include "lrg-physics-check.h"

static void
near (const gchar *what,
      gdouble      got,
      gdouble      want,
      gdouble      share)
{
	g_test_message ("%s: %.4g, expected %.4g (%+.1f %%)", what, got, want, 100.0 * (got / want - 1.0));
	g_assert_cmpfloat (fabs (got - want), <=, share * fabs (want));
}

/* Timoshenko and Woinowsky-Krieger, Theory of Plates and Shells, table 8:
 * moments in the middle over q b^2 for a Poisson's ratio of 0.3, 0.0479 for a
 * square and 0.1017 and 0.0464 for 2 : 1, turned into those for 0.22 of glass:
 * 0.04495 and 0.1003.  A long strip has 1 / 8. */
static void
test_strength (void)
{
	physics_check ("glass", "Pressure that breaks a pane of 1 x 1 m, 4 mm, 45 MPa", "Timoshenko, plate", "Pa",
	               45e6 * 1.6e-5 / (6.0 * 0.04495),
	               lrg_air_pane_get_strength (1.0, 1.0, 0.004, 45e6), 0.005 * fabs (45e6 * 1.6e-5 / (6.0 * 0.04495)));
	physics_check ("glass", "The same, 1 x 2 m", "Timoshenko, plate", "Pa",
	               45e6 * 1.6e-5 / (6.0 * 0.1003),
	               lrg_air_pane_get_strength (1.0, 2.0, 0.004, 45e6), 0.005 * fabs (45e6 * 1.6e-5 / (6.0 * 0.1003)));
	near ("2 x 1 m, 8 mm", lrg_air_pane_get_strength (2.0, 1.0, 0.008, 45e6), 4.0 * 45e6 * 1.6e-5 / (6.0 * 0.1003), 0.005);
	near ("a strip", lrg_air_pane_get_strength (10.0, 0.5, 0.004, 45e6), 45e6 * 1.6e-5 / (0.75 * 0.25), 0.005);
}

/* A closed room of 4 x 2.5 x 4 m with a window of 1 x 1 m at x = 4. */
static LrgWorld3D *
make_room (LrgAirPaneComponent **out_pane,
           gboolean              wall_instead)
{
	static const gdouble walls[][6] = {
		{ -0.2, -0.2, -0.2, 4.2, 0.0, 4.2 }, { -0.2, 2.5, -0.2, 4.2, 2.7, 4.2 }, { -0.2, 0.0, -0.2, 0.0, 2.5, 4.2 },
		{ 0.0, 0.0, -0.2, 4.2, 2.5, 0.0 }, { 0.0, 0.0, 4.0, 4.2, 2.5, 4.2 }, { 4.0, 0.0, 0.0, 4.2, 1.0, 4.0 },
		{ 4.0, 2.0, 0.0, 4.2, 2.5, 4.0 }, { 4.0, 1.0, 0.0, 4.2, 2.0, 1.5 }, { 4.0, 1.0, 2.5, 4.2, 2.0, 4.0 }
	};
	GString             *s = g_string_new ("type: level\nname: room\ndefault_view: 3d\nnodes:\n");
	g_autofree gchar    *dir = g_dir_make_tmp ("air-XXXXXX", NULL);
	g_autofree gchar    *path = g_build_filename (dir, "room.rlevel", NULL);
	g_autoptr(LrgLevel)  level = NULL;
	g_autoptr(GError)    error = NULL;
	LrgWorld3D          *world = lrg_world3d_new ();
	guint                i;

	g_string_append (s, "  - name: Air\n    transform: {location: [2, -1, 2]}\n    components:\n"
	                    "      - {type: air-flow3d, props: {size-x: 12, size-y: 6, size-z: 12, cell: 0.125}}\n");
	for (i = 0; i < G_N_ELEMENTS (walls); i++)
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
	                           "      - {type: air-pane3d, props: {size-x: 0.02, size-y: 1.0, size-z: 1.0, thickness: %g, strength: 45}}\n",
	                        wall_instead ? 0.2 : 0.004);
	g_assert_true (g_file_set_contents (path, s->str, -1, NULL));
	g_string_free (s, TRUE);
	lrg_engine_startup (lrg_engine_get_default (), NULL);
	lrg_registry_register_builtin (lrg_engine_get_registry (lrg_engine_get_default ()));
	level = lrg_level_load_world3d (path, world, &error);
	g_assert_no_error (error);
	g_remove (path);
	g_rmdir (dir);
	*out_pane = LRG_AIR_PANE_COMPONENT (lrg_entity3d_get_component (lrg_world3d_find_by_name (world, "Pane"), LRG_TYPE_AIR_PANE_COMPONENT));
	g_assert_nonnull (*out_pane);
	return world;
}

static void
on_broke (LrgAirPaneComponent *pane,
          gdouble              pressure,
          gpointer             user_data)
{
	*(gdouble *) user_data = pressure;
}

static const gfloat inside[3] = { 2.0f, 1.25f, 1.0f };

static gdouble
pressure_in (LrgAirFlow *flow)
{
	LrgAirSample air;

	g_assert_true (lrg_air_flow_sample (flow, inside, &air));
	return air.pressure;
}

/* The load of a pane is the pressure on it, and it breaks where it should. */
static void
test_load (void)
{
	LrgAirPaneComponent  *pane;
	g_autoptr(LrgWorld3D) world = make_room (&pane, FALSE);
	LrgAirFlow           *flow;
	LrgAirSample          air;
	gdouble               broke = 0.0;
	gdouble               holds = lrg_air_pane_get_strength (1.0, 1.0, 0.004, 45e6);
	const gfloat          at[3] = { 4.1f, 1.5f, 2.0f };
	const gfloat          out[3] = { 1.0f, 0.0f, 0.0f };
	gdouble               drop;
	guint                 i;

	g_signal_connect (pane, "broke", G_CALLBACK (on_broke), &broke);
	for (i = 0; i < 3; i++)
		lrg_world3d_fixed_update (world, 1.0f / 60.0f);
	flow = lrg_air_flow_component_get_flow (lrg_air_flow_component_find (world));
	g_assert_true (lrg_air_flow_sample (flow, inside, &air));
	g_assert_cmpfloat (lrg_air_pane_component_get_load (pane), <, 0.01);
	/* half of what it holds, then a tenth more than that */
	for (i = 0; i < 2; i++)
	{
		LrgAirSample more;

		lrg_air_sample_init_standard (&more, 101325.0 + (i == 0 ? 0.5 : 1.1) * holds, 293.15, 0.5);
		g_assert_true (lrg_air_gas_fill (lrg_air_flow_get_gas (flow), air.room, &more));
		lrg_air_flow_step (flow, 0.0);
		g_assert_true (lrg_air_flow_get_pressure_drop (flow, at, out, 0.01f, &drop));
		lrg_world3d_fixed_update (world, 1.0f / 60.0f);
		g_test_message ("%.0f Pa on it: load %.3f", drop, lrg_air_pane_component_get_load (pane));
		if (i == 0)
		{
			near ("load", lrg_air_pane_component_get_load (pane), drop / holds, 0.05);
			g_assert_cmpfloat (fabs (drop / (0.5 * holds) - 1.0), <, 0.05);
			g_assert_cmpfloat (broke, ==, 0.0);
		}
	}
	g_assert_cmpfloat (broke, >, holds);
	g_assert_cmpfloat (lrg_air_pane_component_get_load (pane), ==, 1.0);
	g_assert_false (lrg_entity3d_get_active (lrg_component_get_entity (LRG_COMPONENT (pane))));
	/* the air goes out through the hole */
	for (i = 0; i < 60; i++)
		lrg_world3d_fixed_update (world, 1.0f / 60.0f);
	g_assert_cmpfloat (fabs (pressure_in (flow) - 101325.0), <, 30.0);
	broke = 0.0;
	lrg_air_pane_component_break (pane);
	g_assert_cmpfloat (broke, ==, 0.0);
}

/* 4 % of propane and a spark.  Closed, the pressure goes up some eight times;
 * a window lets go at 3 kPa and holds it to a small part of that.  How much
 * goes up against what a hole lets out: the flame makes 6.5 S 4 pi r^2 of new
 * gas in a second. */
static void
test_explosion (void)
{
	gdouble most[2] = { 0.0, 0.0 };
	gdouble broke[2] = { 0.0, 0.0 };
	guint   turn;

	for (turn = 0; turn < 2; turn++)
	{
		LrgAirPaneComponent  *pane;
		g_autoptr(LrgWorld3D) world = make_room (&pane, turn == 1);
		LrgAirFlow           *flow;
		LrgAirSample          air;
		guint                 i;

		g_signal_connect (pane, "broke", G_CALLBACK (on_broke), &broke[turn]);
		lrg_world3d_fixed_update (world, 1.0f / 60.0f);
		flow = lrg_air_flow_component_get_flow (lrg_air_flow_component_find (world));
		(void) lrg_air_flow_sample (flow, inside, &air);
		lrg_air_sample_init_standard (&air, 101325.0 * 0.96, 293.15, 0.0);
		air.content[LRG_AIR_PROPANE] = (gfloat) (101325.0 * 0.04 / (8314.46 * 293.15) * 44.097);
		{
			LrgAirSample was;

			(void) lrg_air_flow_sample (flow, inside, &was);
			g_assert_true (lrg_air_gas_fill (lrg_air_flow_get_gas (flow), was.room, &air));
			g_assert_true (lrg_air_gas_ignite (lrg_air_flow_get_gas (flow), was.room));
		}
		for (i = 0; i < 120; i++)
		{
			lrg_world3d_fixed_update (world, 1.0f / 60.0f);
			most[turn] = MAX (most[turn], pressure_in (flow));
		}
	}
	g_test_message ("the window went at %.0f Pa (holds %.0f); at most %.2f bar, closed %.2f bar", broke[0],
	                lrg_air_pane_get_strength (1.0, 1.0, 0.004, 45e6), most[0] / 1e5, most[1] / 1e5);
	g_assert_cmpfloat (broke[0], >, 2600.0);
	g_assert_cmpfloat (broke[0], <, 8000.0);
	g_assert_cmpfloat (broke[1], ==, 0.0);
	g_assert_cmpfloat (most[1], >, 7e5);
	g_assert_cmpfloat (most[0], <, 0.5 * most[1]);
}

/* 0.6 m2 of drag area against 0.6 of the weight of 75 kg: shoes let go at
 * sqrt (2 x 0.6 x 75 x 9.81 / (1.2 x 0.6)) = 35 m/s.  Without a floor a person
 * goes with the wind in the end. */
static void
test_person (void)
{
	const gfloat dt = 1.0f / 60.0f;
	const gfloat at[3] = { 0.0f, 10.0f, 0.0f };
	guint        turn;

	for (turn = 0; turn < 3; turn++)
	{
		const gfloat          speeds[3] = { 33.0f, 37.0f, 20.0f };
		g_autoptr(LrgAirFlow) flow = lrg_air_flow_new (NULL);
		gfloat                v[3] = { 0.0f, 0.0f, 0.0f };
		gdouble               share = 0.0;
		guint                 i;

		g_object_set (lrg_air_flow_get_wind (flow), "turbulence", 0.0f, NULL);
		lrg_air_wind_set_velocity (lrg_air_flow_get_wind (flow), speeds[turn], 0.0f);
		lrg_air_flow_step (flow, 0.0);
		for (i = 0; i < 60 * 60; i++)
		{
			share = lrg_air_flow_push_person (flow, at, 75.0f, turn == 2 ? 0.0f : 0.6f, dt, v);
			if (i == 0 && turn < 2)
				near ("force against grip", share, pow (speeds[turn] / 35.0, 2.0), 0.03);
		}
		g_test_message ("%.0f m/s: a person goes with %.1f m/s", (gdouble) speeds[turn], (gdouble) v[0]);
		if (turn == 0)
			g_assert_cmpfloat (v[0], ==, 0.0f);
		if (turn == 1)
			physics_check ("glass", "Wind that carries a person off, less their speed", "friction against drag", "m/s",
			               35.0,
			               37.0 - v[0], 0.03 * fabs (35.0));
		if (turn == 2)
			near ("speed in the end: 1 / (1 / U + k t)", 20.0 - v[0], 1.0 / (1.0 / 20.0 + 0.5 * 1.2 * 0.6 / 75.0 * 60.0), 0.03);
		g_assert_cmpfloat (v[0], <, speeds[turn]);
	}
}

/* The components of the air go through a level file and back. */
static void
test_level_file (void)
{
	static const gchar *text =
		"type: level\nname: air\ndefault_view: 3d\nnodes:\n  - name: Air\n    components:\n"
		"      - {type: air-flow3d, props: {size-x: 9, size-y: 5, size-z: 7, cell: 0.25, wind-speed: 7, wind-heading: -90, pressure: 90000, smoke: true, smoke-level: 1}}\n"
		"      - {type: air-smoke3d, props: {soot: 1.5, watts: 80, radius: 0.3, speed: 4}}\n"
		"      - {type: air-follow3d, props: {follow: false, strength: 0.25}}\n"
		"      - {type: air-pane3d, props: {size-x: 0.75, thickness: 0.006, strength: 120}}\n";
	static const gchar *numbers[][3] = {
		{ "air-flow3d", "size-x", "9" }, { "air-flow3d", "cell", "0.25" }, { "air-flow3d", "wind-heading", "-90" },
		{ "air-flow3d", "pressure", "90000" }, { "air-smoke3d", "soot", "1.5" }, { "air-smoke3d", "speed", "4" },
		{ "air-follow3d", "strength", "0.25" }, { "air-pane3d", "size-x", "0.75" }, { "air-pane3d", "thickness", "0.006" },
		{ "air-pane3d", "strength", "120" }
	};
	g_autoptr(LrgLevelSerializer)  serializer = lrg_level_serializer_new ();
	g_autoptr(LrgAirPaneComponent) pane = lrg_air_pane_component_new ();
	g_autofree gchar              *dir = g_dir_make_tmp ("air-XXXXXX", NULL);
	g_autofree gchar              *path = g_build_filename (dir, "air.rlevel", NULL);
	guint                          turn;
	guint                          i;

	g_assert_cmpfloat (lrg_air_pane_component_get_load (pane), ==, 0.0);
	lrg_engine_startup (lrg_engine_get_default (), NULL);
	lrg_registry_register_builtin (lrg_engine_get_registry (lrg_engine_get_default ()));
	g_assert_true (g_file_set_contents (path, text, -1, NULL));
	for (turn = 0; turn < 2; turn++)
	{
		g_autoptr(LrgWorld3D) world = lrg_world3d_new ();
		g_autoptr(LrgLevel)   level = NULL;
		g_autoptr(GError)     error = NULL;
		LrgEntity3D          *entity;

		level = lrg_level_load_world3d (path, world, &error);
		g_assert_no_error (error);
		entity = lrg_world3d_find_by_name (world, "Air");
		for (i = 0; i < G_N_ELEMENTS (numbers); i++)
		{
			GType         type = lrg_registry_lookup (lrg_engine_get_registry (lrg_engine_get_default ()), numbers[i][0]);
			LrgComponent *c = lrg_entity3d_get_component (entity, type);
			gfloat        value = 0.0f;

			g_assert_nonnull (c);
			g_object_get (c, numbers[i][1], &value, NULL);
			g_assert_cmpfloat_with_epsilon (value, (gfloat) g_ascii_strtod (numbers[i][2], NULL), 1e-4f);
		}
		g_assert_true (lrg_level_serializer_save_to_file (serializer, level, path, &error));
		g_assert_no_error (error);
	}
	g_remove (path);
	g_rmdir (dir);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/air-pane/strength", test_strength);
	g_test_add_func ("/air-pane/load", test_load);
	g_test_add_func ("/air-pane/explosion", test_explosion);
	g_test_add_func ("/air-pane/person", test_person);
	g_test_add_func ("/air-pane/level-file", test_level_file);
	return g_test_run ();
}
