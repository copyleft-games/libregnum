/* air-range.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * A pistol and a tiled wall.  data/air/range.rlevel has an air-gun3d
 * component; firing it is one call.  Tiles break, pieces and casings fall as
 * bodies, and all of it is heard through a worn camera: an LrgAirFreeField
 * carries the sounds to the camera and an LrgAirMicrophone records them.
 *
 *   air-range                       shoot: click for one, hold right for more
 *   air-range --film FILE.mp4       one shot, two, three, then the magazine
 *   air-range --out DIR             WAV files: shots, casings, a small charge
 *   air-range --bench               what the sound costs
 *   air-range --screenshot F.png --frames N
 *
 * Every set of files of --out has one gain for all of its files.
 */

#include <libregnum.h>
#include <graylib.h>
#include <raylib.h>
#include <rlgl.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <glib/gstdio.h>

static const gchar *license_text =
	"air-range - a pistol and a tiled wall\n"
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

#define RATE   LRG_AIR_PULSE_RATE
#define STEP   (1.0f / 60.0f)
#define WIDTH  1280
#define HEIGHT 720

/* ==========================================================================
 * Files
 * ========================================================================== */

/* 32-bit float samples: far shots are 60 dB under near ones */
static gboolean
write_wav (const gchar  *dir,
           const gchar  *name,
           const gfloat *samples,
           guint         n)
{
	g_autofree gchar *path = g_build_filename (dir, name, NULL);
	guint32           bytes = n * 4;
	guint32           u;
	guint16           s;
	FILE             *f = g_fopen (path, "wb");

	if (f == NULL)
	{
		g_printerr ("air-range: cannot write %s\n", path);
		return FALSE;
	}
#define U32(v) u = GUINT32_TO_LE (v); fwrite (&u, 4, 1, f)
#define U16(v) s = GUINT16_TO_LE (v); fwrite (&s, 2, 1, f)
	fwrite ("RIFF", 4, 1, f);
	U32 (36 + bytes);
	fwrite ("WAVEfmt ", 8, 1, f);
	U32 (16);
	U16 (3);
	U16 (1);
	U32 (RATE);
	U32 (RATE * 4);
	U16 (4);
	U16 (32);
	fwrite ("data", 4, 1, f);
	U32 (bytes);
	fwrite (samples, 4, n, f);
#undef U32
#undef U16
	return fclose (f) == 0;
}

static gdouble
decibels (gdouble x)
{
	return 20.0 * log10 (MAX (x, 1e-9));
}

/* effective value of the loudest 50 ms, and the peak */
static void
measure (const gfloat *p,
         guint         n,
         gdouble      *out_peak,
         gdouble      *out_loud)
{
	const guint k = RATE / 20;
	gdouble     sum = 0.0;
	gdouble     best = 0.0;
	guint       i;

	*out_peak = 0.0;
	for (i = 0; i < n; i++)
	{
		*out_peak = MAX (*out_peak, fabsf (p[i]));
		sum += (gdouble) p[i] * p[i];
		if (i >= k)
			sum -= (gdouble) p[i - k] * p[i - k];
		best = MAX (best, sum);
	}
	*out_loud = sqrt (best / k);
}

/* The pressure in @air as a recorder has it, and as it is: 1 is 180 dB in
 * every file.  @air is used up. */
static void
write_pair (const gchar *dir,
            const gchar *name,
            gfloat      *air,
            guint        n)
{
	g_autoptr(LrgAirMicrophone) camera = lrg_air_microphone_new (LRG_AIR_MICROPHONE_BODY_CAMERA);
	g_autoptr(LrgAirMicrophone) measuring = lrg_air_microphone_new (LRG_AIR_MICROPHONE_MEASURING);
	g_autofree gfloat          *true_air = g_memdup2 (air, sizeof (gfloat) * n);
	g_autofree gchar           *a = g_strconcat (name, "__air.wav", NULL);
	g_autofree gchar           *c = g_strconcat (name, "__camera.wav", NULL);
	gdouble                     full = lrg_air_microphone_get_full_scale (measuring);
	gdouble                     peak;
	gdouble                     loud;
	gdouble                     camera_peak;
	gdouble                     camera_loud;

	lrg_audio_effect_process (LRG_AUDIO_EFFECT (measuring), true_air, n, 1, RATE);
	lrg_audio_effect_process (LRG_AUDIO_EFFECT (camera), air, n, 1, RATE);
	measure (true_air, n, &peak, &loud);
	measure (air, n, &camera_peak, &camera_loud);
	g_print ("%-34s air: %6.1f dB peak, %6.1f dB over 50 ms    camera: %6.1f, %6.1f dB of full scale\n", name,
	         decibels (peak * full / 20e-6), decibels (loud * full / 20e-6), decibels (camera_peak), decibels (camera_loud));
	(void) write_wav (dir, a, true_air, n);
	(void) write_wav (dir, c, air, n);
}

