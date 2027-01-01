/* test-template-level.c - players of the first and third person templates who are somebody in a
 * level: their feet, their gun and their grenades, each by its own switch
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include <math.h>
#include <string.h>
#include <libregnum.h>

#define DT  (1.0 / 60.0)
#define SAM "../examples/data/photoreal-game/people/sam.person.yaml"

/* ==========================================================================
 * A host without a window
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

/* ==========================================================================
 * A game in a level
 * ========================================================================== */

typedef struct
{
	LrgGameTemplate *game;
	LrgGameHost     *host;
	LrgWorld3D      *world;
	LrgLevel        *level;
	gboolean         third;
	guint            slips;
	guint            falls;
	guint            shots;
	guint            jams;
	guint            thrown;
	LrgEntity3D     *flies;
} Game;

static void
on_slipped (GObject *game,
            guint    side,
            Game    *self)
{
	(void) game;
	g_assert_cmpuint (side, <=, 1);
	self->slips++;
}

static void
on_fell (GObject *game,
         Game    *self)
{
	(void) game;
	self->falls++;
}

static void
on_fired (GObject *game,
          gboolean primary,
          Game    *self)
{
	(void) game;
	g_assert_true (primary);
	self->shots++;
}

static void
on_attacked (GObject *game,
             gint     kind,
             Game    *self)
{
	(void) game;
	g_assert_cmpint (kind, ==, 0);
	self->shots++;
}

static void
on_jammed (GObject     *game,
           LrgActionJam jam,
           Game        *self)
{
	(void) game;
	g_assert_cmpint (jam, !=, LRG_ACTION_JAM_NONE);
	self->jams++;
}

static void
on_thrown (GObject     *game,
           LrgEntity3D *grenade,
           Game        *self)
{
	(void) game;
	self->thrown++;
	self->flies = grenade;
}

static LrgWorld3D *
load_world (const gchar  *nodes,
            LrgLevel    **out_level)
{
	g_autoptr(LrgLevelSerializer) serializer = lrg_level_serializer_new ();
	g_autoptr(GError)             error = NULL;
	g_autofree gchar             *data = g_canonicalize_filename ("../data", NULL);
	g_autofree gchar             *from = g_strdup_printf ("source: %s/", data);
	g_autoptr(GString)            yaml = g_string_new (
		"type: level\n"
		"name: yard\n"
		"materials: {handling: true}\n"
		"nodes:\n"
		"  - name: Floor\n"
		"    transform: {location: [0, -1, 0]}\n"
		"    physics: {body: static, shapes: [{kind: box, half_extents: [60, 1, 60]}]}\n");
	LrgWorld3D *world = lrg_world3d_new ();

	g_string_append (yaml, nodes);
	/* a text has no folder that its prefabs could be beside */
	g_string_replace (yaml, "source: ", from, 0);
	*out_level = lrg_level_serializer_load_from_data (serializer, yaml->str, -1, &error);
	g_assert_no_error (error);
	(void) lrg_world3d_ensure_physics (world);
	g_assert_true (lrg_level_instantiate_3d_with_base_dir (*out_level, world, NULL, "../data", &error));
	g_assert_no_error (error);
	return world;
}

static void
open_game (Game        *self,
           gboolean     third,
           const gchar *nodes)
{
	g_autoptr(GError) error = NULL;

	memset (self, 0, sizeof *self);
	self->third = third;
	g_assert_true (lrg_engine_startup (lrg_engine_get_default (), &error));
	g_assert_no_error (error);
	self->host = g_object_new (quiet_host_get_type (), NULL);
	self->game = g_object_new (third ? LRG_TYPE_THIRD_PERSON_TEMPLATE : LRG_TYPE_FPS_TEMPLATE, NULL);
	if (third)
	{
		g_object_set (self->game, "move-speed", 1.5f, NULL);
		g_signal_connect (self->game, "attacked", G_CALLBACK (on_attacked), self);
	}
	else
	{
		g_object_set (self->game, "walk-speed", 1.5f, NULL);
		g_signal_connect (self->game, "fired", G_CALLBACK (on_fired), self);
	}
	g_signal_connect (self->game, "slipped", G_CALLBACK (on_slipped), self);
	g_signal_connect (self->game, "fell", G_CALLBACK (on_fell), self);
	g_signal_connect (self->game, "jammed", G_CALLBACK (on_jammed), self);
	g_signal_connect (self->game, "grenade-thrown", G_CALLBACK (on_thrown), self);
	g_test_expect_message (LRG_LOG_DOMAIN_TEMPLATE, G_LOG_LEVEL_WARNING, "*create_initial_state not implemented*");
	g_test_expect_message (LRG_LOG_DOMAIN_TEMPLATE, G_LOG_LEVEL_WARNING, "*No initial state created*");
	g_assert_true (lrg_game_template_startup (self->game, self->host, &error));
	g_assert_no_error (error);
	g_test_assert_expected_messages ();
	if (nodes != NULL)
		self->world = load_world (nodes, &self->level);
}

static void
bind_level (Game        *self,
            const gchar *player,
            const gchar *gun)
{
	if (self->third)
		lrg_third_person_template_set_level (LRG_THIRD_PERSON_TEMPLATE (self->game), self->world, player, gun);
	else
		lrg_fps_template_set_level (LRG_FPS_TEMPLATE (self->game), self->world, player, gun);
}

static void
shut_game (Game *self)
{
	lrg_game_template_shutdown_game (self->game);
	g_clear_object (&self->game);
	g_clear_object (&self->host);
	g_clear_object (&self->world);
	g_clear_object (&self->level);
	lrg_engine_shutdown (lrg_engine_get_default ());
}

static void
press (Game        *self,
       const gchar *name,
       gboolean     down,
       gboolean     pressed)
{
	LrgInputAction *action = lrg_input_map_get_action (lrg_game_template_get_input_map (self->game), name);

	g_assert_nonnull (action);
	lrg_input_action_set_override (action, down, pressed, FALSE, down ? 1.0f : 0.0f);
}

static void
play (Game   *self,
      gdouble seconds)
{
	guint i;

	for (i = 0; i < (guint) (seconds / DT + 0.5); i++)
		lrg_game_template_update (self->game, DT);
}

