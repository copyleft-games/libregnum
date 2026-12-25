/* wound.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One person, one bullet each: where it hits and what is worn decide what follows.
 * Which layers it goes through, what bleeds and how fast, how cloth soaks and dries,
 * what falls and what gathers on the floor are worked out; that the body gives way is
 * an animation.  Fictional, and for games of a sober kind; all of it is off until a level
 * says otherwise.
 *
 *   wound                            what each shot does, as text
 *   wound --film FILE.mp4 --case a   one case as a film (a to e, and f: four floors)
 *   wound --picture NAME --case a --after "2,60,600" --view "near;far"
 */

#include <libregnum.h>
#include <graylib.h>
#include <raylib.h>
#include <rlgl.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const gchar *license_text =
	"wound - where a bullet hits and what is worn decide what follows\n"
	"Copyright (C) 2026  Zach Podbielniak\n\n"
	"This program is free software: you can redistribute it and/or modify\n"
	"it under the terms of the GNU Affero General Public License as published by\n"
	"the Free Software Foundation, either version 3 of the License, or\n"
	"(at your option) any later version.\n\n"
	"This program is distributed in the hope that it will be useful,\n"
	"but WITHOUT ANY WARRANTY; without even the implied warranty of\n"
	"MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the\n"
	"GNU Affero General Public License for more details.\n\n"
	"You should have received a copy of the GNU Affero General Public License\n"
	"along with this program.  If not, see <https://www.gnu.org/licenses/>.\n";

#define RATE       (LRG_AIR_PULSE_RATE)
#define SPEED      (360.0)          /* m/s as it hits, 9 mm Luger */
#define FULL_SCALE (90.0)           /* dB of a full sample; what is louder bends over */
#define FLIGHT     (5.0f)           /* m from the muzzle */

/* Where it is aimed at: between two bones, and m beside the line between them: to the
 * front, up, and to the person's left. */
typedef struct
{
	const gchar *key;
	const gchar *title;
	const gchar *person;
	const gchar *outfit;
	const gchar *from;
	const gchar *to;
	gfloat       share;
	gfloat       beside[3];
	gfloat       near_eye[3];       /* from what is hit */
	gfloat       near_target[3];
	gfloat       far_eye[3];        /* in the world */
	gfloat       far_target[3];
	gfloat       side;              /* degrees the shot comes from, from ahead to the person's left */
} Case;

static const Case cases[] = {
	{ "a", "Upper arm, muscle only; light cotton shirt", "shirt", "shirt", "upper_arm.L", "lower_arm.L", 0.46f, { 0.0f, 0.0f, 0.024f },
	  { 0.95f, 0.12f, -0.62f }, { 0.0f, -0.13f, 0.02f }, { 2.6f, 1.25f, -1.9f }, { 0.0f, 0.86f, -0.15f }, 25.0f },
};

typedef struct
{
	LrgWorld3D             *world;
	LrgLevel               *level;
	LrgEntity3D            *who;
	LrgPersonComponent     *person;
	LrgWoundComponent      *wounds;
	LrgWoundLevelComponent *rules;
	LrgEntity3D            *muzzle;
	LrgAirGunComponent     *gun;
	LrgAirFreeField        *field;
	LrgEntity3D            *bullet;
	const Case             *which;
	LrgWoundTrack           track;
	gboolean                hit;
	gfloat                  aim[3];
	gfloat                  way[3];
	gdouble                 since;      /* s since the hit, on the clock of the wounds */
	gdouble                 times;      /* how much faster than life blood goes */
} Scene;

/* ==========================================================================
 * The scene
 * ========================================================================== */

static void
on_hit (LrgWoundComponent   *wounds,
        const LrgWoundTrack *track,
        guint                seed,
        Scene               *scene)
{
	if (!scene->hit)
		scene->track = *track;
	scene->hit = TRUE;
}

static void
on_sound (LrgAirSoundBus *bus,
          LrgAirPulse    *sound,
          Scene          *scene)
{
	(void) lrg_air_free_field_play (scene->field, sound);
}

