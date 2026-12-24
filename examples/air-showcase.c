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
 * bursts and the corridor floods.  This program puts the pistol into the hands of
 * the man who shoots, fires, turns the wind up and opens the main: everything
 * else is the level's.
 *
 * Picture and sound of the film are made by the same steps of the same level, so
 * what is seen to hit is what is heard.  Shots have one gain, wherever they are
 * heard; storm and water would hardly be heard with it and have one other, which
 * the caption says.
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
#define STEP   (1.0 / 60.0)
#define STORM  16.6

/* A full sample, dB.  The loudest shot in the bathroom reaches 165.5. */
#define LOUD  166.0
#define QUIET 130.0
/* What the mixer of a film is given: far from where anything is bent.  The gain
 * comes after it. */
#define WIDE  200.0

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
	gdouble      full_scale;        /* dB */
	const gchar *text;
	const gchar *more;
} Shot;

static const Shot shots[] = {
	{ 0.0, { { 4.17f, 1.78f, 5.92f }, { 4.08f, 1.74f, 5.95f } }, { { 3.05f, 1.26f, 7.35f }, { 3.05f, 1.28f, 7.45f } }, 62.0f, LOUD,
	  "In the bathroom", "A 9 mm pistol between bare tiles" },
	{ 8.0, { { 13.35f, 1.6f, 1.95f }, { 13.3f, 1.6f, 2.2f } }, { { 12.75f, 1.32f, 5.2f }, { 12.65f, 1.32f, 5.2f } }, 60.0f, LOUD,
	  "The same, round the corner", "11 m further on, at the same volume" },
	{ 16.0, { { 7.62f, 1.6f, 5.42f }, { 7.82f, 1.56f, 5.4f } }, { { 9.75f, 1.22f, 4.12f }, { 9.75f, 1.18f, 4.15f } }, 62.0f, QUIET,
	  "A storm", "28 m/s against an old pane of 2 mm" },
	{ 33.0, { { 12.66f, 1.3f, 5.4f }, { 12.72f, 1.02f, 5.34f } }, { { 13.25f, 0.72f, 1.6f }, { 13.3f, 0.5f, 1.9f } }, 58.0f, QUIET,
	  "A main bursts", "280 litres a second" },
	{ 41.0, { { 11.4f, 1.55f, 5.3f }, { 11.1f, 1.45f, 5.25f } }, { { 8.4f, 0.35f, 4.75f }, { 8.0f, 0.25f, 4.75f } }, 62.0f, QUIET,
	  "The water finds its way", "What is light enough floats" }
};

typedef struct
{
	LrgEntity3D         *seen;      /* the glazed tile, */
	LrgComponent        *breaks;    /* and what is behind it */
} Tile;

