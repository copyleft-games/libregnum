/* air-showcase.c - all of the air in one level, on libregnum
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
 * data/air/showcase.rlevel is a flat with one air3d component.  A magazine is
 * fired in its bathroom, heard there and round the corner; a storm presses an old
 * pane in, and curtains, papers and smoke follow the draught; then a main
 * bursts and the corridor floods.  This program only fires, turns the wind up
 * and opens the main: everything else is the level's.
 *
 * The film is made in two passes, so that neither takes long: --sound needs no
 * window and no graphics card, --film draws in a window that is not shown.
 */

#include <libregnum.h>
#include <graylib.h>
#include <raylib.h>
#include <rlgl.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#define RATE   48000u
#define LENGTH 50.0

static const gchar license_text[] =
	"air-showcase - all of the air in one level\n"
	"Copyright 2026 Zach Podbielniak\n"
	"\n"
	"This program is free software: you can redistribute it and/or modify\n"
	"it under the terms of the GNU Affero General Public License as published by\n"
	"the Free Software Foundation, either version 3 of the License, or\n"
	"(at your option) any later version.\n";

/* Where the camera, which is also the ear, is from when on. */
typedef struct
{
	gdouble      from;
	gfloat       eye[2][3];         /* it glides from the first to the second */
	gfloat       target[2][3];
	gfloat       fov;
	const gchar *text;
} Shot;

static const Shot shots[] = {
	{ 0.0, { { 3.72f, 1.78f, 5.92f }, { 3.74f, 1.74f, 5.95f } }, { { 3.05f, 1.3f, 7.7f }, { 3.05f, 1.25f, 7.7f } }, 76.0f,
	  "In the bathroom" },
	{ 8.0, { { 13.35f, 1.6f, 1.95f }, { 13.3f, 1.6f, 2.2f } }, { { 12.7f, 1.45f, 5.2f }, { 12.6f, 1.45f, 5.2f } }, 66.0f,
	  "The same, round the corner" },
	{ 16.0, { { 7.0f, 1.62f, 5.35f }, { 7.25f, 1.6f, 5.3f } }, { { 9.6f, 1.3f, 4.15f }, { 9.6f, 1.25f, 4.2f } }, 68.0f,
	  "A storm of 24 m/s, and a pane of 2 mm" },
	{ 33.0, { { 13.1f, 1.75f, 4.9f }, { 13.0f, 1.65f, 4.9f } }, { { 13.25f, 0.55f, 1.6f }, { 13.25f, 0.4f, 1.9f } }, 66.0f,
	  "A main bursts" },
	{ 41.0, { { 11.4f, 1.55f, 5.3f }, { 11.1f, 1.45f, 5.25f } }, { { 8.4f, 0.2f, 4.75f }, { 8.0f, 0.1f, 4.75f } }, 68.0f,
	  "The water finds its way" }
};

typedef struct
{
	LrgWorld3D         *world;
	LrgLevel           *level;
	LrgAirComponent    *air;
	LrgAirGunComponent *gun;
	LrgEntity3D        *ear;
	LrgAudioMixer      *mixer;      /* of the film; NULL live */
	gdouble             time;
	guint               next;       /* of what happens */
	guint               pulses;
	guint               panes;
} Show;

static void
on_pulse (LrgAirSoundBus *bus,
          LrgAirPulse    *pulse,
          Show           *show)
{
	(void) bus;
	(void) pulse;
	show->pulses++;
}

static void
on_broke (LrgAirPaneComponent *pane,
          gdouble              pressure,
          Show                *show)
{
	(void) pane;
	show->panes++;
	g_print ("%5.2f s: a pane breaks at %.0f Pa\n", show->time, fabs (pressure));
}

