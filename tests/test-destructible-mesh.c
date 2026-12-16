/* test-destructible-mesh.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgDestructibleMesh: preparing the stress graph (anchors, inter-part
 * bonds), damage wearing chunks away, unsupported parts falling as
 * clusters with bodies, restore, state round trips, collision-mesh holes,
 * the nav rebaker's solids, the destructible-mesh3d component and the
 * chunk contact helper.
 */

#include <glib.h>
#include <glib/gstdio.h>
#include <math.h>
#include <string.h>
#include <libregnum.h>

#define STEP (1.0 / 60.0)

/* wall:
 * A 4 x 3 x 0.3 m wall fractured into a jittered grid, corner at the
 * origin (bottom at y = 0). */
static LrgFracture *
wall (guint chunks,
      guint seed)
{
	LrgFracture *f = lrg_fracture_new ();
	const gfloat half[3] = { 2.0f, 1.5f, 0.15f };

	g_assert_true (lrg_fracture_set_box (f, half, NULL));
	g_object_set (f, "chunk-count", chunks, "seed", seed, "seed-mode", LRG_FRACTURE_SEED_GRID, "grid-jitter", 0.3f,
	              NULL);
	g_assert_true (lrg_fracture_build (f, NULL));
	return f;
}

/* place:
 * A translation matrix. */
static void
place (gfloat  x,
       gfloat  y,
       gfloat  z,
       gfloat *m)
{
	lrg_math3d_identity (m);
	m[12] = x;
	m[13] = y;
	m[14] = z;
}

/* wall_mesh:
 * A brick wall standing on y = 0 (centred on x and z). */
static LrgDestructibleMesh *
wall_mesh (const gchar *id,
           gdouble      strength)
{
	g_autoptr(LrgFracture)            f = wall (24, 3);
	g_autoptr(LrgDestructionMaterial) brick = lrg_destruction_material_new_preset ("brick", NULL);
	LrgDestructibleMesh              *mesh = lrg_destructible_mesh_new (id);
	gfloat                            m[16];

	place (0.0f, 1.5f, 0.0f, m);
	g_assert_cmpuint (lrg_destructible_mesh_add_part (mesh, f, brick, m, NULL), ==, 0);
	g_object_set (mesh, "strength-scale", strength, NULL);
	return mesh;
}

/* Preparing: one node per chunk, the fracture's bonds, the bottom row
 * anchored; errors for bad parts. */
static void
test_prepare (void)
{
	g_autoptr(LrgDestructibleMesh)    mesh = wall_mesh ("wall", 1.0);
	g_autoptr(LrgDestructibleMesh)    empty = lrg_destructible_mesh_new ("empty");
	g_autoptr(LrgFracture)            unbuilt = lrg_fracture_new ();
	g_autoptr(LrgDestructionMaterial) brick = lrg_destruction_material_new_preset ("brick", NULL);
	g_autoptr(GError)                 error = NULL;
	LrgFracture                      *f;
	LrgStressSolver                  *s;
	gfloat                            skew[16];
	guint                             anchored = 0;
	guint                             i;

	g_assert_false (lrg_destructible_mesh_is_prepared (mesh));
	g_assert_null (lrg_destructible_mesh_get_stress_solver (mesh));
	g_assert_true (lrg_destructible_mesh_prepare (mesh, NULL));
	g_assert_true (lrg_destructible_mesh_prepare (mesh, NULL));
	g_assert_true (lrg_destructible_mesh_is_prepared (mesh));
	f = lrg_destructible_mesh_get_part_fracture (mesh, 0);
	g_assert_nonnull (f);
	g_assert_null (lrg_destructible_mesh_get_part_fracture (mesh, 1));
	g_assert_true (lrg_destructible_mesh_get_part_material (mesh, 0) != NULL);
	g_assert_null (lrg_destructible_mesh_get_part_material (mesh, 3));
	g_assert_cmpuint (lrg_destructible_mesh_get_part_count (mesh), ==, 1);
	s = lrg_destructible_mesh_get_stress_solver (mesh);
	g_assert_cmpuint (lrg_destructible_mesh_get_chunk_count (mesh), ==, lrg_fracture_get_chunk_count (f));
	g_assert_cmpuint (lrg_stress_solver_get_node_count (s), ==, lrg_fracture_get_chunk_count (f));
	g_assert_cmpuint (lrg_stress_solver_get_bond_count (s), ==, lrg_fracture_get_bond_count (f));
	for (i = 0; i < lrg_destructible_mesh_get_chunk_count (mesh); i++)
	{
		gfloat lo[3];
		gfloat hi[3];
		guint  part = 9;
		const LrgFractureChunk *c = lrg_destructible_mesh_get_chunk (mesh, i, &part);

		g_assert_cmpuint (part, ==, 0);
		lrg_fracture_chunk_get_bounds (c, lo, hi);
		/* chunks touching the bottom (source y = -1.5) hold */
		g_assert_cmpint (lrg_stress_solver_is_node_anchored (s, i), ==, lo[1] < -1.49f);
		anchored += lrg_stress_solver_is_node_anchored (s, i) ? 1 : 0;
		g_assert_cmpint (lrg_destructible_mesh_get_chunk_state (mesh, i), ==, LRG_DESTRUCTION_CHUNK_ATTACHED);
	}
	g_assert_cmpuint (anchored, >, 0);
	g_assert_null (lrg_destructible_mesh_get_chunk (mesh, 999, NULL));
	g_assert_cmpint (lrg_destructible_mesh_get_chunk_state (mesh, 999), ==, LRG_DESTRUCTION_CHUNK_GONE);

	/* a prepared destructible takes more parts (0.16.4): they grow the
	 * graph; the growth itself is tested in test-destructible-structure */
	{
		guint before = lrg_destructible_mesh_get_chunk_count (mesh);
		gfloat away[16];

		place (20.0f, 1.5f, 0.0f, away);
		g_assert_cmpuint (lrg_destructible_mesh_add_part (mesh, f, brick, away, &error), ==, 1);
		g_assert_no_error (error);
		g_assert_cmpuint (lrg_destructible_mesh_get_chunk_count (mesh), ==, before + lrg_fracture_get_chunk_count (f));
		g_assert_cmpuint (lrg_stress_solver_get_node_count (s), ==, lrg_destructible_mesh_get_chunk_count (mesh));
	}
	/* nor unbuilt fractures or skewed matrices */
	g_assert_cmpuint (lrg_destructible_mesh_add_part (empty, unbuilt, brick, NULL, &error), ==, LRG_STRESS_SOLVER_NONE);
	g_clear_error (&error);
	lrg_math3d_identity (skew);
	skew[0] = 2.0f;
	g_assert_cmpuint (lrg_destructible_mesh_add_part (empty, f, brick, skew, &error), ==, LRG_STRESS_SOLVER_NONE);
	g_clear_error (&error);
	/* nothing to prepare */
	g_assert_false (lrg_destructible_mesh_prepare (empty, &error));
	g_assert_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_INVALID_ARGUMENT);
}

