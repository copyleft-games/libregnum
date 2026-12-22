/* test-steam-input-manifest.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Unit tests for LrgSteamInputManifest (Steam Input In-Game Actions made
 * from input maps) and LrgSteamInputSource (Steam actions reported as the
 * maps' own bindings).  Neither needs Steam: the manifest is text, and the
 * source takes action states by hand.
 */

#include <glib.h>
#include <glib/gstdio.h>
#include <libregnum.h>

/* ==========================================================================
 * Fixtures
 * ========================================================================== */

/* adds @action with one @binding (consumed) to @map */
static void
add_action (LrgInputMap     *map,
            const gchar     *name,
            LrgInputBinding *binding)
{
    g_autoptr(LrgInputAction) action = NULL;

    action = lrg_input_map_get_action (map, name) != NULL
             ? g_object_ref (lrg_input_map_get_action (map, name))
             : lrg_input_action_new (name);
    lrg_input_action_add_binding (action, binding);
    lrg_input_binding_free (binding);
    if (!lrg_input_map_has_action (map, name))
        lrg_input_map_add_action (map, action);
}

/*
 * game_map:
 *
 * jump (A, Space), pause (Menu), quick-save (View), dodge (LB, mouse
 * right), map (d-pad up), fire (RT fully pulled), crouch (left stick
 * click), throttle (the right trigger's analog axis), move-up (left stick
 * up).
 */
static LrgInputMap *
game_map (void)
{
    LrgInputMap *map;

    map = lrg_input_map_new ();
    add_action (map, "jump", lrg_input_binding_new_gamepad_button (0, GRL_GAMEPAD_BUTTON_RIGHT_FACE_DOWN));
    add_action (map, "jump", lrg_input_binding_new_keyboard (GRL_KEY_SPACE, LRG_INPUT_MODIFIER_NONE));
    add_action (map, "pause", lrg_input_binding_new_gamepad_button (0, GRL_GAMEPAD_BUTTON_MIDDLE_RIGHT));
    add_action (map, "quick-save", lrg_input_binding_new_gamepad_button (0, GRL_GAMEPAD_BUTTON_MIDDLE_LEFT));
    add_action (map, "dodge", lrg_input_binding_new_gamepad_button (0, GRL_GAMEPAD_BUTTON_LEFT_TRIGGER_1));
    add_action (map, "dodge", lrg_input_binding_new_mouse_button (GRL_MOUSE_BUTTON_RIGHT, LRG_INPUT_MODIFIER_NONE));
    add_action (map, "map", lrg_input_binding_new_gamepad_button (0, GRL_GAMEPAD_BUTTON_LEFT_FACE_UP));
    add_action (map, "fire", lrg_input_binding_new_gamepad_button (0, GRL_GAMEPAD_BUTTON_RIGHT_TRIGGER_2));
    add_action (map, "crouch", lrg_input_binding_new_gamepad_button (0, GRL_GAMEPAD_BUTTON_LEFT_THUMB));
    add_action (map, "throttle", lrg_input_binding_new_gamepad_axis (0, GRL_GAMEPAD_AXIS_RIGHT_TRIGGER, 0.1f, TRUE));
    add_action (map, "move-up", lrg_input_binding_new_gamepad_axis (0, GRL_GAMEPAD_AXIS_LEFT_Y, 0.5f, FALSE));

    return map;
}

/* the manifest of game_map () as set "in-game", with a "look" stick */
static LrgSteamInputManifest *
game_manifest (LrgInputMap *map)
{
    LrgSteamInputManifest *manifest;
    g_autoptr(GError) error = NULL;

    manifest = lrg_steam_input_manifest_new ("Test Game");
    lrg_steam_input_manifest_set_timestamp (manifest, 1700000000);
    g_assert_true (lrg_steam_input_manifest_add_action_set (manifest, "in-game", NULL, map, &error));
    g_assert_no_error (error);
    g_assert_true (lrg_steam_input_manifest_add_stick_action (manifest, "in-game", "look", "Look Around",
                                                              LRG_CONTROLLER_CONTROL_RIGHT_STICK,
                                                              LRG_STEAM_INPUT_STICK_MODE_ABSOLUTE_MOUSE, &error));
    g_assert_no_error (error);

    return manifest;
}

/* whether @text contains @needle */
static void
assert_has (const gchar *text,
            const gchar *needle)
{
    if (strstr (text, needle) == NULL)
        g_error ("expected to find:\n%s\nin:\n%s", needle, text);
}

static void
assert_lacks (const gchar *text,
              const gchar *needle)
{
    if (strstr (text, needle) != NULL)
        g_error ("did not expect to find:\n%s\nin:\n%s", needle, text);
}

/* ==========================================================================
 * The manifest
 * ========================================================================== */