/* What happens, and when. */
static void
direct (Show *show)
{
	static const gdouble when[] = { 1.0, 2.2, 3.6, 8.6, 9.0, 10.2, 11.6, 16.5, 32.5 };
	LrgComponent        *main_pipe;

	while (show->next < G_N_ELEMENTS (when) && show->time >= when[show->next])
	{
		switch (show->next++)
		{
		case 0:
		case 4:
			(void) lrg_air_gun_component_fire (show->gun, 1, 0.0);
			break;
		case 1:
		case 5:
			(void) lrg_air_gun_component_fire (show->gun, 2, 0.17);
			break;
		case 2:
		case 6:
			(void) lrg_air_gun_component_fire (show->gun, 0, 0.13);
			break;
		case 3:
			lrg_air_gun_component_reload (show->gun);
			break;
		case 7:
			g_object_set (show->air, "wind-speed", 24.0f, NULL);
			break;
		default:
			main_pipe = lrg_entity3d_get_component (lrg_world3d_find_by_name (show->world, "Main"), LRG_TYPE_LIQUID_SOURCE_COMPONENT);
			g_object_set (main_pipe, "rate", 0.28f, NULL);
			break;
		}
	}
}

static const Shot *
place_camera (Show   *show,
              gfloat *eye,
              gfloat *target)
{
	const Shot *shot = &shots[0];
	gdouble     until = LENGTH;
	gfloat      t;
	gfloat      m[16];
	gfloat      z[3];
	gfloat      x[3];
	gfloat      length;
	guint       i;
	guint       k;

	for (i = 1; i < G_N_ELEMENTS (shots); i++)
	{
		if (show->time < shots[i].from)
		{
			until = shots[i].from;
			break;
		}
		shot = &shots[i];
	}
	t = (gfloat) CLAMP ((show->time - shot->from) / (until - shot->from), 0.0, 1.0);
	for (k = 0; k < 3; k++)
	{
		eye[k] = shot->eye[0][k] + t * (shot->eye[1][k] - shot->eye[0][k]);
		target[k] = shot->target[0][k] + t * (shot->target[1][k] - shot->target[0][k]);
		z[k] = eye[k] - target[k];
	}
	/* the ears are where the camera is and look where it looks */
	length = sqrtf (z[0] * z[0] + z[1] * z[1] + z[2] * z[2]);
	for (k = 0; k < 3; k++)
		z[k] /= length;
	length = sqrtf (z[0] * z[0] + z[2] * z[2]);
	x[0] = z[2] / length;
	x[1] = 0.0f;
	x[2] = -z[0] / length;
	lrg_math3d_identity (m);
	for (k = 0; k < 3; k++)
	{
		m[k] = x[k];
		m[8u + k] = z[k];
		m[12u + k] = eye[k];
	}
	m[4] = z[1] * x[2] - z[2] * x[1];
	m[5] = z[2] * x[0] - z[0] * x[2];
	m[6] = z[0] * x[1] - z[1] * x[0];
	lrg_entity3d_set_local_matrix (show->ear, m);
	return shot;
}

static gboolean
open_show (Show         *show,
           const gchar  *path,
           LrgAirQuality quality,
           const gchar  *microphone,
           gdouble       full_scale,
           gboolean      offline,
           gboolean      sounds,
           GError      **error)
{
	LrgEntity3D         *gun;
	g_autoptr(GPtrArray) panes = NULL;
	gfloat               eye[3];
	gfloat               target[3];
	guint                i;

	show->world = lrg_world3d_new ();
	show->level = lrg_level_load_world3d (path, show->world, error);
	if (show->level == NULL)
		return FALSE;
	show->air = lrg_air_component_find (show->world);
	gun = lrg_world3d_find_by_name (show->world, "Gun");
	if (show->air == NULL || gun == NULL)
	{
		g_set_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA, "%s has no air3d or no Gun", path);
		return FALSE;
	}
	show->gun = LRG_AIR_GUN_COMPONENT (lrg_entity3d_get_component (gun, LRG_TYPE_AIR_GUN_COMPONENT));
	show->ear = lrg_entity3d_new_with_name ("Ears");
	lrg_world3d_add_entity (show->world, show->ear);
	lrg_world3d_set_audio_listener (show->world, show->ear);
	(void) place_camera (show, eye, target);
	g_object_set (show->air, "quality", quality, "microphone", microphone, "sound", sounds, NULL);
	lrg_air_component_set_offline (show->air, offline);
	(void) lrg_air_component_prepare (show->air);
	if (sounds && quality != LRG_AIR_QUALITY_OFF)
	{
		LrgAirSoundComponent *sound = lrg_air_component_get_sound_component (show->air);

		g_object_set (sound, "full-scale", (gfloat) full_scale, NULL);
		if (offline)
		{
			/* nobody plays this one: it is rendered into a file */
			show->mixer = lrg_audio_mixer_new (RATE, 2);
			lrg_air_sound_component_set_mixer (sound, show->mixer);
		}
	}
	g_signal_connect (lrg_air_sound_bus_get (show->world), "sound", G_CALLBACK (on_pulse), show);
	panes = lrg_world3d_get_components_of_type (show->world, LRG_TYPE_AIR_PANE_COMPONENT);
	for (i = 0; i < panes->len; i++)
		g_signal_connect (g_ptr_array_index (panes, i), "broke", G_CALLBACK (on_broke), show);
	return TRUE;
}

