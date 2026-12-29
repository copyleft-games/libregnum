/* test-soft-heat.c
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What is lost becomes warmth: that nothing moves otherwise for it, that the joules are all there, that
 * things get as warm as they do in life, and that nobody catches fire.
 */

#include "lrg-soft-test.h"
#include "../src/soft/lrg-soft-private.h"

#define G    9.81
#define ROOM 293.15

static gdouble
energy_of (LrgSoftThing *thing,
           gdouble       gravity)
{
	gdouble        moving, strained, high = 0.0;
	const gdouble *x = LRG_IS_SOFT_BODY (thing) ? LRG_SOFT_BODY (thing)->x : LRG_SOFT_RODS (thing)->x, *m = LRG_IS_SOFT_BODY (thing) ? LRG_SOFT_BODY (thing)->mass : LRG_SOFT_RODS (thing)->mass;
	const guint    n = LRG_IS_SOFT_BODY (thing) ? LRG_SOFT_BODY (thing)->n : LRG_SOFT_RODS (thing)->n;
	guint          i;

	lrg_soft_thing_get_energy (thing, &moving, &strained);
	for (i = 0; i < n; i++)
		high += m[i] * gravity * x[3 * i + 1];
	return moving + strained + high;
}

static gdouble
warmest_of (LrgSoftThing *thing,
            gfloat       *out_place)
{
	gfloat most;

	(void) lrg_soft_thing_get_temperature (thing, &most, out_place);
	return most - ROOM;
}

static void
check_books (LrgSoftThing  *thing,
             LrgSoftWarmth *out)
{
	const gdouble all = (lrg_soft_thing_get_warmth (thing, out), out->damped + out->bent + out->rubbed + out->torn);

	g_assert_cmpfloat (out->damped, >=, 0.0);
	g_assert_cmpfloat (out->bent, >=, 0.0);
	/* by what went to and fro: a warm thing gives much to the air and has lost nothing */
	g_assert_cmpfloat_with_epsilon (out->held + out->gone, all, 1e-9 * MAX (all + fabs (out->gone), 1e-9));
}

/* a bar that falls against a floor and swings, counted or not: the same to the bit */
static gchar *
sum_fall (gdouble warms)
{
	g_autoptr(LrgStuff)        stuff = soft_stuff (1000.0, 1e6, 0.35, 0.2), jelly = soft_stuff (1000.0, 3e4, 0.45, 0.2);
	g_autoptr(LrgSoftWorld)    world = soft_world (G, 4);
	g_autoptr(LrgPhysicsShape) box = lrg_physics_shape_new_box (2.0f, 0.5f, 2.0f);
	LrgSoftRods               *rods = lrg_soft_rods_new (stuff);
	const gfloat               half[3] = { 0.1f, 0.1f, 0.1f };
	LrgSoftBody               *block = lrg_soft_body_new_box (jelly, half, 0.05);
	GChecksum                 *sum = g_checksum_new (G_CHECKSUM_SHA256);
	gfloat                     m[16];
	gchar                     *text;
	guint                      i, n;

	(void) soft_bar (rods, 0.5, 0.005, 17);
	g_assert_true (lrg_soft_rods_hold (rods, 0, LRG_SOFT_END_START, LRG_SOFT_HOLD_PINNED, 0));
	soft_matrix (0.0, -0.9, 0.0, m);
	(void) lrg_soft_world_add_collider (world, box, m);
	soft_matrix (0.6, 0.1, 0.0, m);
	lrg_soft_body_place (block, m);
	lrg_soft_world_add (world, LRG_SOFT_THING (rods));
	lrg_soft_world_add (world, LRG_SOFT_THING (block));
	lrg_soft_thing_set_warms (LRG_SOFT_THING (rods), warms);
	lrg_soft_thing_set_warms (LRG_SOFT_THING (block), warms);
	g_assert_cmpfloat (lrg_soft_thing_get_warms (LRG_SOFT_THING (rods)), ==, warms);
	for (i = 0; i < 180; i++)
	{
		const gfloat *p;

		lrg_soft_world_step (world, FRAME);
		p = lrg_soft_thing_get_points (LRG_SOFT_THING (rods), &n);
		g_checksum_update (sum, (const guchar *) p, n * sizeof *p);
		p = lrg_soft_thing_get_points (LRG_SOFT_THING (block), &n);
		g_checksum_update (sum, (const guchar *) p, n * sizeof *p);
	}
	{
		LrgSoftWarmth books;

		check_books (LRG_SOFT_THING (block), &books);
		if (warms > 0.0)
			g_assert_cmpfloat (books.damped + books.rubbed, >, 0.1);
		else
			g_assert_cmpfloat (books.damped + books.rubbed + books.held, ==, 0.0);
		g_assert_cmpfloat (fabs (warmest_of (LRG_SOFT_THING (block), NULL)), <, 0.5);
	}
	text = g_strdup (g_checksum_get_string (sum));
	g_checksum_free (sum);
	g_object_unref (rods);
	g_object_unref (block);
	return text;
}

static void
test_off (void)
{
	g_autofree gchar *off = sum_fall (0.0), *on = sum_fall (1.0);

	g_assert_cmpstr (off, ==, on);
}

/* A bar that falls and comes to rest: what it lost is warmth, up to what the steps took by themselves, and
 * that gets less with their length. */
