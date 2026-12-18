/* test-procgen-structure.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Destructible structures from procgen grids: the option structs, the
 * greedy merge (non-overlapping, face-touching boxes that cover exactly
 * the wall cells), openings, floors and roofs, one-cell and empty grids,
 * the seeded building generator (floor plans, determinism), structures
 * that stand, blasts that bring part of them down, the part-to-cells
 * mapping and the grid write-back, and the 2D tilemap variant.
 */

#include <glib.h>
#include <math.h>
#include <string.h>
#include <libregnum.h>

#define STEP (1.0 / 60.0)

/* ==========================================================================
 * Helpers
 * ========================================================================== */

/* A destruction world on a ground plane. */
typedef struct
{
	LrgDynamicsWorld    *dynamics;
	LrgDestructionWorld *world;
} Scene;

static void
scene_init (Scene *s)
{
	const gfloat up[3] = { 0.0f, 1.0f, 0.0f };
	guint        ground;

	s->dynamics = lrg_dynamics_world_new ();
	g_assert_true (lrg_dynamics_world_add_plane (s->dynamics, up, 0.0f, &ground, NULL));
	s->world = lrg_destruction_world_new ();
	lrg_destruction_world_set_dynamics (s->world, s->dynamics);
}

static void
scene_step (Scene *s,
            guint  steps)
{
	guint i;

	for (i = 0; i < steps; i++)
	{
		lrg_dynamics_world_step (s->dynamics, (gfloat) STEP, NULL, NULL);
		lrg_destruction_world_step (s->world, STEP);
	}
}

static void
scene_clear (Scene *s)
{
	g_clear_object (&s->world);
	g_clear_object (&s->dynamics);
}

/* boxes_overlap:
 * Whether two part boxes share volume (more than rounding). */
static gboolean
boxes_overlap (const LrgProcgenStructurePart *a,
               const LrgProcgenStructurePart *b)
{
	guint k;

	for (k = 0; k < 3; k++)
	{
		if (a->max[k] <= b->min[k] + 1e-5f || b->max[k] <= a->min[k] + 1e-5f)
			return FALSE;
	}
	return TRUE;
}

/* boxes_share_face:
 * Whether two part boxes touch over an area: equal coordinates on one
 * axis and overlapping extents on the two others. */
static gboolean
boxes_share_face (const LrgProcgenStructurePart *a,
                  const LrgProcgenStructurePart *b)
{
	guint axis;

	for (axis = 0; axis < 3; axis++)
	{
		guint u = (axis + 1) % 3;
		guint v = (axis + 2) % 3;

		if (a->max[axis] != b->min[axis] && b->max[axis] != a->min[axis])
			continue;
		if (a->max[u] > b->min[u] + 1e-5f && b->max[u] > a->min[u] + 1e-5f &&
		    a->max[v] > b->min[v] + 1e-5f && b->max[v] > a->min[v] + 1e-5f)
			return TRUE;
	}
	return FALSE;
}

/* cell_owner:
 * Fills @owner (one entry per cell, -1 = none) with the index of the
 * part of @kind and @storey covering each cell, and checks that no cell
 * is covered twice. */
static void
cell_owners (LrgDestructibleMesh         *mesh,
             LrgProcgenStructurePartKind  kind,
             guint                        storey,
             gint                         grid_w,
             gint                         grid_h,
             gint                        *owner)
{
	guint n = lrg_destructible_mesh_get_part_count (mesh);
	guint p;
	gint  i;

	for (i = 0; i < grid_w * grid_h; i++)
		owner[i] = -1;
	for (p = 0; p < n; p++)
	{
		LrgProcgenStructurePart part;
		gint                    x;
		gint                    y;

		g_assert_true (lrg_procgen_structure_get_part_cells (mesh, p, &part));
		if (part.kind != kind || part.storey != storey)
			continue;
		g_assert_cmpint (part.x, >=, 0);
		g_assert_cmpint (part.y, >=, 0);
		g_assert_cmpint (part.x + part.width, <=, grid_w);
		g_assert_cmpint (part.y + part.height, <=, grid_h);
		for (y = part.y; y < part.y + part.height; y++)
		{
			for (x = part.x; x < part.x + part.width; x++)
			{
				g_assert_cmpint (owner[y * grid_w + x], ==, -1);
				owner[y * grid_w + x] = (gint) p;
			}
		}
	}
}

/* check_parts_disjoint:
 * No two parts of the mesh overlap. */
static void
check_parts_disjoint (LrgDestructibleMesh *mesh)
{
	guint n = lrg_destructible_mesh_get_part_count (mesh);
	guint a;
	guint b;

	for (a = 0; a < n; a++)
	{
		LrgProcgenStructurePart pa;

		g_assert_true (lrg_procgen_structure_get_part_cells (mesh, a, &pa));
		for (b = a + 1; b < n; b++)
		{
			LrgProcgenStructurePart pb;

			g_assert_true (lrg_procgen_structure_get_part_cells (mesh, b, &pb));
			g_assert_false (boxes_overlap (&pa, &pb));
		}
	}
}

/* ==========================================================================
 * Options
 * ========================================================================== */

