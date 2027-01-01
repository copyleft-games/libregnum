/* lrg-sole-marks-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What soles leave on hard floors, and how it is seen.  Not installed.
 */

#pragma once

#include "../world3d/lrg-world3d.h"
#include "lrg-footwear.h"
#include "lrg-walker-component.h"

G_BEGIN_DECLS

typedef struct _LrgSoleMarks LrgSoleMarks;

/* All marks of a walker3d, or NULL without any */
G_GNUC_INTERNAL GBytes       * _lrg_walker_component_pack_marks (LrgWalkerComponent *self);

G_GNUC_INTERNAL LrgSoleMarks * _lrg_sole_marks_new   (guint               most);
G_GNUC_INTERNAL void           _lrg_sole_marks_free  (LrgSoleMarks       *self);
/* The newest takes the place of the oldest when there are too many. */
G_GNUC_INTERNAL void           _lrg_sole_marks_add   (LrgSoleMarks       *self,
                                                      const LrgSoleMark  *mark);
G_GNUC_INTERNAL void           _lrg_sole_marks_set_most (LrgSoleMarks    *self,
                                                         guint            most);
/* Water dries; what is gone is no mark any more. */
G_GNUC_INTERNAL void           _lrg_sole_marks_step  (LrgSoleMarks       *self,
                                                      gdouble             seconds);
G_GNUC_INTERNAL guint          _lrg_sole_marks_get_n (LrgSoleMarks       *self);
/* From the oldest on */
G_GNUC_INTERNAL const LrgSoleMark * _lrg_sole_marks_get (LrgSoleMarks    *self,
                                                         guint            index);
G_GNUC_INTERNAL GBytes       * _lrg_sole_marks_pack  (LrgSoleMarks       *self);
/* Adds them.  FALSE, and none, when they are damaged */
G_GNUC_INTERNAL gboolean       _lrg_sole_marks_unpack (LrgSoleMarks      *self,
                                                       GBytes            *bytes);
/* Before each picture; does nothing without a window */
G_GNUC_INTERNAL void           _lrg_sole_marks_show  (LrgSoleMarks       *self,
                                                      LrgWorld3D         *world,
                                                      LrgFootwear        *shoe);
/* They are taken from the level, and stay marks */
G_GNUC_INTERNAL void           _lrg_sole_marks_hide  (LrgSoleMarks       *self);

G_END_DECLS