static void
test_explained (void)
{
	gdouble missing[3];
	guint   n;

	for (n = 0; n < 3; n++)
	{
		g_autoptr(LrgStuff)     stuff = soft_stuff (1000.0, 1e6, 0.35, 0.05);
		g_autoptr(LrgSoftWorld) world = soft_world (G, 4u << n);
		g_autoptr(LrgSoftRods)  rods = lrg_soft_rods_new (stuff);
		LrgSoftWarmth           books;
		gdouble                 lost;
		guint                   i;

		(void) soft_bar (rods, 0.5, 0.005, 17);
		g_assert_true (lrg_soft_rods_hold (rods, 0, LRG_SOFT_END_START, LRG_SOFT_HOLD_CLAMPED, 0));
		lrg_soft_world_add (world, LRG_SOFT_THING (rods));
		lrg_soft_thing_set_warms (LRG_SOFT_THING (rods), 1.0);
		lost = energy_of (LRG_SOFT_THING (rods), G);
		for (i = 0; i < 400; i++)
			lrg_soft_world_step (world, FRAME);
		lost -= energy_of (LRG_SOFT_THING (rods), G);
		check_books (LRG_SOFT_THING (rods), &books);
		missing[n] = (lost - books.damped) / lost;
		g_test_message ("%u substeps: %.4f J lost, %.4f of it by its material, %.2f %% by the steps", 4u << n, lost, books.damped, 100.0 * missing[n]);
		g_assert_cmpfloat (missing[n], >, -0.005);
	}
	g_assert_cmpfloat (missing[0], <, 0.06);
	g_assert_cmpfloat (missing[2], <, 0.005);
	g_assert_cmpfloat (missing[2], <, missing[0]);
}

/* exchange (): two pieces of a rod, one warm.  They end alike, however long the step, and never past that;
 * and a thing loses to the air by exp (- 10 A t / C). */
static void
test_spreads (void)
{
	guint i;

	for (i = 0; i < 2; i++)
	{
		SoftHeat     *heat = _lrg_soft_heat_new (1.0, ROOM, ROOM);
		gdouble      *holds = g_new (gdouble, 3), *airs = g_new0 (gdouble, 3), *conducts = g_new (gdouble, 3);
		guint        *links = g_new (guint, 6);
		LrgSoftWarmth books;
		guint         k;

		/* the middle one holds next to nothing: it is not to be tossed about */
		holds[0] = 10.0;
		holds[1] = 1e-6;
		holds[2] = 30.0;
		links[0] = 0;
		links[1] = links[2] = 1;
		links[3] = 2;
		/* through the small one next to nothing gets in a step, only what it holds: so the ends touch too */
		links[4] = 0;
		links[5] = 2;
		conducts[0] = conducts[1] = conducts[2] = 5.0;
		if (i == 1)
			airs[0] = airs[1] = airs[2] = 2.0;
		_lrg_soft_heat_lay_out (heat, 3, holds, airs, links, conducts, 3);
		g_assert_cmpuint (_lrg_soft_heat_get_n (heat), ==, 3);
		_lrg_soft_heat_add (heat, 0, SOFT_LOST_DAMPED, 400.0);
		for (k = 0; k < 20000; k++)
		{
			_lrg_soft_heat_advance (heat, i == 0 ? 1000.0 : 0.01);
			g_assert_cmpfloat (_lrg_soft_heat_get_temperature (heat, 1), >=, ROOM - 1e-9);
			g_assert_cmpfloat (_lrg_soft_heat_get_temperature (heat, 1), <=, ROOM + 40.0 + 1e-9);
		}
		_lrg_soft_heat_get_books (heat, &books);
		g_assert_cmpfloat_with_epsilon (books.held + books.gone, 400.0, 1e-9);
		if (i == 0)
		{
			g_assert_cmpfloat_with_epsilon (_lrg_soft_heat_get_temperature (heat, 0), ROOM + 10.0, 1e-3);
			g_assert_cmpfloat_with_epsilon (_lrg_soft_heat_get_temperature (heat, 2), ROOM + 10.0, 1e-3);
		}
		else
			g_assert_cmpfloat (books.gone, >, 390.0);
		_lrg_soft_heat_free (heat);
	}
	{
		/* a ball of rubber that starts 10 K warmer than the room */
		g_autoptr(LrgStuff)     stuff = soft_stuff (1000.0, 1e6, 0.4, 0.05);
		g_autoptr(LrgSoftWorld) world = soft_world (0.0, 4);
		g_autoptr(LrgSoftBody)  ball = NULL;
		LrgSoftWarmth           books;
		gdouble                 mass, begun, now;

		lrg_stuff_set_number (stuff, "heat-capacity", 1000.0);
		lrg_stuff_set_number (stuff, "conductivity", 1000.0);
		ball = lrg_soft_body_new_ball (stuff, 0.05, 0.025);
		lrg_soft_world_add (world, LRG_SOFT_THING (ball));
		lrg_soft_thing_set_warms (LRG_SOFT_THING (ball), 1.0);
		lrg_soft_thing_set_surroundings (LRG_SOFT_THING (ball), ROOM - 10.0);
		mass = lrg_soft_thing_get_mass (LRG_SOFT_THING (ball));
		begun = lrg_soft_thing_get_temperature (LRG_SOFT_THING (ball), NULL, NULL);
		for (i = 0; i < 6000; i++)
			lrg_soft_world_step (world, 0.1);
		now = lrg_soft_thing_get_temperature (LRG_SOFT_THING (ball), NULL, NULL);
		check_books (LRG_SOFT_THING (ball), &books);
		g_test_message ("a warm ball of %.2f kg has %.2f of its 10 K after ten minutes, Newton's law %.2f", mass, now - begun + 10.0, 10.0 * exp (-10.0 * 4.0 * G_PI * 0.0025 * 600.0 / (1000.0 * mass)));
		g_assert_cmpfloat_with_epsilon (now - begun + 10.0, 10.0 * exp (-10.0 * 4.0 * G_PI * 0.0025 * 600.0 / (1000.0 * mass)), 0.4);
	}
}

