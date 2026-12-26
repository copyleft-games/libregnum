/* test-ui-input.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Canvas-driven input tests. Every case feeds LrgCanvasInput frames
 * through lrg_canvas_process_input(), exactly as the real input loop
 * does, rather than hand-building events for one widget. That is what
 * catches routing bugs like button/x/y argument mix-ups.
 */

#include <glib.h>
#include <string.h>
#include <raylib.h>
#include <libregnum.h>

#include "core/lrg-platform-private.h"

/* ==========================================================================
 * Helpers
 * ========================================================================== */

typedef struct
{
    LrgCanvas *canvas;
} CanvasFixture;

static void
canvas_fixture_set_up (CanvasFixture *fixture,
                       gconstpointer  user_data)
{
    fixture->canvas = lrg_canvas_new ();
    lrg_widget_set_size (LRG_WIDGET (fixture->canvas), 800.0f, 600.0f);
}

static void
canvas_fixture_tear_down (CanvasFixture *fixture,
                          gconstpointer  user_data)
{
    g_clear_object (&fixture->canvas);
}

/* frame_pointer:
 * Builds a frame with the pointer at (@x, @y) and nothing else. */
static void
frame_pointer (LrgCanvasInput *input,
               gfloat          x,
               gfloat          y)
{
    lrg_canvas_input_init (input);
    input->pointer_x = x;
    input->pointer_y = y;
    input->delta_time = 1.0f / 60.0f;
}

/* click_at:
 * Feeds a full left click (press frame, release frame) at (@x, @y). */
static void
click_at (LrgCanvas *canvas,
          gfloat     x,
          gfloat     y)
{
    LrgCanvasInput input;

    frame_pointer (&input, x, y);
    lrg_canvas_process_input (canvas, &input);

    frame_pointer (&input, x, y);
    input.buttons_down = LRG_CANVAS_BUTTON_MASK (GRL_MOUSE_BUTTON_LEFT);
    input.buttons_pressed = LRG_CANVAS_BUTTON_MASK (GRL_MOUSE_BUTTON_LEFT);
    lrg_canvas_process_input (canvas, &input);

    frame_pointer (&input, x, y);
    input.buttons_released = LRG_CANVAS_BUTTON_MASK (GRL_MOUSE_BUTTON_LEFT);
    lrg_canvas_process_input (canvas, &input);
}

static void
on_clicked_count (LrgButton *button,
                  gpointer   user_data)
{
    gint *count = user_data;

    (*count)++;
}

/* ==========================================================================
 * Input frame
 * ========================================================================== */

static void
test_input_frame_init (void)
{
    LrgCanvasInput input;

    lrg_canvas_input_init (&input);
    g_assert_cmpuint (input.n_keys, ==, 0);
    g_assert_cmpuint (input.n_chars, ==, 0);
    g_assert_cmpuint (input.buttons_pressed, ==, 0);
    g_assert_cmpint (input.nav, ==, LRG_NAV_DIRECTION_NONE);
    g_assert_false (input.activate);
}

static void
test_input_frame_add_text (void)
{
    LrgCanvasInput input;

    lrg_canvas_input_init (&input);
    lrg_canvas_input_add_text (&input, "aÉ€");
    g_assert_cmpuint (input.n_chars, ==, 3);
    g_assert_cmpuint (input.chars[0], ==, 'a');
    g_assert_cmpuint (input.chars[1], ==, 0x00C9);
    g_assert_cmpuint (input.chars[2], ==, 0x20AC);
}

static void
test_input_frame_overflow (void)
{
    LrgCanvasInput input;
    guint          i;

    lrg_canvas_input_init (&input);
    for (i = 0; i < LRG_CANVAS_INPUT_MAX_KEYS + 5; i++)
    {
        lrg_canvas_input_add_key (&input, GRL_KEY_A);
        lrg_canvas_input_add_char (&input, 'a');
    }
    g_assert_cmpuint (input.n_keys, ==, LRG_CANVAS_INPUT_MAX_KEYS);
    g_assert_cmpuint (input.n_chars, ==, LRG_CANVAS_INPUT_MAX_KEYS);
}

static void
test_input_frame_boxed (void)
{
    g_autoptr(LrgCanvasInput) a = lrg_canvas_input_new ();
    g_autoptr(LrgCanvasInput) b = NULL;

    a->pointer_x = 12.0f;
    lrg_canvas_input_add_char (a, 'z');
    b = lrg_canvas_input_copy (a);
    g_assert_cmpfloat (b->pointer_x, ==, 12.0f);
    g_assert_cmpuint (b->chars[0], ==, 'z');
    g_assert_true (G_TYPE_IS_BOXED (LRG_TYPE_CANVAS_INPUT));
}

/* ==========================================================================
 * Regression: canvas click routing (button/x/y argument order)
 * ========================================================================== */

static void
test_canvas_click_reaches_button (CanvasFixture *fixture,
                                  gconstpointer  user_data)
{
    LrgButton *button;
    gint       clicks = 0;

    button = lrg_button_new ("Play");
    lrg_widget_set_position (LRG_WIDGET (button), 300.0f, 200.0f);
    lrg_widget_set_size (LRG_WIDGET (button), 120.0f, 40.0f);
    lrg_container_add_child (LRG_CONTAINER (fixture->canvas), LRG_WIDGET (button));
    g_signal_connect (button, "clicked", G_CALLBACK (on_clicked_count), &clicks);

    /* Away from x = 0 on purpose: with x and button swapped, a click
     * only "worked" when the pointer x truncated to 0 */
    click_at (fixture->canvas, 350.0f, 215.0f);
    g_assert_cmpint (clicks, ==, 1);

    /* A click outside does nothing */
    click_at (fixture->canvas, 50.0f, 50.0f);
    g_assert_cmpint (clicks, ==, 1);

    g_object_unref (button);
}

static void
test_canvas_right_click_is_not_left (CanvasFixture *fixture,
                                     gconstpointer  user_data)
{
    LrgButton      *button;
    LrgCanvasInput  input;
    gint            clicks = 0;

    button = lrg_button_new ("Menu");
    lrg_widget_set_position (LRG_WIDGET (button), 10.0f, 10.0f);
    lrg_widget_set_size (LRG_WIDGET (button), 100.0f, 30.0f);
    lrg_container_add_child (LRG_CONTAINER (fixture->canvas), LRG_WIDGET (button));
    g_signal_connect (button, "clicked", G_CALLBACK (on_clicked_count), &clicks);

    frame_pointer (&input, 40.0f, 20.0f);
    input.buttons_pressed = LRG_CANVAS_BUTTON_MASK (GRL_MOUSE_BUTTON_RIGHT);
    lrg_canvas_process_input (fixture->canvas, &input);
    frame_pointer (&input, 40.0f, 20.0f);
    input.buttons_released = LRG_CANVAS_BUTTON_MASK (GRL_MOUSE_BUTTON_RIGHT);
    lrg_canvas_process_input (fixture->canvas, &input);

    g_assert_cmpint (clicks, ==, 0);
    g_object_unref (button);
}

/* ==========================================================================
 * Regression: text input receives composed characters
 * ========================================================================== */

static void
test_canvas_text_input_utf8 (CanvasFixture *fixture,
                             gconstpointer  user_data)
{
    LrgTextInput   *entry;
    LrgCanvasInput  input;

    entry = lrg_text_input_new ();
    lrg_widget_set_position (LRG_WIDGET (entry), 100.0f, 100.0f);
    lrg_widget_set_size (LRG_WIDGET (entry), 200.0f, 32.0f);
    lrg_container_add_child (LRG_CONTAINER (fixture->canvas), LRG_WIDGET (entry));

    /* Click to focus */
    click_at (fixture->canvas, 150.0f, 110.0f);
    g_assert_true (lrg_canvas_get_focused_widget (fixture->canvas) == LRG_WIDGET (entry));

    /* Lowercase, uppercase and non-ASCII all arrive intact. The raw
     * key presses that accompany them must not insert anything. */
    frame_pointer (&input, 150.0f, 110.0f);
    lrg_canvas_input_add_key (&input, GRL_KEY_H);
    lrg_canvas_input_add_key (&input, GRL_KEY_I);
    lrg_canvas_input_add_text (&input, "hI ü€");
    lrg_canvas_process_input (fixture->canvas, &input);

    g_assert_cmpstr (lrg_text_input_get_text (entry), ==, "hI ü€");

    g_object_unref (entry);
}

static void
test_canvas_text_input_ignores_control_chars (CanvasFixture *fixture,
                                              gconstpointer  user_data)
{
    LrgTextInput   *entry;
    LrgCanvasInput  input;

    entry = lrg_text_input_new ();
    lrg_widget_set_size (LRG_WIDGET (entry), 200.0f, 32.0f);
    lrg_container_add_child (LRG_CONTAINER (fixture->canvas), LRG_WIDGET (entry));
    click_at (fixture->canvas, 10.0f, 10.0f);

    frame_pointer (&input, 10.0f, 10.0f);
    lrg_canvas_input_add_char (&input, 0x07);
    lrg_canvas_input_add_char (&input, 'k');
    lrg_canvas_process_input (fixture->canvas, &input);

    g_assert_cmpstr (lrg_text_input_get_text (entry), ==, "k");
    g_object_unref (entry);
}

static void
test_canvas_text_without_focus (CanvasFixture *fixture,
                                gconstpointer  user_data)
{
    LrgTextInput   *entry;
    LrgCanvasInput  input;
    const gchar    *text;

    entry = lrg_text_input_new ();
    lrg_widget_set_size (LRG_WIDGET (entry), 200.0f, 32.0f);
    lrg_container_add_child (LRG_CONTAINER (fixture->canvas), LRG_WIDGET (entry));

    /* No click: nothing is focused, typing goes nowhere */
    frame_pointer (&input, 10.0f, 10.0f);
    lrg_canvas_input_add_text (&input, "nope");
    lrg_canvas_process_input (fixture->canvas, &input);

    text = lrg_text_input_get_text (entry);
    g_assert_true (text == NULL || text[0] == '\0');
    g_object_unref (entry);
}


/* ==========================================================================
 * A recording widget
 * ========================================================================== */

#define TEST_TYPE_PROBE (test_probe_get_type ())
G_DECLARE_FINAL_TYPE (TestProbe, test_probe, TEST, PROBE, LrgContainer)

struct _TestProbe
{
	LrgContainer parent_instance;
	GString     *log;       /* shared, not owned */
	gchar       *tag;
	gboolean     consume;   /* return TRUE from handle_event */
	guint        tabs;      /* Tab KEY_DOWNs received (as the target) */
	guint        repeats;   /* auto-repeated KEY_DOWNs received */
	TestProbe   *popup;     /* shown anchored to us on a press, nullable */
};

G_DEFINE_FINAL_TYPE (TestProbe, test_probe, LRG_TYPE_CONTAINER)

static const gchar *
event_name (LrgUIEventType t)
{
	switch (t)
	{
	case LRG_UI_EVENT_MOUSE_MOVE: return "move";
	case LRG_UI_EVENT_MOUSE_BUTTON_DOWN: return "down";
	case LRG_UI_EVENT_MOUSE_BUTTON_UP: return "up";
	case LRG_UI_EVENT_KEY_DOWN: return "key";
	case LRG_UI_EVENT_FOCUS_IN: return "focus-in";
	case LRG_UI_EVENT_FOCUS_OUT: return "focus-out";
	case LRG_UI_EVENT_POINTER_ENTER: return "enter";
	case LRG_UI_EVENT_POINTER_LEAVE: return "leave";
	case LRG_UI_EVENT_ACTIVATE: return "activate";
	case LRG_UI_EVENT_CANCEL: return "cancel";
	case LRG_UI_EVENT_SCROLL: return "scroll";
	default: return "other";
	}
}

