/* lrg-wayland-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * A second look at the window's Wayland connection.
 */

#pragma once

#include <glib-object.h>

#include "lrg-clipboard-reader.h"
#include "lrg-input-method.h"

G_BEGIN_DECLS

/* For tests: on a connection of their own, whose surface has the focus
 * when the compositor says so */
LRG_AVAILABLE_IN_ALL
LrgInputMethod *     _lrg_input_method_new_for_display     (gpointer display,
                                                            gpointer surface);

LRG_AVAILABLE_IN_ALL
LrgClipboardReader * _lrg_clipboard_reader_new_for_display (gpointer display);

#ifdef LRG_HAS_WAYLAND_INPUT
/* The window's connection and surface; NULL when it is not on Wayland */
G_GNUC_INTERNAL
gpointer _lrg_wayland_window_display (void);

G_GNUC_INTERNAL
gpointer _lrg_wayland_window_surface (void);

/* The text the window library itself put on the clipboard, as long as nobody
 * put something else there; NULL otherwise */
G_GNUC_INTERNAL
const gchar * _lrg_wayland_own_text (void);
#endif

G_END_DECLS
