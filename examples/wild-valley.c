/* wild-valley.c - a herd, two wolves and the wind, on libregnum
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
 * data/life/valley.rlevel is an ordinary level: a landscape, eight deer, two wolves, grass
 * and water.  Nothing in this program says what an animal does.  It turns the wind, makes
 * the wolves hungry, fires a shot, and shows what goes on in their heads.
 */

#include <libregnum.h>
#include <graylib.h>
#include <raylib.h>
#include <math.h>
#include <string.h>

#define STEP    (1.0f / 60.0f)
#define N_LINES 6u
#define COME    100.0        /* s after which the wolves come: by then the wind has spread what there is to smell */

static const Color INK = { 232, 234, 240, 255 };
static const Color DIM = { 158, 164, 180, 255 };
static const Color PANEL = { 14, 16, 24, 190 };
static const Color DEER = { 236, 200, 140, 255 };
static const Color WOLF = { 255, 116, 100, 255 };

static const gchar license_text[] =
	"wild-valley - a herd, two wolves and the wind\n"
	"Copyright 2026 Zach Podbielniak\n"
	"\n"
	"This program is free software: you can redistribute it and/or modify\n"
	"it under the terms of the GNU Affero General Public License as published by\n"
	"the Free Software Foundation, either version 3 of the License, or\n"
	"(at your option) any later version.\n";

/* A valley, and what is looked at in it. */
typedef struct
{
	LrgWorld3D       *world;
	LrgLevel         *level;
	LrgLifeComponent *whole;
	LrgLife          *life;       /* of @whole */
	GPtrArray        *lines;      /* (element-type utf8): what has happened, the newest last */
	gdouble           time;
	gdouble           wind;       /* m/s along z */
	guint             chosen;     /* the number of the one the camera follows */
	gboolean          quiet;
	gboolean          held;       /* the wolves still lie in wait */
} Valley;

static void
say (Valley      *valley,
     const gchar *format,
     ...) G_GNUC_PRINTF (2, 3);

static void
say (Valley      *valley,
     const gchar *format,
     ...)
{
	g_autofree gchar *text = NULL;
	va_list           args;

	va_start (args, format);
	text = g_strdup_vprintf (format, args);
	va_end (args);
	if (!valley->quiet)
		g_print ("%7.2f s  %s\n", valley->time, text);
	g_ptr_array_add (valley->lines, g_strdup_printf ("%5.0f s   %s", valley->time, text));
}

/* --- what happens ------------------------------------------------------------- */

/* Only what matters to a watcher: flight, the hunt, and its end. */
static void
on_action (LrgLife      *life,
           guint         id,
           LrgLifeAction action,
           gpointer      user_data)
{
	Valley           *valley = user_data;
	g_autofree gchar *why = NULL;
	LrgLifeReading    now;

	if ((action != LRG_LIFE_ACTION_FLEE && action != LRG_LIFE_ACTION_HUNT) || !lrg_life_read (life, id, &now))
		return;
	why = lrg_life_explain (life, id);
	say (valley, "%s %s", now.name, why);
}

static void
on_died (LrgLife     *life,
         guint        id,
         guint        by,
         const gchar *cause,
         gpointer     user_data)
{
	Valley        *valley = user_data;
	LrgLifeReading now;
	LrgLifeReading who;

	if (!lrg_life_read (life, id, &now))
		return;
	if (by != 0 && lrg_life_read (life, by, &who))
		say (valley, "%s is killed by %s", now.name, who.name);
	else
		say (valley, "%s dies: %s", now.name, cause);
}

static void
set_wind (Valley *valley,
          gdouble wind)
{
	gchar            speed[G_ASCII_DTOSTR_BUF_SIZE];
	g_autofree gchar *text = g_strdup_printf ("0 %s", g_ascii_dtostr (speed, sizeof speed, wind));

	valley->wind = wind;
	g_object_set (valley->whole, "wind", text, NULL);
}

