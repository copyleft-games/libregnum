/* power-house.c - a house with its own electricity, on libregnum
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
 * data/electric/house.rlevel is an ordinary level: a generator with its engine, a fuse
 * box, lamps with switches, a heater, and a cellar with a pump that a float switch
 * starts. Nothing in this program says what happens. It only bursts a water main,
 * later cuts the cable of the pump, and shows what the level makes of it.
 */

#include <libregnum.h>
#include <graylib.h>
#include <raylib.h>
#include <math.h>
#include <string.h>

#define STEP      (1.0f / 60.0f)
#define BURST     (0.05)        /* m3/s out of the main */
#define N_LINES   7u

static const Color INK = { 232, 234, 240, 255 };
static const Color DIM = { 150, 156, 172, 255 };
static const Color PANEL = { 14, 16, 24, 205 };
static const Color GOOD = { 120, 214, 140, 255 };
static const Color BAD = { 255, 108, 92, 255 };

static const gchar license_text[] =
	"power-house - a house with its own electricity\n"
	"Copyright 2026 Zach Podbielniak\n"
	"\n"
	"This program is free software: you can redistribute it and/or modify\n"
	"it under the terms of the GNU Affero General Public License as published by\n"
	"the Free Software Foundation, either version 3 of the License, or\n"
	"(at your option) any later version.\n";

/* A house, and what has happened in it. */
typedef struct
{
	LrgWorld3D *world;
	LrgLevel   *level;
	GPtrArray  *lines;          /* (element-type utf8): what it says, the newest last */
	gboolean    quiet;
	gboolean    dry;            /* the breaker of the cellar is left open */
	gdouble     time;
	gdouble     pumping;        /* s for which the pump has had current */
	gdouble     cut;            /* when its cable was cut, or -1 */
	gdouble     opened;         /* when a breaker opened, or -1 */
	guint       sparks;
	gchar      *which;          /* the breaker */
} House;

static void
say (House       *house,
     const gchar *format,
     ...) G_GNUC_PRINTF (2, 3);

static void
say (House       *house,
     const gchar *format,
     ...)
{
	g_autofree gchar *text = NULL;
	va_list           args;

	va_start (args, format);
	text = g_strdup_vprintf (format, args);
	va_end (args);
	if (!house->quiet)
		g_print ("%6.2f s  %s\n", house->time, text);
	g_ptr_array_add (house->lines, g_strdup_printf ("%5.1f s   %s", house->time, text));
}

/* --- parts by name ------------------------------------------------------------ */

static LrgElectricPartComponent *
part (House       *house,
      const gchar *name)
{
	LrgEntity3D *entity = lrg_world3d_find_by_name (house->world, name);

	return entity != NULL ? LRG_ELECTRIC_PART_COMPONENT (lrg_entity3d_get_component (entity, LRG_TYPE_ELECTRIC_PART_COMPONENT)) : NULL;
}

/* What a meter at a part says; also of one in the fuse box, such as "Box/light". */
static LrgWiringReading
meter (House       *house,
       const gchar *name)
{
	LrgWiring        *wiring = lrg_electric_component_get_wiring (lrg_electric_component_find (house->world));
	LrgWiringReading  now;

	memset (&now, 0, sizeof now);
	(void) lrg_wiring_read (wiring, lrg_wiring_find (wiring, name), &now);
	return now;
}

static gdouble
water_depth (House *house)
{
	LrgSensorComponent *eye = LRG_SENSOR_COMPONENT (lrg_entity3d_get_component (
		lrg_world3d_find_by_name (house->world, "Float Switch"), LRG_TYPE_SENSOR_COMPONENT));

	return lrg_sensor_component_measure (eye);
}

static gdouble
engine_rpm (House *house)
{
	LrgDriveReading now;

	if (!lrg_shaft_component_read (LRG_SHAFT_COMPONENT (lrg_entity3d_get_component (
	        lrg_world3d_find_by_name (house->world, "Generator"), LRG_TYPE_SHAFT_COMPONENT)), &now))
		return 0.0;
	return now.speed * 30.0 / G_PI;
}

/* --- what happens ------------------------------------------------------------- */

static void
on_opened (LrgElectricPartComponent *box,
           const gchar              *name,
           gpointer                  user_data)
{
	House *house = user_data;

	(void) box;
	if (house->opened < 0.0)
	{
		house->opened = house->time;
		house->which = g_strdup (name);
	}
	say (house, "%s opens", name);
}

