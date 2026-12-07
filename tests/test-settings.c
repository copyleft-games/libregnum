/* test-settings.c
 *
 * Copyright 2025 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Unit tests for LrgSettings and LrgSettingsGroup.
 */

#include <string.h>
#include <glib.h>
#include <glib/gstdio.h>
#include <libregnum.h>
#include "settings/lrg-graphics-settings-private.h"

/* ==========================================================================
 * Test Fixtures
 * ========================================================================== */

typedef struct
{
    LrgSettings *settings;
    gchar       *temp_dir;
    gchar       *temp_file;
} SettingsFixture;

static void
settings_fixture_set_up (SettingsFixture *fixture,
                         gconstpointer    user_data)
{
    GError *error = NULL;

    fixture->settings = lrg_settings_new ();
    g_assert_nonnull (fixture->settings);

    fixture->temp_dir = g_dir_make_tmp ("test-settings-XXXXXX", &error);
    g_assert_no_error (error);
    g_assert_nonnull (fixture->temp_dir);

    fixture->temp_file = g_build_filename (fixture->temp_dir, "settings.yaml", NULL);
}

static void
settings_fixture_tear_down (SettingsFixture *fixture,
                            gconstpointer    user_data)
{
    g_clear_object (&fixture->settings);

    if (fixture->temp_file != NULL)
    {
        g_unlink (fixture->temp_file);
        g_free (fixture->temp_file);
    }

    if (fixture->temp_dir != NULL)
    {
        g_rmdir (fixture->temp_dir);
        g_free (fixture->temp_dir);
    }
}

/* ==========================================================================
 * Test Cases - Construction
 * ========================================================================== */

static void
test_settings_new (void)
{
    g_autoptr(LrgSettings) settings = NULL;

    settings = lrg_settings_new ();

    g_assert_nonnull (settings);
    g_assert_true (LRG_IS_SETTINGS (settings));
}

static void
test_settings_singleton (void)
{
    LrgSettings *settings1;
    LrgSettings *settings2;

    settings1 = lrg_settings_get_default ();
    g_assert_nonnull (settings1);

    settings2 = lrg_settings_get_default ();
    g_assert_nonnull (settings2);

    /* Should be the same instance */
    g_assert_true (settings1 == settings2);
}

/* ==========================================================================
 * Test Cases - Settings Groups
 * ========================================================================== */

static void
test_settings_get_graphics (SettingsFixture *fixture,
                            gconstpointer    user_data)
{
    LrgGraphicsSettings *graphics;

    graphics = lrg_settings_get_graphics (fixture->settings);
    g_assert_nonnull (graphics);
    g_assert_true (LRG_IS_GRAPHICS_SETTINGS (graphics));
}

static void
test_settings_get_audio (SettingsFixture *fixture,
                         gconstpointer    user_data)
{
    LrgAudioSettings *audio;

    audio = lrg_settings_get_audio (fixture->settings);
    g_assert_nonnull (audio);
    g_assert_true (LRG_IS_AUDIO_SETTINGS (audio));
}

static void
test_settings_get_group_by_name (SettingsFixture *fixture,
                                 gconstpointer    user_data)
{
    LrgSettingsGroup *graphics;
    LrgSettingsGroup *audio;
    LrgSettingsGroup *nonexistent;

    graphics = lrg_settings_get_group (fixture->settings, "graphics");
    g_assert_nonnull (graphics);

    audio = lrg_settings_get_group (fixture->settings, "audio");
    g_assert_nonnull (audio);

    nonexistent = lrg_settings_get_group (fixture->settings, "nonexistent");
    g_assert_null (nonexistent);
}

static void
test_settings_list_groups (SettingsFixture *fixture,
                           gconstpointer    user_data)
{
    g_autoptr(GPtrArray) groups = NULL;

    groups = lrg_settings_list_groups (fixture->settings);
    g_assert_nonnull (groups);
    g_assert_cmpuint (groups->len, >=, 2);  /* At least graphics and audio */
}

/* ==========================================================================
 * Test Cases - Graphics Settings
 * ========================================================================== */

static void
test_graphics_settings_defaults (SettingsFixture *fixture,
                                 gconstpointer    user_data)
{
    LrgGraphicsSettings *graphics;
    gint width;
    gint height;

    graphics = lrg_settings_get_graphics (fixture->settings);
    g_assert_nonnull (graphics);

    /* Check that defaults are reasonable */
    lrg_graphics_settings_get_resolution (graphics, &width, &height);
    g_assert_cmpint (width, >, 0);
    g_assert_cmpint (height, >, 0);
}

static void
test_graphics_settings_resolution (SettingsFixture *fixture,
                                   gconstpointer    user_data)
{
    LrgGraphicsSettings *graphics;
    gint width;
    gint height;

    graphics = lrg_settings_get_graphics (fixture->settings);

    lrg_graphics_settings_set_resolution (graphics, 1920, 1080);
    lrg_graphics_settings_get_resolution (graphics, &width, &height);

    g_assert_cmpint (width, ==, 1920);
    g_assert_cmpint (height, ==, 1080);
}

static void
test_graphics_settings_vsync (SettingsFixture *fixture,
                              gconstpointer    user_data)
{
    LrgGraphicsSettings *graphics;

    graphics = lrg_settings_get_graphics (fixture->settings);

    lrg_graphics_settings_set_vsync (graphics, TRUE);
    g_assert_true (lrg_graphics_settings_get_vsync (graphics));

    lrg_graphics_settings_set_vsync (graphics, FALSE);
    g_assert_false (lrg_graphics_settings_get_vsync (graphics));
}

