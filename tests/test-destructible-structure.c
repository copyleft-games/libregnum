/* test-destructible-structure.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgDestructibleStructure and the LrgDestructibleMesh changes under it
 * (0.16.4): named members, errors that change nothing, members joining a
 * standing structure (bonded to what they touch, the same bonds as a
 * structure built at once, statics, collision and nav solids), members
 * leaving in place (what hung from them falls, the rest keeps its state,
 * restore keeps them out, older states are refused), members removed
 * before the structure stands, determinism of a grown structure, and the
 * destructible-mesh3d component's late joiners.
 */

#include <glib.h>
#include <math.h>
#include <string.h>
#include <libregnum.h>

#define STEP (1.0 / 60.0)

/* box_fracture:
 * A box of half extents (hx, hy, hz) fractured into @chunks grid cells. */
static LrgFracture *
box_fracture (gfloat hx,
              gfloat hy,
              gfloat hz,
              guint  chunks,
              guint  seed)
{
	LrgFracture *f = lrg_fracture_new ();
	gfloat       half[3];

	half[0] = hx;
	half[1] = hy;
	half[2] = hz;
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

/* A house kit: a floor slab on the ground (y 0 .. 0.4), a wall on it
 * (y 0.4 .. 3.4) and a roof slab on the wall (y 3.4 .. 3.8). */
typedef struct
{
	LrgFracture            *slab;
	LrgFracture            *wall;
	LrgFracture            *roof;
	LrgDestructionMaterial *concrete;
	gfloat                  m_slab[16];
	gfloat                  m_wall[16];
	gfloat                  m_roof[16];
} Kit;

static void
kit_init (Kit *k)
{
	k->slab = box_fracture (3.0f, 0.2f, 1.0f, 6, 1);
	k->wall = box_fracture (2.0f, 1.5f, 0.15f, 12, 5);
	k->roof = box_fracture (2.0f, 0.2f, 0.5f, 4, 9);
	k->concrete = lrg_destruction_material_new_preset ("concrete", NULL);
	place (0.0f, 0.2f, 0.0f, k->m_slab);
	place (0.0f, 1.9f, 0.0f, k->m_wall);
	place (0.0f, 3.6f, 0.0f, k->m_roof);
}

static void
kit_clear (Kit *k)
{
	g_clear_object (&k->slab);
	g_clear_object (&k->wall);
	g_clear_object (&k->roof);
	g_clear_object (&k->concrete);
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

/* Signal counters. */
typedef struct
{
	guint  added;
	guint  removed;
	gchar *last;
	guint  last_part;
	guint  notified;
} Counts;

static void
on_added (LrgDestructibleStructure *st,
          const gchar              *name,
          guint                     part,
          gpointer                  data)
{
	Counts *c = data;

	c->added++;
	g_free (c->last);
	c->last = g_strdup (name);
	c->last_part = part;
}

static void
on_removed (LrgDestructibleStructure *st,
            const gchar              *name,
            guint                     part,
            gpointer                  data)
{
	Counts *c = data;

	c->removed++;
	g_free (c->last);
	c->last = g_strdup (name);
	c->last_part = part;
}

static void
on_notify (GObject    *object,
           GParamSpec *pspec,
           gpointer    data)
{
	((Counts *) data)->notified++;
}

/* Members: names, parts, lookups, signals, properties; refused members
 * change nothing. */
static void
test_members (void)
{
	Kit                                 k;
	Counts                              c;
	g_autoptr(LrgDestructibleStructure) st = lrg_destructible_structure_new ("house");
	g_autoptr(LrgFracture)              unbuilt = lrg_fracture_new ();
	g_autoptr(GError)                   error = NULL;
	g_auto(GStrv)                       names = NULL;
	g_autofree gchar                   *id = NULL;
	g_autoptr(LrgDestructibleMesh)      mesh_prop = NULL;
	guint                               count = 99;
	gfloat                              skew[16];
	const gchar                         bad_utf8[] = { 'a', (gchar) 0xff, 0 };

	kit_init (&k);
	memset (&c, 0, sizeof (c));
	g_signal_connect (st, "member-added", G_CALLBACK (on_added), &c);
	g_signal_connect (st, "member-removed", G_CALLBACK (on_removed), &c);
	g_signal_connect (st, "notify::member-count", G_CALLBACK (on_notify), &c);

	g_assert_cmpstr (lrg_destructible_structure_get_id (st), ==, "house");
	g_assert_nonnull (lrg_destructible_structure_get_mesh (st));
	g_assert_cmpstr (lrg_destructible_get_destructible_id (LRG_DESTRUCTIBLE (lrg_destructible_structure_get_mesh (st))),
	                 ==, "house");
	g_assert_false (lrg_destructible_structure_is_standing (st));
	g_assert_cmpuint (lrg_destructible_structure_get_member_count (st), ==, 0);

	g_assert_true (lrg_destructible_structure_add_member (st, "floor", k.slab, k.concrete, k.m_slab, &error));
	g_assert_no_error (error);
	g_assert_cmpstr (c.last, ==, "floor");
	g_assert_cmpuint (c.last_part, ==, 0);
	g_assert_true (lrg_destructible_structure_add_member (st, "east-wall", k.wall, k.concrete, k.m_wall, NULL));
	g_assert_cmpuint (c.added, ==, 2);
	g_assert_cmpuint (c.notified, ==, 2);

	/* refused: a name in use, an empty or invalid name, a bad part;
	 * nothing changes */
	g_assert_false (lrg_destructible_structure_add_member (st, "floor", k.roof, k.concrete, k.m_roof, &error));
	g_assert_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_DUPLICATE);
	g_clear_error (&error);
	g_assert_false (lrg_destructible_structure_add_member (st, "", k.roof, k.concrete, k.m_roof, &error));
	g_assert_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_INVALID_ARGUMENT);
	g_clear_error (&error);
	g_assert_false (lrg_destructible_structure_add_member (st, NULL, k.roof, k.concrete, k.m_roof, &error));
	g_clear_error (&error);
	g_assert_false (lrg_destructible_structure_add_member (st, bad_utf8, k.roof, k.concrete, k.m_roof, &error));
	g_assert_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_INVALID_ARGUMENT);
	g_clear_error (&error);
	g_assert_false (lrg_destructible_structure_add_member (st, "roof", unbuilt, k.concrete, k.m_roof, &error));
	g_assert_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_INVALID_ARGUMENT);
	g_clear_error (&error);
	lrg_math3d_identity (skew);
	skew[5] = 3.0f;
	g_assert_false (lrg_destructible_structure_add_member (st, "roof", k.roof, k.concrete, skew, &error));
	g_clear_error (&error);
	g_assert_false (lrg_destructible_structure_has_member (st, "roof"));
	g_assert_cmpuint (lrg_destructible_mesh_get_part_count (lrg_destructible_structure_get_mesh (st)), ==, 2);
	g_assert_cmpuint (c.added, ==, 2);

	/* lookups */
	g_assert_true (lrg_destructible_structure_has_member (st, "floor"));
	g_assert_false (lrg_destructible_structure_has_member (st, NULL));
	g_assert_cmpuint (lrg_destructible_structure_get_member_count (st), ==, 2);
	g_assert_cmpuint (lrg_destructible_structure_get_member_part (st, "east-wall"), ==, 1);
	g_assert_cmpuint (lrg_destructible_structure_get_member_part (st, "attic"), ==, LRG_STRESS_SOLVER_NONE);
	g_assert_cmpuint (lrg_destructible_structure_get_member_part (st, NULL), ==, LRG_STRESS_SOLVER_NONE);
	g_assert_cmpstr (lrg_destructible_structure_get_part_member (st, 0), ==, "floor");
	g_assert_null (lrg_destructible_structure_get_part_member (st, 7));
	names = lrg_destructible_structure_list_members (st);
	g_assert_cmpuint (g_strv_length (names), ==, 2);
	g_assert_cmpstr (names[0], ==, "floor");
	g_assert_cmpstr (names[1], ==, "east-wall");
	/* before it stands there are no chunks to ask about */
	g_assert_null (lrg_destructible_structure_get_chunk_member (st, 0));
	g_assert_cmpuint (lrg_destructible_structure_count_member_chunks (st, "floor", LRG_DESTRUCTION_CHUNK_ATTACHED),
	                  ==, 0);
	g_assert_false (lrg_destructible_mesh_get_part_chunks (lrg_destructible_structure_get_mesh (st), 0, NULL, NULL));

	/* properties */
	g_object_get (st, "id", &id, "mesh", &mesh_prop, "member-count", &count, NULL);
	g_assert_cmpstr (id, ==, "house");
	g_assert_true (mesh_prop == lrg_destructible_structure_get_mesh (st));
	g_assert_cmpuint (count, ==, 2);

	/* standing: chunks answer for their member */
	g_assert_true (lrg_destructible_mesh_prepare (lrg_destructible_structure_get_mesh (st), NULL));
	g_assert_true (lrg_destructible_structure_is_standing (st));
	{
		LrgDestructibleMesh *mesh = lrg_destructible_structure_get_mesh (st);
		guint                first = 99;
		guint                n = 0;

		g_assert_true (lrg_destructible_mesh_get_part_chunks (mesh, 1, &first, &n));
		g_assert_cmpuint (first, ==, lrg_fracture_get_chunk_count (k.slab));
		g_assert_cmpuint (n, ==, lrg_fracture_get_chunk_count (k.wall));
		g_assert_false (lrg_destructible_mesh_get_part_chunks (mesh, 5, NULL, NULL));
		g_assert_cmpstr (lrg_destructible_structure_get_chunk_member (st, 0), ==, "floor");
		g_assert_cmpstr (lrg_destructible_structure_get_chunk_member (st, first), ==, "east-wall");
		g_assert_null (lrg_destructible_structure_get_chunk_member (st, 9999));
		g_assert_cmpuint (lrg_destructible_structure_count_member_chunks (st, "east-wall",
		                                                                  LRG_DESTRUCTION_CHUNK_ATTACHED), ==, n);
		g_assert_cmpuint (lrg_destructible_structure_count_member_chunks (st, "east-wall",
		                                                                  LRG_DESTRUCTION_CHUNK_GONE), ==, 0);
		g_assert_cmpuint (lrg_destructible_structure_count_member_chunks (st, "nobody",
		                                                                  LRG_DESTRUCTION_CHUNK_ATTACHED), ==, 0);
	}

	/* leaving; a name that left can be used again (a new part) */
	g_assert_true (lrg_destructible_structure_remove_member (st, "east-wall"));
	g_assert_cmpuint (c.removed, ==, 1);
	g_assert_cmpstr (c.last, ==, "east-wall");
	g_assert_cmpuint (c.last_part, ==, 1);
	g_assert_false (lrg_destructible_structure_remove_member (st, "east-wall"));
	g_assert_false (lrg_destructible_structure_remove_member (st, NULL));
	g_assert_null (lrg_destructible_structure_get_part_member (st, 1));
	g_assert_cmpuint (lrg_destructible_structure_get_member_count (st), ==, 1);
	g_assert_true (lrg_destructible_structure_add_member (st, "east-wall", k.wall, k.concrete, k.m_wall, NULL));
	g_assert_cmpuint (lrg_destructible_structure_get_member_part (st, "east-wall"), ==, 2);
	g_clear_pointer (&names, g_strfreev);
	names = lrg_destructible_structure_list_members (st);
	g_assert_cmpuint (g_strv_length (names), ==, 2);
	g_assert_cmpstr (names[1], ==, "east-wall");

	g_free (c.last);
	kit_clear (&k);
}

