/* test-terminal.c - what a bullet does by what it is made of: steel, stone, ceramic, tissue
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include <math.h>
#include <string.h>
#include <libregnum.h>

#include "lrg-physics-check.h"

static LrgLoad
make (const gchar *name,
      gdouble      speed)
{
	g_autoptr(GError)        error = NULL;
	g_autoptr(LrgProjectile) one = lrg_projectile_find (name, &error);
	LrgLoad                  load;

	g_assert_no_error (error);
	lrg_projectile_make_load (one, speed, &load);
	return load;
}

static LrgFailureMark
strike (const LrgLoad *load,
        const gchar   *material,
        gdouble        thick)
{
	g_autoptr(GError)          error = NULL;
	g_autoptr(LrgFailurePanel) panel = lrg_failure_panel_new (0.5, 0.5, TRUE);
	g_autoptr(GArray)          marks = NULL;
	LrgSubstance              *made = lrg_substance_library_get (lrg_substance_library_get_default (), material, &error);

	g_assert_no_error (error);
	(void) lrg_failure_panel_add_layer (panel, (LrgSubstanceAskFunc) lrg_substance_ask, made, thick, 0.0);
	marks = lrg_failure_panel_strike (panel, load);
	return g_array_index (marks, LrgFailureMark, 0);
}

/* m/s that just get through */
static gdouble
find_limit (const gchar *name,
            const gchar *material,
            gdouble      thick)
{
	gdouble low = 10.0, high = 4000.0;
	guint   i;

	for (i = 0; i < 24u; i++)
	{
		const gdouble v = 0.5 * (low + high);
		const LrgLoad load = make (name, v);

		if (strike (&load, material, thick).through)
			high = v;
		else
			low = v;
	}
	return high;
}

/* Plates that stop what they are sold and tested for, and nothing more. */
static void
test_steel (void)
{
	const gdouble ball = find_limit ("7-62-fmj-147", "hardened-armour-steel", 0.0064);
	const gdouble small = find_limit ("5-56-steel-tip-62", "hardened-armour-steel", 0.0064);
	const gdouble hard = find_limit ("7-62-ap-166", "hardened-armour-steel", 0.0064);
	const gdouble plate = find_limit ("7-62-ap-166", "armour-steel", 0.012);
	const gdouble tip = find_limit ("5-56-steel-tip-62", "mild-steel", 0.00345);
	const gdouble lead = find_limit ("5-56-fmj-55", "mild-steel", 0.00345);

	g_test_message ("6.4 mm of 500 HB: ball %.0f, steel tip %.0f, AP %.0f m/s; 12 mm of armour steel AP %.0f; 3.45 mm mild: tip %.0f, lead %.0f", ball, small, hard, plate, tip, lead);
	/* NIJ 0101.06, level III and IV */
	g_assert_cmpfloat (ball, >, 847.0);
	g_assert_cmpfloat (small, >, 930.0);
	g_assert_cmpfloat (hard, <, 800.0);
	physics_check ("terminal", "7.62 mm AP just through 12 mm of armour steel", "tests on steels of like strength, 650 to 840 m/s (quoted)", "m/s", 745.0, plate, 95.0);
	/* the plate that NATO asks a 5.56 mm bullet to go through at 570 m, where it has some 480 m/s left; one
	 * of lead alone has 330 */
	g_assert_cmpfloat (tip, <, 450.0);
	g_assert_cmpfloat (lead, >, 340.0);
	g_assert_cmpfloat (tip, <, lead - 50.0);
}

