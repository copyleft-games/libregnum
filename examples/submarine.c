/* submarine.c - a small submarine goes too deep, on libregnum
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
 * data/depth/submarine.rlevel is 26 tons of mild steel.  Its crew lets water into
 * the trim tank and does not stop it in time: it creaks, a seam of the aft cabin
 * opens, the cabin fills behind a hatch that holds, the stern sinks; then they
 * blow the tanks, start the pump and the motor, and come up.  This program turns
 * the valves; when it creaks, where it leaks, how fast it sinks and whether it
 * comes up is worked out.  Between the scenes of the film time goes on unseen,
 * step by step as well.
 */

#include <libregnum.h>
#include <graylib.h>
#include <raylib.h>
#include <rlgl.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#define RATE  48000u
#define STEP  (1.0 / 60.0)
#define LOUD  120.0            /* dB of a full sample, the same in all scenes */
#define WIDE  200.0            /* of the mixer, far from where anything is bent */

static const gchar license_text[] =
	"submarine - a small submarine goes too deep\n"
	"Copyright 2026 Zach Podbielniak\n"
	"\n"
	"This program is free software: you can redistribute it and/or modify\n"
	"it under the terms of the GNU Affero General Public License as published by\n"
	"the Free Software Foundation, either version 3 of the License, or\n"
	"(at your option) any later version.\n";

/* What the film shows, and from when on in the life of the boat. */
typedef struct
{
	gdouble      from;             /* s since it began to sink */
	gdouble      length;
	gboolean     inside;           /* places in the boat, or beside it and not turned with it */
	gfloat       eye[2][3];
	gfloat       target[2][3];
	gfloat       fov;
	const gchar *text;
} Scene;

static const Scene scenes[] = {
	{ 8.0, 8.0, FALSE, { { -6.5f, 1.2f, -7.5f }, { -7.0f, 2.2f, -5.5f } }, { { 0.0f, 0.0f, -0.6f }, { 0.0f, 0.0f, 0.0f } }, 50.0f,
	  "The trim tank takes in water" },
	{ 187.5, 12.0, TRUE, { { -0.35f, 0.15f, 2.65f }, { -0.30f, 0.10f, 2.55f } }, { { 0.10f, 0.35f, 0.4f }, { 0.28f, 0.80f, 1.40f } }, 68.0f,
	  "The steel gives a little" },
	{ 236.0, 10.0, TRUE, { { -0.40f, 0.00f, 2.55f }, { -0.42f, 0.05f, 2.50f } }, { { 0.25f, 0.40f, 1.30f }, { 0.20f, 0.10f, 1.10f } }, 68.0f,
	  "A seam has opened" },
	{ 259.5, 8.0, TRUE, { { 0.30f, 0.30f, -2.1f }, { 0.25f, 0.25f, -1.7f } }, { { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f } }, 62.0f,
	  "The hatch holds" },
	{ 267.5, 11.0, FALSE, { { 7.0f, 0.4f, 3.0f }, { 6.6f, -1.8f, 3.8f } }, { { 0.0f, 0.0f, 0.6f }, { 0.0f, 0.4f, 0.4f } }, 50.0f,
	  "Compressed air into the tanks, full ahead" },
	{ 345.0, 8.0, TRUE, { { -0.25f, 0.45f, 0.35f }, { -0.20f, 0.42f, 0.45f } }, { { 0.15f, -0.45f, 2.4f }, { 0.15f, -0.45f, 2.4f } }, 75.0f,
	  "A ton of the sea is in it" },
	{ 389.0, 13.0, FALSE, { { -9.0f, 1.0f, -4.5f }, { -9.5f, 2.6f, -6.0f } }, { { 0.0f, 0.2f, 0.0f }, { 0.0f, 0.0f, -0.5f } }, 50.0f,
	  "Up" }
};