/* Anchor boxes and the ground anchor. */
static void
test_anchors (void)
{
	g_autoptr(LrgDestructibleMesh) none = wall_mesh ("free", 1.0);
	g_autoptr(LrgDestructibleMesh) side = wall_mesh ("side", 1.0);
	const gdouble                  lo[3] = { 1.9, 0.0, -1.0 };
	const gdouble                  hi[3] = { 3.0, 3.0, 1.0 };
	LrgStressSolver               *s;
	guint                          i;
	guint                          n = 0;

	lrg_destructible_mesh_clear_anchors (none);
	g_assert_true (lrg_destructible_mesh_prepare (none, NULL));
	s = lrg_destructible_mesh_get_stress_solver (none);
	for (i = 0; i < lrg_stress_solver_get_node_count (s); i++)
		g_assert_false (lrg_stress_solver_is_node_anchored (s, i));

	/* built into a cliff on its right; the ground is far below */
	lrg_destructible_mesh_set_ground_anchor (side, TRUE, -10.0);
	lrg_destructible_mesh_add_anchor_box (side, lo, hi);
	g_assert_true (lrg_destructible_mesh_prepare (side, NULL));
	s = lrg_destructible_mesh_get_stress_solver (side);
	for (i = 0; i < lrg_stress_solver_get_node_count (s); i++)
	{
		gdouble p[3];

		lrg_stress_solver_get_node_position (s, i, p);
		if (lrg_stress_solver_is_node_anchored (s, i))
		{
			g_assert_cmpfloat (p[0], >, 0.5);
			n++;
		}
	}
	g_assert_cmpuint (n, >, 0);
}

/* A world with physics and a ground plane. */
typedef struct
{
	LrgDynamicsWorld    *dyn;
	LrgDestructionWorld *world;
} Scene;

static void
scene_init (Scene *sc)
{
	const gfloat up[3] = { 0.0f, 1.0f, 0.0f };
	const gfloat g[3] = { 0.0f, -9.81f, 0.0f };
	guint        ground;

	sc->dyn = lrg_dynamics_world_new ();
	lrg_dynamics_world_set_gravity (sc->dyn, g, NULL);
	g_assert_true (lrg_dynamics_world_add_plane (sc->dyn, up, 0.0f, &ground, NULL));
	sc->world = lrg_destruction_world_new ();
	lrg_destruction_world_set_dynamics (sc->world, sc->dyn);
}

static void
scene_clear (Scene *sc)
{
	g_clear_object (&sc->world);
	g_clear_object (&sc->dyn);
}

static void
scene_step (Scene *sc,
            guint  n)
{
	guint i;

	for (i = 0; i < n; i++)
	{
		lrg_dynamics_world_step (sc->dyn, (gfloat) STEP, NULL, NULL);
		lrg_destruction_world_step (sc->world, STEP);
	}
}

/* A blast at the wall's foot: chunks go, the wall is broken, what lost
 * its support falls as bodies (that do fall), the debris manager knows
 * the pieces, and restore makes it whole. */
static void
test_blast_and_fall (void)
{
	Scene                          sc;
	g_autoptr(LrgDestructibleMesh) mesh = wall_mesh ("wall", 0.05);
	g_autoptr(LrgDamageEvent)      ev = NULL;
	gdouble                        health;
	gdouble                        max_health;
	guint                          i;
	guint                          falling;
	guint                          with_body = 0;
	gboolean                       moved = FALSE;

	scene_init (&sc);
	g_assert_true (lrg_destruction_world_add (sc.world, LRG_DESTRUCTIBLE (mesh), NULL));
	g_assert_true (lrg_destructible_mesh_is_prepared (mesh));
	health = lrg_destructible_mesh_get_chunk_health (mesh, 0, &max_health);
	g_assert_cmpfloat (health, ==, max_health);
	g_assert_cmpfloat (lrg_destructible_mesh_get_chunk_health (mesh, 999, NULL), ==, 0.0);
	/* attached chunks are static bodies */
	g_assert_true (lrg_destructible_mesh_get_chunk_body (mesh, 0, NULL));
	scene_step (&sc, 30);
	g_assert_cmpuint (lrg_destructible_mesh_count_chunks (mesh, LRG_DESTRUCTION_CHUNK_ATTACHED), ==,
	                  lrg_destructible_mesh_get_chunk_count (mesh));
	g_assert_cmpint (lrg_destructible_get_state (LRG_DESTRUCTIBLE (mesh)), ==, LRG_DESTRUCTIBLE_STATE_INTACT);

	/* three small blasts along the foot of the wall: what stood on it
	 * has to come down */
	for (i = 0; i < 3; i++)
	{
		gdouble p[3] = { -1.5 + 1.5 * i, 0.3, 0.3 };

		g_clear_pointer (&ev, lrg_damage_event_free);
		ev = lrg_damage_event_new_explosion (p, 0.9, 5.0e6);
		g_assert_true (lrg_destruction_world_apply_damage (sc.world, ev, NULL));
	}
	g_assert_cmpuint (lrg_destructible_mesh_count_chunks (mesh, LRG_DESTRUCTION_CHUNK_GONE), >, 0);
	g_assert_cmpint (lrg_destructible_get_state (LRG_DESTRUCTIBLE (mesh)), ==, LRG_DESTRUCTIBLE_STATE_BROKEN);
	scene_step (&sc, 90);
	falling = lrg_destructible_mesh_count_chunks (mesh, LRG_DESTRUCTION_CHUNK_FALLING);
	g_test_message ("attached %u falling %u gone %u clusters %u",
	                lrg_destructible_mesh_count_chunks (mesh, LRG_DESTRUCTION_CHUNK_ATTACHED), falling,
	                lrg_destructible_mesh_count_chunks (mesh, LRG_DESTRUCTION_CHUNK_GONE),
	                lrg_destructible_mesh_get_cluster_count (mesh));
	g_assert_cmpuint (falling, >, 0);
	for (i = 0; i < lrg_destructible_mesh_get_chunk_count (mesh); i++)
	{
		guint  body;
		gfloat m[16];

		if (lrg_destructible_mesh_get_chunk_state (mesh, i) != LRG_DESTRUCTION_CHUNK_FALLING)
			continue;
		if (lrg_destructible_mesh_get_chunk_body (mesh, i, &body))
			with_body++;
		g_assert_true (lrg_destructible_mesh_get_chunk_matrix (mesh, i, m));
		/* falling chunks are lower than where they stood */
		{
			const LrgFractureChunk *c = lrg_destructible_mesh_get_chunk (mesh, i, NULL);
			gfloat                  com[3];

			lrg_fracture_chunk_get_center_of_mass (c, com);
			if (m[13] < com[1] + 1.5f - 0.2f)
				moved = TRUE;
		}
	}
	g_assert_cmpuint (with_body, >, 0);
	g_assert_true (moved);
	g_assert_cmpuint (lrg_debris_manager_get_piece_count (lrg_destruction_world_get_debris_manager (sc.world)), >, 0);

	/* gone chunks draw nothing */
	for (i = 0; i < lrg_destructible_mesh_get_chunk_count (mesh); i++)
	{
		gfloat m[16];

		if (lrg_destructible_mesh_get_chunk_state (mesh, i) == LRG_DESTRUCTION_CHUNK_GONE)
			g_assert_false (lrg_destructible_mesh_get_chunk_matrix (mesh, i, m));
	}
	{
		gfloat m[16];

		g_assert_false (lrg_destructible_mesh_get_chunk_matrix (mesh, 999, m));
	}

	lrg_destructible_restore (LRG_DESTRUCTIBLE (mesh));
	g_assert_cmpuint (lrg_destructible_mesh_count_chunks (mesh, LRG_DESTRUCTION_CHUNK_ATTACHED), ==,
	                  lrg_destructible_mesh_get_chunk_count (mesh));
	g_assert_cmpuint (lrg_destructible_mesh_get_cluster_count (mesh), ==, 0);
	g_assert_cmpint (lrg_destructible_get_state (LRG_DESTRUCTIBLE (mesh)), ==, LRG_DESTRUCTIBLE_STATE_INTACT);
	g_assert_cmpuint (lrg_debris_manager_get_piece_count (lrg_destruction_world_get_debris_manager (sc.world)), ==, 0);
	scene_step (&sc, 30);
	g_assert_cmpuint (lrg_destructible_mesh_count_chunks (mesh, LRG_DESTRUCTION_CHUNK_ATTACHED), ==,
	                  lrg_destructible_mesh_get_chunk_count (mesh));
	lrg_destruction_world_remove (sc.world, LRG_DESTRUCTIBLE (mesh));
	scene_clear (&sc);
}

