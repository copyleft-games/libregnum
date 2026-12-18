/* test-building-destruction.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgBuildingDestruction (0.17): buildings placed with the building
 * module as members of one destructible structure. The grid-to-world
 * mapping, pieces and their errors, grids followed by their signals, a
 * hut (floor, four walls, roof) standing as one bonded structure, the
 * join budget and its order, walls taken away (the roof holds on what
 * is left, then falls), a blast that destroys a wall (cells freed, one
 * signal), integrity, repair, the support rule, the collapse threshold,
 * save and load (the same structure, the same checksum after the same
 * events), failure paths and determinism.
 *
 * 0.18.0: a repair restores the piece's member in place (no new part:
 * 200 repair cycles leave parts, pieces, names and saved bytes as they
 * were), a piece list written by 0.17.0 (whose repairs were a leave and
 * a join) still loads, and the support rule plugged into a placement
 * system.
 *
 * Headless: no window, no GPU.
 */

#include <glib.h>
#include <math.h>
#include <string.h>
#include <libregnum.h>

#define STEP (1.0 / 60.0)

/* ==========================================================================
 * A building site: physics with a ground plane, a destruction world, a
 * bridge with three levels (floors at 0, walls at 0.2, the roof at 2.6)
 * and the two definitions a hut is made of.
 * ========================================================================== */

typedef struct
{
	LrgDynamicsWorld       *dyn;
	LrgDestructionWorld    *world;
	LrgBuildingDestruction *bridge;
	LrgBuildGrid           *grid[3];
	LrgBuildingDef         *floor;     /* 4 x 4 cells, a slab */
	LrgBuildingDef         *wall;      /* 3 x 1 cells, a block 2.4 m high */
	LrgBuildingInstance    *f;         /* the hut's pieces (borrowed from the grids) */
	LrgBuildingInstance    *w[4];
	LrgBuildingInstance    *r;
	guint                   joined;
	guint                   destroyed;
	guint                   repaired;
	GString                *order;     /* member names in joining order */
	LrgBuildingInstance    *last_destroyed;
	guint                   last_level;
} Site;

static void
on_joined (LrgBuildingDestruction *bridge,
           LrgBuildingInstance    *instance,
           gpointer                user_data)
{
	Site *s = user_data;

	s->joined++;
	g_string_append_printf (s->order, "%s;", lrg_building_destruction_get_member_name (bridge, instance));
}

static void
on_destroyed (LrgBuildingDestruction *bridge,
              LrgBuildingInstance    *instance,
              guint                   level,
              gpointer                user_data)
{
	Site *s = user_data;

	s->destroyed++;
	s->last_level = level;
	g_set_object (&s->last_destroyed, instance);
	/* it is no piece any more when the signal runs */
	g_assert_false (lrg_building_destruction_has_instance (bridge, instance));
}

static void
on_repaired (LrgBuildingDestruction *bridge,
             LrgBuildingInstance    *instance,
             gpointer                user_data)
{
	Site *s = user_data;

	s->repaired++;
	/* the piece is whole when the signal runs */
	g_assert_cmpfloat (lrg_building_destruction_get_integrity (bridge, instance), ==, 1.0);
}

/* site_configure:
 * Everything a bridge needs before pieces are placed; also what a
 * bridge that loads a saved base is given. */
static void
site_configure (Site *s)
{
	g_autoptr(LrgBuildingPiece) slab = lrg_building_piece_new (LRG_BUILDING_PIECE_FLOOR);
	g_autoptr(LrgBuildingPiece) block = lrg_building_piece_new (LRG_BUILDING_PIECE_BLOCK);
	guint                       i;

	lrg_building_destruction_set_level_base (s->bridge, 1, 0.2);
	lrg_building_destruction_set_level_base (s->bridge, 2, 2.6);
	g_assert_true (lrg_building_destruction_set_piece (s->bridge, "floor", slab, NULL));
	block->height = 2.4;
	block->chunks = 6;
	g_assert_true (lrg_building_destruction_set_piece (s->bridge, "wall", block, NULL));
	for (i = 0; i < 3; i++)
		g_assert_true (lrg_building_destruction_add_grid (s->bridge, s->grid[i], i, NULL));
	lrg_building_destruction_add_def (s->bridge, s->floor);
	lrg_building_destruction_add_def (s->bridge, s->wall);
}

static void
site_init (Site *s)
{
	const gfloat up[3] = { 0.0f, 1.0f, 0.0f };
	const gfloat g[3] = { 0.0f, -9.81f, 0.0f };
	guint        ground;
	guint        i;

	memset (s, 0, sizeof *s);
	s->dyn = lrg_dynamics_world_new ();
	lrg_dynamics_world_set_gravity (s->dyn, g, NULL);
	g_assert_true (lrg_dynamics_world_add_plane (s->dyn, up, 0.0f, &ground, NULL));
	s->world = lrg_destruction_world_new ();
	lrg_destruction_world_set_dynamics (s->world, s->dyn);
	s->bridge = lrg_building_destruction_new (s->world, "base");
	for (i = 0; i < 3; i++)
		s->grid[i] = lrg_build_grid_new (8, 8, 32.0);
	s->floor = lrg_building_def_new ("floor");
	lrg_building_def_set_size (s->floor, 4, 4);
	s->wall = lrg_building_def_new ("wall");
	lrg_building_def_set_size (s->wall, 3, 1);
	s->order = g_string_new (NULL);
	g_signal_connect (s->bridge, "piece-joined", G_CALLBACK (on_joined), s);
	g_signal_connect (s->bridge, "piece-destroyed", G_CALLBACK (on_destroyed), s);
	g_signal_connect (s->bridge, "piece-repaired", G_CALLBACK (on_repaired), s);
	site_configure (s);
}

static void
site_clear (Site *s)
{
	guint i;

	g_clear_object (&s->bridge);
	for (i = 0; i < 3; i++)
		g_clear_object (&s->grid[i]);
	g_clear_object (&s->floor);
	g_clear_object (&s->wall);
	g_clear_object (&s->last_destroyed);
	g_clear_object (&s->world);
	g_clear_object (&s->dyn);
	g_string_free (s->order, TRUE);
}

/* site_step:
 * The fixed step of a game: physics, destruction, then the bridge. */
static void
site_step (Site  *s,
           guint  n)
{
	guint i;

	for (i = 0; i < n; i++)
	{
		lrg_dynamics_world_step (s->dyn, (gfloat) STEP, NULL, NULL);
		lrg_destruction_world_step (s->world, STEP);
		lrg_building_destruction_step (s->bridge);
	}
}

/* put:
 * Places a building on a level's grid (the bridge follows the grid). */
static LrgBuildingInstance *
put (Site           *s,
     guint           level,
     LrgBuildingDef *def,
     gint            x,
     gint            y,
     LrgRotation     rotation)
{
	g_autoptr(LrgBuildingInstance) instance = lrg_building_instance_new (def, x, y);

	lrg_building_instance_set_rotation (instance, rotation);
	g_assert_true (lrg_build_grid_can_place (s->grid[level], def, x, y, rotation));
	g_assert_true (lrg_build_grid_place_building (s->grid[level], instance));
	/* the grid holds it */
	return instance;
}

/* The four walls as a pinwheel round the 4 x 4 floor: each covers three
 * cells of one side and the next wall's end closes the corner. */
static const gint        wall_x[4] = { 0, 3, 1, 0 };
static const gint        wall_y[4] = { 0, 0, 3, 1 };
static const LrgRotation wall_rot[4] = { LRG_ROTATION_0, LRG_ROTATION_90, LRG_ROTATION_180, LRG_ROTATION_270 };

/* site_build_hut:
 * A floor, four walls and a roof, placed in that order (queued). */
static void
site_build_hut (Site *s)
{
	guint i;

	s->f = put (s, 0, s->floor, 0, 0, LRG_ROTATION_0);
	for (i = 0; i < 4; i++)
		s->w[i] = put (s, 1, s->wall, wall_x[i], wall_y[i], wall_rot[i]);
	s->r = put (s, 2, s->floor, 0, 0, LRG_ROTATION_0);
}

/* grid_count:
 * The buildings on a grid. */
static guint
grid_count (LrgBuildGrid *grid)
{
	g_autoptr(GPtrArray) all = lrg_build_grid_get_all_buildings (grid);

	return all->len;
}

static LrgDestructibleMesh *
site_mesh (Site *s)
{
	return lrg_destructible_structure_get_mesh (lrg_building_destruction_get_structure (s->bridge));
}

/* cross_bonds:
 * The unbroken bonds between chunks of two pieces. */
static guint
cross_bonds (Site                *s,
             LrgBuildingInstance *a,
             LrgBuildingInstance *b)
{
	LrgDestructibleStructure *st = lrg_building_destruction_get_structure (s->bridge);
	LrgDestructibleMesh      *mesh = site_mesh (s);
	LrgStressSolver          *solver = lrg_destructible_mesh_get_stress_solver (mesh);
	guint                     pa = lrg_destructible_structure_get_member_part (
	                              st, lrg_building_destruction_get_member_name (s->bridge, a));
	guint                     pb = lrg_destructible_structure_get_member_part (
	                              st, lrg_building_destruction_get_member_name (s->bridge, b));
	guint                     n = 0;
	guint                     i;

	g_assert_cmpuint (pa, !=, LRG_STRESS_SOLVER_NONE);
	g_assert_cmpuint (pb, !=, LRG_STRESS_SOLVER_NONE);
	for (i = 0; i < lrg_stress_solver_get_bond_count (solver); i++)
	{
		guint na = 0;
		guint nb = 0;
		guint qa = 0;
		guint qb = 0;

		if (lrg_stress_solver_is_bond_broken (solver, i) || !lrg_stress_solver_get_bond_nodes (solver, i, &na, &nb))
			continue;
		if (lrg_destructible_mesh_get_chunk (mesh, na, &qa) == NULL ||
		    lrg_destructible_mesh_get_chunk (mesh, nb, &qb) == NULL)
			continue;
		if ((qa == pa && qb == pb) || (qa == pb && qb == pa))
			n++;
	}
	return n;
}

/* blast_south_wall:
 * A charge outside the south wall (cells 1..3 of row 3), strong enough
 * to take the whole wall. */
static void
blast_south_wall (Site *s)
{
	const gdouble             at[3] = { 2.5, 1.4, 4.3 };
	g_autoptr(LrgDamageEvent) ev = lrg_damage_event_new_explosion (at, 2.5, 1.0e6);

	g_assert_cmpuint (lrg_destruction_world_apply_damage (s->world, ev, NULL), ==, 1);
}

/* ==========================================================================
 * Tests
 * ========================================================================== */

/* The boxed piece and its kinds. */
static void
test_piece (void)
{
	g_autoptr(LrgBuildingPiece)       wall = lrg_building_piece_new (LRG_BUILDING_PIECE_WALL);
	g_autoptr(LrgBuildingPiece)       floor = lrg_building_piece_new (LRG_BUILDING_PIECE_FLOOR);
	g_autoptr(LrgBuildingPiece)       pillar = lrg_building_piece_new (LRG_BUILDING_PIECE_PILLAR);
	g_autoptr(LrgBuildingPiece)       block = lrg_building_piece_new (LRG_BUILDING_PIECE_BLOCK);
	g_autoptr(LrgBuildingPiece)       copy = NULL;
	g_autoptr(LrgDestructionMaterial) wood = lrg_destruction_material_new_preset ("wood", NULL);
	LrgBuildingPiece                 *boxed;
	GEnumClass                       *klass;

	g_assert_true (G_TYPE_IS_BOXED (LRG_TYPE_BUILDING_PIECE));
	g_assert_true (G_TYPE_IS_ENUM (LRG_TYPE_BUILDING_PIECE_KIND));
	klass = g_type_class_ref (LRG_TYPE_BUILDING_PIECE_KIND);
	g_assert_cmpuint (klass->n_values, ==, 4);
	g_assert_cmpstr (g_enum_get_value (klass, LRG_BUILDING_PIECE_PILLAR)->value_nick, ==, "pillar");
	g_type_class_unref (klass);

	/* the defaults of each kind */
	g_assert_cmpint (wall->kind, ==, LRG_BUILDING_PIECE_WALL);
	g_assert_cmpfloat (wall->height, ==, 2.4);
	g_assert_cmpfloat (wall->thickness, ==, 0.2);
	g_assert_cmpuint (wall->chunks, ==, 8);
	g_assert_cmpfloat (floor->height, ==, 0.2);
	g_assert_cmpfloat (pillar->thickness, ==, 0.3);
	g_assert_cmpfloat (block->height, ==, 1.0);
	g_assert_cmpstr (block->material, ==, "concrete");
	g_assert_null (block->material_object);
	g_assert_false (block->anchored);
	g_assert_cmpuint (block->seed, ==, 1);

	/* materials: a preset name, an object, back to the default */
	lrg_building_piece_set_material (wall, "stone");
	g_assert_cmpstr (wall->material, ==, "stone");
	lrg_building_piece_set_material_object (wall, wood);
	g_assert_true (wall->material_object == wood);
	copy = lrg_building_piece_copy (wall);
	g_assert_true (copy->material_object == wood);
	g_assert_cmpstr (copy->material, ==, "stone");
	g_assert_true (copy->material != wall->material);
	g_assert_cmpuint (copy->chunks, ==, wall->chunks);
	lrg_building_piece_set_material (wall, NULL);
	g_assert_cmpstr (wall->material, ==, "concrete");
	g_assert_null (wall->material_object);
	lrg_building_piece_set_material_object (copy, NULL);
	g_assert_null (copy->material_object);

	/* as a boxed value */
	boxed = g_boxed_copy (LRG_TYPE_BUILDING_PIECE, pillar);
	g_assert_cmpint (boxed->kind, ==, LRG_BUILDING_PIECE_PILLAR);
	g_boxed_free (LRG_TYPE_BUILDING_PIECE, boxed);
	lrg_building_piece_free (NULL);
}

