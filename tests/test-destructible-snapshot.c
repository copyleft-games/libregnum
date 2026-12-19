/* test-destructible-snapshot.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * lrg_destructible_save_snapshot() / lrg_destructible_load_snapshot()
 * (0.17): the self-contained state another process needs.
 *
 * - A type without the two vfuncs: the snapshot is its LrgSimStateful
 *   state byte for byte, and loading it is lrg_sim_stateful_load_state()
 *   (same result, same errors).
 * - LrgVoxelDestructible: the snapshot carries the edited voxel chunks
 *   and the flying pieces; a copy of the level that loads it holds the
 *   same voxels and gives the same snapshot back.
 * - LrgDestructibleMesh: the snapshot carries the pieces' debris records
 *   and their bodies' exact poses; a copy that loads it gives the same
 *   snapshot back, bit for bit, and so does the sender itself.
 * - Both treat the bytes as untrusted input: every truncation, every
 *   single flipped byte and hand-made blocks with a valid checksum but a
 *   wrong inside are refused, and a refused snapshot leaves the
 *   destructible, its voxels, its bodies and its debris records exactly
 *   as they were.
 */

#include <math.h>
#include <string.h>
#include <libregnum.h>

/* ==========================================================================
 * Helpers
 * ========================================================================== */

static GBytes *
state_bytes (gpointer stateful)
{
	g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new ();

	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (stateful), buffer);
	return lrg_state_buffer_to_bytes (buffer);
}

/* fnv64:
 * The checksum the snapshot containers end with (64-bit FNV-1a). */
static guint64
fnv64 (const guint8 *data,
       gsize         size)
{
	guint64 h = G_GUINT64_CONSTANT (0xcbf29ce484222325);
	gsize   i;

	for (i = 0; i < size; i++)
	{
		h ^= data[i];
		h *= G_GUINT64_CONSTANT (0x100000001b3);
	}
	return h;
}

/* reseal:
 * A copy of a container with byte @at changed by @flip and the trailing
 * checksum made right again: damage a checksum cannot catch, so the
 * loader's own validation has to. */
static GBytes *
reseal (GBytes *snapshot,
        gsize   at,
        guint8  flip)
{
	gsize         n = 0;
	const guint8 *data = g_bytes_get_data (snapshot, &n);
	guint8       *copy = g_memdup2 (data, n);
	guint64       sum;
	guint         i;

	g_assert_cmpuint (at, <, n - 8);
	copy[at] ^= flip;
	sum = fnv64 (copy, n - 8);
	for (i = 0; i < 8; i++)
		copy[n - 8 + i] = (guint8) (sum >> (8 * i));
	return g_bytes_new_take (copy, n);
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

/* ==========================================================================
 * The default: a type without the vfuncs
 * ========================================================================== */

/* LrgDeformableMesh implements neither vfunc: its snapshot is its state
 * byte for byte, a load is a state load, and a bad block fails with the
 * state loader's own error. */
static void
test_default_is_state (void)
{
	g_autoptr(LrgDestructionMaterial) metal = lrg_destruction_material_new_preset ("metal", NULL);
	g_autoptr(LrgDeformableMesh)      car = lrg_deformable_mesh_new ("car", metal);
	g_autoptr(LrgDeformableMesh)      copy = lrg_deformable_mesh_new ("car", metal);
	g_autoptr(LrgDeformableMesh)      reference = lrg_deformable_mesh_new ("car", metal);
	const gfloat                      half[3] = { 2.0f, 0.6f, 1.0f };
	const gdouble                     p[3] = { -0.5, 0.7, 0.2 };
	const gdouble                     down[3] = { 0.0, -1.0, 0.0 };
	g_autoptr(LrgDamageEvent)         dent = lrg_damage_event_new_impact (p, down, 4000.0, 12.0, 0.8);
	g_autoptr(GBytes)                 state = NULL;
	g_autoptr(GBytes)                 snapshot = NULL;
	g_autoptr(GBytes)                 cut = NULL;
	g_autoptr(GError)                 error = NULL;
	g_autoptr(GError)                 state_error = NULL;
	LrgDestructibleInterface         *iface;
	gsize                             n;

	iface = LRG_DESTRUCTIBLE_GET_IFACE (car);
	g_assert_null (iface->save_snapshot);
	g_assert_null (iface->load_snapshot);

	g_assert_true (lrg_deformable_mesh_set_box (car, half, 6, NULL));
	g_assert_true (lrg_deformable_mesh_set_box (copy, half, 6, NULL));
	g_assert_true (lrg_deformable_mesh_set_box (reference, half, 6, NULL));
	g_assert_true (lrg_destructible_apply_damage (LRG_DESTRUCTIBLE (car), dent, NULL, &error));
	g_assert_no_error (error);
	g_assert_cmpfloat (lrg_deformable_mesh_get_max_displacement (car), >, 0.0);

	/* save: the LrgSimStateful bytes, byte for byte */
	state = state_bytes (car);
	snapshot = lrg_destructible_save_snapshot (LRG_DESTRUCTIBLE (car));
	g_assert_true (g_bytes_equal (state, snapshot));

	/* load: what lrg_sim_stateful_load_state() does */
	g_assert_true (lrg_destructible_load_snapshot (LRG_DESTRUCTIBLE (copy), snapshot, &error));
	g_assert_no_error (error);
	{
		g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new_from_bytes (state);
		g_autoptr(GBytes)         a = NULL;
		g_autoptr(GBytes)         b = NULL;

		g_assert_true (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (reference), buffer, &error));
		g_assert_no_error (error);
		a = state_bytes (copy);
		b = state_bytes (reference);
		g_assert_true (g_bytes_equal (a, b));
		g_assert_true (g_bytes_equal (a, state));
	}

	/* a truncated block: refused like the state loader refuses it, and
	 * nothing changed */
	n = g_bytes_get_size (snapshot);
	cut = g_bytes_new_from_bytes (snapshot, 0, n - 5);
	{
		g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new_from_bytes (cut);
		g_autoptr(GBytes)         after = NULL;

		g_assert_false (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (reference), buffer, &state_error));
		g_assert_false (lrg_destructible_load_snapshot (LRG_DESTRUCTIBLE (copy), cut, &error));
		g_assert_nonnull (error);
		g_assert_true (error->domain == state_error->domain);
		g_assert_cmpint (error->code, ==, state_error->code);
		after = state_bytes (copy);
		g_assert_true (g_bytes_equal (after, state));
	}
}

