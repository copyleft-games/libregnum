/* test-destruction-terrain-deform.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgDestructibleTerrain (craters: the profile formula, depth from
 * energy, seams, bedrock, scorch, heightfield bodies, restore, state)
 * and LrgDeformableMesh (the subdivided box, dents bounded by the
 * material, depth from energy against the yield, shells, normals,
 * following a body, tearing, state) and the deformable3d component.
 */

#include <glib.h>
#include <math.h>
#include <string.h>
#include <libregnum.h>

#define STEP (1.0 / 60.0)
#define RES  (16)
#define SIZE (16.0f)

/* ==========================================================================
 * Terrain
 * ========================================================================== */

/* flat_terrain:
 * 2 x 2 chunks of 16 m, 16 cells each, flat at height 0. */
static LrgTerrain *
flat_terrain (void)
{
	LrgTerrain *t = lrg_terrain_new (RES, SIZE);
	gfloat      heights[(RES + 1) * (RES + 1)];
	guint       mats[RES * RES];
	gint        cx;
	gint        cz;

	memset (heights, 0, sizeof (heights));
	memset (mats, 0, sizeof (mats));
	for (cz = 0; cz < 2; cz++)
		for (cx = 0; cx < 2; cx++)
			g_assert_true (lrg_terrain_set_chunk (t, cx, cz, heights, G_N_ELEMENTS (heights), mats, NULL, NULL));
	return t;
}

/* The crater formula's values. */
static void
test_profile (void)
{
	const gdouble R = 4.0;
	const gdouble D = 2.0;
	gdouble       w = 1.0 / 0.35;

	g_assert_cmpfloat_with_epsilon (lrg_destructible_terrain_crater_profile (0.0, R, D, 0.25),
	                                -D + 0.25 * D * exp (-w * w), 1e-12);
	g_assert_cmpfloat_with_epsilon (lrg_destructible_terrain_crater_profile (R, R, D, 0.25), 0.25 * D, 1e-12);
	g_assert_cmpfloat_with_epsilon (lrg_destructible_terrain_crater_profile (2.0, R, D, 0.0), -D * (1.0 - 0.25), 1e-12);
	g_assert_cmpfloat (lrg_destructible_terrain_crater_profile (2.01 * R, R, D, 0.25), ==, 0.0);
	g_assert_cmpfloat (lrg_destructible_terrain_crater_profile (1.0, 0.0, D, 0.25), ==, 0.0);
	g_assert_cmpfloat (lrg_destructible_terrain_crater_profile (1.0, R, -1.0, 0.25), ==, 0.0);
}

/* A crater across the corner of four chunks: the shared edge samples
 * agree (no seam), the centre is the formula, bedrock holds, scorch
 * marks the inside, restore puts it all back. */
static void
test_crater (void)
{
	g_autoptr(LrgTerrain)             t = flat_terrain ();
	g_autoptr(LrgDestructibleTerrain) d = lrg_destructible_terrain_new ("ground", t, NULL);
	const gfloat                     *h00;
	const gfloat                     *h10;
	const guint                      *m;
	gfloat                            h;
	guint                             changed;
	guint                             j;

	g_assert_true (lrg_destructible_terrain_get_terrain (d) == t);
	g_object_set (d, "scorch-material", 3, "min-height", -1.0, "max-depth", 5.0, NULL);
	changed = lrg_destructible_terrain_crater (d, 16.0, 16.0, 3.0, 2.0);
	g_assert_cmpuint (changed, ==, 4);
	g_assert_cmpuint (lrg_destructible_terrain_get_crater_count (d), ==, 1);
	g_assert_cmpint (lrg_destructible_get_state (LRG_DESTRUCTIBLE (d)), ==, LRG_DESTRUCTIBLE_STATE_DAMAGED);

	/* the centre: the formula, clamped at bedrock (-1) */
	g_assert_true (lrg_terrain_height_at (t, 16.0, 16.0, &h));
	g_assert_cmpfloat_with_epsilon (h, -1.0f, 1e-5f);
	/* half way: -2 x 0.75 = -1.5 clamped too; 2.5 m: formula */
	g_assert_true (lrg_terrain_height_at (t, 16.0, 18.0, &h));
	g_assert_cmpfloat_with_epsilon (h, (gfloat) MAX (lrg_destructible_terrain_crater_profile (2.0, 3.0, 2.0, 0.25), -1.0),
	                                1e-4f);
	/* the seam between chunk (0,0) and (1,0) at x = 16: same samples */
	h00 = lrg_terrain_get_chunk_heights (t, 0, 0, NULL);
	h10 = lrg_terrain_get_chunk_heights (t, 1, 0, NULL);
	for (j = 0; j <= RES; j++)
		g_assert_cmpfloat (h00[j * (RES + 1) + RES], ==, h10[j * (RES + 1)]);
	/* scorched inside */
	m = lrg_terrain_get_chunk_materials (t, 0, 0, NULL);
	g_assert_cmpuint (m[(RES - 1) * RES + RES - 1], ==, 3);
	g_assert_cmpuint (m[0], ==, 0);
	/* nowhere loaded: nothing */
	g_assert_cmpuint (lrg_destructible_terrain_crater (d, 500.0, 500.0, 3.0, 2.0), ==, 0);
	g_assert_cmpuint (lrg_destructible_terrain_crater (d, 16.0, 16.0, 0.0, 2.0), ==, 0);

	lrg_destructible_restore (LRG_DESTRUCTIBLE (d));
	g_assert_true (lrg_terrain_height_at (t, 16.0, 16.0, &h));
	g_assert_cmpfloat (h, ==, 0.0f);
	m = lrg_terrain_get_chunk_materials (t, 0, 0, NULL);
	g_assert_cmpuint (m[(RES - 1) * RES + RES - 1], ==, 0);
	g_assert_cmpuint (lrg_destructible_terrain_get_crater_count (d), ==, 0);
	g_assert_cmpint (lrg_destructible_get_state (LRG_DESTRUCTIBLE (d)), ==, LRG_DESTRUCTIBLE_STATE_INTACT);
}

