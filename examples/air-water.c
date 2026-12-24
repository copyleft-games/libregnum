/* air-water.c - air and liquid joined, on libregnum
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
 * data/bond/works.rlevel is an ordinary level with one bond3d.  This program opens
 * taps and valves, lets the bell down and moves the camera; the rest follows.
 *
 *   air-water                         in a window
 *   air-water --film works.mp4        a film of it with its sound (needs ffmpeg)
 *   air-water --picture 20 one.png    one moment
 *   air-water --numbers               no pictures: what the gauges say
 */

#include <libregnum.h>
#include <graylib.h>
#include <raylib.h>
#include <rlgl.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#define WIDTH      1280
#define HEIGHT     720
#define RATE       48000u
#define FULL_SCALE 90.0f        /* dB of a full sample, the same for the whole film */
#define N_BUBBLES  96u

static const gchar license_text[] =
	"air-water - air and liquid joined\n"
	"Copyright 2026 Zach Podbielniak\n"
	"\n"
	"This program is free software: you can redistribute it and/or modify\n"
	"it under the terms of the GNU Affero General Public License as published by\n"
	"the Free Software Foundation, either version 3 of the License, or\n"
	"(at your option) any later version.\n";

/* From when on the camera is where, and how many steps go by for a frame. */
typedef struct
{
	gdouble      from;            /* s of the film */
	gfloat       eye[3];
	gfloat       target[3];
	gfloat       fov;
	guint        steps;
	const gchar *title;
} Shot;

static const Shot shots[] = {
	{ 0.0, { 11.8f, 1.7f, 4.4f }, { 11.75f, 0.9f, 0.0f }, 44.0f, 2, "A siphon, once it is full, runs by itself: 1.3 m of head over a rim" },
	{ 9.0, { -1.9f, 1.9f, 7.0f }, { -1.6f, 1.6f, 0.0f }, 42.0f, 3, "A closed cabin is flooded from below: its air holds the water back" },
	{ 23.0, { -2.3f, 2.4f, 5.2f }, { -2.0f, 1.9f, 0.0f }, 42.0f, 2, "A valve in the roof is opened" },
	{ 33.0, { 2.4f, 2.5f, 7.2f }, { 1.9f, 2.2f, 0.0f }, 44.0f, 2, "A bell is let down: Boyle's law" },
	{ 45.0, { 7.2f, 2.3f, 5.6f }, { 7.0f, 0.9f, -0.2f }, 44.0f, 1, "Crude oil burns on water: a millimetre thin it would go out" },
	{ 56.0, { 16.3f, 1.55f, 3.6f }, { 16.5f, 1.3f, 0.0f }, 44.0f, 20, "A kettle on a cold day: 20 times as fast" }
};
#define FILM_END 71.0

typedef struct
{
	LrgWorld3D       *world;
	LrgLevel         *level;
	LrgBondComponent *bond;
	LrgEntity3D      *ear;
	LrgAudioMixer    *mixer;
	LrgEntity3D      *bubbles[N_BUBBLES];
	gdouble           water;       /* s that have gone by in the level */
	gfloat            bell;        /* m it has been let down */
} Works;

static LrgComponent *
part (Works       *works,
      const gchar *name,
      GType        type)
{
	LrgEntity3D  *entity = lrg_world3d_find_by_name (works->world, name);
	LrgComponent *found = entity != NULL ? lrg_entity3d_get_component (entity, type) : NULL;

	if (found == NULL)
		g_error ("air-water: the level has no \"%s\"", name);
	return found;
}

/* From when on the level has to run to be right at @time: the things in it do not know of
 * each other, and only the bell needs the basin that was filled before. */
static gdouble
begins_at (gdouble time)
{
	return time >= 56.0 ? 56.0 : time >= 45.0 ? 45.0 : time >= 9.0 ? 9.0 : 0.0;
}

static const Shot *
shot_at (gdouble time)
{
	guint i = G_N_ELEMENTS (shots);

	while (i > 1u && shots[i - 1u].from > time)
		i--;
	return &shots[i - 1u];
}

