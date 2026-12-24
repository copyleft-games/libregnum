/* photoreal-game.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * A small third-person game with photoreal rendering, live cutscenes and a
 * sculpture you carve while you play.
 *
 * Everything you see is a file in examples/data/photoreal-game: the level
 * names shapes, textures, grass, a sky and "render_quality: photoreal", and
 * the engine makes them while it loads.  This program is an ordinary game
 * loop: read the controls, update the cutscene director, step the world,
 * draw it.  There is no editor, no studio mode and no step before it.
 *
 * Walk to the red car, get in and drive to the yard.  At the gate a trigger
 * of the level starts the cutscene, in that frame and with the car and the
 * driver as they are: rain, traffic, the sign in the wind and the boxes the
 * car knocks over go on.  Then you have the controls back, on foot, and can
 * carve the marble block.
 *
 *   W A S D  walk, drive     mouse  look (left button near the block: carve)
 *   E  get in or out         Z  undo a stroke     Space  skip the cutscene
 *   P  path traced photo of this moment, made while the game goes on
 *   1 .. 6  quality: off, low, medium, high, ultra, photoreal     Esc  quit
 */

#include <libregnum.h>
#include <graylib.h>
#include <raylib.h>
#include <rlgl.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

static const gchar *license_text =
	"photoreal-game - photoreal rendering, cutscenes and sculpting in a game\n"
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

/* --level: lane-dusk.rlevel is the same place in the dark */
static gchar *level_file = NULL;

/* What the player wants in this frame. */
typedef struct
{
	gfloat   ahead;       /* -1 .. 1 */
	gfloat   aside;
	gfloat   look[2];     /* radians */
	gboolean use;
	gboolean photo;
	gboolean undo;
	gboolean carve;
	gfloat   aim[3];      /* where to carve: a point in the world */
} Controls;

/* A car, whose wheels turn with the way it goes. */
typedef struct
{
	LrgEntity3D *entity;
	LrgEntity3D *part[4];
	gfloat       last[3];
	gfloat       way;
} Mover;

typedef struct
{
	LrgWorld3D          *world;
	LrgWorld3DRenderer  *renderer;
	LrgCutsceneDirector *director;
	LrgPathTracer       *tracer;
	LrgSculptComponent  *clay;
	LrgEntity3D         *camera;
	LrgEntity3D         *block;
	LrgEntity3D         *sign;
	LrgEntity3D         *alex;
	LrgPersonComponent  *driver;     /* Alex as a person */
	LrgLandscapeComponent *land;
	Mover                car, van, coupe;
	gboolean             driving;
	gfloat               speed;
	gfloat               yaw, pitch;   /* of the view */
	gfloat               time;
	gboolean             carving;
	gfloat               at_block;     /* seconds the view stays there */
	gchar               *photo_file;   /* of the next photo */
	const gchar         *news;
	gboolean             show_fps;
	gboolean             demo;
	GrlRenderTexture    *picture;    /* of the world, on a screen with more pixels than are drawn */
	gint                 logged;     /* PHOTOREAL_GAME_LOG: a line every two seconds */
} Game;

/* ==========================================================================
 * Small things
 * ========================================================================== */

/* Everything here faces +X at a heading of 0. */
static gfloat
heading_of (LrgEntity3D *entity)
{
	gfloat turn[3];

	lrg_entity3d_get_rotation_euler (entity, turn);
	return turn[1];
}

static void
place (LrgEntity3D  *entity,
       const gfloat *at,
       gfloat        heading)
{
	const gfloat turn[3] = { 0.0f, heading, 0.0f };

	lrg_entity3d_set_position (entity, at);
	lrg_entity3d_set_rotation_euler (entity, turn);
}

/* On the ground there, wherever that is. */
static void
stand (Game   *game,
       gfloat *at)
{
	gfloat ground;

	if (lrg_landscape_component_height_at (game->land, at[0], at[2], &ground))
		at[1] = fabsf (ground) < 0.12f ? 0.0f : ground;   /* the yard, the lane and its camber are level */
}

static gfloat
turn_towards (gfloat from,
              gfloat to,
              gfloat share)
{
	return from + remainderf (to - from, 2.0f * (gfloat) G_PI) * share;
}

static gfloat
distance (const gfloat *a,
          const gfloat *b)
{
	return hypotf (a[0] - b[0], a[2] - b[2]);
}

static void
mover_init (Game                *game,
            Mover               *m,
            const gchar         *name,
            const gchar *const  *parts)
{
	guint i;

	m->entity = lrg_world3d_find_by_name (game->world, name);
	if (m->entity == NULL)
		g_error ("photoreal-game: the level has no \"%s\"", name);
	lrg_entity3d_get_position (m->entity, m->last);
	for (i = 0; i < 4; i++)
		m->part[i] = lrg_entity3d_find_child (m->entity, parts[i], FALSE);
}

/* Wheels follow from the way since the last frame, whoever moved the car:
 * the player, a cutscene, traffic.  People do that by themselves. */
static void
mover_update (Mover *m)
{
	gfloat at[3], way, h = heading_of (m->entity);
	gfloat turn[3] = { 0.0f, 0.0f, 0.0f };
	guint  i;

	lrg_entity3d_get_position (m->entity, at);
	way = (at[0] - m->last[0]) * cosf (h) - (at[2] - m->last[2]) * sinf (h);
	memcpy (m->last, at, sizeof at);
	if (fabsf (way) > 3.0f)
		return;   /* it was put somewhere else */
	m->way += way;
	turn[2] = -m->way / 0.325f;
	for (i = 0; i < 4; i++)
		lrg_entity3d_set_rotation_euler (m->part[i], turn);
}

/* ==========================================================================
 * The player
 * ========================================================================== */

/* The person walks the way between the door and the seat. */
static void
take_seat (Game     *game,
           gboolean  sit)
{
	g_object_set (game->driver, "seat", sit ? "Car/Seat" : NULL, "wheel", "Car/Wheel", "look-at", sit ? NULL : "Sam", NULL);
}

