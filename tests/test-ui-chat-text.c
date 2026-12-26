/* test-ui-chat-text.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Tests for text layout, the text area, the flow list and painted
 * particles: the pieces a chat is made of. All headless: input goes
 * through lrg_canvas_process_input(), painting is recorded.
 */

#include <glib.h>
#include <math.h>
#include <string.h>
#include <libregnum.h>

/* ==========================================================================
 * Helpers
 * ========================================================================== */

#include "core/lrg-platform-private.h"
#include "ui/lrg-text-layout-private.h"

/* no_font: layouts need a font; skip where the machine has none */
static gboolean
no_font (void)
{
	if (lrg_paint_font_get_system_default () != NULL)
	{
		lrg_paint_font_set_default (lrg_paint_font_get_system_default ());
		return FALSE;
	}
	g_test_skip ("no usable system font");
	return TRUE;
}

static void
send_key (LrgCanvas         *canvas,
          GrlKey             k,
          LrgInputModifiers  mods)
{
	LrgCanvasInput input;

	lrg_canvas_input_init (&input);
	input.pointer_x = input.pointer_y = -10.0f;
	input.delta_time = 1.0f / 60.0f;
	input.modifiers = mods;
	lrg_canvas_input_add_key (&input, k);
	lrg_canvas_process_input (canvas, &input);
}

static void
type_text (LrgCanvas   *canvas,
           const gchar *text)
{
	const gchar *p;

	for (p = text; *p != '\0'; p = g_utf8_next_char (p))
	{
		LrgCanvasInput input;

		lrg_canvas_input_init (&input);
		input.pointer_x = input.pointer_y = -10.0f;
		input.delta_time = 1.0f / 60.0f;
		lrg_canvas_input_add_char (&input, g_utf8_get_char (p));
		lrg_canvas_process_input (canvas, &input);
	}
}

static void
pointer (LrgCanvas *canvas,
         gfloat     x,
         gfloat     y,
         gboolean   pressed,
         gboolean   down,
         gboolean   released)
{
	LrgCanvasInput input;
	guint          left = LRG_CANVAS_BUTTON_MASK (GRL_MOUSE_BUTTON_LEFT);

	lrg_canvas_input_init (&input);
	input.pointer_x = x;
	input.pointer_y = y;
	input.delta_time = 1.0f / 60.0f;
	input.buttons_down = down ? left : 0;
	input.buttons_pressed = pressed ? left : 0;
	input.buttons_released = released ? left : 0;
	lrg_canvas_process_input (canvas, &input);
}

static void
frames (LrgCanvas *canvas,
        guint      n)
{
	while (n-- > 0)
	{
		lrg_canvas_update (canvas, 1.0f / 60.0f);
		lrg_canvas_record (canvas);
	}
}

/* ==========================================================================
 * Text layout
 * ========================================================================== */

/* Every byte belongs to exactly one line or is a newline between two */
static void
check_lines (LrgTextLayout *layout)
{
	const gchar *text = lrg_text_layout_get_text (layout);
	guint        n = lrg_text_layout_get_n_lines (layout);
	gsize        at = 0;
	gfloat       bottom = 0.0f;
	guint        i;

	for (i = 0; i < n; i++)
	{
		gsize  start;
		gsize  end;
		gfloat y;
		gfloat h;

		g_assert_true (lrg_text_layout_get_line (layout, i, &start, &end, &y, &h));
		if (start != at)
		{
			g_assert_cmpuint (start, ==, at + 1);
			g_assert_cmpint (text[at], ==, '\n');
		}
		g_assert_cmpfloat_with_epsilon (y, bottom, 0.01);
		g_assert_cmpfloat (h, >, 0.0f);
		bottom = y + h;
		at = end;
	}
	g_assert_cmpuint (at, ==, strlen (text));
	g_assert_false (lrg_text_layout_get_line (layout, n, NULL, NULL, NULL, NULL));
}

static void
test_layout_wrap (void)
{
	g_autoptr(LrgTextLayout) l = NULL;
	gfloat                   w;
	gfloat                   h;
	gfloat                   one;
	guint                    width;

	if (no_font ())
		return;
	l = lrg_text_layout_new ("The quick brown fox jumps over the lazy dog, twice over.");
	g_assert_cmpuint (lrg_text_layout_get_n_lines (l), ==, 1);
	lrg_text_layout_get_size (l, &one, &h);
	check_lines (l);

	for (width = 20; width < 400; width += 37)
	{
		lrg_text_layout_set_width (l, (gfloat) width);
		lrg_text_layout_get_size (l, &w, NULL);
		check_lines (l);
		/* trailing spaces may hang past the edge, words never do */
		g_assert_cmpfloat (w, <=, (gfloat) width + 8.0f);
		g_assert_cmpuint (lrg_text_layout_get_n_lines (l), >=, (guint) (one / (gfloat) width));
	}

	/* empty text and trailing newlines still have a line for the caret */
	lrg_text_layout_set_text (l, "");
	g_assert_cmpuint (lrg_text_layout_get_n_lines (l), ==, 1);
	lrg_text_layout_set_text (l, "a\n\nb\n");
	g_assert_cmpuint (lrg_text_layout_get_n_lines (l), ==, 4);
	check_lines (l);
}

static void
test_layout_long_words (void)
{
	g_autoptr(LrgTextLayout) l = NULL;
	g_autofree gchar        *text = g_strnfill (4000, 'W');
	g_autofree gchar        *emoji = NULL;
	gfloat                   w;

	if (no_font ())
		return;
	l = lrg_text_layout_new (text);
	lrg_text_layout_set_width (l, 200.0f);
	lrg_text_layout_get_size (l, &w, NULL);
	g_assert_cmpfloat (w, <=, 201.0f);
	check_lines (l);

	/* narrower than one glyph: still finishes, one grapheme per line */
	lrg_text_layout_set_text (l, "WWWW");
	lrg_text_layout_set_width (l, 1.0f);
	g_assert_cmpuint (lrg_text_layout_get_n_lines (l), ==, 4);
	check_lines (l);
}

/* measured_by: how often each byte of @text was measured to lay it out */
static gdouble
measured_by (LrgTextLayout *l,
             const gchar   *text)
{
	guint64 before = _lrg_text_layout_get_measured (l);

	lrg_text_layout_set_text (l, text);
	lrg_text_layout_get_n_lines (l);
	return (gdouble) (_lrg_text_layout_get_measured (l) - before) / (gdouble) strlen (text);
}

/* A stranger may send a word of any length: the work grows with the text,
 * not with its square. Counted in bytes measured, not in time. */
