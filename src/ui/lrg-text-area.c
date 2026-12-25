/* lrg-text-area.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgTextArea: multi-line entry and read-only text in proportional fonts.
 *
 * The view over an #LrgTextLayout: caret, selection, clipboard, undo and
 * scrolling. #LrgTextEditor is the code editor (a monospace grid with a
 * gutter, find and syntax); this is for prose: a message being written,
 * or text to read and copy.
 */

#include "config.h"

#include <math.h>
#include <raylib.h>
#include <string.h>

#include "lrg-text-area.h"
#include "lrg-wayland-private.h"
#include "lrg-text-layout-private.h"
#include "lrg-theme.h"
#include "lrg-canvas.h"
#include "lrg-scrollbar-private.h"
#include "../lrg-enums.h"
#include "../core/lrg-platform.h"

#define CARET_WIDTH  (2.0f)
#define BLINK_PERIOD (1.06)
#define UNDO_LIMIT   (200)
#define DOUBLE_CLICK (0.4)

typedef struct
{
	gchar *text;
	gsize  cursor;
	gsize  anchor;
} Step;

struct _LrgTextArea
{
	LrgWidget      parent_instance;

	LrgTextLayout *layout;
	LrgTextLayout *hint;            /* the placeholder */
	LrgTextLayout *composed;        /* the text with the preedit in it, or NULL */
	gchar         *preedit;         /* what an input method is composing */
	gint           preedit_cursor;  /* bytes into it, -1 for no caret */
	gsize          cursor;
	gsize          anchor;          /* the other end of the selection */
	gfloat         goal_x;          /* column kept by Up / Down, < 0 none */
	gboolean       editable;
	gboolean       submit_on_enter;
	gfloat         max_height;
	gfloat         padding;

	GPtrArray     *undo;            /* Step */
	GPtrArray     *redo;
	gboolean       typing;          /* consecutive typing is one step */

	LrgScrollAxis  scroll;
	LrgScrollFx    fx;
	gboolean       follow;          /* bring the caret into view */
	gfloat         last_height;     /* preferred height last reported */

	gdouble        clock;
	gdouble        blink_from;      /* the caret is solid after a move */
	gboolean       selecting;
	gdouble        click_time;
	gfloat         click_x;
	gfloat         click_y;
	guint          clicks;
	gchar         *pressed_link;
};

enum
{
	PROP_0,
	PROP_TEXT,
	PROP_PLACEHOLDER,
	PROP_EDITABLE,
	PROP_SUBMIT_ON_ENTER,
	PROP_MAX_HEIGHT,
	PROP_PADDING,
	N_PROPS
};

enum
{
	SIGNAL_CHANGED,
	SIGNAL_CURSOR_MOVED,
	SIGNAL_SUBMIT,
	SIGNAL_LINK_ACTIVATED,
	N_SIGNALS
};

static GParamSpec *properties[N_PROPS];
static guint       signals[N_SIGNALS];

/* Used without a window (and so without a system clipboard): tests */
static gchar *fallback_clipboard = NULL;

G_DEFINE_FINAL_TYPE (LrgTextArea, lrg_text_area, LRG_TYPE_WIDGET)

/* ==========================================================================
 * Helpers
 * ========================================================================== */

static void
step_free (gpointer data)
{
	Step *s = data;

	g_free (s->text);
	g_free (s);
}

static Step *
step_new (LrgTextArea *self)
{
	Step *s = g_new0 (Step, 1);

	s->text = g_strdup (lrg_text_layout_get_text (self->layout));
	s->cursor = self->cursor;
	s->anchor = self->anchor;
	return s;
}

static gboolean
is_focused (LrgTextArea *self)
{
	return (lrg_widget_get_state_flags (LRG_WIDGET (self)) & LRG_WIDGET_STATE_FOCUSED) != 0;
}

/* shown_layout: what is on screen: the text, or that with the preedit */
static LrgTextLayout *
shown_layout (LrgTextArea *self)
{
	return self->composed != NULL ? self->composed : self->layout;
}

/* shown_caret: where the caret is in shown_layout(); -1 for nowhere */
static gssize
shown_caret (LrgTextArea *self)
{
	if (self->composed == NULL)
		return (gssize) self->cursor;
	return self->preedit_cursor < 0 ? -1 : (gssize) self->cursor + self->preedit_cursor;
}

/* compose: (re)makes the layout with the preedit, underlined */
static void
compose (LrgTextArea *self)
{
	const gchar       *text = lrg_text_layout_get_text (self->layout);
	g_autoptr(GString) all = NULL;

	g_clear_object (&self->composed);
	if (self->preedit == NULL)
		return;
	all = g_string_new_len (text, (gssize) self->cursor);
	g_string_append (all, self->preedit);
	g_string_append (all, text + self->cursor);
	self->composed = lrg_text_layout_new (all->str);
	_lrg_text_layout_copy_look (self->composed, self->layout);
	lrg_text_layout_add_span (self->composed, self->cursor, self->cursor + strlen (self->preedit),
	                          LRG_TEXT_LAYOUT_STYLE_UNDERLINE, NULL, NULL, 1.0f, NULL);
}

/*
 * sync_layout:
 *
 * Gives the layout the widget's width, and the theme's font and size
 * unless the application chose its own.
 */
static void
sync_layout (LrgTextArea *self)
{
	gfloat w = lrg_widget_get_width (LRG_WIDGET (self)) - self->padding * 2.0f;
	gfloat th = 0.0f;

	lrg_text_layout_set_width (self->layout, MAX (1.0f, w));
	lrg_text_layout_set_width (self->hint, MAX (1.0f, w));
	lrg_text_layout_set_font_size (self->hint, lrg_text_layout_get_font_size (self->layout));
	if (self->composed != NULL)
		_lrg_text_layout_copy_look (self->composed, self->layout);
	lrg_text_layout_get_size (shown_layout (self), NULL, &th);
	lrg_scroll_axis_set_extent (&self->scroll, th,
	                            MAX (0.0f, lrg_widget_get_height (LRG_WIDGET (self)) - self->padding * 2.0f));
}

/* wanted_height: the text's height with padding, up to the maximum */
static gfloat
wanted_height (LrgTextArea *self)
{
	gfloat h = 0.0f;

	sync_layout (self);
	lrg_text_layout_get_size (shown_layout (self), NULL, &h);
	h += self->padding * 2.0f;
	return self->max_height > 0.0f ? MIN (h, self->max_height) : h;
}

/* check_height: asks for a layout only when the height really changes */
static void
check_height (LrgTextArea *self)
{
	gfloat h = wanted_height (self);

	if (h != self->last_height)
	{
		self->last_height = h;
		lrg_widget_queue_layout (LRG_WIDGET (self));
	}
}