/* bond_pairs:
 * The mesh's bonds as a sorted list of "a-b" (a < b) strings. */
static GPtrArray *
bond_pairs (LrgDestructibleMesh *mesh)
{
	LrgStressSolver *s = lrg_destructible_mesh_get_stress_solver (mesh);
	GPtrArray       *out = g_ptr_array_new_with_free_func (g_free);
	guint            i;

	for (i = 0; i < lrg_stress_solver_get_bond_count (s); i++)
	{
		guint a;
		guint b;

		g_assert_true (lrg_stress_solver_get_bond_nodes (s, i, &a, &b));
		g_ptr_array_add (out, g_strdup_printf ("%06u-%06u", MIN (a, b), MAX (a, b)));
	}
	g_ptr_array_sort_values (out, (GCompareFunc) g_strcmp0);
	return out;
}

/* A member joining a standing structure bonds to what it touches: the
 * same bonds as the structure built at once, statics, nav solids and
 * collision for the new chunks, the old chunks keep their indices, and
 * the wall stands on the slab. */
static void
test_late_join (void)
{
	Kit                                 k;
	Scene                               sc;
	g_autoptr(LrgDestructibleStructure) grown = lrg_destructible_structure_new ("grown");
	g_autoptr(LrgDestructibleStructure) built = lrg_destructible_structure_new ("built");
	g_autoptr(LrgNavRebaker)            rb = lrg_nav_rebaker_new ();
	g_autoptr(LrgCollisionMesh)         col = lrg_collision_mesh_new ();
	g_autoptr(GPtrArray)                pg = NULL;
	g_autoptr(GPtrArray)                pb = NULL;
	LrgDestructibleMesh                *mesh;
	LrgStressSolver                    *s;
	const gfloat                        from[3] = { 0.0f, 2.0f, 3.0f };
	const gfloat                        dir[3] = { 0.0f, 0.0f, -1.0f };
	LrgCollisionHit                     hit;
	guint                               slab_n;
	guint                               i;

	kit_init (&k);
	scene_init (&sc);
	slab_n = lrg_fracture_get_chunk_count (k.slab);

	/* the floor stands alone, then the wall joins */
	g_assert_true (lrg_destructible_structure_add_member (grown, "floor", k.slab, k.concrete, k.m_slab, NULL));
	mesh = lrg_destructible_structure_get_mesh (grown);
	g_assert_true (lrg_destruction_world_add (sc.world, LRG_DESTRUCTIBLE (mesh), NULL));
	lrg_destructible_mesh_set_nav_rebaker (mesh, rb);
	lrg_destructible_mesh_set_collision_mesh (mesh, col);
	scene_step (&sc, 10);
	g_assert_false (lrg_collision_mesh_raycast (col, from, dir, 10.0f, &hit));
	g_assert_cmpuint (lrg_nav_rebaker_get_solid_count (rb), ==, slab_n);
	{
		const gdouble     lo[3] = { -1.0, 2.5, -0.5 };
		const gdouble     hi[3] = { 1.0, 3.0, 0.5 };
		g_autoptr(GPtrArray) before = lrg_destruction_world_query_box (sc.world, lo, hi);

		/* the wall's height: nothing there yet */
		g_assert_cmpuint (before->len, ==, 0);
	}
	g_assert_true (lrg_destructible_structure_add_member (grown, "wall", k.wall, k.concrete, k.m_wall, NULL));
	{
		const gdouble     lo[3] = { -1.0, 2.5, -0.5 };
		const gdouble     hi[3] = { 1.0, 3.0, 0.5 };
		g_autoptr(GPtrArray) after = lrg_destruction_world_query_box (sc.world, lo, hi);

		/* the world's index knows the new member before the next step:
		 * an event this tick reaches it */
		g_assert_cmpuint (after->len, ==, 1);
		g_assert_true (g_ptr_array_index (after, 0) == (gpointer) mesh);
	}

	/* the new chunks stand at once */
	g_assert_cmpuint (lrg_destructible_mesh_get_chunk_count (mesh), ==, slab_n + lrg_fracture_get_chunk_count (k.wall));
	s = lrg_destructible_mesh_get_stress_solver (mesh);
	g_assert_cmpuint (lrg_stress_solver_get_node_count (s), ==, lrg_destructible_mesh_get_chunk_count (mesh));
	g_assert_cmpuint (lrg_nav_rebaker_get_solid_count (rb), ==, lrg_destructible_mesh_get_chunk_count (mesh));
	g_assert_true (lrg_collision_mesh_raycast (col, from, dir, 10.0f, &hit));
	for (i = slab_n; i < lrg_destructible_mesh_get_chunk_count (mesh); i++)
	{
		guint part = 9;

		g_assert_nonnull (lrg_destructible_mesh_get_chunk (mesh, i, &part));
		g_assert_cmpuint (part, ==, 1);
		g_assert_cmpint (lrg_destructible_mesh_get_chunk_state (mesh, i), ==, LRG_DESTRUCTION_CHUNK_ATTACHED);
		g_assert_true (lrg_destructible_mesh_get_chunk_body (mesh, i, NULL));
		/* on the slab, not on the ground */
		g_assert_false (lrg_stress_solver_is_node_anchored (s, i));
	}
	for (i = 0; i < slab_n; i++)
	{
		guint part = 9;

		lrg_destructible_mesh_get_chunk (mesh, i, &part);
		g_assert_cmpuint (part, ==, 0);
	}

	/* the same bonds as a structure built at once */
	g_assert_true (lrg_destructible_structure_add_member (built, "floor", k.slab, k.concrete, k.m_slab, NULL));
	g_assert_true (lrg_destructible_structure_add_member (built, "wall", k.wall, k.concrete, k.m_wall, NULL));
	g_assert_true (lrg_destructible_mesh_prepare (lrg_destructible_structure_get_mesh (built), NULL));
	pg = bond_pairs (mesh);
	pb = bond_pairs (lrg_destructible_structure_get_mesh (built));
	g_assert_cmpuint (pg->len, ==, pb->len);
	g_assert_cmpuint (pg->len, >, lrg_fracture_get_bond_count (k.slab) + lrg_fracture_get_bond_count (k.wall));
	for (i = 0; i < pg->len; i++)
		g_assert_cmpstr (g_ptr_array_index (pg, i), ==, g_ptr_array_index (pb, i));

	/* it stands: the wall is carried by the slab */
	scene_step (&sc, 60);
	g_assert_cmpuint (lrg_destructible_mesh_count_chunks (mesh, LRG_DESTRUCTION_CHUNK_ATTACHED), ==,
	                  lrg_destructible_mesh_get_chunk_count (mesh));
	g_assert_cmpint (lrg_destructible_get_state (LRG_DESTRUCTIBLE (mesh)), ==, LRG_DESTRUCTIBLE_STATE_INTACT);

	lrg_destruction_world_remove (sc.world, LRG_DESTRUCTIBLE (mesh));
	scene_clear (&sc);
	kit_clear (&k);
}