/* ==========================================================================
 * LrgVoxelDestructible
 * ========================================================================== */

typedef struct
{
	LrgVoxelWorld        *voxels;
	LrgDynamicsWorld     *dynamics;
	LrgDestructionWorld  *world;
	LrgVoxelDestructible *vd;
} VoxelSide;

/* a bedrock floor, a stone wall and a tower; the level as built is the
 * baseline (no chunk is "modified" yet) */
static void
voxel_side_init (VoxelSide *side)
{
	LrgVoxelBlockRegistry *registry;
	g_autoptr(GArray)      coords = NULL;
	guint16                stone;
	guint16                bedrock;
	guint                  i;
	gint                   x;
	gint                   y;
	gint                   z;

	memset (side, 0, sizeof (*side));
	side->voxels = lrg_voxel_world_new ();
	registry = lrg_voxel_world_get_registry (side->voxels);
	stone = lrg_voxel_block_registry_add (registry, "stone", NULL);
	bedrock = lrg_voxel_block_registry_add (registry, "bedrock", NULL);
	for (x = -12; x <= 12; x++)
		for (z = -12; z <= 12; z++)
			lrg_voxel_world_set_voxel (side->voxels, x, 0, z, bedrock);
	for (x = -8; x <= 8; x++)
		for (y = 1; y <= 6; y++)
			for (z = 0; z <= 1; z++)
				lrg_voxel_world_set_voxel (side->voxels, x, y, z, stone);
	for (x = 4; x <= 6; x++)
		for (y = 1; y <= 10; y++)
			for (z = 5; z <= 7; z++)
				lrg_voxel_world_set_voxel (side->voxels, x, y, z, stone);
	coords = lrg_voxel_world_get_modified_chunks (side->voxels);
	for (i = 0; i + 2 < coords->len; i += 3)
		lrg_voxel_world_set_chunk_modified (side->voxels, g_array_index (coords, gint, i),
		                                    g_array_index (coords, gint, i + 1), g_array_index (coords, gint, i + 2),
		                                    FALSE);
	lrg_voxel_world_forget_history (side->voxels);
	side->dynamics = lrg_dynamics_world_new ();
	side->world = lrg_destruction_world_new ();
	lrg_destruction_world_set_dynamics (side->world, side->dynamics);
	side->vd = lrg_voxel_destructible_new ("ground", side->voxels, NULL);
	lrg_voxel_destructible_set_block_indestructible (side->vd, bedrock, TRUE);
	g_assert_true (lrg_destruction_world_add (side->world, LRG_DESTRUCTIBLE (side->vd), NULL));
}

static void
voxel_side_clear (VoxelSide *side)
{
	g_clear_object (&side->vd);
	g_clear_object (&side->world);
	g_clear_object (&side->dynamics);
	g_clear_object (&side->voxels);
}

static void
voxel_side_step (VoxelSide *side,
                 guint      n)
{
	guint i;

	for (i = 0; i < n; i++)
	{
		lrg_dynamics_world_step (side->dynamics, 1.0f / 60.0f, NULL, NULL);
		lrg_destruction_world_step (side->world, 1.0 / 60.0);
	}
}

static void
voxel_blast (VoxelSide *side,
             gdouble    x,
             gdouble    y,
             gdouble    z,
             guint64    seed)
{
	const gdouble             p[3] = { x, y, z };
	g_autoptr(LrgDamageEvent) event = lrg_damage_event_new_explosion (p, 3.0, 4.0e7);

	event->seed = seed;
	lrg_destruction_world_apply_damage (side->world, event, NULL);
}

static guint
voxel_differences (LrgVoxelWorld *a,
                   LrgVoxelWorld *b)
{
	guint differences = 0;
	gint  x;
	gint  y;
	gint  z;

	for (x = -14; x <= 14; x++)
		for (y = 0; y <= 14; y++)
			for (z = -14; z <= 14; z++)
				if (lrg_voxel_world_get_voxel (a, x, y, z) != lrg_voxel_world_get_voxel (b, x, y, z) ||
				    lrg_voxel_world_get_density (a, x, y, z) != lrg_voxel_world_get_density (b, x, y, z))
					differences++;
	return differences;
}

/* The voxel snapshot's layout, a round trip into a copy of the level
 * (voxels, pieces, the same snapshot back), a load onto a side that
 * went its own way (its edits are undone), and the notifications a load
 * gives the voxel world's listeners. */
