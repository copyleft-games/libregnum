/* ocean.c - a raft in a growing sea, and a swimmer who dives below it
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 *   ocean                                  live: WASD, shift, space, C, E, mouse
 *   ocean --film raft.mp4                  the story with its sound (needs ffmpeg)
 *   ocean --film a.mp4 --from 0 --to 20    a part of it
 *   ocean --picture 12.5 shot.png          one moment
 *   ocean --tell                           what happens, second by second, unseen
 *   ocean --measure                        what a frame costs the card
 *
 * The water is one LrgOcean: what is drawn is what the raft floats in.  Nothing in
 * the story is put in place but the steering: the raft lies as deep as it is
 * heavy, waves that are higher than its sides come over them, and whoever dives
 * has to come up for air.
 */

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <raylib.h>
#include <rlgl.h>
#include <libregnum.h>

static const gchar license_text[] =
	"ocean - a raft in a growing sea\n"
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

#define RATE  (48000)
#define STEP  (1.0f / 60.0f)
/* one gain for all of the film: a full sample is 100 dB */
#define FULL  (100.0f)

typedef struct
{
	LrgWorld3D          *world;
	LrgLevel            *level;
	LrgOceanComponent   *ocean;
	LrgRaftComponent    *raft;
	LrgSwimmerComponent *swimmer;
	LrgEntity3D         *hull;
	LrgEntity3D         *person;
	LrgEntity3D         *ear;
	LrgAudioMixer       *mixer;
	LrgCamera3D         *camera;
	gfloat               eye[3];
	gfloat               target[3];
	gboolean             placed;
	gdouble              time;
	gfloat               most_water;
	gdouble              leapt;       /* when he jumped last */
} Story;

/* What happens when. */
#define RISES  (4.0)       /* the wind comes up */
#define LEAPS  (24.0)      /* over the side */
#define DIVES  (28.0)
#define CROSS  (31.0)      /* under the raft */
#define RISEN  (36.5)
#define BACK   (42.0)
#define ENDS   (56.0)

static gboolean
open_story (Story       *story,
            const gchar *data,
            gboolean     offline,
            GError     **error)
{
	g_autofree gchar     *path = g_build_filename (data, "ocean", "raft.rlevel", NULL);
	LrgAirSoundComponent *sound;

	memset (story, 0, sizeof *story);
	story->world = lrg_world3d_new ();
	story->level = lrg_level_load_world3d (path, story->world, error);
	if (story->level == NULL)
		return FALSE;
	lrg_world3d_ensure_physics (story->world);
	story->ocean = lrg_ocean_component_find (story->world);
	story->hull = lrg_world3d_find_by_name (story->world, "Raft");
	story->person = lrg_world3d_find_by_name (story->world, "Alex");
	if (story->ocean == NULL || story->hull == NULL || story->person == NULL)
	{
		g_set_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA, "%s needs an ocean3d, a Raft and an Alex", path);
		return FALSE;
	}
	story->raft = LRG_RAFT_COMPONENT (lrg_entity3d_get_component (story->hull, LRG_TYPE_RAFT_COMPONENT));
	story->swimmer = LRG_SWIMMER_COMPONENT (lrg_entity3d_get_component (story->person, LRG_TYPE_SWIMMER_COMPONENT));
	story->ear = lrg_entity3d_new_with_name ("Ears");
	lrg_world3d_add_entity (story->world, story->ear);
	lrg_world3d_set_audio_listener (story->world, story->ear);
	story->camera = lrg_camera3d_new ();
	lrg_camera3d_set_fovy (story->camera, 55.0f);
	lrg_world3d_set_active_camera (story->world, LRG_CAMERA (story->camera));
	sound = lrg_air_sound_component_find (story->world);
	if (sound != NULL)
	{
		g_object_set (sound, "full-scale", FULL, NULL);
		if (offline)
		{
			/* nobody plays this one: it is rendered into a file */
			story->mixer = lrg_audio_mixer_new (RATE, 2);
			lrg_air_sound_component_set_mixer (sound, story->mixer);
		}
	}
	return TRUE;
}

static void
close_story (Story *story)
{
	g_clear_object (&story->camera);
	g_clear_object (&story->ear);
	g_clear_object (&story->world);
	g_clear_object (&story->level);
	g_clear_object (&story->mixer);
}