typedef struct
{
	LrgWorld3D         *world;
	LrgLevel           *level;
	LrgEntity3D        *ship;
	LrgHullComponent   *home;
	LrgVesselComponent *vessel;
	LrgEntity3D        *ear;
	LrgAudioMixer      *mixer;         /* of a film; NULL live */
	gdouble             time;
	gboolean            stopped;
	gboolean            blown;
	gboolean            helm;          /* somebody else steers */
	guint               creaks;
	guint               leaks;
	gboolean            folded;
	gdouble             light;         /* that the sky was made for */
} Boat;

static LrgComponent *
part_of (Boat        *boat,
         const gchar *name,
         GType        type)
{
	LrgEntity3D *entity = lrg_world3d_find_by_name (boat->world, name);

	return entity != NULL ? lrg_entity3d_get_component (entity, type) : NULL;
}

static void
on_event (LrgHullComponent   *home,
          const LrgHullEvent *event,
          Boat               *boat)
{
	LrgVesselGauges g;

	(void) home;
	if (event->kind <= LRG_HULL_EVENT_GROAN)
	{
		boat->creaks++;
		return;
	}
	if (event->kind == LRG_HULL_EVENT_LEAK)
		boat->leaks++;
	if (event->kind == LRG_HULL_EVENT_IMPLODE)
		boat->folded = TRUE;
	(void) lrg_vessel_component_get_gauges (boat->vessel, &g);
	g_print ("%6.1f s, %5.1f m: %s\n", boat->time, g.depth,
	         event->kind == LRG_HULL_EVENT_LEAK ? "a seam opens" : event->kind == LRG_HULL_EVENT_FLOODED ? "a room is full"
	         : event->kind == LRG_HULL_EVENT_BURST ? "a wall tears" : "the hull folds up");
}

static gboolean
open_boat (Boat         *boat,
           const gchar  *path,
           gboolean      film,
           GError      **error)
{
	g_autoptr(LrgAirSoundComponent) sound = lrg_air_sound_component_new ();
	g_autoptr(LrgEntity3D)          player = lrg_entity3d_new_with_name ("What is heard");
	const gfloat                    at[3] = { 0.0f, -20.0f, 0.0f };

	memset (boat, 0, sizeof *boat);
	boat->light = -1.0;
	boat->world = lrg_world3d_new ();
	boat->level = lrg_level_load_world3d (path, boat->world, error);
	if (boat->level == NULL)
		return FALSE;
	boat->ship = lrg_world3d_find_by_name (boat->world, "Submarine");
	if (boat->ship != NULL)
	{
		boat->home = LRG_HULL_COMPONENT (lrg_entity3d_get_component (boat->ship, LRG_TYPE_HULL_COMPONENT));
		boat->vessel = LRG_VESSEL_COMPONENT (lrg_entity3d_get_component (boat->ship, LRG_TYPE_VESSEL_COMPONENT));
	}
	if (boat->home == NULL || boat->vessel == NULL || part_of (boat, "Trim tank", LRG_TYPE_HULL_ROOM_COMPONENT) == NULL
	    || part_of (boat, "Aft cabin", LRG_TYPE_HULL_ROOM_COMPONENT) == NULL)
	{
		g_set_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA, "%s needs a Submarine with a Trim tank and an Aft cabin", path);
		return FALSE;
	}
	lrg_entity3d_set_position (boat->ship, at);
	/* a film is the same each time */
	g_object_set (boat->home, "background", !film, NULL);
	boat->ear = lrg_entity3d_new_with_name ("Ears");
	lrg_world3d_add_entity (boat->world, boat->ear);
	lrg_world3d_set_audio_listener (boat->world, boat->ear);
	g_object_set (sound, "full-scale", (gfloat) (film ? WIDE : LOUD), NULL);
	lrg_entity3d_add_component (player, LRG_COMPONENT (sound));
	lrg_world3d_add_entity (boat->world, player);
	if (film)
	{
		boat->mixer = lrg_audio_mixer_new (RATE, 2);
		lrg_air_sound_component_set_mixer (sound, boat->mixer);
	}
	lrg_world3d_step (boat->world, (gfloat) STEP);
	(void) lrg_hull_component_prepare (boat->home);
	g_signal_connect (boat->home, "event", G_CALLBACK (on_event), boat);
	return TRUE;
}