/* cursor_moved: everything that follows from a new caret position */
static void
cursor_moved (LrgTextArea *self,
              gboolean     keep_goal)
{
	if (!keep_goal)
		self->goal_x = -1.0f;
	self->blink_from = self->clock;
	self->follow = TRUE;
	compose (self);
	g_signal_emit (self, signals[SIGNAL_CURSOR_MOVED], 0);
}

/* remember: records an undo step; typing on joins the step before it */
static void
remember (LrgTextArea *self,
          gboolean     typing)
{
	if (!(typing && self->typing && self->undo->len > 0))
	{
		g_ptr_array_add (self->undo, step_new (self));
		if (self->undo->len > UNDO_LIMIT)
			g_ptr_array_remove_index (self->undo, 0);
	}
	self->typing = typing;
	g_ptr_array_set_size (self->redo, 0);
}

/* text_changed: after the layout's text was replaced */
static void
text_changed (LrgTextArea *self)
{
	check_height (self);
	g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_TEXT]);
	g_signal_emit (self, signals[SIGNAL_CHANGED], 0);
}

/* splice: replaces a byte range; the caret ends up behind the new text */
static void
splice (LrgTextArea *self,
        gsize        start,
        gsize        end,
        const gchar *text)
{
	const gchar      *old = lrg_text_layout_get_text (self->layout);
	g_autoptr(GString) s = g_string_new_len (old, (gssize) start);

	g_string_append (s, text);
	g_string_append (s, old + end);
	lrg_text_layout_set_text (self->layout, s->str);
	self->cursor = self->anchor = start + strlen (text);
	cursor_moved (self, FALSE);
	text_changed (self);
}

/* clean_text: valid UTF-8, newlines as \n, no control characters */
static gchar *
clean_text (const gchar *text)
{
	g_autofree gchar *valid = g_utf8_make_valid (text, -1);
	GString          *out = g_string_new (NULL);
	const gchar      *p;

	for (p = valid; *p != '\0'; p = g_utf8_next_char (p))
	{
		gunichar c = g_utf8_get_char (p);

		if (c == '\r')
		{
			if (p[1] != '\n')
				g_string_append_c (out, '\n');
			continue;
		}
		if (c != '\n' && c != '\t' && g_unichar_iscntrl (c))
			continue;
		g_string_append_unichar (out, c);
	}
	return g_string_free (out, FALSE);
}

/* snap_index: clamps to the text and to a character start */
static gsize
snap_index (LrgTextArea *self,
            gsize        index)
{
	const gchar *text = lrg_text_layout_get_text (self->layout);

	index = MIN (index, strlen (text));
	while (index > 0 && ((guchar) text[index] & 0xC0) == 0x80)
		index--;
	return index;
}

/* move_to: moves the caret; without @extend the selection collapses */
static void
move_to (LrgTextArea *self,
         gsize        index,
         gboolean     extend,
         gboolean     keep_goal)
{
	self->cursor = index;
	if (!extend)
		self->anchor = index;
	self->typing = FALSE;
	cursor_moved (self, keep_goal);
}

/* next_word / previous_word: over spaces, then over one word */
static gsize
next_word (const gchar *text,
           gsize        index)
{
	gsize end = index;

	while (text[index] != '\0' && g_unichar_isspace (g_utf8_get_char (text + index)))
		index = (gsize) (g_utf8_next_char (text + index) - text);
	if (text[index] == '\0')
		return index;
	lrg_text_word_bounds (text, index, NULL, &end);
	return end;
}

static gsize
previous_word (const gchar *text,
               gsize        index)
{
	gsize start = index;

	while (index > 0)
	{
		gsize at = (gsize) (g_utf8_prev_char (text + index) - text);

		if (!g_unichar_isspace (g_utf8_get_char (text + at)))
			break;
		index = at;
	}
	if (index == 0)
		return 0;
	lrg_text_word_bounds (text, (gsize) (g_utf8_prev_char (text + index) - text), &start, NULL);
	return start;
}

/* move_line: up or down by visual lines, keeping the column */
static gboolean
move_line (LrgTextArea *self,
           gint         delta,
           gboolean     extend)
{
	guint  line = lrg_text_layout_get_line_at (self->layout, self->cursor);
	guint  n = lrg_text_layout_get_n_lines (self->layout);
	gfloat y;
	gfloat h;

	if (self->goal_x < 0.0f)
		lrg_text_layout_get_cursor (self->layout, self->cursor, &self->goal_x, NULL, NULL);
	if ((delta < 0 && line == 0) || (delta > 0 && line + 1 >= n))
		return FALSE;
	lrg_text_layout_get_line (self->layout, (guint) ((gint) line + delta), NULL, NULL, &y, &h);
	move_to (self, lrg_text_layout_index_at (self->layout, self->goal_x, y + h * 0.5f), extend, TRUE);
	return TRUE;
}

/* text_point: window coordinates to layout coordinates */
static void
text_point (LrgTextArea *self,
            gfloat      *x,
            gfloat      *y)
{
	*x -= lrg_widget_get_world_x (LRG_WIDGET (self)) + self->padding;
	*y -= lrg_widget_get_world_y (LRG_WIDGET (self)) + self->padding - lrg_scroll_axis_get_value (&self->scroll);
}

static gboolean
delete_selection (LrgTextArea *self)
{
	gsize start;
	gsize end;

	if (!lrg_text_area_get_selection (self, &start, &end))
		return FALSE;
	remember (self, FALSE);
	splice (self, start, end, "");
	return TRUE;
}

/* restore: one step of undo or redo, from one stack onto the other */
static gboolean
restore (LrgTextArea *self,
         GPtrArray   *from,
         GPtrArray   *to)
{
	Step *s;

	if (from->len == 0)
		return FALSE;
	g_ptr_array_add (to, step_new (self));
	s = g_ptr_array_steal_index (from, from->len - 1);
	lrg_text_layout_set_text (self->layout, s->text);
	self->cursor = s->cursor;
	self->anchor = s->anchor;
	self->typing = FALSE;
	step_free (s);
	cursor_moved (self, FALSE);
	text_changed (self);
	return TRUE;
}

/* ==========================================================================
 * Widget
 * ========================================================================== */

static void
lrg_text_area_measure (LrgWidget *widget,
                       gfloat    *width,
                       gfloat    *height)
{
	LrgTextArea *self = LRG_TEXT_AREA (widget);
	gfloat       w = lrg_widget_get_width (widget);

	*width = w > 0.0f ? w : 240.0f;
	*height = self->last_height = wanted_height (self);
}

