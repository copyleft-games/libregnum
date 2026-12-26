/* lrg-editor-bench-plot.c
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The pictures of the test bench.
 *
 * Colours: four that people with any kind of colour-blindness tell apart in this order,
 * one set for light themes and one for dark ones; each curve has its name at its end and a
 * dash of its own besides, so that no colour has to be told at all.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-editor-bench-plot-private.h"
#include "../../lrg-enums.h"
#include "../../paint/lrg-paint-list.h"
#include "../../substance/lrg-substance-bench-private.h"
#include "../../ui/lrg-ui-event.h"

#define NEAR (12.0f)              /* canvas units: a point is meant from here on */

/* ==========================================================================
 * Colours and words
 * ========================================================================== */

gfloat
editor_bench_text_size (LrgTheme *theme,
                        gboolean  large)
{
	const gfloat body = lrg_theme_get_metric (theme, LRG_THEME_METRIC_FONT_SIZE);

	return large ? body : roundf (0.5f * (body + lrg_theme_get_metric (theme, LRG_THEME_METRIC_FONT_SIZE_SMALL)));
}

/* relative luminance (WCAG 2.2) */
static gdouble
luminance (const GrlColor *color)
{
	const guint8 c[3] = { color->r, color->g, color->b };
	gdouble      sum = 0.0;
	guint        i;

	for (i = 0; i < 3; i++)
	{
		const gdouble v = c[i] / 255.0;

		sum += (i == 0 ? 0.2126 : i == 1 ? 0.7152 : 0.0722) * (v <= 0.04045 ? v / 12.92 : pow ((v + 0.055) / 1.055, 2.4));
	}
	return sum;
}

gdouble
editor_bench_contrast (const GrlColor *a,
                       const GrlColor *b)
{
	const gdouble x = luminance (a);
	const gdouble y = luminance (b);

	return (MAX (x, y) + 0.05) / (MIN (x, y) + 0.05);
}

/* @color goes towards the text until both grounds of the bench tell it apart by @least */
static void
make_plain (LrgTheme *theme,
            GrlColor *color,
            gdouble   least)
{
	const GrlColor *panel = lrg_theme_get_color (theme, LRG_THEME_COLOR_PANEL);
	const GrlColor *field = lrg_theme_get_color (theme, LRG_THEME_COLOR_INPUT);
	const GrlColor *text = lrg_theme_get_color (theme, LRG_THEME_COLOR_TEXT);
	const GrlColor  was = *color;
	guint           i;

	for (i = 1; i <= 20 && MIN (editor_bench_contrast (color, panel), editor_bench_contrast (color, field)) < least; i++)
	{
		const gdouble t = i / 20.0;

		color->r = (guint8) (was.r + (text->r - was.r) * t);
		color->g = (guint8) (was.g + (text->g - was.g) * t);
		color->b = (guint8) (was.b + (text->b - was.b) * t);
	}
}

void
editor_bench_ink (LrgTheme      *theme,
                  LrgThemeColor  role,
                  GrlColor      *out)
{
	*out = *lrg_theme_get_color (theme, role);
	make_plain (theme, out, 4.6);
}

void
editor_bench_color (LrgTheme *theme,
                    guint     slot,
                    GrlColor *out)
{
	static const guint8 light[EDITOR_BENCH_MOST][3] = { { 0x25, 0x7d, 0xe0 }, { 0xf4, 0x72, 0x30 }, { 0x00, 0xb8, 0x94 }, { 0xf2, 0xa6, 0x00 } };
	static const guint8 dark[EDITOR_BENCH_MOST][3] = { { 0x33, 0x8c, 0xed }, { 0xe7, 0x66, 0x24 }, { 0x00, 0xa8, 0x88 }, { 0xd2, 0x8e, 0x05 } };
	const GrlColor     *panel = lrg_theme_get_color (theme, LRG_THEME_COLOR_PANEL);
	const gboolean      is_light = panel->r + panel->g + panel->b > 3 * 128;

	if (slot >= EDITOR_BENCH_MOST)
	{
		editor_bench_ink (theme, LRG_THEME_COLOR_TEXT_MUTED, out);
		return;
	}
	out->r = is_light ? light[slot][0] : dark[slot][0];
	out->g = is_light ? light[slot][1] : dark[slot][1];
	out->b = is_light ? light[slot][2] : dark[slot][2];
	out->a = 255;
	make_plain (theme, out, 3.0);
}

gchar *
editor_bench_wrap (GrlFont     *font,
                   const gchar *text,
                   gfloat       size,
                   gfloat       width,
                   guint       *out_lines)
{
	g_auto(GStrv)      parts = g_strsplit (text, "\n", -1);
	GString           *all = g_string_new (NULL);
	g_autoptr(GString) line = g_string_new (NULL);
	guint              i;
	guint              k;

	*out_lines = 0;
	for (i = 0; parts[i] != NULL; i++)
	{
		g_auto(GStrv) words = g_strsplit (parts[i], " ", -1);

		g_string_truncate (line, 0);
		for (k = 0; words[k] != NULL; k++)
		{
			const gsize before = line->len;
			gfloat      w = 0.0f;

			g_string_append_printf (line, "%s%s", before > 0 ? " " : "", words[k]);
			lrg_paint_measure_text (font, line->str, size, 0.0f, &w, NULL);
			if (w <= width || before == 0)
				continue;
			g_string_append_len (all, line->str, (gssize) before);
			g_string_append_c (all, '\n');
			g_string_assign (line, words[k]);
			(*out_lines)++;
		}
		g_string_append (all, line->str);
		if (parts[i + 1] != NULL)
			g_string_append_c (all, '\n');
		(*out_lines)++;
	}
	return g_string_free (all, FALSE);
}

#define NOTE "bench-note"

typedef struct
{
	gchar        *text;
	LrgThemeColor role;
	gboolean      large;
	/* the last answers to "how high when so wide", for the editor asks in each frame */
	struct
	{
		gfloat width;
		gfloat size;
		GrlFont *font;         /* only compared */
		gfloat height;
	} known[2];
	guint         next;
	/* its lines as they were painted last */
	gchar       **lines;
	gfloat        broken_for[2];   /* width, text size */
	GrlFont      *broken_font;
} Note;

static void
note_free (gpointer data)
{
	g_free (((Note *) data)->text);
	g_strfreev (((Note *) data)->lines);
	g_free (data);
}

static gfloat
line_height (LrgTheme *theme,
             gboolean  large)
{
	return roundf (editor_bench_text_size (theme, large) * 1.35f);
}

gfloat
editor_bench_note_height (LrgWidget *note,
                          gfloat     width)
{
	Note        *self = g_object_get_data (G_OBJECT (note), NOTE);
	LrgTheme    *theme = lrg_widget_get_theme (note);
	const gfloat size = self != NULL ? editor_bench_text_size (theme, self->large) : 0.0f;
	guint        n = 0;
	guint        i;

	if (self == NULL || *self->text == '\0')
		return 0.0f;
	for (i = 0; i < G_N_ELEMENTS (self->known); i++)
		if (self->known[i].width == width && self->known[i].size == size && self->known[i].font == lrg_theme_get_ui_font (theme))
			return self->known[i].height;
	g_free (editor_bench_wrap (lrg_theme_get_ui_font (theme), self->text, editor_bench_text_size (theme, self->large), MAX (width - 4.0f, 40.0f), &n));
	i = self->next++ % G_N_ELEMENTS (self->known);
	self->known[i].width = width;
	self->known[i].size = size;
	self->known[i].font = lrg_theme_get_ui_font (theme);
	self->known[i].height = (gfloat) n * line_height (theme, self->large) + 2.0f;
	return self->known[i].height;
}

static void
note_measure (LrgCustomWidget     *widget,
              gfloat               avail_width,
              gfloat               avail_height,
              LrgCustomWidgetSize *size,
              gpointer             user_data)
{
	size->width = 120.0f;
	size->height = editor_bench_note_height (LRG_WIDGET (widget), avail_width > 60.0f ? avail_width : 400.0f);
}

static void
note_paint (LrgCustomWidget *widget,
            LrgPaintList    *list,
            gfloat           x,
            gfloat           y,
            gfloat           width,
            gfloat           height,
            gpointer         user_data)
{
	Note             *self = user_data;
	LrgTheme         *theme = lrg_widget_get_theme (LRG_WIDGET (widget));
	const gfloat      fs = editor_bench_text_size (theme, self->large);
	GrlColor          ink;
	guint             i;

	if (self->lines == NULL || self->broken_for[0] != width || self->broken_for[1] != fs || self->broken_font != lrg_theme_get_ui_font (theme))
	{
		guint             n;
		g_autofree gchar *broken = editor_bench_wrap (lrg_theme_get_ui_font (theme), self->text, fs, MAX (width - 4.0f, 40.0f), &n);

		g_strfreev (self->lines);
		self->lines = g_strsplit (broken, "\n", -1);
		self->broken_for[0] = width;
		self->broken_for[1] = fs;
		self->broken_font = lrg_theme_get_ui_font (theme);
	}
	editor_bench_ink (theme, self->role, &ink);
	lrg_paint_list_push_clip (list, x, y, width, height);
	for (i = 0; self->lines[i] != NULL; i++)
		lrg_paint_list_text (list, lrg_theme_get_ui_font (theme), self->lines[i], x + 2.0f, roundf (y + 1.0f + (gfloat) i * line_height (theme, self->large)), fs, 0.0f,
		                     &ink);
	lrg_paint_list_pop_clip (list);
}

