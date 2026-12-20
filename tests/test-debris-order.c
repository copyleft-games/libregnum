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
 *
 * 0.25.1: snapshots of DIFFERENT ticks. A joiner that loads owner A's
 * snapshot, steps, and loads owner B's of a later tick was not the
 * server's copy afterwards. With LrgDebrisManager:cross-owner-order set
 * on the sending side an owner block (version 3) also says where every
 * other owner's pieces stand.
 *
 * - /debris-order/order-block/...: the version 3 block: its bytes (and
 *   the version 2 bytes written by default), what a load does to other
 *   owners' pieces, hostile blocks.
 * - /debris-order/staggered/manager: the manager alone, three owners
 *   loaded at three ticks under a budget.
 * - /debris-order/staggered/{ids,three-owners,budget,
 *   budget-between-joins,touching,one-tick}: fractured pillars, each
 *   loaded at its own tick while the joiner steps; what is the server's
 *   from the last join on, and the two things that are not.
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

/* ==========================================================================
 * Snapshots of different ticks (0.25.1)
 *
 * What the tests above do not do: the joiner loads every owner's snapshot
 * of ONE tick. A replica gets its snapshots over several pages, so it
 * loads owner A's of tick T1, steps, and loads owner B's of a later tick
 * T2. Between the two the joiner's manager numbers the pieces A makes
 * from its own counter (the server's counter of T1, while the server's
 * moved on with B's pieces), keeps pieces the server's budget evicted
 * because of pieces the joiner does not hold yet, and its dynamics world
 * ranks A's new bodies from its own allocator.
 * ========================================================================== */

#define YARD_MAX (3)

static const gchar *const yard_ids[YARD_MAX] = { "west", "mid", "east" };

typedef struct
{
	guint                n;
	gfloat               spacing;
	LrgDynamicsWorld    *dynamics;
	LrgDestructionWorld *world;
	LrgDestructibleMesh *things[YARD_MAX];
	GString             *removed;     /* this step's removals, "owner:tag " */
	GString             *settled;     /* this step's freezes, "owner:tag " */
} Yard;

/* log_settled:
 * piece-settled handler: appends "owner:tag " to a GString. */
static void
log_settled (LrgDebrisManager *manager,
             guint             piece,
             guint             body,
             gpointer          user_data)
{
	g_string_append_printf ((GString *) user_data, "%s:%u ", lrg_debris_manager_get_piece_owner (manager, piece),
	                        lrg_debris_manager_get_piece_tag (manager, piece));
}

/* yard_init:
 * @n brick pillars like side_init()'s, @spacing metres apart. With
 * @share the manager writes the cross-owner order into its owner blocks
 * (what a server sets). */
static void
yard_init (Yard     *yard,
           guint     n,
           gfloat    spacing,
           gdouble   lifetime,
           guint     max_pieces,
           gboolean  share)
{
	const gfloat      up[3] = { 0.0f, 1.0f, 0.0f };
	const gfloat      gravity[3] = { 0.0f, -9.81f, 0.0f };
	LrgDebrisManager *debris;
	guint             plane = 0;
	guint             i;

	memset (yard, 0, sizeof (*yard));
	yard->n = n;
	yard->spacing = spacing;
	yard->dynamics = lrg_dynamics_world_new ();
	lrg_dynamics_world_set_gravity (yard->dynamics, gravity, NULL);
	g_assert_true (lrg_dynamics_world_set_material (yard->dynamics, 0.0f, 0.9f, NULL));
	lrg_dynamics_world_add_plane (yard->dynamics, up, 0.0f, &plane, NULL);
	yard->world = lrg_destruction_world_new ();
	lrg_destruction_world_set_dynamics (yard->world, yard->dynamics);
	g_object_set (yard->world, "contact-damage", FALSE, NULL);
	debris = lrg_destruction_world_get_debris_manager (yard->world);
	g_object_set (debris, "fade-time", 0.25, "freeze-delay", 0.4, "max-pieces", max_pieces, NULL);
	if (share)
		g_object_set (debris, "cross-owner-order", TRUE, NULL);

	for (i = 0; i < n; i++)
	{
		g_autoptr(LrgDestructionMaterial) brick = lrg_destruction_material_new_preset ("brick", NULL);
		g_autoptr(GError)                 error = NULL;

		g_object_set (brick, "debris-lifetime", lifetime, NULL);
		yard->things[i] = lrg_destructible_mesh_new (yard_ids[i]);
		add_box (yard->things[i], brick, 0.5f, 2.5f, 0.5f, spacing * (gfloat) i, 2.5f, 16, 41);
		g_object_set (yard->things[i], "strength-scale", 0.2, NULL);
		g_assert_true (lrg_destruction_world_add (yard->world, LRG_DESTRUCTIBLE (yard->things[i]), &error));
		g_assert_no_error (error);
	}
	yard->removed = g_string_new (NULL);
	yard->settled = g_string_new (NULL);
	g_signal_connect (debris, "piece-removed", G_CALLBACK (log_removed), yard->removed);
	g_signal_connect (debris, "piece-settled", G_CALLBACK (log_settled), yard->settled);
}

static void
yard_clear (Yard *yard)
{
	LrgDebrisManager *debris = lrg_destruction_world_get_debris_manager (yard->world);
	guint             i;

	g_signal_handlers_disconnect_by_func (debris, G_CALLBACK (log_removed), yard->removed);
	g_signal_handlers_disconnect_by_func (debris, G_CALLBACK (log_settled), yard->settled);
	g_clear_object (&yard->world);
	for (i = 0; i < yard->n; i++)
		g_clear_object (&yard->things[i]);
	g_clear_object (&yard->dynamics);
	g_string_free (yard->removed, TRUE);
	g_string_free (yard->settled, TRUE);
}

static void
yard_step (Yard *yard)
{
	g_string_truncate (yard->removed, 0);
	g_string_truncate (yard->settled, 0);
	lrg_dynamics_world_step (yard->dynamics, 1.0f / 60.0f, NULL, NULL);
	lrg_destruction_world_step (yard->world, 1.0 / 60.0);
}

static void
yard_shoot (Yard       *yard,
            const Shot *shot)
{
	const gdouble             p[3] = { (gdouble) yard->spacing * shot->thing, shot->y, 0.3 };
	g_autoptr(LrgDamageEvent) event = lrg_damage_event_new_explosion (p, shot->radius, shot->energy);
	g_autoptr(GError)         error = NULL;

	event->seed = 71 + shot->step * 2 + shot->thing;
	lrg_destruction_world_apply_damage (yard->world, event, &error);
	g_assert_no_error (error);
}

/* what two yards can differ in, beyond side_diff()'s kinds */
enum
{
	YDIFF_FREEZES = 1 << 6,   /* which pieces this step froze, and in which order */
	YDIFF_IDS     = 1 << 7,   /* a piece's id (pieces matched by owner and tag) */
	YDIFF_KINDS   = 8
};

static const gchar *const ydiff_names[YDIFF_KINDS] = {
	"a destructible's state checksum", "an owner's debris records", "a destructible's snapshot",
	"a piece's body (pose or velocity)", "the debris manager's state", "the step's removals",
	"the step's freezes", "a piece's id"
};

/* yard_diff:
 * Everything compared between the server and a joiner for the things of
 * @mask (bit k: thing k); the manager's state and the step's logs are
 * compared only when @mask names every thing. 0 when the joiner is the
 * server's copy in those. */