/* A blast's crater: radius = event radius x crater-scale, depth from
 * the energy (V = E_eff / toughness, D = 2 V / (pi R²)); a slice digs
 * nothing. */
static void
test_blast_crater (void)
{
	g_autoptr(LrgTerrain)             t = flat_terrain ();
	g_autoptr(LrgDestructionMaterial) dirt = lrg_destruction_material_new_preset ("dirt", NULL);
	g_autoptr(LrgDestructibleTerrain) d = lrg_destructible_terrain_new ("ground", t, dirt);
	g_autoptr(LrgDestructionWorld)    world = lrg_destruction_world_new ();
	const gdouble                     at[3] = { 8.0, 0.0, 8.0 };
	const gdouble                     up[3] = { 0.0, 1.0, 0.0 };
	g_autoptr(LrgDamageEvent)         blast = lrg_damage_event_new_explosion (at, 5.0, 2.0e5);
	g_autoptr(LrgDamageEvent)         cut = lrg_damage_event_new_slice (at, up, 3.0, 1.0e6);
	gdouble                           effective;
	gdouble                           radius;
	gdouble                           depth;
	gfloat                            h;
	gdouble                           wexp;

	g_object_set (d, "max-depth", 10.0, NULL);
	g_assert_true (lrg_destruction_world_add (world, LRG_DESTRUCTIBLE (d), NULL));
	/* a cut does not dig: nothing is hit */
	g_assert_cmpuint (lrg_destruction_world_apply_damage (world, cut, NULL), ==, 0);
	g_assert_cmpuint (lrg_destructible_terrain_get_crater_count (d), ==, 0);
	g_assert_cmpuint (lrg_destruction_world_apply_damage (world, blast, NULL), ==, 1);
	g_assert_cmpuint (lrg_destructible_terrain_get_crater_count (d), ==, 1);

	effective = lrg_destruction_material_effective_damage (dirt, LRG_DAMAGE_TYPE_BLAST,
	                                                       lrg_damage_event_energy_at (blast, at));
	radius = 5.0 * 0.6;
	depth = 2.0 * (effective / lrg_destruction_material_get_toughness (dirt)) / (G_PI * radius * radius);
	wexp = exp (-(1.0 / 0.35) * (1.0 / 0.35));
	g_assert_true (lrg_terrain_height_at (t, 8.0, 8.0, &h));
	g_assert_cmpfloat_with_epsilon (h, -depth + 0.25 * depth * wexp, 1e-4);
	g_test_message ("2e5 J into dirt: a %.2f m deep, %.1f m crater", depth, radius);
	lrg_destruction_world_remove (world, LRG_DESTRUCTIBLE (d));
}

/* Heightfield bodies follow the craters: a ray straight down at the
 * centre hits the new floor. The state round-trips. */
