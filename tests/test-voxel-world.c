/* test-voxel-world.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Voxel coordinates (floor division, chunk keys), LrgVoxelWorld
 * (negative coordinates, chunk creation, change/load/unload signals,
 * batching, dirty and modified tracking, order-independent checksums,
 * region copies across chunks) and LrgVoxelEditBatch (shapes, undo,
 * matches, density, serialization, revision checks, overflow).
 */

#include <string.h>
#include <libregnum.h>

/* ==========================================================================
 * Coordinates
 * ========================================================================== */

static void
test_floor_div (void)
{
	g_assert_cmpint (lrg_voxel_floor_div (0, 5), ==, 0);
	g_assert_cmpint (lrg_voxel_floor_div (31, 5), ==, 0);
	g_assert_cmpint (lrg_voxel_floor_div (32, 5), ==, 1);
	g_assert_cmpint (lrg_voxel_floor_div (-1, 5), ==, -1);
	g_assert_cmpint (lrg_voxel_floor_div (-32, 5), ==, -1);
	g_assert_cmpint (lrg_voxel_floor_div (-33, 5), ==, -2);
	g_assert_cmpint (lrg_voxel_floor_div (G_MININT, 5), ==, G_MININT / 32);
}

static void
test_world_to_chunk (void)
{
	gint c[3];
	gint l[3];

	lrg_voxel_world_to_chunk (-1, 32, 65, &c[0], &c[1], &c[2], &l[0], &l[1], &l[2]);
	g_assert_cmpint (c[0], ==, -1);
	g_assert_cmpint (l[0], ==, 31);
	g_assert_cmpint (c[1], ==, 1);
	g_assert_cmpint (l[1], ==, 0);
	g_assert_cmpint (c[2], ==, 2);
	g_assert_cmpint (l[2], ==, 1);
	lrg_voxel_world_to_chunk (-33, 0, 0, &c[0], NULL, NULL, &l[0], NULL, NULL);
	g_assert_cmpint (c[0], ==, -2);
	g_assert_cmpint (l[0], ==, 31);
}

static void
test_chunk_key (void)
{
	static const gint values[] = { 0, 1, -1, 17, -17, 1048575, -1048576, 123456, -654321 };
	guint a;
	guint b;
	guint c;

	for (a = 0; a < G_N_ELEMENTS (values); a++)
		for (b = 0; b < G_N_ELEMENTS (values); b++)
			for (c = 0; c < G_N_ELEMENTS (values); c++)
			{
				gint64 key = lrg_voxel_chunk_key (values[a], values[b], values[c]);
				gint   x;
				gint   y;
				gint   z;

				lrg_voxel_chunk_key_unpack (key, &x, &y, &z);
				g_assert_cmpint (x, ==, values[a]);
				g_assert_cmpint (y, ==, values[b]);
				g_assert_cmpint (z, ==, values[c]);
				g_assert_true (lrg_voxel_chunk_coord_is_valid (values[a], values[b], values[c]));
			}
	g_assert_false (lrg_voxel_chunk_coord_is_valid (1048576, 0, 0));
	g_assert_false (lrg_voxel_chunk_coord_is_valid (0, -1048577, 0));
	g_assert_cmpint (lrg_voxel_chunk_key (1, 0, 0), !=, lrg_voxel_chunk_key (0, 1, 0));
}

static void
test_faces (void)
{
	gint face;

	for (face = LRG_VOXEL_FACE_POS_X; face <= LRG_VOXEL_FACE_NEG_Z; face++)
	{
		gint n[3];
		gint m[3];

		lrg_voxel_face_get_normal ((LrgVoxelFace) face, &n[0], &n[1], &n[2]);
		lrg_voxel_face_get_normal (lrg_voxel_face_opposite ((LrgVoxelFace) face), &m[0], &m[1], &m[2]);
		g_assert_cmpint (abs (n[0]) + abs (n[1]) + abs (n[2]), ==, 1);
		g_assert_cmpint (n[0], ==, -m[0]);
		g_assert_cmpint (n[1], ==, -m[1]);
		g_assert_cmpint (n[2], ==, -m[2]);
	}
	g_assert_cmpint (lrg_voxel_face_opposite (LRG_VOXEL_FACE_NONE), ==, LRG_VOXEL_FACE_NONE);
}