/* Particles for an entity that has a place for them. */
static gboolean
dress (Works        *works,
       const gchar  *data,
       const gchar  *name,
       const gchar  *file,
       GError      **error)
{
	g_autofree gchar            *path = g_build_filename (data, "bond", file, NULL);
	g_autoptr(LrgParticleAsset)  asset = lrg_particle_asset_new_from_file (path, error);

	if (asset == NULL)
		return FALSE;
	g_object_set (part (works, name, LRG_TYPE_PARTICLE_COMPONENT), "asset", asset, NULL);
	return TRUE;
}

static gboolean
works_open (Works        *works,
            const gchar  *data,
            gboolean      sound,
            GError      **error)
{
	g_autofree gchar *path = g_build_filename (data, "bond", "works.rlevel", NULL);
	guint             i;

	memset (works, 0, sizeof *works);
	works->world = lrg_world3d_new ();
	works->level = lrg_level_load_world3d (path, works->world, error);
	if (works->level == NULL)
		return FALSE;
	if (!dress (works, data, "Flames", "flames.rparticles", error) || !dress (works, data, "Steam", "steam.rparticles", error))
		return FALSE;
	lrg_world3d_ensure_physics (works->world);
	works->bond = lrg_bond_component_find (works->world);
	works->ear = lrg_entity3d_new_with_name ("Ears");
	lrg_world3d_add_entity (works->world, works->ear);
	lrg_world3d_set_audio_listener (works->world, works->ear);
	if (sound)
	{
		g_autoptr(LrgAirSoundComponent) hears = g_object_new (LRG_TYPE_AIR_SOUND_COMPONENT, "size-x", 27.0f, "size-y", 6.5f, "size-z", 14.0f,
		                                                      "cell", 0.25f, "live-cell", 0.0f, "full-scale", FULL_SCALE, NULL);
		g_autoptr(LrgEntity3D)          place = lrg_entity3d_new_with_name ("Sound");
		const gfloat                    at[3] = { 7.5f, -0.5f, 2.0f };

		works->mixer = lrg_audio_mixer_new (RATE, 2);
		lrg_air_sound_component_set_mixer (hears, works->mixer);
		lrg_entity3d_add_component (place, LRG_COMPONENT (hears));
		lrg_entity3d_set_position (place, at);
		lrg_world3d_add_entity (works->world, place);
	}
	/* bubbles to look at */
	for (i = 0; i < N_BUBBLES; i++)
	{
		g_autoptr(LrgMeshRendererComponent) ball = lrg_mesh_renderer_component_new_primitive (LRG_PRIMITIVE_ICO_SPHERE);
		g_autoptr(LrgAirSurfaceComponent)   soft = lrg_air_surface_component_new (NULL);

		g_object_set (ball, "radius", 1.0f, "color-r", 0.85f, "color-g", 0.95f, "color-b", 1.0f, "color-a", 0.55f, "roughness", 0.05f, NULL);
		lrg_air_surface_component_set_solid (soft, FALSE);
		works->bubbles[i] = lrg_entity3d_new ();
		lrg_entity3d_add_component (works->bubbles[i], LRG_COMPONENT (ball));
		lrg_entity3d_add_component (works->bubbles[i], LRG_COMPONENT (soft));
		lrg_entity3d_set_visible (works->bubbles[i], FALSE);
		lrg_world3d_add_entity (works->world, works->bubbles[i]);
	}
	(void) lrg_liquid_component_prepare (LRG_LIQUID_COMPONENT (part (works, "Water", LRG_TYPE_LIQUID_COMPONENT)));
	return TRUE;
}

static void
works_close (Works *works)
{
	guint i;

	for (i = 0; i < N_BUBBLES; i++)
		g_clear_object (&works->bubbles[i]);
	g_clear_object (&works->ear);
	g_clear_object (&works->world);
	g_clear_object (&works->level);
	g_clear_object (&works->mixer);
}

