/* test-soft-cushions.c
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Covers with something in them: mattresses, pillows that rip, air beds and balls.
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

static void
add_floor (LrgSoftWorld *world)
{
	g_autoptr(LrgPhysicsShape) floor = lrg_physics_shape_new_box (3.0f, 0.5f, 3.0f);
	gfloat                     matrix[16];

	soft_matrix (0, -0.5, 0, matrix);
	(void) lrg_soft_world_add_collider (world, floor, matrix);
}

static void
put (LrgSoftBody *body,
     gdouble      y)
{
	gfloat matrix[16];

	soft_matrix (0, y, 0, matrix);
	lrg_soft_body_place (body, matrix);
}

/* 25 cm of springs, felt and foam in a cover */
static LrgSoftBody *
make_mattress (gdouble x,
               gdouble z,
               gdouble cell)
{
	g_autoptr(LrgStuff)       steel = lrg_stuff_find ("hard-steel");
	g_autoptr(LrgStuff)       cotton = lrg_stuff_find ("cotton");
	const gfloat              half[3] = { (gfloat) (0.5 * x), 0.1f, (gfloat) (0.5 * z) };
	LrgSoftBody              *body = lrg_soft_body_new_box (cotton, half, cell);
	/* pocket springs: 250 to a square metre are the least that Which? counts as good, 1.9 mm is
	 * the firmest wire of John Ryan's table; how wide they are and their turns are guesses */
	g_autoptr(LrgSoftFilling) springs = lrg_soft_filling_new_springs (steel, 0.0019, 0.055, 5, 0.15, (guint) (250 * x * z + 0.5));
	g_autoptr(LrgSoftFilling) foam = filling_of ("seat-foam", 38.8 * x * z * 0.05);

	g_assert_nonnull (springs);
	g_assert_true (lrg_soft_body_add_filling (body, springs, 0.15));
	g_assert_true (lrg_soft_body_add_filling (body, foam, 0.05));
	g_assert_true (lrg_soft_body_set_cover (body, cotton, 4e-4, 0.0));
	return body;
}

/* somebody of 75 kg who lies on the back, stiff: head, trunk, legs */
static guint
add_somebody (LrgDynamicsWorld *physics,
              gdouble           y)
{
	static const struct { gfloat r, h, x, z, up; } parts[] = {
		{ 0.10f, 0.0f, 0.0f, -0.78f, 0.0f }, { 0.13f, 0.25f, -0.08f, -0.25f, 0.0f }, { 0.13f, 0.25f, 0.08f, -0.25f, 0.0f },
		{ 0.075f, 0.36f, -0.1f, 0.42f, -0.03f }, { 0.075f, 0.36f, 0.1f, 0.42f, -0.03f }
	};
	g_autoptr(LrgPhysicsShape) all = lrg_physics_shape_new_compound ();
	const gfloat               lying[4] = { 0.70710678f, 0.0f, 0.0f, 0.70710678f };
	const gfloat               at[3] = { 0.0f, (gfloat) y, 0.0f };
	guint                      i, id = 0;

	for (i = 0; i < G_N_ELEMENTS (parts); i++)
	{
		g_autoptr(LrgPhysicsShape) part = lrg_physics_shape_new_capsule (parts[i].r, parts[i].h);
		const gfloat               where[3] = { parts[i].x, parts[i].up, parts[i].z };

		g_assert_cmpint (lrg_physics_shape_compound_add_child (all, part, where, lying), >=, 0);
	}
	g_assert_true (lrg_dynamics_world_add_body (physics, all, LRG_DYNAMICS_BODY_DYNAMIC, 75.0f, at, NULL, &id, NULL));
	return id;
}

/* how far a place is from the skin of that somebody, who lies at @at, m */
static gdouble
find_distance (const gfloat *p,
               const gfloat *at)
{
	static const struct { gdouble r, h, x, z, up; } parts[] = {
		{ 0.10, 0.0, 0.0, -0.78, 0.0 }, { 0.13, 0.25, -0.08, -0.25, 0.0 }, { 0.13, 0.25, 0.08, -0.25, 0.0 }, { 0.075, 0.36, -0.1, 0.42, -0.03 }, { 0.075, 0.36, 0.1, 0.42, -0.03 }
	};
	gdouble nearest = 1.0;
	guint   i;

	for (i = 0; i < G_N_ELEMENTS (parts); i++)
	{
		const gdouble z = p[2] - at[2] - parts[i].z;
		const gdouble off = z - CLAMP (z, -parts[i].h, parts[i].h);

		nearest = MIN (nearest, sqrt (pow (p[0] - at[0] - parts[i].x, 2.0) + pow (p[1] - at[1] - parts[i].up, 2.0) + off * off) - parts[i].r);
	}
	return nearest;
}

static gdouble
measure_contact (LrgSoftBody  *bed,
                 const gfloat *at)
{
	const gfloat  *points = lrg_soft_thing_get_points (LRG_SOFT_THING (bed), NULL);
	const guint32 *t;
	guint          n, i, k;
	gdouble        area = 0.0;

	t = lrg_soft_body_get_triangles (bed, &n);
	for (i = 0; i < n; i += 3)
	{
		const gfloat *a = points + 3 * t[i], *b = points + 3 * t[i + 1], *c = points + 3 * t[i + 2];
		const gdouble u[3] = { b[0] - a[0], b[1] - a[1], b[2] - a[2] }, v[3] = { c[0] - a[0], c[1] - a[1], c[2] - a[2] };
		gfloat        middle[3];

		for (k = 0; k < 3; k++)
			middle[k] = (a[k] + b[k] + c[k]) / 3.0f;
		if (middle[1] > 0.02f && find_distance (middle, at) < 0.012)
			area += 0.5 * sqrt (pow (u[1] * v[2] - u[2] * v[1], 2.0) + pow (u[2] * v[0] - u[0] * v[2], 2.0) + pow (u[0] * v[1] - u[1] * v[0], 2.0));
	}
	return area;
}

/* A seat of two foams between wadding, in a cover, under a disc.  The paper gives 20 cm in all
 * and 25 mm of wadding above and below; that both foams are as thick as each other is a guess,
 * and so is wadding of polyester for that of silk. */