/* the whole file for a small map, without configurations */
static void
test_manifest_exact (void)
{
    g_autoptr(LrgInputMap) map = lrg_input_map_new ();
    g_autoptr(LrgSteamInputManifest) manifest = NULL;
    g_autofree gchar *text = NULL;
    const gchar *expected =
        "\"Action Manifest\"\n"
        "{\n"
        "\t\"configurations\"\n"
        "\t{\n"
        "\t}\n"
        "\t\"actions\"\n"
        "\t{\n"
        "\t\t\"menu\"\n"
        "\t\t{\n"
        "\t\t\t\"title\"\t\t\"#Set_menu\"\n"
        "\t\t\t\"legacy_set\"\t\t\"0\"\n"
        "\t\t\t\"StickPadGyro\"\n"
        "\t\t\t{\n"
        "\t\t\t\t\"move\"\n"
        "\t\t\t\t{\n"
        "\t\t\t\t\t\"title\"\t\t\"#Action_menu_move\"\n"
        "\t\t\t\t\t\"input_mode\"\t\t\"joystick_move\"\n"
        "\t\t\t\t}\n"
        "\t\t\t}\n"
        "\t\t\t\"AnalogTrigger\"\n"
        "\t\t\t{\n"
        "\t\t\t\t\"zoom\"\t\t\"#Action_menu_zoom\"\n"
        "\t\t\t}\n"
        "\t\t\t\"Button\"\n"
        "\t\t\t{\n"
        "\t\t\t\t\"back\"\t\t\"#Action_menu_back\"\n"
        "\t\t\t\t\"select_item\"\t\t\"#Action_menu_select_item\"\n"
        "\t\t\t}\n"
        "\t\t}\n"
        "\t}\n"
        "\t\"localization\"\n"
        "\t{\n"
        "\t\t\"english\"\n"
        "\t\t{\n"
        "\t\t\t\"title\"\t\t\"Menus\"\n"
        "\t\t\t\"description\"\t\t\"Say \\\"hi\\\" \\\\ bye\"\n"
        "\t\t\t\"Set_menu\"\t\t\"Main Menu\"\n"
        "\t\t\t\"Action_menu_back\"\t\t\"Back\"\n"
        "\t\t\t\"Action_menu_select_item\"\t\t\"Select Item\"\n"
        "\t\t\t\"Action_menu_zoom\"\t\t\"Zoom\"\n"
        "\t\t\t\"Action_menu_move\"\t\t\"Move\"\n"
        "\t\t}\n"
        "\t}\n"
        "}\n";

    add_action (map, "select-item", lrg_input_binding_new_gamepad_button (0, GRL_GAMEPAD_BUTTON_RIGHT_FACE_DOWN));
    add_action (map, "back", lrg_input_binding_new_keyboard (GRL_KEY_ESCAPE, LRG_INPUT_MODIFIER_NONE));
    add_action (map, "zoom", lrg_input_binding_new_gamepad_axis (0, GRL_GAMEPAD_AXIS_LEFT_TRIGGER, 0.1f, TRUE));

    manifest = lrg_steam_input_manifest_new ("Menus");
    lrg_steam_input_manifest_set_description (manifest, "Say \"hi\" \\ bye");
    lrg_steam_input_manifest_set_generate_defaults (manifest, FALSE);
    g_assert_false (lrg_steam_input_manifest_get_generate_defaults (manifest));
    g_assert_true (lrg_steam_input_manifest_add_action_set (manifest, "menu", "Main Menu", map, NULL));
    g_assert_true (lrg_steam_input_manifest_add_stick_action (manifest, "menu", "move", NULL,
                                                              LRG_CONTROLLER_CONTROL_LEFT_STICK,
                                                              LRG_STEAM_INPUT_STICK_MODE_JOYSTICK_MOVE, NULL));

    text = lrg_steam_input_manifest_to_string (manifest);
    g_assert_cmpstr (text, ==, expected);
}

