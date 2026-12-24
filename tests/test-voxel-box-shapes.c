/* test-voxel-box-shapes.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Box-shaped blocks (0.31, LRG_VOXEL_SHAPE_BOXES):
 *
 * - the registry API: LrgVoxelBox as a boxed type, set / get boxes
 *   (copied, capped at 16, 0 reverting to a cube), collision boxes
 *   (defaulting to the render boxes), set_shape, copy and checksum;
 * - YAML: a good document (boxes in sixteenths, per-box tiles,
 *   collision boxes), a to_data round trip, and every error with its
 *   key path;
 * - facing: a box in the north half moves to the east half at facing 1
 *   (boxes_of, box_overlaps, the mesh);
 * - meshing: a post is 6 faces with UVs cropped to the box (atlas and
 *   texture array), its bottom is culled against a cube below while the
 *   cube's top stays, a per-box tile overrides the block's tiles;
 * - collision: move_aabb stops on a post, passes beside it in its cell
 *   and under a tabletop, lands on top of it; box_is_clear; collision
 *   triangles;
 * - ray casts: through the gap beside a post, onto its face, and the
 *   collision boxes under the collidable filter;
 * - light: a roof of box blocks lets sky light through, a box block
 *   still emits.
 */

#include <math.h>
#include <string.h>
#include <libregnum.h>

/* box16:
 * Fills @b from sixteenths, without a tile of its own. */
static void
box16 (LrgVoxelBox *b,
       gfloat       x0,
       gfloat       y0,
       gfloat       z0,
       gfloat       x1,
       gfloat       y1,
       gfloat       z1)
{
	b->min[0] = x0 / 16.0f;
	b->min[1] = y0 / 16.0f;
	b->min[2] = z0 / 16.0f;
	b->max[0] = x1 / 16.0f;
	b->max[1] = y1 / 16.0f;
	b->max[2] = z1 / 16.0f;
	b->tile = LRG_VOXEL_BOX_NO_TILE;
}

/* assert_box16:
 * @b is the box of the given sixteenths. */
static void
assert_box16 (const LrgVoxelBox *b,
              gfloat             x0,
              gfloat             y0,
              gfloat             z0,
              gfloat             x1,
              gfloat             y1,
              gfloat             z1)
{
	g_assert_cmpfloat_with_epsilon (b->min[0], x0 / 16.0f, 1e-6);
	g_assert_cmpfloat_with_epsilon (b->min[1], y0 / 16.0f, 1e-6);
	g_assert_cmpfloat_with_epsilon (b->min[2], z0 / 16.0f, 1e-6);
	g_assert_cmpfloat_with_epsilon (b->max[0], x1 / 16.0f, 1e-6);
	g_assert_cmpfloat_with_epsilon (b->max[1], y1 / 16.0f, 1e-6);
	g_assert_cmpfloat_with_epsilon (b->max[2], z1 / 16.0f, 1e-6);
}

/* ==========================================================================
 * Registry API
 * ========================================================================== */

static void
test_api (void)
{
	g_autoptr(LrgVoxelBlockRegistry) reg = lrg_voxel_block_registry_new ();
	g_autoptr(LrgVoxelBlockRegistry) copy = NULL;
	g_autoptr(LrgVoxelBox) dup = NULL;
	LrgVoxelBox  boxes[LRG_VOXEL_BOX_MAX + 1];
	const LrgVoxelBox *got;
	guint16      post;
	guint        n;
	guint64      rev;
	guint64      sum;
	guint        i;

	post = lrg_voxel_block_registry_add (reg, "post", NULL);
	g_assert_cmpint (lrg_voxel_block_registry_get_shape (reg, post), ==, LRG_VOXEL_SHAPE_CUBE);
	g_assert_null (lrg_voxel_block_registry_get_boxes (reg, post, &n));
	g_assert_cmpuint (n, ==, 0);
	g_assert_null (lrg_voxel_block_registry_get_collision_boxes (reg, post, &n));
	sum = lrg_voxel_block_registry_checksum (reg);

	/* the boxed type copies a plain value */
	box16 (&boxes[0], 6, 0, 6, 10, 16, 10);
	boxes[0].tile = 3;
	g_assert_true (g_type_is_a (LRG_TYPE_VOXEL_BOX, G_TYPE_BOXED));
	dup = lrg_voxel_box_copy (&boxes[0]);
	g_assert_cmpint (memcmp (dup, &boxes[0], sizeof (LrgVoxelBox)), ==, 0);
	{
		LrgVoxelBox *other = lrg_voxel_box_copy (dup);

		g_assert_cmpint (other->tile, ==, 3);
		lrg_voxel_box_free (other);
	}
	boxes[0].tile = LRG_VOXEL_BOX_NO_TILE;

	/* set copies, makes the block a box block and bumps the revision */
	rev = lrg_voxel_block_registry_get_revision (reg);
	lrg_voxel_block_registry_set_boxes (reg, post, boxes, 1);
	g_assert_cmpuint (lrg_voxel_block_registry_get_revision (reg), >, rev);
	g_assert_cmpint (lrg_voxel_block_registry_get_shape (reg, post), ==, LRG_VOXEL_SHAPE_BOXES);
	box16 (&boxes[0], 0, 0, 0, 1, 1, 1);
	got = lrg_voxel_block_registry_get_boxes (reg, post, &n);
	g_assert_cmpuint (n, ==, 1);
	assert_box16 (&got[0], 6, 0, 6, 10, 16, 10);
	g_assert_cmpint (got[0].tile, ==, LRG_VOXEL_BOX_NO_TILE);
	g_assert_cmpuint (lrg_voxel_block_registry_checksum (reg), !=, sum);

	/* the same boxes again change nothing */
	rev = lrg_voxel_block_registry_get_revision (reg);
	lrg_voxel_block_registry_set_boxes (reg, post, got, 1);
	g_assert_cmpuint (lrg_voxel_block_registry_get_revision (reg), ==, rev);

	/* collision boxes default to the render boxes, then are their own */
	got = lrg_voxel_block_registry_get_collision_boxes (reg, post, &n);
	g_assert_cmpuint (n, ==, 1);
	assert_box16 (&got[0], 6, 0, 6, 10, 16, 10);
	box16 (&boxes[0], 4, 0, 4, 12, 24 - 8, 12);
	lrg_voxel_block_registry_set_collision_boxes (reg, post, boxes, 1);
	got = lrg_voxel_block_registry_get_collision_boxes (reg, post, &n);
	g_assert_cmpuint (n, ==, 1);
	assert_box16 (&got[0], 4, 0, 4, 12, 16, 12);
	got = lrg_voxel_block_registry_get_boxes (reg, post, &n);
	assert_box16 (&got[0], 6, 0, 6, 10, 16, 10);

	/* a copy owns its boxes */
	copy = lrg_voxel_block_registry_copy (reg);
	g_assert_cmpuint (lrg_voxel_block_registry_checksum (copy), ==, lrg_voxel_block_registry_checksum (reg));
	got = lrg_voxel_block_registry_get_boxes (copy, post, &n);
	g_assert_cmpuint (n, ==, 1);
	g_assert_true (got != lrg_voxel_block_registry_get_boxes (reg, post, &n));

	/* 0 collision boxes: the render boxes again */
	lrg_voxel_block_registry_set_collision_boxes (reg, post, NULL, 0);
	got = lrg_voxel_block_registry_get_collision_boxes (reg, post, &n);
	assert_box16 (&got[0], 6, 0, 6, 10, 16, 10);

	/* the cap: 16 boxes are fine, 17 are refused and change nothing */
	for (i = 0; i <= LRG_VOXEL_BOX_MAX; i++)
		box16 (&boxes[i], (gfloat) (i % 16), 0, 0, (gfloat) (i % 16) + 1, 1, 1);
	lrg_voxel_block_registry_set_boxes (reg, post, boxes, LRG_VOXEL_BOX_MAX);
	lrg_voxel_block_registry_get_boxes (reg, post, &n);
	g_assert_cmpuint (n, ==, LRG_VOXEL_BOX_MAX);
	g_test_expect_message (NULL, G_LOG_LEVEL_CRITICAL, "*assertion*failed*");
	lrg_voxel_block_registry_set_boxes (reg, post, boxes, LRG_VOXEL_BOX_MAX + 1);
	g_test_assert_expected_messages ();
	lrg_voxel_block_registry_get_boxes (reg, post, &n);
	g_assert_cmpuint (n, ==, LRG_VOXEL_BOX_MAX);

	/* an invalid box (min not below max) is refused */
	box16 (&boxes[0], 8, 0, 0, 8, 1, 1);
	g_test_expect_message (NULL, G_LOG_LEVEL_CRITICAL, "*assertion*failed*");
	lrg_voxel_block_registry_set_boxes (reg, post, boxes, 1);
	g_test_assert_expected_messages ();

	/* 0 boxes revert to a cube and drop the collision boxes */
	lrg_voxel_block_registry_set_boxes (reg, post, NULL, 0);
	g_assert_cmpint (lrg_voxel_block_registry_get_shape (reg, post), ==, LRG_VOXEL_SHAPE_CUBE);
	g_assert_null (lrg_voxel_block_registry_get_boxes (reg, post, &n));
	g_assert_null (lrg_voxel_block_registry_get_collision_boxes (reg, post, &n));
	g_assert_cmpuint (lrg_voxel_block_registry_checksum (reg), ==, sum);

	/* set_shape: boxes without boxes is one full box; cross drops them */
	lrg_voxel_block_registry_set_shape (reg, post, LRG_VOXEL_SHAPE_BOXES);
	got = lrg_voxel_block_registry_get_boxes (reg, post, &n);
	g_assert_cmpuint (n, ==, 1);
	assert_box16 (&got[0], 0, 0, 0, 16, 16, 16);
	lrg_voxel_block_registry_set_shape (reg, post, LRG_VOXEL_SHAPE_CROSS);
	g_assert_null (lrg_voxel_block_registry_get_boxes (reg, post, &n));
}

