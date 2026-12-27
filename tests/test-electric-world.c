/* test-electric-world.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Cables, switches and what is around them: bullets, blades, falling walls, gas and fire.
 */

#include <math.h>
#include <string.h>
#include <libregnum.h>

#define STEP (1.0f / 60.0f)

#define WALL(name, x, y, z, sx, sy, sz) \
	"  - name: " name "\n    transform: {location: [" #x ", " #y ", " #z "]}\n" \
	"    visual: {kind: primitive, primitive: cube, params: {size_x: " #sx ", size_y: " #sy ", size_z: " #sz "}}\n"

#define HEAD "type: level\nname: broken\nnodes:\n" \
	"  - {name: Electric, components: [{type: electric3d}]}\n" \
	"  - name: Grid\n    transform: {location: [0, 3, 0]}\n" \
	"    components:\n      - {type: power-source3d, props: {volts: 230, ohms: 0.05}}\n"

/* 10 m of cable, 3 m up, to a lamp */
static const gchar line_text[] = HEAD
	"  - name: Cable\n"
	"    components:\n"
	"      - {type: wire3d, props: {from: Grid, to: Lamp, slack: 0}}\n"
	"      - {type: mesh-renderer}\n"
	"    children:\n"
	"      - {name: Hook, transform: {location: [5, 3, 0]}}\n"
	"  - name: Lamp\n"
	"    transform: {location: [10, 3, 0]}\n"
	"    components:\n"
	"      - {type: appliance3d, props: {kind: heater, watts: 460}}\n"
	"  - name: Ground\n"
	"    transform: {location: [0, -0.5, 0]}\n"
	"    components:\n"
	"      - {type: collider3d, props: {kind: box, half-extent-x: 50, half-extent-y: 0.5, half-extent-z: 50}}\n"
	"      - {type: rigid-body3d, props: {body-kind: static}}\n";

/* the same, held up in the middle by a pillar of brick */
static const gchar pillar_text[] =
	"  - name: Pillar\n"
	"    transform: {location: [5, 1.55, 0]}\n"
	"    visual: {kind: primitive, primitive: cube, params: {size_x: 0.4, size_y: 3.1, size_z: 0.4}}\n"
	"    components:\n"
	"      - {type: destructible-mesh3d, props: {material: brick, chunk-count: 12}}\n";

static const gchar room_text[] = HEAD
	WALL ("Floor", 0, -0.125, 0, 4.75, 0.25, 4.5)
	WALL ("Ceiling", 0, 2.625, 0, 4.75, 0.25, 4.5)
	WALL ("North", 0, 1.25, -2.125, 4.75, 2.5, 0.25)
	WALL ("South", 0, 1.25, 2.125, 4.75, 2.5, 0.25)
	WALL ("West", -2.25, 1.25, 0, 0.25, 2.5, 4)
	WALL ("East", 2.25, 1.25, 0, 0.25, 2.5, 4)
	"  - name: Air\n"
	"    transform: {location: [0, 1, 0]}\n"
	"    components:\n"
	"      - {type: air-flow3d, props: {size-x: 7, size-y: 5, size-z: 7}}\n"
	"  - name: Switch\n"
	"    transform: {location: [1, 1.2, 0]}\n"
	"    components:\n"
	"      - {type: switch3d, props: {from: Grid}}\n"
	"  - name: Heater\n"
	"    transform: {location: [0, 0.5, 1]}\n"
	"    components:\n"
	"      - {type: appliance3d, props: {kind: heater, watts: 2000, from: Switch}}\n";

/* a cable far too thin for its load, over a plank */
static const gchar fire_text[] = HEAD
	"  - name: Hearth\n"
	"    transform: {location: [2, 0, 0]}\n"
	"    components:\n"
	"      - {type: fire3d, props: {lit: false, cell-size: 0.25}}\n"
	"  - name: Cable\n"
	"    components:\n"
	"      - {type: wire3d, props: {from: Grid, to: Oven, area: 0.75, slack: 0}}\n"
	"  - name: Oven\n"
	"    transform: {location: [4, 3, 0]}\n"
	"    components:\n"
	"      - {type: appliance3d, props: {kind: heater, watts: 14000}}\n";

