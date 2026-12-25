/* lrg-swimmer-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What the component needs of a swimmer.  Private.
 */

#pragma once

#include "lrg-swimmer.h"

G_BEGIN_DECLS

/* Where the head points. */
G_GNUC_INTERNAL void     _lrg_swimmer_get_axis  (LrgSwimmer  *self,
                                                 gfloat      *out);
G_GNUC_INTERNAL gchar *  _lrg_swimmer_to_text   (LrgSwimmer  *self);
G_GNUC_INTERNAL gboolean _lrg_swimmer_from_text (LrgSwimmer  *self,
                                                 const gchar *text);

G_END_DECLS