/* a finger that comes and goes */
static void
tap (Game        *self,
     const gchar *name)
{
	press (self, name, TRUE, TRUE);
	lrg_game_template_update (self->game, DT);
	press (self, name, FALSE, FALSE);
}

static void
find_player (Game   *self,
             gfloat *at)
{
	if (self->third)
		lrg_third_person_template_get_position (LRG_THIRD_PERSON_TEMPLATE (self->game), &at[0], &at[1], &at[2]);
	else
		lrg_fps_template_get_position (LRG_FPS_TEMPLATE (self->game), &at[0], &at[1], &at[2]);
}

static LrgEntity3D *
get_player (Game *self)
{
	return self->third ? lrg_third_person_template_get_player (LRG_THIRD_PERSON_TEMPLATE (self->game)) : lrg_fps_template_get_player (LRG_FPS_TEMPLATE (self->game));
}

static guint
get_grenades (Game *self)
{
	return self->third ? lrg_third_person_template_get_n_grenades (LRG_THIRD_PERSON_TEMPLATE (self->game)) : lrg_fps_template_get_n_grenades (LRG_FPS_TEMPLATE (self->game));
}

static LrgFirearmComponent *
find_gun (Game        *self,
          const gchar *name)
{
	return LRG_FIREARM_COMPONENT (lrg_entity3d_get_component (lrg_world3d_find_by_name (self->world, name), LRG_TYPE_FIREARM_COMPONENT));
}

/* where the camera looks */
static void
find_view (Game   *self,
           gfloat *at,
           gfloat *ahead)
{
	LrgCamera3D          *camera = lrg_game_3d_template_get_camera (LRG_GAME_3D_TEMPLATE (self->game));
	g_autoptr(GrlVector3) from = lrg_camera3d_get_position (camera);
	g_autoptr(GrlVector3) to = lrg_camera3d_get_target (camera);

	at[0] = from->x;
	at[1] = from->y;
	at[2] = from->z;
	ahead[0] = to->x - from->x;
	ahead[1] = to->y - from->y;
	ahead[2] = to->z - from->z;
}

/* ==========================================================================
 * Switches
 * ========================================================================== */

/* somebody 3 m to the left of the middle, who looks along +X */
#define WALKER \
	"  - name: Who\n" \
	"    transform: {location: [-3, 0, 0]}\n" \
	"    components:\n" \
	"      - {type: walker3d, props: {footwear: boot, mass: 80}}\n"

/* the same in smooth shoes, who walks up a frozen slope */
#define SLIDER \
	"  - name: Who\n" \
	"    transform: {location: [-3, 0, 0]}\n" \
	"    components:\n" \
	"      - {type: walker3d, props: {footwear: dress, mass: 80}}\n" \
	"  - name: Ice\n" \
	"    transform: {location: [29.802, 3.474, 0], rotation: [0, 0, 0.16]}\n" \
	"    physics: {body: static, shapes: [{kind: box, half_extents: [28, 1, 55]}]}\n" \
	"    components:\n" \
	"      - {type: weight3d, props: {made-of: ice}}\n"

static const gchar *const switches[] = { "level-steps", "level-guns", "level-grenades" };

static void
test_properties (void)
{
	GType types[2];
	guint t, i;

	types[0] = LRG_TYPE_FPS_TEMPLATE;
	types[1] = LRG_TYPE_THIRD_PERSON_TEMPLATE;
	for (t = 0; t < 2u; t++)
	{
		g_autoptr(LrgGameTemplate) game = g_object_new (types[t], NULL);
		gboolean                   is;
		gfloat                     kick;

		for (i = 0; i < G_N_ELEMENTS (switches) + t; i++)
		{
			const gchar *name = i < G_N_ELEMENTS (switches) ? switches[i] : "level-body";

			g_object_get (game, name, &is, NULL);
			g_assert_false (is);
			g_object_set (game, name, TRUE, NULL);
			g_object_get (game, name, &is, NULL);
			g_assert_true (is);
		}
		g_object_get (game, "step-level", &is, "view-kick", &kick, NULL);
		g_assert_true (is);
		g_assert_cmpfloat (kick, ==, 0.5f);
		g_object_set (game, "step-level", FALSE, "view-kick", 0.25f, NULL);
		g_object_get (game, "step-level", &is, "view-kick", &kick, NULL);
		g_assert_false (is);
		g_assert_cmpfloat (kick, ==, 0.25f);
		/* before it runs, and without a level */
		if (t == 0)
		{
			g_assert_null (lrg_fps_template_get_level (LRG_FPS_TEMPLATE (game)));
			g_assert_null (lrg_fps_template_get_player (LRG_FPS_TEMPLATE (game)));
			g_assert_cmpuint (lrg_fps_template_get_n_grenades (LRG_FPS_TEMPLATE (game)), ==, 0);
			g_assert_false (lrg_fps_template_throw_grenade (LRG_FPS_TEMPLATE (game), 10.0f));
		}
		else
		{
			g_assert_null (lrg_third_person_template_get_level (LRG_THIRD_PERSON_TEMPLATE (game)));
			g_assert_null (lrg_third_person_template_get_player (LRG_THIRD_PERSON_TEMPLATE (game)));
			g_assert_cmpuint (lrg_third_person_template_get_n_grenades (LRG_THIRD_PERSON_TEMPLATE (game)), ==, 0);
			g_assert_false (lrg_third_person_template_throw_grenade (LRG_THIRD_PERSON_TEMPLATE (game), 10.0f));
		}
	}
}

/* A level that nobody asked anything of, and switches without a level or without anybody of that
 * name, leave each number as it is without them. */
