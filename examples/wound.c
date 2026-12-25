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
 *   wound --film FILE.mp4 --case a   one case as a film (a to e; f1 to f4: four floors;
 *                                    as to es: from near by and shorter; g: a man who
 *                                    sinks down, h: he goes on and drips, i: the spatter
 *                                    against a wall, j: a hand on the wound, k: a body
 *                                    that is dragged)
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
#define SLOWED     "250"          /* times, around the hit */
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
	  { 0.95f, 0.05f, -0.66f }, { 0.0f, -0.16f, 0.03f }, { 2.6f, 1.25f, -1.9f }, { 0.0f, 0.86f, -0.15f }, 25.0f },
	{ "b", "Thigh, the large artery; denim trousers", "shirt", "shirt", "upper_leg.L", "lower_leg.L", 0.42f, { 0.0f, 0.0f, -0.0145f },
	  { 1.15f, 0.22f, -0.55f }, { 0.0f, -0.16f, 0.0f }, { 2.7f, 1.2f, -1.5f }, { 0.0f, 0.66f, -0.05f }, 0.0f },
	{ "c", "Shoulder; waxed jacket over a jumper of wool", "jacket", "jacket", "clavicle.L", "upper_arm.L", 1.0f, { 0.0f, -0.03f, 0.018f },
	  { 1.0f, -0.05f, -0.80f }, { 0.0f, -0.22f, -0.02f }, { 2.6f, 1.25f, -1.9f }, { 0.0f, 0.86f, -0.15f }, 10.0f },
	{ "d", "Chest; a vest of aramid cloth over the shirt", "vest", "vest", "spine", "chest", 1.0f, { 0.0f, 0.06f, -0.06f },
	  { 0.95f, 0.10f, 0.35f }, { 0.0f, -0.05f, 0.0f }, { 2.6f, 1.35f, -1.2f }, { 0.0f, 0.90f, 0.0f }, 0.0f },
	{ "e", "A graze at the forearm; bare skin", "shirt", "shirt", "lower_arm.L", "hand.L", 0.40f, { 0.0f, 0.0060f, 0.0335f },
	  { 0.42f, 0.10f, -0.50f }, { 0.0f, -0.04f, 0.0f }, { 2.4f, 1.15f, -1.9f }, { 0.0f, 0.86f, -0.15f }, 0.0f },
};

/* What a film shows besides the five shots. */
typedef enum { ACT_NONE, ACT_FALL, ACT_TRAIL, ACT_HAND, ACT_DRAG, ACT_SPATTER } Act;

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
	GArray                 *ticks;      /* Tick: drops that landed */
	gfloat                  ear[3];
	Act                     act;
	gfloat                  walked;     /* m along +x since the hit */
	gboolean                walks;
	gboolean                dragged;
	gboolean                pulled;
	gfloat                  hips[3];
	guint                   n_landed;   /* since he goes */
	gdouble                 landed;     /* m3 */
	gdouble                 widest;     /* m: stains of those drops, by lrg_blood_get_stain() */
	gdouble                 narrowest;
} Scene;

/* A drop that landed since the last picture. */
typedef struct
{
	gdouble volume;
	gdouble speed;
	gfloat  at[3];
} Tick;

/* ==========================================================================
 * The scene
 * ========================================================================== */

static void
on_landed (LrgWoundLevelComponent *rules,
           gdouble                 x,
           gdouble                 y,
           gdouble                 z,
           gdouble                 volume,
           gdouble                 speed,
           Scene                  *scene)
{
	Tick tick = { volume, speed, { (gfloat) x, (gfloat) y, (gfloat) z } };

	g_array_append_val (scene->ticks, tick);
	if (scene->walks)
	{
		gdouble width;
		gdouble length;

		lrg_blood_get_stain (volume, speed, 0.5 * G_PI, &width, &length);
		scene->narrowest = scene->n_landed == 0 ? width : MIN (scene->narrowest, width);
		scene->widest = MAX (scene->widest, width);
		scene->landed += volume;
		scene->n_landed++;
	}
}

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

	{
		const Act act = scene->act;

		memset (scene, 0, sizeof *scene);
		scene->act = act;
	}
	scene->which = which;
	scene->world = lrg_world3d_new ();
	scene->level = lrg_level_load_world3d (path, scene->world, error);
	if (scene->level == NULL)
		return FALSE;
	scene->rules = LRG_WOUND_LEVEL_COMPONENT (lrg_entity3d_get_component (lrg_world3d_find_by_name (scene->world, "What happens"),
	                                                                     LRG_TYPE_WOUND_LEVEL_COMPONENT));
	scene->ticks = g_array_new (FALSE, FALSE, sizeof (Tick));
	g_signal_connect (scene->rules, "landed", G_CALLBACK (on_landed), scene);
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
	if (scene->act == ACT_FALL || scene->act == ACT_DRAG)
		g_object_set (scene->wounds, "falls", TRUE, NULL);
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
	g_clear_pointer (&scene->ticks, g_array_unref);
}

/* The person walks along +x while they bleed: the floor gets a trail of drops. */
static void
walk_on (Scene   *scene,
         gdouble  seconds)
{
	const gfloat step = (gfloat) (0.9 * seconds);
	gfloat       at[3];

	lrg_entity3d_get_position (scene->who, at);
	at[0] += step;
	scene->walked += step;
	lrg_entity3d_set_position (scene->who, at);
}