/* The wolves stay where they are, or go where they like, two days after their last kill. */
static void
hold_wolves (Valley  *valley,
             gboolean held)
{
	g_autoptr(GArray) all = lrg_life_list (valley->life);
	guint             i;

	for (i = 0; i < all->len; i++)
	{
		const guint    id = g_array_index (all, guint, i);
		LrgLifeReading now;

		if (!lrg_life_read (valley->life, id, &now) || g_strcmp0 (now.species, "wolf") != 0)
			continue;
		(void) lrg_life_send (valley->life, id, held ? now.position : NULL, 0.0);
		if (!held)
			(void) lrg_life_set_need (valley->life, id, LRG_LIFE_NEED_FOOD, 60.0);
	}
	valley->held = held;
}

static gboolean
valley_open (Valley      *valley,
             const gchar *path,
             gboolean     quiet,
             GError     **error)
{
	memset (valley, 0, sizeof *valley);
	valley->quiet = quiet;
	valley->lines = g_ptr_array_new_with_free_func (g_free);
	valley->world = lrg_world3d_new ();
	valley->level = lrg_level_load_world3d (path, valley->world, error);
	if (valley->level == NULL)
		return FALSE;
	valley->whole = lrg_life_component_find (valley->world);
	if (valley->whole == NULL)
	{
		g_set_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA, "%s has no life3d", path);
		return FALSE;
	}
	valley->wind = 3.0;
	lrg_world3d_step (valley->world, STEP);
	valley->life = lrg_life_component_get_life (valley->whole);
	valley->chosen = lrg_life_find (valley->life, "Bella");
	g_signal_connect (valley->life, "action-changed", G_CALLBACK (on_action), valley);
	g_signal_connect (valley->life, "died", G_CALLBACK (on_died), valley);
	hold_wolves (valley, TRUE);
	return TRUE;
}

static void
valley_close (Valley *valley)
{
	if (valley->life != NULL)
		g_signal_handlers_disconnect_by_data (valley->life, valley);
	g_clear_object (&valley->world);
	g_clear_object (&valley->level);
	g_clear_pointer (&valley->lines, g_ptr_array_unref);
}

static void
valley_step (Valley *valley)
{
	lrg_world3d_step (valley->world, STEP);
	valley->time += (gdouble) STEP;
	if (valley->held && valley->time >= COME)
	{
		hold_wolves (valley, FALSE);
		say (valley, "%s", "the wolves are hungry");
	}
}

static gdouble
nearest_of (Valley         *valley,
            const gchar    *species,
            const gdouble  *to)
{
	g_autoptr(GArray) all = lrg_life_list (valley->life);
	gdouble           least = G_MAXDOUBLE;
	guint             i;

	for (i = 0; i < all->len; i++)
	{
		LrgLifeReading now;

		if (lrg_life_read (valley->life, g_array_index (all, guint, i), &now) && now.alive && g_strcmp0 (now.species, species) == 0)
			least = MIN (least, hypot (now.position[0] - to[0], now.position[2] - to[2]));
	}
	return least;
}

/* --- without a window --------------------------------------------------------- */

#define CHECK(what, ok) G_STMT_START { \
	gboolean _ok = (ok); \
	g_print ("%s - %s\n", _ok ? "ok" : "not ok", what); \
	failures += _ok ? 0 : 1; \
} G_STMT_END

/* How near the wolves get at night before one of the herd runs, m; -1 for never. */
static gdouble
how_near (const gchar *path,
          gdouble      wind,
          gchar      **out_why,
          GError     **error)
{
	Valley  valley;
	gdouble near = -1.0;
	guint   i;

	if (!valley_open (&valley, path, TRUE, error))
	{
		valley_close (&valley);
		return -1.0;
	}
	(void) lrg_world_clock_set_date (lrg_life_component_get_clock (valley.whole), 2026, 9, 14, 23.5);
	set_wind (&valley, wind);
	for (i = 0; i < 60 * 240 && near < 0.0; i++)
	{
		g_autoptr(GArray) all = NULL;
		guint             k;

		valley_step (&valley);
		if (i % 6 != 0)
			continue;
		all = lrg_life_list (valley.life);
		for (k = 0; k < all->len && near < 0.0; k++)
		{
			const guint    id = g_array_index (all, guint, k);
			LrgLifeReading now;

			if (!lrg_life_read (valley.life, id, &now) || g_strcmp0 (now.species, "deer") != 0 || now.action != LRG_LIFE_ACTION_FLEE)
				continue;
			near = nearest_of (&valley, "wolf", now.position);
			*out_why = lrg_life_explain (valley.life, id);
		}
	}
	valley_close (&valley);
	return near;
}