static void
test_off (void)
{
	guint how, third;

	for (third = 0; third < 2u; third++)
		for (how = 0; how < 3u; how++)
		{
			Game  plain, bound;
			guint i, k;

			open_game (&plain, third != 0, NULL);
			open_game (&bound, third != 0, WALKER);
			if (how > 0)
				g_object_set (bound.game, "level-steps", TRUE, "level-guns", TRUE, "level-grenades", TRUE, NULL);
			if (how != 1)
				bind_level (&bound, how == 0 ? "Who" : "Nobody", NULL);
			for (i = 0; i < 90u; i++)
			{
				gfloat a[9], b[9];

				lrg_game_3d_template_set_yaw (LRG_GAME_3D_TEMPLATE (plain.game), 3.7f * (gfloat) i);
				lrg_game_3d_template_set_yaw (LRG_GAME_3D_TEMPLATE (bound.game), 3.7f * (gfloat) i);
				lrg_game_template_update (plain.game, DT);
				lrg_game_template_update (bound.game, DT);
				find_player (&plain, a);
				find_player (&bound, b);
				find_view (&plain, a + 3, a + 6);
				find_view (&bound, b + 3, b + 6);
				for (k = 0; k < 9u; k++)
					g_assert_cmpfloat (a[k], ==, b[k]);
			}
			g_assert_null (get_player (&bound));
			g_assert_cmpfloat (lrg_world3d_get_time (bound.world), ==, 0.0);
			if (how == 0)
			{
				/* and it has no keys that nobody asked for */
				g_assert_false (lrg_input_map_has_action (lrg_game_template_get_input_map (bound.game), "move-forward"));
				g_assert_false (lrg_input_map_has_action (lrg_game_template_get_input_map (bound.game), "fire"));
			}
			shut_game (&bound);
			shut_game (&plain);
		}
}

/* Actions come with the switch that needs them, and what the game has bound stays. */
static void
test_actions (void)
{
	guint third;

	for (third = 0; third < 2u; third++)
	{
		g_autoptr(LrgInputAction)  own = lrg_input_action_new ("reload");
		g_autoptr(LrgInputBinding) key = lrg_input_binding_new_keyboard (GRL_KEY_T, LRG_INPUT_MODIFIER_NONE);
		LrgInputMap               *map;
		Game                       game;

		open_game (&game, third != 0, WALKER);
		map = lrg_game_template_get_input_map (game.game);
		lrg_input_action_add_binding (own, key);
		lrg_input_map_add_action (map, own);
		bind_level (&game, "Who", NULL);
		g_assert_cmpuint (lrg_input_map_get_action_count (map), ==, 1);
		g_object_set (game.game, "level-steps", TRUE, NULL);
		g_assert_true (lrg_input_map_has_action (map, "move-forward"));
		g_assert_true (lrg_input_map_has_action (map, "sneak"));
		g_assert_cmpint (lrg_input_map_has_action (map, "dodge"), ==, third != 0);
		g_assert_false (lrg_input_map_has_action (map, "fire"));
		g_assert_false (lrg_input_map_has_action (map, "grenade"));
		g_object_set (game.game, "level-guns", TRUE, "level-grenades", TRUE, NULL);
		g_assert_true (lrg_input_map_has_action (map, "fire"));
		g_assert_true (lrg_input_map_has_action (map, "hold-breath"));
		g_assert_true (lrg_input_map_has_action (map, "grenade"));
		g_assert_true (lrg_input_map_get_action (map, "reload") == own);
		g_assert_cmpuint (lrg_input_action_get_binding_count (own), ==, 1);
		shut_game (&game);
	}
}

/* ==========================================================================
 * Feet
 * ========================================================================== */

/* They begin where the level has them, go where they look, to the right to the right, up a
 * step, and not through a wall. */
static void
test_walk (void)
{
	guint third;

	for (third = 0; third < 2u; third++)
	{
		Game   game;
		gfloat at[3], was[3], from[3], ahead[3];

		open_game (&game, third != 0, WALKER
		           "  - name: Step\n"
		           "    transform: {location: [2, -0.8, 0]}\n"
		           "    physics: {body: static, shapes: [{kind: box, half_extents: [2, 1, 3]}]}\n"
		           "  - name: Wall\n"
		           "    transform: {location: [5, 1, 0]}\n"
		           "    physics: {body: static, shapes: [{kind: box, half_extents: [1, 3, 9]}]}\n");
		bind_level (&game, "Who", NULL);
		g_object_set (game.game, "level-steps", TRUE, NULL);
		play (&game, 0.5);
		g_assert_true (get_player (&game) == lrg_world3d_find_by_name (game.world, "Who"));
		/* the level is seen and heard from there */
		g_assert_true (lrg_world3d_get_active_camera (game.world) == LRG_CAMERA (lrg_game_3d_template_get_camera (LRG_GAME_3D_TEMPLATE (game.game))));
		find_player (&game, at);
		g_assert_cmpfloat_with_epsilon (at[0], -3.0, 1e-3);
		g_assert_cmpfloat_with_epsilon (at[1], 0.0, 0.02);
		find_view (&game, from, ahead);
		g_assert_cmpfloat (ahead[0], >, 0.98f);

		press (&game, "move-forward", TRUE, FALSE);
		play (&game, 1.0);
		find_player (&game, at);
		g_assert_cmpfloat (at[0], >, -2.0f);
		g_assert_cmpfloat (at[0], <, -1.4f);
		g_assert_cmpfloat_with_epsilon (at[2], 0.0, 1e-3);
		/* the body goes with them */
		lrg_entity3d_get_world_position (get_player (&game), was);
		g_assert_cmpfloat_with_epsilon (was[0], at[0], 1e-4);
		press (&game, "move-forward", FALSE, FALSE);
		play (&game, 1.0);

		/* the right of who looks along +X is +Z */
		press (&game, "move-right", TRUE, FALSE);
		play (&game, 1.0);
		press (&game, "move-right", FALSE, FALSE);
		play (&game, 0.5);
		find_player (&game, was);
		g_assert_cmpfloat (was[2], >, 0.9f);
		{
			/* and that is what the picture has on its right: ahead x up */
			find_view (&game, from, ahead);
			g_assert_cmpfloat ((was[0] - at[0]) * -ahead[2] + (was[2] - at[2]) * ahead[0], >, 0.9f);
		}

		press (&game, "move-forward", TRUE, FALSE);
		play (&game, 6.0);
		find_player (&game, at);
		g_assert_cmpfloat_with_epsilon (at[1], 0.2, 0.02);
		g_assert_cmpfloat (at[0], >, 3.6f);
		g_assert_cmpfloat (at[0], <, 3.8f);
		g_assert_cmpuint (game.falls, ==, 0);
		press (&game, "move-forward", FALSE, FALSE);

		/* up and down again */
		tap (&game, "jump");
		play (&game, 0.2);
		find_player (&game, was);
		g_assert_cmpfloat (was[1], >, at[1] + 0.5f);
		play (&game, 1.5);
		find_player (&game, was);
		g_assert_cmpfloat_with_epsilon (was[1], at[1], 0.02);
		shut_game (&game);
	}
}

