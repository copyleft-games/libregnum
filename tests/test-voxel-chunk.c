/* test-voxel-chunk.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgVoxelChunk: palette compression at every index width, the uniform
 * fast path, compaction, density and light channels, checksums, a
 * random-write fuzz against a dense reference array, and the byte
 * format (round trips and every kind of corruption).
 */

#include <string.h>
#include <libregnum.h>

/* fill_reference_chunk:
 * A chunk with @n distinct non-air ids scattered by a seeded stream,
 * mirrored into @ref. */
static LrgVoxelChunk *
fill_reference_chunk (guint     n,
                      guint32   seed,
                      guint16  *ref)
{
	g_autoptr(GRand) rand = g_rand_new_with_seed (seed);
	LrgVoxelChunk *chunk;
	guint i;

	chunk = lrg_voxel_chunk_new ();
	memset (ref, 0, sizeof (guint16) * LRG_VOXEL_CHUNK_VOLUME);
	for (i = 0; i < 6000; i++)
	{
		guint   x = (guint) g_rand_int_range (rand, 0, 32);
		guint   y = (guint) g_rand_int_range (rand, 0, 32);
		guint   z = (guint) g_rand_int_range (rand, 0, 32);
		guint16 id = (guint16) (1 + g_rand_int_range (rand, 0, (gint32) n));

		lrg_voxel_chunk_set (chunk, x, y, z, id);
		ref[lrg_voxel_chunk_index (x, y, z)] = id;
	}
	return chunk;
}

/* assert_matches:
 * Every voxel of @chunk equals @ref. */
static void
assert_matches (LrgVoxelChunk *chunk,
                const guint16 *ref)
{
	g_autofree guint16 *ids = g_new (guint16, LRG_VOXEL_CHUNK_VOLUME);
	guint x;
	guint y;
	guint z;

	lrg_voxel_chunk_copy_ids (chunk, ids);
	g_assert_cmpmem (ids, sizeof (guint16) * LRG_VOXEL_CHUNK_VOLUME,
	                 ref, sizeof (guint16) * LRG_VOXEL_CHUNK_VOLUME);
	/* spot-check the single-voxel path too */
	for (z = 0; z < 32; z += 7)
		for (y = 0; y < 32; y += 5)
			for (x = 0; x < 32; x += 3)
				g_assert_cmpuint (lrg_voxel_chunk_get (chunk, x, y, z), ==,
				                  ref[lrg_voxel_chunk_index (x, y, z)]);
}

static void
test_new_empty (void)
{
	g_autoptr(LrgVoxelChunk) chunk = lrg_voxel_chunk_new ();
	guint16 id = 99;

	g_assert_true (lrg_voxel_chunk_is_empty (chunk));
	g_assert_true (lrg_voxel_chunk_is_uniform (chunk, &id));
	g_assert_cmpuint (id, ==, LRG_VOXEL_AIR);
	g_assert_cmpuint (lrg_voxel_chunk_get_bits_per_voxel (chunk), ==, 0);
	g_assert_cmpuint (lrg_voxel_chunk_get_palette_size (chunk), ==, 1);
	g_assert_cmpuint (lrg_voxel_chunk_count_non_air (chunk), ==, 0);
	g_assert_false (lrg_voxel_chunk_has_density (chunk));
	g_assert_false (lrg_voxel_chunk_has_light (chunk));
	g_assert_cmpuint (lrg_voxel_chunk_get_memory_size (chunk), <, 1024);
}

static void
test_index (void)
{
	g_assert_cmpuint (lrg_voxel_chunk_index (0, 0, 0), ==, 0);
	g_assert_cmpuint (lrg_voxel_chunk_index (1, 0, 0), ==, 1);
	g_assert_cmpuint (lrg_voxel_chunk_index (0, 1, 0), ==, 32);
	g_assert_cmpuint (lrg_voxel_chunk_index (0, 0, 1), ==, 1024);
	g_assert_cmpuint (lrg_voxel_chunk_index (31, 31, 31), ==, LRG_VOXEL_CHUNK_VOLUME - 1);
}

