/* test-liquid-displace.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What goes into liquid pushes it aside, and what leaves lets it back: in floods, basins,
 * vessels and particles, for bodies that float, that the game moves, that stand, that are
 * walls, and for vessels themselves.
 */

#include <math.h>
#include <string.h>
#include <libregnum.h>

#include "lrg-physics-check.h"

#define G   (9.81)
#define RHO (998.2)

static const gfloat upright[4] = { 0.0f, 0.0f, 0.0f, 1.0f };

/* A closed pool of 3 x 3 m with walls of 2 m, a metre deep. */
typedef struct
{
	LrgAirGrid       *grid;
	LrgLiquidFlow    *flow;
	LrgDynamicsWorld *world;
	LrgBuoyancy      *buoyancy;
	LrgBond          *bond;
	gdouble           highest;       /* that the surface was anywhere beside the middle */
} Pool;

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

static void
pool_open (Pool   *p,
           gfloat  length,
           gfloat  width,
           gfloat  deep)
{
	const gfloat              min[3] = { 0.0f, 0.0f, 0.0f };
	const gfloat              size[3] = { length + 1.0f, 4.0f, width + 1.0f };
	const gfloat              down[3] = { 0.0f, (gfloat) -G, 0.0f };
	const gfloat              in[3] = { 1.0f, 0.5f, 1.0f };
	g_autoptr(LrgAirSnapshot) snap = NULL;

	memset (p, 0, sizeof *p);
	p->grid = lrg_air_grid_new (min, size, 0.125f);
	lrg_air_grid_set_open_sides (p->grid, LRG_AIR_SIDE_Y_MAX);
	(void) box (p->grid, 0.0f, 0.0f, 0.0f, 0.5f, 2.0f, width + 1.0f);
	(void) box (p->grid, length + 0.5f, 0.0f, 0.0f, length + 1.0f, 2.0f, width + 1.0f);
	(void) box (p->grid, 0.5f, 0.0f, 0.0f, length + 0.5f, 2.0f, 0.5f);
	(void) box (p->grid, 0.5f, 0.0f, width + 0.5f, length + 0.5f, 2.0f, width + 1.0f);
	while (lrg_air_grid_update (p->grid))
		;
	snap = lrg_air_grid_ref_snapshot (p->grid);
	p->flow = lrg_liquid_flow_new (NULL, snap, 1, NULL, NULL);
	(void) lrg_liquid_flow_fill (p->flow, in, deep);
	p->world = lrg_dynamics_world_new ();
	lrg_dynamics_world_set_gravity (p->world, down, NULL);
	p->buoyancy = lrg_buoyancy_new (p->world);
	lrg_buoyancy_add_field (p->buoyancy, LRG_LIQUID_FIELD (p->flow));
}

static void
pool_close (Pool *p)
{
	g_clear_object (&p->bond);
	g_clear_object (&p->buoyancy);
	g_clear_object (&p->world);
	g_clear_object (&p->flow);
	g_clear_object (&p->grid);
}

/* The mean level beside the middle, and how uneven it is. */
static gdouble
pool_level (Pool    *p,
            gdouble *out_spread)
{
	gdouble sum = 0.0;
	gdouble low = 1e9;
	gdouble high = -1e9;
	guint   n = 0;
	guint   i;

	for (i = 0; i < 144u; i++)
	{
		const gfloat    at[3] = { 0.625f + 0.25f * (gfloat) (i % 12u), 1.9f, 0.625f + 0.25f * (gfloat) (i / 12u) };
		LrgLiquidSample s;

		if (fabsf (at[0] - 2.0f) < 0.75f && fabsf (at[2] - 2.0f) < 0.75f)
			continue;
		if (!lrg_liquid_field_sample (LRG_LIQUID_FIELD (p->flow), at, &s))
			continue;
		sum += s.surface;
		low = MIN (low, (gdouble) s.surface);
		high = MAX (high, (gdouble) s.surface);
		n++;
	}
	g_assert_cmpuint (n, ==, 108);
	p->highest = MAX (p->highest, high);
	if (out_spread != NULL)
		*out_spread = high - low;
	return sum / n;
}

static void
pool_step (Pool *p)
{
	g_assert_true (lrg_dynamics_world_step (p->world, 1.0f / 60.0f, NULL, NULL));
	if (p->bond != NULL)
		lrg_bond_step (p->bond, 1.0 / 60.0);
	(void) lrg_liquid_flow_advance (p->flow, 1.0f / 60.0f);
}

