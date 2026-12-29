/* test-soft-level.c
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * rod3d, spring3d and softbody3d between the bodies of a level.
 */

#include <math.h>
#include <string.h>

#include "lrg-physics-check.h"
#include "lrg-soft-test.h"

static void
switch_on (const gchar *text)
{
	g_assert_true (lrg_substance_parts_set_text (lrg_substance_parts_get_default (), text, NULL));
}

static void
give (LrgEntity3D *entity,
      gpointer     component)
{
	g_assert_true (lrg_entity3d_add_component (entity, LRG_COMPONENT (component)));
	g_object_unref (component);
}

static LrgEntity3D *
add_box (LrgWorld3D  *world,
         const gchar *name,
         gdouble      mass,             /* 0: it does not move */
         gdouble      hx,
         gdouble      hy,
         gdouble      hz,
         gdouble      x,
         gdouble      y,
         gdouble      z)
{
	LrgEntity3D *entity = lrg_entity3d_new_with_name (name);
	const gfloat at[3] = { (gfloat) x, (gfloat) y, (gfloat) z };

	lrg_entity3d_set_position (entity, at);
	give (entity, lrg_collider_component3d_new_box ((gfloat) hx, (gfloat) hy, (gfloat) hz));
	if (mass > 0.0)
	{
		LrgRigidBodyComponent *body = lrg_rigid_body_component_new (LRG_DYNAMICS_BODY_DYNAMIC);

		g_object_set (body, "mass", (gfloat) mass, NULL);
		give (entity, body);
	}
	lrg_world3d_ensure_physics (world);
	lrg_world3d_add_entity (world, entity);
	g_object_unref (entity);        /* the world has it */
	return entity;
}

/* an entity of its own, with something to draw it */
static LrgEntity3D *
add_part (LrgWorld3D  *world,
          LrgEntity3D *parent,
          const gchar *name,
          gpointer     component,
          gdouble      x,
          gdouble      y,
          gdouble      z)
{
	LrgEntity3D *entity = lrg_entity3d_new_with_name (name);
	const gfloat at[3] = { (gfloat) x, (gfloat) y, (gfloat) z };

	lrg_entity3d_set_position (entity, at);
	give (entity, lrg_mesh_renderer_component_new ());
	give (entity, component);
	if (parent != NULL)
		lrg_entity3d_add_child (parent, entity);
	else
		lrg_world3d_add_entity (world, entity);
	g_object_unref (entity);
	return entity;
}

static void
run (LrgWorld3D *world,
     gdouble     seconds)
{
	guint i;

	for (i = 0; i < (guint) (seconds / FRAME + 0.5); i++)
		lrg_world3d_step (world, (gfloat) FRAME);
}

static gdouble
height_of (LrgEntity3D *entity)
{
	gfloat at[3];

	lrg_entity3d_get_world_position (entity, at);
	return at[1];
}

static const LrgMeshData *
look_of (LrgEntity3D *entity)
{
	return lrg_mesh_renderer_component_get_mesh_data (LRG_MESH_RENDERER_COMPONENT (lrg_entity3d_get_component (entity, LRG_TYPE_MESH_RENDERER_COMPONENT)));
}

static LrgWorld3D *
new_world (void)
{
	LrgWorld3D  *world = lrg_world3d_new ();
	const gfloat down[3] = { 0.0f, -9.81f, 0.0f };

	g_assert_true (lrg_dynamics_world_set_gravity (lrg_world3d_ensure_physics (world), down, NULL));
	return world;
}

/* Nobody switched it on: nothing is made, and what falls falls to the bit as without it. */
static void
test_off (void)
{
	gfloat ends[2][3];
	guint  with;

	switch_on ("");
	for (with = 0; with < 2; with++)
	{
		g_autoptr(LrgWorld3D) world = new_world ();
		LrgEntity3D          *crate;

		(void) add_box (world, "floor", 0.0, 5.0, 0.5, 5.0, 0.0, -0.5, 0.0);
		crate = add_box (world, "crate", 10.0, 0.2, 0.2, 0.2, 0.03, 1.0, 0.0);
		if (with)
		{
			LrgRodComponent      *rod = lrg_rod_component_new ();
			LrgSpringComponent   *spring = lrg_spring_component_new ();
			LrgSoftBodyComponent *body = lrg_soft_body_component_new ();

			(void) add_part (world, crate, "rod", rod, 0.0, 0.2, 0.0);
			(void) add_part (world, crate, "spring", spring, 0.0, 0.0, 0.0);
			(void) add_part (world, NULL, "cushion", body, 0.0, 0.2, 0.0);
			run (world, 2.0);
			g_assert_null (lrg_rod_component_get_rods (rod));
			g_assert_null (lrg_spring_component_get_spring (spring));
			g_assert_null (lrg_soft_body_component_get_body (body));
			g_assert_null (g_object_get_data (G_OBJECT (world), "lrg-soft-level"));
		}
		else
			run (world, 2.0);
		lrg_entity3d_get_world_position (crate, ends[with]);
	}
	g_assert_cmpmem (ends[0], sizeof ends[0], ends[1], sizeof ends[1]);
}

static void
on_snapped (gpointer component,
            guint   *count)
{
	(void) component;
	(*count)++;
}

/* A bar of steel out of a wall hangs as far as one says, a rubber band stretches by the crate
 * on it, and a dry twig snaps. */
