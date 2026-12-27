/* lrg-editor-rows-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Two small widgets that panels are made of: a list of things of the level, which can
 * be clicked, and a text that is broken into lines.
 */

#pragma once

#include "lrg-editor-app.h"
#include "../../paint/lrg-paint-list.h"
#include "../../ui/lrg-theme.h"
#include "../../ui/lrg-widget.h"

G_BEGIN_DECLS

typedef struct
{
	gchar   *text;
	gchar   *value;              /* at the right */
	gchar    guid[64];           /* the node that a click selects, "" for none */
	gfloat   bar;                /* 0 .. 1 behind it, more is too much, < 0 for none */
	GrlColor dot;
	guint    n_lines;            /* of a text that is broken into lines */
	guint    id;                 /* whatever the list is to say of a click */
} EditorRow;

typedef void (*EditorRowClicked) (guint    id,
                                  gpointer user_data);

/* @empty: what it says without rows.  @wraps: long texts take several lines, and no
 * values.  Both return a full reference. */
G_GNUC_INTERNAL LrgWidget * editor_rows_new   (LrgEditorApp *app,
                                               const gchar  *name,
                                               const gchar  *empty,
                                               gboolean      wraps);
/* The rows are made anew between these two. */
G_GNUC_INTERNAL void        editor_rows_begin (LrgWidget    *widget);
G_GNUC_INTERNAL void        editor_rows_end   (LrgWidget    *widget);
/* Good until the next one. */
G_GNUC_INTERNAL EditorRow * editor_rows_add   (LrgWidget    *widget,
                                               const gchar  *text,
                                               const gchar  *guid,
                                               const gchar  *format,
                                               ...) G_GNUC_PRINTF (4, 5);
G_GNUC_INTERNAL guint       editor_rows_count (LrgWidget    *widget);
/* Called after the node of a row that was clicked is selected. */
G_GNUC_INTERNAL void        editor_rows_set_clicked (LrgWidget        *widget,
                                                     EditorRowClicked  clicked,
                                                     gpointer          user_data);

G_GNUC_INTERNAL LrgWidget * editor_note_new   (const gchar  *name,
                                               const gchar  *text);
G_GNUC_INTERNAL void        editor_note_set   (LrgWidget    *widget,
                                               const gchar  *text);

/* Blue, green, yellow, red, for 0 to 1. */
G_GNUC_INTERNAL GrlColor    editor_ramp       (gdouble       t);
/* @taken: the places of those before, 4 numbers each, or NULL; one that would cover
 * them is left out.  Returns whether it was painted. */
G_GNUC_INTERNAL gboolean    editor_paint_reading (LrgPaintList   *list,
                                                  LrgTheme       *theme,
                                                  const gchar    *text,
                                                  const GrlColor *color,
                                                  gfloat          x,
                                                  gfloat          y,
                                                  GArray         *taken);

G_END_DECLS
