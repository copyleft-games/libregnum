/* test-liquid-extreme.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Liquids given what makes no sense: numbers that are none, that are nothing or
 * far too large, damaged saved games, things that go away while they are used.
 * Each case runs in a child with a limit of time and of memory.
 */

#include <math.h>
#include <string.h>
#include <libregnum.h>

#ifdef G_OS_UNIX
#include <sys/resource.h>
#endif

#define CASE_TIME  (240 * G_USEC_PER_SEC)
#define CASE_BYTES ((rlim_t) 3 << 30)

#define NONE (NAN)
#define ENDLESS (INFINITY)

/* ==========================================================================
 * A tank to spoil
 * ========================================================================== */

/* where a warning is the right answer */
static void
warnings_are_fine (void)
{
	(void) g_log_set_always_fatal ((GLogLevelFlags) (G_LOG_LEVEL_ERROR | G_LOG_LEVEL_CRITICAL));
}

static const gfloat tank_middle[3] = { 2.0f, 0.5f, 2.0f };

static LrgAirSnapshot *
tank_snapshot (void)
{
	const gfloat          min[3] = { 0.0f, 0.0f, 0.0f };
	const gfloat          size[3] = { 4.0f, 2.0f, 4.0f };
	g_autoptr(LrgAirGrid) grid = lrg_air_grid_new (min, size, 0.125f);

	lrg_air_grid_set_open_sides (grid, LRG_AIR_SIDE_NONE);
	lrg_air_grid_update (grid);
	return lrg_air_grid_ref_snapshot (grid);
}

static LrgLiquidFlow *
tank_new (const LrgLiquid *liquid)
{
	g_autoptr(LrgAirSnapshot) snapshot = tank_snapshot ();
	LrgLiquidFlow            *flow = lrg_liquid_flow_new (liquid, snapshot, 1, NULL, NULL);

	lrg_liquid_flow_fill (flow, tank_middle, 0.5f);
	return flow;
}

/* It still flows, every number is one, and the books are right. */
static void
check_flow (LrgLiquidFlow *flow)
{
	g_autoptr(LrgMeshData) mesh = NULL;
	gdouble                added;
	gdouble                left;
	gdouble                spilled;
	gdouble                volume;
	guint                  i;
	guint                  k;

	for (i = 0; i < 60; i++)
		lrg_liquid_flow_advance (flow, 1.0f / 60.0f);
	volume = lrg_liquid_flow_get_volume (flow);
	g_assert_true (isfinite (volume));
	lrg_liquid_flow_get_passed_volume (flow, &added, &left, &spilled);
	g_assert_true (isfinite (added) && isfinite (left) && isfinite (spilled));
	g_assert_cmpfloat_with_epsilon (volume, added - left - spilled, 1e-6 * MAX (1.0, added));
	for (i = 0; i < 16; i++)
	{
		const gfloat    p[3] = { 0.125f + 0.25f * (gfloat) i, 0.2f, 1.9f };
		LrgLiquidSample s;

		if (!lrg_liquid_field_sample (LRG_LIQUID_FIELD (flow), p, &s))
			continue;
		g_assert_true (isfinite (s.surface) && isfinite (s.floor));
		for (k = 0; k < 3; k++)
			g_assert_true (isfinite (s.velocity[k]));
	}
	mesh = lrg_liquid_flow_create_mesh (flow);
}

static void
flow_sources (void)
{
	const gfloat              bad[] = { NONE, ENDLESS, -ENDLESS, 1e30f, -1e30f, 0.0f, 1e-30f };
	g_autoptr(LrgLiquidFlow)  flow = tank_new (NULL);
	guint                     i;
	guint                     k;

	for (i = 0; i < G_N_ELEMENTS (bad); i++)
	{
		gfloat p[3];
		gfloat v[3] = { bad[i], 0.0f, bad[i] };
		guint  tap;

		tap = lrg_liquid_flow_add_source (flow, tank_middle, 0.3f, bad[i], NULL);
		lrg_liquid_flow_advance (flow, 1.0f / 60.0f);
		lrg_liquid_flow_set_source_rate (flow, tap, bad[i]);
		lrg_liquid_flow_advance (flow, 1.0f / 60.0f);
		lrg_liquid_flow_set_source_rate (flow, tap, 0.0f);
		tap = lrg_liquid_flow_add_source (flow, tank_middle, bad[i], 0.001f, NULL);
		lrg_liquid_flow_advance (flow, 1.0f / 60.0f);
		lrg_liquid_flow_set_source_rate (flow, tap, 0.0f);
		tap = lrg_liquid_flow_add_source (flow, tank_middle, 0.3f, 0.001f, v);
		lrg_liquid_flow_advance (flow, 1.0f / 60.0f);
		for (k = 0; k < 3; k++)
		{
			memcpy (p, tank_middle, sizeof p);
			p[k] = bad[i];
			lrg_liquid_flow_set_source_point (flow, tap, p);
			lrg_liquid_flow_advance (flow, 1.0f / 60.0f);
		}
		lrg_liquid_flow_set_source_rate (flow, tap, 0.0f);
	}
	check_flow (flow);
	/* what makes sense still works */
	{
		const gdouble before = lrg_liquid_flow_get_volume (flow);
		const guint   tap = lrg_liquid_flow_add_source (flow, tank_middle, 0.3f, 0.5f, NULL);

		for (i = 0; i < 60; i++)
			lrg_liquid_flow_advance (flow, 1.0f / 60.0f);
		lrg_liquid_flow_set_source_rate (flow, tap, 0.0f);
		g_assert_cmpfloat_with_epsilon (lrg_liquid_flow_get_volume (flow) - before, 0.5, 0.01);
	}
}