static void
lrg_text_area_arrange (LrgWidget *widget)
{
	/* A new width may wrap to a new height */
	check_height (LRG_TEXT_AREA (widget));
}

static void
lrg_text_area_style_defaults (LrgWidget      *widget,
                              LrgUIPart       part,
                              LrgWidgetState  state,
                              LrgPartLook    *look)
{
	LrgTextArea *self = LRG_TEXT_AREA (widget);
	LrgTheme    *theme = lrg_widget_get_theme (widget);

	if (lrg_scroll_style_defaults (theme, part, state, look))
		return;
	switch (part)
	{
	case LRG_UI_PART_BOX:
		/* Read-only text has no field around it */
		if (self->editable)
		{
			gboolean focused = (state & LRG_WIDGET_STATE_FOCUSED) != 0;
			gfloat   bw = lrg_theme_get_metric (theme, LRG_THEME_METRIC_BORDER_WIDTH);
			GrlColor glow;

			lrg_part_look_set_background (look, lrg_theme_get_color (theme, LRG_THEME_COLOR_INPUT));
			lrg_part_look_set_border (look, lrg_theme_get_color (theme, focused ? LRG_THEME_COLOR_ACCENT
			                                                                    : LRG_THEME_COLOR_BORDER),
			                          focused ? MAX (bw, 1.5f) : bw);
			lrg_part_look_set_radius (look, lrg_theme_get_metric (theme, LRG_THEME_METRIC_CORNER_RADIUS));
			lrg_paint_color_with_alpha (lrg_theme_get_color (theme, LRG_THEME_COLOR_ACCENT),
			                            focused ? 0.22f : 0.0f, &glow);
			lrg_part_look_set_glow (look, &glow, 6.0f);
		}
		break;

	case LRG_UI_PART_LABEL:
		lrg_part_look_set_foreground (look, lrg_theme_get_color (theme, LRG_THEME_COLOR_TEXT));
		break;

	case LRG_UI_PART_HEADER:
		/* The placeholder */
		lrg_part_look_set_foreground (look, lrg_theme_get_color (theme, LRG_THEME_COLOR_TEXT_MUTED));
		break;

	case LRG_UI_PART_FILL:
		lrg_part_look_set_background (look, lrg_theme_get_color (theme, LRG_THEME_COLOR_SELECTION));
		lrg_part_look_set_radius (look, 3.0f);
		break;

	case LRG_UI_PART_MARK:
		lrg_part_look_set_foreground (look, lrg_theme_get_color (theme, LRG_THEME_COLOR_ACCENT));
		lrg_part_look_set_size (look, CARET_WIDTH);
		break;

	default:
		LRG_WIDGET_CLASS (lrg_text_area_parent_class)->style_defaults (widget, part, state, look);
		break;
	}
}

static gboolean
lrg_text_area_step (LrgWidget *widget,
                    gfloat     delta_time)
{
	LrgTextArea *self = LRG_TEXT_AREA (widget);
	gboolean     moving;

	if (delta_time > 0.0f)
		self->clock += (gdouble) delta_time;
	sync_layout (self);

	/* Bring a caret that moved into view */
	if (self->follow)
	{
		gfloat y;
		gfloat h;

		self->follow = FALSE;
		lrg_text_layout_get_cursor (shown_layout (self), (gsize) MAX (shown_caret (self), (gssize) self->cursor), NULL,
		                            &y, &h);
		if (y < self->scroll.pos.target)
			lrg_scroll_axis_scroll_to (&self->scroll, y, FALSE);
		else if (y + h > self->scroll.pos.target + self->scroll.viewport)
			lrg_scroll_axis_scroll_to (&self->scroll, y + h - self->scroll.viewport, FALSE);
	}
	moving = lrg_scroll_axis_step_snap (&self->scroll, delta_time);
	if (moving)
		lrg_scroll_fx_poke (&self->fx);
	return lrg_scroll_fx_update (&self->fx, FALSE, delta_time) || moving;
}

typedef struct
{
	LrgPaintList   *list;
	gfloat          x;
	gfloat          y;
	const GrlColor *color;
} RectPaint;

static void
paint_selection (gfloat   x,
                 gfloat   y,
                 gfloat   width,
                 gfloat   height,
                 gpointer user_data)
{
	RectPaint *r = user_data;

	lrg_paint_list_rect (r->list, r->x + x, r->y + y, width, height, 3.0f, r->color);
}

static void
lrg_text_area_paint (LrgWidget    *widget,
                     LrgPaintList *list)
{
	LrgTextArea *self = LRG_TEXT_AREA (widget);
	LrgPartLook  box;
	LrgPartLook  look;
	gfloat       wx = lrg_widget_get_world_x (widget);
	gfloat       wy = lrg_widget_get_world_y (widget);
	gfloat       w = lrg_widget_get_width (widget);
	gfloat       h = lrg_widget_get_height (widget);
	gfloat       tx = wx + self->padding;
	gfloat       ty;
	gsize        start;
	gsize        end;

	sync_layout (self);
	ty = wy + self->padding - lrg_scroll_axis_get_value (&self->scroll);
	lrg_widget_resolve_look (widget, LRG_UI_PART_BOX, &box);
	lrg_widget_paint_box (widget, list, &box, wx, wy, w, h);

	lrg_paint_list_push_clip (list, wx, wy + MIN (self->padding, 2.0f), w,
	                          MAX (0.0f, h - MIN (self->padding, 2.0f) * 2.0f));
	if (lrg_text_area_get_selection (self, &start, &end))
	{
		RectPaint r;

		lrg_widget_resolve_look (widget, LRG_UI_PART_FILL, &look);
		r.list = list;
		r.x = tx;
		r.y = ty;
		r.color = &look.background;
		lrg_text_layout_foreach_rect (self->layout, start, end, paint_selection, &r);
	}
	if (lrg_text_layout_get_text (shown_layout (self))[0] == '\0')
	{
		lrg_widget_resolve_look (widget, LRG_UI_PART_HEADER, &look);
		lrg_text_layout_set_max_lines (self->hint, 1);
		lrg_text_layout_paint (self->hint, list, tx, ty, &look.foreground);
	}
	else
	{
		lrg_widget_resolve_look (widget, LRG_UI_PART_LABEL, &look);
		lrg_text_layout_paint (shown_layout (self), list, tx, ty, &look.foreground);
	}

	/* The caret: solid right after a move, then blinking */
	if (self->editable && is_focused (self) && shown_caret (self) >= 0 &&
	    fmod (self->clock - self->blink_from, BLINK_PERIOD) < BLINK_PERIOD * 0.5)
	{
		gfloat cx;
		gfloat cy;
		gfloat ch;

		lrg_widget_resolve_look (widget, LRG_UI_PART_MARK, &look);
		lrg_text_layout_get_cursor (shown_layout (self), (gsize) shown_caret (self), &cx, &cy, &ch);
		lrg_paint_list_rect (list, roundf (tx + cx), ty + cy + ch * 0.12f, MAX (1.0f, look.size), ch * 0.76f,
		                     1.0f, &look.foreground);
	}
	lrg_paint_list_pop_clip (list);
}

