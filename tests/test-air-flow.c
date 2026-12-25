/* test-air-flow.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgAirFlow and what follows it: one answer for a point in the open, in a
 * room and in a wall, from other threads too; levels; a door that a draft
 * slams; cloth, hair, trees and particles that take the wind and give it back;
 * a fire that runs out of oxygen.
 */

#include <glib.h>
#include <glib/gstdio.h>
#include <math.h>
#include <string.h>
#include <libregnum.h>

/* Two rooms of 4 x 2.5 x 4 m one behind the other along x, walls of 0.2 m, a
 * window to the west, one to the east, a doorway of 0.9 x 2 m between them.
 * The windows have panes; the leaf of the door hangs open at 60 degrees. */
static gchar *
house_level (gdouble      wind,
             const gchar *flow_props)
{
	GString *s = g_string_new ("type: level\nname: draft\ndefault_view: 3d\nnodes:\n");
	guint    n = 1;
	guint    i;
	static const struct
	{
		const gchar *name;
		gdouble      at[3];
		gdouble      size[3];
	} boxes[] = {
		{ "Ground", { 4.0, -0.5, 0.0 }, { 40.0, 1.0, 40.0 } },
		{ "Roof", { 4.1, 2.6, 0.0 }, { 8.6, 0.2, 4.4 } },
		{ "North", { 4.1, 1.25, -2.1 }, { 8.6, 2.5, 0.2 } },
		{ "South", { 4.1, 1.25, 2.1 }, { 8.6, 2.5, 0.2 } },
		{ "West sill", { -0.1, 0.45, 0.0 }, { 0.2, 0.9, 4.0 } },
		{ "West head", { -0.1, 2.25, 0.0 }, { 0.2, 0.5, 4.0 } },
		{ "West a", { -0.1, 1.45, -1.375 }, { 0.2, 1.1, 1.25 } },
		{ "West b", { -0.1, 1.45, 1.375 }, { 0.2, 1.1, 1.25 } },
		{ "East sill", { 8.3, 0.45, 0.0 }, { 0.2, 0.9, 4.0 } },
		{ "East head", { 8.3, 2.25, 0.0 }, { 0.2, 0.5, 4.0 } },
		{ "East a", { 8.3, 1.45, -1.375 }, { 0.2, 1.1, 1.25 } },
		{ "East b", { 8.3, 1.45, 1.375 }, { 0.2, 1.1, 1.25 } },
		{ "Wall a", { 4.1, 1.25, -1.225 }, { 0.2, 2.5, 1.55 } },
		{ "Wall b", { 4.1, 1.25, 1.225 }, { 0.2, 2.5, 1.55 } },
		{ "Wall head", { 4.1, 2.25, 0.0 }, { 0.2, 0.5, 0.9 } },
		{ "West pane", { -0.1, 1.45, 0.0 }, { 0.02, 1.1, 1.5 } },
		{ "East pane", { 8.3, 1.45, 0.0 }, { 0.02, 1.1, 1.5 } }
	};

	for (i = 0; i < G_N_ELEMENTS (boxes); i++, n++)
		g_string_append_printf (s,
		                        "  - name: %s\n"
		                        "    guid: a2000000-0000-4000-8000-%012x\n"
		                        "    transform: {location: [%g, %g, %g]}\n"
		                        "    visual: {kind: primitive, primitive: cube, params: {size_x: %g, size_y: %g, size_z: %g}}\n",
		                        boxes[i].name, n, boxes[i].at[0], boxes[i].at[1], boxes[i].at[2],
		                        boxes[i].size[0], boxes[i].size[1], boxes[i].size[2]);
	/* the frame that the leaf hangs from, at the edge z = -0.45 */
	g_string_append (s,
	                 "  - name: Hinge\n"
	                 "    guid: a2000000-0000-4000-8000-0000000000f0\n"
	                 "    transform: {location: [4.1, 1.0, -0.5]}\n"
	                 "    physics: {body: static, shapes: [{kind: box, half_extents: [0.01, 0.5, 0.01]}]}\n"
	                 "    components:\n"
	                 "      - {type: air-surface3d, props: {solid: false}}\n");
	g_string_append_printf (s,
	                        "  - name: Air\n"
	                        "    guid: a2000000-0000-4000-8000-0000000000f1\n"
	                        "    transform: {location: [4, -1, 0]}\n"
	                        "    components:\n"
	                        "      - {type: air-flow3d, props: {size-x: 32, size-y: 8, size-z: 24, wind-speed: %g, wind-heading: 0, "
	                        "turbulence: 0%s}}\n",
	                        wind, flow_props);
	return g_string_free (s, FALSE);
}

