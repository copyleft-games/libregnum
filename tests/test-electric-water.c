/* test-electric-water.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Current in water, over wet things and through people, in levels.
 */

#include <math.h>
#include <string.h>
#include <libregnum.h>
#include "lrg-physics-check.h"

#define STEP (1.0f / 60.0f)

#define WALL(name, x, y, z, sx, sy, sz) \
	"  - name: " name "\n    transform: {location: [" #x ", " #y ", " #z "]}\n" \
	"    visual: {kind: primitive, primitive: cube, params: {size_x: " #sx ", size_y: " #sy ", size_z: " #sz "}}\n"

/* a cellar of 6 x 4 m with a socket at its west wall, 0.4 m up, and a device before it */
#define CELLAR(before) \
	"type: level\nname: cellar\nnodes:\n" \
	"  - {name: Electric, components: [{type: electric3d}]}\n" \
	WALL ("Floor", 0, -0.125, 0, 6.5, 0.25, 4.5) \
	WALL ("North", 0, 1, -2.125, 6.5, 2, 0.25) \
	WALL ("South", 0, 1, 2.125, 6.5, 2, 0.25) \
	WALL ("West", -3.125, 1, 0, 0.25, 2, 4) \
	WALL ("East", 3.125, 1, 0, 0.25, 2, 4) \
	"  - name: Flood\n    transform: {location: [0, 1, 0]}\n" \
	"    components:\n      - {type: liquid3d, props: {liquid: water, size-x: 8, size-y: 3, size-z: 6, cell: 0.25}}\n" \
	"  - name: Grid\n    transform: {location: [0, 6, 0]}\n" \
	"    components:\n      - {type: power-source3d, props: {volts: 230, ohms: 0.05, earth-ohms: 5}}\n" \
	"  - name: Guard\n    transform: {location: [0, 5, 0]}\n" \
	"    components:\n      - {type: breaker3d, props: {from: Grid, " before "}}\n" \
	"  - name: Socket\n    transform: {location: [-2.9, 0.4, 0]}\n" \
	"    components:\n      - {type: socket3d, props: {from: Guard}}\n"

#define BODY(name, x, y, z, props) \
	"  - name: " name "\n    transform: {location: [" #x ", " #y ", " #z "]}\n" \
	"    components:\n      - {type: shock3d, props: {" props "}}\n"

/* a bare wire 1 m up over a meadow, fed at 230 V */
#define FENCE(before) \
	"type: level\nname: fence\nnodes:\n" \
	"  - {name: Electric, components: [{type: electric3d}]}\n" \
	"  - name: Grid\n    transform: {location: [0, 1, 0]}\n" \
	"    components:\n      - {type: power-source3d, props: {volts: 230, ohms: 0.05, earth-ohms: 5}}\n" \
	"  - name: Guard\n    transform: {location: [1, 1, 0]}\n" \
	"    components:\n      - {type: breaker3d, props: {from: Grid, " before "}}\n" \
	"  - name: Fence\n" \
	"    components:\n      - {type: wire3d, props: {from: Guard, to: Post, cores: 1, insulation: \"\"}}\n" \
	"  - name: Post\n    transform: {location: [21, 1, 0]}\n" \
	"    components:\n      - {type: socket3d}\n"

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

static LrgShockComponent *
body (LrgWorld3D  *world,
      const gchar *name)
{
	return LRG_SHOCK_COMPONENT (lrg_entity3d_get_component (lrg_world3d_find_by_name (world, name), LRG_TYPE_SHOCK_COMPONENT));
}

static void
move (LrgWorld3D  *world,
      const gchar *name,
      gfloat       x,
      gfloat       y,
      gfloat       z)
{
	lrg_entity3d_set_position_xyz (lrg_world3d_find_by_name (world, name), x, y, z);
}

static void
fill (LrgWorld3D *world,
      gfloat      surface)
{
	const gfloat        middle[3] = { 0.0f, 0.1f, 0.0f };
	LrgLiquidComponent *flood = LRG_LIQUID_COMPONENT (lrg_entity3d_get_component (lrg_world3d_find_by_name (world, "Flood"), LRG_TYPE_LIQUID_COMPONENT));

	g_assert_true (lrg_liquid_component_prepare (flood));
	(void) lrg_liquid_flow_fill (lrg_liquid_component_get_flow (flood), middle, surface);
}