static gboolean
open_scene (Scene       *scene,
            const Case  *which,
            const gchar *floor,
            GError     **error)
{
	g_autoptr(LrgAirMaterial) ground = lrg_air_material_new_preset ("concrete");
	g_autoptr(LrgShotProfile) profile = lrg_shot_profile_new_preset ("pistol-9mm");
	g_autofree gchar         *path = g_strdup_printf ("data/wound/%s.rlevel", floor);
	g_autofree gchar         *look = g_strdup_printf ("data/wound/%s.person.yaml", which->person);
	g_autofree gchar         *worn = g_strdup_printf ("data/wound/%s.outfit.yaml", which->outfit);
	guint                     i;

	memset (scene, 0, sizeof *scene);
	scene->which = which;
	scene->world = lrg_world3d_new ();
	scene->level = lrg_level_load_world3d (path, scene->world, error);
	if (scene->level == NULL)
		return FALSE;
	scene->rules = LRG_WOUND_LEVEL_COMPONENT (lrg_entity3d_get_component (lrg_world3d_find_by_name (scene->world, "What happens"),
	                                                                     LRG_TYPE_WOUND_LEVEL_COMPONENT));
	scene->muzzle = lrg_world3d_find_by_name (scene->world, "Gun");
	scene->gun = LRG_AIR_GUN_COMPONENT (lrg_entity3d_get_component (scene->muzzle, LRG_TYPE_AIR_GUN_COMPONENT));
	lrg_shot_profile_set (profile, "bullet-speed", SPEED * exp (FLIGHT / lrg_shot_profile_get (profile, "bullet-reach")));
	lrg_air_gun_component_set_shot_profile (scene->gun, profile);
	scene->field = lrg_air_free_field_new ();
	lrg_air_free_field_set_ground (scene->field, 0.0f, ground);
	g_signal_connect (lrg_air_sound_bus_get (scene->world), "sound", G_CALLBACK (on_sound), scene);

	scene->who = lrg_entity3d_new_with_name ("Sam");
	scene->person = lrg_person_component_new (look);
	scene->wounds = lrg_wound_component_new ();
	g_object_set (scene->wounds, "outfit-path", worn, NULL);
	lrg_entity3d_add_component (scene->who, LRG_COMPONENT (scene->person));
	lrg_entity3d_add_component (scene->who, LRG_COMPONENT (scene->wounds));
	g_signal_connect (scene->wounds, "hit", G_CALLBACK (on_hit), scene);
	g_object_set (scene->person, "wait", TRUE, NULL);
	lrg_world3d_add_entity (scene->world, scene->who);
	for (i = 0; i < 90; i++)
		lrg_world3d_step (scene->world, 1.0f / 60.0f);
	return TRUE;
}

static void
close_scene (Scene *scene)
{
	g_clear_object (&scene->bullet);
	g_clear_object (&scene->person);
	g_clear_object (&scene->wounds);
	g_clear_object (&scene->who);
	g_clear_object (&scene->level);
	g_clear_object (&scene->world);
	g_clear_object (&scene->field);
}

/* The level goes on by @seconds; blood by @times as much: the factor of its part. */
static void
advance (Scene   *scene,
         gdouble  seconds,
         gdouble  times)
{
	if (times != scene->times)
		lrg_substance_parts_set_factor (lrg_substance_parts_ensure (G_OBJECT (scene->world)), "bleeding", times);
	scene->times = times;
	lrg_world3d_set_fixed_step (scene->world, (gfloat) seconds);
	lrg_world3d_step (scene->world, (gfloat) seconds);
	if (scene->hit)
		scene->since += seconds * times;
}

static void
find_aim (Scene *scene)
{
	const Case  *which = scene->which;
	const gfloat turn = which->side * (gfloat) G_PI / 180.0f;
	gfloat       a[3] = { 0.0f, 1.3f, 0.0f };
	gfloat       b[3] = { 0.0f, 1.3f, 0.0f };
	guint        k;

	(void) lrg_person_component_get_bone_position (scene->person, which->from, a);
	(void) lrg_person_component_get_bone_position (scene->person, which->to, b);
	for (k = 0; k < 3; k++)
		scene->aim[k] = a[k] + which->share * (b[k] - a[k]);
	/* the person looks along +x, their left is -z */
	scene->aim[0] += which->beside[0];
	scene->aim[1] += which->beside[1];
	scene->aim[2] -= which->beside[2];
	scene->way[0] = -cosf (turn);
	scene->way[1] = 0.0f;
	scene->way[2] = sinf (turn);
}

