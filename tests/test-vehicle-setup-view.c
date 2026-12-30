/* test-vehicle-setup-view.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The setup screen without a window: a mouse, a pad, resets, and the comparison.
 */

#include <string.h>

#include <libregnum.h>

typedef struct
{
	LrgCanvas           *canvas;
	LrgVehicleSetup     *setup;
	LrgVehicleSetupView *view;
	guint                applied;
} Screen;

static LrgMotorVehicleDef *
load (const gchar *name)
{
	g_autofree gchar   *file = g_strconcat (name, ".vehicle.yaml", NULL);
	g_autofree gchar   *path = g_test_build_filename (G_TEST_DIST, "..", "data", "vehicles", name, file, NULL);
	g_autoptr(GError)   error = NULL;
	LrgMotorVehicleDef *def = lrg_motor_vehicle_def_new_from_file (path, &error);

	g_assert_no_error (error);
	return def;
}

static void
on_apply (LrgVehicleSetupView *view,
          Screen              *screen)
{
	screen->applied++;
}

static void
begin (Screen      *screen,
       const gchar *name)
{
	g_autoptr(LrgMotorVehicleDef) def = load (name);

	screen->applied = 0;
	screen->setup = lrg_vehicle_setup_new (def);
	screen->view = lrg_vehicle_setup_view_new (screen->setup);
	g_signal_connect (screen->view, "apply", G_CALLBACK (on_apply), screen);
	screen->canvas = lrg_canvas_new ();
	lrg_widget_set_size (LRG_WIDGET (screen->canvas), 1920.0f, 1080.0f);
	lrg_widget_set_size (LRG_WIDGET (screen->view), 1920.0f, 1080.0f);
	lrg_container_add_child (LRG_CONTAINER (screen->canvas), LRG_WIDGET (screen->view));
	(void) lrg_canvas_record (screen->canvas);
}

static void
end (Screen *screen)
{
	g_clear_object (&screen->canvas);
	g_assert_finalize_object (screen->view);
	g_assert_finalize_object (screen->setup);
}

static void
send (Screen          *screen,
      LrgNavDirection  nav,
      gboolean         activate,
      GrlKey           key)
{
	LrgCanvasInput input;

	lrg_canvas_input_init (&input);
	input.pointer_x = input.pointer_y = -10.0f;
	input.delta_time = 1.0f / 60.0f;
	input.nav = nav;
	input.activate = activate;
	if (key != GRL_KEY_NULL)
		lrg_canvas_input_add_key (&input, key);
	lrg_canvas_process_input (screen->canvas, &input);
	(void) lrg_canvas_record (screen->canvas);
}

static void
click (Screen *screen,
       gfloat  x,
       gfloat  y)
{
	guint i;

	for (i = 0; i < 3; i++)
	{
		LrgCanvasInput input;

		lrg_canvas_input_init (&input);
		input.pointer_x = x;
		input.pointer_y = y;
		input.delta_time = 1.0f / 60.0f;
		if (i == 1)
			input.buttons_down = input.buttons_pressed = LRG_CANVAS_BUTTON_MASK (GRL_MOUSE_BUTTON_LEFT);
		if (i == 2)
			input.buttons_released = LRG_CANVAS_BUTTON_MASK (GRL_MOUSE_BUTTON_LEFT);
		lrg_canvas_process_input (screen->canvas, &input);
	}
	(void) lrg_canvas_record (screen->canvas);
}

/* The visible button with this text, anywhere below @from. */
static LrgWidget *
find_button (LrgWidget   *from,
             const gchar *text)
{
	GList *l;

	if (LRG_IS_BUTTON (from) && g_strcmp0 (lrg_button_get_text (LRG_BUTTON (from)), text) == 0)
		return from;
	if (!LRG_IS_CONTAINER (from))
		return NULL;
	for (l = lrg_container_get_children (LRG_CONTAINER (from)); l != NULL; l = l->next)
	{
		LrgWidget *found = find_button (LRG_WIDGET (l->data), text);

		if (found != NULL)
			return found;
	}
	return NULL;
}

static void
click_widget (Screen    *screen,
              LrgWidget *widget,
              gfloat     along)
{
	g_assert_nonnull (widget);
	g_assert_cmpfloat (lrg_widget_get_width (widget), >, 0.0f);
	click (screen, lrg_widget_get_world_x (widget) + along * lrg_widget_get_width (widget),
	       lrg_widget_get_world_y (widget) + 0.5f * lrg_widget_get_height (widget));
}