static gdouble
leak (LrgWorld3D  *world,
      const gchar *name)
{
	return lrg_electric_component_get_leak (lrg_electric_component_find (world), part (world, name));
}

/* ==========================================================================
 * The laws
 * ========================================================================== */

static void
test_electrode (void)
{
	g_autoptr(GRand) dice = g_rand_new_with_seed (4201);
	guint            i;

	physics_check ("electric", "half a ball of 10 cm in soil of 100 ohm m", "Dwight 1936: rho / (2 pi r)", "ohm", 159.155,
	               lrg_electrode_get_ohms (0.01, 0.1, 0.0, 1e9), 0.01);
	physics_check ("electric", "plate of 10 m2 on soil of 100 ohm m", "IEEE 80: rho / 4 (pi / A)^0.5", "ohm", 14.0125,
	               lrg_electrode_get_ground_ohms (100.0, 10.0), 0.001);
	physics_check ("electric", "10 A into soil of 100 ohm m, a step of 1 m at 5 m", "I rho / (2 pi) (1/d - 1/(d + 1))", "V", 5.30516,
	               lrg_electrode_get_volts (10.0, 0.01, 0.0, 5.0, 6.0), 0.001);
	/* the sum of thin shells, against the closed form */
	for (i = 0; i < 1000; i++)
	{
		const gdouble depth = g_rand_double_range (dice, 0.02, 3.0);
		const gdouble near = g_rand_double_range (dice, 0.01, 4.0);
		const gdouble far = near * g_rand_double_range (dice, 1.1, 20.0);
		const gdouble conducts = pow (10.0, g_rand_double_range (dice, -4.0, 1.0));
		const gdouble grow = pow (far / near, 1.0 / 4000.0);
		gdouble       sum = 0.0;
		gdouble       d = near;
		guint         k;

		for (k = 0; k < 4000; k++, d *= grow)
		{
			const gdouble middle = d * sqrt (grow);

			sum += d * (grow - 1.0) / (2.0 * G_PI * middle * MIN (middle, depth) * conducts);
		}
		if (fabs (sum - lrg_electrode_get_volts (1.0, conducts, depth, near, far)) > 2e-3 * sum)
			g_error ("round %u of seed 4201: %g by shells, %g", i, sum, lrg_electrode_get_volts (1.0, conducts, depth, near, far));
	}
	/* nothing conducts, or there is no way */
	g_assert_cmpfloat (lrg_electrode_get_volts (1.0, 0.0, 1.0, 0.1, 1.0), ==, 0.0);
	g_assert_cmpfloat (lrg_electrode_get_volts (1.0, 1.0, 1.0, 1.0, 0.5), ==, 0.0);
	g_assert_cmpfloat (lrg_electrode_get_volts (NAN, 1.0, 1.0, 0.1, 1.0), ==, 0.0);
	g_assert_cmpfloat (lrg_electrode_get_ohms (0.0, 0.1, 1.0, 1.0), ==, G_MAXDOUBLE);
	g_assert_cmpfloat (lrg_electrode_get_ground_ohms (100.0, 0.0), ==, G_MAXDOUBLE);
}

static void
test_liquids (void)
{
	g_autoptr(LrgLiquid) water = lrg_liquid_new_preset ("water");
	g_autoptr(LrgLiquid) sea = lrg_liquid_new_preset ("sea-water");
	g_autoptr(LrgLiquid) oil = lrg_liquid_new_preset ("oil");
	g_autoptr(LrgLiquid) half = lrg_liquid_blend (water, sea, 0.5f);
	gfloat               before = 0.0f;
	guint                i;

	physics_check ("electric", "sea water at 20 C conducts", "PSS-78 / Kaye and Laby", "S/m", 4.8, sea->electric_conductivity, 0.1);
	g_assert_cmpfloat (water->electric_conductivity, >=, 0.02);
	g_assert_cmpfloat (water->electric_conductivity, <=, 0.08);
	g_assert_cmpfloat (oil->electric_conductivity, <, 1e-9);
	g_assert_cmpfloat_with_epsilon (half->electric_conductivity, 2.425, 0.01);
	for (i = 0; i <= 10; i++)
	{
		g_autoptr(LrgLiquid) mix = lrg_liquid_blend (water, sea, 0.1f * i);

		g_assert_cmpfloat (mix->electric_conductivity, >, before);
		before = mix->electric_conductivity;
	}
}

