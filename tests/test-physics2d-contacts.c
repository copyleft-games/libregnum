/* test-physics2d-contacts.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgPhysicsWorld's contact solver (0.16): convex polygon and chain
 * shapes, exact manifolds checked against hand-computed overlaps, bodies
 * resting on a chain ground, a stack of boxes that stands, restitution
 * and friction, rotated boxes in the broadphase, and the solver off
 * (the old overlap-only behaviour).
 */

#include <glib.h>
#include <math.h>
#include <string.h>
#include <libregnum.h>

#define STEP (1.0f / 60.0f)

/* y grows downwards in LrgPhysicsWorld (gravity +y): the ground is a
 * chain along y = 0 and bodies rest above it at negative y */
static LrgPhysicsWorld *
world_with_ground (void)
{
	LrgPhysicsWorld *w = lrg_physics_world_new ();
	LrgRigidBody    *ground = lrg_rigid_body_new (LRG_RIGID_BODY_STATIC);
	const gfloat     line[8] = { -50.0f, 0.0f, -10.0f, 0.0f, 10.0f, 0.0f, 50.0f, 0.0f };

	g_object_set (w, "contact-solver", TRUE, NULL);
	lrg_physics_world_set_gravity (w, 0.0f, 9.81f);
	g_assert_true (lrg_rigid_body_set_chain_shape (ground, line, 8, FALSE));
	lrg_physics_world_add_body (w, ground);
	g_object_unref (ground);
	return w;
}

static void
run (LrgPhysicsWorld *w,
     guint            steps)
{
	guint i;

	for (i = 0; i < steps; i++)
		lrg_physics_world_step (w, STEP);
}

/* Shapes: polygons must be convex and counter-clockwise; chains need two
 * points; both report their points. */
static void
test_shapes (void)
{
	g_autoptr(LrgRigidBody) b = lrg_rigid_body_new (LRG_RIGID_BODY_DYNAMIC);
	const gfloat            tri[6] = { 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 1.0f };
	const gfloat            cw[6] = { 0.0f, 0.0f, 0.0f, 1.0f, 1.0f, 0.0f };
	const gfloat            dent[8] = { 0.0f, 0.0f, 2.0f, 0.0f, 1.0f, 0.2f, 1.0f, 2.0f };
	const gfloat            seg[4] = { 0.0f, 0.0f, 4.0f, 0.0f };
	guint                   n;
	gboolean                loop = TRUE;
	gfloat                  w;
	gfloat                  h;

	g_assert_true (lrg_rigid_body_set_polygon_shape (b, tri, 6));
	g_assert_cmpint (lrg_rigid_body_get_shape_type (b), ==, LRG_COLLISION_SHAPE_POLYGON);
	g_assert_nonnull (lrg_rigid_body_get_polygon_points (b, &n));
	g_assert_cmpuint (n, ==, 6);
	lrg_rigid_body_get_shape_bounds (b, &w, &h);
	g_assert_cmpfloat (w, ==, 2.0f);
	g_assert_false (lrg_rigid_body_set_polygon_shape (b, cw, 6));
	g_assert_false (lrg_rigid_body_set_polygon_shape (b, dent, 8));
	g_assert_false (lrg_rigid_body_set_polygon_shape (b, tri, 4));
	g_assert_null (lrg_rigid_body_get_chain_points (b, &n, NULL));
	g_assert_cmpuint (n, ==, 0);
	g_assert_true (lrg_rigid_body_set_chain_shape (b, seg, 4, FALSE));
	g_assert_cmpint (lrg_rigid_body_get_shape_type (b), ==, LRG_COLLISION_SHAPE_CHAIN);
	g_assert_nonnull (lrg_rigid_body_get_chain_points (b, &n, &loop));
	g_assert_cmpuint (n, ==, 4);
	g_assert_false (loop);
	g_assert_null (lrg_rigid_body_get_polygon_points (b, NULL));
	g_assert_false (lrg_rigid_body_set_chain_shape (b, seg, 2, FALSE));
	g_assert_cmpstr (g_enum_get_value (g_type_class_peek (LRG_TYPE_COLLISION_SHAPE) != NULL ?
	                                   g_type_class_peek (LRG_TYPE_COLLISION_SHAPE) :
	                                   g_type_class_ref (LRG_TYPE_COLLISION_SHAPE),
	                                   LRG_COLLISION_SHAPE_CHAIN)->value_nick, ==, "chain");
}