/* At 30, 60 and 144 pictures a second somebody gets as far; with step-level off the game runs the
 * level. */
static void
test_pictures (void)
{
	static const guint rates[] = { 30, 60, 144 };
	gfloat             far[G_N_ELEMENTS (rates)];
	guint              i, k;

	for (i = 0; i < G_N_ELEMENTS (rates); i++)
	{
		Game   game;
		gfloat at[3];

		open_game (&game, FALSE, WALKER);
		bind_level (&game, "Who", NULL);
		g_object_set (game.game, "level-steps", TRUE, NULL);
		lrg_game_template_update (game.game, DT);
		press (&game, "move-forward", TRUE, FALSE);
		for (k = 0; k < 3u * rates[i]; k++)
			lrg_game_template_update (game.game, 1.0 / rates[i]);
		find_player (&game, at);
		far[i] = at[0] + 3.0f;
		g_assert_cmpfloat_with_epsilon (lrg_world3d_get_time (game.world), 3.0 + DT, 0.02);
		g_assert_cmpuint (game.slips, ==, 0);
		shut_game (&game);
	}
	g_test_message ("%.3f, %.3f and %.3f m", (gdouble) far[0], (gdouble) far[1], (gdouble) far[2]);
	g_assert_cmpfloat_with_epsilon (far[0], far[1], 0.05);
	g_assert_cmpfloat_with_epsilon (far[2], far[1], 0.05);
	{
		Game game;

		open_game (&game, FALSE, WALKER);
		bind_level (&game, "Who", NULL);
		g_object_set (game.game, "level-steps", TRUE, "step-level", FALSE, NULL);
		play (&game, 0.5);
		g_assert_cmpfloat (lrg_world3d_get_time (game.world), ==, 0.0);
		g_object_set (game.game, "step-level", TRUE, NULL);
		lrg_world3d_set_paused (game.world, TRUE);
		press (&game, "move-forward", TRUE, FALSE);
		play (&game, 0.5);
		g_assert_cmpfloat (lrg_world3d_get_time (game.world), ==, 0.0);
		{
			gfloat at[3];

			find_player (&game, at);
			g_assert_cmpfloat (at[0], ==, -3.0f);
		}
		shut_game (&game);
	}
}

/* Ice does not give what one wants: slips, a fall, and up again.  Without the switch it does. */
static void
test_ice (void)
{
	guint third, on;

	for (third = 0; third < 2u; third++)
		for (on = 0; on < 2u; on++)
		{
			Game   game;
			gfloat at[3], was[3];
			guint  i;

			open_game (&game, third != 0, SLIDER);
			bind_level (&game, "Who", NULL);
			g_object_set (game.game, on ? "level-steps" : "level-guns", TRUE, NULL);
			g_object_set (game.game, third ? "move-speed" : "walk-speed", 1.8f, NULL);
			play (&game, 0.2);
			press (&game, "move-forward", TRUE, FALSE);
			for (i = 0; i < 600u && game.falls == 0; i++)
				lrg_game_template_update (game.game, DT);
			if (!on)
			{
				find_player (&game, at);
				g_assert_cmpfloat_with_epsilon (at[0], -3.0 + 18.0, 0.1);
				g_assert_cmpuint (game.slips + game.falls, ==, 0);
				shut_game (&game);
				continue;
			}
			g_test_message ("%u slips, down after %.1f s", game.slips, i * DT);
			g_assert_cmpuint (game.falls, ==, 1);
			/* who lies there goes nowhere for a while, once they have slid to a stop */
			play (&game, 0.9);
			find_player (&game, was);
			play (&game, 0.4);
			find_player (&game, at);
			g_assert_cmpfloat (fabsf (at[0] - was[0]), <, 0.01f);
			{
				LrgWalkerComponent *walker = LRG_WALKER_COMPONENT (lrg_entity3d_get_component (get_player (&game), LRG_TYPE_WALKER_COMPONENT));

				g_assert_cmpfloat (lrg_walker_component_get_speed (walker, 1.0), ==, 0.0);
				/* and is on their feet again */
				play (&game, 0.4);
				g_assert_cmpfloat (lrg_walker_component_get_speed (walker, 1.0), >, 0.0);
			}
			shut_game (&game);
		}
}

/* Crouching goes to the feet and their care, and nobody stands up under a table. */
static void
test_crouch (void)
{
	guint third;

	for (third = 0; third < 2u; third++)
	{
		Game          game;
		LrgComponent *walker;
		gfloat        crouch, care;

		open_game (&game, third != 0, WALKER
		           "  - name: Table\n"
		           "    transform: {location: [0, 1.4, 0]}\n"
		           "    physics: {body: static, shapes: [{kind: box, half_extents: [1.5, 0.1, 2]}]}\n");
		bind_level (&game, "Who", NULL);
		g_object_set (game.game, "level-steps", TRUE, NULL);
		play (&game, 0.1);
		walker = lrg_entity3d_get_component (get_player (&game), LRG_TYPE_WALKER_COMPONENT);
		press (&game, "sneak", TRUE, FALSE);
		play (&game, 0.1);
		g_object_get (walker, "care", &care, "crouch", &crouch, NULL);
		g_assert_cmpfloat (care, ==, 1.0f);
		g_assert_cmpfloat (crouch, ==, 0.0f);
		press (&game, "sneak", FALSE, FALSE);
		press (&game, "crouch", TRUE, FALSE);
		press (&game, "move-forward", TRUE, FALSE);
		play (&game, 0.5);
		g_object_get (walker, "care", &care, "crouch", &crouch, NULL);
		g_assert_cmpfloat (care, <, 1.0f);
		g_assert_cmpfloat (crouch, ==, 1.0f);
		play (&game, 4.5);
		press (&game, "move-forward", FALSE, FALSE);
		press (&game, "crouch", FALSE, FALSE);
		play (&game, 1.0);
		g_object_get (walker, "crouch", &crouch, NULL);
		g_assert_cmpfloat (crouch, >, 0.9f);
		press (&game, "move-forward", TRUE, FALSE);
		play (&game, 5.0);
		g_object_get (walker, "crouch", &crouch, NULL);
		g_assert_cmpfloat (crouch, ==, 0.0f);
		shut_game (&game);
	}
}