static void
close_show (Show *show)
{
	g_clear_object (&show->ear);
	g_clear_object (&show->world);
	g_clear_object (&show->level);
	g_clear_object (&show->mixer);
}

static void
step (Show *show)
{
	direct (show);
	lrg_world3d_step (show->world, 1.0f / 60.0f);
	show->time += 1.0 / 60.0;
}

/* The loudest 50 ms of a stretch, against a sample of 1. */
static gdouble
loudest (const gfloat *x,
         gdouble       from,
         gdouble       to)
{
	const gsize n = RATE / 20u;
	gsize       at;
	gdouble     most = 1e-12;

	for (at = (gsize) (from * RATE); at + n <= (gsize) (to * RATE); at += n / 2u)
	{
		gdouble sum = 0.0;
		gsize   i;

		for (i = 0; i < 2u * n; i++)
			sum += (gdouble) x[2u * at + i] * x[2u * at + i];
		most = MAX (most, sum / (2.0 * (gdouble) n));
	}
	return 10.0 * log10 (most);
}

static int
write_sound (const gchar  *path,
             const gchar  *level,
             LrgAirQuality quality,
             const gchar  *microphone,
             gdouble       full_scale,
             gdouble       seconds)
{
	g_autoptr(GError)      error = NULL;
	g_autoptr(LrgWaveData) wave = NULL;
	g_autofree gfloat     *x = NULL;
	Show                   show = { NULL };
	const guint            frames = (guint) (seconds * 60.0 + 0.5);
	const gint64           start = g_get_monotonic_time ();
	guint                  i;

	if (!open_show (&show, level, quality, microphone, full_scale, TRUE, TRUE, &error))
	{
		g_printerr ("air-showcase: %s\n", error->message);
		return 1;
	}
	x = g_new0 (gfloat, (gsize) frames * RATE / 60u * 2u);
	for (i = 0; i < frames; i++)
	{
		gfloat eye[3];
		gfloat target[3];

		(void) place_camera (&show, eye, target);
		step (&show);
		{
			gsize              n = 0;
			g_autofree gfloat *part = lrg_audio_mixer_render (show.mixer, RATE / 60u, &n);

			memcpy (x + (gsize) i * RATE / 60u * 2u, part, MIN (n, RATE / 60u * 2u) * sizeof (gfloat));
		}
		if (i % 300u == 299u)
		{
			LrgAirFlow *flow = lrg_air_flow_component_get_flow (lrg_air_component_get_flow_component (show.air));
			gfloat      v[3];

			lrg_air_flow_get_velocity (eye, v, flow);
			g_print ("%5.1f s of sound after %.0f s: %u sounds so far, %u at the moment, air of %.1f m/s at the ear\n", show.time,
			         (gdouble) (g_get_monotonic_time () - start) * 1e-6, show.pulses,
			         lrg_air_sound_get_n_playing (lrg_air_sound_component_get_sound (lrg_air_component_get_sound_component (show.air))),
			         sqrt (v[0] * v[0] + v[1] * v[1] + v[2] * v[2]));
		}
	}
	for (i = 0; i < G_N_ELEMENTS (shots); i++)
	{
		const gdouble to = MIN (i + 1u < G_N_ELEMENTS (shots) ? shots[i + 1u].from : LENGTH, seconds);

		if (to > shots[i].from)
			g_print ("%-42s loudest 50 ms %6.1f dB of full scale\n", shots[i].text, loudest (x, shots[i].from, to));
	}
	wave = lrg_wave_data_new_from_samples (RATE, 32, 2, (const guint8 *) x, (gsize) frames * RATE / 60u * 2u * sizeof (gfloat));
	if (wave == NULL || !lrg_wave_data_export_wav (wave, path, &error))
	{
		g_printerr ("air-showcase: cannot write %s: %s\n", path, error != NULL ? error->message : "no samples");
		return 1;
	}
	close_show (&show);
	return 0;
}

