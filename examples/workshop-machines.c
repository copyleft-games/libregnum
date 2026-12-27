/* workshop-machines.c - one motor for a whole workshop, on libregnum
 *
 * Copyright 2026 Zach Podbielniak
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU Affero General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU Affero General Public License for more details.
 *
 * You should have received a copy of the GNU Affero General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * data/electric/shop.rlevel is an ordinary level: a motor, a line shaft, belts, a saw, a
 * grindstone, a hoist, and the logic that starts and stops them. This program presses
 * the buttons, puts wood into the saw and leans on the grindstone, and shows what the
 * level makes of it.
 */

#include <libregnum.h>
#include <graylib.h>
#include <raylib.h>
#include <math.h>
#include <string.h>

#define STEP      (1.0f / 60.0f)
#define N_LINES   7u
#define LOG_LOAD  (6.0f)        /* N m on the saw in a log */
#define KNOT      (40.0f)       /* and in a knot, more than its belt can pull */
#define LEAN      (85.0f)       /* N m on the grindstone when somebody leans on it */

static const Color INK = { 232, 234, 240, 255 };
static const Color DIM = { 150, 156, 172, 255 };
static const Color PANEL = { 14, 16, 24, 215 };
static const Color GOOD = { 120, 214, 140, 255 };
static const Color BAD = { 255, 108, 92, 255 };

static const gchar license_text[] =
	"workshop-machines - one motor for a whole workshop\n"
	"Copyright 2026 Zach Podbielniak\n"
	"\n"
	"This program is free software: you can redistribute it and/or modify\n"
	"it under the terms of the GNU Affero General Public License as published by\n"
	"the Free Software Foundation, either version 3 of the License, or\n"
	"(at your option) any later version.\n";

/* A workshop, and what has happened in it. */
typedef struct
{
	LrgWorld3D *world;
	LrgLevel   *level;
	GPtrArray  *lines;          /* (element-type utf8): what it says, the newest last */
	gdouble     time;
	guint       pressed;        /* steps for which a button is still held down */
	gboolean    slips;          /* the belt of the saw, a step ago */
} Shop;

/* --- what there is, by its name ----------------------------------------------- */

static void say (Shop *shop, const gchar *format, ...) G_GNUC_PRINTF (2, 3);

static void
say (Shop        *shop,
     const gchar *format,
     ...)
{
	va_list           args;
	g_autofree gchar *text = NULL;

	va_start (args, format);
	text = g_strdup_vprintf (format, args);
	va_end (args);
	g_ptr_array_add (shop->lines, g_strdup_printf ("%5.1f s   %s", shop->time, text));
	g_print ("%6.2f s  %s\n", shop->time, text);
}

static LrgComponent *
part (Shop        *shop,
      const gchar *name,
      GType        type)
{
	LrgEntity3D *entity = lrg_world3d_find_by_name (shop->world, name);

	return entity != NULL ? lrg_entity3d_get_component (entity, type) : NULL;
}

static gdouble
rpm (Shop        *shop,
     const gchar *name)
{
	LrgDriveReading now = { 0 };
	LrgComponent   *shaft = part (shop, name, LRG_TYPE_SHAFT_COMPONENT);

	if (shaft == NULL || !lrg_shaft_component_read (LRG_SHAFT_COMPONENT (shaft), &now))
		return 0.0;
	return now.speed * 60.0 / (2.0 * G_PI);
}

static LrgWiringReading
meter (Shop        *shop,
       const gchar *name)
{
	LrgWiringReading now = { 0 };
	LrgComponent    *it = part (shop, name, LRG_TYPE_ELECTRIC_PART_COMPONENT);

	if (it != NULL)
		(void) lrg_electric_part_component_read (LRG_ELECTRIC_PART_COMPONENT (it), &now);
	return now;
}