/* Beside the door of the driver, on the left. */
static void
find_door (Game   *game,
           gfloat *out)
{
	const gfloat h = heading_of (game->car.entity);

	lrg_entity3d_get_position (game->car.entity, out);
	out[0] -= 0.38f * cosf (h) + 1.25f * sinf (h);
	out[2] += 0.38f * sinf (h) - 1.25f * cosf (h);
}

static void
get_in_or_out (Game *game)
{
	gfloat a[3], door[3];

	lrg_entity3d_get_position (game->alex, a);
	find_door (game, door);
	if (!game->driving && distance (a, door) > 1.6f)
		return;
	game->driving = !game->driving;
	game->speed = 0.0f;
	take_seat (game, game->driving);
	g_print ("%6.2f s  %s the car\n", (gdouble) game->time, game->driving ? "into" : "out of");
	if (!game->driving)
		place (game->alex, door, heading_of (game->car.entity));
}

static void
drive (Game     *game,
       Controls *in,
       gfloat    delta)
{
	gfloat at[3], h = heading_of (game->car.entity), steering;

	if (!lrg_person_component_is_seated (game->driver))
		return;
	g_object_get (game->driver, "steering", &steering, NULL);
	g_object_set (game->driver, "steering", steering + (in->aside * 75.0f - steering) * MIN (4.0f * delta, 1.0f), NULL);
	game->speed += (in->ahead * 5.5f - game->speed * 0.45f) * delta;
	h -= in->aside * CLAMP (game->speed * 0.16f, -0.9f, 0.9f) * delta;
	lrg_entity3d_get_position (game->car.entity, at);
	at[0] += cosf (h) * game->speed * delta;
	at[2] -= sinf (h) * game->speed * delta;
	stand (game, at);
	place (game->car.entity, at, h);
	place (game->alex, at, h);
	game->yaw = turn_towards (game->yaw, h, MIN (2.5f * delta, 1.0f));
}

static void
walk (Game     *game,
      Controls *in,
      gfloat    delta)
{
	gfloat at[3], dx, dz, c = cosf (game->yaw), s = sinf (game->yaw);

	if (in->ahead == 0.0f && in->aside == 0.0f)
		return;
	dx = c * in->ahead + s * in->aside;
	dz = -s * in->ahead + c * in->aside;
	lrg_entity3d_get_position (game->alex, at);
	at[0] += dx * 1.55f * delta;
	at[2] += dz * 1.55f * delta;
	stand (game, at);
	place (game->alex, at, turn_towards (heading_of (game->alex), atan2f (-dz, dx), MIN (9.0f * delta, 1.0f)));
}

/* A brush at the point under the cursor.  The clay keeps every stroke for
 * undo, and could send it to other players. */
static void
carve (Game     *game,
       Controls *in)
{
	gfloat eye[3], way[3];
	guint  i;

	if (in->undo)
		lrg_sculpt_component_undo (game->clay);
	if (!in->carve)
	{
		if (game->carving)
			lrg_sculpt_component_end_stroke (game->clay);
		game->carving = FALSE;
		return;
	}
	lrg_entity3d_get_position (game->camera, eye);
	for (i = 0; i < 3; i++)
		way[i] = in->aim[i] - eye[i];
	if (game->carving)
		lrg_sculpt_component_continue_stroke (game->clay, eye, way, 1.0f);
	else
		game->carving = lrg_sculpt_component_begin_stroke (game->clay, eye, way, 1.0f);
}

/* Behind the player or the car; at the block when somebody carves.  It goes
 * on during a cutscene, so that the view comes back to where it belongs. */
static void
follow (Game     *game,
        Controls *in,
        gfloat    delta,
        gboolean  jump)
{
	gfloat p[3], eye[3], want[3], target[3], turn[3] = { 0.0f, 0.0f, 0.0f };
	LrgCameraRig *focus = LRG_CAMERA_RIG (lrg_entity3d_get_component (game->camera, LRG_TYPE_FOCUS_RIG));
	gfloat back = game->driving ? 6.2f : 2.9f, high = game->driving ? 1.25f : 1.45f, aside = game->driving ? 0.0f : 0.45f;
	guint  i;

	lrg_entity3d_get_position (game->driving ? game->car.entity : game->alex, p);
	game->at_block = in->carve ? 1.2f : MAX (game->at_block - delta, 0.0f);
	g_object_set (focus, "target", game->at_block > 0.0f ? "Block" : "Alex", "target-y",
	              game->at_block > 0.0f ? 0.55 : 1.4, NULL);
	if (game->at_block > 0.0f)
	{
		gfloat b[3], h = heading_of (game->block);

		lrg_entity3d_get_position (game->block, b);
		want[0] = b[0] + 1.15f * cosf (h + 0.32f);
		want[1] = b[1] + 0.72f;
		want[2] = b[2] - 1.15f * sinf (h + 0.32f);
		target[0] = b[0];
		target[1] = b[1] + 0.50f;
		target[2] = b[2];
	}
	else
	{
		gfloat c = cosf (game->yaw), s = sinf (game->yaw), flat = back * cosf (game->pitch);

		target[0] = p[0] + s * aside + c * 2.0f;
		target[1] = p[1] + high;
		target[2] = p[2] + c * aside - s * 2.0f;
		want[0] = p[0] + s * aside - c * flat;
		want[1] = MAX (p[1] + high + back * sinf (game->pitch), p[1] + 0.3f);
		want[2] = p[2] + c * aside + s * flat;
	}
	lrg_entity3d_get_position (game->camera, eye);
	for (i = 0; i < 3; i++)
		eye[i] += (want[i] - eye[i]) * (jump ? 1.0f : 1.0f - expf (-7.0f * delta));
	/* a camera looks down its -Z */
	turn[0] = atan2f (target[1] - eye[1], hypotf (target[0] - eye[0], target[2] - eye[2]));
	turn[1] = atan2f (eye[0] - target[0], eye[2] - target[2]);
	lrg_entity3d_set_position (game->camera, eye);
	lrg_entity3d_set_rotation_euler (game->camera, turn);
}

/* ==========================================================================
 * The rest of the world
 * ========================================================================== */