static LrgWorld3D *
load (const gchar *text)
{
	g_autofree gchar    *dir = g_dir_make_tmp ("air-XXXXXX", NULL);
	g_autofree gchar    *path = g_build_filename (dir, "draft.rlevel", NULL);
	g_autoptr(LrgLevel)  level = NULL;
	g_autoptr(GError)    error = NULL;
	LrgWorld3D          *world = lrg_world3d_new ();

	g_assert_true (g_file_set_contents (path, text, -1, NULL));
	lrg_engine_startup (lrg_engine_get_default (), NULL);
	lrg_registry_register_builtin (lrg_engine_get_registry (lrg_engine_get_default ()));
	level = lrg_level_load_world3d (path, world, &error);
	g_assert_no_error (error);
	g_remove (path);
	g_rmdir (dir);
	return world;
}

typedef struct
{
	LrgAirState *state;
	gfloat       sum;
} Reader;

static gpointer
read_state (gpointer data)
{
	Reader *reader = data;
	guint   i;

	for (i = 0; i < 20000; i++)
	{
		const gfloat p[3] = { (gfloat) (i % 100u) * 0.1f, 1.2f, (gfloat) (i % 7u) * 0.3f };
		LrgAirSample air;

		(void) lrg_air_state_sample (reader->state, p, &air);
		reader->sum += air.velocity[0];
	}
	return NULL;
}

/* A broken window alone gives hardly a draft; two give one, and the jet, the
 * wind and the pressure are all in one answer. */
static void
test_draft (void)
{
	g_autofree gchar      *text = house_level (12.0, "");
	g_autoptr(LrgWorld3D)  world = load (text);
	LrgAirFlowComponent   *component = lrg_air_flow_component_find (world);
	LrgAirFlow            *flow;
	const gfloat           west[3] = { -9.0f, 1.5f, 0.0f };
	const gfloat           in_a[3] = { 1.0f, 1.45f, 0.0f };
	const gfloat           in_b[3] = { 6.2f, 1.2f, 0.0f };
	const gfloat           wall[3] = { 4.1f, 1.2f, 1.2f };
	LrgAirSample           air;
	LrgAirSample           other;
	gfloat                 speed[3];
	guint                  turn;
	guint                  i;
	gint64                 start;
	gdouble                us;

	g_assert_nonnull (component);
	flow = lrg_air_flow_component_get_flow (component);
	g_assert_nonnull (flow);
	lrg_air_flow_finish (flow);
	for (turn = 0; turn < 3; turn++)
	{
		if (turn >= 1)
			lrg_entity3d_set_active (lrg_world3d_find_by_name (world, "West pane"), FALSE);
		if (turn >= 2)
			lrg_entity3d_set_active (lrg_world3d_find_by_name (world, "East pane"), FALSE);
		for (i = 0; i < 120; i++)
			lrg_world3d_fixed_update (world, 1.0f / 60.0f);
		g_assert_true (lrg_air_flow_sample (flow, in_a, &air));
		speed[turn] = air.velocity[0];
		g_assert_false (air.outside);
		g_assert_true (lrg_air_flow_sample (flow, in_b, &other));
		g_test_message ("%u windows open: %.2f m/s behind the first, %.1f Pa against outside, %.1f Pa from room to room", turn,
		                (gdouble) speed[turn], air.pressure + 1.2 * 9.81 * 1.45 - 101325.0, air.pressure - other.pressure);
	}
	g_assert_cmpfloat (fabsf (speed[0]), <, 0.05f);
	g_assert_cmpfloat (fabsf (speed[1]), <, 0.3f);
	g_assert_cmpfloat (speed[2], >, 3.0f);
	g_assert_true (lrg_air_flow_sample (flow, west, &air));
	g_assert_true (air.outside);
	g_assert_cmpfloat (air.velocity[0], >, 5.0f);
	g_assert_cmpfloat_with_epsilon (air.density, 1.2f, 0.02f);
	g_assert_false (lrg_air_flow_sample (flow, wall, &air));

	/* the state from four threads, and what one question costs */
	{
		g_autoptr(LrgAirState) state = lrg_air_flow_ref_state (flow);
		Reader                 readers[4];
		GThread               *threads[4];

		start = g_get_monotonic_time ();
		for (i = 0; i < 4; i++)
		{
			readers[i].state = state;
			readers[i].sum = 0.0f;
			threads[i] = g_thread_new ("reader", read_state, &readers[i]);
		}
		for (i = 0; i < 20; i++)
			lrg_world3d_fixed_update (world, 1.0f / 60.0f);
		for (i = 0; i < 4; i++)
			g_thread_join (threads[i]);
		us = (gdouble) (g_get_monotonic_time () - start);
		for (i = 1; i < 4; i++)
			g_assert_cmpfloat (readers[i].sum, ==, readers[0].sum);
		g_test_message ("%.2f us for a question", us / 20000.0);
	}
	start = g_get_monotonic_time ();
	for (i = 0; i < 300; i++)
		lrg_air_flow_step (flow, 1.0 / 60.0);
	g_test_message ("a step: %.0f us", (gdouble) (g_get_monotonic_time () - start) / 300.0);
}

/* The leaf hangs open at 60 degrees in a draft from west to east, in the way
 * of it: it falls shut, and hard.  Without wind it stays. */