/* The camera goes to where it is wanted, softly. */
static void
aim (Story        *story,
     const gfloat *eye,
     const gfloat *target,
     gfloat        speed)
{
	const gfloat k = story->placed ? 1.0f - expf (-speed * STEP) : 1.0f;
	gfloat       to[3];
	gfloat       turn[4];
	const gfloat one[3] = { 1.0f, 1.0f, 1.0f };
	const gfloat up[3] = { 0.0f, 1.0f, 0.0f };
	guint        i;

	for (i = 0; i < 3; i++)
	{
		story->eye[i] += (eye[i] - story->eye[i]) * k;
		story->target[i] += (target[i] - story->target[i]) * k;
		to[i] = story->target[i] - story->eye[i];
	}
	story->placed = TRUE;
	lrg_camera3d_set_position_xyz (story->camera, story->eye[0], story->eye[1], story->eye[2]);
	lrg_camera3d_set_target_xyz (story->camera, story->target[0], story->target[1], story->target[2]);
	/* the ears look along -z */
	(void) one;
	lrg_entity3d_set_world_position (story->ear, story->eye);
	lrg_math3d_quat_from_axis_angle (up, atan2f (-to[0], -to[2]), turn);
	lrg_entity3d_set_world_rotation (story->ear, turn);
}

/* What the swimmer does and where one looks from. */
static void
direct (Story *story)
{
	const gdouble t = story->time;
	gfloat        raft[3];
	gfloat        man[3];
	gfloat        way[3] = { 0.0f, 0.0f, 0.0f };
	gfloat        eye[3];
	gfloat        target[3];
	gfloat        effort = 0.0f;
	gboolean      hold = FALSE;
	LrgOcean     *ocean = lrg_ocean_component_get_ocean (story->ocean);
	guint         k;

	lrg_entity3d_get_world_position (story->hull, raft);
	lrg_entity3d_get_world_position (story->person, man);

	/* half a day of wind in twenty seconds */
	if (t > RISES && t < LEAPS)
		g_object_set (story->ocean, "wind-speed", (gfloat) (7.0 + 12.0 * MIN ((t - RISES) / 8.0, 1.0)), "growth", 1500.0f, NULL);
	else if (t >= LEAPS)
		g_object_set (story->ocean, "wind-speed", 11.0f, "growth", 1500.0f, NULL);

	if (t > LEAPS - 1.5 && t < DIVES && (t < LEAPS + 1.0 || lrg_swimmer_component_is_standing (story->swimmer)))
	{
		/* over the rail, and once more from it */
		way[2] = 1.0f;
		effort = 1.0f;
		if (t > LEAPS - 0.6 && t > story->leapt + 0.8 && lrg_swimmer_component_is_standing (story->swimmer))
		{
			LrgDynamicsWorld *physics = lrg_world3d_get_physics (story->world);
			const gfloat      up[3] = { 0.0f, 225.0f, 210.0f };

			lrg_dynamics_world_apply_impulse (physics, lrg_swimmer_component_get_body_id (story->swimmer), up, NULL, NULL);
			story->leapt = t;
		}
	}
	else if (t >= LEAPS && t < DIVES)
	{
		for (k = 0; k < 3; k += 2)
			way[k] = raft[k] - man[k];
		way[2] += 3.2f;
		effort = 0.4f;
		hold = t > DIVES - 1.2;
	}
	else if (t >= DIVES && t < RISEN)
	{
		/* down, and under the raft to the other side */
		const gfloat deep = t < CROSS ? -5.5f : -4.0f;

		hold = TRUE;
		way[0] = raft[0] - man[0];
		way[1] = deep - man[1];
		way[2] = raft[2] + (t < CROSS ? 1.0f : -5.0f) - man[2];
		effort = 0.8f;
	}
	else if (t >= RISEN)
	{
		/* up beside the raft, for there is no way through it, and then over its
		 * side */
		LrgSwimmerState state;
		const gboolean  aboard = lrg_swimmer_component_is_standing (story->swimmer) || lrg_swimmer_component_is_climbing (story->swimmer);

		lrg_swimmer_get_state (lrg_swimmer_component_get_swimmer (story->swimmer), &state);
		for (k = 0; k < 3; k += 2)
			way[k] = raft[k] - man[k];
		effort = 0.8f;
		if (!aboard && state.depth > 0.3f)
		{
			way[2] -= 2.6f;
			way[1] = 0.8f * hypotf (way[0], way[2]) + 0.5f;
		}
		if (t > BACK && !lrg_swimmer_component_is_standing (story->swimmer) && hypotf (way[0], way[2]) < 3.0f)
			(void) lrg_swimmer_component_climb (story->swimmer);
		if (lrg_swimmer_component_is_standing (story->swimmer) && hypotf (way[0], way[2]) < 1.0f)
			effort = 0.0f;
	}
	g_object_set (story->swimmer, "hold-breath", hold, NULL);
	lrg_swimmer_component_steer (story->swimmer, way, effort);

	if (t < LEAPS - 2.0)
	{
		const gfloat a = 0.5f + 0.045f * (gfloat) t;
		const gfloat r = 8.0f - 0.10f * (gfloat) t;

		eye[0] = raft[0] + r * cosf (a);
		eye[2] = raft[2] + r * sinf (a);
		eye[1] = MAX (2.1f, lrg_ocean_get_height (ocean, eye[0], eye[2]) + 1.1f);
		target[0] = raft[0];
		target[1] = raft[1] + 0.7f;
		target[2] = raft[2];
		aim (story, eye, target, 1.6f);
	}
	else if (t < DIVES)
	{
		eye[0] = raft[0] + 4.6f;
		eye[2] = raft[2] + 5.2f;
		eye[1] = MAX (1.2f, lrg_ocean_get_height (ocean, eye[0], eye[2]) + 0.7f);
		target[0] = man[0];
		target[1] = man[1] + 0.9f;
		target[2] = man[2];
		aim (story, eye, target, 2.5f);
	}
	else if (t < RISEN + 2.0)
	{
		/* below, beside the diver */
		eye[0] = man[0] + 3.4f;
		eye[1] = MIN (man[1] - 0.6f, -1.6f);
		eye[2] = man[2] + 1.8f;
		target[0] = 0.6f * man[0] + 0.4f * raft[0];
		target[1] = man[1] + 1.1f;
		target[2] = 0.6f * man[2] + 0.4f * raft[2];
		aim (story, eye, target, 1.7f);
	}
	else
	{
		eye[0] = raft[0] + 3.0f;
		eye[2] = raft[2] - 6.4f;
		eye[1] = MAX (1.5f, lrg_ocean_get_height (ocean, eye[0], eye[2]) + 0.9f);
		target[0] = 0.5f * (man[0] + raft[0]);
		target[1] = 0.5f * (man[1] + raft[1]) + 0.6f;
		target[2] = 0.5f * (man[2] + raft[2]);
		aim (story, eye, target, 1.4f);
	}
	lrg_ocean_component_set_focus (story->ocean, raft);
}

