/* test-voxel-snapshot.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The scoped voxel snapshot (0.18.1): lrg_destructible_save_snapshot()
 * of an LrgVoxelDestructible carries the chunks that destructible
 * edited and no others.
 *
 * - scope: edits other code made elsewhere in the world do not enter the
 *   snapshot and are not disturbed where it is loaded; a level built
 *   with set_voxel() needs no modified marks cleared;
 * - every way the destructible edits voxels puts the chunk into the
 *   set: a blast, a crack that reaches a voxel's health, a structural
 *   failure, a piece that settles back as voxels, a restore;
 * - a chunk put back to its baseline is carried as such, and a client
 *   that had the hole loses it;
 * - a version 1 block (0.18.0: the whole voxel world state), crafted
 *   here as 0.18.0 wrote it, still loads as 0.18.0 loaded it;
 * - hostile bytes are refused and nothing changes;
 * - a late joiner through a real replicator and replica;
 * - determinism, and the sizes as messages with loose upper bounds;
 * - block states (0.19) travel with the chunks they are in;
 * - pieces in contact (0.24.1, version 3: the block also carries the
 *   dynamics world's contact state of the pieces in flight): a late
 *   joiner that loads the snapshot directly is the server to the bit on
 *   every following step, through contact, rest and the pieces' return
 *   into the world; the version 2 form (crafted here) still loads; a
 *   damaged contacts block refuses the whole snapshot and changes
 *   nothing.
 */

#include <glib.h>
#include <math.h>
#include <string.h>
#include <libregnum.h>

#define ZONE     "test-zone"
#define VOXEL_ID "ground"

/* the part of the level the destructible works on, as voxels: the
 * comparisons walk this box (chunks -1 .. 1 in x and z, 0 .. 1 in y) */
static const gint area_lo[3] = { -16, 0, -16 };
static const gint area_hi[3] = { 47, 47, 47 };
/* a hut far from it that other code edits (chunk 3, 0, 3) */
static const gint hut_lo[3] = { 96, 0, 96 };
static const gint hut_hi[3] = { 111, 15, 111 };

typedef struct
{
	LrgVoxelWorld        *voxels;
	LrgDynamicsWorld     *dynamics;
	LrgDestructionWorld  *world;
	LrgVoxelDestructible *vd;
	guint16               stone;
	guint16               wood;
	guint16               bedrock;
} Side;

/* ==========================================================================
 * Helpers
 * ========================================================================== */

static void
fill (Side    *side,
      gint     x0,
      gint     y0,
      gint     z0,
      gint     x1,
      gint     y1,
      gint     z1,
      guint16  id)
{
	gint x;
	gint y;
	gint z;

	for (x = x0; x <= x1; x++)
		for (y = y0; y <= y1; y++)
			for (z = z0; z <= z1; z++)
				lrg_voxel_world_set_voxel (side->voxels, x, y, z, id);
}

static void
clear_marks (LrgVoxelWorld *voxels)
{
	g_autoptr(GArray) coords = lrg_voxel_world_get_modified_chunks (voxels);
	guint             i;

	for (i = 0; i + 2 < coords->len; i += 3)
		lrg_voxel_world_set_chunk_modified (voxels, g_array_index (coords, gint, i), g_array_index (coords, gint, i + 1),
		                                    g_array_index (coords, gint, i + 2), FALSE);
	lrg_voxel_world_forget_history (voxels);
}

/* side_init:
 * One process's copy of the level: a bedrock floor, a stone wall across
 * two chunk borders, and a wooden hut far away. Built with set_voxel()
 * and, unless @cleared, left like that: every chunk of the level is
 * marked modified, as in a game that does not tidy up. */
static void
side_init (Side     *side,
           gboolean  cleared)
{
	LrgVoxelBlockRegistry *registry;
	const gfloat           gravity[3] = { 0.0f, -9.81f, 0.0f };

	memset (side, 0, sizeof (*side));
	side->voxels = lrg_voxel_world_new ();
	registry = lrg_voxel_world_get_registry (side->voxels);
	side->stone = lrg_voxel_block_registry_add (registry, "stone", NULL);
	side->wood = lrg_voxel_block_registry_add (registry, "wood", NULL);
	side->bedrock = lrg_voxel_block_registry_add (registry, "bedrock", NULL);
	fill (side, area_lo[0], 0, area_lo[2], area_hi[0], 0, area_hi[2], side->bedrock);
	fill (side, -8, 1, 0, 40, 8, 1, side->stone);
	fill (side, hut_lo[0], 0, hut_lo[2], hut_hi[0], 0, hut_hi[2], side->bedrock);
	fill (side, 98, 1, 98, 105, 4, 105, side->wood);
	fill (side, 99, 1, 99, 104, 3, 104, 0);
	if (cleared)
		clear_marks (side->voxels);
	side->dynamics = lrg_dynamics_world_new ();
	g_assert_true (lrg_dynamics_world_set_gravity (side->dynamics, gravity, NULL));
	side->world = lrg_destruction_world_new ();
	lrg_destruction_world_set_dynamics (side->world, side->dynamics);
	side->vd = lrg_voxel_destructible_new (VOXEL_ID, side->voxels, NULL);
	lrg_voxel_destructible_set_block_indestructible (side->vd, side->bedrock, TRUE);
	g_assert_true (lrg_destruction_world_add (side->world, LRG_DESTRUCTIBLE (side->vd), NULL));
}

static void
side_clear (Side *side)
{
	g_clear_object (&side->vd);
	g_clear_object (&side->world);
	g_clear_object (&side->dynamics);
	g_clear_object (&side->voxels);
}

static void
side_step (Side  *side,
           guint  n)
{
	guint i;

	for (i = 0; i < n; i++)
	{
		lrg_dynamics_world_step (side->dynamics, 1.0f / 60.0f, NULL, NULL);
		lrg_destruction_world_step (side->world, 1.0 / 60.0);
	}
}

static void
blast_with (Side    *side,
            gdouble  x,
            gdouble  y,
            gdouble  z,
            gdouble  radius,
            gdouble  energy,
            guint64  seed)
{
	const gdouble             p[3] = { x, y, z };
	g_autoptr(LrgDamageEvent) event = lrg_damage_event_new_explosion (p, radius, energy);
	g_autoptr(GError)         error = NULL;

	event->seed = seed;
	lrg_destruction_world_apply_damage (side->world, event, &error);
	g_assert_no_error (error);
}

static void
blast (Side    *side,
       gdouble  x,
       gdouble  y,
       gdouble  z,
       gdouble  radius,
       guint64  seed)
{
	blast_with (side, x, y, z, radius, 4.0e7, seed);
}

/* differences:
 * How many voxels (ids or densities) of a box differ between two
 * worlds. */
static guint
differences (LrgVoxelWorld *a,
             LrgVoxelWorld *b,
             const gint    *lo,
             const gint    *hi)
{
	guint n = 0;
	gint  x;
	gint  y;
	gint  z;

	for (x = lo[0]; x <= hi[0]; x++)
		for (y = lo[1]; y <= hi[1]; y++)
			for (z = lo[2]; z <= hi[2]; z++)
				if (lrg_voxel_world_get_voxel (a, x, y, z) != lrg_voxel_world_get_voxel (b, x, y, z) ||
				    lrg_voxel_world_get_density (a, x, y, z) != lrg_voxel_world_get_density (b, x, y, z))
					n++;
	return n;
}

static guint
solid (LrgVoxelWorld *world,
       const gint    *lo,
       const gint    *hi)
{
	guint n = 0;
	gint  x;
	gint  y;
	gint  z;

	for (x = lo[0]; x <= hi[0]; x++)
		for (y = lo[1]; y <= hi[1]; y++)
			for (z = lo[2]; z <= hi[2]; z++)
				if (lrg_voxel_world_get_voxel (world, x, y, z) != 0)
					n++;
	return n;
}

static GBytes *
state_bytes (gpointer stateful)
{
	g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new ();

	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (stateful), buffer);
	return lrg_state_buffer_to_bytes (buffer);
}

static GBytes *
snap (Side *side)
{
	return lrg_destructible_save_snapshot (LRG_DESTRUCTIBLE (side->vd));
}

static guint64
fnv64 (const guint8 *data,
       gsize         n)
{
	guint64 h = G_GUINT64_CONSTANT (0xcbf29ce484222325);
	gsize   i;

	for (i = 0; i < n; i++)
	{
		h ^= data[i];
		h *= G_GUINT64_CONSTANT (0x100000001b3);
	}
	return h;
}

static guint32
read_u32 (GBytes *bytes,
          gsize   at)
{
	gsize         n = 0;
	const guint8 *d = g_bytes_get_data (bytes, &n);

	g_assert_cmpuint (at + 4, <=, n);
	return (guint32) d[at] | ((guint32) d[at + 1] << 8) | ((guint32) d[at + 2] << 16) | ((guint32) d[at + 3] << 24);
}

/* seal:
 * Takes a container without (a valid) checksum and makes its last 8
 * bytes the checksum of the rest. */
static GBytes *
seal (guint8 *copy,
      gsize   n)
{
	guint64 sum = fnv64 (copy, n - 8);
	guint   i;

	for (i = 0; i < 8; i++)
		copy[n - 8 + i] = (guint8) (sum >> (8 * i));
	return g_bytes_new_take (copy, n);
}

/* patched:
 * A copy of a snapshot with @len bytes at @at replaced and the checksum
 * made right again: damage only the loader's own validation can find. */
static GBytes *
patched (GBytes       *snapshot,
         gsize         at,
         const guint8 *bytes,
         gsize         len)
{
	gsize         n = 0;
	const guint8 *data = g_bytes_get_data (snapshot, &n);
	guint8       *copy = g_memdup2 (data, n);

	g_assert_cmpuint (at + len, <=, n - 8);
	memcpy (copy + at, bytes, len);
	return seal (copy, n);
}

static GBytes *
patched_u32 (GBytes  *snapshot,
             gsize    at,
             guint32  value)
{
	guint8 b[4];

	b[0] = (guint8) value;
	b[1] = (guint8) (value >> 8);
	b[2] = (guint8) (value >> 16);
	b[3] = (guint8) (value >> 24);
	return patched (snapshot, at, b, 4);
}

/* one record of a version 2 chunk block, as this test reads it */
typedef struct
{
	gint  c[3];
	guint kind;
	gsize at;        /* offset of the record in the snapshot */
	gsize content;   /* offset of its content (kinds 1, 2) */
	gsize length;    /* ... and its length */
} Record;

/* records:
 * Walks the chunk block of a version 2 snapshot (the layout is in
 * docs/modules/destruction/voxel.org). */
static GArray *
records (GBytes *snapshot)
{
	GArray  *out = g_array_new (FALSE, TRUE, sizeof (Record));
	gsize    own_len = read_u32 (snapshot, 8);
	gsize    block_len = read_u32 (snapshot, 12 + own_len);
	gsize    at = 16 + own_len;
	guint32  count = read_u32 (snapshot, at);
	guint32  i;
	gsize    n = 0;
	const guint8 *data = g_bytes_get_data (snapshot, &n);

	g_assert_cmpuint (read_u32 (snapshot, 0), ==, 0x5356524cu);
	g_assert_cmpuint (read_u32 (snapshot, 4), ==, 2);
	at += 4;
	for (i = 0; i < count; i++)
	{
		Record r;

		memset (&r, 0, sizeof r);
		r.at = at;
		r.c[0] = (gint) read_u32 (snapshot, at);
		r.c[1] = (gint) read_u32 (snapshot, at + 4);
		r.c[2] = (gint) read_u32 (snapshot, at + 8);
		g_assert_cmpuint (at + 13, <=, n);
		r.kind = data[at + 12];
		at += 13;
		if (r.kind != 0)
		{
			r.length = read_u32 (snapshot, at);
			r.content = at + 4;
			at += 4 + r.length;
		}
		g_array_append_val (out, r);
	}
	g_assert_cmpuint (at, ==, 16 + own_len + block_len);
	return out;
}

static gboolean
has_chunk (GArray *coords,
           gint    cx,
           gint    cy,
           gint    cz)
{
	guint i;

	for (i = 0; i + 2 < coords->len; i += 3)
		if (g_array_index (coords, gint, i) == cx && g_array_index (coords, gint, i + 1) == cy &&
		    g_array_index (coords, gint, i + 2) == cz)
			return TRUE;
	return FALSE;
}

/* v1_block:
 * The snapshot of @side exactly as 0.18.0 wrote it: magic, version 1,
 * the own state, the voxel world's whole LrgSimStateful state, one
 * exact pose per piece in flight, the checksum. The pose list (a count
 * and 28 bytes a piece, the floats the dynamics world stores) is the
 * one part the versions share and the public API cannot produce, so it
 * is copied out of the side's snapshot of now (version 2, or 3 when its
 * pieces have something to land on). */
static GBytes *
v1_block (Side *side)
{
	g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new ();
	g_autoptr(GBytes)         own = state_bytes (side->vd);
	g_autoptr(GBytes)         world = state_bytes (side->voxels);
	g_autoptr(GBytes)         v2 = snap (side);
	const guint8             *data;
	const guint8             *v2_data;
	gsize                     size = 0;
	gsize                     v2_size = 0;
	gsize                     tail;
	gsize                     poses_end;
	gsize                     i;

	lrg_state_buffer_write_uint32 (buffer, 0x5356524cu);
	lrg_state_buffer_write_uint32 (buffer, 1);
	data = g_bytes_get_data (own, &size);
	lrg_state_buffer_write_data (buffer, data, size);
	data = g_bytes_get_data (world, &size);
	lrg_state_buffer_write_data (buffer, data, size);
	/* the pose list: after the own state and the chunk block, up to the
	 * checksum (version 2) or to the contacts block (version 3) */
	v2_data = g_bytes_get_data (v2, &v2_size);
	tail = 12 + (gsize) read_u32 (v2, 8);
	tail += 4 + (gsize) read_u32 (v2, tail);
	g_assert_cmpuint (read_u32 (v2, tail), ==, lrg_voxel_destructible_get_body_count (side->vd));
	poses_end = tail + 4 + 28 * (gsize) lrg_voxel_destructible_get_body_count (side->vd);
	if (read_u32 (v2, 4) == 2)
		g_assert_cmpuint (v2_size, ==, poses_end + 8);
	else
		g_assert_cmpuint (v2_size, ==, poses_end + 4 + read_u32 (v2, poses_end) + 8);
	for (i = tail; i < poses_end; i++)
		lrg_state_buffer_write_uint8 (buffer, v2_data[i]);
	data = lrg_state_buffer_get_data (buffer, &size);
	lrg_state_buffer_write_uint64 (buffer, fnv64 (data, size));
	return lrg_state_buffer_to_bytes (buffer);
}

/* v1_size:
 * What the 0.18.0 snapshot of @side would weigh. */
static gsize
v1_size (Side *side)
{
	g_autoptr(GBytes) block = v1_block (side);

	return g_bytes_get_size (block);
}

/* pump:
 * The client loop: build, send as bytes, apply, acknowledge, until a
 * page is empty and nothing remains. */
static void
pump (LrgMmoDestructionReplicator *server,
      LrgMmoDestructionReplica    *client,
      guint64                      viewer)
{
	guint guard;

	for (guard = 0; guard < 1000; guard++)
	{
		g_autoptr(GError)   error = NULL;
		g_autoptr(GVariant) page = NULL;
		g_autoptr(GVariant) updates = NULL;
		g_autoptr(GVariant) removals = NULL;
		g_autoptr(GBytes)   wire = NULL;
		gboolean            more = TRUE;
		guint64             sequence = 0;

		page = lrg_mmo_destruction_replicator_build_page (server, viewer, 0.0, 0.0, 0.0, 1000.0, 1 << 20, &more, &error);
		g_assert_no_error (error);
		g_assert_nonnull (page);
		updates = g_variant_get_child_value (page, 4);
		removals = g_variant_get_child_value (page, 5);
		wire = g_variant_get_data_as_bytes (page);
		g_assert_true (lrg_mmo_destruction_replica_apply_bytes (client, wire, &sequence, &error));
		g_assert_no_error (error);
		g_assert_true (lrg_mmo_destruction_replicator_acknowledge (server, viewer, sequence, &error));
		g_assert_no_error (error);
		if (guard > 0 && !more && g_variant_n_children (updates) == 0 && g_variant_n_children (removals) == 0)
			return;
	}
	g_assert_not_reached ();
}