LrgWidget *
editor_bench_note_new (const gchar *name,
                       const gchar *text)
{
	static const LrgCustomWidgetFuncs funcs = { note_measure, note_paint, NULL, NULL, { NULL } };
	LrgWidget                        *widget = LRG_WIDGET (lrg_custom_widget_new ());
	Note                             *self = g_new0 (Note, 1);

	self->text = g_strdup (text != NULL ? text : "");
	self->role = LRG_THEME_COLOR_TEXT_MUTED;
	g_object_set_data_full (G_OBJECT (widget), NOTE, self, note_free);
	lrg_widget_set_name (widget, name);
	lrg_custom_widget_set_funcs (LRG_CUSTOM_WIDGET (widget), &funcs, self, NULL);
	return widget;
}

void
editor_bench_note_set (LrgWidget     *note,
                       const gchar   *text,
                       LrgThemeColor  role)
{
	Note *self = g_object_get_data (G_OBJECT (note), NOTE);

	g_return_if_fail (self != NULL);
	if (g_strcmp0 (self->text, text) == 0 && self->role == role)
		return;
	g_set_str (&self->text, text != NULL ? text : "");
	self->role = role;
	memset (self->known, 0, sizeof self->known);
	g_clear_pointer (&self->lines, g_strfreev);
	/* for whoever looks from outside: tests, and what reads the screen aloud one day */
	g_object_set_data (G_OBJECT (note), "bench-words", self->text);
	lrg_widget_queue_layout (note);
}

void
editor_bench_note_set_large (LrgWidget *note,
                             gboolean   large)
{
	Note *self = g_object_get_data (G_OBJECT (note), NOTE);

	g_return_if_fail (self != NULL);
	self->large = large;
	lrg_widget_queue_layout (note);
}

const gchar *
editor_bench_note_get (LrgWidget *note)
{
	const Note *self = g_object_get_data (G_OBJECT (note), NOTE);

	return self != NULL ? self->text : NULL;
}

/* in light themes a field has the colour of the panel around it: it needs a rim */
static void
paint_ground (LrgPaintList *list,
              LrgTheme     *theme,
              gfloat        x,
              gfloat        y,
              gfloat        width,
              gfloat        height)
{
	const gfloat radius = lrg_theme_get_metric (theme, LRG_THEME_METRIC_CORNER_RADIUS);
	GrlColor     rim = *lrg_theme_get_color (theme, LRG_THEME_COLOR_TEXT_MUTED);

	rim.a = 70;
	lrg_paint_list_rect (list, x, y, width, height, radius, lrg_theme_get_color (theme, LRG_THEME_COLOR_INPUT));
	lrg_paint_list_border (list, x, y, width, height, radius, 1.0f, &rim);
}

/* ==========================================================================
 * A chart
 * ========================================================================== */

typedef struct
{
	gdouble x;
	gdouble y;
	gchar  *name;
} Point;

typedef struct
{
	EditorPlotKind kind;
	gchar         *name;
	guint          slot;
	GArray        *points;         /* Point */
} Series;

typedef struct
{
	guint   series;
	gdouble x;
	gdouble y;
	gchar  *text;
} Mark;

typedef struct
{
	gchar       *name;
	gchar       *unit;             /* as given */
	const gchar *shown;            /* as shown */
	gdouble      factor;
	gdouble      offset;
	gboolean     logs;
	gdouble      low;              /* as shown; of a log axis its logarithm */
	gdouble      high;
	gdouble      step;             /* of its lines */
} Axis;

struct _EditorPlot
{
	LrgWidget      *widget;        /* it owns us */
	GPtrArray      *series;
	GPtrArray      *marks;
	Axis            x;
	Axis            y;
	gchar          *empty;
	gdouble         playhead;
	gboolean        fitted;
	/* where the pointer is, or the keyboard */
	gint            hot_series;
	gint            hot_point;
	gboolean        dragging;
	EditorPlotDrag  drag;
	gpointer        drag_data;
	EditorPlotPick  pick;
	gpointer        pick_data;
	GrlRectangle    area;          /* of the last painting */
};

static void
point_clear (gpointer data)
{
	g_free (((Point *) data)->name);
}

static void
series_free (gpointer data)
{
	Series *self = data;

	g_free (self->name);
	g_array_unref (self->points);
	g_free (self);
}

static void
mark_free (gpointer data)
{
	g_free (((Mark *) data)->text);
	g_free (data);
}

static void
plot_free (gpointer data)
{
	EditorPlot *self = data;

	g_ptr_array_unref (self->series);
	g_ptr_array_unref (self->marks);
	g_free (self->x.name);
	g_free (self->x.unit);
	g_free (self->y.name);
	g_free (self->y.unit);
	g_free (self->empty);
	g_free (self);
}

void
editor_plot_clear (EditorPlot  *self,
                   const gchar *empty)
{
	g_ptr_array_set_size (self->series, 0);
	g_ptr_array_set_size (self->marks, 0);
	g_set_str (&self->empty, empty);
	self->playhead = NAN;
	self->fitted = FALSE;
	if (!self->dragging)
		self->hot_series = self->hot_point = -1;
}

static void
axis_set (Axis        *axis,
          const gchar *name,
          const gchar *unit,
          gboolean     logs)
{
	g_set_str (&axis->name, name);
	g_set_str (&axis->unit, unit != NULL ? unit : "1");
	axis->logs = logs;
}

void
editor_plot_set_axes (EditorPlot  *self,
                      const gchar *x,
                      const gchar *x_unit,
                      gboolean     x_log,
                      const gchar *y,
                      const gchar *y_unit,
                      gboolean     y_log)
{
	axis_set (&self->x, x, x_unit, x_log);
	axis_set (&self->y, y, y_unit, y_log);
	self->fitted = FALSE;
}

guint
editor_plot_add_series (EditorPlot     *self,
                        EditorPlotKind  kind,
                        const gchar    *name,
                        guint           slot)
{
	Series *series = g_new0 (Series, 1);

	series->kind = kind;
	series->name = g_strdup (name);
	series->slot = slot;
	series->points = g_array_new (FALSE, TRUE, sizeof (Point));
	g_array_set_clear_func (series->points, point_clear);
	g_ptr_array_add (self->series, series);
	self->fitted = FALSE;
	return self->series->len - 1;
}

void
editor_plot_add_point (EditorPlot  *self,
                       guint        series,
                       gdouble      x,
                       gdouble      y,
                       const gchar *name)
{
	Point point;

	if (series >= self->series->len || !isfinite (x) || !isfinite (y) || (self->x.logs && x <= 0.0) || (self->y.logs && y <= 0.0))
		return;
	point.x = x;
	point.y = y;
	point.name = g_strdup (name);
	g_array_append_val (((Series *) g_ptr_array_index (self->series, series))->points, point);
	self->fitted = FALSE;
}

void
editor_plot_add_mark (EditorPlot  *self,
                      guint        series,
                      gdouble      x,
                      gdouble      y,
                      const gchar *text)
{
	Mark *mark;

	if (!isfinite (x) || !isfinite (y))
		return;
	mark = g_new0 (Mark, 1);
	mark->series = series;
	mark->x = x;
	mark->y = y;
	mark->text = g_strdup (text);
	g_ptr_array_add (self->marks, mark);
}

void
editor_plot_add_word (EditorPlot  *self,
                      gdouble      x,
                      gdouble      y,
                      const gchar *text)
{
	editor_plot_add_mark (self, G_MAXUINT, x, y, text);
}

void
editor_plot_set_playhead (EditorPlot *self,
                          gdouble     x)
{
	self->playhead = x;
}

void
editor_plot_set_drag (EditorPlot     *self,
                      EditorPlotDrag  drag,
                      gpointer        user_data)
{
	self->drag = drag;
	self->drag_data = user_data;
}

void
editor_plot_set_pick (EditorPlot     *self,
                      EditorPlotPick  pick,
                      gpointer        user_data)
{
	self->pick = pick;
	self->pick_data = user_data;
}

/* ---- its scales ---- */

static gdouble
nice_step (gdouble range,
           gdouble lines)
{
	const gdouble raw = range / MAX (lines, 1.0);
	const gdouble ten = pow (10.0, floor (log10 (raw)));
	const gdouble m = raw / ten;

	return ten * (m <= 1.0 ? 1.0 : m <= 2.0 ? 2.0 : m <= 5.0 ? 5.0 : 10.0);
}

