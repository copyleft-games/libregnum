/* test-soft-fillings.c
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Feathers, wadding, foam and springs: by themselves, and in a cover.  How far each may be
 * off was written down before the first run; what is further off is a physics_off().
 */

#include "lrg-soft-test.h"

static LrgSoftFilling *
filling_of (const gchar *material,
            gdouble      mass)
{
	g_autoptr(LrgStuff) stuff = lrg_stuff_find (material);

	g_assert_nonnull (stuff);
	return lrg_soft_filling_new (stuff, mass);
}

/* ==== by themselves ==== */

static void
test_down (void)
{
	/* 1.8 g in a tube of 123 x 123 mm, pressed to 1.5 mm */
	g_autoptr(LrgSoftFilling) down = filling_of ("down", 0.0018);
	const gdouble             area = 0.123 * 0.123;
	gdouble                   work = 0.0, back = 0.0, most = 0.0, high;
	const gdouble             start = lrg_soft_filling_get_room (down) / area;
	guint                     i;
	const guint               n = 4000;

	g_assert_cmpint (lrg_soft_filling_get_kind (down), ==, LRG_SOFT_FILLING_FIBRES);
	high = start;
	for (i = 1; i <= n; i++)
	{
		const gdouble next = start * pow (0.0015 / start, (gdouble) i / n);
		const gdouble push = lrg_soft_filling_press (down, next * area, 1e-3);

		work += push * area * (high - next);
		high = next;
		most = push;
	}
	for (i = 1; i <= n; i++)
	{
		const gdouble next = 0.0015 * pow (start / 0.0015, (gdouble) i / n);

		back += lrg_soft_filling_press (down, next * area, 1e-3) * area * (next - high);
		high = next;
	}
	physics_check ("soft", "1.8 g of goose down pressed to 1.5 mm push back with", "Fuller 2015, table 7-2 (its power is fitted to this)", "Pa", 2847, most, 285);
	physics_check ("soft", "the work that takes, by fill power and that number", "Fuller 2015, table 7-2", "mJ", 105.2, 1e3 * work, 15);
	physics_check ("soft", "share of it that is lost", "Fuller 2015, table 7-2 (put in)", "", 0.532, 1.0 - back / work, 0.1);
	/* shaken, it is as at first */
	g_assert_cmpfloat (lrg_soft_filling_get_flat (down), >, 0.1);
	g_assert_cmpfloat (lrg_soft_filling_get_room (down), <, 0.9 * start * area);
	lrg_soft_filling_shake (down, 1.0);
	g_assert_cmpfloat (lrg_soft_filling_get_flat (down), ==, 0.0);
	g_assert_cmpfloat (lrg_soft_filling_get_room (down), >, 0.98 * start * area);
}

static void
test_foams (void)
{
	static const struct
	{
		const gchar *material;
		gdouble      strain, kpa;
		gboolean     off;
	} rows[] = {
		{ "seat-foam", 0.5, 4.99, FALSE },
		{ "seat-foam", 0.7, 10.3, FALSE },
		{ "light-foam", 0.5, 2.09, TRUE },
		{ "light-foam", 0.7, 8.4, TRUE }
	};
	g_autoptr(LrgSoftFilling) memory = filling_of ("memory-foam", 8.6);
	guint                     i;

	for (i = 0; i < G_N_ELEMENTS (rows); i++)
	{
		g_autoptr(LrgSoftFilling) foam = filling_of (rows[i].material, 1.0);
		const gdouble             room = lrg_soft_filling_get_room (foam);
		const gdouble             push = 1e-3 * lrg_soft_filling_get_pressure (foam, (1.0 - rows[i].strain) * room, NULL);
		const gchar              *what = physics_words ("%s pressed by %.0f %%", rows[i].material, 100 * rows[i].strain);
		const gchar              *source = "Li et al. 2023, BioResources 18(4), table 2, three straight lines";

		g_assert_cmpint (lrg_soft_filling_get_kind (foam), ==, LRG_SOFT_FILLING_FOAM);
		if (rows[i].off)
			physics_off ("soft", what, source, "kPa", rows[i].kpa, push, 0.25 * rows[i].kpa, rows[i].kpa);
		else
			physics_check ("soft", what, source, "kPa", rows[i].kpa, push, 0.25 * rows[i].kpa);
	}
	{
		const gdouble room = lrg_soft_filling_get_room (memory);

		physics_check ("soft", "memory foam at 20 C, 65 % by 25 %", "Polymers 18(2) 174: about 2.5", "", 2.5,
		               lrg_soft_filling_get_pressure (memory, 0.35 * room, NULL) / lrg_soft_filling_get_pressure (memory, 0.75 * room, NULL), 0.5);
		lrg_soft_filling_set_state (memory, 253.15, NAN);
		physics_check ("soft", "memory foam at -20 C, pressed by 40 %", "Polymers 18(2) 174 (fitted to it)", "kPa", 145, 1e-3 * lrg_soft_filling_get_pressure (memory, 0.6 * room, NULL), 45);
	}
}