static void
test_layout_long_word_work (void)
{
	const guint              n = 60000;
	g_autoptr(LrgTextLayout) l = NULL;
	g_autoptr(GString)       mixed = g_string_new (NULL);
	g_autoptr(GString)       marks = g_string_new (NULL);
	g_autoptr(GString)       soft = g_string_new (NULL);
	g_autofree gchar        *same = g_strnfill (n, 'a');
	guint64                  before;
	guint                    lines;
	guint                    i;
	gfloat                   w;

	if (no_font ())
		return;
	for (i = 0; i < n; i++)
	{
		/* stretches of narrow and of wide letters: the last line says
		 * little about the next */
		g_string_append_c (mixed, (i / 97) % 2 == 0 ? 'i' : "Wm8Q"[i % 4]);
		if (i < n / 3)
			g_string_append (marks, "e\xcc\x81");
		if (i < n / 2)
			g_string_append (soft, "\xc2\xad");
	}
	g_string_append (soft, "supercalifragilistic");

	l = lrg_text_layout_new (NULL);
	lrg_text_layout_set_width (l, 300.0f);
	g_assert_cmpfloat (measured_by (l, same), <, 16.0);
	g_assert_cmpfloat (measured_by (l, marks->str), <, 16.0);
	g_assert_cmpfloat (measured_by (l, soft->str), <, 16.0);
	g_assert_cmpfloat (measured_by (l, mixed->str), <, 16.0);
	check_lines (l);

	/* every line is as full as it can be */
	lines = lrg_text_layout_get_n_lines (l);
	g_assert_cmpuint (lines, >, 100);
	for (i = 0; i + 1 < lines; i++)
	{
		gsize start;
		gsize end;

		lrg_text_layout_get_line (l, i, &start, &end, NULL, NULL);
		lrg_paint_font_measure_text (lrg_paint_font_get_default (), mixed->str + start, (gssize) (end - start),
		                             lrg_text_layout_get_font_size (l), 0.0f, LRG_TEXT_DIRECTION_AUTO, &w, NULL);
		g_assert_cmpfloat (w, <=, 300.0f);
		lrg_paint_font_measure_text (lrg_paint_font_get_default (), mixed->str + start, (gssize) (end + 1 - start),
		                             lrg_text_layout_get_font_size (l), 0.0f, LRG_TEXT_DIRECTION_AUTO, &w, NULL);
		g_assert_cmpfloat (w, >, 300.0f);
	}

	/* a limit holds inside a paragraph too: the word is measured once to
	 * see that it is long, and then only what is shown */
	lrg_text_layout_set_max_lines (l, 3);
	g_assert_cmpfloat (measured_by (l, same), <, 1.2);
	g_assert_cmpuint (lrg_text_layout_get_n_lines (l), ==, 3);
	g_assert_true (lrg_text_layout_is_ellipsized (l));

	/* a point on a line that does not wrap */
	lrg_text_layout_set_max_lines (l, 0);
	lrg_text_layout_set_width (l, 0.0f);
	lrg_text_layout_set_text (l, same);
	lrg_text_layout_get_size (l, &w, NULL);
	before = _lrg_text_layout_get_measured (l);
	i = (guint) lrg_text_layout_index_at (l, w * 0.75f, 1.0f);
	g_assert_cmpuint (i, >, n / 4 * 3 - 50);
	g_assert_cmpuint (i, <, n / 4 * 3 + 50);
	g_assert_cmpuint (_lrg_text_layout_get_measured (l) - before, <, 40 * (guint64) n);
}

/* A soft hyphen takes no room and draws nothing */
static void
test_layout_soft_hyphen (void)
{
	g_autoptr(LrgTextLayout) with = NULL;
	g_autoptr(LrgTextLayout) without = NULL;
	gfloat                   a;
	gfloat                   b;

	if (no_font ())
		return;
	with = lrg_text_layout_new ("sil\xc2\xad" "ben");
	without = lrg_text_layout_new ("silben");
	lrg_text_layout_get_size (with, &a, NULL);
	lrg_text_layout_get_size (without, &b, NULL);
	g_assert_cmpfloat_with_epsilon (a, b, 1.0f);
}

/* A tab is as many digits wide as it was told to be */
static void
test_layout_tabs (void)
{
	g_autoptr(LrgTextLayout) layout = lrg_text_layout_new ("\tx");
	g_autoptr(LrgTextLayout) plain = lrg_text_layout_new ("x");
	gfloat                   four;
	gfloat                   eight;
	gfloat                   none;

	lrg_text_layout_get_size (plain, &none, NULL);
	g_assert_cmpuint (lrg_text_layout_get_tab_width (layout), ==, 4);
	lrg_text_layout_get_size (layout, &four, NULL);
	lrg_text_layout_set_tab_width (layout, 8);
	lrg_text_layout_get_size (layout, &eight, NULL);
	g_assert_cmpfloat (four, >, none);
	g_assert_cmpfloat_with_epsilon (eight - none, 2.0f * (four - none), 0.5f);
	lrg_text_layout_set_tab_width (layout, 0);
	g_assert_cmpuint (lrg_text_layout_get_tab_width (layout), ==, 1);
	lrg_text_layout_set_tab_width (layout, 1000);
	g_assert_cmpuint (lrg_text_layout_get_tab_width (layout), ==, 16);
}

static void
test_layout_spans (void)
{
	g_autoptr(LrgTextLayout) l = NULL;
	GrlColor                 red = { 255, 0, 0, 255 };
	gfloat                   w0;
	gfloat                   h0;
	gfloat                   h1;
	gfloat                   x;
	gfloat                   y;
	gfloat                   h;

	if (no_font ())
		return;
	l = lrg_text_layout_new ("see the docs here");
	lrg_text_layout_get_size (l, &w0, &h0);
	lrg_text_layout_add_span (l, 8, 12, LRG_TEXT_LAYOUT_STYLE_UNDERLINE, &red, NULL, 1.0f, "https://example.org");
	lrg_text_layout_get_cursor (l, 9, &x, &y, &h);
	g_assert_cmpstr (lrg_text_layout_link_at (l, x, y + h * 0.5f), ==, "https://example.org");
	g_assert_null (lrg_text_layout_link_at (l, 1.0f, y + h * 0.5f));
	g_assert_null (lrg_text_layout_link_at (l, x, y + h * 5.0f));

	/* a bigger span makes its line taller; clearing restores it */
	lrg_text_layout_add_span (l, 0, 3, LRG_TEXT_LAYOUT_STYLE_BOLD, NULL, NULL, 2.0f, NULL);
	lrg_text_layout_get_size (l, NULL, &h1);
	g_assert_cmpfloat (h1, >, h0);
	lrg_text_layout_clear_spans (l);
	g_assert_cmpuint (lrg_text_layout_get_n_spans (l), ==, 0);
	lrg_text_layout_get_size (l, NULL, &h1);
	g_assert_cmpfloat (h1, ==, h0);

	/* bad ranges: clamped to the text, empty ones ignored */
	lrg_text_layout_add_span (l, 5, 5, LRG_TEXT_LAYOUT_STYLE_BOLD, NULL, NULL, 1.0f, NULL);
	lrg_text_layout_add_span (l, 9, 2, LRG_TEXT_LAYOUT_STYLE_BOLD, NULL, NULL, 1.0f, NULL);
	lrg_text_layout_add_span (l, 900, 1000, LRG_TEXT_LAYOUT_STYLE_BOLD, NULL, NULL, 1.0f, NULL);
	g_assert_cmpuint (lrg_text_layout_get_n_spans (l), ==, 0);
	lrg_text_layout_add_span (l, 4, G_MAXSIZE, LRG_TEXT_LAYOUT_STYLE_BOLD, NULL, NULL, 1.0f, NULL);
	g_assert_cmpuint (lrg_text_layout_get_n_spans (l), ==, 1);
	check_lines (l);

	/* a picture takes the room it was given */
	lrg_text_layout_set_text (l, "a :cat: b");
	lrg_text_layout_get_size (l, &w0, NULL);
	lrg_text_layout_add_object (l, 2, 7, 300.0f, 40.0f, NULL);
	lrg_text_layout_get_size (l, &x, &h1);
	g_assert_cmpfloat (x, >, 300.0f);
	g_assert_cmpfloat (h1, >=, 40.0f);
}

