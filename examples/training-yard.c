/* training-yard.c - a first person game and a third person game in one level, made from templates
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * All that this program does for its player is to name them, their gun and the switches. Feet
 * that sink into mud, sights before the eye, recoil, magazines and grenades are those of
 * walker3d, shooter3d, firearm3d and grenade3d in data/training-yard.rlevel.
 *
 * With --self-test and --screenshot nobody has to press anything: actions of the input map are
 * held down by a script, as keys would do it.
 */

#include <libregnum.h>
#include <graylib.h>
#include <raylib.h>
#include <rlgl.h>

#include "lrg-example-film.h"

#include <math.h>

#define STEP   (1.0 / 60.0)
#define LENGTH (17.0)           /* s of the script */

/* what both games share */
typedef struct
{
	gchar              *data;       /* folder */
	LrgWorld3D         *world;
	LrgWorld3DRenderer *renderer;
	LrgGameTemplate    *game;
	Font                font;
	gboolean            third;
	gboolean            scripted;   /* the picture is drawn by main() */
	gboolean            rifle;
	guint               shots;
	guint               holes[3];
	guint               slips;
	guint               thrown;
	guint               steps;
	gdouble             kick;       /* degrees that the view went up, at the most */
	gfloat              at[3];
} Yard;

static Yard yard;

/* ==========================================================================
 * The player
 * ========================================================================== */

/* hands the player a gun, and puts the other one out of sight */
static void
take_gun (gboolean rifle)
{
	const gchar *name = rifle ? "Rifle" : "Pistol";

	yard.rifle = rifle;
	lrg_entity3d_set_visible (lrg_world3d_find_by_name (yard.world, "Rifle"), rifle);
	lrg_entity3d_set_visible (lrg_world3d_find_by_name (yard.world, "Pistol"), !rifle);
	if (yard.third)
		lrg_third_person_template_set_level (LRG_THIRD_PERSON_TEMPLATE (yard.game), yard.world, "Sam", name);
	else
		lrg_fps_template_set_level (LRG_FPS_TEMPLATE (yard.game), yard.world, "Sam", name);
}

static void
on_fired (LrgFPSTemplate *game,
          gboolean        primary,
          gpointer        data)
{
	(void) game;
	(void) primary;
	(void) data;
	yard.shots++;
}

static void
on_attacked (LrgThirdPersonTemplate *game,
             gint                    kind,
             gpointer                data)
{
	(void) game;
	(void) kind;
	(void) data;
	yard.shots++;
}

static void
on_slipped (LrgGameTemplate *game,
            guint            side,
            gpointer         data)
{
	(void) game;
	(void) side;
	(void) data;
	yard.slips++;
}

static void
on_thrown (LrgGameTemplate *game,
           LrgEntity3D     *grenade,
           gpointer         data)
{
	(void) game;
	(void) grenade;
	(void) data;
	yard.thrown++;
}

static void
on_stepped (LrgWalkerComponent *walker,
            guint               side,
            gpointer            data)
{
	(void) walker;
	(void) side;
	(void) data;
	yard.steps++;
}

static void
on_hole (LrgFailureComponent  *board,
         const LrgFailureMark *mark,
         gpointer              at,
         gpointer              fly,
         guint                *count)
{
	(void) board;
	(void) mark;
	(void) at;
	(void) fly;
	(*count)++;
}

/* ==========================================================================
 * Two games
 * ========================================================================== */

/* the one state that both have: playing */
typedef LrgGameState      YardState;
typedef LrgGameStateClass YardStateClass;

GType yard_state_get_type (void);
G_DEFINE_TYPE (YardState, yard_state, LRG_TYPE_GAME_STATE)

static void
yard_state_nothing (LrgGameState *state)
{
	(void) state;
}

static void
yard_state_update (LrgGameState *state,
                   gdouble       delta)
{
	(void) state;
	(void) delta;
}

static void
yard_state_class_init (YardStateClass *klass)
{
	klass->enter = klass->exit = klass->draw = yard_state_nothing;
	klass->update = yard_state_update;
}

static void
yard_state_init (YardState *self)
{
	(void) self;
}

static LrgGameState *
make_state (LrgGameTemplate *game)
{
	(void) game;
	return g_object_new (yard_state_get_type (), NULL);
}

typedef LrgFPSTemplate              FirstYard;
typedef LrgFPSTemplateClass         FirstYardClass;
typedef LrgThirdPersonTemplate      ThirdYard;
typedef LrgThirdPersonTemplateClass ThirdYardClass;