static gboolean
test_probe_handle_event (LrgWidget        *widget,
                         const LrgUIEvent *event)
{
	TestProbe *self = TEST_PROBE (widget);

	if (lrg_ui_event_get_event_type (event) == LRG_UI_EVENT_KEY_DOWN &&
	    lrg_ui_event_get_target (event) == widget)
	{
		if (lrg_ui_event_get_key (event) == GRL_KEY_TAB)
			self->tabs++;
		if (lrg_ui_event_get_repeat (event))
			self->repeats++;
	}
	if (self->popup != NULL && lrg_ui_event_get_event_type (event) == LRG_UI_EVENT_MOUSE_BUTTON_DOWN &&
	    lrg_widget_get_parent (LRG_WIDGET (self->popup)) == NULL)
		lrg_canvas_show_popup (LRG_CANVAS (lrg_widget_get_root (widget)), LRG_WIDGET (self->popup),
		                       widget, LRG_POPUP_PLACEMENT_BELOW, FALSE);

	if (self->log != NULL)
		g_string_append_printf (self->log, "%s:%s%s ", self->tag,
		                        event_name (lrg_ui_event_get_event_type (event)),
		                        lrg_ui_event_get_bubbling (event) ? "^" : "");
	return self->consume;
}

static void
test_probe_finalize (GObject *object)
{
	g_free (TEST_PROBE (object)->tag);
	G_OBJECT_CLASS (test_probe_parent_class)->finalize (object);
}

static void
test_probe_class_init (TestProbeClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = test_probe_finalize;
	LRG_WIDGET_CLASS (klass)->handle_event = test_probe_handle_event;
}

static void
test_probe_init (TestProbe *self)
{
}

static TestProbe *
probe_new (const gchar *tag,
           GString     *log,
           gfloat       x,
           gfloat       y,
           gfloat       w,
           gfloat       h,
           gboolean     focusable)
{
	TestProbe *p = g_object_new (TEST_TYPE_PROBE, NULL);

	p->tag = g_strdup (tag);
	p->log = log;
	lrg_widget_set_position (LRG_WIDGET (p), x, y);
	lrg_widget_set_size (LRG_WIDGET (p), w, h);
	lrg_widget_set_focusable (LRG_WIDGET (p), focusable);
	return p;
}

/* frame_key: one frame with a single key press */
static void
frame_key (LrgCanvas *canvas,
           GrlKey     key)
{
	LrgCanvasInput input;

	frame_pointer (&input, -50.0f, -50.0f);
	lrg_canvas_input_add_key (&input, key);
	lrg_canvas_process_input (canvas, &input);
}

/* frame_nav: one frame with a navigation request */
static void
frame_nav (LrgCanvas       *canvas,
           LrgNavDirection  nav)
{
	LrgCanvasInput input;

	frame_pointer (&input, -50.0f, -50.0f);
	input.nav = nav;
	lrg_canvas_process_input (canvas, &input);
}

static gboolean
log_has (GString     *log,
         const gchar *needle)
{
	return strstr (log->str, needle) != NULL;
}

/* ==========================================================================
 * Bubbling, capture, enter/leave
 * ========================================================================== */

static void
test_bubbling (CanvasFixture *fixture,
               gconstpointer  user_data)
{
	g_autoptr(GString) log = g_string_new (NULL);
	TestProbe         *outer = probe_new ("outer", log, 100, 100, 200, 200, FALSE);
	TestProbe         *inner = probe_new ("inner", log, 10, 10, 50, 50, FALSE);

	lrg_container_add_child (LRG_CONTAINER (outer), LRG_WIDGET (inner));
	lrg_container_add_child (LRG_CONTAINER (fixture->canvas), LRG_WIDGET (outer));

	/* Unhandled by inner: bubbles to outer (marked ^) */
	click_at (fixture->canvas, 120.0f, 120.0f);
	g_assert_true (log_has (log, "inner:down "));
	g_assert_true (log_has (log, "outer:down^ "));

	/* Handled by inner: outer never sees it */
	g_string_truncate (log, 0);
	inner->consume = TRUE;
	click_at (fixture->canvas, 120.0f, 120.0f);
	g_assert_true (log_has (log, "inner:down "));
	g_assert_false (log_has (log, "outer:down"));

	g_object_unref (inner);
	g_object_unref (outer);
}

static void
test_pointer_capture (CanvasFixture *fixture,
                      gconstpointer  user_data)
{
	g_autoptr(GString) log = g_string_new (NULL);
	TestProbe         *a = probe_new ("a", log, 0, 0, 100, 100, FALSE);
	TestProbe         *b = probe_new ("b", log, 200, 0, 100, 100, FALSE);
	LrgCanvasInput     input;

	a->consume = TRUE;
	b->consume = TRUE;
	lrg_container_add_child (LRG_CONTAINER (fixture->canvas), LRG_WIDGET (a));
	lrg_container_add_child (LRG_CONTAINER (fixture->canvas), LRG_WIDGET (b));

	/* Press on a, drag over b, release over b: a gets move and up */
	frame_pointer (&input, 50, 50);
	input.buttons_pressed = LRG_CANVAS_BUTTON_MASK (GRL_MOUSE_BUTTON_LEFT);
	lrg_canvas_process_input (fixture->canvas, &input);
	g_assert_true (lrg_widget_get_state_flags (LRG_WIDGET (a)) & LRG_WIDGET_STATE_PRESSED);

	g_string_truncate (log, 0);
	frame_pointer (&input, 250, 50);
	lrg_canvas_process_input (fixture->canvas, &input);
	g_assert_true (log_has (log, "a:move"));
	g_assert_false (log_has (log, "b:move"));
	/* Off the captured widget it no longer looks pressed */
	g_assert_false (lrg_widget_get_state_flags (LRG_WIDGET (a)) & LRG_WIDGET_STATE_PRESSED);

	frame_pointer (&input, 250, 50);
	input.buttons_released = LRG_CANVAS_BUTTON_MASK (GRL_MOUSE_BUTTON_LEFT);
	lrg_canvas_process_input (fixture->canvas, &input);
	g_assert_true (log_has (log, "a:up"));
	g_assert_false (log_has (log, "b:up"));

	/* Capture released: the next move goes to b */
	g_string_truncate (log, 0);
	frame_pointer (&input, 260, 50);
	lrg_canvas_process_input (fixture->canvas, &input);
	g_assert_true (log_has (log, "b:move"));

	g_object_unref (a);
	g_object_unref (b);
}

static void
test_enter_leave (CanvasFixture *fixture,
                  gconstpointer  user_data)
{
	g_autoptr(GString) log = g_string_new (NULL);
	TestProbe         *outer = probe_new ("outer", log, 0, 0, 300, 300, FALSE);
	TestProbe         *inner = probe_new ("inner", log, 10, 10, 50, 50, FALSE);
	LrgCanvasInput     input;

	lrg_container_add_child (LRG_CONTAINER (outer), LRG_WIDGET (inner));
	lrg_container_add_child (LRG_CONTAINER (fixture->canvas), LRG_WIDGET (outer));

	/* Entering inner enters outer first; both are HOVERED */
	frame_pointer (&input, 20, 20);
	lrg_canvas_process_input (fixture->canvas, &input);
	g_assert_cmpstr (log->str, ==, "outer:enter inner:enter inner:move outer:move^ ");
	g_assert_true (lrg_widget_get_state_flags (LRG_WIDGET (outer)) & LRG_WIDGET_STATE_HOVERED);
	g_assert_true (lrg_widget_get_state_flags (LRG_WIDGET (inner)) & LRG_WIDGET_STATE_HOVERED);
	g_assert_true (lrg_canvas_get_hovered_widget (fixture->canvas) == LRG_WIDGET (inner));

	/* Moving to outer only leaves inner (no FOCUS events any more) */
	g_string_truncate (log, 0);
	frame_pointer (&input, 200, 200);
	lrg_canvas_process_input (fixture->canvas, &input);
	g_assert_true (g_str_has_prefix (log->str, "inner:leave "));
	g_assert_false (log_has (log, "outer:leave"));
	g_assert_false (log_has (log, "focus"));
	g_assert_false (lrg_widget_get_state_flags (LRG_WIDGET (inner)) & LRG_WIDGET_STATE_HOVERED);

	/* Leaving everything */
	g_string_truncate (log, 0);
	frame_pointer (&input, 700, 500);
	lrg_canvas_process_input (fixture->canvas, &input);
	g_assert_true (log_has (log, "outer:leave"));
	g_assert_null (lrg_canvas_get_hovered_widget (fixture->canvas));

	g_object_unref (inner);
	g_object_unref (outer);
}

static void
test_pointer_transparent (CanvasFixture *fixture,
                          gconstpointer  user_data)
{
	TestProbe *under = probe_new ("under", NULL, 0, 0, 100, 100, FALSE);
	TestProbe *layer = probe_new ("layer", NULL, 0, 0, 800, 600, FALSE);
	TestProbe *chip = probe_new ("chip", NULL, 500, 500, 20, 20, FALSE);

	lrg_container_add_child (LRG_CONTAINER (layer), LRG_WIDGET (chip));
	lrg_container_add_child (LRG_CONTAINER (fixture->canvas), LRG_WIDGET (under));
	lrg_container_add_child (LRG_CONTAINER (fixture->canvas), LRG_WIDGET (layer));

	g_assert_true (lrg_canvas_widget_at_point (fixture->canvas, 50, 50) == LRG_WIDGET (layer));
	lrg_widget_set_pointer_transparent (LRG_WIDGET (layer), TRUE);
	g_assert_true (lrg_canvas_widget_at_point (fixture->canvas, 50, 50) == LRG_WIDGET (under));
	g_assert_true (lrg_canvas_widget_at_point (fixture->canvas, 505, 505) == LRG_WIDGET (chip));

	g_object_unref (under);
	g_object_unref (layer);
	g_object_unref (chip);
}

/* ==========================================================================
 * Focus
 * ========================================================================== */

static void
test_click_focus_and_visible (CanvasFixture *fixture,
                              gconstpointer  user_data)
{
	TestProbe *field = probe_new ("field", NULL, 0, 0, 100, 40, TRUE);
	TestProbe *icon = probe_new ("icon", NULL, 5, 5, 10, 10, FALSE);
	TestProbe *plain = probe_new ("plain", NULL, 300, 0, 100, 40, FALSE);

	lrg_container_add_child (LRG_CONTAINER (field), LRG_WIDGET (icon));
	lrg_container_add_child (LRG_CONTAINER (fixture->canvas), LRG_WIDGET (field));
	lrg_container_add_child (LRG_CONTAINER (fixture->canvas), LRG_WIDGET (plain));

	/* A click on a non-focusable child focuses its focusable ancestor,
	 * without a focus ring */
	click_at (fixture->canvas, 8, 8);
	g_assert_true (lrg_canvas_get_focused_widget (fixture->canvas) == LRG_WIDGET (field));
	g_assert_true (lrg_widget_get_state_flags (LRG_WIDGET (field)) & LRG_WIDGET_STATE_FOCUSED);
	g_assert_false (lrg_widget_get_state_flags (LRG_WIDGET (field)) & LRG_WIDGET_STATE_FOCUS_VISIBLE);

	/* Clicking something unfocusable clears focus */
	click_at (fixture->canvas, 350, 20);
	g_assert_null (lrg_canvas_get_focused_widget (fixture->canvas));
	g_assert_false (lrg_widget_get_state_flags (LRG_WIDGET (field)) & LRG_WIDGET_STATE_FOCUSED);

	/* Keyboard focus shows the ring */
	frame_nav (fixture->canvas, LRG_NAV_DIRECTION_NEXT);
	g_assert_true (lrg_canvas_get_focused_widget (fixture->canvas) == LRG_WIDGET (field));
	g_assert_true (lrg_widget_get_state_flags (LRG_WIDGET (field)) & LRG_WIDGET_STATE_FOCUS_VISIBLE);

	g_object_unref (field);
	g_object_unref (icon);
	g_object_unref (plain);
}

