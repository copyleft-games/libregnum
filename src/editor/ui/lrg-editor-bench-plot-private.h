/* lrg-editor-bench-plot-private.h
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The pictures of the test bench: a chart (curves, points to be dragged, or dots to be
 * chosen) and the little view of a piece.  Both are custom widgets of the editor; private.
 */

#pragma once

#include <glib-object.h>

#include "../../substance/lrg-substance-test.h"
#include "../../ui/lrg-custom-widget.h"
#include "../../ui/lrg-theme.h"

G_BEGIN_DECLS

/* Most materials side by side: more colours than these cannot be told apart by all. */
#define EDITOR_BENCH_MOST (4u)

typedef struct _EditorPlot EditorPlot;
typedef struct _EditorPiece EditorPiece;

typedef enum
{
	EDITOR_PLOT_LINE,          /* a curve */
	EDITOR_PLOT_RINGS,         /* what was measured: rings in the colour of text */
	EDITOR_PLOT_DOTS           /* each a thing of its own, with a name */
} EditorPlotKind;

/* The point @index of the first series was dragged to @x, @y (in the units of the axes);
 * @done when it is let go. */
typedef void (*EditorPlotDrag) (EditorPlot *plot,
                                guint       index,
                                gdouble     x,
                                gdouble     y,
                                gboolean    done,
                                gpointer    user_data);
/* A dot was chosen: @name */
typedef void (*EditorPlotPick) (EditorPlot  *plot,
                                const gchar *name,
                                gpointer     user_data);

/* the colour of the material at place @slot, by the theme's lightness */
G_GNUC_INTERNAL void         editor_bench_color       (LrgTheme *theme, guint slot, GrlColor *out);

/* The text sizes of the bench: what a test says, and what stands beside it.  Captions,
 * which the rest of the editor has, are too small for sentences. */
G_GNUC_INTERNAL gfloat       editor_bench_text_size   (LrgTheme *theme, gboolean large);
/* a colour of the theme, moved towards the text until it is told from the ground: 4.5 for
 * words, 3 for lines (WCAG 2.2, level AA) */
G_GNUC_INTERNAL void         editor_bench_ink         (LrgTheme *theme, LrgThemeColor role, GrlColor *out);
G_GNUC_INTERNAL gdouble      editor_bench_contrast    (const GrlColor *a, const GrlColor *b);

/* ---- a chart ---- */

/* Its widget is made with it and holds it; add it to a box. */
G_GNUC_INTERNAL EditorPlot * editor_plot_new          (const gchar *name);
G_GNUC_INTERNAL LrgWidget *  editor_plot_get_widget   (EditorPlot *self);
G_GNUC_INTERNAL void         editor_plot_clear        (EditorPlot *self, const gchar *empty);
G_GNUC_INTERNAL void         editor_plot_set_axes     (EditorPlot *self, const gchar *x, const gchar *x_unit, gboolean x_log,
                                                       const gchar *y, const gchar *y_unit, gboolean y_log);
/* @slot: its colour, G_MAXUINT for that of muted text; returns its number */
G_GNUC_INTERNAL guint        editor_plot_add_series   (EditorPlot *self, EditorPlotKind kind, const gchar *name, guint slot);
G_GNUC_INTERNAL void         editor_plot_add_point    (EditorPlot *self, guint series, gdouble x, gdouble y, const gchar *name);
G_GNUC_INTERNAL void         editor_plot_add_mark     (EditorPlot *self, guint series, gdouble x, gdouble y, const gchar *text);
/* a word that stands somewhere in the chart */
G_GNUC_INTERNAL void         editor_plot_add_word     (EditorPlot *self, gdouble x, gdouble y, const gchar *text);
/* where the picture beside it is; NaN: nowhere */
G_GNUC_INTERNAL void         editor_plot_set_playhead (EditorPlot *self, gdouble x);
G_GNUC_INTERNAL void         editor_plot_set_drag     (EditorPlot *self, EditorPlotDrag drag, gpointer user_data);
G_GNUC_INTERNAL void         editor_plot_set_pick     (EditorPlot *self, EditorPlotPick pick, gpointer user_data);
/* for tests: where a point is on the screen */
G_GNUC_INTERNAL gboolean     editor_plot_locate       (EditorPlot *self, guint series, guint index, gfloat *x, gfloat *y);

/* ---- a piece ---- */

G_GNUC_INTERNAL EditorPiece * editor_piece_new        (const gchar *name);
G_GNUC_INTERNAL LrgWidget *   editor_piece_get_widget (EditorPiece *self);
/* @test: nullable; @color: of the material; it plays from the beginning when @play */
G_GNUC_INTERNAL void          editor_piece_set_test   (EditorPiece *self, LrgSubstanceTest *test, const GrlColor *color, gboolean play);
/* where it is, along the first curve; NaN without a picture */
G_GNUC_INTERNAL gdouble       editor_piece_get_at     (EditorPiece *self);
G_GNUC_INTERNAL void          editor_piece_play       (EditorPiece *self);
/* what is seen on it: the class of its material ("wood": grain); NULL: nothing */
G_GNUC_INTERNAL void          editor_piece_set_look   (EditorPiece *self, const gchar *class_name);
/* as high as the picture is when it is so wide: more is empty */
G_GNUC_INTERNAL gfloat        editor_piece_get_height (EditorPiece *self, gfloat width);

/* ---- words ---- */

/* breaks @text into lines no wider than @width; how many in @out_lines */
G_GNUC_INTERNAL gchar *      editor_bench_wrap        (GrlFont *font, const gchar *text, gfloat size, gfloat width, guint *out_lines);
/* a text that is broken into lines, as high as it needs */
G_GNUC_INTERNAL LrgWidget *  editor_bench_note_new    (const gchar *name, const gchar *text);
G_GNUC_INTERNAL void         editor_bench_note_set    (LrgWidget *note, const gchar *text, LrgThemeColor role);
/* a sentence that is to be read first */
G_GNUC_INTERNAL void         editor_bench_note_set_large (LrgWidget *note, gboolean large);
G_GNUC_INTERNAL const gchar * editor_bench_note_get   (LrgWidget *note);
G_GNUC_INTERNAL gfloat       editor_bench_note_height (LrgWidget *note, gfloat width);

G_END_DECLS
