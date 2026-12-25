/* test-air-world.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The parts of the Air epic across their seams, in levels: gas that leaks and
 * burns, water that floods in, boils and is pumped out, hulls, the sea, rafts and
 * swimmers; saved and loaded in the middle, and the books closed at the end.
 */

#include <math.h>
#include <string.h>
#include <glib/gstdio.h>
#include <libregnum.h>

#define STEP (1.0f / 60.0f)

#define WALL(name, x, y, z, sx, sy, sz) \
	"  - name: " name "\n    transform: {location: [" #x ", " #y ", " #z "]}\n" \
	"    visual: {kind: primitive, primitive: cube, params: {size_x: " #sx ", size_y: " #sy ", size_z: " #sz "}}\n"

#define LID(y) \
	"      - name: Lid\n        transform: {location: [0, " #y ", 0], rotation: [1.570796, 0, 0]}\n        components:\n" \
	"          - {type: hull-part3d, props: {size-x: 0.4, size-y: 0.4, size-z: 0.03, thickness: 0.03}}\n"

/* Two rooms of 4 x 2.5 x 4 m with an open door between them, a window in the right
 * one; a spring, a leak of propane, petrol that burns, a kettle, a pump. */
static const gchar house_text[] =
	"type: level\n"
	"name: house\n"
	"nodes:\n"
	WALL ("Floor", 0, -0.125, 0, 8.75, 0.25, 4.5)
	WALL ("Ceiling", 0, 2.625, 0, 8.75, 0.25, 4.5)
	WALL ("North", 0, 1.25, -2.125, 8.75, 2.5, 0.25)
	WALL ("South", 0, 1.25, 2.125, 8.75, 2.5, 0.25)
	WALL ("West", -4.25, 1.25, 0, 0.25, 2.5, 4)
	WALL ("East below", 4.25, 0.75, 0, 0.25, 1.5, 4)
	WALL ("East N", 4.25, 2, -1.25, 0.25, 1, 1.5)
	WALL ("East S", 4.25, 2, 1.25, 0.25, 1, 1.5)
	WALL ("Between N", 0, 1.25, -1.25, 0.25, 2.5, 1.5)
	WALL ("Between S", 0, 1.25, 1.25, 0.25, 2.5, 1.5)
	WALL ("Over The Door", 0, 2.25, 0, 0.25, 0.5, 1)
	"  - name: Air\n"
	"    transform: {location: [0, -0.5, 0]}\n"
	"    components:\n"
	"      - {type: air3d, props: {quality: medium, size-x: 12, size-y: 5, size-z: 8, sound: false, smoke: false}}\n"
	"  - name: Pond\n"
	"    transform: {location: [0, 1.5, 0]}\n"
	"    components:\n"
	"      - {type: liquid3d, props: {size-x: 9, size-y: 4, size-z: 5}}\n"
	"  - name: Spring\n"
	"    transform: {location: [-2, 0.05, 0]}\n"
	"    components:\n"
	"      - {type: liquid-source3d, props: {rate: 0.05, radius: 0.3}}\n"
	"  - name: Bond\n"
	"    components:\n"
	"      - {type: bond3d}\n"
	"  - name: Leak\n"
	"    transform: {location: [-2, 0.1, 1]}\n"
	"    components:\n"
	"      - {type: bond-source3d, props: {what: propane, rate: 4}}\n"
	"  - name: Spill\n"
	"    transform: {location: [2, 0.1, -1.5]}\n"
	"    components:\n"
	"      - {type: bond-source3d, props: {what: petrol, mass: 0.2, lit: true}}\n"
	"  - name: Kettle\n"
	"    transform: {location: [3, 0.8, 1.5]}\n"
	"    components:\n"
	"      - {type: vessel3d, props: {area: 0.03, height: 0.2, fill: 0.15, temperature: 370, watts: 8000, open-top: true}}\n"
	"  - name: Pump\n"
	"    transform: {location: [3.5, 0.02, 0]}\n"
	"    components:\n"
	"      - {type: pipe3d, props: {to-x: 2, to-y: 1.8, diameter: 0.08, pump-pressure: 60000, pump-flow: 0.02, open: 0, check: true}}\n";

/* A basin of 8 x 8 m in a hall, a box of steel afloat in it with a hole that opens,
 * and somebody who swims. */
static const gchar basin_text[] =
	"type: level\n"
	"name: basin\n"
	"nodes:\n"
	WALL ("Floor", 0, -0.25, 0, 10, 0.5, 10)
	"    physics: {body: static, shapes: [{kind: box, half_extents: [5, 0.25, 5]}]}\n"
	WALL ("Wall 1", 4.5, 2.5, 0, 1, 5, 10)
	WALL ("Wall 2", -4.5, 2.5, 0, 1, 5, 10)
	WALL ("Wall 3", 0, 2.5, 4.5, 10, 5, 1)
	WALL ("Wall 4", 0, 2.5, -4.5, 10, 5, 1)
	WALL ("Roof", 0, 5.25, 0, 10, 0.5, 10)
	"  - name: Air\n"
	"    transform: {location: [0, -1, 0]}\n"
	"    components:\n"
	"      - {type: air-flow3d, props: {size-x: 14, size-y: 9, size-z: 14, layers: true}}\n"
	"  - name: Pond\n"
	"    transform: {location: [0, 2.5, 0]}\n"
	"    components:\n"
	"      - {type: liquid3d, props: {size-x: 9, size-y: 5.4, size-z: 9, cell: 0.25}}\n"
	"  - name: Spring\n"
	"    transform: {location: [0, 0.05, 0]}\n"
	"    components:\n"
	"      - {type: liquid-source3d, props: {fill: 2.5, radius: 0.3}}\n"
	"  - name: Bond\n"
	"    components:\n"
	"      - {type: bond3d}\n"
	"  - name: House\n"
	"    transform: {location: [0, 2.4, 0]}\n"
	"    components:\n"
	"      - {type: rigid-body3d, props: {body-kind: dynamic, mass: 2500}}\n"
	"      - {type: ship3d, props: {mass: 2500}}\n"
	"      - {type: collider3d, props: {kind: box, half-extent-x: 1.0, half-extent-y: 0.6, half-extent-z: 0.8}}\n"
	"      - {type: hull3d, props: {sound: false, creep: 0}}\n"
	"    children:\n"
	"      - name: Room\n        components:\n"
	"          - {type: hull-room3d, props: {size-x: 1.9, size-y: 1.1, size-z: 1.5}}\n"
	"      - name: Side\n        transform: {location: [0, -0.3, 0.78]}\n        components:\n"
	"          - {type: hull-part3d, props: {size-x: 1.0, size-y: 0.4, size-z: 0.03, thickness: 0.03}}\n"
	LID (0.53);