static void
run_street (Game   *game,
            gfloat  delta)
{
	Mover                 *traffic[2] = { &game->van, &game->coupe };
	LrgRigidBodyComponent *sign = LRG_RIGID_BODY_COMPONENT (lrg_entity3d_get_component (game->sign, LRG_TYPE_RIGID_BODY_COMPONENT));
	const gfloat           wind[3] = { 9.0f * sinf (game->time * 1.7f) * sinf (game->time * 0.61f), 0.0f, 0.0f };
	guint                  i;

	game->time += delta;
	for (i = 0; i < 2; i++)
	{
		gfloat at[3];

		lrg_entity3d_get_position (traffic[i]->entity, at);
		at[0] -= (9.0f + (gfloat) i) * delta;
		if (at[0] < -140.0f)
			at[0] += 280.0f;   /* behind the trees */
		lrg_entity3d_set_position (traffic[i]->entity, at);
	}
	lrg_rigid_body_component_apply_force (sign, wind);
}

/* What arrival.rseq has to tell the game. */
static void
on_event (LrgCutsceneDirector *director,
          const gchar         *name,
          const gchar         *payload,
          gfloat               time,
          Game                *game)
{
	(void) director;
	(void) payload;
	(void) time;
	if (g_str_equal (name, "step-out"))
	{
		game->driving = FALSE;
		game->speed = 0.0f;
		take_seat (game, FALSE);
	}
}

static void
on_started (LrgCutsceneDirector *director,
            LrgCutscene         *cutscene,
            guint                id,
            Game                *game)
{
	(void) director;
	(void) cutscene;
	(void) id;
	g_print ("%6.2f s  cutscene starts; the car does %.1f m/s\n", (gdouble) game->time, (gdouble) game->speed);
}

static void
on_finished (LrgCutsceneDirector *director,
             LrgCutscene         *cutscene,
             guint                id,
             LrgCutsceneEnd       reason,
             Game                *game)
{
	(void) director;
	(void) cutscene;
	(void) id;
	(void) reason;
	/* the view comes back behind whoever the player is now */
	game->driving = FALSE;
	game->speed = 0.0f;
	take_seat (game, FALSE);
	game->yaw = heading_of (game->alex);
	g_print ("%6.2f s  the player has the controls\n", (gdouble) game->time);
}

/* ==========================================================================
 * A photo
 * ========================================================================== */

static void
on_photo (GObject      *source,
          GAsyncResult *result,
          gpointer      user_data)
{
	Game               *game = user_data;
	LrgPathTracer      *tracer = LRG_PATH_TRACER (source);
	g_autoptr(GError)   error = NULL;
	g_autoptr(GrlImage) image = NULL;

	if (!lrg_path_tracer_capture_finish (tracer, result, &error))
	{
		g_printerr ("photoreal-game: %s\n", error->message);
		return;
	}
	image = lrg_path_tracer_develop (tracer);
	if (image == NULL || !grl_image_export (image, game->photo_file))
		g_printerr ("photoreal-game: cannot write %s\n", game->photo_file);
	game->news = game->demo ? "photo saved" : "photo saved in Pictures/photoreal-game";
	g_print ("%6.2f s  %s: %u paths a pixel in %.1f s; the game waited %.0f ms for it\n", (gdouble) game->time,
	         game->photo_file, lrg_path_tracer_get_samples (tracer), lrg_path_tracer_get_render_time (tracer),
	         lrg_path_tracer_get_snapshot_time (tracer) * 1000.0);
}

/* The world as it is now, through the lens there is now. */
static void
take_photo (Game *game)
{
	if (lrg_path_tracer_is_running (game->tracer))
		return;
	if (!game->demo)
	{
		/* one file each, among the player's pictures */
		const gchar         *pictures = g_get_user_special_dir (G_USER_DIRECTORY_PICTURES);
		g_autoptr(GDateTime) now = g_date_time_new_now_local ();
		g_autofree gchar    *name = g_date_time_format (now, "photo-%Y%m%d-%H%M%S.png");
		g_autofree gchar    *folder = g_build_filename (pictures != NULL ? pictures : g_get_home_dir (), "photoreal-game", NULL);

		g_mkdir_with_parents (folder, 0755);
		g_free (game->photo_file);
		game->photo_file = g_build_filename (folder, name, NULL);
	}
	game->news = "the photo is being made ...";
	lrg_path_tracer_capture_async (game->tracer, game->world, NULL, NULL, on_photo, game);
}

/* ==========================================================================
 * Controls
 * ========================================================================== */

static void
read_controls (Game     *game,
               Controls *in)
{
	LrgWorld3DView view;
	Vector2        mouse = GetMouseDelta (), at = GetMousePosition ();
	gfloat         a[3], b[3];
	gint           key;

	in->ahead = (gfloat) IsKeyDown (KEY_W) - (gfloat) IsKeyDown (KEY_S);
	in->aside = (gfloat) IsKeyDown (KEY_D) - (gfloat) IsKeyDown (KEY_A);
	in->use = IsKeyPressed (KEY_E);
	in->photo = IsKeyPressed (KEY_P);
	in->undo = IsKeyPressed (KEY_Z);
	if (IsKeyPressed (KEY_SPACE))
		lrg_cutscene_director_skip (game->director);
	for (key = 0; key < 6; key++)
	{
		g_autoptr(LrgRenderQuality) quality = NULL;

		if (!IsKeyPressed (KEY_ONE + key))
			continue;
		/* what the level asks for besides, the exposure of the dusk, stays */
		quality = lrg_render_quality_copy (lrg_environment_get_render_quality (lrg_world3d_get_environment (game->world)));
		lrg_render_quality_set_level (quality, (LrgRenderQualityLevel) key);
		/* fewer pixels where the graphics card cannot keep up */
		g_object_set (quality, "dynamic-resolution", key >= LRG_RENDER_QUALITY_LEVEL_MEDIUM, "min-render-scale", 0.5f, NULL);
		lrg_world3d_renderer_set_quality (game->renderer, quality);   /* over the level's */
	}

	/* near the block the left button carves where the cursor is */
	lrg_entity3d_get_position (game->alex, a);
	lrg_entity3d_get_position (game->block, b);
	in->carve = !game->driving && distance (a, b) < 3.0f && IsMouseButtonDown (MOUSE_BUTTON_LEFT);
	if (in->carve)
	{
		LrgCameraComponent *lens = LRG_CAMERA_COMPONENT (lrg_entity3d_get_component (game->camera, LRG_TYPE_CAMERA_COMPONENT));
		gfloat              m[16], t, x, y;
		guint               i;

		lrg_world3d_view_init_from_camera (&view, lrg_camera_component_get_camera (lens), (gfloat) GetScreenWidth (),
		                                   (gfloat) GetScreenHeight ());
		lrg_world3d_view_get_view_matrix (&view, m);
		t = tanf (view.fovy * (gfloat) G_PI / 360.0f);
		x = (2.0f * at.x / view.width - 1.0f) * t * view.width / view.height;
		y = (1.0f - 2.0f * at.y / view.height) * t;
		for (i = 0; i < 3; i++)
			in->aim[i] = view.position[i] + m[i * 4] * x + m[i * 4 + 1] * y - m[i * 4 + 2];
	}
	else
	{
		in->look[0] = -mouse.x * 0.0025f;
		in->look[1] = mouse.y * 0.0020f;
	}
}

