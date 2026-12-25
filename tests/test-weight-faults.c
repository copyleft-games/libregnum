/* test-weight-faults.c
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What goes wrong with weight when nobody looks: heavy things on light ones, heaps,
 * tanks that are filled while they move, dents, materials that are edited while
 * the game runs.
 */

#include <glib/gstdio.h>
#include <libregnum.h>

#include "lrg-physics-check.h"

#define G 9.81

#define near(a, b, room) g_assert_cmpfloat (fabs ((gdouble) (a) - (gdouble) (b)), <=, (room))

static void
say (const gchar *parts)
{
	g_assert_true (lrg_substance_parts_set_text (lrg_substance_parts_get_default (), parts, NULL));
}

static LrgWorld3D *
new_place (gfloat step)
{
	LrgWorld3D *world = lrg_world3d_new ();

	lrg_world3d_ensure_physics (world);
	lrg_world3d_set_fixed_step (world, step);
	return world;
}

static LrgEntity3D *
add_box (LrgWorld3D          *world,
         const gchar         *made_of,
         gdouble              x,
         gdouble              y,
         gdouble              z,
         gdouble              half,
         LrgDynamicsBodyKind  kind)
{
	g_autoptr(LrgColliderComponent3D) box = lrg_collider_component3d_new_box ((gfloat) half, (gfloat) (kind == LRG_DYNAMICS_BODY_STATIC ? 0.5 : half), (gfloat) half);
	g_autoptr(LrgRigidBodyComponent)  body = lrg_rigid_body_component_new (kind);
	g_autoptr(LrgWeightComponent)     weight = lrg_weight_component_new (made_of);
	LrgEntity3D                      *entity = lrg_entity3d_new ();
	const gfloat                      at[3] = { (gfloat) x, (gfloat) y, (gfloat) z };

	lrg_entity3d_add_component (entity, LRG_COMPONENT (box));
	lrg_entity3d_add_component (entity, LRG_COMPONENT (body));
	lrg_entity3d_add_component (entity, LRG_COMPONENT (weight));
	lrg_entity3d_set_position (entity, at);
	lrg_world3d_add_entity (world, entity);
	g_object_unref (entity);          /* the world has it */
	return entity;
}

static guint
body_of (LrgEntity3D *entity)
{
	return lrg_rigid_body_component_get_body_id (LRG_RIGID_BODY_COMPONENT (lrg_entity3d_get_component (entity, LRG_TYPE_RIGID_BODY_COMPONENT)));
}

static LrgWeightComponent *
weight_of (LrgEntity3D *entity)
{
	return LRG_WEIGHT_COMPONENT (lrg_entity3d_get_component (entity, LRG_TYPE_WEIGHT_COMPONENT));
}

static gdouble
mass_of (LrgWorld3D  *world,
         LrgEntity3D *entity)
{
	return lrg_dynamics_world_get_mass (lrg_world3d_get_physics (world), body_of (entity));
}

static void
run (LrgWorld3D *world,
     gdouble     seconds)
{
	const gfloat step = lrg_world3d_get_fixed_step (world);
	guint        i;

	for (i = 0; i < (guint) (seconds / step + 0.5); i++)
		lrg_world3d_step (world, step);
}

/* kg by which the floor is pressed */
static gdouble
floor_bears (LrgWorld3D *world,
             guint       floor)
{
	LrgDynamicsWorld *physics = lrg_world3d_get_physics (world);
	gdouble           sum = 0.0;
	guint             i;

	for (i = 0; i < lrg_dynamics_world_get_contact_count (physics); i++)
	{
		LrgDynamicsContact contact;

		g_assert_true (lrg_dynamics_world_get_contact_info (physics, i, &contact, NULL));
		if (contact.body_a == floor || contact.body_b == floor)
			sum += contact.normal_impulse;
	}
	return sum / lrg_world3d_get_fixed_step (world) / G;
}

/* --- heavy on light, light on heavy, high --- */

static void
test_stacks (void)
{
	static const struct
	{
		const gchar *low;
		const gchar *high;
		guint        n;
		gdouble      half;
		const gchar *what;
	} stacks[] = {
		{ "cardboard 4 mm", "mild-steel", 2, 0.25, "A tonne of steel on an empty cardboard box: the floor bears" },
		{ "mild-steel", "cardboard 4 mm", 2, 0.25, "The box on the steel" },
		{ "polystyrene-foam", "mild-steel", 6, 0.15, "Three blocks of steel with foam under each" },
		{ "pine", "pine", 10, 0.1, "Ten blocks of pine, one on the other" }
	};
	const gfloat steps[] = { 1.0f / 30.0f, 1.0f / 60.0f, 1.0f / 120.0f, 1.0f / 240.0f };
	guint        i, k, s;

	say ("weight, friction");
	for (i = 0; i < G_N_ELEMENTS (stacks); i++)
		for (s = 0; s < G_N_ELEMENTS (steps); s++)
		{
			g_autoptr(LrgWorld3D) world = NULL;
			LrgEntity3D          *things[10];
			LrgEntity3D          *ground;
			gdouble               all = 0.0;

			/* ten high is more than thirty steps a second hold */
			if (s == 0 && stacks[i].n == 10)
				continue;
			world = new_place (steps[s]);
			ground = add_box (world, "concrete", 0, -0.5, 0, 20, LRG_DYNAMICS_BODY_STATIC);
			for (k = 0; k < stacks[i].n; k++)
				things[k] = add_box (world, k % 2 == 0 ? stacks[i].low : stacks[i].high, 0, (2 * k + 1) * stacks[i].half, 0, stacks[i].half, LRG_DYNAMICS_BODY_DYNAMIC);
			run (world, 1.0);
			g_assert_cmpfloat (floor_bears (world, body_of (ground)), >, 0.0);
			for (k = 0; k < stacks[i].n; k++)
				all += mass_of (world, things[k]);
			if (s == 1)
				physics_check ("weight", stacks[i].what, "what stands there weighs", "kg", all, floor_bears (world, body_of (ground)), 0.01 * all);
			run (world, 9.0);
			for (k = 0; k < stacks[i].n; k++)
			{
				gfloat p[3];

				lrg_entity3d_get_world_position (things[k], p);
				near (p[1], (2 * k + 1) * stacks[i].half, 0.01);
				near (hypot (p[0], p[2]), 0.0, 0.03);
			}
		}
	say ("");
}