static void
test_rod (void)
{
	g_autoptr(LrgWorld3D) world = new_world ();
	LrgEntity3D          *wall, *crate, *place;
	LrgRodComponent      *rod = lrg_rod_component_new ();
	LrgRodComponent      *band = lrg_rod_component_new ();
	LrgRodComponent      *twig = lrg_rod_component_new ();
	LrgSoftRods          *rods;
	g_autoptr(LrgStuff)   steel = soft_stuff (7850.0, 2.1e11, 0.3, 0.05);
	g_autoptr(LrgStuff)   rubber = soft_stuff (1000.0, 2e6, 0.49, 0.2);
	const gfloat         *points;
	guint                 n, snapped = 0;
	gfloat                load;

	switch_on ("soft");
	lrg_stuff_set_number (steel, "yield-strength", 250e6);
	wall = add_box (world, "wall", 0.0, 0.1, 2.0, 1.0, 0.0, 2.0, 0.0);
	crate = add_box (world, "crate", 1.0, 0.05, 0.05, 0.05, -1.0, 1.5, 0.0);
	place = add_part (world, wall, "bar", rod, 0.1, 0.0, 0.0);
	g_object_set (rod, "to-x", 1.0f, "to-y", 0.0f, "radius", 0.004f, "segments", 20u, NULL);
	lrg_rod_component_set_stuff (rod, steel);
	(void) add_part (world, crate, "band", band, 0.0, 0.05, 0.0);
	g_object_set (band, "to-x", -1.0f, "to-y", 2.55f, "radius", 0.005f, "segments", 10u, "end", "pinned", "start", "pinned", NULL);
	lrg_rod_component_set_stuff (band, rubber);
	run (world, 0.1);
	rods = lrg_rod_component_get_rods (rod);
	g_assert_nonnull (rods);
	run (world, 7.9);
	points = lrg_soft_thing_get_points (LRG_SOFT_THING (rods), &n);
	g_assert_cmpuint (n, ==, 63);
	physics_check ("soft", "rod3d of steel, 8 mm, 1 m out of a wall: its sag", "w L^4 / 8 E I", "mm", 11.460, 1e3 * (2.0 - points[n - 2]), 0.23);
	g_object_get (rod, "load", &load, NULL);
	g_assert_cmpfloat (load, >, 0.0);
	g_assert_cmpfloat (load, <, 1.0);
	physics_check ("soft", "rubber band of 10 mm, 1 m, with a crate of 1 kg: how much longer", "m g L / E A", "mm", 1e3 * 9.81 * 1.0385 / (2e6 * G_PI * 25e-6), 1e3 * (1.5 - height_of (crate)), 6.0);
	/* and is seen */
	g_assert_nonnull (look_of (place));
	g_assert_cmpuint (lrg_mesh_data_get_n_vertices (look_of (place)), ==, 21u * 8u);
	{
		gfloat low[3], high[3];

		g_assert_true (lrg_mesh_data_get_bounds (look_of (place), low, high));
		g_assert_cmpfloat_with_epsilon (high[0], 1.0, 0.01);
		g_assert_cmpfloat_with_epsilon (low[1], -0.0155, 0.001);
	}
	/* what is brittle and bent too far is in two */
	(void) add_part (world, wall, "twig", twig, 0.1, 1.0, 0.0);
	g_object_set (twig, "to-x", 1.0f, "to-y", 0.0f, "radius", 0.004f, "material", "window-glass", NULL);
	g_signal_connect (twig, "snapped", G_CALLBACK (on_snapped), &snapped);
	run (world, 0.2);
	{
		const gfloat hit[3] = { 0.0f, -0.1f, 0.0f };

		g_assert_true (lrg_soft_thing_push (LRG_SOFT_THING (lrg_rod_component_get_rods (twig)), 16, hit));
	}
	run (world, 0.5);
	g_assert_cmpuint (snapped, >=, 1);
	g_assert_cmpuint (lrg_soft_rods_get_n_strands (lrg_rod_component_get_rods (twig)), >=, 2);
	lrg_rod_component_repair (twig);
	run (world, 0.1);
	g_assert_cmpuint (lrg_soft_rods_get_n_strands (lrg_rod_component_get_rods (twig)), ==, 1);
	/* its wall is gone: it falls, and nothing else happens */
	lrg_world3d_remove_entity (world, wall);
	run (world, 0.5);
}

/* A tuft has as many strands as one says, near each other, and goes with its entity. */
static void
test_tuft (void)
{
	g_autoptr(LrgWorld3D) world = new_world ();
	LrgRodComponent      *tuft = lrg_rod_component_new ();
	LrgEntity3D          *head;
	const gfloat         *points;
	gfloat                at[3] = { 0.0f, 2.0f, 0.0f };
	guint                 i, k, first, n;

	switch_on ("soft");
	head = add_part (world, NULL, "tuft", tuft, 0.0, 2.0, 0.0);
	g_object_set (tuft, "material", "hair", "strands", 20u, "spread", 0.03f, "radius", 0.00005f, "curl", 0.004f, "to-y", -0.2f, "segments", 12u, NULL);
	run (world, 1.0);
	g_assert_cmpuint (lrg_soft_rods_get_n_strands (lrg_rod_component_get_rods (tuft)), ==, 20);
	for (i = 0; i < 30; i++)
	{
		at[0] = 0.02f * (gfloat) i;
		lrg_entity3d_set_position (head, at);
		run (world, FRAME);
	}
	points = lrg_soft_thing_get_points (LRG_SOFT_THING (lrg_rod_component_get_rods (tuft)), NULL);
	for (i = 0; i < 20; i++)
	{
		g_assert_true (lrg_soft_rods_get_strand (lrg_rod_component_get_rods (tuft), i, &first, &n));
		g_assert_cmpuint (n, ==, 13);
		/* its root is where the head is, its tip lags */
		g_assert_cmpfloat (hypot (points[3 * first] - at[0], points[3 * first + 2]), <, 0.0301);
		g_assert_cmpfloat (points[3 * (first + n - 1)], <, at[0] - 0.005f);
		for (k = 0; k < 3 * n; k++)
			g_assert_true (isfinite (points[3 * first + k]));
	}
}

/* A crate on a coil: as low as its rate says; too heavy a one shortens it for good; one that
 * is shaken for long enough breaks it. */