static gboolean
belt_slips (Shop        *shop,
            const gchar *name)
{
	LrgDriveReading now = { 0 };
	LrgComponent   *belt = part (shop, name, LRG_TYPE_GEARBOX_COMPONENT);

	return belt != NULL && lrg_gearbox_component_read (LRG_GEARBOX_COMPONENT (belt), &now) && now.slips;
}

static gboolean
is_on (Shop        *shop,
       const gchar *name)
{
	LrgComponent *block = part (shop, name, LRG_TYPE_CONTROL_PART_COMPONENT);

	return block != NULL && lrg_control_part_component_is_on (LRG_CONTROL_PART_COMPONENT (block));
}

static gdouble
crate_height (Shop *shop)
{
	LrgEntity3D *crate = lrg_world3d_find_by_name (shop->world, "Crate");
	gfloat       at[3] = { 0.0f, 0.3f, 0.0f };

	if (crate != NULL)
		lrg_entity3d_get_world_position (crate, at);
	return (gdouble) at[1] - 0.3;
}

/* --- what happens by itself ---------------------------------------------------- */

static void
on_run (LrgControlPartComponent *block,
        gdouble                  value,
        gpointer                 user_data)
{
	Shop *shop = user_data;

	(void) block;
	say (shop, "%s", value >= 0.5 ? "the motor is switched on" : "the motor is switched off");
}

static void
on_overload (LrgControlPartComponent *block,
             gdouble                  value,
             gpointer                 user_data)
{
	Shop *shop = user_data;

	(void) block;
	if (value >= 0.5)
		say (shop, "%s", "more than 14 A for 3 s: the relay has enough");
}

static void
on_up (LrgControlPartComponent *block,
       gdouble                  value,
       gpointer                 user_data)
{
	Shop *shop = user_data;

	(void) block;
	if (value >= 0.5)
		say (shop, "%s", "the hoist lifts 200 kg");
	else
		say (shop, "the eye sees the crate at %.1f m: the hoist stops", crate_height (shop));
}

/* --- what somebody does --------------------------------------------------------- */

static void
let_go (Shop *shop)
{
	static const gchar *const buttons[] = { "Start", "Stop", "Up Button" };
	guint                     i;

	for (i = 0; i < G_N_ELEMENTS (buttons); i++)
		(void) lrg_control_component_set (LRG_CONTROL_COMPONENT (part (shop, buttons[i], LRG_TYPE_CONTROL_COMPONENT)), 0.0);
}

/* A button is held down for a tenth of a second; what remembers it is the latch. */
static void
press (Shop        *shop,
       const gchar *button)
{
	let_go (shop);
	(void) lrg_control_component_set (LRG_CONTROL_COMPONENT (part (shop, button, LRG_TYPE_CONTROL_COMPONENT)), 1.0);
	shop->pressed = 6;
}

static void
put_on (Shop        *shop,
        const gchar *machine,
        gfloat       load,
        const gchar *words)
{
	g_object_set (part (shop, machine, LRG_TYPE_SHAFT_COMPONENT), "load", load, NULL);
	say (shop, "%s", words);
}

/* With the pawl lifted the crate goes down, as fast as the drag of its drum allows. */
static void
lift_pawl (Shop    *shop,
           gboolean lifted)
{
	g_object_set (part (shop, "Pawl", LRG_TYPE_GEARBOX_COMPONENT), "broken", lifted, NULL);
	say (shop, "%s", lifted ? "the pawl is lifted" : "the pawl is in again");
}

/* --- the workshop ---------------------------------------------------------------- */

static gboolean
shop_open (Shop        *shop,
           const gchar *path,
           GError     **error)
{
	memset (shop, 0, sizeof *shop);
	shop->lines = g_ptr_array_new_with_free_func (g_free);
	shop->world = lrg_world3d_new ();
	shop->level = lrg_level_load_world3d (path, shop->world, error);
	if (shop->level == NULL)
		return FALSE;
	g_signal_connect (part (shop, "Run", LRG_TYPE_CONTROL_COMPONENT), "changed", G_CALLBACK (on_run), shop);
	g_signal_connect (part (shop, "Overload", LRG_TYPE_CONTROL_COMPONENT), "changed", G_CALLBACK (on_overload), shop);
	g_signal_connect (part (shop, "Up", LRG_TYPE_CONTROL_COMPONENT), "changed", G_CALLBACK (on_up), shop);
	return TRUE;
}