/* Every item of every shipped kind of vehicle has a control that shows its value, and
 * showing it sets nothing. */
static void
test_rows (void)
{
	const gchar *names[] = { "coupe", "hatchback", "offroader", "truck6x6", "dragster" };
	guint        v, i;

	for (v = 0; v < G_N_ELEMENTS (names); v++)
	{
		Screen screen;

		begin (&screen, names[v]);
		g_assert_true (lrg_vehicle_setup_view_get_setup (screen.view) == screen.setup);
		for (i = 0; i < lrg_vehicle_setup_get_n_items (screen.setup); i++)
		{
			LrgVehicleSetupItem item;
			LrgWidget          *control;

			g_assert_true (lrg_vehicle_setup_get_item (screen.setup, i, &item));
			control = lrg_vehicle_setup_view_get_control (screen.view, item.name);
			g_assert_true (lrg_vehicle_setup_view_show (screen.view, item.group));
			g_assert_cmpfloat_with_epsilon (lrg_slider_get_value (LRG_SLIDER (control)), item.usual, 0.51 * item.step);
		}
		g_assert_cmpuint (lrg_vehicle_setup_get_n_set (screen.setup), ==, 0);
		g_assert_null (lrg_vehicle_setup_view_get_control (screen.view, "wings"));
		g_assert_false (lrg_vehicle_setup_view_show (screen.view, "Wings"));
		end (&screen);
	}
}

static void
test_mouse (void)
{
	Screen              screen;
	LrgVehicleSetupItem item;
	LrgWidget          *bar;

	begin (&screen, "coupe");
	g_assert_true (lrg_vehicle_setup_view_show (screen.view, "Rear axle"));
	(void) lrg_canvas_record (screen.canvas);
	bar = lrg_vehicle_setup_view_get_control (screen.view, "axle:1/bar");
	(void) lrg_vehicle_setup_get_item (screen.setup, (guint) lrg_vehicle_setup_find (screen.setup, "axle:1/bar"), &item);
	click_widget (&screen, bar, 0.5f);
	g_assert_true (lrg_vehicle_setup_is_set (screen.setup, "axle:1/bar"));
	g_assert_cmpfloat_with_epsilon (lrg_vehicle_setup_get_value (screen.setup, "axle:1/bar"), 0.5 * (item.least + item.most), 1.1 * item.step);
	g_assert_cmpuint (lrg_vehicle_setup_get_n_set (screen.setup), ==, 1);
	/* both ends stay in the bounds */
	click_widget (&screen, bar, 0.999f);
	g_assert_cmpfloat (lrg_vehicle_setup_get_value (screen.setup, "axle:1/bar"), >, item.most - 2.0 * item.step);
	click_widget (&screen, bar, 0.001f);
	g_assert_cmpfloat (lrg_vehicle_setup_get_value (screen.setup, "axle:1/bar"), <, item.least + 2.0 * item.step);

	/* the row's own button: the last thing in the row */
	click (&screen, lrg_widget_get_world_x (bar) + lrg_widget_get_width (bar) + 12.0f + 110.0f + 12.0f + 38.0f,
	       lrg_widget_get_world_y (bar) + 0.5f * lrg_widget_get_height (bar));
	g_assert_false (lrg_vehicle_setup_is_set (screen.setup, "axle:1/bar"));
	g_assert_cmpfloat_with_epsilon (lrg_slider_get_value (LRG_SLIDER (bar)), item.usual, 0.51 * item.step);

	/* the row follows the setup, and all of it goes back */
	g_assert_true (lrg_vehicle_setup_set_value (screen.setup, "axle:1/bar", 9.0, NULL));
	g_assert_true (lrg_vehicle_setup_set_value (screen.setup, "axle:1/sharing", 0.0, NULL));
	g_assert_cmpfloat (lrg_slider_get_value (LRG_SLIDER (bar)), ==, 9.0);
	g_assert_cmpfloat (lrg_slider_get_value (LRG_SLIDER (lrg_vehicle_setup_view_get_control (screen.view, "axle:1/sharing"))), ==, 0.0);
	click_widget (&screen, find_button (LRG_WIDGET (screen.view), "Reset all"), 0.5f);
	g_assert_cmpuint (lrg_vehicle_setup_get_n_set (screen.setup), ==, 0);
	/* one with choices */
	lrg_slider_set_value (LRG_SLIDER (lrg_vehicle_setup_view_get_control (screen.view, "axle:1/sharing")), 0.0);
	g_assert_cmpuint (lrg_vehicle_setup_get_n_set (screen.setup), ==, 1);
	click_widget (&screen, find_button (LRG_WIDGET (screen.view), "Drive with it"), 0.5f);
	g_assert_cmpuint (screen.applied, ==, 1);
	end (&screen);
}