static void
test_spring (void)
{
	g_autoptr(LrgWorld3D) world = new_world ();
	LrgSpringComponent   *springs[2];
	LrgEntity3D          *crates[2], *drawn = NULL;
	gfloat                force = 0.0f, rate = 0.0f, set = 0.0f, tired;
	gdouble               low = 0.0, bears = 0.0;
	guint                 i;

	switch_on ("soft");
	for (i = 0; i < 2; i++)
	{
		springs[i] = lrg_spring_component_new ();
		crates[i] = add_box (world, "crate", i == 0 ? 5.0 : 60.0, 0.1, 0.1, 0.1, 2.0 * i, 0.4, 0.0);
		drawn = add_part (world, crates[i], "coil", springs[i], 0.0, -0.1, 0.0);
		g_object_set (springs[i], "to-x", (gfloat) (2.0 * i), "to-y", 0.0f, "wire", 0.004f, "width", 0.04f, "turns", 10.0f, "guided", TRUE, NULL);
	}
	run (world, 6.0);
	/* steel swings for long: the middle of ten swings of 0.23 s */
	for (i = 0; i < 138; i++)
	{
		run (world, FRAME);
		g_object_get (springs[0], "force", &force, "rate", &rate, "set", &set, NULL);
		low += height_of (crates[0]) / 138.0;
		bears += force / 138.0;
	}
	g_assert_cmpfloat_with_epsilon (bears, 5.0 * 9.81, 0.5);
	physics_check ("soft", "spring3d under a crate of 5 kg: how far it is pressed", "m g / k", "mm", 1e3 * 5.0 * 9.81 / rate, 1e3 * (0.4 - low), 2.0);
	g_assert_cmpfloat (fabs (set), <, 0.002);
	g_object_get (springs[1], "set", &set, NULL);
	g_test_message ("the overloaded one is %.1f mm shorter for good", 1e3 * set);
	g_assert_cmpfloat (set, >, 0.01);
	g_assert_nonnull (look_of (drawn));
	g_object_get (springs[1], "tired", &tired, NULL);
	g_assert_cmpfloat (tired, >=, 0.0);
	/* with a leaf and with a torsion spring nothing goes wrong either */
	g_object_set (springs[0], "kind", "leaf", "width", 0.05f, "wire", 0.005f, "reach", 0.4f, NULL);
	g_object_set (springs[1], "kind", "torsion", "from-y", 0.0f, "from-x", 1.0f, NULL);
	run (world, 0.5);
	g_assert_cmpint (lrg_soft_spring_get_kind (lrg_spring_component_get_spring (springs[0])), ==, LRG_SOFT_SPRING_LEAF);
	g_assert_cmpint (lrg_soft_spring_get_kind (lrg_spring_component_get_spring (springs[1])), ==, LRG_SOFT_SPRING_TORSION);
}

/* A cushion falls on the floor, takes its entity with it and bears a crate. */
static void
test_cushion (void)
{
	g_autoptr(LrgWorld3D) world = new_world ();
	LrgSoftBodyComponent *body = lrg_soft_body_component_new ();
	LrgSoftBodyComponent *seat = lrg_soft_body_component_new ();
	LrgEntity3D          *cushion, *crate, *chair;
	gfloat                low[3], high[3];
	gdouble               before;

	switch_on ("soft");
	(void) add_box (world, "floor", 0.0, 5.0, 0.5, 5.0, 0.0, -0.5, 0.0);
	cushion = add_part (world, NULL, "cushion", body, 0.0, 0.5, 0.0);
	g_object_set (body, "material", "soft-foam", "size-y", 0.2f, NULL);
	run (world, 2.0);
	g_assert_cmpfloat_with_epsilon (height_of (cushion), 0.1, 0.005);
	g_assert_nonnull (look_of (cushion));
	crate = add_box (world, "crate", 5.0, 0.1, 0.1, 0.1, 0.0, 0.32, 0.0);
	run (world, 3.0);
	g_test_message ("the crate stands at %.3f m on a cushion of 0.2 m", height_of (crate) - 0.1);
	g_assert_cmpfloat (height_of (crate), <, 0.30);
	g_assert_cmpfloat (height_of (crate), >, 0.12);
	g_assert_true (lrg_mesh_data_get_bounds (look_of (cushion), low, high));
	g_assert_cmpfloat (high[1] - low[1], <, 0.23);
	g_assert_cmpfloat (high[1] - low[1], >, 0.12);
	/* put elsewhere by the game it is there */
	{
		const gfloat there[3] = { 3.0f, 1.0f, 0.0f };

		lrg_entity3d_set_position (cushion, there);
	}
	run (world, 2.0);
	{
		gfloat at[3];

		lrg_entity3d_get_world_position (cushion, at);
		g_assert_cmpfloat_with_epsilon (at[0], 3.0, 0.02);
		g_assert_cmpfloat_with_epsilon (at[1], 0.1, 0.01);
	}
	/* and one that is held goes with what holds it */
	chair = add_part (world, NULL, "chair", seat, -2.0, 1.0, 0.0);
	g_object_set (seat, "held", "bottom", "size-y", 0.2f, NULL);
	run (world, 0.5);
	before = height_of (chair);
	g_assert_cmpfloat (before, ==, 1.0);
	{
		const gfloat there[3] = { -2.0f, 1.1f, 0.0f };

		lrg_entity3d_set_position (chair, there);
	}
	run (world, 1.0);
	g_assert_true (lrg_soft_thing_get_bounds (LRG_SOFT_THING (lrg_soft_body_component_get_body (seat)), low, high));
	g_assert_cmpfloat_with_epsilon (high[1], 1.2, 0.01);
}

/* What is made in code goes into the world the components share, and materials without a name
 * and new ones in the place of old ones work for all three. */
