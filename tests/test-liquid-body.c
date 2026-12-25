/* test-liquid-body.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Bodies in liquid, against Archimedes and published numbers.
 */

#include <math.h>
#include <string.h>
#include <libregnum.h>
#include "lrg-physics-check.h"

#define G (9.81)
#define RHO (998.2)

static guint the_body;

static LrgDynamicsWorld *
new_world (gfloat dt)
{
	LrgDynamicsWorld *world = lrg_dynamics_world_new ();
	const gfloat      down[3] = { 0.0f, (gfloat) -G, 0.0f };

	g_assert_true (lrg_dynamics_world_set_gravity (world, down, NULL));
	g_assert_true (lrg_dynamics_world_set_step_limits (world, dt, 8, NULL));
	return world;
}

static LrgBuoyancy *
new_sea (LrgDynamicsWorld *world,
         const gchar      *liquid)
{
	const gfloat              lo[3] = { -500.0f, -500.0f, -500.0f };
	const gfloat              hi[3] = { 500.0f, 0.0f, 500.0f };
	g_autoptr(LrgLiquid)      what = lrg_liquid_new_preset (liquid);
	g_autoptr(LrgLiquidBasin) sea = lrg_liquid_basin_new (what, lo, hi);
	LrgBuoyancy              *buoyancy = lrg_buoyancy_new (world);

	lrg_buoyancy_add_field (buoyancy, LRG_LIQUID_FIELD (sea));
	return buoyancy;
}

static void
add_body (LrgDynamicsWorld *world,
          LrgPhysicsShape  *shape,
          gdouble           density,
          gfloat            y,
          const gfloat     *rotation)
{
	const gfloat      at[3] = { 0.0f, y, 0.0f };
	g_autoptr(GError) error = NULL;

	lrg_dynamics_world_add_body (world, shape, LRG_DYNAMICS_BODY_DYNAMIC,
	                             (gfloat) (density * lrg_physics_shape_get_volume (shape)), at, rotation, &the_body,
	                             &error);
	g_assert_no_error (error);
}

static void
run (LrgDynamicsWorld *world,
     gdouble           seconds,
     gfloat            dt)
{
	guint n = (guint) (seconds / dt + 0.5);

	while (n-- > 0)
		g_assert_true (lrg_dynamics_world_step (world, dt, NULL, NULL));
}