static void
move_by (Works       *works,
         const gchar *name,
         gfloat       up)
{
	LrgEntity3D *entity = lrg_world3d_find_by_name (works->world, name);
	gfloat       at[3];

	lrg_entity3d_get_world_position (entity, at);
	at[1] += up;
	lrg_entity3d_set_world_position (entity, at);
}

/* What somebody does there, by the clock of the film. */
static void
direct (Works  *works,
        gdouble time,
        gfloat  step)
{
	const gfloat down = (gfloat) CLAMP ((time - 34.0) / 7.0, 0.0, 1.0) * 3.3f;

	g_object_set (part (works, "Siphon", LRG_TYPE_PIPE_COMPONENT), "open", time >= 1.5 ? 1.0f : 0.0f, NULL);
	g_object_set (part (works, "Main", LRG_TYPE_LIQUID_SOURCE_COMPONENT), "rate", time >= 9.0 && time < 33.0 && works->water < 200.0 ? 2.0f : 0.0f, NULL);
	g_object_set (part (works, "Vent", LRG_TYPE_PIPE_COMPONENT), "open", time >= 24.0 ? 1.0f : 0.0f, NULL);
	g_object_set (part (works, "Oil", LRG_TYPE_BOND_SOURCE_COMPONENT), "rate", time >= 45.0 && time < 46.3 ? 3500.0f : 0.0f, "lit",
	              time >= 47.0 && time < 48.0, NULL);
	g_object_set (part (works, "Diver", LRG_TYPE_BOND_SOURCE_COMPONENT), "rate", time >= 37.0 && time < 45.0 ? 8.0f : 0.0f, NULL);
	g_object_set (part (works, "Kettle", LRG_TYPE_VESSEL_COMPONENT), "watts", time >= 55.0 ? 3000.0f : 0.0f, NULL);
	/* the basin is out of sight by then, and 20 times as fast it would cost the most */
	if (time >= 56.0)
		lrg_component_set_enabled (part (works, "Water", LRG_TYPE_LIQUID_COMPONENT), FALSE);
	if (down > works->bell)
	{
		static const gchar *const parts[] = { "Bell", "Bell glass", "Bell rim", "Bell top", "Bell rope" };
		guint                     i;

		for (i = 0; i < G_N_ELEMENTS (parts); i++)
			move_by (works, parts[i], works->bell - down);
		works->bell = down;
	}
	(void) step;
}

/* Stops the main when the basin is full. */
static gdouble
basin_level (Works *works)
{
	LrgLiquidFlow  *flow = lrg_liquid_component_get_flow (LRG_LIQUID_COMPONENT (part (works, "Water", LRG_TYPE_LIQUID_COMPONENT)));
	const gfloat    at[3] = { 0.3f, 0.5f, 0.0f };
	LrgLiquidSample s;

	return flow != NULL && lrg_liquid_field_sample (LRG_LIQUID_FIELD (flow), at, &s) ? s.surface : 0.0;
}

static void
show_bubbles (Works *works)
{
	guint         n;
	const gfloat *b = lrg_bond_get_bubbles (lrg_bond_component_get_bond (works->bond), &n);
	guint         i;

	for (i = 0; i < N_BUBBLES; i++)
	{
		/* some of each cloud, each at its place in it */
		const guint   cloud = n > 0 ? i % (n / 6u) : 0;
		const gboolean on = n > 0 && i < 4u * (n / 6u);

		lrg_entity3d_set_visible (works->bubbles[i], on);
		if (on)
		{
			const gfloat *c = b + 6u * cloud;
			const gfloat  turn = 2.4f * (gfloat) i;
			const gfloat  off = c[3] * 0.8f * sqrtf ((gfloat) (i % 7u) / 7.0f);
			const gfloat  at[3] = { c[0] + off * cosf (turn), c[1] + 0.05f * sinf (5.0f * turn), c[2] + off * sinf (turn) };
			const gfloat  size = MAX (0.5f * c[4], 0.008f);

			lrg_entity3d_set_position (works->bubbles[i], at);
			lrg_entity3d_set_scale_xyz (works->bubbles[i], size, 0.7f * size, size);
		}
	}
}