/* A late anchor box anchors the parts added after it; the chunks that
 * already stand keep their anchoring. */
static void
test_late_anchor (void)
{
	Kit                                 k;
	g_autoptr(LrgDestructibleStructure) st = lrg_destructible_structure_new ("cliff");
	LrgDestructibleMesh                *mesh;
	LrgStressSolver                    *s;
	const gdouble                       lo[3] = { 10.0, 3.3, -10.0 };
	const gdouble                       hi[3] = { 30.0, 10.0, 10.0 };
	gfloat                              away[16];
	guint                               first = 0;
	guint                               n = 0;
	guint                               i;

	kit_init (&k);
	g_assert_true (lrg_destructible_structure_add_member (st, "floor", k.slab, k.concrete, k.m_slab, NULL));
	mesh = lrg_destructible_structure_get_mesh (st);
	g_assert_true (lrg_destructible_mesh_prepare (mesh, NULL));
	lrg_destructible_mesh_add_anchor_box (mesh, lo, hi);
	/* a roof slab far off, high up, inside the box */
	place (20.0f, 3.6f, 0.0f, away);
	g_assert_true (lrg_destructible_structure_add_member (st, "roof", k.roof, k.concrete, away, NULL));
	s = lrg_destructible_mesh_get_stress_solver (mesh);
	g_assert_true (lrg_destructible_mesh_get_part_chunks (mesh, 1, &first, &n));
	for (i = first; i < first + n; i++)
		g_assert_true (lrg_stress_solver_is_node_anchored (s, i));
	/* the floor's anchoring did not change: on the ground, outside the box */
	g_assert_true (lrg_destructible_mesh_get_part_chunks (mesh, 0, &first, &n));
	for (i = first; i < first + n; i++)
		g_assert_true (lrg_stress_solver_is_node_anchored (s, i));
	kit_clear (&k);
}

