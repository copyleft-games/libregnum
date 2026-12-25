/* test-air-tools.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What makes the air easy to use: fans, tanks and leaks as components, saved
 * games with gusts, smoke and shards in them, two worlds that are kept in step,
 * a report that says what is wrong with a level, and slices to look at.
 */

#include <glib.h>
#include <glib/gstdio.h>
#include <raylib.h>
#include <math.h>
#include <string.h>
#include <libregnum.h>

#include "lrg-physics-check.h"

#define STEP (1.0f / 60.0f)
#define TIME_AT 12              /* bytes: where the time of a message of LrgAirNet is */

/* Two rooms of 4 x 2.5 x 4 m, a door of 1 x 2 m between them, and a pane of 1 x 1
 * m from the second to the outside.  No GUIDs: as levels are written by hand. */
static const gdouble walls[][6] = {
	{ -0.2, -0.2, -0.2, 8.4, 0.0, 4.2 }, { -0.2, 2.5, -0.2, 8.4, 2.7, 4.2 }, { -0.2, 0.0, -0.2, 0.0, 2.5, 4.2 },
	{ 0.0, 0.0, -0.2, 8.4, 2.5, 0.0 }, { 0.0, 0.0, 4.0, 8.4, 2.5, 4.2 },
	{ 4.0, 0.0, 0.0, 4.2, 2.5, 1.5 }, { 4.0, 0.0, 2.5, 4.2, 2.5, 4.0 }, { 4.0, 2.0, 1.5, 4.2, 2.5, 2.5 },
	{ 8.2, 0.0, 0.0, 8.4, 1.0, 4.0 }, { 8.2, 2.0, 0.0, 8.4, 2.5, 4.0 }, { 8.2, 1.0, 0.0, 8.4, 2.0, 1.5 }, { 8.2, 1.0, 2.5, 8.4, 2.0, 4.0 }
};

static LrgWorld3D *
make_level (const gchar *air,
            const gchar *more)
{
	GString             *s = g_string_new ("type: level\nname: tools\ndefault_view: 3d\nnodes:\n");
	g_autofree gchar    *dir = g_dir_make_tmp ("air-XXXXXX", NULL);
	g_autofree gchar    *path = g_build_filename (dir, "tools.rlevel", NULL);
	g_autoptr(LrgLevel)  level = NULL;
	g_autoptr(GError)    error = NULL;
	LrgWorld3D          *world = lrg_world3d_new ();
	guint                i;

	if (air != NULL)
		g_string_append_printf (s, "  - name: Air\n    transform: {location: [4.1, -1, 2]}\n"
		                           "    components:\n      - {type: air3d, props: {size-x: 14, size-y: 6, size-z: 10, sound: false, %s}}\n", air);
	for (i = 0; i < G_N_ELEMENTS (walls); i++)
	{
		const gdouble *w = walls[i];

		g_string_append_printf (s, "  - name: Concrete wall\n    transform: {location: [%.3f, %.3f, %.3f]}\n"
		                           "    visual: {kind: primitive, primitive: cube, params: {size_x: %.3f, size_y: %.3f, size_z: %.3f}}\n"
		                           "    physics: {body: static, shapes: [{kind: box, half_extents: [%.3f, %.3f, %.3f]}]}\n",
		                        0.5 * (w[0] + w[3]), 0.5 * (w[1] + w[4]), 0.5 * (w[2] + w[5]), w[3] - w[0], w[4] - w[1], w[5] - w[2],
		                        0.5 * (w[3] - w[0]), 0.5 * (w[4] - w[1]), 0.5 * (w[5] - w[2]));
	}
	g_string_append (s, "  - name: Pane\n    transform: {location: [8.3, 1.5, 2]}\n"
	                    "    visual: {kind: primitive, primitive: cube, params: {size_x: 0.02, size_y: 1.0, size_z: 1.0}}\n"
	                    "    physics: {body: static, shapes: [{kind: box, half_extents: [0.01, 0.5, 0.5]}]}\n"
	                    "    components:\n      - {type: air-surface3d, props: {material: glass}}\n"
	                    "      - {type: air-pane3d, props: {size-x: 0.02, size-y: 1.0, size-z: 1.0, thickness: 0.004, strength: 45, shards: 12}}\n");
	if (more != NULL)
		g_string_append (s, more);
	g_assert_true (g_file_set_contents (path, s->str, -1, NULL));
	g_string_free (s, TRUE);
	level = lrg_level_load_world3d (path, world, &error);
	g_assert_no_error (error);
	g_remove (path);
	g_rmdir (dir);
	return world;
}

static gpointer
part (LrgWorld3D  *world,
      const gchar *name,
      GType        type)
{
	LrgEntity3D  *entity = lrg_world3d_find_by_name (world, name);
	LrgComponent *c;

	g_assert_nonnull (entity);
	c = lrg_entity3d_get_component (entity, type);
	g_assert_nonnull (c);
	return c;
}

static LrgAirFlow *
flow_of (LrgWorld3D *world)
{
	LrgAirComponent *air = lrg_air_component_find (world);

	g_assert_nonnull (air);
	g_assert_true (lrg_air_component_prepare (air));
	return lrg_air_flow_component_get_flow (lrg_air_component_get_flow_component (air));
}

static void
run (LrgWorld3D *world,
     guint       steps)
{
	while (steps-- > 0)
		lrg_world3d_fixed_update (world, STEP);
}

static const gfloat first_room[3] = { 2.0f, 1.25f, 2.0f };
static const gfloat second_room[3] = { 6.0f, 1.25f, 2.0f };

static LrgAirSample
air_at (LrgWorld3D   *world,
        const gfloat *point)
{
	LrgAirSample air;

	g_assert_true (lrg_air_flow_sample (flow_of (world), point, &air));
	return air;
}

/* ==========================================================================
 * Fans, tanks, leaks
 * ========================================================================== */

/* A fan that blows into a tight house stops at its stall pressure; the other way
 * round it sucks as much.  When it is switched off nothing holds that. */
static void
test_vent (void)
{
	static const gchar *const kinds[] = { "supply", "exhaust" };
	guint                     k;

	for (k = 0; k < 2; k++)
	{
		g_autofree gchar     *more = g_strdup_printf (
			"  - name: Vent\n    transform: {location: [0.0, 1.25, 2], rotation: [0, -1.5708, 0]}\n"
			"    components:\n      - {type: air-vent3d, props: {kind: %s, flow: 0.3, pressure: 6000}}\n", kinds[k]);
		g_autoptr(LrgWorld3D) world = make_level ("quality: medium, smoke: false", more);
		gdouble               before = air_at (world, first_room).pressure;
		gdouble               over;
		LrgAirSample          jet;
		const gfloat          front[3] = { 0.6f, 1.25f, 2.0f };

		run (world, 2);
		jet = air_at (world, front);
		if (k == 0)
			physics_check ("gas", "Before the grille of 0.3 m³/s through 0.126 m²", "flow over area", "m/s", 0.3 / (G_PI * 0.04),
			               jet.velocity[0], 0.05);
		else
			g_assert_cmpfloat (jet.velocity[0], <, 0.0f);
		/* and against 60 Pa it stops */
		g_object_set (part (world, "Vent", LRG_TYPE_AIR_VENT_COMPONENT), "pressure", 60.0f, NULL);
		run (world, 300);
		over = air_at (world, first_room).pressure - before;
		physics_check ("gas", k == 0 ? "Fan into a tight house: over the outside" : "The same fan the other way", "its stall pressure", "Pa",
		               k == 0 ? 60.0 : -60.0, over, 1.0);
		g_object_set (part (world, "Vent", LRG_TYPE_AIR_VENT_COMPONENT), "running", FALSE, NULL);
		run (world, 2);
		g_assert_cmpfloat (fabsf (air_at (world, front).velocity[0]), <, 0.2f);
		/* one that stirs moves nothing out */
		g_object_set (part (world, "Vent", LRG_TYPE_AIR_VENT_COMPONENT), "running", TRUE, "kind", LRG_AIR_VENT_FAN, NULL);
		over = air_at (world, first_room).pressure;
		run (world, 60);
		g_assert_cmpfloat (air_at (world, front).velocity[0], >, 2.0f);
		g_assert_cmpfloat (fabs (air_at (world, first_room).pressure - over), <, 5.0);
	}
}

/* A bottle that stands in a room as a solid thing empties into that room and not
 * to the outside: what it had is in the house. */
static void
test_tank (void)
{
	g_autoptr(LrgWorld3D) world = make_level ("quality: medium, smoke: false",
		"  - name: Bottle\n    transform: {location: [2, 0.4, 2]}\n"
		"    visual: {kind: primitive, primitive: cylinder, params: {radius: 0.15, height: 0.8}}\n"
		"    components:\n      - {type: air-tank3d, props: {gas: helium, volume: 0.005, pressure: 2.0e+7, hole: 0.01}}\n");
	LrgAirTankComponent  *tank = part (world, "Bottle", LRG_TYPE_AIR_TANK_COMPONENT);
	LrgAirSample          full;
	LrgAirSample          now;
	gdouble               rate;
	gdouble               inside;
	gdouble               before;
	guint                 i;

	before = air_at (world, first_room).pressure;
	run (world, 5);
	g_assert_cmpfloat (lrg_air_tank_component_get_content (tank, &full), ==, 0.0);
	/* p V = m R T: 2077.1 J/(kg K) of helium */
	physics_check ("gas", "Helium in 5 l at 200 bar and 20 °C", "ideal gas", "kg", 2e7 * 0.005 / (2077.1 * 293.15),
	               0.005 * full.content[LRG_AIR_HELIUM], 0.0002);
	g_object_set (tank, "open", TRUE, NULL);
	run (world, 1);
	rate = lrg_air_tank_component_get_content (tank, &now);
	g_assert_cmpfloat (rate, >, 0.0);
	/* it is emptied for a minute and shut */
	for (i = 0; i < 3600; i++)
		run (world, 1);
	g_object_set (tank, "open", FALSE, NULL);
	run (world, 1);
	g_assert_cmpfloat (lrg_air_tank_component_get_content (tank, &now), ==, 0.0);
	g_assert_cmpfloat (now.pressure, <, 2e6);
	{
		LrgAirSample a = air_at (world, first_room);
		LrgAirSample b = air_at (world, second_room);

		g_assert_cmpfloat (a.pressure, >, before + 500.0);
		inside = 40.0 * a.content[LRG_AIR_HELIUM] + 40.8 * b.content[LRG_AIR_HELIUM];
	}
	/* the opening belongs to either room: 1 x 2 x 0.2 m of 80.4 */
	physics_check ("gas", "What left the bottle is in the two rooms", "mass is kept", "kg",
	               0.005 * (full.content[LRG_AIR_HELIUM] - now.content[LRG_AIR_HELIUM]), inside, 0.001);
	/* a property that says what is in it fills it again */
	g_object_set (tank, "pressure", 1e6f, NULL);
	run (world, 1);
	(void) lrg_air_tank_component_get_content (tank, &now);
	g_assert_cmpfloat (fabs (now.pressure / 1e6 - 1.0), <, 1e-4);
	/* that is no gas */
	g_test_expect_message (NULL, G_LOG_LEVEL_WARNING, "*no gas is called \"soot\"*");
	g_object_set (tank, "gas", "soot", NULL);
	(void) lrg_air_tank_component_get_content (tank, &now);
	g_test_assert_expected_messages ();
	g_assert_cmpfloat (now.content[LRG_AIR_OXYGEN], >, 0.0f);
}

/* What is switched off, itself or by an entity over it, stops, and goes on when it is
 * switched on again. */
static void
test_off (void)
{
	const gchar          *more =
		"  - name: Bottle\n    transform: {location: [1, 0.5, 3]}\n"
		"    components:\n      - {type: air-tank3d, props: {gas: helium, volume: 0.05, pressure: 5.0e+6, hole: 0.002, open: true}}\n"
		"  - name: Vent\n    transform: {location: [0.0, 1.25, 2], rotation: [0, -1.5708, 0]}\n"
		"    components:\n      - {type: air-vent3d, props: {kind: fan, flow: 0.3}}\n"
		"  - name: People\n    transform: {location: [2, 1.2, 1]}\n"
		"    components:\n      - {type: air-source3d, props: {species: tracer, rate: 1}}\n";
	static const struct { const gchar *name; GType (*type) (void); } things[] = {
		{ "Bottle", lrg_air_tank_component_get_type }, { "Vent", lrg_air_vent_component_get_type },
		{ "People", lrg_air_source_component_get_type }
	};
	const gfloat          front[3] = { 0.6f, 1.25f, 2.0f };
	guint                 way;

	/* the component, its entity, an entity over that */
	for (way = 0; way < 3; way++)
	{
		g_autoptr(LrgWorld3D)  world = make_level ("quality: low, smoke: false", more);
		g_autoptr(LrgEntity3D) over = lrg_entity3d_new ();
		LrgAirTankComponent   *tank = part (world, "Bottle", LRG_TYPE_AIR_TANK_COMPONENT);
		LrgAirSample           full;
		LrgAirSample           now;
		gdouble                traced;
		guint                  on;
		guint                  i;

		lrg_world3d_add_entity (world, over);
		for (i = 0; way == 2 && i < G_N_ELEMENTS (things); i++)
			g_assert_true (lrg_entity3d_set_parent (lrg_world3d_find_by_name (world, things[i].name), over, TRUE));
		run (world, 30);
		g_assert_cmpfloat (air_at (world, front).velocity[0], >, 2.0f);
		for (on = 0; on < 2; on++)
		{
			for (i = 0; i < G_N_ELEMENTS (things); i++)
			{
				LrgComponent *c = part (world, things[i].name, things[i].type ());

				if (way == 0)
					lrg_component_set_enabled (c, on);
				else
					lrg_entity3d_set_active (way == 1 ? lrg_component_get_entity (c) : over, on);
			}
			run (world, 2);
			(void) lrg_air_tank_component_get_content (tank, &full);
			traced = air_at (world, first_room).content[LRG_AIR_TRACER];
			g_assert_cmpfloat (traced, >, 0.0);
			run (world, 60);
			g_assert_cmpfloat (lrg_air_tank_component_get_content (tank, &now) > 0.0, ==, on);
			g_assert_cmpfloat (now.pressure < full.pressure, ==, on);
			g_assert_cmpfloat (now.pressure, >, 4e6);
			g_assert_cmpfloat (air_at (world, front).velocity[0] > 2.0f, ==, on);
			if (on)
				g_assert_cmpfloat (air_at (world, first_room).content[LRG_AIR_TRACER], >, traced);
			else
				g_assert_cmpfloat (air_at (world, first_room).content[LRG_AIR_TRACER], <=, traced * 1.0001);
		}
	}
}

