/* test-voxel-block-state.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Per-voxel block state (0.19):
 *
 * - chunks: set_full / set_state / get_state, the reset that set()
 *   does, air never carrying a state, the state layer allocated lazily
 *   and freed again (uniform chunks stay uniform), revisions, copies,
 *   compaction, fill / set_ids dropping states, bulk copy / set, equal
 *   and checksum (unchanged for chunks without states), remap_ids;
 * - bytes: stateless chunks still write version 1, stateful ones
 *   version 2 for every palette width; a version 1 blob crafted as 0.18
 *   wrote it loads with every state 0; corrupt state sections fail;
 * - worlds: set_voxel_full / set_state / get_state, modified and dirty
 *   marks and chunk-changed for a state-only change, the
 *   voxel-state-changed signal, rollback through LrgSimStateful;
 * - edit batches: state writes, undo restoring states clobbered by id
 *   writes, version 1 / 2 bytes, a round trip through bytes, and the
 *   stale-revision check seeing a state-only change;
 * - registry variants: set / get / remove, YAML (forward references,
 *   errors), to_data round trip, copy and checksum;
 * - meshing: a furnace whose "lit" state draws the face colour of its
 *   variant, re-meshed after a state-only change.
 */

#include <math.h>
#include <string.h>
#include <libregnum.h>

/* ==========================================================================
 * Chunks
 * ========================================================================== */

static void
test_chunk_basics (void)
{
	g_autoptr(LrgVoxelChunk) chunk = lrg_voxel_chunk_new ();
	gsize    bare;
	guint64  rev;
	guint16  id;

	/* nothing has a state; a new chunk stores none */
	bare = lrg_voxel_chunk_get_memory_size (chunk);
	g_assert_false (lrg_voxel_chunk_has_state (chunk));
	g_assert_cmpuint (lrg_voxel_chunk_get_state (chunk, 1, 2, 3), ==, 0);

	/* air ignores a state */
	g_assert_cmpuint (lrg_voxel_chunk_set_state (chunk, 1, 2, 3, 7), ==, 0);
	g_assert_false (lrg_voxel_chunk_has_state (chunk));
	lrg_voxel_chunk_set_full (chunk, 1, 2, 3, LRG_VOXEL_AIR, 9);
	g_assert_cmpuint (lrg_voxel_chunk_get_state (chunk, 1, 2, 3), ==, 0);
	g_assert_false (lrg_voxel_chunk_has_state (chunk));

	/* id and state at once */
	rev = lrg_voxel_chunk_get_revision (chunk);
	g_assert_cmpuint (lrg_voxel_chunk_set_full (chunk, 1, 2, 3, 5, 2), ==, LRG_VOXEL_AIR);
	g_assert_cmpuint (lrg_voxel_chunk_get (chunk, 1, 2, 3), ==, 5);
	g_assert_cmpuint (lrg_voxel_chunk_get_state (chunk, 1, 2, 3), ==, 2);
	g_assert_true (lrg_voxel_chunk_has_state (chunk));
	g_assert_cmpuint (lrg_voxel_chunk_get_revision (chunk), >, rev);

	/* the same write changes nothing */
	rev = lrg_voxel_chunk_get_revision (chunk);
	lrg_voxel_chunk_set_full (chunk, 1, 2, 3, 5, 2);
	g_assert_cmpuint (lrg_voxel_chunk_get_revision (chunk), ==, rev);

	/* a state-only change bumps the revision */
	g_assert_cmpuint (lrg_voxel_chunk_set_state (chunk, 1, 2, 3, 3), ==, 2);
	g_assert_cmpuint (lrg_voxel_chunk_get_revision (chunk), >, rev);
	g_assert_cmpuint (lrg_voxel_chunk_get (chunk, 1, 2, 3), ==, 5);

	/* set() with the id already there resets the state */
	rev = lrg_voxel_chunk_get_revision (chunk);
	g_assert_cmpuint (lrg_voxel_chunk_set (chunk, 1, 2, 3, 5), ==, 5);
	g_assert_cmpuint (lrg_voxel_chunk_get_state (chunk, 1, 2, 3), ==, 0);
	g_assert_cmpuint (lrg_voxel_chunk_get_revision (chunk), >, rev);
	/* ... and the layer went away with the last state */
	g_assert_false (lrg_voxel_chunk_has_state (chunk));

	/* writing air clears a state */
	lrg_voxel_chunk_set_full (chunk, 4, 4, 4, 6, 1);
	g_assert_true (lrg_voxel_chunk_has_state (chunk));
	lrg_voxel_chunk_set (chunk, 4, 4, 4, LRG_VOXEL_AIR);
	g_assert_false (lrg_voxel_chunk_has_state (chunk));

	/* out of range */
	g_assert_cmpuint (lrg_voxel_chunk_get_state (chunk, 32, 0, 0), ==, 0);
	g_assert_cmpuint (lrg_voxel_chunk_set_state (chunk, 0, 32, 0, 4), ==, 0);
	g_assert_cmpuint (lrg_voxel_chunk_set_full (chunk, 0, 0, 32, 4, 4), ==, LRG_VOXEL_AIR);

	/* back to where it started: one id 5 voxel, no state storage */
	lrg_voxel_chunk_set (chunk, 1, 2, 3, LRG_VOXEL_AIR);
	g_assert_true (lrg_voxel_chunk_is_uniform (chunk, &id));
	g_assert_cmpuint (id, ==, LRG_VOXEL_AIR);
	g_assert_cmpuint (lrg_voxel_chunk_get_memory_size (chunk), <=, bare);
}

static void
test_chunk_uniform_and_storage (void)
{
	g_autoptr(LrgVoxelChunk) chunk = lrg_voxel_chunk_new_uniform (3);
	gsize   bare = lrg_voxel_chunk_get_memory_size (chunk);
	guint16 id;
	guint   x;
	guint   y;
	guint   z;

	/* a few states cost a narrow layer, far below a dense array */
	lrg_voxel_chunk_set_state (chunk, 0, 0, 0, 1);
	lrg_voxel_chunk_set_state (chunk, 31, 31, 31, 2);
	g_assert_true (lrg_voxel_chunk_is_uniform (chunk, &id));   /* the ids are */
	g_assert_cmpuint (id, ==, 3);
	g_assert_cmpuint (lrg_voxel_chunk_get_memory_size (chunk), <, bare + 16384);
	g_assert_cmpuint (lrg_voxel_chunk_get_memory_size (chunk), >, bare);

	/* every voxel the same state: the layer is uniform and tiny */
	for (z = 0; z < 32; z++)
		for (y = 0; y < 32; y++)
			for (x = 0; x < 32; x++)
				lrg_voxel_chunk_set_state (chunk, x, y, z, 4);
	g_assert_cmpuint (lrg_voxel_chunk_get_memory_size (chunk), <, bare + 512);
	g_assert_cmpuint (lrg_voxel_chunk_get_state (chunk, 17, 3, 9), ==, 4);

	/* every state back to 0: nothing left */
	for (z = 0; z < 32; z++)
		for (y = 0; y < 32; y++)
			for (x = 0; x < 32; x++)
				lrg_voxel_chunk_set_state (chunk, x, y, z, 0);
	g_assert_false (lrg_voxel_chunk_has_state (chunk));
	g_assert_cmpuint (lrg_voxel_chunk_get_memory_size (chunk), ==, bare);
}