/* ==========================================================================
 * Scope
 * ========================================================================== */

/* The snapshot names the chunks the destructible edited: not the level
 * (every chunk of which is marked modified here), not what other code
 * dug elsewhere on the server. Loading it leaves the client's own edits
 * elsewhere alone and does not bring the server's. */
static void
test_scope (void)
{
	Side               server;
	Side               client;
	g_autoptr(GBytes)  snapshot = NULL;
	g_autoptr(GBytes)  again = NULL;
	g_autoptr(GArray)  recs = NULL;
	g_autoptr(GArray)  edited = NULL;
	g_autoptr(GArray)  modified = NULL;
	g_autoptr(GError)  error = NULL;
	gsize              before;
	guint              i;

	side_init (&server, FALSE);
	side_init (&client, FALSE);
	g_assert_cmpuint (lrg_voxel_destructible_get_edited_chunk_count (server.vd), ==, 0);

	/* nothing edited yet: a snapshot names no chunk although the whole
	 * level is "modified" */
	modified = lrg_voxel_world_get_modified_chunks (server.voxels);
	g_assert_cmpuint (modified->len / 3, >=, 10);
	snapshot = snap (&server);
	recs = records (snapshot);
	g_assert_cmpuint (recs->len, ==, 0);
	g_clear_pointer (&recs, g_array_unref);
	g_clear_pointer (&snapshot, g_bytes_unref);

	/* other code edits the hut: the server's player takes a wall out,
	 * the client's puts a block on the roof */
	fill (&server, 98, 1, 98, 98, 4, 105, 0);
	lrg_voxel_world_set_voxel (client.voxels, 101, 5, 101, client.stone);
	lrg_voxel_world_set_voxel (client.voxels, 101, 6, 101, client.stone);

	/* the destructible is shelled where the wall crosses x = 0 */
	blast (&server, 0.5, 4.5, 0.5, 3.0, 11);
	side_step (&server, 30);
	g_assert_cmpuint (differences (server.voxels, client.voxels, area_lo, area_hi), >, 0);

	snapshot = snap (&server);
	recs = records (snapshot);
	edited = lrg_voxel_destructible_get_edited_chunks (server.vd);
	g_assert_cmpuint (recs->len, >=, 2);
	g_assert_cmpuint (recs->len, ==, lrg_voxel_destructible_get_edited_chunk_count (server.vd));
	g_assert_cmpuint (edited->len, ==, 3 * recs->len);
	for (i = 0; i < recs->len; i++)
	{
		Record *r = &g_array_index (recs, Record, i);

		/* the same chunks, in the same order; none of them the hut's */
		g_assert_cmpint (r->c[0], ==, g_array_index (edited, gint, 3 * i));
		g_assert_cmpint (r->c[1], ==, g_array_index (edited, gint, 3 * i + 1));
		g_assert_cmpint (r->c[2], ==, g_array_index (edited, gint, 3 * i + 2));
		g_assert_false (r->c[0] == 3 && r->c[2] == 3);
		g_assert_cmpuint (r->kind, ==, 1);
	}
	g_assert_true (has_chunk (edited, 0, 0, 0));
	g_assert_true (has_chunk (edited, -1, 0, 0));
	g_assert_false (has_chunk (edited, 3, 0, 3));
	g_test_message ("scope: %u edited chunks of %u modified; snapshot %" G_GSIZE_FORMAT " bytes, the 0.18.0 form %"
	                G_GSIZE_FORMAT, recs->len, modified->len / 3, g_bytes_get_size (snapshot), v1_size (&server));
	g_assert_cmpuint (g_bytes_get_size (snapshot), <, v1_size (&server) / 8);

	/* more digging elsewhere does not change a byte of it */
	before = g_bytes_get_size (snapshot);
	fill (&server, 105, 1, 98, 105, 4, 105, 0);
	again = snap (&server);
	g_assert_true (g_bytes_equal (snapshot, again));
	g_assert_cmpuint (g_bytes_get_size (again), ==, before);

	/* the client: the destructible's part equals the server's, its own
	 * roof block is still there, the server's missing hut walls are not
	 * missing here */
	g_assert_true (lrg_destructible_load_snapshot (LRG_DESTRUCTIBLE (client.vd), snapshot, &error));
	g_assert_no_error (error);
	g_assert_cmpuint (differences (server.voxels, client.voxels, area_lo, area_hi), ==, 0);
	g_assert_cmpuint (lrg_sim_stateful_checksum (LRG_SIM_STATEFUL (server.vd)), ==,
	                  lrg_sim_stateful_checksum (LRG_SIM_STATEFUL (client.vd)));
	g_assert_cmpuint (lrg_voxel_world_get_voxel (client.voxels, 101, 5, 101), ==, client.stone);
	g_assert_cmpuint (lrg_voxel_world_get_voxel (client.voxels, 101, 6, 101), ==, client.stone);
	g_assert_cmpuint (lrg_voxel_world_get_voxel (client.voxels, 98, 2, 100), ==, client.wood);
	g_assert_cmpuint (lrg_voxel_world_get_voxel (client.voxels, 105, 2, 100), ==, client.wood);
	g_assert_cmpuint (lrg_voxel_world_get_voxel (server.voxels, 98, 2, 100), ==, 0);
	/* and the client now names the same chunks, in the same bytes */
	g_clear_pointer (&again, g_bytes_unref);
	again = snap (&client);
	g_assert_true (g_bytes_equal (snapshot, again));

	side_clear (&client);
	side_clear (&server);
}

/* states_differ:
 * How many voxels of a box have different block states in two
 * worlds. */
static guint
states_differ (LrgVoxelWorld *a,
               LrgVoxelWorld *b,
               const gint    *lo,
               const gint    *hi)
{
	guint n = 0;
	gint  x;
	gint  y;
	gint  z;

	for (x = lo[0]; x <= hi[0]; x++)
		for (y = lo[1]; y <= hi[1]; y++)
			for (z = lo[2]; z <= hi[2]; z++)
				if (lrg_voxel_world_get_state (a, x, y, z) != lrg_voxel_world_get_state (b, x, y, z))
					n++;
	return n;
}

/* test_block_states:
 * Block states (0.19) travel with the chunks a snapshot carries: the
 * server's wall has lit blocks on both sides of the crater, the client
 * has none, and after the snapshot the client's states are the
 * server's, byte for byte. A chunk without states keeps its 0.18 bytes
 * (the scope test compares snapshots of stateless chunks). */
static void
test_block_states (void)
{
	Side              server;
	Side              client;
	g_autoptr(GBytes) snapshot = NULL;
	g_autoptr(GBytes) again = NULL;
	g_autoptr(GError) error = NULL;

	side_init (&server, TRUE);
	side_init (&client, TRUE);

	/* states on the bottom row of the wall, in chunks 0 and -1, away
	 * from the crater; both sides of the wall are supported by bedrock */
	lrg_voxel_world_set_state (server.voxels, 10, 1, 1, 3);
	lrg_voxel_world_set_state (server.voxels, 11, 1, 1, 4);
	lrg_voxel_world_set_state (server.voxels, -7, 1, 1, 5);
	g_assert_cmpuint (states_differ (server.voxels, client.voxels, area_lo, area_hi), ==, 3);

	blast (&server, 0.5, 4.5, 0.5, 3.0, 11);
	side_step (&server, 30);
	g_assert_cmpuint (lrg_voxel_world_get_state (server.voxels, 10, 1, 1), ==, 3);
	g_assert_cmpuint (lrg_voxel_world_get_state (server.voxels, -7, 1, 1), ==, 5);

	snapshot = snap (&server);
	g_assert_true (lrg_destructible_load_snapshot (LRG_DESTRUCTIBLE (client.vd), snapshot, &error));
	g_assert_no_error (error);
	g_assert_cmpuint (differences (server.voxels, client.voxels, area_lo, area_hi), ==, 0);
	g_assert_cmpuint (states_differ (server.voxels, client.voxels, area_lo, area_hi), ==, 0);
	g_assert_cmpuint (lrg_voxel_world_get_state (client.voxels, 11, 1, 1), ==, 4);
	again = snap (&client);
	g_assert_true (g_bytes_equal (snapshot, again));

	side_clear (&client);
	side_clear (&server);
}

/* ==========================================================================
 * Every edit path
 * ========================================================================== */

/* A blast: the chunks its crater reaches. */
static void
test_path_blast (void)
{
	Side              side;
	g_autoptr(GArray) edited = NULL;

	side_init (&side, FALSE);
	g_object_set (side.vd, "structural", FALSE, NULL);
	blast (&side, 20.5, 4.5, 0.5, 3.0, 5);
	edited = lrg_voxel_destructible_get_edited_chunks (side.vd);
	g_assert_cmpuint (lrg_voxel_destructible_get_edited_chunk_count (side.vd), ==, 1);
	g_assert_true (has_chunk (edited, 0, 0, 0));
	g_assert_cmpuint (lrg_voxel_world_get_voxel (side.voxels, 20, 4, 0), ==, 0);
	side_clear (&side);
}

/* A crack: damage below the voxel's health edits no voxel and names no
 * chunk; the hit that takes it to its health does. */
static void
test_path_crack (void)
{
	Side              side;
	g_autoptr(GArray) edited = NULL;
	gdouble           health;

	side_init (&side, FALSE);
	g_object_set (side.vd, "structural", FALSE, NULL);
	health = lrg_voxel_destructible_get_health (side.vd, 36, 8, 1);
	g_assert_cmpfloat (health, >, 0.0);
	g_assert_false (lrg_voxel_destructible_damage_voxel (side.vd, 36, 8, 1, 0.6 * health));
	g_assert_cmpuint (lrg_voxel_destructible_get_crack_stage (side.vd, 36, 8, 1), ==, 2);
	g_assert_cmpuint (lrg_voxel_destructible_get_edited_chunk_count (side.vd), ==, 0);
	g_assert_true (lrg_voxel_destructible_damage_voxel (side.vd, 36, 8, 1, 0.6 * health));
	edited = lrg_voxel_destructible_get_edited_chunks (side.vd);
	g_assert_cmpuint (edited->len, ==, 3);
	g_assert_true (has_chunk (edited, 1, 0, 0));
	side_clear (&side);
}

/* A structural failure: a tower through a chunk border loses its foot.
 * Only the foot is hit; the part in the chunk above is taken out of the
 * world by the structural check, and that chunk is named too. */
static void
test_path_stress (void)
{
	Side              side;
	Side              client;
	g_autoptr(GArray) edited = NULL;
	g_autoptr(GBytes) snapshot = NULL;
	g_autoptr(GError) error = NULL;
	gint              x;
	gint              z;

	side_init (&side, FALSE);
	side_init (&client, FALSE);
	fill (&side, 10, 1, 10, 11, 40, 11, side.stone);
	fill (&client, 10, 1, 10, 11, 40, 11, client.stone);
	/* the check's box must hold the whole tower */
	g_object_set (side.vd, "margin", 44u, "max-bricks", 32u, NULL);
	g_object_set (client.vd, "margin", 44u, "max-bricks", 32u, NULL);
	for (x = 10; x <= 11; x++)
		for (z = 10; z <= 11; z++)
			g_assert_true (lrg_voxel_destructible_damage_voxel (side.vd, x, 1, z, 1.0e9));
	edited = lrg_voxel_destructible_get_edited_chunks (side.vd);
	g_assert_cmpuint (edited->len, ==, 3);
	g_assert_true (has_chunk (edited, 0, 0, 0));
	g_clear_pointer (&edited, g_array_unref);

	side_step (&side, 1);
	g_assert_cmpuint (lrg_voxel_destructible_get_body_count (side.vd), ==, 1);
	g_assert_cmpuint (lrg_voxel_destructible_get_fallen_count (side.vd), ==, 156);
	g_assert_cmpuint (lrg_voxel_world_get_voxel (side.voxels, 10, 36, 10), ==, 0);
	edited = lrg_voxel_destructible_get_edited_chunks (side.vd);
	g_assert_cmpuint (edited->len, ==, 6);
	g_assert_true (has_chunk (edited, 0, 0, 0));
	g_assert_true (has_chunk (edited, 0, 1, 0));

	/* and a client gets the tower out of both chunks, with the piece */
	snapshot = snap (&side);
	g_assert_true (lrg_destructible_load_snapshot (LRG_DESTRUCTIBLE (client.vd), snapshot, &error));
	g_assert_no_error (error);
	g_assert_cmpuint (differences (side.voxels, client.voxels, area_lo, area_hi), ==, 0);
	g_assert_cmpuint (lrg_voxel_destructible_get_body_count (client.vd), ==, 1);

	side_clear (&client);
	side_clear (&side);
}

/* A piece that settles: a slab hangs in the upper chunk; the structural
 * check lets it go (upper chunk), it falls, and when its time is up it
 * goes back into the world as voxels in the lower chunk, which nothing
 * else has edited. Restoring the voxels then gives the level back
 * exactly, which proves the lower chunk's baseline (taken at the first
 * settled voxel) is the chunk as it was. */
static void
test_path_settle (void)
{
	Side              side;
	Side              pristine;
	Side              client;
	g_autoptr(GArray) edited = NULL;
	g_autoptr(GBytes) snapshot = NULL;
	g_autoptr(GError) error = NULL;
	const gint        box_lo[3] = { 20, 40, 20 };
	const gint        box_hi[3] = { 25, 41, 25 };
	const gint        low_lo[3] = { -16, 1, -16 };
	const gint        low_hi[3] = { 47, 31, 47 };
	guint             before_low;
	guint             i;

	side_init (&side, FALSE);
	side_init (&pristine, FALSE);
	side_init (&client, FALSE);
	fill (&side, 20, 40, 20, 25, 41, 25, side.wood);
	fill (&pristine, 20, 40, 20, 25, 41, 25, pristine.wood);
	fill (&client, 20, 40, 20, 25, 41, 25, client.wood);
	before_low = solid (side.voxels, low_lo, low_hi);
	g_object_set (side.vd, "debris-lifetime", 1.7, "settle-time", 1.0e5, NULL);

	lrg_voxel_destructible_check_structure (side.vd, box_lo, box_hi);
	side_step (&side, 1);
	g_assert_cmpuint (lrg_voxel_destructible_get_body_count (side.vd), ==, 1);
	edited = lrg_voxel_destructible_get_edited_chunks (side.vd);
	g_assert_cmpuint (edited->len, ==, 3);
	g_assert_true (has_chunk (edited, 0, 1, 0));
	g_clear_pointer (&edited, g_array_unref);

	/* it falls for 1.7 s (about 14 voxels) and settles where it is */
	for (i = 0; i < 200 && lrg_voxel_destructible_get_body_count (side.vd) > 0; i++)
		side_step (&side, 1);
	g_assert_cmpuint (lrg_voxel_destructible_get_body_count (side.vd), ==, 0);
	g_assert_cmpuint (solid (side.voxels, low_lo, low_hi), ==, before_low + 72);
	edited = lrg_voxel_destructible_get_edited_chunks (side.vd);
	g_assert_cmpuint (edited->len, ==, 6);
	g_assert_true (has_chunk (edited, 0, 0, 0));
	g_assert_true (has_chunk (edited, 0, 1, 0));

	/* a client gets the slab where it landed */
	snapshot = snap (&side);
	g_assert_true (lrg_destructible_load_snapshot (LRG_DESTRUCTIBLE (client.vd), snapshot, &error));
	g_assert_no_error (error);
	g_assert_cmpuint (differences (side.voxels, client.voxels, area_lo, area_hi), ==, 0);
	g_assert_cmpuint (solid (client.voxels, low_lo, low_hi), ==, before_low + 72);

	/* the baselines: both chunks back exactly */
	g_assert_cmpuint (differences (side.voxels, pristine.voxels, area_lo, area_hi), ==, 144);
	g_assert_cmpuint (lrg_voxel_destructible_restore_voxels (side.vd), ==, 2);
	g_assert_cmpuint (differences (side.voxels, pristine.voxels, area_lo, area_hi), ==, 0);
	g_assert_cmpuint (lrg_voxel_world_checksum (side.voxels), ==, lrg_voxel_world_checksum (pristine.voxels));

	side_clear (&client);
	side_clear (&pristine);
	side_clear (&side);
}

