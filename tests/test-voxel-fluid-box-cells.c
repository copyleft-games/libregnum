/* test-voxel-fluid-box-cells.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Waterlogged cells (0.32): fluid sharing a cell with a box block. The
 * fluid-passable flag (defaults, API, YAML, checksum), the chunk's side
 * store (copy, equality, bytes, remapping), the world's fluid API with
 * placing and breaking, water flowing through a row of fence posts into
 * a basin and levelling, a slab staying wet and a closed barrel dry, the
 * fluid depth queries in a waterlogged cell, meshing one (box faces and
 * fluid faces), a save/load round trip through region files and an
 * older chunk without the side store, chunks moving between worlds, and
 * light following the fluid in a box block's cell.
 */

#include <math.h>
#include <string.h>
#include <glib/gstdio.h>
#include <libregnum.h>

/* Fixture:
 * A world with stone, water (no evaporation, so amounts are exact), lava
 * (glowing), a fence post (a quarter-thick box), a slab (the lower half),
 * a table (a top and four legs), a barrel (a box block that stays dry)
 * and a full-cell box; chunks -1..1 loaded on every axis. */
typedef struct
{
	LrgVoxelWorld    *world;
	LrgVoxelFluidSim *sim;
	guint16           stone;
	guint16           water;
	guint16           lava;
	guint16           post;
	guint16           slab;
	guint16           table;
	guint16           barrel;
	guint16           crate;
} Fixture;

static const LrgVoxelBox post_box = { { 0.375f, 0.0f, 0.375f }, { 0.625f, 1.0f, 0.625f }, LRG_VOXEL_BOX_NO_TILE };
static const LrgVoxelBox slab_box = { { 0.0f, 0.0f, 0.0f }, { 1.0f, 0.5f, 1.0f }, LRG_VOXEL_BOX_NO_TILE };
static const LrgVoxelBox table_boxes[2] = {
	{ { 0.0f, 0.75f, 0.0f }, { 1.0f, 1.0f, 1.0f }, LRG_VOXEL_BOX_NO_TILE },
	{ { 0.4f, 0.0f, 0.4f }, { 0.6f, 0.75f, 0.6f }, LRG_VOXEL_BOX_NO_TILE }
};
static const LrgVoxelBox barrel_box = { { 0.1f, 0.0f, 0.1f }, { 0.9f, 1.0f, 0.9f }, LRG_VOXEL_BOX_NO_TILE };

static void
fixture_set_up (Fixture       *f,
                gconstpointer  data)
{
	LrgVoxelBlockRegistry *reg;
	LrgVoxelFluidParams    p;
	gint cx;
	gint cy;
	gint cz;

	(void) data;
	f->world = lrg_voxel_world_new ();
	reg = lrg_voxel_world_get_registry (f->world);
	f->stone = lrg_voxel_block_registry_add (reg, "stone", NULL);
	f->water = lrg_voxel_block_registry_add (reg, "water", NULL);
	f->lava = lrg_voxel_block_registry_add (reg, "lava", NULL);
	f->post = lrg_voxel_block_registry_add (reg, "post", NULL);
	f->slab = lrg_voxel_block_registry_add (reg, "slab", NULL);
	f->table = lrg_voxel_block_registry_add (reg, "table", NULL);
	f->barrel = lrg_voxel_block_registry_add (reg, "barrel", NULL);
	f->crate = lrg_voxel_block_registry_add (reg, "crate", NULL);
	lrg_voxel_block_registry_set_render_mode (reg, f->water, LRG_VOXEL_RENDER_LIQUID);
	lrg_voxel_block_registry_set_collidable (reg, f->water, FALSE);
	lrg_voxel_block_registry_set_render_mode (reg, f->lava, LRG_VOXEL_RENDER_LIQUID);
	lrg_voxel_block_registry_set_collidable (reg, f->lava, FALSE);
	lrg_voxel_block_registry_set_emission (reg, f->lava, 15);
	lrg_voxel_fluid_params_init (&p);
	p.evaporation = 0;
	lrg_voxel_block_registry_set_fluid (reg, f->water, &p);
	p.density = 3100.0;
	p.viscosity = 0.15;
	p.min_level = 200;
	lrg_voxel_block_registry_set_fluid (reg, f->lava, &p);
	lrg_voxel_block_registry_set_boxes (reg, f->post, &post_box, 1);
	lrg_voxel_block_registry_set_boxes (reg, f->slab, &slab_box, 1);
	lrg_voxel_block_registry_set_boxes (reg, f->table, table_boxes, 2);
	lrg_voxel_block_registry_set_boxes (reg, f->barrel, &barrel_box, 1);
	lrg_voxel_block_registry_set_fluid_passable (reg, f->barrel, FALSE);
	lrg_voxel_block_registry_set_shape (reg, f->crate, LRG_VOXEL_SHAPE_BOXES);

	for (cz = -1; cz <= 1; cz++)
		for (cy = -1; cy <= 1; cy++)
			for (cx = -1; cx <= 1; cx++)
				lrg_voxel_world_ensure_chunk (f->world, cx, cy, cz);
	f->sim = lrg_voxel_fluid_sim_new (f->world);
}

static void
fixture_tear_down (Fixture       *f,
                   gconstpointer  data)
{
	(void) data;
	g_clear_object (&f->sim);
	g_clear_object (&f->world);
}

/* basin:
 * A stone floor at y = 0 with walls around [x0, x1] x [z0, z1] up to
 * y = top. */
static void
basin (Fixture *f,
       gint     x0,
       gint     x1,
       gint     z0,
       gint     z1,
       gint     top)
{
	gint x;
	gint y;
	gint z;

	for (z = z0 - 1; z <= z1 + 1; z++)
		for (x = x0 - 1; x <= x1 + 1; x++)
		{
			lrg_voxel_world_set_voxel (f->world, x, 0, z, f->stone);
			if (x < x0 || x > x1 || z < z0 || z > z1)
				for (y = 1; y <= top; y++)
					lrg_voxel_world_set_voxel (f->world, x, y, z, f->stone);
		}
}

/* fluid_amount:
 * The amount of @fluid in a cell, a fluid block or a waterlogged one. */
static guint
fluid_amount (Fixture *f,
              gint     x,
              gint     y,
              gint     z,
              guint16  fluid)
{
	guint16 id;
	guint16 state;

	if (!lrg_voxel_world_get_fluid (f->world, x, y, z, &id, &state) || id != fluid)
		return 0;
	return lrg_voxel_fluid_state_get_amount (state);
}