static void
test_terrain_bodies_and_state (void)
{
	g_autoptr(LrgTerrain)             t = flat_terrain ();
	g_autoptr(LrgDestructibleTerrain) d = lrg_destructible_terrain_new ("ground", t, NULL);
	g_autoptr(LrgDestructionWorld)    world = lrg_destruction_world_new ();
	g_autoptr(LrgDynamicsWorld)       dyn = lrg_dynamics_world_new ();
	g_autoptr(LrgStateBuffer)         buf = lrg_state_buffer_new ();
	g_autoptr(LrgStateBuffer)         in = NULL;
	g_autoptr(GError)                 error = NULL;
	const gfloat                      from[3] = { 8.0f, 10.0f, 8.0f };
	const gfloat                      down[3] = { 0.0f, -20.0f, 0.0f };
	LrgRayHit                         hit;
	gfloat                            saved;
	gfloat                            h;
	guint                             body;

	lrg_destruction_world_set_dynamics (world, dyn);
	g_assert_true (lrg_destruction_world_add (world, LRG_DESTRUCTIBLE (d), NULL));
	g_assert_true (lrg_destructible_terrain_get_chunk_body (d, 0, 0, &body));
	g_assert_false (lrg_destructible_terrain_get_chunk_body (d, 7, 7, NULL));
	g_assert_cmpuint (lrg_dynamics_world_get_body_count (dyn), ==, 4);
	g_assert_true (lrg_dynamics_world_raycast (dyn, from, down, 1.0f, LRG_PHYSICS_LAYERS_ALL, G_MAXUINT, &hit));
	g_assert_cmpfloat_with_epsilon (hit.point[1], 0.0f, 1e-3f);

	lrg_destructible_terrain_crater (d, 8.0, 8.0, 3.0, 1.5);
	g_assert_true (lrg_terrain_height_at (t, 8.0, 8.0, &h));
	g_assert_true (lrg_dynamics_world_raycast (dyn, from, down, 1.0f, LRG_PHYSICS_LAYERS_ALL, G_MAXUINT, &hit));
	g_assert_cmpfloat_with_epsilon (hit.point[1], h, 1e-3f);

	/* state: saved with the crater, restored, loaded: the crater again */
	saved = h;
	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (d), buf);
	lrg_destructible_restore (LRG_DESTRUCTIBLE (d));
	g_assert_true (lrg_terrain_height_at (t, 8.0, 8.0, &h));
	g_assert_cmpfloat (h, ==, 0.0f);
	in = lrg_state_buffer_new_from_data (lrg_state_buffer_get_data (buf, NULL), lrg_state_buffer_get_size (buf));
	g_assert_true (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (d), in, &error));
	g_assert_no_error (error);
	g_assert_true (lrg_terrain_height_at (t, 8.0, 8.0, &h));
	g_assert_cmpfloat (h, ==, saved);
	g_assert_cmpuint (lrg_destructible_terrain_get_crater_count (d), ==, 1);
	g_assert_true (lrg_dynamics_world_raycast (dyn, from, down, 1.0f, LRG_PHYSICS_LAYERS_ALL, G_MAXUINT, &hit));
	g_assert_cmpfloat_with_epsilon (hit.point[1], saved, 1e-3f);
	/* truncated: refused */
	{
		g_autoptr(LrgStateBuffer) cut = lrg_state_buffer_new_from_data (lrg_state_buffer_get_data (buf, NULL),
		                                                                lrg_state_buffer_get_size (buf) - 9);
		g_autoptr(GError)         e = NULL;

		g_assert_false (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (d), cut, &e));
		g_assert_error (e, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_CORRUPT);
	}

	/* the game drops a chunk: its body goes at the next step */
	lrg_terrain_remove_chunk (t, 1, 1);
	lrg_destruction_world_step (world, STEP);
	g_assert_false (lrg_destructible_terrain_get_chunk_body (d, 1, 1, NULL));
	g_assert_cmpuint (lrg_dynamics_world_get_body_count (dyn), ==, 3);
	lrg_destructible_terrain_sync_bodies (d);
	g_object_set (d, "collision", FALSE, NULL);
	g_assert_cmpuint (lrg_dynamics_world_get_body_count (dyn), ==, 0);
	lrg_destruction_world_remove (world, LRG_DESTRUCTIBLE (d));
}

/* The terrain's new accessors. */
static void
test_terrain_accessors (void)
{
	g_autoptr(LrgTerrain) t = flat_terrain ();
	g_autofree gint      *coords = NULL;
	guint                 n = 0;

	coords = lrg_terrain_get_chunk_coords (t, &n);
	g_assert_cmpuint (n, ==, 4);
	/* sorted by (cz, cx) */
	g_assert_cmpint (coords[0], ==, 0);
	g_assert_cmpint (coords[1], ==, 0);
	g_assert_cmpint (coords[2], ==, 1);
	g_assert_cmpint (coords[3], ==, 0);
	g_assert_cmpint (coords[6], ==, 1);
	g_assert_cmpint (coords[7], ==, 1);
	g_assert_null (lrg_terrain_get_chunk_heights (t, 5, 5, &n));
	g_assert_cmpuint (n, ==, 0);
	g_assert_null (lrg_terrain_get_chunk_materials (t, 5, 5, NULL));
	g_assert_nonnull (lrg_terrain_get_chunk_variants (t, 0, 0, &n));
	g_assert_cmpuint (n, ==, RES * RES);
	lrg_terrain_clear (t);
	g_assert_null (lrg_terrain_get_chunk_coords (t, &n));
	g_assert_cmpuint (n, ==, 0);
}

/* ==========================================================================
 * Deformation
 * ========================================================================== */

/* The subdivided box: shared vertices, closed, the box's volume. */
static void
test_box_mesh (void)
{
	g_autoptr(LrgDeformableMesh) m = lrg_deformable_mesh_new ("box", NULL);
	g_autoptr(GError)            error = NULL;
	const gfloat                 half[3] = { 1.0f, 0.5f, 2.0f };
	const gfloat                 bad[3] = { 1.0f, 0.0f, 1.0f };
	const gfloat                *n;
	guint                        nf;
	guint                        ni;
	guint                        v;

	g_assert_true (lrg_deformable_mesh_set_box (m, half, 4, &error));
	g_assert_no_error (error);
	lrg_deformable_mesh_get_positions (m, &nf);
	/* 6 n² + 2 welded lattice points on the surface: 98 for n = 4 */
	g_assert_cmpuint (nf / 3, ==, 98);
	g_assert_nonnull (lrg_deformable_mesh_get_indices (m, &ni));
	g_assert_cmpuint (ni, ==, 6 * 16 * 6);
	g_assert_cmpfloat_with_epsilon (lrg_deformable_mesh_get_volume (m), 8.0 * 1.0 * 0.5 * 2.0, 1e-4);
	n = lrg_deformable_mesh_get_normals (m, &nf);
	for (v = 0; v < nf / 3; v++)
		g_assert_cmpfloat_with_epsilon (sqrt (n[3 * v] * n[3 * v] + n[3 * v + 1] * n[3 * v + 1] + n[3 * v + 2] * n[3 * v + 2]),
		                                1.0, 1e-5);
	g_assert_false (lrg_deformable_mesh_set_box (m, bad, 4, &error));
	g_assert_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_INVALID_ARGUMENT);
	g_clear_error (&error);
	g_assert_false (lrg_deformable_mesh_set_mesh (m, 2, half, 0, NULL, &error));
	g_assert_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_INVALID_ARGUMENT);
}