/* The words of one span lie on one chip, those of two on two */
static void
test_layout_chips (void)
{
	g_autoptr(LrgTextLayout) l = NULL;
	g_autoptr(LrgPaintList)  list = NULL;
	GrlColor                 ink = { 255, 255, 255, 255 };
	GrlColor                 chip = { 255, 255, 255, 60 };
	guint                    plain;

	if (no_font ())
		return;
	l = lrg_text_layout_new ("hello Carol Diaz there");
	list = lrg_paint_list_new ();
	lrg_paint_list_clear (list);
	lrg_text_layout_paint (l, list, 0.0f, 0.0f, &ink);
	plain = lrg_paint_list_get_n_instances (list);

	lrg_text_layout_add_span (l, 6, 16, LRG_TEXT_LAYOUT_STYLE_NONE, NULL, &chip, 1.0f, NULL);
	lrg_paint_list_clear (list);
	lrg_text_layout_paint (l, list, 0.0f, 0.0f, &ink);
	g_assert_cmpuint (lrg_paint_list_get_n_instances (list), ==, plain + 1);

	lrg_text_layout_add_span (l, 17, 22, LRG_TEXT_LAYOUT_STYLE_NONE, NULL, &chip, 1.0f, NULL);
	lrg_paint_list_clear (list);
	lrg_text_layout_paint (l, list, 0.0f, 0.0f, &ink);
	g_assert_cmpuint (lrg_paint_list_get_n_instances (list), ==, plain + 2);
}

/* A link under a spoiler is found only once the spoiler is open */
static void
test_layout_covered_link (void)
{
	g_autoptr(LrgTextLayout) l = NULL;
	gfloat                   x;
	gfloat                   y;
	gfloat                   h;

	if (no_font ())
		return;
	l = lrg_text_layout_new ("see this one");
	lrg_text_layout_add_span (l, 4, 8, LRG_TEXT_LAYOUT_STYLE_UNDERLINE, NULL, NULL, 1.0f, "https://example.org");
	lrg_text_layout_add_span (l, 4, 8, LRG_TEXT_LAYOUT_STYLE_CONCEAL, NULL, NULL, 1.0f, NULL);
	lrg_text_layout_get_cursor (l, 5, &x, &y, &h);
	g_assert_null (lrg_text_layout_link_at (l, x + 1.0f, y + h * 0.5f));
	lrg_text_layout_set_reveal (l, TRUE);
	g_assert_cmpstr (lrg_text_layout_link_at (l, x + 1.0f, y + h * 0.5f), ==, "https://example.org");
}

/* Markup stays text: nothing in the string can style or link itself */
static void
test_layout_literal (void)
{
	static const gchar *hostile[] = {
		"[color=red]x[/color] [wave]y[/wave] **b** <b>c</b> [z](http://evil)",
		"a\x01\x02\x1b[31mred\x7f", "abc\xe2\x80\xae" "gnp.exe", "\xe2\x81\xa6" "x\xe2\x81\xa9",
		"\xff\xfe broken \xc3", "e\xcc\x81\xcc\x81\xcc\x81\xcc\x81", NULL
	};
	guint i;

	if (no_font ())
		return;
	for (i = 0; hostile[i] != NULL; i++)
	{
		g_autoptr(LrgTextLayout) l = lrg_text_layout_new (hostile[i]);
		g_autoptr(LrgPaintList)  list = lrg_paint_list_new ();
		GrlColor                 c = { 255, 255, 255, 255 };
		gfloat                   x;

		g_assert_true (g_utf8_validate (lrg_text_layout_get_text (l), -1, NULL));
		g_assert_cmpuint (lrg_text_layout_get_n_spans (l), ==, 0);
		lrg_text_layout_set_width (l, 120.0f);
		check_lines (l);
		for (x = 0.0f; x < 120.0f; x += 7.0f)
			g_assert_null (lrg_text_layout_link_at (l, x, 5.0f));
		lrg_text_layout_paint (l, list, 0.0f, 0.0f, &c);
	}

	/* an override takes no room and does not turn the text around */
	{
		g_autoptr(LrgTextLayout) a = lrg_text_layout_new ("abcgnp");
		g_autoptr(LrgTextLayout) b = lrg_text_layout_new ("abc\xe2\x80\xaegnp");
		gfloat                   wa;
		gfloat                   wb;

		lrg_text_layout_get_size (a, &wa, NULL);
		lrg_text_layout_get_size (b, &wb, NULL);
		g_assert_cmpfloat_with_epsilon (wa, wb, 1.5);
	}
}

static void
test_layout_hit_test (void)
{
	g_autoptr(LrgTextLayout) l = NULL;
	const gchar             *text = "h\xc3\xa9llo \xf0\x9f\x91\xa9\xe2\x80\x8d\xf0\x9f\x9a\x80 wide world, wrapped\nnext";
	gsize                    at;

	if (no_font ())
		return;
	l = lrg_text_layout_new (text);
	lrg_text_layout_set_width (l, 110.0f);

	/* The point just right of every caret gives that caret back */
	for (at = 0; text[at] != '\0'; at = lrg_text_next_grapheme (text, at))
	{
		gfloat x;
		gfloat y;
		gfloat h;

		if (text[at] == '\n')
			continue;
		lrg_text_layout_get_cursor (l, at, &x, &y, &h);
		g_assert_cmpuint (lrg_text_layout_index_at (l, x + 0.6f, y + h * 0.5f), ==, at);
	}
	/* far outside: clamped to the ends */
	g_assert_cmpuint (lrg_text_layout_index_at (l, -500.0f, -500.0f), ==, 0);
	g_assert_cmpuint (lrg_text_layout_index_at (l, 5000.0f, 5000.0f), ==, strlen (text));
}

static void
count_rect (gfloat   x,
            gfloat   y,
            gfloat   width,
            gfloat   height,
            gpointer user_data)
{
	g_assert_cmpfloat (width, >, 0.0f);
	g_assert_cmpfloat (height, >, 0.0f);
	(*(guint *) user_data)++;
}

static void
test_layout_ranges (void)
{
	g_autoptr(LrgTextLayout) l = NULL;
	guint                    n = 0;

	if (no_font ())
		return;
	l = lrg_text_layout_new ("one\ntwo\nthree");
	lrg_text_layout_foreach_rect (l, 0, G_MAXSIZE, count_rect, &n);
	g_assert_cmpuint (n, ==, 3);
	n = 0;
	lrg_text_layout_foreach_rect (l, 4, 7, count_rect, &n);
	g_assert_cmpuint (n, ==, 1);
	n = 0;
	lrg_text_layout_foreach_rect (l, 5, 5, count_rect, &n);
	g_assert_cmpuint (n, ==, 0);
}