static gfloat
swing (gdouble  wind,
       gfloat  *out_fastest)
{
	g_autofree gchar     *text = house_level (wind, "");
	g_autoptr(GString)    all = g_string_new (text);
	g_autoptr(LrgWorld3D) world = NULL;
	LrgDynamicsWorld     *physics;
	LrgEntity3D          *leaf;
	LrgComponent         *body;
	gfloat                q[4];
	gfloat                w[3];
	guint                 id;
	guint                 i;
	const gdouble         angle = 60.0 * G_PI / 180.0;
	/* closed it lies along z from -0.45 to 0.45; it opens towards -x, against
	 * the wind that comes from there */
	const gdouble         x = 4.1 - 0.43 * sin (angle);
	const gdouble         z = -0.44 + 0.43 * cos (angle);

	g_string_append_printf (all,
	                        "  - name: Leaf\n"
	                        "    guid: a2000000-0000-4000-8000-0000000000f2\n"
	                        "    transform: {location: [%.4f, 1.0, %.4f], rotation: [0, %.5f, 0]}\n"
	                        "    visual: {kind: primitive, primitive: cube, params: {size_x: 0.04, size_y: 1.96, size_z: 0.86}}\n"
	                        "    physics:\n"
	                        "      body: dynamic\n"
	                        "      mass: 15\n"
	                        "      angular_damping: 0.1\n"
	                        "      shapes: [{kind: box, half_extents: [0.02, 0.97, 0.42]}]\n"
	                        "      joints: [{kind: hinge, target: a2000000-0000-4000-8000-0000000000f0, anchor: [0, 0, -0.43], axis: [0, 1, 0]}]\n",
	                        x, z, -angle);
	world = load (all->str);
	lrg_entity3d_set_active (lrg_world3d_find_by_name (world, "West pane"), FALSE);
	lrg_entity3d_set_active (lrg_world3d_find_by_name (world, "East pane"), FALSE);
	lrg_air_flow_finish (lrg_air_flow_component_get_flow (lrg_air_flow_component_find (world)));
	leaf = lrg_world3d_find_by_name (world, "Leaf");
	g_assert_nonnull (leaf);
	body = lrg_entity3d_get_component (leaf, LRG_TYPE_RIGID_BODY_COMPONENT);
	physics = lrg_world3d_ensure_physics (world);
	*out_fastest = 0.0f;
	q[1] = 0.0f;
	for (i = 0; i < 240; i++)
	{
		gfloat before = q[1];

		lrg_world3d_fixed_update (world, 1.0f / 60.0f);
		id = lrg_rigid_body_component_get_body_id (LRG_RIGID_BODY_COMPONENT (body));
		lrg_dynamics_world_get_orientation (physics, id, q, NULL);
		lrg_dynamics_world_get_angular_velocity (physics, id, w, NULL);
		*out_fastest = MAX (*out_fastest, fabsf (w[1]));
		if (i > 0 && before < 0.0f && q[1] >= 0.0f)
			break;             /* shut: nothing here stops it but the frame */
	}
	g_test_message ("wind of %.0f m/s: %.0f degrees after %.2f s, %.1f rad/s at the most", wind,
	                2.0 * asin (CLAMP (q[1], -1.0f, 1.0f)) * 180.0 / G_PI, i / 60.0, (gdouble) *out_fastest);
	return q[1];
}

static void
test_door (void)
{
	gfloat fastest;
	gfloat end;

	end = swing (0.0, &fastest);
	g_assert_cmpfloat (end, <, -0.45f);
	end = swing (15.0, &fastest);
	g_assert_cmpfloat (end, >=, 0.0f);
	/* the edge at 0.86 m goes faster than a person walks */
	g_assert_cmpfloat (fastest, >, 2.0f);
}