static void
test_chunk_copy_compact_bulk (void)
{
	g_autoptr(LrgVoxelChunk) chunk = lrg_voxel_chunk_new ();
	g_autoptr(LrgVoxelChunk) copy = NULL;
	g_autoptr(LrgVoxelChunk) plain = NULL;
	g_autofree guint16 *ids = g_new0 (guint16, LRG_VOXEL_CHUNK_VOLUME);
	g_autofree guint16 *states = g_new0 (guint16, LRG_VOXEL_CHUNK_VOLUME);
	g_autofree guint16 *back = g_new0 (guint16, LRG_VOXEL_CHUNK_VOLUME);
	guint64 rev;
	guint   i;

	/* ids: the lower half stone (1), states: a pattern on the stone */
	for (i = 0; i < LRG_VOXEL_CHUNK_VOLUME; i++)
	{
		ids[i] = (i < LRG_VOXEL_CHUNK_VOLUME / 2) ? 1 : 0;
		states[i] = (guint16) (i % 5);
	}
	lrg_voxel_chunk_set_ids (chunk, ids);
	lrg_voxel_chunk_set_states (chunk, states);
	lrg_voxel_chunk_copy_states (chunk, back);
	for (i = 0; i < LRG_VOXEL_CHUNK_VOLUME; i++)
		g_assert_cmpuint (back[i], ==, (ids[i] != 0) ? states[i] : 0);   /* none on air */

	/* the same states again: no revision bump */
	rev = lrg_voxel_chunk_get_revision (chunk);
	lrg_voxel_chunk_set_states (chunk, states);
	g_assert_cmpuint (lrg_voxel_chunk_get_revision (chunk), ==, rev);

	/* copies carry states; equal sees them */
	copy = lrg_voxel_chunk_copy (chunk);
	g_assert_true (lrg_voxel_chunk_equal (chunk, copy));
	g_assert_cmpuint (lrg_voxel_chunk_checksum (chunk), ==, lrg_voxel_chunk_checksum (copy));
	lrg_voxel_chunk_set_state (copy, 0, 0, 0, 9);
	g_assert_false (lrg_voxel_chunk_equal (chunk, copy));
	g_assert_cmpuint (lrg_voxel_chunk_checksum (chunk), !=, lrg_voxel_chunk_checksum (copy));

	/* a chunk without states hashes as before: the ids alone */
	plain = lrg_voxel_chunk_new ();
	lrg_voxel_chunk_set_ids (plain, ids);
	g_assert_false (lrg_voxel_chunk_equal (chunk, plain));
	g_assert_cmpuint (lrg_voxel_chunk_checksum (chunk), !=, lrg_voxel_chunk_checksum (plain));
	lrg_voxel_chunk_set_states (chunk, NULL);
	g_assert_false (lrg_voxel_chunk_has_state (chunk));
	g_assert_true (lrg_voxel_chunk_equal (chunk, plain));
	g_assert_cmpuint (lrg_voxel_chunk_checksum (chunk), ==, lrg_voxel_chunk_checksum (plain));

	/* compact keeps the content, states included */
	lrg_voxel_chunk_set_states (chunk, states);
	for (i = 0; i < 300; i++)
		lrg_voxel_chunk_set_full (chunk, i % 32, 0, (i / 32) % 32, (guint16) (10 + i), 7);
	for (i = 0; i < 300; i++)
		lrg_voxel_chunk_set_full (chunk, i % 32, 0, (i / 32) % 32, 1, (guint16) (i % 3));
	g_clear_object (&copy);
	copy = lrg_voxel_chunk_copy (chunk);
	lrg_voxel_chunk_compact (chunk);
	g_assert_true (lrg_voxel_chunk_equal (chunk, copy));
	g_assert_cmpuint (lrg_voxel_chunk_get_bits_per_voxel (chunk), ==, 1);

	/* fill and set_ids forget every state */
	lrg_voxel_chunk_set_ids (copy, ids);
	g_assert_false (lrg_voxel_chunk_has_state (copy));
	lrg_voxel_chunk_fill (chunk, 2);
	g_assert_false (lrg_voxel_chunk_has_state (chunk));
}

static void
test_chunk_remap (void)
{
	g_autoptr(LrgVoxelChunk) chunk = lrg_voxel_chunk_new ();
	const guint16 map[4] = { 0, 3, 0, 1 };   /* 1 -> 3, 2 -> air, 3 -> 1 */
	guint64 rev;

	lrg_voxel_chunk_set_full (chunk, 0, 0, 0, 1, 5);
	lrg_voxel_chunk_set_full (chunk, 1, 0, 0, 2, 6);
	lrg_voxel_chunk_set_full (chunk, 2, 0, 0, 3, 7);
	lrg_voxel_chunk_set (chunk, 3, 0, 0, 9);   /* outside the map: kept */

	rev = lrg_voxel_chunk_get_revision (chunk);
	g_assert_true (lrg_voxel_chunk_remap_ids (chunk, map, G_N_ELEMENTS (map)));
	g_assert_cmpuint (lrg_voxel_chunk_get_revision (chunk), >, rev);
	g_assert_cmpuint (lrg_voxel_chunk_get (chunk, 0, 0, 0), ==, 3);
	g_assert_cmpuint (lrg_voxel_chunk_get_state (chunk, 0, 0, 0), ==, 5);
	g_assert_cmpuint (lrg_voxel_chunk_get (chunk, 1, 0, 0), ==, LRG_VOXEL_AIR);
	g_assert_cmpuint (lrg_voxel_chunk_get_state (chunk, 1, 0, 0), ==, 0);
	g_assert_cmpuint (lrg_voxel_chunk_get (chunk, 2, 0, 0), ==, 1);
	g_assert_cmpuint (lrg_voxel_chunk_get_state (chunk, 2, 0, 0), ==, 7);
	g_assert_cmpuint (lrg_voxel_chunk_get (chunk, 3, 0, 0), ==, 9);
	g_assert_cmpuint (lrg_voxel_chunk_count_non_air (chunk), ==, 3);

	/* the identity changes nothing */
	{
		const guint16 same[4] = { 0, 1, 2, 3 };

		rev = lrg_voxel_chunk_get_revision (chunk);
		g_assert_false (lrg_voxel_chunk_remap_ids (chunk, same, 4));
		g_assert_cmpuint (lrg_voxel_chunk_get_revision (chunk), ==, rev);
	}
}

/* ==========================================================================
 * Bytes
 * ========================================================================== */

/* roundtrip:
 * Serializes @chunk, checks the version byte and that it loads back
 * equal. */
static void
roundtrip (LrgVoxelChunk *chunk,
           guint          version)
{
	g_autoptr(GBytes)        bytes = lrg_voxel_chunk_to_bytes (chunk, TRUE);
	g_autoptr(LrgVoxelChunk) back = NULL;
	g_autoptr(GError)        error = NULL;
	const guint8            *d = g_bytes_get_data (bytes, NULL);

	g_assert_cmpuint (d[4], ==, version);
	back = lrg_voxel_chunk_new_from_bytes (bytes, &error);
	g_assert_no_error (error);
	g_assert_true (lrg_voxel_chunk_equal (chunk, back));
	g_assert_cmpuint (lrg_voxel_chunk_checksum (chunk), ==, lrg_voxel_chunk_checksum (back));
	g_assert_cmpuint (lrg_voxel_chunk_has_state (chunk), ==, lrg_voxel_chunk_has_state (back));
	g_assert_cmpuint (lrg_voxel_chunk_get_revision (back), ==, 0);
}

