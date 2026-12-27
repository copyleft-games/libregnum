/* village-day.c - five people, their hours, and a power cut at dusk, on libregnum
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
 * data/life/village.rlevel is an ordinary level.  When somebody gets up, bakes, works or
 * watches the gate is in data/routines; what is switched on for it is in the places of the
 * level.  This program moves the sun, forgets to switch off a kiln, and sends whoever has
 * time to the fuse box when it is dark.
 */

#include <libregnum.h>
#include <graylib.h>
#include <raylib.h>
#include <math.h>
#include <string.h>

#define STEP    (1.0f / 60.0f)
#define N_LINES 6u
#define FORGET  19.75        /* o'clock: the kiln is switched on */
#define BUSY    2.0          /* s at the fuse box */
#define REACH   1.6          /* m from the box; who is sent stops a step before it */

static const Color INK = { 232, 234, 240, 255 };
static const Color DIM = { 158, 164, 180, 255 };
static const Color PANEL = { 14, 16, 24, 190 };
static const Color WARM = { 255, 206, 130, 255 };

static const gchar license_text[] =
	"village-day - five people, their hours, and a power cut at dusk\n"
	"Copyright 2026 Zach Podbielniak\n"
	"\n"
	"This program is free software: you can redistribute it and/or modify\n"
	"it under the terms of the GNU Affero General Public License as published by\n"
	"the Free Software Foundation, either version 3 of the License, or\n"
	"(at your option) any later version.\n";

static const gchar *const people[] = { "Tom", "Ada", "Ida", "Sam", "Bruno" };

/* Where one stands to reach the fuse box. */
static const gdouble at_box[3] = { 10.1, 0.0, -10.0 };

typedef struct
{
	LrgWorld3D       *world;
	LrgLevel         *level;
	LrgLifeComponent *whole;
	LrgLife          *life;       /* of @whole */
	GPtrArray        *lines;      /* (element-type utf8): what has happened, the newest last */
	gdouble           time;       /* s of steps */
	gboolean          quiet;
	gboolean          forgot;     /* the kiln was on today */
	gboolean          dark;       /* the main breaker is open */
	guint             fixer;      /* who goes to the box, or 0 */
	gdouble           there;      /* s that the fixer has been at it */
	guint             opened;     /* times the main breaker opened */
	guint             doors;      /* times a door was opened */
} Village;

/* --- the clock and what is said ------------------------------------------------- */

static LrgWorldClock *
get_clock (Village *village)
{
	return lrg_life_component_get_clock (village->whole);
}

static gdouble
get_hour (Village *village)
{
	return lrg_world_clock_get_hours (get_clock (village));
}

static void
say (Village     *village,
     const gchar *format,
     ...) G_GNUC_PRINTF (2, 3);

static void
say (Village     *village,
     const gchar *format,
     ...)
{
	const guint       minutes = (guint) (get_hour (village) * 60.0);
	g_autofree gchar *text = NULL;
	va_list           args;

	va_start (args, format);
	text = g_strdup_vprintf (format, args);
	va_end (args);
	if (!village->quiet)
		g_print ("%02u:%02u  %s\n", minutes / 60u, minutes % 60u, text);
	g_ptr_array_add (village->lines, g_strdup_printf ("%02u:%02u   %s", minutes / 60u, minutes % 60u, text));
}

/* --- the current ---------------------------------------------------------------- */

static LrgElectricPartComponent *
part (Village     *village,
      const gchar *name)
{
	LrgEntity3D *entity = lrg_world3d_find_by_name (village->world, name);

	return entity != NULL ? LRG_ELECTRIC_PART_COMPONENT (lrg_entity3d_get_component (entity, LRG_TYPE_ELECTRIC_PART_COMPONENT)) : NULL;
}

/* Watts of a part, also of one in the fuse box, such as "Box/main". */
static gdouble
watts (Village     *village,
       const gchar *name)
{
	LrgWiring        *wiring = lrg_electric_component_get_wiring (lrg_electric_component_find (village->world));
	LrgWiringReading  now;

	memset (&now, 0, sizeof now);
	(void) lrg_wiring_read (wiring, lrg_wiring_find (wiring, name), &now);
	return now.watts;
}