/* ==========================================================================
 * Water
 * ========================================================================== */

static void
test_cellar (void)
{
	g_autoptr(LrgWorld3D) guarded = load (CELLAR ("kind: residual, amps: 0.03"));
	g_autoptr(LrgWorld3D) plain = load (CELLAR ("kind: breaker, amps: 16"));
	const gfloat          there[3] = { 1.0f, 0.2f, 0.0f };
	gdouble               volts;
	gdouble               expected;
	gdouble               each;

	/* below the socket nothing happens */
	fill (guarded, 0.3f);
	fill (plain, 0.3f);
	play (guarded, 30);
	play (plain, 30);
	g_assert_cmpfloat (leak (plain, "Socket"), ==, 0.0);
	g_assert_true (look (guarded, "Guard").closed);
	g_assert_false (lrg_electric_component_get_water_volts (lrg_electric_component_find (plain), there, &volts));

	/* up to it: a residual-current device opens, a breaker does not mind */
	fill (guarded, 0.6f);
	fill (plain, 0.6f);
	play (guarded, 30);
	play (plain, 30);
	g_assert_false (look (guarded, "Guard").closed);
	g_assert_true (look (plain, "Guard").closed);
	g_assert_cmpfloat (leak (guarded, "Socket"), <, 1e-6);

	/* by hand: from live to the pool, and from there by neutral, earth and the floor */
	each = lrg_electrode_get_ohms (0.05, 0.01, 0.6, sqrt (24.0 / G_PI));
	expected = 230.0 / (each + 1.0 / (2.0 / each + 1.0 / (lrg_electrode_get_ground_ohms (100.0, 24.0) + 5.0)));
	g_test_message ("%.4f A lost, %.4f by hand", leak (plain, "Socket"), expected);
	g_assert_cmpfloat_with_epsilon (leak (plain, "Socket"), expected, 0.05 * expected);
	g_assert_true (lrg_electric_component_get_water_volts (lrg_electric_component_find (plain), there, &volts));
	g_assert_cmpfloat (volts, >, 0.5);

	/* salt */
	{
		g_autoptr(LrgWorld3D) sea = NULL;
		g_auto(GStrv)         cut = g_strsplit (CELLAR ("kind: breaker, amps: 16"), "liquid: water", 2);
		g_autofree gchar     *text = g_strjoinv ("liquid: sea-water", cut);

		sea = load (text);
		fill (sea, 0.6f);
		play (sea, 30);
		g_test_message ("%.2f A in sea water", leak (sea, "Socket"));
		g_assert_cmpfloat (leak (sea, "Socket"), >, 20.0 * leak (plain, "Socket"));
	}
	/* a socket that is made for it */
	g_object_set (part (plain, "Socket"), "watertight", TRUE, NULL);
	g_assert_true (lrg_electric_part_component_get_watertight (part (plain, "Socket")));
	play (plain, 10);
	g_assert_cmpfloat (leak (plain, "Socket"), ==, 0.0);
	/* and without the wiring there is nothing */
	g_object_set (part (plain, "Socket"), "watertight", FALSE, NULL);
	play (plain, 10);
	g_assert_cmpfloat (leak (plain, "Socket"), >, 0.0);
	lrg_component_set_enabled (LRG_COMPONENT (lrg_electric_component_find (plain)), FALSE);
	play (plain, 10);
}