typedef struct
{
	LrgWorld3D          *world;
	LrgLevel            *level;
	LrgAirComponent     *air;
	LrgAirGunComponent  *gun;
	LrgEntity3D         *pistol;
	LrgEntity3D         *slide;
	LrgEntity3D         *shooter;
	LrgPersonComponent  *hands;
	LrgEntity3D         *neighbour;
	GArray              *tiles;     /* Tile */
	LrgEntity3D         *ear;
	LrgAudioMixer       *mixer;     /* of the film; NULL live */
	gdouble              time;
	gdouble              fired;     /* when the last shot was */
	gdouble              loud;      /* what a full sample is, or 0 for that of the shot */
	gboolean             recorded;  /* by a microphone with levels of its own */
	gdouble              rumble[2][2][2];   /* a filter's: stages, channels */
	guint                next;      /* of what happens */
	guint                scene;
	guint                pulses;
	guint                panes;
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

static void
on_shot (LrgAirGunComponent *gun,
         guint               number,
         gdouble             time,
         Show               *show)
{
	(void) gun;
	(void) number;
	(void) time;
	show->fired = show->time;
	(void) lrg_person_component_perform (show->hands, "kick");
}

/* The pistol is where the hands are: 62.5 cm in front of the man and 1.47 m up,
 * his clip says so (showcase/shooter.motion.yaml).  He does not hit the same
 * place twice, and every shot throws the muzzle up. */
static void
hold_pistol (Show *show)
{
	const gdouble since = show->time - show->fired;
	const gfloat  kick = since < 0.0 || since > 0.4 ? 0.0f : (gfloat) ((since < 0.022 ? since / 0.022 : exp (-(since - 0.022) / 0.045)));
	const gfloat  open = since < 0.0 || since > 0.06 ? 0.0f : sinf ((gfloat) (G_PI * since / 0.06));
	const gfloat  yaw = 0.10f * sinf ((gfloat) show->time * 2.3f) + 0.05f * sinf ((gfloat) show->time * 5.1f);
	const gfloat  pitch = 0.05f * sinf ((gfloat) show->time * 3.1f + 1.0f) - 0.05f;
	const gfloat  held[4] = { 0.625f - 0.024f * kick, 1.473f + 0.02f * kick, 0.0f, 1.0f };
	gfloat        turned[3] = { 0.0f, 0.0f, 0.0f };
	gfloat        m[16];
	gfloat        at[3];
	guint         k;

	turned[1] = (gfloat) -G_PI_2 + yaw;
	lrg_entity3d_set_rotation_euler (show->shooter, turned);
	lrg_entity3d_get_world_matrix (show->shooter, m);
	for (k = 0; k < 3; k++)
		at[k] = m[k] * held[0] + m[4u + k] * held[1] + m[8u + k] * held[2] + m[12u + k];
	lrg_entity3d_set_position (show->pistol, at);
	/* a man looks along +X, a gun along -Z */
	turned[1] = (gfloat) -G_PI + yaw;
	turned[0] = pitch + 0.16f * kick;
	lrg_entity3d_set_rotation_euler (show->pistol, turned);
	at[0] = at[1] = 0.0f;
	at[2] = 0.034f * open;
	lrg_entity3d_set_position (show->slide, at);
}

/* A tile is one piece until it is hit: its pieces are behind it. */
static void
break_tiles (Show *show)
{
	guint i;

	for (i = 0; i < show->tiles->len; i++)
	{
		const Tile          *tile = &g_array_index (show->tiles, Tile, i);
		LrgDestructibleMesh *pieces = lrg_destructible_mesh_component_get_destructible (LRG_DESTRUCTIBLE_MESH_COMPONENT (tile->breaks));

		if (pieces != NULL && lrg_entity3d_get_visible (tile->seen)
		    && lrg_destructible_get_state (LRG_DESTRUCTIBLE (pieces)) != LRG_DESTRUCTIBLE_STATE_INTACT)
		{
			lrg_entity3d_set_visible (tile->seen, FALSE);
			lrg_entity3d_set_visible (lrg_component_get_entity (tile->breaks), TRUE);
		}
	}
}

/* What happens, and when. */
static void
direct (Show *show)
{
	static const gdouble when[] = { 1.0, 2.2, 3.6, 7.98, 9.0, 10.2, 11.6, STORM, 33.6 };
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
		{
			LrgWetWeather *weather = lrg_environment_get_wet_weather (lrg_world3d_get_environment (show->world));

			if (weather != NULL)
				lrg_wet_weather_set_rain (weather, 0.6f);
			break;
		}
		default:
			main_pipe = lrg_entity3d_get_component (lrg_world3d_find_by_name (show->world, "Main"), LRG_TYPE_LIQUID_SOURCE_COMPONENT);
			g_object_set (main_pipe, "rate", 0.28f, NULL);
			break;
		}
	}
}