static void
shop_close (Shop *shop)
{
	g_clear_object (&shop->world);
	g_clear_object (&shop->level);
	g_clear_pointer (&shop->lines, g_ptr_array_unref);
}

static void
shop_step (Shop *shop)
{
	LrgEntity3D *rope = lrg_world3d_find_by_name (shop->world, "Rope");
	gboolean     slips;

	if (shop->pressed > 0 && --shop->pressed == 0)
		let_go (shop);
	lrg_world3d_step (shop->world, STEP);
	shop->time += (gdouble) STEP;
	/* the rope is a stick between the drum and the crate */
	if (rope != NULL)
	{
		const gfloat low = (gfloat) crate_height (shop) + 0.6f;

		lrg_entity3d_set_position_xyz (rope, 0.95f, 0.5f * (3.5f + low), -1.0f);
		lrg_entity3d_set_scale_xyz (rope, 1.0f, 3.5f - low, 1.0f);
	}
	slips = belt_slips (shop, "Saw Belt") && rpm (shop, "Line Shaft") > 200.0;
	if (slips != shop->slips)
		say (shop, "%s", slips ? "the belt of the saw slips" : "the belt of the saw holds again");
	shop->slips = slips;
}

/* The story, by the clock. */
static void
story (Shop *shop)
{
	const gdouble now = shop->time;
	const gdouble before = now - (gdouble) STEP;

#define AT(when) (before < (when) && now >= (when))
	if (AT (1.0))
		press (shop, "Start");
	if (AT (5.0))
		put_on (shop, "Saw", LOG_LOAD, "a log goes into the saw");
	if (AT (9.0))
		put_on (shop, "Saw", KNOT, "there is a knot in it");
	if (AT (12.0))
		put_on (shop, "Saw", 0.0f, "the log is through");
	if (AT (13.0))
		press (shop, "Up Button");
	if (AT (22.0))
		put_on (shop, "Grindstone", LEAN, "somebody leans on the grindstone");
	if (AT (28.0))
		put_on (shop, "Grindstone", 0.0f, "and lets go of it");
#undef AT
}

/* --- without a window --------------------------------------------------------- */

#define CHECK(what, ok) G_STMT_START { \
	gboolean _ok = (ok); \
	g_print ("%s - %s\n", _ok ? "ok" : "not ok", what); \
	failures += _ok ? 0 : 1; \
} G_STMT_END

static void
wait_for (Shop    *shop,
          gdouble  seconds)
{
	const gdouble end = shop->time + seconds;

	while (shop->time < end)
		shop_step (shop);
}