/* A strong wall keeps standing after a small hit: only what was hit goes. */
static void
test_strong_wall_holds (void)
{
	Scene                          sc;
	g_autoptr(LrgDestructibleMesh) mesh = wall_mesh ("wall", 10.0);
	g_autoptr(LrgDamageEvent)      ev = NULL;
	const gdouble                  at[3] = { 0.0, 1.5, 0.3 };
	const gdouble                  dir[3] = { 0.0, 0.0, -1.0 };
	guint                          gone;

	scene_init (&sc);
	g_assert_true (lrg_destruction_world_add (sc.world, LRG_DESTRUCTIBLE (mesh), NULL));
	ev = lrg_damage_event_new_impact (at, dir, 3000.0, 10.0, 0.3);
	lrg_destruction_world_apply_damage (sc.world, ev, NULL);
	scene_step (&sc, 60);
	gone = lrg_destructible_mesh_count_chunks (mesh, LRG_DESTRUCTION_CHUNK_GONE);
	g_assert_cmpuint (lrg_destructible_mesh_count_chunks (mesh, LRG_DESTRUCTION_CHUNK_FALLING), ==, 0);
	g_assert_cmpuint (lrg_destructible_mesh_count_chunks (mesh, LRG_DESTRUCTION_CHUNK_ATTACHED), ==,
	                  lrg_destructible_mesh_get_chunk_count (mesh) - gone);
	lrg_destruction_world_remove (sc.world, LRG_DESTRUCTIBLE (mesh));
	scene_clear (&sc);
}

/* Two parts touching (a wall on a slab) are bonded where their faces
 * meet; the contact helper gives the shared area. */
static void
test_structure (void)
{
	g_autoptr(LrgFracture)            slab = lrg_fracture_new ();
	g_autoptr(LrgFracture)            w = wall (12, 5);
	g_autoptr(LrgDestructionMaterial) concrete = lrg_destruction_material_new_preset ("concrete", NULL);
	g_autoptr(LrgDestructibleMesh)    mesh = lrg_destructible_mesh_new ("house");
	const gfloat                      slab_half[3] = { 3.0f, 0.2f, 1.0f };
	gfloat                            ms[16];
	gfloat                            mw[16];
	LrgStressSolver                  *s;
	guint                             inter;
	gfloat                            area;
	gfloat                            c[3];
	gfloat                            n[3];
	guint                             i;
	guint                             wall_anchored = 0;

	g_assert_true (lrg_fracture_set_box (slab, slab_half, NULL));
	g_object_set (slab, "chunk-count", 6, NULL);
	g_assert_true (lrg_fracture_build (slab, NULL));
	place (0.0f, 0.2f, 0.0f, ms);          /* slab: y 0 .. 0.4 */
	place (0.0f, 0.4f + 1.5f, 0.0f, mw);   /* wall on top: y 0.4 .. 3.4 */
	g_assert_cmpuint (lrg_destructible_mesh_add_part (mesh, slab, concrete, ms, NULL), ==, 0);
	g_assert_cmpuint (lrg_destructible_mesh_add_part (mesh, w, concrete, mw, NULL), ==, 1);
	g_assert_true (lrg_destructible_mesh_prepare (mesh, NULL));
	s = lrg_destructible_mesh_get_stress_solver (mesh);
	inter = lrg_stress_solver_get_bond_count (s) - lrg_fracture_get_bond_count (slab) - lrg_fracture_get_bond_count (w);
	g_assert_cmpuint (inter, >, 0);
	/* only the slab is on the ground: the wall stands on the slab */
	for (i = 0; i < lrg_destructible_mesh_get_chunk_count (mesh); i++)
	{
		guint part;

		lrg_destructible_mesh_get_chunk (mesh, i, &part);
		if (part == 1 && lrg_stress_solver_is_node_anchored (s, i))
			wall_anchored++;
	}
	g_assert_cmpuint (wall_anchored, ==, 0);
	lrg_stress_solver_update_islands (s);
	g_assert_true (lrg_stress_solver_is_island_supported (s, lrg_stress_solver_get_island (s, lrg_destructible_mesh_get_chunk_count (mesh) - 1)));

	/* the contact helper: the wall's bottom on the slab's top */
	{
		gdouble total = 0.0;
		guint   a;
		guint   b;

		for (a = 0; a < lrg_fracture_get_chunk_count (slab); a++)
			for (b = 0; b < lrg_fracture_get_chunk_count (w); b++)
			{
				area = lrg_fracture_chunk_get_contact (lrg_fracture_get_chunk (slab, a), ms,
				                                       lrg_fracture_get_chunk (w, b), mw, 0.01f, c, n);
				total += area;
				if (area > 0.0f)
					g_assert_cmpfloat (n[1], >, 0.99f);
			}
		/* the wall's foot: 4 x 0.3 m */
		g_assert_cmpfloat (fabs (total - 1.2), <, 1e-3);
	}
	/* far apart: nothing */
	area = lrg_fracture_chunk_get_contact (lrg_fracture_get_chunk (slab, 0), NULL, lrg_fracture_get_chunk (w, 0), mw,
	                                       0.01f, NULL, NULL);
	g_assert_cmpfloat (area, ==, 0.0f);
}

/* The state round trip: a damaged, partly fallen wall saved, restored,
 * loaded is the same wall. */
static void
test_state (void)
{
	Scene                          sc;
	g_autoptr(LrgDestructibleMesh) mesh = wall_mesh ("wall", 0.05);
	g_autoptr(LrgDamageEvent)      ev = NULL;
	g_autoptr(LrgStateBuffer)      buf = lrg_state_buffer_new ();
	g_autoptr(LrgStateBuffer)      in = NULL;
	g_autoptr(GError)              error = NULL;
	const gdouble                  at[3] = { 1.0, 0.4, 0.3 };
	g_autofree guint8             *states = NULL;
	guint                          n;
	guint                          i;

	scene_init (&sc);
	g_assert_true (lrg_destruction_world_add (sc.world, LRG_DESTRUCTIBLE (mesh), NULL));
	ev = lrg_damage_event_new_explosion (at, 1.0, 4.0e6);
	lrg_destruction_world_apply_damage (sc.world, ev, NULL);
	scene_step (&sc, 20);
	n = lrg_destructible_mesh_get_chunk_count (mesh);
	states = g_new (guint8, n);
	for (i = 0; i < n; i++)
		states[i] = (guint8) lrg_destructible_mesh_get_chunk_state (mesh, i);
	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (mesh), buf);

	lrg_destructible_restore (LRG_DESTRUCTIBLE (mesh));
	g_assert_cmpuint (lrg_destructible_mesh_count_chunks (mesh, LRG_DESTRUCTION_CHUNK_ATTACHED), ==, n);
	in = lrg_state_buffer_new_from_data (lrg_state_buffer_get_data (buf, NULL), lrg_state_buffer_get_size (buf));
	g_assert_true (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (mesh), in, &error));
	g_assert_no_error (error);
	for (i = 0; i < n; i++)
		g_assert_cmpint (lrg_destructible_mesh_get_chunk_state (mesh, i), ==, states[i]);

	/* truncated: refused, nothing changes */
	{
		g_autoptr(LrgStateBuffer) cut = lrg_state_buffer_new_from_data (lrg_state_buffer_get_data (buf, NULL),
		                                                                lrg_state_buffer_get_size (buf) / 2);
		g_autoptr(GError)         e = NULL;

		g_assert_false (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (mesh), cut, &e));
		g_assert_error (e, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_CORRUPT);
		for (i = 0; i < n; i++)
			g_assert_cmpint (lrg_destructible_mesh_get_chunk_state (mesh, i), ==, states[i]);
	}
	lrg_destruction_world_remove (sc.world, LRG_DESTRUCTIBLE (mesh));
	scene_clear (&sc);
}