/* ==========================================================================
 * Shots in the open
 * ========================================================================== */

static LrgAirFreeField *
new_field (const gfloat *ear,
           const gchar  *ground)
{
	LrgAirFreeField          *field = lrg_air_free_field_new ();
	g_autoptr(LrgAirMaterial) material = lrg_air_material_new_preset (ground);

	lrg_air_free_field_set_listener (field, ear);
	lrg_air_free_field_set_ground (field, 0.0f, material);
	return field;
}

static void
write_shots (const gchar *dir,
             const gchar *weapon)
{
	static const struct { const gchar *name; guint shots; gdouble apart; } fires[] = {
		{ "1-single", 1, 0.0 }, { "2-double-tap", 2, 0.19 }, { "3-three-shots", 3, 0.38 }, { "4-magazine-of-17", 17, 0.17 }
	};
	static const gdouble metres[] = { 1.0, 10.0, 100.0 };
	/* in front is a little off the line, or it would be hit */
	static const struct { const gchar *name; gdouble degrees; } sides[] = { { "front", 8.0 }, { "side", 90.0 }, { "behind", 180.0 } };
	g_autoptr(LrgShotProfile) gun = lrg_shot_profile_new_preset (weapon);
	const gfloat              muzzle[3] = { 0.0f, 1.5f, 0.0f };
	const gfloat              ahead[3] = { 0.0f, 0.0f, 1.0f };
	guint                     f;
	guint                     m;
	guint                     s;

	for (f = 0; f < G_N_ELEMENTS (fires); f++)
	for (s = 0; s < G_N_ELEMENTS (sides); s++)
	for (m = 0; m < G_N_ELEMENTS (metres); m++)
	{
		gdouble                    a = sides[s].degrees * G_PI / 180.0;
		gfloat                     ear[3] = { (gfloat) (metres[m] * sin (a)), 1.6f, (gfloat) (metres[m] * cos (a)) };
		g_autoptr(LrgAirFreeField) field = new_field (ear, "grass");
		gdouble                    time = 0.5;
		guint                      n = (guint) ((fires[f].shots * MAX (fires[f].apart, 0.1) + 2.0) * RATE);
		g_autofree gfloat         *p = g_new0 (gfloat, n);
		g_autofree gchar          *name = g_strdup_printf ("%s__%s__%s__%03.0fm", weapon, fires[f].name, sides[s].name, metres[m]);
		guint                      i;

		for (i = 0; i < fires[f].shots; i++)
		{
			g_autoptr(GPtrArray) sounds = lrg_shot_profile_make_sounds (gun, muzzle, ahead, 300.0, ear, time, i + 1);
			guint                k;

			for (k = 0; k < sounds->len; k++)
				(void) lrg_air_free_field_play (field, g_ptr_array_index (sounds, k));
			/* no finger is a clock */
			time += fires[f].apart * (1.0 + 0.12 * sin (i * 2.4));
		}
		lrg_audio_effect_process (LRG_AUDIO_EFFECT (field), p, n, 1, RATE);
		write_pair (dir, name, p, n);
	}
}