static void
count_chunk_changes (LrgVoxelWorld *world,
                     gint           cx,
                     gint           cy,
                     gint           cz,
                     gpointer       user_data)
{
	(*(guint *) user_data)++;
}

static void
test_voxel_round_trip (void)
{
	VoxelSide          a;
	VoxelSide          b;
	g_autoptr(GBytes)  snapshot = NULL;
	g_autoptr(GBytes)  own = NULL;
	g_autoptr(GBytes)  world_state = NULL;
	g_autoptr(GBytes)  again = NULL;
	g_autoptr(GBytes)  back = NULL;
	g_autoptr(GError)  error = NULL;
	guint              changes = 0;
	gsize              own_len;
	gsize              world_len;
	guint              i;

	voxel_side_init (&a);
	voxel_side_init (&b);
	g_assert_nonnull (LRG_DESTRUCTIBLE_GET_IFACE (a.vd)->save_snapshot);
	g_assert_nonnull (LRG_DESTRUCTIBLE_GET_IFACE (a.vd)->load_snapshot);

	voxel_blast (&a, -4.0, 3.5, 0.5, 11);
	voxel_side_step (&a, 4);
	voxel_blast (&a, 5.5, 1.5, 6.5, 12);
	voxel_side_step (&a, 20);
	g_assert_cmpuint (lrg_voxel_destructible_get_body_count (a.vd), >, 0);
	g_assert_cmpuint (voxel_differences (a.voxels, b.voxels), >, 0);

	/* layout (version 2, 0.18.1): magic "LRVS", version, the own state,
	 * the block of the chunks this destructible edited (smaller than the
	 * voxel world's state, which 0.18.0 carried there), one exact pose
	 * (28 bytes) per piece, the checksum */
	snapshot = lrg_destructible_save_snapshot (LRG_DESTRUCTIBLE (a.vd));
	own = state_bytes (a.vd);
	world_state = state_bytes (a.voxels);
	own_len = g_bytes_get_size (own);
	g_assert_cmpuint (read_u32 (snapshot, 0), ==, 0x5356524cu);
	g_assert_cmpuint (read_u32 (snapshot, 4), ==, 2);
	g_assert_cmpuint (read_u32 (snapshot, 8), ==, own_len);
	world_len = read_u32 (snapshot, 12 + own_len);
	g_assert_cmpuint (world_len, <, g_bytes_get_size (world_state));
	g_assert_cmpuint (read_u32 (snapshot, 16 + own_len), ==, lrg_voxel_destructible_get_edited_chunk_count (a.vd));
	g_assert_cmpuint (read_u32 (snapshot, 16 + own_len + world_len), ==, lrg_voxel_destructible_get_body_count (a.vd));
	g_assert_cmpuint (g_bytes_get_size (snapshot), ==,
	                  20 + own_len + world_len + 28 * lrg_voxel_destructible_get_body_count (a.vd) + 8);
	/* saving changed nothing, and twice gives the same bytes */
	again = lrg_destructible_save_snapshot (LRG_DESTRUCTIBLE (a.vd));
	g_assert_true (g_bytes_equal (snapshot, again));

	/* into the intact copy: the chunks that differ are replaced through
	 * the world's own path (listeners hear chunk-changed) */
	g_signal_connect (b.voxels, "chunk-changed", G_CALLBACK (count_chunk_changes), &changes);
	{
		/* a mesher that is up to date: nothing is dirty before the load */
		g_autoptr(GArray) meshed = lrg_voxel_world_take_dirty_chunks (b.voxels);
		g_autoptr(GArray) dirty = NULL;

		g_assert_true (lrg_destructible_load_snapshot (LRG_DESTRUCTIBLE (b.vd), snapshot, &error));
		g_assert_no_error (error);
		/* ... and the replaced chunks are, after it: re-meshed and re-lit
		 * as after an edit */
		dirty = lrg_voxel_world_take_dirty_chunks (b.voxels);
		g_assert_cmpuint (dirty->len, >, 0);
	}
	g_assert_cmpuint (changes, >, 0);
	g_assert_cmpuint (voxel_differences (a.voxels, b.voxels), ==, 0);
	g_assert_cmpuint (lrg_voxel_world_checksum (a.voxels), ==, lrg_voxel_world_checksum (b.voxels));
	g_assert_cmpuint (lrg_sim_stateful_checksum (LRG_SIM_STATEFUL (a.vd)), ==,
	                  lrg_sim_stateful_checksum (LRG_SIM_STATEFUL (b.vd)));
	g_assert_cmpuint (lrg_voxel_destructible_get_body_count (b.vd), ==, lrg_voxel_destructible_get_body_count (a.vd));
	back = lrg_destructible_save_snapshot (LRG_DESTRUCTIBLE (b.vd));
	g_assert_true (g_bytes_equal (snapshot, back));

	/* the same snapshot again: every chunk is already equal, no chunk is
	 * touched (no re-meshing for a repeated page) */
	changes = 0;
	g_assert_true (lrg_destructible_load_snapshot (LRG_DESTRUCTIBLE (b.vd), snapshot, &error));
	g_assert_no_error (error);
	g_assert_cmpuint (changes, ==, 0);

	/* both go on alike */
	for (i = 0; i < 200; i++)
	{
		voxel_side_step (&a, 1);
		voxel_side_step (&b, 1);
		g_assert_cmpuint (lrg_sim_stateful_checksum (LRG_SIM_STATEFUL (a.vd)), ==,
		                  lrg_sim_stateful_checksum (LRG_SIM_STATEFUL (b.vd)));
		g_assert_cmpuint (lrg_voxel_world_checksum (a.voxels), ==, lrg_voxel_world_checksum (b.voxels));
	}

	/* b goes its own way (another hole), then loads a's state of now:
	 * its own edits are undone, a's are there */
	voxel_blast (&b, 0.0, 4.0, 0.5, 99);
	voxel_side_step (&b, 3);
	g_assert_cmpuint (voxel_differences (a.voxels, b.voxels), >, 0);
	g_clear_pointer (&snapshot, g_bytes_unref);
	snapshot = lrg_destructible_save_snapshot (LRG_DESTRUCTIBLE (a.vd));
	g_assert_true (lrg_destructible_load_snapshot (LRG_DESTRUCTIBLE (b.vd), snapshot, &error));
	g_assert_no_error (error);
	g_assert_cmpuint (voxel_differences (a.voxels, b.voxels), ==, 0);
	g_assert_cmpuint (lrg_voxel_world_checksum (a.voxels), ==, lrg_voxel_world_checksum (b.voxels));

	g_signal_handlers_disconnect_by_func (b.voxels, G_CALLBACK (count_chunk_changes), &changes);
	voxel_side_clear (&b);
	voxel_side_clear (&a);
}