/* Grid cell + level -> world, and the box of every kind and rotation. */
static void
test_mapping (void)
{
	Site                        s;
	g_autoptr(LrgBuildingDef)   thin = lrg_building_def_new ("thin");
	g_autoptr(LrgBuildingDef)   post = lrg_building_def_new ("post");
	g_autoptr(LrgBuildingPiece) wall = lrg_building_piece_new (LRG_BUILDING_PIECE_WALL);
	g_autoptr(LrgBuildingPiece) pillar = lrg_building_piece_new (LRG_BUILDING_PIECE_PILLAR);
	g_autoptr(LrgDestructionWorld) got_world = NULL;
	g_autoptr(LrgDestructibleStructure) got_structure = NULL;
	g_autofree gchar           *got_id = NULL;
	gdouble                     p[3];
	gdouble                     lo[3];
	gdouble                     hi[3];
	gdouble                     ox;
	gdouble                     oy;
	gdouble                     oz;
	gdouble                     cell = 0.0;
	gdouble                     lh = 0.0;
	gdouble                     thr = -1.0;
	guint                       joins = 0;
	gint                        cx;
	gint                        cy;

	site_init (&s);

	/* construction and properties */
	g_assert_true (lrg_building_destruction_get_world (s.bridge) == s.world);
	g_assert_cmpstr (lrg_destructible_structure_get_id (lrg_building_destruction_get_structure (s.bridge)), ==, "base");
	g_object_get (s.bridge, "world", &got_world, "structure", &got_structure, "structure-id", &got_id, "cell-size",
	              &cell, "level-height", &lh, "max-joins-per-step", &joins, "collapse-threshold", &thr, NULL);
	g_assert_true (got_world == s.world);
	g_assert_true (got_structure == lrg_building_destruction_get_structure (s.bridge));
	g_assert_cmpstr (got_id, ==, "base");
	g_assert_cmpfloat (cell, ==, 1.0);
	g_assert_cmpfloat (lh, ==, 3.0);
	g_assert_cmpuint (joins, ==, 4);
	g_assert_cmpfloat (thr, ==, 0.0);

	/* the defaults: origin 0, 1 m cells, levels 3 m apart */
	lrg_building_destruction_get_origin (s.bridge, &ox, &oy, &oz);
	g_assert_cmpfloat (ox, ==, 0.0);
	g_assert_cmpfloat (oy, ==, 0.0);
	g_assert_cmpfloat (oz, ==, 0.0);
	g_assert_cmpfloat (lrg_building_destruction_get_cell_size (s.bridge), ==, 1.0);
	g_assert_cmpfloat (lrg_building_destruction_get_level_height (s.bridge), ==, 3.0);
	g_assert_cmpfloat (lrg_building_destruction_get_level_base (s.bridge, 0), ==, 0.0);
	g_assert_cmpfloat (lrg_building_destruction_get_level_base (s.bridge, 1), ==, 0.2);
	g_assert_cmpfloat (lrg_building_destruction_get_level_base (s.bridge, 5), ==, 15.0);

	/* an origin, 2 m cells: grid x -> world X, grid y -> world Z, the
	 * level -> world Y */
	lrg_building_destruction_set_origin (s.bridge, 10.0, 1.0, -20.0);
	lrg_building_destruction_set_cell_size (s.bridge, 2.0);
	lrg_building_destruction_set_level_height (s.bridge, 4.0);
	g_object_get (s.bridge, "cell-size", &cell, NULL);
	g_assert_cmpfloat (cell, ==, 2.0);
	lrg_building_destruction_get_origin (s.bridge, &ox, NULL, NULL);
	g_assert_cmpfloat (ox, ==, 10.0);
	lrg_building_destruction_cell_to_world (s.bridge, 3, 5, 0, p);
	g_assert_cmpfloat (p[0], ==, 16.0);
	g_assert_cmpfloat (p[1], ==, 1.0);
	g_assert_cmpfloat (p[2], ==, -10.0);
	lrg_building_destruction_cell_to_world (s.bridge, -1, 0, 2, p);
	g_assert_cmpfloat (p[0], ==, 8.0);
	g_assert_cmpfloat (p[1], ==, 3.6);
	lrg_building_destruction_cell_to_world (s.bridge, 0, 0, 4, p);
	g_assert_cmpfloat (p[1], ==, 17.0);

	/* world -> cell: floor division */
	lrg_building_destruction_world_to_cell (s.bridge, 16.5, -9.5, &cx, &cy);
	g_assert_cmpint (cx, ==, 3);
	g_assert_cmpint (cy, ==, 5);
	lrg_building_destruction_world_to_cell (s.bridge, 9.0, -20.5, &cx, &cy);
	g_assert_cmpint (cx, ==, -1);
	g_assert_cmpint (cy, ==, -1);
	lrg_building_destruction_world_to_cell (s.bridge, 10.0, -20.0, &cx, NULL);
	g_assert_cmpint (cx, ==, 0);

	/* a floor: the whole footprint (4 x 4 cells of 2 m), 0.2 m thick */
	lrg_building_destruction_get_piece_bounds (s.bridge, s.floor, 1, 2, LRG_ROTATION_0, 0, lo, hi);
	g_assert_cmpfloat (lo[0], ==, 12.0);
	g_assert_cmpfloat (hi[0], ==, 20.0);
	g_assert_cmpfloat (lo[1], ==, 1.0);
	g_assert_cmpfloat_with_epsilon (hi[1], 1.2, 1e-12);
	g_assert_cmpfloat (lo[2], ==, -16.0);
	g_assert_cmpfloat (hi[2], ==, -8.0);

	/* a block 3 x 1: the footprint swaps at 90 degrees */
	lrg_building_destruction_get_piece_bounds (s.bridge, s.wall, 0, 0, LRG_ROTATION_90, 1, lo, hi);
	g_assert_cmpfloat (hi[0] - lo[0], ==, 2.0);
	g_assert_cmpfloat (hi[2] - lo[2], ==, 6.0);
	g_assert_cmpfloat_with_epsilon (lo[1], 1.2, 1e-12);
	g_assert_cmpfloat_with_epsilon (hi[1], 3.6, 1e-12);

	/* a thin wall 2 x 1 on each edge of its footprint */
	lrg_building_def_set_size (thin, 2, 1);
	wall->thickness = 0.25;
	g_assert_true (lrg_building_destruction_set_piece (s.bridge, "thin", wall, NULL));
	lrg_building_destruction_get_piece_bounds (s.bridge, thin, 0, 0, LRG_ROTATION_0, 0, lo, hi);
	g_assert_cmpfloat (lo[0], ==, 10.0);
	g_assert_cmpfloat (hi[0], ==, 14.0);
	g_assert_cmpfloat (lo[2], ==, -20.0);
	g_assert_cmpfloat (hi[2], ==, -19.75);
	g_assert_cmpfloat_with_epsilon (hi[1] - lo[1], 2.4, 1e-12);
	lrg_building_destruction_get_piece_bounds (s.bridge, thin, 0, 0, LRG_ROTATION_180, 0, lo, hi);
	g_assert_cmpfloat (lo[2], ==, -18.25);
	g_assert_cmpfloat (hi[2], ==, -18.0);
	lrg_building_destruction_get_piece_bounds (s.bridge, thin, 0, 0, LRG_ROTATION_90, 0, lo, hi);
	/* footprint 1 x 2 cells; the wall on its high X edge */
	g_assert_cmpfloat (lo[0], ==, 11.75);
	g_assert_cmpfloat (hi[0], ==, 12.0);
	g_assert_cmpfloat (lo[2], ==, -20.0);
	g_assert_cmpfloat (hi[2], ==, -16.0);
	lrg_building_destruction_get_piece_bounds (s.bridge, thin, 0, 0, LRG_ROTATION_270, 0, lo, hi);
	g_assert_cmpfloat (lo[0], ==, 10.0);
	g_assert_cmpfloat (hi[0], ==, 10.25);

	/* a wall thicker than its cell fills the cell, no more */
	wall->thickness = 9.0;
	g_assert_true (lrg_building_destruction_set_piece (s.bridge, "thin", wall, NULL));
	lrg_building_destruction_get_piece_bounds (s.bridge, thin, 0, 0, LRG_ROTATION_0, 0, lo, hi);
	g_assert_cmpfloat (hi[2] - lo[2], ==, 2.0);

	/* a pillar: centred in its cell */
	pillar->thickness = 0.5;
	g_assert_true (lrg_building_destruction_set_piece (s.bridge, "post", pillar, NULL));
	lrg_building_destruction_get_piece_bounds (s.bridge, post, 2, 0, LRG_ROTATION_0, 0, lo, hi);
	g_assert_cmpfloat (lo[0], ==, 14.75);
	g_assert_cmpfloat (hi[0], ==, 15.25);
	g_assert_cmpfloat (lo[2], ==, -19.25);
	g_assert_cmpfloat (hi[2], ==, -18.75);

	site_clear (&s);
}

/* Pieces per definition, the default piece, refused pieces, definitions. */
static void
test_pieces_and_defs (void)
{
	Site                        s;
	g_autoptr(LrgBuildingPiece) piece = lrg_building_piece_new (LRG_BUILDING_PIECE_WALL);
	g_autoptr(LrgBuildingDef)   other = lrg_building_def_new ("other");
	g_autoptr(LrgBuildingDef)   other2 = lrg_building_def_new ("other");
	g_autoptr(GError)           error = NULL;
	const LrgBuildingPiece     *got;
	gdouble                     lo[3];
	gdouble                     hi[3];

	site_init (&s);

	/* a definition without a piece: the default, a 1 m block */
	got = lrg_building_destruction_get_piece (s.bridge, "other");
	g_assert_true (got == lrg_building_destruction_get_default_piece (s.bridge));
	g_assert_cmpint (got->kind, ==, LRG_BUILDING_PIECE_BLOCK);
	g_assert_cmpfloat (got->height, ==, 1.0);
	g_assert_true (lrg_building_destruction_get_piece (s.bridge, NULL) == got);
	lrg_building_destruction_get_piece_bounds (s.bridge, other, 0, 0, LRG_ROTATION_0, 0, lo, hi);
	g_assert_cmpfloat (hi[1] - lo[1], ==, 1.0);
	g_assert_cmpfloat (hi[0] - lo[0], ==, 1.0);

	/* its own piece (copied), and back */
	piece->height = 3.0;
	g_assert_true (lrg_building_destruction_set_piece (s.bridge, "other", piece, &error));
	g_assert_no_error (error);
	got = lrg_building_destruction_get_piece (s.bridge, "other");
	g_assert_true (got != piece);
	g_assert_cmpint (got->kind, ==, LRG_BUILDING_PIECE_WALL);
	g_assert_cmpfloat (got->height, ==, 3.0);
	g_assert_true (lrg_building_destruction_set_piece (s.bridge, "other", NULL, NULL));
	g_assert_true (lrg_building_destruction_get_piece (s.bridge, "other") ==
	               lrg_building_destruction_get_default_piece (s.bridge));

	/* refused pieces change nothing */
	piece->height = 0.0;
	g_assert_false (lrg_building_destruction_set_piece (s.bridge, "other", piece, &error));
	g_assert_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_INVALID_ARGUMENT);
	g_clear_error (&error);
	piece->height = NAN;
	g_assert_false (lrg_building_destruction_set_piece (s.bridge, "other", piece, &error));
	g_assert_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_INVALID_ARGUMENT);
	g_clear_error (&error);
	piece->height = 2.0;
	piece->thickness = -1.0;
	g_assert_false (lrg_building_destruction_set_piece (s.bridge, "other", piece, &error));
	g_assert_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_INVALID_ARGUMENT);
	g_clear_error (&error);
	piece->thickness = 0.2;
	piece->chunks = 0;
	g_assert_false (lrg_building_destruction_set_piece (s.bridge, "other", piece, &error));
	g_assert_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_INVALID_ARGUMENT);
	g_clear_error (&error);
	piece->chunks = LRG_FRACTURE_MAX_CHUNKS + 1;
	g_assert_false (lrg_building_destruction_set_piece (s.bridge, "other", piece, NULL));
	piece->chunks = 4;
	lrg_building_piece_set_material (piece, "unobtainium");
	g_assert_false (lrg_building_destruction_set_piece (s.bridge, "other", piece, &error));
	g_assert_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_NOT_FOUND);
	g_clear_error (&error);
	g_assert_false (lrg_building_destruction_set_default_piece (s.bridge, piece, &error));
	g_assert_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_NOT_FOUND);
	g_clear_error (&error);
	g_assert_true (lrg_building_destruction_get_piece (s.bridge, "other") ==
	               lrg_building_destruction_get_default_piece (s.bridge));
	g_assert_cmpint (lrg_building_destruction_get_default_piece (s.bridge)->kind, ==, LRG_BUILDING_PIECE_BLOCK);

	/* a new default */
	lrg_building_piece_set_material (piece, "wood");
	g_assert_true (lrg_building_destruction_set_default_piece (s.bridge, piece, NULL));
	g_assert_cmpint (lrg_building_destruction_get_default_piece (s.bridge)->kind, ==, LRG_BUILDING_PIECE_WALL);
	g_assert_cmpstr (lrg_building_destruction_get_piece (s.bridge, "anything")->material, ==, "wood");

	/* definitions by id; a later one of the same id replaces */
	g_assert_true (lrg_building_destruction_lookup_def (s.bridge, "floor") == s.floor);
	g_assert_null (lrg_building_destruction_lookup_def (s.bridge, "other"));
	g_assert_null (lrg_building_destruction_lookup_def (s.bridge, NULL));
	lrg_building_destruction_add_def (s.bridge, other);
	lrg_building_destruction_add_def (s.bridge, other);
	g_assert_true (lrg_building_destruction_lookup_def (s.bridge, "other") == other);
	lrg_building_destruction_add_def (s.bridge, other2);
	g_assert_true (lrg_building_destruction_lookup_def (s.bridge, "other") == other2);

	site_clear (&s);
}