static void
test_volumes (void)
{
	g_autoptr(LrgPhysicsShape) ball = lrg_physics_shape_new_sphere (0.3f);
	g_autoptr(LrgPhysicsShape) box = lrg_physics_shape_new_box (0.5f, 0.2f, 0.3f);
	g_autoptr(LrgPhysicsShape) pill = lrg_physics_shape_new_capsule (0.1f, 0.4f);
	g_autoptr(LrgPhysicsShape) can = lrg_physics_shape_new_cylinder (0.2f, 0.3f);
	g_autoptr(LrgPhysicsShape) pair = lrg_physics_shape_new_compound ();
	g_autoptr(LrgPhysicsShape) hull = NULL;
	g_autoptr(LrgPhysicsShape) plane = NULL;
	const gfloat               up[3] = { 0.0f, 1.0f, 0.0f };
	const gfloat               left[3] = { -2.0f, 0.0f, 0.0f };
	const gfloat               right[3] = { 2.0f, 0.0f, 0.0f };
	const gfloat               none[3] = { 0.0f, 0.0f, 0.0f };
	const gfloat               one[3] = { 1.0f, 1.0f, 1.0f };
	const gfloat               tetra[12] = { 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0, 1 };
	LrgLiquidSubmerged         wet;
	gfloat                     m[16];
	gfloat                     q[4];
	guint                      i;

	/* a ball sunk to h: pi h2 (3 r - h) / 3 */
	for (i = 1; i <= 12; i++)
	{
		gdouble h = 0.05 * i;
		gdouble v = G_PI * h * h * (0.9 - h) / 3.0;

		g_assert_true (lrg_liquid_submerge_shape (ball, NULL, (gfloat) (h - 0.3), &wet));
		g_test_message ("ball sunk %.2f m: %.5f m3, true %.5f", h, wet.volume, v);
		g_assert_cmpfloat_with_epsilon (wet.volume, v, 0.01 * 4.0 / 3.0 * G_PI * 0.027);
	}
	g_assert_cmpfloat_with_epsilon (wet.volume, 4.0 / 3.0 * G_PI * 0.027, 1e-5);
	/* half a ball: its middle is 3/8 r down */
	g_assert_true (lrg_liquid_submerge_shape (ball, NULL, 0.0f, &wet));
	g_assert_cmpfloat_with_epsilon (wet.center[1], -0.1125, 0.002);
	g_assert_cmpfloat_with_epsilon (wet.waterplane, G_PI * 0.09, 0.004);

	/* a box turned by 45 degrees and half under: exactly half */
	lrg_math3d_quat_from_axis_angle ((const gfloat[3]) { 0, 0, 1 }, (gfloat) (G_PI / 4.0), q);
	lrg_math3d_compose_quat (none, q, one, m);
	g_assert_true (lrg_liquid_submerge_shape (box, m, 0.0f, &wet));
	g_assert_cmpfloat_with_epsilon (wet.volume, 0.12, 1e-5);
	g_assert_cmpfloat_with_epsilon (wet.total_volume, 0.24, 1e-5);
	/* the cut of a bar 0.4 high at 45 degrees, 0.6 deep */
	g_assert_cmpfloat_with_epsilon (wet.waterplane, 0.4 * sqrt (2.0) * 0.6, 1e-4);
	g_assert_true (lrg_liquid_submerge_shape (box, NULL, 9.0f, &wet));
	g_assert_cmpfloat_with_epsilon (wet.wet_area, 2.0 * (1.0 * 0.4 + 1.0 * 0.6 + 0.4 * 0.6), 1e-4);

	g_assert_true (lrg_liquid_submerge_shape (pill, NULL, 9.0f, &wet));
	g_assert_cmpfloat_with_epsilon (wet.volume, G_PI * 0.01 * 0.8 + 4.0 / 3.0 * G_PI * 0.001, 1e-5);
	g_assert_true (lrg_liquid_submerge_shape (can, NULL, 0.1f, &wet));
	g_assert_cmpfloat_with_epsilon (wet.volume, G_PI * 0.04 * 0.4, 1e-4);

	/* a tetrahedron cut at half its height keeps 7 / 8 */
	hull = lrg_physics_shape_new_convex_hull (tetra, 12, 0.0f, NULL);
	g_assert_nonnull (hull);
	g_assert_true (lrg_liquid_submerge_shape (hull, NULL, 0.5f, &wet));
	g_assert_cmpfloat_with_epsilon (wet.volume, 7.0 / 48.0, 1e-5);

	lrg_physics_shape_compound_add_child (pair, ball, left, NULL);
	lrg_physics_shape_compound_add_child (pair, box, right, q);
	g_assert_true (lrg_liquid_submerge_shape (pair, NULL, 0.0f, &wet));
	g_assert_cmpfloat_with_epsilon (wet.volume, 0.12 + 2.0 / 3.0 * G_PI * 0.027, 1e-4);

	plane = lrg_physics_shape_new_plane (up, 0.0f);
	g_assert_false (lrg_liquid_submerge_shape (plane, NULL, 0.0f, &wet));
}

/* Drafts: what floats sinks in until it displaces its weight. */
static void
test_draft (void)
{
	const gdouble density[] = { 100.0, 300.0, 500.0, 700.0, 900.0 };
	guint         i;

	for (i = 0; i < G_N_ELEMENTS (density); i++)
	{
		g_autoptr(LrgDynamicsWorld) world = new_world (1.0f / 60.0f);
		g_autoptr(LrgBuoyancy)      sea = new_sea (world, "water");
		g_autoptr(LrgPhysicsShape)  raft = lrg_physics_shape_new_box (1.0f, 0.2f, 1.0f);
		gfloat                      p[3];
		gdouble                     draft;

		add_body (world, raft, density[i], 0.5f, NULL);
		run (world, 60.0, 1.0f / 60.0f);
		lrg_dynamics_world_get_position (world, the_body, p, NULL);
		draft = 0.2 - p[1];
		g_test_message ("raft of %.0f kg/m3: draft %.4f m, true %.4f", density[i], draft, 0.4 * density[i] / RHO);
		physics_check ("water", physics_words ("Raft of %.0f kg/m³, 0.4 m high, draft", density[i]), "Archimedes", "m", 0.4 * density[i] / RHO,
		               draft, 0.001);
		g_assert_cmpfloat_with_epsilon (draft, 0.4 * density[i] / RHO, 0.001);
	}
}

/* Final speeds of balls, up and down, against the drag curve; a cube against
 * the coefficient in White's table. */