/* Until it lies still; the level has to be @more metres higher then, no drop is gone. */
static void
pool_settles (Pool        *p,
              const gchar *what,
              const gchar *source,
              gdouble      more,
              gdouble      water)
{
	gdouble spread;
	gdouble level;
	guint   i;

	for (i = 0; i < 40u * 60u; i++)
	{
		pool_step (p);
		(void) pool_level (p, NULL);
	}
	level = pool_level (p, &spread);
	g_test_message ("%s: uneven by %.2f mm, never higher than %.0f mm over it", what, 1e3 * spread, 1e3 * (p->highest - level));
	physics_check ("displacement", what, source, "mm", 1e3 * more, 1e3 * (level - 1.0), 0.6);
	g_assert_cmpfloat (spread, <, 0.004);
	if (water > 0.0)
		g_assert_cmpfloat (fabs (lrg_liquid_flow_get_volume (p->flow) - water), <, 1e-5);
}

/* A crate that is let go in the water of a closed pool: it bobs, and comes to rest.  It must
 * not be thrown about by the waves of its own making. */
static void
test_floats (void)
{
	g_autoptr(LrgPhysicsShape) shape = lrg_physics_shape_new_box (0.5f, 0.25f, 0.5f);
	const gfloat               at[3] = { 2.0f, 1.0f, 2.0f };
	Pool                       p;
	guint                      id;
	gfloat                     v[3];

	pool_open (&p, 3.0f, 3.0f, 1.0f);
	g_assert_true (lrg_dynamics_world_add_body (p.world, shape, LRG_DYNAMICS_BODY_DYNAMIC, 250.0f, at, NULL, &id, NULL));
	pool_settles (&p, "A closed pool of 9 m² rises by a crate of 250 kg that floats", "Archimedes", 0.25 / 0.9982 / 9.0, 9.0);
	g_assert_true (lrg_dynamics_world_get_linear_velocity (p.world, id, v, NULL));
	g_assert_cmpfloat (sqrtf (v[0] * v[0] + v[1] * v[1] + v[2] * v[2]), <, 0.01f);
	pool_close (&p);
}

/* A block the game lets down and draws out again. */
static void
test_moved (void)
{
	g_autoptr(LrgPhysicsShape) shape = lrg_physics_shape_new_box (0.5f, 0.25f, 0.5f);
	const gfloat               none[3] = { 0.0f, 0.0f, 0.0f };
	gfloat                     at[3] = { 2.0f, 2.0f, 2.0f };
	Pool                       p;
	guint                      id;
	guint                      i;
	gdouble                    level;

	pool_open (&p, 3.0f, 3.0f, 1.0f);
	g_assert_true (lrg_dynamics_world_add_body (p.world, shape, LRG_DYNAMICS_BODY_KINEMATIC, 0.0f, at, NULL, &id, NULL));
	for (i = 0; i < 300; i++)
	{
		at[1] = 2.0f - 1.5f * (gfloat) i / 299.0f;
		g_assert_true (lrg_dynamics_world_move_kinematic (p.world, id, at, NULL, 1.0f / 60.0f, NULL));
		pool_step (&p);
	}
	g_assert_true (lrg_dynamics_world_set_linear_velocity (p.world, id, none, NULL));
	pool_settles (&p, "The same by a block of 0.5 m³ that the game lets down", "Archimedes", 0.5 / 9.0, 9.0);
	/* from side to side under water: nothing is lost, and what goes on ends */
	for (i = 0; i < 600; i++)
	{
		at[0] = 2.0f + 0.9f * sinf (0.02f * (gfloat) i);
		g_assert_true (lrg_dynamics_world_move_kinematic (p.world, id, at, NULL, 1.0f / 60.0f, NULL));
		pool_step (&p);
	}
	at[0] = 2.0f;
	at[1] = 2.0f;
	g_assert_true (lrg_dynamics_world_set_pose (p.world, id, at, upright, NULL));
	g_assert_true (lrg_dynamics_world_set_linear_velocity (p.world, id, none, NULL));
	for (i = 0; i < 40u * 60u; i++)
		pool_step (&p);
	level = pool_level (&p, NULL);
	g_assert_cmpfloat (fabs (level - 1.0), <, 3e-3);
	pool_close (&p);
}