/* ==========================================================================
 * Restore
 * ========================================================================== */

/* The server blows a hole, a client gets it; the server makes the level
 * whole again; the next snapshot carries the chunks as "baseline" (13
 * bytes each) and the client that had the hole loses it, while a block
 * the client's own code placed elsewhere stays. */
static void
test_restore_carried (void)
{
	Side              server;
	Side              client;
	Side              pristine;
	g_autoptr(GBytes) holes = NULL;
	g_autoptr(GBytes) whole = NULL;
	g_autoptr(GArray) recs = NULL;
	g_autoptr(GError) error = NULL;
	guint             chunks;
	guint             i;

	side_init (&server, FALSE);
	side_init (&client, FALSE);
	side_init (&pristine, FALSE);
	lrg_voxel_world_set_voxel (client.voxels, 101, 5, 101, client.stone);

	blast (&server, 0.5, 4.5, 0.5, 3.0, 11);
	blast (&server, 31.5, 4.5, 0.5, 3.0, 12);
	side_step (&server, 20);
	holes = snap (&server);
	g_assert_true (lrg_destructible_load_snapshot (LRG_DESTRUCTIBLE (client.vd), holes, &error));
	g_assert_no_error (error);
	g_assert_cmpuint (differences (server.voxels, client.voxels, area_lo, area_hi), ==, 0);
	g_assert_cmpuint (differences (client.voxels, pristine.voxels, area_lo, area_hi), >, 0);
	chunks = lrg_voxel_destructible_get_edited_chunk_count (server.vd);
	g_assert_cmpuint (chunks, >=, 3);

	/* restore: the damage and the pieces, then the voxels */
	lrg_destructible_restore (LRG_DESTRUCTIBLE (server.vd));
	g_assert_cmpuint (lrg_voxel_destructible_restore_voxels (server.vd), >, 0);
	g_assert_cmpuint (differences (server.voxels, pristine.voxels, area_lo, area_hi), ==, 0);
	g_assert_cmpuint (lrg_voxel_world_checksum (server.voxels), ==, lrg_voxel_world_checksum (pristine.voxels));
	/* a second call finds nothing to do */
	g_assert_cmpuint (lrg_voxel_destructible_restore_voxels (server.vd), ==, 0);
	/* the chunks stay in the set */
	g_assert_cmpuint (lrg_voxel_destructible_get_edited_chunk_count (server.vd), ==, chunks);

	whole = snap (&server);
	recs = records (whole);
	g_assert_cmpuint (recs->len, ==, chunks);
	for (i = 0; i < recs->len; i++)
		g_assert_cmpuint (g_array_index (recs, Record, i).kind, ==, 0);
	g_test_message ("restore: %u chunks, %" G_GSIZE_FORMAT " bytes with the holes, %" G_GSIZE_FORMAT " bytes whole again",
	                chunks, g_bytes_get_size (holes), g_bytes_get_size (whole));
	g_assert_cmpuint (g_bytes_get_size (whole), <, g_bytes_get_size (holes));

	g_assert_true (lrg_destructible_load_snapshot (LRG_DESTRUCTIBLE (client.vd), whole, &error));
	g_assert_no_error (error);
	g_assert_cmpuint (differences (client.voxels, pristine.voxels, area_lo, area_hi), ==, 0);
	g_assert_cmpuint (lrg_voxel_destructible_get_damaged_count (client.vd), ==, 0);
	g_assert_cmpuint (lrg_voxel_world_get_voxel (client.voxels, 101, 5, 101), ==, client.stone);
	g_assert_cmpuint (lrg_voxel_destructible_get_edited_chunk_count (client.vd), ==, chunks);

	side_clear (&pristine);
	side_clear (&client);
	side_clear (&server);
}

/* A snapshot taken before an edit is the rollback of that edit (the
 * replica takes one before it applies a page): the chunk edited since
 * goes back and leaves the set; edits by other code stay. */
static void
test_rollback (void)
{
	Side              side;
	g_autoptr(GBytes) before = NULL;
	g_autoptr(GBytes) after = NULL;
	g_autoptr(GBytes) now = NULL;
	g_autoptr(GError) error = NULL;
	guint64           voxels_before;
	guint64           state_before;

	side_init (&side, FALSE);
	blast (&side, 0.5, 4.5, 0.5, 3.0, 11);
	side_step (&side, 20);
	lrg_voxel_world_set_voxel (side.voxels, 101, 5, 101, side.stone);
	before = snap (&side);
	voxels_before = lrg_voxel_world_checksum (side.voxels);
	state_before = lrg_sim_stateful_checksum (LRG_SIM_STATEFUL (side.vd));
	g_assert_cmpuint (lrg_voxel_destructible_get_edited_chunk_count (side.vd), ==, 2);

	/* an event edits a third chunk, and one already in the set */
	blast (&side, 34.5, 4.5, 0.5, 3.0, 12);
	blast (&side, 3.5, 4.5, 0.5, 2.0, 13);
	g_assert_cmpuint (lrg_voxel_destructible_get_edited_chunk_count (side.vd), ==, 3);
	g_assert_cmpuint (lrg_voxel_world_checksum (side.voxels), !=, voxels_before);
	after = snap (&side);
	g_assert_false (g_bytes_equal (before, after));

	g_assert_true (lrg_destructible_load_snapshot (LRG_DESTRUCTIBLE (side.vd), before, &error));
	g_assert_no_error (error);
	g_assert_cmpuint (lrg_voxel_world_checksum (side.voxels), ==, voxels_before);
	g_assert_cmpuint (lrg_sim_stateful_checksum (LRG_SIM_STATEFUL (side.vd)), ==, state_before);
	g_assert_cmpuint (lrg_voxel_destructible_get_edited_chunk_count (side.vd), ==, 2);
	g_assert_cmpuint (lrg_voxel_world_get_voxel (side.voxels, 101, 5, 101), ==, side.stone);
	now = snap (&side);
	g_assert_true (g_bytes_equal (before, now));

	side_clear (&side);
}

/* ==========================================================================
 * Version 1
 * ========================================================================== */

/* A block in the 0.18.0 form (crafted here, with a piece in flight)
 * loads, and loads as 0.18.0 loaded it: the voxel world's whole state
 * goes in, so the receiver equals the sender voxel by voxel and by
 * checksum, and a chunk the receiver's other code had edited goes back
 * to its original (that was 0.18.0's behaviour, and why its advice was
 * to clear the level's marks, as both sides do here). A damaged one is
 * refused and changes nothing. What is saved afterwards is version 2 and
 * carries the same world on. */
static void
test_version_1 (void)
{
	Side              server;
	Side              client;
	Side              third;
	g_autoptr(GBytes) old = NULL;
	g_autoptr(GBytes) cut = NULL;
	g_autoptr(GBytes) before = NULL;
	g_autoptr(GBytes) now = NULL;
	g_autoptr(GBytes) next = NULL;
	g_autoptr(GArray) recs = NULL;
	g_autoptr(GError) error = NULL;
	guint64           voxels_before;
	guint             i;

	side_init (&server, TRUE);
	side_init (&client, TRUE);
	side_init (&third, TRUE);
	fill (&server, 10, 1, 10, 12, 12, 12, server.stone);
	fill (&client, 10, 1, 10, 12, 12, 12, client.stone);
	fill (&third, 10, 1, 10, 12, 12, 12, third.stone);
	clear_marks (server.voxels);
	clear_marks (client.voxels);
	clear_marks (third.voxels);

	blast (&server, 0.5, 4.5, 0.5, 3.0, 11);
	side_step (&server, 4);
	blast (&server, 11.5, 1.5, 11.5, 3.0, 12);
	side_step (&server, 20);
	g_assert_cmpuint (lrg_voxel_destructible_get_body_count (server.vd), >, 0);
	old = v1_block (&server);
	g_assert_cmpuint (read_u32 (old, 4), ==, 1);

	/* the receiver's other code edited the hut */
	lrg_voxel_world_set_voxel (client.voxels, 101, 5, 101, client.stone);
	before = snap (&client);
	voxels_before = lrg_voxel_world_checksum (client.voxels);

	/* cut short, and with one byte damaged: refused, nothing changed */
	cut = g_bytes_new_from_bytes (old, 0, g_bytes_get_size (old) - 9);
	g_assert_false (lrg_destructible_load_snapshot (LRG_DESTRUCTIBLE (client.vd), cut, &error));
	g_assert_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_CORRUPT);
	g_clear_error (&error);
	{
		/* the own state's magic, resealed: refused by the state loader
		 * after the voxels went in; they are put back */
		const guint8      wrong[1] = { 0x00 };
		g_autoptr(GBytes) bad = patched (old, 12, wrong, 1);

		g_assert_false (lrg_destructible_load_snapshot (LRG_DESTRUCTIBLE (client.vd), bad, &error));
		g_assert_nonnull (error);
		g_clear_error (&error);
	}
	g_assert_cmpuint (lrg_voxel_world_checksum (client.voxels), ==, voxels_before);
	now = snap (&client);
	g_assert_true (g_bytes_equal (before, now));

	/* the block itself */
	g_assert_true (lrg_destructible_load_snapshot (LRG_DESTRUCTIBLE (client.vd), old, &error));
	g_assert_no_error (error);
	g_assert_cmpuint (differences (server.voxels, client.voxels, area_lo, area_hi), ==, 0);
	g_assert_cmpuint (lrg_voxel_world_checksum (server.voxels), ==, lrg_voxel_world_checksum (client.voxels));
	g_assert_cmpuint (lrg_sim_stateful_checksum (LRG_SIM_STATEFUL (server.vd)), ==,
	                  lrg_sim_stateful_checksum (LRG_SIM_STATEFUL (client.vd)));
	g_assert_cmpuint (lrg_voxel_destructible_get_body_count (client.vd), ==,
	                  lrg_voxel_destructible_get_body_count (server.vd));
	g_assert_cmpuint (lrg_voxel_world_get_edit_count (client.voxels), ==, lrg_voxel_world_get_edit_count (server.voxels));
	/* 0.18.0: the receiver's own modified chunk is not in the block and
	 * goes back to its original */
	g_assert_cmpuint (lrg_voxel_world_get_voxel (client.voxels, 101, 5, 101), ==, 0);

	/* what the client saves now is version 2; it names the world's
	 * modified chunks without a baseline (kind 2) and a third process
	 * gets the same voxels from it */
	next = snap (&client);
	recs = records (next);
	g_assert_cmpuint (recs->len, >, 0);
	for (i = 0; i < recs->len; i++)
		g_assert_cmpuint (g_array_index (recs, Record, i).kind, ==, 2);
	g_assert_true (lrg_destructible_load_snapshot (LRG_DESTRUCTIBLE (third.vd), next, &error));
	g_assert_no_error (error);
	g_assert_cmpuint (differences (server.voxels, third.voxels, area_lo, area_hi), ==, 0);
	g_assert_cmpuint (lrg_voxel_destructible_get_body_count (third.vd), ==,
	                  lrg_voxel_destructible_get_body_count (server.vd));

	side_clear (&third);
	side_clear (&client);
	side_clear (&server);
}

/* A destructible that has edited nothing and is given a state
 * (LrgSimStateful, as a loaded game does, with the voxel world's) cannot
 * know which chunks were its own: its next snapshot adopts the chunks
 * the world marks modified, which is what 0.18.0 carried. */
static void
test_state_load_adopts (void)
{
	Side                      server;
	Side                      loaded;
	Side                      client;
	g_autoptr(GBytes)         own = NULL;
	g_autoptr(GBytes)         world = NULL;
	g_autoptr(GBytes)         snapshot = NULL;
	g_autoptr(LrgStateBuffer) own_buffer = NULL;
	g_autoptr(LrgStateBuffer) world_buffer = NULL;
	g_autoptr(GArray)         recs = NULL;
	g_autoptr(GArray)         modified = NULL;
	g_autoptr(GError)         error = NULL;
	guint                     i;

	side_init (&server, TRUE);
	side_init (&loaded, TRUE);
	side_init (&client, TRUE);
	blast (&server, 0.5, 4.5, 0.5, 3.0, 11);
	side_step (&server, 20);
	own = state_bytes (server.vd);
	world = state_bytes (server.voxels);

	/* the destructible's state first, the world's after: no fixed order */
	own_buffer = lrg_state_buffer_new_from_bytes (own);
	world_buffer = lrg_state_buffer_new_from_bytes (world);
	g_assert_true (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (loaded.vd), own_buffer, &error));
	g_assert_no_error (error);
	g_assert_true (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (loaded.voxels), world_buffer, &error));
	g_assert_no_error (error);
	g_assert_cmpuint (lrg_voxel_destructible_get_edited_chunk_count (loaded.vd), ==, 0);

	snapshot = snap (&loaded);
	recs = records (snapshot);
	modified = lrg_voxel_world_get_modified_chunks (loaded.voxels);
	g_assert_cmpuint (recs->len, ==, modified->len / 3);
	g_assert_cmpuint (recs->len, >=, 2);
	for (i = 0; i < recs->len; i++)
		g_assert_cmpuint (g_array_index (recs, Record, i).kind, ==, 2);
	g_assert_cmpuint (lrg_voxel_destructible_get_edited_chunk_count (loaded.vd), ==, recs->len);
	/* nothing to give back without a baseline */
	g_assert_cmpuint (lrg_voxel_destructible_restore_voxels (loaded.vd), ==, 0);

	g_assert_true (lrg_destructible_load_snapshot (LRG_DESTRUCTIBLE (client.vd), snapshot, &error));
	g_assert_no_error (error);
	g_assert_cmpuint (differences (server.voxels, client.voxels, area_lo, area_hi), ==, 0);
	g_assert_cmpuint (lrg_voxel_world_checksum (server.voxels), ==, lrg_voxel_world_checksum (client.voxels));

	side_clear (&client);
	side_clear (&loaded);
	side_clear (&server);
}

/* ==========================================================================
 * Hostile bytes
 * ========================================================================== */

/* The receiver has holes, a piece in flight and edits elsewhere of its
 * own, so any part of a load that went in would show. Every refused
 * block leaves its snapshot byte for byte and its world's checksum as
 * they were. */
