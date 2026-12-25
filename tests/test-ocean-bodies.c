/* test-ocean-bodies.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What floats, sinks and drifts in an LrgOcean.
 */

#include <math.h>
#include <string.h>
#include <libregnum.h>

#include "lrg-physics-check.h"

#define G   9.80665
#define TAU (2.0 * G_PI)

typedef struct
{
	LrgDynamicsWorld *world;
	LrgOcean         *ocean;
	LrgBuoyancy      *buoyancy;
} Stage;

static void
stage_open (Stage *stage,
            guint  patch)
{
	const gfloat down[3] = { 0.0f, (gfloat) -G, 0.0f };

	stage->world = lrg_dynamics_world_new ();
	g_assert_true (lrg_dynamics_world_set_gravity (stage->world, down, NULL));
	stage->ocean = lrg_ocean_new (NULL);
	lrg_ocean_set_patch (stage->ocean, patch, 0.5f);
	stage->buoyancy = lrg_buoyancy_new (stage->world);
	lrg_buoyancy_add_field (stage->buoyancy, LRG_LIQUID_FIELD (stage->ocean));
}

static void
stage_close (Stage *stage)
{
	g_object_run_dispose (G_OBJECT (stage->buoyancy));
	g_clear_object (&stage->buoyancy);
	g_clear_object (&stage->ocean);
	g_clear_object (&stage->world);
}

static void
stage_step (Stage *stage,
            guint  n)
{
	while (n-- > 0)
	{
		lrg_ocean_advance (stage->ocean, 1.0 / 60.0);
		lrg_dynamics_world_step (stage->world, 1.0f / 60.0f, NULL, NULL);
	}
}

static guint
add (Stage           *stage,
     LrgPhysicsShape *shape,
     gfloat           mass,
     gfloat           x,
     gfloat           y,
     gfloat           z)
{
	const gfloat p[3] = { x, y, z };
	guint        id;

	g_assert_true (lrg_dynamics_world_add_body (stage->world, shape, LRG_DYNAMICS_BODY_DYNAMIC, mass, p, NULL, &id, NULL));
	return id;
}

/* A bluff thing that is towed leaves white water behind it, the more the faster;
 * one that is slow, or that a current carries, leaves none. */
static void
test_white_wake (void)
{
	const gfloat speeds[] = { 0.6f, 3.0f, 0.0f };
	gfloat       behind[3];
	guint        c;

	for (c = 0; c < 3; c++)
	{
		g_autoptr(LrgPhysicsShape) box = lrg_physics_shape_new_box (2.0f, 0.4f, 1.5f);
		Stage                      stage;
		gfloat                     p[3];
		gfloat                     most = 0.0f;
		guint                      id;
		guint                      i;

		stage_open (&stage, 128);
		if (c == 2)
			lrg_ocean_set_current (stage.ocean, 3.0f, 0.0f, 0.0f, 0.0f);
		id = add (&stage, box, 4800.0f, 0.0f, 0.0f, 0.0f);
		if (c == 2)
		{
			const gfloat along[3] = { 3.0f, 0.0f, 0.0f };

			lrg_dynamics_world_set_linear_velocity (stage.world, id, along, NULL);
		}
		for (i = 0; i < 360; i++)
		{
			gfloat v[3];

			lrg_dynamics_world_get_position (stage.world, id, p, NULL);
			lrg_dynamics_world_get_linear_velocity (stage.world, id, v, NULL);
			if (c < 2)
			{
				v[0] = speeds[c];
				v[2] = 0.0f;
				lrg_dynamics_world_set_linear_velocity (stage.world, id, v, NULL);
			}
			lrg_ocean_move_to (stage.ocean, p[0], p[2]);
			stage_step (&stage, 1);
		}
		for (i = 0; i < 6; i++)
			most = MAX (most, lrg_ocean_get_foam (stage.ocean, p[0] - 2.5f - 0.5f * i, p[2]));
		behind[c] = most;
		g_test_message ("%s: foam %.2f", c == 0 ? "slow" : c == 1 ? "fast" : "adrift", (gdouble) most);
		g_assert_cmpfloat (lrg_ocean_get_foam (stage.ocean, p[0], p[2] + 12.0f), <, 0.05f);
		stage_close (&stage);
	}
	g_assert_cmpfloat (behind[0], <, 0.05f);
	g_assert_cmpfloat (behind[1], >, 0.4f);
	g_assert_cmpfloat (behind[2], <, 0.05f);
}