static guint
settle (Fixture *f,
        guint    limit)
{
	guint steps = 0;

	while (lrg_voxel_fluid_sim_get_awake_count (f->sim) > 0)
	{
		lrg_voxel_fluid_sim_step (f->sim, NULL);
		steps++;
		if (steps > limit)
		{
			g_test_message ("still %u cells awake after %u steps",
			                lrg_voxel_fluid_sim_get_awake_count (f->sim), steps);
			g_assert_not_reached ();
		}
	}
	return steps;
}

static guint64
total (Fixture *f,
       guint16  fluid)
{
	static const gint lo[3] = { -32, -32, -32 };
	static const gint hi[3] = { 63, 63, 63 };

	return lrg_voxel_fluid_sim_count_fluid (f->sim, fluid, lo, hi);
}

/* ==========================================================================
 * The flag
 * ========================================================================== */

static void
test_flag (Fixture       *f,
           gconstpointer  data)
{
	LrgVoxelBlockRegistry *reg = lrg_voxel_world_get_registry (f->world);
	g_autoptr(LrgVoxelBlockRegistry) yreg = lrg_voxel_block_registry_new ();
	g_autoptr(LrgVoxelBlockRegistry) back = lrg_voxel_block_registry_new ();
	g_autoptr(LrgVoxelBlockRegistry) copy = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *text = NULL;
	guint64 before;
	guint16 plant;
	static const gchar *yaml =
		"blocks:\n"
		"  - name: fence\n"
		"    boxes:\n"
		"      - [6, 0, 6, 10, 16, 10]\n"
		"  - name: barrel\n"
		"    boxes:\n"
		"      - [2, 0, 2, 14, 16, 14]\n"
		"    fluid-passable: false\n"
		"  - name: grate\n"
		"    boxes:\n"
		"      - [0, 0, 0, 16, 16, 16]\n"
		"    fluid-passable: true\n"
		"  - name: stone\n";

	(void) data;
	/* box blocks hold fluid by default; cubes, crosses and fluids never */
	g_assert_true (lrg_voxel_block_registry_is_fluid_passable (reg, f->post));
	g_assert_true (lrg_voxel_block_registry_is_fluid_passable (reg, f->slab));
	g_assert_true (lrg_voxel_block_registry_is_fluid_passable (reg, f->table));
	g_assert_false (lrg_voxel_block_registry_is_fluid_passable (reg, f->stone));
	g_assert_false (lrg_voxel_block_registry_is_fluid_passable (reg, f->water));
	g_assert_false (lrg_voxel_block_registry_is_fluid_passable (reg, LRG_VOXEL_AIR));
	g_assert_false (lrg_voxel_block_registry_is_fluid_passable (reg, 999));
	plant = lrg_voxel_block_registry_add (reg, "plant", NULL);
	lrg_voxel_block_registry_set_shape (reg, plant, LRG_VOXEL_SHAPE_CROSS);
	g_assert_false (lrg_voxel_block_registry_is_fluid_passable (reg, plant));
	/* ...nor a box block whose collision box fills the cell */
	g_assert_false (lrg_voxel_block_registry_is_fluid_passable (reg, f->crate));
	/* turned off, on, and only box blocks take it */
	g_assert_false (lrg_voxel_block_registry_is_fluid_passable (reg, f->barrel));
	before = lrg_voxel_block_registry_checksum (reg);
	lrg_voxel_block_registry_set_fluid_passable (reg, f->barrel, TRUE);
	g_assert_true (lrg_voxel_block_registry_is_fluid_passable (reg, f->barrel));
	g_assert_cmpuint (lrg_voxel_block_registry_checksum (reg), !=, before);
	lrg_voxel_block_registry_set_fluid_passable (reg, f->barrel, FALSE);
	g_assert_cmpuint (lrg_voxel_block_registry_checksum (reg), ==, before);
	lrg_voxel_block_registry_set_fluid_passable (reg, f->crate, TRUE);
	g_assert_true (lrg_voxel_block_registry_is_fluid_passable (reg, f->crate));
	lrg_voxel_block_registry_set_fluid_passable (reg, f->stone, TRUE);
	g_assert_false (lrg_voxel_block_registry_is_fluid_passable (reg, f->stone));
	copy = lrg_voxel_block_registry_copy (reg);
	g_assert_true (lrg_voxel_block_registry_is_fluid_passable (copy, f->crate));
	g_assert_false (lrg_voxel_block_registry_is_fluid_passable (copy, f->barrel));

	/* YAML: on by default, off and on as written */
	g_assert_true (lrg_voxel_block_registry_load_from_data (yreg, yaml, -1, NULL, &error));
	g_assert_no_error (error);
	g_assert_true (lrg_voxel_block_registry_is_fluid_passable (yreg, lrg_voxel_block_registry_lookup (yreg, "fence")));
	g_assert_false (lrg_voxel_block_registry_is_fluid_passable (yreg, lrg_voxel_block_registry_lookup (yreg, "barrel")));
	g_assert_true (lrg_voxel_block_registry_is_fluid_passable (yreg, lrg_voxel_block_registry_lookup (yreg, "grate")));
	g_assert_false (lrg_voxel_block_registry_is_fluid_passable (yreg, lrg_voxel_block_registry_lookup (yreg, "stone")));
	/* written back only where set, and read back alike */
	text = lrg_voxel_block_registry_to_data (yreg);
	g_assert_nonnull (strstr (text, "fluid-passable: false"));
	g_assert_nonnull (strstr (text, "fluid-passable: true"));
	g_assert_true (lrg_voxel_block_registry_load_from_data (back, text, -1, NULL, &error));
	g_assert_no_error (error);
	g_assert_cmpuint (lrg_voxel_block_registry_checksum (back), ==, lrg_voxel_block_registry_checksum (yreg));

	/* on a block without boxes it is an error naming the key, and a bad
	 * value too; nothing is added */
	g_clear_object (&back);
	back = lrg_voxel_block_registry_new ();
	g_assert_false (lrg_voxel_block_registry_load_from_data (back,
	                "blocks:\n  - name: dirt\n    fluid-passable: true\n", -1, NULL, &error));
	g_assert_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_PARSE);
	g_assert_nonnull (strstr (error->message, "blocks[].fluid-passable"));
	g_clear_error (&error);
	g_assert_false (lrg_voxel_block_registry_load_from_data (back,
	                "blocks:\n  - name: f\n    boxes: [[6, 0, 6, 10, 16, 10]]\n    fluid-passable: maybe\n",
	                -1, NULL, &error));
	g_assert_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_PARSE);
	g_assert_nonnull (strstr (error->message, "fluid-passable"));
	g_assert_cmpuint (lrg_voxel_block_registry_get_count (back), ==, 1);
}