static void
test_uniform (void)
{
	g_autoptr(LrgVoxelChunk) chunk = lrg_voxel_chunk_new_uniform (7);
	guint16 id = 0;

	g_assert_true (lrg_voxel_chunk_is_uniform (chunk, &id));
	g_assert_cmpuint (id, ==, 7);
	g_assert_cmpuint (lrg_voxel_chunk_count_non_air (chunk), ==, LRG_VOXEL_CHUNK_VOLUME);
	g_assert_cmpuint (lrg_voxel_chunk_count_id (chunk, 7), ==, LRG_VOXEL_CHUNK_VOLUME);
	g_assert_cmpuint (lrg_voxel_chunk_get (chunk, 31, 0, 12), ==, 7);

	/* one different voxel leaves the uniform form, restoring it returns */
	g_assert_cmpuint (lrg_voxel_chunk_set (chunk, 3, 4, 5, 2), ==, 7);
	g_assert_false (lrg_voxel_chunk_is_uniform (chunk, NULL));
	g_assert_cmpuint (lrg_voxel_chunk_get_bits_per_voxel (chunk), ==, 1);
	g_assert_cmpuint (lrg_voxel_chunk_count_id (chunk, 2), ==, 1);
	lrg_voxel_chunk_set (chunk, 3, 4, 5, 7);
	g_assert_true (lrg_voxel_chunk_is_uniform (chunk, NULL));
	g_assert_cmpuint (lrg_voxel_chunk_get_bits_per_voxel (chunk), ==, 0);

	lrg_voxel_chunk_fill (chunk, LRG_VOXEL_AIR);
	g_assert_true (lrg_voxel_chunk_is_empty (chunk));
}

static void
test_widths (void)
{
	g_autoptr(LrgVoxelChunk) chunk = lrg_voxel_chunk_new ();
	g_autofree guint16 *ref = g_new0 (guint16, LRG_VOXEL_CHUNK_VOLUME);
	guint n;

	/*
	 * Writing distinct ids one by one: the palette (air + n ids) crosses
	 * 2, 4, 16 and 256 entries, so the width goes 1, 2, 4, 8, 16.
	 */
	for (n = 1; n <= 300; n++)
	{
		guint i = n * 97 % LRG_VOXEL_CHUNK_VOLUME;
		guint x = i % 32;
		guint y = (i / 32) % 32;
		guint z = i / 1024;
		guint expected;

		lrg_voxel_chunk_set (chunk, x, y, z, (guint16) (1000 + n));
		ref[i] = (guint16) (1000 + n);
		if (n + 1 <= 2)
			expected = 1;
		else if (n + 1 <= 4)
			expected = 2;
		else if (n + 1 <= 16)
			expected = 4;
		else if (n + 1 <= 256)
			expected = 8;
		else
			expected = 16;
		g_assert_cmpuint (lrg_voxel_chunk_get_bits_per_voxel (chunk), ==, expected);
		g_assert_cmpuint (lrg_voxel_chunk_get_palette_size (chunk), ==, n + 1);
	}
	assert_matches (chunk, ref);
	g_assert_cmpuint (lrg_voxel_chunk_count_non_air (chunk), ==, 300);
}

static void
test_compact (void)
{
	g_autoptr(LrgVoxelChunk) chunk = NULL;
	g_autofree guint16 *ref = g_new (guint16, LRG_VOXEL_CHUNK_VOLUME);
	guint64 before;
	guint i;

	chunk = fill_reference_chunk (40, 11, ref);
	g_assert_cmpuint (lrg_voxel_chunk_get_bits_per_voxel (chunk), ==, 8);

	/* overwrite everything but two ids, then compact */
	for (i = 0; i < LRG_VOXEL_CHUNK_VOLUME; i++)
	{
		guint16 id = (i % 3 == 0) ? 5 : LRG_VOXEL_AIR;

		lrg_voxel_chunk_set (chunk, i % 32, (i / 32) % 32, i / 1024, id);
		ref[i] = id;
	}
	before = lrg_voxel_chunk_checksum (chunk);
	lrg_voxel_chunk_compact (chunk);
	g_assert_cmpuint (lrg_voxel_chunk_get_bits_per_voxel (chunk), ==, 1);
	g_assert_cmpuint (lrg_voxel_chunk_get_palette_size (chunk), ==, 2);
	g_assert_cmpuint (lrg_voxel_chunk_checksum (chunk), ==, before);
	assert_matches (chunk, ref);
}