static void
test_terminal (void)
{
	const struct { const gchar *liquid; gfloat radius; gdouble density; } balls[] = {
		{ "water", 0.01f, 2600.0 }, { "water", 0.002f, 2600.0 }, { "water", 0.05f, 7850.0 }, { "water", 0.05f, 100.0 },
		{ "honey", 0.01f, 7850.0 }, { "oil", 0.005f, 2600.0 }
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS (balls); i++)
	{
		g_autoptr(LrgDynamicsWorld) world = new_world (1.0f / 240.0f);
		g_autoptr(LrgBuoyancy)      sea = new_sea (world, balls[i].liquid);
		g_autoptr(LrgPhysicsShape)  ball = lrg_physics_shape_new_sphere (balls[i].radius);
		g_autoptr(LrgLiquid)        liquid = lrg_liquid_new_preset (balls[i].liquid);
		gdouble                     want;
		gfloat                      v[3];

		want = -lrg_liquid_settling_speed (liquid, 2.0f * balls[i].radius, (gfloat) balls[i].density, (gfloat) G);
		add_body (world, ball, balls[i].density, -200.0f, NULL);
		run (world, 5.0, 1.0f / 240.0f);
		lrg_dynamics_world_get_linear_velocity (world, the_body, v, NULL);
		g_test_message ("ball of %.0f mm and %.0f kg/m3 in %s: %.4f m/s, true %.4f", 2000.0 * balls[i].radius,
		                balls[i].density, balls[i].liquid, v[1], want);
		physics_check ("water", physics_words ("Ball of %.0f mm, %.0f kg/m³, in %s", 2000.0 * balls[i].radius, (gdouble) balls[i].density, balls[i].liquid), "standard drag curve", "m/s", want,
		               v[1], 0.02 * fabs (want));
		g_assert_cmpfloat_with_epsilon (v[1], want, 0.02 * fabs (want));
	}
	{
		/* Stokes: 2/9 (rho_s - rho) g r2 / mu */
		g_autoptr(LrgLiquid) honey = lrg_liquid_new_preset ("honey");
		gdouble              u = lrg_liquid_settling_speed (honey, 0.002f, 7850.0f, (gfloat) G);

		g_assert_cmpfloat_with_epsilon (u, 2.0 / 9.0 * (7850.0 - honey->density) * G * 1e-6 / honey->viscosity, 0.01 * u);
	}
	{
		g_autoptr(LrgDynamicsWorld) world = new_world (1.0f / 240.0f);
		g_autoptr(LrgBuoyancy)      sea = new_sea (world, "water");
		g_autoptr(LrgPhysicsShape)  cube = lrg_physics_shape_new_box (0.1f, 0.1f, 0.1f);
		gdouble                     want = sqrt (2.0 * (2000.0 - RHO) * G * 0.2 / (RHO * 1.07));
		gfloat                      v[3];

		add_body (world, cube, 2000.0, -100.0f, NULL);
		run (world, 5.0, 1.0f / 240.0f);
		lrg_dynamics_world_get_linear_velocity (world, the_body, v, NULL);
		g_test_message ("cube: %.3f m/s, true %.3f", -v[1], want);
		physics_check ("water", "Cube sinks at", "Hoerner", "m/s", want,
		               -v[1], 0.03 * want);
		g_assert_cmpfloat_with_epsilon (-v[1], want, 0.03 * want);
	}
}

/* Pushed under and let go, a light ball starts with the acceleration that
 * counts half the water it displaces. */
static void
test_added_mass (void)
{
	g_autoptr(LrgDynamicsWorld) world = new_world (1.0f / 1000.0f);
	g_autoptr(LrgBuoyancy)      sea = new_sea (world, "water");
	g_autoptr(LrgPhysicsShape)  ball = lrg_physics_shape_new_sphere (0.1f);
	gdouble                     want = (RHO - 100.0) * G / (100.0 + 0.5 * RHO);
	gfloat                      v[3];

	add_body (world, ball, 100.0, -10.0f, NULL);
	run (world, 0.01, 1.0f / 1000.0f);
	lrg_dynamics_world_get_linear_velocity (world, the_body, v, NULL);
	g_test_message ("start %.2f m/s2, true %.2f", v[1] / 0.01, want);
	physics_check ("water", "Light ball let go under water, start", "added mass of half its volume", "m/s²", want,
	               v[1] / 0.01, 0.03 * want);
	g_assert_cmpfloat_with_epsilon (v[1] / 0.01, want, 0.03 * want);
}

/* A long square bar of density s floats flat or on an edge: flat is stable
 * where the metacentre lies above the middle, GM = 1 / (12 s) - (1 - s) / 2 > 0
 * for sides of 1, which is s < 0.211 or s > 0.789.  And the period of a wide
 * raft's roll follows from GM. */
static gdouble
tilt_after (gdouble s,
            gdouble start,
            gdouble seconds)
{
	g_autoptr(LrgDynamicsWorld) world = new_world (1.0f / 120.0f);
	g_autoptr(LrgBuoyancy)      sea = new_sea (world, "water");
	g_autoptr(LrgPhysicsShape)  bar = lrg_physics_shape_new_box (0.5f, 0.5f, 3.0f);
	gfloat                      q[4];

	lrg_math3d_quat_from_axis_angle ((const gfloat[3]) { 0, 0, 1 }, (gfloat) (start * G_PI / 180.0), q);
	add_body (world, bar, s * RHO, (gfloat) (0.5 - s), q);
	run (world, seconds, 1.0f / 120.0f);
	lrg_dynamics_world_get_orientation (world, the_body, q, NULL);
	return fabs (2.0 * asin (q[2]) * 180.0 / G_PI);
}