/* The same blast on two copies gives the same chunk states and the same
 * stress (determinism). */
static void
test_determinism (void)
{
	g_autoptr(LrgDestructibleMesh) a = wall_mesh ("w", 0.05);
	g_autoptr(LrgDestructibleMesh) b = wall_mesh ("w", 0.05);
	g_autoptr(LrgStateBuffer)      sa = lrg_state_buffer_new ();
	g_autoptr(LrgStateBuffer)      sb = lrg_state_buffer_new ();
	Scene                          s1;
	Scene                          s2;
	const gdouble                  at[3] = { -1.0, 0.5, 0.3 };
	g_autoptr(LrgDamageEvent)      ev = lrg_damage_event_new_explosion (at, 1.0, 3.0e6);

	scene_init (&s1);
	scene_init (&s2);
	lrg_destruction_world_add (s1.world, LRG_DESTRUCTIBLE (a), NULL);
	lrg_destruction_world_add (s2.world, LRG_DESTRUCTIBLE (b), NULL);
	lrg_destruction_world_apply_damage (s1.world, ev, NULL);
	lrg_destruction_world_apply_damage (s2.world, ev, NULL);
	scene_step (&s1, 45);
	scene_step (&s2, 45);
	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (a), sa);
	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (b), sb);
	g_assert_cmpuint (lrg_state_buffer_get_size (sa), ==, lrg_state_buffer_get_size (sb));
	g_assert_cmpmem (lrg_state_buffer_get_data (sa, NULL), lrg_state_buffer_get_size (sa),
	                 lrg_state_buffer_get_data (sb, NULL), lrg_state_buffer_get_size (sb));
	lrg_destruction_world_remove (s1.world, LRG_DESTRUCTIBLE (a));
	lrg_destruction_world_remove (s2.world, LRG_DESTRUCTIBLE (b));
	scene_clear (&s1);
	scene_clear (&s2);
}

/* Holes in the collision mesh: a ray through the wall is blocked, then
 * passes once the chunks it crossed are gone. */
static void
test_collision_holes (void)
{
	g_autoptr(LrgDestructibleMesh) mesh = wall_mesh ("wall", 1.0);
	g_autoptr(LrgCollisionMesh)    col = lrg_collision_mesh_new ();
	g_autoptr(LrgDamageEvent)      ev = NULL;
	const gfloat                   from[3] = { 0.0f, 1.5f, 3.0f };
	const gfloat                   dir[3] = { 0.0f, 0.0f, -1.0f };
	const gdouble                  at[3] = { 0.0, 1.5, 0.0 };
	LrgCollisionHit                hit;

	g_assert_true (lrg_destructible_mesh_prepare (mesh, NULL));
	lrg_destructible_mesh_set_collision_mesh (mesh, col);
	g_assert_true (lrg_collision_mesh_raycast (col, from, dir, 10.0f, &hit));
	ev = lrg_damage_event_new_explosion (at, 0.8, 1.0e8);
	g_assert_true (lrg_destructible_apply_damage (LRG_DESTRUCTIBLE (mesh), ev, NULL, NULL));
	g_assert_false (lrg_collision_mesh_raycast (col, from, dir, 10.0f, &hit));
	lrg_destructible_restore (LRG_DESTRUCTIBLE (mesh));
	g_assert_true (lrg_collision_mesh_raycast (col, from, dir, 10.0f, &hit));
	lrg_destructible_mesh_set_collision_mesh (mesh, NULL);
	g_assert_false (lrg_collision_mesh_raycast (col, from, dir, 10.0f, &hit));
}

/* The nav rebaker's solids follow the attached chunks. */
static void
test_nav_solids (void)
{
	g_autoptr(LrgDestructibleMesh) mesh = wall_mesh ("wall", 1.0);
	g_autoptr(LrgNavRebaker)       rb = lrg_nav_rebaker_new ();
	g_autoptr(LrgDamageEvent)      ev = NULL;
	const gdouble                  at[3] = { 0.0, 1.5, 0.0 };
	guint                          n;

	g_assert_true (lrg_destructible_mesh_prepare (mesh, NULL));
	n = lrg_destructible_mesh_get_chunk_count (mesh);
	lrg_destructible_mesh_set_nav_rebaker (mesh, rb);
	g_assert_cmpuint (lrg_nav_rebaker_get_solid_count (rb), ==, n);
	ev = lrg_damage_event_new_explosion (at, 0.8, 1.0e8);
	lrg_destructible_apply_damage (LRG_DESTRUCTIBLE (mesh), ev, NULL, NULL);
	g_assert_cmpuint (lrg_nav_rebaker_get_solid_count (rb), ==,
	                  lrg_destructible_mesh_count_chunks (mesh, LRG_DESTRUCTION_CHUNK_ATTACHED));
	g_assert_cmpuint (lrg_nav_rebaker_get_solid_count (rb), <, n);
	lrg_destructible_mesh_set_nav_rebaker (mesh, NULL);
	g_assert_cmpuint (lrg_nav_rebaker_get_solid_count (rb), ==, 0);
}

/* Drawing needs GL: headless calls are harmless. */
static void
test_draw_headless (void)
{
	g_autoptr(LrgDestructibleMesh) mesh = wall_mesh ("wall", 1.0);
	const guint8                   a[4] = { 200, 100, 50, 255 };
	const guint8                   b[4] = { 100, 50, 25, 255 };

	g_assert_true (lrg_destructible_mesh_prepare (mesh, NULL));
	lrg_destructible_mesh_set_colors (mesh, 0, a, b);
	lrg_destructible_mesh_set_colors (mesh, 7, a, b);
	lrg_destructible_mesh_set_shader (mesh, NULL);
	lrg_destructible_mesh_draw (mesh);
	lrg_destructible_mesh_release_gpu (mesh);
}

/* destructible-mesh3d: a cube entity in a World3D joins the world's
 * destruction world; two entities naming a structure become one
 * destructible with two parts. */