static void
test_seat (void)
{
	static const struct { gdouble strain, said; gboolean off; } rows[] = { { 0.25, 6.66, TRUE }, { 0.40, 9.51, TRUE }, { 0.65, 14.25, TRUE } };
	const gfloat               half[3] = { 0.37f, 0.1f, 0.37f };
	g_autoptr(LrgStuff)        cotton = lrg_stuff_find ("cotton");
	g_autoptr(LrgSoftWorld)    world = soft_world (9.81, 4);
	g_autoptr(LrgPhysicsShape) disc = lrg_physics_shape_new_cylinder (0.175f, 0.1f);
	g_autoptr(LrgSoftBody)     seat = lrg_soft_body_new_box (cotton, half, 0.05);
	g_autoptr(LrgSoftFilling)  below = filling_of ("polyester-filling", 0.25), above = filling_of ("polyester-filling", 0.25);
	g_autoptr(LrgSoftFilling)  firm = filling_of ("seat-foam", 38.8 * 0.74 * 0.74 * 0.075), light = filling_of ("light-foam", 24.9 * 0.74 * 0.74 * 0.075);
	gdouble                    at = 0.301, seen = 0.0;
	gfloat                     matrix[16], push[3];
	guint                      plate, i;

	g_assert_true (lrg_soft_body_add_filling (seat, below, 0.025));
	g_assert_true (lrg_soft_body_add_filling (seat, firm, 0.075));
	g_assert_true (lrg_soft_body_add_filling (seat, light, 0.075));
	g_assert_true (lrg_soft_body_add_filling (seat, above, 0.025));
	g_assert_true (lrg_soft_body_set_cover (seat, cotton, 3e-4, 0.0));
	add_floor (world);
	put (seat, 0.1001);
	lrg_soft_world_add (world, LRG_SOFT_THING (seat));
	soft_matrix (0, at, 0, matrix);
	plate = lrg_soft_world_add_collider (world, disc, matrix);
	for (i = 0; i < G_N_ELEMENTS (rows); i++)
	{
		const gchar *what = physics_words ("seat of two foams, wadding and a cover: a disc of 350 mm pushed in by %.0f %%", 100 * rows[i].strain);

		while (at > 0.3 - 0.2 * rows[i].strain)
		{
			at -= 0.05 * FRAME;
			soft_matrix (0, at, 0, matrix);
			lrg_soft_world_move_collider (world, plate, matrix);
			lrg_soft_world_step (world, FRAME);
			lrg_soft_world_get_collider_push (world, plate, push);
			seen += (push[1] - seen) / 6.0;
		}
		if (rows[i].off)
			physics_off ("soft", what, "Li et al. 2023, BioResources 18(4), table 6", "kPa", rows[i].said, 1e-3 * seen / (G_PI * 0.175 * 0.175), 0.3 * rows[i].said, 0.9 * rows[i].said);
		else
			physics_check ("soft", what, "Li et al. 2023, BioResources 18(4), table 6", "kPa", rows[i].said, 1e-3 * seen / (G_PI * 0.175 * 0.175), 0.3 * rows[i].said);
	}
}

static void
test_mattress (void)
{
	guint kind;

	for (kind = 0; kind < 2; kind++)
	{
		g_autoptr(LrgStuff)         cotton = lrg_stuff_find ("cotton");
		g_autoptr(LrgSoftWorld)     world = soft_world (9.81, 4);
		g_autoptr(LrgDynamicsWorld) physics = soft_bodies (world, 9.81);
		g_autoptr(LrgSoftBody)      bed = NULL;
		const gfloat                half[3] = { 0.45f, 0.1f, 0.95f };
		guint                       body;
		gfloat                      at[3];
		gdouble                     area;

		if (kind == 0)
			bed = make_mattress (0.9, 1.9, 0.1);
		else
		{
			g_autoptr(LrgSoftFilling) foam = filling_of ("seat-foam", 38.8 * 0.9 * 1.9 * 0.2);

			bed = lrg_soft_body_new_box (cotton, half, 0.1);
			g_assert_true (lrg_soft_body_add_filling (bed, foam, 0.0));
			g_assert_true (lrg_soft_body_set_cover (bed, cotton, 4e-4, 0.0));
		}
		g_assert_cmpuint (lrg_soft_body_get_n_springs (bed), >=, kind == 0 ? 400 : 0);
		soft_box (physics, 0, 5, 0.5, 5, 0, -0.5, 0);
		put (bed, 0.1);
		lrg_soft_world_add (world, LRG_SOFT_THING (bed));
		body = add_somebody (physics, 0.36);
		soft_run (world, physics, 3.0);
		soft_place (physics, body, at);
		area = measure_contact (bed, at);
		g_test_message ("%.0f kg of bed; the trunk sank in by %.0f mm; it lies on %.2f m2", lrg_soft_thing_get_mass (LRG_SOFT_THING (bed)), 1e3 * (0.33 - at[1]), area);
		if (kind == 0)
			physics_check ("soft", "75 kg lie on pocket springs and 5 cm of foam: mean pressure", "mats under people on beds of foam, 2.3 to 5.1 kPa (PubMed 32732440 and a study of 38, read in summaries only)", "kPa", 4.0, 1e-3 * 75 * 9.81 / area, 2.0);
		else
			physics_check ("soft", "75 kg lie on 20 cm of foam: mean pressure", "mats under people on beds of foam, 2.3 to 5.1 kPa (PubMed 32732440 and a study of 38, read in summaries only)", "kPa", 4.0, 1e-3 * 75 * 9.81 / area, 2.0);
	}
}

/* ==== balls ==== */

