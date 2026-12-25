/* lrg-enums.c
 *
 * Copyright 2025 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * GType registration for Libregnum enumerations.
 */

#include "config.h"
#include "lrg-enums.h"

/* ==========================================================================
 * Error Quarks
 * ========================================================================== */

/**
 * lrg_engine_error_quark:
 *
 * Gets the error quark for engine errors.
 *
 * Returns: the error quark
 */
GQuark
lrg_engine_error_quark (void)
{
    return g_quark_from_static_string ("lrg-engine-error-quark");
}

/**
 * lrg_data_loader_error_quark:
 *
 * Gets the error quark for data loader errors.
 *
 * Returns: the error quark
 */
GQuark
lrg_data_loader_error_quark (void)
{
    return g_quark_from_static_string ("lrg-data-loader-error-quark");
}

/**
 * lrg_mod_error_quark:
 *
 * Gets the error quark for mod system errors.
 *
 * Returns: the error quark
 */
GQuark
lrg_mod_error_quark (void)
{
    return g_quark_from_static_string ("lrg-mod-error-quark");
}

/**
 * lrg_save_error_quark:
 *
 * Gets the error quark for save system errors.
 *
 * Returns: the error quark
 */
GQuark
lrg_save_error_quark (void)
{
    return g_quark_from_static_string ("lrg-save-error-quark");
}

/**
 * lrg_dialog_error_quark:
 *
 * Gets the error quark for dialog system errors.
 *
 * Returns: the error quark
 */
GQuark
lrg_dialog_error_quark (void)
{
    return g_quark_from_static_string ("lrg-dialog-error-quark");
}

/**
 * lrg_asset_manager_error_quark:
 *
 * Gets the error quark for asset manager errors.
 *
 * Returns: the error quark
 */
GQuark
lrg_asset_manager_error_quark (void)
{
    return g_quark_from_static_string ("lrg-asset-manager-error-quark");
}

/* ==========================================================================
 * Error GTypes
 * ========================================================================== */