static void
test_fuzz_reference (void)
{
	g_autoptr(GRand) rand = g_rand_new_with_seed (0xc0ffee);
	g_autoptr(LrgVoxelChunk) chunk = lrg_voxel_chunk_new ();
	g_autoptr(LrgVoxelChunk) rebuilt = lrg_voxel_chunk_new ();
	g_autofree guint16 *ref = g_new0 (guint16, LRG_VOXEL_CHUNK_VOLUME);
	guint round;

	/*
	 * Alternate phases of few and many ids so the palette grows, frees
	 * slots, reuses them and crosses widths both ways.
	 */
	for (round = 0; round < 8; round++)
	{
		gint  span = (round % 2 == 0) ? 3 : 600;
		guint i;

		for (i = 0; i < 12000; i++)
		{
			guint   x = (guint) g_rand_int_range (rand, 0, 32);
			guint   y = (guint) g_rand_int_range (rand, 0, 32);
			guint   z = (guint) g_rand_int_range (rand, 0, 32);
			guint16 id = (guint16) g_rand_int_range (rand, 0, span);
			guint16 prev;

			prev = lrg_voxel_chunk_set (chunk, x, y, z, id);
			g_assert_cmpuint (prev, ==, ref[lrg_voxel_chunk_index (x, y, z)]);
			ref[lrg_voxel_chunk_index (x, y, z)] = id;
		}
		assert_matches (chunk, ref);
		if (round % 3 == 2)
			lrg_voxel_chunk_compact (chunk);
	}

	/* counts and a layout-independent checksum */
	{
		guint i;
		guint non_air = 0;
		guint ones = 0;

		for (i = 0; i < LRG_VOXEL_CHUNK_VOLUME; i++)
		{
			if (ref[i] != LRG_VOXEL_AIR)
				non_air++;
			if (ref[i] == 1)
				ones++;
		}
		g_assert_cmpuint (lrg_voxel_chunk_count_non_air (chunk), ==, non_air);
		g_assert_cmpuint (lrg_voxel_chunk_count_id (chunk, 1), ==, ones);
	}
	lrg_voxel_chunk_set_ids (rebuilt, ref);
	g_assert_cmpuint (lrg_voxel_chunk_checksum (rebuilt), ==, lrg_voxel_chunk_checksum (chunk));
	g_assert_true (lrg_voxel_chunk_equal (rebuilt, chunk));
}

static void
test_set_ids (void)
{
	g_autoptr(LrgVoxelChunk) chunk = lrg_voxel_chunk_new ();
	g_autofree guint16 *ids = g_new (guint16, LRG_VOXEL_CHUNK_VOLUME);
	guint i;

	for (i = 0; i < LRG_VOXEL_CHUNK_VOLUME; i++)
		ids[i] = (guint16) ((i / 1024 < 10) ? 3 : (i / 1024 < 20) ? 9 : 0);
	lrg_voxel_chunk_set_ids (chunk, ids);
	g_assert_cmpuint (lrg_voxel_chunk_get_palette_size (chunk), ==, 3);
	g_assert_cmpuint (lrg_voxel_chunk_get_bits_per_voxel (chunk), ==, 2);
	assert_matches (chunk, ids);
	g_assert_cmpuint (lrg_voxel_chunk_count_non_air (chunk), ==, 20 * 1024);

	/* all one id becomes uniform */
	for (i = 0; i < LRG_VOXEL_CHUNK_VOLUME; i++)
		ids[i] = 4;
	lrg_voxel_chunk_set_ids (chunk, ids);
	g_assert_true (lrg_voxel_chunk_is_uniform (chunk, NULL));
}