static void
step (Story *story)
{
	LrgDeckWater *water = lrg_raft_component_get_water (story->raft);

	direct (story);
	lrg_world3d_step (story->world, STEP);
	story->time += STEP;
	if (water != NULL)
		story->most_water = MAX (story->most_water, (gfloat) lrg_deck_water_get_volume (water));
}

static void
hear (Story  *story,
      GArray *sound)
{
	gsize              n = 0;
	g_autofree gfloat *part = lrg_audio_mixer_render (story->mixer, RATE / 60u, &n);

	g_array_append_vals (sound, part, (guint) MIN (n, RATE / 60u * 2u));
}

static void
draw (Story              *story,
      LrgWorld3DRenderer *renderer,
      GrlRenderTexture   *target,
      gint                width,
      gint                height)
{
	BeginDrawing ();
	lrg_world3d_renderer_render (renderer, story->world, story->camera, target, target != NULL ? width : 0, target != NULL ? height : 0);
	rlDrawRenderBatchActive ();
	EndDrawing ();
}

static Image
take_picture (GrlRenderTexture *target,
              gint              width,
              gint              height)
{
	Image shot;

	memset (&shot, 0, sizeof shot);
	grl_render_texture_begin (target);
	shot.data = rlReadScreenPixels (width, height);
	grl_render_texture_end (target);
	shot.width = width;
	shot.height = height;
	shot.mipmaps = 1;
	shot.format = PIXELFORMAT_UNCOMPRESSED_R8G8B8A8;
	return shot;
}