static void
fit_axis (Axis    *axis,
          gdouble  low,
          gdouble  high,
          gdouble  lines)
{
	gdouble room;

	axis->shown = _lrg_substance_axis_unit (axis->unit, MAX (fabs (low), fabs (high)), &axis->factor, &axis->offset);
	if (axis->logs)
	{
		/* a log axis keeps the unit of the registry: its numbers are powers of ten */
		low = log10 (MAX (low, 1e-300));
		high = log10 (MAX (high, 1e-300));
		axis->shown = "";
		axis->factor = 1.0;
		axis->offset = 0.0;
		room = MAX (0.04 * (high - low), 0.08);
		axis->low = low - room;
		axis->high = high + room;
		axis->step = MAX (ceil ((axis->high - axis->low) / MAX (lines, 1.0)), 1.0);
		return;
	}
	low = (low - axis->offset) / axis->factor;
	high = (high - axis->offset) / axis->factor;
	if (low > 0.0 && low < 0.4 * high)
		low = 0.0;
	if (high - low < 1e-9 * MAX (fabs (high), 1e-12))
	{
		low -= 0.5 * MAX (fabs (low), 1.0);
		high += 0.5 * MAX (fabs (high), 1.0);
	}
	axis->step = nice_step (high - low, lines);
	axis->low = floor (low / axis->step + 1e-9) * axis->step;
	axis->high = high + 0.06 * (high - low);
}

static void
fit (EditorPlot *self,
     gfloat      width,
     gfloat      height)
{
	gdouble low[2] = { HUGE_VAL, HUGE_VAL };
	gdouble high[2] = { -HUGE_VAL, -HUGE_VAL };
	guint   i;
	guint   k;

	/* under the hand a scale holds still */
	if (self->dragging)
		return;
	for (i = 0; i < self->series->len; i++)
	{
		const Series *series = g_ptr_array_index (self->series, i);

		for (k = 0; k < series->points->len; k++)
		{
			const Point *p = &g_array_index (series->points, Point, k);

			low[0] = MIN (low[0], p->x);
			high[0] = MAX (high[0], p->x);
			low[1] = MIN (low[1], p->y);
			high[1] = MAX (high[1], p->y);
		}
	}
	self->fitted = low[0] <= high[0];
	if (!self->fitted)
		return;
	fit_axis (&self->x, low[0], high[0], CLAMP (width / 80.0f, 2.0f, 10.0f));
	fit_axis (&self->y, low[1], high[1], CLAMP (height / 34.0f, 2.0f, 8.0f));
}

static gdouble
to_axis (const Axis *axis,
         gdouble     value)
{
	return axis->logs ? log10 (MAX (value, 1e-300)) : (value - axis->offset) / axis->factor;
}

static gdouble
from_axis (const Axis *axis,
           gdouble     at)
{
	return axis->logs ? pow (10.0, at) : at * axis->factor + axis->offset;
}

static void
to_screen (const EditorPlot *self,
           gdouble           x,
           gdouble           y,
           gfloat           *sx,
           gfloat           *sy)
{
	const gdouble u = (to_axis (&self->x, x) - self->x.low) / MAX (self->x.high - self->x.low, 1e-300);
	const gdouble v = (to_axis (&self->y, y) - self->y.low) / MAX (self->y.high - self->y.low, 1e-300);

	*sx = self->area.x + (gfloat) (CLAMP (u, -10.0, 10.0) * self->area.width);
	*sy = self->area.y + (gfloat) ((1.0 - CLAMP (v, -10.0, 10.0)) * self->area.height);
}

gboolean
editor_plot_locate (EditorPlot *self,
                    guint       series,
                    guint       index,
                    gfloat     *x,
                    gfloat     *y)
{
	const Series *s = series < self->series->len ? g_ptr_array_index (self->series, series) : NULL;

	if (s == NULL || index >= s->points->len || !self->fitted || self->area.width <= 1.0f)
		return FALSE;
	to_screen (self, g_array_index (s->points, Point, index).x, g_array_index (s->points, Point, index).y, x, y);
	return TRUE;
}

/* ---- how it looks ---- */

static gchar *
tick_text (const Axis *axis,
           gdouble     at)
{
	gchar buffer[G_ASCII_DTOSTR_BUF_SIZE];

	if (axis->logs)
	{
		/* each with its own unit: from kPa to GPa is far */
		return _lrg_substance_say (pow (10.0, rint (at)), axis->unit);
	}
	if (fabs (at) < 1e-9 * axis->step)
		at = 0.0;
	return g_strdup (g_ascii_formatd (buffer, sizeof buffer, "%.6g", at));
}

static gchar *
axis_text (const Axis *axis)
{
	return *axis->shown != '\0' ? g_strdup_printf ("%s, %s", axis->name, axis->shown) : g_strdup (axis->name);
}

/* a dash of its own for each place: -  - -  - . -  . . . */
static void
draw_dashed (LrgPaintList   *list,
             guint           slot,
             gfloat          x0,
             gfloat          y0,
             gfloat          x1,
             gfloat          y1,
             gfloat          thickness,
             gfloat         *along,
             const GrlColor *color)
{
	static const gfloat dashes[EDITOR_BENCH_MOST][4] = { { 1.0f, 0.0f, 0.0f, 0.0f }, { 9.0f, 5.0f, 9.0f, 5.0f }, { 12.0f, 4.0f, 2.0f, 4.0f }, { 2.5f, 4.5f, 2.5f, 4.5f } };
	const gfloat       *dash = dashes[MIN (slot, EDITOR_BENCH_MOST - 1u)];
	const gfloat        length = hypotf (x1 - x0, y1 - y0);
	const gfloat        round = dash[0] + dash[1] + dash[2] + dash[3];
	gfloat              at = 0.0f;
	guint               guard = 0;

	if (slot == 0 || slot >= EDITOR_BENCH_MOST || length <= 0.0f)
	{
		lrg_paint_list_line (list, x0, y0, x1, y1, thickness, color);
		return;
	}
	while (at < length && guard++ < 2000)
	{
		gfloat phase = fmodf (*along + at, round);
		gfloat left;
		guint  k = 0;

		while (k < 3 && phase >= dash[k])
			phase -= dash[k++];
		left = MIN (MAX (dash[k] - phase, 0.05f), length - at);
		if (k % 2 == 0)
			lrg_paint_list_line (list, x0 + (x1 - x0) * at / length, y0 + (y1 - y0) * at / length, x0 + (x1 - x0) * (at + left) / length,
			                     y0 + (y1 - y0) * (at + left) / length, thickness, color);
		at += left;
	}
	*along += length;
}

typedef struct
{
	gfloat x;
	gfloat y;
	gfloat w;
	gfloat h;
} Box;

/* A text beside a spot, where no other one stands yet; FALSE when there is no room. */
static gboolean
place_label (GArray             *taken,
             const GrlRectangle *area,
             gfloat              x,
             gfloat              y,
             gfloat              w,
             gfloat              h,
             gboolean            must,
             gfloat             *out_x,
             gfloat             *out_y)
{
	const gfloat ways[8][2] = { { 8.0f, -h - 3.0f }, { 8.0f, 3.0f }, { -w - 8.0f, -h - 3.0f }, { -w - 8.0f, 3.0f }, { -0.5f * w, -h - 9.0f }, { -0.5f * w, 9.0f }, { 8.0f, -2.2f * h }, { 8.0f, 1.4f * h } };
	guint        i;
	guint        k;

	for (i = 0; i < 8; i++)
	{
		Box box = { x + ways[i][0], y + ways[i][1], w, h };

		if (box.x < area->x + 1.0f || box.x + w > area->x + area->width - 1.0f || box.y < area->y + 1.0f || box.y + h > area->y + area->height - 1.0f)
			continue;
		for (k = 0; k < taken->len; k++)
		{
			const Box *other = &g_array_index (taken, Box, k);

			if (box.x < other->x + other->w + 3.0f && other->x < box.x + w + 3.0f && box.y < other->y + other->h && other->y < box.y + h)
				break;
		}
		if (k < taken->len)
			continue;
		g_array_append_val (taken, box);
		*out_x = roundf (box.x);
		*out_y = roundf (box.y);
		return TRUE;
	}
	if (must)
	{
		Box box = { CLAMP (x + 8.0f, area->x, MAX (area->x + area->width - w, area->x)), CLAMP (y - h, area->y, MAX (area->y + area->height - h, area->y)), w, h };

		g_array_append_val (taken, box);
		*out_x = roundf (box.x);
		*out_y = roundf (box.y);
	}
	return must;
}

/* text on a plate of the ground's colour, so that lines behind it do not cut it */
static void
draw_label (LrgPaintList *list,
            LrgTheme     *theme,
            const gchar  *text,
            gfloat        x,
            gfloat        y,
            gfloat        w,
            gfloat        h,
            gboolean      strong)
{
	GrlColor     ground = *lrg_theme_get_color (theme, LRG_THEME_COLOR_INPUT);
	const gfloat fs = editor_bench_text_size (theme, FALSE);

	GrlColor     ink;

	editor_bench_ink (theme, strong ? LRG_THEME_COLOR_TEXT : LRG_THEME_COLOR_TEXT_MUTED, &ink);
	ground.a = 244;
	lrg_paint_list_rect (list, x - 2.0f, y - 1.0f, w + 4.0f, h + 2.0f, 3.0f, &ground);
	lrg_paint_list_text (list, lrg_theme_get_ui_font (theme), text, x, y, fs, 0.0f, &ink);
}