static void
test_bytes_roundtrip (void)
{
	static const guint value_counts[] = { 1, 2, 3, 9, 200, 1000 };
	guint k;

	for (k = 0; k < G_N_ELEMENTS (value_counts); k++)
	{
		g_autoptr(LrgVoxelChunk) chunk = lrg_voxel_chunk_new ();
		guint i;

		/* stone everywhere below y 20, a density channel and some light */
		for (i = 0; i < LRG_VOXEL_CHUNK_VOLUME; i++)
			if ((i / 1024) < 20)
				lrg_voxel_chunk_set (chunk, i % 32, (i / 32) % 32, i / 1024, 1);
		lrg_voxel_chunk_set_density (chunk, 3, 3, 3, 90);
		lrg_voxel_chunk_set_light (chunk, 3, 3, 3, 0x7f);
		roundtrip (chunk, 1);

		/* states from 1 to value_counts[k] distinct values */
		for (i = 0; i < 4000; i++)
		{
			guint c = (i * 2654435761u) % (20 * 1024);

			lrg_voxel_chunk_set_state (chunk, c % 32, (c / 32) % 32, c / 1024,
			                           (guint16) (1 + i % value_counts[k]));
		}
		roundtrip (chunk, 2);

		/* back to no state: version 1 again */
		lrg_voxel_chunk_set_states (chunk, NULL);
		roundtrip (chunk, 1);
	}
}

static void
test_bytes_version_1 (void)
{
	/* a uniform chunk of id 5 with a density channel, as 0.18 wrote it */
	g_autofree guint8 *blob = g_malloc0 (18 + LRG_VOXEL_CHUNK_VOLUME);
	g_autoptr(GBytes)        bytes = NULL;
	g_autoptr(LrgVoxelChunk) chunk = NULL;
	g_autoptr(GError)        error = NULL;
	guint16                  id;

	memcpy (blob, "LVCK", 4);
	blob[4] = 1;          /* version */
	blob[5] = 1;          /* density */
	blob[8] = 1;          /* palette count */
	blob[12] = 5;         /* palette: id 5 */
	blob[14] = 0;         /* bits */
	memset (blob + 18, 200, LRG_VOXEL_CHUNK_VOLUME);
	bytes = g_bytes_new (blob, 18 + LRG_VOXEL_CHUNK_VOLUME);
	chunk = lrg_voxel_chunk_new_from_bytes (bytes, &error);
	g_assert_no_error (error);
	g_assert_true (lrg_voxel_chunk_is_uniform (chunk, &id));
	g_assert_cmpuint (id, ==, 5);
	g_assert_cmpuint (lrg_voxel_chunk_get_density (chunk, 9, 9, 9), ==, 200);
	g_assert_false (lrg_voxel_chunk_has_state (chunk));
	g_assert_cmpuint (lrg_voxel_chunk_get_state (chunk, 9, 9, 9), ==, 0);

	/* and it writes back to the very same bytes */
	{
		g_autoptr(GBytes) again = lrg_voxel_chunk_to_bytes (chunk, FALSE);

		g_assert_true (g_bytes_equal (bytes, again));
	}

	/* a version 1 blob cannot claim states */
	blob[5] = 1 | 4;
	g_clear_pointer (&bytes, g_bytes_unref);
	bytes = g_bytes_new (blob, 18 + LRG_VOXEL_CHUNK_VOLUME);
	g_clear_object (&chunk);
	chunk = lrg_voxel_chunk_new_from_bytes (bytes, &error);
	g_assert_null (chunk);
	g_assert_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_CORRUPT);
}

static void
test_bytes_corrupt (void)
{
	g_autoptr(LrgVoxelChunk) chunk = lrg_voxel_chunk_new ();
	g_autoptr(GBytes)        bytes = NULL;
	g_autofree guint8       *copy = NULL;
	const guint8            *d;
	gsize                    n;
	gsize                    cut;
	guint                    i;

	for (i = 0; i < 64; i++)
		lrg_voxel_chunk_set_full (chunk, i % 32, i / 32, 0, (guint16) (1 + i % 3), (guint16) (1 + i % 4));
	bytes = lrg_voxel_chunk_to_bytes (chunk, FALSE);
	d = g_bytes_get_data (bytes, &n);
	copy = g_memdup2 (d, n);

	/* every truncation and one trailing byte fail cleanly */
	for (cut = 0; cut < n; cut += (cut < 64 || n - cut < 64) ? 1 : 97)
	{
		g_autoptr(GBytes)        part = g_bytes_new (d, cut);
		g_autoptr(LrgVoxelChunk) bad = NULL;
		g_autoptr(GError)        error = NULL;

		bad = lrg_voxel_chunk_new_from_bytes (part, &error);
		g_assert_null (bad);
		g_assert_nonnull (error);
	}
	{
		g_autofree guint8       *longer = g_malloc0 (n + 1);
		g_autoptr(GBytes)        part = NULL;
		g_autoptr(LrgVoxelChunk) bad = NULL;
		g_autoptr(GError)        error = NULL;

		memcpy (longer, d, n);
		part = g_bytes_new (longer, n + 1);
		bad = lrg_voxel_chunk_new_from_bytes (part, &error);
		g_assert_null (bad);
		g_assert_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_CORRUPT);
	}

	/* a state on an air voxel: make voxel 64 (air) carry state 1 by
	 * rewriting the state indices; the state palette is first-use
	 * ordered (1, 2, 3, 4, then 0 for air), 4 bits wide */
	{
		g_autoptr(GBytes)        bad_bytes = NULL;
		g_autoptr(LrgVoxelChunk) bad = NULL;
		g_autoptr(GError)        error = NULL;
		gsize                    words_at = n - (LRG_VOXEL_CHUNK_VOLUME / 2);   /* 4-bit indices */

		/* voxel 64 is the low nibble of byte 32 of the indices */
		copy[words_at + 32] = (guint8) ((copy[words_at + 32] & 0xf0) | 0x0);   /* index 0: state 1 */
		bad_bytes = g_bytes_new (copy, n);
		bad = lrg_voxel_chunk_new_from_bytes (bad_bytes, &error);
		g_assert_null (bad);
		g_assert_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_CORRUPT);
		g_assert_nonnull (strstr (error->message, "air"));
	}
}

/* ==========================================================================
 * Worlds
 * ========================================================================== */

typedef struct
{
	guint changed;
	guint state_events;
	guint last_old;
	guint last_new;
} Counts;

static void
on_chunk_changed (LrgVoxelWorld *world,
                  gint           cx,
                  gint           cy,
                  gint           cz,
                  gpointer       data)
{
	((Counts *) data)->changed++;
}

static void
on_state_changed (LrgVoxelWorld *world,
                  gint           x,
                  gint           y,
                  gint           z,
                  guint          old_state,
                  guint          new_state,
                  gpointer       data)
{
	Counts *c = data;

	c->state_events++;
	c->last_old = old_state;
	c->last_new = new_state;
}

