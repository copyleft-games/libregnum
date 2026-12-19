/* test-debris-order.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The debris manager's piece order on a late joiner (0.24.1).
 *
 * A manager holds the pieces of all owners in one array, in id order,
 * and works through it in that order: which piece is frozen first, which
 * is removed first, which the budget evicts. A server's ids interleave
 * its destructibles' pieces in the order they were spawned. A late
 * joiner gets one snapshot per destructible, so until 0.24.1 its manager
 * numbered owner A's pieces, then owner B's: the same pieces in another
 * order. When pieces of two owners were removed in one step, their
 * bodies left the joiner's dynamics world in another order, the bodies
 * made next were ranked differently, and the joiner was no longer the
 * server's copy.
 *
 * Since 0.24.1 an owner block (lrg_debris_manager_save_owner()) carries
 * each piece's id and the manager's id counter, and a load puts the
 * pieces under the sender's ids: the array is a function of the blocks,
 * not of the order they were loaded in.
 *
 * - /debris-order/manager/...: the manager alone. Blocks loaded in every
 *   order give the sender's state byte for byte; removals of one step
 *   come in the sender's order; the budget evicts the sender's pieces;
 *   pieces made after the load get the sender's ids; a piece of another
 *   owner that sits on a claimed id is renumbered; hostile version 2
 *   blocks are refused and change nothing.
 * - /debris-order/mesh/same-step-expiry and /debris-order/mesh/budget:
 *   two fractured pillars in one world, damaged so that pieces of both
 *   are removed in one step (by expiry, by the budget) and, in the first,
 *   NEW rubble is made after that. Two late joiners load the two
 *   snapshots, one in each order, and must be the server's copy after
 *   every following step: destructible state checksums, owner records,
 *   whole snapshots (exact poses and the dynamics world's contact state,
 *   ranks included), every piece's body pose and velocity to the bit,
 *   the manager's own state, and each step's removals in order. Built
 *   against the 0.24.0 manager the first fails for the joiner that
 *   loaded east first and the second for both.
 * - /debris-order/mesh/version-1-records: a mesh snapshot whose records
 *   block is in the form 0.18.0 to 0.24.0 wrote still loads, and the
 *   joiner holds the server's pieces (under local ids, as it did then).
 */

#include <math.h>
#include <string.h>
#include <libregnum.h>

/* ==========================================================================
 * Helpers
 * ========================================================================== */

#define OWNER_MAGIC (0x4f44524cu)

static GBytes *
state_bytes (gpointer stateful)
{
	g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new ();

	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (stateful), buffer);
	return lrg_state_buffer_to_bytes (buffer);
}

/* fnv64:
 * The checksum owner blocks and snapshots end with (64-bit FNV-1a). */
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

static guint32
get_u32 (const guint8 *d)
{
	return (guint32) d[0] | ((guint32) d[1] << 8) | ((guint32) d[2] << 16) | ((guint32) d[3] << 24);
}

static void
put_u32 (GByteArray *out,
         guint32     v)
{
	guint8 b[4];

	b[0] = (guint8) v;
	b[1] = (guint8) (v >> 8);
	b[2] = (guint8) (v >> 16);
	b[3] = (guint8) (v >> 24);
	g_byte_array_append (out, b, 4);
}

static void
put_sum (GByteArray *out)
{
	guint64 sum = fnv64 (out->data, out->len);
	guint8  b[8];
	guint   i;

	for (i = 0; i < 8; i++)
		b[i] = (guint8) (sum >> (8 * i));
	g_byte_array_append (out, b, 8);
}

/* to_version_1:
 * The block 0.18.0 to 0.24.0 would have written for the same pieces: a
 * version 2 block without its id counter and without the ids, version 1
 * in the header, summed again. Version 1 is magic, version, count, then
 * 37 bytes a piece (tag, four doubles, settled), then the checksum. */
static GBytes *
to_version_1 (GBytes *block)
{
	GByteArray   *out = g_byte_array_new ();
	gsize         n = 0;
	const guint8 *d = g_bytes_get_data (block, &n);
	guint32       count;
	guint         i;

	g_assert_cmpuint (n, >=, 24);
	g_assert_cmpuint (get_u32 (d), ==, OWNER_MAGIC);
	g_assert_cmpuint (get_u32 (d + 4), ==, 2);
	count = get_u32 (d + 8);
	g_assert_cmpuint (n, ==, 16 + 41 * (gsize) count + 8);
	put_u32 (out, OWNER_MAGIC);
	put_u32 (out, 1);
	put_u32 (out, count);
	for (i = 0; i < count; i++)
		g_byte_array_append (out, d + 16 + 41 * (gsize) i + 4, 37);
	put_sum (out);
	return g_byte_array_free_to_bytes (out);
}

/* ids_block:
 * A hand-made version 2 block: @next_id, then @n records of id, tag and
 * plain values (volume 1, lifetime 5, age 0.5, never slept), correctly
 * summed; for blocks that are well-formed but make no sense. */
static GBytes *
ids_block (guint32      version,
           guint32      next_id,
           guint        n,
           const guint *ids,
           const guint *tags)
{
	g_autoptr(LrgStateBuffer) b = lrg_state_buffer_new ();
	const guint8             *data;
	gsize                     size = 0;
	guint                     i;

	lrg_state_buffer_write_uint32 (b, OWNER_MAGIC);
	lrg_state_buffer_write_uint32 (b, version);
	lrg_state_buffer_write_uint32 (b, n);
	lrg_state_buffer_write_uint32 (b, next_id);
	for (i = 0; i < n; i++)
	{
		lrg_state_buffer_write_uint32 (b, ids[i]);
		lrg_state_buffer_write_uint32 (b, tags[i]);
		lrg_state_buffer_write_double (b, 1.0);
		lrg_state_buffer_write_double (b, 5.0);
		lrg_state_buffer_write_double (b, 0.5);
		lrg_state_buffer_write_double (b, 0.0);
		lrg_state_buffer_write_uint8 (b, 0);
	}
	data = lrg_state_buffer_get_data (b, &size);
	lrg_state_buffer_write_uint64 (b, fnv64 (data, size));
	return lrg_state_buffer_to_bytes (b);
}

/* log_removed:
 * piece-removed handler: appends "owner:tag " to a GString. Only for
 * removals by update() and by calls, where the piece is still held
 * during the emission. */
static void
log_removed (LrgDebrisManager *manager,
             guint             piece,
             guint             body,
             gpointer          user_data)
{
	GString     *log = user_data;
	const gchar *owner = lrg_debris_manager_get_piece_owner (manager, piece);

	g_string_append_printf (log, "%s:%u ", owner != NULL ? owner : "?", lrg_debris_manager_get_piece_tag (manager, piece));
}

/* log_ids:
 * piece-removed handler for loads: appends "id/body " to a GString. */
static void
log_ids (LrgDebrisManager *manager,
         guint             piece,
         guint             body,
         gpointer          user_data)
{
	g_string_append_printf ((GString *) user_data, "%u/%u ", piece, body);
}

/* ==========================================================================
 * The manager alone
 * ========================================================================== */

static const gchar *const owners[3] = { "wall", "tower", "car" };

/* sender_history:
 * A sender whose three owners' pieces interleave: spawned at four
 * moments, some removed since, so the ids have gaps and no owner's ids
 * are a run. Bodies are plain numbers (no dynamics world). */
static LrgDebrisManager *
sender_history (void)
{
	LrgDebrisManager *m = lrg_debris_manager_new ();
	guint             k;

	/* ids 1..9: tower, car, wall, tower, car, wall, ...; tags 0, 0, 0, 1, ... */
	for (k = 0; k < 9; k++)
		lrg_debris_manager_add_piece (m, 100 + k, 0.5 + k, 4.0, owners[(k + 1) % 3], k / 3);
	lrg_debris_manager_update (m, 0.25, NULL);
	/* ids 10..13: car, car, wall, tower */
	lrg_debris_manager_add_piece (m, 110, 2.0, 0.0, "car", 7);
	lrg_debris_manager_add_piece (m, 111, 2.0, 3.0, "car", 8);
	lrg_debris_manager_add_piece (m, 112, 2.0, 3.0, "wall", 7);
	lrg_debris_manager_add_piece (m, 113, 2.0, 3.0, "tower", 7);
	lrg_debris_manager_update (m, 0.5, NULL);
	/* gaps: 2 (car), 6 (wall), 13 (tower, the newest: the counter stays 14) */
	g_assert_true (lrg_debris_manager_remove_piece (m, 2, FALSE));
	g_assert_true (lrg_debris_manager_remove_piece (m, 6, FALSE));
	g_assert_true (lrg_debris_manager_remove_piece (m, 13, FALSE));
	lrg_debris_manager_update (m, 0.125, NULL);
	g_assert_cmpuint (lrg_debris_manager_get_piece_count (m), ==, 10);
	return m;
}