/* ==== in a cover ==== */

/* what presses it at so many metres above the floor: a plate that comes down in @seconds and
 * waits as long */
static gdouble
press_to (LrgSoftWorld *world,
          guint         plate,
          gdouble       from,
          gdouble       to,
          gdouble       seconds)
{
	const guint n = (guint) (seconds / FRAME);
	gfloat      matrix[16], push[3];
	guint       i;

	for (i = 1; i <= n; i++)
	{
		soft_matrix (0, from + (to - from) * i / n, 0, matrix);
		g_assert_true (lrg_soft_world_move_collider (world, plate, matrix));
		lrg_soft_world_step (world, FRAME);
	}
	soft_run (world, NULL, 0.3);
	g_assert_true (lrg_soft_world_get_collider_push (world, plate, push));
	return push[1];
}

static void
add_floor (LrgSoftWorld *world)
{
	g_autoptr(LrgPhysicsShape) floor = lrg_physics_shape_new_box (3.0f, 0.5f, 3.0f);
	gfloat                     matrix[16];

	soft_matrix (0, -0.5, 0, matrix);
	(void) lrg_soft_world_add_collider (world, floor, matrix);
}

/* ISO 2439: a disc of 200 mm pushed into 380 x 380 x 50 mm by 40 % */
static void
test_indentation (void)
{
	static const struct { gdouble density, cld, ild; } rows[] = { { 38, 4500, 205 }, { 26, 4000, 180 } };
	guint i;

	for (i = 0; i < G_N_ELEMENTS (rows); i++)
	{
		g_autoptr(LrgStuff)        foam = lrg_stuff_find ("seat-foam");
		g_autoptr(LrgSoftWorld)    world = soft_world (9.81, 4);
		g_autoptr(LrgPhysicsShape) disc = lrg_physics_shape_new_cylinder (0.1f, 0.1f);
		g_autoptr(LrgSoftFilling)  filling = NULL;
		const gfloat               half[3] = { 0.19f, 0.025f, 0.19f };
		g_autoptr(LrgSoftBody)     block = NULL;
		gfloat                     matrix[16];
		gdouble                    force, plateau;
		guint                      plate;

		/* buckles where the uniaxial test says so */
		lrg_stuff_set_number (foam, "density", rows[i].density);
		lrg_stuff_set_number (foam, "porosity", 1.0 - rows[i].density / 1200.0);
		plateau = rows[i].cld * (1.0 - 0.4 / (1.0 - 1.4 * rows[i].density / 1200.0));
		lrg_stuff_set_number (foam, "yield-strength", plateau);
		lrg_stuff_set_number (foam, "stiffness", 20.0 * plateau);
		lrg_stuff_set_number (foam, "slow-share", 0.0);
		filling = lrg_soft_filling_new (foam, rows[i].density * 0.38 * 0.38 * 0.05);
		block = lrg_soft_body_new_box (foam, half, 0.025);
		g_assert_true (lrg_soft_body_add_filling (block, filling, 0.0));
		g_assert_cmpfloat_with_epsilon (lrg_soft_filling_get_pressure (filling, 0.6 * 0.38 * 0.38 * 0.05, NULL), rows[i].cld, 0.01 * rows[i].cld);
		g_assert_cmpfloat_with_epsilon (lrg_soft_thing_get_mass (LRG_SOFT_THING (block)), rows[i].density * 0.38 * 0.38 * 0.05, 1e-3);
		add_floor (world);
		soft_matrix (0, 0.0251, 0, matrix);
		lrg_soft_body_place (block, matrix);
		lrg_soft_world_add (world, LRG_SOFT_THING (block));
		soft_matrix (0, 0.152, 0, matrix);
		plate = lrg_soft_world_add_collider (world, disc, matrix);
		force = press_to (world, plate, 0.152, 0.13, 1.0);
		physics_check ("soft", physics_words ("foam of %.0f kg/m3 and %.1f kPa: a disc of 200 mm pushed in by 40 %%", rows[i].density, 1e-3 * rows[i].cld),
		               "Hornbach data sheets, ISO 3386 and ISO 2439", "N", rows[i].ild, force, 0.15 * rows[i].ild);
	}
}

