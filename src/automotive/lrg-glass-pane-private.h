/* lrg-glass-pane-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include "lrg-glass-pane.h"

G_BEGIN_DECLS

/* Several panes of a car are not worked out in the same step: @share, 0 to 1, of the time
 * between two looks that has gone already. */
G_GNUC_INTERNAL void _lrg_glass_pane_set_phase (LrgGlassPane *self,
                                                gdouble       share);

/* What is on it for a picture: two times columns by rows of four bytes, the lower edge
 * first.  The first has fog, frost inside, water and frost; the second ice, snow, dirt and
 * nothing.  Each is 255 x / (x + half), where half is what takes three quarters of the
 * clearness. */
G_GNUC_INTERNAL void _lrg_glass_pane_fill_picture (LrgGlassPane *self,
                                                   guint8       *first,
                                                   guint8       *second);

/* m between two cells, across and up */
G_GNUC_INTERNAL void _lrg_glass_pane_get_cell (LrgGlassPane *self,
                                               gdouble      *across,
                                               gdouble      *up);

G_END_DECLS
