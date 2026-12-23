/* lrg-sequence-player-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What the cutscene director needs to see of a player's sequence.
 */

#pragma once

#include "lrg-sequence-player.h"

G_BEGIN_DECLS

/* Every unmuted track, sub-sequences included (loading them), except the
 * sub-sequence tracks themselves.  Returns: (transfer full) */
GPtrArray * _lrg_sequence_player_list_tracks  (LrgSequencePlayer *self);

/* Sounds that still play are not stopped by the player any more */
void        _lrg_sequence_player_forget_sounds (LrgSequencePlayer *self);

G_END_DECLS