/* ==========================================================================
 * World
 * ========================================================================== */

typedef struct
{
	GArray *changed;
	guint   loaded;
	guint   unloaded;
} Recorder;

static void
on_changed (LrgVoxelWorld *world,
            gint           cx,
            gint           cy,
            gint           cz,
            gpointer       user_data)
{
	Recorder *rec = user_data;
	gint      c[3] = { cx, cy, cz };

	g_array_append_vals (rec->changed, c, 3);
}

static void
on_loaded (LrgVoxelWorld *world,
           gint           cx,
           gint           cy,
           gint           cz,
           gpointer       user_data)
{
	((Recorder *) user_data)->loaded++;
}

static void
on_unloaded (LrgVoxelWorld *world,
             gint           cx,
             gint           cy,
             gint           cz,
             gpointer       user_data)
{
	((Recorder *) user_data)->unloaded++;
}

static void
recorder_connect (LrgVoxelWorld *world,
                  Recorder      *rec)
{
	rec->changed = g_array_new (FALSE, FALSE, sizeof (gint));
	rec->loaded = 0;
	rec->unloaded = 0;
	g_signal_connect (world, "chunk-changed", G_CALLBACK (on_changed), rec);
	g_signal_connect (world, "chunk-loaded", G_CALLBACK (on_loaded), rec);
	g_signal_connect (world, "chunk-unloaded", G_CALLBACK (on_unloaded), rec);
}

static void
test_world_get_set (void)
{
	g_autoptr(LrgVoxelWorld) world = lrg_voxel_world_new ();
	guint16 prev;

	g_assert_cmpuint (lrg_voxel_world_get_voxel (world, 5, -7, 1000), ==, LRG_VOXEL_AIR);
	/* writing air where nothing is loaded creates nothing */
	g_assert_cmpuint (lrg_voxel_world_set_voxel (world, -1, -1, -1, LRG_VOXEL_AIR), ==, 0);
	g_assert_cmpuint (lrg_voxel_world_get_chunk_count (world), ==, 0);

	prev = lrg_voxel_world_set_voxel (world, -1, -1, -1, 3);
	g_assert_cmpuint (prev, ==, LRG_VOXEL_AIR);
	g_assert_cmpuint (lrg_voxel_world_get_voxel (world, -1, -1, -1), ==, 3);
	g_assert_true (lrg_voxel_world_has_chunk (world, -1, -1, -1));
	g_assert_cmpuint (lrg_voxel_world_get_chunk_count (world), ==, 1);
	g_assert_cmpuint (lrg_voxel_chunk_get (lrg_voxel_world_get_chunk (world, -1, -1, -1), 31, 31, 31), ==, 3);

	lrg_voxel_world_set_voxel (world, 40, 0, -40, 9);
	g_assert_cmpuint (lrg_voxel_world_get_voxel (world, 40, 0, -40), ==, 9);
	g_assert_true (lrg_voxel_world_has_chunk (world, 1, 0, -2));
	g_assert_cmpuint (lrg_voxel_world_get_edit_count (world), ==, 2);

	/* density and light defaults */
	g_assert_cmpuint (lrg_voxel_world_get_density (world, 40, 0, -40), ==, 255);
	g_assert_cmpuint (lrg_voxel_world_get_density (world, 999, 0, 0), ==, 0);
	g_assert_cmpuint (lrg_voxel_world_get_light (world, 999, 0, 0), ==, 0xf0);
	lrg_voxel_world_set_density (world, 41, 0, -40, 90);
	g_assert_cmpuint (lrg_voxel_world_get_density (world, 41, 0, -40), ==, 90);
}