/* A member leaving a standing structure: its chunks go without debris,
 * what hung only from it falls, the rest keeps standing and its state;
 * restore keeps it out; a state saved while it stood is refused. */
static void
test_leave (void)
{
	Kit                                 k;
	Scene                               sc;
	g_autoptr(LrgDestructibleStructure) st = lrg_destructible_structure_new ("house");
	g_autoptr(LrgNavRebaker)            rb = lrg_nav_rebaker_new ();
	g_autoptr(LrgStateBuffer)           before = lrg_state_buffer_new ();
	g_autoptr(LrgStateBuffer)           after = lrg_state_buffer_new ();
	g_autoptr(LrgStateBuffer)           in = NULL;
	g_autoptr(GError)                   error = NULL;
	LrgDestructibleMesh                *mesh;
	guint                               wf;
	guint                               wn;
	guint                               rf;
	guint                               rn;
	guint                               i;
	guint                               pieces;

	kit_init (&k);
	scene_init (&sc);
	g_assert_true (lrg_destructible_structure_add_member (st, "floor", k.slab, k.concrete, k.m_slab, NULL));
	g_assert_true (lrg_destructible_structure_add_member (st, "wall", k.wall, k.concrete, k.m_wall, NULL));
	g_assert_true (lrg_destructible_structure_add_member (st, "roof", k.roof, k.concrete, k.m_roof, NULL));
	mesh = lrg_destructible_structure_get_mesh (st);
	g_assert_true (lrg_destruction_world_add (sc.world, LRG_DESTRUCTIBLE (mesh), NULL));
	lrg_destructible_mesh_set_nav_rebaker (mesh, rb);
	scene_step (&sc, 20);
	g_assert_cmpint (lrg_destructible_get_state (LRG_DESTRUCTIBLE (mesh)), ==, LRG_DESTRUCTIBLE_STATE_INTACT);
	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (mesh), before);
	g_assert_true (lrg_destructible_mesh_get_part_chunks (mesh, 1, &wf, &wn));
	g_assert_true (lrg_destructible_mesh_get_part_chunks (mesh, 2, &rf, &rn));
	pieces = lrg_debris_manager_get_piece_count (lrg_destruction_world_get_debris_manager (sc.world));

	/* the wall goes: no debris of its own, no nav solids, gone */
	g_assert_true (lrg_destructible_structure_remove_member (st, "wall"));
	g_assert_true (lrg_destructible_mesh_is_part_removed (mesh, 1));
	g_assert_false (lrg_destructible_mesh_is_part_removed (mesh, 0));
	g_assert_false (lrg_destructible_mesh_is_part_removed (mesh, 99));
	g_assert_false (lrg_destructible_mesh_remove_part (mesh, 1));
	g_assert_false (lrg_destructible_mesh_remove_part (mesh, 99));
	for (i = wf; i < wf + wn; i++)
	{
		g_assert_cmpint (lrg_destructible_mesh_get_chunk_state (mesh, i), ==, LRG_DESTRUCTION_CHUNK_GONE);
		g_assert_false (lrg_destructible_mesh_get_chunk_body (mesh, i, NULL));
	}
	g_assert_cmpuint (lrg_debris_manager_get_piece_count (lrg_destruction_world_get_debris_manager (sc.world)), ==,
	                  pieces);
	g_assert_cmpuint (lrg_nav_rebaker_get_solid_count (rb), ==,
	                  lrg_destructible_mesh_count_chunks (mesh, LRG_DESTRUCTION_CHUNK_ATTACHED));

	/* the roof hung only from the wall: it falls; the floor stands */
	scene_step (&sc, 30);
	g_assert_cmpuint (lrg_destructible_structure_count_member_chunks (st, "roof", LRG_DESTRUCTION_CHUNK_ATTACHED), ==, 0);
	g_assert_cmpuint (lrg_destructible_structure_count_member_chunks (st, "floor", LRG_DESTRUCTION_CHUNK_ATTACHED), ==,
	                  lrg_fracture_get_chunk_count (k.slab));
	g_assert_cmpint (lrg_destructible_get_state (LRG_DESTRUCTIBLE (mesh)), ==, LRG_DESTRUCTIBLE_STATE_BROKEN);
	for (i = rf; i < rf + rn; i++)
		g_assert_cmpint (lrg_destructible_mesh_get_chunk_state (mesh, i), !=, LRG_DESTRUCTION_CHUNK_ATTACHED);

	/* a state from before it left: another membership, refused, nothing
	 * changes */
	in = lrg_state_buffer_new_from_data (lrg_state_buffer_get_data (before, NULL), lrg_state_buffer_get_size (before));
	g_assert_false (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (mesh), in, &error));
	g_assert_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_CORRUPT);
	g_clear_error (&error);
	g_clear_object (&in);
	for (i = wf; i < wf + wn; i++)
		g_assert_cmpint (lrg_destructible_mesh_get_chunk_state (mesh, i), ==, LRG_DESTRUCTION_CHUNK_GONE);
	/* one from after it left round-trips */
	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (mesh), after);
	in = lrg_state_buffer_new_from_data (lrg_state_buffer_get_data (after, NULL), lrg_state_buffer_get_size (after));
	g_assert_true (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (mesh), in, &error));
	g_assert_no_error (error);

	/* restore undoes damage, not edits: floor and roof stand, the wall
	 * stays out, and the structure counts as intact without it */
	lrg_destructible_restore (LRG_DESTRUCTIBLE (mesh));
	for (i = wf; i < wf + wn; i++)
		g_assert_cmpint (lrg_destructible_mesh_get_chunk_state (mesh, i), ==, LRG_DESTRUCTION_CHUNK_GONE);
	g_assert_cmpuint (lrg_destructible_structure_count_member_chunks (st, "roof", LRG_DESTRUCTION_CHUNK_ATTACHED), ==, rn);
	g_assert_cmpint (lrg_destructible_get_state (LRG_DESTRUCTIBLE (mesh)), ==, LRG_DESTRUCTIBLE_STATE_INTACT);
	/* without the wall the roof falls again */
	scene_step (&sc, 30);
	g_assert_cmpuint (lrg_destructible_structure_count_member_chunks (st, "roof", LRG_DESTRUCTION_CHUNK_ATTACHED), ==, 0);
	/* a material is still reported */
	g_assert_nonnull (lrg_destructible_get_material (LRG_DESTRUCTIBLE (mesh)));

	lrg_destruction_world_remove (sc.world, LRG_DESTRUCTIBLE (mesh));
	scene_clear (&sc);
	kit_clear (&k);
}