static void
test_out_of_range (void)
{
	g_autoptr(LrgVoxelChunk) chunk = lrg_voxel_chunk_new ();
	guint64 rev = lrg_voxel_chunk_get_revision (chunk);

	g_assert_cmpuint (lrg_voxel_chunk_set (chunk, 32, 0, 0, 5), ==, LRG_VOXEL_AIR);
	g_assert_cmpuint (lrg_voxel_chunk_set (chunk, 0, 99, 0, 5), ==, LRG_VOXEL_AIR);
	g_assert_cmpuint (lrg_voxel_chunk_get (chunk, 0, 0, 32), ==, LRG_VOXEL_AIR);
	g_assert_true (lrg_voxel_chunk_is_empty (chunk));
	g_assert_cmpuint (lrg_voxel_chunk_get_revision (chunk), ==, rev);
	/* writing the same id again does not bump the revision */
	lrg_voxel_chunk_set (chunk, 1, 1, 1, 2);
	rev = lrg_voxel_chunk_get_revision (chunk);
	lrg_voxel_chunk_set (chunk, 1, 1, 1, 2);
	g_assert_cmpuint (lrg_voxel_chunk_get_revision (chunk), ==, rev);
}

static void
test_density (void)
{
	g_autoptr(LrgVoxelChunk) chunk = lrg_voxel_chunk_new ();
	guint64 rev;

	lrg_voxel_chunk_set (chunk, 2, 2, 2, 1);
	g_assert_cmpuint (lrg_voxel_chunk_get_density (chunk, 2, 2, 2), ==, 255);
	g_assert_cmpuint (lrg_voxel_chunk_get_density (chunk, 3, 2, 2), ==, 0);
	g_assert_false (lrg_voxel_chunk_has_density (chunk));

	rev = lrg_voxel_chunk_get_revision (chunk);
	lrg_voxel_chunk_set_density (chunk, 3, 2, 2, 100);
	g_assert_true (lrg_voxel_chunk_has_density (chunk));
	g_assert_cmpuint (lrg_voxel_chunk_get_revision (chunk), >, rev);
	/* the channel starts from the ids */
	g_assert_cmpuint (lrg_voxel_chunk_get_density (chunk, 2, 2, 2), ==, 255);
	g_assert_cmpuint (lrg_voxel_chunk_get_density (chunk, 3, 2, 2), ==, 100);
	g_assert_cmpuint (lrg_voxel_chunk_get_density (chunk, 40, 2, 2), ==, 0);

	lrg_voxel_chunk_drop_density (chunk);
	g_assert_false (lrg_voxel_chunk_has_density (chunk));
	g_assert_cmpuint (lrg_voxel_chunk_get_density (chunk, 3, 2, 2), ==, 0);
}

static void
test_light (void)
{
	g_autoptr(LrgVoxelChunk) chunk = lrg_voxel_chunk_new ();
	guint64 rev = lrg_voxel_chunk_get_revision (chunk);
	guint8 *data;

	g_assert_cmpuint (lrg_voxel_chunk_get_light (chunk, 0, 0, 0), ==, 0);
	lrg_voxel_chunk_set_light (chunk, 1, 2, 3, 0xf7);
	g_assert_true (lrg_voxel_chunk_has_light (chunk));
	g_assert_cmpuint (lrg_voxel_chunk_get_light (chunk, 1, 2, 3), ==, 0xf7);
	g_assert_cmpuint (lrg_voxel_chunk_get_revision (chunk), ==, rev);
	data = lrg_voxel_chunk_get_light_data (chunk);
	g_assert_cmpuint (data[lrg_voxel_chunk_index (1, 2, 3)], ==, 0xf7);
	data[0] = 0x31;
	g_assert_cmpuint (lrg_voxel_chunk_get_light (chunk, 0, 0, 0), ==, 0x31);
	lrg_voxel_chunk_drop_light (chunk);
	g_assert_false (lrg_voxel_chunk_has_light (chunk));
}

/* roundtrip:
 * Serializes and restores @chunk, checking equality. */