/* The same box in a sea with waves, a raft, and a swimmer right under it. */
static const gchar sea_text[] =
	"type: level\n"
	"name: sea\n"
	"nodes:\n"
	"  - name: Ocean\n"
	"    components:\n"
	"      - {type: ocean3d, props: {wind-speed: 7, swell-height: 0.4, depth: 40, ground: false}}\n"
	"  - name: Air\n"
	"    components:\n"
	"      - {type: air3d, props: {quality: low, sound: false, smoke: false, size-x: 20, size-y: 12, size-z: 20}}\n"
	"  - name: Bond\n"
	"    components:\n"
	"      - {type: bond3d}\n"
	"  - name: House\n"
	"    transform: {location: [10, 0.1, 0]}\n"
	"    components:\n"
	"      - {type: rigid-body3d, props: {body-kind: dynamic, mass: 3600}}\n"
	"      - {type: ship3d, props: {mass: 3600}}\n"
	"      - {type: collider3d, props: {kind: box, half-extent-x: 1.2, half-extent-y: 0.6, half-extent-z: 1.1}}\n"
	"      - {type: hull3d, props: {sound: false, creep: 0}}\n"
	"    children:\n"
	"      - name: Room\n        components:\n"
	"          - {type: hull-room3d, props: {size-x: 2.3, size-y: 1.1, size-z: 2.1}}\n"
	"      - name: Side\n        transform: {location: [0, -0.3, 1.08]}\n        components:\n"
	"          - {type: hull-part3d, props: {size-x: 1.0, size-y: 0.4, size-z: 0.03, thickness: 0.03}}\n"
	LID (0.53)
	"  - name: Raft\n"
	"    transform: {location: [0, 0.2, 0]}\n"
	"    components:\n"
	"      - {type: raft3d, props: {well-length: 2, well-width: 1.5, well-height: 0.2, well-floor: 0.2}}\n"
	"      - {type: raft-part3d, props: {kind: foam, size-x: 3, size-y: 0.4, size-z: 2}}\n"
	"  - name: Swimmer\n"
	"    transform: {location: [0.2, -1.6, 0.1]}\n"
	"    components:\n"
	"      - {type: swimmer3d, props: {training: 0.6}}\n";

/* Frames as they are when a game stutters. */
static const gfloat uneven[] = { STEP, 0.004f, 0.05f, STEP, 0.011f, 0.033f, 0.002f, 0.1f, STEP, 0.024f };

static LrgWorld3D *
load (const gchar *text)
{
	g_autofree gchar    *path = NULL;
	g_autoptr(LrgLevel)  level = NULL;
	g_autoptr(GError)    error = NULL;
	LrgWorld3D          *world = lrg_world3d_new ();
	gint                 fd = g_file_open_tmp ("lrg-air-world-XXXXXX.rlevel", &path, &error);

	g_assert_no_error (error);
	(void) g_close (fd, NULL);
	g_assert_true (g_file_set_contents (path, text, -1, &error));
	level = lrg_level_load_world3d (path, world, &error);
	g_assert_no_error (error);
	g_assert_nonnull (level);
	(void) g_unlink (path);
	lrg_world3d_ensure_physics (world);
	return world;
}

static gpointer
part (LrgWorld3D  *world,
      const gchar *name,
      GType        type)
{
	LrgEntity3D *entity = lrg_world3d_find_by_name (world, name);

	g_assert_nonnull (entity);
	if (lrg_entity3d_get_component (entity, type) == NULL)
		g_error ("%s has no %s", name, g_type_name (type));
	return lrg_entity3d_get_component (entity, type);
}

/* As a level that has them says of its air-flow3d. */
static void
want_layers (LrgWorld3D *world)
{
	g_object_set (lrg_air_flow_component_find (world), "layers", TRUE, NULL);
}

static LrgBond *
bond_of (LrgWorld3D *world)
{
	return lrg_bond_component_get_bond (part (world, "Bond", LRG_TYPE_BOND_COMPONENT));
}

static LrgAirFlow *
flow_of (LrgWorld3D *world)
{
	return lrg_air_flow_component_get_flow (lrg_air_flow_component_find (world));
}

static LrgLiquidFlow *
water_of (LrgWorld3D *world)
{
	return lrg_liquid_component_get_flow (part (world, "Pond", LRG_TYPE_LIQUID_COMPONENT));
}

static void
run (LrgWorld3D *world,
     gdouble     seconds)
{
	guint i;

	for (i = 0; seconds > 1e-6; i++)
	{
		const gfloat step = uneven[i % G_N_ELEMENTS (uneven)];

		lrg_world3d_step (world, step);
		seconds -= step;
	}
}

/* A hole under the water, and a small one on top that lets the air out. */
static void
pierce (LrgHull *hull)
{
	g_assert_cmpuint (lrg_hull_find_part (hull, "Side"), >, 0);
	g_assert_cmpuint (lrg_hull_find_part (hull, "Lid"), >, 0);
	lrg_hull_pierce (hull, lrg_hull_find_part (hull, "Side"), NULL, 0.05);
	lrg_hull_pierce (hull, lrg_hull_find_part (hull, "Lid"), NULL, 0.006);
}

/* What of a ledger does not change: kg of all liquids, of all gases with what became
 * of them, and joules. */
typedef struct
{
	gdouble liquid;
	gdouble gas;
	gdouble made;
	gdouble energy;
	gdouble there;       /* kg of liquid, for the scale */
	gdouble air;
} Books;

static Books
books_of (LrgWorld3D *world)
{
	LrgBondLedger l;
	Books         b;
	guint         i;

	memset (&b, 0, sizeof b);
	lrg_bond_get_ledger (bond_of (world), &l);
	for (i = 0; i < LRG_BOND_MAX_LIQUIDS; i++)
	{
		b.liquid += l.liquid[i] + l.liquid_left[i] - l.liquid_made[i];
		b.made += l.liquid_made[i];
		b.there += l.liquid[i];
	}
	for (i = 0; i < LRG_AIR_N_SPECIES; i++)
	{
		b.gas += l.gas[i] + l.gas_left[i] - l.gas_made[i];
		b.made += l.gas_made[i];
		b.air += l.gas[i];
	}
	b.energy = l.energy + l.energy_left - l.heat - l.work;
	return b;
}

static void
assert_closed (const gchar *what,
               const Books *was,
               const Books *now,
               gdouble      joules)
{
	g_test_message ("%s: liquid %+.3g of %.4g kg, gas %+.3g of %.4g kg, made of nothing %.3g kg, energy %+.4g J", what, now->liquid - was->liquid, was->there,
	                now->gas - was->gas, was->air, now->made, now->energy - was->energy);
	g_assert_cmpfloat (fabs (now->liquid - was->liquid), <, 1e-6 * MAX (was->there + now->there, 1.0));
	g_assert_cmpfloat (fabs (now->gas - was->gas), <, 1e-6 * MAX (was->air + now->air, 1.0));
	g_assert_cmpfloat (fabs (now->made), <, 1e-6 * MAX (was->there + now->there, 1.0));
	g_assert_cmpfloat (fabs (now->energy - was->energy), <, joules);
}