static LrgWorld3D *
load (const gchar *text)
{
	g_autoptr(LrgLevelSerializer) serializer = lrg_level_serializer_new ();
	g_autoptr(GError)             error = NULL;
	g_autoptr(LrgLevel)           level = lrg_level_serializer_load_from_data (serializer, text, -1, &error);
	LrgWorld3D                   *world = lrg_world3d_new ();

	g_assert_no_error (error);
	lrg_world3d_ensure_physics (world);
	g_assert_true (lrg_level_instantiate_3d (level, world, NULL, &error));
	g_assert_no_error (error);
	return world;
}

static void
play (LrgWorld3D *world,
      guint       steps)
{
	while (steps-- > 0)
		lrg_world3d_step (world, STEP);
}

static gpointer
part (LrgWorld3D  *world,
      const gchar *name)
{
	LrgEntity3D  *entity = lrg_world3d_find_by_name (world, name);
	LrgComponent *found;

	g_assert_nonnull (entity);
	found = lrg_entity3d_get_component (entity, LRG_TYPE_ELECTRIC_PART_COMPONENT);
	g_assert_nonnull (found);
	return found;
}

static LrgWiringReading
look (LrgWorld3D  *world,
      const gchar *name)
{
	LrgWiringReading now;

	g_assert_true (lrg_electric_part_component_read (part (world, name), &now));
	return now;
}

typedef struct
{
	guint   harm;
	guint   times;
	guint   sparks;
	gdouble joules;
	gdouble at[3];
} Heard;

static void
hear_harm (LrgElectricPartComponent *is,
           LrgWiringHarm             harm,
           gpointer                  data)
{
	Heard *heard = data;

	(void) is;
	heard->harm |= harm;
	heard->times++;
}

static void
hear_spark (LrgElectricPartComponent *is,
            gdouble                   x,
            gdouble                   y,
            gdouble                   z,
            gdouble                   joules,
            gpointer                  data)
{
	Heard *heard = data;

	(void) is;
	heard->at[0] = x;
	heard->at[1] = y;
	heard->at[2] = z;
	heard->joules += joules;
	heard->sparks++;
}

static void
listen (LrgWorld3D  *world,
        const gchar *name,
        Heard       *heard)
{
	memset (heard, 0, sizeof *heard);
	g_signal_connect (part (world, name), "harmed", G_CALLBACK (hear_harm), heard);
	g_signal_connect (part (world, name), "spark", G_CALLBACK (hear_spark), heard);
}

static void
strike (LrgWorld3D     *world,
        LrgDamageEvent *event)
{
	(void) lrg_destruction_world_apply_damage (lrg_world3d_get_destruction (world), event, NULL);
	lrg_damage_event_free (event);
}