static void
test_manifest_model (void)
{
    g_autoptr(LrgInputMap) map = game_map ();
    g_autoptr(LrgSteamInputManifest) manifest = game_manifest (map);
    g_auto(GStrv) sets = NULL;
    g_auto(GStrv) actions = NULL;
    g_autofree gchar *text = NULL;

    /* chunk 1: sets and actions, sorted, with kinds */
    sets = lrg_steam_input_manifest_get_set_names (manifest);
    g_assert_cmpuint (g_strv_length (sets), ==, 1);
    g_assert_cmpstr (sets[0], ==, "in-game");
    actions = lrg_steam_input_manifest_get_action_names (manifest, "in-game");
    g_assert_cmpuint (g_strv_length (actions), ==, 10);
    g_assert_cmpstr (actions[0], ==, "crouch");
    g_assert_null (lrg_steam_input_manifest_get_action_names (manifest, "nope"));
    g_assert_cmpint (lrg_steam_input_manifest_get_action_kind (manifest, "in-game", "jump"), ==,
                     LRG_STEAM_INPUT_ACTION_KIND_BUTTON);
    g_assert_cmpint (lrg_steam_input_manifest_get_action_kind (manifest, "in-game", "throttle"), ==,
                     LRG_STEAM_INPUT_ACTION_KIND_ANALOG_TRIGGER);
    g_assert_cmpint (lrg_steam_input_manifest_get_action_kind (manifest, "in-game", "look"), ==,
                     LRG_STEAM_INPUT_ACTION_KIND_STICK);
    g_assert_cmpint (lrg_steam_input_manifest_get_action_kind (manifest, "in-game", "nope"), ==,
                     LRG_STEAM_INPUT_ACTION_KIND_NONE);
    g_assert_cmpint (lrg_steam_input_manifest_get_action_kind (manifest, "nope", "jump"), ==,
                     LRG_STEAM_INPUT_ACTION_KIND_NONE);
    g_assert_cmpint (lrg_steam_input_manifest_get_stick (manifest, "in-game", "look"), ==,
                     LRG_CONTROLLER_CONTROL_RIGHT_STICK);
    g_assert_cmpint (lrg_steam_input_manifest_get_stick (manifest, "in-game", "jump"), ==,
                     LRG_CONTROLLER_CONTROL_UNKNOWN);
    g_assert_cmpint (lrg_steam_input_manifest_get_stick_mode (manifest, "in-game", "look"), ==,
                     LRG_STEAM_INPUT_STICK_MODE_ABSOLUTE_MOUSE);
    g_assert_cmpint (lrg_steam_input_manifest_get_stick_mode (manifest, "in-game", "jump"), ==,
                     LRG_STEAM_INPUT_STICK_MODE_JOYSTICK_MOVE);
    g_assert_true (lrg_steam_input_manifest_get_map (manifest, "in-game") == map);
    g_assert_null (lrg_steam_input_manifest_get_map (manifest, "nope"));

    /* chunk 2: Steam names: letters, digits, underscores */
    g_assert_cmpstr (lrg_steam_input_manifest_get_steam_name (manifest, "in-game", NULL), ==, "in_game");
    g_assert_cmpstr (lrg_steam_input_manifest_get_steam_name (manifest, "in-game", "quick-save"), ==, "quick_save");
    g_assert_cmpstr (lrg_steam_input_manifest_get_steam_name (manifest, "in-game", "look"), ==, "look");
    g_assert_null (lrg_steam_input_manifest_get_steam_name (manifest, "in-game", "nope"));
    g_assert_null (lrg_steam_input_manifest_get_steam_name (manifest, "nope", NULL));

    /* chunk 3: titles, given and made */
    g_assert_true (lrg_steam_input_manifest_set_title (manifest, "in-game", "jump", "Leap"));
    g_assert_true (lrg_steam_input_manifest_set_title (manifest, "in-game", NULL, "On Foot"));
    g_assert_false (lrg_steam_input_manifest_set_title (manifest, "in-game", "nope", "X"));
    g_assert_false (lrg_steam_input_manifest_set_title (manifest, "nope", NULL, "X"));
    text = lrg_steam_input_manifest_to_string (manifest);
    assert_has (text, "\"Action_in_game_jump\"\t\t\"Leap\"");
    assert_has (text, "\"Set_in_game\"\t\t\"On Foot\"");
    assert_has (text, "\"Action_in_game_quick_save\"\t\t\"Quick Save\"");
    assert_has (text, "\"Action_in_game_look\"\t\t\"Look Around\"");
    assert_has (text, "\"input_mode\"\t\t\"absolute_mouse\"");

    /* an action added to the map later is written too */
    add_action (map, "reload", lrg_input_binding_new_gamepad_button (0, GRL_GAMEPAD_BUTTON_RIGHT_FACE_LEFT));
    g_clear_pointer (&text, g_free);
    text = lrg_steam_input_manifest_to_string (manifest);
    assert_has (text, "\"reload\"\t\t\"#Action_in_game_reload\"");
}

