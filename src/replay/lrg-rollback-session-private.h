/* lrg-rollback-session-private.h - what LrgMatchBroadcast reads of a session
 *
 * Copyright 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of Libregnum.
 */

#pragma once

#include "lrg-rollback-session.h"

G_BEGIN_DECLS

/* How many frames can no longer change */
G_GNUC_INTERNAL gint64   _lrg_rollback_session_get_final_frames (LrgRollbackSession *self);
/* The state before @frame, or NULL if it is no longer kept */
G_GNUC_INTERNAL GBytes  *_lrg_rollback_session_get_state_at     (LrgRollbackSession *self,
                                                                 gint64              frame);
/* The input of a player in a final frame; FALSE if it is no longer kept */
G_GNUC_INTERNAL gboolean _lrg_rollback_session_write_input      (LrgRollbackSession *self,
                                                                 gint64              frame,
                                                                 guint               player,
                                                                 LrgStateBuffer     *buffer);

G_END_DECLS