/* A thing that finds another air while the old one is still there leaves nothing
 * behind in that. */
static void
test_other_air (void)
{
	g_autoptr(LrgWorld3D)          world = make_level ("quality: low, smoke: false",
		"  - name: Vent\n    transform: {location: [0.0, 1.25, 2], rotation: [0, -1.5708, 0]}\n"
		"    components:\n      - {type: air-vent3d, props: {kind: fan, flow: 0.3}}\n");
	g_autoptr(LrgAirFlowComponent) old = NULL;
	g_autoptr(LrgAirFlow)          flow = g_object_ref (flow_of (world));
	LrgAirFlowComponent           *other = lrg_air_flow_component_new ();
	LrgEntity3D                   *entity = lrg_entity3d_new ();
	const gfloat                   front[3] = { 0.6f, 1.25f, 2.0f };
	gfloat                         wind[3];

	run (world, 10);
	lrg_air_flow_get_velocity (front, wind, flow);
	g_assert_cmpfloat (wind[0], >, 2.0f);
	old = g_object_ref (lrg_air_component_get_flow_component (lrg_air_component_find (world)));
	g_object_set (other, "size-x", 14.0f, "size-y", 6.0f, "size-z", 10.0f, NULL);
	lrg_entity3d_add_component (entity, LRG_COMPONENT (other));
	lrg_world3d_add_entity (world, entity);
	lrg_component_set_enabled (LRG_COMPONENT (old), FALSE);
	/* a thing that finds no air looks again after half a second */
	run (world, 60);
	lrg_air_flow_step (flow, 0.0);
	lrg_air_flow_get_velocity (front, wind, flow);
	g_assert_cmpfloat (fabsf (wind[0]), <, 0.2f);
}

/* People who breathe, and the room after a quarter of an hour. */
static void
test_source (void)
{
	g_autoptr(LrgWorld3D) world = make_level ("quality: low, smoke: false",
		"  - name: People\n    transform: {location: [2, 1.2, 2]}\n"
		"    components:\n      - {type: air-source3d, props: {species: carbon-dioxide, rate: 0.1}}\n");
	const gdouble         before = air_at (world, first_room).content[LRG_AIR_CARBON_DIOXIDE];
	gdouble               a;
	gdouble               b;
	guint                 i;

	for (i = 0; i < 9000; i++)
		lrg_world3d_fixed_update (world, 0.1f);
	a = air_at (world, first_room).content[LRG_AIR_CARBON_DIOXIDE] - before;
	b = air_at (world, second_room).content[LRG_AIR_CARBON_DIOXIDE] - before;
	physics_check ("gas", "Carbon dioxide of ten people in 15 min", "0.1 g/s, mass is kept", "g", 90.0, 1e3 * (40.0 * a + 40.8 * b), 1.0);
	g_object_set (part (world, "People", LRG_TYPE_AIR_SOURCE_COMPONENT), "running", FALSE, NULL);
	run (world, 60);
	g_assert_cmpfloat (fabs (1e3 * (40.0 * (air_at (world, first_room).content[LRG_AIR_CARBON_DIOXIDE] - before)
	                                + 40.8 * (air_at (world, second_room).content[LRG_AIR_CARBON_DIOXIDE] - before)) - 90.0), <, 1.0);
}

/* They keep to the air of the level when that is made anew, and leave nothing
 * behind when they go. */
static void
test_anew (void)
{
	g_autoptr(LrgWorld3D) world = make_level ("quality: low, smoke: false",
		"  - name: Vent\n    transform: {location: [0.0, 1.25, 2], rotation: [0, -1.5708, 0]}\n"
		"    components:\n      - {type: air-vent3d, props: {kind: fan, flow: 0.3}}\n");
	const gfloat          front[3] = { 0.6f, 1.25f, 2.0f };

	/* a slow machine has the grid of another thread some steps later */
	g_object_set (lrg_air_component_find (world), "background", FALSE, NULL);
	run (world, 30);
	g_object_set (lrg_air_component_find (world), "quality", LRG_AIR_QUALITY_MEDIUM, NULL);
	run (world, 60);
	g_assert_cmpfloat (air_at (world, front).velocity[0], >, 1.0f);
	g_assert_true (lrg_world3d_remove_entity (world, lrg_world3d_find_by_name (world, "Vent")));
	run (world, 2);
	g_assert_cmpfloat (fabsf (air_at (world, front).velocity[0]), <, 0.2f);
}

/* ==========================================================================
 * Materials
 * ========================================================================== */

static void
test_words (void)
{
	g_assert_cmpstr (lrg_air_material_find_preset ("Oak door"), ==, "wood");
	g_assert_cmpstr (lrg_air_material_find_preset ("bricks_02"), ==, "brick");
	g_assert_cmpstr (lrg_air_material_find_preset ("Plaster, white"), ==, "plaster");
	g_assert_null (lrg_air_material_find_preset ("Object 17"));
	g_assert_null (lrg_air_material_find_preset (NULL));
	g_assert_null (lrg_air_material_find_preset (""));
}

/* The first level of the documentation, which has to be what the page shows;
 * and what the page says of it. */
static void
test_first_level (void)
{
	g_autofree gchar   *file = NULL;
	g_autofree gchar   *page = NULL;
	const gchar        *level;
	g_autoptr(GError)   error = NULL;
	guint               soft;

	g_assert_true (g_file_get_contents ("../examples/data/air/first.rlevel", &file, NULL, &error));
	g_assert_no_error (error);
	g_assert_true (g_file_get_contents ("../docs/modules/air/start.org", &page, NULL, &error));
	g_assert_no_error (error);
	level = strstr (file, "type: level");
	g_assert_nonnull (level);
	g_assert_nonnull (strstr (page, level));
	/* bare; with a carpet and a curtain; with something of a stuff nobody knows */
	for (soft = 0; soft < 3; soft++)
	{
		g_autoptr(LrgWorld3D)     world = lrg_world3d_new ();
		g_autoptr(LrgLevel)       loaded = lrg_level_load_world3d ("../examples/data/air/first.rlevel", world, &error);
		g_autoptr(LrgAirReport)   report = NULL;
		g_autoptr(LrgAirSnapshot) snapshot = NULL;
		guint                     bare = 0;
		guint                     unknown = 0;
		guint                     i;

		g_assert_no_error (error);
		g_object_set (lrg_air_component_find (world), "sound", FALSE, NULL);
		if (soft > 0)
		{
			LrgEntity3D *floor = lrg_world3d_find_by_name (world, "Floor");
			LrgEntity3D *wall = lrg_world3d_find_by_name (world, "Wall N");

			g_object_set (lrg_entity3d_get_component (floor, LRG_TYPE_AIR_SURFACE_COMPONENT), "material", "carpet", NULL);
			g_object_set (lrg_entity3d_get_component (wall, LRG_TYPE_AIR_SURFACE_COMPONENT), "material", soft == 1 ? "curtain" : "unobtainium", NULL);
		}
		if (soft == 2)
			g_test_expect_message (NULL, G_LOG_LEVEL_WARNING, "*Wall N*unobtainium*no material*");
		report = lrg_air_report_new (world, NULL);
		g_test_assert_expected_messages ();
		for (i = 0; i < lrg_air_report_get_n_findings (report); i++)
		{
			bare += lrg_air_report_get_finding (report, i)->kind == LRG_AIR_FINDING_BARE;
			unknown += lrg_air_report_get_finding (report, i)->kind == LRG_AIR_FINDING_UNKNOWN;
		}
		g_assert_cmpuint (unknown, ==, soft == 2 ? 1 : 0);
		if (soft < 2)
			g_assert_cmpuint (bare, ==, soft == 0 ? 1 : 0);
	}
}

static guint
check_names (LrgNode     *node,
             LrgRegistry *registry,
             const gchar *file)
{
	GPtrArray *components = lrg_node_get_components (node);
	GPtrArray *children = lrg_node_get_children (node);
	guint      n = 0;
	guint      i;

	for (i = 0; components != NULL && i < components->len; i++)
	{
		LrgComponentDesc *desc = g_ptr_array_index (components, i);
		const gchar      *type = lrg_component_desc_get_type_name (desc);
		GType             gtype = lrg_registry_lookup (registry, type);
		GObjectClass     *klass;
		GList            *keys = lrg_component_desc_get_keys (desc);
		GList            *key;

		if (gtype == G_TYPE_INVALID)
			g_error ("%s: %s: there is no %s", file, lrg_node_get_name (node), type);
		klass = g_type_class_ref (gtype);
		for (key = keys; key != NULL; key = key->next, n++)
			if (g_object_class_find_property (klass, key->data) == NULL)
				g_error ("%s: %s: %s has no property %s", file, lrg_node_get_name (node), type, (const gchar *) key->data);
		g_list_free (keys);
		g_type_class_unref (klass);
	}
	for (i = 0; children != NULL && i < children->len; i++)
		n += check_names (g_ptr_array_index (children, i), registry, file);
	return n;
}

/* The levels of the examples name nothing that is not there (any more). */
static void
test_example_levels (void)
{
	static const gchar *const files[] = {
		"air/first", "air/flat", "air/flat-furnished", "air/hall", "air/hall-furnished", "air/range", "air/showcase", "air/start",
		"air/storm", "liquid/flat", "liquid/kitchen", "liquid/pool"
	};
	LrgRegistry *registry = lrg_engine_get_registry (lrg_engine_get_default ());
	guint        n = 0;
	guint        i;

	for (i = 0; i < G_N_ELEMENTS (files); i++)
	{
		g_autoptr(LrgLevelSerializer) serializer = lrg_level_serializer_new ();
		g_autoptr(GError)             error = NULL;
		g_autofree gchar             *path = g_strdup_printf ("../examples/data/%s.rlevel", files[i]);
		g_autoptr(LrgLevel)           level = lrg_level_serializer_load_from_file (serializer, path, &error);

		g_assert_no_error (error);
		n += check_names (lrg_level_get_root (level), registry, files[i]);
	}
	g_assert_cmpuint (n, >, 100);
}

/* The project to begin with: nothing in it is wrong. */
static void
test_template (void)
{
	g_autofree gchar         *dir = g_dir_make_tmp ("air-project-XXXXXX", NULL);
	g_autofree gchar         *path = g_build_filename (dir, "levels", "main.rlevel", NULL);
	g_autoptr(LrgWorld3D)     world = lrg_world3d_new ();
	g_autoptr(LrgLevel)       level = NULL;
	g_autoptr(LrgAirReport)   report = NULL;
	g_autoptr(LrgAirSnapshot) snapshot = NULL;
	g_autoptr(GError)         error = NULL;
	guint                     rooms = 0;
	guint                     i;
	static const gchar *const made[] = { "levels/main.rlevel", "levels", "assets", "project.ryaml", "." };

	g_assert_true (lrg_project_template_instantiate ("air", dir, "Room", &error));
	g_assert_no_error (error);
	level = lrg_level_load_world3d (path, world, &error);
	g_assert_no_error (error);
	g_object_set (lrg_air_component_find (world), "sound", FALSE, NULL);
	report = lrg_air_report_new (world, NULL);
	for (i = 0; i < lrg_air_report_get_n_findings (report); i++)
		g_error ("%s", lrg_air_report_get_finding (report, i)->text);
	snapshot = lrg_air_report_ref_snapshot (report);
	for (i = 0; i < lrg_air_snapshot_get_n_rooms (snapshot); i++)
		rooms += !lrg_air_snapshot_get_room (snapshot, i)->outside;
	g_assert_cmpuint (rooms, ==, 1);
	g_assert_cmpuint (lrg_air_snapshot_get_n_openings (snapshot), ==, 1);
	g_assert_true (lrg_air_component_prepare (lrg_air_component_find (world)));
	run (world, 10);
	for (i = 0; i < G_N_ELEMENTS (made); i++)
	{
		g_autofree gchar *file = i + 1u < G_N_ELEMENTS (made) ? g_build_filename (dir, made[i], NULL) : g_strdup (dir);

		(void) g_remove (file);
	}
}

/* ==========================================================================
 * Slices
 * ========================================================================== */