static void
flow_volumes (void)
{
	const gfloat             bad[] = { NONE, ENDLESS, -ENDLESS, 1e30f, -1e30f, 1e-30f };
	g_autoptr(LrgLiquidFlow) flow = tank_new (NULL);
	guint                    i;
	guint                    k;

	for (i = 0; i < G_N_ELEMENTS (bad); i++)
	{
		const gfloat v[3] = { bad[i], bad[i], bad[i] };

		(void) lrg_liquid_flow_add_volume (flow, tank_middle, 0.3f, bad[i], NULL);
		lrg_liquid_flow_advance (flow, 1.0f / 60.0f);
		(void) lrg_liquid_flow_add_volume (flow, tank_middle, bad[i], 0.01f, NULL);
		(void) lrg_liquid_flow_add_volume (flow, tank_middle, 0.3f, 0.01f, v);
		(void) lrg_liquid_flow_fill (flow, tank_middle, bad[i]);
		lrg_liquid_flow_advance (flow, 1.0f / 60.0f);
		for (k = 0; k < 3; k++)
		{
			gfloat p[3];

			memcpy (p, tank_middle, sizeof p);
			p[k] = bad[i];
			(void) lrg_liquid_flow_add_volume (flow, p, 0.3f, 0.01f, NULL);
			(void) lrg_liquid_flow_fill (flow, p, 0.6f);
		}
		lrg_liquid_flow_advance (flow, 1.0f / 60.0f);
	}
	check_flow (flow);
}

/* A height that is none must not fill the house to the roof. */
static void
flow_fill_none (void)
{
	g_autoptr(LrgLiquidFlow) flow = tank_new (NULL);
	const gdouble            before = lrg_liquid_flow_get_volume (flow);

	g_assert_cmpfloat (lrg_liquid_flow_fill (flow, tank_middle, NONE), ==, 0.0f);
	g_assert_cmpfloat (lrg_liquid_flow_fill (flow, tank_middle, ENDLESS), ==, 0.0f);
	g_assert_cmpfloat (lrg_liquid_flow_get_volume (flow), ==, before);
}

static gboolean
bad_wind (const gfloat *point,
          gfloat       *out,
          gpointer      data)
{
	const gfloat *v = data;

	out[0] = out[1] = out[2] = *v;
	return TRUE;
}

static void
bad_wind_void (const gfloat *point,
               gfloat       *out,
               gpointer      data)
{
	(void) bad_wind (point, out, data);
}

static void
flow_settings (void)
{
	static gfloat bad[] = { NONE, ENDLESS, -ENDLESS, 1e30f, -1e30f, 1e-30f, 0.0f, -1.0f };
	guint         i;

	for (i = 0; i < G_N_ELEMENTS (bad); i++)
	{
		g_autoptr(LrgLiquidFlow) flow = tank_new (NULL);

		if (bad[i] > 0.0f)
			lrg_liquid_flow_set_gravity (flow, bad[i]);
		lrg_liquid_flow_set_roughness (flow, bad[i]);
		lrg_liquid_flow_set_rain (flow, bad[i]);
		lrg_liquid_flow_set_outer_level (flow, TRUE, bad[i]);
		lrg_liquid_flow_set_wind (flow, bad_wind_void, &bad[i], NULL);
		(void) lrg_liquid_flow_add_volume (flow, tank_middle, 0.3f, 0.2f, NULL);
		check_flow (flow);
	}
}