/* The core goes on alone through what tears its jacket off, and with it through what does not. */
static void
test_parts (void)
{
	LrgLoad        load = make ("7-62-ap-166", 850.0);
	LrgFailureMark mark;

	g_assert_false (lrg_load_is_bare (&load));
	g_assert_cmpfloat_with_epsilon (load.core_mass, 0.00525, 1e-6);
	mark = strike (&load, "armour-steel", 0.006);
	g_assert_true (mark.through);
	g_assert_true (mark.bare);
	g_assert_cmpfloat (mark.broken, ==, 0.0);
	g_assert_cmpfloat_with_epsilon (mark.mass_out, 0.00525, 1e-6);
	g_assert_cmpfloat_with_epsilon (mark.energy_in, mark.energy_layer + mark.energy_projectile + mark.energy_pieces + mark.energy_out, 1e-6 * mark.energy_in);
	lrg_load_follow (&load, &mark);
	g_assert_true (lrg_load_is_bare (&load));
	g_assert_cmpint (load.nose, ==, LRG_LOAD_NOSE_POINTED);
	g_assert_cmpfloat_with_epsilon (load.diameter, 0.00617, 1e-5);
	g_assert_cmpfloat (load.strength, ==, load.core_strength);
	/* and once more */
	mark = strike (&load, "mild-steel", 0.003);
	g_assert_true (mark.through && mark.bare);

	load = make ("7-62-ap-166", 850.0);
	mark = strike (&load, "pine", 0.05);
	g_assert_true (mark.through);
	g_assert_false (mark.bare);
	lrg_load_follow (&load, &mark);
	g_assert_cmpfloat_with_epsilon (load.mass, 0.0107, 1e-6);
	g_assert_cmpfloat (load.core_mass, >, 0.005);

	/* hard steel breaks on ceramic, and what is as hard as that does not */
	load = make ("7-62-ap-166", 850.0);
	mark = strike (&load, "alumina", 0.006);
	g_assert_cmpfloat (mark.broken, >, 0.9);
	{
		LrgLoad after = load;

		lrg_load_follow (&after, &mark);
		g_assert_cmpfloat (after.core_mass, <, 0.0026);
	}
	load.core_hardness = 14.7e9;
	g_assert_cmpfloat (strike (&load, "alumina", 0.006).broken, <, 0.15);
	/* mild steel in it flattens: it goes no further than twice as deep as lead */
	load = make ("50-ball-660", 880.0);
	g_assert_false (strike (&load, "mild-steel", 0.035).through);
}

/* A load without parts is what it was: the new numbers are 0 and change nothing. */
static void
test_lump (void)
{
	static const gchar *const materials[] = { "mild-steel", "concrete", "alumina", "pine", "gelatine", "sand", "aramid-cloth", "bottle-glass" };
	guint                     i;

	for (i = 0; i < G_N_ELEMENTS (materials); i++)
	{
		LrgLoad        plain, said;
		LrgFailureMark a, b;

		lrg_load_init_projectile (&plain, LRG_LOAD_NOSE_POINTED, 0.0095, 0.00782, 800.0, 1e8);
		plain.length = 0.029;
		said = plain;
		/* a core that weighs nothing is none, whatever else is said of it */
		said.core_diameter = 0.005;
		said.core_hardness = 7e9;
		a = strike (&plain, materials[i], 0.01);
		b = strike (&said, materials[i], 0.01);
		g_assert_cmpmem (&a, sizeof a, &b, sizeof b);
		g_assert_false (a.bare);
		/* nor does one break anything that is no number */
		said.core_mass = NAN;
		said.hollow = INFINITY;
		b = strike (&said, materials[i], 0.01);
		g_assert_true (isfinite (b.speed_out) && isfinite (b.depth) && isfinite (b.mass_out));
	}
}

/* cm into 10 % gelatine; how wide it is at the end, mm */
static gdouble
shoot_gel (const gchar *name,
           gdouble      speed,
           gdouble     *wide,
           gdouble     *mass)
{
	LrgLoad load = make (name, speed);
	gdouble yaw = 0.02;
	gdouble deep = lrg_load_go_through_tissue (&load, NULL, LRG_TISSUE_MUSCLE, 5.0, &yaw);

	*wide = 1e3 * load.diameter;
	*mass = 1e3 * load.mass;
	return 100.0 * deep;
}

/* Hollow points open and stay in: the police asks for 30 to 46 cm (FBI protocol). */
static void
test_gelatine (void)
{
	gdouble       wide, mass, ball;
	const gdouble nine = shoot_gel ("9mm-jhp-124", 360.0, &wide, &mass);

	g_test_message ("9 mm hollow point: %.1f cm, %.1f mm wide", nine, wide);
	physics_check ("terminal", "9 mm hollow point in gelatine", "makers and testers: 30 to 38 cm (quoted)", "cm", 33.0, nine, 5.0);
	g_assert_cmpfloat (wide, >, 13.0);
	g_assert_cmpfloat (wide, <, 16.0);
	ball = shoot_gel ("9mm-fmj-124", 360.0, &wide, &mass);
	g_assert_cmpfloat_with_epsilon (wide, 9.02, 0.01);
	g_assert_cmpfloat (ball, >, 1.35 * nine);
	ball = shoot_gel ("45-jhp-230", 265.0, &wide, &mass);
	physics_check ("terminal", ".45 hollow point in gelatine", "makers and testers: 29 to 36 cm (quoted)", "cm", 32.0, ball, 5.0);
	g_assert_cmpfloat (wide, >, 16.0);
	g_assert_cmpfloat (wide, <, 19.0);
	/* too slow, and it is a full metal jacket */
	ball = shoot_gel ("45-jhp-230", 190.0, &wide, &mass);
	g_assert_cmpfloat_with_epsilon (wide, 11.48, 0.05);
	/* small and fast ones break as they turn, bars of steel do not */
	(void) shoot_gel ("5-56-fmj-55", 975.0, &wide, &mass);
	g_assert_cmpfloat (mass, <, 2.5);
	(void) shoot_gel ("7-62-ap-166", 850.0, &wide, &mass);
	g_assert_cmpfloat_with_epsilon (mass, 10.7, 0.01);
}