/* One that is suddenly there, and gone. */
static void
test_placed (void)
{
	g_autoptr(LrgPhysicsShape) shape = lrg_physics_shape_new_box (0.5f, 0.25f, 0.5f);
	const gfloat               at[3] = { 2.0f, 0.5f, 2.0f };
	Pool                       p;
	guint                      id;
	guint                      i;

	pool_open (&p, 3.0f, 3.0f, 1.0f);
	g_assert_true (lrg_dynamics_world_add_body (p.world, shape, LRG_DYNAMICS_BODY_STATIC, 0.0f, at, NULL, &id, NULL));
	for (i = 0; i < 60; i++)
		pool_step (&p);
	/* a static body is mostly a wall, and takes no room before it is said */
	g_assert_cmpfloat (fabs (pool_level (&p, NULL) - 1.0), <, 1e-4);
	lrg_buoyancy_set_body_displaces (p.buoyancy, id, TRUE);
	pool_settles (&p, "The same by a static block that is put there", "Archimedes", 0.5 / 9.0, 9.0);
	g_assert_true (lrg_dynamics_world_remove_body (p.world, id, NULL));
	for (i = 0; i < 40u * 60u; i++)
		pool_step (&p);
	g_assert_cmpfloat (fabs (pool_level (&p, NULL) - 1.0), <, 3e-3);
	pool_close (&p);
}

/* A wall of the grid that comes down, as doors, lifts and pistons do: into the middle
 * of the water, half into it, and onto the ground.  A body in the same place is no second
 * one. */
static void
test_walls (void)
{
	static const gfloat ends[3] = { 0.5f, 1.05f, 0.25f };
	/* what stands 20 cm deep takes that from 8 m2 */
	const gdouble       rise[3] = { 0.5 / 9.0, 0.2 / 8.0, 0.5 / 9.0 };
	const gchar *const  what[3] = { "The same by a wall that comes down into the middle of the water", "By one that dips in to 80 cm over the ground",
		                            "By one that is let down to the ground" };
	guint               k;

	for (k = 0; k < 3; k++)
	{
		g_autoptr(LrgPhysicsShape) shape = lrg_physics_shape_new_box (0.5f, 0.25f, 0.5f);
		gfloat                     at[3] = { 2.0f, 2.0f, 2.0f };
		gfloat                     m[16];
		Pool                       p;
		guint                      wall;
		guint                      id;
		guint                      i;

		pool_open (&p, 3.0f, 3.0f, 1.0f);
		wall = box (p.grid, 1.5f, 1.75f, 1.5f, 2.5f, 2.25f, 2.5f);
		g_assert_true (lrg_dynamics_world_add_body (p.world, shape, LRG_DYNAMICS_BODY_KINEMATIC, 0.0f, at, NULL, &id, NULL));
		lrg_math3d_identity (m);
		m[12] = m[14] = 2.0f;
		for (i = 0; i <= 240; i++)
		{
			g_autoptr(LrgAirSnapshot) snap = NULL;

			m[13] = at[1] = 2.0f - (2.0f - ends[k]) * (gfloat) i / 240.0f;
			lrg_air_grid_set_shape_matrix (p.grid, wall, m);
			while (lrg_air_grid_update (p.grid))
				;
			snap = lrg_air_grid_ref_snapshot (p.grid);
			lrg_liquid_flow_set_snapshot (p.flow, snap);
			g_assert_true (lrg_dynamics_world_set_pose (p.world, id, at, upright, NULL));
			pool_step (&p);
		}
		pool_settles (&p, what[k], "Archimedes", rise[k], 9.0);
		pool_close (&p);
	}
}

