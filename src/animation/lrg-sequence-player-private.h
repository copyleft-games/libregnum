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
 * sub-sequence tracks themselves; each sequence once.
 * Returns: (transfer full) */
GPtrArray * _lrg_sequence_player_list_tracks  (LrgSequencePlayer *self);

/* The sequence and all it plays, each once.
 * Returns: (transfer full) (element-type LrgSequence) */
GPtrArray * _lrg_sequence_player_list_sequences (LrgSequencePlayer *self);

/* Every section of the tracks of @kind, sub-sequences included, with starts
 * and lengths in the top sequence's time.
 * Returns: (transfer full) (element-type LrgSequenceSection) */
GPtrArray * _lrg_sequence_player_list_cues    (LrgSequencePlayer    *self,
                                               LrgSequenceTrackKind  kind);

/* Where the keys of @binding put it at @time, before any anchor; FALSE when
 * no track keys its place.  Channels without keys give 0. */
gboolean    _lrg_sequence_player_sample_place (LrgSequencePlayer    *self,
                                               const gchar          *binding,
                                               gfloat                time,
                                               gfloat               *out);

/* What the clip @name means for this binding only: two characters may both
 * have a "walk".  Goes before lrg_sequence_player_add_clip(). */
void        _lrg_sequence_player_set_own_clip (LrgSequencePlayer    *self,
                                               const gchar          *binding,
                                               const gchar          *name,
                                               LrgAnimationClip     *clip);
void        _lrg_sequence_player_clear_own_clips (LrgSequencePlayer  *self);

/* Sounds that still play are not stopped by the player any more */
void        _lrg_sequence_player_forget_sounds (LrgSequencePlayer *self);

/* Loads the sub-sequences of @self, sharing what @other has, and gives @other
 * those it did not have */
void        _lrg_sequence_player_load_for      (LrgSequencePlayer    *self,
                                                LrgSequencePlayer    *other);

G_END_DECLS