/* receiver_rebuild:
 * What an owner does on the receiving side before it loads its records:
 * it rebuilds its bodies, and each new body becomes a piece under the
 * receiver's next local id. Tags are the sender's; bodies are 1000 +
 * owner * 100 + tag. */
static void
receiver_rebuild (LrgDebrisManager *sender,
                  LrgDebrisManager *receiver,
                  guint             owner)
{
	g_autoptr(GArray) ids = lrg_debris_manager_get_piece_ids (sender);
	guint             i;

	for (i = 0; i < ids->len; i++)
	{
		guint id = g_array_index (ids, guint, i);
		guint tag = lrg_debris_manager_get_piece_tag (sender, id);

		if (g_strcmp0 (lrg_debris_manager_get_piece_owner (sender, id), owners[owner]) == 0)
			lrg_debris_manager_add_piece (receiver, 1000 + owner * 100 + tag, 9.0, 9.0, owners[owner], tag);
	}
}

/* Blocks of three owners, loaded in all six orders, onto an empty manager
 * and onto one whose owners rebuilt their pieces first (local ids, as a
 * mesh does): the receiver's rollback state is the sender's byte for
 * byte, its next piece gets the sender's next id, and rebuilt pieces
 * kept their bodies. */
static void
test_manager_any_order (void)
{
	static const guint perms[6][3] = { { 0, 1, 2 }, { 0, 2, 1 }, { 1, 0, 2 }, { 1, 2, 0 }, { 2, 0, 1 }, { 2, 1, 0 } };
	g_autoptr(LrgDebrisManager) sender = sender_history ();
	g_autoptr(GBytes)           want = state_bytes (sender);
	GBytes                     *blocks[3] = { NULL, NULL, NULL };
	g_autoptr(GError)           error = NULL;
	guint                       rebuilt;
	guint                       p;
	guint                       k;

	for (k = 0; k < 3; k++)
	{
		guint count = 0;

		blocks[k] = lrg_debris_manager_save_owner (sender, owners[k]);
		g_assert_true (lrg_debris_manager_check_owner_state (blocks[k], &count, &error));
		g_assert_no_error (error);
		/* magic, version 2, count, id counter; 41 bytes a piece; checksum */
		g_assert_cmpuint (g_bytes_get_size (blocks[k]), ==, 16 + 41 * (gsize) count + 8);
		g_assert_cmpuint (get_u32 ((const guint8 *) g_bytes_get_data (blocks[k], NULL) + 4), ==,
		                  LRG_DEBRIS_OWNER_STATE_VERSION);
		g_assert_cmpuint (get_u32 ((const guint8 *) g_bytes_get_data (blocks[k], NULL) + 12), ==, 14);
	}
	/* saving changed nothing */
	{
		g_autoptr(GBytes) after = state_bytes (sender);

		g_assert_true (g_bytes_equal (want, after));
	}

	for (rebuilt = 0; rebuilt < 2; rebuilt++)
	{
		for (p = 0; p < 6; p++)
		{
			g_autoptr(LrgDebrisManager) receiver = lrg_debris_manager_new ();
			g_autoptr(GBytes)           got = NULL;
			g_autoptr(GArray)           ids = NULL;
			guint                       i;

			for (k = 0; k < 3; k++)
			{
				guint owner = perms[p][k];

				if (rebuilt)
					receiver_rebuild (sender, receiver, owner);
				g_assert_true (lrg_debris_manager_load_owner (receiver, owners[owner], blocks[owner], &error));
				g_assert_no_error (error);
			}
			got = state_bytes (receiver);
			if (!g_bytes_equal (want, got))
				g_error ("load order %u%u%u (%s): the receiver's manager state is not the sender's",
				         perms[p][0], perms[p][1], perms[p][2], rebuilt ? "rebuilt pieces" : "empty manager");
			/* every owner's block is the sender's again */
			for (k = 0; k < 3; k++)
			{
				g_autoptr(GBytes) back = lrg_debris_manager_save_owner (receiver, owners[k]);

				g_assert_true (g_bytes_equal (blocks[k], back));
			}
			/* bodies: the rebuilt ones were kept, the others wait for theirs */
			ids = lrg_debris_manager_get_piece_ids (receiver);
			for (i = 0; i < ids->len; i++)
			{
				guint        id = g_array_index (ids, guint, i);
				const gchar *owner = lrg_debris_manager_get_piece_owner (receiver, id);
				guint        tag = lrg_debris_manager_get_piece_tag (receiver, id);
				guint        o = g_strcmp0 (owner, owners[0]) == 0 ? 0 : (g_strcmp0 (owner, owners[1]) == 0 ? 1 : 2);

				g_assert_cmpuint (lrg_debris_manager_get_piece_body (receiver, id), ==,
				                  rebuilt ? 1000 + o * 100 + tag : G_MAXUINT);
			}
			/* the next piece is numbered as the sender's next */
			g_assert_cmpuint (lrg_debris_manager_add_piece (receiver, 5, 1.0, 1.0, "new", 0), ==, 14);
		}
	}
	g_assert_cmpuint (lrg_debris_manager_add_piece (sender, 5, 1.0, 1.0, "new", 0), ==, 14);
	for (k = 0; k < 3; k++)
		g_bytes_unref (blocks[k]);
}

/* One step that removes pieces of two owners: the receiver announces (and
 * so removes) them in the sender's order, whichever block it loaded
 * first; and with a budget it evicts the pieces the sender evicts. */