static void
flow_liquids (void)
{
	const gfloat bad[] = { NONE, ENDLESS, 0.0f, -1.0f, 1e-30f, 1e30f };
	guint        i;

	warnings_are_fine ();
	for (i = 0; i < G_N_ELEMENTS (bad); i++)
	{
		guint k;

		for (k = 0; k < 3; k++)
		{
			g_autoptr(LrgLiquid)     liquid = lrg_liquid_new_preset (NULL);
			g_autoptr(LrgLiquidFlow) flow = NULL;

			if (k == 0)
				liquid->density = bad[i];
			else if (k == 1)
				liquid->viscosity = bad[i];
			else
				liquid->surface_tension = bad[i];
			flow = tank_new (liquid);
			(void) lrg_liquid_flow_add_volume (flow, tank_middle, 0.3f, 0.2f, NULL);
			check_flow (flow);
		}
	}
}

static void
flow_boxes (void)
{
	g_autoptr(LrgAirSnapshot) snapshot = tank_snapshot ();
	const gfloat              bad[] = { NONE, ENDLESS, -ENDLESS, 1e30f, -1e30f, 0.0f };
	guint                     i;
	guint                     k;

	for (i = 0; i < G_N_ELEMENTS (bad); i++)
		for (k = 0; k < G_N_ELEMENTS (bad); k++)
		{
			const gfloat             min[3] = { bad[i], bad[i], bad[i] };
			const gfloat             max[3] = { bad[k], bad[k], bad[k] };
			g_autoptr(LrgLiquidFlow) flow = lrg_liquid_flow_new (NULL, snapshot, 1, min, max);

			g_assert_nonnull (flow);
			(void) lrg_liquid_flow_fill (flow, tank_middle, 0.5f);
			check_flow (flow);
		}
	{
		/* everything of a box that is larger than the place */
		const gfloat             min[3] = { -1e30f, -1e30f, -1e30f };
		const gfloat             max[3] = { 1e30f, 1e30f, 1e30f };
		g_autoptr(LrgLiquidFlow) flow = lrg_liquid_flow_new (NULL, snapshot, 1, min, max);

		g_assert_cmpfloat_with_epsilon (lrg_liquid_flow_fill (flow, tank_middle, 0.5f), 8.0f, 1e-3f);
	}
}

static void
flow_pushes (void)
{
	const gfloat             bad[] = { NONE, ENDLESS, -ENDLESS, 1e30f, -1e30f };
	g_autoptr(LrgLiquidFlow) flow = tank_new (NULL);
	const gfloat             none[3] = { 0.0f, 0.0f, 0.0f };
	guint                    i;
	guint                    k;

	for (i = 0; i < G_N_ELEMENTS (bad); i++)
	{
		const gfloat impulse[3] = { bad[i], bad[i], bad[i] };

		lrg_liquid_field_push (LRG_LIQUID_FIELD (flow), tank_middle, 0.3f, impulse, 0.0f);
		lrg_liquid_field_push (LRG_LIQUID_FIELD (flow), tank_middle, bad[i], none, 0.01f);
		lrg_liquid_field_push (LRG_LIQUID_FIELD (flow), tank_middle, 0.3f, none, -0.01f);
		if (!(fabsf (bad[i]) < G_MAXFLOAT))
			lrg_liquid_field_push (LRG_LIQUID_FIELD (flow), tank_middle, 0.3f, none, bad[i]);
		for (k = 0; k < 3; k++)
		{
			gfloat p[3];

			memcpy (p, tank_middle, sizeof p);
			p[k] = bad[i];
			lrg_liquid_field_push (LRG_LIQUID_FIELD (flow), p, 0.3f, none, 0.01f);
			lrg_liquid_field_push (LRG_LIQUID_FIELD (flow), tank_middle, 0.3f, none, -0.01f);
		}
		lrg_liquid_flow_advance (flow, 1.0f / 60.0f);
	}
	check_flow (flow);
}

static void
flow_times (void)
{
	const gfloat             bad[] = { NONE, ENDLESS, -ENDLESS, 1e30f, -1.0f, 0.0f, 1e-30f, 3600.0f };
	g_autoptr(LrgLiquidFlow) flow = tank_new (NULL);
	guint                    i;

	(void) lrg_liquid_flow_add_source (flow, tank_middle, 0.3f, 0.001f, NULL);
	for (i = 0; i < G_N_ELEMENTS (bad); i++)
		(void) lrg_liquid_flow_advance (flow, bad[i]);
	check_flow (flow);
	/* no more than an hour of the tap's water, which a tank may hold */
	g_assert_cmpfloat (lrg_liquid_flow_get_volume (flow), <, 2.0 * 32.0);
}