static void
test_ball (void)
{
	/* psi above the air, how much of its speed is left */
	static const gdouble rows[][2] = { { 1, 0.582 }, { 3, 0.718 }, { 8, 0.824 }, { 13, 0.869 } };
	guint                i;

	for (i = 0; i < G_N_ELEMENTS (rows); i++)
	{
		g_autoptr(LrgStuff)     rubber = lrg_stuff_find ("ball-rubber");
		g_autoptr(LrgSoftWorld) world = soft_world (9.81, 4);
		g_autoptr(LrgSoftBody)  ball = lrg_soft_body_new_ball (rubber, 0.1175, 0.0);
		gfloat                  low[3], high[3];
		gdouble                 top = 0.0;
		guint                   s;
		gboolean                down = FALSE;

		g_assert_true (lrg_soft_body_set_gas (ball, 0.0031, 6894.8 * rows[i][0], 0.0));
		g_assert_true (lrg_soft_body_set_skin (ball, 5516, 32200));
		add_floor (world);
		put (ball, 0.1175 + 1.0);
		lrg_soft_world_add (world, LRG_SOFT_THING (ball));
		for (s = 0; s < 120; s++)
		{
			lrg_soft_world_step (world, FRAME);
			lrg_soft_thing_get_bounds (LRG_SOFT_THING (ball), low, high);
			down = down || low[1] < 0.03f;
			if (down && low[1] > 0.03f)
				top = MAX (top, low[1]);
		}
		physics_check ("soft", physics_words ("basketball at %.0f kPa: share of its speed after a bounce", 6.8948 * rows[i][0]), "Allen and Allen 2022 (arXiv 2202.03034), table I; its loss is put in by their two numbers", "", rows[i][1], sqrt (top), 0.08);
	}
}

/* ==== a pillow that rips ==== */

static LrgSoftBody *
make_pillow (LrgSoftFilling *filling,
             gdouble         seam)
{
	g_autoptr(LrgStuff) cotton = lrg_stuff_find ("cotton");
	const gfloat        half[3] = { 0.27f, 0.09f, 0.27f };
	LrgSoftBody        *pillow = lrg_soft_body_new_pillow (cotton, half, 0.07);

	g_assert_true (lrg_soft_body_add_filling (pillow, filling, 0.0));
	g_assert_true (lrg_soft_body_set_cover (pillow, cotton, 2.5e-4, seam));
	return pillow;
}

static void
test_rip (void)
{
	g_autoptr(LrgSoftFilling)  down = filling_of ("down", 0.6);
	g_autoptr(LrgSoftFilling)  found = NULL;
	g_autoptr(LrgSoftFilling)  out = NULL;
	g_autoptr(LrgSoftWorld)    world = soft_world (9.81, 4);
	g_autoptr(LrgSoftBody)     pillow = make_pillow (down, 900.0);
	g_autoptr(LrgPhysicsShape) disc = lrg_physics_shape_new_cylinder (0.1f, 0.05f);
	const gfloat               corner[3] = { 0.25f, 0.09f, 0.0f };
	gfloat                     matrix[16], place[3], way[3];
	gdouble                    pressed;
	const gdouble              before = lrg_soft_thing_get_mass (LRG_SOFT_THING (pillow));
	gdouble                    spilled = 0.0, bears, tight, at_rest;
	guint                      plate, i, index = 9, ripped = 9;

	add_floor (world);
	put (pillow, 0.09);
	lrg_soft_world_add (world, LRG_SOFT_THING (pillow));
	soft_run (world, NULL, 0.5);
	tight = lrg_soft_body_get_tightness (pillow, &bears);
	g_test_message ("its cover is pulled by %.0f of %.0f N/m", tight, bears);
	g_assert_cmpfloat (tight, <, 0.3 * bears);
	g_assert_cmpfloat (bears, ==, 900.0);
	g_assert_cmpfloat (lrg_soft_body_get_hole (pillow, &ripped), ==, 0.0);
	g_assert_cmpuint (ripped, ==, 0);
	g_assert_cmpfloat (lrg_soft_body_take_spilled (pillow, NULL, NULL, NULL), ==, 0.0);
	g_assert_true (lrg_soft_body_rip (pillow, corner, 0.3, TRUE));
	g_assert_cmpfloat (lrg_soft_body_get_hole (pillow, &ripped), ==, 0.3);
	g_assert_cmpuint (ripped, ==, 1);
	(void) lrg_soft_body_get_tightness (pillow, &bears);
	g_assert_cmpfloat (bears, <=, 900.0);
	soft_run (world, NULL, 1.0);
	at_rest = lrg_soft_body_take_spilled (pillow, &index, place, way);
	g_assert_cmpuint (index, ==, 0);
	g_assert_cmpfloat (at_rest, >, 1e-4);
	g_assert_cmpfloat (place[0], >, 0.15);                   /* at the slit, and out of it */
	spilled = at_rest;
	soft_run (world, NULL, 2.0);
	spilled += lrg_soft_body_take_spilled (pillow, NULL, NULL, NULL);
	soft_run (world, NULL, 1.0);
	at_rest = lrg_soft_body_take_spilled (pillow, NULL, NULL, NULL);       /* what lay beside it is gone */
	spilled += at_rest;
	pressed = -spilled;
	/* pressed, more of it comes */
	soft_matrix (0, 0.26, 0, matrix);
	plate = lrg_soft_world_add_collider (world, disc, matrix);
	for (i = 1; i <= 60; i++)
	{
		soft_matrix (0, 0.26 - 0.19 * i / 60.0, 0, matrix);
		lrg_soft_world_move_collider (world, plate, matrix);
		lrg_soft_world_step (world, FRAME);
		spilled += lrg_soft_body_take_spilled (pillow, &index, NULL, NULL);
	}
	pressed += spilled;
	g_test_message ("%.1f g came out in a second at rest, %.1f g while it was pressed", 1e3 * at_rest, 1e3 * pressed);
	lrg_soft_body_shake (pillow, 1.0);
	pressed = lrg_soft_body_take_spilled (pillow, NULL, NULL, NULL);
	g_test_message ("%.1f g when it was shaken", 1e3 * pressed);
	g_assert_cmpfloat (pressed, >, 2.0 * at_rest);
	spilled += pressed;
	/* up again as it came: a plate that is gone all at once lets it burst its seam */
	for (i = 60; i > 0; i--)
	{
		soft_matrix (0, 0.26 - 0.19 * i / 60.0, 0, matrix);
		lrg_soft_world_move_collider (world, plate, matrix);
		lrg_soft_world_step (world, FRAME);
		spilled += lrg_soft_body_take_spilled (pillow, &index, NULL, NULL);
	}
	g_assert_true (lrg_soft_world_remove_collider (world, plate));
	physics_check ("soft", "a ripped pillow and what came out of it", "nothing is lost", "g", 1e3 * before, 1e3 * (lrg_soft_thing_get_mass (LRG_SOFT_THING (pillow)) + spilled), 0.03 * 1e3 * spilled + 0.1);
	/* put it back and sew it up */
	found = filling_of ("down", spilled);
	g_assert_true (lrg_soft_body_put_filling (pillow, 0, found));
	g_assert_cmpfloat (lrg_soft_filling_get_mass (found), ==, 0.0);
	lrg_soft_body_sew (pillow);
	g_assert_cmpfloat (lrg_soft_body_get_hole (pillow, NULL), ==, 0.0);
	g_assert_cmpfloat_with_epsilon (lrg_soft_thing_get_mass (LRG_SOFT_THING (pillow)), before, 1e-3);
	soft_run (world, NULL, 0.5);
	g_assert_cmpfloat (lrg_soft_body_take_spilled (pillow, NULL, NULL, NULL), ==, 0.0);
	/* take it apart: what went in comes out */
	out = lrg_soft_body_take_filling (pillow, 0, 1.0);
	g_assert_nonnull (out);
	g_assert_cmpfloat_with_epsilon (lrg_soft_filling_get_mass (out), 0.6, 1e-3);
	g_assert_cmpfloat (lrg_soft_thing_get_mass (LRG_SOFT_THING (pillow)), <, 0.12);
	g_assert_null (lrg_soft_body_take_filling (pillow, 0, 1.0));
	g_assert_null (lrg_soft_body_take_filling (pillow, 3, 1.0));
	soft_run (world, NULL, 0.5);
}