static void
test_manager_removal_order (void)
{
	guint order;

	for (order = 0; order < 2; order++)
	{
		g_autoptr(LrgDebrisManager) sender = lrg_debris_manager_new ();
		g_autoptr(LrgDebrisManager) receiver = lrg_debris_manager_new ();
		g_autoptr(GString)          sent = g_string_new (NULL);
		g_autoptr(GString)          received = g_string_new (NULL);
		GBytes                     *blocks[2] = { NULL, NULL };
		g_autoptr(GBytes)           s_state = NULL;
		g_autoptr(GBytes)           r_state = NULL;
		g_autoptr(GError)           error = NULL;
		guint                       k;

		g_object_set (sender, "fade-time", 0.0, NULL);
		g_object_set (receiver, "fade-time", 0.0, NULL);
		/* tower, wall, wall, tower, tower, wall: all die after 1 s; then
		 * two that live on */
		lrg_debris_manager_add_piece (sender, 1, 1.0, 1.0, "tower", 0);
		lrg_debris_manager_add_piece (sender, 2, 1.0, 1.0, "wall", 0);
		lrg_debris_manager_add_piece (sender, 3, 1.0, 1.0, "wall", 1);
		lrg_debris_manager_add_piece (sender, 4, 1.0, 1.0, "tower", 1);
		lrg_debris_manager_add_piece (sender, 5, 1.0, 1.0, "tower", 2);
		lrg_debris_manager_add_piece (sender, 6, 1.0, 1.0, "wall", 2);
		lrg_debris_manager_add_piece (sender, 7, 1.0, 0.0, "wall", 3);
		lrg_debris_manager_add_piece (sender, 8, 1.0, 0.0, "tower", 3);
		lrg_debris_manager_update (sender, 0.5, NULL);

		blocks[0] = lrg_debris_manager_save_owner (sender, "wall");
		blocks[1] = lrg_debris_manager_save_owner (sender, "tower");
		for (k = 0; k < 2; k++)
		{
			guint which = order == 0 ? k : 1 - k;

			g_assert_true (lrg_debris_manager_load_owner (receiver, which == 0 ? "wall" : "tower", blocks[which], &error));
			g_assert_no_error (error);
		}

		g_signal_connect (sender, "piece-removed", G_CALLBACK (log_removed), sent);
		g_signal_connect (receiver, "piece-removed", G_CALLBACK (log_removed), received);
		lrg_debris_manager_update (sender, 0.75, NULL);
		lrg_debris_manager_update (receiver, 0.75, NULL);
		g_assert_cmpstr (sent->str, ==, "tower:0 wall:0 wall:1 tower:1 tower:2 wall:2 ");
		g_assert_cmpstr (received->str, ==, sent->str);

		/* five more of each side's own making, then a budget of 4: the
		 * oldest ids go, and they are the same pieces on both sides */
		for (k = 0; k < 5; k++)
		{
			g_assert_cmpuint (lrg_debris_manager_add_piece (sender, 20 + k, 1.0, 0.0, k % 2 ? "wall" : "tower", 10 + k), ==,
			                  lrg_debris_manager_add_piece (receiver, 20 + k, 1.0, 0.0, k % 2 ? "wall" : "tower", 10 + k));
		}
		g_string_truncate (sent, 0);
		g_string_truncate (received, 0);
		g_object_set (sender, "max-pieces", 4u, NULL);
		g_object_set (receiver, "max-pieces", 4u, NULL);
		lrg_debris_manager_update (sender, 0.0, NULL);
		lrg_debris_manager_update (receiver, 0.0, NULL);
		g_assert_cmpstr (sent->str, ==, "wall:3 tower:3 tower:10 ");
		g_assert_cmpstr (received->str, ==, sent->str);
		s_state = state_bytes (sender);
		r_state = state_bytes (receiver);
		g_assert_true (g_bytes_equal (s_state, r_state));
		g_signal_handlers_disconnect_by_func (sender, G_CALLBACK (log_removed), sent);
		g_signal_handlers_disconnect_by_func (receiver, G_CALLBACK (log_removed), received);
		g_bytes_unref (blocks[0]);
		g_bytes_unref (blocks[1]);
	}
}

/* A receiver with a history of its own. A piece of another owner on an
 * id the block claims is renumbered above every id in use and announced
 * under its old id; the owner's own pieces take the block's ids (bodies
 * kept), the ones the block lacks go; once the other owner's block is
 * loaded too, the manager is the sender's. */
static void
test_manager_displaced (void)
{
	g_autoptr(LrgDebrisManager) sender = lrg_debris_manager_new ();
	g_autoptr(LrgDebrisManager) receiver = lrg_debris_manager_new ();
	g_autoptr(GString)          log = g_string_new (NULL);
	g_autoptr(GBytes)           wall = NULL;
	g_autoptr(GBytes)           shed = NULL;
	g_autoptr(GBytes)           s_state = NULL;
	g_autoptr(GBytes)           r_state = NULL;
	g_autoptr(GError)           error = NULL;

	/* the sender: shed 1, wall 2, wall 3, shed 4, (5 removed), wall 6; next 7 */
	lrg_debris_manager_add_piece (sender, 1, 1.0, 5.0, "shed", 0);
	lrg_debris_manager_add_piece (sender, 2, 1.0, 5.0, "wall", 0);
	lrg_debris_manager_add_piece (sender, 3, 1.0, 5.0, "wall", 1);
	lrg_debris_manager_add_piece (sender, 4, 1.0, 5.0, "shed", 1);
	lrg_debris_manager_add_piece (sender, 5, 1.0, 5.0, "shed", 2);
	lrg_debris_manager_add_piece (sender, 6, 1.0, 5.0, "wall", 2);
	lrg_debris_manager_remove_piece (sender, 5, FALSE);
	lrg_debris_manager_update (sender, 0.5, NULL);
	wall = lrg_debris_manager_save_owner (sender, "wall");
	shed = lrg_debris_manager_save_owner (sender, "shed");

	/* the receiver: wall tag 2 (id 1), wall tag 9 (id 2), shed tag 1
	 * (id 3), shed tag 0 (id 4), a prop of its own (id 5), ... (id 9) */
	lrg_debris_manager_add_piece (receiver, 71, 9.0, 1.0, "wall", 2);
	lrg_debris_manager_add_piece (receiver, 72, 9.0, 1.0, "wall", 9);
	lrg_debris_manager_add_piece (receiver, 81, 9.0, 1.0, "shed", 1);
	lrg_debris_manager_add_piece (receiver, 80, 9.0, 1.0, "shed", 0);
	lrg_debris_manager_add_piece (receiver, 90, 9.0, 1.0, "prop", 0);
	lrg_debris_manager_add_piece (receiver, 0, 0.0, 0.0, "x", 0);
	lrg_debris_manager_add_piece (receiver, 0, 0.0, 0.0, "x", 1);
	lrg_debris_manager_add_piece (receiver, 0, 0.0, 0.0, "x", 2);
	lrg_debris_manager_add_piece (receiver, 91, 9.0, 1.0, "prop", 1);
	g_assert_cmpuint (lrg_debris_manager_remove_owner (receiver, "x"), ==, 3);

	/* wall claims 2, 3, 6. Receiver before: wall(1,2) shed(3,4) prop(5,9).
	 * - wall tag 2: id 1 -> 6 (body 71 kept); wall tag 9: dropped;
	 * - shed tag 1 sits on 3: displaced; the top is past the sender's
	 *   counter (7) and past the highest id that stays (prop's 9): 10;
	 * - wall tags 0 and 1: new under 2 and 3, no body;
	 * - shed tag 0 (4) and the props (5, 9) stay; next id 11 */
	g_signal_connect (receiver, "piece-removed", G_CALLBACK (log_ids), log);
	g_assert_true (lrg_debris_manager_load_owner (receiver, "wall", wall, &error));
	g_assert_no_error (error);
	/* announced after the load, in the old id order: renumbered (1),
	 * dropped (2), displaced (3); bodies as they were */
	g_assert_cmpstr (log->str, ==, "1/71 2/72 3/81 ");
	g_assert_cmpuint (lrg_debris_manager_find_piece (receiver, "wall", 0), ==, 2);
	g_assert_cmpuint (lrg_debris_manager_find_piece (receiver, "wall", 1), ==, 3);
	g_assert_cmpuint (lrg_debris_manager_find_piece (receiver, "wall", 2), ==, 6);
	g_assert_cmpuint (lrg_debris_manager_find_piece (receiver, "wall", 9), ==, 0);
	g_assert_cmpuint (lrg_debris_manager_get_piece_body (receiver, 6), ==, 71);
	g_assert_cmpuint (lrg_debris_manager_get_piece_body (receiver, 2), ==, G_MAXUINT);
	g_assert_cmpfloat (lrg_debris_manager_get_piece_age (receiver, 6), ==, 0.5);
	g_assert_cmpuint (lrg_debris_manager_find_piece (receiver, "shed", 1), ==, 10);
	g_assert_cmpuint (lrg_debris_manager_get_piece_body (receiver, 10), ==, 81);
	g_assert_cmpfloat (lrg_debris_manager_get_piece_volume (receiver, 10), ==, 9.0);
	g_assert_cmpuint (lrg_debris_manager_find_piece (receiver, "shed", 0), ==, 4);
	g_assert_cmpuint (lrg_debris_manager_find_piece (receiver, "prop", 0), ==, 5);
	g_assert_cmpuint (lrg_debris_manager_find_piece (receiver, "prop", 1), ==, 9);
	/* the array is in id order again */
	{
		g_autoptr(GArray) ids = lrg_debris_manager_get_piece_ids (receiver);
		static const guint want[7] = { 2, 3, 4, 5, 6, 9, 10 };
		guint              i;

		g_assert_cmpuint (ids->len, ==, 7);
		for (i = 0; i < 7; i++)
			g_assert_cmpuint (g_array_index (ids, guint, i), ==, want[i]);
	}
	/* a second load of the same block changes nothing and announces nothing */
	{
		g_autoptr(GBytes) before = state_bytes (receiver);
		g_autoptr(GBytes) after = NULL;

		g_string_truncate (log, 0);
		g_assert_true (lrg_debris_manager_load_owner (receiver, "wall", wall, &error));
		g_assert_no_error (error);
		after = state_bytes (receiver);
		g_assert_true (g_bytes_equal (before, after));
		g_assert_cmpstr (log->str, ==, "");
	}

	/* shed claims 1 and 4: tag 0 (4 -> 1), tag 1 (10 -> 4); nothing is
	 * displaced. The props are the receiver's own: remove them and the
	 * manager is the sender's, counter included */
	g_assert_true (lrg_debris_manager_load_owner (receiver, "shed", shed, &error));
	g_assert_no_error (error);
	g_assert_cmpstr (log->str, ==, "4/80 10/81 ");
	g_assert_cmpuint (lrg_debris_manager_get_piece_body (receiver, 1), ==, 80);
	g_assert_cmpuint (lrg_debris_manager_get_piece_body (receiver, 4), ==, 81);
	g_signal_handlers_disconnect_by_func (receiver, G_CALLBACK (log_ids), log);
	g_assert_cmpuint (lrg_debris_manager_remove_owner (receiver, "prop"), ==, 2);
	/* the counter is still past the prop that was above the sender's: an
	 * empty block (the sender's counter, no piece) brings it back */
	{
		g_autoptr(GBytes) none = lrg_debris_manager_save_owner (sender, "prop");

		g_assert_cmpuint (g_bytes_get_size (none), ==, 16 + 8);
		g_assert_true (lrg_debris_manager_load_owner (receiver, "prop", none, &error));
		g_assert_no_error (error);
	}
	s_state = state_bytes (sender);
	r_state = state_bytes (receiver);
	g_assert_true (g_bytes_equal (s_state, r_state));
	g_assert_cmpuint (lrg_debris_manager_add_piece (receiver, 1, 1.0, 1.0, "new", 0), ==, 7);
}