static void
close_boat (Boat *boat)
{
	g_clear_object (&boat->ear);
	g_clear_object (&boat->world);
	g_clear_object (&boat->level);
	g_clear_object (&boat->mixer);
}

/* What the crew does. */
static void
crew (Boat *boat)
{
	LrgHullRoomState aft;
	LrgVesselGauges  g;

	if (boat->helm || !lrg_vessel_component_get_gauges (boat->vessel, &g))
		return;
	(void) lrg_hull_room_component_get_state (LRG_HULL_ROOM_COMPONENT (part_of (boat, "Aft cabin", LRG_TYPE_HULL_ROOM_COMPONENT)), &aft);
	if (boat->time == 0.0)
		g_object_set (part_of (boat, "Trim tank", LRG_TYPE_HULL_ROOM_COMPONENT), "pump", -1.0f, NULL);
	if (!boat->stopped && g.depth > 114.0)
	{
		boat->stopped = TRUE;
		g_object_set (part_of (boat, "Trim tank", LRG_TYPE_HULL_ROOM_COMPONENT), "pump", 1.0f, NULL);
		g_print ("%6.1f s, %5.1f m: the trim pump runs the other way\n", boat->time, g.depth);
	}
	if (!boat->blown && aft.water > 220.0)
	{
		boat->blown = TRUE;
		g_object_set (boat->vessel, "ballast", -1.0f, "throttle", 1.0f, NULL);
		g_object_set (part_of (boat, "Aft cabin", LRG_TYPE_HULL_ROOM_COMPONENT), "pump", 1.0f, NULL);
		g_print ("%6.1f s, %5.1f m: %.0f kg of water aft; they blow the tanks\n", boat->time, g.depth, aft.water);
	}
}

static void
step (Boat *boat)
{
	crew (boat);
	lrg_world3d_step (boat->world, (gfloat) STEP);
	boat->time += STEP;
}

/* Where somebody is who looks, and hears, from a scene. */
static void
place_camera (Boat        *boat,
              const Scene *scene,
              gdouble      since,
              gfloat      *eye,
              gfloat      *target)
{
	const gdouble x = CLAMP (since / scene->length, 0.0, 1.0);
	const gfloat  f = (gfloat) (x * x * (3.0 - 2.0 * x));
	gfloat        m[16];
	guint         k;

	for (k = 0; k < 3; k++)
	{
		eye[k] = scene->eye[0][k] + f * (scene->eye[1][k] - scene->eye[0][k]);
		target[k] = scene->target[0][k] + f * (scene->target[1][k] - scene->target[0][k]);
	}
	if (scene->inside)
	{
		lrg_entity3d_transform_point (boat->ship, eye, eye);
		lrg_entity3d_transform_point (boat->ship, target, target);
	}
	else
	{
		lrg_entity3d_get_world_matrix (boat->ship, m);
		for (k = 0; k < 3; k++)
		{
			eye[k] += m[12 + k];
			target[k] += m[12 + k];
		}
	}
	lrg_entity3d_set_position (boat->ear, eye);
}

/* A sixtieth of a second of the sound. */
static void
hear (Boat   *boat,
      GArray *sound,
      gdouble fade)
{
	gsize              n = 0;
	g_autofree gfloat *part = lrg_audio_mixer_render (boat->mixer, RATE / 60u, &n);
	const guint        at = sound->len;
	const gdouble      gain = pow (10.0, 0.05 * (WIDE - LOUD)) * fade;
	guint              i;

	g_array_set_size (sound, at + RATE / 60u * 2u);
	for (i = 0; i < RATE / 60u * 2u && i < n; i++)
		g_array_index (sound, gfloat, at + i) = (gfloat) (gain * part[i]);
}