/* Hostile voxel snapshots: refused, and the receiving side (which has
 * holes and a flying piece of its own, so every part of a load would
 * show) is exactly as it was. */
static void
test_voxel_hostile (void)
{
	VoxelSide          a;
	VoxelSide          b;
	g_autoptr(GBytes)  snapshot = NULL;
	g_autoptr(GBytes)  before = NULL;
	g_autoptr(GError)  error = NULL;
	const guint8      *data;
	guint64            voxels_before;
	gsize              n = 0;
	gsize              own_len;
	gsize              world_len;
	gsize              i;
	guint              refused = 0;

	voxel_side_init (&a);
	voxel_side_init (&b);
	voxel_blast (&a, -4.0, 3.5, 0.5, 11);
	voxel_blast (&a, 5.5, 1.5, 6.5, 12);
	voxel_side_step (&a, 20);
	g_assert_cmpuint (lrg_voxel_destructible_get_body_count (a.vd), >, 0);
	snapshot = lrg_destructible_save_snapshot (LRG_DESTRUCTIBLE (a.vd));
	data = g_bytes_get_data (snapshot, &n);
	own_len = read_u32 (snapshot, 8);
	world_len = read_u32 (snapshot, 12 + own_len);

	/* the receiver's own, different damage */
	voxel_blast (&b, 2.0, 5.0, 0.5, 21);
	voxel_blast (&b, 5.5, 1.5, 6.5, 22);
	voxel_side_step (&b, 20);
	g_assert_cmpuint (lrg_voxel_destructible_get_body_count (b.vd), >, 0);
	before = lrg_destructible_save_snapshot (LRG_DESTRUCTIBLE (b.vd));
	voxels_before = lrg_voxel_world_checksum (b.voxels);

#define REFUSED(bytes) \
	G_STMT_START { \
		g_autoptr(GBytes) now_ = NULL; \
		g_assert_false (lrg_destructible_load_snapshot (LRG_DESTRUCTIBLE (b.vd), (bytes), &error)); \
		g_assert_nonnull (error); \
		g_clear_error (&error); \
		now_ = lrg_destructible_save_snapshot (LRG_DESTRUCTIBLE (b.vd)); \
		g_assert_true (g_bytes_equal (before, now_)); \
		g_assert_cmpuint (lrg_voxel_world_checksum (b.voxels), ==, voxels_before); \
		refused++; \
	} G_STMT_END

	/* every truncation (a prime stride through the long middle keeps the
	 * test quick; the first and last 64 cuts are all tried) */
	for (i = 0; i < n; i += (i < 64 || i + 64 >= n) ? 1 : 37)
	{
		g_autoptr(GBytes) part = g_bytes_new_from_bytes (snapshot, 0, i);

		REFUSED (part);
	}
	/* single flipped bytes: the trailing checksum catches each */
	for (i = 0; i < n; i += (i < 64 || i + 64 >= n) ? 1 : 41)
	{
		g_autofree guint8 *copy = g_memdup2 (data, n);
		g_autoptr(GBytes)  bad = NULL;

		copy[i] ^= 0x20;
		bad = g_bytes_new (copy, n);
		REFUSED (bad);
	}
	/* the bare state where a snapshot belongs (protocol 1's payload),
	 * and bytes that are nothing */
	{
		g_autoptr(GBytes) bare = state_bytes (a.vd);
		g_autoptr(GBytes) junk = g_bytes_new_static ("not a snapshot at all, just words", 33);
		g_autoptr(GBytes) empty = g_bytes_new_static ("", 0);

		REFUSED (bare);
		REFUSED (junk);
		REFUSED (empty);
	}
	/* a valid checksum over a wrong inside: the container's own fields */
	{
		g_autoptr(GBytes) magic = reseal (snapshot, 0, 0x01);
		g_autoptr(GBytes) version = reseal (snapshot, 4, 0x02);
		g_autoptr(GBytes) own_size = reseal (snapshot, 8, 0x01);
		g_autoptr(GBytes) pose_count = reseal (snapshot, 16 + own_len + world_len, 0x01);

		REFUSED (magic);
		REFUSED (version);
		REFUSED (own_size);
		REFUSED (pose_count);
	}
	/* ... the own state (its magic): refused by its loader AFTER the
	 * voxels went in; they are put back */
	{
		g_autoptr(GBytes) bad_own = reseal (snapshot, 12, 0x01);

		REFUSED (bad_own);
	}
	/* ... the chunk block (its chunk count): refused before anything
	 * changed */
	{
		g_autoptr(GBytes) bad_world = reseal (snapshot, 16 + own_len, 0x40);

		REFUSED (bad_world);
	}
	/* ... a pose that is no rotation, and one that is far from where the
	 * state puts the piece (found only after the state went in) */
	{
		gsize             pose = 20 + own_len + world_len;
		g_autoptr(GBytes) not_unit = reseal (snapshot, pose + 12 + 3, 0x40);   /* exponent of q.x */
		g_autoptr(GBytes) far_away = reseal (snapshot, pose + 3, 0x04);        /* exponent of centre.x */

		REFUSED (not_unit);
		REFUSED (far_away);
	}
#undef REFUSED
	g_assert_cmpuint (refused, >, 200);

	/* the control: the snapshot itself loads */
	g_assert_true (lrg_destructible_load_snapshot (LRG_DESTRUCTIBLE (b.vd), snapshot, &error));
	g_assert_no_error (error);
	g_assert_cmpuint (lrg_voxel_world_checksum (a.voxels), ==, lrg_voxel_world_checksum (b.voxels));

	voxel_side_clear (&b);
	voxel_side_clear (&a);
}