static int
self_test (const gchar *path)
{
	Shop              shop;
	g_autoptr(GError) error = NULL;
	guint             failures = 0;
	gdouble           free_run;
	gdouble           amps;
	gdouble           high;

	if (!shop_open (&shop, path, &error))
	{
		g_printerr ("workshop-machines: %s\n", error->message);
		shop_close (&shop);
		return 1;
	}
	wait_for (&shop, 1.0);
	CHECK ("nothing turns before somebody presses Start", fabs (rpm (&shop, "Line Shaft")) < 0.01 && meter (&shop, "Running").watts < 0.01);
	press (&shop, "Start");
	wait_for (&shop, 4.0);
	free_run = rpm (&shop, "Saw");
	amps = meter (&shop, "Motor").amps;
	CHECK ("one motor turns all, and its latch holds", rpm (&shop, "Line Shaft") > 340.0 && rpm (&shop, "Grindstone") > 340.0 && free_run > 1380.0);
	CHECK ("the green lamp is on", meter (&shop, "Running").watts > 14.0);

	put_on (&shop, "Saw", LOG_LOAD, "a log goes into the saw");
	wait_for (&shop, 3.0);
	CHECK ("in wood the saw is slower and the motor takes more",
	       rpm (&shop, "Saw") < free_run - 20.0 && rpm (&shop, "Saw") > 1200.0 && meter (&shop, "Motor").amps > amps + 2.0);
	put_on (&shop, "Saw", KNOT, "there is a knot in it");
	wait_for (&shop, 2.0);
	CHECK ("in a knot the blade stands and its belt slips, and the shaft goes on",
	       rpm (&shop, "Saw") < 50.0 && belt_slips (&shop, "Saw Belt") && rpm (&shop, "Line Shaft") > 300.0);
	put_on (&shop, "Saw", 0.0f, "the log is through");
	wait_for (&shop, 2.0);
	CHECK ("the saw comes back by itself", rpm (&shop, "Saw") > 1380.0 && !belt_slips (&shop, "Saw Belt"));

	press (&shop, "Up Button");
	wait_for (&shop, 9.0);
	high = crate_height (&shop);
	CHECK ("the eye stops the hoist", !is_on (&shop, "Up") && high > 1.2 && high < 2.6);
	wait_for (&shop, 3.0);
	CHECK ("the pawl holds the crate", fabs (crate_height (&shop) - high) < 0.05 && fabs (meter (&shop, "Hoist Motor").watts) < 0.01);

	put_on (&shop, "Grindstone", LEAN, "somebody leans on the grindstone");
	wait_for (&shop, 1.5);
	CHECK ("the relay has patience", is_on (&shop, "Run") && meter (&shop, "Motor").amps > 14.0);
	wait_for (&shop, 3.0);
	CHECK ("but not for ever", !is_on (&shop, "Run") && meter (&shop, "Motor").amps < 0.01);
	put_on (&shop, "Grindstone", 0.0f, "and lets go of it");
	press (&shop, "Start");
	wait_for (&shop, 4.0);
	CHECK ("it can be started again", rpm (&shop, "Line Shaft") > 340.0);
	press (&shop, "Stop");
	wait_for (&shop, 0.2);
	CHECK ("stopped, the shaft runs on for a while", !is_on (&shop, "Run") && rpm (&shop, "Line Shaft") > 100.0);
	lift_pawl (&shop, TRUE);
	wait_for (&shop, 8.0);
	CHECK ("with the pawl lifted the crate comes down gently", crate_height (&shop) < 0.05);
	shop_close (&shop);
	return failures == 0 ? 0 : 1;
}

/* --- the picture -------------------------------------------------------------- */

static void
row (Font         font,
     gfloat       x,
     gfloat      *y,
     const gchar *name,
     const gchar *value,
     Color        color)
{
	DrawTextEx (font, name, (Vector2) { x, *y }, 22, 1, DIM);
	DrawTextEx (font, value, (Vector2) { x + 210.0f, *y }, 22, 1, color);
	*y += 30.0f;
}

static void
turning (Shop        *shop,
         Font         font,
         gfloat      *y,
         const gchar *label,
         const gchar *shaft,
         const gchar *belt)
{
	const gboolean slips = belt != NULL && belt_slips (shop, belt) && rpm (shop, "Line Shaft") > 20.0;

	row (font, 40, y, label, TextFormat ("%.0f /min%s", rpm (shop, shaft), slips ? "  slips" : ""), slips ? BAD : INK);
}