/* Somebody takes them by the hands and pulls them over the tiles, the way their head lies. */
static void
drag_on (Scene   *scene,
         gdouble  seconds)
{
	LrgRagdoll       *body = lrg_person_component_get_ragdoll (scene->person);
	LrgDynamicsWorld *physics = lrg_world3d_get_physics (scene->world);
	gfloat            hips[3];
	gfloat            head[3];
	gfloat            way[3];
	gfloat            length;
	gfloat            pull;
	guint             i;

	if (body == NULL || physics == NULL || !lrg_person_component_get_bone_position (scene->person, "hips", hips)
	    || !lrg_person_component_get_bone_position (scene->person, "head", head))
		return;
	length = MAX (hypotf (head[0] - hips[0], head[2] - hips[2]), 0.01f);
	/* half a metre a second, with not more than 300 N a hand */
	pull = scene->pulled ? 300.0f * CLAMP (4.0f * (0.5f - hypotf (hips[0] - scene->hips[0], hips[2] - scene->hips[2]) / (gfloat) seconds), 0.0f, 1.0f) : 0.0f;
	memcpy (scene->hips, hips, sizeof scene->hips);
	scene->pulled = TRUE;
	pull *= (gfloat) seconds;
	way[0] = pull * (head[0] - hips[0]) / length;
	way[1] = 0.25f * pull;
	way[2] = pull * (head[2] - hips[2]) / length;
	for (i = 0; i < lrg_ragdoll_get_part_count (body); i++)
	{
		LrgBone     *bone = lrg_skeleton_get_bone (lrg_ragdoll_get_skeleton (body), lrg_ragdoll_get_part_bone (body, i));
		const gchar *name = bone != NULL ? lrg_bone_get_name (bone) : NULL;

		if (name != NULL && g_str_has_prefix (name, "hand"))
			(void) lrg_dynamics_world_apply_impulse (physics, lrg_ragdoll_get_body (body, i), way, NULL, NULL);
	}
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
	if (scene->walks)
		walk_on (scene, seconds);
	else if (scene->dragged)
		drag_on (scene, seconds);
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
      const gchar *pace,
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
		if (pace != NULL)
			write_line (stage->large, pace, w - 32.0f * unit - MeasureTextEx (stage->large, pace, 40.0f * unit, 0.0f).x, h - 148.0f * unit, 40.0f * unit, white);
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
print_all (const gchar *key)
{
	guint i;

	for (i = 0; i < G_N_ELEMENTS (cases); i++)
	{
		g_autoptr(GError) error = NULL;
		g_autofree gchar *way = NULL;
		Scene             scene;
		guint             k;
		gint64            begin;

		if (key != NULL && !g_str_equal (key, cases[i].key))
			continue;
		if (!open_scene (&scene, &cases[i], "tile", &error))
		{
			g_printerr ("wound: %s\n", error->message);
			return 1;
		}
		fire (&scene);
		advance (&scene, 1.0 / 60.0, 1.0);
		way = tell_way (&scene);
		g_print ("%s) %s\n   %s\n", cases[i].key, cases[i].title, way);
		begin = g_get_monotonic_time ();
		for (k = 1; k <= 1800; k++)
		{
			advance (&scene, 1.0 / 60.0, 20.0);
			if (k == 3 || k == 30 || k == 180 || k == 600 || k == 1800)
			{
				g_autofree gchar *blood = tell_blood (&scene);

				g_print ("   %5.0f s: %s (%.1f ms a step)\n", scene.since, blood, 1e-3 * (gdouble) (g_get_monotonic_time () - begin) / k);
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
				draw (&stage, &scene, camera, which->title, way, blood, NULL, i == 0);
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

/* ==========================================================================
 * The film
 * ========================================================================== */

typedef struct
{
	Stage  *stage;
	FILE   *pipe;
	GArray *sound;          /* gfloat, mono */
	GArray *coming;         /* gfloat: what drops still have to say */
	guint   frames;
	guint   passed;         /* with those that are left out */
	guint   first;          /* only these pictures are made: long films in parts */
	guint   last;
	gint64  start;
} Film;

static gboolean
write_wav (const gchar *path,
           GArray      *sound)
{
	const guint32 bytes = sound->len * 4u;
	FILE         *file = fopen (path, "wb");
	guint32       u;
	guint16       s;

	if (file == NULL)
		return FALSE;
#define U32(v) u = GUINT32_TO_LE (v); fwrite (&u, 4, 1, file)
#define U16(v) s = GUINT16_TO_LE (v); fwrite (&s, 2, 1, file)
	fwrite ("RIFF", 4, 1, file);
	U32 (36u + bytes);
	fwrite ("WAVEfmt ", 8, 1, file);
	U32 (16);
	U16 (3);
	U16 (1);
	U32 (RATE);
	U32 (RATE * 4);
	U16 (4);
	U16 (32);
	fwrite ("data", 4, 1, file);
	U32 (bytes);
	fwrite (sound->data, 4, sound->len, file);
#undef U32
#undef U16
	return fclose (file) == 0;
}

/* A drop that lands pushes the floor with m v^2 / d for some d / v; what that push
 * changes by goes out as sound, F' / (2 pi r c), in pascals. */
static void
add_tick (Film       *film,
          const Tick *tick,
          const gfloat *ear)
{
	const gdouble d = cbrt (6.0 * tick->volume / G_PI);
	const gdouble v = MAX (tick->speed, 0.2);
	const gdouble lasts = 1.6 * d / v;
	const gdouble push = 1060.0 * tick->volume * v / lasts * 2.0;
	const guint   n = (guint) (lasts * RATE) + 1u;
	gdouble       far = 0.0;
	guint         late;
	guint         i;

	for (i = 0; i < 3; i++)
		far += (tick->at[i] - ear[i]) * (tick->at[i] - ear[i]);
	far = MAX (sqrt (far), 0.3);
	late = (guint) (far / 343.0 * RATE) + (guint) g_random_int_range (0, RATE / 60);
	if (film->coming->len < late + n + 1u)
		g_array_set_size (film->coming, late + n + 1u);
	for (i = 0; i <= n; i++)
	{
		/* it comes up in a fifth of the time and goes slowly */
		const gdouble t = (gdouble) i / n;
		const gdouble slope = t < 0.2 ? 0.5 * G_PI / 0.2 * sin (G_PI * t / 0.2) : -0.5 * G_PI / 0.8 * sin (G_PI * (t - 0.2) / 0.8);

		g_array_index (film->coming, gfloat, late + i) += (gfloat) (push * slope / lasts / (2.0 * G_PI * far * 343.0));
	}
}

/* A sixtieth of a second of the film has passed; the level went on by @seconds.  Sound
 * is heard while both are the same, and blood goes at the speed of life. */
static void
keep_frame (Film    *film,
            Scene   *scene,
            gdouble  seconds)
{
	const guint   n = RATE / 60;
	const guint   samples = (guint) floor (seconds * RATE + 0.5);
	const gboolean heard_now = seconds > 0.9 / 60.0;
	gfloat        heard[RATE / 60];
	const gdouble gain = 1.0 / (20e-6 * pow (10.0, FULL_SCALE / 20.0));
	guint         i;

	memset (heard, 0, sizeof heard);
	if (samples > 0)
		lrg_audio_effect_process (LRG_AUDIO_EFFECT (scene->field), heard, MIN (samples, n), 1, RATE);
	for (i = 0; heard_now && scene->times < 1.5 && i < scene->ticks->len; i++)
		add_tick (film, &g_array_index (scene->ticks, Tick, i), scene->ear);
	g_array_set_size (scene->ticks, 0);
	for (i = 0; i < n; i++)
	{
		gfloat v = heard_now ? (gfloat) (heard[i] * gain) : 0.0f;

		if (heard_now && i < film->coming->len)
			v += (gfloat) (g_array_index (film->coming, gfloat, i) * gain);
		/* what is louder than full scale bends over */
		v = v > 0.6f || v < -0.6f ? (v > 0.0f ? 1.0f : -1.0f) * (0.6f + 0.4f * tanhf ((fabsf (v) - 0.6f) / 0.4f)) : v;
		g_array_append_val (film->sound, v);
	}
	g_array_remove_range (film->coming, 0, MIN (n, film->coming->len));
	if (film->pipe != NULL)
	{
		Image image = take (film->stage);

		(void) fwrite (image.data, 4, (gsize) image.width * (gsize) image.height, film->pipe);
		UnloadImage (image);
	}
	grl_window_end_drawing (film->stage->window);
	film->frames++;
}

/* 9 mm full metal jacket with a round nose along +x, of the size it has */
static LrgMeshData *
make_bullet (void)
{
	LrgMeshData  *mesh = lrg_mesh_data_new ();
	const guint   around = 24;
	const guint   along = 14;
	const gdouble r = 0.0045;
	const gdouble length = 0.0155;
	const gdouble nose = 0.0095;
	guint         i;
	guint         k;

	for (i = 0; i <= along; i++)
	{
		const gdouble t = i < 2 ? 0.0 : (gdouble) (i - 2) / (along - 2);
		const gdouble x = i < 2 ? length : nose * (1.0 - sin (0.5 * G_PI * t));
		const gdouble rr = i == 0 ? 0.0 : r * cos (0.5 * G_PI * t);

		for (k = 0; k <= around; k++)
		{
			const gdouble a = 2.0 * G_PI * k / around;

			(void) lrg_mesh_data_add_vertex (mesh, (gfloat) -x, (gfloat) (rr * cos (a)), (gfloat) (rr * sin (a)));
		}
	}
	for (i = 0; i < along; i++)
		for (k = 0; k < around; k++)
		{
			const guint a = i * (around + 1u) + k;

			lrg_mesh_data_add_triangle (mesh, a, a + 1u, a + around + 1u);
			lrg_mesh_data_add_triangle (mesh, a + 1u, a + around + 2u, a + around + 1u);
		}
	lrg_mesh_data_compute_normals (mesh, 180.0f);
	return mesh;
}

/* Shows the bullet with its nose at @at, on its way; NULL takes it away. */
static void
show_bullet (Scene        *scene,
             const gfloat *at)
{
	if (scene->bullet == NULL && at != NULL)
	{
		g_autoptr(LrgMeshData)              mesh = make_bullet ();
		g_autoptr(LrgMeshRendererComponent) looks = lrg_mesh_renderer_component_new_mesh_data (mesh);
		g_autoptr(LrgMaterial)              copper = lrg_material_new ();
		const gfloat                        yaw = -atan2f (scene->way[2], scene->way[0]);
		const gfloat                        q[4] = { 0.0f, sinf (0.5f * yaw), 0.0f, cosf (0.5f * yaw) };

		lrg_material_set_base_color (copper, 0.72f, 0.43f, 0.24f, 1.0f);
		lrg_material_set_metallic (copper, 1.0f);
		lrg_material_set_roughness (copper, 0.35f);
		lrg_material_set_double_sided (copper, TRUE);
		lrg_mesh_renderer_component_set_material (looks, G_OBJECT (copper));
		scene->bullet = lrg_entity3d_new_with_name ("Flying bullet");
		lrg_entity3d_add_component (scene->bullet, LRG_COMPONENT (looks));
		lrg_entity3d_set_rotation (scene->bullet, q);
	}
	if (scene->bullet == NULL)
		return;
	if (at != NULL)
	{
		lrg_entity3d_set_position (scene->bullet, at);
		if (lrg_entity3d_get_world (scene->bullet) == NULL)
			lrg_world3d_add_entity (scene->world, scene->bullet);
	}
	else if (lrg_entity3d_get_world (scene->bullet) != NULL)
		(void) lrg_world3d_remove_entity (scene->world, scene->bullet);
}

static gdouble
smooth (gdouble t)
{
	t = CLAMP (t, 0.0, 1.0);
	return t * t * (3.0 - 2.0 * t);
}

/* One picture of the film. */
static void
shoot_frame (Film        *film,
             Scene       *scene,
             LrgCamera3D *camera,
             gdouble      seconds,
             gdouble      times,
             const gchar *pace,
             const gchar *how,
             gboolean     cut)
{
	g_autofree gchar *way = NULL;
	g_autofree gchar *blood = NULL;
	g_autofree gchar *clock = NULL;
	guint             k;
	gfloat            eye[3];

	if (film->passed++ < film->first || film->passed > film->last)
	{
		g_array_set_size (scene->ticks, 0);
		return;
	}
	way = scene->hit ? tell_way (scene) : g_strdup_printf ("9 mm, %.0f m/s", SPEED);
	blood = how != NULL ? g_strdup (how) : scene->hit ? tell_blood (scene) : g_strdup ("");
	{
		g_autoptr(GrlVector3) at = lrg_camera3d_get_position (camera);

		eye[0] = at->x;
		eye[1] = at->y;
		eye[2] = at->z;
	}
	for (k = 0; k < 3; k++)
		scene->ear[k] = eye[k];
	lrg_air_sound_bus_set_listener (lrg_air_sound_bus_get (scene->world), eye);
	lrg_air_free_field_set_listener (scene->field, eye);
	if (scene->hit && scene->since >= 3600.0)
		clock = g_strdup_printf ("%.0f h %02.0f min   %s", floor (scene->since / 3600.0), floor (fmod (scene->since, 3600.0) / 60.0), pace);
	else if (scene->hit && scene->since >= 1.0)
		clock = g_strdup_printf ("%.0f:%02.0f   %s", floor (scene->since / 60.0), floor (fmod (scene->since, 60.0)), pace);
	else
		clock = g_strdup (pace);
	draw (film->stage, scene, camera, scene->which->title, way, blood, clock, cut);
	keep_frame (film, scene, seconds);
	(void) times;
}

/* Down on the floor below what drips. */
static LrgCamera3D *
look_down (Scene *scene)
{
	LrgCamera3D *camera = lrg_camera3d_new ();
	const gfloat z = scene->aim[2] < -0.15f ? scene->aim[2] - 0.05f : scene->aim[2];

	lrg_camera3d_set_position_xyz (camera, scene->aim[0] + 0.85f, 0.62f, z - 0.55f);
	lrg_camera3d_set_target_xyz (camera, scene->aim[0] + 0.04f, 0.0f, z);
	lrg_camera3d_set_fovy (camera, 36.0f);
	return camera;
}

/* On the man, wherever he is now: @near 0 from some metres, 1 close. */
static LrgCamera3D *
look_at_him (Scene   *scene,
             gdouble  near_by)
{
	LrgCamera3D *camera = lrg_camera3d_new ();
	const gfloat t = (gfloat) CLAMP (near_by, 0.0, 1.0);
	gfloat       at[3] = { 0.0f, 0.9f, 0.0f };

	if (!lrg_person_component_get_bone_position (scene->person, "hips", at))
		(void) lrg_entity3d_get_position (scene->who, at);
	/* a little above the hips, from the front and the person's left */
	lrg_camera3d_set_position_xyz (camera, at[0] + 2.6f - 1.3f * t, 1.70f - 0.75f * t, at[2] - 1.5f + 0.7f * t);
	lrg_camera3d_set_target_xyz (camera, at[0], MIN (at[1] + 0.25f, 1.1f), at[2]);
	lrg_camera3d_set_fovy (camera, 36.0f);
	return camera;
}

/* The man sinks down where he was hit, and the pool gathers where he lies. */
static gboolean
play_fall (Film        *film,
           const Case  *which,
           GError     **error)
{
	static const struct { guint frames; gdouble times; gdouble near_by; const gchar *how; } parts[] = {
		{ 150, 1.0, 0.0, "Worked out: the blood. Animated: how he gives way at the hit" },
		{ 300, 12.0, 0.0, "Worked out: the blood, and how he sinks as his strength goes" },
		{ 240, 12.0, 0.6, "Worked out: that his legs still hold some of his weight on the way down" },
		{ 330, 60.0, 0.0, "Worked out: where the pool gathers, which is where he lies" },
		{ 240, 900.0, 0.0, "Worked out: the pool, which dries from its rim, turns brown and cracks" }
	};
	Scene scene;
	guint i;
	guint k;

	scene.act = ACT_FALL;
	if (!open_scene (&scene, which, "tile", error))
		return FALSE;
	find_aim (&scene);
	fire (&scene);
	for (i = 0; i < G_N_ELEMENTS (parts); i++)
		for (k = 0; k < parts[i].frames; k++)
		{
			g_autoptr(LrgCamera3D) camera = look_at_him (&scene, parts[i].near_by);
			g_autofree gchar      *pace = parts[i].times > 1.0 ? g_strdup_printf ("%.0f times as fast", parts[i].times) : g_strdup ("real speed");

			advance (&scene, 1.0 / 60.0, parts[i].times);
			if (film->passed >= film->last)
				break;
			{
				/* how much and in what time is of this run */
				LrgBleeding      *bleeding = lrg_wound_component_get_bleeding (scene.wounds);
				const gdouble     share = lrg_bleeding_get_loss (bleeding);
				const gdouble     left = 1e3 * lrg_bleeding_get_volume (bleeding);
				const gdouble     had = left / MAX (1.0 - share, 0.01);
				g_autofree gchar *how = g_strdup_printf ("%s.  %.1f of %.1f l lost, strength %.0f %%", parts[i].how, had - left, had, 100.0 * lrg_bleeding_get_strength (bleeding));

				shoot_frame (film, &scene, camera, 1.0 / 60.0, parts[i].times, pace, how, k == 0);
			}
		}
	close_scene (&scene);
	return TRUE;
}

/* Lets blood run on unseen, @seconds of it. */
static void
run_ahead (Scene   *scene,
           gdouble  seconds)
{
	const gdouble until = scene->since + seconds;

	while (!scene->hit || scene->since < until)
		advance (scene, 1.0 / 60.0, scene->hit ? 10.0 : 1.0);
	g_array_set_size (scene->ticks, 0);
}

/* A wound of muscle, the sleeve full, and he goes on: single drops, at the speed of life,
 * or each metre would get the blood of six. */
static gboolean
play_trail (Film        *film,
            const Case  *which,
            GError     **error)
{
	Scene scene;
	guint k;

	scene.act = ACT_TRAIL;
	if (!open_scene (&scene, which, "tile", error))
		return FALSE;
	find_aim (&scene);
	fire (&scene);
	run_ahead (&scene, 180.0);
	scene.walks = TRUE;
	for (k = 0; k < 480; k++)
	{
		g_autoptr(LrgCamera3D) camera = lrg_camera3d_new ();
		g_autofree gchar      *how = NULL;
		gfloat                 at[3];

		/* five metres, and then a look at the tiles he came over */
		if (k == 330)
			scene.walks = FALSE;
		lrg_entity3d_get_position (scene.who, at);
		if (k < 330)
		{
			lrg_camera3d_set_position_xyz (camera, at[0] - 1.1f, 0.85f, scene.aim[2] - 1.9f);
			lrg_camera3d_set_target_xyz (camera, at[0] - 0.7f, 0.0f, scene.aim[2] - 0.1f);
		}
		else
		{
			const gfloat x = at[0] - 1.0f - 0.9f * (gfloat) (k - 330) / 60.0f;

			lrg_camera3d_set_position_xyz (camera, x, 0.75f, scene.aim[2] - 0.75f);
			lrg_camera3d_set_target_xyz (camera, x, 0.0f, scene.aim[2]);
		}
		lrg_camera3d_set_fovy (camera, 36.0f);
		advance (&scene, 1.0 / 60.0, 1.0);
		if (film->passed >= film->last)
			break;
		if (scene.n_landed > 0)
			how = g_strdup_printf ("Worked out: drops on the way so far: %u, of %.0f ul, their stains %.0f to %.0f mm wide; a tile has 200 mm", scene.n_landed,
			                       1e9 * scene.landed / scene.n_landed, 1e3 * scene.narrowest, 1e3 * scene.widest);
		else
			how = g_strdup ("Worked out: the drops that fall while he goes; a tile has 200 mm");
		shoot_frame (film, &scene, camera, 1.0 / 60.0, 1.0, "real speed", how, k == 0 || k == 330);
	}
	close_scene (&scene);
	return TRUE;
}

/* A hand goes to the wound, holds it, and leaves a print on the sleeve. */
static gboolean
play_hand (Film        *film,
           const Case  *which,
           GError     **error)
{
	Scene scene;
	guint k;

	scene.act = ACT_HAND;
	if (!open_scene (&scene, which, "tile", error))
		return FALSE;
	find_aim (&scene);
	fire (&scene);
	run_ahead (&scene, 60.0);
	for (k = 0; k < 540; k++)
	{
		g_autoptr(LrgCamera3D) camera = lrg_camera3d_new ();
		const gdouble          times = k >= 150 && k < 300 ? 6.0 : 1.0;
		g_autofree gchar      *how = NULL;
		g_autofree gchar      *pace = times > 1.0 ? g_strdup_printf ("%.0f times as fast", times) : g_strdup ("real speed");
		LrgBleedingFlow        flow;

		if (k == 60)
			(void) lrg_wound_component_hold (scene.wounds, "hand.R", 0, 9000.0);
		if (k == 300)
		{
			/* with a cut to the wall, which he faces now: its face is at x = -2.5 */
			const gfloat at[3] = { -2.02f, 0.0f, 0.0f };
			const gfloat round[4] = { 0.0f, 1.0f, 0.0f, 0.0f };

			lrg_entity3d_set_position (scene.who, at);
			lrg_entity3d_set_rotation (scene.who, round);
		}
		if (k == 330)
		{
			const gfloat wall[3] = { -2.475f, 1.36f, -0.20f };
			const gfloat into[3] = { -1.0f, 0.0f, 0.0f };

			(void) lrg_wound_component_hold (scene.wounds, "hand.R", -1, 0.0);
			(void) lrg_person_component_lay_hand (scene.person, "hand.R", wall, into, 0.8f);
		}
		if (k == 420)
			(void) lrg_person_component_reach (scene.person, "hand.R", NULL, 0.8f);
		if (k < 300)
		{
			lrg_camera3d_set_position_xyz (camera, scene.aim[0] + 0.95f, scene.aim[1] + 0.12f, scene.aim[2] - 0.55f);
			lrg_camera3d_set_target_xyz (camera, scene.aim[0], scene.aim[1] - 0.02f, scene.aim[2] + 0.10f);
		}
		else
		{
			/* and nearer, when the hand is gone */
			const gboolean near_by = k >= 460;

			lrg_camera3d_set_position_xyz (camera, near_by ? -1.70f : -1.45f, near_by ? 1.40f : 1.50f, near_by ? -0.75f : -1.05f);
			lrg_camera3d_set_target_xyz (camera, near_by ? -2.50f : -2.45f, near_by ? 1.33f : 1.28f, near_by ? -0.24f : -0.12f);
		}
		lrg_camera3d_set_fovy (camera, 36.0f);
		advance (&scene, 1.0 / 60.0, times);
		if (film->passed >= film->last)
			break;
		(void) lrg_bleeding_get_flow (lrg_wound_component_get_bleeding (scene.wounds), 0, &flow);
		how = g_strdup_printf (k < 300 ? "Worked out: how a palm holds the blood back; now %.1f ml/min come out" : "Worked out: the print of that hand on the wall.  Put in: that he stands there; %.1f ml/min", 6e7 * flow.rate);
		shoot_frame (film, &scene, camera, 1.0 / 60.0, times, pace, how, k == 0 || k == 300 || k == 460);
	}
	close_scene (&scene);
	return TRUE;
}

/* He has no strength left, and somebody pulls him over the tiles. */
static gboolean
play_drag (Film        *film,
           const Case  *which,
           GError     **error)
{
	Scene scene;
	guint k;

	scene.act = ACT_DRAG;
	if (!open_scene (&scene, which, "tile", error))
		return FALSE;
	find_aim (&scene);
	fire (&scene);
	run_ahead (&scene, 90.0);
	for (k = 0; k < 420; k++)
	{
		g_autoptr(LrgCamera3D) camera = lrg_camera3d_new ();
		gfloat                 at[3];

		scene.dragged = k >= 60 && k < 330;
		if (!lrg_person_component_get_bone_position (scene.person, "hips", at))
			lrg_entity3d_get_position (scene.who, at);
		lrg_camera3d_set_position_xyz (camera, at[0] + 1.9f, 1.55f, at[2] - 1.9f);
		lrg_camera3d_set_target_xyz (camera, at[0] + 0.5f, 0.0f, at[2]);
		lrg_camera3d_set_fovy (camera, 40.0f);
		advance (&scene, 1.0 / 60.0, 1.0);
		if (film->passed >= film->last)
			break;
		shoot_frame (film, &scene, camera, 1.0 / 60.0, 1.0, "real speed", "Worked out: what a body smears that is pulled over the tiles. Put in: that somebody pulls at the hands", k == 0);
	}
	close_scene (&scene);
	return TRUE;
}

/* The wall behind him, slowly: what little comes out forward and back. */
static gboolean
play_spatter (Film        *film,
              const Case  *which,
              GError     **error)
{
	Scene scene;
	guint k;

	scene.act = ACT_SPATTER;
	if (!open_scene (&scene, which, "tile", error))
		return FALSE;
	find_aim (&scene);
	for (k = 0; k < 420; k++)
	{
		g_autoptr(LrgCamera3D) camera = lrg_camera3d_new ();
		const gdouble          tick = k < 330 ? 1.0 / 60.0 / g_ascii_strtod (SLOWED, NULL) : 1.0 / 60.0;

		/* the man and the wall behind him: what flies on, and what comes back */
		lrg_camera3d_set_position_xyz (camera, 0.80f, 1.47f, scene.aim[2] - 1.05f);
		lrg_camera3d_set_target_xyz (camera, -0.75f, 1.31f, scene.aim[2] + 0.05f);
		lrg_camera3d_set_fovy (camera, 30.0f);
		if (k == 45)
			fire (&scene);
		advance (&scene, tick, 1.0);
		if (film->passed >= film->last)
			break;
		shoot_frame (film, &scene, camera, tick, 1.0, k < 330 ? "slowed " SLOWED " times" : "real speed",
		             "Worked out: the drops that fly, by the numbers of Comiskey, Yarin and Attinger 2017: few, fine, and not far", k == 0);
	}
	close_scene (&scene);
	return TRUE;
}

static gboolean
play_case (Film        *film,
           const Case  *which,
           const gchar *floor,
           gboolean     short_one,
           gboolean     near_only,
           GError     **error)
{
	/* seconds of film, how fast, where from: 0 far, 1 near, 2 the floor */
	typedef struct { guint frames; gdouble times; guint view; } Part;
	static const Part later[] = {
		{ 540, 1.0, 1 }, { 240, 12.0, 1 }, { 240, 12.0, 2 }, { 180, 30.0, 0 }, { 210, 60.0, 1 }, { 210, 60.0, 2 }, { 210, 1200.0, 1 }, { 210, 1200.0, 2 }, { 120, 1200.0, 0 }
	};
	static const Part brief[] = {
		{ 120, 1.0, 1 }, { 300, 25.0, 2 }, { 240, 60.0, 2 }, { 150, 1500.0, 2 }
	};
	static const Part close_by[] = {
		{ 180, 1.0, 1 }, { 240, 30.0, 1 }, { 180, 300.0, 1 }, { 150, 300.0, 0 }
	};
	Scene   scene;
	guint   i;
	guint   k;
	gdouble flown = 0.0;
	const Part *parts = near_only ? close_by : short_one ? brief : later;
	const guint n_parts = near_only ? G_N_ELEMENTS (close_by) : short_one ? G_N_ELEMENTS (brief) : G_N_ELEMENTS (later);

	scene.act = ACT_NONE;
	if (!open_scene (&scene, which, floor, error))
		return FALSE;
	if (!short_one)
	{
		/* from some metres, at the speed it has */
		for (k = 0; k < (near_only ? 0u : 270u); k++)
		{
			g_autoptr(LrgCamera3D) camera = NULL;

			if (k == 75)
				fire (&scene);
			else if (k == 0)
				find_aim (&scene);
			advance (&scene, 1.0 / 60.0, 1.0);
			camera = look (&scene, 0.0);
			shoot_frame (film, &scene, camera, 1.0 / 60.0, 1.0, "real speed",
			             "Animated: how the body gives way. Left out: that anybody falls. Worked out: all else.  Sound: 90 dB is full scale, the shot bends over", k == 0);
		}
		if (!near_only)
		{
			close_scene (&scene);
			if (!open_scene (&scene, which, floor, error))
				return FALSE;
		}
		/* the moment, slowed */
		find_aim (&scene);
		for (k = 0; k < 170; k++)
		{
			const gdouble          tick = 1.0 / 60.0 / g_ascii_strtod (SLOWED, NULL);
			g_autoptr(LrgCamera3D) camera = look (&scene, 1.0);
			gfloat                 nose[3];
			guint                  j;

			flown = ((gdouble) k - 50.0) * tick;
			if (k == 50)
				fire (&scene);
			for (j = 0; j < 3; j++)
				nose[j] = flown < 0.0 ? scene.aim[j] + (gfloat) (flown * SPEED) * scene.way[j]
				          : scene.track.exit[j] + (gfloat) ((flown - scene.track.depth / SPEED) * scene.track.speed_out) * scene.way[j];
			show_bullet (&scene, flown < 0.0 || (scene.track.speed_out > 0.0 && flown > scene.track.depth / SPEED) ? nose : NULL);
			advance (&scene, tick, 1.0);
			shoot_frame (film, &scene, camera, tick, 1.0, "slowed " SLOWED " times", NULL, k == 0);
		}
		show_bullet (&scene, NULL);
	}
	else
	{
		fire (&scene);
		for (k = 0; k < 6; k++)
			advance (&scene, 1.0 / 60.0, 1.0);
	}
	for (i = 0; i < n_parts; i++)
	{
		const guint      frames = parts[i].frames;
		const gdouble    times = parts[i].times;
		const guint      view = parts[i].view;
		g_autofree gchar *pace = times > 1.0 ? g_strdup_printf ("%.0f times as fast", times) : g_strdup ("real speed");

		/* where nothing bleeds nothing more happens */
		if (i > 0 && scene.track.outcome == LRG_WOUND_OUTCOME_STOPPED)
			break;
		for (k = 0; k < frames; k++)
		{
			g_autoptr(LrgCamera3D) camera = view == 2 ? look_down (&scene) : look (&scene, view == 1 ? 1.0 : 0.0);
			/* it does not change its speed all at once */
			const gdouble          before = i > 0 ? parts[i - 1].times : 1.0;
			const gdouble          now = before * pow (times / before, smooth ((gdouble) k / 40.0));

			advance (&scene, 1.0 / 60.0, now);
			if (film->passed >= film->last)
				break;
			shoot_frame (film, &scene, camera, 1.0 / 60.0, now, pace, NULL, film->frames == 0 || (k == 0 && (i == 0 || view != parts[i - 1].view)));
		}
	}
	close_scene (&scene);
	return TRUE;
}

static int
make_film (const gchar *path,
           const gchar *key,
           gint         first,
           gint         last,
           gint         width,
           gint         height)
{
	static const gchar *const floors[4] = { "tile", "wood", "carpet", "soil" };
	g_autoptr(GError)  error = NULL;
	g_autofree gchar  *silent = g_strconcat (path, ".pictures.mp4", NULL);
	g_autofree gchar  *heard = g_strconcat (path, ".wav", NULL);
	g_autofree gchar  *quoted = g_shell_quote (silent);
	g_autofree gchar  *command = NULL;
	const gchar       *join[] = { "ffmpeg", "-loglevel", "error", "-y", "-i", silent, "-i", heard, "-c:v", "copy", "-c:a", "aac", "-b:a", "192k",
	                              "-movflags", "+faststart", path, NULL };
	const gboolean     all_floors = strlen (key) == 2 && key[0] == 'f' && key[1] >= '1' && key[1] <= '4';
	const gboolean     fall = g_str_equal (key, "g");
	const gboolean     trail = g_str_equal (key, "h");
	const gboolean     spatter = g_str_equal (key, "i");
	const gboolean     hand = g_str_equal (key, "j");
	const gboolean     drag = g_str_equal (key, "k");
	const gboolean     near_only = strlen (key) == 2 && key[1] == 's';
	const gchar        one[2] = { key[0], '\0' };
	const Case        *which = find_case (fall || drag ? "b" : all_floors || trail || spatter || hand ? "a" : near_only ? one : key);
	gint               status = 1;
	Stage              stage;
	Film               film;
	gboolean           good;

	if (which == NULL || !open_stage (&stage, width, height))
	{
		g_printerr ("wound: no such case, or no window\n");
		return 1;
	}
	command = g_strdup_printf ("ffmpeg -loglevel error -y -f rawvideo -pix_fmt rgba -s %dx%d -r 60 -i - -vf vflip "
	                           "-c:v libx264 -preset veryfast -crf 23 -pix_fmt yuv420p %s", width, height, quoted);
	memset (&film, 0, sizeof film);
	film.stage = &stage;
	film.first = (guint) MAX (first, 0);
	film.last = last > 0 ? (guint) last : G_MAXUINT;
	film.start = g_get_monotonic_time ();
	film.sound = g_array_new (FALSE, FALSE, sizeof (gfloat));
	film.coming = g_array_new (FALSE, TRUE, sizeof (gfloat));
	film.pipe = popen (command, "w");
	good = fall ? play_fall (&film, which, &error)
	       : trail ? play_trail (&film, which, &error)
	       : hand ? play_hand (&film, which, &error)
	       : drag ? play_drag (&film, which, &error)
	       : spatter ? play_spatter (&film, which, &error)
	       : play_case (&film, which, all_floors ? floors[key[1] - '1'] : "tile", all_floors, near_only, &error);
	if (!good)
		g_printerr ("wound: %s\n", error->message);
	if (film.pipe != NULL)
		(void) pclose (film.pipe);
	(void) write_wav (heard, film.sound);
	if (!g_spawn_sync (NULL, (gchar **) join, NULL, G_SPAWN_SEARCH_PATH, NULL, NULL, NULL, NULL, &status, NULL)
	    || !g_spawn_check_wait_status (status, NULL))
		g_printerr ("wound: the pictures are in %s and the sound in %s\n", silent, heard);
	else
	{
		(void) remove (silent);
		(void) remove (heard);
	}
	g_print ("%u pictures in %.0f s\n", film.frames, (gdouble) (g_get_monotonic_time () - film.start) * 1e-6);
	g_array_unref (film.sound);
	g_array_unref (film.coming);
	close_stage (&stage);
	return good ? 0 : 1;
}

int
main (int   argc,
      char *argv[])
{
	g_autoptr(GOptionContext) context = g_option_context_new ("- where a bullet hits decides what follows");
	g_autoptr(GError)         error = NULL;
	g_autofree gchar         *picture = NULL;
	g_autofree gchar         *film = NULL;
	g_autofree gchar         *key = NULL;
	g_autofree gchar         *floor = NULL;
	g_autofree gchar         *view = NULL;
	g_autofree gchar         *after = NULL;
	gint                      first = 0;
	gint                      last = 0;
	gint                      width = 1280;
	gint                      height = 720;
	gboolean                  license = FALSE;
	const GOptionEntry        entries[] = {
		{ "film", 'f', 0, G_OPTION_ARG_FILENAME, &film, "Write a film with sound of one case (needs ffmpeg)", "FILE" },
		{ "from", 0, 0, G_OPTION_ARG_INT, &first, "First picture of a film that is made in parts", "N" },
		{ "until", 0, 0, G_OPTION_ARG_INT, &last, "And the one after its last", "N" },
		{ "picture", 'o', 0, G_OPTION_ARG_FILENAME, &picture, "Write pictures", "FILE" },
		{ "case", 'c', 0, G_OPTION_ARG_STRING, &key, "Which shot: a to e; for a film also as to es (shorter), f1 to f4 (four floors), g to k (default: a)", "KEY" },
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
	if (film != NULL)
		return make_film (film, key != NULL ? key : "a", first, last, width, height);
	if (picture != NULL)
		return make_pictures (picture, key != NULL ? key : "a", floor != NULL ? floor : "tile", view, after, width, height);
	return print_all (key);
}