/* ==========================================================================
 * The chunk's side store
 * ========================================================================== */

static void
test_chunk (Fixture       *f,
            gconstpointer  data)
{
	g_autoptr(LrgVoxelChunk) chunk = lrg_voxel_chunk_new ();
	g_autoptr(LrgVoxelChunk) copy = NULL;
	g_autoptr(LrgVoxelChunk) back = NULL;
	g_autoptr(LrgVoxelChunk) plain = lrg_voxel_chunk_new ();
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(GError) error = NULL;
	guint16  water_state = lrg_voxel_fluid_state_new (400, LRG_VOXEL_FLUID_FLOW_POS_X, FALSE);
	guint16  id;
	guint16  state;
	guint16  map[16];
	guint64  revision;
	guint64  sum;
	const guint8 *raw;
	gsize    size;
	guint    i;
	/* a 0.31 chunk: version 1, uniform stone (id 1), nothing else */
	static const guint8 old_bytes[] = {
		'L', 'V', 'C', 'K', 1, 0, 0, 0,
		1, 0, 0, 0,   1, 0,   0, 0, 0, 0
	};

	(void) data;
	/* air never holds a fluid here: an air cell holds fluid as a block */
	lrg_voxel_chunk_set_fluid (chunk, 1, 2, 3, f->water, 0);
	g_assert_cmpuint (lrg_voxel_chunk_get_fluid_count (chunk), ==, 0);
	g_assert_false (lrg_voxel_chunk_get_fluid (chunk, 1, 2, 3, &id, &state));
	g_assert_cmpuint (id, ==, LRG_VOXEL_AIR);

	lrg_voxel_chunk_set (chunk, 1, 2, 3, f->post);
	lrg_voxel_chunk_set (chunk, 4, 5, 6, f->slab);
	revision = lrg_voxel_chunk_get_revision (chunk);
	sum = lrg_voxel_chunk_checksum (chunk);
	bytes = lrg_voxel_chunk_to_bytes (chunk, FALSE);
	raw = g_bytes_get_data (bytes, &size);
	g_assert_cmpuint (raw[4], ==, 1);
	g_clear_pointer (&bytes, g_bytes_unref);
	copy = lrg_voxel_chunk_copy (chunk);

	lrg_voxel_chunk_set_fluid (chunk, 1, 2, 3, f->water, water_state);
	lrg_voxel_chunk_set_fluid (chunk, 4, 5, 6, f->lava, 0);
	g_assert_cmpuint (lrg_voxel_chunk_get_revision (chunk), >, revision);
	g_assert_cmpuint (lrg_voxel_chunk_get_fluid_count (chunk), ==, 2);
	g_assert_true (lrg_voxel_chunk_get_fluid (chunk, 1, 2, 3, &id, &state));
	g_assert_cmpuint (id, ==, f->water);
	g_assert_cmpuint (state, ==, water_state);
	g_assert_true (lrg_voxel_chunk_get_fluid (chunk, 4, 5, 6, NULL, NULL));
	g_assert_false (lrg_voxel_chunk_get_fluid (chunk, 40, 5, 6, NULL, NULL));
	/* the same again changes nothing */
	revision = lrg_voxel_chunk_get_revision (chunk);
	lrg_voxel_chunk_set_fluid (chunk, 1, 2, 3, f->water, water_state);
	g_assert_cmpuint (lrg_voxel_chunk_get_revision (chunk), ==, revision);

	/* it is content: equality and the checksum see it (a chunk without
	 * fluids hashes as before) */
	g_assert_false (lrg_voxel_chunk_equal (chunk, copy));
	g_assert_cmpuint (lrg_voxel_chunk_checksum (chunk), !=, sum);
	g_assert_cmpuint (lrg_voxel_chunk_checksum (copy), ==, sum);
	g_clear_object (&copy);
	copy = lrg_voxel_chunk_copy (chunk);
	g_assert_true (lrg_voxel_chunk_equal (chunk, copy));
	g_assert_cmpuint (lrg_voxel_chunk_checksum (copy), ==, lrg_voxel_chunk_checksum (chunk));

	/* bytes: version 3 with the fluids, read back equal */
	bytes = lrg_voxel_chunk_to_bytes (chunk, FALSE);
	raw = g_bytes_get_data (bytes, &size);
	g_assert_cmpuint (raw[4], ==, 3);
	back = lrg_voxel_chunk_new_from_bytes (bytes, &error);
	g_assert_no_error (error);
	g_assert_true (lrg_voxel_chunk_equal (chunk, back));
	g_assert_true (lrg_voxel_chunk_get_fluid (back, 1, 2, 3, &id, &state));
	g_assert_cmpuint (id, ==, f->water);
	g_assert_cmpuint (state, ==, water_state);
	g_clear_object (&back);
	/* a truncated fluid section is corrupt, not a crash */
	{
		g_autoptr(GBytes) cut = g_bytes_new (raw, size - 1);

		back = lrg_voxel_chunk_new_from_bytes (cut, &error);
		g_assert_null (back);
		g_assert_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_CORRUPT);
		g_clear_error (&error);
	}
	g_clear_pointer (&bytes, g_bytes_unref);

	/* an older chunk reads with no waterlogged cells */
	bytes = g_bytes_new_static (old_bytes, sizeof (old_bytes));
	back = lrg_voxel_chunk_new_from_bytes (bytes, &error);
	g_assert_no_error (error);
	g_assert_cmpuint (lrg_voxel_chunk_get (back, 0, 0, 0), ==, 1);
	g_assert_cmpuint (lrg_voxel_chunk_get_fluid_count (back), ==, 0);
	g_clear_object (&back);
	g_clear_pointer (&bytes, g_bytes_unref);
	/* and a chunk with states but no fluids is still written as version 2 */
	lrg_voxel_chunk_set_full (plain, 0, 0, 0, f->post, 3);
	bytes = lrg_voxel_chunk_to_bytes (plain, FALSE);
	g_assert_cmpuint (((const guint8 *) g_bytes_get_data (bytes, NULL))[4], ==, 2);
	g_clear_pointer (&bytes, g_bytes_unref);

	/* renumbering blocks renumbers the fluids: water and post swap ids */
	for (i = 0; i < G_N_ELEMENTS (map); i++)
		map[i] = (guint16) i;
	map[f->water] = f->post;
	map[f->post] = f->water;
	g_assert_true (lrg_voxel_chunk_remap_ids (copy, map, G_N_ELEMENTS (map)));
	g_assert_true (lrg_voxel_chunk_get_fluid (copy, 1, 2, 3, &id, NULL));
	g_assert_cmpuint (id, ==, f->post);
	g_assert_cmpuint (lrg_voxel_chunk_get (copy, 1, 2, 3), ==, f->water);
	/* a fluid remapped to air goes */
	map[f->water] = f->water;
	map[f->post] = f->post;
	map[f->lava] = LRG_VOXEL_AIR;
	g_assert_true (lrg_voxel_chunk_remap_ids (chunk, map, G_N_ELEMENTS (map)));
	g_assert_false (lrg_voxel_chunk_get_fluid (chunk, 4, 5, 6, NULL, NULL));
	g_assert_cmpuint (lrg_voxel_chunk_get_fluid_count (chunk), ==, 1);

	/* a new id drops the fluid, a new state keeps it; removing it works */
	lrg_voxel_chunk_set_full (chunk, 1, 2, 3, f->post, 2);
	g_assert_true (lrg_voxel_chunk_get_fluid (chunk, 1, 2, 3, NULL, NULL));
	lrg_voxel_chunk_set (chunk, 1, 2, 3, f->slab);
	g_assert_false (lrg_voxel_chunk_get_fluid (chunk, 1, 2, 3, NULL, NULL));
	lrg_voxel_chunk_set_fluid (chunk, 1, 2, 3, f->water, 0);
	lrg_voxel_chunk_set_fluid (chunk, 1, 2, 3, LRG_VOXEL_AIR, 0);
	g_assert_cmpuint (lrg_voxel_chunk_get_fluid_count (chunk), ==, 0);
	lrg_voxel_chunk_set_fluid (chunk, 1, 2, 3, f->water, 0);
	lrg_voxel_chunk_fill (chunk, f->post);
	g_assert_cmpuint (lrg_voxel_chunk_get_fluid_count (chunk), ==, 0);
	/* the memory statistics count the store */
	size = lrg_voxel_chunk_get_memory_size (chunk);
	lrg_voxel_chunk_set_fluid (chunk, 1, 2, 3, f->water, 0);
	g_assert_cmpuint (lrg_voxel_chunk_get_memory_size (chunk), >, size);
}