/* Things of other modules take the wind on, and give it back. */
static void
test_followers (void)
{
	g_autoptr(LrgAirFlow)          flow = lrg_air_flow_new (NULL);
	g_autoptr(LrgCloth)            cloth = lrg_cloth_new ();
	g_autoptr(LrgGroomComponent)   hair = lrg_groom_component_new (NULL);
	g_autoptr(LrgWeather)          weather = lrg_weather_new ("storm", "Storm");
	g_autoptr(LrgCloudLayer)       clouds = lrg_cloud_layer_new (1);
	g_autoptr(LrgLandscapeComponent) land = lrg_landscape_component_new (NULL);
	g_autoptr(LrgParticleSystem)   dust = lrg_particle_system_new (10);
	g_autoptr(LrgAirParticleForce) force = lrg_air_particle_force_new (flow, 5.0f);
	g_autoptr(GObject)             nothing = g_object_new (G_TYPE_OBJECT, NULL);
	const gfloat                   origin[3] = { 0.0f, 3.0f, 0.0f };
	const gfloat                   u[3] = { 0.0f, 0.0f, 0.1f };
	const gfloat                   down[3] = { 0.0f, -0.1f, 0.0f };
	const gfloat                   before[3] = { 0.25f, 0.0f, 0.5f };
	gfloat                         v[3];
	gfloat                         x;
	gfloat                         z;
	LrgParticle                   *p = lrg_particle_new ();
	guint                          i;
	gfloat                         flutter;

	g_object_set (lrg_air_flow_get_wind (flow), "turbulence", 0.0f, NULL);
	lrg_air_wind_set_velocity (lrg_air_flow_get_wind (flow), 9.0f, 0.0f);
	g_assert_true (lrg_cloth_set_grid (cloth, 11, 11, origin, u, down, NULL));
	for (i = 0; i < 11; i++)
		lrg_cloth_pin (cloth, i);
	lrg_groom_component_set_wind (hair, before[0], before[1], before[2]);
	lrg_weather_set_wind (weather, 1.0f, 2.0f);
	lrg_cloud_layer_set_wind (clouds, 3.0f, 4.0f);
	g_object_set (land, "wind", "2 0 5", "flutter", 0.3, NULL);
	lrg_air_flow_step (flow, 1.0 / 60.0);

	g_assert_false (lrg_air_flow_lead (flow, nothing, NULL, 1.0f));
	g_assert_true (lrg_air_flow_lead (flow, G_OBJECT (cloth), NULL, 1.0f));
	g_assert_true (lrg_air_flow_lead (flow, G_OBJECT (hair), origin, 1.0f));
	g_assert_true (lrg_air_flow_lead (flow, G_OBJECT (weather), NULL, 1.0f));
	g_assert_true (lrg_air_flow_lead (flow, G_OBJECT (clouds), NULL, 1.0f));
	g_assert_true (lrg_air_flow_lead (flow, G_OBJECT (dust), NULL, 1.0f));
	g_assert_true (lrg_air_flow_lead (flow, G_OBJECT (land), NULL, 1.0f));
	for (i = 0; i < 1800; i++)
	{
		lrg_air_flow_step (flow, 1.0 / 60.0);
		if (i < 300)
			lrg_cloth_step (cloth, 1.0f / 60.0f);
	}
	/* the lower edge of the cloth hangs downwind */
	memcpy (v, lrg_cloth_get_positions (cloth, NULL) + 3 * 115, sizeof v);
	g_test_message ("cloth: %.2f m downwind", (gdouble) v[0]);
	g_assert_cmpfloat (v[0], >, 0.3f);
	lrg_groom_component_get_wind (hair, v);
	g_assert_cmpfloat_with_epsilon (v[0], 0.1f * 9.0f * logf (3.05f / 0.05f) / logf (10.05f / 0.05f), 0.02f);
	lrg_weather_get_wind (weather, &x, &z);
	g_assert_cmpfloat_with_epsilon (x, 9.0f, 0.1f);
	lrg_cloud_layer_get_wind (clouds, &x, &z);
	g_test_message ("clouds: %.1f m/s", (gdouble) x);
	g_assert_cmpfloat (x, >, 14.0f);
	/* a landscape has it in units a second, x y z, and trembles as it was told */
	{
		g_autofree gchar *text = NULL;

		g_object_get (land, "wind", &text, "flutter", &flutter, NULL);
		g_test_message ("land: %s", text);
		g_assert_cmpint (sscanf (text, "%f %f %f", &v[0], &v[1], &v[2]), ==, 3);
		g_assert_cmpfloat_with_epsilon (v[0], 9.0f, 0.1f);
		g_assert_cmpfloat_with_epsilon (v[1], 0.0f, 0.1f);
		g_assert_cmpfloat_with_epsilon (v[2], 0.0f, 0.1f);
		g_assert_cmpfloat (flutter, ==, 0.3f);
	}

	/* a grain of dust goes with it in a second */
	p->position_y = 10.0f;
	lrg_particle_force_update (LRG_PARTICLE_FORCE (force), 0.1f);
	for (i = 0; i < 60; i++)
		lrg_particle_force_apply (LRG_PARTICLE_FORCE (force), p, 1.0f / 60.0f);
	g_assert_cmpfloat_with_epsilon (p->velocity_x, 9.0f, 0.2f);
	lrg_particle_free (p);

	lrg_air_flow_release (flow, G_OBJECT (cloth));
	lrg_air_flow_release (flow, G_OBJECT (hair));
	lrg_air_flow_release (flow, G_OBJECT (weather));
	lrg_air_flow_release (flow, G_OBJECT (clouds));
	lrg_air_flow_release (flow, G_OBJECT (dust));
	lrg_air_flow_release (flow, G_OBJECT (land));
	{
		g_autofree gchar *text = NULL;

		g_object_get (land, "wind", &text, NULL);
		g_assert_cmpstr (text, ==, "2 0 5");
	}
	lrg_groom_component_get_wind (hair, v);
	g_assert_cmpfloat (v[0], ==, before[0]);
	g_assert_cmpfloat (v[2], ==, before[2]);
	lrg_weather_get_wind (weather, &x, &z);
	g_assert_cmpfloat (z, ==, 2.0f);
	lrg_cloud_layer_get_wind (clouds, &x, &z);
	g_assert_cmpfloat (x, ==, 3.0f);
	/* what goes away is forgotten */
	g_assert_true (lrg_air_flow_lead (flow, G_OBJECT (clouds), NULL, 1.0f));
	g_clear_object (&clouds);
	lrg_air_flow_step (flow, 1.0 / 60.0);
}