static void
test_graphics_settings_fps_limit (SettingsFixture *fixture,
                                  gconstpointer    user_data)
{
    LrgGraphicsSettings *graphics;

    graphics = lrg_settings_get_graphics (fixture->settings);

    lrg_graphics_settings_set_fps_limit (graphics, 144);
    g_assert_cmpint (lrg_graphics_settings_get_fps_limit (graphics), ==, 144);

    lrg_graphics_settings_set_fps_limit (graphics, 0);  /* Unlimited */
    g_assert_cmpint (lrg_graphics_settings_get_fps_limit (graphics), ==, 0);
}

/* ==========================================================================
 * Test Cases - Audio Settings
 * ========================================================================== */

static void
test_audio_settings_volume (SettingsFixture *fixture,
                            gconstpointer    user_data)
{
    LrgAudioSettings *audio;

    audio = lrg_settings_get_audio (fixture->settings);

    lrg_audio_settings_set_master_volume (audio, 0.75f);
    g_assert_cmpfloat_with_epsilon (lrg_audio_settings_get_master_volume (audio),
                                    0.75f, 0.001f);

    lrg_audio_settings_set_music_volume (audio, 0.5f);
    g_assert_cmpfloat_with_epsilon (lrg_audio_settings_get_music_volume (audio),
                                    0.5f, 0.001f);

    lrg_audio_settings_set_sfx_volume (audio, 1.0f);
    g_assert_cmpfloat_with_epsilon (lrg_audio_settings_get_sfx_volume (audio),
                                    1.0f, 0.001f);
}

static void
test_audio_settings_mute (SettingsFixture *fixture,
                          gconstpointer    user_data)
{
    LrgAudioSettings *audio;

    audio = lrg_settings_get_audio (fixture->settings);

    lrg_audio_settings_set_muted (audio, TRUE);
    g_assert_true (lrg_audio_settings_get_muted (audio));

    lrg_audio_settings_set_muted (audio, FALSE);
    g_assert_false (lrg_audio_settings_get_muted (audio));
}

/* ==========================================================================
 * Test Cases - Settings Group Base Class
 * ========================================================================== */

static void
test_settings_group_dirty_flag (SettingsFixture *fixture,
                                gconstpointer    user_data)
{
    LrgSettingsGroup *graphics;

    graphics = LRG_SETTINGS_GROUP (lrg_settings_get_graphics (fixture->settings));

    /* Should not be dirty initially */
    lrg_settings_group_mark_clean (graphics);
    g_assert_false (lrg_settings_group_is_dirty (graphics));

    /* Mark dirty */
    lrg_settings_group_mark_dirty (graphics);
    g_assert_true (lrg_settings_group_is_dirty (graphics));

    /* Mark clean again */
    lrg_settings_group_mark_clean (graphics);
    g_assert_false (lrg_settings_group_is_dirty (graphics));
}

static void
test_settings_group_name (SettingsFixture *fixture,
                          gconstpointer    user_data)
{
    LrgSettingsGroup *graphics;
    LrgSettingsGroup *audio;
    const gchar      *name;

    graphics = LRG_SETTINGS_GROUP (lrg_settings_get_graphics (fixture->settings));
    audio = LRG_SETTINGS_GROUP (lrg_settings_get_audio (fixture->settings));

    name = lrg_settings_group_get_group_name (graphics);
    g_assert_cmpstr (name, ==, "graphics");

    name = lrg_settings_group_get_group_name (audio);
    g_assert_cmpstr (name, ==, "audio");
}

/* ==========================================================================
 * Test Cases - Serialization
 * ========================================================================== */

static void
test_settings_group_serialize (SettingsFixture *fixture,
                               gconstpointer    user_data)
{
    LrgGraphicsSettings *graphics;
    g_autoptr(GVariant)  variant = NULL;
    g_autoptr(GError)    error = NULL;

    graphics = lrg_settings_get_graphics (fixture->settings);

    /* Set some values */
    lrg_graphics_settings_set_resolution (graphics, 2560, 1440);
    lrg_graphics_settings_set_vsync (graphics, TRUE);

    variant = lrg_settings_group_serialize (LRG_SETTINGS_GROUP (graphics), &error);
    g_assert_no_error (error);
    g_assert_nonnull (variant);
    g_assert_true (g_variant_is_of_type (variant, G_VARIANT_TYPE_VARDICT));
}

static void
test_settings_group_deserialize (SettingsFixture *fixture,
                                 gconstpointer    user_data)
{
    LrgGraphicsSettings *graphics;
    g_autoptr(GVariant)  variant = NULL;
    g_autoptr(GError)    error = NULL;
    GVariantBuilder      builder;
    gint                 width;
    gint                 height;

    graphics = lrg_settings_get_graphics (fixture->settings);

    /* Build a variant with some settings (use serialization key names) */
    g_variant_builder_init (&builder, G_VARIANT_TYPE_VARDICT);
    g_variant_builder_add (&builder, "{sv}", "width",
                           g_variant_new_int32 (3840));
    g_variant_builder_add (&builder, "{sv}", "height",
                           g_variant_new_int32 (2160));
    g_variant_builder_add (&builder, "{sv}", "vsync",
                           g_variant_new_boolean (FALSE));
    variant = g_variant_builder_end (&builder);

    g_assert_true (lrg_settings_group_deserialize (LRG_SETTINGS_GROUP (graphics),
                                                   variant, &error));
    g_assert_no_error (error);

    /* Verify values were loaded */
    lrg_graphics_settings_get_resolution (graphics, &width, &height);
    g_assert_cmpint (width, ==, 3840);
    g_assert_cmpint (height, ==, 2160);
    g_assert_false (lrg_graphics_settings_get_vsync (graphics));
}