static void
test_slice (void)
{
	g_autoptr(LrgWorld3D)   world = make_level ("quality: medium, smoke: false", NULL);
	LrgAirFlow             *flow = flow_of (world);
	LrgAirSample            here = air_at (world, first_room);
	LrgAirSample            more;
	g_autoptr(LrgAirState)  state = NULL;
	g_autoptr(LrgAirSlice)  slice = NULL;
	g_autoptr(LrgAirSlice)  gas = NULL;
	g_autoptr(LrgDebugDraw) draw = lrg_debug_draw_new ();
	const gfloat            min[3] = { 0.0f, 0.0f, 0.0f };
	const gfloat            max[3] = { 8.5f, 2.5f, 4.0f };
	gfloat                  low;
	gfloat                  high;
	gfloat                  v;
	gfloat                  color[3];
	guint                   w;
	guint                   h;

	/* 500 Pa more, at the height of the middle */
	lrg_air_sample_init_standard (&more, here.pressure + 500.0, 293.15, 0.5);
	g_assert_true (lrg_air_gas_fill (lrg_air_flow_get_gas (flow), here.room, &more));
	lrg_air_flow_step (flow, 0.0);
	state = lrg_air_flow_ref_state (flow);
	slice = lrg_air_slice_new (state, LRG_AIR_QUANTITY_PRESSURE, LRG_AIR_NITROGEN, min, max, 1, 1.25f, 0.1f);
	lrg_air_slice_get_size (slice, &w, &h);
	g_assert_cmpuint (w, ==, 85);
	g_assert_cmpuint (h, ==, 40);
	g_assert_true (lrg_air_slice_get_value (slice, 20, 20, &v));
	g_assert_cmpfloat (fabsf (v - 500.0f), <, 2.0f);
	g_assert_true (lrg_air_slice_get_value (slice, 60, 20, &v));
	g_assert_cmpfloat (fabsf (v), <, 2.0f);
	/* the wall between them, and beside it all */
	g_assert_false (lrg_air_slice_get_value (slice, 41, 5, &v));
	g_assert_false (lrg_air_slice_get_value (slice, 85, 5, &v));
	lrg_air_slice_get_range (slice, &low, &high);
	g_assert_cmpfloat (low, ==, -high);
	g_assert_cmpfloat (fabsf (high - 500.0f), <, 2.0f);
	g_assert_cmpstr (lrg_air_slice_get_unit (slice), ==, "Pa");
	/* above nothing is red, below it blue */
	lrg_air_slice_get_color (slice, high, color);
	g_assert_cmpfloat (color[0], >, color[2]);
	lrg_air_slice_get_color (slice, low, color);
	g_assert_cmpfloat (color[0], <, color[2]);
	lrg_air_slice_set_range (slice, -1000.0f, 1000.0f);
	lrg_air_slice_debug_draw (slice, draw, 0.5f, TRUE);
	/* rows of one colour are one box: far fewer than the 3400 points */
	g_assert_cmpuint (lrg_debug_draw_get_count (draw), >, 40);
	g_assert_cmpuint (lrg_debug_draw_get_count (draw), <, 400);

	gas = lrg_air_slice_new (state, LRG_AIR_QUANTITY_GAS, LRG_AIR_OXYGEN, min, max, 0, 2.0f, 0.1f);
	lrg_air_slice_get_size (gas, &w, &h);
	g_assert_cmpuint (w, ==, 40);
	g_assert_cmpuint (h, ==, 25);
	g_assert_true (lrg_air_slice_get_value (gas, 20, 10, &v));
	g_assert_cmpfloat (fabsf (v - 20.7f), <, 0.3f);
}

/* ==========================================================================
 * The report
 * ========================================================================== */

static const LrgAirFinding *
find_finding (LrgAirReport      *report,
              LrgAirFindingKind  kind,
              const gchar       *word)
{
	guint i;

	for (i = 0; i < lrg_air_report_get_n_findings (report); i++)
	{
		const LrgAirFinding *f = lrg_air_report_get_finding (report, i);

		if (f->kind == kind && (word == NULL || strstr (f->text, word) != NULL))
			return f;
	}
	return NULL;
}

static void
test_report (void)
{
	const gchar *things =
		"  - name: Radio\n    transform: {location: [2, 1, 2]}\n"
		"    visual: {kind: primitive, primitive: cube, params: {size_x: 0.3, size_y: 0.3, size_z: 0.3}}\n"
		"    components:\n      - {type: audio-source, props: {air-level: 70}}\n"
		"  - name: Clock\n    transform: {location: [4.1, 1, 0.5]}\n    components:\n      - {type: audio-source, props: {air-level: 40}}\n"
		"  - name: Hum\n    transform: {location: [6, 1, 2]}\n    components:\n      - {type: audio-source}\n"
		"  - name: Far\n    transform: {location: [60, 1, 2]}\n    components:\n      - {type: air-gun3d}\n"
		"  - name: Object 17\n    transform: {location: [6, 0.2, 1]}\n"
		"    visual: {kind: primitive, primitive: cube, params: {size_x: 0.3, size_y: 0.3, size_z: 0.3}}\n";
	g_autoptr(LrgWorld3D)    world = make_level ("quality: medium", things);
	g_autoptr(LrgWorld3D)    bare = make_level (NULL, things);
	g_autoptr(LrgAirReport)  report = lrg_air_report_new (world, NULL);
	g_autoptr(LrgAirReport)  none = lrg_air_report_new (bare, NULL);
	const LrgAirFinding     *f;
	gfloat                   min[3];
	gfloat                   max[3];
	guint                    guesses[4] = { 0 };
	guint                    i;

	for (i = 0; i < lrg_air_report_get_n_findings (report); i++)
		g_test_message ("%s", lrg_air_report_get_finding (report, i)->text);
	/* the clock hangs in the wall; the radio is solid itself, which is right */
	f = find_finding (report, LRG_AIR_FINDING_IN_WALL, "Clock");
	g_assert_nonnull (f);
	g_assert_true (f->serious);
	g_assert_cmpstr (f->guid, ==, lrg_entity3d_get_guid (lrg_world3d_find_by_name (world, "Clock")));
	g_assert_null (find_finding (report, LRG_AIR_FINDING_IN_WALL, "Radio"));
	g_assert_nonnull (find_finding (report, LRG_AIR_FINDING_OUTSIDE, "Far"));
	g_assert_nonnull (find_finding (report, LRG_AIR_FINDING_SILENT, "Hum"));
	/* concrete all round: Sabine says 40 / (0.02 x 72) x 0.161 = 4.5 s */
	g_assert_nonnull (find_finding (report, LRG_AIR_FINDING_BARE, NULL));
	f = find_finding (report, LRG_AIR_FINDING_UNKNOWN, NULL);
	g_assert_nonnull (f);
	g_assert_nonnull (strstr (f->text, "Object 17"));
	g_assert_null (find_finding (report, LRG_AIR_FINDING_NO_AIR, NULL));
	g_assert_null (find_finding (report, LRG_AIR_FINDING_NOT_CLOSED, NULL));
	g_assert_null (find_finding (report, LRG_AIR_FINDING_TOO_LARGE, NULL));
	/* serious ones first */
	for (i = 1; i < lrg_air_report_get_n_findings (report); i++)
		g_assert_true (lrg_air_report_get_finding (report, i - 1)->serious || !lrg_air_report_get_finding (report, i)->serious);
	g_assert_null (lrg_air_report_get_finding (report, i));

	for (i = 0; i < lrg_air_report_get_n_guesses (report); i++)
		guesses[lrg_air_report_get_guess (report, i)->kind]++;
	g_assert_cmpuint (guesses[LRG_AIR_GUESS_SAID], ==, 1);                                   /* the pane */
	g_assert_cmpuint (guesses[LRG_AIR_GUESS_NAME], ==, G_N_ELEMENTS (walls));
	g_assert_cmpuint (guesses[LRG_AIR_GUESS_NOTHING], ==, 2);                                /* radio, object */

	/* a level without air is told so, and how large it would be */
	g_assert_nonnull (find_finding (none, LRG_AIR_FINDING_NO_AIR, NULL));
	g_assert_null (find_finding (none, LRG_AIR_FINDING_OUTSIDE, NULL));
	g_assert_true (lrg_air_report_get_box (none, min, max));
	g_assert_cmpfloat (fabsf (min[0] + 1.2f) + fabsf (min[1] + 1.2f) + fabsf (max[0] - 9.4f) + fabsf (max[1] - 3.7f), <, 0.01f);
	g_assert_null (lrg_air_component_find (bare));
	g_assert_null (lrg_air_flow_component_find (bare));
}

/* What is only drawn, and people, take long to make and are no walls. */
static void
leave_out_looks (LrgNode *node)
{
	GPtrArray *components = lrg_node_get_components (node);
	GPtrArray *children = lrg_node_get_children (node);
	guint      i;

	if (lrg_node_get_visual (node) != NULL && lrg_node_visual_get_kind (lrg_node_get_visual (node)) == LRG_NODE_VISUAL_MESH_ASSET)
		lrg_node_set_visual (node, NULL);
	for (i = components != NULL ? components->len : 0; i > 0; i--)
	{
		const gchar *type = lrg_component_desc_get_type_name (g_ptr_array_index (components, i - 1u));

		if (g_str_equal (type, "person3d") || g_str_equal (type, "destructible-mesh3d"))
			lrg_node_remove_component_at (node, i - 1u);
	}
	for (i = 0; children != NULL && i < children->len; i++)
		leave_out_looks (g_ptr_array_index (children, i));
}

/* A window is closed until its pane breaks: a frame that is only drawn is a gap
 * that wind blows through, and the panes beside it never bear the storm. */
static void
test_example_windows (gconstpointer data)
{
	const gchar             *file = data;
	g_autofree gchar        *path = g_strdup_printf ("../examples/data/air/%s.rlevel", file);
	g_autoptr(LrgWorld3D)    world = lrg_world3d_new ();
	g_autoptr(GError)        error = NULL;
	g_autoptr(LrgLevelSerializer) serializer = lrg_level_serializer_new ();
	g_autoptr(LrgLevel)      level = lrg_level_serializer_load_from_file (serializer, path, &error);
	g_autoptr(GPtrArray)     panes = NULL;
	g_autoptr(LrgAirReport)  report = NULL;
	g_autoptr(LrgAirReport)  open = NULL;
	const LrgAirFinding     *f;
	LrgEntity3D             *pane;
	const gfloat             narrow[3] = { 0.85f, 0.85f, 0.85f };

	g_assert_no_error (error);
	leave_out_looks (lrg_level_get_root (level));
	g_assert_true (lrg_level_instantiate_3d_with_base_dir (level, world, NULL, "../examples/data/air", &error));
	g_assert_no_error (error);
	panes = lrg_world3d_get_components_of_type (world, LRG_TYPE_AIR_PANE_COMPONENT);
	g_assert_cmpuint (panes->len, >, 0);
	report = lrg_air_report_new (world, NULL);
	f = find_finding (report, LRG_AIR_FINDING_NOT_CLOSED, NULL);
	if (f != NULL)
		g_error ("%s: %s", file, f->text);

	/* a pane that is too small for its hole is found out */
	pane = lrg_component_get_entity (g_ptr_array_index (panes, 0));
	lrg_entity3d_set_scale (pane, narrow);
	open = lrg_air_report_new (world, NULL);
	g_assert_nonnull (find_finding (open, LRG_AIR_FINDING_NOT_CLOSED, lrg_entity3d_get_name (pane)));
}

/* A pane with a gap beside it, a second air, and a box no card takes. */
static void
test_report_more (void)
{
	g_autoptr(LrgWorld3D)     world = make_level ("quality: low",
		"  - name: Loose pane\n    transform: {location: [2, 1.2, 2]}\n"
		"    visual: {kind: primitive, primitive: cube, params: {size_x: 0.02, size_y: 1.0, size_z: 1.0}}\n"
		"    components:\n      - {type: air-pane3d, props: {size-x: 0.02, size-y: 1.0, size-z: 1.0}}\n"
		"  - name: Air again\n    components:\n      - {type: air3d, props: {quality: low}}\n");
	g_autoptr(LrgAirReport)   report = lrg_air_report_new (world, NULL);
	g_autoptr(LrgWorld3D)     empty = lrg_world3d_new ();
	g_autoptr(LrgAirReport)   nothing = lrg_air_report_new (empty, NULL);
	LrgAirRoom                room;
	gfloat                    min[3];
	gfloat                    max[3];

	g_assert_nonnull (find_finding (report, LRG_AIR_FINDING_NOT_CLOSED, "Loose pane"));
	g_assert_nonnull (find_finding (report, LRG_AIR_FINDING_TWO_AIRS, NULL));
	g_assert_cmpuint (lrg_air_report_get_n_findings (nothing), ==, 0);
	g_assert_false (lrg_air_report_get_box (nothing, min, max));

	memset (&room, 0, sizeof room);
	room.volume = 100.0f;
	room.absorption[4] = 16.1f;
	physics_check ("sound", "Reverberation of 100 m³ with 16.1 m² of absorption", "Sabine", "s", 1.0, lrg_air_room_get_reverberation (&room, 4), 1e-4);
	room.outside = TRUE;
	g_assert_cmpfloat (lrg_air_room_get_reverberation (&room, 4), ==, 0.0f);
}

/* ==========================================================================
 * Saved games
 * ========================================================================== */