/* ==========================================================================
 * Pictures
 * ========================================================================== */

static LrgCamera3D *
make_camera (Show        *show,
             const Shot **out_shot)
{
	LrgCamera3D *camera = lrg_camera3d_new ();
	gfloat       eye[3];
	gfloat       target[3];

	*out_shot = place_camera (show, eye, target);
	lrg_camera3d_set_position_xyz (camera, eye[0], eye[1], eye[2]);
	lrg_camera3d_set_target_xyz (camera, target[0], target[1], target[2]);
	lrg_camera3d_set_fovy (camera, (*out_shot)->fov);
	return camera;
}

static int
show_pictures (const gchar  *film,
               const gchar  *with_sound,
               const gchar  *pictures,
               const gchar  *level,
               LrgAirQuality quality,
               const gchar  *microphone,
               gdouble       full_scale,
               gdouble       seconds,
               gint          width,
               gint          height,
               guint         rate)
{
	g_autoptr(GError)             error = NULL;
	g_autoptr(GrlWindow)          window = NULL;
	g_autoptr(LrgWorld3DRenderer) renderer = NULL;
	g_autofree gchar             *directory = g_path_get_dirname (level);
	const gboolean                live = film == NULL && pictures == NULL;
	Show                          show = { NULL };
	FILE                         *pipe = NULL;
	gdouble                       spent[2] = { 0.0, 0.0 };
	guint                         frame;

	SetTraceLogLevel (LOG_WARNING);
	if (!live)
		SetConfigFlags (FLAG_WINDOW_HIDDEN);
	window = grl_window_new (width, height, "air-showcase");
	if (!IsWindowReady ())
	{
		g_printerr ("air-showcase: no window\n");
		return 1;
	}
	if (live)
		grl_window_set_target_fps (window, 60);
	if (!open_show (&show, level, quality, microphone, full_scale, !live, live, &error))
	{
		g_printerr ("air-showcase: %s\n", error->message);
		return 1;
	}
	renderer = lrg_world3d_renderer_new ();
	lrg_world3d_renderer_set_base_dir (renderer, directory);
	if (pictures != NULL)
		g_mkdir_with_parents (pictures, 0755);
	for (frame = 0; live ? !grl_window_should_close (window) && show.time < LENGTH : (gdouble) frame < seconds * 60.0; frame++)
	{
		const Shot            *shot;
		g_autoptr(LrgCamera3D) camera = make_camera (&show, &shot);
		const gboolean         keep = film != NULL ? frame % (60u / rate) == 0 : pictures != NULL && frame % 60u == 30u;
		gint64                 start = g_get_monotonic_time ();

		step (&show);
		spent[0] += (gdouble) (g_get_monotonic_time () - start) * 1e-3;
		if (!live && !keep)
			continue;
		start = g_get_monotonic_time ();
		grl_window_begin_drawing (window);
		lrg_world3d_renderer_render (renderer, show.world, camera, NULL, 0, 0);
		rlDrawRenderBatchActive ();
		DrawRectangle (0, height - height / 14, width, height / 14, (Color) { 0, 0, 0, 120 });
		DrawText (shot->text, width / 40, height - height / 14 + height / 50, height / 32, (Color) { 240, 238, 230, 255 });
		rlDrawRenderBatchActive ();
		if (keep)
		{
			Image image = LoadImageFromScreen ();

			ImageFormat (&image, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8);
			if (film != NULL && pipe == NULL)
			{
				g_autofree gchar *quoted = g_shell_quote (film);
				g_autofree gchar *sound = with_sound != NULL ? g_shell_quote (with_sound) : NULL;
				g_autofree gchar *input = sound != NULL ? g_strdup_printf ("-i %s -c:a aac -b:a 256k -shortest", sound) : g_strdup ("");
				g_autofree gchar *command = g_strdup_printf ("ffmpeg -loglevel error -y -f rawvideo -pix_fmt rgba -s %dx%d -r %u -i - %s "
				                                             "-vf 'crop=trunc(iw/2)*2:trunc(ih/2)*2' -c:v libx264 -preset veryfast "
				                                             "-crf 19 -pix_fmt yuv420p %s", image.width, image.height, rate, input, quoted);

				pipe = popen (command, "w");
			}
			if (pipe != NULL)
				(void) fwrite (image.data, 4, (gsize) image.width * (gsize) image.height, pipe);
			if (pictures != NULL)
			{
				g_autofree gchar *path = g_strdup_printf ("%s/show-%04.1f.png", pictures, show.time);

				ExportImage (image, path);
			}
			UnloadImage (image);
		}
		grl_window_end_drawing (window);
		spent[1] += (gdouble) (g_get_monotonic_time () - start) * 1e-3;
	}
	if (pipe != NULL)
		pclose (pipe);
	g_print ("%u steps: %.2f ms a step of the level, %.2f ms of drawing for each; %u sounds, %u panes\n", frame, spent[0] / frame,
	         spent[1] / frame, show.pulses, show.panes);
	lrg_world3d_renderer_release (renderer);
	g_clear_object (&renderer);
	close_show (&show);
	return 0;
}