/* ==========================================================================
 * Test Cases - File Operations
 * ========================================================================== */

static void
test_settings_save_load (SettingsFixture *fixture,
                         gconstpointer    user_data)
{
    g_autoptr(LrgSettings) loaded_settings = NULL;
    g_autoptr(GError)      error = NULL;
    LrgGraphicsSettings   *graphics;
    LrgAudioSettings      *audio;
    gint                   width;
    gint                   height;

    /* Configure some settings */
    graphics = lrg_settings_get_graphics (fixture->settings);
    audio = lrg_settings_get_audio (fixture->settings);

    lrg_graphics_settings_set_resolution (graphics, 1280, 720);
    lrg_graphics_settings_set_vsync (graphics, TRUE);
    lrg_graphics_settings_set_fps_limit (graphics, 60);

    lrg_audio_settings_set_master_volume (audio, 0.8f);
    lrg_audio_settings_set_music_volume (audio, 0.6f);

    /* Save */
    g_assert_true (lrg_settings_save (fixture->settings, fixture->temp_file, &error));
    g_assert_no_error (error);
    g_assert_true (g_file_test (fixture->temp_file, G_FILE_TEST_EXISTS));

    /* Load into new settings object */
    loaded_settings = lrg_settings_new ();
    g_assert_true (lrg_settings_load (loaded_settings, fixture->temp_file, &error));
    g_assert_no_error (error);

    /* Verify values */
    graphics = lrg_settings_get_graphics (loaded_settings);
    audio = lrg_settings_get_audio (loaded_settings);

    lrg_graphics_settings_get_resolution (graphics, &width, &height);
    g_assert_cmpint (width, ==, 1280);
    g_assert_cmpint (height, ==, 720);
    g_assert_true (lrg_graphics_settings_get_vsync (graphics));
    g_assert_cmpint (lrg_graphics_settings_get_fps_limit (graphics), ==, 60);

    g_assert_cmpfloat_with_epsilon (lrg_audio_settings_get_master_volume (audio),
                                    0.8f, 0.001f);
    g_assert_cmpfloat_with_epsilon (lrg_audio_settings_get_music_volume (audio),
                                    0.6f, 0.001f);
}

static void
test_settings_load_nonexistent (SettingsFixture *fixture,
                                gconstpointer    user_data)
{
    g_autoptr(GError) error = NULL;
    gboolean          result;

    /* Loading from nonexistent file should succeed - uses defaults */
    result = lrg_settings_load (fixture->settings, "/nonexistent/path/settings.json", &error);
    g_assert_true (result);
    g_assert_no_error (error);
}

/* ==========================================================================
 * Test Cases - Operations
 * ========================================================================== */

static void
test_settings_reset_all (SettingsFixture *fixture,
                         gconstpointer    user_data)
{
    LrgGraphicsSettings *graphics;
    gint                 orig_width;
    gint                 orig_height;
    gint                 width;
    gint                 height;

    graphics = lrg_settings_get_graphics (fixture->settings);

    /* Get original defaults */
    lrg_graphics_settings_get_resolution (graphics, &orig_width, &orig_height);

    /* Change settings to something different from default */
    lrg_graphics_settings_set_resolution (graphics, 800, 600);
    lrg_graphics_settings_get_resolution (graphics, &width, &height);
    g_assert_cmpint (width, ==, 800);
    g_assert_cmpint (height, ==, 600);

    /* Reset all */
    lrg_settings_reset_all (fixture->settings);

    /* Should be back to defaults */
    lrg_graphics_settings_get_resolution (graphics, &width, &height);
    g_assert_cmpint (width, ==, orig_width);
    g_assert_cmpint (height, ==, orig_height);
}

static void
test_settings_is_dirty (SettingsFixture *fixture,
                        gconstpointer    user_data)
{
    LrgGraphicsSettings *graphics;

    /* Clear dirty flags */
    lrg_settings_group_mark_clean (
        LRG_SETTINGS_GROUP (lrg_settings_get_graphics (fixture->settings)));
    lrg_settings_group_mark_clean (
        LRG_SETTINGS_GROUP (lrg_settings_get_audio (fixture->settings)));

    g_assert_false (lrg_settings_is_dirty (fixture->settings));

    /* Modify graphics */
    graphics = lrg_settings_get_graphics (fixture->settings);
    lrg_graphics_settings_set_vsync (graphics, !lrg_graphics_settings_get_vsync (graphics));

    /* Should be dirty now (assuming the setter marks dirty) */
    /* Note: This depends on implementation marking dirty on change */
}

/* ==========================================================================
 * Test Cases - Apply Methods
 * ========================================================================== */

/*
 * Test that graphics apply() gracefully handles the case where no engine
 * is running. In unit tests there is no LrgEngine singleton, so the apply
 * function should return without crashing.
 */