/* A dent: vertices in the radius move, by at most the material's
 * maximum deformation; the centre moves the full depth when allowed. */
static void
test_dent (void)
{
	g_autoptr(LrgDestructionMaterial) metal = lrg_destruction_material_new_preset ("metal", NULL);
	g_autoptr(LrgDeformableMesh)      m = lrg_deformable_mesh_new ("box", metal);
	const gfloat                      half[3] = { 1.0f, 1.0f, 1.0f };
	const gdouble                     at[3] = { 0.0, 1.0, 0.0 };
	const gdouble                     down[3] = { 0.0, -1.0, 0.0 };
	gdouble                           max_def = lrg_destruction_material_get_max_deformation (metal);
	guint                             moved;

	lrg_deformable_mesh_set_box (m, half, 8, NULL);
	moved = lrg_deformable_mesh_dent (m, at, down, 0.6, 0.1);
	g_assert_cmpuint (moved, >, 0);
	g_assert_cmpfloat_with_epsilon (lrg_deformable_mesh_get_max_displacement (m), 0.1, 1e-6);
	/* far more than allowed: capped */
	lrg_deformable_mesh_dent (m, at, down, 0.6, 10.0);
	g_assert_cmpfloat_with_epsilon (lrg_deformable_mesh_get_max_displacement (m), max_def, 1e-5);
	g_assert_cmpfloat (lrg_deformable_mesh_get_volume (m), <, 8.0);
	/* nothing in reach, or nothing to do */
	{
		const gdouble far[3] = { 50.0, 0.0, 0.0 };

		g_assert_cmpuint (lrg_deformable_mesh_dent (m, far, down, 0.6, 0.1), ==, 0);
		g_assert_cmpuint (lrg_deformable_mesh_dent (m, at, down, 0.0, 0.1), ==, 0);
	}
	/* a blast pushes away from its centre */
	{
		const gdouble inside[3] = { 0.0, 0.0, 0.0 };

		g_assert_cmpuint (lrg_deformable_mesh_dent (m, inside, NULL, 3.0, 0.05), >, 0);
	}
	lrg_destructible_restore (LRG_DESTRUCTIBLE (m));
	g_assert_cmpfloat (lrg_deformable_mesh_get_max_displacement (m), ==, 0.0);
}

/* The depth of a hit: E_eff / (yield x pi r²), with a shell's yield
 * x 3 (t / r)²; a hard enough hit reaches the maximum. */
static void
test_dent_from_energy (void)
{
	g_autoptr(LrgDestructionMaterial) metal = lrg_destruction_material_new_preset ("metal", NULL);
	g_autoptr(LrgDeformableMesh)      car = lrg_deformable_mesh_new ("car", metal);
	g_autoptr(LrgDestructionWorld)    world = lrg_destruction_world_new ();
	const gfloat                      half[3] = { 2.0f, 0.7f, 1.0f };
	const gdouble                     at[3] = { 0.0, 0.0, 1.02 };
	const gdouble                     dir[3] = { 0.0, 0.0, -1.0 };
	g_autoptr(LrgDamageEvent)         hit = lrg_damage_event_new_impact (at, dir, 1200.0, 5.0, 0.3);
	const gdouble                     p[3] = { 0.0, 0.0, 1.0 };
	gdouble                           effective;
	gdouble                           yield;
	gdouble                           expected;

	lrg_deformable_mesh_set_box (car, half, 8, NULL);
	g_object_set (car, "thickness", 0.002, "dent-radius", 0.3, NULL);
	g_assert_true (lrg_destruction_world_add (world, LRG_DESTRUCTIBLE (car), NULL));
	g_assert_cmpuint (lrg_destruction_world_apply_damage (world, hit, NULL), ==, 1);
	effective = lrg_destruction_material_effective_damage (metal, hit->type,
	                                                       lrg_damage_event_energy_at (hit, p));
	yield = lrg_destruction_material_get_yield_strength (metal) * 3.0 * (0.002 / 0.3) * (0.002 / 0.3);
	expected = MIN (lrg_destruction_material_get_max_deformation (metal), effective / (yield * G_PI * 0.3 * 0.3));
	g_test_message ("%.0f J on a 2 mm panel: a %.3f m dent", effective, expected);
	g_assert_cmpfloat (expected, >, 0.001);
	/* below the maximum: the formula itself is checked */
	g_assert_cmpfloat (expected, <, lrg_destruction_material_get_max_deformation (metal));
	g_assert_cmpfloat_with_epsilon (lrg_deformable_mesh_get_max_displacement (car), expected, 1e-4);
	g_assert_cmpfloat (lrg_deformable_mesh_get_damage (car), ==, effective);
	g_assert_cmpint (lrg_destructible_get_state (LRG_DESTRUCTIBLE (car)), ==, LRG_DESTRUCTIBLE_STATE_DAMAGED);
	lrg_destruction_world_remove (world, LRG_DESTRUCTIBLE (car));
}