static void
test_metacentre (void)
{
	const struct { gdouble s; gboolean flat; } bars[] = {
		{ 0.10, TRUE }, { 0.18, TRUE }, { 0.25, FALSE }, { 0.50, FALSE }, { 0.75, FALSE }, { 0.83, TRUE }, { 0.90, TRUE }
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS (bars); i++)
	{
		gdouble tilt = tilt_after (bars[i].s, 3.0, 120.0);

		g_test_message ("bar of density %.2f: %.1f degrees after 3 (%s)", bars[i].s, tilt, bars[i].flat ? "flat" : "tips");
		if (bars[i].flat)
			g_assert_cmpfloat (tilt, <, 1.0);
		else
			g_assert_cmpfloat (tilt, >, 10.0);
	}
	/* half as heavy as water it lies on its edge */
	g_assert_cmpfloat_with_epsilon (tilt_after (0.5, 3.0, 120.0), 45.0, 1.5);
}

/* Von Karman's blow: the momentum of a heavy ball that enters is shared with
 * the water of a disc as wide as the cut.  Its peak is 8 / pi sin a cos a of
 * the pressure times the shadow, 1.27 at 0.29 r. */
static void
test_slam (void)
{
	g_autoptr(LrgDynamicsWorld) world = new_world (1.0f / 10000.0f);
	g_autoptr(LrgBuoyancy)      sea = new_sea (world, "water");
	g_autoptr(LrgPhysicsShape)  ball = lrg_physics_shape_new_sphere (0.2f);
	const gfloat                v[3] = { 0.0f, -10.0f, 0.0f };
	gdouble                     peak = 0.0;
	gdouble                     at = 0.0;
	guint                       i;

	add_body (world, ball, 1.0e6, 0.2001f, NULL);
	lrg_dynamics_world_set_linear_velocity (world, the_body, v, NULL);
	for (i = 0; i < 200; i++)
	{
		LrgBuoyancyState state;
		gfloat           p[3];

		run (world, 1e-4, 1.0f / 10000.0f);
		lrg_dynamics_world_get_position (world, the_body, p, NULL);
		if (lrg_buoyancy_get_state (sea, the_body, &state) && state.slam[1] > peak)
		{
			peak = state.slam[1];
			at = (0.2 - p[1]) / 0.2;
		}
	}
	peak /= 0.5 * RHO * G_PI * 0.04 * 100.0;
	g_test_message ("slam coefficient %.3f at %.2f r, true 1.273 at 0.29", peak, at);
	physics_check ("water", "Ball that hits the water, slam coefficient", "von Karman 1929, 4 / pi", "", 4.0 / G_PI,
	               peak, 0.08);
	g_assert_cmpfloat_with_epsilon (peak, 4.0 / G_PI, 0.08);
	g_assert_cmpfloat_with_epsilon (at, 1.0 - sqrt (0.5), 0.08);
}

static void
on_splash (LrgBuoyancy     *sea,
           LrgLiquidSplash *splash,
           LrgLiquidSplash *out)
{
	*out = *splash;
}

/* It drifts with the current, sleeps when nothing happens, and says when it
 * falls in. */
/* A choppy sea. */
#define TEST_TYPE_CHOP (test_chop_get_type ())
G_DECLARE_FINAL_TYPE (TestChop, test_chop, TEST, CHOP, GObject)

struct _TestChop
{
	GObject parent_instance;
	gdouble volume;          /* what bodies said they take */
};

static gboolean
test_chop_sample (LrgLiquidField  *field,
                  const gfloat    *point,
                  LrgLiquidSample *out)
{
	memset (out, 0, sizeof *out);
	out->surface = 0.05f * sinf (9.0f * point[0]) + 0.04f * cosf (11.0f * point[2] + 1.0f);
	out->floor = -100.0f;
	out->density = (gfloat) RHO;
	out->viscosity = 1e-3f;
	return TRUE;
}

static void
test_chop_push (LrgLiquidField *field,
                const gfloat   *point,
                gfloat          radius,
                const gfloat   *impulse,
                gfloat          volume)
{
	g_assert_true (isfinite (point[0]) && isfinite (point[2]));
	TEST_CHOP (field)->volume += volume;
}

static void
test_chop_field_init (LrgLiquidFieldInterface *iface)
{
	iface->sample = test_chop_sample;
	iface->push = test_chop_push;
}