/* ==========================================================================
 * YAML
 * ========================================================================== */

static const gchar *good_yaml =
	"atlas: { path: blocks.png, tiles-x: 4, tiles-y: 2 }\n"
	"blocks:\n"
	"  - name: lamp\n"
	"    shape: boxes\n"
	"    tiles: { all: 5 }\n"
	"    emission: 12\n"
	"    boxes:\n"
	"      - [4, 0, 4, 12, 8, 12]\n"
	"      - [3, 8, 3, 13, 16, 13, 7]\n"
	"    collision-boxes:\n"
	"      - [3, 0, 3, 13, 16, 13]\n"
	"  - name: post\n"
	"    boxes: [[6, 0, 6, 10, 16, 10]]\n";

static void
test_yaml (void)
{
	g_autoptr(LrgVoxelBlockRegistry) reg = lrg_voxel_block_registry_new ();
	g_autoptr(LrgVoxelBlockRegistry) back = lrg_voxel_block_registry_new ();
	g_autoptr(GError) error = NULL;
	g_autofree gchar *text = NULL;
	const LrgVoxelBox *b;
	guint16 lamp;
	guint16 post;
	guint   n;

	g_assert_true (lrg_voxel_block_registry_load_from_data (reg, good_yaml, -1, NULL, &error));
	g_assert_no_error (error);
	lamp = lrg_voxel_block_registry_lookup (reg, "lamp");
	post = lrg_voxel_block_registry_lookup (reg, "post");
	g_assert_cmpint (lrg_voxel_block_registry_get_shape (reg, lamp), ==, LRG_VOXEL_SHAPE_BOXES);
	/* shape: boxes may be left out when boxes: is given */
	g_assert_cmpint (lrg_voxel_block_registry_get_shape (reg, post), ==, LRG_VOXEL_SHAPE_BOXES);

	b = lrg_voxel_block_registry_get_boxes (reg, lamp, &n);
	g_assert_cmpuint (n, ==, 2);
	assert_box16 (&b[0], 4, 0, 4, 12, 8, 12);
	g_assert_cmpint (b[0].tile, ==, LRG_VOXEL_BOX_NO_TILE);
	assert_box16 (&b[1], 3, 8, 3, 13, 16, 13);
	g_assert_cmpint (b[1].tile, ==, 7);
	b = lrg_voxel_block_registry_get_collision_boxes (reg, lamp, &n);
	g_assert_cmpuint (n, ==, 1);
	assert_box16 (&b[0], 3, 0, 3, 13, 16, 13);
	b = lrg_voxel_block_registry_get_collision_boxes (reg, post, &n);
	g_assert_cmpuint (n, ==, 1);
	assert_box16 (&b[0], 6, 0, 6, 10, 16, 10);

	/* to_data reads back to the same registry */
	text = lrg_voxel_block_registry_to_data (reg);
	g_assert_nonnull (strstr (text, "shape: boxes"));
	g_assert_true (lrg_voxel_block_registry_load_from_data (back, text, -1, NULL, &error));
	g_assert_no_error (error);
	g_assert_cmpuint (lrg_voxel_block_registry_checksum (back), ==, lrg_voxel_block_registry_checksum (reg));
	b = lrg_voxel_block_registry_get_boxes (back, lamp, &n);
	g_assert_cmpuint (n, ==, 2);
	g_assert_cmpint (b[1].tile, ==, 7);
}