static const gchar full_level[] =
	"  - name: Fire\n    transform: {location: [2, 0.4, 2]}\n    components:\n      - {type: air-smoke3d, props: {soot: 5, watts: 800}}\n"
	"  - name: Bottle\n    transform: {location: [1, 0.5, 3]}\n"
	"    components:\n      - {type: air-tank3d, props: {gas: oxygen, volume: 0.01, pressure: 5.0e+6, hole: 0.004}}\n"
	"  - name: Gun\n    transform: {location: [2, 1.4, 1], rotation: [0, -1.5708, 0]}\n    components:\n      - {type: air-gun3d}\n"
	"  - name: Charge\n    transform: {location: [30, 0, 30]}\n    components:\n      - {type: air-charge3d, props: {mass: 0.001, walls: 0, fuse: 0.2}}\n"
	"  - name: Bomb\n    transform: {location: [40, 0, 30]}\n    components:\n      - {type: air-charge3d, props: {mass: 0.001, walls: 0, fuse: 20}}\n";

static gdouble
soot_in (LrgWorld3D *world)
{
	LrgAirSmoke       *smoke = lrg_air_flow_component_get_smoke (lrg_air_flow_component_find (world));
	guint              n[3];
	g_autofree gfloat *air = NULL;
	gfloat             min[3];
	gfloat             max[3];
	gfloat             h;
	gdouble            sum = 0.0;
	guint              i;

	g_assert_nonnull (smoke);
	air = lrg_air_smoke_read (smoke, n);
	lrg_air_smoke_get_box (smoke, min, max, &h);
	for (i = 0; i < n[0] * n[1] * n[2]; i++)
		sum += air[5u * i + 4u];
	return 1e3 * sum * h * h * h;
}

static guint
count_shards (LrgWorld3D *world,
              gfloat     *out_sum)
{
	guint n = lrg_entity3d_get_n_children (lrg_world3d_get_root (world));
	guint found = 0;
	guint i;

	memset (out_sum, 0, 3 * sizeof (gfloat));
	for (i = 0; i < n; i++)
	{
		LrgEntity3D *e = lrg_entity3d_get_child (lrg_world3d_get_root (world), i);
		gfloat       p[3];

		if (g_strcmp0 (lrg_entity3d_get_name (e), "Glass shard") != 0)
			continue;
		lrg_entity3d_get_world_position (e, p);
		out_sum[0] += p[0];
		out_sum[1] += p[1];
		out_sum[2] += p[2];
		found++;
	}
	return found;
}

/* The level is loaded again from a file without GUIDs, as after a restart, and
 * goes on where it was: the same gusts, the smoke where it was, shards that lie or
 * fly, a bottle half empty, a gun with rounds missing, a charge that is gone and
 * one whose fuse burns. */
static void
test_saved (void)
{
	const gchar              *air = "quality: medium, wind-speed: 12, wind-heading: 30, seed: 77";
	g_autoptr(LrgWorld3D)     world = make_level (air, full_level);
	g_autoptr(LrgWorld3D)     again = NULL;
	g_autoptr(LrgSaveContext) context = NULL;
	g_autoptr(LrgSaveContext) from = NULL;
	g_autoptr(GError)         error = NULL;
	g_autofree gchar         *text = NULL;
	LrgAirSample              a;
	LrgAirSample              b;
	gfloat                    sum[2][3];
	gfloat                    wind[2][3];
	const gfloat              out[3] = { 20.0f, 9.0f, 15.0f };
	gdouble                   soot;
	guint                     n;
	guint                     i;

	(void) flow_of (world);
	lrg_air_component_set_offline (lrg_air_component_find (world), TRUE);
	g_object_set (part (world, "Bottle", LRG_TYPE_AIR_TANK_COMPONENT), "open", TRUE, NULL);
	run (world, 90);
	lrg_air_pane_component_break (part (world, "Pane", LRG_TYPE_AIR_PANE_COMPONENT));
	g_assert_true (lrg_air_gun_component_fire (part (world, "Gun", LRG_TYPE_AIR_GUN_COMPONENT), 3, 0.05));
	run (world, 12);
	soot = soot_in (world);
	g_assert_cmpfloat (soot, >, 2.0);
	n = count_shards (world, sum[0]);
	g_assert_cmpuint (n, ==, 12);

	context = lrg_save_context_new_for_save ();
	g_assert_true (lrg_saveable_save (LRG_SAVEABLE (lrg_air_component_find (world)), context, &error));
	g_assert_no_error (error);
	text = lrg_save_context_to_string (context, &error);
	g_assert_no_error (error);
	g_test_message ("%.0f kB, from the %s", (gdouble) strlen (text) / 1024.0,
	                lrg_air_smoke_get_backend (lrg_air_flow_component_get_smoke (lrg_air_flow_component_find (world))) == LRG_AIR_BACKEND_GPU
	                ? "card" : "processor");

	again = make_level (air, full_level);
	(void) flow_of (again);
	lrg_air_component_set_offline (lrg_air_component_find (again), TRUE);
	/* it is found although nothing has the GUID it had */
	g_assert_cmpstr (lrg_saveable_get_save_id (LRG_SAVEABLE (lrg_air_component_find (again))), ==,
	                 lrg_saveable_get_save_id (LRG_SAVEABLE (lrg_air_component_find (world))));
	g_assert_cmpstr (lrg_entity3d_get_guid (lrg_world3d_find_by_name (again, "Pane")), !=,
	                 lrg_entity3d_get_guid (lrg_world3d_find_by_name (world, "Pane")));
	from = lrg_save_context_new_for_load (text, &error);
	g_assert_no_error (error);
	g_assert_true (lrg_saveable_load (LRG_SAVEABLE (lrg_air_component_find (again)), from, &error));
	g_assert_no_error (error);

	/* smoke: as much of it, and in the same cells */
	g_assert_cmpfloat (fabs (soot_in (again) / soot - 1.0), <, 0.005);
	{
		guint              cells[3];
		g_autofree gfloat *one = lrg_air_smoke_read (lrg_air_flow_component_get_smoke (lrg_air_flow_component_find (world)), cells);
		g_autofree gfloat *two = lrg_air_smoke_read (lrg_air_flow_component_get_smoke (lrg_air_flow_component_find (again)), cells);
		gdouble            apart = 0.0;
		gdouble            all = 0.0;

		for (i = 0; i < cells[0] * cells[1] * cells[2]; i++)
		{
			apart += fabs ((gdouble) one[5u * i + 4u] - two[5u * i + 4u]);
			all += one[5u * i + 4u];
		}
		g_assert_cmpfloat (apart / all, <, 0.005);
	}
	/* shards: each where it was, on its way as before */
	g_assert_cmpuint (count_shards (again, sum[1]), ==, 12);
	g_assert_cmpfloat (fabsf (sum[0][0] - sum[1][0]) + fabsf (sum[0][1] - sum[1][1]) + fabsf (sum[0][2] - sum[1][2]), <, 0.01f);
	g_assert_false (lrg_entity3d_get_active (lrg_world3d_find_by_name (again, "Pane")));
	/* things */
	(void) lrg_air_tank_component_get_content (part (world, "Bottle", LRG_TYPE_AIR_TANK_COMPONENT), &a);
	(void) lrg_air_tank_component_get_content (part (again, "Bottle", LRG_TYPE_AIR_TANK_COMPONENT), &b);
	g_assert_cmpfloat (a.pressure, <, 4.9e6);
	g_assert_cmpfloat (fabs (b.pressure / a.pressure - 1.0), <, 1e-5);
	g_assert_cmpuint (lrg_air_gun_component_get_rounds (part (again, "Gun", LRG_TYPE_AIR_GUN_COMPONENT)), ==,
	                  lrg_air_gun_component_get_rounds (part (world, "Gun", LRG_TYPE_AIR_GUN_COMPONENT)));
	g_assert_false (lrg_air_charge_component_detonate (part (again, "Charge", LRG_TYPE_AIR_CHARGE_COMPONENT), 0.0));
	g_assert_false (lrg_entity3d_get_visible (lrg_world3d_find_by_name (again, "Charge")));

	/* and both go on alike */
	run (world, 30);
	run (again, 30);
	lrg_air_flow_get_velocity (out, wind[0], flow_of (world));
	lrg_air_flow_get_velocity (out, wind[1], flow_of (again));
	g_test_message ("wind %.3f %.3f %.3f and %.3f %.3f %.3f", (gdouble) wind[0][0], (gdouble) wind[0][1], (gdouble) wind[0][2],
	                (gdouble) wind[1][0], (gdouble) wind[1][1], (gdouble) wind[1][2]);
	for (i = 0; i < 3; i++)
		g_assert_cmpfloat (fabsf (wind[0][i] - wind[1][i]), <, 0.02f);
	(void) count_shards (world, sum[0]);
	(void) count_shards (again, sum[1]);
	g_test_message ("half a second later shards are %.3f m apart in the mean", hypot (sum[0][0] - sum[1][0], sum[0][2] - sum[1][2]) / 12.0);
	g_assert_cmpfloat (hypot (sum[0][0] - sum[1][0], sum[0][2] - sum[1][2]) / 12.0, <, 0.1);
	/* the bomb had 20 s less 1.7 */
	run (again, (guint) ((20.0 - 102.0 / 60.0) * 60.0) - 30u - 3u);
	g_assert_true (lrg_entity3d_get_visible (lrg_world3d_find_by_name (again, "Bomb")));
	run (again, 6);
	g_assert_false (lrg_entity3d_get_visible (lrg_world3d_find_by_name (again, "Bomb")));
}

/* A room whose air has layers is saved with them: what hung under the ceiling and
 * what lay on the floor is there when the game goes on, in another process too. */
static void
test_saved_layers (void)
{
	g_autoptr(LrgWorld3D)     world = make_level ("quality: medium, seed: 5", full_level);
	g_autoptr(LrgWorld3D)     again = NULL;
	g_autoptr(LrgSaveContext) context = lrg_save_context_new_for_save ();
	g_autoptr(LrgSaveContext) from = NULL;
	g_autoptr(GError)         error = NULL;
	g_autofree gchar         *text = NULL;
	const gfloat              low[3] = { 1.0f, 0.2f, 1.0f };
	const gfloat              high[3] = { 1.0f, 2.2f, 1.0f };
	LrgAirSample              was[2];
	LrgAirSample              is[2];
	LrgAirFlow               *flow;
	guint                     i;

	flow = flow_of (world);
	g_object_set (lrg_air_flow_component_find (world), "layers", TRUE, NULL);
	run (world, 2);
	g_assert_nonnull (lrg_air_flow_get_layers (flow));
	g_assert_true (lrg_air_flow_sample (flow, low, &was[0]));
	g_assert_cmpuint (was[0].room, !=, 0);
	lrg_air_layers_heat (lrg_air_flow_get_layers (flow), was[0].room, 0.2, 2e6);
	(void) lrg_air_layers_release (lrg_air_flow_get_layers (flow), was[0].room, 0.2, LRG_AIR_PROPANE, 0.4, 293.15);
	run (world, 30);
	g_assert_true (lrg_saveable_save (LRG_SAVEABLE (lrg_air_component_find (world)), context, &error));
	g_assert_no_error (error);
	text = lrg_save_context_to_string (context, &error);
	g_assert_no_error (error);
	(void) lrg_air_flow_sample (flow, low, &was[0]);
	(void) lrg_air_flow_sample (flow, high, &was[1]);

	again = make_level ("quality: medium, seed: 5", full_level);
	flow = flow_of (again);
	g_object_set (lrg_air_flow_component_find (again), "layers", TRUE, NULL);
	run (again, 1);
	from = lrg_save_context_new_for_load (text, &error);
	g_assert_no_error (error);
	g_assert_true (lrg_saveable_load (LRG_SAVEABLE (lrg_air_component_find (again)), from, &error));
	g_assert_no_error (error);
	(void) lrg_air_flow_sample (flow, low, &is[0]);
	(void) lrg_air_flow_sample (flow, high, &is[1]);
	for (i = 0; i < 2; i++)
	{
		g_test_message ("%s: %.1f C and %.4f kg/m3 of propane; loaded %.1f and %.4f", i == 0 ? "floor" : "ceiling",
		                (gdouble) was[i].temperature - 273.15, (gdouble) was[i].content[LRG_AIR_PROPANE],
		                (gdouble) is[i].temperature - 273.15, (gdouble) is[i].content[LRG_AIR_PROPANE]);
		g_assert_cmpfloat (fabsf (is[i].temperature - was[i].temperature), <, 0.5f);
		g_assert_cmpfloat (fabsf (is[i].content[LRG_AIR_PROPANE] - was[i].content[LRG_AIR_PROPANE]), <, 2e-4f);
	}
	g_assert_cmpfloat (was[1].temperature, >, was[0].temperature + 10.0f);
	g_assert_cmpfloat (was[0].content[LRG_AIR_PROPANE], >, 1.5f * was[1].content[LRG_AIR_PROPANE]);
}

static gchar *
save_of (LrgWorld3D *world)
{
	g_autoptr(LrgSaveContext) context = lrg_save_context_new_for_save ();
	g_autoptr(GError)         error = NULL;
	gchar                    *text;

	g_assert_true (lrg_saveable_save (LRG_SAVEABLE (lrg_air_component_find (world)), context, &error));
	g_assert_no_error (error);
	text = lrg_save_context_to_string (context, &error);
	g_assert_no_error (error);
	return text;
}

static void
load_into (LrgWorld3D  *world,
           const gchar *text)
{
	g_autoptr(GError)         error = NULL;
	g_autoptr(LrgSaveContext) context = lrg_save_context_new_for_load (text, &error);

	g_assert_no_error (error);
	g_assert_true (lrg_saveable_load (LRG_SAVEABLE (lrg_air_component_find (world)), context, &error));
	g_assert_no_error (error);
}