/* A level in which one curtain follows and the other keeps its own wind. */
static void
test_follow_component (void)
{
	g_autofree gchar     *text = house_level (12.0, ", follow-all: true");
	g_autofree gchar     *all = g_strconcat (text,
	                                         "  - name: Flag\n"
	                                         "    transform: {location: [-6, 3, 0], rotation: [0, 0.6, 0]}\n"
	                                         "    components:\n"
	                                         "      - {type: cloth3d, props: {width: 1, height: 1, columns: 8, rows: 8}}\n"
	                                         "  - name: Poster\n"
	                                         "    transform: {location: [-6, 3, 3], rotation: [0, 0.6, 0]}\n"
	                                         "    components:\n"
	                                         "      - {type: air-follow3d, props: {follow: false}}\n"
	                                         "      - {type: cloth3d, props: {width: 1, height: 1, columns: 8, rows: 8}}\n", NULL);
	g_autoptr(LrgWorld3D) world = load (all);
	gfloat                v[2][3];
	guint                 i;

	lrg_air_flow_finish (lrg_air_flow_component_get_flow (lrg_air_flow_component_find (world)));
	for (i = 0; i < 180; i++)
		lrg_world3d_fixed_update (world, 1.0f / 60.0f);
	for (i = 0; i < 2; i++)
	{
		LrgComponent *c = lrg_entity3d_get_component (lrg_world3d_find_by_name (world, i == 0 ? "Flag" : "Poster"),
		                                              LRG_TYPE_CLOTH_COMPONENT);

		memcpy (v[i], lrg_cloth_get_positions (lrg_cloth_component_get_cloth (LRG_CLOTH_COMPONENT (c)), NULL) + 3 * 60, sizeof v[i]);
	}
	/* the wind lifts the flag, the poster hangs as it did */
	g_test_message ("flag %.3f %.3f %.3f, poster %.3f %.3f %.3f", (gdouble) v[0][0], (gdouble) v[0][1], (gdouble) v[0][2],
	                (gdouble) v[1][0], (gdouble) v[1][1], (gdouble) v[1][2]);
	g_assert_cmpfloat_with_epsilon (v[1][1], 2.0f, 0.01f);
	g_assert_cmpfloat (fabsf (v[0][0] - v[1][0]) + fabsf (v[0][1] - v[1][1]) + fabsf (v[0][2] + 3.0f - v[1][2]), >, 0.2f);
}

/* Things that follow and then go away before the level does, a component that
 * is new at an old address, and one that the game leads by itself. */
static void
test_follow_gone (void)
{
	g_autofree gchar     *text = house_level (12.0, ", follow-all: true");
	g_autoptr(LrgWorld3D) world = load (text);
	LrgAirFlowComponent  *air = lrg_air_flow_component_find (world);
	guint                 turn;
	guint                 i;

	for (turn = 0; turn < 4; turn++)
	{
		LrgComponent *kept[20];

		for (i = 0; i < 20; i++)
		{
			g_autoptr(LrgEntity3D) entity = lrg_entity3d_new ();
			g_autoptr(GObject)     hair = G_OBJECT (lrg_groom_component_new (NULL));

			lrg_groom_component_set_wind (LRG_GROOM_COMPONENT (hair), 0.5f, 0.0f, 0.0f);
			lrg_entity3d_add_component (entity, LRG_COMPONENT (hair));
			lrg_entity3d_set_position_xyz (entity, -8.0f, 2.0f, (gfloat) i);
			lrg_world3d_add_entity (world, entity);
			kept[i] = LRG_COMPONENT (hair);
		}
		if (turn == 3)
			g_assert_true (lrg_air_flow_lead (lrg_air_flow_component_get_flow (air), G_OBJECT (kept[0]), NULL, 0.0f));
		for (i = 0; i < 60; i++)
			lrg_world3d_fixed_update (world, 1.0f / 60.0f);
		for (i = 0; i < 20; i++)
		{
			gfloat v[3];

			lrg_groom_component_get_wind (LRG_GROOM_COMPONENT (kept[i]), v);
			g_assert_cmpfloat (v[0], !=, 0.5f);
			/* what the game asked for stays: none of the wind */
			if (turn == 3 && i == 0)
				g_assert_cmpfloat (fabsf (v[0]), ==, 0.0f);
			if (i % 2 == turn % 2)
				lrg_world3d_remove_entity (world, lrg_component_get_entity (kept[i]));
		}
	}
	/* the level is taken down with followers that are long gone */
}