static void
test_hostile (void)
{
	Side               a;
	Side               b;
	g_autoptr(GBytes)  snapshot = NULL;
	g_autoptr(GBytes)  before = NULL;
	g_autoptr(GArray)  recs = NULL;
	g_autoptr(GError)  error = NULL;
	const guint8      *data;
	guint64            voxels_before;
	gsize              n = 0;
	gsize              own_len;
	gsize              block_len;
	gsize              i;
	guint              refused = 0;
	guint              accepted = 0;
	Record            *first;
	Record            *second;

	side_init (&a, FALSE);
	side_init (&b, FALSE);
	fill (&a, 10, 1, 10, 12, 12, 12, a.stone);
	fill (&b, 10, 1, 10, 12, 12, 12, b.stone);
	blast (&a, 0.5, 4.5, 0.5, 3.0, 11);
	blast (&a, 11.5, 1.5, 11.5, 3.0, 12);
	side_step (&a, 20);
	g_assert_cmpuint (lrg_voxel_destructible_get_body_count (a.vd), >, 0);
	snapshot = snap (&a);
	data = g_bytes_get_data (snapshot, &n);
	own_len = read_u32 (snapshot, 8);
	block_len = read_u32 (snapshot, 12 + own_len);
	recs = records (snapshot);
	g_assert_cmpuint (recs->len, >=, 2);
	first = &g_array_index (recs, Record, 0);
	second = &g_array_index (recs, Record, 1);
	g_assert_cmpuint (first->kind, ==, 1);
	/* pieces that are alone in their dynamics world (this level has no
	 * collision): the version 2 block, as 0.18.1 to 0.24.0 wrote it */
	g_assert_cmpuint (read_u32 (snapshot, 4), ==, 2);
	g_assert_cmpuint (n, ==, 20 + own_len + block_len + 28 * (gsize) lrg_voxel_destructible_get_body_count (a.vd) + 8);

	/* the receiver's own, different damage, and an edit elsewhere */
	blast (&b, 31.5, 5.0, 0.5, 3.0, 21);
	blast (&b, 11.5, 1.5, 11.5, 3.0, 22);
	side_step (&b, 20);
	lrg_voxel_world_set_voxel (b.voxels, 101, 5, 101, b.stone);
	g_assert_cmpuint (lrg_voxel_destructible_get_body_count (b.vd), >, 0);
	before = snap (&b);
	voxels_before = lrg_voxel_world_checksum (b.voxels);

#define UNCHANGED() \
	G_STMT_START { \
		g_autoptr(GBytes) now_ = snap (&b); \
		g_assert_true (g_bytes_equal (before, now_)); \
		g_assert_cmpuint (lrg_voxel_world_checksum (b.voxels), ==, voxels_before); \
	} G_STMT_END
#define REFUSED(bytes) \
	G_STMT_START { \
		g_assert_false (lrg_destructible_load_snapshot (LRG_DESTRUCTIBLE (b.vd), (bytes), &error)); \
		g_assert_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_CORRUPT); \
		g_clear_error (&error); \
		UNCHANGED (); \
		refused++; \
	} G_STMT_END

	/* truncation at every 7th byte, and the last 16 one by one */
	for (i = 0; i < n; i += (i + 16 >= n) ? 1 : 7)
	{
		g_autoptr(GBytes) part = g_bytes_new_from_bytes (snapshot, 0, i);

		REFUSED (part);
	}
	/* a flipped checksum: each of its 8 bytes; and a flipped byte the
	 * checksum catches, every 13th */
	for (i = 0; i < 8; i++)
	{
		g_autofree guint8 *copy = g_memdup2 (data, n);
		g_autoptr(GBytes)  bad = NULL;

		copy[n - 8 + i] ^= 0x01;
		bad = g_bytes_new (copy, n);
		REFUSED (bad);
	}
	for (i = 0; i < n - 8; i += 13)
	{
		g_autofree guint8 *copy = g_memdup2 (data, n);
		g_autoptr(GBytes)  bad = NULL;

		copy[i] ^= 0x10;
		bad = g_bytes_new (copy, n);
		REFUSED (bad);
	}

	/* from here on the checksum is made right: the loader's own checks */

	/* a chunk key the world cannot hold (2^20 is one past the range),
	 * the same chunk twice, chunks out of order */
	{
		g_autoptr(GBytes) far_x = patched_u32 (snapshot, first->at, 1u << 20);
		g_autoptr(GBytes) far_y = patched_u32 (snapshot, first->at + 4, (guint32) -(1 << 20) - 1);
		g_autoptr(GBytes) huge_z = patched_u32 (snapshot, first->at + 8, 0x7fffffffu);
		g_autoptr(GBytes) twice = patched (snapshot, second->at, data + first->at, 12);
		guint8            swap[12];
		g_autoptr(GBytes) half = NULL;
		g_autoptr(GBytes) unordered = NULL;

		REFUSED (far_x);
		REFUSED (far_y);
		REFUSED (huge_z);
		REFUSED (twice);
		memcpy (swap, data + second->at, 12);
		half = patched (snapshot, first->at, swap, 12);
		memcpy (swap, data + first->at, 12);
		unordered = patched (half, second->at, swap, 12);
		REFUSED (unordered);
	}
	/* a block id the registry does not know (the palette's first id), a
	 * kind that does not exist, a content format that does not exist */
	{
		const guint8      id[2] = { 0x04, 0x00 };        /* ids are 0 .. 3 here */
		const guint8      top[2] = { 0xff, 0xff };
		const guint8      kind[1] = { 0x03 };
		const guint8      format[1] = { 0x02 };
		const guint8      modes[1] = { 0xf1 };
		g_autoptr(GBytes) bad_id = patched (snapshot, first->content + 4, id, 2);
		g_autoptr(GBytes) top_id = patched (snapshot, first->content + 4, top, 2);
		g_autoptr(GBytes) bad_kind = patched (snapshot, first->at + 12, kind, 1);
		g_autoptr(GBytes) bad_format = patched (snapshot, first->content, format, 1);
		g_autoptr(GBytes) bad_modes = patched (snapshot, first->content + 1, modes, 1);

		REFUSED (bad_id);
		REFUSED (top_id);
		REFUSED (bad_kind);
		REFUSED (bad_format);
		REFUSED (bad_modes);
	}
	/* oversized counts and lengths: chunks, a content length, a palette,
	 * the own state, the chunk block, the poses */
	{
		const guint8      palette[2] = { 0xff, 0xff };
		const guint8      empty[2] = { 0x00, 0x00 };
		g_autoptr(GBytes) all_chunks = patched_u32 (snapshot, 16 + own_len, 0xffffffffu);
		g_autoptr(GBytes) many_chunks = patched_u32 (snapshot, 16 + own_len, 65537);
		g_autoptr(GBytes) one_more = patched_u32 (snapshot, 16 + own_len, recs->len + 1);
		g_autoptr(GBytes) one_less = patched_u32 (snapshot, 16 + own_len, recs->len - 1);
		g_autoptr(GBytes) long_content = patched_u32 (snapshot, first->content - 4, 0x7fffffffu);
		g_autoptr(GBytes) short_content = patched_u32 (snapshot, first->content - 4, (guint32) first->length - 1);
		g_autoptr(GBytes) big_palette = patched (snapshot, first->content + 2, palette, 2);
		g_autoptr(GBytes) no_palette = patched (snapshot, first->content + 2, empty, 2);
		g_autoptr(GBytes) long_own = patched_u32 (snapshot, 8, 0xfffffff0u);
		g_autoptr(GBytes) long_block = patched_u32 (snapshot, 12 + own_len, 0xfffffff0u);
		g_autoptr(GBytes) short_block = patched_u32 (snapshot, 12 + own_len, (guint32) block_len - 1);
		g_autoptr(GBytes) many_poses = patched_u32 (snapshot, 16 + own_len + block_len, 0x10000000u);

		REFUSED (all_chunks);
		REFUSED (many_chunks);
		REFUSED (one_more);
		REFUSED (one_less);
		REFUSED (long_content);
		REFUSED (short_content);
		REFUSED (big_palette);
		REFUSED (no_palette);
		REFUSED (long_own);
		REFUSED (long_block);
		REFUSED (short_block);
		REFUSED (many_poses);
	}
	/* the container: magic, a version 2 block numbered 3 (it has no
	 * contacts block), a version that does not exist; the own state (its
	 * magic), refused by its loader AFTER the chunks went in: they are
	 * put back; a pose far from where the state puts the piece, found
	 * later still */
	{
		const guint8      x[1] = { 0x00 };
		g_autoptr(GBytes) magic = patched (snapshot, 0, x, 1);
		g_autoptr(GBytes) version = patched_u32 (snapshot, 4, 3);
		g_autoptr(GBytes) no_version = patched_u32 (snapshot, 4, 4);
		g_autoptr(GBytes) bad_own = patched (snapshot, 12, x, 1);
		gsize             pose = 20 + own_len + block_len;
		guint8            flip[1];
		g_autoptr(GBytes) far_away = NULL;

		flip[0] = data[pose + 3] ^ 0x04;     /* exponent of centre.x */
		far_away = patched (snapshot, pose + 3, flip, 1);
		REFUSED (magic);
		REFUSED (version);
		REFUSED (no_version);
		REFUSED (bad_own);
		REFUSED (far_away);
	}
	/* every byte of the first chunk's content, one at a time, resealed:
	 * most make another well-formed content (accepted: then the receiver
	 * is put back), the rest must be refused without a trace */
	for (i = 0; i < first->length; i++)
	{
		guint8            flip[1];
		g_autoptr(GBytes) bad = NULL;

		flip[0] = data[first->content + i] ^ 0x01;
		bad = patched (snapshot, first->content + i, flip, 1);
		if (lrg_destructible_load_snapshot (LRG_DESTRUCTIBLE (b.vd), bad, &error))
		{
			accepted++;
			g_assert_true (lrg_destructible_load_snapshot (LRG_DESTRUCTIBLE (b.vd), before, &error));
			g_assert_no_error (error);
		}
		else
		{
			g_assert_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_CORRUPT);
			g_clear_error (&error);
			refused++;
		}
		UNCHANGED ();
	}
#undef REFUSED
#undef UNCHANGED
	g_test_message ("hostile: %u blocks refused, %u resealed content flips were other valid content", refused, accepted);
	g_assert_cmpuint (refused, >, 100);

	/* the control: the snapshot itself loads */
	g_assert_true (lrg_destructible_load_snapshot (LRG_DESTRUCTIBLE (b.vd), snapshot, &error));
	g_assert_no_error (error);
	g_assert_cmpuint (differences (a.voxels, b.voxels, area_lo, area_hi), ==, 0);
	g_assert_cmpuint (lrg_voxel_world_get_voxel (b.voxels, 101, 5, 101), ==, b.stone);

	side_clear (&b);
	side_clear (&a);
}

/* ==========================================================================
 * A late joiner, through the replicator and the replica
 * ========================================================================== */

static void
test_late_joiner (void)
{
	Side                                   server_side;
	Side                                   late_side;
	Side                                   pristine;
	g_autoptr(LrgMmoDestructionReplicator) server = NULL;
	g_autoptr(LrgMmoDestructionReplica)    late = NULL;
	guint64                                snapshots = 0;
	guint64                                events = 0;
	guint                                  i;

	side_init (&server_side, FALSE);
	side_init (&late_side, FALSE);
	side_init (&pristine, FALSE);
	fill (&server_side, 10, 1, 10, 12, 12, 12, server_side.stone);
	fill (&late_side, 10, 1, 10, 12, 12, 12, late_side.stone);
	g_object_set (late_side.world, "contact-damage", FALSE, NULL);
	server = lrg_mmo_destruction_replicator_new (server_side.world, ZONE);
	/* nothing retained: whoever comes later needs the snapshot */
	g_object_set (server, "max-events-per-destructible", 0u, NULL);

	/* each side's other code edits its own hut */
	fill (&server_side, 98, 1, 98, 98, 4, 105, 0);
	lrg_voxel_world_set_voxel (late_side.voxels, 101, 5, 101, late_side.stone);
	lrg_voxel_world_set_voxel (late_side.voxels, 102, 5, 101, late_side.wood);

	/* holes in the wall and the tower's foot; the server lives on */
	blast (&server_side, 0.5, 4.5, 0.5, 3.0, 11);
	side_step (&server_side, 4);
	blast (&server_side, 11.5, 1.5, 11.5, 3.0, 12);
	for (i = 0; i < 30; i++)
	{
		side_step (&server_side, 1);
		lrg_mmo_destruction_replicator_refresh (server);
	}
	g_assert_cmpuint (differences (server_side.voxels, late_side.voxels, area_lo, area_hi), >, 0);
	g_assert_cmpuint (lrg_voxel_destructible_get_body_count (server_side.vd), >, 0);

	late = lrg_mmo_destruction_replica_new (late_side.world, ZONE);
	pump (server, late, 7);
	lrg_mmo_destruction_replica_get_counters (late, NULL, &events, &snapshots, NULL);
	g_assert_cmpuint (events, ==, 0);
	g_assert_cmpuint (snapshots, ==, 1);

	/* inside the destructible: the server's world voxel by voxel, its
	 * state, its pieces */
	g_assert_cmpuint (differences (server_side.voxels, late_side.voxels, area_lo, area_hi), ==, 0);
	g_assert_cmpuint (lrg_sim_stateful_checksum (LRG_SIM_STATEFUL (server_side.vd)), ==,
	                  lrg_sim_stateful_checksum (LRG_SIM_STATEFUL (late_side.vd)));
	g_assert_cmpuint (lrg_voxel_destructible_get_body_count (server_side.vd), ==,
	                  lrg_voxel_destructible_get_body_count (late_side.vd));
	/* outside it: the late joiner's own hut, not the server's */
	g_assert_cmpuint (lrg_voxel_world_get_voxel (late_side.voxels, 101, 5, 101), ==, late_side.stone);
	g_assert_cmpuint (lrg_voxel_world_get_voxel (late_side.voxels, 102, 5, 101), ==, late_side.wood);
	g_assert_cmpuint (differences (late_side.voxels, pristine.voxels, hut_lo, hut_hi), ==, 2);
	g_assert_cmpuint (differences (server_side.voxels, pristine.voxels, hut_lo, hut_hi), ==, 32);

	/* and both go on alike: pieces fall, settle back as voxels */
	for (i = 0; i < 240; i++)
	{
		side_step (&server_side, 1);
		side_step (&late_side, 1);
		g_assert_cmpuint (lrg_sim_stateful_checksum (LRG_SIM_STATEFUL (server_side.vd)), ==,
		                  lrg_sim_stateful_checksum (LRG_SIM_STATEFUL (late_side.vd)));
	}
	g_assert_cmpuint (differences (server_side.voxels, late_side.voxels, area_lo, area_hi), ==, 0);
	g_assert_cmpuint (differences (late_side.voxels, pristine.voxels, hut_lo, hut_hi), ==, 2);

	/* the server restores the level: the late joiner's holes close */
	lrg_destructible_restore (LRG_DESTRUCTIBLE (server_side.vd));
	lrg_voxel_destructible_restore_voxels (server_side.vd);
	lrg_mmo_destruction_replicator_mark_changed (server, VOXEL_ID);
	lrg_mmo_destruction_replicator_refresh (server);
	pump (server, late, 7);
	lrg_mmo_destruction_replica_get_counters (late, NULL, NULL, &snapshots, NULL);
	g_assert_cmpuint (snapshots, ==, 2);
	g_assert_cmpuint (differences (server_side.voxels, late_side.voxels, area_lo, area_hi), ==, 0);
	g_assert_cmpuint (solid (late_side.voxels, area_lo, area_hi), ==, solid (pristine.voxels, area_lo, area_hi) + 108);
	g_assert_cmpuint (differences (late_side.voxels, pristine.voxels, hut_lo, hut_hi), ==, 2);

	g_clear_object (&late);
	g_clear_object (&server);
	side_clear (&pristine);
	side_clear (&late_side);
	side_clear (&server_side);
}

/* ==========================================================================
 * Pieces in contact (version 3, 0.24.1)
 * ========================================================================== */

/* How a side keeps its LrgVoxelCollider current. */
typedef enum
{
	/* LrgVoxelCollider:immediate and nothing else: the library's way
	 * (0.24.1). The collider rebuilds a changed chunk inside the world's
	 * notification, also in the middle of a snapshot load, and replaces
	 * a body only when its triangles changed. */
	GROUND_IMMEDIATE,
	/* by hand, as hosts had to before the property: a chunk-changed
	 * handler of the host's own that calls lrg_voxel_collider_update() */
	GROUND_HANDLER,
	/* by hand, once a tick after the destruction world's step. A snapshot
	 * load then leaves the chunks it changed with their old bodies, and
	 * such a host loads, updates the collider and loads again. */
	GROUND_PER_TICK
} GroundMode;

/* A side whose pieces have something to land on: the level's voxels as
 * collision (an LrgVoxelCollider on the side's dynamics world). */
typedef struct
{
	Side              side;
	LrgVoxelCollider *collider;
	gulong            handler;
	GroundMode        mode;
} Ground;