/* a weak seam under a heavy load goes by itself, and a good one does not */
static void
test_overload (void)
{
	const gdouble seams[2] = { 60.0, 3000.0 };
	guint         i, ripped[2];

	for (i = 0; i < 2; i++)
	{
		g_autoptr(LrgSoftFilling)  wadding = filling_of ("polyester-filling", 1.2);
		g_autoptr(LrgSoftWorld)    world = soft_world (9.81, 4);
		g_autoptr(LrgDynamicsWorld) physics = soft_bodies (world, 9.81);
		g_autoptr(LrgSoftBody)     pillow = make_pillow (wadding, seams[i]);

		soft_box (physics, 0, 5, 0.5, 5, 0, -0.5, 0);
		put (pillow, 0.09);
		lrg_soft_world_add (world, LRG_SOFT_THING (pillow));
		soft_box (physics, 40, 0.15, 0.05, 0.15, 0, 0.26, 0);
		soft_run (world, physics, 1.5);
		(void) lrg_soft_body_get_hole (pillow, &ripped[i]);
		g_test_message ("a seam of %.0f N/m under 40 kg: ripped %u times, %.2f m", seams[i], ripped[i], lrg_soft_body_get_hole (pillow, NULL));
	}
	g_assert_cmpuint (ripped[0], >, 0);
	g_assert_cmpuint (ripped[1], ==, 0);
}

/* pressed flat for a while, then shaken */
static void
test_shake (void)
{
	const gdouble masses[2] = { 0.12, 0.6 };
	guint         kind;

	for (kind = 0; kind < 2; kind++)
	{
		g_autoptr(LrgSoftFilling)  down = filling_of ("down", masses[kind]);
		g_autoptr(LrgSoftWorld)    world = soft_world (9.81, 4);
		g_autoptr(LrgSoftBody)     pillow = make_pillow (down, 0.0);
		g_autoptr(LrgPhysicsShape) disc = lrg_physics_shape_new_cylinder (0.12f, 0.05f);
		gfloat                     matrix[16], low[3], high[3];
		gdouble                    heights[2], warm;
		guint                      plate, i;

		add_floor (world);
		put (pillow, 0.09);
		lrg_soft_world_add (world, LRG_SOFT_THING (pillow));
		soft_matrix (0, 0.25, 0, matrix);
		plate = lrg_soft_world_add_collider (world, disc, matrix);
		warm = lrg_soft_body_get_warmth (pillow);
		for (i = 1; i <= 120; i++)
		{
			soft_matrix (0, 0.25 - 0.16 * MIN (i / 60.0, 1.0), 0, matrix);
			lrg_soft_world_move_collider (world, plate, matrix);
			lrg_soft_world_step (world, FRAME);
		}
		lrg_soft_world_remove_collider (world, plate);
		soft_run (world, NULL, 3.0);
		g_assert_cmpfloat (lrg_soft_filling_get_flat (down), >, 0.02);
		lrg_soft_thing_get_bounds (LRG_SOFT_THING (pillow), low, high);
		heights[0] = high[1];
		g_assert_cmpfloat (lrg_soft_body_get_warmth (pillow), <, warm);
		lrg_soft_body_shake (pillow, 1.0);
		g_assert_cmpfloat (lrg_soft_filling_get_flat (down), ==, 0.0);
		soft_run (world, NULL, 3.0);
		lrg_soft_thing_get_bounds (LRG_SOFT_THING (pillow), low, high);
		heights[1] = high[1];
		g_test_message ("%.0f g: %.0f mm high after it was pressed, %.0f shaken; %.1f K m2/W", 1e3 * masses[kind], 1e3 * heights[0], 1e3 * heights[1], warm);
		g_assert_cmpfloat (heights[1], >, 1.03 * heights[0]);
		g_assert_cmpfloat (warm, >, 2.0);
		if (kind == 1)
			physics_check ("soft", "pillow of 600 g of down: share of its height that one press takes until it is shaken", "US 7 682 693, example C: 235 and 208 mm", "", 0.116, 1.0 - heights[0] / heights[1], 0.06);
	}
}

