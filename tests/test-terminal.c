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

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/terminal/steel", test_steel);
	g_test_add_func ("/terminal/parts", test_parts);
	g_test_add_func ("/terminal/lump", test_lump);
	g_test_add_func ("/terminal/gelatine", test_gelatine);
	g_test_add_func ("/terminal/armour", test_armour);
	return g_test_run ();
}
