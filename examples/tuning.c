/* tuning.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * A garage: the setup screen for one of the cars that come with libregnum.  Save writes a
 * file that motor-vehicle3d reads as its setup-path, --telemetry a drive as CSV.
 */

#include <raylib.h>
#include <string.h>

#include <libregnum.h>

#define WIDE (1920)
#define HIGH (1080)

typedef struct
{
	LrgVehicleSetup     *setup;
	LrgVehicleSetupView *view;
	const gchar         *save;
	gboolean             failed;
} App;

/* "Drive with it" writes the file here; a game gives it to its car. */
static void
on_apply (LrgVehicleSetupView *view,
          App                 *app)
{
	g_autoptr(GError) error = NULL;

	if (!lrg_vehicle_setup_save (app->setup, app->save, &error))
	{
		g_printerr ("tuning: %s\n", error->message);
		app->failed = TRUE;
		return;
	}
	g_print ("%s\n", app->save);
}

static LrgMotorVehicleDef *
load (const gchar  *name,
      GError      **error)
{
	g_autofree gchar *path = NULL;

	if (g_str_has_suffix (name, ".yaml"))
		return lrg_motor_vehicle_def_new_from_file (name, error);
	path = g_strdup_printf ("%s/%s/%s.vehicle.yaml", g_file_test ("data/vehicles", G_FILE_TEST_IS_DIR) ? "data/vehicles" : "../data/vehicles", name, name);
	return lrg_motor_vehicle_def_new_from_file (path, error);
}

/* Without a window: both cars on the bench, and the numbers side by side. */
static gboolean
print_bench (LrgVehicleSetup  *setup,
             GError          **error)
{
	g_autoptr(LrgMotorVehicleDef) tuned = lrg_vehicle_setup_apply (setup, error);
	g_autoptr(LrgVehicleBench)    file = NULL, own = NULL;
	LrgVehicleBenchResult         a, b;
	LrgVehicleBenchRow            row;
	guint                         i;

	if (tuned == NULL)
		return FALSE;
	file = lrg_vehicle_bench_new (lrg_vehicle_setup_get_def (setup));
	own = lrg_vehicle_bench_new (tuned);
	if (!lrg_vehicle_bench_run (file, NULL, error) || !lrg_vehicle_bench_run (own, NULL, error))
		return FALSE;
	lrg_vehicle_bench_get_result (file, &a);
	lrg_vehicle_bench_get_result (own, &b);
	for (i = 0; lrg_vehicle_bench_describe (i, &row); i++)
	{
		gdouble x, y;

		if (lrg_vehicle_bench_result_get (&a, i, &x) && lrg_vehicle_bench_result_get (&b, i, &y) && (x != 0.0 || y != 0.0))
			g_print ("%-28s %9.3f %9.3f %s\n", row.label, x, y, row.unit);
	}
	return TRUE;
}

static gboolean
set_all (LrgVehicleSetup  *setup,
         gchar           **sets,
         GError          **error)
{
	guint i;

	for (i = 0; sets != NULL && sets[i] != NULL; i++)
	{
		g_auto(GStrv) parts = g_strsplit (sets[i], "=", 2);

		if (g_strv_length (parts) != 2)
		{
			g_set_error (error, G_OPTION_ERROR, G_OPTION_ERROR_BAD_VALUE, "--set wants NAME=VALUE, not \"%s\"", sets[i]);
			return FALSE;
		}
		if (!lrg_vehicle_setup_set_text (setup, parts[0], parts[1], error))
			return FALSE;
	}
	return TRUE;
}