static void
fire (Scene *scene)
{
	const gfloat turn = scene->which->side * (gfloat) G_PI / 180.0f;
	gfloat       muzzle[3];
	gfloat       q[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
	const gfloat yaw = 0.5f * (gfloat) G_PI + turn;
	guint        k;

	find_aim (scene);
	for (k = 0; k < 3; k++)
		muzzle[k] = scene->aim[k] - FLIGHT * scene->way[k];
	q[1] = sinf (0.5f * yaw);
	q[3] = cosf (0.5f * yaw);
	lrg_entity3d_set_position (scene->muzzle, muzzle);
	lrg_entity3d_set_rotation (scene->muzzle, q);
	lrg_air_gun_component_reload (scene->gun);
	(void) lrg_air_gun_component_fire (scene->gun, 1, 0.0);
}

/* ==========================================================================
 * Pictures
 * ========================================================================== */

typedef struct
{
	GrlWindow          *window;
	GrlRenderTexture   *whole;
	LrgWorld3DRenderer *renderer;
	Font                large;
	Font                small;
	gint                width;
	gint                height;
} Stage;

static Font
load_font (gint size)
{
	g_autofree gchar *name = NULL;
	Font              font = GetFontDefault ();

	/* any sans serif of the system; without one the plain one */
	if (g_spawn_command_line_sync ("fc-match -f %{file} 'Liberation Sans'", &name, NULL, NULL, NULL) && name != NULL && FileExists (name))
		font = LoadFontEx (name, size, NULL, 0);
	SetTextureFilter (font.texture, TEXTURE_FILTER_BILINEAR);
	return font;
}

static gboolean
open_stage (Stage *stage,
            gint   width,
            gint   height)
{
	memset (stage, 0, sizeof *stage);
	stage->width = width;
	stage->height = height;
	stage->window = grl_window_new (320, 180, "wound");
	if (stage->window == NULL)
		return FALSE;
	stage->whole = grl_render_texture_new (width, height);
	stage->renderer = lrg_world3d_renderer_new ();
	lrg_world3d_renderer_set_base_dir (stage->renderer, "data/wound");
	stage->large = load_font (height * 40 / 1080);
	stage->small = load_font (height * 28 / 1080);
	return TRUE;
}

static void
close_stage (Stage *stage)
{
	lrg_world3d_renderer_release (stage->renderer);
	g_clear_object (&stage->renderer);
	g_clear_object (&stage->whole);
	g_clear_object (&stage->window);
}

/* From near or from some metres: 0 to 1. */
static LrgCamera3D *
look (Scene   *scene,
      gdouble  near_by)
{
	const Case  *which = scene->which;
	LrgCamera3D *camera = lrg_camera3d_new ();
	gfloat       eye[3];
	gfloat       target[3];
	guint        k;

	for (k = 0; k < 3; k++)
	{
		const gfloat t = (gfloat) near_by;

		eye[k] = (1.0f - t) * which->far_eye[k] + t * (scene->aim[k] + which->near_eye[k]);
		target[k] = (1.0f - t) * which->far_target[k] + t * (scene->aim[k] + which->near_target[k]);
	}
	lrg_camera3d_set_position_xyz (camera, eye[0], eye[1], eye[2]);
	lrg_camera3d_set_target_xyz (camera, target[0], target[1], target[2]);
	lrg_camera3d_set_fovy (camera, 36.0f);
	return camera;
}

static void
write_line (Font         font,
            const gchar *text,
            gfloat       x,
            gfloat       y,
            gfloat       size,
            Color        color)
{
	DrawTextEx (font, text, (Vector2) { x, y }, size, 0.0f, color);
}

static void
draw (Stage       *stage,
      Scene       *scene,
      LrgCamera3D *camera,
      const gchar *title,
      const gchar *what,
      const gchar *how,
      gboolean     cut)
{
	const gfloat unit = (gfloat) stage->height / 1080.0f;
	const gfloat w = (gfloat) stage->width;
	const gfloat h = (gfloat) stage->height;
	const Color  white = { 246, 243, 236, 255 };
	const Color  grey = { 206, 204, 198, 255 };

	grl_window_begin_drawing (stage->window);
	if (cut)
		lrg_world3d_renderer_reset_history (stage->renderer);
	(void) lrg_world3d_renderer_render (stage->renderer, scene->world, camera, stage->whole, 0, 0);
	rlDrawRenderBatchActive ();
	grl_render_texture_begin (stage->whole);
	if (title != NULL)
	{
		DrawRectangle (0, (gint) (h - 160.0f * unit), (gint) w, (gint) (160.0f * unit) + 1, (Color) { 14, 15, 17, 205 });
		write_line (stage->large, title, 32.0f * unit, h - 148.0f * unit, 40.0f * unit, white);
		if (what != NULL)
			write_line (stage->small, what, 32.0f * unit, h - 94.0f * unit, 28.0f * unit, white);
		if (how != NULL)
			write_line (stage->small, how, 32.0f * unit, h - 52.0f * unit, 28.0f * unit, grey);
	}
	rlDrawRenderBatchActive ();
	grl_render_texture_end (stage->whole);
}

static Image
take (Stage *stage)
{
	g_autoptr(GrlTexture) texture = grl_render_texture_get_texture (stage->whole);

	return LoadImageFromTexture (*(const Texture2D *) grl_texture_get_handle (texture));
}

static gboolean
save_picture (Stage       *stage,
              const gchar *path)
{
	Image    image = take (stage);
	gboolean good;

	ImageFlipVertical (&image);
	ImageFormat (&image, PIXELFORMAT_UNCOMPRESSED_R8G8B8);
	good = ExportImage (image, path);
	UnloadImage (image);
	return good;
}

/* ==========================================================================
 * Words
 * ========================================================================== */

/* The way of the bullet. */
static gchar *
tell_way (Scene *scene)
{
	g_autofree gchar *way = scene->hit ? lrg_wound_track_describe (&scene->track) : g_strdup ("missed");

	return g_strdup (way);
}

/* Where the blood is. */
static gchar *
tell_blood (Scene *scene)
{
	LrgWoundLedger  l;
	LrgBleedingFlow flow;
	gdouble         rate = 0.0;
	guint           i;
	LrgBleeding    *bleeding = lrg_wound_component_get_bleeding (scene->wounds);

	for (i = 0; i < lrg_bleeding_get_n_wounds (bleeding); i++)
		if (lrg_bleeding_get_flow (bleeding, i, &flow))
			rate += flow.rate;
	lrg_wound_component_get_ledger (scene->wounds, &l);
	return g_strdup_printf ("%.1f ml/min; lost %.0f ml: %.0f inside, %.1f in cloth, %.1f on skin, %.1f on the floor, %.1f dried", rate * 6e7, l.lost * 943.4,
	                        l.inside * 943.4, l.clothes * 943.4, l.skin * 943.4, l.floor * 943.4, l.dried * 943.4);
}

static const Case *
find_case (const gchar *key)
{
	guint i;

	for (i = 0; i < G_N_ELEMENTS (cases); i++)
		if (g_strcmp0 (cases[i].key, key) == 0)
			return &cases[i];
	return NULL;
}

static int
print_all (void)
{
	guint i;

	for (i = 0; i < G_N_ELEMENTS (cases); i++)
	{
		g_autoptr(GError) error = NULL;
		g_autofree gchar *way = NULL;
		Scene             scene;
		guint             k;

		if (!open_scene (&scene, &cases[i], "tile", &error))
		{
			g_printerr ("wound: %s\n", error->message);
			return 1;
		}
		fire (&scene);
		advance (&scene, 1.0 / 60.0, 1.0);
		way = tell_way (&scene);
		g_print ("%s) %s\n   %s\n", cases[i].key, cases[i].title, way);
		for (k = 1; k <= 1800; k++)
		{
			advance (&scene, 1.0 / 60.0, 20.0);
			if (k == 3 || k == 30 || k == 180 || k == 600 || k == 1800)
			{
				g_autofree gchar *blood = tell_blood (&scene);

				g_print ("   %5.0f s: %s\n", scene.since, blood);
			}
		}
		close_scene (&scene);
	}
	return 0;
}

/* Pictures of a list of moments from a list of places: "2,60,600" and "near;far". */
static int
make_pictures (const gchar *path,
               const gchar *key,
               const gchar *floor,
               const gchar *views,
               const gchar *moments,
               gint         width,
               gint         height)
{
	g_autoptr(GError) error = NULL;
	g_auto(GStrv)     places = g_strsplit (views != NULL ? views : "near", ";", -1);
	g_auto(GStrv)     times = g_strsplit (moments != NULL ? moments : "10", ",", -1);
	const gboolean    many = g_strv_length (places) * g_strv_length (times) > 1;
	const Case       *which = find_case (key);
	Scene             scene;
	Stage             stage;
	guint             t;
	guint             v;
	guint             i;

	if (which == NULL || !open_stage (&stage, width, height))
		return 1;
	if (!open_scene (&scene, which, floor, &error))
	{
		g_printerr ("wound: %s\n", error->message);
		return 1;
	}
	find_aim (&scene);
	for (t = 0; times[t] != NULL; t++)
	{
		const gdouble     after = g_ascii_strtod (times[t], NULL);
		const gint64      begin = g_get_monotonic_time ();
		guint             steps = 0;
		g_autofree gchar *way = NULL;
		g_autofree gchar *blood = NULL;

		if (after >= 0.0 && !scene.hit)
			fire (&scene);
		for (; scene.since < after || (after >= 0.0 && !scene.hit && steps < 10); steps++)
			advance (&scene, 1.0 / 60.0, scene.since < 3.0 ? 1.0 : scene.since < 600.0 ? 20.0 : 600.0);
		way = tell_way (&scene);
		blood = tell_blood (&scene);
		g_print ("%s\n%.0f s: %s; %.1f ms a step\n", way, scene.since, blood, 1e-3 * (gdouble) (g_get_monotonic_time () - begin) / MAX (steps, 1));
		for (v = 0; places[v] != NULL; v++)
		{
			g_autoptr(LrgCamera3D) camera = look (&scene, g_strcmp0 (places[v], "far") == 0 ? 0.0 : 1.0);
			g_autofree gchar      *file = many ? g_strdup_printf ("%s-%s-%u.png", path, times[t], v) : g_strdup (path);
			gdouble                n[6];

			/* six numbers: eye and target */
			if (sscanf (places[v], "%lf,%lf,%lf,%lf,%lf,%lf", &n[0], &n[1], &n[2], &n[3], &n[4], &n[5]) == 6)
			{
				lrg_camera3d_set_position_xyz (camera, (gfloat) n[0], (gfloat) n[1], (gfloat) n[2]);
				lrg_camera3d_set_target_xyz (camera, (gfloat) n[3], (gfloat) n[4], (gfloat) n[5]);
			}
			for (i = 0; i < 12; i++)
			{
				draw (&stage, &scene, camera, which->title, way, blood, i == 0);
				if (i == 11)
					(void) save_picture (&stage, file);
				grl_window_end_drawing (stage.window);
			}
		}
	}
	close_scene (&scene);
	close_stage (&stage);
	return 0;
}

int
main (int   argc,
      char *argv[])
{
	g_autoptr(GOptionContext) context = g_option_context_new ("- where a bullet hits decides what follows");
	g_autoptr(GError)         error = NULL;
	g_autofree gchar         *picture = NULL;
	g_autofree gchar         *key = NULL;
	g_autofree gchar         *floor = NULL;
	g_autofree gchar         *view = NULL;
	g_autofree gchar         *after = NULL;
	gint                      width = 1280;
	gint                      height = 720;
	gboolean                  license = FALSE;
	const GOptionEntry        entries[] = {
		{ "picture", 'o', 0, G_OPTION_ARG_FILENAME, &picture, "Write pictures", "FILE" },
		{ "case", 'c', 0, G_OPTION_ARG_STRING, &key, "Which shot: a to e (default: a)", "KEY" },
		{ "floor", 0, 0, G_OPTION_ARG_STRING, &floor, "tile, wood, carpet or soil (default: tile)", "NAME" },
		{ "view", 0, 0, G_OPTION_ARG_STRING, &view, "near, far, or eye and target as six numbers; more with ; between", "VIEW" },
		{ "after", 0, 0, G_OPTION_ARG_STRING, &after, "Seconds after the hit, one or more: 2,60,600; below 0: before it", "S" },
		{ "width", 0, 0, G_OPTION_ARG_INT, &width, "Of films and pictures (default: 1280)", "PIXELS" },
		{ "height", 0, 0, G_OPTION_ARG_INT, &height, "Of films and pictures (default: 720)", "PIXELS" },
		{ "license", 'l', 0, G_OPTION_ARG_NONE, &license, "Show the license", NULL },
		{ NULL, 0, 0, 0, NULL, NULL, NULL }
	};

	g_option_context_add_main_entries (context, entries, NULL);
	g_option_context_set_description (context, "Run it from the examples directory.\n");
	if (!g_option_context_parse (context, &argc, &argv, &error))
	{
		g_printerr ("wound: %s\n", error->message);
		return 1;
	}
	if (license)
	{
		g_print ("%s", license_text);
		return 0;
	}
	if (!lrg_engine_startup (lrg_engine_get_default (), &error))
	{
		g_printerr ("wound: %s\n", error->message);
		return 1;
	}
	lrg_registry_register_builtin (lrg_engine_get_registry (lrg_engine_get_default ()));
	width = CLAMP (width, 320, 7680) / 2 * 2;
	height = CLAMP (height, 180, 4320) / 2 * 2;
	if (picture != NULL)
		return make_pictures (picture, key != NULL ? key : "a", floor != NULL ? floor : "tile", view, after, width, height);
	return print_all ();
}