static void
test_structure_options (void)
{
	g_autoptr(LrgProcgenStructureOptions) o = lrg_procgen_structure_options_new ();
	g_autoptr(LrgProcgenStructureOptions) copy = NULL;
	LrgProcgenStructureOptions            stack;
	const LrgProcgenStructureRule        *rule;
	g_autoptr(GError)                     error = NULL;
	guint                                 i;

	g_assert_true (g_type_is_a (LRG_TYPE_PROCGEN_STRUCTURE_OPTIONS, G_TYPE_BOXED));

	/* the defaults: walls of concrete, doors of wood, floors open */
	lrg_procgen_structure_options_init (&stack);
	g_assert_cmpmem (o, sizeof *o, &stack, sizeof stack);
	g_assert_cmpfloat (o->cell_size, ==, 1.0f);
	g_assert_cmpfloat (o->wall_height, ==, 3.0f);
	g_assert_false (o->floor);
	g_assert_false (o->roof);
	g_assert_true (o->ground_anchor);
	g_assert_true (o->prepare);
	g_assert_cmpuint (o->n_rules, ==, 4);
	rule = lrg_procgen_structure_options_get_rule (o, LRG_PROCGEN_CELL_WALL);
	g_assert_nonnull (rule);
	g_assert_cmpint (rule->role, ==, LRG_PROCGEN_STRUCTURE_ROLE_WALL);
	g_assert_cmpstr (rule->material, ==, "concrete");
	rule = lrg_procgen_structure_options_get_rule (o, LRG_PROCGEN_CELL_DOOR);
	g_assert_cmpstr (rule->material, ==, "wood");
	rule = lrg_procgen_structure_options_get_rule (o, LRG_PROCGEN_CELL_FLOOR);
	g_assert_cmpint (rule->role, ==, LRG_PROCGEN_STRUCTURE_ROLE_OPEN);
	g_assert_null (lrg_procgen_structure_options_get_rule (o, LRG_PROCGEN_CELL_WATER));
	g_assert_true (lrg_procgen_structure_options_validate (o, &error));
	g_assert_no_error (error);

	/* the cell table: replace, add, remove */
	g_assert_true (lrg_procgen_structure_options_set_wall (o, LRG_PROCGEN_CELL_WALL, "brick"));
	g_assert_cmpuint (o->n_rules, ==, 4);
	g_assert_cmpstr (lrg_procgen_structure_options_get_rule (o, LRG_PROCGEN_CELL_WALL)->material, ==, "brick");
	g_assert_true (lrg_procgen_structure_options_set_opening (o, 40, "brick", 0.3f, 0.8f));
	rule = lrg_procgen_structure_options_get_rule (o, 40);
	g_assert_cmpint (rule->role, ==, LRG_PROCGEN_STRUCTURE_ROLE_OPENING);
	g_assert_cmpfloat (rule->sill, ==, 0.3f);
	g_assert_cmpfloat (rule->lintel, ==, 0.8f);
	g_assert_true (lrg_procgen_structure_options_set_open (o, LRG_PROCGEN_CELL_WATER));
	g_assert_cmpuint (o->n_rules, ==, 6);
	g_assert_true (lrg_procgen_structure_options_clear_tag (o, LRG_PROCGEN_CELL_WATER));
	g_assert_false (lrg_procgen_structure_options_clear_tag (o, LRG_PROCGEN_CELL_WATER));
	g_assert_cmpuint (o->n_rules, ==, 5);
	g_assert_nonnull (lrg_procgen_structure_options_get_rule (o, 40));
	/* refused: no name, a name that does not fit, fractions out of range */
	g_assert_false (lrg_procgen_structure_options_set_wall (o, 41, ""));
	g_assert_false (lrg_procgen_structure_options_set_wall (o, 41, NULL));
	g_assert_false (lrg_procgen_structure_options_set_wall (o, 41, "a-material-name-that-is-far-too-long-to-fit"));
	g_assert_false (lrg_procgen_structure_options_set_opening (o, 41, "brick", 0.8f, 0.3f));
	g_assert_false (lrg_procgen_structure_options_set_opening (o, 41, "brick", -0.1f, 0.5f));
	g_assert_false (lrg_procgen_structure_options_set_opening (o, 41, "brick", 0.1f, 1.5f));
	g_assert_false (lrg_procgen_structure_options_set_opening (o, 41, "", 0.1f, 0.5f));
	g_assert_null (lrg_procgen_structure_options_get_rule (o, 41));
	/* a full table takes no more tags, but still replaces */
	for (i = 100; o->n_rules < LRG_PROCGEN_STRUCTURE_MAX_RULES; i++)
		g_assert_true (lrg_procgen_structure_options_set_open (o, (guint8) i));
	g_assert_false (lrg_procgen_structure_options_set_open (o, 250));
	g_assert_false (lrg_procgen_structure_options_set_wall (o, 250, "brick"));
	g_assert_false (lrg_procgen_structure_options_set_opening (o, 250, "brick", 0.0f, 0.5f));
	g_assert_true (lrg_procgen_structure_options_set_wall (o, 100, "stone"));
	g_assert_true (lrg_procgen_structure_options_validate (o, NULL));

	copy = lrg_procgen_structure_options_copy (o);
	g_assert_cmpmem (o, sizeof *o, copy, sizeof *copy);
	lrg_procgen_structure_options_free (NULL);

	/* every bad field is refused */
	for (i = 0; i < 18; i++)
	{
		LrgProcgenStructureOptions bad;

		lrg_procgen_structure_options_init (&bad);
		switch (i)
		{
		case 0: bad.cell_size = 0.0f; break;
		case 1: bad.wall_height = -1.0f; break;
		case 2: bad.origin[1] = NAN; break;
		case 3: bad.floor = TRUE; bad.floor_thickness = 5.0f; break;
		case 4: bad.floor = TRUE; g_strlcpy (bad.floor_material, "cheese", sizeof bad.floor_material); break;
		case 5: bad.roof = TRUE; bad.roof_thickness = 0.0f; break;
		case 6: bad.roof = TRUE; bad.roof_material[0] = '\0'; break;
		case 7: bad.max_run = 0; break;
		case 8: bad.max_slab_run = 0; break;
		case 9: bad.chunk_size = -1.0f; break;
		case 10: bad.max_chunks = 0; break;
		case 11: bad.max_chunks = LRG_FRACTURE_MAX_CHUNKS + 1; break;
		case 12: bad.hierarchy_depth = 5; break;
		case 13: bad.strength_scale = 0.0; break;
		case 14: bad.n_rules = LRG_PROCGEN_STRUCTURE_MAX_RULES + 1; break;
		case 15: bad.rules[1].tag = bad.rules[0].tag; break;
		case 16: g_strlcpy (bad.rules[0].material, "cheese", sizeof bad.rules[0].material); break;
		default: bad.rules[0].role = (LrgProcgenStructureRole) 9; break;
		}
		g_assert_false (lrg_procgen_structure_options_validate (&bad, &error));
		g_assert_error (error, LRG_PROCGEN_ERROR, LRG_PROCGEN_ERROR_INVALID_CONFIG);
		g_clear_error (&error);
	}
	/* a doorway whose lintel would lie inside the floor slab */
	{
		LrgProcgenStructureOptions bad;

		lrg_procgen_structure_options_init (&bad);
		bad.floor = TRUE;
		bad.floor_thickness = 1.0f;
		g_assert_true (lrg_procgen_structure_options_set_opening (&bad, 40, "wood", 0.0f, 0.2f));
		g_assert_false (lrg_procgen_structure_options_validate (&bad, &error));
		g_assert_error (error, LRG_PROCGEN_ERROR, LRG_PROCGEN_ERROR_INVALID_CONFIG);
		g_clear_error (&error);
	}
}

static void
test_building_options (void)
{
	g_autoptr(LrgProcgenBuildingOptions) o = lrg_procgen_building_options_new ();
	g_autoptr(LrgProcgenBuildingOptions) copy = lrg_procgen_building_options_copy (o);
	LrgProcgenBuildingOptions            stack;
	g_autoptr(GError)                    error = NULL;
	guint                                i;

	g_assert_true (g_type_is_a (LRG_TYPE_PROCGEN_BUILDING_OPTIONS, G_TYPE_BOXED));
	lrg_procgen_building_options_init (&stack);
	g_assert_cmpmem (o, sizeof *o, &stack, sizeof stack);
	g_assert_cmpmem (o, sizeof *o, copy, sizeof *copy);
	g_assert_cmpuint (o->width, ==, 16);
	g_assert_cmpuint (o->depth, ==, 12);
	g_assert_cmpuint (o->storeys, ==, 2);
	g_assert_cmpstr (o->wall_material, ==, "brick");
	g_assert_cmpstr (o->slab_material, ==, "concrete");
	g_assert_true (lrg_procgen_building_options_validate (o, &error));
	g_assert_no_error (error);
	lrg_procgen_building_options_free (NULL);

	/* a footprint with no room inside */
	stack.width = 4;
	g_assert_false (lrg_procgen_building_options_validate (&stack, &error));
	g_assert_error (error, LRG_PROCGEN_ERROR, LRG_PROCGEN_ERROR_TOO_SMALL);
	g_clear_error (&error);
	g_assert_null (lrg_procgen_building_generate ("b", 1, &stack, &error));
	g_assert_error (error, LRG_PROCGEN_ERROR, LRG_PROCGEN_ERROR_TOO_SMALL);
	g_clear_error (&error);
	g_assert_null (lrg_procgen_building_generate_grid (1, &stack, 0, &error));
	g_assert_error (error, LRG_PROCGEN_ERROR, LRG_PROCGEN_ERROR_TOO_SMALL);
	g_clear_error (&error);

	for (i = 0; i < 24; i++)
	{
		LrgProcgenBuildingOptions bad;

		lrg_procgen_building_options_init (&bad);
		switch (i)
		{
		case 0: bad.width = 300; break;
		case 1: bad.storeys = 0; break;
		case 2: bad.storeys = LRG_PROCGEN_STRUCTURE_MAX_STOREYS + 1; break;
		case 3: bad.cell_size = 0.0f; break;
		case 4: bad.storey_height = INFINITY; break;
		case 5: bad.slab_thickness = 4.0f; break;
		case 6: bad.origin[2] = NAN; break;
		case 7: bad.window_chance = 1.5f; break;
		case 8: bad.window_width = 0; break;
		case 9: bad.window_width = 11; break;
		case 10: bad.window_sill = 0.9f; break;
		case 11: bad.window_lintel = 1.2f; break;
		case 12: bad.door_width = 0; break;
		case 13: bad.door_width = 20; break;
		case 14: bad.door_lintel = 0.0f; break;
		case 15: bad.min_room = 1; break;
		case 16: bad.max_span = 1; break;
		case 17: g_strlcpy (bad.wall_material, "cheese", sizeof bad.wall_material); break;
		case 18: bad.partition_material[0] = '\0'; break;
		case 19: memset (bad.slab_material, 'x', sizeof bad.slab_material); break;
		case 20: g_strlcpy (bad.pillar_material, "cheese", sizeof bad.pillar_material); break;
		case 21: bad.chunk_size = NAN; break;
		case 22: bad.max_chunks = 0; break;
		default: bad.strength_scale = -1.0; break;
		}
		g_assert_false (lrg_procgen_building_options_validate (&bad, &error));
		g_assert_error (error, LRG_PROCGEN_ERROR, LRG_PROCGEN_ERROR_INVALID_CONFIG);
		g_clear_error (&error);
		g_assert_null (lrg_procgen_building_generate ("b", 1, &bad, &error));
		g_assert_error (error, LRG_PROCGEN_ERROR, LRG_PROCGEN_ERROR_INVALID_CONFIG);
		g_clear_error (&error);
	}
	{
		LrgProcgenBuildingOptions bad;

		lrg_procgen_building_options_init (&bad);
		bad.hierarchy_depth = 9;
		g_assert_false (lrg_procgen_building_options_validate (&bad, NULL));
	}
}