/* ==========================================================================
 * LrgDestructibleMesh
 * ========================================================================== */

typedef struct
{
	LrgDynamicsWorld    *dynamics;
	LrgDestructionWorld *world;
	LrgDestructibleMesh *tower;
} MeshSide;

static void
mesh_side_init (MeshSide *side)
{
	g_autoptr(LrgDestructionMaterial) stone = lrg_destruction_material_new_preset ("stone", NULL);
	g_autoptr(LrgFracture)            fracture = lrg_fracture_new ();
	const gfloat                      half[3] = { 0.6f, 3.0f, 0.6f };
	const gfloat                      up[3] = { 0.0f, 1.0f, 0.0f };
	const gfloat                      gravity[3] = { 0.0f, -9.81f, 0.0f };
	gfloat                            m[16];
	guint                             plane = 0;

	memset (side, 0, sizeof (*side));
	g_object_set (stone, "debris-lifetime", 6.0, NULL);
	side->dynamics = lrg_dynamics_world_new ();
	lrg_dynamics_world_set_gravity (side->dynamics, gravity, NULL);
	lrg_dynamics_world_set_material (side->dynamics, 0.0f, 0.9f, NULL);
	lrg_dynamics_world_add_plane (side->dynamics, up, 0.0f, &plane, NULL);
	side->world = lrg_destruction_world_new ();
	lrg_destruction_world_set_dynamics (side->world, side->dynamics);
	g_object_set (side->world, "contact-damage", FALSE, NULL);

	g_assert_true (lrg_fracture_set_box (fracture, half, NULL));
	g_object_set (fracture, "pattern", LRG_FRACTURE_PATTERN_VORONOI, "chunk-count", 16u, "seed", 42u,
	              "seed-mode", LRG_FRACTURE_SEED_GRID, "grid-jitter", 0.35f, NULL);
	g_assert_true (lrg_fracture_build (fracture, NULL));
	lrg_math3d_identity (m);
	m[13] = 3.0f;
	side->tower = lrg_destructible_mesh_new ("tower");
	g_assert_cmpuint (lrg_destructible_mesh_add_part (side->tower, fracture, stone, m, NULL), !=, LRG_STRESS_SOLVER_NONE);
	g_object_set (side->tower, "strength-scale", 0.1, NULL);
	g_assert_true (lrg_destruction_world_add (side->world, LRG_DESTRUCTIBLE (side->tower), NULL));
}

static void
mesh_side_clear (MeshSide *side)
{
	g_clear_object (&side->world);
	g_clear_object (&side->tower);
	g_clear_object (&side->dynamics);
}

static void
mesh_side_step (MeshSide *side,
                guint     n)
{
	guint i;

	for (i = 0; i < n; i++)
	{
		lrg_dynamics_world_step (side->dynamics, 1.0f / 60.0f, NULL, NULL);
		lrg_destruction_world_step (side->world, 1.0 / 60.0);
	}
}

static void
mesh_blast (MeshSide *side,
            gdouble   y,
            guint64   seed)
{
	const gdouble             p[3] = { 0.0, y, 0.3 };
	g_autoptr(LrgDamageEvent) event = lrg_damage_event_new_explosion (p, 1.8, 5.0e5);

	event->seed = seed;
	lrg_destruction_world_apply_damage (side->world, event, NULL);
}

static GBytes *
mesh_records (MeshSide *side)
{
	return lrg_debris_manager_save_owner (lrg_destruction_world_get_debris_manager (side->world), "tower");
}

/* mesh_contacts_size:
 * The size of a version 2 mesh snapshot's contacts block that starts at
 * @at: the falling bodies' tags (count, u32 each), the chunks with a
 * static body (count, u32 each), the dynamics world's contact state
 * (length, bytes). The two counts are returned. */