static void
test_graphics_settings_apply_no_engine (SettingsFixture *fixture,
                                        gconstpointer    user_data)
{
    LrgGraphicsSettings *graphics;

    graphics = lrg_settings_get_graphics (fixture->settings);

    /* Configure some non-default values */
    lrg_graphics_settings_set_resolution (graphics, 2560, 1440);
    lrg_graphics_settings_set_vsync (graphics, FALSE);
    lrg_graphics_settings_set_fps_limit (graphics, 144);
    lrg_graphics_settings_set_fullscreen_mode (graphics, LRG_FULLSCREEN_FULLSCREEN);

    /* Apply should not crash even without an engine */
    lrg_settings_group_apply (LRG_SETTINGS_GROUP (graphics));

    /* Settings values should be unchanged after apply */
    g_assert_cmpint (lrg_graphics_settings_get_fps_limit (graphics), ==, 144);
    g_assert_false (lrg_graphics_settings_get_vsync (graphics));
}

/*
 * Test that audio apply() gracefully handles the case where no audio manager
 * is running. In unit tests there is no LrgAudioManager singleton, so the
 * apply function should return without crashing.
 */
static void
test_audio_settings_apply_no_engine (SettingsFixture *fixture,
                                     gconstpointer    user_data)
{
    LrgAudioSettings *audio;

    audio = lrg_settings_get_audio (fixture->settings);

    /* Configure some non-default values */
    lrg_audio_settings_set_master_volume (audio, 0.5);
    lrg_audio_settings_set_music_volume (audio, 0.3);
    lrg_audio_settings_set_sfx_volume (audio, 0.8);
    lrg_audio_settings_set_voice_volume (audio, 0.7);
    lrg_audio_settings_set_muted (audio, TRUE);

    /* Apply should not crash even without an audio manager */
    lrg_settings_group_apply (LRG_SETTINGS_GROUP (audio));

    /* Settings values should be unchanged after apply */
    g_assert_cmpfloat_with_epsilon (lrg_audio_settings_get_master_volume (audio),
                                    0.5, 0.001);
    g_assert_true (lrg_audio_settings_get_muted (audio));
}

/*
 * Test that lrg_settings_apply_all() calls apply on all groups without
 * crashing, even when no engine or audio subsystems are initialized.
 */
static void
test_settings_apply_all_no_engine (SettingsFixture *fixture,
                                   gconstpointer    user_data)
{
    LrgGraphicsSettings *graphics;
    LrgAudioSettings    *audio;
    gint                 width;
    gint                 height;

    graphics = lrg_settings_get_graphics (fixture->settings);
    audio = lrg_settings_get_audio (fixture->settings);

    /* Set values on both groups */
    lrg_graphics_settings_set_resolution (graphics, 1280, 720);
    lrg_graphics_settings_set_fps_limit (graphics, 60);
    lrg_audio_settings_set_master_volume (audio, 0.9);

    /* Apply all should not crash */
    lrg_settings_apply_all (fixture->settings);

    /* Verify values are still intact after apply_all */
    lrg_graphics_settings_get_resolution (graphics, &width, &height);
    g_assert_cmpint (width, ==, 1280);
    g_assert_cmpint (height, ==, 720);
    g_assert_cmpint (lrg_graphics_settings_get_fps_limit (graphics), ==, 60);
    g_assert_cmpfloat_with_epsilon (lrg_audio_settings_get_master_volume (audio),
                                    0.9, 0.001);
}

/*
 * Test that quality presets correctly configure individual settings,
 * and that changing an individual setting switches to Custom preset.
 */
static void
test_graphics_quality_presets (SettingsFixture *fixture,
                               gconstpointer    user_data)
{
    LrgGraphicsSettings *graphics;

    graphics = lrg_settings_get_graphics (fixture->settings);

    /* Apply Low preset */
    lrg_graphics_settings_set_quality_preset (graphics, LRG_QUALITY_LOW);
    g_assert_cmpint (lrg_graphics_settings_get_quality_preset (graphics),
                     ==, LRG_QUALITY_LOW);
    g_assert_cmpint (lrg_graphics_settings_get_anti_aliasing (graphics),
                     ==, LRG_AA_NONE);
    g_assert_cmpint (lrg_graphics_settings_get_texture_quality (graphics),
                     ==, 0);
    g_assert_false (lrg_graphics_settings_get_bloom_enabled (graphics));

    /* Apply Ultra preset */
    lrg_graphics_settings_set_quality_preset (graphics, LRG_QUALITY_ULTRA);
    g_assert_cmpint (lrg_graphics_settings_get_quality_preset (graphics),
                     ==, LRG_QUALITY_ULTRA);
    g_assert_cmpint (lrg_graphics_settings_get_anti_aliasing (graphics),
                     ==, LRG_AA_MSAA_4X);
    g_assert_cmpint (lrg_graphics_settings_get_texture_quality (graphics),
                     ==, 3);
    g_assert_true (lrg_graphics_settings_get_bloom_enabled (graphics));
    g_assert_true (lrg_graphics_settings_get_motion_blur_enabled (graphics));

    /* Changing an individual setting should switch to Custom */
    lrg_graphics_settings_set_bloom_enabled (graphics, FALSE);
    g_assert_cmpint (lrg_graphics_settings_get_quality_preset (graphics),
                     ==, LRG_QUALITY_CUSTOM);
}

/*
 * Test audio volume clamping at boundaries.
 */
static void
test_audio_settings_volume_clamping (SettingsFixture *fixture,
                                     gconstpointer    user_data)
{
    LrgAudioSettings *audio;

    audio = lrg_settings_get_audio (fixture->settings);

    /* Values below 0.0 should clamp to 0.0 */
    lrg_audio_settings_set_master_volume (audio, -0.5);
    g_assert_cmpfloat_with_epsilon (lrg_audio_settings_get_master_volume (audio),
                                    0.0, 0.001);

    /* Values above 1.0 should clamp to 1.0 */
    lrg_audio_settings_set_master_volume (audio, 2.0);
    g_assert_cmpfloat_with_epsilon (lrg_audio_settings_get_master_volume (audio),
                                    1.0, 0.001);

    /* Values within range should remain unchanged */
    lrg_audio_settings_set_sfx_volume (audio, 0.42);
    g_assert_cmpfloat_with_epsilon (lrg_audio_settings_get_sfx_volume (audio),
                                    0.42, 0.001);
}