/* ==========================================================================
 * Guns
 * ========================================================================== */

#define GUNS \
	"  - name: Pistol\n" \
	"    transform: {location: [-2.5, 1.4, 0]}\n" \
	"    prefab: {source: firearms/pistol-1911.rprefab, storage: reference}\n" \
	"  - name: Rifle\n" \
	"    transform: {location: [-2.5, 1.4, 3]}\n" \
	"    prefab: {source: firearms/rifle-556.rprefab, storage: reference}\n" \
	"  - name: Wall\n" \
	"    transform: {location: [21, 5, 0]}\n" \
	"    physics: {body: static, shapes: [{kind: box, half_extents: [1, 5, 20]}]}\n"

#define SHOOTER \
	"  - name: Who\n" \
	"    transform: {location: [-3, 0, 0]}\n" \
	"    components:\n" \
	"      - {type: person3d, props: {person-path: " SAM ", look-weight: 0}}\n" \
	"      - {type: walker3d, props: {footwear: boot, mass: 80}}\n" \
	"      - {type: shooter3d, props: {gun: Pistol}}\n"

static gint
count_rounds (Game        *self,
              const gchar *name)
{
	guint rounds;

	g_object_get (find_gun (self, name), "rounds", &rounds, NULL);
	return (gint) rounds;
}

/* A gun without anybody who holds it: a click is a shot, the magazine counts, reloading takes hands
 * and time, a jam is cleared by the same key, and another gun is another count. */
static void
test_gun (void)
{
	guint third;

	for (third = 0; third < 2u; third++)
	{
		Game game;
		gint full;

		open_game (&game, third != 0, WALKER GUNS);
		bind_level (&game, "Who", "Pistol");
		g_object_set (game.game, "level-guns", TRUE, NULL);
		g_object_set (find_gun (&game, "Pistol"), "hands", FALSE, NULL);
		play (&game, 0.3);
		full = count_rounds (&game, "Pistol");
		g_assert_cmpint (full, >=, 7);
		if (!third)
			g_assert_cmpint (lrg_fps_template_get_ammo (LRG_FPS_TEMPLATE (game.game)), ==, full);

		tap (&game, "fire");
		play (&game, 0.5);
		g_assert_cmpuint (game.shots, ==, 1);
		g_assert_cmpint (count_rounds (&game, "Pistol"), ==, full - 1);
		/* it is no machine gun */
		press (&game, "fire", TRUE, TRUE);
		play (&game, 0.6);
		press (&game, "fire", FALSE, FALSE);
		play (&game, 0.3);
		g_assert_cmpuint (game.shots, ==, 2);

		tap (&game, "reload");
		play (&game, 0.1);
		if (!third)
			g_assert_true (lrg_fps_template_is_reloading (LRG_FPS_TEMPLATE (game.game)));
		/* no shot with a hand at the belt */
		tap (&game, "fire");
		play (&game, 5.0);
		if (!third)
			g_assert_false (lrg_fps_template_is_reloading (LRG_FPS_TEMPLATE (game.game)));
		g_assert_cmpuint (game.shots, ==, 2);
		/* a full magazine, and the one that was in the chamber */
		g_assert_cmpint (count_rounds (&game, "Pistol"), ==, 8);

		/* a dud: nothing comes, and the key that reloads throws it out */
		{
			LrgAction    *action = lrg_firearm_component_get_action (find_gun (&game, "Pistol"));
			const gdouble strengths[4] = { 0.0, 1.0, 1.0, 1.0 };

			lrg_action_load (action, strengths, 4);
			tap (&game, "fire");
			play (&game, 0.5);
			g_assert_cmpuint (game.shots, ==, 3);
			tap (&game, "fire");
			play (&game, 0.5);
			g_assert_cmpuint (game.shots, ==, 3);
			g_assert_cmpuint (game.jams, >=, 1);
			tap (&game, "reload");
			play (&game, 2.0);
			tap (&game, "fire");
			play (&game, 0.5);
			g_assert_cmpuint (game.shots, ==, 4);
		}

		if (!third)
		{
			lrg_fps_template_set_ammo (LRG_FPS_TEMPLATE (game.game), 3);
			g_assert_cmpint (lrg_fps_template_get_ammo (LRG_FPS_TEMPLATE (game.game)), ==, 3);
			g_assert_cmpint (count_rounds (&game, "Pistol"), ==, 3);
			lrg_fps_template_set_ammo (LRG_FPS_TEMPLATE (game.game), -5);
			g_assert_cmpint (lrg_fps_template_get_ammo (LRG_FPS_TEMPLATE (game.game)), <=, 1);
		}

		/* another one, where they stand */
		{
			gfloat at[3], was[3];

			press (&game, "move-forward", TRUE, FALSE);
			play (&game, 0.5);
			press (&game, "move-forward", FALSE, FALSE);
			find_player (&game, was);
			bind_level (&game, "Who", "Rifle");
			play (&game, 0.1);
			find_player (&game, at);
			g_assert_cmpfloat (at[0], ==, was[0]);
			tap (&game, "fire");
			play (&game, 0.5);
			g_assert_cmpuint (game.shots, ==, 5);
			if (!third)
				g_assert_cmpint (lrg_fps_template_get_ammo (LRG_FPS_TEMPLATE (game.game)), ==, count_rounds (&game, "Rifle"));
		}
		/* and none: the template's own numbers again */
		g_object_set (game.game, "level-guns", FALSE, "level-steps", TRUE, NULL);
		play (&game, 0.1);
		if (!third)
			g_assert_cmpint (lrg_fps_template_get_ammo (LRG_FPS_TEMPLATE (game.game)), ==, 30);
		shut_game (&game);
	}
}

/* With a body: the gun comes up before it fires, looks at what is in the middle of the picture,
 * and its kick turns the view as far as view-kick says. */
