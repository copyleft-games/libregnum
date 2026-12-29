/* lrg-editor-rows.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-editor-app-private.h"
#include "lrg-editor-rows-private.h"
#include "../../ui/lrg-custom-widget.h"
#include "../../ui/lrg-ui-event.h"

#define KEY   "lrg-editor-rows"
#define ROW_H (20.0f)

typedef struct
{
	LrgEditorApp *app;           /* weak */
	GArray       *rows;          /* EditorRow */
	gchar        *empty;
	gboolean      wraps;
	guint         before;        /* rows when it was begun */
	EditorRowClicked clicked;
	gpointer         clicked_data;
} Rows;

static void
row_clear (gpointer data)
{
	EditorRow *row = data;

	g_free (row->text);
	g_free (row->value);
}

static void
rows_free (gpointer data)
{
	Rows *self = data;

	g_clear_weak_pointer (&self->app);
	g_array_unref (self->rows);
	g_free (self->empty);
	g_free (self);
}

/* Breaks a text into lines no wider than @width: "\n" goes where a space was. */
static gchar *
wrap (GrlFont     *font,
      const gchar *text,
      gfloat       size,
      gfloat       width,
      guint       *out_lines)
{
	g_auto(GStrv) words = NULL;
	GString      *all = g_string_new (NULL);
	GString      *line = g_string_new (NULL);
	guint         i;

	/* each paragraph by itself */
	if (strchr (text, '\n') != NULL)
	{
		g_auto(GStrv) parts = g_strsplit (text, "\n", -1);

		*out_lines = 0;
		for (i = 0; parts[i] != NULL; i++)
		{
			guint             n;
			g_autofree gchar *one = wrap (font, parts[i], size, width, &n);

			g_string_append_printf (all, "%s%s", i > 0 ? "\n" : "", one);
			*out_lines += n;
		}
		g_string_free (line, TRUE);
		return g_string_free (all, FALSE);
	}
	words = g_strsplit (text, " ", -1);
	*out_lines = 1;
	for (i = 0; words[i] != NULL; i++)
	{
		const gsize before = line->len;
		gfloat      w = 0.0f;
		gfloat      h = 0.0f;

		g_string_append_printf (line, "%s%s", before > 0 ? " " : "", words[i]);
		lrg_paint_measure_text (font, line->str, size, 0.0f, &w, &h);
		if (w <= width || before == 0)
			continue;
		g_string_truncate (line, before);
		g_string_append (all, line->str);
		g_string_append_c (all, '\n');
		g_string_assign (line, words[i]);
		(*out_lines)++;
	}
	g_string_append (all, line->str);
	g_string_free (line, TRUE);
	return g_string_free (all, FALSE);
}

static gfloat
line_height (LrgWidget *widget)
{
	return lrg_theme_get_metric (lrg_widget_get_theme (widget), LRG_THEME_METRIC_FONT_SIZE_SMALL) + 4.0f;
}

/* ==========================================================================
 * The list
 * ========================================================================== */

#define ROW(self, i) (&g_array_index ((self)->rows, EditorRow, (i)))

static gfloat
row_height (Rows      *self,
            LrgWidget *widget,
            guint      i)
{
	return self->wraps ? (gfloat) ROW (self, i)->n_lines * line_height (widget) + 10.0f : ROW_H;
}

static void
rows_measure (LrgCustomWidget     *widget,
              gfloat               avail_width,
              gfloat               avail_height,
              LrgCustomWidgetSize *size,
              gpointer             user_data)
{
	Rows        *self = user_data;
	LrgTheme    *theme = lrg_widget_get_theme (LRG_WIDGET (widget));
	const gfloat width = lrg_widget_get_width (LRG_WIDGET (widget));
	guint        i;

	size->width = 160.0f;
	size->height = self->rows->len == 0 ? ROW_H + 2.0f : 2.0f;
	for (i = 0; i < self->rows->len; i++)
	{
		if (self->wraps && width > 60.0f)
			g_free (wrap (lrg_theme_get_ui_font (theme), ROW (self, i)->text, lrg_theme_get_metric (theme, LRG_THEME_METRIC_FONT_SIZE_SMALL),
			              width - 30.0f, &ROW (self, i)->n_lines));
		size->height += row_height (self, LRG_WIDGET (widget), i);
	}
}

