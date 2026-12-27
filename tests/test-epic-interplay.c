/* test-epic-interplay.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Air, water, power, machines and animals in one level: what happens in one is felt in
 * the others, and no test tells them of it.
 */

#include <math.h>
#include <string.h>
#include <libregnum.h>

#define STEP (1.0f / 60.0f)

#define BOX(name, x, y, z, sx, sy, sz) \
	"  - name: " name "\n    transform: {location: [" #x ", " #y ", " #z "]}\n" \
	"    visual: {kind: primitive, primitive: cube, params: {size_x: " #sx ", size_y: " #sy ", size_z: " #sz "}}\n"

#define SOLID(name, x, y, z, hx, hy, hz) \
	"  - name: " name "\n    transform: {location: [" #x ", " #y ", " #z "]}\n    components:\n" \
	"      - {type: rigid-body3d, props: {body-kind: static}}\n" \
	"      - {type: collider3d, props: {kind: box, half-extent-x: " #hx ", half-extent-y: " #hy ", half-extent-z: " #hz "}}\n"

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
      gdouble     seconds)
{
	guint i;

	for (i = 0; i < (guint) (seconds * 60.0 + 0.5); i++)
		lrg_world3d_step (world, STEP);
}

static gpointer
get (LrgWorld3D  *world,
     const gchar *name,
     GType        type)
{
	LrgEntity3D  *entity = lrg_world3d_find_by_name (world, name);
	LrgComponent *found;

	g_assert_nonnull (entity);
	found = lrg_entity3d_get_component (entity, type);
	g_assert_nonnull (found);
	return found;
}

static LrgWiringReading
meter (LrgWorld3D  *world,
       const gchar *name)
{
	LrgWiringReading now;

	g_assert_true (lrg_electric_part_component_read (get (world, name, LRG_TYPE_ELECTRIC_PART_COMPONENT), &now));
	return now;
}

static LrgLife *
life_of (LrgWorld3D *world)
{
	return lrg_life_component_get_life (lrg_life_component_find (world));
}

/* What @name noticed of @kind; FALSE for nothing. */
static gboolean
notices (LrgWorld3D     *world,
         const gchar    *name,
         const gchar    *kind,
         LrgLifePercept *out)
{
	LrgLifePercept all[16];
	const guint    n = lrg_life_get_percepts (life_of (world), lrg_life_find (life_of (world), name), all, G_N_ELEMENTS (all));
	guint          i;

	for (i = 0; i < n; i++)
		if (strcmp (all[i].kind, kind) == 0)
		{
			if (out != NULL)
				*out = all[i];
			return TRUE;
		}
	return FALSE;
}

/* ==========================================================================
 * A pipe bursts in a cellar
 * ========================================================================== */

/* The water rises to the fuse box, the guard of the box opens, the lamp at the gate goes
 * out, and the watchman sees that. */