/* The level, with a pane that no heat breaks. */
static LrgWorld3D *
make_oven (void)
{
	LrgWorld3D *world = make_level ("quality: low, smoke: false, seed: 5", NULL);

	g_object_set (part (world, "Pane", LRG_TYPE_AIR_PANE_COMPONENT), "strength", 1e4, NULL);
	return world;
}

/* How warm every wall is, as a saved game has it. */
static gchar *
walls_of (LrgWorld3D *world)
{
	g_autofree gchar         *text = save_of (world);
	g_autoptr(LrgSaveContext) context = lrg_save_context_new_for_load (text, NULL);

	return g_strdup (lrg_save_context_read_string (context, "walls", ""));
}

static gdouble
kelvin_in (LrgWorld3D *world)
{
	const gfloat at[3] = { 1.0f, 1.2f, 1.0f };
	LrgAirSample air;

	g_assert_true (lrg_air_flow_sample (flow_of (world), at, &air));
	return air.temperature;
}

/* After a fire the air is hot and the concrete is not, and that is what cools it: so it
 * does in a saved game and with another quality. */
static void
test_saved_walls (void)
{
	g_autoptr(LrgWorld3D)   world = make_oven ();
	g_autoptr(LrgWorld3D)   again = NULL;
	g_autoptr(LrgWorld3D)   other = NULL;
	g_autofree gchar       *text = NULL;
	g_autofree gchar       *warm = NULL;
	g_autofree gchar       *same = NULL;
	const gfloat            at[3] = { 1.0f, 1.2f, 1.0f };
	LrgAirSample            sample;
	gdouble                 hot;
	gdouble                 later;
	guint                   i;

	(void) flow_of (world);
	run (world, 2);
	g_assert_true (lrg_air_flow_sample (flow_of (world), at, &sample));
	/* 200 kW for ten seconds */
	for (i = 0; i < 600; i++)
	{
		(void) lrg_air_gas_heat (lrg_air_flow_get_gas (flow_of (world)), sample.room, 2e5 / 60.0);
		run (world, 1);
	}
	hot = kelvin_in (world);
	text = save_of (world);
	again = make_oven ();
	load_into (again, text);
	g_assert_cmpfloat (fabs (kelvin_in (again) - hot), <, 1.0);
	warm = walls_of (world);
	same = walls_of (again);
	g_assert_cmpstr (warm, !=, "");
	g_assert_cmpstr (warm, ==, same);
	/* another quality makes other air, with the same walls */
	other = make_oven ();
	load_into (other, text);
	g_object_set (lrg_air_component_find (other), "quality", LRG_AIR_QUALITY_MEDIUM, NULL);
	/* not some steps later than the others */
	g_assert_true (lrg_air_component_prepare (lrg_air_component_find (other)));
	run (world, 1200);
	run (again, 1200);
	run (other, 1200);
	later = kelvin_in (world);
	g_test_message ("%.1f K, 20 s later %.1f K; loaded %.1f K, with another quality %.1f K", hot, later, kelvin_in (again), kelvin_in (other));
	g_assert_cmpfloat (hot - later, >, 10.0);
	g_assert_cmpfloat (fabs (kelvin_in (again) - later), <, 0.1);
	g_assert_cmpfloat (fabs (kelvin_in (other) - later), <, 0.15 * (hot - later));

	/* walls that somebody damaged stay as the level has them */
	{
		g_auto(GStrv)         parts = g_strsplit (text, "walls: '0 0 ", 2);
		g_autofree gchar     *damaged = NULL;
		g_autofree gchar     *has = NULL;
		g_autoptr(LrgWorld3D) cold = make_oven ();

		g_assert_cmpuint (g_strv_length (parts), ==, 2);
		damaged = g_strconcat (parts[0], "walls: '0 nan ", parts[1], NULL);
		load_into (cold, damaged);
		g_assert_cmpfloat (fabs (kelvin_in (cold) - hot), <, 1.0);
		has = walls_of (cold);
		g_assert_cmpstr (has, !=, warm);
		g_assert_null (strstr (has, "nan"));
	}
}

/* Somebody who joins a game gets walls as warm as those of the host. */
static void
test_guest_walls (void)
{
	g_autoptr(LrgWorld3D) host = make_oven ();
	g_autoptr(LrgWorld3D) guest = make_oven ();
	g_autoptr(LrgAirNet)  from = lrg_air_net_new (host, TRUE);
	g_autoptr(LrgAirNet)  to = lrg_air_net_new (guest, FALSE);
	g_autoptr(GBytes)     state = NULL;
	g_autoptr(GError)     error = NULL;
	g_autofree gchar     *warm = NULL;
	g_autofree gchar     *cold = NULL;
	g_autofree gchar     *same = NULL;
	const gfloat          at[3] = { 1.0f, 1.2f, 1.0f };
	LrgAirSample          sample;
	guint                 i;

	(void) flow_of (host);
	(void) flow_of (guest);
	run (host, 2);
	run (guest, 2);
	g_assert_true (lrg_air_flow_sample (flow_of (host), at, &sample));
	for (i = 0; i < 300; i++)
	{
		(void) lrg_air_gas_heat (lrg_air_flow_get_gas (flow_of (host)), sample.room, 2e5 / 60.0);
		run (host, 1);
	}
	warm = walls_of (host);
	cold = walls_of (guest);
	g_assert_cmpstr (warm, !=, "");
	g_assert_cmpstr (warm, !=, cold);
	state = lrg_air_net_make_state (from, TRUE);
	g_assert_true (lrg_air_net_apply (to, state, &error));
	g_assert_no_error (error);
	same = walls_of (guest);
	g_assert_cmpstr (warm, ==, same);
	run (host, 600);
	run (guest, 600);
	g_assert_cmpfloat (fabs (kelvin_in (host) - kelvin_in (guest)), <, 0.1);
}

/* A charge that was put out stays out in the saved game, and one that burns goes on:
 * also in a level that has not taken a step. */
static void
test_saved_charges (void)
{
	const gchar           *nodes =
		"  - name: Out\n    transform: {location: [30, 0, 30]}\n    components:\n      - {type: air-charge3d, props: {mass: 0.001, walls: 0, fuse: 0.5}}\n"
		"  - name: Burning\n    transform: {location: [40, 0, 30]}\n    components:\n      - {type: air-charge3d, props: {mass: 0.001, walls: 0, fuse: 1}}\n";
	g_autoptr(LrgWorld3D)  world = make_level ("quality: low, smoke: false", nodes);
	g_autofree gchar      *text = NULL;
	guint                  i;

	(void) flow_of (world);
	run (world, 10);
	g_object_set (part (world, "Out", LRG_TYPE_AIR_CHARGE_COMPONENT), "lit", FALSE, NULL);
	run (world, 5);
	text = save_of (world);
	for (i = 0; i < 3; i++)
	{
		g_autoptr(LrgWorld3D) again = make_level ("quality: low, smoke: false", nodes);
		gboolean              lit;

		if (i == 1)
			run (again, 1);
		load_into (again, text);
		/* and saved again before it goes on */
		if (i == 2)
		{
			g_autofree gchar *twice = save_of (again);

			g_clear_object (&again);
			again = make_level ("quality: low, smoke: false", nodes);
			load_into (again, twice);
		}
		run (again, 30);
		g_assert_true (lrg_entity3d_get_visible (lrg_world3d_find_by_name (again, "Burning")));
		run (again, 60);
		g_assert_false (lrg_entity3d_get_visible (lrg_world3d_find_by_name (again, "Burning")));
		g_assert_true (lrg_entity3d_get_visible (lrg_world3d_find_by_name (again, "Out")));
		g_object_get (part (again, "Out", LRG_TYPE_AIR_CHARGE_COMPONENT), "lit", &lit, NULL);
		g_assert_false (lit);
		/* it can still be lit */
		g_object_set (part (again, "Out", LRG_TYPE_AIR_CHARGE_COMPONENT), "lit", TRUE, NULL);
		run (again, 40);
		g_assert_false (lrg_entity3d_get_visible (lrg_world3d_find_by_name (again, "Out")));
	}
}

/* A level says "lit" and "fuse" in any order. */
static void
test_lit_first (void)
{
	g_autoptr(LrgWorld3D)  world = make_level ("quality: low, smoke: false",
		"  - name: First\n    transform: {location: [30, 0, 30]}\n    components:\n      - {type: air-charge3d, props: {lit: true, fuse: 0.5, mass: 0.001, walls: 0}}\n"
		"  - name: Last\n    transform: {location: [40, 0, 30]}\n    components:\n      - {type: air-charge3d, props: {fuse: 0.5, lit: true, mass: 0.001, walls: 0}}\n"
		"  - name: Called\n    transform: {location: [50, 0, 30]}\n    components:\n      - {type: air-charge3d, props: {mass: 0.001, walls: 0}}\n");
	LrgAirChargeComponent *called = part (world, "Called", LRG_TYPE_AIR_CHARGE_COMPONENT);

	/* what a game says itself is not the fuse of the level */
	g_assert_true (lrg_air_charge_component_detonate (called, 0.1));
	g_object_set (called, "fuse", 5.0, NULL);
	run (world, 20);
	g_assert_true (lrg_entity3d_get_visible (lrg_world3d_find_by_name (world, "First")));
	g_assert_true (lrg_entity3d_get_visible (lrg_world3d_find_by_name (world, "Last")));
	g_assert_false (lrg_entity3d_get_visible (lrg_world3d_find_by_name (world, "Called")));
	run (world, 20);
	g_assert_false (lrg_entity3d_get_visible (lrg_world3d_find_by_name (world, "First")));
	g_assert_false (lrg_entity3d_get_visible (lrg_world3d_find_by_name (world, "Last")));
}

/* A file that somebody changed is no reason to stop, and another quality has
 * other cells for the same smoke. */
static void
test_saved_otherwise (void)
{
	g_autoptr(LrgWorld3D)     world = make_level ("quality: medium", full_level);
	g_autoptr(LrgWorld3D)     fine = NULL;
	g_autoptr(LrgSaveContext) context = lrg_save_context_new_for_save ();
	g_autoptr(LrgSaveContext) from = NULL;
	g_autoptr(LrgSaveContext) bad = NULL;
	g_autoptr(GError)         error = NULL;
	g_autofree gchar         *text = NULL;
	gdouble                   soot;

	(void) flow_of (world);
	run (world, 60);
	soot = soot_in (world);
	g_assert_true (lrg_saveable_save (LRG_SAVEABLE (lrg_air_component_find (world)), context, &error));
	text = lrg_save_context_to_string (context, &error);
	g_assert_no_error (error);

	fine = make_level ("quality: high", full_level);
	(void) flow_of (fine);
	from = lrg_save_context_new_for_load (text, &error);
	g_assert_true (lrg_saveable_load (LRG_SAVEABLE (lrg_air_component_find (fine)), from, &error));
	g_test_message ("%.3f g in cells of 25 cm, %.3f in 12.5", soot, soot_in (fine));
	g_assert_cmpfloat (fabs (soot_in (fine) / soot - 1.0), <, 0.1);

	/* what is no smoke changes nothing */
	bad = lrg_save_context_new_for_save ();
	lrg_save_context_write_string (bad, "smoke", "eNoDAAAAAAE=");
	lrg_save_context_write_uint (bad, "rooms", 4000000000u);
	lrg_save_context_write_string (bad, "room-0", "1 1 1 nan 3");
	g_free (text);
	text = lrg_save_context_to_string (bad, &error);
	g_assert_no_error (error);
	g_clear_object (&from);
	from = lrg_save_context_new_for_load (text, &error);
	soot = soot_in (fine);
	g_test_expect_message (NULL, G_LOG_LEVEL_WARNING, "*smoke of a saved game*");
	g_assert_true (lrg_saveable_load (LRG_SAVEABLE (lrg_air_component_find (fine)), from, &error));
	g_test_assert_expected_messages ();
	g_assert_cmpfloat (soot_in (fine), ==, soot);
	run (fine, 5);
}

/* ==========================================================================
 * Two worlds
 * ========================================================================== */

static const gchar shared_level[] =
	"  - name: Gun\n    transform: {location: [5, 1.5, 2], rotation: [0, -1.5708, 0]}\n    components:\n      - {type: air-gun3d, props: {spread: 1}}\n"
	"  - name: Bottle\n    transform: {location: [1, 0.5, 3]}\n"
	"    components:\n      - {type: air-tank3d, props: {gas: carbon-dioxide, volume: 0.05, pressure: 5.0e+6, hole: 0.01}}\n"
	"  - name: Vent\n    transform: {location: [0.0, 1.25, 2], rotation: [0, -1.5708, 0]}\n"
	"    components:\n      - {type: air-vent3d, props: {kind: supply, flow: 0.3, pressure: 60, running: false}}\n"
	"  - name: Charge\n    transform: {location: [2, 0, 1]}\n    components:\n      - {type: air-charge3d, props: {mass: 0.002, damage: 0}}\n";

typedef struct
{
	guint   n;
	gdouble time;          /* sums */
	gdouble sound;
	gdouble place;
	gdouble first;
} Heard;