/* What the village draws, for a breaker takes next to nothing for itself. */
static gdouble
drawn (Village *village)
{
	LrgWiring        *wiring = lrg_electric_component_get_wiring (lrg_electric_component_find (village->world));
	LrgWiringReading  now;

	memset (&now, 0, sizeof now);
	(void) lrg_wiring_read (wiring, lrg_wiring_find (wiring, "Box/main"), &now);
	return fabs (now.amps * now.volts);
}

/* Whoever is awake and has nothing to do, and among them the nearest one. */
static guint
find_helper (Village *village)
{
	gdouble least = G_MAXDOUBLE;
	guint   found = 0;
	guint   i;

	for (i = 0; i < G_N_ELEMENTS (people); i++)
	{
		const guint    id = lrg_life_find (village->life, people[i]);
		LrgLifeReading now;
		gdouble        far;

		if (id == 0 || !lrg_life_read (village->life, id, &now) || !now.alive || now.action == LRG_LIFE_ACTION_SLEEP || now.task != NULL)
			continue;
		far = hypot (now.position[0] - at_box[0], now.position[2] - at_box[2]);
		if (far < least)
		{
			least = far;
			found = id;
		}
	}
	return found;
}

static void
on_opened (LrgElectricPartComponent *box,
           const gchar              *name,
           gpointer                  user_data)
{
	Village *village = user_data;

	(void) box;
	say (village, "%s opens: the village is dark", name);
	village->dark = TRUE;
	village->opened++;
}

/* Somebody goes to the box, switches the kiln off, and closes the breaker. */
static void
mend (Village *village)
{
	LrgWiring     *wiring = lrg_electric_component_get_wiring (lrg_electric_component_find (village->world));
	LrgLifeReading now;

	if (!village->dark)
		return;
	if (village->fixer == 0 || !lrg_life_read (village->life, village->fixer, &now) || !now.alive)
	{
		village->fixer = find_helper (village);
		village->there = 0.0;
		if (village->fixer != 0 && lrg_life_read (village->life, village->fixer, &now))
		{
			(void) lrg_life_send (village->life, village->fixer, at_box, 0.0);
			say (village, "%s goes to look at the fuse box", now.name);
		}
		return;
	}
	if (hypot (now.position[0] - at_box[0], now.position[2] - at_box[2]) > REACH)
		return;
	village->there += (gdouble) STEP;
	if (village->there < BUSY)
		return;
	(void) lrg_electric_part_component_set_closed (part (village, "Kiln"), FALSE);
	(void) lrg_wiring_set_closed (wiring, lrg_wiring_find (wiring, "Box/main"), TRUE);
	(void) lrg_life_send (village->life, village->fixer, NULL, 0.0);
	say (village, "%s switches the kiln off and closes the breaker", now.name);
	village->fixer = 0;
	village->dark = FALSE;
}

/* --- people --------------------------------------------------------------------- */

static void
on_action (LrgLife      *life,
           guint         id,
           LrgLifeAction action,
           gpointer      user_data)
{
	Village           *village = user_data;
	g_autofree gchar  *why = NULL;
	LrgLifeReading     now;

	(void) action;
	if (!lrg_life_read (life, id, &now) || g_strcmp0 (now.species, "person") != 0)
		return;
	why = lrg_life_explain (life, id);
	say (village, "%s %s", now.name, why);
}

static void
on_door (LrgDoorComponent *door,
         gpointer          user_data)
{
	(void) door;
	((Village *) user_data)->doors++;
}

/* --- the day --------------------------------------------------------------------- */

static void
mix (const gfloat *night,
     const gfloat *dusk,
     const gfloat *day,
     gdouble       height,
     gfloat       *out)
{
	const gfloat up = (gfloat) CLAMP (height / 0.35, 0.0, 1.0);
	const gfloat down = (gfloat) CLAMP (-height / 0.22, 0.0, 1.0);
	guint        k;

	for (k = 0; k < 3; k++)
		out[k] = height >= 0.0 ? dusk[k] + (day[k] - dusk[k]) * up : dusk[k] + (night[k] - dusk[k]) * down;
}