static gchar *
save (LrgWorld3D  *world,
      const gchar *name,
      GType        type)
{
	g_autoptr(LrgSaveContext) context = lrg_save_context_new_for_save ();
	g_autoptr(GError)         error = NULL;
	gchar                    *text;

	g_assert_true (lrg_saveable_save (LRG_SAVEABLE (part (world, name, type)), context, &error));
	g_assert_no_error (error);
	text = lrg_save_context_to_string (context, &error);
	g_assert_no_error (error);
	return text;
}

static void
restore (LrgWorld3D  *world,
         const gchar *name,
         GType        type,
         const gchar *text)
{
	g_autoptr(GError)         error = NULL;
	g_autoptr(LrgSaveContext) context = lrg_save_context_new_for_load (text, &error);

	g_assert_no_error (error);
	g_assert_true (lrg_saveable_load (LRG_SAVEABLE (part (world, name, type)), context, &error));
	g_assert_no_error (error);
}

/* Gas leaks and burns, water comes in, boils, and is pumped out; in the middle the
 * game is saved and another one goes on from there. */
static void
test_house (void)
{
	g_autoptr(LrgWorld3D) world = load (house_text);
	g_autofree gchar     *text = NULL;
	const gfloat          low[3] = { -2.0f, 0.6f, 0.0f };
	const gfloat          high[3] = { -2.0f, 2.3f, 0.0f };
	LrgAirSample          below;
	LrgAirSample          above;
	LrgBondVessel         kettle;
	LrgBondLedger         l;
	Books                 was;
	Books                 now;
	gdouble               volume;
	guint                 turn;

	lrg_world3d_step (world, STEP);
	want_layers (world);
	(void) lrg_liquid_component_prepare (part (world, "Pond", LRG_TYPE_LIQUID_COMPONENT));
	run (world, 0.5);
	was = books_of (world);
	for (turn = 0; turn < 2; turn++)
	{
		run (world, 20.0);
		now = books_of (world);
		assert_closed (turn == 0 ? "leak, fire and flood" : "after loading", &was, &now, 2e-4 * fabs (was.energy));
		/* propane is heavier than air: there is more of it over the water than under the ceiling */
		g_assert_true (lrg_air_flow_sample (flow_of (world), low, &below));
		g_assert_true (lrg_air_flow_sample (flow_of (world), high, &above));
		g_test_message ("propane %.4f kg/m3 low, %.4f high; %.0f Pa, %.1f K", below.content[LRG_AIR_PROPANE], above.content[LRG_AIR_PROPANE], above.pressure,
		                above.temperature);
		g_assert_cmpfloat (below.content[LRG_AIR_PROPANE], >, above.content[LRG_AIR_PROPANE]);
		g_assert_cmpfloat (above.pressure, >, 9e4);
		g_assert_cmpfloat (above.pressure, <, 1.2e5);
		lrg_bond_get_ledger (bond_of (world), &l);
		g_assert_cmpfloat (l.gas_made[LRG_AIR_WATER_VAPOUR], >, 0.02);
		if (turn == 0)
		{
			LrgWorld3D *other;

			/* petrol has burnt */
			g_assert_cmpfloat (l.gas_made[LRG_AIR_CARBON_DIOXIDE], >, 0.05);
			volume = lrg_liquid_flow_get_volume (water_of (world));
			g_assert_cmpfloat (volume, >, 0.8);
			text = save (world, "Air", LRG_TYPE_AIR_COMPONENT);
			other = load (house_text);
			lrg_world3d_step (other, STEP);
			want_layers (other);
			(void) lrg_liquid_component_prepare (part (other, "Pond", LRG_TYPE_LIQUID_COMPONENT));
			restore (other, "Air", LRG_TYPE_AIR_COMPONENT, text);
			lrg_world3d_step (other, STEP);
			g_assert_cmpfloat (fabs (lrg_liquid_flow_get_volume (water_of (other)) - volume), <, 0.02);
			g_assert_true (lrg_vessel_component_get_state (part (world, "Kettle", LRG_TYPE_VESSEL_COMPONENT), &kettle));
			{
				LrgBondVessel same;

				g_assert_true (lrg_vessel_component_get_state (part (other, "Kettle", LRG_TYPE_VESSEL_COMPONENT), &same));
				g_assert_cmpfloat_with_epsilon (same.liquid[0], kettle.liquid[0], 0.05);
			}
			g_clear_object (&world);
			world = other;
			was = books_of (world);
		}
	}
	/* and out again */
	g_object_set (part (world, "Spring", LRG_TYPE_LIQUID_SOURCE_COMPONENT), "rate", 0.0f, NULL);
	g_object_set (part (world, "Leak", LRG_TYPE_BOND_SOURCE_COMPONENT), "rate", 0.0f, NULL);
	g_object_set (part (world, "Pump", LRG_TYPE_PIPE_COMPONENT), "open", 1.0f, NULL);
	volume = lrg_liquid_flow_get_volume (water_of (world));
	run (world, 30.0);
	now = books_of (world);
	assert_closed ("pumped out", &was, &now, 2e-4 * fabs (was.energy));
	g_test_message ("%.2f m3 of %.2f are left", lrg_liquid_flow_get_volume (water_of (world)), volume);
	g_assert_cmpfloat (lrg_liquid_flow_get_volume (water_of (world)), <, volume - 0.3);
}

/* The mean level of the basin over two seconds, for it sways. */
static gdouble
level_of (LrgWorld3D *world)
{
	gdouble sum = 0.0;
	guint   i;
	guint   k;

	for (i = 0; i < 120; i++)
	{
		lrg_world3d_step (world, STEP);
		for (k = 0; k < 64; k++)
		{
			const gfloat    at[3] = { -3.5f + (gfloat) (k % 8u), 1.0f, -3.5f + (gfloat) (k / 8u) };
			LrgLiquidSample s;

			g_assert_true (lrg_liquid_field_sample (LRG_LIQUID_FIELD (water_of (world)), at, &s));
			sum += s.surface;
		}
	}
	return sum / (120.0 * 64.0);
}

/* A hull that leaks in a basin that has an end: the water in it is missing outside,
 * its air comes up as bubbles, and it is all in one ledger. */