/* Volts fall with the distance, and with them what a step costs. */
static void
test_distance (void)
{
	/* only a live conductor in it, so that all of it goes through the ground */
	g_auto(GStrv)          cut = g_strsplit (CELLAR ("kind: breaker, amps: 16"), "props: {from: Guard}", 2);
	g_autofree gchar      *room = g_strjoinv ("props: {watertight: false}", cut);
	g_autofree gchar      *text = g_strconcat (room, "  - name: Feed\n    components:\n      - {type: wire3d, props: {from: Guard, to: Socket, cores: 1}}\n"
	                                           BODY ("Near", -2.4, 0, 0, "shoes: 0") BODY ("Far", 2, 0, 0, "shoes: 0"), NULL);
	g_autoptr(LrgWorld3D)  world = load (text);
	LrgElectricComponent  *electric;
	gdouble                before = G_MAXDOUBLE;
	guint                  i;

	fill (world, 0.6f);
	play (world, 30);
	electric = lrg_electric_component_find (world);
	for (i = 0; i < 12; i++)
	{
		const gfloat at[3] = { -2.8f + 0.4f * i, 0.4f, 0.0f };
		gdouble      volts;

		g_assert_true (lrg_electric_component_get_water_volts (electric, at, &volts));
		g_assert_cmpfloat (volts, <, before);
		before = volts;
	}
	{
		const LrgShock *near = lrg_shock_component_get_shock (body (world, "Near"));
		const LrgShock *far = lrg_shock_component_get_shock (body (world, "Far"));

		/* tap water spreads it thin: felt by the one, not by the other */
		g_test_message ("near %.2f mA, far %.3f mA", 1e3 * near->amps, 1e3 * far->amps);
		g_assert_cmpfloat (near->amps, >, 1.3 * far->amps);
		g_assert_cmpfloat (far->amps, >, 0.0);
		g_assert_cmpuint (near->zone, ==, 2);
		g_assert_cmpuint (far->zone, ==, 1);
	}
}

/* ==========================================================================
 * Wet things
 * ========================================================================== */

static void
test_board (void)
{
	g_autoptr(LrgWorld3D) world = load (
		"type: level\nname: board\nmaterials: {soaking: on}\nnodes:\n"
		"  - {name: Electric, components: [{type: electric3d}]}\n"
		"  - name: Grid\n    components: [{type: power-source3d}]\n"
		"  - name: Guard\n    transform: {location: [1, 1, 0]}\n"
		"    components:\n      - {type: breaker3d, props: {from: Grid, kind: residual, amps: 0.03}}\n"
		"  - name: Board\n    transform: {location: [2, 1, 0]}\n"
		"    components:\n      - {type: socket3d, props: {from: Guard}}\n"
		"      - {type: condition3d, props: {material: mild-steel, thickness: 0.002}}\n");
	LrgConditionComponent *wet = LRG_CONDITION_COMPONENT (lrg_entity3d_get_component (lrg_world3d_find_by_name (world, "Board"), LRG_TYPE_CONDITION_COMPONENT));

	play (world, 30);
	g_assert_cmpfloat (leak (world, "Board"), ==, 0.0);
	/* a little damp is seen, and not enough for the device */
	(void) lrg_condition_component_happen (wet, LRG_CONDITION_FILM, NULL, 0.0, 0.05);
	play (world, 30);
	g_test_message ("damp: %.2f mA", 1e3 * leak (world, "Board"));
	g_assert_cmpfloat (leak (world, "Board"), >, 1e-3);
	g_assert_true (look (world, "Guard").closed);
	(void) lrg_condition_component_happen (wet, LRG_CONDITION_FILM, NULL, 0.0, 0.6);
	play (world, 30);
	g_assert_false (look (world, "Guard").closed);
}

/* ==========================================================================
 * People
 * ========================================================================== */

typedef struct
{
	guint   shocked;
	guint   worst;
	guint   fell;
	guint   hurt;
	gdouble joules;
	guint   changed;            /* things that the events of it changed */
	LrgDestructionWorld *destruction;
} Heard;

static void
hear_shock (LrgShockComponent *who,
            guint              zone,
            gpointer           data)
{
	(void) who;
	((Heard *) data)->shocked++;
	((Heard *) data)->worst = MAX (((Heard *) data)->worst, zone);
}

static void
hear_fall (LrgShockComponent *who,
           gpointer           data)
{
	(void) who;
	((Heard *) data)->fell++;
}