/* Hostile version 2 blocks, correctly summed: refused by the check and
 * by the load, and the manager is exactly as it was. Truncations and
 * flipped bytes of a real block too. */
static void
test_manager_hostile (void)
{
	g_autoptr(LrgDebrisManager) m = lrg_debris_manager_new ();
	g_autoptr(GString)          log = g_string_new (NULL);
	g_autoptr(GBytes)           before = NULL;
	g_autoptr(GBytes)           real = NULL;
	g_autoptr(GError)           error = NULL;
	const guint8               *data;
	gsize                       n = 0;
	gsize                       i;
	guint                       variant;
	guint                       count = 7;

	lrg_debris_manager_add_piece (m, 30, 7.0, 1.0, "w", 4);
	lrg_debris_manager_add_piece (m, 31, 7.0, 1.0, "w", 9);
	lrg_debris_manager_add_piece (m, 32, 7.0, 1.0, "x", 4);
	lrg_debris_manager_update (m, 0.25, NULL);
	before = state_bytes (m);
	g_signal_connect (m, "piece-removed", G_CALLBACK (log_ids), log);

#define REFUSED(bytes) \
	G_STMT_START { \
		g_autoptr(GBytes) now_ = NULL; \
		g_assert_false (lrg_debris_manager_check_owner_state ((bytes), &count, &error)); \
		g_assert_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA); \
		g_clear_error (&error); \
		g_assert_cmpuint (count, ==, 0); \
		count = 7; \
		g_assert_false (lrg_debris_manager_load_owner (m, "w", (bytes), &error)); \
		g_assert_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA); \
		g_clear_error (&error); \
		now_ = state_bytes (m); \
		g_assert_true (g_bytes_equal (before, now_)); \
		g_assert_cmpstr (log->str, ==, ""); \
	} G_STMT_END

	for (variant = 0; variant < 9; variant++)
	{
		guint             ids[3] = { 2, 5, 6 };
		guint             tags[3] = { 4, 5, 6 };
		guint32           version = 2;
		guint32           next_id = 9;
		g_autoptr(GBytes) bad = NULL;

		switch (variant)
		{
		case 0: next_id = 0; break;               /* a counter starts at 1 */
		case 1: ids[0] = 0; break;                /* ids start at 1 */
		case 2: ids[2] = 9; break;                /* an id at the counter */
		case 3: ids[2] = 0xffffffffu; break;      /* ... and far past it */
		case 4: ids[1] = 2; break;                /* an id twice */
		case 5: ids[1] = 1; break;                /* descending */
		case 6: ids[1] = 7; break;                /* 2, 7, 6: descending at the end */
		case 7: tags[2] = 4; break;               /* a tag twice */
		default: version = 3; break;              /* a later version */
		}
		bad = ids_block (version, next_id, 3, ids, tags);
		REFUSED (bad);
	}
	/* a version 2 header on a version 1 body and the other way round:
	 * the length rule of each version refuses the other's size */
	{
		const guint       ids[2] = { 1, 2 };
		const guint       tags[2] = { 4, 5 };
		g_autoptr(GBytes) v2 = ids_block (2, 3, 2, ids, tags);
		g_autoptr(GBytes) v1 = to_version_1 (v2);
		g_autofree guint8 *as_v1 = g_memdup2 (g_bytes_get_data (v2, NULL), g_bytes_get_size (v2));
		g_autofree guint8 *as_v2 = g_memdup2 (g_bytes_get_data (v1, NULL), g_bytes_get_size (v1));
		g_autoptr(GByteArray) a = g_byte_array_new ();
		g_autoptr(GByteArray) b = g_byte_array_new ();
		g_autoptr(GBytes)     bad_a = NULL;
		g_autoptr(GBytes)     bad_b = NULL;

		as_v1[4] = 1;
		as_v2[4] = 2;
		g_byte_array_append (a, as_v1, (guint) g_bytes_get_size (v2) - 8);
		put_sum (a);
		g_byte_array_append (b, as_v2, (guint) g_bytes_get_size (v1) - 8);
		put_sum (b);
		bad_a = g_bytes_new (a->data, a->len);
		bad_b = g_bytes_new (b->data, b->len);
		REFUSED (bad_a);
		REFUSED (bad_b);
	}

	/* a real block: every truncation and every single flipped byte */
	{
		g_autoptr(LrgDebrisManager) src = lrg_debris_manager_new ();

		lrg_debris_manager_add_piece (src, 1, 1.0, 5.0, "w", 4);
		lrg_debris_manager_add_piece (src, 2, 2.0, 5.0, "w", 5);
		lrg_debris_manager_update (src, 0.5, NULL);
		real = lrg_debris_manager_save_owner (src, "w");
	}
	data = g_bytes_get_data (real, &n);
	g_assert_cmpuint (n, ==, 16 + 2 * 41 + 8);
	for (i = 0; i < n; i++)
	{
		g_autoptr(GBytes)  part = g_bytes_new_from_bytes (real, 0, i);
		g_autofree guint8 *copy = g_memdup2 (data, n);
		g_autoptr(GBytes)  flipped = NULL;

		REFUSED (part);
		copy[i] ^= 0x40;
		flipped = g_bytes_new (copy, n);
		REFUSED (flipped);
	}
#undef REFUSED

	/* the controls: the hand-made block without a fault loads, and so
	 * does the real one */
	{
		const guint       ids[3] = { 2, 5, 6 };
		const guint       tags[3] = { 4, 5, 6 };
		g_autoptr(GBytes) good = ids_block (2, 9, 3, ids, tags);

		g_assert_true (lrg_debris_manager_check_owner_state (good, &count, &error));
		g_assert_no_error (error);
		g_assert_cmpuint (count, ==, 3);
		g_assert_true (lrg_debris_manager_load_owner (m, "w", good, &error));
		g_assert_no_error (error);
		g_assert_cmpuint (lrg_debris_manager_find_piece (m, "w", 4), ==, 2);
		g_assert_cmpuint (lrg_debris_manager_find_piece (m, "w", 6), ==, 6);
		g_assert_true (lrg_debris_manager_load_owner (m, "w", real, &error));
		g_assert_no_error (error);
	}
	g_signal_handlers_disconnect_by_func (m, G_CALLBACK (log_ids), log);
}