static void
test_component (void)
{
	g_autoptr(LrgWorld3D)  world = lrg_world3d_new ();
	g_autoptr(LrgEntity3D) a = lrg_entity3d_new_with_name ("a");
	g_autoptr(LrgEntity3D) b = lrg_entity3d_new_with_name ("b");
	g_autoptr(LrgEntity3D) c = lrg_entity3d_new_with_name ("c");
	g_autoptr(LrgRenderList) list = lrg_render_list_new ();
	LrgDestructibleMeshComponent *da = lrg_destructible_mesh_component_new ();
	LrgDestructibleMeshComponent *db = lrg_destructible_mesh_component_new ();
	LrgDestructibleMeshComponent *dc = lrg_destructible_mesh_component_new ();
	LrgEntity3D            *ents[3];
	LrgDestructibleMeshComponent *dcs[3];
	g_autoptr(GError)      error = NULL;
	guint                  i;

	ents[0] = a;
	ents[1] = b;
	ents[2] = c;
	dcs[0] = da;
	dcs[1] = db;
	dcs[2] = dc;
	lrg_world3d_ensure_physics (world);
	lrg_entity3d_set_position_xyz (a, 0.0f, 0.5f, 0.0f);
	lrg_entity3d_set_position_xyz (b, 0.0f, 1.5f, 0.0f);
	lrg_entity3d_set_position_xyz (c, 5.0f, 0.5f, 0.0f);
	g_object_set (da, "structure", "tower", "material", "brick", "chunk-count", 6, NULL);
	g_object_set (db, "structure", "tower", "material", "brick", "chunk-count", 6, "hierarchy-depth", 1u, NULL);
	g_object_set (dc, "material", "wood", "pattern", LRG_FRACTURE_PATTERN_SPLINTER, "chunk-count", 5,
	              "strength-scale", 0.5, NULL);
	for (i = 0; i < 3; i++)
	{
		LrgMeshRendererComponent *cube = lrg_mesh_renderer_component_new_primitive (LRG_PRIMITIVE_CUBE);

		lrg_entity3d_add_component (ents[i], LRG_COMPONENT (cube));
		lrg_entity3d_add_component (ents[i], LRG_COMPONENT (dcs[i]));
		g_object_unref (cube);
		g_object_unref (dcs[i]);
		lrg_world3d_add_entity (world, ents[i]);
	}
	g_assert_null (lrg_destructible_mesh_component_get_destructible (da));
	g_assert_cmpuint (lrg_destructible_mesh_component_get_part (da), ==, LRG_STRESS_SOLVER_NONE);
	/* joining early works and reports errors */
	g_assert_true (lrg_destructible_mesh_component_join (dc, &error));
	g_assert_no_error (error);
	for (i = 0; i < 4; i++)
		lrg_world3d_step (world, (gfloat) STEP);
	g_assert_nonnull (lrg_destructible_mesh_component_get_destructible (da));
	g_assert_true (lrg_destructible_mesh_component_get_destructible (da) ==
	               lrg_destructible_mesh_component_get_destructible (db));
	g_assert_true (lrg_destructible_mesh_component_get_destructible (dc) !=
	               lrg_destructible_mesh_component_get_destructible (da));
	g_assert_cmpuint (lrg_destructible_mesh_get_part_count (lrg_destructible_mesh_component_get_destructible (da)), ==, 2);
	g_assert_cmpuint (lrg_destructible_mesh_component_get_part (db), ==, 1);
	g_assert_true (lrg_world3d_has_destruction (world));
	g_assert_cmpuint (lrg_destruction_world_get_count (lrg_world3d_get_destruction (world)), ==, 2);
	g_assert_nonnull (lrg_destruction_world_lookup (lrg_world3d_get_destruction (world), "tower"));
	g_assert_true (lrg_destructible_mesh_is_prepared (lrg_destructible_mesh_component_get_destructible (da)));
	/* the two parts are bonded (the boxes touch at y = 1) */
	{
		LrgDestructibleMesh *tower = lrg_destructible_mesh_component_get_destructible (da);
		LrgStressSolver     *s = lrg_destructible_mesh_get_stress_solver (tower);

		g_assert_cmpuint (lrg_stress_solver_get_bond_count (s), >,
		                  lrg_fracture_get_bond_count (lrg_destructible_mesh_get_part_fracture (tower, 0)) +
		                  lrg_fracture_get_bond_count (lrg_destructible_mesh_get_part_fracture (tower, 1)));
		g_assert_nonnull (lrg_fracture_get_child (lrg_destructible_mesh_get_part_fracture (tower, 1), 0));
	}
	/* headless render: no GPU meshes, no items, no crash */
	lrg_world3d_collect_render (world, NULL, list);

	/* leaving the world takes the destructible out */
	lrg_world3d_remove_entity (world, c);
	g_assert_null (lrg_destructible_mesh_component_get_destructible (dc));
	g_assert_cmpuint (lrg_destruction_world_get_count (lrg_world3d_get_destruction (world)), ==, 1);
}

/* An entity without a cube cannot derive a fracture. */
static void
test_component_errors (void)
{
	g_autoptr(LrgWorld3D)         world = lrg_world3d_new ();
	g_autoptr(LrgEntity3D)        e = lrg_entity3d_new_with_name ("e");
	g_autoptr(LrgDestructibleMeshComponent) d = lrg_destructible_mesh_component_new ();
	g_autoptr(GError)             error = NULL;
	g_autoptr(LrgFracture)        f = wall (4, 1);

	g_assert_false (lrg_destructible_mesh_component_join (d, &error));
	g_assert_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_INVALID_ARGUMENT);
	g_clear_error (&error);
	lrg_entity3d_add_component (e, LRG_COMPONENT (d));
	lrg_world3d_add_entity (world, e);
	g_assert_false (lrg_destructible_mesh_component_join (d, &error));
	g_assert_error (error, LRG_FRACTURE_ERROR, LRG_FRACTURE_ERROR_NO_SOURCE);
	g_clear_error (&error);
	g_object_set (d, "material", "unobtainium", NULL);
	g_assert_false (lrg_destructible_mesh_component_join (d, &error));
	g_assert_nonnull (error);
	g_clear_error (&error);
	/* an explicit fracture: any shape */
	g_object_set (d, "material", "stone", NULL);
	lrg_destructible_mesh_component_set_fracture (d, f);
	g_assert_true (lrg_destructible_mesh_component_join (d, &error));
	g_assert_no_error (error);
	g_assert_true (lrg_destructible_mesh_component_join (d, NULL));
}

/* live_body_count:
 * Bodies of the mesh that the dynamics world really has: every attached
 * chunk's static, every falling chunk's body. FALSE when one is dead. */
static gboolean
bodies_valid (LrgDestructibleMesh *mesh,
              LrgDynamicsWorld    *dyn)
{
	guint i;

	for (i = 0; i < lrg_destructible_mesh_get_chunk_count (mesh); i++)
	{
		LrgDestructionChunkState st = lrg_destructible_mesh_get_chunk_state (mesh, i);
		guint                    body;
		gboolean                 active = FALSE;

		if (st == LRG_DESTRUCTION_CHUNK_GONE)
			continue;
		if (!lrg_destructible_mesh_get_chunk_body (mesh, i, &body) ||
		    !lrg_dynamics_world_body_is_active (dyn, body, &active, NULL))
			return FALSE;
	}
	return TRUE;
}

/* Rollback with a live dynamics world: the world's state saved mid-
 * collapse, more steps, the state loaded: every chunk that stands or
 * falls has a real body, nothing is left over, and removing the mesh
 * leaves only the ground. */