/* The strokes of the demonstration, on the block as it stands in its file. */
typedef struct
{
	LrgSculptBrush brush;
	gfloat         radius, strength;
	gfloat         from[3], to[3];
} Stroke;

static const Stroke strokes[] = {
	{ LRG_SCULPT_BRUSH_DRAW, 0.050f, -0.9f, { 0.19f, 0.600f, 0.055f }, { 0.16f, 0.600f, 0.090f } },
	{ LRG_SCULPT_BRUSH_CLAY, 0.032f, 0.9f, { 0.20f, 0.655f, 0.015f }, { 0.16f, 0.650f, 0.100f } },
	{ LRG_SCULPT_BRUSH_DRAW, 0.030f, 1.0f, { 0.20f, 0.640f, 0.000f }, { 0.20f, 0.525f, 0.000f } },
	{ LRG_SCULPT_BRUSH_INFLATE, 0.026f, 0.9f, { 0.21f, 0.530f, 0.000f }, { 0.20f, 0.525f, 0.014f } },
	{ LRG_SCULPT_BRUSH_INFLATE, 0.030f, 0.7f, { 0.18f, 0.455f, 0.000f }, { 0.16f, 0.455f, 0.040f } },
	{ LRG_SCULPT_BRUSH_CREASE, 0.018f, 1.0f, { 0.20f, 0.455f, 0.000f }, { 0.17f, 0.458f, 0.048f } },
	{ LRG_SCULPT_BRUSH_INFLATE, 0.050f, 0.6f, { 0.15f, 0.375f, 0.000f }, { 0.15f, 0.370f, 0.020f } }
};
#define STROKE_TIME (0.45f)

/*
 * --demo plays by itself, with the same controls as anybody: walks to the
 * car, drives through the gate, gets the controls back after the cutscene
 * and carves.
 */
static void
play_demo (Game     *game,
           Controls *in)
{
	static gfloat carve_since = -1.0f;
	gfloat        a[3], c[3], b[3];

	lrg_entity3d_get_position (game->alex, a);
	lrg_entity3d_get_position (game->car.entity, c);
	lrg_entity3d_get_position (game->block, b);
	if (lrg_cutscene_director_get_state (game->director) != LRG_CUTSCENE_STATE_IDLE)
		return;
	if (game->driving)
	{
		in->ahead = 1.0f;
		in->aside = CLAMP ((1.8f - c[2]) * 0.8f + heading_of (game->car.entity) * 2.5f, -1.0f, 1.0f);
		return;
	}
	if (c[0] < -5.0f)
	{
		/* to the door of the car, then in */
		find_door (game, b);
		if (distance (a, b) < 0.35f)
			in->use = TRUE;
		else
			in->ahead = 1.0f;
		return;
	}
	if (carve_since < 0.0f)
	{
		const gfloat to_block = atan2f (a[2] - b[2], b[0] - a[0]);

		if (distance (a, b) > 1.7f)
		{
			game->yaw = turn_towards (game->yaw, to_block, 0.12f);
			in->ahead = 1.0f;
		}
		else
			carve_since = game->time;
		return;
	}
	{
		gfloat        t = (game->time - carve_since) / STROKE_TIME;
		guint         n = (guint) t;
		const Stroke *s;
		gfloat        m[16], p[3];
		guint         i;

		if (n >= G_N_ELEMENTS (strokes))
		{
			return;
		}
		s = &strokes[n];
		t -= (gfloat) n;
		if (!game->carving)
			g_object_set (lrg_sculpt_component_get_settings (game->clay), "brush", s->brush, "radius",
			              (gdouble) s->radius, "strength", (gdouble) s->strength, NULL);
		in->carve = t < 0.85f;   /* then lift the hand */
		t /= 0.85f;
		for (i = 0; i < 3; i++)
			p[i] = s->from[i] + (s->to[i] - s->from[i]) * t;
		lrg_entity3d_get_world_matrix (game->block, m);
		for (i = 0; i < 3; i++)
			in->aim[i] = m[i] * p[0] + m[4 + i] * p[1] + m[8 + i] * p[2] + m[12 + i];
	}
}

/* ==========================================================================
 * The loop
 * ========================================================================== */

static void
update (Game     *game,
        Controls *in,
        gfloat    delta)
{
	gboolean blocked = lrg_cutscene_director_is_input_blocked (game->director);

	if (!blocked)
	{
		game->yaw += in->look[0];
		game->pitch = CLAMP (game->pitch + in->look[1], -0.3f, 1.1f);
		if (in->use)
			get_in_or_out (game);
		if (game->driving)
			drive (game, in, delta);
		else if (!in->carve)
			walk (game, in, delta);
		carve (game, in);
	}
	else
		memset (in, 0, sizeof *in);
	run_street (game, delta);

	/* the five lines every game with cutscenes has */
	lrg_cutscene_director_set_view_size (game->director, GetScreenWidth (), GetScreenHeight ());
	follow (game, in, delta, FALSE);
	lrg_cutscene_director_update (game->director, delta);
	lrg_world3d_step (game->world, delta);

	mover_update (&game->car);
	mover_update (&game->van);
	mover_update (&game->coupe);
}

