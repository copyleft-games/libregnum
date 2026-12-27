/* test-listening.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What the player listens with, from the settings to the sound of a level: speakers,
 * headphones, one ear, and a headset that turns.
 */

#include <glib.h>
#include <math.h>
#include <string.h>
#include <libregnum.h>

#define RATE  (48000u)
#define FRAME (1.0f / 60.0f)

static LrgWaveData *
noise (void)
{
	g_autoptr(GRand)   rand = g_rand_new_with_seed (11);
	g_autofree gfloat *x = g_new (gfloat, RATE);
	guint              i;

	for (i = 0; i < RATE; i++)
		x[i] = (gfloat) g_rand_double_range (rand, -0.3, 0.3);
	return lrg_wave_data_new_from_samples (RATE, 32, 1, (const guint8 *) x, RATE * sizeof (gfloat));
}

/* How much louder the right side is than the left one, dB. */
static gdouble
to_the_right (LrgAudioMixer *mixer)
{
	g_autofree gfloat *skip = NULL;
	g_autofree gfloat *out = NULL;
	gdouble            side[2] = { 1e-9, 1e-9 };
	gsize              n, i;

	skip = lrg_audio_mixer_render (mixer, 4096, &n);
	out = lrg_audio_mixer_render (mixer, 8192, &n);
	for (i = 0; i < n; i++)
		side[i % 2] += (gdouble) out[i] * out[i];
	return 10.0 * log10 (side[1] / side[0]);
}

