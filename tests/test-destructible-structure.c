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
 *
 * 0.17: one member restored in place (undamaged, damaged, partly and
 * fully fallen; bonded like a member joining at that moment; the other
 * members untouched; an ordinary state for save, load and rollback; two
 * peers equal; refusals), the per-member state and integrity, and
 * member-state-changed (order, never inside damage or a step).
 *
 * 0.18.1: the repairs leave the bytes 0.18.0's left (which rewrote the
 * stress solver's saved state; now the solver is asked), a repair in a
 * 2000-chunk structure timed, and the destructible-mesh3d component
 * reporting its member's state changes (a level's two-entity structure:
 * once, in the fixed step after the damage, once per structure per step,
 * entities leaving mid-run, two worlds equal).
 */

#include <glib.h>
#include <math.h>
#include <stdio.h>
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

/* ==========================================================================
 * Restoring one member in place (0.17): lrg_destructible_mesh_restore_part(),
 * lrg_destructible_structure_restore_member(), the per-member state and
 * integrity, member-state-changed.
 * ========================================================================== */

/* A house of the kit, standing in a scene. */
typedef struct
{
	Kit                       k;
	Scene                     sc;
	LrgDestructibleStructure *st;
	LrgDestructibleMesh      *mesh;
} House;

static void
house_init (House   *h,
            gdouble  strength_scale)
{
	kit_init (&h->k);
	scene_init (&h->sc);
	h->st = lrg_destructible_structure_new ("house");
	g_assert_true (lrg_destructible_structure_add_member (h->st, "floor", h->k.slab, h->k.concrete, h->k.m_slab, NULL));
	g_assert_true (lrg_destructible_structure_add_member (h->st, "wall", h->k.wall, h->k.concrete, h->k.m_wall, NULL));
	g_assert_true (lrg_destructible_structure_add_member (h->st, "roof", h->k.roof, h->k.concrete, h->k.m_roof, NULL));
	h->mesh = lrg_destructible_structure_get_mesh (h->st);
	g_object_set (h->mesh, "strength-scale", strength_scale, NULL);
	g_assert_true (lrg_destruction_world_add (h->sc.world, LRG_DESTRUCTIBLE (h->mesh), NULL));
	scene_step (&h->sc, 20);
}

static void
house_clear (House *h)
{
	lrg_destruction_world_remove (h->sc.world, LRG_DESTRUCTIBLE (h->mesh));
	g_clear_object (&h->st);
	scene_clear (&h->sc);
	kit_clear (&h->k);
}

static void
house_blast (House   *h,
             gdouble  x,
             gdouble  y,
             gdouble  z,
             gdouble  radius,
             gdouble  energy)
{
	gdouble                   at[3];
	g_autoptr(LrgDamageEvent) ev = NULL;

	at[0] = x;
	at[1] = y;
	at[2] = z;
	ev = lrg_damage_event_new_explosion (at, radius, energy);
	g_assert_true (lrg_destruction_world_apply_damage (h->sc.world, ev, NULL));
}

/* The three ways the wall is brought down in these tests. */
static void
house_damage_wall (House *h)
{
	/* real strengths: nine of the wall's twelve chunks are shot away,
	 * nothing has fallen yet */
	house_blast (h, 0.0, 1.9, 0.3, 0.8, 2.0e6);
}

static void
house_drop_part_of_wall (House *h)
{
	/* the same shot, then time: what is left of the wall's top falls
	 * in one cluster with the roof on it */
	house_damage_wall (h);
	scene_step (&h->sc, 30);
}

/* part_range:
 * The chunks of a member. */
static void
part_range (House       *h,
            const gchar *name,
            guint       *first,
            guint       *count)
{
	guint part = lrg_destructible_structure_get_member_part (h->st, name);

	g_assert_cmpuint (part, !=, LRG_STRESS_SOLVER_NONE);
	g_assert_true (lrg_destructible_mesh_get_part_chunks (h->mesh, part, first, count));
}

/* picture_of:
 * Everything the public API tells about the chunks @first .. @first +
 * @count - 1 and about the nodes and bonds of the stress graph that do
 * not touch the chunks @skip_first .. @skip_first + @skip_count - 1, as
 * bytes: two pictures are equal when nothing of it changed. */
static GByteArray *
picture_of (LrgDestructibleMesh *mesh,
            guint                first,
            guint                count,
            guint                skip_first,
            guint                skip_count)
{
	LrgStressSolver *s = lrg_destructible_mesh_get_stress_solver (mesh);
	GByteArray      *out = g_byte_array_new ();
	guint            i;

	for (i = first; i < first + count; i++)
	{
		guint8   state = (guint8) lrg_destructible_mesh_get_chunk_state (mesh, i);
		gdouble  health[2] = { 0.0, 0.0 };
		gfloat   m[16];
		guint    body = 0;
		guint8   has_body = lrg_destructible_mesh_get_chunk_body (mesh, i, &body) ? 1 : 0;
		gdouble  x[3] = { 0.0, 0.0, 0.0 };
		guint8   flags = (guint8) ((lrg_stress_solver_is_node_removed (s, i) ? 1 : 0) |
		                           (lrg_stress_solver_is_node_anchored (s, i) ? 2 : 0));

		memset (m, 0, sizeof (m));
		health[0] = lrg_destructible_mesh_get_chunk_health (mesh, i, &health[1]);
		lrg_destructible_mesh_get_chunk_matrix (mesh, i, m);
		lrg_stress_solver_get_node_position (s, i, x);
		g_byte_array_append (out, &state, 1);
		g_byte_array_append (out, (const guint8 *) health, sizeof (health));
		g_byte_array_append (out, (const guint8 *) m, sizeof (m));
		g_byte_array_append (out, &has_body, 1);
		g_byte_array_append (out, (const guint8 *) &body, sizeof (body));
		g_byte_array_append (out, (const guint8 *) x, sizeof (x));
		g_byte_array_append (out, &flags, 1);
	}
	for (i = 0; i < lrg_stress_solver_get_bond_count (s); i++)
	{
		guint   a = 0;
		guint   b = 0;
		gdouble v[13];
		guint8  broken = lrg_stress_solver_is_bond_broken (s, i) ? 1 : 0;

		g_assert_true (lrg_stress_solver_get_bond_nodes (s, i, &a, &b));
		if ((a >= skip_first && a < skip_first + skip_count) || (b >= skip_first && b < skip_first + skip_count))
			continue;
		memset (v, 0, sizeof (v));
		lrg_stress_solver_get_bond_frame (s, i, v, v + 3, v + 6);
		lrg_stress_solver_get_bond_force (s, i, v + 7, v + 10);
		g_byte_array_append (out, &broken, 1);
		g_byte_array_append (out, (const guint8 *) v, sizeof (v));
	}
	return out;
}

/* live_bonds_of:
 * The whole (unbroken) bonds that end at a chunk of @first .. @first +
 * @count - 1, as sorted strings: each end named by its index inside the
 * range ("p3") or its chunk index outside it ("c17"), then the bond's
 * area and where it is. A part restored in place and a new part joined
 * at the same place give the same list when they are bonded alike. */
static GPtrArray *
live_bonds_of (LrgDestructibleMesh *mesh,
               guint                first,
               guint                count)
{
	LrgStressSolver *s = lrg_destructible_mesh_get_stress_solver (mesh);
	GPtrArray       *out = g_ptr_array_new_with_free_func (g_free);
	guint            i;

	for (i = 0; i < lrg_stress_solver_get_bond_count (s); i++)
	{
		g_autofree gchar *ea = NULL;
		g_autofree gchar *eb = NULL;
		guint             a = 0;
		guint             b = 0;
		gboolean          a_in;
		gboolean          b_in;
		gdouble           c[3];
		gdouble           area = 0.0;
		gdouble           force[3];
		gdouble           moment[3];

		g_assert_true (lrg_stress_solver_get_bond_nodes (s, i, &a, &b));
		a_in = a >= first && a < first + count;
		b_in = b >= first && b < first + count;
		if ((!a_in && !b_in) || lrg_stress_solver_is_bond_broken (s, i))
			continue;
		ea = a_in ? g_strdup_printf ("p%04u", a - first) : g_strdup_printf ("c%04u", a);
		eb = b_in ? g_strdup_printf ("p%04u", b - first) : g_strdup_printf ("c%04u", b);
		g_assert_true (lrg_stress_solver_get_bond_frame (s, i, c, NULL, &area));
		/* a bond made or mended this moment carries nothing yet */
		g_assert_true (lrg_stress_solver_get_bond_force (s, i, force, moment));
		g_assert_cmpfloat (force[0], ==, 0.0);
		g_assert_cmpfloat (force[1], ==, 0.0);
		g_assert_cmpfloat (force[2], ==, 0.0);
		g_assert_cmpfloat (moment[0], ==, 0.0);
		g_ptr_array_add (out, g_strdup_printf ("%s %s %.6f @ %.5f %.5f %.5f", strcmp (ea, eb) < 0 ? ea : eb,
		                                       strcmp (ea, eb) < 0 ? eb : ea, area, c[0], c[1], c[2]));
	}
	g_ptr_array_sort_values (out, (GCompareFunc) g_strcmp0);
	return out;
}

/* expect_integrity:
 * A member's integrity, worked out here from its chunks: the health of
 * the attached ones over the full health of all. */
static gdouble
expect_integrity (House       *h,
                  const gchar *name)
{
	guint   first;
	guint   count;
	guint   i;
	gdouble have = 0.0;
	gdouble whole = 0.0;

	part_range (h, name, &first, &count);
	for (i = first; i < first + count; i++)
	{
		gdouble full = 0.0;
		gdouble health = lrg_destructible_mesh_get_chunk_health (h->mesh, i, &full);

		whole += full;
		if (lrg_destructible_mesh_get_chunk_state (h->mesh, i) == LRG_DESTRUCTION_CHUNK_ATTACHED)
			have += CLAMP (health, 0.0, full);
	}
	return have / whole;
}

/* assert_member_whole:
 * Every chunk of the member stands at its rest place with full health
 * and a static body, and its node is in the graph. */