/* A bell takes as much as its air does; one that is shut as much as it is large. */
static void
test_bell (void)
{
	guint open;

	for (open = 0; open < 2; open++)
	{
		const gfloat  in[3] = { 0.0f, 0.0f, 0.0f };
		const gfloat  out[3] = { 0.0f, -0.02f, 0.0f };
		gfloat        at[3] = { 2.0f, 1.5f, 2.0f };
		LrgBondWay    way;
		LrgBondVessel v;
		Pool          p;
		guint         bell;
		guint         i;

		pool_open (&p, 3.0f, 3.0f, 1.0f);
		p.bond = lrg_bond_new ();
		lrg_bond_set_flow (p.bond, p.flow, NULL);
		bell = lrg_bond_add_vessel (p.bond, at, 1.0, 0.5, NULL);
		if (open)
		{
			lrg_bond_way_init (&way, bell, in, 0, out, 0.1f, 0.0f);
			way.area = 1.0f;
			way.follows = TRUE;
			way.direction[1] = -1.0f;
			(void) lrg_bond_add_way (p.bond, &way, FALSE);
		}
		for (i = 0; i < 300; i++)
		{
			at[1] = 1.5f - 1.3f * (gfloat) i / 299.0f;
			lrg_bond_move_vessel (p.bond, bell, at);
			pool_step (&p);
		}
		for (i = 0; i < 30u * 60u; i++)
			pool_step (&p);
		g_assert_true (lrg_bond_get_vessel (p.bond, bell, &v));
		pool_settles (&p, open ? "The same by the air of a diving bell" : "The same by an empty tank that is shut", "Archimedes",
		              open ? v.gas_volume / 9.0 : 0.5 / 9.0, 0.0);
		/* the air went on cooling meanwhile, and water came in for that */
		g_assert_true (lrg_bond_get_vessel (p.bond, bell, &v));
		g_assert_cmpfloat (fabs (lrg_liquid_flow_get_volume (p.flow) + v.liquid_volume - 9.0), <, 1e-3);
		/* something solid around it does it instead */
		lrg_bond_set_vessel_displaces (p.bond, bell, FALSE);
		for (i = 0; i < 40u * 60u; i++)
			pool_step (&p);
		g_assert_true (lrg_bond_get_vessel (p.bond, bell, &v));
		g_assert_cmpfloat (fabs (pool_level (&p, NULL) - 1.0 + v.liquid_volume / 9.0), <, 3e-3);
		pool_close (&p);
	}
}

/* What falls into a channel makes a wave of the height that its volume and speed give: half
 * of it goes each way, u = 2 (sqrt (g (h + a)) - sqrt (g h)). */
static void
test_wave (void)
{
	static const gfloat speeds[3] = { 0.1f, 0.3f, 0.6f };
	guint               k;

	for (k = 0; k < 3; k++)
	{
		g_autoptr(LrgPhysicsShape) shape = lrg_physics_shape_new_box (0.5f, 0.4f, 0.5f);
		gfloat                     at[3] = { 8.5f, 1.41f, 1.0f };
		const gfloat               ear[3] = { 5.5f, 1.5f, 1.0f };
		const gdouble              flux = 0.5 * speeds[k];
		gdouble                    a = 0.0;
		gdouble                    most = 0.0;
		Pool                       p;
		guint                      id;
		guint                      i;

		pool_open (&p, 16.0f, 1.0f, 1.0f);
		g_assert_true (lrg_dynamics_world_add_body (p.world, shape, LRG_DYNAMICS_BODY_KINEMATIC, 0.0f, at, NULL, &id, NULL));
		for (i = 0; i < 100; i++)
		{
			LrgLiquidSample s;

			at[1] = 1.41f - speeds[k] * (gfloat) i / 60.0f;
			g_assert_true (lrg_dynamics_world_move_kinematic (p.world, id, at, NULL, 1.0f / 60.0f, NULL));
			pool_step (&p);
			g_assert_true (lrg_liquid_field_sample (LRG_LIQUID_FIELD (p.flow), ear, &s));
			most = MAX (most, s.surface - 1.0);
		}
		{
			gdouble low = 0.0;
			gdouble high = 1.0;

			for (i = 0; i < 50; i++)
			{
				a = 0.5 * (low + high);
				if ((1.0 + a) * 2.0 * (sqrt (G * (1.0 + a)) - sqrt (G)) > flux)
					high = a;
				else
					low = a;
			}
		}
		physics_check ("displacement", physics_words ("Wave of a block 1 m long that sinks into 1 m of water at %.1f m/s", (gdouble) speeds[k]),
		               "long waves, Stoker 1957", "mm", 1e3 * a, 1e3 * most, 100.0 * a + 1.0);
		pool_close (&p);
	}
}

