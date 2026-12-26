/* test-liquid-level.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Liquid in level files: LrgLiquidComponent and LrgLiquidSourceComponent.
 */

#include <math.h>
#include <string.h>
#include <glib/gstdio.h>
#include <libregnum.h>

static const gchar level_text[] =
	"type: level\n"
	"name: liquid-test\n"
	"default_view: 3d\n"
	"nodes:\n"
	"  - name: Flood\n"
	"    transform: {location: [0, 1.5, 0]}\n"
	"    components:\n"
	"      - {type: liquid3d, props: {liquid: sea-water, size-x: 8, size-y: 4, size-z: 4, cell: 0.25}}\n"
	"  - name: Floor\n"
	"    transform: {location: [0, -0.125, 0]}\n"
	"    visual: {kind: primitive, primitive: cube, params: {size_x: 8, size_y: 0.25, size_z: 4}}\n"
	"    components:\n"
	"      - {type: rigid-body3d, props: {body-kind: static}}\n"
	"      - {type: collider3d, props: {kind: box, half-extent-x: 4, half-extent-y: 0.125, half-extent-z: 2}}\n"
	"  - name: Wall N\n"
	"    transform: {location: [0, 1, -1.875]}\n"
	"    visual: {kind: primitive, primitive: cube, params: {size_x: 8, size_y: 2, size_z: 0.25}}\n"
	"  - name: Wall S\n"
	"    transform: {location: [0, 1, 1.875]}\n"
	"    visual: {kind: primitive, primitive: cube, params: {size_x: 8, size_y: 2, size_z: 0.25}}\n"
	"  - name: Wall W\n"
	"    transform: {location: [-3.875, 1, 0]}\n"
	"    visual: {kind: primitive, primitive: cube, params: {size_x: 0.25, size_y: 2, size_z: 3.5}}\n"
	"  - name: Wall E\n"
	"    transform: {location: [3.875, 1, 0]}\n"
	"    visual: {kind: primitive, primitive: cube, params: {size_x: 0.25, size_y: 2, size_z: 3.5}}\n"
	"  - name: Dam\n"
	"    transform: {location: [0.125, 1, 0]}\n"
	"    visual: {kind: primitive, primitive: cube, params: {size_x: 0.25, size_y: 2, size_z: 3.5}}\n"
	"  - name: Crate\n"
	"    transform: {location: [-2, 1.4, 0]}\n"
	"    visual: {kind: primitive, primitive: cube, params: {size_x: 0.5, size_y: 0.5, size_z: 0.5}}\n"
	"    components:\n"
	"      - {type: rigid-body3d, props: {body-kind: dynamic, mass: 60}}\n"
	"      - {type: collider3d, props: {kind: box, half-extent-x: 0.25, half-extent-y: 0.25, half-extent-z: 0.25}}\n"
	"  - name: Pool\n"
	"    transform: {location: [-2, 0.05, 0.5]}\n"
	"    components:\n"
	"      - {type: liquid-source3d, props: {fill: 0.95}}\n"
	"  - name: Tap\n"
	"    transform: {location: [-3, 0.5, 1]}\n"
	"    components:\n"
	"      - {type: liquid-source3d, props: {rate: 0, radius: 0.3}}\n";

static LrgEntity3D *
find (LrgWorld3D  *world,
      const gchar *name)
{
	g_autoptr(GPtrArray) all = lrg_entity3d_get_children (lrg_world3d_get_root (world));
	guint                i;

	for (i = 0; i < all->len; i++)
		if (g_strcmp0 (lrg_entity3d_get_name (g_ptr_array_index (all, i)), name) == 0)
			return g_ptr_array_index (all, i);
	g_assert_not_reached ();
	return NULL;
}