static void
test_manifest_errors (void)
{
    g_autoptr(LrgInputMap) map = game_map ();
    g_autoptr(LrgInputMap) clash = lrg_input_map_new ();
    g_autoptr(LrgSteamInputManifest) manifest = lrg_steam_input_manifest_new (NULL);
    g_autoptr(GError) error = NULL;

    g_assert_true (lrg_steam_input_manifest_add_action_set (manifest, "in-game", NULL, map, NULL));

    /* a set name taken, also once made safe; an empty one */
    g_assert_false (lrg_steam_input_manifest_add_action_set (manifest, "in_game", NULL, map, &error));
    g_assert_error (error, LRG_STEAM_INPUT_MANIFEST_ERROR, LRG_STEAM_INPUT_MANIFEST_ERROR_DUPLICATE);
    g_clear_error (&error);
    g_assert_false (lrg_steam_input_manifest_add_action_set (manifest, "", NULL, map, &error));
    g_assert_error (error, LRG_STEAM_INPUT_MANIFEST_ERROR, LRG_STEAM_INPUT_MANIFEST_ERROR_INVALID);
    g_clear_error (&error);

    /* two actions of one map that clash once made safe */
    add_action (clash, "a-b", lrg_input_binding_new_keyboard (GRL_KEY_A, LRG_INPUT_MODIFIER_NONE));
    add_action (clash, "a_b", lrg_input_binding_new_keyboard (GRL_KEY_B, LRG_INPUT_MODIFIER_NONE));
    g_assert_false (lrg_steam_input_manifest_add_action_set (manifest, "other", NULL, clash, &error));
    g_assert_error (error, LRG_STEAM_INPUT_MANIFEST_ERROR, LRG_STEAM_INPUT_MANIFEST_ERROR_DUPLICATE);
    g_clear_error (&error);

    /* stick actions: unknown set, no name, not a stick, a taken name */
    g_assert_false (lrg_steam_input_manifest_add_stick_action (manifest, "nope", "look", NULL,
                                                               LRG_CONTROLLER_CONTROL_RIGHT_STICK,
                                                               LRG_STEAM_INPUT_STICK_MODE_JOYSTICK_MOVE, &error));
    g_assert_error (error, LRG_STEAM_INPUT_MANIFEST_ERROR, LRG_STEAM_INPUT_MANIFEST_ERROR_INVALID);
    g_clear_error (&error);
    g_assert_false (lrg_steam_input_manifest_add_stick_action (manifest, "in-game", "", NULL,
                                                               LRG_CONTROLLER_CONTROL_RIGHT_STICK,
                                                               LRG_STEAM_INPUT_STICK_MODE_JOYSTICK_MOVE, &error));
    g_assert_error (error, LRG_STEAM_INPUT_MANIFEST_ERROR, LRG_STEAM_INPUT_MANIFEST_ERROR_INVALID);
    g_clear_error (&error);
    g_assert_false (lrg_steam_input_manifest_add_stick_action (manifest, "in-game", "look", NULL,
                                                               LRG_CONTROLLER_CONTROL_FACE_SOUTH,
                                                               LRG_STEAM_INPUT_STICK_MODE_JOYSTICK_MOVE, &error));
    g_assert_error (error, LRG_STEAM_INPUT_MANIFEST_ERROR, LRG_STEAM_INPUT_MANIFEST_ERROR_INVALID);
    g_clear_error (&error);
    g_assert_false (lrg_steam_input_manifest_add_stick_action (manifest, "in-game", "move_up", NULL,
                                                               LRG_CONTROLLER_CONTROL_LEFT_STICK,
                                                               LRG_STEAM_INPUT_STICK_MODE_JOYSTICK_MOVE, &error));
    g_assert_error (error, LRG_STEAM_INPUT_MANIFEST_ERROR, LRG_STEAM_INPUT_MANIFEST_ERROR_DUPLICATE);
    g_clear_error (&error);
    g_assert_true (lrg_steam_input_manifest_add_stick_action (manifest, "in-game", "look", NULL,
                                                              LRG_CONTROLLER_CONTROL_RIGHT_STICK,
                                                              LRG_STEAM_INPUT_STICK_MODE_JOYSTICK_MOVE, NULL));
    g_assert_false (lrg_steam_input_manifest_add_stick_action (manifest, "in-game", "look", NULL,
                                                               LRG_CONTROLLER_CONTROL_RIGHT_STICK,
                                                               LRG_STEAM_INPUT_STICK_MODE_JOYSTICK_MOVE, &error));
    g_assert_error (error, LRG_STEAM_INPUT_MANIFEST_ERROR, LRG_STEAM_INPUT_MANIFEST_ERROR_DUPLICATE);
    g_assert_cmpuint (lrg_steam_input_manifest_error_quark (), !=, 0);
}

/* ==========================================================================
 * Default configurations
 * ========================================================================== */

static void
test_configurations_listed (void)
{
    g_autoptr(LrgInputMap) map = game_map ();
    g_autoptr(LrgSteamInputManifest) manifest = game_manifest (map);
    const gchar * const *types;
    g_autofree gchar *text = NULL;
    guint i;

    /* the generated types, each pointing at its own file */
    types = lrg_steam_input_manifest_get_controller_types ();
    g_assert_cmpuint (g_strv_length ((gchar **)types), ==, 10);
    text = lrg_steam_input_manifest_to_string (manifest);
    for (i = 0; types[i] != NULL; i++)
    {
        g_autofree gchar *path = g_strdup_printf ("\"path\"\t\t\"%s.vdf\"", types[i]);

        assert_has (text, path);
    }

    /* a dumped configuration replaces one, and adds a type of its own */
    lrg_steam_input_manifest_add_configuration (manifest, "controller_xboxone", "dumps/xbox.vdf");
    lrg_steam_input_manifest_add_configuration (manifest, "controller_steamcontroller_2026", "dumps/sc2026.vdf");
    g_clear_pointer (&text, g_free);
    text = lrg_steam_input_manifest_to_string (manifest);
    assert_has (text, "\"path\"\t\t\"dumps/xbox.vdf\"");
    assert_lacks (text, "\"path\"\t\t\"controller_xboxone.vdf\"");
    assert_has (text, "\"controller_steamcontroller_2026\"");
    assert_has (text, "\"path\"\t\t\"dumps/sc2026.vdf\"");

    /* no generation: only the dumped ones */
    lrg_steam_input_manifest_set_generate_defaults (manifest, FALSE);
    g_clear_pointer (&text, g_free);
    text = lrg_steam_input_manifest_to_string (manifest);
    assert_lacks (text, "controller_ps5.vdf");
    assert_has (text, "dumps/sc2026.vdf");
}