/* Following a body: the mesh's frame is the body's, and a dent gives
 * the body a new hull. Tearing: past the tear energy the mesh goes and
 * its fracture's chunks fly. */
static void
test_body_and_tear (void)
{
	g_autoptr(LrgDestructionMaterial) metal = lrg_destruction_material_new_preset ("metal", NULL);
	g_autoptr(LrgDeformableMesh)      crate = lrg_deformable_mesh_new ("crate", metal);
	g_autoptr(LrgDestructionWorld)    world = lrg_destruction_world_new ();
	g_autoptr(LrgDynamicsWorld)       dyn = lrg_dynamics_world_new ();
	g_autoptr(LrgPhysicsShape)        box = lrg_physics_shape_new_box (0.5f, 0.5f, 0.5f);
	g_autoptr(LrgFracture)            f = lrg_fracture_new ();
	const gfloat                      half[3] = { 0.5f, 0.5f, 0.5f };
	const gfloat                      at[3] = { 3.0f, 2.0f, 0.0f };
	gfloat                            m[16];
	LrgPhysicsShape                  *before;
	guint                             body;
	guint                             n_before;

	lrg_destruction_world_set_dynamics (world, dyn);
	lrg_deformable_mesh_set_box (crate, half, 4, NULL);
	g_assert_true (lrg_dynamics_world_add_body (dyn, box, LRG_DYNAMICS_BODY_DYNAMIC, 50.0f, at, NULL, &body, NULL));
	lrg_deformable_mesh_set_body (crate, body);
	g_assert_cmpuint (lrg_deformable_mesh_get_body (crate), ==, body);
	g_assert_true (lrg_destruction_world_add (world, LRG_DESTRUCTIBLE (crate), NULL));
	lrg_deformable_mesh_get_transform (crate, m);
	g_assert_cmpfloat_with_epsilon (m[12], 3.0f, 1e-5f);
	g_assert_cmpfloat_with_epsilon (m[13], 2.0f, 1e-5f);
	before = lrg_dynamics_world_get_shape (dyn, body);
	{
		const gdouble p[3] = { 3.0, 2.5, 0.0 };
		const gdouble d[3] = { 0.0, -1.0, 0.0 };

		g_assert_cmpuint (lrg_deformable_mesh_dent (crate, p, d, 0.4, 0.1), >, 0);
	}
	g_assert_true (lrg_dynamics_world_get_shape (dyn, body) != before);

	/* tearing */
	lrg_fracture_set_box (f, half, NULL);
	g_object_set (f, "chunk-count", 5, NULL);
	g_assert_true (lrg_fracture_build (f, NULL));
	lrg_deformable_mesh_set_tear_fracture (crate, f);
	g_object_set (crate, "tear-energy", 1.0, NULL);
	n_before = lrg_dynamics_world_get_body_count (dyn);
	{
		const gdouble             p[3] = { 3.0, 2.0, 0.0 };
		g_autoptr(LrgDamageEvent) blast = lrg_damage_event_new_explosion (p, 1.0, 1.0e6);

		lrg_destruction_world_apply_damage (world, blast, NULL);
	}
	g_assert_cmpint (lrg_destructible_get_state (LRG_DESTRUCTIBLE (crate)), ==, LRG_DESTRUCTIBLE_STATE_DESTROYED);
	g_assert_cmpuint (lrg_dynamics_world_get_body_count (dyn), ==, n_before + 5);
	g_assert_cmpuint (lrg_debris_manager_get_piece_count (lrg_destruction_world_get_debris_manager (world)), ==, 5);
	lrg_destructible_restore (LRG_DESTRUCTIBLE (crate));
	g_assert_cmpint (lrg_destructible_get_state (LRG_DESTRUCTIBLE (crate)), ==, LRG_DESTRUCTIBLE_STATE_INTACT);
	g_assert_cmpuint (lrg_debris_manager_get_piece_count (lrg_destruction_world_get_debris_manager (world)), ==, 0);
	lrg_deformable_mesh_set_body (crate, G_MAXUINT);
	lrg_destruction_world_remove (world, LRG_DESTRUCTIBLE (crate));
}