static void
draw_panel (Shop *shop,
            Font  font,
            gint  height)
{
	const LrgWiringReading motor = meter (shop, "Motor");
	const LrgWiringReading hoist = meter (shop, "Hoist Motor");
	gfloat                 y = 34.0f;
	guint                  i;

	DrawRectangleRounded ((Rectangle) { 20, 20, 460, 316 }, 0.05f, 8, PANEL);
	row (font, 40, &y, "Motor", TextFormat ("%.1f A  %.0f W", motor.amps, motor.watts), motor.amps > 14.0 ? BAD : INK);
	turning (shop, font, &y, "Line shaft", "Line Shaft", "Main Belt");
	turning (shop, font, &y, "Grindstone", "Grindstone", "Stone Belt");
	turning (shop, font, &y, "Saw", "Saw", "Saw Belt");
	y += 8.0f;
	row (font, 40, &y, "Hoist", TextFormat ("%.0f W", fabs (hoist.watts)), hoist.watts > 1.0 ? GOOD : DIM);
	row (font, 40, &y, "Crate", TextFormat ("%.2f m", crate_height (shop)), INK);
	y += 8.0f;
	row (font, 40, &y, "Run", is_on (shop, "Run") ? "on" : "off", is_on (shop, "Run") ? GOOD : DIM);
	row (font, 40, &y, "Too much current", is_on (shop, "Much") ? "yes" : "no", is_on (shop, "Much") ? BAD : DIM);
	row (font, 40, &y, "Eye at the top", is_on (shop, "Top") ? "sees it" : "nothing", is_on (shop, "Top") ? GOOD : DIM);

	/* what has happened, the newest last */
	DrawRectangleRounded ((Rectangle) { 20, (gfloat) height - 290.0f, 700, 232 }, 0.06f, 8, PANEL);
	for (i = 0; i < N_LINES && i < shop->lines->len; i++)
	{
		const guint at = shop->lines->len - MIN (N_LINES, shop->lines->len) + i;

		DrawTextEx (font, g_ptr_array_index (shop->lines, at), (Vector2) { 40, (gfloat) height - 274.0f + 29.0f * (gfloat) i }, 21, 1,
		            at + 1u == shop->lines->len ? INK : DIM);
	}
	DrawTextEx (font, "1 start   2 stop   3 hoist up   L pawl   W wood   K a knot   G grindstone   Space hands off   Backspace again",
	            (Vector2) { 24, (gfloat) height - 40.0f }, 20, 1, DIM);
}

static void
keys (Shop *shop)
{
	if (IsKeyPressed (KEY_ONE))
		press (shop, "Start");
	if (IsKeyPressed (KEY_TWO))
		press (shop, "Stop");
	if (IsKeyPressed (KEY_THREE))
		press (shop, "Up Button");
	if (IsKeyPressed (KEY_L))
	{
		gboolean lifted;

		g_object_get (part (shop, "Pawl", LRG_TYPE_GEARBOX_COMPONENT), "broken", &lifted, NULL);
		lift_pawl (shop, !lifted);
	}
	if (IsKeyPressed (KEY_W))
		put_on (shop, "Saw", LOG_LOAD, "a log goes into the saw");
	if (IsKeyPressed (KEY_K))
		put_on (shop, "Saw", KNOT, "there is a knot in it");
	if (IsKeyPressed (KEY_G))
		put_on (shop, "Grindstone", LEAN, "somebody leans on the grindstone");
	if (IsKeyPressed (KEY_SPACE))
	{
		put_on (shop, "Saw", 0.0f, "nothing in the saw");
		put_on (shop, "Grindstone", 0.0f, "nothing on the grindstone");
	}
}