static void
on_ground_chunk_changed (LrgVoxelWorld *world,
                         gint           cx,
                         gint           cy,
                         gint           cz,
                         gpointer       user_data)
{
	/* connected after the collider's own handler, which queued the chunk */
	lrg_voxel_collider_update (LRG_VOXEL_COLLIDER (user_data), 0);
}

/* ground_init:
 * The level of side_init() and three towers of different heights on its
 * bedrock floor, with collision. */
static void
ground_init (Ground     *ground,
             GroundMode  mode)
{
	Side *side = &ground->side;

	side_init (side, TRUE);
	ground->mode = mode;
	ground->handler = 0;
	fill (side, 10, 1, 10, 12, 12, 12, side->stone);
	fill (side, 20, 1, 20, 22, 14, 22, side->stone);
	fill (side, 30, 1, 10, 32, 10, 12, side->stone);
	clear_marks (side->voxels);
	ground->collider = lrg_voxel_collider_new (side->voxels);
	lrg_voxel_collider_set_dynamics (ground->collider, side->dynamics);
	if (mode == GROUND_IMMEDIATE)
	{
		/* all a host does */
		g_object_set (ground->collider, "immediate", TRUE, NULL);
		g_assert_true (lrg_voxel_collider_is_idle (ground->collider));
		return;
	}
	lrg_voxel_collider_update (ground->collider, 0);
	if (mode == GROUND_HANDLER)
		ground->handler = g_signal_connect (side->voxels, "chunk-changed", G_CALLBACK (on_ground_chunk_changed),
		                                    ground->collider);
}

/* ground_load:
 * A snapshot into a side, as its kind of host loads one. */
static gboolean
ground_load (Ground  *ground,
             GBytes  *snapshot,
             GError **error)
{
	if (!lrg_destructible_load_snapshot (LRG_DESTRUCTIBLE (ground->side.vd), snapshot, error))
		return FALSE;
	if (ground->mode != GROUND_PER_TICK)
		return TRUE;
	/* the chunks are in, their bodies are not: the collider catches up,
	 * and the second load (which finds the voxels as they should be and
	 * touches no chunk) puts the pieces on the bodies that stay */
	lrg_voxel_collider_update (ground->collider, 0);
	return lrg_destructible_load_snapshot (LRG_DESTRUCTIBLE (ground->side.vd), snapshot, error);
}

static void
ground_clear (Ground *ground)
{
	if (ground->handler != 0)
		g_signal_handler_disconnect (ground->side.voxels, ground->handler);
	lrg_voxel_collider_set_dynamics (ground->collider, NULL);
	g_clear_object (&ground->collider);
	side_clear (&ground->side);
}

/* the feet of the three towers, blown out one after the other */
static void
ground_blast (Ground *ground,
              guint   tower)
{
	static const gdouble at[3][3] = { { 11.5, 1.5, 11.5 }, { 21.5, 1.5, 21.5 }, { 31.5, 1.5, 11.5 } };

	g_assert_cmpuint (tower, <, 3);
	blast (&ground->side, at[tower][0], at[tower][1], at[tower][2], 3.0, 12 + tower);
}

/* ground_run:
 * The ticks @from .. @to - 1 of the one story every side of these tests
 * lives: the feet of the towers go at ticks 0, 30 and 60 (events that
 * reach every side that is there to hear them), and each tick steps the
 * dynamics and then the destruction world (and then, on a side that
 * does it once a tick, brings the collider up to date: a snapshot is
 * always taken with the collider idle). */
static void
ground_run (Ground *ground,
            guint   from,
            guint   to)
{
	guint tick;

	for (tick = from; tick < to; tick++)
	{
		if (tick == 0 || tick == 30 || tick == 60)
			ground_blast (ground, tick / 30);
		side_step (&ground->side, 1);
		if (ground->mode == GROUND_PER_TICK)
			lrg_voxel_collider_update (ground->collider, 0);
		if (ground->mode == GROUND_IMMEDIATE)
			g_assert_true (lrg_voxel_collider_is_idle (ground->collider));
	}
}

/* ground_census:
 * How the side's pieces are doing after its last step: how many there
 * are, how many of them sleep, how many touched something in that step,
 * and how many manifolds the dynamics world holds. */
static guint
ground_census (Ground *ground,
               guint  *asleep,
               guint  *touching,
               guint  *manifolds)
{
	guint n = lrg_voxel_destructible_get_body_count (ground->side.vd);
	guint contacts = lrg_dynamics_world_get_contact_count (ground->side.dynamics);
	guint i;
	guint k;

	*asleep = 0;
	*touching = 0;
	for (i = 0; i < n; i++)
	{
		LrgVoxelBody *body = lrg_voxel_destructible_get_body (ground->side.vd, i);
		guint         id = lrg_voxel_body_get_body_id (body);
		gboolean      sleeping = FALSE;

		g_assert_true (lrg_dynamics_world_get_sleeping (ground->side.dynamics, id, &sleeping, NULL));
		if (sleeping)
			(*asleep)++;
		for (k = 0; k < contacts; k++)
		{
			LrgDynamicsContactKind kind;
			guint                  a = 0;
			guint                  b = 0;
			gfloat                 point[3];
			gfloat                 normal[3];
			gfloat                 depth = 0.0f;

			g_assert_true (lrg_dynamics_world_get_contact (ground->side.dynamics, k, &kind, &a, &b, point, normal, &depth,
			                                               NULL));
			if (a == id || b == id)
			{
				(*touching)++;
				break;
			}
		}
	}
	*manifolds = lrg_dynamics_world_get_manifold_count (ground->side.dynamics);
	return n;
}

/* contacts_at:
 * Where the contacts block of a version 3 snapshot starts (its length
 * field): after the own state, the chunk block and the pose list. */
static gsize
contacts_at (GBytes *snapshot)
{
	gsize at;

	g_assert_cmpuint (read_u32 (snapshot, 0), ==, 0x5356524cu);
	g_assert_cmpuint (read_u32 (snapshot, 4), ==, 3);
	at = 12 + (gsize) read_u32 (snapshot, 8);
	at += 4 + (gsize) read_u32 (snapshot, at);
	at += 4 + 28 * (gsize) read_u32 (snapshot, at);
	g_assert_cmpuint (at + 4 + read_u32 (snapshot, at) + 8, ==, g_bytes_get_size (snapshot));
	return at;
}

/* v2_form:
 * A snapshot as 0.18.1 to 0.24.0 wrote it: a version 2 block is that
 * already; a version 3 block loses its contacts block and is numbered
 * 2 (everything before the contacts block is the version 2 layout, byte
 * for byte), with the checksum made right. */
static GBytes *
v2_form (GBytes *snapshot)
{
	gsize         n = 0;
	const guint8 *data = g_bytes_get_data (snapshot, &n);
	guint8       *copy;
	gsize         keep;

	if (read_u32 (snapshot, 4) == 2)
		return g_bytes_ref (snapshot);
	keep = contacts_at (snapshot);
	copy = g_malloc (keep + 8);
	memcpy (copy, data, keep);
	copy[4] = 2;
	return seal (copy, keep + 8);
}

/* assert_in_step:
 * Two sides are the same to the bit: the destructible's state, each
 * piece's transform, velocities and sleep, the manifolds the dynamics
 * worlds hold, and the whole snapshot (which holds the state, the
 * edited chunks' voxels, the stored poses and, in version 3, the
 * solver's memory of every pair: points, impulses, order, ranks). */
static void
assert_in_step (Ground      *server,
                Ground      *other,
                const gchar *who,
                guint        tick)
{
	g_autoptr(GBytes) mine = snap (&server->side);
	g_autoptr(GBytes) theirs = snap (&other->side);
	guint             n = lrg_voxel_destructible_get_body_count (server->side.vd);
	guint             i;

	if (lrg_sim_stateful_checksum (LRG_SIM_STATEFUL (server->side.vd)) !=
	    lrg_sim_stateful_checksum (LRG_SIM_STATEFUL (other->side.vd)))
		g_error ("%s: the state checksums differ at tick %u", who, tick);
	if (lrg_voxel_destructible_get_body_count (other->side.vd) != n)
		g_error ("%s: %u pieces, the server has %u, at tick %u", who,
		         lrg_voxel_destructible_get_body_count (other->side.vd), n, tick);
	for (i = 0; i < n; i++)
	{
		LrgVoxelBody *a = lrg_voxel_destructible_get_body (server->side.vd, i);
		LrgVoxelBody *b = lrg_voxel_destructible_get_body (other->side.vd, i);
		guint         ia = lrg_voxel_body_get_body_id (a);
		guint         ib = lrg_voxel_body_get_body_id (b);
		gfloat        ma[16];
		gfloat        mb[16];
		gfloat        va[6];
		gfloat        vb[6];
		gboolean      sa = FALSE;
		gboolean      sb = FALSE;

		lrg_voxel_body_get_transform (a, ma);
		lrg_voxel_body_get_transform (b, mb);
		if (memcmp (ma, mb, sizeof ma) != 0)
			g_error ("%s: piece %u stands elsewhere at tick %u", who, i, tick);
		g_assert_true (lrg_dynamics_world_get_linear_velocity (server->side.dynamics, ia, va, NULL));
		g_assert_true (lrg_dynamics_world_get_angular_velocity (server->side.dynamics, ia, va + 3, NULL));
		g_assert_true (lrg_dynamics_world_get_linear_velocity (other->side.dynamics, ib, vb, NULL));
		g_assert_true (lrg_dynamics_world_get_angular_velocity (other->side.dynamics, ib, vb + 3, NULL));
		if (memcmp (va, vb, sizeof va) != 0)
			g_error ("%s: piece %u moves otherwise at tick %u", who, i, tick);
		g_assert_true (lrg_dynamics_world_get_sleeping (server->side.dynamics, ia, &sa, NULL));
		g_assert_true (lrg_dynamics_world_get_sleeping (other->side.dynamics, ib, &sb, NULL));
		if (sa != sb)
			g_error ("%s: piece %u sleeps on one side only at tick %u", who, i, tick);
	}
	if (lrg_dynamics_world_get_manifold_count (server->side.dynamics) !=
	    lrg_dynamics_world_get_manifold_count (other->side.dynamics))
		g_error ("%s: %u manifolds, the server has %u, at tick %u", who,
		         lrg_dynamics_world_get_manifold_count (other->side.dynamics),
		         lrg_dynamics_world_get_manifold_count (server->side.dynamics), tick);
	if (!g_bytes_equal (mine, theirs))
	{
		gsize         na = 0;
		gsize         nb = 0;
		const guint8 *da = g_bytes_get_data (mine, &na);
		const guint8 *db = g_bytes_get_data (theirs, &nb);
		gsize         at = 0;

		while (at < na && at < nb && da[at] == db[at])
			at++;
		g_error ("%s: the snapshots differ at tick %u (byte %" G_GSIZE_FORMAT " of %" G_GSIZE_FORMAT " and %"
		         G_GSIZE_FORMAT "; version %u and %u)", who, tick, at, na, nb, read_u32 (mine, 4), read_u32 (theirs, 4));
	}
}

/* what a joiner's moment must look like, so that a case is what its
 * name says */
typedef struct
{
	const gchar *name;
	guint        tick;        /* the snapshot is taken after this many ticks */
	guint        pieces;      /* pieces in flight then, exactly */
	guint        min_air;     /* of them touching nothing, at least */
	guint        min_touch;   /* touching something and awake, at least */
	guint        min_asleep;  /* asleep, at least */
	gdouble      lifetime;    /* debris-lifetime of every side */
	guint        max_debris;  /* max-debris of every side */
	GroundMode   mode;        /* how every side keeps its collider current */
} JoinCase;

/* ground_story:
 * A side of a case, at tick 0. */
static void
ground_story (Ground         *ground,
              const JoinCase *c)
{
	ground_init (ground, c->mode);
	g_object_set (ground->side.vd, "debris-lifetime", c->lifetime, "max-debris", c->max_debris, NULL);
}

/* late_join:
 * One late joiner. The server lives @c->tick ticks; a second process
 * with the level as it was built loads the server's snapshot, directly
 * (lrg_destructible_load_snapshot(), no replicator), and from then on gets nothing but the events every side gets (a blast
 * that is still to come). After every step until the last piece has
 * gone back into the world as voxels, and a while longer, it is the
 * server to the bit. Returns how many steps a third process that loaded
 * the same snapshot WITHOUT its contacts block (the version 2 form)
 * stayed with the server, or G_MAXUINT when it never parted. */
static guint
late_join (const JoinCase *c)
{
	Ground             server;
	Ground             late;
	Ground             cold;
	g_autoptr(GBytes)  snapshot = NULL;
	g_autoptr(GBytes)  old_form = NULL;
	g_autoptr(GBytes)  cold_form = NULL;
	g_autoptr(GBytes)  cold_snapshot = NULL;
	g_autoptr(GError)  error = NULL;
	guint              asleep = 0;
	guint              touching = 0;
	guint              manifolds = 0;
	guint              pieces;
	guint              parted = G_MAXUINT;
	guint              quiet = 0;
	guint              tick;

	ground_story (&server, c);
	ground_story (&late, c);
	ground_story (&cold, c);
	/* a client: damage reaches it as events, not from its own contacts */
	g_object_set (late.side.world, "contact-damage", FALSE, NULL);
	g_object_set (cold.side.world, "contact-damage", FALSE, NULL);

	ground_run (&server, 0, c->tick);
	pieces = ground_census (&server, &asleep, &touching, &manifolds);
	g_test_message ("%s: tick %u: %u pieces, %u touching (%u asleep), %u manifolds", c->name, c->tick, pieces, touching,
	                asleep, manifolds);
	g_assert_cmpuint (pieces, ==, c->pieces);
	g_assert_cmpuint (pieces - touching, >=, c->min_air);
	g_assert_cmpuint (touching - MIN (asleep, touching), >=, c->min_touch);
	g_assert_cmpuint (asleep, >=, c->min_asleep);

	snapshot = snap (&server.side);
	g_assert_cmpuint (read_u32 (snapshot, 4), ==, 3);
	g_assert_true (ground_load (&late, snapshot, &error));
	g_assert_no_error (error);
	assert_in_step (&server, &late, c->name, c->tick);
	g_assert_cmpuint (differences (server.side.voxels, late.side.voxels, area_lo, area_hi), ==, 0);

	/* the control: the same snapshot in the form before version 3. It
	 * loads, and gives the same state, voxels and poses; what it lacks
	 * shows later, if at all */
	old_form = v2_form (snapshot);
	g_assert_cmpuint (read_u32 (old_form, 4), ==, 2);
	g_assert_true (ground_load (&cold, old_form, &error));
	g_assert_no_error (error);
	cold_snapshot = snap (&cold.side);
	cold_form = v2_form (cold_snapshot);
	g_assert_true (g_bytes_equal (old_form, cold_form));

	for (tick = c->tick; tick < c->tick + 2400 && quiet < 60; tick++)
	{
		ground_run (&server, tick, tick + 1);
		ground_run (&late, tick, tick + 1);
		ground_run (&cold, tick, tick + 1);
		assert_in_step (&server, &late, c->name, tick + 1);
		if (parted == G_MAXUINT)
		{
			/* by its state (poses, velocities, rest), not by the solver
			 * memory in its snapshot, which differs from the start */
			if (lrg_sim_stateful_checksum (LRG_SIM_STATEFUL (server.side.vd)) !=
			    lrg_sim_stateful_checksum (LRG_SIM_STATEFUL (cold.side.vd)))
				parted = tick + 1 - c->tick;
		}
		quiet = (lrg_voxel_destructible_get_body_count (server.side.vd) == 0 && tick >= 60) ? quiet + 1 : 0;
	}
	/* it ended: every piece is voxels again, on both sides the same */
	g_assert_cmpuint (quiet, ==, 60);
	g_assert_cmpuint (lrg_voxel_destructible_get_body_count (late.side.vd), ==, 0);
	g_assert_cmpuint (differences (server.side.voxels, late.side.voxels, area_lo, area_hi), ==, 0);
	g_assert_cmpuint (lrg_voxel_destructible_get_edited_chunk_count (server.side.vd), ==,
	                  lrg_voxel_destructible_get_edited_chunk_count (late.side.vd));
	{
		g_autoptr(GBytes) end = snap (&server.side);

		gsize own_len = read_u32 (end, 8);
		gsize block_len = read_u32 (end, 12 + own_len);

		/* nothing in flight: the version 2 block again, to its size */
		g_assert_cmpuint (read_u32 (end, 4), ==, 2);
		g_assert_cmpuint (g_bytes_get_size (end), ==, 20 + own_len + block_len + 8);
	}
	g_test_message ("%s: in step for %u steps after tick %u; without the contacts block: %s%u", c->name, tick - c->tick,
	                c->tick, parted == G_MAXUINT ? "never parted, steps " : "parted at step ",
	                parted == G_MAXUINT ? tick - c->tick : parted);

	ground_clear (&cold);
	ground_clear (&late);
	ground_clear (&server);
	return parted;
}