static void
test_basin (void)
{
	g_autoptr(LrgWorld3D) world = load (basin_text);
	LrgHull              *hull;
	LrgAirSample          air;
	gfloat                at[3];
	gdouble               volume;
	gdouble               surface;
	gdouble               before;
	gdouble               water;
	Books                 was;
	Books                 now;

	lrg_world3d_step (world, STEP);
	(void) lrg_liquid_component_prepare (part (world, "Pond", LRG_TYPE_LIQUID_COMPONENT));
	lrg_world3d_step (world, STEP);
	(void) lrg_hull_component_prepare (part (world, "House", LRG_TYPE_HULL_COMPONENT));
	run (world, 4.0);
	hull = lrg_hull_component_get_hull (part (world, "House", LRG_TYPE_HULL_COMPONENT));
	g_assert_nonnull (hull);
	volume = lrg_liquid_flow_get_volume (water_of (world));
	surface = level_of (world);
	/* 2.5 t of it afloat raise 64 m2 */
	g_test_message ("%.4f m, %.4f without the box", surface, volume / 64.0);
	g_assert_cmpfloat_with_epsilon (surface - volume / 64.0, 2500.0 / 998.2 / 64.0, 0.004);
	/* the air of its room is that of the hull, not of the hall */
	lrg_entity3d_get_world_position (lrg_world3d_find_by_name (world, "Room"), at);
	g_assert_true (lrg_air_flow_sample (flow_of (world), at, &air));
	g_assert_false (air.outside);
	{
		LrgAirSample own;

		g_assert_cmpuint (lrg_hull_sample (hull, at, &own, NULL), >, 0);
		g_assert_cmpfloat (fabs (air.pressure - own.pressure), <, 1e-3 * own.pressure);
		g_assert_cmpfloat_with_epsilon (air.content[LRG_AIR_OXYGEN], own.content[LRG_AIR_OXYGEN], 1e-6f);
	}
	was = books_of (world);
	before = surface;
	pierce (hull);
	run (world, 20.0);
	{
		LrgHullRoomState room;

		g_assert_true (lrg_hull_get_room (hull, 1, &room));
		water = room.water;
	}
	now = books_of (world);
	g_test_message ("%.0f kg in the hull, %.0f kg missing outside", water, 998.2 * (volume - lrg_liquid_flow_get_volume (water_of (world))));
	g_assert_cmpfloat (water, >, 300.0);
	g_assert_cmpfloat (fabs (water - 998.2 * (volume - lrg_liquid_flow_get_volume (water_of (world)))), <, 0.01 * water + 5.0);
	/* what the hull has and has not yet told is a litre at most */
	g_assert_cmpfloat (fabs (now.liquid - was.liquid), <, 1.5);
	g_assert_cmpfloat (fabs (now.gas - was.gas), <, 0.02);
	surface = level_of (world);
	/* afloat or not, it is 2.5 t with what is in it: afloat the level is as before */
	lrg_entity3d_get_world_position (lrg_world3d_find_by_name (world, "House"), at);
	g_test_message ("level %.4f, %.4f before; the box at %.2f", surface, before, at[1]);
	g_assert_cmpfloat (surface, <, before + 0.012);
	g_assert_cmpfloat (surface, >, before - 0.04);
}

/* Somebody who swims raises the water and breathes what is over it. */
static void
test_swimmer (void)
{
	g_autoptr(LrgWorld3D)          world = load (basin_text);
	g_autoptr(LrgEntity3D)         person = lrg_entity3d_new_with_name ("Swimmer");
	g_autoptr(LrgSwimmerComponent) man = lrg_swimmer_component_new ();
	const gfloat                   over[3] = { -2.0f, 4.0f, 2.0f };
	LrgSwimmerState                state;
	LrgAirSample                   air;
	gdouble                        level[2];
	gdouble                        volume;
	gdouble                        oxygen;

	g_assert_true (lrg_world3d_remove_entity (world, lrg_world3d_find_by_name (world, "House")));
	lrg_world3d_step (world, STEP);
	(void) lrg_liquid_component_prepare (part (world, "Pond", LRG_TYPE_LIQUID_COMPONENT));
	run (world, 3.0);
	level[0] = level_of (world);
	lrg_entity3d_set_position_xyz (person, 1.0f, 2.3f, 1.0f);
	lrg_entity3d_add_component (person, LRG_COMPONENT (man));
	lrg_world3d_add_entity (world, person);
	run (world, 6.0);
	level[1] = level_of (world);
	lrg_swimmer_get_state (lrg_swimmer_component_get_swimmer (man), &state);
	/* what is under water of a body that weighs so much and is lifted so much */
	volume = (state.lift / 9.81 + lrg_swimmer_get_mass (lrg_swimmer_component_get_swimmer (man))) / 998.2 * state.submerged;
	g_test_message ("%.1f l of somebody raise 64 m2 by %.2f mm", 1e3 * volume, 1e3 * (level[1] - level[0]));
	g_assert_cmpfloat_with_epsilon (level[1] - level[0], volume / 64.0, 2.5e-4);
	oxygen = state.oxygen;
	g_assert_cmpfloat (oxygen, >, 0.9);
	/* something has used up most of the oxygen of the hall */
	g_assert_true (lrg_air_flow_sample (flow_of (world), over, &air));
	(void) lrg_air_gas_release (lrg_air_flow_get_gas (flow_of (world)), air.room, LRG_AIR_OXYGEN, -35.0, 293.0);
	run (world, 60.0);
	lrg_swimmer_get_state (lrg_swimmer_component_get_swimmer (man), &state);
	g_test_message ("blood %.2f full of oxygen, %.2f after a minute in bad air", oxygen, state.oxygen);
	g_assert_cmpfloat (state.oxygen, <, oxygen - 0.15);
}

/* A hull that fills in a sea with waves, a raft over a swimmer; saved, loaded, and it
 * goes on. */