static int
run_film (Story              *story,
          LrgWorld3DRenderer *renderer,
          const gchar        *path,
          gdouble             from,
          gdouble             to,
          gint                width,
          gint                height)
{
	g_autoptr(GArray)      sound = g_array_new (FALSE, TRUE, sizeof (gfloat));
	g_autofree gchar      *silent = g_strconcat (path, ".silent.mp4", NULL);
	g_autofree gchar      *wav = g_strconcat (path, ".wav", NULL);
	g_autofree gchar      *a = g_shell_quote (silent);
	g_autofree gchar      *b = g_shell_quote (wav);
	g_autofree gchar      *c = g_shell_quote (path);
	g_autofree gchar      *write = g_strdup_printf ("ffmpeg -loglevel error -y -f rawvideo -pix_fmt rgba -s %dx%d -r 60 -i - -c:v libx264 -crf 19 "
		                                            "-pix_fmt yuv420p %s", width, height, a);
	g_autofree gchar      *join = g_strdup_printf ("ffmpeg -loglevel error -y -i %s -i %s -c:v copy -c:a aac -b:a 192k -shortest %s", a, b, c);
	GrlRenderTexture      *target = grl_render_texture_new (width, height);
	FILE                  *pipe = popen (write, "w");
	g_autoptr(LrgWaveData) wave = NULL;
	gfloat                 peak = 0.0f;
	guint                  i;

	if (pipe == NULL)
		return 1;
	while (story->time < to)
	{
		const gboolean on = story->time >= from;

		step (story);
		if (story->mixer != NULL && !on)
		{
			gsize n = 0;

			g_free (lrg_audio_mixer_render (story->mixer, RATE / 60u, &n));
		}
		if (!on)
			continue;
		hear (story, sound);
		draw (story, renderer, target, width, height);
		{
			Image shot = take_picture (target, width, height);

			if (fwrite (shot.data, 4, (gsize) width * (gsize) height, pipe) != (gsize) width * (gsize) height)
				break;
			UnloadImage (shot);
		}
	}
	pclose (pipe);
	for (i = 0; i < sound->len; i++)
	{
		gfloat *x = &g_array_index (sound, gfloat, i);

		peak = MAX (peak, fabsf (*x));
		*x = CLAMP (*x, -1.0f, 1.0f);
	}
	g_print ("a full sample is %.0f dB; the loudest is %.1f dB of it%s\n", (gdouble) FULL, 20.0 * log10 (MAX (peak, 1e-9f)), peak > 1.0f ? ", cut off" : "");
	g_print ("the most water that stood on the raft: %.0f l\n", 1e3 * story->most_water);
	wave = lrg_wave_data_new_from_samples (RATE, 32, 2, (const guint8 *) sound->data, (gsize) sound->len * sizeof (gfloat));
	if (wave == NULL || !lrg_wave_data_export_wav (wave, wav, NULL) || system (join) != 0)
	{
		g_printerr ("ocean: the sound could not be joined to the film\n");
		return 1;
	}
	(void) remove (silent);
	(void) remove (wav);
	g_object_unref (target);
	return 0;
}

static int
run_picture (Story              *story,
             LrgWorld3DRenderer *renderer,
             const gchar        *path,
             gdouble             moment,
             gint                width,
             gint                height)
{
	GrlRenderTexture *target = grl_render_texture_new (width, height);
	LrgSwimmerState   s;
	Image             shot;
	guint             i;

	while (story->time < moment)
	{
		step (story);
		if (story->time > moment - 3.5 * STEP)
			draw (story, renderer, target, width, height);
	}
	for (i = 0; i < 2; i++)
		draw (story, renderer, target, width, height);
	shot = take_picture (target, width, height);
	ExportImage (shot, path);
	UnloadImage (shot);
	lrg_swimmer_get_state (lrg_swimmer_component_get_swimmer (story->swimmer), &s);
	g_print ("%.1f s: waves of %.1f m, %.0f l on the raft, %.1f at most; the swimmer: stroke %u, mouth %.1f m deep, oxygen %.2f, urge %.2f\n", story->time,
	         (gdouble) lrg_sea_get_significant_height (lrg_ocean_get_sea (lrg_ocean_component_get_ocean (story->ocean))),
	         1e3 * lrg_deck_water_get_volume (lrg_raft_component_get_water (story->raft)), 1e3 * story->most_water, s.stroke, (gdouble) s.depth,
	         (gdouble) s.oxygen, (gdouble) s.urge);
	g_object_unref (target);
	return 0;
}