static void
test_config_xbox (void)
{
    g_autoptr(LrgInputMap) map = game_map ();
    g_autoptr(LrgSteamInputManifest) manifest = game_manifest (map);
    g_autofree gchar *config = NULL;

    g_assert_null (lrg_steam_input_manifest_config_to_string (manifest, "controller_nonsense"));
    config = lrg_steam_input_manifest_config_to_string (manifest, "controller_xboxone");
    g_assert_nonnull (config);

    /* chunk 1: the header and the copied declarations */
    assert_has (config, "\"controller_mappings\"\n{\n\t\"version\"\t\t\"3\"");
    assert_has (config, "\"controller_type\"\t\t\"controller_xboxone\"");
    assert_has (config, "\"Timestamp\"\t\t\"1700000000\"");
    assert_has (config, "\"Button\"");
    assert_has (config, "\"localization\"");

    /* chunk 2: buttons on their inputs */
    assert_has (config, "\"mode\"\t\t\"four_buttons\"");
    assert_has (config, "\"button_a\"");
    assert_has (config, "\"binding\"\t\t\"game_action in_game jump\"");
    assert_has (config, "\"dpad_north\"");
    assert_has (config, "\"binding\"\t\t\"game_action in_game map\"");
    assert_has (config, "\"left_bumper\"");
    assert_has (config, "\"button_escape\"");
    assert_has (config, "\"button_menu\"");
    assert_has (config, "\"binding\"\t\t\"game_action in_game quick_save\"");
    assert_has (config, "\"edge\"");
    assert_has (config, "\"binding\"\t\t\"game_action in_game fire\"");
    assert_has (config, "\"click\"");
    assert_has (config, "\"binding\"\t\t\"game_action in_game crouch\"");

    /* chunk 3: analog outputs and the stick directions */
    assert_has (config, "\"in_game\"\t\t\"throttle\"");
    assert_has (config, "\"in_game\"\t\t\"look\"");
    assert_has (config, "\"binding\"\t\t\"game_action in_game move_up\"");

    /* chunk 4: the preset names every source the set uses */
    assert_has (config, "\"preset\"");
    assert_has (config, "\"name\"\t\t\"in_game\"");
    assert_has (config, "\"button_diamond active\"");
    assert_has (config, "\"dpad active\"");
    assert_has (config, "\"switch active\"");
    assert_has (config, "\"right_trigger active\"");
    assert_has (config, "\"joystick active\"");
    assert_has (config, "\"right_joystick active\"");
    assert_lacks (config, "trackpad");
}

static void
test_config_valve_layouts (void)
{
    g_autoptr(LrgInputMap) map = game_map ();
    g_autoptr(LrgSteamInputManifest) manifest = game_manifest (map);
    g_autofree gchar *gordon = NULL;
    g_autofree gchar *deck = NULL;

    /* the 2015 pad: no d-pad and no right stick, its trackpads stand in */
    gordon = lrg_steam_input_manifest_config_to_string (manifest, "controller_steamcontroller_gordon");
    assert_has (gordon, "\"left_trackpad active\"");
    assert_has (gordon, "\"right_trackpad active\"");
    assert_lacks (gordon, "\"dpad active\"");
    assert_lacks (gordon, "right_joystick");
    assert_has (gordon, "\"mode\"\t\t\"absolute_mouse\"");

    /* the Deck: the right stick, and the right trackpad for look as well */
    deck = lrg_steam_input_manifest_config_to_string (manifest, "controller_neptune");
    assert_has (deck, "\"right_joystick active\"");
    assert_has (deck, "\"right_trackpad active\"");
    assert_has (deck, "\"dpad active\"");
}

/* a stick action owns its stick: the map's directions on it are left out */
static void
test_config_stick_owns_directions (void)
{
    g_autoptr(LrgInputMap) map = game_map ();
    g_autoptr(LrgSteamInputManifest) manifest = game_manifest (map);
    g_autofree gchar *config = NULL;

    g_assert_true (lrg_steam_input_manifest_add_stick_action (manifest, "in-game", "move", NULL,
                                                              LRG_CONTROLLER_CONTROL_LEFT_STICK,
                                                              LRG_STEAM_INPUT_STICK_MODE_JOYSTICK_MOVE, NULL));
    config = lrg_steam_input_manifest_config_to_string (manifest, "controller_ps5");
    assert_has (config, "\"in_game\"\t\t\"move\"");
    assert_lacks (config, "game_action in_game move_up");
    /* the stick's click stays */
    assert_has (config, "game_action in_game crouch");
}