/* One shot at the middle of the chest of somebody who wears @file. */
static LrgWoundTrack
shoot_at (LrgOutfit        *outfit,
          LrgWoundSettings *settings,
          const gchar      *bullet,
          gdouble           speed,
          gfloat            aside)
{
	g_autoptr(LrgAnatomy) body = lrg_anatomy_new ();
	const gfloat          from[3] = { 3.0f, 1.30f, aside }, way[3] = { -1.0f, 0.0f, 0.0f };
	LrgLoad               load = make (bullet, speed);
	g_autoptr(GArray)     tracks = lrg_anatomy_shoot (body, outfit, settings, NULL, 0, from, way, &load);

	g_assert_cmpuint (tracks->len, >, 0);
	return g_array_index (tracks, LrgWoundTrack, 0);
}

static LrgOutfit *
wear (const gchar *name)
{
	g_autofree gchar *path = g_strdup_printf ("../data/armour/%s.outfit.yaml", name);
	g_autoptr(GError) error = NULL;
	LrgOutfit        *outfit = lrg_outfit_new_from_file (path, &error);

	g_assert_no_error (error);
	return outfit;
}

/* A plate of ceramic in a level holds an armour piercing bullet once, not beside that hit,
 * and again further away; the ceramic has to be in front. */
static void
test_ceramic_sheet (void)
{
	LrgSubstanceLibrary       *library = lrg_substance_library_get_default ();
	LrgSubstance              *hard = lrg_substance_library_get (library, "boron-carbide", NULL);
	LrgSubstance              *cloth = lrg_substance_library_get (library, "aramid-cloth", NULL);
	const LrgLoad              load = make ("7-62-ap-166", 878.0);
	static const gdouble       places[3] = { 0.0, 0.02, -0.09 };
	const gdouble              way[3] = { 0.0, 0.0, -1.0 };
	g_autoptr(LrgFailureSheet) sheet = lrg_failure_sheet_new ("plate", 0.3, 0.3, 0.008, (LrgSubstanceAskFunc) lrg_substance_ask, hard);
	g_autoptr(LrgFailureSheet) turned = lrg_failure_sheet_new ("turned", 0.3, 0.3, 0.017, (LrgSubstanceAskFunc) lrg_substance_ask, cloth);
	guint                      i;

	(void) lrg_failure_sheet_add_layer (sheet, 0.0, 0.017, (LrgSubstanceAskFunc) lrg_substance_ask, cloth);
	for (i = 0; i < 3u; i++)
	{
		const gdouble  at[3] = { places[i], 0.0, 0.0 };
		LrgFailureMark mark;

		g_assert_true (lrg_failure_sheet_strike (sheet, &load, at, way, &mark));
		g_assert_cmpint (mark.through, ==, i == 1u);
	}
	(void) lrg_failure_sheet_add_layer (turned, 0.0, 0.008, (LrgSubstanceAskFunc) lrg_substance_ask, hard);
	{
		const gdouble  at[3] = { 0.0, 0.0, 0.0 };
		LrgFailureMark mark;

		g_assert_true (lrg_failure_sheet_strike (turned, &load, at, way, &mark));
		g_assert_true (mark.through);
	}
}

/* Pressed powder is a bullet like others until it meets steel; a slug is heavy and goes on. */
static void
test_powder_and_slug (void)
{
	const LrgLoad  dust = make ("9mm-frangible-100", 380.0);
	const LrgLoad  ball = make ("9mm-fmj-115", 360.0);
	const LrgLoad  slug = make ("12-gauge-slug-437", 475.0);
	LrgFailureMark mark;

	mark = strike (&ball, "mild-steel", 0.003);
	g_assert_true (mark.through);
	mark = strike (&dust, "mild-steel", 0.003);
	g_assert_false (mark.through);
	g_assert_cmpfloat (mark.broken, >, 0.4);
	g_assert_cmpfloat (mark.mass_out, <, 0.7 * dust.mass);
	mark = strike (&dust, "pine", 0.05);
	g_assert_true (mark.through);
	g_assert_cmpfloat (mark.broken, ==, 0.0);
	mark = strike (&slug, "mild-steel", 0.003);
	g_assert_true (mark.through);
	g_assert_cmpfloat (mark.speed_out, >, 300.0);
}