/* A frame of the film. */
static void
works_step (Works   *works,
            gdouble  time)
{
	const Shot *shot = shot_at (time);
	gfloat      m[3];
	guint       i;

	direct (works, time, 1.0f / 60.0f);
	if (basin_level (works) > 2.8)
		g_object_set (part (works, "Main", LRG_TYPE_LIQUID_SOURCE_COMPONENT), "rate", 0.0f, NULL);
	memcpy (m, shot->eye, sizeof m);
	lrg_entity3d_set_position (works->ear, m);
	for (i = 0; i < shot->steps; i++)
		lrg_world3d_step (works->world, 1.0f / 60.0f);
	works->water += shot->steps / 60.0;
	lrg_world3d_update (works->world, 1.0f / 60.0f);
	show_bubbles (works);
}

static void
gauges (Works       *works,
        const Shot  *shot,
        gchar       *out,
        gsize        size)
{
	LrgAirFlowComponent *air = lrg_air_flow_component_find (works->world);
	LrgAirFlow          *flow = air != NULL ? lrg_air_flow_component_get_flow (air) : NULL;
	const guint          n = (guint) (shot - shots);
	LrgBondVessel        v;
	LrgBondVessel        w;
	LrgBondFlow          f;
	LrgAirSample         s;
	const gfloat         cabin[3] = { -2.0f, 2.35f, -0.5f };
	const gfloat         kitchen[3] = { 16.5f, 2.2f, -1.5f };

	*out = '\0';
	if (n == 0 && lrg_vessel_component_get_state (LRG_VESSEL_COMPONENT (part (works, "Tank", LRG_TYPE_VESSEL_COMPONENT)), &v)
	    && lrg_vessel_component_get_state (LRG_VESSEL_COMPONENT (part (works, "Can", LRG_TYPE_VESSEL_COMPONENT)), &w)
	    && lrg_pipe_component_get_flow (LRG_PIPE_COMPONENT (part (works, "Siphon", LRG_TYPE_PIPE_COMPONENT)), &f))
		g_snprintf (out, size, "%.2f l/s   %.0f l above, %.0f l below", 1e3 * f.liquid, 1e3 * v.liquid_volume, 1e3 * w.liquid_volume);
	else if ((n == 1 || n == 2) && flow != NULL && lrg_air_flow_sample (flow, cabin, &s)
	         && lrg_pipe_component_get_flow (LRG_PIPE_COMPONENT (part (works, "Vent", LRG_TYPE_PIPE_COMPONENT)), &f))
	{
		LrgLiquidFlow  *floors = lrg_liquid_component_get_flow (LRG_LIQUID_COMPONENT (part (works, "Water", LRG_TYPE_LIQUID_COMPONENT)));
		const gfloat    in[3] = { -2.8f, 1.05f, -0.8f };
		LrgLiquidSample l;
		gdouble         high = 0.0;

		if (floors != NULL && lrg_liquid_field_sample (LRG_LIQUID_FIELD (floors), in, &l) && l.surface > 1.0f)
			high = l.surface - 1.0f;
		g_snprintf (out, size, "basin %.2f m   in the cabin %.2f m, %.0f hPa, vent %.0f g/s", basin_level (works), high, 1e-2 * s.pressure, 1e3 * f.gas);
	}
	else if (n == 3 && lrg_vessel_component_get_state (LRG_VESSEL_COMPONENT (part (works, "Bell", LRG_TYPE_VESSEL_COMPONENT)), &v))
		g_snprintf (out, size, "mouth %.2f m under water   %.0f hPa   air %.0f %%   lifts %.0f kg", MAX (basin_level (works) - (gdouble) v.position[1], 0.0),
		            1e-2 * v.air.pressure, 100.0 * v.gas_volume / (v.area * v.height), MAX (v.lift, 0.0) / 9.81);
	else if (n == 4)
	{
		GArray *all = lrg_bond_get_slicks (lrg_bond_component_get_bond (works->bond));

		if (all->len > 0)
		{
			const LrgBondSlick *one = &g_array_index (all, LrgBondSlick, 0);

			g_snprintf (out, size, "%.1f kg, %.1f mm thick, %.1f m across   %.2f MW", one->mass, 1e3 * one->thickness, 2.0 * one->radius, 1e-6 * one->fire);
		}
	}
	else if (n == 5 && flow != NULL && lrg_air_flow_sample (flow, kitchen, &s)
	         && lrg_vessel_component_get_state (LRG_VESSEL_COMPONENT (part (works, "Kettle", LRG_TYPE_VESSEL_COMPONENT)), &v))
	{
		g_autoptr(LrgVolatility) water = lrg_volatility_new_preset (NULL);

		g_snprintf (out, size, "water %.0f \302\260C, %.2f l   air %.0f \302\260C, %.0f %% humid   window %.0f %% white", v.temperature - 273.15,
		            1e3 * v.liquid_volume, s.temperature - 273.15,
		            100.0 * lrg_air_sample_get_fraction (&s, LRG_AIR_WATER_VAPOUR) * s.pressure / lrg_volatility_get_pressure (water, s.temperature),
		            100.0 * lrg_dew_component_get_fog (LRG_DEW_COMPONENT (part (works, "Window", LRG_TYPE_DEW_COMPONENT))));
	}
}