/* Grids per level, followed and no longer followed. */
static void
test_grids (void)
{
	Site                    s;
	g_autoptr(LrgBuildGrid) extra = lrg_build_grid_new (4, 4, 16.0);
	g_autoptr(GError)       error = NULL;
	LrgBuildingInstance    *a;
	LrgBuildingInstance    *b;

	site_init (&s);
	g_assert_true (lrg_building_destruction_get_grid (s.bridge, 0) == s.grid[0]);
	g_assert_true (lrg_building_destruction_get_grid (s.bridge, 2) == s.grid[2]);
	g_assert_null (lrg_building_destruction_get_grid (s.bridge, 7));

	/* a level has one grid, a grid one level */
	g_assert_false (lrg_building_destruction_add_grid (s.bridge, extra, 0, &error));
	g_assert_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_DUPLICATE);
	g_clear_error (&error);
	g_assert_false (lrg_building_destruction_add_grid (s.bridge, s.grid[0], 9, &error));
	g_assert_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_DUPLICATE);
	g_clear_error (&error);
	g_assert_true (lrg_building_destruction_add_grid (s.bridge, extra, 9, NULL));
	g_assert_true (lrg_building_destruction_get_grid (s.bridge, 9) == extra);

	/* placed on a followed grid: a piece of that grid's level */
	a = put (&s, 0, s.floor, 0, 0, LRG_ROTATION_0);
	g_assert_true (lrg_building_destruction_has_instance (s.bridge, a));
	g_assert_cmpstr (lrg_building_destruction_get_member_name (s.bridge, a), ==, "L0:0,0:floor");

	/* no longer followed: its pieces stay, new buildings are no pieces,
	 * removals are not seen */
	g_assert_true (lrg_building_destruction_remove_grid (s.bridge, 0));
	g_assert_false (lrg_building_destruction_remove_grid (s.bridge, 0));
	g_assert_false (lrg_building_destruction_remove_grid (s.bridge, 77));
	g_assert_null (lrg_building_destruction_get_grid (s.bridge, 0));
	g_assert_true (lrg_building_destruction_has_instance (s.bridge, a));
	b = put (&s, 0, s.floor, 4, 4, LRG_ROTATION_0);
	g_assert_false (lrg_building_destruction_has_instance (s.bridge, b));
	g_object_ref (a);
	g_assert_true (lrg_build_grid_remove_building (s.grid[0], a));
	g_assert_true (lrg_building_destruction_has_instance (s.bridge, a));
	g_assert_true (lrg_building_destruction_remove_instance (s.bridge, a));
	g_object_unref (a);
	/* the level keeps its base and takes a grid again */
	g_assert_true (lrg_building_destruction_add_grid (s.bridge, s.grid[0], 0, NULL));

	site_clear (&s);
}

/* A floor, four walls and a roof: one standing structure, bonded. */
static void
test_hut (void)
{
	Site                      s;
	LrgDestructibleStructure *st;
	LrgDestructibleMesh      *mesh;
	guint                     i;

	site_init (&s);
	st = lrg_building_destruction_get_structure (s.bridge);
	lrg_building_destruction_set_max_joins_per_step (s.bridge, 0);
	site_build_hut (&s);

	/* placed is queued: nothing stands before the first step */
	g_assert_cmpuint (lrg_building_destruction_get_piece_count (s.bridge), ==, 6);
	g_assert_cmpuint (lrg_building_destruction_get_pending_count (s.bridge), ==, 6);
	g_assert_false (lrg_building_destruction_is_joined (s.bridge, s.f));
	g_assert_cmpfloat (lrg_building_destruction_get_integrity (s.bridge, s.f), ==, 1.0);
	g_assert_cmpuint (lrg_destruction_world_get_count (s.world), ==, 0);
	g_assert_false (lrg_destructible_structure_is_standing (st));

	g_assert_cmpuint (lrg_building_destruction_step (s.bridge), ==, 6);
	g_assert_cmpuint (s.joined, ==, 6);
	g_assert_cmpuint (lrg_building_destruction_get_pending_count (s.bridge), ==, 0);
	g_assert_true (lrg_building_destruction_is_joined (s.bridge, s.r));

	/* one destructible in the world, six members */
	mesh = site_mesh (&s);
	g_assert_cmpuint (lrg_destruction_world_get_count (s.world), ==, 1);
	g_assert_true (lrg_destruction_world_lookup (s.world, "base") == LRG_DESTRUCTIBLE (mesh));
	g_assert_true (lrg_destructible_structure_is_standing (st));
	g_assert_cmpuint (lrg_destructible_structure_get_member_count (st), ==, 6);
	g_assert_true (lrg_destructible_structure_has_member (st, "L0:0,0:floor"));
	g_assert_true (lrg_destructible_structure_has_member (st, "L1:3,0:wall"));
	g_assert_true (lrg_destructible_structure_has_member (st, "L2:0,0:floor"));
	g_assert_true (lrg_building_destruction_lookup_instance (s.bridge, "L1:1,3:wall") == s.w[2]);
	g_assert_null (lrg_building_destruction_lookup_instance (s.bridge, "L1:9,9:wall"));
	g_assert_null (lrg_building_destruction_lookup_instance (s.bridge, NULL));
	/* 6 chunks a floor, 6 a wall */
	g_assert_cmpuint (lrg_destructible_mesh_get_chunk_count (mesh), ==, 36);

	/* the bonds: every wall stands on the floor and carries the roof,
	 * neighbouring walls hold each other at the corners, and the roof
	 * does not touch the floor */
	for (i = 0; i < 4; i++)
	{
		g_assert_cmpuint (cross_bonds (&s, s.f, s.w[i]), >, 0);
		g_assert_cmpuint (cross_bonds (&s, s.r, s.w[i]), >, 0);
		g_assert_cmpuint (cross_bonds (&s, s.w[i], s.w[(i + 1) % 4]), >, 0);
	}
	g_assert_cmpuint (cross_bonds (&s, s.f, s.r), ==, 0);
	g_assert_cmpuint (cross_bonds (&s, s.w[0], s.w[2]), ==, 0);

	/* five seconds later it all stands: the roof did not fall */
	site_step (&s, 300);
	g_assert_cmpuint (lrg_destructible_mesh_count_chunks (mesh, LRG_DESTRUCTION_CHUNK_ATTACHED), ==, 36);
	g_assert_cmpint (lrg_destructible_get_state (LRG_DESTRUCTIBLE (mesh)), ==, LRG_DESTRUCTIBLE_STATE_INTACT);
	g_assert_cmpfloat (lrg_building_destruction_get_integrity (s.bridge, s.r), ==, 1.0);
	g_assert_cmpuint (s.destroyed, ==, 0);
	g_assert_cmpuint (lrg_building_destruction_get_piece_count (s.bridge), ==, 6);
	g_assert_true (lrg_build_grid_get_building_at (s.grid[2], 3, 3) == s.r);

	site_clear (&s);
}

/* The join budget: so many a step, in the order placed. */
static void
test_join_budget (void)
{
	Site                 s;
	LrgBuildingInstance *extra;
	guint                got = 0;

	site_init (&s);
	lrg_building_destruction_set_max_joins_per_step (s.bridge, 2);
	g_assert_cmpuint (lrg_building_destruction_get_max_joins_per_step (s.bridge), ==, 2);
	g_object_get (s.bridge, "max-joins-per-step", &got, NULL);
	g_assert_cmpuint (got, ==, 2);
	site_build_hut (&s);

	/* two a step: floor and first wall, then two walls... */
	g_assert_cmpuint (lrg_building_destruction_step (s.bridge), ==, 2);
	g_assert_cmpuint (lrg_building_destruction_get_pending_count (s.bridge), ==, 4);
	g_assert_true (lrg_building_destruction_is_joined (s.bridge, s.f));
	g_assert_true (lrg_building_destruction_is_joined (s.bridge, s.w[0]));
	g_assert_false (lrg_building_destruction_is_joined (s.bridge, s.w[1]));
	g_assert_cmpstr (s.order->str, ==, "L0:0,0:floor;L1:0,0:wall;");
	g_assert_cmpuint (lrg_destructible_structure_get_member_count (lrg_building_destruction_get_structure (s.bridge)),
	                  ==, 2);

	/* a queued piece that is removed leaves the queue and never joins */
	g_object_ref (s.w[1]);
	g_assert_true (lrg_build_grid_remove_building (s.grid[1], s.w[1]));
	g_assert_false (lrg_building_destruction_has_instance (s.bridge, s.w[1]));
	g_object_unref (s.w[1]);
	g_assert_cmpuint (lrg_building_destruction_get_pending_count (s.bridge), ==, 3);

	g_assert_cmpuint (lrg_building_destruction_step (s.bridge), ==, 2);
	g_assert_cmpstr (s.order->str, ==, "L0:0,0:floor;L1:0,0:wall;L1:1,3:wall;L1:0,1:wall;");
	/* a piece placed now queues behind the roof */
	extra = put (&s, 0, s.wall, 4, 0, LRG_ROTATION_0);
	g_assert_cmpuint (lrg_building_destruction_step (s.bridge), ==, 2);
	g_assert_cmpstr (s.order->str, ==,
	                 "L0:0,0:floor;L1:0,0:wall;L1:1,3:wall;L1:0,1:wall;L2:0,0:floor;L0:4,0:wall;");
	g_assert_true (lrg_building_destruction_is_joined (s.bridge, extra));
	g_assert_cmpuint (lrg_building_destruction_step (s.bridge), ==, 0);
	g_assert_cmpuint (s.joined, ==, 6);

	/* flush: everything at once, whatever the budget */
	put (&s, 0, s.wall, 4, 1, LRG_ROTATION_0);
	put (&s, 0, s.wall, 4, 2, LRG_ROTATION_0);
	put (&s, 0, s.wall, 4, 3, LRG_ROTATION_0);
	g_assert_cmpuint (lrg_building_destruction_get_pending_count (s.bridge), ==, 3);
	g_assert_cmpuint (lrg_building_destruction_flush (s.bridge), ==, 3);
	g_assert_cmpuint (lrg_building_destruction_get_pending_count (s.bridge), ==, 0);
	g_assert_cmpuint (lrg_building_destruction_flush (s.bridge), ==, 0);

	site_clear (&s);
}

/* Walls taken away with the placement system: they drop in place; the
 * roof holds on what is left and falls when nothing is. */