/* A block in the form 0.18.0 to 0.24.0 wrote loads as it did then: a
 * piece the manager has keeps its id and body, new pieces take the
 * manager's next ids in the block's order, a dropped piece is announced
 * while it is still held, other owners and the order among owners are
 * left alone (so the two load orders give two different arrays, the
 * limit those versions had). */
static void
test_manager_version_1 (void)
{
	g_autoptr(LrgDebrisManager) sender = sender_history ();
	GBytes                     *blocks[3] = { NULL, NULL, NULL };
	GBytes                     *states[2] = { NULL, NULL };
	g_autoptr(GError)           error = NULL;
	guint                       order;
	guint                       k;

	for (k = 0; k < 3; k++)
	{
		g_autoptr(GBytes) now = lrg_debris_manager_save_owner (sender, owners[k]);
		guint             count = 0;

		blocks[k] = to_version_1 (now);
		g_assert_true (lrg_debris_manager_check_owner_state (blocks[k], &count, &error));
		g_assert_no_error (error);
		g_assert_cmpuint (g_bytes_get_size (blocks[k]), ==, 12 + 37 * (gsize) count + 8);
	}

	for (order = 0; order < 2; order++)
	{
		g_autoptr(LrgDebrisManager) receiver = lrg_debris_manager_new ();
		g_autoptr(GString)          log = g_string_new (NULL);
		g_autoptr(GArray)           ids = NULL;
		guint                       i;

		/* the receiver's own: wall tag 0 (id 1), a prop (2), wall tag 99 (3) */
		lrg_debris_manager_add_piece (receiver, 70, 9.0, 1.0, "wall", 0);
		lrg_debris_manager_add_piece (receiver, 90, 9.0, 1.0, "prop", 0);
		lrg_debris_manager_add_piece (receiver, 71, 9.0, 1.0, "wall", 99);
		g_signal_connect (receiver, "piece-removed", G_CALLBACK (log_removed), log);
		for (k = 0; k < 3; k++)
		{
			guint owner = order == 0 ? k : 2 - k;

			g_assert_true (lrg_debris_manager_load_owner (receiver, owners[owner], blocks[owner], &error));
			g_assert_no_error (error);
		}
		g_signal_handlers_disconnect_by_func (receiver, G_CALLBACK (log_removed), log);
		/* the dropped piece was still held when it was announced */
		g_assert_cmpstr (log->str, ==, "wall:99 ");

		/* wall tag 0 kept id 1 and body 70 with the sender's record; the
		 * prop is as it was */
		g_assert_cmpuint (lrg_debris_manager_find_piece (receiver, "wall", 0), ==, 1);
		g_assert_cmpuint (lrg_debris_manager_get_piece_body (receiver, 1), ==, 70);
		g_assert_cmpfloat (lrg_debris_manager_get_piece_age (receiver, 1), ==,
		                   lrg_debris_manager_get_piece_age (sender, lrg_debris_manager_find_piece (sender, "wall", 0)));
		g_assert_cmpuint (lrg_debris_manager_find_piece (receiver, "prop", 0), ==, 2);
		g_assert_cmpuint (lrg_debris_manager_get_piece_body (receiver, 2), ==, 90);
		g_assert_cmpfloat (lrg_debris_manager_get_piece_volume (receiver, 2), ==, 9.0);
		/* every other piece is new: the next local ids (4, 5, ...), owner
		 * after owner in the order the blocks were loaded, each owner's
		 * in its block's order (the sender's id order), without a body,
		 * with the sender's record */
		ids = lrg_debris_manager_get_piece_ids (receiver);
		g_assert_cmpuint (ids->len, ==, 1 + lrg_debris_manager_get_piece_count (sender));
		{
			guint       next = 4;
			guint       o;

			for (o = 0; o < 3; o++)
			{
				guint             owner = order == 0 ? o : 2 - o;
				g_autoptr(GArray) theirs = lrg_debris_manager_get_piece_ids (sender);

				for (i = 0; i < theirs->len; i++)
				{
					guint id = g_array_index (theirs, guint, i);
					guint tag = lrg_debris_manager_get_piece_tag (sender, id);
					guint here;

					if (g_strcmp0 (lrg_debris_manager_get_piece_owner (sender, id), owners[owner]) != 0)
						continue;
					here = lrg_debris_manager_find_piece (receiver, owners[owner], tag);
					if (owner == 0 && tag == 0)
					{
						g_assert_cmpuint (here, ==, 1);
						continue;
					}
					g_assert_cmpuint (here, ==, next);
					g_assert_cmpuint (lrg_debris_manager_get_piece_body (receiver, here), ==, G_MAXUINT);
					g_assert_cmpfloat (lrg_debris_manager_get_piece_age (receiver, here), ==,
					                   lrg_debris_manager_get_piece_age (sender, id));
					g_assert_cmpfloat (lrg_debris_manager_get_piece_volume (receiver, here), ==,
					                   lrg_debris_manager_get_piece_volume (sender, id));
					g_assert_cmpfloat (lrg_debris_manager_get_piece_fade (receiver, here), ==,
					                   lrg_debris_manager_get_piece_fade (sender, id));
					g_assert_cmpuint (lrg_debris_manager_is_piece_settled (receiver, here), ==,
					                  lrg_debris_manager_is_piece_settled (sender, id));
					next++;
				}
			}
			/* the counter moved by the new pieces only */
			g_assert_cmpuint (lrg_debris_manager_add_piece (receiver, 1, 1.0, 1.0, "new", 0), ==, next);
			g_assert_true (lrg_debris_manager_remove_piece (receiver, next, FALSE));
		}
		/* each owner's records are the sender's (in version 1's terms:
		 * without ids) */
		for (k = 0; k < 3; k++)
		{
			g_autoptr(GBytes) now = lrg_debris_manager_save_owner (receiver, owners[k]);
			g_autoptr(GBytes) plain = to_version_1 (now);

			g_assert_true (g_bytes_equal (blocks[k], plain));
		}
		states[order] = state_bytes (receiver);
	}
	/* version 1 has no ids: the array depends on the load order */
	g_assert_false (g_bytes_equal (states[0], states[1]));
	for (k = 0; k < 3; k++)
		g_bytes_unref (blocks[k]);
	g_bytes_unref (states[0]);
	g_bytes_unref (states[1]);
}

/* ==========================================================================
 * Two fractured meshes and late joiners
 * ========================================================================== */

#define THINGS  (2)
#ifndef SPACING
#define SPACING (3.0f)   /* metres between the two pillars */
#endif

static const gchar *const mesh_ids[THINGS] = { "west", "east" };

typedef struct
{
	LrgDynamicsWorld    *dynamics;
	LrgDestructionWorld *world;
	LrgDestructibleMesh *things[THINGS];
	GString             *removed;     /* this step's removals, "owner:tag " */
} Side;

static void
add_box (LrgDestructibleMesh    *mesh,
         LrgDestructionMaterial *material,
         gfloat                  hx,
         gfloat                  hy,
         gfloat                  hz,
         gfloat                  x,
         gfloat                  y,
         guint                   chunks,
         guint                   seed)
{
	g_autoptr(LrgFracture) fracture = lrg_fracture_new ();
	g_autoptr(GError)      error = NULL;
	const gfloat           half[3] = { hx, hy, hz };
	gfloat                 m[16];

	g_assert_true (lrg_fracture_set_box (fracture, half, &error));
	g_object_set (fracture, "pattern", LRG_FRACTURE_PATTERN_VORONOI, "chunk-count", chunks, "seed", seed,
	              "seed-mode", LRG_FRACTURE_SEED_GRID, "grid-jitter", 0.35f, NULL);
	g_assert_true (lrg_fracture_build (fracture, &error));
	g_assert_no_error (error);
	lrg_math3d_identity (m);
	m[12] = x;
	m[13] = y;
	g_assert_cmpuint (lrg_destructible_mesh_add_part (mesh, fracture, material, m, &error), !=, LRG_STRESS_SOLVER_NONE);
	g_assert_no_error (error);
}