static void
assert_member_whole (House       *h,
                     const gchar *name)
{
	LrgStressSolver *s = lrg_destructible_mesh_get_stress_solver (h->mesh);
	guint            part = lrg_destructible_structure_get_member_part (h->st, name);
	guint            first;
	guint            count;
	guint            i;

	part_range (h, name, &first, &count);
	for (i = first; i < first + count; i++)
	{
		gdouble full = 0.0;
		gfloat  m[16];
		gfloat  com[3];
		guint   body = 0;
		LrgDynamicsBodyKind type = LRG_DYNAMICS_BODY_DYNAMIC;

		g_assert_cmpint (lrg_destructible_mesh_get_chunk_state (h->mesh, i), ==, LRG_DESTRUCTION_CHUNK_ATTACHED);
		g_assert_cmpfloat (lrg_destructible_mesh_get_chunk_health (h->mesh, i, &full), ==, full);
		g_assert_false (lrg_stress_solver_is_node_removed (s, i));
		g_assert_true (lrg_destructible_mesh_get_chunk_body (h->mesh, i, &body));
		g_assert_true (lrg_dynamics_world_get_body_kind (h->sc.dyn, body, &type, NULL));
		g_assert_cmpint (type, ==, LRG_DYNAMICS_BODY_STATIC);
		/* at rest: the part's matrix moved to the chunk's centre */
		g_assert_true (lrg_destructible_mesh_get_chunk_matrix (h->mesh, i, m));
		lrg_fracture_chunk_get_center_of_mass (lrg_destructible_mesh_get_chunk (h->mesh, i, NULL), com);
		g_assert_cmpfloat_with_epsilon (m[13], com[1] + (g_str_equal (name, "wall") ? h->k.m_wall[13]
		                                                 : g_str_equal (name, "roof") ? h->k.m_roof[13]
		                                                 : h->k.m_slab[13]), 1.0e-4);
	}
	g_assert_cmpuint (lrg_destructible_structure_count_member_chunks (h->st, name, LRG_DESTRUCTION_CHUNK_ATTACHED), ==,
	                  count);
	g_assert_cmpfloat (lrg_destructible_structure_get_member_integrity (h->st, name), ==, 1.0);
	g_assert_cmpint (lrg_destructible_structure_get_member_state (h->st, name), ==, LRG_DESTRUCTIBLE_STATE_INTACT);
	g_assert_false (lrg_destructible_mesh_is_part_removed (h->mesh, part));
}

/* state_bytes / state_load:
 * The saved state of a mesh or of a destruction world. */
static GBytes *
state_bytes (gpointer stateful)
{
	g_autoptr(LrgStateBuffer) buf = lrg_state_buffer_new ();

	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (stateful), buf);
	return lrg_state_buffer_to_bytes (buf);
}

static gboolean
state_load (gpointer   stateful,
            GBytes    *bytes,
            GError   **error)
{
	g_autoptr(LrgStateBuffer) buf = lrg_state_buffer_new_from_bytes (bytes);

	return lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (stateful), buf, error);
}

/* An undamaged member: restoring it changes no chunk, no part, no
 * bond's being; the structure stands as before. */
static void
test_restore_undamaged (void)
{
	House                h;
	g_autoptr(GError)    error = NULL;
	g_autoptr(GPtrArray) before = NULL;
	g_autoptr(GPtrArray) after = NULL;
	guint                parts;
	guint                chunks;
	guint                bonds;
	guint                whole;
	guint                pieces;
	guint                i;

	house_init (&h, 1.0);
	parts = lrg_destructible_mesh_get_part_count (h.mesh);
	chunks = lrg_destructible_mesh_get_chunk_count (h.mesh);
	bonds = lrg_stress_solver_get_bond_count (lrg_destructible_mesh_get_stress_solver (h.mesh));
	whole = lrg_stress_solver_get_unbroken_count (lrg_destructible_mesh_get_stress_solver (h.mesh));
	pieces = lrg_debris_manager_get_piece_count (lrg_destruction_world_get_debris_manager (h.sc.world));
	before = bond_pairs (h.mesh);

	g_assert_true (lrg_destructible_structure_restore_member (h.st, "wall", &error));
	g_assert_no_error (error);
	g_assert_cmpuint (lrg_destructible_mesh_get_part_count (h.mesh), ==, parts);
	g_assert_cmpuint (lrg_destructible_mesh_get_chunk_count (h.mesh), ==, chunks);
	g_assert_cmpuint (lrg_stress_solver_get_bond_count (lrg_destructible_mesh_get_stress_solver (h.mesh)), ==, bonds);
	/* bonds of the wall that gave under load while it settled are
	 * whole again (a wall joining now would have them whole); no other
	 * bond changed */
	g_assert_cmpuint (lrg_stress_solver_get_unbroken_count (lrg_destructible_mesh_get_stress_solver (h.mesh)), >=,
	                  whole);
	g_assert_cmpuint (lrg_debris_manager_get_piece_count (lrg_destruction_world_get_debris_manager (h.sc.world)), ==,
	                  pieces);
	after = bond_pairs (h.mesh);
	g_assert_cmpuint (before->len, ==, after->len);
	for (i = 0; i < before->len; i++)
		g_assert_cmpstr (g_ptr_array_index (before, i), ==, g_ptr_array_index (after, i));
	assert_member_whole (&h, "floor");
	assert_member_whole (&h, "wall");
	assert_member_whole (&h, "roof");
	g_assert_cmpint (lrg_destructible_get_state (LRG_DESTRUCTIBLE (h.mesh)), ==, LRG_DESTRUCTIBLE_STATE_INTACT);

	/* it settles again and stands; nothing to report */
	scene_step (&h.sc, 60);
	g_assert_cmpuint (lrg_destructible_mesh_count_chunks (h.mesh, LRG_DESTRUCTION_CHUNK_ATTACHED), ==, chunks);
	g_assert_cmpuint (lrg_destructible_structure_update (h.st), ==, 0);
	house_clear (&h);
}

/* A damaged member (chunks shot away, the rest worn): whole again in
 * place, no new part, and nothing of the other members has changed. */
static void
test_restore_damaged (void)
{
	House                 h;
	g_autoptr(GError)     error = NULL;
	g_autoptr(GByteArray) floor_before = NULL;
	g_autoptr(GByteArray) floor_after = NULL;
	g_autoptr(GByteArray) roof_before = NULL;
	g_autoptr(GByteArray) roof_after = NULL;
	guint                 wf;
	guint                 wn;
	guint                 ff;
	guint                 fn;
	guint                 rf;
	guint                 rn;
	guint                 parts;
	guint                 chunks;
	guint                 bonds;
	guint                 revision_wall;
	guint                 revision_floor;
	LrgDestructibleState  overall;

	house_init (&h, 1.0);
	part_range (&h, "floor", &ff, &fn);
	part_range (&h, "wall", &wf, &wn);
	part_range (&h, "roof", &rf, &rn);
	house_damage_wall (&h);
	g_assert_cmpuint (lrg_destructible_structure_count_member_chunks (h.st, "wall", LRG_DESTRUCTION_CHUNK_GONE), >, 0);
	g_assert_cmpuint (lrg_destructible_structure_count_member_chunks (h.st, "wall", LRG_DESTRUCTION_CHUNK_ATTACHED), >,
	                  0);
	g_assert_cmpint (lrg_destructible_structure_get_member_state (h.st, "wall"), ==, LRG_DESTRUCTIBLE_STATE_BROKEN);
	g_assert_cmpfloat (lrg_destructible_structure_get_member_integrity (h.st, "wall"), <, 1.0);
	g_assert_cmpfloat (lrg_destructible_structure_get_member_integrity (h.st, "wall"), ==,
	                   expect_integrity (&h, "wall"));

	parts = lrg_destructible_mesh_get_part_count (h.mesh);
	chunks = lrg_destructible_mesh_get_chunk_count (h.mesh);
	bonds = lrg_stress_solver_get_bond_count (lrg_destructible_mesh_get_stress_solver (h.mesh));
	floor_before = picture_of (h.mesh, ff, fn, wf, wn);
	roof_before = picture_of (h.mesh, rf, rn, wf, wn);
	revision_wall = lrg_destructible_mesh_get_part_revision (h.mesh, 1);
	revision_floor = lrg_destructible_mesh_get_part_revision (h.mesh, 0);
	overall = lrg_destructible_get_state (LRG_DESTRUCTIBLE (h.mesh));
	g_assert_cmpint (overall, ==, LRG_DESTRUCTIBLE_STATE_BROKEN);

	g_assert_true (lrg_destructible_structure_restore_member (h.st, "wall", &error));
	g_assert_no_error (error);

	/* the same parts, chunks and graph; the wall whole */
	g_assert_cmpuint (lrg_destructible_mesh_get_part_count (h.mesh), ==, parts);
	g_assert_cmpuint (lrg_destructible_mesh_get_chunk_count (h.mesh), ==, chunks);
	g_assert_cmpuint (lrg_stress_solver_get_bond_count (lrg_destructible_mesh_get_stress_solver (h.mesh)), ==, bonds);
	g_assert_cmpuint (lrg_destructible_structure_get_member_part (h.st, "wall"), ==, 1);
	g_assert_cmpuint (lrg_destructible_structure_get_member_count (h.st), ==, 3);
	assert_member_whole (&h, "wall");
	g_assert_cmpuint (lrg_destructible_mesh_get_shard_count (h.mesh), ==, 0);
	g_assert_cmpuint (lrg_debris_manager_get_piece_count (lrg_destruction_world_get_debris_manager (h.sc.world)), ==,
	                  0);
	/* the part's revision moved, the others' did not */
	g_assert_cmpuint (lrg_destructible_mesh_get_part_revision (h.mesh, 1), !=, revision_wall);
	g_assert_cmpuint (lrg_destructible_mesh_get_part_revision (h.mesh, 0), ==, revision_floor);
	g_assert_cmpuint (lrg_destructible_mesh_get_part_revision (h.mesh, 99), ==, 0);

	/* floor and roof: byte for byte what they were, with every bond
	 * that does not end at the wall */
	floor_after = picture_of (h.mesh, ff, fn, wf, wn);
	roof_after = picture_of (h.mesh, rf, rn, wf, wn);
	g_assert_cmpmem (floor_before->data, floor_before->len, floor_after->data, floor_after->len);
	g_assert_cmpmem (roof_before->data, roof_before->len, roof_after->data, roof_after->len);

	/* the overall state follows */
	g_assert_cmpint (lrg_destructible_get_state (LRG_DESTRUCTIBLE (h.mesh)), ==, LRG_DESTRUCTIBLE_STATE_INTACT);

	/* and it stands */
	scene_step (&h.sc, 90);
	assert_member_whole (&h, "wall");
	assert_member_whole (&h, "roof");
	assert_member_whole (&h, "floor");
	house_clear (&h);
}

/* A member part of which fell in a cluster shared with another member:
 * its own chunks stand again and its debris is gone; the other member's
 * chunks keep falling where they were. */