/* The sun as an equinox has it, the moon after it, and the colours of the sky. */
static void
light_the_day (Village *village)
{
	static const gfloat zenith[3][3] = { { 0.006f, 0.010f, 0.028f }, { 0.10f, 0.15f, 0.34f }, { 0.16f, 0.32f, 0.62f } };
	static const gfloat horizon[3][3] = { { 0.014f, 0.020f, 0.045f }, { 0.78f, 0.42f, 0.24f }, { 0.62f, 0.70f, 0.78f } };
	static const gfloat ground[3][3] = { { 0.008f, 0.009f, 0.012f }, { 0.16f, 0.13f, 0.12f }, { 0.25f, 0.24f, 0.21f } };
	static const gfloat around[3][3] = { { 0.10f, 0.13f, 0.24f }, { 0.36f, 0.33f, 0.40f }, { 0.50f, 0.56f, 0.66f } };
	const gdouble       turn = (get_hour (village) - 6.0) * G_PI / 12.0;
	const gdouble       height = sin (turn);
	LrgEnvironment     *sky = lrg_world3d_get_environment (village->world);
	LrgEntity3D        *sun = lrg_world3d_find_by_name (village->world, "Sun");
	LrgComponent       *shine = lrg_entity3d_get_component (sun, LRG_TYPE_LIGHT_COMPONENT);
	const gboolean      is_day = height > -0.03;
	gfloat              angles[3] = { 0.0f, 0.0f, 0.0f };
	gfloat              c[4][3];

	mix (zenith[0], zenith[1], zenith[2], height, c[0]);
	mix (horizon[0], horizon[1], horizon[2], height, c[1]);
	mix (ground[0], ground[1], ground[2], height, c[2]);
	mix (around[0], around[1], around[2], height, c[3]);
	lrg_environment_set_gradient (sky, c[0], c[1], c[2]);
	lrg_environment_set_ambient (sky, c[3], 0.9f);
	{
		const gfloat haze[4] = { 0.5f * (c[0][0] + c[1][0]), 0.5f * (c[0][1] + c[1][1]), 0.5f * (c[0][2] + c[1][2]), 0.9f };

		lrg_environment_set_fog (sky, TRUE, LRG_FOG_TYPE_EXPONENTIAL, haze, 0.0012f, 0.0f, 0.0f);
	}
	/* it rises on the right, stands high behind the camera, and sets on the left */
	angles[0] = is_day ? (gfloat) -MAX (asin (CLAMP (height * 0.8, 0.0, 1.0)), 0.06) : -0.9f;
	angles[1] = is_day ? (gfloat) (0.5 * G_PI - turn) : 0.7f;
	lrg_entity3d_set_rotation_euler (sun, angles);
	{
		const gfloat up = (gfloat) CLAMP (height / 0.4, 0.0, 1.0);

		lrg_light_component_set_color (LRG_LIGHT_COMPONENT (shine), is_day ? 1.0f : 0.59f, is_day ? 0.66f + 0.30f * up : 0.69f, is_day ? 0.38f + 0.52f * up : 1.0f);
		g_object_set (shine, "intensity", is_day ? (gfloat) (1.7 * CLAMP ((height + 0.03) / 0.25, 0.0, 1.0)) : 0.16f, NULL);
	}
}