static void
test_write (void)
{
    g_autoptr(LrgInputMap) map = game_map ();
    g_autoptr(LrgSteamInputManifest) manifest = game_manifest (map);
    g_autoptr(GError) error = NULL;
    g_autofree gchar *root = NULL;
    g_autofree gchar *dir = NULL;
    g_autofree gchar *path = NULL;
    g_autofree gchar *xbox = NULL;
    g_autofree gchar *ps5 = NULL;
    g_autofree gchar *written = NULL;
    g_autofree gchar *expected = NULL;
    const gchar * const *types;
    guint i;

    root = g_dir_make_tmp ("lrg-steam-manifest-XXXXXX", NULL);
    dir = g_build_filename (root, "input", NULL);

    /* chunk 1: the manifest and every generated configuration but the
     * one a dump replaces */
    lrg_steam_input_manifest_add_configuration (manifest, "controller_ps5", "my_ps5.vdf");
    path = lrg_steam_input_manifest_write (manifest, dir, &error);
    g_assert_no_error (error);
    g_assert_true (g_path_is_absolute (path));
    g_assert_true (g_str_has_suffix (path, LRG_STEAM_INPUT_MANIFEST_FILE_NAME));
    g_assert_true (g_file_get_contents (path, &written, NULL, NULL));
    expected = lrg_steam_input_manifest_to_string (manifest);
    g_assert_cmpstr (written, ==, expected);
    xbox = g_build_filename (dir, "controller_xboxone.vdf", NULL);
    ps5 = g_build_filename (dir, "controller_ps5.vdf", NULL);
    g_assert_true (g_file_test (xbox, G_FILE_TEST_EXISTS));
    g_assert_false (g_file_test (ps5, G_FILE_TEST_EXISTS));

    /* chunk 2: a directory that cannot be made */
    g_assert_null (lrg_steam_input_manifest_write (manifest, "/proc/lrg-cannot-be-made", &error));
    g_assert_error (error, LRG_STEAM_INPUT_MANIFEST_ERROR, LRG_STEAM_INPUT_MANIFEST_ERROR_IO);

    /* clean up */
    types = lrg_steam_input_manifest_get_controller_types ();
    for (i = 0; types[i] != NULL; i++)
    {
        g_autofree gchar *file = g_strconcat (types[i], ".vdf", NULL);
        g_autofree gchar *full = g_build_filename (dir, file, NULL);

        g_unlink (full);
    }
    g_unlink (path);
    g_rmdir (dir);
    g_rmdir (root);
}

/* ==========================================================================
 * The source
 * ========================================================================== */

typedef struct
{
    gchar                 *root;
    LrgSteamClient        *client;
    LrgSteamInput         *steam_input;
    LrgInputMap           *map;
    LrgSteamInputManifest *manifest;
    LrgInput              *source;
} SourceFixture;

static void
source_set_up (SourceFixture *f,
               gconstpointer  data)
{
    g_autoptr(GError) error = NULL;

    f->root = g_dir_make_tmp ("lrg-steam-source-XXXXXX", NULL);
    f->client = lrg_steam_client_new ();
    f->steam_input = lrg_steam_input_new (f->client);
    f->map = game_map ();
    f->manifest = game_manifest (f->map);
    g_assert_true (lrg_steam_input_manifest_add_stick_action (f->manifest, "in-game", "move", NULL,
                                                              LRG_CONTROLLER_CONTROL_LEFT_STICK,
                                                              LRG_STEAM_INPUT_STICK_MODE_JOYSTICK_MOVE, NULL));

    /* without Steam the manifest is still written and kept */
    g_assert_true (lrg_steam_input_set_manifest (f->steam_input, f->manifest, f->root, &error));
    g_assert_no_error (error);
    f->source = lrg_steam_input_source_new (f->steam_input);
}

static void
source_tear_down (SourceFixture *f,
                  gconstpointer  data)
{
    const gchar * const *types;
    guint i;

    g_clear_object (&f->source);
    g_clear_object (&f->steam_input);
    g_clear_object (&f->manifest);
    g_clear_object (&f->map);
    g_clear_object (&f->client);

    types = lrg_steam_input_manifest_get_controller_types ();
    for (i = 0; types[i] != NULL; i++)
    {
        g_autofree gchar *file = g_strconcat (types[i], ".vdf", NULL);
        g_autofree gchar *full = g_build_filename (f->root, file, NULL);

        g_unlink (full);
    }
    {
        g_autofree gchar *manifest = g_build_filename (f->root, LRG_STEAM_INPUT_MANIFEST_FILE_NAME, NULL);

        g_unlink (manifest);
    }
    g_rmdir (f->root);
    g_free (f->root);
}