/* --- heaps --- */

static gdouble
energy_of (LrgDynamicsWorld *physics,
           const guint      *bodies,
           guint             n)
{
	gdouble sum = 0.0;
	guint   i, k;

	for (i = 0; i < n; i++)
	{
		const gdouble m = lrg_dynamics_world_get_mass (physics, bodies[i]);
		gfloat        at[3], v[3];

		g_assert_true (lrg_dynamics_world_get_center_of_mass (physics, bodies[i], at, NULL));
		lrg_dynamics_world_get_linear_velocity (physics, bodies[i], v, NULL);
		sum += m * G * at[1];
		for (k = 0; k < 3; k++)
			sum += 0.5 * m * v[k] * v[k];
	}
	return sum;
}

static void
test_heap (void)
{
	static const gchar *const stuff[] = { "mild-steel", "pine", "polystyrene-foam", "rubber", "cardboard 4 mm", "granite" };
	g_autoptr(LrgWorld3D)     world = NULL;
	g_autoptr(GRand)          dice = g_rand_new_with_seed (7);
	LrgDynamicsWorld         *physics;
	LrgEntity3D              *things[300];
	guint                     bodies[300];
	gdouble                   first, last, most = 0.0;
	guint                     i, n, restless = 0;

	say ("weight, friction");
	world = new_place (1.0f / 60.0f);
	physics = lrg_world3d_get_physics (world);
	add_box (world, "concrete", 0, -0.5, 0, 200, LRG_DYNAMICS_BODY_STATIC);
	for (i = 0; i < G_N_ELEMENTS (things); i++)
		things[i] = add_box (world, stuff[g_rand_int_range (dice, 0, 6)], (i % 5) * 0.42 + g_rand_double_range (dice, -0.05, 0.05), 0.3 + (i / 25) * 0.45,
		                     (i / 5 % 5) * 0.42 + g_rand_double_range (dice, -0.05, 0.05), 0.2, LRG_DYNAMICS_BODY_DYNAMIC);
	run (world, 1.0 / 60.0);
	for (i = 0; i < G_N_ELEMENTS (things); i++)
		bodies[i] = body_of (things[i]);
	first = last = energy_of (physics, bodies, G_N_ELEMENTS (bodies));
	for (n = 0; n < 600; n++)
	{
		gdouble now;

		run (world, 1.0 / 60.0);
		now = energy_of (physics, bodies, G_N_ELEMENTS (bodies));
		most = MAX (most, now - last);
		last = now;
	}
	/* turning is not counted, so a little may come out of that */
	physics_check ("weight", "Most energy that a falling heap of 300 things gains in a step, by what it had", "nobody gives it any", "%", 0.0, 100.0 * most / first, 0.5);
	for (i = 0; i < G_N_ELEMENTS (things); i++)
	{
		gfloat p[3], v[3];

		lrg_entity3d_get_world_position (things[i], p);
		lrg_dynamics_world_get_linear_velocity (physics, bodies[i], v, NULL);
		g_assert_cmpfloat (p[1], >, 0.15);
		g_assert_cmpfloat (hypot (p[0], p[2]), <, 40.0);
		if (sqrt (v[0] * v[0] + v[1] * v[1] + v[2] * v[2]) > 0.3)
			restless++;
	}
	/* a ball of foam may still roll somewhere */
	g_assert_cmpuint (restless, <=, 3);
	say ("");
}

/* --- slopes --- */

static void
friction_of (const gchar *a,
             const gchar *b,
             gdouble      wet,
             gdouble      kelvin,
             gdouble     *slides,
             gdouble     *holds)
{
	LrgSubstanceLibrary        *library = lrg_substance_library_get_default ();
	g_autoptr(LrgSubstancePair) two = lrg_substance_library_get_pair (library, lrg_substance_library_get (library, a, NULL), lrg_substance_library_get (library, b, NULL));

	*slides = lrg_substance_pair_get_friction (two, wet, kelvin);
	*holds = MAX (lrg_substance_pair_get_friction_at_rest (two, wet, kelvin), *slides);
}