static int
self_test (const gchar *path)
{
	static const gdouble here[3] = { 0.0, 1.0, -60.0 };
	Valley               valley;
	g_autoptr(GError)    error = NULL;
	g_autofree gchar    *upwind = NULL;
	g_autofree gchar    *downwind = NULL;
	guint                failures = 0;
	guint                running = 0;
	gdouble              far;
	gdouble              near;
	guint                i;

	if (!valley_open (&valley, path, FALSE, &error))
	{
		g_printerr ("wild-valley: %s\n", error->message);
		valley_close (&valley);
		return 1;
	}
	CHECK ("eight deer and two wolves", lrg_life_count (valley.life, "deer") == 8 && lrg_life_count (valley.life, "wolf") == 2);
	CHECK ("the woods beyond the hills are numbers", lrg_ecology_count (lrg_life_component_get_ecology (valley.whole), NULL, "deer") == 115);
	lrg_life_make_noise (valley.life, "shot", 0, here, 160.0);
	for (i = 0; i < 180; i++)
		valley_step (&valley);
	{
		g_autoptr(GArray) all = lrg_life_list (valley.life);

		for (i = 0; i < all->len; i++)
		{
			LrgLifeReading now;

			running += lrg_life_read (valley.life, g_array_index (all, guint, i), &now) && now.action == LRG_LIFE_ACTION_FLEE;
		}
	}
	CHECK ("everybody runs from a shot", running == 10);
	valley_close (&valley);

	/* at night there is only the nose, and what is heard */
	far = how_near (path, 3.0, &upwind, &error);
	near = how_near (path, -3.0, &downwind, &error);
	if (error != NULL)
		g_printerr ("wild-valley: %s\n", error->message);
	g_print ("wind from the wolves: a deer %s\nwind to the wolves: a deer %s\n", upwind != NULL ? upwind : "stays", downwind != NULL ? downwind : "stays");
	g_print ("%.0f m and %.0f m away\n", far, near);
	CHECK ("wolves upwind are smelled from afar", upwind != NULL && strstr (upwind, "smelled") != NULL && far > 130.0);
	CHECK ("against the wind they are seen, and later", downwind != NULL && strstr (downwind, "smelled") == NULL && near < far - 20.0);
	return failures == 0 ? 0 : 1;
}

/* --- the picture -------------------------------------------------------------- */

static gboolean
on_screen (LrgCamera3D *camera,
           gdouble      x,
           gdouble      y,
           gdouble      z,
           Vector2     *out,
           gfloat      *out_depth)
{
	g_autoptr(GrlVector3) world = grl_vector3_new ((gfloat) x, (gfloat) y, (gfloat) z);
	GrlVector2            place;

	if (!lrg_camera3d_project_point (camera, world, GetScreenWidth (), GetScreenHeight (), &place, out_depth) || *out_depth < 0.5f)
		return FALSE;
	out->x = place.x;
	out->y = place.y;
	return TRUE;
}

/* What drifts through the air: whose scent, and how strong. */
static void
draw_scent (Valley      *valley,
            LrgCamera3D *camera)
{
	LrgScentField *scent = lrg_life_get_scent (valley->life);
	guint          n = 0;
	guint          i;

	lrg_scent_field_get_counts (scent, &n, NULL);
	for (i = 0; i < n; i++)
	{
		LrgLifeReading who;
		gdouble        at[3];
		gdouble        width;
		guint          channel;
		Vector2        middle;
		gfloat         depth;
		Color          color;

		if (!lrg_scent_field_get_puff (scent, i, &channel, at, &width, NULL) ||
		    !on_screen (camera, at[0], at[1], at[2], &middle, &depth))
			continue;
		color = lrg_life_read (valley->life, channel, &who) && g_strcmp0 (who.species, "wolf") == 0 ? WOLF : DEER;
		/* thinner as it spreads */
		color.a = (guint8) CLAMP (90.0 / (1.0 + width), 8.0, 90.0);
		DrawCircleV (middle, CLAMP ((gfloat) width * 900.0f / depth, 1.5f, 60.0f), color);
	}
}