/* A place cut to another size: the numbers of the old one do not fit it. */
static void
flow_other_grid (void)
{
	g_autoptr(LrgLiquidFlow)  flow = tank_new (NULL);
	const gfloat              min[3] = { 0.0f, 0.0f, 0.0f };
	const gfloat              size[3] = { 1.0f, 1.0f, 1.0f };
	g_autoptr(LrgAirGrid)     grid = lrg_air_grid_new (min, size, 0.125f);
	g_autoptr(LrgAirSnapshot) small = NULL;

	lrg_air_grid_update (grid);
	small = lrg_air_grid_ref_snapshot (grid);
	g_test_expect_message (NULL, G_LOG_LEVEL_CRITICAL, "*same*");
	lrg_liquid_flow_set_snapshot (flow, small);
	g_test_assert_expected_messages ();
	check_flow (flow);
	g_assert_cmpfloat_with_epsilon (lrg_liquid_flow_get_volume (flow), 8.0, 1e-6);
}

/* ==========================================================================
 * Particles
 * ========================================================================== */

static void
check_particles (LrgLiquidParticles *p)
{
	const gfloat *q;
	guint         n;
	guint         i;

	for (i = 0; i < 10; i++)
		lrg_liquid_particles_advance (p, 1.0f / 60.0f);
	q = lrg_liquid_particles_read (p, &n);
	for (i = 0; i < n; i++)
		g_assert_true (isfinite (q[i]));
	{
		g_autoptr(LrgMeshData) mesh = lrg_liquid_particles_create_mesh (p, -1);
	}
}

static LrgLiquidParticles *
box_new (void)
{
	const gfloat        min[3] = { 0.0f, 0.0f, 0.0f };
	const gfloat        size[3] = { 1.0f, 1.0f, 1.0f };
	const gfloat        top[3] = { 1.0f, 0.3f, 1.0f };
	LrgLiquidParticles *p = lrg_liquid_particles_new (NULL, min, size, 0.1f, 8000, LRG_AIR_BACKEND_CPU, NULL, NULL);

	g_assert_nonnull (p);
	lrg_liquid_particles_add_box (p, 0, min, top, NULL);
	return p;
}

/* A box of a metre in cells of a millimetre is a thousand million of them. */
static void
particles_sizes (void)
{
	const gfloat       bad[] = { NONE, ENDLESS, -ENDLESS, 1e30f, -1.0f, 0.0f, 1e-30f, 1.0f };
	const gfloat       cells[] = { 1e-30f, 1e-6f, 0.001f, 1e30f, ENDLESS };
	const gfloat       min[3] = { 0.0f, 0.0f, 0.0f };
	guint              i;
	guint              k;

	for (i = 0; i < G_N_ELEMENTS (bad); i++)
		for (k = 0; k < G_N_ELEMENTS (cells); k++)
		{
			const gfloat                  size[3] = { bad[i], bad[i], bad[i] };
			const gfloat                  at[3] = { bad[i], bad[i], bad[i] };
			const gfloat                  one[3] = { 1.0f, 1.0f, 1.0f };
			g_autoptr(GError)             error = NULL;
			g_autoptr(LrgLiquidParticles) a = lrg_liquid_particles_new (NULL, min, size, cells[k], 100, LRG_AIR_BACKEND_CPU, NULL, &error);
			g_autoptr(LrgLiquidParticles) b = NULL;

			g_assert_true ((a == NULL) == (error != NULL));
			if (a != NULL)
				check_particles (a);
			g_clear_error (&error);
			b = lrg_liquid_particles_new (NULL, at, one, cells[k], 100, LRG_AIR_BACKEND_CPU, NULL, &error);
			g_assert_true ((b == NULL) == (error != NULL));
			if (b != NULL)
				check_particles (b);
		}
}

static void
particles_input (void)
{
	const gfloat bad[] = { NONE, ENDLESS, -ENDLESS, 1e30f, -1e30f, 1e-30f };
	guint        i;
	guint        k;

	for (i = 0; i < G_N_ELEMENTS (bad); i++)
		for (k = 0; k < 3; k++)
		{
			g_autoptr(LrgLiquidParticles) p = box_new ();
			gfloat                        v[3] = { 0.0f, -1.0f, 0.0f };
			gfloat                        x[3] = { 0.5f, 0.6f, 0.5f };
			const gfloat                  low[3] = { 0.4f, 0.6f, 0.4f };
			const gfloat                  high[3] = { 0.6f, 0.8f, 0.6f };
			guint                         jet;

			v[k] = bad[i];
			(void) lrg_liquid_particles_add_box (p, 0, low, high, v);
			(void) lrg_liquid_particles_add_ball (p, 0, x, 0.1f, v);
			jet = lrg_liquid_particles_add_jet (p, 0, x, v, 0.05f);
			x[k] = bad[i];
			(void) lrg_liquid_particles_add_ball (p, 0, x, 0.1f, NULL);
			check_particles (p);
			lrg_liquid_particles_set_jet (p, jet, x, low);
			check_particles (p);
			lrg_liquid_particles_set_gravity (p, v);
			check_particles (p);
			(void) lrg_liquid_particles_advance (p, bad[i]);
			check_particles (p);
		}
}