static void
test_world_state (void)
{
	g_autoptr(LrgVoxelWorld) world = lrg_voxel_world_new ();
	g_autoptr(GArray)        dirty = NULL;
	Counts                   counts = { 0, 0, 0, 0 };

	g_signal_connect (world, "chunk-changed", G_CALLBACK (on_chunk_changed), &counts);
	g_signal_connect (world, "voxel-state-changed", G_CALLBACK (on_state_changed), &counts);

	/* unloaded cells and air ignore states */
	g_assert_cmpuint (lrg_voxel_world_set_state (world, 1, 1, 1, 3), ==, 0);
	g_assert_cmpuint (lrg_voxel_world_get_chunk_count (world), ==, 0);
	g_assert_cmpuint (lrg_voxel_world_set_voxel_full (world, 1, 1, 1, LRG_VOXEL_AIR, 3), ==, LRG_VOXEL_AIR);
	g_assert_cmpuint (lrg_voxel_world_get_chunk_count (world), ==, 0);

	/* a furnace, lit */
	g_assert_cmpuint (lrg_voxel_world_set_voxel_full (world, 1, 1, 1, 4, 1), ==, LRG_VOXEL_AIR);
	g_assert_cmpuint (lrg_voxel_world_get_voxel (world, 1, 1, 1), ==, 4);
	g_assert_cmpuint (lrg_voxel_world_get_state (world, 1, 1, 1), ==, 1);
	g_assert_cmpuint (counts.state_events, ==, 1);

	/* a state-only change: modified, dirty, one chunk-changed (no
	 * neighbours: a state changes neither culling nor light) */
	lrg_voxel_world_set_chunk_modified (world, 0, 0, 0, FALSE);
	g_clear_pointer (&dirty, g_array_unref);
	dirty = lrg_voxel_world_take_dirty_chunks (world);
	counts.changed = 0;
	g_assert_cmpuint (lrg_voxel_world_set_state (world, 1, 1, 1, 2), ==, 1);
	g_assert_true (lrg_voxel_world_is_chunk_modified (world, 0, 0, 0));
	g_assert_true (lrg_voxel_world_is_chunk_dirty (world, 0, 0, 0));
	g_assert_cmpuint (counts.changed, ==, 1);
	g_assert_cmpuint (counts.last_old, ==, 1);
	g_assert_cmpuint (counts.last_new, ==, 2);

	/* the same state again: nothing */
	counts.changed = 0;
	g_assert_cmpuint (lrg_voxel_world_set_state (world, 1, 1, 1, 2), ==, 2);
	g_assert_cmpuint (counts.changed, ==, 0);

	/* set_voxel resets the state, even with the same id */
	counts.state_events = 0;
	g_assert_cmpuint (lrg_voxel_world_set_voxel (world, 1, 1, 1, 4), ==, 4);
	g_assert_cmpuint (lrg_voxel_world_get_state (world, 1, 1, 1), ==, 0);
	g_assert_cmpuint (counts.state_events, ==, 1);
	g_assert_cmpuint (counts.last_new, ==, 0);

	/* negative coordinates */
	lrg_voxel_world_set_voxel_full (world, -40, -3, -70, 4, 12);
	g_assert_cmpuint (lrg_voxel_world_get_state (world, -40, -3, -70), ==, 12);
}

static void
test_world_rollback (void)
{
	g_autoptr(LrgVoxelWorld)  world = lrg_voxel_world_new ();
	g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new ();
	g_autoptr(LrgStateBuffer) reader = NULL;
	g_autoptr(GBytes)         bytes = NULL;
	g_autoptr(GError)         error = NULL;

	lrg_voxel_world_set_voxel_full (world, 2, 2, 2, 4, 1);
	lrg_voxel_world_set_voxel_full (world, 40, 2, 2, 4, 3);
	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (world), buffer);
	bytes = lrg_state_buffer_to_bytes (buffer);

	/* edits after the snapshot: a state change, a new stateful voxel */
	lrg_voxel_world_set_state (world, 2, 2, 2, 9);
	lrg_voxel_world_set_voxel_full (world, 2, 3, 2, 4, 5);
	lrg_voxel_world_set_voxel (world, 40, 2, 2, 4);

	reader = lrg_state_buffer_new_from_bytes (bytes);
	g_assert_true (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (world), reader, &error));
	g_assert_no_error (error);
	g_assert_cmpuint (lrg_voxel_world_get_state (world, 2, 2, 2), ==, 1);
	g_assert_cmpuint (lrg_voxel_world_get_voxel (world, 2, 3, 2), ==, LRG_VOXEL_AIR);
	g_assert_cmpuint (lrg_voxel_world_get_state (world, 2, 3, 2), ==, 0);
	g_assert_cmpuint (lrg_voxel_world_get_state (world, 40, 2, 2), ==, 3);
}

/* ==========================================================================
 * Edit batches
 * ========================================================================== */

static void
test_batch_state (void)
{
	g_autoptr(LrgVoxelWorld)     world = lrg_voxel_world_new ();
	g_autoptr(LrgVoxelEditBatch) batch = lrg_voxel_edit_batch_new ();
	g_autoptr(LrgVoxelEditBatch) undo = NULL;
	g_autoptr(LrgVoxelEditBatch) redo = NULL;

	lrg_voxel_world_set_voxel_full (world, 0, 0, 0, 4, 1);
	lrg_voxel_world_set_voxel_full (world, 1, 0, 0, 4, 2);
	lrg_voxel_world_set_voxel (world, 2, 0, 0, 5);

	g_assert_true (lrg_voxel_edit_batch_set (batch, 0, 0, 0, 4));          /* resets state 1 */
	g_assert_true (lrg_voxel_edit_batch_set_state (batch, 1, 0, 0, 7));    /* 2 -> 7 */
	g_assert_true (lrg_voxel_edit_batch_set_full (batch, 2, 0, 0, 6, 3));  /* 5 -> (6, 3) */
	g_assert_true (lrg_voxel_edit_batch_set_state (batch, 3, 0, 0, 7));    /* air: skipped */
	g_assert_true (lrg_voxel_edit_batch_set_full (batch, 4, 0, 0, LRG_VOXEL_AIR, 9)); /* nothing */
	undo = lrg_voxel_edit_batch_apply (batch, world);

	g_assert_cmpuint (lrg_voxel_world_get_state (world, 0, 0, 0), ==, 0);
	g_assert_cmpuint (lrg_voxel_world_get_state (world, 1, 0, 0), ==, 7);
	g_assert_cmpuint (lrg_voxel_world_get_voxel (world, 2, 0, 0), ==, 6);
	g_assert_cmpuint (lrg_voxel_world_get_state (world, 2, 0, 0), ==, 3);
	g_assert_cmpuint (lrg_voxel_world_get_state (world, 3, 0, 0), ==, 0);
	g_assert_cmpuint (lrg_voxel_edit_batch_get_count (undo), ==, 3);

	/* undo puts ids and states back */
	redo = lrg_voxel_edit_batch_apply (undo, world);
	g_assert_cmpuint (lrg_voxel_world_get_voxel (world, 0, 0, 0), ==, 4);
	g_assert_cmpuint (lrg_voxel_world_get_state (world, 0, 0, 0), ==, 1);
	g_assert_cmpuint (lrg_voxel_world_get_state (world, 1, 0, 0), ==, 2);
	g_assert_cmpuint (lrg_voxel_world_get_voxel (world, 2, 0, 0), ==, 5);
	g_assert_cmpuint (lrg_voxel_world_get_state (world, 2, 0, 0), ==, 0);
	g_assert_cmpuint (lrg_voxel_edit_batch_get_count (redo), ==, 3);
}