/* No cube gets hot by being small: a ball is cut into cubes, and some of them have a sliver of it.  Its
 * warmest cube against what the most strained one can have: ten times the mean, chosen before the first run. */
static void
test_slivers (void)
{
	g_autoptr(LrgStuff)     stuff = soft_stuff (1000.0, 1e5, 0.4, 0.3);
	g_autoptr(LrgSoftWorld) world = soft_world (0.0, 8);
	g_autoptr(LrgSoftBody)  ball = lrg_soft_body_new_ball (stuff, 0.1, 0.045);
	gdouble                 mean, most;
	guint                   i;

	lrg_soft_world_add (world, LRG_SOFT_THING (ball));
	lrg_soft_thing_set_warms (LRG_SOFT_THING (ball), 1.0);
	for (i = 0; i < ball->n; i++)
		ball->v[3 * i + 1] = 20.0 * ball->x[3 * i + 1];
	for (i = 0; i < 120; i++)
		lrg_soft_world_step (world, FRAME);
	mean = lrg_soft_thing_get_temperature (LRG_SOFT_THING (ball), NULL, NULL) - ROOM;
	most = warmest_of (LRG_SOFT_THING (ball), NULL);
	g_test_message ("%u cubes: %.2g K in the mean, %.2g K at most", ball->n_cells, mean, most);
	g_assert_cmpfloat (mean, >, 0.0);
	g_assert_cmpfloat (most, <, 10.0 * mean);
}

/* A steel wire of 2 mm, held at one end, is bent to and fro by a lever at the other: 10 cm, ten times by 60
 * degrees to each side, in two seconds.  All of it that is not springing back is work that the wire took:
 * its plastic moment times the angle.  By that it gets warmer by M a / (m c). */
static void
test_wire (void)
{
	g_autoptr(LrgStuff)     steel = soft_stuff (7850.0, 2.05e11, 0.29, 0.001);
	g_autoptr(LrgSoftWorld) world = soft_world (0.0, 8);
	g_autoptr(LrgSoftRods)  rods = NULL;
	const gdouble           r = 0.001, l = 0.1, yields = 3e8, plastic = 4.0 / 3.0 * yields * r * r * r;
	LrgSoftWarmth           books;
	gdouble                 gone = 0.0, before = 0.0, mass, said, rises, elastic;
	guint                   i;
	gfloat                  m[16];

	lrg_stuff_set_number (steel, "yield-strength", yields);
	lrg_stuff_set_number (steel, "tensile-strength", 4.5e8);
	lrg_stuff_set_number (steel, "strain-at-break", 0.9);
	lrg_stuff_set_number (steel, "heat-capacity", 490.0);
	lrg_stuff_set_number (steel, "conductivity", 50.0);
	rods = lrg_soft_rods_new (steel);
	(void) soft_bar (rods, l, r, 9);
	soft_matrix (0.0, 0.0, 0.0, m);
	lrg_soft_rods_jump_frame (rods, 1, m);
	g_assert_true (lrg_soft_rods_hold (rods, 0, LRG_SOFT_END_START, LRG_SOFT_HOLD_CLAMPED, 0));
	g_assert_true (lrg_soft_rods_hold (rods, 0, LRG_SOFT_END_FAR, LRG_SOFT_HOLD_CLAMPED, 1));
	lrg_soft_world_add (world, LRG_SOFT_THING (rods));
	lrg_soft_thing_set_warms (LRG_SOFT_THING (rods), 1.0);
	mass = lrg_soft_thing_get_mass (LRG_SOFT_THING (rods));
	for (i = 1; i <= 1200; i++)
	{
		/* its end goes round on the arc that an even bend has */
		const gdouble turn = G_PI / 3.0 * sin (2.0 * G_PI * 10.0 * i / 1200.0), bow = fabs (turn) > 1e-6 ? l / turn : 0.0;

		soft_matrix (0.0, 0.0, 0.0, m);
		m[0] = m[5] = (gfloat) cos (turn);
		m[1] = (gfloat) sin (turn);
		m[4] = -m[1];
		/* the frame holds the end where it was in it at first: l along x */
		m[12] = (gfloat) ((bow != 0.0 ? bow * sin (turn) : l) - l * cos (turn));
		m[13] = (gfloat) ((bow != 0.0 ? bow * (1.0 - cos (turn)) : 0.0) - l * sin (turn));
		lrg_soft_rods_set_frame (rods, 1, m);
		lrg_soft_world_step (world, FRAME);
		gone += fabs (turn - before);
		before = turn;
	}
	/* at each turn it first springs back and as far again: 2 M l / E I */
	elastic = 2.0 * plastic * l / (2.05e11 * 0.25 * G_PI * r * r * r * r);
	check_books (LRG_SOFT_THING (rods), &books);
	said = plastic * (gone - 20.0 * elastic);
	rises = books.bent / (mass * 490.0);
	g_test_message ("a wire of 2 mm bent to and fro ten times: %.2f J, by its plastic moment %.2f J; %.1f K without the air, %.1f K after 20 s in it; of real metal 0.81 to 0.94 of that is warmth (Taylor and Quinney's share, 304 steel), the rest stays in it", books.bent, said, rises,
	                warmest_of (LRG_SOFT_THING (rods), NULL));
	g_assert_cmpfloat_with_epsilon (books.bent, said, 0.15 * said);
	g_assert_cmpfloat (books.gone, >, 0.0);
	g_assert_cmpfloat (warmest_of (LRG_SOFT_THING (rods), NULL), >, 1.0);
}

