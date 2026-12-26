/* lrg-window-frame.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The frame of the window: who draws it, and moving and resizing a window
 * that draws its own.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib.h>
#include "../lrg-version.h"
#include "../lrg-enums.h"

G_BEGIN_DECLS

LRG_AVAILABLE_IN_ALL
gboolean lrg_window_frame_is_ours      (void);

LRG_AVAILABLE_IN_ALL
gboolean lrg_window_frame_start_move   (void);

LRG_AVAILABLE_IN_ALL
gboolean lrg_window_frame_start_resize (LrgWindowEdges edges);

LRG_AVAILABLE_IN_ALL
gboolean lrg_window_frame_show_menu    (gint x,
                                        gint y);

LRG_AVAILABLE_IN_ALL
gboolean lrg_window_frame_set_app_id   (const gchar *app_id);

G_END_DECLS