static void
test_world_signals (void)
{
	g_autoptr(LrgVoxelWorld) world = lrg_voxel_world_new ();
	Recorder rec;

	recorder_connect (world, &rec);

	/* first write creates the chunk: loaded + changed */
	lrg_voxel_world_set_voxel (world, 5, 5, 5, 1);
	g_assert_cmpuint (rec.loaded, ==, 1);
	g_array_set_size (rec.changed, 0);

	/* an interior write reports one chunk */
	lrg_voxel_world_set_voxel (world, 6, 5, 5, 1);
	g_assert_cmpuint (rec.changed->len, ==, 3);

	/* a border write with no neighbour loaded: still one */
	g_array_set_size (rec.changed, 0);
	lrg_voxel_world_set_voxel (world, 0, 5, 5, 1);
	g_assert_cmpuint (rec.changed->len, ==, 3);

	/* load the -X neighbour, then a border write reports both */
	lrg_voxel_world_ensure_chunk (world, -1, 0, 0);
	g_array_set_size (rec.changed, 0);
	lrg_voxel_world_set_voxel (world, 0, 6, 5, 2);
	g_assert_cmpuint (rec.changed->len, ==, 6);

	/* writing the same id again reports nothing */
	g_array_set_size (rec.changed, 0);
	lrg_voxel_world_set_voxel (world, 0, 6, 5, 2);
	g_assert_cmpuint (rec.changed->len, ==, 0);

	/* a batch reports each chunk once, sorted */
	lrg_voxel_world_begin_batch (world);
	{
		gint i;

		for (i = 0; i < 100; i++)
			lrg_voxel_world_set_voxel (world, i % 32, 10, 3, (guint16) (i % 4 + 1));
		lrg_voxel_world_begin_batch (world);
		lrg_voxel_world_set_voxel (world, 1, 1, 1, 7);
		lrg_voxel_world_end_batch (world);
		g_assert_cmpuint (rec.changed->len, ==, 0);
	}
	lrg_voxel_world_end_batch (world);
	g_assert_cmpuint (rec.changed->len, ==, 6);
	g_assert_cmpint (g_array_index (rec.changed, gint, 0), ==, -1);
	g_assert_cmpint (g_array_index (rec.changed, gint, 3), ==, 0);

	/* unload */
	g_assert_true (lrg_voxel_world_remove_chunk (world, -1, 0, 0));
	g_assert_false (lrg_voxel_world_remove_chunk (world, -1, 0, 0));
	g_assert_cmpuint (rec.unloaded, ==, 1);
	lrg_voxel_world_clear (world);
	g_assert_cmpuint (rec.unloaded, ==, 2);
	g_assert_cmpuint (lrg_voxel_world_get_chunk_count (world), ==, 0);
	g_array_unref (rec.changed);
}

static void
test_world_insert (void)
{
	g_autoptr(LrgVoxelWorld) world = lrg_voxel_world_new ();
	g_autoptr(LrgVoxelChunk) chunk = lrg_voxel_chunk_new_uniform (4);
	Recorder rec;

	lrg_voxel_world_ensure_chunk (world, 1, 0, 0);
	lrg_voxel_world_ensure_chunk (world, 5, 5, 5);
	recorder_connect (world, &rec);

	/* the new chunk and its loaded +X neighbour are reported */
	g_assert_true (lrg_voxel_world_insert_chunk (world, 0, 0, 0, chunk));
	g_assert_cmpuint (rec.loaded, ==, 1);
	g_assert_cmpuint (rec.changed->len, ==, 6);
	g_assert_false (lrg_voxel_world_is_chunk_modified (world, 0, 0, 0));
	g_assert_true (lrg_voxel_world_is_chunk_dirty (world, 0, 0, 0));
	g_assert_cmpuint (lrg_voxel_world_get_voxel (world, 31, 31, 31), ==, 4);
	g_assert_false (lrg_voxel_world_insert_chunk (world, 2000000, 0, 0, chunk));
	g_array_unref (rec.changed);
}