static void
test_sea (void)
{
	g_autoptr(LrgWorld3D) world = load (sea_text);
	const gchar *const    names[] = { "Ocean", "Raft", "Swimmer", "Air" };
	const GType           types[] = { LRG_TYPE_OCEAN_COMPONENT, LRG_TYPE_RAFT_COMPONENT, LRG_TYPE_SWIMMER_COMPONENT, LRG_TYPE_AIR_COMPONENT };
	LrgSwimmerState       state;
	LrgOcean             *ocean;
	LrgHull              *hull;
	LrgHullRoomState      room;
	Books                 was;
	Books                 now;
	gdouble               kg;
	gdouble               moved = 0.0;
	gfloat                at[3];
	gfloat                raft[3];
	guint                 i;

	lrg_world3d_step (world, STEP);
	(void) lrg_hull_component_prepare (part (world, "House", LRG_TYPE_HULL_COMPONENT));
	run (world, 5.0);
	was = books_of (world);
	hull = lrg_hull_component_get_hull (part (world, "House", LRG_TYPE_HULL_COMPONENT));
	ocean = lrg_ocean_component_get_ocean (part (world, "Ocean", LRG_TYPE_OCEAN_COMPONENT));
	/* it floats */
	lrg_entity3d_get_world_position (lrg_world3d_find_by_name (world, "House"), at);
	g_assert_cmpfloat (fabsf (at[1] - lrg_ocean_get_height (ocean, at[0], at[2])), <, 1.0f);
	/* who was under the raft has come up beside it, awake */
	lrg_swimmer_get_state (lrg_swimmer_component_get_swimmer (part (world, "Swimmer", LRG_TYPE_SWIMMER_COMPONENT)), &state);
	g_assert_true (state.conscious);
	pierce (hull);
	/* the sea is pressed aside by all that is in it, and by nothing twice */
	for (i = 0; i < 120; i++)
	{
		const LrgSeaPatch *patch = lrg_ocean_get_patch (ocean);

		lrg_world3d_step (world, STEP);
		g_assert_nonnull (patch);
		lrg_entity3d_get_world_position (lrg_world3d_find_by_name (world, "Raft"), raft);
		moved = MAX (moved, fabs (lrg_ocean_get_height (ocean, raft[0], raft[2]) - lrg_sea_get_height (lrg_ocean_get_sea (ocean), raft[0], raft[2])));
	}
	g_test_message ("the raft presses the sea %.3f m", moved);
	g_assert_cmpfloat (moved, >, 0.005);
	g_assert_cmpfloat (moved, <, 1.5);
	/* saved in the middle of it */
	g_assert_true (lrg_hull_get_room (hull, 1, &room));
	kg = room.water;
	g_assert_cmpfloat (kg, >, 30.0);
	now = books_of (world);
	g_assert_cmpfloat (fabs (now.liquid - was.liquid), <, 1.0);
	g_assert_cmpfloat (fabs (now.gas - was.gas), <, 0.02 + 1e-6 * was.air);
	{
		LrgWorld3D *other = load (sea_text);

		lrg_world3d_step (other, STEP);
		(void) lrg_hull_component_prepare (part (other, "House", LRG_TYPE_HULL_COMPONENT));
		lrg_entity3d_get_world_position (lrg_world3d_find_by_name (world, "House"), at);
		for (i = 0; i < G_N_ELEMENTS (names); i++)
		{
			g_autofree gchar *text = save (world, names[i], types[i]);

			restore (other, names[i], types[i], text);
		}
		{
			const gfloat upright[4] = { 0.0f, 0.0f, 0.0f, 1.0f };

			/* where bodies are is the game's to save */
			g_assert_true (lrg_dynamics_world_set_pose (lrg_world3d_get_physics (other),
			                                            lrg_rigid_body_component_get_body_id (part (other, "House", LRG_TYPE_RIGID_BODY_COMPONENT)), at, upright, NULL));
		}
		lrg_world3d_step (other, STEP);
		g_clear_object (&world);
		world = other;
	}
	hull = lrg_hull_component_get_hull (part (world, "House", LRG_TYPE_HULL_COMPONENT));
	ocean = lrg_ocean_component_get_ocean (part (world, "Ocean", LRG_TYPE_OCEAN_COMPONENT));
	g_assert_true (lrg_hull_get_room (hull, 1, &room));
	g_test_message ("%.0f kg in the hull when it was saved, %.0f loaded", kg, room.water);
	g_assert_cmpfloat_with_epsilon (room.water, kg, 0.1 * kg + 20.0);
	was = books_of (world);
	/* its air leaves through the lid: into the sky while that is dry, and up through the sea
	 * once it is not */
	{
		gboolean bubbles = FALSE;
		guint    turn;

		for (turn = 0; turn < 104; turn++)
		{
			guint n;

			run (world, 0.5);
			lrg_entity3d_get_world_position (lrg_world3d_find_by_name (world, "Lid"), at);
			(void) lrg_bond_get_bubbles (bond_of (world), &n);
			if (at[1] < lrg_sea_get_height (lrg_ocean_get_sea (ocean), at[0], at[2]) - 1.0f)
				bubbles = bubbles || n > 0;
		}
		g_assert_true (bubbles);
	}
	now = books_of (world);
	g_assert_cmpfloat (fabs (now.liquid - was.liquid), <, 1.0);
	g_assert_cmpfloat (fabs (now.gas - was.gas), <, 0.02 + 1e-6 * was.air);
	/* it is full enough to be gone, and the raft is where it belongs */
	g_assert_true (lrg_hull_get_room (hull, 1, &room));
	lrg_entity3d_get_world_position (lrg_world3d_find_by_name (world, "House"), at);
	lrg_entity3d_get_world_position (lrg_world3d_find_by_name (world, "Raft"), raft);
	g_test_message ("%.0f kg in the hull at %.1f m; raft at %.2f", room.water, at[1], raft[1]);
	g_assert_cmpfloat (room.water, >, 2000.0);
	g_assert_cmpfloat (at[1], <, -3.0f);
	g_assert_cmpfloat (fabsf (raft[1] - lrg_ocean_get_height (ocean, raft[0], raft[2])), <, 1.0f);
	lrg_swimmer_get_state (lrg_swimmer_component_get_swimmer (part (world, "Swimmer", LRG_TYPE_SWIMMER_COMPONENT)), &state);
	g_assert_true (isfinite (state.oxygen) && isfinite (state.core));
}

/* Who opens the hatch of a boat in a hall has the air of the hall in the boat: as much of it,
 * and what is in it. */
