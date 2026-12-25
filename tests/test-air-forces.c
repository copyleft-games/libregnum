/* test-air-forces.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgAirForces against wind tunnels and falling things: drag coefficients,
 * terminal speeds, papers that flutter and cards that tumble, the wind that
 * tips a box, balloons, and a door between two pressures.
 */

#include <glib.h>
#include <math.h>
#include <string.h>
#include <libregnum.h>
#include "lrg-physics-check.h"
#include "lrg-test-pace.h"

static void
near (const gchar *what,
      gdouble      got,
      gdouble      want,
      gdouble      share)
{
	g_test_message ("%s: %.4g, expected %.4g (%+.1f %%)", what, got, want, 100.0 * (got / want - 1.0));
	g_assert_cmpfloat (fabs (got - want), <=, share * fabs (want));
}

/* Drag of a shape in a wind of @speed along @way, in units of the area. */
static gdouble
coefficient (LrgPhysicsShape *shape,
             gfloat           x,
             gfloat           y,
             gfloat           z,
             gfloat           speed,
             gfloat           area)
{
	const gfloat wind[3] = { x * speed, y * speed, z * speed };
	gfloat       force[3];
	gfloat       torque[3];

	lrg_air_drag_on_shape (shape, 1.2f, wind, NULL, 0.0f, force, torque);
	return (force[0] * x + force[1] * y + force[2] * z) / (0.5f * 1.2f * speed * speed * area);
}

/* Hoerner, Fluid-Dynamic Drag, chapter 3; spheres: the standard drag curve as
 * tabulated by Clift, Grace and Weber 1978. */
static void
test_coefficients (void)
{
	g_autoptr(LrgPhysicsShape) cube = lrg_physics_shape_new_box (0.5f, 0.5f, 0.5f);
	g_autoptr(LrgPhysicsShape) plate = lrg_physics_shape_new_box (0.5f, 0.0005f, 0.5f);
	g_autoptr(LrgPhysicsShape) strip = lrg_physics_shape_new_box (2.5f, 0.0005f, 0.25f);
	g_autoptr(LrgPhysicsShape) ball = lrg_physics_shape_new_sphere (0.05f);
	g_autoptr(LrgPhysicsShape) rod = lrg_physics_shape_new_cylinder (0.05f, 0.5f);
	const gfloat               h = (gfloat) G_SQRT2 * 0.5f;
	const gdouble              re[4][2] = { { 1e2, 1.087 }, { 1e3, 0.471 }, { 1e4, 0.402 }, { 1e5, 0.492 } };
	gfloat                     wind[3];
	gfloat                     force[3];
	gfloat                     torque[3];
	guint                      i;

	physics_check ("forces", "Drag coefficient of a cube, a face ahead", "Hoerner", "",
	               1.05,
	               coefficient (cube, 1.0f, 0.0f, 0.0f, 10.0f, 1.0f), 0.02 * fabs (1.05));
	physics_check ("forces", "The same, an edge ahead", "Hoerner", "",
	               0.80,
	               coefficient (cube, h, 0.0f, h, 10.0f, (gfloat) G_SQRT2), 0.08 * fabs (0.80));
	physics_check ("forces", "Drag coefficient of a square plate", "Hoerner", "",
	               1.17,
	               coefficient (plate, 0.0f, 1.0f, 0.0f, 10.0f, 1.0f), 0.02 * fabs (1.17));
	physics_check ("forces", "Plate ten times as long as wide", "Hoerner", "",
	               1.30,
	               coefficient (strip, 0.0f, 1.0f, 0.0f, 10.0f, 2.5f), 0.04 * fabs (1.30));
	physics_check ("forces", "Rod ten times as long as thick", "Hoerner", "",
	               0.82,
	               coefficient (rod, 1.0f, 0.0f, 0.0f, 10.0f, 0.1f), 0.06 * fabs (0.82));
	for (i = 0; i < 4; i++)
		physics_check ("forces", physics_words ("Ball at a Reynolds number of %.0e", re[i][0]), "Clift, Grace and Weber 1978", "",
		               re[i][1],
		               coefficient (ball, 0.0f, 0.0f, 1.0f, (gfloat) (re[i][0] * 1.81e-5 / (0.1 * 1.2)), 0.0078540f), 0.08 * fabs (re[i][1]));

	/* the lift of a square plate at 10 degrees: slope 2 pi / (1 + 2) */
	wind[0] = 10.0f * cosf (0.1745f);
	wind[1] = 10.0f * sinf (0.1745f);
	wind[2] = 0.0f;
	lrg_air_drag_on_shape (plate, 1.2f, wind, NULL, 0.0f, force, torque);
	near ("across a plate at 10 degrees", force[1] / 60.0, 2.0 * G_PI / 3.0 * 0.1745, 0.15);
	/* it pushes ahead of the middle: no nearer than Rayleigh's 0.75 cos a /
	 * (4 + pi sin a) of the length, for dead air behind, and not as far as the
	 * front edge, where slender wings carry; ahead is -x */
	g_test_message ("it pushes %.3f of the length ahead of the middle, Rayleigh %.3f", (gdouble) (-torque[2] / force[1]),
	                0.75 * cos (0.1745) / (4.0 + G_PI * sin (0.1745)));
	g_assert_cmpfloat (-torque[2] / force[1], >=, 0.16f);
	g_assert_cmpfloat (-torque[2] / force[1], <, 0.4f);
}

