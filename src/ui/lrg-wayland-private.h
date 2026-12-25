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

/* Gives a widget its text, some time after it was asked for */
typedef void (*LrgClipboardTextFunc) (GObject     *widget,
                                      const gchar *text);

/* The clipboard's text through the application's reader, for a widget that
 * pastes; FALSE when there is no reader or it knows of no text, and the
 * window library is to be asked instead */
G_GNUC_INTERNAL
gboolean _lrg_clipboard_request_text (GObject              *widget,
                                      LrgClipboardTextFunc  func);

#ifdef LRG_HAS_WAYLAND_INPUT
/* The window's connection and surface; NULL when it is not on Wayland */
G_GNUC_INTERNAL
gpointer _lrg_wayland_window_display (void);

G_GNUC_INTERNAL
gpointer _lrg_wayland_window_surface (void);
#endif

G_END_DECLS