static void
test_tab_order (CanvasFixture *fixture,
                gconstpointer  user_data)
{
	TestProbe *a = probe_new ("a", NULL, 0, 0, 50, 20, TRUE);
	TestProbe *group = probe_new ("group", NULL, 0, 100, 300, 100, FALSE);
	TestProbe *b = probe_new ("b", NULL, 0, 0, 50, 20, TRUE);
	TestProbe *hidden = probe_new ("hidden", NULL, 60, 0, 50, 20, TRUE);
	TestProbe *disabled = probe_new ("disabled", NULL, 120, 0, 50, 20, TRUE);
	TestProbe *c = probe_new ("c", NULL, 0, 300, 50, 20, TRUE);

	lrg_widget_set_visible (LRG_WIDGET (hidden), FALSE);
	lrg_widget_set_enabled (LRG_WIDGET (disabled), FALSE);
	lrg_container_add_child (LRG_CONTAINER (group), LRG_WIDGET (b));
	lrg_container_add_child (LRG_CONTAINER (group), LRG_WIDGET (hidden));
	lrg_container_add_child (LRG_CONTAINER (group), LRG_WIDGET (disabled));
	lrg_container_add_child (LRG_CONTAINER (fixture->canvas), LRG_WIDGET (a));
	lrg_container_add_child (LRG_CONTAINER (fixture->canvas), LRG_WIDGET (group));
	lrg_container_add_child (LRG_CONTAINER (fixture->canvas), LRG_WIDGET (c));

	/* Depth-first, skipping hidden and disabled, wrapping both ways */
	frame_nav (fixture->canvas, LRG_NAV_DIRECTION_NEXT);
	g_assert_true (lrg_canvas_get_focused_widget (fixture->canvas) == LRG_WIDGET (a));
	frame_nav (fixture->canvas, LRG_NAV_DIRECTION_NEXT);
	g_assert_true (lrg_canvas_get_focused_widget (fixture->canvas) == LRG_WIDGET (b));
	frame_nav (fixture->canvas, LRG_NAV_DIRECTION_NEXT);
	g_assert_true (lrg_canvas_get_focused_widget (fixture->canvas) == LRG_WIDGET (c));
	frame_nav (fixture->canvas, LRG_NAV_DIRECTION_NEXT);
	g_assert_true (lrg_canvas_get_focused_widget (fixture->canvas) == LRG_WIDGET (a));
	frame_nav (fixture->canvas, LRG_NAV_DIRECTION_PREVIOUS);
	g_assert_true (lrg_canvas_get_focused_widget (fixture->canvas) == LRG_WIDGET (c));

	g_object_unref (a);
	g_object_unref (group);
	g_object_unref (b);
	g_object_unref (hidden);
	g_object_unref (disabled);
	g_object_unref (c);
}

/* frame_key_mods: one key press with modifiers held */
static void
frame_key_mods (LrgCanvas         *canvas,
                GrlKey             key,
                LrgInputModifiers  mods)
{
	LrgCanvasInput input;

	frame_pointer (&input, -50.0f, -50.0f);
	input.modifiers = mods;
	lrg_canvas_input_add_key (&input, key);
	lrg_canvas_process_input (canvas, &input);
}

/* Tab reaches a widget that accepts it; focus moves only when it
 * declines, and Ctrl+Tab always moves */
static void
test_accepts_tab (CanvasFixture *fixture,
                  gconstpointer  user_data)
{
	TestProbe *a = probe_new ("a", NULL, 0, 0, 50, 20, TRUE);
	TestProbe *b = probe_new ("b", NULL, 0, 100, 50, 20, TRUE);
	gboolean   prop;

	lrg_container_add_child (LRG_CONTAINER (fixture->canvas), LRG_WIDGET (a));
	lrg_container_add_child (LRG_CONTAINER (fixture->canvas), LRG_WIDGET (b));

	/* Defaults: class FALSE, instance follows the class */
	g_assert_false (lrg_widget_class_get_accepts_tab (LRG_WIDGET_GET_CLASS (a)));
	g_assert_false (lrg_widget_get_accepts_tab (LRG_WIDGET (a)));

	/* Not accepting: Tab never reaches a, focus moves */
	lrg_canvas_set_focused_widget (fixture->canvas, LRG_WIDGET (a));
	frame_key (fixture->canvas, GRL_KEY_TAB);
	g_assert_cmpuint (a->tabs, ==, 0);
	g_assert_true (lrg_canvas_get_focused_widget (fixture->canvas) == LRG_WIDGET (b));

	/* Accepting and handling: a keeps focus */
	g_object_set (a, "accepts-tab", TRUE, NULL);
	g_object_get (a, "accepts-tab", &prop, NULL);
	g_assert_true (prop);
	a->consume = TRUE;
	lrg_canvas_set_focused_widget (fixture->canvas, LRG_WIDGET (a));
	frame_key (fixture->canvas, GRL_KEY_TAB);
	g_assert_cmpuint (a->tabs, ==, 1);
	g_assert_true (lrg_canvas_get_focused_widget (fixture->canvas) == LRG_WIDGET (a));
	/* Shift+Tab too, and a hand-built nav request behaves the same */
	frame_key_mods (fixture->canvas, GRL_KEY_TAB, LRG_INPUT_MODIFIER_SHIFT);
	frame_nav (fixture->canvas, LRG_NAV_DIRECTION_NEXT);
	g_assert_cmpuint (a->tabs, ==, 3);
	g_assert_true (lrg_canvas_get_focused_widget (fixture->canvas) == LRG_WIDGET (a));

	/* Ctrl+Tab skips the widget */
	frame_key_mods (fixture->canvas, GRL_KEY_TAB, LRG_INPUT_MODIFIER_CTRL);
	g_assert_cmpuint (a->tabs, ==, 3);
	g_assert_true (lrg_canvas_get_focused_widget (fixture->canvas) == LRG_WIDGET (b));

	/* Accepting but declining (e.g. read-only): focus moves on */
	a->consume = FALSE;
	lrg_canvas_set_focused_widget (fixture->canvas, LRG_WIDGET (a));
	frame_key (fixture->canvas, GRL_KEY_TAB);
	g_assert_cmpuint (a->tabs, ==, 4);
	g_assert_true (lrg_canvas_get_focused_widget (fixture->canvas) == LRG_WIDGET (b));

	/* The text editor class accepts Tab by default */
	g_assert_true (lrg_widget_class_get_accepts_tab (g_type_class_peek (LRG_TYPE_TEXT_EDITOR) != NULL
	                                                 ? g_type_class_peek (LRG_TYPE_TEXT_EDITOR)
	                                                 : g_type_class_ref (LRG_TYPE_TEXT_EDITOR)));

	g_object_unref (a);
	g_object_unref (b);
}

/* Auto-repeated keys arrive flagged; they navigate but never activate
 * or cancel */
static void
test_key_repeat (CanvasFixture *fixture,
                 gconstpointer  user_data)
{
	g_autoptr(GString) log = g_string_new (NULL);
	TestProbe         *a = probe_new ("a", log, 0, 0, 50, 20, TRUE);
	TestProbe         *b = probe_new ("b", log, 0, 100, 50, 20, TRUE);
	LrgCanvasInput     input;

	lrg_container_add_child (LRG_CONTAINER (fixture->canvas), LRG_WIDGET (a));
	lrg_container_add_child (LRG_CONTAINER (fixture->canvas), LRG_WIDGET (b));
	lrg_canvas_set_focused_widget (fixture->canvas, LRG_WIDGET (a));

	/* Frame bookkeeping: the repeat bit follows the key's slot */
	lrg_canvas_input_init (&input);
	lrg_canvas_input_add_key (&input, GRL_KEY_A);
	lrg_canvas_input_add_key_repeat (&input, GRL_KEY_B);
	g_assert_cmpuint (input.n_keys, ==, 2);
	g_assert_cmpuint (input.keys_repeat, ==, 2u);

	/* A held Enter reaches the widget flagged, but does not activate */
	frame_pointer (&input, -50.0f, -50.0f);
	lrg_canvas_input_add_key_repeat (&input, GRL_KEY_ENTER);
	lrg_canvas_process_input (fixture->canvas, &input);
	g_assert_cmpuint (a->repeats, ==, 1);
	g_assert_false (log_has (log, "a:activate"));

	/* Fresh Enter activates */
	frame_key (fixture->canvas, GRL_KEY_ENTER);
	g_assert_true (log_has (log, "a:activate"));

	/* A held arrow still moves focus */
	frame_pointer (&input, -50.0f, -50.0f);
	lrg_canvas_input_add_key_repeat (&input, GRL_KEY_DOWN);
	lrg_canvas_process_input (fixture->canvas, &input);
	g_assert_true (lrg_canvas_get_focused_widget (fixture->canvas) == LRG_WIDGET (b));

	/* A held Escape does not cancel */
	g_string_truncate (log, 0);
	frame_pointer (&input, -50.0f, -50.0f);
	lrg_canvas_input_add_key_repeat (&input, GRL_KEY_ESCAPE);
	lrg_canvas_process_input (fixture->canvas, &input);
	g_assert_false (log_has (log, "cancel"));

	g_object_unref (a);
	g_object_unref (b);
}

/* A popup opened by the widget holding the pointer gets moves and the
 * release while the pointer is over it; elsewhere the capture keeps
 * them */
static void
test_capture_follows_popup (CanvasFixture *fixture,
                            gconstpointer  user_data)
{
	g_autoptr(GString) log = g_string_new (NULL);
	TestProbe         *a = probe_new ("a", log, 100, 100, 100, 40, FALSE);
	TestProbe         *p = probe_new ("p", log, 0, 0, 150, 100, FALSE);
	LrgCanvasInput     input;
	gfloat             px;
	gfloat             py;

	a->consume = TRUE;
	p->consume = TRUE;
	a->popup = p;
	lrg_container_add_child (LRG_CONTAINER (fixture->canvas), LRG_WIDGET (a));

	/* Press on a: it opens p below itself */
	click_at (fixture->canvas, -5.0f, -5.0f);
	frame_pointer (&input, 150, 120);
	input.buttons_down = LRG_CANVAS_BUTTON_MASK (GRL_MOUSE_BUTTON_LEFT);
	input.buttons_pressed = input.buttons_down;
	lrg_canvas_process_input (fixture->canvas, &input);
	g_assert_true (lrg_canvas_get_top_popup (fixture->canvas) == LRG_WIDGET (p));
	/* a handed the gesture on: it no longer looks pressed */
	g_assert_false (lrg_widget_get_state_flags (LRG_WIDGET (a)) & LRG_WIDGET_STATE_PRESSED);
	px = lrg_widget_get_world_x (LRG_WIDGET (p)) + 20.0f;
	py = lrg_widget_get_world_y (LRG_WIDGET (p)) + 20.0f;

	/* Over the popup: it gets the move */
	g_string_truncate (log, 0);
	frame_pointer (&input, px, py);
	input.buttons_down = LRG_CANVAS_BUTTON_MASK (GRL_MOUSE_BUTTON_LEFT);
	lrg_canvas_process_input (fixture->canvas, &input);
	g_assert_true (log_has (log, "p:move"));
	g_assert_false (log_has (log, "a:move"));

	/* Off everything: back to the capture */
	g_string_truncate (log, 0);
	frame_pointer (&input, 700, 500);
	input.buttons_down = LRG_CANVAS_BUTTON_MASK (GRL_MOUSE_BUTTON_LEFT);
	lrg_canvas_process_input (fixture->canvas, &input);
	g_assert_true (log_has (log, "a:move"));

	/* Release over the popup: the popup gets it, then the capture ends */
	g_string_truncate (log, 0);
	frame_pointer (&input, px, py);
	input.buttons_released = LRG_CANVAS_BUTTON_MASK (GRL_MOUSE_BUTTON_LEFT);
	lrg_canvas_process_input (fixture->canvas, &input);
	g_assert_true (log_has (log, "p:up"));
	g_assert_false (log_has (log, "a:up"));
	g_string_truncate (log, 0);
	frame_pointer (&input, 700, 500);
	lrg_canvas_process_input (fixture->canvas, &input);
	g_assert_false (log_has (log, "a:move"));

	lrg_canvas_dismiss_popup (fixture->canvas, LRG_WIDGET (p));
	lrg_canvas_update (fixture->canvas, 1.0f);
	a->popup = NULL;
	g_object_unref (a);
	g_object_unref (p);
}

