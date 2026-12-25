/* lrg-sea-patch-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What the ocean and its drawing need of a patch.  Private.
 */

#pragma once

#include "lrg-sea-patch.h"
#include "../liquid/lrg-liquid-field.h"

G_BEGIN_DECLS

/* How much each cell broke in the last step, 0 to 1, or NULL when none did. */
G_GNUC_INTERNAL const gfloat * _lrg_sea_patch_get_breaking (LrgSeaPatch *self);

/* How the waves press on a body that is held, over the same outline as it presses
 * on them, so that neither gains by it: @out_force in N; @out_torque about the
 * middle that was told.  The waves are the mean over the last step and the body
 * is where @floater has it: the two then trade energy and make none.  FALSE when
 * it is not held. */
G_GNUC_INTERNAL gboolean       _lrg_sea_patch_answer       (LrgSeaPatch *self,
                                                            guint64      key,
                                                            const LrgLiquidFloater *floater,
                                                            gfloat      *out_force,
                                                            gfloat      *out_torque);
/* How the deck of a held body slants: it presses more where it is lower. */
G_GNUC_INTERNAL void           _lrg_sea_patch_tilt         (LrgSeaPatch  *self,
                                                            guint64       key,
                                                            const gfloat *tilt,
                                                            gfloat        waterplane);
G_GNUC_INTERNAL gboolean       _lrg_sea_patch_holds        (LrgSeaPatch *self,
                                                            guint64      key);

/* The outlines of what floats in it, the largest first: middle, half length,
 * half width, cosine and sine of the heading.  Returns how many. */
G_GNUC_INTERNAL guint          _lrg_sea_patch_get_outlines (LrgSeaPatch *self,
                                                            gdouble      (*out)[6],
                                                            guint        most);

/* Counts whenever the heights change. */
G_GNUC_INTERNAL guint          _lrg_sea_patch_get_serial   (LrgSeaPatch *self);

/* Forgets every body @alive does not know any more. */
G_GNUC_INTERNAL void           _lrg_sea_patch_release      (LrgSeaPatch *self,
                                                            gboolean   (*alive) (guint64  key,
                                                                                 gpointer user_data),
                                                            gpointer     user_data);

/* Where it was held last, in the water at rest. */
G_GNUC_INTERNAL gboolean       _lrg_sea_patch_where        (LrgSeaPatch *self,
                                                            guint64      key,
                                                            gdouble     *out);

G_END_DECLS