/* The gain, and who has gone home. */
static void
enter_scene (Show  *show,
             guint  scene)
{
	LrgAirSoundComponent *sound = lrg_air_component_get_sound_component (show->air);

	show->scene = scene;
	if (sound != NULL && show->loud <= 0.0 && show->mixer == NULL)
		g_object_set (sound, "full-scale", (gfloat) shots[scene].full_scale, NULL);
	if (scene == 1)
		g_object_set (lrg_entity3d_get_component (show->neighbour, LRG_TYPE_PERSON_COMPONENT), "expression", LRG_PERSON_EXPRESSION_SURPRISE, NULL);
	lrg_entity3d_set_active (show->neighbour, scene <= 1u);
	lrg_entity3d_set_active (show->shooter, scene <= 1u);
	lrg_entity3d_set_active (show->pistol, scene <= 1u);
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
	if (shot != &shots[show->scene])
		enter_scene (show, (guint) (shot - shots));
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
	g_autoptr(GPtrArray) breaks = NULL;
	g_autoptr(GPtrArray) panes = NULL;
	gfloat               eye[3];
	gfloat               target[3];
	guint                i;

	show->world = lrg_world3d_new ();
	show->level = lrg_level_load_world3d (path, show->world, error);
	if (show->level == NULL)
		return FALSE;
	show->air = lrg_air_component_find (show->world);
	show->pistol = lrg_world3d_find_by_name (show->world, "Gun");
	show->slide = lrg_world3d_find_by_name (show->world, "Slide");
	show->shooter = lrg_world3d_find_by_name (show->world, "Shooter");
	show->neighbour = lrg_world3d_find_by_name (show->world, "Alex");
	if (show->air == NULL || show->pistol == NULL || show->slide == NULL || show->shooter == NULL || show->neighbour == NULL)
	{
		g_set_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA, "%s needs an air3d, a Gun with a Slide, a Shooter and an Alex", path);
		return FALSE;
	}
	show->gun = LRG_AIR_GUN_COMPONENT (lrg_entity3d_get_component (show->pistol, LRG_TYPE_AIR_GUN_COMPONENT));
	show->hands = LRG_PERSON_COMPONENT (lrg_entity3d_get_component (show->shooter, LRG_TYPE_PERSON_COMPONENT));
	show->fired = -1.0;
	show->loud = full_scale;
	g_signal_connect (show->gun, "shot", G_CALLBACK (on_shot), show);
	show->tiles = g_array_new (FALSE, FALSE, sizeof (Tile));
	breaks = lrg_world3d_get_components_of_type (show->world, LRG_TYPE_DESTRUCTIBLE_MESH_COMPONENT);
	for (i = 0; i < breaks->len; i++)
	{
		Tile              tile;
		g_autofree gchar *name = NULL;

		tile.breaks = g_ptr_array_index (breaks, i);
		name = g_strdup_printf ("Glazed %s", lrg_entity3d_get_name (lrg_component_get_entity (tile.breaks)));
		tile.seen = lrg_world3d_find_by_name (show->world, name);
		if (tile.seen == NULL)
			continue;
		lrg_entity3d_set_visible (lrg_component_get_entity (tile.breaks), FALSE);
		g_array_append_val (show->tiles, tile);
	}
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

		g_object_set (sound, "full-scale", (gfloat) (full_scale > 0.0 ? full_scale : shots[0].full_scale), NULL);
		if (offline)
		{
			/* nobody plays this one: it is rendered into a file */
			show->mixer = lrg_audio_mixer_new (RATE, 2);
			show->recorded = microphone != NULL;
			lrg_air_sound_component_set_mixer (sound, show->mixer);
			if (!show->recorded)
				g_object_set (sound, "full-scale", (gfloat) WIDE, NULL);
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
	g_clear_pointer (&show->tiles, g_array_unref);
	g_clear_object (&show->ear);
	g_clear_object (&show->world);
	g_clear_object (&show->level);
	g_clear_object (&show->mixer);
}