static void
draw_hud (Game *game)
{
	GrlColor white = { 255, 255, 255, 200 };

	if (lrg_cutscene_director_is_hud_hidden (game->director))
		return;
	grl_draw_text (game->driving ? "W A S D drive   E get out   P photo" : "W A S D walk   E get in (left door)   left button carve   P photo",
	               16, GetScreenHeight () - 26, 10, &white);
	if (game->news != NULL)
		grl_draw_text (game->news, 16, GetScreenHeight () - 42, 10, &white);
	if (game->show_fps)
	{
		g_autofree gchar *text = NULL;
		gint              width = 0, height = 0;

		lrg_world3d_renderer_get_render_size (game->renderer, &width, &height);
		text = g_strdup_printf ("%d fps, drawn at %d x %d", GetFPS (), width, height);
		if (g_getenv ("PHOTOREAL_GAME_LOG") != NULL && (gint) (GetTime () / 2.0) != game->logged)
		{
			game->logged = (gint) (GetTime () / 2.0);
			g_print ("%7.1f s  %s of %d x %d%s\n", GetTime (), text, GetRenderWidth (), GetRenderHeight (),
			         game->driving ? ", driving" : "");
			fflush (stdout);
		}
		grl_draw_text (text, 16, 12, 10, &white);
	}
}

/* Another material for a part of a car. */
static void
paint (Mover       *who,
       const gchar *part,
       const gchar *data,
       const gchar *file)
{
	LrgEntity3D            *body = lrg_entity3d_find_child (who->entity, part, FALSE);
	g_autofree gchar       *path = g_build_filename (data, file, NULL);
	g_autoptr(GError)       error = NULL;
	g_autoptr(LrgMaterial)  material = lrg_material_new_from_file (path, NULL, &error);

	if (material == NULL)
		g_printerr ("photoreal-game: %s\n", error->message);
	else
		lrg_mesh_renderer_component_set_material (
			LRG_MESH_RENDERER_COMPONENT (lrg_entity3d_get_component (body, LRG_TYPE_MESH_RENDERER_COMPONENT)),
			G_OBJECT (material));
}

/* Something to look at while the first start makes shapes, textures, grass and
 * the sky from their files.  Later starts read them back. */
static gboolean
draw_progress (gfloat       fraction,
               const gchar *what,
               gpointer     user_data)
{
	const gint width = GetScreenWidth (), y = GetScreenHeight () - 60;

	(void) user_data;
	BeginDrawing ();
	ClearBackground ((Color) { 18, 20, 22, 255 });
	DrawRectangle (40, y, width - 80, 3, (Color) { 60, 64, 68, 255 });
	DrawRectangle (40, y, (gint) ((gfloat) (width - 80) * fraction), 3, (Color) { 220, 214, 196, 255 });
	if (what != NULL)
		DrawText (what, 40, y + 14, 10, (Color) { 150, 152, 150, 255 });
	EndDrawing ();
	return !WindowShouldClose ();
}

static gboolean
start (Game         *game,
       const gchar  *data,
       GError      **error)
{
	static const gchar *const wheels[4] = { "Wheel 1", "Wheel 2", "Wheel 3", "Wheel 4" };
	g_autofree gchar         *path = g_build_filename (data, level_file != NULL ? level_file : "lane.rlevel", NULL);
	g_autoptr(LrgLevel)       level = NULL;
	Controls                  none = { 0 };

	/* the engine knows the components and loads the files of the level */
	if (!lrg_engine_startup (lrg_engine_get_default (), error))
		return FALSE;
	lrg_asset_manager_add_search_path (lrg_engine_get_asset_manager (lrg_engine_get_default ()), data);
	level = lrg_level_load_world3d_with_progress (path, game->world, draw_progress, game, error);
	if (level == NULL)
		return FALSE;
	game->alex = lrg_world3d_find_by_name (game->world, "Alex");
	if (game->alex != NULL)
		game->driver = LRG_PERSON_COMPONENT (lrg_entity3d_get_component (game->alex, LRG_TYPE_PERSON_COMPONENT));
	if (game->driver == NULL)
		g_error ("photoreal-game: the level has no person called Alex");
	mover_init (game, &game->car, "Car", wheels);
	mover_init (game, &game->van, "Van", wheels);
	mover_init (game, &game->coupe, "Coupe", wheels);
	paint (&game->van, "Paint", data, "paint-cream.rmat");
	paint (&game->coupe, "Paint", data, "paint-blue.rmat");
	lrg_entity3d_add_tag (game->car.entity, "player-car");
	game->camera = lrg_world3d_find_by_name (game->world, "Camera");
	game->land = LRG_LANDSCAPE_COMPONENT (lrg_entity3d_get_component (lrg_world3d_find_by_name (game->world, "Land"),
	                                                                   LRG_TYPE_LANDSCAPE_COMPONENT));
	game->sign = lrg_world3d_find_by_name (game->world, "Sign");
	game->block = lrg_world3d_find_by_name (game->world, "Block");
	game->clay = LRG_SCULPT_COMPONENT (lrg_entity3d_get_component (game->block, LRG_TYPE_SCULPT_COMPONENT));
	if (!lrg_sculpt_component_start (game->clay, error))
		return FALSE;
	g_object_set (lrg_sculpt_component_get_settings (game->clay), "brush", LRG_SCULPT_BRUSH_CLAY, "radius", 0.04,
	              "symmetry", LRG_SCULPT_SYMMETRY_Z, "detail", 0.009, NULL);
	game->pitch = 0.16f;
	follow (game, &none, 0.0f, TRUE);

	/* the cutscenes; the gate in the level starts one */
	game->director = lrg_cutscene_director_new (game->world);
	lrg_cutscene_director_set_role (game->director, "player", game->alex);
	lrg_cutscene_director_set_role (game->director, "vehicle", game->car.entity);
	lrg_cutscene_director_set_renderer (game->director, game->renderer);
	g_signal_connect (game->director, "event", G_CALLBACK (on_event), game);
	g_signal_connect (game->director, "started", G_CALLBACK (on_started), game);
	g_signal_connect (game->director, "finished", G_CALLBACK (on_finished), game);

	/* photos look like the frame they were asked in */
	game->tracer = lrg_path_tracer_new ();
	lrg_path_tracer_follow_renderer (game->tracer, game->renderer);
	g_object_set (lrg_path_tracer_get_settings (game->tracer), "denoiser", LRG_PATH_TRACER_DENOISER_FINE, NULL);
	/* now rather than at the first photo: textures, meshes, search trees */
	lrg_path_tracer_prepare_world (game->tracer, game->world);
	return TRUE;
}