/* the reported collision, copied out of the emission */
typedef struct
{
	gboolean seen;
	gfloat   normal_x;
	gfloat   normal_y;
	gfloat   penetration;
	gfloat   contact_x;
	gfloat   contact_y;
} Seen;

static void
on_collision (LrgPhysicsWorld  *w,
              LrgCollisionInfo *info,
              Seen             *out)
{
	out->seen = TRUE;
	lrg_collision_info_get_normal (info, &out->normal_x, &out->normal_y);
	out->penetration = lrg_collision_info_get_penetration (info);
	lrg_collision_info_get_contact_point (info, &out->contact_x, &out->contact_y);
}

/* The reported manifold of two overlapping boxes: normal, depth and a
 * contact point in the overlap. */
static void
test_manifold (void)
{
	g_autoptr(LrgPhysicsWorld) w = lrg_physics_world_new ();
	g_autoptr(LrgRigidBody)    a = lrg_rigid_body_new (LRG_RIGID_BODY_STATIC);
	g_autoptr(LrgRigidBody)    b = lrg_rigid_body_new (LRG_RIGID_BODY_DYNAMIC);
	Seen                       info;

	memset (&info, 0, sizeof (info));
	g_object_set (w, "contact-solver", TRUE, NULL);
	lrg_physics_world_set_gravity (w, 0.0f, 0.0f);
	lrg_rigid_body_set_box_shape (a, 2.0f, 2.0f);
	lrg_rigid_body_set_box_shape (b, 2.0f, 2.0f);
	lrg_rigid_body_set_position (a, 0.0f, 0.0f);
	lrg_rigid_body_set_position (b, 1.8f, 0.5f);       /* 0.2 m into A along +x */
	lrg_physics_world_add_body (w, a);
	lrg_physics_world_add_body (w, b);
	g_signal_connect (w, "collision", G_CALLBACK (on_collision), &info);
	lrg_physics_world_step (w, STEP);
	g_assert_cmpfloat_with_epsilon (fabsf (info.normal_x), 1.0f, 1e-5f);
	g_assert_cmpfloat_with_epsilon (info.normal_y, 0.0f, 1e-5f);
	g_assert_cmpfloat_with_epsilon (info.penetration, 0.2f, 1e-3f);
	g_assert_cmpfloat (info.contact_x, >, 0.7f);
	g_assert_cmpfloat (info.contact_x, <, 1.1f);
	/* it was pushed out */
	{
		gfloat x;
		gfloat y;

		lrg_rigid_body_get_position (b, &x, &y);
		g_assert_cmpfloat (x, >, 1.8f);
	}
}

/* A box dropped on the chain ground comes to rest on it (not through,
 * not floating). */
static void
test_rest_on_chain (void)
{
	g_autoptr(LrgPhysicsWorld) w = world_with_ground ();
	g_autoptr(LrgRigidBody)    box = lrg_rigid_body_new (LRG_RIGID_BODY_DYNAMIC);
	gfloat                     x;
	gfloat                     y;
	gfloat                     vx;
	gfloat                     vy;

	lrg_rigid_body_set_box_shape (box, 1.0f, 1.0f);
	lrg_rigid_body_set_mass (box, 10.0f);
	lrg_rigid_body_set_position (box, 0.0f, -3.0f);
	lrg_physics_world_add_body (w, box);
	run (w, 240);
	lrg_rigid_body_get_position (box, &x, &y);
	lrg_rigid_body_get_velocity (box, &vx, &vy);
	/* its bottom (y + 0.5) rests on y = 0, within the 1 cm slop */
	g_assert_cmpfloat_with_epsilon (y + 0.5f, 0.0f, 0.03f);
	g_assert_cmpfloat (fabsf (vy), <, 0.2f);
	g_assert_cmpfloat (fabsf (x), <, 0.05f);
}

/* A stack of three polygon boxes stands. */
static void
test_stack (void)
{
	g_autoptr(LrgPhysicsWorld) w = world_with_ground ();
	const gfloat               sq[8] = { -0.5f, -0.5f, 0.5f, -0.5f, 0.5f, 0.5f, -0.5f, 0.5f };
	LrgRigidBody              *boxes[3];
	guint                      i;

	/* counter-clockwise in a y-down world is the same corner order */
	for (i = 0; i < 3; i++)
	{
		boxes[i] = lrg_rigid_body_new (LRG_RIGID_BODY_DYNAMIC);
		g_assert_true (lrg_rigid_body_set_polygon_shape (boxes[i], sq, 8));
		lrg_rigid_body_set_mass (boxes[i], 5.0f);
		lrg_rigid_body_set_friction (boxes[i], 0.6f);
		lrg_rigid_body_set_position (boxes[i], 0.0f, -0.5f - 1.02f * i);
		lrg_physics_world_add_body (w, boxes[i]);
	}
	run (w, 300);
	for (i = 0; i < 3; i++)
	{
		gfloat x;
		gfloat y;

		lrg_rigid_body_get_position (boxes[i], &x, &y);
		g_assert_cmpfloat (fabsf (x), <, 0.1f);
		g_assert_cmpfloat_with_epsilon (y, -0.5f - 1.0f * i, 0.08f);
		g_object_unref (boxes[i]);
	}
}