/* key_down: returns whether the key was used */
static gboolean
key_down (LrgTextArea       *self,
          GrlKey             key,
          LrgInputModifiers  mods)
{
	const gchar *text = lrg_text_layout_get_text (self->layout);
	gboolean     shift = (mods & LRG_INPUT_MODIFIER_SHIFT) != 0;
	gboolean     ctrl = (mods & LRG_INPUT_MODIFIER_CTRL) != 0;
	gsize        start;
	gsize        end;
	gboolean     selected = lrg_text_area_get_selection (self, &start, &end);

	if (mods & (LRG_INPUT_MODIFIER_ALT | LRG_INPUT_MODIFIER_SUPER))
		return FALSE;

	/* Ctrl+C is the key with the C on it, wherever the layout has it */
	if (ctrl)
		key = lrg_platform_get_layout_key (key);

	sync_layout (self);
	switch (key)
	{
	case GRL_KEY_LEFT:
		if (selected && !shift)
			move_to (self, start, FALSE, FALSE);
		else
			move_to (self, ctrl ? previous_word (text, self->cursor)
			                    : lrg_text_previous_grapheme (text, self->cursor), shift, FALSE);
		return TRUE;

	case GRL_KEY_RIGHT:
		if (selected && !shift)
			move_to (self, end, FALSE, FALSE);
		else
			move_to (self, ctrl ? next_word (text, self->cursor)
			                    : lrg_text_next_grapheme (text, self->cursor), shift, FALSE);
		return TRUE;

	case GRL_KEY_UP:
		return move_line (self, -1, shift);

	case GRL_KEY_DOWN:
		return move_line (self, 1, shift);

	case GRL_KEY_HOME:
	case GRL_KEY_END:
		{
			gsize a = 0;
			gsize b = strlen (text);

			if (!ctrl)
				lrg_text_layout_get_line (self->layout, lrg_text_layout_get_line_at (self->layout, self->cursor),
				                          &a, &b, NULL, NULL);
			move_to (self, key == GRL_KEY_HOME ? a : b, shift, FALSE);
		}
		return TRUE;

	case GRL_KEY_A:
		if (!ctrl)
			return FALSE;
		lrg_text_area_select (self, 0, strlen (text));
		return TRUE;

	case GRL_KEY_C:
		return ctrl && lrg_text_area_copy (self);

	case GRL_KEY_INSERT:
		/* the older keys: Ctrl+Insert copies, Shift+Insert pastes */
		if (ctrl == shift)
			return FALSE;
		if (ctrl)
			return lrg_text_area_copy (self);
		if (!self->editable)
			return FALSE;
		lrg_text_area_paste (self);
		return TRUE;

	default:
		break;
	}

	if (!self->editable)
		return FALSE;
	switch (key)
	{
	case GRL_KEY_ENTER:
	case GRL_KEY_KP_ENTER:
		/* Shift+Enter always breaks the line, Ctrl+Enter always submits */
		if (ctrl || (self->submit_on_enter && !shift))
			g_signal_emit (self, signals[SIGNAL_SUBMIT], 0);
		else
		{
			remember (self, FALSE);
			splice (self, selected ? start : self->cursor, selected ? end : self->cursor, "\n");
		}
		return TRUE;

	case GRL_KEY_BACKSPACE:
	case GRL_KEY_DELETE:
		/* Shift+Delete cuts; with nothing selected it is a Delete */
		if (key == GRL_KEY_DELETE && shift && !ctrl && selected)
			return lrg_text_area_cut (self);
		if (!selected)
		{
			gboolean back = key == GRL_KEY_BACKSPACE;

			start = !back ? self->cursor : ctrl ? previous_word (text, self->cursor)
			                                    : lrg_text_previous_grapheme (text, self->cursor);
			end = back ? self->cursor : ctrl ? next_word (text, self->cursor)
			                                 : lrg_text_next_grapheme (text, self->cursor);
			if (start == end)
				return TRUE;
			remember (self, FALSE);
			splice (self, start, end, "");
			return TRUE;
		}
		delete_selection (self);
		return TRUE;

	case GRL_KEY_X:
		return ctrl && lrg_text_area_cut (self);

	case GRL_KEY_V:
		if (!ctrl)
			return FALSE;
		lrg_text_area_paste (self);
		return TRUE;

	case GRL_KEY_Z:
		if (!ctrl)
			return FALSE;
		if (shift)
			lrg_text_area_redo (self);
		else
			lrg_text_area_undo (self);
		return TRUE;

	case GRL_KEY_Y:
		if (!ctrl)
			return FALSE;
		lrg_text_area_redo (self);
		return TRUE;

	default:
		return FALSE;
	}
}

/* press: caret, word (double click), line (triple) or link */
static void
press (LrgTextArea *self,
       gfloat       x,
       gfloat       y,
       gboolean     shift)
{
	const gchar *text = lrg_text_layout_get_text (self->layout);
	const gchar *link;
	gsize        index;
	gsize        a;
	gsize        b;

	text_point (self, &x, &y);
	index = lrg_text_layout_index_at (self->layout, x, y);
	if (self->clock - self->click_time < DOUBLE_CLICK && fabsf (x - self->click_x) < 4.0f &&
	    fabsf (y - self->click_y) < 4.0f)
		self->clicks = self->clicks % 3 + 1;
	else
		self->clicks = 1;
	self->click_time = self->clock;
	self->click_x = x;
	self->click_y = y;

	g_clear_pointer (&self->pressed_link, g_free);
	link = lrg_text_layout_link_at (self->layout, x, y);
	if (link != NULL && self->clicks == 1)
		self->pressed_link = g_strdup (link);

	if (self->clicks == 2)
	{
		lrg_text_word_bounds (text, index, &a, &b);
		lrg_text_area_select (self, a, b);
	}
	else if (self->clicks == 3)
	{
		const gchar *nl = strchr (text + index, '\n');

		b = nl != NULL ? (gsize) (nl - text) : strlen (text);
		for (a = index; a > 0 && text[a - 1] != '\n'; a--)
			;
		lrg_text_area_select (self, a, b);
	}
	else
		move_to (self, index, shift, FALSE);
	self->selecting = self->clicks == 1;
}