static void
test_shared (void)
{
	g_autoptr(LrgWorld3D)    world = new_world ();
	g_autoptr(LrgStuff)      jelly = soft_stuff (1000.0, 3e4, 0.45, 0.2);
	g_autoptr(LrgStuff)      brass = soft_stuff (8500.0, 1e11, 0.34, 0.01);
	g_autoptr(LrgSoftBody)   ball = lrg_soft_body_new_ball (jelly, 0.05, 0.0);
	LrgSoftReport           *kept;
	LrgSoftBodyComponent    *body = lrg_soft_body_component_new ();
	LrgSpringComponent      *spring = lrg_spring_component_new ();
	LrgEntity3D             *crate, *block;
	LrgSoftWorld            *shared;
	LrgSoftReport            report;
	LrgSoftBody             *first;
	gfloat                   rate[2], m[16];

	switch_on ("soft");
	shared = lrg_soft_world_get_for_level (world);
	g_assert_true (shared == lrg_soft_world_get_for_level (world));
	g_assert_true (lrg_soft_world_get_physics (shared) == lrg_world3d_get_physics (world));
	(void) add_box (world, "floor", 0.0, 5.0, 0.5, 5.0, 0.0, -0.5, 0.0);
	block = add_part (world, NULL, "block", body, 0.0, 0.1, 0.0);
	g_object_set (body, "size-x", 0.4f, "size-y", 0.2f, "size-z", 0.4f, NULL);
	lrg_soft_body_component_set_stuff (body, jelly);
	crate = add_box (world, "crate", 2.0, 0.1, 0.1, 0.1, 2.0, 0.4, 0.0);
	(void) add_part (world, crate, "spring", spring, 0.0, -0.1, 0.0);
	g_object_set (spring, "to-x", 2.0f, "to-y", 0.0f, "guided", TRUE, NULL);
	run (world, 0.2);
	g_object_get (spring, "rate", &rate[0], NULL);
	lrg_spring_component_set_stuff (spring, brass);
	soft_matrix (0.0, 0.4, 0.0, m);
	lrg_soft_body_place (ball, m);
	lrg_soft_world_add (shared, LRG_SOFT_THING (ball));
	g_assert_cmpuint (lrg_soft_world_get_n_things (shared), ==, 2);
	run (world, 2.0);
	g_object_get (spring, "rate", &rate[1], NULL);
	g_assert_cmpfloat (rate[1], <, 0.7f * rate[0]);
	/* it fell on the block, and lies there */
	lrg_soft_body_get_place (ball, m);
	g_assert_cmpfloat (m[13], >, 0.2f);
	g_assert_cmpfloat (m[13], <, 0.26f);
	lrg_soft_world_get_report (shared, &report);
	kept = lrg_soft_report_copy (&report);
	g_assert_cmpuint (kept->n_touches, ==, report.n_touches);
	lrg_soft_report_free (kept);
	first = lrg_soft_body_component_get_body (body);
	g_assert_nonnull (first);
	g_object_add_weak_pointer (G_OBJECT (first), (gpointer *) &first);
	lrg_soft_body_component_repair (body);
	g_assert_null (first);
	lrg_spring_component_repair (spring);
	g_assert_null (lrg_spring_component_get_spring (spring));
	run (world, 0.1);
	g_assert_nonnull (lrg_soft_body_component_get_body (body));
	g_assert_nonnull (lrg_spring_component_get_spring (spring));
	/* switched off at work, all of it is gone; the ball is the game's */
	switch_on ("");
	run (world, 0.1);
	g_assert_null (lrg_soft_body_component_get_body (body));
	g_assert_null (lrg_spring_component_get_spring (spring));
	g_assert_cmpuint (lrg_soft_world_get_n_things (shared), ==, 1);
	g_assert_cmpfloat (height_of (block), >, 0.0);
}

/* The mesh of the renderer, with what else it has; one with a hole is refused, once. */
static void
test_mesh (void)
{
	g_autoptr(LrgWorld3D)  world = new_world ();
	LrgSoftBodyComponent  *body = lrg_soft_body_component_new ();
	LrgSoftBodyComponent  *open = lrg_soft_body_component_new ();
	const gfloat           half[3] = { 0.15f, 0.1f, 0.15f };
	g_autoptr(LrgStuff)    stuff = soft_stuff (1000.0, 1e5, 0.4, 0.2);
	g_autoptr(LrgSoftBody) made = lrg_soft_body_new_box (stuff, half, 0.05);
	g_autoptr(LrgMeshData) mesh = lrg_mesh_data_new ();
	g_autofree gfloat     *uvs = NULL;
	const gfloat          *points;
	const guint32         *faces;
	LrgEntity3D           *thing, *holed;
	guint                  n, n_faces, i;
	gsize                  n_uvs;

	switch_on ("soft");
	points = lrg_soft_thing_get_points (LRG_SOFT_THING (made), &n);
	faces = lrg_soft_body_get_triangles (made, &n_faces);
	uvs = g_new (gfloat, 2 * n / 3);
	for (i = 0; i < 2 * n / 3; i++)
		uvs[i] = 0.01f * (gfloat) i;
	g_assert_true (lrg_mesh_data_set_positions (mesh, points, n));
	g_assert_true (lrg_mesh_data_set_indices (mesh, faces, n_faces));
	g_assert_true (lrg_mesh_data_set_uvs (mesh, uvs, 2 * n / 3));
	thing = add_part (world, NULL, "jelly", body, 0.0, 1.0, 0.0);
	lrg_mesh_renderer_component_set_mesh_data (LRG_MESH_RENDERER_COMPONENT (lrg_entity3d_get_component (thing, LRG_TYPE_MESH_RENDERER_COMPONENT)), mesh);
	g_object_set (body, "shape", "mesh", NULL);
	run (world, 0.3);
	g_assert_nonnull (lrg_soft_body_component_get_body (body));
	g_assert_cmpfloat_with_epsilon (height_of (thing), 1.0 - 0.5 * 9.81 * 0.09, 0.03);
	g_assert_cmpmem (lrg_mesh_data_get_uvs (look_of (thing), &n_uvs), 2 * n / 3 * sizeof (gfloat), uvs, 2 * n / 3 * sizeof (gfloat));
	g_assert_true (lrg_mesh_data_set_indices (mesh, faces, n_faces - 3));
	holed = add_part (world, NULL, "holed", open, 2.0, 1.0, 0.0);
	lrg_mesh_renderer_component_set_mesh_data (LRG_MESH_RENDERER_COMPONENT (lrg_entity3d_get_component (holed, LRG_TYPE_MESH_RENDERER_COMPONENT)), mesh);
	g_object_set (open, "shape", "mesh", NULL);
	g_test_expect_message ("Libregnum-World3D", G_LOG_LEVEL_WARNING, "*holed*cannot be a soft body*");
	run (world, 0.3);
	g_test_assert_expected_messages ();
	g_assert_null (lrg_soft_body_component_get_body (open));
}

