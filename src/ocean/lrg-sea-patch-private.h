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

G_BEGIN_DECLS

/* How much each cell broke in the last step, 0 to 1, or NULL when none did. */
G_GNUC_INTERNAL const gfloat * _lrg_sea_patch_get_breaking (LrgSeaPatch *self);

/* Counts whenever the heights change. */
G_GNUC_INTERNAL guint          _lrg_sea_patch_get_serial   (LrgSeaPatch *self);

/* Forgets every body @alive does not know any more. */
G_GNUC_INTERNAL void           _lrg_sea_patch_release      (LrgSeaPatch *self,
                                                            gboolean   (*alive) (guint64  key,
                                                                                 gpointer user_data),
                                                            gpointer     user_data);

G_END_DECLS
