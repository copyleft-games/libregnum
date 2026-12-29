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

/* As lrg_rope_set_point_plane (), beside it: what is hard, where something soft may have a plane as
 * well.  There is room for three: the floor, a wall and another.  Only with lrg_rope_set_rests (); else nothing and FALSE. */
G_GNUC_INTERNAL
gboolean _lrg_rope_set_point_ground (LrgRope      *self,
                                     guint         point,
                                     const gfloat *plane,
                                     gfloat        holds);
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
/* its ends are so much further on, and it went along with them; m */
G_GNUC_INTERNAL
void     _lrg_rope_carry      (LrgRope        *self,
                               const gfloat   *start,
                               const gfloat   *end);

G_END_DECLS