static void
draw_names (Valley      *valley,
            LrgCamera3D *camera,
            Font         font)
{
	g_autoptr(GArray) all = lrg_life_list (valley->life);
	guint             i;

	for (i = 0; i < all->len; i++)
	{
		const guint    id = g_array_index (all, guint, i);
		LrgLifeReading now;
		Vector2        at;
		gfloat         depth;
		Vector2        size;
		const gchar   *text;

		if (!lrg_life_read (valley->life, id, &now) ||
		    !on_screen (camera, now.position[0], now.position[1] + (g_strcmp0 (now.species, "wolf") == 0 ? 1.15 : 1.75), now.position[2], &at, &depth))
			continue;
		text = depth < 60.0f || id == valley->chosen ? TextFormat ("%s", now.name) : "";
		size = MeasureTextEx (font, text, 20, 1);
		DrawTextEx (font, text, (Vector2) { at.x - 0.5f * size.x + 1, at.y - 19 }, 20, 1, (Color) { 0, 0, 0, 170 });
		DrawTextEx (font, text, (Vector2) { at.x - 0.5f * size.x, at.y - 20 }, 20, 1, g_strcmp0 (now.species, "wolf") == 0 ? WOLF : DEER);
		DrawCircleV (at, id == valley->chosen ? 5.0f : 3.0f, g_strcmp0 (now.species, "wolf") == 0 ? WOLF : DEER);
	}
}

static void
draw_mind (Valley *valley,
           Font    font)
{
	static const struct { LrgLifeNeed need; const gchar *label; } needs[] = {
		{ LRG_LIFE_NEED_FOOD, "Food" }, { LRG_LIFE_NEED_WATER, "Water" }, { LRG_LIFE_NEED_SLEEP, "Sleep" },
		{ LRG_LIFE_NEED_SAFETY, "Safety" }, { LRG_LIFE_NEED_COMPANY, "Company" }
	};
	g_autofree gchar *why = lrg_life_explain (valley->life, valley->chosen);
	LrgLifeReading    now;
	guint             i;

	if (why == NULL || !lrg_life_read (valley->life, valley->chosen, &now))
		return;
	DrawRectangleRounded ((Rectangle) { 20, 20, 660, 232 }, 0.06f, 8, PANEL);
	DrawTextEx (font, now.name, (Vector2) { 40, 34 }, 28, 1, g_strcmp0 (now.species, "wolf") == 0 ? WOLF : DEER);
	DrawTextEx (font, why, (Vector2) { 40, 68 }, 20, 1, INK);
	for (i = 0; i < G_N_ELEMENTS (needs); i++)
	{
		const gfloat y = 102.0f + 27.0f * (gfloat) i;
		const gfloat much = (gfloat) CLAMP (now.needs[needs[i].need], 0.0, 1.0);

		DrawTextEx (font, needs[i].label, (Vector2) { 40, y }, 20, 1, DIM);
		DrawRectangleRounded ((Rectangle) { 150, y + 3, 300, 14 }, 0.9f, 6, (Color) { 255, 255, 255, 28 });
		if (much > 0.02f)
			DrawRectangleRounded ((Rectangle) { 150, y + 3, 300.0f * much, 14 }, 0.9f, 6, now.need == needs[i].need ? WOLF : DEER);
	}
	DrawTextEx (font, TextFormat ("%.1f m/s", hypot (now.velocity[0], now.velocity[2])), (Vector2) { 480, 102 }, 20, 1, INK);
	DrawTextEx (font, TextFormat ("Breath %.0f %%", 100.0 * now.breath), (Vector2) { 480, 129 }, 20, 1, INK);
	DrawTextEx (font, TextFormat ("Health %.0f %%", 100.0 * now.health), (Vector2) { 480, 156 }, 20, 1, INK);
}