/* The mixer gets a head with headphones, and only then. */
static void
test_manager (void)
{
	g_autoptr(LrgAudioManager) manager = g_object_new (LRG_TYPE_AUDIO_MANAGER, NULL);
	g_autoptr(LrgAudioMixer)   mixer = lrg_audio_mixer_new (RATE, 2);
	g_autoptr(LrgAudioMixer)   slow = lrg_audio_mixer_new (22050, 2);
	g_autoptr(LrgAudioMixer)   single = lrg_audio_mixer_new (RATE, 1);
	g_autoptr(LrgBinaural)     own = lrg_binaural_new (NULL, RATE, 1, NULL);
	g_autoptr(LrgBinaural)     later = lrg_binaural_new (NULL, RATE, 1, NULL);
	g_autoptr(LrgHrtf)         hears = NULL;
	const gchar               *head = "x";
	GLogLevelFlags             fatal;

	g_assert_nonnull (own);
	/* a game that sets a head itself keeps it as long as the player says nothing */
	lrg_audio_mixer_set_binaural (mixer, own);
	lrg_audio_manager_set_mixer (manager, mixer);
	g_assert_true (lrg_audio_mixer_get_binaural (mixer) == own);
	g_assert_cmpint (lrg_audio_manager_get_listening (manager, &head), ==, LRG_AUDIO_LISTENING_GAME);
	g_assert_null (head);

	lrg_audio_manager_set_listening (manager, LRG_AUDIO_LISTENING_SPEAKERS, NULL);
	g_assert_null (lrg_audio_mixer_get_binaural (mixer));
	lrg_audio_manager_set_listening (manager, LRG_AUDIO_LISTENING_HEADPHONES, "h19");
	g_assert_cmpint (lrg_audio_manager_get_listening (manager, &head), ==, LRG_AUDIO_LISTENING_HEADPHONES);
	g_assert_cmpstr (head, ==, "h19");
	g_assert_nonnull (lrg_audio_mixer_get_binaural (mixer));
	hears = lrg_binaural_get_head (lrg_audio_mixer_get_binaural (mixer));
	g_assert_cmpstr (lrg_hrtf_get_name (hears), !=, NULL);

	/* one ear needs no head */
	g_assert_false (lrg_audio_manager_get_mono (manager));
	lrg_audio_manager_set_mono (manager, TRUE);
	g_assert_true (lrg_audio_manager_get_mono (manager));
	g_assert_true (grl_audio_device_get_mono ());
	g_assert_null (lrg_audio_mixer_get_binaural (mixer));
	lrg_audio_manager_set_mono (manager, FALSE);
	g_assert_false (grl_audio_device_get_mono ());
	g_assert_nonnull (lrg_audio_mixer_get_binaural (mixer));

	/* another mixer gets it at its own rate, the old one gives it back; one with a
	 * single channel has no use for it */
	lrg_audio_manager_set_mixer (manager, slow);
	g_assert_true (lrg_audio_mixer_get_binaural (mixer) == own);
	g_assert_nonnull (lrg_audio_mixer_get_binaural (slow));
	g_assert_cmpuint (lrg_binaural_get_rate (lrg_audio_mixer_get_binaural (slow)), ==, 22050);
	lrg_audio_manager_set_mixer (manager, single);
	g_assert_null (lrg_audio_mixer_get_binaural (single));

	/* a head that is not there */
	lrg_audio_manager_set_mixer (manager, mixer);
	fatal = g_log_set_always_fatal (G_LOG_FATAL_MASK);
	lrg_audio_manager_set_listening (manager, LRG_AUDIO_LISTENING_HEADPHONES, "nobody");
	g_log_set_always_fatal (fatal);
	g_assert_nonnull (lrg_audio_mixer_get_binaural (mixer));
	{
		g_autoptr(LrgHrtf) other = lrg_binaural_get_head (lrg_audio_mixer_get_binaural (mixer));
		g_autoptr(LrgHrtf) usual = lrg_hrtf_new_named ("ku100", NULL);

		g_assert_cmpstr (lrg_hrtf_get_name (other), ==, lrg_hrtf_get_name (usual));
		g_assert_cmpstr (lrg_hrtf_get_name (other), !=, lrg_hrtf_get_name (hears));
	}
	/* what the game set is back, whichever way the player came and went */
	lrg_audio_manager_set_listening (manager, LRG_AUDIO_LISTENING_GAME, NULL);
	g_assert_true (lrg_audio_mixer_get_binaural (mixer) == own);
	lrg_audio_manager_set_listening (manager, LRG_AUDIO_LISTENING_GAME, "h19");
	g_assert_true (lrg_audio_mixer_get_binaural (mixer) == own);
	lrg_audio_manager_set_mono (manager, TRUE);
	g_assert_null (lrg_audio_mixer_get_binaural (mixer));
	lrg_audio_manager_set_listening (manager, LRG_AUDIO_LISTENING_SPEAKERS, NULL);
	lrg_audio_manager_set_mono (manager, FALSE);
	g_assert_null (lrg_audio_mixer_get_binaural (mixer));
	lrg_audio_manager_set_listening (manager, LRG_AUDIO_LISTENING_GAME, NULL);
	g_assert_true (lrg_audio_mixer_get_binaural (mixer) == own);

	/* also one that it set meanwhile, and when the manager goes */
	lrg_audio_manager_set_listening (manager, LRG_AUDIO_LISTENING_HEADPHONES, NULL);
	lrg_audio_mixer_set_binaural (mixer, later);
	lrg_audio_manager_set_listening (manager, LRG_AUDIO_LISTENING_SPEAKERS, NULL);
	g_assert_null (lrg_audio_mixer_get_binaural (mixer));
	g_clear_object (&manager);
	g_assert_true (lrg_audio_mixer_get_binaural (mixer) == later);
}

/* The settings are kept, put back, and reach the manager; the output is only
 * remembered while no device is open. */