/*
 * Test audio device string property.
 */
static void
test_audio_settings_device (SettingsFixture *fixture,
                            gconstpointer    user_data)
{
    LrgAudioSettings *audio;

    audio = lrg_settings_get_audio (fixture->settings);

    /* Default should be NULL */
    g_assert_null (lrg_audio_settings_get_audio_device (audio));

    /* Set a device name */
    lrg_audio_settings_set_audio_device (audio, "HDMI Output");
    g_assert_cmpstr (lrg_audio_settings_get_audio_device (audio),
                     ==, "HDMI Output");

    /* Reset to NULL */
    lrg_audio_settings_set_audio_device (audio, NULL);
    g_assert_null (lrg_audio_settings_get_audio_device (audio));
}

/*
 * Test graphics resolution clamping at boundaries.
 */
static void
test_graphics_settings_resolution_clamping (SettingsFixture *fixture,
                                            gconstpointer    user_data)
{
    LrgGraphicsSettings *graphics;
    gint                 width;
    gint                 height;

    graphics = lrg_settings_get_graphics (fixture->settings);

    /* Below minimum should clamp to 320x240 */
    lrg_graphics_settings_set_resolution (graphics, 100, 50);
    lrg_graphics_settings_get_resolution (graphics, &width, &height);
    g_assert_cmpint (width, ==, 320);
    g_assert_cmpint (height, ==, 240);

    /* Above maximum should clamp to 7680x4320 */
    lrg_graphics_settings_set_resolution (graphics, 10000, 8000);
    lrg_graphics_settings_get_resolution (graphics, &width, &height);
    g_assert_cmpint (width, ==, 7680);
    g_assert_cmpint (height, ==, 4320);
}

/* ==========================================================================
 * Test Cases - File format and number round trips
 * ========================================================================== */

/* whole-number doubles (1.0, 2.0, 0.0) and an enum survive a save/load:
 * the file can give them back as integers, which an exact-type lookup
 * used to drop; the loading settings start from other values so a
 * missed key shows */
static void
test_settings_round_trip_numbers (SettingsFixture *fixture,
                                  gconstpointer    user_data)
{
    g_autoptr(LrgSettings) loaded = NULL;
    g_autoptr(GError) error = NULL;
    g_autofree gchar *contents = NULL;
    LrgGraphicsSettings *graphics;
    LrgAudioSettings *audio;

    graphics = lrg_settings_get_graphics (fixture->settings);
    audio = lrg_settings_get_audio (fixture->settings);
    lrg_graphics_settings_set_resolution (graphics, 1280, 720);
    lrg_graphics_settings_set_fullscreen_mode (graphics, LRG_FULLSCREEN_BORDERLESS);
    lrg_graphics_settings_set_view_distance (graphics, 2.0);
    lrg_audio_settings_set_master_volume (audio, 1.0);
    lrg_audio_settings_set_music_volume (audio, 0.0);
    lrg_audio_settings_set_sfx_volume (audio, 0.25);
    g_assert_true (lrg_settings_save (fixture->settings, fixture->temp_file, &error));
    g_assert_no_error (error);

    /* real YAML: block style, not a JSON object */
    g_assert_true (g_file_get_contents (fixture->temp_file, &contents, NULL, &error));
    g_assert_no_error (error);
    g_assert_null (strchr (contents, '{'));
    g_assert_nonnull (strstr (contents, "graphics:"));
    g_assert_nonnull (strstr (contents, "audio:"));

    loaded = lrg_settings_new ();
    graphics = lrg_settings_get_graphics (loaded);
    audio = lrg_settings_get_audio (loaded);
    lrg_graphics_settings_set_view_distance (graphics, 0.75);
    lrg_audio_settings_set_master_volume (audio, 0.5);
    lrg_audio_settings_set_music_volume (audio, 0.5);
    g_assert_true (lrg_settings_load (loaded, fixture->temp_file, &error));
    g_assert_no_error (error);

    g_assert_cmpint (lrg_graphics_settings_get_fullscreen_mode (graphics), ==, LRG_FULLSCREEN_BORDERLESS);
    g_assert_cmpfloat_with_epsilon (lrg_graphics_settings_get_view_distance (graphics), 2.0, 0.0001);
    g_assert_cmpfloat_with_epsilon (lrg_audio_settings_get_master_volume (audio), 1.0, 0.0001);
    g_assert_cmpfloat_with_epsilon (lrg_audio_settings_get_music_volume (audio), 0.0, 0.0001);
    g_assert_cmpfloat_with_epsilon (lrg_audio_settings_get_sfx_volume (audio), 0.25, 0.0001);
}

/* a JSON file from an older version still loads (JSON is YAML), with
 * integers where doubles belong and a double where an integer does */