static void
paint_grid (EditorPlot   *self,
            LrgPaintList *list,
            LrgTheme     *theme,
            gfloat        fs)
{
	const GrlRectangle *a = &self->area;
	GrlColor            ink;
	const GrlColor     *muted = &ink;
	GrlFont            *font = lrg_theme_get_ui_font (theme);
	GrlColor            line;
	gfloat              last = -1e9f;
	gdouble             at;
	guint               guard;

	editor_bench_ink (theme, LRG_THEME_COLOR_TEXT_MUTED, &ink);
	line = ink;
	line.a = 45;
	guard = 0;
	for (at = ceil (self->x.low / self->x.step - 1e-9) * self->x.step; at <= self->x.high && guard++ < 64; at += self->x.step)
	{
		const gfloat      sx = a->x + (gfloat) ((at - self->x.low) / (self->x.high - self->x.low)) * a->width;
		g_autofree gchar *text = tick_text (&self->x, at);
		gfloat            w = 0.0f;

		lrg_paint_list_line (list, sx, a->y, sx, a->y + a->height, 1.0f, &line);
		lrg_paint_measure_text (font, text, fs, 0.0f, &w, NULL);
		if (sx - 0.5f * w < last + 6.0f || sx + 0.5f * w > a->x + a->width + 10.0f)
			continue;
		lrg_paint_list_text (list, font, text, roundf (sx - 0.5f * w), roundf (a->y + a->height + 4.0f), fs, 0.0f, muted);
		last = sx + 0.5f * w;
	}
	guard = 0;
	for (at = ceil (self->y.low / self->y.step - 1e-9) * self->y.step; at <= self->y.high && guard++ < 64; at += self->y.step)
	{
		const gfloat      sy = a->y + (gfloat) (1.0 - (at - self->y.low) / (self->y.high - self->y.low)) * a->height;
		g_autofree gchar *text = tick_text (&self->y, at);
		gfloat            w = 0.0f;

		lrg_paint_list_line (list, a->x, sy, a->x + a->width, sy, 1.0f, &line);
		lrg_paint_measure_text (font, text, fs, 0.0f, &w, NULL);
		lrg_paint_list_text (list, font, text, roundf (a->x - w - 5.0f), roundf (sy - 0.55f * fs), fs, 0.0f, muted);
	}
}

static void
paint_series (EditorPlot   *self,
              LrgPaintList *list,
              LrgTheme     *theme,
              const Series *series,
              gboolean      editable)
{
	GrlColor color;
	GrlColor ground = *lrg_theme_get_color (theme, LRG_THEME_COLOR_INPUT);
	gfloat   along = 0.0f;
	gfloat   px = 0.0f;
	gfloat   py = 0.0f;
	gfloat   sx;
	gfloat   sy;
	guint    k;

	editor_bench_color (theme, series->slot, &color);
	if (series->kind == EDITOR_PLOT_RINGS)
		color = *lrg_theme_get_color (theme, LRG_THEME_COLOR_TEXT);
	for (k = 0; k < series->points->len; k++)
	{
		const Point *p = &g_array_index (series->points, Point, k);

		to_screen (self, p->x, p->y, &sx, &sy);
		switch (series->kind)
		{
		case EDITOR_PLOT_LINE:
			/* points closer than the eye tells are one */
			if (k > 0 && k + 1 < series->points->len && !editable && hypotf (sx - px, sy - py) < 1.5f)
				continue;
			if (k > 0)
				draw_dashed (list, series->slot, px, py, sx, sy, 2.0f, &along, &color);
			break;
		case EDITOR_PLOT_RINGS:
			if (k == 0 || hypotf (sx - px, sy - py) >= 7.0f)
			{
				lrg_paint_list_circle (list, sx, sy, 4.0f, &color);
				lrg_paint_list_circle (list, sx, sy, 2.5f, &ground);
			}
			else
				continue;
			break;
		case EDITOR_PLOT_DOTS:
		default:
			lrg_paint_list_circle (list, sx, sy, series->slot < EDITOR_BENCH_MOST ? 7.0f : 5.0f, &ground);
			lrg_paint_list_circle (list, sx, sy, series->slot < EDITOR_BENCH_MOST ? 5.5f : 3.5f, &color);
			break;
		}
		px = sx;
		py = sy;
	}
	for (k = 0; editable && k < series->points->len; k++)
	{
		const Point *p = &g_array_index (series->points, Point, k);

		to_screen (self, p->x, p->y, &sx, &sy);
		lrg_paint_list_circle (list, sx, sy, 7.0f, &ground);
		lrg_paint_list_circle (list, sx, sy, 5.5f, &color);
	}
}

static void
plot_paint (LrgCustomWidget *widget,
            LrgPaintList    *list,
            gfloat           x,
            gfloat           y,
            gfloat           width,
            gfloat           height,
            gpointer         user_data)
{
	EditorPlot        *self = user_data;
	LrgTheme          *theme = lrg_widget_get_theme (LRG_WIDGET (widget));
	GrlFont           *font = lrg_theme_get_ui_font (theme);
	const gfloat       fs = editor_bench_text_size (theme, FALSE);
	const GrlColor    *text = lrg_theme_get_color (theme, LRG_THEME_COLOR_TEXT);
	GrlColor           ink;
	const GrlColor    *muted = &ink;
	g_autoptr(GArray)  taken = g_array_new (FALSE, FALSE, sizeof (Box));
	gfloat             left = 0.0f;
	guint              i;

	editor_bench_ink (theme, LRG_THEME_COLOR_TEXT_MUTED, &ink);
	paint_ground (list, theme, x, y, width, height);
	if (width < 90.0f || height < 60.0f)
		return;
	lrg_paint_list_push_clip (list, x, y, width, height);
	fit (self, width - 70.0f, height - 3.2f * fs);
	if (!self->fitted)
	{
		guint             n;
		g_autofree gchar *words = editor_bench_wrap (font, self->empty != NULL ? self->empty : "", fs, width - 24.0f, &n);

		self->area.width = 0.0f;
		lrg_paint_list_text (list, font, words, x + 12.0f, roundf (y + 12.0f), fs, 0.0f, muted);
		lrg_paint_list_pop_clip (list);
		return;
	}
	{
		gdouble at;
		guint   guard = 0;

		for (at = ceil (self->y.low / self->y.step - 1e-9) * self->y.step; at <= self->y.high && guard++ < 64; at += self->y.step)
		{
			g_autofree gchar *number = tick_text (&self->y, at);
			gfloat            w = 0.0f;

			lrg_paint_measure_text (font, number, fs, 0.0f, &w, NULL);
			left = MAX (left, w);
		}
	}
	self->area.x = roundf (x + left + 14.0f);
	self->area.y = roundf (y + fs + 14.0f);
	self->area.width = MAX (x + width - 12.0f - self->area.x, 1.0f);
	self->area.height = MAX (y + height - 2.0f * fs - 14.0f - self->area.y, 1.0f);
	{
		/* what goes up is said above, not on its side */
		g_autofree gchar *up = axis_text (&self->y);
		g_autofree gchar *right = axis_text (&self->x);
		gfloat            w = 0.0f;

		lrg_paint_list_text (list, font, up, x + 8.0f, roundf (y + 6.0f), fs, 0.0f, muted);
		lrg_paint_measure_text (font, right, fs, 0.0f, &w, NULL);
		lrg_paint_list_text (list, font, right, roundf (x + width - 12.0f - w), roundf (y + height - fs - 6.0f), fs, 0.0f, muted);
	}
	paint_grid (self, list, theme, fs);
	lrg_paint_list_push_clip (list, self->area.x - 8.0f, self->area.y - 4.0f, self->area.width + 16.0f, self->area.height + 12.0f);
	if (isfinite (self->playhead) && !self->x.logs)
	{
		GrlColor line = *text;
		gfloat   sx;
		gfloat   sy;

		line.a = 110;
		to_screen (self, self->playhead, 0.0, &sx, &sy);
		lrg_paint_list_line (list, sx, self->area.y, sx, self->area.y + self->area.height, 1.0f, &line);
	}
	for (i = 0; i < self->series->len; i++)
		paint_series (self, list, theme, g_ptr_array_index (self->series, i), self->drag != NULL && i == 0);
	lrg_paint_list_pop_clip (list);

	/* words that stand in the chart, first come first served: chosen dots, the ends of
	 * curves, marks, the rest */
	for (i = 0; i < self->series->len; i++)
	{
		const Series *series = g_ptr_array_index (self->series, i);
		const Point  *p;
		gfloat        w = 0.0f;
		gfloat        h = 0.0f;
		gfloat        sx;
		gfloat        sy;
		gfloat        lx;
		gfloat        ly;
		guint         k;

		if (series->points->len == 0 || (series->kind == EDITOR_PLOT_DOTS && series->slot >= EDITOR_BENCH_MOST) || series->name == NULL || *series->name == '\0')
			continue;
		/* a curve is named where it is highest, at its end when it rises */
		p = &g_array_index (series->points, Point, 0);
		for (k = 1; k < series->points->len; k++)
			if (g_array_index (series->points, Point, k).y >= p->y)
				p = &g_array_index (series->points, Point, k);
		if (series->kind == EDITOR_PLOT_RINGS)
			p = &g_array_index (series->points, Point, series->points->len / 2);
		to_screen (self, p->x, p->y, &sx, &sy);
		lrg_paint_measure_text (font, series->name, fs, 0.0f, &w, &h);
		if (place_label (taken, &self->area, sx, sy, MIN (w + 16.0f, self->area.width), h, TRUE, &lx, &ly))
		{
			GrlColor color;

			editor_bench_color (theme, series->slot, &color);
			if (series->kind == EDITOR_PLOT_RINGS)
				color = *text;
			draw_label (list, theme, series->name, lx + 14.0f, ly, w, h, TRUE);
			lrg_paint_list_circle (list, lx + 5.0f, ly + 0.5f * h, 4.0f, &color);
			if (series->kind == EDITOR_PLOT_RINGS)
				lrg_paint_list_circle (list, lx + 5.0f, ly + 0.5f * h, 2.5f, lrg_theme_get_color (theme, LRG_THEME_COLOR_INPUT));
		}
	}
	for (i = 0; i < self->marks->len; i++)
	{
		const Mark *mark = g_ptr_array_index (self->marks, i);
		guint       k;
		gfloat      w = 0.0f;
		gfloat      h = 0.0f;
		gfloat      sx;
		gfloat      sy;
		gfloat      lx;
		gfloat      ly;

		to_screen (self, mark->x, mark->y, &sx, &sy);
		if (sx < self->area.x - 1.0f || sx > self->area.x + self->area.width + 1.0f || sy < self->area.y - 1.0f || sy > self->area.y + self->area.height + 1.0f)
			continue;
		if (mark->series != G_MAXUINT)
		{
			lrg_paint_list_circle (list, sx, sy, 4.5f, lrg_theme_get_color (theme, LRG_THEME_COLOR_INPUT));
			lrg_paint_list_circle (list, sx, sy, 3.5f, text);
		}
		/* two curves with the same word at the same place need it once */
		for (k = 0; k < i; k++)
		{
			const Mark *other = g_ptr_array_index (self->marks, k);
			gfloat      ox;
			gfloat      oy;

			to_screen (self, other->x, other->y, &ox, &oy);
			if (g_strcmp0 (other->text, mark->text) == 0 && hypotf (ox - sx, oy - sy) < 14.0f)
				break;
		}
		if (k < i)
			continue;
		lrg_paint_measure_text (font, mark->text, fs, 0.0f, &w, &h);
		if (place_label (taken, &self->area, sx, sy, w, h, FALSE, &lx, &ly))
			draw_label (list, theme, mark->text, lx, ly, w, h, FALSE);
	}
	/* what is under the pointer */
	if (self->hot_series >= 0 && self->hot_series < (gint) self->series->len)
	{
		const Series *series = g_ptr_array_index (self->series, self->hot_series);

		if (self->hot_point >= 0 && self->hot_point < (gint) series->points->len)
		{
			const Point      *p = &g_array_index (series->points, Point, self->hot_point);
			g_autofree gchar *a = _lrg_substance_say (p->x, self->x.unit);
			g_autofree gchar *b = _lrg_substance_say (p->y, self->y.unit);
			g_autofree gchar *all = NULL;
			const gchar      *who = p->name != NULL ? p->name : series->name;
			gfloat            w = 0.0f;
			gfloat            h = 0.0f;
			gfloat            sx;
			gfloat            sy;
			gfloat            lx;
			gfloat            ly;

			all = g_strdup_printf ("%s%s%s %s, %s %s", who != NULL ? who : "", who != NULL ? ": " : "", self->x.name, a, self->y.name, b);
			to_screen (self, p->x, p->y, &sx, &sy);
			lrg_paint_list_circle (list, sx, sy, 6.5f, text);
			lrg_paint_list_circle (list, sx, sy, 4.5f, lrg_theme_get_color (theme, LRG_THEME_COLOR_ACCENT));
			lrg_paint_measure_text (font, all, fs, 0.0f, &w, &h);
			lx = CLAMP (sx + 12.0f, x + 4.0f, MAX (x + width - w - 16.0f, x + 4.0f));
			ly = sy - h - 18.0f < y + 2.0f ? sy + 12.0f : sy - h - 18.0f;
			lrg_paint_list_rect (list, roundf (lx), roundf (ly), w + 12.0f, h + 8.0f, 4.0f, lrg_theme_get_color (theme, LRG_THEME_COLOR_TOOLTIP));
			lrg_paint_list_border (list, roundf (lx), roundf (ly), w + 12.0f, h + 8.0f, 4.0f, 1.0f, muted);
			{
				static const GrlColor white = { 0xf5, 0xf5, 0xf5, 0xff };
				const GrlColor       *tip = lrg_theme_get_color (theme, LRG_THEME_COLOR_TOOLTIP);

				lrg_paint_list_text (list, font, all, roundf (lx + 6.0f), roundf (ly + 4.0f), fs, 0.0f, tip->r + tip->g + tip->b < 3 * 128 ? &white : text);
			}
		}
	}
	lrg_paint_list_pop_clip (list);
}