/* The member a falling cluster was part of may leave: its chunks keep
 * falling as debris and nothing breaks. */
static void
test_leave_while_falling (void)
{
	Kit                                 k;
	Scene                               sc;
	g_autoptr(LrgDestructibleStructure) st = lrg_destructible_structure_new ("house");
	g_autoptr(LrgDamageEvent)           ev = NULL;
	const gdouble                       at[3] = { 0.0, 0.6, 0.3 };
	LrgDestructibleMesh                *mesh;
	guint                               falling;

	kit_init (&k);
	scene_init (&sc);
	g_assert_true (lrg_destructible_structure_add_member (st, "floor", k.slab, k.concrete, k.m_slab, NULL));
	g_assert_true (lrg_destructible_structure_add_member (st, "wall", k.wall, k.concrete, k.m_wall, NULL));
	mesh = lrg_destructible_structure_get_mesh (st);
	g_object_set (mesh, "strength-scale", 0.02, NULL);
	g_assert_true (lrg_destruction_world_add (sc.world, LRG_DESTRUCTIBLE (mesh), NULL));
	ev = lrg_damage_event_new_explosion (at, 1.2, 2.0e7);
	g_assert_true (lrg_destruction_world_apply_damage (sc.world, ev, NULL));
	scene_step (&sc, 20);
	falling = lrg_destructible_mesh_count_chunks (mesh, LRG_DESTRUCTION_CHUNK_FALLING);
	g_test_message ("falling before leaving: %u", falling);
	g_assert_cmpuint (falling, >, 0);
	g_assert_true (lrg_destructible_structure_remove_member (st, "wall"));
	g_assert_cmpuint (lrg_destructible_mesh_count_chunks (mesh, LRG_DESTRUCTION_CHUNK_FALLING), ==, falling);
	scene_step (&sc, 60);
	/* and a new wall can join the damaged floor */
	g_assert_true (lrg_destructible_structure_add_member (st, "wall", k.wall, k.concrete, k.m_wall, NULL));
	scene_step (&sc, 10);
	lrg_destruction_world_remove (sc.world, LRG_DESTRUCTIBLE (mesh));
	scene_clear (&sc);
	kit_clear (&k);
}

/* A member removed before the structure stands never stands, and the
 * default ground is the lowest of the members that do. */