/* memory foam keeps a dent for a while, and longer when it is cold */
static void
test_slow (void)
{
	static const gdouble kelvin[2] = { 293.15, 308.15 };
	gdouble              left[3][2];
	guint                i, j;

	for (i = 0; i < 2; i++)
	{
		g_autoptr(LrgStuff)        cotton = lrg_stuff_find ("cotton");
		g_autoptr(LrgSoftFilling)  foam = filling_of ("memory-foam", 86 * 0.4 * 0.4 * 0.1);
		g_autoptr(LrgSoftWorld)    world = soft_world (9.81, 4);
		g_autoptr(LrgPhysicsShape) disc = lrg_physics_shape_new_cylinder (0.08f, 0.05f);
		const gfloat               half[3] = { 0.2f, 0.05f, 0.2f }, middle[3] = { 0.0f, 0.07f, 0.0f };
		g_autoptr(LrgSoftBody)     block = lrg_soft_body_new_box (cotton, half, 0.05);
		gfloat                     matrix[16];
		guint                      plate, s;

		lrg_soft_thing_set_state (LRG_SOFT_THING (block), kelvin[i], 0.0);
		g_assert_true (lrg_soft_body_add_filling (block, foam, 0.0));
		add_floor (world);
		put (block, 0.05);
		lrg_soft_world_add (world, LRG_SOFT_THING (block));
		soft_matrix (0, 0.152, 0, matrix);
		plate = lrg_soft_world_add_collider (world, disc, matrix);
		for (s = 1; s <= 360; s++)
		{
			soft_matrix (0, 0.152 - 0.06 * MIN (s / 60.0, 1.0), 0, matrix);
			lrg_soft_world_move_collider (world, plate, matrix);
			lrg_soft_world_step (world, FRAME);
		}
		lrg_soft_world_remove_collider (world, plate);
		for (j = 0; j < 3; j++)
		{
			soft_run (world, NULL, j == 0 ? 0.5 : j == 1 ? 3.0 : 30.0);
			(void) lrg_soft_body_probe (block, middle, &left[j][i]);
		}
	}
	g_test_message ("strain left after 0.5, 3.5 and 33.5 s: at 20 C %.3f %.3f %.3f, at 35 C %.3f %.3f %.3f", left[0][0], left[1][0], left[2][0], left[0][1], left[1][1], left[2][1]);
	g_assert_cmpfloat (left[0][0], >, 0.1);
	g_assert_cmpfloat (left[1][0] / left[0][0], >, left[1][1] / left[0][1] + 0.1);
	g_assert_cmpfloat (left[2][0], <, 0.25 * left[0][0]);
	g_assert_cmpfloat (left[2][1], <, 0.05);
}

/* ==== gas ==== */

static void
test_leak (void)
{
	/* a ball too hard to give: how long until a tenth is left */
	g_autoptr(LrgStuff)     hard = soft_stuff (1000, 1e9, 0.3, 0.1);
	g_autoptr(LrgSoftWorld) world = soft_world (0.0, 1);
	g_autoptr(LrgSoftBody)  ball = lrg_soft_body_new_ball (hard, 0.3, 0.1);
	const gdouble           area = 1e-5;
	gdouble                 volume, whole, t = 0.0, gas;

	g_assert_true (lrg_soft_body_set_gas (ball, 0.01, 3000.0, 0.0));
	lrg_soft_world_add (world, LRG_SOFT_THING (ball));
	volume = lrg_soft_body_get_volume (ball);
	gas = lrg_soft_body_get_gas (ball);
	physics_check ("soft", "air in a ball of 60 cm at 3 kPa", "p V = m R T", "g", 1e3 * 104325 * volume / (287.05 * 293.15), 1e3 * gas, 0.5);
	lrg_soft_body_set_leak (ball, area);
	g_assert_cmpfloat (lrg_soft_body_get_leak (ball), ==, area);
	while (lrg_soft_body_get_pressure (ball) > 300.0 && t < 60.0)
	{
		lrg_soft_world_step (world, FRAME);
		t += FRAME;
	}
	whole = 2.0 * volume * sqrt (1.2 * 3000.0 / 2.0) / (101325.0 * 0.61 * area);
	physics_check ("soft", "a hole of 10 mm2 in it: seconds from 3 kPa to a tenth of that", "Torricelli with 0.61: 2 V sqrt (rho p / 2) / (P C A) x (1 - sqrt (0.1))", "s", whole * (1.0 - sqrt (0.1)), t, 0.05 * whole);
	/* patched, it stays; pumped, it is as before */
	lrg_soft_body_sew (ball);
	g_assert_cmpfloat (lrg_soft_body_get_leak (ball), ==, 0.0);
	g_assert_true (lrg_soft_body_pump (ball, gas - lrg_soft_body_get_gas (ball)));
	g_assert_cmpfloat_with_epsilon (lrg_soft_body_get_pressure (ball), 3000.0, 60.0);
	g_assert_false (lrg_soft_body_pump (ball, -1.0));
}

static void
test_air_bed (void)
{
	g_autoptr(LrgStuff)         pvc = lrg_stuff_find ("soft-pvc");
	g_autoptr(LrgSoftWorld)     world = soft_world (9.81, 4);
	g_autoptr(LrgDynamicsWorld) physics = soft_bodies (world, 9.81);
	const gfloat                half[3] = { 0.4f, 0.09f, 0.6f }, side[3] = { 0.4f, 0.1f, 0.0f };
	g_autoptr(LrgSoftBody)      bed = lrg_soft_body_new_box (pvc, half, 0.09);
	guint                       crate, i;
	gfloat                      at[3], low[3], high[3];
	gdouble                     full;

	g_assert_true (lrg_soft_body_set_gas (bed, 4e-4, 3000.0, 0.0));
	g_assert_true (lrg_soft_body_set_film (bed, 0.1));
	soft_box (physics, 0, 5, 0.5, 5, 0, -0.5, 0);
	put (bed, 0.09);
	lrg_soft_world_add (world, LRG_SOFT_THING (bed));
	for (i = 0; i < 90; i++)
	{
		g_assert_true (lrg_soft_body_inflate (bed, 3000.0));
		soft_run (world, physics, FRAME);
	}
	g_assert_cmpfloat_with_epsilon (lrg_soft_body_get_pressure (bed), 3000.0, 100.0);
	lrg_soft_thing_get_bounds (LRG_SOFT_THING (bed), low, high);
	g_assert_cmpfloat (high[1], <, 0.27);                    /* webs hold it together */
	crate = soft_box (physics, 30, 0.15, 0.1, 0.15, 0, high[1] + 0.11, 0);
	soft_run (world, physics, 2.0);
	soft_place (physics, crate, at);
	full = at[1] - 0.1;
	g_test_message ("%.0f Pa under 30 kg, which lies at %.0f mm of %.0f", lrg_soft_body_get_pressure (bed), 1e3 * full, 1e3 * high[1]);
	g_assert_cmpfloat (full, >, 0.08);
	/* a cut as long as a finger */
	g_assert_true (lrg_soft_body_rip (bed, side, 0.05, FALSE));
	g_assert_cmpfloat (lrg_soft_body_get_leak (bed), >, 1e-4);
	soft_run (world, physics, 6.0);
	soft_place (physics, crate, at);
	g_test_message ("cut, after 6 s: %.0f Pa, it lies at %.0f mm", lrg_soft_body_get_pressure (bed), 1e3 * (at[1] - 0.1));
	g_assert_cmpfloat (at[1] - 0.1, <, 0.6 * full);
	g_assert_cmpfloat (at[1] - 0.1, >, -0.02);
}