static void
test_restore_partly_fallen (void)
{
	House                 h;
	g_autoptr(GError)     error = NULL;
	g_autoptr(GByteArray) floor_before = NULL;
	g_autoptr(GByteArray) floor_after = NULL;
	g_autofree gfloat    *roof_at = NULL;
	guint                 wf;
	guint                 wn;
	guint                 ff;
	guint                 fn;
	guint                 rf;
	guint                 rn;
	guint                 parts;
	guint                 bonds;
	guint                 i;
	guint                 k;

	house_init (&h, 1.0);
	part_range (&h, "floor", &ff, &fn);
	part_range (&h, "wall", &wf, &wn);
	part_range (&h, "roof", &rf, &rn);
	house_drop_part_of_wall (&h);
	g_assert_cmpuint (lrg_destructible_structure_count_member_chunks (h.st, "wall", LRG_DESTRUCTION_CHUNK_FALLING), >,
	                  0);
	g_assert_cmpuint (lrg_destructible_structure_count_member_chunks (h.st, "roof", LRG_DESTRUCTION_CHUNK_FALLING), ==,
	                  rn);
	/* one cluster holds the wall's top and the roof */
	g_assert_cmpuint (lrg_destructible_mesh_get_cluster_count (h.mesh), ==, 1);
	g_assert_cmpint (lrg_destructible_structure_get_member_state (h.st, "roof"), ==, LRG_DESTRUCTIBLE_STATE_DESTROYED);
	g_assert_cmpfloat (lrg_destructible_structure_get_member_integrity (h.st, "roof"), ==, 0.0);

	parts = lrg_destructible_mesh_get_part_count (h.mesh);
	bonds = lrg_stress_solver_get_bond_count (lrg_destructible_mesh_get_stress_solver (h.mesh));
	floor_before = picture_of (h.mesh, ff, fn, wf, wn);
	roof_at = g_new0 (gfloat, 16 * rn);
	for (i = 0; i < rn; i++)
		g_assert_true (lrg_destructible_mesh_get_chunk_matrix (h.mesh, rf + i, roof_at + 16 * i));

	g_assert_true (lrg_destructible_structure_restore_member (h.st, "wall", &error));
	g_assert_no_error (error);
	g_assert_cmpuint (lrg_destructible_mesh_get_part_count (h.mesh), ==, parts);
	g_assert_cmpuint (lrg_stress_solver_get_bond_count (lrg_destructible_mesh_get_stress_solver (h.mesh)), ==, bonds);
	assert_member_whole (&h, "wall");

	/* the floor: untouched byte for byte */
	floor_after = picture_of (h.mesh, ff, fn, wf, wn);
	g_assert_cmpmem (floor_before->data, floor_before->len, floor_after->data, floor_after->len);

	/* the roof: still falling, each chunk where it was (the cluster
	 * was formed again without the wall's chunks), on a dynamic body,
	 * not bonded to the wall that stands again */
	g_assert_cmpuint (lrg_destructible_structure_count_member_chunks (h.st, "roof", LRG_DESTRUCTION_CHUNK_FALLING), ==,
	                  rn);
	g_assert_cmpuint (lrg_destructible_mesh_get_cluster_count (h.mesh), ==, 1);
	for (i = 0; i < rn; i++)
	{
		gfloat              m[16];
		guint               body = 0;
		LrgDynamicsBodyKind type = LRG_DYNAMICS_BODY_STATIC;

		g_assert_true (lrg_destructible_mesh_get_chunk_matrix (h.mesh, rf + i, m));
		for (k = 0; k < 16; k++)
			g_assert_cmpfloat_with_epsilon (m[k], roof_at[16 * i + k], 1.0e-4);
		g_assert_true (lrg_destructible_mesh_get_chunk_body (h.mesh, rf + i, &body));
		g_assert_true (lrg_dynamics_world_get_body_kind (h.sc.dyn, body, &type, NULL));
		g_assert_cmpint (type, ==, LRG_DYNAMICS_BODY_DYNAMIC);
	}
	{
		LrgStressSolver *s = lrg_destructible_mesh_get_stress_solver (h.mesh);

		for (i = 0; i < lrg_stress_solver_get_bond_count (s); i++)
		{
			guint a = 0;
			guint b = 0;

			lrg_stress_solver_get_bond_nodes (s, i, &a, &b);
			if (((a >= wf && a < wf + wn) && (b >= rf && b < rf + rn)) ||
			    ((b >= wf && b < wf + wn) && (a >= rf && a < rf + rn)))
				g_assert_true (lrg_stress_solver_is_bond_broken (s, i));
		}
	}
	/* the debris manager holds the roof's one cluster and nothing of
	 * the wall */
	g_assert_cmpuint (lrg_debris_manager_get_piece_count (lrg_destruction_world_get_debris_manager (h.sc.world)), ==,
	                  1);
	g_assert_cmpuint (lrg_destructible_mesh_get_shard_count (h.mesh), ==, 0);

	/* the simulation goes on: the roof comes down on the wall, nothing
	 * of the wall is debris unless the roof breaks it */
	scene_step (&h.sc, 120);
	g_assert_cmpuint (lrg_destructible_structure_count_member_chunks (h.st, "wall", LRG_DESTRUCTION_CHUNK_ATTACHED), ==,
	                  wn);
	house_clear (&h);
}

/* A member none of whose chunks stands: destroyed, integrity 0; the
 * restore gives all of it back, bonded to what is left of the floor. */
static void
test_restore_fully_fallen (void)
{
	House             h;
	g_autoptr(GError) error = NULL;
	guint             wf;
	guint             wn;
	guint             floor_standing;
	guint             parts;

	house_init (&h, 0.05);
	part_range (&h, "wall", &wf, &wn);
	house_blast (&h, 1.0, 1.0, 0.3, 1.0, 6.0e6);
	scene_step (&h.sc, 45);
	g_assert_cmpuint (lrg_destructible_structure_count_member_chunks (h.st, "wall", LRG_DESTRUCTION_CHUNK_ATTACHED), ==,
	                  0);
	g_assert_cmpuint (lrg_destructible_structure_count_member_chunks (h.st, "wall", LRG_DESTRUCTION_CHUNK_FALLING), >,
	                  0);
	g_assert_cmpuint (lrg_destructible_structure_count_member_chunks (h.st, "wall", LRG_DESTRUCTION_CHUNK_GONE), >, 0);
	g_assert_cmpint (lrg_destructible_structure_get_member_state (h.st, "wall"), ==, LRG_DESTRUCTIBLE_STATE_DESTROYED);
	g_assert_cmpfloat (lrg_destructible_structure_get_member_integrity (h.st, "wall"), ==, 0.0);
	floor_standing = lrg_destructible_structure_count_member_chunks (h.st, "floor", LRG_DESTRUCTION_CHUNK_ATTACHED);
	g_assert_cmpuint (floor_standing, >, 0);
	g_assert_cmpuint (floor_standing, <, lrg_fracture_get_chunk_count (h.k.slab));
	parts = lrg_destructible_mesh_get_part_count (h.mesh);

	g_assert_true (lrg_destructible_structure_restore_member (h.st, "wall", &error));
	g_assert_no_error (error);
	g_assert_cmpuint (lrg_destructible_mesh_get_part_count (h.mesh), ==, parts);
	assert_member_whole (&h, "wall");
	/* the floor's damage is still there */
	g_assert_cmpuint (lrg_destructible_structure_count_member_chunks (h.st, "floor", LRG_DESTRUCTION_CHUNK_ATTACHED), ==,
	                  floor_standing);
	g_assert_cmpint (lrg_destructible_structure_get_member_state (h.st, "floor"), ==, LRG_DESTRUCTIBLE_STATE_BROKEN);
	{
		/* bonded to floor chunks that stand, to none that are gone */
		LrgStressSolver *s = lrg_destructible_mesh_get_stress_solver (h.mesh);
		guint            to_standing = 0;
		guint            i;

		for (i = 0; i < lrg_stress_solver_get_bond_count (s); i++)
		{
			guint a = 0;
			guint b = 0;
			guint other;

			lrg_stress_solver_get_bond_nodes (s, i, &a, &b);
			if ((a >= wf && a < wf + wn) == (b >= wf && b < wf + wn))
				continue;
			other = (a >= wf && a < wf + wn) ? b : a;
			if (lrg_destructible_mesh_get_chunk_state (h.mesh, other) == LRG_DESTRUCTION_CHUNK_ATTACHED)
			{
				g_assert_false (lrg_stress_solver_is_bond_broken (s, i));
				to_standing++;
			}
			else
				g_assert_true (lrg_stress_solver_is_bond_broken (s, i));
		}
		g_assert_cmpuint (to_standing, >, 0);
	}
	/* restoring the floor too gives the house its foot back */
	g_assert_true (lrg_destructible_structure_restore_member (h.st, "floor", &error));
	assert_member_whole (&h, "floor");
	g_object_set (h.mesh, "strength-scale", 1.0, NULL);
	/* (debris still lying about may scratch it: only that it stands) */
	scene_step (&h.sc, 60);
	g_assert_cmpuint (lrg_destructible_structure_count_member_chunks (h.st, "floor", LRG_DESTRUCTION_CHUNK_ATTACHED), ==,
	                  lrg_fracture_get_chunk_count (h.k.slab));
	g_assert_cmpuint (lrg_destructible_structure_count_member_chunks (h.st, "wall", LRG_DESTRUCTION_CHUNK_ATTACHED), ==,
	                  wn);
	house_clear (&h);
}

/* bonds_like_a_join:
 * The same history twice; then one house restores its wall, the other
 * takes the wall out and joins a new one at the same place. The live
 * bonds of the restored wall are the live bonds of the joined wall. */
static void
bonds_like_a_join (void (*damage) (House *h))
{
	House                restored;
	House                joined;
	g_autoptr(GError)    error = NULL;
	g_autoptr(GPtrArray) a = NULL;
	g_autoptr(GPtrArray) b = NULL;
	guint                wf;
	guint                wn;
	guint                nf;
	guint                nn;
	guint                parts;
	guint                i;

	house_init (&restored, 1.0);
	house_init (&joined, 1.0);
	damage (&restored);
	damage (&joined);
	part_range (&restored, "wall", &wf, &wn);
	parts = lrg_destructible_mesh_get_part_count (restored.mesh);

	g_assert_true (lrg_destructible_structure_restore_member (restored.st, "wall", &error));
	g_assert_no_error (error);
	g_assert_true (lrg_destructible_structure_remove_member (joined.st, "wall"));
	g_assert_true (lrg_destructible_structure_add_member (joined.st, "wall", joined.k.wall, joined.k.concrete,
	                                                      joined.k.m_wall, &error));
	g_assert_no_error (error);
	part_range (&joined, "wall", &nf, &nn);
	g_assert_cmpuint (nn, ==, wn);

	/* the join made a part; the restore did not */
	g_assert_cmpuint (lrg_destructible_mesh_get_part_count (restored.mesh), ==, parts);
	g_assert_cmpuint (lrg_destructible_mesh_get_part_count (joined.mesh), ==, parts + 1);

	a = live_bonds_of (restored.mesh, wf, wn);
	b = live_bonds_of (joined.mesh, nf, nn);
	g_test_message ("live bonds of the wall: %u restored, %u joined", a->len, b->len);
	g_assert_cmpuint (a->len, >, lrg_fracture_get_bond_count (restored.k.wall));
	g_assert_cmpuint (a->len, ==, b->len);
	for (i = 0; i < a->len; i++)
		g_assert_cmpstr (g_ptr_array_index (a, i), ==, g_ptr_array_index (b, i));

	/* and the same anchoring (none: the wall stands on the floor) */
	for (i = 0; i < wn; i++)
		g_assert_cmpint (lrg_stress_solver_is_node_anchored (lrg_destructible_mesh_get_stress_solver (restored.mesh),
		                                                     wf + i), ==,
		                 lrg_stress_solver_is_node_anchored (lrg_destructible_mesh_get_stress_solver (joined.mesh),
		                                                     nf + i));
	house_clear (&restored);
	house_clear (&joined);
}