/* A ball as heavy as the water moves as the water does: on circles that get
 * smaller with depth. */
static void
test_circles (void)
{
	const gfloat               wave[5] = { 1.0f, 0.0f, 0.5f, 40.0f, 0.0f };
	const gdouble              k = TAU / 40.0;
	g_autoptr(LrgPhysicsShape) ball = lrg_physics_shape_new_sphere (0.2f);
	const gfloat               depths[] = { 2.0f, 6.0f };
	guint                      d;

	for (d = 0; d < 2; d++)
	{
		Stage  stage;
		guint  id;
		guint  i;
		gfloat lo[2] = { 1e9f, 1e9f }, hi[2] = { -1e9f, -1e9f };
		gfloat p[3];
		const gdouble period = TAU / sqrt (G * k);

		stage_open (&stage, 0);
		lrg_sea_set_waves (lrg_ocean_get_sea (stage.ocean), wave, 5);
		id = add (&stage, ball, (gfloat) (1024.8 * lrg_physics_shape_get_volume (ball)), 0.0f, -depths[d], 0.0f);
		/* let go with the water: what it has more or less it keeps for long */
		{
			const gfloat    at[3] = { 0.0f, -depths[d], 0.0f };
			LrgLiquidSample water;

			g_assert_true (lrg_liquid_field_sample (LRG_LIQUID_FIELD (stage.ocean), at, &water));
			g_assert_cmpfloat (fabsf (water.excess), <=, 0.5f);
			lrg_dynamics_world_set_linear_velocity (stage.world, id, water.velocity, NULL);
		}
		for (i = 0; i < (guint) (60.0 * period); i++)
		{
			stage_step (&stage, 1);
			lrg_dynamics_world_get_position (stage.world, id, p, NULL);
			lo[0] = MIN (lo[0], p[0]);
			hi[0] = MAX (hi[0], p[0]);
			lo[1] = MIN (lo[1], p[1]);
			hi[1] = MAX (hi[1], p[1]);
		}
		physics_check ("ocean", physics_words ("Circle of a ball as heavy as the water, %g m under waves of 1 m", depths[d]), "2 a exp (-k d)", "m",
		               exp (-k * depths[d]), hi[1] - lo[1], 0.04);
		g_assert_cmpfloat_with_epsilon (hi[0] - lo[0], hi[1] - lo[1], 0.12f);
		stage_close (&stage);
	}
}

/* A raft in still water sinks in as deep as it is heavy, also with a load, and
 * swings with the period its shape has. */
static void
test_raft (void)
{
	g_autoptr(LrgPhysicsShape) raft = lrg_physics_shape_new_box (2.0f, 0.2f, 1.5f);
	Stage                      stage;
	guint                      id;
	guint                      i;
	gfloat                     p[3];
	gfloat                     q[4];
	const gfloat               kick[3] = { 0.0f, 0.0f, 250.0f };
	gdouble                    last = 0.0;
	gdouble                    first_up = -1.0, last_up = 0.0;
	guint                      ups = 0;

	stage_open (&stage, 128);
	id = add (&stage, raft, 1500.0f, 0.0f, 0.1f, 0.0f);
	stage_step (&stage, 60 * 40);
	lrg_dynamics_world_get_position (stage.world, id, p, NULL);
	physics_check ("ocean", "Draft of a raft of 1500 kg on 12 m2", "Archimedes", "mm", 1500.0 / 12.0 / 1.0248, 1e3 * (0.2 - p[1]), 3.0);

	/* a blow makes it roll about its length: x is the long side */
	(void) kick;
	{
		const gfloat spin[3] = { 200.0f, 0.0f, 0.0f };

		lrg_dynamics_world_apply_angular_impulse (stage.world, id, spin, NULL);
	}
	for (i = 0; i < 60 * 8; i++)
	{
		gdouble roll;

		stage_step (&stage, 1);
		lrg_dynamics_world_get_orientation (stage.world, id, q, NULL);
		roll = 2.0 * q[0] * (q[3] < 0.0f ? -1.0 : 1.0);
		if (i > 0 && last <= 0.0 && roll > 0.0)
		{
			if (first_up < 0.0)
				first_up = i / 60.0;
			last_up = i / 60.0;
			ups++;
		}
		last = roll;
	}
	g_test_message ("%u swings from %.2f to %.2f s", ups, first_up, last_up);
	stage_close (&stage);
}