G_DEFINE_FINAL_TYPE_WITH_CODE (TestChop, test_chop, G_TYPE_OBJECT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_LIQUID_FIELD, test_chop_field_init))

static void
test_chop_class_init (TestChopClass *klass)
{
}

static void
test_chop_init (TestChop *self)
{
}

/* Boxes go under through a surface that is not flat: nothing can turn them
 * faster than their fall, and what they took of the liquid they give back. */
static void
test_going_under (void)
{
	guint i;

	for (i = 0; i < 24; i++)
	{
		g_autoptr(LrgDynamicsWorld) world = new_world (1.0f / 60.0f);
		g_autoptr(TestChop)         sea = g_object_new (TEST_TYPE_CHOP, NULL);
		LrgBuoyancy                *buoyancy = lrg_buoyancy_new (world);
		g_autoptr(LrgPhysicsShape)  box = lrg_physics_shape_new_box (0.2f, 0.1f, 0.2f);
		gdouble                     worst = 0.0;
		guint                       k;

		lrg_buoyancy_add_field (buoyancy, LRG_LIQUID_FIELD (sea));
		add_body (world, box, 600.0 + 100.0 * i, 0.4f + 0.03f * (gfloat) i, NULL);
		for (k = 0; k < 180; k++)
		{
			gfloat w[3];

			run (world, 1.0 / 60.0, 1.0f / 60.0f);
			lrg_dynamics_world_get_angular_velocity (world, the_body, w, NULL);
			worst = MAX (worst, sqrt (w[0] * w[0] + w[1] * w[1] + w[2] * w[2]));
		}
		/* its edge as fast as it falls, sqrt (2 g 1.1 m) / 0.2 m */
		if (worst > 23.0)
			g_test_message ("%.0f kg/m3 turns at %.1f rad/s", 600.0 + 100.0 * i, worst);
		g_assert_cmpfloat (worst, <, 23.0);
		g_assert_cmpfloat_with_epsilon (sea->volume, i < 4 ? (0.6 + 0.1 * i) / 0.9982 * 0.032 : 0.032, 0.012);
		g_object_unref (buoyancy);
		g_assert_cmpfloat_with_epsilon (sea->volume, 0.0, 1e-6);
	}
	/* nearly flat boxes that sink in flat water have little reason to turn,
	 * also in the step in which the cut through them becomes nothing */
	for (i = 0; i < 300; i++)
	{
		g_autoptr(LrgDynamicsWorld) world = new_world (1.0f / 60.0f);
		g_autoptr(LrgBuoyancy)      sea = new_sea (world, NULL);
		g_autoptr(LrgPhysicsShape)  box = lrg_physics_shape_new_box (0.2f, 0.1f, 0.2f);
		const gfloat                at[3] = { 0.37f * (gfloat) i, 0.3f + 0.0021f * (gfloat) i, 0.11f * (gfloat) i };
		const gfloat                axis[3] = { sinf ((gfloat) i), 0.0f, cosf ((gfloat) i) };
		gfloat                      q[4];
		gfloat                      w[3];
		guint                       k;

		lrg_math3d_quat_from_axis_angle (axis, 0.001f, q);
		lrg_dynamics_world_add_body (world, box, LRG_DYNAMICS_BODY_DYNAMIC, 48.0f, at, q, &the_body, NULL);
		for (k = 0; k < 40; k++)
		{
			run (world, 1.0 / 60.0, 1.0f / 60.0f);
			lrg_dynamics_world_get_angular_velocity (world, the_body, w, NULL);
			/* nor its edge faster than it fell, 3 m/s at 0.2 m */
			g_assert_cmpfloat (fabsf (w[0]) + fabsf (w[1]) + fabsf (w[2]), <, 15.0f);
		}
	}
}