static void
test_restore_bonds_like_join (void)
{
	bonds_like_a_join (house_damage_wall);
	bonds_like_a_join (house_drop_part_of_wall);
}

/* An anchored member is anchored again as a join would anchor it, and a
 * member that joined beside damage is bonded to its neighbour once the
 * neighbour is restored, without the graph growing. */
static void
test_restore_beside_damage (void)
{
	Kit                                 k;
	Scene                               sc;
	g_autoptr(LrgDestructibleStructure) st = lrg_destructible_structure_new ("grown");
	g_autoptr(LrgDestructibleStructure) built = lrg_destructible_structure_new ("built");
	g_autoptr(LrgDamageEvent)           ev = NULL;
	g_autoptr(GPtrArray)                pg = NULL;
	g_autoptr(GPtrArray)                pb = NULL;
	g_autoptr(GError)                   error = NULL;
	const gdouble                       at[3] = { 0.0, 0.5, 0.0 };
	LrgDestructibleMesh                *mesh;
	LrgStressSolver                    *s;
	LrgStressSolver                    *sb;
	guint                               slab_n;
	guint                               anchored_before = 0;
	guint                               anchored_after = 0;
	guint                               bonds;
	guint                               whole_damaged;
	guint                               latent = 0;
	guint                               i;

	kit_init (&k);
	scene_init (&sc);
	slab_n = lrg_fracture_get_chunk_count (k.slab);

	/* the floor alone; its middle is shot away */
	g_assert_true (lrg_destructible_structure_add_member (st, "floor", k.slab, k.concrete, k.m_slab, NULL));
	mesh = lrg_destructible_structure_get_mesh (st);
	g_assert_true (lrg_destruction_world_add (sc.world, LRG_DESTRUCTIBLE (mesh), NULL));
	s = lrg_destructible_mesh_get_stress_solver (mesh);
	for (i = 0; i < slab_n; i++)
		anchored_before += lrg_stress_solver_is_node_anchored (s, i) ? 1 : 0;
	g_assert_cmpuint (anchored_before, ==, slab_n);
	ev = lrg_damage_event_new_explosion (at, 0.9, 4.0e6);
	g_assert_true (lrg_destruction_world_apply_damage (sc.world, ev, NULL));
	scene_step (&sc, 5);
	g_assert_cmpuint (lrg_destructible_structure_count_member_chunks (st, "floor", LRG_DESTRUCTION_CHUNK_GONE), >, 0);

	/* the wall joins beside the damage: bonded only to floor chunks
	 * that stand */
	g_assert_true (lrg_destructible_structure_add_member (st, "wall", k.wall, k.concrete, k.m_wall, NULL));
	bonds = lrg_stress_solver_get_bond_count (s);
	whole_damaged = lrg_stress_solver_get_unbroken_count (s);
	for (i = 0; i < bonds; i++)
	{
		guint a = 0;
		guint b = 0;

		lrg_stress_solver_get_bond_nodes (s, i, &a, &b);
		if (lrg_destructible_mesh_get_chunk_state (mesh, a) != LRG_DESTRUCTION_CHUNK_ATTACHED ||
		    lrg_destructible_mesh_get_chunk_state (mesh, b) != LRG_DESTRUCTION_CHUNK_ATTACHED)
		{
			g_assert_true (lrg_stress_solver_is_bond_broken (s, i));
			/* a wall chunk over a floor chunk that is gone: the pair
			 * has its (broken) place in the graph */
			latent += (a < slab_n) != (b < slab_n) ? 1 : 0;
		}
	}
	g_test_message ("wall chunks over missing floor chunks: %u", latent);
	g_assert_cmpuint (latent, >, 0);

	/* the floor is repaired: anchored again, bonded to the wall that
	 * joined while it was down, and the graph is the one of a house
	 * built whole: same bonds, none added, all of them whole */
	g_assert_true (lrg_destructible_structure_restore_member (st, "floor", &error));
	g_assert_no_error (error);
	for (i = 0; i < slab_n; i++)
		anchored_after += lrg_stress_solver_is_node_anchored (s, i) ? 1 : 0;
	g_assert_cmpuint (anchored_after, ==, slab_n);
	g_assert_cmpuint (lrg_stress_solver_get_bond_count (s), ==, bonds);
	g_assert_cmpuint (lrg_stress_solver_get_unbroken_count (s), >, whole_damaged);

	g_assert_true (lrg_destructible_structure_add_member (built, "floor", k.slab, k.concrete, k.m_slab, NULL));
	g_assert_true (lrg_destructible_structure_add_member (built, "wall", k.wall, k.concrete, k.m_wall, NULL));
	g_assert_true (lrg_destructible_mesh_prepare (lrg_destructible_structure_get_mesh (built), NULL));
	sb = lrg_destructible_mesh_get_stress_solver (lrg_destructible_structure_get_mesh (built));
	g_assert_cmpuint (lrg_stress_solver_get_bond_count (s), ==, lrg_stress_solver_get_bond_count (sb));
	g_assert_cmpuint (lrg_stress_solver_get_unbroken_count (s), ==, lrg_stress_solver_get_unbroken_count (sb));
	pg = bond_pairs (mesh);
	pb = bond_pairs (lrg_destructible_structure_get_mesh (built));
	g_assert_cmpuint (pg->len, ==, pb->len);
	for (i = 0; i < pg->len; i++)
		g_assert_cmpstr (g_ptr_array_index (pg, i), ==, g_ptr_array_index (pb, i));
	/* bond for bond, in the same order: a state of the one fits the
	 * other */
	for (i = 0; i < bonds; i++)
	{
		guint a = 0;
		guint b = 0;
		guint c = 0;
		guint d = 0;

		lrg_stress_solver_get_bond_nodes (s, i, &a, &b);
		lrg_stress_solver_get_bond_nodes (sb, i, &c, &d);
		g_assert_cmpuint (a, ==, c);
		g_assert_cmpuint (b, ==, d);
	}

	scene_step (&sc, 60);
	g_assert_cmpuint (lrg_destructible_mesh_count_chunks (mesh, LRG_DESTRUCTION_CHUNK_ATTACHED), ==,
	                  lrg_destructible_mesh_get_chunk_count (mesh));
	lrg_destruction_world_remove (sc.world, LRG_DESTRUCTIBLE (mesh));
	scene_clear (&sc);
	kit_clear (&k);
}

/* A restore is an ordinary state change: a state from before it loads
 * after it (the damage is back, byte for byte), a state from after it
 * loads over the damage (whole again, byte for byte), in the object and
 * in the world (rollback). */
static void
test_restore_state_round_trip (void)
{
	House             h;
	g_autoptr(GError) error = NULL;
	g_autoptr(GBytes) damaged = NULL;
	g_autoptr(GBytes) repaired = NULL;
	g_autoptr(GBytes) again = NULL;
	g_autoptr(GBytes) world_damaged = NULL;
	g_autoptr(GBytes) world_now = NULL;
	guint64           sum_damaged;
	guint64           sum_repaired;
	gdouble           integrity;
	guint             wall_standing;

	house_init (&h, 1.0);
	house_drop_part_of_wall (&h);
	damaged = state_bytes (h.mesh);
	world_damaged = state_bytes (h.sc.world);
	sum_damaged = lrg_destruction_world_checksum (h.sc.world);
	integrity = lrg_destructible_structure_get_member_integrity (h.st, "wall");
	wall_standing = lrg_destructible_structure_count_member_chunks (h.st, "wall", LRG_DESTRUCTION_CHUNK_ATTACHED);

	g_assert_true (lrg_destructible_structure_restore_member (h.st, "wall", &error));
	g_assert_no_error (error);
	repaired = state_bytes (h.mesh);
	sum_repaired = lrg_destruction_world_checksum (h.sc.world);
	g_assert_false (g_bytes_equal (repaired, damaged));
	g_assert_cmpuint (sum_repaired, !=, sum_damaged);

	/* back before the repair: the object alone */
	g_assert_true (state_load (h.mesh, damaged, &error));
	g_assert_no_error (error);
	again = state_bytes (h.mesh);
	g_assert_cmpmem (g_bytes_get_data (again, NULL), g_bytes_get_size (again), g_bytes_get_data (damaged, NULL),
	                 g_bytes_get_size (damaged));
	g_clear_pointer (&again, g_bytes_unref);
	g_assert_cmpfloat (lrg_destructible_structure_get_member_integrity (h.st, "wall"), ==, integrity);
	g_assert_cmpuint (lrg_destructible_structure_count_member_chunks (h.st, "wall", LRG_DESTRUCTION_CHUNK_ATTACHED), ==,
	                  wall_standing);
	g_assert_cmpint (lrg_destructible_structure_get_member_state (h.st, "wall"), ==, LRG_DESTRUCTIBLE_STATE_BROKEN);

	/* forward again: the repaired state over the damage */
	g_assert_true (state_load (h.mesh, repaired, &error));
	g_assert_no_error (error);
	again = state_bytes (h.mesh);
	g_assert_cmpmem (g_bytes_get_data (again, NULL), g_bytes_get_size (again), g_bytes_get_data (repaired, NULL),
	                 g_bytes_get_size (repaired));
	g_clear_pointer (&again, g_bytes_unref);
	assert_member_whole (&h, "wall");

	/* a rollback of the whole world across the repair, and the repair
	 * done again at the same tick: the same world */
	g_assert_true (state_load (h.sc.world, world_damaged, &error));
	g_assert_no_error (error);
	g_assert_cmpuint (lrg_destruction_world_checksum (h.sc.world), ==, sum_damaged);
	world_now = state_bytes (h.sc.world);
	g_assert_cmpmem (g_bytes_get_data (world_now, NULL), g_bytes_get_size (world_now),
	                 g_bytes_get_data (world_damaged, NULL), g_bytes_get_size (world_damaged));
	g_assert_cmpuint (lrg_destructible_structure_count_member_chunks (h.st, "wall", LRG_DESTRUCTION_CHUNK_ATTACHED), ==,
	                  wall_standing);
	g_assert_true (lrg_destructible_structure_restore_member (h.st, "wall", &error));
	g_assert_no_error (error);
	g_assert_cmpuint (lrg_destruction_world_checksum (h.sc.world), ==, sum_repaired);
	again = state_bytes (h.mesh);
	g_assert_cmpmem (g_bytes_get_data (again, NULL), g_bytes_get_size (again), g_bytes_get_data (repaired, NULL),
	                 g_bytes_get_size (repaired));
	scene_step (&h.sc, 30);
	house_clear (&h);
}

/* peer_run:
 * One peer: a house, a shot, a repair at a fixed tick, more ticks.
 * Returns the mesh state and the world checksum at the end. */
static GBytes *
peer_run (guint64 *checksum)
{
	House   h;
	GBytes *out;

	house_init (&h, 1.0);
	house_drop_part_of_wall (&h);
	g_assert_true (lrg_destructible_structure_restore_member (h.st, "wall", NULL));
	lrg_destructible_structure_update (h.st);
	scene_step (&h.sc, 40);
	house_blast (&h, 1.5, 1.0, 0.3, 0.7, 1.0e6);
	scene_step (&h.sc, 10);
	g_assert_true (lrg_destructible_structure_restore_member (h.st, "roof", NULL));
	g_assert_true (lrg_destructible_structure_restore_member (h.st, "wall", NULL));
	scene_step (&h.sc, 25);
	out = state_bytes (h.mesh);
	*checksum = lrg_destruction_world_checksum (h.sc.world);
	house_clear (&h);
	return out;
}

