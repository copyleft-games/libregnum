/* lrg-rope-private.h
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What rope3d needs of a rope.  Not installed.
 */

#pragma once

#include "lrg-rope.h"
#include "../replay/lrg-state-buffer.h"

G_BEGIN_DECLS

/* whether somebody said for the next step what it lies on there */
G_GNUC_INTERNAL
gboolean _lrg_rope_has_plane  (LrgRope        *self,
                               guint           point);
/* where its points are and were; FALSE: not those of a rope of so many segments */
G_GNUC_INTERNAL
void     _lrg_rope_save_state (LrgRope        *self,
                               LrgStateBuffer *buffer);
G_GNUC_INTERNAL
gboolean _lrg_rope_load_state (LrgRope        *self,
                               LrgStateBuffer *buffer);

G_END_DECLS