static void
test_spatial_navigation (CanvasFixture *fixture,
                         gconstpointer  user_data)
{
	/*   [nw]        [ne]
	 *        [mid]
	 *   [sw]  [s]        */
	TestProbe *nw = probe_new ("nw", NULL, 0, 0, 40, 20, TRUE);
	TestProbe *ne = probe_new ("ne", NULL, 400, 0, 40, 20, TRUE);
	TestProbe *mid = probe_new ("mid", NULL, 200, 200, 40, 20, TRUE);
	TestProbe *sw = probe_new ("sw", NULL, 0, 400, 40, 20, TRUE);
	TestProbe *s = probe_new ("s", NULL, 210, 400, 40, 20, TRUE);

	lrg_container_add_child (LRG_CONTAINER (fixture->canvas), LRG_WIDGET (nw));
	lrg_container_add_child (LRG_CONTAINER (fixture->canvas), LRG_WIDGET (ne));
	lrg_container_add_child (LRG_CONTAINER (fixture->canvas), LRG_WIDGET (mid));
	lrg_container_add_child (LRG_CONTAINER (fixture->canvas), LRG_WIDGET (sw));
	lrg_container_add_child (LRG_CONTAINER (fixture->canvas), LRG_WIDGET (s));
	lrg_canvas_set_focused_widget (fixture->canvas, LRG_WIDGET (mid));

	/* Down prefers the widget in line (s) over the nearer-diagonal sw */
	frame_nav (fixture->canvas, LRG_NAV_DIRECTION_DOWN);
	g_assert_true (lrg_canvas_get_focused_widget (fixture->canvas) == LRG_WIDGET (s));

	/* Left from s: sw */
	frame_nav (fixture->canvas, LRG_NAV_DIRECTION_LEFT);
	g_assert_true (lrg_canvas_get_focused_widget (fixture->canvas) == LRG_WIDGET (sw));

	/* Up from sw: nw (straight up), not mid */
	frame_nav (fixture->canvas, LRG_NAV_DIRECTION_UP);
	g_assert_true (lrg_canvas_get_focused_widget (fixture->canvas) == LRG_WIDGET (nw));

	/* Nothing further up: focus stays */
	frame_nav (fixture->canvas, LRG_NAV_DIRECTION_UP);
	g_assert_true (lrg_canvas_get_focused_widget (fixture->canvas) == LRG_WIDGET (nw));

	/* Arrow keys do the same when unhandled */
	frame_key (fixture->canvas, GRL_KEY_RIGHT);
	g_assert_true (lrg_canvas_get_focused_widget (fixture->canvas) == LRG_WIDGET (ne));

	/* ...unless navigation is off */
	lrg_canvas_set_navigation_enabled (fixture->canvas, FALSE);
	frame_key (fixture->canvas, GRL_KEY_LEFT);
	g_assert_true (lrg_canvas_get_focused_widget (fixture->canvas) == LRG_WIDGET (ne));

	g_object_unref (nw);
	g_object_unref (ne);
	g_object_unref (mid);
	g_object_unref (sw);
	g_object_unref (s);
}

static void
test_arrows_handled_by_widget (CanvasFixture *fixture,
                               gconstpointer  user_data)
{
	g_autoptr(GString) log = g_string_new (NULL);
	TestProbe         *a = probe_new ("a", log, 0, 0, 40, 20, TRUE);
	TestProbe         *b = probe_new ("b", log, 100, 0, 40, 20, TRUE);

	a->consume = TRUE;
	lrg_container_add_child (LRG_CONTAINER (fixture->canvas), LRG_WIDGET (a));
	lrg_container_add_child (LRG_CONTAINER (fixture->canvas), LRG_WIDGET (b));
	lrg_canvas_set_focused_widget (fixture->canvas, LRG_WIDGET (a));

	/* A widget that consumes arrows keeps focus */
	frame_key (fixture->canvas, GRL_KEY_RIGHT);
	g_assert_true (lrg_canvas_get_focused_widget (fixture->canvas) == LRG_WIDGET (a));
	g_assert_true (log_has (log, "a:key"));

	g_object_unref (a);
	g_object_unref (b);
}

static void
on_cancel_count (LrgCanvas *canvas,
                 gpointer   user_data)
{
	(*(gint *) user_data)++;
}

static void
test_activate_and_cancel (CanvasFixture *fixture,
                          gconstpointer  user_data)
{
	g_autoptr(GString) log = g_string_new (NULL);
	TestProbe         *a = probe_new ("a", log, 0, 0, 40, 20, TRUE);
	LrgCanvasInput     input;
	gint               cancels = 0;

	lrg_container_add_child (LRG_CONTAINER (fixture->canvas), LRG_WIDGET (a));
	g_signal_connect (fixture->canvas, "cancel", G_CALLBACK (on_cancel_count), &cancels);
	lrg_canvas_set_focused_widget (fixture->canvas, LRG_WIDGET (a));

	/* Enter, Space and gamepad A activate, with a one-frame press */
	frame_key (fixture->canvas, GRL_KEY_ENTER);
	g_assert_true (log_has (log, "a:activate"));
	g_assert_true (lrg_widget_get_state_flags (LRG_WIDGET (a)) & LRG_WIDGET_STATE_PRESSED);
	frame_pointer (&input, -50, -50);
	lrg_canvas_process_input (fixture->canvas, &input);
	g_assert_false (lrg_widget_get_state_flags (LRG_WIDGET (a)) & LRG_WIDGET_STATE_PRESSED);

	g_string_truncate (log, 0);
	frame_pointer (&input, -50, -50);
	input.activate = TRUE;
	lrg_canvas_process_input (fixture->canvas, &input);
	g_assert_true (log_has (log, "a:activate"));

	/* Escape: CANCEL to the focus, then the canvas signal */
	g_string_truncate (log, 0);
	frame_key (fixture->canvas, GRL_KEY_ESCAPE);
	g_assert_true (log_has (log, "a:cancel"));
	g_assert_cmpint (cancels, ==, 1);

	/* Handled CANCEL does not reach the canvas */
	a->consume = TRUE;
	frame_pointer (&input, -50, -50);
	input.cancel = TRUE;
	lrg_canvas_process_input (fixture->canvas, &input);
	g_assert_cmpint (cancels, ==, 1);

	g_object_unref (a);
}

static void
test_focus_cleared_on_destroy (CanvasFixture *fixture,
                               gconstpointer  user_data)
{
	TestProbe *a = probe_new ("a", NULL, 0, 0, 40, 20, TRUE);

	lrg_container_add_child (LRG_CONTAINER (fixture->canvas), LRG_WIDGET (a));
	lrg_canvas_set_focused_widget (fixture->canvas, LRG_WIDGET (a));
	lrg_container_remove_child (LRG_CONTAINER (fixture->canvas), LRG_WIDGET (a));
	g_object_unref (a);

	/* Weak pointer: no dangling focus after the widget dies */
	g_assert_null (lrg_canvas_get_focused_widget (fixture->canvas));
	frame_nav (fixture->canvas, LRG_NAV_DIRECTION_NEXT);
}

static void
test_hidden_focus_dropped (CanvasFixture *fixture,
                           gconstpointer  user_data)
{
	g_autoptr(GString) log = g_string_new (NULL);
	TestProbe         *parent = probe_new ("parent", log, 0, 0, 200, 200, FALSE);
	TestProbe         *a = probe_new ("a", log, 0, 0, 40, 20, TRUE);

	lrg_container_add_child (LRG_CONTAINER (parent), LRG_WIDGET (a));
	lrg_container_add_child (LRG_CONTAINER (fixture->canvas), LRG_WIDGET (parent));
	lrg_canvas_set_focused_widget (fixture->canvas, LRG_WIDGET (a));

	/* Hiding the focus drops it on the next frame; keys reach nobody */
	lrg_widget_set_visible (LRG_WIDGET (a), FALSE);
	g_string_truncate (log, 0);
	frame_key (fixture->canvas, GRL_KEY_A);
	g_assert_null (lrg_canvas_get_focused_widget (fixture->canvas));
	g_assert_false (log_has (log, "parent:key"));

	g_object_unref (a);
	g_object_unref (parent);
}

/* ==========================================================================
 * Popups
 * ========================================================================== */

static void
test_place_popup_flips (void)
{
	gfloat            x;
	gfloat            y;
	LrgPopupPlacement used;

	/* Room below: stays below, left-aligned with the anchor */
	used = lrg_canvas_place_popup (800, 600, 100, 100, 80, 30, 120, 200,
	                               LRG_POPUP_PLACEMENT_BELOW, &x, &y);
	g_assert_cmpint (used, ==, LRG_POPUP_PLACEMENT_BELOW);
	g_assert_cmpfloat (x, ==, 100.0f);
	g_assert_cmpfloat (y, >, 130.0f);

	/* Near the bottom: flips above */
	used = lrg_canvas_place_popup (800, 600, 100, 500, 80, 30, 120, 200,
	                               LRG_POPUP_PLACEMENT_BELOW, &x, &y);
	g_assert_cmpint (used, ==, LRG_POPUP_PLACEMENT_ABOVE);
	g_assert_cmpfloat (y + 200.0f, <, 500.0f);

	/* Near the right edge: flips left */
	used = lrg_canvas_place_popup (800, 600, 700, 100, 80, 30, 150, 100,
	                               LRG_POPUP_PLACEMENT_RIGHT, &x, &y);
	g_assert_cmpint (used, ==, LRG_POPUP_PLACEMENT_LEFT);
	g_assert_cmpfloat (x + 150.0f, <, 700.0f);

	/* Clamped inside the canvas */
	lrg_canvas_place_popup (800, 600, 780, 100, 10, 10, 300, 100,
	                        LRG_POPUP_PLACEMENT_BELOW, &x, &y);
	g_assert_cmpfloat (x + 300.0f, <=, 800.0f);

	/* Centre */
	lrg_canvas_place_popup (800, 600, 0, 0, 0, 0, 200, 100, LRG_POPUP_PLACEMENT_CENTER, &x, &y);
	g_assert_cmpfloat (x, ==, 300.0f);
}

static void
on_dismissed_count (LrgCanvas *canvas,
                    LrgWidget *popup,
                    gpointer   user_data)
{
	(*(gint *) user_data)++;
}

static void
test_popup_light_dismiss (CanvasFixture *fixture,
                          gconstpointer  user_data)
{
	TestProbe *anchor = probe_new ("anchor", NULL, 100, 100, 80, 30, TRUE);
	TestProbe *popup = probe_new ("popup", NULL, 0, 0, 150, 100, FALSE);
	gint       dismissed = 0;
	gint       i;

	lrg_container_add_child (LRG_CONTAINER (fixture->canvas), LRG_WIDGET (anchor));
	g_signal_connect (fixture->canvas, "popup-dismissed", G_CALLBACK (on_dismissed_count), &dismissed);

	lrg_canvas_show_popup (fixture->canvas, LRG_WIDGET (popup), LRG_WIDGET (anchor),
	                       LRG_POPUP_PLACEMENT_BELOW, FALSE);
	g_assert_cmpuint (lrg_canvas_get_popup_count (fixture->canvas), ==, 1);
	g_assert_true (lrg_canvas_get_top_popup (fixture->canvas) == LRG_WIDGET (popup));
	g_assert_true (lrg_widget_get_state_flags (LRG_WIDGET (anchor)) & LRG_WIDGET_STATE_OPEN);
	g_assert_cmpfloat (lrg_widget_get_y (LRG_WIDGET (popup)), >, 130.0f);

	/* Popups are hit before the tree */
	g_assert_true (lrg_canvas_widget_at_point (fixture->canvas, 110, 150) == LRG_WIDGET (popup));

	/* A click elsewhere closes it */
	click_at (fixture->canvas, 600, 500);
	g_assert_cmpuint (lrg_canvas_get_popup_count (fixture->canvas), ==, 0);
	g_assert_cmpint (dismissed, ==, 1);
	g_assert_false (lrg_widget_get_state_flags (LRG_WIDGET (anchor)) & LRG_WIDGET_STATE_OPEN);

	/* The ghost fades, then the popup is released from the canvas */
	g_assert_nonnull (lrg_widget_get_parent (LRG_WIDGET (popup)));
	for (i = 0; i < 60; i++)
		lrg_canvas_update (fixture->canvas, 1.0f / 60.0f);
	g_assert_null (lrg_widget_get_parent (LRG_WIDGET (popup)));

	g_object_unref (anchor);
	g_object_unref (popup);
}