static LrgWorld3D *
load (void)
{
	g_autofree gchar    *path = g_build_filename (g_get_tmp_dir (), "lrg-test-liquid-XXXXXX.rlevel", NULL);
	g_autoptr(LrgLevel)  level = NULL;
	g_autoptr(GError)    error = NULL;
	LrgWorld3D          *world = lrg_world3d_new ();
	gint                 fd = g_mkstemp (path);

	g_assert_cmpint (fd, >=, 0);
	g_close (fd, NULL);
	g_assert_true (g_file_set_contents (path, level_text, -1, NULL));
	level = lrg_level_load_world3d (path, world, &error);
	g_assert_no_error (error);
	g_assert_nonnull (level);
	g_unlink (path);
	lrg_world3d_ensure_physics (world);
	return world;
}

static void
run (LrgWorld3D *world,
     gdouble     seconds)
{
	guint n = (guint) (seconds * 60.0);

	while (n-- > 0)
		lrg_world3d_step (world, 1.0f / 60.0f);
}

static gdouble
level_at (LrgLiquidFlow *flow,
          gfloat         x)
{
	const gfloat    p[3] = { x, 0.5f, 0.6f };
	LrgLiquidSample s;

	return lrg_liquid_field_sample (LRG_LIQUID_FIELD (flow), p, &s) ? s.surface : 0.0;
}

static void
test_level (void)
{
	g_autoptr(LrgWorld3D) world = load ();
	LrgLiquidComponent   *liquid = LRG_LIQUID_COMPONENT (lrg_entity3d_get_component (find (world, "Flood"), LRG_TYPE_LIQUID_COMPONENT));
	LrgComponent         *tap = lrg_entity3d_get_component (find (world, "Tap"), LRG_TYPE_LIQUID_SOURCE_COMPONENT);
	LrgLiquidFlow        *flow;
	gdouble               before;
	gfloat                p[3];

	g_assert_null (lrg_liquid_component_get_flow (liquid));
	run (world, 30.0);
	flow = lrg_liquid_component_get_flow (liquid);
	g_assert_nonnull (flow);
	g_assert_nonnull (lrg_liquid_component_get_buoyancy (liquid));
	g_assert_nonnull (lrg_liquid_component_get_surface (liquid));
	/* 3.75 x 3.5 m, 1 m deep, and what 60 kg displace */
	g_test_message ("%.3f m3, level %.4f", lrg_liquid_flow_get_volume (flow), level_at (flow, -3.0f));
	g_assert_cmpfloat_with_epsilon (lrg_liquid_flow_get_volume (flow), 13.125, 0.15);
	g_assert_cmpfloat_with_epsilon (level_at (flow, -3.0f), 1.0 + 60.0 / 1024.8 / 13.125, 0.01);
	g_assert_cmpfloat (level_at (flow, 2.0f), ==, 0.0);
	/* the crate floats and is no wall to the water */
	lrg_entity3d_get_world_position (find (world, "Crate"), p);
	g_test_message ("crate at %.3f", p[1]);
	g_assert_cmpfloat_with_epsilon (p[1], 1.0 + 0.25 - 60.0 / 1024.8 / 0.25, 0.02);

	/* the dam goes */
	lrg_entity3d_set_active (find (world, "Dam"), FALSE);
	before = lrg_liquid_flow_get_volume (flow);
	run (world, 60.0);
	g_test_message ("after the dam %.3f and %.3f m", level_at (flow, -3.0f), level_at (flow, 3.0f));
	g_assert_cmpfloat_with_epsilon (lrg_liquid_flow_get_volume (flow), before, 0.001);
	g_assert_cmpfloat_with_epsilon (level_at (flow, 3.0f), (13.125 + 0.0585) / 26.25, 0.02);

	/* taps and rain */
	g_object_set (tap, "rate", 0.1f, NULL);
	run (world, 10.0);
	g_object_set (tap, "rate", 0.0f, NULL);
	g_assert_cmpfloat_with_epsilon (lrg_liquid_flow_get_volume (flow), before + 1.0, 0.02);
	/* a jet where nothing in the level has particles: pi r2 v on the floor */
	before = lrg_liquid_flow_get_volume (flow);
	g_object_set (tap, "jet", TRUE, "radius", 0.05f, "velocity-y", -4.0f, "rate", 1.0f, NULL);
	run (world, 10.0);
	g_object_set (tap, "rate", 0.0f, NULL);
	g_test_message ("a jet without particles gave %.4f m3", lrg_liquid_flow_get_volume (flow) - before);
	g_assert_cmpfloat_with_epsilon (lrg_liquid_flow_get_volume (flow) - before, G_PI * 0.0025 * 4.0 * 10.0, 0.01);
	before = lrg_liquid_flow_get_volume (flow) - 1.0;
	g_object_set (liquid, "rain", 3600.0f, NULL);
	run (world, 10.0);
	g_test_message ("rain gave %.3f m3", lrg_liquid_flow_get_volume (flow) - before - 1.0);
	/* a millimetre a second on 7.5 x 3.5 m and what runs off the walls */
	g_assert_cmpfloat (lrg_liquid_flow_get_volume (flow) - before - 1.0, >, 0.25);
	g_assert_cmpfloat (lrg_liquid_flow_get_volume (flow) - before - 1.0, <, 0.34);
}