static gboolean
lrg_text_area_handle_event (LrgWidget        *widget,
                            const LrgUIEvent *event)
{
	LrgTextArea *self = LRG_TEXT_AREA (widget);
	gfloat       x = lrg_ui_event_get_x (event);
	gfloat       y = lrg_ui_event_get_y (event);

	if (!lrg_widget_get_enabled (widget))
		return FALSE;

	switch (lrg_ui_event_get_event_type (event))
	{
	case LRG_UI_EVENT_MOUSE_BUTTON_DOWN:
		if (lrg_ui_event_get_button (event) != 0)
			return FALSE;
		sync_layout (self);
		press (self, x, y, (lrg_ui_event_get_modifiers (event) & LRG_INPUT_MODIFIER_SHIFT) != 0);
		return TRUE;

	case LRG_UI_EVENT_MOUSE_MOVE:
		if (!self->selecting)
			return FALSE;
		text_point (self, &x, &y);
		move_to (self, lrg_text_layout_index_at (self->layout, x, y), TRUE, FALSE);
		return TRUE;

	case LRG_UI_EVENT_MOUSE_BUTTON_UP:
		self->selecting = FALSE;
		if (self->pressed_link != NULL)
		{
			g_autofree gchar *link = g_steal_pointer (&self->pressed_link);

			/* A drag that selected something is not a click */
			if (self->cursor == self->anchor)
				g_signal_emit (self, signals[SIGNAL_LINK_ACTIVATED], 0, link);
		}
		return TRUE;

	case LRG_UI_EVENT_SCROLL:
		if (!lrg_scroll_axis_wheel (&self->scroll, -lrg_ui_event_get_scroll_y (event) * LRG_SCROLL_WHEEL_STEP,
		                            lrg_widget_get_motion (widget) != LRG_MOTION_NONE))
			return FALSE;
		lrg_scroll_fx_poke (&self->fx);
		return TRUE;

	case LRG_UI_EVENT_KEY_DOWN:
		return key_down (self, lrg_ui_event_get_key (event), lrg_ui_event_get_modifiers (event));

	case LRG_UI_EVENT_TEXT_INPUT:
		{
			gunichar          c = lrg_ui_event_get_codepoint (event);
			gchar             buf[7];
			gsize             a = self->cursor;
			gsize             b = self->cursor;
			gboolean          selected;

			/* No look at the modifiers: a character that came is text. The
			 * window delivers none for a shortcut, and one made with AltGr,
			 * or typed right before a Ctrl went down, may carry them */
			if (!self->editable || c < 0x20 || c == 0x7F)
				return FALSE;
			buf[g_unichar_to_utf8 (c, buf)] = '\0';
			selected = lrg_text_area_get_selection (self, &a, &b);
			remember (self, !selected && !g_unichar_isspace (c));
			splice (self, a, b, buf);
		}
		return TRUE;

	default:
		return FALSE;
	}
}

/* ==========================================================================
 * GObject
 * ========================================================================== */

static void
lrg_text_area_finalize (GObject *object)
{
	LrgTextArea *self = LRG_TEXT_AREA (object);

	g_clear_object (&self->layout);
	g_clear_object (&self->hint);
	g_clear_pointer (&self->undo, g_ptr_array_unref);
	g_clear_pointer (&self->redo, g_ptr_array_unref);
	g_clear_pointer (&self->pressed_link, g_free);

	g_clear_object (&self->composed);
	g_free (self->preedit);
	G_OBJECT_CLASS (lrg_text_area_parent_class)->finalize (object);
}

