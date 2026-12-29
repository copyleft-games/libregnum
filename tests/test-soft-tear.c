/* test-soft-tear.c - jelly that breaks
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Balls that go into gelatine, against published thresholds and depths; the same on a table, in
 * steps as games take them; the hole that is seen, saving, and nothing of it unless it is asked for.
 */

#include "lrg-physics-check.h"
#include "lrg-soft-test.h"

/* Shoots a steel ball down into gelatine on the ground.  Returns: m of channel */
static gdouble
shoot (const gchar *name,
       gdouble      stiffness,
       gdouble      toughness,
       gdouble      strength,
       gdouble      cube,
       gdouble      radius,
       gdouble      speed)
{
	g_autoptr(LrgStuff)         stuff = name != NULL ? lrg_stuff_find (name) : soft_stuff (1030.0, stiffness, 0.49, 0.05);
	g_autoptr(LrgSoftWorld)     world = soft_world (0.0, 1);
	g_autoptr(LrgDynamicsWorld) physics = soft_bodies (world, 0.0);
	g_autoptr(LrgPhysicsShape)  shape = lrg_physics_shape_new_sphere ((gfloat) radius);
	const gfloat                half[3] = { 0.05f, 0.05f, 0.05f }, low[3] = { -1.0f, -0.051f, -1.0f }, high[3] = { 1.0f, -0.045f, 1.0f };
	const gfloat                at[3] = { 0.0004f, (gfloat) (0.0502 + radius), 0.0003f }, fast[3] = { 0.0f, (gfloat) -speed, 0.0f };
	g_autoptr(LrgSoftBody)      block = NULL;
	gdouble                     length = 0.0;
	gfloat                      v[3];
	guint                       id, i;

	g_assert_nonnull (stuff);
	if (name == NULL)
	{
		lrg_stuff_set_number (stuff, "toughness", toughness);
		lrg_stuff_set_number (stuff, "tensile-strength", strength);
		lrg_stuff_set_number (stuff, "tear-rate", 0.7);
	}
	block = lrg_soft_body_new_box (stuff, half, cube);
	lrg_soft_body_set_tearing (block, 1.0);
	g_assert_true (lrg_soft_body_hold (block, low, high, 0));
	lrg_soft_world_add (world, LRG_SOFT_THING (block));
	/* a bullet's time */
	g_assert_true (lrg_dynamics_world_set_step_limits (physics, 0.0001f, 1, NULL));
	g_assert_true (lrg_dynamics_world_add_body (physics, shape, LRG_DYNAMICS_BODY_DYNAMIC, (gfloat) (7800.0 * 4.0 / 3.0 * G_PI * radius * radius * radius), at, NULL, &id, NULL));
	g_assert_true (lrg_dynamics_world_set_linear_velocity (physics, id, fast, NULL));
	for (i = 0; i < 400; i++)
	{
		lrg_dynamics_world_step (physics, 0.0001f, NULL, NULL);
		lrg_dynamics_world_get_linear_velocity (physics, id, v, NULL);
		if (v[1] > 0.0f)
			break;
	}
	(void) lrg_soft_body_get_channel (block, 0, &length, NULL, NULL);
	return length;
}

static void
test_threshold (void)
{
	/* 7.5 % gelatine: 7.1 kPa (Forte et al. 2015); toughness and strength between those of 5 and 10 % */
	static const gdouble radii[2] = { 0.0035, 0.0055 };
	guint                i;

	for (i = 0; i < 2; i++)
	{
		gdouble low = 10.0, high = 40.0;

		while (high - low > 1.0)
		{
			const gdouble middle = 0.5 * (low + high);

			if (shoot (NULL, 7100.0, 90.0, 9400.0, 0.02, radii[i], middle) > 0.0)
				high = middle;
			else
				low = middle;
		}
		physics_check ("soft", i == 0 ? "steel ball of 7 mm goes into 7.5 % gelatine from" : "steel ball of 11 mm goes into 7.5 % gelatine from",
		               "Swain et al. 2014, J. Mech. Behav. Biomed. Mater. 29, 385: 20, whatever its size", "m/s", 20.0, 0.5 * (low + high), 4.5);
	}
	g_assert_cmpfloat (shoot ("gelatine", 0, 0, 0, 0.02, 0.00225, 25.0), ==, 0.0);
	g_assert_cmpfloat (shoot ("gelatine", 0, 0, 0, 0.0125, 0.00225, 25.0), ==, 0.0);
}