static void
test_pipe (void)
{
	g_autoptr(LrgWorld3D) world = load (
		"type: level\nname: cellar\nnodes:\n"
		"  - {name: Electric, components: [{type: electric3d}]}\n"
		"  - {name: Life, components: [{type: life3d, props: {date: '2026-01-10', hour: 1, day-length: 86400, wind: '0 0'}}]}\n"
		BOX ("Floor", 0, -0.125, 0, 4.5, 0.25, 4.5)
		BOX ("North", 0, 1, -2.125, 4.5, 2, 0.25)
		BOX ("South", 0, 1, 2.125, 4.5, 2, 0.25)
		BOX ("West", -2.125, 1, 0, 0.25, 2, 4)
		BOX ("East", 2.125, 1, 0, 0.25, 2, 4)
		"  - name: Flood\n    transform: {location: [0, 1, 0]}\n"
		"    components:\n      - {type: liquid3d, props: {liquid: water, size-x: 6, size-y: 3, size-z: 6, cell: 0.25}}\n"
		"  - name: Pipe\n    transform: {location: [-1, 1.5, 1]}\n"
		"    components:\n      - {type: liquid-source3d, props: {rate: 0, radius: 0.2}}\n"
		"  - name: Grid\n    transform: {location: [0, 6, 0]}\n"
		"    components:\n      - {type: power-source3d, props: {volts: 230, ohms: 0.05, earth-ohms: 5}}\n"
		"  - name: Guard\n    transform: {location: [1.8, 1.6, 0]}\n"
		"    components:\n      - {type: breaker3d, props: {from: Grid, kind: residual, amps: 0.03}}\n"
		"  - name: Box\n    transform: {location: [1.8, 0.4, 0]}\n"
		"    components:\n      - {type: socket3d, props: {from: Guard}}\n"
		"  - name: Lamp\n    transform: {location: [30, 4, 0]}\n"
		"    components:\n"
		"      - {type: appliance3d, props: {kind: lamp, watts: 60, from: Box}}\n"
		"      - {type: light, props: {intensity: 2, range: 10}}\n"
		"      - {type: lamp3d}\n"
		SOLID ("Yard", 40, -0.5, 0, 30, 0.5, 30)
		"  - name: Bruno\n    transform: {location: [50, 0, 0], rotation: [0, 1.5708, 0]}\n"
		"    components:\n      - {type: creature3d, props: {species: person, guided: true}}\n");
	LrgLiquidComponent *flood = get (world, "Flood", LRG_TYPE_LIQUID_COMPONENT);
	LrgLifePercept      what;
	guint               i;

	g_assert_true (lrg_liquid_component_prepare (flood));
	play (world, 5.0);
	g_assert_cmpfloat (meter (world, "Lamp").watts, >, 50.0);
	g_assert_false (notices (world, "Bruno", "lamp-out", NULL));
	/* it bursts: 0.1 m3 a second into 16 m2, so 0.4 m are full after a minute */
	g_object_set (get (world, "Pipe", LRG_TYPE_LIQUID_SOURCE_COMPONENT), "rate", 0.1f, NULL);
	play (world, 30.0);
	g_assert_true (meter (world, "Guard").closed);
	for (i = 0; i < 60 && meter (world, "Guard").closed; i++)
		play (world, 1.0);
	g_test_message ("dark after %u s", 30 + i);
	g_assert_cmpuint (30 + i, >=, 55);
	g_assert_cmpuint (30 + i, <=, 80);
	play (world, 1.0);
	g_assert_cmpfloat (meter (world, "Lamp").watts, <, 1e-6);
	g_assert_true (notices (world, "Bruno", "lamp-out", &what));
	g_assert_cmpfloat_with_epsilon (what.position[0], 30.0, 1.0);
}

/* ==========================================================================
 * A storm takes the line down
 * ========================================================================== */

/* What the wind of the level does to a pole with a sign of 2 m2 at its top. */
static void
blow (LrgWorld3D *world,
      gdouble     seconds)
{
	LrgRigidBodyComponent *pole = get (world, "Pole", LRG_TYPE_RIGID_BODY_COMPONENT);
	const gdouble          top[3] = { 10.0, 6.0, 0.0 };
	guint                  i;

	for (i = 0; i < (guint) (seconds * 60.0 + 0.5); i++)
	{
		gdouble wind[3];
		gdouble speed;
		gfloat  force[3];

		lrg_outdoors_sample_wind (lrg_life_get_outdoors (life_of (world)), top, 6.0, wind);
		speed = sqrt (wind[0] * wind[0] + wind[2] * wind[2]);
		force[0] = (gfloat) (0.6 * 1.2 * 2.0 * speed * wind[0]);
		force[1] = 0.0f;
		force[2] = (gfloat) (0.6 * 1.2 * 2.0 * speed * wind[2]);
		lrg_rigid_body_component_apply_force (pole, force);
		lrg_world3d_step (world, STEP);
	}
}

static gfloat
celsius (LrgWorld3D *world)
{
	const gfloat           in[3] = { 20.0f, 1.0f, 0.0f };
	LrgAirFlow            *flow = lrg_air_flow_component_get_flow (get (world, "Air", LRG_TYPE_AIR_FLOW_COMPONENT));
	g_autoptr(LrgAirState) state = lrg_air_flow_ref_state (flow);
	LrgAirSample           sample;

	g_assert_nonnull (state);
	g_assert_true (lrg_air_state_sample (state, in, &sample));
	return sample.temperature - 273.15f;
}

