/* test-cartridge.c - cartridges, and what happens in a barrel
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include <math.h>
#include <string.h>
#include <libregnum.h>

#include "lrg-physics-check.h"

#define N_KINDS (7u)

static LrgCartridge *
make (LrgCartridgeKind kind)
{
	g_autoptr(GError) error = NULL;
	LrgCartridgeSpec  spec;
	LrgCartridge     *made;

	lrg_cartridge_spec_init (&spec, kind);
	made = lrg_cartridge_new (&spec, &error);
	g_assert_no_error (error);
	g_assert_null (lrg_cartridge_get_name (made));
	return made;
}

/* Each has the pressure and the speed of its test barrel. */
static void
test_published (void)
{
	guint i;

	for (i = 0; i < N_KINDS; i++)
	{
		g_autoptr(LrgCartridge) cartridge = make ((LrgCartridgeKind) i);
		LrgCartridgeSpec        spec;
		LrgInteriorSetup        setup;
		LrgInteriorShot         shot;

		lrg_cartridge_get_spec (cartridge, &spec);
		lrg_interior_setup_init (&setup, spec.barrel);
		lrg_interior_fire (cartridge, &setup, &shot);
		g_test_message ("%u: %.0f m/s of %.0f, %.0f MPa of %.0f, %.2f ms, %.2f N s", i, shot.speed, spec.speed, shot.peak * 1e-6, spec.pressure * 1e-6,
		                shot.time * 1e3, shot.push);
		g_assert_false (shot.stuck);
		g_assert_cmpfloat_with_epsilon (shot.speed, spec.speed, 0.01 * spec.speed);
		g_assert_cmpfloat_with_epsilon (shot.peak, spec.pressure, 0.01 * spec.pressure);
		if (i == LRG_CARTRIDGE_KIND_45_ACP)
			physics_check ("firearms", "recoil of .45 ACP, 14.9 g", "bullet 3.8 N s, and gas at 1430 m/s (Hatcher)", "N s", 4.27, shot.push, 0.3);
		if (i == LRG_CARTRIDGE_KIND_7_62X51)
		{
			physics_check ("firearms", "recoil of 7.62x51, 9.5 g", "bullet 8.0 N s, and gas at 1430 m/s (Hatcher)", "N s", 12.2, shot.push, 0.9);
			physics_check ("firearms", "of its energy the bullet of 7.62x51 has", "Hatcher's Notebook, 1947: 30 %", "", 0.30, 0.5 * spec.bullet_mass * shot.speed * shot.speed / (spec.gas * 1.0e6 / 0.24), 0.06);
		}
		g_assert_cmpfloat (shot.push, >, spec.bullet_mass * shot.speed);
		g_assert_cmpfloat (shot.push, <, 2.2 * spec.bullet_mass * shot.speed);
	}
}

/* What was not fitted: other barrels, and recoil. */
static void
test_barrels (void)
{
	/* a carbine of 14.5 inches: 884 to 905 m/s are published for 4 g, and it comes out some 4 %
	 * too slow; 11.5 inches: 800 to 840 */
	static const struct { LrgCartridgeKind kind; gdouble barrel; gdouble least; gdouble most; } known[] = {
		{ LRG_CARTRIDGE_KIND_5_56X45, 0.368, 848.0, 910.0 },
		{ LRG_CARTRIDGE_KIND_5_56X45, 0.292, 790.0, 845.0 },
		{ LRG_CARTRIDGE_KIND_9X19, 0.225, 390.0, 440.0 },
		{ LRG_CARTRIDGE_KIND_45_ACP, 0.105, 235.0, 250.0 },
	};
	guint  i;
	gdouble last = 0.0, length;

	for (i = 0; i < G_N_ELEMENTS (known); i++)
	{
		g_autoptr(LrgCartridge) cartridge = make (known[i].kind);
		LrgInteriorSetup        setup;
		LrgInteriorShot         shot;

		lrg_interior_setup_init (&setup, known[i].barrel);
		lrg_interior_fire (cartridge, &setup, &shot);
		g_test_message ("%u from %.0f mm: %.0f m/s", (guint) known[i].kind, known[i].barrel * 1e3, shot.speed);
		if (i == 0)
			physics_off ("firearms", "4 g of 5.56x45 out of 368 mm", "makers and armies, 884 to 905 m/s", "m/s", 895.0, shot.speed, 11.0, 47.0);
		g_assert_cmpfloat (shot.speed, >, known[i].least);
		g_assert_cmpfloat (shot.speed, <, known[i].most);
	}
	/* longer is faster, with less behind it at the muzzle */
	{
		g_autoptr(LrgCartridge) cartridge = make (LRG_CARTRIDGE_KIND_7_62X51);
		gdouble                 pressure = G_MAXDOUBLE;

		for (length = 0.2; length < 0.75; length += 0.05)
		{
			LrgInteriorSetup setup;
			LrgInteriorShot  shot;

			lrg_interior_setup_init (&setup, length);
			lrg_interior_fire (cartridge, &setup, &shot);
			g_assert_cmpfloat (shot.speed, >, last);
			g_assert_cmpfloat (shot.muzzle, <, pressure);
			last = shot.speed;
			pressure = shot.muzzle;
		}
	}
}