static void
test_remove_walls (void)
{
	Site                          s;
	g_autoptr(LrgPlacementSystem) placement = NULL;
	LrgDestructibleStructure     *st;
	guint                         i;

	site_init (&s);
	st = lrg_building_destruction_get_structure (s.bridge);
	placement = lrg_placement_system_new (s.grid[1]);
	site_build_hut (&s);
	site_step (&s, 30);
	g_assert_cmpuint (lrg_destructible_structure_get_member_count (st), ==, 6);

	/* two walls demolished: their members leave, their cells are free */
	g_object_ref (s.w[0]);
	g_assert_true (lrg_placement_system_demolish_at (placement, 0, 0) == s.w[0]);
	g_assert_false (lrg_building_destruction_has_instance (s.bridge, s.w[0]));
	g_assert_cmpfloat (lrg_building_destruction_get_integrity (s.bridge, s.w[0]), ==, 0.0);
	g_object_unref (s.w[0]);
	g_assert_nonnull (lrg_placement_system_demolish_at (placement, 3, 1));
	g_assert_cmpuint (lrg_destructible_structure_get_member_count (st), ==, 4);
	g_assert_false (lrg_destructible_structure_has_member (st, "L1:0,0:wall"));
	g_assert_false (lrg_destructible_structure_has_member (st, "L1:3,0:wall"));
	g_assert_cmpuint (lrg_building_destruction_get_piece_count (s.bridge), ==, 4);

	/* the roof holds on the two walls that are left */
	site_step (&s, 300);
	g_assert_true (lrg_building_destruction_has_instance (s.bridge, s.r));
	g_assert_cmpfloat (lrg_building_destruction_get_integrity (s.bridge, s.r), ==, 1.0);
	g_assert_cmpuint (lrg_destructible_structure_count_member_chunks (st, "L2:0,0:floor",
	                                                                  LRG_DESTRUCTION_CHUNK_ATTACHED), ==, 6);
	g_assert_cmpuint (s.destroyed, ==, 0);

	/* the last two go: nothing carries the roof, it falls and is
	 * destroyed, once; its cells on the roof's grid are free */
	g_assert_nonnull (lrg_placement_system_demolish_at (placement, 1, 3));
	g_assert_nonnull (lrg_placement_system_demolish_at (placement, 0, 1));
	g_object_ref (s.r);
	site_step (&s, 120);
	g_assert_cmpuint (s.destroyed, ==, 1);
	g_assert_true (s.last_destroyed == s.r);
	g_assert_cmpuint (s.last_level, ==, 2);
	g_assert_false (lrg_building_destruction_has_instance (s.bridge, s.r));
	g_assert_false (lrg_destructible_structure_has_member (st, "L2:0,0:floor"));
	for (i = 0; i < 4; i++)
		g_assert_null (lrg_build_grid_get_building_at (s.grid[2], (gint) i, (gint) i));
	g_assert_true (lrg_build_grid_is_area_free (s.grid[2], 0, 0, 4, 4));
	g_object_unref (s.r);
	/* the floor stands (the roof landed on it: it may be damaged) */
	g_assert_true (lrg_building_destruction_has_instance (s.bridge, s.f));
	g_assert_cmpfloat (lrg_building_destruction_get_integrity (s.bridge, s.f), >, 0.0);
	g_assert_cmpuint (lrg_building_destruction_get_piece_count (s.bridge), ==, 1);
	site_step (&s, 60);
	g_assert_cmpuint (s.destroyed, ==, 1);

	site_clear (&s);
}

/* A blast: the wall it takes frees its cells and is reported once; the
 * pieces round it are damaged; repair makes one whole and bonded again;
 * the destroyed wall can be placed again. */
static void
test_blast_and_repair (void)
{
	Site                          s;
	g_autoptr(LrgPlacementSystem) placement = NULL;
	g_autoptr(LrgBuildingInstance) stranger = NULL;
	g_autoptr(GError)             error = NULL;
	LrgBuildingInstance          *again;
	LrgBuildingInstance          *queued;
	gdouble                       before;
	guint                         part_before;
	guint                         part_after;
	guint                         joined_before;
	guint                         parts_before;
	g_autoptr(GBytes)             saved_before = NULL;
	g_autoptr(GBytes)             saved_after = NULL;

	site_init (&s);
	placement = lrg_placement_system_new (s.grid[1]);
	site_build_hut (&s);
	site_step (&s, 30);
	g_object_ref (s.w[2]);

	/* integrity falls with the damage, at once */
	blast_south_wall (&s);
	g_assert_cmpfloat (lrg_building_destruction_get_integrity (s.bridge, s.w[0]), ==, 1.0);
	g_assert_cmpfloat (lrg_building_destruction_get_integrity (s.bridge, s.w[1]), <, 1.0);
	g_assert_cmpfloat (lrg_building_destruction_get_integrity (s.bridge, s.w[1]), >, 0.0);
	g_assert_cmpfloat (lrg_building_destruction_get_integrity (s.bridge, s.w[2]), ==, 0.0);
	/* destroyed pieces are found by the step, not by the blast */
	g_assert_cmpuint (s.destroyed, ==, 0);
	g_assert_true (lrg_build_grid_get_building_at (s.grid[1], 2, 3) == s.w[2]);

	site_step (&s, 1);
	g_assert_cmpuint (s.destroyed, ==, 1);
	g_assert_true (s.last_destroyed == s.w[2]);
	g_assert_false (lrg_building_destruction_has_instance (s.bridge, s.w[2]));
	g_assert_true (lrg_build_grid_is_area_free (s.grid[1], 1, 3, 3, 1));
	g_assert_true (lrg_build_grid_get_building_at (s.grid[1], 3, 2) == s.w[1]);
	site_step (&s, 240);
	g_assert_cmpuint (s.destroyed, ==, 1);
	g_assert_cmpuint (lrg_building_destruction_get_piece_count (s.bridge), ==, 5);

	/* a destroyed piece cannot be repaired, nor a stranger */
	g_assert_false (lrg_building_destruction_repair (s.bridge, s.w[2], &error));
	g_assert_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_NOT_FOUND);
	g_clear_error (&error);
	stranger = lrg_building_instance_new (s.wall, 0, 0);
	g_assert_false (lrg_building_destruction_repair (s.bridge, stranger, NULL));
	g_assert_false (lrg_building_destruction_repair (s.bridge, NULL, NULL));
	g_object_unref (s.w[2]);

	/* repair: the damaged east wall is whole again in place: the same
	 * member, the same part of the mesh, bonded to the floor it stands
	 * on. No part is added and nothing "joins". */
	before = lrg_building_destruction_get_integrity (s.bridge, s.w[1]);
	g_assert_cmpfloat (before, <, 1.0);
	part_before = lrg_destructible_structure_get_member_part (lrg_building_destruction_get_structure (s.bridge),
	                                                          "L1:3,0:wall");
	joined_before = s.joined;
	parts_before = lrg_destructible_mesh_get_part_count (site_mesh (&s));
	saved_before = lrg_building_destruction_save (s.bridge);
	g_assert_cmpuint (s.repaired, ==, 0);
	g_assert_true (lrg_building_destruction_repair (s.bridge, s.w[1], &error));
	g_assert_no_error (error);
	/* announced as a repair, not as a join */
	g_assert_cmpuint (s.joined, ==, joined_before);
	g_assert_cmpuint (s.repaired, ==, 1);
	part_after = lrg_destructible_structure_get_member_part (lrg_building_destruction_get_structure (s.bridge),
	                                                         "L1:3,0:wall");
	g_assert_cmpuint (part_after, ==, part_before);
	g_assert_cmpuint (lrg_destructible_mesh_get_part_count (site_mesh (&s)), ==, parts_before);
	g_assert_cmpuint (lrg_building_destruction_get_piece_count (s.bridge), ==, 5);
	/* the piece list does not know of repairs */
	saved_after = lrg_building_destruction_save (s.bridge);
	g_assert_true (g_bytes_equal (saved_before, saved_after));
	g_assert_true (lrg_building_destruction_is_joined (s.bridge, s.w[1]));
	g_assert_cmpfloat (lrg_building_destruction_get_integrity (s.bridge, s.w[1]), ==, 1.0);
	g_assert_cmpuint (cross_bonds (&s, s.w[1], s.f), >, 0);
	g_assert_cmpuint (cross_bonds (&s, s.w[1], s.w[0]), >, 0);
	g_assert_true (lrg_build_grid_get_building_at (s.grid[1], 3, 0) == s.w[1]);
	/* it stands */
	site_step (&s, 120);
	g_assert_cmpfloat (lrg_building_destruction_get_integrity (s.bridge, s.w[1]), ==, 1.0);
	g_assert_cmpuint (s.destroyed, ==, 1);

	/* repairing a piece that carries others: the floor's member is
	 * restored under the walls standing on it, which stay bonded to
	 * it, so nothing falls */
	g_assert_cmpfloat (lrg_building_destruction_get_integrity (s.bridge, s.f), <, 1.0);
	g_assert_true (lrg_building_destruction_repair (s.bridge, s.f, NULL));
	g_assert_true (lrg_building_destruction_repair (s.bridge, s.r, NULL));
	g_assert_cmpfloat (lrg_building_destruction_get_integrity (s.bridge, s.f), ==, 1.0);
	g_assert_cmpuint (cross_bonds (&s, s.f, s.w[0]), >, 0);
	g_assert_cmpuint (cross_bonds (&s, s.f, s.w[1]), >, 0);
	g_assert_cmpuint (cross_bonds (&s, s.r, s.w[0]), >, 0);
	g_assert_cmpuint (s.repaired, ==, 3);
	g_assert_cmpuint (lrg_destructible_mesh_get_part_count (site_mesh (&s)), ==, parts_before);
	site_step (&s, 120);
	g_assert_cmpfloat (lrg_building_destruction_get_integrity (s.bridge, s.w[0]), ==, 1.0);
	g_assert_cmpfloat (lrg_building_destruction_get_integrity (s.bridge, s.r), ==, 1.0);
	g_assert_cmpuint (s.destroyed, ==, 1);

	/* the south wall is built again: the placement system finds its
	 * cells free and the bridge finds it supported; it joins and stands.
	 * (The building is placed on the grid directly:
	 * lrg_placement_system_confirm() keeps a reference of its own to the
	 * building it creates.) */
	g_assert_true (lrg_placement_system_start_placement (placement, s.wall));
	lrg_placement_system_set_rotation (placement, LRG_ROTATION_180);
	lrg_placement_system_set_grid_position (placement, 1, 3);
	g_assert_true (lrg_placement_system_is_valid (placement));
	g_assert_true (lrg_building_destruction_can_place_supported (s.bridge, s.wall, 1, 3, LRG_ROTATION_180, 1));
	lrg_placement_system_cancel (placement);
	again = put (&s, 1, s.wall, 1, 3, LRG_ROTATION_180);
	g_assert_true (lrg_building_destruction_has_instance (s.bridge, again));
	/* repairing a queued piece: whole already, still queued */
	g_assert_true (lrg_building_destruction_repair (s.bridge, again, NULL));
	g_assert_false (lrg_building_destruction_is_joined (s.bridge, again));
	g_assert_cmpuint (s.repaired, ==, 3);
	site_step (&s, 120);
	g_assert_true (lrg_building_destruction_is_joined (s.bridge, again));
	g_assert_cmpfloat (lrg_building_destruction_get_integrity (s.bridge, again), ==, 1.0);
	g_assert_cmpuint (cross_bonds (&s, again, s.f), >, 0);
	g_assert_cmpuint (cross_bonds (&s, again, s.r), >, 0);
	g_assert_cmpuint (lrg_building_destruction_get_piece_count (s.bridge), ==, 6);
	g_assert_cmpuint (s.destroyed, ==, 1);

	/* a queued piece can be repaired before anything stands, too */
	queued = put (&s, 0, s.wall, 4, 4, LRG_ROTATION_0);
	g_assert_true (lrg_building_destruction_repair (s.bridge, queued, NULL));

	site_clear (&s);
}

/* The support rule. */
static void
test_supported (void)
{
	Site                        s;
	g_autoptr(LrgBuildingDef)   beam = lrg_building_def_new ("beam");
	g_autoptr(LrgBuildingPiece) anchored = lrg_building_piece_new (LRG_BUILDING_PIECE_BLOCK);

	site_init (&s);
	lrg_building_destruction_add_def (s.bridge, beam);

	/* on the ground: anywhere */
	g_assert_true (lrg_building_destruction_can_place_supported (s.bridge, s.floor, 0, 0, LRG_ROTATION_0, 0));
	g_assert_true (lrg_building_destruction_can_place_supported (s.bridge, s.wall, 5, 5, LRG_ROTATION_90, 0));
	/* in the air with nothing below: no */
	g_assert_false (lrg_building_destruction_can_place_supported (s.bridge, s.wall, 0, 0, LRG_ROTATION_0, 1));
	g_assert_false (lrg_building_destruction_can_place_supported (s.bridge, s.floor, 0, 0, LRG_ROTATION_0, 2));

	/* a queued floor carries a wall above it, not one beside it */
	s.f = put (&s, 0, s.floor, 0, 0, LRG_ROTATION_0);
	g_assert_true (lrg_building_destruction_can_place_supported (s.bridge, s.wall, 0, 0, LRG_ROTATION_0, 1));
	g_assert_false (lrg_building_destruction_can_place_supported (s.bridge, s.wall, 4, 0, LRG_ROTATION_90, 1));
	/* the roof needs a wall */
	g_assert_false (lrg_building_destruction_can_place_supported (s.bridge, s.floor, 0, 0, LRG_ROTATION_0, 2));
	s.w[0] = put (&s, 1, s.wall, 0, 0, LRG_ROTATION_0);
	g_assert_true (lrg_building_destruction_can_place_supported (s.bridge, s.floor, 0, 0, LRG_ROTATION_0, 2));
	site_step (&s, 5);
	g_assert_true (lrg_building_destruction_can_place_supported (s.bridge, s.floor, 0, 0, LRG_ROTATION_0, 2));
	/* a roof that only meets the wall's top edge along a line: no */
	g_assert_false (lrg_building_destruction_can_place_supported (s.bridge, s.floor, 3, 0, LRG_ROTATION_0, 2));
	/* a wall beside the wall, face to face: yes; where a piece is: no */
	g_assert_true (lrg_building_destruction_can_place_supported (s.bridge, s.wall, 3, 0, LRG_ROTATION_90, 1));
	g_assert_false (lrg_building_destruction_can_place_supported (s.bridge, s.wall, 1, 0, LRG_ROTATION_0, 1));
	g_assert_false (lrg_building_destruction_can_place_supported (s.bridge, s.floor, 2, 2, LRG_ROTATION_0, 0));

	/* an anchored piece holds anywhere there is room */
	anchored->anchored = TRUE;
	g_assert_true (lrg_building_destruction_set_piece (s.bridge, "beam", anchored, NULL));
	g_assert_true (lrg_building_destruction_can_place_supported (s.bridge, beam, 6, 6, LRG_ROTATION_0, 2));
	g_assert_false (lrg_building_destruction_can_place_supported (s.bridge, beam, 0, 0, LRG_ROTATION_0, 1));

	site_clear (&s);
}