static void
test_hatch (gconstpointer data)
{
	const gboolean        joined = data != NULL;
	g_autoptr(GString)    text = g_string_new (basin_text);
	g_autoptr(LrgWorld3D) world = NULL;
	const gfloat          over[3] = { -2.0f, 3.2f, 2.0f };
	LrgHull              *hull;
	LrgHullRoomState      room;
	LrgAirSample          hall;
	LrgBondLedger         l;
	Books                 was;
	Books                 now;
	gdouble               left = 0.0;

	memset (&was, 0, sizeof was);
	if (!joined)
		g_assert_cmpuint (g_string_replace (text, "      - {type: bond3d}\n", "      - {type: air-surface3d}\n", 1), ==, 1);
	world = load (text->str);
	lrg_world3d_step (world, STEP);
	(void) lrg_liquid_component_prepare (part (world, "Pond", LRG_TYPE_LIQUID_COMPONENT));
	lrg_world3d_step (world, STEP);
	(void) lrg_hull_component_prepare (part (world, "House", LRG_TYPE_HULL_COMPONENT));
	run (world, 2.0);
	hull = lrg_hull_component_get_hull (part (world, "House", LRG_TYPE_HULL_COMPONENT));
	/* a fire has used the air of the hall, and more has been let in */
	g_assert_true (lrg_air_flow_sample (flow_of (world), over, &hall));
	(void) lrg_air_gas_release (lrg_air_flow_get_gas (flow_of (world)), hall.room, LRG_AIR_CARBON_DIOXIDE, 60.0, 290.0);
	run (world, 1.0);
	g_assert_true (lrg_hull_get_room (hull, 1, &room));
	g_assert_cmpfloat (room.air.content[LRG_AIR_CARBON_DIOXIDE], <, 0.002);
	if (joined)
	{
		was = books_of (world);
		lrg_bond_get_ledger (bond_of (world), &l);
		left = l.gas_left[LRG_AIR_NITROGEN];
	}
	lrg_hull_set_door (hull, lrg_hull_find_part (hull, "Lid"), 1.0);
	run (world, 60.0);
	g_assert_true (lrg_air_flow_sample (flow_of (world), over, &hall));
	g_assert_true (lrg_hull_get_room (hull, 1, &room));
	g_test_message ("hall %.0f Pa, %.4f kg/m3 of CO2; boat %.0f Pa, %.4f", hall.pressure, hall.content[LRG_AIR_CARBON_DIOXIDE], room.air.pressure,
	                room.air.content[LRG_AIR_CARBON_DIOXIDE]);
	g_assert_cmpfloat (hall.pressure, >, 1.1e5);
	g_assert_cmpfloat (fabs (room.air.pressure - hall.pressure), <, 500.0);
	g_assert_cmpfloat (room.air.content[LRG_AIR_CARBON_DIOXIDE], >, 0.02);
	if (!joined)
		return;
	/* none of it came from outside the hall */
	now = books_of (world);
	lrg_bond_get_ledger (bond_of (world), &l);
	g_assert_cmpfloat (fabs (l.gas_left[LRG_AIR_NITROGEN] - left), <, 1e-6);
	g_assert_cmpfloat (fabs (now.gas - was.gas), <, 1e-6);
}

static guint64
serial_of (LrgWorld3D *world)
{
	g_autoptr(LrgAirSnapshot) place = lrg_air_grid_ref_snapshot (lrg_air_flow_get_grid (flow_of (world)));

	return lrg_air_snapshot_get_serial (place);
}

/* A box with a hole in its side stands in a closed hall that fills: half way, and up to its
 * roof, the air in it is pressed as the water at the hole is. */
static void
test_drowned (void)
{
	const gfloat          hole[3] = { 0.0f, -0.3f, 0.78f };       /* in the hull, which is at 1.3 */
	const gfloat          middle[3] = { 0.0f, 0.3f, 0.0f };
	const gfloat          beside[3] = { 0.0f, 1.0f, 1.6f };
	g_autoptr(GString)    text = g_string_new (basin_text);
	g_autoptr(LrgWorld3D) world = NULL;
	LrgHull              *hull;
	LrgHullRoomState      room;
	guint                 turn;

	g_assert_cmpuint (g_string_replace (text, "location: [0, 2.4, 0]", "location: [0, 1.3, 0]", 1), ==, 1);
	g_assert_cmpuint (g_string_replace (text, "body-kind: dynamic", "body-kind: kinematic", 1), ==, 1);
	world = load (text->str);
	lrg_world3d_step (world, STEP);
	(void) lrg_liquid_component_prepare (part (world, "Pond", LRG_TYPE_LIQUID_COMPONENT));
	lrg_world3d_step (world, STEP);
	(void) lrg_hull_component_prepare (part (world, "House", LRG_TYPE_HULL_COMPONENT));
	hull = lrg_hull_component_get_hull (part (world, "House", LRG_TYPE_HULL_COMPONENT));
	lrg_hull_pierce (hull, lrg_hull_find_part (hull, "Side"), hole, 0.03);
	for (turn = 0; turn < 3; turn++)
	{
		gdouble outside;

		run (world, 25.0);
		g_assert_true (lrg_hull_get_room (hull, 1, &room));
		outside = lrg_bond_get_pressure (bond_of (world), beside, NULL);
		g_test_message ("%.1f m3 of water: %.0f Pa at the hole, %.0f in the box over %.0f kg", lrg_liquid_flow_get_volume (water_of (world)), outside,
		                room.air.pressure, room.water);
		/* and the water in it has risen to over the hole */
		g_assert_cmpfloat (fabs (room.air.pressure + 1000.0 * 9.81 * MAX (room.level - 1.0, 0.0) - outside), <, 0.02 * outside);
		if (turn < 2)
			(void) lrg_liquid_flow_add_volume (water_of (world), middle, 20.0f, turn == 0 ? 80.0f : 72.0f, NULL);
	}
	g_assert_cmpfloat (room.air.pressure, >, 3e5);
	/* What is drawn of its leak is no wall that makes the place anew in every frame.  And when
	 * something does move, outside of the hall, the last of the air in there stays as it is. */
	{
		const gfloat              high[3] = { -2.0f, 4.95f, 2.0f };
		g_autoptr(LrgEntity3D)    moth = lrg_entity3d_new_with_name ("Moth");
		g_autoptr(LrgMeshRendererComponent) cube = lrg_mesh_renderer_component_new_primitive (LRG_PRIMITIVE_CUBE);
		guint64                   serial;
		guint                     i;
		LrgAirSample              was;
		LrgAirSample              now;

		serial = serial_of (world);
		run (world, 1.0);
		g_assert_cmpuint (serial_of (world), ==, serial);
		lrg_entity3d_add_component (moth, LRG_COMPONENT (cube));
		lrg_world3d_add_entity (world, moth);
		g_assert_true (lrg_air_flow_sample (flow_of (world), high, &was));
		for (i = 0; i < 40; i++)
		{
			lrg_entity3d_set_position_xyz (moth, 6.0f, 0.5f + 0.5f * (gfloat) (i % 4u), 6.0f);
			lrg_world3d_step (world, STEP);
			g_assert_true (lrg_air_flow_sample (flow_of (world), high, &now));
			g_assert_cmpfloat (fabs (now.pressure - was.pressure), <, 0.02 * was.pressure);
			was = now;
		}
		g_assert_cmpuint (serial_of (world), >, serial + 5u);
	}
}