/* What it lies on decides whether it slides: by the pair of their materials. */
static void
test_friction (void)
{
	static const gchar *const floors[2] = { "ptfe", "concrete" };
	gdouble                   gone[2];
	guint                     i;

	switch_on ("soft");
	for (i = 0; i < 2; i++)
	{
		g_autoptr(LrgWorld3D) world = new_world ();
		LrgSoftBodyComponent *body = lrg_soft_body_component_new ();
		LrgWeightComponent   *says = lrg_weight_component_new (NULL);
		LrgEntity3D          *floor = add_box (world, "floor", 0.0, 5.0, 0.5, 5.0, 0.0, -0.5, 0.0);
		LrgEntity3D          *block;
		gfloat                slope[3] = { -9.81f * 0.3f, -9.81f, 0.0f };
		gfloat                at[3];

		g_object_set (says, "made-of", floors[i], NULL);
		give (floor, says);
		(void) lrg_dynamics_world_set_gravity (lrg_world3d_get_physics (world), slope, NULL);
		block = add_part (world, NULL, "block", body, 0.0, 0.1, 0.0);
		g_object_set (body, "material", "rubber", "size-x", 0.2f, "size-y", 0.2f, "size-z", 0.2f, "cell", 0.05f, NULL);
		run (world, 1.0);
		lrg_entity3d_get_world_position (block, at);
		gone[i] = -at[0];
	}
	g_test_message ("a block of rubber on a slope of 0.3 went %.3f m on PTFE and %.3f m on concrete in a second", gone[0], gone[1]);
	g_assert_cmpfloat (gone[0], >, 0.1);
	g_assert_cmpfloat (gone[1], <, 0.02);
}

/* Wet it slides where it lay dry: on a slope between what its pair says of both. */
static void
test_wet_friction (void)
{
	LrgSubstanceLibrary        *library = lrg_substance_library_get_default ();
	LrgSubstance               *rubber = lrg_substance_library_get (library, "rubber", NULL);
	LrgSubstance               *concrete = lrg_substance_library_get (library, "concrete", NULL);
	g_autoptr(LrgSubstancePair) pair = lrg_substance_library_get_pair (library, rubber, concrete);
	gdouble                     says[2], gone[2];
	guint                       i;

	g_assert_nonnull (pair);
	switch_on ("soft");
	for (i = 0; i < 2; i++)
		says[i] = lrg_substance_pair_get_friction_at_rest (pair, i, 293.0);
	g_assert_cmpfloat (says[1], <, 0.9 * says[0]);
	for (i = 0; i < 2; i++)
	{
		g_autoptr(LrgWorld3D) world = new_world ();
		LrgSoftBodyComponent *body = lrg_soft_body_component_new ();
		LrgWeightComponent   *made = lrg_weight_component_new (NULL);
		LrgEntity3D          *floor = add_box (world, "floor", 0.0, 9.0, 0.5, 9.0, 0.0, -0.5, 0.0);
		LrgEntity3D          *block;
		const gfloat          slope[3] = { -9.81f * (gfloat) (0.5 * (says[0] + says[1])), -9.81f, 0.0f };
		gfloat                at[3], from;

		g_object_set (made, "made-of", "concrete", NULL);
		give (floor, made);
		/* low and wide: it is not to fall over */
		block = add_part (world, NULL, "block", body, 0.0, 0.05, 0.0);
		g_object_set (body, "material", "rubber", "size-x", 0.4f, "size-y", 0.1f, "size-z", 0.4f, "cell", 0.05f, NULL);
		run (world, 0.3);
		lrg_entity3d_get_world_position (block, at);
		from = at[0];
		/* it has touched dry already */
		lrg_soft_thing_set_state (LRG_SOFT_THING (lrg_soft_body_component_get_body (body)), 293.0, i);
		(void) lrg_dynamics_world_set_gravity (lrg_world3d_get_physics (world), slope, NULL);
		run (world, 1.0);
		lrg_entity3d_get_world_position (block, at);
		gone[i] = from - at[0];
	}
	g_test_message ("on a slope between %.2f and %.2f it goes %.3f m dry and %.3f m wet in a second", says[1], says[0], gone[0], gone[1]);
	g_assert_cmpfloat (gone[1], >, 0.1);
	g_assert_cmpfloat (gone[0], <, 0.3 * gone[1]);
}

typedef struct
{
	LrgWorld3D           *world;
	LrgRodComponent      *rod;
	LrgSpringComponent   *spring;
	LrgSoftBodyComponent *body;
	LrgEntity3D          *crate, *ball;
} Room;

/* a rod out of a wall, a crate on a spring, a ball of foam on the floor */
static void
furnish (Room *room)
{
	LrgEntity3D *wall;

	room->world = new_world ();
	(void) add_box (room->world, "floor", 0.0, 5.0, 0.5, 5.0, 0.0, -0.5, 0.0);
	wall = add_box (room->world, "wall", 0.0, 0.1, 1.0, 1.0, -3.0, 1.0, 0.0);
	room->crate = add_box (room->world, "crate", 60.0, 0.1, 0.1, 0.1, 2.0, 0.4, 0.0);
	room->rod = lrg_rod_component_new ();
	(void) add_part (room->world, wall, "rod", room->rod, 0.1, 0.5, 0.0);
	g_object_set (room->rod, "to-x", 0.5f, "to-y", 0.0f, "radius", 0.002f, NULL);
	room->spring = lrg_spring_component_new ();
	(void) add_part (room->world, room->crate, "spring", room->spring, 0.0, -0.1, 0.0);
	g_object_set (room->spring, "to-x", 2.0f, "to-y", 0.0f, "wire", 0.004f, "width", 0.04f, "turns", 10.0f, "guided", TRUE, NULL);
	room->body = lrg_soft_body_component_new ();
	room->ball = add_part (room->world, NULL, "ball", room->body, 0.0, 0.15, 0.0);
	g_object_set (room->body, "material", "soft-foam", "shape", "ball", "size-x", 0.3f, NULL);
}

static void
hit_the_rod (Room   *room,
             gdouble strength)
{
	/* on the 3 g of its last node, enough to bend it for good and not to break it: with 0.6 N s it broke
	 * at the wall and flew off, and that two levels threw it alike was all that was asked */
	const gfloat hit[3] = { 0.0f, (gfloat) -strength, 0.0f };

	g_assert_true (lrg_soft_thing_push (LRG_SOFT_THING (lrg_rod_component_get_rods (room->rod)), 16, hit));
}