static void
lrg_text_area_get_property (GObject    *object,
                            guint       prop_id,
                            GValue     *value,
                            GParamSpec *pspec)
{
	LrgTextArea *self = LRG_TEXT_AREA (object);

	switch (prop_id)
	{
	case PROP_TEXT:
		g_value_set_string (value, lrg_text_area_get_text (self));
		break;
	case PROP_PLACEHOLDER:
		g_value_set_string (value, lrg_text_area_get_placeholder (self));
		break;
	case PROP_EDITABLE:
		g_value_set_boolean (value, self->editable);
		break;
	case PROP_SUBMIT_ON_ENTER:
		g_value_set_boolean (value, self->submit_on_enter);
		break;
	case PROP_MAX_HEIGHT:
		g_value_set_float (value, self->max_height);
		break;
	case PROP_PADDING:
		g_value_set_float (value, self->padding);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_text_area_set_property (GObject      *object,
                            guint         prop_id,
                            const GValue *value,
                            GParamSpec   *pspec)
{
	LrgTextArea *self = LRG_TEXT_AREA (object);

	switch (prop_id)
	{
	case PROP_TEXT:
		lrg_text_area_set_text (self, g_value_get_string (value));
		break;
	case PROP_PLACEHOLDER:
		lrg_text_area_set_placeholder (self, g_value_get_string (value));
		break;
	case PROP_EDITABLE:
		lrg_text_area_set_editable (self, g_value_get_boolean (value));
		break;
	case PROP_SUBMIT_ON_ENTER:
		lrg_text_area_set_submit_on_enter (self, g_value_get_boolean (value));
		break;
	case PROP_MAX_HEIGHT:
		lrg_text_area_set_max_height (self, g_value_get_float (value));
		break;
	case PROP_PADDING:
		lrg_text_area_set_padding (self, g_value_get_float (value));
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_text_area_class_init (LrgTextAreaClass *klass)
{
	GObjectClass   *object_class = G_OBJECT_CLASS (klass);
	LrgWidgetClass *widget_class = LRG_WIDGET_CLASS (klass);

	object_class->finalize = lrg_text_area_finalize;
	object_class->get_property = lrg_text_area_get_property;
	object_class->set_property = lrg_text_area_set_property;

	widget_class->measure = lrg_text_area_measure;
	widget_class->arrange = lrg_text_area_arrange;
	widget_class->paint = lrg_text_area_paint;
	widget_class->step = lrg_text_area_step;
	widget_class->style_defaults = lrg_text_area_style_defaults;
	widget_class->handle_event = lrg_text_area_handle_event;

	/**
	 * LrgTextArea:text:
	 *
	 * The text. Setting it clears the undo history and all spans.
	 */
	properties[PROP_TEXT] =
		g_param_spec_string ("text", "Text", "The text", "",
		                     G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS | G_PARAM_EXPLICIT_NOTIFY);

	/**
	 * LrgTextArea:placeholder:
	 *
	 * Shown while the text is empty.
	 */
	properties[PROP_PLACEHOLDER] =
		g_param_spec_string ("placeholder", "Placeholder", "Shown while empty", "",
		                     G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS | G_PARAM_EXPLICIT_NOTIFY);

	/**
	 * LrgTextArea:editable:
	 *
	 * Whether the user can change the text. Read-only text can still
	 * be selected and copied, and its links followed.
	 */
	properties[PROP_EDITABLE] =
		g_param_spec_boolean ("editable", "Editable", "Whether the text can be changed", TRUE,
		                      G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS | G_PARAM_EXPLICIT_NOTIFY);

	/**
	 * LrgTextArea:submit-on-enter:
	 *
	 * Whether Enter submits. Shift+Enter always starts a new line and
	 * Ctrl+Enter always submits.
	 */
	properties[PROP_SUBMIT_ON_ENTER] =
		g_param_spec_boolean ("submit-on-enter", "Submit on Enter", "Enter submits", FALSE,
		                      G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS | G_PARAM_EXPLICIT_NOTIFY);

	/**
	 * LrgTextArea:max-height:
	 *
	 * The widget grows with its text up to this height, then scrolls;
	 * 0 for no limit.
	 */
	properties[PROP_MAX_HEIGHT] =
		g_param_spec_float ("max-height", "Maximum height", "Height it grows to", 0.0f, G_MAXFLOAT, 0.0f,
		                    G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS | G_PARAM_EXPLICIT_NOTIFY);

	/**
	 * LrgTextArea:padding:
	 *
	 * Room between the edge and the text.
	 */
	properties[PROP_PADDING] =
		g_param_spec_float ("padding", "Padding", "Room around the text", 0.0f, G_MAXFLOAT, 10.0f,
		                    G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS | G_PARAM_EXPLICIT_NOTIFY);

	g_object_class_install_properties (object_class, N_PROPS, properties);

	/**
	 * LrgTextArea::changed:
	 * @self: the text area
	 *
	 * The text changed.
	 */
	signals[SIGNAL_CHANGED] =
		g_signal_new ("changed", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST,
		              0, NULL, NULL, NULL, G_TYPE_NONE, 0);

	/**
	 * LrgTextArea::cursor-moved:
	 * @self: the text area
	 *
	 * The caret or the selection moved.
	 */
	signals[SIGNAL_CURSOR_MOVED] =
		g_signal_new ("cursor-moved", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST,
		              0, NULL, NULL, NULL, G_TYPE_NONE, 0);

	/**
	 * LrgTextArea::submit:
	 * @self: the text area
	 *
	 * Enter with #LrgTextArea:submit-on-enter, or Ctrl+Enter.
	 */
	signals[SIGNAL_SUBMIT] =
		g_signal_new ("submit", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST,
		              0, NULL, NULL, NULL, G_TYPE_NONE, 0);

	/**
	 * LrgTextArea::link-activated:
	 * @self: the text area
	 * @link: the link of the clicked span
	 *
	 * A span with a link was clicked. The widget opens nothing itself.
	 */
	signals[SIGNAL_LINK_ACTIVATED] =
		g_signal_new ("link-activated", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST,
		              0, NULL, NULL, NULL, G_TYPE_NONE, 1, G_TYPE_STRING);
}

static void
lrg_text_area_init (LrgTextArea *self)
{
	self->layout = lrg_text_layout_new (NULL);
	self->hint = lrg_text_layout_new (NULL);
	self->undo = g_ptr_array_new_with_free_func (step_free);
	self->redo = g_ptr_array_new_with_free_func (step_free);
	self->editable = TRUE;
	self->padding = 10.0f;
	self->goal_x = -1.0f;
	self->click_time = -1.0;
	lrg_scroll_axis_init (&self->scroll);
	lrg_widget_set_focusable (LRG_WIDGET (self), TRUE);
}

/* ==========================================================================
 * Public API
 * ========================================================================== */

/**
 * lrg_text_area_new:
 *
 * Returns: (transfer full): a new, empty, editable text area
 */
LrgTextArea *
lrg_text_area_new (void)
{
	return g_object_new (LRG_TYPE_TEXT_AREA, NULL);
}

/**
 * lrg_text_area_get_layout:
 * @self: an #LrgTextArea
 *
 * The layout drawing the text, to set fonts and add spans. Call
 * lrg_text_area_layout_changed() after changes that affect its size,
 * and change the text only through the text area. Editing drops spans,
 * so add them again on #LrgTextArea::changed.
 *
 * Returns: (transfer none): the layout
 */
LrgTextLayout *
lrg_text_area_get_layout (LrgTextArea *self)
{
	g_return_val_if_fail (LRG_IS_TEXT_AREA (self), NULL);
	return self->layout;
}

/**
 * lrg_text_area_layout_changed:
 * @self: an #LrgTextArea
 *
 * Measures again after spans, fonts or the size of the layout changed.
 */
void
lrg_text_area_layout_changed (LrgTextArea *self)
{
	g_return_if_fail (LRG_IS_TEXT_AREA (self));
	check_height (self);
}

/**
 * lrg_text_area_get_text:
 * @self: an #LrgTextArea
 *
 * Returns: (transfer none): the text
 */
const gchar *
lrg_text_area_get_text (LrgTextArea *self)
{
	g_return_val_if_fail (LRG_IS_TEXT_AREA (self), NULL);
	return lrg_text_layout_get_text (self->layout);
}

/**
 * lrg_text_area_set_text:
 * @self: an #LrgTextArea
 * @text: (nullable): the new text
 *
 * Replaces the text, puts the caret at its end (at the start of
 * read-only text) and forgets the undo history.
 */
void
lrg_text_area_set_text (LrgTextArea *self,
                        const gchar *text)
{
	g_autofree gchar *clean = NULL;

	g_return_if_fail (LRG_IS_TEXT_AREA (self));

	clean = clean_text (text != NULL ? text : "");
	g_ptr_array_set_size (self->undo, 0);
	g_ptr_array_set_size (self->redo, 0);
	self->typing = FALSE;
	lrg_text_layout_set_text (self->layout, clean);
	self->cursor = self->anchor = self->editable ? strlen (clean) : 0;
	lrg_scroll_axis_scroll_to (&self->scroll, 0.0f, FALSE);
	cursor_moved (self, FALSE);
	text_changed (self);
}

/**
 * lrg_text_area_insert:
 * @self: an #LrgTextArea
 * @text: text to insert
 *
 * Types @text at the caret, over the selection, as one undo step.
 */
void
lrg_text_area_insert (LrgTextArea *self,
                      const gchar *text)
{
	gsize start;
	gsize end;

	g_return_if_fail (LRG_IS_TEXT_AREA (self));
	g_return_if_fail (text != NULL);

	if (!lrg_text_area_get_selection (self, &start, &end))
		start = end = self->cursor;
	lrg_text_area_replace_range (self, start, end, text);
}

/**
 * lrg_text_area_replace_range:
 * @self: an #LrgTextArea
 * @start: first byte replaced
 * @end: byte after the last
 * @text: the replacement
 *
 * Replaces a byte range (a completion) as one undo step. The caret ends
 * up behind the new text.
 */
void
lrg_text_area_replace_range (LrgTextArea *self,
                             gsize        start,
                             gsize        end,
                             const gchar *text)
{
	g_autofree gchar *clean = NULL;

	g_return_if_fail (LRG_IS_TEXT_AREA (self));
	g_return_if_fail (text != NULL);

	clean = clean_text (text);
	start = snap_index (self, start);
	end = MAX (start, snap_index (self, end));
	if (start == end && clean[0] == '\0')
		return;
	remember (self, FALSE);
	splice (self, start, end, clean);
}

/**
 * lrg_text_area_get_cursor:
 * @self: an #LrgTextArea
 *
 * Returns: the caret's byte index
 */
gsize
lrg_text_area_get_cursor (LrgTextArea *self)
{
	g_return_val_if_fail (LRG_IS_TEXT_AREA (self), 0);
	return self->cursor;
}

/**
 * lrg_text_area_set_cursor:
 * @self: an #LrgTextArea
 * @index: a byte index
 *
 * Moves the caret and clears the selection.
 */
void
lrg_text_area_set_cursor (LrgTextArea *self,
                          gsize        index)
{
	g_return_if_fail (LRG_IS_TEXT_AREA (self));
	move_to (self, snap_index (self, index), FALSE, FALSE);
}

/**
 * lrg_text_area_get_selection:
 * @self: an #LrgTextArea
 * @start: (out) (optional): first selected byte
 * @end: (out) (optional): byte after the last
 *
 * Returns: whether anything is selected
 */
gboolean
lrg_text_area_get_selection (LrgTextArea *self,
                             gsize       *start,
                             gsize       *end)
{
	g_return_val_if_fail (LRG_IS_TEXT_AREA (self), FALSE);

	if (start != NULL)
		*start = MIN (self->cursor, self->anchor);
	if (end != NULL)
		*end = MAX (self->cursor, self->anchor);
	return self->cursor != self->anchor;
}

/**
 * lrg_text_area_select:
 * @self: an #LrgTextArea
 * @start: first byte
 * @end: byte after the last; the caret goes there
 */
void
lrg_text_area_select (LrgTextArea *self,
                      gsize        start,
                      gsize        end)
{
	g_return_if_fail (LRG_IS_TEXT_AREA (self));

	self->anchor = snap_index (self, start);
	move_to (self, snap_index (self, end), TRUE, FALSE);
}

/**
 * lrg_text_area_get_selected_text:
 * @self: an #LrgTextArea
 *
 * Returns: (transfer full) (nullable): the selected text, or %NULL
 */
gchar *
lrg_text_area_get_selected_text (LrgTextArea *self)
{
	gsize start;
	gsize end;

	g_return_val_if_fail (LRG_IS_TEXT_AREA (self), NULL);

	if (!lrg_text_area_get_selection (self, &start, &end))
		return NULL;
	return g_strndup (lrg_text_layout_get_text (self->layout) + start, end - start);
}

/**
 * lrg_text_area_copy:
 * @self: an #LrgTextArea
 *
 * Copies the selection to the clipboard.
 *
 * Returns: %FALSE when nothing is selected
 */
gboolean
lrg_text_area_copy (LrgTextArea *self)
{
	g_autofree gchar *text = NULL;

	g_return_val_if_fail (LRG_IS_TEXT_AREA (self), FALSE);

	text = lrg_text_area_get_selected_text (self);
	if (text == NULL)
		return FALSE;
	if (IsWindowReady ())
		SetClipboardText (text);
	else
	{
		g_free (fallback_clipboard);
		fallback_clipboard = g_steal_pointer (&text);
	}
	return TRUE;
}

/**
 * lrg_text_area_cut:
 * @self: an #LrgTextArea
 *
 * Copies the selection, then deletes it.
 *
 * Returns: %FALSE when nothing is selected or the text is read-only
 */
gboolean
lrg_text_area_cut (LrgTextArea *self)
{
	g_return_val_if_fail (LRG_IS_TEXT_AREA (self), FALSE);
	return self->editable && lrg_text_area_copy (self) && delete_selection (self);
}

static void
on_pasted (GObject     *widget,
           const gchar *text)
{
	if (LRG_TEXT_AREA (widget)->editable)
		lrg_text_area_insert (LRG_TEXT_AREA (widget), text);
}

/**
 * lrg_text_area_paste:
 * @self: an #LrgTextArea
 *
 * Inserts the clipboard's text: at once, or a moment later where it comes
 * through an #LrgClipboardReader.
 *
 * Returns: %FALSE when there is none or the text is read-only
 */
gboolean
lrg_text_area_paste (LrgTextArea *self)
{
	const gchar *text;

	g_return_val_if_fail (LRG_IS_TEXT_AREA (self), FALSE);

	if (self->editable && _lrg_clipboard_request_text (G_OBJECT (self), on_pasted))
		return TRUE;
	text = IsWindowReady () ? GetClipboardText () : fallback_clipboard;
	if (!self->editable || text == NULL || text[0] == '\0')
		return FALSE;
	lrg_text_area_insert (self, text);
	return TRUE;
}

/**
 * lrg_text_area_undo:
 * @self: an #LrgTextArea
 *
 * Returns: %FALSE when there is nothing to undo
 */
gboolean
lrg_text_area_undo (LrgTextArea *self)
{
	g_return_val_if_fail (LRG_IS_TEXT_AREA (self), FALSE);
	return self->editable && restore (self, self->undo, self->redo);
}

/**
 * lrg_text_area_redo:
 * @self: an #LrgTextArea
 *
 * Returns: %FALSE when there is nothing to redo
 */
gboolean
lrg_text_area_redo (LrgTextArea *self)
{
	g_return_val_if_fail (LRG_IS_TEXT_AREA (self), FALSE);
	return self->editable && restore (self, self->redo, self->undo);
}

/**
 * lrg_text_area_get_placeholder:
 * @self: an #LrgTextArea
 *
 * Returns: (transfer none): the text shown while empty
 */
const gchar *
lrg_text_area_get_placeholder (LrgTextArea *self)
{
	g_return_val_if_fail (LRG_IS_TEXT_AREA (self), NULL);
	return lrg_text_layout_get_text (self->hint);
}

/**
 * lrg_text_area_set_placeholder:
 * @self: an #LrgTextArea
 * @placeholder: (nullable): the text shown while empty
 */
void
lrg_text_area_set_placeholder (LrgTextArea *self,
                               const gchar *placeholder)
{
	g_return_if_fail (LRG_IS_TEXT_AREA (self));

	if (g_strcmp0 (lrg_text_layout_get_text (self->hint), placeholder != NULL ? placeholder : "") == 0)
		return;
	lrg_text_layout_set_text (self->hint, placeholder);
	g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_PLACEHOLDER]);
}

/**
 * lrg_text_area_get_editable:
 * @self: an #LrgTextArea
 *
 * Returns: whether the user can change the text
 */
gboolean
lrg_text_area_get_editable (LrgTextArea *self)
{
	g_return_val_if_fail (LRG_IS_TEXT_AREA (self), FALSE);
	return self->editable;
}

/**
 * lrg_text_area_set_editable:
 * @self: an #LrgTextArea
 * @editable: whether the user can change the text
 */
void
lrg_text_area_set_editable (LrgTextArea *self,
                            gboolean     editable)
{
	g_return_if_fail (LRG_IS_TEXT_AREA (self));

	editable = !!editable;
	if (self->editable == editable)
		return;
	self->editable = editable;
	g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_EDITABLE]);
}