/* A static prop gets its own hull body; its state round-trips. */
static void
test_static_and_state (void)
{
	g_autoptr(LrgDeformableMesh)   sign = lrg_deformable_mesh_new ("sign", NULL);
	g_autoptr(LrgDestructionWorld) world = lrg_destruction_world_new ();
	g_autoptr(LrgDynamicsWorld)    dyn = lrg_dynamics_world_new ();
	g_autoptr(LrgStateBuffer)      buf = lrg_state_buffer_new ();
	g_autoptr(LrgStateBuffer)      in = NULL;
	const gfloat                   half[3] = { 1.0f, 1.0f, 0.05f };
	const gdouble                  p[3] = { 5.0, 1.0, 0.05 };
	const gdouble                  d[3] = { 0.0, 0.0, -1.0 };
	const guint8                   red[4] = { 200, 30, 30, 255 };
	gfloat                         m[16];
	gdouble                        disp;

	lrg_math3d_identity (m);
	m[12] = 5.0f;
	m[13] = 1.0f;
	lrg_destruction_world_set_dynamics (world, dyn);
	lrg_deformable_mesh_set_box (sign, half, 6, NULL);
	lrg_deformable_mesh_set_transform (sign, m);
	g_assert_true (lrg_destruction_world_add (world, LRG_DESTRUCTIBLE (sign), NULL));
	g_assert_cmpuint (lrg_deformable_mesh_get_body (sign), !=, G_MAXUINT);
	g_assert_cmpuint (lrg_dynamics_world_get_body_count (dyn), ==, 1);
	lrg_deformable_mesh_dent (sign, p, d, 0.5, 0.08);
	disp = lrg_deformable_mesh_get_max_displacement (sign);
	g_assert_cmpfloat (disp, >, 0.0);
	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (sign), buf);
	lrg_destructible_restore (LRG_DESTRUCTIBLE (sign));
	g_assert_cmpfloat (lrg_deformable_mesh_get_max_displacement (sign), ==, 0.0);
	in = lrg_state_buffer_new_from_data (lrg_state_buffer_get_data (buf, NULL), lrg_state_buffer_get_size (buf));
	g_assert_true (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (sign), in, NULL));
	g_assert_cmpfloat (lrg_deformable_mesh_get_max_displacement (sign), ==, disp);
	{
		g_autoptr(LrgStateBuffer) cut = lrg_state_buffer_new_from_data (lrg_state_buffer_get_data (buf, NULL), 10);
		g_autoptr(GError)         e = NULL;

		g_assert_false (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (sign), cut, &e));
		g_assert_error (e, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_CORRUPT);
	}
	/* headless drawing is harmless */
	lrg_deformable_mesh_set_color (sign, red);
	lrg_deformable_mesh_set_shader (sign, NULL);
	g_assert_null (lrg_deformable_mesh_get_gpu_mesh (sign));
	lrg_deformable_mesh_draw (sign);
	lrg_deformable_mesh_release_gpu (sign);
	lrg_destruction_world_remove (world, LRG_DESTRUCTIBLE (sign));
	g_assert_cmpuint (lrg_dynamics_world_get_body_count (dyn), ==, 0);
}

/* deformable3d: a cube entity with a rigid body dents through the
 * world's destruction world. */
static void
test_component (void)
{
	g_autoptr(LrgWorld3D)     world = lrg_world3d_new ();
	g_autoptr(LrgEntity3D)    car = lrg_entity3d_new_with_name ("car");
	g_autoptr(LrgEntity3D)    bare = lrg_entity3d_new_with_name ("bare");
	g_autoptr(LrgRenderList)  list = lrg_render_list_new ();
	LrgMeshRendererComponent *cube = lrg_mesh_renderer_component_new_primitive (LRG_PRIMITIVE_CUBE);
	LrgDeformableComponent   *d = lrg_deformable_component_new ();
	LrgDeformableComponent   *d2 = lrg_deformable_component_new ();
	g_autoptr(GError)         error = NULL;
	guint                     i;

	lrg_world3d_ensure_physics (world);
	lrg_mesh_renderer_component_set_size (cube, 4.0f, 1.4f, 2.0f);
	lrg_entity3d_set_position_xyz (car, 0.0f, 1.0f, 0.0f);
	g_object_set (d, "subdivisions", 6u, NULL);
	lrg_entity3d_add_component (car, LRG_COMPONENT (cube));
	lrg_entity3d_add_component (car, LRG_COMPONENT (d));
	g_object_unref (cube);
	g_object_unref (d);
	lrg_world3d_add_entity (world, car);
	g_assert_null (lrg_deformable_component_get_deformable (d));
	for (i = 0; i < 3; i++)
		lrg_world3d_step (world, (gfloat) STEP);
	g_assert_nonnull (lrg_deformable_component_get_deformable (d));
	g_assert_false (lrg_component_get_enabled (LRG_COMPONENT (cube)));
	g_assert_true (lrg_deformable_component_join (d, NULL));
	{
		const gdouble             p[3] = { 0.0, 1.0, 1.2 };
		const gdouble             dir[3] = { 0.0, 0.0, -1.0 };
		g_autoptr(LrgDamageEvent) ram = lrg_damage_event_new_impact (p, dir, 2.0e4, 15.0, 0.6);

		lrg_destruction_world_apply_damage (lrg_world3d_get_destruction (world), ram, NULL);
	}
	g_assert_cmpfloat (lrg_deformable_mesh_get_max_displacement (lrg_deformable_component_get_deformable (d)), >, 0.0);
	lrg_world3d_collect_render (world, NULL, list);

	/* without a cube: an error */
	lrg_entity3d_add_component (bare, LRG_COMPONENT (d2));
	g_object_unref (d2);
	lrg_world3d_add_entity (world, bare);
	g_assert_false (lrg_deformable_component_join (d2, &error));
	g_assert_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_INVALID_ARGUMENT);

	lrg_world3d_remove_entity (world, car);
	g_assert_null (lrg_deformable_component_get_deformable (d));
	g_assert_true (lrg_component_get_enabled (LRG_COMPONENT (cube)));
}

/* LrgDestructibleHeightfield: craters in a terrain asset placed by a
 * matrix (here moved and scaled), restore, events, rollback state. */