static void
on_spark (LrgElectricPartComponent *cable,
          gdouble                   x,
          gdouble                   y,
          gdouble                   z,
          gdouble                   joules,
          gpointer                  user_data)
{
	House *house = user_data;

	(void) x;
	(void) z;
	if (house->sparks++ == 0)
		say (house, "%s sparks at %.1f m: %.0f J", lrg_entity3d_get_name (lrg_component_get_entity (LRG_COMPONENT (cable))), y, joules);
}

static void
on_float (LrgControlPartComponent *eye,
          gdouble                  value,
          gpointer                 user_data)
{
	House *house = user_data;

	(void) eye;
	say (house, value >= 0.5 ? "%.0f cm of water: the float switch is on" : "%.0f cm of water: the float switch is off",
	     100.0 * water_depth (house));
}

static void
burst (House  *house,
       gdouble rate)
{
	g_object_set (lrg_entity3d_get_component (lrg_world3d_find_by_name (house->world, "Burst"), LRG_TYPE_LIQUID_SOURCE_COMPONENT),
	              "rate", rate, NULL);
	say (house, rate > 0.0 ? "the main in the cellar bursts, %.0f l/s" : "the main is shut off (%.0f l/s)", 1000.0 * rate);
}

static void
cut_pump_line (House *house)
{
	/* near the pump: what hangs from the wall is long enough to reach the floor */
	const gfloat here[3] = { 2.85f, -0.5f, -2.44f };
	gfloat       end[3];

	if (lrg_wire_component_cut (LRG_WIRE_COMPONENT (part (house, "Pump Line")), here))
	{
		house->cut = house->time;
		say (house, "%s", "the cable to the pump is cut");
		if (lrg_wire_component_get_end (LRG_WIRE_COMPONENT (part (house, "Pump Line")), FALSE, end))
			say (house, "its live end falls to %.2f m, the water is at %.2f m", (gdouble) end[1], water_depth (house) - 2.4);
	}
}

/* Whatever opened by itself is closed again; it stays closed when nothing is wrong. The
 * cellar is not, once somebody switched it off. */
static void
reset_box (House *house)
{
	static const gchar *const names[] = { "Box/main", "Box/light", "Box/kitchen", "Box/cellar" };
	LrgWiring                *wiring = lrg_electric_component_get_wiring (lrg_electric_component_find (house->world));
	guint                     i;

	for (i = 0; i < G_N_ELEMENTS (names); i++)
		(void) lrg_wiring_set_closed (wiring, lrg_wiring_find (wiring, names[i]), i < 3 || !house->dry);
	say (house, "%s", "the breakers are closed again");
}

static void
flip (House       *house,
      const gchar *name)
{
	LrgElectricPartComponent *it = part (house, name);

	(void) lrg_electric_part_component_set_closed (it, !lrg_electric_part_component_get_closed (it));
	say (house, "%s: %s", name, lrg_electric_part_component_get_closed (it) ? "on" : "off");
}

static gboolean
house_open (House       *house,
            const gchar *path,
            gboolean     quiet,
            GError     **error)
{
	memset (house, 0, sizeof *house);
	house->quiet = quiet;
	house->cut = -1.0;
	house->opened = -1.0;
	house->lines = g_ptr_array_new_with_free_func (g_free);
	house->world = lrg_world3d_new ();
	house->level = lrg_level_load_world3d (path, house->world, error);
	if (house->level == NULL)
		return FALSE;
	g_signal_connect (part (house, "Box"), "opened", G_CALLBACK (on_opened), house);
	g_signal_connect (part (house, "Pump Line"), "spark", G_CALLBACK (on_spark), house);
	g_signal_connect (lrg_entity3d_get_component (lrg_world3d_find_by_name (house->world, "Float Switch"), LRG_TYPE_SENSOR_COMPONENT),
	                  "changed", G_CALLBACK (on_float), house);
	return TRUE;
}

static void
house_close (House *house)
{
	g_clear_object (&house->world);
	g_clear_object (&house->level);
	g_clear_pointer (&house->lines, g_ptr_array_unref);
	g_clear_pointer (&house->which, g_free);
}

static void
house_step (House *house)
{
	lrg_world3d_step (house->world, STEP);
	house->time += (gdouble) STEP;
	if (meter (house, "Pump").watts > 1000.0)
		house->pumping += (gdouble) STEP;
}

/* The story: a burst main after 3 s, and 8 s after the pump began its cable goes. */
static void
story (House *house)
{
	const gdouble before = house->time - (gdouble) STEP;

	if (before < 3.0 && house->time >= 3.0)
		burst (house, BURST);
	if (house->cut < 0.0 && house->pumping > 8.0)
		cut_pump_line (house);
}

/* --- without a window --------------------------------------------------------- */