static void
test_batch_bytes (void)
{
	g_autoptr(LrgVoxelWorld)     world = lrg_voxel_world_new ();
	g_autoptr(LrgVoxelWorld)     peer = lrg_voxel_world_new ();
	g_autoptr(LrgVoxelEditBatch) plain = lrg_voxel_edit_batch_new ();
	g_autoptr(LrgVoxelEditBatch) batch = lrg_voxel_edit_batch_new ();
	g_autoptr(LrgVoxelEditBatch) back = NULL;
	g_autoptr(LrgVoxelEditBatch) undo = NULL;
	g_autoptr(GBytes)            bytes = NULL;
	g_autoptr(GError)            error = NULL;
	const guint8                *d;
	gsize                        n;

	/* a batch without state writes stays version 1 (19-byte ops) */
	lrg_voxel_edit_batch_set (plain, 1, 2, 3, 4);
	bytes = lrg_voxel_edit_batch_to_bytes (plain);
	d = g_bytes_get_data (bytes, &n);
	g_assert_cmpuint (d[4], ==, 1);
	g_assert_cmpuint (n, ==, 16 + 19);
	g_clear_pointer (&bytes, g_bytes_unref);

	/* with them, version 2 (21-byte ops); the round trip keeps them */
	lrg_voxel_world_set_voxel (world, 0, 0, 0, 4);
	lrg_voxel_world_set_voxel (peer, 0, 0, 0, 4);
	lrg_voxel_edit_batch_set_state (batch, 0, 0, 0, 2);
	lrg_voxel_edit_batch_set_full (batch, 1, 0, 0, 5, 8);
	lrg_voxel_edit_batch_set (batch, 2, 0, 0, 6);
	lrg_voxel_edit_batch_set_density (batch, 3, 0, 0, 80);
	lrg_voxel_edit_batch_record_revisions (batch, world);
	bytes = lrg_voxel_edit_batch_to_bytes (batch);
	d = g_bytes_get_data (bytes, &n);
	g_assert_cmpuint (d[4], ==, 2);
	back = lrg_voxel_edit_batch_new_from_bytes (bytes, &error);
	g_assert_no_error (error);
	g_assert_cmpuint (lrg_voxel_edit_batch_get_count (back), ==, 4);
	{
		g_autoptr(GBytes) again = lrg_voxel_edit_batch_to_bytes (back);

		g_assert_true (g_bytes_equal (bytes, again));
	}
	undo = lrg_voxel_edit_batch_apply_checked (back, peer, &error);
	g_assert_no_error (error);
	g_assert_nonnull (undo);
	g_assert_cmpuint (lrg_voxel_world_get_state (peer, 0, 0, 0), ==, 2);
	g_assert_cmpuint (lrg_voxel_world_get_voxel (peer, 1, 0, 0), ==, 5);
	g_assert_cmpuint (lrg_voxel_world_get_state (peer, 1, 0, 0), ==, 8);
	g_assert_cmpuint (lrg_voxel_world_get_voxel (peer, 2, 0, 0), ==, 6);

	/* a bad state field: a STATE op that claims a match */
	{
		g_autofree guint8       *copy = g_memdup2 (d, n);
		g_autoptr(GBytes)        bad_bytes = NULL;
		g_autoptr(LrgVoxelEditBatch) bad = NULL;
		g_autoptr(GError)        local = NULL;

		/* op 0 starts at 16: x y z (12), value (2), kind (1), match (4) */
		copy[16 + 15] = 0;
		copy[16 + 16] = 0;
		copy[16 + 17] = 0;
		copy[16 + 18] = 0;
		bad_bytes = g_bytes_new (copy, n);
		bad = lrg_voxel_edit_batch_new_from_bytes (bad_bytes, &local);
		g_assert_null (bad);
		g_assert_error (local, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_CORRUPT);
	}
}

static void
test_batch_stale_state (void)
{
	g_autoptr(LrgVoxelWorld)     world = lrg_voxel_world_new ();
	g_autoptr(LrgVoxelEditBatch) batch = lrg_voxel_edit_batch_new ();
	g_autoptr(LrgVoxelEditBatch) undo = NULL;
	g_autoptr(GError)            error = NULL;

	lrg_voxel_world_set_voxel (world, 5, 5, 5, 4);
	lrg_voxel_edit_batch_set (batch, 6, 5, 5, 4);
	lrg_voxel_edit_batch_record_revisions (batch, world);

	/* only a state changed since: the chunk moved on all the same */
	lrg_voxel_world_set_state (world, 5, 5, 5, 1);
	undo = lrg_voxel_edit_batch_apply_checked (batch, world, &error);
	g_assert_null (undo);
	g_assert_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_STALE);
	g_assert_cmpuint (lrg_voxel_world_get_voxel (world, 6, 5, 5), ==, LRG_VOXEL_AIR);
}

/* ==========================================================================
 * Registry variants
 * ========================================================================== */

static void
test_variants_api (void)
{
	g_autoptr(LrgVoxelBlockRegistry) reg = lrg_voxel_block_registry_new ();
	g_autoptr(LrgVoxelBlockRegistry) copy = NULL;
	guint16  furnace;
	guint16  lit;
	guint64  rev;
	guint64  sum;

	furnace = lrg_voxel_block_registry_add (reg, "furnace", NULL);
	lit = lrg_voxel_block_registry_add (reg, "furnace-lit", NULL);
	sum = lrg_voxel_block_registry_checksum (reg);

	g_assert_cmpuint (lrg_voxel_block_registry_get_variant_count (reg), ==, 0);
	g_assert_cmpuint (lrg_voxel_block_registry_get_variant (reg, furnace, 1), ==, furnace);

	rev = lrg_voxel_block_registry_get_revision (reg);
	lrg_voxel_block_registry_set_variant (reg, furnace, 1, lit);
	g_assert_cmpuint (lrg_voxel_block_registry_get_revision (reg), >, rev);
	g_assert_cmpuint (lrg_voxel_block_registry_get_variant (reg, furnace, 1), ==, lit);
	g_assert_cmpuint (lrg_voxel_block_registry_get_variant (reg, furnace, 0), ==, furnace);
	g_assert_cmpuint (lrg_voxel_block_registry_get_variant (reg, furnace, 2), ==, furnace);
	g_assert_cmpuint (lrg_voxel_block_registry_get_variant_count (reg), ==, 1);
	g_assert_cmpuint (lrg_voxel_block_registry_checksum (reg), !=, sum);

	/* the variant is looks only: collision and opacity are the base's */
	lrg_voxel_block_registry_set_collidable (reg, lit, FALSE);
	g_assert_true (lrg_voxel_block_registry_is_collidable (reg, furnace));

	copy = lrg_voxel_block_registry_copy (reg);
	g_assert_cmpuint (lrg_voxel_block_registry_get_variant (copy, furnace, 1), ==, lit);
	g_assert_cmpuint (lrg_voxel_block_registry_checksum (copy), ==, lrg_voxel_block_registry_checksum (reg));

	/* the block itself removes it */
	lrg_voxel_block_registry_set_variant (reg, furnace, 1, furnace);
	g_assert_cmpuint (lrg_voxel_block_registry_get_variant_count (reg), ==, 0);
	lrg_voxel_block_registry_set_collidable (reg, lit, TRUE);
	g_assert_cmpuint (lrg_voxel_block_registry_checksum (reg), ==, sum);
}