static void
save_frame (const gchar *directory,
            guint        number,
            gint         width,
            gint         height)
{
	g_autofree gchar *path = g_strdup_printf ("%s/frame-%04u.png", directory, number);
	Image             picture;

	rlDrawRenderBatchActive ();
	picture.width = width;
	picture.height = height;
	picture.mipmaps = 1;
	picture.format = PIXELFORMAT_UNCOMPRESSED_R8G8B8A8;
	picture.data = rlReadScreenPixels (width, height);
	if (!ExportImage (picture, path))
		g_printerr ("photoreal-game: cannot write %s\n", path);
	UnloadImage (picture);
}

/*
 * The world on the screen.  Screens with very fine pixels have more of them
 * than a graphics card can light, blur and expose in time, and than an eye
 * can tell apart: there the picture is finished with at most @lines lines
 * (0: any number) and then enlarged.  Texts are drawn after it, sharp.
 */
static void
draw_world (Game *game,
            gint  lines)
{
	const gint screen_width = GetRenderWidth (), screen_height = GetRenderHeight ();
	const gint height = lines > 0 ? MIN (lines, screen_height) : screen_height;
	const gint width = MAX ((gint) ((gint64) screen_width * height / MAX (screen_height, 1)), 1);
	GrlRectangle from = { 0.0f, 0.0f, (gfloat) width, -(gfloat) height };
	GrlRectangle to = { 0.0f, 0.0f, (gfloat) GetScreenWidth (), (gfloat) GetScreenHeight () };
	GrlVector2   corner = { 0.0f, 0.0f };
	GrlColor     white = { 255, 255, 255, 255 };
	g_autoptr(GrlTexture) texture = NULL;

	if (height >= screen_height)
	{
		g_clear_object (&game->picture);
		lrg_world3d_renderer_render (game->renderer, game->world, NULL, NULL, GetScreenWidth (), GetScreenHeight ());
		return;
	}
	if (game->picture == NULL || grl_render_texture_get_width (game->picture) != width ||
	    grl_render_texture_get_height (game->picture) != height)
	{
		g_clear_object (&game->picture);
		game->picture = grl_render_texture_new (width, height);
	}
	lrg_world3d_renderer_render (game->renderer, game->world, NULL, game->picture, width, height);
	texture = grl_render_texture_get_texture (game->picture);
	grl_texture_set_filter (texture, GRL_TEXTURE_FILTER_BILINEAR);
	/* the picture covers everything, whatever its alpha says */
	rlDrawRenderBatchActive ();
	rlDisableColorBlend ();
	grl_draw_texture_pro (texture, &from, &to, &corner, 0.0f, &white);
	rlDrawRenderBatchActive ();
	rlEnableColorBlend ();
}

/* A frame of the demonstration as large as asked for: a window is no larger
 * than its screen. */
static void
draw_demo (Game        *game,
           gint         height,
           const gchar *directory,
           guint        number)
{
	const gint width = height * 16 / 9;

	if (game->picture == NULL)
		game->picture = grl_render_texture_new (width, height);
	lrg_world3d_renderer_render (game->renderer, game->world, NULL, game->picture, width, height);
	grl_render_texture_begin (game->picture);
	lrg_cutscene_director_draw (game->director, width, height);
	if (directory != NULL)
		save_frame (directory, number, width, height);
	grl_render_texture_end (game->picture);
}

/* Pictures of the world as it stands, one after the other as in a game;
 * milliseconds for each.  @cpu: the part before the graphics card is waited
 * for.  Into a texture: a window can be cut to the size of the screen, and
 * showing it waits for the display. */
static gdouble
time_frames (Game             *game,
             GrlRenderTexture *target,
             gint              width,
             gint              height,
             guint             n,
             gdouble          *cpu)
{
	const gint64 start = g_get_monotonic_time ();
	guchar      *pixel;
	gint64       sent;
	guint        i;

	for (i = 0; i < n; i++)
		lrg_world3d_renderer_render (game->renderer, game->world, NULL, target, width, height);
	rlDrawRenderBatchActive ();
	sent = g_get_monotonic_time ();
	grl_render_texture_begin (target);
	pixel = rlReadScreenPixels (1, 1);
	grl_render_texture_end (target);
	RL_FREE (pixel);
	if (cpu != NULL)
		*cpu = (gdouble) (sent - start) / 1000.0 / n;
	return (gdouble) (g_get_monotonic_time () - start) / 1000.0 / n;
}

/*
 * What a frame costs at every quality, then what each pass costs.  Passes
 * are waited for one by one, so they add up to more than a frame does.
 */