static void
test_rollback_with_physics (void)
{
	Scene                          sc;
	g_autoptr(LrgDestructibleMesh) mesh = wall_mesh ("wall", 0.05);
	g_autoptr(LrgStateBuffer)      buf = lrg_state_buffer_new ();
	g_autoptr(LrgStateBuffer)      in = NULL;
	g_autoptr(GError)              error = NULL;
	g_autofree guint8             *states = NULL;
	guint                          n;
	guint                          i;

	scene_init (&sc);
	g_assert_true (lrg_destruction_world_add (sc.world, LRG_DESTRUCTIBLE (mesh), NULL));
	for (i = 0; i < 3; i++)
	{
		gdouble                   p[3] = { -1.5 + 1.5 * i, 0.3, 0.3 };
		g_autoptr(LrgDamageEvent) ev = lrg_damage_event_new_explosion (p, 0.9, 5.0e6);

		lrg_destruction_world_apply_damage (sc.world, ev, NULL);
	}
	scene_step (&sc, 40);
	n = lrg_destructible_mesh_get_chunk_count (mesh);
	states = g_new (guint8, n);
	for (i = 0; i < n; i++)
		states[i] = (guint8) lrg_destructible_mesh_get_chunk_state (mesh, i);
	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (sc.world), buf);
	scene_step (&sc, 60);

	in = lrg_state_buffer_new_from_data (lrg_state_buffer_get_data (buf, NULL), lrg_state_buffer_get_size (buf));
	g_assert_true (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (sc.world), in, &error));
	g_assert_no_error (error);
	for (i = 0; i < n; i++)
		g_assert_cmpint (lrg_destructible_mesh_get_chunk_state (mesh, i), ==, states[i]);
	g_assert_true (bodies_valid (mesh, sc.dyn));
	scene_step (&sc, 30);
	g_assert_true (bodies_valid (mesh, sc.dyn));

	/* the mesh owns every body but the ground */
	lrg_destruction_world_remove (sc.world, LRG_DESTRUCTIBLE (mesh));
	lrg_debris_manager_clear (lrg_destruction_world_get_debris_manager (sc.world));
	g_assert_cmpuint (lrg_dynamics_world_get_body_count (sc.dyn), ==, 1);
	scene_clear (&sc);
}

/* Restore after a collapse: the graph's nodes are back where they stood
 * (falling clusters had moved them). */
static void
test_restore_positions (void)
{
	Scene                          sc;
	g_autoptr(LrgDestructibleMesh) mesh = wall_mesh ("wall", 0.05);
	g_autoptr(LrgDestructibleMesh) fresh = wall_mesh ("fresh", 0.05);
	LrgStressSolver               *s;
	LrgStressSolver               *f;
	guint                          i;

	scene_init (&sc);
	g_assert_true (lrg_destruction_world_add (sc.world, LRG_DESTRUCTIBLE (mesh), NULL));
	g_assert_true (lrg_destructible_mesh_prepare (fresh, NULL));
	for (i = 0; i < 3; i++)
	{
		gdouble                   p[3] = { -1.5 + 1.5 * i, 0.3, 0.3 };
		g_autoptr(LrgDamageEvent) ev = lrg_damage_event_new_explosion (p, 0.9, 5.0e6);

		lrg_destruction_world_apply_damage (sc.world, ev, NULL);
	}
	scene_step (&sc, 60);
	lrg_destructible_restore (LRG_DESTRUCTIBLE (mesh));
	s = lrg_destructible_mesh_get_stress_solver (mesh);
	f = lrg_destructible_mesh_get_stress_solver (fresh);
	for (i = 0; i < lrg_stress_solver_get_node_count (s); i++)
	{
		gdouble a[3];
		gdouble b[3];

		lrg_stress_solver_get_node_position (s, i, a);
		lrg_stress_solver_get_node_position (f, i, b);
		g_assert_cmpmem (a, sizeof (a), b, sizeof (b));
	}
	lrg_destruction_world_remove (sc.world, LRG_DESTRUCTIBLE (mesh));
	scene_clear (&sc);
}

/* Changing the dynamics world moves the mesh's bodies with it and
 * leaves the other world's bodies alone. */
static void
test_dynamics_swap (void)
{
	Scene                          sc;
	g_autoptr(LrgDestructibleMesh) mesh = wall_mesh ("wall", 0.05);
	g_autoptr(LrgDynamicsWorld)    other = lrg_dynamics_world_new ();
	const gdouble                  p[3] = { 0.0, 0.4, 0.3 };
	g_autoptr(LrgDamageEvent)      ev = lrg_damage_event_new_explosion (p, 1.0, 5.0e6);
	guint                          attached;
	guint                          i;

	scene_init (&sc);
	for (i = 0; i < 30; i++)
	{
		g_autoptr(LrgPhysicsShape) box = lrg_physics_shape_new_box (0.5f, 0.5f, 0.5f);
		gfloat                     at[3] = { 100.0f + 2.0f * i, 0.5f, 0.0f };
		guint                      body;

		g_assert_true (lrg_dynamics_world_add_body (other, box, LRG_DYNAMICS_BODY_STATIC, 0.0f, at, NULL, &body, NULL));
	}
	g_assert_true (lrg_destruction_world_add (sc.world, LRG_DESTRUCTIBLE (mesh), NULL));
	scene_step (&sc, 5);
	lrg_destruction_world_set_dynamics (sc.world, other);
	/* the old world keeps only its ground */
	g_assert_cmpuint (lrg_dynamics_world_get_body_count (sc.dyn), ==, 1);
	attached = lrg_destructible_mesh_count_chunks (mesh, LRG_DESTRUCTION_CHUNK_ATTACHED);
	g_assert_cmpuint (lrg_dynamics_world_get_body_count (other), ==, 30 + attached);
	lrg_destruction_world_apply_damage (sc.world, ev, NULL);
	for (i = 0; i < 5; i++)
	{
		lrg_dynamics_world_step (other, (gfloat) STEP, NULL, NULL);
		lrg_destruction_world_step (sc.world, STEP);
	}
	lrg_destruction_world_remove (sc.world, LRG_DESTRUCTIBLE (mesh));
	lrg_debris_manager_clear (lrg_destruction_world_get_debris_manager (sc.world));
	/* only the mesh's bodies went: the other 30 are all still there */
	g_assert_cmpuint (lrg_dynamics_world_get_body_count (other), ==, 30);
	scene_clear (&sc);
}

/* Shards: a destroyed chunk with a child fracture throws its pieces. */
static void
test_shards (void)
{
	Scene                             sc;
	g_autoptr(LrgFracture)            f = wall (8, 2);
	g_autoptr(LrgDestructionMaterial) brick = lrg_destruction_material_new_preset ("brick", NULL);
	g_autoptr(LrgDestructibleMesh)    mesh = lrg_destructible_mesh_new ("shards");
	const gdouble                     at[3] = { 0.0, 1.5, 0.3 };
	g_autoptr(LrgDamageEvent)         ev = lrg_damage_event_new_explosion (at, 0.6, 2.0e7);
	gfloat                            m[16];
	guint                             part = 9;

	g_object_set (f, "child-chunk-count", 6u, NULL);
	g_assert_true (lrg_fracture_build_hierarchy (f, 1, NULL));
	place (0.0f, 1.5f, 0.0f, m);
	lrg_destructible_mesh_add_part (mesh, f, brick, m, NULL);
	scene_init (&sc);
	g_assert_true (lrg_destruction_world_add (sc.world, LRG_DESTRUCTIBLE (mesh), NULL));
	g_assert_cmpuint (lrg_destructible_mesh_get_shard_count (mesh), ==, 0);
	g_assert_null (lrg_destructible_mesh_get_shard (mesh, 0, NULL, NULL));
	lrg_destruction_world_apply_damage (sc.world, ev, NULL);
	g_assert_cmpuint (lrg_destructible_mesh_get_shard_count (mesh), >, 0);
	g_assert_nonnull (lrg_destructible_mesh_get_shard (mesh, 0, &part, m));
	g_assert_cmpuint (part, ==, 0);
	scene_step (&sc, 30);
	lrg_destruction_world_remove (sc.world, LRG_DESTRUCTIBLE (mesh));
	scene_clear (&sc);
}