static void
rows_paint (LrgCustomWidget *widget,
            LrgPaintList    *out,
            gfloat           x,
            gfloat           y,
            gfloat           width,
            gfloat           height,
            gpointer         user_data)
{
	Rows              *self = user_data;
	LrgTheme          *theme = lrg_widget_get_theme (LRG_WIDGET (widget));
	LrgEditorSelection *selection = self->app != NULL ? lrg_editor_get_selection (self->app->editor) : NULL;
	LrgNode           *node = selection != NULL ? lrg_editor_selection_get_primary (selection) : NULL;
	const gchar       *guid = node != NULL ? lrg_node_get_guid (node) : NULL;
	const gfloat       fs = lrg_theme_get_metric (theme, LRG_THEME_METRIC_FONT_SIZE_SMALL);
	const gfloat       radius = lrg_theme_get_metric (theme, LRG_THEME_METRIC_CORNER_RADIUS);
	const gfloat       line = line_height (LRG_WIDGET (widget));
	GrlFont           *font = lrg_theme_get_ui_font (theme);
	const GrlColor    *text = lrg_theme_get_color (theme, LRG_THEME_COLOR_TEXT);
	const GrlColor    *muted = lrg_theme_get_color (theme, LRG_THEME_COLOR_TEXT_MUTED);
	GrlColor           track = *lrg_theme_get_color (theme, LRG_THEME_COLOR_TRACK);
	gfloat             ry = y + 1.0f;
	guint              i;

	track.a = (guint8) (track.a / 2);
	lrg_paint_list_rect (out, x, y, width, height, radius, &track);
	if (self->rows->len == 0)
	{
		lrg_paint_list_push_clip (out, x, y, width, height);
		lrg_paint_list_text (out, font, self->empty, x + 10.0f, roundf (y + (ROW_H - fs) * 0.5f), fs, 0.0f, muted);
		lrg_paint_list_pop_clip (out);
		return;
	}
	for (i = 0; i < self->rows->len; i++)
	{
		const EditorRow *row = ROW (self, i);
		const gfloat     h = row_height (self, LRG_WIDGET (widget), i);
		gfloat           vw = 0.0f;
		gfloat           vh = 0.0f;

		if (*row->guid != '\0' && g_strcmp0 (row->guid, guid) == 0)
			lrg_paint_list_rect (out, x + 2.0f, ry, width - 4.0f, h - 1.0f, radius, lrg_theme_get_color (theme, LRG_THEME_COLOR_SELECTION));
		if (row->bar >= 0.0f)
		{
			GrlColor full = *lrg_theme_get_color (theme, row->bar > 1.0f ? LRG_THEME_COLOR_WARNING : LRG_THEME_COLOR_ACCENT);

			full.a = 90;
			lrg_paint_list_rect (out, x + 2.0f, ry + 1.0f, (width - 4.0f) * MIN (row->bar, 1.0f), h - 3.0f, radius, &full);
		}
		lrg_paint_list_circle (out, x + 11.0f, ry + (self->wraps ? 5.0f + 0.5f * line : 0.5f * h), 3.5f, &row->dot);
		if (self->wraps)
		{
			guint             n;
			g_autofree gchar *broken = wrap (font, row->text, fs, width - 30.0f, &n);
			g_auto(GStrv)     lines = g_strsplit (broken, "\n", -1);
			guint             l;

			for (l = 0; lines[l] != NULL; l++)
				lrg_paint_list_text (out, font, lines[l], x + 22.0f, roundf (ry + 5.0f + (gfloat) l * line), fs, 0.0f, text);
		}
		else
		{
			lrg_paint_measure_text (font, row->value, fs, 0.0f, &vw, &vh);
			vw = MIN (vw, 0.75f * width);
			lrg_paint_list_push_clip (out, x + 22.0f, ry, MAX (width - 36.0f - vw, 0.0f), h);
			lrg_paint_list_text (out, font, row->text, x + 22.0f, roundf (ry + (h - fs) * 0.5f - 1.0f), fs, 0.0f, text);
			lrg_paint_list_pop_clip (out);
			lrg_paint_list_push_clip (out, x + width - 8.0f - vw, ry, vw + 2.0f, h);
			lrg_paint_list_text (out, font, row->value, x + width - 8.0f - vw, roundf (ry + (h - fs) * 0.5f - 1.0f), fs, 0.0f, muted);
			lrg_paint_list_pop_clip (out);
		}
		ry += h;
	}
}