static void
hear_hurt (LrgShockComponent    *who,
           const LrgDamageEvent *event,
           gpointer              data)
{
	Heard            *heard = data;
	g_autoptr(GError) error = NULL;

	(void) who;
	g_assert_cmpint (event->type, ==, LRG_DAMAGE_TYPE_ELECTRIC);
	g_assert_true (lrg_damage_event_validate (event, &error));
	g_assert_no_error (error);
	heard->hurt++;
	heard->joules += event->energy;
	if (heard->destruction != NULL)
		heard->changed += lrg_destruction_world_apply_damage (heard->destruction, event, NULL);
}

static void
listen (LrgWorld3D  *world,
        const gchar *name,
        Heard       *heard)
{
	memset (heard, 0, sizeof *heard);
	g_signal_connect (body (world, name), "shocked", G_CALLBACK (hear_shock), heard);
	g_signal_connect (body (world, name), "fell", G_CALLBACK (hear_fall), heard);
	g_signal_connect (body (world, name), "hurt", G_CALLBACK (hear_hurt), heard);
}

/* A bare wire in a hand: who is guarded lives, who wears good shoes hardly feels it. */
static void
test_fence (void)
{
	g_autoptr(LrgWorld3D) plain = load (FENCE ("kind: breaker, amps: 16") BODY ("Bare", 10, 0, 0.2, "shoes: 0") BODY ("Shod", 15, 0, 0.2, "shoes: 1000000")
	                                    BODY ("Off", 5, 0, 1, "shoes: 0"));
	g_autoptr(LrgWorld3D) guarded = load (FENCE ("kind: residual, amps: 0.03") BODY ("Bare", 10, 0, 0.2, "shoes: 0"));
	const LrgShock       *shock;
	Heard                 heard;
	Heard                 lucky;
	gdouble               ohms;

	listen (plain, "Bare", &heard);
	listen (guarded, "Bare", &lucky);
	play (plain, 30);
	play (guarded, 180);
	shock = lrg_shock_component_get_shock (body (plain, "Bare"));
	/* by hand: three quarters of a body, the ground under two feet, and the electrode */
	ohms = 0.75 * lrg_shock_get_body_ohms (shock->amps * lrg_shock_get_body_ohms (200.0, 0.0, 0.5), 0.0, 0.5) + 150.0 + 5.0;
	g_test_message ("%.1f mA, by hand %.1f", 1e3 * shock->amps, 1e3 * 230.0 / ohms);
	g_assert_cmpfloat_with_epsilon (shock->amps, 230.0 / ohms, 0.05 * 230.0 / ohms);
	g_assert_true (shock->held);
	g_assert_true (lrg_shock_component_is_touching (body (plain, "Bare"), LRG_SHOCK_LIMB_RIGHT_HAND) ||
	               lrg_shock_component_is_touching (body (plain, "Bare"), LRG_SHOCK_LIMB_LEFT_HAND));
	play (plain, 120);
	g_assert_cmpuint (heard.fell, ==, 1);
	g_assert_cmpuint (heard.worst, ==, 4);
	g_assert_cmpuint (heard.hurt, >=, 3);
	g_assert_cmpfloat (heard.joules, >, 10.0);
	g_assert_cmpfloat (heard.joules, <=, shock->joules);
	/* the feet of a man in rubber boots and one a metre off */
	g_assert_cmpfloat (lrg_shock_component_get_shock (body (plain, "Shod"))->amps, <, 0.5e-3);
	g_assert_cmpuint (lrg_shock_component_get_shock (body (plain, "Off"))->worst, ==, 0);
	/* the device saw it */
	g_assert_false (look (guarded, "Guard").closed);
	g_assert_cmpuint (lucky.fell, ==, 0);
	g_assert_cmpuint (lucky.shocked, >=, 1);
	g_assert_cmpuint (lrg_shock_component_get_shock (body (guarded, "Bare"))->zone, ==, 0);

	/* the hand stays on the wire although he is pulled away, until there is no current */
	move (plain, "Bare", 10.0f, 0.0f, 3.0f);
	play (plain, 30);
	g_assert_cmpfloat (lrg_shock_component_get_shock (body (plain, "Bare"))->amps, >, 0.1);
	(void) lrg_electric_part_component_set_closed (part (plain, "Guard"), FALSE);
	play (plain, 60);
	(void) lrg_electric_part_component_set_closed (part (plain, "Guard"), TRUE);
	play (plain, 30);
	g_assert_cmpfloat (lrg_shock_component_get_shock (body (plain, "Bare"))->amps, ==, 0.0);
	g_assert_true (lrg_shock_component_get_shock (body (plain, "Bare"))->fibrillating);
	lrg_shock_component_revive (body (plain, "Bare"));
	g_assert_true (lrg_shock_is_awake (lrg_shock_component_get_shock (body (plain, "Bare"))));

	/* who does not touch by himself */
	g_object_set (body (plain, "Off"), "touches", FALSE, NULL);
	move (plain, "Off", 5.0f, 0.0f, 0.1f);
	play (plain, 30);
	g_assert_cmpfloat (lrg_shock_component_get_shock (body (plain, "Off"))->amps, ==, 0.0);
	g_object_set (body (plain, "Off"), "touches", TRUE, NULL);
	play (plain, 30);
	g_assert_cmpfloat (lrg_shock_component_get_shock (body (plain, "Off"))->amps, >, 0.05);
	/* one who is taken away, and one who is switched off, leave no hole in the circuit */
	(void) lrg_world3d_remove_entity (plain, lrg_world3d_find_by_name (plain, "Off"));
	lrg_component_set_enabled (LRG_COMPONENT (body (plain, "Shod")), FALSE);
	play (plain, 10);
	g_assert_cmpfloat (fabs (look (plain, "Fence").amps), <, 1e-6);
}