static void
compare (Room *one,
         Room *other,
         gdouble within)
{
	const gfloat *a = lrg_soft_thing_get_points (LRG_SOFT_THING (lrg_rod_component_get_rods (one->rod)), NULL);
	guint         n, i;
	const gfloat *b = lrg_soft_thing_get_points (LRG_SOFT_THING (lrg_rod_component_get_rods (other->rod)), &n);
	gfloat        sets[2];
	gfloat        at[2][3];

	for (i = 0; i < n; i++)
		g_assert_cmpfloat_with_epsilon (a[i], b[i], within);
	g_object_get (one->spring, "set", &sets[0], NULL);
	g_object_get (other->spring, "set", &sets[1], NULL);
	g_assert_cmpfloat_with_epsilon (sets[0], sets[1], within);
	lrg_entity3d_get_world_position (one->ball, at[0]);
	lrg_entity3d_get_world_position (other->ball, at[1]);
	for (i = 0; i < 3; i++)
		g_assert_cmpfloat_with_epsilon (at[0][i], at[1][i], within);
}

/* What was saved goes on from there. */
static void
test_saved (void)
{
	g_autoptr(LrgSaveContext) out = lrg_save_context_new_for_save ();
	g_autoptr(LrgSaveContext) in = NULL;
	g_autoptr(GError)         error = NULL;
	g_autofree gchar         *text = NULL;
	Room                      first, second;
	guint                     i;

	switch_on ("soft");
	furnish (&first);
	furnish (&second);
	run (first.world, 0.5);
	hit_the_rod (&first, 0.2);
	{
		const gfloat along[3] = { 1.0f, 0.0f, 0.0f };

		lrg_soft_body_set_velocity (lrg_soft_body_component_get_body (first.body), along, NULL);
	}
	run (first.world, 3.0);
	{
		LrgComponent *const from[3] = { LRG_COMPONENT (first.rod), LRG_COMPONENT (first.spring), LRG_COMPONENT (first.body) };
		LrgComponent *const to[3] = { LRG_COMPONENT (second.rod), LRG_COMPONENT (second.spring), LRG_COMPONENT (second.body) };
		static const gchar *const names[3] = { "a", "b", "c" };

		for (i = 0; i < 3; i++)
		{
			g_assert_cmpstr (lrg_saveable_get_save_id (LRG_SAVEABLE (from[i])), !=, NULL);
			lrg_save_context_begin_section (out, names[i]);
			g_assert_true (lrg_saveable_save (LRG_SAVEABLE (from[i]), out, &error));
			g_assert_no_error (error);
			lrg_save_context_end_section (out);
		}
		text = lrg_save_context_to_string (out, &error);
		g_assert_no_error (error);
		in = lrg_save_context_new_for_load (text, &error);
		g_assert_no_error (error);
		/* before the level has made them, as games do */
		for (i = 0; i < 3; i++)
		{
			g_assert_true (lrg_save_context_enter_section (in, names[i]));
			g_assert_true (lrg_saveable_load (LRG_SAVEABLE (to[i]), in, &error));
			lrg_save_context_leave_section (in);
		}
	}
	run (first.world, FRAME);
	run (second.world, FRAME);
	compare (&first, &second, 1e-4);
	g_object_unref (first.world);
	g_object_unref (second.world);
}

/* Switched off, carried elsewhere with what they are on, and switched on again: they are there, as
 * they were, and nothing is thrown back to where it was. */
static void
test_moved_away (void)
{
	Room          room;
	LrgComponent *parts[3];
	LrgEntity3D  *wall;
	const gfloat *points;
	const gfloat  there[3] = { -3.0f, 1.0f, 4.0f }, ball_there[3] = { 0.5f, 0.15f, 3.0f }, crate_there[3] = { 3.0f, 0.4f, 1.0f };
	gfloat        at[3], before[3];
	guint         i, n;

	switch_on ("soft");
	furnish (&room);
	run (room.world, 1.5);
	parts[0] = LRG_COMPONENT (room.rod);
	parts[1] = LRG_COMPONENT (room.spring);
	parts[2] = LRG_COMPONENT (room.body);
	points = lrg_soft_thing_get_points (LRG_SOFT_THING (lrg_rod_component_get_rods (room.rod)), &n);
	memcpy (before, points + n - 3, sizeof before);
	for (i = 0; i < 3; i++)
		lrg_component_set_enabled (parts[i], FALSE);
	run (room.world, 0.1);
	wall = lrg_entity3d_get_parent (lrg_component_get_entity (parts[0]));
	lrg_entity3d_set_position (wall, there);
	lrg_entity3d_set_position (room.ball, ball_there);
	lrg_entity3d_set_position (room.crate, crate_there);
	run (room.world, 0.1);
	for (i = 0; i < 3; i++)
		lrg_component_set_enabled (parts[i], TRUE);
	run (room.world, 0.5);
	lrg_entity3d_get_world_position (room.ball, at);
	g_test_message ("the ball lies at %.3f %.3f %.3f", at[0], at[1], at[2]);
	g_assert_cmpfloat_with_epsilon (at[0], ball_there[0], 0.03);
	g_assert_cmpfloat_with_epsilon (at[2], ball_there[2], 0.03);
	g_assert_cmpfloat_with_epsilon (at[1], 0.15, 0.05);
	points = lrg_soft_thing_get_points (LRG_SOFT_THING (lrg_rod_component_get_rods (room.rod)), &n);
	for (i = 0; i < n; i += 3)
		g_assert_true (isfinite (points[i]) && points[i + 2] > 3.9f && points[i + 2] < 4.1f);
	g_assert_cmpfloat_with_epsilon (points[n - 3], before[0], 0.01);
	g_assert_cmpfloat_with_epsilon (points[n - 2], before[1], 0.01);
	g_assert_cmpfloat_with_epsilon (points[n - 1], before[2] + 4.0f, 0.01);
	g_object_unref (room.world);
}