/* Casings of one weapon, thrown out as the gun does it, onto a floor. */
static void
write_casings (const gchar *dir)
{
	static const struct { const gchar *name; LrgImpactMaterial material; } floors[] = {
		{ "tile", LRG_IMPACT_MATERIAL_TILE }, { "wood", LRG_IMPACT_MATERIAL_WOOD_FLOOR }, { "carpet", LRG_IMPACT_MATERIAL_CARPET }
	};
	const gfloat ear[3] = { 0.0f, 1.6f, 0.0f };
	guint        f;

	for (f = 0; f < G_N_ELEMENTS (floors); f++)
	{
		g_autoptr(LrgDynamicsWorld) physics = lrg_dynamics_world_new ();
		g_autoptr(LrgAirSoundBus)   bus = lrg_air_sound_bus_new ();
		g_autoptr(LrgContactSounds) contacts = lrg_contact_sounds_new (physics, bus);
		g_autoptr(LrgPhysicsShape)  ground = lrg_physics_shape_new_box (10.0f, 0.5f, 10.0f);
		g_autoptr(LrgPhysicsShape)  tube = lrg_physics_shape_new_cylinder (0.0048f, 0.0095f);
		g_autoptr(LrgAirFreeField)  field = new_field (ear, "concrete");
		g_autofree gchar           *name = g_strconcat ("casings-9mm__", floors[f].name, NULL);
		const gfloat                gravity[3] = { 0.0f, -9.81f, 0.0f };
		const gfloat                below[3] = { 0.0f, -0.5f, 0.0f };
		const guint                 steps = 270;
		const guint                 n = steps * RATE / 60;
		g_autofree gfloat          *p = g_new0 (gfloat, n);
		LrgImpact                   as;
		guint                       floor_id;
		guint                       i;

		(void) lrg_dynamics_world_set_gravity (physics, gravity, NULL);
		(void) lrg_dynamics_world_add_body (physics, ground, LRG_DYNAMICS_BODY_STATIC, 0.0f, below, NULL, &floor_id, NULL);
		lrg_impact_init (&as, LRG_IMPACT_BODY_BLOCK, floors[f].material, LRG_IMPACT_MATERIAL_CONCRETE);
		lrg_contact_sounds_set_body (contacts, floor_id, &as);
		(void) lrg_dynamics_world_set_body_material (physics, floor_id, floors[f].material == LRG_IMPACT_MATERIAL_CARPET ? 0.02f : 0.45f,
		                                             0.4f, NULL);
		lrg_air_sound_bus_set_field (bus, field);
		lrg_air_sound_bus_set_listener (bus, ear);
		lrg_impact_init (&as, LRG_IMPACT_BODY_CASING, LRG_IMPACT_MATERIAL_BRASS, LRG_IMPACT_MATERIAL_CONCRETE);
		for (i = 0; i < steps; i++)
		{
			if (i % 40 == 5 && i < 220)
			{
				gfloat at[3] = { 0.3f, 1.4f, 0.1f * (i / 40) };
				gfloat v[3] = { 1.2f + 0.1f * (i % 3), 1.5f, 0.3f };
				gfloat w[3] = { 14.0f, 9.0f - 3.0f * (i / 40), -11.0f };
				guint  id;

				if (lrg_dynamics_world_add_body (physics, tube, LRG_DYNAMICS_BODY_DYNAMIC, 0.0039f, at, NULL, &id, NULL))
				{
					(void) lrg_dynamics_world_set_linear_velocity (physics, id, v, NULL);
					(void) lrg_dynamics_world_set_angular_velocity (physics, id, w, NULL);
					(void) lrg_dynamics_world_set_ccd (physics, id, TRUE, NULL);
					(void) lrg_dynamics_world_set_damping (physics, id, 0.05f, 1.5f, NULL);
					(void) lrg_dynamics_world_set_body_material (physics, id, 0.02f, 0.35f, NULL);
					lrg_contact_sounds_set_body (contacts, id, &as);
				}
			}
			lrg_contact_sounds_set_time (contacts, (i + 2) / 60.0);
			(void) lrg_dynamics_world_step (physics, STEP, NULL, NULL);
			(void) lrg_contact_sounds_flush (contacts);
			lrg_audio_effect_process (LRG_AUDIO_EFFECT (field), p + i * RATE / 60, RATE / 60, 1, RATE);
		}
		write_pair (dir, name, p, n);
	}
}