/* weighed against the air */
static void
test_balloon (void)
{
	gdouble went[2];
	guint   i;

	for (i = 0; i < 2; i++)
	{
		g_autoptr(LrgStuff)     rubber = soft_stuff (920, 5e7, 0.45, 0.1);
		g_autoptr(LrgSoftWorld) world = soft_world (9.81, 4);
		g_autoptr(LrgSoftBody)  balloon = lrg_soft_body_new_ball (rubber, 0.14, 0.07);
		gfloat                  low[3], high[3];

		/* 3.4 g of rubber */
		g_assert_true (lrg_soft_body_set_gas (balloon, 1.5e-5, 2500.0, 0.0));
		g_assert_true (lrg_soft_body_set_film (balloon, 0.1));
		lrg_soft_body_set_lift (balloon, i == 0 ? 1.204 : 0.1664, 0.47);
		lrg_soft_world_set_air (world, 1.204, NULL);
		put (balloon, 2.0);
		lrg_soft_world_add (world, LRG_SOFT_THING (balloon));
		soft_run (world, NULL, 1.0);
		lrg_soft_thing_get_bounds (LRG_SOFT_THING (balloon), low, high);
		went[i] = 0.5 * (low[1] + high[1]);
		soft_run (world, NULL, 1.0);
		lrg_soft_thing_get_bounds (LRG_SOFT_THING (balloon), low, high);
		went[i] = 0.5 * (low[1] + high[1]) - went[i];
		if (i == 0)
		{
			const gdouble mass = lrg_soft_thing_get_mass (LRG_SOFT_THING (balloon)), r = 0.5 * (high[0] - low[0]), volume = lrg_soft_body_get_volume (balloon);
			const gdouble weight = 9.81 * (mass + lrg_soft_body_get_gas (balloon) - 1.204 * volume);

			physics_check ("soft", "a balloon with breath in it falls with", "terminal velocity, drag coefficient 0.47", "m/s", sqrt (2.0 * weight / (1.204 * 0.47 * G_PI * r * r)), -went[0], 0.15);
		}
	}
	g_test_message ("air: %.2f m in a second, helium: %.2f", went[0], went[1]);
	g_assert_cmpfloat (went[1], >, 0.3);
}

/* Something light and round that somebody presses into a coarse mattress with 100 N, as an arm does
 * its hand: it is stopped, and does not come out faster than it could have been pushed. */
static void
test_pressed (void)
{
	const gfloat  down[3] = { 0.0f, -100.0f, 0.0f };
	gdouble       worst = 0.0;
	guint         j, i, k, thrown = 0;

	/* cushion3d has to be known by its name */
	g_assert_true (lrg_engine_startup (lrg_engine_get_default (), NULL));
	for (j = 0; j < 12; j++)
	{
		g_autoptr(LrgLevelSerializer) reader = lrg_level_serializer_new ();
		g_autoptr(LrgLevel)           level = NULL;
		g_autoptr(LrgWorld3D)         world = lrg_world3d_new ();
		g_autoptr(LrgPhysicsShape)    round = lrg_physics_shape_new_capsule (0.033f, 0.05f);
		g_autoptr(GRand)              chance = g_rand_new_with_seed (77 + j);
		g_autoptr(GError)             error = NULL;
		LrgDynamicsWorld             *physics;
		gfloat                        at[3], q[4], v[3], w[3];
		gdouble                       length = 0.0, fastest = 0.0, way;
		guint                         id;

		level = lrg_level_serializer_load_from_data (reader,
		                                             "type: level\nname: t\nmaterials: {soft: on}\nnodes:\n"
		                                             "  - name: Floor\n    transform: {location: [0, -0.5, 0]}\n"
		                                             "    physics: {body: static, shapes: [{kind: box, half_extents: [20, 0.5, 20]}]}\n"
		                                             "  - name: Bedstead\n    transform: {location: [0, 0.12, 0]}\n"
		                                             "    physics: {body: static, shapes: [{kind: box, half_extents: [0.62, 0.12, 0.97]}]}\n"
		                                             "  - name: Mattress\n    transform: {location: [0, 0.38, 0]}\n    components:\n"
		                                             "    - {type: mesh-renderer, props: {}}\n"
		                                             "    - {type: cushion3d, props: {shape: box, layers: \"springs 0.14, seat-foam 0.04, wool-filling\", size-x: 1.2, size-y: 0.2, size-z: 1.9, held: bottom, cell: 0.24, sounds: false}}\n",
		                                             -1, &error);
		g_assert_no_error (error);
		g_assert_true (lrg_level_instantiate_3d (level, world, NULL, &error));
		/* it is there */
		g_assert_nonnull (lrg_entity3d_get_component (lrg_world3d_find_by_name (world, "Mattress"), LRG_TYPE_CUSHION_COMPONENT));
		physics = lrg_world3d_ensure_physics (world);
		for (i = 0; i < 20; i++)
			lrg_world3d_step (world, (gfloat) FRAME);
		at[0] = (gfloat) g_rand_double_range (chance, -0.4, 0.4);
		at[1] = 0.62f;
		at[2] = (gfloat) g_rand_double_range (chance, -0.7, 0.7);
		for (k = 0; k < 4; k++)
		{
			q[k] = (gfloat) g_rand_double_range (chance, -1.0, 1.0);
			length += q[k] * q[k];
		}
		for (k = 0; k < 4; k++)
			q[k] /= (gfloat) sqrt (length);
		way = g_rand_double_range (chance, 0.0, 2.0 * G_PI);
		v[0] = (gfloat) (1.4 * cos (way));
		v[1] = -1.4f;
		v[2] = (gfloat) (1.4 * sin (way));
		for (k = 0; k < 3; k++)
			w[k] = (gfloat) g_rand_double_range (chance, -5.0, 5.0);
		g_assert_true (lrg_dynamics_world_add_body (physics, round, LRG_DYNAMICS_BODY_DYNAMIC, 0.42f, at, q, &id, NULL));
		lrg_dynamics_world_set_linear_velocity (physics, id, v, NULL);
		lrg_dynamics_world_set_angular_velocity (physics, id, w, NULL);
		for (i = 0; i < 120; i++)
		{
			lrg_dynamics_world_apply_force (physics, id, down, NULL);
			lrg_world3d_step (world, (gfloat) FRAME);
			lrg_dynamics_world_get_position (physics, id, at, NULL);
			/* it may roll over the edge, and falls from there */
			if (fabsf (at[0]) > 0.6f || fabsf (at[2]) > 0.95f)
				break;
			lrg_dynamics_world_get_linear_velocity (physics, id, v, NULL);
			fastest = MAX (fastest, sqrt (v[0] * v[0] + v[1] * v[1] + v[2] * v[2]));
		}
		thrown += fastest > 9.0;
		worst = MAX (worst, fastest);
	}
	g_test_message ("0.42 kg pressed into a mattress with 100 N: %u of 12 thrown, the fastest %.1f m/s", thrown, worst);
	g_assert_cmpuint (thrown, ==, 0);
}