/* A ball larger than the box fills it. */
static void
particles_large_ball (void)
{
	const gfloat                  min[3] = { 0.0f, 0.0f, 0.0f };
	const gfloat                  size[3] = { 1.0f, 1.0f, 1.0f };
	const gfloat                  low[3] = { -1e30f, -1e30f, -1e30f };
	const gfloat                  high[3] = { 1e30f, 1e30f, 1e30f };
	const gfloat                  middle[3] = { 0.5f, 0.5f, 0.5f };
	g_autoptr(LrgLiquidParticles) a = lrg_liquid_particles_new (NULL, min, size, 0.1f, 9000, LRG_AIR_BACKEND_CPU, NULL, NULL);
	g_autoptr(LrgLiquidParticles) b = lrg_liquid_particles_new (NULL, min, size, 0.1f, 9000, LRG_AIR_BACKEND_CPU, NULL, NULL);

	g_assert_cmpuint (lrg_liquid_particles_add_box (a, 0, low, high, NULL), ==, 8000);
	g_assert_cmpuint (lrg_liquid_particles_add_ball (b, 0, middle, 1e9f, NULL), ==, 8000);
}

static void
particles_colliders (void)
{
	const gfloat               bad[] = { NONE, ENDLESS, 1e30f, 0.0f };
	g_autoptr(LrgPhysicsShape) ball = lrg_physics_shape_new_sphere (0.1f);
	guint                      i;

	for (i = 0; i < G_N_ELEMENTS (bad); i++)
	{
		g_autoptr(LrgLiquidParticles) p = box_new ();
		gfloat                        m[16];
		gfloat                        good[16];
		guint                         c;
		guint                         k;

		lrg_math3d_identity (good);
		good[12] = good[13] = good[14] = 0.3f;
		c = lrg_liquid_particles_add_collider (p, ball, good);
		for (k = 0; k < 16; k++)
		{
			memcpy (m, good, sizeof m);
			m[k] = bad[i];
			lrg_liquid_particles_move_collider (p, c, m);
			lrg_liquid_particles_advance (p, 1.0f / 60.0f);
			lrg_liquid_particles_move_collider (p, c, good);
			lrg_liquid_particles_advance (p, 1.0f / 60.0f);
		}
		check_particles (p);
	}
}

static void
particles_liquids (void)
{
	const gfloat bad[] = { NONE, ENDLESS, 0.0f, -1.0f, 1e-30f, 1e30f };
	guint        i;
	guint        k;

	warnings_are_fine ();
	for (i = 0; i < G_N_ELEMENTS (bad); i++)
		for (k = 0; k < 3; k++)
		{
			const gfloat                  min[3] = { 0.0f, 0.0f, 0.0f };
			const gfloat                  size[3] = { 0.1f, 0.1f, 0.1f };
			const gfloat                  half[3] = { 0.1f, 0.05f, 0.1f };
			g_autoptr(LrgLiquid)          liquid = lrg_liquid_new_preset (NULL);
			g_autoptr(LrgLiquidParticles) p = NULL;

			if (k == 0)
				liquid->density = bad[i];
			else if (k == 1)
				liquid->viscosity = bad[i];
			else
				liquid->surface_tension = bad[i];
			p = lrg_liquid_particles_new (liquid, min, size, 0.01f, 8000, LRG_AIR_BACKEND_CPU, NULL, NULL);
			(void) lrg_liquid_particles_add_liquid (p, liquid);
			(void) lrg_liquid_particles_add_box (p, 0, min, half, NULL);
			(void) lrg_liquid_particles_add_box (p, 1, half, size, NULL);
			check_particles (p);
		}
}

/* ==========================================================================
 * Bodies
 * ========================================================================== */

typedef struct
{
	LrgBuoyancy    *buoyancy;
	LrgLiquidField *field;
	guint           n;
} Splashes;

static void
on_splash_drop_field (LrgBuoyancy     *buoyancy,
                      LrgLiquidSplash *splash,
                      Splashes        *s)
{
	s->n++;
	if (s->field != NULL)
	{
		lrg_buoyancy_remove_field (buoyancy, s->field);
		g_clear_object (&s->field);
	}
}