static void
write_blasts (const gchar *dir)
{
	static const gdouble metres[] = { 5.0, 20.0, 100.0 };
	const gfloat         at[3] = { 0.0f, 0.0f, 0.0f };
	guint                m;

	for (m = 0; m < G_N_ELEMENTS (metres); m++)
	{
		g_autoptr(LrgBlastField)   blast = lrg_blast_field_new (NULL);
		g_autoptr(LrgAirFreeField) field = lrg_air_free_field_new ();
		g_autoptr(GPtrArray)       sounds = NULL;
		gfloat                     ear[3] = { (gfloat) metres[m], 0.0f, 0.0f };
		const guint                n = 3 * RATE;
		g_autofree gfloat         *p = g_new0 (gfloat, n);
		g_autofree gchar          *name = g_strdup_printf ("charge-150g-tnt__%03.0fm", metres[m]);
		guint                      i;

		/* the data are for the ground, so there is no other bounce */
		lrg_blast_field_add_charge (blast, at, 0.15, LRG_BLAST_BURST_GROUND, 0.5);
		sounds = lrg_blast_field_make_sounds (blast, ear);
		lrg_air_free_field_set_listener (field, ear);
		for (i = 0; i < sounds->len; i++)
			(void) lrg_air_free_field_play (field, g_ptr_array_index (sounds, i));
		lrg_audio_effect_process (LRG_AUDIO_EFFECT (field), p, n, 1, RATE);
		write_pair (dir, name, p, n);
	}
}

/* three shots through an unprotected ear: dull, and ringing afterwards */
static void
write_ear (const gchar *dir)
{
	g_autoptr(LrgAirMicrophone) hearing = lrg_air_microphone_new (LRG_AIR_MICROPHONE_EAR);
	g_autoptr(LrgShotProfile)   gun = lrg_shot_profile_new ();
	const gfloat                ear[3] = { 0.1f, 1.6f, -0.6f };
	g_autoptr(LrgAirFreeField)  field = new_field (ear, "concrete");
	const gfloat                muzzle[3] = { 0.0f, 1.5f, 0.0f };
	const gfloat                ahead[3] = { 0.0f, 0.0f, 1.0f };
	const guint                 n = 8 * RATE;
	g_autofree gfloat          *p = g_new0 (gfloat, n);
	guint                       i;

	for (i = 0; i < 3; i++)
	{
		g_autoptr(GPtrArray) sounds = lrg_shot_profile_make_sounds (gun, muzzle, ahead, 100.0, ear, 0.5 + 0.5 * i, i);
		guint                k;

		for (k = 0; k < sounds->len; k++)
			(void) lrg_air_free_field_play (field, g_ptr_array_index (sounds, k));
	}
	lrg_audio_effect_process (LRG_AUDIO_EFFECT (field), p, n, 1, RATE);
	lrg_audio_effect_process (LRG_AUDIO_EFFECT (hearing), p, n, 1, RATE);
	(void) write_wav (dir, "shooters-ear__three-shots.wav", p, n);
	g_print ("%-34s %.0f dB of hearing gone for now\n", "shooters-ear__three-shots", lrg_air_microphone_get_threshold_shift (hearing));
}

/* ==========================================================================
 * The level
 * ========================================================================== */

typedef struct
{
	LrgWorld3D         *world;
	LrgLevel           *level;
	LrgAirGunComponent *gun;
	LrgAirFreeField    *field;
	LrgAirMicrophone   *camera;
	guint               hits;
	guint               contacts;
} Range;

static void
on_hit (LrgAirGunComponent *gun,
        LrgImpact          *blow,
        gfloat             *point,
        gfloat             *normal,
        guint               body,
        gdouble             time,
        Range              *range)
{
	range->hits++;
}

static void
on_sound (LrgAirSoundBus *bus,
          LrgAirPulse    *sound,
          Range          *range)
{
	if (lrg_air_pulse_get_kind (sound) == LRG_AIR_PULSE_CONTACT)
		range->contacts++;
}