static void
test_depth (void)
{
	static const gdouble cubes[2] = { 0.02, 0.0125 };
	guint                i;

	for (i = 0; i < 2; i++)
	{
		const gdouble at_50 = shoot ("gelatine", 0, 0, 0, cubes[i], 0.00225, 50.0), at_75 = shoot ("gelatine", 0, 0, 0, cubes[i], 0.00225, 75.0);
		const gdouble at_100 = shoot ("gelatine", 0, 0, 0, cubes[i], 0.00225, 100.0);

		g_test_message ("cubes of %.1f mm", 1e3 * cubes[i]);
		physics_check ("soft", "4.5 mm steel ball at 50 m/s in 10 % gelatine", "regression DoP = 0.584 v - 20.12 (BMJ Military Health 168, 124)", "mm", 9.1, 1e3 * at_50, 6.0);
		physics_check ("soft", "the same at 75 m/s", "the same", "mm", 23.7, 1e3 * at_75, 9.0);
		physics_check ("soft", "the same at 100 m/s; tear-rate was fitted to this", "the same", "mm", 38.3, 1e3 * at_100, 16.0);
	}
}

typedef struct
{
	LrgSoftWorld     *world;
	LrgDynamicsWorld *physics;
	LrgSoftBody      *block;
	guint             ball;
	gdouble           lowest;       /* m from the table to the ball */
	gdouble           ends;
	gdouble           most;         /* the most energy, by what it began with */
	gdouble           aside;        /* m that it lies off the middle at the end */
} Table;

/* A ball falls on a block of jelly, 14 by 14 by 10 cm. */
static void
drop_on_jelly (Table       *table,
               const gchar *material,
               gdouble      cube,
               gdouble      radius,
               gdouble      density,
               gdouble      speed,
               gdouble      tearing,
               gdouble      seconds)
{
	g_autoptr(LrgStuff)        stuff = lrg_stuff_find (material);
	g_autoptr(LrgPhysicsShape) shape = lrg_physics_shape_new_sphere ((gfloat) radius);
	const gfloat               half[3] = { 0.07f, 0.05f, 0.07f }, fast[3] = { 0.0f, (gfloat) -speed, 0.0f };
	const gdouble              mass = density * 4.0 / 3.0 * G_PI * radius * radius * radius;
	gfloat                     at[3] = { 0.003f, 0.0f, 0.002f }, v[3], m[16], low[3], high[3];
	gdouble                    first = 0.0, moving, strained;
	guint                      i;

	g_assert_nonnull (stuff);
	table->world = soft_world (9.81, 4);
	table->physics = soft_bodies (table->world, 9.81);
	table->block = lrg_soft_body_new_box (stuff, half, cube);
	soft_matrix (0.0, 0.05, 0.0, m);
	lrg_soft_body_place (table->block, m);
	if (tearing >= 0.0)
		lrg_soft_body_set_tearing (table->block, tearing);
	(void) soft_box (table->physics, 0.0, 1.0, 0.5, 1.0, 0.0, -0.5, 0.0);
	lrg_soft_world_add (table->world, LRG_SOFT_THING (table->block));
	soft_run (table->world, table->physics, 0.5);
	g_assert_true (lrg_soft_thing_get_bounds (LRG_SOFT_THING (table->block), low, high));
	at[1] = (gfloat) (high[1] + radius + 0.002);
	g_assert_true (lrg_dynamics_world_add_body (table->physics, shape, LRG_DYNAMICS_BODY_DYNAMIC, (gfloat) mass, at, NULL, &table->ball, NULL));
	g_assert_true (lrg_dynamics_world_set_linear_velocity (table->physics, table->ball, fast, NULL));
	table->lowest = 1.0;
	table->most = 0.0;
	for (i = 0; i < seconds / FRAME; i++)
	{
		gdouble all;

		soft_run (table->world, table->physics, FRAME);
		lrg_dynamics_world_get_position (table->physics, table->ball, at, NULL);
		lrg_dynamics_world_get_linear_velocity (table->physics, table->ball, v, NULL);
		lrg_soft_thing_get_energy (LRG_SOFT_THING (table->block), &moving, &strained);
		all = moving + strained + 0.5 * mass * (v[0] * v[0] + v[1] * v[1] + v[2] * v[2]) + 9.81 * mass * at[1];
		if (i == 0)
			first = 0.5 * mass * speed * speed + 9.81 * mass * (high[1] + radius + 0.002) + strained + moving;
		table->most = MAX (table->most, all / first);
		table->lowest = MIN (table->lowest, at[1] - radius);
	}
	table->ends = at[1] - radius;
	table->aside = hypot (at[0], at[2]);
}