static gboolean
rows_event (LrgCustomWidget  *widget,
            const LrgUIEvent *event,
            gpointer          user_data)
{
	Rows   *self = user_data;
	gfloat  y = lrg_widget_get_world_y (LRG_WIDGET (widget)) + 1.0f;
	guint   i;

	if (lrg_ui_event_get_event_type (event) != LRG_UI_EVENT_MOUSE_BUTTON_DOWN || lrg_ui_event_get_button (event) != 0)
		return FALSE;
	for (i = 0; i < self->rows->len; i++)
	{
		LrgNode *node;

		y += row_height (self, LRG_WIDGET (widget), i);
		if (lrg_ui_event_get_y (event) >= y)
			continue;
		node = *ROW (self, i)->guid != '\0' && self->app != NULL ? lrg_editor_find_node (self->app->editor, ROW (self, i)->guid) : NULL;
		if (node != NULL)
			lrg_editor_select (self->app->editor, node, FALSE);
		/* the last, for it may make the rows anew */
		if (self->clicked != NULL)
			self->clicked (ROW (self, i)->id, self->clicked_data);
		return TRUE;
	}
	return FALSE;
}

LrgWidget *
editor_rows_new (LrgEditorApp *app,
                 const gchar  *name,
                 const gchar  *empty,
                 gboolean      wraps)
{
	static const LrgCustomWidgetFuncs funcs = { rows_measure, rows_paint, NULL, rows_event, { NULL } };
	LrgWidget                        *widget = LRG_WIDGET (lrg_custom_widget_new ());
	Rows                             *self = g_new0 (Rows, 1);

	g_set_weak_pointer (&self->app, app);
	self->rows = g_array_new (FALSE, TRUE, sizeof (EditorRow));
	g_array_set_clear_func (self->rows, row_clear);
	self->empty = g_strdup (empty);
	self->wraps = wraps;
	lrg_widget_set_name (widget, name);
	/* the widget frees it, and it is found by the key as long as that */
	g_object_set_data (G_OBJECT (widget), KEY, self);
	lrg_custom_widget_set_funcs (LRG_CUSTOM_WIDGET (widget), &funcs, self, rows_free);
	return widget;
}

static Rows *
rows_of (LrgWidget *widget)
{
	return g_object_get_data (G_OBJECT (widget), KEY);
}

void
editor_rows_begin (LrgWidget *widget)
{
	Rows *self = rows_of (widget);

	self->before = self->rows->len;
	g_array_set_size (self->rows, 0);
}

void
editor_rows_end (LrgWidget *widget)
{
	Rows *self = rows_of (widget);

	/* a list that got longer or shorter needs another place */
	if (self->wraps || self->rows->len != self->before)
		lrg_widget_queue_layout (widget);
}

EditorRow *
editor_rows_add (LrgWidget   *widget,
                 const gchar *text,
                 const gchar *guid,
                 const gchar *format,
                 ...)
{
	Rows      *self = rows_of (widget);
	EditorRow  row;
	va_list    args;

	memset (&row, 0, sizeof row);
	row.text = g_strdup (text);
	row.bar = -1.0f;
	row.n_lines = 1;
	row.dot.r = row.dot.g = row.dot.b = 150;
	row.dot.a = 255;
	g_strlcpy (row.guid, guid != NULL ? guid : "", sizeof row.guid);
	va_start (args, format);
	row.value = g_strdup_vprintf (format, args);
	va_end (args);
	g_array_append_val (self->rows, row);
	return ROW (self, self->rows->len - 1u);
}

void
editor_rows_set_clicked (LrgWidget        *widget,
                         EditorRowClicked  clicked,
                         gpointer          user_data)
{
	Rows *self = rows_of (widget);

	self->clicked = clicked;
	self->clicked_data = user_data;
}

guint
editor_rows_count (LrgWidget *widget)
{
	return rows_of (widget)->rows->len;
}

/* ==========================================================================
 * The note
 * ========================================================================== */

static void
note_measure (LrgCustomWidget     *widget,
              gfloat               avail_width,
              gfloat               avail_height,
              LrgCustomWidgetSize *size,
              gpointer             user_data)
{
	LrgTheme    *theme = lrg_widget_get_theme (LRG_WIDGET (widget));
	const gchar *text = g_object_get_data (G_OBJECT (widget), KEY);
	guint        n = 1;

	if (lrg_widget_get_width (LRG_WIDGET (widget)) > 60.0f)
		g_free (wrap (lrg_theme_get_ui_font (theme), text, lrg_theme_get_metric (theme, LRG_THEME_METRIC_FONT_SIZE_SMALL),
		              lrg_widget_get_width (LRG_WIDGET (widget)) - 4.0f, &n));
	size->width = 160.0f;
	size->height = *text != '\0' ? (gfloat) n * line_height (LRG_WIDGET (widget)) + 2.0f : 0.0f;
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
	LrgTheme         *theme = lrg_widget_get_theme (LRG_WIDGET (widget));
	const gfloat      fs = lrg_theme_get_metric (theme, LRG_THEME_METRIC_FONT_SIZE_SMALL);
	guint             n;
	g_autofree gchar *broken = wrap (lrg_theme_get_ui_font (theme), g_object_get_data (G_OBJECT (widget), KEY), fs, width - 4.0f, &n);
	g_auto(GStrv)     lines = g_strsplit (broken, "\n", -1);
	guint             i;

	for (i = 0; lines[i] != NULL; i++)
		lrg_paint_list_text (list, lrg_theme_get_ui_font (theme), lines[i], x + 2.0f,
		                     roundf (y + 1.0f + (gfloat) i * line_height (LRG_WIDGET (widget))), fs, 0.0f,
		                     lrg_theme_get_color (theme, LRG_THEME_COLOR_TEXT_MUTED));
}

