/* lrg-match-stream-private.h - what a broadcast says and a viewer reads
 *
 * Copyright 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of Libregnum.
 *
 * A stream is numbered records. Each is sealed alone:
 *
 *   u64 salt, encrypted content, tag of 16 bytes
 *
 * with a key made of the viewers' key, the salt and the number of the
 * stream, and the record's own number as nonce. The salt is random for each
 * stream, so no two streams share a key even if they share a number.
 *
 * The content of a record begins with its kind (u8):
 *
 *   key     i64 frame, u8 players, u32 size, u32 offset, u64 hash of the
 *           whole; then a piece of the state before that frame
 *   inputs  i64 frame, u8 players, u8 frames; then the inputs of all players
 *           in the first frame, in the second ...
 *   end     i64 frame: the match is over after so many frames
 *
 * Between the pieces of a key other records may lie, but no other key. The
 * inputs after the first piece of a key are those from its frame on.
 */

#pragma once

#include "lrg-relay-private.h"

G_BEGIN_DECLS

#define LRG_MATCH_KEY       (1u)
#define LRG_MATCH_INPUTS    (2u)
#define LRG_MATCH_END       (3u)

#define LRG_MATCH_SALT      (8u)
#define LRG_MATCH_OVERHEAD  (LRG_MATCH_SALT + LRG_LINK_TAG_SIZE)
#define LRG_MATCH_MAX       (LRG_RELAY_MAX_RECORD - LRG_MATCH_OVERHEAD)
#define LRG_MATCH_KEY_HEAD  (26u)

G_GNUC_INTERNAL void _lrg_match_stream_make_key (GBytes       *key,
                                                 const guint8 *salt,
                                                 guint32       stream,
                                                 guint8       *out);

/* How many records a broadcast keeps; for its test */
struct _LrgMatchBroadcast;
G_GNUC_INTERNAL guint _lrg_match_broadcast_count_records (struct _LrgMatchBroadcast *self);

G_END_DECLS