static void
measure (Game        *game,
         gint         height,
         const gchar *only,
         const gchar *pictures)
{
	enum { WARM = 8, FRAMES = 60 };
	g_autoptr(GEnumClass) levels = g_type_class_ref (LRG_TYPE_RENDER_QUALITY_LEVEL);
	g_autoptr(GEnumClass) passes = g_type_class_ref (LRG_TYPE_WORLD3D_RENDER_PASS);
	const guchar *(*get_string) (guint) = (const guchar *(*) (guint)) rlGetProcAddress ("glGetString");
	const gint            width = height * 16 / 9;
	g_autoptr(GrlRenderTexture) target = grl_render_texture_new (width, height);
	g_auto(GStrv)         asked = NULL;
	guint                 l, p, i;

	g_print ("%s, %dx%d\n", get_string != NULL ? (const gchar *) get_string (0x1F01) : "?", width, height);
	if (only != NULL)
		asked = g_strsplit (only, "|", -1);
	else
	{
		asked = g_new0 (gchar *, levels->n_values + 1);
		for (l = 0; l < levels->n_values; l++)
			asked[l] = g_strdup (levels->values[l].value_nick);
	}
	for (l = 0; asked[l] != NULL; l++)
	{
		g_autoptr(LrgRenderQuality) quality = lrg_render_quality_new_from_data (asked[l], -1, NULL);
		gdouble                     frame, cpu, alone = 0.0;

		lrg_world3d_renderer_set_quality (game->renderer, quality);
		if (quality == NULL)
		{
			g_print ("%s: not a quality\n", asked[l]);
			continue;
		}
		time_frames (game, target, width, height, WARM, NULL);
		frame = time_frames (game, target, width, height, FRAMES, NULL);
		for (i = 0; i < WARM; i++)
		{
			time_frames (game, target, width, height, 1, &cpu);
			alone += cpu / WARM;
		}
		if (pictures != NULL)
		{
			g_autofree gchar *name = g_strdup_printf ("%s/%u.png", pictures, l);
			Image             image;

			grl_render_texture_begin (target);
			image.data = rlReadScreenPixels (width, height);
			grl_render_texture_end (target);
			image.width = width;
			image.height = height;
			image.mipmaps = 1;
			image.format = PIXELFORMAT_UNCOMPRESSED_R8G8B8A8;
			ExportImage (image, name);
			UnloadImage (image);
		}
		g_print ("%-10s %7.2f ms %6.1f fps, processor %.1f ms  ", asked[l], frame, 1000.0 / frame, alone);
		lrg_world3d_renderer_set_timing (game->renderer, TRUE);
		time_frames (game, target, width, height, 1, NULL);
		{
			gdouble spent[64] = { 0 };

			for (i = 0; i < WARM; i++)
			{
				time_frames (game, target, width, height, 1, NULL);
				for (p = 0; p < passes->n_values && p < G_N_ELEMENTS (spent); p++)
					spent[p] += lrg_world3d_renderer_get_pass_time (game->renderer,
						(LrgWorld3DRenderPass) passes->values[p].value);
			}
			for (p = 0; p < passes->n_values && p < G_N_ELEMENTS (spent); p++)
				if (spent[p] / WARM >= 0.05)
					g_print (" %s %.1f", passes->values[p].value_nick, spent[p] / WARM);
		}
		g_print ("\n");
		lrg_world3d_renderer_set_timing (game->renderer, FALSE);
	}
}

/* Where the size of the picture settles when it follows the frame time. */
static void
measure_following (Game *game,
                   gint  height)
{
	const gint                  width = height * 16 / 9;
	g_autoptr(GrlRenderTexture) target = grl_render_texture_new (width, height);
	guint                       l, i;

	for (l = LRG_RENDER_QUALITY_LEVEL_HIGH; l <= LRG_RENDER_QUALITY_LEVEL_PHOTOREAL; l++)
	{
		g_autoptr(LrgRenderQuality) quality = lrg_render_quality_new ((LrgRenderQualityLevel) l);
		gint                        w = 0, h = 0, least = height, most = 0;
		gdouble                     ms = 0.0, sum = 0.0;

		g_object_set (quality, "dynamic-resolution", TRUE, "min-render-scale", 0.5f, NULL);
		lrg_world3d_renderer_set_quality (game->renderer, quality);
		for (i = 0; i < 150; i++)
		{
			ms = time_frames (game, target, width, height, 4, NULL);
			lrg_world3d_renderer_set_frame_time (game->renderer, (gfloat) ms);
			if (i < 75)
				continue;
			lrg_world3d_renderer_get_render_size (game->renderer, &w, &h);
			least = MIN (least, h);
			most = MAX (most, h);
			sum += ms;
		}
		g_print ("level %u following the frame time: %.1f fps, drawn with %d to %d of %d lines\n", l + 1,
		         75000.0 / sum, least, most, height);
	}
	lrg_world3d_renderer_set_frame_time (game->renderer, 0.0f);
}