/* ==========================================================================
 * The world's fluid API, placing and breaking
 * ========================================================================== */

static void
on_fluid_changed (LrgVoxelWorld *world,
                  gint           x,
                  gint           y,
                  gint           z,
                  guint          old_fluid,
                  guint          new_fluid,
                  gpointer       user_data)
{
	guint *count = user_data;

	(void) world;
	(void) x;
	(void) y;
	(void) z;
	(void) old_fluid;
	(void) new_fluid;
	(*count)++;
}

static void
test_world_api (Fixture       *f,
                gconstpointer  data)
{
	guint16 half = lrg_voxel_fluid_state_new (500, LRG_VOXEL_FLUID_FLOW_NONE, FALSE);
	guint16 id;
	guint16 state;
	guint   signals = 0;

	(void) data;
	g_signal_connect (f->world, "voxel-fluid-changed", G_CALLBACK (on_fluid_changed), &signals);

	/* air and solid cells hold none; a fluid block is its own fluid */
	g_assert_false (lrg_voxel_world_get_fluid (f->world, 2, 2, 2, &id, &state));
	g_assert_cmpuint (id, ==, LRG_VOXEL_AIR);
	lrg_voxel_world_set_voxel_full (f->world, 2, 2, 2, f->water, half);
	g_assert_true (lrg_voxel_world_get_fluid (f->world, 2, 2, 2, &id, &state));
	g_assert_cmpuint (id, ==, f->water);
	g_assert_cmpuint (state, ==, half);

	/* placing a post into the water keeps it: the cell is waterlogged */
	lrg_voxel_world_set_voxel (f->world, 2, 2, 2, f->post);
	g_assert_cmpuint (lrg_voxel_world_get_voxel (f->world, 2, 2, 2), ==, f->post);
	g_assert_true (lrg_voxel_world_get_fluid (f->world, 2, 2, 2, &id, &state));
	g_assert_cmpuint (id, ==, f->water);
	g_assert_cmpuint (state, ==, half);
	g_assert_cmpuint (signals, ==, 0);
	/* another box block over it keeps it, a facing change keeps it */
	lrg_voxel_world_set_voxel (f->world, 2, 2, 2, f->table);
	g_assert_cmpuint (fluid_amount (f, 2, 2, 2, f->water), ==, 500);
	lrg_voxel_world_set_state (f->world, 2, 2, 2, 1);
	g_assert_cmpuint (fluid_amount (f, 2, 2, 2, f->water), ==, 500);
	/* breaking it leaves the water as a water block */
	lrg_voxel_world_set_voxel (f->world, 2, 2, 2, LRG_VOXEL_AIR);
	g_assert_cmpuint (lrg_voxel_world_get_voxel (f->world, 2, 2, 2), ==, f->water);
	g_assert_cmpuint (lrg_voxel_world_get_state (f->world, 2, 2, 2), ==, half);
	/* a solid block replaces the water as before, a dry barrel too */
	lrg_voxel_world_set_voxel (f->world, 2, 2, 2, f->post);
	lrg_voxel_world_set_voxel (f->world, 2, 2, 2, f->stone);
	g_assert_false (lrg_voxel_world_get_fluid (f->world, 2, 2, 2, NULL, NULL));
	lrg_voxel_world_set_voxel_full (f->world, 3, 2, 2, f->water, half);
	lrg_voxel_world_set_voxel (f->world, 3, 2, 2, f->barrel);
	g_assert_false (lrg_voxel_world_get_fluid (f->world, 3, 2, 2, NULL, NULL));
	/* a post placed in the open stays dry */
	lrg_voxel_world_set_voxel (f->world, 4, 2, 2, f->post);
	g_assert_false (lrg_voxel_world_get_fluid (f->world, 4, 2, 2, NULL, NULL));

	/* set_fluid: into a box cell's side store (the signal fires when the
	 * fluid comes, changes or goes, not for its amount) */
	g_assert_true (lrg_voxel_world_set_fluid (f->world, 4, 2, 2, f->water, half));
	g_assert_cmpuint (signals, ==, 1);
	g_assert_true (lrg_voxel_world_is_chunk_modified (f->world, 0, 0, 0));
	g_assert_true (lrg_voxel_world_set_fluid (f->world, 4, 2, 2, f->water, 0));
	g_assert_cmpuint (signals, ==, 1);
	g_assert_cmpuint (fluid_amount (f, 4, 2, 2, f->water), ==, LRG_VOXEL_FLUID_FULL);
	g_assert_true (lrg_voxel_world_set_fluid (f->world, 4, 2, 2, LRG_VOXEL_AIR, 0));
	g_assert_cmpuint (signals, ==, 2);
	g_assert_cmpuint (lrg_voxel_world_get_voxel (f->world, 4, 2, 2), ==, f->post);
	g_assert_false (lrg_voxel_world_get_fluid (f->world, 4, 2, 2, NULL, NULL));
	/* into an open cell it writes a fluid block, air removes it */
	g_assert_true (lrg_voxel_world_set_fluid (f->world, 5, 2, 2, f->water, half));
	g_assert_cmpuint (lrg_voxel_world_get_voxel (f->world, 5, 2, 2), ==, f->water);
	g_assert_true (lrg_voxel_world_set_fluid (f->world, 5, 2, 2, LRG_VOXEL_AIR, 0));
	g_assert_cmpuint (lrg_voxel_world_get_voxel (f->world, 5, 2, 2), ==, LRG_VOXEL_AIR);
	/* refused: a solid block, a dry box block, an id that is no fluid */
	g_assert_false (lrg_voxel_world_set_fluid (f->world, 2, 2, 2, f->water, 0));
	g_assert_false (lrg_voxel_world_set_fluid (f->world, 3, 2, 2, f->water, 0));
	g_assert_false (lrg_voxel_world_set_fluid (f->world, 4, 2, 2, f->stone, 0));
	g_assert_cmpuint (lrg_voxel_world_get_voxel (f->world, 2, 2, 2), ==, f->stone);
	/* emptying a waterlogged cell: the fluid first, then the block */
	lrg_voxel_world_set_fluid (f->world, 4, 2, 2, f->water, 0);
	lrg_voxel_world_set_fluid (f->world, 4, 2, 2, LRG_VOXEL_AIR, 0);
	lrg_voxel_world_set_voxel (f->world, 4, 2, 2, LRG_VOXEL_AIR);
	g_assert_cmpuint (lrg_voxel_world_get_voxel (f->world, 4, 2, 2), ==, LRG_VOXEL_AIR);
}