/* What reaches a cable and what does not. */
static void
test_struck (void)
{
	static const struct
	{
		const gchar  *what;
		LrgDamageKind kind;
		gdouble       at[3];
		gdouble       to[3];
		gdouble       much;       /* J, N s or N */
		gdouble       radius;
		guint         harm;
		gdouble       where;
	} cases[] = {
		{ "a bullet through it", LRG_DAMAGE_KIND_PROJECTILE, { 2.0, 3.0, -4.0 }, { 0, 0, 1 }, 500, 0.0045, LRG_WIRING_HARM_CUT, 0.2 },
		{ "a bullet that passes 3 cm over it", LRG_DAMAGE_KIND_PROJECTILE, { 2.0, 3.03, -4.0 }, { 0, 0, 1 }, 500, 0.0045, 0, 0 },
		{ "a bullet that goes the other way", LRG_DAMAGE_KIND_PROJECTILE, { 2.0, 3.0, -4.0 }, { 0, 0, -1 }, 500, 0.0045, 0, 0 },
		{ "a pellet", LRG_DAMAGE_KIND_PROJECTILE, { 2.0, 3.0, -4.0 }, { 0, 0, 1 }, 8, 0.0045, 0, 0 },
		{ "an axe", LRG_DAMAGE_KIND_SLICE, { 7.0, 3.1, 0.1 }, { 1, 0, 0 }, 100, 0.3, LRG_WIRING_HARM_CUT, 0.7 },
		{ "an axe along it", LRG_DAMAGE_KIND_SLICE, { 7.0, 3.1, 0.0 }, { 0, 1, 0 }, 100, 0.3, 0, 0 },
		{ "an axe a metre off", LRG_DAMAGE_KIND_SLICE, { 7.0, 3.0, 1.0 }, { 1, 0, 0 }, 100, 0.3, 0, 0 },
		{ "a blast near it", LRG_DAMAGE_KIND_EXPLOSION, { 4.0, 2.8, 0.0 }, { 0, 0, 0 }, 1e5, 2.0, LRG_WIRING_HARM_CUT, 0.4 },
		{ "a blast far off", LRG_DAMAGE_KIND_EXPLOSION, { 4.0, 1.1, 0.0 }, { 0, 0, 0 }, 1e5, 2.0, 0, 0 },
		{ "a hammer", LRG_DAMAGE_KIND_IMPACT, { 8.0, 3.02, 0.0 }, { 0, -1, 0 }, 50, 0.03, LRG_WIRING_HARM_SHORT, 0.8 },
		{ "a finger", LRG_DAMAGE_KIND_IMPACT, { 8.0, 3.02, 0.0 }, { 0, -1, 0 }, 1, 0.03, 0, 0 },
		{ "a slab", LRG_DAMAGE_KIND_CRUSH, { 8.0, 3.1, 0.0 }, { 0, -1, 0 }, 9000, 0.5, LRG_WIRING_HARM_SHORT, 0.8 },
		{ "a foot", LRG_DAMAGE_KIND_CRUSH, { 8.0, 3.02, 0.0 }, { 0, -1, 0 }, 800, 0.1, 0, 0 },
	};
	guint i;
	guint proof;

	for (proof = 0; proof < 2; proof++)
		for (i = 0; i < G_N_ELEMENTS (cases); i++)
		{
			g_autoptr(LrgWorld3D) world = load (line_text);
			LrgDamageEvent       *event = NULL;
			LrgWiringReading      now;
			Heard                 heard;

			play (world, 2);
			listen (world, "Cable", &heard);
			g_assert_cmpfloat (look (world, "Lamp").watts, >, 400.0);
			if (proof == 1)
				g_object_set (part (world, "Cable"), "breaks", FALSE, NULL);
			switch (cases[i].kind)
			{
			case LRG_DAMAGE_KIND_PROJECTILE:
				event = lrg_damage_event_new_projectile (cases[i].at, cases[i].to, 0.008, sqrt (2.0 * cases[i].much / 0.008), cases[i].radius, 50.0);
				break;
			case LRG_DAMAGE_KIND_SLICE:
				event = lrg_damage_event_new_slice (cases[i].at, cases[i].to, cases[i].radius, cases[i].much);
				break;
			case LRG_DAMAGE_KIND_EXPLOSION:
				event = lrg_damage_event_new_explosion (cases[i].at, cases[i].radius, cases[i].much);
				break;
			case LRG_DAMAGE_KIND_IMPACT:
				event = lrg_damage_event_new_impact (cases[i].at, cases[i].to, cases[i].much, 5.0, cases[i].radius);
				break;
			case LRG_DAMAGE_KIND_CRUSH:
			default:
				event = lrg_damage_event_new_crush (cases[i].at, cases[i].to, cases[i].much, cases[i].radius);
				break;
			}
			strike (world, event);
			now = look (world, "Cable");
			if (now.harm != (proof == 1 ? 0u : cases[i].harm))
				g_error ("%s: harm %u", cases[i].what, now.harm);
			g_assert_cmpuint (heard.harm, ==, now.harm);
			g_assert_cmpuint (heard.times, ==, now.harm != 0 ? 1 : 0);
			if (now.harm != 0)
				g_assert_cmpfloat_with_epsilon (now.where, cases[i].where, 0.02);
			play (world, 2);
			if (now.harm == 0)
			{
				g_assert_cmpfloat (look (world, "Lamp").watts, >, 400.0);
				g_assert_cmpuint (heard.sparks, ==, 0);
				continue;
			}
			/* it sparks where it was hit */
			g_assert_cmpuint (heard.sparks, >, 0);
			g_assert_cmpfloat (heard.joules, >, 0.0);
			g_assert_cmpfloat_with_epsilon (heard.at[0], 10.0 * cases[i].where, 0.2);
			g_assert_cmpfloat_with_epsilon (heard.at[1], 3.0, 0.01);
			if (now.harm == LRG_WIRING_HARM_CUT)
				g_assert_cmpfloat (look (world, "Lamp").watts, <, 1e-6);
			/* it is hit once */
			heard.times = 0;
			(void) lrg_electric_part_component_renew (part (world, "Cable"));
			play (world, 2);
			g_assert_cmpuint (look (world, "Cable").harm, ==, 0);
			g_assert_cmpfloat (look (world, "Lamp").watts, >, 400.0);
			g_assert_cmpuint (heard.times, ==, 0);
		}
}