/* Only floating, in drawn water; and a grid of somebody else. */
static void
test_floating (void)
{
	g_autoptr(LrgWorld3D)         world = lrg_world3d_new ();
	g_autoptr(LrgEntity3D)        lake = lrg_entity3d_new ();
	g_autoptr(LrgEntity3D)        ball = lrg_entity3d_new ();
	g_autoptr(LrgWaterComponent)  water = lrg_water_component_new ();
	g_autoptr(LrgLiquidComponent) liquid = lrg_liquid_component_new (NULL, 0.0f, 0.0f, 0.0f);
	g_autoptr(LrgLiquidComponent) second = lrg_liquid_component_new (NULL, 0.0f, 0.0f, 0.0f);
	g_autoptr(LrgLiquidSourceComponent) spring = lrg_liquid_source_component_new (0.5f, 0.2f);
	g_autoptr(LrgRigidBodyComponent)  body = lrg_rigid_body_component_new (LRG_DYNAMICS_BODY_DYNAMIC);
	g_autoptr(LrgColliderComponent3D) shape = g_object_new (LRG_TYPE_COLLIDER_COMPONENT3D, "kind", LRG_COLLIDER3D_SPHERE, "radius", 0.3f, NULL);
	const gfloat                  min[3] = { -2.0f, 0.0f, -2.0f };
	const gfloat                  size[3] = { 4.0f, 2.0f, 4.0f };
	const gfloat                  at[3] = { 0.0f, 1.0f, 0.0f };
	g_autoptr(LrgAirGrid)         grid = lrg_air_grid_new (min, size, 0.125f);
	gfloat                        p[3];

	lrg_water_body_set_wave_count (lrg_water_component_get_body (water), 0);
	lrg_rigid_body_component_set_mass (body, 0.5f * 998.2f * 4.18879f * 0.027f);
	lrg_entity3d_add_component (lake, LRG_COMPONENT (water));
	lrg_entity3d_add_component (lake, LRG_COMPONENT (liquid));
	/* another flood in the level lifts nothing twice */
	lrg_entity3d_add_component (lake, LRG_COMPONENT (second));
	lrg_entity3d_add_component (ball, LRG_COMPONENT (body));
	lrg_entity3d_add_component (ball, LRG_COMPONENT (shape));
	lrg_entity3d_set_position (ball, at);
	lrg_world3d_add_entity (world, lake);
	lrg_world3d_add_entity (world, ball);
	lrg_world3d_ensure_physics (world);
	run (world, 40.0);
	g_assert_null (lrg_liquid_component_get_flow (liquid));
	lrg_entity3d_get_world_position (ball, p);
	g_test_message ("ball of half the weight at %.4f", p[1]);
	g_assert_cmpfloat_with_epsilon (p[1], lrg_water_body_get_level (lrg_water_component_get_body (water)), 0.01);

	g_assert_true (lrg_liquid_component_get_buoyancy (liquid) == lrg_liquid_component_get_buoyancy (second));

	/* switched off, it lets go */
	lrg_component_set_enabled (LRG_COMPONENT (second), FALSE);
	g_assert_null (lrg_liquid_component_get_buoyancy (second));
	run (world, 1.0);
	lrg_entity3d_get_world_position (ball, p);
	g_assert_cmpfloat (p[1], >, -0.1f);
	lrg_component_set_enabled (LRG_COMPONENT (liquid), FALSE);
	run (world, 1.0);
	lrg_entity3d_get_world_position (ball, p);
	g_test_message ("without liquid at %.2f", p[1]);
	g_assert_cmpfloat (p[1], <, -3.0f);
	lrg_component_set_enabled (LRG_COMPONENT (liquid), TRUE);

	/* it is told where the floors are; the ball is none */
	lrg_air_grid_set_skip_movers (grid, TRUE);
	lrg_air_grid_sync_world (grid, world);
	lrg_air_grid_update (grid);
	lrg_liquid_component_set_grid (liquid, grid, 1);
	g_object_set (liquid, "size-x", 4.0f, "size-y", 4.0f, "size-z", 4.0f, "floating", FALSE, NULL);
	lrg_entity3d_add_component (lake, LRG_COMPONENT (spring));
	run (world, 1.0);
	g_assert_nonnull (lrg_liquid_component_get_flow (liquid));
	g_assert_null (lrg_liquid_component_get_buoyancy (liquid));
	{
		gdouble in;

		lrg_liquid_flow_get_passed_volume (lrg_liquid_component_get_flow (liquid), &in, NULL, NULL);
		g_assert_cmpfloat_with_epsilon (in, 0.5, 0.01);
		/* a spring that is taken out of the level dries up */
		lrg_entity3d_remove_component (lake, LRG_COMPONENT (spring));
		run (world, 1.0);
		lrg_liquid_flow_get_passed_volume (lrg_liquid_component_get_flow (liquid), &in, NULL, NULL);
		g_assert_cmpfloat_with_epsilon (in, 0.5, 0.01);
	}
}