/* An empty mesh in a world does not break the world's state. */
static void
test_empty_state (void)
{
	Scene                          sc;
	g_autoptr(LrgDestructibleMesh) empty = lrg_destructible_mesh_new ("empty");
	g_autoptr(LrgStateBuffer)      buf = lrg_state_buffer_new ();
	g_autoptr(LrgStateBuffer)      in = NULL;

	scene_init (&sc);
	g_assert_true (lrg_destruction_world_add (sc.world, LRG_DESTRUCTIBLE (empty), NULL));
	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (sc.world), buf);
	in = lrg_state_buffer_new_from_data (lrg_state_buffer_get_data (buf, NULL), lrg_state_buffer_get_size (buf));
	g_assert_true (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (sc.world), in, NULL));
	lrg_destruction_world_remove (sc.world, LRG_DESTRUCTIBLE (empty));
	scene_clear (&sc);
}

/* A structure whose first member leaves before it stands, and a member
 * leaving a standing structure: the others are released and form a new
 * structure, never left invisible. */
/* level_block_yaml:
 * Four nodes for the destructible: shorthand: a mesh block with aliases,
 * a terrain block, an unknown kind, and a block next to an explicit
 * component of the same type. */
static const gchar *level_block_yaml =
	"type: level\n"
	"name: blocks\n"
	"default_view: 3d\n"
	"nodes:\n"
	"  - name: Wall\n"
	"    guid: dddddddd-0000-0000-0000-000000000001\n"
	"    transform:\n"
	"      location: [0.0, 0.5, 0.0]\n"
	"    visual:\n"
	"      kind: primitive\n"
	"      primitive: cube\n"
	"    destructible:\n"
	"      material: brick\n"
	"      pattern: brick\n"
	"      chunks: 12\n"
	"      depth: 1\n"
	"      seed: 7\n"
	"      structure: house\n"
	"      strength_scale: 0.25\n"
	"  - name: Ground\n"
	"    guid: dddddddd-0000-0000-0000-000000000002\n"
	"    destructible:\n"
	"      kind: terrain\n"
	"      material: dirt\n"
	"      crater_scale: 0.8\n"
	"  - name: Odd\n"
	"    guid: dddddddd-0000-0000-0000-000000000003\n"
	"    destructible:\n"
	"      kind: jelly\n"
	"  - name: Both\n"
	"    guid: dddddddd-0000-0000-0000-000000000004\n"
	"    components:\n"
	"      - type: destructible-mesh3d\n"
	"        props:\n"
	"          material: glass\n"
	"    destructible:\n"
	"      material: wood\n";

/* find_node: the level's top node named @name. */
static LrgNode *
find_node (LrgLevel    *level,
           const gchar *name)
{
	GPtrArray *children = lrg_node_get_children (lrg_level_get_root (level));
	guint      i;

	for (i = 0; children != NULL && i < children->len; i++)
	{
		LrgNode *node = g_ptr_array_index (children, i);

		if (g_strcmp0 (lrg_node_get_name (node), name) == 0)
			return node;
	}
	return NULL;
}

/* The .rlevel destructible: block (0.16.2) becomes one component
 * description: aliases and snake_case keys map onto the component's
 * properties, the kind picks the type, an unknown kind and a node that
 * already has the component leave the block out, saving writes the
 * component form, and instantiation builds the real component. */
static void
test_level_block (void)
{
	g_autoptr(LrgLevelSerializer) serializer = lrg_level_serializer_new ();
	g_autoptr(LrgLevel)           level = NULL;
	g_autoptr(LrgLevel)           again = NULL;
	g_autoptr(LrgWorld3D)         world = lrg_world3d_new ();
	g_autoptr(GError)             error = NULL;
	g_autofree gchar             *saved = NULL;
	g_autofree gchar             *material = NULL;
	g_autofree gchar             *structure = NULL;
	LrgComponentDesc             *desc;
	GPtrArray                    *comps;
	const GValue                 *v;
	LrgEntity3D                  *entity;
	LrgComponent                 *comp;
	guint                         chunks = 0;
	guint                         depth = 0;
	guint                         seed = 0;
	gdouble                       scale = 0.0;
	LrgFracturePattern            pattern = LRG_FRACTURE_PATTERN_VORONOI;

	/* loading: the unknown kind and the duplicate are logged and left out */
	g_test_expect_message (NULL, G_LOG_LEVEL_MESSAGE, "*unknown destructible kind 'jelly'*");
	g_test_expect_message (NULL, G_LOG_LEVEL_MESSAGE, "*has a destructible-mesh3d component and a destructible block*");
	level = lrg_level_serializer_load_from_data (serializer, level_block_yaml, -1, &error);
	g_test_assert_expected_messages ();
	g_assert_no_error (error);
	g_assert_nonnull (level);

	/* the mesh block: one destructible-mesh3d description */
	comps = lrg_node_get_components (find_node (level, "Wall"));
	g_assert_cmpuint (comps->len, ==, 1);
	desc = g_ptr_array_index (comps, 0);
	g_assert_cmpstr (lrg_component_desc_get_type_name (desc), ==, "destructible-mesh3d");
	g_assert_true (lrg_component_desc_has (desc, "chunk-count"));
	g_assert_true (lrg_component_desc_has (desc, "hierarchy-depth"));
	g_assert_true (lrg_component_desc_has (desc, "strength-scale"));
	g_assert_false (lrg_component_desc_has (desc, "chunks"));
	v = lrg_component_desc_get_value (desc, "material");
	g_assert_nonnull (v);
	g_assert_cmpstr (g_value_get_string (v), ==, "brick");

	/* the terrain block, and the two that were left out */
	comps = lrg_node_get_components (find_node (level, "Ground"));
	g_assert_cmpuint (comps->len, ==, 1);
	desc = g_ptr_array_index (comps, 0);
	g_assert_cmpstr (lrg_component_desc_get_type_name (desc), ==, "destructible-terrain3d");
	g_assert_true (lrg_component_desc_has (desc, "crater-scale"));
	g_assert_false (lrg_component_desc_has (desc, "kind"));
	comps = lrg_node_get_components (find_node (level, "Odd"));
	g_assert_true (comps == NULL || comps->len == 0);
	comps = lrg_node_get_components (find_node (level, "Both"));
	g_assert_cmpuint (comps->len, ==, 1);
	v = lrg_component_desc_get_value (g_ptr_array_index (comps, 0), "material");
	g_assert_cmpstr (g_value_get_string (v), ==, "glass");

	/* saving writes the component form, which loads back the same */
	saved = lrg_level_serializer_save_to_data (serializer, level, NULL);
	g_assert_nonnull (saved);
	g_assert_null (strstr (saved, "destructible:"));
	g_assert_nonnull (strstr (saved, "destructible-mesh3d"));
	again = lrg_level_serializer_load_from_data (serializer, saved, -1, &error);
	g_assert_no_error (error);
	comps = lrg_node_get_components (find_node (again, "Wall"));
	g_assert_cmpuint (comps->len, ==, 1);
	g_assert_true (lrg_component_desc_equal (g_ptr_array_index (comps, 0),
	                                         g_ptr_array_index (lrg_node_get_components (find_node (level, "Wall")), 0)));

	/* instantiation builds the component with those properties; the
	 * built-in component types are registered by the engine's startup */
	if (lrg_engine_get_registry (lrg_engine_get_default ()) == NULL)
		g_assert_true (lrg_engine_startup (lrg_engine_get_default (), &error));
	g_assert_no_error (error);
	g_assert_true (lrg_level_instantiate_3d (level, world, NULL, &error));
	g_assert_no_error (error);
	entity = lrg_world3d_find_by_name (world, "Wall");
	g_assert_nonnull (entity);
	comp = lrg_entity3d_get_component (entity, LRG_TYPE_DESTRUCTIBLE_MESH_COMPONENT);
	g_assert_nonnull (comp);
	g_object_get (comp, "material", &material, "pattern", &pattern, "chunk-count", &chunks,
	              "hierarchy-depth", &depth, "seed", &seed, "structure", &structure,
	              "strength-scale", &scale, NULL);
	g_assert_cmpstr (material, ==, "brick");
	g_assert_cmpint (pattern, ==, LRG_FRACTURE_PATTERN_BRICK);
	g_assert_cmpuint (chunks, ==, 12);
	g_assert_cmpuint (depth, ==, 1);
	g_assert_cmpuint (seed, ==, 7);
	g_assert_cmpstr (structure, ==, "house");
	g_assert_cmpfloat_with_epsilon (scale, 0.25, 1e-9);
	entity = lrg_world3d_find_by_name (world, "Ground");
	g_assert_nonnull (entity);
	g_assert_nonnull (lrg_entity3d_get_component (entity, LRG_TYPE_DESTRUCTIBLE_TERRAIN_COMPONENT));
}