typedef struct
{
	LrgAirFlow       *flow;
	LrgAirForces     *forces;
	LrgDynamicsWorld *world;
} Lab;

static Lab
make_lab (gfloat speed,
          gfloat dt)
{
	const gfloat     down[3] = { 0.0f, -9.81f, 0.0f };
	Lab              lab;
	g_autoptr(GError) error = NULL;

	lab.flow = lrg_air_flow_new (NULL);
	lrg_air_wind_set_velocity (lrg_air_flow_get_wind (lab.flow), speed, 0.0f);
	g_object_set (lrg_air_flow_get_wind (lab.flow), "turbulence", 0.0f, NULL);
	lrg_air_flow_step (lab.flow, 0.0);
	lab.forces = lrg_air_forces_new (lab.flow);
	lab.world = lrg_dynamics_world_new ();
	lrg_dynamics_world_set_gravity (lab.world, down, &error);
	g_assert_no_error (error);
	lrg_dynamics_world_set_step_limits (lab.world, dt, 1, &error);
	g_assert_no_error (error);
	return lab;
}

static void
clear_lab (Lab *lab)
{
	g_clear_object (&lab->world);
	g_clear_object (&lab->forces);
	g_clear_object (&lab->flow);
}

static void
lab_step (Lab   *lab,
          gfloat dt)
{
	g_autoptr(GError) error = NULL;

	lrg_air_flow_step (lab->flow, dt);
	lrg_air_forces_apply (lab->forces, lab->world, dt);
	lrg_dynamics_world_step (lab->world, dt, NULL, &error);
	g_assert_no_error (error);
}

/* Speeds at which things stop getting faster. */
static void
test_terminal (void)
{
	static const struct
	{
		const gchar *what;
		gfloat       radius;
		gfloat       mass;
		gdouble      speed;
		gdouble      share;
	} balls[] = {
		/* Gunn and Kinzer 1949, still air at 20 C; a drop this size is still round */
		{ "Drop of rain, 2 mm, falls at", 0.001f, 4.19e-6f, 6.49, 0.06 },
		/* sqrt (2 (m - rho V) g / (rho C A)), C = 0.449 at Re 24000 by the
		 * standard curve: log C = -1.9181 + 0.637 w - 0.0636 w^2, w = log Re
		 * (Clift, Grace and Weber 1978, table 5.2) */
		{ "Table tennis ball falls at", 0.02f, 0.0027f, 8.81, 0.05 },
	};
	const gfloat up[3] = { 0.0f, 500.0f, 0.0f };
	guint        i;
	guint        k;

	for (i = 0; i < G_N_ELEMENTS (balls); i++)
	{
		Lab                        lab = make_lab (0.0f, 1.0f / 60.0f);
		g_autoptr(LrgPhysicsShape) shape = lrg_physics_shape_new_sphere (balls[i].radius);
		g_autoptr(GError)          error = NULL;
		gfloat                     v[3];
		guint                      id;

		lrg_dynamics_world_add_body (lab.world, shape, LRG_DYNAMICS_BODY_DYNAMIC, balls[i].mass, up, NULL, &id, &error);
		g_assert_no_error (error);
		lrg_dynamics_world_set_damping (lab.world, id, 0.0f, 0.0f, NULL);
		for (k = 0; k < 600; k++)
			lab_step (&lab, 1.0f / 60.0f);
		lrg_dynamics_world_get_linear_velocity (lab.world, id, v, NULL);
		physics_check ("forces", balls[i].what, i == 0 ? "Gunn and Kinzer 1949" : "standard drag curve", "m/s", balls[i].speed,
               -v[1], balls[i].share * balls[i].speed);
		clear_lab (&lab);
	}
	/* a balloon with helium: 0.15 m, 14 g with what is in it: rises until drag
	 * holds the 0.0276 N that are left; sqrt (2 F / (rho C A)), C = 0.42 */
	{
		Lab                        lab = make_lab (0.0f, 1.0f / 60.0f);
		g_autoptr(LrgPhysicsShape) shape = lrg_physics_shape_new_sphere (0.15f);
		gfloat                     v[3];
		LrgAirSample               air;
		gdouble                    lift;
		guint                      id;

		lrg_air_flow_sample (lab.flow, up, &air);
		lrg_dynamics_world_add_body (lab.world, shape, LRG_DYNAMICS_BODY_DYNAMIC, 0.014f, up, NULL, &id, NULL);
		lrg_dynamics_world_set_damping (lab.world, id, 0.0f, 0.0f, NULL);
		for (k = 0; k < 300; k++)
			lab_step (&lab, 1.0f / 60.0f);
		lrg_dynamics_world_get_linear_velocity (lab.world, id, v, NULL);
		lift = (air.density * 0.0141372 - 0.014) * 9.81;
		physics_check ("forces", "Balloon with helium rises at", "lift against drag", "m/s",
		               sqrt (2.0 * lift / (air.density * 0.42 * 0.0706858)),
		               v[1], 0.06 * fabs (sqrt (2.0 * lift / (air.density * 0.42 * 0.0706858))));
		clear_lab (&lab);
	}
}