GType first_yard_get_type (void);
GType third_yard_get_type (void);
G_DEFINE_TYPE (FirstYard, first_yard, LRG_TYPE_FPS_TEMPLATE)
G_DEFINE_TYPE (ThirdYard, third_yard, LRG_TYPE_THIRD_PERSON_TEMPLATE)

static void
draw_level (void)
{
	/* before the 3D mode of the template begins: the renderer has one of its own */
	if (!yard.scripted)
		lrg_world3d_renderer_render (yard.renderer, yard.world, NULL, NULL, GetScreenWidth (), GetScreenHeight ());
}

static void
write_help (void)
{
	const gfloat unit = (gfloat) GetScreenHeight () / 1080.0f;
	static const gchar *const lines[2] = {
		"WASD walk   Shift run   Alt sneak   C crouch   Space jump   right button aim   left button shoot",
		"R reload or clear a jam   G grenade (let go to throw)   Shift while aiming: hold the breath   1 rifle   2 pistol"
	};
	guint i;

	if (yard.scripted)
		return;
	for (i = 0; i < 2u; i++)
	{
		DrawTextEx (yard.font, lines[i], (Vector2) { 26.0f * unit, (22.0f + 34.0f * i) * unit }, 26.0f * unit, 0.0f, (Color) { 0, 0, 0, 190 });
		DrawTextEx (yard.font, lines[i], (Vector2) { 24.0f * unit, (20.0f + 34.0f * i) * unit }, 26.0f * unit, 0.0f, (Color) { 236, 238, 240, 255 });
	}
}

static void
draw_nothing (LrgGame3DTemplate *game)
{
	(void) game;
}

static void
first_yard_pre_draw (LrgGameTemplate *game)
{
	draw_level ();
	LRG_GAME_TEMPLATE_CLASS (first_yard_parent_class)->pre_draw (game);
}

static void
first_yard_draw_ui (LrgGame3DTemplate *game)
{
	LRG_GAME_3D_TEMPLATE_CLASS (first_yard_parent_class)->draw_ui (game);
	write_help ();
}

static void
first_yard_on_weapon_switch (LrgFPSTemplate *game,
                             gint            index)
{
	LRG_FPS_TEMPLATE_CLASS (first_yard_parent_class)->on_weapon_switch (game, index & 1);
	take_gun ((index & 1) == 0);
}

static void
first_yard_class_init (FirstYardClass *klass)
{
	LRG_GAME_TEMPLATE_CLASS (klass)->create_initial_state = make_state;
	LRG_GAME_TEMPLATE_CLASS (klass)->pre_draw = first_yard_pre_draw;
	LRG_GAME_3D_TEMPLATE_CLASS (klass)->draw_world = draw_nothing;
	LRG_GAME_3D_TEMPLATE_CLASS (klass)->draw_ui = first_yard_draw_ui;
	klass->on_weapon_switch = first_yard_on_weapon_switch;
}

static void
first_yard_init (FirstYard *self)
{
	(void) self;
}

static void
third_yard_pre_draw (LrgGameTemplate *game)
{
	draw_level ();
	LRG_GAME_TEMPLATE_CLASS (third_yard_parent_class)->pre_draw (game);
}

static void
third_yard_draw_ui (LrgGame3DTemplate *game)
{
	LRG_GAME_3D_TEMPLATE_CLASS (third_yard_parent_class)->draw_ui (game);
	write_help ();
}

static void
third_yard_post_update (LrgGameTemplate *game,
                        gdouble          delta)
{
	LRG_GAME_TEMPLATE_CLASS (third_yard_parent_class)->post_update (game, delta);
	if (IsKeyPressed (KEY_ONE) || IsKeyPressed (KEY_TWO))
		take_gun (IsKeyPressed (KEY_ONE));
}

static void
third_yard_class_init (ThirdYardClass *klass)
{
	LRG_GAME_TEMPLATE_CLASS (klass)->create_initial_state = make_state;
	LRG_GAME_TEMPLATE_CLASS (klass)->pre_draw = third_yard_pre_draw;
	LRG_GAME_TEMPLATE_CLASS (klass)->post_update = third_yard_post_update;
	LRG_GAME_3D_TEMPLATE_CLASS (klass)->draw_world = draw_nothing;
	LRG_GAME_3D_TEMPLATE_CLASS (klass)->draw_ui = third_yard_draw_ui;
}