/* Whatever comes: nothing gets faster, heavier or hotter than it was, and no number is none. */
static void
test_any (void)
{
	static const gchar *const materials[] = { "mild-steel", "concrete", "alumina", "pine", "gelatine", "sand", "aramid-cloth", "bottle-glass", "hardened-armour-steel", "boron-carbide" };
	const LrgLoad             plain = make ("7-62-ap-166", 850.0);
	guint                     i;

	for (i = 0; i < 2000u; i++)
	{
		LrgLoad        load = plain;
		LrgFailureMark mark;
		LrgLoad        after;

		load.speed = pow (10.0, g_test_rand_double_range (0.5, 3.5));
		load.mass = pow (10.0, g_test_rand_double_range (-4.0, -1.0));
		load.diameter = 0.0012 * pow (10.0, g_test_rand_double_range (0.0, 1.2));
		load.length = load.diameter * g_test_rand_double_range (0.5, 6.0);
		load.core_mass = load.mass * g_test_rand_double_range (0.0, 1.0);
		load.core_diameter = load.diameter * g_test_rand_double_range (0.05, 1.0);
		load.core_length = load.length * g_test_rand_double_range (0.05, 1.0);
		load.core_hardness = pow (10.0, g_test_rand_double_range (8.0, 10.6));
		load.core_strength = load.core_hardness / 3.0;
		load.hollow = i % 3u == 0 ? 0.5 * load.diameter : 0.0;
		load.angle = i % 2u == 0 ? 0.0 : g_test_rand_double_range (0.0, 1.4);
		mark = strike (&load, materials[i % G_N_ELEMENTS (materials)], pow (10.0, g_test_rand_double_range (-4.0, 0.0)));
		g_assert_true (isfinite (mark.speed_out) && isfinite (mark.mass_out) && isfinite (mark.depth) && isfinite (mark.diameter_out) && isfinite (mark.broken));
		g_assert_cmpfloat (mark.speed_out, <=, load.speed * (1.0 + 1e-9));
		g_assert_cmpfloat (mark.mass_out, <=, load.mass * (1.0 + 1e-9));
		g_assert_cmpfloat (mark.broken, >=, 0.0);
		g_assert_cmpfloat (mark.broken, <=, 1.0);
		g_assert_cmpfloat_with_epsilon (mark.energy_in, mark.energy_layer + mark.energy_projectile + mark.energy_pieces + mark.energy_out, 1e-6 * mark.energy_in);
		if (!mark.through)
			continue;
		after = load;
		lrg_load_follow (&after, &mark);
		g_assert_cmpfloat (lrg_load_get_energy (&after), <=, lrg_load_get_energy (&load) * (1.0 + 1e-9));
		g_assert_cmpfloat (after.core_mass, <=, after.mass * (1.0 + 1e-9));
	}
}

/* What each level holds and what it does not, how deep it is pushed in, and a second shot
 * beside the first. */