static gboolean
open_range (Range   *range,
            GError **error)
{
	LrgEntity3D              *entity;
	LrgAirSoundBus           *bus;
	g_autoptr(LrgAirMaterial) tile = lrg_air_material_new_preset ("tile");
	/* on the chest of who holds it */
	const gfloat              chest[3] = { 0.1f, 1.35f, 0.05f };

	memset (range, 0, sizeof *range);
	range->world = lrg_world3d_new ();
	range->level = lrg_level_load_world3d ("data/air/range.rlevel", range->world, error);
	if (range->level == NULL)
		return FALSE;
	entity = lrg_world3d_find_by_name (range->world, "Gun");
	range->gun = LRG_AIR_GUN_COMPONENT (lrg_entity3d_get_component (entity, LRG_TYPE_AIR_GUN_COMPONENT));
	range->field = lrg_air_free_field_new ();
	range->camera = lrg_air_microphone_new (LRG_AIR_MICROPHONE_BODY_CAMERA);
	lrg_air_free_field_set_ground (range->field, 0.0f, tile);
	bus = lrg_air_sound_bus_get (range->world);
	lrg_air_sound_bus_set_field (bus, range->field);
	lrg_air_sound_bus_set_listener (bus, chest);
	g_signal_connect (range->gun, "hit", G_CALLBACK (on_hit), range);
	g_signal_connect (bus, "sound", G_CALLBACK (on_sound), range);
	return TRUE;
}

static void
close_range (Range *range)
{
	g_clear_object (&range->level);
	g_clear_object (&range->world);
	g_clear_object (&range->field);
	g_clear_object (&range->camera);
}

/* What is fired in the film: one, two, three, the rest. */
static void
play_script (Range *range,
             guint  frame)
{
	LrgEntity3D *entity = lrg_world3d_find_by_name (range->world, "Gun");
	/* aims where there are tiles left */
	static const struct { guint frame; guint shots; gdouble apart; gfloat pitch; gfloat yaw; } script[] = {
		{ 40, 1, 0.0, 0.01f, 0.05f }, { 160, 2, 0.19, -0.06f, -0.03f }, { 290, 3, 0.36, 0.02f, 0.12f }, { 460, 17, 0.16, -0.02f, 0.03f }
	};
	guint i;

	/* the magazine wanders over the wall */
	if (frame > 460 && frame < 640)
	{
		gdouble t = (frame - 460) / 170.0;
		gfloat  aim[3] = { (gfloat) (-0.02 - 0.09 * sin (t * 7.0)), (gfloat) (0.2 - 0.3 * t), 0.0f };

		lrg_entity3d_set_rotation_euler (entity, aim);
	}
	for (i = 0; i < G_N_ELEMENTS (script); i++)
	{
		gfloat aim[3] = { script[i].pitch, script[i].yaw, 0.0f };

		if (frame + 10 == script[i].frame)
			lrg_entity3d_set_rotation_euler (entity, aim);
		if (frame != script[i].frame)
			continue;
		lrg_air_gun_component_reload (range->gun);
		(void) lrg_air_gun_component_fire (range->gun, script[i].shots, script[i].apart);
	}
}