/* side_init:
 * Two brick pillars of the same make, five metres tall, three metres
 * apart on rough ground: shot at the same height in the same tick, their
 * tops land and break up in the same step. Rubble lives @lifetime
 * seconds and fades for a quarter second; a piece asleep for 0.4 s is
 * frozen; @max_pieces is the manager's budget (0 = none). */
static void
side_init (Side    *side,
           gdouble  lifetime,
           guint    max_pieces)
{
	const gfloat up[3] = { 0.0f, 1.0f, 0.0f };
	const gfloat gravity[3] = { 0.0f, -9.81f, 0.0f };
	guint        plane = 0;
	guint        i;

	memset (side, 0, sizeof (*side));
	side->dynamics = lrg_dynamics_world_new ();
	lrg_dynamics_world_set_gravity (side->dynamics, gravity, NULL);
	g_assert_true (lrg_dynamics_world_set_material (side->dynamics, 0.0f, 0.9f, NULL));
	lrg_dynamics_world_add_plane (side->dynamics, up, 0.0f, &plane, NULL);
	side->world = lrg_destruction_world_new ();
	lrg_destruction_world_set_dynamics (side->world, side->dynamics);
	g_object_set (side->world, "contact-damage", FALSE, NULL);
	g_object_set (lrg_destruction_world_get_debris_manager (side->world), "fade-time", 0.25, "freeze-delay", 0.4,
	              "max-pieces", max_pieces, NULL);

	for (i = 0; i < THINGS; i++)
	{
		g_autoptr(LrgDestructionMaterial) brick = lrg_destruction_material_new_preset ("brick", NULL);
		g_autoptr(GError)                 error = NULL;

		g_object_set (brick, "debris-lifetime", lifetime, NULL);
		side->things[i] = lrg_destructible_mesh_new (mesh_ids[i]);
		add_box (side->things[i], brick, 0.5f, 2.5f, 0.5f, SPACING * (gfloat) i, 2.5f, 16, 41);
		g_object_set (side->things[i], "strength-scale", 0.2, NULL);
		g_assert_true (lrg_destruction_world_add (side->world, LRG_DESTRUCTIBLE (side->things[i]), &error));
		g_assert_no_error (error);
	}
	side->removed = g_string_new (NULL);
}

static void
side_watch (Side *side)
{
	g_signal_connect (lrg_destruction_world_get_debris_manager (side->world), "piece-removed",
	                  G_CALLBACK (log_removed), side->removed);
}

static void
side_clear (Side *side)
{
	guint i;

	g_signal_handlers_disconnect_by_func (lrg_destruction_world_get_debris_manager (side->world),
	                                      G_CALLBACK (log_removed), side->removed);
	g_clear_object (&side->world);
	for (i = 0; i < THINGS; i++)
		g_clear_object (&side->things[i]);
	g_clear_object (&side->dynamics);
	g_string_free (side->removed, TRUE);
}

static void
side_step (Side *side)
{
	g_string_truncate (side->removed, 0);
	lrg_dynamics_world_step (side->dynamics, 1.0f / 60.0f, NULL, NULL);
	lrg_destruction_world_step (side->world, 1.0 / 60.0);
}

/* one shot at a pillar */
typedef struct
{
	guint   step;      /* applied before this step */
	guint   thing;     /* which pillar */
	gdouble y;         /* height of the blast */
	gdouble radius;
	gdouble energy;
} Shot;

static void
side_shoot (Side       *side,
            const Shot *shot)
{
	const gdouble             p[3] = { (gdouble) SPACING * shot->thing, shot->y, 0.3 };
	g_autoptr(LrgDamageEvent) event = lrg_damage_event_new_explosion (p, shot->radius, shot->energy);
	g_autoptr(GError)         error = NULL;

	event->seed = 71 + shot->step * 2 + shot->thing;
	lrg_destruction_world_apply_damage (side->world, event, &error);
	g_assert_no_error (error);
}

/* what two sides can differ in */
enum
{
	DIFF_CHECKSUM = 1 << 0,   /* a destructible's LrgSimStateful checksum */
	DIFF_RECORDS  = 1 << 1,   /* an owner's debris records */
	DIFF_SNAPSHOT = 1 << 2,   /* a destructible's snapshot (poses, contact state, ranks) */
	DIFF_BODIES   = 1 << 3,   /* a piece's body: pose or velocity, any bit */
	DIFF_MANAGER  = 1 << 4,   /* the debris manager's LrgSimStateful state */
	DIFF_REMOVALS = 1 << 5,   /* which pieces this step removed, and in which order */
	DIFF_KINDS    = 6
};

static const gchar *const diff_names[DIFF_KINDS] = {
	"a destructible's state checksum", "an owner's debris records", "a destructible's snapshot",
	"a piece's body (pose or velocity)", "the debris manager's state", "the step's removals"
};

/* side_diff:
 * Everything compared between the server and a joiner; 0 when the joiner
 * is the server's copy. Bodies are matched by (owner, tag), so that
 * comparison does not depend on piece ids. */
static guint
side_diff (Side *server,
           Side *joiner)
{
	LrgDebrisManager  *s_debris = lrg_destruction_world_get_debris_manager (server->world);
	LrgDebrisManager  *j_debris = lrg_destruction_world_get_debris_manager (joiner->world);
	g_autoptr(GArray)  ids = lrg_debris_manager_get_piece_ids (s_debris);
	g_autoptr(GBytes)  s_manager = state_bytes (s_debris);
	g_autoptr(GBytes)  j_manager = state_bytes (j_debris);
	guint              diff = 0;
	guint              k;
	guint              i;

	for (k = 0; k < THINGS; k++)
	{
		g_autoptr(GBytes) s_records = lrg_debris_manager_save_owner (s_debris, mesh_ids[k]);
		g_autoptr(GBytes) j_records = lrg_debris_manager_save_owner (j_debris, mesh_ids[k]);
		g_autoptr(GBytes) s_snapshot = lrg_destructible_save_snapshot (LRG_DESTRUCTIBLE (server->things[k]));
		g_autoptr(GBytes) j_snapshot = lrg_destructible_save_snapshot (LRG_DESTRUCTIBLE (joiner->things[k]));

		if (lrg_sim_stateful_checksum (LRG_SIM_STATEFUL (server->things[k])) !=
		    lrg_sim_stateful_checksum (LRG_SIM_STATEFUL (joiner->things[k])))
			diff |= DIFF_CHECKSUM;
		if (!g_bytes_equal (s_records, j_records))
			diff |= DIFF_RECORDS;
		if (!g_bytes_equal (s_snapshot, j_snapshot))
			diff |= DIFF_SNAPSHOT;
	}
	if (lrg_debris_manager_get_piece_count (j_debris) != ids->len)
		diff |= DIFF_BODIES;
	for (i = 0; i < ids->len; i++)
	{
		guint        id = g_array_index (ids, guint, i);
		const gchar *owner = lrg_debris_manager_get_piece_owner (s_debris, id);
		guint        theirs = lrg_debris_manager_find_piece (j_debris, owner, lrg_debris_manager_get_piece_tag (s_debris, id));
		guint        s_body = lrg_debris_manager_get_piece_body (s_debris, id);
		guint        j_body = lrg_debris_manager_get_piece_body (j_debris, theirs);
		gfloat       s[13];
		gfloat       j[13];
		gboolean     s_ok;
		gboolean     j_ok;

		memset (s, 0, sizeof (s));
		memset (j, 0, sizeof (j));
		s_ok = lrg_dynamics_world_get_position (server->dynamics, s_body, s, NULL) &&
		       lrg_dynamics_world_get_orientation (server->dynamics, s_body, s + 3, NULL) &&
		       lrg_dynamics_world_get_linear_velocity (server->dynamics, s_body, s + 7, NULL) &&
		       lrg_dynamics_world_get_angular_velocity (server->dynamics, s_body, s + 10, NULL);
		j_ok = theirs != 0 &&
		       lrg_dynamics_world_get_position (joiner->dynamics, j_body, j, NULL) &&
		       lrg_dynamics_world_get_orientation (joiner->dynamics, j_body, j + 3, NULL) &&
		       lrg_dynamics_world_get_linear_velocity (joiner->dynamics, j_body, j + 7, NULL) &&
		       lrg_dynamics_world_get_angular_velocity (joiner->dynamics, j_body, j + 10, NULL);
		if (s_ok != j_ok || memcmp (s, j, sizeof (s)) != 0)
			diff |= DIFF_BODIES;
	}
	if (!g_bytes_equal (s_manager, j_manager))
		diff |= DIFF_MANAGER;
	if (g_strcmp0 (server->removed->str, joiner->removed->str) != 0)
		diff |= DIFF_REMOVALS;
	return diff;
}