/* Where the bare ends come to rest. */
static void
test_ends (void)
{
	g_autoptr(LrgWorld3D) world = load (line_text);
	const gfloat          at[3] = { 3.0f, 5.0f, 1.0f };
	const gfloat          no[3] = { NAN, 0.0f, 0.0f };
	gfloat                end[3];
	Heard                 heard;

	/* before the level runs there is nothing to cut */
	g_assert_false (lrg_wire_component_cut (part (world, "Cable"), at));
	g_assert_false (lrg_wire_component_get_end (part (world, "Cable"), FALSE, end));
	play (world, 2);
	g_assert_false (lrg_wire_component_get_end (part (world, "Cable"), FALSE, end));
	g_assert_false (lrg_wire_component_cut (part (world, "Cable"), no));
	listen (world, "Cable", &heard);
	g_assert_true (lrg_wire_component_cut (part (world, "Cable"), at));
	g_assert_cmpuint (heard.harm, ==, LRG_WIRING_HARM_CUT);
	g_assert_false (lrg_wire_component_cut (part (world, "Cable"), at));
	/* 3 m from the grid: it hangs to the floor.  2 m from the hook: it ends a metre up */
	g_assert_true (lrg_wire_component_get_end (part (world, "Cable"), FALSE, end));
	g_assert_cmpfloat_with_epsilon (end[0], 0.0f, 0.01f);
	g_assert_cmpfloat_with_epsilon (end[1], 0.0f, 0.02f);
	g_assert_true (lrg_wire_component_get_end (part (world, "Cable"), TRUE, end));
	g_assert_cmpfloat_with_epsilon (end[0], 5.0f, 0.01f);
	g_assert_cmpfloat_with_epsilon (end[1], 1.0f, 0.01f);
	/* 5 m of the other half: 3 down, and 2 lie on the ground the way it went */
	(void) lrg_electric_part_component_renew (part (world, "Cable"));
	{
		const gfloat hook[3] = { 9.999f, 3.0f, 0.0f };

		g_assert_true (lrg_wire_component_cut (part (world, "Cable"), hook));
	}
	g_assert_true (lrg_wire_component_get_end (part (world, "Cable"), FALSE, end));
	g_assert_cmpfloat_with_epsilon (end[0], 7.0f, 0.03f);
	g_assert_cmpfloat_with_epsilon (end[1], 0.0f, 0.02f);
}

/* The ends that are drawn swing and come to rest where they are said to be. */
static void
test_drawn (void)
{
	g_autoptr(LrgWorld3D)     world = load (line_text);
	LrgMeshRendererComponent *renderer = LRG_MESH_RENDERER_COMPONENT (lrg_entity3d_get_component (lrg_world3d_find_by_name (world, "Cable"), LRG_TYPE_MESH_RENDERER_COMPONENT));
	const gfloat              at[3] = { 3.0f, 3.0f, 0.0f };
	gfloat                    least[3];
	gfloat                    most[3];
	guint                     i;

	play (world, 2);
	lrg_world3d_late_update (world, STEP);
	lrg_mesh_data_get_bounds (lrg_mesh_renderer_component_get_mesh_data (renderer), least, most);
	g_assert_cmpfloat (least[1], >, 2.9f);
	g_assert_true (lrg_wire_component_cut (part (world, "Cable"), at));
	for (i = 0; i < 1200; i++)
	{
		play (world, 1);
		lrg_world3d_late_update (world, STEP);
	}
	lrg_mesh_data_get_bounds (lrg_mesh_renderer_component_get_mesh_data (renderer), least, most);
	g_assert_cmpfloat_with_epsilon (least[1], 0.0f, 0.15f);
	g_assert_cmpfloat_with_epsilon (most[1], 3.0f, 0.05f);
	g_assert_cmpfloat_with_epsilon (most[0], 10.0f, 0.05f);
	(void) lrg_electric_part_component_renew (part (world, "Cable"));
	play (world, 1);
	lrg_world3d_late_update (world, STEP);
	lrg_mesh_data_get_bounds (lrg_mesh_renderer_component_get_mesh_data (renderer), least, most);
	g_assert_cmpfloat (least[1], >, 2.9f);
}