static gint
run_window (const gchar *film,
            const gchar *screenshot,
            guint        frames)
{
	g_autoptr(GError)                 error = NULL;
	g_autoptr(GrlWindow)              window = NULL;
	g_autoptr(LrgWorld3DRenderer)     renderer = NULL;
	g_autoptr(GrlRenderTexture)       target = NULL;
	g_autoptr(LrgAudioEffectChain)    chain = NULL;
	g_autofree gfloat                *sound = NULL;
	g_autofree gchar                 *silent = NULL;
	gboolean                          scripted = film != NULL || screenshot != NULL;
	FILE                             *pipe = NULL;
	Range                             range;
	guint                             frame;
	gint64                            all = 0;
	gint64                            longest = 0;
	gint64                            begin = 0;
	gint                              result = 0;

	if (!open_range (&range, &error))
	{
		g_printerr ("air-range: %s\n", error->message);
		close_range (&range);
		return 1;
	}
	SetConfigFlags (FLAG_MSAA_4X_HINT);
	window = grl_window_new (WIDTH, HEIGHT, "air-range");
	renderer = lrg_world3d_renderer_new ();
	if (scripted)
	{
		target = grl_render_texture_new (WIDTH, HEIGHT);
		sound = g_new0 (gfloat, (gsize) frames * RATE / 60);
	}
	else
	{
		GrlAudioDevice *device = grl_audio_device_get_default ();

		if (device != NULL && !grl_audio_device_is_ready (device))
			grl_audio_device_init_audio (device);
		/* pascal, then a recorder */
		chain = lrg_audio_effect_chain_new ();
		lrg_audio_effect_chain_add (chain, LRG_AUDIO_EFFECT (range.field));
		lrg_audio_effect_chain_add (chain, LRG_AUDIO_EFFECT (range.camera));
		(void) lrg_audio_effect_chain_attach_mix (chain, 0);       /* whatever rate the device has */
		grl_window_set_target_fps (window, 60);
	}
	if (film != NULL)
	{
		g_autofree gchar *quoted = NULL;
		g_autofree gchar *command = NULL;

		silent = g_strconcat (film, ".silent.mp4", NULL);
		quoted = g_shell_quote (silent);
		command = g_strdup_printf ("ffmpeg -loglevel error -y -f rawvideo -pix_fmt rgba -s %dx%d -r 60 -i - "
		                           "-c:v libx264 -crf 19 -preset fast -pix_fmt yuv420p %s", WIDTH, HEIGHT, quoted);
		pipe = popen (command, "w");
	}
	for (frame = 0; scripted ? frame < frames : !grl_window_should_close (window); frame++)
	{
		if (scripted)
			play_script (&range, frame);
		else
		{
			/* the device's clock is not the level's */
			lrg_air_free_field_follow (range.field, lrg_world3d_get_fixed_time (range.world));
			if (IsMouseButtonPressed (MOUSE_BUTTON_LEFT))
				(void) lrg_air_gun_component_fire (range.gun, 1, 0.0);
			if (IsMouseButtonPressed (MOUSE_BUTTON_RIGHT))
				(void) lrg_air_gun_component_fire (range.gun, 0, 0.16);
			if (IsMouseButtonReleased (MOUSE_BUTTON_RIGHT))
				lrg_air_gun_component_release (range.gun);
			if (IsKeyPressed (KEY_R))
				lrg_air_gun_component_reload (range.gun);
		}
		{
			gint64 start = g_get_monotonic_time ();

			lrg_world3d_step (range.world, STEP);
			start = g_get_monotonic_time () - start;
			all += start;
			if (frame <= 10)
				begin = MAX (begin, start);
			if (frame > 10)          /* the tiles are cracked in the first */
				longest = MAX (longest, start);
		}
		if (!scripted)
		{
			grl_window_begin_drawing (window);
			lrg_world3d_renderer_render (renderer, range.world, NULL, NULL, 0, 0);
			DrawText ("left: one shot   right: hold for more   R: reload", 12, 10, 20, RAYWHITE);
			grl_window_end_drawing (window);
			continue;
		}
		/* one frame of sound for each picture; field clock and level clock
		 * are the same */
		lrg_audio_effect_process (LRG_AUDIO_EFFECT (range.field), sound + frame * RATE / 60, RATE / 60, 1, RATE);
		lrg_audio_effect_process (LRG_AUDIO_EFFECT (range.camera), sound + frame * RATE / 60, RATE / 60, 1, RATE);
		if (pipe == NULL && frame + 1 < frames)
			continue;
		grl_window_begin_drawing (window);
		lrg_world3d_renderer_render (renderer, range.world, NULL, target, WIDTH, HEIGHT);
		grl_window_end_drawing (window);
		{
			g_autoptr(GrlImage) image = grl_texture_to_image (grl_render_texture_get_texture (target));
			Image              *pixels = (Image *) grl_image_get_handle (image);

			grl_image_flip_vertical (image);
			if (pipe != NULL)
			{
				gsize size = (gsize) WIDTH * HEIGHT * 4;

				if (pixels->format != PIXELFORMAT_UNCOMPRESSED_R8G8B8A8 || fwrite (pixels->data, 1, size, pipe) != size)
				{
					result = 1;
					break;
				}
			}
			if (screenshot != NULL && frame + 1 == frames)
				(void) grl_image_export (image, screenshot);
		}
	}
	if (pipe != NULL)
	{
		g_autofree gchar *dir = g_path_get_dirname (film);
		g_autofree gchar *name = g_strconcat (film, ".wav", NULL);
		g_autofree gchar *base = g_path_get_basename (name);
		g_autofree gchar *a = g_shell_quote (silent);
		g_autofree gchar *b = g_shell_quote (name);
		g_autofree gchar *c = g_shell_quote (film);
		g_autofree gchar *command = g_strdup_printf ("ffmpeg -loglevel error -y -i %s -i %s -c:v copy -c:a aac -b:a 256k -shortest %s", a, b, c);

		(void) pclose (pipe);
		(void) write_wav (dir, base, sound, frames * RATE / 60);
		if (system (command) != 0)
			result = 1;
		(void) g_unlink (silent);
	}
	if (scripted)
		g_print ("%.2f ms a step of physics, breaking and sound, %.1f ms the longest; %.1f ms while the level begins\n"
		         "%u hits, %u contacts heard, %u tiles broken\n", all / 1000.0 / frames, longest / 1000.0, begin / 1000.0, range.hits, range.contacts, ({
			LrgDestructionWorld *things = lrg_world3d_get_destruction (range.world);
			guint                broken = 0;
			guint                i;

			for (i = 0; i < lrg_destruction_world_get_count (things); i++)
				broken += lrg_destructible_get_state (lrg_destruction_world_get_nth (things, i)) >= LRG_DESTRUCTIBLE_STATE_BROKEN;
			broken;
		}));
	if (chain != NULL)
		lrg_audio_effect_chain_detach_mix (chain);
	lrg_world3d_renderer_release (renderer);
	g_clear_object (&renderer);
	g_clear_object (&target);
	close_range (&range);
	return result;
}