/* ==========================================================================
 * The simulation
 * ========================================================================== */

static void
test_flow_through_fence (Fixture       *f,
                         gconstpointer  data)
{
	g_autoptr(GArray) changes = g_array_new (FALSE, FALSE, sizeof (LrgVoxelFluidChange));
	guint64 before;
	guint   lo = G_MAXUINT;
	guint   hi = 0;
	gboolean boxed_change = FALSE;
	gint    x;
	gint    z;
	guint   i;

	(void) data;
	/*
	 * A channel 12 long and 3 wide, walls 3 high: a reservoir of full
	 * water at x 0..3, a row of fence posts across the channel at x = 4
	 * (two high), and an empty basin beyond. The water must pass the
	 * posts and level out over the whole channel.
	 */
	basin (f, 0, 11, 0, 2, 3);
	for (z = 0; z <= 2; z++)
	{
		for (x = 0; x <= 3; x++)
			lrg_voxel_world_set_voxel_full (f->world, x, 1, z, f->water, 0);
		lrg_voxel_world_set_voxel (f->world, 4, 1, z, f->post);
		lrg_voxel_world_set_voxel (f->world, 4, 2, z, f->post);
		lrg_voxel_fluid_sim_wake (f->sim, 3, 1, z);
	}
	before = total (f, f->water);
	g_assert_cmpuint (before, ==, 12 * LRG_VOXEL_FLUID_FULL);

	/* the first steps report the posts' cells as box cells */
	for (i = 0; i < 4; i++)
		lrg_voxel_fluid_sim_step (f->sim, changes);
	for (i = 0; i < changes->len; i++)
	{
		LrgVoxelFluidChange *c = &g_array_index (changes, LrgVoxelFluidChange, i);

		if (c->block != LRG_VOXEL_AIR)
		{
			g_assert_cmpuint (c->block, ==, f->post);
			g_assert_cmpint (c->x, ==, 4);
			g_assert_cmpuint (c->new_id, ==, f->water);
			boxed_change = TRUE;
		}
	}
	g_assert_true (boxed_change);
	settle (f, 20000);

	/* nothing lost, the posts still stand and hold water, the far end
	 * is wet and the channel is level */
	g_assert_cmpuint (total (f, f->water), ==, before);
	for (z = 0; z <= 2; z++)
	{
		g_assert_cmpuint (lrg_voxel_world_get_voxel (f->world, 4, 1, z), ==, f->post);
		g_assert_cmpuint (lrg_voxel_world_get_voxel (f->world, 4, 2, z), ==, f->post);
		for (x = 0; x <= 11; x++)
		{
			guint a = fluid_amount (f, x, 1, z, f->water);

			lo = MIN (lo, a);
			hi = MAX (hi, a);
			g_assert_false (lrg_voxel_world_get_fluid (f->world, x, 2, z, NULL, NULL));
		}
	}
	g_test_message ("channel level %u .. %u mB", lo, hi);
	g_assert_cmpuint (lo, >, 0);
	g_assert_cmpuint (hi - lo, <=, 60);
	g_assert_cmpuint (fluid_amount (f, 11, 1, 1, f->water), >, 0);
	g_assert_cmpuint (fluid_amount (f, 4, 1, 1, f->water), >, 0);
}