/* ==========================================================================
 * The merge
 * ========================================================================== */

/* A plan with long walls, a thick block, a door and a custom tag. */
static const gchar *merge_plan =
	"############\n"
	"#....#.....#\n"
	"#....+.....#\n"
	"#....#..##.#\n"
	"#....#..##.#\n"
	"###a########\n";

/* The merge: every wall cell is in exactly one wall box, no other cell
 * is, the boxes are the cells' boxes, they do not overlap, neighbouring
 * cells of different boxes share a face, runs are capped, and the part
 * order is the documented one. */
static void
test_merge (void)
{
	g_autoptr(LrgProcgenGrid)      grid = lrg_procgen_grid_new_from_string (merge_plan, NULL);
	g_autoptr(LrgDestructibleMesh) mesh = NULL;
	g_autoptr(GError)              error = NULL;
	LrgProcgenStructureOptions     o;
	LrgProcgenStructurePart        part;
	LrgStressSolver               *solver;
	gint                           w = 12;
	gint                           h = 6;
	gint                           owner[12 * 6];
	guint                          fracture_bonds = 0;
	guint                          n;
	guint                          p;
	gint                           x;
	gint                           y;

	g_assert_nonnull (grid);
	lrg_procgen_structure_options_init (&o);
	o.cell_size = 0.5f;
	o.wall_height = 2.5f;
	o.origin[0] = 10.0f;
	o.origin[1] = 1.0f;
	o.origin[2] = -4.0f;
	o.max_run = 5;
	/* the custom tag 'a' is a stone wall of its own */
	g_assert_true (lrg_procgen_structure_options_set_wall (&o, LRG_PROCGEN_CELL_CUSTOM, "stone"));
	mesh = lrg_procgen_structure_build (grid, "merge", &o, &error);
	g_assert_no_error (error);
	g_assert_nonnull (mesh);
	g_assert_true (lrg_destructible_mesh_is_prepared (mesh));
	g_assert_cmpuint (lrg_procgen_structure_get_storey_count (mesh), ==, 1);
	n = lrg_destructible_mesh_get_part_count (mesh);

	/* cell by cell against the grid */
	cell_owners (mesh, LRG_PROCGEN_STRUCTURE_PART_WALL, 0, w, h, owner);
	for (y = 0; y < h; y++)
	{
		for (x = 0; x < w; x++)
		{
			guint8   tag = lrg_procgen_grid_get_cell (grid, x, y);
			gboolean solid = tag == LRG_PROCGEN_CELL_WALL || tag == LRG_PROCGEN_CELL_DOOR ||
			                 tag == LRG_PROCGEN_CELL_CUSTOM;

			g_assert_cmpint (owner[y * w + x] >= 0, ==, solid);
			if (!solid)
				continue;
			g_assert_true (lrg_procgen_structure_get_part_cells (mesh, (guint) owner[y * w + x], &part));
			/* a box only holds cells of its own tag */
			g_assert_cmpuint (part.tag, ==, tag);
		}
	}

	for (p = 0; p < n; p++)
	{
		LrgDestructionMaterial *material = lrg_destructible_mesh_get_part_material (mesh, p);
		LrgFracture            *fracture = lrg_destructible_mesh_get_part_fracture (mesh, p);
		const gchar            *expect;

		g_assert_true (lrg_procgen_structure_get_part_cells (mesh, p, &part));
		g_assert_cmpint (part.kind, ==, LRG_PROCGEN_STRUCTURE_PART_WALL);
		g_assert_cmpuint (part.storey, ==, 0);
		/* runs are capped */
		g_assert_cmpint (part.width, <=, 5);
		g_assert_cmpint (part.height, <=, 5);
		/* the box is exactly its cells, on the ground, wall high */
		g_assert_cmpfloat (part.min[0], ==, 10.0f + (gfloat) part.x * 0.5f);
		g_assert_cmpfloat (part.max[0], ==, 10.0f + (gfloat) (part.x + part.width) * 0.5f);
		g_assert_cmpfloat (part.min[2], ==, -4.0f + (gfloat) part.y * 0.5f);
		g_assert_cmpfloat (part.max[2], ==, -4.0f + (gfloat) (part.y + part.height) * 0.5f);
		g_assert_cmpfloat (part.min[1], ==, 1.0f);
		g_assert_cmpfloat (part.max[1], ==, 3.5f);
		/* the material follows the tag */
		expect = part.tag == LRG_PROCGEN_CELL_DOOR ? "wood" : (part.tag == LRG_PROCGEN_CELL_CUSTOM ? "stone" : "concrete");
		g_assert_cmpstr (lrg_destruction_material_get_name (material), ==, expect);
		fracture_bonds += lrg_fracture_get_bond_count (fracture);
	}
	check_parts_disjoint (mesh);

	/* neighbouring wall cells of different boxes: the boxes share a face */
	for (y = 0; y < h; y++)
	{
		for (x = 0; x < w; x++)
		{
			static const gint dx[2] = { 1, 0 };
			static const gint dy[2] = { 0, 1 };
			guint             k;

			for (k = 0; k < 2; k++)
			{
				gint                    nx = x + dx[k];
				gint                    ny = y + dy[k];
				LrgProcgenStructurePart other;

				if (nx >= w || ny >= h || owner[y * w + x] < 0 || owner[ny * w + nx] < 0 ||
				    owner[y * w + x] == owner[ny * w + nx])
					continue;
				g_assert_true (lrg_procgen_structure_get_part_cells (mesh, (guint) owner[y * w + x], &part));
				g_assert_true (lrg_procgen_structure_get_part_cells (mesh, (guint) owner[ny * w + nx], &other));
				g_assert_true (boxes_share_face (&part, &other));
			}
		}
	}
	/* and the faces are bonded: the graph has more bonds than the
	 * fractures brought, and one island (everything stands) */
	solver = lrg_destructible_mesh_get_stress_solver (mesh);
	g_assert_cmpuint (lrg_stress_solver_get_bond_count (solver), >, fracture_bonds);

	/* the order: row 0's run first, capped at five cells, then the next
	 * run of the row; the door and the custom cell are boxes of their own */
	g_assert_true (lrg_procgen_structure_get_part_cells (mesh, 0, &part));
	g_assert_cmpint (part.x, ==, 0);
	g_assert_cmpint (part.y, ==, 0);
	g_assert_cmpint (part.width, ==, 5);
	g_assert_cmpint (part.height, ==, 1);
	g_assert_true (lrg_procgen_structure_get_part_cells (mesh, 1, &part));
	g_assert_cmpint (part.x, ==, 5);
	g_assert_cmpint (part.width, ==, 5);
	/* the third run of row 0 is two cells wide and grows down the east
	 * wall as far as both columns are wall: only row 0 */
	g_assert_true (lrg_procgen_structure_get_part_cells (mesh, 2, &part));
	g_assert_cmpint (part.x, ==, 10);
	g_assert_cmpint (part.width, ==, 2);
	g_assert_cmpint (part.height, ==, 1);
	/* the west wall: one cell wide, grown downwards */
	g_assert_true (lrg_procgen_structure_get_part_cells (mesh, 3, &part));
	g_assert_cmpint (part.x, ==, 0);
	g_assert_cmpint (part.y, ==, 1);
	g_assert_cmpint (part.width, ==, 1);
	g_assert_cmpint (part.height, ==, 5);
	/* the thick block starts in row 3 and takes the two cells of the
	 * south wall under it too: they were still unclaimed */
	g_assert_true (lrg_procgen_structure_get_part_cells (mesh, (guint) owner[3 * w + 8], &part));
	g_assert_cmpint (part.width, ==, 2);
	g_assert_cmpint (part.height, ==, 3);
	g_assert_cmpint (owner[5 * w + 8], ==, owner[3 * w + 8]);
	g_assert_true (lrg_procgen_structure_get_part_cells (mesh, (guint) owner[2 * w + 5], &part));
	g_assert_cmpuint (part.tag, ==, LRG_PROCGEN_CELL_DOOR);
	g_assert_cmpint (part.width * part.height, ==, 1);
	g_assert_true (lrg_procgen_structure_get_part_cells (mesh, (guint) owner[5 * w + 3], &part));
	g_assert_cmpuint (part.tag, ==, LRG_PROCGEN_CELL_CUSTOM);

	/* unknown parts */
	g_assert_false (lrg_procgen_structure_get_part_cells (mesh, n, &part));
	g_assert_cmpint (part.width, ==, 0);

	/* the structure keeps a copy of its grid and knows its frame */
	{
		LrgProcgenGrid *kept = lrg_procgen_structure_get_grid (mesh, 0);
		gfloat          origin[3];

		g_assert_nonnull (kept);
		g_assert_true (kept != grid);
		g_assert_cmpuint (lrg_procgen_grid_hash (kept), ==, lrg_procgen_grid_hash (grid));
		g_assert_null (lrg_procgen_structure_get_grid (mesh, 1));
		g_assert_cmpfloat (lrg_procgen_structure_get_cell_size (mesh, origin), ==, 0.5f);
		g_assert_cmpfloat (origin[0], ==, 10.0f);
		g_assert_cmpfloat (origin[1], ==, 1.0f);
		g_assert_cmpfloat (origin[2], ==, -4.0f);
		g_assert_cmpfloat (lrg_procgen_structure_get_cell_size (mesh, NULL), ==, 0.5f);
	}

	/* the same grid and options: the same structure; another fracture
	 * seed: another one */
	{
		g_autoptr(LrgDestructibleMesh) again = lrg_procgen_structure_build (grid, "again", &o, NULL);
		g_autoptr(LrgDestructibleMesh) other = NULL;

		g_assert_cmpuint (lrg_procgen_structure_hash (mesh), !=, 0);
		g_assert_cmpuint (lrg_procgen_structure_hash (mesh), ==, lrg_procgen_structure_hash (again));
		o.seed = 2;
		other = lrg_procgen_structure_build (grid, "other", &o, NULL);
		g_assert_cmpuint (lrg_procgen_structure_hash (mesh), !=, lrg_procgen_structure_hash (other));
	}
}