/* The liquid goes away as something falls into it: a bucket that breaks. */
static void
body_field_goes (void)
{
	g_autoptr(LrgDynamicsWorld) world = lrg_dynamics_world_new ();
	g_autoptr(LrgBuoyancy)      buoyancy = lrg_buoyancy_new (world);
	g_autoptr(LrgPhysicsShape)  crate = lrg_physics_shape_new_box (0.2f, 0.2f, 0.2f);
	const gfloat                down[3] = { 0.0f, -9.81f, 0.0f };
	const gfloat                above[3] = { 2.0f, 1.5f, 2.0f };
	Splashes                    s = { buoyancy, NULL, 0 };
	gfloat                      p[3];
	guint                       id;
	guint                       i;

	s.field = LRG_LIQUID_FIELD (tank_new (NULL));
	lrg_dynamics_world_set_gravity (world, down, NULL);
	lrg_buoyancy_add_field (buoyancy, s.field);
	g_signal_connect (buoyancy, "splash", G_CALLBACK (on_splash_drop_field), &s);
	lrg_dynamics_world_add_body (world, crate, LRG_DYNAMICS_BODY_DYNAMIC, 10.0f, above, NULL, &id, NULL);
	for (i = 0; i < 120; i++)
		lrg_dynamics_world_step (world, 1.0f / 60.0f, NULL, NULL);
	g_assert_cmpuint (s.n, ==, 1);
	g_assert_null (s.field);
	/* and it falls on */
	lrg_dynamics_world_get_position (world, id, p, NULL);
	g_assert_cmpfloat (p[1], <, -5.0f);
}

static void
body_points (void)
{
	const gfloat              bad[] = { NONE, ENDLESS, -ENDLESS, 1e30f };
	const gfloat              low[3] = { -1.0f, -1.0f, -1.0f };
	const gfloat              high[3] = { 1.0f, 0.0f, 1.0f };
	g_autoptr(LrgLiquidBasin) basin = lrg_liquid_basin_new (NULL, low, high);
	g_autoptr(LrgLiquidFlow)  flow = tank_new (NULL);
	LrgLiquidSample           s;
	guint                     i;
	guint                     k;

	for (i = 0; i < G_N_ELEMENTS (bad); i++)
		for (k = 0; k < 3; k += 2)
		{
			gfloat p[3] = { 0.5f, -0.5f, 0.5f };

			p[k] = bad[i];
			g_assert_false (lrg_liquid_field_sample (LRG_LIQUID_FIELD (basin), p, &s));
			g_assert_false (lrg_liquid_field_sample (LRG_LIQUID_FIELD (flow), p, &s));
		}
}

static void
body_shapes (void)
{
	const gfloat sizes[] = { 0.0f, 1e-20f, 1e-7f, 1e10f, 1e18f };
	guint        i;
	guint        k;

	for (i = 0; i < G_N_ELEMENTS (sizes); i++)
		for (k = 0; k < 4; k++)
		{
			g_autoptr(LrgDynamicsWorld) world = lrg_dynamics_world_new ();
			g_autoptr(LrgBuoyancy)      buoyancy = lrg_buoyancy_new (world);
			g_autoptr(LrgLiquidFlow)    flow = tank_new (NULL);
			g_autoptr(LrgPhysicsShape)  shape = NULL;
			LrgLiquidSubmerged          wet;
			LrgBuoyancyState            state;
			guint                       id;
			guint                       n;

			if (k == 0)
				shape = lrg_physics_shape_new_box (sizes[i], 0.1f, 0.1f);
			else if (k == 1)
				shape = lrg_physics_shape_new_sphere (sizes[i]);
			else if (k == 2)
				shape = lrg_physics_shape_new_cylinder (0.1f, sizes[i]);
			else
				shape = lrg_physics_shape_new_capsule (sizes[i], 0.1f);
			if (shape == NULL)
				continue;
			(void) lrg_liquid_submerge_shape (shape, NULL, 0.0f, &wet);
			g_assert_true (isfinite (wet.volume) && isfinite (wet.center[1]));
			lrg_buoyancy_add_field (buoyancy, LRG_LIQUID_FIELD (flow));
			if (!lrg_dynamics_world_add_body (world, shape, LRG_DYNAMICS_BODY_DYNAMIC, 1.0f, tank_middle, NULL, &id, NULL))
				continue;
			for (n = 0; n < 30; n++)
				lrg_dynamics_world_step (world, 1.0f / 60.0f, NULL, NULL);
			(void) lrg_buoyancy_get_state (buoyancy, id, &state);
			g_assert_true (isfinite (state.volume) && isfinite (state.lift[1]) && isfinite (state.drag[1]));
			check_flow (flow);
		}
}

/* ==========================================================================
 * Sound, bubbles, heat
 * ========================================================================== */

static void
check_sound (LrgLiquidSound *sound)
{
	gfloat pascal[4800];
	guint  i;

	lrg_liquid_sound_render (sound, FALSE, pascal, G_N_ELEMENTS (pascal));
	for (i = 0; i < G_N_ELEMENTS (pascal); i++)
		g_assert_true (isfinite (pascal[i]));
}