/* ==========================================================================
 * What it costs
 * ========================================================================== */

/* The library draws with OpenGL already: this waits until the card is done. */
extern void glFinish (void);

static gint
by_size (gconstpointer a,
         gconstpointer b)
{
	const gdouble x = *(const gdouble *) a;
	const gdouble y = *(const gdouble *) b;

	return x < y ? -1 : x > y;
}

/* Frames of a game, live, with and without air, while everything happens. */
static int
measure (const gchar  *level,
         gint          width,
         gint          height,
         const gchar  *render)
{
	static const LrgAirQuality    qualities[] = { LRG_AIR_QUALITY_OFF, LRG_AIR_QUALITY_LOW, LRG_AIR_QUALITY_MEDIUM, LRG_AIR_QUALITY_HIGH };
	g_autoptr(GrlWindow)          window = NULL;
	g_autofree gchar             *directory = g_path_get_dirname (level);
	g_autoptr(GEnumClass)         looks_class = g_type_class_ref (LRG_TYPE_RENDER_QUALITY_LEVEL);
	const GEnumValue             *level_of_looks;
	guint                         q;

	SetTraceLogLevel (LOG_WARNING);
	SetConfigFlags (FLAG_WINDOW_HIDDEN);
	window = grl_window_new (width, height, "air-showcase");
	if (!IsWindowReady ())
		return 1;
	level_of_looks = g_enum_get_value_by_nick (looks_class, render);
	if (level_of_looks == NULL)
	{
		g_printerr ("air-showcase: there is no render quality %s\n", render);
		return 1;
	}
	g_print ("%d x %d, render quality %s\n", width, height, render);
	g_print ("ms a frame, the card's work and one block of sound with it; of it the level's step, and of that the air\n"
	         "%-8s | %23s | %15s | %15s | %15s | %27s |\n%-8s | %7s %7s %7s | %7s %7s | %7s %7s | %7s %7s | %6s %6s %6s %6s | %s\n",
	         "", "shots, storm, water", "level: shots", "storm", "water", "air", "air", "median", "99 %", "worst", "median", "worst",
	         "median", "worst", "median", "worst", "grid", "flow", "smoke", "sound", "thrift");
	/* the first run warms up shaders and caches and is not shown */
	for (q = 0; q <= G_N_ELEMENTS (qualities); q++)
	{
		const LrgAirQuality           quality = qualities[q == 0 ? 0 : q - 1u];
		g_autoptr(GError)             error = NULL;
		g_autoptr(GEnumClass)         klass = g_type_class_ref (LRG_TYPE_AIR_QUALITY);
		g_autoptr(LrgWorld3DRenderer) renderer = lrg_world3d_renderer_new ();
		g_autoptr(LrgRenderQuality)   looks = lrg_render_quality_new ((LrgRenderQualityLevel) level_of_looks->value);
		g_autoptr(GArray)             took = g_array_new (FALSE, FALSE, sizeof (gdouble));
		Show                          show = { NULL };
		GArray                       *steps[3];
		gdouble                       cost[4] = { 0.0, 0.0, 0.0, 0.0 };
		guint                         n = 0;
		guint                         i;

		for (i = 0; i < 3; i++)
			steps[i] = g_array_new (FALSE, FALSE, sizeof (gdouble));
		if (!open_show (&show, level, quality, NULL, 120.0, FALSE, TRUE, &error))
		{
			g_printerr ("air-showcase: %s\n", error->message);
			return 1;
		}
		lrg_world3d_renderer_set_base_dir (renderer, directory);
		lrg_world3d_renderer_set_quality (renderer, looks);
		if (quality != LRG_AIR_QUALITY_OFF)
		{
			show.mixer = lrg_audio_mixer_new (RATE, 2);
			lrg_air_sound_component_set_mixer (lrg_air_component_get_sound_component (show.air), show.mixer);
		}
		/* shots in the second second, the storm in the fourth, water in the sixth */
		for (i = 0; i < 540; i++)
		{
			const Shot            *shot;
			g_autoptr(LrgCamera3D) camera = NULL;
			gint64                 start;
			gdouble                ms;

			if (i == 60 || i == 90)
				(void) lrg_air_gun_component_fire (show.gun, i == 60 ? 2 : 0, 0.13);
			if (i == 210)
			{
				show.time = 20.0;
				g_object_set (show.air, "wind-speed", 24.0f, NULL);
			}
			if (i == 360)
			{
				show.time = 40.0;
				g_object_set (lrg_entity3d_get_component (lrg_world3d_find_by_name (show.world, "Main"), LRG_TYPE_LIQUID_SOURCE_COMPONENT),
				              "rate", 0.28f, NULL);
			}
			camera = make_camera (&show, &shot);
			start = g_get_monotonic_time ();
			lrg_world3d_step (show.world, 1.0f / 60.0f);
			ms = (gdouble) (g_get_monotonic_time () - start) * 1e-3;
			if (i >= 60)
				g_array_append_val (steps[i < 210 ? 0 : i < 360 ? 1 : 2], ms);
			if (show.mixer != NULL)
			{
				/* as an audio device would, on its own time */
				const gint64       begun = g_get_monotonic_time ();
				gsize              n_samples = 0;
				g_autofree gfloat *part = lrg_audio_mixer_render (show.mixer, RATE / 60u, &n_samples);

				start += g_get_monotonic_time () - begun;
			}
			grl_window_begin_drawing (window);
			lrg_world3d_renderer_render (renderer, show.world, camera, NULL, 0, 0);
			rlDrawRenderBatchActive ();
			grl_window_end_drawing (window);
			glFinish ();
			ms = (gdouble) (g_get_monotonic_time () - start) * 1e-3;
			if (i >= 30)
				g_array_append_val (took, ms);
			if (i % 30u == 29u && quality != LRG_AIR_QUALITY_OFF)
			{
				gdouble one[4];
				guint   k;

				(void) lrg_air_component_get_cost (show.air, &one[0], &one[1], &one[2], &one[3]);
				for (k = 0; k < 4; k++)
					cost[k] += one[k];
				n++;
			}
			/* a game waits for its next frame, and the threads catch up */
			{
				const gint64 left = 16667 - (g_get_monotonic_time () - start);

				if (left > 0)
					g_usleep ((gulong) left);
			}
		}
		g_array_sort (took, by_size);
		n = MAX (n, 1u);
		for (i = 0; i < 3; i++)
			g_array_sort (steps[i], by_size);
#define AT(array, share) g_array_index (array, gdouble, (guint) (((array)->len - 1u) * (share)))
		if (q > 0)
			g_print ("%-8s | %7.2f %7.2f %7.2f | %7.2f %7.2f | %7.2f %7.2f | %7.2f %7.2f | %6.2f %6.2f %6.2f %6.2f | %u\n",
			         g_enum_get_value (klass, (gint) quality)->value_nick, AT (took, 0.5), AT (took, 0.99), AT (took, 1.0),
			         AT (steps[0], 0.5), AT (steps[0], 1.0), AT (steps[1], 0.5), AT (steps[1], 1.0), AT (steps[2], 0.5), AT (steps[2], 1.0),
			         cost[0] / n, cost[1] / n, cost[2] / n, cost[3] / n, lrg_air_component_get_thrift (show.air));
#undef AT
		for (i = 0; i < 3; i++)
			g_array_unref (steps[i]);
		lrg_world3d_renderer_release (renderer);
		close_show (&show);
	}
	return 0;
}