/* A host that began anew, and things that are not there yet as the host tells of them. */
static void
test_net_again (void)
{
	Room                  host, guest;
	g_autoptr(LrgSoftNet) here = NULL;
	g_autoptr(LrgSoftNet) there = NULL;
	g_autoptr(GBytes)     all = NULL;
	g_autoptr(GBytes)     news = NULL;
	g_autoptr(GError)     error = NULL;

	switch_on ("soft");
	furnish (&host);
	furnish (&guest);
	here = lrg_soft_net_new (host.world, TRUE);
	there = lrg_soft_net_new (guest.world, FALSE);
	run (host.world, 1.0);
	hit_the_rod (&host, 0.2);
	run (host.world, 2.0);
	/* the guest has the rod switched off: it waits for that, and asks no more */
	lrg_component_set_enabled (LRG_COMPONENT (guest.rod), FALSE);
	run (guest.world, 0.5);
	all = lrg_soft_net_make_state (here);
	g_assert_true (lrg_soft_net_apply (there, all, &error));
	g_assert_no_error (error);
	g_assert_false (lrg_soft_net_needs_state (there));
	run (guest.world, 0.5);
	g_assert_false (lrg_soft_net_needs_state (there));
	lrg_component_set_enabled (LRG_COMPONENT (guest.rod), TRUE);
	run (guest.world, 2.0);
	run (host.world, 2.0);
	compare (&host, &guest, 0.004);
	/* another host, whose numbers begin from 1 again */
	g_clear_object (&here);
	here = lrg_soft_net_new (host.world, TRUE);
	g_clear_pointer (&news, g_bytes_unref);
	news = lrg_soft_net_take_events (here);
	hit_the_rod (&host, 0.3);
	run (host.world, 2.0);
	g_clear_pointer (&news, g_bytes_unref);
	news = lrg_soft_net_take_events (here);
	g_assert_nonnull (news);
	g_assert_true (lrg_soft_net_apply (there, news, &error));
	g_assert_no_error (error);
	g_assert_true (lrg_soft_net_needs_state (there));
	g_clear_pointer (&all, g_bytes_unref);
	all = lrg_soft_net_make_state (here);
	g_assert_true (lrg_soft_net_apply (there, all, &error));
	g_assert_false (lrg_soft_net_needs_state (there));
	run (guest.world, 1.5);
	run (host.world, 1.5);
	compare (&host, &guest, 0.004);
	/* and it goes on from there */
	hit_the_rod (&host, 0.4);
	run (host.world, 2.0);
	g_clear_pointer (&news, g_bytes_unref);
	news = lrg_soft_net_take_events (here);
	g_assert_nonnull (news);
	g_assert_true (lrg_soft_net_apply (there, news, &error));
	g_assert_false (lrg_soft_net_needs_state (there));
	g_object_unref (host.world);
	g_object_unref (guest.world);
}

/* The host bends, the guest shows it; by itself nothing stays bent there. */
/* What tears is for the host to say: the same ball goes into the jelly of the host, and lies on
 * that of a guest until it is told. */
static void
test_net_tears (void)
{
	guint guest;

	switch_on ("soft");
	for (guest = 0; guest < 2; guest++)
	{
		g_autoptr(LrgWorld3D)      world = new_world ();
		LrgSoftBodyComponent      *jelly = lrg_soft_body_component_new ();
		g_autoptr(LrgPhysicsShape) shape = lrg_physics_shape_new_sphere (0.02f);
		g_autoptr(LrgSoftNet)      net = NULL;
		LrgDynamicsWorld          *physics;
		const gfloat               at[3] = { 0.003f, 0.125f, 0.002f }, fast[3] = { 0.0f, -3.0f, 0.0f };
		guint                      ball, n;

		(void) add_box (world, "floor", 0.0, 5.0, 0.5, 5.0, 0.0, -0.5, 0.0);
		(void) add_part (world, NULL, "jelly", jelly, 0.0, 0.05, 0.0);
		g_object_set (jelly, "material", "jelly", "shape", "box", "size-x", 0.14f, "size-y", 0.1f, "size-z", 0.14f, "tears", TRUE, NULL);
		net = lrg_soft_net_new (world, guest == 0);
		run (world, 0.3);
		physics = lrg_world3d_get_physics (world);
		g_assert_true (lrg_dynamics_world_add_body (physics, shape, LRG_DYNAMICS_BODY_DYNAMIC, 0.26f, at, NULL, &ball, NULL));
		g_assert_true (lrg_dynamics_world_set_linear_velocity (physics, ball, fast, NULL));
		run (world, 0.5);
		n = lrg_soft_body_get_n_channels (lrg_soft_body_component_get_body (jelly));
		if (guest)
			g_assert_cmpuint (n, ==, 0);
		else
			g_assert_cmpuint (n, >, 0);
	}
}

/* Things that change parents or are switched off with their entity, in the middle of a run: they go
 * on, and nothing is left behind in the level. */
static void
test_other_parents (void)
{
	Room         room;
	LrgEntity3D *spare = lrg_entity3d_new_with_name ("spare"), *rod;
	guint        i, n, things;
	const gfloat *points;

	switch_on ("soft");
	furnish (&room);
	lrg_world3d_add_entity (room.world, spare);
	run (room.world, 0.3);
	things = lrg_soft_world_get_n_things (lrg_soft_world_get_for_level (room.world));
	rod = lrg_component_get_entity (LRG_COMPONENT (room.rod));
	for (i = 0; i < 6; i++)
	{
		g_assert_true (lrg_entity3d_set_parent (rod, i % 2 == 0 ? spare : lrg_world3d_find_by_name (room.world, "wall"), TRUE));
		lrg_entity3d_set_active (room.ball, i % 2 != 0);
		run (room.world, 0.1);
		points = lrg_soft_thing_get_points (LRG_SOFT_THING (lrg_rod_component_get_rods (room.rod)), &n);
		for (; n > 0; n--)
			g_assert_true (isfinite (points[n - 1]));
	}
	g_assert_cmpuint (lrg_soft_world_get_n_things (lrg_soft_world_get_for_level (room.world)), ==, things);
	g_object_unref (spare);
	g_object_unref (room.world);
}