static void
test_armour (void)
{
	g_autoptr(LrgOutfit)        soft = wear ("soft-iiia");
	g_autoptr(LrgOutfit)        steel = wear ("plate-iii-steel");
	g_autoptr(LrgOutfit)        ceramic = wear ("plate-iv-ceramic");
	g_autoptr(LrgWoundSettings) settings = lrg_wound_settings_new ();
	LrgWoundTrack               track;
	LrgLoad                     load;

	track = shoot_at (soft, NULL, "9mm-fmj-124", 448.0, 0.0f);
	g_assert_cmpint (track.outcome, ==, LRG_WOUND_OUTCOME_STOPPED);
	track = shoot_at (soft, NULL, "357-jsp-158", 436.0, 0.0f);
	g_assert_cmpint (track.outcome, ==, LRG_WOUND_OUTCOME_STOPPED);
	track = shoot_at (soft, NULL, "5-56-fmj-55", 960.0, 0.0f);
	g_assert_cmpint (track.outcome, !=, LRG_WOUND_OUTCOME_STOPPED);
	track = shoot_at (steel, NULL, "7-62-fmj-147", 847.0, 0.0f);
	g_assert_cmpint (track.outcome, ==, LRG_WOUND_OUTCOME_STOPPED);
	track = shoot_at (steel, NULL, "7-62-ap-166", 878.0, 0.0f);
	g_assert_cmpint (track.outcome, !=, LRG_WOUND_OUTCOME_STOPPED);
	/* a plate of ceramic holds that once, and next to it no more */
	track = shoot_at (ceramic, NULL, "7-62-ap-166", 878.0, 0.0f);
	g_assert_cmpint (track.outcome, ==, LRG_WOUND_OUTCOME_STOPPED);
	track = shoot_at (ceramic, NULL, "7-62-ap-166", 878.0, 0.02f);
	g_assert_cmpint (track.outcome, !=, LRG_WOUND_OUTCOME_STOPPED);
	track = shoot_at (ceramic, NULL, "7-62-ap-166", 878.0, -0.09f);
	g_assert_cmpint (track.outcome, ==, LRG_WOUND_OUTCOME_STOPPED);

	/* off until somebody asks: a vest is only dented */
	track = shoot_at (soft, NULL, "9mm-fmj-124", 448.0, 0.0f);
	g_test_message ("without it %.0f mm", 1e3 * track.dent);
	load = make ("9mm-fmj-124", 448.0);
	physics_check ("terminal", "9 mm at 448 m/s into a soft vest, in clay", "NIJ 0101.06 allows 44; 30 to 42 are common (quoted; fitted to it)", "mm", 36.0, 1e3 * lrg_load_get_backface (&load, 5.6), 6.0);
	load = make ("357-jsp-158", 436.0);
	g_assert_cmpfloat (lrg_load_get_backface (&load, 5.6), >, 0.036);
	g_assert_cmpfloat (lrg_load_get_backface (&load, 5.6), <, 0.050);
	load = make ("7-62-ap-166", 878.0);
	g_assert_cmpfloat (lrg_load_get_backface (&load, 40.0), <, 0.036);
	load.mass = NAN;
	g_assert_cmpfloat (lrg_load_get_backface (&load, 40.0), ==, 0.0);
	g_assert_true (lrg_wound_settings_set_constant (settings, "behind-armour", 1.0));
	track = shoot_at (soft, settings, "9mm-fmj-124", 448.0, 0.0f);
	g_assert_cmpint (track.outcome, ==, LRG_WOUND_OUTCOME_STOPPED);
	load = make ("9mm-fmj-124", 448.0);
	g_assert_cmpfloat_with_epsilon (track.dent, lrg_load_get_backface (&load, 5.6), 0.002);
}

static void
on_goes_off (LrgAirGunComponent *gun,
             const gfloat       *point,
             gdouble             heat,
             gdouble             blast,
             gdouble             time,
             gdouble            *seen)
{
	(void) gun;
	(void) time;
	g_assert_cmpfloat (point[2], <, -9.0f);
	seen[0] += heat;
	seen[1] += blast;
	seen[2] += 1.0;
	seen[3] = (gdouble) point[0];
	seen[4] = (gdouble) point[1];
	seen[5] = (gdouble) point[2] + 0.01;
}

/* An incendiary flashes on steel and lights the fire of the level, one that bursts makes a wave
 * too, ball does nothing, and no one of them does it on wood. */