/* A tank of particles in a level lifts what falls into it, a jet that is taken
 * out of the level stops, and beside a lake nothing is lifted twice. */
static void
test_tank (void)
{
	g_autoptr(LrgWorld3D)                  world = lrg_world3d_new ();
	g_autoptr(LrgEntity3D)                 tank = lrg_entity3d_new ();
	g_autoptr(LrgEntity3D)                 tap = lrg_entity3d_new ();
	g_autoptr(LrgEntity3D)                 ball = lrg_entity3d_new ();
	g_autoptr(LrgLiquidComponent)          liquid = lrg_liquid_component_new (NULL, 0.0f, 0.0f, 0.0f);
	g_autoptr(LrgLiquidSourceComponent)    jet = lrg_liquid_source_component_new (1.0f, 0.03f);
	g_autoptr(LrgRigidBodyComponent)       body = lrg_rigid_body_component_new (LRG_DYNAMICS_BODY_DYNAMIC);
	g_autoptr(LrgColliderComponent3D)      shape = g_object_new (LRG_TYPE_COLLIDER_COMPONENT3D, "kind", LRG_COLLIDER3D_SPHERE,
	                                                             "radius", 0.15f, NULL);
	g_autoptr(LrgLiquidParticlesComponent) component = NULL;
	const gfloat                           above[3] = { 0.0f, 0.3f, 0.0f };
	const gfloat                           beside[3] = { 0.35f, 0.3f, 0.35f };
	const gfloat                           outside[3] = { 2.0f, 0.3f, 0.35f };
	LrgLiquidParticles                    *p;
	gfloat                                 x[3];
	guint                                  n;
	guint                                  i;

	component = g_object_new (LRG_TYPE_LIQUID_PARTICLES_COMPONENT, "size-x", 1.0f, "size-y", 1.0f, "size-z", 1.0f, "cell", 0.05f,
	                          "fill", 0.5f, "max-particles", 60000, NULL);
	g_object_set (jet, "jet", TRUE, "velocity-y", -1.0f, NULL);
	lrg_rigid_body_component_set_mass (body, 0.5f * 998.2f * 4.18879f * 0.003375f);
	lrg_entity3d_add_component (tank, LRG_COMPONENT (component));
	lrg_entity3d_add_component (tank, LRG_COMPONENT (liquid));
	lrg_entity3d_add_component (tap, LRG_COMPONENT (jet));
	lrg_entity3d_add_component (ball, LRG_COMPONENT (body));
	lrg_entity3d_add_component (ball, LRG_COMPONENT (shape));
	lrg_entity3d_set_position (tap, beside);
	lrg_entity3d_set_position (ball, above);
	lrg_world3d_add_entity (world, tank);
	lrg_world3d_add_entity (world, tap);
	lrg_world3d_add_entity (world, ball);
	lrg_world3d_ensure_physics (world);
	run (world, 1.0);
	p = lrg_liquid_particles_component_get_particles (component);
	g_assert_nonnull (p);
	g_assert_nonnull (lrg_liquid_particles_component_get_buoyancy (component));
	g_assert_true (lrg_liquid_particles_component_get_buoyancy (component) == lrg_liquid_component_get_buoyancy (liquid));
	n = lrg_liquid_particles_get_count (p);
	g_assert_cmpuint (n, >, 32000);
	/* a hose that is carried out of the box gives nothing in it, nor does one that
	 * is a spring from now on */
	for (i = 0; i < 2; i++)
	{
		if (i == 0)
			lrg_entity3d_set_position (tap, outside);
		else
			g_object_set (jet, "jet", FALSE, NULL);
		run (world, 0.05);
		n = lrg_liquid_particles_get_count (p);
		run (world, 0.3);
		g_assert_cmpuint (lrg_liquid_particles_get_count (p), ==, n);
		lrg_entity3d_set_position (tap, beside);
		g_object_set (jet, "jet", TRUE, NULL);
		run (world, 0.3);
		g_assert_cmpuint (lrg_liquid_particles_get_count (p), >, n);
	}
	lrg_entity3d_remove_component (tap, LRG_COMPONENT (jet));
	run (world, 0.1);
	n = lrg_liquid_particles_get_count (p);
	run (world, 6.0);
	g_assert_cmpuint (lrg_liquid_particles_get_count (p), ==, n);
	/* half under: its middle is at the surface, 0.5 m and what came in */
	lrg_entity3d_get_world_position (ball, x);
	g_test_message ("ball at %.3f %.3f %.3f in %u particles", x[0], x[1], x[2], n);
	g_assert_cmpfloat_with_epsilon (x[1], -0.5 + n * lrg_liquid_particles_get_particle_volume (p) + 0.007, 0.04);

	lrg_component_set_enabled (LRG_COMPONENT (component), FALSE);
	g_assert_null (lrg_liquid_particles_component_get_buoyancy (component));
}