/* Restitution: a bouncy ball comes back up; a dead one does not.
 * Friction: a sliding box stops on a rough floor. */
static void
test_bounce_and_friction (void)
{
	g_autoptr(LrgPhysicsWorld) w = world_with_ground ();
	g_autoptr(LrgRigidBody)    ball = lrg_rigid_body_new (LRG_RIGID_BODY_DYNAMIC);
	g_autoptr(LrgRigidBody)    slide = lrg_rigid_body_new (LRG_RIGID_BODY_DYNAMIC);
	gfloat                     lowest = -G_MAXFLOAT;
	gfloat                     x;
	gfloat                     y;
	gfloat                     vx;
	gfloat                     vy;
	guint                      i;
	gboolean                   down = TRUE;
	gfloat                     peak = 0.0f;

	lrg_rigid_body_set_circle_shape (ball, 0.25f);
	lrg_rigid_body_set_restitution (ball, 0.8f);
	lrg_rigid_body_set_position (ball, -5.0f, -4.0f);
	lrg_physics_world_add_body (w, ball);
	lrg_rigid_body_set_box_shape (slide, 1.0f, 1.0f);
	lrg_rigid_body_set_friction (slide, 0.8f);
	lrg_rigid_body_set_position (slide, 5.0f, -0.5f);
	lrg_rigid_body_set_velocity (slide, 6.0f, 0.0f);
	lrg_physics_world_add_body (w, slide);
	for (i = 0; i < 240; i++)
	{
		lrg_physics_world_step (w, STEP);
		lrg_rigid_body_get_position (ball, &x, &y);
		lrg_rigid_body_get_velocity (ball, &vx, &vy);
		if (down && vy < 0.0f)
			down = FALSE;
		if (!down)
			peak = MIN (peak, y);
		lowest = MAX (lowest, y);
	}
	/* it bounced back above half its drop height */
	g_assert_false (down);
	g_assert_cmpfloat (peak, <, -1.5f);
	/* and never sank through the ground: at 9 m/s it moves 15 cm a step,
	 * so for one step it may sink a few cm (no continuous collision) */
	g_assert_cmpfloat (lowest + 0.25f, <, 0.1f);
	lrg_rigid_body_get_velocity (slide, &vx, &vy);
	g_assert_cmpfloat (fabsf (vx), <, 0.2f);
}

/* A rotated box is found by the broadphase by its rotated extent. */
static void
test_rotated_broadphase (void)
{
	g_autoptr(LrgPhysicsWorld) w = lrg_physics_world_new ();
	g_autoptr(LrgRigidBody)    a = lrg_rigid_body_new (LRG_RIGID_BODY_STATIC);
	g_autoptr(LrgRigidBody)    b = lrg_rigid_body_new (LRG_RIGID_BODY_DYNAMIC);
	Seen                       info;

	memset (&info, 0, sizeof (info));
	lrg_physics_world_set_gravity (w, 0.0f, 0.0f);
	/* a 4 x 0.2 plank turned upright reaches 2 m up */
	lrg_rigid_body_set_box_shape (a, 4.0f, 0.2f);
	lrg_rigid_body_set_rotation (a, (gfloat) G_PI_2);
	lrg_rigid_body_set_box_shape (b, 0.5f, 0.5f);
	lrg_rigid_body_set_position (b, 0.0f, -1.8f);
	lrg_physics_world_add_body (w, a);
	lrg_physics_world_add_body (w, b);
	g_signal_connect (w, "collision", G_CALLBACK (on_collision), &info);
	lrg_physics_world_step (w, STEP);
	g_assert_true (info.seen);
}

/* Solver off (the default): overlapping bodies pass through, only the
 * signal fires (the behaviour before 0.16). */