static void
test_yaml_errors (void)
{
	static const struct
	{
		const gchar *doc;
		const gchar *path;
	} cases[] = {
		{ "blocks:\n  - name: a\n    shape: boxes\n    boxes: [[0, 0, 0, 17, 16, 16]]\n",
		  "blocks[].boxes[0][3]" },
		{ "blocks:\n  - name: a\n    boxes: [[0, -1, 0, 16, 16, 16]]\n",
		  "blocks[].boxes[0][1]" },
		{ "blocks:\n  - name: a\n    boxes: [[0, 0, 0, 16, 16, 16], [8, 0, 0, 8, 16, 16]]\n",
		  "blocks[].boxes[1]: x0 must be less than x1" },
		{ "blocks:\n  - name: a\n    boxes: [[0, 0, 9, 16, 16, 4]]\n",
		  "blocks[].boxes[0]: z0 must be less than z1" },
		{ "blocks:\n  - name: a\n    boxes: [[0, 0, 0, 16, 16]]\n",
		  "blocks[].boxes[0]: expected" },
		{ "blocks:\n  - name: a\n    boxes: [[0, 0, 0, 16, 16, 16, 70000]]\n",
		  "blocks[].boxes[0][6]" },
		{ "blocks:\n  - name: a\n    boxes: [[0, 0, 0, 16, 16, 16, 1, 2]]\n",
		  "blocks[].boxes[0]: expected" },
		{ "blocks:\n  - name: a\n    boxes: []\n",
		  "blocks[].boxes: expected 1 to 16 boxes" },
		{ "blocks:\n  - name: a\n    boxes: 3\n",
		  "blocks[].boxes" },
		{ "blocks:\n  - name: a\n    shape: boxes\n",
		  "blocks[].shape: boxes needs a boxes: list" },
		{ "blocks:\n  - name: a\n    shape: cube\n    boxes: [[0, 0, 0, 16, 16, 16]]\n",
		  "blocks[].boxes: only a block of shape boxes" },
		{ "blocks:\n  - name: a\n    collision-boxes: [[0, 0, 0, 16, 16, 16]]\n",
		  "blocks[].collision-boxes: only a block with boxes" },
		{ "blocks:\n  - name: a\n    boxes: [[0, 0, 0, 16, 16, 16]]\n"
		  "    collision-boxes: [[0, 0, 0, 16, 16, 16, 3]]\n",
		  "blocks[].collision-boxes[0]: expected" },
		{ "blocks:\n  - name: a\n    boxes: [[0, 0, 0, 16, 16, 16]]\n"
		  "    collision-boxes: [[0, 20, 0, 16, 16, 16]]\n",
		  "blocks[].collision-boxes[0][1]" },
	};
	GString *many;
	guint    i;

	for (i = 0; i < G_N_ELEMENTS (cases); i++)
	{
		g_autoptr(LrgVoxelBlockRegistry) reg = lrg_voxel_block_registry_new ();
		g_autoptr(GError) error = NULL;

		g_assert_false (lrg_voxel_block_registry_load_from_data (reg, cases[i].doc, -1, NULL, &error));
		g_assert_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_PARSE);
		if (strstr (error->message, cases[i].path) == NULL)
			g_error ("case %u: '%s' does not name '%s'", i, error->message, cases[i].path);
		/* a failed load adds nothing */
		g_assert_cmpuint (lrg_voxel_block_registry_get_count (reg), ==, 1);
	}

	/* more than 16 boxes */
	many = g_string_new ("blocks:\n  - name: a\n    boxes:\n");
	for (i = 0; i < 17; i++)
		g_string_append (many, "      - [0, 0, 0, 16, 16, 16]\n");
	{
		g_autoptr(LrgVoxelBlockRegistry) reg = lrg_voxel_block_registry_new ();
		g_autoptr(GError) error = NULL;

		g_assert_false (lrg_voxel_block_registry_load_from_data (reg, many->str, -1, NULL, &error));
		g_assert_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_PARSE);
		g_assert_nonnull (strstr (error->message, "blocks[].boxes: expected 1 to 16 boxes, got 17"));
	}
	g_string_free (many, TRUE);
}

/* ==========================================================================
 * Facing
 * ========================================================================== */

static void
test_facing (void)
{
	g_autoptr(LrgVoxelBlockRegistry) reg = lrg_voxel_block_registry_new ();
	LrgVoxelBox  box;
	LrgVoxelBox  out[LRG_VOXEL_BOX_MAX];
	guint16      half;
	guint16      stone;
	guint16      state;
	gfloat       west_lo[3] = { 0.1f, 0.1f, 0.1f };
	gfloat       west_hi[3] = { 0.4f, 0.9f, 0.9f };
	gfloat       east_lo[3] = { 0.6f, 0.1f, 0.6f };
	gfloat       east_hi[3] = { 0.9f, 0.9f, 0.9f };
	gfloat       touch_lo[3] = { 1.0f, 0.0f, 0.0f };
	gfloat       touch_hi[3] = { 2.0f, 1.0f, 1.0f };

	half = lrg_voxel_block_registry_add (reg, "half", NULL);
	stone = lrg_voxel_block_registry_add (reg, "stone", NULL);
	lrg_voxel_block_registry_set_facing (reg, half, TRUE, 2);
	/* the north half: z 0 .. 8 */
	box16 (&box, 0, 0, 0, 16, 16, 8);
	lrg_voxel_block_registry_set_boxes (reg, half, &box, 1);

	/* facing 0: as authored */
	g_assert_cmpuint (lrg_voxel_block_registry_boxes_of (reg, half, 0, FALSE, out), ==, 1);
	assert_box16 (&out[0], 0, 0, 0, 16, 16, 8);
	/* east: the east half (x 8 .. 16), render and collision alike */
	state = lrg_voxel_block_registry_state_with_facing (reg, half, 0, LRG_VOXEL_FACING_EAST);
	g_assert_cmpuint (lrg_voxel_block_registry_boxes_of (reg, half, state, FALSE, out), ==, 1);
	assert_box16 (&out[0], 8, 0, 0, 16, 16, 16);
	g_assert_cmpuint (lrg_voxel_block_registry_boxes_of (reg, half, state, TRUE, out), ==, 1);
	assert_box16 (&out[0], 8, 0, 0, 16, 16, 16);
	/* south and west */
	state = lrg_voxel_block_registry_state_with_facing (reg, half, 0, LRG_VOXEL_FACING_SOUTH);
	lrg_voxel_block_registry_boxes_of (reg, half, state, FALSE, out);
	assert_box16 (&out[0], 0, 0, 8, 16, 16, 16);
	state = lrg_voxel_block_registry_state_with_facing (reg, half, 0, LRG_VOXEL_FACING_WEST);
	lrg_voxel_block_registry_boxes_of (reg, half, state, FALSE, out);
	assert_box16 (&out[0], 0, 0, 0, 8, 16, 16);

	/* the overlap helper follows the facing */
	state = lrg_voxel_block_registry_state_with_facing (reg, half, 0, LRG_VOXEL_FACING_EAST);
	g_assert_false (lrg_voxel_block_registry_box_overlaps (reg, half, state, west_lo, west_hi));
	g_assert_true (lrg_voxel_block_registry_box_overlaps (reg, half, state, east_lo, east_hi));
	g_assert_true (lrg_voxel_block_registry_box_overlaps (reg, half, 0, west_lo, west_hi));
	/* touching is no overlap */
	g_assert_false (lrg_voxel_block_registry_box_overlaps (reg, half, state, touch_lo, touch_hi));
	/* cubes: collidable is the whole cell; air and non-collidable nothing */
	g_assert_true (lrg_voxel_block_registry_box_overlaps (reg, stone, 0, west_lo, west_hi));
	g_assert_false (lrg_voxel_block_registry_box_overlaps (reg, LRG_VOXEL_AIR, 0, west_lo, west_hi));
	g_assert_cmpuint (lrg_voxel_block_registry_boxes_of (reg, stone, 0, FALSE, out), ==, 0);
	lrg_voxel_block_registry_set_collidable (reg, half, FALSE);
	g_assert_false (lrg_voxel_block_registry_box_overlaps (reg, half, state, east_lo, east_hi));
}

/* ==========================================================================
 * Meshing
 * ========================================================================== */

typedef struct
{
	LrgVoxelBlockRegistry *reg;
	guint16                stone;
	guint16                post;
	guint16                lamp;
} Blocks;

static void
blocks_init (Blocks *b)
{
	LrgVoxelBox boxes[2];

	b->reg = lrg_voxel_block_registry_new ();
	b->stone = lrg_voxel_block_registry_add (b->reg, "stone", NULL);
	b->post = lrg_voxel_block_registry_add (b->reg, "post", NULL);
	box16 (&boxes[0], 6, 0, 6, 10, 16, 10);
	lrg_voxel_block_registry_set_boxes (b->reg, b->post, boxes, 1);
	b->lamp = lrg_voxel_block_registry_add (b->reg, "lamp", NULL);
	box16 (&boxes[0], 4, 0, 4, 12, 8, 12);
	box16 (&boxes[1], 3, 8, 3, 13, 16, 13);
	boxes[1].tile = 7;
	lrg_voxel_block_registry_set_boxes (b->reg, b->lamp, boxes, 2);
}

static void
blocks_clear (Blocks *b)
{
	g_clear_object (&b->reg);
}

/* quad_extent:
 * The min and max of quad @q's positions on @axis. */