/* Taps of other liquids, mud, heat and a film of oil, as a level has them: in a
 * tank of particles, and on floors. */
static void
test_brought (void)
{
	g_autoptr(LrgWorld3D)                  world = lrg_world3d_new ();
	g_autoptr(LrgEntity3D)                 tank = lrg_entity3d_new ();
	g_autoptr(LrgEntity3D)                 tap = lrg_entity3d_new ();
	g_autoptr(LrgEntity3D)                 wound = lrg_entity3d_new ();
	g_autoptr(LrgLiquidParticlesComponent) component = NULL;
	g_autoptr(LrgLiquidSourceComponent)    jet = NULL;
	g_autoptr(LrgLiquidSourceComponent)    dirt = NULL;
	const gfloat                           above[3] = { 0.0f, 0.15f, 0.0f };
	const gfloat                           in[3] = { 0.1f, -0.1f, 0.0f };
	LrgLiquidParticles                    *p;
	LrgLiquidTotals                        totals;
	g_autofree gchar                      *name = NULL;

	component = g_object_new (LRG_TYPE_LIQUID_PARTICLES_COMPONENT, "size-x", 0.4f, "size-y", 0.4f, "size-z", 0.4f, "cell", 0.025f, "fill", 0.2f,
	                          "max-particles", 40000, "temperature", 300.0f, "air-transfer", 10.0f, "wall-transfer", 0.0f, NULL);
	jet = g_object_new (LRG_TYPE_LIQUID_SOURCE_COMPONENT, "jet", TRUE, "rate", 1.0f, "radius", 0.02f, "velocity-y", -0.5f, "liquid", "oil",
	                    "temperature", 350.0f, NULL);
	dirt = g_object_new (LRG_TYPE_LIQUID_SOURCE_COMPONENT, "rate", 0.0f, "radius", 0.05f, "matter", "mud", "matter-rate", 0.01f, "heat", 1000.0f, NULL);
	g_object_get (jet, "liquid", &name, NULL);
	g_assert_cmpstr (name, ==, "oil");
	lrg_entity3d_add_component (tank, LRG_COMPONENT (component));
	lrg_entity3d_add_component (tap, LRG_COMPONENT (jet));
	lrg_entity3d_add_component (wound, LRG_COMPONENT (dirt));
	lrg_entity3d_set_position (tap, above);
	lrg_entity3d_set_position (wound, in);
	lrg_world3d_add_entity (world, tank);
	lrg_world3d_add_entity (world, tap);
	lrg_world3d_add_entity (world, wound);
	run (world, 2.0);
	p = lrg_liquid_particles_component_get_particles (component);
	g_assert_nonnull (p);
	g_assert_nonnull (lrg_liquid_particles_get_liquid (p, 1));
	g_assert_cmpfloat (lrg_liquid_particles_get_liquid (p, 1)->density, ==, 911.0f);
	g_assert_true (lrg_liquid_particles_get_totals (p, &totals));
	g_test_message ("%.2f l of water, %.2f l of oil, %.1f g of mud, %.2f K", totals.volume[0] * 1e3, totals.volume[1] * 1e3, totals.matter[0] * 1e3,
	                totals.temperature);
	g_assert_cmpfloat_with_epsilon (totals.volume[0], 0.032, 1e-4);
	/* pi r2 v for two seconds */
	g_assert_cmpfloat_with_epsilon (totals.volume[1], 1.2566e-3, 5e-5);
	g_assert_cmpfloat_with_epsilon (totals.matter[0], 0.02, 0.001);
	g_assert_cmpfloat (totals.temperature, >, 300.0);
}