static void
test_settings (void)
{
	g_autoptr(LrgAudioSettings) settings = lrg_audio_settings_new ();
	g_autoptr(LrgAudioSettings) again = lrg_audio_settings_new ();
	g_autoptr(GVariant)         saved = NULL;
	g_autoptr(GVariant)         odd = NULL;
	g_autoptr(GError)           error = NULL;
	LrgAudioManager            *manager = lrg_audio_manager_get_default ();
	const gchar                *head = NULL;
	GVariantBuilder             builder;

	g_assert_cmpint (lrg_audio_settings_get_listening (settings), ==, LRG_AUDIO_LISTENING_GAME);
	g_assert_null (lrg_audio_settings_get_head (settings));
	lrg_audio_settings_set_listening (settings, LRG_AUDIO_LISTENING_HEADPHONES);
	lrg_audio_settings_set_head (settings, "h10");
	lrg_audio_settings_set_mono_audio (settings, TRUE);
	lrg_audio_settings_set_audio_device (settings, "Headset");
	saved = g_variant_ref_sink (lrg_settings_group_serialize (LRG_SETTINGS_GROUP (settings), &error));
	g_assert_no_error (error);
	g_assert_true (lrg_settings_group_deserialize (LRG_SETTINGS_GROUP (again), saved, &error));
	g_assert_no_error (error);
	g_assert_cmpint (lrg_audio_settings_get_listening (again), ==, LRG_AUDIO_LISTENING_HEADPHONES);
	g_assert_cmpstr (lrg_audio_settings_get_head (again), ==, "h10");

	lrg_settings_group_apply (LRG_SETTINGS_GROUP (again));
	g_assert_cmpint (lrg_audio_manager_get_listening (manager, &head), ==, LRG_AUDIO_LISTENING_HEADPHONES);
	g_assert_cmpstr (head, ==, "h10");
	g_assert_true (lrg_audio_manager_get_mono (manager));
	g_assert_true (grl_audio_device_get_mono ());
	g_assert_null (grl_audio_device_get_output ());

	/* settings without a head and an output take away those that were there */
	{
		g_autoptr(LrgAudioSettings) plain = lrg_audio_settings_new ();
		g_autoptr(GVariant)         none = g_variant_ref_sink (lrg_settings_group_serialize (LRG_SETTINGS_GROUP (plain), &error));

		g_assert_no_error (error);
		g_assert_true (lrg_settings_group_deserialize (LRG_SETTINGS_GROUP (again), none, &error));
		g_assert_null (lrg_audio_settings_get_head (again));
		g_assert_null (lrg_audio_settings_get_audio_device (again));
	}

	/* a word nobody knows, from a newer game or by hand */
	g_variant_builder_init (&builder, G_VARIANT_TYPE_VARDICT);
	g_variant_builder_add (&builder, "{sv}", "listening", g_variant_new_string ("bones"));
	odd = g_variant_ref_sink (g_variant_builder_end (&builder));
	g_assert_true (lrg_settings_group_deserialize (LRG_SETTINGS_GROUP (again), odd, &error));
	g_assert_cmpint (lrg_audio_settings_get_listening (again), ==, LRG_AUDIO_LISTENING_GAME);

	lrg_settings_group_reset (LRG_SETTINGS_GROUP (settings));
	g_assert_null (lrg_audio_settings_get_head (settings));
	lrg_audio_settings_set_head (settings, "");
	g_assert_null (lrg_audio_settings_get_head (settings));
	lrg_settings_group_apply (LRG_SETTINGS_GROUP (settings));
	g_assert_cmpint (lrg_audio_manager_get_listening (manager, NULL), ==, LRG_AUDIO_LISTENING_GAME);
	g_assert_false (lrg_audio_manager_get_mono (manager));
}

/* A sound of a level in the mixer: from where it is with a head, by balance without
 * one or when it is not wholly in the world; and a headset that turns takes the ears
 * along. */
