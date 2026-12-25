/* lrg-clipboard-reader.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgClipboardReader: what is on the clipboard besides text.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <gio/gio.h>
#include "../lrg-version.h"

G_BEGIN_DECLS

#define LRG_TYPE_CLIPBOARD_READER (lrg_clipboard_reader_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgClipboardReader, lrg_clipboard_reader, LRG, CLIPBOARD_READER, GObject)

LRG_AVAILABLE_IN_ALL
LrgClipboardReader * lrg_clipboard_reader_new         (void);

LRG_AVAILABLE_IN_ALL
void                 lrg_clipboard_reader_update      (LrgClipboardReader  *self);

LRG_AVAILABLE_IN_ALL
gboolean             lrg_clipboard_reader_has_type    (LrgClipboardReader  *self,
                                                       const gchar         *mime_type);

LRG_AVAILABLE_IN_ALL
gboolean             lrg_clipboard_reader_get_drag_position (LrgClipboardReader *self,
                                                       gdouble             *x,
                                                       gdouble             *y);

LRG_AVAILABLE_IN_ALL
gboolean             lrg_clipboard_reader_put         (LrgClipboardReader  *self,
                                                       const gchar         *mime_type,
                                                       GBytes              *content);

LRG_AVAILABLE_IN_ALL
void                 lrg_clipboard_reader_read_async  (LrgClipboardReader  *self,
                                                       const gchar         *mime_type,
                                                       gsize                max_bytes,
                                                       GCancellable        *cancellable,
                                                       GAsyncReadyCallback  callback,
                                                       gpointer             user_data);

LRG_AVAILABLE_IN_ALL
GBytes *             lrg_clipboard_reader_read_finish (LrgClipboardReader  *self,
                                                       GAsyncResult        *result,
                                                       GError             **error);

LRG_AVAILABLE_IN_ALL
gboolean             lrg_clipboard_reader_has_text    (LrgClipboardReader  *self);

LRG_AVAILABLE_IN_ALL
void                 lrg_clipboard_reader_read_text_async  (LrgClipboardReader  *self,
                                                       gsize                max_bytes,
                                                       GCancellable        *cancellable,
                                                       GAsyncReadyCallback  callback,
                                                       gpointer             user_data);

LRG_AVAILABLE_IN_ALL
gchar *              lrg_clipboard_reader_read_text_finish (LrgClipboardReader  *self,
                                                       GAsyncResult        *result,
                                                       GError             **error);

G_END_DECLS