static void
plot_measure (LrgCustomWidget     *widget,
              gfloat               avail_width,
              gfloat               avail_height,
              LrgCustomWidgetSize *size,
              gpointer             user_data)
{
	size->width = 200.0f;
	size->height = 160.0f;
}

/* ---- pointer and keys ---- */

/* the point next to a place on the screen */
static gboolean
find_near (EditorPlot *self,
           gfloat      x,
           gfloat      y,
           gint       *out_series,
           gint       *out_point)
{
	gfloat best = self->drag != NULL || self->pick != NULL ? NEAR : 40.0f;
	guint  i;
	guint  k;

	*out_series = *out_point = -1;
	if (!self->fitted || self->area.width <= 1.0f)
		return FALSE;
	for (i = 0; i < (self->drag != NULL ? MIN (self->series->len, 1u) : self->series->len); i++)
	{
		const Series *series = g_ptr_array_index (self->series, i);

		for (k = 0; k < series->points->len; k++)
		{
			const Point *p = &g_array_index (series->points, Point, k);
			gfloat       sx;
			gfloat       sy;
			gfloat       far;

			to_screen (self, p->x, p->y, &sx, &sy);
			far = hypotf (sx - x, sy - y);
			if (far < best)
			{
				best = far;
				*out_series = (gint) i;
				*out_point = (gint) k;
			}
		}
	}
	return *out_series >= 0;
}

static void
drag_to (EditorPlot *self,
         gdouble     x,
         gdouble     y,
         gboolean    done)
{
	Series *series = self->series->len > 0 ? g_ptr_array_index (self->series, 0) : NULL;
	Point  *p;

	if (series == NULL || self->hot_point < 0 || self->hot_point >= (gint) series->points->len)
		return;
	/* the order stays: between its neighbours */
	if (self->hot_point > 0)
		x = MAX (x, g_array_index (series->points, Point, self->hot_point - 1).x);
	if (self->hot_point + 1 < (gint) series->points->len)
		x = MIN (x, g_array_index (series->points, Point, self->hot_point + 1).x);
	p = &g_array_index (series->points, Point, self->hot_point);
	p->x = x;
	p->y = y;
	self->drag (self, (guint) self->hot_point, x, y, done, self->drag_data);
}

static void
let_go (EditorPlot *self)
{
	Series *series = self->series->len > 0 ? g_ptr_array_index (self->series, 0) : NULL;

	self->dragging = FALSE;
	if (series != NULL && self->hot_point >= 0 && self->hot_point < (gint) series->points->len)
	{
		const Point p = g_array_index (series->points, Point, self->hot_point);

		self->drag (self, (guint) self->hot_point, p.x, p.y, TRUE, self->drag_data);
	}
}

/* to the next point that way: of a curve the next, of dots the nearest on that side */
static void
walk (EditorPlot *self,
      gint        dx,
      gint        dy)
{
	const Series *series;
	gfloat        x;
	gfloat        y;
	gfloat        best = 1e9f;
	gint          to_series = -1;
	gint          to_point = -1;
	guint         i;
	guint         k;

	if (self->series->len == 0)
		return;
	if (self->hot_series < 0 || self->hot_series >= (gint) self->series->len)
	{
		for (i = 0; i < self->series->len; i++)
			if (((Series *) g_ptr_array_index (self->series, i))->points->len > 0)
			{
				self->hot_series = (gint) i;
				self->hot_point = 0;
				return;
			}
		return;
	}
	series = g_ptr_array_index (self->series, self->hot_series);
	if (series->kind != EDITOR_PLOT_DOTS)
	{
		const gint n = (gint) series->points->len;
		const gint by = self->drag != NULL ? 1 : MAX (n / 40, 1);

		if (dx != 0)
			self->hot_point = CLAMP (self->hot_point + dx * by, 0, n - 1);
		else
		{
			self->hot_series = (self->hot_series + (dy > 0 ? (gint) self->series->len - 1 : 1)) % (gint) self->series->len;
			self->hot_point = MIN (self->hot_point, (gint) ((Series *) g_ptr_array_index (self->series, self->hot_series))->points->len - 1);
		}
		return;
	}
	if (!editor_plot_locate (self, (guint) self->hot_series, (guint) self->hot_point, &x, &y))
		return;
	for (i = 0; i < self->series->len; i++)
		for (k = 0; k < ((Series *) g_ptr_array_index (self->series, i))->points->len; k++)
		{
			gfloat sx;
			gfloat sy;
			gfloat along;
			gfloat off;

			(void) editor_plot_locate (self, i, k, &sx, &sy);
			along = dx != 0 ? (sx - x) * (gfloat) dx : (y - sy) * (gfloat) dy;
			off = dx != 0 ? fabsf (sy - y) : fabsf (sx - x);
			if (along <= 0.5f || along + 2.0f * off >= best)
				continue;
			best = along + 2.0f * off;
			to_series = (gint) i;
			to_point = (gint) k;
		}
	if (to_series >= 0)
	{
		self->hot_series = to_series;
		self->hot_point = to_point;
	}
}