/* A full basin runs over by what is put in, and is lower by that when it is out. */
static void
test_basin (void)
{
	const gfloat               low[3] = { 0.0f, 0.0f, 0.0f };
	const gfloat               high[3] = { 2.0f, 1.0f, 2.0f };
	const gfloat               down[3] = { 0.0f, (gfloat) -G, 0.0f };
	gfloat                     at[3] = { 1.0f, 2.0f, 1.0f };
	const gfloat               none[3] = { 0.0f, 0.0f, 0.0f };
	const gfloat               beside[3] = { 0.2f, 0.5f, 0.2f };
	g_autoptr(LrgDynamicsWorld) world = lrg_dynamics_world_new ();
	g_autoptr(LrgLiquidBasin)  basin = lrg_liquid_basin_new (NULL, low, high);
	g_autoptr(LrgBuoyancy)     buoyancy = lrg_buoyancy_new (world);
	g_autoptr(LrgPhysicsShape) shape = lrg_physics_shape_new_box (0.25f, 0.2f, 0.25f);
	LrgLiquidSample            s;
	guint                      id;
	guint                      i;

	lrg_liquid_basin_set_closed (basin, TRUE, 1.01f);
	lrg_dynamics_world_set_gravity (world, down, NULL);
	lrg_buoyancy_add_field (buoyancy, LRG_LIQUID_FIELD (basin));
	g_assert_true (lrg_dynamics_world_add_body (world, shape, LRG_DYNAMICS_BODY_KINEMATIC, 0.0f, at, NULL, &id, NULL));
	for (i = 0; i < 120; i++)
	{
		at[1] = 2.0f - 1.5f * (gfloat) i / 119.0f;
		g_assert_true (lrg_dynamics_world_set_pose (world, id, at, upright, NULL));
		g_assert_true (lrg_dynamics_world_step (world, 1.0f / 60.0f, NULL, NULL));
	}
	g_assert_true (lrg_liquid_field_sample (LRG_LIQUID_FIELD (basin), beside, &s));
	g_assert_cmpfloat_with_epsilon (s.surface, 1.01f, 1e-5f);
	/* 100 litres are in it, and 40 found room */
	physics_check ("displacement", "What 100 litres push over the rim of a basin with 1 cm to spare", "Archimedes", "l", 60.0,
	               1e3 * lrg_liquid_basin_get_overflow (basin), 0.01);
	at[1] = 2.0f;
	g_assert_true (lrg_dynamics_world_set_pose (world, id, at, upright, NULL));
	g_assert_true (lrg_dynamics_world_set_linear_velocity (world, id, none, NULL));
	for (i = 0; i < 3; i++)
		g_assert_true (lrg_dynamics_world_step (world, 1.0f / 60.0f, NULL, NULL));
	g_assert_true (lrg_liquid_field_sample (LRG_LIQUID_FIELD (basin), beside, &s));
	g_assert_cmpfloat_with_epsilon (s.surface, 1.0f - 0.015f, 1e-4f);
}