static void
roundtrip (LrgVoxelChunk *chunk,
           gboolean       light)
{
	g_autoptr(GBytes)        bytes = lrg_voxel_chunk_to_bytes (chunk, light);
	g_autoptr(LrgVoxelChunk) back = NULL;
	g_autoptr(GError)        error = NULL;

	back = lrg_voxel_chunk_new_from_bytes (bytes, &error);
	g_assert_no_error (error);
	g_assert_nonnull (back);
	g_assert_true (lrg_voxel_chunk_equal (chunk, back));
	g_assert_cmpuint (lrg_voxel_chunk_checksum (chunk), ==, lrg_voxel_chunk_checksum (back));
	g_assert_cmpint (lrg_voxel_chunk_has_density (chunk), ==, lrg_voxel_chunk_has_density (back));
	g_assert_cmpint (light && lrg_voxel_chunk_has_light (chunk), ==, lrg_voxel_chunk_has_light (back));
	if (lrg_voxel_chunk_has_light (back))
		g_assert_cmpmem (lrg_voxel_chunk_get_light_data (chunk), LRG_VOXEL_CHUNK_VOLUME,
		                 lrg_voxel_chunk_get_light_data (back), LRG_VOXEL_CHUNK_VOLUME);
}

static void
test_bytes_roundtrip (void)
{
	g_autofree guint16 *ref = g_new (guint16, LRG_VOXEL_CHUNK_VOLUME);
	g_autoptr(LrgVoxelChunk) empty = lrg_voxel_chunk_new ();
	g_autoptr(LrgVoxelChunk) uniform = lrg_voxel_chunk_new_uniform (4000);
	g_autoptr(LrgVoxelChunk) few = fill_reference_chunk (3, 1, ref);
	g_autoptr(LrgVoxelChunk) many = fill_reference_chunk (1000, 2, ref);
	g_autoptr(LrgVoxelChunk) dense = fill_reference_chunk (20, 3, ref);

	lrg_voxel_chunk_set_density (dense, 4, 4, 4, 77);
	lrg_voxel_chunk_set_light (dense, 4, 4, 5, 0x9a);
	roundtrip (empty, FALSE);
	roundtrip (uniform, FALSE);
	roundtrip (few, FALSE);
	roundtrip (many, TRUE);
	roundtrip (dense, FALSE);
	roundtrip (dense, TRUE);
	g_assert_cmpuint (lrg_voxel_chunk_get_bits_per_voxel (many), ==, 16);
}

/* expect_error:
 * Restoring @data fails with @code. */
static void
expect_error (const guint8 *data,
              gsize         len,
              gint          code)
{
	g_autoptr(GBytes)        bytes = g_bytes_new (data, len);
	g_autoptr(LrgVoxelChunk) chunk = NULL;
	g_autoptr(GError)        error = NULL;

	chunk = lrg_voxel_chunk_new_from_bytes (bytes, &error);
	g_assert_null (chunk);
	g_assert_error (error, LRG_VOXEL_ERROR, code);
}

static void
test_bytes_corrupt (void)
{
	g_autofree guint16 *ref = g_new (guint16, LRG_VOXEL_CHUNK_VOLUME);
	g_autoptr(LrgVoxelChunk) chunk = fill_reference_chunk (5, 9, ref);
	g_autoptr(GBytes) bytes = NULL;
	g_autofree guint8 *copy = NULL;
	const guint8 *data;
	gsize len;
	gsize cut;

	lrg_voxel_chunk_set_density (chunk, 0, 0, 0, 1);
	bytes = lrg_voxel_chunk_to_bytes (chunk, FALSE);
	data = g_bytes_get_data (bytes, &len);
	copy = g_memdup2 (data, len);

	/* every truncation fails cleanly */
	for (cut = 0; cut < len; cut += (cut < 64) ? 1 : 997)
		expect_error (data, cut, LRG_VOXEL_ERROR_CORRUPT);
	/* trailing garbage */
	{
		g_autofree guint8 *longer = g_malloc0 (len + 1);

		memcpy (longer, data, len);
		expect_error (longer, len + 1, LRG_VOXEL_ERROR_CORRUPT);
	}
	/* magic, version, flags */
	copy[0] = 'X';
	expect_error (copy, len, LRG_VOXEL_ERROR_CORRUPT);
	copy[0] = data[0];
	copy[4] = 99;
	expect_error (copy, len, LRG_VOXEL_ERROR_VERSION);
	copy[4] = data[4];
	copy[5] |= 0x80;
	expect_error (copy, len, LRG_VOXEL_ERROR_CORRUPT);
	copy[5] = data[5];
	/* duplicate palette id: palette starts at byte 12 */
	copy[14] = copy[12];
	copy[15] = copy[13];
	expect_error (copy, len, LRG_VOXEL_ERROR_CORRUPT);
	memcpy (copy, data, len);
	/* an index outside the palette (6 entries, 4-bit indices: 15 is out) */
	{
		guint32 count = (guint32) copy[8] | ((guint32) copy[9] << 8);
		gsize   words = 8 + 4 + count * 2 + 4;

		g_assert_cmpuint (count, ==, 6);
		copy[words] = 0xff;
		expect_error (copy, len, LRG_VOXEL_ERROR_CORRUPT);
	}
}