static void
test_drift_and_sleep (void)
{
	g_autoptr(LrgDynamicsWorld) world = new_world (1.0f / 60.0f);
	g_autoptr(LrgBuoyancy)      sea = lrg_buoyancy_new (world);
	g_autoptr(LrgPhysicsShape)  crate = lrg_physics_shape_new_box (0.3f, 0.3f, 0.3f);
	const gfloat                lo[3] = { -500.0f, -5.0f, -500.0f };
	const gfloat                hi[3] = { 500.0f, 0.0f, 500.0f };
	const gfloat                current[3] = { 0.8f, 0.0f, -0.3f };
	const gfloat                still[3] = { 0.0f, 0.0f, 0.0f };
	g_autoptr(LrgLiquidBasin)   river = lrg_liquid_basin_new (NULL, lo, hi);
	LrgLiquidSplash             splash = { 0 };
	LrgBuoyancyState            state;
	LrgLiquidSample             sample;
	gboolean                    sleeping = FALSE;
	gfloat                      v[3];

	g_assert_cmpfloat (lrg_liquid_basin_get_liquid (river)->density, >, 990.0f);
	g_assert_false (lrg_liquid_field_sample (LRG_LIQUID_FIELD (river), (const gfloat[3]) { 0, -9, 0 }, &sample));
	g_assert_true (lrg_liquid_field_sample (LRG_LIQUID_FIELD (river), (const gfloat[3]) { 0, 2, 0 }, &sample));
	g_assert_cmpfloat (sample.surface, ==, 0.0f);
	lrg_liquid_field_push (LRG_LIQUID_FIELD (river), still, 1.0f, still, 0.0f);
	lrg_liquid_basin_set_current (river, current);
	lrg_buoyancy_add_field (sea, LRG_LIQUID_FIELD (river));
	g_signal_connect (sea, "splash", G_CALLBACK (on_splash), &splash);
	add_body (world, crate, 400.0, 1.3f, NULL);
	run (world, 120.0, 1.0f / 60.0f);
	g_assert_cmpuint (splash.body, ==, the_body);
	g_test_message ("splash at %.2f m/s", splash.velocity[1]);
	g_assert_cmpfloat_with_epsilon (splash.velocity[1], -sqrt (2.0 * G * 1.0), 0.25);
	lrg_dynamics_world_get_linear_velocity (world, the_body, v, NULL);
	g_test_message ("drift %.3f %.3f %.3f", v[0], v[1], v[2]);
	g_assert_cmpfloat_with_epsilon (v[0], 0.8f, 0.03f);
	g_assert_cmpfloat_with_epsilon (v[2], -0.3f, 0.03f);

	lrg_liquid_basin_set_current (river, still);
	run (world, 1200.0, 1.0f / 60.0f);
	lrg_dynamics_world_get_sleeping (world, the_body, &sleeping, NULL);
	lrg_dynamics_world_get_linear_velocity (world, the_body, v, NULL);
	g_test_message ("asleep: %d, %g m/s", sleeping, sqrt (v[0] * v[0] + v[1] * v[1] + v[2] * v[2]));
	g_assert_true (lrg_buoyancy_get_state (sea, the_body, &state));
	g_assert_cmpfloat_with_epsilon (state.submerged, 400.0 / RHO, 0.005);
	g_assert_true (sleeping);
	lrg_liquid_basin_set_current (river, current);
	run (world, 1.0, 1.0f / 60.0f);
	lrg_dynamics_world_get_sleeping (world, the_body, &sleeping, NULL);
	g_assert_false (sleeping);

	lrg_buoyancy_set_body_enabled (sea, the_body, FALSE);
	run (world, 1.0, 1.0f / 60.0f);
	lrg_dynamics_world_get_linear_velocity (world, the_body, v, NULL);
	g_assert_cmpfloat (v[1], <, -8.0f);
	g_assert_false (lrg_buoyancy_get_state (sea, the_body, &state));
	lrg_buoyancy_set_body_enabled (sea, the_body, TRUE);
	lrg_buoyancy_remove_field (sea, LRG_LIQUID_FIELD (river));
	run (world, 0.1, 1.0f / 60.0f);
	g_assert_false (lrg_buoyancy_get_state (sea, the_body, &state));
}

/* In drawn water: its outline, its waves, the direction of a river. */
static void
test_water_component (void)
{
	g_autoptr(LrgWaterComponent) water = lrg_water_component_new ();
	g_autoptr(LrgLiquidBasin)    basin = lrg_liquid_basin_new_from_water (NULL, water, 2.0f);
	const gfloat                 current[3] = { 1.5f, 0.0f, 0.0f };
	LrgWaterBody                *body = lrg_water_component_get_body (water);
	LrgLiquidSample              s;
	gfloat                       h;

	g_assert_true (lrg_water_component_level_at (water, 0.3f, 0.2f, &h));
	g_assert_true (lrg_liquid_field_sample (LRG_LIQUID_FIELD (basin), (const gfloat[3]) { 0.3f, 0.0f, 0.2f }, &s));
	g_assert_cmpfloat (s.surface, ==, h);
	g_assert_false (lrg_liquid_field_sample (LRG_LIQUID_FIELD (basin), (const gfloat[3]) { 1e6f, 0.0f, 0.2f }, &s));

	lrg_water_body_set_shape (body, LRG_WATER_BODY_RIVER);
	lrg_water_body_clear_points (body);
	lrg_water_body_add_point (body, 0.0f, 0.0f, 0.0f, 4.0f);
	lrg_water_body_add_point (body, 0.0f, 0.0f, 20.0f, 4.0f);
	lrg_water_body_set_wave_count (body, 0);
	lrg_water_component_rebuild (water);
	lrg_liquid_basin_set_current (basin, current);
	g_assert_true (lrg_liquid_field_sample (LRG_LIQUID_FIELD (basin), (const gfloat[3]) { 0.3f, 0.0f, 9.0f }, &s));
	g_assert_cmpfloat_with_epsilon (s.velocity[2], 1.5f, 1e-3f);
	g_assert_cmpfloat_with_epsilon (s.velocity[0], 0.0f, 1e-3f);
}