/* Buildings added by hand: levels without a grid, an anchored piece in
 * the air, the default piece for a definition without one, duplicates. */
static void
test_add_instance (void)
{
	Site                           s;
	g_autoptr(LrgBuildingDef)      crate = lrg_building_def_new ("crate");
	g_autoptr(LrgBuildingDef)      beam = lrg_building_def_new ("beam");
	g_autoptr(LrgBuildingPiece)    anchored = lrg_building_piece_new (LRG_BUILDING_PIECE_BLOCK);
	g_autoptr(LrgBuildingInstance) a = lrg_building_instance_new (crate, 1, 1);
	g_autoptr(LrgBuildingInstance) twin = lrg_building_instance_new (crate, 1, 1);
	g_autoptr(LrgBuildingInstance) up = lrg_building_instance_new (crate, 1, 1);
	g_autoptr(LrgBuildingInstance) floating = lrg_building_instance_new (crate, 6, 6);
	g_autoptr(LrgBuildingInstance) held = lrg_building_instance_new (beam, 6, 1);
	g_autoptr(GError)              error = NULL;
	LrgDestructibleStructure      *st;
	guint                          level = 99;
	guint                          part;
	guint                          first = 0;
	guint                          count = 0;

	site_init (&s);
	st = lrg_building_destruction_get_structure (s.bridge);
	anchored->anchored = TRUE;
	g_assert_true (lrg_building_destruction_set_piece (s.bridge, "beam", anchored, NULL));

	/* no piece yet */
	g_assert_false (lrg_building_destruction_has_instance (s.bridge, a));
	g_assert_false (lrg_building_destruction_has_instance (s.bridge, NULL));
	g_assert_false (lrg_building_destruction_is_joined (s.bridge, a));
	g_assert_false (lrg_building_destruction_get_instance_level (s.bridge, a, &level));
	g_assert_null (lrg_building_destruction_get_member_name (s.bridge, a));
	g_assert_cmpfloat (lrg_building_destruction_get_integrity (s.bridge, a), ==, 0.0);
	g_assert_false (lrg_building_destruction_remove_instance (s.bridge, a));
	g_assert_false (lrg_building_destruction_remove_instance (s.bridge, NULL));

	/* level 5 has no grid; "crate" has no piece: the default block,
	 * 1 m high on a level base of 15 m... on the ground instead */
	g_assert_true (lrg_building_destruction_add_instance (s.bridge, a, 0, &error));
	g_assert_no_error (error);
	g_assert_true (lrg_building_destruction_get_instance_level (s.bridge, a, &level));
	g_assert_cmpuint (level, ==, 0);
	g_assert_true (lrg_building_destruction_get_instance_level (s.bridge, a, NULL));
	g_assert_cmpstr (lrg_building_destruction_get_member_name (s.bridge, a), ==, "L0:1,1:crate");
	/* its definition is known now */
	g_assert_true (lrg_building_destruction_lookup_def (s.bridge, "crate") == crate);

	/* the same building again, or its twin on the same cell: refused */
	g_assert_false (lrg_building_destruction_add_instance (s.bridge, a, 0, &error));
	g_assert_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_DUPLICATE);
	g_clear_error (&error);
	g_assert_false (lrg_building_destruction_add_instance (s.bridge, a, 3, NULL));
	g_assert_false (lrg_building_destruction_add_instance (s.bridge, twin, 0, &error));
	g_assert_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_DUPLICATE);
	g_clear_error (&error);
	g_assert_cmpuint (lrg_building_destruction_get_piece_count (s.bridge), ==, 1);

	/* a crate on the crate (level 5 moved down to 1 m), one floating
	 * with nothing under it, and an anchored beam in the air */
	lrg_building_destruction_set_level_base (s.bridge, 5, 1.0);
	g_assert_true (lrg_building_destruction_add_instance (s.bridge, up, 5, NULL));
	g_assert_true (lrg_building_destruction_add_instance (s.bridge, floating, 5, NULL));
	g_assert_true (lrg_building_destruction_add_instance (s.bridge, held, 5, NULL));
	g_assert_cmpuint (lrg_building_destruction_flush (s.bridge), ==, 4);
	g_assert_cmpuint (lrg_destructible_structure_get_member_count (st), ==, 4);

	/* the default piece: a block of the default 4 chunks, 1 m high */
	part = lrg_destructible_structure_get_member_part (st, "L0:1,1:crate");
	g_assert_true (lrg_destructible_mesh_get_part_chunks (site_mesh (&s), part, &first, &count));
	g_assert_cmpuint (count, ==, 4);

	/* the floating crate falls and is destroyed (no grid to free: the
	 * signal is all); the stacked crate and the anchored beam stand */
	site_step (&s, 120);
	g_assert_cmpuint (s.destroyed, ==, 1);
	g_assert_true (s.last_destroyed == floating);
	g_assert_cmpuint (s.last_level, ==, 5);
	g_assert_false (lrg_building_destruction_has_instance (s.bridge, floating));
	g_assert_cmpfloat (lrg_building_destruction_get_integrity (s.bridge, up), ==, 1.0);
	g_assert_cmpfloat (lrg_building_destruction_get_integrity (s.bridge, held), ==, 1.0);
	g_assert_cmpfloat (lrg_building_destruction_get_integrity (s.bridge, a), ==, 1.0);

	/* removed by hand: the member leaves, no signal; what stood on it
	 * falls */
	g_assert_true (lrg_building_destruction_remove_instance (s.bridge, a));
	g_assert_false (lrg_destructible_structure_has_member (st, "L0:1,1:crate"));
	g_assert_cmpuint (s.destroyed, ==, 1);
	site_step (&s, 120);
	g_assert_cmpuint (s.destroyed, ==, 2);
	g_assert_true (s.last_destroyed == up);
	g_assert_cmpuint (lrg_building_destruction_get_piece_count (s.bridge), ==, 1);
	g_assert_true (lrg_building_destruction_has_instance (s.bridge, held));

	site_clear (&s);
}

/* With a collapse threshold a piece is destroyed before its last chunk
 * is gone. */
static void
test_collapse_threshold (void)
{
	Site    s;
	gdouble thr = 0.0;

	site_init (&s);
	lrg_building_destruction_set_collapse_threshold (s.bridge, 0.9);
	g_assert_cmpfloat (lrg_building_destruction_get_collapse_threshold (s.bridge), ==, 0.9);
	g_object_get (s.bridge, "collapse-threshold", &thr, NULL);
	g_assert_cmpfloat (thr, ==, 0.9);
	site_build_hut (&s);
	site_step (&s, 30);
	g_object_ref (s.w[1]);

	/* the blast leaves the east wall at about 0.78: below 0.9 */
	blast_south_wall (&s);
	g_assert_cmpfloat (lrg_building_destruction_get_integrity (s.bridge, s.w[1]), <, 0.9);
	g_assert_cmpfloat (lrg_building_destruction_get_integrity (s.bridge, s.w[1]), >, 0.0);
	site_step (&s, 1);
	g_assert_false (lrg_building_destruction_has_instance (s.bridge, s.w[1]));
	g_assert_true (lrg_build_grid_is_area_free (s.grid[1], 3, 0, 1, 3));
	g_assert_cmpuint (s.destroyed, >=, 3);
	/* the untouched north wall stands */
	g_assert_true (lrg_building_destruction_has_instance (s.bridge, s.w[0]));
	g_object_unref (s.w[1]);

	site_clear (&s);
}

/* history:
 * A base with a history: the hut, the north wall demolished, the east
 * wall repaired, and a wall still queued. Returns the saved pieces. */
static GBytes *
history (Site *s)
{
	site_build_hut (s);
	site_step (s, 30);
	g_assert_true (lrg_build_grid_remove_building (s->grid[1], s->w[0]));
	site_step (s, 30);
	g_assert_true (lrg_building_destruction_repair (s->bridge, s->w[1], NULL));
	site_step (s, 30);
	put (s, 0, s->wall, 5, 5, LRG_ROTATION_270);
	return lrg_building_destruction_save (s->bridge);
}

/* run_events:
 * The same events for an original and a rebuilt base: a blast, then
 * three seconds. Returns the destruction world's checksum. */
static guint64
run_events (Site *s)
{
	blast_south_wall (s);
	site_step (s, 180);
	return lrg_destruction_world_checksum (s->world);
}

/* Save and load: the rebuilt base has the same members, parts, chunks
 * and bonds, its buildings are on their grids, and the same events end
 * in the same checksum. */
static void
test_save_load (void)
{
	Site                      a;
	Site                      b;
	Site                      c;
	g_autoptr(GBytes)         bytes = NULL;
	g_autoptr(GBytes)         again = NULL;
	g_autoptr(GBytes)         empty = NULL;
	g_autoptr(GError)         error = NULL;
	g_autoptr(LrgStateBuffer) state = lrg_state_buffer_new ();
	g_autoptr(LrgStateBuffer) in = NULL;
	g_auto(GStrv)             names_a = NULL;
	g_auto(GStrv)             names_b = NULL;
	LrgDestructibleMesh      *ma;
	LrgDestructibleMesh      *mb;
	LrgBuildingInstance      *east;
	guint64                   cb;
	guint64                   cc;

	site_init (&a);
	bytes = history (&a);
	g_assert_cmpuint (g_bytes_get_size (bytes), >, 12);

	/* a fresh bridge, configured alike, rebuilds it: every piece joined
	 * at once, the queued wall included */
	site_init (&b);
	g_assert_true (lrg_building_destruction_load (b.bridge, bytes, &error));
	g_assert_no_error (error);
	g_assert_cmpuint (lrg_building_destruction_get_pending_count (b.bridge), ==, 0);
	g_assert_cmpuint (lrg_building_destruction_get_piece_count (b.bridge), ==, 6);
	g_assert_cmpuint (b.joined, ==, 6);
	/* the original joins its queued wall too, for the comparison */
	g_assert_cmpuint (lrg_building_destruction_flush (a.bridge), ==, 1);

	ma = site_mesh (&a);
	mb = site_mesh (&b);
	names_a = lrg_destructible_structure_list_members (lrg_building_destruction_get_structure (a.bridge));
	names_b = lrg_destructible_structure_list_members (lrg_building_destruction_get_structure (b.bridge));
	g_assert_true (g_strv_equal ((const gchar * const *) names_a, (const gchar * const *) names_b));
	/* 6 + the queued one; the demolished wall left. The repair made no
	 * part: it is in the mesh state, not in the piece list. */
	g_assert_cmpuint (lrg_destructible_mesh_get_part_count (ma), ==, 7);
	g_assert_cmpuint (lrg_destructible_mesh_get_part_count (mb), ==, 7);
	g_assert_true (lrg_destructible_mesh_is_part_removed (mb, 1));
	g_assert_false (lrg_destructible_mesh_is_part_removed (mb, 2));
	g_assert_false (lrg_destructible_mesh_is_part_removed (mb, 6));
	g_assert_cmpuint (lrg_destructible_mesh_get_chunk_count (ma), ==, lrg_destructible_mesh_get_chunk_count (mb));
	g_assert_cmpuint (lrg_stress_solver_get_bond_count (lrg_destructible_mesh_get_stress_solver (ma)), ==,
	                  lrg_stress_solver_get_bond_count (lrg_destructible_mesh_get_stress_solver (mb)));

	/* the buildings are on their grids, where they were, as pieces */
	g_assert_nonnull (lrg_build_grid_get_building_at (b.grid[0], 3, 3));
	g_assert_null (lrg_build_grid_get_building_at (b.grid[1], 1, 0));
	east = lrg_build_grid_get_building_at (b.grid[1], 3, 1);
	g_assert_nonnull (east);
	g_assert_cmpint (lrg_building_instance_get_rotation (east), ==, LRG_ROTATION_90);
	g_assert_true (lrg_building_destruction_is_joined (b.bridge, east));
	g_assert_cmpstr (lrg_building_destruction_get_member_name (b.bridge, east), ==, "L1:3,0:wall");
	g_assert_nonnull (lrg_build_grid_get_building_at (b.grid[2], 0, 0));
	g_assert_nonnull (lrg_build_grid_get_building_at (b.grid[0], 5, 5));
	g_assert_cmpuint (grid_count (b.grid[1]), ==, 3);

	/* saving the rebuilt base gives what the original saves now */
	g_clear_pointer (&bytes, g_bytes_unref);
	bytes = lrg_building_destruction_save (a.bridge);
	again = lrg_building_destruction_save (b.bridge);
	g_assert_true (g_bytes_equal (bytes, again));

	/* the original's simulation state loads into the rebuilt structure:
	 * the same parts and chunks */
	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (ma), state);
	in = lrg_state_buffer_new_from_data (lrg_state_buffer_get_data (state, NULL), lrg_state_buffer_get_size (state));
	g_assert_true (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (mb), in, &error));
	g_assert_no_error (error);
	/* with it, the bonds that broke while the original was lived in */
	g_assert_cmpuint (lrg_stress_solver_get_unbroken_count (lrg_destructible_mesh_get_stress_solver (ma)), ==,
	                  lrg_stress_solver_get_unbroken_count (lrg_destructible_mesh_get_stress_solver (mb)));

	/* a second rebuild, and the same events on both: the same checksum */
	site_init (&c);
	g_assert_true (lrg_building_destruction_load (c.bridge, bytes, NULL));
	g_clear_object (&in);
	in = lrg_state_buffer_new_from_data (lrg_state_buffer_get_data (state, NULL), lrg_state_buffer_get_size (state));
	g_assert_true (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (site_mesh (&c)), in, NULL));
	cb = run_events (&b);
	cc = run_events (&c);
	g_assert_cmpuint (cb, ==, cc);

	/* and on the original: its world is older (another tick count), so
	 * the world checksums differ, but the structure ends in the same
	 * state as the rebuilt one, byte for byte */
	run_events (&a);
	g_assert_cmpuint (a.destroyed, ==, b.destroyed);
	{
		g_autoptr(LrgStateBuffer) sa = lrg_state_buffer_new ();
		g_autoptr(LrgStateBuffer) sb = lrg_state_buffer_new ();
		gsize                     na = 0;
		gsize                     nb = 0;
		const guint8             *da;
		const guint8             *db;

		lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (ma), sa);
		lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (mb), sb);
		da = lrg_state_buffer_get_data (sa, &na);
		db = lrg_state_buffer_get_data (sb, &nb);
		g_assert_cmpmem (da, na, db, nb);
	}
	g_assert_cmpuint (b.destroyed, ==, c.destroyed);
	g_assert_cmpuint (b.destroyed, >, 0);
	g_assert_cmpuint (lrg_building_destruction_get_piece_count (b.bridge), ==,
	                  lrg_building_destruction_get_piece_count (c.bridge));

	site_clear (&c);
	site_clear (&b);
	site_clear (&a);

	/* an empty bridge saves and loads, too */
	site_init (&a);
	site_init (&b);
	empty = lrg_building_destruction_save (a.bridge);
	g_assert_cmpuint (g_bytes_get_size (empty), ==, 12);
	g_assert_true (lrg_building_destruction_load (b.bridge, empty, NULL));
	g_assert_cmpuint (lrg_building_destruction_get_piece_count (b.bridge), ==, 0);
	g_assert_cmpuint (lrg_destruction_world_get_count (b.world), ==, 0);
	site_clear (&b);
	site_clear (&a);
}