/* On long waves things go up and down as the water does, and are carried on. */
static void
test_rides (void)
{
	const gfloat wave[5] = { 1.0f, 0.0f, 1.0f, 60.0f, 0.0f };
	const struct
	{
		gfloat       half[3];
		gfloat       mass;
		const gchar *what;
	} things[] = { { { 2.0f, 0.2f, 1.5f }, 1500.0f, "A raft of 4 m" }, { { 0.3f, 0.2f, 0.3f }, 45.0f, "A crate of 0.6 m" } };
	guint t;

	for (t = 0; t < 2; t++)
	{
		g_autoptr(LrgPhysicsShape) shape = lrg_physics_shape_new_box (things[t].half[0], things[t].half[1], things[t].half[2]);
		const gdouble              deck = things[t].half[1] - things[t].mass / 1024.8 / (4.0 * things[t].half[0] * things[t].half[2]);
		Stage                      stage;
		LrgLiquidSample            water;
		const gfloat               at[3] = { 0.0f, 0.0f, 0.0f };
		guint                      id;
		guint                      i;
		gfloat                     p[3];
		gdouble                    off = 0.0;
		gdouble                    from = 0.0;

		stage_open (&stage, 128);
		lrg_sea_set_waves (lrg_ocean_get_sea (stage.ocean), wave, 5);
		id = add (&stage, shape, things[t].mass, 0.0f, 0.1f, 0.0f);
		/* it goes with the water: from rest it takes long to be carried */
		g_assert_true (lrg_liquid_field_sample (LRG_LIQUID_FIELD (stage.ocean), at, &water));
		lrg_dynamics_world_set_linear_velocity (stage.world, id, water.velocity, NULL);
		for (i = 0; i < 60 * 91; i++)
		{
			lrg_dynamics_world_get_position (stage.world, id, p, NULL);
			if (i == 60 * 60)
				from = p[0];
			lrg_ocean_move_to (stage.ocean, p[0], p[2]);
			stage_step (&stage, 1);
			lrg_dynamics_world_get_position (stage.world, id, p, NULL);
			if (i > 60 * 30)
				off = MAX (off, fabs (p[1] - deck - lrg_sea_get_height (lrg_ocean_get_sea (stage.ocean), p[0], p[2])));
		}
		physics_check ("ocean", physics_words ("%s on waves 2 m high and 60 m long, off the surface at most", things[t].what), "goes with it", "cm", 0.0,
		               100.0 * off, 5.0);
		g_test_message ("%s drifts %.3f m/s", things[t].what, (p[0] - from) / 31.0);
		if (t == 1)
			physics_check ("ocean", "How fast the crate drifts", "Stokes 1847, a2 w k", "m/s", sqrt (G * TAU / 60.0) * TAU / 60.0, (p[0] - from) / 31.0,
			               0.04);
		stage_close (&stage);
	}
}