/* A late joiner equals the server on every step after its snapshot,
 * whatever the pieces were doing when it was taken:
 *
 * - "in the air": the first two towers are falling, nothing touches yet
 *   (they land later, and the third tower's blast is still to come: the
 *   piece it makes is made on both sides after the snapshot);
 * - "air and contact": three pieces of three ages, the oldest tumbling
 *   on the ground, the youngest ten ticks old and falling;
 * - "mid-contact": every piece on the ground, one asleep, the others
 *   still moving on it;
 * - "at rest": the remaining pieces asleep, a quarter second before the
 *   first of them goes back into the world;
 * - "lifetime": pieces that are taken out of the simulation by their age
 *   while they still move (debris-lifetime 2 s);
 * - "budget": only two pieces may fly (max-debris 2): the third tower's
 *   blast, after the snapshot, pushes the oldest back into the world;
 * All six with nothing but LrgVoxelCollider:immediate set on every side
 * and a single load. Then three of them again for the two ways a host
 * can meet the conditions by hand (see GroundMode): a chunk-changed
 * handler of its own, and a collider updated once a tick with the
 * snapshot loaded twice. */
static void
test_contact_late_joiner (void)
{
	static const JoinCase cases[] = {
		/* LrgVoxelCollider:immediate on every side, one load */
		{ "in the air",      45, 2, 2, 0, 0, 30.0, 32, GROUND_IMMEDIATE },
		{ "air and contact", 70, 3, 1, 1, 0, 30.0, 32, GROUND_IMMEDIATE },
		{ "mid-contact",    120, 3, 0, 1, 1, 30.0, 32, GROUND_IMMEDIATE },
		{ "at rest",        225, 2, 0, 0, 2, 30.0, 32, GROUND_IMMEDIATE },
		{ "lifetime",        70, 3, 1, 1, 0, 2.0,  32, GROUND_IMMEDIATE },
		{ "budget",          55, 2, 0, 1, 0, 30.0, 2,  GROUND_IMMEDIATE },
		/* hosts with a chunk-changed handler of their own, one load */
		{ "air and contact, own handler", 70, 3, 1, 1, 0, 30.0, 32, GROUND_HANDLER },
		{ "mid-contact, own handler",    120, 3, 0, 1, 1, 30.0, 32, GROUND_HANDLER },
		{ "at rest, own handler",        225, 2, 0, 0, 2, 30.0, 32, GROUND_HANDLER },
		/* hosts that update the collider once a tick and load twice */
		{ "air and contact, collider once a tick", 70, 3, 1, 1, 0, 30.0, 32, GROUND_PER_TICK },
		{ "mid-contact, collider once a tick",    120, 3, 0, 1, 1, 30.0, 32, GROUND_PER_TICK },
		{ "at rest, collider once a tick",        225, 2, 0, 0, 2, 30.0, 32, GROUND_PER_TICK },
	};

	guint parted = 0;
	guint i;

	for (i = 0; i < G_N_ELEMENTS (cases); i++)
		if (late_join (&cases[i]) != G_MAXUINT)
			parted++;
	/* the control has teeth: without the contacts block some joiner did
	 * leave the server (which, and when, is in the messages) */
	g_assert_cmpuint (parted, >, 0);
}

/* A rollback on the server itself: its own snapshot, loaded back fifty
 * ticks later, and the run from there is the run of a twin that never
 * loaded anything. The pieces are rebuilt in other slots of a dynamics
 * world that goes on holding everything else. */
static void
test_contact_rollback (void)
{
	static const JoinCase c = { "rollback", 120, 3, 0, 1, 1, 30.0, 32, GROUND_IMMEDIATE };
	Ground             server;
	Ground             twin;
	g_autoptr(GBytes)  snapshot = NULL;
	g_autoptr(GBytes)  later = NULL;
	g_autoptr(GBytes)  back = NULL;
	g_autoptr(GError)  error = NULL;
	guint              tick;

	ground_story (&server, &c);
	ground_story (&twin, &c);
	ground_run (&server, 0, c.tick);
	ground_run (&twin, 0, c.tick);
	assert_in_step (&twin, &server, c.name, c.tick);
	snapshot = snap (&server.side);
	g_assert_cmpuint (read_u32 (snapshot, 4), ==, 3);

	ground_run (&server, c.tick, c.tick + 50);
	later = snap (&server.side);
	g_assert_false (g_bytes_equal (snapshot, later));
	g_assert_true (lrg_destructible_load_snapshot (LRG_DESTRUCTIBLE (server.side.vd), snapshot, &error));
	g_assert_no_error (error);
	back = snap (&server.side);
	g_assert_true (g_bytes_equal (snapshot, back));

	for (tick = c.tick; tick < c.tick + 400; tick++)
	{
		assert_in_step (&twin, &server, c.name, tick);
		ground_run (&server, tick, tick + 1);
		ground_run (&twin, tick, tick + 1);
	}
	g_assert_cmpuint (lrg_voxel_destructible_get_body_count (server.side.vd), ==, 0);
	g_assert_cmpuint (differences (server.side.voxels, twin.side.voxels, area_lo, area_hi), ==, 0);

	ground_clear (&twin);
	ground_clear (&server);
}

/* The same through a real replicator and replica: the replica loads the
 * snapshot once, inside its page, and a collider that follows
 * chunk-changed has the chunk bodies ready when the contact state goes
 * in. After the one snapshot the late joiner gets no page at all and is
 * the server on every step. */
static void
test_contact_replica (void)
{
	static const JoinCase c = { "replica", 120, 3, 0, 1, 1, 30.0, 32, GROUND_IMMEDIATE };
	Ground                                 server_side;
	Ground                                 late_side;
	g_autoptr(LrgMmoDestructionReplicator) server = NULL;
	g_autoptr(LrgMmoDestructionReplica)    late = NULL;
	guint64                                snapshots = 0;
	guint64                                events = 0;
	guint                                  tick;

	ground_story (&server_side, &c);
	ground_story (&late_side, &c);
	g_object_set (late_side.side.world, "contact-damage", FALSE, NULL);
	server = lrg_mmo_destruction_replicator_new (server_side.side.world, ZONE);
	/* nothing retained: whoever comes later needs the snapshot */
	g_object_set (server, "max-events-per-destructible", 0u, NULL);
	for (tick = 0; tick < c.tick; tick++)
	{
		ground_run (&server_side, tick, tick + 1);
		lrg_mmo_destruction_replicator_refresh (server);
	}
	g_assert_cmpuint (lrg_voxel_destructible_get_body_count (server_side.side.vd), ==, c.pieces);
	g_assert_cmpuint (lrg_dynamics_world_get_manifold_count (server_side.side.dynamics), >, 0);

	late = lrg_mmo_destruction_replica_new (late_side.side.world, ZONE);
	pump (server, late, 7);
	lrg_mmo_destruction_replica_get_counters (late, NULL, &events, &snapshots, NULL);
	g_assert_cmpuint (events, ==, 0);
	g_assert_cmpuint (snapshots, ==, 1);

	for (tick = c.tick; tick < c.tick + 400; tick++)
	{
		assert_in_step (&server_side, &late_side, c.name, tick);
		ground_run (&server_side, tick, tick + 1);
		ground_run (&late_side, tick, tick + 1);
	}
	g_assert_cmpuint (lrg_voxel_destructible_get_body_count (late_side.side.vd), ==, 0);
	g_assert_cmpuint (differences (server_side.side.voxels, late_side.side.voxels, area_lo, area_hi), ==, 0);

	g_clear_object (&late);
	g_clear_object (&server);
	ground_clear (&late_side);
	ground_clear (&server_side);
}

/* The same story on two immediate-mode sides, one of which is told
 * again and again that chunks changed when nothing did (what the
 * lighting does when a worker's result lands, at a moment its threads
 * decide). The collider replaces a body only when its triangles
 * changed, so the two stay the same to the bit: what lies on the
 * voxels depends on the voxels, not on who reported what when. */
static void
test_contact_reports (void)
{
	static const JoinCase c = { "reports", 0, 0, 0, 0, 0, 30.0, 32, GROUND_IMMEDIATE };
	Ground quiet;
	Ground noisy;
	guint  tick;

	ground_story (&quiet, &c);
	ground_story (&noisy, &c);
	for (tick = 0; tick < 330; tick++)
	{
		gint cx;
		gint cz;

		ground_run (&quiet, tick, tick + 1);
		/* before the step on some ticks, after it on others */
		if (tick % 3 == 0)
			for (cx = -1; cx <= 1; cx++)
				for (cz = -1; cz <= 1; cz++)
					lrg_voxel_world_mark_dirty (noisy.side.voxels, cx, 0, cz);
		ground_run (&noisy, tick, tick + 1);
		if (tick % 7 == 0)
			lrg_voxel_world_mark_dirty (noisy.side.voxels, (gint) (tick % 3) - 1, 0, 0);
		assert_in_step (&quiet, &noisy, c.name, tick + 1);
	}
	g_assert_cmpuint (lrg_voxel_destructible_get_body_count (quiet.side.vd), ==, 0);
	ground_clear (&noisy);
	ground_clear (&quiet);
}

/* the top of the mesa: the top of the chunks at cy = 0 */
#define MESA_Y (31)

/* mesa_init:
 * The ground level and, on it, a bedrock mesa whose top is the top of
 * the chunks at cy = 0, with three towers on it. The towers are all
 * there is in the chunk above (0, 1, 0): when their feet are gone that
 * chunk is empty and has no body, until the first piece comes to rest
 * and is written back into it. Built in one batch, as a level should be
 * on an immediate-mode side (every change outside a batch is rebuilt at
 * once). */
static void
mesa_init (Ground *ground)
{
	Side *side;

	ground_init (ground, GROUND_IMMEDIATE);
	side = &ground->side;
	lrg_voxel_world_begin_batch (side->voxels);
	fill (side, 0, 1, 0, 40, MESA_Y, 30, side->bedrock);
	fill (side, 10, MESA_Y + 1, 10, 12, MESA_Y + 12, 12, side->stone);
	fill (side, 20, MESA_Y + 1, 20, 22, MESA_Y + 14, 22, side->stone);
	fill (side, 16, MESA_Y + 1, 12, 18, MESA_Y + 10, 14, side->stone);
	lrg_voxel_world_end_batch (side->voxels);
	clear_marks (side->voxels);
	g_object_set (side->vd, "floor-y", MESA_Y, NULL);
	g_assert_true (lrg_voxel_collider_is_idle (ground->collider));
}

/* mesa_run:
 * The ticks @from .. @to - 1: the towers' feet go at ticks 0, 30 and 60,
 * in one of two orders. */
static void
mesa_run (Ground *ground,
          guint   from,
          guint   to,
          guint   order)
{
	static const gdouble at[3][2] = { { 11.5, 11.5 }, { 21.5, 21.5 }, { 17.5, 13.5 } };
	static const guint   orders[2][3] = { { 0, 1, 2 }, { 1, 0, 2 } };
	guint                tick;

	for (tick = from; tick < to; tick++)
	{
		if (tick == 0 || tick == 30 || tick == 60)
		{
			guint which = orders[order][tick / 30];

			blast (&ground->side, at[which][0], MESA_Y + 1.5, at[which][1], 3.0, 31 + which);
		}
		side_step (&ground->side, 1);
	}
}

/* A chunk that gets its first collision geometry late on the server (a
 * piece settles into a chunk that was empty) has its body in a slot some
 * piece gave back; a late joiner makes that body before any piece. The
 * snapshot lists the chunk bodies of the edited chunks with the pieces,
 * so the body has the server's place in the solver order all the same:
 * the pieces stay in step, and so does a body both hosts make after the
 * snapshot and drop onto that chunk's rubble (a crate: it is nobody's
 * piece, and its contact with the late chunk body is a pair made after
 * the snapshot). Before the chunk bodies were listed the crate left the
 * server's the moment it landed, in every one of these joins. */
static void
test_contact_late_geometry (void)
{
	static const guint joins[] = { 100, 180, 236, 300 };
	guint              order;
	guint              j;

	for (order = 0; order < 2; order++)
		for (j = 0; j < G_N_ELEMENTS (joins); j++)
		{
			Ground                     server;
			Ground                     late;
			g_autoptr(GBytes)          snapshot = NULL;
			g_autoptr(GError)          error = NULL;
			g_autoptr(LrgPhysicsShape) box = lrg_physics_shape_new_box (0.4f, 0.4f, 0.4f);
			gsize                      at;
			gint                       top[3] = { 20, MESA_Y, 5 };
			guint                      crate[2] = { 0, 0 };
			gfloat                     above[3];
			guint                      tick;
			gint                       x;
			gint                       y;
			gint                       z;

			mesa_init (&server);
			mesa_init (&late);
			g_object_set (late.side.world, "contact-damage", FALSE, NULL);
			g_assert_cmpuint (lrg_voxel_collider_get_chunk_count (server.collider), ==, 11);
			mesa_run (&server, 0, joins[j], order);
			/* tick 100: the chunk over the mesa is empty and has no body;
			 * later: it has one again, from a piece that settled */
			g_assert_cmpuint (lrg_voxel_collider_get_chunk_count (server.collider), ==, joins[j] == 100 ? 10 : 11);
			g_assert_cmpuint (lrg_voxel_destructible_get_body_count (server.side.vd), >, 0);

			snapshot = snap (&server.side);
			g_assert_cmpuint (read_u32 (snapshot, 4), ==, 3);
			/* the block names chunk bodies */
			at = contacts_at (snapshot);
			g_assert_cmpuint (read_u32 (snapshot, at + 4), >, 0);
			g_assert_true (ground_load (&late, snapshot, &error));
			g_assert_no_error (error);
			assert_in_step (&server, &late, "late geometry", joins[j]);

			/* the crate: over the highest settled voxel above the mesa, or
			 * over the bare mesa while there is none */
			for (x = 0; x <= 40; x++)
				for (z = 0; z <= 30; z++)
					for (y = MESA_Y + 1; y < MESA_Y + 20; y++)
						if (lrg_voxel_world_get_voxel (server.side.voxels, x, y, z) != 0 && y > top[1])
						{
							top[0] = x;
							top[1] = y;
							top[2] = z;
						}
			g_assert_true ((top[1] > MESA_Y) == (joins[j] != 100));
			above[0] = (gfloat) top[0] + 0.5f;
			above[1] = (gfloat) top[1] + 4.0f;
			above[2] = (gfloat) top[2] + 0.5f;
			g_assert_true (lrg_dynamics_world_add_body (server.side.dynamics, box, LRG_DYNAMICS_BODY_DYNAMIC, 50.0f, above,
			                                            NULL, &crate[0], NULL));
			g_assert_true (lrg_dynamics_world_add_body (late.side.dynamics, box, LRG_DYNAMICS_BODY_DYNAMIC, 50.0f, above,
			                                            NULL, &crate[1], NULL));

			for (tick = joins[j]; tick < joins[j] + 400; tick++)
			{
				gfloat a[13];
				gfloat b[13];

				mesa_run (&server, tick, tick + 1, order);
				mesa_run (&late, tick, tick + 1, order);
				assert_in_step (&server, &late, "late geometry", tick + 1);
				g_assert_true (lrg_dynamics_world_get_position (server.side.dynamics, crate[0], a, NULL));
				g_assert_true (lrg_dynamics_world_get_orientation (server.side.dynamics, crate[0], a + 3, NULL));
				g_assert_true (lrg_dynamics_world_get_linear_velocity (server.side.dynamics, crate[0], a + 7, NULL));
				g_assert_true (lrg_dynamics_world_get_angular_velocity (server.side.dynamics, crate[0], a + 10, NULL));
				g_assert_true (lrg_dynamics_world_get_position (late.side.dynamics, crate[1], b, NULL));
				g_assert_true (lrg_dynamics_world_get_orientation (late.side.dynamics, crate[1], b + 3, NULL));
				g_assert_true (lrg_dynamics_world_get_linear_velocity (late.side.dynamics, crate[1], b + 7, NULL));
				g_assert_true (lrg_dynamics_world_get_angular_velocity (late.side.dynamics, crate[1], b + 10, NULL));
				if (memcmp (a, b, sizeof a) != 0)
					g_error ("late geometry (order %u, joined at %u): the crate parted at tick %u", order, joins[j], tick + 1);
			}
			g_assert_cmpuint (lrg_voxel_destructible_get_body_count (server.side.vd), ==, 0);
			g_assert_cmpuint (differences (server.side.voxels, late.side.voxels, area_lo, area_hi), ==, 0);
			ground_clear (&late);
			ground_clear (&server);
		}
}