static void
draw_rest (Valley *valley,
           Font    font)
{
	const gint height = GetScreenHeight ();
	guint      i;

	if (valley->lines->len > 0)
		DrawRectangleRounded ((Rectangle) { 20, (gfloat) height - 252.0f, 860, 196 }, 0.06f, 8, PANEL);
	for (i = 0; i < N_LINES && i < valley->lines->len; i++)
	{
		const guint at = valley->lines->len - MIN (N_LINES, valley->lines->len) + i;

		DrawTextEx (font, g_ptr_array_index (valley->lines, at), (Vector2) { 40, (gfloat) height - 238.0f + 29.0f * (gfloat) i }, 20, 1,
		            at + 1u == valley->lines->len ? INK : DIM);
	}
	DrawRectangleRounded ((Rectangle) { (gfloat) GetScreenWidth () - 490.0f, 20, 470, 40 }, 0.3f, 8, PANEL);
	DrawRectangleRounded ((Rectangle) { 14, (gfloat) height - 46.0f, 1130, 34 }, 0.3f, 8, PANEL);
	DrawTextEx (font, TextFormat ("Wind %.0f m/s, %s the wolves came from", fabs (valley->wind), valley->wind > 0.0 ? "from where" : "to where"),
	            (Vector2) { (gfloat) GetScreenWidth () - 470.0f, 30 }, 20, 1, INK);
	DrawTextEx (font, "Tab the next one   Arrows and wheel look   W turn the wind   G a shot   H hungry wolves   X scent   Backspace again",
	            (Vector2) { 24, (gfloat) height - 40.0f }, 20, 1, INK);
}