static void
sound_input (void)
{
	const gfloat bad[] = { NONE, ENDLESS, -ENDLESS, 1e30f, -1e30f, 1e-30f, 0.0f, 1e6f };
	guint        i;
	guint        k;

	for (i = 0; i < G_N_ELEMENTS (bad); i++)
	{
		g_autoptr(LrgLiquidSound) sound = lrg_liquid_sound_new (NULL, 48000, 1);
		LrgLiquidSplash           splash;

		for (k = 0; k < 4; k++)
		{
			memset (&splash, 0, sizeof splash);
			splash.radius = k == 0 ? bad[i] : 0.2f;
			splash.mass = k == 1 ? bad[i] : 10.0f;
			splash.density = k == 2 ? bad[i] : 998.0f;
			splash.velocity[1] = k == 3 ? bad[i] : -5.0f;
			(void) lrg_liquid_sound_add_splash (sound, &splash, 0.0f);
			(void) lrg_liquid_sound_add_splash (sound, &splash, bad[i]);
			check_sound (sound);
			lrg_liquid_sound_set_pour (sound, k == 0 ? bad[i] : 0.001f, k == 1 ? bad[i] : 3.0f, k == 2 ? bad[i] : 0.01f,
			                           k == 3 ? bad[i] : 0.4f);
			check_sound (sound);
		}
		if (bad[i] > 0.0f)
			(void) lrg_liquid_sound_add_bubble (sound, bad[i], 0.02f, 0.0f);
		(void) lrg_liquid_sound_add_bubble (sound, 0.002f, bad[i], 0.0f);
		(void) lrg_liquid_sound_add_bubble (sound, 0.002f, 0.02f, bad[i]);
		check_sound (sound);
		lrg_liquid_sound_set_vessel (sound, bad[i], 0.1f);
		check_sound (sound);
		lrg_liquid_sound_set_vessel (sound, 0.03f, bad[i]);
		check_sound (sound);
		/* and it still sounds */
		lrg_liquid_sound_set_vessel (sound, 0.0f, 0.0f);
		lrg_liquid_sound_set_pour (sound, 0.001f, 3.0f, 0.01f, 0.4f);
		check_sound (sound);
		g_assert_cmpuint (lrg_liquid_sound_get_n_bubbles (sound), >, 0);
	}
}

static void
bubbles_input (void)
{
	const gfloat bad[] = { NONE, ENDLESS, 1e30f, 1e-30f, 0.0f, -1.0f };
	const gfloat low[3] = { -1.0f, -1.0f, -1.0f };
	const gfloat high[3] = { 1.0f, 0.0f, 1.0f };
	const gfloat deep[3] = { 0.0f, -0.9f, 0.0f };
	guint        i;
	guint        k;

	for (i = 0; i < G_N_ELEMENTS (bad); i++)
	{
		g_autoptr(LrgLiquidBasin)   basin = lrg_liquid_basin_new (NULL, low, high);
		g_autoptr(LrgLiquidBubbles) bubbles = lrg_liquid_bubbles_new (NULL, LRG_LIQUID_FIELD (basin), 500, 1);
		const gfloat                p[3] = { bad[i], -0.5f, 0.0f };
		const gfloat               *q;
		gdouble                     gas;
		gdouble                     steam;
		guint                       n;

		(void) lrg_liquid_bubbles_add (bubbles, p, 0.1f, 1e-6f, 0.002f);
		(void) lrg_liquid_bubbles_add (bubbles, deep, bad[i], 1e-6f, 0.002f);
		if (bad[i] > 0.0f)
		{
			(void) lrg_liquid_bubbles_add (bubbles, deep, 0.1f, bad[i], 0.002f);
			(void) lrg_liquid_bubbles_add (bubbles, deep, 0.1f, 1e-6f, bad[i]);
		}
		for (k = 0; k < 5; k++)
		{
			lrg_liquid_bubbles_set_boiling (bubbles, deep, k == 0 ? bad[i] : 0.1f, k == 1 ? bad[i] : 1.0f,
			                                k == 2 ? bad[i] : 372.0f, k == 3 ? bad[i] : 2000.0f);
			lrg_liquid_bubbles_advance (bubbles, k == 4 ? bad[i] : 0.1f, 101325.0f, &gas, &steam);
			g_assert_true (isfinite (gas) && isfinite (steam));
			lrg_liquid_bubbles_advance (bubbles, 0.1f, bad[i] > 0.0f ? bad[i] : 101325.0f, &gas, &steam);
			g_assert_true (isfinite (gas) && isfinite (steam));
			g_assert_true (isfinite (lrg_liquid_bubbles_get_temperature (bubbles)));
			q = lrg_liquid_bubbles_get (bubbles, &n);
			while (n-- > 0)
				g_assert_true (isfinite (q[n]));
		}
	}
}

/* ==========================================================================
 * Levels
 * ========================================================================== */