static gsize
mesh_contacts_size (GBytes *snapshot,
                    gsize   at,
                    guint  *n_falling,
                    guint  *n_static)
{
	guint32 tags = read_u32 (snapshot, at);
	guint32 statics = read_u32 (snapshot, at + 4 + 4 * (gsize) tags);
	guint32 length = read_u32 (snapshot, at + 4 + 4 * (gsize) tags + 4 + 4 * (gsize) statics);

	*n_falling = tags;
	*n_static = statics;
	return 4 + 4 * (gsize) tags + 4 + 4 * (gsize) statics + 4 + (gsize) length;
}

/* The mesh snapshot's layout; a load into an intact copy and into the
 * sender itself gives the very same snapshot back (state, debris
 * records, poses to the bit); a load onto a side with other pieces
 * replaces them, bodies included. */
static void
test_mesh_round_trip (void)
{
	MeshSide           a;
	MeshSide           b;
	LrgDebrisManager  *a_debris;
	LrgDebrisManager  *b_debris;
	g_autoptr(GBytes)  snapshot = NULL;
	g_autoptr(GBytes)  own = NULL;
	g_autoptr(GBytes)  records = NULL;
	g_autoptr(GBytes)  back = NULL;
	g_autoptr(GBytes)  self_back = NULL;
	g_autoptr(GError)  error = NULL;
	gsize              own_len;
	gsize              records_len;
	guint              pieces;
	guint              bodies_before;
	guint              i;

	mesh_side_init (&a);
	mesh_side_init (&b);
	a_debris = lrg_destruction_world_get_debris_manager (a.world);
	b_debris = lrg_destruction_world_get_debris_manager (b.world);
	g_assert_nonnull (LRG_DESTRUCTIBLE_GET_IFACE (a.tower)->save_snapshot);
	g_assert_nonnull (LRG_DESTRUCTIBLE_GET_IFACE (a.tower)->load_snapshot);

	/* an intact mesh: its state, an empty record block, no poses, and
	 * (0.18.1) the contact state of its chunks' static bodies: nothing
	 * falls, every chunk stands */
	{
		g_autoptr(GBytes) intact = lrg_destructible_save_snapshot (LRG_DESTRUCTIBLE (a.tower));
		g_autoptr(GBytes) state = state_bytes (a.tower);
		gsize             contacts_at = 8 + 4 + g_bytes_get_size (state) + 4 + 24 + 4;
		guint             n_falling = 99;
		guint             n_static = 0;
		gsize             contacts = mesh_contacts_size (intact, contacts_at, &n_falling, &n_static);

		g_assert_cmpuint (n_falling, ==, 0);
		g_assert_cmpuint (n_static, ==, lrg_destructible_mesh_get_chunk_count (a.tower));
		g_assert_cmpuint (g_bytes_get_size (intact), ==, contacts_at + contacts + 8);
		g_assert_true (lrg_destructible_load_snapshot (LRG_DESTRUCTIBLE (b.tower), intact, &error));
		g_assert_no_error (error);
	}

	/* the foot goes; the tower topples and breaks up; rubble tumbles */
	mesh_blast (&a, 1.0, 71);
	mesh_side_step (&a, 70);
	pieces = lrg_debris_manager_get_piece_count (a_debris);
	g_assert_cmpuint (pieces, >=, 4);

	/* layout: magic "LRMS", version 2 (0.18.1), own state, debris
	 * records, one exact pose (tag + 7 floats) per living body, the
	 * contacts block (every piece is a falling body the dynamics world
	 * holds, and it has a contact state), the checksum */
	snapshot = lrg_destructible_save_snapshot (LRG_DESTRUCTIBLE (a.tower));
	own = state_bytes (a.tower);
	records = mesh_records (&a);
	own_len = g_bytes_get_size (own);
	records_len = g_bytes_get_size (records);
	g_assert_cmpuint (records_len, ==, 16 + 41 * pieces + 8);
	g_assert_cmpuint (read_u32 (snapshot, 0), ==, 0x534d524cu);
	g_assert_cmpuint (read_u32 (snapshot, 4), ==, 2);
	g_assert_cmpuint (read_u32 (snapshot, 8), ==, own_len);
	g_assert_cmpuint (read_u32 (snapshot, 12 + own_len), ==, records_len);
	g_assert_cmpuint (read_u32 (snapshot, 16 + own_len + records_len), ==, pieces);
	{
		gsize contacts_at = 20 + own_len + records_len + 32 * pieces;
		guint n_falling = 0;
		guint n_static = 0;
		gsize contacts = mesh_contacts_size (snapshot, contacts_at, &n_falling, &n_static);

		g_assert_cmpuint (n_falling, ==, pieces);
		g_assert_cmpuint (n_static, <, lrg_destructible_mesh_get_chunk_count (a.tower));
		/* more than the three counts: the dynamics world's bytes are there */
		g_assert_cmpuint (contacts, >, 12 + 4 * (gsize) (n_falling + n_static));
		g_assert_cmpuint (g_bytes_get_size (snapshot), ==, contacts_at + contacts + 8);
	}

	/* into the intact copy: the same snapshot comes back, to the bit */
	bodies_before = lrg_dynamics_world_get_body_count (b.dynamics);
	g_assert_true (lrg_destructible_load_snapshot (LRG_DESTRUCTIBLE (b.tower), snapshot, &error));
	g_assert_no_error (error);
	back = lrg_destructible_save_snapshot (LRG_DESTRUCTIBLE (b.tower));
	g_assert_true (g_bytes_equal (snapshot, back));
	g_assert_cmpuint (lrg_debris_manager_get_piece_count (b_debris), ==, pieces);
	g_assert_cmpuint (lrg_dynamics_world_get_body_count (b.dynamics), ==, lrg_dynamics_world_get_body_count (a.dynamics));
	g_assert_cmpuint (lrg_dynamics_world_get_body_count (b.dynamics), !=, bodies_before);
	/* the pieces carry the sender's ages, not new ones */
	{
		g_autoptr(GArray) ids = lrg_debris_manager_get_piece_ids (b_debris);

		for (i = 0; i < ids->len; i++)
			g_assert_cmpfloat (lrg_debris_manager_get_piece_age (b_debris, g_array_index (ids, guint, i)), >, 0.0);
	}

	/* into the sender itself: a rebuild of its own bodies that changes
	 * nothing (what a refused page's rollback relies on) */
	g_assert_true (lrg_destructible_load_snapshot (LRG_DESTRUCTIBLE (a.tower), snapshot, &error));
	g_assert_no_error (error);
	self_back = lrg_destructible_save_snapshot (LRG_DESTRUCTIBLE (a.tower));
	g_assert_true (g_bytes_equal (snapshot, self_back));
	g_assert_cmpuint (lrg_debris_manager_get_piece_count (a_debris), ==, pieces);

	/* b breaks its own way (other pieces, other tags in play), then
	 * takes a's snapshot of a later moment: its pieces, their bodies and
	 * their records are a's again */
	lrg_destructible_restore (LRG_DESTRUCTIBLE (b.tower));
	g_assert_cmpuint (lrg_debris_manager_get_piece_count (b_debris), ==, 0);
	mesh_blast (&b, 4.5, 81);
	mesh_side_step (&b, 25);
	g_assert_cmpuint (lrg_debris_manager_get_piece_count (b_debris), >, 0);
	mesh_side_step (&a, 30);
	g_clear_pointer (&snapshot, g_bytes_unref);
	g_clear_pointer (&back, g_bytes_unref);
	snapshot = lrg_destructible_save_snapshot (LRG_DESTRUCTIBLE (a.tower));
	g_assert_true (lrg_destructible_load_snapshot (LRG_DESTRUCTIBLE (b.tower), snapshot, &error));
	g_assert_no_error (error);
	back = lrg_destructible_save_snapshot (LRG_DESTRUCTIBLE (b.tower));
	g_assert_true (g_bytes_equal (snapshot, back));
	g_assert_cmpuint (lrg_debris_manager_get_piece_count (b_debris), ==, lrg_debris_manager_get_piece_count (a_debris));
	/* no body of b's old pieces is left behind in its dynamics world */
	g_assert_cmpuint (lrg_dynamics_world_get_body_count (b.dynamics), ==, lrg_dynamics_world_get_body_count (a.dynamics));

	mesh_side_clear (&b);
	mesh_side_clear (&a);
}