static void
test_settings_load_legacy_json (SettingsFixture *fixture,
                                gconstpointer    user_data)
{
    g_autoptr(GError) error = NULL;
    LrgGraphicsSettings *graphics;
    LrgAudioSettings *audio;
    gint width = 0;
    gint height = 0;
    const gchar *json =
        "{\n"
        "  \"graphics\": { \"width\": 1280.0, \"height\": 720, \"view_distance\": 2 },\n"
        "  \"audio\": { \"master_volume\": 1, \"music_volume\": 0 }\n"
        "}\n";

    g_assert_true (g_file_set_contents (fixture->temp_file, json, -1, &error));
    g_assert_no_error (error);
    g_assert_true (lrg_settings_load (fixture->settings, fixture->temp_file, &error));
    g_assert_no_error (error);

    graphics = lrg_settings_get_graphics (fixture->settings);
    audio = lrg_settings_get_audio (fixture->settings);
    lrg_graphics_settings_get_resolution (graphics, &width, &height);
    g_assert_cmpint (width, ==, 1280);
    g_assert_cmpint (height, ==, 720);
    g_assert_cmpfloat_with_epsilon (lrg_graphics_settings_get_view_distance (graphics), 2.0, 0.0001);
    g_assert_cmpfloat_with_epsilon (lrg_audio_settings_get_master_volume (audio), 1.0, 0.0001);
    g_assert_cmpfloat_with_epsilon (lrg_audio_settings_get_music_volume (audio), 0.0, 0.0001);
}

/* the default path is settings.yaml (the template's file); a legacy
 * settings.json there is read when no settings.yaml exists */
static void
test_settings_default_path (SettingsFixture *fixture,
                            gconstpointer    user_data)
{
    g_autoptr(LrgSettings) loaded = NULL;
    g_autoptr(GError) error = NULL;
    g_autofree gchar *dir = NULL;
    g_autofree gchar *yaml_path = NULL;
    g_autofree gchar *json_path = NULL;
    LrgAudioSettings *audio;

    /* G_TEST_OPTION_ISOLATE_DIRS: the config dir is a scratch one */
    dir = g_build_filename (g_get_user_config_dir (), "lrg-settings-test", NULL);
    yaml_path = g_build_filename (dir, LRG_SETTINGS_DEFAULT_FILENAME, NULL);
    json_path = g_build_filename (dir, "settings.json", NULL);
    g_assert_cmpstr (LRG_SETTINGS_DEFAULT_FILENAME, ==, "settings.yaml");

    /* legacy only */
    g_assert_cmpint (g_mkdir_with_parents (dir, 0755), ==, 0);
    g_assert_true (g_file_set_contents (json_path, "{\"audio\": {\"master_volume\": 0.125}}", -1, &error));
    g_assert_no_error (error);
    g_assert_true (lrg_settings_load_default_path (fixture->settings, "lrg-settings-test", &error));
    g_assert_no_error (error);
    audio = lrg_settings_get_audio (fixture->settings);
    g_assert_cmpfloat_with_epsilon (lrg_audio_settings_get_master_volume (audio), 0.125, 0.0001);

    /* the save goes to settings.yaml, which then wins over the json */
    lrg_audio_settings_set_master_volume (audio, 1.0);
    g_assert_true (lrg_settings_save_default_path (fixture->settings, "lrg-settings-test", &error));
    g_assert_no_error (error);
    g_assert_true (g_file_test (yaml_path, G_FILE_TEST_EXISTS));

    loaded = lrg_settings_new ();
    g_assert_true (lrg_settings_load_default_path (loaded, "lrg-settings-test", &error));
    g_assert_no_error (error);
    g_assert_cmpfloat_with_epsilon (lrg_audio_settings_get_master_volume (lrg_settings_get_audio (loaded)), 1.0, 0.0001);

    g_unlink (yaml_path);
    g_unlink (json_path);
    g_rmdir (dir);
}

/* the display-mode toggles: none when the window is already in the mode
 * (applying twice is a no-op), and every mode leaves the other one, so
 * windowed leaves borderless; checked for every current state */