static void
test_net (void)
{
	Room                  host, guest;
	g_autoptr(LrgSoftNet) here = NULL;
	g_autoptr(LrgSoftNet) there = NULL;
	g_autoptr(GBytes)     all = NULL;
	g_autoptr(GBytes)     news = NULL;
	g_autoptr(GError)     error = NULL;
	gfloat                set, load;
	gsize                 size;
	guint                 i;

	switch_on ("soft");
	furnish (&host);
	furnish (&guest);
	here = lrg_soft_net_new (host.world, TRUE);
	there = lrg_soft_net_new (guest.world, FALSE);
	g_assert_true (lrg_soft_net_is_host (here));
	g_assert_false (lrg_soft_net_is_host (there));
	g_assert_true (lrg_soft_net_needs_state (there));
	run (guest.world, 1.0);
	/* a guest's spring is as long as before, whatever stands on it */
	g_object_get (guest.spring, "set", &set, NULL);
	g_assert_cmpfloat (set, ==, 0.0f);
	run (host.world, 1.0);
	all = lrg_soft_net_make_state (here);
	g_assert_true (lrg_soft_net_apply (there, all, &error));
	g_assert_no_error (error);
	g_assert_false (lrg_soft_net_needs_state (there));
	/* that is told, and then there is no news until something happens */
	news = lrg_soft_net_take_events (here);
	g_assert_nonnull (news);
	g_assert_true (lrg_soft_net_apply (there, news, &error));
	g_clear_pointer (&news, g_bytes_unref);
	g_assert_null (lrg_soft_net_take_events (here));
	hit_the_rod (&host, 0.2);
	run (host.world, 3.0);
	run (guest.world, 3.0);
	g_object_get (host.rod, "load", &load, NULL);
	g_assert_cmpuint (lrg_soft_rods_get_n_strands (lrg_rod_component_get_rods (host.rod)), ==, 1);
	news = lrg_soft_net_take_events (here);
	g_assert_nonnull (news);
	g_test_message ("a bent rod is told in %u bytes, a state of three things in %u", (guint) g_bytes_get_size (news), (guint) g_bytes_get_size (all));
	g_assert_true (lrg_soft_net_apply (there, news, &error));
	run (guest.world, 2.0);
	run (host.world, 2.0);
	compare (&host, &guest, 0.004);
	/* an old one changes nothing, one that is lost is noticed */
	g_assert_true (lrg_soft_net_apply (there, all, &error));
	compare (&host, &guest, 0.004);
	hit_the_rod (&host, 0.3);
	run (host.world, 1.0);
	g_clear_pointer (&news, g_bytes_unref);
	news = lrg_soft_net_take_events (here);
	g_assert_nonnull (news);
	hit_the_rod (&host, 0.4);
	run (host.world, 1.0);
	g_clear_pointer (&news, g_bytes_unref);
	news = lrg_soft_net_take_events (here);
	g_assert_nonnull (news);
	g_assert_true (lrg_soft_net_apply (there, news, &error));
	g_assert_true (lrg_soft_net_needs_state (there));
	/* nothing is believed */
	{
		const guint8 *data = g_bytes_get_data (all, &size);

		for (i = 0; i < 400; i++)
		{
			g_autofree guint8 *bad = g_memdup2 (data, size);
			g_autoptr(GBytes)  some = NULL;
			const gsize        cut = i % 2 == 0 ? size : (gsize) g_test_rand_int_range (0, (gint) size);

			bad[g_test_rand_int_range (0, (gint) size)] ^= (guint8) g_test_rand_int_range (1, 256);
			some = g_bytes_new (bad, cut);
			g_clear_error (&error);
			if (!lrg_soft_net_apply (there, some, &error))
				g_assert_nonnull (error);
		}
	}
	run (guest.world, 0.1);
	g_object_unref (host.world);
	g_object_unref (guest.world);
}

/* Every property keeps what it is given, whatever the order. */
static void
test_types (void)
{
	static const gchar *const names[] = { "rod3d", "spring3d", "softbody3d" };
	guint                     n;

	for (n = 0; n < G_N_ELEMENTS (names); n++)
	{
		g_autoptr(LrgRegistry)  registry = lrg_registry_new ();
		g_autoptr(GObject)      part = NULL;
		g_autofree GParamSpec **specs = NULL;
		GType                   type;
		guint                   n_specs, i;

		lrg_registry_register_builtin (registry);
		type = lrg_registry_lookup (registry, names[n]);
		g_assert_cmpuint (type, !=, G_TYPE_INVALID);
		part = g_object_new (type, NULL);
		specs = g_object_class_list_properties (G_OBJECT_GET_CLASS (part), &n_specs);
		for (i = 0; i < n_specs; i++)
		{
			g_auto(GValue) value = G_VALUE_INIT;
			g_auto(GValue) again = G_VALUE_INIT;

			if (specs[i]->owner_type != type)
				continue;
			g_value_init (&value, specs[i]->value_type);
			g_value_init (&again, specs[i]->value_type);
			if ((specs[i]->flags & G_PARAM_WRITABLE) == 0)
			{
				g_object_get_property (part, specs[i]->name, &again);
				continue;
			}
			if (G_VALUE_HOLDS_FLOAT (&value))
				g_value_set_float (&value, MAX (G_PARAM_SPEC_FLOAT (specs[i])->minimum, 0.75f));
			else if (G_VALUE_HOLDS_UINT (&value))
				g_value_set_uint (&value, 3);
			else if (G_VALUE_HOLDS_BOOLEAN (&value))
				g_value_set_boolean (&value, i % 2 == 0);
			else
				g_value_set_string (&value, "something");
			g_object_set_property (part, specs[i]->name, &value);
			g_object_get_property (part, specs[i]->name, &again);
			g_assert_cmpint (g_param_values_cmp (specs[i], &value, &again), ==, 0);
		}
	}
}

int
main (int    argc,
      char **argv)
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/soft-level/off", test_off);
	g_test_add_func ("/soft-level/rod", test_rod);
	g_test_add_func ("/soft-level/tuft", test_tuft);
	g_test_add_func ("/soft-level/spring", test_spring);
	g_test_add_func ("/soft-level/cushion", test_cushion);
	g_test_add_func ("/soft-level/shared", test_shared);
	g_test_add_func ("/soft-level/mesh", test_mesh);
	g_test_add_func ("/soft-level/friction", test_friction);
	g_test_add_func ("/soft-level/wet-friction", test_wet_friction);
	g_test_add_func ("/soft-level/moved-away", test_moved_away);
	g_test_add_func ("/soft-level/saved", test_saved);
	g_test_add_func ("/soft-level/net", test_net);
	g_test_add_func ("/soft-level/net-again", test_net_again);
	g_test_add_func ("/soft-level/net-tears", test_net_tears);
	g_test_add_func ("/soft-level/other-parents", test_other_parents);
	g_test_add_func ("/soft-level/types", test_types);
	return g_test_run ();
}