/* assert_untouched:
 * A refused load left nothing behind. */
static void
assert_untouched (Site *s)
{
	guint i;

	g_assert_cmpuint (lrg_building_destruction_get_piece_count (s->bridge), ==, 0);
	g_assert_cmpuint (s->joined, ==, 0);
	g_assert_cmpuint (lrg_destruction_world_get_count (s->world), ==, 0);
	g_assert_cmpuint (lrg_destructible_mesh_get_part_count (site_mesh (s)), ==, 0);
	for (i = 0; i < 3; i++)
		g_assert_cmpuint (grid_count (s->grid[i]), ==, 0);
}

/* poke_u32:
 * Overwrites a little-endian 32-bit value in a copy of saved bytes. */
static void
poke_u32 (guint8  *data,
          gsize    at,
          guint32  v)
{
	data[at] = (guint8) (v & 0xff);
	data[at + 1] = (guint8) ((v >> 8) & 0xff);
	data[at + 2] = (guint8) ((v >> 16) & 0xff);
	data[at + 3] = (guint8) ((v >> 24) & 0xff);
}

/* load_poked:
 * Loads a changed copy of @bytes into a fresh site; returns the error
 * code (-1 on success) and checks that a refusal changed nothing. */
static gint
load_poked (GBytes  *bytes,
            gsize    at,
            guint32  v,
            gsize    keep)
{
	Site              s;
	gsize             size = 0;
	const guint8     *src = g_bytes_get_data (bytes, &size);
	g_autofree guint8 *copy = g_memdup2 (src, size);
	g_autoptr(GBytes) changed = NULL;
	g_autoptr(GError) error = NULL;
	gint              code = -1;

	if (at + 4 <= size)
		poke_u32 (copy, at, v);
	changed = g_bytes_new (copy, MIN (keep, size));
	site_init (&s);
	if (!lrg_building_destruction_load (s.bridge, changed, &error))
	{
		g_assert_nonnull (error);
		g_assert_true (error->domain == LRG_DESTRUCTION_ERROR);
		code = error->code;
		assert_untouched (&s);
	}
	site_clear (&s);
	return code;
}

/* Loads that are refused change nothing. */
static void
test_load_failures (void)
{
	Site                           a;
	Site                           s;
	g_autoptr(GBytes)              bytes = NULL;
	g_autoptr(GBytes)              tail = NULL;
	g_autoptr(GError)              error = NULL;
	g_autoptr(LrgBuildingInstance) foreign = NULL;
	gsize                          size;
	gsize                          n;
	guint8                        *grown;

	site_init (&a);
	bytes = history (&a);
	size = g_bytes_get_size (bytes);

	/* the layout this test pokes at: magic, version, count, then the
	 * first operation: kind (1 byte), level, x, y, rotation, id length,
	 * "floor" */
	g_assert_cmpint (load_poked (bytes, size, 0, size), ==, -1);

	/* into a bridge that has pieces, or had: refused */
	g_assert_false (lrg_building_destruction_load (a.bridge, bytes, &error));
	g_assert_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_INVALID_ARGUMENT);
	g_clear_error (&error);
	g_assert_cmpuint (lrg_building_destruction_get_piece_count (a.bridge), ==, 6);

	/* every truncation */
	for (n = 0; n < size; n++)
		g_assert_cmpint (load_poked (bytes, size, 0, n), ==, LRG_DESTRUCTION_ERROR_CORRUPT);
	/* bytes after the end */
	grown = g_malloc0 (size + 1);
	memcpy (grown, g_bytes_get_data (bytes, NULL), size);
	tail = g_bytes_new_take (grown, size + 1);
	g_assert_cmpint (load_poked (tail, size + 9, 0, size + 1), ==, LRG_DESTRUCTION_ERROR_CORRUPT);

	/* magic, version, a count the bytes cannot hold */
	g_assert_cmpint (load_poked (bytes, 0, 0x12345678u, size), ==, LRG_DESTRUCTION_ERROR_CORRUPT);
	g_assert_cmpint (load_poked (bytes, 4, 2, size), ==, LRG_DESTRUCTION_ERROR_VERSION);
	g_assert_cmpint (load_poked (bytes, 8, 0xffffffffu, size), ==, LRG_DESTRUCTION_ERROR_CORRUPT);
	g_assert_cmpint (load_poked (bytes, 8, 1, size), ==, LRG_DESTRUCTION_ERROR_CORRUPT);
	/* the first operation: a level without a grid, a cell outside the
	 * grid (also a negative one), a rotation that is none, an id length
	 * that does not fit, an unknown definition */
	g_assert_cmpint (load_poked (bytes, 13, 42, size), ==, LRG_DESTRUCTION_ERROR_NOT_FOUND);
	g_assert_cmpint (load_poked (bytes, 17, 6, size), ==, LRG_DESTRUCTION_ERROR_CORRUPT);
	g_assert_cmpint (load_poked (bytes, 21, 0xffffffffu, size), ==, LRG_DESTRUCTION_ERROR_CORRUPT);
	g_assert_cmpint (load_poked (bytes, 17, 0x7fffffffu, size), ==, LRG_DESTRUCTION_ERROR_CORRUPT);
	g_assert_cmpint (load_poked (bytes, 25, 45, size), ==, LRG_DESTRUCTION_ERROR_CORRUPT);
	g_assert_cmpint (load_poked (bytes, 29, 0, size), ==, LRG_DESTRUCTION_ERROR_CORRUPT);
	g_assert_cmpint (load_poked (bytes, 29, 0x00ffffffu, size), ==, LRG_DESTRUCTION_ERROR_CORRUPT);
	/* "floor" -> "fxxxx": an unknown definition; with a NUL in it: no text */
	g_assert_cmpint (load_poked (bytes, 34, 0x78787878u, size), ==, LRG_DESTRUCTION_ERROR_NOT_FOUND);
	g_assert_cmpint (load_poked (bytes, 34, 0x78007878u, size), ==, LRG_DESTRUCTION_ERROR_CORRUPT);
	/* the second operation's kind byte (after the 5 letters): unknown */
	{
		gsize             sz = 0;
		const guint8     *src = g_bytes_get_data (bytes, &sz);
		g_autofree guint8 *copy = g_memdup2 (src, sz);
		g_autoptr(GBytes) bad = NULL;

		g_assert_cmpuint (copy[38], ==, 1);
		copy[38] = 9;
		bad = g_bytes_new (copy, sz);
		site_init (&s);
		g_assert_false (lrg_building_destruction_load (s.bridge, bad, &error));
		g_assert_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_CORRUPT);
		g_clear_error (&error);
		assert_untouched (&s);
		/* a REMOVE first: it names a piece that never joined */
		copy[38] = 1;
		copy[12] = 2;
		g_clear_pointer (&bad, g_bytes_unref);
		bad = g_bytes_new (copy, sz);
		g_assert_false (lrg_building_destruction_load (s.bridge, bad, &error));
		g_assert_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_CORRUPT);
		g_clear_error (&error);
		assert_untouched (&s);
		site_clear (&s);
	}

	/* an unknown definition: a bridge that was not told about "wall" */
	{
		const gfloat                      up[3] = { 0.0f, 1.0f, 0.0f };
		g_autoptr(LrgDynamicsWorld)       dyn = lrg_dynamics_world_new ();
		g_autoptr(LrgDestructionWorld)    world = lrg_destruction_world_new ();
		g_autoptr(LrgBuildingDestruction) bare = NULL;
		g_autoptr(LrgBuildGrid)           g0 = lrg_build_grid_new (8, 8, 32.0);
		guint                             ground;

		g_assert_true (lrg_dynamics_world_add_plane (dyn, up, 0.0f, &ground, NULL));
		lrg_destruction_world_set_dynamics (world, dyn);
		bare = lrg_building_destruction_new (world, "bare");
		g_assert_true (lrg_building_destruction_add_grid (bare, g0, 0, NULL));
		g_assert_false (lrg_building_destruction_load (bare, bytes, &error));
		g_assert_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_NOT_FOUND);
		g_clear_error (&error);
		g_assert_cmpuint (grid_count (g0), ==, 0);
	}

	/* a cell that is blocked, then one a building of the game's own
	 * stands on (the grid refuses: the placements made are undone),
	 * then the same bridge loads once the cell is free */
	site_init (&s);
	lrg_build_grid_set_blocked (s.grid[2], 1, 1, TRUE);
	g_assert_false (lrg_building_destruction_load (s.bridge, bytes, &error));
	g_assert_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_FAILED);
	g_clear_error (&error);
	assert_untouched (&s);
	lrg_build_grid_set_blocked (s.grid[2], 1, 1, FALSE);

	g_assert_true (lrg_building_destruction_remove_grid (s.bridge, 2));
	foreign = lrg_building_instance_new (s.wall, 0, 0);
	g_assert_true (lrg_build_grid_place_building (s.grid[2], foreign));
	g_assert_true (lrg_building_destruction_add_grid (s.bridge, s.grid[2], 2, NULL));
	g_assert_false (lrg_building_destruction_load (s.bridge, bytes, &error));
	g_assert_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_FAILED);
	g_clear_error (&error);
	g_assert_cmpuint (lrg_building_destruction_get_piece_count (s.bridge), ==, 0);
	g_assert_cmpuint (grid_count (s.grid[0]), ==, 0);
	g_assert_cmpuint (grid_count (s.grid[1]), ==, 0);
	g_assert_cmpuint (grid_count (s.grid[2]), ==, 1);
	g_assert_cmpuint (lrg_destruction_world_get_count (s.world), ==, 0);
	g_assert_true (lrg_build_grid_remove_building (s.grid[2], foreign));
	g_assert_true (lrg_building_destruction_load (s.bridge, bytes, &error));
	g_assert_no_error (error);
	g_assert_cmpuint (lrg_building_destruction_get_piece_count (s.bridge), ==, 6);
	site_clear (&s);

	/* a world that has a destructible of the structure's id already */
	{
		Site                              t;
		g_autoptr(LrgBuildingDestruction) second = NULL;
		g_autoptr(LrgBuildGrid)           g0 = lrg_build_grid_new (8, 8, 32.0);
		g_autoptr(LrgBuildingInstance)    one = NULL;
		g_autoptr(GBytes)                 small = NULL;

		site_init (&t);
		put (&t, 0, t.floor, 0, 0, LRG_ROTATION_0);
		site_step (&t, 2);
		small = lrg_building_destruction_save (t.bridge);
		second = lrg_building_destruction_new (t.world, "base");
		g_assert_true (lrg_building_destruction_add_grid (second, g0, 0, NULL));
		lrg_building_destruction_add_def (second, t.floor);
		g_assert_false (lrg_building_destruction_load (second, small, &error));
		g_assert_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_DUPLICATE);
		g_clear_error (&error);
		g_assert_cmpuint (grid_count (g0), ==, 0);
		/* placed instead of loaded, its piece cannot join: it is
		 * dropped at the step, and the first bridge is untouched */
		one = lrg_building_instance_new (t.floor, 0, 0);
		g_assert_true (lrg_building_destruction_add_instance (second, one, 0, NULL));
		g_assert_cmpuint (lrg_building_destruction_step (second), ==, 0);
		g_assert_false (lrg_building_destruction_has_instance (second, one));
		g_assert_cmpuint (lrg_building_destruction_get_piece_count (t.bridge), ==, 1);
		g_assert_cmpuint (lrg_destruction_world_get_count (t.world), ==, 1);
		g_clear_object (&second);
		g_assert_cmpuint (lrg_destruction_world_get_count (t.world), ==, 1);
		site_clear (&t);
	}

	site_clear (&a);
}