/* A squash ball, 24 g and 40 mm, taken as solid rubber as hard as its bounce asks for, meets a wall with 10
 * m/s.  It leaves with 0.33 of that at 25 degrees (Hirschkorn 2023), so that v^2 (1 - e^2) / 2 c = 0.024 K are left
 * in it by each blow.  What is asked here: that a ball warms by what it lost, whatever it is that it loses. */
static void
test_ball (void)
{
	g_autoptr(LrgStuff)        rubber = soft_stuff (716.0, 1.5e6, 0.45, 1.0);
	g_autoptr(LrgSoftWorld)    world = soft_world (0.0, 16);
	g_autoptr(LrgSoftBody)     ball = NULL;
	g_autoptr(LrgPhysicsShape) box = lrg_physics_shape_new_box (1.0f, 0.5f, 1.0f);
	const gfloat               fast[3] = { 0.0f, -10.0f, 0.0f };
	LrgSoftWarmth              books;
	gfloat                     m[16];
	gdouble                    mass, before, after, warmer, all;
	guint                      i;

	lrg_stuff_set_number (rubber, "heat-capacity", 1880.0);
	ball = lrg_soft_body_new_ball (rubber, 0.02, 0.01);
	soft_matrix (0.0, -0.5, 0.0, m);
	(void) lrg_soft_world_add_collider (world, box, m);
	soft_matrix (0.0, 0.1, 0.0, m);
	lrg_soft_body_place (ball, m);
	lrg_soft_body_set_velocity (ball, fast, NULL);
	lrg_soft_world_add (world, LRG_SOFT_THING (ball));
	lrg_soft_thing_set_warms (LRG_SOFT_THING (ball), 1.0);
	mass = lrg_soft_thing_get_mass (LRG_SOFT_THING (ball));
	before = energy_of (LRG_SOFT_THING (ball), 0.0);
	for (i = 0; i < 30; i++)
		lrg_soft_world_step (world, FRAME);
	after = energy_of (LRG_SOFT_THING (ball), 0.0);
	check_books (LRG_SOFT_THING (ball), &books);
	all = books.damped + books.rubbed + books.handed;
	warmer = books.held / (mass * 1880.0);
	g_test_message ("a ball of %.0f g at 10 m/s leaves with %.2f of its speed: %.3f of %.3f J are warmth, %.4f K; by its bounce %.4f K", 1000.0 * mass, sqrt (after / before), all, before - after, warmer, (before - after) / (mass * 1880.0));
	/* never more than was lost, and most of it */
	g_assert_cmpfloat (all, <, 1.02 * (before - after));
	g_assert_cmpfloat (all, >, 0.5 * (before - after));
	g_assert_cmpfloat_with_epsilon (warmer, (before - after) / (mass * 1880.0), 0.5 * (before - after) / (mass * 1880.0));
}

/* A block of rubber, 0.55 kg, under a hammer of 2 kg that falls on it from 30 cm, twenty times.  Each blow brings
 * 5.9 J; all of it in the block would warm it by 0.1 K. */