static void
test_component_structure_leaving (void)
{
	g_autoptr(LrgWorld3D)  world = lrg_world3d_new ();
	g_autoptr(LrgEntity3D) a = lrg_entity3d_new_with_name ("a");
	g_autoptr(LrgEntity3D) b = lrg_entity3d_new_with_name ("b");
	g_autoptr(LrgEntity3D) c = lrg_entity3d_new_with_name ("c");
	LrgEntity3D           *ents[3];
	LrgDestructibleMeshComponent *dcs[3];
	LrgMeshRendererComponent     *cubes[3];
	LrgDestructibleMesh          *mesh;
	guint                  i;

	ents[0] = a;
	ents[1] = b;
	ents[2] = c;
	lrg_world3d_ensure_physics (world);
	for (i = 0; i < 3; i++)
	{
		cubes[i] = lrg_mesh_renderer_component_new_primitive (LRG_PRIMITIVE_CUBE);
		dcs[i] = lrg_destructible_mesh_component_new ();
		g_object_set (dcs[i], "structure", "hut", "chunk-count", 4, NULL);
		lrg_entity3d_set_position_xyz (ents[i], 0.0f, 0.5f + i, 0.0f);
		lrg_entity3d_add_component (ents[i], LRG_COMPONENT (cubes[i]));
		lrg_entity3d_add_component (ents[i], LRG_COMPONENT (dcs[i]));
		g_object_unref (cubes[i]);
		g_object_unref (dcs[i]);
		lrg_world3d_add_entity (world, ents[i]);
	}
	/* all three join in the first tick; a leaves before the structure
	 * stands: b and c stay members of the same structure */
	lrg_world3d_step (world, (gfloat) STEP);
	g_assert_nonnull (lrg_destructible_mesh_component_get_destructible (dcs[0]));
	g_assert_nonnull (lrg_destructible_mesh_component_get_member_name (dcs[0]));
	lrg_world3d_remove_entity (world, a);
	g_assert_null (lrg_destructible_mesh_component_get_member_name (dcs[0]));
	g_assert_nonnull (lrg_destructible_mesh_component_get_destructible (dcs[1]));
	g_assert_false (lrg_component_get_enabled (LRG_COMPONENT (cubes[1])));
	g_assert_cmpuint (lrg_destructible_structure_get_member_count (
	                      lrg_destructible_mesh_component_get_destructible_structure (dcs[1])), ==, 2);
	/* the structure stands without a's part */
	for (i = 0; i < 4; i++)
		lrg_world3d_step (world, (gfloat) STEP);
	mesh = lrg_destructible_mesh_component_get_destructible (dcs[1]);
	g_assert_nonnull (mesh);
	g_assert_true (mesh == lrg_destructible_mesh_component_get_destructible (dcs[2]));
	g_assert_cmpuint (lrg_destructible_mesh_get_part_count (mesh), ==, 3);
	g_assert_true (lrg_destructible_mesh_is_part_removed (mesh, 0));
	g_assert_true (lrg_destructible_mesh_is_prepared (mesh));
	g_assert_false (lrg_component_get_enabled (LRG_COMPONENT (cubes[2])));
	g_assert_cmpint (lrg_destructible_get_state (LRG_DESTRUCTIBLE (mesh)), ==, LRG_DESTRUCTIBLE_STATE_INTACT);

	/* c leaves the standing structure: b stands on in the same mesh */
	lrg_world3d_remove_entity (world, c);
	g_assert_true (lrg_destructible_mesh_component_get_destructible (dcs[1]) == mesh);
	g_assert_true (lrg_destructible_mesh_is_part_removed (mesh, 2));
	g_assert_cmpuint (lrg_destruction_world_get_count (lrg_world3d_get_destruction (world)), ==, 1);
	for (i = 0; i < 4; i++)
		lrg_world3d_step (world, (gfloat) STEP);
	g_assert_true (lrg_destructible_mesh_component_get_destructible (dcs[1]) == mesh);
	g_assert_cmpuint (lrg_destructible_mesh_count_chunks (mesh, LRG_DESTRUCTION_CHUNK_ATTACHED), >, 0);

	/* the last member out takes the structure out of the world */
	lrg_world3d_remove_entity (world, b);
	g_assert_null (lrg_destructible_mesh_component_get_destructible (dcs[1]));
	g_assert_cmpuint (lrg_destruction_world_get_count (lrg_world3d_get_destruction (world)), ==, 0);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/destructible-mesh/prepare", test_prepare);
	g_test_add_func ("/destructible-mesh/anchors", test_anchors);
	g_test_add_func ("/destructible-mesh/blast-and-fall", test_blast_and_fall);
	g_test_add_func ("/destructible-mesh/strong-wall-holds", test_strong_wall_holds);
	g_test_add_func ("/destructible-mesh/structure", test_structure);
	g_test_add_func ("/destructible-mesh/state", test_state);
	g_test_add_func ("/destructible-mesh/determinism", test_determinism);
	g_test_add_func ("/destructible-mesh/collision-holes", test_collision_holes);
	g_test_add_func ("/destructible-mesh/nav-solids", test_nav_solids);
	g_test_add_func ("/destructible-mesh/draw-headless", test_draw_headless);
	g_test_add_func ("/destructible-mesh/component", test_component);
	g_test_add_func ("/destructible-mesh/component-errors", test_component_errors);
	g_test_add_func ("/destructible-mesh/rollback-with-physics", test_rollback_with_physics);
	g_test_add_func ("/destructible-mesh/restore-positions", test_restore_positions);
	g_test_add_func ("/destructible-mesh/dynamics-swap", test_dynamics_swap);
	g_test_add_func ("/destructible-mesh/shards", test_shards);
	g_test_add_func ("/destructible-mesh/empty-state", test_empty_state);
	g_test_add_func ("/destructible-mesh/component-structure-leaving", test_component_structure_leaving);
	g_test_add_func ("/destructible-mesh/level-block", test_level_block);
	return g_test_run ();
}