static void
test_leave_before_standing (void)
{
	Kit                                 k;
	g_autoptr(LrgDestructibleStructure) st = lrg_destructible_structure_new ("house");
	LrgDestructibleMesh                *mesh;
	LrgStressSolver                    *s;
	guint                               ff;
	guint                               fn;
	guint                               wf;
	guint                               wn;
	guint                               i;
	guint                               anchored = 0;

	kit_init (&k);
	g_assert_true (lrg_destructible_structure_add_member (st, "floor", k.slab, k.concrete, k.m_slab, NULL));
	g_assert_true (lrg_destructible_structure_add_member (st, "wall", k.wall, k.concrete, k.m_wall, NULL));
	g_assert_true (lrg_destructible_structure_remove_member (st, "floor"));
	mesh = lrg_destructible_structure_get_mesh (st);
	g_assert_true (lrg_destructible_mesh_is_part_removed (mesh, 0));
	g_assert_true (lrg_destructible_mesh_prepare (mesh, NULL));
	s = lrg_destructible_mesh_get_stress_solver (mesh);
	g_assert_true (lrg_destructible_mesh_get_part_chunks (mesh, 0, &ff, &fn));
	g_assert_true (lrg_destructible_mesh_get_part_chunks (mesh, 1, &wf, &wn));
	for (i = ff; i < ff + fn; i++)
	{
		g_assert_cmpint (lrg_destructible_mesh_get_chunk_state (mesh, i), ==, LRG_DESTRUCTION_CHUNK_GONE);
		g_assert_true (lrg_stress_solver_is_node_removed (s, i));
	}
	/* the wall's foot is the ground now */
	for (i = wf; i < wf + wn; i++)
		anchored += lrg_stress_solver_is_node_anchored (s, i) ? 1 : 0;
	g_assert_cmpuint (anchored, >, 0);
	g_assert_cmpint (lrg_destructible_get_state (LRG_DESTRUCTIBLE (mesh)), ==, LRG_DESTRUCTIBLE_STATE_INTACT);
	kit_clear (&k);
}

/* grow_and_blast:
 * A structure grown member by member while standing, blasted; returns
 * its saved state. */
static LrgStateBuffer *
grow_and_blast (void)
{
	Kit                                 k;
	Scene                               sc;
	g_autoptr(LrgDestructibleStructure) st = lrg_destructible_structure_new ("grown");
	g_autoptr(LrgDamageEvent)           ev = NULL;
	const gdouble                       at[3] = { 1.0, 1.0, 0.3 };
	LrgStateBuffer                     *buf = lrg_state_buffer_new ();
	LrgDestructibleMesh                *mesh;

	kit_init (&k);
	scene_init (&sc);
	g_assert_true (lrg_destructible_structure_add_member (st, "floor", k.slab, k.concrete, k.m_slab, NULL));
	mesh = lrg_destructible_structure_get_mesh (st);
	g_object_set (mesh, "strength-scale", 0.05, NULL);
	g_assert_true (lrg_destruction_world_add (sc.world, LRG_DESTRUCTIBLE (mesh), NULL));
	scene_step (&sc, 5);
	g_assert_true (lrg_destructible_structure_add_member (st, "wall", k.wall, k.concrete, k.m_wall, NULL));
	scene_step (&sc, 5);
	g_assert_true (lrg_destructible_structure_add_member (st, "roof", k.roof, k.concrete, k.m_roof, NULL));
	scene_step (&sc, 5);
	ev = lrg_damage_event_new_explosion (at, 1.0, 6.0e6);
	g_assert_true (lrg_destruction_world_apply_damage (sc.world, ev, NULL));
	scene_step (&sc, 45);
	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (mesh), buf);
	lrg_destruction_world_remove (sc.world, LRG_DESTRUCTIBLE (mesh));
	scene_clear (&sc);
	kit_clear (&k);
	return buf;
}

/* Two structures grown the same way end the same, byte for byte. */
static void
test_grow_determinism (void)
{
	g_autoptr(LrgStateBuffer) a = grow_and_blast ();
	g_autoptr(LrgStateBuffer) b = grow_and_blast ();
	gsize                     na = 0;
	gsize                     nb = 0;
	const guint8             *da = lrg_state_buffer_get_data (a, &na);
	const guint8             *db = lrg_state_buffer_get_data (b, &nb);

	g_assert_cmpuint (na, ==, nb);
	g_assert_cmpmem (da, na, db, nb);
}

/* Component: an entity joining a standing structure bonds into it (same
 * mesh, one destructible in the world); the structure object answers for
 * the members, named by GUID or, without one, by entity name. A member
 * leaving takes its part out; what hung from it falls. */