static void
test_aim (void)
{
	guint third;

	for (third = 0; third < 2u; third++)
	{
		Game   game;
		gfloat eye[3], ahead[3], at[3], points[3], high = 0.0f, most = 0.0f;
		guint  i, shots = 0;

		open_game (&game, third != 0, SHOOTER GUNS);
		bind_level (&game, "Who", NULL);
		g_object_set (game.game, "level-steps", TRUE, "level-guns", TRUE, NULL);
		if (third)
			g_object_set (game.game, "level-body", TRUE, NULL);
		play (&game, 1.0);
		/* held low */
		lrg_entity3d_get_forward (lrg_world3d_find_by_name (game.world, "Pistol"), points);
		g_assert_cmpfloat (points[1], <, -0.3f);
		tap (&game, "fire");
		play (&game, 0.1);
		g_assert_cmpuint (game.shots, ==, 0);
		play (&game, 0.5);
		g_assert_cmpuint (game.shots, ==, 1);

		lrg_game_3d_template_set_yaw (LRG_GAME_3D_TEMPLATE (game.game), 100.0f);
		press (&game, "aim", TRUE, TRUE);
		play (&game, 2.0);
		if (third)
			g_assert_cmpint (lrg_third_person_template_get_aim_mode (LRG_THIRD_PERSON_TEMPLATE (game.game)), ==, LRG_THIRD_PERSON_AIM_MODE_AIM);
		find_view (&game, eye, ahead);
		lrg_entity3d_get_world_position (lrg_world3d_find_by_name (game.world, "Pistol"), at);
		lrg_entity3d_get_forward (lrg_world3d_find_by_name (game.world, "Pistol"), points);
		{
			/* where both meet the wall at x = 20 */
			const gfloat y = eye[1] + ahead[1] * (20.0f - eye[0]) / ahead[0], z = eye[2] + ahead[2] * (20.0f - eye[0]) / ahead[0];
			const gfloat there = at[1] + points[1] * (20.0f - at[0]) / points[0], side = at[2] + points[2] * (20.0f - at[0]) / points[0];

			g_test_message ("off by %.2f m up and %.2f m aside at %.0f m", (gdouble) (there - y), (gdouble) (side - z), (gdouble) (20.0f - at[0]));
			g_assert_cmpfloat_with_epsilon (there, y, 0.35);
			g_assert_cmpfloat_with_epsilon (side, z, 0.35);
		}
		if (!third)
		{
			gfloat bone[3];

			/* they see with their own eyes */
			g_assert_true (lrg_person_component_get_bone_position (LRG_PERSON_COMPONENT (lrg_entity3d_get_component (get_player (&game), LRG_TYPE_PERSON_COMPONENT)), "eye.R", bone));
			for (i = 0; i < 3u; i++)
				g_assert_cmpfloat_with_epsilon (bone[i], eye[i], 1e-3);
		}

		/* the kick, by half and not at all */
		for (i = 0; i < 2u; i++)
		{
			guint t;

			high = -10.0f;
			most = ahead[1];
			g_object_set (game.game, "view-kick", i == 0 ? 0.5f : 0.0f, NULL);
			play (&game, 1.0);
			find_view (&game, eye, ahead);
			most = ahead[1];
			shots = game.shots;
			tap (&game, "fire");
			for (t = 0; t < 30u; t++)
			{
				lrg_game_template_update (game.game, DT);
				find_view (&game, eye, ahead);
				high = MAX (high, ahead[1]);
			}
			g_assert_cmpuint (game.shots, ==, shots + 1u);
			if (i == 0)
				g_assert_cmpfloat (high, >, most + 0.02f);
			else
				g_assert_cmpfloat_with_epsilon (high, most, 1e-3);
		}
		press (&game, "aim", FALSE, FALSE);
		play (&game, 2.0);
		if (third)
			g_assert_cmpint (lrg_third_person_template_get_aim_mode (LRG_THIRD_PERSON_TEMPLATE (game.game)), ==, LRG_THIRD_PERSON_AIM_MODE_FREE);
		lrg_entity3d_get_forward (lrg_world3d_find_by_name (game.world, "Pistol"), points);
		g_assert_cmpfloat (points[1], <, -0.3f);
		shut_game (&game);
	}
}

/* the camera does not go into a wall behind the player */
static void
test_camera (void)
{
	Game   game;
	gfloat at[3], ahead[3];

	open_game (&game, TRUE, WALKER
	           "  - name: Behind\n"
	           "    transform: {location: [-6, 3, 0]}\n"
	           "    physics: {body: static, shapes: [{kind: box, half_extents: [1, 3, 9]}]}\n");
	bind_level (&game, "Who", NULL);
	g_object_set (game.game, "level-steps", TRUE, NULL);
	play (&game, 2.0);
	find_view (&game, at, ahead);
	g_assert_cmpfloat (at[0], >, -5.0f);
	g_assert_cmpfloat (at[0], <, -4.0f);
	shut_game (&game);
}

/* ==========================================================================
 * Grenades
 * ========================================================================== */

#define CARRIES \
	"    children:\n" \
	"      - {name: One, prefab: {source: explosives/frag-grenade.rprefab, storage: reference}}\n" \
	"      - name: Belt\n" \
	"        children:\n" \
	"          - {name: Two, prefab: {source: explosives/smoke-grenade.rprefab, storage: reference}}\n"