/* A weak one is slow, one without powder stays in the barrel, and what stands in front of a
 * bullet makes the pressure rise. */
static void
test_faults (void)
{
	g_autoptr(LrgCartridge) cartridge = make (LRG_CARTRIDGE_KIND_45_ACP);
	LrgInteriorSetup        setup;
	LrgInteriorShot         good, weak, squib, blocked, leaks, rubs, port;

	lrg_interior_setup_init (&setup, 0.127);
	lrg_interior_fire (cartridge, &setup, &good);
	setup.strength = 0.5;
	lrg_interior_fire (cartridge, &setup, &weak);
	setup.strength = 0.02;
	lrg_interior_fire (cartridge, &setup, &squib);
	g_assert_false (weak.stuck);
	g_assert_cmpfloat (weak.speed, <, 0.75 * good.speed);
	g_assert_true (squib.stuck);
	g_assert_cmpfloat (squib.speed, ==, 0.0);
	g_assert_cmpfloat (squib.push, ==, 0.0);
	g_assert_cmpfloat (squib.where, >, 0.0158);
	g_assert_cmpfloat (squib.where, <, 0.05);
	lrg_interior_setup_init (&setup, 0.127);
	setup.block = 0.010;
	lrg_interior_fire (cartridge, &setup, &blocked);
	g_assert_cmpfloat (blocked.peak, >, 1.2 * good.peak);
	g_assert_cmpfloat (blocked.speed, <, good.speed);
	lrg_interior_setup_init (&setup, 0.127);
	setup.gap = 3e-6;
	lrg_interior_fire (cartridge, &setup, &leaks);
	g_assert_cmpfloat (leaks.speed, <, good.speed);
	lrg_interior_setup_init (&setup, 0.127);
	setup.drag = 10e6;
	lrg_interior_fire (cartridge, &setup, &rubs);
	g_assert_cmpfloat (rubs.speed, <, good.speed);
	lrg_interior_setup_init (&setup, 0.127);
	setup.port = 0.08;
	lrg_interior_fire (cartridge, &setup, &port);
	g_assert_cmpfloat (port.port, >, port.muzzle);
	g_assert_cmpfloat (port.port, <, port.peak);
	g_assert_cmpfloat (port.port_time, >, 0.0);
	g_assert_cmpfloat (good.port, ==, 0.0);
	/* nothing that anybody sets makes numbers that are none */
	lrg_interior_setup_init (&setup, -1.0);
	setup.strength = 1e9;
	setup.block = -5.0;
	setup.wall = -3.0;
	lrg_interior_fire (cartridge, &setup, &port);
	g_assert_true (isfinite (port.speed) && isfinite (port.peak) && isfinite (port.heat) && isfinite (port.push));
}