/* Openings, floors and roofs: sills and lintels over the opening's
 * cells, floor slabs under exactly the open cells and doorways, roof
 * slabs over everything, nothing overlapping. */
static void
test_openings_floors_roofs (void)
{
	static const gchar *plan =
		"#######\n"
		"#.....#\n"
		"a.....b\n"
		"#.....#\n"
		"###~###\n";
	g_autoptr(LrgProcgenGrid)      grid = lrg_procgen_grid_new_from_string (plan, NULL);
	g_autoptr(LrgDestructibleMesh) mesh = NULL;
	g_autoptr(LrgDestructibleMesh) rooms = NULL;
	g_autoptr(GError)              error = NULL;
	LrgProcgenStructureOptions     o;
	LrgProcgenStructurePart        part;
	LrgProcgenRoom                 room = { 1, 1, 2, 2 };
	gint                           w = 7;
	gint                           h = 5;
	gint                           owner[7 * 5];
	guint                          counts[5] = { 0, 0, 0, 0, 0 };
	guint                          n;
	guint                          p;
	gint                           x;
	gint                           y;
	Scene                          s;

	lrg_procgen_structure_options_init (&o);
	o.floor = TRUE;
	o.roof = TRUE;
	o.max_slab_run = 4;
	/* 'a': a window; 'b': a doorway; water ('~') has no rule: a gap */
	g_assert_true (lrg_procgen_structure_options_set_opening (&o, LRG_PROCGEN_CELL_CUSTOM, "brick", 0.3f, 0.8f));
	g_assert_true (lrg_procgen_structure_options_set_opening (&o, LRG_PROCGEN_CELL_CUSTOM + 1, "brick", 0.0f, 0.7f));
	mesh = lrg_procgen_structure_build (grid, "house", &o, &error);
	g_assert_no_error (error);
	g_assert_nonnull (mesh);
	n = lrg_destructible_mesh_get_part_count (mesh);
	for (p = 0; p < n; p++)
	{
		g_assert_true (lrg_procgen_structure_get_part_cells (mesh, p, &part));
		counts[part.kind]++;
		switch (part.kind)
		{
		case LRG_PROCGEN_STRUCTURE_PART_SILL:
			g_assert_cmpuint (part.tag, ==, LRG_PROCGEN_CELL_CUSTOM);
			g_assert_cmpfloat (part.min[1], ==, 0.0f);
			g_assert_cmpfloat_with_epsilon (part.max[1], 0.9f, 1e-5);
			break;
		case LRG_PROCGEN_STRUCTURE_PART_LINTEL:
			g_assert_cmpfloat_with_epsilon (part.min[1], part.tag == LRG_PROCGEN_CELL_CUSTOM ? 2.4f : 2.1f, 1e-5);
			g_assert_cmpfloat (part.max[1], ==, 3.0f);
			break;
		case LRG_PROCGEN_STRUCTURE_PART_FLOOR:
			g_assert_cmpfloat (part.min[1], ==, 0.0f);
			g_assert_cmpfloat (part.max[1], ==, 0.2f);
			g_assert_cmpint (part.width, <=, 4);
			g_assert_cmpstr (lrg_destruction_material_get_name (lrg_destructible_mesh_get_part_material (mesh, p)), ==,
			                 "concrete");
			break;
		case LRG_PROCGEN_STRUCTURE_PART_ROOF:
			g_assert_cmpfloat (part.min[1], ==, 3.0f);
			g_assert_cmpfloat (part.max[1], ==, 3.25f);
			g_assert_cmpint (part.width, <=, 4);
			break;
		case LRG_PROCGEN_STRUCTURE_PART_WALL:
		default:
			g_assert_cmpfloat (part.max[1], ==, 3.0f);
			break;
		}
	}
	g_assert_cmpuint (counts[LRG_PROCGEN_STRUCTURE_PART_SILL], ==, 1);
	g_assert_cmpuint (counts[LRG_PROCGEN_STRUCTURE_PART_LINTEL], ==, 2);
	g_assert_cmpuint (counts[LRG_PROCGEN_STRUCTURE_PART_FLOOR], >=, 2);
	g_assert_cmpuint (counts[LRG_PROCGEN_STRUCTURE_PART_ROOF], >=, 2);
	check_parts_disjoint (mesh);

	/* the parts come walls first, then floors, then the roof */
	{
		gint last = -1;

		for (p = 0; p < n; p++)
		{
			gint stage;

			g_assert_true (lrg_procgen_structure_get_part_cells (mesh, p, &part));
			stage = part.kind == LRG_PROCGEN_STRUCTURE_PART_FLOOR ? 1 : (part.kind == LRG_PROCGEN_STRUCTURE_PART_ROOF ? 2 : 0);
			g_assert_cmpint (stage, >=, last);
			last = stage;
		}
	}

	/* floors: exactly the floor cells and the doorway */
	cell_owners (mesh, LRG_PROCGEN_STRUCTURE_PART_FLOOR, 0, w, h, owner);
	for (y = 0; y < h; y++)
	{
		for (x = 0; x < w; x++)
		{
			guint8 tag = lrg_procgen_grid_get_cell (grid, x, y);

			g_assert_cmpint (owner[y * w + x] >= 0, ==,
			                 tag == LRG_PROCGEN_CELL_FLOOR || tag == LRG_PROCGEN_CELL_CUSTOM + 1);
		}
	}
	/* the roof: everything but the cell without a rule */
	cell_owners (mesh, LRG_PROCGEN_STRUCTURE_PART_ROOF, 0, w, h, owner);
	for (y = 0; y < h; y++)
	{
		for (x = 0; x < w; x++)
			g_assert_cmpint (owner[y * w + x] >= 0, ==, lrg_procgen_grid_get_cell (grid, x, y) != LRG_PROCGEN_CELL_WATER);
	}

	/* it stands, roof and all */
	scene_init (&s);
	g_assert_true (lrg_destruction_world_add (s.world, LRG_DESTRUCTIBLE (mesh), NULL));
	scene_step (&s, 240);
	g_assert_cmpuint (lrg_destructible_mesh_count_chunks (mesh, LRG_DESTRUCTION_CHUNK_ATTACHED), ==,
	                  lrg_destructible_mesh_get_chunk_count (mesh));
	g_assert_cmpint (lrg_destructible_get_state (LRG_DESTRUCTIBLE (mesh)), ==, LRG_DESTRUCTIBLE_STATE_INTACT);
	scene_clear (&s);

	/* a roof over the rooms only: the room and the ring round it */
	lrg_procgen_grid_add_room (grid, &room);
	o.roof_rooms_only = TRUE;
	rooms = lrg_procgen_structure_build (grid, "rooms", &o, &error);
	g_assert_no_error (error);
	cell_owners (rooms, LRG_PROCGEN_STRUCTURE_PART_ROOF, 0, w, h, owner);
	for (y = 0; y < h; y++)
	{
		for (x = 0; x < w; x++)
			g_assert_cmpint (owner[y * w + x] >= 0, ==, x <= 3 && y <= 3);
	}
}