static void
pick_hot (EditorPlot *self)
{
	const Series *series = self->hot_series >= 0 && self->hot_series < (gint) self->series->len ? g_ptr_array_index (self->series, self->hot_series) : NULL;

	if (self->pick != NULL && series != NULL && self->hot_point >= 0 && self->hot_point < (gint) series->points->len)
	{
		g_autofree gchar *name = g_strdup (g_array_index (series->points, Point, self->hot_point).name);

		if (name != NULL)
			self->pick (self, name, self->pick_data);
	}
}

static gboolean
plot_event (LrgCustomWidget  *widget,
            const LrgUIEvent *event,
            gpointer          user_data)
{
	EditorPlot  *self = user_data;
	const gfloat x = lrg_ui_event_get_x (event);
	const gfloat y = lrg_ui_event_get_y (event);
	gint         series;
	gint         point;

	switch (lrg_ui_event_get_event_type (event))
	{
	case LRG_UI_EVENT_MOUSE_MOVE:
		if (self->dragging && self->area.width > 1.0f && self->area.height > 1.0f)
		{
			const gdouble u = CLAMP ((x - self->area.x) / self->area.width, 0.0f, 1.0f);
			const gdouble v = CLAMP (1.0f - (y - self->area.y) / self->area.height, 0.0f, 1.0f);

			drag_to (self, from_axis (&self->x, self->x.low + u * (self->x.high - self->x.low)), from_axis (&self->y, self->y.low + v * (self->y.high - self->y.low)), FALSE);
			return TRUE;
		}
		(void) find_near (self, x, y, &self->hot_series, &self->hot_point);
		return FALSE;
	case LRG_UI_EVENT_POINTER_LEAVE:
		if (!self->dragging)
			self->hot_series = self->hot_point = -1;
		return FALSE;
	case LRG_UI_EVENT_MOUSE_BUTTON_DOWN:
		if (lrg_ui_event_get_button (event) != 0)
			return FALSE;
		if (!find_near (self, x, y, &series, &point))
			return self->drag != NULL || self->pick != NULL;
		self->hot_series = series;
		self->hot_point = point;
		if (self->drag != NULL)
			self->dragging = TRUE;
		else
			pick_hot (self);
		return TRUE;
	case LRG_UI_EVENT_MOUSE_BUTTON_UP:
		if (!self->dragging)
			return FALSE;
		let_go (self);
		return TRUE;
	case LRG_UI_EVENT_FOCUS_OUT:
	case LRG_UI_EVENT_CANCEL:
		if (self->dragging)
			let_go (self);
		return FALSE;
	case LRG_UI_EVENT_ACTIVATE:
		pick_hot (self);
		return self->pick != NULL;
	case LRG_UI_EVENT_KEY_DOWN:
	{
		const gint     key = (gint) lrg_ui_event_get_key (event);
		const gboolean moves = self->drag != NULL && (lrg_ui_event_get_modifiers (event) & LRG_INPUT_MODIFIER_SHIFT) != 0;
		const gint     dx = key == GRL_KEY_LEFT ? -1 : key == GRL_KEY_RIGHT ? 1 : 0;
		const gint     dy = key == GRL_KEY_UP ? 1 : key == GRL_KEY_DOWN ? -1 : 0;

		if (dx == 0 && dy == 0)
			return FALSE;
		/* with Shift the point goes, without it the choice */
		if ((moves || (self->drag != NULL && dy != 0)) && self->hot_point >= 0 && self->fitted)
		{
			const Series *s = g_ptr_array_index (self->series, 0);

			if (self->hot_point < (gint) s->points->len)
			{
				const Point p = g_array_index (s->points, Point, self->hot_point);

				drag_to (self, from_axis (&self->x, to_axis (&self->x, p.x) + dx * 0.02 * (self->x.high - self->x.low)),
				         from_axis (&self->y, to_axis (&self->y, p.y) + dy * 0.02 * (self->y.high - self->y.low)), TRUE);
			}
			return TRUE;
		}
		walk (self, dx, dy);
		return TRUE;
	}
	case LRG_UI_EVENT_NONE:
	default:
		return FALSE;
	}
}

EditorPlot *
editor_plot_new (const gchar *name)
{
	static const LrgCustomWidgetFuncs funcs = { plot_measure, plot_paint, NULL, plot_event, { NULL } };
	EditorPlot                       *self = g_new0 (EditorPlot, 1);

	self->series = g_ptr_array_new_with_free_func (series_free);
	self->marks = g_ptr_array_new_with_free_func (mark_free);
	self->hot_series = self->hot_point = -1;
	self->playhead = NAN;
	self->x.shown = self->y.shown = "";
	self->widget = LRG_WIDGET (lrg_custom_widget_new ());
	lrg_widget_set_name (self->widget, name);
	lrg_widget_set_focusable (self->widget, TRUE);
	lrg_custom_widget_set_funcs (LRG_CUSTOM_WIDGET (self->widget), &funcs, self, plot_free);
	return self;
}

LrgWidget *
editor_plot_get_widget (EditorPlot *self)
{
	return self->widget;
}

/* ==========================================================================
 * A piece
 * ========================================================================== */

#define SECONDS (2.6f)            /* a picture plays that long */

struct _EditorPiece
{
	LrgWidget        *widget;      /* it owns us */
	LrgSubstanceTest *test;
	GrlColor          color;
	gchar            *look;        /* the class of its material; nullable */
	gfloat            time;        /* 0 to SECONDS */
};

static void
piece_free (gpointer data)
{
	EditorPiece *self = data;

	g_clear_object (&self->test);
	g_free (self->look);
	g_free (self);
}

/* ---- what one sees on a material ---- */

/* the same number for the same place each time: nothing flickers */
static gfloat
chance (guint i,
        guint k)
{
	guint h = (i * 73856093u) ^ (k * 19349663u) ^ 0x9e3779b9u;

	h ^= h >> 13;
	h *= 0x5bd1e995u;
	h ^= h >> 15;
	return (gfloat) (h & 0xffffu) / 65535.0f;
}

/* A strip along @p with @half to both sides gets what its class has: grain in wood, shine
 * on metal, streaks of light in glass and ice, grit in stone, threads in cloth, pores in
 * what is soft.  The colour alone tells little, and to some people nothing. */