static void
test_slopes (void)
{
	static const struct
	{
		const gchar *thing;
		const gchar *slope;
		gdouble      wet;
		gdouble      ice;
		const gchar *what;
	} slides[] = {
		{ "pine", "oak", 0, 0, "Pine begins to slide down oak at tan" },
		{ "mild-steel", "mild-steel", 0, 0, "Steel down steel, dry" },
		{ "mild-steel", "mild-steel", 1, 0, "Steel down steel, wet" },
		{ "rubber", "concrete", 0, 0, "Rubber down concrete, dry" },
		{ "rubber", "concrete", 1, 0, "Rubber down concrete, wet" },
		{ "rubber", "concrete", 0, 1, "Rubber down concrete with ice on it" },
		{ "leather", "oak", 0, 0, "Leather down oak" }
	};
	guint i, k;

	for (i = 0; i < G_N_ELEMENTS (slides); i++)
	{
		const gdouble kelvin = slides[i].ice > 0.0 ? 268.15 : 293.15;
		gdouble       kinetic, resting, low = 0.0, high;

		friction_of (slides[i].thing, slides[i].ice > 0.0 ? "ice" : slides[i].slope, slides[i].wet, kelvin, &kinetic, &resting);
		g_assert_true (resting > 0.0 && kinetic > 0.0);
		high = 3.0 * resting;
		/* the steepest slope it stays on, by halves */
		for (k = 0; k < 11; k++)
		{
			const gdouble               tangent = k == 10 ? 1.4 * resting : 0.5 * (low + high);
			const gdouble               angle = atan (tangent);
			g_autoptr(LrgDynamicsWorld) world = lrg_dynamics_world_new ();
			g_autoptr(LrgPhysicsShape)  plank = lrg_physics_shape_new_box (100.0f, 0.5f, 5.0f);
			g_autoptr(LrgPhysicsShape)  block = lrg_physics_shape_new_box (0.2f, 0.03f, 0.2f);
			g_autoptr(LrgLayers)        a = lrg_layers_new_from_text (slides[i].slope, NULL);
			g_autoptr(LrgLayers)        b = lrg_layers_new_from_text (slides[i].thing, NULL);
			/* down is turned instead of the slope */
			const gfloat                down[3] = { (gfloat) (G * sin (angle)), (gfloat) (-G * cos (angle)), 0 };
			const gfloat                under[3] = { 0, -0.5f, 0 }, on[3] = { 0, 0.03f, 0 };
			gfloat                      v[3];
			guint                       floor, body, n;

			lrg_dynamics_world_set_gravity (world, down, NULL);
			lrg_dynamics_world_add_body (world, plank, LRG_DYNAMICS_BODY_STATIC, 0, under, NULL, &floor, NULL);
			lrg_dynamics_world_add_body (world, block, LRG_DYNAMICS_BODY_DYNAMIC, 3, on, NULL, &body, NULL);
			lrg_dynamics_world_set_damping (world, body, 0, 0, NULL);
			lrg_touches_set_body_layers (lrg_touches_get (world), floor, a, kelvin, slides[i].wet, slides[i].ice);
			lrg_touches_set_body_layers (lrg_touches_get (world), body, b, kelvin, slides[i].wet, 0.0);
			for (n = 0; n < 120; n++)
				lrg_dynamics_world_step (world, 1.0f / 60.0f, NULL, NULL);
			lrg_dynamics_world_get_linear_velocity (world, body, v, NULL);
			if (k < 10)
			{
				if (v[0] > 0.02f)
					high = tangent;
				else
					low = tangent;
				continue;
			}
			/* and how fast it goes when it does */
			near (v[0], 2.0 * G * (sin (angle) - kinetic * cos (angle)), 0.03 * 2.0 * G);
		}
		physics_check ("weight", slides[i].what, "friction at rest of the pair (library)", "", resting, 0.5 * (low + high), 0.02 * resting + 0.002);
	}
}

/* --- fillings --- */

static gdouble
momentum (LrgDynamicsWorld *world,
          guint             body,
          LrgWeightLink    *link)
{
	gfloat  v[3];
	gdouble sum;
	guint   i;

	lrg_dynamics_world_get_linear_velocity (world, body, v, NULL);
	sum = lrg_dynamics_world_get_mass (world, body) * v[0];
	for (i = 0; i < lrg_weight_link_get_n_fillings (link); i++)
	{
		LrgFilling *filling = lrg_weight_link_get_filling (link, i);

		lrg_filling_get_velocity (filling, v);
		sum += lrg_filling_get_mass (filling) * v[0];
	}
	return sum;
}