/* A sheet of paper sways as it falls, a card turns over and over.  Belmonte,
 * Eisenberg and Moses 1998: the change comes where Fr = sqrt (M / (rho L^2 w))
 * is 0.67 +- 0.05. */
static void
fall (const gchar *what,
      gfloat       length,
      gfloat       width,
      gfloat       weight,          /* kg/m2 */
      gboolean     tumbles)
{
	const gfloat               dt = 1.0f / 240.0f;
	Lab                        lab = make_lab (0.0f, dt);
	g_autoptr(LrgPhysicsShape) shape = lrg_physics_shape_new_box (0.5f * length, 0.0005f, 0.5f * width);
	const gfloat               at[3] = { 0.0f, 100.0f, 0.0f };
	const gfloat               axis[3] = { 0.0f, 0.0f, 1.0f };
	g_autoptr(GError)          error = NULL;
	gfloat                     turn[4];
	gfloat                     p[3];
	gdouble                    angle = 0.3;
	gdouble                    turned = 0.0;
	gdouble                    most = 0.0;
	guint                      swings = 0;
	gdouble                    last = 0.0;
	guint                      id;
	guint                      i;

	lrg_math3d_quat_from_axis_angle (axis, 0.3f, turn);
	lrg_dynamics_world_add_body (lab.world, shape, LRG_DYNAMICS_BODY_DYNAMIC, weight * length * width, at, turn, &id, &error);
	g_assert_no_error (error);
	lrg_dynamics_world_set_damping (lab.world, id, 0.0f, 0.0f, NULL);
	for (i = 0; i < 1200; i++)
	{
		gfloat w[3];

		lab_step (&lab, dt);
		lrg_dynamics_world_get_angular_velocity (lab.world, id, w, NULL);
		angle += w[2] * dt;
		turned = MAX (turned, fabs (angle));
		if (i > 240)
			most = MAX (most, fabs (angle));
		if (w[2] * last < 0.0)
			swings++;
		if (w[2] != 0.0f)
			last = w[2];
	}
	lrg_dynamics_world_get_position (lab.world, id, p, NULL);
	g_test_message ("%s: Fr %.2f, %u swings, turned %.1f times, %.2f m/s down, %.1f m aside", what,
	                sqrt (weight / (1.2 * length)), swings, turned / (2.0 * G_PI), (100.0 - p[1]) / 5.0, (gdouble) p[0]);
	if (tumbles)
		g_assert_cmpfloat (turned, >, 2.0 * 2.0 * G_PI);
	else
	{
		g_assert_cmpfloat (turned, <, G_PI);
		g_assert_cmpuint (swings, >=, 4);
	}
	/* slower than a plate that falls flat would, or not much faster */
	g_assert_cmpfloat ((100.0 - p[1]) / 5.0, <, 3.0 * sqrt (2.0 * weight * 9.81 / (1.2 * 1.17)));
	clear_lab (&lab);
}