static void
quad_extent (LrgVoxelMeshData *m,
             guint             q,
             guint             axis,
             gfloat           *lo,
             gfloat           *hi)
{
	const gfloat *p = lrg_voxel_mesh_data_get_positions (m, NULL);
	guint k;

	*lo = G_MAXFLOAT;
	*hi = -G_MAXFLOAT;
	for (k = 0; k < 4; k++)
	{
		*lo = MIN (*lo, p[(q * 4 + k) * 3 + axis]);
		*hi = MAX (*hi, p[(q * 4 + k) * 3 + axis]);
	}
}

/* sides_read_right:
 * Every side face of @m has its texture's U growing towards the right of
 * someone looking at it (right = normal x up reversed: (nz, 0, -nx)). */
static guint
sides_read_right (LrgVoxelMeshData *m)
{
	const gfloat *pos = lrg_voxel_mesh_data_get_positions (m, NULL);
	const gfloat *nrm = lrg_voxel_mesh_data_get_normals (m, NULL);
	const gfloat *uv = lrg_voxel_mesh_data_get_texcoords (m, NULL);
	guint n = lrg_voxel_mesh_data_get_vertex_count (m);
	guint sides = 0;
	guint q;

	for (q = 0; q < n; q += 4)
	{
		gfloat right[2] = { nrm[q * 3 + 2], -nrm[q * 3] };
		guint  a;
		guint  b;

		if (fabsf (nrm[q * 3 + 1]) > 0.5f)
			continue;
		sides++;
		for (a = q; a < q + 4; a++)
			for (b = q; b < q + 4; b++)
			{
				gfloat along = (pos[b * 3] - pos[a * 3]) * right[0] +
				               (pos[b * 3 + 2] - pos[a * 3 + 2]) * right[1];

				if (along > 0.01f)
					g_assert_cmpfloat (uv[b * 2], >, uv[a * 2]);
			}
	}
	return sides;
}

/* test_mesh_not_mirrored:
 * A picture on a block's side is never mirrored: cubes and boxes, at every
 * facing, with an atlas and with a texture array. */
static void
test_mesh_not_mirrored (void)
{
	g_autoptr(LrgVoxelWorld)    world = lrg_voxel_world_new ();
	g_autoptr(LrgVoxelMesher)   mesher = NULL;
	g_autoptr(LrgVoxelMeshData) m = lrg_voxel_mesh_data_new ();
	LrgVoxelBlockRegistry *reg = lrg_voxel_world_get_registry (world);
	LrgVoxelBox box;
	guint16     ids[2];
	guint       i;
	guint       facing;
	guint       array;

	lrg_voxel_block_registry_set_atlas (reg, "blocks.png", 4, 2);
	ids[0] = lrg_voxel_block_registry_add (reg, "cube", NULL);
	ids[1] = lrg_voxel_block_registry_add (reg, "machine", NULL);
	box16 (&box, 1, 0, 2, 15, 16, 14);
	lrg_voxel_block_registry_set_boxes (reg, ids[1], &box, 1);
	for (i = 0; i < 2; i++)
	{
		lrg_voxel_block_registry_set_tile (reg, ids[i], LRG_VOXEL_FACE_NONE, 5);
		lrg_voxel_block_registry_set_facing (reg, ids[i], TRUE, 8);
	}
	mesher = lrg_voxel_mesher_new (reg);
	for (array = 0; array < 2; array++)
		for (i = 0; i < 2; i++)
			for (facing = 0; facing < 4; facing++)
			{
				lrg_voxel_world_set_voxel (world, 5, 5, 5, ids[i]);
				lrg_voxel_world_set_state (world, 5, 5, 5, (guint16) (facing << 8));
				lrg_voxel_mesher_set_texture_array (mesher, array == 1);
				lrg_voxel_mesh_data_clear (m);
				lrg_voxel_mesher_mesh_chunk (mesher, world, 0, 0, 0, m, NULL);
				g_assert_cmpuint (sides_read_right (m), ==, 4);
			}
}

/* test_connects:
 * A pipe reaches for what shares a network with it and for nothing else;
 * rays hit its arms; the YAML form reads the same. */
static void
test_connects (void)
{
	g_autoptr(LrgVoxelWorld)         world = lrg_voxel_world_new ();
	g_autoptr(LrgVoxelMesher)        mesher = NULL;
	g_autoptr(LrgVoxelMeshData)      m = lrg_voxel_mesh_data_new ();
	g_autoptr(LrgVoxelBlockRegistry) read = lrg_voxel_block_registry_new ();
	g_autoptr(LrgVoxelBlockRegistry) back = lrg_voxel_block_registry_new ();
	g_autofree gchar                *text = NULL;
	LrgVoxelRayHit                   hit;
	g_autoptr(GError)                error = NULL;
	LrgVoxelBlockRegistry *reg = lrg_voxel_world_get_registry (world);
	LrgVoxelBox   box;
	const gfloat *p;
	guint16       pipe;
	guint16       machine;
	guint16       other;
	gfloat        lo[3] = { 99.0f, 99.0f, 99.0f };
	gfloat        hi[3] = { -99.0f, -99.0f, -99.0f };
	guint         i;

	pipe = lrg_voxel_block_registry_add (reg, "pipe", NULL);
	machine = lrg_voxel_block_registry_add (reg, "machine", NULL);
	other = lrg_voxel_block_registry_add (reg, "other", NULL);
	box16 (&box, 6, 6, 6, 10, 10, 10);
	lrg_voxel_block_registry_set_boxes (reg, pipe, &box, 1);
	lrg_voxel_block_registry_set_connects (reg, pipe, 1u << 3, TRUE);
	lrg_voxel_block_registry_set_connects (reg, machine, (1u << 3) | 1u, FALSE);
	lrg_voxel_block_registry_set_connects (reg, other, 1u, FALSE);
	g_assert_cmpuint (lrg_voxel_block_registry_get_connects (reg, pipe), ==, 8);
	mesher = lrg_voxel_mesher_new (reg);

	/* alone: its core, six faces */
	lrg_voxel_world_set_voxel (world, 5, 5, 5, pipe);
	lrg_voxel_mesher_mesh_chunk (mesher, world, 0, 0, 0, m, NULL);
	g_assert_cmpuint (lrg_voxel_mesh_data_get_vertex_count (m), ==, 24);

	/* pipes east and north of it, a stranger to its west */
	lrg_voxel_world_set_voxel (world, 6, 5, 5, pipe);
	lrg_voxel_world_set_voxel (world, 5, 5, 4, pipe);
	lrg_voxel_world_set_voxel (world, 4, 5, 5, other);
	lrg_voxel_mesh_data_clear (m);
	lrg_voxel_mesher_mesh_chunk (mesher, world, 0, 0, 0, m, NULL);
	p = lrg_voxel_mesh_data_get_positions (m, NULL);
	for (i = 0; i < lrg_voxel_mesh_data_get_vertex_count (m); i++)
	{
		guint a;

		/* skip the stranger's own cube */
		if (p[i * 3] < 5.0f || (p[i * 3] == 5.0f))
			continue;
		for (a = 0; a < 3; a++)
		{
			lo[a] = MIN (lo[a], p[i * 3 + a]);
			hi[a] = MAX (hi[a], p[i * 3 + a]);
		}
	}
	/* no arm to the west, none past the ends */
	g_assert_cmpfloat_with_epsilon (lo[0], 5.0f + 6.0f / 16.0f, 1e-6);
	g_assert_cmpfloat_with_epsilon (hi[0], 6.0f + 10.0f / 16.0f, 1e-6);
	g_assert_cmpfloat_with_epsilon (lo[2], 4.0f + 6.0f / 16.0f, 1e-6);
	g_assert_cmpfloat_with_epsilon (hi[2], 5.0f + 10.0f / 16.0f, 1e-6);

	/* a machine with shapes of its own keeps all of them, joined or not */
	{
		LrgVoxelBox parts[3];

		box16 (&parts[0], 0, 0, 0, 16, 4, 16);
		box16 (&parts[1], 0, 4, 0, 4, 12, 4);
		box16 (&parts[2], 12, 4, 0, 16, 12, 4);
		lrg_voxel_block_registry_set_boxes (reg, machine, parts, 3);
		lrg_voxel_world_set_voxel (world, 20, 20, 20, machine);
		lrg_voxel_world_set_voxel (world, 6, 5, 5, pipe);
		lrg_voxel_mesh_data_clear (m);
		lrg_voxel_mesher_mesh_region (mesher, LRG_VOXEL_SOURCE (world), 20, 20, 20, 1, 1, 1, m, NULL);
		g_assert_cmpuint (lrg_voxel_mesh_data_get_vertex_count (m), ==, 72);
	}

	/* a ray meets the arm between two cores */
	g_assert_true (lrg_voxel_world_raycast (world, LRG_VOXEL_RAY_VISIBLE, 5.95, 8.0, 5.5, 0.0, -1.0, 0.0, 10.0, &hit));
	g_assert_cmpint (hit.y, ==, 5);
	g_assert_cmpuint (hit.id, ==, pipe);

	g_assert_true (lrg_voxel_block_registry_load_from_data (read,
		"blocks:\n  - name: pipe\n    boxes: [[6, 6, 6, 10, 10, 10]]\n    connects: [3, 0]\n    reaches: true\n", -1, NULL, &error));
	g_assert_no_error (error);
	g_assert_cmpuint (lrg_voxel_block_registry_get_connects (read, 1), ==, 9);
	text = lrg_voxel_block_registry_to_data (read);
	g_assert_true (lrg_voxel_block_registry_load_from_data (back, text, -1, NULL, &error));
	g_assert_no_error (error);
	g_assert_cmpuint (lrg_voxel_block_registry_checksum (back), ==, lrg_voxel_block_registry_checksum (read));
}