static void
test_layout_max_lines (void)
{
	g_autoptr(LrgTextLayout) l = NULL;
	gfloat                   w;

	if (no_font ())
		return;
	l = lrg_text_layout_new ("A room name that is far too long for the place it has been given");
	lrg_text_layout_set_width (l, 120.0f);
	g_assert_false (lrg_text_layout_is_ellipsized (l));
	lrg_text_layout_set_max_lines (l, 1);
	g_assert_true (lrg_text_layout_is_ellipsized (l));
	g_assert_cmpuint (lrg_text_layout_get_n_lines (l), ==, 1);
	lrg_text_layout_get_size (l, &w, NULL);
	g_assert_cmpfloat (w, <=, 121.0f);
	lrg_text_layout_set_width (l, 2000.0f);
	g_assert_false (lrg_text_layout_is_ellipsized (l));
}

static void
test_layout_rtl (void)
{
	g_autoptr(LrgTextLayout) l = NULL;
	gfloat                   first;
	gfloat                   last;

	if (no_font ())
		return;
	l = lrg_text_layout_new ("\xd7\xa9\xd7\x9c\xd7\x95\xd7\x9d");
	lrg_text_layout_set_width (l, 300.0f);
	lrg_text_layout_get_cursor (l, 0, &first, NULL, NULL);
	lrg_text_layout_get_cursor (l, 8, &last, NULL, NULL);
	g_assert_cmpfloat (first, >, last);
	g_assert_cmpfloat_with_epsilon (first, 300.0f, 1.0);
}

static void
test_layout_many_spans (void)
{
	g_autoptr(LrgTextLayout) l = NULL;
	g_autofree gchar        *text = g_strnfill (40000, 'a');
	gint64                   began;
	gsize                    i;

	if (no_font ())
		return;
	for (i = 7; i < 40000; i += 8)
		text[i] = ' ';
	l = lrg_text_layout_new (text);
	for (i = 0; i < 40000; i += 4)
		lrg_text_layout_add_span (l, i, i + 3, LRG_TEXT_LAYOUT_STYLE_MONO, NULL, NULL, 1.0f, NULL);
	lrg_text_layout_set_width (l, 600.0f);
	began = g_get_monotonic_time ();
	check_lines (l);

	/* 10,000 spans: a hostile message, not a hang */
	g_assert_cmpint (g_get_monotonic_time () - began, <, 5 * G_USEC_PER_SEC);
}

static void
test_graphemes (void)
{
	/* e + acute, family emoji, flag, a */
	const gchar *text = "e\xcc\x81\xf0\x9f\x91\xa8\xe2\x80\x8d\xf0\x9f\x91\xa9\xe2\x80\x8d\xf0\x9f\x91\xa7"
	                    "\xf0\x9f\x87\xa9\xf0\x9f\x87\xaa" "a";
	gsize ends[8];
	guint n = 0;
	gsize at = 0;
	gsize a;
	gsize b;

	while (text[at] != '\0')
	{
		at = lrg_text_next_grapheme (text, at);
		g_assert_cmpuint (n, <, G_N_ELEMENTS (ends));
		ends[n++] = at;
	}
	g_assert_cmpuint (n, ==, 4);
	g_assert_cmpuint (ends[0], ==, 3);
	for (; n > 1; n--)
		g_assert_cmpuint (lrg_text_previous_grapheme (text, ends[n - 1]), ==, ends[n - 2]);
	g_assert_cmpuint (lrg_text_previous_grapheme (text, 3), ==, 0);
	g_assert_cmpuint (lrg_text_previous_grapheme (text, 0), ==, 0);

	lrg_text_word_bounds ("say hello, you", 5, &a, &b);
	g_assert_cmpuint (a, ==, 4);
	g_assert_cmpuint (b, ==, 9);
	lrg_text_word_bounds ("", 0, &a, &b);
	g_assert_cmpuint (a, ==, b);
}

/* ==========================================================================
 * Text area
 * ========================================================================== */

typedef struct
{
	LrgCanvas   *canvas;
	LrgTextArea *area;
	guint        submits;
	gchar       *link;
} Entry;

static void
on_submit (LrgTextArea *area,
           Entry       *e)
{
	e->submits++;
}

static void
on_link (LrgTextArea *area,
         const gchar *link,
         Entry       *e)
{
	g_free (e->link);
	e->link = g_strdup (link);
}

static void
entry_up (Entry *e)
{
	memset (e, 0, sizeof (*e));
	e->canvas = lrg_canvas_new ();
	e->area = lrg_text_area_new ();
	lrg_widget_set_size (LRG_WIDGET (e->canvas), 400.0f, 300.0f);
	lrg_container_add_child (LRG_CONTAINER (e->canvas), LRG_WIDGET (e->area));
	lrg_widget_set_size (LRG_WIDGET (e->area), 300.0f, 100.0f);
	g_signal_connect (e->area, "submit", G_CALLBACK (on_submit), e);
	g_signal_connect (e->area, "link-activated", G_CALLBACK (on_link), e);
	lrg_canvas_set_focused_widget (e->canvas, LRG_WIDGET (e->area));
	frames (e->canvas, 2);
}

static void
entry_down (Entry *e)
{
	g_clear_object (&e->area);
	g_clear_object (&e->canvas);
	g_clear_pointer (&e->link, g_free);
}

static void
test_area_typing (void)
{
	Entry e;

	if (no_font ())
		return;
	entry_up (&e);
	type_text (e.canvas, "h\xc3\xa9llo world");
	g_assert_cmpstr (lrg_text_area_get_text (e.area), ==, "h\xc3\xa9llo world");
	g_assert_cmpuint (lrg_text_area_get_cursor (e.area), ==, 12);

	send_key (e.canvas, GRL_KEY_BACKSPACE, LRG_INPUT_MODIFIER_CTRL);
	g_assert_cmpstr (lrg_text_area_get_text (e.area), ==, "h\xc3\xa9llo ");
	g_assert_true (lrg_text_area_undo (e.area));
	g_assert_cmpstr (lrg_text_area_get_text (e.area), ==, "h\xc3\xa9llo world");
	g_assert_true (lrg_text_area_redo (e.area));
	g_assert_cmpstr (lrg_text_area_get_text (e.area), ==, "h\xc3\xa9llo ");

	/* one keystroke takes the whole letter, never half of it */
	lrg_text_area_set_cursor (e.area, 3);
	send_key (e.canvas, GRL_KEY_BACKSPACE, LRG_INPUT_MODIFIER_NONE);
	g_assert_cmpstr (lrg_text_area_get_text (e.area), ==, "hllo ");

	/* typing replaces the selection */
	lrg_text_area_select (e.area, 0, 5);
	type_text (e.canvas, "x");
	g_assert_cmpstr (lrg_text_area_get_text (e.area), ==, "x");
	entry_down (&e);
}

static void
test_area_enter (void)
{
	Entry e;

	if (no_font ())
		return;
	entry_up (&e);
	type_text (e.canvas, "a");
	send_key (e.canvas, GRL_KEY_ENTER, LRG_INPUT_MODIFIER_NONE);
	g_assert_cmpuint (e.submits, ==, 0);
	g_assert_cmpstr (lrg_text_area_get_text (e.area), ==, "a\n");
	send_key (e.canvas, GRL_KEY_ENTER, LRG_INPUT_MODIFIER_CTRL);
	g_assert_cmpuint (e.submits, ==, 1);

	lrg_text_area_set_submit_on_enter (e.area, TRUE);
	send_key (e.canvas, GRL_KEY_ENTER, LRG_INPUT_MODIFIER_NONE);
	g_assert_cmpuint (e.submits, ==, 2);
	send_key (e.canvas, GRL_KEY_ENTER, LRG_INPUT_MODIFIER_SHIFT);
	g_assert_cmpuint (e.submits, ==, 2);
	g_assert_cmpstr (lrg_text_area_get_text (e.area), ==, "a\n\n");
	entry_down (&e);
}