static int
run_numbers (const gchar *data)
{
	g_autoptr(GError) error = NULL;
	Works             works;
	guint             frame;

	if (!works_open (&works, data, FALSE, &error))
	{
		g_printerr ("air-water: %s\n", error->message);
		return 1;
	}
	for (frame = 0; frame < (guint) (FILM_END * 60.0); frame++)
	{
		gchar text[256];

		works_step (&works, frame / 60.0);
		if (frame % 60u != 0)
			continue;
		gauges (&works, shot_at (frame / 60.0), text, sizeof text);
		g_print ("%5.1f  %s\n", frame / 60.0, text);
	}
	works_close (&works);
	return 0;
}

static FILE *
open_film (const gchar *path)
{
	g_autofree gchar *quoted = g_shell_quote (path);
	g_autofree gchar *command = g_strdup_printf ("ffmpeg -loglevel error -y -f rawvideo -pix_fmt rgba -s %dx%d -r 30 -i - -vf vflip "
	                                             "-c:v libx264 -preset veryfast -crf 18 -pix_fmt yuv420p -movflags +faststart %s",
	                                             WIDTH, HEIGHT, quoted);

	return popen (command, "w");
}

static gboolean
join_sound (const gchar *pictures,
            const gchar *sound,
            const gchar *film)
{
	const gchar *const argv[] = { "ffmpeg", "-loglevel", "error", "-y", "-i", pictures, "-i", sound, "-c:v", "copy", "-c:a", "aac",
	                              "-b:a", "256k", "-shortest", "-movflags", "+faststart", film, NULL };
	gint               status = 1;

	return g_spawn_sync (NULL, (gchar **) argv, NULL, G_SPAWN_SEARCH_PATH, NULL, NULL, NULL, NULL, &status, NULL)
	       && g_spawn_check_wait_status (status, NULL);
}