/* The smallest grids, grids that build nothing, bad arguments, and a
 * structure left unprepared. */
static void
test_small_and_empty (void)
{
	g_autoptr(LrgProcgenGrid)      one = lrg_procgen_grid_new (1, 1);
	g_autoptr(LrgProcgenGrid)      empty = lrg_procgen_grid_new (4, 3);
	g_autoptr(LrgDestructibleMesh) pillar = NULL;
	g_autoptr(LrgDestructibleMesh) slab = NULL;
	g_autoptr(LrgDestructibleMesh) open = NULL;
	g_autoptr(LrgDestructibleMesh) plain = lrg_destructible_mesh_new ("plain");
	g_autoptr(GError)              error = NULL;
	LrgProcgenStructureOptions     o;
	LrgProcgenStructurePart        part;
	gfloat                         origin[3] = { 9.0f, 9.0f, 9.0f };
	Scene                          s;

	/* one wall cell: one part, one box, standing (the default options) */
	pillar = lrg_procgen_structure_build (one, "pillar", NULL, &error);
	g_assert_no_error (error);
	g_assert_nonnull (pillar);
	g_assert_cmpuint (lrg_destructible_mesh_get_part_count (pillar), ==, 1);
	g_assert_true (lrg_procgen_structure_get_part_cells (pillar, 0, &part));
	g_assert_cmpint (part.width, ==, 1);
	g_assert_cmpint (part.height, ==, 1);
	g_assert_cmpfloat (part.max[0], ==, 1.0f);
	g_assert_cmpfloat (part.max[1], ==, 3.0f);
	scene_init (&s);
	g_assert_true (lrg_destruction_world_add (s.world, LRG_DESTRUCTIBLE (pillar), NULL));
	scene_step (&s, 120);
	g_assert_cmpuint (lrg_destructible_mesh_count_chunks (pillar, LRG_DESTRUCTION_CHUNK_ATTACHED), ==,
	                  lrg_destructible_mesh_get_chunk_count (pillar));
	scene_clear (&s);

	/* a grid without walls builds nothing ... */
	lrg_procgen_grid_fill (empty, LRG_PROCGEN_CELL_FLOOR);
	g_assert_null (lrg_procgen_structure_build (empty, "empty", NULL, &error));
	g_assert_error (error, LRG_PROCGEN_ERROR, LRG_PROCGEN_ERROR_FAILED);
	g_clear_error (&error);
	/* ... unless floors are asked for: one slab under it all */
	lrg_procgen_structure_options_init (&o);
	o.floor = TRUE;
	slab = lrg_procgen_structure_build (empty, "slab", &o, &error);
	g_assert_no_error (error);
	g_assert_cmpuint (lrg_destructible_mesh_get_part_count (slab), ==, 1);
	g_assert_true (lrg_procgen_structure_get_part_cells (slab, 0, &part));
	g_assert_cmpint (part.kind, ==, LRG_PROCGEN_STRUCTURE_PART_FLOOR);
	g_assert_cmpint (part.width, ==, 4);
	g_assert_cmpint (part.height, ==, 3);
	/* a grid of cells without a rule builds nothing either */
	lrg_procgen_grid_fill (empty, LRG_PROCGEN_CELL_VOID);
	g_assert_null (lrg_procgen_structure_build (empty, "void", &o, &error));
	g_assert_error (error, LRG_PROCGEN_ERROR, LRG_PROCGEN_ERROR_FAILED);
	g_clear_error (&error);

	/* bad ids and options */
	g_assert_null (lrg_procgen_structure_build (one, "", NULL, &error));
	g_assert_error (error, LRG_PROCGEN_ERROR, LRG_PROCGEN_ERROR_INVALID_CONFIG);
	g_clear_error (&error);
	g_assert_null (lrg_procgen_structure_build (one, NULL, NULL, &error));
	g_assert_error (error, LRG_PROCGEN_ERROR, LRG_PROCGEN_ERROR_INVALID_CONFIG);
	g_clear_error (&error);
	o.cell_size = -1.0f;
	g_assert_null (lrg_procgen_structure_build (one, "bad", &o, &error));
	g_assert_error (error, LRG_PROCGEN_ERROR, LRG_PROCGEN_ERROR_INVALID_CONFIG);
	g_clear_error (&error);
	g_assert_null (lrg_procgen_building_generate ("", 1, NULL, &error));
	g_assert_error (error, LRG_PROCGEN_ERROR, LRG_PROCGEN_ERROR_INVALID_CONFIG);
	g_clear_error (&error);

	/* prepare off: the caller finishes it (and nothing is written back
	 * before it stands) */
	lrg_procgen_structure_options_init (&o);
	o.prepare = FALSE;
	o.ground_anchor = FALSE;
	open = lrg_procgen_structure_build (one, "open", &o, &error);
	g_assert_no_error (error);
	g_assert_false (lrg_destructible_mesh_is_prepared (open));
	g_assert_cmpuint (lrg_procgen_structure_write_back (open, 0, one, LRG_PROCGEN_CELL_FLOOR), ==, 0);
	g_assert_true (lrg_destructible_mesh_prepare (open, NULL));
	g_assert_cmpuint (lrg_procgen_structure_hash (open), ==, lrg_procgen_structure_hash (pillar));

	/* a destructible that was not generated has none of it */
	g_assert_cmpuint (lrg_procgen_structure_get_storey_count (plain), ==, 0);
	g_assert_null (lrg_procgen_structure_get_grid (plain, 0));
	g_assert_cmpfloat (lrg_procgen_structure_get_cell_size (plain, origin), ==, 0.0f);
	g_assert_cmpfloat (origin[0], ==, 0.0f);
	g_assert_false (lrg_procgen_structure_get_part_cells (plain, 0, &part));
	g_assert_cmpuint (lrg_procgen_structure_write_back (plain, 0, one, LRG_PROCGEN_CELL_FLOOR), ==, 0);
	g_assert_cmpuint (lrg_procgen_structure_hash (plain), ==, 0);
}

