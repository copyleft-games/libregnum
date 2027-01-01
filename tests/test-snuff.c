/* test-snuff.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include <libregnum.h>
#include <glib/gstdio.h>
#include <math.h>

#include "lrg-physics-check.h"

#define DT (1.0f / 60.0f)

/* A blast that is too small or too far off fails; more never does less. */
static void
test_charge (void)
{
	const gdouble watts[] = { 80.0, 60e3, 5e6, 3e8 };
	LrgSnuffFire  fire;
	LrgSnuffing   what;
	gdouble       before = 0.0;
	guint         i;

	for (i = 0; i < G_N_ELEMENTS (watts); i++)
	{
		gdouble near, far;

		lrg_snuff_fire_init (&fire, watts[i], 0.2);
		near = lrg_snuff_get_charge (&fire, 2.0, LRG_BLAST_BURST_GROUND);
		far = lrg_snuff_get_charge (&fire, 10.0, LRG_BLAST_BURST_GROUND);
		g_test_message ("%.0f kW: %.3g kg at 2 m, %.3g kg at 10 m", 1e-3 * watts[i], near, far);
		g_assert_cmpfloat (near, >, before);
		g_assert_cmpfloat (far, >, near);
		g_assert_true (lrg_snuff_blast (&fire, 1.1 * near, 2.0, LRG_BLAST_BURST_GROUND, &what));
		g_assert_false (lrg_snuff_blast (&fire, 0.9 * near, 2.0, LRG_BLAST_BURST_GROUND, &what));
		before = near;
	}
	/* a well of 300 MW: what a wheelbarrow holds does it from beside it, not from across the road,
	 * and a tenth of that does not */
	g_assert_true (lrg_snuff_blast (&fire, 100.0, 3.0, LRG_BLAST_BURST_GROUND, &what));
	g_assert_cmpfloat (what.speed, >, what.needs_speed);
	g_assert_cmpfloat (what.way, >, what.needs_way);
	/* it is the wind that does it: the oxygen it takes is that of a small room */
	physics_check ("explosives", "oxygen that 100 kg of TNT lack", "C7H5N3O6 takes 21/4 O2: 168 g for 227 g", "kg", 100.0 * 168.0 / 227.1, what.oxygen, 0.2);
	g_assert_cmpfloat (what.lacks, >, 0.0);
	g_assert_cmpfloat (what.lacks, <=, 1.0);
	g_assert_false (lrg_snuff_blast (&fire, 100.0, 15.0, LRG_BLAST_BURST_GROUND, &what));
	g_assert_false (what.out);
	g_assert_false (lrg_snuff_blast (&fire, 10.0, 3.0, LRG_BLAST_BURST_GROUND, &what));
	/* a pipe that glows lights it again */
	fire.hottest = 900.0;
	g_assert_false (lrg_snuff_blast (&fire, 100.0, 3.0, LRG_BLAST_BURST_GROUND, &what));
	g_assert_true (what.out);
	g_assert_true (what.again);
	/* nothing, and what is no number */
	g_assert_false (lrg_snuff_blast (&fire, 0.0, 3.0, LRG_BLAST_BURST_GROUND, &what));
	g_assert_false (lrg_snuff_blast (&fire, NAN, 3.0, LRG_BLAST_BURST_GROUND, &what));
	lrg_snuff_fire_init (&fire, 0.0, 0.0);
	g_assert_false (lrg_snuff_blast (&fire, 100.0, 3.0, LRG_BLAST_BURST_GROUND, &what));
	lrg_snuff_fire_init (&fire, 1e12, 100.0);
	g_assert_cmpfloat (lrg_snuff_get_charge (&fire, 100.0, LRG_BLAST_BURST_AIR), ==, 0.0);
}

static LrgWorld3D *
load (const gchar *switches,
      const gchar *nodes)
{
	g_autofree gchar   *dir = g_dir_make_tmp ("snuff-XXXXXX", NULL);
	g_autofree gchar   *path = g_build_filename (dir, "field.rlevel", NULL);
	g_autofree gchar   *text = g_strconcat ("type: level\nname: field\ndefault_view: 3d\n", switches, "nodes:\n"
	                                        "  - name: Air\n    components:\n      - {type: air-flow3d, props: {wind-speed: 0}}\n", nodes, NULL);
	g_autoptr(LrgLevel) level = NULL;
	g_autoptr(GError)   error = NULL;
	LrgWorld3D         *world = lrg_world3d_new ();

	lrg_engine_startup (lrg_engine_get_default (), NULL);
	lrg_registry_register_builtin (lrg_engine_get_registry (lrg_engine_get_default ()));
	g_assert_true (g_file_set_contents (path, text, -1, NULL));
	level = lrg_level_load_world3d (path, world, &error);
	g_assert_no_error (error);
	g_remove (path);
	g_rmdir (dir);
	return world;
}