static void
third_yard_init (ThirdYard *self)
{
	(void) self;
}

static LrgGameTemplate *
make_game (gboolean third,
           gint     width,
           gint     height)
{
	if (third)
	{
		LrgGameTemplate *game = g_object_new (third_yard_get_type (), "title", "Training yard", "window-width", width, "window-height", height,
		                     "move-speed", 1.7f, "run-multiplier", 2.4f, "jump-height", 0.45f, "gravity", 9.81f, "camera-height", 1.6f, "camera-distance", 3.9f,
		                     "aim-distance", 1.7f, "fov", 55.0f,
		                     "level-steps", TRUE, "level-guns", TRUE, "level-grenades", TRUE, "level-body", TRUE, NULL);

		lrg_third_person_template_set_shoulder_offset (LRG_THIRD_PERSON_TEMPLATE (game), 0.45f, 0.12f);
		return game;
	}
	return g_object_new (first_yard_get_type (), "title", "Training yard", "window-width", width, "window-height", height,
	                     "walk-speed", 1.7f, "sprint-multiplier", 2.4f, "jump-height", 0.45f, "gravity", 9.81f, "fov", 60.0f,
	                     "level-steps", TRUE, "level-guns", TRUE, "level-grenades", TRUE, NULL);
}

/* ==========================================================================
 * The script
 * ========================================================================== */

typedef GObject      QuietHost;
typedef GObjectClass QuietHostClass;

static void quiet_host_iface_init (LrgGameHostInterface *iface);
GType quiet_host_get_type (void);
G_DEFINE_TYPE_WITH_CODE (QuietHost, quiet_host, G_TYPE_OBJECT, G_IMPLEMENT_INTERFACE (LRG_TYPE_GAME_HOST, quiet_host_iface_init))

static LrgEngine *
quiet_host_get_engine (LrgGameHost *host)
{
	(void) host;
	return lrg_engine_get_default ();
}

static void
quiet_host_iface_init (LrgGameHostInterface *iface)
{
	iface->get_engine = quiet_host_get_engine;
}

static void
quiet_host_class_init (QuietHostClass *klass)
{
	(void) klass;
}

static void
quiet_host_init (QuietHost *self)
{
	(void) self;
}

/* holds an action down from @from to @to */
static void
hold (const gchar *name,
      gdouble      time,
      gdouble      from,
      gdouble      to)
{
	LrgInputAction *action = lrg_input_map_get_action (lrg_game_template_get_input_map (yard.game), name);
	const gboolean  down = time >= from && time < to;
	const gboolean  first = down && time - STEP < from;

	/* there are none before the first frame, and one action may be told of more than once */
	if (action != NULL && (down || !lrg_input_action_has_override (action)))
		lrg_input_action_set_override (action, down, first, FALSE, down ? 1.0f : 0.0f);
}

static void
let_all_go (void)
{
	static const gchar *const names[] = { "move-forward", "move-right", "aim", "fire", "reload", "grenade" };
	guint                     i;

	for (i = 0; i < G_N_ELEMENTS (names); i++)
	{
		LrgInputAction *action = lrg_input_map_get_action (lrg_game_template_get_input_map (yard.game), names[i]);

		if (action != NULL)
			lrg_input_action_set_override (action, FALSE, FALSE, FALSE, 0.0f);
	}
}

/* turns the view towards a place, as a hand on a mouse would */
static void
look_at (gfloat x,
         gfloat y,
         gfloat z)
{
	LrgGame3DTemplate    *view = LRG_GAME_3D_TEMPLATE (yard.game);
	g_autoptr(GrlVector3) eye = lrg_camera3d_get_position (lrg_game_3d_template_get_camera (view));
	const gfloat          to[3] = { x - eye->x, y - eye->y, z - eye->z };
	const gfloat          yaw = atan2f (to[0], to[2]) * RAD2DEG;
	const gfloat          up = atan2f (to[1], hypotf (to[0], to[2])) * RAD2DEG;

	/* the camera behind somebody looks down when its pitch is over 0 */
	lrg_game_3d_template_set_yaw (view, lrg_game_3d_template_get_yaw (view) + 0.12f * remainderf (yaw - lrg_game_3d_template_get_yaw (view), 360.0f));
	lrg_game_3d_template_set_pitch (view, lrg_game_3d_template_get_pitch (view) + 0.12f * ((yard.third ? -up : up) - lrg_game_3d_template_get_pitch (view)));
}