static void
test_goes_off (void)
{
	static const struct { const gchar *cartridge; const gchar *made; gdouble heat, blast; } shots[] = {
		{ "50-bmg-ball", "mild-steel", 0.0, 0.0 }, { "50-bmg-api", "mild-steel", 8000.0, 0.0 }, { "50-bmg-heiap", "mild-steel", 8000.0, 4500.0 }, { "50-bmg-api", "pine", 0.0, 0.0 }
	};
	guint i, way;

	for (way = 0; way < 2u; way++)
		for (i = 0; i < G_N_ELEMENTS (shots); i++)
		{
			g_autoptr(LrgLevelSerializer) serializer = lrg_level_serializer_new ();
			g_autoptr(GError)             error = NULL;
			g_autoptr(LrgLevel)           level = NULL;
			g_autoptr(LrgWorld3D)         world = lrg_world3d_new ();
			g_autoptr(LrgDestructionWorld) breaks = lrg_destruction_world_new ();
			g_autoptr(LrgFireSystem)      fire = lrg_fire_system_new (breaks);
					gdouble                       seen[6] = { 0.0, 0.0, 0.0, 0.0, 1.5, -9.98 };
			LrgFirearmComponent          *gun;
			gboolean                      burst = FALSE;
			guint                         t;
			g_autofree gchar             *yaml = g_strdup_printf (
				"type: level\n"
				"name: plate\n"
				"materials: {projectiles: true, breaking: true, trajectory: %s}\n"
				"nodes:\n"
				"  - name: Plate\n"
				"    transform: {location: [0, 1.5, -10]}\n"
				"    visual: {kind: primitive, primitive: cube, params: {size_x: 1, size_y: 1, size_z: 0.01}}\n"
				"    physics: {body: static, shapes: [{kind: box, half_extents: [0.5, 0.5, 0.005]}]}\n"
				"    components:\n"
				"      - {type: failure-panel3d, props: {made-of: %s}}\n"
				"  - name: Gun\n"
				"    transform: {location: [0, 1.5, 0]}\n"
				"    components:\n"
				"      - {type: firearm3d, props: {firearm: rifle-50, cartridge: %s}}\n"
				"    children:\n"
				"      - name: Muzzle\n"
				"        components:\n"
				"          - {type: air-gun3d}\n", way == 0 ? "true" : "false", shots[i].made, shots[i].cartridge);

			level = lrg_level_serializer_load_from_data (serializer, yaml, -1, &error);
			g_assert_no_error (error);
			(void) lrg_world3d_ensure_physics (world);
			g_assert_true (lrg_level_instantiate_3d (level, world, NULL, &error));
			g_assert_no_error (error);
			lrg_fire_component_share (world, fire);
			gun = LRG_FIREARM_COMPONENT (lrg_entity3d_get_component (lrg_world3d_find_by_name (world, "Gun"), LRG_TYPE_FIREARM_COMPONENT));
			g_signal_connect (lrg_entity3d_get_component (lrg_world3d_find_by_name (world, "Muzzle"), LRG_TYPE_AIR_GUN_COMPONENT), "goes-off", G_CALLBACK (on_goes_off), seen);
			for (t = 0; t < 60u; t++)
			{
				lrg_firearm_component_set_trigger (gun, t > 3u && t < 10u);
				lrg_world3d_step (world, 1.0f / 60.0f);
				burst = burst || lrg_world3d_find_by_name (world, "Burst") != NULL;
			}
			g_test_message ("%s at %s, way %u: %.0f J, %.0f J, %.0f times, %u cells", shots[i].cartridge, shots[i].made, way, seen[0], seen[1], seen[2], lrg_fire_system_get_cell_count (fire));
			g_assert_cmpfloat_with_epsilon (seen[0], shots[i].heat, 1.0);
			g_assert_cmpfloat_with_epsilon (seen[1], shots[i].blast, 1.0);
			g_assert_cmpfloat (seen[2], ==, shots[i].heat > 0.0 ? 1.0 : 0.0);
			g_assert_cmpint (burst, ==, shots[i].heat > 0.0);
			g_assert_null (lrg_world3d_find_by_name (world, "Burst"));
			if (shots[i].heat > 0.0)
				g_assert_cmpfloat (lrg_fire_system_sample_temperature (fire, seen + 3), >, 1000.0);
			else
				g_assert_cmpuint (lrg_fire_system_get_cell_count (fire), ==, 0);
			lrg_fire_component_share (world, NULL);
		}
}

static void
on_splash (LrgAirGunComponent *gun,
           const gfloat       *point,
           gdouble             energy,
           gdouble             time,
           gdouble            *seen)
{
	(void) gun;
	(void) time;
	seen[0] += 1.0;
	seen[1] = (gdouble) point[1];
	seen[2] = energy;
}

static void
on_blow (LrgAirGunComponent *gun,
         const LrgImpact    *blow,
         const gfloat       *at,
         const gfloat       *normal,
         guint               body,
         gdouble             time,
         gdouble            *seen)
{
	(void) gun;
	(void) at;
	(void) normal;
	(void) body;
	(void) time;
	seen[3] = MAX (seen[3], blow->speed);
}

static LrgWorld3D *
open_pool (const gchar *cartridge,
           const gchar *firearm,
           gfloat       height,
           gfloat       pitch,
           gboolean     trajectory,
           LrgLevel   **level)
{
	g_autoptr(LrgLevelSerializer) serializer = lrg_level_serializer_new ();
	g_autoptr(GError)             error = NULL;
	LrgWorld3D                   *world = lrg_world3d_new ();
	g_autofree gchar             *yaml = g_strdup_printf (
		"type: level\n"
		"name: pool\n"
		"materials: {projectiles: true, trajectory: %s}\n"
		"nodes:\n"
		"  - {name: Pond, transform: {location: [0, 2, 0]}, components: [{type: liquid3d, props: {size-x: 5, size-y: 5, size-z: 24, cell: 0.25}}]}\n"
		"  - {name: Bath, transform: {location: [0, 0.1, 0]}, components: [{type: liquid-source3d, props: {fill: 2.0}}]}\n"
		"  - name: Bottom\n"
		"    transform: {location: [0, -0.25, 0]}\n"
		"    physics: {body: static, shapes: [{kind: box, half_extents: [2.5, 0.25, 12]}]}\n"
		"  - name: Wall\n"
		"    transform: {location: [0, 2, -3.1]}\n"
		"    physics: {body: static, shapes: [{kind: box, half_extents: [2.5, 2, 0.1]}]}\n"
		"  - name: Gun\n"
		"    transform: {location: [0, %g, 0], rotation: [%g, 0, 0]}\n"
		"    components:\n"
		"      - {type: firearm3d, props: {firearm: %s, cartridge: %s}}\n"
		"    children:\n"
		"      - name: Muzzle\n"
		"        components:\n"
		"          - {type: air-gun3d}\n", trajectory ? "true" : "false", (gdouble) height, (gdouble) pitch, firearm, cartridge);

	*level = lrg_level_serializer_load_from_data (serializer, yaml, -1, &error);
	g_assert_no_error (error);
	(void) lrg_world3d_ensure_physics (world);
	g_assert_true (lrg_level_instantiate_3d (*level, world, NULL, &error));
	g_assert_no_error (error);
	return world;
}