/* pillows, and the discs that were pushed into them */
static void
test_pillows (void)
{
	static const struct
	{
		const gchar *material;
		gdouble      mass, x, z, high;     /* m, as it lay there */
		gdouble      disc;
		gdouble      load[2], left[2];     /* N, m */
		gdouble      allowed;              /* m, or a share of it */
		gboolean     off[2];
		const gchar *source;
	} rows[] = {
		{ "polyester-filling", 0.504, 0.508, 0.66, 0.196, 0.051, { 44.5, 0 }, { 0.071, 0 }, 0.015, { FALSE, FALSE }, "US 3 772 137, table 1A" },
		{ "polyester-filling", 0.6, 0.6, 0.6, 0.1958, 0.1009, { 30.0, 100.0 }, { 0.1445, 0.088 }, 0.2, { TRUE, TRUE }, "US 7 682 693, example A" },
		{ "feathers", 0.6, 0.6, 0.6, 0.1744, 0.1009, { 30.0, 100.0 }, { 0.0949, 0.0406 }, 0.2, { TRUE, FALSE }, "US 7 682 693, example B" },
		{ "down", 0.6, 0.6, 0.6, 0.2079, 0.1009, { 30.0, 100.0 }, { 0.1373, 0.064 }, 0.2, { FALSE, FALSE }, "US 7 682 693, example C (what a cover hands on is fitted to it)" }
	};
	guint i, j;

	for (i = 0; i < G_N_ELEMENTS (rows); i++)
	{
		g_autoptr(LrgStuff)        cotton = lrg_stuff_find ("cotton");
		g_autoptr(LrgSoftFilling)  filling = filling_of (rows[i].material, rows[i].mass);
		g_autoptr(LrgSoftWorld)    world = soft_world (9.81, 4);
		g_autoptr(LrgPhysicsShape) disc = lrg_physics_shape_new_cylinder ((gfloat) rows[i].disc, 0.05f);
		/* sewn shut, a bag is narrower than flat by what it is high */
		const gfloat               half[3] = { (gfloat) (0.45 * rows[i].x), (gfloat) (0.5 * rows[i].high), (gfloat) (0.45 * rows[i].z) };
		g_autoptr(LrgSoftBody)     pillow = lrg_soft_body_new_pillow (cotton, half, 0.07);
		gdouble                    at = rows[i].high + 0.051;
		gfloat                     matrix[16];
		guint                      plate;

		g_assert_nonnull (pillow);
		g_assert_true (lrg_soft_body_add_filling (pillow, filling, 0.0));
		g_assert_true (lrg_soft_body_set_cover (pillow, cotton, 2.5e-4, 0.0));
		g_test_message ("%u cubes, %.3f kg, %.1f litres", lrg_soft_body_get_cage (pillow, NULL), lrg_soft_thing_get_mass (LRG_SOFT_THING (pillow)), 1e3 * lrg_soft_body_get_volume (pillow));
		add_floor (world);
		soft_matrix (0, 0.5 * rows[i].high, 0, matrix);
		lrg_soft_body_place (pillow, matrix);
		lrg_soft_world_add (world, LRG_SOFT_THING (pillow));
		soft_matrix (0, at + 0.1, 0, matrix);
		plate = lrg_soft_world_add_collider (world, disc, matrix);
		soft_run (world, NULL, 1.0);
		for (j = 0; j < 2 && rows[i].load[j] > 0.0; j++)
		{
			gfloat  push[3] = { 0.0f, 0.0f, 0.0f };
			gdouble seen = 0.0;
			guint   steps;

			/* Down with 5 cm/s, until it is pushed as hard as that.  A force cell shows no
			 * single frame but what comes over a tenth of a second. */
			for (steps = 0; steps < 400 && seen < rows[i].load[j]; steps++)
			{
				at -= 0.05 * FRAME;
				soft_matrix (0, at, 0, matrix);
				lrg_soft_world_move_collider (world, plate, matrix);
				lrg_soft_world_step (world, FRAME);
				lrg_soft_world_get_collider_push (world, plate, push);
				seen += (push[1] - seen) / 6.0;
			}
			{
				const gdouble high = 1e3 * (at - 0.05), said = 1e3 * rows[i].left[j];
				const gdouble allowed = i == 0 ? 1e3 * rows[i].allowed : rows[i].allowed * said;
				const gchar  *what = physics_words ("pillow of %.0f g of %s: height under a disc of %.0f mm with %.0f N", 1e3 * rows[i].mass, rows[i].material, 2e3 * rows[i].disc, rows[i].load[j]);

				if (rows[i].off[j])
					physics_off ("soft", what, rows[i].source, "mm", said, high, allowed, 0.6 * said);
				else
					physics_check ("soft", what, rows[i].source, "mm", said, high, allowed);
			}
		}
	}
}


int
main (int    argc,
      char **argv)
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/soft-fillings/down", test_down);
	g_test_add_func ("/soft-fillings/foams", test_foams);
	g_test_add_func ("/soft-fillings/indentation", test_indentation);
	g_test_add_func ("/soft-fillings/pillows", test_pillows);
	return g_test_run ();
}