int
main (int   argc,
      char *argv[])
{
	g_autoptr(GOptionContext) context = g_option_context_new ("- shots, a storm and a flood in a flat");
	g_autoptr(GEnumClass)     klass = NULL;
	g_autoptr(GError)         error = NULL;
	g_autofree gchar         *film = NULL;
	g_autofree gchar         *sound = NULL;
	g_autofree gchar         *with_sound = NULL;
	g_autofree gchar         *pictures = NULL;
	g_autofree gchar         *level = NULL;
	g_autofree gchar         *quality = NULL;
	g_autofree gchar         *microphone = NULL;
	g_autofree gchar         *render = NULL;
	const GEnumValue         *chosen;
	gdouble                   seconds = LENGTH;
	gdouble                   full_scale = 150.0;
	gint                      width = 1280;
	gint                      height = 720;
	gint                      rate = 30;
	gboolean                  costs = FALSE;
	gboolean                  license = FALSE;
	const GOptionEntry        entries[] = {
		{ "sound", 's', 0, G_OPTION_ARG_FILENAME, &sound, "Write the sound to FILE.wav; needs no window", "FILE" },
		{ "film", 'f', 0, G_OPTION_ARG_FILENAME, &film, "Write a film to FILE.mp4 (needs ffmpeg)", "FILE" },
		{ "with-sound", 'w', 0, G_OPTION_ARG_FILENAME, &with_sound, "The file of --sound to put into --film", "FILE" },
		{ "pictures", 'p', 0, G_OPTION_ARG_FILENAME, &pictures, "Write a picture a second to DIR", "DIR" },
		{ "measure", 'm', 0, G_OPTION_ARG_NONE, &costs, "Show what frames cost with and without air", NULL },
		{ "render", 'r', 0, G_OPTION_ARG_STRING, &render, "Render quality of --measure (photoreal)", "NAME" },
		{ "quality", 'q', 0, G_OPTION_ARG_STRING, &quality, "Of the air: off, low, medium, high, ultra (high)", "NAME" },
		{ "microphone", 0, 0, G_OPTION_ARG_STRING, &microphone, "body-camera, phone, measuring, ear (none: one plain gain)", "NAME" },
		{ "full-scale", 0, 0, G_OPTION_ARG_DOUBLE, &full_scale, "dB of a full sample without a microphone (150)", "DB" },
		{ "seconds", 't', 0, G_OPTION_ARG_DOUBLE, &seconds, "How long (50)", "S" },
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
		"  air-showcase                                  # live, in a window\n"
		"  air-showcase --sound /tmp/show.wav\n"
		"  air-showcase --film /tmp/show.mp4 --with-sound /tmp/show.wav\n"
		"  air-showcase --measure --width 1920 --height 1080\n");
	if (!g_option_context_parse (context, &argc, &argv, &error))
	{
		g_printerr ("air-showcase: %s\n", error->message);
		return 1;
	}
	if (license)
	{
		g_print ("%s", license_text);
		return 0;
	}
	klass = g_type_class_ref (LRG_TYPE_AIR_QUALITY);
	chosen = g_enum_get_value_by_nick (klass, quality != NULL ? quality : "high");
	if (chosen == NULL || (rate != 60 && rate != 30 && rate != 20) || seconds <= 0.0)
	{
		g_printerr ("air-showcase: see --help for what --quality, --rate and --seconds can be\n");
		return 1;
	}
	if (!lrg_engine_startup (lrg_engine_get_default (), &error))
	{
		g_printerr ("air-showcase: %s\n", error->message);
		return 1;
	}
	lrg_registry_register_builtin (lrg_engine_get_registry (lrg_engine_get_default ()));
	if (level == NULL)
		level = g_strdup (g_file_test ("data/air/showcase.rlevel", G_FILE_TEST_EXISTS) ? "data/air/showcase.rlevel"
		                                                                               : "examples/data/air/showcase.rlevel");
	if (costs)
		return measure (level, width, height, render != NULL ? render : "photoreal");
	if (sound != NULL)
		return write_sound (sound, level, (LrgAirQuality) chosen->value, microphone, full_scale, seconds);
	return show_pictures (film, with_sound, pictures, level, (LrgAirQuality) chosen->value, microphone, full_scale, seconds, width, height,
	                      (guint) rate);
}