static void
test_component_late_join (void)
{
	g_autoptr(LrgWorld3D)  world = lrg_world3d_new ();
	g_autoptr(LrgEntity3D) a = lrg_entity3d_new_with_name ("a");
	g_autoptr(LrgEntity3D) b = lrg_entity3d_new_with_name ("b");
	g_autoptr(LrgEntity3D) c = lrg_entity3d_new_with_name ("c");
	LrgEntity3D           *ents[3];
	LrgDestructibleMeshComponent *dcs[3];
	LrgDestructibleStructure     *st;
	LrgDestructibleMesh          *mesh;
	LrgStressSolver              *s;
	guint                  bonds;
	guint                  i;

	ents[0] = a;
	ents[1] = b;
	ents[2] = c;
	lrg_world3d_ensure_physics (world);
	for (i = 0; i < 3; i++)
	{
		LrgMeshRendererComponent *cube = lrg_mesh_renderer_component_new_primitive (LRG_PRIMITIVE_CUBE);

		dcs[i] = lrg_destructible_mesh_component_new ();
		g_object_set (dcs[i], "structure", "keep", "chunk-count", 4, "material", "stone", NULL);
		lrg_entity3d_set_position_xyz (ents[i], 0.0f, 0.5f + i, 0.0f);
		lrg_entity3d_add_component (ents[i], LRG_COMPONENT (cube));
		lrg_entity3d_add_component (ents[i], LRG_COMPONENT (dcs[i]));
		g_object_unref (cube);
		g_object_unref (dcs[i]);
	}
	g_assert_null (lrg_destructible_mesh_component_get_destructible_structure (dcs[0]));
	g_assert_null (lrg_destructible_mesh_component_get_member_name (dcs[0]));

	/* a and b stand together */
	lrg_world3d_add_entity (world, a);
	lrg_world3d_add_entity (world, b);
	for (i = 0; i < 4; i++)
		lrg_world3d_step (world, (gfloat) STEP);
	st = lrg_destructible_mesh_component_get_destructible_structure (dcs[0]);
	g_assert_nonnull (st);
	g_assert_true (st == lrg_destructible_mesh_component_get_destructible_structure (dcs[1]));
	g_assert_cmpstr (lrg_destructible_structure_get_id (st), ==, "keep");
	g_assert_true (lrg_destructible_structure_is_standing (st));
	mesh = lrg_destructible_structure_get_mesh (st);
	g_assert_true (mesh == lrg_destructible_mesh_component_get_destructible (dcs[0]));
	/* named by GUID; these entities have none, so by their names */
	g_assert_null (lrg_entity3d_get_guid (a));
	g_assert_cmpstr (lrg_destructible_mesh_component_get_member_name (dcs[0]), ==, "a");
	g_assert_cmpstr (lrg_destructible_structure_get_part_member (st, 1), ==, "b");
	s = lrg_destructible_mesh_get_stress_solver (mesh);
	bonds = lrg_stress_solver_get_bond_count (s);

	/* c joins the standing keep: the same mesh, bonded to b */
	lrg_world3d_add_entity (world, c);
	for (i = 0; i < 2; i++)
		lrg_world3d_step (world, (gfloat) STEP);
	g_assert_true (lrg_destructible_mesh_component_get_destructible (dcs[2]) == mesh);
	g_assert_cmpuint (lrg_destructible_mesh_component_get_part (dcs[2]), ==, 2);
	g_assert_cmpuint (lrg_destructible_structure_get_member_count (st), ==, 3);
	g_assert_true (lrg_destructible_structure_has_member (st, "c"));
	g_assert_cmpuint (lrg_destruction_world_get_count (lrg_world3d_get_destruction (world)), ==, 1);
	g_assert_cmpuint (lrg_stress_solver_get_bond_count (s), >,
	                  bonds + lrg_fracture_get_bond_count (lrg_destructible_mesh_get_part_fracture (mesh, 2)));
	for (i = 0; i < 30; i++)
		lrg_world3d_step (world, (gfloat) STEP);
	g_assert_cmpuint (lrg_destructible_mesh_count_chunks (mesh, LRG_DESTRUCTION_CHUNK_ATTACHED), ==,
	                  lrg_destructible_mesh_get_chunk_count (mesh));

	/* b leaves: c hung only from b, so it falls; a stands on */
	lrg_world3d_remove_entity (world, b);
	g_assert_cmpuint (lrg_destructible_structure_get_member_count (st), ==, 2);
	for (i = 0; i < 30; i++)
		lrg_world3d_step (world, (gfloat) STEP);
	g_assert_cmpuint (lrg_destructible_structure_count_member_chunks (st, "a",
	                                                                  LRG_DESTRUCTION_CHUNK_ATTACHED), >, 0);
	g_assert_cmpuint (lrg_destructible_structure_count_member_chunks (st, "c",
	                                                                  LRG_DESTRUCTION_CHUNK_ATTACHED), ==, 0);

	/* another entity named "a" joins: the name is taken, so it is named
	 * by its part */
	{
		g_autoptr(LrgEntity3D)        d = lrg_entity3d_new_with_name ("a");
		LrgMeshRendererComponent     *cube = lrg_mesh_renderer_component_new_primitive (LRG_PRIMITIVE_CUBE);
		LrgDestructibleMeshComponent *dd = lrg_destructible_mesh_component_new ();

		g_object_set (dd, "structure", "keep", "chunk-count", 4, NULL);
		lrg_entity3d_set_position_xyz (d, 10.0f, 0.5f, 0.0f);
		lrg_entity3d_add_component (d, LRG_COMPONENT (cube));
		lrg_entity3d_add_component (d, LRG_COMPONENT (dd));
		g_object_unref (cube);
		g_object_unref (dd);
		lrg_world3d_add_entity (world, d);
		lrg_world3d_step (world, (gfloat) STEP);
		g_assert_cmpstr (lrg_destructible_mesh_component_get_member_name (dd), ==, "member-3");
		g_assert_cmpuint (lrg_destructible_structure_get_member_part (st, "member-3"), ==, 3);
	}
}

/* on_removed_drop_other:
 * A game handler that despawns another member when one leaves. */
static void
on_removed_drop_other (LrgDestructibleStructure *st,
                       const gchar              *name,
                       guint                     part,
                       gpointer                  data)
{
	gpointer *pair = data;

	if (pair[1] != NULL)
	{
		LrgEntity3D *other = pair[1];

		pair[1] = NULL;
		lrg_world3d_remove_entity (LRG_WORLD3D (pair[0]), other);
	}
}

/* add_cube_member:
 * An entity at @y with a cube and a destructible-mesh3d of @structure. */
static LrgDestructibleMeshComponent *
add_cube_member (LrgWorld3D  *world,
                 LrgEntity3D *e,
                 const gchar *structure,
                 gfloat       y)
{
	LrgMeshRendererComponent     *cube = lrg_mesh_renderer_component_new_primitive (LRG_PRIMITIVE_CUBE);
	LrgDestructibleMeshComponent *d = lrg_destructible_mesh_component_new ();

	g_object_set (d, "structure", structure, "chunk-count", 4, NULL);
	lrg_entity3d_set_position_xyz (e, 0.0f, y, 0.0f);
	lrg_entity3d_add_component (e, LRG_COMPONENT (cube));
	lrg_entity3d_add_component (e, LRG_COMPONENT (d));
	g_object_unref (cube);
	g_object_unref (d);
	lrg_world3d_add_entity (world, e);
	return d;
}