static void
test_heightfield (void)
{
	g_autoptr(LrgTerrainAsset)            asset = lrg_terrain_asset_new (16, 16.0f, 2, 2);
	g_autoptr(LrgDestructibleHeightfield) hf = lrg_destructible_heightfield_new ("hf", asset, NULL);
	g_autoptr(LrgDestructionWorld)        world = lrg_destruction_world_new ();
	g_autoptr(LrgStateBuffer)             saved = lrg_state_buffer_new ();
	g_autoptr(GError)                     error = NULL;
	gfloat                                m[16];
	gdouble                               lo[3];
	gdouble                               hi[3];
	guint                                 changed;
	guint64                               sum;
	gfloat                                h;

	g_assert_true (lrg_destructible_heightfield_get_asset (hf) == asset);
	g_assert_cmpstr (lrg_destructible_get_destructible_id (LRG_DESTRUCTIBLE (hf)), ==, "hf");
	g_assert_cmpstr (lrg_destruction_material_get_name (lrg_destructible_get_material (LRG_DESTRUCTIBLE (hf))), ==,
	                 "dirt");
	/* moved to x = 100 and scaled 2x in X/Z: the asset covers 100 .. 164 */
	lrg_math3d_identity (m);
	m[0] = 2.0f;
	m[10] = 2.0f;
	m[12] = 100.0f;
	lrg_destructible_heightfield_set_transform (hf, m);
	lrg_destructible_get_bounds (LRG_DESTRUCTIBLE (hf), lo, hi);
	g_assert_cmpfloat_with_epsilon (lo[0], 100.0, 1e-4);
	g_assert_cmpfloat_with_epsilon (hi[0], 164.0, 1e-4);

	/* outside, zero, NaN: nothing */
	g_assert_cmpuint (lrg_destructible_heightfield_crater (hf, 0.0, 0.0, 3.0, 1.0), ==, 0);
	g_assert_cmpuint (lrg_destructible_heightfield_crater (hf, 130.0, 30.0, 0.0, 1.0), ==, 0);
	g_assert_cmpuint (lrg_destructible_heightfield_crater (hf, NAN, 30.0, 3.0, 1.0), ==, 0);

	/* world (132, 32) is local (16, 16) = sample (16, 16) */
	changed = lrg_destructible_heightfield_crater (hf, 132.0, 32.0, 4.0, 1.5);
	g_assert_cmpuint (changed, >, 0);
	g_assert_cmpuint (lrg_destructible_heightfield_get_crater_count (hf), ==, 1);
	g_assert_cmpint (lrg_destructible_get_state (LRG_DESTRUCTIBLE (hf)), ==, LRG_DESTRUCTIBLE_STATE_DAMAGED);
	h = lrg_terrain_asset_get_height (asset, 16, 16);
	g_assert_cmpfloat_with_epsilon (h, (gfloat) lrg_destructible_terrain_crater_profile (0.0, 4.0, 1.5, 0.25), 1e-5);
	/* a sample 2 world metres away (1 local cell) follows the profile at 2 m */
	g_assert_cmpfloat_with_epsilon (lrg_terrain_asset_get_height (asset, 17, 16),
	                                (gfloat) lrg_destructible_terrain_crater_profile (2.0, 4.0, 1.5, 0.25), 1e-5);
	/* far away: untouched */
	g_assert_cmpfloat (lrg_terrain_asset_get_height (asset, 0, 0), ==, 0.0f);

	/* rollback: save, dig more, load: back to one crater */
	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (hf), saved);
	sum = lrg_sim_stateful_checksum (LRG_SIM_STATEFUL (hf));
	lrg_destructible_heightfield_crater (hf, 140.0, 40.0, 3.0, 1.0);
	g_assert_cmpuint (lrg_sim_stateful_checksum (LRG_SIM_STATEFUL (hf)), !=, sum);
	{
		g_autoptr(LrgStateBuffer) in = lrg_state_buffer_new_from_data (lrg_state_buffer_get_data (saved, NULL),
		                                                               lrg_state_buffer_get_size (saved));

		g_assert_true (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (hf), in, &error));
		g_assert_no_error (error);
	}
	g_assert_cmpuint (lrg_sim_stateful_checksum (LRG_SIM_STATEFUL (hf)), ==, sum);
	g_assert_cmpuint (lrg_destructible_heightfield_get_crater_count (hf), ==, 1);
	g_assert_cmpfloat (lrg_terrain_asset_get_height (asset, 20, 20), ==, 0.0f);
	/* a truncated state is refused and changes nothing */
	{
		gsize                     n = lrg_state_buffer_get_size (saved);
		g_autoptr(LrgStateBuffer) cut = lrg_state_buffer_new_from_data (lrg_state_buffer_get_data (saved, NULL), n - 3);

		g_assert_false (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (hf), cut, &error));
		g_assert_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_CORRUPT);
		g_clear_error (&error);
		g_assert_cmpuint (lrg_sim_stateful_checksum (LRG_SIM_STATEFUL (hf)), ==, sum);
	}

	/* restore: flat again */
	lrg_destructible_restore (LRG_DESTRUCTIBLE (hf));
	g_assert_cmpfloat (lrg_terrain_asset_get_height (asset, 16, 16), ==, 0.0f);
	g_assert_cmpuint (lrg_destructible_heightfield_get_crater_count (hf), ==, 0);

	/* an explosion through a world digs, a slice does not */
	g_assert_true (lrg_destruction_world_add (world, LRG_DESTRUCTIBLE (hf), NULL));
	{
		const gdouble             p[3] = { 132.0, 0.5, 32.0 };
		const gdouble             n[3] = { 1.0, 0.0, 0.0 };
		g_autoptr(LrgDamageEvent) cut = lrg_damage_event_new_slice (p, n, 2.0, 1.0e6);
		g_autoptr(LrgDamageEvent) blast = lrg_damage_event_new_explosion (p, 3.0, 5.0e6);

		lrg_destruction_world_apply_damage (world, cut, NULL);
		g_assert_cmpuint (lrg_destructible_heightfield_get_crater_count (hf), ==, 0);
		lrg_destruction_world_apply_damage (world, blast, NULL);
		g_assert_cmpuint (lrg_destructible_heightfield_get_crater_count (hf), ==, 1);
		g_assert_cmpfloat (lrg_terrain_asset_get_height (asset, 16, 16), <, 0.0f);
	}
}