static void
test_curve (void)
{
	g_autoptr(LrgCartridge) cartridge = make (LRG_CARTRIDGE_KIND_9X19);
	g_autoptr(GArray)       curve = NULL;
	LrgInteriorSetup        setup;
	LrgInteriorShot         shot;
	gdouble                 most = 0.0;
	guint                   i;

	lrg_interior_setup_init (&setup, 0.105);
	lrg_interior_fire (cartridge, &setup, &shot);
	curve = lrg_interior_get_curve (cartridge, &setup, 200);
	g_assert_cmpuint (curve->len, ==, 200);
	for (i = 0; i < curve->len; i++)
	{
		const LrgInteriorPoint *point = &g_array_index (curve, LrgInteriorPoint, i);

		most = MAX (most, point->pressure);
		if (i > 0)
			g_assert_cmpfloat (point->travel, >=, g_array_index (curve, LrgInteriorPoint, i - 1u).travel);
	}
	g_assert_cmpfloat_with_epsilon (most, shot.peak, 0.02 * shot.peak);
	g_assert_cmpfloat_with_epsilon (g_array_index (curve, LrgInteriorPoint, 199).speed, shot.speed, 0.01 * shot.speed);
}

static void
test_file (void)
{
	static const struct { const gchar *text; const gchar *says; } wrong[] = {
		{ "like: 8x8\n", "/like" }, { "bore: -1\n", "/bore" }, { "colour: red\n", "unknown key" }, { "rim: huge\n", "/rim" }, { "- 1\n", "" },
		{ "room: 1.0e-7\ngas: 0.001\n", "do not go into" }, { "pellets: 0\n", "/pellets" }, { "bore: [\n", "" },
	};
	g_autoptr(GError)       error = NULL;
	g_autoptr(LrgCartridge) hot = lrg_cartridge_new_from_data ("name: Hot load\nlike: 45-acp\nspeed: 290\npressure: 150.0e+6\nbullet-mass: 0.012\n", -1, NULL, &error);
	LrgCartridgeSpec        spec;
	guint                   i;

	g_assert_no_error (error);
	g_assert_cmpstr (lrg_cartridge_get_name (hot), ==, "Hot load");
	lrg_cartridge_get_spec (hot, &spec);
	g_assert_cmpfloat_with_epsilon (spec.speed, 290.0, 1e-3);
	g_assert_cmpfloat_with_epsilon (spec.bore, 11.48e-3, 1e-9);
	for (i = 0; i < G_N_ELEMENTS (wrong); i++)
	{
		g_autoptr(GError) told = NULL;

		g_assert_null (lrg_cartridge_new_from_data (wrong[i].text, -1, "x.cartridge.yaml", &told));
		g_assert_error (told, LRG_FIREARM_ERROR, LRG_FIREARM_ERROR_FILE);
		g_assert_nonnull (strstr (told->message, "x.cartridge.yaml"));
		g_assert_nonnull (strstr (told->message, wrong[i].says));
	}
	{
		g_autoptr(LrgCartridge) dotted = lrg_cartridge_new_from_data ("like: 5.56x45\n", -1, NULL, &error);

		g_assert_no_error (error);
		lrg_cartridge_get_spec (dotted, &spec);
		g_assert_cmpfloat_with_epsilon (spec.speed, 930.0, 1e-9);
	}
	g_assert_null (lrg_cartridge_new_from_file ("/no/such.cartridge.yaml", &error));
	g_assert_nonnull (error);
	g_clear_error (&error);
	lrg_cartridge_spec_init (&spec, LRG_CARTRIDGE_KIND_9X19);
	spec.barrel = 0.01;
	g_assert_false (lrg_cartridge_spec_check (&spec, &error));
	g_assert_error (error, LRG_FIREARM_ERROR, LRG_FIREARM_ERROR_SPEC);
	g_assert_null (lrg_cartridge_new (&spec, NULL));
	g_assert_cmpuint (LRG_TYPE_CARTRIDGE_KIND, !=, LRG_TYPE_CARTRIDGE_RIM);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/cartridge/published", test_published);
	g_test_add_func ("/cartridge/barrels", test_barrels);
	g_test_add_func ("/cartridge/faults", test_faults);
	g_test_add_func ("/cartridge/curve", test_curve);
	g_test_add_func ("/cartridge/file", test_file);
	return g_test_run ();
}