static gboolean
save_sound (const gchar  *path,
            GArray       *sound,
            GError      **error)
{
	g_autoptr(LrgWaveData) wave = NULL;
	gfloat                *x = (gfloat *) (gpointer) sound->data;
	gfloat                 most = 0.0f;
	guint                  cut = 0;
	guint                  i;

	for (i = 0; i < sound->len; i++)
	{
		most = MAX (most, fabsf (x[i]));
		cut += fabsf (x[i]) > 1.0f;
		x[i] = CLAMP (x[i], -1.0f, 1.0f);
	}
	g_print ("sound: a full sample is %.0f dB, the largest is %.1f dB of it, %u are cut off\n", LOUD, 20.0 * log10 (MAX (most, 1e-9f)), cut);
	wave = lrg_wave_data_new_from_samples (RATE, 32, 2, (const guint8 *) sound->data, (gsize) sound->len * sizeof (gfloat));
	if (wave == NULL)
	{
		g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA, "No sound");
		return FALSE;
	}
	return lrg_wave_data_export_wav (wave, path, error);
}

/* ==========================================================================
 * Pictures
 * ========================================================================== */

static Font
load_font (const gchar *path,
           gint         size)
{
	static const gchar *const places[] = {
		"/usr/share/fonts/rsms-inter-vf-fonts/InterVariable.ttf", "/usr/share/fonts/dejavu-sans-fonts/DejaVuSans.ttf",
		"/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf", "/usr/share/fonts/liberation-sans-fonts/LiberationSans-Regular.ttf",
		"/usr/share/fonts/truetype/liberation/LiberationSans-Regular.ttf"
	};
	Font  font = GetFontDefault ();
	guint i;

	for (i = 0; path == NULL && i < G_N_ELEMENTS (places); i++)
		if (g_file_test (places[i], G_FILE_TEST_EXISTS))
			path = places[i];
	if (path != NULL)
		font = LoadFontEx (path, size, NULL, 0);
	SetTextureFilter (font.texture, TEXTURE_FILTER_BILINEAR);
	return font;
}

/* The instruments, and what is going on. */
static void
write_gauges (Boat        *boat,
              const gchar *text,
              Font         large,
              Font         small,
              gint         width,
              gint         height)
{
	const gfloat     unit = (gfloat) height / 1080.0f;
	const Color      white = { 240, 244, 242, 255 };
	const Color      grey = { 190, 204, 204, 255 };
	const Color      red = { 255, 120, 90, 255 };
	const gfloat     left = 64.0f * unit;
	LrgHullRoomState aft;
	LrgVesselGauges  g;
	gchar            line[160];
	Vector2          size;

	if (!lrg_vessel_component_get_gauges (boat->vessel, &g))
		return;
	(void) lrg_hull_room_component_get_state (LRG_HULL_ROOM_COMPONENT (part_of (boat, "Aft cabin", LRG_TYPE_HULL_ROOM_COMPONENT)), &aft);
	DrawRectangleGradientV (0, height - (gint) (210.0f * unit), width, (gint) (210.0f * unit), (Color) { 0, 0, 0, 0 }, (Color) { 0, 0, 0, 190 });
	g_snprintf (line, sizeof line, "%.0f m", MAX (g.depth, 0.0));
	DrawTextEx (large, line, (Vector2) { left, (gfloat) height - 150.0f * unit }, 76.0f * unit, 0.0f, g.load > 0.8 ? red : white);
	g_snprintf (line, sizeof line, "%s.  Load %.0f %%", text, 100.0 * MIN (g.load, 1.0));
	DrawTextEx (small, line, (Vector2) { left, (gfloat) height - 72.0f * unit }, 32.0f * unit, 0.0f, grey);
	g_snprintf (line, sizeof line, "Aft %.0f kg, %.2f bar    Tanks %.0f %%    Bottle %.0f bar    Bow %+.0f deg", aft.water, 1e-5 * aft.air.pressure,
	            100.0 * g.ballast, 1e-5 * g.air, g.pitch);
	size = MeasureTextEx (small, line, 32.0f * unit, 0.0f);
	DrawTextEx (small, line, (Vector2) { (gfloat) width - left - size.x, (gfloat) height - 72.0f * unit }, 32.0f * unit, 0.0f, grey);
}