GType
lrg_engine_error_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_ENGINE_ERROR_FAILED, "LRG_ENGINE_ERROR_FAILED", "failed" },
            { LRG_ENGINE_ERROR_INIT, "LRG_ENGINE_ERROR_INIT", "init" },
            { LRG_ENGINE_ERROR_STATE, "LRG_ENGINE_ERROR_STATE", "state" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgEngineError"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_data_loader_error_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_DATA_LOADER_ERROR_FAILED, "LRG_DATA_LOADER_ERROR_FAILED", "failed" },
            { LRG_DATA_LOADER_ERROR_IO, "LRG_DATA_LOADER_ERROR_IO", "io" },
            { LRG_DATA_LOADER_ERROR_PARSE, "LRG_DATA_LOADER_ERROR_PARSE", "parse" },
            { LRG_DATA_LOADER_ERROR_TYPE, "LRG_DATA_LOADER_ERROR_TYPE", "type" },
            { LRG_DATA_LOADER_ERROR_PROPERTY, "LRG_DATA_LOADER_ERROR_PROPERTY", "property" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgDataLoaderError"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_mod_error_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_MOD_ERROR_FAILED, "LRG_MOD_ERROR_FAILED", "failed" },
            { LRG_MOD_ERROR_NOT_FOUND, "LRG_MOD_ERROR_NOT_FOUND", "not-found" },
            { LRG_MOD_ERROR_LOAD_FAILED, "LRG_MOD_ERROR_LOAD_FAILED", "load-failed" },
            { LRG_MOD_ERROR_INVALID_MANIFEST, "LRG_MOD_ERROR_INVALID_MANIFEST", "invalid-manifest" },
            { LRG_MOD_ERROR_MISSING_DEPENDENCY, "LRG_MOD_ERROR_MISSING_DEPENDENCY", "missing-dependency" },
            { LRG_MOD_ERROR_VERSION, "LRG_MOD_ERROR_VERSION", "version" },
            { LRG_MOD_ERROR_CIRCULAR, "LRG_MOD_ERROR_CIRCULAR", "circular" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgModError"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_save_error_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_SAVE_ERROR_FAILED, "LRG_SAVE_ERROR_FAILED", "failed" },
            { LRG_SAVE_ERROR_IO, "LRG_SAVE_ERROR_IO", "io" },
            { LRG_SAVE_ERROR_VERSION_MISMATCH, "LRG_SAVE_ERROR_VERSION_MISMATCH", "version-mismatch" },
            { LRG_SAVE_ERROR_CORRUPT, "LRG_SAVE_ERROR_CORRUPT", "corrupt" },
            { LRG_SAVE_ERROR_NOT_FOUND, "LRG_SAVE_ERROR_NOT_FOUND", "not-found" },
            { LRG_SAVE_ERROR_DUPLICATE_STEP, "LRG_SAVE_ERROR_DUPLICATE_STEP", "duplicate-step" },
            { LRG_SAVE_ERROR_MISSING_STEP, "LRG_SAVE_ERROR_MISSING_STEP", "missing-step" },
            { LRG_SAVE_ERROR_STEP_FAILED, "LRG_SAVE_ERROR_STEP_FAILED", "step-failed" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgSaveError"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_save_migration_scope_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_SAVE_MIGRATION_SCOPE_DOCUMENT, "LRG_SAVE_MIGRATION_SCOPE_DOCUMENT", "document" },
            { LRG_SAVE_MIGRATION_SCOPE_SECTION, "LRG_SAVE_MIGRATION_SCOPE_SECTION", "section" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgSaveMigrationScope"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_dialog_error_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_DIALOG_ERROR_FAILED, "LRG_DIALOG_ERROR_FAILED", "failed" },
            { LRG_DIALOG_ERROR_INVALID_NODE, "LRG_DIALOG_ERROR_INVALID_NODE", "invalid-node" },
            { LRG_DIALOG_ERROR_NO_TREE, "LRG_DIALOG_ERROR_NO_TREE", "no-tree" },
            { LRG_DIALOG_ERROR_CONDITION, "LRG_DIALOG_ERROR_CONDITION", "condition" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgDialogError"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_asset_manager_error_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_ASSET_MANAGER_ERROR_NOT_FOUND, "LRG_ASSET_MANAGER_ERROR_NOT_FOUND", "not-found" },
            { LRG_ASSET_MANAGER_ERROR_LOAD_FAILED, "LRG_ASSET_MANAGER_ERROR_LOAD_FAILED", "load-failed" },
            { LRG_ASSET_MANAGER_ERROR_INVALID_TYPE, "LRG_ASSET_MANAGER_ERROR_INVALID_TYPE", "invalid-type" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgAssetManagerError"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

/* ==========================================================================
 * Tilemap GTypes
 * ========================================================================== */

GType
lrg_tile_property_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GFlagsValue values[] = {
            { LRG_TILE_PROPERTY_NONE, "LRG_TILE_PROPERTY_NONE", "none" },
            { LRG_TILE_PROPERTY_SOLID, "LRG_TILE_PROPERTY_SOLID", "solid" },
            { LRG_TILE_PROPERTY_ANIMATED, "LRG_TILE_PROPERTY_ANIMATED", "animated" },
            { LRG_TILE_PROPERTY_HAZARD, "LRG_TILE_PROPERTY_HAZARD", "hazard" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_flags_register_static (g_intern_static_string ("LrgTileProperty"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

/* ==========================================================================
 * State GTypes
 * ========================================================================== */

GType
lrg_engine_state_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_ENGINE_STATE_UNINITIALIZED, "LRG_ENGINE_STATE_UNINITIALIZED", "uninitialized" },
            { LRG_ENGINE_STATE_INITIALIZING, "LRG_ENGINE_STATE_INITIALIZING", "initializing" },
            { LRG_ENGINE_STATE_RUNNING, "LRG_ENGINE_STATE_RUNNING", "running" },
            { LRG_ENGINE_STATE_PAUSED, "LRG_ENGINE_STATE_PAUSED", "paused" },
            { LRG_ENGINE_STATE_SHUTTING_DOWN, "LRG_ENGINE_STATE_SHUTTING_DOWN", "shutting-down" },
            { LRG_ENGINE_STATE_TERMINATED, "LRG_ENGINE_STATE_TERMINATED", "terminated" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgEngineState"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

/* ==========================================================================
 * Input GTypes
 * ========================================================================== */

GType
lrg_input_binding_type_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_INPUT_BINDING_KEYBOARD, "LRG_INPUT_BINDING_KEYBOARD", "keyboard" },
            { LRG_INPUT_BINDING_MOUSE_BUTTON, "LRG_INPUT_BINDING_MOUSE_BUTTON", "mouse-button" },
            { LRG_INPUT_BINDING_GAMEPAD_BUTTON, "LRG_INPUT_BINDING_GAMEPAD_BUTTON", "gamepad-button" },
            { LRG_INPUT_BINDING_GAMEPAD_AXIS, "LRG_INPUT_BINDING_GAMEPAD_AXIS", "gamepad-axis" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgInputBindingType"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_input_modifiers_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GFlagsValue values[] = {
            { LRG_INPUT_MODIFIER_NONE, "LRG_INPUT_MODIFIER_NONE", "none" },
            { LRG_INPUT_MODIFIER_SHIFT, "LRG_INPUT_MODIFIER_SHIFT", "shift" },
            { LRG_INPUT_MODIFIER_CTRL, "LRG_INPUT_MODIFIER_CTRL", "ctrl" },
            { LRG_INPUT_MODIFIER_ALT, "LRG_INPUT_MODIFIER_ALT", "alt" },
            { LRG_INPUT_MODIFIER_SUPER, "LRG_INPUT_MODIFIER_SUPER", "super" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_flags_register_static (g_intern_static_string ("LrgInputModifiers"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_gamepad_type_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_GAMEPAD_TYPE_UNKNOWN, "LRG_GAMEPAD_TYPE_UNKNOWN", "unknown" },
            { LRG_GAMEPAD_TYPE_XBOX, "LRG_GAMEPAD_TYPE_XBOX", "xbox" },
            { LRG_GAMEPAD_TYPE_PLAYSTATION, "LRG_GAMEPAD_TYPE_PLAYSTATION", "playstation" },
            { LRG_GAMEPAD_TYPE_SWITCH, "LRG_GAMEPAD_TYPE_SWITCH", "switch" },
            { LRG_GAMEPAD_TYPE_STEAM_DECK, "LRG_GAMEPAD_TYPE_STEAM_DECK", "steam-deck" },
            { LRG_GAMEPAD_TYPE_GENERIC, "LRG_GAMEPAD_TYPE_GENERIC", "generic" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgGamepadType"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_controller_family_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_CONTROLLER_FAMILY_UNKNOWN, "LRG_CONTROLLER_FAMILY_UNKNOWN", "unknown" },
            { LRG_CONTROLLER_FAMILY_GENERIC, "LRG_CONTROLLER_FAMILY_GENERIC", "generic" },
            { LRG_CONTROLLER_FAMILY_XBOX_360, "LRG_CONTROLLER_FAMILY_XBOX_360", "xbox-360" },
            { LRG_CONTROLLER_FAMILY_XBOX_ONE, "LRG_CONTROLLER_FAMILY_XBOX_ONE", "xbox-one" },
            { LRG_CONTROLLER_FAMILY_XBOX_SERIES, "LRG_CONTROLLER_FAMILY_XBOX_SERIES", "xbox-series" },
            { LRG_CONTROLLER_FAMILY_DUALSHOCK4, "LRG_CONTROLLER_FAMILY_DUALSHOCK4", "dualshock4" },
            { LRG_CONTROLLER_FAMILY_DUALSENSE, "LRG_CONTROLLER_FAMILY_DUALSENSE", "dualsense" },
            { LRG_CONTROLLER_FAMILY_DUALSENSE_EDGE, "LRG_CONTROLLER_FAMILY_DUALSENSE_EDGE", "dualsense-edge" },
            { LRG_CONTROLLER_FAMILY_SWITCH_PRO, "LRG_CONTROLLER_FAMILY_SWITCH_PRO", "switch-pro" },
            { LRG_CONTROLLER_FAMILY_STEAM_CONTROLLER, "LRG_CONTROLLER_FAMILY_STEAM_CONTROLLER", "steam-controller" },
            { LRG_CONTROLLER_FAMILY_STEAM_DECK, "LRG_CONTROLLER_FAMILY_STEAM_DECK", "steam-deck" },
            { LRG_CONTROLLER_FAMILY_STEAM_FRAME, "LRG_CONTROLLER_FAMILY_STEAM_FRAME", "steam-frame" },
            { LRG_CONTROLLER_FAMILY_STEAM_CONTROLLER_2026, "LRG_CONTROLLER_FAMILY_STEAM_CONTROLLER_2026", "steam-controller-2026" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgControllerFamily"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_controller_control_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_CONTROLLER_CONTROL_UNKNOWN, "LRG_CONTROLLER_CONTROL_UNKNOWN", "unknown" },
            { LRG_CONTROLLER_CONTROL_DPAD_UP, "LRG_CONTROLLER_CONTROL_DPAD_UP", "dpad-up" },
            { LRG_CONTROLLER_CONTROL_DPAD_RIGHT, "LRG_CONTROLLER_CONTROL_DPAD_RIGHT", "dpad-right" },
            { LRG_CONTROLLER_CONTROL_DPAD_DOWN, "LRG_CONTROLLER_CONTROL_DPAD_DOWN", "dpad-down" },
            { LRG_CONTROLLER_CONTROL_DPAD_LEFT, "LRG_CONTROLLER_CONTROL_DPAD_LEFT", "dpad-left" },
            { LRG_CONTROLLER_CONTROL_FACE_NORTH, "LRG_CONTROLLER_CONTROL_FACE_NORTH", "face-north" },
            { LRG_CONTROLLER_CONTROL_FACE_EAST, "LRG_CONTROLLER_CONTROL_FACE_EAST", "face-east" },
            { LRG_CONTROLLER_CONTROL_FACE_SOUTH, "LRG_CONTROLLER_CONTROL_FACE_SOUTH", "face-south" },
            { LRG_CONTROLLER_CONTROL_FACE_WEST, "LRG_CONTROLLER_CONTROL_FACE_WEST", "face-west" },
            { LRG_CONTROLLER_CONTROL_LEFT_BUMPER, "LRG_CONTROLLER_CONTROL_LEFT_BUMPER", "left-bumper" },
            { LRG_CONTROLLER_CONTROL_LEFT_TRIGGER, "LRG_CONTROLLER_CONTROL_LEFT_TRIGGER", "left-trigger" },
            { LRG_CONTROLLER_CONTROL_RIGHT_BUMPER, "LRG_CONTROLLER_CONTROL_RIGHT_BUMPER", "right-bumper" },
            { LRG_CONTROLLER_CONTROL_RIGHT_TRIGGER, "LRG_CONTROLLER_CONTROL_RIGHT_TRIGGER", "right-trigger" },
            { LRG_CONTROLLER_CONTROL_VIEW, "LRG_CONTROLLER_CONTROL_VIEW", "view" },
            { LRG_CONTROLLER_CONTROL_GUIDE, "LRG_CONTROLLER_CONTROL_GUIDE", "guide" },
            { LRG_CONTROLLER_CONTROL_MENU, "LRG_CONTROLLER_CONTROL_MENU", "menu" },
            { LRG_CONTROLLER_CONTROL_LEFT_STICK_CLICK, "LRG_CONTROLLER_CONTROL_LEFT_STICK_CLICK", "left-stick-click" },
            { LRG_CONTROLLER_CONTROL_RIGHT_STICK_CLICK, "LRG_CONTROLLER_CONTROL_RIGHT_STICK_CLICK", "right-stick-click" },
            { LRG_CONTROLLER_CONTROL_BACK_LEFT_UPPER, "LRG_CONTROLLER_CONTROL_BACK_LEFT_UPPER", "back-left-upper" },
            { LRG_CONTROLLER_CONTROL_BACK_RIGHT_UPPER, "LRG_CONTROLLER_CONTROL_BACK_RIGHT_UPPER", "back-right-upper" },
            { LRG_CONTROLLER_CONTROL_BACK_LEFT_LOWER, "LRG_CONTROLLER_CONTROL_BACK_LEFT_LOWER", "back-left-lower" },
            { LRG_CONTROLLER_CONTROL_BACK_RIGHT_LOWER, "LRG_CONTROLLER_CONTROL_BACK_RIGHT_LOWER", "back-right-lower" },
            { LRG_CONTROLLER_CONTROL_TOUCHPAD, "LRG_CONTROLLER_CONTROL_TOUCHPAD", "touchpad" },
            { LRG_CONTROLLER_CONTROL_QUICK_ACCESS, "LRG_CONTROLLER_CONTROL_QUICK_ACCESS", "quick-access" },
            { LRG_CONTROLLER_CONTROL_LEFT_STICK, "LRG_CONTROLLER_CONTROL_LEFT_STICK", "left-stick" },
            { LRG_CONTROLLER_CONTROL_RIGHT_STICK, "LRG_CONTROLLER_CONTROL_RIGHT_STICK", "right-stick" },
            { LRG_CONTROLLER_CONTROL_LEFT_TRACKPAD, "LRG_CONTROLLER_CONTROL_LEFT_TRACKPAD", "left-trackpad" },
            { LRG_CONTROLLER_CONTROL_RIGHT_TRACKPAD, "LRG_CONTROLLER_CONTROL_RIGHT_TRACKPAD", "right-trackpad" },
            { LRG_CONTROLLER_CONTROL_LEFT_TRACKPAD_CLICK, "LRG_CONTROLLER_CONTROL_LEFT_TRACKPAD_CLICK", "left-trackpad-click" },
            { LRG_CONTROLLER_CONTROL_RIGHT_TRACKPAD_CLICK, "LRG_CONTROLLER_CONTROL_RIGHT_TRACKPAD_CLICK", "right-trackpad-click" },
            { LRG_CONTROLLER_CONTROL_GYRO, "LRG_CONTROLLER_CONTROL_GYRO", "gyro" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgControllerControl"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_gyro_aim_space_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_GYRO_AIM_SPACE_LOCAL, "LRG_GYRO_AIM_SPACE_LOCAL", "local" },
            { LRG_GYRO_AIM_SPACE_PLAYER, "LRG_GYRO_AIM_SPACE_PLAYER", "player" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgGyroAimSpace"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_steam_input_action_kind_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_STEAM_INPUT_ACTION_KIND_NONE, "LRG_STEAM_INPUT_ACTION_KIND_NONE", "none" },
            { LRG_STEAM_INPUT_ACTION_KIND_BUTTON, "LRG_STEAM_INPUT_ACTION_KIND_BUTTON", "button" },
            { LRG_STEAM_INPUT_ACTION_KIND_ANALOG_TRIGGER, "LRG_STEAM_INPUT_ACTION_KIND_ANALOG_TRIGGER", "analog-trigger" },
            { LRG_STEAM_INPUT_ACTION_KIND_STICK, "LRG_STEAM_INPUT_ACTION_KIND_STICK", "stick" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgSteamInputActionKind"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_steam_input_stick_mode_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_STEAM_INPUT_STICK_MODE_JOYSTICK_MOVE, "LRG_STEAM_INPUT_STICK_MODE_JOYSTICK_MOVE", "joystick-move" },
            { LRG_STEAM_INPUT_STICK_MODE_ABSOLUTE_MOUSE, "LRG_STEAM_INPUT_STICK_MODE_ABSOLUTE_MOUSE", "absolute-mouse" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgSteamInputStickMode"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

/* ==========================================================================
 * Behavior Tree GTypes
 * ========================================================================== */

GType
lrg_bt_status_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_BT_STATUS_INVALID, "LRG_BT_STATUS_INVALID", "invalid" },
            { LRG_BT_STATUS_SUCCESS, "LRG_BT_STATUS_SUCCESS", "success" },
            { LRG_BT_STATUS_FAILURE, "LRG_BT_STATUS_FAILURE", "failure" },
            { LRG_BT_STATUS_RUNNING, "LRG_BT_STATUS_RUNNING", "running" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgBTStatus"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_judgment_band_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_JUDGMENT_BAND_MISSING, "LRG_JUDGMENT_BAND_MISSING", "missing" },
            { LRG_JUDGMENT_BAND_NO, "LRG_JUDGMENT_BAND_NO", "no" },
            { LRG_JUDGMENT_BAND_UNSETTLED, "LRG_JUDGMENT_BAND_UNSETTLED", "unsettled" },
            { LRG_JUDGMENT_BAND_YES, "LRG_JUDGMENT_BAND_YES", "yes" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgJudgmentBand"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_decider_error_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_DECIDER_ERROR_FAILED, "LRG_DECIDER_ERROR_FAILED", "failed" },
            { LRG_DECIDER_ERROR_UNSUPPORTED, "LRG_DECIDER_ERROR_UNSUPPORTED", "unsupported" },
            { LRG_DECIDER_ERROR_INVALID, "LRG_DECIDER_ERROR_INVALID", "invalid" },
            { LRG_DECIDER_ERROR_BUSY, "LRG_DECIDER_ERROR_BUSY", "busy" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgDeciderError"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

/* ==========================================================================
 * Quest GTypes
 * ========================================================================== */

GType
lrg_quest_state_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_QUEST_STATE_AVAILABLE, "LRG_QUEST_STATE_AVAILABLE", "available" },
            { LRG_QUEST_STATE_ACTIVE, "LRG_QUEST_STATE_ACTIVE", "active" },
            { LRG_QUEST_STATE_COMPLETE, "LRG_QUEST_STATE_COMPLETE", "complete" },
            { LRG_QUEST_STATE_FAILED, "LRG_QUEST_STATE_FAILED", "failed" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgQuestState"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_quest_objective_type_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_QUEST_OBJECTIVE_KILL, "LRG_QUEST_OBJECTIVE_KILL", "kill" },
            { LRG_QUEST_OBJECTIVE_COLLECT, "LRG_QUEST_OBJECTIVE_COLLECT", "collect" },
            { LRG_QUEST_OBJECTIVE_INTERACT, "LRG_QUEST_OBJECTIVE_INTERACT", "interact" },
            { LRG_QUEST_OBJECTIVE_REACH, "LRG_QUEST_OBJECTIVE_REACH", "reach" },
            { LRG_QUEST_OBJECTIVE_ESCORT, "LRG_QUEST_OBJECTIVE_ESCORT", "escort" },
            { LRG_QUEST_OBJECTIVE_CUSTOM, "LRG_QUEST_OBJECTIVE_CUSTOM", "custom" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgQuestObjectiveType"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

/* ==========================================================================
 * Item GTypes
 * ========================================================================== */

GType
lrg_item_type_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_ITEM_TYPE_GENERIC, "LRG_ITEM_TYPE_GENERIC", "generic" },
            { LRG_ITEM_TYPE_WEAPON, "LRG_ITEM_TYPE_WEAPON", "weapon" },
            { LRG_ITEM_TYPE_ARMOR, "LRG_ITEM_TYPE_ARMOR", "armor" },
            { LRG_ITEM_TYPE_CONSUMABLE, "LRG_ITEM_TYPE_CONSUMABLE", "consumable" },
            { LRG_ITEM_TYPE_QUEST, "LRG_ITEM_TYPE_QUEST", "quest" },
            { LRG_ITEM_TYPE_MATERIAL, "LRG_ITEM_TYPE_MATERIAL", "material" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgItemType"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

/* ==========================================================================
 * Accessibility GTypes
 * ========================================================================== */

GType
lrg_colorblind_type_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_COLORBLIND_NONE, "LRG_COLORBLIND_NONE", "none" },
            { LRG_COLORBLIND_DEUTERANOPIA, "LRG_COLORBLIND_DEUTERANOPIA", "deuteranopia" },
            { LRG_COLORBLIND_PROTANOPIA, "LRG_COLORBLIND_PROTANOPIA", "protanopia" },
            { LRG_COLORBLIND_TRITANOPIA, "LRG_COLORBLIND_TRITANOPIA", "tritanopia" },
            { LRG_COLORBLIND_ACHROMATOPSIA, "LRG_COLORBLIND_ACHROMATOPSIA", "achromatopsia" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgColorblindType"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_colorblind_mode_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_COLORBLIND_MODE_SIMULATE, "LRG_COLORBLIND_MODE_SIMULATE", "simulate" },
            { LRG_COLORBLIND_MODE_CORRECT, "LRG_COLORBLIND_MODE_CORRECT", "correct" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgColorblindMode"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

/* ==========================================================================
 * UI GTypes
 * ========================================================================== */

GType
lrg_text_alignment_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_TEXT_ALIGN_LEFT, "LRG_TEXT_ALIGN_LEFT", "left" },
            { LRG_TEXT_ALIGN_CENTER, "LRG_TEXT_ALIGN_CENTER", "center" },
            { LRG_TEXT_ALIGN_RIGHT, "LRG_TEXT_ALIGN_RIGHT", "right" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgTextAlignment"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_ui_event_type_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_UI_EVENT_NONE, "LRG_UI_EVENT_NONE", "none" },
            { LRG_UI_EVENT_MOUSE_MOVE, "LRG_UI_EVENT_MOUSE_MOVE", "mouse-move" },
            { LRG_UI_EVENT_MOUSE_BUTTON_DOWN, "LRG_UI_EVENT_MOUSE_BUTTON_DOWN", "mouse-button-down" },
            { LRG_UI_EVENT_MOUSE_BUTTON_UP, "LRG_UI_EVENT_MOUSE_BUTTON_UP", "mouse-button-up" },
            { LRG_UI_EVENT_KEY_DOWN, "LRG_UI_EVENT_KEY_DOWN", "key-down" },
            { LRG_UI_EVENT_KEY_UP, "LRG_UI_EVENT_KEY_UP", "key-up" },
            { LRG_UI_EVENT_SCROLL, "LRG_UI_EVENT_SCROLL", "scroll" },
            { LRG_UI_EVENT_FOCUS_IN, "LRG_UI_EVENT_FOCUS_IN", "focus-in" },
            { LRG_UI_EVENT_FOCUS_OUT, "LRG_UI_EVENT_FOCUS_OUT", "focus-out" },
            { LRG_UI_EVENT_TEXT_INPUT, "LRG_UI_EVENT_TEXT_INPUT", "text-input" },
            { LRG_UI_EVENT_POINTER_ENTER, "LRG_UI_EVENT_POINTER_ENTER", "pointer-enter" },
            { LRG_UI_EVENT_POINTER_LEAVE, "LRG_UI_EVENT_POINTER_LEAVE", "pointer-leave" },
            { LRG_UI_EVENT_ACTIVATE, "LRG_UI_EVENT_ACTIVATE", "activate" },
            { LRG_UI_EVENT_CANCEL, "LRG_UI_EVENT_CANCEL", "cancel" },
            { LRG_UI_EVENT_PAN, "LRG_UI_EVENT_PAN", "pan" },
            { LRG_UI_EVENT_PAN_END, "LRG_UI_EVENT_PAN_END", "pan-end" },
            { LRG_UI_EVENT_ZOOM, "LRG_UI_EVENT_ZOOM", "zoom" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgUIEventType"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_orientation_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_ORIENTATION_HORIZONTAL, "LRG_ORIENTATION_HORIZONTAL", "horizontal" },
            { LRG_ORIENTATION_VERTICAL, "LRG_ORIENTATION_VERTICAL", "vertical" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgOrientation"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_image_scale_mode_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_IMAGE_SCALE_MODE_FIT, "LRG_IMAGE_SCALE_MODE_FIT", "fit" },
            { LRG_IMAGE_SCALE_MODE_FILL, "LRG_IMAGE_SCALE_MODE_FILL", "fill" },
            { LRG_IMAGE_SCALE_MODE_STRETCH, "LRG_IMAGE_SCALE_MODE_STRETCH", "stretch" },
            { LRG_IMAGE_SCALE_MODE_TILE, "LRG_IMAGE_SCALE_MODE_TILE", "tile" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgImageScaleMode"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

/* ==========================================================================
 * I18N Quarks and GTypes
 * ========================================================================== */

/**
 * lrg_i18n_error_quark:
 *
 * Gets the error quark for localization errors.
 *
 * Returns: the error quark
 */
GQuark
lrg_i18n_error_quark (void)
{
    return g_quark_from_static_string ("lrg-i18n-error-quark");
}

GType
lrg_i18n_error_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_I18N_ERROR_FAILED, "LRG_I18N_ERROR_FAILED", "failed" },
            { LRG_I18N_ERROR_NOT_FOUND, "LRG_I18N_ERROR_NOT_FOUND", "not-found" },
            { LRG_I18N_ERROR_LOCALE_NOT_FOUND, "LRG_I18N_ERROR_LOCALE_NOT_FOUND", "locale-not-found" },
            { LRG_I18N_ERROR_PARSE, "LRG_I18N_ERROR_PARSE", "parse" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgI18nError"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_plural_form_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_PLURAL_ZERO, "LRG_PLURAL_ZERO", "zero" },
            { LRG_PLURAL_ONE, "LRG_PLURAL_ONE", "one" },
            { LRG_PLURAL_TWO, "LRG_PLURAL_TWO", "two" },
            { LRG_PLURAL_FEW, "LRG_PLURAL_FEW", "few" },
            { LRG_PLURAL_MANY, "LRG_PLURAL_MANY", "many" },
            { LRG_PLURAL_OTHER, "LRG_PLURAL_OTHER", "other" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgPluralForm"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

/* ==========================================================================
 * Pathfinding Quarks and GTypes
 * ========================================================================== */

/**
 * lrg_pathfinding_error_quark:
 *
 * Gets the error quark for pathfinding errors.
 *
 * Returns: the error quark
 */
GQuark
lrg_pathfinding_error_quark (void)
{
    return g_quark_from_static_string ("lrg-pathfinding-error-quark");
}

GType
lrg_pathfinding_error_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_PATHFINDING_ERROR_FAILED, "LRG_PATHFINDING_ERROR_FAILED", "failed" },
            { LRG_PATHFINDING_ERROR_NO_PATH, "LRG_PATHFINDING_ERROR_NO_PATH", "no-path" },
            { LRG_PATHFINDING_ERROR_OUT_OF_BOUNDS, "LRG_PATHFINDING_ERROR_OUT_OF_BOUNDS", "out-of-bounds" },
            { LRG_PATHFINDING_ERROR_BLOCKED, "LRG_PATHFINDING_ERROR_BLOCKED", "blocked" },
            { LRG_PATHFINDING_ERROR_NO_GRID, "LRG_PATHFINDING_ERROR_NO_GRID", "no-grid" },
            { LRG_PATHFINDING_ERROR_INVALID_START, "LRG_PATHFINDING_ERROR_INVALID_START", "invalid-start" },
            { LRG_PATHFINDING_ERROR_INVALID_GOAL, "LRG_PATHFINDING_ERROR_INVALID_GOAL", "invalid-goal" },
            { LRG_PATHFINDING_ERROR_ITERATION_LIMIT, "LRG_PATHFINDING_ERROR_ITERATION_LIMIT", "iteration-limit" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgPathfindingError"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_nav_cell_flags_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GFlagsValue values[] = {
            { LRG_NAV_CELL_WALKABLE, "LRG_NAV_CELL_WALKABLE", "walkable" },
            { LRG_NAV_CELL_BLOCKED, "LRG_NAV_CELL_BLOCKED", "blocked" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_flags_register_static (g_intern_static_string ("LrgNavCellFlags"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_path_smoothing_mode_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_PATH_SMOOTHING_NONE, "LRG_PATH_SMOOTHING_NONE", "none" },
            { LRG_PATH_SMOOTHING_SIMPLE, "LRG_PATH_SMOOTHING_SIMPLE", "simple" },
            { LRG_PATH_SMOOTHING_BEZIER, "LRG_PATH_SMOOTHING_BEZIER", "bezier" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgPathSmoothingMode"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

/* ==========================================================================
 * AI / Behavior Tree GTypes
 * ========================================================================== */

GType
lrg_bt_parallel_policy_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_BT_PARALLEL_REQUIRE_ONE, "LRG_BT_PARALLEL_REQUIRE_ONE", "require-one" },
            { LRG_BT_PARALLEL_REQUIRE_ALL, "LRG_BT_PARALLEL_REQUIRE_ALL", "require-all" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgBTParallelPolicy"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_blackboard_value_type_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_BLACKBOARD_VALUE_INT, "LRG_BLACKBOARD_VALUE_INT", "int" },
            { LRG_BLACKBOARD_VALUE_FLOAT, "LRG_BLACKBOARD_VALUE_FLOAT", "float" },
            { LRG_BLACKBOARD_VALUE_BOOL, "LRG_BLACKBOARD_VALUE_BOOL", "bool" },
            { LRG_BLACKBOARD_VALUE_STRING, "LRG_BLACKBOARD_VALUE_STRING", "string" },
            { LRG_BLACKBOARD_VALUE_OBJECT, "LRG_BLACKBOARD_VALUE_OBJECT", "object" },
            { LRG_BLACKBOARD_VALUE_VECTOR2, "LRG_BLACKBOARD_VALUE_VECTOR2", "vector2" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgBlackboardValueType"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

/* ==========================================================================
 * Physics GTypes
 * ========================================================================== */

GType
lrg_rigid_body_type_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_RIGID_BODY_DYNAMIC, "LRG_RIGID_BODY_DYNAMIC", "dynamic" },
            { LRG_RIGID_BODY_KINEMATIC, "LRG_RIGID_BODY_KINEMATIC", "kinematic" },
            { LRG_RIGID_BODY_STATIC, "LRG_RIGID_BODY_STATIC", "static" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgRigidBodyType"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_force_mode_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_FORCE_MODE_FORCE, "LRG_FORCE_MODE_FORCE", "force" },
            { LRG_FORCE_MODE_IMPULSE, "LRG_FORCE_MODE_IMPULSE", "impulse" },
            { LRG_FORCE_MODE_ACCELERATION, "LRG_FORCE_MODE_ACCELERATION", "acceleration" },
            { LRG_FORCE_MODE_VELOCITY_CHANGE, "LRG_FORCE_MODE_VELOCITY_CHANGE", "velocity-change" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgForceMode"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_collision_shape_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_COLLISION_SHAPE_BOX, "LRG_COLLISION_SHAPE_BOX", "box" },
            { LRG_COLLISION_SHAPE_CIRCLE, "LRG_COLLISION_SHAPE_CIRCLE", "circle" },
            { LRG_COLLISION_SHAPE_CAPSULE, "LRG_COLLISION_SHAPE_CAPSULE", "capsule" },
            { LRG_COLLISION_SHAPE_POLYGON, "LRG_COLLISION_SHAPE_POLYGON", "polygon" },
            { LRG_COLLISION_SHAPE_CHAIN, "LRG_COLLISION_SHAPE_CHAIN", "chain" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgCollisionShape"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

/* ==========================================================================
 * Debug Quarks and GTypes
 * ========================================================================== */

/**
 * lrg_debug_error_quark:
 *
 * Gets the error quark for debug system errors.
 *
 * Returns: the error quark
 */
GQuark
lrg_debug_error_quark (void)
{
    return g_quark_from_static_string ("lrg-debug-error-quark");
}

GType
lrg_debug_error_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_DEBUG_ERROR_FAILED, "LRG_DEBUG_ERROR_FAILED", "failed" },
            { LRG_DEBUG_ERROR_COMMAND_NOT_FOUND, "LRG_DEBUG_ERROR_COMMAND_NOT_FOUND", "command-not-found" },
            { LRG_DEBUG_ERROR_INVALID_ARGS, "LRG_DEBUG_ERROR_INVALID_ARGS", "invalid-args" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgDebugError"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_debug_overlay_flags_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GFlagsValue values[] = {
            { LRG_DEBUG_OVERLAY_NONE, "LRG_DEBUG_OVERLAY_NONE", "none" },
            { LRG_DEBUG_OVERLAY_FPS, "LRG_DEBUG_OVERLAY_FPS", "fps" },
            { LRG_DEBUG_OVERLAY_FRAME_TIME, "LRG_DEBUG_OVERLAY_FRAME_TIME", "frame-time" },
            { LRG_DEBUG_OVERLAY_MEMORY, "LRG_DEBUG_OVERLAY_MEMORY", "memory" },
            { LRG_DEBUG_OVERLAY_ENTITIES, "LRG_DEBUG_OVERLAY_ENTITIES", "entities" },
            { LRG_DEBUG_OVERLAY_PHYSICS, "LRG_DEBUG_OVERLAY_PHYSICS", "physics" },
            { LRG_DEBUG_OVERLAY_COLLIDERS, "LRG_DEBUG_OVERLAY_COLLIDERS", "colliders" },
            { LRG_DEBUG_OVERLAY_PROFILER, "LRG_DEBUG_OVERLAY_PROFILER", "profiler" },
            { LRG_DEBUG_OVERLAY_ALL, "LRG_DEBUG_OVERLAY_ALL", "all" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_flags_register_static (g_intern_static_string ("LrgDebugOverlayFlags"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_profiler_section_type_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_PROFILER_SECTION_UPDATE, "LRG_PROFILER_SECTION_UPDATE", "update" },
            { LRG_PROFILER_SECTION_PHYSICS, "LRG_PROFILER_SECTION_PHYSICS", "physics" },
            { LRG_PROFILER_SECTION_RENDER, "LRG_PROFILER_SECTION_RENDER", "render" },
            { LRG_PROFILER_SECTION_AI, "LRG_PROFILER_SECTION_AI", "ai" },
            { LRG_PROFILER_SECTION_AUDIO, "LRG_PROFILER_SECTION_AUDIO", "audio" },
            { LRG_PROFILER_SECTION_CUSTOM, "LRG_PROFILER_SECTION_CUSTOM", "custom" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgProfilerSectionType"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

/* ==========================================================================
 * Mod System GTypes
 * ========================================================================== */

GType
lrg_mod_state_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_MOD_STATE_UNLOADED, "LRG_MOD_STATE_UNLOADED", "unloaded" },
            { LRG_MOD_STATE_DISCOVERED, "LRG_MOD_STATE_DISCOVERED", "discovered" },
            { LRG_MOD_STATE_LOADING, "LRG_MOD_STATE_LOADING", "loading" },
            { LRG_MOD_STATE_LOADED, "LRG_MOD_STATE_LOADED", "loaded" },
            { LRG_MOD_STATE_FAILED, "LRG_MOD_STATE_FAILED", "failed" },
            { LRG_MOD_STATE_DISABLED, "LRG_MOD_STATE_DISABLED", "disabled" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgModState"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_mod_type_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_MOD_TYPE_DATA, "LRG_MOD_TYPE_DATA", "data" },
            { LRG_MOD_TYPE_SCRIPT, "LRG_MOD_TYPE_SCRIPT", "script" },
            { LRG_MOD_TYPE_NATIVE, "LRG_MOD_TYPE_NATIVE", "native" },
            { LRG_MOD_TYPE_GAME, "LRG_MOD_TYPE_GAME", "game" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgModType"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_mod_priority_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_MOD_PRIORITY_LOWEST, "LRG_MOD_PRIORITY_LOWEST", "lowest" },
            { LRG_MOD_PRIORITY_LOW, "LRG_MOD_PRIORITY_LOW", "low" },
            { LRG_MOD_PRIORITY_NORMAL, "LRG_MOD_PRIORITY_NORMAL", "normal" },
            { LRG_MOD_PRIORITY_HIGH, "LRG_MOD_PRIORITY_HIGH", "high" },
            { LRG_MOD_PRIORITY_HIGHEST, "LRG_MOD_PRIORITY_HIGHEST", "highest" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgModPriority"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

/* ==========================================================================
 * DLC System
 * ========================================================================== */

GQuark
lrg_dlc_error_quark (void)
{
    return g_quark_from_static_string ("lrg-dlc-error-quark");
}

GType
lrg_dlc_error_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_DLC_ERROR_FAILED, "LRG_DLC_ERROR_FAILED", "failed" },
            { LRG_DLC_ERROR_NOT_OWNED, "LRG_DLC_ERROR_NOT_OWNED", "not-owned" },
            { LRG_DLC_ERROR_VERIFICATION_FAILED, "LRG_DLC_ERROR_VERIFICATION_FAILED", "verification-failed" },
            { LRG_DLC_ERROR_INVALID_LICENSE, "LRG_DLC_ERROR_INVALID_LICENSE", "invalid-license" },
            { LRG_DLC_ERROR_STEAM_UNAVAILABLE, "LRG_DLC_ERROR_STEAM_UNAVAILABLE", "steam-unavailable" },
            { LRG_DLC_ERROR_CONTENT_GATED, "LRG_DLC_ERROR_CONTENT_GATED", "content-gated" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgDlcError"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_dlc_type_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_DLC_TYPE_EXPANSION, "LRG_DLC_TYPE_EXPANSION", "expansion" },
            { LRG_DLC_TYPE_COSMETIC, "LRG_DLC_TYPE_COSMETIC", "cosmetic" },
            { LRG_DLC_TYPE_QUEST, "LRG_DLC_TYPE_QUEST", "quest" },
            { LRG_DLC_TYPE_ITEM, "LRG_DLC_TYPE_ITEM", "item" },
            { LRG_DLC_TYPE_CHARACTER, "LRG_DLC_TYPE_CHARACTER", "character" },
            { LRG_DLC_TYPE_MAP, "LRG_DLC_TYPE_MAP", "map" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgDlcType"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_dlc_ownership_state_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_DLC_OWNERSHIP_UNKNOWN, "LRG_DLC_OWNERSHIP_UNKNOWN", "unknown" },
            { LRG_DLC_OWNERSHIP_NOT_OWNED, "LRG_DLC_OWNERSHIP_NOT_OWNED", "not-owned" },
            { LRG_DLC_OWNERSHIP_OWNED, "LRG_DLC_OWNERSHIP_OWNED", "owned" },
            { LRG_DLC_OWNERSHIP_TRIAL, "LRG_DLC_OWNERSHIP_TRIAL", "trial" },
            { LRG_DLC_OWNERSHIP_ERROR, "LRG_DLC_OWNERSHIP_ERROR", "error" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgDlcOwnershipState"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

/* ==========================================================================
 * Equipment System
 * ========================================================================== */

GType
lrg_equipment_slot_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_EQUIPMENT_SLOT_HEAD, "LRG_EQUIPMENT_SLOT_HEAD", "head" },
            { LRG_EQUIPMENT_SLOT_CHEST, "LRG_EQUIPMENT_SLOT_CHEST", "chest" },
            { LRG_EQUIPMENT_SLOT_LEGS, "LRG_EQUIPMENT_SLOT_LEGS", "legs" },
            { LRG_EQUIPMENT_SLOT_FEET, "LRG_EQUIPMENT_SLOT_FEET", "feet" },
            { LRG_EQUIPMENT_SLOT_HANDS, "LRG_EQUIPMENT_SLOT_HANDS", "hands" },
            { LRG_EQUIPMENT_SLOT_WEAPON, "LRG_EQUIPMENT_SLOT_WEAPON", "weapon" },
            { LRG_EQUIPMENT_SLOT_OFFHAND, "LRG_EQUIPMENT_SLOT_OFFHAND", "offhand" },
            { LRG_EQUIPMENT_SLOT_ACCESSORY, "LRG_EQUIPMENT_SLOT_ACCESSORY", "accessory" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgEquipmentSlot"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

/* ==========================================================================
 * Networking Quarks and GTypes
 * ========================================================================== */

/**
 * lrg_net_error_quark:
 *
 * Gets the error quark for networking errors.
 *
 * Returns: the error quark
 */
GQuark
lrg_net_error_quark (void)
{
    return g_quark_from_static_string ("lrg-net-error-quark");
}

GType
lrg_net_error_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_NET_ERROR_FAILED, "LRG_NET_ERROR_FAILED", "failed" },
            { LRG_NET_ERROR_CONNECTION_FAILED, "LRG_NET_ERROR_CONNECTION_FAILED", "connection-failed" },
            { LRG_NET_ERROR_CONNECTION_CLOSED, "LRG_NET_ERROR_CONNECTION_CLOSED", "connection-closed" },
            { LRG_NET_ERROR_MESSAGE_INVALID, "LRG_NET_ERROR_MESSAGE_INVALID", "message-invalid" },
            { LRG_NET_ERROR_TIMEOUT, "LRG_NET_ERROR_TIMEOUT", "timeout" },
            { LRG_NET_ERROR_ALREADY_CONNECTED, "LRG_NET_ERROR_ALREADY_CONNECTED", "already-connected" },
            { LRG_NET_ERROR_NOT_CONNECTED, "LRG_NET_ERROR_NOT_CONNECTED", "not-connected" },
            { LRG_NET_ERROR_SEND_FAILED, "LRG_NET_ERROR_SEND_FAILED", "send-failed" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgNetError"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_net_peer_state_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_NET_PEER_STATE_DISCONNECTED, "LRG_NET_PEER_STATE_DISCONNECTED", "disconnected" },
            { LRG_NET_PEER_STATE_CONNECTING, "LRG_NET_PEER_STATE_CONNECTING", "connecting" },
            { LRG_NET_PEER_STATE_CONNECTED, "LRG_NET_PEER_STATE_CONNECTED", "connected" },
            { LRG_NET_PEER_STATE_DISCONNECTING, "LRG_NET_PEER_STATE_DISCONNECTING", "disconnecting" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgNetPeerState"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_net_message_type_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_NET_MESSAGE_TYPE_HANDSHAKE, "LRG_NET_MESSAGE_TYPE_HANDSHAKE", "handshake" },
            { LRG_NET_MESSAGE_TYPE_DATA, "LRG_NET_MESSAGE_TYPE_DATA", "data" },
            { LRG_NET_MESSAGE_TYPE_PING, "LRG_NET_MESSAGE_TYPE_PING", "ping" },
            { LRG_NET_MESSAGE_TYPE_PONG, "LRG_NET_MESSAGE_TYPE_PONG", "pong" },
            { LRG_NET_MESSAGE_TYPE_DISCONNECT, "LRG_NET_MESSAGE_TYPE_DISCONNECT", "disconnect" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgNetMessageType"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

/* ==========================================================================
 * Graphics System GTypes
 * ========================================================================== */

GType
lrg_render_layer_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_RENDER_LAYER_BACKGROUND, "LRG_RENDER_LAYER_BACKGROUND", "background" },
            { LRG_RENDER_LAYER_WORLD, "LRG_RENDER_LAYER_WORLD", "world" },
            { LRG_RENDER_LAYER_EFFECTS, "LRG_RENDER_LAYER_EFFECTS", "effects" },
            { LRG_RENDER_LAYER_UI, "LRG_RENDER_LAYER_UI", "ui" },
            { LRG_RENDER_LAYER_DEBUG, "LRG_RENDER_LAYER_DEBUG", "debug" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgRenderLayer"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_projection_type_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_PROJECTION_PERSPECTIVE, "LRG_PROJECTION_PERSPECTIVE", "perspective" },
            { LRG_PROJECTION_ORTHOGRAPHIC, "LRG_PROJECTION_ORTHOGRAPHIC", "orthographic" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgProjectionType"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

/* ==========================================================================
 * 3D World GTypes
 * ========================================================================== */

GType
lrg_spawn_type_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_SPAWN_TYPE_PLAYER, "LRG_SPAWN_TYPE_PLAYER", "player" },
            { LRG_SPAWN_TYPE_ENEMY, "LRG_SPAWN_TYPE_ENEMY", "enemy" },
            { LRG_SPAWN_TYPE_NPC, "LRG_SPAWN_TYPE_NPC", "npc" },
            { LRG_SPAWN_TYPE_ITEM, "LRG_SPAWN_TYPE_ITEM", "item" },
            { LRG_SPAWN_TYPE_GENERIC, "LRG_SPAWN_TYPE_GENERIC", "generic" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgSpawnType"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_trigger_type_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_TRIGGER_TYPE_ENTER, "LRG_TRIGGER_TYPE_ENTER", "enter" },
            { LRG_TRIGGER_TYPE_EXIT, "LRG_TRIGGER_TYPE_EXIT", "exit" },
            { LRG_TRIGGER_TYPE_INTERACT, "LRG_TRIGGER_TYPE_INTERACT", "interact" },
            { LRG_TRIGGER_TYPE_PROXIMITY, "LRG_TRIGGER_TYPE_PROXIMITY", "proximity" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgTriggerType"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_octree_node_type_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_OCTREE_NODE_EMPTY, "LRG_OCTREE_NODE_EMPTY", "empty" },
            { LRG_OCTREE_NODE_LEAF, "LRG_OCTREE_NODE_LEAF", "leaf" },
            { LRG_OCTREE_NODE_BRANCH, "LRG_OCTREE_NODE_BRANCH", "branch" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgOctreeNodeType"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

/* ==========================================================================
 * Scene System Quarks and GTypes
 * ========================================================================== */

/**
 * lrg_scene_error_quark:
 *
 * Gets the error quark for scene errors.
 *
 * Returns: the error quark
 */
GQuark
lrg_scene_error_quark (void)
{
    return g_quark_from_static_string ("lrg-scene-error-quark");
}

GType
lrg_scene_error_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_SCENE_ERROR_FAILED, "LRG_SCENE_ERROR_FAILED", "failed" },
            { LRG_SCENE_ERROR_IO, "LRG_SCENE_ERROR_IO", "io" },
            { LRG_SCENE_ERROR_PARSE, "LRG_SCENE_ERROR_PARSE", "parse" },
            { LRG_SCENE_ERROR_INVALID_FORMAT, "LRG_SCENE_ERROR_INVALID_FORMAT", "invalid-format" },
            { LRG_SCENE_ERROR_UNKNOWN_PRIMITIVE, "LRG_SCENE_ERROR_UNKNOWN_PRIMITIVE", "unknown-primitive" },
            { LRG_SCENE_ERROR_MISSING_FIELD, "LRG_SCENE_ERROR_MISSING_FIELD", "missing-field" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgSceneError"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_primitive_type_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_PRIMITIVE_PLANE, "LRG_PRIMITIVE_PLANE", "plane" },
            { LRG_PRIMITIVE_CUBE, "LRG_PRIMITIVE_CUBE", "cube" },
            { LRG_PRIMITIVE_CIRCLE, "LRG_PRIMITIVE_CIRCLE", "circle" },
            { LRG_PRIMITIVE_UV_SPHERE, "LRG_PRIMITIVE_UV_SPHERE", "uv-sphere" },
            { LRG_PRIMITIVE_ICO_SPHERE, "LRG_PRIMITIVE_ICO_SPHERE", "ico-sphere" },
            { LRG_PRIMITIVE_CYLINDER, "LRG_PRIMITIVE_CYLINDER", "cylinder" },
            { LRG_PRIMITIVE_CONE, "LRG_PRIMITIVE_CONE", "cone" },
            { LRG_PRIMITIVE_TORUS, "LRG_PRIMITIVE_TORUS", "torus" },
            { LRG_PRIMITIVE_GRID, "LRG_PRIMITIVE_GRID", "grid" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgPrimitiveType"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_circle_fill_type_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_CIRCLE_FILL_NOTHING, "LRG_CIRCLE_FILL_NOTHING", "nothing" },
            { LRG_CIRCLE_FILL_NGON, "LRG_CIRCLE_FILL_NGON", "ngon" },
            { LRG_CIRCLE_FILL_TRIFAN, "LRG_CIRCLE_FILL_TRIFAN", "trifan" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgCircleFillType"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

/* ==========================================================================
 * Scripting System Quarks and GTypes
 * ========================================================================== */

/**
 * lrg_scripting_error_quark:
 *
 * Gets the error quark for scripting errors.
 *
 * Returns: the error quark
 */
GQuark
lrg_scripting_error_quark (void)
{
    return g_quark_from_static_string ("lrg-scripting-error-quark");
}

GType
lrg_scripting_error_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_SCRIPTING_ERROR_FAILED, "LRG_SCRIPTING_ERROR_FAILED", "failed" },
            { LRG_SCRIPTING_ERROR_LOAD, "LRG_SCRIPTING_ERROR_LOAD", "load" },
            { LRG_SCRIPTING_ERROR_SYNTAX, "LRG_SCRIPTING_ERROR_SYNTAX", "syntax" },
            { LRG_SCRIPTING_ERROR_RUNTIME, "LRG_SCRIPTING_ERROR_RUNTIME", "runtime" },
            { LRG_SCRIPTING_ERROR_TYPE, "LRG_SCRIPTING_ERROR_TYPE", "type" },
            { LRG_SCRIPTING_ERROR_NOT_FOUND, "LRG_SCRIPTING_ERROR_NOT_FOUND", "not-found" },
            { LRG_SCRIPTING_ERROR_GI_FAILED, "LRG_SCRIPTING_ERROR_GI_FAILED", "gi-failed" },
            { LRG_SCRIPTING_ERROR_TYPELIB_NOT_FOUND, "LRG_SCRIPTING_ERROR_TYPELIB_NOT_FOUND", "typelib-not-found" },
            { LRG_SCRIPTING_ERROR_BUDGET, "LRG_SCRIPTING_ERROR_BUDGET", "budget" },
            { LRG_SCRIPTING_ERROR_UNSUPPORTED, "LRG_SCRIPTING_ERROR_UNSUPPORTED", "unsupported" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgScriptingError"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_script_task_state_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_SCRIPT_TASK_STATE_PENDING, "LRG_SCRIPT_TASK_STATE_PENDING", "pending" },
            { LRG_SCRIPT_TASK_STATE_RUNNING, "LRG_SCRIPT_TASK_STATE_RUNNING", "running" },
            { LRG_SCRIPT_TASK_STATE_WAITING, "LRG_SCRIPT_TASK_STATE_WAITING", "waiting" },
            { LRG_SCRIPT_TASK_STATE_FINISHED, "LRG_SCRIPT_TASK_STATE_FINISHED", "finished" },
            { LRG_SCRIPT_TASK_STATE_CANCELLED, "LRG_SCRIPT_TASK_STATE_CANCELLED", "cancelled" },
            { LRG_SCRIPT_TASK_STATE_FAILED, "LRG_SCRIPT_TASK_STATE_FAILED", "failed" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgScriptTaskState"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_script_wait_kind_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_SCRIPT_WAIT_NONE, "LRG_SCRIPT_WAIT_NONE", "none" },
            { LRG_SCRIPT_WAIT_SECONDS, "LRG_SCRIPT_WAIT_SECONDS", "seconds" },
            { LRG_SCRIPT_WAIT_FRAMES, "LRG_SCRIPT_WAIT_FRAMES", "frames" },
            { LRG_SCRIPT_WAIT_CONDITION, "LRG_SCRIPT_WAIT_CONDITION", "condition" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgScriptWaitKind"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_binding_conflict_policy_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_BINDING_CONFLICT_REFUSE, "LRG_BINDING_CONFLICT_REFUSE", "refuse" },
            { LRG_BINDING_CONFLICT_REPLACE, "LRG_BINDING_CONFLICT_REPLACE", "replace" },
            { LRG_BINDING_CONFLICT_SWAP, "LRG_BINDING_CONFLICT_SWAP", "swap" },
            { LRG_BINDING_CONFLICT_KEEP, "LRG_BINDING_CONFLICT_KEEP", "keep" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgBindingConflictPolicy"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_script_access_flags_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GFlagsValue values[] = {
            { LRG_SCRIPT_ACCESS_NONE, "LRG_SCRIPT_ACCESS_NONE", "none" },
            { LRG_SCRIPT_ACCESS_READ, "LRG_SCRIPT_ACCESS_READ", "read" },
            { LRG_SCRIPT_ACCESS_WRITE, "LRG_SCRIPT_ACCESS_WRITE", "write" },
            { LRG_SCRIPT_ACCESS_READWRITE, "LRG_SCRIPT_ACCESS_READWRITE", "readwrite" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_flags_register_static (g_intern_static_string ("LrgScriptAccessFlags"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

/* ==========================================================================
 * Economy System Quarks and GTypes (Phase 2)
 * ========================================================================== */

/**
 * lrg_economy_error_quark:
 *
 * Gets the error quark for economy errors.
 *
 * Returns: the error quark
 */
GQuark
lrg_economy_error_quark (void)
{
    return g_quark_from_static_string ("lrg-economy-error-quark");
}

GType
lrg_economy_error_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_ECONOMY_ERROR_FAILED, "LRG_ECONOMY_ERROR_FAILED", "failed" },
            { LRG_ECONOMY_ERROR_INSUFFICIENT, "LRG_ECONOMY_ERROR_INSUFFICIENT", "insufficient" },
            { LRG_ECONOMY_ERROR_INVALID_RESOURCE, "LRG_ECONOMY_ERROR_INVALID_RESOURCE", "invalid-resource" },
            { LRG_ECONOMY_ERROR_INVALID_RECIPE, "LRG_ECONOMY_ERROR_INVALID_RECIPE", "invalid-recipe" },
            { LRG_ECONOMY_ERROR_PRODUCTION_FAILED, "LRG_ECONOMY_ERROR_PRODUCTION_FAILED", "production-failed" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgEconomyError"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_resource_category_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_RESOURCE_CATEGORY_CURRENCY, "LRG_RESOURCE_CATEGORY_CURRENCY", "currency" },
            { LRG_RESOURCE_CATEGORY_MATERIAL, "LRG_RESOURCE_CATEGORY_MATERIAL", "material" },
            { LRG_RESOURCE_CATEGORY_FOOD, "LRG_RESOURCE_CATEGORY_FOOD", "food" },
            { LRG_RESOURCE_CATEGORY_ENERGY, "LRG_RESOURCE_CATEGORY_ENERGY", "energy" },
            { LRG_RESOURCE_CATEGORY_POPULATION, "LRG_RESOURCE_CATEGORY_POPULATION", "population" },
            { LRG_RESOURCE_CATEGORY_RESEARCH, "LRG_RESOURCE_CATEGORY_RESEARCH", "research" },
            { LRG_RESOURCE_CATEGORY_CUSTOM, "LRG_RESOURCE_CATEGORY_CUSTOM", "custom" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgResourceCategory"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

/* ==========================================================================
 * Building System Quarks and GTypes (Phase 2)
 * ========================================================================== */

/**
 * lrg_building_error_quark:
 *
 * Gets the error quark for building errors.
 *
 * Returns: the error quark
 */
GQuark
lrg_building_error_quark (void)
{
    return g_quark_from_static_string ("lrg-building-error-quark");
}

GType
lrg_building_error_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_BUILDING_ERROR_FAILED, "LRG_BUILDING_ERROR_FAILED", "failed" },
            { LRG_BUILDING_ERROR_INVALID_POSITION, "LRG_BUILDING_ERROR_INVALID_POSITION", "invalid-position" },
            { LRG_BUILDING_ERROR_AREA_BLOCKED, "LRG_BUILDING_ERROR_AREA_BLOCKED", "area-blocked" },
            { LRG_BUILDING_ERROR_INVALID_TERRAIN, "LRG_BUILDING_ERROR_INVALID_TERRAIN", "invalid-terrain" },
            { LRG_BUILDING_ERROR_INSUFFICIENT_RESOURCES, "LRG_BUILDING_ERROR_INSUFFICIENT_RESOURCES", "insufficient-resources" },
            { LRG_BUILDING_ERROR_MAX_LEVEL, "LRG_BUILDING_ERROR_MAX_LEVEL", "max-level" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgBuildingError"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_building_category_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_BUILDING_CATEGORY_PRODUCTION, "LRG_BUILDING_CATEGORY_PRODUCTION", "production" },
            { LRG_BUILDING_CATEGORY_RESIDENTIAL, "LRG_BUILDING_CATEGORY_RESIDENTIAL", "residential" },
            { LRG_BUILDING_CATEGORY_COMMERCIAL, "LRG_BUILDING_CATEGORY_COMMERCIAL", "commercial" },
            { LRG_BUILDING_CATEGORY_INFRASTRUCTURE, "LRG_BUILDING_CATEGORY_INFRASTRUCTURE", "infrastructure" },
            { LRG_BUILDING_CATEGORY_DECORATION, "LRG_BUILDING_CATEGORY_DECORATION", "decoration" },
            { LRG_BUILDING_CATEGORY_SPECIAL, "LRG_BUILDING_CATEGORY_SPECIAL", "special" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgBuildingCategory"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_rotation_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_ROTATION_0, "LRG_ROTATION_0", "0" },
            { LRG_ROTATION_90, "LRG_ROTATION_90", "90" },
            { LRG_ROTATION_180, "LRG_ROTATION_180", "180" },
            { LRG_ROTATION_270, "LRG_ROTATION_270", "270" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgRotation"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_terrain_type_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GFlagsValue values[] = {
            { LRG_TERRAIN_NONE, "LRG_TERRAIN_NONE", "none" },
            { LRG_TERRAIN_GRASS, "LRG_TERRAIN_GRASS", "grass" },
            { LRG_TERRAIN_DIRT, "LRG_TERRAIN_DIRT", "dirt" },
            { LRG_TERRAIN_SAND, "LRG_TERRAIN_SAND", "sand" },
            { LRG_TERRAIN_WATER, "LRG_TERRAIN_WATER", "water" },
            { LRG_TERRAIN_ROCK, "LRG_TERRAIN_ROCK", "rock" },
            { LRG_TERRAIN_ROAD, "LRG_TERRAIN_ROAD", "road" },
            { LRG_TERRAIN_SNOW, "LRG_TERRAIN_SNOW", "snow" },
            { LRG_TERRAIN_MUD, "LRG_TERRAIN_MUD", "mud" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_flags_register_static (g_intern_static_string ("LrgTerrainType"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

/* ==========================================================================
 * Vehicle System Quarks and GTypes (Phase 2)
 * ========================================================================== */

/**
 * lrg_vehicle_error_quark:
 *
 * Gets the error quark for vehicle errors.
 *
 * Returns: the error quark
 */
GQuark
lrg_vehicle_error_quark (void)
{
    return g_quark_from_static_string ("lrg-vehicle-error-quark");
}

GType
lrg_vehicle_error_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_VEHICLE_ERROR_FAILED, "LRG_VEHICLE_ERROR_FAILED", "failed" },
            { LRG_VEHICLE_ERROR_NO_WHEELS, "LRG_VEHICLE_ERROR_NO_WHEELS", "no-wheels" },
            { LRG_VEHICLE_ERROR_INVALID_ROAD, "LRG_VEHICLE_ERROR_INVALID_ROAD", "invalid-road" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgVehicleError"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_vehicle_camera_mode_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_VEHICLE_CAMERA_FOLLOW, "LRG_VEHICLE_CAMERA_FOLLOW", "follow" },
            { LRG_VEHICLE_CAMERA_HOOD, "LRG_VEHICLE_CAMERA_HOOD", "hood" },
            { LRG_VEHICLE_CAMERA_COCKPIT, "LRG_VEHICLE_CAMERA_COCKPIT", "cockpit" },
            { LRG_VEHICLE_CAMERA_FREE, "LRG_VEHICLE_CAMERA_FREE", "free" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgVehicleCameraMode"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_traffic_behavior_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_TRAFFIC_BEHAVIOR_CALM, "LRG_TRAFFIC_BEHAVIOR_CALM", "calm" },
            { LRG_TRAFFIC_BEHAVIOR_NORMAL, "LRG_TRAFFIC_BEHAVIOR_NORMAL", "normal" },
            { LRG_TRAFFIC_BEHAVIOR_AGGRESSIVE, "LRG_TRAFFIC_BEHAVIOR_AGGRESSIVE", "aggressive" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgTrafficBehavior"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_road_type_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_ROAD_TYPE_HIGHWAY, "LRG_ROAD_TYPE_HIGHWAY", "highway" },
            { LRG_ROAD_TYPE_MAIN, "LRG_ROAD_TYPE_MAIN", "main" },
            { LRG_ROAD_TYPE_STREET, "LRG_ROAD_TYPE_STREET", "street" },
            { LRG_ROAD_TYPE_ALLEY, "LRG_ROAD_TYPE_ALLEY", "alley" },
            { LRG_ROAD_TYPE_DIRT, "LRG_ROAD_TYPE_DIRT", "dirt" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgRoadType"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

/* ==========================================================================
 * Idle Game System GTypes (Phase 2)
 * ========================================================================== */

GType
lrg_big_number_format_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_BIG_NUMBER_FORMAT_SHORT, "LRG_BIG_NUMBER_FORMAT_SHORT", "short" },
            { LRG_BIG_NUMBER_FORMAT_SCIENTIFIC, "LRG_BIG_NUMBER_FORMAT_SCIENTIFIC", "scientific" },
            { LRG_BIG_NUMBER_FORMAT_FULL, "LRG_BIG_NUMBER_FORMAT_FULL", "full" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgBigNumberFormat"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_automation_mode_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_AUTOMATION_MODE_CLICK, "LRG_AUTOMATION_MODE_CLICK", "click" },
            { LRG_AUTOMATION_MODE_BUY_ONE, "LRG_AUTOMATION_MODE_BUY_ONE", "buy-one" },
            { LRG_AUTOMATION_MODE_BUY_MAX, "LRG_AUTOMATION_MODE_BUY_MAX", "buy-max" },
            { LRG_AUTOMATION_MODE_UPGRADE, "LRG_AUTOMATION_MODE_UPGRADE", "upgrade" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgAutomationMode"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_milestone_condition_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_MILESTONE_CONDITION_REACH, "LRG_MILESTONE_CONDITION_REACH", "reach" },
            { LRG_MILESTONE_CONDITION_ACCUMULATE, "LRG_MILESTONE_CONDITION_ACCUMULATE", "accumulate" },
            { LRG_MILESTONE_CONDITION_COUNT, "LRG_MILESTONE_CONDITION_COUNT", "count" },
            { LRG_MILESTONE_CONDITION_PRESTIGE, "LRG_MILESTONE_CONDITION_PRESTIGE", "prestige" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgMilestoneCondition"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

/* ==========================================================================
 * Particle System Quarks and GTypes (Phase 3)
 * ========================================================================== */

/**
 * lrg_particle_error_quark:
 *
 * Gets the error quark for particle system errors.
 *
 * Returns: the error quark
 */
GQuark
lrg_particle_error_quark (void)
{
    return g_quark_from_static_string ("lrg-particle-error-quark");
}

GType
lrg_particle_error_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_PARTICLE_ERROR_FAILED, "LRG_PARTICLE_ERROR_FAILED", "failed" },
            { LRG_PARTICLE_ERROR_POOL_EXHAUSTED, "LRG_PARTICLE_ERROR_POOL_EXHAUSTED", "pool-exhausted" },
            { LRG_PARTICLE_ERROR_GPU_NOT_AVAILABLE, "LRG_PARTICLE_ERROR_GPU_NOT_AVAILABLE", "gpu-not-available" },
            { LRG_PARTICLE_ERROR_SHADER_COMPILE, "LRG_PARTICLE_ERROR_SHADER_COMPILE", "shader-compile" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgParticleError"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_emission_shape_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_EMISSION_SHAPE_POINT, "LRG_EMISSION_SHAPE_POINT", "point" },
            { LRG_EMISSION_SHAPE_CIRCLE, "LRG_EMISSION_SHAPE_CIRCLE", "circle" },
            { LRG_EMISSION_SHAPE_RECTANGLE, "LRG_EMISSION_SHAPE_RECTANGLE", "rectangle" },
            { LRG_EMISSION_SHAPE_CONE, "LRG_EMISSION_SHAPE_CONE", "cone" },
            { LRG_EMISSION_SHAPE_MESH, "LRG_EMISSION_SHAPE_MESH", "mesh" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgEmissionShape"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_particle_render_mode_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_PARTICLE_RENDER_BILLBOARD, "LRG_PARTICLE_RENDER_BILLBOARD", "billboard" },
            { LRG_PARTICLE_RENDER_STRETCHED_BILLBOARD, "LRG_PARTICLE_RENDER_STRETCHED_BILLBOARD", "stretched-billboard" },
            { LRG_PARTICLE_RENDER_TRAIL, "LRG_PARTICLE_RENDER_TRAIL", "trail" },
            { LRG_PARTICLE_RENDER_MESH, "LRG_PARTICLE_RENDER_MESH", "mesh" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgParticleRenderMode"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_billboard_mode_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_BILLBOARD_MODE_AXIS_Y, "LRG_BILLBOARD_MODE_AXIS_Y", "axis-y" },
            { LRG_BILLBOARD_MODE_SPHERICAL, "LRG_BILLBOARD_MODE_SPHERICAL", "spherical" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgBillboardMode"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_terrain_uv_variant_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GFlagsValue values[] = {
            { LRG_TERRAIN_UV_NONE, "LRG_TERRAIN_UV_NONE", "none" },
            { LRG_TERRAIN_UV_ROTATE_90, "LRG_TERRAIN_UV_ROTATE_90", "rotate-90" },
            { LRG_TERRAIN_UV_FLIP_U, "LRG_TERRAIN_UV_FLIP_U", "flip-u" },
            { LRG_TERRAIN_UV_FLIP_V, "LRG_TERRAIN_UV_FLIP_V", "flip-v" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_flags_register_static (g_intern_static_string ("LrgTerrainUvVariant"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_particle_backend_type_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_PARTICLE_BACKEND_CPU, "LRG_PARTICLE_BACKEND_CPU", "cpu" },
            { LRG_PARTICLE_BACKEND_GPU, "LRG_PARTICLE_BACKEND_GPU", "gpu" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgParticleBackendType"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_particle_blend_mode_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_PARTICLE_BLEND_ADDITIVE, "LRG_PARTICLE_BLEND_ADDITIVE", "additive" },
            { LRG_PARTICLE_BLEND_ALPHA, "LRG_PARTICLE_BLEND_ALPHA", "alpha" },
            { LRG_PARTICLE_BLEND_MULTIPLY, "LRG_PARTICLE_BLEND_MULTIPLY", "multiply" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgParticleBlendMode"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_pool_grow_policy_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_POOL_GROW_NONE, "LRG_POOL_GROW_NONE", "none" },
            { LRG_POOL_GROW_DOUBLE, "LRG_POOL_GROW_DOUBLE", "double" },
            { LRG_POOL_GROW_LINEAR, "LRG_POOL_GROW_LINEAR", "linear" },
            { LRG_POOL_GROW_RECYCLE, "LRG_POOL_GROW_RECYCLE", "recycle" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgPoolGrowPolicy"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

/* ==========================================================================
 * Post-Processing System Quarks and GTypes (Phase 3)
 * ========================================================================== */

/**
 * lrg_postprocess_error_quark:
 *
 * Gets the error quark for post-processing errors.
 *
 * Returns: the error quark
 */
GQuark
lrg_postprocess_error_quark (void)
{
    return g_quark_from_static_string ("lrg-postprocess-error-quark");
}

GType
lrg_postprocess_error_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_POSTPROCESS_ERROR_FAILED, "LRG_POSTPROCESS_ERROR_FAILED", "failed" },
            { LRG_POSTPROCESS_ERROR_SHADER_COMPILE, "LRG_POSTPROCESS_ERROR_SHADER_COMPILE", "shader-compile" },
            { LRG_POSTPROCESS_ERROR_TEXTURE_LOAD, "LRG_POSTPROCESS_ERROR_TEXTURE_LOAD", "texture-load" },
            { LRG_POSTPROCESS_ERROR_FRAMEBUFFER, "LRG_POSTPROCESS_ERROR_FRAMEBUFFER", "framebuffer" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgPostProcessError"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_fxaa_quality_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_FXAA_QUALITY_LOW, "LRG_FXAA_QUALITY_LOW", "low" },
            { LRG_FXAA_QUALITY_MEDIUM, "LRG_FXAA_QUALITY_MEDIUM", "medium" },
            { LRG_FXAA_QUALITY_HIGH, "LRG_FXAA_QUALITY_HIGH", "high" },
            { LRG_FXAA_QUALITY_ULTRA, "LRG_FXAA_QUALITY_ULTRA", "ultra" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgFxaaQuality"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_bokeh_shape_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_BOKEH_CIRCLE, "LRG_BOKEH_CIRCLE", "circle" },
            { LRG_BOKEH_HEXAGON, "LRG_BOKEH_HEXAGON", "hexagon" },
            { LRG_BOKEH_OCTAGON, "LRG_BOKEH_OCTAGON", "octagon" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgBokehShape"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

/* ==========================================================================
 * Animation System Quarks and GTypes (Phase 3)
 * ========================================================================== */

/**
 * lrg_animation_error_quark:
 *
 * Gets the error quark for animation errors.
 *
 * Returns: the error quark
 */
GQuark
lrg_animation_error_quark (void)
{
    return g_quark_from_static_string ("lrg-animation-error-quark");
}

GType
lrg_animation_error_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_ANIMATION_ERROR_FAILED, "LRG_ANIMATION_ERROR_FAILED", "failed" },
            { LRG_ANIMATION_ERROR_CLIP_NOT_FOUND, "LRG_ANIMATION_ERROR_CLIP_NOT_FOUND", "clip-not-found" },
            { LRG_ANIMATION_ERROR_STATE_NOT_FOUND, "LRG_ANIMATION_ERROR_STATE_NOT_FOUND", "state-not-found" },
            { LRG_ANIMATION_ERROR_INVALID_TRANSITION, "LRG_ANIMATION_ERROR_INVALID_TRANSITION", "invalid-transition" },
            { LRG_ANIMATION_ERROR_BONE_NOT_FOUND, "LRG_ANIMATION_ERROR_BONE_NOT_FOUND", "bone-not-found" },
            { LRG_ANIMATION_ERROR_IK_FAILED, "LRG_ANIMATION_ERROR_IK_FAILED", "ik-failed" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgAnimationError"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_animation_loop_mode_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_ANIMATION_LOOP_NONE, "LRG_ANIMATION_LOOP_NONE", "none" },
            { LRG_ANIMATION_LOOP_REPEAT, "LRG_ANIMATION_LOOP_REPEAT", "repeat" },
            { LRG_ANIMATION_LOOP_PINGPONG, "LRG_ANIMATION_LOOP_PINGPONG", "pingpong" },
            { LRG_ANIMATION_LOOP_CLAMP_FOREVER, "LRG_ANIMATION_LOOP_CLAMP_FOREVER", "clamp-forever" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgAnimationLoopMode"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_animator_state_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_ANIMATOR_STOPPED, "LRG_ANIMATOR_STOPPED", "stopped" },
            { LRG_ANIMATOR_PLAYING, "LRG_ANIMATOR_PLAYING", "playing" },
            { LRG_ANIMATOR_PAUSED, "LRG_ANIMATOR_PAUSED", "paused" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgAnimatorState"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_blend_type_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_BLEND_TYPE_1D, "LRG_BLEND_TYPE_1D", "1d" },
            { LRG_BLEND_TYPE_2D_SIMPLE, "LRG_BLEND_TYPE_2D_SIMPLE", "2d-simple" },
            { LRG_BLEND_TYPE_2D_FREEFORM, "LRG_BLEND_TYPE_2D_FREEFORM", "2d-freeform" },
            { LRG_BLEND_TYPE_DIRECT, "LRG_BLEND_TYPE_DIRECT", "direct" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgBlendType"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_animation_parameter_type_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_ANIM_PARAM_FLOAT, "LRG_ANIM_PARAM_FLOAT", "float" },
            { LRG_ANIM_PARAM_INT, "LRG_ANIM_PARAM_INT", "int" },
            { LRG_ANIM_PARAM_BOOL, "LRG_ANIM_PARAM_BOOL", "bool" },
            { LRG_ANIM_PARAM_TRIGGER, "LRG_ANIM_PARAM_TRIGGER", "trigger" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgAnimationParameterType"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_layer_blend_mode_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_LAYER_BLEND_OVERRIDE, "LRG_LAYER_BLEND_OVERRIDE", "override" },
            { LRG_LAYER_BLEND_ADDITIVE, "LRG_LAYER_BLEND_ADDITIVE", "additive" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgLayerBlendMode"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_transition_interruption_source_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_TRANSITION_INTERRUPT_NONE, "LRG_TRANSITION_INTERRUPT_NONE", "none" },
            { LRG_TRANSITION_INTERRUPT_CURRENT, "LRG_TRANSITION_INTERRUPT_CURRENT", "current" },
            { LRG_TRANSITION_INTERRUPT_NEXT, "LRG_TRANSITION_INTERRUPT_NEXT", "next" },
            { LRG_TRANSITION_INTERRUPT_BOTH, "LRG_TRANSITION_INTERRUPT_BOTH", "both" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgTransitionInterruptionSource"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_condition_comparison_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_CONDITION_EQUALS, "LRG_CONDITION_EQUALS", "equals" },
            { LRG_CONDITION_NOT_EQUALS, "LRG_CONDITION_NOT_EQUALS", "not-equals" },
            { LRG_CONDITION_GREATER, "LRG_CONDITION_GREATER", "greater" },
            { LRG_CONDITION_LESS, "LRG_CONDITION_LESS", "less" },
            { LRG_CONDITION_GREATER_EQUAL, "LRG_CONDITION_GREATER_EQUAL", "greater-equal" },
            { LRG_CONDITION_LESS_EQUAL, "LRG_CONDITION_LESS_EQUAL", "less-equal" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgConditionComparison"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_ik_solver_type_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_IK_TYPE_FABRIK, "LRG_IK_TYPE_FABRIK", "fabrik" },
            { LRG_IK_TYPE_CCD, "LRG_IK_TYPE_CCD", "ccd" },
            { LRG_IK_TYPE_TWO_BONE, "LRG_IK_TYPE_TWO_BONE", "two-bone" },
            { LRG_IK_TYPE_LOOK_AT, "LRG_IK_TYPE_LOOK_AT", "look-at" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgIKSolverType"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

/* ==========================================================================
 * Rich Text System Quarks and GTypes (Phase 3)
 * ========================================================================== */

/**
 * lrg_text_error_quark:
 *
 * Gets the error quark for rich text errors.
 *
 * Returns: the error quark
 */
GQuark
lrg_text_error_quark (void)
{
    return g_quark_from_static_string ("lrg-text-error-quark");
}

GType
lrg_text_error_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_TEXT_ERROR_FAILED, "LRG_TEXT_ERROR_FAILED", "failed" },
            { LRG_TEXT_ERROR_FONT_LOAD, "LRG_TEXT_ERROR_FONT_LOAD", "font-load" },
            { LRG_TEXT_ERROR_INVALID_MARKUP, "LRG_TEXT_ERROR_INVALID_MARKUP", "invalid-markup" },
            { LRG_TEXT_ERROR_SHADER_COMPILE, "LRG_TEXT_ERROR_SHADER_COMPILE", "shader-compile" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgTextError"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_text_style_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GFlagsValue values[] = {
            { LRG_TEXT_STYLE_NONE, "LRG_TEXT_STYLE_NONE", "none" },
            { LRG_TEXT_STYLE_BOLD, "LRG_TEXT_STYLE_BOLD", "bold" },
            { LRG_TEXT_STYLE_ITALIC, "LRG_TEXT_STYLE_ITALIC", "italic" },
            { LRG_TEXT_STYLE_UNDERLINE, "LRG_TEXT_STYLE_UNDERLINE", "underline" },
            { LRG_TEXT_STYLE_STRIKETHROUGH, "LRG_TEXT_STYLE_STRIKETHROUGH", "strikethrough" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_flags_register_static (g_intern_static_string ("LrgTextStyle"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_text_effect_type_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_TEXT_EFFECT_NONE, "LRG_TEXT_EFFECT_NONE", "none" },
            { LRG_TEXT_EFFECT_SHAKE, "LRG_TEXT_EFFECT_SHAKE", "shake" },
            { LRG_TEXT_EFFECT_WAVE, "LRG_TEXT_EFFECT_WAVE", "wave" },
            { LRG_TEXT_EFFECT_RAINBOW, "LRG_TEXT_EFFECT_RAINBOW", "rainbow" },
            { LRG_TEXT_EFFECT_TYPEWRITER, "LRG_TEXT_EFFECT_TYPEWRITER", "typewriter" },
            { LRG_TEXT_EFFECT_FADE_IN, "LRG_TEXT_EFFECT_FADE_IN", "fade-in" },
            { LRG_TEXT_EFFECT_PULSE, "LRG_TEXT_EFFECT_PULSE", "pulse" },
            { LRG_TEXT_EFFECT_CUSTOM, "LRG_TEXT_EFFECT_CUSTOM", "custom" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgTextEffectType"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_text_direction_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_TEXT_DIRECTION_LTR, "LRG_TEXT_DIRECTION_LTR", "ltr" },
            { LRG_TEXT_DIRECTION_RTL, "LRG_TEXT_DIRECTION_RTL", "rtl" },
            { LRG_TEXT_DIRECTION_AUTO, "LRG_TEXT_DIRECTION_AUTO", "auto" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgTextDirection"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

/* ==========================================================================
 * Video Playback Quarks and GTypes (Phase 3)
 * ========================================================================== */

/**
 * lrg_video_error_quark:
 *
 * Gets the error quark for video playback errors.
 *
 * Returns: the error quark
 */
GQuark
lrg_video_error_quark (void)
{
    return g_quark_from_static_string ("lrg-video-error-quark");
}

GType
lrg_video_error_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_VIDEO_ERROR_FAILED, "LRG_VIDEO_ERROR_FAILED", "failed" },
            { LRG_VIDEO_ERROR_NOT_FOUND, "LRG_VIDEO_ERROR_NOT_FOUND", "not-found" },
            { LRG_VIDEO_ERROR_FORMAT, "LRG_VIDEO_ERROR_FORMAT", "format" },
            { LRG_VIDEO_ERROR_CODEC, "LRG_VIDEO_ERROR_CODEC", "codec" },
            { LRG_VIDEO_ERROR_DECODE, "LRG_VIDEO_ERROR_DECODE", "decode" },
            { LRG_VIDEO_ERROR_SEEK, "LRG_VIDEO_ERROR_SEEK", "seek" },
            { LRG_VIDEO_ERROR_AUDIO, "LRG_VIDEO_ERROR_AUDIO", "audio" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgVideoError"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_video_state_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_VIDEO_STATE_STOPPED, "LRG_VIDEO_STATE_STOPPED", "stopped" },
            { LRG_VIDEO_STATE_LOADING, "LRG_VIDEO_STATE_LOADING", "loading" },
            { LRG_VIDEO_STATE_PLAYING, "LRG_VIDEO_STATE_PLAYING", "playing" },
            { LRG_VIDEO_STATE_PAUSED, "LRG_VIDEO_STATE_PAUSED", "paused" },
            { LRG_VIDEO_STATE_FINISHED, "LRG_VIDEO_STATE_FINISHED", "finished" },
            { LRG_VIDEO_STATE_ERROR, "LRG_VIDEO_STATE_ERROR", "error" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgVideoState"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_subtitle_position_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_SUBTITLE_POSITION_BOTTOM, "LRG_SUBTITLE_POSITION_BOTTOM", "bottom" },
            { LRG_SUBTITLE_POSITION_TOP, "LRG_SUBTITLE_POSITION_TOP", "top" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgSubtitlePosition"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

/* ==========================================================================
 * Tutorial System Enums
 * ========================================================================== */

GType
lrg_tutorial_step_type_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_TUTORIAL_STEP_TEXT, "LRG_TUTORIAL_STEP_TEXT", "text" },
            { LRG_TUTORIAL_STEP_HIGHLIGHT, "LRG_TUTORIAL_STEP_HIGHLIGHT", "highlight" },
            { LRG_TUTORIAL_STEP_INPUT, "LRG_TUTORIAL_STEP_INPUT", "input" },
            { LRG_TUTORIAL_STEP_CONDITION, "LRG_TUTORIAL_STEP_CONDITION", "condition" },
            { LRG_TUTORIAL_STEP_DELAY, "LRG_TUTORIAL_STEP_DELAY", "delay" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgTutorialStepType"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_tutorial_state_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_TUTORIAL_STATE_INACTIVE, "LRG_TUTORIAL_STATE_INACTIVE", "inactive" },
            { LRG_TUTORIAL_STATE_ACTIVE, "LRG_TUTORIAL_STATE_ACTIVE", "active" },
            { LRG_TUTORIAL_STATE_PAUSED, "LRG_TUTORIAL_STATE_PAUSED", "paused" },
            { LRG_TUTORIAL_STATE_COMPLETED, "LRG_TUTORIAL_STATE_COMPLETED", "completed" },
            { LRG_TUTORIAL_STATE_SKIPPED, "LRG_TUTORIAL_STATE_SKIPPED", "skipped" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgTutorialState"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_highlight_style_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_HIGHLIGHT_STYLE_OUTLINE, "LRG_HIGHLIGHT_STYLE_OUTLINE", "outline" },
            { LRG_HIGHLIGHT_STYLE_GLOW, "LRG_HIGHLIGHT_STYLE_GLOW", "glow" },
            { LRG_HIGHLIGHT_STYLE_DARKEN_OTHERS, "LRG_HIGHLIGHT_STYLE_DARKEN_OTHERS", "darken-others" },
            { LRG_HIGHLIGHT_STYLE_SPOTLIGHT, "LRG_HIGHLIGHT_STYLE_SPOTLIGHT", "spotlight" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgHighlightStyle"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_arrow_direction_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_ARROW_DIRECTION_UP, "LRG_ARROW_DIRECTION_UP", "up" },
            { LRG_ARROW_DIRECTION_DOWN, "LRG_ARROW_DIRECTION_DOWN", "down" },
            { LRG_ARROW_DIRECTION_LEFT, "LRG_ARROW_DIRECTION_LEFT", "left" },
            { LRG_ARROW_DIRECTION_RIGHT, "LRG_ARROW_DIRECTION_RIGHT", "right" },
            { LRG_ARROW_DIRECTION_AUTO, "LRG_ARROW_DIRECTION_AUTO", "auto" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgArrowDirection"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_input_device_type_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_INPUT_DEVICE_KEYBOARD, "LRG_INPUT_DEVICE_KEYBOARD", "keyboard" },
            { LRG_INPUT_DEVICE_MOUSE, "LRG_INPUT_DEVICE_MOUSE", "mouse" },
            { LRG_INPUT_DEVICE_GAMEPAD, "LRG_INPUT_DEVICE_GAMEPAD", "gamepad" },
            { LRG_INPUT_DEVICE_TOUCH, "LRG_INPUT_DEVICE_TOUCH", "touch" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgInputDeviceType"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_gamepad_style_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_GAMEPAD_STYLE_XBOX, "LRG_GAMEPAD_STYLE_XBOX", "xbox" },
            { LRG_GAMEPAD_STYLE_PLAYSTATION, "LRG_GAMEPAD_STYLE_PLAYSTATION", "playstation" },
            { LRG_GAMEPAD_STYLE_NINTENDO, "LRG_GAMEPAD_STYLE_NINTENDO", "nintendo" },
            { LRG_GAMEPAD_STYLE_GENERIC, "LRG_GAMEPAD_STYLE_GENERIC", "generic" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgGamepadStyle"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

/* ==========================================================================
 * Phase 4: Tween System Enums
 * ========================================================================== */

GType
lrg_easing_type_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_EASING_LINEAR, "LRG_EASING_LINEAR", "linear" },
            { LRG_EASING_EASE_IN_QUAD, "LRG_EASING_EASE_IN_QUAD", "ease-in-quad" },
            { LRG_EASING_EASE_OUT_QUAD, "LRG_EASING_EASE_OUT_QUAD", "ease-out-quad" },
            { LRG_EASING_EASE_IN_OUT_QUAD, "LRG_EASING_EASE_IN_OUT_QUAD", "ease-in-out-quad" },
            { LRG_EASING_EASE_IN_CUBIC, "LRG_EASING_EASE_IN_CUBIC", "ease-in-cubic" },
            { LRG_EASING_EASE_OUT_CUBIC, "LRG_EASING_EASE_OUT_CUBIC", "ease-out-cubic" },
            { LRG_EASING_EASE_IN_OUT_CUBIC, "LRG_EASING_EASE_IN_OUT_CUBIC", "ease-in-out-cubic" },
            { LRG_EASING_EASE_IN_QUART, "LRG_EASING_EASE_IN_QUART", "ease-in-quart" },
            { LRG_EASING_EASE_OUT_QUART, "LRG_EASING_EASE_OUT_QUART", "ease-out-quart" },
            { LRG_EASING_EASE_IN_OUT_QUART, "LRG_EASING_EASE_IN_OUT_QUART", "ease-in-out-quart" },
            { LRG_EASING_EASE_IN_QUINT, "LRG_EASING_EASE_IN_QUINT", "ease-in-quint" },
            { LRG_EASING_EASE_OUT_QUINT, "LRG_EASING_EASE_OUT_QUINT", "ease-out-quint" },
            { LRG_EASING_EASE_IN_OUT_QUINT, "LRG_EASING_EASE_IN_OUT_QUINT", "ease-in-out-quint" },
            { LRG_EASING_EASE_IN_SINE, "LRG_EASING_EASE_IN_SINE", "ease-in-sine" },
            { LRG_EASING_EASE_OUT_SINE, "LRG_EASING_EASE_OUT_SINE", "ease-out-sine" },
            { LRG_EASING_EASE_IN_OUT_SINE, "LRG_EASING_EASE_IN_OUT_SINE", "ease-in-out-sine" },
            { LRG_EASING_EASE_IN_EXPO, "LRG_EASING_EASE_IN_EXPO", "ease-in-expo" },
            { LRG_EASING_EASE_OUT_EXPO, "LRG_EASING_EASE_OUT_EXPO", "ease-out-expo" },
            { LRG_EASING_EASE_IN_OUT_EXPO, "LRG_EASING_EASE_IN_OUT_EXPO", "ease-in-out-expo" },
            { LRG_EASING_EASE_IN_CIRC, "LRG_EASING_EASE_IN_CIRC", "ease-in-circ" },
            { LRG_EASING_EASE_OUT_CIRC, "LRG_EASING_EASE_OUT_CIRC", "ease-out-circ" },
            { LRG_EASING_EASE_IN_OUT_CIRC, "LRG_EASING_EASE_IN_OUT_CIRC", "ease-in-out-circ" },
            { LRG_EASING_EASE_IN_BACK, "LRG_EASING_EASE_IN_BACK", "ease-in-back" },
            { LRG_EASING_EASE_OUT_BACK, "LRG_EASING_EASE_OUT_BACK", "ease-out-back" },
            { LRG_EASING_EASE_IN_OUT_BACK, "LRG_EASING_EASE_IN_OUT_BACK", "ease-in-out-back" },
            { LRG_EASING_EASE_IN_ELASTIC, "LRG_EASING_EASE_IN_ELASTIC", "ease-in-elastic" },
            { LRG_EASING_EASE_OUT_ELASTIC, "LRG_EASING_EASE_OUT_ELASTIC", "ease-out-elastic" },
            { LRG_EASING_EASE_IN_OUT_ELASTIC, "LRG_EASING_EASE_IN_OUT_ELASTIC", "ease-in-out-elastic" },
            { LRG_EASING_EASE_IN_BOUNCE, "LRG_EASING_EASE_IN_BOUNCE", "ease-in-bounce" },
            { LRG_EASING_EASE_OUT_BOUNCE, "LRG_EASING_EASE_OUT_BOUNCE", "ease-out-bounce" },
            { LRG_EASING_EASE_IN_OUT_BOUNCE, "LRG_EASING_EASE_IN_OUT_BOUNCE", "ease-in-out-bounce" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgEasingType"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_tween_loop_mode_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_TWEEN_LOOP_RESTART, "LRG_TWEEN_LOOP_RESTART", "restart" },
            { LRG_TWEEN_LOOP_PING_PONG, "LRG_TWEEN_LOOP_PING_PONG", "ping-pong" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgTweenLoopMode"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_tween_state_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_TWEEN_STATE_IDLE, "LRG_TWEEN_STATE_IDLE", "idle" },
            { LRG_TWEEN_STATE_RUNNING, "LRG_TWEEN_STATE_RUNNING", "running" },
            { LRG_TWEEN_STATE_PAUSED, "LRG_TWEEN_STATE_PAUSED", "paused" },
            { LRG_TWEEN_STATE_FINISHED, "LRG_TWEEN_STATE_FINISHED", "finished" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgTweenState"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

/* ==========================================================================
 * Phase 4: Transition System Enums
 * ========================================================================== */

GType
lrg_transition_state_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_TRANSITION_STATE_IDLE, "LRG_TRANSITION_STATE_IDLE", "idle" },
            { LRG_TRANSITION_STATE_OUT, "LRG_TRANSITION_STATE_OUT", "out" },
            { LRG_TRANSITION_STATE_HOLD, "LRG_TRANSITION_STATE_HOLD", "hold" },
            { LRG_TRANSITION_STATE_IN, "LRG_TRANSITION_STATE_IN", "in" },
            { LRG_TRANSITION_STATE_COMPLETE, "LRG_TRANSITION_STATE_COMPLETE", "complete" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgTransitionState"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_transition_direction_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_TRANSITION_DIRECTION_LEFT, "LRG_TRANSITION_DIRECTION_LEFT", "left" },
            { LRG_TRANSITION_DIRECTION_RIGHT, "LRG_TRANSITION_DIRECTION_RIGHT", "right" },
            { LRG_TRANSITION_DIRECTION_UP, "LRG_TRANSITION_DIRECTION_UP", "up" },
            { LRG_TRANSITION_DIRECTION_DOWN, "LRG_TRANSITION_DIRECTION_DOWN", "down" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgTransitionDirection"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_slide_mode_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_SLIDE_MODE_PUSH, "LRG_SLIDE_MODE_PUSH", "push" },
            { LRG_SLIDE_MODE_COVER, "LRG_SLIDE_MODE_COVER", "cover" },
            { LRG_SLIDE_MODE_REVEAL, "LRG_SLIDE_MODE_REVEAL", "reveal" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgSlideMode"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_zoom_direction_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_ZOOM_DIRECTION_IN, "LRG_ZOOM_DIRECTION_IN", "in" },
            { LRG_ZOOM_DIRECTION_OUT, "LRG_ZOOM_DIRECTION_OUT", "out" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgZoomDirection"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

/* ==========================================================================
 * Phase 4: Trigger2D System Enums
 * ========================================================================== */

GType
lrg_trigger2d_shape_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_TRIGGER2D_SHAPE_RECTANGLE, "LRG_TRIGGER2D_SHAPE_RECTANGLE", "rectangle" },
            { LRG_TRIGGER2D_SHAPE_CIRCLE, "LRG_TRIGGER2D_SHAPE_CIRCLE", "circle" },
            { LRG_TRIGGER2D_SHAPE_POLYGON, "LRG_TRIGGER2D_SHAPE_POLYGON", "polygon" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgTrigger2DShape"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_trigger2d_event_type_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_TRIGGER2D_EVENT_ENTER, "LRG_TRIGGER2D_EVENT_ENTER", "enter" },
            { LRG_TRIGGER2D_EVENT_STAY, "LRG_TRIGGER2D_EVENT_STAY", "stay" },
            { LRG_TRIGGER2D_EVENT_EXIT, "LRG_TRIGGER2D_EVENT_EXIT", "exit" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgTrigger2DEventType"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

/* ==========================================================================
 * Phase 4: Atlas System Enums
 * ========================================================================== */

GType
lrg_sprite_sheet_format_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_SPRITE_SHEET_FORMAT_GRID, "LRG_SPRITE_SHEET_FORMAT_GRID", "grid" },
            { LRG_SPRITE_SHEET_FORMAT_ASEPRITE, "LRG_SPRITE_SHEET_FORMAT_ASEPRITE", "aseprite" },
            { LRG_SPRITE_SHEET_FORMAT_TEXTUREPACKER, "LRG_SPRITE_SHEET_FORMAT_TEXTUREPACKER", "texturepacker" },
            { LRG_SPRITE_SHEET_FORMAT_LIBREGNUM, "LRG_SPRITE_SHEET_FORMAT_LIBREGNUM", "libregnum" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgSpriteSheetFormat"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_atlas_pack_method_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_ATLAS_PACK_METHOD_SHELF, "LRG_ATLAS_PACK_METHOD_SHELF", "shelf" },
            { LRG_ATLAS_PACK_METHOD_MAXRECTS, "LRG_ATLAS_PACK_METHOD_MAXRECTS", "maxrects" },
            { LRG_ATLAS_PACK_METHOD_GUILLOTINE, "LRG_ATLAS_PACK_METHOD_GUILLOTINE", "guillotine" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgAtlasPackMethod"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_nine_slice_mode_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_NINE_SLICE_MODE_STRETCH, "LRG_NINE_SLICE_MODE_STRETCH", "stretch" },
            { LRG_NINE_SLICE_MODE_TILE, "LRG_NINE_SLICE_MODE_TILE", "tile" },
            { LRG_NINE_SLICE_MODE_TILE_FIT, "LRG_NINE_SLICE_MODE_TILE_FIT", "tile-fit" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgNineSliceMode"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

/* ==========================================================================
 * Phase 4: Weather System Enums
 * ========================================================================== */

GType
lrg_fog_type_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_FOG_TYPE_UNIFORM, "LRG_FOG_TYPE_UNIFORM", "uniform" },
            { LRG_FOG_TYPE_LINEAR, "LRG_FOG_TYPE_LINEAR", "linear" },
            { LRG_FOG_TYPE_EXPONENTIAL, "LRG_FOG_TYPE_EXPONENTIAL", "exponential" },
            { LRG_FOG_TYPE_HEIGHT, "LRG_FOG_TYPE_HEIGHT", "height" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgFogType"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_weather_space_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_WEATHER_SPACE_SCREEN, "LRG_WEATHER_SPACE_SCREEN", "screen" },
            { LRG_WEATHER_SPACE_WORLD, "LRG_WEATHER_SPACE_WORLD", "world" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgWeatherSpace"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

/* ==========================================================================
 * Phase 4: Lighting System Enums
 * ========================================================================== */

GType
lrg_light_falloff_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_LIGHT_FALLOFF_NONE, "LRG_LIGHT_FALLOFF_NONE", "none" },
            { LRG_LIGHT_FALLOFF_LINEAR, "LRG_LIGHT_FALLOFF_LINEAR", "linear" },
            { LRG_LIGHT_FALLOFF_QUADRATIC, "LRG_LIGHT_FALLOFF_QUADRATIC", "quadratic" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgLightFalloff"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_light_blend_mode_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_LIGHT_BLEND_MULTIPLY, "LRG_LIGHT_BLEND_MULTIPLY", "multiply" },
            { LRG_LIGHT_BLEND_ADDITIVE, "LRG_LIGHT_BLEND_ADDITIVE", "additive" },
            { LRG_LIGHT_BLEND_SOFT, "LRG_LIGHT_BLEND_SOFT", "soft" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgLightBlendMode"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_shadow_method_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_SHADOW_METHOD_RAY_CAST, "LRG_SHADOW_METHOD_RAY_CAST", "ray-cast" },
            { LRG_SHADOW_METHOD_GEOMETRY, "LRG_SHADOW_METHOD_GEOMETRY", "geometry" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgShadowMethod"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

/* ==========================================================================
 * Analytics Module (Phase 5)
 * ========================================================================== */

/**
 * lrg_analytics_error_quark:
 *
 * Gets the error quark for analytics errors.
 *
 * Returns: the error quark
 */
GQuark
lrg_analytics_error_quark (void)
{
    return g_quark_from_static_string ("lrg-analytics-error-quark");
}

GType
lrg_analytics_error_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_ANALYTICS_ERROR_FAILED, "LRG_ANALYTICS_ERROR_FAILED", "failed" },
            { LRG_ANALYTICS_ERROR_NETWORK, "LRG_ANALYTICS_ERROR_NETWORK", "network" },
            { LRG_ANALYTICS_ERROR_CONSENT, "LRG_ANALYTICS_ERROR_CONSENT", "consent" },
            { LRG_ANALYTICS_ERROR_DISABLED, "LRG_ANALYTICS_ERROR_DISABLED", "disabled" },
            { LRG_ANALYTICS_ERROR_BACKEND, "LRG_ANALYTICS_ERROR_BACKEND", "backend" },
            { LRG_ANALYTICS_ERROR_SERIALIZE, "LRG_ANALYTICS_ERROR_SERIALIZE", "serialize" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgAnalyticsError"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_analytics_format_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_ANALYTICS_FORMAT_JSON, "LRG_ANALYTICS_FORMAT_JSON", "json" },
            { LRG_ANALYTICS_FORMAT_YAML, "LRG_ANALYTICS_FORMAT_YAML", "yaml" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgAnalyticsFormat"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

/* ==========================================================================
 * Achievement Module (Phase 5)
 * ========================================================================== */

/**
 * lrg_achievement_error_quark:
 *
 * Gets the error quark for achievement errors.
 *
 * Returns: the error quark
 */
GQuark
lrg_achievement_error_quark (void)
{
    return g_quark_from_static_string ("lrg-achievement-error-quark");
}

GType
lrg_achievement_error_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_ACHIEVEMENT_ERROR_FAILED, "LRG_ACHIEVEMENT_ERROR_FAILED", "failed" },
            { LRG_ACHIEVEMENT_ERROR_NOT_FOUND, "LRG_ACHIEVEMENT_ERROR_NOT_FOUND", "not-found" },
            { LRG_ACHIEVEMENT_ERROR_ALREADY_UNLOCKED, "LRG_ACHIEVEMENT_ERROR_ALREADY_UNLOCKED", "already-unlocked" },
            { LRG_ACHIEVEMENT_ERROR_SAVE, "LRG_ACHIEVEMENT_ERROR_SAVE", "save" },
            { LRG_ACHIEVEMENT_ERROR_LOAD, "LRG_ACHIEVEMENT_ERROR_LOAD", "load" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgAchievementError"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_notification_position_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_NOTIFICATION_POSITION_TOP_LEFT, "LRG_NOTIFICATION_POSITION_TOP_LEFT", "top-left" },
            { LRG_NOTIFICATION_POSITION_TOP_CENTER, "LRG_NOTIFICATION_POSITION_TOP_CENTER", "top-center" },
            { LRG_NOTIFICATION_POSITION_TOP_RIGHT, "LRG_NOTIFICATION_POSITION_TOP_RIGHT", "top-right" },
            { LRG_NOTIFICATION_POSITION_BOTTOM_LEFT, "LRG_NOTIFICATION_POSITION_BOTTOM_LEFT", "bottom-left" },
            { LRG_NOTIFICATION_POSITION_BOTTOM_CENTER, "LRG_NOTIFICATION_POSITION_BOTTOM_CENTER", "bottom-center" },
            { LRG_NOTIFICATION_POSITION_BOTTOM_RIGHT, "LRG_NOTIFICATION_POSITION_BOTTOM_RIGHT", "bottom-right" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgNotificationPosition"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

/* ==========================================================================
 * Photo Mode Module (Phase 5)
 * ========================================================================== */

/**
 * lrg_photo_mode_error_quark:
 *
 * Gets the error quark for photo mode errors.
 *
 * Returns: the error quark
 */
GQuark
lrg_photo_mode_error_quark (void)
{
    return g_quark_from_static_string ("lrg-photo-mode-error-quark");
}

GType
lrg_photo_mode_error_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_PHOTO_MODE_ERROR_FAILED, "LRG_PHOTO_MODE_ERROR_FAILED", "failed" },
            { LRG_PHOTO_MODE_ERROR_CAPTURE, "LRG_PHOTO_MODE_ERROR_CAPTURE", "capture" },
            { LRG_PHOTO_MODE_ERROR_SAVE, "LRG_PHOTO_MODE_ERROR_SAVE", "save" },
            { LRG_PHOTO_MODE_ERROR_INVALID_FORMAT, "LRG_PHOTO_MODE_ERROR_INVALID_FORMAT", "invalid-format" },
            { LRG_PHOTO_MODE_ERROR_ALREADY_ACTIVE, "LRG_PHOTO_MODE_ERROR_ALREADY_ACTIVE", "already-active" },
            { LRG_PHOTO_MODE_ERROR_NOT_ACTIVE, "LRG_PHOTO_MODE_ERROR_NOT_ACTIVE", "not-active" },
            { LRG_PHOTO_MODE_ERROR_BUSY, "LRG_PHOTO_MODE_ERROR_BUSY", "busy" },
            { LRG_PHOTO_MODE_ERROR_INVALID_ARGUMENT, "LRG_PHOTO_MODE_ERROR_INVALID_ARGUMENT", "invalid-argument" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgPhotoModeError"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_screenshot_format_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_SCREENSHOT_FORMAT_PNG, "LRG_SCREENSHOT_FORMAT_PNG", "png" },
            { LRG_SCREENSHOT_FORMAT_JPG, "LRG_SCREENSHOT_FORMAT_JPG", "jpg" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgScreenshotFormat"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_photo_camera_mode_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_PHOTO_CAMERA_MODE_FREE, "LRG_PHOTO_CAMERA_MODE_FREE", "free" },
            { LRG_PHOTO_CAMERA_MODE_ORBIT, "LRG_PHOTO_CAMERA_MODE_ORBIT", "orbit" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgPhotoCameraMode"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_photo_preset_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_PHOTO_PRESET_NONE, "LRG_PHOTO_PRESET_NONE", "none" },
            { LRG_PHOTO_PRESET_VIVID, "LRG_PHOTO_PRESET_VIVID", "vivid" },
            { LRG_PHOTO_PRESET_NOIR, "LRG_PHOTO_PRESET_NOIR", "noir" },
            { LRG_PHOTO_PRESET_SEPIA, "LRG_PHOTO_PRESET_SEPIA", "sepia" },
            { LRG_PHOTO_PRESET_FADED, "LRG_PHOTO_PRESET_FADED", "faded" },
            { LRG_PHOTO_PRESET_WARM, "LRG_PHOTO_PRESET_WARM", "warm" },
            { LRG_PHOTO_PRESET_COOL, "LRG_PHOTO_PRESET_COOL", "cool" },
            { LRG_PHOTO_PRESET_DRAMATIC, "LRG_PHOTO_PRESET_DRAMATIC", "dramatic" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgPhotoPreset"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_photo_frame_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_PHOTO_FRAME_NONE, "LRG_PHOTO_FRAME_NONE", "none" },
            { LRG_PHOTO_FRAME_THIN, "LRG_PHOTO_FRAME_THIN", "thin" },
            { LRG_PHOTO_FRAME_WIDE, "LRG_PHOTO_FRAME_WIDE", "wide" },
            { LRG_PHOTO_FRAME_POLAROID, "LRG_PHOTO_FRAME_POLAROID", "polaroid" },
            { LRG_PHOTO_FRAME_CINEMA, "LRG_PHOTO_FRAME_CINEMA", "cinema" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgPhotoFrame"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_photo_grid_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_PHOTO_GRID_NONE, "LRG_PHOTO_GRID_NONE", "none" },
            { LRG_PHOTO_GRID_THIRDS, "LRG_PHOTO_GRID_THIRDS", "thirds" },
            { LRG_PHOTO_GRID_GOLDEN, "LRG_PHOTO_GRID_GOLDEN", "golden" },
            { LRG_PHOTO_GRID_CENTER, "LRG_PHOTO_GRID_CENTER", "center" },
            { LRG_PHOTO_GRID_DIAGONALS, "LRG_PHOTO_GRID_DIAGONALS", "diagonals" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgPhotoGrid"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

/* ==========================================================================
 * Steam Workshop Module (Phase 5)
 * ========================================================================== */

GQuark
lrg_workshop_error_quark (void)
{
    return g_quark_from_static_string ("lrg-workshop-error-quark");
}

GType
lrg_workshop_error_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_WORKSHOP_ERROR_FAILED, "LRG_WORKSHOP_ERROR_FAILED", "failed" },
            { LRG_WORKSHOP_ERROR_NOT_AVAILABLE, "LRG_WORKSHOP_ERROR_NOT_AVAILABLE", "not-available" },
            { LRG_WORKSHOP_ERROR_QUERY, "LRG_WORKSHOP_ERROR_QUERY", "query" },
            { LRG_WORKSHOP_ERROR_SUBSCRIBE, "LRG_WORKSHOP_ERROR_SUBSCRIBE", "subscribe" },
            { LRG_WORKSHOP_ERROR_DOWNLOAD, "LRG_WORKSHOP_ERROR_DOWNLOAD", "download" },
            { LRG_WORKSHOP_ERROR_UPDATE, "LRG_WORKSHOP_ERROR_UPDATE", "update" },
            { LRG_WORKSHOP_ERROR_CREATE, "LRG_WORKSHOP_ERROR_CREATE", "create" },
            { LRG_WORKSHOP_ERROR_DELETE, "LRG_WORKSHOP_ERROR_DELETE", "delete" },
            { LRG_WORKSHOP_ERROR_BUSY, "LRG_WORKSHOP_ERROR_BUSY", "busy" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgWorkshopError"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

/* ============================================================================
 * Demo Module Enums
 * ========================================================================== */

GType
lrg_demo_end_reason_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_DEMO_END_REASON_TIME_LIMIT, "LRG_DEMO_END_REASON_TIME_LIMIT", "time-limit" },
            { LRG_DEMO_END_REASON_CONTENT_COMPLETE, "LRG_DEMO_END_REASON_CONTENT_COMPLETE", "content-complete" },
            { LRG_DEMO_END_REASON_MANUAL, "LRG_DEMO_END_REASON_MANUAL", "manual" },
            { LRG_DEMO_END_REASON_UPGRADED, "LRG_DEMO_END_REASON_UPGRADED", "upgraded" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgDemoEndReason"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GQuark
lrg_demo_error_quark (void)
{
    return g_quark_from_static_string ("lrg-demo-error-quark");
}

GType
lrg_demo_error_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_DEMO_ERROR_FAILED, "LRG_DEMO_ERROR_FAILED", "failed" },
            { LRG_DEMO_ERROR_CONTENT_GATED, "LRG_DEMO_ERROR_CONTENT_GATED", "content-gated" },
            { LRG_DEMO_ERROR_TIME_EXPIRED, "LRG_DEMO_ERROR_TIME_EXPIRED", "time-expired" },
            { LRG_DEMO_ERROR_SAVE_LOCKED, "LRG_DEMO_ERROR_SAVE_LOCKED", "save-locked" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgDemoError"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

/* ============================================================================
 * VR Module Enums
 * ========================================================================== */

GType
lrg_vr_eye_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_VR_EYE_LEFT, "LRG_VR_EYE_LEFT", "left" },
            { LRG_VR_EYE_RIGHT, "LRG_VR_EYE_RIGHT", "right" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgVREye"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_vr_hand_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_VR_HAND_LEFT, "LRG_VR_HAND_LEFT", "left" },
            { LRG_VR_HAND_RIGHT, "LRG_VR_HAND_RIGHT", "right" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgVRHand"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_vr_controller_button_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GFlagsValue values[] = {
            { LRG_VR_CONTROLLER_BUTTON_SYSTEM, "LRG_VR_CONTROLLER_BUTTON_SYSTEM", "system" },
            { LRG_VR_CONTROLLER_BUTTON_MENU, "LRG_VR_CONTROLLER_BUTTON_MENU", "menu" },
            { LRG_VR_CONTROLLER_BUTTON_GRIP, "LRG_VR_CONTROLLER_BUTTON_GRIP", "grip" },
            { LRG_VR_CONTROLLER_BUTTON_TRIGGER, "LRG_VR_CONTROLLER_BUTTON_TRIGGER", "trigger" },
            { LRG_VR_CONTROLLER_BUTTON_TOUCHPAD, "LRG_VR_CONTROLLER_BUTTON_TOUCHPAD", "touchpad" },
            { LRG_VR_CONTROLLER_BUTTON_THUMBSTICK, "LRG_VR_CONTROLLER_BUTTON_THUMBSTICK", "thumbstick" },
            { LRG_VR_CONTROLLER_BUTTON_A, "LRG_VR_CONTROLLER_BUTTON_A", "a" },
            { LRG_VR_CONTROLLER_BUTTON_B, "LRG_VR_CONTROLLER_BUTTON_B", "b" },
            { LRG_VR_CONTROLLER_BUTTON_X, "LRG_VR_CONTROLLER_BUTTON_X", "x" },
            { LRG_VR_CONTROLLER_BUTTON_Y, "LRG_VR_CONTROLLER_BUTTON_Y", "y" },
            { LRG_VR_CONTROLLER_BUTTON_BUMPER, "LRG_VR_CONTROLLER_BUTTON_BUMPER", "bumper" },
            { LRG_VR_CONTROLLER_BUTTON_DPAD_UP, "LRG_VR_CONTROLLER_BUTTON_DPAD_UP", "dpad-up" },
            { LRG_VR_CONTROLLER_BUTTON_DPAD_DOWN, "LRG_VR_CONTROLLER_BUTTON_DPAD_DOWN", "dpad-down" },
            { LRG_VR_CONTROLLER_BUTTON_DPAD_LEFT, "LRG_VR_CONTROLLER_BUTTON_DPAD_LEFT", "dpad-left" },
            { LRG_VR_CONTROLLER_BUTTON_DPAD_RIGHT, "LRG_VR_CONTROLLER_BUTTON_DPAD_RIGHT", "dpad-right" },
            { LRG_VR_CONTROLLER_BUTTON_VIEW, "LRG_VR_CONTROLLER_BUTTON_VIEW", "view" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_flags_register_static (g_intern_static_string ("LrgVRControllerButton"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_vr_turn_mode_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_VR_TURN_MODE_SMOOTH, "LRG_VR_TURN_MODE_SMOOTH", "smooth" },
            { LRG_VR_TURN_MODE_SNAP, "LRG_VR_TURN_MODE_SNAP", "snap" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgVRTurnMode"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_vr_locomotion_mode_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_VR_LOCOMOTION_SMOOTH, "LRG_VR_LOCOMOTION_SMOOTH", "smooth" },
            { LRG_VR_LOCOMOTION_TELEPORT, "LRG_VR_LOCOMOTION_TELEPORT", "teleport" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgVRLocomotionMode"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GQuark
lrg_vr_error_quark (void)
{
    return g_quark_from_static_string ("lrg-vr-error-quark");
}

GType
lrg_vr_error_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_VR_ERROR_FAILED, "LRG_VR_ERROR_FAILED", "failed" },
            { LRG_VR_ERROR_NOT_AVAILABLE, "LRG_VR_ERROR_NOT_AVAILABLE", "not-available" },
            { LRG_VR_ERROR_HMD_NOT_FOUND, "LRG_VR_ERROR_HMD_NOT_FOUND", "hmd-not-found" },
            { LRG_VR_ERROR_COMPOSITOR, "LRG_VR_ERROR_COMPOSITOR", "compositor" },
            { LRG_VR_ERROR_TRACKING, "LRG_VR_ERROR_TRACKING", "tracking" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgVRError"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

/* =============================================================================
 * Deckbuilder Enums
 * =============================================================================
 */

GType
lrg_card_type_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_CARD_TYPE_ATTACK, "LRG_CARD_TYPE_ATTACK", "attack" },
            { LRG_CARD_TYPE_SKILL, "LRG_CARD_TYPE_SKILL", "skill" },
            { LRG_CARD_TYPE_POWER, "LRG_CARD_TYPE_POWER", "power" },
            { LRG_CARD_TYPE_STATUS, "LRG_CARD_TYPE_STATUS", "status" },
            { LRG_CARD_TYPE_CURSE, "LRG_CARD_TYPE_CURSE", "curse" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgCardType"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_card_rarity_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_CARD_RARITY_STARTER, "LRG_CARD_RARITY_STARTER", "starter" },
            { LRG_CARD_RARITY_COMMON, "LRG_CARD_RARITY_COMMON", "common" },
            { LRG_CARD_RARITY_UNCOMMON, "LRG_CARD_RARITY_UNCOMMON", "uncommon" },
            { LRG_CARD_RARITY_RARE, "LRG_CARD_RARITY_RARE", "rare" },
            { LRG_CARD_RARITY_SPECIAL, "LRG_CARD_RARITY_SPECIAL", "special" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgCardRarity"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_card_target_type_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_CARD_TARGET_NONE, "LRG_CARD_TARGET_NONE", "none" },
            { LRG_CARD_TARGET_SELF, "LRG_CARD_TARGET_SELF", "self" },
            { LRG_CARD_TARGET_SINGLE_ENEMY, "LRG_CARD_TARGET_SINGLE_ENEMY", "single-enemy" },
            { LRG_CARD_TARGET_ALL_ENEMIES, "LRG_CARD_TARGET_ALL_ENEMIES", "all-enemies" },
            { LRG_CARD_TARGET_RANDOM_ENEMY, "LRG_CARD_TARGET_RANDOM_ENEMY", "random-enemy" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgCardTargetType"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_pile_position_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_PILE_POSITION_TOP, "LRG_PILE_POSITION_TOP", "top" },
            { LRG_PILE_POSITION_BOTTOM, "LRG_PILE_POSITION_BOTTOM", "bottom" },
            { LRG_PILE_POSITION_RANDOM, "LRG_PILE_POSITION_RANDOM", "random" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgPilePosition"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_card_zone_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_ZONE_DRAW, "LRG_ZONE_DRAW", "draw" },
            { LRG_ZONE_HAND, "LRG_ZONE_HAND", "hand" },
            { LRG_ZONE_DISCARD, "LRG_ZONE_DISCARD", "discard" },
            { LRG_ZONE_EXHAUST, "LRG_ZONE_EXHAUST", "exhaust" },
            { LRG_ZONE_PLAYED, "LRG_ZONE_PLAYED", "played" },
            { LRG_ZONE_LIMBO, "LRG_ZONE_LIMBO", "limbo" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgCardZone"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_card_upgrade_tier_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_CARD_UPGRADE_TIER_BASE, "LRG_CARD_UPGRADE_TIER_BASE", "base" },
            { LRG_CARD_UPGRADE_TIER_PLUS, "LRG_CARD_UPGRADE_TIER_PLUS", "plus" },
            { LRG_CARD_UPGRADE_TIER_PLUS_PLUS, "LRG_CARD_UPGRADE_TIER_PLUS_PLUS", "plus-plus" },
            { LRG_CARD_UPGRADE_TIER_ULTIMATE, "LRG_CARD_UPGRADE_TIER_ULTIMATE", "ultimate" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgCardUpgradeTier"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_card_keyword_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GFlagsValue values[] = {
            { LRG_CARD_KEYWORD_NONE, "LRG_CARD_KEYWORD_NONE", "none" },
            { LRG_CARD_KEYWORD_INNATE, "LRG_CARD_KEYWORD_INNATE", "innate" },
            { LRG_CARD_KEYWORD_RETAIN, "LRG_CARD_KEYWORD_RETAIN", "retain" },
            { LRG_CARD_KEYWORD_EXHAUST, "LRG_CARD_KEYWORD_EXHAUST", "exhaust" },
            { LRG_CARD_KEYWORD_ETHEREAL, "LRG_CARD_KEYWORD_ETHEREAL", "ethereal" },
            { LRG_CARD_KEYWORD_UNPLAYABLE, "LRG_CARD_KEYWORD_UNPLAYABLE", "unplayable" },
            { LRG_CARD_KEYWORD_X_COST, "LRG_CARD_KEYWORD_X_COST", "x-cost" },
            { LRG_CARD_KEYWORD_FRAGILE, "LRG_CARD_KEYWORD_FRAGILE", "fragile" },
            { LRG_CARD_KEYWORD_FLEETING, "LRG_CARD_KEYWORD_FLEETING", "fleeting" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_flags_register_static (g_intern_static_string ("LrgCardKeyword"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_card_suit_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_CARD_SUIT_NONE, "LRG_CARD_SUIT_NONE", "none" },
            { LRG_CARD_SUIT_SPADES, "LRG_CARD_SUIT_SPADES", "spades" },
            { LRG_CARD_SUIT_HEARTS, "LRG_CARD_SUIT_HEARTS", "hearts" },
            { LRG_CARD_SUIT_DIAMONDS, "LRG_CARD_SUIT_DIAMONDS", "diamonds" },
            { LRG_CARD_SUIT_CLUBS, "LRG_CARD_SUIT_CLUBS", "clubs" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgCardSuit"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_card_rank_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_CARD_RANK_NONE, "LRG_CARD_RANK_NONE", "none" },
            { LRG_CARD_RANK_ACE, "LRG_CARD_RANK_ACE", "ace" },
            { LRG_CARD_RANK_TWO, "LRG_CARD_RANK_TWO", "two" },
            { LRG_CARD_RANK_THREE, "LRG_CARD_RANK_THREE", "three" },
            { LRG_CARD_RANK_FOUR, "LRG_CARD_RANK_FOUR", "four" },
            { LRG_CARD_RANK_FIVE, "LRG_CARD_RANK_FIVE", "five" },
            { LRG_CARD_RANK_SIX, "LRG_CARD_RANK_SIX", "six" },
            { LRG_CARD_RANK_SEVEN, "LRG_CARD_RANK_SEVEN", "seven" },
            { LRG_CARD_RANK_EIGHT, "LRG_CARD_RANK_EIGHT", "eight" },
            { LRG_CARD_RANK_NINE, "LRG_CARD_RANK_NINE", "nine" },
            { LRG_CARD_RANK_TEN, "LRG_CARD_RANK_TEN", "ten" },
            { LRG_CARD_RANK_JACK, "LRG_CARD_RANK_JACK", "jack" },
            { LRG_CARD_RANK_QUEEN, "LRG_CARD_RANK_QUEEN", "queen" },
            { LRG_CARD_RANK_KING, "LRG_CARD_RANK_KING", "king" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgCardRank"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GQuark
lrg_deckbuilder_error_quark (void)
{
    return g_quark_from_static_string ("lrg-deckbuilder-error-quark");
}

GType
lrg_deckbuilder_error_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_DECKBUILDER_ERROR_FAILED, "LRG_DECKBUILDER_ERROR_FAILED", "failed" },
            { LRG_DECKBUILDER_ERROR_INSUFFICIENT_ENERGY, "LRG_DECKBUILDER_ERROR_INSUFFICIENT_ENERGY", "insufficient-energy" },
            { LRG_DECKBUILDER_ERROR_CARD_UNPLAYABLE, "LRG_DECKBUILDER_ERROR_CARD_UNPLAYABLE", "card-unplayable" },
            { LRG_DECKBUILDER_ERROR_INVALID_TARGET, "LRG_DECKBUILDER_ERROR_INVALID_TARGET", "invalid-target" },
            { LRG_DECKBUILDER_ERROR_COMBAT_NOT_ACTIVE, "LRG_DECKBUILDER_ERROR_COMBAT_NOT_ACTIVE", "combat-not-active" },
            { LRG_DECKBUILDER_ERROR_DECK_EMPTY, "LRG_DECKBUILDER_ERROR_DECK_EMPTY", "deck-empty" },
            { LRG_DECKBUILDER_ERROR_HAND_FULL, "LRG_DECKBUILDER_ERROR_HAND_FULL", "hand-full" },
            { LRG_DECKBUILDER_ERROR_INVALID_ZONE, "LRG_DECKBUILDER_ERROR_INVALID_ZONE", "invalid-zone" },
            { LRG_DECKBUILDER_ERROR_DECK_TOO_SMALL, "LRG_DECKBUILDER_ERROR_DECK_TOO_SMALL", "deck-too-small" },
            { LRG_DECKBUILDER_ERROR_DECK_TOO_LARGE, "LRG_DECKBUILDER_ERROR_DECK_TOO_LARGE", "deck-too-large" },
            { LRG_DECKBUILDER_ERROR_CARD_NOT_ALLOWED, "LRG_DECKBUILDER_ERROR_CARD_NOT_ALLOWED", "card-not-allowed" },
            { LRG_DECKBUILDER_ERROR_CARD_BANNED, "LRG_DECKBUILDER_ERROR_CARD_BANNED", "card-banned" },
            { LRG_DECKBUILDER_ERROR_CARD_LIMIT_EXCEEDED, "LRG_DECKBUILDER_ERROR_CARD_LIMIT_EXCEEDED", "card-limit-exceeded" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgDeckbuilderError"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_effect_flags_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GFlagsValue values[] = {
            { LRG_EFFECT_FLAG_NONE, "LRG_EFFECT_FLAG_NONE", "none" },
            { LRG_EFFECT_FLAG_UNBLOCKABLE, "LRG_EFFECT_FLAG_UNBLOCKABLE", "unblockable" },
            { LRG_EFFECT_FLAG_PIERCING, "LRG_EFFECT_FLAG_PIERCING", "piercing" },
            { LRG_EFFECT_FLAG_TRUE_DAMAGE, "LRG_EFFECT_FLAG_TRUE_DAMAGE", "true-damage" },
            { LRG_EFFECT_FLAG_HP_LOSS, "LRG_EFFECT_FLAG_HP_LOSS", "hp-loss" },
            { LRG_EFFECT_FLAG_LIFESTEAL, "LRG_EFFECT_FLAG_LIFESTEAL", "lifesteal" },
            { LRG_EFFECT_FLAG_AOE, "LRG_EFFECT_FLAG_AOE", "aoe" },
            { LRG_EFFECT_FLAG_DELAYED, "LRG_EFFECT_FLAG_DELAYED", "delayed" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_flags_register_static (g_intern_static_string ("LrgEffectFlags"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_combat_phase_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_COMBAT_PHASE_SETUP, "LRG_COMBAT_PHASE_SETUP", "setup" },
            { LRG_COMBAT_PHASE_PLAYER_START, "LRG_COMBAT_PHASE_PLAYER_START", "player-start" },
            { LRG_COMBAT_PHASE_PLAYER_PLAY, "LRG_COMBAT_PHASE_PLAYER_PLAY", "player-play" },
            { LRG_COMBAT_PHASE_PLAYER_END, "LRG_COMBAT_PHASE_PLAYER_END", "player-end" },
            { LRG_COMBAT_PHASE_ENEMY_TURN, "LRG_COMBAT_PHASE_ENEMY_TURN", "enemy-turn" },
            { LRG_COMBAT_PHASE_FINISHED, "LRG_COMBAT_PHASE_FINISHED", "finished" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgCombatPhase"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_intent_type_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_INTENT_UNKNOWN, "LRG_INTENT_UNKNOWN", "unknown" },
            { LRG_INTENT_ATTACK, "LRG_INTENT_ATTACK", "attack" },
            { LRG_INTENT_DEFEND, "LRG_INTENT_DEFEND", "defend" },
            { LRG_INTENT_BUFF, "LRG_INTENT_BUFF", "buff" },
            { LRG_INTENT_DEBUFF, "LRG_INTENT_DEBUFF", "debuff" },
            { LRG_INTENT_ATTACK_BUFF, "LRG_INTENT_ATTACK_BUFF", "attack-buff" },
            { LRG_INTENT_ATTACK_DEBUFF, "LRG_INTENT_ATTACK_DEBUFF", "attack-debuff" },
            { LRG_INTENT_STRONG_DEBUFF, "LRG_INTENT_STRONG_DEBUFF", "strong-debuff" },
            { LRG_INTENT_ESCAPE, "LRG_INTENT_ESCAPE", "escape" },
            { LRG_INTENT_SLEEP, "LRG_INTENT_SLEEP", "sleep" },
            { LRG_INTENT_STUN, "LRG_INTENT_STUN", "stun" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgIntentType"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_status_type_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_STATUS_TYPE_BUFF, "LRG_STATUS_TYPE_BUFF", "buff" },
            { LRG_STATUS_TYPE_DEBUFF, "LRG_STATUS_TYPE_DEBUFF", "debuff" },
            { LRG_STATUS_TYPE_NEUTRAL, "LRG_STATUS_TYPE_NEUTRAL", "neutral" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgStatusType"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_status_duration_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_STATUS_DURATION_COMBAT, "LRG_STATUS_DURATION_COMBAT", "combat" },
            { LRG_STATUS_DURATION_TURN, "LRG_STATUS_DURATION_TURN", "turn" },
            { LRG_STATUS_DURATION_ATTACK, "LRG_STATUS_DURATION_ATTACK", "attack" },
            { LRG_STATUS_DURATION_PERMANENT, "LRG_STATUS_DURATION_PERMANENT", "permanent" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgStatusDuration"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_relic_rarity_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_RELIC_RARITY_STARTER, "LRG_RELIC_RARITY_STARTER", "starter" },
            { LRG_RELIC_RARITY_COMMON, "LRG_RELIC_RARITY_COMMON", "common" },
            { LRG_RELIC_RARITY_UNCOMMON, "LRG_RELIC_RARITY_UNCOMMON", "uncommon" },
            { LRG_RELIC_RARITY_RARE, "LRG_RELIC_RARITY_RARE", "rare" },
            { LRG_RELIC_RARITY_BOSS, "LRG_RELIC_RARITY_BOSS", "boss" },
            { LRG_RELIC_RARITY_EVENT, "LRG_RELIC_RARITY_EVENT", "event" },
            { LRG_RELIC_RARITY_SHOP, "LRG_RELIC_RARITY_SHOP", "shop" },
            { LRG_RELIC_RARITY_SPECIAL, "LRG_RELIC_RARITY_SPECIAL", "special" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgRelicRarity"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_map_node_type_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_MAP_NODE_COMBAT, "LRG_MAP_NODE_COMBAT", "combat" },
            { LRG_MAP_NODE_ELITE, "LRG_MAP_NODE_ELITE", "elite" },
            { LRG_MAP_NODE_BOSS, "LRG_MAP_NODE_BOSS", "boss" },
            { LRG_MAP_NODE_EVENT, "LRG_MAP_NODE_EVENT", "event" },
            { LRG_MAP_NODE_SHOP, "LRG_MAP_NODE_SHOP", "shop" },
            { LRG_MAP_NODE_REST, "LRG_MAP_NODE_REST", "rest" },
            { LRG_MAP_NODE_TREASURE, "LRG_MAP_NODE_TREASURE", "treasure" },
            { LRG_MAP_NODE_MYSTERY, "LRG_MAP_NODE_MYSTERY", "mystery" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgMapNodeType"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_card_event_type_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_CARD_EVENT_COMBAT_START, "LRG_CARD_EVENT_COMBAT_START", "combat-start" },
            { LRG_CARD_EVENT_COMBAT_END, "LRG_CARD_EVENT_COMBAT_END", "combat-end" },
            { LRG_CARD_EVENT_TURN_START, "LRG_CARD_EVENT_TURN_START", "turn-start" },
            { LRG_CARD_EVENT_TURN_END, "LRG_CARD_EVENT_TURN_END", "turn-end" },
            { LRG_CARD_EVENT_CARD_DRAWN, "LRG_CARD_EVENT_CARD_DRAWN", "card-drawn" },
            { LRG_CARD_EVENT_CARD_PLAYED, "LRG_CARD_EVENT_CARD_PLAYED", "card-played" },
            { LRG_CARD_EVENT_CARD_DISCARDED, "LRG_CARD_EVENT_CARD_DISCARDED", "card-discarded" },
            { LRG_CARD_EVENT_CARD_EXHAUSTED, "LRG_CARD_EVENT_CARD_EXHAUSTED", "card-exhausted" },
            { LRG_CARD_EVENT_DAMAGE_DEALT, "LRG_CARD_EVENT_DAMAGE_DEALT", "damage-dealt" },
            { LRG_CARD_EVENT_DAMAGE_RECEIVED, "LRG_CARD_EVENT_DAMAGE_RECEIVED", "damage-received" },
            { LRG_CARD_EVENT_BLOCK_GAINED, "LRG_CARD_EVENT_BLOCK_GAINED", "block-gained" },
            { LRG_CARD_EVENT_HEAL, "LRG_CARD_EVENT_HEAL", "heal" },
            { LRG_CARD_EVENT_STATUS_APPLIED, "LRG_CARD_EVENT_STATUS_APPLIED", "status-applied" },
            { LRG_CARD_EVENT_STATUS_REMOVED, "LRG_CARD_EVENT_STATUS_REMOVED", "status-removed" },
            { LRG_CARD_EVENT_ENERGY_GAINED, "LRG_CARD_EVENT_ENERGY_GAINED", "energy-gained" },
            { LRG_CARD_EVENT_SHUFFLE, "LRG_CARD_EVENT_SHUFFLE", "shuffle" },
            { LRG_CARD_EVENT_ENEMY_DIED, "LRG_CARD_EVENT_ENEMY_DIED", "enemy-died" },
            { LRG_CARD_EVENT_RELIC_TRIGGERED, "LRG_CARD_EVENT_RELIC_TRIGGERED", "relic-triggered" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgCardEventType"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_hand_type_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_HAND_TYPE_NONE, "LRG_HAND_TYPE_NONE", "none" },
            { LRG_HAND_TYPE_HIGH_CARD, "LRG_HAND_TYPE_HIGH_CARD", "high-card" },
            { LRG_HAND_TYPE_PAIR, "LRG_HAND_TYPE_PAIR", "pair" },
            { LRG_HAND_TYPE_TWO_PAIR, "LRG_HAND_TYPE_TWO_PAIR", "two-pair" },
            { LRG_HAND_TYPE_THREE_OF_A_KIND, "LRG_HAND_TYPE_THREE_OF_A_KIND", "three-of-a-kind" },
            { LRG_HAND_TYPE_STRAIGHT, "LRG_HAND_TYPE_STRAIGHT", "straight" },
            { LRG_HAND_TYPE_FLUSH, "LRG_HAND_TYPE_FLUSH", "flush" },
            { LRG_HAND_TYPE_FULL_HOUSE, "LRG_HAND_TYPE_FULL_HOUSE", "full-house" },
            { LRG_HAND_TYPE_FOUR_OF_A_KIND, "LRG_HAND_TYPE_FOUR_OF_A_KIND", "four-of-a-kind" },
            { LRG_HAND_TYPE_STRAIGHT_FLUSH, "LRG_HAND_TYPE_STRAIGHT_FLUSH", "straight-flush" },
            { LRG_HAND_TYPE_ROYAL_FLUSH, "LRG_HAND_TYPE_ROYAL_FLUSH", "royal-flush" },
            { LRG_HAND_TYPE_FIVE_OF_A_KIND, "LRG_HAND_TYPE_FIVE_OF_A_KIND", "five-of-a-kind" },
            { LRG_HAND_TYPE_FLUSH_HOUSE, "LRG_HAND_TYPE_FLUSH_HOUSE", "flush-house" },
            { LRG_HAND_TYPE_FLUSH_FIVE, "LRG_HAND_TYPE_FLUSH_FIVE", "flush-five" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgHandType"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_enemy_type_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_ENEMY_TYPE_NORMAL, "LRG_ENEMY_TYPE_NORMAL", "normal" },
            { LRG_ENEMY_TYPE_ELITE, "LRG_ENEMY_TYPE_ELITE", "elite" },
            { LRG_ENEMY_TYPE_BOSS, "LRG_ENEMY_TYPE_BOSS", "boss" },
            { LRG_ENEMY_TYPE_MINION, "LRG_ENEMY_TYPE_MINION", "minion" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgEnemyType"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_combat_result_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_COMBAT_RESULT_IN_PROGRESS, "LRG_COMBAT_RESULT_IN_PROGRESS", "in-progress" },
            { LRG_COMBAT_RESULT_VICTORY, "LRG_COMBAT_RESULT_VICTORY", "victory" },
            { LRG_COMBAT_RESULT_DEFEAT, "LRG_COMBAT_RESULT_DEFEAT", "defeat" },
            { LRG_COMBAT_RESULT_ESCAPE, "LRG_COMBAT_RESULT_ESCAPE", "escape" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgCombatResult"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_run_state_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_RUN_STATE_NOT_STARTED, "LRG_RUN_STATE_NOT_STARTED", "not-started" },
            { LRG_RUN_STATE_MAP, "LRG_RUN_STATE_MAP", "map" },
            { LRG_RUN_STATE_COMBAT, "LRG_RUN_STATE_COMBAT", "combat" },
            { LRG_RUN_STATE_EVENT, "LRG_RUN_STATE_EVENT", "event" },
            { LRG_RUN_STATE_SHOP, "LRG_RUN_STATE_SHOP", "shop" },
            { LRG_RUN_STATE_REST, "LRG_RUN_STATE_REST", "rest" },
            { LRG_RUN_STATE_TREASURE, "LRG_RUN_STATE_TREASURE", "treasure" },
            { LRG_RUN_STATE_CARD_REWARD, "LRG_RUN_STATE_CARD_REWARD", "card-reward" },
            { LRG_RUN_STATE_BOSS_RELIC, "LRG_RUN_STATE_BOSS_RELIC", "boss-relic" },
            { LRG_RUN_STATE_VICTORY, "LRG_RUN_STATE_VICTORY", "victory" },
            { LRG_RUN_STATE_DEFEAT, "LRG_RUN_STATE_DEFEAT", "defeat" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgRunState"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

/* ==========================================================================
 * Scoring System Module (Phase 6.6)
 * ========================================================================== */

GType
lrg_card_enhancement_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_CARD_ENHANCEMENT_NONE, "LRG_CARD_ENHANCEMENT_NONE", "none" },
            { LRG_CARD_ENHANCEMENT_BONUS, "LRG_CARD_ENHANCEMENT_BONUS", "bonus" },
            { LRG_CARD_ENHANCEMENT_MULT, "LRG_CARD_ENHANCEMENT_MULT", "mult" },
            { LRG_CARD_ENHANCEMENT_WILD, "LRG_CARD_ENHANCEMENT_WILD", "wild" },
            { LRG_CARD_ENHANCEMENT_GLASS, "LRG_CARD_ENHANCEMENT_GLASS", "glass" },
            { LRG_CARD_ENHANCEMENT_STEEL, "LRG_CARD_ENHANCEMENT_STEEL", "steel" },
            { LRG_CARD_ENHANCEMENT_STONE, "LRG_CARD_ENHANCEMENT_STONE", "stone" },
            { LRG_CARD_ENHANCEMENT_GOLD, "LRG_CARD_ENHANCEMENT_GOLD", "gold" },
            { LRG_CARD_ENHANCEMENT_LUCKY, "LRG_CARD_ENHANCEMENT_LUCKY", "lucky" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgCardEnhancement"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_card_seal_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_CARD_SEAL_NONE, "LRG_CARD_SEAL_NONE", "none" },
            { LRG_CARD_SEAL_GOLD, "LRG_CARD_SEAL_GOLD", "gold" },
            { LRG_CARD_SEAL_RED, "LRG_CARD_SEAL_RED", "red" },
            { LRG_CARD_SEAL_BLUE, "LRG_CARD_SEAL_BLUE", "blue" },
            { LRG_CARD_SEAL_PURPLE, "LRG_CARD_SEAL_PURPLE", "purple" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgCardSeal"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_joker_rarity_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_JOKER_RARITY_COMMON, "LRG_JOKER_RARITY_COMMON", "common" },
            { LRG_JOKER_RARITY_UNCOMMON, "LRG_JOKER_RARITY_UNCOMMON", "uncommon" },
            { LRG_JOKER_RARITY_RARE, "LRG_JOKER_RARITY_RARE", "rare" },
            { LRG_JOKER_RARITY_LEGENDARY, "LRG_JOKER_RARITY_LEGENDARY", "legendary" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgJokerRarity"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_joker_edition_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_JOKER_EDITION_BASE, "LRG_JOKER_EDITION_BASE", "base" },
            { LRG_JOKER_EDITION_FOIL, "LRG_JOKER_EDITION_FOIL", "foil" },
            { LRG_JOKER_EDITION_HOLOGRAPHIC, "LRG_JOKER_EDITION_HOLOGRAPHIC", "holographic" },
            { LRG_JOKER_EDITION_POLYCHROME, "LRG_JOKER_EDITION_POLYCHROME", "polychrome" },
            { LRG_JOKER_EDITION_NEGATIVE, "LRG_JOKER_EDITION_NEGATIVE", "negative" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgJokerEdition"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_scoring_phase_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_SCORING_PHASE_SETUP, "LRG_SCORING_PHASE_SETUP", "setup" },
            { LRG_SCORING_PHASE_DRAW, "LRG_SCORING_PHASE_DRAW", "draw" },
            { LRG_SCORING_PHASE_SELECT, "LRG_SCORING_PHASE_SELECT", "select" },
            { LRG_SCORING_PHASE_SCORE, "LRG_SCORING_PHASE_SCORE", "score" },
            { LRG_SCORING_PHASE_DISCARD, "LRG_SCORING_PHASE_DISCARD", "discard" },
            { LRG_SCORING_PHASE_SHOP, "LRG_SCORING_PHASE_SHOP", "shop" },
            { LRG_SCORING_PHASE_FINISHED, "LRG_SCORING_PHASE_FINISHED", "finished" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgScoringPhase"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

/* --- Phase 7: Meta-Progression --- */

GType
lrg_ascension_modifier_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GFlagsValue values[] = {
            { LRG_ASCENSION_MODIFIER_NONE, "LRG_ASCENSION_MODIFIER_NONE", "none" },
            { LRG_ASCENSION_MODIFIER_ENEMY_HP, "LRG_ASCENSION_MODIFIER_ENEMY_HP", "enemy-hp" },
            { LRG_ASCENSION_MODIFIER_ENEMY_DAMAGE, "LRG_ASCENSION_MODIFIER_ENEMY_DAMAGE", "enemy-damage" },
            { LRG_ASCENSION_MODIFIER_LESS_GOLD, "LRG_ASCENSION_MODIFIER_LESS_GOLD", "less-gold" },
            { LRG_ASCENSION_MODIFIER_LESS_HEALING, "LRG_ASCENSION_MODIFIER_LESS_HEALING", "less-healing" },
            { LRG_ASCENSION_MODIFIER_HARDER_ELITES, "LRG_ASCENSION_MODIFIER_HARDER_ELITES", "harder-elites" },
            { LRG_ASCENSION_MODIFIER_HARDER_BOSSES, "LRG_ASCENSION_MODIFIER_HARDER_BOSSES", "harder-bosses" },
            { LRG_ASCENSION_MODIFIER_CURSES, "LRG_ASCENSION_MODIFIER_CURSES", "curses" },
            { LRG_ASCENSION_MODIFIER_LESS_POTIONS, "LRG_ASCENSION_MODIFIER_LESS_POTIONS", "less-potions" },
            { LRG_ASCENSION_MODIFIER_DECK_RESTRICTIONS, "LRG_ASCENSION_MODIFIER_DECK_RESTRICTIONS", "deck-restrictions" },
            { LRG_ASCENSION_MODIFIER_TIME_LIMIT, "LRG_ASCENSION_MODIFIER_TIME_LIMIT", "time-limit" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_flags_register_static (g_intern_static_string ("LrgAscensionModifier"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_unlock_type_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_UNLOCK_TYPE_CHARACTER, "LRG_UNLOCK_TYPE_CHARACTER", "character" },
            { LRG_UNLOCK_TYPE_CARD, "LRG_UNLOCK_TYPE_CARD", "card" },
            { LRG_UNLOCK_TYPE_RELIC, "LRG_UNLOCK_TYPE_RELIC", "relic" },
            { LRG_UNLOCK_TYPE_POTION, "LRG_UNLOCK_TYPE_POTION", "potion" },
            { LRG_UNLOCK_TYPE_JOKER, "LRG_UNLOCK_TYPE_JOKER", "joker" },
            { LRG_UNLOCK_TYPE_ASCENSION, "LRG_UNLOCK_TYPE_ASCENSION", "ascension" },
            { LRG_UNLOCK_TYPE_COSMETIC, "LRG_UNLOCK_TYPE_COSMETIC", "cosmetic" },
            { LRG_UNLOCK_TYPE_CHALLENGE, "LRG_UNLOCK_TYPE_CHALLENGE", "challenge" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgUnlockType"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_unlock_status_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_UNLOCK_STATUS_LOCKED, "LRG_UNLOCK_STATUS_LOCKED", "locked" },
            { LRG_UNLOCK_STATUS_UNLOCKED, "LRG_UNLOCK_STATUS_UNLOCKED", "unlocked" },
            { LRG_UNLOCK_STATUS_NEW, "LRG_UNLOCK_STATUS_NEW", "new" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgUnlockStatus"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

/* ==========================================================================
 * UI System - Tab View
 * ========================================================================== */

GType
lrg_tab_position_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_TAB_POSITION_TOP, "LRG_TAB_POSITION_TOP", "top" },
            { LRG_TAB_POSITION_BOTTOM, "LRG_TAB_POSITION_BOTTOM", "bottom" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgTabPosition"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

/* ==========================================================================
 * Template System
 * ========================================================================== */

GType
lrg_template_error_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_TEMPLATE_ERROR_FAILED, "LRG_TEMPLATE_ERROR_FAILED", "failed" },
            { LRG_TEMPLATE_ERROR_INIT, "LRG_TEMPLATE_ERROR_INIT", "init" },
            { LRG_TEMPLATE_ERROR_INVALID_STATE, "LRG_TEMPLATE_ERROR_INVALID_STATE", "invalid-state" },
            { LRG_TEMPLATE_ERROR_SAVE, "LRG_TEMPLATE_ERROR_SAVE", "save" },
            { LRG_TEMPLATE_ERROR_LOAD, "LRG_TEMPLATE_ERROR_LOAD", "load" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgTemplateError"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_fullscreen_mode_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_FULLSCREEN_WINDOWED, "LRG_FULLSCREEN_WINDOWED", "windowed" },
            { LRG_FULLSCREEN_FULLSCREEN, "LRG_FULLSCREEN_FULLSCREEN", "fullscreen" },
            { LRG_FULLSCREEN_BORDERLESS, "LRG_FULLSCREEN_BORDERLESS", "borderless" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgFullscreenMode"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_scaling_mode_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_SCALING_MODE_STRETCH, "LRG_SCALING_MODE_STRETCH", "stretch" },
            { LRG_SCALING_MODE_LETTERBOX, "LRG_SCALING_MODE_LETTERBOX", "letterbox" },
            { LRG_SCALING_MODE_PILLARBOX, "LRG_SCALING_MODE_PILLARBOX", "pillarbox" },
            { LRG_SCALING_MODE_CROP, "LRG_SCALING_MODE_CROP", "crop" },
            { LRG_SCALING_MODE_PIXEL_PERFECT, "LRG_SCALING_MODE_PIXEL_PERFECT", "pixel-perfect" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgScalingMode"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_pool_growth_policy_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_POOL_GROWTH_FIXED, "LRG_POOL_GROWTH_FIXED", "fixed" },
            { LRG_POOL_GROWTH_LINEAR, "LRG_POOL_GROWTH_LINEAR", "linear" },
            { LRG_POOL_GROWTH_DOUBLE, "LRG_POOL_GROWTH_DOUBLE", "double" },
            { LRG_POOL_GROWTH_EXPONENTIAL, "LRG_POOL_GROWTH_EXPONENTIAL", "exponential" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgPoolGrowthPolicy"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_input_context_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_INPUT_CONTEXT_GAMEPLAY, "LRG_INPUT_CONTEXT_GAMEPLAY", "gameplay" },
            { LRG_INPUT_CONTEXT_MENU, "LRG_INPUT_CONTEXT_MENU", "menu" },
            { LRG_INPUT_CONTEXT_DIALOG, "LRG_INPUT_CONTEXT_DIALOG", "dialog" },
            { LRG_INPUT_CONTEXT_CUTSCENE, "LRG_INPUT_CONTEXT_CUTSCENE", "cutscene" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgInputContext"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_auto_save_trigger_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_AUTO_SAVE_TRIGGER_NONE, "LRG_AUTO_SAVE_TRIGGER_NONE", "none" },
            { LRG_AUTO_SAVE_TRIGGER_INTERVAL, "LRG_AUTO_SAVE_TRIGGER_INTERVAL", "interval" },
            { LRG_AUTO_SAVE_TRIGGER_EVENT, "LRG_AUTO_SAVE_TRIGGER_EVENT", "event" },
            { LRG_AUTO_SAVE_TRIGGER_BOTH, "LRG_AUTO_SAVE_TRIGGER_BOTH", "both" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgAutoSaveTrigger"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

/* ==========================================================================
 * Editor / Level System
 * ========================================================================== */

/**
 * lrg_level_error_quark:
 *
 * Gets the error quark for the level/editor document system.
 *
 * Returns: the error quark
 */
GQuark
lrg_level_error_quark (void)
{
    return g_quark_from_static_string ("lrg-level-error-quark");
}

GType
lrg_level_error_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_LEVEL_ERROR_FAILED, "LRG_LEVEL_ERROR_FAILED", "failed" },
            { LRG_LEVEL_ERROR_IO, "LRG_LEVEL_ERROR_IO", "io" },
            { LRG_LEVEL_ERROR_PARSE, "LRG_LEVEL_ERROR_PARSE", "parse" },
            { LRG_LEVEL_ERROR_TYPE, "LRG_LEVEL_ERROR_TYPE", "type" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgLevelError"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_node_visual_kind_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_NODE_VISUAL_NONE, "LRG_NODE_VISUAL_NONE", "none" },
            { LRG_NODE_VISUAL_PRIMITIVE, "LRG_NODE_VISUAL_PRIMITIVE", "primitive" },
            { LRG_NODE_VISUAL_MESH_ASSET, "LRG_NODE_VISUAL_MESH_ASSET", "mesh-asset" },
            { LRG_NODE_VISUAL_SPRITE, "LRG_NODE_VISUAL_SPRITE", "sprite" },
            { LRG_NODE_VISUAL_TILEMAP, "LRG_NODE_VISUAL_TILEMAP", "tilemap" },
            { LRG_NODE_VISUAL_LIGHT, "LRG_NODE_VISUAL_LIGHT", "light" },
            { LRG_NODE_VISUAL_CAMERA, "LRG_NODE_VISUAL_CAMERA", "camera" },
            { LRG_NODE_VISUAL_AUDIO_EMITTER, "LRG_NODE_VISUAL_AUDIO_EMITTER", "audio-emitter" },
            { LRG_NODE_VISUAL_PREFAB_INSTANCE, "LRG_NODE_VISUAL_PREFAB_INSTANCE", "prefab-instance" },
            { LRG_NODE_VISUAL_CAD_PART, "LRG_NODE_VISUAL_CAD_PART", "cad-part" },
            { LRG_NODE_VISUAL_DECAL, "LRG_NODE_VISUAL_DECAL", "decal" },
            { LRG_NODE_VISUAL_REFLECTION_PROBE, "LRG_NODE_VISUAL_REFLECTION_PROBE", "reflection-probe" },
            { LRG_NODE_VISUAL_PROBE_VOLUME, "LRG_NODE_VISUAL_PROBE_VOLUME", "probe-volume" },
            { LRG_NODE_VISUAL_TERRAIN, "LRG_NODE_VISUAL_TERRAIN", "terrain" },
            { LRG_NODE_VISUAL_WATER, "LRG_NODE_VISUAL_WATER", "water" },
            { LRG_NODE_VISUAL_VOXEL_WORLD, "LRG_NODE_VISUAL_VOXEL_WORLD", "voxel-world" },
            { LRG_NODE_VISUAL_VOXEL_MODEL, "LRG_NODE_VISUAL_VOXEL_MODEL", "voxel-model" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgNodeVisualKind"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_script_language_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_SCRIPT_LANGUAGE_NONE, "LRG_SCRIPT_LANGUAGE_NONE", "none" },
            { LRG_SCRIPT_LANGUAGE_LUA, "LRG_SCRIPT_LANGUAGE_LUA", "lua" },
            { LRG_SCRIPT_LANGUAGE_PYTHON, "LRG_SCRIPT_LANGUAGE_PYTHON", "python" },
            { LRG_SCRIPT_LANGUAGE_GJS, "LRG_SCRIPT_LANGUAGE_GJS", "gjs" },
            { LRG_SCRIPT_LANGUAGE_CRISPY, "LRG_SCRIPT_LANGUAGE_CRISPY", "crispy" },
            { LRG_SCRIPT_LANGUAGE_ELISP, "LRG_SCRIPT_LANGUAGE_ELISP", "elisp" },
            { LRG_SCRIPT_LANGUAGE_NATIVE, "LRG_SCRIPT_LANGUAGE_NATIVE", "native" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgScriptLanguage"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_editor_space_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_EDITOR_SPACE_LOCAL, "LRG_EDITOR_SPACE_LOCAL", "local" },
            { LRG_EDITOR_SPACE_WORLD, "LRG_EDITOR_SPACE_WORLD", "world" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgEditorSpace"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_editor_gizmo_handle_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_EDITOR_GIZMO_HANDLE_NONE, "LRG_EDITOR_GIZMO_HANDLE_NONE", "none" },
            { LRG_EDITOR_GIZMO_HANDLE_X, "LRG_EDITOR_GIZMO_HANDLE_X", "x" },
            { LRG_EDITOR_GIZMO_HANDLE_Y, "LRG_EDITOR_GIZMO_HANDLE_Y", "y" },
            { LRG_EDITOR_GIZMO_HANDLE_Z, "LRG_EDITOR_GIZMO_HANDLE_Z", "z" },
            { LRG_EDITOR_GIZMO_HANDLE_XY, "LRG_EDITOR_GIZMO_HANDLE_XY", "xy" },
            { LRG_EDITOR_GIZMO_HANDLE_YZ, "LRG_EDITOR_GIZMO_HANDLE_YZ", "yz" },
            { LRG_EDITOR_GIZMO_HANDLE_XZ, "LRG_EDITOR_GIZMO_HANDLE_XZ", "xz" },
            { LRG_EDITOR_GIZMO_HANDLE_CENTER, "LRG_EDITOR_GIZMO_HANDLE_CENTER", "center" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgEditorGizmoHandle"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_editor_tool_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_EDITOR_TOOL_SELECT, "LRG_EDITOR_TOOL_SELECT", "select" },
            { LRG_EDITOR_TOOL_TRANSLATE, "LRG_EDITOR_TOOL_TRANSLATE", "translate" },
            { LRG_EDITOR_TOOL_ROTATE, "LRG_EDITOR_TOOL_ROTATE", "rotate" },
            { LRG_EDITOR_TOOL_SCALE, "LRG_EDITOR_TOOL_SCALE", "scale" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgEditorTool"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_asset_type_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_ASSET_TYPE_UNKNOWN, "LRG_ASSET_TYPE_UNKNOWN", "unknown" },
            { LRG_ASSET_TYPE_TEXTURE, "LRG_ASSET_TYPE_TEXTURE", "texture" },
            { LRG_ASSET_TYPE_MODEL, "LRG_ASSET_TYPE_MODEL", "model" },
            { LRG_ASSET_TYPE_AUDIO, "LRG_ASSET_TYPE_AUDIO", "audio" },
            { LRG_ASSET_TYPE_FONT, "LRG_ASSET_TYPE_FONT", "font" },
            { LRG_ASSET_TYPE_SCRIPT, "LRG_ASSET_TYPE_SCRIPT", "script" },
            { LRG_ASSET_TYPE_LEVEL, "LRG_ASSET_TYPE_LEVEL", "level" },
            { LRG_ASSET_TYPE_PREFAB, "LRG_ASSET_TYPE_PREFAB", "prefab" },
            { LRG_ASSET_TYPE_TILESET, "LRG_ASSET_TYPE_TILESET", "tileset" },
            { LRG_ASSET_TYPE_SCENE, "LRG_ASSET_TYPE_SCENE", "scene" },
            { LRG_ASSET_TYPE_CAD, "LRG_ASSET_TYPE_CAD", "cad" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgAssetType"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

/* ==========================================================================
 * Reel Module (programmatic video creation)
 * ========================================================================== */

GType
lrg_reel_extrapolate_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_REEL_EXTRAPOLATE_EXTEND, "LRG_REEL_EXTRAPOLATE_EXTEND", "extend" },
            { LRG_REEL_EXTRAPOLATE_CLAMP, "LRG_REEL_EXTRAPOLATE_CLAMP", "clamp" },
            { LRG_REEL_EXTRAPOLATE_IDENTITY, "LRG_REEL_EXTRAPOLATE_IDENTITY", "identity" },
            { LRG_REEL_EXTRAPOLATE_WRAP, "LRG_REEL_EXTRAPOLATE_WRAP", "wrap" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgReelExtrapolate"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_reel_sequence_mode_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_REEL_SEQUENCE_MODE_SHIFT, "LRG_REEL_SEQUENCE_MODE_SHIFT", "shift" },
            { LRG_REEL_SEQUENCE_MODE_SERIES, "LRG_REEL_SEQUENCE_MODE_SERIES", "series" },
            { LRG_REEL_SEQUENCE_MODE_LOOP, "LRG_REEL_SEQUENCE_MODE_LOOP", "loop" },
            { LRG_REEL_SEQUENCE_MODE_FREEZE, "LRG_REEL_SEQUENCE_MODE_FREEZE", "freeze" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgReelSequenceMode"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_reel_image_format_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_REEL_IMAGE_FORMAT_PNG, "LRG_REEL_IMAGE_FORMAT_PNG", "png" },
            { LRG_REEL_IMAGE_FORMAT_JPEG, "LRG_REEL_IMAGE_FORMAT_JPEG", "jpeg" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgReelImageFormat"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_reel_video_codec_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_REEL_VIDEO_CODEC_H264, "LRG_REEL_VIDEO_CODEC_H264", "h264" },
            { LRG_REEL_VIDEO_CODEC_VP9, "LRG_REEL_VIDEO_CODEC_VP9", "vp9" },
            { LRG_REEL_VIDEO_CODEC_H265, "LRG_REEL_VIDEO_CODEC_H265", "h265" },
            { LRG_REEL_VIDEO_CODEC_PRORES, "LRG_REEL_VIDEO_CODEC_PRORES", "prores" },
            { LRG_REEL_VIDEO_CODEC_PRORES_ALPHA, "LRG_REEL_VIDEO_CODEC_PRORES_ALPHA", "prores-alpha" },
            { LRG_REEL_VIDEO_CODEC_VP9_ALPHA, "LRG_REEL_VIDEO_CODEC_VP9_ALPHA", "vp9-alpha" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgReelVideoCodec"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_reel_audio_format_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_REEL_AUDIO_FORMAT_WAV, "LRG_REEL_AUDIO_FORMAT_WAV", "wav" },
            { LRG_REEL_AUDIO_FORMAT_MP3, "LRG_REEL_AUDIO_FORMAT_MP3", "mp3" },
            { LRG_REEL_AUDIO_FORMAT_AAC, "LRG_REEL_AUDIO_FORMAT_AAC", "aac" },
            { LRG_REEL_AUDIO_FORMAT_FLAC, "LRG_REEL_AUDIO_FORMAT_FLAC", "flac" },
            { LRG_REEL_AUDIO_FORMAT_OGG, "LRG_REEL_AUDIO_FORMAT_OGG", "ogg" },
            { LRG_REEL_AUDIO_FORMAT_OPUS, "LRG_REEL_AUDIO_FORMAT_OPUS", "opus" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgReelAudioFormat"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_reel_transition_direction_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_REEL_TRANSITION_DIRECTION_LEFT, "LRG_REEL_TRANSITION_DIRECTION_LEFT", "left" },
            { LRG_REEL_TRANSITION_DIRECTION_RIGHT, "LRG_REEL_TRANSITION_DIRECTION_RIGHT", "right" },
            { LRG_REEL_TRANSITION_DIRECTION_UP, "LRG_REEL_TRANSITION_DIRECTION_UP", "up" },
            { LRG_REEL_TRANSITION_DIRECTION_DOWN, "LRG_REEL_TRANSITION_DIRECTION_DOWN", "down" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgReelTransitionDirection"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_reel_blend_mode_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_REEL_BLEND_NORMAL, "LRG_REEL_BLEND_NORMAL", "normal" },
            { LRG_REEL_BLEND_MULTIPLY, "LRG_REEL_BLEND_MULTIPLY", "multiply" },
            { LRG_REEL_BLEND_SCREEN, "LRG_REEL_BLEND_SCREEN", "screen" },
            { LRG_REEL_BLEND_OVERLAY, "LRG_REEL_BLEND_OVERLAY", "overlay" },
            { LRG_REEL_BLEND_SOFT_LIGHT, "LRG_REEL_BLEND_SOFT_LIGHT", "soft-light" },
            { LRG_REEL_BLEND_ADD, "LRG_REEL_BLEND_ADD", "add" },
            { LRG_REEL_BLEND_COLOR_DODGE, "LRG_REEL_BLEND_COLOR_DODGE", "color-dodge" },
            { LRG_REEL_BLEND_COLOR_BURN, "LRG_REEL_BLEND_COLOR_BURN", "color-burn" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgReelBlendMode"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_reel_fit_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_REEL_FIT_FILL, "LRG_REEL_FIT_FILL", "fill" },
            { LRG_REEL_FIT_CONTAIN, "LRG_REEL_FIT_CONTAIN", "contain" },
            { LRG_REEL_FIT_COVER, "LRG_REEL_FIT_COVER", "cover" },
            { LRG_REEL_FIT_STRETCH, "LRG_REEL_FIT_STRETCH", "stretch" },
            { LRG_REEL_FIT_NONE, "LRG_REEL_FIT_NONE", "none" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgReelFit"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_reel_shape_kind_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_REEL_SHAPE_RECT, "LRG_REEL_SHAPE_RECT", "rect" },
            { LRG_REEL_SHAPE_ROUNDED_RECT, "LRG_REEL_SHAPE_ROUNDED_RECT", "rounded-rect" },
            { LRG_REEL_SHAPE_CIRCLE, "LRG_REEL_SHAPE_CIRCLE", "circle" },
            { LRG_REEL_SHAPE_ELLIPSE, "LRG_REEL_SHAPE_ELLIPSE", "ellipse" },
            { LRG_REEL_SHAPE_TRIANGLE, "LRG_REEL_SHAPE_TRIANGLE", "triangle" },
            { LRG_REEL_SHAPE_STAR, "LRG_REEL_SHAPE_STAR", "star" },
            { LRG_REEL_SHAPE_LINE, "LRG_REEL_SHAPE_LINE", "line" },
            { LRG_REEL_SHAPE_POLYGON, "LRG_REEL_SHAPE_POLYGON", "polygon" },
            { LRG_REEL_SHAPE_PATH, "LRG_REEL_SHAPE_PATH", "path" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgReelShapeKind"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_reel_text_align_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_REEL_TEXT_ALIGN_LEFT, "LRG_REEL_TEXT_ALIGN_LEFT", "left" },
            { LRG_REEL_TEXT_ALIGN_CENTER, "LRG_REEL_TEXT_ALIGN_CENTER", "center" },
            { LRG_REEL_TEXT_ALIGN_RIGHT, "LRG_REEL_TEXT_ALIGN_RIGHT", "right" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgReelTextAlign"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

/* ==========================================================================
 * Progression, Profession and Collection
 * ========================================================================== */

/**
 * lrg_progression_error_quark:
 *
 * Gets the error quark for progression errors.
 *
 * Returns: the error quark
 */
GQuark
lrg_progression_error_quark (void)
{
    return g_quark_from_static_string ("lrg-progression-error-quark");
}

GType
lrg_reset_period_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_RESET_PERIOD_DAILY, "LRG_RESET_PERIOD_DAILY", "daily" },
            { LRG_RESET_PERIOD_WEEKLY, "LRG_RESET_PERIOD_WEEKLY", "weekly" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgResetPeriod"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_quest_repeat_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_QUEST_REPEAT_NONE, "LRG_QUEST_REPEAT_NONE", "none" },
            { LRG_QUEST_REPEAT_DAILY, "LRG_QUEST_REPEAT_DAILY", "daily" },
            { LRG_QUEST_REPEAT_WEEKLY, "LRG_QUEST_REPEAT_WEEKLY", "weekly" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgQuestRepeat"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_progression_error_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_PROGRESSION_ERROR_FAILED, "LRG_PROGRESSION_ERROR_FAILED", "failed" },
            { LRG_PROGRESSION_ERROR_INVALID, "LRG_PROGRESSION_ERROR_INVALID", "invalid" },
            { LRG_PROGRESSION_ERROR_NOT_FOUND, "LRG_PROGRESSION_ERROR_NOT_FOUND", "not-found" },
            { LRG_PROGRESSION_ERROR_REQUIREMENT, "LRG_PROGRESSION_ERROR_REQUIREMENT", "requirement" },
            { LRG_PROGRESSION_ERROR_LIMIT, "LRG_PROGRESSION_ERROR_LIMIT", "limit" },
            { LRG_PROGRESSION_ERROR_DUPLICATE, "LRG_PROGRESSION_ERROR_DUPLICATE", "duplicate" },
            { LRG_PROGRESSION_ERROR_NOT_READY, "LRG_PROGRESSION_ERROR_NOT_READY", "not-ready" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgProgressionError"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_ability_learn_source_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_ABILITY_LEARN_SOURCE_AUTO, "LRG_ABILITY_LEARN_SOURCE_AUTO", "auto" },
            { LRG_ABILITY_LEARN_SOURCE_TRAINER, "LRG_ABILITY_LEARN_SOURCE_TRAINER", "trainer" },
            { LRG_ABILITY_LEARN_SOURCE_QUEST, "LRG_ABILITY_LEARN_SOURCE_QUEST", "quest" },
            { LRG_ABILITY_LEARN_SOURCE_TALENT, "LRG_ABILITY_LEARN_SOURCE_TALENT", "talent" },
            { LRG_ABILITY_LEARN_SOURCE_ITEM, "LRG_ABILITY_LEARN_SOURCE_ITEM", "item" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgAbilityLearnSource"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_aura_kind_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_AURA_KIND_BUFF, "LRG_AURA_KIND_BUFF", "buff" },
            { LRG_AURA_KIND_DEBUFF, "LRG_AURA_KIND_DEBUFF", "debuff" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgAuraKind"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_aura_apply_result_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_AURA_APPLY_RESULT_ADDED, "LRG_AURA_APPLY_RESULT_ADDED", "added" },
            { LRG_AURA_APPLY_RESULT_REFRESHED, "LRG_AURA_APPLY_RESULT_REFRESHED", "refreshed" },
            { LRG_AURA_APPLY_RESULT_STACKED, "LRG_AURA_APPLY_RESULT_STACKED", "stacked" },
            { LRG_AURA_APPLY_RESULT_REJECTED, "LRG_AURA_APPLY_RESULT_REJECTED", "rejected" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgAuraApplyResult"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_profession_kind_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_PROFESSION_KIND_PRIMARY, "LRG_PROFESSION_KIND_PRIMARY", "primary" },
            { LRG_PROFESSION_KIND_SECONDARY, "LRG_PROFESSION_KIND_SECONDARY", "secondary" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgProfessionKind"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_profession_category_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_PROFESSION_CATEGORY_GATHERING, "LRG_PROFESSION_CATEGORY_GATHERING", "gathering" },
            { LRG_PROFESSION_CATEGORY_CRAFTING, "LRG_PROFESSION_CATEGORY_CRAFTING", "crafting" },
            { LRG_PROFESSION_CATEGORY_SERVICE, "LRG_PROFESSION_CATEGORY_SERVICE", "service" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgProfessionCategory"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_recipe_source_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_RECIPE_SOURCE_STARTER, "LRG_RECIPE_SOURCE_STARTER", "starter" },
            { LRG_RECIPE_SOURCE_TRAINER, "LRG_RECIPE_SOURCE_TRAINER", "trainer" },
            { LRG_RECIPE_SOURCE_DROP, "LRG_RECIPE_SOURCE_DROP", "drop" },
            { LRG_RECIPE_SOURCE_VENDOR, "LRG_RECIPE_SOURCE_VENDOR", "vendor" },
            { LRG_RECIPE_SOURCE_QUEST, "LRG_RECIPE_SOURCE_QUEST", "quest" },
            { LRG_RECIPE_SOURCE_DISCOVERY, "LRG_RECIPE_SOURCE_DISCOVERY", "discovery" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgRecipeSource"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_skill_difficulty_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_SKILL_DIFFICULTY_UNAVAILABLE, "LRG_SKILL_DIFFICULTY_UNAVAILABLE", "unavailable" },
            { LRG_SKILL_DIFFICULTY_ORANGE, "LRG_SKILL_DIFFICULTY_ORANGE", "orange" },
            { LRG_SKILL_DIFFICULTY_YELLOW, "LRG_SKILL_DIFFICULTY_YELLOW", "yellow" },
            { LRG_SKILL_DIFFICULTY_GREEN, "LRG_SKILL_DIFFICULTY_GREEN", "green" },
            { LRG_SKILL_DIFFICULTY_GREY, "LRG_SKILL_DIFFICULTY_GREY", "grey" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgSkillDifficulty"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_collectible_kind_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_COLLECTIBLE_KIND_MOUNT, "LRG_COLLECTIBLE_KIND_MOUNT", "mount" },
            { LRG_COLLECTIBLE_KIND_PET, "LRG_COLLECTIBLE_KIND_PET", "pet" },
            { LRG_COLLECTIBLE_KIND_TITLE, "LRG_COLLECTIBLE_KIND_TITLE", "title" },
            { LRG_COLLECTIBLE_KIND_TOY, "LRG_COLLECTIBLE_KIND_TOY", "toy" },
            { LRG_COLLECTIBLE_KIND_APPEARANCE, "LRG_COLLECTIBLE_KIND_APPEARANCE", "appearance" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgCollectibleKind"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_collectible_rarity_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_COLLECTIBLE_RARITY_COMMON, "LRG_COLLECTIBLE_RARITY_COMMON", "common" },
            { LRG_COLLECTIBLE_RARITY_UNCOMMON, "LRG_COLLECTIBLE_RARITY_UNCOMMON", "uncommon" },
            { LRG_COLLECTIBLE_RARITY_RARE, "LRG_COLLECTIBLE_RARITY_RARE", "rare" },
            { LRG_COLLECTIBLE_RARITY_EPIC, "LRG_COLLECTIBLE_RARITY_EPIC", "epic" },
            { LRG_COLLECTIBLE_RARITY_LEGENDARY, "LRG_COLLECTIBLE_RARITY_LEGENDARY", "legendary" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgCollectibleRarity"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_companion_kind_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_COMPANION_KIND_VANITY, "LRG_COMPANION_KIND_VANITY", "vanity" },
            { LRG_COMPANION_KIND_COMBAT, "LRG_COMPANION_KIND_COMBAT", "combat" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgCompanionKind"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_companion_stance_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_COMPANION_STANCE_PASSIVE, "LRG_COMPANION_STANCE_PASSIVE", "passive" },
            { LRG_COMPANION_STANCE_DEFENSIVE, "LRG_COMPANION_STANCE_DEFENSIVE", "defensive" },
            { LRG_COMPANION_STANCE_ASSIST, "LRG_COMPANION_STANCE_ASSIST", "assist" },
            { LRG_COMPANION_STANCE_AGGRESSIVE, "LRG_COMPANION_STANCE_AGGRESSIVE", "aggressive" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgCompanionStance"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_companion_action_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_COMPANION_ACTION_IDLE, "LRG_COMPANION_ACTION_IDLE", "idle" },
            { LRG_COMPANION_ACTION_FOLLOW, "LRG_COMPANION_ACTION_FOLLOW", "follow" },
            { LRG_COMPANION_ACTION_TELEPORT, "LRG_COMPANION_ACTION_TELEPORT", "teleport" },
            { LRG_COMPANION_ACTION_ATTACK, "LRG_COMPANION_ACTION_ATTACK", "attack" },
            { LRG_COMPANION_ACTION_RETURN, "LRG_COMPANION_ACTION_RETURN", "return" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgCompanionAction"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

/* ==========================================================================
 * glTF Inspection
 * ========================================================================== */

/**
 * lrg_gltf_error_quark:
 *
 * Gets the error quark for glTF inspection errors.
 *
 * Returns: the error quark
 */
GQuark
lrg_gltf_error_quark (void)
{
    return g_quark_from_static_string ("lrg-gltf-error-quark");
}

GType
lrg_gltf_error_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_GLTF_ERROR_INVALID_CONTAINER, "LRG_GLTF_ERROR_INVALID_CONTAINER", "invalid-container" },
            { LRG_GLTF_ERROR_UNSUPPORTED_VERSION, "LRG_GLTF_ERROR_UNSUPPORTED_VERSION", "unsupported-version" },
            { LRG_GLTF_ERROR_INVALID_JSON, "LRG_GLTF_ERROR_INVALID_JSON", "invalid-json" },
            { LRG_GLTF_ERROR_INVALID_REFERENCE, "LRG_GLTF_ERROR_INVALID_REFERENCE", "invalid-reference" },
            { LRG_GLTF_ERROR_INVALID_DATA, "LRG_GLTF_ERROR_INVALID_DATA", "invalid-data" },
            { LRG_GLTF_ERROR_UNSUPPORTED, "LRG_GLTF_ERROR_UNSUPPORTED", "unsupported" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgGltfError"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_gltf_alpha_mode_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_GLTF_ALPHA_MODE_OPAQUE, "LRG_GLTF_ALPHA_MODE_OPAQUE", "opaque" },
            { LRG_GLTF_ALPHA_MODE_MASK, "LRG_GLTF_ALPHA_MODE_MASK", "mask" },
            { LRG_GLTF_ALPHA_MODE_BLEND, "LRG_GLTF_ALPHA_MODE_BLEND", "blend" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgGltfAlphaMode"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_texture_sampling_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_TEXTURE_SAMPLING_POINT, "LRG_TEXTURE_SAMPLING_POINT", "point" },
            { LRG_TEXTURE_SAMPLING_POINT_MIPMAPPED, "LRG_TEXTURE_SAMPLING_POINT_MIPMAPPED", "point-mipmapped" },
            { LRG_TEXTURE_SAMPLING_BILINEAR, "LRG_TEXTURE_SAMPLING_BILINEAR", "bilinear" },
            { LRG_TEXTURE_SAMPLING_TRILINEAR, "LRG_TEXTURE_SAMPLING_TRILINEAR", "trilinear" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgTextureSampling"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_hud_anchor_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_HUD_ANCHOR_TOP_LEFT, "LRG_HUD_ANCHOR_TOP_LEFT", "top-left" },
            { LRG_HUD_ANCHOR_TOP, "LRG_HUD_ANCHOR_TOP", "top" },
            { LRG_HUD_ANCHOR_TOP_RIGHT, "LRG_HUD_ANCHOR_TOP_RIGHT", "top-right" },
            { LRG_HUD_ANCHOR_LEFT, "LRG_HUD_ANCHOR_LEFT", "left" },
            { LRG_HUD_ANCHOR_CENTER, "LRG_HUD_ANCHOR_CENTER", "center" },
            { LRG_HUD_ANCHOR_RIGHT, "LRG_HUD_ANCHOR_RIGHT", "right" },
            { LRG_HUD_ANCHOR_BOTTOM_LEFT, "LRG_HUD_ANCHOR_BOTTOM_LEFT", "bottom-left" },
            { LRG_HUD_ANCHOR_BOTTOM, "LRG_HUD_ANCHOR_BOTTOM", "bottom" },
            { LRG_HUD_ANCHOR_BOTTOM_RIGHT, "LRG_HUD_ANCHOR_BOTTOM_RIGHT", "bottom-right" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgHudAnchor"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_achievement_scope_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_ACHIEVEMENT_SCOPE_ACCOUNT, "LRG_ACHIEVEMENT_SCOPE_ACCOUNT", "account" },
            { LRG_ACHIEVEMENT_SCOPE_CHARACTER, "LRG_ACHIEVEMENT_SCOPE_CHARACTER", "character" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgAchievementScope"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

/* ==========================================================================
 * DDS images
 * ========================================================================== */

/**
 * lrg_dds_error_quark:
 *
 * Gets the error quark for DDS image errors.
 *
 * Returns: the error quark
 */
GQuark
lrg_dds_error_quark (void)
{
    return g_quark_from_static_string ("lrg-dds-error-quark");
}

GType
lrg_dds_error_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_DDS_ERROR_INVALID, "LRG_DDS_ERROR_INVALID", "invalid" },
            { LRG_DDS_ERROR_TRUNCATED, "LRG_DDS_ERROR_TRUNCATED", "truncated" },
            { LRG_DDS_ERROR_UNSUPPORTED, "LRG_DDS_ERROR_UNSUPPORTED", "unsupported" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgDdsError"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_dds_format_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_DDS_FORMAT_DXT1, "LRG_DDS_FORMAT_DXT1", "dxt1" },
            { LRG_DDS_FORMAT_DXT3, "LRG_DDS_FORMAT_DXT3", "dxt3" },
            { LRG_DDS_FORMAT_DXT5, "LRG_DDS_FORMAT_DXT5", "dxt5" },
            { LRG_DDS_FORMAT_RGB, "LRG_DDS_FORMAT_RGB", "rgb" },
            { LRG_DDS_FORMAT_RGBA, "LRG_DDS_FORMAT_RGBA", "rgba" },
            { LRG_DDS_FORMAT_LUMINANCE, "LRG_DDS_FORMAT_LUMINANCE", "luminance" },
            { LRG_DDS_FORMAT_LUMINANCE_ALPHA, "LRG_DDS_FORMAT_LUMINANCE_ALPHA", "luminance-alpha" },
            { LRG_DDS_FORMAT_ALPHA, "LRG_DDS_FORMAT_ALPHA", "alpha" },
            { LRG_DDS_FORMAT_BC7, "LRG_DDS_FORMAT_BC7", "bc7" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgDdsFormat"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_nav_door_state_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_NAV_DOOR_STATE_OPEN, "LRG_NAV_DOOR_STATE_OPEN", "open" },
            { LRG_NAV_DOOR_STATE_CLOSED, "LRG_NAV_DOOR_STATE_CLOSED", "closed" },
            { LRG_NAV_DOOR_STATE_LOCKED, "LRG_NAV_DOOR_STATE_LOCKED", "locked" },
            { LRG_NAV_DOOR_STATE_SEALED, "LRG_NAV_DOOR_STATE_SEALED", "sealed" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgNavDoorState"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

/* ==========================================================================
 * Procedural Generation Quarks and GTypes
 * ========================================================================== */

/**
 * lrg_procgen_error_quark:
 *
 * Gets the error quark for procedural generation errors.
 *
 * Returns: the error quark
 */
GQuark
lrg_procgen_error_quark (void)
{
    return g_quark_from_static_string ("lrg-procgen-error-quark");
}

GType
lrg_procgen_error_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_PROCGEN_ERROR_FAILED, "LRG_PROCGEN_ERROR_FAILED", "failed" },
            { LRG_PROCGEN_ERROR_INVALID_CONFIG, "LRG_PROCGEN_ERROR_INVALID_CONFIG", "invalid-config" },
            { LRG_PROCGEN_ERROR_TOO_SMALL, "LRG_PROCGEN_ERROR_TOO_SMALL", "too-small" },
            { LRG_PROCGEN_ERROR_CONTRADICTION, "LRG_PROCGEN_ERROR_CONTRADICTION", "contradiction" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgProcgenError"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_procgen_cell_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_PROCGEN_CELL_WALL, "LRG_PROCGEN_CELL_WALL", "wall" },
            { LRG_PROCGEN_CELL_FLOOR, "LRG_PROCGEN_CELL_FLOOR", "floor" },
            { LRG_PROCGEN_CELL_CORRIDOR, "LRG_PROCGEN_CELL_CORRIDOR", "corridor" },
            { LRG_PROCGEN_CELL_DOOR, "LRG_PROCGEN_CELL_DOOR", "door" },
            { LRG_PROCGEN_CELL_WATER, "LRG_PROCGEN_CELL_WATER", "water" },
            { LRG_PROCGEN_CELL_VOID, "LRG_PROCGEN_CELL_VOID", "void" },
            { LRG_PROCGEN_CELL_CUSTOM, "LRG_PROCGEN_CELL_CUSTOM", "custom" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgProcgenCell"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_procgen_autotile_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_PROCGEN_AUTOTILE_NONE, "LRG_PROCGEN_AUTOTILE_NONE", "none" },
            { LRG_PROCGEN_AUTOTILE_CARDINAL, "LRG_PROCGEN_AUTOTILE_CARDINAL", "cardinal" },
            { LRG_PROCGEN_AUTOTILE_BLOB, "LRG_PROCGEN_AUTOTILE_BLOB", "blob" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgProcgenAutotile"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_procgen_direction_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_PROCGEN_DIRECTION_UP, "LRG_PROCGEN_DIRECTION_UP", "up" },
            { LRG_PROCGEN_DIRECTION_RIGHT, "LRG_PROCGEN_DIRECTION_RIGHT", "right" },
            { LRG_PROCGEN_DIRECTION_DOWN, "LRG_PROCGEN_DIRECTION_DOWN", "down" },
            { LRG_PROCGEN_DIRECTION_LEFT, "LRG_PROCGEN_DIRECTION_LEFT", "left" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgProcgenDirection"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

/* ==========================================================================
 * UI framework (paint, motion, theme, layout)
 * ========================================================================== */

GType
lrg_nav_direction_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_NAV_DIRECTION_NONE, "LRG_NAV_DIRECTION_NONE", "none" },
            { LRG_NAV_DIRECTION_UP, "LRG_NAV_DIRECTION_UP", "up" },
            { LRG_NAV_DIRECTION_DOWN, "LRG_NAV_DIRECTION_DOWN", "down" },
            { LRG_NAV_DIRECTION_LEFT, "LRG_NAV_DIRECTION_LEFT", "left" },
            { LRG_NAV_DIRECTION_RIGHT, "LRG_NAV_DIRECTION_RIGHT", "right" },
            { LRG_NAV_DIRECTION_NEXT, "LRG_NAV_DIRECTION_NEXT", "next" },
            { LRG_NAV_DIRECTION_PREVIOUS, "LRG_NAV_DIRECTION_PREVIOUS", "previous" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgNavDirection"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_window_edges_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GFlagsValue values[] = {
            { LRG_WINDOW_EDGE_NONE, "LRG_WINDOW_EDGE_NONE", "none" },
            { LRG_WINDOW_EDGE_TOP, "LRG_WINDOW_EDGE_TOP", "top" },
            { LRG_WINDOW_EDGE_BOTTOM, "LRG_WINDOW_EDGE_BOTTOM", "bottom" },
            { LRG_WINDOW_EDGE_LEFT, "LRG_WINDOW_EDGE_LEFT", "left" },
            { LRG_WINDOW_EDGE_RIGHT, "LRG_WINDOW_EDGE_RIGHT", "right" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_flags_register_static (g_intern_static_string ("LrgWindowEdges"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_motion_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_MOTION_NONE, "LRG_MOTION_NONE", "none" },
            { LRG_MOTION_SNAPPY, "LRG_MOTION_SNAPPY", "snappy" },
            { LRG_MOTION_SMOOTH, "LRG_MOTION_SMOOTH", "smooth" },
            { LRG_MOTION_BOUNCY, "LRG_MOTION_BOUNCY", "bouncy" },
            { LRG_MOTION_WOBBLY, "LRG_MOTION_WOBBLY", "wobbly" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgMotion"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_align_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_ALIGN_FILL, "LRG_ALIGN_FILL", "fill" },
            { LRG_ALIGN_START, "LRG_ALIGN_START", "start" },
            { LRG_ALIGN_CENTER, "LRG_ALIGN_CENTER", "center" },
            { LRG_ALIGN_END, "LRG_ALIGN_END", "end" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgAlign"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_appear_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_APPEAR_NONE, "LRG_APPEAR_NONE", "none" },
            { LRG_APPEAR_FADE, "LRG_APPEAR_FADE", "fade" },
            { LRG_APPEAR_POP, "LRG_APPEAR_POP", "pop" },
            { LRG_APPEAR_ZOOM, "LRG_APPEAR_ZOOM", "zoom" },
            { LRG_APPEAR_FLY_UP, "LRG_APPEAR_FLY_UP", "fly-up" },
            { LRG_APPEAR_FLY_DOWN, "LRG_APPEAR_FLY_DOWN", "fly-down" },
            { LRG_APPEAR_FLY_LEFT, "LRG_APPEAR_FLY_LEFT", "fly-left" },
            { LRG_APPEAR_FLY_RIGHT, "LRG_APPEAR_FLY_RIGHT", "fly-right" },
            { LRG_APPEAR_DROP, "LRG_APPEAR_DROP", "drop" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgAppear"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_widget_state_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GFlagsValue values[] = {
            { LRG_WIDGET_STATE_NONE, "LRG_WIDGET_STATE_NONE", "none" },
            { LRG_WIDGET_STATE_HOVERED, "LRG_WIDGET_STATE_HOVERED", "hovered" },
            { LRG_WIDGET_STATE_PRESSED, "LRG_WIDGET_STATE_PRESSED", "pressed" },
            { LRG_WIDGET_STATE_FOCUSED, "LRG_WIDGET_STATE_FOCUSED", "focused" },
            { LRG_WIDGET_STATE_FOCUS_VISIBLE, "LRG_WIDGET_STATE_FOCUS_VISIBLE", "focus-visible" },
            { LRG_WIDGET_STATE_DISABLED, "LRG_WIDGET_STATE_DISABLED", "disabled" },
            { LRG_WIDGET_STATE_CHECKED, "LRG_WIDGET_STATE_CHECKED", "checked" },
            { LRG_WIDGET_STATE_SELECTED, "LRG_WIDGET_STATE_SELECTED", "selected" },
            { LRG_WIDGET_STATE_OPEN, "LRG_WIDGET_STATE_OPEN", "open" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_flags_register_static (g_intern_static_string ("LrgWidgetState"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_ui_part_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_UI_PART_BOX, "LRG_UI_PART_BOX", "box" },
            { LRG_UI_PART_LABEL, "LRG_UI_PART_LABEL", "label" },
            { LRG_UI_PART_TRACK, "LRG_UI_PART_TRACK", "track" },
            { LRG_UI_PART_FILL, "LRG_UI_PART_FILL", "fill" },
            { LRG_UI_PART_THUMB, "LRG_UI_PART_THUMB", "thumb" },
            { LRG_UI_PART_KNOB, "LRG_UI_PART_KNOB", "knob" },
            { LRG_UI_PART_MARK, "LRG_UI_PART_MARK", "mark" },
            { LRG_UI_PART_ARROW, "LRG_UI_PART_ARROW", "arrow" },
            { LRG_UI_PART_POPUP, "LRG_UI_PART_POPUP", "popup" },
            { LRG_UI_PART_ITEM, "LRG_UI_PART_ITEM", "item" },
            { LRG_UI_PART_HEADER, "LRG_UI_PART_HEADER", "header" },
            { LRG_UI_PART_TAB, "LRG_UI_PART_TAB", "tab" },
            { LRG_UI_PART_INDICATOR, "LRG_UI_PART_INDICATOR", "indicator" },
            { LRG_UI_PART_SCROLLBAR, "LRG_UI_PART_SCROLLBAR", "scrollbar" },
            { LRG_UI_PART_SCROLL_THUMB, "LRG_UI_PART_SCROLL_THUMB", "scroll-thumb" },
            { LRG_UI_PART_TOOLTIP, "LRG_UI_PART_TOOLTIP", "tooltip" },
            { LRG_UI_PART_FOCUS, "LRG_UI_PART_FOCUS", "focus" },
            { LRG_UI_PART_VEIL, "LRG_UI_PART_VEIL", "veil" },
            { LRG_UI_PART_HANDLE, "LRG_UI_PART_HANDLE", "handle" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgUIPart"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_theme_color_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_THEME_COLOR_WINDOW, "LRG_THEME_COLOR_WINDOW", "window" },
            { LRG_THEME_COLOR_PANEL, "LRG_THEME_COLOR_PANEL", "panel" },
            { LRG_THEME_COLOR_SURFACE, "LRG_THEME_COLOR_SURFACE", "surface" },
            { LRG_THEME_COLOR_BORDER, "LRG_THEME_COLOR_BORDER", "border" },
            { LRG_THEME_COLOR_TEXT, "LRG_THEME_COLOR_TEXT", "text" },
            { LRG_THEME_COLOR_TEXT_MUTED, "LRG_THEME_COLOR_TEXT_MUTED", "text-muted" },
            { LRG_THEME_COLOR_TEXT_ON_ACCENT, "LRG_THEME_COLOR_TEXT_ON_ACCENT", "text-on-accent" },
            { LRG_THEME_COLOR_ACCENT, "LRG_THEME_COLOR_ACCENT", "accent" },
            { LRG_THEME_COLOR_ACCENT_HOVER, "LRG_THEME_COLOR_ACCENT_HOVER", "accent-hover" },
            { LRG_THEME_COLOR_ACCENT_PRESSED, "LRG_THEME_COLOR_ACCENT_PRESSED", "accent-pressed" },
            { LRG_THEME_COLOR_CONTROL, "LRG_THEME_COLOR_CONTROL", "control" },
            { LRG_THEME_COLOR_CONTROL_HOVER, "LRG_THEME_COLOR_CONTROL_HOVER", "control-hover" },
            { LRG_THEME_COLOR_CONTROL_PRESSED, "LRG_THEME_COLOR_CONTROL_PRESSED", "control-pressed" },
            { LRG_THEME_COLOR_INPUT, "LRG_THEME_COLOR_INPUT", "input" },
            { LRG_THEME_COLOR_FOCUS, "LRG_THEME_COLOR_FOCUS", "focus" },
            { LRG_THEME_COLOR_SELECTION, "LRG_THEME_COLOR_SELECTION", "selection" },
            { LRG_THEME_COLOR_TRACK, "LRG_THEME_COLOR_TRACK", "track" },
            { LRG_THEME_COLOR_HANDLE, "LRG_THEME_COLOR_HANDLE", "handle" },
            { LRG_THEME_COLOR_POPUP, "LRG_THEME_COLOR_POPUP", "popup" },
            { LRG_THEME_COLOR_TOOLTIP, "LRG_THEME_COLOR_TOOLTIP", "tooltip" },
            { LRG_THEME_COLOR_SHADOW, "LRG_THEME_COLOR_SHADOW", "shadow" },
            { LRG_THEME_COLOR_VEIL, "LRG_THEME_COLOR_VEIL", "veil" },
            { LRG_THEME_COLOR_SUCCESS, "LRG_THEME_COLOR_SUCCESS", "success" },
            { LRG_THEME_COLOR_WARNING, "LRG_THEME_COLOR_WARNING", "warning" },
            { LRG_THEME_COLOR_DANGER, "LRG_THEME_COLOR_DANGER", "danger" },
            { LRG_THEME_COLOR_LINK, "LRG_THEME_COLOR_LINK", "link" },
            { LRG_THEME_COLOR_DISABLED, "LRG_THEME_COLOR_DISABLED", "disabled" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgThemeColor"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_theme_metric_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_THEME_METRIC_FONT_SIZE, "LRG_THEME_METRIC_FONT_SIZE", "font-size" },
            { LRG_THEME_METRIC_FONT_SIZE_SMALL, "LRG_THEME_METRIC_FONT_SIZE_SMALL", "font-size-small" },
            { LRG_THEME_METRIC_FONT_SIZE_LARGE, "LRG_THEME_METRIC_FONT_SIZE_LARGE", "font-size-large" },
            { LRG_THEME_METRIC_FONT_SIZE_TITLE, "LRG_THEME_METRIC_FONT_SIZE_TITLE", "font-size-title" },
            { LRG_THEME_METRIC_CORNER_RADIUS, "LRG_THEME_METRIC_CORNER_RADIUS", "corner-radius" },
            { LRG_THEME_METRIC_BORDER_WIDTH, "LRG_THEME_METRIC_BORDER_WIDTH", "border-width" },
            { LRG_THEME_METRIC_CONTROL_HEIGHT, "LRG_THEME_METRIC_CONTROL_HEIGHT", "control-height" },
            { LRG_THEME_METRIC_PADDING_X, "LRG_THEME_METRIC_PADDING_X", "padding-x" },
            { LRG_THEME_METRIC_PADDING_Y, "LRG_THEME_METRIC_PADDING_Y", "padding-y" },
            { LRG_THEME_METRIC_SPACING, "LRG_THEME_METRIC_SPACING", "spacing" },
            { LRG_THEME_METRIC_ROW_HEIGHT, "LRG_THEME_METRIC_ROW_HEIGHT", "row-height" },
            { LRG_THEME_METRIC_POPUP_RADIUS, "LRG_THEME_METRIC_POPUP_RADIUS", "popup-radius" },
            { LRG_THEME_METRIC_SHADOW_BLUR, "LRG_THEME_METRIC_SHADOW_BLUR", "shadow-blur" },
            { LRG_THEME_METRIC_SHADOW_OFFSET_Y, "LRG_THEME_METRIC_SHADOW_OFFSET_Y", "shadow-offset-y" },
            { LRG_THEME_METRIC_FOCUS_RING_WIDTH, "LRG_THEME_METRIC_FOCUS_RING_WIDTH", "focus-ring-width" },
            { LRG_THEME_METRIC_SCROLLBAR_SIZE, "LRG_THEME_METRIC_SCROLLBAR_SIZE", "scrollbar-size" },
            { LRG_THEME_METRIC_CHECK_SIZE, "LRG_THEME_METRIC_CHECK_SIZE", "check-size" },
            { LRG_THEME_METRIC_HANDLE_SIZE, "LRG_THEME_METRIC_HANDLE_SIZE", "handle-size" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgThemeMetric"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_paint_gradient_kind_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_PAINT_GRADIENT_NONE, "LRG_PAINT_GRADIENT_NONE", "none" },
            { LRG_PAINT_GRADIENT_LINEAR, "LRG_PAINT_GRADIENT_LINEAR", "linear" },
            { LRG_PAINT_GRADIENT_RADIAL, "LRG_PAINT_GRADIENT_RADIAL", "radial" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgPaintGradientKind"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_popup_placement_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_POPUP_PLACEMENT_BELOW, "LRG_POPUP_PLACEMENT_BELOW", "below" },
            { LRG_POPUP_PLACEMENT_ABOVE, "LRG_POPUP_PLACEMENT_ABOVE", "above" },
            { LRG_POPUP_PLACEMENT_RIGHT, "LRG_POPUP_PLACEMENT_RIGHT", "right" },
            { LRG_POPUP_PLACEMENT_LEFT, "LRG_POPUP_PLACEMENT_LEFT", "left" },
            { LRG_POPUP_PLACEMENT_CENTER, "LRG_POPUP_PLACEMENT_CENTER", "center" },
            { LRG_POPUP_PLACEMENT_AT_POINTER, "LRG_POPUP_PLACEMENT_AT_POINTER", "at-pointer" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgPopupPlacement"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_toast_mode_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_TOAST_MODE_REPLACE, "LRG_TOAST_MODE_REPLACE", "replace" },
            { LRG_TOAST_MODE_SEQUENCE, "LRG_TOAST_MODE_SEQUENCE", "sequence" },
            { LRG_TOAST_MODE_STACK, "LRG_TOAST_MODE_STACK", "stack" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgToastMode"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_checkbox_style_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_CHECKBOX_STYLE_CHECK, "LRG_CHECKBOX_STYLE_CHECK", "check" },
            { LRG_CHECKBOX_STYLE_RADIO, "LRG_CHECKBOX_STYLE_RADIO", "radio" },
            { LRG_CHECKBOX_STYLE_SWITCH, "LRG_CHECKBOX_STYLE_SWITCH", "switch" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgCheckboxStyle"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_selection_mode_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_SELECTION_MODE_NONE, "LRG_SELECTION_MODE_NONE", "none" },
            { LRG_SELECTION_MODE_SINGLE, "LRG_SELECTION_MODE_SINGLE", "single" },
            { LRG_SELECTION_MODE_MULTIPLE, "LRG_SELECTION_MODE_MULTIPLE", "multiple" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgSelectionMode"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_paint_prim_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_PAINT_PRIM_RECT, "LRG_PAINT_PRIM_RECT", "rect" },
            { LRG_PAINT_PRIM_SHADOW, "LRG_PAINT_PRIM_SHADOW", "shadow" },
            { LRG_PAINT_PRIM_LINE, "LRG_PAINT_PRIM_LINE", "line" },
            { LRG_PAINT_PRIM_IMAGE, "LRG_PAINT_PRIM_IMAGE", "image" },
            { LRG_PAINT_PRIM_TRIANGLE, "LRG_PAINT_PRIM_TRIANGLE", "triangle" },
            { LRG_PAINT_PRIM_BLUR, "LRG_PAINT_PRIM_BLUR", "blur" },
            { LRG_PAINT_PRIM_GLASS, "LRG_PAINT_PRIM_GLASS", "glass" },
            { LRG_PAINT_PRIM_EFFECT, "LRG_PAINT_PRIM_EFFECT", "effect" },
            { LRG_PAINT_PRIM_CURVE, "LRG_PAINT_PRIM_CURVE", "curve" },
            { LRG_PAINT_PRIM_GLYPH, "LRG_PAINT_PRIM_GLYPH", "glyph" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgPaintPrim"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_paint_command_kind_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_PAINT_COMMAND_INSTANCES, "LRG_PAINT_COMMAND_INSTANCES", "instances" },
            { LRG_PAINT_COMMAND_CALLBACK, "LRG_PAINT_COMMAND_CALLBACK", "callback" },
            { LRG_PAINT_COMMAND_BACKDROP, "LRG_PAINT_COMMAND_BACKDROP", "backdrop" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgPaintCommandKind"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_paint_material_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_PAINT_MATERIAL_NONE, "LRG_PAINT_MATERIAL_NONE", "none" },
            { LRG_PAINT_MATERIAL_BLUR, "LRG_PAINT_MATERIAL_BLUR", "blur" },
            { LRG_PAINT_MATERIAL_GLASS, "LRG_PAINT_MATERIAL_GLASS", "glass" },
            { LRG_PAINT_MATERIAL_FROSTED, "LRG_PAINT_MATERIAL_FROSTED", "frosted" },
            { LRG_PAINT_MATERIAL_TINTED, "LRG_PAINT_MATERIAL_TINTED", "tinted" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgPaintMaterial"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_icon_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_ICON_NONE, "LRG_ICON_NONE", "none" },
            { LRG_ICON_CHECK, "LRG_ICON_CHECK", "check" },
            { LRG_ICON_CROSS, "LRG_ICON_CROSS", "cross" },
            { LRG_ICON_CHEVRON_UP, "LRG_ICON_CHEVRON_UP", "chevron-up" },
            { LRG_ICON_CHEVRON_DOWN, "LRG_ICON_CHEVRON_DOWN", "chevron-down" },
            { LRG_ICON_CHEVRON_LEFT, "LRG_ICON_CHEVRON_LEFT", "chevron-left" },
            { LRG_ICON_CHEVRON_RIGHT, "LRG_ICON_CHEVRON_RIGHT", "chevron-right" },
            { LRG_ICON_PLUS, "LRG_ICON_PLUS", "plus" },
            { LRG_ICON_MINUS, "LRG_ICON_MINUS", "minus" },
            { LRG_ICON_SEARCH, "LRG_ICON_SEARCH", "search" },
            { LRG_ICON_MENU, "LRG_ICON_MENU", "menu" },
            { LRG_ICON_GEAR, "LRG_ICON_GEAR", "gear" },
            { LRG_ICON_STAR, "LRG_ICON_STAR", "star" },
            { LRG_ICON_STAR_HALF, "LRG_ICON_STAR_HALF", "star-half" },
            { LRG_ICON_STAR_OUTLINE, "LRG_ICON_STAR_OUTLINE", "star-outline" },
            { LRG_ICON_HEART, "LRG_ICON_HEART", "heart" },
            { LRG_ICON_PLAY, "LRG_ICON_PLAY", "play" },
            { LRG_ICON_PAUSE, "LRG_ICON_PAUSE", "pause" },
            { LRG_ICON_STOP, "LRG_ICON_STOP", "stop" },
            { LRG_ICON_INFO, "LRG_ICON_INFO", "info" },
            { LRG_ICON_WARNING, "LRG_ICON_WARNING", "warning" },
            { LRG_ICON_CLOSE, "LRG_ICON_CLOSE", "close" },
            { LRG_ICON_ARROW_LEFT, "LRG_ICON_ARROW_LEFT", "arrow-left" },
            { LRG_ICON_ARROW_RIGHT, "LRG_ICON_ARROW_RIGHT", "arrow-right" },
            { LRG_ICON_FOLDER, "LRG_ICON_FOLDER", "folder" },
            { LRG_ICON_FILE, "LRG_ICON_FILE", "file" },
            { LRG_ICON_EYE, "LRG_ICON_EYE", "eye" },
            { LRG_ICON_LOCK, "LRG_ICON_LOCK", "lock" },
            { LRG_ICON_HOME, "LRG_ICON_HOME", "home" },
            { LRG_ICON_TRASH, "LRG_ICON_TRASH", "trash" },
            { LRG_ICON_EDIT, "LRG_ICON_EDIT", "edit" },
            { LRG_ICON_REFRESH, "LRG_ICON_REFRESH", "refresh" },
            { LRG_ICON_DOWNLOAD, "LRG_ICON_DOWNLOAD", "download" },
            { LRG_ICON_UPLOAD, "LRG_ICON_UPLOAD", "upload" },
            { LRG_ICON_CALENDAR, "LRG_ICON_CALENDAR", "calendar" },
            { LRG_ICON_CLOCK, "LRG_ICON_CLOCK", "clock" },
            { LRG_ICON_USER, "LRG_ICON_USER", "user" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgIcon"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_widget_direction_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_WIDGET_DIRECTION_INHERIT, "LRG_WIDGET_DIRECTION_INHERIT", "inherit" },
            { LRG_WIDGET_DIRECTION_LTR, "LRG_WIDGET_DIRECTION_LTR", "ltr" },
            { LRG_WIDGET_DIRECTION_RTL, "LRG_WIDGET_DIRECTION_RTL", "rtl" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgWidgetDirection"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_glsl_dialect_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_GLSL_DIALECT_AUTO, "LRG_GLSL_DIALECT_AUTO", "auto" },
            { LRG_GLSL_DIALECT_GLSL_330, "LRG_GLSL_DIALECT_GLSL_330", "glsl-330" },
            { LRG_GLSL_DIALECT_GLSL_ES_300, "LRG_GLSL_DIALECT_GLSL_ES_300", "glsl-es-300" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgGlslDialect"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GQuark
lrg_texture_error_quark (void)
{
    return g_quark_from_static_string ("lrg-texture-error-quark");
}

GType
lrg_texture_error_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_TEXTURE_ERROR_INVALID, "LRG_TEXTURE_ERROR_INVALID", "invalid" },
            { LRG_TEXTURE_ERROR_TRUNCATED, "LRG_TEXTURE_ERROR_TRUNCATED", "truncated" },
            { LRG_TEXTURE_ERROR_UNSUPPORTED, "LRG_TEXTURE_ERROR_UNSUPPORTED", "unsupported" },
            { LRG_TEXTURE_ERROR_UPLOAD, "LRG_TEXTURE_ERROR_UPLOAD", "upload" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgTextureError"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_texture_compression_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_TEXTURE_COMPRESSION_S3TC, "LRG_TEXTURE_COMPRESSION_S3TC", "s3tc" },
            { LRG_TEXTURE_COMPRESSION_ETC2, "LRG_TEXTURE_COMPRESSION_ETC2", "etc2" },
            { LRG_TEXTURE_COMPRESSION_ASTC, "LRG_TEXTURE_COMPRESSION_ASTC", "astc" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgTextureCompression"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_gpu_cap_override_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_GPU_CAP_OVERRIDE_AUTO, "LRG_GPU_CAP_OVERRIDE_AUTO", "auto" },
            { LRG_GPU_CAP_OVERRIDE_SUPPORTED, "LRG_GPU_CAP_OVERRIDE_SUPPORTED", "supported" },
            { LRG_GPU_CAP_OVERRIDE_UNSUPPORTED, "LRG_GPU_CAP_OVERRIDE_UNSUPPORTED", "unsupported" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgGpuCapOverride"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_texture_fallback_format_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_TEXTURE_FALLBACK_DEFAULT, "LRG_TEXTURE_FALLBACK_DEFAULT", "default" },
            { LRG_TEXTURE_FALLBACK_RGBA8, "LRG_TEXTURE_FALLBACK_RGBA8", "rgba8" },
            { LRG_TEXTURE_FALLBACK_RGB565, "LRG_TEXTURE_FALLBACK_RGB565", "rgb565" },
            { LRG_TEXTURE_FALLBACK_RGBA4444, "LRG_TEXTURE_FALLBACK_RGBA4444", "rgba4444" },
            { LRG_TEXTURE_FALLBACK_RGBA5551, "LRG_TEXTURE_FALLBACK_RGBA5551", "rgba5551" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgTextureFallbackFormat"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_resample_filter_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_RESAMPLE_FILTER_BOX, "LRG_RESAMPLE_FILTER_BOX", "box" },
            { LRG_RESAMPLE_FILTER_MITCHELL, "LRG_RESAMPLE_FILTER_MITCHELL", "mitchell" },
            { LRG_RESAMPLE_FILTER_LANCZOS3, "LRG_RESAMPLE_FILTER_LANCZOS3", "lanczos3" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgResampleFilter"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_frame_side_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_FRAME_SIDE_ABOVE, "LRG_FRAME_SIDE_ABOVE", "above" },
            { LRG_FRAME_SIDE_BELOW, "LRG_FRAME_SIDE_BELOW", "below" },
            { LRG_FRAME_SIDE_LEFT, "LRG_FRAME_SIDE_LEFT", "left" },
            { LRG_FRAME_SIDE_RIGHT, "LRG_FRAME_SIDE_RIGHT", "right" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgFrameSide"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_frame_align_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_FRAME_ALIGN_START, "LRG_FRAME_ALIGN_START", "start" },
            { LRG_FRAME_ALIGN_CENTER, "LRG_FRAME_ALIGN_CENTER", "center" },
            { LRG_FRAME_ALIGN_END, "LRG_FRAME_ALIGN_END", "end" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgFrameAlign"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_viseme_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_VISEME_REST, "LRG_VISEME_REST", "rest" },
            { LRG_VISEME_A, "LRG_VISEME_A", "a" },
            { LRG_VISEME_E, "LRG_VISEME_E", "e" },
            { LRG_VISEME_I, "LRG_VISEME_I", "i" },
            { LRG_VISEME_O, "LRG_VISEME_O", "o" },
            { LRG_VISEME_U, "LRG_VISEME_U", "u" },
            { LRG_VISEME_MBP, "LRG_VISEME_MBP", "mbp" },
            { LRG_VISEME_FV, "LRG_VISEME_FV", "fv" },
            { LRG_VISEME_L, "LRG_VISEME_L", "l" },
            { LRG_VISEME_WQ, "LRG_VISEME_WQ", "wq" },
            { LRG_VISEME_CDGKNRSTYZ, "LRG_VISEME_CDGKNRSTYZ", "cdgknrstyz" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgViseme"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_shape_category_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_SHAPE_CATEGORY_MOUTH, "LRG_SHAPE_CATEGORY_MOUTH", "mouth" },
            { LRG_SHAPE_CATEGORY_EYES, "LRG_SHAPE_CATEGORY_EYES", "eyes" },
            { LRG_SHAPE_CATEGORY_BROWS, "LRG_SHAPE_CATEGORY_BROWS", "brows" },
            { LRG_SHAPE_CATEGORY_MOOD, "LRG_SHAPE_CATEGORY_MOOD", "mood" },
            { LRG_SHAPE_CATEGORY_BODY, "LRG_SHAPE_CATEGORY_BODY", "body" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgShapeCategory"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}

GType
lrg_lip_sync_error_get_type (void)
{
    static gsize g_define_type_id__volatile = 0;

    if (g_once_init_enter (&g_define_type_id__volatile))
    {
        static const GEnumValue values[] = {
            { LRG_LIP_SYNC_ERROR_PARSE, "LRG_LIP_SYNC_ERROR_PARSE", "parse" },
            { LRG_LIP_SYNC_ERROR_INVALID, "LRG_LIP_SYNC_ERROR_INVALID", "invalid" },
            { LRG_LIP_SYNC_ERROR_IO, "LRG_LIP_SYNC_ERROR_IO", "io" },
            { 0, NULL, NULL }
        };
        GType g_define_type_id =
            g_enum_register_static (g_intern_static_string ("LrgLipSyncError"), values);
        g_once_init_leave (&g_define_type_id__volatile, g_define_type_id);
    }

    return g_define_type_id__volatile;
}