static int
run_tell (Story *story)
{
	guint i = 0;

	while (story->time < ENDS)
	{
		LrgSwimmerState s;
		gfloat          raft[3];
		gfloat          man[3];

		step (story);
		if (++i % 60 != 0)
			continue;
		lrg_swimmer_get_state (lrg_swimmer_component_get_swimmer (story->swimmer), &s);
		lrg_entity3d_get_world_position (story->hull, raft);
		lrg_entity3d_get_world_position (story->person, man);
		g_print ("%4.0f s  waves %.2f m  raft %6.2f %5.2f %6.2f with %3.0f l  feet %6.2f %5.2f %6.2f  stroke %u  oxygen %.2f  urge %.2f  %s\n", story->time,
		         (gdouble) lrg_sea_get_significant_height (lrg_ocean_get_sea (lrg_ocean_component_get_ocean (story->ocean))), (gdouble) raft[0],
		         (gdouble) raft[1], (gdouble) raft[2], 1e3 * lrg_deck_water_get_volume (lrg_raft_component_get_water (story->raft)), (gdouble) man[0],
		         (gdouble) man[1], (gdouble) man[2], s.stroke, (gdouble) s.oxygen, (gdouble) s.urge,
		         lrg_swimmer_component_is_climbing (story->swimmer)    ? "climbs"
		         : lrg_swimmer_component_is_standing (story->swimmer) ? "stands"
		                                                               : "");
	}
	return 0;
}

/* A pixel is read when all before it is done. */
static void
wait_for_card (GrlRenderTexture *target)
{
	guint8 *pixel;

	grl_render_texture_begin (target);
	pixel = rlReadScreenPixels (1, 1);
	grl_render_texture_end (target);
	RL_FREE (pixel);
}

static gint
by_size (gconstpointer a,
         gconstpointer b)
{
	const gdouble x = *(const gdouble *) a;
	const gdouble y = *(const gdouble *) b;

	return (x > y) - (x < y);
}

/* MHz the card runs at now, from a file of the driver; 0 where nobody tells. */
static gdouble
clock_of_card (const gchar *file)
{
	g_autofree gchar *text = NULL;

	return file != NULL && g_file_get_contents (file, &text, NULL, NULL) ? g_ascii_strtod (text, NULL) : 0.0;
}

/* Milliseconds a frame, over some of them; the card has finished at the end. */
static gdouble
time_frames (Story              *story,
             LrgWorld3DRenderer *renderer,
             GrlRenderTexture   *target,
             gint                width,
             gint                height,
             guint               n,
             const gchar        *clock,
             gdouble            *out_mhz)
{
	gint64  start = 0;
	gdouble sum = 0.0;
	guint   told = 0;
	guint   i;

	for (i = 0; i < n + 2; i++)
	{
		if (i == 2)
		{
			wait_for_card (target);
			start = g_get_monotonic_time ();
		}
		draw (story, renderer, target, width, height);
		if (i >= 2)
		{
			const gdouble mhz = clock_of_card (clock);

			if (mhz > 0.0)
			{
				sum += mhz;
				told++;
			}
		}
	}
	wait_for_card (target);
	*out_mhz = told > 0 ? sum / told : 0.0;
	return (gdouble) (g_get_monotonic_time () - start) / 1e3 / n;
}

/* The same frames with and without the ocean, by turns: what is left is the
 * ocean's. The middle of many short turns, for a card is not alone for long. A
 * card that has less to do runs slower, so times alone say little: with its
 * clock known, what counts is the cycles. */