/* ==========================================================================
 * Buildings
 * ========================================================================== */

/* Floor plans: the ring of outer walls with windows and (on the ground
 * storey only) a door, partitions with doorways, every room reachable,
 * the same plan for the same seed. */
static void
test_building_plans (void)
{
	LrgProcgenBuildingOptions o;
	guint64                   seed;
	guint                     different = 0;
	guint                     pillars = 0;

	lrg_procgen_building_options_init (&o);
	o.width = 24;
	o.depth = 18;
	o.storeys = 3;
	o.max_span = 6;
	for (seed = 1; seed <= 12; seed++)
	{
		guint storey;

		for (storey = 0; storey < o.storeys; storey++)
		{
			g_autoptr(GError)         error = NULL;
			g_autoptr(LrgProcgenGrid) grid = lrg_procgen_building_generate_grid (seed, &o, storey, &error);
			g_autoptr(LrgProcgenGrid) again = lrg_procgen_building_generate_grid (seed, &o, storey, NULL);
			g_autoptr(LrgProcgenGrid) other = lrg_procgen_building_generate_grid (seed + 100, &o, storey, NULL);
			guint                     doors = 0;
			guint                     windows = 0;
			gint                      x;
			gint                      y;

			g_assert_no_error (error);
			g_assert_nonnull (grid);
			g_assert_cmpuint (lrg_procgen_grid_get_width (grid), ==, 24);
			g_assert_cmpuint (lrg_procgen_grid_get_height (grid), ==, 18);
			g_assert_cmpuint (lrg_procgen_grid_hash (grid), ==, lrg_procgen_grid_hash (again));
			if (lrg_procgen_grid_hash (grid) != lrg_procgen_grid_hash (other))
				different++;

			for (y = 0; y < 18; y++)
			{
				for (x = 0; x < 24; x++)
				{
					guint8   tag = lrg_procgen_grid_get_cell (grid, x, y);
					gboolean ring = x == 0 || y == 0 || x == 23 || y == 17;
					gboolean corner = (x == 0 || x == 23) && (y == 0 || y == 17);

					if (ring)
					{
						/* outer walls: wall, window or (ground) doorway */
						g_assert_true (tag == LRG_PROCGEN_CELL_WALL || tag == LRG_PROCGEN_BUILDING_CELL_WINDOW ||
						               tag == LRG_PROCGEN_BUILDING_CELL_DOORWAY);
						if (corner)
							g_assert_cmpuint (tag, ==, LRG_PROCGEN_CELL_WALL);
						if (tag == LRG_PROCGEN_BUILDING_CELL_DOORWAY)
							doors++;
						if (tag == LRG_PROCGEN_BUILDING_CELL_WINDOW)
							windows++;
					}
					else
					{
						g_assert_true (tag == LRG_PROCGEN_CELL_FLOOR || tag == LRG_PROCGEN_BUILDING_CELL_PARTITION ||
						               tag == LRG_PROCGEN_BUILDING_CELL_DOORWAY || tag == LRG_PROCGEN_BUILDING_CELL_PILLAR);
					}
				}
			}
			/* one outside door of two cells on the ground storey only */
			g_assert_cmpuint (doors, ==, storey == 0 ? 2 : 0);
			g_assert_cmpuint (windows, >, 0);
			g_assert_cmpuint (windows % 2, ==, 0);
			/* rooms: recorded, at least the smallest size, all reachable */
			g_assert_cmpuint (lrg_procgen_grid_get_room_count (grid), >=, 2);
			{
				guint r;

				for (r = 0; r < lrg_procgen_grid_get_room_count (grid); r++)
				{
					const LrgProcgenRoom *room = lrg_procgen_grid_get_room (grid, r);

					g_assert_cmpint (room->width, >=, 4);
					g_assert_cmpint (room->height, >=, 4);
				}
			}
			g_assert_true (lrg_procgen_grid_is_walkable (grid, 1, 1));
			g_assert_true (lrg_procgen_grid_is_connected (grid));
			pillars += lrg_procgen_grid_count_cells (grid, LRG_PROCGEN_BUILDING_CELL_PILLAR);
		}
	}
	/* other seeds give other plans; rooms wider than six cells got
	 * pillars */
	g_assert_cmpuint (different, >=, 34);
	g_assert_cmpuint (pillars, >, 0);

	/* the default options, and a storey that does not exist */
	{
		g_autoptr(GError)         error = NULL;
		g_autoptr(LrgProcgenGrid) grid = lrg_procgen_building_generate_grid (5, NULL, 1, &error);

		g_assert_no_error (error);
		g_assert_cmpuint (lrg_procgen_grid_get_width (grid), ==, 16);
		g_assert_null (lrg_procgen_building_generate_grid (5, NULL, 2, &error));
		g_assert_error (error, LRG_PROCGEN_ERROR, LRG_PROCGEN_ERROR_INVALID_CONFIG);
	}
}

/* A generated building: storeys stacked on slabs, parts mapped to their
 * storey's plan, nothing overlapping, standing for 300 steps; the same
 * seed twice gives the same hash and the same world checksum, another
 * seed another building. */