/* The pole falls, the cable tears, the freezer stands still and its room gets warm. */
static void
test_storm (void)
{
	g_autoptr(LrgWorld3D) world = load (
		"type: level\nname: storm\nnodes:\n"
		"  - {name: Electric, components: [{type: electric3d}]}\n"
		"  - {name: Life, components: [{type: life3d, props: {day-length: 86400, wind: '0 5'}}]}\n"
		SOLID ("Ground", 10, -0.5, 0, 60, 0.5, 60)
		"  - name: Grid\n    transform: {location: [0, 6, 0]}\n"
		"    components:\n      - {type: power-source3d, props: {volts: 230, ohms: 0.05}}\n"
		"  - name: Pole\n    transform: {location: [10, 3, 0]}\n"
		"    components:\n"
		"      - {type: rigid-body3d, props: {mass: 300}}\n"
		"      - {type: collider3d, props: {kind: box, half-extent-x: 0.4, half-extent-y: 3, half-extent-z: 0.4}}\n"
		"    children:\n"
		"      - {name: Hook, transform: {location: [0, 3, 0]}, components: [{type: socket3d}]}\n"
		"  - {name: Line, components: [{type: wire3d, props: {from: Grid, to: Pole/Hook, area: 10, slack: 0}}]}\n"
		BOX ("Floor", 20, -0.0625, 0, 2.25, 0.125, 2.25)
		BOX ("Ceiling", 20, 2.0625, 0, 2.25, 0.125, 2.25)
		BOX ("North", 20, 1, -1.0625, 2.25, 2, 0.125)
		BOX ("South", 20, 1, 1.0625, 2.25, 2, 0.125)
		BOX ("West", 18.9375, 1, 0, 0.125, 2, 2)
		BOX ("East", 21.0625, 1, 0, 0.125, 2, 2)
		"  - name: Air\n    transform: {location: [20, 1, 0]}\n"
		"    components:\n      - {type: air-flow3d, props: {size-x: 4, size-y: 3, size-z: 4}}\n"
		"  - name: Freezer\n    transform: {location: [20, 1.5, 0]}\n"
		"    components:\n"
		"      - {type: appliance3d, props: {watts: 400, from: Pole/Hook}}\n"
		"      - {type: air-source3d, props: {rate: 0, watts: -1000}}\n");
	gfloat cold;
	guint  i;

	for (i = 0; i < 30 && (i < 2 || celsius (world) > -5.0f); i++)
		blow (world, 10.0);
	cold = celsius (world);
	g_test_message ("%.1f C after %u s with current", (gdouble) cold, 10 * i);
	g_assert_cmpfloat (cold, <=, -5.0);
	/* a breeze does nothing to the line */
	g_assert_cmpuint (meter (world, "Line").harm, ==, 0);
	g_assert_cmpfloat (meter (world, "Freezer").watts, >, 300.0);

	g_object_set (lrg_life_component_find (world), "wind", "0 35", NULL);
	for (i = 0; i < 20 && meter (world, "Line").harm == 0; i++)
		blow (world, 1.0);
	g_test_message ("the storm needs %u s", i);
	g_assert_cmpuint (meter (world, "Line").harm, ==, LRG_WIRING_HARM_CUT);
	blow (world, 1.0);
	g_assert_cmpfloat (meter (world, "Freezer").watts, <, 1e-6);
	for (i = 0; i < 60 && celsius (world) < 0.0f; i++)
		play (world, 10.0);
	g_test_message ("%.1f C after %u s without", (gdouble) celsius (world), 10 * i);
	g_assert_cmpfloat (celsius (world), >=, 0.0);
}

/* ==========================================================================
 * A wolf, and where the wind is from
 * ========================================================================== */

/* On a night without a moon, too far to see: the wind of the level brings the news. */
static void
test_wolf (void)
{
	static const struct { const gchar *wind; gboolean smelled; } cases[] = {
		{ "4 0", TRUE }, { "-4 0", FALSE }, { "0 4", FALSE }
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS (cases); i++)
	{
		g_autofree gchar     *text = g_strdup_printf (
			"type: level\nname: wood\nnodes:\n"
			"  - {name: Life, components: [{type: life3d, props: {date: '2026-01-18', hour: 1, day-length: 86400, wind: '%s'}}]}\n"
			SOLID ("Ground", 0, -0.5, 0, 200, 0.5, 200)
			"  - {name: Doe, components: [{type: creature3d, props: {species: deer, guided: true}}]}\n"
			"  - name: Akela\n    transform: {location: [-100, 0, 0]}\n"
			"    components:\n      - {type: creature3d, props: {species: wolf, guided: true}}\n", cases[i].wind);
		g_autoptr(LrgWorld3D) world = load (text);
		LrgLifePercept        what;
		gboolean              smelled = FALSE;
		guint                 s;

		for (s = 0; s < 400 && !smelled; s++)
		{
			play (world, 1.0);
			smelled = notices (world, "Doe", "wolf", &what);
		}
		g_test_message ("wind %s: %s after %u s", cases[i].wind, smelled ? "noticed" : "nothing", s);
		g_assert_true (smelled == cases[i].smelled);
		if (smelled)
			g_assert_cmpint (what.how, ==, LRG_LIFE_SENSE_SMELL);
	}
}