static void
act (gdouble t)
{
	let_all_go ();
	hold ("move-forward", t, 0.5, 4.2);
	hold ("aim", t, 4.6, 9.0);
	hold ("fire", t, 6.2, 6.3);
	hold ("fire", t, 7.0, 7.1);
	hold ("fire", t, 7.8, 7.9);
	hold ("reload", t, 9.2, 9.25);
	hold ("grenade", t, 12.0, 12.8);
	if (t < 4.4)
		look_at (16.0f, 1.2f, 0.0f);
	else if (t < 11.6)
		look_at (16.0f, 1.30f, 0.0f);
	else
		look_at (15.0f, 2.4f, 4.5f);
}

static void
measure (void)
{
	LrgCamera3D          *camera = lrg_game_3d_template_get_camera (LRG_GAME_3D_TEMPLATE (yard.game));
	g_autoptr(GrlVector3) eye = lrg_camera3d_get_position (camera);
	g_autoptr(GrlVector3) to = lrg_camera3d_get_target (camera);
	const gdouble         up = atan2 ((gdouble) (to->y - eye->y), hypot ((gdouble) (to->x - eye->x), (gdouble) (to->z - eye->z))) * 180.0 / G_PI;
	const gfloat          pitch = lrg_game_3d_template_get_pitch (LRG_GAME_3D_TEMPLATE (yard.game));

	if (yard.third)
		lrg_third_person_template_get_position (LRG_THIRD_PERSON_TEMPLATE (yard.game), &yard.at[0], &yard.at[1], &yard.at[2]);
	else
		lrg_fps_template_get_position (LRG_FPS_TEMPLATE (yard.game), &yard.at[0], &yard.at[1], &yard.at[2]);
	yard.kick = MAX (yard.kick, up - (gdouble) (yard.third ? -pitch : pitch));
}

static gboolean
check (void)
{
	const guint left = yard.third ? lrg_third_person_template_get_n_grenades (LRG_THIRD_PERSON_TEMPLATE (yard.game))
	                              : lrg_fps_template_get_n_grenades (LRG_FPS_TEMPLATE (yard.game));
	LrgGround  *prints;
	guint       rounds;

	g_object_get (lrg_entity3d_get_component (lrg_world3d_find_by_name (yard.world, "Rifle"), LRG_TYPE_FIREARM_COMPONENT), "rounds", &rounds, NULL);
	prints = lrg_ground_component_get_soles (LRG_GROUND_COMPONENT (lrg_entity3d_get_component (lrg_world3d_find_by_name (yard.world, "Yard"), LRG_TYPE_GROUND_COMPONENT)));
	g_print ("%s person: walked %.2f m in %u steps, %u slips, prints in %u tiles; %u shots, %u holes in the board, the view went up %.2f degrees, %u rounds after reloading; "
	         "threw %u grenade, %u left\n", yard.third ? "third" : "first", (gdouble) yard.at[0], yard.steps, yard.slips, prints != NULL ? lrg_ground_get_n_tiles (prints) : 0u,
	         yard.shots, yard.holes[1], yard.kick, rounds, yard.thrown, left);
	return yard.at[0] > 5.0f && yard.at[0] < 8.0f && yard.steps >= 7u && prints != NULL && lrg_ground_get_n_tiles (prints) > 0 && yard.shots == 3u && yard.holes[1] == 3u
	    && yard.kick > 0.2 && rounds == 31u && yard.thrown == 1u && left == 1u;
}

/* ==========================================================================
 * The program
 * ========================================================================== */

/* the folder with the level: beside the examples, or here */
static gchar *
find_data (const gchar *given)
{
	static const gchar *const places[] = { "../data", "data" };
	guint                     i;

	if (given != NULL)
		return g_canonicalize_filename (given, NULL);
	for (i = 0; i < G_N_ELEMENTS (places); i++)
	{
		g_autofree gchar *path = g_build_filename (places[i], "training-yard.rlevel", NULL);

		if (g_file_test (path, G_FILE_TEST_EXISTS))
			return g_canonicalize_filename (places[i], NULL);
	}
	return NULL;
}

/* takes out what is only seen: making the meshes takes a while */
static void
strip (LrgNode *node)
{
	GPtrArray *children = lrg_node_get_children (node);
	guint      i;

	/* a panel takes its size from its box */
	if (lrg_node_get_visual (node) != NULL && lrg_node_visual_get_kind (lrg_node_get_visual (node)) != LRG_NODE_VISUAL_PRIMITIVE)
		lrg_node_set_visual (node, NULL);
	for (i = 0; children != NULL && i < children->len; i++)
		strip ((LrgNode *) g_ptr_array_index (children, i));
}