/* Laws and tables of LrgLiquid. */
static void
test_liquid (void)
{
	const gchar * const *names = lrg_liquid_list_presets ();
	g_autoptr(LrgLiquid) water = lrg_liquid_new_preset (NULL);
	LrgLiquidHearing     hearing;
	gfloat               t = 293.15f;
	gdouble              vapour = 0.0;
	gdouble              seconds = 0.0;
	guint                i;

	for (i = 0; names[i] != NULL; i++)
	{
		g_autoptr(LrgLiquid) l = lrg_liquid_new_preset (names[i]);

		g_assert_nonnull (l);
		g_assert_cmpfloat (l->density, >, 100.0f);
	}
	g_assert_null (lrg_liquid_new_preset ("custard"));

	/* Morrison's curve against Schlichting's: 24 / Re, 0.4 at 10000, the drop */
	g_assert_cmpfloat_with_epsilon (lrg_liquid_sphere_drag (0.01f), 2400.0, 30.0);
	g_assert_cmpfloat_with_epsilon (lrg_liquid_sphere_drag (100.0f), 1.09, 0.08);
	g_assert_cmpfloat_with_epsilon (lrg_liquid_sphere_drag (1e4f), 0.41, 0.03);
	g_assert_cmpfloat_with_epsilon (lrg_liquid_sphere_drag (1e5f), 0.4247, 0.002);
	g_assert_cmpfloat_with_epsilon (lrg_liquid_sphere_drag (5e5f), 0.0877, 0.002);

	/* Minnaert: 3.26 kHz mm */
	g_assert_cmpfloat_with_epsilon (lrg_liquid_bubble_frequency (water, 0.001f, 0.0f), 3283.0, 25.0);
	g_assert_cmpfloat_with_epsilon (lrg_liquid_bubble_frequency (water, 0.001f, 10.33f) /
	                                lrg_liquid_bubble_frequency (water, 0.001f, 0.0f), sqrt (2.0), 0.005);
	for (i = 1; i <= 10; i++)
	{
		gdouble r = 0.001 * i;
		gdouble doel = 0.13 / r + 0.0072 * pow (r, -1.5);

		g_test_message ("bubble %u mm: damping %.0f 1/s, van den Doel %.0f", i, lrg_liquid_bubble_damping (water, (gfloat) r), doel);
		g_assert_cmpfloat_with_epsilon (lrg_liquid_bubble_damping (water, (gfloat) r) / doel, 1.0, 0.25);
	}
	/* Clift, Grace and Weber: 0.21 to 0.25 m/s between 4 and 8 mm; caps
	 * 0.71 sqrt (g d) */
	for (i = 4; i <= 8; i++)
	{
		gdouble u = lrg_liquid_bubble_rise_speed (water, 0.001f * i, (gfloat) G);

		g_test_message ("bubble of %u mm rises %.3f m/s", i, u);
		physics_check ("bubbles", physics_words ("Bubble of %u mm rises", i), "Clift, Grace and Weber 1978", "m/s", 0.235,
		               u, 0.025);
		g_assert_cmpfloat_with_epsilon (u, 0.235, 0.025);
	}
	g_assert_cmpfloat_with_epsilon (lrg_liquid_bubble_rise_speed (water, 0.05f, (gfloat) G), 0.711 * sqrt (G * 0.05), 0.01);

	/* a litre on 2 kW: 334 kJ to the boil, then 0.89 g/s */
	while (t < 373.0f && seconds < 1000.0)
	{
		vapour += lrg_liquid_boil_rate (water, 1.0f, &t, 2000.0f, 101325.0f, 1.0f);
		seconds += 1.0;
	}
	g_test_message ("boils after %.0f s", seconds);
	physics_check ("bubbles", "A litre at 2 kW boils after", "heat of water", "s", 4184.0 * 80.0 / 2000.0,
	               seconds, 2.0);
	g_assert_cmpfloat_with_epsilon (seconds, 4184.0 * 80.0 / 2000.0, 2.0);
	g_assert_cmpfloat_with_epsilon (vapour, 0.0, 1e-3);
	lrg_liquid_boil_rate (water, 1.0f, &t, 2000.0f, 101325.0f, 1.0f);
	g_assert_cmpfloat_with_epsilon (lrg_liquid_boil_rate (water, 1.0f, &t, 2000.0f, 101325.0f, 1.0f), 0.886e-3, 1e-5);
	/* 70.1 kPa, 3000 m up: 90 degrees */
	lrg_liquid_boil_rate (water, 1.0f, &t, 1.0f, 70100.0f, 1.0f);
	g_test_message ("boils at %.1f C on a mountain", t - 273.15f);
	physics_check ("bubbles", "Water at 70.1 kPa boils at", "steam tables", "°C", 90.0,
	               t - 273.15, 0.7);
	g_assert_cmpfloat_with_epsilon (t - 273.15f, 90.0, 0.7);
	g_assert_cmpfloat_with_epsilon (lrg_liquid_critical_heat_flux (water, (gfloat) G), 1.1e6, 0.1e6);

	lrg_liquid_get_hearing (water, FALSE, TRUE, &hearing);
	g_assert_cmpfloat_with_epsilon (hearing.surface_gain, 2.0, 0.002);
	g_assert_cmpfloat_with_epsilon (hearing.critical_angle, 13.4, 0.1);
	g_assert_cmpfloat (hearing.ear_gain[4], <, 0.02f);
	lrg_liquid_get_hearing (water, TRUE, FALSE, &hearing);
	/* 30 dB of the energy stay below: 4 z1 z2 / (z1 + z2)2 */
	g_assert_cmpfloat_with_epsilon (hearing.surface_gain, 5.58e-4, 1e-5);
	g_assert_cmpfloat (hearing.ear_gain[4], ==, 1.0f);
}