static void
test_area_moving (void)
{
	Entry e;
	gsize a;
	gsize b;

	if (no_font ())
		return;
	entry_up (&e);
	lrg_text_area_set_text (e.area, "first line\nsecond\nthird line");
	lrg_text_area_set_cursor (e.area, 9);
	send_key (e.canvas, GRL_KEY_DOWN, LRG_INPUT_MODIFIER_NONE);
	g_assert_cmpuint (lrg_text_area_get_cursor (e.area), ==, 17);
	/* the column survives a short line */
	send_key (e.canvas, GRL_KEY_DOWN, LRG_INPUT_MODIFIER_NONE);
	g_assert_cmpuint (lrg_text_area_get_cursor (e.area), >, 24);
	send_key (e.canvas, GRL_KEY_HOME, LRG_INPUT_MODIFIER_NONE);
	g_assert_cmpuint (lrg_text_area_get_cursor (e.area), ==, 18);
	send_key (e.canvas, GRL_KEY_END, LRG_INPUT_MODIFIER_SHIFT);
	g_assert_true (lrg_text_area_get_selection (e.area, &a, &b));
	g_assert_cmpuint (a, ==, 18);
	g_assert_cmpuint (b, ==, 28);
	send_key (e.canvas, GRL_KEY_LEFT, LRG_INPUT_MODIFIER_NONE);
	g_assert_cmpuint (lrg_text_area_get_cursor (e.area), ==, 18);
	send_key (e.canvas, GRL_KEY_HOME, LRG_INPUT_MODIFIER_CTRL);
	g_assert_cmpuint (lrg_text_area_get_cursor (e.area), ==, 0);
	entry_down (&e);
}

static const gchar *
swapped_names (GrlKey key)
{
	return key == GRL_KEY_C ? "v" : key == GRL_KEY_V ? "c" : NULL;
}

static void
test_area_clipboard (void)
{
	Entry             e;
	g_autofree gchar *none = NULL;

	if (no_font ())
		return;
	entry_up (&e);
	lrg_text_area_set_text (e.area, "copy me");
	none = lrg_text_area_get_selected_text (e.area);
	g_assert_null (none);
	g_assert_false (lrg_text_area_copy (e.area));
	lrg_text_area_select (e.area, 0, 4);
	g_assert_true (lrg_text_area_cut (e.area));
	g_assert_cmpstr (lrg_text_area_get_text (e.area), ==, " me");
	lrg_text_area_set_cursor (e.area, 3);
	g_assert_true (lrg_text_area_paste (e.area));
	g_assert_cmpstr (lrg_text_area_get_text (e.area), ==, " mecopy");

	/* the older keys do the same */
	lrg_text_area_select (e.area, 0, 3);
	send_key (e.canvas, GRL_KEY_INSERT, LRG_INPUT_MODIFIER_CTRL);
	lrg_text_area_set_cursor (e.area, 7);
	send_key (e.canvas, GRL_KEY_INSERT, LRG_INPUT_MODIFIER_SHIFT);
	g_assert_cmpstr (lrg_text_area_get_text (e.area), ==, " mecopy me");
	lrg_text_area_select (e.area, 0, 7);
	send_key (e.canvas, GRL_KEY_DELETE, LRG_INPUT_MODIFIER_SHIFT);
	g_assert_cmpstr (lrg_text_area_get_text (e.area), ==, " me");
	/* nothing selected: an ordinary Delete, the clipboard stays */
	lrg_text_area_set_cursor (e.area, 0);
	send_key (e.canvas, GRL_KEY_DELETE, LRG_INPUT_MODIFIER_SHIFT);
	send_key (e.canvas, GRL_KEY_INSERT, LRG_INPUT_MODIFIER_SHIFT);
	g_assert_cmpstr (lrg_text_area_get_text (e.area), ==, " mecopyme");

	/* Ctrl+letter is the letter of the layout: here C and V changed places */
	_lrg_platform_set_key_names (swapped_names);
	lrg_text_area_set_text (e.area, "one");
	lrg_text_area_select (e.area, 0, 3);
	send_key (e.canvas, GRL_KEY_V, LRG_INPUT_MODIFIER_CTRL);
	lrg_text_area_set_cursor (e.area, 3);
	send_key (e.canvas, GRL_KEY_C, LRG_INPUT_MODIFIER_CTRL);
	g_assert_cmpstr (lrg_text_area_get_text (e.area), ==, "oneone");
	_lrg_platform_set_key_names (NULL);

	/* what is pasted is cleaned: line ends, escapes, NULs */
	lrg_text_area_set_text (e.area, "");
	lrg_text_area_insert (e.area, "a\r\nb\rc\x1b[0m\x07");
	g_assert_cmpstr (lrg_text_area_get_text (e.area), ==, "a\nb\nc[0m");
	entry_down (&e);
}

static void
test_area_read_only (void)
{
	Entry  e;
	gfloat x;
	gfloat y;
	gfloat h;

	if (no_font ())
		return;
	entry_up (&e);
	lrg_text_area_set_editable (e.area, FALSE);
	lrg_text_area_set_text (e.area, "read the docs");
	lrg_text_layout_add_span (lrg_text_area_get_layout (e.area), 9, 13, LRG_TEXT_LAYOUT_STYLE_UNDERLINE, NULL, NULL,
	                          1.0f, "https://example.org");
	lrg_text_area_layout_changed (e.area);
	type_text (e.canvas, "x");
	send_key (e.canvas, GRL_KEY_BACKSPACE, LRG_INPUT_MODIFIER_NONE);
	send_key (e.canvas, GRL_KEY_ENTER, LRG_INPUT_MODIFIER_NONE);
	g_assert_cmpstr (lrg_text_area_get_text (e.area), ==, "read the docs");
	g_assert_false (lrg_text_area_paste (e.area));

	frames (e.canvas, 1);
	lrg_text_area_set_cursor (e.area, 11);
	lrg_text_area_get_cursor_rect (e.area, &x, &y, &h);
	pointer (e.canvas, x, y + h * 0.5f, FALSE, FALSE, FALSE);
	pointer (e.canvas, x, y + h * 0.5f, TRUE, TRUE, FALSE);
	g_assert_null (e.link);
	pointer (e.canvas, x, y + h * 0.5f, FALSE, FALSE, TRUE);
	g_assert_cmpstr (e.link, ==, "https://example.org");

	/* dragging over a link selects instead of following it */
	g_clear_pointer (&e.link, g_free);
	frames (e.canvas, 60);
	pointer (e.canvas, x, y + h * 0.5f, TRUE, TRUE, FALSE);
	pointer (e.canvas, x - 60.0f, y + h * 0.5f, FALSE, TRUE, FALSE);
	pointer (e.canvas, x - 60.0f, y + h * 0.5f, FALSE, FALSE, TRUE);
	g_assert_null (e.link);
	g_assert_true (lrg_text_area_get_selection (e.area, NULL, NULL));
	entry_down (&e);
}