/* scripted:
 * A whole session; returns the world's checksum and the saved pieces. */
static guint64
scripted (GBytes **saved)
{
	Site    s;
	guint64 sum;

	site_init (&s);
	lrg_building_destruction_set_max_joins_per_step (s.bridge, 1);
	site_build_hut (&s);
	site_step (&s, 40);
	blast_south_wall (&s);
	site_step (&s, 90);
	g_assert_true (lrg_building_destruction_repair (s.bridge, s.w[1], NULL));
	put (&s, 1, s.wall, 1, 3, LRG_ROTATION_180);
	site_step (&s, 90);
	sum = lrg_destruction_world_checksum (s.world);
	*saved = lrg_building_destruction_save (s.bridge);
	site_clear (&s);
	return sum;
}

/* The same session twice: the same checksum, the same saved bytes. */
static void
test_determinism (void)
{
	g_autoptr(GBytes) a = NULL;
	g_autoptr(GBytes) b = NULL;
	guint64           ca = scripted (&a);
	guint64           cb = scripted (&b);

	g_assert_cmpuint (ca, ==, cb);
	g_assert_true (g_bytes_equal (a, b));
}

/* The bridge takes its structure out of the world when it goes. */
static void
test_dispose (void)
{
	Site s;

	site_init (&s);
	site_build_hut (&s);
	site_step (&s, 5);
	g_assert_cmpuint (lrg_destruction_world_get_count (s.world), ==, 1);
	g_clear_object (&s.bridge);
	g_assert_cmpuint (lrg_destruction_world_get_count (s.world), ==, 0);
	/* the grids are no longer followed: placing does nothing */
	put (&s, 0, s.wall, 5, 5, LRG_ROTATION_0);
	site_clear (&s);
}

/* ==========================================================================
 * 0.18.0: repair in place, old piece lists, the placement binding
 * ========================================================================== */

/* scratch_walls:
 * A charge that wears and breaks chunks of the east and south walls and
 * of what they touch without taking a whole piece. */
static void
scratch_walls (Site  *s,
               guint  round)
{
	/* three spots in turn, so that different pieces are hit */
	static const gdouble      spots[3][3] = { { 4.4, 1.4, 1.5 }, { 2.5, 1.4, 4.4 }, { 4.2, 2.6, 4.2 } };
	g_autoptr(LrgDamageEvent) ev = lrg_damage_event_new_explosion (spots[round % 3], 1.6, 6.0e4);

	lrg_destruction_world_apply_damage (s->world, ev, NULL);
}

/* A base that is damaged and repaired 200 times is the base it was:
 * the same pieces and member names, the same parts, chunks and bonds in
 * the mesh, the same saved bytes, and no debris left behind. */
static void
test_repair_cycles (void)
{
	Site                      s;
	LrgBuildingInstance      *all[6];
	LrgDestructibleStructure *st;
	LrgDestructibleMesh      *mesh;
	LrgDebrisManager         *debris;
	g_autoptr(GBytes)         saved = NULL;
	g_auto(GStrv)             names = NULL;
	guint                     parts;
	guint                     chunks;
	guint                     bonds;
	guint                     pieces;
	guint                     repairs = 0;
	guint                     damaged_rounds = 0;
	guint                     round;
	guint                     i;

	site_init (&s);
	site_build_hut (&s);
	site_step (&s, 30);
	all[0] = s.f;
	for (i = 0; i < 4; i++)
		all[1 + i] = s.w[i];
	all[5] = s.r;
	st = lrg_building_destruction_get_structure (s.bridge);
	mesh = site_mesh (&s);
	debris = lrg_destruction_world_get_debris_manager (s.world);
	parts = lrg_destructible_mesh_get_part_count (mesh);
	chunks = lrg_destructible_mesh_get_chunk_count (mesh);
	bonds = lrg_stress_solver_get_bond_count (lrg_destructible_mesh_get_stress_solver (mesh));
	pieces = lrg_building_destruction_get_piece_count (s.bridge);
	names = lrg_destructible_structure_list_members (st);
	saved = lrg_building_destruction_save (s.bridge);
	g_assert_cmpuint (parts, ==, 6);
	g_assert_cmpuint (pieces, ==, 6);

	for (round = 0; round < 200; round++)
	{
		g_autoptr(GBytes) now = NULL;
		g_auto(GStrv)     names_now = NULL;
		guint             hurt = 0;

		scratch_walls (&s, round);
		site_step (&s, 2);
		/* the shot never takes a whole piece: every piece is there */
		g_assert_cmpuint (s.destroyed, ==, 0);
		for (i = 0; i < 6; i++)
		{
			if (lrg_building_destruction_get_integrity (s.bridge, all[i]) < 1.0)
			{
				hurt++;
				g_assert_true (lrg_building_destruction_repair (s.bridge, all[i], NULL));
				repairs++;
			}
			g_assert_cmpfloat (lrg_building_destruction_get_integrity (s.bridge, all[i]), ==, 1.0);
		}
		damaged_rounds += hurt > 0 ? 1 : 0;

		/* flat: nothing grew, nothing was renamed, nothing was logged */
		g_assert_cmpuint (lrg_destructible_mesh_get_part_count (mesh), ==, parts);
		g_assert_cmpuint (lrg_destructible_mesh_get_chunk_count (mesh), ==, chunks);
		g_assert_cmpuint (lrg_stress_solver_get_bond_count (lrg_destructible_mesh_get_stress_solver (mesh)), ==,
		                  bonds);
		g_assert_cmpuint (lrg_building_destruction_get_piece_count (s.bridge), ==, pieces);
		g_assert_cmpuint (lrg_destructible_structure_get_member_count (st), ==, pieces);
		names_now = lrg_destructible_structure_list_members (st);
		g_assert_true (g_strv_equal ((const gchar * const *) names, (const gchar * const *) names_now));
		now = lrg_building_destruction_save (s.bridge);
		g_assert_true (g_bytes_equal (saved, now));
		/* every piece was repaired, so no debris is left */
		g_assert_cmpuint (lrg_debris_manager_get_piece_count (debris), ==, 0);
		g_assert_cmpuint (lrg_destructible_mesh_get_shard_count (mesh), ==, 0);
		g_assert_cmpuint (lrg_destructible_mesh_count_chunks (mesh, LRG_DESTRUCTION_CHUNK_ATTACHED), ==, chunks);
		site_step (&s, 1);
	}
	g_test_message ("%u repairs in %u damaged rounds", repairs, damaged_rounds);
	g_assert_cmpuint (damaged_rounds, ==, 200);
	g_assert_cmpuint (s.repaired, ==, repairs);
	g_assert_cmpuint (s.joined, ==, 6);
	g_assert_cmpuint (s.destroyed, ==, 0);
	for (i = 0; i < 6; i++)
		g_assert_cmpuint (lrg_destructible_structure_get_member_part (
		                      st, lrg_building_destruction_get_member_name (s.bridge, all[i])), ==, i);

	/* and it stands as on the first day */
	site_step (&s, 120);
	g_assert_cmpuint (lrg_destructible_mesh_count_chunks (mesh, LRG_DESTRUCTION_CHUNK_ATTACHED), ==, chunks);
	g_assert_cmpuint (s.destroyed, ==, 0);
	site_clear (&s);
}

/* A piece all of whose chunks are down is repaired before the step
 * takes it out: it stays a piece. Then one that the step saw first: it
 * is destroyed, once. */
static void
test_repair_before_destroyed (void)
{
	Site s;

	site_init (&s);
	site_build_hut (&s);
	site_step (&s, 30);
	g_object_ref (s.w[2]);

	blast_south_wall (&s);
	g_assert_cmpfloat (lrg_building_destruction_get_integrity (s.bridge, s.w[2]), ==, 0.0);
	g_assert_true (lrg_building_destruction_repair (s.bridge, s.w[2], NULL));
	g_assert_cmpfloat (lrg_building_destruction_get_integrity (s.bridge, s.w[2]), ==, 1.0);
	site_step (&s, 5);
	g_assert_cmpuint (s.destroyed, ==, 0);
	g_assert_true (lrg_building_destruction_has_instance (s.bridge, s.w[2]));
	g_assert_true (lrg_build_grid_get_building_at (s.grid[1], 2, 3) == s.w[2]);

	blast_south_wall (&s);
	site_step (&s, 1);
	g_assert_cmpuint (s.destroyed, ==, 1);
	g_assert_true (s.last_destroyed == s.w[2]);
	g_assert_false (lrg_building_destruction_has_instance (s.bridge, s.w[2]));
	site_step (&s, 30);
	g_assert_cmpuint (s.destroyed, ==, 1);
	g_object_unref (s.w[2]);
	site_clear (&s);
}

/* little-endian writers for a hand-made piece list */
static void
old_u32 (GByteArray *out,
         guint32     v)
{
	guint8 b[4];

	b[0] = (guint8) (v & 0xff);
	b[1] = (guint8) ((v >> 8) & 0xff);
	b[2] = (guint8) ((v >> 16) & 0xff);
	b[3] = (guint8) ((v >> 24) & 0xff);
	g_byte_array_append (out, b, 4);
}

static void
old_add (GByteArray  *out,
         guint32      level,
         gint32       x,
         gint32       y,
         guint32      rotation,
         const gchar *def_id)
{
	const guint8 kind = 1;

	g_byte_array_append (out, &kind, 1);
	old_u32 (out, level);
	old_u32 (out, (guint32) x);
	old_u32 (out, (guint32) y);
	old_u32 (out, rotation);
	old_u32 (out, (guint32) strlen (def_id));
	g_byte_array_append (out, (const guint8 *) def_id, (guint) strlen (def_id));
}

static void
old_remove (GByteArray *out,
            guint32     target)
{
	const guint8 kind = 2;

	g_byte_array_append (out, &kind, 1);
	old_u32 (out, target);
}

/* A piece list as 0.17.0 wrote it for a hut whose east wall and floor
 * were repaired: in 0.17.0 a repair was a leave and a join, so the list
 * has a REMOVE and a second ADD for each. The bytes are made here by
 * hand ("LBD1", version 1, the operations), not by today's save(): this
 * is what is on players' disks. It loads; the rebuilt base has the
 * parts the old run had (the replaced ones removed), stands, saves the
 * same bytes again, and a repair made now adds nothing to them. */