static void
test_popup_modal_traps (CanvasFixture *fixture,
                        gconstpointer  user_data)
{
	g_autoptr(GString) log = g_string_new (NULL);
	TestProbe         *behind = probe_new ("behind", log, 0, 0, 100, 100, TRUE);
	TestProbe         *dialog = probe_new ("dialog", log, 0, 0, 300, 200, FALSE);
	TestProbe         *ok = probe_new ("ok", log, 20, 20, 60, 30, TRUE);
	TestProbe         *no = probe_new ("no", log, 120, 20, 60, 30, TRUE);
	LrgPaintList      *list;
	guint              n_before;

	lrg_container_add_child (LRG_CONTAINER (dialog), LRG_WIDGET (ok));
	lrg_container_add_child (LRG_CONTAINER (dialog), LRG_WIDGET (no));
	lrg_container_add_child (LRG_CONTAINER (fixture->canvas), LRG_WIDGET (behind));

	list = lrg_canvas_record (fixture->canvas);
	n_before = lrg_paint_list_get_n_instances (list);

	lrg_canvas_show_popup (fixture->canvas, LRG_WIDGET (dialog), NULL,
	                       LRG_POPUP_PLACEMENT_CENTER, TRUE);

	/* Centred; first focusable inside takes focus */
	g_assert_cmpfloat (lrg_widget_get_x (LRG_WIDGET (dialog)), ==, 250.0f);
	g_assert_true (lrg_canvas_get_focused_widget (fixture->canvas) == LRG_WIDGET (ok));

	/* Clicks behind it reach nothing */
	g_string_truncate (log, 0);
	click_at (fixture->canvas, 50, 50);
	g_assert_false (log_has (log, "behind"));
	g_assert_cmpuint (lrg_canvas_get_popup_count (fixture->canvas), ==, 1);

	/* Tab cycles inside the dialog only */
	frame_nav (fixture->canvas, LRG_NAV_DIRECTION_NEXT);
	g_assert_true (lrg_canvas_get_focused_widget (fixture->canvas) == LRG_WIDGET (no));
	frame_nav (fixture->canvas, LRG_NAV_DIRECTION_NEXT);
	g_assert_true (lrg_canvas_get_focused_widget (fixture->canvas) == LRG_WIDGET (ok));

	/* The veil is painted under it */
	lrg_canvas_update (fixture->canvas, 0.5f);
	list = lrg_canvas_record (fixture->canvas);
	g_assert_cmpuint (lrg_paint_list_get_n_instances (list), >, n_before);

	/* Escape (unhandled) closes it */
	frame_key (fixture->canvas, GRL_KEY_ESCAPE);
	g_assert_cmpuint (lrg_canvas_get_popup_count (fixture->canvas), ==, 0);

	g_object_unref (behind);
	g_object_unref (dialog);
	g_object_unref (ok);
	g_object_unref (no);
}

static void
test_overlay_layer (CanvasFixture *fixture,
                    gconstpointer  user_data)
{
	g_autoptr(GString) log = g_string_new (NULL);
	TestProbe         *dialog = probe_new ("dialog", log, 0, 0, 300, 200, FALSE);
	TestProbe         *layer = probe_new ("layer", log, 0, 0, 800, 600, FALSE);
	TestProbe         *chip = probe_new ("chip", log, 700, 500, 60, 40, FALSE);

	lrg_widget_set_pointer_transparent (LRG_WIDGET (layer), TRUE);
	lrg_container_add_child (LRG_CONTAINER (layer), LRG_WIDGET (chip));
	lrg_canvas_add_overlay (fixture->canvas, LRG_WIDGET (layer));
	g_assert_cmpuint (lrg_canvas_get_n_overlays (fixture->canvas), ==, 1);
	g_assert_true (lrg_widget_get_root (LRG_WIDGET (chip)) == LRG_WIDGET (fixture->canvas));

	/* A modal popup swallows clicks outside it... except on the overlay */
	lrg_canvas_show_popup (fixture->canvas, LRG_WIDGET (dialog), NULL,
	                       LRG_POPUP_PLACEMENT_CENTER, TRUE);
	g_assert_true (lrg_canvas_widget_at_point (fixture->canvas, 720, 520) == LRG_WIDGET (chip));
	g_assert_null (lrg_canvas_widget_at_point (fixture->canvas, 20, 20));
	click_at (fixture->canvas, 720, 520);
	g_assert_true (log_has (log, "chip:down"));

	/* Focus navigation never lands on the overlay */
	lrg_widget_set_focusable (LRG_WIDGET (chip), TRUE);
	frame_nav (fixture->canvas, LRG_NAV_DIRECTION_NEXT);
	g_assert_true (lrg_canvas_get_focused_widget (fixture->canvas) != LRG_WIDGET (chip));

	lrg_canvas_remove_overlay (fixture->canvas, LRG_WIDGET (layer));
	g_assert_cmpuint (lrg_canvas_get_n_overlays (fixture->canvas), ==, 0);
	g_assert_null (lrg_widget_get_parent (LRG_WIDGET (layer)));

	g_object_unref (dialog);
	g_object_unref (layer);
	g_object_unref (chip);
}

static void
test_popup_stack_dismiss (CanvasFixture *fixture,
                          gconstpointer  user_data)
{
	TestProbe *a = probe_new ("a", NULL, 0, 0, 100, 100, FALSE);
	TestProbe *b = probe_new ("b", NULL, 0, 0, 100, 100, FALSE);
	TestProbe *c = probe_new ("c", NULL, 0, 0, 100, 100, FALSE);

	lrg_canvas_show_popup (fixture->canvas, LRG_WIDGET (a), NULL, LRG_POPUP_PLACEMENT_CENTER, FALSE);
	lrg_canvas_show_popup (fixture->canvas, LRG_WIDGET (b), NULL, LRG_POPUP_PLACEMENT_CENTER, FALSE);
	lrg_canvas_show_popup (fixture->canvas, LRG_WIDGET (c), NULL, LRG_POPUP_PLACEMENT_CENTER, FALSE);
	g_assert_cmpuint (lrg_canvas_get_popup_count (fixture->canvas), ==, 3);

	/* Dismissing b also closes c (opened after it) */
	lrg_canvas_dismiss_popup (fixture->canvas, LRG_WIDGET (b));
	g_assert_cmpuint (lrg_canvas_get_popup_count (fixture->canvas), ==, 1);
	g_assert_true (lrg_canvas_get_top_popup (fixture->canvas) == LRG_WIDGET (a));

	g_object_unref (a);
	g_object_unref (b);
	g_object_unref (c);
}

/* ==========================================================================
 * Main
 * ========================================================================== */

/* ==========================================================================
 * Input: the order of keys and characters
 * ========================================================================== */

/* tap: a key and what it types, as a window delivers them */
static void
tap (GrlKey   key,
     gunichar codepoint)
{
	lrg_canvas_input_latch_key (key, TRUE, LRG_INPUT_MODIFIER_NONE);
	if (codepoint != 0)
		lrg_canvas_input_latch_char (codepoint);
	lrg_canvas_input_latch_key (key, FALSE, LRG_INPUT_MODIFIER_NONE);
}

static void
on_submitted (LrgTextInput *entry,
              gchar       **sent)
{
	g_free (*sent);
	*sent = g_strdup (lrg_text_input_get_text (entry));
	lrg_text_input_set_text (entry, "");
}

/* A slow frame holds many keys: Enter sends all that was typed before it and
 * nothing typed after, and Backspace takes the letter before it */
static void
test_ordered_typing (CanvasFixture *fixture,
                     gconstpointer  user_data)
{
	LrgTextInput     *entry = lrg_text_input_new ();
	g_autofree gchar *sent = NULL;
	LrgCanvasInput    input;
	guint             i;

	lrg_container_add_child (LRG_CONTAINER (fixture->canvas), LRG_WIDGET (entry));
	lrg_canvas_set_focused_widget (fixture->canvas, LRG_WIDGET (entry));
	g_signal_connect (entry, "submitted", G_CALLBACK (on_submitted), &sent);

	lrg_canvas_input_clear_latch ();
	tap (GRL_KEY_O, 'o');
	tap (GRL_KEY_X, 'x');
	tap (GRL_KEY_BACKSPACE, 0);
	tap (GRL_KEY_K, 'k');
	tap (GRL_KEY_ENTER, 0);
	tap (GRL_KEY_N, 'n');
	frame_pointer (&input, -50.0f, -50.0f);
	lrg_canvas_input_apply_latch (&input);
	g_assert_cmpuint (input.n_events, ==, 16);
	g_assert_cmpuint (input.n_keys, ==, 6);
	g_assert_cmpuint (input.n_chars, ==, 4);
	lrg_canvas_process_input (fixture->canvas, &input);
	g_assert_cmpstr (sent, ==, "ok");
	g_assert_cmpstr (lrg_text_input_get_text (entry), ==, "n");

	/* more than the arrays hold, and more than one frame does */
	lrg_text_input_set_text (entry, "");
	for (i = 0; i < 60; i++)
		tap ((GrlKey) (GRL_KEY_A + i % 26), 'a' + i % 26);
	for (i = 0; i < 2; i++)
	{
		frame_pointer (&input, -50.0f, -50.0f);
		lrg_canvas_input_apply_latch (&input);
		g_assert_cmpuint (input.n_events, >, 0);
		g_assert_cmpuint (input.n_events, <=, LRG_CANVAS_INPUT_MAX_EVENTS);
		g_assert_cmpint (input.events[0].type, ==, LRG_CANVAS_INPUT_EVENT_KEY);
		lrg_canvas_process_input (fixture->canvas, &input);
	}
	g_assert_cmpstr (lrg_text_input_get_text (entry), ==,
	                 "abcdefghijklmnopqrstuvwxyzabcdefghijklmnopqrstuvwxyzabcdefgh");
	frame_pointer (&input, -50.0f, -50.0f);
	lrg_canvas_input_apply_latch (&input);
	g_assert_cmpuint (input.n_events, ==, 0);

	/* A program that knows only the arrays took out what it used */
	lrg_text_input_set_text (entry, "");
	tap (GRL_KEY_A, 'a');
	tap (GRL_KEY_B, 'b');
	tap (GRL_KEY_BACKSPACE, 0);
	frame_pointer (&input, -50.0f, -50.0f);
	lrg_canvas_input_apply_latch (&input);
	g_assert_cmpint (input.keys[2], ==, GRL_KEY_BACKSPACE);
	input.n_keys = 2;
	input.chars[0] = input.chars[1];
	input.n_chars = 1;
	lrg_canvas_process_input (fixture->canvas, &input);
	g_assert_cmpstr (lrg_text_input_get_text (entry), ==, "b");

	/* ... or everything, or put something in */
	for (i = 0; i < 40; i++)
		tap (GRL_KEY_A, 'a');
	frame_pointer (&input, -50.0f, -50.0f);
	lrg_canvas_input_apply_latch (&input);
	input.n_keys = input.n_chars = input.n_keys_released = 0;
	input.chars[input.n_chars++] = 'z';
	lrg_canvas_process_input (fixture->canvas, &input);
	g_assert_cmpstr (g_utf8_strrchr (lrg_text_input_get_text (entry), -1, 'z'), ==, "z");
	lrg_canvas_input_clear_latch ();

	g_object_unref (entry);
}