/* destructible-terrain3d: beside a terrain3d component, explosions dig
 * the terrain the component draws. */
static void
test_terrain_component (void)
{
	g_autoptr(LrgWorld3D)            world = lrg_world3d_new ();
	g_autoptr(LrgEntity3D)           ground = lrg_entity3d_new_with_name ("ground");
	g_autoptr(LrgEntity3D)           bare = lrg_entity3d_new_with_name ("bare");
	g_autoptr(LrgTerrainAsset)       asset = lrg_terrain_asset_new (16, 16.0f, 2, 2);
	LrgTerrainComponent             *terrain = lrg_terrain_component_new_with_asset (asset);
	LrgDestructibleTerrainComponent *d = lrg_destructible_terrain_component_new ();
	LrgDestructibleTerrainComponent *d2 = lrg_destructible_terrain_component_new ();
	g_autoptr(GError)                error = NULL;
	gchar                           *material = NULL;
	gint                             scorch = 0;
	guint                            i;

	g_object_get (d, "material", &material, "scorch-material", &scorch, NULL);
	g_assert_cmpstr (material, ==, "dirt");
	g_assert_cmpint (scorch, ==, -1);
	g_free (material);
	g_object_set (d, "crater-scale", 1.0, "max-depth", 2.0, NULL);
	lrg_entity3d_set_position_xyz (ground, -16.0f, 0.0f, -16.0f);
	lrg_entity3d_add_component (ground, LRG_COMPONENT (terrain));
	lrg_entity3d_add_component (ground, LRG_COMPONENT (d));
	g_object_unref (terrain);
	g_object_unref (d);
	lrg_world3d_add_entity (world, ground);
	g_assert_null (lrg_destructible_terrain_component_get_heightfield (d));
	for (i = 0; i < 3; i++)
		lrg_world3d_step (world, (gfloat) STEP);
	g_assert_nonnull (lrg_destructible_terrain_component_get_heightfield (d));
	g_assert_true (lrg_destructible_terrain_component_join (d, NULL));
	{
		const gdouble             p[3] = { 0.0, 0.5, 0.0 };
		g_autoptr(LrgDamageEvent) blast = lrg_damage_event_new_explosion (p, 3.0, 5.0e6);
		gfloat                    h = 1.0f;

		lrg_destruction_world_apply_damage (lrg_world3d_get_destruction (world), blast, NULL);
		/* world (0, 0) is the asset's sample (16, 16): dug */
		g_assert_cmpfloat (lrg_terrain_asset_get_height (asset, 16, 16), <, 0.0f);
		g_assert_true (lrg_terrain_component_height_at (terrain, 0.0f, 0.0f, &h));
		g_assert_cmpfloat (h, <, 0.0f);
	}

	/* without a terrain3d: an error */
	lrg_entity3d_add_component (bare, LRG_COMPONENT (d2));
	g_object_unref (d2);
	lrg_world3d_add_entity (world, bare);
	g_assert_false (lrg_destructible_terrain_component_join (d2, &error));
	g_assert_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_INVALID_ARGUMENT);

	lrg_world3d_remove_entity (world, ground);
	g_assert_null (lrg_destructible_terrain_component_get_heightfield (d));
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/destruction/terrain/profile", test_profile);
	g_test_add_func ("/destruction/terrain/crater", test_crater);
	g_test_add_func ("/destruction/terrain/blast-crater", test_blast_crater);
	g_test_add_func ("/destruction/terrain/bodies-and-state", test_terrain_bodies_and_state);
	g_test_add_func ("/destruction/terrain/accessors", test_terrain_accessors);
	g_test_add_func ("/destruction/deform/box-mesh", test_box_mesh);
	g_test_add_func ("/destruction/deform/dent", test_dent);
	g_test_add_func ("/destruction/deform/dent-from-energy", test_dent_from_energy);
	g_test_add_func ("/destruction/deform/body-and-tear", test_body_and_tear);
	g_test_add_func ("/destruction/deform/static-and-state", test_static_and_state);
	g_test_add_func ("/destruction/deform/component", test_component);
	g_test_add_func ("/destruction/terrain/heightfield", test_heightfield);
	g_test_add_func ("/destruction/terrain/component", test_terrain_component);
	return g_test_run ();
}