static void
test_pouring (void)
{
	g_autoptr(LrgDynamicsWorld) world = lrg_dynamics_world_new ();
	g_autoptr(LrgPhysicsShape)  box = lrg_physics_shape_new_box (0.5f, 0.5f, 0.5f);
	g_autoptr(LrgWeight)        weight = lrg_weight_new_simple (box, "mild-steel 2 mm", NULL);
	g_autoptr(LrgWeightLink)    link = NULL;
	const gfloat                at[3] = { 0, 0, 0 }, fast[3] = { 10, 0, 0 }, still[3] = { 0, 0, 0 };
	const gfloat                down[3] = { 0, (gfloat) -G, 0 };
	gdouble                     before;
	guint                       body, i;

	lrg_weight_set_filling (weight, 0, "water", 0.2, LRG_WEIGHT_FILLING_LIQUID);
	lrg_dynamics_world_set_gravity (world, down, NULL);
	lrg_dynamics_world_add_body (world, box, LRG_DYNAMICS_BODY_DYNAMIC, 1, at, NULL, &body, NULL);
	lrg_dynamics_world_set_damping (world, body, 0, 0, NULL);
	link = lrg_weight_link_new (weight, world, body);
	lrg_dynamics_world_set_linear_velocity (world, body, fast, NULL);
	for (i = 0; i < 5; i++)
		lrg_dynamics_world_step (world, 1.0f / 60.0f, NULL, NULL);
	before = momentum (world, body, link);
	for (i = 0; i < 30; i++)
	{
		near (lrg_weight_pour (weight, 0, 10.0), 10.0, 1e-9);
		lrg_weight_link_update (link, LRG_DYNAMICS_MASS_JOINS, still);
		lrg_dynamics_world_step (world, 1.0f / 60.0f, NULL, NULL);
	}
	physics_check ("weight", "Momentum of a tank wagon at 10 m/s when 300 kg of still water are poured into it", "as before", "kg m/s", before, momentum (world, body, link), 1e-3 * before);
	/* it freezes and thaws */
	before = momentum (world, body, link);
	lrg_weight_set_filling (weight, 0, "water", lrg_weight_get_level (weight, 0), LRG_WEIGHT_FILLING_FIXED);
	lrg_weight_link_update (link, LRG_DYNAMICS_MASS_LEAVES, NULL);
	g_assert_cmpuint (lrg_weight_link_get_n_fillings (link), ==, 0);
	near (momentum (world, body, link), before, 1e-3 * before);
	lrg_weight_set_filling (weight, 0, "water", lrg_weight_get_level (weight, 0), LRG_WEIGHT_FILLING_LIQUID);
	lrg_weight_link_update (link, LRG_DYNAMICS_MASS_LEAVES, NULL);
	lrg_dynamics_world_step (world, 1.0f / 60.0f, NULL, NULL);
	near (momentum (world, body, link), before, 1e-3 * before);
	/* and runs dry */
	for (i = 0; i < 200; i++)
	{
		lrg_weight_pour (weight, 0, -10.0);
		lrg_weight_link_update (link, LRG_DYNAMICS_MASS_LEAVES, NULL);
		lrg_dynamics_world_step (world, 1.0f / 60.0f, NULL, NULL);
	}
	near (lrg_weight_get_level (weight, 0), 0.0, 0.0);
	g_assert_cmpuint (lrg_weight_link_get_n_fillings (link), ==, 0);
	near (lrg_weight_link_get_mass (link), 6.0 * 7850.0 * 0.002, 0.6);
}

/* --- dents --- */

static void
test_dents (void)
{
	g_autoptr(LrgPhysicsShape) box = lrg_physics_shape_new_box (0.5f, 0.5f, 0.5f);
	g_autoptr(LrgWeight)       weight = lrg_weight_new_simple (box, "mild-steel 2 mm", NULL);
	g_autoptr(LrgWeight)       same = lrg_weight_new_simple (box, "mild-steel 2 mm", NULL);
	gfloat                     corners[24];
	static const guint         faces[36] = { 0, 2, 1, 0, 3, 2, 4, 5, 6, 4, 6, 7, 0, 1, 5, 0, 5, 4, 2, 3, 7, 2, 7, 6, 1, 2, 6, 1, 6, 5, 0, 4, 7, 0, 7, 3 };
	LrgMass                    a, b, in, out;
	guint                      i;

	/* its lid is pressed down by 20 cm */
	for (i = 0; i < 8; i++)
	{
		corners[3 * i] = (i % 4 == 1 || i % 4 == 2) ? 0.5f : -0.5f;
		corners[3 * i + 2] = i % 4 >= 2 ? 0.5f : -0.5f;
		corners[3 * i + 1] = i >= 4 ? 0.3f : -0.5f;
	}
	lrg_weight_set_filling (weight, 0, "water", 0.5, LRG_WEIGHT_FILLING_LIQUID);
	lrg_weight_get_filling (weight, 0, &in);
	lrg_weight_get_mass (weight, &a);
	lrg_weight_set_dented (weight, 0, corners, 24, faces, 36);
	lrg_weight_get_mass (weight, &b);
	lrg_weight_get_filling (weight, 0, &out);
	near (out.mass, in.mass, 1e-6 * in.mass);
	near (b.mass, a.mass, 1e-6 * a.mass);
	/* what is dented rusts like what is not: half of its wall is half of its steel */
	lrg_weight_set_filling (weight, 0, NULL, 0.0, LRG_WEIGHT_FILLING_LIQUID);
	lrg_weight_set_loss (weight, 0, 0.001, 0.0);
	lrg_weight_set_loss (same, 0, 0.001, 0.0);
	lrg_weight_get_mass (weight, &b);
	lrg_weight_get_mass (same, &a);
	near (b.mass, a.mass, 2e-3 * a.mass);
	g_assert_cmpfloat (b.mass, <, 0.51 * 6.0 * 7850.0 * 0.002);
}