static void
draw_look (LrgPaintList      *list,
           const gchar       *look,
           const GrlColor    *color,
           const GrlVector2  *p,
           guint              n,
           gfloat             half)
{
	const gboolean dark = color->r + color->g + color->b < 3 * 110;
	GrlColor       light = { 0xff, 0xff, 0xff, 0x60 };
	GrlColor       shade = dark ? (GrlColor) { 0xff, 0xff, 0xff, 0x40 } : (GrlColor) { 0x00, 0x00, 0x00, 0x48 };
	gfloat         length = 0.0f;
	gfloat         along = 0.0f;
	guint          k;
	guint          i;

	if (look == NULL || n < 2 || half < 1.6f)
		return;
	for (k = 0; k + 1 < n; k++)
		length += hypotf (p[k + 1].x - p[k].x, p[k + 1].y - p[k].y);
	if (length < 8.0f)
		return;
	for (k = 0; k + 1 < n; k++)
	{
		const gfloat dx = p[k + 1].x - p[k].x;
		const gfloat dy = p[k + 1].y - p[k].y;
		const gfloat step = hypotf (dx, dy);
		const gfloat ux = dx / MAX (step, 1e-3f);
		const gfloat uy = dy / MAX (step, 1e-3f);

#define AT_X(t, off) (p[k].x + ux * (t) - uy * (off))
#define AT_Y(t, off) (p[k].y + uy * (t) + ux * (off))
		if (step < 0.01f)
			continue;
		if (strcmp (look, "wood") == 0)
		{
			const guint lines = half > 14.0f ? 5 : half > 5.0f ? 3 : 2;

			for (i = 0; i < lines; i++)
			{
				const gfloat off = half * (2.0f * ((gfloat) i + 0.5f + 0.5f * (chance (i, 1) - 0.5f)) / (gfloat) lines - 1.0f);
				const gfloat bow = 0.10f * half;

				lrg_paint_list_line (list, AT_X (0.0f, off + bow * sinf (along * 0.03f + (gfloat) i)), AT_Y (0.0f, off + bow * sinf (along * 0.03f + (gfloat) i)),
				                     AT_X (step, off + bow * sinf ((along + step) * 0.03f + (gfloat) i)), AT_Y (step, off + bow * sinf ((along + step) * 0.03f + (gfloat) i)), 1.0f, &shade);
			}
		}
		else if (strcmp (look, "metal") == 0 || strcmp (look, "plastic") == 0 || strcmp (look, "rubber") == 0 || strcmp (look, "composite") == 0)
		{
			/* light from above: a broad band on metal, a thin one on what is dull */
			const gboolean metal = *look == 'm';
			const gfloat   side = ux >= 0.0f ? -1.0f : 1.0f;

			light.a = metal ? 0x78 : 0x34;
			lrg_paint_list_line (list, AT_X (0.0f, side * 0.45f * half), AT_Y (0.0f, side * 0.45f * half), AT_X (step, side * 0.45f * half), AT_Y (step, side * 0.45f * half),
			                     MAX ((metal ? 0.42f : 0.2f) * half, 1.0f), &light);
		}
		else if (strcmp (look, "glass") == 0 || strcmp (look, "ice") == 0)
		{
			gfloat t;

			/* streaks aslant, in pairs */
			light.a = 0x9c;
			for (t = 14.0f - fmodf (along, 46.0f); t < step; t += 46.0f)
				for (i = 0; i < 2; i++)
				{
					const gfloat a = t + (gfloat) i * 6.0f;

					if (a >= 0.0f && a < step)
						lrg_paint_list_line (list, AT_X (a, 0.7f * half), AT_Y (a, 0.7f * half), AT_X (MIN (a + MIN (half, 16.0f), step), -0.7f * half), AT_Y (MIN (a + MIN (half, 16.0f), step), -0.7f * half),
						                     i == 0 ? 2.0f : 1.0f, &light);
				}
		}
		else if (strcmp (look, "cloth") == 0 || strcmp (look, "fibre") == 0)
		{
			gfloat t;

			shade.a = 0x30;
			for (t = 4.0f - fmodf (along, 4.0f); t < step; t += 4.0f)
				lrg_paint_list_line (list, AT_X (t, -half), AT_Y (t, -half), AT_X (t, half), AT_Y (t, half), 1.0f, &shade);
			for (i = 0; (gfloat) i * 4.0f < 2.0f * half; i++)
				lrg_paint_list_line (list, AT_X (0.0f, (gfloat) i * 4.0f - half), AT_Y (0.0f, (gfloat) i * 4.0f - half), AT_X (step, (gfloat) i * 4.0f - half), AT_Y (step, (gfloat) i * 4.0f - half), 1.0f, &shade);
		}
		else
		{
			/* grit of stone and sand, pores of bread and flesh */
			const gboolean pores = strcmp (look, "food") == 0 || strcmp (look, "tissue") == 0;
			const guint    grains = MIN ((guint) (step * 2.0f * half / (pores ? 60.0f : 34.0f)) + (chance (k, 9) < fmodf (step * 2.0f * half / 34.0f, 1.0f) ? 1u : 0u), 160u);

			for (i = 0; i < grains; i++)
			{
				const gfloat a = step * chance (i, 2 + 7 * k);
				const gfloat b = half * 0.86f * (2.0f * chance (i, 3 + 7 * k) - 1.0f);

				lrg_paint_list_circle (list, AT_X (a, b), AT_Y (a, b), pores ? 1.0f + chance (i, 4) : 0.8f + 0.7f * chance (i, 5), i % 3 == 0 && !pores ? &light : &shade);
			}
		}
#undef AT_X
#undef AT_Y
		along += step;
	}
}

static guint
piece_frame (const EditorPiece *self)
{
	const guint n = self->test != NULL ? lrg_substance_test_get_n_frames (self->test) : 0;

	return n > 0 ? MIN ((guint) (self->time / SECONDS * (gfloat) n), n - 1u) : 0;
}

static GrlColor
mix (const GrlColor *a,
     const GrlColor *b,
     gfloat          share)
{
	GrlColor c;

	c.r = (guint8) ((gfloat) a->r + ((gfloat) b->r - (gfloat) a->r) * share);
	c.g = (guint8) ((gfloat) a->g + ((gfloat) b->g - (gfloat) a->g) * share);
	c.b = (guint8) ((gfloat) a->b + ((gfloat) b->b - (gfloat) a->b) * share);
	c.a = 255;
	return c;
}

static GrlColor
role_color (const EditorPiece *self,
            LrgTheme          *theme,
            LrgSubstanceRole   role,
            gdouble            level)
{
	static const GrlColor hot = { 0xff, 0x8a, 0x20, 0xff };
	static const GrlColor rust = { 0x8a, 0x4a, 0x22, 0xff };
	static const GrlColor water = { 0x2e, 0x7d, 0xd6, 0xff };
	const GrlColor       *ground = lrg_theme_get_color (theme, LRG_THEME_COLOR_INPUT);
	const GrlColor       *text = lrg_theme_get_color (theme, LRG_THEME_COLOR_TEXT);
	GrlColor              c;

	switch (role)
	{
	case LRG_SUBSTANCE_ROLE_OTHER:
		return mix (ground, text, 0.38f);
	case LRG_SUBSTANCE_ROLE_OPEN:
		return *ground;
	case LRG_SUBSTANCE_ROLE_CRACK:
		return self->color.r + self->color.g + self->color.b > 3 * 110 ? (GrlColor) { 0x20, 0x20, 0x24, 0xff } : (GrlColor) { 0xf0, 0xf0, 0xf0, 0xff };
	case LRG_SUBSTANCE_ROLE_WATER:
		c = water;
		c.a = (guint8) (90.0 + 130.0 * CLAMP (level, 0.0, 1.0));
		return c;
	case LRG_SUBSTANCE_ROLE_FORCE:
		return *lrg_theme_get_color (theme, LRG_THEME_COLOR_ACCENT);
	case LRG_SUBSTANCE_ROLE_BEFORE:
		return mix (ground, text, 0.16f);
	case LRG_SUBSTANCE_ROLE_HOT:
		c = hot;
		c.a = (guint8) (40.0 + 200.0 * CLAMP (level, 0.0, 1.0));
		return c;
	case LRG_SUBSTANCE_ROLE_RUST:
		c = mix (&self->color, &rust, (gfloat) CLAMP (level, 0.0, 1.0));
		return c;
	case LRG_SUBSTANCE_ROLE_PIECE:
	default:
		return self->color;
	}
}

