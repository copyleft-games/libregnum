/* lrg-image-document-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include "lrg-image-document.h"

G_BEGIN_DECLS

/* Blends SRC onto DST at (OX, OY).  OPACITY is 0 to 255; for OVER_CLEAR see
 * lrg_image_document_set_blend_over_clear(). */
G_GNUC_INTERNAL
void _lrg_image_composite (guint8       *dst,
                           gint          dst_width,
                           gint          dst_height,
                           const guint8 *src,
                           gint          src_width,
                           gint          src_height,
                           gint          ox,
                           gint          oy,
                           gint          mode,
                           guint         opacity,
                           gboolean      over_clear);

/* An undo and redo stack taken out of a document, so each animation frame
 * keeps its own. */
typedef struct _LrgImageHistory LrgImageHistory;

G_GNUC_INTERNAL
void _lrg_image_history_free (LrgImageHistory *history);

/* Takes the document's history, leaving it empty */
G_GNUC_INTERNAL
LrgImageHistory *_lrg_image_document_steal_history (LrgImageDocument *self);

/* Replaces the document's history; takes HISTORY (NULL: empty) */
G_GNUC_INTERNAL
void _lrg_image_document_take_history (LrgImageDocument *self,
                                       LrgImageHistory  *history);

/* Changes the canvas size alone; layers are left as they are */
G_GNUC_INTERNAL
void _lrg_image_document_set_canvas_size (LrgImageDocument *self,
                                          gint              width,
                                          gint              height);

G_END_DECLS