/* Two peers that repair at the same ticks hold the same bytes. */
static void
test_restore_two_peers (void)
{
	guint64           sum_a = 0;
	guint64           sum_b = 1;
	g_autoptr(GBytes) a = peer_run (&sum_a);
	g_autoptr(GBytes) b = peer_run (&sum_b);

	g_assert_cmpmem (g_bytes_get_data (a, NULL), g_bytes_get_size (a), g_bytes_get_data (b, NULL),
	                 g_bytes_get_size (b));
	g_assert_cmpuint (sum_a, ==, sum_b);
}

/* Refusals change nothing: an unknown member, a member that left, an
 * unknown and a removed part; before the structure stands there is
 * nothing to restore. */
static void
test_restore_refused (void)
{
	House                               h;
	Kit                                 k;
	g_autoptr(LrgDestructibleStructure) lying = lrg_destructible_structure_new ("unbuilt");
	g_autoptr(GError)                   error = NULL;
	g_autoptr(GBytes)                   before = NULL;
	g_autoptr(GBytes)                   after = NULL;
	guint                               wall_part;

	house_init (&h, 1.0);
	house_damage_wall (&h);
	wall_part = lrg_destructible_structure_get_member_part (h.st, "wall");
	before = state_bytes (h.mesh);

	g_assert_false (lrg_destructible_structure_restore_member (h.st, "tower", &error));
	g_assert_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_NOT_FOUND);
	g_clear_error (&error);
	g_assert_false (lrg_destructible_structure_restore_member (h.st, NULL, &error));
	g_assert_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_NOT_FOUND);
	g_clear_error (&error);
	g_assert_false (lrg_destructible_mesh_restore_part (h.mesh, 99, &error));
	g_assert_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_NOT_FOUND);
	g_clear_error (&error);
	g_assert_false (lrg_destructible_mesh_restore_part (h.mesh, 99, NULL));
	after = state_bytes (h.mesh);
	g_assert_true (g_bytes_equal (before, after));
	g_clear_pointer (&after, g_bytes_unref);
	g_clear_pointer (&before, g_bytes_unref);

	/* the wall leaves: no member of that name, and its part never
	 * stands again */
	g_assert_true (lrg_destructible_structure_remove_member (h.st, "wall"));
	before = state_bytes (h.mesh);
	g_assert_false (lrg_destructible_structure_restore_member (h.st, "wall", &error));
	g_assert_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_NOT_FOUND);
	g_clear_error (&error);
	g_assert_false (lrg_destructible_mesh_restore_part (h.mesh, wall_part, &error));
	g_assert_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_INVALID_ARGUMENT);
	g_clear_error (&error);
	after = state_bytes (h.mesh);
	g_assert_true (g_bytes_equal (before, after));
	g_assert_cmpuint (lrg_destructible_structure_count_member_chunks (h.st, "wall", LRG_DESTRUCTION_CHUNK_ATTACHED), ==,
	                  0);
	g_assert_cmpfloat (lrg_destructible_structure_get_member_integrity (h.st, "wall"), ==, 0.0);
	g_assert_cmpint (lrg_destructible_structure_get_member_state (h.st, "wall"), ==, LRG_DESTRUCTIBLE_STATE_DESTROYED);
	house_clear (&h);

	/* before it stands: whole by definition, a restore does nothing */
	kit_init (&k);
	g_assert_true (lrg_destructible_structure_add_member (lying, "floor", k.slab, k.concrete, k.m_slab, NULL));
	g_assert_cmpfloat (lrg_destructible_structure_get_member_integrity (lying, "floor"), ==, 1.0);
	g_assert_cmpint (lrg_destructible_structure_get_member_state (lying, "floor"), ==, LRG_DESTRUCTIBLE_STATE_INTACT);
	g_assert_true (lrg_destructible_structure_restore_member (lying, "floor", &error));
	g_assert_no_error (error);
	g_assert_false (lrg_destructible_structure_is_standing (lying));
	g_assert_cmpuint (lrg_destructible_structure_update (lying), ==, 0);
	g_assert_cmpfloat (lrg_destructible_structure_get_member_integrity (lying, "nobody"), ==, 0.0);
	kit_clear (&k);
}

/* What member-state-changed said, and whether it was said at a moment
 * it must not be. */
typedef struct
{
	GString                  *log;        /* "name:old>new " per emission */
	gboolean                  forbidden;  /* set while damage, a step or a restore runs */
	guint                     violations;
	LrgDestructibleStructure *drop_from;  /* a handler that removes a member */
	const gchar              *drop_when;
	const gchar              *drop_name;
} Heard;

static void
on_member_state (LrgDestructibleStructure *st,
                 const gchar              *name,
                 LrgDestructibleState      old_state,
                 LrgDestructibleState      new_state,
                 gpointer                  data)
{
	Heard *heard = data;

	if (heard->forbidden)
		heard->violations++;
	g_string_append_printf (heard->log, "%s:%d>%d ", name, (gint) old_state, (gint) new_state);
	/* the state the signal names is the state the getter gives */
	g_assert_cmpint (lrg_destructible_structure_get_member_state (st, name), ==, new_state);
	if (heard->drop_from != NULL && g_str_equal (name, heard->drop_when))
		g_assert_true (lrg_destructible_structure_remove_member (heard->drop_from, heard->drop_name));
}

/* member-state-changed: only from update (), never while damage is
 * applied, a step runs or a member is restored; in the order the
 * members joined; once per change; a member a handler removed is
 * skipped. The integrity getter is right at every moment. */
static void
test_member_state_signal (void)
{
	House             h;
	Heard             heard;
	g_autoptr(GError) error = NULL;
	guint             revision;
	guint             i;

	memset (&heard, 0, sizeof (heard));
	heard.log = g_string_new (NULL);
	house_init (&h, 1.0);
	g_signal_connect (h.st, "member-state-changed", G_CALLBACK (on_member_state), &heard);

	/* nothing happened: nothing to say, and the revision stands still */
	revision = lrg_destructible_mesh_get_part_revision (h.mesh, 1);
	g_assert_cmpuint (lrg_destructible_structure_update (h.st), ==, 0);
	scene_step (&h.sc, 5);
	g_assert_cmpuint (lrg_destructible_mesh_get_part_revision (h.mesh, 1), ==, revision);
	g_assert_cmpstr (heard.log->str, ==, "");

	/* damage and steps: silent while they run */
	heard.forbidden = TRUE;
	house_damage_wall (&h);
	g_assert_cmpuint (lrg_destructible_mesh_get_part_revision (h.mesh, 1), !=, revision);
	g_assert_cmpfloat (lrg_destructible_structure_get_member_integrity (h.st, "wall"), ==, expect_integrity (&h, "wall"));
	g_assert_cmpfloat (lrg_destructible_structure_get_member_integrity (h.st, "floor"), ==, 1.0);
	for (i = 0; i < 30; i++)
	{
		scene_step (&h.sc, 1);
		/* current after every step, for every member */
		g_assert_cmpfloat (lrg_destructible_structure_get_member_integrity (h.st, "wall"), ==,
		                   expect_integrity (&h, "wall"));
		g_assert_cmpfloat (lrg_destructible_structure_get_member_integrity (h.st, "roof"), ==,
		                   expect_integrity (&h, "roof"));
		g_assert_cmpfloat (lrg_destructible_structure_get_member_integrity (h.st, "floor"), ==,
		                   expect_integrity (&h, "floor"));
	}
	heard.forbidden = FALSE;
	g_assert_cmpstr (heard.log->str, ==, "");

	/* one update: wall then roof (the order they joined), each from
	 * intact to what it is now; the floor did not change */
	g_assert_cmpuint (lrg_destructible_structure_update (h.st), ==, 2);
	g_assert_cmpstr (heard.log->str, ==, "wall:0>2 roof:0>3 ");
	g_assert_cmpuint (heard.violations, ==, 0);
	/* said once */
	g_assert_cmpuint (lrg_destructible_structure_update (h.st), ==, 0);
	g_string_truncate (heard.log, 0);

	/* a restore says nothing by itself; the next update does */
	heard.forbidden = TRUE;
	g_assert_true (lrg_destructible_structure_restore_member (h.st, "wall", &error));
	g_assert_true (lrg_destructible_structure_restore_member (h.st, "roof", &error));
	heard.forbidden = FALSE;
	g_assert_cmpstr (heard.log->str, ==, "");
	g_assert_cmpuint (lrg_destructible_structure_update (h.st), ==, 2);
	g_assert_cmpstr (heard.log->str, ==, "wall:2>0 roof:3>0 ");
	g_string_truncate (heard.log, 0);

	/* a state passed through between two updates is not reported */
	house_damage_wall (&h);
	g_assert_true (lrg_destructible_structure_restore_member (h.st, "wall", &error));
	g_assert_cmpuint (lrg_destructible_structure_update (h.st), ==, 0);

	/* a handler that removes a later member: that member's change is
	 * not reported (it is no member any more) */
	scene_step (&h.sc, 60);
	house_drop_part_of_wall (&h);
	heard.drop_from = h.st;
	heard.drop_when = "wall";
	heard.drop_name = "roof";
	g_assert_cmpuint (lrg_destructible_structure_update (h.st), ==, 1);
	g_assert_cmpstr (heard.log->str, ==, "wall:0>2 ");
	g_assert_false (lrg_destructible_structure_has_member (h.st, "roof"));
	g_assert_cmpuint (heard.violations, ==, 0);
	heard.drop_from = NULL;

	/* a loaded state is reported like any change */
	g_string_truncate (heard.log, 0);
	{
		g_autoptr(GBytes) broken = state_bytes (h.mesh);

		g_assert_true (lrg_destructible_structure_restore_member (h.st, "wall", &error));
		g_assert_cmpuint (lrg_destructible_structure_update (h.st), ==, 1);
		g_assert_cmpstr (heard.log->str, ==, "wall:2>0 ");
		g_assert_true (state_load (h.mesh, broken, &error));
		g_assert_no_error (error);
		g_assert_cmpfloat (lrg_destructible_structure_get_member_integrity (h.st, "wall"), ==,
		                   expect_integrity (&h, "wall"));
		g_assert_cmpuint (lrg_destructible_structure_update (h.st), ==, 1);
		g_assert_cmpstr (heard.log->str, ==, "wall:2>0 wall:0>2 ");
	}
	/* and so is lrg_destructible_restore () of the whole structure */
	g_string_truncate (heard.log, 0);
	lrg_destructible_restore (LRG_DESTRUCTIBLE (h.mesh));
	g_assert_cmpfloat (lrg_destructible_structure_get_member_integrity (h.st, "wall"), ==, 1.0);
	g_assert_cmpuint (lrg_destructible_structure_update (h.st), ==, 1);
	g_assert_cmpstr (heard.log->str, ==, "wall:2>0 ");

	g_string_free (heard.log, TRUE);
	house_clear (&h);
}