static gboolean
village_open (Village     *village,
              const gchar *path,
              gboolean     quiet,
              GError     **error)
{
	static const gchar *const houses[] = { "Bakery Door", "Cottage Door", "Workshop Door" };
	guint                     i;

	memset (village, 0, sizeof *village);
	village->quiet = quiet;
	village->lines = g_ptr_array_new_with_free_func (g_free);
	village->world = lrg_world3d_new ();
	village->level = lrg_level_load_world3d (path, village->world, error);
	if (village->level == NULL)
		return FALSE;
	village->whole = lrg_life_component_find (village->world);
	if (village->whole == NULL || part (village, "Box") == NULL)
	{
		g_set_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA, "%s has no life3d or no fuse box", path);
		return FALSE;
	}
	village->life = lrg_life_component_get_life (village->whole);
	lrg_world3d_step (village->world, STEP);
	g_signal_connect (part (village, "Box"), "opened", G_CALLBACK (on_opened), village);
	g_signal_connect (village->life, "action-changed", G_CALLBACK (on_action), village);
	for (i = 0; i < G_N_ELEMENTS (houses); i++)
	{
		LrgEntity3D *door = lrg_world3d_find_by_name (village->world, houses[i]);

		if (door != NULL)
			g_signal_connect (lrg_entity3d_get_component (door, LRG_TYPE_DOOR_COMPONENT), "opened", G_CALLBACK (on_door), village);
	}
	light_the_day (village);
	return TRUE;
}

static void
village_close (Village *village)
{
	if (village->life != NULL)
		g_signal_handlers_disconnect_by_data (village->life, village);
	g_clear_object (&village->world);
	g_clear_object (&village->level);
	g_clear_pointer (&village->lines, g_ptr_array_unref);
}

static void
forget_kiln (Village *village)
{
	(void) lrg_electric_part_component_set_closed (part (village, "Kiln"), TRUE);
	say (village, "%s", "somebody leaves the kiln on");
}

static void
village_step (Village *village)
{
	const gdouble before = get_hour (village);
	gdouble       now;

	lrg_world3d_step (village->world, STEP);
	village->time += (gdouble) STEP;
	now = get_hour (village);
	if (now < before)
		village->forgot = FALSE;
	if (!village->forgot && before < FORGET && now >= FORGET)
	{
		village->forgot = TRUE;
		forget_kiln (village);
	}
	light_the_day (village);
	mend (village);
}

static void
village_go_to (Village *village,
               gdouble  hour)
{
	gdouble hours = hour - get_hour (village);

	if (hours <= 0.0)
		hours += 24.0;
	(void) lrg_world_clock_skip (get_clock (village), hours * 3600.0);
}

/* --- without a window ------------------------------------------------------------ */

#define CHECK(what, ok) G_STMT_START { \
	gboolean _ok = (ok); \
	g_print ("%s - %s\n", _ok ? "ok" : "not ok", what); \
	failures += _ok ? 0 : 1; \
} G_STMT_END

static gboolean
is_at (Village     *village,
       const gchar *name,
       const gchar *task)
{
	LrgLifeReading now;

	return lrg_life_read (village->life, lrg_life_find (village->life, name), &now) && now.busy && g_strcmp0 (now.task, task) == 0;
}

static void
go_on (Village *village,
       gdouble  seconds)
{
	guint n = (guint) (seconds * 60.0);

	while (n-- > 0)
		village_step (village);
}