static FILE *
open_film (const gchar *path,
           gint         width,
           gint         height,
           guint        rate)
{
	g_autofree gchar *quoted = g_shell_quote (path);
	g_autofree gchar *command = g_strdup_printf ("ffmpeg -loglevel error -y -f rawvideo -pix_fmt rgba -s %dx%d -r %u -i - -vf vflip "
	                                             "-c:v libx264 -preset veryfast -crf 17 -pix_fmt yuv420p -movflags +faststart %s",
	                                             width, height, rate, quoted);

	return popen (command, "w");
}

static gboolean
join_sound (const gchar *pictures,
            const gchar *sound,
            const gchar *film)
{
	const gchar *const argv[] = { "ffmpeg", "-loglevel", "error", "-y", "-i", pictures, "-i", sound, "-c:v", "copy", "-c:a", "aac",
	                              "-b:a", "320k", "-movflags", "+faststart", film, NULL };
	gint               status = 1;

	return g_spawn_sync (NULL, (gchar **) argv, NULL, G_SPAWN_SEARCH_PATH, NULL, NULL, NULL, NULL, &status, NULL)
	       && g_spawn_check_wait_status (status, NULL);
}

/* Light goes with the depth.  A third is left at 100 m: a clear sea, and a camera
 * that is opened further than an eye. */
static void
dim (Boat   *boat,
     gdouble depth)
{
	LrgEnvironment *environment = lrg_world3d_get_environment (boat->world);
	const gfloat    left = (gfloat) exp (-MAX (depth, 0.0) / 90.0);
	const gfloat    deep[4] = { 0.004f + 0.03f * left, 0.02f + 0.16f * left, 0.035f + 0.21f * left, 1.0f };
	LrgEntity3D    *sun = lrg_world3d_find_by_name (boat->world, "Light from above");
	LrgComponent   *light = sun != NULL ? lrg_entity3d_get_component (sun, LRG_TYPE_LIGHT_COMPONENT) : NULL;

	if (environment != NULL)
	{
		const gfloat zenith[3] = { 0.12f * left, 0.42f * left, 0.52f * left };
		const gfloat ground[3] = { 0.005f * left, 0.02f * left, 0.035f * left };

		lrg_environment_set_fog (environment, TRUE, LRG_FOG_TYPE_EXPONENTIAL, deep, 0.05f, 0.0f, 100.0f);
		/* a new sky is a new light from all sides: not in every frame */
		if (fabs (left - boat->light) > 0.03)
		{
			boat->light = left;
			lrg_environment_set_gradient (environment, zenith, deep, ground);
		}
	}
	if (light != NULL)
		g_object_set (light, "intensity", 0.05f + 1.2f * left, NULL);
}

/* The keys of somebody who steers: arrows, W and S, B and V, space. */
static void
take_helm (Boat *boat)
{
	const gfloat throttle = (gfloat) (IsKeyDown (KEY_W) - IsKeyDown (KEY_S));
	const gfloat rudder = (gfloat) (IsKeyDown (KEY_RIGHT) - IsKeyDown (KEY_LEFT));
	const gfloat planes = (gfloat) (IsKeyDown (KEY_UP) - IsKeyDown (KEY_DOWN));

	boat->helm = TRUE;
	g_object_set (boat->vessel, "throttle", throttle, "rudder", rudder, "planes", planes, NULL);
	if (IsKeyPressed (KEY_B))
		g_object_set (boat->vessel, "ballast", -1.0f, NULL);
	if (IsKeyPressed (KEY_V))
		g_object_set (boat->vessel, "ballast", 1.0f, NULL);
	if (IsKeyPressed (KEY_SPACE))
	{
		gboolean        hold;
		LrgVesselGauges g;

		g_object_get (boat->vessel, "hold-depth", &hold, NULL);
		(void) lrg_vessel_component_get_gauges (boat->vessel, &g);
		g_object_set (boat->vessel, "hold-depth", !hold, "target-depth", (gfloat) CLAMP (g.depth, 0.0, 12000.0), NULL);
	}
	if (IsKeyPressed (KEY_P))
	{
		/* a plug on every hole, good for 15 bar */
		LrgHull *hull = lrg_hull_component_get_hull (boat->home);
		guint    i;

		for (i = 1; i <= lrg_hull_get_n_parts (hull); i++)
			(void) lrg_hull_patch (hull, i, 1.5e6);
	}
}