static void
test_hammer (void)
{
	g_autoptr(LrgStuff)         rubber = soft_stuff (1100.0, 3e6, 0.47, 0.3);
	g_autoptr(LrgSoftWorld)     world = soft_world (G, 4);
	g_autoptr(LrgDynamicsWorld) physics = soft_bodies (world, G);
	g_autoptr(LrgSoftBody)      block = NULL;
	const gfloat                half[3] = { 0.05f, 0.025f, 0.05f }, still[3] = { 0.0f, 0.0f, 0.0f }, above[3] = { 0.0f, 0.38f, 0.0f }, upright[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
	LrgSoftWarmth               books;
	gfloat                      m[16], at[3];
	gdouble                     brought = 0.0, mass, mean;
	guint                       hammer, i, blow;

	lrg_stuff_set_number (rubber, "heat-capacity", 1880.0);
	lrg_stuff_set_number (rubber, "conductivity", 0.17);
	block = lrg_soft_body_new_box (rubber, half, 0.025);
	soft_matrix (0.0, 0.025, 0.0, m);
	lrg_soft_body_place (block, m);
	(void) soft_box (physics, 0.0, 2.0, 0.5, 2.0, 0.0, -0.5, 0.0);
	hammer = soft_box (physics, 2.0, 0.03, 0.03, 0.03, 0.0, 0.38, 0.0);
	lrg_soft_world_add (world, LRG_SOFT_THING (block));
	lrg_soft_thing_set_warms (LRG_SOFT_THING (block), 1.0);
	mass = lrg_soft_thing_get_mass (LRG_SOFT_THING (block));
	for (blow = 0; blow < 20; blow++)
	{
		gdouble lowest = 1.0;

		g_assert_true (lrg_dynamics_world_set_pose (physics, hammer, above, upright, NULL));
		g_assert_true (lrg_dynamics_world_set_linear_velocity (physics, hammer, still, NULL));
		g_assert_true (lrg_dynamics_world_set_angular_velocity (physics, hammer, still, NULL));
		for (i = 0; i < 45; i++)
		{
			lrg_dynamics_world_step (physics, (gfloat) FRAME, NULL, NULL);
			soft_place (physics, hammer, at);
			lowest = MIN (lowest, at[1]);
		}
		brought += 2.0 * G * (0.38 - at[1]);
	}
	check_books (LRG_SOFT_THING (block), &books);
	mean = books.held / (mass * 1880.0);
	g_test_message ("twenty blows brought %.0f J: %.0f J are warmth, the block is %.3f K warmer, %.3f K at its warmest place; all of it would be %.3f K", brought, books.damped + books.rubbed + books.handed, mean,
	                warmest_of (LRG_SOFT_THING (block), NULL), brought / (mass * 1880.0));
	g_assert_cmpfloat (books.damped, >, 0.2 * brought);
	g_assert_cmpfloat (books.damped + books.rubbed + books.handed, <, 1.02 * brought);
	g_assert_cmpfloat (warmest_of (LRG_SOFT_THING (block), NULL), <, 10.0 * brought / (mass * 1880.0));
}

/* Rubbing hands: twenty strokes of 7.5 cm against 40 N of friction warm 0.1 kg of tissue by 0.17 K (a problem of
 * OpenStax College Physics, read as it is quoted); measured on palms after 10 s of rubbing: 0.4 K (hospital
 * staff, Int. J. Surgery 2015, of which only a summary could be read).  Here one hand is a block that is
 * pressed on the other and drawn to and fro; what friction took has to be its force times the way. */
static void
test_hands (void)
{
	g_autoptr(LrgDynamicsWorld) world = lrg_dynamics_world_new ();
	const gfloat                down[3] = { 0.0f, -10.0f, 0.0f };
	const guint                 under = soft_box (world, 0.0, 1.0, 0.1, 1.0, 0.0, -0.1, 0.0), hand = soft_box (world, 8.0, 0.05, 0.02, 0.05, 0.0, 0.02, 0.0);
	gdouble                     rubbed[2], struck, way = 0.0;
	guint                       i;

	lrg_dynamics_world_set_gravity (world, down, NULL);
	g_assert_true (lrg_dynamics_world_set_body_material (world, under, 0.5f, 0.0f, NULL));
	g_assert_true (lrg_dynamics_world_set_body_material (world, hand, 0.5f, 0.0f, NULL));
	g_assert_true (lrg_dynamics_world_set_damping (world, hand, 0.0f, 0.0f, NULL));
	g_assert_false (lrg_dynamics_world_get_counts_losses (world));
	lrg_dynamics_world_set_counts_losses (world, TRUE);
	g_assert_true (lrg_dynamics_world_get_counts_losses (world));
	for (i = 0; i < 1200; i++)
	{
		/* 80 N press, 40 N rub, and 40 N keep it going; 20 strokes of 7.5 cm at 15 cm/s */
		const gdouble way_now = (i / 30u) % 2u == 0 ? 1.0 : -1.0;
		const gfloat  v[3] = { (gfloat) (0.15 * way_now), 0.0f, 0.0f }, pull[3] = { (gfloat) (40.0 * way_now), 0.0f, 0.0f };
		gfloat        a[3], b[3];

		if (i % 30u == 0)
			lrg_dynamics_world_set_linear_velocity (world, hand, v, NULL);
		if (i == 600)
			break;
		lrg_dynamics_world_apply_force (world, hand, pull, NULL);
		soft_place (world, hand, a);
		lrg_dynamics_world_step (world, (gfloat) FRAME, NULL, NULL);
		soft_place (world, hand, b);
		way += fabs (b[0] - a[0]);
	}
	g_assert_true (lrg_dynamics_world_get_body_losses (world, under, &rubbed[0], &struck));
	g_assert_true (lrg_dynamics_world_get_body_losses (world, hand, &rubbed[1], &struck));
	g_test_message ("%.2f m against 40 N: %.1f J of %.1f, that warm 0.1 kg of tissue by %.3f K (the book has 0.171)", way, rubbed[0] + rubbed[1], 40.0 * way, (rubbed[0] + rubbed[1]) / (0.1 * 3500.0));
	g_assert_cmpfloat_with_epsilon (way, 1.5, 0.02);
	g_assert_cmpfloat_with_epsilon (rubbed[0] + rubbed[1], 40.0 * way, 0.02 * 40.0 * way);
	g_assert_cmpfloat_with_epsilon ((rubbed[0] + rubbed[1]) / 350.0, 0.171, 0.01);
	/* nobody said what they are made of: by halves */
	g_assert_cmpfloat_with_epsilon (rubbed[0], rubbed[1], 1e-6);
	g_assert_cmpfloat (fabs (struck), <, 0.05);
	g_assert_cmpfloat (fabs (lrg_dynamics_world_get_joint_losses (world)), <, 0.01);
}

/* A block that somebody adds just before a substep, already on its way, came with that speed: what it
 * loses is no more than what one loses that was there all along. */
static void
add_late (LrgDynamicsWorld *world,
          gfloat            dt,
          guint            *late)
{
	const gfloat fast[3] = { 2.0f, 0.0f, 0.0f };

	if (*late != 0)
		return;
	*late = soft_box (world, 1.0, 0.05, 0.05, 0.05, 0.0, 0.05, 0.0);
	g_assert_true (lrg_dynamics_world_set_linear_velocity (world, *late, fast, NULL));
}

static void
test_late (void)
{
	gdouble lost[2];
	guint   run, i;

	for (run = 0; run < 2; run++)
	{
		g_autoptr(LrgDynamicsWorld) world = lrg_dynamics_world_new ();
		const gfloat                down[3] = { 0.0f, (gfloat) -G, 0.0f };
		guint                       block = 0;
		gdouble                     rubbed, struck;

		lrg_dynamics_world_set_gravity (world, down, NULL);
		(void) soft_box (world, 0.0, 9.0, 0.1, 9.0, 0.0, -0.1, 0.0);
		lrg_dynamics_world_set_counts_losses (world, TRUE);
		if (run == 0)
			add_late (world, 0.0f, &block);
		else
			g_signal_connect (world, "pre-substep", G_CALLBACK (add_late), &block);
		for (i = 0; i < 4; i++)
			lrg_dynamics_world_step (world, (gfloat) FRAME, NULL, NULL);
		g_assert_true (lrg_dynamics_world_get_body_losses (world, block, &rubbed, &struck));
		lost[run] = rubbed + struck;
	}
	g_test_message ("%.5f J, and %.5f J of one that came late", lost[0], lost[1]);
	g_assert_cmpfloat (lost[0], >, 0.0);
	g_assert_cmpfloat_with_epsilon (lost[1], lost[0], 1e-6);
}

/* steel on wood: warmth goes where it is taken up faster, 14000 to 400.  And what lies still gets none,
 * though its weight is taken from it in each step. */
static void
test_shares (void)
{
	g_autoptr(LrgDynamicsWorld) world = lrg_dynamics_world_new ();
	const gfloat                down[3] = { 0.0f, (gfloat) -G, 0.0f }, fast[3] = { 3.0f, 0.0f, 0.0f };
	const guint                 wood = soft_box (world, 0.0, 9.0, 0.1, 9.0, 0.0, -0.1, 0.0), steel = soft_box (world, 5.0, 0.05, 0.05, 0.05, 0.0, 0.05, 0.0);
	gdouble                     rubbed[2], struck, before;
	guint                       i;

	lrg_dynamics_world_set_gravity (world, down, NULL);
	g_assert_true (lrg_dynamics_world_set_damping (world, steel, 0.0f, 0.0f, NULL));
	g_assert_true (lrg_dynamics_world_set_sleep (world, 0.0f, 100000, NULL));
	g_assert_true (lrg_dynamics_world_set_body_effusivity (world, wood, 400.0));
	g_assert_true (lrg_dynamics_world_set_body_effusivity (world, steel, 14000.0));
	g_assert_false (lrg_dynamics_world_set_body_effusivity (world, 12345, 1.0));
	lrg_dynamics_world_set_counts_losses (world, TRUE);
	lrg_dynamics_world_set_linear_velocity (world, steel, fast, NULL);
	for (i = 0; i < 300; i++)
		lrg_dynamics_world_step (world, (gfloat) FRAME, NULL, NULL);
	g_assert_true (lrg_dynamics_world_get_body_losses (world, wood, &rubbed[0], &struck));
	g_assert_true (lrg_dynamics_world_get_body_losses (world, steel, &rubbed[1], &struck));
	g_test_message ("a steel block of 5 kg slides to rest from 3 m/s: %.2f J of 22.5, %.1f %% of it in the steel", rubbed[0] + rubbed[1], 100.0 * rubbed[1] / (rubbed[0] + rubbed[1]));
	g_assert_cmpfloat_with_epsilon (rubbed[0] + rubbed[1], 22.5, 0.5);
	g_assert_cmpfloat_with_epsilon (rubbed[1] / (rubbed[0] + rubbed[1]), 14000.0 / 14400.0, 1e-3);
	before = rubbed[0] + rubbed[1] + struck;
	for (i = 0; i < 3600; i++)
		lrg_dynamics_world_step (world, (gfloat) FRAME, NULL, NULL);
	g_assert_true (lrg_dynamics_world_get_body_losses (world, wood, &rubbed[0], NULL));
	g_assert_true (lrg_dynamics_world_get_body_losses (world, steel, &rubbed[1], &struck));
	g_test_message ("in a minute at rest it gets %.2g J", rubbed[0] + rubbed[1] + struck - before);
	g_assert_cmpfloat (fabs (rubbed[0] + rubbed[1] + struck - before), <, 1e-3);
}

/* a coil that is pulled out for good, and one that swings between two weights */
static void
test_spring (void)
{
	g_autoptr(LrgStuff)      steel = lrg_stuff_find ("hard-steel");
	g_autoptr(LrgSoftSpring) coil = lrg_soft_spring_new_coil (steel, 0.002, 0.02, 10.0, 0.05);
	gdouble                  warmer, lost, work = 0.0, before = 0.05, push = 0.0;
	guint                    i;

	lrg_soft_spring_set_warms (coil, 1.0);
	lrg_soft_spring_set_pace (coil, 1.0, 1.0, 0.0, 0.0);
	g_assert_cmpfloat (lrg_soft_spring_get_lost (coil, &warmer), ==, 0.0);
	for (i = 1; i <= 2000; i++)
	{
		/* out by 20 cm and back until it does not pull any more */
		const gdouble l = i <= 1000 ? 0.05 + 0.2 * i / 1000.0 : MAX (0.25 - 0.2 * (i - 1000) / 1000.0, lrg_soft_spring_get_length (coil));
		const gdouble now = lrg_soft_spring_step (coil, l, 1e-4);

		work -= 0.5 * (push + now) * (l - before);
		push = now;
		before = l;
	}
	lost = lrg_soft_spring_get_lost (coil, &warmer);
	g_test_message ("pulled out by 20 cm a coil of %.0f g keeps %.1f cm: %.2f J went into it, %.2f J did not come back as push; %.2f K", 1000.0 * lrg_soft_spring_get_mass (coil), 100.0 * (lrg_soft_spring_get_length (coil) - 0.05), work, lost, warmer);
	g_assert_cmpfloat (lost, >, 0.0);
	g_assert_cmpfloat_with_epsilon (lost, work, 0.03 * work);
	g_assert_cmpfloat (warmer, >, 0.0);
	lrg_soft_spring_set_warms (coil, 0.0);
	(void) lrg_soft_spring_get_lost (coil, &warmer);
	g_assert_cmpfloat (warmer, ==, 0.0);
}

/* The bound was worked out before the first run of this test.  75 kg from half a metre bring 368 J.  Were all of it to
 * stay in the foam that lies under him, a third of 3.3 kg at 1400 J/(kg K), that would be 0.24 K; a place may
 * get twice as much as the mean of those: half a degree.  Cotton takes fire 230 K above the room.  (That the ledger had
 * shown 0.14 K for a like fall was known by then.) */
static void
test_ignite (void)
{
	g_autoptr(LrgSoftWorld)     world = soft_world (G, 4);
	g_autoptr(LrgDynamicsWorld) physics = soft_bodies (world, G);
	g_autoptr(LrgStuff)         steel = lrg_stuff_find ("hard-steel"), cotton = lrg_stuff_find ("cotton"), foam_stuff = lrg_stuff_find ("seat-foam");
	const gfloat                half[3] = { 0.95f, 0.1f, 0.45f };
	g_autoptr(LrgSoftBody)      bed = lrg_soft_body_new_box (cotton, half, 0.1);
	g_autoptr(LrgSoftFilling)   springs = lrg_soft_filling_new_springs (steel, 0.0019, 0.055, 5, 0.15, 428), foam = lrg_soft_filling_new (foam_stuff, 38.8 * 1.9 * 0.9 * 0.05);
	g_autoptr(LrgPhysicsShape)  shape = lrg_physics_shape_new_capsule (0.14f, 0.7f);
	const gfloat                lying[4] = { 0.0f, 0.0f, 0.70710678f, 0.70710678f }, from[3] = { 0.0f, 0.2f + 0.14f + 0.5f, 0.0f };
	LrgSoftWarmth               books;
	gfloat                      m[16], place[3];
	gdouble                     most = 0.0;
	guint                       man, i;

	g_assert_true (lrg_soft_body_add_filling (bed, springs, 0.15));
	g_assert_true (lrg_soft_body_add_filling (bed, foam, 0.05));
	g_assert_true (lrg_soft_body_set_cover (bed, cotton, 4e-4, 0.0));
	(void) soft_box (physics, 0.0, 5.0, 0.5, 5.0, 0.0, -0.5, 0.0);
	soft_matrix (0.0, 0.1001, 0.0, m);
	lrg_soft_body_place (bed, m);
	lrg_soft_world_add (world, LRG_SOFT_THING (bed));
	lrg_soft_thing_set_warms (LRG_SOFT_THING (bed), 1.0);
	g_assert_true (lrg_dynamics_world_add_body (physics, shape, LRG_DYNAMICS_BODY_DYNAMIC, 75.0f, from, lying, &man, NULL));
	for (i = 0; i < 600; i++)
	{
		lrg_dynamics_world_step (physics, (gfloat) FRAME, NULL, NULL);
		most = MAX (most, warmest_of (LRG_SOFT_THING (bed), place));
	}
	check_books (LRG_SOFT_THING (bed), &books);
	g_test_message ("75 kg fall half a metre onto a mattress: %.0f J warm it, of 368 and what his weight does while he sinks in, its warmest place by %.2f K; the man does not ignite", books.damped + books.rubbed, most);
	g_assert_cmpfloat (most, <, 0.5);
	g_assert_cmpfloat (books.damped + books.rubbed, >, 100.0);
	/* he sinks in as well: 368 J and what his weight does on that way */
	g_assert_cmpfloat (books.damped + books.rubbed + books.handed, <, 368.0 + 75.0 * G * 0.2);
}

/* a level: without the setting nothing is warmer for it, with it a crate, a rope and a pillow are */
static void
test_level (void)
{
	guint on;

	g_assert_true (lrg_engine_startup (lrg_engine_get_default (), NULL));
	for (on = 0; on < 2; on++)
	{
		g_autoptr(LrgLevelSerializer) reader = lrg_level_serializer_new ();
		g_autoptr(LrgLevel)           level = NULL;
		g_autoptr(LrgWorld3D)         world = lrg_world3d_new ();
		g_autoptr(GError)             error = NULL;
		g_autofree gchar             *text = g_strdup_printf ("type: level\nname: t\nmaterials: {soft: on, weight: on, heat: %s}\nnodes:\n"
		                                                      "  - name: Floor\n    transform: {location: [0, -0.5, 0]}\n"
		                                                      "    physics: {body: static, shapes: [{kind: box, half_extents: [20, 0.5, 20]}]}\n"
		                                                      "  - name: Crate\n    transform: {location: [3, 0.05, 0]}\n"
		                                                      "    physics: {body: dynamic, mass: 1, shapes: [{kind: box, half_extents: [0.05, 0.05, 0.05]}]}\n"
		                                                      "    components:\n    - {type: weight3d, props: {made-of: oak}}\n"
		                                                      "  - name: Pillow\n    transform: {location: [0, 0.4, 0]}\n    components:\n"
		                                                      "    - {type: mesh-renderer, props: {}}\n    - {type: cushion3d, props: {sounds: false}}\n"
		                                                      "  - name: Cloth\n    transform: {location: [-3, 0.5, 0], rotation: [0.7071068, 0, 0, 0.7071068]}\n    components:\n"
		                                                      "    - {type: cloth3d, props: {}}\n"
		                                                      "  - name: Rope\n    transform: {location: [0, 0.01, 2]}\n    components:\n    - {type: mesh-renderer, props: {}}\n"
		                                                      "    - {type: rope3d, props: {from-x: -0.6, to-x: 0.6, length: 1.7, radius: 0.01, segments: 24}}\n", on ? "{from-losses: 1}" : "on");
		LrgDynamicsWorld             *physics;
		LrgEntity3D                  *crate, *rope, *cloth;
		LrgCushionComponent          *pillow;
		LrgComponent                 *weight;
		gdouble                       warm;
		gfloat                        rope_warm = 0.0f, cloth_warm = 0.0f;
		const gfloat                  fast[3] = { 8.0f, 0.0f, 0.0f };
		guint                         i;
		guint                         body;

		level = lrg_level_serializer_load_from_data (reader, text, -1, &error);
		g_assert_no_error (error);
		g_assert_true (lrg_level_instantiate_3d (level, world, NULL, &error));
		physics = lrg_world3d_ensure_physics (world);
		crate = lrg_world3d_find_by_name (world, "Crate");
		rope = lrg_world3d_find_by_name (world, "Rope");
		cloth = lrg_world3d_find_by_name (world, "Cloth");
		pillow = LRG_CUSHION_COMPONENT (lrg_entity3d_get_component (lrg_world3d_find_by_name (world, "Pillow"), LRG_TYPE_CUSHION_COMPONENT));
		weight = lrg_entity3d_get_component (crate, LRG_TYPE_WEIGHT_COMPONENT);
		for (i = 0; i < 5; i++)
			lrg_world3d_step (world, (gfloat) FRAME);
		g_assert_cmpint (lrg_dynamics_world_get_counts_losses (physics), ==, on == 1);
		{
			g_autoptr(GArray) ids = lrg_dynamics_world_get_body_ids (physics);

			for (i = 0, body = 0; i < ids->len; i++)
				if (lrg_world3d_find_body_entity (world, g_array_index (ids, guint, i)) == crate)
					body = g_array_index (ids, guint, i);
		}
		g_assert_true (lrg_dynamics_world_set_linear_velocity (physics, body, fast, NULL));
		for (i = 0; i < 180; i++)
		{
			/* its ends go to and fro, and draw it over the floor */
			g_object_set (lrg_entity3d_get_component (rope, LRG_TYPE_ROPE_COMPONENT), "from-z", 0.3f * sinf (0.1f * i), "to-z", 0.3f * sinf (0.1f * i), NULL);
			lrg_world3d_step (world, (gfloat) FRAME);
		}
		g_object_get (weight, "temperature", &warm, NULL);
		g_object_get (lrg_entity3d_get_component (rope, LRG_TYPE_ROPE_COMPONENT), "temperature", &rope_warm, NULL);
		g_object_get (lrg_entity3d_get_component (cloth, LRG_TYPE_CLOTH_COMPONENT), "temperature", &cloth_warm, NULL);
		g_test_message ("from-losses %u: a crate that slid is %.4f K warmer, a rope %.4f, a cloth that fell %.5f, a pillow that fell %.5f", on, warm - ROOM, rope_warm - ROOM, cloth_warm - ROOM, warmest_of (LRG_SOFT_THING (lrg_cushion_component_get_body (pillow)), NULL));
		g_assert_cmpfloat (lrg_soft_thing_get_warms (LRG_SOFT_THING (lrg_cushion_component_get_body (pillow))), ==, on);
		if (on)
		{
			g_assert_cmpfloat (warm - ROOM, >, 0.002);
			/* v^2 / 2 c is all there is, and half of it is the floor's */
			g_assert_cmpfloat (warm - ROOM, <, 0.6 * 32.0 / 1500.0);
			g_assert_cmpfloat (rope_warm, >, ROOM);
			g_assert_cmpfloat (rope_warm, <, ROOM + 0.1);
			g_assert_cmpfloat (cloth_warm, >=, ROOM - 0.001);
			g_assert_cmpfloat (cloth_warm, <, ROOM + 0.1);
			g_assert_cmpfloat (warmest_of (LRG_SOFT_THING (lrg_cushion_component_get_body (pillow)), NULL), >, 0.0);
		}
		else
		{
			g_assert_cmpfloat (warm, ==, ROOM);
			g_assert_cmpfloat (rope_warm, ==, (gfloat) ROOM);
			g_assert_cmpfloat (cloth_warm, ==, (gfloat) ROOM);
		}
	}
}

/* what is asked by nobody else: the copy of the books, a cloth and a rope by themselves */
static void
test_small (void)
{
	LrgSoftWarmth             books = { 1.0, 2.0, 3.0, 4.0, 5.0, 6.0, 4.0 };
	g_autoptr(LrgSoftWarmth)  copy = lrg_soft_warmth_copy (&books);
	g_autoptr(LrgCloth)       cloth = lrg_cloth_new_grid (6, 6, 0.3f, 0.3f);
	g_autoptr(LrgRope)        rope = lrg_rope_new (8, 1.0f);

	g_assert_cmpmem (copy, sizeof *copy, &books, sizeof books);
	g_assert_cmpfloat (lrg_cloth_get_rubbed (cloth), ==, 0.0);
	g_assert_cmpfloat (lrg_rope_get_rubbed (rope), ==, 0.0);
	lrg_soft_warmth_free (NULL);
}

int
main (int    argc,
      char **argv)
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/soft-heat/off", test_off);
	g_test_add_func ("/soft-heat/explained", test_explained);
	g_test_add_func ("/soft-heat/spreads", test_spreads);
	g_test_add_func ("/soft-heat/slivers", test_slivers);
	g_test_add_func ("/soft-heat/wire", test_wire);
	g_test_add_func ("/soft-heat/ball", test_ball);
	g_test_add_func ("/soft-heat/hammer", test_hammer);
	g_test_add_func ("/soft-heat/hands", test_hands);
	g_test_add_func ("/soft-heat/shares", test_shares);
	g_test_add_func ("/soft-heat/late", test_late);
	g_test_add_func ("/soft-heat/spring", test_spring);
	g_test_add_func ("/soft-heat/man-does-not-ignite", test_ignite);
	g_test_add_func ("/soft-heat/level", test_level);
	g_test_add_func ("/soft-heat/small", test_small);
	return g_test_run ();
}