/* The next one that lives. */
static void
choose_next (Valley *valley)
{
	g_autoptr(GArray) all = lrg_life_list (valley->life);
	guint             at = 0;
	guint             i;

	for (i = 0; i < all->len; i++)
		if (g_array_index (all, guint, i) == valley->chosen)
			at = i + 1;
	if (all->len > 0)
		valley->chosen = g_array_index (all, guint, at % all->len);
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
	g_autofree gchar             *opt_follow = NULL;
	gint                          opt_frames = 600;
	gdouble                       opt_turn = 25.0;
	gdouble                       opt_far = 11.0;
	gdouble                       opt_wind = 3.0;
	gboolean                      opt_self_test = FALSE;
	gboolean                      opt_license = FALSE;
	gboolean                      scent = TRUE;
	Valley                        valley;
	Font                          font;
	gdouble                       eye[3] = { 0.0 };
	gint                          frame;
	GOptionEntry                  entries[] = {
		{ "level", 'l', 0, G_OPTION_ARG_FILENAME, &path, "Another level with a life3d", "FILE" },
		{ "follow", 0, 0, G_OPTION_ARG_STRING, &opt_follow, "Whom the camera follows (default Bella)", "NAME" },
		{ "wind", 'w', 0, G_OPTION_ARG_DOUBLE, &opt_wind, "Wind, below 0 toward the wolves (default 3)", "M/S" },
		{ "turn", 0, 0, G_OPTION_ARG_DOUBLE, &opt_turn, "Where the camera stands (default 25)", "DEGREES" },
		{ "distance", 0, 0, G_OPTION_ARG_DOUBLE, &opt_far, "How far it stands off (default 11)", "M" },
		{ "screenshot", 's', 0, G_OPTION_ARG_FILENAME, &opt_screenshot, "Save a PNG after --frames frames and exit", "FILE" },
		{ "frames", 'f', 0, G_OPTION_ARG_INT, &opt_frames, "Frames before --screenshot (default 600)", "N" },
		{ "self-test", 0, 0, G_OPTION_ARG_NONE, &opt_self_test, "Let the wolves come without a window, with either wind, and check it", NULL },
		{ "license", 0, 0, G_OPTION_ARG_NONE, &opt_license, "Print the license and exit", NULL },
		{ NULL }
	};

	context = g_option_context_new ("- a herd, two wolves and the wind");
	g_option_context_add_main_entries (context, entries, NULL);
	g_option_context_set_description (context,
		"Examples:\n"
		"  wild-valley\n"
		"  wild-valley --wind -3 --follow Akela\n"
		"  wild-valley --frames 1500 --screenshot valley.png\n"
		"  wild-valley --self-test\n");
	if (!g_option_context_parse (context, &argc, &argv, &error))
	{
		g_printerr ("wild-valley: %s\n", error->message);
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
		path = g_strdup (g_file_test ("data/life/valley.rlevel", G_FILE_TEST_EXISTS) ? "data/life/valley.rlevel" : "examples/data/life/valley.rlevel");
	if (opt_self_test)
		return self_test (path);

	SetTraceLogLevel (LOG_WARNING);
	SetConfigFlags (FLAG_MSAA_4X_HINT);
	window = grl_window_new (1920, 1080, "libregnum - a herd, two wolves and the wind");
	if (!IsWindowReady ())
	{
		g_printerr ("wild-valley: no window\n");
		return 1;
	}
	grl_window_set_target_fps (window, 60);
	font = GetFontDefault ();
	if (!valley_open (&valley, path, FALSE, &error))
	{
		g_printerr ("wild-valley: %s\n", error->message);
		valley_close (&valley);
		return 1;
	}
	set_wind (&valley, opt_wind);
	if (opt_follow != NULL && lrg_life_find (valley.life, opt_follow) != 0)
		valley.chosen = lrg_life_find (valley.life, opt_follow);
	directory = g_path_get_dirname (path);
	renderer = lrg_world3d_renderer_new ();
	lrg_world3d_renderer_set_base_dir (renderer, directory);
	camera = lrg_camera3d_new ();
	lrg_camera3d_set_fovy (camera, 45.0f);
	for (frame = 1; !grl_window_should_close (window); frame++)
	{
		LrgLifeReading now;

		if (opt_screenshot == NULL)
		{
			if (IsKeyPressed (KEY_BACKSPACE))
			{
				valley_close (&valley);
				if (!valley_open (&valley, path, FALSE, &error))
				{
					g_printerr ("wild-valley: %s\n", error->message);
					break;
				}
			}
			if (IsKeyPressed (KEY_TAB))
				choose_next (&valley);
			if (IsKeyPressed (KEY_W))
			{
				set_wind (&valley, -valley.wind);
				say (&valley, "%s", "the wind turns");
			}
			if (IsKeyPressed (KEY_H))
			{
				hold_wolves (&valley, FALSE);
				say (&valley, "%s", "the wolves are hungry");
			}
			if (IsKeyPressed (KEY_G))
			{
				const gdouble at[3] = { eye[0], eye[1] + 1.0, eye[2] };

				say (&valley, "%s", "a shot");
				lrg_life_make_noise (valley.life, "shot", 0, at, 160.0);
			}
			if (IsKeyPressed (KEY_X))
				scent = !scent;
			opt_turn += (gdouble) ((gfloat) (IsKeyDown (KEY_RIGHT) - IsKeyDown (KEY_LEFT)) * 60.0f * STEP);
			opt_far = CLAMP (opt_far * pow (0.9, (gdouble) GetMouseWheelMove ()), 3.0, 120.0);
		}
		valley_step (&valley);
		/* on the way to a picture there is no need to draw */
		if (opt_screenshot != NULL && frame + 30 < opt_frames)
			continue;
		if (lrg_life_read (valley.life, valley.chosen, &now))
		{
			const gdouble turn = opt_turn * G_PI / 180.0;
			const gdouble ease = eye[1] == 0.0 ? 1.0 : 0.12;
			guint         k;

			for (k = 0; k < 3; k++)
				eye[k] += ease * (now.position[k] - eye[k]);
			lrg_camera3d_set_position_xyz (camera, (gfloat) (eye[0] + opt_far * sin (turn)), (gfloat) (eye[1] + 1.4 + 0.12 * opt_far), (gfloat) (eye[2] + opt_far * cos (turn)));
			lrg_camera3d_set_target_xyz (camera, (gfloat) eye[0], (gfloat) eye[1] + 0.9f, (gfloat) eye[2]);
		}
		grl_window_begin_drawing (window);
		lrg_world3d_renderer_render (renderer, valley.world, camera, NULL, 0, 0);
		if (scent)
			draw_scent (&valley, camera);
		draw_names (&valley, camera, font);
		draw_mind (&valley, font);
		draw_rest (&valley, font);
		if (opt_screenshot != NULL && frame >= opt_frames)
		{
			Image image;

			EndDrawing ();
			image = LoadImageFromScreen ();
			if (!ExportImage (image, opt_screenshot))
				g_printerr ("wild-valley: could not write %s\n", opt_screenshot);
			UnloadImage (image);
			break;
		}
		grl_window_end_drawing (window);
	}
	lrg_world3d_renderer_release (renderer);
	g_clear_object (&renderer);
	valley_close (&valley);
	return 0;
}