int
main (int   argc,
      char *argv[])
{
	g_autoptr(GOptionContext) context = g_option_context_new ("- photoreal rendering, cutscenes and sculpting in a game");
	g_autoptr(GError)         error = NULL;
	g_autoptr(GrlWindow)      window = NULL;
	g_autofree gchar         *demo = NULL;
	g_autofree gchar         *data = NULL;
	g_autofree gchar         *level = NULL;
	gdouble                   from = 0.0, to = 28.0, photo_at = -1.0;
	gint                      every = 3, height = 720, samples = 64;
	gboolean                  license = FALSE;
	guint                     frame = 0;
	Game                      game = { 0 };
	gdouble                   bench = -1.0, loaded;
	gint                      lines = 1200;
	const GOptionEntry        entries[] = {
		{ "demo", 0, 0, G_OPTION_ARG_FILENAME, &demo, "Play by itself, save frames to DIR and exit", "DIR" },
		{ "from", 0, 0, G_OPTION_ARG_DOUBLE, &from, "Second of the demo to start drawing at", "S" },
		{ "to", 0, 0, G_OPTION_ARG_DOUBLE, &to, "Second of the demo to stop at (default 28)", "S" },
		{ "every", 'e', 0, G_OPTION_ARG_INT, &every, "Save every Nth frame of the 30 a second (default 3)", "N" },
		{ "bench", 'b', 0, G_OPTION_ARG_DOUBLE, &bench, "Measure every quality at this second of the demo and exit", "S" },
		{ "photo", 0, 0, G_OPTION_ARG_DOUBLE, &photo_at, "Second of the demo to take a path traced photo at", "S" },
		{ "samples", 0, 0, G_OPTION_ARG_INT, &samples, "Paths per pixel of a photo (default 64)", "N" },
		{ "size", 's', 0, G_OPTION_ARG_INT, &height, "Lines of the picture (default 720)", "N" },
		{ "lines", 'l', 0, G_OPTION_ARG_INT, &lines, "Most lines the world is drawn with on a finer screen (default 1200, 0: all)", "N" },
		{ "quality", 'q', 0, G_OPTION_ARG_STRING, &level,
		  "Instead of the level's: off .. photoreal, or YAML", "QUALITY" },
		{ "data", 'd', 0, G_OPTION_ARG_FILENAME, &data, "Directory of lane.rlevel", "DIR" },
		{ "level", 0, 0, G_OPTION_ARG_FILENAME, &level_file, "The level: lane.rlevel, or lane-dusk.rlevel for the lamps", "FILE" },
		{ "license", 0, 0, G_OPTION_ARG_NONE, &license, "Show the license and exit", NULL },
		{ NULL, 0, 0, G_OPTION_ARG_NONE, NULL, NULL, NULL }
	};

	g_option_context_add_main_entries (context, entries, NULL);
	g_option_context_set_description (context,
		"W A S D walk and drive, mouse look, E in and out, left button carve,\n"
		"Z undo, P photo, Space skip, 1 .. 6 quality, Esc quit.\n\n"
		"Examples:\n"
		"  photoreal-game\n"
		"  photoreal-game --level lane-dusk.rlevel\n"
		"  photoreal-game --quality high --size 1080\n"
		"  photoreal-game --demo /tmp/frames --size 540 --from 6 --to 9\n"
		"  photoreal-game --bench 4 --size 1080\n");
	if (!g_option_context_parse (context, &argc, &argv, &error))
	{
		g_printerr ("photoreal-game: %s\n", error->message);
		return 2;
	}
	if (license)
	{
		g_print ("%s", license_text);
		return 0;
	}
	if (data == NULL)
		data = g_strdup (g_file_test ("data/photoreal-game", G_FILE_TEST_IS_DIR) ? "data/photoreal-game"
		                                                                         : "examples/data/photoreal-game");
	if (demo != NULL && g_mkdir_with_parents (demo, 0755) != 0)
	{
		g_printerr ("photoreal-game: cannot make %s\n", demo);
		return 1;
	}
	height = CLAMP (height, 90, 2160);
	every = MAX (every, 1);

	SetTraceLogLevel (LOG_WARNING);
	window = grl_window_new (height * 16 / 9, height, "libregnum - photoreal-game");
	game.show_fps = demo == NULL;
	game.demo = demo != NULL;
	if (demo == NULL && bench < 0.0)
	{
		grl_window_set_target_fps (window, 60);
		DisableCursor ();
	}
	game.world = lrg_world3d_new ();
	game.renderer = lrg_world3d_renderer_new ();
	/* frames that are saved have all the time they need: the level's look,
	 * without its fewer pixels for a slow graphics card */
	if (demo != NULL && level == NULL && bench < 0.0)
		level = g_strdup ("{level: photoreal, exposure_compensation: 0.2}");
	if (level != NULL && bench < 0.0)
	{
		g_autoptr(LrgRenderQuality) quality = lrg_render_quality_new_from_data (level, -1, &error);

		if (quality != NULL)
			lrg_world3d_renderer_set_quality (game.renderer, quality);
	}
	if (error != NULL || !start (&game, data, &error))
	{
		g_printerr ("photoreal-game: %s\n", error->message);
		return 1;
	}
	loaded = GetTime ();
	lrg_path_tracer_settings_set_size (lrg_path_tracer_get_settings (game.tracer), (guint) height * 16 / 9, (guint) height);
	g_object_set (lrg_path_tracer_get_settings (game.tracer), "samples", (guint) MAX (samples, 1), NULL);
	game.photo_file = g_build_filename (demo != NULL ? demo : g_get_tmp_dir (), "photoreal-game-photo.png", NULL);

	if (bench >= 0.0)
	{
		while ((gdouble) game.time < bench)
		{
			Controls in = { 0 };

			play_demo (&game, &in);
			update (&game, &in, 1.0f / 30.0f);
			while (g_main_context_iteration (NULL, FALSE))
				;
		}
		g_print ("loaded after %.1f s\n", loaded);
		measure (&game, height, level, demo);
		if (level == NULL)
			measure_following (&game, height);
	}
	while (bench < 0.0 && !grl_window_should_close (window) && (demo == NULL || (gdouble) game.time < to))
	{
		gfloat   delta = demo != NULL ? 1.0f / 30.0f : MIN (GetFrameTime (), 0.1f);
		Controls in = { 0 };

		if (demo != NULL)
		{
			play_demo (&game, &in);
			in.photo = photo_at >= 0.0 && (gdouble) game.time < photo_at + 0.5 / 30.0 &&
			           (gdouble) game.time >= photo_at - 0.5 / 30.0;
			/* saving takes longer than drawing: do not measure it */
			lrg_world3d_renderer_set_frame_time (game.renderer, 1000.0f / 60.0f);
		}
		else
			read_controls (&game, &in);
		{
			gboolean photo = in.photo;   /* also in a cutscene */

			update (&game, &in, delta);
			if (photo)
				take_photo (&game);
		}
		while (g_main_context_iteration (NULL, FALSE))
			;
		frame++;
		if ((gdouble) game.time < from)
			continue;

		BeginDrawing ();
		ClearBackground (BLACK);
		if (demo != NULL)
			draw_demo (&game, height, frame % (guint) every == 0 ? demo : NULL, frame);
		else
		{
			draw_world (&game, lines);
			draw_hud (&game);
			lrg_cutscene_director_draw (game.director, GetScreenWidth (), GetScreenHeight ());
		}
		if (frame == 1)
			g_print ("ready after %.1f s\n", GetTime ());
		EndDrawing ();
	}
	while (lrg_path_tracer_is_running (game.tracer))
		g_main_context_iteration (NULL, TRUE);

	g_clear_object (&game.picture);
	lrg_world3d_renderer_release (game.renderer);
	g_clear_object (&game.tracer);
	g_clear_object (&game.director);
	g_clear_object (&game.world);
	g_clear_object (&game.renderer);
	g_free (game.photo_file);
	g_free (level_file);
	lrg_engine_shutdown (lrg_engine_get_default ());
	return 0;
}