static void
step (Show *show)
{
	direct (show);
	/* the storm comes up within some seconds */
	if (show->time > STORM && show->time < STORM + 4.0)
		g_object_set (show->air, "wind-speed", (gfloat) (3.0 + 25.0 * (show->time - STORM) / 4.0), NULL);
	if (show->scene <= 1u)
		hold_pistol (show);
	lrg_world3d_step (show->world, (gfloat) STEP);
	if (show->scene <= 1u)
		break_tiles (show);
	show->time += STEP;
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

/* Takes away what is below 30 Hz, 24 dB an octave (Butterworth): wind over an ear
 * makes 110 dB there, which no loudspeaker gives back and nobody hears. */
static gfloat
without_rumble (Show    *show,
                guint    channel,
                gdouble  x)
{
	static const gdouble damping[2] = { 1.8477590650225735, 0.7653668647301796 };
	const gdouble        w = tan (G_PI * 30.0 / RATE);
	guint                i;

	for (i = 0; i < 2; i++)
	{
		gdouble      *z = show->rumble[i][channel];
		const gdouble a0 = 1.0 + damping[i] * w + w * w;
		const gdouble y = x / a0 + z[0];

		z[0] = -2.0 * x / a0 - 2.0 * (w * w - 1.0) / a0 * y + z[1];
		z[1] = x / a0 - (1.0 - damping[i] * w + w * w) / a0 * y;
		x = y;
	}
	return (gfloat) x;
}

/* The sound of what was just stepped, a frame of it at the end of @sound. */
static void
hear (Show   *show,
      GArray *sound)
{
	gsize              n = 0;
	g_autofree gfloat *part = lrg_audio_mixer_render (show->mixer, RATE / 60u, &n);
	const guint        at = sound->len;
	const gdouble      gain = pow (10.0, 0.05 * (WIDE - (show->loud > 0.0 ? show->loud : shots[show->scene].full_scale)));
	guint              i;

	g_array_set_size (sound, at + RATE / 60u * 2u);
	for (i = 0; i < RATE / 60u * 2u && i < n; i++)
		g_array_index (sound, gfloat, at + i) = show->recorded ? part[i] : without_rumble (show, i & 1u, gain * part[i]);
}

/* How loud each part is, and whether something was cut off. */
static void
tell_levels (const Show *show,
             GArray     *sound)
{
	const gfloat *x = (const gfloat *) (gpointer) sound->data;
	guint         i;

	for (i = 0; i < G_N_ELEMENTS (shots); i++)
	{
		const gdouble scale = show->loud > 0.0 ? show->loud : shots[i].full_scale;
		const gsize   first = (gsize) (shots[i].from * RATE) * 2u;
		const gsize   last = MIN (i + 1u < G_N_ELEMENTS (shots) ? (gsize) (shots[i + 1u].from * RATE) * 2u : G_MAXSIZE, (gsize) sound->len);
		gfloat        most = 0.0f;
		guint         cut = 0;
		gsize         k;

		if (last < first + RATE / 5u)
			break;
		for (k = first; k < last; k++)
		{
			most = MAX (most, fabsf (x[k]));
			/* a file and a loudspeaker end at 1 */
			cut += fabsf (x[k]) >= 1.0f;
		}
		g_print ("%-30s full sample %.0f dB; peak %6.1f dB, loudest 50 ms %6.1f dB of it, %u samples cut off\n", shots[i].text, scale,
		         20.0 * log10 (MAX (most, 1e-9f)), loudest (x, (gdouble) first / (2.0 * RATE), (gdouble) last / (2.0 * RATE)), cut);
	}
}

static gboolean
save_sound (const gchar  *path,
            GArray       *sound,
            GError      **error)
{
	g_autoptr(LrgWaveData) wave = lrg_wave_data_new_from_samples (RATE, 32, 2, (const guint8 *) sound->data, (gsize) sound->len * sizeof (gfloat));

	if (wave == NULL)
	{
		g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA, "No sound");
		return FALSE;
	}
	return lrg_wave_data_export_wav (wave, path, error);
}