static int
run (const gchar *film,
     const gchar *keep_sound,
     const gchar *pictures,
     const gchar *font,
     const gchar *level,
     gboolean     steer,
     gint         first,
     gint         width,
     gint         height,
     guint        rate)
{
	g_autoptr(GError)             error = NULL;
	g_autoptr(GrlWindow)          window = NULL;
	g_autoptr(GrlRenderTexture)   canvas = NULL;
	g_autoptr(LrgWorld3DRenderer) renderer = NULL;
	g_autoptr(GArray)             sound = g_array_new (FALSE, TRUE, sizeof (gfloat));
	g_autofree gchar             *directory = g_path_get_dirname (level);
	g_autofree gchar             *silent = film != NULL ? g_strconcat (film, ".pictures.mp4", NULL) : NULL;
	g_autofree gchar             *heard = keep_sound != NULL ? g_strdup (keep_sound) : film != NULL ? g_strconcat (film, ".wav", NULL) : NULL;
	const gboolean                draws = film != NULL || pictures != NULL || keep_sound == NULL;
	const gboolean                live = film == NULL && pictures == NULL && keep_sound == NULL;
	static const Scene            helm = { 0.0, 1e9, FALSE, { { -7.0f, 2.5f, 7.5f }, { 0.0f, 0.0f, 0.0f } }, { { 0.0f, 0.0f, -1.0f }, { 0.0f, 0.0f, 0.0f } },
	                                      55.0f, "You steer: W S arrows, B blow, V vent, space holds the depth, P plugs, C inside" };
	static const Scene            cabin = { 0.0, 1e9, TRUE, { { -0.35f, 0.15f, -0.4f }, { 0.0f, 0.0f, 0.0f } }, { { 0.3f, 0.1f, -2.6f }, { 0.0f, 0.0f, 0.0f } },
	                                       70.0f, "You steer: W S arrows, B blow, V vent, space holds the depth, P plugs, C outside" };
	Boat                          boat;
	Font                          large;
	Font                          small;
	FILE                         *pipe = NULL;
	gdouble                       spent[2] = { 0.0, 0.0 };
	guint                         drawn = 0;
	guint                         steps = 0;
	guint                         n_scenes = steer ? 1u : G_N_ELEMENTS (scenes);
	guint                         scene;
	gboolean                      done = FALSE;
	gboolean                      below = FALSE;

	SetTraceLogLevel (LOG_WARNING);
	if (draws)
	{
		if (!live)
			SetConfigFlags (FLAG_WINDOW_HIDDEN);
		window = grl_window_new (live ? width : 640, live ? height : 360, "submarine");
		if (!IsWindowReady ())
		{
			g_printerr ("submarine: no window\n");
			return 1;
		}
		if (live)
			grl_window_set_target_fps (window, 60);
		else
			canvas = grl_render_texture_new (width, height);
		large = load_font (font, height * 76 / 1080);
		small = load_font (font, height * 32 / 1080);
		renderer = lrg_world3d_renderer_new ();
		lrg_world3d_renderer_set_base_dir (renderer, directory);
	}
	if (!open_boat (&boat, level, !live, &error))
	{
		g_printerr ("submarine: %s\n", error->message);
		return 1;
	}
	if (pictures != NULL)
		g_mkdir_with_parents (pictures, 0755);
	if (film != NULL)
		pipe = open_film (silent, width, height, rate);

	for (scene = 0; scene < n_scenes && !done; scene++)
	{
		const Scene *s = steer ? &helm : &scenes[scene];
		guint        frame;

		/* what is not shown happens all the same */
		while (!steer && boat.time < s->from - 0.5 * STEP)
		{
			gint64 start = g_get_monotonic_time ();

			if (scene + 1u >= (guint) MAX (first, 1))
			{
				gfloat eye[3];
				gfloat target[3];

				place_camera (&boat, s, 0.0, eye, target);
			}
			step (&boat);
			if (boat.mixer != NULL)
			{
				gsize n;

				g_free (lrg_audio_mixer_render (boat.mixer, RATE / 60u, &n));
			}
			spent[0] += (gdouble) (g_get_monotonic_time () - start) * 1e-3;
			steps++;
		}
		if (!steer && first > 0 && (gint) scene + 1 != first)
			continue;
		for (frame = 0; live && steer ? TRUE : (gdouble) frame < s->length * 60.0; frame++)
		{
			const gdouble          since = frame * STEP;
			const gboolean         keep = film != NULL ? frame % (60u / rate) == 0 : pictures != NULL && frame % 120u == 60u;
			g_autoptr(LrgCamera3D) camera = lrg_camera3d_new ();
			gint64                 start = g_get_monotonic_time ();
			LrgVesselGauges        g;
			gfloat                 eye[3];
			gfloat                 target[3];

			if (live && grl_window_should_close (window))
			{
				done = TRUE;
				break;
			}
			if (steer)
			{
				take_helm (&boat);
				if (IsKeyPressed (KEY_C))
					below = !below;
				s = below ? &cabin : &helm;
			}
			step (&boat);
			place_camera (&boat, s, since, eye, target);
			if (boat.mixer != NULL)
				hear (&boat, sound, CLAMP (MIN (since, s->length - since) / 0.15, 0.0, 1.0));
			spent[0] += (gdouble) (g_get_monotonic_time () - start) * 1e-3;
			steps++;
			if (!draws || (!live && !keep && !(pictures != NULL && frame % 120u > 50u && frame % 120u < 60u)))
				continue;
			start = g_get_monotonic_time ();
			(void) lrg_vessel_component_get_gauges (boat.vessel, &g);
			dim (&boat, g.depth);
			lrg_camera3d_set_position_xyz (camera, eye[0], eye[1], eye[2]);
			lrg_camera3d_set_target_xyz (camera, target[0], target[1], target[2]);
			lrg_camera3d_set_fovy (camera, s->fov);
			grl_window_begin_drawing (window);
			lrg_world3d_renderer_render (renderer, boat.world, camera, canvas, 0, 0);
			rlDrawRenderBatchActive ();
			if (canvas != NULL)
				grl_render_texture_begin (canvas);
			write_gauges (&boat, s->text, large, small, width, height);
			rlDrawRenderBatchActive ();
			if (canvas != NULL)
				grl_render_texture_end (canvas);
			if (keep)
			{
				g_autoptr(GrlTexture) texture = grl_render_texture_get_texture (canvas);
				Image                 image = LoadImageFromTexture (*(const Texture2D *) grl_texture_get_handle (texture));

				drawn++;
				if (pipe != NULL)
					(void) fwrite (image.data, 4, (gsize) width * (gsize) height, pipe);
				if (pictures != NULL)
				{
					g_autofree gchar *path = g_strdup_printf ("%s/scene-%u-%02u.png", pictures, scene + 1u, frame / 60u);

					ImageFlipVertical (&image);
					ImageFormat (&image, PIXELFORMAT_UNCOMPRESSED_R8G8B8);
					ExportImage (image, path);
				}
				UnloadImage (image);
			}
			grl_window_end_drawing (window);
			spent[1] += (gdouble) (g_get_monotonic_time () - start) * 1e-3;
		}
	}
	g_print ("%u steps of %.2f ms with their sound, %.2f ms for each of %u pictures; %u creaks, %u seams%s\n", steps, spent[0] / MAX (steps, 1u),
	         spent[1] / MAX (drawn, 1u), drawn, boat.creaks, boat.leaks, boat.folded ? "; lost" : "");
	if (heard != NULL && !save_sound (heard, sound, &error))
		g_printerr ("submarine: cannot write %s: %s\n", heard, error->message);
	if (pipe != NULL)
	{
		if (pclose (pipe) != 0 || !join_sound (silent, heard, film))
			g_printerr ("submarine: the pictures are in %s and the sound in %s\n", silent, heard);
		else
		{
			(void) remove (silent);
			if (keep_sound == NULL)
				(void) remove (heard);
		}
	}
	if (renderer != NULL)
		lrg_world3d_renderer_release (renderer);
	close_boat (&boat);
	return 0;
}