static void
test_brought_flow (void)
{
	g_autoptr(LrgWorld3D)               world = lrg_world3d_new ();
	g_autoptr(LrgEntity3D)              place = lrg_entity3d_new ();
	g_autoptr(LrgEntity3D)              tap = lrg_entity3d_new ();
	g_autoptr(LrgAirGrid)               grid = NULL;
	g_autoptr(LrgLiquidComponent)       liquid = lrg_liquid_component_new (NULL, 4.0f, 2.0f, 4.0f);
	g_autoptr(LrgLiquidSourceComponent) bath = g_object_new (LRG_TYPE_LIQUID_SOURCE_COMPONENT, "fill", 0.5f, NULL);
	g_autoptr(LrgLiquidSourceComponent) oil = NULL;
	const gfloat                        min[3] = { -2.0f, -1.0f, -2.0f };
	const gfloat                        size[3] = { 4.0f, 2.0f, 4.0f };
	const gfloat                        at[3] = { 0.0f, -0.8f, 0.0f };
	LrgLiquidFlow                      *flow;
	LrgLiquidTotals                     totals;

	/* a room that is closed all round */
	grid = lrg_air_grid_new (min, size, 0.25f);
	lrg_air_grid_set_open_sides (grid, LRG_AIR_SIDE_NONE);
	lrg_air_grid_update (grid);
	lrg_liquid_component_set_grid (liquid, grid, 0);
	g_object_set (liquid, "temperature", 330.0f, "air-transfer", 100.0f, "floating", FALSE, NULL);
	oil = g_object_new (LRG_TYPE_LIQUID_SOURCE_COMPONENT, "rate", 0.001f, "volume", 0.01f, "liquid", "oil", "radius", 0.4f, "matter", "sand",
	                    "matter-rate", 0.5f, NULL);
	lrg_entity3d_add_component (place, LRG_COMPONENT (liquid));
	lrg_entity3d_add_component (tap, LRG_COMPONENT (bath));
	lrg_entity3d_add_component (tap, LRG_COMPONENT (oil));
	lrg_entity3d_set_position (tap, at);
	lrg_world3d_add_entity (world, place);
	lrg_world3d_add_entity (world, tap);
	run (world, 4.0);
	flow = lrg_liquid_component_get_flow (liquid);
	g_assert_nonnull (flow);
	g_assert_nonnull (lrg_liquid_flow_get_film (flow));
	lrg_liquid_flow_get_totals (flow, &totals, NULL);
	g_test_message ("%.3f m3, %.4f m3 of oil, %.2f kg of sand, %.3f K", totals.volume[0], totals.volume[1], totals.matter[0], totals.temperature);
	g_assert_cmpfloat_with_epsilon (totals.volume[0], 16.0 * 0.7, 0.3);
	g_assert_cmpfloat_with_epsilon (totals.volume[1], 0.014, 0.0003);
	g_assert_cmpfloat_with_epsilon (totals.matter[0], 2.0, 0.05);
	g_assert_cmpfloat (totals.temperature, <, 330.0);
	g_assert_cmpfloat (totals.temperature, >, 329.0);
}