/* Hostile mesh snapshots: refused, and the receiver (rubble of its own
 * in the air) gives the same snapshot as before: state, records, poses,
 * and the same number of bodies in its dynamics world. */
static void
test_mesh_hostile (void)
{
	MeshSide           a;
	MeshSide           b;
	g_autoptr(GBytes)  snapshot = NULL;
	g_autoptr(GBytes)  before = NULL;
	g_autoptr(GError)  error = NULL;
	const guint8      *data;
	gsize              n = 0;
	gsize              own_len;
	gsize              records_len;
	gsize              i;
	guint              bodies;
	guint              refused = 0;

	mesh_side_init (&a);
	mesh_side_init (&b);
	mesh_blast (&a, 1.0, 71);
	mesh_side_step (&a, 70);
	snapshot = lrg_destructible_save_snapshot (LRG_DESTRUCTIBLE (a.tower));
	data = g_bytes_get_data (snapshot, &n);
	own_len = read_u32 (snapshot, 8);
	records_len = read_u32 (snapshot, 12 + own_len);
	g_assert_cmpuint (read_u32 (snapshot, 16 + own_len + records_len), >=, 4);

	mesh_blast (&b, 4.5, 81);
	mesh_side_step (&b, 25);
	g_assert_cmpuint (lrg_debris_manager_get_piece_count (lrg_destruction_world_get_debris_manager (b.world)), >, 0);
	before = lrg_destructible_save_snapshot (LRG_DESTRUCTIBLE (b.tower));
	bodies = lrg_dynamics_world_get_body_count (b.dynamics);

#define REFUSED(bytes) \
	G_STMT_START { \
		g_autoptr(GBytes) now_ = NULL; \
		g_assert_false (lrg_destructible_load_snapshot (LRG_DESTRUCTIBLE (b.tower), (bytes), &error)); \
		g_assert_nonnull (error); \
		g_clear_error (&error); \
		now_ = lrg_destructible_save_snapshot (LRG_DESTRUCTIBLE (b.tower)); \
		g_assert_true (g_bytes_equal (before, now_)); \
		g_assert_cmpuint (lrg_dynamics_world_get_body_count (b.dynamics), ==, bodies); \
		refused++; \
	} G_STMT_END

	for (i = 0; i < n; i += (i < 64 || i + 64 >= n) ? 1 : 37)
	{
		g_autoptr(GBytes) part = g_bytes_new_from_bytes (snapshot, 0, i);

		REFUSED (part);
	}
	for (i = 0; i < n; i += (i < 64 || i + 64 >= n) ? 1 : 41)
	{
		g_autofree guint8 *copy = g_memdup2 (data, n);
		g_autoptr(GBytes)  bad = NULL;

		copy[i] ^= 0x20;
		bad = g_bytes_new (copy, n);
		REFUSED (bad);
	}
	{
		g_autoptr(GBytes) bare = state_bytes (a.tower);
		g_autoptr(GBytes) junk = g_bytes_new_static ("not a snapshot at all, just words", 33);

		REFUSED (bare);
		REFUSED (junk);
	}
	/* a valid checksum over a wrong inside */
	{
		gsize             pose = 20 + own_len + records_len;
		g_autoptr(GBytes) magic = reseal (snapshot, 0, 0x01);
		g_autoptr(GBytes) version = reseal (snapshot, 4, 0x02);
		g_autoptr(GBytes) bad_own = reseal (snapshot, 12, 0x01);                       /* the state's magic */
		g_autoptr(GBytes) bad_records = reseal (snapshot, 16 + own_len + 4, 0x01);     /* the records' version */
		g_autoptr(GBytes) pose_count = reseal (snapshot, pose - 4, 0x01);
		g_autoptr(GBytes) wrong_tag = reseal (snapshot, pose, 0x40);                   /* first pose's tag */
		g_autoptr(GBytes) not_unit = reseal (snapshot, pose + 4 + 12 + 3, 0x40);       /* exponent of q.x */
		g_autoptr(GBytes) far_away = reseal (snapshot, pose + 4 + 3, 0x04);            /* exponent of centre.x */

		REFUSED (magic);
		REFUSED (version);
		REFUSED (bad_own);
		REFUSED (bad_records);
		REFUSED (pose_count);
		/* these two are found only after the state went in: undone */
		REFUSED (wrong_tag);
		REFUSED (far_away);
		REFUSED (not_unit);
	}
#undef REFUSED
	g_assert_cmpuint (refused, >, 200);

	/* the control */
	g_assert_true (lrg_destructible_load_snapshot (LRG_DESTRUCTIBLE (b.tower), snapshot, &error));
	g_assert_no_error (error);
	{
		g_autoptr(GBytes) back = lrg_destructible_save_snapshot (LRG_DESTRUCTIBLE (b.tower));

		g_assert_true (g_bytes_equal (snapshot, back));
	}

	mesh_side_clear (&b);
	mesh_side_clear (&a);
}