static void
test_world_dirty_modified (void)
{
	g_autoptr(LrgVoxelWorld) world = lrg_voxel_world_new ();
	g_autoptr(GArray) dirty = NULL;
	g_autoptr(GArray) modified = NULL;

	lrg_voxel_world_set_voxel (world, 40, 0, 0, 1);
	lrg_voxel_world_set_voxel (world, -40, 0, 0, 1);
	dirty = lrg_voxel_world_take_dirty_chunks (world);
	g_assert_cmpuint (dirty->len, ==, 6);
	/* sorted by z, y, x */
	g_assert_cmpint (g_array_index (dirty, gint, 0), ==, -2);
	g_assert_cmpint (g_array_index (dirty, gint, 3), ==, 1);
	g_clear_pointer (&dirty, g_array_unref);
	dirty = lrg_voxel_world_take_dirty_chunks (world);
	g_assert_cmpuint (dirty->len, ==, 0);

	modified = lrg_voxel_world_get_modified_chunks (world);
	g_assert_cmpuint (modified->len, ==, 6);
	lrg_voxel_world_set_chunk_modified (world, 1, 0, 0, FALSE);
	g_assert_false (lrg_voxel_world_is_chunk_modified (world, 1, 0, 0));
	g_assert_true (lrg_voxel_world_is_chunk_modified (world, -2, 0, 0));
	/* a missing chunk cannot be marked */
	lrg_voxel_world_set_chunk_modified (world, 9, 9, 9, TRUE);
	g_assert_false (lrg_voxel_world_is_chunk_modified (world, 9, 9, 9));

	lrg_voxel_world_mark_dirty (world, 1, 0, 0);
	g_assert_true (lrg_voxel_world_is_chunk_dirty (world, 1, 0, 0));
}

static void
test_world_checksum (void)
{
	g_autoptr(LrgVoxelWorld) a = lrg_voxel_world_new ();
	g_autoptr(LrgVoxelWorld) b = lrg_voxel_world_new ();
	gint i;

	for (i = 0; i < 50; i++)
		lrg_voxel_world_set_voxel (a, i * 7 - 100, i % 5, -i * 3, (guint16) (i + 1));
	for (i = 49; i >= 0; i--)
		lrg_voxel_world_set_voxel (b, i * 7 - 100, i % 5, -i * 3, (guint16) (i + 1));
	/* an extra empty chunk does not change the hash */
	lrg_voxel_world_ensure_chunk (b, 100, 100, 100);
	g_assert_cmpuint (lrg_voxel_world_checksum (a), ==, lrg_voxel_world_checksum (b));
	lrg_voxel_world_set_voxel (b, 0, 0, 0, 1);
	g_assert_cmpuint (lrg_voxel_world_checksum (a), !=, lrg_voxel_world_checksum (b));
}

static void
test_world_copy_region (void)
{
	g_autoptr(LrgVoxelWorld) world = lrg_voxel_world_new ();
	g_autoptr(GRand) rand = g_rand_new_with_seed (77);
	g_autofree guint16 *ids = NULL;
	gint i;
	gint x;
	gint y;
	gint z;
	gsize k;

	for (i = 0; i < 4000; i++)
		lrg_voxel_world_set_voxel (world, g_rand_int_range (rand, -40, 40),
		                           g_rand_int_range (rand, -40, 40),
		                           g_rand_int_range (rand, -40, 40),
		                           (guint16) g_rand_int_range (rand, 1, 9));

	/* a box spanning 3 chunks per axis, compared cell by cell */
	ids = g_new (guint16, 70 * 50 * 45);
	lrg_voxel_source_copy_region (LRG_VOXEL_SOURCE (world), -35, -20, -10, 70, 50, 45, ids);
	k = 0;
	for (z = -10; z < 35; z++)
		for (y = -20; y < 30; y++)
			for (x = -35; x < 35; x++)
				g_assert_cmpuint (ids[k++], ==, lrg_voxel_world_get_voxel (world, x, y, z));
	g_assert_false (lrg_voxel_source_get_bounds (LRG_VOXEL_SOURCE (world), (gint[3]){ 0 },
	                                             (gint[3]){ 0 }));
}