/* Hands on what one is told to hold. */
static void
test_grip (void)
{
	g_autoptr(LrgWorld3D) world = load (FENCE ("kind: breaker, amps: 16") BODY ("Man", 10, 0, 5, "shoes: 1000000"));
	LrgShockComponent    *man = body (world, "Man");

	/* nothing is in the wiring before the first step */
	g_assert_false (lrg_shock_component_touch (man, LRG_SHOCK_LIMB_LEFT_HAND, part (world, "Guard"), TRUE, 0));
	play (world, 10);
	g_assert_false (lrg_shock_component_touch (man, LRG_SHOCK_LIMB_LEFT_HAND, part (world, "Guard"), TRUE, 3));
	g_assert_true (lrg_shock_component_touch (man, LRG_SHOCK_LIMB_LEFT_HAND, part (world, "Guard"), TRUE, 0));
	play (world, 30);
	/* a bird: one wire only */
	g_assert_cmpfloat (lrg_shock_component_get_shock (man)->amps, <, 0.5e-3);
	g_assert_true (lrg_shock_component_let_go (man, LRG_SHOCK_LIMB_LEFT_HAND));
	g_assert_true (lrg_shock_component_touch (man, LRG_SHOCK_LIMB_LEFT_HAND, part (world, "Guard"), TRUE, 0));
	g_assert_true (lrg_shock_component_touch (man, LRG_SHOCK_LIMB_RIGHT_HAND, part (world, "Guard"), TRUE, 1));
	play (world, 30);
	g_test_message ("hand to hand %.1f mA", 1e3 * lrg_shock_component_get_shock (man)->amps);
	g_assert_cmpfloat_with_epsilon (lrg_shock_component_get_shock (man)->amps, 230.0 / lrg_shock_get_body_ohms (230.0, 0.0, 0.5), 0.005);
	g_assert_false (lrg_shock_component_let_go (man, LRG_SHOCK_LIMB_LEFT_HAND));
	(void) lrg_electric_part_component_set_closed (part (world, "Guard"), FALSE);
	play (world, 10);
	g_assert_true (lrg_shock_component_let_go (man, LRG_SHOCK_LIMB_LEFT_HAND));
	g_assert_true (lrg_shock_component_let_go (man, LRG_SHOCK_LIMB_RIGHT_HAND));
	play (world, 10);
	g_assert_false (lrg_shock_component_is_touching (man, LRG_SHOCK_LIMB_LEFT_HAND));
	{
		g_autoptr(GEnumClass) limbs = g_type_class_ref (LRG_TYPE_SHOCK_LIMB);

		g_assert_cmpuint (limbs->n_values, ==, 3);
	}
}