static int
self_test (const gchar *path)
{
	Village           village;
	g_autoptr(GError) error = NULL;
	guint             failures = 0;
	guint             asleep = 0;
	guint             doors;
	guint             i;

	if (!village_open (&village, path, FALSE, &error))
	{
		g_printerr ("village-day: %s\n", error->message);
		village_close (&village);
		return 1;
	}
	go_on (&village, 75.0);
	CHECK ("the baker sells, and three are at work", is_at (&village, "Tom", "sell") && is_at (&village, "Ada", "work") &&
	       is_at (&village, "Ida", "work") && is_at (&village, "Sam", "work"));
	doors = village.doors;
	CHECK ("they went in by the door", doors >= 1);
	CHECK ("there is light where they work", watts (&village, "Workshop Lamp") > 80.0);
	CHECK ("the lamps of the street are off by day", watts (&village, "Street Lamp 1") < 1e-6);

	village_go_to (&village, 19.0);
	go_on (&village, 40.0);
	CHECK ("the lamps of the street are on at dusk", watts (&village, "Street Lamp 1") > 100.0 && watts (&village, "Street Lamp 4") > 100.0 && drawn (&village) > 400.0);
	CHECK ("nobody left the light on in the workshop", watts (&village, "Workshop Lamp") < 1e-6);
	for (i = 0; i < 60 * 200 && village.opened == 0; i++)
		village_step (&village);
	go_on (&village, 0.5);
	CHECK ("the kiln is too much for the breaker", village.opened == 1);
	CHECK ("and all is dark", watts (&village, "Street Lamp 1") < 1e-6 && drawn (&village) < 1e-6);
	for (i = 0; i < 60 * 120 && village.dark; i++)
		village_step (&village);
	go_on (&village, 5.0);
	CHECK ("somebody goes and closes it", !village.dark && watts (&village, "Street Lamp 1") > 100.0 && village.opened == 1);

	village_go_to (&village, 23.0);
	go_on (&village, 90.0);
	for (i = 0; i < 4; i++)
		asleep += is_at (&village, people[i], "sleep");
	CHECK ("four are in bed", asleep == 4);
	CHECK ("the fifth is at the gate", is_at (&village, "Bruno", "guard"));

	village_go_to (&village, 3.4);
	go_on (&village, 45.0);
	CHECK ("bread is baked in the light", is_at (&village, "Tom", "bake") && watts (&village, "Bakery Lamp") > 80.0);
	village_close (&village);
	return failures == 0 ? 0 : 1;
}

/* --- the picture ----------------------------------------------------------------- */

static void
draw_names (Village     *village,
            LrgCamera3D *camera,
            Font         font)
{
	g_autoptr(GArray) all = lrg_life_list (village->life);
	guint             i;

	for (i = 0; i < all->len; i++)
	{
		g_autoptr(GrlVector3) world = NULL;
		LrgLifeReading        now;
		GrlVector2            at;
		gfloat                depth;
		Vector2               size;

		if (!lrg_life_read (village->life, g_array_index (all, guint, i), &now))
			continue;
		world = grl_vector3_new ((gfloat) now.position[0], (gfloat) now.position[1] + (g_strcmp0 (now.species, "person") == 0 ? 2.0f : 0.9f), (gfloat) now.position[2]);
		if (!lrg_camera3d_project_point (camera, world, GetScreenWidth (), GetScreenHeight (), &at, &depth))
			continue;
		size = MeasureTextEx (font, now.name, 20, 1);
		DrawTextEx (font, now.name, (Vector2) { at.x - 0.5f * size.x + 1, at.y - 19 }, 20, 1, (Color) { 0, 0, 0, 170 });
		DrawTextEx (font, now.name, (Vector2) { at.x - 0.5f * size.x, at.y - 20 }, 20, 1, WARM);
	}
}

static void
draw_panels (Village *village,
             Font     font)
{
	const guint  minutes = (guint) (get_hour (village) * 60.0);
	const gint   height = GetScreenHeight ();
	const gint   width = GetScreenWidth ();
	guint        i;

	DrawRectangleRounded ((Rectangle) { 20, 20, 760, 200 }, 0.06f, 8, PANEL);
	for (i = 0; i < G_N_ELEMENTS (people); i++)
	{
		const guint       id = lrg_life_find (village->life, people[i]);
		g_autofree gchar *why = id != 0 ? lrg_life_explain (village->life, id) : NULL;

		DrawTextEx (font, people[i], (Vector2) { 40, 36.0f + 34.0f * (gfloat) i }, 20, 1, WARM);
		if (why != NULL)
			DrawTextEx (font, why, (Vector2) { 130, 36.0f + 34.0f * (gfloat) i }, 20, 1, INK);
	}
	DrawRectangleRounded ((Rectangle) { (gfloat) width - 300.0f, 20, 280, 130 }, 0.08f, 8, PANEL);
	DrawTextEx (font, TextFormat ("%02u:%02u", minutes / 60u, minutes % 60u), (Vector2) { (gfloat) width - 280.0f, 32 }, 50, 2, INK);
	DrawTextEx (font, village->dark ? "no current" : TextFormat ("%.0f W", drawn (village)), (Vector2) { (gfloat) width - 280.0f, 104 }, 30, 1,
	            village->dark ? (Color) { 255, 116, 100, 255 } : WARM);
	if (village->lines->len > 0)
		DrawRectangleRounded ((Rectangle) { 20, (gfloat) height - 252.0f, 860, 196 }, 0.06f, 8, PANEL);
	for (i = 0; i < N_LINES && i < village->lines->len; i++)
	{
		const guint at = village->lines->len - MIN (N_LINES, village->lines->len) + i;

		DrawTextEx (font, g_ptr_array_index (village->lines, at), (Vector2) { 40, (gfloat) height - 238.0f + 29.0f * (gfloat) i }, 20, 1,
		            at + 1u == village->lines->len ? INK : DIM);
	}
	DrawRectangleRounded ((Rectangle) { 14, (gfloat) height - 46.0f, 1030, 34 }, 0.3f, 8, PANEL);
	DrawTextEx (font, "Arrows and wheel look   T an hour later   E evening   K the kiln   F faster   Space stop   Backspace again",
	            (Vector2) { 24, (gfloat) height - 40.0f }, 20, 1, INK);
}