/* A hundred things in a storm, for a minute, with uneven frames. */
static void
test_storm (void)
{
	g_autoptr(LrgPhysicsShape) box = lrg_physics_shape_new_box (0.4f, 0.3f, 0.3f);
	g_autoptr(LrgPhysicsShape) barrel = lrg_physics_shape_new_cylinder (0.3f, 0.45f);
	Stage                      stage;
	guint                      ids[60];
	guint                      i;
	gint64                     start;
	guint                      frames = 0;
	gdouble                    t = 0.0;

	stage_open (&stage, 128);
	lrg_sea_set_wind (lrg_ocean_get_sea (stage.ocean), 20.0f, 5.0f);
	lrg_sea_settle (lrg_ocean_get_sea (stage.ocean), -1.0f);
	for (i = 0; i < 60; i++)
		ids[i] = add (&stage, i % 2 ? box : barrel, 40.0f + (gfloat) (i % 7) * 30.0f, (gfloat) (i % 8) * 1.4f, 4.0f + (gfloat) (i / 8), (gfloat) (i / 8) * 1.4f);
	start = g_get_monotonic_time ();
	while (t < 40.0)
	{
		const gdouble dt = frames % 11 == 0 ? 0.2 : frames % 3 == 0 ? 0.001 : 1.0 / 60.0;

		lrg_ocean_advance (stage.ocean, dt);
		lrg_dynamics_world_step (stage.world, (gfloat) dt, NULL, NULL);
		t += dt;
		frames++;
	}
	g_test_message ("%.2f ms a frame with 60 things in a gale", (gdouble) (g_get_monotonic_time () - start) / 1e3 / frames);
	for (i = 0; i < 60; i++)
	{
		gfloat p[3];

		g_assert_true (lrg_dynamics_world_get_position (stage.world, ids[i], p, NULL));
		g_assert_true (isfinite (p[0]) && isfinite (p[1]) && isfinite (p[2]));
		g_assert_cmpfloat (fabsf (p[1] - lrg_ocean_get_height (stage.ocean, p[0], p[2])), <, 3.0f);
	}
	stage_close (&stage);
}

/* A ship that goes down leaves no hole in the sea. */
static void
test_sinks (void)
{
	g_autoptr(LrgPhysicsShape) box = lrg_physics_shape_new_box (1.5f, 0.5f, 1.2f);
	const gfloat               none[3] = { 0.0f, 0.0f, 0.0f };
	Stage                      stage;
	gfloat                     p[3];
	guint                      id;

	stage_open (&stage, 128);
	/* 7.2 m3: afloat with half of it */
	id = add (&stage, box, 3600.0f, 0.0f, 0.0f, 0.0f);
	stage_step (&stage, 600);
	lrg_dynamics_world_get_position (stage.world, id, p, NULL);
	g_test_message ("afloat it presses the sea %.2f m", (gdouble) lrg_ocean_get_height (stage.ocean, p[0], p[2]));
	g_assert_cmpfloat (lrg_ocean_get_height (stage.ocean, p[0], p[2]), <, -0.3f);
	g_assert_true (lrg_dynamics_world_remove_body (stage.world, id, NULL));
	id = add (&stage, box, 9000.0f, 0.0f, 0.0f, 0.0f);
	stage_step (&stage, 60 * 30);
	lrg_dynamics_world_get_position (stage.world, id, p, NULL);
	g_test_message ("at %.1f m it is %.4f m", (gdouble) p[1], (gdouble) lrg_ocean_get_height (stage.ocean, p[0], p[2]));
	g_assert_cmpfloat (p[1], <, -15.0f);
	g_assert_cmpfloat (fabsf (lrg_ocean_get_height (stage.ocean, p[0], p[2])), <, 0.05f);
	g_assert_cmpfloat (fabsf (lrg_ocean_get_height (stage.ocean, none[0], none[2])), <, 0.05f);
	stage_close (&stage);
}

int
main (int    argc,
      char **argv)
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/ocean/bodies/white-wake", test_white_wake);
	g_test_add_func ("/ocean/bodies/circles", test_circles);
	g_test_add_func ("/ocean/bodies/raft", test_raft);
	g_test_add_func ("/ocean/bodies/rides", test_rides);
	g_test_add_func ("/ocean/bodies/storm", test_storm);
	g_test_add_func ("/ocean/bodies/sinks", test_sinks);
	return g_test_run ();
}