/* ==== saving, and what cannot be ==== */

static void
test_save (void)
{
	guint kind;

	for (kind = 0; kind < 2; kind++)
	{
		LrgSoftBody *bodies[2];
		gdouble      heights[2];
		guint        i, k;
		gfloat       low[3], high[3];
		g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new ();
		g_autoptr(LrgStateBuffer) half = NULL;
		g_autoptr(GBytes)         bytes = NULL;
		LrgSoftWorld             *worlds[2] = { soft_world (9.81, 4), soft_world (9.81, 4) };

		for (i = 0; i < 2; i++)
		{
			g_autoptr(LrgSoftFilling) down = filling_of ("down", 0.6);

			bodies[i] = kind == 0 ? make_pillow (down, 500.0) : make_mattress (0.6, 0.6, 0.1);
			add_floor (worlds[i]);
			put (bodies[i], 0.1);
			lrg_soft_world_add (worlds[i], LRG_SOFT_THING (bodies[i]));
		}
		if (kind == 0)
			g_assert_true (lrg_soft_body_rip (bodies[0], (const gfloat[3]) { 0.2f, 0.1f, 0.0f }, 0.2, TRUE));
		for (k = 0; k < 20; k++)
		{
			lrg_soft_thing_push (LRG_SOFT_THING (bodies[0]), 40, (const gfloat[3]) { 0.0f, -0.1f, 0.0f });
			lrg_soft_world_step (worlds[0], FRAME);
		}
		(void) lrg_soft_body_take_spilled (bodies[0], NULL, NULL, NULL);
		lrg_soft_thing_save_state (LRG_SOFT_THING (bodies[0]), buffer);
		bytes = lrg_state_buffer_to_bytes (buffer);
		{
			g_autoptr(GBytes) part = g_bytes_new_from_bytes (bytes, 0, g_bytes_get_size (bytes) - 9u);

			half = lrg_state_buffer_new_from_bytes (part);
		}
		g_assert_false (lrg_soft_thing_load_state (LRG_SOFT_THING (bodies[1]), half, NULL));
		lrg_state_buffer_rewind (buffer);
		g_assert_true (lrg_soft_thing_load_state (LRG_SOFT_THING (bodies[1]), buffer, NULL));
		g_assert_cmpfloat (lrg_soft_body_get_hole (bodies[0], NULL), ==, lrg_soft_body_get_hole (bodies[1], NULL));
		g_assert_cmpfloat (lrg_soft_thing_get_mass (LRG_SOFT_THING (bodies[0])), ==, lrg_soft_thing_get_mass (LRG_SOFT_THING (bodies[1])));
		for (i = 0; i < 2; i++)
		{
			soft_run (worlds[i], NULL, 1.5);
			lrg_soft_thing_get_bounds (LRG_SOFT_THING (bodies[i]), low, high);
			heights[i] = high[1];
			g_object_unref (bodies[i]);
			g_object_unref (worlds[i]);
		}
		g_test_message ("%.6f and %.6f m high", heights[0], heights[1]);
		g_assert_cmpfloat_with_epsilon (heights[0], heights[1], 3e-3);           /* what touches is not saved */
	}
}