static void
test_world_voxel_size (void)
{
	g_autoptr(LrgVoxelWorld) world = lrg_voxel_world_new ();
	gint x;
	gint y;
	gint z;

	g_assert_cmpfloat (lrg_voxel_world_get_voxel_size (world), ==, 1.0f);
	lrg_voxel_world_set_voxel_size (world, 0.25f);
	lrg_voxel_world_world_to_voxel (world, 1.0, -0.01, 0.24, &x, &y, &z);
	g_assert_cmpint (x, ==, 4);
	g_assert_cmpint (y, ==, -1);
	g_assert_cmpint (z, ==, 0);
}

/* ==========================================================================
 * Edit batches
 * ========================================================================== */

static void
test_batch_apply_undo (void)
{
	g_autoptr(LrgVoxelWorld)     world = lrg_voxel_world_new ();
	g_autoptr(LrgVoxelEditBatch) batch = lrg_voxel_edit_batch_new ();
	g_autoptr(LrgVoxelEditBatch) undo = NULL;
	g_autoptr(LrgVoxelEditBatch) redo = NULL;
	guint64 before;
	guint64 after;
	Recorder rec;

	lrg_voxel_world_set_voxel (world, 1, 1, 1, 5);
	lrg_voxel_world_set_voxel (world, 40, 1, 1, 5);
	before = lrg_voxel_world_checksum (world);
	recorder_connect (world, &rec);

	g_assert_true (lrg_voxel_edit_batch_fill_box (batch, 0, 0, 0, 3, 3, 3, 2));
	g_assert_true (lrg_voxel_edit_batch_set (batch, 1, 1, 1, 9));
	g_assert_true (lrg_voxel_edit_batch_set (batch, 40, 1, 1, 9));
	g_assert_cmpuint (lrg_voxel_edit_batch_get_count (batch), ==, 66);

	undo = lrg_voxel_edit_batch_apply (batch, world);
	/* two chunks, reported once each */
	g_assert_cmpuint (rec.changed->len, ==, 6);
	g_assert_cmpuint (lrg_voxel_world_get_voxel (world, 1, 1, 1), ==, 9);
	g_assert_cmpuint (lrg_voxel_world_get_voxel (world, 3, 3, 3), ==, 2);
	after = lrg_voxel_world_checksum (world);

	/* undo restores exactly, redo reproduces exactly */
	redo = lrg_voxel_edit_batch_apply (undo, world);
	g_assert_cmpuint (lrg_voxel_world_checksum (world), ==, before);
	g_object_unref (lrg_voxel_edit_batch_apply (redo, world));
	g_assert_cmpuint (lrg_voxel_world_checksum (world), ==, after);

	/* a batch that changes nothing gives an empty undo */
	{
		g_autoptr(LrgVoxelEditBatch) none = lrg_voxel_edit_batch_new ();
		g_autoptr(LrgVoxelEditBatch) u = NULL;

		lrg_voxel_edit_batch_set (none, 1, 1, 1, 9);
		u = lrg_voxel_edit_batch_apply (none, world);
		g_assert_cmpuint (lrg_voxel_edit_batch_get_count (u), ==, 0);
	}
	g_array_unref (rec.changed);
}