static void
test_solver_off (void)
{
	g_autoptr(LrgPhysicsWorld) w = lrg_physics_world_new ();
	g_autoptr(LrgRigidBody)    a = lrg_rigid_body_new (LRG_RIGID_BODY_STATIC);
	g_autoptr(LrgRigidBody)    b = lrg_rigid_body_new (LRG_RIGID_BODY_DYNAMIC);
	gboolean                   solver = TRUE;
	gfloat                     x;
	gfloat                     y;

	g_object_get (w, "contact-solver", &solver, NULL);
	g_assert_false (solver);
	lrg_physics_world_set_gravity (w, 0.0f, 0.0f);
	lrg_rigid_body_set_box_shape (a, 2.0f, 2.0f);
	lrg_rigid_body_set_box_shape (b, 2.0f, 2.0f);
	lrg_rigid_body_set_position (b, 1.0f, 0.0f);
	lrg_physics_world_add_body (w, a);
	lrg_physics_world_add_body (w, b);
	run (w, 10);
	lrg_rigid_body_get_position (b, &x, &y);
	g_assert_cmpfloat (x, ==, 1.0f);
}

/* Transient bodies (0.16): the world's state leaves them out, so a
 * world with one saves exactly as the world without it, and loading
 * keeps the transient body as it is (its owner restores it). */
static void
test_transient (void)
{
	g_autoptr(LrgPhysicsWorld) w = lrg_physics_world_new ();
	g_autoptr(LrgPhysicsWorld) plain = lrg_physics_world_new ();
	g_autoptr(LrgRigidBody)    box = lrg_rigid_body_new (LRG_RIGID_BODY_DYNAMIC);
	g_autoptr(LrgRigidBody)    box2 = lrg_rigid_body_new (LRG_RIGID_BODY_DYNAMIC);
	g_autoptr(LrgRigidBody)    piece = lrg_rigid_body_new (LRG_RIGID_BODY_DYNAMIC);
	g_autoptr(LrgStateBuffer)  a = lrg_state_buffer_new ();
	g_autoptr(GError)          error = NULL;
	gfloat                     x;
	gfloat                     y;

	lrg_rigid_body_set_position (box, 1.0f, 2.0f);
	lrg_rigid_body_set_position (box2, 1.0f, 2.0f);
	lrg_rigid_body_set_position (piece, 5.0f, 5.0f);
	g_assert_false (lrg_rigid_body_get_transient (piece));
	lrg_rigid_body_set_transient (piece, TRUE);
	g_assert_true (lrg_rigid_body_get_transient (piece));
	lrg_physics_world_add_body (w, box);
	lrg_physics_world_add_body (w, piece);
	lrg_physics_world_add_body (plain, box2);
	g_assert_cmpuint (lrg_sim_stateful_checksum (LRG_SIM_STATEFUL (w)), ==,
	                  lrg_sim_stateful_checksum (LRG_SIM_STATEFUL (plain)));

	/* move the piece, load the saved world: the piece stays put */
	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (w), a);
	lrg_rigid_body_set_position (piece, 9.0f, 9.0f);
	{
		g_autoptr(LrgStateBuffer) in = lrg_state_buffer_new_from_data (lrg_state_buffer_get_data (a, NULL),
		                                                               lrg_state_buffer_get_size (a));

		g_assert_true (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (w), in, &error));
		g_assert_no_error (error);
	}
	lrg_rigid_body_get_position (piece, &x, &y);
	g_assert_cmpfloat (x, ==, 9.0f);
	g_assert_cmpfloat (y, ==, 9.0f);
	lrg_rigid_body_set_transient (piece, FALSE);
	g_assert_cmpuint (lrg_sim_stateful_checksum (LRG_SIM_STATEFUL (w)), !=,
	                  lrg_sim_stateful_checksum (LRG_SIM_STATEFUL (plain)));
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/physics2d/contacts/shapes", test_shapes);
	g_test_add_func ("/physics2d/contacts/manifold", test_manifold);
	g_test_add_func ("/physics2d/contacts/rest-on-chain", test_rest_on_chain);
	g_test_add_func ("/physics2d/contacts/stack", test_stack);
	g_test_add_func ("/physics2d/contacts/bounce-and-friction", test_bounce_and_friction);
	g_test_add_func ("/physics2d/contacts/rotated-broadphase", test_rotated_broadphase);
	g_test_add_func ("/physics2d/contacts/solver-off", test_solver_off);
	g_test_add_func ("/physics2d/contacts/transient", test_transient);
	return g_test_run ();
}