static void
test_old_piece_list (void)
{
	Site                      s;
	GByteArray               *raw = g_byte_array_new ();
	g_autoptr(GBytes)         old = NULL;
	g_autoptr(GBytes)         again = NULL;
	g_autoptr(GError)         error = NULL;
	LrgDestructibleStructure *st;
	LrgDestructibleMesh      *mesh;
	LrgBuildingInstance      *east;
	LrgBuildingInstance      *ground;
	guint                     i;

	old_u32 (raw, 0x3144424cu);          /* "LBD1" */
	old_u32 (raw, 1);                    /* format version */
	old_u32 (raw, 10);                   /* operations */
	old_add (raw, 0, 0, 0, 0, "floor");                    /* 0 */
	for (i = 0; i < 4; i++)                                /* 1 .. 4 */
		old_add (raw, 1, wall_x[i], wall_y[i], (guint32) wall_rot[i], "wall");
	old_add (raw, 2, 0, 0, 0, "floor");                    /* 5: the roof */
	old_remove (raw, 2);                                   /* the east wall, repaired: */
	old_add (raw, 1, wall_x[1], wall_y[1], (guint32) wall_rot[1], "wall");   /* 7 */
	old_remove (raw, 0);                                   /* the floor, repaired: */
	old_add (raw, 0, 0, 0, 0, "floor");                    /* 9 */
	old = g_byte_array_free_to_bytes (raw);

	site_init (&s);
	g_assert_true (lrg_building_destruction_load (s.bridge, old, &error));
	g_assert_no_error (error);
	st = lrg_building_destruction_get_structure (s.bridge);
	mesh = site_mesh (&s);

	/* eight parts, as in the run that saved: the two replaced ones are
	 * removed, their successors are parts 6 and 7 */
	g_assert_cmpuint (lrg_building_destruction_get_piece_count (s.bridge), ==, 6);
	g_assert_cmpuint (lrg_building_destruction_get_pending_count (s.bridge), ==, 0);
	g_assert_cmpuint (s.joined, ==, 6);
	g_assert_cmpuint (lrg_destructible_mesh_get_part_count (mesh), ==, 8);
	g_assert_true (lrg_destructible_mesh_is_part_removed (mesh, 0));
	g_assert_true (lrg_destructible_mesh_is_part_removed (mesh, 2));
	g_assert_false (lrg_destructible_mesh_is_part_removed (mesh, 1));
	g_assert_cmpuint (lrg_destructible_structure_get_member_part (st, "L1:3,0:wall"), ==, 6);
	g_assert_cmpuint (lrg_destructible_structure_get_member_part (st, "L0:0,0:floor"), ==, 7);
	g_assert_cmpuint (lrg_destructible_structure_get_member_count (st), ==, 6);
	east = lrg_build_grid_get_building_at (s.grid[1], 3, 1);
	ground = lrg_build_grid_get_building_at (s.grid[0], 1, 1);
	g_assert_nonnull (east);
	g_assert_nonnull (ground);
	g_assert_true (lrg_building_destruction_is_joined (s.bridge, east));
	g_assert_cmpstr (lrg_building_destruction_get_member_name (s.bridge, east), ==, "L1:3,0:wall");

	/* it stands */
	site_step (&s, 120);
	g_assert_cmpuint (s.destroyed, ==, 0);
	g_assert_cmpfloat (lrg_building_destruction_get_integrity (s.bridge, east), ==, 1.0);
	g_assert_cmpfloat (lrg_building_destruction_get_integrity (s.bridge, ground), ==, 1.0);

	/* the same bytes come out again: the format did not change */
	again = lrg_building_destruction_save (s.bridge);
	g_assert_cmpmem (g_bytes_get_data (again, NULL), g_bytes_get_size (again), g_bytes_get_data (old, NULL),
	                 g_bytes_get_size (old));
	g_clear_pointer (&again, g_bytes_unref);

	/* a repair made by this build: in place, nothing new in the list */
	blast_south_wall (&s);
	g_assert_cmpfloat (lrg_building_destruction_get_integrity (s.bridge, east), <, 1.0);
	g_assert_true (lrg_building_destruction_repair (s.bridge, east, &error));
	g_assert_no_error (error);
	g_assert_cmpuint (lrg_destructible_mesh_get_part_count (mesh), ==, 8);
	g_assert_cmpuint (lrg_destructible_structure_get_member_part (st, "L1:3,0:wall"), ==, 6);
	g_assert_cmpuint (s.repaired, ==, 1);
	g_assert_cmpuint (s.joined, ==, 6);
	again = lrg_building_destruction_save (s.bridge);
	g_assert_cmpuint (g_bytes_get_size (again), ==, g_bytes_get_size (old));

	site_clear (&s);
}

static void
count_validity (LrgPlacementSystem *system,
                gboolean            is_valid,
                gpointer            user_data)
{
	(*(guint *) user_data)++;
}

/* The support rule in a placement system: a wall with nothing under it
 * is refused, the same wall over a floor is taken; the ghost follows
 * the base at the next step; unbinding and a bridge that is gone give
 * the grid's own answer back. */
static void
test_placement_binding (void)
{
	Site                           s;
	g_autoptr(LrgPlacementSystem)  walls = NULL;
	g_autoptr(LrgPlacementSystem)  other = NULL;
	g_autoptr(LrgBuildingInstance) built = NULL;
	guint                          changes = 0;

	site_init (&s);
	walls = lrg_placement_system_new (s.grid[1]);
	other = lrg_placement_system_new (s.grid[1]);
	g_signal_connect (walls, "validity-changed", G_CALLBACK (count_validity), &changes);

	/* unbound: the grid takes a wall in the air */
	g_assert_true (lrg_placement_system_start_placement (walls, s.wall));
	lrg_placement_system_set_grid_position (walls, 0, 0);
	g_assert_true (lrg_placement_system_is_valid (walls));
	g_assert_false (lrg_building_destruction_unbind_placement (s.bridge, walls));

	/* bound to level 1: nothing is under the wall, so it would float */
	changes = 0;
	lrg_building_destruction_bind_placement (s.bridge, walls, 1);
	g_assert_false (lrg_placement_system_is_valid (walls));
	g_assert_cmpuint (changes, ==, 1);
	g_assert_false (lrg_building_destruction_can_place_supported (s.bridge, s.wall, 0, 0, LRG_ROTATION_0, 1));
	g_test_expect_message ("Libregnum-Building", G_LOG_LEVEL_WARNING, "Current placement is not valid");
	g_assert_null (lrg_placement_system_confirm (walls));
	g_test_assert_expected_messages ();
	g_assert_cmpuint (grid_count (s.grid[1]), ==, 0);

	/* a floor is placed under it: the ghost stands still and turns
	 * valid at the bridge's next step */
	s.f = put (&s, 0, s.floor, 0, 0, LRG_ROTATION_0);
	g_assert_false (lrg_placement_system_is_valid (walls));
	site_step (&s, 1);
	g_assert_true (lrg_placement_system_is_valid (walls));
	g_assert_cmpuint (changes, ==, 2);

	/* the cursor decides at once: beside the floor nothing carries */
	lrg_placement_system_set_rotation (walls, LRG_ROTATION_90);
	lrg_placement_system_set_grid_position (walls, 4, 0);
	g_assert_true (lrg_build_grid_can_place (s.grid[1], s.wall, 4, 0, LRG_ROTATION_90));
	g_assert_false (lrg_placement_system_is_valid (walls));
	lrg_placement_system_set_rotation (walls, LRG_ROTATION_0);
	lrg_placement_system_set_grid_position (walls, 0, 0);
	g_assert_true (lrg_placement_system_is_valid (walls));

	/* a supported position confirms, and the piece joins and stands */
	built = lrg_placement_system_confirm (walls);
	g_assert_nonnull (built);
	g_assert_true (lrg_building_destruction_has_instance (s.bridge, built));
	site_step (&s, 30);
	g_assert_true (lrg_building_destruction_is_joined (s.bridge, built));
	g_assert_cmpfloat (lrg_building_destruction_get_integrity (s.bridge, built), ==, 1.0);

	/* the floor is demolished under a ghost that stands still: invalid
	 * at the next step (the wall that stood on it is over the ground
	 * and carries nothing at level 1 for a wall beside it) */
	g_assert_true (lrg_placement_system_start_placement (walls, s.wall));
	lrg_placement_system_set_rotation (walls, LRG_ROTATION_270);
	lrg_placement_system_set_grid_position (walls, 0, 1);
	g_assert_true (lrg_placement_system_is_valid (walls));
	g_assert_true (lrg_build_grid_remove_building (s.grid[1], built));
	g_assert_true (lrg_build_grid_remove_building (s.grid[0], s.f));
	g_assert_true (lrg_placement_system_is_valid (walls));
	site_step (&s, 1);
	g_assert_false (lrg_placement_system_is_valid (walls));

	/* binding again changes the level: at level 0 the ground carries */
	lrg_building_destruction_bind_placement (s.bridge, walls, 0);
	g_assert_true (lrg_placement_system_is_valid (walls));
	lrg_building_destruction_bind_placement (s.bridge, walls, 1);
	g_assert_false (lrg_placement_system_is_valid (walls));

	/* unbound: the grid alone again */
	g_assert_true (lrg_building_destruction_unbind_placement (s.bridge, walls));
	g_assert_true (lrg_placement_system_is_valid (walls));
	g_assert_false (lrg_building_destruction_unbind_placement (s.bridge, walls));

	/* a system that outlives the bridge accepts every position, and a
	 * system that goes before the bridge is forgotten by it */
	lrg_building_destruction_bind_placement (s.bridge, walls, 1);
	lrg_building_destruction_bind_placement (s.bridge, other, 1);
	g_assert_false (lrg_placement_system_is_valid (walls));
	g_clear_object (&other);
	put (&s, 0, s.floor, 4, 4, LRG_ROTATION_0);
	site_step (&s, 1);
	g_assert_false (lrg_placement_system_is_valid (walls));
	g_clear_object (&s.bridge);
	lrg_placement_system_revalidate (walls);
	g_assert_true (lrg_placement_system_is_valid (walls));
	lrg_placement_system_set_grid_position (walls, 4, 0);
	g_assert_true (lrg_placement_system_is_valid (walls));

	site_clear (&s);
}

/* A piece that joined beside damaged neighbours: the rebuilt base (made
 * whole, from the piece list) has the same stress graph as the original
 * that was lived in, so the original's mesh state loads into it. In
 * 0.17.0 the original had fewer bonds there and the state was refused. */
static void
test_rebuild_after_join_beside_damage (void)
{
	Site                      a;
	Site                      b;
	g_autoptr(GBytes)         pieces = NULL;
	g_autoptr(LrgStateBuffer) state = lrg_state_buffer_new ();
	g_autoptr(LrgStateBuffer) in = NULL;
	g_autoptr(LrgStateBuffer) out = lrg_state_buffer_new ();
	g_autoptr(GError)         error = NULL;
	LrgBuildingInstance      *again;
	gsize                     na = 0;
	gsize                     nb = 0;
	const guint8             *da;
	const guint8             *db;

	site_init (&a);
	site_build_hut (&a);
	site_step (&a, 30);
	/* the south wall is shot away, the floor and the east wall are
	 * damaged; a new south wall joins beside that damage */
	blast_south_wall (&a);
	site_step (&a, 60);
	g_assert_cmpuint (a.destroyed, ==, 1);
	g_assert_cmpfloat (lrg_building_destruction_get_integrity (a.bridge, a.f), <, 1.0);
	again = put (&a, 1, a.wall, 1, 3, LRG_ROTATION_180);
	site_step (&a, 30);
	g_assert_true (lrg_building_destruction_is_joined (a.bridge, again));
	pieces = lrg_building_destruction_save (a.bridge);
	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (site_mesh (&a)), state);

	site_init (&b);
	g_assert_true (lrg_building_destruction_load (b.bridge, pieces, &error));
	g_assert_no_error (error);
	g_assert_cmpuint (lrg_stress_solver_get_bond_count (lrg_destructible_mesh_get_stress_solver (site_mesh (&a))), ==,
	                  lrg_stress_solver_get_bond_count (lrg_destructible_mesh_get_stress_solver (site_mesh (&b))));
	in = lrg_state_buffer_new_from_data (lrg_state_buffer_get_data (state, NULL), lrg_state_buffer_get_size (state));
	g_assert_true (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (site_mesh (&b)), in, &error));
	g_assert_no_error (error);
	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (site_mesh (&b)), out);
	da = lrg_state_buffer_get_data (state, &na);
	db = lrg_state_buffer_get_data (out, &nb);
	g_assert_cmpmem (da, na, db, nb);
	g_assert_cmpfloat (lrg_building_destruction_get_integrity (b.bridge, lrg_build_grid_get_building_at (b.grid[0], 1, 1)),
	                   ==, lrg_building_destruction_get_integrity (a.bridge, a.f));

	site_clear (&b);
	site_clear (&a);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);

	g_test_add_func ("/building-destruction/piece", test_piece);
	g_test_add_func ("/building-destruction/mapping", test_mapping);
	g_test_add_func ("/building-destruction/pieces-and-defs", test_pieces_and_defs);
	g_test_add_func ("/building-destruction/grids", test_grids);
	g_test_add_func ("/building-destruction/hut", test_hut);
	g_test_add_func ("/building-destruction/join-budget", test_join_budget);
	g_test_add_func ("/building-destruction/remove-walls", test_remove_walls);
	g_test_add_func ("/building-destruction/blast-and-repair", test_blast_and_repair);
	g_test_add_func ("/building-destruction/supported", test_supported);
	g_test_add_func ("/building-destruction/add-instance", test_add_instance);
	g_test_add_func ("/building-destruction/collapse-threshold", test_collapse_threshold);
	g_test_add_func ("/building-destruction/save-load", test_save_load);
	g_test_add_func ("/building-destruction/load-failures", test_load_failures);
	g_test_add_func ("/building-destruction/determinism", test_determinism);
	g_test_add_func ("/building-destruction/dispose", test_dispose);
	g_test_add_func ("/building-destruction/repair-cycles", test_repair_cycles);
	g_test_add_func ("/building-destruction/repair-before-destroyed", test_repair_before_destroyed);
	g_test_add_func ("/building-destruction/old-piece-list", test_old_piece_list);
	g_test_add_func ("/building-destruction/placement-binding", test_placement_binding);
	g_test_add_func ("/building-destruction/rebuild-after-join-beside-damage",
	                 test_rebuild_after_join_beside_damage);

	return g_test_run ();
}