/* A name that is written wrong in a level is told, not poured as water in silence. */
static void
test_wrong_names (void)
{
	g_autoptr(LrgLiquidSourceComponent) source = lrg_liquid_source_component_new (0.0f, 0.1f);

	g_test_expect_message (NULL, G_LOG_LEVEL_WARNING, "*no liquid 'petroll'*");
	g_object_set (source, "liquid", "petroll", NULL);
	g_test_expect_message (NULL, G_LOG_LEVEL_WARNING, "*no matter 'mudd'*");
	g_object_set (source, "matter", "mudd", NULL);
	g_test_assert_expected_messages ();
	g_object_set (source, "liquid", "oil", "matter", "mud", NULL);
	g_object_set (source, "liquid", "", "matter", NULL, NULL);
}

/* A small tank with water about a body in it.  @first and @then: the angles it is made
 * with, and those it is given when the body is in it; @by_hand: said once more to the
 * liquid itself, to the body as to the walls. */
static void
wet_tank (gfloat     first,
          gfloat     then,
          gboolean   by_hand,
          GChecksum *sum)
{
	g_autoptr(LrgWorld3D)                  world = lrg_world3d_new ();
	g_autoptr(LrgEntity3D)                 tank = lrg_entity3d_new ();
	g_autoptr(LrgEntity3D)                 ball = lrg_entity3d_new ();
	g_autoptr(LrgRigidBodyComponent)       body = lrg_rigid_body_component_new (LRG_DYNAMICS_BODY_KINEMATIC);
	g_autoptr(LrgColliderComponent3D)      shape = g_object_new (LRG_TYPE_COLLIDER_COMPONENT3D, "kind", LRG_COLLIDER3D_BOX, "half-extent-x", 0.004f,
	                                                             "half-extent-y", 0.004f, "half-extent-z", 0.004f, NULL);
	g_autoptr(LrgLiquidParticlesComponent) component = NULL;
	const gfloat                           lo[3] = { -0.007f, -0.007f, -0.007f };
	const gfloat                           hi[3] = { 0.007f, -0.001f, 0.007f };
	LrgLiquidParticles                    *p;
	const gfloat                          *x;
	guint                                  n;

	component = g_object_new (LRG_TYPE_LIQUID_PARTICLES_COMPONENT, "size-x", 0.02f, "size-y", 0.02f, "size-z", 0.02f, "cell", 0.001f,
	                          "advancing-angle", first, "receding-angle", first, NULL);
	lrg_entity3d_add_component (tank, LRG_COMPONENT (component));
	lrg_entity3d_add_component (ball, LRG_COMPONENT (body));
	lrg_entity3d_add_component (ball, LRG_COMPONENT (shape));
	lrg_world3d_add_entity (world, tank);
	lrg_world3d_add_entity (world, ball);
	lrg_world3d_ensure_physics (world);
	run (world, 0.05);
	p = lrg_liquid_particles_component_get_particles (component);
	g_assert_nonnull (p);
	if (then != first)
		g_object_set (component, "advancing-angle", then, "receding-angle", then, NULL);
	if (by_hand)
	{
		lrg_liquid_particles_set_wetting (p, G_MAXUINT, then, then);
		lrg_liquid_particles_set_wetting (p, 0, then, then);
	}
	g_assert_cmpuint (lrg_liquid_particles_add_box (p, 0, lo, hi, NULL), >, 0);
	run (world, 0.3);
	x = lrg_liquid_particles_read (p, &n);
	g_assert_cmpuint (n, >, 0);
	g_checksum_update (sum, (const guchar *) x, (gssize) (n * sizeof (gfloat)));
}