static void
test_area_grows (void)
{
	Entry  e;
	gfloat one;
	gfloat many;

	if (no_font ())
		return;
	entry_up (&e);
	lrg_text_area_set_max_height (e.area, 120.0f);
	lrg_widget_get_preferred_size (LRG_WIDGET (e.area), NULL, &one);
	lrg_text_area_set_text (e.area, "1\n2\n3");
	lrg_widget_get_preferred_size (LRG_WIDGET (e.area), NULL, &many);
	g_assert_cmpfloat (many, >, one);
	lrg_text_area_set_text (e.area, "1\n2\n3\n4\n5\n6\n7\n8\n9\n10\n11\n12");
	lrg_widget_get_preferred_size (LRG_WIDGET (e.area), NULL, &many);
	g_assert_cmpfloat (many, ==, 120.0f);
	entry_down (&e);
}

/* ==========================================================================
 * Flow list
 * ========================================================================== */

#define TEST_TYPE_ITEM (test_item_get_type ())
G_DECLARE_FINAL_TYPE (TestItem, test_item, TEST, ITEM, GObject)

struct _TestItem
{
	GObject parent_instance;
	gfloat  height;
	guint   id;
};

G_DEFINE_FINAL_TYPE (TestItem, test_item, G_TYPE_OBJECT)

static void
test_item_class_init (TestItemClass *klass)
{
}

static void
test_item_init (TestItem *self)
{
}

typedef struct
{
	LrgCanvas   *canvas;
	LrgFlowList *list;
	GListStore  *store;
	guint        created;
	guint        rebound;
	gboolean     allow_rebind;
	guint        next_id;
} Flow;

static void
row_measure (LrgCustomWidget     *widget,
             gfloat               avail_width,
             gfloat               avail_height,
             LrgCustomWidgetSize *size,
             gpointer             user_data)
{
	size->height = TEST_ITEM (user_data)->height;
}

static const LrgCustomWidgetFuncs row_funcs = { row_measure, NULL, NULL, NULL, { NULL, NULL, NULL, NULL } };

static LrgWidget *
create_row (LrgFlowList *list,
            gpointer     item,
            gpointer     user_data)
{
	LrgCustomWidget *w = LRG_CUSTOM_WIDGET (lrg_custom_widget_new ());

	((Flow *) user_data)->created++;
	lrg_custom_widget_set_funcs (w, &row_funcs, g_object_ref (item), g_object_unref);
	return LRG_WIDGET (w);
}

static gboolean
rebind_row (LrgFlowList *list,
            LrgWidget   *row,
            gpointer     item,
            gpointer     user_data)
{
	Flow *f = user_data;

	f->rebound++;
	return f->allow_rebind;
}

static TestItem *
flow_item (Flow   *f,
           gfloat  height)
{
	TestItem *item = g_object_new (TEST_TYPE_ITEM, NULL);

	item->height = height;
	item->id = f->next_id++;
	return item;
}

static void
flow_add (Flow   *f,
          guint   position,
          gfloat  height)
{
	g_autoptr(TestItem) item = flow_item (f, height);

	g_list_store_insert (f->store, position, item);
}

static void
flow_up (Flow     *f,
         guint     n,
         gboolean  stick)
{
	guint i;

	memset (f, 0, sizeof (*f));
	f->canvas = lrg_canvas_new ();
	f->list = lrg_flow_list_new ();
	f->store = g_list_store_new (TEST_TYPE_ITEM);
	f->allow_rebind = TRUE;
	for (i = 0; i < n; i++)
		flow_add (f, i, 20.0f + (gfloat) (i % 7) * 11.0f);
	lrg_widget_set_size (LRG_WIDGET (f->canvas), 300.0f, 400.0f);
	lrg_container_add_child (LRG_CONTAINER (f->canvas), LRG_WIDGET (f->list));
	lrg_widget_set_size (LRG_WIDGET (f->list), 300.0f, 400.0f);
	lrg_flow_list_set_stick_to_end (f->list, stick);
	lrg_flow_list_set_row_spacing (f->list, 4.0f);
	lrg_flow_list_set_funcs (f->list, create_row, rebind_row, f, NULL);
	lrg_flow_list_set_model (f->list, G_LIST_MODEL (f->store));
	frames (f->canvas, 3);
}

static void
flow_down (Flow *f)
{
	g_clear_object (&f->list);
	g_clear_object (&f->canvas);
	g_clear_object (&f->store);
}

/* row_top: where an item's row is on the canvas */
static gfloat
row_top (Flow  *f,
         guint  index)
{
	LrgWidget *row = lrg_flow_list_get_row (f->list, index);

	g_assert_nonnull (row);
	g_assert_true (lrg_widget_get_visible (row));
	return lrg_widget_get_world_y (row);
}

/* check_rows: visible rows follow each other without gap or overlap */
static void
check_rows (Flow *f)
{
	guint first;
	guint last;
	guint i;

	g_assert_true (lrg_flow_list_get_visible_range (f->list, &first, &last));
	for (i = first; i < last; i++)
	{
		g_autoptr(TestItem) item = g_list_model_get_item (G_LIST_MODEL (f->store), i);

		g_assert_cmpfloat_with_epsilon (row_top (f, i + 1), row_top (f, i) + item->height + 4.0f, 1.01);
	}
}

static void
test_flow_virtual (void)
{
	Flow  f;
	guint first;
	guint last;

	flow_up (&f, 10000, FALSE);
	g_assert_cmpuint (f.created, <, 60);
	check_rows (&f);
	lrg_flow_list_get_visible_range (f.list, &first, &last);
	g_assert_cmpuint (first, ==, 0);
	g_assert_cmpfloat (row_top (&f, 0), ==, 0.0f);

	lrg_flow_list_scroll_to (f.list, 5000, 0.5f, FALSE);
	frames (f.canvas, 2);
	check_rows (&f);
	g_assert_cmpfloat (row_top (&f, 5000), >, 100.0f);
	g_assert_cmpfloat (row_top (&f, 5000), <, 300.0f);
	g_assert_cmpuint (lrg_flow_list_get_n_rows (f.list), <, 90);

	/* past either end: stops there */
	lrg_flow_list_scroll_by (f.list, 1e7f, FALSE);
	frames (f.canvas, 2);
	lrg_flow_list_scroll_to_end (f.list, FALSE);
	frames (f.canvas, 2);
	g_assert_true (lrg_flow_list_get_at_end (f.list));
	lrg_flow_list_get_visible_range (f.list, NULL, &last);
	g_assert_cmpuint (last, ==, 9999);
	check_rows (&f);
	lrg_flow_list_scroll_to (f.list, 0, 0.0f, FALSE);
	lrg_flow_list_scroll_by (f.list, -500.0f, FALSE);
	frames (f.canvas, 2);
	g_assert_cmpfloat (row_top (&f, 0), ==, 0.0f);
	flow_down (&f);
}