static guint
yard_diff (Yard  *server,
           Yard  *joiner,
           guint  mask)
{
	LrgDebrisManager  *s_debris = lrg_destruction_world_get_debris_manager (server->world);
	LrgDebrisManager  *j_debris = lrg_destruction_world_get_debris_manager (joiner->world);
	g_autoptr(GArray)  ids = lrg_debris_manager_get_piece_ids (s_debris);
	g_autoptr(GArray)  j_ids = lrg_debris_manager_get_piece_ids (j_debris);
	gboolean           all = mask == (1u << server->n) - 1u;
	guint              diff = 0;
	guint              count = 0;
	guint              k;
	guint              i;

	for (k = 0; k < server->n; k++)
	{
		g_autoptr(GBytes) s_records = NULL;
		g_autoptr(GBytes) j_records = NULL;
		g_autoptr(GBytes) s_snapshot = NULL;
		g_autoptr(GBytes) j_snapshot = NULL;

		if ((mask & (1u << k)) == 0)
			continue;
		if (lrg_sim_stateful_checksum (LRG_SIM_STATEFUL (server->things[k])) !=
		    lrg_sim_stateful_checksum (LRG_SIM_STATEFUL (joiner->things[k])))
			diff |= DIFF_CHECKSUM;
		/* records and snapshots name the pieces of every owner once the
		 * order is shared: comparable only when every owner is loaded */
		if (!all)
			continue;
		s_records = lrg_debris_manager_save_owner (s_debris, yard_ids[k]);
		j_records = lrg_debris_manager_save_owner (j_debris, yard_ids[k]);
		s_snapshot = lrg_destructible_save_snapshot (LRG_DESTRUCTIBLE (server->things[k]));
		j_snapshot = lrg_destructible_save_snapshot (LRG_DESTRUCTIBLE (joiner->things[k]));
		if (!g_bytes_equal (s_records, j_records))
			diff |= DIFF_RECORDS;
		if (!g_bytes_equal (s_snapshot, j_snapshot))
			diff |= DIFF_SNAPSHOT;
	}
	for (i = 0; i < ids->len; i++)
	{
		guint        id = g_array_index (ids, guint, i);
		const gchar *owner = lrg_debris_manager_get_piece_owner (s_debris, id);
		guint        theirs;
		guint        s_body;
		guint        j_body;
		gfloat       s[13];
		gfloat       j[13];
		gboolean     s_ok;
		gboolean     j_ok;

		for (k = 0; k < server->n; k++)
			if (g_strcmp0 (owner, yard_ids[k]) == 0)
				break;
		if (k == server->n || (mask & (1u << k)) == 0)
			continue;
		count++;
		theirs = lrg_debris_manager_find_piece (j_debris, owner, lrg_debris_manager_get_piece_tag (s_debris, id));
		if (theirs != id)
			diff |= YDIFF_IDS;
		s_body = lrg_debris_manager_get_piece_body (s_debris, id);
		j_body = lrg_debris_manager_get_piece_body (j_debris, theirs);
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
	/* the joiner holds no piece of these owners that the server lacks */
	for (i = 0; i < j_ids->len; i++)
	{
		const gchar *owner = lrg_debris_manager_get_piece_owner (j_debris, g_array_index (j_ids, guint, i));

		for (k = 0; k < server->n; k++)
			if (g_strcmp0 (owner, yard_ids[k]) == 0 && (mask & (1u << k)) != 0)
				count--;
	}
	if (count != 0)
		diff |= DIFF_BODIES;
	if (all)
	{
		g_autoptr(GBytes) s_manager = state_bytes (s_debris);
		g_autoptr(GBytes) j_manager = state_bytes (j_debris);

		if (!g_bytes_equal (s_manager, j_manager))
			diff |= DIFF_MANAGER;
		if (g_strcmp0 (server->removed->str, joiner->removed->str) != 0)
			diff |= DIFF_REMOVALS;
		if (g_strcmp0 (server->settled->str, joiner->settled->str) != 0)
			diff |= YDIFF_FREEZES;
	}
	return diff;
}

/* a snapshot the joiner loads: thing @thing's, taken and loaded before
 * step @step */
typedef struct
{
	guint step;
	guint thing;
} Join;

/* what a staggered run saw */
typedef struct
{
	guint window_spawned[YARD_MAX];   /* server pieces of each owner made between the first and the last join */
	guint window_removed;             /* server pieces removed between the first and the last join */
	guint window_diff;                /* yard_diff() kinds the loaded owners differed in before the last join */
	guint pieces_at_last_join;
	guint runs_at_last_join;
	gsize snapshot_bytes;             /* the last snapshot loaded */
	gsize records_bytes;              /* ... and the owner block in it */
	guint removed_after;              /* server pieces removed after the last join */
	guint frozen_after;               /* server pieces frozen after the last join */
	guint both_steps_after;           /* steps after the last join that removed pieces of two owners */
	guint spawned_after;              /* server pieces made after the last join */
	guint pieces_at_end;
	guint first_diff[YDIFF_KINDS];    /* first step each kind differed at after the last join, or G_MAXUINT */
	guint last_diff[YDIFF_KINDS];     /* ... and the last one */
	guint last_join;                  /* the step of the last join */
} Staggered;

static guint
count_words (const gchar *s)
{
	guint n = 0;

	for (; *s != '\0'; s++)
		if (*s == ' ')
			n++;
	return n;
}

static guint
count_owner_pieces (LrgDebrisManager *debris,
                    const gchar      *owner)
{
	g_autoptr(GArray) ids = lrg_debris_manager_get_piece_ids (debris);
	guint             n = 0;
	guint             i;

	for (i = 0; i < ids->len; i++)
		if (g_strcmp0 (lrg_debris_manager_get_piece_owner (debris, g_array_index (ids, guint, i)), owner) == 0)
			n++;
	return n;
}

/* yard_runs:
 * id_runs() for a yard: how many runs of one owner the id order has. */
static guint
yard_runs (LrgDebrisManager *debris)
{
	return id_runs (debris);
}

/* run_staggered:
 * The server takes every shot (all before the first join: it originates
 * nothing afterwards). The joiner loads thing joins[0].thing's snapshot
 * of tick joins[0].step and steps with the server from there; at each
 * later join it loads that thing's snapshot of that tick. From the last
 * join on the joiner is compared with the server after every step in all
 * of yard_diff()'s kinds; the first and the last step each kind differed
 * at go to @seen, which the caller asserts on. The joins are in step
 * order (several may share a step). */
static void
run_staggered (const Shot *shots,
               guint       n_shots,
               guint       n,
               gfloat      spacing,
               gdouble     lifetime,
               guint       max_pieces,
               gboolean    share,
               const Join *joins,
               guint       n_joins,
               guint       last_step,
               Staggered  *seen)
{
	Yard              server;
	Yard              joiner;
	LrgDebrisManager *debris;
	guint             loaded = 0;
	guint             done = 0;
	guint             before[YARD_MAX];
	guint             step;
	guint             k;
	guint             i;

	memset (seen, 0, sizeof (*seen));
	for (k = 0; k < YDIFF_KINDS; k++)
		seen->first_diff[k] = G_MAXUINT;
	yard_init (&server, n, spacing, lifetime, max_pieces, share);
	yard_init (&joiner, n, spacing, lifetime, max_pieces, share);
	debris = lrg_destruction_world_get_debris_manager (server.world);
	/* a shot comes before the first join (the joiner gets its effects
	 * with the snapshots) or once every owner is loaded (the joiner
	 * takes it too); between the joins the server originates nothing */
	for (i = 0; i < n_shots; i++)
		g_assert_true (shots[i].step < joins[0].step || shots[i].step >= joins[n_joins - 1].step);

	for (step = 0; step <= last_step; step++)
	{
		for (i = 0; i < n_joins; i++)
		{
			g_autoptr(GBytes) snapshot = NULL;
			g_autoptr(GError) error = NULL;

			if (joins[i].step != step)
				continue;
			snapshot = lrg_destructible_save_snapshot (LRG_DESTRUCTIBLE (server.things[joins[i].thing]));
			seen->snapshot_bytes = g_bytes_get_size (snapshot);
			{
				g_autoptr(GBytes) records = lrg_debris_manager_save_owner (debris, yard_ids[joins[i].thing]);

				seen->records_bytes = g_bytes_get_size (records);
			}
			g_assert_true (lrg_destructible_load_snapshot (LRG_DESTRUCTIBLE (joiner.things[joins[i].thing]), snapshot, &error));
			g_assert_no_error (error);
			loaded |= 1u << joins[i].thing;
			done++;
			/* what the load announced is not a step's removal */
			g_string_truncate (joiner.removed, 0);
			g_string_truncate (server.removed, 0);
			g_string_truncate (joiner.settled, 0);
			g_string_truncate (server.settled, 0);
			if (done == n_joins)
			{
				seen->last_join = step;
				seen->pieces_at_last_join = lrg_debris_manager_get_piece_count (debris);
				seen->runs_at_last_join = yard_runs (debris);
			}
		}
		if (done == n_joins)
		{
			guint diff = yard_diff (&server, &joiner, loaded);

			for (k = 0; k < YDIFF_KINDS; k++)
			{
				if ((diff & (1u << k)) == 0)
					continue;
				if (seen->first_diff[k] == G_MAXUINT)
					seen->first_diff[k] = step;
				seen->last_diff[k] = step;
			}
		}
		else if (done > 0)
			seen->window_diff |= yard_diff (&server, &joiner, loaded);
		if (step == last_step)
			break;

		for (i = 0; i < n_shots; i++)
		{
			if (shots[i].step != step)
				continue;
			yard_shoot (&server, &shots[i]);
			if (done == n_joins)
				yard_shoot (&joiner, &shots[i]);
		}

		for (k = 0; k < n; k++)
			before[k] = count_owner_pieces (debris, yard_ids[k]);
		yard_step (&server);
		if (done > 0)
			yard_step (&joiner);
		if (done > 0)
		{
			guint removed = count_words (server.removed->str);
			guint owners_hit = 0;

			for (k = 0; k < n; k++)
			{
				g_autofree gchar *prefix = g_strdup_printf ("%s:", yard_ids[k]);
				guint             gone = 0;
				guint             now = count_owner_pieces (debris, yard_ids[k]);
				const gchar      *c = server.removed->str;

				while ((c = strstr (c, prefix)) != NULL)
				{
					gone++;
					c++;
				}
				if (gone > 0)
					owners_hit++;
				if (done < n_joins)
					seen->window_spawned[k] += now + gone - before[k];
				else
					seen->spawned_after += now + gone - before[k];
			}
			if (done < n_joins)
				seen->window_removed += removed;
			else
			{
				seen->removed_after += removed;
				seen->frozen_after += count_words (server.settled->str);
				if (owners_hit >= 2)
					seen->both_steps_after++;
			}
		}
	}
	seen->pieces_at_end = lrg_debris_manager_get_piece_count (debris);
	{
		g_autoptr(GString) report = g_string_new (NULL);

		for (k = 0; k < YDIFF_KINDS; k++)
			if (seen->first_diff[k] != G_MAXUINT)
				g_string_append_printf (report, "; %s at steps %u to %u", ydiff_names[k], seen->first_diff[k],
				                        seen->last_diff[k]);
		g_test_message ("between the joins the server made %u/%u/%u pieces and removed %u (loaded owners differed in kinds "
		                "0x%x); at the last join %u pieces in %u owner runs, a snapshot of %" G_GSIZE_FORMAT " bytes with %"
		                G_GSIZE_FORMAT " of records; after it %u removed (%u steps hit two owners), "
		                "%u frozen, %u made, %u left; differences%s",
		                seen->window_spawned[0], seen->window_spawned[1], seen->window_spawned[2], seen->window_removed,
		                seen->window_diff, seen->pieces_at_last_join, seen->runs_at_last_join, seen->snapshot_bytes,
		                seen->records_bytes, seen->removed_after,
		                seen->both_steps_after, seen->frozen_after, seen->spawned_after, seen->pieces_at_end,
		                report->len > 0 ? report->str : ": none");
	}
	yard_clear (&joiner);
	yard_clear (&server);
}

static guint
staggered_diffs (const Staggered *seen)
{
	guint mask = 0;
	guint k;

	for (k = 0; k < YDIFF_KINDS; k++)
		if (seen->first_diff[k] != G_MAXUINT)
			mask |= 1u << k;
	return mask;
}

/* staggered_later:
 * The kinds that still differed on a step after the one of the last join. */
static guint
staggered_later (const Staggered *seen)
{
	guint mask = 0;
	guint k;

	for (k = 0; k < YDIFF_KINDS; k++)
		if (seen->first_diff[k] != G_MAXUINT && seen->last_diff[k] > seen->last_join)
			mask |= 1u << k;
	return mask;
}

/* The shots of the staggered scenarios: every pillar loses its top and
 * later its foot, each at its own tick; the stubs land and break up some
 * twenty steps after the foot shot, without any new damage. */
#define TOP(step, thing)  { (step), (thing), 3.0, 1.0, 2.0e5 }
#define FOOT(step, thing) { (step), (thing), 0.5, 1.2, 3.0e5 }

/* The gap itself. West is loaded at step 70, mid at step 100. Between
 * the two, on the server, mid's stub breaks up before west's does: the
 * server's manager numbers mid's new pieces, then west's. The joiner
 * holds only west then and numbers west's pieces from the counter of
 * step 70. Without the cross-owner order (0.24.1) mid's block finds its
 * ids taken by west's pieces, which are renumbered above everything: the
 * joiner's manager is not the server's from the last join on. With it,
 * it is, on every step, in every kind compared. */
static void
test_staggered_ids (void)
{
	static const Shot shots[4] = { TOP (12, 0), TOP (0, 1), FOOT (62, 0), FOOT (50, 1) };
	static const Join joins[2] = { { 70, 0 }, { 100, 1 } };
	Staggered         seen;

	run_staggered (shots, 4, 2, 8.0f, 2.0, 0, FALSE, joins, 2, 320, &seen);
	g_assert_cmpuint (seen.window_spawned[0], >=, 1);
	g_assert_cmpuint (seen.window_spawned[1], >=, 1);
	g_assert_cmpuint (staggered_diffs (&seen) & (YDIFF_IDS | DIFF_MANAGER), ==, YDIFF_IDS | DIFF_MANAGER);

	run_staggered (shots, 4, 2, 8.0f, 2.0, 0, TRUE, joins, 2, 320, &seen);
	g_assert_cmpuint (seen.window_spawned[0], >=, 1);
	g_assert_cmpuint (seen.window_spawned[1], >=, 1);
	g_assert_cmpuint (seen.runs_at_last_join, >=, 3);
	g_assert_cmpuint (seen.removed_after, >=, 8);
	g_assert_cmpuint (seen.pieces_at_end, ==, 0);
	g_assert_cmpuint (staggered_diffs (&seen), ==, 0);
}

/* Three owners, three ticks, the middle pillar first. Here the joiner is
 * off in more than ids between the joins: east's stub breaks up on the
 * server one step after mid was loaded, so when mid's own stub breaks up
 * ten steps later the server's dynamics world ranks mid's new bodies
 * after east's, the joiner's (which holds no east rubble) does not, and
 * mid's pile is solved in another order: the joiner's bodies of mid part
 * from the server's in the low bits before the second join. The blocks
 * of the later joins put them back (pose, velocities, rest, rank,
 * manifolds): from the last join on the joiner is the server's copy. */
static void
test_staggered_three (void)
{
	static const Shot shots[6] = { TOP (12, 0), TOP (0, 1), FOOT (62, 0), FOOT (50, 1), TOP (5, 2), FOOT (40, 2) };
	static const Join joins[3] = { { 70, 1 }, { 100, 0 }, { 130, 2 } };
	static const Join other[3] = { { 70, 2 }, { 100, 0 }, { 130, 1 } };
	Staggered         seen;

	run_staggered (shots, 6, 3, 8.0f, 1.0, 0, FALSE, joins, 3, 260, &seen);
	g_assert_cmpuint (staggered_diffs (&seen) & (YDIFF_IDS | DIFF_MANAGER), ==, YDIFF_IDS | DIFF_MANAGER);

	run_staggered (shots, 6, 3, 8.0f, 1.0, 0, TRUE, joins, 3, 260, &seen);
	g_assert_cmpuint (seen.window_spawned[0], >=, 1);
	g_assert_cmpuint (seen.window_spawned[1], >=, 1);
	g_assert_cmpuint (seen.window_spawned[2], >=, 1);
	g_assert_cmpuint (seen.window_removed, >=, 1);
	/* the joiner's loaded owners were not the server's between the joins:
	 * bodies off, ids off */
	g_assert_cmpuint (seen.window_diff & (DIFF_BODIES | YDIFF_IDS), ==, DIFF_BODIES | YDIFF_IDS);
	g_assert_cmpuint (seen.pieces_at_last_join, >=, 6);
	g_assert_cmpuint (seen.removed_after, >=, 6);
	g_assert_cmpuint (seen.pieces_at_end, ==, 0);
	g_assert_cmpuint (staggered_diffs (&seen), ==, 0);

	/* another order, rubble that lives long and a budget it reaches only
	 * at the last join: the pile freezes piece by piece, in the server's
	 * order */
	run_staggered (shots, 6, 3, 8.0f, 30.0, 18, TRUE, other, 3, 420, &seen);
	g_assert_cmpuint (seen.pieces_at_last_join, ==, 18);
	g_assert_cmpuint (seen.runs_at_last_join, >=, 4);
	g_assert_cmpuint (seen.frozen_after, >=, 12);
	g_assert_cmpuint (seen.pieces_at_end, ==, 18);
	g_assert_cmpuint (staggered_diffs (&seen), ==, 0);
}

/* The budget after the last join. Twelve pieces are allowed; mid's stub
 * breaks up after the last join and the manager evicts its oldest ids,
 * pieces of both owners in one step. The joiner evicts the same pieces
 * in the same order and stays the server's copy. */
static void
test_staggered_budget (void)
{
	static const Shot shots[4] = { TOP (12, 0), TOP (0, 1), FOOT (62, 0), FOOT (50, 1) };
	static const Join joins[2] = { { 70, 0 }, { 90, 1 } };
	Staggered         seen;

	run_staggered (shots, 4, 2, 8.0f, 30.0, 12, TRUE, joins, 2, 420, &seen);
	g_assert_cmpuint (seen.pieces_at_last_join, ==, 12);
	g_assert_cmpuint (seen.spawned_after, >=, 2);
	g_assert_cmpuint (seen.removed_after, >=, 2);
	g_assert_cmpuint (seen.both_steps_after, >=, 1);
	g_assert_cmpuint (seen.frozen_after, >=, 8);
	g_assert_cmpuint (seen.pieces_at_end, ==, 12);
	g_assert_cmpuint (staggered_diffs (&seen), ==, 0);
}

/* The budget between the joins: the limit that is left. Nine pieces are
 * allowed and the server's manager evicts west's old rubble for mid's
 * new pieces while the joiner holds no piece of mid: the joiner keeps
 * west's pieces longer than the server did, and they lie in the way of
 * west's other rubble there. Mid's block removes them (the server's
 * manager no longer names them) and puts west's bodies where the
 * server's are: pieces, ids, records, bodies, the manager's state and
 * every later removal and freeze are the server's from the last join on.
 * What is not: west's own state. Its mesh noted the bodies gone at
 * another step than the server's and keeps the dead records until it
 * compacts them, so its checksum (and the snapshot that holds the
 * state) differ while everything the records describe is the same. */
static void
test_staggered_budget_between (void)
{
	static const Shot shots[4] = { TOP (0, 0), TOP (12, 1), FOOT (50, 0), FOOT (62, 1) };
	static const Join joins[2] = { { 70, 0 }, { 100, 1 } };
	Staggered         seen;

	run_staggered (shots, 4, 2, 8.0f, 30.0, 9, FALSE, joins, 2, 420, &seen);
	g_assert_cmpuint (staggered_diffs (&seen) & (DIFF_BODIES | DIFF_MANAGER | DIFF_REMOVALS), ==,
	                  DIFF_BODIES | DIFF_MANAGER | DIFF_REMOVALS);

	run_staggered (shots, 4, 2, 8.0f, 30.0, 9, TRUE, joins, 2, 420, &seen);
	g_assert_cmpuint (seen.window_removed, >=, 4);
	g_assert_cmpuint (seen.window_diff & DIFF_BODIES, ==, DIFF_BODIES);
	g_assert_cmpuint (seen.pieces_at_last_join, ==, 9);
	g_assert_cmpuint (seen.frozen_after, >=, 6);
	g_assert_cmpuint (staggered_diffs (&seen) & (guint) ~(DIFF_CHECKSUM | DIFF_SNAPSHOT), ==, 0);
}

/* Rubble the joiner did not have. The pillars stand three metres apart
 * and mid, shot on the server, is a whole pillar on the joiner while
 * only west is loaded: west's rubble meets other things there than on
 * the server and lies elsewhere at the second join. Mid's block puts
 * west's bodies where the server's are. On the step of the join west's
 * own state still holds each body's velocity of the step before (the
 * joiner's); from the next step on every kind compared is the server's. */
static void
test_staggered_touching (void)
{
	static const Shot shots[4] = { TOP (0, 0), TOP (12, 1), FOOT (50, 0), FOOT (62, 1) };
	static const Join joins[2] = { { 70, 0 }, { 100, 1 } };
	Staggered         seen;

	run_staggered (shots, 4, 2, 3.0f, 2.0, 0, TRUE, joins, 2, 320, &seen);
	g_assert_cmpuint (seen.window_diff & DIFF_BODIES, ==, DIFF_BODIES);
	g_assert_cmpuint (seen.pieces_at_last_join, >=, 8);
	g_assert_cmpuint (seen.removed_after, >=, 8);
	g_assert_cmpuint (seen.pieces_at_end, ==, 0);
	g_assert_cmpuint (staggered_diffs (&seen) & (guint) ~(DIFF_CHECKSUM | DIFF_SNAPSHOT), ==, 0);
	g_assert_cmpuint (staggered_later (&seen), ==, 0);
}

/* With the cross-owner order written, snapshots of ONE tick still give
 * the server's copy, in either load order: the scenarios of
 * /debris-order/mesh/same-step-expiry (new damage after the join
 * included) and /debris-order/mesh/budget. A joiner in step is told
 * nothing it does not hold already. */
static void
test_staggered_one_tick (void)
{
	static const Shot expiry[4] = { TOP (0, 0), TOP (0, 1), FOOT (108, 0), FOOT (108, 1) };
	static const Shot budget[4] = { TOP (0, 0), TOP (12, 1), FOOT (50, 0), FOOT (62, 1) };
	guint             order;

	for (order = 0; order < 2; order++)
	{
		Join      joins[2];
		Staggered seen;

		joins[0].step = joins[1].step = 45;
		joins[0].thing = order;
		joins[1].thing = 1 - order;
		run_staggered (expiry, 4, 2, 3.0f, 1.0, 0, TRUE, joins, 2, 260, &seen);
		g_assert_cmpuint (seen.pieces_at_last_join, >=, 6);
		g_assert_cmpuint (seen.both_steps_after, >=, 2);
		g_assert_cmpuint (seen.spawned_after, >=, 4);
		g_assert_cmpuint (seen.pieces_at_end, ==, 0);
		g_assert_cmpuint (staggered_diffs (&seen), ==, 0);

		joins[0].step = joins[1].step = 85;
		run_staggered (budget, 4, 2, 3.0f, 30.0, BUDGET, TRUE, joins, 2, 240, &seen);
		g_assert_cmpuint (seen.pieces_at_last_join, ==, BUDGET);
		g_assert_cmpuint (seen.removed_after, >=, 2);
		g_assert_cmpuint (seen.both_steps_after, >=, 1);
		g_assert_cmpuint (staggered_diffs (&seen), ==, 0);
	}
}

/* ==========================================================================
 * Snapshots of different ticks: the manager alone, and the version 3 block
 * ========================================================================== */

/* script_tick:
 * One tick of a manager without a dynamics world: the owners of @mask
 * (bit k: owners[k]) make the pieces they make in tick @tick (a function
 * of the tick alone; the tag is the tick), then the manager updates.
 * Every fourth tick's pieces never expire, so a budget is what removes
 * them. */
static void
script_tick (LrgDebrisManager *m,
             guint             tick,
             guint             mask)
{
	guint k;

	for (k = 0; k < 3; k++)
		if ((mask & (1u << k)) != 0 && (tick + 2 * k) % (3 + k) == 0)
			lrg_debris_manager_add_piece (m, 0, 1.0 + k, tick % 4 == 0 ? 0.0 : 0.5 + 0.25 * k, owners[k], tick);
	lrg_debris_manager_update (m, 1.0 / 16.0, NULL);
}

/* The manager's part of the gap, exactly. Three owners make pieces all
 * the time, pieces expire and a budget of seven evicts all the time. A
 * receiver loads tower's block at tick 20, wall's at tick 33 and car's
 * at tick 47 and runs the owners it holds in between: it numbers their
 * pieces from its own counter and, holding fewer pieces than the
 * sender, evicts later. With version 2 blocks its state is not the
 * sender's when the last block is in. With version 3 blocks it is, byte
 * for byte, on every later tick, and every tick removes the same pieces
 * in the same order. */
static void
test_staggered_manager (void)
{
	static const guint join_tick[3] = { 20, 33, 47 };
	static const guint join_owner[3] = { 1, 0, 2 };
	guint              share;

	for (share = 0; share < 2; share++)
	{
		g_autoptr(LrgDebrisManager) sender = lrg_debris_manager_new ();
		g_autoptr(LrgDebrisManager) receiver = lrg_debris_manager_new ();
		g_autoptr(GString)          sent = g_string_new (NULL);
		g_autoptr(GString)          received = g_string_new (NULL);
		g_autoptr(GError)           error = NULL;
		guint                       mask = 0;
		guint                       states_differed = 0;
		guint                       removals_differed = 0;
		guint                       removed_later = 0;
		guint                       tick;
		guint                       j;

		g_object_set (sender, "fade-time", 0.0, "max-pieces", 7u, "cross-owner-order", (gboolean) share, NULL);
		g_object_set (receiver, "fade-time", 0.0, "max-pieces", 7u, "cross-owner-order", (gboolean) share, NULL);
		g_signal_connect (sender, "piece-removed", G_CALLBACK (log_removed), sent);
		for (tick = 0; tick < 160; tick++)
		{
			for (j = 0; j < 3; j++)
			{
				g_autoptr(GBytes) block = NULL;

				if (join_tick[j] != tick)
					continue;
				block = lrg_debris_manager_save_owner (sender, owners[join_owner[j]]);
				g_assert_cmpuint (get_u32 ((const guint8 *) g_bytes_get_data (block, NULL) + 4), ==, share ? 3 : 2);
				/* at its budget: every new piece evicts one */
				g_assert_cmpuint (lrg_debris_manager_get_piece_count (sender), ==, 7);
				g_assert_true (lrg_debris_manager_load_owner (receiver, owners[join_owner[j]], block, &error));
				g_assert_no_error (error);
				mask |= 1u << join_owner[j];
				if (mask == 7)
					g_signal_connect (receiver, "piece-removed", G_CALLBACK (log_removed), received);
			}
			if (mask == 7)
			{
				g_autoptr(GBytes) s_state = state_bytes (sender);
				g_autoptr(GBytes) r_state = state_bytes (receiver);

				if (!g_bytes_equal (s_state, r_state))
					states_differed++;
			}
			g_string_truncate (sent, 0);
			g_string_truncate (received, 0);
			script_tick (sender, tick, 7);
			if (mask != 0)
				script_tick (receiver, tick, mask);
			if (mask == 7)
			{
				removed_later += count_words (sent->str);
				if (g_strcmp0 (sent->str, received->str) != 0)
					removals_differed++;
			}
		}
		g_signal_handlers_disconnect_by_func (sender, G_CALLBACK (log_removed), sent);
		g_signal_handlers_disconnect_by_func (receiver, G_CALLBACK (log_removed), received);
		g_test_message ("version %u blocks: the state differed on %u of 113 ticks after the last block, the removals on %u; "
		                "%u pieces removed in that time", share ? 3 : 2, states_differed, removals_differed, removed_later);
		g_assert_cmpuint (removed_later, >=, 60);
		if (share)
		{
			g_assert_cmpuint (states_differed, ==, 0);
			g_assert_cmpuint (removals_differed, ==, 0);
			g_assert_cmpuint (lrg_debris_manager_add_piece (receiver, 0, 1.0, 1.0, "new", 0), ==,
			                  lrg_debris_manager_add_piece (sender, 0, 1.0, 1.0, "new", 0));
		}
		else
			g_assert_cmpuint (states_differed, >, 0);
	}
}

/* one other owner of a hand-made version 3 block */
typedef struct
{
	const gchar *name;      /* NULL: written as a NULL string */
	guint        n;
	const guint *ids;
	const guint *tags;
} CraftOwner;

/* what a hand-made version 3 block may have wrong */
enum
{
	CRAFT_GOOD,
	CRAFT_LISTED_NO_BODY,     /* a piece flagged as listed, no body and no contact state */
	CRAFT_FLAG_TWO,           /* a listed flag that is not 0 or 1 */
	CRAFT_CONTACTS_UNLISTED,  /* a contact state although no piece is listed */
	CRAFT_TRAILING,           /* four bytes between the last owner and the checksum */
	CRAFT_OWNER_COUNT,        /* one owner more counted than written */
	CRAFT_BAD_AGE             /* a negative age in another owner's record */
};

/* order_block:
 * A hand-made version 3 block as 0.25.1 writes it without a dynamics
 * world: the version 2 block of ids_block() (magic, version 3, count,
 * id counter, 41 bytes a record), then the other owners: their count
 * (u32), and per owner its name (u32 length and the bytes), its piece
 * count (u32), per piece a 41-byte record (id, tag, volume 1, lifetime
 * 5, age 0.5, sleep time 0, not settled) and a flag (u8: 0, no body
 * listed), no bodies, and the length of its contact state (u32: 0);
 * last the checksum. */
static GBytes *
order_block (guint32           next_id,
             guint             n,
             const guint      *ids,
             const guint      *tags,
             guint             n_others,
             const CraftOwner *others,
             guint             fault)
{
	g_autoptr(LrgStateBuffer) b = lrg_state_buffer_new ();
	const guint8             *data;
	gsize                     size = 0;
	guint                     k;
	guint                     i;

	lrg_state_buffer_write_uint32 (b, OWNER_MAGIC);
	lrg_state_buffer_write_uint32 (b, 3);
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
	lrg_state_buffer_write_uint32 (b, n_others + (fault == CRAFT_OWNER_COUNT ? 1 : 0));
	for (k = 0; k < n_others; k++)
	{
		lrg_state_buffer_write_string (b, others[k].name);
		lrg_state_buffer_write_uint32 (b, others[k].n);
		for (i = 0; i < others[k].n; i++)
		{
			lrg_state_buffer_write_uint32 (b, others[k].ids[i]);
			lrg_state_buffer_write_uint32 (b, others[k].tags[i]);
			lrg_state_buffer_write_double (b, 1.0);
			lrg_state_buffer_write_double (b, 5.0);
			lrg_state_buffer_write_double (b, fault == CRAFT_BAD_AGE ? -0.5 : 0.5);
			lrg_state_buffer_write_double (b, 0.0);
			lrg_state_buffer_write_uint8 (b, 0);
			lrg_state_buffer_write_uint8 (b, fault == CRAFT_LISTED_NO_BODY ? 1 : (fault == CRAFT_FLAG_TWO ? 2 : 0));
		}
		if (fault == CRAFT_CONTACTS_UNLISTED)
			lrg_state_buffer_write_data (b, (const guint8 *) "LRCS", 4);
		else
			lrg_state_buffer_write_data (b, NULL, 0);
	}
	if (fault == CRAFT_TRAILING)
		lrg_state_buffer_write_uint32 (b, 0);
	data = lrg_state_buffer_get_data (b, &size);
	lrg_state_buffer_write_uint64 (b, fnv64 (data, size));
	return lrg_state_buffer_to_bytes (b);
}

/* shed_wall_sender:
 * The sender of /debris-order/manager/displaced: shed 1, wall 2, wall 3,
 * shed 4, wall 6 (5 removed), every piece volume 1, lifetime 5, age 0.5;
 * the counter is 7. */
static LrgDebrisManager *
shed_wall_sender (void)
{
	LrgDebrisManager *sender = lrg_debris_manager_new ();

	lrg_debris_manager_add_piece (sender, 1, 1.0, 5.0, "shed", 0);
	lrg_debris_manager_add_piece (sender, 2, 1.0, 5.0, "wall", 0);
	lrg_debris_manager_add_piece (sender, 3, 1.0, 5.0, "wall", 1);
	lrg_debris_manager_add_piece (sender, 4, 1.0, 5.0, "shed", 1);
	lrg_debris_manager_add_piece (sender, 5, 1.0, 5.0, "shed", 2);
	lrg_debris_manager_add_piece (sender, 6, 1.0, 5.0, "wall", 2);
	lrg_debris_manager_remove_piece (sender, 5, FALSE);
	lrg_debris_manager_update (sender, 0.5, NULL);
	return sender;
}

/* What is written when. "cross-owner-order" is off by default and the
 * block is then version 2, byte for byte the hand-made one (what 0.24.1
 * wrote); on, it is version 3, byte for byte the hand-made one, with the
 * other owners in the order of their oldest piece. An owner alone in
 * the manager gets a version 3 block that names no other owner. */
static void
test_order_block_bytes (void)
{
	static const guint          wall_ids[3] = { 2, 3, 6 };
	static const guint          wall_tags[3] = { 0, 1, 2 };
	static const guint          shed_ids[2] = { 1, 4 };
	static const guint          shed_tags[2] = { 0, 1 };
	static const guint          hut_ids[1] = { 7 };
	static const guint          hut_tags[1] = { 9 };
	CraftOwner                  others[2];
	g_autoptr(LrgDebrisManager) sender = shed_wall_sender ();
	g_autoptr(GBytes)           before = state_bytes (sender);
	g_autoptr(GBytes)           plain = NULL;
	g_autoptr(GBytes)           plain_made = ids_block (2, 7, 3, wall_ids, wall_tags);
	g_autoptr(GBytes)           order = NULL;
	g_autoptr(GBytes)           order_made = NULL;
	g_autoptr(GBytes)           after = NULL;
	g_autoptr(GError)           error = NULL;
	gboolean                    on = TRUE;
	guint                       count = 0;

	g_object_get (sender, "cross-owner-order", &on, NULL);
	g_assert_false (on);
	plain = lrg_debris_manager_save_owner (sender, "wall");
	g_assert_true (g_bytes_equal (plain, plain_made));
	g_assert_cmpuint (g_bytes_get_size (plain), ==, 16 + 3 * 41 + 8);

	g_object_set (sender, "cross-owner-order", TRUE, NULL);
	g_object_get (sender, "cross-owner-order", &on, NULL);
	g_assert_true (on);
	others[0].name = "shed";
	others[0].n = 2;
	others[0].ids = shed_ids;
	others[0].tags = shed_tags;
	order = lrg_debris_manager_save_owner (sender, "wall");
	order_made = order_block (7, 3, wall_ids, wall_tags, 1, others, CRAFT_GOOD);
	g_assert_true (g_bytes_equal (order, order_made));
	/* the version 2 block, the owner count, then the name, the piece
	 * count, 42 bytes a piece and the (empty) contact state's length */
	g_assert_cmpuint (g_bytes_get_size (order), ==, 16 + 3 * 41 + 4 + (4 + 4) + 4 + 2 * 42 + 4 + 8);
	g_assert_true (lrg_debris_manager_check_owner_state (order, &count, &error));
	g_assert_no_error (error);
	g_assert_cmpuint (count, ==, 3);

	/* shed's own block names wall, and a third owner comes after both
	 * (its oldest piece is the newest) */
	{
		g_autoptr(GBytes) shed = NULL;
		g_autoptr(GBytes) shed_made = NULL;

		g_assert_cmpuint (lrg_debris_manager_add_piece (sender, 9, 1.0, 5.0, "hut", 9), ==, 7);
		lrg_debris_manager_update (sender, 0.0, NULL);
		others[0].name = "wall";
		others[0].n = 3;
		others[0].ids = wall_ids;
		others[0].tags = wall_tags;
		others[1].name = "hut";
		others[1].n = 1;
		others[1].ids = hut_ids;
		others[1].tags = hut_tags;
		shed = lrg_debris_manager_save_owner (sender, "shed");
		g_assert_cmpuint (g_bytes_get_size (shed), ==,
		                  16 + 2 * 41 + 4 + (4 + 4) + 4 + 3 * 42 + 4 + (4 + 3) + 4 + 1 * 42 + 4 + 8);
		/* the hut's piece is half a second younger than the hand-made
		 * record says: only the sizes and the validity are compared */
		shed_made = order_block (8, 2, shed_ids, shed_tags, 2, others, CRAFT_GOOD);
		g_assert_cmpuint (g_bytes_get_size (shed), ==, g_bytes_get_size (shed_made));
		g_assert_true (lrg_debris_manager_check_owner_state (shed, &count, &error));
		g_assert_no_error (error);
		g_assert_cmpuint (count, ==, 2);
		g_assert_true (lrg_debris_manager_check_owner_state (shed_made, &count, &error));
		g_assert_no_error (error);
		g_assert_true (lrg_debris_manager_remove_piece (sender, 7, FALSE));
	}
	/* an owner the manager holds nothing else beside: no other owner */
	{
		g_autoptr(LrgDebrisManager) lone = lrg_debris_manager_new ();
		g_autoptr(GBytes)           block = NULL;
		g_autoptr(GBytes)           made = order_block (2, 1, shed_ids, shed_tags, 0, NULL, CRAFT_GOOD);

		g_object_set (lone, "cross-owner-order", TRUE, NULL);
		lrg_debris_manager_add_piece (lone, 1, 1.0, 5.0, "x", 0);
		lrg_debris_manager_update (lone, 0.5, NULL);
		block = lrg_debris_manager_save_owner (lone, "x");
		g_assert_true (g_bytes_equal (block, made));
		g_assert_cmpuint (g_bytes_get_size (block), ==, 16 + 41 + 4 + 8);
	}
	/* saving changed nothing but the counter the hut took */
	g_object_set (sender, "cross-owner-order", FALSE, NULL);
	after = state_bytes (sender);
	g_assert_cmpuint (g_bytes_get_size (before), ==, g_bytes_get_size (after));
	g_assert_cmpuint (lrg_debris_manager_get_piece_count (sender), ==, 5);
}

/* What a version 3 block does to the pieces of other owners:
 * - one it names (owner and tag) takes the sender's id, and, when the
 *   receiver follows that owner (its pieces came from a block), the
 *   sender's record;
 * - one of a followed owner that it does not name, with an id below the
 *   sender's counter, is removed (the sender's budget evicted it) and
 *   announced; with an id at or above the counter it was made after the
 *   block was written and stays;
 * - pieces of owners the receiver does not follow (its own debris) are
 *   never removed: on an id the block gives away they are renumbered
 *   above everything, as a version 2 block does;
 * - ids of owners the receiver holds nothing of are kept free. */
static void
test_order_block_others (void)
{
	static const guint          wall_ids[3] = { 2, 3, 6 };
	static const guint          wall_tags[3] = { 0, 1, 2 };
	static const guint          shed_ids[2] = { 1, 4 };
	static const guint          shed_tags[2] = { 0, 1 };
	static const guint          old_shed_ids[3] = { 1, 2, 3 };
	static const guint          old_shed_tags[3] = { 0, 5, 7 };
	static const guint          hut_ids[1] = { 5 };
	static const guint          hut_tags[1] = { 0 };
	CraftOwner                  others[2];
	g_autoptr(LrgDebrisManager) receiver = lrg_debris_manager_new ();
	g_autoptr(GString)          log = g_string_new (NULL);
	g_autoptr(GBytes)           old_shed = ids_block (2, 4, 3, old_shed_ids, old_shed_tags);
	g_autoptr(GBytes)           wall = NULL;
	g_autoptr(GError)           error = NULL;

	/* the receiver follows shed since an earlier block (ids 1, 2, 3; age
	 * 0.5) and stepped since: shed tag 0 aged, tag 5 and tag 7 are pieces
	 * the sender evicted meanwhile; shed made tag 1 (id 4) and tag 8 (id
	 * 9, as if made after the block that comes now). A prop of its own
	 * sits on id 5 and another on id 6 */
	g_assert_true (lrg_debris_manager_load_owner (receiver, "shed", old_shed, &error));
	g_assert_no_error (error);
	g_assert_true (lrg_debris_manager_rebind_piece (receiver, 1, 80));
	g_assert_true (lrg_debris_manager_rebind_piece (receiver, 2, 85));
	g_assert_true (lrg_debris_manager_rebind_piece (receiver, 3, 87));
	lrg_debris_manager_update (receiver, 0.25, NULL);
	g_assert_cmpuint (lrg_debris_manager_add_piece (receiver, 81, 9.0, 9.0, "shed", 1), ==, 4);
	g_assert_cmpuint (lrg_debris_manager_add_piece (receiver, 90, 9.0, 0.0, "prop", 0), ==, 5);
	g_assert_cmpuint (lrg_debris_manager_add_piece (receiver, 91, 9.0, 0.0, "prop", 1), ==, 6);
	lrg_debris_manager_add_piece (receiver, 0, 0.0, 0.0, "x", 0);
	lrg_debris_manager_add_piece (receiver, 0, 0.0, 0.0, "x", 1);
	g_assert_cmpuint (lrg_debris_manager_add_piece (receiver, 88, 9.0, 9.0, "shed", 8), ==, 9);
	g_assert_cmpuint (lrg_debris_manager_remove_owner (receiver, "x"), ==, 2);

	/* wall's block: wall 2, 3, 6; shed 1 (tag 0) and 4 (tag 1); a hut the
	 * receiver holds nothing of on 5; the counter is 7 */
	others[0].name = "shed";
	others[0].n = 2;
	others[0].ids = shed_ids;
	others[0].tags = shed_tags;
	others[1].name = "hut";
	others[1].n = 1;
	others[1].ids = hut_ids;
	others[1].tags = hut_tags;
	wall = order_block (7, 3, wall_ids, wall_tags, 2, others, CRAFT_GOOD);
	g_signal_connect (receiver, "piece-removed", G_CALLBACK (log_ids), log);
	g_assert_true (lrg_debris_manager_load_owner (receiver, "wall", wall, &error));
	g_assert_no_error (error);
	g_signal_handlers_disconnect_by_func (receiver, G_CALLBACK (log_ids), log);

	/* announced in the old id order: shed tags 5 and 7 gone (2, 3), the
	 * props renumbered (5, 6: both ids are given away) */
	g_assert_cmpstr (log->str, ==, "2/85 3/87 5/90 6/91 ");
	g_assert_cmpuint (lrg_debris_manager_find_piece (receiver, "shed", 5), ==, 0);
	g_assert_cmpuint (lrg_debris_manager_find_piece (receiver, "shed", 7), ==, 0);
	/* shed's named pieces: the sender's ids (unchanged here), the
	 * sender's records (age 0.5, not the receiver's 0.75 and 0; volume 1,
	 * not 9), their bodies kept */
	g_assert_cmpuint (lrg_debris_manager_find_piece (receiver, "shed", 0), ==, 1);
	g_assert_cmpuint (lrg_debris_manager_find_piece (receiver, "shed", 1), ==, 4);
	g_assert_cmpfloat (lrg_debris_manager_get_piece_age (receiver, 1), ==, 0.5);
	g_assert_cmpfloat (lrg_debris_manager_get_piece_age (receiver, 4), ==, 0.5);
	g_assert_cmpfloat (lrg_debris_manager_get_piece_volume (receiver, 4), ==, 1.0);
	g_assert_cmpuint (lrg_debris_manager_get_piece_body (receiver, 1), ==, 80);
	g_assert_cmpuint (lrg_debris_manager_get_piece_body (receiver, 4), ==, 81);
	/* shed's piece made after the block was written stays as it is */
	g_assert_cmpuint (lrg_debris_manager_find_piece (receiver, "shed", 8), ==, 9);
	g_assert_cmpfloat (lrg_debris_manager_get_piece_volume (receiver, 9), ==, 9.0);
	/* the props: above the sender's counter and above shed's 9, in order */
	g_assert_cmpuint (lrg_debris_manager_find_piece (receiver, "prop", 0), ==, 10);
	g_assert_cmpuint (lrg_debris_manager_find_piece (receiver, "prop", 1), ==, 11);
	g_assert_cmpuint (lrg_debris_manager_get_piece_body (receiver, 10), ==, 90);
	g_assert_cmpfloat (lrg_debris_manager_get_piece_volume (receiver, 10), ==, 9.0);
	/* wall's own, without bodies; nothing was made for the hut */
	g_assert_cmpuint (lrg_debris_manager_find_piece (receiver, "wall", 0), ==, 2);
	g_assert_cmpuint (lrg_debris_manager_find_piece (receiver, "wall", 2), ==, 6);
	g_assert_cmpuint (lrg_debris_manager_find_piece (receiver, "hut", 0), ==, 0);
	{
		g_autoptr(GArray)  ids = lrg_debris_manager_get_piece_ids (receiver);
		static const guint want[8] = { 1, 2, 3, 4, 6, 9, 10, 11 };
		guint              i;

		g_assert_cmpuint (ids->len, ==, 8);
		for (i = 0; i < 8; i++)
			g_assert_cmpuint (g_array_index (ids, guint, i), ==, want[i]);
	}
	g_assert_cmpuint (lrg_debris_manager_add_piece (receiver, 1, 1.0, 1.0, "new", 0), ==, 12);

	/* the same block again changes nothing and announces nothing */
	{
		g_autoptr(GBytes) before = state_bytes (receiver);
		g_autoptr(GBytes) after = NULL;

		g_string_truncate (log, 0);
		g_signal_connect (receiver, "piece-removed", G_CALLBACK (log_ids), log);
		g_assert_true (lrg_debris_manager_load_owner (receiver, "wall", wall, &error));
		g_assert_no_error (error);
		g_signal_handlers_disconnect_by_func (receiver, G_CALLBACK (log_ids), log);
		after = state_bytes (receiver);
		g_assert_true (g_bytes_equal (before, after));
		g_assert_cmpstr (log->str, ==, "");
	}

	/* an owner loaded from a version 1 block is not followed any more
	 * (its ids are local): the next version 3 block removes none of its
	 * pieces */
	{
		g_autoptr(GBytes) now = lrg_debris_manager_save_owner (receiver, "shed");
		g_autoptr(GBytes) plain = to_version_1 (now);
		g_autoptr(GBytes) lone = order_block (7, 3, wall_ids, wall_tags, 0, NULL, CRAFT_GOOD);

		g_assert_true (lrg_debris_manager_load_owner (receiver, "shed", plain, &error));
		g_assert_no_error (error);
		g_assert_true (lrg_debris_manager_load_owner (receiver, "wall", lone, &error));
		g_assert_no_error (error);
		g_assert_cmpuint (lrg_debris_manager_find_piece (receiver, "shed", 0), !=, 0);
		g_assert_cmpuint (lrg_debris_manager_find_piece (receiver, "shed", 1), !=, 0);
		g_assert_cmpuint (lrg_debris_manager_find_piece (receiver, "shed", 8), !=, 0);
		/* a followed owner's would have gone: wall's block names nobody */
		g_assert_true (lrg_debris_manager_load_owner (receiver, "shed", old_shed, &error));
		g_assert_no_error (error);
		g_assert_true (lrg_debris_manager_load_owner (receiver, "wall", lone, &error));
		g_assert_no_error (error);
		g_assert_cmpuint (lrg_debris_manager_find_piece (receiver, "shed", 0), ==, 0);
		g_assert_cmpuint (lrg_debris_manager_find_piece (receiver, "shed", 5), ==, 0);
		g_assert_cmpuint (lrg_debris_manager_find_piece (receiver, "prop", 0), !=, 0);
		g_assert_cmpuint (lrg_debris_manager_find_piece (receiver, "new", 0), !=, 0);
	}
}

/* Hostile version 3 blocks, correctly summed: refused by the check and
 * by the load with the manager exactly as it was; every truncation and
 * every flipped byte of a real one too. */
static void
test_order_block_hostile (void)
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
	lrg_debris_manager_add_piece (m, 31, 7.0, 1.0, "s", 9);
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

	for (variant = 0; variant < 17; variant++)
	{
		guint             ids[2] = { 2, 5 };
		guint             tags[2] = { 4, 5 };
		guint             s_ids[2] = { 1, 4 };
		guint             s_tags[2] = { 0, 1 };
		guint             t_ids[1] = { 6 };
		guint             t_tags[1] = { 0 };
		CraftOwner        others[2] = { { "s", 2, NULL, NULL }, { "t", 1, NULL, NULL } };
		guint             fault = CRAFT_GOOD;
		g_autoptr(GBytes) bad = NULL;

		others[0].ids = s_ids;
		others[0].tags = s_tags;
		others[1].ids = t_ids;
		others[1].tags = t_tags;
		switch (variant)
		{
		case 0: s_ids[0] = 0; break;                    /* ids start at 1 */
		case 1: s_ids[1] = 9; break;                    /* an id at the counter */
		case 2: s_ids[1] = 1; break;                    /* an id twice within an owner */
		case 3: s_ids[0] = 4; s_ids[1] = 1; break;      /* descending within an owner */
		case 4: s_ids[1] = 5; break;                    /* an id of the owner's own records */
		case 5: t_ids[0] = 4; break;                    /* an id of another owner */
		case 6: s_tags[1] = 0; break;                   /* a tag twice within an owner */
		case 7: others[1].name = "s"; break;            /* an owner twice */
		case 8: others[1].name = NULL; break;           /* no name */
		case 9: others[1].n = 0; break;                 /* an owner without pieces */
		case 10: fault = CRAFT_LISTED_NO_BODY; break;
		case 11: fault = CRAFT_FLAG_TWO; break;
		case 12: fault = CRAFT_CONTACTS_UNLISTED; break;
		case 13: fault = CRAFT_TRAILING; break;
		case 14: fault = CRAFT_OWNER_COUNT; break;
		case 15: fault = CRAFT_BAD_AGE; break;
		default: ids[1] = 2; break;                     /* the records' own rules still hold */
		}
		bad = order_block (9, 2, ids, tags, 2, others, fault);
		REFUSED (bad);
	}

	/* a real block with a dynamics world behind it (bodies listed, a
	 * contact state): every truncation and every single flipped byte */
	{
		g_autoptr(LrgDynamicsWorld) dynamics = lrg_dynamics_world_new ();
		g_autoptr(LrgDebrisManager) src = lrg_debris_manager_new ();
		g_autoptr(LrgPhysicsShape)  shape = lrg_physics_shape_new_sphere (0.25f);
		const gfloat                at[2][3] = { { 0.0f, 1.0f, 0.0f }, { 3.0f, 1.0f, 0.0f } };
		const gfloat                turn[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
		guint                       body[2] = { 0, 0 };
		guint                       k;

		lrg_debris_manager_set_dynamics (src, dynamics);
		g_object_set (src, "cross-owner-order", TRUE, NULL);
		for (k = 0; k < 2; k++)
			g_assert_true (lrg_dynamics_world_add_body (dynamics, shape, LRG_DYNAMICS_BODY_DYNAMIC, 1.0f, at[k], turn,
			                                            &body[k], NULL));
		lrg_debris_manager_add_piece (src, body[0], 1.0, 5.0, "w", 4);
		lrg_debris_manager_add_piece (src, body[1], 2.0, 5.0, "s", 5);
		lrg_dynamics_world_step (dynamics, 1.0f / 60.0f, NULL, NULL);
		lrg_debris_manager_update (src, 0.5, NULL);
		real = lrg_debris_manager_save_owner (src, "w");
	}
	data = g_bytes_get_data (real, &n);
	/* the version 2 block, one other owner with one piece, its body (58
	 * bytes) and a contact state */
	g_assert_cmpuint (n, >, 16 + 41 + 4 + (4 + 1) + 4 + 42 + 58 + 4 + 8);
	g_assert_cmpuint (data[16 + 41 + 4 + (4 + 1) + 4 + 41], ==, 1);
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

	/* the controls: the hand-made block without a fault and the real one
	 * load (onto a manager without a dynamics world the bodies of the
	 * real one are not used) */
	{
		const guint       ids[2] = { 2, 5 };
		const guint       tags[2] = { 4, 5 };
		const guint       s_ids[2] = { 1, 4 };
		const guint       s_tags[2] = { 0, 1 };
		const guint       t_ids[1] = { 6 };
		const guint       t_tags[1] = { 0 };
		CraftOwner        others[2] = { { "s", 2, NULL, NULL }, { "t", 1, NULL, NULL } };
		g_autoptr(GBytes) good = NULL;

		others[0].ids = s_ids;
		others[0].tags = s_tags;
		others[1].ids = t_ids;
		others[1].tags = t_tags;
		good = order_block (9, 2, ids, tags, 2, others, CRAFT_GOOD);
		g_assert_true (lrg_debris_manager_check_owner_state (good, &count, &error));
		g_assert_no_error (error);
		g_assert_cmpuint (count, ==, 2);
		g_assert_true (lrg_debris_manager_load_owner (m, "w", good, &error));
		g_assert_no_error (error);
		g_assert_cmpuint (lrg_debris_manager_find_piece (m, "w", 4), ==, 2);
		g_assert_true (lrg_debris_manager_check_owner_state (real, &count, &error));
		g_assert_no_error (error);
		g_assert_cmpuint (count, ==, 1);
		g_assert_true (lrg_debris_manager_load_owner (m, "w", real, &error));
		g_assert_no_error (error);
		g_assert_cmpuint (lrg_debris_manager_find_piece (m, "w", 4), ==, 1);
	}
	g_signal_handlers_disconnect_by_func (m, G_CALLBACK (log_ids), log);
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

	g_test_add_func ("/debris-order/order-block/bytes", test_order_block_bytes);
	g_test_add_func ("/debris-order/order-block/others", test_order_block_others);
	g_test_add_func ("/debris-order/order-block/hostile", test_order_block_hostile);
	g_test_add_func ("/debris-order/staggered/manager", test_staggered_manager);
	g_test_add_func ("/debris-order/staggered/ids", test_staggered_ids);
	g_test_add_func ("/debris-order/staggered/three-owners", test_staggered_three);
	g_test_add_func ("/debris-order/staggered/budget", test_staggered_budget);
	g_test_add_func ("/debris-order/staggered/budget-between-joins", test_staggered_budget_between);
	g_test_add_func ("/debris-order/staggered/touching", test_staggered_touching);
	g_test_add_func ("/debris-order/staggered/one-tick", test_staggered_one_tick);

	return g_test_run ();
}