/* A stick and one button do all of it. */
static void
test_pad (void)
{
	Screen     screen;
	LrgWidget *spring;
	gdouble    usual;
	guint      i;

	begin (&screen, "coupe");
	g_assert_true (lrg_vehicle_setup_view_show (screen.view, "Rear axle"));
	(void) lrg_canvas_record (screen.canvas);
	spring = lrg_vehicle_setup_view_get_control (screen.view, "axle:1/spring");
	usual = lrg_vehicle_setup_get_value (screen.setup, "axle:1/spring");
	lrg_canvas_set_focused_widget (screen.canvas, spring);
	send (&screen, LRG_NAV_DIRECTION_RIGHT, FALSE, GRL_KEY_NULL);
	send (&screen, LRG_NAV_DIRECTION_RIGHT, FALSE, GRL_KEY_NULL);
	g_assert_cmpfloat (lrg_vehicle_setup_get_value (screen.setup, "axle:1/spring"), >, usual);
	send (&screen, LRG_NAV_DIRECTION_NONE, TRUE, GRL_KEY_NULL);
	g_assert_false (lrg_vehicle_setup_is_set (screen.setup, "axle:1/spring"));
	send (&screen, LRG_NAV_DIRECTION_LEFT, FALSE, GRL_KEY_NULL);
	g_assert_cmpfloat (lrg_vehicle_setup_get_value (screen.setup, "axle:1/spring"), <, usual);
	send (&screen, LRG_NAV_DIRECTION_NONE, FALSE, GRL_KEY_BACKSPACE);
	g_assert_false (lrg_vehicle_setup_is_set (screen.setup, "axle:1/spring"));

	/* down through the rows */
	send (&screen, LRG_NAV_DIRECTION_DOWN, FALSE, GRL_KEY_NULL);
	g_assert_true (lrg_canvas_get_focused_widget (screen.canvas) == lrg_vehicle_setup_view_get_control (screen.view, "axle:1/bump"));
	/* each of the twelve once, and to the buttons below them */
	for (i = 1; i < 12 && !LRG_IS_BUTTON (lrg_canvas_get_focused_widget (screen.canvas)); i++)
		send (&screen, LRG_NAV_DIRECTION_DOWN, FALSE, GRL_KEY_NULL);
	g_assert_true (lrg_canvas_get_focused_widget (screen.canvas) == find_button (LRG_WIDGET (screen.view), "Compare") ||
	               lrg_canvas_get_focused_widget (screen.canvas) == find_button (LRG_WIDGET (screen.view), "Drive with it"));
	lrg_canvas_set_focused_widget (screen.canvas, find_button (LRG_WIDGET (screen.view), "Compare"));
	send (&screen, LRG_NAV_DIRECTION_NONE, TRUE, GRL_KEY_NULL);
	g_assert_true (lrg_vehicle_setup_view_is_comparing (screen.view));
	/* up again to the tabs, and to the next one */
	lrg_canvas_set_focused_widget (screen.canvas, spring);
	send (&screen, LRG_NAV_DIRECTION_UP, FALSE, GRL_KEY_NULL);
	g_assert_true (LRG_IS_TAB_VIEW (lrg_canvas_get_focused_widget (screen.canvas)));
	i = lrg_tab_view_get_active_tab (LRG_TAB_VIEW (lrg_canvas_get_focused_widget (screen.canvas)));
	send (&screen, LRG_NAV_DIRECTION_RIGHT, FALSE, GRL_KEY_NULL);
	g_assert_cmpuint (lrg_tab_view_get_active_tab (LRG_TAB_VIEW (lrg_canvas_get_focused_widget (screen.canvas))), ==, i + 1);
	send (&screen, LRG_NAV_DIRECTION_DOWN, FALSE, GRL_KEY_NULL);
	g_assert_true (lrg_canvas_get_focused_widget (screen.canvas) == lrg_vehicle_setup_view_get_control (screen.view, "brakes/force"));
	end (&screen);
}