/* ==========================================================================
 * What it costs
 * ========================================================================== */

static void
bench (void)
{
	g_autoptr(LrgShotProfile)  gun = lrg_shot_profile_new ();
	g_autoptr(LrgAirFreeField) field = lrg_air_free_field_new ();
	const gfloat               muzzle[3] = { 0.0f, 1.5f, 0.0f };
	const gfloat               ahead[3] = { 0.0f, 0.0f, 1.0f };
	const gfloat               ear[3] = { 3.0f, 1.5f, 10.0f };
	static const gchar *const  mics[] = { "measuring", "body camera", "phone", "ear" };
	gint64                     start;
	guint                      i;
	guint                      n;

#define TIME(what, count, code) \
	start = g_get_monotonic_time (); \
	for (i = 0; i < (count); i++) { code; } \
	g_print ("%-42s %8.3f ms\n", what, (g_get_monotonic_time () - start) / 1000.0 / (count))

	TIME ("a shot: blast, crack, action", 100, g_ptr_array_unref (lrg_shot_profile_make_sounds (gun, muzzle, ahead, 100.0, ear, 0.0, i)));
	TIME ("a muzzle blast", 100, g_free (lrg_shot_profile_make_muzzle (gun, 0.0, i, &n)));
	{
		LrgImpact blow;

		lrg_impact_init (&blow, LRG_IMPACT_BODY_CASING, LRG_IMPACT_MATERIAL_BRASS, LRG_IMPACT_MATERIAL_TILE);
		TIME ("a casing on tile", 100, blow.seed = i; g_free (lrg_impact_synthesize (&blow, &n)));
		blow.surface = LRG_IMPACT_MATERIAL_WOOD_FLOOR;
		TIME ("a casing on wood", 100, blow.seed = i; g_free (lrg_impact_synthesize (&blow, &n)));
		lrg_impact_init (&blow, LRG_IMPACT_BODY_BULLET, LRG_IMPACT_MATERIAL_LEAD, LRG_IMPACT_MATERIAL_TILE);
		TIME ("a bullet into tile", 100, blow.seed = i; g_free (lrg_impact_synthesize (&blow, &n)));
	}
	lrg_air_free_field_set_listener (field, ear);
	{
		g_autofree gfloat     *p = lrg_shot_profile_make_muzzle (gun, 0.0, 0, &n);
		g_autoptr(LrgAirPulse) sound = lrg_air_pulse_new (LRG_AIR_PULSE_MUZZLE, p, n, muzzle, 0.0);

		TIME ("carrying a blast to the listener", 100, (void) lrg_air_free_field_play (field, sound));
	}
	{
		LrgBlastWave wave;

		TIME ("a blast wave from the data", 1000, (void) lrg_blast_wave_init (&wave, 1.0, 5.0 + i, LRG_BLAST_BURST_GROUND));
	}
	for (n = 0; n < G_N_ELEMENTS (mics); n++)
	{
		g_autoptr(LrgAirMicrophone) mic = lrg_air_microphone_new (n);
		g_autofree gfloat          *p = g_new0 (gfloat, 512 * 2);
		g_autofree gchar           *what = g_strdup_printf ("%s, 1 s of stereo", mics[n]);

		start = g_get_monotonic_time ();
		for (i = 0; i < 10 * RATE / 512; i++)
		{
			p[0] = 100.0f;
			lrg_audio_effect_process (LRG_AUDIO_EFFECT (mic), p, 512, 2, RATE);
		}
		g_print ("%-42s %8.3f ms\n", what, (g_get_monotonic_time () - start) / 10000.0);
	}
}