/* --- edited while the game runs --- */

static void
test_edits (void)
{
	g_autoptr(LrgWorld3D) world = NULL;
	LrgSubstance         *stuff;
	LrgEntity3D          *thing;
	LrgEntity3D          *other;
	LrgTouches           *touches;
	const LrgTouchSide   *side;
	LrgTouch              measured;
	LrgTouchSide          any = { 0 };
	const gdouble         volume = 0.4 * 0.4 * 0.4;
	gdouble               was;

	say ("weight, friction");
	stuff = lrg_substance_library_get (lrg_substance_library_get_default (), "cork", NULL);
	g_assert_nonnull (stuff);
	was = lrg_substance_ask (stuff, "density", 293.15, 0.0, 0.0);
	world = new_place (1.0f / 60.0f);
	add_box (world, "concrete", 0, -0.5, 0, 20, LRG_DYNAMICS_BODY_STATIC);
	thing = add_box (world, "cork", 0, 0.2, 0, 0.2, LRG_DYNAMICS_BODY_DYNAMIC);
	other = add_box (world, "pine", 2, 0.2, 0, 0.2, LRG_DYNAMICS_BODY_DYNAMIC);
	g_object_set (weight_of (thing), "wetness", 0.5, NULL);
	run (world, 3.0);
	near (mass_of (world, thing), 1.5 * was * volume, 1e-3 * was * volume);
	touches = lrg_touches_get (lrg_world3d_get_physics (world));
	/* somebody measured how these two touch */
	any.friction = any.friction_at_rest = 0.123;
	any.poisson = 0.3;
	any.stiffness = any.hardness = any.density = 1e9;
	lrg_touch_init (&measured, &any, &any);
	lrg_touches_set_pair (touches, body_of (thing), body_of (other), &measured);

	/* as when its file is saved in the editor, while it sleeps */
	g_assert_true (lrg_substance_set (stuff, "density", "500 kg/m3", NULL, NULL));
	g_assert_true (lrg_substance_set (stuff, "friction", "0.11", NULL, NULL));
	run (world, 2.0 / 60.0);
	near (mass_of (world, thing), 1.5 * 500.0 * volume, 1e-3 * 500.0 * volume);
	side = lrg_touches_get_body (touches, body_of (thing));
	run (world, 2.0 / 60.0);
	g_assert_nonnull (side);
	near (side->friction, 0.11, 0.02);
	{
		g_autofree gchar *old = g_strdup_printf ("%.9g kg/m3", was);

		g_assert_true (lrg_substance_set (stuff, "density", old, NULL, NULL));
	}
	run (world, 2.0 / 60.0);
	near (mass_of (world, thing), 1.5 * was * volume, 1e-3 * was * volume);

	/* a collider of another size is another weight */
	g_object_set (lrg_entity3d_get_component (other, LRG_TYPE_COLLIDER_COMPONENT3D), "half-extent-x", 0.4f, NULL);
	was = mass_of (world, other);
	run (world, 2.0 / 60.0);
	near (mass_of (world, other), 2.0 * was, 1e-3 * was);
	say ("");
}

/* --- switched by the thing, the level and the game --- */

static void
test_switches (void)
{
	g_autoptr(LrgWorld3D) world = new_place (1.0f / 60.0f);
	LrgEntity3D          *thing;
	LrgEntity3D          *other;
	const gdouble         pine = lrg_substance_ask (lrg_substance_library_get (lrg_substance_library_get_default (), "pine", NULL), "density", 293.15, 0, 0) * 0.064;
	guint                 body;

	add_box (world, "concrete", 0, -0.5, 0, 20, LRG_DYNAMICS_BODY_STATIC);
	thing = add_box (world, "pine", 0, 0.2, 0, 0.2, LRG_DYNAMICS_BODY_DYNAMIC);
	other = add_box (world, "pine", 2, 0.2, 0, 0.2, LRG_DYNAMICS_BODY_DYNAMIC);
	run (world, 0.1);
	near (mass_of (world, thing), 1.0, 0.0);
	/* one thing */
	lrg_substance_parts_set (lrg_substance_parts_ensure (G_OBJECT (thing)), "weight", LRG_SUBSTANCE_SWITCH_ON);
	run (world, 0.1);
	near (mass_of (world, thing), pine, 1e-3 * pine);
	near (mass_of (world, other), 1.0, 0.0);
	/* the game, three times as heavy, but not that thing */
	lrg_substance_parts_set_factor (lrg_substance_parts_get_default (), "weight", 3.0);
	lrg_substance_parts_set_factor (lrg_substance_parts_ensure (G_OBJECT (thing)), "weight", 1.0);
	lrg_substance_parts_set (lrg_substance_parts_ensure (G_OBJECT (world)), "weight", LRG_SUBSTANCE_SWITCH_ON);
	run (world, 0.1);
	near (mass_of (world, thing), pine, 1e-3 * pine);
	near (mass_of (world, other), 3.0 * pine, 3e-3 * pine);
	/* something else that is said does not make the bodies anew */
	body = body_of (thing);
	lrg_substance_parts_set (lrg_substance_parts_get_default (), "decay", LRG_SUBSTANCE_SWITCH_ON);
	run (world, 0.1);
	g_assert_cmpuint (body_of (thing), ==, body);
	/* and off again */
	lrg_substance_parts_set (lrg_substance_parts_ensure (G_OBJECT (thing)), "weight", LRG_SUBSTANCE_SWITCH_OFF);
	run (world, 0.1);
	near (mass_of (world, thing), 1.0, 0.0);
	say ("");
	lrg_substance_parts_set_factor (lrg_substance_parts_get_default (), "weight", NAN);
}