static void
test_slab_and_barrel (Fixture       *f,
                      gconstpointer  data)
{
	guint64 before;
	gint    x;
	gint    y;
	gint    z;

	(void) data;
	/* a pond 3 x 3, two deep, full */
	basin (f, 0, 2, 0, 2, 3);
	for (z = 0; z <= 2; z++)
		for (y = 1; y <= 2; y++)
			for (x = 0; x <= 2; x++)
				lrg_voxel_world_set_voxel_full (f->world, x, y, z, f->water, 0);
	/* a slab on the floor goes in wet, a barrel beside it displaces its
	 * cell's water (it stays dry) */
	lrg_voxel_world_set_voxel (f->world, 1, 1, 1, f->slab);
	lrg_voxel_world_set_voxel (f->world, 0, 1, 0, f->barrel);
	before = total (f, f->water);
	g_assert_cmpuint (before, ==, 17 * LRG_VOXEL_FLUID_FULL);
	for (z = 0; z <= 2; z++)
		for (x = 0; x <= 2; x++)
			lrg_voxel_fluid_sim_wake (f->sim, x, 1, z);
	settle (f, 5000);

	g_assert_cmpuint (total (f, f->water), ==, before);
	g_assert_cmpuint (lrg_voxel_world_get_voxel (f->world, 1, 1, 1), ==, f->slab);
	g_assert_cmpuint (fluid_amount (f, 1, 1, 1, f->water), ==, LRG_VOXEL_FLUID_FULL);
	g_assert_cmpuint (lrg_voxel_world_get_voxel (f->world, 0, 1, 0), ==, f->barrel);
	g_assert_false (lrg_voxel_world_get_fluid (f->world, 0, 1, 0, NULL, NULL));
	/* a pond at rest: nothing woke for good */
	g_assert_cmpuint (lrg_voxel_fluid_sim_get_awake_count (f->sim), ==, 0);

	/* breaking the slab leaves its water, the pond stays as it was */
	lrg_voxel_world_set_voxel (f->world, 1, 1, 1, LRG_VOXEL_AIR);
	lrg_voxel_fluid_sim_wake (f->sim, 1, 1, 1);
	settle (f, 5000);
	g_assert_cmpuint (lrg_voxel_world_get_voxel (f->world, 1, 1, 1), ==, f->water);
	g_assert_cmpuint (total (f, f->water), ==, before);
}

/* ==========================================================================
 * Depth queries
 * ========================================================================== */

static void
test_depth (Fixture       *f,
            gconstpointer  data)
{
	LrgVoxelFluidSample s;
	gdouble surface = 0.0;
	gdouble lo[3] = { 2.0, 2.0, 2.0 };
	gdouble hi[3] = { 3.0, 3.0, 3.0 };

	(void) data;
	/* a post in a half-full cell */
	lrg_voxel_world_set_voxel_full (f->world, 2, 2, 2, f->water,
	                                lrg_voxel_fluid_state_new (500, LRG_VOXEL_FLUID_FLOW_NONE, FALSE));
	lrg_voxel_world_set_voxel (f->world, 2, 2, 2, f->post);
	g_assert_cmpuint (lrg_voxel_fluid_at_point (f->world, 2.2, 2.2, 2.2, &surface), ==, f->water);
	g_assert_cmpfloat_with_epsilon (surface, 2.5, 1e-9);
	g_assert_cmpuint (lrg_voxel_fluid_at_point (f->world, 2.2, 2.7, 2.2, NULL), ==, LRG_VOXEL_AIR);
	g_assert_true (lrg_voxel_fluid_sample_box (f->world, lo, hi, &s));
	g_assert_cmpuint (s.fluid, ==, f->water);
	g_assert_cmpfloat_with_epsilon (s.volume, 0.5, 1e-9);
	g_assert_cmpfloat_with_epsilon (s.surface, 2.5, 1e-9);
	/* with more water (waterlogged too) above, it counts full height */
	lrg_voxel_world_set_voxel (f->world, 2, 3, 2, f->post);
	g_assert_true (lrg_voxel_world_set_fluid (f->world, 2, 3, 2, f->water,
	                                          lrg_voxel_fluid_state_new (250, LRG_VOXEL_FLUID_FLOW_NONE, FALSE)));
	g_assert_cmpuint (lrg_voxel_fluid_at_point (f->world, 2.5, 2.9, 2.5, &surface), ==, f->water);
	g_assert_cmpfloat_with_epsilon (surface, 3.0, 1e-9);
	hi[1] = 4.0;
	g_assert_true (lrg_voxel_fluid_sample_box (f->world, lo, hi, &s));
	g_assert_cmpfloat_with_epsilon (s.volume, 1.25, 1e-9);
	g_assert_cmpfloat_with_epsilon (s.surface, 3.25, 1e-9);
}

/* ==========================================================================
 * Meshing
 * ========================================================================== */

static void
test_mesh (Fixture       *f,
           gconstpointer  data)
{
	g_autoptr(LrgVoxelMesher)   mesher = lrg_voxel_mesher_new (lrg_voxel_world_get_registry (f->world));
	g_autoptr(LrgVoxelMeshData) opaque = lrg_voxel_mesh_data_new ();
	g_autoptr(LrgVoxelMeshData) clear = lrg_voxel_mesh_data_new ();
	const gfloat *pos;
	const gfloat *nrm;
	guint  n;
	guint  i;
	gfloat top = -1.0f;

	(void) data;
	/* one post in a half-full cell, nothing else in the chunk */
	lrg_voxel_world_set_voxel (f->world, 5, 5, 5, f->post);
	g_assert_true (lrg_voxel_world_set_fluid (f->world, 5, 5, 5, f->water,
	                                          lrg_voxel_fluid_state_new (500, LRG_VOXEL_FLUID_FLOW_NONE, FALSE)));
	g_assert_true (lrg_voxel_mesher_mesh_chunk (mesher, f->world, 0, 0, 0, opaque, clear));
	/* the post's six faces, as a dry post has them */
	g_assert_cmpuint (lrg_voxel_mesh_data_get_vertex_count (opaque), ==, 24);
	/* and the water around it, in the cell, standing half way up */
	g_assert_cmpuint (lrg_voxel_mesh_data_get_vertex_count (clear), >, 0);
	pos = lrg_voxel_mesh_data_get_positions (clear, &n);
	for (i = 0; i < n / 3; i++)
	{
		g_assert_cmpfloat (pos[i * 3 + 0], >=, 5.0f);
		g_assert_cmpfloat (pos[i * 3 + 0], <=, 6.0f);
		g_assert_cmpfloat (pos[i * 3 + 1], >=, 5.0f);
		g_assert_cmpfloat (pos[i * 3 + 2], >=, 5.0f);
		g_assert_cmpfloat (pos[i * 3 + 2], <=, 6.0f);
		top = MAX (top, pos[i * 3 + 1]);
	}
	g_assert_cmpfloat_with_epsilon (top, 5.5f, 1e-5f);

	/* plain water beside it: the two meet without a face between them */
	lrg_voxel_world_set_voxel_full (f->world, 6, 5, 5, f->water,
	                                lrg_voxel_fluid_state_new (500, LRG_VOXEL_FLUID_FLOW_NONE, FALSE));
	lrg_voxel_mesh_data_clear (opaque);
	lrg_voxel_mesh_data_clear (clear);
	g_assert_true (lrg_voxel_mesher_mesh_chunk (mesher, f->world, 0, 0, 0, opaque, clear));
	g_assert_cmpuint (lrg_voxel_mesh_data_get_vertex_count (opaque), ==, 24);
	pos = lrg_voxel_mesh_data_get_positions (clear, &n);
	nrm = lrg_voxel_mesh_data_get_normals (clear, NULL);
	for (i = 0; i < n / 3; i++)
		g_assert_false (fabsf (pos[i * 3 + 0] - 6.0f) < 1e-5f && fabsf (nrm[i * 3 + 0]) > 0.5f);
	/* without the fluid the post is the only thing in the cell */
	lrg_voxel_world_set_voxel (f->world, 6, 5, 5, LRG_VOXEL_AIR);
	lrg_voxel_world_set_fluid (f->world, 5, 5, 5, LRG_VOXEL_AIR, 0);
	lrg_voxel_mesh_data_clear (opaque);
	lrg_voxel_mesh_data_clear (clear);
	g_assert_true (lrg_voxel_mesher_mesh_chunk (mesher, f->world, 0, 0, 0, opaque, clear));
	g_assert_cmpuint (lrg_voxel_mesh_data_get_vertex_count (opaque), ==, 24);
	g_assert_cmpuint (lrg_voxel_mesh_data_get_vertex_count (clear), ==, 0);
}