/**
 * lrg_text_area_get_submit_on_enter:
 * @self: an #LrgTextArea
 *
 * Returns: whether Enter submits
 */
gboolean
lrg_text_area_get_submit_on_enter (LrgTextArea *self)
{
	g_return_val_if_fail (LRG_IS_TEXT_AREA (self), FALSE);
	return self->submit_on_enter;
}

/**
 * lrg_text_area_set_submit_on_enter:
 * @self: an #LrgTextArea
 * @submit: whether Enter submits
 */
void
lrg_text_area_set_submit_on_enter (LrgTextArea *self,
                                   gboolean     submit)
{
	g_return_if_fail (LRG_IS_TEXT_AREA (self));

	submit = !!submit;
	if (self->submit_on_enter == submit)
		return;
	self->submit_on_enter = submit;
	g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_SUBMIT_ON_ENTER]);
}

/**
 * lrg_text_area_get_max_height:
 * @self: an #LrgTextArea
 *
 * Returns: the height it grows to, 0 for no limit
 */
gfloat
lrg_text_area_get_max_height (LrgTextArea *self)
{
	g_return_val_if_fail (LRG_IS_TEXT_AREA (self), 0.0f);
	return self->max_height;
}

/**
 * lrg_text_area_set_max_height:
 * @self: an #LrgTextArea
 * @height: the height it grows to, 0 for no limit
 */