static void
test_level (void)
{
	g_autoptr(LrgWorld3D)            world = lrg_world3d_new ();
	g_autoptr(LrgAudioManager)       manager = g_object_new (LRG_TYPE_AUDIO_MANAGER, NULL);
	g_autoptr(LrgAudioMixer)         mixer = lrg_audio_mixer_new (RATE, 2);
	g_autoptr(LrgWaveData)           wave = noise ();
	g_autoptr(LrgVRStub)             headset = lrg_vr_stub_new_simulated ();
	g_autoptr(LrgEntity3D)           room = lrg_entity3d_new ();
	g_autoptr(LrgEntity3D)           head = lrg_entity3d_new ();
	g_autoptr(LrgEntity3D)           radio = lrg_entity3d_new ();
	g_autoptr(LrgVRHeadComponent)    follows = lrg_vr_head_component_new ();
	g_autoptr(LrgComponent)          ears = NULL;
	g_autoptr(LrgComponent)          source = NULL;
	/* a metre and a half up, turned by 90 degrees to the right: -z of the head is +x */
	const gfloat                     turned[16] = { 0, 0, 1, 0, 0, 1, 0, 0, -1, 0, 0, 0, 0, 1.5f, 0, 1 };
	const gfloat                     ahead[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 1.5f, 0, 1 };
	const gfloat                     round[3] = { 0.0f, (gfloat) G_PI, 0.0f };
	gfloat                           at[3], forward[3], up[3];
	gdouble                          balance;

	ears = g_object_new (LRG_TYPE_AUDIO_LISTENER_COMPONENT, "audio-manager", manager, NULL);
	source = g_object_new (LRG_TYPE_AUDIO_SOURCE_COMPONENT, "audio-manager", manager, "wave", wave, "loop", TRUE,
	                       "bus", "master", "autoplay", TRUE, "min-distance", 1.0f, "doppler-factor", 0.0f, NULL);
	lrg_audio_manager_set_mixer (manager, mixer);
	lrg_entity3d_set_position_xyz (room, 10.0f, 0.0f, 0.0f);
	lrg_entity3d_set_position_xyz (head, 0.0f, 1.0f, 0.0f);
	lrg_entity3d_set_position_xyz (radio, 13.0f, 1.0f, 0.0f);
	lrg_entity3d_add_child (room, head);
	lrg_entity3d_add_component (head, LRG_COMPONENT (follows));
	lrg_entity3d_add_component (head, ears);
	lrg_entity3d_add_component (radio, source);
	lrg_world3d_add_entity (world, room);
	lrg_world3d_add_entity (world, radio);

	/* no headset: the head stays where the level has it; the sound is on the right */
	lrg_world3d_step (world, FRAME);
	lrg_audio_manager_get_listener (manager, at, forward, up);
	g_assert_cmpfloat_with_epsilon (at[0], 10.0f, 1e-5f);
	g_assert_cmpfloat_with_epsilon (at[1], 1.0f, 1e-5f);
	balance = to_the_right (mixer);
	g_assert_cmpfloat (balance, >, 40.0);

	/* with headphones both ears hear it, the right one more */
	lrg_audio_manager_set_listening (manager, LRG_AUDIO_LISTENING_HEADPHONES, NULL);
	lrg_world3d_step (world, FRAME);
	balance = to_the_right (mixer);
	g_assert_cmpfloat (balance, >, 5.0);
	g_assert_cmpfloat (balance, <, 25.0);

	/* one that is half in the world keeps the balance */
	g_object_set (source, "spatial-blend", 0.5f, NULL);
	lrg_world3d_step (world, FRAME);
	g_assert_cmpfloat_with_epsilon (to_the_right (mixer), 6.02, 0.1);
	g_object_set (source, "spatial-blend", 1.0f, NULL);

	/* a headset that nobody started yet moves nothing */
	g_assert_null (lrg_vr_head_component_get_service (follows));
	g_assert_null (lrg_vr_service_get_default ());
	lrg_vr_service_set_default (LRG_VR_SERVICE (headset));
	g_assert_true (lrg_vr_service_get_default () == LRG_VR_SERVICE (headset));
	lrg_vr_stub_set_hmd_pose (headset, turned);
	lrg_world3d_step (world, FRAME);
	lrg_audio_manager_get_listener (manager, at, forward, up);
	g_assert_cmpfloat_with_epsilon (at[1], 1.0f, 1e-5f);

	/* started, it does: the sound is in front now, and on the left when the player
	 * turns round */
	g_assert_true (lrg_vr_service_initialize (LRG_VR_SERVICE (headset), NULL));
	lrg_world3d_step (world, FRAME);
	lrg_audio_manager_get_listener (manager, at, forward, up);
	g_assert_cmpfloat_with_epsilon (at[0], 10.0f, 1e-5f);
	g_assert_cmpfloat_with_epsilon (at[1], 1.5f, 1e-5f);
	g_assert_cmpfloat_with_epsilon (forward[0], 1.0f, 1e-5f);
	g_assert_cmpfloat (fabs (to_the_right (mixer)), <, 1.5);
	lrg_vr_stub_set_hmd_pose (headset, ahead);
	lrg_entity3d_set_rotation_euler (room, round);
	lrg_world3d_step (world, FRAME);
	g_assert_cmpfloat (to_the_right (mixer), <, -5.0);

	/* one of its own, and a player twice as large */
	lrg_vr_head_component_set_service (follows, LRG_VR_SERVICE (headset));
	lrg_vr_service_set_default (NULL);
	g_object_set (follows, "scale", 2.0f, NULL);
	lrg_world3d_step (world, FRAME);
	lrg_audio_manager_get_listener (manager, at, forward, up);
	g_assert_cmpfloat_with_epsilon (at[1], 3.0f, 1e-5f);
}