static LrgLiquidFlow *
wait_for_flow (LrgWorld3D         *world,
               LrgLiquidComponent *liquid)
{
	const gint64 until = g_get_monotonic_time () + (g_getenv ("LRG_TEST_MEMCHECK") != NULL ? 250 : 120) * G_USEC_PER_SEC;

	while (lrg_liquid_component_get_flow (liquid) == NULL && g_get_monotonic_time () < until)
	{
		lrg_world3d_step (world, 1.0f / 60.0f);
		g_usleep (1000);
	}
	return lrg_liquid_component_get_flow (liquid);
}

/* Four kilometres in cells of 2 cm: it has to make do with larger ones, in the
 * whole of the box. */
static void
level_kilometres (void)
{
	const struct { gfloat size[3]; gfloat cell; } boxes[] = {
		{ { 4096.0f, 4096.0f, 4096.0f }, 0.02f },
		{ { 4096.0f, 4.0f, 4096.0f }, 0.25f },
		{ { 1e-3f, 1e-3f, 1e-3f }, 8.0f },
	};
	guint i;

	warnings_are_fine ();
	for (i = 0; i < G_N_ELEMENTS (boxes); i++)
	{
		g_autoptr(LrgWorld3D)         world = lrg_world3d_new ();
		g_autoptr(LrgEntity3D)        entity = lrg_entity3d_new ();
		g_autoptr(LrgLiquidComponent) liquid = NULL;
		LrgLiquidFlow                *flow;
		const gfloat                  p[3] = { 0.49f * boxes[i].size[0], 0.0f, 0.49f * boxes[i].size[2] };

		liquid = g_object_new (LRG_TYPE_LIQUID_COMPONENT, "size-x", boxes[i].size[0], "size-y", boxes[i].size[1], "size-z",
		                       boxes[i].size[2], "cell", boxes[i].cell, NULL);
		lrg_entity3d_add_component (entity, LRG_COMPONENT (liquid));
		lrg_world3d_add_entity (world, entity);
		flow = wait_for_flow (world, liquid);
		g_assert_nonnull (flow);
		g_assert_cmpfloat (lrg_liquid_flow_add_volume (flow, p, 1.0f, 0.5f, NULL), >, 0.0f);
	}
}

typedef struct
{
	const gchar *name;
	void       (*func) (void);
} Case;

static const Case cases[] = {
	{ "/liquid/extreme/flow/sources", flow_sources },
	{ "/liquid/extreme/flow/volumes", flow_volumes },
	{ "/liquid/extreme/flow/fill-none", flow_fill_none },
	{ "/liquid/extreme/flow/settings", flow_settings },
	{ "/liquid/extreme/flow/liquids", flow_liquids },
	{ "/liquid/extreme/flow/boxes", flow_boxes },
	{ "/liquid/extreme/flow/pushes", flow_pushes },
	{ "/liquid/extreme/flow/times", flow_times },
	{ "/liquid/extreme/flow/other-grid", flow_other_grid },
	{ "/liquid/extreme/particles/sizes", particles_sizes },
	{ "/liquid/extreme/particles/input", particles_input },
	{ "/liquid/extreme/particles/large-ball", particles_large_ball },
	{ "/liquid/extreme/particles/colliders", particles_colliders },
	{ "/liquid/extreme/particles/liquids", particles_liquids },
	{ "/liquid/extreme/bodies/field-goes", body_field_goes },
	{ "/liquid/extreme/bodies/points", body_points },
	{ "/liquid/extreme/bodies/shapes", body_shapes },
	{ "/liquid/extreme/sound", sound_input },
	{ "/liquid/extreme/bubbles", bubbles_input },
	{ "/liquid/extreme/level/kilometres", level_kilometres },
};

static void
run_case (gconstpointer data)
{
	const Case *c = data;

	if (!g_test_subprocess ())
	{
		g_test_trap_subprocess (NULL, g_getenv ("LRG_TEST_MEMCHECK") != NULL ? 5 * CASE_TIME : CASE_TIME, G_TEST_SUBPROCESS_DEFAULT);
		g_test_trap_assert_passed ();
		return;
	}
#if defined(G_OS_UNIX) && !defined(__SANITIZE_ADDRESS__)
	{
		struct rlimit limit = { CASE_BYTES, CASE_BYTES };

		g_assert_cmpint (setrlimit (RLIMIT_DATA, &limit), ==, 0);
	}
#endif
	c->func ();
}

int
main (int   argc,
      char *argv[])
{
	g_autoptr(GError) error = NULL;
	guint             i;

	g_test_init (&argc, &argv, NULL);
	g_assert_true (lrg_engine_startup (lrg_engine_get_default (), &error));
	for (i = 0; i < G_N_ELEMENTS (cases); i++)
		g_test_add_data_func (cases[i].name, &cases[i], run_case);
	return g_test_run ();
}