static void
test_grenade (void)
{
	guint third;

	for (third = 0; third < 2u; third++)
	{
		LrgGrenadeComponent *is;
		LrgEntity3D         *first;
		Game                 game;
		gfloat               at[3];
		gboolean             armed;

		open_game (&game, third != 0, WALKER CARRIES);
		bind_level (&game, "Who", NULL);
		g_object_set (game.game, "level-grenades", TRUE, NULL);
		play (&game, 0.5);
		g_assert_cmpuint (get_grenades (&game), ==, 2);
		first = lrg_world3d_find_by_name (game.world, "One");
		g_assert_false (lrg_entity3d_get_active (first));
		is = LRG_GRENADE_COMPONENT (lrg_entity3d_get_component (first, LRG_TYPE_GRENADE_COMPONENT));
		g_object_set (is, "fuse", 2.0, NULL);

		/* in the hand it does not burn, and does not fall */
		press (&game, "grenade", TRUE, TRUE);
		play (&game, 3.0);
		g_object_get (is, "armed", &armed, NULL);
		g_assert_false (armed);
		g_assert_true (lrg_entity3d_get_active (first));
		lrg_entity3d_get_world_position (first, at);
		g_assert_cmpfloat (at[1], >, 1.2f);
		g_assert_cmpuint (get_grenades (&game), ==, 2);
		press (&game, "grenade", FALSE, FALSE);
		play (&game, 0.1);
		g_assert_cmpuint (game.thrown, ==, 1);
		g_assert_true (game.flies == first);
		g_assert_cmpuint (get_grenades (&game), ==, 1);
		g_object_get (is, "armed", &armed, NULL);
		g_assert_true (armed);
		play (&game, 1.8);
		lrg_entity3d_get_world_position (first, at);
		g_test_message ("it got to %.1f %.1f %.1f", (gdouble) at[0], (gdouble) at[1], (gdouble) at[2]);
		g_assert_cmpfloat (at[0], >, 7.0f);
		g_assert_cmpfloat (at[1], <, 1.0f);
		g_assert_false (lrg_grenade_component_has_gone_off (is));
		play (&game, 0.3);
		g_assert_true (lrg_grenade_component_has_gone_off (is));

		/* by the program */
		if (third)
			g_assert_true (lrg_third_person_template_throw_grenade (LRG_THIRD_PERSON_TEMPLATE (game.game), 3.0f));
		else
			g_assert_true (lrg_fps_template_throw_grenade (LRG_FPS_TEMPLATE (game.game), 3.0f));
		g_assert_cmpuint (game.thrown, ==, 2);
		play (&game, 0.1);
		g_assert_cmpuint (get_grenades (&game), ==, 0);
		/* and there are no more */
		press (&game, "grenade", TRUE, TRUE);
		play (&game, 0.5);
		press (&game, "grenade", FALSE, FALSE);
		play (&game, 0.5);
		g_assert_cmpuint (game.thrown, ==, 2);
		shut_game (&game);
	}
}

/* The trigger finger lets the lever go: it burns in the hand, and no gun fires.  Who waits too long
 * has it go off there. */
static void
test_cook (void)
{
	LrgGrenadeComponent *is;
	Game                 game;
	gboolean             armed;

	open_game (&game, FALSE, WALKER CARRIES GUNS);
	bind_level (&game, "Who", "Pistol");
	g_object_set (game.game, "level-grenades", TRUE, "level-guns", TRUE, NULL);
	play (&game, 0.2);
	is = LRG_GRENADE_COMPONENT (lrg_entity3d_get_component (lrg_world3d_find_by_name (game.world, "One"), LRG_TYPE_GRENADE_COMPONENT));
	press (&game, "grenade", TRUE, TRUE);
	play (&game, 0.3);
	tap (&game, "fire");
	play (&game, 0.3);
	g_object_get (is, "armed", &armed, NULL);
	g_assert_true (armed);
	g_assert_cmpuint (game.shots, ==, 0);
	play (&game, 5.0);
	g_assert_true (lrg_grenade_component_has_gone_off (is));
	g_assert_cmpuint (game.thrown, ==, 0);
	/* the hand is empty, and takes the next only when it is told to */
	g_assert_cmpuint (get_grenades (&game), ==, 1);
	press (&game, "grenade", FALSE, FALSE);
	play (&game, 0.2);
	g_assert_cmpuint (game.thrown, ==, 0);
	tap (&game, "fire");
	play (&game, 0.3);
	g_assert_cmpuint (game.shots, ==, 1);
	shut_game (&game);
}

/* ==========================================================================
 * What comes and goes
 * ========================================================================== */

/* The gun, the player and the level go while they are in use. */
static void
test_gone (void)
{
	guint third;

	for (third = 0; third < 2u; third++)
	{
		Game   game;
		gfloat at[3], was[3];

		open_game (&game, third != 0, SHOOTER CARRIES GUNS);
		bind_level (&game, "Who", "Pistol");
		g_object_set (game.game, "level-steps", TRUE, "level-guns", TRUE, "level-grenades", TRUE, NULL);
		play (&game, 0.2);
		press (&game, "fire", TRUE, TRUE);
		play (&game, 0.1);
		g_assert_true (lrg_world3d_remove_entity (game.world, lrg_world3d_find_by_name (game.world, "Pistol")));
		play (&game, 0.2);
		if (!third)
			g_assert_cmpint (lrg_fps_template_get_ammo (LRG_FPS_TEMPLATE (game.game)), ==, 30);
		press (&game, "fire", FALSE, FALSE);

		/* the grenade in the hand */
		press (&game, "grenade", TRUE, TRUE);
		play (&game, 0.2);
		{
			LrgEntity3D *one = lrg_world3d_find_by_name (game.world, "One");

			g_assert_true (lrg_entity3d_remove_child (lrg_entity3d_get_parent (one), one));
		}
		play (&game, 0.2);
		press (&game, "grenade", FALSE, FALSE);
		play (&game, 0.2);
		g_assert_cmpuint (game.thrown, ==, 0);

		/* the feet, then all of them */
		press (&game, "move-forward", TRUE, FALSE);
		play (&game, 0.5);
		g_assert_true (lrg_entity3d_remove_component (get_player (&game), lrg_entity3d_get_component (get_player (&game), LRG_TYPE_WALKER_COMPONENT)));
		find_player (&game, was);
		play (&game, 0.5);
		find_player (&game, at);
		g_assert_cmpfloat (at[0], >, was[0] + 0.3f);
		{
			g_autoptr(LrgEntity3D) who = g_object_ref (get_player (&game));

			g_assert_true (lrg_world3d_remove_entity (game.world, who));
			play (&game, 0.2);
			g_assert_null (get_player (&game));
			/* they come back somewhere else */
			lrg_entity3d_set_position_xyz (who, 5.0f, 0.0f, 5.0f);
			lrg_world3d_add_entity (game.world, who);
			press (&game, "move-forward", FALSE, FALSE);
			play (&game, 0.1);
			g_assert_true (get_player (&game) == who);
			find_player (&game, at);
			g_assert_cmpfloat_with_epsilon (at[2], 5.0, 0.1);
		}
		if (third)
			lrg_third_person_template_set_level (LRG_THIRD_PERSON_TEMPLATE (game.game), NULL, NULL, NULL);
		else
			lrg_fps_template_set_level (LRG_FPS_TEMPLATE (game.game), NULL, NULL, NULL);
		play (&game, 0.2);
		g_assert_null (get_player (&game));
		g_assert_null (lrg_world3d_get_active_camera (game.world));
		shut_game (&game);
	}
}