/* ==========================================================================
 * Saving, loading, moving chunks
 * ========================================================================== */

static void
test_save_load (Fixture       *f,
                gconstpointer  data)
{
	g_autofree gchar *dir = g_dir_make_tmp ("lrg-fluid-box-XXXXXX", NULL);
	g_autoptr(LrgVoxelRegionStore) store = NULL;
	g_autoptr(LrgVoxelRegionStore) reader = NULL;
	g_autoptr(LrgVoxelChunk) loaded = NULL;
	g_autoptr(LrgVoxelChunk) old = NULL;
	g_autoptr(LrgVoxelChunk) dry = lrg_voxel_chunk_new ();
	g_autoptr(GError) error = NULL;
	g_autofree gchar *path = NULL;
	guint16 id;
	guint16 state;

	(void) data;
	g_assert_nonnull (dir);
	lrg_voxel_world_set_voxel (f->world, 3, 3, 3, f->post);
	lrg_voxel_world_set_fluid (f->world, 3, 3, 3, f->water,
	                           lrg_voxel_fluid_state_new (700, LRG_VOXEL_FLUID_FLOW_NEG_Z, FALSE));
	lrg_voxel_world_set_voxel (f->world, 4, 3, 3, f->slab);
	lrg_voxel_world_set_fluid (f->world, 4, 3, 3, f->lava, 0);
	/* a chunk as 0.31 wrote it: blocks and a state, no side store */
	lrg_voxel_chunk_set_full (dry, 1, 1, 1, f->post, 2);

	store = lrg_voxel_region_store_new (dir);
	lrg_voxel_region_store_set_registry (store, lrg_voxel_world_get_registry (f->world));
	g_assert_true (lrg_voxel_region_store_save_chunk (store, 0, 0, 0, lrg_voxel_world_get_chunk (f->world, 0, 0, 0),
	                                                  &error));
	g_assert_true (lrg_voxel_region_store_save_chunk (store, 1, 0, 0, dry, &error));
	g_assert_true (lrg_voxel_region_store_flush (store, &error));
	g_assert_no_error (error);

	reader = lrg_voxel_region_store_new (dir);
	lrg_voxel_region_store_set_registry (reader, lrg_voxel_world_get_registry (f->world));
	g_assert_true (lrg_voxel_region_store_load_chunk (reader, 0, 0, 0, &loaded, &error));
	g_assert_no_error (error);
	g_assert_nonnull (loaded);
	g_assert_true (lrg_voxel_chunk_equal (loaded, lrg_voxel_world_get_chunk (f->world, 0, 0, 0)));
	g_assert_cmpuint (lrg_voxel_chunk_get_fluid_count (loaded), ==, 2);
	g_assert_true (lrg_voxel_chunk_get_fluid (loaded, 3, 3, 3, &id, &state));
	g_assert_cmpuint (id, ==, f->water);
	g_assert_cmpuint (lrg_voxel_fluid_state_get_amount (state), ==, 700);
	g_assert_true (lrg_voxel_region_store_load_chunk (reader, 1, 0, 0, &old, &error));
	g_assert_no_error (error);
	g_assert_cmpuint (lrg_voxel_chunk_get (old, 1, 1, 1), ==, f->post);
	g_assert_cmpuint (lrg_voxel_chunk_get_fluid_count (old), ==, 0);

	/* the world's own save state round-trips them too */
	{
		g_autoptr(LrgVoxelWorld) copy = lrg_voxel_world_new ();

		lrg_voxel_world_set_registry (copy, lrg_voxel_world_get_registry (f->world));
		lrg_voxel_world_insert_chunk (copy, 0, 0, 0, loaded);
		g_assert_true (lrg_voxel_world_get_fluid (copy, 4, 3, 3, &id, NULL));
		g_assert_cmpuint (id, ==, f->lava);
	}

	path = lrg_voxel_region_store_region_path (store, 0, 0, 0);
	g_remove (path);
	g_rmdir (dir);
}