/* A mesh outside any world has no debris manager: its snapshot has an
 * empty record part and no poses, and loads. */
static void
test_mesh_without_world (void)
{
	g_autoptr(LrgDestructionMaterial) stone = lrg_destruction_material_new_preset ("stone", NULL);
	g_autoptr(LrgFracture)            fracture = lrg_fracture_new ();
	g_autoptr(LrgDestructibleMesh)    a = lrg_destructible_mesh_new ("lone");
	g_autoptr(LrgDestructibleMesh)    b = lrg_destructible_mesh_new ("lone");
	const gfloat                      half[3] = { 0.5f, 0.5f, 0.5f };
	g_autoptr(GBytes)                 snapshot = NULL;
	g_autoptr(GBytes)                 state = NULL;
	g_autoptr(GBytes)                 back = NULL;
	g_autoptr(GError)                 error = NULL;
	gfloat                            m[16];

	g_assert_true (lrg_fracture_set_box (fracture, half, NULL));
	g_object_set (fracture, "chunk-count", 6u, "seed", 3u, NULL);
	g_assert_true (lrg_fracture_build (fracture, NULL));
	lrg_math3d_identity (m);
	lrg_destructible_mesh_add_part (a, fracture, stone, m, NULL);
	lrg_destructible_mesh_add_part (b, fracture, stone, m, NULL);
	g_assert_true (lrg_destructible_mesh_prepare (a, NULL));
	g_assert_true (lrg_destructible_mesh_prepare (b, NULL));

	snapshot = lrg_destructible_save_snapshot (LRG_DESTRUCTIBLE (a));
	state = state_bytes (a);
	/* magic, version, state, empty records, zero poses, an empty
	 * contacts block (no falling body, no static body, no contact
	 * state: three zero counts), checksum */
	g_assert_cmpuint (g_bytes_get_size (snapshot), ==, 8 + 4 + g_bytes_get_size (state) + 4 + 4 + 12 + 8);
	g_assert_true (lrg_destructible_load_snapshot (LRG_DESTRUCTIBLE (b), snapshot, &error));
	g_assert_no_error (error);
	back = lrg_destructible_save_snapshot (LRG_DESTRUCTIBLE (b));
	g_assert_true (g_bytes_equal (snapshot, back));
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);

	g_test_add_func ("/destruction/snapshot/default-is-state", test_default_is_state);
	g_test_add_func ("/destruction/snapshot/voxel-round-trip", test_voxel_round_trip);
	g_test_add_func ("/destruction/snapshot/voxel-hostile", test_voxel_hostile);
	g_test_add_func ("/destruction/snapshot/mesh-round-trip", test_mesh_round_trip);
	g_test_add_func ("/destruction/snapshot/mesh-hostile", test_mesh_hostile);
	g_test_add_func ("/destruction/snapshot/mesh-without-world", test_mesh_without_world);
	return g_test_run ();
}