/* A tank with a hole at its rim, full to that, and a can that catches what runs over. */
static void
test_tank (void)
{
	const gfloat                tank_at[3] = { 0.0f, 0.0f, 0.0f };
	const gfloat                can_at[3] = { 2.0f, -2.0f, 0.0f };
	const gfloat                rim[3] = { 0.0f, 0.8f, 0.0f };
	const gfloat                into[3] = { 0.0f, 2.8f, 0.0f };
	const gfloat                down[3] = { 0.0f, (gfloat) -G, 0.0f };
	gfloat                      at[3] = { 0.0f, 1.4f, 0.0f };
	g_autoptr(LrgBond)          bond = lrg_bond_new ();
	g_autoptr(LrgDynamicsWorld) world = lrg_dynamics_world_new ();
	g_autoptr(LrgBuoyancy)      buoyancy = lrg_buoyancy_new (world);
	g_autoptr(LrgPhysicsShape)  shape = lrg_physics_shape_new_box (0.25f, 0.2f, 0.25f);
	LrgBondWay                  way;
	LrgBondVessel               tank;
	LrgBondVessel               can;
	guint                       vessel[2];
	guint                       id;
	guint                       i;

	lrg_dynamics_world_set_gravity (world, down, NULL);
	vessel[0] = lrg_bond_add_vessel (bond, tank_at, 1.0, 1.0, NULL);
	vessel[1] = lrg_bond_add_vessel (bond, can_at, 0.1, 3.0, NULL);
	(void) lrg_bond_fill (bond, vessel[0], 0, 0.8 * RHO, 293.15);
	lrg_bond_way_init (&way, vessel[0], rim, vessel[1], into, 0.2f, 0.0f);
	(void) lrg_bond_add_way (bond, &way, FALSE);
	for (i = 0; i < 2; i++)
	{
		/* both are open above */
		const gfloat top[3] = { 0.0f, i == 0 ? 1.0f : 3.0f, 0.0f };
		const gfloat out[3] = { 0.0f, i == 0 ? 1.02f : 3.02f, 0.0f };

		lrg_bond_way_init (&way, vessel[i], top, 0, out, 0.3f, 0.0f);
		way.follows = TRUE;
		(void) lrg_bond_add_way (bond, &way, FALSE);
	}
	lrg_buoyancy_add_field (buoyancy, lrg_bond_get_vessels (bond));
	g_assert_true (lrg_dynamics_world_add_body (world, shape, LRG_DYNAMICS_BODY_KINEMATIC, 0.0f, at, NULL, &id, NULL));
	for (i = 0; i < 60u * 60u; i++)
	{
		at[1] = MAX (1.4f - 0.2f * (gfloat) i / 60.0f, 0.4f);
		g_assert_true (lrg_dynamics_world_set_pose (world, id, at, upright, NULL));
		g_assert_true (lrg_dynamics_world_step (world, 1.0f / 60.0f, NULL, NULL));
		lrg_bond_step (bond, 1.0 / 60.0);
	}
	g_assert_true (lrg_bond_get_vessel (bond, vessel[0], &tank));
	g_assert_true (lrg_bond_get_vessel (bond, vessel[1], &can));
	g_assert_cmpfloat (fabs (tank.displaced - 0.1), <, 1e-6);
	g_assert_cmpfloat (fabs (tank.surface - 0.8), <, 5e-4);
	physics_check ("displacement", "What a block of 100 litres makes run over from a tank that is full to its lip", "Archimedes", "l", 100.0,
	               1e3 * can.liquid_volume, 0.5);
	/* a cork floats in it, and the level is that of its weight */
	at[1] = 2.0f;
	g_assert_true (lrg_dynamics_world_set_pose (world, id, at, upright, NULL));
	g_assert_true (lrg_dynamics_world_step (world, 1.0f / 60.0f, NULL, NULL));
	g_assert_true (lrg_dynamics_world_remove_body (world, id, NULL));
	at[1] = 0.8f;
	g_assert_true (lrg_dynamics_world_add_body (world, shape, LRG_DYNAMICS_BODY_DYNAMIC, 30.0f, at, NULL, &id, NULL));
	for (i = 0; i < 30u * 60u; i++)
	{
		g_assert_true (lrg_dynamics_world_step (world, 1.0f / 60.0f, NULL, NULL));
		lrg_bond_step (bond, 1.0 / 60.0);
	}
	g_assert_true (lrg_bond_get_vessel (bond, vessel[0], &tank));
	g_assert_cmpfloat (fabs (tank.displaced - 30.0 / RHO), <, 2e-4);
	g_assert_cmpfloat (fabs (tank.surface - tank.liquid_volume - tank.displaced), <, 1e-6);
}

/* Liquid in three dimensions, on the processor. */
static void
test_particles (void)
{
	const gfloat                  min[3] = { 0.0f, 0.0f, 0.0f };
	const gfloat                  size[3] = { 0.4f, 0.4f, 0.4f };
	const gfloat                  full[3] = { 0.4f, 0.2f, 0.4f };
	g_autoptr(LrgLiquidParticles) water = lrg_liquid_particles_new (NULL, min, size, 0.02f, 40000, LRG_AIR_BACKEND_CPU, NULL, NULL);
	g_autoptr(LrgPhysicsShape)    shape = lrg_physics_shape_new_box (0.1f, 0.05f, 0.1f);
	gdouble                       level[2] = { 0.0, 0.0 };
	gfloat                        m[16];
	guint                         block;
	guint                         part;
	guint                         i;
	guint                         k;

	g_assert_cmpuint (lrg_liquid_particles_add_box (water, 0, min, full, NULL), >, 0);
	lrg_math3d_identity (m);
	m[12] = m[14] = 0.2f;
	m[13] = 0.33f;
	block = lrg_liquid_particles_add_collider (water, shape, m);
	for (part = 0; part < 2; part++)
	{
		for (i = 0; part == 1 && i < 60; i++)
		{
			m[13] = 0.33f - 0.23f * (gfloat) i / 59.0f;
			lrg_liquid_particles_move_collider (water, block, m);
			lrg_liquid_particles_advance (water, 1.0f / 60.0f);
		}
		for (i = 0; i < 120; i++)
		{
			lrg_liquid_particles_advance (water, 1.0f / 60.0f);
			for (k = 0; k < 16; k++)
			{
				const gfloat    at[3] = { k & 1u ? 0.03f : 0.37f, 0.1f, 0.03f + 0.022f * (gfloat) k };
				LrgLiquidSample s;

				if (lrg_liquid_field_sample (LRG_LIQUID_FIELD (water), at, &s) && i >= 60)
					level[part] += s.surface / (60.0 * 16.0);
			}
		}
	}
	physics_check ("displacement", "A box of particles rises by a block of 4 litres", "Archimedes", "mm", 4.0 / 0.16, 1e3 * (level[1] - level[0]), 2.5);
}