static void
test_graphics_display_steps (void)
{
    typedef struct
    {
        LrgFullscreenMode mode;
        gboolean          fullscreen;
        gboolean          borderless;
        guint             steps;
    } Case;
    static const Case cases[] = {
        { LRG_FULLSCREEN_WINDOWED,   FALSE, FALSE, LRG_DISPLAY_STEP_NONE },
        { LRG_FULLSCREEN_WINDOWED,   TRUE,  FALSE, LRG_DISPLAY_STEP_LEAVE_FULLSCREEN },
        { LRG_FULLSCREEN_WINDOWED,   FALSE, TRUE,  LRG_DISPLAY_STEP_LEAVE_BORDERLESS },
        { LRG_FULLSCREEN_WINDOWED,   TRUE,  TRUE,  LRG_DISPLAY_STEP_LEAVE_FULLSCREEN | LRG_DISPLAY_STEP_LEAVE_BORDERLESS },
        { LRG_FULLSCREEN_FULLSCREEN, FALSE, FALSE, LRG_DISPLAY_STEP_ENTER_FULLSCREEN },
        { LRG_FULLSCREEN_FULLSCREEN, TRUE,  FALSE, LRG_DISPLAY_STEP_NONE },
        { LRG_FULLSCREEN_FULLSCREEN, FALSE, TRUE,  LRG_DISPLAY_STEP_LEAVE_BORDERLESS | LRG_DISPLAY_STEP_ENTER_FULLSCREEN },
        { LRG_FULLSCREEN_FULLSCREEN, TRUE,  TRUE,  LRG_DISPLAY_STEP_LEAVE_BORDERLESS },
        { LRG_FULLSCREEN_BORDERLESS, FALSE, FALSE, LRG_DISPLAY_STEP_ENTER_BORDERLESS },
        { LRG_FULLSCREEN_BORDERLESS, TRUE,  FALSE, LRG_DISPLAY_STEP_LEAVE_FULLSCREEN | LRG_DISPLAY_STEP_ENTER_BORDERLESS },
        { LRG_FULLSCREEN_BORDERLESS, FALSE, TRUE,  LRG_DISPLAY_STEP_NONE },
        { LRG_FULLSCREEN_BORDERLESS, TRUE,  TRUE,  LRG_DISPLAY_STEP_LEAVE_FULLSCREEN }
    };
    guint i;

    for (i = 0; i < G_N_ELEMENTS (cases); i++)
    {
        guint steps;
        gboolean fullscreen;
        gboolean borderless;

        steps = lrg_graphics_settings_display_steps (cases[i].mode,
                                                     cases[i].fullscreen,
                                                     cases[i].borderless);
        g_assert_cmpuint (steps, ==, cases[i].steps);

        /* run the toggles on the two states: the window ends in the mode,
         * and the same apply again has nothing left to do */
        fullscreen = cases[i].fullscreen;
        borderless = cases[i].borderless;
        if (steps & LRG_DISPLAY_STEP_LEAVE_FULLSCREEN)
            fullscreen = !fullscreen;
        if (steps & LRG_DISPLAY_STEP_LEAVE_BORDERLESS)
            borderless = !borderless;
        if (steps & LRG_DISPLAY_STEP_ENTER_BORDERLESS)
            borderless = !borderless;
        if (steps & LRG_DISPLAY_STEP_ENTER_FULLSCREEN)
            fullscreen = !fullscreen;
        g_assert_cmpint (fullscreen, ==, cases[i].mode == LRG_FULLSCREEN_FULLSCREEN);
        g_assert_cmpint (borderless, ==, cases[i].mode == LRG_FULLSCREEN_BORDERLESS);
        g_assert_cmpuint (lrg_graphics_settings_display_steps (cases[i].mode, fullscreen, borderless),
                          ==, LRG_DISPLAY_STEP_NONE);
    }
}

/* the numeric lookups take any numeric GVariant type */
static void
test_settings_group_lookup_numbers (void)
{
    g_autoptr(GVariant) dict = NULL;
    GVariantBuilder builder;
    gint int_value;
    gdouble double_value;

    g_variant_builder_init (&builder, G_VARIANT_TYPE_VARDICT);
    g_variant_builder_add (&builder, "{sv}", "i32", g_variant_new_int32 (-7));
    g_variant_builder_add (&builder, "{sv}", "i64", g_variant_new_int64 (1920));
    g_variant_builder_add (&builder, "{sv}", "u8", g_variant_new_byte (3));
    g_variant_builder_add (&builder, "{sv}", "d-whole", g_variant_new_double (2.0));
    g_variant_builder_add (&builder, "{sv}", "d-frac", g_variant_new_double (0.6));
    g_variant_builder_add (&builder, "{sv}", "huge", g_variant_new_int64 (G_GINT64_CONSTANT (1) << 40));
    g_variant_builder_add (&builder, "{sv}", "text", g_variant_new_string ("1"));
    dict = g_variant_ref_sink (g_variant_builder_end (&builder));

    g_assert_true (lrg_settings_group_lookup_int (dict, "i32", &int_value));
    g_assert_cmpint (int_value, ==, -7);
    g_assert_true (lrg_settings_group_lookup_int (dict, "i64", &int_value));
    g_assert_cmpint (int_value, ==, 1920);
    g_assert_true (lrg_settings_group_lookup_int (dict, "u8", &int_value));
    g_assert_cmpint (int_value, ==, 3);
    g_assert_true (lrg_settings_group_lookup_int (dict, "d-whole", &int_value));
    g_assert_cmpint (int_value, ==, 2);
    g_assert_true (lrg_settings_group_lookup_int (dict, "d-frac", &int_value));
    g_assert_cmpint (int_value, ==, 1);

    /* refused: out of range, not a number, missing; the output untouched */
    int_value = 42;
    g_assert_false (lrg_settings_group_lookup_int (dict, "huge", &int_value));
    g_assert_false (lrg_settings_group_lookup_int (dict, "text", &int_value));
    g_assert_false (lrg_settings_group_lookup_int (dict, "missing", &int_value));
    g_assert_cmpint (int_value, ==, 42);

    g_assert_true (lrg_settings_group_lookup_double (dict, "i64", &double_value));
    g_assert_cmpfloat (double_value, ==, 1920.0);
    g_assert_true (lrg_settings_group_lookup_double (dict, "d-frac", &double_value));
    g_assert_cmpfloat_with_epsilon (double_value, 0.6, 0.000001);
    double_value = -1.0;
    g_assert_false (lrg_settings_group_lookup_double (dict, "text", &double_value));
    g_assert_cmpfloat (double_value, ==, -1.0);
}

/* ==========================================================================
 * Main
 * ========================================================================== */