/* What it does to a body goes on to what else knows of bodies. */
static void
test_wounds (void)
{
	g_autoptr(LrgWorld3D) world = load (FENCE ("kind: breaker, amps: 16")
		"  - name: Man\n    transform: {location: [10, 0, 0.2]}\n"
		"    components:\n      - {type: shock3d, props: {shoes: 0}}\n      - {type: wound3d}\n"
		"  - name: Dummy\n    transform: {location: [10, 1.2, 0.3]}\n"
		"    visual: {kind: primitive, primitive: cube, params: {size_x: 0.4, size_y: 0.4, size_z: 0.4}}\n"
		"    components:\n      - {type: destructible-mesh3d, props: {material: glass, chunk-count: 8}}\n");
	LrgBleeding          *blood;
	Heard                 heard;

	listen (world, "Man", &heard);
	heard.destruction = lrg_world3d_get_destruction (world);
	play (world, 2);
	blood = lrg_wound_component_get_bleeding (LRG_WOUND_COMPONENT (lrg_entity3d_get_component (lrg_world3d_find_by_name (world, "Man"), LRG_TYPE_WOUND_COMPONENT)));
	g_assert_cmpfloat (lrg_bleeding_get_heart_rate (blood), >, 60.0);
	play (world, 180);
	g_assert_cmpuint (heard.fell, ==, 1);
	g_assert_cmpfloat (lrg_bleeding_get_heart_rate (blood), ==, 0.0);
	g_assert_cmpfloat (lrg_bleeding_get_pressure (blood, TRUE), ==, 0.0);
	g_assert_cmpuint (heard.changed, >=, 1);
	(void) lrg_electric_part_component_set_closed (part (world, "Guard"), FALSE);
	lrg_shock_component_revive (body (world, "Man"));
	play (world, 2);
	g_assert_cmpfloat (lrg_bleeding_get_heart_rate (blood), >, 60.0);
	lrg_bleeding_set_beating (blood, FALSE);
	g_assert_cmpfloat (lrg_bleeding_get_heart_rate (blood), ==, 0.0);
}

/* ==========================================================================
 * State
 * ========================================================================== */

static GBytes *
state_of (LrgWorld3D *world)
{
	g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new ();

	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (lrg_electric_component_find (world)), buffer);
	return lrg_state_buffer_to_bytes (buffer);
}

static gboolean
give_state (LrgWorld3D *world,
            GBytes     *bytes)
{
	g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new_from_bytes (bytes);
	g_autoptr(GError)         error = NULL;
	const gboolean            good = lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (lrg_electric_component_find (world)), buffer, &error);

	g_assert_true (good == (error == NULL));
	return good;
}