/* ==========================================================================
 * A cow and a fence
 * ========================================================================== */

static void
count_shock (LrgShockComponent *who,
             guint              zone,
             gpointer           data)
{
	(void) who;
	(void) zone;
	(*(guint *) data)++;
}

/* The nearer grass is on the other side of a live wire.  She walks into it, jumps back
 * and eats on her own side from then on; without current she just goes through. */
static void
test_cow (void)
{
	guint i;

	for (i = 0; i < 2; i++)
	{
		g_autofree gchar     *text = g_strdup_printf (
			"type: level\nname: pasture\nnodes:\n"
			"  - {name: Electric, components: [{type: electric3d}]}\n"
			"  - {name: Life, components: [{type: life3d, props: {hour: 12, day-length: 86400, wind: '0 0'}}]}\n"
			SOLID ("Ground", 0, -0.5, 0, 200, 0.5, 200)
			"  - {name: Tick, components: [{type: control3d, props: {kind: blink, seconds: 0.1, seconds-off: 1.2}}]}\n"
			"  - name: Energizer\n    transform: {location: [10, 1, -40]}\n"
			"    components: [{type: power-source3d, props: {volts: %s, ohms: 500000, earthed: true, control: Tick}}]\n"
			"  - {name: Post, transform: {location: [10, 1, 40]}, components: [{type: socket3d}]}\n"
			"  - {name: Fence, components: [{type: wire3d, props: {from: Energizer, to: Post, cores: 1, area: 2.5, insulation: '', slack: 0}}]}\n"
			"  - {name: Grass, transform: {location: [30, 0, 0]}, components: [{type: place3d, props: {kind: grass, radius: 3, seats: 0}}]}\n"
			"  - {name: Old Grass, transform: {location: [-60, 0, 0]}, components: [{type: place3d, props: {kind: grass, radius: 3, seats: 0}}]}\n"
			"  - name: Berta\n    components:\n"
			"      - {type: creature3d, props: {species: cow}}\n"
			"      - {type: shock3d, props: {height: 1.5, radius: 1.2, shoes: 0}}\n", i == 0 ? "5000" : "0");
		g_autoptr(LrgWorld3D) world = load (text);
		LrgLifeReading        now;
		gdouble               farthest = -1e9;
		guint                 shocks = 0;
		guint                 early;
		guint                 id;
		guint                 s;

		g_signal_connect (get (world, "Berta", LRG_TYPE_SHOCK_COMPONENT), "shocked", G_CALLBACK (count_shock), &shocks);
		play (world, 0.1);
		id = lrg_life_find (life_of (world), "Berta");
		g_assert_true (lrg_life_set_need (life_of (world), id, LRG_LIFE_NEED_FOOD, 9.0));
		early = 0;
		for (s = 0; s < 240; s++)
		{
			play (world, 1.0);
			g_assert_true (lrg_life_read (life_of (world), id, &now));
			farthest = MAX (farthest, now.position[0]);
			if (s == 60)
				early = shocks;
			if (g_test_verbose () && s % 10 == 0)
				g_test_message ("%3u s: x %.1f, %u shocks, %s", s, now.position[0], shocks, lrg_life_explain (life_of (world), id));
		}
		g_test_message ("%s: as far as %.1f m, %u shocks, %u of them later", i == 0 ? "live" : "dead", farthest, shocks, shocks - early);
		g_assert_true (now.alive);
		if (i == 1)
		{
			g_assert_cmpuint (shocks, ==, 0);
			g_assert_cmpfloat (farthest, >, 25.0);
			continue;
		}
		g_assert_cmpuint (early, >=, 1);
		g_assert_cmpuint (shocks, ==, early);
		g_assert_cmpfloat (farthest, <, 12.0);
		g_assert_cmpfloat (now.position[0], <, -50.0);
	}
}

int
main (int    argc,
      char **argv)
{
	g_test_init (&argc, &argv, NULL);
	(void) lrg_engine_startup (lrg_engine_get_default (), NULL);
	g_test_add_func ("/epic-interplay/pipe", test_pipe);
	g_test_add_func ("/epic-interplay/storm", test_storm);
	g_test_add_func ("/epic-interplay/wolf", test_wolf);
	g_test_add_func ("/epic-interplay/cow", test_cow);
	return g_test_run ();
}