static int
run_pictures (const gchar *data,
              const gchar *film,
              const gchar *wav,
              const gchar *picture,
              gdouble      moment,
              gdouble      from,
              gdouble      until)
{
	g_autoptr(GError)             error = NULL;
	g_autoptr(GrlWindow)          window = NULL;
	g_autoptr(LrgWorld3DRenderer) renderer = NULL;
	g_autoptr(GrlRenderTexture)   canvas = NULL;
	g_autoptr(GArray)             sound = g_array_new (FALSE, TRUE, sizeof (gfloat));
	g_autofree gchar             *silent = film != NULL ? g_strconcat (film, ".pictures.mp4", NULL) : NULL;
	g_autofree gchar             *heard = wav != NULL ? g_strdup (wav) : film != NULL ? g_strconcat (film, ".wav", NULL) : NULL;
	FILE                         *pipe = NULL;
	Works                         works;
	guint                         frame;
	int                           status = 0;
	const gboolean                live = film == NULL && picture == NULL;

	SetTraceLogLevel (LOG_WARNING);
	if (!live)
		SetConfigFlags (FLAG_WINDOW_HIDDEN);
	window = grl_window_new (WIDTH, HEIGHT, "air-water");
	if (!IsWindowReady ())
	{
		g_printerr ("air-water: no window\n");
		return 1;
	}
	if (!works_open (&works, data, film != NULL, &error))
	{
		g_printerr ("air-water: %s\n", error->message);
		return 1;
	}
	renderer = lrg_world3d_renderer_new ();
	if (!live)
		canvas = grl_render_texture_new (WIDTH, HEIGHT);
	if (film != NULL)
		pipe = open_film (silent);
	for (frame = (guint) (60.0 * begins_at (picture != NULL ? moment : from)); frame < (guint) (until * 60.0); frame++)
	{
		const gdouble time = frame / 60.0;
		const Shot   *shot = shot_at (time);
		gboolean      seen = picture != NULL ? time >= moment : film != NULL ? (frame & 1u) == 0 && time >= from : TRUE;

		if (live && WindowShouldClose ())
			break;
		works_step (&works, time);
		if (works.mixer != NULL)
		{
			gsize              n = 0;
			gsize              k;
			g_autofree gfloat *piece = lrg_audio_mixer_render (works.mixer, RATE / 60u, &n);

			/* a picture may jump, a sound has to go out and come in */
			for (k = 0; k < MIN (n, RATE / 60u * 2u); k++)
				piece[k] *= (gfloat) CLAMP ((time - shot->from) / 0.3, 0.0, 1.0);
			if (time >= from)
				g_array_append_vals (sound, piece, (guint) MIN (n, RATE / 60u * 2u));
		}
		if (!seen)
			continue;
		{
			g_autoptr(LrgCamera3D) camera = lrg_camera3d_new ();
			const gdouble          gone = time - shot->from;
			gchar                  text[256];

			lrg_camera3d_set_position_xyz (camera, shot->eye[0] + 0.03f * (gfloat) gone, shot->eye[1], shot->eye[2] - 0.03f * (gfloat) gone);
			lrg_camera3d_set_target_xyz (camera, shot->target[0], shot->target[1], shot->target[2]);
			lrg_camera3d_set_fovy (camera, shot->fov);
			BeginDrawing ();
			lrg_world3d_renderer_render (renderer, works.world, camera, canvas, live ? 0 : WIDTH, live ? 0 : HEIGHT);
			rlDrawRenderBatchActive ();
			gauges (&works, shot, text, sizeof text);
			if (canvas != NULL)
				grl_render_texture_begin (canvas);
			DrawRectangle (0, HEIGHT - 84, WIDTH, 84, (Color) { 0, 0, 0, 130 });
			DrawText (shot->title, 28, HEIGHT - 72, 24, RAYWHITE);
			DrawText (text, 28, HEIGHT - 38, 20, (Color) { 190, 215, 225, 255 });
			rlDrawRenderBatchActive ();
			if (pipe != NULL)
			{
				unsigned char *pixels = rlReadScreenPixels (WIDTH, HEIGHT);
				guint          y;

				/* rlReadScreenPixels() has turned it round */
				for (y = 0; y < HEIGHT && status == 0; y++)
					if (fwrite (pixels + (gsize) (HEIGHT - 1u - y) * WIDTH * 4u, 4u, WIDTH, pipe) != WIDTH)
						status = 1;
				RL_FREE (pixels);
			}
			if (picture != NULL)
			{
				Image shot_image;

				memset (&shot_image, 0, sizeof shot_image);
				shot_image.data = rlReadScreenPixels (WIDTH, HEIGHT);
				shot_image.width = WIDTH;
				shot_image.height = HEIGHT;
				shot_image.mipmaps = 1;
				shot_image.format = PIXELFORMAT_UNCOMPRESSED_R8G8B8A8;
				ExportImage (shot_image, picture);
				UnloadImage (shot_image);
			}
			if (canvas != NULL)
				grl_render_texture_end (canvas);
			EndDrawing ();
		}
		if (picture != NULL || status != 0)
			break;
	}
	if (pipe != NULL)
		status = pclose (pipe) != 0 || status != 0;
	if (film != NULL && status == 0)
	{
		g_autoptr(LrgWaveData) wave = lrg_wave_data_new_from_samples (RATE, 32, 2, (const guint8 *) sound->data, (gsize) sound->len * sizeof (gfloat));

		if (wave == NULL || !lrg_wave_data_export_wav (wave, heard, &error) || !join_sound (silent, heard, film))
		{
			g_printerr ("air-water: no sound: %s\n", error != NULL ? error->message : "ffmpeg");
			status = 1;
		}
		else
			(void) remove (silent);
	}
	works_close (&works);
	lrg_world3d_renderer_release (renderer);
	return status;
}