int
main (int   argc,
      char *argv[])
{
	g_autoptr(GOptionContext) context = g_option_context_new ("- a small submarine goes too deep");
	g_autoptr(GError)         error = NULL;
	g_autofree gchar         *film = NULL;
	g_autofree gchar         *sound = NULL;
	g_autofree gchar         *pictures = NULL;
	g_autofree gchar         *font = NULL;
	g_autofree gchar         *level = NULL;
	gboolean                  steer = FALSE;
	gboolean                  license = FALSE;
	gint                      scene = 0;
	gint                      width = 1920;
	gint                      height = 1080;
	gint                      rate = 60;
	const GOptionEntry        entries[] = {
		{ "steer", 0, 0, G_OPTION_ARG_NONE, &steer, "Steer it yourself", NULL },
		{ "film", 'f', 0, G_OPTION_ARG_FILENAME, &film, "Write a film with its sound to FILE.mp4 (needs ffmpeg)", "FILE" },
		{ "sound", 's', 0, G_OPTION_ARG_FILENAME, &sound, "Write the sound to FILE.wav; without --film no window is needed", "FILE" },
		{ "pictures", 'p', 0, G_OPTION_ARG_FILENAME, &pictures, "Write pictures to DIR", "DIR" },
		{ "scene", 0, 0, G_OPTION_ARG_INT, &scene, "Only this scene, from 1", "N" },
		{ "font", 0, 0, G_OPTION_ARG_FILENAME, &font, "A .ttf file for the gauges", "FILE" },
		{ "width", 0, 0, G_OPTION_ARG_INT, &width, "Of the picture", "PX" },
		{ "height", 0, 0, G_OPTION_ARG_INT, &height, "Of the picture", "PX" },
		{ "rate", 0, 0, G_OPTION_ARG_INT, &rate, "Pictures a second of the film: 60, 30 or 20", "N" },
		{ "level", 'l', 0, G_OPTION_ARG_FILENAME, &level, "Another level", "FILE" },
		{ "license", 0, 0, G_OPTION_ARG_NONE, &license, "Show the license", NULL },
		{ NULL, 0, 0, 0, NULL, NULL, NULL }
	};

	g_option_context_add_main_entries (context, entries, NULL);
	g_option_context_set_description (context,
		"Run it from the examples directory.\n\nExamples:\n"
		"  submarine                                 # the story, in a window\n"
		"  submarine --steer                         # W S arrows, B blow, V vent, space, P, C\n"
		"  submarine --film /tmp/dive.mp4\n"
		"  submarine --sound /tmp/dive.wav\n");
	if (!g_option_context_parse (context, &argc, &argv, &error))
	{
		g_printerr ("submarine: %s\n", error->message);
		return 1;
	}
	if (license)
	{
		g_print ("%s", license_text);
		return 0;
	}
	if ((rate != 60 && rate != 30 && rate != 20) || width < 64 || height < 64 || width > 8192 || height > 8192)
	{
		g_printerr ("submarine: see --help for what --rate, --width and --height can be\n");
		return 1;
	}
	if (steer && (film != NULL || pictures != NULL || sound != NULL))
	{
		g_printerr ("submarine: --steer needs somebody at a window\n");
		return 1;
	}
	if (!lrg_engine_startup (lrg_engine_get_default (), &error))
	{
		g_printerr ("submarine: %s\n", error->message);
		return 1;
	}
	lrg_registry_register_builtin (lrg_engine_get_registry (lrg_engine_get_default ()));
	if (level == NULL)
		level = g_strdup (g_file_test ("data/depth/submarine.rlevel", G_FILE_TEST_EXISTS) ? "data/depth/submarine.rlevel"
		                                                                                  : "examples/data/depth/submarine.rlevel");
	return run (film, sound, pictures, font, level, steer, scene, width, height, (guint) rate);
}