/* From above there is a splash, bubbles, and a rifle bullet that does not reach the bottom while
 * a heavy one does; under water a pistol does not reach a wall 3 m away, and its bullet leaves
 * the barrel slower. */
static void
test_water (void)
{
	static const struct { const gchar *firearm; const gchar *cartridge; gfloat height, pitch; gboolean splashes, arrives; } shots[] = {
		{ "rifle-556", "5-56x45-fmj", 3.0f, -1.45f, TRUE, FALSE }, { "rifle-50", "50-bmg-ball", 3.0f, -1.45f, TRUE, TRUE },
		{ "pistol-1911", "45-acp-fmj", 1.0f, 0.0f, FALSE, FALSE }, { "pistol-1911", "45-acp-fmj", 3.0f, 0.0f, FALSE, TRUE }
	};
	gdouble left[G_N_ELEMENTS (shots)];
	guint   i;

	for (i = 0; i < G_N_ELEMENTS (shots); i++)
	{
		g_autoptr(LrgLevel)   level = NULL;
		g_autoptr(LrgWorld3D) world = open_pool (shots[i].cartridge, shots[i].firearm, shots[i].height, shots[i].pitch, TRUE, &level);
		LrgEntity3D          *muzzle = lrg_world3d_find_by_name (world, "Muzzle");
		LrgFirearmComponent  *gun = LRG_FIREARM_COMPONENT (lrg_entity3d_get_component (lrg_world3d_find_by_name (world, "Gun"), LRG_TYPE_FIREARM_COMPONENT));
		gdouble               seen[4] = { 0.0, 0.0, 0.0, 0.0 };
		gboolean              wake = FALSE, splash = FALSE;
		LrgInteriorShot       shot;
		guint                 t;

		g_signal_connect (lrg_entity3d_get_component (muzzle, LRG_TYPE_AIR_GUN_COMPONENT), "splashes", G_CALLBACK (on_splash), seen);
		g_signal_connect (lrg_entity3d_get_component (muzzle, LRG_TYPE_AIR_GUN_COMPONENT), "hit", G_CALLBACK (on_blow), seen);
		for (t = 0; t < 120u; t++)
		{
			lrg_firearm_component_set_trigger (gun, t > 30u && t < 40u);
			lrg_world3d_step (world, 1.0f / 60.0f);
			wake = wake || lrg_world3d_find_by_name (world, "Wake") != NULL;
			splash = splash || lrg_world3d_find_by_name (world, "Splash") != NULL;
		}
		g_assert_true (lrg_action_get_shot (lrg_firearm_component_get_action (gun), &shot));
		left[i] = shot.speed;
		g_test_message ("%s from %.0f m: %.0f m/s out of the barrel, %.0f splashes at %.2f m, %.0f m/s where it hit", shots[i].cartridge, (gdouble) shots[i].height, shot.speed, seen[0],
		                seen[1], seen[3]);
		g_assert_cmpfloat (seen[0], ==, shots[i].splashes ? 1.0 : 0.0);
		g_assert_cmpint (splash, ==, shots[i].splashes);
		g_assert_cmpint (wake, ==, shots[i].height < 2.0f || shots[i].splashes);
		if (shots[i].splashes)
			g_assert_cmpfloat_with_epsilon (seen[1], 2.0, 0.1);
		if (shots[i].arrives)
			g_assert_cmpfloat (seen[3], >, 30.0);
		else
			g_assert_cmpfloat (seen[3], ==, 0.0);
	}
	/* 13 g of water before 15 g of lead */
	g_assert_cmpfloat (left[2], <, 0.9 * left[3]);
	/* the same law without a level: in two halves it is as far as in one */
	{
		LrgLoad whole = make ("45-fmj-230", 256.0), halves = whole;
		gdouble yaw = 0.02, went;

		went = lrg_load_go_through_liquid (&whole, NULL, 1000.0, 0.3, &yaw);
		g_assert_cmpfloat_with_epsilon (went, 0.3, 1e-9);
		g_assert_cmpfloat (whole.speed, <, 200.0);
		yaw = 0.02;
		(void) lrg_load_go_through_liquid (&halves, NULL, 1000.0, 0.15, &yaw);
		(void) lrg_load_go_through_liquid (&halves, NULL, 1000.0, 0.15, &yaw);
		g_assert_cmpfloat_with_epsilon (halves.speed, whole.speed, 0.05 * whole.speed);
		g_assert_cmpfloat (lrg_load_go_through_liquid (&whole, NULL, 1000.0, 50.0, NULL), <, 3.0);
	}
}