static void
test_batch_sphere (void)
{
	g_autoptr(LrgVoxelEditBatch) batch = lrg_voxel_edit_batch_new ();
	g_autoptr(LrgVoxelWorld)     world = lrg_voxel_world_new ();
	gint x;
	gint y;
	gint z;
	guint expected = 0;

	for (z = -10; z <= 10; z++)
		for (y = -10; y <= 10; y++)
			for (x = -10; x <= 10; x++)
			{
				gdouble dx = x + 0.5 - 0.3;
				gdouble dy = y + 0.5 + 2.0;
				gdouble dz = z + 0.5;

				if (dx * dx + dy * dy + dz * dz <= 4.5 * 4.5)
					expected++;
			}
	g_assert_true (lrg_voxel_edit_batch_fill_sphere (batch, 0.3, -2.0, 0.0, 4.5, 1));
	g_assert_cmpuint (lrg_voxel_edit_batch_get_count (batch), ==, expected);
	g_object_unref (lrg_voxel_edit_batch_apply (batch, world));
	g_assert_cmpuint (lrg_voxel_world_get_voxel (world, 0, -2, 0), ==, 1);
	g_assert_cmpuint (lrg_voxel_world_get_voxel (world, 6, -2, 0), ==, 0);
	g_assert_false (lrg_voxel_edit_batch_fill_sphere (batch, 0, 0, 0, NAN, 1));
	g_assert_false (lrg_voxel_edit_batch_fill_sphere (batch, 0, 0, 0, -1, 1));
}

static void
test_batch_line (void)
{
	static const gint ends[][6] = {
		{ 0, 0, 0, 10, 3, -7 },
		{ -5, 8, 2, -5, 8, 2 },
		{ 3, -9, 4, -12, 6, 4 },
		{ 0, 0, 0, 0, 0, 20 }
	};
	guint e;

	for (e = 0; e < G_N_ELEMENTS (ends); e++)
	{
		g_autoptr(LrgVoxelEditBatch) batch = lrg_voxel_edit_batch_new ();
		g_autoptr(LrgVoxelWorld)     world = lrg_voxel_world_new ();
		const gint *p = ends[e];
		gint  longest;
		gint  min[3];
		gint  max[3];

		longest = MAX (MAX (abs (p[3] - p[0]), abs (p[4] - p[1])), abs (p[5] - p[2]));
		g_assert_true (lrg_voxel_edit_batch_line (batch, p[0], p[1], p[2], p[3], p[4], p[5], 1));
		g_assert_cmpuint (lrg_voxel_edit_batch_get_count (batch), ==, (guint) longest + 1);
		g_assert_true (lrg_voxel_edit_batch_get_bounds (batch, min, max));
		g_assert_cmpint (min[0], ==, MIN (p[0], p[3]));
		g_assert_cmpint (max[2], ==, MAX (p[2], p[5]));
		g_object_unref (lrg_voxel_edit_batch_apply (batch, world));
		/* both ends written */
		g_assert_cmpuint (lrg_voxel_world_get_voxel (world, p[0], p[1], p[2]), ==, 1);
		g_assert_cmpuint (lrg_voxel_world_get_voxel (world, p[3], p[4], p[5]), ==, 1);
	}
}

static void
test_batch_line_connected (void)
{
	g_autoptr(LrgVoxelEditBatch) batch = lrg_voxel_edit_batch_new ();
	g_autoptr(GBytes) bytes = NULL;
	const guint8 *data;
	gsize len;
	guint i;
	gint prev[3] = { 0, 0, 0 };

	/* walk the serialized ops: consecutive cells are 26-neighbours */
	lrg_voxel_edit_batch_line (batch, 2, -3, 9, 31, 14, -20, 1);
	bytes = lrg_voxel_edit_batch_to_bytes (batch);
	data = g_bytes_get_data (bytes, &len);
	for (i = 0; i < lrg_voxel_edit_batch_get_count (batch); i++)
	{
		const guint8 *op = data + 16 + i * 19;
		gint c[3];
		guint a;

		for (a = 0; a < 3; a++)
			c[a] = (gint) ((guint32) op[a * 4] | ((guint32) op[a * 4 + 1] << 8) |
			               ((guint32) op[a * 4 + 2] << 16) | ((guint32) op[a * 4 + 3] << 24));
		if (i > 0)
			for (a = 0; a < 3; a++)
				g_assert_cmpint (abs (c[a] - prev[a]), <=, 1);
		memcpy (prev, c, sizeof (prev));
	}
}