static gboolean
open_yard (gboolean   draws,
           gboolean   heard,
           GError   **error)
{
	g_autofree gchar             *path = g_build_filename (yard.data, "training-yard.rlevel", NULL);
	g_autoptr(LrgLevelSerializer) serializer = lrg_level_serializer_new ();
	g_autoptr(LrgLevel)           level = NULL;
	guint                         i;

	if (!lrg_engine_startup (lrg_engine_get_default (), error))
		return FALSE;
	lrg_registry_register_builtin (lrg_engine_get_registry (lrg_engine_get_default ()));
	lrg_asset_manager_add_search_path (lrg_engine_get_asset_manager (lrg_engine_get_default ()), yard.data);
	level = lrg_level_serializer_load_from_file (serializer, path, error);
	if (level == NULL)
		return FALSE;
	if (!draws)
	{
		lrg_level_set_environment (level, NULL);
		strip (lrg_level_get_root (level));
	}
	yard.world = lrg_world3d_new ();
	if (!lrg_level_instantiate_3d_with_base_dir (level, yard.world, NULL, yard.data, error))
		return FALSE;
	(void) lrg_world3d_ensure_physics (yard.world);
	if (!heard)
		lrg_world3d_remove_entity (yard.world, lrg_world3d_find_by_name (yard.world, "Air"));
	g_signal_connect (lrg_entity3d_get_component (lrg_world3d_find_by_name (yard.world, "Sam"), LRG_TYPE_WALKER_COMPONENT), "stepped", G_CALLBACK (on_stepped), NULL);
	for (i = 0; i < 3u; i++)
	{
		g_autofree gchar *name = g_strdup_printf ("Board%u", i);

		g_signal_connect (lrg_entity3d_get_component (lrg_world3d_find_by_name (yard.world, name), LRG_TYPE_FAILURE_COMPONENT), "struck", G_CALLBACK (on_hole), &yard.holes[i]);
	}
	return TRUE;
}

/* the script, with a picture at the end of it or a check */
static gboolean
run_script (gint         width,
            gint         height,
            guint        frames,
            const gchar *shot,
            GError     **error)
{
	g_autoptr(GrlWindow)        window = NULL;
	g_autoptr(GrlRenderTexture) canvas = NULL;
	g_autoptr(LrgGameHost)      host = g_object_new (quiet_host_get_type (), NULL);
	gboolean                    good = TRUE;
	guint                       i;

	SetTraceLogLevel (LOG_WARNING);
	if (shot != NULL)
	{
		/* on the graphics chip and without a display, where that goes; as large as the picture,
		 * for the templates write by the size of the window */
		if (!grl_window_set_offscreen (TRUE))
			SetConfigFlags (FLAG_WINDOW_HIDDEN);
		window = grl_window_new (width, height, "training-yard");
		if (!IsWindowReady ())
		{
			g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_FAILED, "no window");
			return FALSE;
		}
		canvas = grl_render_texture_new (width, height);
		yard.renderer = lrg_world3d_renderer_new ();
		lrg_world3d_renderer_set_base_dir (yard.renderer, yard.data);
	}
	if (!lrg_game_template_startup (yard.game, host, error))
		return FALSE;
	for (i = 0; i < frames; i++)
	{
		const gdouble t = i * STEP;

		act (t);
		lrg_game_template_update (yard.game, STEP);
		measure ();
		/* light and shadow come from the pictures before */
		if (shot == NULL || i + 40u < frames)
			continue;
		grl_window_begin_drawing (window);
		lrg_world3d_renderer_render (yard.renderer, yard.world, NULL, canvas, 0, 0);
		rlDrawRenderBatchActive ();
		if (i + 1u == frames)
		{
			grl_render_texture_begin (canvas);
			lrg_game_template_render (yard.game);
			rlDrawRenderBatchActive ();
			grl_render_texture_end (canvas);
		}
		grl_window_end_drawing (window);
	}
	good = shot != NULL ? example_film_save_picture (canvas, shot) : check ();
	lrg_game_template_shutdown_game (yard.game);
	if (yard.renderer != NULL)
		lrg_world3d_renderer_release (yard.renderer);
	g_clear_object (&yard.renderer);
	return good;
}