#define CHECK(what, ok) G_STMT_START { \
	gboolean _ok = (ok); \
	g_print ("%s - %s\n", _ok ? "ok" : "not ok", what); \
	failures += _ok ? 0 : 1; \
} G_STMT_END

static int
self_test (const gchar *path)
{
	House             house;
	g_autoptr(GError) error = NULL;
	guint             failures = 0;
	gdouble           idle;
	gdouble           loaded;
	guint             i;

	if (!house_open (&house, path, FALSE, &error))
	{
		g_printerr ("power-house: %s\n", error->message);
		house_close (&house);
		return 1;
	}
	for (i = 0; i < 150; i++)
		house_step (&house);
	CHECK ("the lamps burn", meter (&house, "Hall Lamp").watts > 70.0 && meter (&house, "Kitchen Lamp").watts > 70.0 &&
	       meter (&house, "Cellar Lamp").watts > 55.0);
	loaded = engine_rpm (&house);
	flip (&house, "Heater");
	flip (&house, "Hall Switch");
	for (i = 0; i < 120; i++)
		house_step (&house);
	idle = engine_rpm (&house);
	CHECK ("a switch puts out its own lamp only", meter (&house, "Hall Lamp").watts < 1e-6 && meter (&house, "Kitchen Lamp").watts > 70.0);
	CHECK ("the engine runs freer with less to feed", idle > loaded + 5.0);
	flip (&house, "Heater");
	flip (&house, "Hall Switch");
	CHECK ("the pump rests while it is dry", house.pumping == 0.0 && meter (&house, "Pump").watts < 1e-6);

	burst (&house, BURST);
	for (i = 0; i < 60 * 60 && house.pumping < 8.0 && house.opened < 0.0; i++)
		house_step (&house);
	CHECK ("the float switch starts the pump", house.pumping >= 8.0);
	CHECK ("the pump keeps the water off the socket", water_depth (&house) < 0.3 && house.opened < 0.0);

	cut_pump_line (&house);
	for (i = 0; i < 120 && house.opened < 0.0; i++)
		house_step (&house);
	CHECK ("a live end in the water opens the residual-current device", g_strcmp0 (house.which, "Box/main") == 0);
	for (i = 0; i < 60; i++)
		house_step (&house);
	CHECK ("the whole house is dark", meter (&house, "Hall Lamp").watts < 1e-6 && meter (&house, "Heater").watts < 1e-6);

	/* closing it does not help while the end lies in the water; without that line it does */
	g_clear_pointer (&house.which, g_free);
	house.opened = -1.0;
	reset_box (&house);
	for (i = 0; i < 60; i++)
		house_step (&house);
	CHECK ("it opens again at once", house.opened > 0.0);
	{
		LrgWiring *wiring = lrg_electric_component_get_wiring (lrg_electric_component_find (house.world));

		reset_box (&house);
		(void) lrg_wiring_set_closed (wiring, lrg_wiring_find (wiring, "Box/cellar"), FALSE);
	}
	for (i = 0; i < 60; i++)
		house_step (&house);
	CHECK ("with the cellar switched off there is light again", meter (&house, "Hall Lamp").watts > 70.0);
	house_close (&house);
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
draw_panel (House *house,
            Font   font,
            gint   width,
            gint   height)
{
	static const struct { const gchar *name; const gchar *label; } breakers[] = {
		{ "Box/main", "Residual, 30 mA" }, { "Box/light", "Light, 10 A" }, { "Box/kitchen", "Kitchen, 16 A" }, { "Box/cellar", "Cellar, 16 A" }
	};
	const LrgWiringReading source = meter (house, "Generator");
	const LrgWiringReading pump = meter (house, "Pump");
	gfloat                 y = 34.0f;
	guint                  i;

	DrawRectangleRounded ((Rectangle) { 20, 20, 430, 300 }, 0.05f, 8, PANEL);
	row (font, 40, &y, "Generator", TextFormat ("%.0f V  %.1f A", source.volts, fabs (source.amps)), source.volts > 200.0 ? INK : BAD);
	row (font, 40, &y, "Engine", TextFormat ("%.0f /min", engine_rpm (house)), INK);
	y += 8.0f;
	for (i = 0; i < G_N_ELEMENTS (breakers); i++)
	{
		const LrgWiringReading now = meter (house, breakers[i].name);

		row (font, 40, &y, breakers[i].label, now.closed ? TextFormat ("%.1f A", fabs (now.amps)) : "OPEN", now.closed ? GOOD : BAD);
	}
	y += 8.0f;
	row (font, 40, &y, "Pump", TextFormat ("%.0f W", pump.watts), pump.watts > 1.0 ? GOOD : DIM);
	row (font, 40, &y, "Water in the cellar", TextFormat ("%.0f cm", 100.0 * MAX (water_depth (house), 0.0)),
	     water_depth (house) > 0.3 ? BAD : INK);

	/* what has happened, the newest last */
	DrawRectangleRounded ((Rectangle) { 20, (gfloat) height - 290.0f, 700, 232 }, 0.06f, 8, PANEL);
	for (i = 0; i < N_LINES && i < house->lines->len; i++)
	{
		const guint at = house->lines->len - MIN (N_LINES, house->lines->len) + i;

		DrawTextEx (font, g_ptr_array_index (house->lines, at), (Vector2) { 40, (gfloat) height - 274.0f + 29.0f * (gfloat) i }, 21, 1,
		            at + 1u == house->lines->len ? INK : DIM);
	}
	DrawTextEx (font, "1 hall   2 kitchen   3 heater   4 cellar   B burst   S shut off   C cut the pump's cable   R close the breakers   Backspace again",
	            (Vector2) { 24, (gfloat) height - 40.0f }, 20, 1, DIM);
	(void) width;
}

static void
keys (House *house)
{
	if (IsKeyPressed (KEY_ONE))
		flip (house, "Hall Switch");
	if (IsKeyPressed (KEY_TWO))
		flip (house, "Kitchen Switch");
	if (IsKeyPressed (KEY_THREE))
		flip (house, "Heater");
	if (IsKeyPressed (KEY_FOUR))
	{
		LrgWiring *wiring = lrg_electric_component_get_wiring (lrg_electric_component_find (house->world));

		house->dry = !house->dry;
		(void) lrg_wiring_set_closed (wiring, lrg_wiring_find (wiring, "Box/cellar"), !house->dry);
		say (house, "the cellar is switched %s", house->dry ? "off" : "on");
	}
	if (IsKeyPressed (KEY_B))
		burst (house, BURST);
	if (IsKeyPressed (KEY_S))
		burst (house, 0.0);
	if (IsKeyPressed (KEY_C))
		cut_pump_line (house);
	if (IsKeyPressed (KEY_R))
		reset_box (house);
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
	House                         house;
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

	context = g_option_context_new ("- a house with its own electricity");
	g_option_context_add_main_entries (context, entries, NULL);
	g_option_context_set_description (context,
		"Examples:\n"
		"  power-house\n"
		"  power-house --free\n"
		"  power-house --frames 1500 --screenshot flooded.png\n"
		"  power-house --self-test\n");
	if (!g_option_context_parse (context, &argc, &argv, &error))
	{
		g_printerr ("power-house: %s\n", error->message);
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
		path = g_strdup (g_file_test ("data/electric/house.rlevel", G_FILE_TEST_EXISTS) ? "data/electric/house.rlevel"
		                                                                               : "examples/data/electric/house.rlevel");
	if (opt_self_test)
		return self_test (path);

	SetTraceLogLevel (LOG_WARNING);
	SetConfigFlags (FLAG_MSAA_4X_HINT);
	window = grl_window_new (1920, 1080, "libregnum - a house with its own electricity");
	if (!IsWindowReady ())
	{
		g_printerr ("power-house: no window\n");
		return 1;
	}
	grl_window_set_target_fps (window, 60);
	font = GetFontDefault ();
	if (!house_open (&house, path, FALSE, &error))
	{
		g_printerr ("power-house: %s\n", error->message);
		house_close (&house);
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
				house_close (&house);
				if (!house_open (&house, path, FALSE, &error))
				{
					g_printerr ("power-house: %s\n", error->message);
					break;
				}
			}
			keys (&house);
		}
		house_step (&house);
		if (!opt_free)
			story (&house);
		/* on the way to a picture there is no need to draw */
		if (opt_screenshot != NULL && frame + 30 < opt_frames)
			continue;
		grl_window_begin_drawing (window);
		lrg_world3d_renderer_render (renderer, house.world, NULL, NULL, 0, 0);
		draw_panel (&house, font, GetScreenWidth (), GetScreenHeight ());
		if (opt_screenshot != NULL && frame >= opt_frames)
		{
			Image image;

			EndDrawing ();
			image = LoadImageFromScreen ();
			if (!ExportImage (image, opt_screenshot))
				g_printerr ("power-house: could not write %s\n", opt_screenshot);
			UnloadImage (image);
			break;
		}
		grl_window_end_drawing (window);
	}
	lrg_world3d_renderer_release (renderer);
	g_clear_object (&renderer);
	house_close (&house);
	return 0;
}