/* A receiver whose collider is not in immediate mode gets a snapshot
 * that lists chunk bodies (the server's is): the lists do not match, so
 * the snapshot loads without its contact state. Still a good snapshot:
 * the same voxels, state and pieces; only the pile starts cold. And the
 * other way round. */
static void
test_contact_mixed_modes (void)
{
	static const GroundMode modes[2][2] = { { GROUND_IMMEDIATE, GROUND_HANDLER }, { GROUND_HANDLER, GROUND_IMMEDIATE } };
	guint                   i;

	for (i = 0; i < 2; i++)
	{
		JoinCase           c = { "mixed", 120, 3, 0, 1, 1, 30.0, 32, GROUND_IMMEDIATE };
		Ground             server;
		Ground             late;
		g_autoptr(GBytes)  snapshot = NULL;
		g_autoptr(GBytes)  theirs = NULL;
		g_autoptr(GBytes)  a = NULL;
		g_autoptr(GBytes)  b = NULL;
		g_autoptr(GError)  error = NULL;

		c.mode = modes[i][0];
		ground_story (&server, &c);
		c.mode = modes[i][1];
		ground_story (&late, &c);
		ground_run (&server, 0, c.tick);
		snapshot = snap (&server.side);
		g_assert_cmpuint (read_u32 (snapshot, 4), ==, 3);
		/* chunk bodies are listed by an immediate-mode side only */
		g_assert_true ((read_u32 (snapshot, contacts_at (snapshot) + 4) > 0) == (modes[i][0] == GROUND_IMMEDIATE));
		g_assert_true (ground_load (&late, snapshot, &error));
		g_assert_no_error (error);
		g_assert_cmpuint (lrg_sim_stateful_checksum (LRG_SIM_STATEFUL (server.side.vd)), ==,
		                  lrg_sim_stateful_checksum (LRG_SIM_STATEFUL (late.side.vd)));
		g_assert_cmpuint (differences (server.side.voxels, late.side.voxels, area_lo, area_hi), ==, 0);
		/* everything before the contacts block is the server's */
		theirs = snap (&late.side);
		a = v2_form (snapshot);
		b = v2_form (theirs);
		g_assert_true (g_bytes_equal (a, b));
		ground_clear (&late);
		ground_clear (&server);
	}
}

/* spliced:
 * A version 3 snapshot with its contacts block replaced by @len bytes
 * (the length field says @claimed), resealed. */
static GBytes *
spliced (GBytes       *snapshot,
         const guint8 *bytes,
         gsize         len,
         guint32       claimed)
{
	gsize         at = contacts_at (snapshot);
	const guint8 *data = g_bytes_get_data (snapshot, NULL);
	guint8       *copy = g_malloc (at + 4 + len + 8);

	memcpy (copy, data, at);
	copy[at] = (guint8) claimed;
	copy[at + 1] = (guint8) (claimed >> 8);
	copy[at + 2] = (guint8) (claimed >> 16);
	copy[at + 3] = (guint8) (claimed >> 24);
	if (len > 0)
		memcpy (copy + at + 4, bytes, len);
	return seal (copy, at + 4 + len + 8);
}

/* A damaged or truncated contacts block refuses the whole snapshot and
 * changes nothing. The receiver has pieces in contact of its own (at
 * another moment of the story), so "nothing" includes its solver's
 * memory: after every refused block its snapshot is byte for byte what
 * it was, and at the end it goes on exactly as a twin that was never
 * offered anything. */
static void
test_contact_hostile (void)
{
	static const JoinCase c = { "hostile", 120, 3, 0, 1, 1, 30.0, 32, GROUND_IMMEDIATE };
	Ground             a;
	Ground             b;
	Ground             twin;
	g_autoptr(GBytes)  snapshot = NULL;
	g_autoptr(GBytes)  resting = NULL;
	g_autoptr(GBytes)  before = NULL;
	g_autoptr(GError)  error = NULL;
	const guint8      *data;
	const guint8      *block;
	guint64            voxels_before;
	gsize              n = 0;
	gsize              at;
	gsize              len;
	gsize              own_len;
	gsize              i;
	guint              refused = 0;
	guint              accepted = 0;
	guint              tick;

	ground_story (&a, &c);
	ground_story (&b, &c);
	ground_story (&twin, &c);
	ground_run (&a, 0, 225);
	resting = snap (&a.side);                 /* two pieces, asleep */
	g_assert_cmpuint (lrg_voxel_destructible_get_body_count (a.side.vd), ==, 2);
	ground_clear (&a);
	ground_story (&a, &c);
	ground_run (&a, 0, c.tick);
	snapshot = snap (&a.side);                /* three pieces, moving */
	g_assert_cmpuint (lrg_voxel_destructible_get_body_count (a.side.vd), ==, 3);
	data = g_bytes_get_data (snapshot, &n);
	own_len = read_u32 (snapshot, 8);
	at = contacts_at (snapshot);
	len = read_u32 (snapshot, at);
	block = data + at + 4;
	g_assert_cmpuint (len, >, 400);

	/* the receiver, forty ticks behind: three pieces, two manifolds */
	ground_run (&b, 0, 80);
	ground_run (&twin, 0, 80);
	g_assert_cmpuint (lrg_dynamics_world_get_manifold_count (b.side.dynamics), >, 0);
	before = snap (&b.side);
	g_assert_cmpuint (read_u32 (before, 4), ==, 3);
	voxels_before = lrg_voxel_world_checksum (b.side.voxels);

#define UNCHANGED() \
	G_STMT_START { \
		g_autoptr(GBytes) now_ = snap (&b.side); \
		g_assert_true (g_bytes_equal (before, now_)); \
		g_assert_cmpuint (lrg_voxel_world_checksum (b.side.voxels), ==, voxels_before); \
	} G_STMT_END
#define REFUSED(bytes) \
	G_STMT_START { \
		g_assert_false (lrg_destructible_load_snapshot (LRG_DESTRUCTIBLE (b.side.vd), (bytes), &error)); \
		g_assert_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_CORRUPT); \
		g_clear_error (&error); \
		UNCHANGED (); \
		refused++; \
	} G_STMT_END

	/* cut short anywhere in the contacts block or the checksum (every
	 * 5th byte, the last 16 one by one): the checksum finds it */
	for (i = at; i < n; i += (i + 16 >= n) ? 1 : 5)
	{
		g_autoptr(GBytes) part = g_bytes_new_from_bytes (snapshot, 0, i);

		REFUSED (part);
	}
	/* a flipped byte of the block the checksum catches, every 11th */
	for (i = at; i < n - 8; i += 11)
	{
		g_autofree guint8 *copy = g_memdup2 (data, n);
		g_autoptr(GBytes)  bad = NULL;

		copy[i] ^= 0x10;
		bad = g_bytes_new (copy, n);
		REFUSED (bad);
	}

	/* from here on the checksum is made right: the loader's own checks */

	/* the block cut short with its length field left as it was (the
	 * container no longer adds up) and made right (the dynamics world's
	 * checker finds the missing end) */
	{
		static const gsize cuts[] = { 1, 2, 3, 4, 7, 15, 59, 60, 61, 110, 111, 256 };
		guint              k;

		for (k = 0; k < G_N_ELEMENTS (cuts); k++)
		{
			g_autoptr(GBytes) lying = spliced (snapshot, block, len - cuts[k], (guint32) len);
			g_autoptr(GBytes) honest = spliced (snapshot, block, len - cuts[k], (guint32) (len - cuts[k]));

			REFUSED (lying);
			REFUSED (honest);
		}
		for (i = 1; i < len; i += 37)
		{
			g_autoptr(GBytes) honest = spliced (snapshot, block, i, (guint32) i);

			REFUSED (honest);
		}
	}
	/* its length field: too long by one, by much, too short, zero with
	 * the bytes still there */
	{
		g_autoptr(GBytes) one_more = patched_u32 (snapshot, at, (guint32) len + 1);
		g_autoptr(GBytes) huge = patched_u32 (snapshot, at, 0xfffffff0u);
		g_autoptr(GBytes) one_less = patched_u32 (snapshot, at, (guint32) len - 1);
		g_autoptr(GBytes) zero = patched_u32 (snapshot, at, 0);
		guint8            junk[9] = { 1, 2, 3, 4, 5, 6, 7, 8, 9 };
		g_autoptr(GBytes) garbage = spliced (snapshot, junk, sizeof junk, sizeof junk);

		REFUSED (one_more);
		REFUSED (huge);
		REFUSED (one_less);
		REFUSED (zero);
		REFUSED (garbage);
	}
	/* the version: this block numbered 2 (bytes after the poses), 4, and
	 * its version 2 form numbered 3 (no contacts block) */
	{
		g_autoptr(GBytes) as_two = patched_u32 (snapshot, 4, 2);
		g_autoptr(GBytes) as_four = patched_u32 (snapshot, 4, 4);
		g_autoptr(GBytes) old_form = v2_form (snapshot);
		g_autoptr(GBytes) old_as_three = patched_u32 (old_form, 4, 3);

		REFUSED (as_two);
		REFUSED (as_four);
		REFUSED (old_as_three);
	}
	/* the list of chunk bodies at the head of the block (an immediate-mode
	 * sender names some): one more or one fewer than there are, far too
	 * many, a chunk the world cannot key, the first two the wrong way
	 * round, the same chunk twice */
	{
		guint32           statics = read_u32 (snapshot, at + 4);
		g_autoptr(GBytes) one_more = NULL;
		g_autoptr(GBytes) one_less = NULL;
		g_autoptr(GBytes) all = NULL;
		g_autoptr(GBytes) far_x = NULL;
		g_autoptr(GBytes) half = NULL;
		g_autoptr(GBytes) swapped = NULL;
		g_autoptr(GBytes) twice = NULL;
		guint8            first[12];
		guint8            second[12];

		g_assert_cmpuint (statics, >=, 2);
		one_more = patched_u32 (snapshot, at + 4, statics + 1);
		one_less = patched_u32 (snapshot, at + 4, statics - 1);
		all = patched_u32 (snapshot, at + 4, 0xffffffffu);
		far_x = patched_u32 (snapshot, at + 8, 1u << 20);
		memcpy (first, data + at + 8, 12);
		memcpy (second, data + at + 20, 12);
		half = patched (snapshot, at + 8, second, 12);
		swapped = patched (half, at + 20, first, 12);
		twice = patched (snapshot, at + 20, first, 12);
		REFUSED (one_more);
		REFUSED (one_less);
		REFUSED (all);
		REFUSED (far_x);
		REFUSED (swapped);
		REFUSED (twice);
	}
	/* a well-formed contact state of another number of pieces (the two
	 * resting ones of tick 225 under the three of this state) */
	{
		gsize             other_at = contacts_at (resting);
		gsize             other_len = read_u32 (resting, other_at);
		const guint8     *other = (const guint8 *) g_bytes_get_data (resting, NULL) + other_at + 4;
		g_autoptr(GBytes) wrong_list = spliced (snapshot, other, other_len, (guint32) other_len);

		REFUSED (wrong_list);
	}
	/* refused after the load began to change things: the own state's
	 * magic (found after the chunks went in), a pose far from where the
	 * state puts its piece (found after the pieces were rebuilt). The
	 * receiver's voxels, pieces and contact state are put back */
	{
		const guint8      x[1] = { 0x00 };
		g_autoptr(GBytes) bad_own = patched (snapshot, 12, x, 1);
		gsize             pose = at - 28 * 3;
		guint8            flip[1];
		g_autoptr(GBytes) far_away = NULL;

		flip[0] = data[pose + 3] ^ 0x04;     /* exponent of centre.x */
		far_away = patched (snapshot, pose + 3, flip, 1);
		REFUSED (bad_own);
		REFUSED (far_away);
	}
	/* the same through a version 1 block (0.18.0), whose undo has no
	 * contacts block of its own */
	{
		const guint8      x[1] = { 0x00 };
		g_autoptr(GBytes) old = v1_block (&a.side);
		g_autoptr(GBytes) bad_own = patched (old, 12, x, 1);

		g_assert_cmpuint (read_u32 (old, 4), ==, 1);
		g_assert_false (lrg_destructible_load_snapshot (LRG_DESTRUCTIBLE (b.side.vd), bad_own, &error));
		g_assert_nonnull (error);
		g_clear_error (&error);
		UNCHANGED ();
		refused++;
	}
	/* every 3rd byte of the block, one bit at a time, resealed: most
	 * are refused by the dynamics world's checker; the rest make another
	 * well-formed contact state (an impulse or a point that is a little
	 * different), which loads, and then the receiver is put back */
	for (i = 0; i < len; i += 3)
	{
		guint8            flip[1];
		g_autoptr(GBytes) bad = NULL;

		flip[0] = block[i] ^ (guint8) (1u << (i % 8));
		bad = patched (snapshot, at + 4 + i, flip, 1);
		if (lrg_destructible_load_snapshot (LRG_DESTRUCTIBLE (b.side.vd), bad, &error))
		{
			accepted++;
			g_assert_true (lrg_destructible_load_snapshot (LRG_DESTRUCTIBLE (b.side.vd), before, &error));
			g_assert_no_error (error);
		}
		else
		{
			g_assert_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_CORRUPT);
			g_clear_error (&error);
			refused++;
		}
		UNCHANGED ();
	}
#undef REFUSED
#undef UNCHANGED
	g_test_message ("contact hostile: %u blocks refused, %u resealed flips were other valid contact states", refused,
	                accepted);
	g_assert_cmpuint (refused, >, 200);
	g_assert_cmpuint (own_len, >, 0);

	/* nothing changed: the receiver goes on as its twin does */
	for (tick = 80; tick < 110; tick++)
	{
		assert_in_step (&twin, &b, "after the refused blocks", tick);
		ground_run (&b, tick, tick + 1);
		ground_run (&twin, tick, tick + 1);
	}

	/* a block without a contact state (length 0) is a good snapshot: the
	 * pieces start cold, as after a version 2 block. And the control: the
	 * snapshot itself loads and the receiver is the sender from there */
	{
		g_autoptr(GBytes) none = spliced (snapshot, NULL, 0, 0);

		g_assert_true (lrg_destructible_load_snapshot (LRG_DESTRUCTIBLE (b.side.vd), none, &error));
		g_assert_no_error (error);
		g_assert_cmpuint (lrg_sim_stateful_checksum (LRG_SIM_STATEFUL (a.side.vd)), ==,
		                  lrg_sim_stateful_checksum (LRG_SIM_STATEFUL (b.side.vd)));
	}
	g_assert_true (lrg_destructible_load_snapshot (LRG_DESTRUCTIBLE (b.side.vd), snapshot, &error));
	g_assert_no_error (error);
	for (tick = c.tick; tick < c.tick + 400; tick++)
	{
		assert_in_step (&a, &b, "after the good block", tick);
		ground_run (&a, tick, tick + 1);
		ground_run (&b, tick, tick + 1);
	}
	g_assert_cmpuint (lrg_voxel_destructible_get_body_count (b.side.vd), ==, 0);

	ground_clear (&twin);
	ground_clear (&b);
	ground_clear (&a);
}