/* What it is fastened to moves off. */
static void
test_torn (void)
{
	g_autoptr(LrgWorld3D) world = load (line_text);
	Heard                 heard;
	guint                 i;

	play (world, 2);
	listen (world, "Cable", &heard);
	/* copper gives by a seventh */
	for (i = 0; i < 100; i++)
	{
		lrg_entity3d_set_position_xyz (lrg_world3d_find_by_name (world, "Lamp"), 10.0f + 0.013f * (gfloat) i, 3.0f, 0.0f);
		play (world, 1);
	}
	g_assert_cmpuint (heard.times, ==, 0);
	lrg_entity3d_set_position_xyz (lrg_world3d_find_by_name (world, "Lamp"), 12.0f, 3.0f, 0.0f);
	play (world, 2);
	g_assert_cmpuint (heard.harm, ==, LRG_WIRING_HARM_CUT);
	g_assert_cmpuint (heard.times, ==, 1);
	/* in the longer piece */
	g_assert_cmpfloat_with_epsilon (look (world, "Cable").where, 8.5 / 12.0, 1e-3);
	/* mended, it has the length that it needs now */
	(void) lrg_electric_part_component_renew (part (world, "Cable"));
	play (world, 10);
	g_assert_cmpuint (look (world, "Cable").harm, ==, 0);
	g_assert_cmpuint (heard.times, ==, 1);
}

/* A pillar is shot away under it, and takes the hook along.  What is far from the cable
 * does nothing to it. */
static void
test_wall (void)
{
	g_autofree gchar     *text = g_strconcat (line_text, pillar_text, NULL);
	g_autoptr(LrgWorld3D) world = load (text);
	const gdouble         low[3] = { 4.5, 1.0, 0.0 };
	const gdouble         side[3] = { 1.0, 0.0, 0.0 };
	Heard                 heard;
	guint                 i;

	play (world, 30);
	listen (world, "Cable", &heard);
	g_assert_cmpfloat (look (world, "Lamp").watts, >, 400.0);
	for (i = 0; i < 20 && heard.times == 0; i++)
	{
		strike (world, lrg_damage_event_new_impact (low, side, 8000.0, 40.0, 1.2));
		play (world, 30);
	}
	g_test_message ("%u blows", i);
	g_assert_cmpuint (i, >, 0);
	g_assert_cmpuint (heard.harm, ==, LRG_WIRING_HARM_CUT);
	g_assert_cmpfloat_with_epsilon (look (world, "Cable").where, 0.5, 1e-3);
	g_assert_cmpfloat (look (world, "Lamp").watts, <, 1e-6);
	/* one that is taken away does the same */
	{
		g_autoptr(LrgWorld3D) other = load (text);

		play (other, 30);
		listen (other, "Cable", &heard);
		lrg_world3d_remove_entity (other, lrg_world3d_find_by_name (other, "Pillar"));
		play (other, 3);
		g_assert_cmpuint (heard.harm, ==, LRG_WIRING_HARM_CUT);
	}
}

static void
take_away (LrgElectricPartComponent *is,
           LrgWiringHarm             harm,
           gpointer                  data)
{
	(void) harm;
	(void) lrg_world3d_remove_entity (data, lrg_component_get_entity (LRG_COMPONENT (is)));
	(void) lrg_world3d_remove_entity (data, lrg_world3d_find_by_name (data, "Lamp"));
	(void) lrg_world3d_remove_entity (data, lrg_world3d_find_by_name (data, "Electric"));
}

static void
douse (LrgElectricPartComponent *is,
       LrgWiringHarm             harm,
       gpointer                  data)
{
	LrgEntity3D *hearth = lrg_world3d_find_by_name (data, "Hearth");

	(void) is;
	(void) harm;
	if (hearth != NULL)
		(void) lrg_world3d_remove_entity (data, hearth);
}

/* Two cables tear in one step, and who hears of the first puts the fire out by which the
 * second is warmed. */