/* Every event has the modifiers of its own moment */
static void
test_event_modifiers (void)
{
	LrgCanvasInput      input;
	LrgCanvasInputEvent event;

	lrg_canvas_input_clear_latch ();
	lrg_canvas_input_latch_key (GRL_KEY_A, TRUE, LRG_INPUT_MODIFIER_SHIFT);
	lrg_canvas_input_latch_char ('A');
	lrg_canvas_input_latch_key (GRL_KEY_LEFT_CONTROL, TRUE, LRG_INPUT_MODIFIER_NONE);
	lrg_canvas_input_latch_key (GRL_KEY_ENTER, TRUE, LRG_INPUT_MODIFIER_CTRL);
	lrg_canvas_input_latch_key_repeat (GRL_KEY_ENTER, LRG_INPUT_MODIFIER_CTRL);
	lrg_canvas_input_latch_key_repeat (GRL_KEY_LEFT_CONTROL, LRG_INPUT_MODIFIER_CTRL);
	/* Windows and some X servers say Ctrl+Alt for AltGr: still text */
	lrg_canvas_input_latch_key (GRL_KEY_Q, TRUE,
	                            (LrgInputModifiers) (LRG_INPUT_MODIFIER_CTRL | LRG_INPUT_MODIFIER_ALT));
	lrg_canvas_input_latch_char ('@');
	lrg_canvas_input_init (&input);
	lrg_canvas_input_apply_latch (&input);

	g_assert_cmpuint (lrg_canvas_input_get_n_events (&input), ==, 7);
	g_assert_true (lrg_canvas_input_get_event (&input, 1, &event));
	g_assert_cmpint (event.type, ==, LRG_CANVAS_INPUT_EVENT_CHAR);
	g_assert_cmpuint (event.codepoint, ==, 'A');
	g_assert_cmpint (event.key, ==, GRL_KEY_NULL);
	g_assert_cmpuint (event.modifiers, ==, LRG_INPUT_MODIFIER_SHIFT);
	g_assert_true (lrg_canvas_input_get_event (&input, 3, &event));
	g_assert_cmpint (event.key, ==, GRL_KEY_ENTER);
	g_assert_cmpuint (event.modifiers, ==, LRG_INPUT_MODIFIER_CTRL);
	g_assert_false (event.repeat);
	g_assert_true (lrg_canvas_input_get_event (&input, 4, &event));
	g_assert_true (event.repeat);
	g_assert_cmpint (event.key, ==, GRL_KEY_ENTER);
	g_assert_true (lrg_canvas_input_get_event (&input, 6, &event));
	g_assert_cmpuint (event.modifiers, ==, LRG_INPUT_MODIFIER_NONE);
	g_assert_false (lrg_canvas_input_get_event (&input, 7, &event));

	/* the arrays are the same story, the repeat bit in its place */
	g_assert_cmpuint (input.n_keys, ==, 5);
	g_assert_cmpuint (input.keys_repeat, ==, 1u << 3);
	g_assert_cmpuint (input.modifiers, ==,
	                  LRG_INPUT_MODIFIER_SHIFT | LRG_INPUT_MODIFIER_CTRL | LRG_INPUT_MODIFIER_ALT);
}

/* Taking events out, of an ordered frame and of one filled by hand */
static void
test_remove_event (void)
{
	LrgCanvasInput      input;
	LrgCanvasInputEvent event;
	guint               round;

	for (round = 0; round < 2; round++)
	{
		guint n;
		guint i = 0;

		lrg_canvas_input_clear_latch ();
		lrg_canvas_input_init (&input);
		if (round == 0)
		{
			lrg_canvas_input_latch_key (GRL_KEY_J, TRUE, LRG_INPUT_MODIFIER_NONE);
			lrg_canvas_input_latch_char ('j');
			lrg_canvas_input_latch_key_repeat (GRL_KEY_K, LRG_INPUT_MODIFIER_NONE);
			lrg_canvas_input_latch_char ('k');
			lrg_canvas_input_latch_key (GRL_KEY_L, TRUE, LRG_INPUT_MODIFIER_NONE);
			lrg_canvas_input_latch_key_repeat (GRL_KEY_L, LRG_INPUT_MODIFIER_NONE);
			lrg_canvas_input_latch_key (GRL_KEY_L, FALSE, LRG_INPUT_MODIFIER_NONE);
			lrg_canvas_input_apply_latch (&input);
			g_assert_cmpuint (input.n_events, ==, 7);
		}
		else
		{
			lrg_canvas_input_add_key (&input, GRL_KEY_J);
			lrg_canvas_input_add_key_repeat (&input, GRL_KEY_K);
			lrg_canvas_input_add_key (&input, GRL_KEY_L);
			lrg_canvas_input_add_key_repeat (&input, GRL_KEY_L);
			lrg_canvas_input_add_key_release (&input, GRL_KEY_L);
			lrg_canvas_input_add_text (&input, "jk");
			g_assert_cmpuint (input.n_events, ==, 0);
		}

		/* j is used up: its press and its character */
		n = lrg_canvas_input_get_n_events (&input);
		g_assert_cmpuint (n, ==, 7);
		while (i < n)
		{
			g_assert_true (lrg_canvas_input_get_event (&input, i, &event));
			if (event.key == GRL_KEY_J || event.codepoint == 'j')
			{
				lrg_canvas_input_remove_event (&input, i);
				n--;
			}
			else
				i++;
		}
		g_assert_cmpuint (lrg_canvas_input_get_n_events (&input), ==, 5);
		g_assert_cmpuint (input.n_keys, ==, 3);
		g_assert_cmpint (input.keys[0], ==, GRL_KEY_K);
		g_assert_cmpint (input.keys[1], ==, GRL_KEY_L);
		g_assert_cmpint (input.keys[2], ==, GRL_KEY_L);
		/* K and the second L repeat, wherever they are now */
		g_assert_cmpuint (input.keys_repeat, ==, (1u << 0) | (1u << 2));
		g_assert_cmpuint (input.n_chars, ==, 1);
		g_assert_cmpuint (input.chars[0], ==, 'k');
		g_assert_cmpuint (input.n_keys_released, ==, 1);
		lrg_canvas_input_remove_event (&input, 99);
		while (lrg_canvas_input_get_n_events (&input) > 0)
			lrg_canvas_input_remove_event (&input, lrg_canvas_input_get_n_events (&input) - 1);
		g_assert_cmpuint (input.n_keys + input.n_chars + input.n_keys_released, ==, 0);
		g_assert_cmpuint (input.keys_repeat, ==, 0);
	}
}

static void
test_scroll_adds_up (void)
{
	LrgCanvasInput input;

	lrg_canvas_input_clear_latch ();
	lrg_canvas_input_latch_scroll (0.0f, 0.25f);
	lrg_canvas_input_latch_scroll (0.0f, 0.5f);
	lrg_canvas_input_latch_scroll (-1.0f, 0.0f);
	lrg_canvas_input_init (&input);
	input.wheel_x = -1.0f;   /* the last one, as raylib has it */
	lrg_canvas_input_apply_latch (&input);
	g_assert_cmpfloat (input.wheel_y, ==, 0.75f);
	g_assert_cmpfloat (input.wheel_x, ==, -1.0f);

	/* nothing latched: the device's value stands */
	lrg_canvas_input_init (&input);
	input.wheel_y = 2.0f;
	lrg_canvas_input_apply_latch (&input);
	g_assert_cmpfloat (input.wheel_y, ==, 2.0f);
}

static void
twice_and_ten (gfloat   *x,
               gfloat   *y,
               gpointer  user_data)
{
	*x = *x * 2.0f + 10.0f;
	*y = *y * 2.0f + 10.0f;
}

/* A frame with an edge has the pointer where it was at the edge */
static void
test_edge_position (void)
{
	const guint    left = LRG_CANVAS_BUTTON_MASK (GRL_MOUSE_BUTTON_LEFT);
	LrgCanvasInput input;

	/* let go at 20, 30, then moved on */
	lrg_canvas_input_clear_latch ();
	lrg_canvas_input_latch_button_at (GRL_MOUSE_BUTTON_LEFT, FALSE, 20.0f, 30.0f);
	frame_pointer (&input, 200.0f, 300.0f);
	input.buttons_released = left;
	lrg_canvas_input_apply_latch (&input);
	g_assert_cmpfloat (input.pointer_x, ==, 20.0f);
	g_assert_cmpfloat (input.pointer_y, ==, 30.0f);
	g_assert_cmpuint (input.buttons_pressed, ==, 0);

	/* the frame after it knows nothing of that */
	frame_pointer (&input, 200.0f, 300.0f);
	input.buttons_released = left;
	lrg_canvas_input_apply_latch (&input);
	g_assert_cmpfloat (input.pointer_x, ==, 200.0f);

	/* pressed, and dragged on within the frame */
	lrg_canvas_input_latch_button_at (GRL_MOUSE_BUTTON_LEFT, TRUE, 40.0f, 50.0f);
	frame_pointer (&input, 200.0f, 300.0f);
	input.buttons_down = input.buttons_pressed = left;
	lrg_canvas_input_apply_latch (&input);
	g_assert_cmpfloat (input.pointer_x, ==, 40.0f);
	g_assert_cmpfloat (input.pointer_y, ==, 50.0f);

	/* a click within the frame is where the button went down */
	lrg_canvas_input_latch_button_at (GRL_MOUSE_BUTTON_LEFT, TRUE, 60.0f, 70.0f);
	lrg_canvas_input_latch_button_at (GRL_MOUSE_BUTTON_LEFT, FALSE, 61.0f, 72.0f);
	frame_pointer (&input, 200.0f, 300.0f);
	lrg_canvas_input_apply_latch (&input);
	g_assert_cmpuint (input.buttons_pressed, ==, left);
	g_assert_cmpuint (input.buttons_released, ==, left);
	g_assert_cmpfloat (input.pointer_x, ==, 60.0f);
	g_assert_cmpfloat (input.pointer_y, ==, 70.0f);

	/* let go and pressed again: the press */
	lrg_canvas_input_latch_button_at (GRL_MOUSE_BUTTON_LEFT, FALSE, 60.0f, 70.0f);
	lrg_canvas_input_latch_button_at (GRL_MOUSE_BUTTON_LEFT, TRUE, 62.0f, 70.0f);
	frame_pointer (&input, 200.0f, 300.0f);
	input.buttons_down = left;
	lrg_canvas_input_apply_latch (&input);
	g_assert_cmpuint (input.buttons_pressed, ==, left);
	g_assert_cmpuint (input.buttons_released, ==, 0);
	g_assert_cmpfloat (input.pointer_x, ==, 62.0f);

	/* without a place, a button that does not exist, a release the frame
	 * does not have, a latch that was emptied: as the frame has it */
	lrg_canvas_input_latch_button (GRL_MOUSE_BUTTON_LEFT, TRUE);
	lrg_canvas_input_latch_button_at ((GrlMouseButton) 7, TRUE, 1.0f, 1.0f);
	lrg_canvas_input_latch_button_at (GRL_MOUSE_BUTTON_RIGHT, FALSE, 1.0f, 1.0f);
	frame_pointer (&input, 200.0f, 300.0f);
	lrg_canvas_input_apply_latch (&input);
	g_assert_cmpuint (input.buttons_pressed, ==, left);
	g_assert_cmpfloat (input.pointer_x, ==, 200.0f);
	lrg_canvas_input_latch_button_at (GRL_MOUSE_BUTTON_LEFT, FALSE, 1.0f, 1.0f);
	lrg_canvas_input_clear_latch ();
	frame_pointer (&input, 200.0f, 300.0f);
	input.buttons_released = left;
	lrg_canvas_input_apply_latch (&input);
	g_assert_cmpfloat (input.pointer_x, ==, 200.0f);

	/* mapped into the canvas as a polled position is */
	lrg_canvas_set_default_pointer_transform (twice_and_ten, NULL);
	lrg_canvas_input_latch_button_at (GRL_MOUSE_BUTTON_LEFT, TRUE, 5.0f, 6.0f);
	frame_pointer (&input, 200.0f, 300.0f);
	lrg_canvas_input_apply_latch (&input);
	lrg_canvas_set_default_pointer_transform (NULL, NULL);
	g_assert_cmpfloat (input.pointer_x, ==, 20.0f);
	g_assert_cmpfloat (input.pointer_y, ==, 22.0f);
}