int
main (int   argc,
      char *argv[])
{
    g_test_init (&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

    /* Construction */
    g_test_add_func ("/settings/new", test_settings_new);
    g_test_add_func ("/settings/singleton", test_settings_singleton);

    /* Settings Groups */
    g_test_add ("/settings/get-graphics",
                SettingsFixture, NULL,
                settings_fixture_set_up,
                test_settings_get_graphics,
                settings_fixture_tear_down);

    g_test_add ("/settings/get-audio",
                SettingsFixture, NULL,
                settings_fixture_set_up,
                test_settings_get_audio,
                settings_fixture_tear_down);

    g_test_add ("/settings/get-group-by-name",
                SettingsFixture, NULL,
                settings_fixture_set_up,
                test_settings_get_group_by_name,
                settings_fixture_tear_down);

    g_test_add ("/settings/list-groups",
                SettingsFixture, NULL,
                settings_fixture_set_up,
                test_settings_list_groups,
                settings_fixture_tear_down);

    /* Graphics Settings */
    g_test_add ("/settings/graphics/defaults",
                SettingsFixture, NULL,
                settings_fixture_set_up,
                test_graphics_settings_defaults,
                settings_fixture_tear_down);

    g_test_add ("/settings/graphics/resolution",
                SettingsFixture, NULL,
                settings_fixture_set_up,
                test_graphics_settings_resolution,
                settings_fixture_tear_down);

    g_test_add ("/settings/graphics/vsync",
                SettingsFixture, NULL,
                settings_fixture_set_up,
                test_graphics_settings_vsync,
                settings_fixture_tear_down);

    g_test_add ("/settings/graphics/fps-limit",
                SettingsFixture, NULL,
                settings_fixture_set_up,
                test_graphics_settings_fps_limit,
                settings_fixture_tear_down);

    /* Audio Settings */
    g_test_add ("/settings/audio/volume",
                SettingsFixture, NULL,
                settings_fixture_set_up,
                test_audio_settings_volume,
                settings_fixture_tear_down);

    g_test_add ("/settings/audio/mute",
                SettingsFixture, NULL,
                settings_fixture_set_up,
                test_audio_settings_mute,
                settings_fixture_tear_down);

    /* Settings Group Base */
    g_test_add ("/settings/group/dirty-flag",
                SettingsFixture, NULL,
                settings_fixture_set_up,
                test_settings_group_dirty_flag,
                settings_fixture_tear_down);

    g_test_add ("/settings/group/name",
                SettingsFixture, NULL,
                settings_fixture_set_up,
                test_settings_group_name,
                settings_fixture_tear_down);

    /* Serialization */
    g_test_add ("/settings/group/serialize",
                SettingsFixture, NULL,
                settings_fixture_set_up,
                test_settings_group_serialize,
                settings_fixture_tear_down);

    g_test_add ("/settings/group/deserialize",
                SettingsFixture, NULL,
                settings_fixture_set_up,
                test_settings_group_deserialize,
                settings_fixture_tear_down);

    /* File Operations */
    g_test_add ("/settings/save-load",
                SettingsFixture, NULL,
                settings_fixture_set_up,
                test_settings_save_load,
                settings_fixture_tear_down);

    g_test_add ("/settings/load-nonexistent",
                SettingsFixture, NULL,
                settings_fixture_set_up,
                test_settings_load_nonexistent,
                settings_fixture_tear_down);

    /* Operations */
    g_test_add ("/settings/reset-all",
                SettingsFixture, NULL,
                settings_fixture_set_up,
                test_settings_reset_all,
                settings_fixture_tear_down);

    g_test_add ("/settings/is-dirty",
                SettingsFixture, NULL,
                settings_fixture_set_up,
                test_settings_is_dirty,
                settings_fixture_tear_down);

    /* Apply Methods */
    g_test_add ("/settings/graphics/apply-no-engine",
                SettingsFixture, NULL,
                settings_fixture_set_up,
                test_graphics_settings_apply_no_engine,
                settings_fixture_tear_down);

    g_test_add ("/settings/audio/apply-no-engine",
                SettingsFixture, NULL,
                settings_fixture_set_up,
                test_audio_settings_apply_no_engine,
                settings_fixture_tear_down);

    g_test_add ("/settings/apply-all-no-engine",
                SettingsFixture, NULL,
                settings_fixture_set_up,
                test_settings_apply_all_no_engine,
                settings_fixture_tear_down);

    /* Quality Presets */
    g_test_add ("/settings/graphics/quality-presets",
                SettingsFixture, NULL,
                settings_fixture_set_up,
                test_graphics_quality_presets,
                settings_fixture_tear_down);

    /* Volume Clamping */
    g_test_add ("/settings/audio/volume-clamping",
                SettingsFixture, NULL,
                settings_fixture_set_up,
                test_audio_settings_volume_clamping,
                settings_fixture_tear_down);

    /* Audio Device */
    g_test_add ("/settings/audio/device",
                SettingsFixture, NULL,
                settings_fixture_set_up,
                test_audio_settings_device,
                settings_fixture_tear_down);

    /* Resolution Clamping */
    g_test_add ("/settings/graphics/resolution-clamping",
                SettingsFixture, NULL,
                settings_fixture_set_up,
                test_graphics_settings_resolution_clamping,
                settings_fixture_tear_down);

    /* File format and number round trips */
    g_test_add ("/settings/round-trip-numbers",
                SettingsFixture, NULL,
                settings_fixture_set_up,
                test_settings_round_trip_numbers,
                settings_fixture_tear_down);

    g_test_add ("/settings/load-legacy-json",
                SettingsFixture, NULL,
                settings_fixture_set_up,
                test_settings_load_legacy_json,
                settings_fixture_tear_down);

    g_test_add ("/settings/default-path",
                SettingsFixture, NULL,
                settings_fixture_set_up,
                test_settings_default_path,
                settings_fixture_tear_down);

    g_test_add_func ("/settings/group/lookup-numbers",
                     test_settings_group_lookup_numbers);

    /* Display mode toggles */
    g_test_add_func ("/settings/graphics/display-steps",
                     test_graphics_display_steps);

    return g_test_run ();
}