static void
clear_table (Table *table)
{
	g_clear_object (&table->block);
	g_clear_object (&table->physics);
	g_clear_object (&table->world);
}

static void
test_table (void)
{
	/* what stays up, what gets stuck in it and what goes to the ground, for two sizes of cubes */
	static const struct { const gchar *what, *material; gdouble radius, density, speed, least, most; } balls[] =
	{
		{ "water, 4 cm, laid on it", "jelly", 0.02, 1000.0, 0.1, 0.06, 0.12 },
		{ "aluminium, 4 cm, 3 m/s", "jelly", 0.02, 2700.0, 3.0, 0.005, 0.07 },
		{ "steel, 4 cm, 3 m/s", "jelly", 0.02, 7800.0, 3.0, -0.005, 0.005 },
		{ "steel, 4 cm, 6 m/s", "jelly", 0.02, 7800.0, 6.0, -0.005, 0.005 },
		{ "steel, 6 cm, 1 m/s", "jelly", 0.03, 7800.0, 1.0, -0.005, 0.005 },
		{ "steel, 4 cm, 3 m/s on gelatine", "gelatine", 0.02, 7800.0, 3.0, 0.06, 0.12 }
	};
	static const gdouble cubes[2] = { 0.02, 0.028 };
	guint                i, c;

	for (i = 0; i < G_N_ELEMENTS (balls); i++)
		for (c = 0; c < 2; c++)
		{
			Table table;

			drop_on_jelly (&table, balls[i].material, cubes[c], balls[i].radius, balls[i].density, balls[i].speed, 1.0, 2.0);
			g_test_message ("%s, cubes of %.0f mm: lowest %.1f mm above the table, ends at %.1f; energy at most %.4f of the first", balls[i].what, 1e3 * cubes[c], 1e3 * table.lowest,
			                1e3 * table.ends, table.most);
			g_assert_cmpfloat (table.ends, >=, balls[i].least);
			g_assert_cmpfloat (table.ends, <=, balls[i].most);
			g_assert_cmpfloat (table.most, <, 1.01);
			/* what is in it is held: one slid on through the jelly with 5 cm/s */
			if (balls[i].most < 0.05)
				g_assert_cmpfloat (table.aside, <, 0.035);
			clear_table (&table);
		}
}

static void
test_hole (void)
{
	Table                    table, other;
	g_autoptr(LrgStuff)      stuff = lrg_stuff_find ("jelly");
	g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new ();
	const gfloat             half[3] = { 0.07f, 0.05f, 0.07f };
	gdouble                  length, radius, wide;
	gboolean                 through;
	guint                    n, before, whole;

	/* not asked for, and asked for with 0: the same to the bit, and nothing goes in */
	drop_on_jelly (&table, "jelly", 0.028, 0.02, 2700.0, 3.0, -1.0, 0.5);
	drop_on_jelly (&other, "jelly", 0.028, 0.02, 2700.0, 3.0, 0.0, 0.5);
	g_assert_cmpfloat (table.ends, ==, other.ends);
	g_assert_cmpuint (lrg_soft_body_get_n_channels (table.block), ==, 0);
	g_assert_cmpfloat (lrg_soft_body_get_tearing (other.block), ==, 0.0);
	g_assert_true (isinf (lrg_soft_body_get_bearing (table.block, 0.02, 1.0, FALSE)));
	(void) lrg_soft_body_get_triangles (table.block, &whole);
	clear_table (&table);
	clear_table (&other);
	/* it does, and the mesh has a hole */
	drop_on_jelly (&table, "jelly", 0.028, 0.02, 7800.0, 6.0, 1.0, 0.1);
	g_assert_cmpfloat (lrg_soft_body_get_bearing (table.block, 0.02, 1.0, TRUE), >, lrg_soft_body_get_bearing (table.block, 0.02, 0.0, TRUE));
	g_assert_cmpuint (lrg_soft_body_get_n_channels (table.block), ==, 1);
	g_assert_true (lrg_soft_body_get_channel (table.block, 0, &length, &wide, &through));
	g_assert_false (lrg_soft_body_get_channel (table.block, 1, NULL, NULL, NULL));
	g_assert_cmpfloat (length, >, 0.08);
	(void) lrg_soft_body_get_triangles (table.block, &before);
	g_assert_cmpuint (before, >, whole);
	/* it closes in part */
	soft_run (table.world, table.physics, 1.0);
	g_assert_true (lrg_soft_body_get_channel (table.block, 0, NULL, &radius, NULL));
	g_test_message ("a channel of %.0f mm, %.1f mm wide at first and %.1f a second later; %u corners of triangles for %u", 1e3 * length, 2e3 * wide, 2e3 * radius, before, whole);
	g_assert_cmpfloat (radius, <, 0.5 * 0.02);
	g_assert_cmpfloat (radius, >, 0.1 * 0.02);
	/* saved, and read into another */
	lrg_soft_thing_save_state (LRG_SOFT_THING (table.block), buffer);
	lrg_state_buffer_rewind (buffer);
	{
		g_autoptr(LrgSoftBody) copy = lrg_soft_body_new_box (stuff, half, 0.028);
		gdouble                there;

		g_assert_true (lrg_soft_thing_load_state (LRG_SOFT_THING (copy), buffer, NULL));
		g_assert_cmpuint (lrg_soft_body_get_n_channels (copy), ==, 1);
		g_assert_true (lrg_soft_body_get_channel (copy, 0, &there, NULL, NULL));
		(void) lrg_soft_body_get_triangles (table.block, &before);
		(void) lrg_soft_body_get_triangles (copy, &n);
		g_assert_cmpuint (n, ==, before);
		g_assert_cmpfloat (there, >, 0.08);
	}
	lrg_soft_body_close_channels (table.block);
	g_assert_cmpuint (lrg_soft_body_get_n_channels (table.block), ==, 0);
	(void) lrg_soft_body_get_triangles (table.block, &n);
	g_assert_cmpuint (n, ==, whole);
	clear_table (&table);
}