/* The same story twice gives the same version 3 bytes, and saving
 * changes nothing. */
static void
test_contact_determinism (void)
{
	static const JoinCase c = { "determinism", 120, 3, 0, 1, 1, 30.0, 32, GROUND_IMMEDIATE };
	GBytes *bytes[2] = { NULL, NULL };
	guint   run;

	for (run = 0; run < 2; run++)
	{
		Ground            ground;
		g_autoptr(GBytes) again = NULL;

		ground_story (&ground, &c);
		ground_run (&ground, 0, c.tick);
		bytes[run] = snap (&ground.side);
		again = snap (&ground.side);
		g_assert_cmpuint (read_u32 (bytes[run], 4), ==, 3);
		g_assert_true (g_bytes_equal (bytes[run], again));
		ground_clear (&ground);
	}
	g_assert_true (g_bytes_equal (bytes[0], bytes[1]));
	g_bytes_unref (bytes[0]);
	g_bytes_unref (bytes[1]);
}

/* ==========================================================================
 * Determinism
 * ========================================================================== */

/* The same edits give the same bytes: on two servers, twice on one, and
 * whatever else was edited elsewhere in the meantime. */
static void
test_determinism (void)
{
	GBytes *bytes[2] = { NULL, NULL };
	guint   run;

	for (run = 0; run < 2; run++)
	{
		Side              side;
		g_autoptr(GBytes) again = NULL;

		side_init (&side, run == 1);
		fill (&side, 10, 1, 10, 12, 12, 12, side.stone);
		if (run == 1)
		{
			/* the second server's other code is busy elsewhere */
			clear_marks (side.voxels);
			fill (&side, 98, 1, 98, 98, 4, 105, 0);
		}
		blast (&side, 0.5, 4.5, 0.5, 3.0, 11);
		side_step (&side, 4);
		blast (&side, 11.5, 1.5, 11.5, 3.0, 12);
		blast (&side, 33.0, 6.0, 1.0, 2.5, 13);
		side_step (&side, 25);
		bytes[run] = snap (&side);
		again = snap (&side);
		g_assert_true (g_bytes_equal (bytes[run], again));
		side_clear (&side);
	}
	g_assert_true (g_bytes_equal (bytes[0], bytes[1]));
	g_bytes_unref (bytes[0]);
	g_bytes_unref (bytes[1]);
}

/* ==========================================================================
 * Sizes
 * ========================================================================== */

/* next:
 * A small deterministic sequence for the fortress's shelling. */
static guint
next (guint *state)
{
	*state = *state * 1664525u + 1013904223u;
	return *state >> 8;
}

/* A fortress of 4 x 4 x 4 chunks (128 voxels a side): outer walls three
 * thick, a floor every 16 voxels, inner walls every 32, pillars, in
 * three materials. It is shelled until every one of its 64 chunks has
 * been edited, and then some. Printed: the snapshot's size against the
 * same chunks in the form 0.18.0 sent them (lrg_voxel_chunk_to_bytes()),
 * and against the replicator's default max-snapshot-bytes. */
static void
test_size_fortress (void)
{
	Side               side;
	Side               client;
	Side              *both[2];
	g_autoptr(GBytes)  snapshot = NULL;
	g_autoptr(GBytes)  own = NULL;
	g_autoptr(GArray)  edited = NULL;
	g_autoptr(GArray)  recs = NULL;
	g_autoptr(GError)  error = NULL;
	const gint         lo[3] = { 0, 0, 0 };
	const gint         hi[3] = { 127, 127, 127 };
	gsize              storage = 0;
	gsize              largest = 0;
	guint              seed = 12345u;
	guint              shots = 0;
	guint              removed;
	guint              intact;
	guint              s;
	guint              i;
	gint               cx;
	gint               cy;
	gint               cz;

	both[0] = &side;
	both[1] = &client;
	for (s = 0; s < 2; s++)
	{
		Side *one = both[s];
		gint  a;
		gint  b;

		side_init (one, FALSE);
		/* the level's own wall reaches out of the fortress: away with it */
		fill (one, -8, 1, 0, 40, 8, 1, 0);
		/* a bedrock foundation, the shell, the floors */
		fill (one, 0, 0, 0, 127, 0, 127, one->bedrock);
		fill (one, 0, 1, 0, 127, 127, 2, one->stone);
		fill (one, 0, 1, 125, 127, 127, 127, one->stone);
		fill (one, 0, 1, 0, 2, 127, 127, one->stone);
		fill (one, 125, 1, 0, 127, 127, 127, one->stone);
		for (a = 16; a < 128; a += 16)
			fill (one, 3, a, 3, 124, a + 1, 124, one->wood);
		/* inner walls with doorways, and pillars through every floor */
		for (a = 32; a < 128; a += 32)
		{
			fill (one, a, 1, 3, a + 1, 126, 124, one->stone);
			fill (one, 3, 1, a, 124, 126, a + 1, one->stone);
		}
		for (a = 8; a < 128; a += 16)
			for (b = 8; b < 128; b += 16)
				fill (one, a, 1, b, a + 1, 126, b + 1, one->wood);
		/* the structural checks of 500 blasts are not what is measured */
		g_object_set (one->vd, "structural", FALSE, NULL);
	}
	intact = solid (side.voxels, lo, hi);

	/* one shell into every chunk, at a wall or a floor of it, then 200
	 * more anywhere */
	for (cz = 0; cz < 4; cz++)
		for (cy = 0; cy < 4; cy++)
			for (cx = 0; cx < 4; cx++)
			{
				blast (&side, cx * 32 + 9.0 + (next (&seed) % 14), cy * 32 + 15.0 + (next (&seed) % 3),
				       cz * 32 + 9.0 + (next (&seed) % 14), 4.0, ++shots);
			}
	for (i = 0; i < 200; i++)
	{
		/* half of them weak: they crack more than they remove */
		gdouble px = 2.0 + (next (&seed) % 124);
		gdouble py = 2.0 + (next (&seed) % 124);
		gdouble pz = 2.0 + (next (&seed) % 124);

		blast_with (&side, px, py, pz, 3.0 + (next (&seed) % 3), (i % 2 == 0) ? 4.0e7 : 2.0e6, ++shots);
	}
	removed = intact - solid (side.voxels, lo, hi);

	snapshot = snap (&side);
	own = state_bytes (side.vd);
	edited = lrg_voxel_destructible_get_edited_chunks (side.vd);
	recs = records (snapshot);
	g_assert_cmpuint (edited->len / 3, ==, 64);
	for (i = 0; i + 2 < edited->len; i += 3)
	{
		LrgVoxelChunk    *chunk = lrg_voxel_world_get_chunk (side.voxels, g_array_index (edited, gint, i),
		                                                     g_array_index (edited, gint, i + 1),
		                                                     g_array_index (edited, gint, i + 2));
		g_autoptr(GBytes) form = lrg_voxel_chunk_to_bytes (chunk, FALSE);

		storage += 12 + 4 + g_bytes_get_size (form);
	}
	for (i = 0; i < recs->len; i++)
		largest = MAX (largest, g_array_index (recs, Record, i).length);
	g_test_message ("fortress: %u shells, %u of %u voxels removed, %u cracked, 64 chunks edited", shots, removed, intact,
	                lrg_voxel_destructible_get_damaged_count (side.vd));
	g_test_message ("fortress: snapshot %" G_GSIZE_FORMAT " bytes = own state (damage map) %" G_GSIZE_FORMAT
	                " + chunks %u (largest chunk %" G_GSIZE_FORMAT ", mean %u)",
	                g_bytes_get_size (snapshot), g_bytes_get_size (own), read_u32 (snapshot, 12 + (gsize) read_u32 (snapshot, 8)),
	                largest, read_u32 (snapshot, 12 + (gsize) read_u32 (snapshot, 8)) / 64);
	g_test_message ("fortress: the same 64 chunks as 0.18.0 sent them: %" G_GSIZE_FORMAT " bytes (%.1f times the chunk block)",
	                storage, (gdouble) storage / read_u32 (snapshot, 12 + (gsize) read_u32 (snapshot, 8)));
	/* loose bounds (measured: largest chunk 1.4 KiB, block 60.5 KiB, 43
	 * times less than 0.18.0's form, snapshot 90 KiB of which the damage
	 * map is 31 KiB): a shelled chunk of this fortress stays under 4 KiB
	 * (its storage form is 41 KiB), the block is at least 16 times
	 * smaller than 0.18.0's, and the whole snapshot is far below the
	 * replicator's default limit of 8 MiB */
	g_assert_cmpuint (largest, <, 4 * 1024);
	g_assert_cmpuint (read_u32 (snapshot, 12 + (gsize) read_u32 (snapshot, 8)), <, storage / 16);
	g_assert_cmpuint (g_bytes_get_size (snapshot), <, 512 * 1024);

	/* and it is the fortress: a client that loads it has it voxel by
	 * voxel */
	g_assert_true (lrg_destructible_load_snapshot (LRG_DESTRUCTIBLE (client.vd), snapshot, &error));
	g_assert_no_error (error);
	g_assert_cmpuint (differences (side.voxels, client.voxels, lo, hi), ==, 0);
	g_assert_cmpuint (lrg_voxel_world_checksum (side.voxels), ==, lrg_voxel_world_checksum (client.voxels));

	side_clear (&client);
	side_clear (&side);
}

/* The replica copies a destructible (its snapshot) before it applies a
 * page, to roll back with. In a world where other code has modified 200
 * chunks, an events page for one hole used to copy all of them. Printed:
 * that copy's bytes then and now. A real events page is then applied by
 * a replica and the 200 chunks are as they were. */
static void
test_size_events_page (void)
{
	Side                                   server_side;
	Side                                   client_side;
	g_autoptr(LrgMmoDestructionReplicator) server = NULL;
	g_autoptr(LrgMmoDestructionReplica)    client = NULL;
	g_autoptr(GBytes)                      copy = NULL;
	g_autoptr(GBytes)                      copy_quiet = NULL;
	guint64                                events = 0;
	guint64                                snapshots = 0;
	guint64                                far_before;
	gsize                                  then;
	gsize                                  now;
	guint                                  i;
	const gint                             far_lo[3] = { 320, 0, -64 };
	const gint                             far_hi[3] = { 320 + 20 * 32, 31, -64 + 10 * 32 };

	side_init (&server_side, TRUE);
	side_init (&client_side, TRUE);
	g_object_set (client_side.world, "contact-damage", FALSE, NULL);
	server = lrg_mmo_destruction_replicator_new (server_side.world, ZONE);
	client = lrg_mmo_destruction_replica_new (client_side.world, ZONE);
	pump (server, client, 9);

	/* the client has one hole already (so its destructible has state) */
	blast (&server_side, 0.5, 4.5, 0.5, 3.0, 11);
	side_step (&server_side, 1);
	lrg_mmo_destruction_replicator_refresh (server);
	pump (server, client, 9);
	side_step (&client_side, 1);
	g_assert_cmpuint (differences (server_side.voxels, client_side.voxels, area_lo, area_hi), ==, 0);

	copy_quiet = snap (&client_side);
	/* other code on the client modifies 200 chunks far away: a 20 x 10
	 * field of chunks, a few voxels of a little house in each */
	for (i = 0; i < 200; i++)
	{
		gint x = 320 + (gint) (i % 20) * 32 + 5;
		gint z = -64 + (gint) (i / 20) * 32 + 5;

		fill (&client_side, x, 1, z, x + 6, 5, z + 6, client_side.wood);
		fill (&client_side, x + 1, 1, z + 1, x + 5, 4, z + 5, 0);
	}
	{
		g_autoptr(GArray) modified = lrg_voxel_world_get_modified_chunks (client_side.voxels);

		g_assert_cmpuint (modified->len / 3, >=, 200);
	}
	far_before = solid (client_side.voxels, far_lo, far_hi);

	/* the rollback copy: what the replica saves before the page */
	copy = snap (&client_side);
	now = g_bytes_get_size (copy);
	then = v1_size (&client_side);
	g_test_message ("events page, 200 unrelated modified chunks: rollback copy %" G_GSIZE_FORMAT
	                " bytes as 0.18.0 took it, %" G_GSIZE_FORMAT " bytes now (%.0f times less)",
	                then, now, (gdouble) then / now);
	/* not one byte for the 200 chunks */
	g_assert_true (g_bytes_equal (copy, copy_quiet));
	g_assert_cmpuint (now, <, 1024);
	g_assert_cmpuint (then, >, 200 * 4096);

	/* a real events page */
	g_object_set (server, "max-events-per-destructible", 64u, NULL);
	blast (&server_side, 20.5, 4.5, 0.5, 3.0, 12);
	side_step (&server_side, 1);
	lrg_mmo_destruction_replicator_refresh (server);
	pump (server, client, 9);
	lrg_mmo_destruction_replica_get_counters (client, NULL, &events, &snapshots, NULL);
	g_test_message ("events page applied: %u events, %u snapshots so far", (guint) events, (guint) snapshots);
	g_assert_cmpuint (events, >=, 1);
	side_step (&client_side, 1);
	g_assert_cmpuint (differences (server_side.voxels, client_side.voxels, area_lo, area_hi), ==, 0);
	g_assert_cmpuint (solid (client_side.voxels, far_lo, far_hi), ==, far_before);

	g_clear_object (&client);
	g_clear_object (&server);
	side_clear (&client_side);
	side_clear (&server_side);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/voxel-snapshot/scope", test_scope);
	g_test_add_func ("/voxel-snapshot/block-states", test_block_states);
	g_test_add_func ("/voxel-snapshot/path/blast", test_path_blast);
	g_test_add_func ("/voxel-snapshot/path/crack", test_path_crack);
	g_test_add_func ("/voxel-snapshot/path/stress", test_path_stress);
	g_test_add_func ("/voxel-snapshot/path/settle", test_path_settle);
	g_test_add_func ("/voxel-snapshot/restore-carried", test_restore_carried);
	g_test_add_func ("/voxel-snapshot/rollback", test_rollback);
	g_test_add_func ("/voxel-snapshot/version-1", test_version_1);
	g_test_add_func ("/voxel-snapshot/state-load-adopts", test_state_load_adopts);
	g_test_add_func ("/voxel-snapshot/hostile", test_hostile);
	g_test_add_func ("/voxel-snapshot/late-joiner", test_late_joiner);
	g_test_add_func ("/voxel-snapshot/contact/late-joiner", test_contact_late_joiner);
	g_test_add_func ("/voxel-snapshot/contact/rollback", test_contact_rollback);
	g_test_add_func ("/voxel-snapshot/contact/reports", test_contact_reports);
	g_test_add_func ("/voxel-snapshot/contact/late-geometry", test_contact_late_geometry);
	g_test_add_func ("/voxel-snapshot/contact/mixed-modes", test_contact_mixed_modes);
	g_test_add_func ("/voxel-snapshot/contact/replica", test_contact_replica);
	g_test_add_func ("/voxel-snapshot/contact/hostile", test_contact_hostile);
	g_test_add_func ("/voxel-snapshot/contact/determinism", test_contact_determinism);
	g_test_add_func ("/voxel-snapshot/determinism", test_determinism);
	g_test_add_func ("/voxel-snapshot/size/fortress", test_size_fortress);
	g_test_add_func ("/voxel-snapshot/size/events-page", test_size_events_page);
	return g_test_run ();
}