/* Angles that are changed while a body is in the liquid are those of the body, too, and
 * with none nothing clings any more. */
static void
test_wetting (void)
{
	static const gfloat tanks[5][3] = {
		{ 90.0f, 30.0f, 0.0f }, { 90.0f, 30.0f, 1.0f }, { 90.0f, 90.0f, 0.0f }, { 60.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f }
	};
	gchar *sums[5];
	guint  i;

	for (i = 0; i < 5; i++)
	{
		g_autoptr(GChecksum) sum = g_checksum_new (G_CHECKSUM_SHA256);

		wet_tank (tanks[i][0], tanks[i][1], tanks[i][2] > 0.0f, sum);
		sums[i] = g_strdup (g_checksum_get_string (sum));
	}
	/* that they matter here at all */
	g_assert_cmpstr (sums[1], !=, sums[2]);
	g_assert_cmpstr (sums[2], !=, sums[4]);
	g_assert_cmpstr (sums[0], ==, sums[1]);
	g_assert_cmpstr (sums[3], ==, sums[4]);
	for (i = 0; i < 5; i++)
		g_free (sums[i]);
}

int
main (int   argc,
      char *argv[])
{
	g_autoptr(GError) error = NULL;

	g_test_init (&argc, &argv, NULL);
	g_assert_true (lrg_engine_startup (lrg_engine_get_default (), &error));
	g_test_add_func ("/liquid/level/file", test_level);
	g_test_add_func ("/liquid/level/floating", test_floating);
	g_test_add_func ("/liquid/level/tank", test_tank);
	g_test_add_func ("/liquid/level/wetting", test_wetting);
	g_test_add_func ("/liquid/level/brought", test_brought);
	g_test_add_func ("/liquid/level/brought-flow", test_brought_flow);
	g_test_add_func ("/liquid/level/wrong-names", test_wrong_names);
	return g_test_run ();
}