static void
test_sheets (void)
{
	fall ("sheet of paper, 21 x 30 cm, 80 g/m2", 0.21f, 0.297f, 0.08f, FALSE);
	fall ("playing card, 5.7 x 8.9 cm, 310 g/m2", 0.057f, 0.089f, 0.31f, TRUE);
}

/* A box on the ground tips when the wind turns it over its edge harder than
 * its weight holds it: C h^2 / 2 b q = m g d / 2. */
static void
test_tipping (void)
{
	const gfloat               h = 1.0f;
	const gfloat               d = 0.4f;
	const gfloat               mass = 6.0f;
	g_autoptr(LrgPhysicsShape) shape = lrg_physics_shape_new_box (0.5f * d, 0.5f * h, 0.5f * d);
	const gfloat               wind[3] = { 1.0f, 0.0f, 0.0f };
	gfloat                     force[3];
	gfloat                     torque[3];
	gdouble                    want;
	gdouble                    speed;
	gdouble                    tipped = 0.0;

	/* C A / 2 rho of the box, from what a wind of 1 m/s does to it */
	lrg_air_drag_on_shape (shape, 1.194f, wind, NULL, 0.005f, force, torque);
	want = sqrt (mass * 9.81 * d / (force[0] * h));
	near ("coefficient of a tall box", force[0] / (0.5 * 1.194 * h * d), 1.1, 0.1);
	for (speed = 0.8 * want; speed < 1.4 * want && tipped == 0.0; speed += 0.025 * want)
	{
		Lab               lab = make_lab (0.0f, 1.0f / 120.0f);
		const gfloat      up[3] = { 0.0f, 1.0f, 0.0f };
		const gfloat      at[3] = { 0.0f, 100.0f + 0.5f * h, 0.0f };
		g_autoptr(GError) error = NULL;
		gfloat            q[4];
		guint             id;
		guint             ground;
		guint             i;

		/* 100 m up the profile is even over the box */
		lrg_air_wind_set_velocity (lrg_air_flow_get_wind (lab.flow), (gfloat) (speed * log (10.05 / 0.05) / log (100.55 / 0.05)), 0.0f);
		lrg_dynamics_world_add_plane (lab.world, up, 100.0f, &ground, &error);
		g_assert_no_error (error);
		lrg_dynamics_world_add_body (lab.world, shape, LRG_DYNAMICS_BODY_DYNAMIC, mass, at, NULL, &id, &error);
		g_assert_no_error (error);
		lrg_dynamics_world_set_body_material (lab.world, id, 5.0f, 0.0f, NULL);
		lrg_dynamics_world_set_body_material (lab.world, ground, 5.0f, 0.0f, NULL);
		for (i = 0; i < 600; i++)
			lab_step (&lab, 1.0f / 120.0f);
		lrg_dynamics_world_get_orientation (lab.world, id, q, NULL);
		if (fabsf (q[3]) < 0.95f)
			tipped = speed;
		clear_lab (&lab);
	}
	physics_check ("forces", "Wind that tips a box", "moments", "m/s",
	               want,
	               tipped, 0.07 * fabs (want));
}

static guint
box (LrgAirGrid *grid,
     gfloat      x0,
     gfloat      y0,
     gfloat      z0,
     gfloat      x1,
     gfloat      y1,
     gfloat      z1)
{
	const gfloat half[3] = { 0.5f * (x1 - x0), 0.5f * (y1 - y0), 0.5f * (z1 - z0) };
	gfloat       m[16];

	lrg_math3d_identity (m);
	m[12] = 0.5f * (x0 + x1);
	m[13] = 0.5f * (y0 + y1);
	m[14] = 0.5f * (z0 + z1);
	return lrg_air_grid_add_box (grid, half, m, 1);
}