static int
run_measure (Story              *story,
             LrgWorld3DRenderer *renderer,
             gint                width,
             gint                height,
             const gchar        *clock)
{
	GrlRenderTexture *target = grl_render_texture_new (width, height);
	const gdouble     moments[] = { 3.0, 20.0, 33.0 };
	enum { TURNS = 25, FRAMES = 12 };
	guint             m;

	SetTargetFPS (0);
	for (m = 0; m < G_N_ELEMENTS (moments); m++)
	{
		gdouble with[TURNS], more[TURNS], cycles[TURNS];
		gdouble steps = 0.0;
		guint   n = 0;
		guint   i;

		while (story->time < moments[m])
		{
			const gint64 start = g_get_monotonic_time ();

			step (story);
			steps += (gdouble) (g_get_monotonic_time () - start) / 1e3;
			n++;
		}
		for (i = 0; i < TURNS; i++)
		{
			gdouble fast, slow, without;

			with[i] = time_frames (story, renderer, target, width, height, FRAMES, clock, &fast);
			lrg_component_set_enabled (LRG_COMPONENT (story->ocean), FALSE);
			without = time_frames (story, renderer, target, width, height, FRAMES, clock, &slow);
			more[i] = with[i] - without;
			cycles[i] = (with[i] * fast - without * slow) / 1e3;
			lrg_component_set_enabled (LRG_COMPONENT (story->ocean), TRUE);
		}
		qsort (with, TURNS, sizeof with[0], by_size);
		qsort (more, TURNS, sizeof more[0], by_size);
		qsort (cycles, TURNS, sizeof cycles[0], by_size);
		g_print ("%4.0f s, %dx%d: a frame %.2f ms, %.2f of them the ocean (half of the turns between %.2f and %.2f); a step of the level %.2f ms\n",
		         moments[m], width, height, with[TURNS / 2], more[TURNS / 2], more[TURNS / 4], more[3 * TURNS / 4], n > 0 ? steps / n : 0.0);
		if (clock != NULL)
			g_print ("      the ocean takes %.1f million cycles of the card (half of the turns between %.1f and %.1f): %.2f ms at 2000 MHz\n",
			         cycles[TURNS / 2], cycles[TURNS / 4], cycles[3 * TURNS / 4], cycles[TURNS / 2] / 2.0);
	}
	g_object_unref (target);
	return 0;
}

static int
run_live (Story              *story,
          LrgWorld3DRenderer *renderer)
{
	gfloat   yaw = 0.0f;
	gfloat   pitch = -0.1f;
	gboolean below = FALSE;

	DisableCursor ();
	SetTargetFPS (60);
	while (!WindowShouldClose ())
	{
		const Vector2   mouse = GetMouseDelta ();
		const gfloat    ahead = (IsKeyDown (KEY_W) ? 1.0f : 0.0f) - (IsKeyDown (KEY_S) ? 1.0f : 0.0f);
		const gfloat    aside = (IsKeyDown (KEY_D) ? 1.0f : 0.0f) - (IsKeyDown (KEY_A) ? 1.0f : 0.0f);
		gfloat          look[3];
		gfloat          way[3];
		gfloat          eye[3];
		gfloat          target[3];
		LrgSwimmerState s;
		guint           k;

		yaw -= 0.003f * mouse.x;
		pitch = CLAMP (pitch - 0.003f * mouse.y, -1.5f, 1.5f);
		look[0] = cosf (pitch) * cosf (yaw);
		look[1] = sinf (pitch);
		look[2] = -cosf (pitch) * sinf (yaw);
		if (IsKeyPressed (KEY_C))
			below = !below;
		way[0] = ahead * look[0] + aside * sinf (yaw);
		way[1] = below ? ahead * look[1] + (IsKeyDown (KEY_SPACE) ? 1.0f : 0.0f) : 0.0f;
		way[2] = ahead * look[2] + aside * cosf (yaw);
		g_object_set (story->swimmer, "hold-breath", below, NULL);
		lrg_swimmer_component_steer (story->swimmer, way, IsKeyDown (KEY_LEFT_SHIFT) ? 1.0f : 0.5f);
		if (IsKeyPressed (KEY_E))
			(void) lrg_swimmer_component_climb (story->swimmer);
		lrg_world3d_step (story->world, MIN (GetFrameTime (), 0.1f));
		lrg_swimmer_component_get_eyes (story->swimmer, eye);
		for (k = 0; k < 3; k++)
		{
			eye[k] -= 2.6f * look[k];
			target[k] = eye[k] + look[k];
		}
		eye[1] += 0.3f;
		target[1] += 0.3f;
		aim (story, eye, target, 30.0f);
		lrg_ocean_component_set_focus (story->ocean, eye);
		BeginDrawing ();
		lrg_world3d_renderer_render (renderer, story->world, story->camera, NULL, 0, 0);
		rlDrawRenderBatchActive ();
		lrg_swimmer_get_state (lrg_swimmer_component_get_swimmer (story->swimmer), &s);
		DrawText (TextFormat ("oxygen %.0f %%   urge %.1f   inside %.1f C   strength %.0f %%%s", 100.0 * s.oxygen, s.urge, s.core - 273.15, 100.0 * s.strength,
		                      below ? "   breath held (C)" : ""),
		          20, 20, 20, RAYWHITE);
		EndDrawing ();
	}
	return 0;
}