static void
test_source_digital (SourceFixture *f,
                     gconstpointer  data)
{
    LrgSteamInputSource *source = LRG_STEAM_INPUT_SOURCE (f->source);

    /* chunk 1: nothing yet; the manifest is the one set */
    g_assert_true (lrg_steam_input_get_manifest (f->steam_input) == f->manifest);
    g_assert_true (g_path_is_absolute (lrg_steam_input_get_manifest_path (f->steam_input)));
    lrg_input_poll (f->source);
    g_assert_false (lrg_input_is_gamepad_available (f->source, 0));
    g_assert_false (lrg_input_is_gamepad_button_down (f->source, 0, GRL_GAMEPAD_BUTTON_RIGHT_FACE_DOWN));

    /* chunk 2: "jump" held: its button on pad 1 and its key */
    g_assert_true (lrg_steam_input_source_set_action (source, 1, "in-game", "jump", TRUE, 0.0f, 0.0f));
    g_assert_true (lrg_steam_input_source_set_action (source, 1, "in-game", "dodge", TRUE, 0.0f, 0.0f));
    g_assert_true (lrg_steam_input_source_set_action (source, 1, "in-game", "move-up", TRUE, 0.0f, 0.0f));
    lrg_input_poll (f->source);
    g_assert_true (lrg_input_is_gamepad_available (f->source, 1));
    g_assert_true (lrg_input_is_gamepad_button_pressed (f->source, 1, GRL_GAMEPAD_BUTTON_RIGHT_FACE_DOWN));
    g_assert_true (lrg_input_is_gamepad_button_down (f->source, 1, GRL_GAMEPAD_BUTTON_RIGHT_FACE_DOWN));
    g_assert_false (lrg_input_is_gamepad_button_down (f->source, 0, GRL_GAMEPAD_BUTTON_RIGHT_FACE_DOWN));
    g_assert_true (lrg_input_is_key_pressed (f->source, GRL_KEY_SPACE));
    g_assert_true (lrg_input_is_key_down (f->source, GRL_KEY_SPACE));
    g_assert_true (lrg_input_is_gamepad_button_down (f->source, 1, GRL_GAMEPAD_BUTTON_LEFT_TRIGGER_1));
    g_assert_true (lrg_input_is_mouse_button_pressed (f->source, GRL_MOUSE_BUTTON_RIGHT));
    g_assert_true (lrg_input_is_mouse_button_down (f->source, GRL_MOUSE_BUTTON_RIGHT));
    /* a stick direction held: that axis pushed all the way (up is -1) */
    g_assert_cmpfloat (lrg_input_get_gamepad_axis (f->source, 1, GRL_GAMEPAD_AXIS_LEFT_Y), ==, -1.0f);

    /* chunk 3: held, then released */
    lrg_input_poll (f->source);
    g_assert_false (lrg_input_is_gamepad_button_pressed (f->source, 1, GRL_GAMEPAD_BUTTON_RIGHT_FACE_DOWN));
    g_assert_false (lrg_input_is_key_pressed (f->source, GRL_KEY_SPACE));
    g_assert_false (lrg_input_is_mouse_button_pressed (f->source, GRL_MOUSE_BUTTON_RIGHT));
    g_assert_true (lrg_steam_input_source_set_action (source, 1, "in-game", "jump", FALSE, 0.0f, 0.0f));
    lrg_steam_input_source_clear (source);
    lrg_input_poll (f->source);
    g_assert_true (lrg_input_is_gamepad_button_released (f->source, 1, GRL_GAMEPAD_BUTTON_RIGHT_FACE_DOWN));
    g_assert_true (lrg_input_is_key_released (f->source, GRL_KEY_SPACE));
    g_assert_true (lrg_input_is_mouse_button_released (f->source, GRL_MOUSE_BUTTON_RIGHT));
    g_assert_false (lrg_input_is_gamepad_available (f->source, 1));

    /* chunk 4: what is not in the manifest, or out of range */
    g_assert_false (lrg_steam_input_source_set_action (source, 0, "in-game", "nope", TRUE, 0.0f, 0.0f));
    g_assert_false (lrg_steam_input_source_set_action (source, 4, "in-game", "jump", TRUE, 0.0f, 0.0f));
    g_assert_false (lrg_input_is_gamepad_button_down (f->source, 9, GRL_GAMEPAD_BUTTON_RIGHT_FACE_DOWN));
    g_assert_cmpfloat (lrg_input_get_gamepad_axis (f->source, 9, GRL_GAMEPAD_AXIS_LEFT_X), ==, 0.0f);
}