LrgWidget *
editor_note_new (const gchar *name,
                 const gchar *text)
{
	static const LrgCustomWidgetFuncs funcs = { note_measure, note_paint, NULL, NULL, { NULL } };
	LrgWidget                        *widget = LRG_WIDGET (lrg_custom_widget_new ());

	lrg_widget_set_name (widget, name);
	g_object_set_data_full (G_OBJECT (widget), KEY, g_strdup (text), g_free);
	lrg_custom_widget_set_funcs (LRG_CUSTOM_WIDGET (widget), &funcs, NULL, NULL);
	return widget;
}

void
editor_note_set (LrgWidget   *widget,
                 const gchar *text)
{
	if (g_strcmp0 (g_object_get_data (G_OBJECT (widget), KEY), text) == 0)
		return;
	g_object_set_data_full (G_OBJECT (widget), KEY, g_strdup (text), g_free);
	lrg_widget_queue_layout (widget);
}

/* ==========================================================================
 * Readings over a picture
 * ========================================================================== */

/* Blue, green, yellow, red. */
GrlColor
editor_ramp (gdouble t)
{
	static const guint8 stops[4][3] = { { 70, 130, 255 }, { 70, 210, 130 }, { 250, 200, 60 }, { 245, 65, 55 } };
	const gdouble       at = CLAMP (t, 0.0, 1.0) * 3.0;
	const guint         i = MIN ((guint) at, 2u);
	const gdouble       f = at - (gdouble) i;
	GrlColor            c;

	c.r = (guint8) (stops[i][0] + f * (stops[i + 1u][0] - stops[i][0]));
	c.g = (guint8) (stops[i][1] + f * (stops[i + 1u][1] - stops[i][1]));
	c.b = (guint8) (stops[i][2] + f * (stops[i + 1u][2] - stops[i][2]));
	c.a = 255;
	return c;
}

/* @taken: the places of those before, 4 numbers each; one that would cover them is left
 * out.  Returns whether it was painted. */
gboolean
editor_paint_reading (LrgPaintList   *list,
                      LrgTheme       *theme,
                      const gchar    *text,
                      const GrlColor *color,
                      gfloat          x,
                      gfloat          y,
                      GArray         *taken)
{
	GrlFont     *font = lrg_theme_get_ui_font (theme);
	const gfloat fs = lrg_theme_get_metric (theme, LRG_THEME_METRIC_FONT_SIZE_SMALL);
	GrlColor     back = { 0, 0, 0, 190 };
	GrlColor     ink = *color;
	gfloat       w = 0.0f;
	gfloat       h = 0.0f;
	gfloat       place[4];
	guint        i;

	lrg_paint_measure_text (font, text, fs, 0.0f, &w, &h);
	x = roundf (x - 0.5f * w);
	y = roundf (y - fs - 12.0f);
	place[0] = x - 5.0f;
	place[1] = y - 2.0f;
	place[2] = w + 10.0f;
	place[3] = fs + 6.0f;
	for (i = 0; taken != NULL && i < taken->len; i += 4)
	{
		const gfloat *other = &g_array_index (taken, gfloat, i);

		if (place[0] < other[0] + other[2] && other[0] < place[0] + place[2] && place[1] < other[1] + other[3] && other[1] < place[1] + place[3])
			return FALSE;
	}
	if (taken != NULL)
		g_array_append_vals (taken, place, 4);
	/* pure blue is hard to read on black */
	ink.r = (guint8) ((ink.r + 255) / 2);
	ink.g = (guint8) ((ink.g + 255) / 2);
	ink.b = (guint8) ((ink.b + 255) / 2);
	lrg_paint_list_rect (list, place[0], place[1], place[2], place[3], 4.0f, &back);
	lrg_paint_list_text (list, font, text, x, y, fs, 0.0f, &ink);
	return TRUE;
}