/* The air of a level hears as the player listens; for a film as the level says. */
static void
test_air (void)
{
	g_autoptr(LrgWorld3D)  world = lrg_world3d_new ();
	g_autoptr(LrgEntity3D) entity = lrg_entity3d_new ();
	g_autoptr(LrgHrtf)     own = NULL;
	g_autoptr(LrgHrtf)     now = NULL;
	g_autoptr(GObject)     air = g_object_new (LRG_TYPE_AIR_SOUND_COMPONENT, "cell", 0.5f, "live-cell", 0.0f, NULL);
	LrgAudioManager       *manager = lrg_audio_manager_get_default ();
	LrgAirSound           *sound = lrg_air_sound_component_get_sound (LRG_AIR_SOUND_COMPONENT (air));

	lrg_entity3d_add_component (entity, LRG_COMPONENT (air));
	lrg_world3d_add_entity (world, entity);
	lrg_world3d_step (world, FRAME);
	g_assert_cmpint (lrg_air_sound_get_ears (sound), ==, LRG_AIR_EARS_HEADPHONES);
	/* a head that a program gave stays when the ears change */
	own = lrg_hrtf_new_named ("h11", NULL);
	g_assert_nonnull (own);
	lrg_air_sound_set_head (sound, own);

	lrg_audio_manager_set_listening (manager, LRG_AUDIO_LISTENING_SPEAKERS, NULL);
	lrg_world3d_step (world, FRAME);
	g_assert_cmpint (lrg_air_sound_get_ears (sound), ==, LRG_AIR_EARS_SPEAKERS);
	lrg_audio_manager_set_listening (manager, LRG_AUDIO_LISTENING_HEADPHONES, NULL);
	lrg_world3d_step (world, FRAME);
	g_assert_cmpint (lrg_air_sound_get_ears (sound), ==, LRG_AIR_EARS_BINAURAL);
	now = lrg_air_sound_get_head (sound);
	g_assert_true (now == own);
	lrg_audio_manager_set_mono (manager, TRUE);
	lrg_world3d_step (world, FRAME);
	g_assert_cmpint (lrg_air_sound_get_ears (sound), ==, LRG_AIR_EARS_POINT);
	lrg_audio_manager_set_mono (manager, FALSE);

	lrg_audio_manager_set_listening (manager, LRG_AUDIO_LISTENING_SPEAKERS, NULL);
	lrg_air_sound_set_offline (sound, TRUE);
	lrg_world3d_step (world, FRAME);
	g_assert_cmpint (lrg_air_sound_get_ears (sound), ==, LRG_AIR_EARS_HEADPHONES);
	lrg_audio_manager_set_listening (manager, LRG_AUDIO_LISTENING_GAME, NULL);
}

int
main (int   argc,
      char *argv[])
{
	g_autofree gchar *heads = NULL;

	g_test_init (&argc, &argv, NULL);
	heads = g_test_build_filename (G_TEST_DIST, "..", "data", "hrtf", NULL);
	g_setenv ("LRG_HRTF_PATH", heads, TRUE);
	/* applying the settings opens the device; this opens none */
	g_setenv ("GRL_AUDIO_BACKEND", "none", TRUE);
	g_test_add_func ("/listening/manager", test_manager);
	g_test_add_func ("/listening/settings", test_settings);
	g_test_add_func ("/listening/level", test_level);
	g_test_add_func ("/listening/air", test_air);
	return g_test_run ();
}