static void
test_insert_remove (Fixture       *f,
                    gconstpointer  data)
{
	g_autoptr(LrgVoxelWorld)    other = lrg_voxel_world_new ();
	g_autoptr(LrgVoxelFluidSim) other_sim = NULL;
	g_autoptr(LrgVoxelChunk)    chunk = NULL;
	g_autoptr(GArray)           awake = NULL;
	guint64 before;
	gint    cx;
	gint    cy;
	gint    cz;
	guint   i;

	(void) data;
	/* a waterlogged post above an empty floor, still moving */
	basin (f, 0, 4, 0, 4, 3);
	lrg_voxel_world_set_voxel (f->world, 2, 1, 2, f->post);
	lrg_voxel_world_set_fluid (f->world, 2, 1, 2, f->water, 0);
	lrg_voxel_fluid_sim_wake (f->sim, 2, 1, 2);
	before = total (f, f->water);

	/* the chunk moves to another world (a shard), with its awake cells */
	lrg_voxel_world_set_registry (other, lrg_voxel_world_get_registry (f->world));
	for (cz = -1; cz <= 1; cz++)
		for (cy = -1; cy <= 1; cy++)
			for (cx = -1; cx <= 1; cx++)
			{
				chunk = g_object_ref (lrg_voxel_world_get_chunk (f->world, cx, cy, cz));
				g_assert_true (lrg_voxel_world_remove_chunk (f->world, cx, cy, cz));
				g_assert_true (lrg_voxel_world_insert_chunk (other, cx, cy, cz, chunk));
				g_clear_object (&chunk);
			}
	other_sim = lrg_voxel_fluid_sim_new (other);
	awake = lrg_voxel_fluid_sim_take_chunk (f->sim, 0, 0, 0, TRUE);
	for (i = 0; i + 2 < awake->len; i += 3)
		lrg_voxel_fluid_sim_wake_cell (other_sim, g_array_index (awake, gint, i), g_array_index (awake, gint, i + 1),
		                               g_array_index (awake, gint, i + 2));
	g_assert_cmpuint (lrg_voxel_fluid_sim_get_awake_count (other_sim), >, 0);
	g_assert_true (lrg_voxel_world_get_fluid (other, 2, 1, 2, NULL, NULL));

	/* and spreads from it there, all of it kept */
	for (i = 0; i < 2000 && lrg_voxel_fluid_sim_get_awake_count (other_sim) > 0; i++)
		lrg_voxel_fluid_sim_step (other_sim, NULL);
	{
		static const gint lo[3] = { -32, -32, -32 };
		static const gint hi[3] = { 63, 63, 63 };

		g_assert_cmpuint (lrg_voxel_fluid_sim_count_fluid (other_sim, f->water, lo, hi), ==, before);
	}
	g_assert_cmpuint (lrg_voxel_world_get_voxel (other, 2, 1, 2), ==, f->post);
	g_assert_true (lrg_voxel_world_get_fluid (other, 3, 1, 2, NULL, NULL));
	g_assert_false (lrg_voxel_world_get_fluid (f->world, 2, 1, 2, NULL, NULL));
}

/* ==========================================================================
 * Light
 * ========================================================================== */

static void
test_light (Fixture       *f,
            gconstpointer  data)
{
	g_autoptr(LrgVoxelLighting) light = NULL;
	gint y;

	(void) data;
	/* lava in a post's cell glows; water around posts dims sky light */
	lrg_voxel_world_set_voxel (f->world, 10, 5, 10, f->post);
	light = lrg_voxel_lighting_new (f->world);
	lrg_voxel_lighting_set_open_sky (light, FALSE);
	lrg_voxel_lighting_light_all (light);
	g_assert_cmpuint (lrg_voxel_world_get_light (f->world, 10, 5, 10) & 15, ==, 0);
	lrg_voxel_world_set_fluid (f->world, 10, 5, 10, f->lava, 0);
	lrg_voxel_lighting_light_all (light);
	g_assert_cmpuint (lrg_voxel_world_get_light (f->world, 10, 5, 10) & 15, ==, 15);
	g_assert_cmpuint (lrg_voxel_world_get_light (f->world, 11, 5, 10) & 15, ==, 14);
	lrg_voxel_world_set_fluid (f->world, 10, 5, 10, LRG_VOXEL_AIR, 0);
	lrg_voxel_lighting_light_all (light);
	g_assert_cmpuint (lrg_voxel_world_get_light (f->world, 11, 5, 10) & 15, ==, 0);
	/* the same on the light thread, whose mirror follows the fluid */
	lrg_voxel_lighting_set_threaded (light, TRUE);
	lrg_voxel_lighting_light_all (light);
	lrg_voxel_world_set_fluid (f->world, 10, 5, 10, f->lava, 0);
	lrg_voxel_lighting_light_all (light);
	g_assert_cmpuint (lrg_voxel_world_get_light (f->world, 11, 5, 10) & 15, ==, 14);
	lrg_voxel_world_set_fluid (f->world, 10, 5, 10, LRG_VOXEL_AIR, 0);
	lrg_voxel_lighting_light_all (light);
	g_assert_cmpuint (lrg_voxel_world_get_light (f->world, 11, 5, 10) & 15, ==, 0);
	g_clear_object (&light);

	/* a column of waterlogged posts under the open sky: dimmer below
	 * than the open air beside it (lit afresh: chunks read the store) */
	for (y = 31; y >= 20; y--)
	{
		lrg_voxel_world_set_voxel (f->world, 20, y, 20, f->post);
		lrg_voxel_world_set_fluid (f->world, 20, y, 20, f->water, 0);
	}
	light = lrg_voxel_lighting_new (f->world);
	lrg_voxel_lighting_light_all (light);
	g_assert_cmpuint (lrg_voxel_world_get_light (f->world, 22, 20, 22) >> 4, ==, 15);
	g_assert_cmpuint (lrg_voxel_world_get_light (f->world, 20, 25, 20) >> 4, <, 15);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);

	g_test_add ("/voxel/fluid-box-cells/flag", Fixture, NULL, fixture_set_up, test_flag, fixture_tear_down);
	g_test_add ("/voxel/fluid-box-cells/chunk", Fixture, NULL, fixture_set_up, test_chunk, fixture_tear_down);
	g_test_add ("/voxel/fluid-box-cells/world-api", Fixture, NULL, fixture_set_up, test_world_api,
	            fixture_tear_down);
	g_test_add ("/voxel/fluid-box-cells/flow-through-fence", Fixture, NULL, fixture_set_up,
	            test_flow_through_fence, fixture_tear_down);
	g_test_add ("/voxel/fluid-box-cells/slab-and-barrel", Fixture, NULL, fixture_set_up, test_slab_and_barrel,
	            fixture_tear_down);
	g_test_add ("/voxel/fluid-box-cells/depth", Fixture, NULL, fixture_set_up, test_depth, fixture_tear_down);
	g_test_add ("/voxel/fluid-box-cells/mesh", Fixture, NULL, fixture_set_up, test_mesh, fixture_tear_down);
	g_test_add ("/voxel/fluid-box-cells/save-load", Fixture, NULL, fixture_set_up, test_save_load,
	            fixture_tear_down);
	g_test_add ("/voxel/fluid-box-cells/insert-remove", Fixture, NULL, fixture_set_up, test_insert_remove,
	            fixture_tear_down);
	g_test_add ("/voxel/fluid-box-cells/light", Fixture, NULL, fixture_set_up, test_light, fixture_tear_down);

	return g_test_run ();
}