static void
test_doused (void)
{
	static const gchar second[] =
		"  - {name: Hearth, components: [{type: fire3d, props: {lit: false}}]}\n"
		"  - {name: Other, components: [{type: wire3d, props: {from: Grid, to: Lamp, slack: 0}}]}\n";
	g_autofree gchar     *text = g_strconcat (line_text, second, NULL);
	g_autoptr(LrgWorld3D) world = load (text);

	play (world, 3);
	g_assert_nonnull (lrg_fire_component_find (world));
	g_signal_connect (part (world, "Cable"), "harmed", G_CALLBACK (douse), world);
	g_signal_connect (part (world, "Other"), "harmed", G_CALLBACK (douse), world);
	lrg_entity3d_set_position_xyz (lrg_world3d_find_by_name (world, "Lamp"), 50.0f, 3.0f, 0.0f);
	play (world, 2);
	g_assert_null (lrg_fire_component_find (world));
	g_assert_cmpuint (look (world, "Cable").harm, ==, LRG_WIRING_HARM_CUT);
	g_assert_cmpuint (look (world, "Other").harm, ==, LRG_WIRING_HARM_CUT);
}

/* Everything goes away in the handler that hears of it. */
static void
test_handlers (void)
{
	guint way;

	for (way = 0; way < 3; way++)
	{
		g_autoptr(LrgWorld3D) world = load (line_text);
		const gdouble         at[3] = { 2.0, 3.0, -4.0 };
		const gdouble         to[3] = { 0.0, 0.0, 1.0 };
		const gfloat          here[3] = { 2.0f, 3.0f, 0.0f };

		play (world, 2);
		g_signal_connect (part (world, "Cable"), "harmed", G_CALLBACK (take_away), world);
		if (way == 0)
			strike (world, lrg_damage_event_new_projectile (at, to, 0.008, 400.0, 0.0045, 50.0));
		else if (way == 1)
			(void) lrg_wire_component_cut (part (world, "Cable"), here);
		else
			lrg_entity3d_set_position_xyz (lrg_world3d_find_by_name (world, "Lamp"), 20.0f, 3.0f, 0.0f);
		play (world, 5);
		g_assert_null (lrg_world3d_find_by_name (world, "Cable"));
		g_assert_null (lrg_electric_component_find (world));
	}
}

static LrgAirFlow *
air_of (LrgWorld3D *world)
{
	LrgAirFlowComponent *flow = lrg_air_flow_component_find (world);

	return flow != NULL ? lrg_air_flow_component_get_flow (flow) : NULL;
}

/* A switch that is opened lights gas, and not clean air. */
static void
test_gas (void)
{
	const gfloat middle[3] = { 0.0f, 1.2f, 0.0f };
	guint        with;

	for (with = 0; with < 2; with++)
	{
		g_autoptr(LrgWorld3D) world = load (room_text);
		LrgAirSample          now;
		gdouble               hottest = 0.0;
		guint                 i;

		for (i = 0; i < 2000 && (air_of (world) == NULL || !lrg_air_flow_sample (air_of (world), middle, &now) || now.room == 0); i++)
		{
			play (world, 1);
			g_usleep (2000);
		}
		g_assert_cmpuint (now.room, !=, 0);
		if (with == 1)
			(void) lrg_air_gas_release (lrg_air_flow_get_gas (air_of (world)), now.room, LRG_AIR_METHANE, 2.2, 293.15);
		play (world, 5);
		for (i = 0; i < 120; i++)
		{
			if (i == 10)
				(void) lrg_electric_part_component_set_closed (part (world, "Switch"), FALSE);
			play (world, 1);
			g_assert_true (lrg_air_flow_sample (air_of (world), middle, &now));
			if (i < 10)
				g_assert_cmpfloat (now.temperature, <, 310.0);
			hottest = MAX (hottest, now.temperature);
		}
		g_test_message ("%s: %.0f K", with == 1 ? "gas" : "air", hottest);
		if (with == 1)
			g_assert_cmpfloat (hottest, >, 1000.0);
		else
			g_assert_cmpfloat (hottest, <, 310.0);
	}
}