static void
test_checksum_layout (void)
{
	g_autoptr(LrgVoxelChunk) a = lrg_voxel_chunk_new ();
	g_autoptr(LrgVoxelChunk) b = lrg_voxel_chunk_new ();
	guint i;

	/* the same content written in opposite orders and through free slots */
	for (i = 0; i < 100; i++)
		lrg_voxel_chunk_set (a, i % 32, i / 32, 0, (guint16) (i % 7 + 1));
	lrg_voxel_chunk_set (b, 0, 0, 5, 99);
	for (i = 100; i > 0; i--)
		lrg_voxel_chunk_set (b, (i - 1) % 32, (i - 1) / 32, 0, (guint16) ((i - 1) % 7 + 1));
	lrg_voxel_chunk_set (b, 0, 0, 5, 0);
	g_assert_cmpuint (lrg_voxel_chunk_checksum (a), ==, lrg_voxel_chunk_checksum (b));
	g_assert_true (lrg_voxel_chunk_equal (a, b));
	lrg_voxel_chunk_set (b, 0, 0, 5, 1);
	g_assert_cmpuint (lrg_voxel_chunk_checksum (a), !=, lrg_voxel_chunk_checksum (b));
	g_assert_false (lrg_voxel_chunk_equal (a, b));
}

static void
test_copy (void)
{
	g_autofree guint16 *ref = g_new (guint16, LRG_VOXEL_CHUNK_VOLUME);
	g_autoptr(LrgVoxelChunk) chunk = fill_reference_chunk (100, 5, ref);
	g_autoptr(LrgVoxelChunk) copy = NULL;

	lrg_voxel_chunk_set_density (chunk, 1, 1, 1, 12);
	copy = lrg_voxel_chunk_copy (chunk);
	g_assert_true (lrg_voxel_chunk_equal (chunk, copy));
	g_assert_cmpuint (lrg_voxel_chunk_get_revision (copy), ==, 0);
	lrg_voxel_chunk_set (copy, 0, 0, 0, 12345);
	g_assert_false (lrg_voxel_chunk_equal (chunk, copy));
	assert_matches (chunk, ref);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);

	g_test_add_func ("/voxel/chunk/new-empty", test_new_empty);
	g_test_add_func ("/voxel/chunk/index", test_index);
	g_test_add_func ("/voxel/chunk/uniform", test_uniform);
	g_test_add_func ("/voxel/chunk/widths", test_widths);
	g_test_add_func ("/voxel/chunk/compact", test_compact);
	g_test_add_func ("/voxel/chunk/fuzz-reference", test_fuzz_reference);
	g_test_add_func ("/voxel/chunk/set-ids", test_set_ids);
	g_test_add_func ("/voxel/chunk/out-of-range", test_out_of_range);
	g_test_add_func ("/voxel/chunk/density", test_density);
	g_test_add_func ("/voxel/chunk/light", test_light);
	g_test_add_func ("/voxel/chunk/bytes-roundtrip", test_bytes_roundtrip);
	g_test_add_func ("/voxel/chunk/bytes-corrupt", test_bytes_corrupt);
	g_test_add_func ("/voxel/chunk/checksum-layout", test_checksum_layout);
	g_test_add_func ("/voxel/chunk/copy", test_copy);

	return g_test_run ();
}