/* --- on a joint --- */

/* a lamp that swings gets ten times as heavy and swings on as it did: the period of a
 * pendulum does not know its mass */
static void
test_pendulum (void)
{
	const gdouble length = 2.0;
	gdouble       period[2];
	guint         heavier;

	for (heavier = 0; heavier < 2; heavier++)
	{
		g_autoptr(LrgDynamicsWorld) world = lrg_dynamics_world_new ();
		g_autoptr(LrgPhysicsShape)  hook = lrg_physics_shape_new_sphere (0.01f);
		g_autoptr(LrgPhysicsShape)  lamp = lrg_physics_shape_new_sphere (0.1f);
		g_autoptr(LrgWeight)        weight = lrg_weight_new_simple (lamp, "mild-steel 1 mm", NULL);
		g_autoptr(LrgWeightLink)    link = NULL;
		g_autoptr(LrgJoint)         joint = NULL;
		const gfloat                down[3] = { 0, (gfloat) -G, 0 }, top[3] = { 0, 0, 0 };
		const gfloat                at[3] = { (gfloat) (length * sin (0.1)), (gfloat) (-length * cos (0.1)), 0 };
		const gfloat                arm[3] = { -at[0], -at[1], 0 };
		gfloat                      p[3], last = at[0];
		guint                       above, body, i, crossed = 0;
		gdouble                     first = 0.0, final = 0.0;

		lrg_dynamics_world_set_gravity (world, down, NULL);
		lrg_dynamics_world_add_body (world, hook, LRG_DYNAMICS_BODY_STATIC, 0, top, NULL, &above, NULL);
		lrg_dynamics_world_add_body (world, lamp, LRG_DYNAMICS_BODY_DYNAMIC, 1, at, NULL, &body, NULL);
		lrg_dynamics_world_set_damping (world, body, 0, 0, NULL);
		link = lrg_weight_link_new (weight, world, body);
		joint = lrg_joint_new (LRG_JOINT_POINT, above, body, top, NULL, arm, NULL);
		g_assert_true (lrg_dynamics_world_add_constraint (world, LRG_PHYSICS_CONSTRAINT (joint), NULL, NULL));
		for (i = 0; i < 1200; i++)
		{
			if (heavier && i % 60 == 30 && i < 700)
			{
				lrg_weight_set_load (weight, 0, 1.0 + 0.9 * (i / 60));
				lrg_weight_link_update (link, LRG_DYNAMICS_MASS_LEAVES, NULL);
			}
			lrg_dynamics_world_step (world, 1.0f / 60.0f, NULL, NULL);
			lrg_dynamics_world_get_position (world, body, p, NULL);
			near (sqrt (p[0] * p[0] + p[1] * p[1]), length, 0.01);
			if (last < 0.0f && p[0] >= 0.0f)
			{
				final = (i + 1.0 - p[0] / (p[0] - last)) / 60.0;
				if (crossed++ == 0)
					first = final;
			}
			last = p[0];
		}
		g_assert_cmpuint (crossed, >, 5);
		period[heavier] = (final - first) / (crossed - 1);
	}
	physics_check ("weight", "Period of a lamp on two metres of chain", "2 pi sqrt ((L + 2 r2 / 3 L) / g) (1 + a2 / 16)", "s",
	               2.0 * G_PI * sqrt ((length + 2.0 * 0.01 / (3.0 * length)) / G) * (1.0 + 0.01 / 16.0), period[0], 0.02);
	physics_check ("weight", "The same while it gets ten times as heavy in eleven steps", "the mass does not count", "s", period[0], period[1], 0.01);
}

/* --- how fast it calms down --- */