int
main (int   argc,
      char *argv[])
{
	g_autoptr(GOptionContext) context = NULL;
	g_autoptr(GError)         error = NULL;
	g_autofree gchar         *out = NULL;
	g_autofree gchar         *film = NULL;
	g_autofree gchar         *screenshot = NULL;
	g_autofree gchar         *weapon = NULL;
	gint                      frames = 0;
	gboolean                  costs = FALSE;
	gboolean                  license = FALSE;
	GOptionEntry              entries[] = {
		{ "out", 'o', 0, G_OPTION_ARG_FILENAME, &out, "Write WAV files into DIR", "DIR" },
		{ "weapon", 'w', 0, G_OPTION_ARG_STRING, &weapon, "Weapon of --out (default: pistol-9mm)", "PRESET" },
		{ "film", 'f', 0, G_OPTION_ARG_FILENAME, &film, "Write a film with sound (needs ffmpeg)", "FILE" },
		{ "screenshot", 's', 0, G_OPTION_ARG_FILENAME, &screenshot, "Write the last of --frames frames", "FILE" },
		{ "frames", 'n', 0, G_OPTION_ARG_INT, &frames, "Frames of --film and --screenshot (default: 860)", "N" },
		{ "bench", 'b', 0, G_OPTION_ARG_NONE, &costs, "Show what the sound costs", NULL },
		{ "license", 'l', 0, G_OPTION_ARG_NONE, &license, "Show the license", NULL },
		{ NULL, 0, 0, 0, NULL, NULL, NULL }
	};

	context = g_option_context_new ("- a pistol and a tiled wall");
	g_option_context_add_main_entries (context, entries, NULL);
	g_option_context_set_description (context,
		"Run it from the examples directory.\n\nExamples:\n"
		"  air-range\n"
		"  air-range --out /tmp/shots --weapon rifle-556\n"
		"  air-range --film /tmp/range.mp4\n");
	if (!g_option_context_parse (context, &argc, &argv, &error))
	{
		g_printerr ("air-range: %s\n", error->message);
		return 1;
	}
	if (license)
	{
		g_print ("%s", license_text);
		return 0;
	}
	if (frames <= 0)
		frames = 860;
	if (costs)
	{
		bench ();
		return 0;
	}
	if (out != NULL)
	{
		g_autoptr(LrgShotProfile) known = lrg_shot_profile_new_preset (weapon != NULL ? weapon : "pistol-9mm");

		if (known == NULL)
		{
			g_printerr ("air-range: no weapon is called %s\n", weapon);
			return 1;
		}
		if (g_mkdir_with_parents (out, 0755) != 0)
		{
			g_printerr ("air-range: cannot make %s\n", out);
			return 1;
		}
		write_shots (out, weapon != NULL ? weapon : "pistol-9mm");
		if (weapon == NULL)
		{
			write_casings (out);
			write_blasts (out);
			write_ear (out);
		}
		return 0;
	}
	if (!lrg_engine_startup (lrg_engine_get_default (), &error))
	{
		g_printerr ("air-range: %s\n", error->message);
		return 1;
	}
	lrg_registry_register_builtin (lrg_engine_get_registry (lrg_engine_get_default ()));
	return run_window (film, screenshot, (guint) frames);
}