/* A worn member (no chunk lost) is damaged, with an integrity between 0
 * and 1 that is the worn health over the full health. */
static void
test_member_integrity_values (void)
{
	House   h;
	gdouble integrity;

	house_init (&h, 1.0);
	/* a weak shot at the roof: worn, nothing breaks */
	house_blast (&h, 0.0, 4.2, 0.0, 1.5, 2.0e4);
	integrity = lrg_destructible_structure_get_member_integrity (h.st, "roof");
	g_test_message ("worn roof: %.4f", integrity);
	g_assert_cmpuint (lrg_destructible_structure_count_member_chunks (h.st, "roof", LRG_DESTRUCTION_CHUNK_ATTACHED), ==,
	                  lrg_fracture_get_chunk_count (h.k.roof));
	g_assert_cmpfloat (integrity, <, 1.0);
	g_assert_cmpfloat (integrity, >, 0.0);
	g_assert_cmpfloat (integrity, ==, expect_integrity (&h, "roof"));
	g_assert_cmpint (lrg_destructible_structure_get_member_state (h.st, "roof"), ==, LRG_DESTRUCTIBLE_STATE_DAMAGED);
	g_assert_cmpint (lrg_destructible_structure_get_member_state (h.st, "floor"), ==, LRG_DESTRUCTIBLE_STATE_INTACT);
	g_assert_cmpfloat (lrg_destructible_structure_get_member_integrity (h.st, "floor"), ==, 1.0);
	/* asked twice without a change: the same figure (the cached one) */
	g_assert_cmpfloat (lrg_destructible_structure_get_member_integrity (h.st, "roof"), ==, integrity);
	g_assert_true (lrg_destructible_structure_restore_member (h.st, "roof", NULL));
	g_assert_cmpfloat (lrg_destructible_structure_get_member_integrity (h.st, "roof"), ==, 1.0);
	house_clear (&h);
}

/* ==========================================================================
 * 0.18.1: restore_part through the stress solver's calls, and the
 * destructible-mesh3d component reporting member states
 * ========================================================================== */

/* sha_of:
 * The SHA-256 of a mesh's (or world's) saved state, as text. */
static gchar *
sha_of (gpointer stateful)
{
	g_autoptr(GBytes) bytes = state_bytes (stateful);

	return g_compute_checksum_for_bytes (G_CHECKSUM_SHA256, bytes);
}

/* assert_islands_current:
 * The islands the mesh's stress solver reports are those of the graph
 * as it is: working them out again changes none (loading a state, which
 * is how 0.18.0 repaired, always left them current; they are not in the
 * state bytes). */
static void
assert_islands_current (LrgDestructibleMesh *mesh)
{
	LrgStressSolver  *s = lrg_destructible_mesh_get_stress_solver (mesh);
	guint             n = lrg_stress_solver_get_node_count (s);
	g_autofree guint *was = g_new0 (guint, n + 1);
	guint             i;

	for (i = 0; i < n; i++)
		was[i] = lrg_stress_solver_get_island (s, i);
	lrg_stress_solver_update_islands (s);
	for (i = 0; i < n; i++)
		g_assert_cmpuint (lrg_stress_solver_get_island (s, i), ==, was[i]);
}

/* What libregnum 0.18.0 produced for the script of
 * test_restore_same_as_0_18_0() on x86-64: the SHA-256 of the mesh's
 * state right after each of five repairs, and of the mesh and the
 * destruction world 25 steps after the last. Printed by this very test
 * linked against the unmodified 0.18.0 library (run it with
 * LRG_TEST_PRINT_RESTORE=1 to see the present ones). 0.18.0 put a part
 * back by rewriting the stress solver's saved state; 0.18.1 asks the
 * solver (restore_node, reset_bond, mend_bond). */
static const gchar *restore_0_18_0[] = {
	"b720fee97031427c5fe2deeff4214f54e97faf867e87fd27650cf351771889f3",
	"80479cb9e013f855f712c79fd5c1a6009d848e7cb9234223f46885c910744b86",
	"e2df97910a7554f6a44c92a4d935bb7243da157eadfe6e0955a9361c264c9f9c",
	"66580faf1b2b01629122ed83cd35949a3064316b3479c97fd727f08fb8a2da2e",
	"bc1f149e3ffbfdd740d9c5f64fefa18d4e2824e86b70fe0414631c2c560d0f72",
	"a4a489cfa4a7fb662956706b07aeee1d2d02c0e0db78b1e759b018556924779b",
	"eba482436ea4bcd3cefd544df8e3cf5fb10104e93ef2fe8fda36f720298574f8",
};

/* The repairs of 0.18.0 and of this version leave the same bytes: a
 * damaged member, a partly fallen one (its cluster shared with the
 * roof), the roof while it falls, both again after another shot, and
 * the run that follows. */
static void
test_restore_same_as_0_18_0 (void)
{
	House    h;
	gchar   *got[G_N_ELEMENTS (restore_0_18_0)];
	gboolean print = g_getenv ("LRG_TEST_PRINT_RESTORE") != NULL;
	guint    n = 0;
	guint    i;

	house_init (&h, 1.0);
	/* 1. shot, nothing fell yet */
	house_damage_wall (&h);
	g_assert_true (lrg_destructible_structure_restore_member (h.st, "wall", NULL));
	got[n++] = sha_of (h.mesh);
	assert_islands_current (h.mesh);
	scene_step (&h.sc, 5);
	/* 2. shot, the wall's top and the roof fall as one cluster: the
	 * wall comes back out of it, 3. then the roof while it is falling */
	house_drop_part_of_wall (&h);
	g_assert_cmpuint (lrg_destructible_mesh_get_cluster_count (h.mesh), ==, 1);
	g_assert_true (lrg_destructible_structure_restore_member (h.st, "wall", NULL));
	got[n++] = sha_of (h.mesh);
	assert_islands_current (h.mesh);
	scene_step (&h.sc, 3);
	g_assert_true (lrg_destructible_structure_restore_member (h.st, "roof", NULL));
	got[n++] = sha_of (h.mesh);
	assert_islands_current (h.mesh);
	/* 4. and 5. time, another shot lower down, both again */
	scene_step (&h.sc, 40);
	house_blast (&h, 1.5, 1.0, 0.3, 0.7, 1.0e6);
	scene_step (&h.sc, 10);
	g_assert_true (lrg_destructible_structure_restore_member (h.st, "roof", NULL));
	got[n++] = sha_of (h.mesh);
	assert_islands_current (h.mesh);
	g_assert_true (lrg_destructible_structure_restore_member (h.st, "wall", NULL));
	got[n++] = sha_of (h.mesh);
	assert_islands_current (h.mesh);
	scene_step (&h.sc, 25);
	got[n++] = sha_of (h.mesh);
	assert_islands_current (h.mesh);
	got[n++] = sha_of (h.sc.world);
	g_assert_cmpuint (n, ==, G_N_ELEMENTS (restore_0_18_0));
	house_clear (&h);

	for (i = 0; i < n; i++)
	{
		if (print)
			g_print ("restore-sha %u %s\n", i, got[i]);
#if defined(__x86_64__)
		else
			g_assert_cmpstr (got[i], ==, restore_0_18_0[i]);
#endif
		g_free (got[i]);
	}
#if !defined(__x86_64__)
	if (!print)
		g_test_skip ("the 0.18.0 bytes were taken on x86-64");
#endif
}

/* A structure of 2000 chunks (twenty panels of a hundred, side by side
 * on the ground): one panel shot and restored, timed. The figure is for
 * the whole of lrg_destructible_mesh_restore_part(): the stress graph
 * (which 0.18.0 saved, rewrote and loaded), the bodies and the collision.
 * Run against 0.18.0's library this same test gives the "before". */
static void
test_restore_perf (void)
{
	Scene                               sc;
	g_autoptr(LrgDestructibleStructure) st = lrg_destructible_structure_new ("rampart");
	g_autoptr(LrgFracture)              panel = box_fracture (1.0f, 1.0f, 0.2f, 100, 3);
	g_autoptr(LrgDestructionMaterial)   concrete = lrg_destruction_material_new_preset ("concrete", NULL);
	g_autoptr(LrgDamageEvent)           ev = NULL;
	LrgDestructibleMesh                *mesh = lrg_destructible_structure_get_mesh (st);
	LrgStressSolver                    *solver;
	gdouble                             at[3] = { 10.0, 1.0, 0.3 };
	gint64                              best = G_MAXINT64;
	gint64                              total = 0;
	guint                               rounds = g_getenv ("LRG_TEST_MEMCHECK") != NULL ? 1 : 12;
	guint                               r;
	guint                               i;

	scene_init (&sc);
	for (i = 0; i < 20; i++)
	{
		g_autofree gchar *name = g_strdup_printf ("panel-%u", i);
		gfloat            m[16];

		place (2.0f * (gfloat) i, 1.0f, 0.0f, m);
		g_assert_true (lrg_destructible_structure_add_member (st, name, panel, concrete, m, NULL));
	}
	g_assert_true (lrg_destruction_world_add (sc.world, LRG_DESTRUCTIBLE (mesh), NULL));
	scene_step (&sc, 2);
	g_assert_cmpuint (lrg_destructible_mesh_get_chunk_count (mesh), ==, 2000);
	solver = lrg_destructible_mesh_get_stress_solver (mesh);

	ev = lrg_damage_event_new_explosion (at, 0.6, 2.0e6);
	for (r = 0; r < rounds; r++)
	{
		gint64 t0;
		gint64 t1;

		g_assert_true (lrg_destruction_world_apply_damage (sc.world, ev, NULL));
		g_assert_cmpint (lrg_destructible_structure_get_member_state (st, "panel-5"), !=,
		                 LRG_DESTRUCTIBLE_STATE_INTACT);
		t0 = g_get_monotonic_time ();
		g_assert_true (lrg_destructible_structure_restore_member (st, "panel-5", NULL));
		t1 = g_get_monotonic_time ();
		best = MIN (best, t1 - t0);
		total += t1 - t0;
		g_assert_cmpint (lrg_destructible_structure_get_member_state (st, "panel-5"), ==,
		                 LRG_DESTRUCTIBLE_STATE_INTACT);
	}
	g_test_message ("restore of a 100-chunk member in a structure of %u chunks and %u bonds: best %.1f us, mean %.1f us of %u",
	                lrg_destructible_mesh_get_chunk_count (mesh), lrg_stress_solver_get_bond_count (solver),
	                (gdouble) best, (gdouble) total / rounds, rounds);
	/* loose: far above what an idle machine needs */
	if (g_getenv ("LRG_TEST_MEMCHECK") == NULL)
		g_assert_cmpint (best, <, 250000);
	lrg_destruction_world_remove (sc.world, LRG_DESTRUCTIBLE (mesh));
	scene_clear (&sc);
}

/* --- the component reports member states ---------------------------------- */