int
main (int    argc,
      char **argv)
{
	g_autoptr(GOptionContext) context = g_option_context_new (NULL);
	g_autoptr(GError)         error = NULL;
	g_autofree gchar         *shot = NULL;
	g_autofree gchar         *given = NULL;
	g_autofree gchar         *view = NULL;
	gint                      width = 1920;
	gint                      height = 1080;
	gint                      frames = 0;
	gboolean                  test = FALSE;
	gboolean                  walk = FALSE;
	gboolean                  license = FALSE;
	gboolean                  good;
	const GOptionEntry        entries[] = {
		{ "play", 0, 0, G_OPTION_ARG_NONE, &walk, "Play it (what it does without any option)", NULL },
		{ "view", 0, 0, G_OPTION_ARG_STRING, &view, "first (the default) or third person", "WHICH" },
		{ "screenshot", 0, 0, G_OPTION_ARG_FILENAME, &shot, "Write a picture of the script", "FILE.png" },
		{ "frames", 0, 0, G_OPTION_ARG_INT, &frames, "After so many of its frames, 60 a second (445)", "N" },
		{ "width", 0, 0, G_OPTION_ARG_INT, &width, "Of the picture (1920)", "PIXELS" },
		{ "height", 0, 0, G_OPTION_ARG_INT, &height, "Of the picture (1080)", "PIXELS" },
		{ "data", 0, 0, G_OPTION_ARG_FILENAME, &given, "The folder with training-yard.rlevel", "FOLDER" },
		{ "self-test", 0, 0, G_OPTION_ARG_NONE, &test, "Run the script without a picture and check what happened", NULL },
		{ "license", 0, 0, G_OPTION_ARG_NONE, &license, "Show the license", NULL },
		G_OPTION_ENTRY_NULL
	};

	g_option_context_set_summary (context, "A game of a template, first or third person, whose player walks, shoots and throws in a level.");
	g_option_context_set_description (context,
	                                  "Examples:\n"
	                                  "  training-yard\n"
	                                  "  training-yard --view third\n"
	                                  "  training-yard --view third --screenshot yard.png --frames 445\n"
	                                  "  training-yard --self-test\n");
	g_option_context_add_main_entries (context, entries, NULL);
	if (!g_option_context_parse (context, &argc, &argv, &error))
	{
		g_printerr ("training-yard: %s\n", error->message);
		return 1;
	}
	if (license)
	{
		g_print ("training-yard: AGPL-3.0-or-later, Copyright 2026 Zach Podbielniak\n");
		return 0;
	}
	if (view != NULL && !g_str_equal (view, "first") && !g_str_equal (view, "third"))
	{
		g_printerr ("training-yard: --view is first or third\n");
		return 1;
	}
	yard.third = view != NULL && g_str_equal (view, "third");
	yard.scripted = shot != NULL || test;
	yard.data = find_data (given);
	if (yard.data == NULL)
	{
		g_printerr ("training-yard: no data; run it from the examples, or give --data\n");
		return 1;
	}
	if (!open_yard (!test, !yard.scripted, &error))
	{
		g_printerr ("training-yard: %s\n", error->message);
		return 1;
	}
	yard.game = make_game (yard.third, width, height);
	if (yard.third)
		g_signal_connect (yard.game, "attacked", G_CALLBACK (on_attacked), NULL);
	else
		g_signal_connect (yard.game, "fired", G_CALLBACK (on_fired), NULL);
	g_signal_connect (yard.game, "slipped", G_CALLBACK (on_slipped), NULL);
	g_signal_connect (yard.game, "grenade-thrown", G_CALLBACK (on_thrown), NULL);
	take_gun (TRUE);
	if (yard.scripted)
	{
		good = run_script (width, height, (guint) (frames > 0 ? frames : shot != NULL ? 445 : (gint) (LENGTH / STEP)), shot, &error);
		if (error != NULL)
			g_printerr ("training-yard: %s\n", error->message);
		if (test)
			g_print ("training-yard: %s\n", good ? "passed" : "FAILED");
	}
	else
	{
		(void) walk;
		yard.renderer = lrg_world3d_renderer_new ();
		lrg_world3d_renderer_set_base_dir (yard.renderer, yard.data);
		yard.font = GetFontDefault ();
		good = lrg_game_template_run (yard.game, argc, argv) == 0;
	}
	g_clear_object (&yard.game);
	g_clear_object (&yard.renderer);
	g_clear_object (&yard.world);
	g_free (yard.data);
	return good ? 0 : 1;
}