static void
test_calming (void)
{
	static const struct
	{
		const gchar *liquid;
		gdouble      radius;
		gdouble      level;
		const gchar *what;
	} drums[] = {
		{ "water", 0.15, 0.7, "Water in a smooth drum of 30 cm loses by swing" },
		{ "water", 0.45, 0.6, "Water in one of 90 cm" },
		{ "water", 0.45, 0.2, "The same, a fifth full" }
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS (drums); i++)
	{
		const gdouble               r = drums[i].radius, high = 4.0 * r, h = drums[i].level * high;
		g_autoptr(LrgDynamicsWorld) world = lrg_dynamics_world_new ();
		g_autoptr(LrgPhysicsShape)  drum = lrg_physics_shape_new_cylinder ((gfloat) r + 0.001f, (gfloat) (0.5 * high) + 0.001f);
		g_autoptr(LrgWeight)        weight = lrg_weight_new_simple (drum, "lead 1 mm", NULL);
		g_autoptr(LrgWeightLink)    link = NULL;
		const gfloat                down[3] = { 0, (gfloat) -G, 0 }, at[3] = { 0, 0, 0 };
		const gfloat                upright[4] = { 0, 0, 0, 1 };
		const gfloat                none[9] = { 1e9f, 0, 0, 0, 1e9f, 0, 0, 0, 1e9f };
		const gdouble               thick = 1.002e-3 / 998.2;       /* water at 20 degrees */
		const gdouble               decrement = 5.23 * sqrt (thick) * pow (r, -0.75) * pow (G, -0.25) *
		                                        (h < r ? 1.0 + 2.0 * (1.0 - h / r) / sinh (3.68 * h / r) : 1.0);
		gdouble                     peaks[2] = { 0.0, 0.0 };
		gfloat                      c[3], last = 0.0f, first = 0.0f;
		guint                       body, n, swings = 0;

		/* the drum itself is held: only the water moves */
		lrg_dynamics_world_set_step_limits (world, 1.0f / 240.0f, 4, NULL);
		lrg_dynamics_world_set_gravity (world, down, NULL);
		lrg_dynamics_world_add_body (world, drum, LRG_DYNAMICS_BODY_DYNAMIC, 1, at, NULL, &body, NULL);
		lrg_weight_set_filling (weight, 0, drums[i].liquid, drums[i].level, LRG_WEIGHT_FILLING_LIQUID);
		link = lrg_weight_link_new (weight, world, body);
		lrg_dynamics_world_set_mass_properties (world, body, 1e9f, at, none, NULL);
		{
			const gfloat pushed[3] = { 0.02f, 0, 0 };

			lrg_dynamics_world_step (world, 1.0f / 240.0f, NULL, NULL);
			lrg_dynamics_world_set_linear_velocity (world, body, pushed, NULL);
			lrg_dynamics_world_step (world, 1.0f / 240.0f, NULL, NULL);
			lrg_dynamics_world_set_linear_velocity (world, body, at, NULL);
		}
		for (n = 0; n < 240 * 60; n++)
		{
			lrg_dynamics_world_step (world, 1.0f / 240.0f, NULL, NULL);
			lrg_dynamics_world_set_linear_velocity (world, body, at, NULL);
			lrg_dynamics_world_set_pose (world, body, at, upright, NULL);
			lrg_filling_get_center (lrg_weight_link_get_filling (link, 0), c);
			if (n > 0 && first > 0.0f && c[0] <= 0.0f && last > 0.0f)
				swings++;
			first = 1.0f;
			last = c[0];
			if (swings == 2)
				peaks[0] = MAX (peaks[0], c[0]);
			if (swings == 32)
				peaks[1] = MAX (peaks[1], c[0]);
			if (swings > 32)
				break;
		}
		g_assert_cmpuint (swings, >, 32);
		physics_check ("weight", drums[i].what, "5.23 nu^1/2 R^-3/4 g^-1/4 by depth: NASA TN D-1367 (1962)", "%", 100.0 * decrement, 100.0 * log (peaks[0] / peaks[1]) / 30.0, 2.0 * decrement);
	}
}

/* --- thin plates --- */

/* the blow of a ball on a wide plate, step by step: m s'' = - F - m a F', F = k s^(3/2) */
static gdouble
zener (gdouble mobility,
       gdouble spring,
       gdouble mass,
       gdouble speed)
{
	const gdouble time = pow (mass * mass / (spring * spring * speed), 0.2);
	const gdouble dt = time / 20000.0;
	gdouble       s = 0.0, u;
	guint         i;

	/* s is what is pressed in; the plate gives way at a F */
	for (i = 0; i < 400000; i++)
	{
		const gdouble force = spring * pow (MAX (s, 0.0), 1.5);

		speed -= force / mass * dt;
		u = speed - mobility * force;
		s += u * dt;
		if (s <= 0.0)
			break;
	}
	return -speed;
}

static void
test_plates (void)
{
	g_autoptr(LrgLayers) steel = lrg_layers_new_from_text ("mild-steel", NULL);
	g_autoptr(LrgLayers) glass = lrg_layers_new_from_text ("window-glass", NULL);
	LrgTouchSide         ball, pane;
	LrgTouch             two;
	const gdouble        r = 0.005, v = 1.0, m = 7850.0 * 4.0 / 3.0 * G_PI * r * r * r;
	const gdouble        thin[] = { 0.003, 0.006, 0.012, 0.050 };
	static const gchar *const words[] = { "A steel ball of 1 cm at 1 m/s comes back from 3 mm of glass with", "From 6 mm", "From 12 mm", "From 5 cm" };
	guint                i;

	g_assert_true (lrg_touch_side_init (&ball, steel, 293.15, 0, 0));
	g_assert_true (lrg_touch_side_init (&pane, glass, 293.15, 0, 0));
	lrg_touch_init (&two, &ball, &pane);
	for (i = 0; i < G_N_ELEMENTS (thin); i++)
	{
		const gdouble a = lrg_touch_side_get_mobility (&pane, thin[i]);

		physics_check ("weight", words[i], "Zener 1941, integrated", "", zener (a, 4.0 / 3.0 * two.modulus * sqrt (r), m, v), lrg_touch_get_plate_loss (&two, a, v, m, r), 0.012);
	}
	g_assert_cmpfloat (lrg_touch_get_plate_loss (&two, 0.0, v, m, r), ==, 1.0);
}