static void
test_variants_yaml (void)
{
	static const gchar *doc =
		"blocks:\n"
		"  - name: furnace\n"
		"    color: \"#808080\"\n"
		"    variants:\n"
		"      1: furnace-lit\n"
		"      2: furnace-broken\n"
		"  - name: furnace-lit\n"
		"    color: \"#ff8000\"\n"
		"  - name: furnace-broken\n"
		"    color: \"#202020\"\n";
	g_autoptr(LrgVoxelBlockRegistry) reg = lrg_voxel_block_registry_new ();
	g_autoptr(LrgVoxelBlockRegistry) back = lrg_voxel_block_registry_new ();
	g_autoptr(GError)                error = NULL;
	g_autofree gchar                *text = NULL;
	guint16                          furnace;

	g_assert_true (lrg_voxel_block_registry_load_from_data (reg, doc, -1, NULL, &error));
	g_assert_no_error (error);
	furnace = lrg_voxel_block_registry_lookup (reg, "furnace");
	g_assert_cmpuint (lrg_voxel_block_registry_get_variant (reg, furnace, 1), ==,
	                  lrg_voxel_block_registry_lookup (reg, "furnace-lit"));
	g_assert_cmpuint (lrg_voxel_block_registry_get_variant (reg, furnace, 2), ==,
	                  lrg_voxel_block_registry_lookup (reg, "furnace-broken"));

	/* to_data and back */
	text = lrg_voxel_block_registry_to_data (reg);
	g_assert_nonnull (strstr (text, "variants:"));
	g_assert_true (lrg_voxel_block_registry_load_from_data (back, text, -1, NULL, &error));
	g_assert_no_error (error);
	g_assert_cmpuint (lrg_voxel_block_registry_checksum (back), ==, lrg_voxel_block_registry_checksum (reg));

	/* errors leave the registry alone */
	{
		static const gchar *bad[] = {
			"blocks:\n  - name: a\n    variants:\n      1: nope\n",
			"blocks:\n  - name: a\n    variants:\n      0: a\n",
			"blocks:\n  - name: a\n    variants:\n      x: a\n",
			"blocks:\n  - name: a\n    variants:\n      70000: a\n",
			"blocks:\n  - name: a\n    variants: [ 1 ]\n",
		};
		guint i;

		for (i = 0; i < G_N_ELEMENTS (bad); i++)
		{
			g_autoptr(LrgVoxelBlockRegistry) r = lrg_voxel_block_registry_new ();
			g_autoptr(GError)                e = NULL;

			g_assert_false (lrg_voxel_block_registry_load_from_data (r, bad[i], -1, NULL, &e));
			g_assert_error (e, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_PARSE);
			g_assert_cmpuint (lrg_voxel_block_registry_get_count (r), ==, 1);
			g_assert_cmpuint (lrg_voxel_block_registry_get_variant_count (r), ==, 0);
		}
	}
}

/* ==========================================================================
 * Meshing
 * ========================================================================== */

/* count_colors:
 * Vertices of @mesh whose colour is mostly red, and mostly green. */
static void
count_colors (LrgVoxelMeshData *mesh,
              guint            *out_red,
              guint            *out_green)
{
	guint         n = 0;
	const guint8 *c = lrg_voxel_mesh_data_get_colors (mesh, &n);
	guint         i;

	*out_red = 0;
	*out_green = 0;
	for (i = 0; c != NULL && i + 3 < n; i += 4)
	{
		if (c[i] > 2 * c[i + 1])
			(*out_red)++;
		else if (c[i + 1] > 2 * c[i])
			(*out_green)++;
	}
}

static void
test_mesher_variant (void)
{
	g_autoptr(LrgVoxelWorld)  world = lrg_voxel_world_new ();
	g_autoptr(LrgVoxelMesher) mesher = NULL;
	LrgVoxelBlockRegistry    *reg = lrg_voxel_world_get_registry (world);
	guint16                   furnace;
	guint16                   lit;
	guint                     red;
	guint                     green;

	furnace = lrg_voxel_block_registry_add (reg, "furnace", NULL);
	lit = lrg_voxel_block_registry_add (reg, "furnace-lit", NULL);
	lrg_voxel_block_registry_set_color (reg, furnace, 255, 0, 0, 255);
	lrg_voxel_block_registry_set_color (reg, lit, 0, 255, 0, 255);
	lrg_voxel_block_registry_set_variant (reg, furnace, 1, lit);
	mesher = lrg_voxel_mesher_new (reg);
	lrg_voxel_mesher_set_ambient_occlusion (mesher, FALSE);
	lrg_voxel_mesher_set_face_shading (mesher, FALSE);

	/* two furnaces side by side, unlit: all red */
	lrg_voxel_world_set_voxel (world, 4, 4, 4, furnace);
	lrg_voxel_world_set_voxel (world, 5, 4, 4, furnace);
	{
		g_autoptr(LrgVoxelMeshData) m = lrg_voxel_mesh_data_new ();

		g_assert_true (lrg_voxel_mesher_mesh_chunk (mesher, world, 0, 0, 0, m, NULL));
		count_colors (m, &red, &green);
		g_assert_cmpuint (red, >, 0);
		g_assert_cmpuint (green, ==, 0);
	}

	/* one lit: its faces are green, the other's red, and the chunk is
	 * dirty for the re-mesh */
	{
		g_autoptr(GArray)           taken = lrg_voxel_world_take_dirty_chunks (world);
		g_autoptr(LrgVoxelMeshData) m = lrg_voxel_mesh_data_new ();

		lrg_voxel_world_set_state (world, 5, 4, 4, 1);
		g_assert_true (lrg_voxel_world_is_chunk_dirty (world, 0, 0, 0));
		g_assert_true (lrg_voxel_mesher_mesh_chunk (mesher, world, 0, 0, 0, m, NULL));
		count_colors (m, &red, &green);
		g_assert_cmpuint (red, >, 0);
		g_assert_cmpuint (green, >, 0);
		/* 5 visible faces each, 4 vertices a face, no merging across
		 * looks */
		g_assert_cmpuint (red, ==, 20);
		g_assert_cmpuint (green, ==, 20);
	}

	/* a state without a variant draws the block itself */
	{
		g_autoptr(LrgVoxelMeshData) m = lrg_voxel_mesh_data_new ();

		lrg_voxel_world_set_state (world, 5, 4, 4, 2);
		g_assert_true (lrg_voxel_mesher_mesh_chunk (mesher, world, 0, 0, 0, m, NULL));
		count_colors (m, &red, &green);
		g_assert_cmpuint (green, ==, 0);
	}
}

/* ==========================================================================
 * Facing (0.20)
 * ========================================================================== */