static void
test_building (void)
{
	LrgProcgenBuildingOptions o;
	guint64                   hashes[3];
	guint64                   sums[3];
	guint                     run;

	lrg_procgen_building_options_init (&o);
	o.origin[0] = 4.0f;
	o.origin[2] = -2.0f;
	for (run = 0; run < 3; run++)
	{
		g_autoptr(GError)              error = NULL;
		/* runs 0 and 1 share a seed */
		guint64                        seed = run < 2 ? 7 : 8;
		g_autoptr(LrgDestructibleMesh) b = lrg_procgen_building_generate ("building", seed, &o, &error);
		LrgProcgenStructurePart        part;
		guint                          n;
		guint                          p;
		guint                          storey;
		guint                          roofs[2] = { 0, 0 };
		Scene                          s;

		g_assert_no_error (error);
		g_assert_nonnull (b);
		g_assert_true (lrg_destructible_mesh_is_prepared (b));
		g_assert_cmpuint (lrg_procgen_structure_get_storey_count (b), ==, 2);
		g_assert_cmpfloat (lrg_procgen_structure_get_cell_size (b, NULL), ==, 0.5f);
		n = lrg_destructible_mesh_get_part_count (b);
		g_assert_cmpuint (n, >, 20);

		for (storey = 0; storey < 2; storey++)
		{
			g_autoptr(LrgProcgenGrid) plan = lrg_procgen_building_generate_grid (seed, &o, storey, NULL);
			LrgProcgenGrid           *kept = lrg_procgen_structure_get_grid (b, storey);
			gint                      owner[16 * 12];
			gint                      x;
			gint                      y;

			/* the storey was built from exactly the plan */
			g_assert_cmpuint (lrg_procgen_grid_hash (kept), ==, lrg_procgen_grid_hash (plan));
			cell_owners (b, LRG_PROCGEN_STRUCTURE_PART_WALL, storey, 16, 12, owner);
			for (y = 0; y < 12; y++)
			{
				for (x = 0; x < 16; x++)
				{
					guint8 tag = lrg_procgen_grid_get_cell (plan, x, y);

					g_assert_cmpint (owner[y * 16 + x] >= 0, ==,
					                 tag == LRG_PROCGEN_CELL_WALL || tag == LRG_PROCGEN_BUILDING_CELL_PARTITION ||
					                 tag == LRG_PROCGEN_BUILDING_CELL_PILLAR);
				}
			}
			/* a slab over the whole footprint */
			cell_owners (b, LRG_PROCGEN_STRUCTURE_PART_ROOF, storey, 16, 12, owner);
			for (x = 0; x < 16 * 12; x++)
				g_assert_cmpint (owner[x], >=, 0);
		}
		for (p = 0; p < n; p++)
		{
			gfloat base;

			g_assert_true (lrg_procgen_structure_get_part_cells (b, p, &part));
			g_assert_cmpuint (part.storey, <, 2);
			/* parts are numbered storey by storey */
			if (p > 0)
			{
				LrgProcgenStructurePart prev;

				g_assert_true (lrg_procgen_structure_get_part_cells (b, p - 1, &prev));
				g_assert_cmpuint (part.storey, >=, prev.storey);
			}
			/* each storey stands on the slab below: 3 m + 0.25 m */
			base = (gfloat) part.storey * 3.25f;
			g_assert_cmpfloat (part.min[1], >=, base);
			g_assert_cmpfloat (part.max[1], <=, base + 3.25f + 1e-4f);
			g_assert_cmpfloat (part.min[0], >=, 4.0f);
			g_assert_cmpfloat (part.max[0], <=, 4.0f + 8.0f);
			g_assert_cmpfloat (part.min[2], >=, -2.0f);
			g_assert_cmpfloat (part.max[2], <=, -2.0f + 6.0f);
			if (part.kind == LRG_PROCGEN_STRUCTURE_PART_ROOF)
			{
				roofs[part.storey]++;
				g_assert_cmpfloat_with_epsilon (part.min[1], base + 3.0f, 1e-4);
				g_assert_cmpstr (lrg_destruction_material_get_name (lrg_destructible_mesh_get_part_material (b, p)), ==,
				                 "concrete");
			}
			if (part.kind == LRG_PROCGEN_STRUCTURE_PART_SILL)
				g_assert_cmpuint (part.tag, ==, LRG_PROCGEN_BUILDING_CELL_WINDOW);
		}
		g_assert_cmpuint (roofs[0], >, 0);
		g_assert_cmpuint (roofs[1], >, 0);
		check_parts_disjoint (b);

		/* it stands */
		scene_init (&s);
		g_assert_true (lrg_destruction_world_add (s.world, LRG_DESTRUCTIBLE (b), &error));
		g_assert_no_error (error);
		scene_step (&s, 300);
		g_assert_cmpuint (lrg_destructible_mesh_count_chunks (b, LRG_DESTRUCTION_CHUNK_ATTACHED), ==,
		                  lrg_destructible_mesh_get_chunk_count (b));
		g_assert_cmpint (lrg_destructible_get_state (LRG_DESTRUCTIBLE (b)), ==, LRG_DESTRUCTIBLE_STATE_INTACT);
		hashes[run] = lrg_procgen_structure_hash (b);
		sums[run] = lrg_destruction_world_checksum (s.world);
		scene_clear (&s);
	}
	g_assert_cmpuint (hashes[0], ==, hashes[1]);
	g_assert_cmpuint (sums[0], ==, sums[1]);
	g_assert_cmpuint (hashes[0], !=, hashes[2]);

	/* no roof: the top storey has no slab; one storey; no ground anchor
	 * left for the caller */
	{
		g_autoptr(LrgDestructibleMesh) open = NULL;
		LrgProcgenStructurePart        part;
		guint                          p;

		o.roof = FALSE;
		o.storeys = 1;
		o.door_lintel = 1.0f;
		o.prepare = FALSE;
		open = lrg_procgen_building_generate ("open", 3, &o, NULL);
		g_assert_nonnull (open);
		g_assert_false (lrg_destructible_mesh_is_prepared (open));
		g_assert_cmpuint (lrg_procgen_structure_get_storey_count (open), ==, 1);
		for (p = 0; p < lrg_destructible_mesh_get_part_count (open); p++)
		{
			g_assert_true (lrg_procgen_structure_get_part_cells (open, p, &part));
			g_assert_cmpint (part.kind, !=, LRG_PROCGEN_STRUCTURE_PART_ROOF);
			/* full-height doorways have no lintel */
			if (part.kind == LRG_PROCGEN_STRUCTURE_PART_LINTEL)
				g_assert_cmpuint (part.tag, ==, LRG_PROCGEN_BUILDING_CELL_WINDOW);
		}
	}
}

/* Blasts along the foot of a building's wall destroy chunks and bring
 * down what stood on them; two runs agree bit for bit. */
static void
test_blast (void)
{
	LrgProcgenBuildingOptions o;
	guint64                   sums[2];
	guint                     run;

	lrg_procgen_building_options_init (&o);
	/* game-like strength: real masonry stands after losing a corner */
	o.strength_scale = 0.3;
	for (run = 0; run < 2; run++)
	{
		g_autoptr(LrgDestructibleMesh) b = lrg_procgen_building_generate ("building", 21, &o, NULL);
		guint                          total = lrg_destructible_mesh_get_chunk_count (b);
		guint                          max_falling = 0;
		guint                          shot;
		guint                          i;
		Scene                          s;

		scene_init (&s);
		g_assert_true (lrg_destruction_world_add (s.world, LRG_DESTRUCTIBLE (b), NULL));
		scene_step (&s, 30);
		for (shot = 0; shot < 2; shot++)
		{
			/* 1 m up the north wall, 2 m apart: a rocket's worth each */
			const gdouble             at[3] = { 0.25 + 2.0 * shot, 1.0, 0.25 };
			g_autoptr(LrgDamageEvent) ev = lrg_damage_event_new_explosion (at, 3.0, 4.2e6);

			g_assert_true (lrg_destruction_world_queue_damage (s.world, ev, NULL));
			for (i = 0; i < 150; i++)
			{
				scene_step (&s, 1);
				max_falling = MAX (max_falling, lrg_destructible_mesh_count_chunks (b, LRG_DESTRUCTION_CHUNK_FALLING));
			}
		}
		/* chunks were destroyed, others fell, and part of it stands */
		g_assert_cmpuint (lrg_destructible_mesh_count_chunks (b, LRG_DESTRUCTION_CHUNK_GONE), >, 0);
		g_assert_cmpuint (max_falling, >, 0);
		g_assert_cmpuint (lrg_destructible_mesh_count_chunks (b, LRG_DESTRUCTION_CHUNK_ATTACHED), <, total);
		g_assert_cmpuint (lrg_destructible_mesh_count_chunks (b, LRG_DESTRUCTION_CHUNK_ATTACHED), >, 0);
		g_assert_cmpint (lrg_destructible_get_state (LRG_DESTRUCTIBLE (b)), ==, LRG_DESTRUCTIBLE_STATE_BROKEN);
		/* the hash is of what was generated: damage does not change it */
		g_assert_cmpuint (lrg_procgen_structure_hash (b), !=, 0);
		sums[run] = lrg_destruction_world_checksum (s.world);
		scene_clear (&s);
	}
	g_assert_cmpuint (sums[0], ==, sums[1]);
}

/* The write-back: a breach in a wall becomes floor in the grid (and in
 * the navigation grid made from it), what stands stays wall. */