static void
on_pulse (LrgAirSoundBus *bus,
          LrgAirPulse    *pulse,
          Heard          *heard)
{
	guint         n;
	const gfloat *samples = lrg_air_pulse_get_samples (pulse, &n);
	gfloat        at[3];
	guint         i;

	lrg_air_pulse_get_position (pulse, at);
	/* what happens in one step may come in another order */
	heard->first = heard->n++ == 0 ? lrg_air_pulse_get_time (pulse) : MIN (heard->first, lrg_air_pulse_get_time (pulse));
	heard->time += lrg_air_pulse_get_time (pulse);
	heard->place += at[0] + 3.0 * at[1] + 7.0 * at[2];
	for (i = 0; i < n; i++)
		heard->sound += fabs (samples[i]);
}

/* The host shoots a pane out, opens a bottle, starts a fan, turns the wind and
 * sets off a charge; the guest hears of it by messages only.  Both have the same
 * sounds, shards, gas and gusts afterwards. */
static void
test_two_worlds (void)
{
	const gchar            *air = "quality: low, wind-speed: 8, seed: 5";
	g_autoptr(LrgWorld3D)   host = make_level (air, shared_level);
	g_autoptr(LrgWorld3D)   guest = make_level (air, shared_level);
	g_autoptr(LrgWorld3D)   late = NULL;
	g_autoptr(LrgAirNet)    from = lrg_air_net_new (host, TRUE);
	g_autoptr(LrgAirNet)    to = lrg_air_net_new (guest, FALSE);
	g_autoptr(LrgAirNet)    to_late = NULL;
	g_autoptr(GError)       error = NULL;
	Heard                   heard[2];
	gfloat                  sum[3][3];
	gfloat                  wind[2][3];
	const gfloat            out[3] = { 20.0f, 9.0f, 15.0f };
	gsize                   bytes = 0;
	guint                   i;
	guint                   k;

	memset (heard, 0, sizeof heard);
	g_object_set (to, "shared-clock", TRUE, NULL);
	(void) flow_of (host);
	(void) flow_of (guest);
	lrg_air_component_set_offline (lrg_air_component_find (host), TRUE);
	lrg_air_component_set_offline (lrg_air_component_find (guest), TRUE);
	g_signal_connect (lrg_air_sound_bus_get (host), "sound", G_CALLBACK (on_pulse), &heard[0]);
	g_signal_connect (lrg_air_sound_bus_get (guest), "sound", G_CALLBACK (on_pulse), &heard[1]);
	g_assert_true (lrg_air_net_is_host (from));
	g_assert_false (lrg_air_net_is_host (to));

	/* a guest decides nothing */
	g_assert_false (lrg_air_gun_component_fire (part (guest, "Gun", LRG_TYPE_AIR_GUN_COMPONENT), 1, 0.0));
	g_assert_false (lrg_air_charge_component_detonate (part (guest, "Charge", LRG_TYPE_AIR_CHARGE_COMPONENT), 0.0));
	lrg_air_pane_component_break (part (guest, "Pane", LRG_TYPE_AIR_PANE_COMPONENT));
	g_assert_true (lrg_entity3d_get_active (lrg_world3d_find_by_name (guest, "Pane")));

	for (i = 0; i < 240; i++)
	{
		g_autoptr(GBytes) message = NULL;

		if (i == 20)
			g_object_set (part (host, "Bottle", LRG_TYPE_AIR_TANK_COMPONENT), "open", TRUE, NULL);
		if (i == 40)
			g_assert_true (lrg_air_gun_component_fire (part (host, "Gun", LRG_TYPE_AIR_GUN_COMPONENT), 4, 0.1));
		if (i == 80)
			g_object_set (part (host, "Vent", LRG_TYPE_AIR_VENT_COMPONENT), "running", TRUE, NULL);
		if (i == 100)
			g_object_set (lrg_air_component_find (host), "wind-speed", 14.0f, "wind-heading", 70.0f, NULL);
		if (i == 120)
			g_assert_true (lrg_air_charge_component_detonate (part (host, "Charge", LRG_TYPE_AIR_CHARGE_COMPONENT), 0.0));
		lrg_world3d_fixed_update (host, STEP);
		message = lrg_air_net_take_events (from);
		if (message != NULL)
		{
			bytes += g_bytes_get_size (message);
			g_assert_true (lrg_air_net_apply (to, message, &error));
			g_assert_no_error (error);
		}
		/* now and then how things are */
		if (i % 60 == 59)
		{
			g_autoptr(GBytes) state = lrg_air_net_make_state (from, FALSE);

			bytes += g_bytes_get_size (state);
			g_assert_true (lrg_air_net_apply (to, state, &error));
			g_assert_no_error (error);
		}
		lrg_world3d_fixed_update (guest, STEP);
		/* the shards fly alike.  Once they hit things the order of the contacts
		 * differs, and they part by centimetres in a second. */
		if (i == 60 || i == 100)
		{
			g_assert_cmpuint (count_shards (host, sum[0]), ==, 12);
			g_assert_cmpuint (count_shards (guest, sum[1]), ==, 12);
			for (k = 0; k < 3; k++)
				g_assert_cmpfloat (fabsf (sum[0][k] - sum[1][k]) / 12.0f, <, i == 60 ? 0.001f : 0.1f);
		}
	}
	g_test_message ("%.1f kB in 4 s; %u and %u sounds", (gdouble) bytes / 1024.0, heard[0].n, heard[1].n);
	g_assert_cmpuint (bytes, <, 16384);

	/* the same sounds at the same time in the same place */
	g_assert_cmpuint (heard[0].n, >, 10);
	g_assert_cmpuint (heard[0].n, ==, heard[1].n);
	g_assert_cmpfloat (fabs (heard[0].first - heard[1].first), <, 1e-9);
	g_assert_cmpfloat (fabs (heard[0].time - heard[1].time), <, 1e-3);
	g_assert_cmpfloat (fabs (heard[0].sound / heard[1].sound - 1.0), <, 1e-3);
	g_assert_cmpfloat (fabs (heard[0].place / heard[1].place - 1.0), <, 1e-3);
	/* the same gas */
	{
		LrgAirSample a = air_at (host, first_room);
		LrgAirSample b = air_at (guest, first_room);

		g_test_message ("carbon dioxide %.5f and %.5f kg/m3", (gdouble) a.content[LRG_AIR_CARBON_DIOXIDE],
		                (gdouble) b.content[LRG_AIR_CARBON_DIOXIDE]);
		g_assert_cmpfloat (a.content[LRG_AIR_CARBON_DIOXIDE], >, 0.005f);
		g_assert_cmpfloat (fabsf (a.content[LRG_AIR_CARBON_DIOXIDE] / b.content[LRG_AIR_CARBON_DIOXIDE] - 1.0f), <, 0.02f);
		/* the window is out: gusts of 14 m/s press with 120 Pa, and the last state
		 * was a step ahead */
		g_assert_cmpfloat (fabs (a.pressure - b.pressure), <, 6.0);
		g_assert_cmpfloat (fabsf (a.temperature - b.temperature), <, 0.1f);
	}
	/* the same gusts */
	lrg_air_flow_get_velocity (out, wind[0], flow_of (host));
	lrg_air_flow_get_velocity (out, wind[1], flow_of (guest));
	for (k = 0; k < 3; k++)
		g_assert_cmpfloat (fabsf (wind[0][k] - wind[1][k]), <, 0.02f);
	g_assert_cmpuint (lrg_air_gun_component_get_rounds (part (host, "Gun", LRG_TYPE_AIR_GUN_COMPONENT)), ==,
	                  lrg_air_gun_component_get_rounds (part (guest, "Gun", LRG_TYPE_AIR_GUN_COMPONENT)));
	g_assert_false (lrg_entity3d_get_visible (lrg_world3d_find_by_name (guest, "Charge")));

	/* somebody who comes late finds the pane broken and hears nothing of it */
	late = make_level (air, shared_level);
	to_late = lrg_air_net_new (late, FALSE);
	memset (&heard[1], 0, sizeof heard[1]);
	g_signal_connect (lrg_air_sound_bus_get (late), "sound", G_CALLBACK (on_pulse), &heard[1]);
	(void) flow_of (late);
	{
		g_autoptr(GBytes) state = lrg_air_net_make_state (from, TRUE);

		g_assert_true (lrg_air_net_apply (to_late, state, &error));
		g_assert_no_error (error);
	}
	run (late, 2);
	g_assert_false (lrg_entity3d_get_active (lrg_world3d_find_by_name (late, "Pane")));
	g_assert_false (lrg_entity3d_get_visible (lrg_world3d_find_by_name (late, "Charge")));
	g_assert_cmpuint (heard[1].n, ==, 0);
	g_assert_cmpuint (count_shards (late, sum[2]), ==, 0);
	{
		gboolean running;

		g_object_get (part (late, "Vent", LRG_TYPE_AIR_VENT_COMPONENT), "running", &running, NULL);
		g_assert_true (running);
	}
	/* without its net it is a level of its own again */
	g_clear_object (&to_late);
	g_assert_true (lrg_air_gun_component_fire (part (late, "Gun", LRG_TYPE_AIR_GUN_COMPONENT), 1, 0.0));
}

static void
on_shot (LrgAirGunComponent *gun,
         guint               number,
         gdouble             time,
         GArray             *shots)
{
	g_array_append_val (shots, time);
}

/* Messages that take now more and now less time: shots keep their distance. */
static void
test_jitter (void)
{
	static const guint    lag[] = { 2, 4, 1, 3, 4, 2, 1, 4 };        /* steps */
	const gchar          *air = "quality: low, smoke: false";
	g_autoptr(LrgWorld3D) host = make_level (air, shared_level);
	g_autoptr(LrgWorld3D) guest = make_level (air, shared_level);
	g_autoptr(LrgAirNet)  from = lrg_air_net_new (host, TRUE);
	g_autoptr(LrgAirNet)  to = lrg_air_net_new (guest, FALSE);
	g_autoptr(GArray)     shots = g_array_new (FALSE, FALSE, sizeof (gdouble));
	GPtrArray            *way[80];
	guint                 sent = 0;
	guint                 i;

	(void) flow_of (host);
	(void) flow_of (guest);
	/* the clocks have nothing to do with each other */
	run (guest, 123);
	g_object_set (to, "delay", 0.1, NULL);
	g_signal_connect (part (guest, "Gun", LRG_TYPE_AIR_GUN_COMPONENT), "shot", G_CALLBACK (on_shot), shots);
	for (i = 0; i < G_N_ELEMENTS (way); i++)
		way[i] = g_ptr_array_new_with_free_func ((GDestroyNotify) g_bytes_unref);
	for (i = 0; i < 70; i++)
	{
		GBytes *message;
		guint   k;

		if (i == 10)
			g_assert_true (lrg_air_gun_component_fire (part (host, "Gun", LRG_TYPE_AIR_GUN_COMPONENT), 6, 0.12));
		lrg_world3d_fixed_update (host, STEP);
		/* one that says nothing sets the clocks */
		if (i == 0)
			message = lrg_air_net_make_state (from, FALSE);
		else
			message = lrg_air_net_take_events (from);
		if (message != NULL)
			g_ptr_array_add (way[i + (i == 0 ? 1u : lag[sent++ % G_N_ELEMENTS (lag)])], message);
		for (k = 0; k < way[i]->len; k++)
			g_assert_true (lrg_air_net_apply (to, g_ptr_array_index (way[i], k), NULL));
		lrg_world3d_fixed_update (guest, STEP);
	}
	g_assert_cmpuint (shots->len, ==, 6);
	for (i = 1; i < shots->len; i++)
	{
		const gdouble gap = g_array_index (shots, gdouble, i) - g_array_index (shots, gdouble, i - 1u);

		g_test_message ("%.4f s", gap);
		g_assert_cmpfloat (fabs (gap - 0.12), <, 0.002);
	}
	for (i = 0; i < G_N_ELEMENTS (way); i++)
		g_ptr_array_unref (way[i]);
}

/* Nothing happens in a steady wind, and nothing is sent. */
static void
test_silence (void)
{
	g_autoptr(LrgWorld3D) host = make_level ("quality: low, smoke: false, wind-speed: 9", shared_level);
	g_autoptr(LrgAirNet)  from = lrg_air_net_new (host, TRUE);
	guint                 i;

	(void) flow_of (host);
	for (i = 0; i < 60; i++)
	{
		g_autoptr(GBytes) message = NULL;

		run (host, 1);
		message = lrg_air_net_take_events (from);
		if (i > 0)
			g_assert_null (message);
	}
	g_object_set (lrg_air_component_find (host), "wind-speed", 12.0f, NULL);
	run (host, 1);
	{
		g_autoptr(GBytes) message = lrg_air_net_take_events (from);

		g_assert_nonnull (message);
	}
}

static void
put_bits (guint8  *to,
          guint64  bits,
          guint    n)
{
	guint i;

	for (i = 0; i < n; i++)
		to[i] = (guint8) (bits >> (8u * i));
}

/* Anything may come over a wire.  Every message that is cut short is refused, and
 * thousands with a byte changed do no harm. */