static void
test_facing_api (void)
{
	g_autoptr(LrgVoxelBlockRegistry) reg = lrg_voxel_block_registry_new ();
	guint16 furnace;
	guint16 lit;
	guint16 stone;
	guint64 before;
	guint   shift = 99;
	guint16 st;

	furnace = lrg_voxel_block_registry_add (reg, "furnace", NULL);
	lit = lrg_voxel_block_registry_add (reg, "furnace-lit", NULL);
	stone = lrg_voxel_block_registry_add (reg, "stone", NULL);
	lrg_voxel_block_registry_set_variant (reg, furnace, 1, lit);
	before = lrg_voxel_block_registry_checksum (reg);
	g_assert_false (lrg_voxel_block_registry_get_facing (reg, furnace, &shift));
	g_assert_cmpuint (shift, ==, 0);

	lrg_voxel_block_registry_set_facing (reg, furnace, TRUE, 8);
	g_assert_true (lrg_voxel_block_registry_get_facing (reg, furnace, &shift));
	g_assert_cmpuint (shift, ==, 8);
	g_assert_cmpuint (lrg_voxel_block_registry_checksum (reg), !=, before);

	/* facing bits 8-9; the low byte (lit) is untouched */
	st = lrg_voxel_block_registry_state_with_facing (reg, furnace, 1, LRG_VOXEL_FACING_WEST);
	g_assert_cmpuint (st, ==, 0x301);
	g_assert_cmpuint (lrg_voxel_block_registry_facing_of (reg, furnace, st), ==, LRG_VOXEL_FACING_WEST);
	st = lrg_voxel_block_registry_state_with_facing (reg, furnace, st, LRG_VOXEL_FACING_EAST);
	g_assert_cmpuint (st, ==, 0x101);
	/* a lit furnace facing anywhere is still the lit variant */
	g_assert_cmpuint (lrg_voxel_block_registry_get_variant (reg, furnace, 0x301), ==, lit);
	g_assert_cmpuint (lrg_voxel_block_registry_get_variant (reg, furnace, 0x300), ==, furnace);
	/* blocks that do not face keep their state */
	g_assert_cmpuint (lrg_voxel_block_registry_state_with_facing (reg, stone, 5, 2), ==, 5);
	g_assert_cmpuint (lrg_voxel_block_registry_facing_of (reg, stone, 0x300), ==, 0);
	g_assert_cmpuint (lrg_voxel_block_registry_facing_of (reg, 999, 0x300), ==, 0);

	/* off again: the old checksum */
	lrg_voxel_block_registry_set_facing (reg, furnace, FALSE, 8);
	g_assert_false (lrg_voxel_block_registry_get_facing (reg, furnace, NULL));
	g_assert_cmpuint (lrg_voxel_block_registry_checksum (reg), ==, before);

	/* directions: the larger component wins */
	g_assert_cmpuint (lrg_voxel_facing_toward (0.0, -1.0), ==, LRG_VOXEL_FACING_NORTH);
	g_assert_cmpuint (lrg_voxel_facing_toward (1.0, 0.2), ==, LRG_VOXEL_FACING_EAST);
	g_assert_cmpuint (lrg_voxel_facing_toward (0.3, 0.9), ==, LRG_VOXEL_FACING_SOUTH);
	g_assert_cmpuint (lrg_voxel_facing_toward (-2.0, 1.0), ==, LRG_VOXEL_FACING_WEST);

	/* the front (neg-z) shows where the block looks; top/bottom stay */
	g_assert_cmpint (lrg_voxel_facing_source_face (0, LRG_VOXEL_FACE_NEG_Z), ==, LRG_VOXEL_FACE_NEG_Z);
	g_assert_cmpint (lrg_voxel_facing_source_face (1, LRG_VOXEL_FACE_POS_X), ==, LRG_VOXEL_FACE_NEG_Z);
	g_assert_cmpint (lrg_voxel_facing_source_face (2, LRG_VOXEL_FACE_POS_Z), ==, LRG_VOXEL_FACE_NEG_Z);
	g_assert_cmpint (lrg_voxel_facing_source_face (3, LRG_VOXEL_FACE_NEG_X), ==, LRG_VOXEL_FACE_NEG_Z);
	g_assert_cmpint (lrg_voxel_facing_source_face (1, LRG_VOXEL_FACE_NEG_Z), ==, LRG_VOXEL_FACE_NEG_X);
	g_assert_cmpint (lrg_voxel_facing_source_face (2, LRG_VOXEL_FACE_NEG_Z), ==, LRG_VOXEL_FACE_POS_Z);
	g_assert_cmpint (lrg_voxel_facing_source_face (3, LRG_VOXEL_FACE_POS_Y), ==, LRG_VOXEL_FACE_POS_Y);
	g_assert_cmpint (lrg_voxel_facing_source_face (1, LRG_VOXEL_FACE_NEG_Y), ==, LRG_VOXEL_FACE_NEG_Y);
}

static void
test_facing_yaml (void)
{
	static const gchar *doc =
		"blocks:\n"
		"  - name: furnace\n"
		"    tiles: {side: 1, front: 2, back: 3, top: 4}\n"
		"    facing: horizontal\n"
		"    facing-shift: 8\n"
		"  - name: stone\n"
		"    facing: none\n";
	g_autoptr(LrgVoxelBlockRegistry) reg = lrg_voxel_block_registry_new ();
	g_autoptr(LrgVoxelBlockRegistry) back = lrg_voxel_block_registry_new ();
	g_autoptr(GError)                error = NULL;
	g_autofree gchar                *text = NULL;
	guint16                          furnace;
	guint                            shift = 0;

	g_assert_true (lrg_voxel_block_registry_load_from_data (reg, doc, -1, NULL, &error));
	g_assert_no_error (error);
	furnace = lrg_voxel_block_registry_lookup (reg, "furnace");
	g_assert_true (lrg_voxel_block_registry_get_facing (reg, furnace, &shift));
	g_assert_cmpuint (shift, ==, 8);
	g_assert_false (lrg_voxel_block_registry_get_facing (reg, lrg_voxel_block_registry_lookup (reg, "stone"), NULL));
	g_assert_cmpuint (lrg_voxel_block_registry_get_tile (reg, furnace, LRG_VOXEL_FACE_NEG_Z), ==, 2);
	g_assert_cmpuint (lrg_voxel_block_registry_get_tile (reg, furnace, LRG_VOXEL_FACE_POS_Z), ==, 3);
	g_assert_cmpuint (lrg_voxel_block_registry_get_tile (reg, furnace, LRG_VOXEL_FACE_POS_X), ==, 1);

	/* to_data and back */
	text = lrg_voxel_block_registry_to_data (reg);
	g_assert_nonnull (strstr (text, "facing: horizontal"));
	g_assert_true (lrg_voxel_block_registry_load_from_data (back, text, -1, NULL, &error));
	g_assert_no_error (error);
	g_assert_cmpuint (lrg_voxel_block_registry_checksum (back), ==, lrg_voxel_block_registry_checksum (reg));

	/* errors */
	{
		static const gchar *bad[] = {
			"blocks:\n  - name: a\n    facing: diagonal\n",
			"blocks:\n  - name: a\n    facing: horizontal\n    facing-shift: 15\n",
		};
		guint i;

		for (i = 0; i < G_N_ELEMENTS (bad); i++)
		{
			g_autoptr(LrgVoxelBlockRegistry) r = lrg_voxel_block_registry_new ();
			g_autoptr(GError)                e = NULL;

			g_assert_false (lrg_voxel_block_registry_load_from_data (r, bad[i], -1, NULL, &e));
			g_assert_error (e, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_PARSE);
		}
	}
}

/* face_layers:
 * The layer of the first quad of @mesh whose normal is (@nx, @ny, @nz)
 * and whose centre is inside cell (@x, @y, @z); -1 when there is none. */