/* A hull that lists rights itself, from a toy to a tanker, and so does a boom as
 * long as a harbour. */
static void
test_sizes (void)
{
	const gdouble lengths[] = { 0.02, 0.2, 5.0, 125.0, 200.0, 400.0, 900.0 };
	guint         i;

	for (i = 0; i < G_N_ELEMENTS (lengths); i++)
	{
		const gfloat                k = (gfloat) lengths[i];
		const gfloat                wide = lengths[i] > 500.0 ? 0.05f * k : k;
		/* waves and swings take longer with the root of the size */
		const gfloat                dt = (gfloat) MIN (0.002 * sqrt (lengths[i]), 1.0 / 60.0);
		g_autoptr(LrgDynamicsWorld) world = new_world (dt);
		g_autoptr(LrgBuoyancy)      sea = new_sea (world, "water");
		g_autoptr(LrgPhysicsShape)  hull = lrg_physics_shape_new_box (0.5f * k, 0.04f * wide, 0.1f * wide);
		gfloat                      q[4];
		gdouble                     tilt;

		lrg_math3d_quat_from_axis_angle ((const gfloat[3]) { 1, 0, 0 }, (gfloat) (G_PI / 9.0), q);
		add_body (world, hull, 0.5 * RHO, 0.0f, q);
		run (world, 6.0 * sqrt (lengths[i]), dt);
		g_assert_true (lrg_dynamics_world_get_orientation (world, the_body, q, NULL));
		tilt = 2.0 * asin (MIN (hypot (q[0], q[2]), 1.0)) * 180.0 / G_PI;
		g_test_message ("hull of %g m: lists %.2f degrees, from 20", lengths[i], tilt);
		g_assert_cmpfloat (tilt, <, 5.0);
	}
}

/* Disposed of, it takes orders and does nothing. */
static void
test_after (void)
{
	g_autoptr(LrgDynamicsWorld) world = new_world (1.0f / 60.0f);
	g_autoptr(LrgBuoyancy)      sea = new_sea (world, "water");

	g_object_run_dispose (G_OBJECT (sea));
	lrg_buoyancy_set_body_displaces (sea, 1, TRUE);
	lrg_buoyancy_set_body_enabled (sea, 1, FALSE);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/liquid/laws", test_liquid);
	g_test_add_func ("/liquid/body/volumes", test_volumes);
	g_test_add_func ("/liquid/body/sizes", test_sizes);
	g_test_add_func ("/liquid/body/after", test_after);
	g_test_add_func ("/liquid/body/draft", test_draft);
	g_test_add_func ("/liquid/body/terminal", test_terminal);
	g_test_add_func ("/liquid/body/added-mass", test_added_mass);
	g_test_add_func ("/liquid/body/metacentre", test_metacentre);
	g_test_add_func ("/liquid/body/slam", test_slam);
	g_test_add_func ("/liquid/body/going-under", test_going_under);
	g_test_add_func ("/liquid/body/drift-and-sleep", test_drift_and_sleep);
	g_test_add_func ("/liquid/body/water-component", test_water_component);
	return g_test_run ();
}