static void
test_mesh_post (void)
{
	Blocks b;
	g_autoptr(LrgVoxelMesher)   mesher = NULL;
	g_autoptr(LrgVoxelVolume)   vol = lrg_voxel_volume_new (1, 2, 1);
	g_autoptr(LrgVoxelMeshData) m = lrg_voxel_mesh_data_new ();
	g_autoptr(LrgVoxelMeshData) t = lrg_voxel_mesh_data_new ();
	const gfloat *nrm;
	const gfloat *uv;
	const gfloat *layer;
	gboolean      stone_top = FALSE;
	guint         q;
	guint         nq;

	blocks_init (&b);
	lrg_voxel_block_registry_set_atlas (b.reg, "blocks.png", 4, 2);
	lrg_voxel_block_registry_set_tile (b.reg, b.post, LRG_VOXEL_FACE_NONE, 5);
	mesher = lrg_voxel_mesher_new (b.reg);

	/* a post alone: six faces, 24 vertices, 12 triangles, a closed box */
	lrg_voxel_volume_set (vol, 0, 1, 0, b.post);
	lrg_voxel_mesher_mesh_volume (mesher, vol, m, NULL);
	g_assert_cmpuint (lrg_voxel_mesh_data_get_vertex_count (m), ==, 24);
	g_assert_cmpuint (lrg_voxel_mesh_data_get_index_count (m), ==, 36);

	/*
	 * Atlas UVs are cropped: the +X face spans z 6/16 .. 10/16 and the
	 * whole height, so its U covers a quarter of the tile's width and its
	 * V the whole height (tile 5: column 1 of 4, row 1 of 3 with the
	 * appended white row; 0.002 inset).
	 */
	nrm = lrg_voxel_mesh_data_get_normals (m, NULL);
	uv = lrg_voxel_mesh_data_get_texcoords (m, NULL);
	for (q = 0; q < 6; q++)
	{
		gfloat umin = G_MAXFLOAT;
		gfloat umax = -G_MAXFLOAT;
		gfloat vmin = G_MAXFLOAT;
		gfloat vmax = -G_MAXFLOAT;
		guint  k;

		for (k = 0; k < 4; k++)
		{
			umin = MIN (umin, uv[(q * 4 + k) * 2]);
			umax = MAX (umax, uv[(q * 4 + k) * 2]);
			vmin = MIN (vmin, uv[(q * 4 + k) * 2 + 1]);
			vmax = MAX (vmax, uv[(q * 4 + k) * 2 + 1]);
		}
		g_assert_cmpfloat (umin, >, 0.25f);
		g_assert_cmpfloat (umax, <, 0.5f);
		if (nrm[q * 12] > 0.5f)
		{
			gfloat lo;
			gfloat hi;

			quad_extent (m, q, 0, &lo, &hi);
			g_assert_cmpfloat_with_epsilon (lo, 10.0f / 16.0f, 1e-6);
			quad_extent (m, q, 2, &lo, &hi);
			g_assert_cmpfloat_with_epsilon (lo, 6.0f / 16.0f, 1e-6);
			g_assert_cmpfloat_with_epsilon (hi, 10.0f / 16.0f, 1e-6);
			g_assert_cmpfloat_with_epsilon (umax - umin, 0.25f * 0.996f / 4.0f, 1e-5);
			g_assert_cmpfloat_with_epsilon (umin, (1.0f + 0.002f + 0.375f * 0.996f) / 4.0f, 1e-5);
			g_assert_cmpfloat_with_epsilon (vmax - vmin, 0.996f / 3.0f, 1e-5);
		}
	}

	/* texture array: tile-unit UVs cropped exactly, layer 5 */
	lrg_voxel_mesher_set_texture_array (mesher, TRUE);
	lrg_voxel_mesher_mesh_volume (mesher, vol, t, NULL);
	g_assert_cmpuint (lrg_voxel_mesh_data_get_vertex_count (t), ==, 24);
	nrm = lrg_voxel_mesh_data_get_normals (t, NULL);
	uv = lrg_voxel_mesh_data_get_texcoords (t, NULL);
	layer = lrg_voxel_mesh_data_get_layers (t, NULL);
	for (q = 0; q < 6; q++)
	{
		guint k;

		for (k = 0; k < 4; k++)
		{
			const gfloat *c = uv + (q * 4 + k) * 2;

			g_assert_cmpfloat (layer[q * 4 + k], ==, 5.0f);
			if (fabsf (nrm[q * 12 + 1]) > 0.5f)
			{
				/* top and bottom: 6/16 .. 10/16 both ways */
				g_assert_true (fabsf (c[0] - 0.375f) < 1e-6f || fabsf (c[0] - 0.625f) < 1e-6f);
				g_assert_true (fabsf (c[1] - 0.375f) < 1e-6f || fabsf (c[1] - 0.625f) < 1e-6f);
			}
			else
			{
				/* sides: a quarter of the width, the full height */
				g_assert_true (fabsf (c[0] - 0.375f) < 1e-6f || fabsf (c[0] - 0.625f) < 1e-6f);
				g_assert_true (fabsf (c[1]) < 1e-6f || fabsf (c[1] - 1.0f) < 1e-6f);
			}
		}
	}
	lrg_voxel_mesher_set_texture_array (mesher, FALSE);

	/* a stone below: the post's bottom (on the boundary) is culled, the
	 * stone's top is not culled against the post */
	lrg_voxel_volume_set (vol, 0, 0, 0, b.stone);
	lrg_voxel_mesh_data_clear (m);
	lrg_voxel_mesher_mesh_volume (mesher, vol, m, NULL);
	g_assert_cmpuint (lrg_voxel_mesh_data_get_vertex_count (m), ==, 24 + 20);
	nrm = lrg_voxel_mesh_data_get_normals (m, NULL);
	nq = lrg_voxel_mesh_data_get_vertex_count (m) / 4;
	for (q = 0; q < nq; q++)
	{
		gfloat lo;
		gfloat hi;

		quad_extent (m, q, 1, &lo, &hi);
		if (nrm[q * 12 + 1] < -0.5f)
			g_assert_cmpfloat (lo, <, 0.5f);   /* only the stone's bottom */
		if (nrm[q * 12 + 1] > 0.5f && lo == 1.0f)
		{
			quad_extent (m, q, 0, &lo, &hi);
			if (lo == 0.0f && hi == 1.0f)
				stone_top = TRUE;
		}
	}
	g_assert_true (stone_top);
	blocks_clear (&b);
}