static gint
face_layer (LrgVoxelMeshData *mesh,
            gint              x,
            gint              y,
            gint              z,
            gint              nx,
            gint              ny,
            gint              nz)
{
	const gfloat *pos = lrg_voxel_mesh_data_get_positions (mesh, NULL);
	const gfloat *nrm = lrg_voxel_mesh_data_get_normals (mesh, NULL);
	guint         n = 0;
	const gfloat *layer = lrg_voxel_mesh_data_get_layers (mesh, &n);
	guint         q;

	for (q = 0; q + 3 < n; q += 4)
	{
		gfloat c[3] = { 0.0f, 0.0f, 0.0f };
		guint  k;
		guint  a;

		if (lrintf (nrm[q * 3]) != nx || lrintf (nrm[q * 3 + 1]) != ny || lrintf (nrm[q * 3 + 2]) != nz)
			continue;
		for (k = 0; k < 4; k++)
			for (a = 0; a < 3; a++)
				c[a] += pos[(q + k) * 3 + a] / 4.0f;
		/* the cell behind the face */
		c[0] -= (gfloat) nx * 0.5f;
		c[1] -= (gfloat) ny * 0.5f;
		c[2] -= (gfloat) nz * 0.5f;
		if ((gint) floorf (c[0]) == x && (gint) floorf (c[1]) == y && (gint) floorf (c[2]) == z)
			return (gint) lrintf (layer[q]);
	}
	return -1;
}

/* test_mesher_facing:
 * A furnace (side 1, front 2, back 3, top 4) shows its front where its
 * facing looks, keeps its top, and a lit one turns too. */
static void
test_mesher_facing (void)
{
	g_autoptr(LrgVoxelWorld)  world = lrg_voxel_world_new ();
	g_autoptr(LrgVoxelMesher) mesher = NULL;
	LrgVoxelBlockRegistry    *reg = lrg_voxel_world_get_registry (world);
	guint16                   furnace;
	guint16                   lit;
	guint                     f;

	furnace = lrg_voxel_block_registry_add (reg, "furnace", NULL);
	lit = lrg_voxel_block_registry_add (reg, "furnace-lit", NULL);
	lrg_voxel_block_registry_set_atlas (reg, "atlas.png", 4, 4);
	lrg_voxel_block_registry_set_tile (reg, furnace, LRG_VOXEL_FACE_NONE, 1);
	lrg_voxel_block_registry_set_tile (reg, furnace, LRG_VOXEL_FACE_NEG_Z, 2);
	lrg_voxel_block_registry_set_tile (reg, furnace, LRG_VOXEL_FACE_POS_Z, 3);
	lrg_voxel_block_registry_set_tile (reg, furnace, LRG_VOXEL_FACE_POS_Y, 4);
	lrg_voxel_block_registry_set_tile (reg, lit, LRG_VOXEL_FACE_NONE, 1);
	lrg_voxel_block_registry_set_tile (reg, lit, LRG_VOXEL_FACE_NEG_Z, 5);
	lrg_voxel_block_registry_set_variant (reg, furnace, 1, lit);
	lrg_voxel_block_registry_set_facing (reg, furnace, TRUE, 8);
	mesher = lrg_voxel_mesher_new (reg);
	lrg_voxel_mesher_set_texture_array (mesher, TRUE);
	lrg_voxel_world_set_voxel (world, 4, 4, 4, furnace);

	/* each facing: front, back, the two sides and the top */
	for (f = 0; f < 4; f++)
	{
		static const gint dir[4][2] = { { 0, -1 }, { 1, 0 }, { 0, 1 }, { -1, 0 } };
		g_autoptr(LrgVoxelMeshData) m = lrg_voxel_mesh_data_new ();

		lrg_voxel_world_set_state (world, 4, 4, 4,
		                           lrg_voxel_block_registry_state_with_facing (reg, furnace, 0, f));
		g_assert_true (lrg_voxel_mesher_mesh_chunk (mesher, world, 0, 0, 0, m, NULL));
		g_assert_cmpint (face_layer (m, 4, 4, 4, dir[f][0], 0, dir[f][1]), ==, 2);
		g_assert_cmpint (face_layer (m, 4, 4, 4, -dir[f][0], 0, -dir[f][1]), ==, 3);
		g_assert_cmpint (face_layer (m, 4, 4, 4, dir[f][1], 0, -dir[f][0]), ==, 1);
		g_assert_cmpint (face_layer (m, 4, 4, 4, -dir[f][1], 0, dir[f][0]), ==, 1);
		g_assert_cmpint (face_layer (m, 4, 4, 4, 0, 1, 0), ==, 4);
	}

	/* lit and facing east: the lit front on +X */
	{
		g_autoptr(LrgVoxelMeshData) m = lrg_voxel_mesh_data_new ();

		lrg_voxel_world_set_state (world, 4, 4, 4,
		                           lrg_voxel_block_registry_state_with_facing (reg, furnace, 1,
		                                                                       LRG_VOXEL_FACING_EAST));
		g_assert_true (lrg_voxel_mesher_mesh_chunk (mesher, world, 0, 0, 0, m, NULL));
		g_assert_cmpint (face_layer (m, 4, 4, 4, 1, 0, 0), ==, 5);
		g_assert_cmpint (face_layer (m, 4, 4, 4, 0, 0, -1), ==, 1);
	}

	/* two furnaces facing different ways never merge their fronts */
	{
		g_autoptr(LrgVoxelMeshData) m = lrg_voxel_mesh_data_new ();

		lrg_voxel_world_set_voxel (world, 5, 4, 4, furnace);
		lrg_voxel_world_set_state (world, 4, 4, 4, 0);
		lrg_voxel_world_set_state (world, 5, 4, 4,
		                           lrg_voxel_block_registry_state_with_facing (reg, furnace, 0,
		                                                                       LRG_VOXEL_FACING_SOUTH));
		g_assert_true (lrg_voxel_mesher_mesh_chunk (mesher, world, 0, 0, 0, m, NULL));
		g_assert_cmpint (face_layer (m, 4, 4, 4, 0, 0, -1), ==, 2);
		g_assert_cmpint (face_layer (m, 5, 4, 4, 0, 0, -1), ==, 3);
		g_assert_cmpint (face_layer (m, 5, 4, 4, 0, 0, 1), ==, 2);
	}
}

gint
main (gint   argc,
      gchar *argv[])
{
	g_test_init (&argc, &argv, NULL);

	g_test_add_func ("/voxel/block-state/chunk/basics", test_chunk_basics);
	g_test_add_func ("/voxel/block-state/chunk/uniform-and-storage", test_chunk_uniform_and_storage);
	g_test_add_func ("/voxel/block-state/chunk/copy-compact-bulk", test_chunk_copy_compact_bulk);
	g_test_add_func ("/voxel/block-state/chunk/remap", test_chunk_remap);
	g_test_add_func ("/voxel/block-state/bytes/roundtrip", test_bytes_roundtrip);
	g_test_add_func ("/voxel/block-state/bytes/version-1", test_bytes_version_1);
	g_test_add_func ("/voxel/block-state/bytes/corrupt", test_bytes_corrupt);
	g_test_add_func ("/voxel/block-state/world/state", test_world_state);
	g_test_add_func ("/voxel/block-state/world/rollback", test_world_rollback);
	g_test_add_func ("/voxel/block-state/batch/state", test_batch_state);
	g_test_add_func ("/voxel/block-state/batch/bytes", test_batch_bytes);
	g_test_add_func ("/voxel/block-state/batch/stale", test_batch_stale_state);
	g_test_add_func ("/voxel/block-state/variants/api", test_variants_api);
	g_test_add_func ("/voxel/block-state/variants/yaml", test_variants_yaml);
	g_test_add_func ("/voxel/block-state/mesher/variant", test_mesher_variant);
	g_test_add_func ("/voxel/block-state/facing/api", test_facing_api);
	g_test_add_func ("/voxel/block-state/facing/yaml", test_facing_yaml);
	g_test_add_func ("/voxel/block-state/mesher/facing", test_mesher_facing);

	return g_test_run ();
}