/* A character that came is text, whatever the frame says is held */
static void
test_text_with_modifiers (CanvasFixture *fixture,
                          gconstpointer  user_data)
{
	static const LrgInputModifiers held[] = {
		LRG_INPUT_MODIFIER_ALT,
		LRG_INPUT_MODIFIER_CTRL,
		(LrgInputModifiers) (LRG_INPUT_MODIFIER_CTRL | LRG_INPUT_MODIFIER_ALT)
	};
	LrgTextInput  *entry = lrg_text_input_new ();
	LrgTextArea   *area = lrg_text_area_new ();
	LrgCanvasInput input;
	LrgWidget     *widgets[2];
	guint          w;
	guint          i;

	widgets[0] = LRG_WIDGET (entry);
	widgets[1] = LRG_WIDGET (area);
	for (w = 0; w < G_N_ELEMENTS (widgets); w++)
	{
		lrg_container_add_child (LRG_CONTAINER (fixture->canvas), widgets[w]);
		lrg_canvas_set_focused_widget (fixture->canvas, widgets[w]);
		for (i = 0; i < G_N_ELEMENTS (held); i++)
		{
			frame_pointer (&input, -50.0f, -50.0f);
			input.modifiers = held[i];
			lrg_canvas_input_add_char (&input, 0x20AC);
			lrg_canvas_process_input (fixture->canvas, &input);
		}
	}
	g_assert_cmpstr (lrg_text_input_get_text (entry), ==, "\xe2\x82\xac\xe2\x82\xac\xe2\x82\xac");
	g_assert_cmpstr (lrg_text_area_get_text (area), ==, "\xe2\x82\xac\xe2\x82\xac\xe2\x82\xac");
	for (w = 0; w < G_N_ELEMENTS (widgets); w++)
		g_object_unref (widgets[w]);
}

/* ==========================================================================
 * Input: letters where the layout has them
 * ========================================================================== */

static const gchar *test_layout[128];

static const gchar *
layout_name (GrlKey key)
{
	return (gint) key >= 0 && (gint) key < 128 ? test_layout[(gint) key] : NULL;
}

/* use_layout: @names are what the keys from A to Z type, NULL for a QWERTY */
static void
use_layout (const gchar * const *names)
{
	static const gchar *letters[] = {
		"a", "b", "c", "d", "e", "f", "g", "h", "i", "j", "k", "l", "m",
		"n", "o", "p", "q", "r", "s", "t", "u", "v", "w", "x", "y", "z"
	};
	guint i;

	memset (test_layout, 0, sizeof test_layout);
	for (i = 0; i < 26; i++)
		test_layout[GRL_KEY_A + i] = names != NULL ? names[i] : letters[i];
	_lrg_platform_set_key_names (layout_name);
}

static const gchar * const dvorak[] = {
	"a", "x", "j", "e", ".", "u", "i", "d", "c", "h", "t", "n", "m",
	"b", "r", "l", "'", "p", "o", "y", "g", "k", ",", "q", "f", ";"
};
static const gchar * const russian[] = {
	"\xd1\x84", "\xd0\xb8", "\xd1\x81", "\xd0\xb2", "\xd1\x83", "\xd0\xb0", "\xd0\xbf", "\xd1\x80",
	"\xd1\x88", "\xd0\xbe", "\xd0\xbb", "\xd0\xb4", "\xd1\x8c", "\xd1\x82", "\xd1\x89", "\xd0\xb7",
	"\xd0\xb9", "\xd0\xba", "\xd1\x8b", "\xd0\xb5", "\xd0\xb3", "\xd0\xbc", "\xd1\x86", "\xd1\x87",
	"\xd0\xbd", "\xd1\x8f"
};
/* Hebrew has signs in the places of Q and W, and no Latin letter at all */
static const gchar * const hebrew[] = {
	"\xd7\xa9", "\xd7\xa0", "\xd7\x91", "\xd7\x92", "\xd7\xa7", "\xd7\x9b", "\xd7\xa2", "\xd7\x99",
	"\xd7\x9f", "\xd7\x97", "\xd7\x9c", "\xd7\x9a", "\xd7\xa6", "\xd7\x9e", "\xd7\x9d", "\xd7\xa4",
	"/", "\xd7\xa8", "\xd7\x93", "\xd7\x90", "\xd7\x95", "\xd7\x94", "'", "\xd7\xa1",
	"\xd7\x98", "\xd7\x96"
};

static void
test_layout_keys (void)
{
	/* no window, no layout: the place */
	_lrg_platform_set_key_names (NULL);
	g_assert_cmpint (lrg_platform_get_layout_key (GRL_KEY_C), ==, GRL_KEY_C);
	g_assert_cmpint (lrg_platform_get_layout_key (GRL_KEY_ENTER), ==, GRL_KEY_ENTER);

	use_layout (NULL);
	g_assert_cmpint (lrg_platform_get_layout_key (GRL_KEY_Z), ==, GRL_KEY_Z);

	use_layout (dvorak);
	test_layout[GRL_KEY_COMMA] = "w";
	test_layout[GRL_KEY_ONE] = "1";
	g_assert_cmpint (lrg_platform_get_layout_key (GRL_KEY_I), ==, GRL_KEY_C);
	g_assert_cmpint (lrg_platform_get_layout_key (GRL_KEY_COMMA), ==, GRL_KEY_W);
	/* a sign there is not the letter that is elsewhere */
	g_assert_cmpint (lrg_platform_get_layout_key (GRL_KEY_Z), ==, GRL_KEY_SEMICOLON);
	g_assert_cmpint (lrg_platform_get_layout_key (GRL_KEY_ONE), ==, GRL_KEY_ONE);
	g_assert_cmpint (lrg_platform_get_layout_key (GRL_KEY_LEFT), ==, GRL_KEY_LEFT);

	use_layout (russian);
	g_assert_cmpint (lrg_platform_get_layout_key (GRL_KEY_C), ==, GRL_KEY_C);
	use_layout (hebrew);
	g_assert_cmpint (lrg_platform_get_layout_key (GRL_KEY_W), ==, GRL_KEY_W);
	_lrg_platform_set_key_names (NULL);
}

static void
test_layout_shortcuts (CanvasFixture *fixture,
                       gconstpointer  user_data)
{
	LrgTextInput *entry = lrg_text_input_new ();
	gint          a = -1;
	gint          b = -1;

	lrg_container_add_child (LRG_CONTAINER (fixture->canvas), LRG_WIDGET (entry));
	lrg_canvas_set_focused_widget (fixture->canvas, LRG_WIDGET (entry));
	use_layout (dvorak);
	test_layout[GRL_KEY_PERIOD] = "v";
	lrg_text_input_set_text (entry, "copy");
	lrg_text_input_select_all (entry);
	/* X is where others have B; the place of X types a Q */
	frame_key_mods (fixture->canvas, GRL_KEY_X, LRG_INPUT_MODIFIER_CTRL);
	g_assert_cmpstr (lrg_text_input_get_text (entry), ==, "copy");
	frame_key_mods (fixture->canvas, GRL_KEY_B, LRG_INPUT_MODIFIER_CTRL);
	g_assert_cmpstr (lrg_text_input_get_text (entry), ==, "");
	/* V is where others have the full stop */
	frame_key_mods (fixture->canvas, GRL_KEY_PERIOD, LRG_INPUT_MODIFIER_CTRL);
	g_assert_cmpstr (lrg_text_input_get_text (entry), ==, "copy");
	_lrg_platform_set_key_names (NULL);

	/* the older keys */
	lrg_text_input_select_all (entry);
	frame_key_mods (fixture->canvas, GRL_KEY_INSERT, LRG_INPUT_MODIFIER_CTRL);
	g_assert_cmpstr (lrg_text_input_get_text (entry), ==, "copy");
	lrg_text_input_set_cursor_position (entry, 4);
	frame_key_mods (fixture->canvas, GRL_KEY_INSERT, LRG_INPUT_MODIFIER_SHIFT);
	g_assert_cmpstr (lrg_text_input_get_text (entry), ==, "copycopy");
	lrg_text_input_set_selection (entry, 0, 2);
	lrg_text_input_get_selection (entry, &a, &b);
	g_assert_cmpint (b - a, ==, 2);
	frame_key_mods (fixture->canvas, GRL_KEY_DELETE, LRG_INPUT_MODIFIER_SHIFT);
	g_assert_cmpstr (lrg_text_input_get_text (entry), ==, "pycopy");
	frame_key_mods (fixture->canvas, GRL_KEY_INSERT, LRG_INPUT_MODIFIER_SHIFT);
	g_assert_cmpstr (lrg_text_input_get_text (entry), ==, "copycopy");
	g_object_unref (entry);
}

/* ==========================================================================
 * Input: a window after another
 * ========================================================================== */

/* raylib's GLFW, which libregnum exports */
extern void *glfwGetCurrentContext (void);
extern void *glfwSetMouseButtonCallback (void *window,
                                         void *callback);
typedef void (*CursorCallback) (void *window, double x, double y);
extern CursorCallback glfwSetCursorPosCallback (void *window, CursorCallback callback);

typedef void (*KeyCallback) (void *window, int key, int scancode, int action, int mods);
typedef void (*CharCallback) (void *window, unsigned int codepoint);
typedef void (*ScrollCallback) (void *window, double x, double y);
typedef void (*ButtonCallback) (void *window, int button, int action, int mods);
extern KeyCallback    glfwSetKeyCallback    (void *window, KeyCallback callback);
extern CharCallback   glfwSetCharCallback   (void *window, CharCallback callback);
extern ScrollCallback glfwSetScrollCallback (void *window, ScrollCallback callback);

/* window_key: what GLFW does when a key event arrives */
static void
window_key (int key,
            int action,
            int mods)
{
	void       *window = glfwGetCurrentContext ();
	KeyCallback now = glfwSetKeyCallback (window, NULL);

	glfwSetKeyCallback (window, now);
	now (window, key, 0, action, mods);
}

static void
window_char (unsigned int codepoint)
{
	void        *window = glfwGetCurrentContext ();
	CharCallback now = glfwSetCharCallback (window, NULL);

	glfwSetCharCallback (window, now);
	now (window, codepoint);
}

static void
window_scroll (double x,
               double y)
{
	void          *window = glfwGetCurrentContext ();
	ScrollCallback now = glfwSetScrollCallback (window, NULL);

	glfwSetScrollCallback (window, now);
	now (window, x, y);
}

static void
window_motion (double x,
               double y)
{
	void          *window = glfwGetCurrentContext ();
	CursorCallback now = glfwSetCursorPosCallback (window, NULL);

	glfwSetCursorPosCallback (window, now);
	now (window, x, y);
}

static void
window_button (int button,
               int action)
{
	void          *window = glfwGetCurrentContext ();
	ButtonCallback now = (ButtonCallback) glfwSetMouseButtonCallback (window, NULL);

	glfwSetMouseButtonCallback (window, (void *) now);
	now (window, button, action, 0);
}

#define PRESS   (1)
#define RELEASE (0)
#define REPEAT  (2)
#define MOD_ALT (4)