/* A level's tower: two cubes of one structure, Low on the ground and
 * High on it, and a node between them in the tree that has no
 * destructible (the tests hang a component of their own on it). */
static const gchar *tower_yaml =
	"type: level\n"
	"name: tower\n"
	"default_view: 3d\n"
	"nodes:\n"
	"  - name: Low\n"
	"    guid: eeeeeeee-0000-0000-0000-000000000001\n"
	"    transform:\n"
	"      location: [0.0, 0.5, 0.0]\n"
	"    visual:\n"
	"      kind: primitive\n"
	"      primitive: cube\n"
	"    destructible:\n"
	"      material: concrete\n"
	"      chunks: 8\n"
	"      structure: tower\n"
	"  - name: Mid\n"
	"    guid: eeeeeeee-0000-0000-0000-000000000002\n"
	"    transform:\n"
	"      location: [5.0, 0.5, 0.0]\n"
	"  - name: High\n"
	"    guid: eeeeeeee-0000-0000-0000-000000000003\n"
	"    transform:\n"
	"      location: [0.0, 1.5, 0.0]\n"
	"    visual:\n"
	"      kind: primitive\n"
	"      primitive: cube\n"
	"    destructible:\n"
	"      material: concrete\n"
	"      chunks: 8\n"
	"      structure: tower\n";

#define TOWER_LOW  "eeeeeeee-0000-0000-0000-000000000001"
#define TOWER_HIGH "eeeeeeee-0000-0000-0000-000000000003"

/* TestBlaster: a component that applies an explosion in its fixed
 * update of one chosen fixed step (game logic that damages a structure
 * in the component phase, between two members' fixed updates). */
#define TEST_TYPE_BLASTER (test_blaster_get_type ())
G_DECLARE_FINAL_TYPE (TestBlaster, test_blaster, TEST, BLASTER, LrgComponent)

struct _TestBlaster
{
	LrgComponent parent_instance;

	glong        fire_at;     /* fixed step index, -1 = never */
	gdouble      at[3];
	glong        fired_at;
};

G_DEFINE_FINAL_TYPE (TestBlaster, test_blaster, LRG_TYPE_COMPONENT)

/* step_index:
 * The number of the world's fixed step that is running (or the next). */
static glong
step_index (LrgWorld3D *world)
{
	return lround (lrg_world3d_get_fixed_time (world) / (gdouble) lrg_world3d_get_fixed_step (world));
}

static void
test_blaster_fixed_update (LrgComponent *component,
                           gfloat        delta)
{
	TestBlaster *self = TEST_BLASTER (component);
	LrgWorld3D  *world = lrg_component_get_world3d (component);

	if (world != NULL && self->fire_at >= 0 && step_index (world) == self->fire_at)
	{
		g_autoptr(LrgDamageEvent) ev = lrg_damage_event_new_explosion (self->at, 0.45, 2.0e6);

		lrg_destruction_world_apply_damage (lrg_world3d_get_destruction (world), ev, NULL);
		self->fired_at = step_index (world);
	}
}

static void
test_blaster_class_init (TestBlasterClass *klass)
{
	LRG_COMPONENT_CLASS (klass)->fixed_update = test_blaster_fixed_update;
}

static void
test_blaster_init (TestBlaster *self)
{
	self->fire_at = -1;
	self->fired_at = -1;
}

/* A tower in a world, and what its components said. */
typedef struct
{
	LrgWorld3D                   *world;
	LrgEntity3D                  *low;        /* borrowed while in the world */
	LrgEntity3D                  *high;
	LrgDestructibleMeshComponent *dlow;
	LrgDestructibleMeshComponent *dhigh;
	TestBlaster                  *blaster;
	LrgDestructibleStructure     *st;         /* owned */
	GString                      *log;        /* "L:old>new@step " / "H:..." per component emission */
	guint                         from_structure;   /* the structure's own emissions */
	glong                         damaged_at;       /* fixed step of the last damage delivery */
	gboolean                      applying;         /* TRUE while the test applies damage or restores */
	guint                         violations;
	LrgEntity3D                  *drop_on_high;     /* despawned by High's handler, once */
} Tower;

static void
on_tower_member (LrgDestructibleMeshComponent *component,
                 LrgDestructibleState          old_state,
                 LrgDestructibleState          new_state,
                 gpointer                      data)
{
	Tower *t = data;

	if (t->applying)
		t->violations++;
	g_string_append_printf (t->log, "%s:%d>%d@%ld ", component == t->dlow ? "L" : "H", (gint) old_state,
	                        (gint) new_state, step_index (t->world));
	/* the structure and the member name are there to ask more */
	g_assert_cmpint (lrg_destructible_structure_get_member_state (
				 lrg_destructible_mesh_component_get_destructible_structure (component),
				 lrg_destructible_mesh_component_get_member_name (component)), ==, new_state);
	if (component == t->dhigh && t->drop_on_high != NULL)
	{
		LrgEntity3D *gone = t->drop_on_high;

		t->drop_on_high = NULL;
		g_assert_true (lrg_world3d_remove_entity (t->world, gone));
	}
}

static void
on_tower_structure (LrgDestructibleStructure *st,
                    const gchar              *name,
                    LrgDestructibleState      old_state,
                    LrgDestructibleState      new_state,
                    gpointer                  data)
{
	((Tower *) data)->from_structure++;
}

/* connected swapped: the tower comes first, the signal's own arguments
 * are not needed */
static void
on_tower_damaged (Tower *t)
{
	t->damaged_at = step_index (t->world);
}

/* tower_init:
 * The level loaded and instantiated, stepped until the tower stands. */
static void
tower_init (Tower *t)
{
	g_autoptr(LrgLevelSerializer) serializer = lrg_level_serializer_new ();
	g_autoptr(LrgLevel)           level = NULL;
	g_autoptr(GError)             error = NULL;
	LrgEntity3D                  *mid;
	guint                         i;

	memset (t, 0, sizeof (*t));
	t->log = g_string_new (NULL);
	t->damaged_at = -1;
	level = lrg_level_serializer_load_from_data (serializer, tower_yaml, -1, &error);
	g_assert_no_error (error);
	/* the built-in component types are registered by the engine's startup */
	if (lrg_engine_get_registry (lrg_engine_get_default ()) == NULL)
		g_assert_true (lrg_engine_startup (lrg_engine_get_default (), &error));
	g_assert_no_error (error);
	t->world = lrg_world3d_new ();
	lrg_world3d_ensure_physics (t->world);
	g_assert_true (lrg_level_instantiate_3d (level, t->world, NULL, &error));
	g_assert_no_error (error);
	/* falling rubble does not damage what it lands on: only the test's
	 * own explosions change the tower */
	g_object_set (lrg_world3d_get_destruction (t->world), "contact-damage", FALSE, NULL);

	t->low = lrg_world3d_find_by_name (t->world, "Low");
	t->high = lrg_world3d_find_by_name (t->world, "High");
	mid = lrg_world3d_find_by_name (t->world, "Mid");
	g_assert_true (t->low != NULL && t->high != NULL && mid != NULL);
	t->dlow = LRG_DESTRUCTIBLE_MESH_COMPONENT (lrg_entity3d_get_component (t->low, LRG_TYPE_DESTRUCTIBLE_MESH_COMPONENT));
	t->dhigh = LRG_DESTRUCTIBLE_MESH_COMPONENT (lrg_entity3d_get_component (t->high, LRG_TYPE_DESTRUCTIBLE_MESH_COMPONENT));
	t->blaster = g_object_new (TEST_TYPE_BLASTER, NULL);
	lrg_entity3d_add_component (mid, LRG_COMPONENT (t->blaster));
	g_object_unref (t->blaster);

	/* connected before the components join: the signal is the
	 * component's, there from the start */
	g_signal_connect (t->dlow, "member-state-changed", G_CALLBACK (on_tower_member), t);
	g_signal_connect (t->dhigh, "member-state-changed", G_CALLBACK (on_tower_member), t);
	g_signal_connect_swapped (lrg_world3d_get_destruction (t->world), "damaged", G_CALLBACK (on_tower_damaged), t);
	for (i = 0; i < 4; i++)
		lrg_world3d_step (t->world, (gfloat) STEP);
	t->st = g_object_ref (lrg_destructible_mesh_component_get_destructible_structure (t->dhigh));
	g_assert_true (t->st == lrg_destructible_mesh_component_get_destructible_structure (t->dlow));
	g_assert_true (lrg_destructible_structure_is_standing (t->st));
	g_assert_cmpstr (lrg_destructible_mesh_component_get_member_name (t->dlow), ==, TOWER_LOW);
	g_assert_cmpstr (lrg_destructible_mesh_component_get_member_name (t->dhigh), ==, TOWER_HIGH);
	g_signal_connect (t->st, "member-state-changed", G_CALLBACK (on_tower_structure), t);
	/* whole members say nothing */
	g_assert_cmpstr (t->log->str, ==, "");
}

static void
tower_clear (Tower *t)
{
	g_signal_handlers_disconnect_by_data (t->st, t);
	g_clear_object (&t->st);
	g_clear_object (&t->world);
	g_string_free (t->log, TRUE);
}

/* tower_queue_blast:
 * An explosion in the middle of High, queued: the world's destruction
 * step delivers it. It does not reach Low. */
static void
tower_queue_blast (Tower *t)
{
	const gdouble             at[3] = { 0.0, 1.6, 0.0 };
	g_autoptr(LrgDamageEvent) ev = lrg_damage_event_new_explosion (at, 0.45, 2.0e6);

	g_assert_true (lrg_destruction_world_queue_damage (lrg_world3d_get_destruction (t->world), ev, NULL));
}

/* tower_script:
 * One run: a queued blast on High, the report, a repair, its report.
 * Returns the mesh's state at the end. */