int
main (int    argc,
      char **argv)
{
	static gchar                 *film = NULL;
	static gchar                 *data = NULL;
	static gdouble                moment = -1.0;
	static gdouble                from = 0.0;
	static gdouble                to = ENDS;
	static gint                   width = 1280;
	static gint                   height = 720;
	static gboolean               measure = FALSE;
	static gchar                 *clock = NULL;
	static gboolean               tell = FALSE;
	static gboolean               license = FALSE;
	static gchar                **rest = NULL;
	const GOptionEntry            entries[] = {
		{ "film", 'f', 0, G_OPTION_ARG_FILENAME, &film, "Write a film to FILE (needs ffmpeg)", "FILE" },
		{ "from", 0, 0, G_OPTION_ARG_DOUBLE, &from, "Where the film begins", "SECONDS" },
		{ "to", 0, 0, G_OPTION_ARG_DOUBLE, &to, "Where it ends", "SECONDS" },
		{ "picture", 'p', 0, G_OPTION_ARG_DOUBLE, &moment, "Write the picture of a moment to a file", "SECONDS" },
		{ "measure", 'm', 0, G_OPTION_ARG_NONE, &measure, "Print what a frame costs", NULL },
		{ "clock", 0, 0, G_OPTION_ARG_FILENAME, &clock, "With --measure: a file that tells the MHz of the card", "FILE" },
		{ "tell", 't', 0, G_OPTION_ARG_NONE, &tell, "Print what happens and draw nothing", NULL },
		{ "width", 0, 0, G_OPTION_ARG_INT, &width, "Of films and pictures", "PIXELS" },
		{ "height", 0, 0, G_OPTION_ARG_INT, &height, "Of films and pictures", "PIXELS" },
		{ "data", 'd', 0, G_OPTION_ARG_FILENAME, &data, "The examples' data", "DIR" },
		{ "license", 0, 0, G_OPTION_ARG_NONE, &license, "Show the license and exit", NULL },
		{ G_OPTION_REMAINING, 0, 0, G_OPTION_ARG_FILENAME_ARRAY, &rest, NULL, "[FILE]" },
		{ NULL, 0, 0, 0, NULL, NULL, NULL }
	};
	g_autoptr(GOptionContext)     context = g_option_context_new ("- a raft in a growing sea");
	g_autoptr(GError)             error = NULL;
	g_autoptr(LrgWorld3DRenderer) renderer = NULL;
	g_autoptr(GrlWindow)          window = NULL;
	Story                         story;
	int                           status;

	g_option_context_add_main_entries (context, entries, NULL);
	if (!g_option_context_parse (context, &argc, &argv, &error))
	{
		g_printerr ("ocean: %s\n", error->message);
		return 2;
	}
	if (license)
	{
		g_print ("%s", license_text);
		return 0;
	}
	if (!lrg_engine_startup (lrg_engine_get_default (), &error))
	{
		g_printerr ("ocean: %s\n", error->message);
		return 2;
	}
	width = CLAMP (width, 64, 7680) & ~1;
	height = CLAMP (height, 64, 4320) & ~1;
	SetTraceLogLevel (LOG_WARNING);
	if (film != NULL || moment >= 0.0 || measure || tell)
		SetConfigFlags (FLAG_WINDOW_HIDDEN);
	window = grl_window_new (width, height, "ocean");
	if (!IsWindowReady ())
	{
		g_printerr ("ocean: no window\n");
		return 1;
	}
	SetTargetFPS (0);
	if (!open_story (&story, data != NULL ? data : "data", film != NULL || moment >= 0.0 || measure || tell, &error))
	{
		g_printerr ("ocean: %s\n", error->message);
		return 1;
	}
	renderer = lrg_world3d_renderer_new ();
	if (film != NULL)
		status = run_film (&story, renderer, film, from, to, width, height);
	else if (moment >= 0.0)
		status = run_picture (&story, renderer, rest != NULL && rest[0] != NULL ? rest[0] : "ocean.png", moment, width, height);
	else if (tell)
		status = run_tell (&story);
	else if (measure)
		status = run_measure (&story, renderer, width, height, clock);
	else
		status = run_live (&story, renderer);
	close_story (&story);
	return status;
}