/* It jumps up from gelatine and comes down beside the hole that it began: that is no way through
 * whole gel, into which it sank. */
static void
test_beside (void)
{
	const gfloat aside[3] = { 0.8f, 0.6f, 0.0f }, still[3] = { 0.0f, 0.0f, 0.0f };
	Table        table;
	gfloat       at[3];
	guint        i;

	drop_on_jelly (&table, "gelatine", 0.02, 0.02, 7800.0, 3.0, 1.0, 0.1);
	g_assert_cmpuint (lrg_soft_body_get_n_channels (table.block), ==, 1);
	for (i = 0; i < 3; i++)
	{
		g_assert_true (lrg_dynamics_world_set_linear_velocity (table.physics, table.ball, aside, NULL));
		soft_run (table.world, table.physics, FRAME);
	}
	g_assert_true (lrg_dynamics_world_set_linear_velocity (table.physics, table.ball, still, NULL));
	for (i = 0; i < 20; i++)
		soft_run (table.world, table.physics, FRAME);
	lrg_dynamics_world_get_position (table.physics, table.ball, at, NULL);
	g_test_message ("it lies at %.0f mm, %.0f above the table", 1e3 * at[0], 1e3 * (at[1] - 0.02));
	g_assert_cmpfloat (at[1] - 0.02, >, 0.07);
	clear_table (&table);
}

/* A ball flies through a slab that stands on its foot: it comes out, and there is a hole on both sides. */
static void
test_through (void)
{
	g_autoptr(LrgStuff)         stuff = lrg_stuff_find ("jelly");
	g_autoptr(LrgSoftWorld)     world = soft_world (9.81, 4);
	g_autoptr(LrgDynamicsWorld) physics = soft_bodies (world, 9.81);
	g_autoptr(LrgPhysicsShape)  shape = lrg_physics_shape_new_sphere (0.015f);
	const gfloat                half[3] = { 0.025f, 0.07f, 0.07f }, low[3] = { -1.0f, -0.001f, -1.0f }, high[3] = { 1.0f, 0.001f, 1.0f };
	const gfloat                at[3] = { -0.2f, 0.08f, 0.0f }, fast[3] = { 12.0f, 0.0f, 0.0f };
	g_autoptr(LrgSoftBody)      slab = lrg_soft_body_new_box (stuff, half, 0.02);
	gboolean                    through = FALSE;
	gdouble                     length = 0.0;
	gfloat                      m[16], v[3];
	guint                       id;

	soft_matrix (0.0, 0.07, 0.0, m);
	lrg_soft_body_place (slab, m);
	lrg_soft_body_set_tearing (slab, 1.0);
	g_assert_true (lrg_soft_body_hold (slab, low, high, 0));
	lrg_soft_world_add (world, LRG_SOFT_THING (slab));
	g_assert_true (lrg_dynamics_world_add_body (physics, shape, LRG_DYNAMICS_BODY_DYNAMIC, 0.11f, at, NULL, &id, NULL));
	g_assert_true (lrg_dynamics_world_set_linear_velocity (physics, id, fast, NULL));
	soft_run (world, physics, 0.2);
	lrg_dynamics_world_get_linear_velocity (physics, id, v, NULL);
	g_assert_true (lrg_soft_body_get_channel (slab, 0, &length, NULL, &through));
	g_test_message ("in with 12 m/s, out with %.1f; a channel of %.0f mm%s", v[0], 1e3 * length, through ? ", through" : "");
	g_assert_true (through);
	g_assert_cmpfloat (v[0], >, 2.0);
	g_assert_cmpfloat (v[0], <, 11.9);
}