static void
test_hostile (void)
{
	/* with gusts: they look up their table with the clock and the drift */
	const gchar          *air = "quality: low, smoke: false, wind-speed: 8, seed: 5";
	g_autoptr(LrgWorld3D) host = make_level (air, shared_level);
	g_autoptr(LrgWorld3D) guest = make_level (air, shared_level);
	g_autoptr(LrgAirNet)  from = lrg_air_net_new (host, TRUE);
	g_autoptr(LrgAirNet)  to = lrg_air_net_new (guest, FALSE);
	/* NaN, both infinities, 1.7e308, -1.7e308, 1e13, all bits; then 1e9 and 0, which may be */
	static const guint64  doubles[] = { 0x7ff8000000000000u, 0x7ff0000000000000u, 0xfff0000000000000u, 0x7fee42d130773b76u,
		                                0xffee42d130773b76u, 0x42a2309ce5400000u, 0x41cdcd6500000000u, 0u };
	static const gfloat   floats[] = { NAN, INFINITY, -INFINITY, 3e38f, -3e38f, 1e10f, 1e-45f };
	const gfloat          out[3] = { 20.0f, 9.0f, 15.0f };
	gfloat                wind[3];
	GBytes               *real[2];
	guint                 m;
	guint                 i;

	(void) flow_of (host);
	(void) flow_of (guest);
	run (host, 2);
	real[0] = lrg_air_net_take_events (from);
	g_clear_pointer (&real[0], g_bytes_unref);
	g_assert_true (lrg_air_gun_component_fire (part (host, "Gun", LRG_TYPE_AIR_GUN_COMPONENT), 2, 0.0));
	lrg_air_pane_component_break (part (host, "Pane", LRG_TYPE_AIR_PANE_COMPONENT));
	g_object_set (part (host, "Vent", LRG_TYPE_AIR_VENT_COMPONENT), "running", TRUE, NULL);
	run (host, 8);
	real[0] = lrg_air_net_take_events (from);
	real[1] = lrg_air_net_make_state (from, TRUE);
	for (m = 0; m < 2; m++)
	{
		gsize         size;
		const guint8 *data = g_bytes_get_data (real[m], &size);

		g_assert_cmpuint (size, >, 100);
		for (i = 0; i < size; i++)
		{
			g_autoptr(GBytes) cut = g_bytes_new (data, i);
			g_autoptr(GError) error = NULL;

			g_assert_false (lrg_air_net_apply (to, cut, &error));
			g_assert_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA);
		}
		for (i = 0; i < 3000; i++)
		{
			g_autofree guint8 *copy = g_memdup2 (data, size);
			g_autoptr(GBytes)  bytes = NULL;

			copy[(i * 2654435761u) % size] = (guint8) (i * 40503u >> 7);
			bytes = g_bytes_new (copy, size);
			(void) lrg_air_net_apply (to, bytes, NULL);
			if (i % 100 == 0)
				run (guest, 1);
		}
		/* Whole numbers, wherever one may begin: the time, the drift of the gusts,
		 * places, pressures, counts.  What is taken is worked with. */
		for (i = 4; i + 4 <= size; i++)
		{
			guint v;

			for (v = 0; v < G_N_ELEMENTS (doubles) + G_N_ELEMENTS (floats); v++)
			{
				g_autofree guint8 *copy = g_memdup2 (data, size);
				g_autoptr(GBytes)  bytes = NULL;
				gboolean           taken;

				if (v < G_N_ELEMENTS (doubles) && i + 8 > size)
					continue;
				if (v < G_N_ELEMENTS (doubles))
					put_bits (copy + i, doubles[v], 8);
				else
				{
					const union { gfloat f; guint32 bits; } number = { floats[v - G_N_ELEMENTS (doubles)] };

					put_bits (copy + i, number.bits, 4);
				}
				bytes = g_bytes_new (copy, size);
				taken = lrg_air_net_apply (to, bytes, NULL);
				if (taken && v < G_N_ELEMENTS (doubles) && (i == TIME_AT || (m == 1 && i >= TIME_AT + 9 && i < TIME_AT + 9 + 72 && (i - TIME_AT - 9) % 8 == 0)))
					g_assert_cmpuint (v, >=, 6);
				if (taken && (i + v) % 7 == 0)
				{
					run (guest, 1);
					lrg_air_flow_get_velocity (out, wind, flow_of (guest));
					g_assert_true (isfinite (wind[0]) && isfinite (wind[1]) && isfinite (wind[2]));
				}
			}
		}
		g_assert_true (lrg_air_net_apply (to, real[m], NULL));
		g_bytes_unref (real[m]);
	}
	run (guest, 20);
	g_assert_false (lrg_entity3d_get_active (lrg_world3d_find_by_name (guest, "Pane")));
}

/* A message of another version is not a damaged one, and the player can be told. */
static void
test_version (void)
{
	g_autoptr(LrgWorld3D) host = make_level ("quality: low, smoke: false", shared_level);
	g_autoptr(LrgWorld3D) guest = make_level ("quality: low, smoke: false", shared_level);
	g_autoptr(LrgAirNet)  from = lrg_air_net_new (host, TRUE);
	g_autoptr(LrgAirNet)  to = lrg_air_net_new (guest, FALSE);
	g_autoptr(GBytes)     real = lrg_air_net_make_state (from, TRUE);
	gsize                 size;
	const guint8         *data = g_bytes_get_data (real, &size);
	guint                 i;

	/* the version, and how many species, switches and numbers of weather there are */
	for (i = 4; i < 11; i++)
	{
		g_autofree guint8 *copy = g_memdup2 (data, size);
		g_autoptr(GBytes)  bytes = NULL;
		g_autoptr(GError)  error = NULL;

		copy[i]++;
		bytes = g_bytes_new (copy, size);
		g_assert_false (lrg_air_net_apply (to, bytes, &error));
		g_assert_error (error, G_IO_ERROR, G_IO_ERROR_NOT_SUPPORTED);
	}
	g_assert_true (lrg_air_net_apply (to, real, NULL));
}

/* States may get lost, so they may also come late: what has happened since stays. */
static void
test_late_state (void)
{
	g_autoptr(LrgWorld3D) host = make_level ("quality: low, smoke: false", shared_level);
	g_autoptr(LrgWorld3D) guest = make_level ("quality: low, smoke: false", shared_level);
	g_autoptr(LrgAirNet)  from = lrg_air_net_new (host, TRUE);
	g_autoptr(LrgAirNet)  to = lrg_air_net_new (guest, FALSE);
	g_autoptr(GBytes)     old = NULL;
	g_autoptr(GBytes)     events = NULL;
	g_autoptr(GBytes)     now = NULL;
	guint                 rounds;

	(void) flow_of (host);
	(void) flow_of (guest);
	run (host, 2);
	g_clear_pointer (&events, g_bytes_unref);
	events = lrg_air_net_take_events (from);
	g_clear_pointer (&events, g_bytes_unref);
	old = lrg_air_net_make_state (from, FALSE);
	g_assert_true (lrg_air_net_apply (to, old, NULL));
	lrg_air_pane_component_break (part (host, "Pane", LRG_TYPE_AIR_PANE_COMPONENT));
	g_assert_true (lrg_air_charge_component_detonate (part (host, "Charge", LRG_TYPE_AIR_CHARGE_COMPONENT), 0.0));
	g_assert_true (lrg_air_gun_component_fire (part (host, "Gun", LRG_TYPE_AIR_GUN_COMPONENT), 1, 0.0));
	run (host, 2);
	events = lrg_air_net_take_events (from);
	now = lrg_air_net_make_state (from, FALSE);
	g_assert_true (lrg_air_net_apply (to, events, NULL));
	run (guest, 12);
	rounds = lrg_air_gun_component_get_rounds (part (guest, "Gun", LRG_TYPE_AIR_GUN_COMPONENT));
	g_assert_cmpuint (rounds, ==, lrg_air_gun_component_get_rounds (part (host, "Gun", LRG_TYPE_AIR_GUN_COMPONENT)));
	g_assert_true (lrg_air_net_apply (to, old, NULL));
	run (guest, 1);
	g_assert_false (lrg_entity3d_get_active (lrg_world3d_find_by_name (guest, "Pane")));
	g_assert_false (lrg_entity3d_get_visible (lrg_world3d_find_by_name (guest, "Charge")));
	g_assert_cmpuint (lrg_air_gun_component_get_rounds (part (guest, "Gun", LRG_TYPE_AIR_GUN_COMPONENT)), ==, rounds);
	/* the one that belongs to the events is taken */
	lrg_air_gun_component_reload (part (guest, "Gun", LRG_TYPE_AIR_GUN_COMPONENT));
	g_assert_true (lrg_air_net_apply (to, now, NULL));
	g_assert_cmpuint (lrg_air_gun_component_get_rounds (part (guest, "Gun", LRG_TYPE_AIR_GUN_COMPONENT)), ==, rounds);
}

/* The host stands still for a second, in a menu or for a frame that took long.  Some
 * seconds later shots keep their distance again and the gusts are the same. */
static void
test_pause (void)
{
	const gchar          *air = "quality: low, smoke: false, wind-speed: 8, seed: 5";
	g_autoptr(LrgWorld3D) host = make_level (air, shared_level);
	g_autoptr(LrgWorld3D) guest = make_level (air, shared_level);
	g_autoptr(LrgAirNet)  from = lrg_air_net_new (host, TRUE);
	g_autoptr(LrgAirNet)  to = lrg_air_net_new (guest, FALSE);
	g_autoptr(GArray)     shots = g_array_new (FALSE, FALSE, sizeof (gdouble));
	const gfloat          out[3] = { 20.0f, 9.0f, 15.0f };
	gfloat                wind[2][3];
	GPtrArray            *way[924];
	guint                 i;
	guint                 k;

	(void) flow_of (host);
	(void) flow_of (guest);
	lrg_air_component_set_offline (lrg_air_component_find (host), TRUE);
	lrg_air_component_set_offline (lrg_air_component_find (guest), TRUE);
	g_object_set (to, "delay", 0.1, NULL);
	g_signal_connect (part (guest, "Gun", LRG_TYPE_AIR_GUN_COMPONENT), "shot", G_CALLBACK (on_shot), shots);
	for (i = 0; i < G_N_ELEMENTS (way); i++)
		way[i] = g_ptr_array_new_with_free_func ((GDestroyNotify) g_bytes_unref);
	for (i = 0; i < 910; i++)
	{
		if (i == 840)
			g_assert_true (lrg_air_gun_component_fire (part (host, "Gun", LRG_TYPE_AIR_GUN_COMPONENT), 6, 0.12));
		if (i < 60 || i >= 120)
		{
			GBytes *events;

			run (host, 1);
			events = lrg_air_net_take_events (from);
			/* 0 to 3 steps on their way */
			if (events != NULL)
				g_ptr_array_add (way[i + i * 7u % 4u], events);
			if (i % 60 == 30)
				g_ptr_array_add (way[i + i / 60u % 4u], lrg_air_net_make_state (from, FALSE));
		}
		for (k = 0; k < way[i]->len; k++)
			g_assert_true (lrg_air_net_apply (to, g_ptr_array_index (way[i], k), NULL));
		run (guest, 1);
	}
	g_assert_cmpuint (shots->len, ==, 6);
	for (i = 1; i < shots->len; i++)
		g_assert_cmpfloat (fabs (g_array_index (shots, gdouble, i) - g_array_index (shots, gdouble, i - 1u) - 0.12), <, 0.002);
	/* the guest is 0.1 s behind, by its delay */
	run (guest, 6);
	lrg_air_flow_get_velocity (out, wind[0], flow_of (host));
	lrg_air_flow_get_velocity (out, wind[1], flow_of (guest));
	for (k = 0; k < 3; k++)
		g_assert_cmpfloat (fabsf (wind[0][k] - wind[1][k]), <, 0.3f);
	for (i = 0; i < G_N_ELEMENTS (way); i++)
		g_ptr_array_unref (way[i]);
}

/* A shot for a gun that is switched off here is forgotten after some seconds, and
 * the next state sets the gun right. */
static void
test_not_taken (void)
{
	g_autoptr(LrgWorld3D) host = make_level ("quality: low, smoke: false", shared_level);
	g_autoptr(LrgWorld3D) guest = make_level ("quality: low, smoke: false", shared_level);
	g_autoptr(LrgAirNet)  from = lrg_air_net_new (host, TRUE);
	g_autoptr(LrgAirNet)  to = lrg_air_net_new (guest, FALSE);
	g_autoptr(GArray)     shots = g_array_new (FALSE, FALSE, sizeof (gdouble));
	LrgComponent         *gun = part (guest, "Gun", LRG_TYPE_AIR_GUN_COMPONENT);
	guint                 i;

	(void) flow_of (host);
	(void) flow_of (guest);
	g_signal_connect (gun, "shot", G_CALLBACK (on_shot), shots);
	lrg_component_set_enabled (gun, FALSE);
	g_assert_true (lrg_air_gun_component_fire (part (host, "Gun", LRG_TYPE_AIR_GUN_COMPONENT), 3, 0.0));
	for (i = 0; i < 420; i++)
	{
		g_autoptr(GBytes) message = NULL;

		run (host, 1);
		message = i % 60 == 59 ? lrg_air_net_make_state (from, FALSE) : lrg_air_net_take_events (from);
		if (message != NULL)
			g_assert_true (lrg_air_net_apply (to, message, NULL));
		run (guest, 1);
	}
	lrg_component_set_enabled (gun, TRUE);
	run (guest, 10);
	g_assert_cmpuint (shots->len, ==, 0);
	g_assert_cmpuint (lrg_air_gun_component_get_rounds (LRG_AIR_GUN_COMPONENT (gun)), ==,
	                  lrg_air_gun_component_get_rounds (part (host, "Gun", LRG_TYPE_AIR_GUN_COMPONENT)));
}