static int
write_sound (const gchar  *path,
             const gchar  *level,
             LrgAirQuality quality,
             const gchar  *microphone,
             gdouble       full_scale,
             gdouble       seconds)
{
	g_autoptr(GError) error = NULL;
	g_autoptr(GArray) sound = g_array_new (FALSE, TRUE, sizeof (gfloat));
	Show              show = { NULL };
	const guint       frames = (guint) (seconds * 60.0 + 0.5);
	guint             i;

	if (!open_show (&show, level, quality, microphone, full_scale, TRUE, TRUE, &error))
	{
		g_printerr ("air-showcase: %s\n", error->message);
		return 1;
	}
	for (i = 0; i < frames; i++)
	{
		gfloat eye[3];
		gfloat target[3];

		(void) place_camera (&show, eye, target);
		step (&show);
		hear (&show, sound);
	}
	tell_levels (&show, sound);
	if (!save_sound (path, sound, &error))
	{
		g_printerr ("air-showcase: cannot write %s: %s\n", path, error->message);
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

/* Letters large enough to read, from a file or from where systems have them. */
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

/* What is seen, and what a full sample is. */
static void
write_caption (const Show *show,
               const Shot *shot,
               Font        large,
               Font        small,
               const gchar *microphone,
               gint        width,
               gint        height)
{
	const gfloat  unit = (gfloat) height / 1080.0f;
	const gfloat  since = (gfloat) (show->time - shot->from);
	const guchar  seen = (guchar) (255.0f * CLAMP (since / 0.35f, 0.0f, 1.0f));
	const Color   white = { 246, 243, 236, seen };
	const Color   grey = { 208, 205, 198, seen };
	const gfloat  left = 64.0f * unit;
	g_autofree gchar *gain = NULL;
	g_autofree gchar *more = NULL;
	Vector2       size;

	/* a recorder has a volume of its own */
	if (microphone != NULL)
	{
		more = g_strndup (shot->more, strcspn (shot->more, ","));
		gain = g_strcmp0 (microphone, "body-camera") == 0 ? g_strdup ("Recorded by a worn camera, which sets its own level")
		                                                  : g_strdup_printf ("Recorded by: %s", microphone);
	}
	else if (show->loud > 0.0 || shot->full_scale >= LOUD)
		gain = g_strdup_printf ("Volume: %.0f dB is full scale", show->loud > 0.0 ? show->loud : shot->full_scale);
	else
		gain = g_strdup_printf ("Volume: %.0f dB is full scale, turned up by %.0f dB", shot->full_scale, LOUD - shot->full_scale);
	DrawRectangleGradientV (0, height - (gint) (230.0f * unit), width, (gint) (230.0f * unit), (Color) { 0, 0, 0, 0 }, (Color) { 0, 0, 0, 185 });
	DrawTextEx (large, shot->text, (Vector2) { left, (gfloat) height - 150.0f * unit }, 56.0f * unit, 0.0f, white);
	DrawTextEx (small, more != NULL ? more : shot->more, (Vector2) { left, (gfloat) height - 82.0f * unit }, 34.0f * unit, 0.0f, grey);
	size = MeasureTextEx (small, gain, 34.0f * unit, 0.0f);
	DrawTextEx (small, gain, (Vector2) { (gfloat) width - left - size.x, (gfloat) height - 82.0f * unit }, 34.0f * unit, 0.0f, grey);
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

/* Puts the sound beside the pictures; both are of the same steps. */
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

static int
show_pictures (const gchar  *film,
               const gchar  *keep_sound,
               const gchar  *pictures,
               const gchar  *font,
               const gchar  *level,
               LrgAirQuality quality,
               const gchar  *microphone,
               gdouble       full_scale,
               gdouble       from,
               gdouble       seconds,
               gint          width,
               gint          height,
               guint         rate)
{
	g_autoptr(GError)             error = NULL;
	g_autoptr(GrlWindow)          window = NULL;
	g_autoptr(GrlRenderTexture)   canvas = NULL;
	g_autoptr(LrgWorld3DRenderer) renderer = NULL;
	g_autoptr(GArray)             sound = g_array_new (FALSE, TRUE, sizeof (gfloat));
	g_autofree gchar             *directory = g_path_get_dirname (level);
	g_autofree gchar             *silent = film != NULL ? g_strconcat (film, ".pictures.mp4", NULL) : NULL;
	g_autofree gchar             *heard = keep_sound != NULL ? g_strdup (keep_sound) : film != NULL ? g_strconcat (film, ".wav", NULL) : NULL;
	const gboolean                live = film == NULL && pictures == NULL;
	Show                          show = { NULL };
	Font                          large;
	Font                          small;
	FILE                         *pipe = NULL;
	gdouble                       spent[2] = { 0.0, 0.0 };
	guint                         drawn = 0;
	guint                         frame;

	SetTraceLogLevel (LOG_WARNING);
	if (!live)
		SetConfigFlags (FLAG_WINDOW_HIDDEN);
	window = grl_window_new (live ? width : 640, live ? height : 360, "air-showcase");
	if (!IsWindowReady ())
	{
		g_printerr ("air-showcase: no window\n");
		return 1;
	}
	if (live)
		grl_window_set_target_fps (window, 60);
	else
		/* a window may be made smaller than asked for; this is not */
		canvas = grl_render_texture_new (width, height);
	if (!open_show (&show, level, quality, microphone, full_scale, !live, TRUE, &error))
	{
		g_printerr ("air-showcase: %s\n", error->message);
		return 1;
	}
	large = load_font (font, height * 56 / 1080);
	small = load_font (font, height * 34 / 1080);
	renderer = lrg_world3d_renderer_new ();
	lrg_world3d_renderer_set_base_dir (renderer, directory);
	if (pictures != NULL)
		g_mkdir_with_parents (pictures, 0755);
	if (film != NULL)
		pipe = open_film (silent, width, height, rate);
	for (frame = 0; live ? !grl_window_should_close (window) && show.time < LENGTH : (gdouble) frame < seconds * 60.0; frame++)
	{
		const Shot            *shot;
		g_autoptr(LrgCamera3D) camera = make_camera (&show, &shot);
		const gboolean         keep = film != NULL ? frame % (60u / rate) == 0 : pictures != NULL && frame % 60u == 30u;
		gint64                 start = g_get_monotonic_time ();

		step (&show);
		if (show.mixer != NULL)
			hear (&show, sound);
		spent[0] += (gdouble) (g_get_monotonic_time () - start) * 1e-3;
		/* what is drawn takes light and shadow from the frames before it */
		if (!live && ((gdouble) frame < from * 60.0 - 20.0 || (!keep && frame % 60u < 10u)))
			continue;
		start = g_get_monotonic_time ();
		grl_window_begin_drawing (window);
		lrg_world3d_renderer_render (renderer, show.world, camera, canvas, 0, 0);
		rlDrawRenderBatchActive ();
		if (canvas != NULL)
			grl_render_texture_begin (canvas);
		write_caption (&show, shot, large, small, microphone, width, height);
		rlDrawRenderBatchActive ();
		if (canvas != NULL)
			grl_render_texture_end (canvas);
		if (keep && (gdouble) frame >= from * 60.0)
		{
			g_autoptr(GrlTexture) texture = grl_render_texture_get_texture (canvas);
			Image                 image = LoadImageFromTexture (*(const Texture2D *) grl_texture_get_handle (texture));

			drawn++;
			if (pipe != NULL)
				(void) fwrite (image.data, 4, (gsize) width * (gsize) height, pipe);
			if (pictures != NULL)
			{
				g_autofree gchar *path = g_strdup_printf ("%s/show-%04.1f.png", pictures, show.time);

				ImageFlipVertical (&image);
				ImageFormat (&image, PIXELFORMAT_UNCOMPRESSED_R8G8B8);
				ExportImage (image, path);
			}
			UnloadImage (image);
		}
		grl_window_end_drawing (window);
		spent[1] += (gdouble) (g_get_monotonic_time () - start) * 1e-3;
	}
	g_print ("%u steps: %.2f ms a step of the level with its sound, %.2f ms of drawing for each of %u pictures; %u sounds, %u panes\n", frame,
	         spent[0] / MAX (frame, 1u), spent[1] / MAX (drawn, 1u), drawn, show.pulses, show.panes);
	if (sound->len > 0)
	{
		tell_levels (&show, sound);
		if (heard != NULL && !save_sound (heard, sound, &error))
			g_printerr ("air-showcase: cannot write %s: %s\n", heard, error->message);
	}
	if (pipe != NULL)
	{
		if (pclose (pipe) != 0 || from > 0.0 || !join_sound (silent, heard, film))
			g_printerr ("air-showcase: the pictures are in %s and the sound in %s\n", silent, heard);
		else
		{
			(void) remove (silent);
			if (keep_sound == NULL)
				(void) remove (heard);
		}
	}
	lrg_world3d_renderer_release (renderer);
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
	g_autoptr(GrlRenderTexture)   canvas = NULL;
	g_autofree gchar             *directory = g_path_get_dirname (level);
	g_autoptr(GEnumClass)         looks_class = g_type_class_ref (LRG_TYPE_RENDER_QUALITY_LEVEL);
	const GEnumValue             *level_of_looks;
	guint                         q;

	SetTraceLogLevel (LOG_WARNING);
	SetConfigFlags (FLAG_WINDOW_HIDDEN);
	window = grl_window_new (640, 360, "air-showcase");
	if (!IsWindowReady ())
		return 1;
	/* a window may be made smaller than asked for; this is not */
	canvas = grl_render_texture_new (width, height);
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
				g_object_set (show.air, "wind-speed", 28.0f, NULL);
			}
			if (i == 360)
			{
				show.time = 40.0;
				g_object_set (lrg_entity3d_get_component (lrg_world3d_find_by_name (show.world, "Main"), LRG_TYPE_LIQUID_SOURCE_COMPONENT),
				              "rate", 0.28f, NULL);
			}
			camera = make_camera (&show, &shot);
			start = g_get_monotonic_time ();
			if (show.scene <= 1u)
			{
				hold_pistol (&show);
				break_tiles (&show);
			}
			lrg_world3d_step (show.world, (gfloat) STEP);
			show.time += STEP;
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
			lrg_world3d_renderer_render (renderer, show.world, camera, canvas, 0, 0);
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
	g_autofree gchar         *font = NULL;
	g_autofree gchar         *pictures = NULL;
	g_autofree gchar         *level = NULL;
	g_autofree gchar         *quality = NULL;
	g_autofree gchar         *microphone = NULL;
	g_autofree gchar         *render = NULL;
	const GEnumValue         *chosen;
	gdouble                   seconds = LENGTH;
	gdouble                   full_scale = 0.0;
	gdouble                   from = 0.0;
	gint                      width = 1920;
	gint                      height = 1080;
	gint                      rate = 60;
	gboolean                  costs = FALSE;
	gboolean                  license = FALSE;
	const GOptionEntry        entries[] = {
		{ "film", 'f', 0, G_OPTION_ARG_FILENAME, &film, "Write a film with its sound to FILE.mp4 (needs ffmpeg)", "FILE" },
		{ "sound", 's', 0, G_OPTION_ARG_FILENAME, &sound, "Write the sound to FILE.wav; without --film no window is needed", "FILE" },
		{ "pictures", 'p', 0, G_OPTION_ARG_FILENAME, &pictures, "Write a picture a second to DIR", "DIR" },
		{ "measure", 'm', 0, G_OPTION_ARG_NONE, &costs, "Show what frames cost with and without air", NULL },
		{ "render", 'r', 0, G_OPTION_ARG_STRING, &render, "Render quality of --measure (photoreal)", "NAME" },
		{ "quality", 'q', 0, G_OPTION_ARG_STRING, &quality, "Of the air: off, low, medium, high, ultra (high)", "NAME" },
		{ "microphone", 0, 0, G_OPTION_ARG_STRING, &microphone, "body-camera, phone, measuring, ear (none: one plain gain)", "NAME" },
		{ "full-scale", 0, 0, G_OPTION_ARG_DOUBLE, &full_scale, "dB of a full sample in all parts, without a microphone", "DB" },
		{ "from", 0, 0, G_OPTION_ARG_DOUBLE, &from, "Draw nothing before this time", "S" },
		{ "font", 0, 0, G_OPTION_ARG_FILENAME, &font, "A .ttf file for the captions", "FILE" },
		{ "seconds", 't', 0, G_OPTION_ARG_DOUBLE, &seconds, "How long (50)", "S" },
		{ "width", 0, 0, G_OPTION_ARG_INT, &width, "Of the picture", "PX" },
		{ "height", 0, 0, G_OPTION_ARG_INT, &height, "Of the picture", "PX" },
		{ "rate", 0, 0, G_OPTION_ARG_INT, &rate, "Pictures a second of the film: 60 (as is), 30 or 20", "N" },
		{ "level", 'l', 0, G_OPTION_ARG_FILENAME, &level, "Another level", "FILE" },
		{ "license", 0, 0, G_OPTION_ARG_NONE, &license, "Show the license", NULL },
		{ NULL, 0, 0, 0, NULL, NULL, NULL }
	};

	g_option_context_add_main_entries (context, entries, NULL);
	g_option_context_set_description (context,
		"Run it from the examples directory.\n\nExamples:\n"
		"  air-showcase                                  # live, in a window\n"
		"  air-showcase --sound /tmp/show.wav\n"
		"  air-showcase --film /tmp/show.mp4\n"
		"  air-showcase --film /tmp/worn.mp4 --microphone body-camera\n"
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
	if (sound != NULL && film == NULL && pictures == NULL)
		return write_sound (sound, level, (LrgAirQuality) chosen->value, microphone, full_scale, seconds);
	return show_pictures (film, sound, pictures, font, level, (LrgAirQuality) chosen->value, microphone, full_scale, from, seconds, width, height,
	                      (guint) rate);
}