/* Component: a handler on member-removed that despawns the other
 * member while the first is leaving (the structure record goes away
 * under the outer leave): no use after free, and the structure leaves
 * the world. */
static void
test_component_reentrant_leave (void)
{
	g_autoptr(LrgWorld3D)         world = lrg_world3d_new ();
	g_autoptr(LrgEntity3D)        a = lrg_entity3d_new_with_name ("a");
	g_autoptr(LrgEntity3D)        b = lrg_entity3d_new_with_name ("b");
	LrgDestructibleMeshComponent *da;
	LrgDestructibleMeshComponent *db;
	gpointer                      pair[2];
	guint                         i;

	lrg_world3d_ensure_physics (world);
	da = add_cube_member (world, a, "hut", 0.5f);
	db = add_cube_member (world, b, "hut", 1.5f);
	for (i = 0; i < 3; i++)
		lrg_world3d_step (world, (gfloat) STEP);
	g_assert_nonnull (lrg_destructible_mesh_component_get_destructible_structure (da));
	pair[0] = world;
	pair[1] = b;
	g_signal_connect (lrg_destructible_mesh_component_get_destructible_structure (da), "member-removed",
	                  G_CALLBACK (on_removed_drop_other), pair);
	lrg_world3d_remove_entity (world, a);
	g_assert_null (pair[1]);
	g_assert_null (lrg_destructible_mesh_component_get_destructible (da));
	g_assert_null (lrg_destructible_mesh_component_get_destructible (db));
	g_assert_cmpuint (lrg_destruction_world_get_count (lrg_world3d_get_destruction (world)), ==, 0);
	lrg_world3d_step (world, (gfloat) STEP);
}

/* Component: a join refused for a member name in use (two entities with
 * one GUID) changes nothing: the structure keeps its ground anchor and
 * strength, and stands with the first member only. */
static void
test_component_refused_join (void)
{
	g_autoptr(LrgWorld3D)         world = lrg_world3d_new ();
	g_autoptr(LrgEntity3D)        a = lrg_entity3d_new_with_name ("a");
	g_autoptr(LrgEntity3D)        b = lrg_entity3d_new_with_name ("b");
	LrgDestructibleMeshComponent *da;
	LrgDestructibleMeshComponent *db;
	g_autoptr(GError)             error = NULL;
	LrgDestructibleMesh          *mesh;
	LrgStressSolver              *s;
	gdouble                       scale = 0.0;
	guint                         anchored = 0;
	guint                         i;

	lrg_world3d_ensure_physics (world);
	g_assert_true (lrg_entity3d_set_guid (a, "same-guid"));
	g_assert_true (lrg_entity3d_set_guid (b, "same-guid"));
	da = add_cube_member (world, a, "shed", 0.5f);
	g_assert_true (lrg_destructible_mesh_component_join (da, &error));
	g_assert_no_error (error);
	g_assert_cmpstr (lrg_destructible_mesh_component_get_member_name (da), ==, "same-guid");
	db = lrg_destructible_mesh_component_new ();
	g_object_set (db, "structure", "shed", "chunk-count", 4, "strength-scale", 0.01,
	              "anchors", "-0.5 -0.5 -0.5 0.5 0.5 0.5", NULL);
	{
		LrgMeshRendererComponent *cube = lrg_mesh_renderer_component_new_primitive (LRG_PRIMITIVE_CUBE);

		lrg_entity3d_set_position_xyz (b, 0.0f, 5.0f, 0.0f);
		lrg_entity3d_add_component (b, LRG_COMPONENT (cube));
		lrg_entity3d_add_component (b, LRG_COMPONENT (db));
		g_object_unref (cube);
		g_object_unref (db);
		/* the world warns about the clash; the structure must refuse it */
		g_test_expect_message ("Libregnum-World3D", G_LOG_LEVEL_WARNING, "Duplicate entity GUID*");
		lrg_world3d_add_entity (world, b);
		g_test_assert_expected_messages ();
	}
	g_assert_false (lrg_destructible_mesh_component_join (db, &error));
	g_assert_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_DUPLICATE);
	g_assert_null (lrg_destructible_mesh_component_get_destructible (db));

	for (i = 0; i < 3; i++)
		lrg_world3d_step (world, (gfloat) STEP);
	mesh = lrg_destructible_mesh_component_get_destructible (da);
	g_assert_nonnull (mesh);
	g_assert_cmpuint (lrg_destructible_mesh_get_part_count (mesh), ==, 1);
	g_object_get (mesh, "strength-scale", &scale, NULL);
	g_assert_cmpfloat (scale, ==, 1.0);
	/* the ground anchor is still on: a's bottom chunks hold */
	s = lrg_destructible_mesh_get_stress_solver (mesh);
	for (i = 0; i < lrg_stress_solver_get_node_count (s); i++)
		anchored += lrg_stress_solver_is_node_anchored (s, i) ? 1 : 0;
	g_assert_cmpuint (anchored, >, 0);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/destructible-structure/members", test_members);
	g_test_add_func ("/destructible-structure/late-join", test_late_join);
	g_test_add_func ("/destructible-structure/late-anchor", test_late_anchor);
	g_test_add_func ("/destructible-structure/leave", test_leave);
	g_test_add_func ("/destructible-structure/leave-while-falling", test_leave_while_falling);
	g_test_add_func ("/destructible-structure/leave-before-standing", test_leave_before_standing);
	g_test_add_func ("/destructible-structure/grow-determinism", test_grow_determinism);
	g_test_add_func ("/destructible-structure/component-late-join", test_component_late_join);
	g_test_add_func ("/destructible-structure/component-reentrant-leave", test_component_reentrant_leave);
	g_test_add_func ("/destructible-structure/component-refused-join", test_component_refused_join);
	return g_test_run ();
}
