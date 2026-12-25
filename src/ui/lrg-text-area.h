/* lrg-text-area.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgTextArea: multi-line entry and read-only text in proportional fonts.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "lrg-text-layout.h"
#include "lrg-widget.h"

G_BEGIN_DECLS

#define LRG_TYPE_TEXT_AREA (lrg_text_area_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgTextArea, lrg_text_area, LRG, TEXT_AREA, LrgWidget)

LRG_AVAILABLE_IN_ALL
LrgTextArea *   lrg_text_area_new             (void);

LRG_AVAILABLE_IN_ALL
LrgTextLayout * lrg_text_area_get_layout      (LrgTextArea *self);

LRG_AVAILABLE_IN_ALL
void            lrg_text_area_layout_changed  (LrgTextArea *self);

LRG_AVAILABLE_IN_ALL
const gchar *   lrg_text_area_get_text        (LrgTextArea *self);

LRG_AVAILABLE_IN_ALL
void            lrg_text_area_set_text        (LrgTextArea *self,
                                               const gchar *text);

LRG_AVAILABLE_IN_ALL
void            lrg_text_area_insert          (LrgTextArea *self,
                                               const gchar *text);

LRG_AVAILABLE_IN_ALL
void            lrg_text_area_replace_range   (LrgTextArea *self,
                                               gsize        start,
                                               gsize        end,
                                               const gchar *text);

LRG_AVAILABLE_IN_ALL
gsize           lrg_text_area_get_cursor      (LrgTextArea *self);

LRG_AVAILABLE_IN_ALL
void            lrg_text_area_set_cursor      (LrgTextArea *self,
                                               gsize        index);

LRG_AVAILABLE_IN_ALL
gboolean        lrg_text_area_get_selection   (LrgTextArea *self,
                                               gsize       *start,
                                               gsize       *end);

LRG_AVAILABLE_IN_ALL
void            lrg_text_area_select          (LrgTextArea *self,
                                               gsize        start,
                                               gsize        end);

LRG_AVAILABLE_IN_ALL
gchar *         lrg_text_area_get_selected_text (LrgTextArea *self);

LRG_AVAILABLE_IN_ALL
gboolean        lrg_text_area_copy            (LrgTextArea *self);

LRG_AVAILABLE_IN_ALL
gboolean        lrg_text_area_cut             (LrgTextArea *self);

LRG_AVAILABLE_IN_ALL
gboolean        lrg_text_area_paste           (LrgTextArea *self);

LRG_AVAILABLE_IN_ALL
gboolean        lrg_text_area_undo            (LrgTextArea *self);

LRG_AVAILABLE_IN_ALL
gboolean        lrg_text_area_redo            (LrgTextArea *self);

LRG_AVAILABLE_IN_ALL
const gchar *   lrg_text_area_get_placeholder (LrgTextArea *self);

LRG_AVAILABLE_IN_ALL
void            lrg_text_area_set_placeholder (LrgTextArea *self,
                                               const gchar *placeholder);

LRG_AVAILABLE_IN_ALL
gboolean        lrg_text_area_get_editable    (LrgTextArea *self);

LRG_AVAILABLE_IN_ALL
void            lrg_text_area_set_editable    (LrgTextArea *self,
                                               gboolean     editable);

LRG_AVAILABLE_IN_ALL
gboolean        lrg_text_area_get_submit_on_enter (LrgTextArea *self);

LRG_AVAILABLE_IN_ALL
void            lrg_text_area_set_submit_on_enter (LrgTextArea *self,
                                                   gboolean     submit);

LRG_AVAILABLE_IN_ALL
gfloat          lrg_text_area_get_max_height  (LrgTextArea *self);

LRG_AVAILABLE_IN_ALL
void            lrg_text_area_set_max_height  (LrgTextArea *self,
                                               gfloat       height);

LRG_AVAILABLE_IN_ALL
gfloat          lrg_text_area_get_padding     (LrgTextArea *self);

LRG_AVAILABLE_IN_ALL
void            lrg_text_area_set_padding     (LrgTextArea *self,
                                               gfloat       padding);

LRG_AVAILABLE_IN_ALL
void            lrg_text_area_get_cursor_rect (LrgTextArea *self,
                                               gfloat      *x,
                                               gfloat      *y,
                                               gfloat      *height);

LRG_AVAILABLE_IN_ALL
void            lrg_text_area_set_preedit     (LrgTextArea *self,
                                               const gchar *text,
                                               gint         cursor);

LRG_AVAILABLE_IN_ALL
const gchar *   lrg_text_area_get_preedit     (LrgTextArea *self);

G_END_DECLS