int
main (int   argc,
      char *argv[])
{
	static gchar      *film = NULL;
	static gchar      *wav = NULL;
	static gchar      *data = NULL;
	static gdouble     moment = -1.0;
	static gdouble     from = 0.0;
	static gdouble     until = FILM_END;
	static gboolean    numbers = FALSE;
	static gboolean    license = FALSE;
	static gchar     **rest = NULL;
	const GOptionEntry entries[] = {
		{ "film", 'f', 0, G_OPTION_ARG_FILENAME, &film, "Write a film with its sound to FILE.mp4 (needs ffmpeg)", "FILE" },
		{ "sound", 's', 0, G_OPTION_ARG_FILENAME, &wav, "Keep the sound of the film in FILE.wav", "FILE" },
		{ "from", 0, 0, G_OPTION_ARG_DOUBLE, &from, "Begin the film at SECONDS", "SECONDS" },
		{ "until", 0, 0, G_OPTION_ARG_DOUBLE, &until, "End it at SECONDS", "SECONDS" },
		{ "picture", 'p', 0, G_OPTION_ARG_DOUBLE, &moment, "Write the picture after SECONDS to the file named last", "SECONDS" },
		{ "numbers", 'n', 0, G_OPTION_ARG_NONE, &numbers, "Print what the gauges say, without pictures", NULL },
		{ "data", 'd', 0, G_OPTION_ARG_FILENAME, &data, "Where the levels are (data)", "DIR" },
		{ "license", 0, 0, G_OPTION_ARG_NONE, &license, "Print the license and exit", NULL },
		{ G_OPTION_REMAINING, 0, 0, G_OPTION_ARG_FILENAME_ARRAY, &rest, NULL, "[PICTURE]" },
		{ NULL, 0, 0, 0, NULL, NULL, NULL }
	};
	g_autoptr(GOptionContext) context = g_option_context_new ("- air and liquid joined");
	g_autoptr(GError)         error = NULL;

	g_option_context_set_description (context,
		"Examples:\n"
		"  air-water\n"
		"  air-water --film /tmp/works.mp4\n"
		"  air-water --picture 20 /tmp/cabin.png\n"
		"  air-water --numbers\n");
	g_option_context_add_main_entries (context, entries, NULL);
	if (!g_option_context_parse (context, &argc, &argv, &error))
	{
		g_printerr ("air-water: %s\n", error->message);
		return 2;
	}
	if (license)
	{
		g_print ("%s", license_text);
		return 0;
	}
	if (moment >= 0.0 && (rest == NULL || rest[0] == NULL))
	{
		g_printerr ("air-water: --picture needs a file\n");
		return 2;
	}
	if (!lrg_engine_startup (lrg_engine_get_default (), &error))
	{
		g_printerr ("air-water: %s\n", error->message);
		return 1;
	}
	if (data == NULL)
		data = g_strdup ("data");
	if (numbers)
		return run_numbers (data);
	return run_pictures (data, film, wav, moment >= 0.0 ? rest[0] : NULL, moment, from, until);
}