/* What it shows is what the bench says when it is asked directly. */
static void
test_compare (void)
{
	Screen                        screen;
	g_autoptr(GError)             error = NULL;
	g_autoptr(LrgMotorVehicleDef) tuned = NULL;
	g_autoptr(LrgVehicleBench)    bench = NULL;
	LrgVehicleBenchSetup          wet;
	LrgVehicleBenchResult         file, own, direct;
	guint                         empty, full, frames;

	begin (&screen, "coupe");
	empty = lrg_paint_list_get_n_instances (lrg_canvas_record (screen.canvas));
	g_assert_false (lrg_vehicle_setup_view_get_result (screen.view, FALSE, &file));
	g_assert_false (lrg_vehicle_setup_view_is_current (screen.view));
	lrg_vehicle_bench_setup_init (&wet);
	wet.friction = 0.6;
	wet.tests = LRG_VEHICLE_BENCH_BRAKES | LRG_VEHICLE_BENCH_SKID_PAD;
	lrg_vehicle_setup_view_set_bench (screen.view, &wet);
	g_assert_true (lrg_vehicle_setup_set_value (screen.setup, "axle:1/bar", 9.0, NULL));
	g_assert_true (lrg_vehicle_setup_view_compare (screen.view, &error));
	for (frames = 0; lrg_vehicle_setup_view_is_comparing (screen.view); frames++)
	{
		g_assert_cmpuint (frames, <, 2000);
		(void) lrg_canvas_update (screen.canvas, 1.0f / 60.0f);
		(void) lrg_canvas_record (screen.canvas);
	}
	g_assert_cmpuint (frames, >, 5);
	g_assert_true (lrg_vehicle_setup_view_is_current (screen.view));
	full = lrg_paint_list_get_n_instances (lrg_canvas_record (screen.canvas));
	g_assert_cmpuint (full, >, empty);
	g_assert_true (lrg_vehicle_setup_view_get_result (screen.view, FALSE, &file));
	g_assert_true (lrg_vehicle_setup_view_get_result (screen.view, TRUE, &own));
	g_assert_cmpfloat (own.grip, <, file.grip);
	tuned = lrg_vehicle_setup_apply (screen.setup, NULL);
	bench = lrg_vehicle_bench_new (tuned);
	g_assert_true (lrg_vehicle_bench_run (bench, &wet, NULL));
	lrg_vehicle_bench_get_result (bench, &direct);
	g_assert_cmpmem (&direct, sizeof direct, &own, sizeof own);

	/* one more change, and the numbers are old; one while it runs counts too */
	g_assert_true (lrg_vehicle_setup_set_value (screen.setup, "axle:1/bar", 12.0, NULL));
	g_assert_false (lrg_vehicle_setup_view_is_current (screen.view));
	g_assert_true (lrg_vehicle_setup_view_compare (screen.view, NULL));
	(void) lrg_canvas_update (screen.canvas, 1.0f / 60.0f);
	lrg_vehicle_setup_reset (screen.setup, NULL);
	while (lrg_vehicle_setup_view_is_comparing (screen.view))
		(void) lrg_canvas_update (screen.canvas, 1.0f / 60.0f);
	g_assert_false (lrg_vehicle_setup_view_is_current (screen.view));

	/* a road that there is not */
	wet.friction = -1.0;
	lrg_vehicle_setup_view_set_bench (screen.view, &wet);
	g_assert_false (lrg_vehicle_setup_view_compare (screen.view, &error));
	g_assert_error (error, LRG_VEHICLE_BENCH_ERROR, LRG_VEHICLE_BENCH_ERROR_SETUP);
	g_assert_false (lrg_vehicle_setup_view_is_comparing (screen.view));
	/* the button says it on the screen */
	click_widget (&screen, find_button (LRG_WIDGET (screen.view), "Compare"), 0.5f);
	g_assert_false (lrg_vehicle_setup_view_is_comparing (screen.view));
	end (&screen);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/vehicle-setup-view/rows", test_rows);
	g_test_add_func ("/vehicle-setup-view/mouse", test_mouse);
	g_test_add_func ("/vehicle-setup-view/pad", test_pad);
	g_test_add_func ("/vehicle-setup-view/compare", test_compare);
	return g_test_run ();
}