/* A ball that stuck in the jelly is held by it all round: given a turn it stops at once, and both
 * come to rest and sleep.  Without friction in there it went on turning for minutes. */
static void
test_stands (void)
{
	const gfloat turn[3] = { 6.0f, 0.0f, 2.0f };
	Table        table = { NULL };
	gfloat       w[3], at[3];
	guint        i;

	drop_on_jelly (&table, "jelly", 0.02, 0.02, 2700.0, 3.0, 1.0, 3.0);
	lrg_dynamics_world_get_position (table.physics, table.ball, at, NULL);
	g_assert_cmpfloat (at[1], >, 0.025);
	g_assert_true (lrg_dynamics_world_set_angular_velocity (table.physics, table.ball, turn, NULL));
	for (i = 0; i < 30; i++)
		soft_run (table.world, table.physics, FRAME);
	lrg_dynamics_world_get_angular_velocity (table.physics, table.ball, w, NULL);
	g_test_message ("half a second after a turn of %.1f rad/s it has %.3f", hypot (turn[0], turn[2]), sqrt (w[0] * w[0] + w[1] * w[1] + w[2] * w[2]));
	g_assert_cmpfloat (sqrt (w[0] * w[0] + w[1] * w[1] + w[2] * w[2]), <, 1.5);
	for (i = 0; i < 1200 && !lrg_soft_thing_is_asleep (LRG_SOFT_THING (table.block)); i++)
		soft_run (table.world, table.physics, FRAME);
	g_test_message ("asleep %.1f s later", i * FRAME);
	g_assert_cmpuint (i, <, 1200);
	clear_table (&table);
}

/* What stuck in it still sticks in it after a save was read, and is not pushed out as from whole
 * gel: the two go on alike. */
static void
test_stuck_saved (void)
{
	gfloat ends[2][3], before[3];
	guint  loads, i;

	for (loads = 0; loads < 2; loads++)
	{
		Table table = { NULL };

		drop_on_jelly (&table, "jelly", 0.02, 0.02, 2700.0, 3.0, 1.0, 1.5);
		lrg_dynamics_world_get_position (table.physics, table.ball, before, NULL);
		g_assert_cmpfloat (before[1], >, 0.025);
		if (loads == 1)
		{
			g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new ();

			lrg_soft_thing_save_state (LRG_SOFT_THING (table.block), buffer);
			lrg_state_buffer_rewind (buffer);
			g_assert_true (lrg_soft_thing_load_state (LRG_SOFT_THING (table.block), buffer, NULL));
		}
		for (i = 0; i < 60; i++)
			soft_run (table.world, table.physics, FRAME);
		lrg_dynamics_world_get_position (table.physics, table.ball, ends[loads], NULL);
		g_assert_cmpuint (lrg_soft_body_get_n_channels (table.block), ==, 1);
		clear_table (&table);
	}
	g_test_message ("it lay at %.1f mm, and lies at %.1f, or at %.1f after a save", 1e3 * before[1], 1e3 * ends[0][1], 1e3 * ends[1][1]);
	g_assert_cmpfloat_with_epsilon (ends[1][1], ends[0][1], 0.001);
}

int
main (int    argc,
      char **argv)
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/soft-tear/threshold", test_threshold);
	g_test_add_func ("/soft-tear/depth", test_depth);
	g_test_add_func ("/soft-tear/table", test_table);
	g_test_add_func ("/soft-tear/hole", test_hole);
	g_test_add_func ("/soft-tear/beside", test_beside);
	g_test_add_func ("/soft-tear/through", test_through);
	g_test_add_func ("/soft-tear/stands", test_stands);
	g_test_add_func ("/soft-tear/stuck-saved", test_stuck_saved);
	return g_test_run ();
}