/* Taken back at any step, it goes on as it did. */
static void
test_state (void)
{
	const gchar          *text = CELLAR ("kind: breaker, amps: 16") BODY ("Wader", -2.4, 0, 0.3, "shoes: 0") BODY ("Holder", 2, 0, 0, "shoes: 0");
	g_autoptr(LrgWorld3D) a = load (text);
	g_autoptr(LrgWorld3D) b = load (text);
	g_autoptr(GBytes)     whole = NULL;
	gsize                 n;
	guint                 i;

	fill (a, 0.6f);
	fill (b, 0.6f);
	play (a, 20);
	play (b, 20);
	for (i = 0; i < 60; i++)
	{
		g_autoptr(GBytes) now = state_of (a);
		g_autoptr(GBytes) then = NULL;
		LrgWorld3D       *both[2];
		guint             k;

		both[0] = a;
		both[1] = b;
		g_assert_true (give_state (b, now));
		then = state_of (b);
		g_assert_true (g_bytes_equal (now, then));
		for (k = 0; k < 2; k++)
		{
			if (i == 10)
				g_assert_true (lrg_shock_component_touch (body (both[k], "Holder"), LRG_SHOCK_LIMB_LEFT_HAND, part (both[k], "Guard"), TRUE, 0));
			if (i == 40)
				move (both[k], "Wader", -1.5f, 0.0f, 0.3f);
			play (both[k], 1);
		}
	}
	g_assert_cmpfloat (lrg_shock_component_get_shock (body (b, "Holder"))->amps, >, 0.05);
	g_assert_cmpfloat (lrg_shock_component_get_shock (body (b, "Holder"))->amps, ==, lrg_shock_component_get_shock (body (a, "Holder"))->amps);
	/* every piece of one is refused, and changes nothing */
	whole = state_of (b);
	for (n = 0; n < g_bytes_get_size (whole); n++)
	{
		g_autoptr(GBytes) piece = g_bytes_new_from_bytes (whole, 0, n);

		g_assert_false (give_state (b, piece));
	}
	{
		g_autoptr(GBytes) after = state_of (b);

		g_assert_true (g_bytes_equal (whole, after));
	}
	/* bits turned over: refused or taken, and it goes on */
	{
		g_autoptr(GRand) dice = g_rand_new_with_seed (4202);

		for (i = 0; i < 300; i++)
		{
			gsize             size;
			const guint8     *data = g_bytes_get_data (whole, &size);
			g_autofree guint8 *copy = g_memdup2 (data, size);
			g_autoptr(GBytes) bad = NULL;

			copy[g_rand_int_range (dice, 0, (gint) size)] ^= (guint8) (1u << g_rand_int_range (dice, 0, 8));
			bad = g_bytes_new (copy, size);
			(void) give_state (b, bad);
			play (b, 1);
			g_assert_true (give_state (b, whole));
		}
	}
}

/* A saved game knows who lies there. */
static void
test_save (void)
{
	g_autoptr(LrgWorld3D)     world = load (FENCE ("kind: breaker, amps: 16") BODY ("Man", 10, 0, 0.2, "shoes: 0"));
	g_autoptr(LrgSaveContext) save = NULL;
	LrgShockComponent        *man = body (world, "Man");
	g_autofree gchar         *id = NULL;
	gdouble                   joules;

	play (world, 150);
	g_assert_true (lrg_shock_component_get_shock (man)->fibrillating);
	joules = lrg_shock_component_get_shock (man)->joules;
	id = g_strdup (lrg_saveable_get_save_id (LRG_SAVEABLE (man)));
	g_assert_true (g_str_has_prefix (id, "shock-"));
	save = lrg_save_context_new_for_save ();
	lrg_save_context_begin_section (save, id);
	g_assert_true (lrg_saveable_save (LRG_SAVEABLE (man), save, NULL));
	lrg_save_context_end_section (save);
	{
		g_autofree gchar         *data = lrg_save_context_to_string (save, NULL);
		g_autoptr(LrgSaveContext) back = lrg_save_context_new_for_load (data, NULL);
		g_autoptr(LrgShockComponent) other = lrg_shock_component_new ();

		g_assert_nonnull (back);
		g_assert_true (lrg_save_context_enter_section (back, id));
		g_assert_true (lrg_saveable_load (LRG_SAVEABLE (other), back, NULL));
		g_assert_true (lrg_shock_component_get_shock (other)->fibrillating);
		g_assert_cmpfloat_with_epsilon (lrg_shock_component_get_shock (other)->joules, joules, 1e-3);
	}
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	g_assert_true (lrg_engine_startup (lrg_engine_get_default (), NULL));
	g_test_add_func ("/electric-water/electrode", test_electrode);
	g_test_add_func ("/electric-water/liquids", test_liquids);
	g_test_add_func ("/electric-water/cellar", test_cellar);
	g_test_add_func ("/electric-water/distance", test_distance);
	g_test_add_func ("/electric-water/board", test_board);
	g_test_add_func ("/electric-water/fence", test_fence);
	g_test_add_func ("/electric-water/grip", test_grip);
	g_test_add_func ("/electric-water/wounds", test_wounds);
	g_test_add_func ("/electric-water/state", test_state);
	g_test_add_func ("/electric-water/save", test_save);
	return g_test_run ();
}