/* One thing that is nowhere on the host does not cost the guests everything else. */
static void
test_host_gone_wrong (void)
{
	g_autoptr(LrgWorld3D) host = make_level ("quality: low, smoke: false", shared_level);
	g_autoptr(LrgWorld3D) guest = make_level ("quality: low, smoke: false", shared_level);
	g_autoptr(LrgAirNet)  from = lrg_air_net_new (host, TRUE);
	g_autoptr(LrgAirNet)  to = lrg_air_net_new (guest, FALSE);
	g_autoptr(GBytes)     events = NULL;

	(void) flow_of (host);
	(void) flow_of (guest);
	lrg_entity3d_set_position_xyz (lrg_world3d_find_by_name (host, "Gun"), 1e9f, 0.0f, 0.0f);
	g_assert_true (lrg_air_gun_component_fire (part (host, "Gun", LRG_TYPE_AIR_GUN_COMPONENT), 1, 0.0));
	lrg_air_pane_component_break (part (host, "Pane", LRG_TYPE_AIR_PANE_COMPONENT));
	run (host, 1);
	events = lrg_air_net_take_events (from);
	g_assert_nonnull (events);
	g_assert_true (lrg_air_net_apply (to, events, NULL));
	run (guest, 10);
	g_assert_false (lrg_entity3d_get_active (lrg_world3d_find_by_name (guest, "Pane")));
}

/* The guest has another basin that the host has not, and in another order: what lies
 * on a floor comes to the floor of the same name. */
static void
test_liquids_by_name (void)
{
	static const gchar basin[] =
		"  - name: %s\n    transform: {location: [%d, 1.25, 2.0]}\n    components:\n"
		"      - {type: liquid3d, props: {size-x: 3, size-y: 2.6, size-z: 4, cell: 0.25}}\n";
	g_autofree gchar     *first = g_strdup_printf (basin, "First", 2);
	g_autofree gchar     *second = g_strdup_printf (basin, "Second", 6);
	g_autofree gchar     *there = g_strconcat (second, first, NULL);
	g_autoptr(LrgWorld3D) host = make_level ("quality: low, smoke: false", first);
	g_autoptr(LrgWorld3D) guest = make_level ("quality: low, smoke: false", there);
	g_autoptr(LrgAirNet)  from = lrg_air_net_new (host, TRUE);
	g_autoptr(LrgAirNet)  to = lrg_air_net_new (guest, FALSE);
	g_autoptr(GBytes)     state = NULL;
	const gfloat          at[3] = { 2.0f, 0.3f, 2.0f };

	(void) flow_of (host);
	(void) flow_of (guest);
	run (host, 2);
	(void) lrg_liquid_flow_add_volume (lrg_liquid_component_get_flow (part (host, "First", LRG_TYPE_LIQUID_COMPONENT)), at, 0.5f, 0.5f, NULL);
	run (host, 5);
	state = lrg_air_net_make_state (from, TRUE);
	g_assert_true (lrg_air_net_apply (to, state, NULL));
	run (guest, 3);
	g_assert_cmpfloat (lrg_liquid_flow_get_volume (lrg_liquid_component_get_flow (part (guest, "First", LRG_TYPE_LIQUID_COMPONENT))), >, 0.4);
	g_assert_cmpfloat (lrg_liquid_flow_get_volume (lrg_liquid_component_get_flow (part (guest, "Second", LRG_TYPE_LIQUID_COMPONENT))), <, 0.01);
}

static void
put (LrgWorld3D   *world,
     LrgComponent *component,
     gfloat        x,
     gfloat        y,
     gfloat        z)
{
	g_autoptr(LrgEntity3D)  entity = lrg_entity3d_new_with_name ("made");
	g_autoptr(LrgComponent) owned = component;

	lrg_entity3d_set_position_xyz (entity, x, y, z);
	g_assert_true (lrg_entity3d_add_component (entity, owned));
	lrg_world3d_add_entity (world, entity);
}

/* A game without a level file; and the way a sound takes, to draw it. */
static void
test_made_in_code (void)
{
	g_autoptr(LrgWorld3D)     world = make_level ("quality: low, smoke: false", NULL);
	const LrgAirSample        before = air_at (world, first_room);
	LrgAirTankComponent      *tank = lrg_air_tank_component_new ("helium", 0.005f, 2.0e7f);
	LrgAirSample              after;
	g_autoptr(LrgAirReport)   report = NULL;
	g_autoptr(LrgAirSnapshot) snapshot = NULL;

	g_object_set (tank, "open", TRUE, NULL);
	put (world, LRG_COMPONENT (tank), 1.0f, 1.0f, 1.0f);
	put (world, LRG_COMPONENT (lrg_air_source_component_new (LRG_AIR_METHANE, 2.0f, 0.0f)), 1.0f, 1.0f, 3.0f);
	put (world, LRG_COMPONENT (lrg_air_vent_component_new (LRG_AIR_VENT_FAN, 0.5f)), 2.0f, 1.2f, 2.0f);
	run (world, 60);
	after = air_at (world, first_room);
	g_assert_cmpfloat (before.content[LRG_AIR_METHANE], <, 1e-5f);
	/* 2 g in less than 50 m3 */
	g_assert_cmpfloat (after.content[LRG_AIR_METHANE], >, 4e-5f * 0.5f);
	g_assert_cmpfloat (after.content[LRG_AIR_HELIUM], >, 1e-4f);
	g_assert_cmpfloat (lrg_air_tank_component_get_content (tank, &after), >, 0.0);
	g_assert_cmpfloat (after.pressure, <, 2.0e7);

	report = lrg_air_report_new (world, NULL);
	snapshot = lrg_air_report_ref_snapshot (report);
	g_assert_nonnull (snapshot);
	g_assert_cmpuint (lrg_air_snapshot_get_n_rooms (snapshot), >=, 2);
	{
		g_autoptr(LrgAirPaths) paths = lrg_air_paths_new (snapshot);
		const gfloat           from[3] = { 1.0f, 1.2f, 1.0f };
		const gfloat           to[3] = { 3.0f, 1.2f, 3.0f };
		g_autofree gfloat     *way = NULL;
		LrgAirPath             path;
		gdouble                length = 0.0;
		guint                  n = 0;
		guint                  i;

		lrg_air_paths_set_listener (paths, to, 20.0f);
		g_assert_true (lrg_air_paths_find (paths, from, &path));
		way = lrg_air_paths_get_way (paths, from, &n);
		g_assert_nonnull (way);
		g_assert_cmpuint (n % 3, ==, 0);
		g_assert_cmpuint (n, >=, 6);
		for (i = 3; i < n; i += 3)
			length += sqrt (pow (way[i] - way[i - 3], 2.0) + pow (way[i + 1] - way[i - 2], 2.0) + pow (way[i + 2] - way[i - 1], 2.0));
		/* from the source to the listener, as long as it says */
		g_assert_cmpfloat (fabsf (way[0] - from[0]) + fabsf (way[2] - from[2]), <, 0.01f);
		g_assert_cmpfloat (fabsf (way[n - 3] - to[0]) + fabsf (way[n - 1] - to[2]), <, 0.01f);
		g_assert_cmpfloat (fabs (length / path.length - 1.0), <, 0.01);
	}
}

/* What scripts, timelines and levels can do that only know properties. */
static void
test_properties (void)
{
	g_autoptr(LrgWorld3D)   world = make_level ("quality: low, smoke: false",
		"  - name: Gun\n    transform: {location: [2, 1.4, 1], rotation: [0, -1.5708, 0]}\n    components:\n      - {type: air-gun3d, props: {firing: true}}\n"
		"  - name: Bomb\n    transform: {location: [40, 0, 30]}\n    components:\n      - {type: air-charge3d, props: {mass: 0.001, walls: 0}}\n"
		"  - name: Old pane\n    transform: {location: [30, 1, 30]}\n    components:\n      - {type: air-pane3d, props: {broken: true}}\n");
	LrgAirPaneComponent    *pane = part (world, "Pane", LRG_TYPE_AIR_PANE_COMPONENT);
	LrgAirChargeComponent  *bomb = part (world, "Bomb", LRG_TYPE_AIR_CHARGE_COMPONENT);
	LrgAirGunComponent     *gun = part (world, "Gun", LRG_TYPE_AIR_GUN_COMPONENT);
	gfloat                  sum[3];
	gboolean                is;
	guint                   rounds;

	/* a gun that fires from the start, and stops when it is let go */
	(void) flow_of (world);
	run (world, 30);
	g_object_set (gun, "firing", FALSE, NULL);
	g_object_get (gun, "rounds", &rounds, "firing", &is, NULL);
	g_assert_false (is);
	g_assert_cmpuint (rounds, <, 15);
	run (world, 10);
	g_assert_cmpuint (lrg_air_gun_component_get_rounds (gun), ==, rounds);
	/* one that was broken before is a hole and no noise */
	g_assert_false (lrg_entity3d_get_active (lrg_world3d_find_by_name (world, "Old pane")));
	g_assert_cmpuint (count_shards (world, sum), ==, 0);
	g_object_set (pane, "broken", TRUE, NULL);
	g_assert_cmpuint (count_shards (world, sum), ==, 12);
	g_object_get (pane, "broken", &is, NULL);
	g_assert_true (is);
	/* a new pane */
	g_object_set (pane, "broken", FALSE, NULL);
	g_assert_true (lrg_entity3d_get_active (lrg_world3d_find_by_name (world, "Pane")));
	g_object_get (bomb, "lit", &is, NULL);
	g_assert_false (is);
	g_object_set (bomb, "fuse", 0.5, "lit", TRUE, NULL);
	run (world, 20);
	g_object_set (bomb, "lit", FALSE, NULL);
	run (world, 30);
	g_assert_true (lrg_entity3d_get_visible (lrg_world3d_find_by_name (world, "Bomb")));
	g_object_set (bomb, "lit", TRUE, NULL);
	run (world, 33);
	g_assert_false (lrg_entity3d_get_visible (lrg_world3d_find_by_name (world, "Bomb")));
	g_object_get (bomb, "lit", &is, NULL);
	g_assert_true (is);
}

/* A pane that a game makes itself has no GUID; it breaks like any other. */
static void
test_pane_in_code (void)
{
	g_autoptr(LrgWorld3D)          world = lrg_world3d_new ();
	g_autoptr(LrgEntity3D)         entity = lrg_entity3d_new ();
	g_autoptr(LrgAirPaneComponent) pane = lrg_air_pane_component_new ();
	gfloat                         sum[3];

	lrg_entity3d_add_component (entity, LRG_COMPONENT (pane));
	lrg_world3d_add_entity (world, entity);
	lrg_air_pane_component_break (pane);
	g_assert_cmpuint (count_shards (world, sum), >, 10);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	/* with a real card the smoke is on it, when there is a window */
	if (g_getenv ("LRG_TEST_REAL_GPU") != NULL && g_getenv ("DISPLAY") != NULL)
	{
		SetTraceLogLevel (LOG_WARNING);
		SetConfigFlags (FLAG_WINDOW_HIDDEN);
		InitWindow (64, 64, "test-air-tools");
	}
	lrg_engine_startup (lrg_engine_get_default (), NULL);
	lrg_registry_register_builtin (lrg_engine_get_registry (lrg_engine_get_default ()));
	g_test_add_func ("/air-tools/vent", test_vent);
	g_test_add_func ("/air-tools/tank", test_tank);
	g_test_add_func ("/air-tools/source", test_source);
	g_test_add_func ("/air-tools/anew", test_anew);
	g_test_add_func ("/air-tools/words", test_words);
	g_test_add_func ("/air-tools/first-level", test_first_level);
	g_test_add_func ("/air-tools/example-levels", test_example_levels);
	g_test_add_func ("/air-tools/template", test_template);
	g_test_add_func ("/air-tools/slice", test_slice);
	g_test_add_func ("/air-tools/report", test_report);
	g_test_add_func ("/air-tools/report-more", test_report_more);
	g_test_add_data_func ("/air-tools/example-windows/start", "start", test_example_windows);
	g_test_add_data_func ("/air-tools/example-windows/storm", "storm", test_example_windows);
	g_test_add_data_func ("/air-tools/example-windows/showcase", "showcase", test_example_windows);
	g_test_add_func ("/air-tools/pane-in-code", test_pane_in_code);
	g_test_add_func ("/air-tools/made-in-code", test_made_in_code);
	g_test_add_func ("/air-tools/properties", test_properties);
	g_test_add_func ("/air-tools/saved", test_saved);
	g_test_add_func ("/air-tools/saved-layers", test_saved_layers);
	g_test_add_func ("/air-tools/saved-walls", test_saved_walls);
	g_test_add_func ("/air-tools/guest-walls", test_guest_walls);
	g_test_add_func ("/air-tools/saved-charges", test_saved_charges);
	g_test_add_func ("/air-tools/lit-first", test_lit_first);
	g_test_add_func ("/air-tools/saved-otherwise", test_saved_otherwise);
	g_test_add_func ("/air-tools/two-worlds", test_two_worlds);
	g_test_add_func ("/air-tools/jitter", test_jitter);
	g_test_add_func ("/air-tools/silence", test_silence);
	g_test_add_func ("/air-tools/off", test_off);
	g_test_add_func ("/air-tools/other-air", test_other_air);
	g_test_add_func ("/air-tools/version", test_version);
	g_test_add_func ("/air-tools/late-state", test_late_state);
	g_test_add_func ("/air-tools/pause", test_pause);
	g_test_add_func ("/air-tools/not-taken", test_not_taken);
	g_test_add_func ("/air-tools/host-gone-wrong", test_host_gone_wrong);
	g_test_add_func ("/air-tools/liquids-by-name", test_liquids_by_name);
	g_test_add_func ("/air-tools/hostile", test_hostile);
	return g_test_run ();
}