/* A closed door of 1 x 2 m between two rooms, 100 Pa more in one. */
static void
test_door (void)
{
	const gfloat               min[3] = { -2.0f, -2.0f, -2.0f };
	const gfloat               size[3] = { 14.0f, 8.0f, 8.0f };
	g_autoptr(LrgAirGrid)      grid = lrg_air_grid_new (min, size, 0.125f);
	g_autoptr(LrgAirFlow)      flow = NULL;
	g_autoptr(LrgAirForces)    forces = NULL;
	g_autoptr(LrgAirSnapshot)  snap = NULL;
	g_autoptr(LrgDynamicsWorld) world = lrg_dynamics_world_new ();
	g_autoptr(LrgPhysicsShape) leaf = lrg_physics_shape_new_box (0.02f, 1.0f, 0.5f);
	const gfloat               in_a[3] = { 2.0f, 1.5f, 0.6f };
	const gfloat               in_b[3] = { 6.0f, 1.5f, 0.6f };
	const gfloat               at[3] = { 4.125f, 1.0f, 2.0f };
	LrgAirSample               air;
	gfloat                     force[3];
	guint                      id;
	guint                      i;

	box (grid, -0.25f, -0.25f, -0.25f, 8.5f, 0.0f, 4.25f);
	box (grid, -0.25f, 3.0f, -0.25f, 8.5f, 3.25f, 4.25f);
	box (grid, -0.25f, 0.0f, -0.25f, 8.5f, 3.0f, 0.0f);
	box (grid, -0.25f, 0.0f, 4.0f, 8.5f, 3.0f, 4.25f);
	box (grid, -0.25f, 0.0f, 0.0f, 0.0f, 3.0f, 4.0f);
	box (grid, 8.25f, 0.0f, 0.0f, 8.5f, 3.0f, 4.0f);
	box (grid, 4.0f, 2.0f, 0.0f, 4.25f, 3.0f, 4.0f);
	box (grid, 4.0f, 0.0f, 0.0f, 4.25f, 2.0f, 1.5f);
	box (grid, 4.0f, 0.0f, 2.5f, 4.25f, 2.0f, 4.0f);
	box (grid, 4.105f, 0.0f, 1.5f, 4.145f, 2.0f, 2.5f);
	while (lrg_air_grid_update (grid))
		;
	snap = lrg_air_grid_ref_snapshot (grid);
	flow = lrg_air_flow_new (grid);
	lrg_air_sample_init_standard (&air, 101325.0, 293.15, 0.5);
	lrg_air_gas_fill (lrg_air_flow_get_gas (flow), lrg_air_snapshot_get_room_at (snap, in_b), &air);
	lrg_air_sample_init_standard (&air, 101425.0, 293.15 * 101425.0 / 101325.0, 0.5);
	g_assert_true (lrg_air_gas_fill (lrg_air_flow_get_gas (flow), lrg_air_snapshot_get_room_at (snap, in_a), &air));
	g_object_set (lrg_air_flow_get_gas (flow), "wall-heat", FALSE, NULL);
	lrg_air_flow_step (flow, 0.0);
	forces = lrg_air_forces_new (flow);
	lrg_dynamics_world_add_body (world, leaf, LRG_DYNAMICS_BODY_DYNAMIC, 20.0f, at, NULL, &id, NULL);
	/* held by its frame: at first a part of it would go into the air that a
	 * door that moves takes along */
	for (i = 0; i < 6; i++)
		lrg_air_forces_apply (forces, world, 1.0f / 60.0f);
	g_assert_true (lrg_air_forces_get_body_force (forces, id, force, NULL));
	physics_check ("forces", "Door of 2 m² with 100 Pa on it", "pressure times area", "N",
	               200.0,
	               force[0], 0.02 * fabs (200.0));
	g_assert_cmpfloat (fabsf (force[2]), <, 1.0f);
}

/* A person in a gale: Penwarden: 0.6 m2.  Half a person's weight at 32 m/s. */
static void
test_person (void)
{
	const gfloat wind[3] = { 20.0f, 0.0f, 0.0f };
	gfloat       force[3];

	lrg_air_drag_on_person (1.2f, wind, force);
	physics_check ("forces", "Person in 20 m/s, 0.6 m² of drag", "0.5 rho Cd A v²", "N",
	               0.5 * 1.2 * 0.6 * 400.0,
	               force[0], 0.001 * fabs (0.5 * 1.2 * 0.6 * 400.0));
}

/* A sheet of paper on a table: 0.3 of the pressure of the wind has to carry
 * 80 g/m2, that is a wind of 2.1 m/s; a tile of 20 kg/m2 stays in a storm. */