int
main (int   argc,
      char *argv[])
{
	g_autoptr(GOptionContext)     context = g_option_context_new ("- set up a car, and compare it on the test bench");
	g_autoptr(GError)             error = NULL;
	g_autoptr(GrlWindow)          window = NULL;
	g_autoptr(LrgMotorVehicleDef) def = NULL;
	g_autoptr(LrgCanvas)          canvas = NULL;
	g_autofree gchar             *vehicle = NULL, *load_path = NULL, *save = NULL, *theme_name = NULL, *group = NULL, *shot = NULL;
	g_auto(GStrv)                 sets = NULL;
	gboolean                      bench = FALSE, self_test = FALSE, license = FALSE, compare = FALSE;
	App                           app;
	const GOptionEntry            entries[] = {
		{ "vehicle", 'v', 0, G_OPTION_ARG_STRING, &vehicle, "One of data/vehicles of the source tree, or a file (coupe)", "NAME" },
		{ "load", 'l', 0, G_OPTION_ARG_FILENAME, &load_path, "Begin with this setup", "FILE" },
		{ "set", 0, 0, G_OPTION_ARG_STRING_ARRAY, &sets, "Set one thing; may be given many times", "NAME=VALUE" },
		{ "save", 'o', 0, G_OPTION_ARG_FILENAME, &save, "Where \"Drive with it\" writes (own.setup.yaml)", "FILE" },
		{ "bench", 'b', 0, G_OPTION_ARG_NONE, &bench, "Print the numbers of the bench, without a window", NULL },
		{ "compare", 'c', 0, G_OPTION_ARG_NONE, &compare, "Begin with a comparison", NULL },
		{ "theme", 't', 0, G_OPTION_ARG_STRING, &theme_name, "Theme preset (catppuccin-mocha)", "NAME" },
		{ "tab", 0, 0, G_OPTION_ARG_STRING, &group, "Open this tab, as \"Rear axle\"", "NAME" },
		{ "screenshot", 's', 0, G_OPTION_ARG_FILENAME, &shot, "Write a picture when the comparison is done, and end", "FILE" },
		{ "self-test", 0, 0, G_OPTION_ARG_NONE, &self_test, "Check it without a window, and end", NULL },
		{ "license", 0, 0, G_OPTION_ARG_NONE, &license, "Show the licence, and end", NULL },
		{ NULL }
	};

	g_option_context_add_main_entries (context, entries, NULL);
	g_option_context_set_description (context,
		"Examples:\n"
		"  tuning\n"
		"  tuning --vehicle hatchback --compare\n"
		"  tuning --bench --set axle:1/bar=9\n"
		"  tuning --load soft.setup.yaml --theme catppuccin-latte\n");
	if (!g_option_context_parse (context, &argc, &argv, &error))
	{
		g_printerr ("tuning: %s\n", error->message);
		return 2;
	}
	if (license)
	{
		g_print ("GNU Affero General Public License, version 3 or later\n");
		return 0;
	}

	memset (&app, 0, sizeof app);
	app.save = save != NULL ? save : "own.setup.yaml";
	def = load (vehicle != NULL ? vehicle : "coupe", &error);
	if (def != NULL)
		app.setup = load_path != NULL ? lrg_vehicle_setup_new_from_file (def, load_path, &error) : lrg_vehicle_setup_new (def);
	if (app.setup == NULL || !set_all (app.setup, sets, &error))
	{
		g_printerr ("tuning: %s\n", error->message);
		g_clear_object (&app.setup);
		return 1;
	}
	if (bench)
	{
		const gboolean good = print_bench (app.setup, &error);

		if (!good)
			g_printerr ("tuning: %s\n", error->message);
		g_object_unref (app.setup);
		return good ? 0 : 1;
	}

	if (!self_test)
	{
		g_autoptr(LrgTheme) theme = lrg_theme_new_preset (theme_name != NULL ? theme_name : "catppuccin-mocha");

		if (theme == NULL)
		{
			g_printerr ("tuning: no theme \"%s\"\n", theme_name);
			g_object_unref (app.setup);
			return 2;
		}
		SetConfigFlags (FLAG_WINDOW_RESIZABLE | FLAG_MSAA_4X_HINT);
		window = grl_window_new (WIDE, HIGH, "Tuning");
		grl_window_set_target_fps (window, 60);
		lrg_theme_set_default (theme);
	}
	canvas = lrg_canvas_new ();
	lrg_canvas_set_paint_background (canvas, TRUE);
	app.view = lrg_vehicle_setup_view_new (app.setup);
	g_signal_connect (app.view, "apply", G_CALLBACK (on_apply), &app);
	lrg_container_add_child (LRG_CONTAINER (canvas), LRG_WIDGET (app.view));
	lrg_canvas_set_focused_widget (canvas, lrg_vehicle_setup_view_get_control (app.view, "gearbox/final"));
	if (group != NULL && !lrg_vehicle_setup_view_show (app.view, group))
		g_printerr ("tuning: no tab \"%s\"\n", group);
	if (compare || shot != NULL || self_test)
		(void) lrg_vehicle_setup_view_compare (app.view, NULL);

	if (self_test)
	{
		LrgVehicleBenchResult file, own;

		(void) lrg_vehicle_setup_set_value (app.setup, "axle:1/bar", 9.0, &error);
		(void) lrg_vehicle_setup_view_compare (app.view, &error);
		while (error == NULL && lrg_vehicle_setup_view_is_comparing (app.view))
			(void) lrg_canvas_update (canvas, 1.0f / 60.0f);
		app.failed = error != NULL || !lrg_vehicle_setup_view_get_result (app.view, FALSE, &file) || !lrg_vehicle_setup_view_get_result (app.view, TRUE, &own) ||
		             own.grip >= file.grip;
		g_print ("%s: skid pad %.3f g, with a softer rear bar %.3f g\n", app.failed ? "FAILED" : "ok", file.grip, own.grip);
	}
	while (!self_test && !grl_window_should_close (window))
	{
		const gfloat w = shot != NULL ? (gfloat) WIDE : (gfloat) GetScreenWidth ();
		const gfloat h = shot != NULL ? (gfloat) HIGH : (gfloat) GetScreenHeight ();

		lrg_widget_set_size (LRG_WIDGET (canvas), w, h);
		lrg_widget_set_size (LRG_WIDGET (app.view), w, h);
		lrg_canvas_handle_input (canvas);
		grl_window_begin_drawing (window);
		lrg_canvas_render (canvas);
		grl_window_end_drawing (window);
		if (shot != NULL && !lrg_vehicle_setup_view_is_comparing (app.view))
		{
			/* of its full size, on a display of any size */
			RenderTexture2D into = LoadRenderTexture (WIDE, HIGH);
			Image           image;

			BeginTextureMode (into);
			lrg_canvas_render (canvas);
			EndTextureMode ();
			image = LoadImageFromTexture (into.texture);
			ImageFlipVertical (&image);
			ImageFormat (&image, PIXELFORMAT_UNCOMPRESSED_R8G8B8);
			app.failed = !ExportImage (image, shot);
			UnloadImage (image);
			UnloadRenderTexture (into);
			break;
		}
	}
	g_object_unref (app.view);
	g_object_unref (app.setup);
	if (!self_test)
		lrg_theme_set_default (NULL);
	return app.failed ? 1 : 0;
}