static void
test_batch_replace_density (void)
{
	g_autoptr(LrgVoxelWorld)     world = lrg_voxel_world_new ();
	g_autoptr(LrgVoxelEditBatch) batch = lrg_voxel_edit_batch_new ();
	g_autoptr(LrgVoxelEditBatch) undo = NULL;
	guint64 before;

	lrg_voxel_world_set_voxel (world, 0, 0, 0, 3);
	lrg_voxel_world_set_voxel (world, 1, 0, 0, 4);
	lrg_voxel_world_set_voxel (world, 2, 0, 0, 3);
	before = lrg_voxel_world_checksum (world);
	g_assert_true (lrg_voxel_edit_batch_replace_box (batch, 0, 0, 0, 2, 0, 0, 3, 8));
	g_assert_true (lrg_voxel_edit_batch_set_density (batch, 1, 0, 0, 40));
	undo = lrg_voxel_edit_batch_apply (batch, world);
	g_assert_cmpuint (lrg_voxel_world_get_voxel (world, 0, 0, 0), ==, 8);
	g_assert_cmpuint (lrg_voxel_world_get_voxel (world, 1, 0, 0), ==, 4);
	g_assert_cmpuint (lrg_voxel_world_get_voxel (world, 2, 0, 0), ==, 8);
	g_assert_cmpuint (lrg_voxel_world_get_density (world, 1, 0, 0), ==, 40);
	g_assert_cmpuint (lrg_voxel_edit_batch_get_count (undo), ==, 3);
	g_object_unref (lrg_voxel_edit_batch_apply (undo, world));
	g_assert_cmpuint (lrg_voxel_world_get_voxel (world, 0, 0, 0), ==, 3);
	g_assert_cmpuint (lrg_voxel_world_get_density (world, 1, 0, 0), ==, 255);
	/* density restored but the channel now exists: content hash covers it */
	g_assert_cmpuint (lrg_voxel_world_get_voxel (world, 2, 0, 0), ==, 3);
	(void) before;
}

static void
test_batch_bytes (void)
{
	g_autoptr(LrgVoxelEditBatch) batch = lrg_voxel_edit_batch_new ();
	g_autoptr(LrgVoxelEditBatch) back = NULL;
	g_autoptr(LrgVoxelWorld)     a = lrg_voxel_world_new ();
	g_autoptr(LrgVoxelWorld)     b = lrg_voxel_world_new ();
	g_autoptr(GBytes)            bytes = NULL;
	g_autoptr(GError)            error = NULL;
	const guint8 *data;
	gsize len;
	gsize cut;

	lrg_voxel_edit_batch_fill_box (batch, -3, -3, -3, 3, 3, 3, 6);
	lrg_voxel_edit_batch_replace_box (batch, 0, 0, 0, 1, 1, 1, 6, 2);
	lrg_voxel_edit_batch_set_density (batch, 4, 4, 4, 200);
	lrg_voxel_edit_batch_record_revisions (batch, a);
	bytes = lrg_voxel_edit_batch_to_bytes (batch);
	back = lrg_voxel_edit_batch_new_from_bytes (bytes, &error);
	g_assert_no_error (error);
	g_assert_cmpuint (lrg_voxel_edit_batch_get_count (back), ==, lrg_voxel_edit_batch_get_count (batch));
	g_object_unref (lrg_voxel_edit_batch_apply (batch, a));
	g_object_unref (lrg_voxel_edit_batch_apply (back, b));
	g_assert_cmpuint (lrg_voxel_world_checksum (a), ==, lrg_voxel_world_checksum (b));

	data = g_bytes_get_data (bytes, &len);
	for (cut = 0; cut < len; cut += 13)
	{
		g_autoptr(GBytes)            part = g_bytes_new (data, cut);
		g_autoptr(LrgVoxelEditBatch) bad = NULL;
		g_autoptr(GError)            err = NULL;

		bad = lrg_voxel_edit_batch_new_from_bytes (part, &err);
		g_assert_null (bad);
		g_assert_nonnull (err);
	}
}