void
lrg_text_area_set_max_height (LrgTextArea *self,
                              gfloat       height)
{
	g_return_if_fail (LRG_IS_TEXT_AREA (self));

	height = MAX (0.0f, height);
	if (self->max_height == height)
		return;
	self->max_height = height;
	check_height (self);
	g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_MAX_HEIGHT]);
}

/**
 * lrg_text_area_get_padding:
 * @self: an #LrgTextArea
 *
 * Returns: room between the edge and the text
 */
gfloat
lrg_text_area_get_padding (LrgTextArea *self)
{
	g_return_val_if_fail (LRG_IS_TEXT_AREA (self), 0.0f);
	return self->padding;
}

/**
 * lrg_text_area_set_padding:
 * @self: an #LrgTextArea
 * @padding: room between the edge and the text
 */
void
lrg_text_area_set_padding (LrgTextArea *self,
                           gfloat       padding)
{
	g_return_if_fail (LRG_IS_TEXT_AREA (self));

	padding = MAX (0.0f, padding);
	if (self->padding == padding)
		return;
	self->padding = padding;
	check_height (self);
	g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_PADDING]);
}

/**
 * lrg_text_area_get_cursor_rect:
 * @self: an #LrgTextArea
 * @x: (out) (optional): the caret's position on the canvas
 * @y: (out) (optional): the top of its line
 * @height: (out) (optional): the height of its line
 *
 * Where to place a completion popup or an input method's window.
 */
void
lrg_text_area_get_cursor_rect (LrgTextArea *self,
                               gfloat      *x,
                               gfloat      *y,
                               gfloat      *height)
{
	g_return_if_fail (LRG_IS_TEXT_AREA (self));

	sync_layout (self);
	lrg_text_layout_get_cursor (shown_layout (self), (gsize) MAX (shown_caret (self), (gssize) self->cursor), x, y,
	                            height);
	if (x != NULL)
		*x += lrg_widget_get_world_x (LRG_WIDGET (self)) + self->padding;
	if (y != NULL)
		*y += lrg_widget_get_world_y (LRG_WIDGET (self)) + self->padding - lrg_scroll_axis_get_value (&self->scroll);
}

/**
 * lrg_text_area_set_preedit:
 * @self: an #LrgTextArea
 * @text: (nullable): what an input method is composing, or %NULL for nothing
 * @cursor: the caret within it in bytes, -1 to hide it
 *
 * Shows text that is not entered yet at the caret, underlined. It is no
 * part of lrg_text_area_get_text(), of undo, or of what is submitted.
 * #LrgInputMethod calls this.
 *
 * Since: 0.35.4
 */
void
lrg_text_area_set_preedit (LrgTextArea *self,
                           const gchar *text,
                           gint         cursor)
{
	g_autofree gchar *clean = NULL;

	g_return_if_fail (LRG_IS_TEXT_AREA (self));

	if (text != NULL && *text != '\0' && self->editable)
		clean = clean_text (text);
	if (g_strcmp0 (clean, self->preedit) == 0 && cursor == self->preedit_cursor)
		return;
	g_free (self->preedit);
	self->preedit = g_steal_pointer (&clean);
	self->preedit_cursor = cursor;
	/* never inside of a character, nor past the end */
	if (self->preedit != NULL && cursor >= 0)
	{
		gsize at = MIN ((gsize) cursor, strlen (self->preedit));

		while (at > 0 && ((guchar) self->preedit[at] & 0xC0) == 0x80)
			at--;
		self->preedit_cursor = (gint) at;
	}
	compose (self);
	self->blink_from = self->clock;
	self->follow = TRUE;
	check_height (self);
}

/**
 * lrg_text_area_get_preedit:
 * @self: an #LrgTextArea
 *
 * Returns: (transfer none) (nullable): what is being composed, or %NULL
 *
 * Since: 0.35.4
 */
const gchar *
lrg_text_area_get_preedit (LrgTextArea *self)
{
	g_return_val_if_fail (LRG_IS_TEXT_AREA (self), NULL);

	return self->preedit;
}