/* A strongbox in the cabin of a wreck: the sea is not around it until the cabin is full. */
static void
test_hold (void)
{
	static const gchar text[] =
		"type: level\n"
		"name: hold\n"
		"nodes:\n"
		"  - name: Sea\n    components:\n      - {type: sea-column3d, props: {size: 4000, depth: 1000}}\n"
		"  - name: Bond\n    components:\n      - {type: bond3d}\n"
		"  - name: Small\n    transform: {location: [0, -31.3, 0]}\n    components:\n      - {type: hull3d, props: {sound: false, creep: 0}}\n"
		"    children:\n"
		"      - name: Box\n        components:\n          - {type: hull-room3d, props: {size-x: 1, size-y: 1, size-z: 1}}\n"
		"      - name: Small Side\n        transform: {location: [0, 0, 0.52]}\n        components:\n"
		"          - {type: hull-part3d, props: {size-x: 0.5, size-y: 0.5, size-z: 0.03, thickness: 0.03}}\n"
		"  - name: Big\n    transform: {location: [0, -30, 0]}\n    components:\n      - {type: hull3d, props: {sound: false, creep: 0}}\n"
		"    children:\n"
		"      - name: Cabin\n        components:\n          - {type: hull-room3d, props: {size-x: 6, size-y: 4, size-z: 6}}\n"
		"      - name: Big Side\n        transform: {location: [0, 0, 3.05]}\n        components:\n"
		"          - {type: hull-part3d, props: {size-x: 1, size-y: 1, size-z: 0.05, thickness: 0.05}}\n";
	g_autoptr(LrgWorld3D) world = load (text);
	const gfloat          in_box[3] = { 0.0f, -31.3f, 0.0f };
	LrgHull              *big;
	LrgHull              *small;
	LrgHullRoomState      cabin;
	LrgHullRoomState      box;
	Books                 was;
	Books                 now;

	lrg_world3d_step (world, STEP);
	big = lrg_hull_component_get_hull (part (world, "Big", LRG_TYPE_HULL_COMPONENT));
	small = lrg_hull_component_get_hull (part (world, "Small", LRG_TYPE_HULL_COMPONENT));
	lrg_hull_pierce (small, 1, NULL, 0.05);
	was = books_of (world);
	run (world, 10.0);
	g_assert_true (lrg_hull_get_room (big, 1, &cabin));
	g_assert_true (lrg_hull_get_room (small, 1, &box));
	g_test_message ("dry: cabin %.0f Pa, box %.0f Pa and %.1f kg", cabin.air.pressure, box.air.pressure, box.water);
	g_assert_cmpfloat (box.water, ==, 0.0);
	g_assert_cmpfloat (fabs (box.air.pressure - cabin.air.pressure), <, 50.0);
	/* and who asks what is breathed in the box is told of the box */
	g_assert_true (lrg_hull_component_find (world, in_box) == part (world, "Small", LRG_TYPE_HULL_COMPONENT));
	lrg_hull_pierce (big, 1, NULL, 0.2);
	run (world, 40.0);
	g_assert_true (lrg_hull_get_room (big, 1, &cabin));
	g_assert_true (lrg_hull_get_room (small, 1, &box));
	now = books_of (world);
	g_test_message ("flooded: cabin %.0f kg, box %.1f kg", cabin.water, box.water);
	g_assert_cmpfloat (box.water, >, 500.0);
	g_assert_cmpfloat (fabs (now.liquid - was.liquid), <, 1e-6);
	g_assert_cmpfloat (fabs (now.gas - was.gas), <, 1e-6);
	g_assert_cmpfloat (fabs (now.energy - was.energy), <, 1e-6 * fabs (was.energy) + 1.0);
}

/* The last state of a leaking hull is loaded again in the same level: the water around it is
 * the game's to restore, and has not to pay for it twice.  And what is pumped out lands on the
 * floor when nothing else is there. */
static void
test_reload (void)
{
	g_autoptr(LrgWorld3D) world = load (basin_text);
	g_autoptr(GBytes)     state = NULL;
	LrgHullComponent     *house;
	LrgHull              *hull;
	LrgHullRoomState      room;
	gdouble               volume;
	guint                 pump;
	const gfloat          low[3] = { 0.0f, -0.5f, 0.0f };

	lrg_world3d_step (world, STEP);
	(void) lrg_liquid_component_prepare (part (world, "Pond", LRG_TYPE_LIQUID_COMPONENT));
	lrg_world3d_step (world, STEP);
	house = part (world, "House", LRG_TYPE_HULL_COMPONENT);
	(void) lrg_hull_component_prepare (house);
	run (world, 1.0);
	hull = lrg_hull_component_get_hull (house);
	state = lrg_hull_component_make_state (house);
	pierce (hull);
	run (world, 15.0);
	g_assert_true (lrg_hull_get_room (hull, 1, &room));
	g_assert_cmpfloat (room.water, >, 300.0);
	volume = lrg_liquid_flow_get_volume (water_of (world));
	g_assert_true (lrg_hull_component_apply_state (house, state));
	run (world, 0.2);
	g_test_message ("%.0f kg were in it; the basin has %+.1f l", room.water, 1e3 * (lrg_liquid_flow_get_volume (water_of (world)) - volume));
	g_assert_cmpfloat (fabs (lrg_liquid_flow_get_volume (water_of (world)) - volume), <, 0.005);
	/* the basin runs dry, and then the boat is pumped out */
	lrg_hull_set_water (hull, 1, 0.3);
	run (world, 0.2);
	{
		const gfloat middle[3] = { 0.0f, 0.3f, 0.0f };

		(void) lrg_liquid_flow_add_volume (water_of (world), middle, 20.0f, -1000.0f, NULL);
	}
	g_assert_cmpfloat (lrg_liquid_flow_get_volume (water_of (world)), <, 0.01);
	run (world, 0.2);
	volume = lrg_liquid_flow_get_volume (water_of (world));
	g_assert_true (lrg_hull_get_room (hull, 1, &room));
	pump = lrg_hull_add_pump (hull, "bilge", 1, LRG_HULL_SEA, low, 0.05, 1e5, FALSE);
	lrg_hull_set_pump (hull, pump, 1.0);
	run (world, 10.0);
	{
		LrgHullRoomState after;

		g_assert_true (lrg_hull_get_room (hull, 1, &after));
		g_test_message ("%.0f kg pumped onto the floor, which has %.0f", room.water - after.water, 998.2 * (lrg_liquid_flow_get_volume (water_of (world)) - volume));
		g_assert_cmpfloat (room.water - after.water, >, 200.0);
		g_assert_cmpfloat (fabs (998.2 * (lrg_liquid_flow_get_volume (water_of (world)) - volume) - (room.water - after.water)), <, 2.0);
	}
}

/* A crate that is let down into the water of a closed room had its place in the room before:
 * the water rises, and the air is pressed no more than it was.  And who drains the room gets
 * the water in it, not that and the crate. */