int
main (int   argc,
      char *argv[])
{
	g_autoptr(GOptionContext)     context = NULL;
	g_autoptr(GError)             error = NULL;
	g_autoptr(GrlWindow)          window = NULL;
	g_autoptr(LrgWorld3DRenderer) renderer = NULL;
	g_autofree gchar             *path = NULL;
	g_autofree gchar             *directory = NULL;
	g_autofree gchar             *opt_screenshot = NULL;
	gint                          opt_frames = 180;
	gboolean                      opt_self_test = FALSE;
	gboolean                      opt_free = FALSE;
	gboolean                      opt_license = FALSE;
	Shop                         shop;
	Font                          font;
	gint                          frame;
	GOptionEntry                  entries[] = {
		{ "level", 'l', 0, G_OPTION_ARG_FILENAME, &path, "Another level with the same names", "FILE" },
		{ "free", 0, 0, G_OPTION_ARG_NONE, &opt_free, "Nothing happens unless a key is pressed", NULL },
		{ "screenshot", 's', 0, G_OPTION_ARG_FILENAME, &opt_screenshot, "Save a PNG after --frames frames and exit", "FILE" },
		{ "frames", 'f', 0, G_OPTION_ARG_INT, &opt_frames, "Frames before --screenshot (default 180)", "N" },
		{ "self-test", 0, 0, G_OPTION_ARG_NONE, &opt_self_test, "Play the story without a window and check it", NULL },
		{ "license", 0, 0, G_OPTION_ARG_NONE, &opt_license, "Print the license and exit", NULL },
		{ NULL }
	};

	context = g_option_context_new ("- one motor for a whole workshop");
	g_option_context_add_main_entries (context, entries, NULL);
	g_option_context_set_description (context,
		"Examples:\n"
		"  workshop-machines\n"
		"  workshop-machines --free\n"
		"  workshop-machines --frames 660 --screenshot knot.png\n"
		"  workshop-machines --self-test\n");
	if (!g_option_context_parse (context, &argc, &argv, &error))
	{
		g_printerr ("workshop-machines: %s\n", error->message);
		return 1;
	}
	if (opt_license)
	{
		g_print ("%s", license_text);
		return 0;
	}
	lrg_engine_startup (lrg_engine_get_default (), NULL);
	lrg_registry_register_builtin (lrg_engine_get_registry (lrg_engine_get_default ()));
	if (path == NULL)
		path = g_strdup (g_file_test ("data/electric/shop.rlevel", G_FILE_TEST_EXISTS) ? "data/electric/shop.rlevel"
		                                                                               : "examples/data/electric/shop.rlevel");
	if (opt_self_test)
		return self_test (path);

	SetTraceLogLevel (LOG_WARNING);
	SetConfigFlags (FLAG_MSAA_4X_HINT);
	window = grl_window_new (1920, 1080, "libregnum - one motor for a whole workshop");
	if (!IsWindowReady ())
	{
		g_printerr ("workshop-machines: no window\n");
		return 1;
	}
	grl_window_set_target_fps (window, 60);
	font = GetFontDefault ();
	if (!shop_open (&shop, path, &error))
	{
		g_printerr ("workshop-machines: %s\n", error->message);
		shop_close (&shop);
		return 1;
	}
	directory = g_path_get_dirname (path);
	renderer = lrg_world3d_renderer_new ();
	lrg_world3d_renderer_set_base_dir (renderer, directory);
	for (frame = 1; !grl_window_should_close (window); frame++)
	{
		if (opt_screenshot == NULL)
		{
			if (IsKeyPressed (KEY_BACKSPACE))
			{
				shop_close (&shop);
				if (!shop_open (&shop, path, &error))
				{
					g_printerr ("workshop-machines: %s\n", error->message);
					break;
				}
			}
			keys (&shop);
		}
		shop_step (&shop);
		if (!opt_free)
			story (&shop);
		/* on the way to a picture there is no need to draw */
		if (opt_screenshot != NULL && frame + 30 < opt_frames)
			continue;
		grl_window_begin_drawing (window);
		lrg_world3d_renderer_render (renderer, shop.world, NULL, NULL, 0, 0);
		draw_panel (&shop, font, GetScreenHeight ());
		if (opt_screenshot != NULL && frame >= opt_frames)
		{
			Image image;

			EndDrawing ();
			image = LoadImageFromScreen ();
			if (!ExportImage (image, opt_screenshot))
				g_printerr ("workshop-machines: could not write %s\n", opt_screenshot);
			UnloadImage (image);
			break;
		}
		grl_window_end_drawing (window);
	}
	lrg_world3d_renderer_release (renderer);
	g_clear_object (&renderer);
	shop_close (&shop);
	return 0;
}