static void
test_flow_stick (void)
{
	Flow  f;
	guint last;
	guint first;
	guint i;

	flow_up (&f, 200, TRUE);
	g_assert_true (lrg_flow_list_get_at_end (f.list));
	lrg_flow_list_get_visible_range (f.list, NULL, &last);
	g_assert_cmpuint (last, ==, 199);

	/* appended while at the end: followed, once it has slid in */
	flow_add (&f, 200, 60.0f);
	frames (f.canvas, 90);
	lrg_flow_list_get_visible_range (f.list, NULL, &last);
	g_assert_cmpuint (last, ==, 200);
	g_assert_cmpfloat_with_epsilon (row_top (&f, 200), 340.0f, 1.01);
	g_assert_true (lrg_flow_list_get_at_end (f.list));

	/* appended while reading further up: nothing moves */
	lrg_flow_list_scroll_by (f.list, -900.0f, FALSE);
	frames (f.canvas, 2);
	g_assert_false (lrg_flow_list_get_at_end (f.list));
	lrg_flow_list_get_visible_range (f.list, &first, NULL);
	{
		gfloat before = row_top (&f, first);

		for (i = 0; i < 5; i++)
			flow_add (&f, 201 + i, 33.0f);
		frames (f.canvas, 30);
		g_assert_cmpfloat (row_top (&f, first), ==, before);
	}
	flow_down (&f);
}

/* Older history above, and rows that grow, never move what is read */
static void
test_flow_anchor (void)
{
	Flow   f;
	guint  first;
	gfloat before;
	guint  i;

	flow_up (&f, 100, TRUE);
	lrg_flow_list_scroll_to (f.list, 40, 0.0f, FALSE);
	frames (f.canvas, 2);
	lrg_flow_list_get_visible_range (f.list, &first, NULL);
	g_assert_cmpuint (first, ==, 40);
	before = row_top (&f, 42);
	for (i = 0; i < 50; i++)
		flow_add (&f, 0, 70.0f);
	frames (f.canvas, 3);
	g_assert_cmpfloat (row_top (&f, 92), ==, before);
	check_rows (&f);

	/* a picture arrives in a row below: rows above it stay */
	{
		g_autoptr(TestItem) item = g_list_model_get_item (G_LIST_MODEL (f.store), 93);

		item->height = 200.0f;
		lrg_widget_queue_layout (lrg_flow_list_get_row (f.list, 93));
		frames (f.canvas, 2);
		g_assert_cmpfloat (row_top (&f, 92), ==, before);
		check_rows (&f);
	}

	/* removing the rows being read lands on what follows */
	g_list_store_splice (f.store, 80, 40, NULL, 0);
	frames (f.canvas, 3);
	check_rows (&f);
	g_list_store_remove_all (f.store);
	frames (f.canvas, 2);
	g_assert_false (lrg_flow_list_get_visible_range (f.list, NULL, NULL));
	flow_down (&f);
}

static void
count_notify (GObject    *object,
              GParamSpec *pspec,
              guint      *count)
{
	(*count)++;
}

/* The day's divider stays the first row while older messages of the same day
 * come in below it: what is read keeps its place */
static void
test_flow_older_below_divider (void)
{
	Flow   f;
	guint  first;
	guint  last;
	gfloat before;
	guint  i;

	flow_up (&f, 60, TRUE);
	lrg_flow_list_scroll_to (f.list, 0, 0.0f, FALSE);
	frames (f.canvas, 2);
	g_assert_true (lrg_flow_list_get_visible_range (f.list, &first, &last));
	g_assert_cmpuint (first, ==, 0);
	g_assert_cmpuint (last, >, 4);
	before = row_top (&f, 3);

	{
		g_autoptr(GPtrArray) page = g_ptr_array_new_with_free_func (g_object_unref);

		for (i = 0; i < 40; i++)
			g_ptr_array_add (page, flow_item (&f, 25.0f + (gfloat) (i % 5) * 9.0f));
		g_list_store_splice (f.store, 1, 0, page->pdata, page->len);
	}
	frames (f.canvas, 3);
	g_assert_cmpfloat (row_top (&f, 43), ==, before);
	check_rows (&f);

	/* another page, while the first one is still scrolled through */
	lrg_flow_list_scroll_to (f.list, 0, 0.0f, FALSE);
	frames (f.canvas, 2);
	before = row_top (&f, 2);
	flow_add (&f, 1, 90.0f);
	flow_add (&f, 1, 30.0f);
	frames (f.canvas, 3);
	g_assert_cmpfloat (row_top (&f, 4), ==, before);

	/* a change that takes the last row away as well */
	lrg_flow_list_get_visible_range (f.list, &first, &last);
	g_list_store_splice (f.store, first + 1, last - first + 5, NULL, 0);
	frames (f.canvas, 3);
	check_rows (&f);
	flow_down (&f);
}

/* Every way of leaving and reaching the end is told, once */
static void
test_flow_at_end_notify (void)
{
	Flow  f;
	guint count = 0;

	flow_up (&f, 100, TRUE);
	g_signal_connect (f.list, "notify::at-end", G_CALLBACK (count_notify), &count);
	lrg_flow_list_scroll_to (f.list, 10, 0.0f, FALSE);
	g_assert_false (lrg_flow_list_get_at_end (f.list));
	g_assert_cmpuint (count, ==, 1);
	frames (f.canvas, 2);
	g_assert_cmpuint (count, ==, 1);
	lrg_flow_list_scroll_to_end (f.list, FALSE);
	g_assert_true (lrg_flow_list_get_at_end (f.list));
	g_assert_cmpuint (count, ==, 2);
	frames (f.canvas, 2);
	g_assert_cmpuint (count, ==, 2);

	/* the scrollbar: press on the thumb, drag it to the top */
	pointer (f.canvas, 296.0f, 390.0f, FALSE, FALSE, FALSE);
	pointer (f.canvas, 296.0f, 390.0f, TRUE, TRUE, FALSE);
	pointer (f.canvas, 296.0f, 5.0f, FALSE, TRUE, FALSE);
	g_assert_false (lrg_flow_list_get_at_end (f.list));
	g_assert_cmpuint (count, ==, 3);
	pointer (f.canvas, 296.0f, 5.0f, FALSE, FALSE, TRUE);
	frames (f.canvas, 2);
	g_assert_cmpuint (count, ==, 3);
	flow_down (&f);
}

/* A frame of a slow program: what happened to the button since the last one,
 * and where the pointer is by now */
static void
slow_frame (LrgCanvas *canvas,
            gfloat     x,
            gfloat     y,
            gboolean   down,
            gboolean   released)
{
	LrgCanvasInput input;

	lrg_canvas_input_init (&input);
	input.pointer_x = x;
	input.pointer_y = y;
	input.delta_time = 1.0f / 60.0f;
	if (down)
		input.buttons_down = LRG_CANVAS_BUTTON_MASK (GRL_MOUSE_BUTTON_LEFT);
	if (released)
		input.buttons_released = LRG_CANVAS_BUTTON_MASK (GRL_MOUSE_BUTTON_LEFT);
	lrg_canvas_input_apply_latch (&input);
	lrg_canvas_process_input (canvas, &input);
}

/* The thumb goes where the button was let go, not where the pointer went
 * afterwards, and is taken where the button went down */