/* Buoyancy goes with the gravity of the place: in a ship in space the air
 * lifts nothing, on the ground the weight of 1.2 kg of it. */
static void
test_weightless (void)
{
	guint turn;

	for (turn = 0; turn < 2; turn++)
	{
		g_autoptr(LrgAirFlow)       flow = lrg_air_flow_new (NULL);
		g_autoptr(LrgAirForces)     forces = lrg_air_forces_new (flow);
		g_autoptr(LrgDynamicsWorld) world = lrg_dynamics_world_new ();
		g_autoptr(LrgPhysicsShape)  shape = lrg_physics_shape_new_box (0.5f, 0.5f, 0.5f);
		const gfloat                at[3] = { 0.0f, 5.0f, 0.0f };
		gfloat                      force[3];
		guint                       id;

		g_object_set (lrg_air_flow_get_gas (flow), "gravity", turn == 0 ? 0.0 : 9.81, NULL);
		lrg_air_flow_step (flow, 0.0);
		lrg_dynamics_world_add_body (world, shape, LRG_DYNAMICS_BODY_DYNAMIC, 2.0f, at, NULL, &id, NULL);
		lrg_air_forces_apply (forces, world, 1.0f / 60.0f);
		lrg_air_forces_get_body_force (forces, id, force, NULL);
		g_test_message ("lift of a cubic metre: %.2f N", (gdouble) force[1]);
		/* less what the air that has to make way takes at first */
		if (turn == 0)
			g_assert_cmpfloat (fabsf (force[1]), <, 1e-4f);
		else
			g_assert_cmpfloat (force[1], >, 5.0f);
	}
}

/* What a puff pushes in all, the integral of its speed, is the same at every
 * frame rate: speed x duration / 2, also when it is over before a frame is. */
static void
test_puff_push (void)
{
	const gdouble steps[] = { 0.001, 1.0 / 144.0, 1.0 / 60.0, 1.0 / 30.0, 0.1, 0.5 };
	const gfloat  middle[3] = { 0.0f, 10.0f, 0.0f };
	const gfloat  edge[3] = { 2.0f, 10.0f, 0.0f };
	guint         i;

	for (i = 0; i < G_N_ELEMENTS (steps); i++)
	{
		g_autoptr(LrgAirFlow) flow = lrg_air_flow_new (NULL);
		gdouble               push = 0.0;
		gdouble               t;

		lrg_air_flow_puff (flow, middle, 2.0f, 30.0f, 0.02f);
		for (t = 0.0; t < 0.1 + 2.0 * steps[i]; t += steps[i])
		{
			gfloat v[3];

			lrg_air_flow_step (flow, steps[i]);
			lrg_air_flow_get_velocity (edge, v, flow);
			push += v[0] * steps[i];
		}
		g_test_message ("steps of %.4f s: %.4f m", steps[i], push);
		g_assert_cmpfloat_with_epsilon (push, 0.5 * 30.0 * 0.02, 0.003);
	}
}