static void
test_crate (void)
{
	static const gchar text[] =
		"type: level\n"
		"name: crate\n"
		"nodes:\n"
		WALL ("Floor", 0, -0.25, 0, 5, 0.5, 5)
		WALL ("Wall 1", 2.25, 1.25, 0, 0.5, 2.5, 5)
		WALL ("Wall 2", -2.25, 1.25, 0, 0.5, 2.5, 5)
		WALL ("Wall 3", 0, 1.25, 2.25, 5, 2.5, 0.5)
		WALL ("Wall 4", 0, 1.25, -2.25, 5, 2.5, 0.5)
		WALL ("Roof", 0, 2.75, 0, 5, 0.5, 5)
		"  - name: Air\n    transform: {location: [0, -1, 0]}\n    components:\n"
		"      - {type: air-flow3d, props: {size-x: 8, size-y: 6, size-z: 8}}\n"
		"  - name: Pond\n    transform: {location: [0, 1.25, 0]}\n    components:\n"
		"      - {type: liquid3d, props: {size-x: 4.5, size-y: 3.4, size-z: 4.5, cell: 0.25}}\n"
		"  - name: Spring\n    transform: {location: [0, 0.05, 0]}\n    components:\n"
		"      - {type: liquid-source3d, props: {fill: 1.2, radius: 0.3}}\n"
		"  - name: Bond\n    components:\n      - {type: bond3d}\n"
		"  - name: Crate\n    transform: {location: [0, 2, 0]}\n    components:\n"
		"      - {type: rigid-body3d, props: {body-kind: kinematic, mass: 3000}}\n"
		"      - {type: collider3d, props: {kind: box, half-extent-x: 0.7, half-extent-y: 0.4, half-extent-z: 0.7}}\n";
	g_autoptr(LrgWorld3D) world = load (text);
	const gfloat          high[3] = { -1.3f, 2.3f, -1.3f };
	const gfloat          beside[3] = { 1.4f, 0.5f, 1.4f };
	const gfloat          middle[3] = { 0.0f, 0.3f, 0.0f };
	LrgLiquidSample       water;
	LrgAirSample          air;
	gdouble               pressure;
	gdouble               volume;
	gfloat                surface;
	guint                 i;

	lrg_world3d_step (world, STEP);
	(void) lrg_liquid_component_prepare (part (world, "Pond", LRG_TYPE_LIQUID_COMPONENT));
	run (world, 1.0);
	g_assert_true (lrg_air_flow_sample (flow_of (world), high, &air));
	g_assert_true (lrg_liquid_field_sample (LRG_LIQUID_FIELD (water_of (world)), beside, &water));
	pressure = air.pressure;
	surface = water.surface;
	for (i = 0; i < 360; i++)
	{
		lrg_entity3d_set_position_xyz (lrg_world3d_find_by_name (world, "Crate"), 0.0f, 2.0f - 1.55f * (gfloat) (i + 1u) / 360.0f, 0.0f);
		lrg_world3d_step (world, STEP);
		g_assert_true (lrg_air_flow_sample (flow_of (world), high, &air));
		g_assert_cmpfloat (fabs (air.pressure - pressure), <, 60.0);
	}
	run (world, 4.0);
	g_assert_true (lrg_liquid_field_sample (LRG_LIQUID_FIELD (water_of (world)), beside, &water));
	/* 1.568 m3 on 16 m2 */
	g_test_message ("%.0f Pa, %.0f before; the water %+.3f m", air.pressure, pressure, (gdouble) (water.surface - surface));
	g_assert_cmpfloat_with_epsilon (water.surface - surface, 1.568f / 16.0f, 0.01f);
	volume = lrg_liquid_flow_get_volume (water_of (world));
	g_assert_cmpfloat (-lrg_liquid_flow_add_volume (water_of (world), middle, 20.0f, -1000.0f, NULL), <=, volume + 1e-3);
	g_assert_cmpfloat (lrg_liquid_flow_get_volume (water_of (world)), >, -1e-6);
}

/* All of it comes and goes in any order. */
static void
test_comes_and_goes (void)
{
	static const gchar *const texts[] = { basin_text, sea_text, house_text };
	static const gchar *const gone[] = { "Bond", "House", "Air", "Pond", "Ocean", "Spring" };
	guint                     i;
	guint                     k;

	for (i = 0; i < 6; i++)
	{
		g_autoptr(LrgWorld3D) world = load (texts[i % 3]);

		run (world, 0.4);
		for (k = 0; k < G_N_ELEMENTS (gone); k++)
		{
			LrgEntity3D *entity = lrg_world3d_find_by_name (world, gone[(k + i) % G_N_ELEMENTS (gone)]);

			if (entity == NULL)
				continue;
			if (i < 3)
				(void) lrg_world3d_remove_entity (world, entity);
			else
				lrg_entity3d_set_active (entity, FALSE);
			run (world, 0.2);
			if (i >= 3)
				lrg_entity3d_set_active (entity, TRUE);
			run (world, 0.1);
		}
	}
}

/* A hall whose basin is full when the level begins: the water stands where air was,
 * and what air is left is as warm as before at every height, with layers as without. */
static void
test_full_at_once (void)
{
	guint turn;

	for (turn = 0; turn < 2; turn++)
	{
		g_autoptr(LrgWorld3D) world = load (basin_text);
		guint                 i;

		g_object_set (lrg_air_flow_component_find (world), "layers", turn == 1, NULL);
		for (i = 0; i < 90; i++)
		{
			guint k;

			lrg_world3d_step (world, STEP);
			for (k = 0; k < 4; k++)
			{
				const gfloat at[3] = { -2.0f, 2.8f + 0.6f * (gfloat) k, 1.0f };
				LrgAirSample air;

				g_assert_true (lrg_air_flow_sample (flow_of (world), at, &air));
				if (fabsf (air.temperature - 293.15f) > 5.0f)
					g_error ("%s layers, step %u: %.1f K at %.1f m", turn == 1 ? "with" : "without", i, (gdouble) air.temperature, (gdouble) at[1]);
				g_assert_cmpfloat (fabs (air.pressure - 101325.0), <, 6000.0);
			}
		}
		g_assert_cmpfloat (lrg_liquid_flow_get_volume (water_of (world)), >, 150.0);
	}
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	/* it knows the parts of a level */
	g_assert_true (lrg_engine_startup (lrg_engine_get_default (), NULL));
	g_test_add_func ("/air/world/house", test_house);
	g_test_add_func ("/air/world/basin", test_basin);
	g_test_add_func ("/air/world/full-at-once", test_full_at_once);
	g_test_add_func ("/air/world/swimmer", test_swimmer);
	g_test_add_func ("/air/world/sea", test_sea);
	g_test_add_data_func ("/air/world/hatch/joined", "", test_hatch);
	g_test_add_data_func ("/air/world/hatch/alone", NULL, test_hatch);
	g_test_add_func ("/air/world/hold", test_hold);
	g_test_add_func ("/air/world/drowned", test_drowned);
	g_test_add_func ("/air/world/reload", test_reload);
	g_test_add_func ("/air/world/crate", test_crate);
	g_test_add_func ("/air/world/comes-and-goes", test_comes_and_goes);
	return g_test_run ();
}