/* id_runs:
 * How many runs of one owner the manager's id order has: 2 when the two
 * owners' pieces are grouped, more when they interleave. */
static guint
id_runs (LrgDebrisManager *debris)
{
	g_autoptr(GArray) ids = lrg_debris_manager_get_piece_ids (debris);
	guint             runs = ids->len > 0 ? 1 : 0;
	guint             i;

	for (i = 1; i < ids->len; i++)
		if (g_strcmp0 (lrg_debris_manager_get_piece_owner (debris, g_array_index (ids, guint, i)),
		               lrg_debris_manager_get_piece_owner (debris, g_array_index (ids, guint, i - 1))) != 0)
			runs++;
	return runs;
}

/* what a run of the scenario saw on the server */
typedef struct
{
	guint pieces_at_join;
	guint runs_at_join;          /* id_runs() when the joiners joined */
	guint both_steps;            /* steps after the join that removed pieces of both pillars */
	guint both_before_shot;      /* ... of those, before the last shot */
	guint removed_after_join;    /* pieces the manager removed after the join */
	guint spawned_after_both;    /* pieces made after the first such step */
	guint most_settled;          /* most pieces frozen at one time */
	guint most_manifolds_late;   /* most manifolds in a step after the last shot */
	guint pieces_at_end;
} Seen;

/* run_late_joiners:
 * The server takes the shots of @shots that come before @join_step, then
 * two joiners load the two snapshots of that tick (one west first, one
 * east first). From there every side takes the remaining shots and
 * steps, and after every step each joiner is compared with the server in
 * all of side_diff()'s kinds. Fails with the first step each kind
 * differed at; fills @seen. */
static void
run_late_joiners (const Shot *shots,
                  guint       n_shots,
                  gdouble     lifetime,
                  guint       max_pieces,
                  guint       join_step,
                  guint       last_step,
                  Seen       *seen)
{
	Side               server;
	Side               joiners[2];
	LrgDebrisManager  *debris;
	guint              first_diff[2][DIFF_KINDS];
	guint              last_shot = 0;
	guint              first_both = G_MAXUINT;
	guint              spawned_base = 0;
	guint              step;
	guint              j;
	guint              k;
	guint              n;

	memset (seen, 0, sizeof (*seen));
	side_init (&server, lifetime, max_pieces);
	side_init (&joiners[0], lifetime, max_pieces);
	side_init (&joiners[1], lifetime, max_pieces);
	side_watch (&server);
	debris = lrg_destruction_world_get_debris_manager (server.world);
	for (j = 0; j < 2; j++)
		for (k = 0; k < DIFF_KINDS; k++)
			first_diff[j][k] = G_MAXUINT;
	for (n = 0; n < n_shots; n++)
		last_shot = MAX (last_shot, shots[n].step);

	for (step = 0; step <= last_step; step++)
	{
		if (step == join_step)
		{
			/* the joiners: the two snapshots of this tick, in either order */
			GBytes *snapshots[THINGS];

			seen->pieces_at_join = lrg_debris_manager_get_piece_count (debris);
			seen->runs_at_join = id_runs (debris);
			for (k = 0; k < THINGS; k++)
				snapshots[k] = lrg_destructible_save_snapshot (LRG_DESTRUCTIBLE (server.things[k]));
			for (j = 0; j < 2; j++)
			{
				for (k = 0; k < THINGS; k++)
				{
					guint             which = j == 0 ? k : THINGS - 1 - k;
					g_autoptr(GError) error = NULL;

					g_assert_true (lrg_destructible_load_snapshot (LRG_DESTRUCTIBLE (joiners[j].things[which]),
					                                               snapshots[which], &error));
					g_assert_no_error (error);
				}
				side_watch (&joiners[j]);
			}
			for (k = 0; k < THINGS; k++)
				g_bytes_unref (snapshots[k]);
		}
		if (step >= join_step)
		{
			/* compared before the first step too: the join itself */
			for (j = 0; j < 2; j++)
			{
				guint diff = side_diff (&server, &joiners[j]);

				for (k = 0; k < DIFF_KINDS; k++)
					if ((diff & (1u << k)) != 0 && first_diff[j][k] == G_MAXUINT)
						first_diff[j][k] = step;
			}
		}
		if (step == last_step)
			break;

		/* the shots of this tick, the same on every side that exists */
		for (n = 0; n < n_shots; n++)
		{
			if (shots[n].step != step)
				continue;
			side_shoot (&server, &shots[n]);
			for (j = 0; j < 2 && step >= join_step; j++)
				side_shoot (&joiners[j], &shots[n]);
		}

		{
			guint before = lrg_debris_manager_get_piece_count (debris);
			guint removed = 0;
			const gchar *c;

			side_step (&server);
			for (j = 0; j < 2 && step >= join_step; j++)
				side_step (&joiners[j]);
			for (c = server.removed->str; *c != '\0'; c++)
				if (*c == ' ')
					removed++;
			if (step >= join_step)
			{
				seen->removed_after_join += removed;
				if (strstr (server.removed->str, "west:") != NULL && strstr (server.removed->str, "east:") != NULL)
				{
					seen->both_steps++;
					if (step < last_shot)
						seen->both_before_shot++;
					if (first_both == G_MAXUINT)
					{
						first_both = step;
						spawned_base = 0;
					}
				}
				/* pieces made this step: the count grew by more than it shrank */
				if (first_both != G_MAXUINT && step > first_both)
					spawned_base += lrg_debris_manager_get_piece_count (debris) + removed - before;
			}
		}
		if (step > last_shot)
			seen->most_manifolds_late = MAX (seen->most_manifolds_late, lrg_dynamics_world_get_manifold_count (server.dynamics));
		{
			g_autoptr(GArray) ids = lrg_debris_manager_get_piece_ids (debris);
			guint             settled = 0;
			guint             i;

			for (i = 0; i < ids->len; i++)
				if (lrg_debris_manager_is_piece_settled (debris, g_array_index (ids, guint, i)))
					settled++;
			seen->most_settled = MAX (seen->most_settled, settled);
		}
	}
	seen->spawned_after_both = spawned_base;
	seen->pieces_at_end = lrg_debris_manager_get_piece_count (debris);
	g_test_message ("at the join: %u pieces in %u owner runs; after it: %u steps removed pieces of both owners (%u before "
	                "the last shot), %u pieces removed, %u made after the first such step, most frozen at once %u, "
	                "most manifolds after the last shot %u, %u pieces at the end",
	                seen->pieces_at_join, seen->runs_at_join, seen->both_steps, seen->both_before_shot,
	                seen->removed_after_join, seen->spawned_after_both, seen->most_settled, seen->most_manifolds_late,
	                seen->pieces_at_end);

	/* every joiner was the server's copy throughout */
	{
		g_autoptr(GString) report = g_string_new (NULL);

		for (j = 0; j < 2; j++)
			for (k = 0; k < DIFF_KINDS; k++)
				if (first_diff[j][k] != G_MAXUINT)
					g_string_append_printf (report, "\n  the joiner that loaded %s first: %s differs from step %u on (%u after the join)",
					                        mesh_ids[j == 0 ? 0 : 1], diff_names[k], first_diff[j][k],
					                        first_diff[j][k] - join_step);
		if (report->len > 0)
			g_error ("late joiners parted from the server:%s", report->str);
	}

	side_clear (&joiners[1]);
	side_clear (&joiners[0]);
	side_clear (&server);
}