/* A dam breaks, and what lies in the way is carried along: that costs the flood what the
 * things weigh, and no more.  Water that made room for them once stood still wherever it
 * came back, and two dozen light crates held a flood up like a wall. */
static void
test_carried (void)
{
	gdouble front[2] = { 0.0, 0.0 };
	guint   turn;

	for (turn = 0; turn < 2; turn++)
	{
		g_autoptr(LrgAirSnapshot)  shut = NULL;
		g_autoptr(LrgAirSnapshot)  open = NULL;
		g_autoptr(LrgPhysicsShape) ground = lrg_physics_shape_new_box (10.0f, 0.5f, 5.0f);
		g_autoptr(LrgPhysicsShape) crate = lrg_physics_shape_new_box (0.15f, 0.15f, 0.15f);
		const gfloat               low[3] = { 8.0f, -0.5f, 1.5f };
		const gfloat               behind[3] = { 1.5f, 0.5f, 1.5f };
		Pool                       p;
		guint                      dam;
		guint                      id;
		guint                      i;

		pool_open (&p, 15.0f, 2.0f, 0.0f);
		dam = box (p.grid, 3.5f, 0.0f, 0.0f, 3.75f, 3.0f, 3.0f);
		while (lrg_air_grid_update (p.grid))
			;
		shut = lrg_air_grid_ref_snapshot (p.grid);
		lrg_liquid_flow_set_snapshot (p.flow, shut);
		(void) lrg_liquid_flow_fill (p.flow, behind, 1.5f);
		g_assert_true (lrg_dynamics_world_add_body (p.world, ground, LRG_DYNAMICS_BODY_STATIC, 0.0f, low, NULL, &id, NULL));
		for (i = 0; i < 24u && turn == 1; i++)
		{
			const gfloat at[3] = { 4.5f + 0.5f * (gfloat) (i / 4u), 0.151f, 0.75f + 0.5f * (gfloat) (i % 4u) };

			g_assert_true (lrg_dynamics_world_add_body (p.world, crate, LRG_DYNAMICS_BODY_DYNAMIC, 8.0f, at, NULL, &id, NULL));
		}
		lrg_air_grid_set_shape_enabled (p.grid, dam, FALSE);
		while (lrg_air_grid_update (p.grid))
			;
		open = lrg_air_grid_ref_snapshot (p.grid);
		lrg_liquid_flow_set_snapshot (p.flow, open);
		for (i = 0; i < 80u; i++)
			pool_step (&p);
		for (i = 0; i < 120u; i++)
		{
			const gfloat    at[3] = { 0.5625f + 0.125f * (gfloat) i, 0.3f, 1.5f };
			LrgLiquidSample s;

			if (lrg_liquid_field_sample (LRG_LIQUID_FIELD (p.flow), at, &s) && s.surface - s.floor > 0.03f)
				front[turn] = at[0] - 3.5;
		}
		pool_close (&p);
	}
	g_test_message ("the water has come %.2f m, and %.2f with 24 crates in its way", front[0], front[1]);
	g_assert_cmpfloat (front[0], >, 4.0);
	g_assert_cmpfloat (front[1], >, 0.8 * front[0]);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/liquid/displace/floats", test_floats);
	g_test_add_func ("/liquid/displace/moved", test_moved);
	g_test_add_func ("/liquid/displace/placed", test_placed);
	g_test_add_func ("/liquid/displace/walls", test_walls);
	g_test_add_func ("/liquid/displace/bell", test_bell);
	g_test_add_func ("/liquid/displace/wave", test_wave);
	g_test_add_func ("/liquid/displace/carried", test_carried);
	g_test_add_func ("/liquid/displace/basin", test_basin);
	g_test_add_func ("/liquid/displace/tank", test_tank);
	g_test_add_func ("/liquid/displace/particles", test_particles);
	return g_test_run ();
}