static void
test_source_analog (SourceFixture *f,
                    gconstpointer  data)
{
    LrgSteamInputSource *source = LRG_STEAM_INPUT_SOURCE (f->source);
    gfloat dx = 0.0f;
    gfloat dy = 0.0f;

    /* triggers rest at -1 */
    lrg_input_poll (f->source);
    g_assert_cmpfloat (lrg_input_get_gamepad_axis (f->source, 0, GRL_GAMEPAD_AXIS_RIGHT_TRIGGER), ==, -1.0f);

    /* an analog trigger at a quarter; movement up-right; a look delta */
    g_assert_true (lrg_steam_input_source_set_action (source, 0, "in-game", "throttle", FALSE, 0.25f, 0.0f));
    g_assert_true (lrg_steam_input_source_set_action (source, 0, "in-game", "move", FALSE, 0.5f, 0.75f));
    g_assert_true (lrg_steam_input_source_set_action (source, 0, "in-game", "look", FALSE, 12.0f, 3.0f));
    lrg_input_poll (f->source);

    g_assert_cmpfloat_with_epsilon (lrg_input_get_gamepad_axis (f->source, 0, GRL_GAMEPAD_AXIS_RIGHT_TRIGGER),
                                    -0.5f, 0.0001f);
    g_assert_cmpfloat_with_epsilon (lrg_input_get_gamepad_axis (f->source, 0, GRL_GAMEPAD_AXIS_LEFT_X), 0.5f, 0.0001f);
    /* Steam's up is positive, raylib's is negative */
    g_assert_cmpfloat_with_epsilon (lrg_input_get_gamepad_axis (f->source, 0, GRL_GAMEPAD_AXIS_LEFT_Y), -0.75f, 0.0001f);
    /* look is a mouse delta, not a stick */
    g_assert_cmpfloat (lrg_input_get_gamepad_axis (f->source, 0, GRL_GAMEPAD_AXIS_RIGHT_X), ==, 0.0f);
    lrg_input_get_mouse_delta (f->source, &dx, &dy);
    g_assert_cmpfloat_with_epsilon (dx, 12.0f, 0.0001f);
    g_assert_cmpfloat_with_epsilon (dy, -3.0f, 0.0001f);
}

/* the map's actions see the source through the input manager */
static void
test_source_drives_map (SourceFixture *f,
                        gconstpointer  data)
{
    LrgInputManager *manager = lrg_input_manager_get_default ();
    LrgInputAction *jump;

    jump = lrg_input_map_get_action (f->map, "jump");
    lrg_input_manager_add_source (manager, f->source);

    g_assert_true (lrg_steam_input_source_set_action (LRG_STEAM_INPUT_SOURCE (f->source), 0, "in-game", "jump",
                                                      TRUE, 0.0f, 0.0f));
    lrg_input_poll (f->source);
    g_assert_true (lrg_input_action_is_down (jump));

    lrg_steam_input_source_clear (LRG_STEAM_INPUT_SOURCE (f->source));
    lrg_input_poll (f->source);
    g_assert_false (lrg_input_action_is_down (jump));

    g_assert_true (lrg_input_manager_remove_source (manager, f->source));
}

/* LrgSteamInput's action API without Steam: nothing, softly */
static void
test_steam_input_actions_without_steam (SourceFixture *f,
                                        gconstpointer  data)
{
    gfloat x = 5.0f;
    gfloat y = 5.0f;

    g_assert_false (lrg_steam_input_activate_action_set (f->steam_input, -1, "in-game"));
    g_assert_false (lrg_steam_input_activate_action_set (f->steam_input, 0, "nope"));
    g_assert_false (lrg_steam_input_is_action_down (f->steam_input, 0, "in-game", "jump"));
    g_assert_false (lrg_steam_input_get_analog_action (f->steam_input, 0, "in-game", "move", &x, &y));
    g_assert_cmpfloat (x, ==, 0.0f);
    g_assert_cmpfloat (y, ==, 0.0f);
}

int
main (int   argc,
      char *argv[])
{
    g_test_init (&argc, &argv, NULL);

    g_test_add_func ("/steam-input-manifest/exact", test_manifest_exact);
    g_test_add_func ("/steam-input-manifest/model", test_manifest_model);
    g_test_add_func ("/steam-input-manifest/errors", test_manifest_errors);
    g_test_add_func ("/steam-input-manifest/configurations-listed", test_configurations_listed);
    g_test_add_func ("/steam-input-manifest/config/xbox", test_config_xbox);
    g_test_add_func ("/steam-input-manifest/config/valve-layouts", test_config_valve_layouts);
    g_test_add_func ("/steam-input-manifest/config/stick-owns-directions", test_config_stick_owns_directions);
    g_test_add_func ("/steam-input-manifest/write", test_write);

    g_test_add ("/steam-input-source/digital", SourceFixture, NULL,
                source_set_up, test_source_digital, source_tear_down);
    g_test_add ("/steam-input-source/analog", SourceFixture, NULL,
                source_set_up, test_source_analog, source_tear_down);
    g_test_add ("/steam-input-source/drives-map", SourceFixture, NULL,
                source_set_up, test_source_drives_map, source_tear_down);
    g_test_add ("/steam-input-source/steam-input-without-steam", SourceFixture, NULL,
                source_set_up, test_steam_input_actions_without_steam, source_tear_down);

    return g_test_run ();
}