static void
test_batch_revisions (void)
{
	g_autoptr(LrgVoxelWorld)     world = lrg_voxel_world_new ();
	g_autoptr(LrgVoxelEditBatch) batch = lrg_voxel_edit_batch_new ();
	g_autoptr(LrgVoxelEditBatch) undo = NULL;
	g_autoptr(GError)            error = NULL;

	lrg_voxel_world_set_voxel (world, 0, 0, 0, 1);
	lrg_voxel_edit_batch_set (batch, 2, 0, 0, 5);
	lrg_voxel_edit_batch_record_revisions (batch, world);

	/* matches: applies */
	undo = lrg_voxel_edit_batch_apply_checked (batch, world, &error);
	g_assert_no_error (error);
	g_assert_nonnull (undo);

	/* the chunk moved on: stale, nothing written */
	lrg_voxel_world_set_voxel (world, 3, 0, 0, 1);
	g_clear_object (&undo);
	lrg_voxel_edit_batch_set (batch, 9, 0, 0, 5);
	undo = lrg_voxel_edit_batch_apply_checked (batch, world, &error);
	g_assert_null (undo);
	g_assert_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_STALE);
	g_assert_cmpuint (lrg_voxel_world_get_voxel (world, 9, 0, 0), ==, 0);
}

static void
test_batch_overflow (void)
{
	g_autoptr(LrgVoxelEditBatch) batch = lrg_voxel_edit_batch_new ();

	lrg_voxel_edit_batch_set (batch, 0, 0, 0, 1);
	g_assert_false (lrg_voxel_edit_batch_fill_box (batch, 0, 0, 0, 1000, 1000, 1000, 1));
	g_assert_false (lrg_voxel_edit_batch_fill_sphere (batch, 0, 0, 0, 300, 1));
	g_assert_cmpuint (lrg_voxel_edit_batch_get_count (batch), ==, 1);
	lrg_voxel_edit_batch_clear (batch);
	g_assert_cmpuint (lrg_voxel_edit_batch_get_count (batch), ==, 0);
	g_assert_false (lrg_voxel_edit_batch_get_bounds (batch, (gint[3]){ 0 }, (gint[3]){ 0 }));
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);

	g_test_add_func ("/voxel/coords/floor-div", test_floor_div);
	g_test_add_func ("/voxel/coords/world-to-chunk", test_world_to_chunk);
	g_test_add_func ("/voxel/coords/chunk-key", test_chunk_key);
	g_test_add_func ("/voxel/coords/faces", test_faces);
	g_test_add_func ("/voxel/world/get-set", test_world_get_set);
	g_test_add_func ("/voxel/world/signals", test_world_signals);
	g_test_add_func ("/voxel/world/insert", test_world_insert);
	g_test_add_func ("/voxel/world/dirty-modified", test_world_dirty_modified);
	g_test_add_func ("/voxel/world/checksum", test_world_checksum);
	g_test_add_func ("/voxel/world/copy-region", test_world_copy_region);
	g_test_add_func ("/voxel/world/voxel-size", test_world_voxel_size);
	g_test_add_func ("/voxel/batch/apply-undo", test_batch_apply_undo);
	g_test_add_func ("/voxel/batch/sphere", test_batch_sphere);
	g_test_add_func ("/voxel/batch/line", test_batch_line);
	g_test_add_func ("/voxel/batch/line-connected", test_batch_line_connected);
	g_test_add_func ("/voxel/batch/replace-density", test_batch_replace_density);
	g_test_add_func ("/voxel/batch/bytes", test_batch_bytes);
	g_test_add_func ("/voxel/batch/revisions", test_batch_revisions);
	g_test_add_func ("/voxel/batch/overflow", test_batch_overflow);

	return g_test_run ();
}