/* The gap this file is about: removals of two owners' pieces in one
 * step. Both tops are shot off in one tick; they land and break up in
 * the same step (west's four pieces get their ids before east's four),
 * and 1.25 s later all eight expire in one step. The joiners load at
 * step 45, rubble on the ground. Before 0.24.1 the joiner that loaded
 * east first numbered east's pieces first and removed them first: the
 * bodies left its dynamics world in another order than the server's, and
 * the bodies of the shots that follow (both feet, step 108) were ranked
 * differently. */
static void
test_mesh_same_step_expiry (void)
{
	static const Shot shots[4] = {
		{ 0, 0, 3.0, 1.0, 2.0e5 }, { 0, 1, 3.0, 1.0, 2.0e5 },
		{ 108, 0, 0.5, 1.2, 3.0e5 }, { 108, 1, 0.5, 1.2, 3.0e5 }
	};
	Seen seen;

	run_late_joiners (shots, G_N_ELEMENTS (shots), 1.0, 0, 45, 260, &seen);
	/* the scenario is the one described: rubble of both at the join, a
	 * step before the feet were shot that removed pieces of both, new
	 * pieces (bodies in contact) after it, and their removal too */
	g_assert_cmpuint (seen.pieces_at_join, >=, 6);
	g_assert_cmpuint (seen.both_before_shot, >=, 1);
	g_assert_cmpuint (seen.spawned_after_both, >=, 4);
	g_assert_cmpuint (seen.most_manifolds_late, >=, 4);
	g_assert_cmpuint (seen.both_steps, >=, 2);
	g_assert_cmpuint (seen.pieces_at_end, ==, 0);
}

#define BUDGET (9)

/* The other thing the manager does in id order: the budget. The pillars
 * are shot in turn (west's top, east's top, west's foot, east's foot),
 * the rubble lives long, and the budget is nine pieces: the manager
 * evicts its oldest ids from step 62 on. At the join (step 85) the
 * server's ids run west, east, west (one old west piece, east's first
 * rubble and its falling stub, west's second rubble), so no numbering
 * that groups the owners is the server's. Eight steps later east's stub
 * lands and breaks up: two pieces over budget, and the server evicts the
 * old west piece and east's oldest. Before 0.24.1 the joiner that loaded
 * west first evicted two west pieces, the other two east pieces: other
 * rubble on the ground than the server's from that step on. */
static void
test_mesh_budget (void)
{
	static const Shot shots[4] = {
		{ 0, 0, 3.0, 1.0, 2.0e5 }, { 12, 1, 3.0, 1.0, 2.0e5 },
		{ 50, 0, 0.5, 1.2, 3.0e5 }, { 62, 1, 0.5, 1.2, 3.0e5 }
	};
	Seen seen;

	run_late_joiners (shots, G_N_ELEMENTS (shots), 30.0, BUDGET, 85, 240, &seen);
	g_assert_cmpuint (seen.pieces_at_join, ==, BUDGET);
	g_assert_cmpuint (seen.runs_at_join, >=, 3);
	/* after the join: evictions only (nothing expires in 30 s), and a
	 * step that evicted pieces of both owners */
	g_assert_cmpuint (seen.removed_after_join, >=, 2);
	g_assert_cmpuint (seen.both_steps, >=, 1);
	g_assert_cmpuint (seen.pieces_at_end, ==, BUDGET);
}

/* with_version_1_records:
 * A mesh snapshot as 0.18.1 to 0.24.0 wrote it: the same container
 * (magic "LRMS", version, state block, records block, the rest, the
 * checksum) with the records block in version 1 form. */
static GBytes *
with_version_1_records (GBytes *snapshot)
{
	GByteArray        *out = g_byte_array_new ();
	gsize              n = 0;
	const guint8      *d = g_bytes_get_data (snapshot, &n);
	guint32            state_len = get_u32 (d + 8);
	gsize              records_at = 12 + (gsize) state_len;
	guint32            records_len = get_u32 (d + records_at);
	g_autoptr(GBytes)  records = g_bytes_new (d + records_at + 4, records_len);
	g_autoptr(GBytes)  plain = to_version_1 (records);
	gsize              rest_at = records_at + 4 + records_len;

	g_assert_cmpuint (get_u32 (d), ==, 0x534d524cu);
	g_byte_array_append (out, d, (guint) records_at);
	put_u32 (out, (guint32) g_bytes_get_size (plain));
	g_byte_array_append (out, g_bytes_get_data (plain, NULL), (guint) g_bytes_get_size (plain));
	g_byte_array_append (out, d + rest_at, (guint) (n - 8 - rest_at));
	put_sum (out);
	return g_byte_array_free_to_bytes (out);
}

/* A snapshot with version 1 records (what a 0.24.0 server sends) still
 * loads, and the joiner holds the server's pieces as it did then: the
 * same state and records (ids aside, which version 1 does not carry),
 * the same bodies to the bit, and it follows the server while no step
 * removes pieces of both owners. */
static void
test_mesh_version_1_records (void)
{
	static const Shot  shots[2] = { { 0, 0, 3.0, 1.0, 2.0e5 }, { 0, 1, 3.0, 1.0, 2.0e5 } };
	Side               server;
	Side               joiner;
	LrgDebrisManager  *s_debris;
	LrgDebrisManager  *j_debris;
	guint              step;
	guint              k;

	side_init (&server, 8.0, 0);
	side_init (&joiner, 8.0, 0);
	s_debris = lrg_destruction_world_get_debris_manager (server.world);
	j_debris = lrg_destruction_world_get_debris_manager (joiner.world);
	side_shoot (&server, &shots[0]);
	side_shoot (&server, &shots[1]);
	for (step = 0; step < 45; step++)
		side_step (&server);
	g_assert_cmpuint (lrg_debris_manager_get_piece_count (s_debris), >=, 6);

	for (k = 0; k < THINGS; k++)
	{
		g_autoptr(GBytes) now = lrg_destructible_save_snapshot (LRG_DESTRUCTIBLE (server.things[k]));
		g_autoptr(GBytes) old = with_version_1_records (now);
		g_autoptr(GError) error = NULL;

		g_assert_cmpuint (g_bytes_get_size (old), <, g_bytes_get_size (now));
		g_assert_true (lrg_destructible_load_snapshot (LRG_DESTRUCTIBLE (joiner.things[k]), old, &error));
		g_assert_no_error (error);
	}
	for (step = 0; step < 90; step++)
	{
		guint diff = side_diff (&server, &joiner);

		/* ids are local, as they were: the manager's own state and the
		 * records and snapshots that now carry ids may differ; nothing
		 * else does */
		g_assert_cmpuint (diff & (guint) ~(DIFF_MANAGER | DIFF_RECORDS | DIFF_SNAPSHOT), ==, 0);
		for (k = 0; k < THINGS; k++)
		{
			g_autoptr(GBytes) s_now = lrg_debris_manager_save_owner (s_debris, mesh_ids[k]);
			g_autoptr(GBytes) j_now = lrg_debris_manager_save_owner (j_debris, mesh_ids[k]);
			g_autoptr(GBytes) s_plain = to_version_1 (s_now);
			g_autoptr(GBytes) j_plain = to_version_1 (j_now);

			g_assert_true (g_bytes_equal (s_plain, j_plain));
		}
		side_step (&server);
		side_step (&joiner);
	}
	g_assert_cmpuint (lrg_debris_manager_get_piece_count (j_debris), ==, lrg_debris_manager_get_piece_count (s_debris));

	side_clear (&joiner);
	side_clear (&server);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);

	g_test_add_func ("/debris-order/manager/any-order", test_manager_any_order);
	g_test_add_func ("/debris-order/manager/removal-order", test_manager_removal_order);
	g_test_add_func ("/debris-order/manager/displaced", test_manager_displaced);
	g_test_add_func ("/debris-order/manager/hostile", test_manager_hostile);
	g_test_add_func ("/debris-order/manager/version-1", test_manager_version_1);
	g_test_add_func ("/debris-order/mesh/same-step-expiry", test_mesh_same_step_expiry);
	g_test_add_func ("/debris-order/mesh/budget", test_mesh_budget);
	g_test_add_func ("/debris-order/mesh/version-1-records", test_mesh_version_1_records);

	return g_test_run ();
}