static void
test_flow_slow_release (void)
{
	Flow  f;
	guint first, last, at;

	flow_up (&f, 100, TRUE);
	lrg_canvas_input_clear_latch ();

	/* pressed on the thumb, and off the list by the end of the frame */
	lrg_canvas_input_latch_button_at (GRL_MOUSE_BUTTON_LEFT, TRUE, 296.0f, 390.0f);
	slow_frame (f.canvas, 100.0f, 390.0f, TRUE, FALSE);
	slow_frame (f.canvas, 296.0f, 100.0f, TRUE, FALSE);
	frames (f.canvas, 1);
	g_assert_false (lrg_flow_list_get_at_end (f.list));
	g_assert_true (lrg_flow_list_get_visible_range (f.list, &first, &last));
	g_assert_cmpuint (first, >, 5);

	/* up to the top, let go, down to the bottom: all in one frame */
	lrg_canvas_input_latch_button_at (GRL_MOUSE_BUTTON_LEFT, FALSE, 296.0f, 5.0f);
	slow_frame (f.canvas, 296.0f, 395.0f, FALSE, TRUE);
	slow_frame (f.canvas, 296.0f, 395.0f, FALSE, FALSE);
	frames (f.canvas, 2);
	g_assert_true (lrg_flow_list_get_visible_range (f.list, &at, &last));
	g_assert_cmpuint (at, ==, 0);
	g_assert_false (lrg_flow_list_get_at_end (f.list));
	flow_down (&f);
}

static void
test_flow_rebind (void)
{
	Flow       f;
	LrgWidget *row;
	guint      created;

	flow_up (&f, 5, FALSE);
	row = lrg_flow_list_get_row (f.list, 2);
	created = f.created;
	g_list_model_items_changed (G_LIST_MODEL (f.store), 2, 1, 1);
	frames (f.canvas, 1);
	g_assert_cmpuint (f.rebound, ==, 1);
	g_assert_cmpuint (f.created, ==, created);
	g_assert_true (lrg_flow_list_get_row (f.list, 2) == row);
	f.allow_rebind = FALSE;
	g_list_model_items_changed (G_LIST_MODEL (f.store), 2, 1, 1);
	frames (f.canvas, 1);
	g_assert_cmpuint (f.created, ==, created + 1);
	flow_down (&f);
}

static void
test_flow_few_rows (void)
{
	Flow f;

	/* a short chat sits at the bottom, a short list at the top */
	flow_up (&f, 2, TRUE);
	g_assert_cmpfloat_with_epsilon (row_top (&f, 1), 400.0f - 31.0f, 1.01);
	flow_down (&f);
	flow_up (&f, 2, FALSE);
	g_assert_cmpfloat (row_top (&f, 0), ==, 0.0f);
	flow_down (&f);
}

static void
test_flow_glide (void)
{
	Flow   f;
	gfloat at;
	guint  i;

	flow_up (&f, 300, FALSE);
	lrg_flow_list_scroll_to (f.list, 20, 0.0f, TRUE);
	frames (f.canvas, 3);
	at = 0.0f;
	for (i = 0; i < 120; i++)
		frames (f.canvas, 1);
	at = row_top (&f, 20);
	g_assert_cmpfloat_with_epsilon (at, 0.0f, 1.01);
	flow_down (&f);
}

/* ==========================================================================
 * Particles
 * ========================================================================== */

static void
test_particles_paint (void)
{
	g_autoptr(LrgParticleSystem)  system = lrg_particle_system_new (32);
	g_autoptr(LrgParticleEmitter) emitter = lrg_particle_emitter_new ();
	g_autoptr(LrgPaintList)       list = lrg_paint_list_new ();
	gint                          glyph;

	lrg_particle_system_paint (system, list, LRG_PARTICLE_GLYPH_DOT);
	g_assert_cmpuint (lrg_paint_list_get_n_instances (list), ==, 0);

	lrg_particle_emitter_set_initial_lifetime (emitter, 5.0f, 5.0f);
	lrg_particle_emitter_set_initial_size (emitter, 2.0f, 4.0f);
	lrg_particle_system_add_emitter (system, emitter);
	lrg_particle_system_emit_at (system, 50.0f, 50.0f, 0.0f, 10);
	lrg_particle_system_update (system, 1.0f / 60.0f);
	g_assert_cmpuint (lrg_particle_system_get_active_count (system), >=, 10);
	for (glyph = LRG_PARTICLE_GLYPH_DOT; glyph <= LRG_PARTICLE_GLYPH_SHARD; glyph++)
	{
		lrg_paint_list_clear (list);
		lrg_particle_system_paint (system, list, (LrgParticleGlyph) glyph);
		g_assert_cmpuint (lrg_paint_list_get_n_instances (list), >=, 10);
		/* one batch: particles must not split the interface's drawing */
		g_assert_cmpuint (lrg_paint_list_get_n_commands (list), ==, 1);
	}
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);

	g_test_add_func ("/ui/text-layout/wrap", test_layout_wrap);
	g_test_add_func ("/ui/text-layout/long-words", test_layout_long_words);
	g_test_add_func ("/ui/text-layout/long-word-work", test_layout_long_word_work);
	g_test_add_func ("/ui/text-layout/soft-hyphen", test_layout_soft_hyphen);
	g_test_add_func ("/ui/text-layout/tabs", test_layout_tabs);
	g_test_add_func ("/ui/text-layout/spans", test_layout_spans);
	g_test_add_func ("/ui/text-layout/chips", test_layout_chips);
	g_test_add_func ("/ui/text-layout/covered-link", test_layout_covered_link);
	g_test_add_func ("/ui/text-layout/literal", test_layout_literal);
	g_test_add_func ("/ui/text-layout/hit-test", test_layout_hit_test);
	g_test_add_func ("/ui/text-layout/ranges", test_layout_ranges);
	g_test_add_func ("/ui/text-layout/max-lines", test_layout_max_lines);
	g_test_add_func ("/ui/text-layout/rtl", test_layout_rtl);
	g_test_add_func ("/ui/text-layout/many-spans", test_layout_many_spans);
	g_test_add_func ("/ui/text-layout/graphemes", test_graphemes);
	g_test_add_func ("/ui/text-area/typing", test_area_typing);
	g_test_add_func ("/ui/text-area/enter", test_area_enter);
	g_test_add_func ("/ui/text-area/moving", test_area_moving);
	g_test_add_func ("/ui/text-area/clipboard", test_area_clipboard);
	g_test_add_func ("/ui/text-area/read-only", test_area_read_only);
	g_test_add_func ("/ui/text-area/grows", test_area_grows);
	g_test_add_func ("/ui/flow-list/virtual", test_flow_virtual);
	g_test_add_func ("/ui/flow-list/stick", test_flow_stick);
	g_test_add_func ("/ui/flow-list/anchor", test_flow_anchor);
	g_test_add_func ("/ui/flow-list/older-below-divider", test_flow_older_below_divider);
	g_test_add_func ("/ui/flow-list/at-end-notify", test_flow_at_end_notify);
	g_test_add_func ("/ui/flow-list/slow-release", test_flow_slow_release);
	g_test_add_func ("/ui/flow-list/rebind", test_flow_rebind);
	g_test_add_func ("/ui/flow-list/few-rows", test_flow_few_rows);
	g_test_add_func ("/ui/flow-list/glide", test_flow_glide);
	g_test_add_func ("/particles/paint", test_particles_paint);

	return g_test_run ();
}