/* A cable that burns heats what is beside it. */
static void
test_fire (void)
{
	g_autoptr(LrgWorld3D) world = load (fire_text);
	LrgFireSystem        *fire;
	LrgWiringHeat         heat;
	gdouble               hottest = 0.0;
	Heard                 heard;
	guint                 i;
	guint                 k;

	play (world, 2);
	listen (world, "Cable", &heard);
	fire = lrg_fire_component_find (world);
	g_assert_nonnull (fire);
	for (i = 0; i < 60 * 120 && (heard.harm & LRG_WIRING_HARM_BURNT) == 0; i++)
		play (world, 1);
	g_assert_cmpuint (heard.harm & LRG_WIRING_HARM_BURNT, !=, 0);
	for (i = 0; i < 60 * 40; i++)
	{
		play (world, 1);
		for (k = 0; k < 16; k++)
		{
			const gdouble at[3] = { 0.125 + 0.25 * k, 3.0, 0.0 };

			hottest = MAX (hottest, lrg_fire_system_sample_temperature (fire, at));
		}
	}
	lrg_wiring_get_heat (lrg_electric_component_get_wiring (lrg_electric_component_find (world)), &heat);
	g_test_message ("%.0f kJ of insulation, %.0f K beside it", heat.burnt * 1e-3, hottest);
	g_assert_cmpfloat (heat.burnt, >, 1e4);
	g_assert_cmpfloat (hottest, >, 330.0);
}

/* Fire around a cable warms it, also when it is told to leave the air alone. */
static void
test_warmth (void)
{
	g_autoptr(LrgWorld3D) world = load (fire_text);
	const gdouble         at[3] = { 2.0, 3.0, 0.0 };
	gdouble               before;
	guint                 i;

	g_object_set (lrg_electric_component_find (world), "deterministic", TRUE, NULL);
	(void) lrg_electric_part_component_set_closed (part (world, "Oven"), FALSE);
	play (world, 10);
	before = look (world, "Cable").kelvin;
	for (i = 0; i < 600; i++)
	{
		(void) lrg_fire_system_ignite (lrg_fire_component_find (world), at, 1.5, 900.0);
		play (world, 1);
	}
	g_test_message ("%.0f K, then %.0f", before, look (world, "Cable").kelvin);
	g_assert_cmpfloat (look (world, "Cable").kelvin, >, before + 50.0);
}

static GBytes *
state_of (LrgWorld3D *world)
{
	g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new ();

	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (lrg_electric_component_find (world)), buffer);
	return lrg_state_buffer_to_bytes (buffer);
}

/* Taken back to any step, it goes on as it did: also a cable that has yet to lose its
 * hold. */
static void
test_state (void)
{
	g_autofree gchar     *text = g_strconcat (line_text, pillar_text, NULL);
	g_autoptr(LrgWorld3D) a = load (text);
	g_autoptr(LrgWorld3D) b = load (text);
	guint                 i;

	for (i = 0; i < 60; i++)
	{
		g_autoptr(GBytes)         now = state_of (a);
		g_autoptr(GBytes)         then = NULL;
		g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new_from_bytes (now);
		g_autoptr(GError)         error = NULL;
		LrgWorld3D               *both[2];
		guint                     k;

		g_assert_true (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (lrg_electric_component_find (b)), buffer, &error));
		g_assert_no_error (error);
		then = state_of (b);
		g_assert_true (g_bytes_equal (now, then));
		both[0] = a;
		both[1] = b;
		for (k = 0; k < 2; k++)
		{
			if (i == 30)
				(void) lrg_world3d_remove_entity (both[k], lrg_world3d_find_by_name (both[k], "Pillar"));
			play (both[k], 1);
		}
	}
	g_assert_cmpuint (look (a, "Cable").harm, ==, LRG_WIRING_HARM_CUT);
	g_assert_cmpuint (look (b, "Cable").harm, ==, LRG_WIRING_HARM_CUT);
}

/* A level that was just made takes up a state and is shot at before its first step: its
 * cable is cut as in the level that ran all along. */
static void
test_struck_early (void)
{
	g_autoptr(LrgWorld3D) a = load (line_text);
	g_autoptr(LrgWorld3D) b = load (line_text);
	const gdouble         at[3] = { 2.0, 3.0, -4.0 };
	const gdouble         to[3] = { 0.0, 0.0, 1.0 };
	LrgWorld3D           *both[2];
	guint                 k;

	play (a, 5);
	{
		g_autoptr(GBytes)         now = state_of (a);
		g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new_from_bytes (now);
		g_autoptr(GError)         error = NULL;

		g_assert_true (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (lrg_electric_component_find (b)), buffer, &error));
		g_assert_no_error (error);
	}
	both[0] = a;
	both[1] = b;
	for (k = 0; k < 2; k++)
	{
		strike (both[k], lrg_damage_event_new_projectile (at, to, 0.008, 400.0, 0.0045, 50.0));
		play (both[k], 2);
		g_assert_cmpuint (look (both[k], "Cable").harm, ==, LRG_WIRING_HARM_CUT);
	}
}