static void
test_mesh_box_tiles (void)
{
	Blocks b;
	g_autoptr(LrgVoxelMesher)   mesher = NULL;
	g_autoptr(LrgVoxelVolume)   vol = lrg_voxel_volume_new (1, 1, 1);
	g_autoptr(LrgVoxelMeshData) t = lrg_voxel_mesh_data_new ();
	g_autoptr(LrgVoxelMeshData) a = lrg_voxel_mesh_data_new ();
	const gfloat *nrm;
	const gfloat *layer;
	const gfloat *uv;
	guint base = 0;
	guint shade = 0;
	guint q;

	blocks_init (&b);
	lrg_voxel_block_registry_set_atlas (b.reg, "blocks.png", 4, 2);
	lrg_voxel_block_registry_set_tile (b.reg, b.lamp, LRG_VOXEL_FACE_NONE, 5);
	mesher = lrg_voxel_mesher_new (b.reg);
	lrg_voxel_volume_set (vol, 0, 0, 0, b.lamp);

	/* texture array: the base shows the block's tile 5, the shade its own 7 */
	lrg_voxel_mesher_set_texture_array (mesher, TRUE);
	lrg_voxel_mesher_mesh_volume (mesher, vol, t, NULL);
	g_assert_cmpuint (lrg_voxel_mesh_data_get_vertex_count (t), ==, 48);
	nrm = lrg_voxel_mesh_data_get_normals (t, NULL);
	layer = lrg_voxel_mesh_data_get_layers (t, NULL);
	for (q = 0; q < 12; q++)
	{
		gfloat lo;
		gfloat hi;
		gboolean in_base;

		quad_extent (t, q, 1, &lo, &hi);
		/* the base spans y 0 .. 0.5; its top lies at 0.5 facing up */
		in_base = hi < 0.5f + 1e-6f && !(lo > 0.5f - 1e-6f && nrm[q * 12 + 1] < -0.5f);
		if (in_base)
		{
			g_assert_cmpfloat (layer[q * 4], ==, 5.0f);
			base++;
		}
		else
		{
			g_assert_cmpfloat (layer[q * 4], ==, 7.0f);
			shade++;
		}
	}
	g_assert_cmpuint (base, ==, 6);
	g_assert_cmpuint (shade, ==, 6);

	/* atlas: tile 7 is column 3, row 1: U in (0.75, 1) */
	lrg_voxel_mesher_set_texture_array (mesher, FALSE);
	lrg_voxel_mesher_mesh_volume (mesher, vol, a, NULL);
	uv = lrg_voxel_mesh_data_get_texcoords (a, NULL);
	nrm = lrg_voxel_mesh_data_get_normals (a, NULL);
	for (q = 0; q < 12; q++)
	{
		gfloat lo;
		gfloat hi;

		quad_extent (a, q, 1, &lo, &hi);
		if (lo > 0.5f - 1e-6f && !(hi < 0.5f + 1e-6f && nrm[q * 12 + 1] > 0.5f))
		{
			g_assert_cmpfloat (uv[q * 8], >, 0.75f);
			g_assert_cmpfloat (uv[q * 8 + 1], >, 1.0f / 3.0f);
			g_assert_cmpfloat (uv[q * 8 + 1], <, 2.0f / 3.0f);
		}
		else
		{
			g_assert_cmpfloat (uv[q * 8], >, 0.25f);
			g_assert_cmpfloat (uv[q * 8], <, 0.5f);
		}
	}
	blocks_clear (&b);
}

/* test_mesh_facing:
 * In a world, a facing box block's mesh turns with its state: a box in
 * the north half lies in the east half at facing east. */
static void
test_mesh_facing (void)
{
	g_autoptr(LrgVoxelWorld)    world = lrg_voxel_world_new ();
	g_autoptr(LrgVoxelMesher)   mesher = NULL;
	g_autoptr(LrgVoxelMeshData) m = lrg_voxel_mesh_data_new ();
	LrgVoxelBlockRegistry *reg = lrg_voxel_world_get_registry (world);
	const gfloat *p;
	LrgVoxelBox   box;
	guint16       half;
	guint         n;
	guint         i;

	half = lrg_voxel_block_registry_add (reg, "half", NULL);
	lrg_voxel_block_registry_set_facing (reg, half, TRUE, 0);
	box16 (&box, 0, 0, 0, 16, 16, 8);
	lrg_voxel_block_registry_set_boxes (reg, half, &box, 1);
	mesher = lrg_voxel_mesher_new (reg);

	lrg_voxel_world_set_voxel (world, 5, 5, 5, half);
	lrg_voxel_world_set_state (world, 5, 5, 5,
	                           lrg_voxel_block_registry_state_with_facing (reg, half, 0, LRG_VOXEL_FACING_EAST));
	lrg_voxel_mesher_mesh_chunk (mesher, world, 0, 0, 0, m, NULL);
	p = lrg_voxel_mesh_data_get_positions (m, &n);
	g_assert_cmpuint (lrg_voxel_mesh_data_get_vertex_count (m), ==, 24);
	for (i = 0; i < lrg_voxel_mesh_data_get_vertex_count (m); i++)
	{
		g_assert_cmpfloat (p[i * 3], >=, 5.5f - 1e-6f);
		g_assert_cmpfloat (p[i * 3], <=, 6.0f + 1e-6f);
		g_assert_cmpfloat (p[i * 3 + 2], >=, 5.0f - 1e-6f);
		g_assert_cmpfloat (p[i * 3 + 2], <=, 6.0f + 1e-6f);
	}
	/* a closed, outward box: the signed volume is half a cell */
	{
		guint          ni;
		const guint32 *idx = lrg_voxel_mesh_data_get_indices (m, &ni);
		gdouble        vol = 0.0;
		guint          k;

		for (k = 0; k + 2 < ni; k += 3)
		{
			const gfloat *a = p + idx[k] * 3;
			const gfloat *b = p + idx[k + 1] * 3;
			const gfloat *c = p + idx[k + 2] * 3;

			vol += ((gdouble) a[0] * ((gdouble) b[1] * c[2] - (gdouble) b[2] * c[1]) -
			        (gdouble) a[1] * ((gdouble) b[0] * c[2] - (gdouble) b[2] * c[0]) +
			        (gdouble) a[2] * ((gdouble) b[0] * c[1] - (gdouble) b[1] * c[0])) / 6.0;
		}
		g_assert_cmpfloat_with_epsilon (vol, 0.5, 1e-4);
	}
}

/* ==========================================================================
 * Collision and ray casts
 * ========================================================================== */

typedef struct
{
	LrgVoxelWorld *world;
	guint16        stone;
	guint16        post;
	guint16        table;
} Scene;