/* --- soft --- */

static void
test_sinking (void)
{
	guint on;

	for (on = 0; on < 2; on++)
	{
		g_autoptr(LrgWorld3D) world = NULL;
		LrgEntity3D          *mat;
		LrgEntity3D          *block;
		LrgWeightComponent   *weight;
		gfloat                size[3] = { 0.5f, 0.1f, 0.5f };
		gfloat                p[3];
		gdouble               strain;
		gdouble               stiff;

		say (on ? "weight, friction, sinking" : "weight, friction");
		world = new_place (1.0f / 60.0f);
		mat = add_box (world, "soft-foam", 0, -0.1, 0, 0.5, LRG_DYNAMICS_BODY_STATIC);
		g_object_set (lrg_entity3d_get_component (mat, LRG_TYPE_COLLIDER_COMPONENT3D), "half-extent-y", size[1], NULL);
		block = add_box (world, "pine", 0, 0.101, 0, 0.1, LRG_DYNAMICS_BODY_DYNAMIC);
		weight = weight_of (block);
		run (world, 4.0);
		lrg_entity3d_get_world_position (block, p);
		if (!on)
		{
			near (p[1], 0.1, 0.002);
			say ("");
			continue;
		}
		{
			g_autoptr(LrgLayers) foam = lrg_layers_new_from_text ("soft-foam", NULL);
			LrgTouchSide         side;

			g_assert_true (lrg_touch_side_init (&side, foam, 293.15, 0, 0));
			stiff = side.stiffness;
		}
		strain = lrg_weight_component_get_mass (weight) * G / 0.04 / stiff;
		physics_check ("weight", "A block of pine of 20 cm sinks into 20 cm of soft foam by", "pressure by stiffness, x / (1 + x)", "mm",
		               1000.0 * 0.2 * strain / (1.0 + strain), 1000.0 * (0.1 - p[1]), 0.05 * 200.0 * strain + 1.0);
		/* ten times as heavy: deeper, and it comes up again */
		{
			const gdouble before = 0.1 - p[1];

			g_object_set (weight, "load", 9.0 * lrg_weight_component_get_mass (weight), NULL);
			run (world, 4.0);
			lrg_entity3d_get_world_position (block, p);
			strain *= 10.0;
			near (0.1 - p[1], 0.2 * strain / (1.0 + strain), 0.05 * 0.2 * strain / (1.0 + strain) + 0.001);
			g_object_set (weight, "load", 0.0, NULL);
			run (world, 6.0);
			lrg_entity3d_get_world_position (block, p);
			near (0.1 - p[1], before, 0.002);
		}
		say ("");
	}
}

/* --- wet --- */

static void
test_wet (void)
{
	g_autoptr(LrgWorld3D) world = NULL;
	LrgEntity3D          *steel;
	LrgTouches           *touches;

	say ("weight, friction");
	world = new_place (1.0f / 60.0f);
	add_box (world, "concrete", 0, -0.5, 0, 20, LRG_DYNAMICS_BODY_STATIC);
	/* a cube of a metre has six square metres: a film of a tenth of a millimetre are
	 * 0.6 kg on its eight tonnes */
	steel = add_box (world, "mild-steel", 0, 0.5, 0, 0.5, LRG_DYNAMICS_BODY_DYNAMIC);
	g_object_set (weight_of (steel), "wetness", 0.3 / 7850.0, NULL);
	run (world, 0.1);
	touches = lrg_touches_get (lrg_world3d_get_physics (world));
	near (lrg_touches_get_body (touches, body_of (steel))->water, 0.5, 0.01);
	g_object_set (weight_of (steel), "wetness", 0.7 / 7850.0, NULL);
	run (world, 0.1);
	near (lrg_touches_get_body (touches, body_of (steel))->water, 1.0, 0.0);
	say ("");
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	g_assert_true (lrg_engine_startup (lrg_engine_get_default (), NULL));
	g_test_add_func ("/weight-faults/stacks", test_stacks);
	g_test_add_func ("/weight-faults/heap", test_heap);
	g_test_add_func ("/weight-faults/slopes", test_slopes);
	g_test_add_func ("/weight-faults/pouring", test_pouring);
	g_test_add_func ("/weight-faults/dents", test_dents);
	g_test_add_func ("/weight-faults/edits", test_edits);
	g_test_add_func ("/weight-faults/switches", test_switches);
	g_test_add_func ("/weight-faults/pendulum", test_pendulum);
	g_test_add_func ("/weight-faults/calming", test_calming);
	g_test_add_func ("/weight-faults/plates", test_plates);
	g_test_add_func ("/weight-faults/sinking", test_sinking);
	g_test_add_func ("/weight-faults/wet", test_wet);
	return g_test_run ();
}