/* Every piece of a state is refused. */
static void
test_damaged (void)
{
	g_autoptr(LrgWorld3D) world = load (line_text);
	g_autoptr(GBytes)     whole = NULL;
	gsize                 n;

	play (world, 5);
	whole = state_of (world);
	for (n = 0; n < g_bytes_get_size (whole); n++)
	{
		g_autoptr(GBytes)         piece = g_bytes_new_from_bytes (whole, 0, n);
		g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new_from_bytes (piece);
		g_autoptr(GError)         error = NULL;
		g_autoptr(GBytes)         after = NULL;

		g_assert_false (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (lrg_electric_component_find (world)), buffer, &error));
		g_assert_nonnull (error);
		after = state_of (world);
		g_assert_true (g_bytes_equal (whole, after));
	}
}

/* Joules into a fire. */
static void
test_joules (void)
{
	g_autoptr(LrgDestructionWorld) world = lrg_destruction_world_new ();
	g_autoptr(LrgFireSystem)       fire = lrg_fire_system_new (world);
	const gdouble                  at[3] = { 0.1, 0.1, 0.1 };
	const gdouble                  off[3] = { NAN, 0.0, 0.0 };
	gdouble                        capacity;
	gdouble                        size;
	gdouble                        most;
	gdouble                        start = lrg_fire_system_sample_temperature (fire, at);
	gdouble                        by_kelvin;

	g_object_get (fire, "heat-capacity", &capacity, "cell-size", &size, "max-temperature", &most, NULL);
	by_kelvin = capacity * size * size * size;
	g_assert_cmpfloat (lrg_fire_system_add_heat (fire, at, 0.0), ==, 0.0);
	g_assert_cmpfloat (lrg_fire_system_add_heat (fire, at, -5.0), ==, 0.0);
	g_assert_cmpfloat (lrg_fire_system_add_heat (fire, at, NAN), ==, 0.0);
	g_assert_cmpfloat (lrg_fire_system_add_heat (fire, off, 1e5), ==, 0.0);
	/* a crumb makes no cell */
	g_assert_cmpfloat (lrg_fire_system_add_heat (fire, at, 0.5 * by_kelvin), ==, 0.0);
	g_assert_cmpfloat_with_epsilon (lrg_fire_system_add_heat (fire, at, 100.0 * by_kelvin), 100.0 * by_kelvin, 1e-6 * by_kelvin);
	g_assert_cmpfloat_with_epsilon (lrg_fire_system_sample_temperature (fire, at), start + 100.0, 1e-6);
	g_assert_cmpfloat_with_epsilon (lrg_fire_system_add_heat (fire, at, 0.5 * by_kelvin), 0.5 * by_kelvin, 1e-6 * by_kelvin);
	/* and it takes no more than it can */
	g_assert_cmpfloat_with_epsilon (lrg_fire_system_add_heat (fire, at, 1e12), (most - start - 100.5) * by_kelvin, 1e-3 * by_kelvin);
	g_assert_cmpfloat (lrg_fire_system_sample_temperature (fire, at), <=, most);
	g_assert_cmpfloat (lrg_fire_system_add_heat (fire, at, 1e6), <, 1e-3);
}

int
main (int    argc,
      char **argv)
{
	g_test_init (&argc, &argv, NULL);
	(void) lrg_engine_startup (lrg_engine_get_default (), NULL);
	g_test_add_func ("/electric-world/struck", test_struck);
	g_test_add_func ("/electric-world/ends", test_ends);
	g_test_add_func ("/electric-world/drawn", test_drawn);
	g_test_add_func ("/electric-world/torn", test_torn);
	g_test_add_func ("/electric-world/wall", test_wall);
	g_test_add_func ("/electric-world/handlers", test_handlers);
	g_test_add_func ("/electric-world/doused", test_doused);
	g_test_add_func ("/electric-world/struck-early", test_struck_early);
	g_test_add_func ("/electric-world/gas", test_gas);
	g_test_add_func ("/electric-world/fire", test_fire);
	g_test_add_func ("/electric-world/warmth", test_warmth);
	g_test_add_func ("/electric-world/state", test_state);
	g_test_add_func ("/electric-world/damaged", test_damaged);
	g_test_add_func ("/electric-world/joules", test_joules);
	return g_test_run ();
}