static void
leave (LrgFPSTemplate *game,
       gboolean        primary,
       guint          *left)
{
	(void) primary;
	(*left)++;
	lrg_fps_template_set_level (game, NULL, NULL, NULL);
}

/* A handler of a shot ends the level that the shot was in. */
static void
test_leave (void)
{
	guint left = 0;
	Game  game;

	open_game (&game, FALSE, WALKER GUNS);
	bind_level (&game, "Who", "Pistol");
	g_object_set (game.game, "level-guns", TRUE, "level-steps", TRUE, NULL);
	g_signal_connect (game.game, "fired", G_CALLBACK (leave), &left);
	/* nobody else keeps it */
	g_clear_object (&game.world);
	g_clear_object (&game.level);
	play (&game, 0.1);
	tap (&game, "fire");
	play (&game, 0.5);
	g_assert_cmpuint (left, ==, 1);
	g_assert_null (lrg_fps_template_get_level (LRG_FPS_TEMPLATE (game.game)));
	shut_game (&game);
}

/* The dead do not walk, shoot or throw. */
static void
test_dead (void)
{
	guint third;

	for (third = 0; third < 2u; third++)
	{
		Game   game;
		gfloat at[3], was[3];

		open_game (&game, third != 0, WALKER CARRIES GUNS);
		bind_level (&game, "Who", "Pistol");
		g_object_set (game.game, "level-steps", TRUE, "level-guns", TRUE, "level-grenades", TRUE, NULL);
		play (&game, 0.2);
		if (third)
			lrg_third_person_template_apply_damage (LRG_THIRD_PERSON_TEMPLATE (game.game), 1000.0f, 0.0f, 0.0f, 0.0f);
		else
			lrg_fps_template_apply_damage (LRG_FPS_TEMPLATE (game.game), 1000.0f, 0.0f, 0.0f, 0.0f);
		find_player (&game, was);
		press (&game, "move-forward", TRUE, FALSE);
		press (&game, "fire", TRUE, TRUE);
		press (&game, "grenade", TRUE, TRUE);
		play (&game, 1.0);
		press (&game, "grenade", FALSE, FALSE);
		play (&game, 0.2);
		find_player (&game, at);
		g_assert_cmpfloat (at[0], ==, was[0]);
		g_assert_cmpuint (game.shots + game.thrown, ==, 0);
		/* the level goes on */
		g_assert_cmpfloat (lrg_world3d_get_time (game.world), >, 1.3);
		shut_game (&game);
	}
}

/* ==========================================================================
 * Classes
 * ========================================================================== */

typedef struct
{
	LrgFPSTemplate parent_instance;
	guint          shots;
	guint          slips;
	guint          falls;
} Mine;

typedef LrgFPSTemplateClass MineClass;

GType mine_get_type (void);
G_DEFINE_TYPE (Mine, mine, LRG_TYPE_FPS_TEMPLATE)

static gboolean
mine_on_fire (LrgFPSTemplate *self,
              gboolean        primary)
{
	(void) primary;
	((Mine *) self)->shots++;
	return LRG_FPS_TEMPLATE_CLASS (mine_parent_class)->on_fire (self, primary);
}

static void
mine_on_slip (LrgFPSTemplate *self,
              guint           side)
{
	((Mine *) self)->slips++;
	LRG_FPS_TEMPLATE_CLASS (mine_parent_class)->on_slip (self, side);
}

static void
mine_on_fall (LrgFPSTemplate *self)
{
	((Mine *) self)->falls++;
	LRG_FPS_TEMPLATE_CLASS (mine_parent_class)->on_fall (self);
}

static void
mine_class_init (MineClass *klass)
{
	klass->on_fire = mine_on_fire;
	klass->on_slip = mine_on_slip;
	klass->on_fall = mine_on_fall;
}

static void
mine_init (Mine *self)
{
	(void) self;
}

/* A class of a game hears of each shot, slip and fall. */
static void
test_hooks (void)
{
	Game  game;
	Mine *mine;
	guint i;

	open_game (&game, FALSE, SLIDER GUNS);
	lrg_game_template_shutdown_game (game.game);
	g_object_unref (game.game);
	game.game = g_object_new (mine_get_type (), "walk-speed", 1.8f, "level-steps", TRUE, "level-guns", TRUE, NULL);
	mine = (Mine *) game.game;
	g_test_expect_message (LRG_LOG_DOMAIN_TEMPLATE, G_LOG_LEVEL_WARNING, "*create_initial_state not implemented*");
	g_test_expect_message (LRG_LOG_DOMAIN_TEMPLATE, G_LOG_LEVEL_WARNING, "*No initial state created*");
	g_assert_true (lrg_game_template_startup (game.game, game.host, NULL));
	g_test_assert_expected_messages ();
	bind_level (&game, "Who", "Pistol");
	play (&game, 0.1);
	tap (&game, "fire");
	play (&game, 0.4);
	g_assert_cmpuint (mine->shots, ==, 1);
	press (&game, "move-forward", TRUE, FALSE);
	for (i = 0; i < 600u && mine->falls == 0; i++)
		lrg_game_template_update (game.game, DT);
	g_assert_cmpuint (mine->falls, ==, 1);
	g_assert_cmpuint (mine->slips, >=, 1);
	shut_game (&game);
}

int
main (int    argc,
      char **argv)
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/template-level/properties", test_properties);
	g_test_add_func ("/template-level/off", test_off);
	g_test_add_func ("/template-level/actions", test_actions);
	g_test_add_func ("/template-level/walk", test_walk);
	g_test_add_func ("/template-level/pictures", test_pictures);
	g_test_add_func ("/template-level/ice", test_ice);
	g_test_add_func ("/template-level/crouch", test_crouch);
	g_test_add_func ("/template-level/gun", test_gun);
	g_test_add_func ("/template-level/aim", test_aim);
	g_test_add_func ("/template-level/camera", test_camera);
	g_test_add_func ("/template-level/grenade", test_grenade);
	g_test_add_func ("/template-level/cook", test_cook);
	g_test_add_func ("/template-level/gone", test_gone);
	g_test_add_func ("/template-level/leave", test_leave);
	g_test_add_func ("/template-level/dead", test_dead);
	g_test_add_func ("/template-level/hooks", test_hooks);
	return g_test_run ();
}