static void
test_write_back (void)
{
	static const gchar *plan =
		".........\n"
		".........\n"
		"#########\n"
		".........\n"
		".........\n";
	g_autoptr(LrgProcgenGrid)      grid = lrg_procgen_grid_new_from_string (plan, NULL);
	g_autoptr(LrgProcgenGrid)      mine = lrg_procgen_grid_copy (grid);
	g_autoptr(LrgDestructibleMesh) wall = NULL;
	g_autoptr(LrgNavGrid)          nav = NULL;
	LrgProcgenStructureOptions     o;
	LrgProcgenGrid                *kept;
	guint                          changed;
	guint                          x;
	guint                          opened = 0;
	Scene                          s;
	/* a breaching charge against the middle of the wall (cell 4, 2) */
	const gdouble                  at[3] = { 4.5, 1.0, 2.5 };
	g_autoptr(LrgDamageEvent)      ev = lrg_damage_event_new_explosion (at, 1.2, 4.0e7);

	lrg_procgen_structure_options_init (&o);
	o.max_run = 9;
	o.chunk_size = 0.6f;
	wall = lrg_procgen_structure_build (grid, "wall", &o, NULL);
	g_assert_nonnull (wall);
	g_assert_cmpuint (lrg_destructible_mesh_get_part_count (wall), ==, 1);
	kept = lrg_procgen_structure_get_grid (wall, 0);

	scene_init (&s);
	g_assert_true (lrg_destruction_world_add (s.world, LRG_DESTRUCTIBLE (wall), NULL));
	scene_step (&s, 10);
	/* intact: nothing to write, and the wall splits the grid in two */
	g_assert_cmpuint (lrg_procgen_structure_write_back (wall, 0, kept, LRG_PROCGEN_CELL_FLOOR), ==, 0);
	g_assert_false (lrg_procgen_grid_is_connected (kept));

	g_assert_true (lrg_destruction_world_queue_damage (s.world, ev, NULL));
	scene_step (&s, 120);
	g_assert_cmpuint (lrg_destructible_mesh_count_chunks (wall, LRG_DESTRUCTION_CHUNK_GONE), >, 0);

	/* the breach is written: the cell that was hit, not the wall's ends */
	changed = lrg_procgen_structure_write_back (wall, 0, kept, LRG_PROCGEN_CELL_FLOOR);
	g_assert_cmpuint (changed, >, 0);
	g_assert_cmpuint (changed, <, 9);
	g_assert_cmpuint (lrg_procgen_grid_get_cell (kept, 4, 2), ==, LRG_PROCGEN_CELL_FLOOR);
	g_assert_cmpuint (lrg_procgen_grid_get_cell (kept, 0, 2), ==, LRG_PROCGEN_CELL_WALL);
	g_assert_cmpuint (lrg_procgen_grid_get_cell (kept, 8, 2), ==, LRG_PROCGEN_CELL_WALL);
	for (x = 0; x < 9; x++)
		opened += lrg_procgen_grid_get_cell (kept, (gint) x, 2) == LRG_PROCGEN_CELL_FLOOR ? 1 : 0;
	g_assert_cmpuint (opened, ==, changed);
	/* the two halves are joined now, also for navigation */
	g_assert_true (lrg_procgen_grid_is_connected (kept));
	nav = lrg_procgen_grid_to_nav_grid (kept);
	g_assert_nonnull (nav);
	g_assert_cmpint (lrg_procgen_grid_path_distance (kept, 4, 0, 4, 4), ==, 4);
	/* written once: a second call has nothing left to do */
	g_assert_cmpuint (lrg_procgen_structure_write_back (wall, 0, kept, LRG_PROCGEN_CELL_FLOOR), ==, 0);

	/* a grid of the game's own takes the same cells, with its own tag;
	 * another storey has no parts */
	g_assert_cmpuint (lrg_procgen_structure_write_back (wall, 0, mine, LRG_PROCGEN_CELL_CORRIDOR), ==, changed);
	g_assert_cmpuint (lrg_procgen_grid_get_cell (mine, 4, 2), ==, LRG_PROCGEN_CELL_CORRIDOR);
	g_assert_cmpuint (lrg_procgen_structure_write_back (wall, 1, mine, LRG_PROCGEN_CELL_FLOOR), ==, 0);
	scene_clear (&s);
}

/* The 2D variant: a destructible tilemap of the grid. */
static void
test_tilemap (void)
{
	static const gchar *plan =
		"....\n"
		".##.\n"
		"####\n";
	g_autoptr(LrgProcgenGrid)         grid = lrg_procgen_grid_new_from_string (plan, NULL);
	g_autoptr(LrgProcgenTileRules)    rules = lrg_procgen_tile_rules_new ();
	g_autoptr(LrgTileset)             tileset = lrg_tileset_new_empty (16, 16, 4, 4);
	g_autoptr(LrgDestructionMaterial) brick = lrg_destruction_material_new_preset ("brick", NULL);
	g_autoptr(LrgDestructibleTilemap) tiles = NULL;
	g_autoptr(GError)                 error = NULL;
	LrgTilemap                       *map;
	gdouble                           upm = 0.0;

	lrg_procgen_tile_rules_set_rule (rules, LRG_PROCGEN_CELL_FLOOR, 0, LRG_PROCGEN_AUTOTILE_NONE);
	lrg_procgen_tile_rules_set_rule (rules, LRG_PROCGEN_CELL_WALL, 1, LRG_PROCGEN_AUTOTILE_NONE);
	tiles = lrg_procgen_structure_build_tilemap (grid, "tiles", rules, tileset, brick, 16.0, &error);
	g_assert_no_error (error);
	g_assert_nonnull (tiles);
	map = lrg_destructible_tilemap_get_tilemap (tiles);
	g_assert_cmpuint (lrg_tilemap_get_width (map), ==, 4);
	g_assert_cmpuint (lrg_tilemap_get_height (map), ==, 3);
	g_object_get (tiles, "units-per-meter", &upm, NULL);
	g_assert_cmpfloat (upm, ==, 16.0);
	/* walls are tiles with health, floors are empty */
	g_assert_cmpfloat (lrg_destructible_tilemap_get_health (tiles, 1, 1), >, 0.0);
	g_assert_cmpfloat (lrg_destructible_tilemap_get_health (tiles, 0, 0), ==, 0.0);
	g_assert_cmpstr (lrg_destructible_get_destructible_id (LRG_DESTRUCTIBLE (tiles)), ==, "tiles");

	/* the default material, and bad arguments */
	{
		g_autoptr(LrgDestructibleTilemap) plain = lrg_procgen_structure_build_tilemap (grid, "plain", rules, tileset,
		                                                                               NULL, 1.0, &error);

		g_assert_no_error (error);
		g_assert_nonnull (plain);
	}
	g_assert_null (lrg_procgen_structure_build_tilemap (grid, "", rules, tileset, brick, 16.0, &error));
	g_assert_error (error, LRG_PROCGEN_ERROR, LRG_PROCGEN_ERROR_INVALID_CONFIG);
	g_clear_error (&error);
	g_assert_null (lrg_procgen_structure_build_tilemap (grid, "bad", rules, tileset, brick, 0.0, &error));
	g_assert_error (error, LRG_PROCGEN_ERROR, LRG_PROCGEN_ERROR_INVALID_CONFIG);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);

	g_test_add_func ("/procgen-structure/options/structure", test_structure_options);
	g_test_add_func ("/procgen-structure/options/building", test_building_options);
	g_test_add_func ("/procgen-structure/merge", test_merge);
	g_test_add_func ("/procgen-structure/openings-floors-roofs", test_openings_floors_roofs);
	g_test_add_func ("/procgen-structure/small-and-empty", test_small_and_empty);
	g_test_add_func ("/procgen-structure/building/plans", test_building_plans);
	g_test_add_func ("/procgen-structure/building/generate", test_building);
	g_test_add_func ("/procgen-structure/building/blast", test_blast);
	g_test_add_func ("/procgen-structure/write-back", test_write_back);
	g_test_add_func ("/procgen-structure/tilemap", test_tilemap);

	return g_test_run ();
}