static void
scene_init (Scene *s)
{
	LrgVoxelBlockRegistry *reg;
	LrgVoxelBox            box;
	gint                   x;
	gint                   z;

	s->world = lrg_voxel_world_new ();
	reg = lrg_voxel_world_get_registry (s->world);
	s->stone = lrg_voxel_block_registry_add (reg, "stone", NULL);
	s->post = lrg_voxel_block_registry_add (reg, "post", NULL);
	box16 (&box, 6, 0, 6, 10, 16, 10);
	lrg_voxel_block_registry_set_boxes (reg, s->post, &box, 1);
	s->table = lrg_voxel_block_registry_add (reg, "table", NULL);
	box16 (&box, 0, 12, 0, 16, 16, 16);
	lrg_voxel_block_registry_set_boxes (reg, s->table, &box, 1);
	for (z = 0; z < 10; z++)
		for (x = 0; x < 10; x++)
			lrg_voxel_world_set_voxel (s->world, x, 0, z, s->stone);
	lrg_voxel_world_set_voxel (s->world, 4, 1, 4, s->post);
	lrg_voxel_world_set_voxel (s->world, 4, 1, 7, s->table);
}

static void
scene_clear (Scene *s)
{
	g_clear_object (&s->world);
}

static void
test_move_aabb (void)
{
	Scene         s;
	LrgVoxelMoveD r;
	LrgVoxelMove  rf;
	gdouble       feet[3];
	gdouble       motion[3] = { 3.0, 0.0, 0.0 };
	gfloat        ffeet[3];
	gfloat        fmotion[3] = { 3.0f, 0.0f, 0.0f };

	scene_init (&s);

	/* into the post: stops at its face (x = 4 + 6/16), not at its cell */
	feet[0] = 2.5; feet[1] = 1.0; feet[2] = 4.5;
	lrg_voxel_world_move_aabb_d (s.world, feet, 0.3, 1.8, motion, 0.0, &r);
	g_assert_true (r.hit_x);
	g_assert_true (r.grounded);
	g_assert_cmpfloat_with_epsilon (r.position[0], 4.375 - 1e-4 - 0.3, 1e-6);

	/* the float mover agrees */
	ffeet[0] = 2.5f; ffeet[1] = 1.0f; ffeet[2] = 4.5f;
	lrg_voxel_world_move_aabb (s.world, ffeet, 0.3f, 1.8f, fmotion, 0.0f, &rf);
	g_assert_true (rf.hit_x);
	g_assert_cmpfloat_with_epsilon (rf.position[0], 4.0749f, 1e-4);

	/* beside it, still inside its cell (z 3.7 .. 4.3): passes */
	feet[2] = 4.0;
	lrg_voxel_world_move_aabb_d (s.world, feet, 0.3, 1.8, motion, 0.0, &r);
	g_assert_false (r.hit_x);
	g_assert_cmpfloat_with_epsilon (r.position[0], 5.5, 1e-9);

	/* coming the other way it stops on the far face */
	feet[0] = 6.5; feet[2] = 4.5;
	motion[0] = -3.0;
	lrg_voxel_world_move_aabb_d (s.world, feet, 0.3, 1.8, motion, 0.0, &r);
	g_assert_true (r.hit_x);
	g_assert_cmpfloat_with_epsilon (r.position[0], 4.625 + 1e-4 + 0.3, 1e-6);

	/* falling onto it: lands on its top, grounded */
	feet[0] = 4.5; feet[1] = 4.0; feet[2] = 4.5;
	motion[0] = 0.0; motion[1] = -5.0;
	lrg_voxel_world_move_aabb_d (s.world, feet, 0.1, 0.5, motion, 0.0, &r);
	g_assert_true (r.hit_y);
	g_assert_true (r.grounded);
	g_assert_cmpfloat_with_epsilon (r.position[1], 2.0 + 1e-4, 1e-6);
	/* ... and beside it (in its cell) down to the floor */
	feet[0] = 4.15;
	lrg_voxel_world_move_aabb_d (s.world, feet, 0.1, 0.5, motion, 0.0, &r);
	g_assert_cmpfloat_with_epsilon (r.position[1], 1.0 + 1e-4, 1e-6);

	/* under the tabletop (y 1.75 .. 2): a short box passes, a tall one not */
	feet[0] = 2.5; feet[1] = 1.0; feet[2] = 7.5;
	motion[0] = 3.0; motion[1] = 0.0;
	lrg_voxel_world_move_aabb_d (s.world, feet, 0.3, 0.7, motion, 0.0, &r);
	g_assert_false (r.hit_x);
	g_assert_cmpfloat_with_epsilon (r.position[0], 5.5, 1e-9);
	lrg_voxel_world_move_aabb_d (s.world, feet, 0.3, 1.8, motion, 0.0, &r);
	g_assert_true (r.hit_x);
	g_assert_cmpfloat_with_epsilon (r.position[0], 4.0 - 1e-4 - 0.3, 1e-6);

	/* box_is_clear: beside the post is clear, on it not */
	feet[0] = 4.15; feet[1] = 1.0; feet[2] = 4.5;
	g_assert_true (lrg_voxel_world_box_is_clear_d (s.world, feet, 0.1, 1.0));
	feet[0] = 4.5;
	g_assert_false (lrg_voxel_world_box_is_clear_d (s.world, feet, 0.1, 1.0));
	scene_clear (&s);
}

static void
test_collision_triangles (void)
{
	g_autoptr(LrgVoxelWorld) world = lrg_voxel_world_new ();
	g_autoptr(GArray) tris = g_array_new (FALSE, FALSE, sizeof (gfloat));
	LrgVoxelBlockRegistry *reg = lrg_voxel_world_get_registry (world);
	LrgVoxelBox box;
	guint16     post;
	guint       i;

	post = lrg_voxel_block_registry_add (reg, "post", NULL);
	box16 (&box, 6, 0, 6, 10, 16, 10);
	lrg_voxel_block_registry_set_boxes (reg, post, &box, 1);
	lrg_voxel_world_set_voxel (world, 4, 1, 4, post);
	/* one closed box of twelve triangles, inside the post's footprint */
	g_assert_cmpuint (lrg_voxel_world_build_collision_triangles (world, 0, 0, 0, TRUE, tris), ==, 12);
	for (i = 0; i < tris->len; i += 3)
	{
		gfloat *v = &g_array_index (tris, gfloat, i);

		g_assert_cmpfloat (v[0], >=, 4.375f - 1e-6f);
		g_assert_cmpfloat (v[0], <=, 4.625f + 1e-6f);
		g_assert_cmpfloat (v[1], >=, 1.0f - 1e-6f);
		g_assert_cmpfloat (v[1], <=, 2.0f + 1e-6f);
	}
}