static GBytes *
tower_script (Tower *t)
{
	g_autofree gchar *expect = NULL;
	glong             k;
	gint              broken;
	guint             i;

	tower_init (t);

	/* the blast is delivered by fixed step k's destruction step, after
	 * that step's components ran: nothing is said in step k */
	k = step_index (t->world);
	tower_queue_blast (t);
	lrg_world3d_step (t->world, (gfloat) STEP);
	g_assert_cmpint (t->damaged_at, ==, k);
	g_assert_cmpstr (t->log->str, ==, "");
	broken = (gint) lrg_destructible_structure_get_member_state (t->st, TOWER_HIGH);
	g_assert_cmpint (broken, !=, LRG_DESTRUCTIBLE_STATE_INTACT);
	g_assert_cmpint (lrg_destructible_structure_get_member_state (t->st, TOWER_LOW), ==, LRG_DESTRUCTIBLE_STATE_INTACT);

	/* step k + 1: once, for High, from intact to what it is; nothing
	 * for Low */
	lrg_world3d_step (t->world, (gfloat) STEP);
	expect = g_strdup_printf ("H:%d>%d@%ld ", (gint) LRG_DESTRUCTIBLE_STATE_INTACT, broken, k + 1);
	g_assert_cmpstr (t->log->str, ==, expect);
	g_assert_cmpuint (t->from_structure, ==, 1);
	/* asking again finds nothing new */
	g_assert_cmpuint (lrg_destructible_structure_update (t->st), ==, 0);

	/* while what is left of High settles, each report starts from the
	 * state the last one named, and Low stays silent */
	for (i = 0; i < 30; i++)
		lrg_world3d_step (t->world, (gfloat) STEP);
	g_assert_null (strstr (t->log->str, "L:"));
	g_assert_cmpint (lrg_destructible_structure_get_member_state (t->st, TOWER_LOW), ==, LRG_DESTRUCTIBLE_STATE_INTACT);
	{
		g_auto(GStrv) said = g_strsplit (t->log->str, " ", -1);
		gint          last = (gint) LRG_DESTRUCTIBLE_STATE_INTACT;

		for (i = 0; said[i] != NULL && *said[i] != '\0'; i++)
		{
			gint  from = -1;
			gint  to = -1;
			glong at = -1;

			g_assert_cmpint (sscanf (said[i], "H:%d>%d@%ld", &from, &to, &at), ==, 3);
			g_assert_cmpint (from, ==, last);
			g_assert_cmpint (to, !=, from);
			last = to;
		}
		g_assert_cmpuint (t->from_structure, ==, i);
		g_assert_cmpint (last, ==, (gint) lrg_destructible_structure_get_member_state (t->st, TOWER_HIGH));
		broken = last;
	}

	/* a repair between two steps is reported by the next step, not by
	 * the call */
	g_string_truncate (t->log, 0);
	k = step_index (t->world);
	t->applying = TRUE;
	g_assert_true (lrg_destructible_structure_restore_member (t->st, TOWER_HIGH, NULL));
	t->applying = FALSE;
	g_assert_cmpstr (t->log->str, ==, "");
	lrg_world3d_step (t->world, (gfloat) STEP);
	g_free (expect);
	expect = g_strdup_printf ("H:%d>%d@%ld ", broken, (gint) LRG_DESTRUCTIBLE_STATE_INTACT, k);
	g_assert_cmpstr (t->log->str, ==, expect);
	g_assert_cmpuint (t->violations, ==, 0);
	for (i = 0; i < 5; i++)
		lrg_world3d_step (t->world, (gfloat) STEP);
	g_assert_cmpstr (t->log->str, ==, expect);
	return state_bytes (lrg_destructible_structure_get_mesh (t->st));
}

/* A two-entity structure from a level description: the blasted
 * member's component reports once, with the right states, in the fixed
 * step after the one that delivered the damage; the other member's
 * component says nothing; a repair is reported the same way. */
static void
test_component_member_state (void)
{
	Tower             t;
	g_autoptr(GBytes) state = tower_script (&t);

	g_assert_nonnull (state);
	tower_clear (&t);
}

/* Two worlds running the same script say the same things at the same
 * steps and hold the same bytes. */
static void
test_component_member_state_two_worlds (void)
{
	Tower             a;
	Tower             b;
	g_autoptr(GBytes) sa = tower_script (&a);
	g_autoptr(GBytes) sb = tower_script (&b);

	g_assert_cmpstr (a.log->str, ==, b.log->str);
	g_assert_cmpuint (a.from_structure, ==, b.from_structure);
	g_assert_cmpmem (g_bytes_get_data (sa, NULL), g_bytes_get_size (sa), g_bytes_get_data (sb, NULL),
	                 g_bytes_get_size (sb));
	tower_clear (&a);
	tower_clear (&b);
}

/* Once per structure per fixed step: damage applied in the component
 * phase of step T, after Low's fixed update (which asked the structure
 * for this step) and before High's, is not reported by High's fixed
 * update of the same step but by step T + 1. */
static void
test_component_member_state_once_per_step (void)
{
	Tower             t;
	g_autofree gchar *expect = NULL;
	glong             fire;

	tower_init (&t);
	fire = step_index (t.world) + 2;
	t.blaster->fire_at = fire;
	t.blaster->at[0] = 0.0;
	t.blaster->at[1] = 1.6;
	t.blaster->at[2] = 0.0;
	while (step_index (t.world) <= fire)
		lrg_world3d_step (t.world, (gfloat) STEP);
	/* step T ran: the blast went off in it, High is not intact, and
	 * nothing was said */
	g_assert_cmpint (t.blaster->fired_at, ==, fire);
	g_assert_cmpint (t.damaged_at, ==, fire);
	g_assert_cmpint (lrg_destructible_structure_get_member_state (t.st, TOWER_HIGH), !=, LRG_DESTRUCTIBLE_STATE_INTACT);
	g_assert_cmpstr (t.log->str, ==, "");
	expect = g_strdup_printf ("H:%d>%d@%ld ", (gint) LRG_DESTRUCTIBLE_STATE_INTACT,
	                          (gint) lrg_destructible_structure_get_member_state (t.st, TOWER_HIGH), fire + 1);
	lrg_world3d_step (t.world, (gfloat) STEP);
	g_assert_cmpstr (t.log->str, ==, expect);
	g_assert_cmpuint (t.from_structure, ==, 1);
	tower_clear (&t);
}

/* Entities leaving mid-run: with the member that asked so far gone, the
 * other member's component asks; a handler that despawns the other
 * member while the structure is reporting, and one that despawns its
 * own entity, break nothing. */
static void
test_component_member_state_removal (void)
{
	Tower             t;
	g_autofree gchar *expect = NULL;
	glong             k;
	gint              was;
	guint             i;

	/* 1. Low (first in the tree, the one that asked) is removed between
	 * two steps: High stands on nothing, falls, and its component
	 * reports it */
	tower_init (&t);
	g_assert_true (lrg_world3d_remove_entity (t.world, t.low));
	t.low = NULL;
	g_assert_cmpuint (lrg_destructible_structure_get_member_count (t.st), ==, 1);
	k = step_index (t.world);
	tower_queue_blast (&t);
	lrg_world3d_step (t.world, (gfloat) STEP);
	g_assert_cmpint (t.damaged_at, ==, k);
	g_assert_cmpstr (t.log->str, ==, "");
	lrg_world3d_step (t.world, (gfloat) STEP);
	was = (gint) lrg_destructible_structure_get_member_state (t.st, TOWER_HIGH);
	expect = g_strdup_printf ("H:%d>%d@%ld ", (gint) LRG_DESTRUCTIBLE_STATE_INTACT, was, k + 1);
	g_assert_cmpstr (t.log->str, ==, expect);
	for (i = 0; i < 10; i++)
		lrg_world3d_step (t.world, (gfloat) STEP);
	tower_clear (&t);

	/* 2. High's handler despawns Low, whose fixed update is the one
	 * running the structure's update: the record lives on with High, the
	 * steps go on, and High's repair is reported by High's component */
	tower_init (&t);
	t.drop_on_high = t.low;
	/* Low's component is looked at after its entity is gone */
	g_object_ref (t.dlow);
	tower_queue_blast (&t);
	lrg_world3d_step (t.world, (gfloat) STEP);
	lrg_world3d_step (t.world, (gfloat) STEP);
	g_assert_null (t.drop_on_high);
	t.low = NULL;
	g_assert_true (g_str_has_prefix (t.log->str, "H:0>"));
	g_assert_cmpuint (lrg_destructible_structure_get_member_count (t.st), ==, 1);
	g_assert_null (lrg_destructible_mesh_component_get_destructible (t.dlow));
	g_assert_null (lrg_destructible_mesh_component_get_destructible_structure (t.dlow));
	g_signal_handlers_disconnect_by_data (t.dlow, &t);
	g_clear_object (&t.dlow);
	for (i = 0; i < 10; i++)
		lrg_world3d_step (t.world, (gfloat) STEP);
	g_string_truncate (t.log, 0);
	was = (gint) lrg_destructible_structure_get_member_state (t.st, TOWER_HIGH);
	g_assert_cmpint (was, !=, LRG_DESTRUCTIBLE_STATE_INTACT);
	k = step_index (t.world);
	g_assert_true (lrg_destructible_structure_restore_member (t.st, TOWER_HIGH, NULL));
	lrg_world3d_step (t.world, (gfloat) STEP);
	g_free (expect);
	expect = g_strdup_printf ("H:%d>%d@%ld ", was, (gint) LRG_DESTRUCTIBLE_STATE_INTACT, k);
	g_assert_cmpstr (t.log->str, ==, expect);
	tower_clear (&t);

	/* 3. High's handler despawns High itself (the member being reported):
	 * its component leaves the structure inside the emission; Low stands
	 * on and the world keeps stepping */
	tower_init (&t);
	t.drop_on_high = t.high;
	tower_queue_blast (&t);
	lrg_world3d_step (t.world, (gfloat) STEP);
	lrg_world3d_step (t.world, (gfloat) STEP);
	g_assert_null (t.drop_on_high);
	t.high = NULL;
	g_assert_true (g_str_has_prefix (t.log->str, "H:0>"));
	g_assert_false (lrg_destructible_structure_has_member (t.st, TOWER_HIGH));
	g_assert_true (lrg_destructible_structure_has_member (t.st, TOWER_LOW));
	g_string_truncate (t.log, 0);
	for (i = 0; i < 10; i++)
		lrg_world3d_step (t.world, (gfloat) STEP);
	g_assert_cmpstr (t.log->str, ==, "");
	g_assert_cmpint (lrg_destructible_structure_get_member_state (t.st, TOWER_LOW), ==, LRG_DESTRUCTIBLE_STATE_INTACT);
	tower_clear (&t);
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
	g_test_add_func ("/destructible-structure/restore/undamaged", test_restore_undamaged);
	g_test_add_func ("/destructible-structure/restore/damaged", test_restore_damaged);
	g_test_add_func ("/destructible-structure/restore/partly-fallen", test_restore_partly_fallen);
	g_test_add_func ("/destructible-structure/restore/fully-fallen", test_restore_fully_fallen);
	g_test_add_func ("/destructible-structure/restore/bonds-like-join", test_restore_bonds_like_join);
	g_test_add_func ("/destructible-structure/restore/beside-damage", test_restore_beside_damage);
	g_test_add_func ("/destructible-structure/restore/state-round-trip", test_restore_state_round_trip);
	g_test_add_func ("/destructible-structure/restore/two-peers", test_restore_two_peers);
	g_test_add_func ("/destructible-structure/restore/refused", test_restore_refused);
	g_test_add_func ("/destructible-structure/member-state-signal", test_member_state_signal);
	g_test_add_func ("/destructible-structure/member-integrity", test_member_integrity_values);
	g_test_add_func ("/destructible-structure/restore/same-as-0.18.0", test_restore_same_as_0_18_0);
	g_test_add_func ("/destructible-structure/restore/perf", test_restore_perf);
	g_test_add_func ("/destructible-structure/component-member-state", test_component_member_state);
	g_test_add_func ("/destructible-structure/component-member-state/two-worlds", test_component_member_state_two_worlds);
	g_test_add_func ("/destructible-structure/component-member-state/once-per-step",
	                 test_component_member_state_once_per_step);
	g_test_add_func ("/destructible-structure/component-member-state/removal", test_component_member_state_removal);
	return g_test_run ();
}