/* A rotor, a blast and a ball that flies, in calm air. */
static void
test_jets (void)
{
	g_autoptr(LrgAirFlow)   flow = lrg_air_flow_new (NULL);
	g_autoptr(LrgAirForces) forces = lrg_air_forces_new (flow);
	g_autoptr(LrgAirState)  state = NULL;
	LrgAirState            *more;
	const gfloat            from[3] = { 0.0f, 10.0f, 0.0f };
	const gfloat            way[3] = { 2.0f, 0.0f, 0.0f };
	const gfloat            back[3] = { -1.0f, 0.0f, 0.0f };
	const gfloat            near_it[3] = { 0.5f, 10.0f, 0.0f };
	const gfloat            far[3] = { 10.0f, 10.0f, 0.0f };
	const gfloat            aside[3] = { 10.0f, 14.0f, 0.0f };
	const gfloat            ball[3] = { 0.0f, 20.0f, 0.0f };
	const gfloat            over[3] = { 0.0f, 21.001f, 0.0f };
	const gfloat            before[3] = { 1.001f, 20.0f, 0.0f };
	const gfloat            speed[3] = { 8.0f, 0.0f, 0.0f };
	gfloat                  v[3];
	guint                   jet;

	g_assert_null (lrg_air_flow_get_grid (flow));
	jet = lrg_air_flow_add_jet (flow, from, way, 0.25f, 12.0f);
	lrg_air_flow_step (flow, 0.01);
	state = lrg_air_flow_ref_state (flow);
	more = lrg_air_state_ref (state);
	lrg_air_state_get_velocity (more, near_it, v);
	g_assert_cmpfloat_with_epsilon (v[0], 12.0f, 0.1f);
	lrg_air_state_get_velocity (more, far, v);
	/* Um / U0 = 6.06 d / x (Pope, 5.1), d of a round opening of that area */
	g_assert_cmpfloat_with_epsilon (v[0], 12.0f * 6.06f * 2.0f * sqrtf (0.25f / (gfloat) G_PI) / 10.0f, 0.05f);
	lrg_air_state_get_velocity (more, aside, v);
	g_assert_cmpfloat (fabsf (v[0]), <, 0.01f);
	lrg_air_state_unref (more);

	/* turned round, and away; the old state does not change */
	lrg_air_flow_set_jet (flow, jet, from, back, 12.0f);
	lrg_air_flow_step (flow, 0.01);
	lrg_air_flow_get_velocity (far, v, flow);
	g_assert_cmpfloat (fabsf (v[0]), <, 0.1f);
	lrg_air_state_get_velocity (state, far, v);
	g_assert_cmpfloat (v[0], >, 3.0f);
	lrg_air_flow_remove_jet (flow, jet);

	lrg_air_flow_puff (flow, from, 2.0f, 30.0f, 0.5f);
	lrg_air_flow_step (flow, 0.0);
	lrg_air_flow_get_velocity (far, v, flow);
	g_assert_cmpfloat_with_epsilon (v[0], 30.0f * 4.0f / 100.0f, 0.01f);
	/* the mean over a step that is longer than it, and then it is gone */
	lrg_air_flow_step (flow, 0.6);
	lrg_air_flow_get_velocity (far, v, flow);
	g_assert_cmpfloat_with_epsilon (v[0], 30.0f * 4.0f / 100.0f * 0.5f * 0.5f / 0.6f, 0.01f);
	lrg_air_flow_step (flow, 0.6);
	lrg_air_flow_get_velocity (far, v, flow);
	g_assert_cmpfloat (v[0], ==, 0.0f);

	/* potential flow round a ball: as fast as it before it, half as fast
	 * backwards beside it */
	lrg_air_flow_set_mover (flow, 7, ball, 1.0f, speed);
	lrg_air_flow_step (flow, 0.0);
	lrg_air_flow_get_velocity (before, v, flow);
	g_assert_cmpfloat_with_epsilon (v[0], 8.0f, 0.05f);
	lrg_air_flow_get_velocity (over, v, flow);
	g_assert_cmpfloat_with_epsilon (v[0], -4.0f, 0.05f);
	lrg_air_flow_step (flow, 0.0);
	lrg_air_flow_get_velocity (before, v, flow);
	g_assert_cmpfloat (v[0], ==, 0.0f);

	/* a body that is told not to feel the air */
	{
		g_autoptr(LrgDynamicsWorld) world = lrg_dynamics_world_new ();
		g_autoptr(LrgPhysicsShape)  shape = lrg_physics_shape_new_sphere (0.5f);
		gfloat                      x;
		gfloat                      z;
		guint                       id;

		lrg_air_wind_set_velocity (lrg_air_flow_get_wind (flow), 6.0f, 8.0f);
		lrg_air_wind_get_velocity (lrg_air_flow_get_wind (flow), &x, &z);
		g_assert_cmpfloat_with_epsilon (x, 6.0f, 0.01f);
		g_assert_cmpfloat_with_epsilon (z, 8.0f, 0.01f);
		lrg_air_flow_step (flow, 0.01);
		lrg_dynamics_world_add_body (world, shape, LRG_DYNAMICS_BODY_DYNAMIC, 0.5f, from, NULL, &id, NULL);
		lrg_air_forces_set_body (forces, id, 0.0f, 0.005f);
		g_assert_cmpuint (lrg_air_forces_apply (forces, world, 0.01f), ==, 0);
		lrg_air_forces_set_body (forces, id, 1.0f, 0.005f);
		g_assert_cmpuint (lrg_air_forces_apply (forces, world, 0.01f), ==, 1);
	}
}

/* The components from code. */
static void
test_components (void)
{
	g_autoptr(LrgWorld3D)            world = lrg_world3d_new ();
	g_autoptr(LrgEntity3D)           entity = lrg_entity3d_new ();
	g_autoptr(LrgAirFlowComponent)   air = lrg_air_flow_component_new ();
	g_autoptr(LrgAirFollowComponent) follow = lrg_air_follow_component_new ();

	g_assert_null (lrg_air_flow_component_get_flow (air));
	g_assert_null (lrg_air_flow_component_get_forces (air));
	g_object_set (air, "size-x", 8.0f, "size-y", 4.0f, "size-z", 8.0f, "cell", 0.25f, "pressure", 0.0f, "gravity", 0.0f, NULL);
	lrg_entity3d_add_component (entity, LRG_COMPONENT (air));
	lrg_entity3d_add_component (entity, LRG_COMPONENT (follow));
	lrg_world3d_add_entity (world, entity);
	lrg_world3d_fixed_update (world, 1.0f / 60.0f);
	g_assert_true (lrg_air_flow_component_find (world) == air);
	g_assert_nonnull (lrg_air_flow_component_get_forces (air));
	{
		const gfloat p[3] = { 1.0f, 2.0f, 1.0f };
		LrgAirSample sample;

		g_assert_true (lrg_air_flow_sample (lrg_air_flow_component_get_flow (air), p, &sample));
		g_assert_cmpfloat (sample.pressure, ==, 0.0);
		g_assert_cmpfloat (lrg_air_sample_get_speed_of_sound (&sample), ==, 0.0);
	}
}