static void
test_raycast (void)
{
	Scene          s;
	LrgVoxelRayHit hit;
	LrgVoxelBox    wide;

	scene_init (&s);

	/* through the gap beside the post: nothing */
	g_assert_false (lrg_voxel_world_raycast (s.world, LRG_VOXEL_RAY_VISIBLE, 2.0, 1.5, 4.2,
	                                         1.0, 0.0, 0.0, 5.0, &hit));
	/* onto its west face */
	g_assert_true (lrg_voxel_world_raycast (s.world, LRG_VOXEL_RAY_VISIBLE, 2.0, 1.5, 4.5,
	                                        1.0, 0.0, 0.0, 5.0, &hit));
	g_assert_cmpint (hit.x, ==, 4);
	g_assert_cmpint (hit.y, ==, 1);
	g_assert_cmpint (hit.z, ==, 4);
	g_assert_cmpint (hit.face, ==, LRG_VOXEL_FACE_NEG_X);
	g_assert_cmpint (hit.prev_x, ==, 3);
	g_assert_cmpint (hit.prev_z, ==, 4);
	g_assert_cmpuint (hit.id, ==, s.post);
	g_assert_cmpfloat_with_epsilon (hit.distance, 2.375, 1e-9);
	g_assert_cmpfloat_with_epsilon (hit.point[0], 4.375, 1e-9);
	/* down onto its top: the top face, prev the cell above */
	g_assert_true (lrg_voxel_world_raycast (s.world, LRG_VOXEL_RAY_ANY, 4.5, 5.0, 4.5,
	                                        0.0, -1.0, 0.0, 10.0, &hit));
	g_assert_cmpint (hit.face, ==, LRG_VOXEL_FACE_POS_Y);
	g_assert_cmpint (hit.y, ==, 1);
	g_assert_cmpint (hit.prev_y, ==, 2);
	g_assert_cmpfloat_with_epsilon (hit.distance, 3.0, 1e-9);
	/* down beside it (inside its cell): the floor below */
	g_assert_true (lrg_voxel_world_raycast (s.world, LRG_VOXEL_RAY_ANY, 4.1, 5.0, 4.5,
	                                        0.0, -1.0, 0.0, 10.0, &hit));
	g_assert_cmpint (hit.y, ==, 0);
	g_assert_cmpuint (hit.id, ==, s.stone);
	/* under the tabletop's underside: hit from below */
	g_assert_true (lrg_voxel_world_raycast (s.world, LRG_VOXEL_RAY_VISIBLE, 4.5, 1.2, 7.5,
	                                        0.0, 1.0, 0.0, 5.0, &hit));
	g_assert_cmpint (hit.face, ==, LRG_VOXEL_FACE_NEG_Y);
	g_assert_cmpfloat_with_epsilon (hit.point[1], 1.75, 1e-9);
	/* starting inside the post: distance 0, no face, prev itself */
	g_assert_true (lrg_voxel_world_raycast (s.world, LRG_VOXEL_RAY_VISIBLE, 4.5, 1.5, 4.5,
	                                        1.0, 0.0, 0.0, 5.0, &hit));
	g_assert_cmpint (hit.face, ==, LRG_VOXEL_FACE_NONE);
	g_assert_cmpfloat (hit.distance, ==, 0.0);
	g_assert_cmpint (hit.prev_x, ==, 4);

	/* the collidable filter reads the collision boxes */
	box16 (&wide, 2, 0, 2, 14, 16, 14);
	lrg_voxel_block_registry_set_collision_boxes (lrg_voxel_world_get_registry (s.world), s.post, &wide, 1);
	g_assert_false (lrg_voxel_world_raycast (s.world, LRG_VOXEL_RAY_VISIBLE, 2.0, 1.5, 4.2,
	                                         1.0, 0.0, 0.0, 5.0, &hit));
	g_assert_true (lrg_voxel_world_raycast (s.world, LRG_VOXEL_RAY_COLLIDABLE, 2.0, 1.5, 4.2,
	                                        1.0, 0.0, 0.0, 5.0, &hit));
	g_assert_cmpfloat_with_epsilon (hit.point[0], 4.125, 1e-9);
	scene_clear (&s);
}

/* ==========================================================================
 * Light
 * ========================================================================== */

static void
test_light (void)
{
	g_autoptr(LrgVoxelWorld)     world = lrg_voxel_world_new ();
	g_autoptr(LrgVoxelLighting)  light = NULL;
	g_autoptr(LrgVoxelEditBatch) b = lrg_voxel_edit_batch_new ();
	LrgVoxelBlockRegistry *reg = lrg_voxel_world_get_registry (world);
	LrgVoxelBox box;
	guint16     stone;
	guint16     slab;
	guint16     lamp;
	gint        cx;
	gint        cy;
	gint        cz;

	stone = lrg_voxel_block_registry_add (reg, "stone", NULL);
	/* a box block keeps the opaque mode's light opacity of 15 ... */
	slab = lrg_voxel_block_registry_add (reg, "slab", NULL);
	box16 (&box, 0, 0, 0, 16, 8, 16);
	lrg_voxel_block_registry_set_boxes (reg, slab, &box, 1);
	g_assert_cmpuint (lrg_voxel_block_registry_get_light_opacity (reg, slab), ==, 15);
	lamp = lrg_voxel_block_registry_add (reg, "lamp", NULL);
	box16 (&box, 6, 0, 6, 10, 10, 10);
	lrg_voxel_block_registry_set_boxes (reg, lamp, &box, 1);
	lrg_voxel_block_registry_set_emission (reg, lamp, 14);

	for (cz = 0; cz <= 1; cz++)
		for (cy = -1; cy <= 0; cy++)
			for (cx = 0; cx <= 1; cx++)
				lrg_voxel_world_ensure_chunk (world, cx, cy, cz);
	/* ground, a stone roof and a roof of slabs side by side */
	lrg_voxel_edit_batch_fill_box (b, 0, -32, 0, 63, 0, 63, stone);
	lrg_voxel_edit_batch_fill_box (b, 10, 10, 10, 20, 10, 30, stone);
	lrg_voxel_edit_batch_fill_box (b, 40, 10, 10, 50, 10, 30, slab);
	lrg_voxel_edit_batch_set (b, 30, 1, 50, lamp);
	g_object_unref (lrg_voxel_edit_batch_apply (b, world));
	light = lrg_voxel_lighting_new (world);
	lrg_voxel_lighting_light_all (light);

	/* ... but lighting counts that as 0: full sky light straight through
	 * the slabs, dark under the stone */
	g_assert_cmpuint (lrg_voxel_world_get_light (world, 15, 9, 20) >> 4, <, 10);
	g_assert_cmpuint (lrg_voxel_world_get_light (world, 45, 9, 20) >> 4, ==, 15);
	/* the slab cell itself is lit (its boxes are drawn with its light) */
	g_assert_cmpuint (lrg_voxel_world_get_light (world, 45, 10, 20) >> 4, ==, 15);
	/* a lower opacity set on purpose is kept */
	lrg_voxel_block_registry_set_light_opacity (reg, slab, 2);
	lrg_voxel_lighting_relight_all (light);
	lrg_voxel_lighting_light_all (light);
	g_assert_cmpuint (lrg_voxel_world_get_light (world, 45, 9, 20) >> 4, <, 15);
	/* a box block still emits */
	g_assert_cmpuint (lrg_voxel_world_get_light (world, 30, 1, 50) & 15, ==, 14);
	g_assert_cmpuint (lrg_voxel_world_get_light (world, 32, 1, 50) & 15, ==, 12);
}

gint
main (gint   argc,
      gchar *argv[])
{
	g_test_init (&argc, &argv, NULL);

	g_test_add_func ("/voxel/box-shapes/api", test_api);
	g_test_add_func ("/voxel/box-shapes/yaml", test_yaml);
	g_test_add_func ("/voxel/box-shapes/yaml-errors", test_yaml_errors);
	g_test_add_func ("/voxel/box-shapes/facing", test_facing);
	g_test_add_func ("/voxel/box-shapes/mesh-post", test_mesh_post);
	g_test_add_func ("/voxel/box-shapes/mesh-box-tiles", test_mesh_box_tiles);
	g_test_add_func ("/voxel/box-shapes/mesh-facing", test_mesh_facing);
	g_test_add_func ("/voxel/box-shapes/move-aabb", test_move_aabb);
	g_test_add_func ("/voxel/box-shapes/collision-triangles", test_collision_triangles);
	g_test_add_func ("/voxel/box-shapes/not-mirrored", test_mesh_not_mirrored);
	g_test_add_func ("/voxel/box-shapes/connects", test_connects);
	g_test_add_func ("/voxel/box-shapes/raycast", test_raycast);
	g_test_add_func ("/voxel/box-shapes/light", test_light);

	return g_test_run ();
}