/* Sand flies, and there is a hole; without the switch the ground stays as it was. */
static void
test_sand (void)
{
	guint i;

	for (i = 0; i < 2u; i++)
	{
		g_autoptr(LrgLevelSerializer) serializer = lrg_level_serializer_new ();
		g_autoptr(GError)             error = NULL;
		g_autoptr(LrgLevel)           level = NULL;
		g_autoptr(LrgWorld3D)         world = lrg_world3d_new ();
		LrgFirearmComponent          *gun;
		LrgGroundComponent           *ground;
		gdouble                       before, after, x;
		guint                         t;
		g_autofree gchar             *yaml = g_strdup_printf (
			"type: level\n"
			"name: beach\n"
			"materials: {projectiles: %s}\n"
			"nodes:\n"
			"  - name: Beach\n"
			"    components:\n"
			"      - {type: ground3d, props: {size-x: 3, size-z: 3, soil: sand, depth: 0.5, cell: 0.02}}\n"
			"  - name: Gun\n"
			"    transform: {location: [0, 1.5, 0], rotation: [-1.5708, 0, 0]}\n"
			"    components:\n"
			"      - {type: firearm3d, props: {firearm: rifle-308, cartridge: 7-62x51-fmj}}\n"
			"    children:\n"
			"      - name: Muzzle\n"
			"        components:\n"
			"          - {type: air-gun3d}\n", i == 0 ? "true" : "false");

		level = lrg_level_serializer_load_from_data (serializer, yaml, -1, &error);
		g_assert_no_error (error);
		(void) lrg_world3d_ensure_physics (world);
		g_assert_true (lrg_level_instantiate_3d (level, world, NULL, &error));
		g_assert_no_error (error);
		gun = LRG_FIREARM_COMPONENT (lrg_entity3d_get_component (lrg_world3d_find_by_name (world, "Gun"), LRG_TYPE_FIREARM_COMPONENT));
		ground = LRG_GROUND_COMPONENT (lrg_entity3d_get_component (lrg_world3d_find_by_name (world, "Beach"), LRG_TYPE_GROUND_COMPONENT));
		for (t = 0; t < 10u; t++)
			lrg_world3d_step (world, 1.0f / 60.0f);
		before = lrg_ground_get_height (lrg_ground_component_get_ground (ground), 0.0, 0.0);
		for (t = 0; t < 120u; t++)
		{
			lrg_firearm_component_set_trigger (gun, t < 10u);
			lrg_world3d_step (world, 1.0f / 60.0f);
		}
		after = before;
		for (x = -0.1; x <= 0.1; x += 0.01)
			after = MIN (after, lrg_ground_get_height (lrg_ground_component_get_ground (ground), x, x));
		g_test_message ("%.1f cm deep", 100.0 * (before - after));
		if (i == 0)
		{
			g_assert_cmpfloat (before - after, >, 0.01);
			g_assert_cmpfloat (before - after, <, 0.15);
		}
		else
			g_assert_cmpfloat (before, ==, after);
	}
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	(void) lrg_engine_startup (lrg_engine_get_default (), NULL);
	g_test_add_func ("/terminal/steel", test_steel);
	g_test_add_func ("/terminal/parts", test_parts);
	g_test_add_func ("/terminal/any", test_any);
	g_test_add_func ("/terminal/powder-and-slug", test_powder_and_slug);
	g_test_add_func ("/terminal/lump", test_lump);
	g_test_add_func ("/terminal/gelatine", test_gelatine);
	g_test_add_func ("/terminal/armour", test_armour);
	g_test_add_func ("/terminal/armour/ceramic-sheet", test_ceramic_sheet);
	g_test_add_func ("/terminal/goes-off", test_goes_off);
	g_test_add_func ("/terminal/water", test_water);
	g_test_add_func ("/terminal/sand", test_sand);
	return g_test_run ();
}