int
main (int   argc,
      char *argv[])
{
	g_autoptr(GOptionContext)     context = NULL;
	g_autoptr(GError)             error = NULL;
	g_autoptr(GrlWindow)          window = NULL;
	g_autoptr(LrgWorld3DRenderer) renderer = NULL;
	g_autoptr(LrgCamera3D)        camera = NULL;
	g_autofree gchar             *path = NULL;
	g_autofree gchar             *directory = NULL;
	g_autofree gchar             *opt_screenshot = NULL;
	gint                          opt_frames = 600;
	gdouble                       opt_hour = -1.0;
	gdouble                       opt_turn = 12.0;
	gdouble                       opt_far = 30.0;
	gdouble                       opt_x = 0.0;
	gboolean                      opt_self_test = FALSE;
	gboolean                      opt_license = FALSE;
	gboolean                      stopped = FALSE;
	Village                       village;
	Font                          font;
	guint                         speed = 1;
	gint                          frame;
	GOptionEntry                  entries[] = {
		{ "level", 'l', 0, G_OPTION_ARG_FILENAME, &path, "Another level in which the things have the same names", "FILE" },
		{ "hour", 'H', 0, G_OPTION_ARG_DOUBLE, &opt_hour, "What time it is at the start (default 7.75)", "HOUR" },
		{ "turn", 0, 0, G_OPTION_ARG_DOUBLE, &opt_turn, "Where the camera stands (default 12)", "DEGREES" },
		{ "distance", 0, 0, G_OPTION_ARG_DOUBLE, &opt_far, "How far it stands off (default 30)", "M" },
		{ "x", 0, 0, G_OPTION_ARG_DOUBLE, &opt_x, "Where along the street it looks (default 0)", "M" },
		{ "screenshot", 's', 0, G_OPTION_ARG_FILENAME, &opt_screenshot, "Save a PNG after --frames frames and exit", "FILE" },
		{ "frames", 'f', 0, G_OPTION_ARG_INT, &opt_frames, "Frames before --screenshot (default 600)", "N" },
		{ "self-test", 0, 0, G_OPTION_ARG_NONE, &opt_self_test, "Live through a day and a night without a window and check it", NULL },
		{ "license", 0, 0, G_OPTION_ARG_NONE, &opt_license, "Print the license and exit", NULL },
		{ NULL }
	};

	context = g_option_context_new ("- five people, their hours, and a power cut at dusk");
	g_option_context_add_main_entries (context, entries, NULL);
	g_option_context_set_description (context,
		"Examples:\n"
		"  village-day\n"
		"  village-day --hour 19.5\n"
		"  village-day --hour 19.5 --frames 3000 --screenshot dark.png\n"
		"  village-day --self-test\n");
	if (!g_option_context_parse (context, &argc, &argv, &error))
	{
		g_printerr ("village-day: %s\n", error->message);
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
		path = g_strdup (g_file_test ("data/life/village.rlevel", G_FILE_TEST_EXISTS) ? "data/life/village.rlevel" : "examples/data/life/village.rlevel");
	if (opt_self_test)
		return self_test (path);

	SetTraceLogLevel (LOG_WARNING);
	SetConfigFlags (FLAG_MSAA_4X_HINT);
	window = grl_window_new (1920, 1080, "libregnum - five people and their hours");
	if (!IsWindowReady ())
	{
		g_printerr ("village-day: no window\n");
		return 1;
	}
	grl_window_set_target_fps (window, 60);
	font = GetFontDefault ();
	if (!village_open (&village, path, FALSE, &error))
	{
		g_printerr ("village-day: %s\n", error->message);
		village_close (&village);
		return 1;
	}
	if (opt_hour >= 0.0)
		village_go_to (&village, fmod (opt_hour, 24.0));
	directory = g_path_get_dirname (path);
	renderer = lrg_world3d_renderer_new ();
	lrg_world3d_renderer_set_base_dir (renderer, directory);
	camera = lrg_camera3d_new ();
	lrg_camera3d_set_fovy (camera, 42.0f);
	for (frame = 1; !grl_window_should_close (window); frame++)
	{
		guint i;

		if (opt_screenshot == NULL)
		{
			if (IsKeyPressed (KEY_BACKSPACE))
			{
				village_close (&village);
				if (!village_open (&village, path, FALSE, &error))
				{
					g_printerr ("village-day: %s\n", error->message);
					break;
				}
			}
			if (IsKeyPressed (KEY_T))
				(void) lrg_world_clock_skip (get_clock (&village), 3600.0);
			if (IsKeyPressed (KEY_E))
				village_go_to (&village, 19.5);
			if (IsKeyPressed (KEY_K))
				forget_kiln (&village);
			if (IsKeyPressed (KEY_F))
				speed = speed == 1 ? 4 : 1;
			if (IsKeyPressed (KEY_SPACE))
				stopped = !stopped;
			opt_turn = CLAMP (opt_turn + (gdouble) ((gfloat) (IsKeyDown (KEY_RIGHT) - IsKeyDown (KEY_LEFT)) * 40.0f * STEP), -80.0, 80.0);
			opt_x = CLAMP (opt_x + (gdouble) ((gfloat) (IsKeyDown (KEY_UP) - IsKeyDown (KEY_DOWN)) * 10.0f * STEP), -25.0, 25.0);
			opt_far = CLAMP (opt_far * pow (0.9, (gdouble) GetMouseWheelMove ()), 5.0, 60.0);
		}
		for (i = 0; i < speed && !stopped; i++)
			village_step (&village);
		if (opt_screenshot != NULL && frame + 30 < opt_frames)
			continue;
		{
			const gdouble turn = opt_turn * G_PI / 180.0;

			lrg_camera3d_set_position_xyz (camera, (gfloat) (opt_x + opt_far * sin (turn)), (gfloat) (1.2 + 0.26 * opt_far), (gfloat) (-4.0 + opt_far * cos (turn)));
			lrg_camera3d_set_target_xyz (camera, (gfloat) opt_x, 1.6f, -4.0f);
		}
		grl_window_begin_drawing (window);
		lrg_world3d_renderer_render (renderer, village.world, camera, NULL, 0, 0);
		draw_names (&village, camera, font);
		draw_panels (&village, font);
		if (opt_screenshot != NULL && frame >= opt_frames)
		{
			Image image;

			EndDrawing ();
			image = LoadImageFromScreen ();
			if (!ExportImage (image, opt_screenshot))
				g_printerr ("village-day: could not write %s\n", opt_screenshot);
			UnloadImage (image);
			break;
		}
		grl_window_end_drawing (window);
	}
	lrg_world3d_renderer_release (renderer);
	g_clear_object (&renderer);
	village_close (&village);
	return 0;
}