static void
test_uplift (void)
{
	const gfloat speeds[2] = { 1.2f, 5.0f };
	guint        turn;

	for (turn = 0; turn < 3; turn++)
	{
		const gboolean             tile = turn == 2;
		const gfloat               speed = tile ? 25.0f : speeds[turn];
		Lab                        lab = make_lab (0.0f, 1.0f / 60.0f);
		g_autoptr(LrgPhysicsShape) sheet = lrg_physics_shape_new_box (0.105f, 0.002f, 0.148f);
		const gfloat               up[3] = { 0.0f, 1.0f, 0.0f };
		const gfloat               at[3] = { 0.0f, 100.002f, 0.0f };
		gfloat                     p[3];
		guint                      ground;
		guint                      id;
		guint                      i;

		lrg_air_wind_set_velocity (lrg_air_flow_get_wind (lab.flow), (gfloat) (speed * log (10.05 / 0.05) / log (100.0 / 0.05)), 0.0f);
		lrg_dynamics_world_add_plane (lab.world, up, 100.0f, &ground, NULL);
		lrg_dynamics_world_add_body (lab.world, sheet, LRG_DYNAMICS_BODY_DYNAMIC, tile ? 1.2f : 0.005f, at, NULL, &id, NULL);
		lrg_dynamics_world_set_body_material (lab.world, id, 0.5f, 0.0f, NULL);
		lrg_dynamics_world_set_body_material (lab.world, ground, 0.5f, 0.0f, NULL);
		for (i = 0; i < 120; i++)
			lab_step (&lab, 1.0f / 60.0f);
		lrg_dynamics_world_get_position (lab.world, id, p, NULL);
		g_test_message ("%s at %.1f m/s: went %.2f m in 2 s", tile ? "tile" : "sheet", (gdouble) speed, (gdouble) p[0]);
		if (turn == 1)
			g_assert_cmpfloat (p[0], >, 1.0f);
		else
			g_assert_cmpfloat (fabsf (p[0]), <, 0.05f);
		clear_lab (&lab);
	}
}

/* What lies still falls asleep in a breeze, and 300 bodies cost little. */
static void
test_many (void)
{
	Lab                        lab = make_lab (3.0f, 1.0f / 60.0f);
	g_autoptr(LrgPhysicsShape) heavy = lrg_physics_shape_new_box (0.25f, 0.25f, 0.25f);
	const gfloat               up[3] = { 0.0f, 1.0f, 0.0f };
	gboolean                   asleep = FALSE;
	gint64                     start;
	gdouble                    us = G_MAXDOUBLE;
	guint                      first = 0;
	guint                      ground;
	guint                      i;

	lrg_dynamics_world_add_plane (lab.world, up, 0.0f, &ground, NULL);
	for (i = 0; i < 300; i++)
	{
		const gfloat at[3] = { 2.0f * (gfloat) (i % 20u), 0.25f, 2.0f * (gfloat) (i / 20u) };
		guint        id;

		lrg_dynamics_world_add_body (lab.world, heavy, LRG_DYNAMICS_BODY_DYNAMIC, 60.0f, at, NULL, &id, NULL);
		if (i == 0)
			first = id;
	}
	for (i = 0; i < 240; i++)
		lab_step (&lab, 1.0f / 60.0f);
	lrg_dynamics_world_get_sleeping (lab.world, first, &asleep, NULL);
	g_assert_true (asleep);
	for (i = 0; i < 100; i++)
	{
		start = g_get_monotonic_time ();
		lrg_air_forces_apply (lab.forces, lab.world, 1.0f / 60.0f);
		us = MIN (us, (gdouble) (g_get_monotonic_time () - start));
	}
	g_test_message ("300 boxes: %.0f us", us);
	if (g_getenv ("LRG_TEST_MEMCHECK") == NULL)
		g_assert_cmpfloat (us, <, 4000.0 * lrg_test_pace ());
	clear_lab (&lab);
}

/* A crate that broke is made of hulls: one as large as a box feels the wind as
 * the box does, and half of it along a diagonal cut feels less. */