static void
test_make (void)
{
	g_autoptr(LrgStuff)       steel = lrg_stuff_find ("hard-steel");
	g_autoptr(LrgStuff)       cotton = lrg_stuff_find ("cotton");
	g_autoptr(LrgSoftFilling) down = filling_of ("down", 0.3);
	g_autoptr(LrgSoftFilling) foam = filling_of ("seat-foam", 0.3);
	g_autoptr(LrgSoftFilling) springs = lrg_soft_filling_new_springs (steel, 0.002, 0.06, 5, 0.12, 9);
	g_autoptr(LrgSoftBody)    plain = make_mattress (0.3, 0.3, 0.1);
	g_autoptr(LrgSoftBody)    empty = NULL;
	const gfloat              none[3] = { 0.1f, 0.0f, 0.1f }, half[3] = { 0.2f, 0.05f, 0.2f }, at[3] = { 0, 0, 0 };
	gdouble                   rubbed = 1.0;

	g_assert_null (lrg_soft_body_new_pillow (cotton, none, 0));
	empty = lrg_soft_body_new_pillow (cotton, half, 0);
	g_assert_nonnull (empty);
	g_assert_cmpuint (lrg_soft_body_get_n_fillings (empty), ==, 0);
	g_assert_null (lrg_soft_body_get_filling (empty, 0));
	g_assert_false (lrg_soft_body_rip (empty, at, 0.1, FALSE));
	g_assert_false (lrg_soft_body_add_filling (empty, down, -1.0));
	g_assert_false (lrg_soft_body_set_cover (empty, cotton, -1.0, 0.0));
	g_assert_false (lrg_soft_body_inflate (empty, 100.0));
	g_assert_false (lrg_soft_body_set_skin (empty, 10.0, 5.0));
	g_assert_cmpfloat (lrg_soft_body_get_tightness (empty, NULL), ==, 0.0);
	g_assert_cmpfloat (lrg_soft_body_get_load (empty, &rubbed), ==, 0.0);
	g_assert_cmpfloat (rubbed, ==, 0.0);
	g_assert_cmpuint (lrg_soft_body_get_n_fillings (plain), ==, 2);
	g_assert_cmpint (lrg_soft_filling_get_kind (lrg_soft_body_get_filling (plain, 0)), ==, LRG_SOFT_FILLING_SPRINGS);
	g_assert_cmpuint (lrg_soft_body_get_n_springs (plain), >, 4);
	g_assert_true (LRG_IS_SOFT_SPRING (lrg_soft_body_get_spring (plain, 0)));
	g_assert_null (lrg_soft_body_get_spring (plain, 1000));
	g_assert_false (lrg_soft_body_put_filling (plain, 1, down));             /* down into foam */
	/* and by themselves */
	g_assert_null (lrg_soft_filling_new (cotton, 0.0));
	g_assert_null (lrg_soft_filling_new_springs (steel, 0.1, 0.06, 5, 0.12, 9));
	g_assert_null (lrg_soft_filling_take (foam, 0.1));
	g_assert_false (lrg_soft_filling_add (down, foam));
	{
		g_autoptr(LrgSoftFilling) some = lrg_soft_filling_take (down, 0.1);
		g_autoptr(LrgSoftFilling) copy = NULL;
		g_autoptr(LrgSoftFilling) other = filling_of ("down", 1.0);
		g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new ();
		const gdouble             room = lrg_soft_filling_get_room (some);

		g_assert_cmpfloat_with_epsilon (lrg_soft_filling_get_mass (down), 0.2, 1e-12);
		(void) lrg_soft_filling_press (some, 0.1 * room, 0.1);
		lrg_soft_filling_set_state (some, NAN, 0.5);
		g_assert_cmpfloat_with_epsilon (lrg_soft_filling_get_mass (some), 0.15, 1e-12);
		g_assert_cmpfloat (lrg_soft_filling_get_room (some), <, 0.9 * room);        /* wet, it falls together */
		copy = lrg_soft_filling_copy (some);
		g_assert_cmpfloat (lrg_soft_filling_get_flat (copy), ==, lrg_soft_filling_get_flat (some));
		lrg_soft_filling_save_state (some, buffer);
		lrg_state_buffer_rewind (buffer);
		g_assert_false (lrg_soft_filling_load_state (foam, buffer, NULL));
		lrg_state_buffer_rewind (buffer);
		g_assert_true (lrg_soft_filling_load_state (other, buffer, NULL));
		g_assert_cmpfloat (lrg_soft_filling_get_room (other), ==, lrg_soft_filling_get_room (some));
		g_assert_true (lrg_soft_filling_add (down, some));
		g_assert_cmpfloat_with_epsilon (lrg_soft_filling_get_mass (down), 0.35, 1e-9);
		g_assert_nonnull (lrg_soft_filling_get_stuff (down));
	}
	/* 2 cm of foam and of springs hold back so much warmth */
	g_assert_cmpfloat_with_epsilon (lrg_soft_filling_get_warmth (foam, 0.02), 0.02 / 0.038, 0.05);
	g_assert_cmpfloat (lrg_soft_filling_get_warmth (springs, 0.12), <, 0.3);
	/* pressed very often it is thinner for good, unless nothing wears */
	{
		g_autoptr(LrgSoftFilling) same = lrg_soft_filling_copy (foam);
		const gdouble             room = lrg_soft_filling_get_room (foam);
		guint                     i;

		lrg_soft_filling_set_pace (foam, 1.0, 1000.0, 1.0);
		lrg_soft_filling_set_pace (same, 0.0, 0.0, 0.0);
		for (i = 0; i < 100; i++)
		{
			(void) lrg_soft_filling_press (foam, (i % 2 == 0 ? 0.4 : 1.0) * room, 0.5);
			(void) lrg_soft_filling_press (same, (i % 2 == 0 ? 0.4 : 1.0) * room, 0.5);
		}
		g_assert_cmpfloat (lrg_soft_filling_get_worn (foam), >, 0.02);
		g_assert_cmpfloat (lrg_soft_filling_get_worn (same), ==, 0.0);
		g_assert_cmpfloat (lrg_soft_filling_get_pressure (foam, 0.6 * room, NULL), <, 0.95 * lrg_soft_filling_get_pressure (same, 0.6 * room, NULL));
	}
}

int
main (int    argc,
      char **argv)
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/soft-cushions/seat", test_seat);
	g_test_add_func ("/soft-cushions/mattress", test_mattress);
	g_test_add_func ("/soft-cushions/ball", test_ball);
	g_test_add_func ("/soft-cushions/rip", test_rip);
	g_test_add_func ("/soft-cushions/overload", test_overload);
	g_test_add_func ("/soft-cushions/shake", test_shake);
	g_test_add_func ("/soft-cushions/slow", test_slow);
	g_test_add_func ("/soft-cushions/leak", test_leak);
	g_test_add_func ("/soft-cushions/air-bed", test_air_bed);
	g_test_add_func ("/soft-cushions/balloon", test_balloon);
	g_test_add_func ("/soft-cushions/pressed", test_pressed);
	g_test_add_func ("/soft-cushions/save", test_save);
	g_test_add_func ("/soft-cushions/make", test_make);
	return g_test_run ();
}