static gboolean
all_wood (LrgFireSystem *self,
          const gdouble *min,
          const gdouble *max,
          const gchar  **material,
          gdouble       *fraction,
          const gchar  **owner_id,
          gpointer       user_data)
{
	/* a stack in the first room, on its floor */
	if (min[0] < 0.9 || max[0] > 2.1 || min[2] < -0.6 || max[2] > 0.6 || min[1] < -0.01 || max[1] > 1.01)
		return FALSE;
	*material = "wood";
	*fraction = 1.0;
	*owner_id = NULL;
	return TRUE;
}

static void
add_fuel (const gdouble *position,
          gdouble        temperature,
          gdouble        fuel_fraction,
          gboolean       burning,
          gpointer       user_data)
{
	*(gdouble *) user_data += fuel_fraction;
}

/* A stack of wood in a closed house: it fills it with smoke, uses the oxygen
 * and goes out with most of its wood left; with the windows open it burns
 * on. */
static void
test_fire (void)
{
	gdouble wood[2] = { 0.0, 0.0 };
	guint   turn;

	for (turn = 0; turn < 2; turn++)
	{
		g_autofree gchar               *text = house_level (4.0, "");
		g_autoptr(LrgWorld3D)           world = load (text);
		LrgAirFlow                     *flow = lrg_air_flow_component_get_flow (lrg_air_flow_component_find (world));
		g_autoptr(LrgDestructionWorld)  destruction = lrg_destruction_world_new ();
		g_autoptr(LrgFireSystem)        fire = lrg_fire_system_new (destruction);
		const gdouble                   spark[3] = { 1.5, 0.5, 0.0 };
		const gfloat                    here[3] = { 3.0f, 1.2f, 1.2f };
		LrgAirSample                    air;
		gfloat                          hottest = 0.0f;
		guint                           most = 0;
		guint                           i;

		if (turn == 1)
		{
			lrg_entity3d_set_active (lrg_world3d_find_by_name (world, "West pane"), FALSE);
			lrg_entity3d_set_active (lrg_world3d_find_by_name (world, "East pane"), FALSE);
		}
		lrg_fire_system_set_fuel_func (fire, all_wood, NULL, NULL);
		lrg_air_flow_add_fire (flow, fire, 0.2);
		g_assert_cmpuint (lrg_fire_system_ignite (fire, spark, 0.6, 1100.0), >, 0);
		for (i = 0; i < 60 * 110; i++)
		{
			lrg_fire_system_step (fire, 1.0 / 60.0);
			lrg_world3d_fixed_update (world, 1.0f / 60.0f);
			most = MAX (most, lrg_fire_system_get_burning_count (fire));
			if (i % 60 == 0)
			{
				lrg_air_flow_sample (flow, here, &air);
				hottest = MAX (hottest, air.temperature);
			}
		}
		lrg_air_flow_sample (flow, here, &air);
		lrg_fire_system_foreach_cell (fire, add_fuel, &wood[turn]);
		g_test_message ("%s: %u cells burnt at once, %.2f cells of wood left; %.0f K at the most, now %.1f %% oxygen, %.2f g/m3 smoke, "
		                "%.0f ppm carbon monoxide", turn == 0 ? "closed" : "open", most, wood[turn], (gdouble) hottest,
		                100.0 * lrg_air_sample_get_fraction (&air, LRG_AIR_OXYGEN), 1000.0 * air.content[LRG_AIR_SOOT],
		                1e6 * lrg_air_sample_get_fraction (&air, LRG_AIR_CARBON_MONOXIDE));
		g_assert_cmpuint (most, >, 0);
		g_assert_cmpfloat (hottest, >, 330.0f);
		if (turn == 0)
		{
			/* flames get weak from 17 % down */
			g_assert_cmpfloat (lrg_air_sample_get_fraction (&air, LRG_AIR_OXYGEN), <, 0.175);
			g_assert_cmpfloat (air.content[LRG_AIR_SOOT], >, 1e-4f);
		}
	}
	/* shut in it goes out before its wood is gone */
	g_assert_cmpfloat (wood[0], >, wood[1] + 1.0);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/air-flow/draft", test_draft);
	g_test_add_func ("/air-flow/door", test_door);
	g_test_add_func ("/air-flow/followers", test_followers);
	g_test_add_func ("/air-flow/follow-component", test_follow_component);
	g_test_add_func ("/air-flow/follow-gone", test_follow_gone);
	g_test_add_func ("/air-flow/weightless", test_weightless);
	g_test_add_func ("/air-flow/jets", test_jets);
	g_test_add_func ("/air-flow/puff-push", test_puff_push);
	g_test_add_func ("/air-flow/components", test_components);
	g_test_add_func ("/air-flow/fire", test_fire);
	return g_test_run ();
}