static void
test_hull (void)
{
	const gfloat               half[3] = { 0.3f, 0.2f, 0.1f };
	const gfloat               wind[3] = { 8.0f, 2.0f, -5.0f };
	gfloat                     corners[24];
	g_autoptr(LrgPhysicsShape) box = lrg_physics_shape_new_box (half[0], half[1], half[2]);
	g_autoptr(LrgPhysicsShape) hull = NULL;
	gfloat                     force[2][3];
	gfloat                     torque[2][3];
	guint                      i;
	guint                      k;

	for (i = 0; i < 8; i++)
		for (k = 0; k < 3; k++)
			corners[3u * i + k] = (i >> k & 1u) ? half[k] : -half[k];
	hull = lrg_physics_shape_new_convex_hull (corners, 24, 0.0f, NULL);
	g_assert_nonnull (hull);
	lrg_air_drag_on_shape (box, 1.2f, wind, NULL, 0.01f, force[0], torque[0]);
	lrg_air_drag_on_shape (hull, 1.2f, wind, NULL, 0.01f, force[1], torque[1]);
	g_test_message ("box %.3f %.3f %.3f N, hull %.3f %.3f %.3f", (gdouble) force[0][0], (gdouble) force[0][1], (gdouble) force[0][2],
	                (gdouble) force[1][0], (gdouble) force[1][1], (gdouble) force[1][2]);
	for (k = 0; k < 3; k++)
		g_assert_cmpfloat (fabsf (force[0][k] - force[1][k]), <, 0.02f * fabsf (force[0][k]) + 1e-4f);
}

/* A heap of a thousand papers: each looks at its own contacts, not at those of
 * all.  Against 100 papers of the same heap ten times as many may take some
 * twenty times as long, not a hundred. */
static void
test_heap (void)
{
	const guint counts[2] = { 100, 1000 };
	gdouble     best[2] = { G_MAXDOUBLE, G_MAXDOUBLE };
	guint       turn;

	if (g_getenv ("LRG_TEST_MEMCHECK") != NULL)
	{
		g_test_skip ("measures time");
		return;
	}
	for (turn = 0; turn < 2; turn++)
	{
		g_autoptr(LrgDynamicsWorld) world = lrg_dynamics_world_new ();
		g_autoptr(LrgAirFlow)       flow = lrg_air_flow_new (NULL);
		g_autoptr(LrgAirForces)     forces = lrg_air_forces_new (flow);
		g_autoptr(LrgPhysicsShape)  ground = lrg_physics_shape_new_box (50.0f, 0.5f, 50.0f);
		g_autoptr(LrgPhysicsShape)  paper = lrg_physics_shape_new_box (0.15f, 0.001f, 0.105f);
		const gfloat                at[3] = { 0.0f, -0.5f, 0.0f };
		guint                       id;
		guint                       i;

		lrg_air_wind_set_velocity (lrg_air_flow_get_wind (flow), 6.0f, 0.0f);
		g_assert_true (lrg_dynamics_world_add_body (world, ground, LRG_DYNAMICS_BODY_STATIC, 0.0f, at, NULL, &id, NULL));
		for (i = 0; i < counts[turn]; i++)
		{
			const gfloat place[3] = { (gfloat) (i % 25u) * 0.2f, 0.002f + 0.003f * (gfloat) (i / 250u), (gfloat) (i / 25u % 10u) * 0.15f };

			g_assert_true (lrg_dynamics_world_add_body (world, paper, LRG_DYNAMICS_BODY_DYNAMIC, 0.005f, place, NULL, &id, NULL));
		}
		for (i = 0; i < 40; i++)
		{
			gint64 start;

			lrg_air_flow_step (flow, 1.0 / 60.0);
			g_assert_true (lrg_dynamics_world_step (world, 1.0f / 60.0f, NULL, NULL));
			start = g_get_monotonic_time ();
			(void) lrg_air_forces_apply (forces, world, 1.0f / 60.0f);
			best[turn] = MIN (best[turn], (gdouble) (g_get_monotonic_time () - start) * 1e-3);
		}
	}
	g_test_message ("%.2f ms for 100 papers, %.2f for 1000", best[0], best[1]);
	g_assert_cmpfloat (best[1], <, 25.0 * best[0]);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/air-forces/coefficients", test_coefficients);
	g_test_add_func ("/air-forces/terminal", test_terminal);
	g_test_add_func ("/air-forces/sheets", test_sheets);
	g_test_add_func ("/air-forces/tipping", test_tipping);
	g_test_add_func ("/air-forces/door", test_door);
	g_test_add_func ("/air-forces/person", test_person);
	g_test_add_func ("/air-forces/uplift", test_uplift);
	g_test_add_func ("/air-forces/many", test_many);
	g_test_add_func ("/air/forces/hull", test_hull);
	g_test_add_func ("/air-forces/heap", test_heap);
	return g_test_run ();
}