#define FIRE   "  - name: Fire\n    transform: {location: [0, 0.1, 0]}\n    components:\n      - {type: flame3d, props: {kind: petrol, watts: 200000, radius: 0.3}}\n"
#define CHARGE "  - name: Charge\n    transform: {location: [2, 0.3, 0]}\n    components:\n      - {type: air-charge3d, props: {mass: %s, fuse: 0.5, on-ground: true}}\n"
/* and a floor, or the wave comes from below */
#define WALL   "  - name: Wall\n    transform: {location: [1, 3, 0]}\n    visual: {kind: primitive, primitive: cube, params: {size_x: 0.4, size_y: 6, size_z: 14}}\n    physics: {body: static}\n" \
               "  - name: Floor\n    transform: {location: [0, -0.25, 0]}\n    visual: {kind: primitive, primitive: cube, params: {size_x: 40, size_y: 0.5, size_z: 40}}\n    physics: {body: static}\n"

static void
on_out (LrgFlameComponent *flame,
        gboolean           burnt,
        gpointer           user_data)
{
	(void) flame;
	g_assert_false (burnt);
	(*(guint *) user_data)++;
}

/* Whether @kg at 2 m put the fire of @nodes out */
static gboolean
goes_out (const gchar *kg,
          const gchar *more,
          const gchar *switches)
{
	g_autofree gchar     *charge = g_strdup_printf (CHARGE, kg);
	g_autofree gchar     *nodes = g_strconcat (FIRE, charge, more, NULL);
	g_autoptr(LrgWorld3D) world = load (switches, nodes);
	LrgFlameComponent    *flame = LRG_FLAME_COMPONENT (lrg_entity3d_get_component (lrg_world3d_find_by_name (world, "Fire"), LRG_TYPE_FLAME_COMPONENT));
	guint                 i, times = 0;
	gboolean              out;

	g_signal_connect (flame, "went-out", G_CALLBACK (on_out), &times);
	for (i = 0; i < 20; i++)
		lrg_world3d_step (world, DT);
	g_assert_cmpint (lrg_flame_component_get_phase (flame), ==, LRG_BURN_PHASE_BURNING);
	for (i = 0; i < 40; i++)
		lrg_world3d_step (world, DT);
	out = lrg_flame_component_get_phase (flame) != LRG_BURN_PHASE_BURNING;
	g_assert_cmpuint (times, ==, out ? 1u : 0u);
	return out;
}

static void
test_level (void)
{
	g_assert_false (goes_out ("0.2", "", ""));
	g_assert_true (goes_out ("6", "", ""));
	/* from behind a wall it does not reach it as it does in the open */
	g_assert_false (goes_out ("6", WALL, ""));
}

/* A charge takes the oxygen of the open air, where that counts. */
static void
test_oxygen (void)
{
	g_autofree gchar     *charge = g_strdup_printf (CHARGE, "10");
	g_autoptr(LrgWorld3D) off = load ("", charge);
	g_autoptr(LrgWorld3D) on = load ("materials: {air-outdoors: on}\n", charge);
	guint                 i;

	for (i = 0; i < 40; i++)
	{
		lrg_world3d_step (off, DT);
		lrg_world3d_step (on, DT);
	}
	g_assert_cmpuint (lrg_open_air_get_count (lrg_open_air_of (off)), ==, 0);
	g_assert_cmpuint (lrg_open_air_get_count (lrg_open_air_of (on)), ==, 1);
	g_assert_cmpfloat_with_epsilon (lrg_open_air_get_missing (lrg_open_air_of (on)), 34.0, 1.5);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/snuff/charge", test_charge);
	g_test_add_func ("/snuff/level", test_level);
	g_test_add_func ("/snuff/oxygen", test_oxygen);
	return g_test_run ();
}