/* The whole way through a window's callbacks and raylib's state */
static void
test_input_window_events (void)
{
	LrgCanvasInput input;
	guint          i;

	if (g_getenv ("DISPLAY") == NULL)
	{
		g_test_skip ("no display");
		return;
	}
	SetTraceLogLevel (LOG_WARNING);
	SetConfigFlags (FLAG_WINDOW_HIDDEN);
	InitWindow (64, 64, "input");
	if (!IsWindowReady ())
	{
		g_test_skip ("no window");
		return;
	}
	lrg_canvas_input_poll (&input, 0.016f);

	/* right Alt as AltGr: GLFW does not count it among the modifiers */
	window_key (KEY_RIGHT_ALT, PRESS, 0);
	window_key (KEY_Q, PRESS, 0);
	window_char ('@');
	lrg_canvas_input_poll (&input, 0.016f);
	g_assert_true (IsKeyDown (KEY_RIGHT_ALT));
	g_assert_cmpuint (input.modifiers, ==, LRG_INPUT_MODIFIER_NONE);
	g_assert_cmpuint (input.n_events, ==, 3);
	g_assert_cmpuint (input.n_keys, ==, 2);
	g_assert_cmpuint (input.n_chars, ==, 1);
	PollInputEvents ();
	/* still held, and known by now */
	lrg_canvas_input_poll (&input, 0.016f);
	g_assert_cmpuint (input.modifiers, ==, LRG_INPUT_MODIFIER_NONE);
	/* with the left Alt it is one */
	window_key (KEY_LEFT_ALT, PRESS, 0);
	lrg_canvas_input_poll (&input, 0.016f);
	g_assert_cmpuint (input.modifiers, ==, LRG_INPUT_MODIFIER_ALT);
	window_key (KEY_LEFT_ALT, RELEASE, MOD_ALT);

	/* another layout, where the right one is an Alt like the left */
	window_key (KEY_X, PRESS, MOD_ALT);
	lrg_canvas_input_poll (&input, 0.016f);
	g_assert_cmpuint (input.modifiers, ==, LRG_INPUT_MODIFIER_ALT);
	PollInputEvents ();
	lrg_canvas_input_poll (&input, 0.016f);
	g_assert_cmpuint (input.modifiers, ==, LRG_INPUT_MODIFIER_ALT);
	/* a click tells as well as a key */
	{
		ButtonCallback now = (ButtonCallback) glfwSetMouseButtonCallback (glfwGetCurrentContext (), NULL);

		glfwSetMouseButtonCallback (glfwGetCurrentContext (), (void *) now);
		now (glfwGetCurrentContext (), 0, PRESS, 0);
		now (glfwGetCurrentContext (), 0, RELEASE, 0);
	}
	lrg_canvas_input_poll (&input, 0.016f);
	g_assert_cmpuint (input.modifiers, ==, LRG_INPUT_MODIFIER_NONE);
	/* losing the focus releases every key, without modifiers: no lesson */
	window_key (KEY_X, PRESS, MOD_ALT);
	window_key (KEY_X, RELEASE, 0);
	lrg_canvas_input_poll (&input, 0.016f);
	PollInputEvents ();
	lrg_canvas_input_poll (&input, 0.016f);
	g_assert_cmpuint (input.modifiers, ==, LRG_INPUT_MODIFIER_ALT);
	window_key (KEY_RIGHT_ALT, RELEASE, 0);
	window_key (KEY_Q, RELEASE, 0);
	PollInputEvents ();
	lrg_canvas_input_poll (&input, 0.016f);
	PollInputEvents ();

	/* more keys than raylib keeps, in order, once each */
	for (i = 0; i < 20; i++)
	{
		window_key (KEY_A + (int) i, PRESS, 0);
		window_char ('a' + i);
		window_key (KEY_A + (int) i, RELEASE, 0);
	}
	window_key (KEY_A, PRESS, 0);
	window_key (KEY_A, REPEAT, 0);
	window_key (KEY_A, REPEAT, 0);
	window_scroll (0.0, 1.0);
	window_scroll (0.0, 0.5);
	window_scroll (0.25, 0.0);
	lrg_canvas_input_poll (&input, 0.016f);
	g_assert_cmpuint (input.n_events, ==, 63);
	for (i = 0; i < 20; i++)
	{
		g_assert_cmpint (input.events[i * 3].key, ==, GRL_KEY_A + (gint) i);
		g_assert_cmpuint (input.events[i * 3 + 1].codepoint, ==, 'a' + i);
		g_assert_cmpint (input.events[i * 3 + 2].type, ==, LRG_CANVAS_INPUT_EVENT_KEY_RELEASE);
	}
	g_assert_false (input.events[60].repeat);
	g_assert_true (input.events[61].repeat);
	g_assert_true (input.events[62].repeat);
	g_assert_cmpfloat (input.wheel_y, ==, 1.5f);
	g_assert_cmpfloat (input.wheel_x, ==, 0.25f);

	/* press, motion, release, motion: each frame has the place of its edge,
	 * the next one that of the pointer */
	PollInputEvents ();
	window_motion (10.0, 11.0);
	window_button (0, PRESS);
	window_motion (20.0, 21.0);
	lrg_canvas_input_poll (&input, 0.016f);
	g_assert_cmpuint (input.buttons_pressed, ==, LRG_CANVAS_BUTTON_MASK (GRL_MOUSE_BUTTON_LEFT));
	g_assert_cmpfloat (input.pointer_x, ==, 10.0f);
	g_assert_cmpfloat (input.pointer_y, ==, 11.0f);
	PollInputEvents ();
	window_motion (30.0, 31.0);
	window_button (0, RELEASE);
	window_motion (40.0, 41.0);
	lrg_canvas_input_poll (&input, 0.016f);
	g_assert_cmpuint (input.buttons_released, ==, LRG_CANVAS_BUTTON_MASK (GRL_MOUSE_BUTTON_LEFT));
	g_assert_cmpuint (input.buttons_pressed, ==, 0);
	g_assert_cmpfloat (input.pointer_x, ==, 30.0f);
	g_assert_cmpfloat (input.pointer_y, ==, 31.0f);
	PollInputEvents ();
	lrg_canvas_input_poll (&input, 0.016f);
	g_assert_cmpuint (input.buttons_released, ==, 0);
	g_assert_cmpfloat (input.pointer_x, ==, 40.0f);
	g_assert_cmpfloat (input.pointer_y, ==, 41.0f);
	window_button (0, PRESS);
	lrg_canvas_input_poll (&input, 0.016f);

	/* off: raylib alone again */
	PollInputEvents ();
	lrg_canvas_input_set_latch_enabled (FALSE);
	window_button (0, RELEASE);
	window_motion (50.0, 51.0);
	window_key (KEY_B, PRESS, 0);
	window_char ('b');
	window_scroll (0.0, 1.0);
	lrg_canvas_input_poll (&input, 0.016f);
	g_assert_cmpuint (input.n_events, ==, 0);
	g_assert_cmpuint (input.n_chars, ==, 1);
	g_assert_cmpfloat (input.wheel_y, ==, 1.0f);
	g_assert_cmpuint (input.buttons_released, ==, LRG_CANVAS_BUTTON_MASK (GRL_MOUSE_BUTTON_LEFT));
	g_assert_cmpfloat (input.pointer_x, ==, 50.0f);
	lrg_canvas_input_set_latch_enabled (TRUE);
	CloseWindow ();
	lrg_canvas_input_detach_latch ();
}

/* What the window calls for a button now. */
static gpointer
button_callback (void)
{
	gpointer now = glfwSetMouseButtonCallback (glfwGetCurrentContext (), NULL);

	glfwSetMouseButtonCallback (glfwGetCurrentContext (), now);
	return now;
}

/* The next window often gets the address of the one that was closed: short
 * clicks are caught in it all the same. */
static void
test_input_reopened_window (void)
{
	gpointer last = NULL;
	guint    again = 0;
	guint    i;

	if (g_getenv ("DISPLAY") == NULL)
	{
		g_test_skip ("no display");
		return;
	}
	SetTraceLogLevel (LOG_WARNING);
	for (i = 0; i < 12; i++)
	{
		LrgCanvasInput input;
		gpointer       plain;

		SetConfigFlags (FLAG_WINDOW_HIDDEN);
		InitWindow (64, 64, "input");
		if (!IsWindowReady ())
		{
			g_test_skip ("no window");
			return;
		}
		again += last == glfwGetCurrentContext ();
		last = glfwGetCurrentContext ();
		plain = button_callback ();
		lrg_canvas_input_init (&input);
		lrg_canvas_input_poll (&input, 0.016f);
		g_assert_true (button_callback () != plain);
		CloseWindow ();
	}
	g_test_message ("%u of 11 windows had the address of the one before", again);
}

int
main (int   argc,
      char *argv[])
{
    g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/ui/input/reopened-window", test_input_reopened_window);
	g_test_add_func ("/ui/input/window-events", test_input_window_events);
	g_test_add_func ("/ui/input/edge-position", test_edge_position);
	g_test_add_func ("/ui/input/order/modifiers", test_event_modifiers);
	g_test_add_func ("/ui/input/order/remove", test_remove_event);
	g_test_add_func ("/ui/input/scroll-adds-up", test_scroll_adds_up);
	g_test_add_func ("/ui/input/layout/keys", test_layout_keys);

    g_test_add_func ("/ui/input/frame/init", test_input_frame_init);
    g_test_add_func ("/ui/input/frame/add-text", test_input_frame_add_text);
    g_test_add_func ("/ui/input/frame/overflow", test_input_frame_overflow);
    g_test_add_func ("/ui/input/frame/boxed", test_input_frame_boxed);

    g_test_add ("/ui/input/click/reaches-button", CanvasFixture, NULL,
                canvas_fixture_set_up, test_canvas_click_reaches_button,
                canvas_fixture_tear_down);
    g_test_add ("/ui/input/click/right-is-not-left", CanvasFixture, NULL,
                canvas_fixture_set_up, test_canvas_right_click_is_not_left,
                canvas_fixture_tear_down);

    g_test_add ("/ui/input/text/utf8", CanvasFixture, NULL,
                canvas_fixture_set_up, test_canvas_text_input_utf8,
                canvas_fixture_tear_down);
    g_test_add ("/ui/input/text/control-chars", CanvasFixture, NULL,
                canvas_fixture_set_up, test_canvas_text_input_ignores_control_chars,
                canvas_fixture_tear_down);
    g_test_add ("/ui/input/text/without-focus", CanvasFixture, NULL,
                canvas_fixture_set_up, test_canvas_text_without_focus,
                canvas_fixture_tear_down);

#define ADD(path, fn) \
    g_test_add (path, CanvasFixture, NULL, canvas_fixture_set_up, fn, canvas_fixture_tear_down)

    ADD ("/ui/input/order/typing", test_ordered_typing);
    ADD ("/ui/input/text/modifiers", test_text_with_modifiers);
    ADD ("/ui/input/layout/shortcuts", test_layout_shortcuts);
    ADD ("/ui/input/dispatch/bubbling", test_bubbling);
    ADD ("/ui/input/dispatch/capture", test_pointer_capture);
    ADD ("/ui/input/dispatch/enter-leave", test_enter_leave);
    ADD ("/ui/input/dispatch/pointer-transparent", test_pointer_transparent);
    ADD ("/ui/input/focus/click-and-visible", test_click_focus_and_visible);
    ADD ("/ui/input/focus/tab-order", test_tab_order);
    ADD ("/ui/input/focus/accepts-tab", test_accepts_tab);
    ADD ("/ui/input/keys/repeat", test_key_repeat);
    ADD ("/ui/input/popup/capture-follows-popup", test_capture_follows_popup);
    ADD ("/ui/input/focus/spatial", test_spatial_navigation);
    ADD ("/ui/input/focus/arrows-handled", test_arrows_handled_by_widget);
    ADD ("/ui/input/focus/activate-cancel", test_activate_and_cancel);
    ADD ("/ui/input/focus/weak", test_focus_cleared_on_destroy);
    ADD ("/ui/input/focus/hidden-dropped", test_hidden_focus_dropped);
    g_test_add_func ("/ui/input/popup/placement", test_place_popup_flips);
    ADD ("/ui/input/popup/light-dismiss", test_popup_light_dismiss);
    ADD ("/ui/input/popup/modal", test_popup_modal_traps);
    ADD ("/ui/input/popup/stack", test_popup_stack_dismiss);
    ADD ("/ui/input/popup/overlay-layer", test_overlay_layer);

#undef ADD

    return g_test_run ();
}