static void
piece_paint (LrgCustomWidget *widget,
             LrgPaintList    *list,
             gfloat           x,
             gfloat           y,
             gfloat           width,
             gfloat           height,
             gpointer         user_data)
{
	EditorPiece      *self = user_data;
	LrgTheme         *theme = lrg_widget_get_theme (LRG_WIDGET (widget));
	const GrlColor   *ground = lrg_theme_get_color (theme, LRG_THEME_COLOR_INPUT);
	const GrlColor   *text = lrg_theme_get_color (theme, LRG_THEME_COLOR_TEXT);
	const gfloat      fs = editor_bench_text_size (theme, FALSE);
	const gfloat      pad = 10.0f;
	GrlColor          edge = mix (ground, text, 0.55f);
	LrgSubstancePoint low;
	LrgSubstancePoint high;
	const gchar      *note;
	gfloat            foot;
	gfloat            scale;
	gfloat            ox;
	gfloat            oy;
	guint             frame;
	guint             n;
	guint             i;
	guint             k;

	paint_ground (list, theme, x, y, width, height);
	if (self->test == NULL || !lrg_substance_test_get_bounds (self->test, &low, &high) || width < 40.0f || height < 40.0f)
		return;
	note = lrg_substance_test_get_note (self->test);
	foot = note != NULL && height > 110.0f ? fs + 4.0f : 0.0f;
	scale = (gfloat) MIN ((width - 2.0f * pad) / MAX (high.x - low.x, 1e-9), (height - 2.0f * pad - foot) / MAX (high.y - low.y, 1e-9));
	ox = x + 0.5f * width - scale * (gfloat) (0.5 * (low.x + high.x));
	oy = y + pad + 0.5f * (height - 2.0f * pad - foot) + scale * (gfloat) (0.5 * (low.y + high.y));
	frame = piece_frame (self);
	n = lrg_substance_test_get_frame (self->test, frame, NULL);
	lrg_paint_list_push_clip (list, x, y, width, height);
	for (i = 0; i < n; i++)
	{
		LrgSubstanceRole         role;
		LrgSubstanceForm         form;
		gdouble                  size;
		gdouble                  level;
		guint                    m;
		const LrgSubstancePoint *p = lrg_substance_test_get_shape (self->test, frame, i, &role, &form, &size, &level, &m);
		const GrlColor           color = role_color (self, theme, role, level);

#define SX(q) (ox + scale * (gfloat) (q).x)
#define SY(q) (oy - scale * (gfloat) (q).y)
		switch (form)
		{
		case LRG_SUBSTANCE_FORM_AREA:
			if (m == 4 && p[0].y == p[1].y && p[1].x == p[2].x && p[2].y == p[3].y && p[3].x == p[0].x)
			{
				const gfloat left = MIN (SX (p[0]), SX (p[1]));
				const gfloat top = MIN (SY (p[0]), SY (p[2]));
				const gfloat w = MAX (fabsf (SX (p[1]) - SX (p[0])), 1.5f);
				const gfloat h = MAX (fabsf (SY (p[2]) - SY (p[0])), 1.5f);

				lrg_paint_list_rect (list, left, top, w, h, 0.0f, &color);
				if (role == LRG_SUBSTANCE_ROLE_PIECE)
				{
					/* along its longer side, as a board is sawn */
					const GrlVector2 way[2] = { { w >= h ? left : left + 0.5f * w, w >= h ? top + 0.5f * h : top }, { w >= h ? left + w : left + 0.5f * w, w >= h ? top + 0.5f * h : top + h } };

					lrg_paint_list_push_clip (list, left, top, w, h);
					draw_look (list, self->look, &color, way, 2, 0.5f * MIN (w, h));
					lrg_paint_list_pop_clip (list);
				}
				/* a white plate on a white ground has an edge */
				if (role == LRG_SUBSTANCE_ROLE_PIECE && w > 5.0f && h > 5.0f)
					lrg_paint_list_border (list, left, top, w, h, 0.0f, 1.0f, &edge);
				break;
			}
			for (k = 1; k + 1 < m; k++)
				lrg_paint_list_triangle (list, SX (p[0]), SY (p[0]), SX (p[k]), SY (p[k]), SX (p[k + 1]), SY (p[k + 1]), &color);
			/* over the seams between them */
			for (k = 2; k + 1 < m && color.a == 255; k++)
				lrg_paint_list_line (list, SX (p[0]), SY (p[0]), SX (p[k]), SY (p[k]), 1.0f, &color);
			break;
		case LRG_SUBSTANCE_FORM_LINE:
			for (k = 0; k + 1 < m; k++)
				lrg_paint_list_line (list, SX (p[k]), SY (p[k]), SX (p[k + 1]), SY (p[k + 1]), MAX (scale * (gfloat) size, 1.5f), &color);
			if (role == LRG_SUBSTANCE_ROLE_PIECE && m <= 64)
			{
				GrlVector2 way[64];

				for (k = 0; k < m; k++)
				{
					way[k].x = SX (p[k]);
					way[k].y = SY (p[k]);
				}
				draw_look (list, self->look, &color, way, m, 0.5f * MAX (scale * (gfloat) size, 1.5f));
			}
			/* its rim: a thin line along both sides */
			for (k = 0; role == LRG_SUBSTANCE_ROLE_PIECE && k + 1 < m; k++)
			{
				const gfloat ux = SX (p[k + 1]) - SX (p[k]);
				const gfloat uy = SY (p[k + 1]) - SY (p[k]);
				const gfloat off = 0.5f * MAX (scale * (gfloat) size, 1.5f) / MAX (hypotf (ux, uy), 1e-3f);

				lrg_paint_list_line (list, SX (p[k]) - uy * off, SY (p[k]) + ux * off, SX (p[k + 1]) - uy * off, SY (p[k + 1]) + ux * off, 1.0f, &edge);
				lrg_paint_list_line (list, SX (p[k]) + uy * off, SY (p[k]) - ux * off, SX (p[k + 1]) + uy * off, SY (p[k + 1]) - ux * off, 1.0f, &edge);
			}
			break;
		case LRG_SUBSTANCE_FORM_BALL:
			if (role == LRG_SUBSTANCE_ROLE_PIECE)
				lrg_paint_list_circle (list, SX (p[0]), SY (p[0]), MAX (scale * (gfloat) size, 1.5f) + 1.0f, &edge);
			lrg_paint_list_circle (list, SX (p[0]), SY (p[0]), MAX (scale * (gfloat) size, 1.5f), &color);
			break;
		case LRG_SUBSTANCE_FORM_ARROW:
		default:
			if (m >= 2)
			{
				const gfloat ax = SX (p[0]);
				const gfloat ay = SY (p[0]);
				const gfloat bx = SX (p[1]);
				const gfloat by = SY (p[1]);
				const gfloat far = MAX (hypotf (bx - ax, by - ay), 1e-3f);
				const gfloat head = MIN (MAX (2.2f * scale * (gfloat) size, 7.0f), far);
				const gfloat ux = (bx - ax) / far;
				const gfloat uy = (by - ay) / far;

				if (far > head)
					lrg_paint_list_line (list, ax, ay, bx - ux * head, by - uy * head, MAX (scale * (gfloat) size, 2.0f), &color);
				lrg_paint_list_triangle (list, bx, by, bx - ux * head - uy * 0.6f * head, by - uy * head + ux * 0.6f * head, bx - ux * head + uy * 0.6f * head,
				                         by - uy * head - ux * 0.6f * head, &color);
			}
			break;
		}
#undef SX
#undef SY
	}
	if (self->look != NULL && height >= 80.0f && width >= 7.0f * fs)
	{
		/* a sample of it in the corner: many a piece is drawn no thicker than a line */
		const gfloat     size = roundf (width < 13.0f * fs ? 1.3f * fs : 1.9f * fs);
		const GrlVector2 way[2] = { { x + 8.0f, y + 8.0f + 0.5f * size }, { x + 8.0f + 1.3f * size, y + 8.0f + 0.5f * size } };

		lrg_paint_list_push_clip (list, x + 8.0f, y + 8.0f, 1.3f * size, size);
		lrg_paint_list_rect (list, x + 8.0f, y + 8.0f, 1.3f * size, size, 0.0f, &self->color);
		draw_look (list, self->look, &self->color, way, 2, 0.5f * size);
		lrg_paint_list_pop_clip (list);
		lrg_paint_list_border (list, x + 8.0f, y + 8.0f, 1.3f * size, size, 0.0f, 1.0f, &edge);
	}
	if (foot > 0.0f)
	{
		gfloat   w = 0.0f;
		GrlColor ink;

		editor_bench_ink (theme, LRG_THEME_COLOR_TEXT_MUTED, &ink);

		lrg_paint_measure_text (lrg_theme_get_ui_font (theme), note, fs, 0.0f, &w, NULL);
		if (w <= width - 12.0f)
			lrg_paint_list_text (list, lrg_theme_get_ui_font (theme), note, roundf (x + 0.5f * (width - w)), roundf (y + height - fs - 6.0f), fs, 0.0f,
			                     &ink);
	}
	lrg_paint_list_pop_clip (list);
}

static gboolean
piece_step (LrgCustomWidget *widget,
            gfloat           delta_time,
            gpointer         user_data)
{
	EditorPiece *self = user_data;

	if (self->test == NULL || self->time >= SECONDS)
		return FALSE;
	if (delta_time > 0.0f && isfinite (delta_time))
		self->time = MIN (self->time + MIN (delta_time, 0.1f), SECONDS);
	return self->time < SECONDS;
}

/* a click or Enter plays it again */
static gboolean
piece_event (LrgCustomWidget  *widget,
             const LrgUIEvent *event,
             gpointer          user_data)
{
	EditorPiece *self = user_data;

	if (lrg_ui_event_get_event_type (event) == LRG_UI_EVENT_ACTIVATE ||
	    (lrg_ui_event_get_event_type (event) == LRG_UI_EVENT_MOUSE_BUTTON_DOWN && lrg_ui_event_get_button (event) == 0))
	{
		editor_piece_play (self);
		return TRUE;
	}
	return FALSE;
}

static void
piece_measure (LrgCustomWidget     *widget,
               gfloat               avail_width,
               gfloat               avail_height,
               LrgCustomWidgetSize *size,
               gpointer             user_data)
{
	size->width = 160.0f;
	size->height = 120.0f;
}

EditorPiece *
editor_piece_new (const gchar *name)
{
	static const LrgCustomWidgetFuncs funcs = { piece_measure, piece_paint, piece_step, piece_event, { NULL } };
	EditorPiece                      *self = g_new0 (EditorPiece, 1);

	self->time = SECONDS;
	self->widget = LRG_WIDGET (lrg_custom_widget_new ());
	lrg_widget_set_name (self->widget, name);
	lrg_widget_set_focusable (self->widget, TRUE);
	lrg_custom_widget_set_funcs (LRG_CUSTOM_WIDGET (self->widget), &funcs, self, piece_free);
	return self;
}

LrgWidget *
editor_piece_get_widget (EditorPiece *self)
{
	return self->widget;
}

void
editor_piece_set_test (EditorPiece      *self,
                       LrgSubstanceTest *test,
                       const GrlColor   *color,
                       gboolean          play)
{
	g_set_object (&self->test, test);
	if (color != NULL)
		self->color = *color;
	self->time = play ? 0.0f : SECONDS;
}

void
editor_piece_set_look (EditorPiece *self,
                       const gchar *class_name)
{
	g_set_str (&self->look, class_name);
}

gfloat
editor_piece_get_height (EditorPiece *self,
                         gfloat       width)
{
	LrgSubstancePoint low;
	LrgSubstancePoint high;
	const gfloat      fs = editor_bench_text_size (lrg_widget_get_theme (self->widget), FALSE);

	if (self->test == NULL || !lrg_substance_test_get_bounds (self->test, &low, &high) || !(high.x > low.x))
		return 0.0f;
	return MAX (width - 20.0f, 0.0f) * (gfloat) ((high.y - low.y) / (high.x - low.x)) + 20.0f + (lrg_substance_test_get_note (self->test) != NULL ? fs + 4.0f : 0.0f);
}

gdouble
editor_piece_get_at (EditorPiece *self)
{
	gdouble at = NAN;

	if (self->test != NULL && lrg_substance_test_get_n_frames (self->test) > 0)
		(void) lrg_substance_test_get_frame (self->test, piece_frame (self), &at);
	return at;
}

void
editor_piece_play (EditorPiece *self)
{
	self->time = 0.0f;
	/* so that the canvas steps it from now on */
	lrg_widget_queue_layout (self->widget);
}
