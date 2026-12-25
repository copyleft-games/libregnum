/* lrg-enums.h
 *
 * Copyright 2025 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Enumerations for Libregnum with GType registration.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "lrg-version.h"

G_BEGIN_DECLS

/* ==========================================================================
 * Error Domains
 * ========================================================================== */

/**
 * LRG_ENGINE_ERROR:
 *
 * Error domain for engine errors.
 */
#define LRG_ENGINE_ERROR (lrg_engine_error_quark ())

LRG_AVAILABLE_IN_ALL
GQuark lrg_engine_error_quark (void);

/**
 * LrgEngineError:
 * @LRG_ENGINE_ERROR_FAILED: Generic failure
 * @LRG_ENGINE_ERROR_INIT: Initialization error
 * @LRG_ENGINE_ERROR_STATE: Invalid state error
 *
 * Error codes for the engine.
 */
typedef enum
{
    LRG_ENGINE_ERROR_FAILED,
    LRG_ENGINE_ERROR_INIT,
    LRG_ENGINE_ERROR_STATE
} LrgEngineError;

LRG_AVAILABLE_IN_ALL
GType lrg_engine_error_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_ENGINE_ERROR (lrg_engine_error_get_type ())

/**
 * LRG_DATA_LOADER_ERROR:
 *
 * Error domain for data loader errors.
 */
#define LRG_DATA_LOADER_ERROR (lrg_data_loader_error_quark ())

LRG_AVAILABLE_IN_ALL
GQuark lrg_data_loader_error_quark (void);

/**
 * LrgDataLoaderError:
 * @LRG_DATA_LOADER_ERROR_FAILED: Generic failure
 * @LRG_DATA_LOADER_ERROR_IO: I/O error (file not found, etc.)
 * @LRG_DATA_LOADER_ERROR_PARSE: YAML parsing error
 * @LRG_DATA_LOADER_ERROR_TYPE: Type mismatch or unknown type
 * @LRG_DATA_LOADER_ERROR_PROPERTY: Property error (missing required, invalid value)
 *
 * Error codes for the data loader.
 */
typedef enum
{
    LRG_DATA_LOADER_ERROR_FAILED,
    LRG_DATA_LOADER_ERROR_IO,
    LRG_DATA_LOADER_ERROR_PARSE,
    LRG_DATA_LOADER_ERROR_TYPE,
    LRG_DATA_LOADER_ERROR_PROPERTY
} LrgDataLoaderError;

LRG_AVAILABLE_IN_ALL
GType lrg_data_loader_error_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_DATA_LOADER_ERROR (lrg_data_loader_error_get_type ())

/**
 * LRG_MOD_ERROR:
 *
 * Error domain for mod system errors.
 */
#define LRG_MOD_ERROR (lrg_mod_error_quark ())

LRG_AVAILABLE_IN_ALL
GQuark lrg_mod_error_quark (void);

/**
 * LRG_ASSET_MANAGER_ERROR:
 *
 * Error domain for asset manager errors.
 */
#define LRG_ASSET_MANAGER_ERROR (lrg_asset_manager_error_quark ())

LRG_AVAILABLE_IN_ALL
GQuark lrg_asset_manager_error_quark (void);

/**
 * LrgAssetManagerError:
 * @LRG_ASSET_MANAGER_ERROR_NOT_FOUND: Asset file not found in any search path
 * @LRG_ASSET_MANAGER_ERROR_LOAD_FAILED: Asset loading failed
 * @LRG_ASSET_MANAGER_ERROR_INVALID_TYPE: Wrong asset type requested
 *
 * Error codes for the asset manager.
 */
typedef enum
{
    LRG_ASSET_MANAGER_ERROR_NOT_FOUND,
    LRG_ASSET_MANAGER_ERROR_LOAD_FAILED,
    LRG_ASSET_MANAGER_ERROR_INVALID_TYPE
} LrgAssetManagerError;

LRG_AVAILABLE_IN_ALL
GType lrg_asset_manager_error_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_ASSET_MANAGER_ERROR (lrg_asset_manager_error_get_type ())

/**
 * LrgModError:
 * @LRG_MOD_ERROR_FAILED: Generic failure
 * @LRG_MOD_ERROR_NOT_FOUND: Mod not found
 * @LRG_MOD_ERROR_LOAD_FAILED: Failed to load mod
 * @LRG_MOD_ERROR_INVALID_MANIFEST: Invalid manifest format
 * @LRG_MOD_ERROR_MISSING_DEPENDENCY: Required dependency not found
 * @LRG_MOD_ERROR_VERSION: Version constraint not satisfied
 * @LRG_MOD_ERROR_CIRCULAR: Circular dependency detected
 *
 * Error codes for the mod system.
 */
typedef enum
{
    LRG_MOD_ERROR_FAILED,
    LRG_MOD_ERROR_NOT_FOUND,
    LRG_MOD_ERROR_LOAD_FAILED,
    LRG_MOD_ERROR_INVALID_MANIFEST,
    LRG_MOD_ERROR_MISSING_DEPENDENCY,
    LRG_MOD_ERROR_VERSION,
    LRG_MOD_ERROR_CIRCULAR
} LrgModError;

LRG_AVAILABLE_IN_ALL
GType lrg_mod_error_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_MOD_ERROR (lrg_mod_error_get_type ())

/* ==========================================================================
 * Engine State
 * ========================================================================== */

/**
 * LrgEngineState:
 * @LRG_ENGINE_STATE_UNINITIALIZED: Engine not yet initialized
 * @LRG_ENGINE_STATE_INITIALIZING: Engine is starting up
 * @LRG_ENGINE_STATE_RUNNING: Engine is running normally
 * @LRG_ENGINE_STATE_PAUSED: Engine is paused
 * @LRG_ENGINE_STATE_SHUTTING_DOWN: Engine is shutting down
 * @LRG_ENGINE_STATE_TERMINATED: Engine has terminated
 *
 * The state of the engine.
 */
typedef enum
{
    LRG_ENGINE_STATE_UNINITIALIZED,
    LRG_ENGINE_STATE_INITIALIZING,
    LRG_ENGINE_STATE_RUNNING,
    LRG_ENGINE_STATE_PAUSED,
    LRG_ENGINE_STATE_SHUTTING_DOWN,
    LRG_ENGINE_STATE_TERMINATED
} LrgEngineState;

LRG_AVAILABLE_IN_ALL
GType lrg_engine_state_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_ENGINE_STATE (lrg_engine_state_get_type ())

/* ==========================================================================
 * Input Types
 * ========================================================================== */

/**
 * LrgInputBindingType:
 * @LRG_INPUT_BINDING_KEYBOARD: Keyboard key binding
 * @LRG_INPUT_BINDING_MOUSE_BUTTON: Mouse button binding
 * @LRG_INPUT_BINDING_GAMEPAD_BUTTON: Gamepad button binding
 * @LRG_INPUT_BINDING_GAMEPAD_AXIS: Gamepad axis binding
 *
 * Type of input binding.
 */
typedef enum
{
    LRG_INPUT_BINDING_KEYBOARD,
    LRG_INPUT_BINDING_MOUSE_BUTTON,
    LRG_INPUT_BINDING_GAMEPAD_BUTTON,
    LRG_INPUT_BINDING_GAMEPAD_AXIS
} LrgInputBindingType;

LRG_AVAILABLE_IN_ALL
GType lrg_input_binding_type_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_INPUT_BINDING_TYPE (lrg_input_binding_type_get_type ())

/**
 * LrgInputModifiers:
 * @LRG_INPUT_MODIFIER_NONE: No modifier
 * @LRG_INPUT_MODIFIER_SHIFT: Shift key
 * @LRG_INPUT_MODIFIER_CTRL: Control key
 * @LRG_INPUT_MODIFIER_ALT: Alt key
 * @LRG_INPUT_MODIFIER_SUPER: Super (Windows / Command / Meta) key
 *
 * Input modifier flags.
 */
typedef enum /*< flags >*/
{
    LRG_INPUT_MODIFIER_NONE  = 0,
    LRG_INPUT_MODIFIER_SHIFT = 1 << 0,
    LRG_INPUT_MODIFIER_CTRL  = 1 << 1,
    LRG_INPUT_MODIFIER_ALT   = 1 << 2,
    LRG_INPUT_MODIFIER_SUPER = 1 << 3
} LrgInputModifiers;

LRG_AVAILABLE_IN_ALL
GType lrg_input_modifiers_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_INPUT_MODIFIERS (lrg_input_modifiers_get_type ())

/**
 * LrgGamepadType:
 * @LRG_GAMEPAD_TYPE_UNKNOWN: Unknown or undetected controller
 * @LRG_GAMEPAD_TYPE_XBOX: Xbox controller (360, One, Series X|S)
 * @LRG_GAMEPAD_TYPE_PLAYSTATION: PlayStation controller (DS4, DualSense)
 * @LRG_GAMEPAD_TYPE_SWITCH: Nintendo Switch controller (Pro, Joy-Con)
 * @LRG_GAMEPAD_TYPE_STEAM_DECK: Steam Deck controller
 * @LRG_GAMEPAD_TYPE_GENERIC: Generic/unrecognized controller (uses Xbox names)
 *
 * The type of gamepad controller connected. Used for displaying
 * controller-specific button names in UI prompts.
 */
typedef enum
{
    LRG_GAMEPAD_TYPE_UNKNOWN,
    LRG_GAMEPAD_TYPE_XBOX,
    LRG_GAMEPAD_TYPE_PLAYSTATION,
    LRG_GAMEPAD_TYPE_SWITCH,
    LRG_GAMEPAD_TYPE_STEAM_DECK,
    LRG_GAMEPAD_TYPE_GENERIC
} LrgGamepadType;

LRG_AVAILABLE_IN_ALL
GType lrg_gamepad_type_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_GAMEPAD_TYPE (lrg_gamepad_type_get_type ())

/**
 * LrgControllerFamily:
 * @LRG_CONTROLLER_FAMILY_UNKNOWN: no controller connected
 * @LRG_CONTROLLER_FAMILY_GENERIC: a controller that matches no family
 *   (uses the Xbox glyphs, which is what the SDL/GLFW mapping gives)
 * @LRG_CONTROLLER_FAMILY_XBOX_360: Xbox 360 controller (also the pad Steam
 *   Input and xpad present for any controller)
 * @LRG_CONTROLLER_FAMILY_XBOX_ONE: Xbox One controller
 * @LRG_CONTROLLER_FAMILY_XBOX_SERIES: Xbox Series X|S / Elite Series 2
 * @LRG_CONTROLLER_FAMILY_DUALSHOCK4: Sony DualShock 4
 * @LRG_CONTROLLER_FAMILY_DUALSENSE: Sony DualSense
 * @LRG_CONTROLLER_FAMILY_DUALSENSE_EDGE: Sony DualSense Edge
 * @LRG_CONTROLLER_FAMILY_SWITCH_PRO: Nintendo Switch Pro controller and
 *   Joy-Con pairs
 * @LRG_CONTROLLER_FAMILY_STEAM_CONTROLLER: Valve's original Steam Controller
 * @LRG_CONTROLLER_FAMILY_STEAM_DECK: the Steam Deck's built-in controls
 * @LRG_CONTROLLER_FAMILY_STEAM_FRAME: the Steam Frame's controllers
 * @LRG_CONTROLLER_FAMILY_STEAM_CONTROLLER_2026: Valve's 2026 Steam
 *   Controller (two sticks, two trackpads, four back grips, a gyro)
 *
 * The finer-grained family of a connected controller, which decides the
 * button glyphs a game shows and the preset input map it offers.  Values
 * are append-only; the nicks are stable (config files and scripts use them).
 * #LrgGamepadType stays the coarse grouping (see
 * lrg_controller_family_get_gamepad_type()).
 *
 * Since: 1.0
 */
typedef enum
{
    LRG_CONTROLLER_FAMILY_UNKNOWN,
    LRG_CONTROLLER_FAMILY_GENERIC,
    LRG_CONTROLLER_FAMILY_XBOX_360,
    LRG_CONTROLLER_FAMILY_XBOX_ONE,
    LRG_CONTROLLER_FAMILY_XBOX_SERIES,
    LRG_CONTROLLER_FAMILY_DUALSHOCK4,
    LRG_CONTROLLER_FAMILY_DUALSENSE,
    LRG_CONTROLLER_FAMILY_DUALSENSE_EDGE,
    LRG_CONTROLLER_FAMILY_SWITCH_PRO,
    LRG_CONTROLLER_FAMILY_STEAM_CONTROLLER,
    LRG_CONTROLLER_FAMILY_STEAM_DECK,
    LRG_CONTROLLER_FAMILY_STEAM_FRAME,
    LRG_CONTROLLER_FAMILY_STEAM_CONTROLLER_2026
} LrgControllerFamily;

LRG_AVAILABLE_IN_ALL
GType lrg_controller_family_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_CONTROLLER_FAMILY (lrg_controller_family_get_type ())

/**
 * LrgControllerControl:
 * @LRG_CONTROLLER_CONTROL_UNKNOWN: no control
 * @LRG_CONTROLLER_CONTROL_DPAD_UP: d-pad up (the first 17 values equal
 *   #GrlGamepadButton, so a button casts straight to a control)
 * @LRG_CONTROLLER_CONTROL_DPAD_RIGHT: d-pad right
 * @LRG_CONTROLLER_CONTROL_DPAD_DOWN: d-pad down
 * @LRG_CONTROLLER_CONTROL_DPAD_LEFT: d-pad left
 * @LRG_CONTROLLER_CONTROL_FACE_NORTH: the top face button (Y, Triangle)
 * @LRG_CONTROLLER_CONTROL_FACE_EAST: the right face button (B, Circle)
 * @LRG_CONTROLLER_CONTROL_FACE_SOUTH: the bottom face button (A, Cross)
 * @LRG_CONTROLLER_CONTROL_FACE_WEST: the left face button (X, Square)
 * @LRG_CONTROLLER_CONTROL_LEFT_BUMPER: left shoulder (LB, L1)
 * @LRG_CONTROLLER_CONTROL_LEFT_TRIGGER: left trigger (LT, L2)
 * @LRG_CONTROLLER_CONTROL_RIGHT_BUMPER: right shoulder (RB, R1)
 * @LRG_CONTROLLER_CONTROL_RIGHT_TRIGGER: right trigger (RT, R2)
 * @LRG_CONTROLLER_CONTROL_VIEW: the small left centre button (View, Share)
 * @LRG_CONTROLLER_CONTROL_GUIDE: the centre button (Guide, PS, Steam)
 * @LRG_CONTROLLER_CONTROL_MENU: the small right centre button (Menu, Options)
 * @LRG_CONTROLLER_CONTROL_LEFT_STICK_CLICK: left stick pressed in
 * @LRG_CONTROLLER_CONTROL_RIGHT_STICK_CLICK: right stick pressed in
 * @LRG_CONTROLLER_CONTROL_BACK_LEFT_UPPER: upper left back paddle or grip
 *   (Deck L4, Frame left grip, DualSense Edge function buttons)
 * @LRG_CONTROLLER_CONTROL_BACK_RIGHT_UPPER: upper right back paddle or grip
 * @LRG_CONTROLLER_CONTROL_BACK_LEFT_LOWER: lower left back paddle (Deck L5)
 * @LRG_CONTROLLER_CONTROL_BACK_RIGHT_LOWER: lower right back paddle (Deck R5)
 * @LRG_CONTROLLER_CONTROL_TOUCHPAD: the DualShock 4 / DualSense touchpad click
 * @LRG_CONTROLLER_CONTROL_QUICK_ACCESS: the Deck's "..." quick access button
 * @LRG_CONTROLLER_CONTROL_LEFT_STICK: the left stick's motion
 * @LRG_CONTROLLER_CONTROL_RIGHT_STICK: the right stick's motion (the 2015
 *   Steam Controller's right trackpad, which stands in for a right stick)
 * @LRG_CONTROLLER_CONTROL_LEFT_TRACKPAD: the left trackpad's touch position
 *   (Steam Controller, Steam Deck)
 * @LRG_CONTROLLER_CONTROL_RIGHT_TRACKPAD: the right trackpad's touch position
 * @LRG_CONTROLLER_CONTROL_LEFT_TRACKPAD_CLICK: the left trackpad pressed in
 * @LRG_CONTROLLER_CONTROL_RIGHT_TRACKPAD_CLICK: the right trackpad pressed in
 * @LRG_CONTROLLER_CONTROL_GYRO: the controller's motion sensor (gyro aim)
 *
 * A physical control a glyph can be looked up for.  Raylib/GLFW only report
 * the standard gamepad buttons (the first values).  On Valve hardware the
 * back grips, the trackpads, the quick access button and the gyro are read
 * through #LrgInputSteamController (Linux evdev, no Steam client needed);
 * elsewhere they reach a game through Steam Input or the OS driver mapping
 * them to a standard button, and are glyph-only.  Values are append-only.
 *
 * Since: 1.0
 */
typedef enum
{
    LRG_CONTROLLER_CONTROL_UNKNOWN,
    LRG_CONTROLLER_CONTROL_DPAD_UP,
    LRG_CONTROLLER_CONTROL_DPAD_RIGHT,
    LRG_CONTROLLER_CONTROL_DPAD_DOWN,
    LRG_CONTROLLER_CONTROL_DPAD_LEFT,
    LRG_CONTROLLER_CONTROL_FACE_NORTH,
    LRG_CONTROLLER_CONTROL_FACE_EAST,
    LRG_CONTROLLER_CONTROL_FACE_SOUTH,
    LRG_CONTROLLER_CONTROL_FACE_WEST,
    LRG_CONTROLLER_CONTROL_LEFT_BUMPER,
    LRG_CONTROLLER_CONTROL_LEFT_TRIGGER,
    LRG_CONTROLLER_CONTROL_RIGHT_BUMPER,
    LRG_CONTROLLER_CONTROL_RIGHT_TRIGGER,
    LRG_CONTROLLER_CONTROL_VIEW,
    LRG_CONTROLLER_CONTROL_GUIDE,
    LRG_CONTROLLER_CONTROL_MENU,
    LRG_CONTROLLER_CONTROL_LEFT_STICK_CLICK,
    LRG_CONTROLLER_CONTROL_RIGHT_STICK_CLICK,
    LRG_CONTROLLER_CONTROL_BACK_LEFT_UPPER,
    LRG_CONTROLLER_CONTROL_BACK_RIGHT_UPPER,
    LRG_CONTROLLER_CONTROL_BACK_LEFT_LOWER,
    LRG_CONTROLLER_CONTROL_BACK_RIGHT_LOWER,
    LRG_CONTROLLER_CONTROL_TOUCHPAD,
    LRG_CONTROLLER_CONTROL_QUICK_ACCESS,
    LRG_CONTROLLER_CONTROL_LEFT_STICK,
    LRG_CONTROLLER_CONTROL_RIGHT_STICK,
    LRG_CONTROLLER_CONTROL_LEFT_TRACKPAD,
    LRG_CONTROLLER_CONTROL_RIGHT_TRACKPAD,
    LRG_CONTROLLER_CONTROL_LEFT_TRACKPAD_CLICK,
    LRG_CONTROLLER_CONTROL_RIGHT_TRACKPAD_CLICK,
    LRG_CONTROLLER_CONTROL_GYRO
} LrgControllerControl;

LRG_AVAILABLE_IN_ALL
GType lrg_controller_control_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_CONTROLLER_CONTROL (lrg_controller_control_get_type ())

/**
 * LrgGyroAimSpace:
 * @LRG_GYRO_AIM_SPACE_LOCAL: yaw and pitch around the controller's own
 *   axes: turning means twisting the pad flat on the table
 * @LRG_GYRO_AIM_SPACE_PLAYER: yaw around gravity (the accelerometer's "up"),
 *   so turning the whole pad left turns left however it is tilted; pitch
 *   stays the pad's own
 *
 * How #LrgGyroAim turns controller rotation into look yaw.
 *
 * Since: 0.33
 */
typedef enum
{
    LRG_GYRO_AIM_SPACE_LOCAL,
    LRG_GYRO_AIM_SPACE_PLAYER
} LrgGyroAimSpace;

LRG_AVAILABLE_IN_ALL
GType lrg_gyro_aim_space_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_GYRO_AIM_SPACE (lrg_gyro_aim_space_get_type ())

/**
 * LrgSteamInputActionKind:
 * @LRG_STEAM_INPUT_ACTION_KIND_NONE: no such action
 * @LRG_STEAM_INPUT_ACTION_KIND_BUTTON: a digital action (Steam Input "Button")
 * @LRG_STEAM_INPUT_ACTION_KIND_ANALOG_TRIGGER: a one-dimensional analog
 *   action (Steam Input "AnalogTrigger"), 0.0 to 1.0
 * @LRG_STEAM_INPUT_ACTION_KIND_STICK: a two-dimensional analog action
 *   (Steam Input "StickPadGyro")
 *
 * The kind of an action in an #LrgSteamInputManifest.
 *
 * Since: 0.33
 */
typedef enum
{
    LRG_STEAM_INPUT_ACTION_KIND_NONE,
    LRG_STEAM_INPUT_ACTION_KIND_BUTTON,
    LRG_STEAM_INPUT_ACTION_KIND_ANALOG_TRIGGER,
    LRG_STEAM_INPUT_ACTION_KIND_STICK
} LrgSteamInputActionKind;

LRG_AVAILABLE_IN_ALL
GType lrg_steam_input_action_kind_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_STEAM_INPUT_ACTION_KIND (lrg_steam_input_action_kind_get_type ())

/**
 * LrgSteamInputStickMode:
 * @LRG_STEAM_INPUT_STICK_MODE_JOYSTICK_MOVE: a stick-like position, -1.0 to
 *   1.0 per axis (Steam Input "joystick_move"): movement
 * @LRG_STEAM_INPUT_STICK_MODE_ABSOLUTE_MOUSE: mouse-like deltas (Steam
 *   Input "absolute_mouse"): camera look, so trackpads and gyro can drive it
 *
 * The input_mode of a stick action in an #LrgSteamInputManifest.
 *
 * Since: 0.33
 */
typedef enum
{
    LRG_STEAM_INPUT_STICK_MODE_JOYSTICK_MOVE,
    LRG_STEAM_INPUT_STICK_MODE_ABSOLUTE_MOUSE
} LrgSteamInputStickMode;

LRG_AVAILABLE_IN_ALL
GType lrg_steam_input_stick_mode_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_STEAM_INPUT_STICK_MODE (lrg_steam_input_stick_mode_get_type ())

/* ==========================================================================
 * Dialog System
 * ========================================================================== */

/**
 * LRG_DIALOG_ERROR:
 *
 * Error domain for dialog system errors.
 */
#define LRG_DIALOG_ERROR (lrg_dialog_error_quark ())

LRG_AVAILABLE_IN_ALL
GQuark lrg_dialog_error_quark (void);

/**
 * LrgDialogError:
 * @LRG_DIALOG_ERROR_FAILED: Generic failure
 * @LRG_DIALOG_ERROR_INVALID_NODE: Invalid or missing node reference
 * @LRG_DIALOG_ERROR_NO_TREE: No dialog tree set
 * @LRG_DIALOG_ERROR_CONDITION: Condition evaluation failed
 *
 * Error codes for the dialog system.
 */
typedef enum
{
    LRG_DIALOG_ERROR_FAILED,
    LRG_DIALOG_ERROR_INVALID_NODE,
    LRG_DIALOG_ERROR_NO_TREE,
    LRG_DIALOG_ERROR_CONDITION
} LrgDialogError;

LRG_AVAILABLE_IN_ALL
GType lrg_dialog_error_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_DIALOG_ERROR (lrg_dialog_error_get_type ())

/* ==========================================================================
 * Behavior Tree
 * ========================================================================== */

/**
 * LrgBTStatus:
 * @LRG_BT_STATUS_INVALID: Node has not been ticked yet
 * @LRG_BT_STATUS_SUCCESS: Node succeeded
 * @LRG_BT_STATUS_FAILURE: Node failed
 * @LRG_BT_STATUS_RUNNING: Node is still running
 *
 * Status returned by behavior tree nodes.
 */
typedef enum
{
    LRG_BT_STATUS_INVALID,
    LRG_BT_STATUS_SUCCESS,
    LRG_BT_STATUS_FAILURE,
    LRG_BT_STATUS_RUNNING
} LrgBTStatus;

LRG_AVAILABLE_IN_ALL
GType lrg_bt_status_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_BT_STATUS (lrg_bt_status_get_type ())

/**
 * LrgJudgmentBand:
 * @LRG_JUDGMENT_BAND_MISSING: the question was not answered
 * @LRG_JUDGMENT_BAND_NO: the probability is at or below the "no" threshold
 * @LRG_JUDGMENT_BAND_UNSETTLED: between the thresholds: the state did not
 *   settle the question
 * @LRG_JUDGMENT_BAND_YES: at or above the "yes" threshold
 *
 * A decision model's Noul read against two thresholds (lrg-decision.h).
 */
typedef enum
{
    LRG_JUDGMENT_BAND_MISSING,
    LRG_JUDGMENT_BAND_NO,
    LRG_JUDGMENT_BAND_UNSETTLED,
    LRG_JUDGMENT_BAND_YES
} LrgJudgmentBand;

LRG_AVAILABLE_IN_ALL
GType lrg_judgment_band_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_JUDGMENT_BAND (lrg_judgment_band_get_type ())

/**
 * LrgDeciderError:
 * @LRG_DECIDER_ERROR_FAILED: the decision failed (the model, the network)
 * @LRG_DECIDER_ERROR_UNSUPPORTED: no such decision model in this build
 * @LRG_DECIDER_ERROR_INVALID: a request or a response that is not one
 * @LRG_DECIDER_ERROR_BUSY: a decision on that topic is already asked
 *
 * Errors of LrgDecider and LrgDecisionBrain.
 */
typedef enum
{
    LRG_DECIDER_ERROR_FAILED,
    LRG_DECIDER_ERROR_UNSUPPORTED,
    LRG_DECIDER_ERROR_INVALID,
    LRG_DECIDER_ERROR_BUSY
} LrgDeciderError;

LRG_AVAILABLE_IN_ALL
GType lrg_decider_error_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_DECIDER_ERROR (lrg_decider_error_get_type ())

/* ==========================================================================
 * Quest System
 * ========================================================================== */

/**
 * LrgQuestState:
 * @LRG_QUEST_STATE_AVAILABLE: Quest can be started
 * @LRG_QUEST_STATE_ACTIVE: Quest is in progress
 * @LRG_QUEST_STATE_COMPLETE: Quest completed successfully
 * @LRG_QUEST_STATE_FAILED: Quest failed
 *
 * State of a quest.
 */
typedef enum
{
    LRG_QUEST_STATE_AVAILABLE,
    LRG_QUEST_STATE_ACTIVE,
    LRG_QUEST_STATE_COMPLETE,
    LRG_QUEST_STATE_FAILED
} LrgQuestState;

LRG_AVAILABLE_IN_ALL
GType lrg_quest_state_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_QUEST_STATE (lrg_quest_state_get_type ())

/**
 * LrgQuestObjectiveType:
 * @LRG_QUEST_OBJECTIVE_KILL: Kill a target
 * @LRG_QUEST_OBJECTIVE_COLLECT: Collect items
 * @LRG_QUEST_OBJECTIVE_INTERACT: Interact with something
 * @LRG_QUEST_OBJECTIVE_REACH: Reach a location
 * @LRG_QUEST_OBJECTIVE_ESCORT: Escort an NPC
 * @LRG_QUEST_OBJECTIVE_CUSTOM: Custom objective type
 *
 * Type of quest objective.
 */
typedef enum
{
    LRG_QUEST_OBJECTIVE_KILL,
    LRG_QUEST_OBJECTIVE_COLLECT,
    LRG_QUEST_OBJECTIVE_INTERACT,
    LRG_QUEST_OBJECTIVE_REACH,
    LRG_QUEST_OBJECTIVE_ESCORT,
    LRG_QUEST_OBJECTIVE_CUSTOM
} LrgQuestObjectiveType;

LRG_AVAILABLE_IN_ALL
GType lrg_quest_objective_type_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_QUEST_OBJECTIVE_TYPE (lrg_quest_objective_type_get_type ())

/* ==========================================================================
 * Tilemap System
 * ========================================================================== */

/**
 * LrgTileProperty:
 * @LRG_TILE_PROPERTY_NONE: No special properties
 * @LRG_TILE_PROPERTY_SOLID: Tile blocks movement
 * @LRG_TILE_PROPERTY_ANIMATED: Tile has animation frames
 * @LRG_TILE_PROPERTY_HAZARD: Tile causes damage
 *
 * Flags describing tile properties for collision and effects.
 */
typedef enum /*< flags >*/
{
    LRG_TILE_PROPERTY_NONE     = 0,
    LRG_TILE_PROPERTY_SOLID    = 1 << 0,
    LRG_TILE_PROPERTY_ANIMATED = 1 << 1,
    LRG_TILE_PROPERTY_HAZARD   = 1 << 2
} LrgTileProperty;

LRG_AVAILABLE_IN_ALL
GType lrg_tile_property_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_TILE_PROPERTY (lrg_tile_property_get_type ())

/* ==========================================================================
 * Save System
 * ========================================================================== */

/**
 * LRG_SAVE_ERROR:
 *
 * Error domain for save system errors.
 */
#define LRG_SAVE_ERROR (lrg_save_error_quark ())

LRG_AVAILABLE_IN_ALL
GQuark lrg_save_error_quark (void);

/**
 * LrgSaveError:
 * @LRG_SAVE_ERROR_FAILED: Generic save operation failure
 * @LRG_SAVE_ERROR_IO: I/O error (file not found, permission denied, etc.)
 * @LRG_SAVE_ERROR_VERSION_MISMATCH: Save file version incompatible
 * @LRG_SAVE_ERROR_CORRUPT: Save file is corrupted
 * @LRG_SAVE_ERROR_NOT_FOUND: Save slot not found
 * @LRG_SAVE_ERROR_DUPLICATE_STEP: An #LrgSaveMigrator already has a
 *   conversion step for that scope, section and version
 * @LRG_SAVE_ERROR_MISSING_STEP: No conversion step leads from a stored
 *   version to the current one (a gap in the chain)
 * @LRG_SAVE_ERROR_STEP_FAILED: A conversion step failed or produced a
 *   state of the wrong type
 *
 * Error codes for the save system.
 */
typedef enum
{
    LRG_SAVE_ERROR_FAILED,
    LRG_SAVE_ERROR_IO,
    LRG_SAVE_ERROR_VERSION_MISMATCH,
    LRG_SAVE_ERROR_CORRUPT,
    LRG_SAVE_ERROR_NOT_FOUND,
    LRG_SAVE_ERROR_DUPLICATE_STEP,
    LRG_SAVE_ERROR_MISSING_STEP,
    LRG_SAVE_ERROR_STEP_FAILED
} LrgSaveError;

LRG_AVAILABLE_IN_ALL
GType lrg_save_error_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_SAVE_ERROR (lrg_save_error_get_type ())

/**
 * LrgSaveMigrationScope:
 * @LRG_SAVE_MIGRATION_SCOPE_DOCUMENT: the step converts the whole
 *   document from one format version to the next (it may add, drop,
 *   rename or split sections)
 * @LRG_SAVE_MIGRATION_SCOPE_SECTION: the step converts one section's
 *   state from one version to the next
 *
 * What an #LrgSaveMigration converts.
 */
typedef enum
{
    LRG_SAVE_MIGRATION_SCOPE_DOCUMENT,
    LRG_SAVE_MIGRATION_SCOPE_SECTION
} LrgSaveMigrationScope;

LRG_AVAILABLE_IN_ALL
GType lrg_save_migration_scope_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_SAVE_MIGRATION_SCOPE (lrg_save_migration_scope_get_type ())

/* ==========================================================================
 * Item System
 * ========================================================================== */

/**
 * LrgItemType:
 * @LRG_ITEM_TYPE_GENERIC: Generic item
 * @LRG_ITEM_TYPE_WEAPON: Weapon
 * @LRG_ITEM_TYPE_ARMOR: Armor
 * @LRG_ITEM_TYPE_CONSUMABLE: Consumable item
 * @LRG_ITEM_TYPE_QUEST: Quest item
 * @LRG_ITEM_TYPE_MATERIAL: Crafting material
 *
 * Type of item.
 */
typedef enum
{
    LRG_ITEM_TYPE_GENERIC,
    LRG_ITEM_TYPE_WEAPON,
    LRG_ITEM_TYPE_ARMOR,
    LRG_ITEM_TYPE_CONSUMABLE,
    LRG_ITEM_TYPE_QUEST,
    LRG_ITEM_TYPE_MATERIAL
} LrgItemType;

LRG_AVAILABLE_IN_ALL
GType lrg_item_type_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_ITEM_TYPE (lrg_item_type_get_type ())

/* ==========================================================================
 * Accessibility Types
 * ========================================================================== */

/**
 * LrgColorblindType:
 * @LRG_COLORBLIND_NONE: No colorblind filter
 * @LRG_COLORBLIND_DEUTERANOPIA: Red-green (deutan) colorblindness
 * @LRG_COLORBLIND_PROTANOPIA: Red-green (protan) colorblindness
 * @LRG_COLORBLIND_TRITANOPIA: Blue-yellow colorblindness
 * @LRG_COLORBLIND_ACHROMATOPSIA: Total color blindness
 *
 * Types of colorblindness for accessibility filters.
 */
typedef enum
{
    LRG_COLORBLIND_NONE = 0,
    LRG_COLORBLIND_DEUTERANOPIA,
    LRG_COLORBLIND_PROTANOPIA,
    LRG_COLORBLIND_TRITANOPIA,
    LRG_COLORBLIND_ACHROMATOPSIA
} LrgColorblindType;

LRG_AVAILABLE_IN_ALL
GType lrg_colorblind_type_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_COLORBLIND_TYPE (lrg_colorblind_type_get_type ())

/**
 * LrgColorblindMode:
 * @LRG_COLORBLIND_MODE_SIMULATE: Simulate what colorblind users see
 * @LRG_COLORBLIND_MODE_CORRECT: Correct colors to improve visibility
 *
 * Colorblind filter operating modes.
 */
typedef enum
{
    LRG_COLORBLIND_MODE_SIMULATE = 0,
    LRG_COLORBLIND_MODE_CORRECT
} LrgColorblindMode;

LRG_AVAILABLE_IN_ALL
GType lrg_colorblind_mode_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_COLORBLIND_MODE (lrg_colorblind_mode_get_type ())

/* ==========================================================================
 * UI Types
 * ========================================================================== */

/**
 * LrgTextAlignment:
 * @LRG_TEXT_ALIGN_LEFT: Left-aligned text
 * @LRG_TEXT_ALIGN_CENTER: Center-aligned text
 * @LRG_TEXT_ALIGN_RIGHT: Right-aligned text
 *
 * Text alignment for UI labels.
 */
typedef enum
{
    LRG_TEXT_ALIGN_LEFT   = 0,
    LRG_TEXT_ALIGN_CENTER = 1,
    LRG_TEXT_ALIGN_RIGHT  = 2
} LrgTextAlignment;

LRG_AVAILABLE_IN_ALL
GType lrg_text_alignment_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_TEXT_ALIGNMENT (lrg_text_alignment_get_type ())

/**
 * LrgUIEventType:
 * @LRG_UI_EVENT_NONE: No event
 * @LRG_UI_EVENT_MOUSE_MOVE: Mouse moved
 * @LRG_UI_EVENT_MOUSE_BUTTON_DOWN: Mouse button pressed
 * @LRG_UI_EVENT_MOUSE_BUTTON_UP: Mouse button released
 * @LRG_UI_EVENT_KEY_DOWN: Key pressed
 * @LRG_UI_EVENT_KEY_UP: Key released
 * @LRG_UI_EVENT_SCROLL: Mouse scroll wheel
 * @LRG_UI_EVENT_FOCUS_IN: Widget gained focus
 * @LRG_UI_EVENT_FOCUS_OUT: Widget lost focus
 * @LRG_UI_EVENT_TEXT_INPUT: Text character input
 * @LRG_UI_EVENT_POINTER_ENTER: Pointer entered the widget (does not bubble)
 * @LRG_UI_EVENT_POINTER_LEAVE: Pointer left the widget (does not bubble)
 * @LRG_UI_EVENT_ACTIVATE: Keyboard / gamepad activation of the focused widget
 * @LRG_UI_EVENT_CANCEL: Back / cancel request (Escape, gamepad B)
 * @LRG_UI_EVENT_PAN: Touch drag on a widget that pans (delta in canvas units)
 * @LRG_UI_EVENT_PAN_END: Touch drag released (velocity for flicks)
 * @LRG_UI_EVENT_ZOOM: Two-finger pinch (scale factor since the last event)
 *
 * Type of UI event.
 */
typedef enum
{
    LRG_UI_EVENT_NONE              = 0,
    LRG_UI_EVENT_MOUSE_MOVE        = 1,
    LRG_UI_EVENT_MOUSE_BUTTON_DOWN = 2,
    LRG_UI_EVENT_MOUSE_BUTTON_UP   = 3,
    LRG_UI_EVENT_KEY_DOWN          = 4,
    LRG_UI_EVENT_KEY_UP            = 5,
    LRG_UI_EVENT_SCROLL            = 6,
    LRG_UI_EVENT_FOCUS_IN          = 7,
    LRG_UI_EVENT_FOCUS_OUT         = 8,
    LRG_UI_EVENT_TEXT_INPUT        = 9,
    LRG_UI_EVENT_POINTER_ENTER     = 10,
    LRG_UI_EVENT_POINTER_LEAVE     = 11,
    LRG_UI_EVENT_ACTIVATE          = 12,
    LRG_UI_EVENT_CANCEL            = 13,
    LRG_UI_EVENT_PAN               = 14,
    LRG_UI_EVENT_PAN_END           = 15,
    LRG_UI_EVENT_ZOOM              = 16
} LrgUIEventType;

LRG_AVAILABLE_IN_ALL
GType lrg_ui_event_type_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_UI_EVENT_TYPE (lrg_ui_event_type_get_type ())

/**
 * LrgOrientation:
 * @LRG_ORIENTATION_HORIZONTAL: Horizontal orientation
 * @LRG_ORIENTATION_VERTICAL: Vertical orientation
 *
 * Widget orientation for sliders, progress bars, etc.
 */
typedef enum
{
    LRG_ORIENTATION_HORIZONTAL,
    LRG_ORIENTATION_VERTICAL
} LrgOrientation;

LRG_AVAILABLE_IN_ALL
GType lrg_orientation_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_ORIENTATION (lrg_orientation_get_type ())

/**
 * LrgImageScaleMode:
 * @LRG_IMAGE_SCALE_MODE_FIT: Scale to fit, maintain aspect ratio
 * @LRG_IMAGE_SCALE_MODE_FILL: Scale to fill, crop if needed
 * @LRG_IMAGE_SCALE_MODE_STRETCH: Stretch to exact size
 * @LRG_IMAGE_SCALE_MODE_TILE: Tile texture to fill area
 *
 * Scaling mode for image widgets.
 */
typedef enum
{
    LRG_IMAGE_SCALE_MODE_FIT,
    LRG_IMAGE_SCALE_MODE_FILL,
    LRG_IMAGE_SCALE_MODE_STRETCH,
    LRG_IMAGE_SCALE_MODE_TILE
} LrgImageScaleMode;

LRG_AVAILABLE_IN_ALL
GType lrg_image_scale_mode_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_IMAGE_SCALE_MODE (lrg_image_scale_mode_get_type ())

/* ==========================================================================
 * Localization (I18N)
 * ========================================================================== */

/**
 * LRG_I18N_ERROR:
 *
 * Error domain for localization errors.
 */
#define LRG_I18N_ERROR (lrg_i18n_error_quark ())

LRG_AVAILABLE_IN_ALL
GQuark lrg_i18n_error_quark (void);

/**
 * LrgI18nError:
 * @LRG_I18N_ERROR_FAILED: Generic failure
 * @LRG_I18N_ERROR_NOT_FOUND: String key not found
 * @LRG_I18N_ERROR_LOCALE_NOT_FOUND: Locale not found
 * @LRG_I18N_ERROR_PARSE: Locale file parsing error
 *
 * Error codes for the localization system.
 */
typedef enum
{
    LRG_I18N_ERROR_FAILED,
    LRG_I18N_ERROR_NOT_FOUND,
    LRG_I18N_ERROR_LOCALE_NOT_FOUND,
    LRG_I18N_ERROR_PARSE
} LrgI18nError;

LRG_AVAILABLE_IN_ALL
GType lrg_i18n_error_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_I18N_ERROR (lrg_i18n_error_get_type ())

/**
 * LrgPluralForm:
 * @LRG_PLURAL_ZERO: Zero quantity
 * @LRG_PLURAL_ONE: Singular (one)
 * @LRG_PLURAL_TWO: Dual (two)
 * @LRG_PLURAL_FEW: Few (language-specific)
 * @LRG_PLURAL_MANY: Many (language-specific)
 * @LRG_PLURAL_OTHER: Other/default form
 *
 * Plural forms for internationalization (CLDR rules).
 */
typedef enum
{
    LRG_PLURAL_ZERO,
    LRG_PLURAL_ONE,
    LRG_PLURAL_TWO,
    LRG_PLURAL_FEW,
    LRG_PLURAL_MANY,
    LRG_PLURAL_OTHER
} LrgPluralForm;

LRG_AVAILABLE_IN_ALL
GType lrg_plural_form_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_PLURAL_FORM (lrg_plural_form_get_type ())

/* ==========================================================================
 * Pathfinding
 * ========================================================================== */

/**
 * LRG_PATHFINDING_ERROR:
 *
 * Error domain for pathfinding errors.
 */
#define LRG_PATHFINDING_ERROR (lrg_pathfinding_error_quark ())

LRG_AVAILABLE_IN_ALL
GQuark lrg_pathfinding_error_quark (void);

/**
 * LrgPathfindingError:
 * @LRG_PATHFINDING_ERROR_FAILED: Generic failure
 * @LRG_PATHFINDING_ERROR_NO_PATH: No valid path found
 * @LRG_PATHFINDING_ERROR_OUT_OF_BOUNDS: Coordinates out of bounds
 * @LRG_PATHFINDING_ERROR_BLOCKED: Start or end cell is blocked
 * @LRG_PATHFINDING_ERROR_NO_GRID: No navigation grid set
 * @LRG_PATHFINDING_ERROR_INVALID_START: Invalid start position
 * @LRG_PATHFINDING_ERROR_INVALID_GOAL: Invalid goal position
 * @LRG_PATHFINDING_ERROR_ITERATION_LIMIT: Search expansion budget exhausted
 *
 * Error codes for the pathfinding system.
 */
typedef enum
{
    LRG_PATHFINDING_ERROR_FAILED,
    LRG_PATHFINDING_ERROR_NO_PATH,
    LRG_PATHFINDING_ERROR_OUT_OF_BOUNDS,
    LRG_PATHFINDING_ERROR_BLOCKED,
    LRG_PATHFINDING_ERROR_NO_GRID,
    LRG_PATHFINDING_ERROR_INVALID_START,
    LRG_PATHFINDING_ERROR_INVALID_GOAL,
    LRG_PATHFINDING_ERROR_ITERATION_LIMIT
} LrgPathfindingError;

LRG_AVAILABLE_IN_ALL
GType lrg_pathfinding_error_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_PATHFINDING_ERROR (lrg_pathfinding_error_get_type ())

/**
 * LrgNavCellFlags:
 * @LRG_NAV_CELL_NONE: No flags set (default walkable)
 * @LRG_NAV_CELL_WALKABLE: Cell is explicitly walkable
 * @LRG_NAV_CELL_BLOCKED: Cell is blocked/impassable
 *
 * Flags describing navigation cell properties.
 */
typedef enum /*< flags >*/
{
    LRG_NAV_CELL_NONE     = 0,
    LRG_NAV_CELL_WALKABLE = 1 << 0,
    LRG_NAV_CELL_BLOCKED  = 1 << 1
} LrgNavCellFlags;

LRG_AVAILABLE_IN_ALL
GType lrg_nav_cell_flags_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_NAV_CELL_FLAGS (lrg_nav_cell_flags_get_type ())

/**
 * LrgPathSmoothingMode:
 * @LRG_PATH_SMOOTHING_NONE: No smoothing (raw waypoints)
 * @LRG_PATH_SMOOTHING_SIMPLE: Simple line-of-sight smoothing
 * @LRG_PATH_SMOOTHING_BEZIER: Bezier curve smoothing
 *
 * Path smoothing algorithms.
 */
typedef enum
{
    LRG_PATH_SMOOTHING_NONE,
    LRG_PATH_SMOOTHING_SIMPLE,
    LRG_PATH_SMOOTHING_BEZIER
} LrgPathSmoothingMode;

LRG_AVAILABLE_IN_ALL
GType lrg_path_smoothing_mode_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_PATH_SMOOTHING_MODE (lrg_path_smoothing_mode_get_type ())

/* ==========================================================================
 * AI / Behavior Trees (Extended)
 * ========================================================================== */

/**
 * LrgBTParallelPolicy:
 * @LRG_BT_PARALLEL_REQUIRE_ONE: Succeed when any child succeeds
 * @LRG_BT_PARALLEL_REQUIRE_ALL: Succeed only when all children succeed
 *
 * Success policy for parallel composite nodes.
 */
typedef enum
{
    LRG_BT_PARALLEL_REQUIRE_ONE,
    LRG_BT_PARALLEL_REQUIRE_ALL
} LrgBTParallelPolicy;

LRG_AVAILABLE_IN_ALL
GType lrg_bt_parallel_policy_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_BT_PARALLEL_POLICY (lrg_bt_parallel_policy_get_type ())

/**
 * LrgBlackboardValueType:
 * @LRG_BLACKBOARD_VALUE_INT: Integer value
 * @LRG_BLACKBOARD_VALUE_FLOAT: Floating point value
 * @LRG_BLACKBOARD_VALUE_BOOL: Boolean value
 * @LRG_BLACKBOARD_VALUE_STRING: String value
 * @LRG_BLACKBOARD_VALUE_OBJECT: GObject pointer
 * @LRG_BLACKBOARD_VALUE_VECTOR2: 2D vector (x, y)
 *
 * Types of values stored in a behavior tree blackboard.
 */
typedef enum
{
    LRG_BLACKBOARD_VALUE_INT,
    LRG_BLACKBOARD_VALUE_FLOAT,
    LRG_BLACKBOARD_VALUE_BOOL,
    LRG_BLACKBOARD_VALUE_STRING,
    LRG_BLACKBOARD_VALUE_OBJECT,
    LRG_BLACKBOARD_VALUE_VECTOR2
} LrgBlackboardValueType;

LRG_AVAILABLE_IN_ALL
GType lrg_blackboard_value_type_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_BLACKBOARD_VALUE_TYPE (lrg_blackboard_value_type_get_type ())

/* ==========================================================================
 * Physics
 * ========================================================================== */

/**
 * LrgRigidBodyType:
 * @LRG_RIGID_BODY_DYNAMIC: Fully simulated body (affected by forces and gravity)
 * @LRG_RIGID_BODY_KINEMATIC: Moved by code, affects dynamic bodies
 * @LRG_RIGID_BODY_STATIC: Immovable, affects dynamic bodies
 *
 * Type of rigid body simulation.
 */
typedef enum
{
    LRG_RIGID_BODY_DYNAMIC,
    LRG_RIGID_BODY_KINEMATIC,
    LRG_RIGID_BODY_STATIC
} LrgRigidBodyType;

LRG_AVAILABLE_IN_ALL
GType lrg_rigid_body_type_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_RIGID_BODY_TYPE (lrg_rigid_body_type_get_type ())

/**
 * LrgForceMode:
 * @LRG_FORCE_MODE_FORCE: Apply as continuous force (affected by mass)
 * @LRG_FORCE_MODE_IMPULSE: Apply as instant impulse (affected by mass)
 * @LRG_FORCE_MODE_ACCELERATION: Apply as acceleration (ignores mass)
 * @LRG_FORCE_MODE_VELOCITY_CHANGE: Apply as direct velocity change (ignores mass)
 *
 * Mode of force application to rigid bodies.
 */
typedef enum
{
    LRG_FORCE_MODE_FORCE,
    LRG_FORCE_MODE_IMPULSE,
    LRG_FORCE_MODE_ACCELERATION,
    LRG_FORCE_MODE_VELOCITY_CHANGE
} LrgForceMode;

LRG_AVAILABLE_IN_ALL
GType lrg_force_mode_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_FORCE_MODE (lrg_force_mode_get_type ())

/**
 * LrgCollisionShape:
 * @LRG_COLLISION_SHAPE_BOX: Axis-aligned bounding box
 * @LRG_COLLISION_SHAPE_CIRCLE: Circle/sphere collider
 * @LRG_COLLISION_SHAPE_CAPSULE: Capsule (cylinder with hemispherical ends)
 * @LRG_COLLISION_SHAPE_POLYGON: Convex polygon
 * @LRG_COLLISION_SHAPE_CHAIN: A chain of segments (a terrain outline),
 *   colliding from both sides; static bodies only (0.16)
 *
 * Shape type for collision detection.
 */
typedef enum
{
    LRG_COLLISION_SHAPE_BOX,
    LRG_COLLISION_SHAPE_CIRCLE,
    LRG_COLLISION_SHAPE_CAPSULE,
    LRG_COLLISION_SHAPE_POLYGON,
    LRG_COLLISION_SHAPE_CHAIN
} LrgCollisionShape;

LRG_AVAILABLE_IN_ALL
GType lrg_collision_shape_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_COLLISION_SHAPE (lrg_collision_shape_get_type ())

/* ==========================================================================
 * Debug System
 * ========================================================================== */

/**
 * LRG_DEBUG_ERROR:
 *
 * Error domain for debug system errors.
 */
#define LRG_DEBUG_ERROR (lrg_debug_error_quark ())

LRG_AVAILABLE_IN_ALL
GQuark lrg_debug_error_quark (void);

/**
 * LrgDebugError:
 * @LRG_DEBUG_ERROR_FAILED: Generic failure
 * @LRG_DEBUG_ERROR_COMMAND_NOT_FOUND: Unknown console command
 * @LRG_DEBUG_ERROR_INVALID_ARGS: Invalid command arguments
 *
 * Error codes for the debug system.
 */
typedef enum
{
    LRG_DEBUG_ERROR_FAILED,
    LRG_DEBUG_ERROR_COMMAND_NOT_FOUND,
    LRG_DEBUG_ERROR_INVALID_ARGS
} LrgDebugError;

LRG_AVAILABLE_IN_ALL
GType lrg_debug_error_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_DEBUG_ERROR (lrg_debug_error_get_type ())

/**
 * LrgDebugOverlayFlags:
 * @LRG_DEBUG_OVERLAY_NONE: No debug info displayed
 * @LRG_DEBUG_OVERLAY_FPS: Show frames per second
 * @LRG_DEBUG_OVERLAY_FRAME_TIME: Show frame time in milliseconds
 * @LRG_DEBUG_OVERLAY_MEMORY: Show memory usage
 * @LRG_DEBUG_OVERLAY_ENTITIES: Show entity count
 * @LRG_DEBUG_OVERLAY_PHYSICS: Show physics debug info
 * @LRG_DEBUG_OVERLAY_COLLIDERS: Show collider wireframes
 * @LRG_DEBUG_OVERLAY_PROFILER: Show profiler timings
 * @LRG_DEBUG_OVERLAY_CUSTOM: Show custom debug lines
 * @LRG_DEBUG_OVERLAY_ALL: Show all debug info
 *
 * Flags for controlling what the debug overlay displays.
 */
typedef enum /*< flags >*/
{
    LRG_DEBUG_OVERLAY_NONE      = 0,
    LRG_DEBUG_OVERLAY_FPS       = 1 << 0,
    LRG_DEBUG_OVERLAY_FRAME_TIME = 1 << 1,
    LRG_DEBUG_OVERLAY_MEMORY    = 1 << 2,
    LRG_DEBUG_OVERLAY_ENTITIES  = 1 << 3,
    LRG_DEBUG_OVERLAY_PHYSICS   = 1 << 4,
    LRG_DEBUG_OVERLAY_COLLIDERS = 1 << 5,
    LRG_DEBUG_OVERLAY_PROFILER  = 1 << 6,
    LRG_DEBUG_OVERLAY_CUSTOM    = 1 << 7,
    LRG_DEBUG_OVERLAY_ALL       = 0xFF
} LrgDebugOverlayFlags;

LRG_AVAILABLE_IN_ALL
GType lrg_debug_overlay_flags_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_DEBUG_OVERLAY_FLAGS (lrg_debug_overlay_flags_get_type ())

/**
 * LrgProfilerSectionType:
 * @LRG_PROFILER_SECTION_UPDATE: Game logic update
 * @LRG_PROFILER_SECTION_PHYSICS: Physics simulation
 * @LRG_PROFILER_SECTION_RENDER: Rendering
 * @LRG_PROFILER_SECTION_AI: AI/Behavior tree processing
 * @LRG_PROFILER_SECTION_AUDIO: Audio processing
 * @LRG_PROFILER_SECTION_CUSTOM: Custom user-defined section
 *
 * Built-in profiler section types.
 */
typedef enum
{
    LRG_PROFILER_SECTION_UPDATE,
    LRG_PROFILER_SECTION_PHYSICS,
    LRG_PROFILER_SECTION_RENDER,
    LRG_PROFILER_SECTION_AI,
    LRG_PROFILER_SECTION_AUDIO,
    LRG_PROFILER_SECTION_CUSTOM
} LrgProfilerSectionType;

LRG_AVAILABLE_IN_ALL
GType lrg_profiler_section_type_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_PROFILER_SECTION_TYPE (lrg_profiler_section_type_get_type ())

/* ==========================================================================
 * Mod System (Extended)
 * ========================================================================== */

/**
 * LrgModState:
 * @LRG_MOD_STATE_UNLOADED: Mod is not loaded
 * @LRG_MOD_STATE_DISCOVERED: Mod manifest found but not loaded
 * @LRG_MOD_STATE_LOADING: Mod is being loaded
 * @LRG_MOD_STATE_LOADED: Mod is loaded and active
 * @LRG_MOD_STATE_FAILED: Mod failed to load
 * @LRG_MOD_STATE_DISABLED: Mod is disabled by user
 *
 * State of a mod.
 */
typedef enum
{
    LRG_MOD_STATE_UNLOADED,
    LRG_MOD_STATE_DISCOVERED,
    LRG_MOD_STATE_LOADING,
    LRG_MOD_STATE_LOADED,
    LRG_MOD_STATE_FAILED,
    LRG_MOD_STATE_DISABLED
} LrgModState;

LRG_AVAILABLE_IN_ALL
GType lrg_mod_state_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_MOD_STATE (lrg_mod_state_get_type ())

/**
 * LrgModType:
 * @LRG_MOD_TYPE_DATA: Data-only mod (assets, configs, translations)
 * @LRG_MOD_TYPE_SCRIPT: Script mod (Lua or other scripting)
 * @LRG_MOD_TYPE_NATIVE: Native plugin (shared library)
 * @LRG_MOD_TYPE_GAME: Native game module - a loadable top-level game
 *   (a `.so` exporting the game-module entry symbol; see #LrgLoadedGame)
 *
 * Type of mod.
 */
typedef enum
{
    LRG_MOD_TYPE_DATA,
    LRG_MOD_TYPE_SCRIPT,
    LRG_MOD_TYPE_NATIVE,
    LRG_MOD_TYPE_GAME
} LrgModType;

LRG_AVAILABLE_IN_ALL
GType lrg_mod_type_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_MOD_TYPE (lrg_mod_type_get_type ())

/**
 * LrgModPriority:
 * @LRG_MOD_PRIORITY_LOWEST: Lowest priority, loaded first
 * @LRG_MOD_PRIORITY_LOW: Low priority
 * @LRG_MOD_PRIORITY_NORMAL: Normal priority (default)
 * @LRG_MOD_PRIORITY_HIGH: High priority
 * @LRG_MOD_PRIORITY_HIGHEST: Highest priority, loaded last
 *
 * Load priority for mods (higher priority overrides lower).
 */
typedef enum
{
    LRG_MOD_PRIORITY_LOWEST  = -100,
    LRG_MOD_PRIORITY_LOW     = -50,
    LRG_MOD_PRIORITY_NORMAL  = 0,
    LRG_MOD_PRIORITY_HIGH    = 50,
    LRG_MOD_PRIORITY_HIGHEST = 100
} LrgModPriority;

LRG_AVAILABLE_IN_ALL
GType lrg_mod_priority_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_MOD_PRIORITY (lrg_mod_priority_get_type ())

/* ==========================================================================
 * DLC System
 * ========================================================================== */

/**
 * LRG_DLC_ERROR:
 *
 * Error domain for DLC errors.
 */
#define LRG_DLC_ERROR (lrg_dlc_error_quark ())

LRG_AVAILABLE_IN_ALL
GQuark lrg_dlc_error_quark (void);

/**
 * LrgDlcError:
 * @LRG_DLC_ERROR_FAILED: Generic failure
 * @LRG_DLC_ERROR_NOT_OWNED: DLC is not owned by the user
 * @LRG_DLC_ERROR_VERIFICATION_FAILED: Ownership verification failed
 * @LRG_DLC_ERROR_INVALID_LICENSE: License file is invalid or corrupted
 * @LRG_DLC_ERROR_STEAM_UNAVAILABLE: Steam client is not available
 * @LRG_DLC_ERROR_CONTENT_GATED: Content is gated (trial mode)
 *
 * Error codes for the DLC system.
 */
typedef enum
{
    LRG_DLC_ERROR_FAILED,
    LRG_DLC_ERROR_NOT_OWNED,
    LRG_DLC_ERROR_VERIFICATION_FAILED,
    LRG_DLC_ERROR_INVALID_LICENSE,
    LRG_DLC_ERROR_STEAM_UNAVAILABLE,
    LRG_DLC_ERROR_CONTENT_GATED
} LrgDlcError;

LRG_AVAILABLE_IN_ALL
GType lrg_dlc_error_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_DLC_ERROR (lrg_dlc_error_get_type ())

/**
 * LrgDlcType:
 * @LRG_DLC_TYPE_EXPANSION: Full expansion pack with new areas and content
 * @LRG_DLC_TYPE_COSMETIC: Cosmetic items (skins, effects, visual changes)
 * @LRG_DLC_TYPE_QUEST: Quest pack with new storylines
 * @LRG_DLC_TYPE_ITEM: Item pack with new equipment/items
 * @LRG_DLC_TYPE_CHARACTER: Character pack (playable characters or companions)
 * @LRG_DLC_TYPE_MAP: Map pack with new levels/areas
 *
 * Type of DLC content.
 */
typedef enum
{
    LRG_DLC_TYPE_EXPANSION,
    LRG_DLC_TYPE_COSMETIC,
    LRG_DLC_TYPE_QUEST,
    LRG_DLC_TYPE_ITEM,
    LRG_DLC_TYPE_CHARACTER,
    LRG_DLC_TYPE_MAP
} LrgDlcType;

LRG_AVAILABLE_IN_ALL
GType lrg_dlc_type_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_DLC_TYPE (lrg_dlc_type_get_type ())

/**
 * LrgDlcOwnershipState:
 * @LRG_DLC_OWNERSHIP_UNKNOWN: Ownership not yet verified
 * @LRG_DLC_OWNERSHIP_NOT_OWNED: User does not own the DLC
 * @LRG_DLC_OWNERSHIP_OWNED: User owns the DLC
 * @LRG_DLC_OWNERSHIP_TRIAL: User has trial access to the DLC
 * @LRG_DLC_OWNERSHIP_ERROR: Error occurred during verification
 *
 * Ownership state of a DLC.
 */
typedef enum
{
    LRG_DLC_OWNERSHIP_UNKNOWN,
    LRG_DLC_OWNERSHIP_NOT_OWNED,
    LRG_DLC_OWNERSHIP_OWNED,
    LRG_DLC_OWNERSHIP_TRIAL,
    LRG_DLC_OWNERSHIP_ERROR
} LrgDlcOwnershipState;

LRG_AVAILABLE_IN_ALL
GType lrg_dlc_ownership_state_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_DLC_OWNERSHIP_STATE (lrg_dlc_ownership_state_get_type ())

/* ==========================================================================
 * Equipment System
 * ========================================================================== */

/**
 * LrgEquipmentSlot:
 * @LRG_EQUIPMENT_SLOT_HEAD: Head slot (helmet, hat)
 * @LRG_EQUIPMENT_SLOT_CHEST: Chest slot (armor, shirt)
 * @LRG_EQUIPMENT_SLOT_LEGS: Legs slot (pants, leggings)
 * @LRG_EQUIPMENT_SLOT_FEET: Feet slot (boots, shoes)
 * @LRG_EQUIPMENT_SLOT_HANDS: Hands slot (gloves, gauntlets)
 * @LRG_EQUIPMENT_SLOT_WEAPON: Main weapon slot
 * @LRG_EQUIPMENT_SLOT_OFFHAND: Off-hand slot (shield, secondary weapon)
 * @LRG_EQUIPMENT_SLOT_ACCESSORY: Accessory slot (ring, amulet)
 *
 * Equipment slot types.
 */
typedef enum
{
    LRG_EQUIPMENT_SLOT_HEAD,
    LRG_EQUIPMENT_SLOT_CHEST,
    LRG_EQUIPMENT_SLOT_LEGS,
    LRG_EQUIPMENT_SLOT_FEET,
    LRG_EQUIPMENT_SLOT_HANDS,
    LRG_EQUIPMENT_SLOT_WEAPON,
    LRG_EQUIPMENT_SLOT_OFFHAND,
    LRG_EQUIPMENT_SLOT_ACCESSORY
} LrgEquipmentSlot;

LRG_AVAILABLE_IN_ALL
GType lrg_equipment_slot_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_EQUIPMENT_SLOT (lrg_equipment_slot_get_type ())

/* ==========================================================================
 * Networking System
 * ========================================================================== */

/**
 * LRG_NET_ERROR:
 *
 * Error domain for networking errors.
 */
#define LRG_NET_ERROR (lrg_net_error_quark ())

LRG_AVAILABLE_IN_ALL
GQuark lrg_net_error_quark (void);

/**
 * LrgNetError:
 * @LRG_NET_ERROR_FAILED: Generic failure
 * @LRG_NET_ERROR_CONNECTION_FAILED: Connection attempt failed
 * @LRG_NET_ERROR_CONNECTION_CLOSED: Connection was closed
 * @LRG_NET_ERROR_MESSAGE_INVALID: Invalid or malformed message
 * @LRG_NET_ERROR_TIMEOUT: Operation timed out
 * @LRG_NET_ERROR_ALREADY_CONNECTED: Already connected
 * @LRG_NET_ERROR_NOT_CONNECTED: Not connected
 * @LRG_NET_ERROR_SEND_FAILED: Failed to send message
 *
 * Error codes for the networking system.
 */
typedef enum
{
    LRG_NET_ERROR_FAILED,
    LRG_NET_ERROR_CONNECTION_FAILED,
    LRG_NET_ERROR_CONNECTION_CLOSED,
    LRG_NET_ERROR_MESSAGE_INVALID,
    LRG_NET_ERROR_TIMEOUT,
    LRG_NET_ERROR_ALREADY_CONNECTED,
    LRG_NET_ERROR_NOT_CONNECTED,
    LRG_NET_ERROR_SEND_FAILED
} LrgNetError;

LRG_AVAILABLE_IN_ALL
GType lrg_net_error_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_NET_ERROR (lrg_net_error_get_type ())

/**
 * LrgNetPeerState:
 * @LRG_NET_PEER_STATE_DISCONNECTED: Peer is not connected
 * @LRG_NET_PEER_STATE_CONNECTING: Peer is connecting
 * @LRG_NET_PEER_STATE_CONNECTED: Peer is connected
 * @LRG_NET_PEER_STATE_DISCONNECTING: Peer is disconnecting
 *
 * State of a network peer.
 */
typedef enum
{
    LRG_NET_PEER_STATE_DISCONNECTED,
    LRG_NET_PEER_STATE_CONNECTING,
    LRG_NET_PEER_STATE_CONNECTED,
    LRG_NET_PEER_STATE_DISCONNECTING
} LrgNetPeerState;

LRG_AVAILABLE_IN_ALL
GType lrg_net_peer_state_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_NET_PEER_STATE (lrg_net_peer_state_get_type ())

/**
 * LrgNetMessageType:
 * @LRG_NET_MESSAGE_TYPE_HANDSHAKE: Initial handshake message
 * @LRG_NET_MESSAGE_TYPE_DATA: Regular data message
 * @LRG_NET_MESSAGE_TYPE_PING: Ping message (latency check)
 * @LRG_NET_MESSAGE_TYPE_PONG: Pong response message
 * @LRG_NET_MESSAGE_TYPE_DISCONNECT: Disconnect notification
 *
 * Type of network message.
 */
typedef enum
{
    LRG_NET_MESSAGE_TYPE_HANDSHAKE,
    LRG_NET_MESSAGE_TYPE_DATA,
    LRG_NET_MESSAGE_TYPE_PING,
    LRG_NET_MESSAGE_TYPE_PONG,
    LRG_NET_MESSAGE_TYPE_DISCONNECT
} LrgNetMessageType;

LRG_AVAILABLE_IN_ALL
GType lrg_net_message_type_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_NET_MESSAGE_TYPE (lrg_net_message_type_get_type ())

/* ==========================================================================
 * Graphics System
 * ========================================================================== */

/**
 * LrgRenderLayer:
 * @LRG_RENDER_LAYER_BACKGROUND: Sky, far background elements
 * @LRG_RENDER_LAYER_WORLD: Main 3D/2D world content
 * @LRG_RENDER_LAYER_EFFECTS: Particles, visual effects
 * @LRG_RENDER_LAYER_UI: 2D UI overlay
 * @LRG_RENDER_LAYER_DEBUG: Debug overlays and information
 *
 * Render layers for organizing draw order.
 */
typedef enum
{
    LRG_RENDER_LAYER_BACKGROUND,
    LRG_RENDER_LAYER_WORLD,
    LRG_RENDER_LAYER_EFFECTS,
    LRG_RENDER_LAYER_UI,
    LRG_RENDER_LAYER_DEBUG
} LrgRenderLayer;

LRG_AVAILABLE_IN_ALL
GType lrg_render_layer_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_RENDER_LAYER (lrg_render_layer_get_type ())

/**
 * LrgProjectionType:
 * @LRG_PROJECTION_PERSPECTIVE: Perspective projection (3D depth)
 * @LRG_PROJECTION_ORTHOGRAPHIC: Orthographic projection (no depth distortion)
 *
 * Camera projection types.
 */
typedef enum
{
    LRG_PROJECTION_PERSPECTIVE,
    LRG_PROJECTION_ORTHOGRAPHIC
} LrgProjectionType;

LRG_AVAILABLE_IN_ALL
GType lrg_projection_type_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_PROJECTION_TYPE (lrg_projection_type_get_type ())

/* ==========================================================================
 * 3D World System
 * ========================================================================== */

/**
 * LrgSpawnType:
 * @LRG_SPAWN_TYPE_PLAYER: Player spawn point
 * @LRG_SPAWN_TYPE_ENEMY: Enemy spawn point
 * @LRG_SPAWN_TYPE_NPC: NPC spawn point
 * @LRG_SPAWN_TYPE_ITEM: Item spawn point
 * @LRG_SPAWN_TYPE_GENERIC: Generic spawn point
 *
 * Type of spawn point in a 3D level.
 */
typedef enum
{
    LRG_SPAWN_TYPE_PLAYER,
    LRG_SPAWN_TYPE_ENEMY,
    LRG_SPAWN_TYPE_NPC,
    LRG_SPAWN_TYPE_ITEM,
    LRG_SPAWN_TYPE_GENERIC
} LrgSpawnType;

LRG_AVAILABLE_IN_ALL
GType lrg_spawn_type_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_SPAWN_TYPE (lrg_spawn_type_get_type ())

/**
 * LrgTriggerType:
 * @LRG_TRIGGER_TYPE_ENTER: Triggered when entity enters volume
 * @LRG_TRIGGER_TYPE_EXIT: Triggered when entity exits volume
 * @LRG_TRIGGER_TYPE_INTERACT: Triggered on player interaction
 * @LRG_TRIGGER_TYPE_PROXIMITY: Triggered when entity is within range
 *
 * Type of trigger event in a 3D level.
 */
typedef enum
{
    LRG_TRIGGER_TYPE_ENTER,
    LRG_TRIGGER_TYPE_EXIT,
    LRG_TRIGGER_TYPE_INTERACT,
    LRG_TRIGGER_TYPE_PROXIMITY
} LrgTriggerType;

LRG_AVAILABLE_IN_ALL
GType lrg_trigger_type_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_TRIGGER_TYPE (lrg_trigger_type_get_type ())

/**
 * LrgOctreeNodeType:
 * @LRG_OCTREE_NODE_EMPTY: Node contains no objects
 * @LRG_OCTREE_NODE_LEAF: Node is a leaf with objects
 * @LRG_OCTREE_NODE_BRANCH: Node is a branch with children
 *
 * Type of octree node.
 */
typedef enum
{
    LRG_OCTREE_NODE_EMPTY,
    LRG_OCTREE_NODE_LEAF,
    LRG_OCTREE_NODE_BRANCH
} LrgOctreeNodeType;

LRG_AVAILABLE_IN_ALL
GType lrg_octree_node_type_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_OCTREE_NODE_TYPE (lrg_octree_node_type_get_type ())

/* ==========================================================================
 * Scene System
 * ========================================================================== */

/**
 * LRG_SCENE_ERROR:
 *
 * Error domain for scene system errors.
 */
#define LRG_SCENE_ERROR (lrg_scene_error_quark ())

LRG_AVAILABLE_IN_ALL
GQuark lrg_scene_error_quark (void);

/**
 * LrgSceneError:
 * @LRG_SCENE_ERROR_FAILED: Generic failure
 * @LRG_SCENE_ERROR_IO: I/O error (file not found, permission denied)
 * @LRG_SCENE_ERROR_PARSE: YAML parsing error
 * @LRG_SCENE_ERROR_INVALID_FORMAT: Invalid scene file format
 * @LRG_SCENE_ERROR_UNKNOWN_PRIMITIVE: Unknown primitive type
 * @LRG_SCENE_ERROR_MISSING_FIELD: Required field missing
 *
 * Error codes for the scene system.
 */
typedef enum
{
    LRG_SCENE_ERROR_FAILED,
    LRG_SCENE_ERROR_IO,
    LRG_SCENE_ERROR_PARSE,
    LRG_SCENE_ERROR_INVALID_FORMAT,
    LRG_SCENE_ERROR_UNKNOWN_PRIMITIVE,
    LRG_SCENE_ERROR_MISSING_FIELD
} LrgSceneError;

LRG_AVAILABLE_IN_ALL
GType lrg_scene_error_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_SCENE_ERROR (lrg_scene_error_get_type ())

/**
 * LrgPrimitiveType:
 * @LRG_PRIMITIVE_PLANE: Flat plane (size parameter)
 * @LRG_PRIMITIVE_CUBE: Box/cube (width, height, depth)
 * @LRG_PRIMITIVE_CIRCLE: 2D circle in 3D space (vertices, radius, fill_type)
 * @LRG_PRIMITIVE_UV_SPHERE: UV sphere (segments, rings, radius)
 * @LRG_PRIMITIVE_ICO_SPHERE: Icosphere (subdivisions, radius)
 * @LRG_PRIMITIVE_CYLINDER: Cylinder (vertices, radius, depth, cap_ends)
 * @LRG_PRIMITIVE_CONE: Cone (vertices, radius1, radius2, depth)
 * @LRG_PRIMITIVE_TORUS: Torus (major_segments, minor_segments, major_radius, minor_radius)
 * @LRG_PRIMITIVE_GRID: Grid plane (x_subdivisions, y_subdivisions, size)
 * @LRG_PRIMITIVE_MESH: Custom mesh from vertex/face data (mesh_data parameter)
 * @LRG_PRIMITIVE_RECTANGLE_2D: 2D rectangle (width, height, filled)
 * @LRG_PRIMITIVE_CIRCLE_2D: 2D circle (radius, filled)
 *
 * Primitive types for scene objects.
 * Includes 3D primitives (Blender-compatible) and 2D shapes.
 */
typedef enum
{
    LRG_PRIMITIVE_PLANE,
    LRG_PRIMITIVE_CUBE,
    LRG_PRIMITIVE_CIRCLE,
    LRG_PRIMITIVE_UV_SPHERE,
    LRG_PRIMITIVE_ICO_SPHERE,
    LRG_PRIMITIVE_CYLINDER,
    LRG_PRIMITIVE_CONE,
    LRG_PRIMITIVE_TORUS,
    LRG_PRIMITIVE_GRID,
    LRG_PRIMITIVE_MESH,
    LRG_PRIMITIVE_RECTANGLE_2D,
    LRG_PRIMITIVE_CIRCLE_2D
} LrgPrimitiveType;

LRG_AVAILABLE_IN_ALL
GType lrg_primitive_type_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_PRIMITIVE_TYPE (lrg_primitive_type_get_type ())

/**
 * LrgCircleFillType:
 * @LRG_CIRCLE_FILL_NOTHING: No fill (outline only)
 * @LRG_CIRCLE_FILL_NGON: N-gon fill
 * @LRG_CIRCLE_FILL_TRIFAN: Triangle fan fill
 *
 * Fill types for circle primitives.
 * Corresponds to Blender's circle primitive fill options.
 */
typedef enum
{
    LRG_CIRCLE_FILL_NOTHING,
    LRG_CIRCLE_FILL_NGON,
    LRG_CIRCLE_FILL_TRIFAN
} LrgCircleFillType;

LRG_AVAILABLE_IN_ALL
GType lrg_circle_fill_type_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_CIRCLE_FILL_TYPE (lrg_circle_fill_type_get_type ())

/* ==========================================================================
 * Scripting System
 * ========================================================================== */

/**
 * LRG_SCRIPTING_ERROR:
 *
 * Error domain for scripting system errors.
 */
#define LRG_SCRIPTING_ERROR (lrg_scripting_error_quark ())

LRG_AVAILABLE_IN_ALL
GQuark lrg_scripting_error_quark (void);

/**
 * LrgScriptingError:
 * @LRG_SCRIPTING_ERROR_FAILED: Generic failure
 * @LRG_SCRIPTING_ERROR_LOAD: Script loading failed
 * @LRG_SCRIPTING_ERROR_SYNTAX: Script syntax error
 * @LRG_SCRIPTING_ERROR_RUNTIME: Runtime error during script execution
 * @LRG_SCRIPTING_ERROR_TYPE: Type conversion or mismatch error
 * @LRG_SCRIPTING_ERROR_NOT_FOUND: Function or variable not found
 * @LRG_SCRIPTING_ERROR_GI_FAILED: GObject Introspection operation failed
 * @LRG_SCRIPTING_ERROR_TYPELIB_NOT_FOUND: Typelib not found
 * @LRG_SCRIPTING_ERROR_BUDGET: a script task ran past its watchdog
 *   without yielding (#LrgScriptScheduler)
 * @LRG_SCRIPTING_ERROR_UNSUPPORTED: the backend cannot do what was asked
 *   (a wait outside a coroutine task, a task on a backend without one)
 *
 * Error codes for the scripting system.
 */
typedef enum
{
    LRG_SCRIPTING_ERROR_FAILED,
    LRG_SCRIPTING_ERROR_LOAD,
    LRG_SCRIPTING_ERROR_SYNTAX,
    LRG_SCRIPTING_ERROR_RUNTIME,
    LRG_SCRIPTING_ERROR_TYPE,
    LRG_SCRIPTING_ERROR_NOT_FOUND,
    LRG_SCRIPTING_ERROR_GI_FAILED,
    LRG_SCRIPTING_ERROR_TYPELIB_NOT_FOUND,
    LRG_SCRIPTING_ERROR_BUDGET,
    LRG_SCRIPTING_ERROR_UNSUPPORTED
} LrgScriptingError;

/**
 * LrgScriptTaskState:
 * @LRG_SCRIPT_TASK_STATE_PENDING: added, not resumed yet
 * @LRG_SCRIPT_TASK_STATE_RUNNING: being resumed right now
 * @LRG_SCRIPT_TASK_STATE_WAITING: suspended until its wait is over (a
 *   time, frames, a condition, or the next frame after a yield or a
 *   preemption by the budget)
 * @LRG_SCRIPT_TASK_STATE_FINISHED: the body returned
 * @LRG_SCRIPT_TASK_STATE_CANCELLED: cancelled (lrg_script_task_cancel())
 * @LRG_SCRIPT_TASK_STATE_FAILED: the body raised an error, or ran past
 *   its watchdog
 *
 * Where an #LrgScriptTask is in its life.  The last three are final.
 */
typedef enum
{
    LRG_SCRIPT_TASK_STATE_PENDING,
    LRG_SCRIPT_TASK_STATE_RUNNING,
    LRG_SCRIPT_TASK_STATE_WAITING,
    LRG_SCRIPT_TASK_STATE_FINISHED,
    LRG_SCRIPT_TASK_STATE_CANCELLED,
    LRG_SCRIPT_TASK_STATE_FAILED
} LrgScriptTaskState;

LRG_AVAILABLE_IN_ALL
GType lrg_script_task_state_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_SCRIPT_TASK_STATE (lrg_script_task_state_get_type ())

/**
 * LrgScriptWaitKind:
 * @LRG_SCRIPT_WAIT_NONE: runs again on the next frame (a yield, or a
 *   preemption when the frame's budget ran out)
 * @LRG_SCRIPT_WAIT_SECONDS: until a number of seconds of scheduler time
 *   passed
 * @LRG_SCRIPT_WAIT_FRAMES: until a number of scheduler frames passed
 * @LRG_SCRIPT_WAIT_CONDITION: until a condition holds (checked once a
 *   frame, before the task would run), or its timeout
 *
 * What a suspended #LrgScriptTask waits for.
 */
typedef enum
{
    LRG_SCRIPT_WAIT_NONE,
    LRG_SCRIPT_WAIT_SECONDS,
    LRG_SCRIPT_WAIT_FRAMES,
    LRG_SCRIPT_WAIT_CONDITION
} LrgScriptWaitKind;

LRG_AVAILABLE_IN_ALL
GType lrg_script_wait_kind_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_SCRIPT_WAIT_KIND (lrg_script_wait_kind_get_type ())

/**
 * LrgBindingConflictPolicy:
 * @LRG_BINDING_CONFLICT_REFUSE: binding a key another action holds is
 *   refused; nothing changes
 * @LRG_BINDING_CONFLICT_REPLACE: the other actions lose the key
 * @LRG_BINDING_CONFLICT_SWAP: the other actions get the key the action
 *   had in that slot (or lose the key when it had none)
 * @LRG_BINDING_CONFLICT_KEEP: both keep it (one key, several actions)
 *
 * What lrg_binding_catalog_bind() does when the key is bound elsewhere.
 */
typedef enum
{
    LRG_BINDING_CONFLICT_REFUSE,
    LRG_BINDING_CONFLICT_REPLACE,
    LRG_BINDING_CONFLICT_SWAP,
    LRG_BINDING_CONFLICT_KEEP
} LrgBindingConflictPolicy;

LRG_AVAILABLE_IN_ALL
GType lrg_binding_conflict_policy_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_BINDING_CONFLICT_POLICY (lrg_binding_conflict_policy_get_type ())

LRG_AVAILABLE_IN_ALL
GType lrg_scripting_error_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_SCRIPTING_ERROR (lrg_scripting_error_get_type ())

/**
 * LrgScriptAccessFlags:
 * @LRG_SCRIPT_ACCESS_NONE: No script access (property hidden)
 * @LRG_SCRIPT_ACCESS_READ: Property is readable from scripts
 * @LRG_SCRIPT_ACCESS_WRITE: Property is writable from scripts
 * @LRG_SCRIPT_ACCESS_READWRITE: Full read/write access from scripts
 *
 * Flags controlling script access to GObject properties.
 *
 * Objects implementing #LrgScriptable can return these flags from
 * their get_property_access() implementation to control what scripts
 * can do with each property.
 */
typedef enum /*< flags >*/
{
    LRG_SCRIPT_ACCESS_NONE      = 0,
    LRG_SCRIPT_ACCESS_READ      = 1 << 0,
    LRG_SCRIPT_ACCESS_WRITE     = 1 << 1,
    LRG_SCRIPT_ACCESS_READWRITE = (LRG_SCRIPT_ACCESS_READ | LRG_SCRIPT_ACCESS_WRITE)
} LrgScriptAccessFlags;

LRG_AVAILABLE_IN_ALL
GType lrg_script_access_flags_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_SCRIPT_ACCESS_FLAGS (lrg_script_access_flags_get_type ())

/* ==========================================================================
 * Economy System (Phase 2)
 * ========================================================================== */

/**
 * LRG_ECONOMY_ERROR:
 *
 * Error domain for economy system errors.
 *
 * Since: 1.0
 */
#define LRG_ECONOMY_ERROR (lrg_economy_error_quark ())

LRG_AVAILABLE_IN_ALL
GQuark lrg_economy_error_quark (void);

/**
 * LrgEconomyError:
 * @LRG_ECONOMY_ERROR_FAILED: Generic failure
 * @LRG_ECONOMY_ERROR_INSUFFICIENT: Insufficient resources
 * @LRG_ECONOMY_ERROR_INVALID_RESOURCE: Invalid resource reference
 * @LRG_ECONOMY_ERROR_INVALID_RECIPE: Invalid recipe reference
 * @LRG_ECONOMY_ERROR_PRODUCTION_FAILED: Production failed
 *
 * Error codes for the economy system.
 *
 * Since: 1.0
 */
typedef enum
{
    LRG_ECONOMY_ERROR_FAILED,
    LRG_ECONOMY_ERROR_INSUFFICIENT,
    LRG_ECONOMY_ERROR_INVALID_RESOURCE,
    LRG_ECONOMY_ERROR_INVALID_RECIPE,
    LRG_ECONOMY_ERROR_PRODUCTION_FAILED
} LrgEconomyError;

LRG_AVAILABLE_IN_ALL
GType lrg_economy_error_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_ECONOMY_ERROR (lrg_economy_error_get_type ())

/**
 * LrgResourceCategory:
 * @LRG_RESOURCE_CATEGORY_CURRENCY: Monetary currency (gold, coins, credits)
 * @LRG_RESOURCE_CATEGORY_MATERIAL: Raw or crafting materials
 * @LRG_RESOURCE_CATEGORY_FOOD: Food and consumables
 * @LRG_RESOURCE_CATEGORY_ENERGY: Energy, fuel, power
 * @LRG_RESOURCE_CATEGORY_POPULATION: Population, workers, units
 * @LRG_RESOURCE_CATEGORY_RESEARCH: Research points, science
 * @LRG_RESOURCE_CATEGORY_CUSTOM: Custom user-defined category
 *
 * Categories for resource types in the economy system.
 *
 * Since: 1.0
 */
typedef enum
{
    LRG_RESOURCE_CATEGORY_CURRENCY,
    LRG_RESOURCE_CATEGORY_MATERIAL,
    LRG_RESOURCE_CATEGORY_FOOD,
    LRG_RESOURCE_CATEGORY_ENERGY,
    LRG_RESOURCE_CATEGORY_POPULATION,
    LRG_RESOURCE_CATEGORY_RESEARCH,
    LRG_RESOURCE_CATEGORY_CUSTOM
} LrgResourceCategory;

LRG_AVAILABLE_IN_ALL
GType lrg_resource_category_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_RESOURCE_CATEGORY (lrg_resource_category_get_type ())

/* ==========================================================================
 * Building System (Phase 2)
 * ========================================================================== */

/**
 * LRG_BUILDING_ERROR:
 *
 * Error domain for building system errors.
 *
 * Since: 1.0
 */
#define LRG_BUILDING_ERROR (lrg_building_error_quark ())

LRG_AVAILABLE_IN_ALL
GQuark lrg_building_error_quark (void);

/**
 * LrgBuildingError:
 * @LRG_BUILDING_ERROR_FAILED: Generic failure
 * @LRG_BUILDING_ERROR_INVALID_POSITION: Invalid placement position
 * @LRG_BUILDING_ERROR_AREA_BLOCKED: Placement area is blocked
 * @LRG_BUILDING_ERROR_INVALID_TERRAIN: Terrain type not allowed
 * @LRG_BUILDING_ERROR_INSUFFICIENT_RESOURCES: Not enough resources to build
 * @LRG_BUILDING_ERROR_MAX_LEVEL: Building is already at maximum level
 *
 * Error codes for the building system.
 *
 * Since: 1.0
 */
typedef enum
{
    LRG_BUILDING_ERROR_FAILED,
    LRG_BUILDING_ERROR_INVALID_POSITION,
    LRG_BUILDING_ERROR_AREA_BLOCKED,
    LRG_BUILDING_ERROR_INVALID_TERRAIN,
    LRG_BUILDING_ERROR_INSUFFICIENT_RESOURCES,
    LRG_BUILDING_ERROR_MAX_LEVEL
} LrgBuildingError;

LRG_AVAILABLE_IN_ALL
GType lrg_building_error_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_BUILDING_ERROR (lrg_building_error_get_type ())

/**
 * LrgBuildingCategory:
 * @LRG_BUILDING_CATEGORY_PRODUCTION: Production buildings (factories, farms)
 * @LRG_BUILDING_CATEGORY_RESIDENTIAL: Residential buildings (houses, apartments)
 * @LRG_BUILDING_CATEGORY_COMMERCIAL: Commercial buildings (shops, markets)
 * @LRG_BUILDING_CATEGORY_INFRASTRUCTURE: Infrastructure (roads, power, water)
 * @LRG_BUILDING_CATEGORY_DECORATION: Decorative buildings (parks, statues)
 * @LRG_BUILDING_CATEGORY_SPECIAL: Special buildings (unique, story-related)
 *
 * Categories for building types.
 *
 * Since: 1.0
 */
typedef enum
{
    LRG_BUILDING_CATEGORY_PRODUCTION,
    LRG_BUILDING_CATEGORY_RESIDENTIAL,
    LRG_BUILDING_CATEGORY_COMMERCIAL,
    LRG_BUILDING_CATEGORY_INFRASTRUCTURE,
    LRG_BUILDING_CATEGORY_DECORATION,
    LRG_BUILDING_CATEGORY_SPECIAL
} LrgBuildingCategory;

LRG_AVAILABLE_IN_ALL
GType lrg_building_category_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_BUILDING_CATEGORY (lrg_building_category_get_type ())

/**
 * LrgRotation:
 * @LRG_ROTATION_0: No rotation (0 degrees)
 * @LRG_ROTATION_90: 90 degrees clockwise
 * @LRG_ROTATION_180: 180 degrees
 * @LRG_ROTATION_270: 270 degrees clockwise (90 counter-clockwise)
 *
 * Rotation angles for building placement.
 *
 * Since: 1.0
 */
typedef enum
{
    LRG_ROTATION_0   = 0,
    LRG_ROTATION_90  = 90,
    LRG_ROTATION_180 = 180,
    LRG_ROTATION_270 = 270
} LrgRotation;

LRG_AVAILABLE_IN_ALL
GType lrg_rotation_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_ROTATION (lrg_rotation_get_type ())

/**
 * LrgTerrainType:
 * @LRG_TERRAIN_NONE: No terrain (void)
 * @LRG_TERRAIN_GRASS: Grass terrain
 * @LRG_TERRAIN_DIRT: Dirt/earth terrain
 * @LRG_TERRAIN_SAND: Sand terrain
 * @LRG_TERRAIN_WATER: Water terrain
 * @LRG_TERRAIN_ROCK: Rock/stone terrain
 * @LRG_TERRAIN_ROAD: Road/paved terrain
 * @LRG_TERRAIN_SNOW: Snow terrain
 * @LRG_TERRAIN_MUD: Mud terrain
 * @LRG_TERRAIN_ANY: All terrain types
 *
 * Terrain types for building placement validation.
 * These are flags and can be combined.
 *
 * Since: 1.0
 */
typedef enum /*< flags >*/
{
    LRG_TERRAIN_NONE  = 0,
    LRG_TERRAIN_GRASS = 1 << 0,
    LRG_TERRAIN_DIRT  = 1 << 1,
    LRG_TERRAIN_SAND  = 1 << 2,
    LRG_TERRAIN_WATER = 1 << 3,
    LRG_TERRAIN_ROCK  = 1 << 4,
    LRG_TERRAIN_ROAD  = 1 << 5,
    LRG_TERRAIN_SNOW  = 1 << 6,
    LRG_TERRAIN_MUD   = 1 << 7,
    LRG_TERRAIN_ANY   = 0xFF
} LrgTerrainType;

LRG_AVAILABLE_IN_ALL
GType lrg_terrain_type_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_TERRAIN_TYPE (lrg_terrain_type_get_type ())

/* ==========================================================================
 * Vehicle System (Phase 2)
 * ========================================================================== */

/**
 * LRG_VEHICLE_ERROR:
 *
 * Error domain for vehicle system errors.
 *
 * Since: 1.0
 */
#define LRG_VEHICLE_ERROR (lrg_vehicle_error_quark ())

LRG_AVAILABLE_IN_ALL
GQuark lrg_vehicle_error_quark (void);

/**
 * LrgVehicleError:
 * @LRG_VEHICLE_ERROR_FAILED: Generic failure
 * @LRG_VEHICLE_ERROR_NO_WHEELS: Vehicle has no wheels attached
 * @LRG_VEHICLE_ERROR_INVALID_ROAD: Invalid road reference
 *
 * Error codes for the vehicle system.
 *
 * Since: 1.0
 */
typedef enum
{
    LRG_VEHICLE_ERROR_FAILED,
    LRG_VEHICLE_ERROR_NO_WHEELS,
    LRG_VEHICLE_ERROR_INVALID_ROAD
} LrgVehicleError;

LRG_AVAILABLE_IN_ALL
GType lrg_vehicle_error_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_VEHICLE_ERROR (lrg_vehicle_error_get_type ())

/**
 * LrgVehicleCameraMode:
 * @LRG_VEHICLE_CAMERA_FOLLOW: Third-person follow camera
 * @LRG_VEHICLE_CAMERA_HOOD: Hood/bonnet camera
 * @LRG_VEHICLE_CAMERA_COCKPIT: First-person cockpit view
 * @LRG_VEHICLE_CAMERA_FREE: Free look around vehicle
 *
 * Camera modes for vehicle cameras.
 *
 * Since: 1.0
 */
typedef enum
{
    LRG_VEHICLE_CAMERA_FOLLOW,
    LRG_VEHICLE_CAMERA_HOOD,
    LRG_VEHICLE_CAMERA_COCKPIT,
    LRG_VEHICLE_CAMERA_FREE
} LrgVehicleCameraMode;

LRG_AVAILABLE_IN_ALL
GType lrg_vehicle_camera_mode_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_VEHICLE_CAMERA_MODE (lrg_vehicle_camera_mode_get_type ())

/**
 * LrgTrafficBehavior:
 * @LRG_TRAFFIC_BEHAVIOR_CALM: Slow, cautious driving
 * @LRG_TRAFFIC_BEHAVIOR_NORMAL: Normal traffic behavior
 * @LRG_TRAFFIC_BEHAVIOR_AGGRESSIVE: Fast, aggressive driving
 *
 * Driving behavior for AI traffic agents.
 *
 * Since: 1.0
 */
typedef enum
{
    LRG_TRAFFIC_BEHAVIOR_CALM,
    LRG_TRAFFIC_BEHAVIOR_NORMAL,
    LRG_TRAFFIC_BEHAVIOR_AGGRESSIVE
} LrgTrafficBehavior;

LRG_AVAILABLE_IN_ALL
GType lrg_traffic_behavior_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_TRAFFIC_BEHAVIOR (lrg_traffic_behavior_get_type ())

/**
 * LrgRoadType:
 * @LRG_ROAD_TYPE_HIGHWAY: High-speed highway
 * @LRG_ROAD_TYPE_MAIN: Main road/avenue
 * @LRG_ROAD_TYPE_STREET: Regular street
 * @LRG_ROAD_TYPE_ALLEY: Narrow alley
 * @LRG_ROAD_TYPE_DIRT: Unpaved dirt road
 *
 * Types of roads in a road network.
 *
 * Since: 1.0
 */
typedef enum
{
    LRG_ROAD_TYPE_HIGHWAY,
    LRG_ROAD_TYPE_MAIN,
    LRG_ROAD_TYPE_STREET,
    LRG_ROAD_TYPE_ALLEY,
    LRG_ROAD_TYPE_DIRT
} LrgRoadType;

LRG_AVAILABLE_IN_ALL
GType lrg_road_type_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_ROAD_TYPE (lrg_road_type_get_type ())

/* ==========================================================================
 * Idle Game System (Phase 2)
 * ========================================================================== */

/**
 * LrgBigNumberFormat:
 * @LRG_BIG_NUMBER_FORMAT_SHORT: Short format (1.5M, 2.3B, 4.7T)
 * @LRG_BIG_NUMBER_FORMAT_SCIENTIFIC: Scientific notation (1.5e6)
 * @LRG_BIG_NUMBER_FORMAT_FULL: Full number with separators (1,500,000)
 *
 * Formatting options for big numbers.
 *
 * Since: 1.0
 */
typedef enum
{
    LRG_BIG_NUMBER_FORMAT_SHORT,
    LRG_BIG_NUMBER_FORMAT_SCIENTIFIC,
    LRG_BIG_NUMBER_FORMAT_FULL
} LrgBigNumberFormat;

LRG_AVAILABLE_IN_ALL
GType lrg_big_number_format_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_BIG_NUMBER_FORMAT (lrg_big_number_format_get_type ())

/**
 * LrgAutomationMode:
 * @LRG_AUTOMATION_MODE_CLICK: Auto-click (trigger action)
 * @LRG_AUTOMATION_MODE_BUY_ONE: Auto-buy one unit
 * @LRG_AUTOMATION_MODE_BUY_MAX: Auto-buy maximum affordable
 * @LRG_AUTOMATION_MODE_UPGRADE: Auto-upgrade when available
 *
 * Modes for idle game automation.
 *
 * Since: 1.0
 */
typedef enum
{
    LRG_AUTOMATION_MODE_CLICK,
    LRG_AUTOMATION_MODE_BUY_ONE,
    LRG_AUTOMATION_MODE_BUY_MAX,
    LRG_AUTOMATION_MODE_UPGRADE
} LrgAutomationMode;

LRG_AVAILABLE_IN_ALL
GType lrg_automation_mode_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_AUTOMATION_MODE (lrg_automation_mode_get_type ())

/**
 * LrgMilestoneCondition:
 * @LRG_MILESTONE_CONDITION_REACH: Reach a target value
 * @LRG_MILESTONE_CONDITION_ACCUMULATE: Accumulate total over time
 * @LRG_MILESTONE_CONDITION_COUNT: Count occurrences
 * @LRG_MILESTONE_CONDITION_PRESTIGE: Prestige a certain number of times
 *
 * Conditions for milestone achievement.
 *
 * Since: 1.0
 */
typedef enum
{
    LRG_MILESTONE_CONDITION_REACH,
    LRG_MILESTONE_CONDITION_ACCUMULATE,
    LRG_MILESTONE_CONDITION_COUNT,
    LRG_MILESTONE_CONDITION_PRESTIGE
} LrgMilestoneCondition;

LRG_AVAILABLE_IN_ALL
GType lrg_milestone_condition_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_MILESTONE_CONDITION (lrg_milestone_condition_get_type ())

/* ==========================================================================
 * Particle System (Phase 3)
 * ========================================================================== */

/**
 * LRG_PARTICLE_ERROR:
 *
 * Error domain for particle system errors.
 *
 * Since: 1.0
 */
#define LRG_PARTICLE_ERROR (lrg_particle_error_quark ())

LRG_AVAILABLE_IN_ALL
GQuark lrg_particle_error_quark (void);

/**
 * LrgParticleError:
 * @LRG_PARTICLE_ERROR_FAILED: Generic failure
 * @LRG_PARTICLE_ERROR_POOL_EXHAUSTED: Particle pool is exhausted
 * @LRG_PARTICLE_ERROR_GPU_NOT_AVAILABLE: GPU compute not available
 * @LRG_PARTICLE_ERROR_SHADER_COMPILE: Shader compilation failed
 *
 * Error codes for the particle system.
 *
 * Since: 1.0
 */
typedef enum
{
    LRG_PARTICLE_ERROR_FAILED,
    LRG_PARTICLE_ERROR_POOL_EXHAUSTED,
    LRG_PARTICLE_ERROR_GPU_NOT_AVAILABLE,
    LRG_PARTICLE_ERROR_SHADER_COMPILE
} LrgParticleError;

LRG_AVAILABLE_IN_ALL
GType lrg_particle_error_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_PARTICLE_ERROR (lrg_particle_error_get_type ())

/**
 * LrgEmissionShape:
 * @LRG_EMISSION_SHAPE_POINT: Emit from a single point
 * @LRG_EMISSION_SHAPE_CIRCLE: Emit from a circle (2D) or sphere surface
 * @LRG_EMISSION_SHAPE_RECTANGLE: Emit from a rectangular area
 * @LRG_EMISSION_SHAPE_CONE: Emit in a cone direction
 * @LRG_EMISSION_SHAPE_MESH: Emit from mesh surface vertices
 *
 * Emission shape types for particle emitters.
 *
 * Since: 1.0
 */
typedef enum
{
    LRG_EMISSION_SHAPE_POINT,
    LRG_EMISSION_SHAPE_CIRCLE,
    LRG_EMISSION_SHAPE_RECTANGLE,
    LRG_EMISSION_SHAPE_CONE,
    LRG_EMISSION_SHAPE_MESH
} LrgEmissionShape;

LRG_AVAILABLE_IN_ALL
GType lrg_emission_shape_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_EMISSION_SHAPE (lrg_emission_shape_get_type ())

/**
 * LrgParticleRenderMode:
 * @LRG_PARTICLE_RENDER_BILLBOARD: Camera-facing billboard
 * @LRG_PARTICLE_RENDER_STRETCHED_BILLBOARD: Stretched along velocity
 * @LRG_PARTICLE_RENDER_TRAIL: Trail/ribbon rendering
 * @LRG_PARTICLE_RENDER_MESH: Mesh instance rendering
 *
 * Render modes for particles.
 *
 * Since: 1.0
 */
typedef enum
{
    LRG_PARTICLE_RENDER_BILLBOARD,
    LRG_PARTICLE_RENDER_STRETCHED_BILLBOARD,
    LRG_PARTICLE_RENDER_TRAIL,
    LRG_PARTICLE_RENDER_MESH
} LrgParticleRenderMode;

LRG_AVAILABLE_IN_ALL
GType lrg_particle_render_mode_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_PARTICLE_RENDER_MODE (lrg_particle_render_mode_get_type ())

/**
 * LrgBillboardMode:
 * @LRG_BILLBOARD_MODE_AXIS_Y: quads turn about the world Y axis only and
 *   stay upright (trees, NPCs, monsters)
 * @LRG_BILLBOARD_MODE_SPHERICAL: quads face the camera plane fully
 *   (particles, markers)
 *
 * How billboards are oriented towards the camera.
 */
typedef enum
{
    LRG_BILLBOARD_MODE_AXIS_Y,
    LRG_BILLBOARD_MODE_SPHERICAL
} LrgBillboardMode;

LRG_AVAILABLE_IN_ALL
GType lrg_billboard_mode_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_BILLBOARD_MODE (lrg_billboard_mode_get_type ())

/**
 * LrgTerrainUvVariant:
 * @LRG_TERRAIN_UV_NONE: texture drawn as is
 * @LRG_TERRAIN_UV_ROTATE_90: rotate the cell's texture coordinates a
 *   quarter turn, (s, t) -> (t, 1 - s); applied before the flips
 * @LRG_TERRAIN_UV_FLIP_U: mirror the cell's texture horizontally
 *   (s -> 1 - s)
 * @LRG_TERRAIN_UV_FLIP_V: mirror the cell's texture vertically
 *   (t -> 1 - t)
 *
 * Per-cell texture orientation of an #LrgTerrain. The three bits give
 * eight orientations of one tile texture; both flips together are a
 * half turn.
 */
typedef enum /*< flags >*/
{
    LRG_TERRAIN_UV_NONE      = 0,
    LRG_TERRAIN_UV_ROTATE_90 = 1 << 0,
    LRG_TERRAIN_UV_FLIP_U    = 1 << 1,
    LRG_TERRAIN_UV_FLIP_V    = 1 << 2
} LrgTerrainUvVariant;

LRG_AVAILABLE_IN_ALL
GType lrg_terrain_uv_variant_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_TERRAIN_UV_VARIANT (lrg_terrain_uv_variant_get_type ())

/**
 * LrgParticleBackendType:
 * @LRG_PARTICLE_BACKEND_CPU: CPU-based simulation
 * @LRG_PARTICLE_BACKEND_GPU: GPU compute shader simulation
 *
 * Backend types for particle simulation.
 *
 * Since: 1.0
 */
typedef enum
{
    LRG_PARTICLE_BACKEND_CPU,
    LRG_PARTICLE_BACKEND_GPU
} LrgParticleBackendType;

LRG_AVAILABLE_IN_ALL
GType lrg_particle_backend_type_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_PARTICLE_BACKEND_TYPE (lrg_particle_backend_type_get_type ())

/**
 * LrgParticleBlendMode:
 * @LRG_PARTICLE_BLEND_ADDITIVE: Additive blending (fire, glow)
 * @LRG_PARTICLE_BLEND_ALPHA: Standard alpha blending
 * @LRG_PARTICLE_BLEND_MULTIPLY: Multiply blending (shadows)
 *
 * Blend modes for particle rendering.
 *
 * Since: 1.0
 */
typedef enum
{
    LRG_PARTICLE_BLEND_ADDITIVE,
    LRG_PARTICLE_BLEND_ALPHA,
    LRG_PARTICLE_BLEND_MULTIPLY
} LrgParticleBlendMode;

LRG_AVAILABLE_IN_ALL
GType lrg_particle_blend_mode_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_PARTICLE_BLEND_MODE (lrg_particle_blend_mode_get_type ())

/**
 * LrgPoolGrowPolicy:
 * @LRG_POOL_GROW_NONE: Pool does not grow; fails when exhausted
 * @LRG_POOL_GROW_DOUBLE: Double capacity when exhausted
 * @LRG_POOL_GROW_LINEAR: Add fixed increment when exhausted
 * @LRG_POOL_GROW_RECYCLE: Recycle oldest alive item when exhausted
 *
 * Growth policy for object pools.
 *
 * Since: 1.0
 */
typedef enum
{
    LRG_POOL_GROW_NONE,
    LRG_POOL_GROW_DOUBLE,
    LRG_POOL_GROW_LINEAR,
    LRG_POOL_GROW_RECYCLE
} LrgPoolGrowPolicy;

LRG_AVAILABLE_IN_ALL
GType lrg_pool_grow_policy_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_POOL_GROW_POLICY (lrg_pool_grow_policy_get_type ())

/* ==========================================================================
 * Post-Processing System (Phase 3)
 * ========================================================================== */

/**
 * LRG_POSTPROCESS_ERROR:
 *
 * Error domain for post-processing system errors.
 *
 * Since: 1.0
 */
#define LRG_POSTPROCESS_ERROR (lrg_postprocess_error_quark ())

LRG_AVAILABLE_IN_ALL
GQuark lrg_postprocess_error_quark (void);

/**
 * LrgPostProcessError:
 * @LRG_POSTPROCESS_ERROR_FAILED: Generic failure
 * @LRG_POSTPROCESS_ERROR_SHADER_COMPILE: Shader compilation failed
 * @LRG_POSTPROCESS_ERROR_TEXTURE_LOAD: Texture loading failed (e.g., LUT)
 * @LRG_POSTPROCESS_ERROR_FRAMEBUFFER: Framebuffer creation failed
 *
 * Error codes for the post-processing system.
 *
 * Since: 1.0
 */
typedef enum
{
    LRG_POSTPROCESS_ERROR_FAILED,
    LRG_POSTPROCESS_ERROR_SHADER_COMPILE,
    LRG_POSTPROCESS_ERROR_TEXTURE_LOAD,
    LRG_POSTPROCESS_ERROR_FRAMEBUFFER
} LrgPostProcessError;

LRG_AVAILABLE_IN_ALL
GType lrg_postprocess_error_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_POSTPROCESS_ERROR (lrg_postprocess_error_get_type ())

/**
 * LrgFxaaQuality:
 * @LRG_FXAA_QUALITY_LOW: Low quality (fastest)
 * @LRG_FXAA_QUALITY_MEDIUM: Medium quality
 * @LRG_FXAA_QUALITY_HIGH: High quality
 * @LRG_FXAA_QUALITY_ULTRA: Ultra quality (slowest)
 *
 * Quality presets for FXAA anti-aliasing.
 *
 * Since: 1.0
 */
typedef enum
{
    LRG_FXAA_QUALITY_LOW,
    LRG_FXAA_QUALITY_MEDIUM,
    LRG_FXAA_QUALITY_HIGH,
    LRG_FXAA_QUALITY_ULTRA
} LrgFxaaQuality;

LRG_AVAILABLE_IN_ALL
GType lrg_fxaa_quality_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_FXAA_QUALITY (lrg_fxaa_quality_get_type ())

/**
 * LrgBokehShape:
 * @LRG_BOKEH_CIRCLE: Circular bokeh
 * @LRG_BOKEH_HEXAGON: Hexagonal bokeh
 * @LRG_BOKEH_OCTAGON: Octagonal bokeh
 *
 * Bokeh shapes for depth of field effect.
 *
 * Since: 1.0
 */
typedef enum
{
    LRG_BOKEH_CIRCLE,
    LRG_BOKEH_HEXAGON,
    LRG_BOKEH_OCTAGON
} LrgBokehShape;

LRG_AVAILABLE_IN_ALL
GType lrg_bokeh_shape_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_BOKEH_SHAPE (lrg_bokeh_shape_get_type ())

/* ==========================================================================
 * Animation System (Phase 3)
 * ========================================================================== */

/**
 * LRG_ANIMATION_ERROR:
 *
 * Error domain for animation system errors.
 *
 * Since: 1.0
 */
#define LRG_ANIMATION_ERROR (lrg_animation_error_quark ())

LRG_AVAILABLE_IN_ALL
GQuark lrg_animation_error_quark (void);

/**
 * LrgAnimationError:
 * @LRG_ANIMATION_ERROR_FAILED: Generic failure
 * @LRG_ANIMATION_ERROR_CLIP_NOT_FOUND: Animation clip not found
 * @LRG_ANIMATION_ERROR_STATE_NOT_FOUND: State not found in state machine
 * @LRG_ANIMATION_ERROR_INVALID_TRANSITION: Invalid transition definition
 * @LRG_ANIMATION_ERROR_BONE_NOT_FOUND: Bone not found in skeleton
 * @LRG_ANIMATION_ERROR_IK_FAILED: Inverse kinematics solve failed
 *
 * Error codes for the animation system.
 *
 * Since: 1.0
 */
typedef enum
{
    LRG_ANIMATION_ERROR_FAILED,
    LRG_ANIMATION_ERROR_CLIP_NOT_FOUND,
    LRG_ANIMATION_ERROR_STATE_NOT_FOUND,
    LRG_ANIMATION_ERROR_INVALID_TRANSITION,
    LRG_ANIMATION_ERROR_BONE_NOT_FOUND,
    LRG_ANIMATION_ERROR_IK_FAILED
} LrgAnimationError;

LRG_AVAILABLE_IN_ALL
GType lrg_animation_error_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_ANIMATION_ERROR (lrg_animation_error_get_type ())

/**
 * LrgAnimationLoopMode:
 * @LRG_ANIMATION_LOOP_NONE: Play once and stop
 * @LRG_ANIMATION_LOOP_REPEAT: Loop from start when finished
 * @LRG_ANIMATION_LOOP_PINGPONG: Play forward then reverse
 * @LRG_ANIMATION_LOOP_CLAMP_FOREVER: Stop at last frame
 *
 * Animation clip loop modes.
 *
 * Since: 1.0
 */
typedef enum
{
    LRG_ANIMATION_LOOP_NONE,
    LRG_ANIMATION_LOOP_REPEAT,
    LRG_ANIMATION_LOOP_PINGPONG,
    LRG_ANIMATION_LOOP_CLAMP_FOREVER
} LrgAnimationLoopMode;

LRG_AVAILABLE_IN_ALL
GType lrg_animation_loop_mode_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_ANIMATION_LOOP_MODE (lrg_animation_loop_mode_get_type ())

/**
 * LrgAnimatorState:
 * @LRG_ANIMATOR_STOPPED: Not playing
 * @LRG_ANIMATOR_PLAYING: Playing animation
 * @LRG_ANIMATOR_PAUSED: Playback paused
 *
 * Animator playback states.
 *
 * Since: 1.0
 */
typedef enum
{
    LRG_ANIMATOR_STOPPED,
    LRG_ANIMATOR_PLAYING,
    LRG_ANIMATOR_PAUSED
} LrgAnimatorState;

LRG_AVAILABLE_IN_ALL
GType lrg_animator_state_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_ANIMATOR_STATE (lrg_animator_state_get_type ())

/**
 * LrgBlendType:
 * @LRG_BLEND_TYPE_1D: 1D threshold-based blending
 * @LRG_BLEND_TYPE_2D_SIMPLE: Simple 2D directional blending
 * @LRG_BLEND_TYPE_2D_FREEFORM: Freeform 2D blending with cartesian positions
 * @LRG_BLEND_TYPE_DIRECT: Direct blend with explicit weights
 *
 * Blend tree types for animation blending.
 *
 * Since: 1.0
 */
typedef enum
{
    LRG_BLEND_TYPE_1D,
    LRG_BLEND_TYPE_2D_SIMPLE,
    LRG_BLEND_TYPE_2D_FREEFORM,
    LRG_BLEND_TYPE_DIRECT
} LrgBlendType;

LRG_AVAILABLE_IN_ALL
GType lrg_blend_type_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_BLEND_TYPE (lrg_blend_type_get_type ())

/**
 * LrgAnimationParameterType:
 * @LRG_ANIM_PARAM_FLOAT: Floating point parameter
 * @LRG_ANIM_PARAM_INT: Integer parameter
 * @LRG_ANIM_PARAM_BOOL: Boolean parameter
 * @LRG_ANIM_PARAM_TRIGGER: One-shot trigger (auto-resets)
 *
 * Types of animation state machine parameters.
 *
 * Since: 1.0
 */
typedef enum
{
    LRG_ANIM_PARAM_FLOAT,
    LRG_ANIM_PARAM_INT,
    LRG_ANIM_PARAM_BOOL,
    LRG_ANIM_PARAM_TRIGGER
} LrgAnimationParameterType;

LRG_AVAILABLE_IN_ALL
GType lrg_animation_parameter_type_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_ANIMATION_PARAMETER_TYPE (lrg_animation_parameter_type_get_type ())

/**
 * LrgLayerBlendMode:
 * @LRG_LAYER_BLEND_OVERRIDE: Override lower layers
 * @LRG_LAYER_BLEND_ADDITIVE: Add to lower layers
 *
 * Blending modes for animation layers.
 *
 * Since: 1.0
 */
typedef enum
{
    LRG_LAYER_BLEND_OVERRIDE,
    LRG_LAYER_BLEND_ADDITIVE
} LrgLayerBlendMode;

LRG_AVAILABLE_IN_ALL
GType lrg_layer_blend_mode_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_LAYER_BLEND_MODE (lrg_layer_blend_mode_get_type ())

/**
 * LrgTransitionInterruptionSource:
 * @LRG_TRANSITION_INTERRUPT_NONE: Cannot be interrupted
 * @LRG_TRANSITION_INTERRUPT_CURRENT: Current state can interrupt
 * @LRG_TRANSITION_INTERRUPT_NEXT: Next state can interrupt
 * @LRG_TRANSITION_INTERRUPT_BOTH: Both states can interrupt
 *
 * Sources that can interrupt a transition.
 *
 * Since: 1.0
 */
typedef enum
{
    LRG_TRANSITION_INTERRUPT_NONE,
    LRG_TRANSITION_INTERRUPT_CURRENT,
    LRG_TRANSITION_INTERRUPT_NEXT,
    LRG_TRANSITION_INTERRUPT_BOTH
} LrgTransitionInterruptionSource;

LRG_AVAILABLE_IN_ALL
GType lrg_transition_interruption_source_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_TRANSITION_INTERRUPTION_SOURCE (lrg_transition_interruption_source_get_type ())

/**
 * LrgConditionComparison:
 * @LRG_CONDITION_EQUALS: Equal to value
 * @LRG_CONDITION_NOT_EQUALS: Not equal to value
 * @LRG_CONDITION_GREATER: Greater than value
 * @LRG_CONDITION_LESS: Less than value
 * @LRG_CONDITION_GREATER_EQUAL: Greater than or equal
 * @LRG_CONDITION_LESS_EQUAL: Less than or equal
 *
 * Comparison operators for transition conditions.
 *
 * Since: 1.0
 */
typedef enum
{
    LRG_CONDITION_EQUALS,
    LRG_CONDITION_NOT_EQUALS,
    LRG_CONDITION_GREATER,
    LRG_CONDITION_LESS,
    LRG_CONDITION_GREATER_EQUAL,
    LRG_CONDITION_LESS_EQUAL
} LrgConditionComparison;

LRG_AVAILABLE_IN_ALL
GType lrg_condition_comparison_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_CONDITION_COMPARISON (lrg_condition_comparison_get_type ())

/**
 * LrgIKSolverType:
 * @LRG_IK_TYPE_FABRIK: Forward And Backward Reaching IK
 * @LRG_IK_TYPE_CCD: Cyclic Coordinate Descent
 * @LRG_IK_TYPE_TWO_BONE: Analytic two-bone solver
 * @LRG_IK_TYPE_LOOK_AT: Look-at rotation solver
 *
 * Inverse kinematics solver types.
 *
 * Since: 1.0
 */
typedef enum
{
    LRG_IK_TYPE_FABRIK,
    LRG_IK_TYPE_CCD,
    LRG_IK_TYPE_TWO_BONE,
    LRG_IK_TYPE_LOOK_AT
} LrgIKSolverType;

LRG_AVAILABLE_IN_ALL
GType lrg_ik_solver_type_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_IK_SOLVER_TYPE (lrg_ik_solver_type_get_type ())

/* ==========================================================================
 * Rich Text System (Phase 3)
 * ========================================================================== */

/**
 * LRG_TEXT_ERROR:
 *
 * Error domain for rich text system errors.
 *
 * Since: 1.0
 */
#define LRG_TEXT_ERROR (lrg_text_error_quark ())

LRG_AVAILABLE_IN_ALL
GQuark lrg_text_error_quark (void);

/**
 * LrgTextError:
 * @LRG_TEXT_ERROR_FAILED: Generic failure
 * @LRG_TEXT_ERROR_FONT_LOAD: Font loading failed
 * @LRG_TEXT_ERROR_INVALID_MARKUP: Invalid markup syntax
 * @LRG_TEXT_ERROR_SHADER_COMPILE: SDF shader compilation failed
 *
 * Error codes for the rich text system.
 *
 * Since: 1.0
 */
typedef enum
{
    LRG_TEXT_ERROR_FAILED,
    LRG_TEXT_ERROR_FONT_LOAD,
    LRG_TEXT_ERROR_INVALID_MARKUP,
    LRG_TEXT_ERROR_SHADER_COMPILE
} LrgTextError;

LRG_AVAILABLE_IN_ALL
GType lrg_text_error_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_TEXT_ERROR (lrg_text_error_get_type ())

/**
 * LrgTextStyle:
 * @LRG_TEXT_STYLE_NONE: No style
 * @LRG_TEXT_STYLE_BOLD: Bold text
 * @LRG_TEXT_STYLE_ITALIC: Italic text
 * @LRG_TEXT_STYLE_UNDERLINE: Underlined text
 * @LRG_TEXT_STYLE_STRIKETHROUGH: Strikethrough text
 *
 * Text style flags for rich text formatting.
 *
 * Since: 1.0
 */
typedef enum /*< flags >*/
{
    LRG_TEXT_STYLE_NONE          = 0,
    LRG_TEXT_STYLE_BOLD          = 1 << 0,
    LRG_TEXT_STYLE_ITALIC        = 1 << 1,
    LRG_TEXT_STYLE_UNDERLINE     = 1 << 2,
    LRG_TEXT_STYLE_STRIKETHROUGH = 1 << 3
} LrgTextStyle;

LRG_AVAILABLE_IN_ALL
GType lrg_text_style_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_TEXT_STYLE (lrg_text_style_get_type ())

/**
 * LrgTextEffectType:
 * @LRG_TEXT_EFFECT_NONE: No effect
 * @LRG_TEXT_EFFECT_SHAKE: Random position jitter
 * @LRG_TEXT_EFFECT_WAVE: Sine wave vertical motion
 * @LRG_TEXT_EFFECT_RAINBOW: Cycling rainbow colors
 * @LRG_TEXT_EFFECT_TYPEWRITER: Progressive character reveal
 * @LRG_TEXT_EFFECT_FADE_IN: Alpha fade in
 * @LRG_TEXT_EFFECT_PULSE: Scale pulsing
 * @LRG_TEXT_EFFECT_CUSTOM: User-defined effect
 *
 * Types of animated text effects.
 *
 * Since: 1.0
 */
typedef enum
{
    LRG_TEXT_EFFECT_NONE,
    LRG_TEXT_EFFECT_SHAKE,
    LRG_TEXT_EFFECT_WAVE,
    LRG_TEXT_EFFECT_RAINBOW,
    LRG_TEXT_EFFECT_TYPEWRITER,
    LRG_TEXT_EFFECT_FADE_IN,
    LRG_TEXT_EFFECT_PULSE,
    LRG_TEXT_EFFECT_CUSTOM
} LrgTextEffectType;

LRG_AVAILABLE_IN_ALL
GType lrg_text_effect_type_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_TEXT_EFFECT_TYPE (lrg_text_effect_type_get_type ())

/**
 * LrgTextDirection:
 * @LRG_TEXT_DIRECTION_LTR: Left-to-right text
 * @LRG_TEXT_DIRECTION_RTL: Right-to-left text
 * @LRG_TEXT_DIRECTION_AUTO: Auto-detect from content
 *
 * Text direction for bidirectional text support.
 *
 * Since: 1.0
 */
typedef enum
{
    LRG_TEXT_DIRECTION_LTR,
    LRG_TEXT_DIRECTION_RTL,
    LRG_TEXT_DIRECTION_AUTO
} LrgTextDirection;

LRG_AVAILABLE_IN_ALL
GType lrg_text_direction_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_TEXT_DIRECTION (lrg_text_direction_get_type ())

/* ==========================================================================
 * Video Playback System (Phase 3)
 * ========================================================================== */

/**
 * LRG_VIDEO_ERROR:
 *
 * Error domain for video playback errors.
 *
 * Since: 1.0
 */
#define LRG_VIDEO_ERROR (lrg_video_error_quark ())

LRG_AVAILABLE_IN_ALL
GQuark lrg_video_error_quark (void);

/**
 * LrgVideoError:
 * @LRG_VIDEO_ERROR_NONE: No error
 * @LRG_VIDEO_ERROR_FAILED: Generic failure
 * @LRG_VIDEO_ERROR_NOT_FOUND: Video file not found
 * @LRG_VIDEO_ERROR_FORMAT: Unsupported format
 * @LRG_VIDEO_ERROR_CODEC: Codec not available
 * @LRG_VIDEO_ERROR_DECODE: Decode error
 * @LRG_VIDEO_ERROR_SEEK: Seek operation failed
 * @LRG_VIDEO_ERROR_AUDIO: Audio stream error
 *
 * Error codes for the video playback system.
 *
 * Since: 1.0
 */
typedef enum
{
    LRG_VIDEO_ERROR_NONE,
    LRG_VIDEO_ERROR_FAILED,
    LRG_VIDEO_ERROR_NOT_FOUND,
    LRG_VIDEO_ERROR_FORMAT,
    LRG_VIDEO_ERROR_CODEC,
    LRG_VIDEO_ERROR_DECODE,
    LRG_VIDEO_ERROR_SEEK,
    LRG_VIDEO_ERROR_AUDIO
} LrgVideoError;

LRG_AVAILABLE_IN_ALL
GType lrg_video_error_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_VIDEO_ERROR (lrg_video_error_get_type ())

/**
 * LrgVideoState:
 * @LRG_VIDEO_STATE_STOPPED: Not playing, position at 0
 * @LRG_VIDEO_STATE_LOADING: File is being opened
 * @LRG_VIDEO_STATE_PLAYING: Actively playing
 * @LRG_VIDEO_STATE_PAUSED: Paused at current position
 * @LRG_VIDEO_STATE_FINISHED: Reached end of video
 * @LRG_VIDEO_STATE_ERROR: Error occurred
 *
 * Video player states.
 *
 * Since: 1.0
 */
typedef enum
{
    LRG_VIDEO_STATE_STOPPED,
    LRG_VIDEO_STATE_LOADING,
    LRG_VIDEO_STATE_PLAYING,
    LRG_VIDEO_STATE_PAUSED,
    LRG_VIDEO_STATE_FINISHED,
    LRG_VIDEO_STATE_ERROR
} LrgVideoState;

LRG_AVAILABLE_IN_ALL
GType lrg_video_state_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_VIDEO_STATE (lrg_video_state_get_type ())

/**
 * LrgSubtitlePosition:
 * @LRG_SUBTITLE_POSITION_BOTTOM: Subtitles at bottom of video
 * @LRG_SUBTITLE_POSITION_TOP: Subtitles at top of video
 *
 * Subtitle positioning.
 *
 * Since: 1.0
 */
typedef enum
{
    LRG_SUBTITLE_POSITION_BOTTOM,
    LRG_SUBTITLE_POSITION_TOP
} LrgSubtitlePosition;

LRG_AVAILABLE_IN_ALL
GType lrg_subtitle_position_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_SUBTITLE_POSITION (lrg_subtitle_position_get_type ())

/* ==========================================================================
 * Tween Module (Phase 4)
 * ========================================================================== */

/**
 * LrgEasingType:
 * @LRG_EASING_LINEAR: Linear interpolation (no easing)
 * @LRG_EASING_EASE_IN_QUAD: Quadratic ease-in
 * @LRG_EASING_EASE_OUT_QUAD: Quadratic ease-out
 * @LRG_EASING_EASE_IN_OUT_QUAD: Quadratic ease-in-out
 * @LRG_EASING_EASE_IN_CUBIC: Cubic ease-in
 * @LRG_EASING_EASE_OUT_CUBIC: Cubic ease-out
 * @LRG_EASING_EASE_IN_OUT_CUBIC: Cubic ease-in-out
 * @LRG_EASING_EASE_IN_QUART: Quartic ease-in
 * @LRG_EASING_EASE_OUT_QUART: Quartic ease-out
 * @LRG_EASING_EASE_IN_OUT_QUART: Quartic ease-in-out
 * @LRG_EASING_EASE_IN_QUINT: Quintic ease-in
 * @LRG_EASING_EASE_OUT_QUINT: Quintic ease-out
 * @LRG_EASING_EASE_IN_OUT_QUINT: Quintic ease-in-out
 * @LRG_EASING_EASE_IN_SINE: Sinusoidal ease-in
 * @LRG_EASING_EASE_OUT_SINE: Sinusoidal ease-out
 * @LRG_EASING_EASE_IN_OUT_SINE: Sinusoidal ease-in-out
 * @LRG_EASING_EASE_IN_EXPO: Exponential ease-in
 * @LRG_EASING_EASE_OUT_EXPO: Exponential ease-out
 * @LRG_EASING_EASE_IN_OUT_EXPO: Exponential ease-in-out
 * @LRG_EASING_EASE_IN_CIRC: Circular ease-in
 * @LRG_EASING_EASE_OUT_CIRC: Circular ease-out
 * @LRG_EASING_EASE_IN_OUT_CIRC: Circular ease-in-out
 * @LRG_EASING_EASE_IN_BACK: Back ease-in (overshoots)
 * @LRG_EASING_EASE_OUT_BACK: Back ease-out (overshoots)
 * @LRG_EASING_EASE_IN_OUT_BACK: Back ease-in-out (overshoots)
 * @LRG_EASING_EASE_IN_ELASTIC: Elastic ease-in
 * @LRG_EASING_EASE_OUT_ELASTIC: Elastic ease-out
 * @LRG_EASING_EASE_IN_OUT_ELASTIC: Elastic ease-in-out
 * @LRG_EASING_EASE_IN_BOUNCE: Bounce ease-in
 * @LRG_EASING_EASE_OUT_BOUNCE: Bounce ease-out
 * @LRG_EASING_EASE_IN_OUT_BOUNCE: Bounce ease-in-out
 *
 * Easing function types for animation interpolation.
 *
 * Since: 1.0
 */
typedef enum
{
    LRG_EASING_LINEAR,
    LRG_EASING_EASE_IN_QUAD,
    LRG_EASING_EASE_OUT_QUAD,
    LRG_EASING_EASE_IN_OUT_QUAD,
    LRG_EASING_EASE_IN_CUBIC,
    LRG_EASING_EASE_OUT_CUBIC,
    LRG_EASING_EASE_IN_OUT_CUBIC,
    LRG_EASING_EASE_IN_QUART,
    LRG_EASING_EASE_OUT_QUART,
    LRG_EASING_EASE_IN_OUT_QUART,
    LRG_EASING_EASE_IN_QUINT,
    LRG_EASING_EASE_OUT_QUINT,
    LRG_EASING_EASE_IN_OUT_QUINT,
    LRG_EASING_EASE_IN_SINE,
    LRG_EASING_EASE_OUT_SINE,
    LRG_EASING_EASE_IN_OUT_SINE,
    LRG_EASING_EASE_IN_EXPO,
    LRG_EASING_EASE_OUT_EXPO,
    LRG_EASING_EASE_IN_OUT_EXPO,
    LRG_EASING_EASE_IN_CIRC,
    LRG_EASING_EASE_OUT_CIRC,
    LRG_EASING_EASE_IN_OUT_CIRC,
    LRG_EASING_EASE_IN_BACK,
    LRG_EASING_EASE_OUT_BACK,
    LRG_EASING_EASE_IN_OUT_BACK,
    LRG_EASING_EASE_IN_ELASTIC,
    LRG_EASING_EASE_OUT_ELASTIC,
    LRG_EASING_EASE_IN_OUT_ELASTIC,
    LRG_EASING_EASE_IN_BOUNCE,
    LRG_EASING_EASE_OUT_BOUNCE,
    LRG_EASING_EASE_IN_OUT_BOUNCE
} LrgEasingType;

LRG_AVAILABLE_IN_ALL
GType lrg_easing_type_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_EASING_TYPE (lrg_easing_type_get_type ())

/**
 * LrgTweenLoopMode:
 * @LRG_TWEEN_LOOP_RESTART: Jump back to start after completing
 * @LRG_TWEEN_LOOP_PING_PONG: Reverse direction at each end
 *
 * Loop behavior for tweens.
 *
 * Since: 1.0
 */
typedef enum
{
    LRG_TWEEN_LOOP_RESTART,
    LRG_TWEEN_LOOP_PING_PONG
} LrgTweenLoopMode;

LRG_AVAILABLE_IN_ALL
GType lrg_tween_loop_mode_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_TWEEN_LOOP_MODE (lrg_tween_loop_mode_get_type ())

/**
 * LrgTweenState:
 * @LRG_TWEEN_STATE_IDLE: Tween not started
 * @LRG_TWEEN_STATE_RUNNING: Tween is actively playing
 * @LRG_TWEEN_STATE_PAUSED: Tween is paused
 * @LRG_TWEEN_STATE_FINISHED: Tween has completed
 *
 * Current state of a tween.
 *
 * Since: 1.0
 */
typedef enum
{
    LRG_TWEEN_STATE_IDLE,
    LRG_TWEEN_STATE_RUNNING,
    LRG_TWEEN_STATE_PAUSED,
    LRG_TWEEN_STATE_FINISHED
} LrgTweenState;

LRG_AVAILABLE_IN_ALL
GType lrg_tween_state_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_TWEEN_STATE (lrg_tween_state_get_type ())

/* ==========================================================================
 * Scene Transition Enumerations (Phase 4)
 * ========================================================================== */

/**
 * LrgTransitionState:
 * @LRG_TRANSITION_STATE_IDLE: Not currently transitioning
 * @LRG_TRANSITION_STATE_OUT: Transitioning out from current scene
 * @LRG_TRANSITION_STATE_HOLD: Holding at midpoint (scene switch happens here)
 * @LRG_TRANSITION_STATE_IN: Transitioning in to new scene
 * @LRG_TRANSITION_STATE_COMPLETE: Transition has completed
 *
 * States for scene transitions.
 *
 * Since: 1.0
 */
typedef enum
{
    LRG_TRANSITION_STATE_IDLE,
    LRG_TRANSITION_STATE_OUT,
    LRG_TRANSITION_STATE_HOLD,
    LRG_TRANSITION_STATE_IN,
    LRG_TRANSITION_STATE_COMPLETE
} LrgTransitionState;

LRG_AVAILABLE_IN_ALL
GType lrg_transition_state_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_TRANSITION_STATE (lrg_transition_state_get_type ())

/**
 * LrgTransitionDirection:
 * @LRG_TRANSITION_DIRECTION_LEFT: Left direction
 * @LRG_TRANSITION_DIRECTION_RIGHT: Right direction
 * @LRG_TRANSITION_DIRECTION_UP: Up direction
 * @LRG_TRANSITION_DIRECTION_DOWN: Down direction
 *
 * Direction for directional transitions (wipe, slide).
 *
 * Since: 1.0
 */
typedef enum
{
    LRG_TRANSITION_DIRECTION_LEFT,
    LRG_TRANSITION_DIRECTION_RIGHT,
    LRG_TRANSITION_DIRECTION_UP,
    LRG_TRANSITION_DIRECTION_DOWN
} LrgTransitionDirection;

LRG_AVAILABLE_IN_ALL
GType lrg_transition_direction_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_TRANSITION_DIRECTION (lrg_transition_direction_get_type ())

/**
 * LrgSlideMode:
 * @LRG_SLIDE_MODE_PUSH: New scene pushes old scene
 * @LRG_SLIDE_MODE_COVER: New scene slides over old scene
 * @LRG_SLIDE_MODE_REVEAL: Old scene slides away revealing new scene
 *
 * Slide modes for slide transitions.
 *
 * Since: 1.0
 */
typedef enum
{
    LRG_SLIDE_MODE_PUSH,
    LRG_SLIDE_MODE_COVER,
    LRG_SLIDE_MODE_REVEAL
} LrgSlideMode;

LRG_AVAILABLE_IN_ALL
GType lrg_slide_mode_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_SLIDE_MODE (lrg_slide_mode_get_type ())

/**
 * LrgZoomDirection:
 * @LRG_ZOOM_DIRECTION_IN: Zoom in effect
 * @LRG_ZOOM_DIRECTION_OUT: Zoom out effect
 *
 * Zoom direction for zoom transitions.
 *
 * Since: 1.0
 */
typedef enum
{
    LRG_ZOOM_DIRECTION_IN,
    LRG_ZOOM_DIRECTION_OUT
} LrgZoomDirection;

LRG_AVAILABLE_IN_ALL
GType lrg_zoom_direction_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_ZOOM_DIRECTION (lrg_zoom_direction_get_type ())

/* ==========================================================================
 * 2D Trigger System Enumerations (Phase 4)
 * ========================================================================== */

/**
 * LrgTrigger2DShape:
 * @LRG_TRIGGER2D_SHAPE_RECTANGLE: Rectangular trigger zone
 * @LRG_TRIGGER2D_SHAPE_CIRCLE: Circular trigger zone
 * @LRG_TRIGGER2D_SHAPE_POLYGON: Arbitrary polygon trigger zone
 *
 * Shape types for 2D triggers.
 *
 * Since: 1.0
 */
typedef enum
{
    LRG_TRIGGER2D_SHAPE_RECTANGLE,
    LRG_TRIGGER2D_SHAPE_CIRCLE,
    LRG_TRIGGER2D_SHAPE_POLYGON
} LrgTrigger2DShape;

LRG_AVAILABLE_IN_ALL
GType lrg_trigger2d_shape_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_TRIGGER2D_SHAPE (lrg_trigger2d_shape_get_type ())

/**
 * LrgTrigger2DEventType:
 * @LRG_TRIGGER2D_EVENT_ENTER: Entity entered the trigger zone
 * @LRG_TRIGGER2D_EVENT_STAY: Entity remains inside the trigger zone
 * @LRG_TRIGGER2D_EVENT_EXIT: Entity exited the trigger zone
 *
 * Event types for 2D trigger interactions.
 *
 * Since: 1.0
 */
typedef enum
{
    LRG_TRIGGER2D_EVENT_ENTER,
    LRG_TRIGGER2D_EVENT_STAY,
    LRG_TRIGGER2D_EVENT_EXIT
} LrgTrigger2DEventType;

LRG_AVAILABLE_IN_ALL
GType lrg_trigger2d_event_type_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_TRIGGER2D_EVENT_TYPE (lrg_trigger2d_event_type_get_type ())

/* ==========================================================================
 * Texture Atlas / Sprite Sheet Enums
 * ========================================================================== */

/**
 * LrgSpriteSheetFormat:
 * @LRG_SPRITE_SHEET_FORMAT_GRID: Regular grid layout (columns x rows)
 * @LRG_SPRITE_SHEET_FORMAT_ASEPRITE: Aseprite JSON format
 * @LRG_SPRITE_SHEET_FORMAT_TEXTUREPACKER: TexturePacker JSON format
 * @LRG_SPRITE_SHEET_FORMAT_LIBREGNUM: Native Libregnum YAML format
 *
 * Supported sprite sheet data formats.
 *
 * Since: 1.0
 */
typedef enum
{
    LRG_SPRITE_SHEET_FORMAT_GRID,
    LRG_SPRITE_SHEET_FORMAT_ASEPRITE,
    LRG_SPRITE_SHEET_FORMAT_TEXTUREPACKER,
    LRG_SPRITE_SHEET_FORMAT_LIBREGNUM
} LrgSpriteSheetFormat;

LRG_AVAILABLE_IN_ALL
GType lrg_sprite_sheet_format_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_SPRITE_SHEET_FORMAT (lrg_sprite_sheet_format_get_type ())

/**
 * LrgAtlasPackMethod:
 * @LRG_ATLAS_PACK_METHOD_SHELF: Shelf/row-based packing
 * @LRG_ATLAS_PACK_METHOD_MAXRECTS: MaxRects algorithm
 * @LRG_ATLAS_PACK_METHOD_GUILLOTINE: Guillotine algorithm
 *
 * Packing algorithms for atlas generation.
 *
 * Since: 1.0
 */
typedef enum
{
    LRG_ATLAS_PACK_METHOD_SHELF,
    LRG_ATLAS_PACK_METHOD_MAXRECTS,
    LRG_ATLAS_PACK_METHOD_GUILLOTINE
} LrgAtlasPackMethod;

LRG_AVAILABLE_IN_ALL
GType lrg_atlas_pack_method_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_ATLAS_PACK_METHOD (lrg_atlas_pack_method_get_type ())

/**
 * LrgNineSliceMode:
 * @LRG_NINE_SLICE_MODE_STRETCH: Stretch center and edges
 * @LRG_NINE_SLICE_MODE_TILE: Tile center and edges
 * @LRG_NINE_SLICE_MODE_TILE_FIT: Tile and fit to size (clipping if needed)
 *
 * Rendering modes for nine-slice sprites.
 *
 * Since: 1.0
 */
typedef enum
{
    LRG_NINE_SLICE_MODE_STRETCH,
    LRG_NINE_SLICE_MODE_TILE,
    LRG_NINE_SLICE_MODE_TILE_FIT
} LrgNineSliceMode;

LRG_AVAILABLE_IN_ALL
GType lrg_nine_slice_mode_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_NINE_SLICE_MODE (lrg_nine_slice_mode_get_type ())

/* ==========================================================================
 * Tutorial System Enums (Phase 4)
 * ========================================================================== */

/**
 * LrgTutorialStepType:
 * @LRG_TUTORIAL_STEP_TEXT: Display text/dialog
 * @LRG_TUTORIAL_STEP_HIGHLIGHT: Highlight a UI element
 * @LRG_TUTORIAL_STEP_INPUT: Wait for specific input
 * @LRG_TUTORIAL_STEP_CONDITION: Wait for condition to be met
 * @LRG_TUTORIAL_STEP_DELAY: Wait for a time delay
 *
 * Types of tutorial steps.
 *
 * Since: 1.0
 */
typedef enum
{
    LRG_TUTORIAL_STEP_TEXT,
    LRG_TUTORIAL_STEP_HIGHLIGHT,
    LRG_TUTORIAL_STEP_INPUT,
    LRG_TUTORIAL_STEP_CONDITION,
    LRG_TUTORIAL_STEP_DELAY
} LrgTutorialStepType;

LRG_AVAILABLE_IN_ALL
GType lrg_tutorial_step_type_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_TUTORIAL_STEP_TYPE (lrg_tutorial_step_type_get_type ())

/**
 * LrgTutorialState:
 * @LRG_TUTORIAL_STATE_INACTIVE: Tutorial not started
 * @LRG_TUTORIAL_STATE_ACTIVE: Tutorial is running
 * @LRG_TUTORIAL_STATE_PAUSED: Tutorial is paused
 * @LRG_TUTORIAL_STATE_COMPLETED: Tutorial finished successfully
 * @LRG_TUTORIAL_STATE_SKIPPED: Tutorial was skipped by user
 *
 * State of a tutorial.
 *
 * Since: 1.0
 */
typedef enum
{
    LRG_TUTORIAL_STATE_INACTIVE,
    LRG_TUTORIAL_STATE_ACTIVE,
    LRG_TUTORIAL_STATE_PAUSED,
    LRG_TUTORIAL_STATE_COMPLETED,
    LRG_TUTORIAL_STATE_SKIPPED
} LrgTutorialState;

LRG_AVAILABLE_IN_ALL
GType lrg_tutorial_state_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_TUTORIAL_STATE (lrg_tutorial_state_get_type ())

/**
 * LrgHighlightStyle:
 * @LRG_HIGHLIGHT_STYLE_OUTLINE: Draw outline around target
 * @LRG_HIGHLIGHT_STYLE_GLOW: Glowing effect around target
 * @LRG_HIGHLIGHT_STYLE_DARKEN_OTHERS: Darken everything except target
 * @LRG_HIGHLIGHT_STYLE_SPOTLIGHT: Spotlight effect on target
 *
 * Visual styles for highlighting tutorial targets.
 *
 * Since: 1.0
 */
typedef enum
{
    LRG_HIGHLIGHT_STYLE_OUTLINE,
    LRG_HIGHLIGHT_STYLE_GLOW,
    LRG_HIGHLIGHT_STYLE_DARKEN_OTHERS,
    LRG_HIGHLIGHT_STYLE_SPOTLIGHT
} LrgHighlightStyle;

LRG_AVAILABLE_IN_ALL
GType lrg_highlight_style_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_HIGHLIGHT_STYLE (lrg_highlight_style_get_type ())

/**
 * LrgArrowDirection:
 * @LRG_ARROW_DIRECTION_UP: Arrow points up
 * @LRG_ARROW_DIRECTION_DOWN: Arrow points down
 * @LRG_ARROW_DIRECTION_LEFT: Arrow points left
 * @LRG_ARROW_DIRECTION_RIGHT: Arrow points right
 * @LRG_ARROW_DIRECTION_AUTO: Automatically determine best direction
 *
 * Direction for tooltip arrows.
 *
 * Since: 1.0
 */
typedef enum
{
    LRG_ARROW_DIRECTION_UP,
    LRG_ARROW_DIRECTION_DOWN,
    LRG_ARROW_DIRECTION_LEFT,
    LRG_ARROW_DIRECTION_RIGHT,
    LRG_ARROW_DIRECTION_AUTO
} LrgArrowDirection;

LRG_AVAILABLE_IN_ALL
GType lrg_arrow_direction_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_ARROW_DIRECTION (lrg_arrow_direction_get_type ())

/**
 * LrgInputDeviceType:
 * @LRG_INPUT_DEVICE_KEYBOARD: Keyboard input device
 * @LRG_INPUT_DEVICE_MOUSE: Mouse input device
 * @LRG_INPUT_DEVICE_GAMEPAD: Gamepad/controller input device
 * @LRG_INPUT_DEVICE_TOUCH: Touch input device
 *
 * Types of input devices for input prompt display.
 *
 * Since: 1.0
 */
typedef enum
{
    LRG_INPUT_DEVICE_KEYBOARD,
    LRG_INPUT_DEVICE_MOUSE,
    LRG_INPUT_DEVICE_GAMEPAD,
    LRG_INPUT_DEVICE_TOUCH
} LrgInputDeviceType;

LRG_AVAILABLE_IN_ALL
GType lrg_input_device_type_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_INPUT_DEVICE_TYPE (lrg_input_device_type_get_type ())

/**
 * LrgGamepadStyle:
 * @LRG_GAMEPAD_STYLE_XBOX: Xbox-style button labels (A, B, X, Y)
 * @LRG_GAMEPAD_STYLE_PLAYSTATION: PlayStation-style labels (Cross, Circle, Square, Triangle)
 * @LRG_GAMEPAD_STYLE_NINTENDO: Nintendo-style labels (A, B, X, Y - different layout)
 * @LRG_GAMEPAD_STYLE_GENERIC: Generic gamepad labels (1, 2, 3, 4)
 *
 * Gamepad button label styles for input prompts.
 *
 * Since: 1.0
 */
typedef enum
{
    LRG_GAMEPAD_STYLE_XBOX,
    LRG_GAMEPAD_STYLE_PLAYSTATION,
    LRG_GAMEPAD_STYLE_NINTENDO,
    LRG_GAMEPAD_STYLE_GENERIC
} LrgGamepadStyle;

LRG_AVAILABLE_IN_ALL
GType lrg_gamepad_style_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_GAMEPAD_STYLE (lrg_gamepad_style_get_type ())

/*
 * Weather Module Enums
 */

/**
 * LrgFogType:
 * @LRG_FOG_TYPE_UNIFORM: Uniform fog density
 * @LRG_FOG_TYPE_LINEAR: Linear fog based on distance
 * @LRG_FOG_TYPE_EXPONENTIAL: Exponential fog falloff
 * @LRG_FOG_TYPE_HEIGHT: Height-based fog
 *
 * Types of fog rendering.
 *
 * Since: 1.0
 */
typedef enum
{
    LRG_FOG_TYPE_UNIFORM,
    LRG_FOG_TYPE_LINEAR,
    LRG_FOG_TYPE_EXPONENTIAL,
    LRG_FOG_TYPE_HEIGHT
} LrgFogType;

LRG_AVAILABLE_IN_ALL
GType lrg_fog_type_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_FOG_TYPE (lrg_fog_type_get_type ())

/**
 * LrgWeatherSpace:
 * @LRG_WEATHER_SPACE_SCREEN: 2D: particles live in a screen-space
 *   area, units are pixels, lrg_weather_effect_render() draws them
 * @LRG_WEATHER_SPACE_WORLD: 3D: particles live in world units in a
 *   volume around the camera, lrg_weather_effect_render_world() draws
 *   them inside 3D mode
 *
 * Where a weather effect simulates and draws its particles.
 */
typedef enum
{
    LRG_WEATHER_SPACE_SCREEN,
    LRG_WEATHER_SPACE_WORLD
} LrgWeatherSpace;

LRG_AVAILABLE_IN_ALL
GType lrg_weather_space_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_WEATHER_SPACE (lrg_weather_space_get_type ())

/*
 * Lighting Module Enums
 */

/**
 * LrgLightFalloff:
 * @LRG_LIGHT_FALLOFF_NONE: No falloff (constant intensity)
 * @LRG_LIGHT_FALLOFF_LINEAR: Linear falloff with distance
 * @LRG_LIGHT_FALLOFF_QUADRATIC: Quadratic (realistic) falloff
 *
 * Light intensity falloff types.
 *
 * Since: 1.0
 */
typedef enum
{
    LRG_LIGHT_FALLOFF_NONE,
    LRG_LIGHT_FALLOFF_LINEAR,
    LRG_LIGHT_FALLOFF_QUADRATIC
} LrgLightFalloff;

LRG_AVAILABLE_IN_ALL
GType lrg_light_falloff_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_LIGHT_FALLOFF (lrg_light_falloff_get_type ())

/**
 * LrgLightBlendMode:
 * @LRG_LIGHT_BLEND_MULTIPLY: Multiply with scene color
 * @LRG_LIGHT_BLEND_ADDITIVE: Add to scene color
 * @LRG_LIGHT_BLEND_SOFT: Soft light blending
 *
 * Light blending modes.
 *
 * Since: 1.0
 */
typedef enum
{
    LRG_LIGHT_BLEND_MULTIPLY,
    LRG_LIGHT_BLEND_ADDITIVE,
    LRG_LIGHT_BLEND_SOFT
} LrgLightBlendMode;

LRG_AVAILABLE_IN_ALL
GType lrg_light_blend_mode_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_LIGHT_BLEND_MODE (lrg_light_blend_mode_get_type ())

/**
 * LrgShadowMethod:
 * @LRG_SHADOW_METHOD_RAY_CAST: Ray-casting shadows (CPU)
 * @LRG_SHADOW_METHOD_GEOMETRY: Shadow volume geometry (GPU)
 *
 * Shadow calculation methods.
 *
 * Since: 1.0
 */
typedef enum
{
    LRG_SHADOW_METHOD_RAY_CAST,
    LRG_SHADOW_METHOD_GEOMETRY
} LrgShadowMethod;

LRG_AVAILABLE_IN_ALL
GType lrg_shadow_method_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_SHADOW_METHOD (lrg_shadow_method_get_type ())

/* ==========================================================================
 * Analytics Module (Phase 5)
 * ========================================================================== */

/**
 * LRG_ANALYTICS_ERROR:
 *
 * Error domain for analytics errors.
 *
 * Since: 1.0
 */
#define LRG_ANALYTICS_ERROR (lrg_analytics_error_quark ())

LRG_AVAILABLE_IN_ALL
GQuark lrg_analytics_error_quark (void);

/**
 * LrgAnalyticsError:
 * @LRG_ANALYTICS_ERROR_FAILED: Generic failure
 * @LRG_ANALYTICS_ERROR_NETWORK: Network error (connection failed, timeout)
 * @LRG_ANALYTICS_ERROR_CONSENT: Consent not granted
 * @LRG_ANALYTICS_ERROR_DISABLED: Analytics disabled
 * @LRG_ANALYTICS_ERROR_BACKEND: Backend error
 * @LRG_ANALYTICS_ERROR_SERIALIZE: Serialization error
 *
 * Error codes for the analytics system.
 *
 * Since: 1.0
 */
typedef enum
{
    LRG_ANALYTICS_ERROR_FAILED,
    LRG_ANALYTICS_ERROR_NETWORK,
    LRG_ANALYTICS_ERROR_CONSENT,
    LRG_ANALYTICS_ERROR_DISABLED,
    LRG_ANALYTICS_ERROR_BACKEND,
    LRG_ANALYTICS_ERROR_SERIALIZE
} LrgAnalyticsError;

LRG_AVAILABLE_IN_ALL
GType lrg_analytics_error_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_ANALYTICS_ERROR (lrg_analytics_error_get_type ())

/**
 * LrgAnalyticsFormat:
 * @LRG_ANALYTICS_FORMAT_JSON: JSON payload format
 * @LRG_ANALYTICS_FORMAT_YAML: YAML payload format
 *
 * Payload formats for analytics events.
 *
 * Since: 1.0
 */
typedef enum
{
    LRG_ANALYTICS_FORMAT_JSON,
    LRG_ANALYTICS_FORMAT_YAML
} LrgAnalyticsFormat;

LRG_AVAILABLE_IN_ALL
GType lrg_analytics_format_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_ANALYTICS_FORMAT (lrg_analytics_format_get_type ())

/* ==========================================================================
 * Achievement Module (Phase 5)
 * ========================================================================== */

/**
 * LRG_ACHIEVEMENT_ERROR:
 *
 * Error domain for achievement errors.
 *
 * Since: 1.0
 */
#define LRG_ACHIEVEMENT_ERROR (lrg_achievement_error_quark ())

LRG_AVAILABLE_IN_ALL
GQuark lrg_achievement_error_quark (void);

/**
 * LrgAchievementError:
 * @LRG_ACHIEVEMENT_ERROR_FAILED: Generic failure
 * @LRG_ACHIEVEMENT_ERROR_NOT_FOUND: Achievement not found
 * @LRG_ACHIEVEMENT_ERROR_ALREADY_UNLOCKED: Achievement already unlocked
 * @LRG_ACHIEVEMENT_ERROR_SAVE: Save operation failed
 * @LRG_ACHIEVEMENT_ERROR_LOAD: Load operation failed
 *
 * Error codes for the achievement system.
 *
 * Since: 1.0
 */
typedef enum
{
    LRG_ACHIEVEMENT_ERROR_FAILED,
    LRG_ACHIEVEMENT_ERROR_NOT_FOUND,
    LRG_ACHIEVEMENT_ERROR_ALREADY_UNLOCKED,
    LRG_ACHIEVEMENT_ERROR_SAVE,
    LRG_ACHIEVEMENT_ERROR_LOAD
} LrgAchievementError;

LRG_AVAILABLE_IN_ALL
GType lrg_achievement_error_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_ACHIEVEMENT_ERROR (lrg_achievement_error_get_type ())

/**
 * LrgNotificationPosition:
 * @LRG_NOTIFICATION_POSITION_TOP_LEFT: Top-left corner
 * @LRG_NOTIFICATION_POSITION_TOP_CENTER: Top center
 * @LRG_NOTIFICATION_POSITION_TOP_RIGHT: Top-right corner
 * @LRG_NOTIFICATION_POSITION_BOTTOM_LEFT: Bottom-left corner
 * @LRG_NOTIFICATION_POSITION_BOTTOM_CENTER: Bottom center
 * @LRG_NOTIFICATION_POSITION_BOTTOM_RIGHT: Bottom-right corner
 *
 * Screen position for notifications.
 *
 * Since: 1.0
 */
typedef enum
{
    LRG_NOTIFICATION_POSITION_TOP_LEFT,
    LRG_NOTIFICATION_POSITION_TOP_CENTER,
    LRG_NOTIFICATION_POSITION_TOP_RIGHT,
    LRG_NOTIFICATION_POSITION_BOTTOM_LEFT,
    LRG_NOTIFICATION_POSITION_BOTTOM_CENTER,
    LRG_NOTIFICATION_POSITION_BOTTOM_RIGHT
} LrgNotificationPosition;

LRG_AVAILABLE_IN_ALL
GType lrg_notification_position_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_NOTIFICATION_POSITION (lrg_notification_position_get_type ())

/* ==========================================================================
 * Photo Mode Module (Phase 5)
 * ========================================================================== */

/**
 * LRG_PHOTO_MODE_ERROR:
 *
 * Error domain for photo mode errors.
 *
 * Since: 1.0
 */
#define LRG_PHOTO_MODE_ERROR (lrg_photo_mode_error_quark ())

LRG_AVAILABLE_IN_ALL
GQuark lrg_photo_mode_error_quark (void);

/**
 * LrgPhotoModeError:
 * @LRG_PHOTO_MODE_ERROR_FAILED: Generic failure
 * @LRG_PHOTO_MODE_ERROR_CAPTURE: Screenshot capture failed
 * @LRG_PHOTO_MODE_ERROR_SAVE: Screenshot save failed
 * @LRG_PHOTO_MODE_ERROR_INVALID_FORMAT: Invalid image format
 * @LRG_PHOTO_MODE_ERROR_ALREADY_ACTIVE: Photo mode already active
 * @LRG_PHOTO_MODE_ERROR_NOT_ACTIVE: Photo mode is not active
 * @LRG_PHOTO_MODE_ERROR_BUSY: A capture is already in progress
 * @LRG_PHOTO_MODE_ERROR_INVALID_ARGUMENT: An argument was out of range
 *
 * Error codes for the photo mode system.
 *
 * Since: 1.0
 */
typedef enum
{
    LRG_PHOTO_MODE_ERROR_FAILED,
    LRG_PHOTO_MODE_ERROR_CAPTURE,
    LRG_PHOTO_MODE_ERROR_SAVE,
    LRG_PHOTO_MODE_ERROR_INVALID_FORMAT,
    LRG_PHOTO_MODE_ERROR_ALREADY_ACTIVE,
    LRG_PHOTO_MODE_ERROR_NOT_ACTIVE,
    LRG_PHOTO_MODE_ERROR_BUSY,
    LRG_PHOTO_MODE_ERROR_INVALID_ARGUMENT
} LrgPhotoModeError;

LRG_AVAILABLE_IN_ALL
GType lrg_photo_mode_error_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_PHOTO_MODE_ERROR (lrg_photo_mode_error_get_type ())

/**
 * LrgScreenshotFormat:
 * @LRG_SCREENSHOT_FORMAT_PNG: Save as PNG (lossless)
 * @LRG_SCREENSHOT_FORMAT_JPG: Save as JPG (lossy)
 *
 * Image format for screenshots.
 *
 * Since: 1.0
 */
typedef enum
{
    LRG_SCREENSHOT_FORMAT_PNG,
    LRG_SCREENSHOT_FORMAT_JPG
} LrgScreenshotFormat;

LRG_AVAILABLE_IN_ALL
GType lrg_screenshot_format_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_SCREENSHOT_FORMAT (lrg_screenshot_format_get_type ())

/**
 * LrgPhotoCameraMode:
 * @LRG_PHOTO_CAMERA_MODE_FREE: Free fly camera (move and look anywhere)
 * @LRG_PHOTO_CAMERA_MODE_ORBIT: Orbit camera around a subject point
 *
 * How the photo camera moves.
 *
 * Since: 1.0
 */
typedef enum
{
    LRG_PHOTO_CAMERA_MODE_FREE,
    LRG_PHOTO_CAMERA_MODE_ORBIT
} LrgPhotoCameraMode;

LRG_AVAILABLE_IN_ALL
GType lrg_photo_camera_mode_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_PHOTO_CAMERA_MODE (lrg_photo_camera_mode_get_type ())

/**
 * LrgPhotoPreset:
 * @LRG_PHOTO_PRESET_NONE: No colour grading
 * @LRG_PHOTO_PRESET_VIVID: Saturated, punchy colours
 * @LRG_PHOTO_PRESET_NOIR: Black and white with high contrast
 * @LRG_PHOTO_PRESET_SEPIA: Warm brown monochrome
 * @LRG_PHOTO_PRESET_FADED: Lifted blacks, low contrast, muted
 * @LRG_PHOTO_PRESET_WARM: Golden hour warmth
 * @LRG_PHOTO_PRESET_COOL: Cold blue cast
 * @LRG_PHOTO_PRESET_DRAMATIC: Dark, contrasty and desaturated
 *
 * Colour grading presets of #LrgPhotoLook.
 *
 * Since: 1.0
 */
typedef enum
{
    LRG_PHOTO_PRESET_NONE,
    LRG_PHOTO_PRESET_VIVID,
    LRG_PHOTO_PRESET_NOIR,
    LRG_PHOTO_PRESET_SEPIA,
    LRG_PHOTO_PRESET_FADED,
    LRG_PHOTO_PRESET_WARM,
    LRG_PHOTO_PRESET_COOL,
    LRG_PHOTO_PRESET_DRAMATIC
} LrgPhotoPreset;

/**
 * LRG_PHOTO_PRESET_COUNT:
 *
 * The number of #LrgPhotoPreset values.
 *
 * Since: 1.0
 */
#define LRG_PHOTO_PRESET_COUNT (8)

LRG_AVAILABLE_IN_ALL
GType lrg_photo_preset_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_PHOTO_PRESET (lrg_photo_preset_get_type ())

/**
 * LrgPhotoFrame:
 * @LRG_PHOTO_FRAME_NONE: No frame
 * @LRG_PHOTO_FRAME_THIN: A thin border all round
 * @LRG_PHOTO_FRAME_WIDE: A wide border all round
 * @LRG_PHOTO_FRAME_POLAROID: Wide border with a thicker bottom edge
 * @LRG_PHOTO_FRAME_CINEMA: Letterbox bars to a 2.39:1 picture
 *
 * Frame overlays baked into a captured photo.
 *
 * Since: 1.0
 */
typedef enum
{
    LRG_PHOTO_FRAME_NONE,
    LRG_PHOTO_FRAME_THIN,
    LRG_PHOTO_FRAME_WIDE,
    LRG_PHOTO_FRAME_POLAROID,
    LRG_PHOTO_FRAME_CINEMA
} LrgPhotoFrame;

LRG_AVAILABLE_IN_ALL
GType lrg_photo_frame_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_PHOTO_FRAME (lrg_photo_frame_get_type ())

/**
 * LrgPhotoGrid:
 * @LRG_PHOTO_GRID_NONE: No composition grid
 * @LRG_PHOTO_GRID_THIRDS: Rule of thirds
 * @LRG_PHOTO_GRID_GOLDEN: Golden ratio (phi) grid
 * @LRG_PHOTO_GRID_CENTER: Centre cross
 * @LRG_PHOTO_GRID_DIAGONALS: Both diagonals and the centre
 *
 * Composition guides drawn over the preview (never baked into a photo).
 *
 * Since: 1.0
 */
typedef enum
{
    LRG_PHOTO_GRID_NONE,
    LRG_PHOTO_GRID_THIRDS,
    LRG_PHOTO_GRID_GOLDEN,
    LRG_PHOTO_GRID_CENTER,
    LRG_PHOTO_GRID_DIAGONALS
} LrgPhotoGrid;

LRG_AVAILABLE_IN_ALL
GType lrg_photo_grid_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_PHOTO_GRID (lrg_photo_grid_get_type ())

/* ==========================================================================
 * Steam Workshop Module (Phase 5)
 * ========================================================================== */

/**
 * LRG_WORKSHOP_ERROR:
 *
 * Error domain for Workshop errors.
 *
 * Since: 1.0
 */
#define LRG_WORKSHOP_ERROR (lrg_workshop_error_quark ())

LRG_AVAILABLE_IN_ALL
GQuark lrg_workshop_error_quark (void);

/**
 * LrgWorkshopError:
 * @LRG_WORKSHOP_ERROR_FAILED: Generic failure
 * @LRG_WORKSHOP_ERROR_NOT_AVAILABLE: Workshop not available
 * @LRG_WORKSHOP_ERROR_QUERY: Query failed
 * @LRG_WORKSHOP_ERROR_SUBSCRIBE: Subscription failed
 * @LRG_WORKSHOP_ERROR_DOWNLOAD: Download failed
 * @LRG_WORKSHOP_ERROR_UPDATE: Update failed
 * @LRG_WORKSHOP_ERROR_CREATE: Item creation failed
 * @LRG_WORKSHOP_ERROR_DELETE: Item deletion failed
 * @LRG_WORKSHOP_ERROR_BUSY: Operation already in progress
 *
 * Error codes for the Workshop system.
 *
 * Since: 1.0
 */
typedef enum
{
    LRG_WORKSHOP_ERROR_FAILED,
    LRG_WORKSHOP_ERROR_NOT_AVAILABLE,
    LRG_WORKSHOP_ERROR_QUERY,
    LRG_WORKSHOP_ERROR_SUBSCRIBE,
    LRG_WORKSHOP_ERROR_DOWNLOAD,
    LRG_WORKSHOP_ERROR_UPDATE,
    LRG_WORKSHOP_ERROR_CREATE,
    LRG_WORKSHOP_ERROR_DELETE,
    LRG_WORKSHOP_ERROR_BUSY
} LrgWorkshopError;

LRG_AVAILABLE_IN_ALL
GType lrg_workshop_error_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_WORKSHOP_ERROR (lrg_workshop_error_get_type ())

/* ============================================================================
 * Demo Module Enums
 * ========================================================================== */

/**
 * LrgDemoEndReason:
 * @LRG_DEMO_END_REASON_TIME_LIMIT: Demo time limit reached
 * @LRG_DEMO_END_REASON_CONTENT_COMPLETE: Demo content completed
 * @LRG_DEMO_END_REASON_MANUAL: User manually ended demo
 * @LRG_DEMO_END_REASON_UPGRADED: User upgraded to full version
 *
 * Reasons why a demo session ended.
 *
 * Since: 1.0
 */
typedef enum
{
    LRG_DEMO_END_REASON_TIME_LIMIT,
    LRG_DEMO_END_REASON_CONTENT_COMPLETE,
    LRG_DEMO_END_REASON_MANUAL,
    LRG_DEMO_END_REASON_UPGRADED
} LrgDemoEndReason;

LRG_AVAILABLE_IN_ALL
GType lrg_demo_end_reason_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_DEMO_END_REASON (lrg_demo_end_reason_get_type ())

/**
 * LrgDemoError:
 * @LRG_DEMO_ERROR_FAILED: Generic demo error
 * @LRG_DEMO_ERROR_CONTENT_GATED: Content is gated in demo mode
 * @LRG_DEMO_ERROR_TIME_EXPIRED: Demo time has expired
 * @LRG_DEMO_ERROR_SAVE_LOCKED: Demo saves cannot be used in full version
 *
 * Error codes for the Demo system.
 *
 * Since: 1.0
 */
typedef enum
{
    LRG_DEMO_ERROR_FAILED,
    LRG_DEMO_ERROR_CONTENT_GATED,
    LRG_DEMO_ERROR_TIME_EXPIRED,
    LRG_DEMO_ERROR_SAVE_LOCKED
} LrgDemoError;

LRG_AVAILABLE_IN_ALL
GType lrg_demo_error_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_DEMO_ERROR (lrg_demo_error_get_type ())

LRG_AVAILABLE_IN_ALL
GQuark lrg_demo_error_quark (void);
#define LRG_DEMO_ERROR (lrg_demo_error_quark ())

/* ============================================================================
 * VR Module Enums
 * ========================================================================== */

/**
 * LrgVREye:
 * @LRG_VR_EYE_LEFT: Left eye
 * @LRG_VR_EYE_RIGHT: Right eye
 *
 * VR eye identifiers for stereo rendering.
 *
 * Since: 1.0
 */
typedef enum
{
    LRG_VR_EYE_LEFT,
    LRG_VR_EYE_RIGHT
} LrgVREye;

LRG_AVAILABLE_IN_ALL
GType lrg_vr_eye_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_VR_EYE (lrg_vr_eye_get_type ())

/**
 * LrgVRHand:
 * @LRG_VR_HAND_LEFT: Left hand controller
 * @LRG_VR_HAND_RIGHT: Right hand controller
 *
 * VR hand identifiers for motion controllers.
 *
 * Since: 1.0
 */
typedef enum
{
    LRG_VR_HAND_LEFT,
    LRG_VR_HAND_RIGHT
} LrgVRHand;

LRG_AVAILABLE_IN_ALL
GType lrg_vr_hand_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_VR_HAND (lrg_vr_hand_get_type ())

/**
 * LrgVRControllerButton:
 * @LRG_VR_CONTROLLER_BUTTON_SYSTEM: System/dashboard button
 * @LRG_VR_CONTROLLER_BUTTON_MENU: Menu button
 * @LRG_VR_CONTROLLER_BUTTON_GRIP: Grip button
 * @LRG_VR_CONTROLLER_BUTTON_TRIGGER: Trigger button
 * @LRG_VR_CONTROLLER_BUTTON_TOUCHPAD: Touchpad click
 * @LRG_VR_CONTROLLER_BUTTON_THUMBSTICK: Thumbstick click
 * @LRG_VR_CONTROLLER_BUTTON_A: A button (where present)
 * @LRG_VR_CONTROLLER_BUTTON_B: B button (where present)
 * @LRG_VR_CONTROLLER_BUTTON_X: X button, where a controller has X as well
 *   as A (the Steam Frame's right controller); Touch-style controllers
 *   report their X and Y as A and B of the left hand
 * @LRG_VR_CONTROLLER_BUTTON_Y: Y button, as X
 * @LRG_VR_CONTROLLER_BUTTON_BUMPER: Bumper (shoulder button)
 * @LRG_VR_CONTROLLER_BUTTON_DPAD_UP: D-pad up
 * @LRG_VR_CONTROLLER_BUTTON_DPAD_DOWN: D-pad down
 * @LRG_VR_CONTROLLER_BUTTON_DPAD_LEFT: D-pad left
 * @LRG_VR_CONTROLLER_BUTTON_DPAD_RIGHT: D-pad right
 * @LRG_VR_CONTROLLER_BUTTON_VIEW: View button
 *
 * VR controller button flags.
 *
 * Since: 1.0
 */
typedef enum
{
    LRG_VR_CONTROLLER_BUTTON_SYSTEM     = (1 << 0),
    LRG_VR_CONTROLLER_BUTTON_MENU       = (1 << 1),
    LRG_VR_CONTROLLER_BUTTON_GRIP       = (1 << 2),
    LRG_VR_CONTROLLER_BUTTON_TRIGGER    = (1 << 3),
    LRG_VR_CONTROLLER_BUTTON_TOUCHPAD   = (1 << 4),
    LRG_VR_CONTROLLER_BUTTON_THUMBSTICK = (1 << 5),
    LRG_VR_CONTROLLER_BUTTON_A          = (1 << 6),
    LRG_VR_CONTROLLER_BUTTON_B          = (1 << 7),
    LRG_VR_CONTROLLER_BUTTON_X          = (1 << 8),
    LRG_VR_CONTROLLER_BUTTON_Y          = (1 << 9),
    LRG_VR_CONTROLLER_BUTTON_BUMPER     = (1 << 10),
    LRG_VR_CONTROLLER_BUTTON_DPAD_UP    = (1 << 11),
    LRG_VR_CONTROLLER_BUTTON_DPAD_DOWN  = (1 << 12),
    LRG_VR_CONTROLLER_BUTTON_DPAD_LEFT  = (1 << 13),
    LRG_VR_CONTROLLER_BUTTON_DPAD_RIGHT = (1 << 14),
    LRG_VR_CONTROLLER_BUTTON_VIEW       = (1 << 15)
} LrgVRControllerButton;

LRG_AVAILABLE_IN_ALL
GType lrg_vr_controller_button_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_VR_CONTROLLER_BUTTON (lrg_vr_controller_button_get_type ())

/**
 * LrgVRTurnMode:
 * @LRG_VR_TURN_MODE_SMOOTH: Smooth turning
 * @LRG_VR_TURN_MODE_SNAP: Snap turning (comfort)
 *
 * VR turning modes for comfort.
 *
 * Since: 1.0
 */
typedef enum
{
    LRG_VR_TURN_MODE_SMOOTH,
    LRG_VR_TURN_MODE_SNAP
} LrgVRTurnMode;

LRG_AVAILABLE_IN_ALL
GType lrg_vr_turn_mode_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_VR_TURN_MODE (lrg_vr_turn_mode_get_type ())

/**
 * LrgVRLocomotionMode:
 * @LRG_VR_LOCOMOTION_SMOOTH: Smooth locomotion
 * @LRG_VR_LOCOMOTION_TELEPORT: Teleport locomotion (comfort)
 *
 * VR locomotion modes for comfort.
 *
 * Since: 1.0
 */
typedef enum
{
    LRG_VR_LOCOMOTION_SMOOTH,
    LRG_VR_LOCOMOTION_TELEPORT
} LrgVRLocomotionMode;

LRG_AVAILABLE_IN_ALL
GType lrg_vr_locomotion_mode_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_VR_LOCOMOTION_MODE (lrg_vr_locomotion_mode_get_type ())

/**
 * LrgVRError:
 * @LRG_VR_ERROR_FAILED: Generic VR error
 * @LRG_VR_ERROR_NOT_AVAILABLE: VR runtime not available
 * @LRG_VR_ERROR_HMD_NOT_FOUND: HMD not detected
 * @LRG_VR_ERROR_COMPOSITOR: Compositor error
 * @LRG_VR_ERROR_TRACKING: Tracking error
 *
 * Error codes for the VR system.
 *
 * Since: 1.0
 */
typedef enum
{
    LRG_VR_ERROR_FAILED,
    LRG_VR_ERROR_NOT_AVAILABLE,
    LRG_VR_ERROR_HMD_NOT_FOUND,
    LRG_VR_ERROR_COMPOSITOR,
    LRG_VR_ERROR_TRACKING
} LrgVRError;

LRG_AVAILABLE_IN_ALL
GType lrg_vr_error_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_VR_ERROR (lrg_vr_error_get_type ())

LRG_AVAILABLE_IN_ALL
GQuark lrg_vr_error_quark (void);
#define LRG_VR_ERROR (lrg_vr_error_quark ())

/* ==========================================================================
 * Deckbuilder Module
 * ========================================================================== */

/**
 * LRG_DECKBUILDER_ERROR:
 *
 * Error domain for deckbuilder errors.
 */
#define LRG_DECKBUILDER_ERROR (lrg_deckbuilder_error_quark ())

LRG_AVAILABLE_IN_ALL
GQuark lrg_deckbuilder_error_quark (void);

/**
 * LrgDeckbuilderError:
 * @LRG_DECKBUILDER_ERROR_FAILED: Generic failure
 * @LRG_DECKBUILDER_ERROR_INSUFFICIENT_ENERGY: Not enough energy to play card
 * @LRG_DECKBUILDER_ERROR_CARD_UNPLAYABLE: Card cannot be played (condition not met)
 * @LRG_DECKBUILDER_ERROR_INVALID_TARGET: Invalid target for card effect
 * @LRG_DECKBUILDER_ERROR_COMBAT_NOT_ACTIVE: Combat not in active phase
 * @LRG_DECKBUILDER_ERROR_DECK_EMPTY: No cards in deck
 * @LRG_DECKBUILDER_ERROR_HAND_FULL: Hand is at maximum capacity
 * @LRG_DECKBUILDER_ERROR_INVALID_ZONE: Invalid card zone operation
 * @LRG_DECKBUILDER_ERROR_DECK_TOO_SMALL: Deck has fewer cards than minimum
 * @LRG_DECKBUILDER_ERROR_DECK_TOO_LARGE: Deck has more cards than maximum
 * @LRG_DECKBUILDER_ERROR_CARD_NOT_ALLOWED: Card type not allowed in deck
 * @LRG_DECKBUILDER_ERROR_CARD_BANNED: Card is banned from deck
 * @LRG_DECKBUILDER_ERROR_CARD_LIMIT_EXCEEDED: Too many copies of card
 * @LRG_DECKBUILDER_ERROR_EXECUTOR_NOT_FOUND: Effect executor not registered
 *
 * Error codes for the deckbuilder system.
 *
 * Since: 1.0
 */
typedef enum
{
    LRG_DECKBUILDER_ERROR_FAILED,
    LRG_DECKBUILDER_ERROR_INSUFFICIENT_ENERGY,
    LRG_DECKBUILDER_ERROR_CARD_UNPLAYABLE,
    LRG_DECKBUILDER_ERROR_INVALID_TARGET,
    LRG_DECKBUILDER_ERROR_COMBAT_NOT_ACTIVE,
    LRG_DECKBUILDER_ERROR_DECK_EMPTY,
    LRG_DECKBUILDER_ERROR_HAND_FULL,
    LRG_DECKBUILDER_ERROR_INVALID_ZONE,
    LRG_DECKBUILDER_ERROR_DECK_TOO_SMALL,
    LRG_DECKBUILDER_ERROR_DECK_TOO_LARGE,
    LRG_DECKBUILDER_ERROR_CARD_NOT_ALLOWED,
    LRG_DECKBUILDER_ERROR_CARD_BANNED,
    LRG_DECKBUILDER_ERROR_CARD_LIMIT_EXCEEDED,
    LRG_DECKBUILDER_ERROR_EXECUTOR_NOT_FOUND
} LrgDeckbuilderError;

LRG_AVAILABLE_IN_ALL
GType lrg_deckbuilder_error_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_DECKBUILDER_ERROR (lrg_deckbuilder_error_get_type ())

/**
 * LrgCardType:
 * @LRG_CARD_TYPE_ATTACK: Attack card - deals damage
 * @LRG_CARD_TYPE_SKILL: Skill card - provides utility/defense
 * @LRG_CARD_TYPE_POWER: Power card - persistent effect for combat
 * @LRG_CARD_TYPE_STATUS: Status card - negative card added to deck
 * @LRG_CARD_TYPE_CURSE: Curse card - permanent negative card
 *
 * The type of a card, determining its behavior and visual style.
 *
 * Since: 1.0
 */
typedef enum
{
    LRG_CARD_TYPE_ATTACK,
    LRG_CARD_TYPE_SKILL,
    LRG_CARD_TYPE_POWER,
    LRG_CARD_TYPE_STATUS,
    LRG_CARD_TYPE_CURSE
} LrgCardType;

LRG_AVAILABLE_IN_ALL
GType lrg_card_type_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_CARD_TYPE (lrg_card_type_get_type ())

/**
 * LrgCardRarity:
 * @LRG_CARD_RARITY_STARTER: Starter deck card
 * @LRG_CARD_RARITY_COMMON: Common card (higher drop rate)
 * @LRG_CARD_RARITY_UNCOMMON: Uncommon card (medium drop rate)
 * @LRG_CARD_RARITY_RARE: Rare card (low drop rate)
 * @LRG_CARD_RARITY_SPECIAL: Special card (not in normal pools)
 *
 * The rarity of a card, affecting drop rates and visual styling.
 *
 * Since: 1.0
 */
typedef enum
{
    LRG_CARD_RARITY_STARTER,
    LRG_CARD_RARITY_COMMON,
    LRG_CARD_RARITY_UNCOMMON,
    LRG_CARD_RARITY_RARE,
    LRG_CARD_RARITY_SPECIAL
} LrgCardRarity;

LRG_AVAILABLE_IN_ALL
GType lrg_card_rarity_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_CARD_RARITY (lrg_card_rarity_get_type ())

/**
 * LrgCardTargetType:
 * @LRG_CARD_TARGET_NONE: No target required
 * @LRG_CARD_TARGET_SELF: Targets self (player)
 * @LRG_CARD_TARGET_SINGLE_ENEMY: Requires selecting one enemy
 * @LRG_CARD_TARGET_ALL_ENEMIES: Affects all enemies
 * @LRG_CARD_TARGET_RANDOM_ENEMY: Affects a random enemy
 *
 * Target type for card effects.
 *
 * Since: 1.0
 */
typedef enum
{
    LRG_CARD_TARGET_NONE,
    LRG_CARD_TARGET_SELF,
    LRG_CARD_TARGET_SINGLE_ENEMY,
    LRG_CARD_TARGET_ALL_ENEMIES,
    LRG_CARD_TARGET_RANDOM_ENEMY
} LrgCardTargetType;

LRG_AVAILABLE_IN_ALL
GType lrg_card_target_type_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_CARD_TARGET_TYPE (lrg_card_target_type_get_type ())

/**
 * LrgPilePosition:
 * @LRG_PILE_POSITION_TOP: Top of the pile (drawn first)
 * @LRG_PILE_POSITION_BOTTOM: Bottom of the pile (drawn last)
 * @LRG_PILE_POSITION_RANDOM: Random position in pile
 *
 * Position for adding cards to a pile.
 *
 * Since: 1.0
 */
typedef enum
{
    LRG_PILE_POSITION_TOP,
    LRG_PILE_POSITION_BOTTOM,
    LRG_PILE_POSITION_RANDOM
} LrgPilePosition;

LRG_AVAILABLE_IN_ALL
GType lrg_pile_position_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_PILE_POSITION (lrg_pile_position_get_type ())

/**
 * LrgCardZone:
 * @LRG_ZONE_DRAW: Draw pile
 * @LRG_ZONE_HAND: Player's hand
 * @LRG_ZONE_DISCARD: Discard pile
 * @LRG_ZONE_EXHAUST: Exhaust pile (removed for combat)
 * @LRG_ZONE_PLAYED: Currently being played
 * @LRG_ZONE_LIMBO: Temporarily removed (e.g., during scry)
 *
 * Zone where a card currently resides.
 *
 * Since: 1.0
 */
typedef enum
{
    LRG_ZONE_DRAW,
    LRG_ZONE_HAND,
    LRG_ZONE_DISCARD,
    LRG_ZONE_EXHAUST,
    LRG_ZONE_PLAYED,
    LRG_ZONE_LIMBO
} LrgCardZone;

LRG_AVAILABLE_IN_ALL
GType lrg_card_zone_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_CARD_ZONE (lrg_card_zone_get_type ())

/**
 * LrgCardUpgradeTier:
 * @LRG_CARD_UPGRADE_TIER_BASE: Base unupgraded card
 * @LRG_CARD_UPGRADE_TIER_PLUS: First upgrade (+)
 * @LRG_CARD_UPGRADE_TIER_PLUS_PLUS: Second upgrade (++)
 * @LRG_CARD_UPGRADE_TIER_ULTIMATE: Maximum upgrade level
 *
 * Upgrade tier for card instances.
 *
 * Since: 1.0
 */
typedef enum
{
    LRG_CARD_UPGRADE_TIER_BASE,
    LRG_CARD_UPGRADE_TIER_PLUS,
    LRG_CARD_UPGRADE_TIER_PLUS_PLUS,
    LRG_CARD_UPGRADE_TIER_ULTIMATE
} LrgCardUpgradeTier;

LRG_AVAILABLE_IN_ALL
GType lrg_card_upgrade_tier_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_CARD_UPGRADE_TIER (lrg_card_upgrade_tier_get_type ())

/**
 * LrgCardKeyword:
 * @LRG_CARD_KEYWORD_NONE: No keywords
 * @LRG_CARD_KEYWORD_INNATE: Drawn first at start of combat
 * @LRG_CARD_KEYWORD_RETAIN: Not discarded at end of turn
 * @LRG_CARD_KEYWORD_EXHAUST: Removed from deck when played
 * @LRG_CARD_KEYWORD_ETHEREAL: Exhausted if in hand at end of turn
 * @LRG_CARD_KEYWORD_UNPLAYABLE: Cannot be played
 * @LRG_CARD_KEYWORD_X_COST: Cost equals remaining energy
 * @LRG_CARD_KEYWORD_FRAGILE: Destroyed when discarded
 * @LRG_CARD_KEYWORD_FLEETING: Exhausted at end of turn if not played
 *
 * Keywords that modify card behavior (flags).
 *
 * Since: 1.0
 */
typedef enum /*< flags >*/
{
    LRG_CARD_KEYWORD_NONE       = 0,
    LRG_CARD_KEYWORD_INNATE     = 1 << 0,
    LRG_CARD_KEYWORD_RETAIN     = 1 << 1,
    LRG_CARD_KEYWORD_EXHAUST    = 1 << 2,
    LRG_CARD_KEYWORD_ETHEREAL   = 1 << 3,
    LRG_CARD_KEYWORD_UNPLAYABLE = 1 << 4,
    LRG_CARD_KEYWORD_X_COST     = 1 << 5,
    LRG_CARD_KEYWORD_FRAGILE    = 1 << 6,
    LRG_CARD_KEYWORD_FLEETING   = 1 << 7
} LrgCardKeyword;

LRG_AVAILABLE_IN_ALL
GType lrg_card_keyword_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_CARD_KEYWORD (lrg_card_keyword_get_type ())

/**
 * LrgEffectFlags:
 * @LRG_EFFECT_FLAG_NONE: No special flags
 * @LRG_EFFECT_FLAG_UNBLOCKABLE: Cannot be blocked
 * @LRG_EFFECT_FLAG_PIERCING: Partially ignores block
 * @LRG_EFFECT_FLAG_TRUE_DAMAGE: Ignores all modifiers
 * @LRG_EFFECT_FLAG_HP_LOSS: Direct HP loss (ignores block)
 * @LRG_EFFECT_FLAG_LIFESTEAL: Heals attacker for damage dealt
 * @LRG_EFFECT_FLAG_AOE: Affects all targets
 * @LRG_EFFECT_FLAG_DELAYED: Effect is delayed to end of turn
 *
 * Flags modifying how effects are applied.
 *
 * Since: 1.0
 */
typedef enum /*< flags >*/
{
    LRG_EFFECT_FLAG_NONE        = 0,
    LRG_EFFECT_FLAG_UNBLOCKABLE = 1 << 0,
    LRG_EFFECT_FLAG_PIERCING    = 1 << 1,
    LRG_EFFECT_FLAG_TRUE_DAMAGE = 1 << 2,
    LRG_EFFECT_FLAG_HP_LOSS     = 1 << 3,
    LRG_EFFECT_FLAG_LIFESTEAL   = 1 << 4,
    LRG_EFFECT_FLAG_AOE         = 1 << 5,
    LRG_EFFECT_FLAG_DELAYED     = 1 << 6
} LrgEffectFlags;

LRG_AVAILABLE_IN_ALL
GType lrg_effect_flags_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_EFFECT_FLAGS (lrg_effect_flags_get_type ())

/**
 * LrgCombatPhase:
 * @LRG_COMBAT_PHASE_SETUP: Combat initialization
 * @LRG_COMBAT_PHASE_PLAYER_START: Player turn start
 * @LRG_COMBAT_PHASE_PLAYER_PLAY: Player can play cards
 * @LRG_COMBAT_PHASE_PLAYER_END: Player turn end
 * @LRG_COMBAT_PHASE_ENEMY_TURN: Enemies executing intents
 * @LRG_COMBAT_PHASE_FINISHED: Combat has ended
 *
 * Current phase of combat.
 *
 * Since: 1.0
 */
typedef enum
{
    LRG_COMBAT_PHASE_SETUP,
    LRG_COMBAT_PHASE_PLAYER_START,
    LRG_COMBAT_PHASE_PLAYER_PLAY,
    LRG_COMBAT_PHASE_PLAYER_END,
    LRG_COMBAT_PHASE_ENEMY_TURN,
    LRG_COMBAT_PHASE_FINISHED
} LrgCombatPhase;

LRG_AVAILABLE_IN_ALL
GType lrg_combat_phase_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_COMBAT_PHASE (lrg_combat_phase_get_type ())

/**
 * LrgIntentType:
 * @LRG_INTENT_UNKNOWN: Unknown intent
 * @LRG_INTENT_ATTACK: Will deal damage
 * @LRG_INTENT_DEFEND: Will gain block
 * @LRG_INTENT_BUFF: Will buff self
 * @LRG_INTENT_DEBUFF: Will debuff player
 * @LRG_INTENT_ATTACK_BUFF: Will attack and buff
 * @LRG_INTENT_ATTACK_DEBUFF: Will attack and debuff
 * @LRG_INTENT_STRONG_DEBUFF: Powerful debuff
 * @LRG_INTENT_ESCAPE: Will flee combat
 * @LRG_INTENT_SLEEP: Sleeping/inactive
 * @LRG_INTENT_STUN: Stunned/skipping turn
 *
 * Enemy intent types for visual display.
 *
 * Since: 1.0
 */
typedef enum
{
    LRG_INTENT_UNKNOWN,
    LRG_INTENT_ATTACK,
    LRG_INTENT_DEFEND,
    LRG_INTENT_BUFF,
    LRG_INTENT_DEBUFF,
    LRG_INTENT_ATTACK_BUFF,
    LRG_INTENT_ATTACK_DEBUFF,
    LRG_INTENT_STRONG_DEBUFF,
    LRG_INTENT_ESCAPE,
    LRG_INTENT_SLEEP,
    LRG_INTENT_STUN
} LrgIntentType;

LRG_AVAILABLE_IN_ALL
GType lrg_intent_type_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_INTENT_TYPE (lrg_intent_type_get_type ())

/**
 * LrgStatusType:
 * @LRG_STATUS_TYPE_BUFF: Positive effect
 * @LRG_STATUS_TYPE_DEBUFF: Negative effect
 * @LRG_STATUS_TYPE_NEUTRAL: Neutral effect
 *
 * Category of a status effect.
 *
 * Since: 1.0
 */
typedef enum
{
    LRG_STATUS_TYPE_BUFF,
    LRG_STATUS_TYPE_DEBUFF,
    LRG_STATUS_TYPE_NEUTRAL
} LrgStatusType;

LRG_AVAILABLE_IN_ALL
GType lrg_status_type_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_STATUS_TYPE (lrg_status_type_get_type ())

/**
 * LrgStatusDuration:
 * @LRG_STATUS_DURATION_COMBAT: Lasts entire combat
 * @LRG_STATUS_DURATION_TURN: Counts down each turn
 * @LRG_STATUS_DURATION_ATTACK: Counts down on attack
 * @LRG_STATUS_DURATION_PERMANENT: Never expires
 *
 * How a status effect's duration is tracked.
 *
 * Since: 1.0
 */
typedef enum
{
    LRG_STATUS_DURATION_COMBAT,
    LRG_STATUS_DURATION_TURN,
    LRG_STATUS_DURATION_ATTACK,
    LRG_STATUS_DURATION_PERMANENT
} LrgStatusDuration;

LRG_AVAILABLE_IN_ALL
GType lrg_status_duration_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_STATUS_DURATION (lrg_status_duration_get_type ())

/**
 * LrgRelicRarity:
 * @LRG_RELIC_RARITY_STARTER: Starting character relic
 * @LRG_RELIC_RARITY_COMMON: Common relic
 * @LRG_RELIC_RARITY_UNCOMMON: Uncommon relic
 * @LRG_RELIC_RARITY_RARE: Rare relic
 * @LRG_RELIC_RARITY_BOSS: Boss reward relic
 * @LRG_RELIC_RARITY_EVENT: Event-only relic
 * @LRG_RELIC_RARITY_SHOP: Shop-only relic
 * @LRG_RELIC_RARITY_SPECIAL: Special/unique relic
 *
 * Rarity tier for relics.
 *
 * Since: 1.0
 */
typedef enum
{
    LRG_RELIC_RARITY_STARTER,
    LRG_RELIC_RARITY_COMMON,
    LRG_RELIC_RARITY_UNCOMMON,
    LRG_RELIC_RARITY_RARE,
    LRG_RELIC_RARITY_BOSS,
    LRG_RELIC_RARITY_EVENT,
    LRG_RELIC_RARITY_SHOP,
    LRG_RELIC_RARITY_SPECIAL
} LrgRelicRarity;

LRG_AVAILABLE_IN_ALL
GType lrg_relic_rarity_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_RELIC_RARITY (lrg_relic_rarity_get_type ())

/**
 * LrgMapNodeType:
 * @LRG_MAP_NODE_COMBAT: Normal combat encounter
 * @LRG_MAP_NODE_ELITE: Elite combat encounter
 * @LRG_MAP_NODE_BOSS: Boss combat encounter
 * @LRG_MAP_NODE_EVENT: Random event
 * @LRG_MAP_NODE_SHOP: Shop
 * @LRG_MAP_NODE_REST: Rest site (heal/upgrade)
 * @LRG_MAP_NODE_TREASURE: Treasure room
 * @LRG_MAP_NODE_MYSTERY: Unknown/mystery node
 *
 * Type of node on the run map.
 *
 * Since: 1.0
 */
typedef enum
{
    LRG_MAP_NODE_COMBAT,
    LRG_MAP_NODE_ELITE,
    LRG_MAP_NODE_BOSS,
    LRG_MAP_NODE_EVENT,
    LRG_MAP_NODE_SHOP,
    LRG_MAP_NODE_REST,
    LRG_MAP_NODE_TREASURE,
    LRG_MAP_NODE_MYSTERY
} LrgMapNodeType;

LRG_AVAILABLE_IN_ALL
GType lrg_map_node_type_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_MAP_NODE_TYPE (lrg_map_node_type_get_type ())

/**
 * LrgCardEventType:
 * @LRG_CARD_EVENT_COMBAT_START: Combat has started
 * @LRG_CARD_EVENT_COMBAT_END: Combat has ended
 * @LRG_CARD_EVENT_TURN_START: Turn has started
 * @LRG_CARD_EVENT_TURN_END: Turn has ended
 * @LRG_CARD_EVENT_CARD_DRAWN: A card was drawn
 * @LRG_CARD_EVENT_CARD_PLAYED: A card was played
 * @LRG_CARD_EVENT_CARD_DISCARDED: A card was discarded
 * @LRG_CARD_EVENT_CARD_EXHAUSTED: A card was exhausted
 * @LRG_CARD_EVENT_DAMAGE_DEALT: Damage was dealt
 * @LRG_CARD_EVENT_DAMAGE_RECEIVED: Damage was received
 * @LRG_CARD_EVENT_BLOCK_GAINED: Block was gained
 * @LRG_CARD_EVENT_HEAL: Healing occurred
 * @LRG_CARD_EVENT_STATUS_APPLIED: Status effect applied
 * @LRG_CARD_EVENT_STATUS_REMOVED: Status effect removed
 * @LRG_CARD_EVENT_ENERGY_GAINED: Energy was gained
 * @LRG_CARD_EVENT_SHUFFLE: Deck was shuffled
 * @LRG_CARD_EVENT_ENEMY_DIED: An enemy died
 * @LRG_CARD_EVENT_RELIC_TRIGGERED: A relic triggered
 *
 * Types of events in the deckbuilder event bus.
 *
 * Since: 1.0
 */
typedef enum
{
    LRG_CARD_EVENT_COMBAT_START,
    LRG_CARD_EVENT_COMBAT_END,
    LRG_CARD_EVENT_TURN_START,
    LRG_CARD_EVENT_TURN_END,
    LRG_CARD_EVENT_CARD_DRAWN,
    LRG_CARD_EVENT_CARD_PLAYED,
    LRG_CARD_EVENT_CARD_DISCARDED,
    LRG_CARD_EVENT_CARD_EXHAUSTED,
    LRG_CARD_EVENT_DAMAGE_DEALT,
    LRG_CARD_EVENT_DAMAGE_RECEIVED,
    LRG_CARD_EVENT_BLOCK_GAINED,
    LRG_CARD_EVENT_HEAL,
    LRG_CARD_EVENT_STATUS_APPLIED,
    LRG_CARD_EVENT_STATUS_REMOVED,
    LRG_CARD_EVENT_ENERGY_GAINED,
    LRG_CARD_EVENT_SHUFFLE,
    LRG_CARD_EVENT_ENEMY_DIED,
    LRG_CARD_EVENT_RELIC_TRIGGERED
} LrgCardEventType;

LRG_AVAILABLE_IN_ALL
GType lrg_card_event_type_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_CARD_EVENT_TYPE (lrg_card_event_type_get_type ())

/**
 * LrgHandType:
 * @LRG_HAND_TYPE_NONE: No valid hand
 * @LRG_HAND_TYPE_HIGH_CARD: High card
 * @LRG_HAND_TYPE_PAIR: One pair
 * @LRG_HAND_TYPE_TWO_PAIR: Two pair
 * @LRG_HAND_TYPE_THREE_OF_A_KIND: Three of a kind
 * @LRG_HAND_TYPE_STRAIGHT: Straight
 * @LRG_HAND_TYPE_FLUSH: Flush
 * @LRG_HAND_TYPE_FULL_HOUSE: Full house
 * @LRG_HAND_TYPE_FOUR_OF_A_KIND: Four of a kind
 * @LRG_HAND_TYPE_STRAIGHT_FLUSH: Straight flush
 * @LRG_HAND_TYPE_ROYAL_FLUSH: Royal flush
 * @LRG_HAND_TYPE_FIVE_OF_A_KIND: Five of a kind (requires wild)
 * @LRG_HAND_TYPE_FLUSH_HOUSE: Flush full house (Balatro special)
 * @LRG_HAND_TYPE_FLUSH_FIVE: Flush five of a kind (Balatro special)
 *
 * Poker hand types for scoring deckbuilders (Balatro-style).
 *
 * Since: 1.0
 */
typedef enum
{
    LRG_HAND_TYPE_NONE,
    LRG_HAND_TYPE_HIGH_CARD,
    LRG_HAND_TYPE_PAIR,
    LRG_HAND_TYPE_TWO_PAIR,
    LRG_HAND_TYPE_THREE_OF_A_KIND,
    LRG_HAND_TYPE_STRAIGHT,
    LRG_HAND_TYPE_FLUSH,
    LRG_HAND_TYPE_FULL_HOUSE,
    LRG_HAND_TYPE_FOUR_OF_A_KIND,
    LRG_HAND_TYPE_STRAIGHT_FLUSH,
    LRG_HAND_TYPE_ROYAL_FLUSH,
    LRG_HAND_TYPE_FIVE_OF_A_KIND,
    LRG_HAND_TYPE_FLUSH_HOUSE,
    LRG_HAND_TYPE_FLUSH_FIVE
} LrgHandType;

LRG_AVAILABLE_IN_ALL
GType lrg_hand_type_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_HAND_TYPE (lrg_hand_type_get_type ())

/**
 * LrgCardSuit:
 * @LRG_CARD_SUIT_NONE: No suit (for non-poker cards)
 * @LRG_CARD_SUIT_SPADES: Spades
 * @LRG_CARD_SUIT_HEARTS: Hearts
 * @LRG_CARD_SUIT_DIAMONDS: Diamonds
 * @LRG_CARD_SUIT_CLUBS: Clubs
 *
 * Playing card suits for scoring deckbuilders.
 *
 * Since: 1.0
 */
typedef enum
{
    LRG_CARD_SUIT_NONE,
    LRG_CARD_SUIT_SPADES,
    LRG_CARD_SUIT_HEARTS,
    LRG_CARD_SUIT_DIAMONDS,
    LRG_CARD_SUIT_CLUBS
} LrgCardSuit;

LRG_AVAILABLE_IN_ALL
GType lrg_card_suit_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_CARD_SUIT (lrg_card_suit_get_type ())

/**
 * LrgCardRank:
 * @LRG_CARD_RANK_NONE: No rank
 * @LRG_CARD_RANK_ACE: Ace (value 1 or 14)
 * @LRG_CARD_RANK_TWO: Two
 * @LRG_CARD_RANK_THREE: Three
 * @LRG_CARD_RANK_FOUR: Four
 * @LRG_CARD_RANK_FIVE: Five
 * @LRG_CARD_RANK_SIX: Six
 * @LRG_CARD_RANK_SEVEN: Seven
 * @LRG_CARD_RANK_EIGHT: Eight
 * @LRG_CARD_RANK_NINE: Nine
 * @LRG_CARD_RANK_TEN: Ten
 * @LRG_CARD_RANK_JACK: Jack
 * @LRG_CARD_RANK_QUEEN: Queen
 * @LRG_CARD_RANK_KING: King
 *
 * Playing card ranks for scoring deckbuilders.
 *
 * Since: 1.0
 */
typedef enum
{
    LRG_CARD_RANK_NONE,
    LRG_CARD_RANK_ACE,
    LRG_CARD_RANK_TWO,
    LRG_CARD_RANK_THREE,
    LRG_CARD_RANK_FOUR,
    LRG_CARD_RANK_FIVE,
    LRG_CARD_RANK_SIX,
    LRG_CARD_RANK_SEVEN,
    LRG_CARD_RANK_EIGHT,
    LRG_CARD_RANK_NINE,
    LRG_CARD_RANK_TEN,
    LRG_CARD_RANK_JACK,
    LRG_CARD_RANK_QUEEN,
    LRG_CARD_RANK_KING
} LrgCardRank;

LRG_AVAILABLE_IN_ALL
GType lrg_card_rank_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_CARD_RANK (lrg_card_rank_get_type ())

/**
 * LrgEnemyType:
 * @LRG_ENEMY_TYPE_NORMAL: Normal enemy
 * @LRG_ENEMY_TYPE_ELITE: Elite enemy (stronger, better rewards)
 * @LRG_ENEMY_TYPE_BOSS: Boss enemy (end of act)
 * @LRG_ENEMY_TYPE_MINION: Minion (summoned by other enemies)
 *
 * Classification of enemy types.
 *
 * Since: 1.0
 */
typedef enum
{
    LRG_ENEMY_TYPE_NORMAL,
    LRG_ENEMY_TYPE_ELITE,
    LRG_ENEMY_TYPE_BOSS,
    LRG_ENEMY_TYPE_MINION
} LrgEnemyType;

LRG_AVAILABLE_IN_ALL
GType lrg_enemy_type_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_ENEMY_TYPE (lrg_enemy_type_get_type ())

/**
 * LrgCombatResult:
 * @LRG_COMBAT_RESULT_IN_PROGRESS: Combat is ongoing
 * @LRG_COMBAT_RESULT_VICTORY: Player won
 * @LRG_COMBAT_RESULT_DEFEAT: Player lost
 * @LRG_COMBAT_RESULT_ESCAPE: Combat ended by escape
 *
 * Result of a combat encounter.
 *
 * Since: 1.0
 */
typedef enum
{
    LRG_COMBAT_RESULT_IN_PROGRESS,
    LRG_COMBAT_RESULT_VICTORY,
    LRG_COMBAT_RESULT_DEFEAT,
    LRG_COMBAT_RESULT_ESCAPE
} LrgCombatResult;

LRG_AVAILABLE_IN_ALL
GType lrg_combat_result_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_COMBAT_RESULT (lrg_combat_result_get_type ())

/**
 * LrgRunState:
 * @LRG_RUN_STATE_NOT_STARTED: Run has not started yet
 * @LRG_RUN_STATE_MAP: Player is on the map selecting a node
 * @LRG_RUN_STATE_COMBAT: Player is in combat
 * @LRG_RUN_STATE_EVENT: Player is in an event
 * @LRG_RUN_STATE_SHOP: Player is in the shop
 * @LRG_RUN_STATE_REST: Player is at a rest site
 * @LRG_RUN_STATE_TREASURE: Player is at a treasure room
 * @LRG_RUN_STATE_CARD_REWARD: Player is selecting a card reward
 * @LRG_RUN_STATE_BOSS_RELIC: Player is selecting a boss relic
 * @LRG_RUN_STATE_VICTORY: Run completed successfully
 * @LRG_RUN_STATE_DEFEAT: Player was defeated
 *
 * Current state of a deckbuilder run.
 *
 * Since: 1.0
 */
typedef enum
{
    LRG_RUN_STATE_NOT_STARTED,
    LRG_RUN_STATE_MAP,
    LRG_RUN_STATE_COMBAT,
    LRG_RUN_STATE_EVENT,
    LRG_RUN_STATE_SHOP,
    LRG_RUN_STATE_REST,
    LRG_RUN_STATE_TREASURE,
    LRG_RUN_STATE_CARD_REWARD,
    LRG_RUN_STATE_BOSS_RELIC,
    LRG_RUN_STATE_VICTORY,
    LRG_RUN_STATE_DEFEAT
} LrgRunState;

LRG_AVAILABLE_IN_ALL
GType lrg_run_state_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_RUN_STATE (lrg_run_state_get_type ())

/**
 * LrgCardEnhancement:
 * @LRG_CARD_ENHANCEMENT_NONE: No enhancement
 * @LRG_CARD_ENHANCEMENT_BONUS: +30 chips
 * @LRG_CARD_ENHANCEMENT_MULT: +4 mult
 * @LRG_CARD_ENHANCEMENT_WILD: Counts as all suits
 * @LRG_CARD_ENHANCEMENT_GLASS: x2 mult, may break
 * @LRG_CARD_ENHANCEMENT_STEEL: x1.5 mult when held
 * @LRG_CARD_ENHANCEMENT_STONE: +50 chips, no rank/suit
 * @LRG_CARD_ENHANCEMENT_GOLD: +3 money when held at end of round
 * @LRG_CARD_ENHANCEMENT_LUCKY: 1 in 5 chance for +20 mult or money
 *
 * Enhancement types for scoring cards (Balatro-style).
 *
 * Since: 1.0
 */
typedef enum
{
    LRG_CARD_ENHANCEMENT_NONE,
    LRG_CARD_ENHANCEMENT_BONUS,
    LRG_CARD_ENHANCEMENT_MULT,
    LRG_CARD_ENHANCEMENT_WILD,
    LRG_CARD_ENHANCEMENT_GLASS,
    LRG_CARD_ENHANCEMENT_STEEL,
    LRG_CARD_ENHANCEMENT_STONE,
    LRG_CARD_ENHANCEMENT_GOLD,
    LRG_CARD_ENHANCEMENT_LUCKY
} LrgCardEnhancement;

LRG_AVAILABLE_IN_ALL
GType lrg_card_enhancement_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_CARD_ENHANCEMENT (lrg_card_enhancement_get_type ())

/**
 * LrgCardSeal:
 * @LRG_CARD_SEAL_NONE: No seal
 * @LRG_CARD_SEAL_GOLD: Creates money when played
 * @LRG_CARD_SEAL_RED: Retriggered
 * @LRG_CARD_SEAL_BLUE: Creates a Planet card when held at end of round
 * @LRG_CARD_SEAL_PURPLE: Creates a Tarot card when discarded
 *
 * Seal types for scoring cards (Balatro-style).
 *
 * Since: 1.0
 */
typedef enum
{
    LRG_CARD_SEAL_NONE,
    LRG_CARD_SEAL_GOLD,
    LRG_CARD_SEAL_RED,
    LRG_CARD_SEAL_BLUE,
    LRG_CARD_SEAL_PURPLE
} LrgCardSeal;

LRG_AVAILABLE_IN_ALL
GType lrg_card_seal_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_CARD_SEAL (lrg_card_seal_get_type ())

/**
 * LrgJokerRarity:
 * @LRG_JOKER_RARITY_COMMON: Common joker
 * @LRG_JOKER_RARITY_UNCOMMON: Uncommon joker
 * @LRG_JOKER_RARITY_RARE: Rare joker
 * @LRG_JOKER_RARITY_LEGENDARY: Legendary joker
 *
 * Rarity levels for jokers (Balatro-style).
 *
 * Since: 1.0
 */
typedef enum
{
    LRG_JOKER_RARITY_COMMON,
    LRG_JOKER_RARITY_UNCOMMON,
    LRG_JOKER_RARITY_RARE,
    LRG_JOKER_RARITY_LEGENDARY
} LrgJokerRarity;

LRG_AVAILABLE_IN_ALL
GType lrg_joker_rarity_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_JOKER_RARITY (lrg_joker_rarity_get_type ())

/**
 * LrgJokerEdition:
 * @LRG_JOKER_EDITION_BASE: No special edition
 * @LRG_JOKER_EDITION_FOIL: +50 chips
 * @LRG_JOKER_EDITION_HOLOGRAPHIC: +10 mult
 * @LRG_JOKER_EDITION_POLYCHROME: x1.5 mult
 * @LRG_JOKER_EDITION_NEGATIVE: +1 joker slot
 *
 * Edition types for jokers (Balatro-style).
 *
 * Since: 1.0
 */
typedef enum
{
    LRG_JOKER_EDITION_BASE,
    LRG_JOKER_EDITION_FOIL,
    LRG_JOKER_EDITION_HOLOGRAPHIC,
    LRG_JOKER_EDITION_POLYCHROME,
    LRG_JOKER_EDITION_NEGATIVE
} LrgJokerEdition;

LRG_AVAILABLE_IN_ALL
GType lrg_joker_edition_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_JOKER_EDITION (lrg_joker_edition_get_type ())

/**
 * LrgScoringPhase:
 * @LRG_SCORING_PHASE_SETUP: Setting up the round
 * @LRG_SCORING_PHASE_DRAW: Drawing cards
 * @LRG_SCORING_PHASE_SELECT: Selecting cards to play
 * @LRG_SCORING_PHASE_SCORE: Scoring the selected cards
 * @LRG_SCORING_PHASE_DISCARD: Discarding cards
 * @LRG_SCORING_PHASE_SHOP: Shopping between rounds
 * @LRG_SCORING_PHASE_FINISHED: Round/game finished
 *
 * Phases in a scoring deckbuilder round.
 *
 * Since: 1.0
 */
typedef enum
{
    LRG_SCORING_PHASE_SETUP,
    LRG_SCORING_PHASE_DRAW,
    LRG_SCORING_PHASE_SELECT,
    LRG_SCORING_PHASE_SCORE,
    LRG_SCORING_PHASE_DISCARD,
    LRG_SCORING_PHASE_SHOP,
    LRG_SCORING_PHASE_FINISHED
} LrgScoringPhase;

LRG_AVAILABLE_IN_ALL
GType lrg_scoring_phase_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_SCORING_PHASE (lrg_scoring_phase_get_type ())

/* --- Phase 7: Meta-Progression --- */

/**
 * LrgAscensionModifier:
 * @LRG_ASCENSION_MODIFIER_NONE: No modifiers
 * @LRG_ASCENSION_MODIFIER_ENEMY_HP: Enemies have increased HP
 * @LRG_ASCENSION_MODIFIER_ENEMY_DAMAGE: Enemies deal more damage
 * @LRG_ASCENSION_MODIFIER_LESS_GOLD: Start with less gold
 * @LRG_ASCENSION_MODIFIER_LESS_HEALING: Healing is less effective
 * @LRG_ASCENSION_MODIFIER_HARDER_ELITES: Elite enemies are stronger
 * @LRG_ASCENSION_MODIFIER_HARDER_BOSSES: Boss enemies are stronger
 * @LRG_ASCENSION_MODIFIER_CURSES: Start with curse cards
 * @LRG_ASCENSION_MODIFIER_LESS_POTIONS: Fewer potion slots
 * @LRG_ASCENSION_MODIFIER_DECK_RESTRICTIONS: Deck building restrictions
 * @LRG_ASCENSION_MODIFIER_TIME_LIMIT: Time limits on turns/decisions
 *
 * Flags for ascension challenge modifiers.
 *
 * Since: 1.0
 */
typedef enum /*< flags >*/
{
    LRG_ASCENSION_MODIFIER_NONE             = 0,
    LRG_ASCENSION_MODIFIER_ENEMY_HP         = 1 << 0,
    LRG_ASCENSION_MODIFIER_ENEMY_DAMAGE     = 1 << 1,
    LRG_ASCENSION_MODIFIER_LESS_GOLD        = 1 << 2,
    LRG_ASCENSION_MODIFIER_LESS_HEALING     = 1 << 3,
    LRG_ASCENSION_MODIFIER_HARDER_ELITES    = 1 << 4,
    LRG_ASCENSION_MODIFIER_HARDER_BOSSES    = 1 << 5,
    LRG_ASCENSION_MODIFIER_CURSES           = 1 << 6,
    LRG_ASCENSION_MODIFIER_LESS_POTIONS     = 1 << 7,
    LRG_ASCENSION_MODIFIER_DECK_RESTRICTIONS = 1 << 8,
    LRG_ASCENSION_MODIFIER_TIME_LIMIT       = 1 << 9
} LrgAscensionModifier;

LRG_AVAILABLE_IN_ALL
GType lrg_ascension_modifier_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_ASCENSION_MODIFIER (lrg_ascension_modifier_get_type ())

/**
 * LrgUnlockType:
 * @LRG_UNLOCK_TYPE_CHARACTER: Unlock a playable character
 * @LRG_UNLOCK_TYPE_CARD: Unlock a card for card pools
 * @LRG_UNLOCK_TYPE_RELIC: Unlock a relic for relic pools
 * @LRG_UNLOCK_TYPE_POTION: Unlock a potion type
 * @LRG_UNLOCK_TYPE_JOKER: Unlock a joker for scoring mode
 * @LRG_UNLOCK_TYPE_ASCENSION: Unlock next ascension level
 * @LRG_UNLOCK_TYPE_COSMETIC: Unlock a cosmetic item
 * @LRG_UNLOCK_TYPE_CHALLENGE: Unlock a challenge mode
 *
 * Types of unlockable content.
 *
 * Since: 1.0
 */
typedef enum
{
    LRG_UNLOCK_TYPE_CHARACTER,
    LRG_UNLOCK_TYPE_CARD,
    LRG_UNLOCK_TYPE_RELIC,
    LRG_UNLOCK_TYPE_POTION,
    LRG_UNLOCK_TYPE_JOKER,
    LRG_UNLOCK_TYPE_ASCENSION,
    LRG_UNLOCK_TYPE_COSMETIC,
    LRG_UNLOCK_TYPE_CHALLENGE
} LrgUnlockType;

LRG_AVAILABLE_IN_ALL
GType lrg_unlock_type_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_UNLOCK_TYPE (lrg_unlock_type_get_type ())

/**
 * LrgUnlockStatus:
 * @LRG_UNLOCK_STATUS_LOCKED: Content is locked
 * @LRG_UNLOCK_STATUS_UNLOCKED: Content is unlocked
 * @LRG_UNLOCK_STATUS_NEW: Content is newly unlocked (not yet seen)
 *
 * Status of unlockable content.
 *
 * Since: 1.0
 */
typedef enum
{
    LRG_UNLOCK_STATUS_LOCKED,
    LRG_UNLOCK_STATUS_UNLOCKED,
    LRG_UNLOCK_STATUS_NEW
} LrgUnlockStatus;

LRG_AVAILABLE_IN_ALL
GType lrg_unlock_status_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_UNLOCK_STATUS (lrg_unlock_status_get_type ())

/* ==========================================================================
 * UI System - Tab View
 * ========================================================================== */

/**
 * LrgTabPosition:
 * @LRG_TAB_POSITION_TOP: Tabs displayed at top of content
 * @LRG_TAB_POSITION_BOTTOM: Tabs displayed at bottom of content
 *
 * Position of tab bar in a tab view widget.
 *
 * Since: 1.0
 */
typedef enum
{
    LRG_TAB_POSITION_TOP,
    LRG_TAB_POSITION_BOTTOM
} LrgTabPosition;

LRG_AVAILABLE_IN_ALL
GType lrg_tab_position_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_TAB_POSITION (lrg_tab_position_get_type ())

/* ==========================================================================
 * Template System
 * ========================================================================== */

/**
 * LRG_TEMPLATE_ERROR:
 *
 * Error domain for game template errors.
 *
 * Since: 1.0
 */
#define LRG_TEMPLATE_ERROR (lrg_template_error_quark ())

LRG_AVAILABLE_IN_ALL
GQuark lrg_template_error_quark (void);

/**
 * LrgTemplateError:
 * @LRG_TEMPLATE_ERROR_FAILED: Generic failure
 * @LRG_TEMPLATE_ERROR_INIT: Initialization error
 * @LRG_TEMPLATE_ERROR_INVALID_STATE: Invalid state error
 * @LRG_TEMPLATE_ERROR_SAVE: Save operation failed
 * @LRG_TEMPLATE_ERROR_LOAD: Load operation failed
 *
 * Error codes for the game template system.
 *
 * Since: 1.0
 */
typedef enum
{
    LRG_TEMPLATE_ERROR_FAILED,
    LRG_TEMPLATE_ERROR_INIT,
    LRG_TEMPLATE_ERROR_INVALID_STATE,
    LRG_TEMPLATE_ERROR_SAVE,
    LRG_TEMPLATE_ERROR_LOAD
} LrgTemplateError;

LRG_AVAILABLE_IN_ALL
GType lrg_template_error_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_TEMPLATE_ERROR (lrg_template_error_get_type ())

/**
 * LrgFullscreenMode:
 * @LRG_FULLSCREEN_WINDOWED: Regular windowed mode
 * @LRG_FULLSCREEN_FULLSCREEN: Exclusive fullscreen
 * @LRG_FULLSCREEN_BORDERLESS: Borderless windowed (fake fullscreen)
 *
 * Window fullscreen modes.
 *
 * Since: 1.0
 */
typedef enum
{
    LRG_FULLSCREEN_WINDOWED = 0,
    LRG_FULLSCREEN_FULLSCREEN,
    LRG_FULLSCREEN_BORDERLESS
} LrgFullscreenMode;

LRG_AVAILABLE_IN_ALL
GType lrg_fullscreen_mode_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_FULLSCREEN_MODE (lrg_fullscreen_mode_get_type ())

/**
 * LrgScalingMode:
 * @LRG_SCALING_MODE_STRETCH: Stretch to fill (may distort)
 * @LRG_SCALING_MODE_LETTERBOX: Maintain aspect ratio with black bars
 * @LRG_SCALING_MODE_PILLARBOX: Maintain aspect ratio with side bars
 * @LRG_SCALING_MODE_CROP: Fill and crop excess
 * @LRG_SCALING_MODE_PIXEL_PERFECT: Integer scaling only
 *
 * Resolution scaling modes for 2D games.
 *
 * Since: 1.0
 */
typedef enum
{
    LRG_SCALING_MODE_STRETCH,
    LRG_SCALING_MODE_LETTERBOX,
    LRG_SCALING_MODE_PILLARBOX,
    LRG_SCALING_MODE_CROP,
    LRG_SCALING_MODE_PIXEL_PERFECT
} LrgScalingMode;

LRG_AVAILABLE_IN_ALL
GType lrg_scaling_mode_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_SCALING_MODE (lrg_scaling_mode_get_type ())

/**
 * LrgPoolGrowthPolicy:
 * @LRG_POOL_GROWTH_FIXED: Never grow, return NULL if exhausted
 * @LRG_POOL_GROWTH_LINEAR: Grow by initial size
 * @LRG_POOL_GROWTH_DOUBLE: Double capacity
 * @LRG_POOL_GROWTH_EXPONENTIAL: 1.5x capacity
 *
 * Growth policies for object pools.
 *
 * Since: 1.0
 */
typedef enum
{
    LRG_POOL_GROWTH_FIXED,
    LRG_POOL_GROWTH_LINEAR,
    LRG_POOL_GROWTH_DOUBLE,
    LRG_POOL_GROWTH_EXPONENTIAL
} LrgPoolGrowthPolicy;

LRG_AVAILABLE_IN_ALL
GType lrg_pool_growth_policy_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_POOL_GROWTH_POLICY (lrg_pool_growth_policy_get_type ())

/**
 * LrgInputContext:
 * @LRG_INPUT_CONTEXT_GAMEPLAY: Normal gameplay input
 * @LRG_INPUT_CONTEXT_MENU: Menu navigation input
 * @LRG_INPUT_CONTEXT_DIALOG: Dialog/text input
 * @LRG_INPUT_CONTEXT_CUTSCENE: Cutscene (limited input)
 *
 * Input context for input buffering system.
 *
 * Since: 1.0
 */
typedef enum
{
    LRG_INPUT_CONTEXT_GAMEPLAY,
    LRG_INPUT_CONTEXT_MENU,
    LRG_INPUT_CONTEXT_DIALOG,
    LRG_INPUT_CONTEXT_CUTSCENE
} LrgInputContext;

LRG_AVAILABLE_IN_ALL
GType lrg_input_context_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_INPUT_CONTEXT (lrg_input_context_get_type ())

/**
 * LrgAutoSaveTrigger:
 * @LRG_AUTO_SAVE_TRIGGER_NONE: No automatic saves
 * @LRG_AUTO_SAVE_TRIGGER_INTERVAL: Save at regular intervals
 * @LRG_AUTO_SAVE_TRIGGER_EVENT: Save on specific events
 * @LRG_AUTO_SAVE_TRIGGER_BOTH: Both interval and event triggered
 *
 * Auto-save trigger conditions.
 *
 * Since: 1.0
 */
typedef enum
{
    LRG_AUTO_SAVE_TRIGGER_NONE,
    LRG_AUTO_SAVE_TRIGGER_INTERVAL,
    LRG_AUTO_SAVE_TRIGGER_EVENT,
    LRG_AUTO_SAVE_TRIGGER_BOTH
} LrgAutoSaveTrigger;

LRG_AVAILABLE_IN_ALL
GType lrg_auto_save_trigger_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_AUTO_SAVE_TRIGGER (lrg_auto_save_trigger_get_type ())

/* ==========================================================================
 * Editor / Level System
 * ========================================================================== */

/**
 * LRG_LEVEL_ERROR:
 *
 * Error domain for the level/editor document system.
 *
 * Since: 1.0
 */
#define LRG_LEVEL_ERROR (lrg_level_error_quark ())

LRG_AVAILABLE_IN_ALL
GQuark lrg_level_error_quark (void);

/**
 * LrgLevelError:
 * @LRG_LEVEL_ERROR_FAILED: Generic failure
 * @LRG_LEVEL_ERROR_IO: I/O error (file not found, permission denied, etc.)
 * @LRG_LEVEL_ERROR_PARSE: Serialized data could not be parsed
 * @LRG_LEVEL_ERROR_TYPE: Unknown or invalid type referenced
 *
 * Error codes for the level document system.
 *
 * Since: 1.0
 */
typedef enum
{
    LRG_LEVEL_ERROR_FAILED,
    LRG_LEVEL_ERROR_IO,
    LRG_LEVEL_ERROR_PARSE,
    LRG_LEVEL_ERROR_TYPE
} LrgLevelError;

LRG_AVAILABLE_IN_ALL
GType lrg_level_error_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_LEVEL_ERROR (lrg_level_error_get_type ())

/**
 * LrgNodeVisualKind:
 * @LRG_NODE_VISUAL_NONE: No visual (an empty/group node)
 * @LRG_NODE_VISUAL_PRIMITIVE: A built-in primitive (#LrgPrimitiveType + material)
 * @LRG_NODE_VISUAL_MESH_ASSET: An external mesh asset (gltf/obj/glb) by reference
 * @LRG_NODE_VISUAL_SPRITE: A 2D sprite backed by a texture asset
 * @LRG_NODE_VISUAL_TILEMAP: A 2D tilemap referencing a tileset asset
 * @LRG_NODE_VISUAL_LIGHT: A light source
 * @LRG_NODE_VISUAL_CAMERA: A camera
 * @LRG_NODE_VISUAL_AUDIO_EMITTER: A positional audio emitter
 * @LRG_NODE_VISUAL_PREFAB_INSTANCE: An instance of a saved prefab
 * @LRG_NODE_VISUAL_CAD_PART: A parametric CAD part (cad-glib document)
 * @LRG_NODE_VISUAL_DECAL: A projected decal box (0.9.0; becomes an #LrgDecalComponent)
 * @LRG_NODE_VISUAL_REFLECTION_PROBE: A box-projected reflection probe (0.9.0)
 * @LRG_NODE_VISUAL_PROBE_VOLUME: A box of baked SH light probes (0.9.0; an #LrgProbeGrid volume for the lightmap baker)
 * @LRG_NODE_VISUAL_TERRAIN: A heightfield terrain (0.9.0; the asset is a .rterrain, becomes an #LrgTerrainComponent)
 * @LRG_NODE_VISUAL_WATER: A water body (0.9.0; the asset is a .rwater, becomes an #LrgWaterComponent)
 * @LRG_NODE_VISUAL_VOXEL_WORLD: A voxel world (0.15.0; the asset is a .rvworld, becomes an #LrgVoxelWorldComponent)
 * @LRG_NODE_VISUAL_VOXEL_MODEL: A voxel model (0.15.0; the asset is a .rvoxel, .vox or .qb, becomes an #LrgVoxelModelComponent)
 *   referenced by source path; parameters live in the visual's param
 *   bag under "cad:"-prefixed keys
 *
 * The kind of visual/content payload carried by an #LrgNode. This is the
 * discriminator for the tagged #LrgNodeVisual payload and is what lets a
 * single node tree describe both 2D and 3D scenes.
 *
 * Since: 1.0
 */
typedef enum
{
    LRG_NODE_VISUAL_NONE,
    LRG_NODE_VISUAL_PRIMITIVE,
    LRG_NODE_VISUAL_MESH_ASSET,
    LRG_NODE_VISUAL_SPRITE,
    LRG_NODE_VISUAL_TILEMAP,
    LRG_NODE_VISUAL_LIGHT,
    LRG_NODE_VISUAL_CAMERA,
    LRG_NODE_VISUAL_AUDIO_EMITTER,
    LRG_NODE_VISUAL_PREFAB_INSTANCE,
    LRG_NODE_VISUAL_CAD_PART,
    LRG_NODE_VISUAL_DECAL,
    LRG_NODE_VISUAL_REFLECTION_PROBE,
    LRG_NODE_VISUAL_PROBE_VOLUME,
    LRG_NODE_VISUAL_TERRAIN,
    LRG_NODE_VISUAL_WATER,
    LRG_NODE_VISUAL_VOXEL_WORLD,
    LRG_NODE_VISUAL_VOXEL_MODEL
} LrgNodeVisualKind;

LRG_AVAILABLE_IN_ALL
GType lrg_node_visual_kind_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_NODE_VISUAL_KIND (lrg_node_visual_kind_get_type ())

/**
 * LrgScriptLanguage:
 * @LRG_SCRIPT_LANGUAGE_NONE: No language / unset
 * @LRG_SCRIPT_LANGUAGE_LUA: Lua (LuaJIT) scripting backend
 * @LRG_SCRIPT_LANGUAGE_PYTHON: Python 3 scripting backend
 * @LRG_SCRIPT_LANGUAGE_GJS: Gjs (GNOME JavaScript) scripting backend
 * @LRG_SCRIPT_LANGUAGE_CRISPY: Crispy (compiled C) scripting backend
 * @LRG_SCRIPT_LANGUAGE_ELISP: Emacs Lisp scripting backend. libregnum ships no
 *   elisp interpreter; this value is only usable when an embedding application
 *   (e.g. cmacs) registers an elisp backend at runtime via
 *   lrg_scripting_manager_register_backend().
 * @LRG_SCRIPT_LANGUAGE_NATIVE: Prebuilt shared objects (.so / .dll) loaded
 *   by #LrgScriptingNative through the #LrgNativeFunction call ABI.
 *
 * The scripting language a script binding is authored in. Availability of a
 * given backend at runtime depends on how libregnum was built (for the
 * compiled-in backends) or on what an embedder has registered dynamically;
 * query #LrgScriptingManager for the live set.
 *
 * Since: 1.0
 */
typedef enum
{
    LRG_SCRIPT_LANGUAGE_NONE,
    LRG_SCRIPT_LANGUAGE_LUA,
    LRG_SCRIPT_LANGUAGE_PYTHON,
    LRG_SCRIPT_LANGUAGE_GJS,
    LRG_SCRIPT_LANGUAGE_CRISPY,
    LRG_SCRIPT_LANGUAGE_ELISP,
    LRG_SCRIPT_LANGUAGE_NATIVE
} LrgScriptLanguage;

LRG_AVAILABLE_IN_ALL
GType lrg_script_language_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_SCRIPT_LANGUAGE (lrg_script_language_get_type ())

/**
 * LrgEditorTool:
 * @LRG_EDITOR_TOOL_SELECT: Selection / no active manipulation gizmo
 * @LRG_EDITOR_TOOL_TRANSLATE: Translate (move) gizmo
 * @LRG_EDITOR_TOOL_ROTATE: Rotate gizmo
 * @LRG_EDITOR_TOOL_SCALE: Scale gizmo
 *
 * The active manipulation tool in an #LrgEditor viewport.
 *
 * Since: 1.0
 */
typedef enum
{
    LRG_EDITOR_TOOL_SELECT,
    LRG_EDITOR_TOOL_TRANSLATE,
    LRG_EDITOR_TOOL_ROTATE,
    LRG_EDITOR_TOOL_SCALE
} LrgEditorTool;

LRG_AVAILABLE_IN_ALL
GType lrg_editor_tool_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_EDITOR_TOOL (lrg_editor_tool_get_type ())

/**
 * LrgEditorSpace:
 * @LRG_EDITOR_SPACE_LOCAL: gizmo axes follow the node's own rotation
 * @LRG_EDITOR_SPACE_WORLD: gizmo axes are the world axes
 *
 * The coordinate space transform gizmos operate in.
 *
 * Since: 1.0
 */
typedef enum
{
    LRG_EDITOR_SPACE_LOCAL,
    LRG_EDITOR_SPACE_WORLD
} LrgEditorSpace;

LRG_AVAILABLE_IN_ALL
GType lrg_editor_space_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_EDITOR_SPACE (lrg_editor_space_get_type ())

/**
 * LrgEditorGizmoHandle:
 * @LRG_EDITOR_GIZMO_HANDLE_NONE: no handle
 * @LRG_EDITOR_GIZMO_HANDLE_X: the X axis arrow, ring or scale handle
 * @LRG_EDITOR_GIZMO_HANDLE_Y: the Y axis arrow, ring or scale handle
 * @LRG_EDITOR_GIZMO_HANDLE_Z: the Z axis arrow, ring or scale handle
 * @LRG_EDITOR_GIZMO_HANDLE_XY: the XY plane square (translate)
 * @LRG_EDITOR_GIZMO_HANDLE_YZ: the YZ plane square (translate)
 * @LRG_EDITOR_GIZMO_HANDLE_XZ: the XZ plane square (translate)
 * @LRG_EDITOR_GIZMO_HANDLE_CENTER: the centre: screen-plane move, uniform
 *   scale, or the view-axis ring when rotating
 *
 * A grabbable part of the transform gizmo.
 *
 * Since: 1.0
 */
typedef enum
{
    LRG_EDITOR_GIZMO_HANDLE_NONE,
    LRG_EDITOR_GIZMO_HANDLE_X,
    LRG_EDITOR_GIZMO_HANDLE_Y,
    LRG_EDITOR_GIZMO_HANDLE_Z,
    LRG_EDITOR_GIZMO_HANDLE_XY,
    LRG_EDITOR_GIZMO_HANDLE_YZ,
    LRG_EDITOR_GIZMO_HANDLE_XZ,
    LRG_EDITOR_GIZMO_HANDLE_CENTER
} LrgEditorGizmoHandle;

LRG_AVAILABLE_IN_ALL
GType lrg_editor_gizmo_handle_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_EDITOR_GIZMO_HANDLE (lrg_editor_gizmo_handle_get_type ())

/**
 * LrgAssetType:
 * @LRG_ASSET_TYPE_UNKNOWN: unrecognized asset
 * @LRG_ASSET_TYPE_TEXTURE: image/texture (png, jpg, tga, bmp)
 * @LRG_ASSET_TYPE_MODEL: 3D mesh/model (gltf, glb, obj, fbx)
 * @LRG_ASSET_TYPE_AUDIO: sound/music (wav, ogg, flac, mp3)
 * @LRG_ASSET_TYPE_FONT: font (ttf, otf)
 * @LRG_ASSET_TYPE_SCRIPT: script source (lua, py, js, c)
 * @LRG_ASSET_TYPE_LEVEL: editor level document (rlevel)
 * @LRG_ASSET_TYPE_PREFAB: prefab (rprefab)
 * @LRG_ASSET_TYPE_TILESET: tileset definition (tileset, tsx)
 * @LRG_ASSET_TYPE_SCENE: scene geometry export (yaml/scene)
 * @LRG_ASSET_TYPE_CAD: parametric CAD part source (cad, ccad)
 *
 * The classified kind of a project asset, used by #LrgAssetDatabase.
 *
 * Since: 1.0
 */
typedef enum
{
    LRG_ASSET_TYPE_UNKNOWN,
    LRG_ASSET_TYPE_TEXTURE,
    LRG_ASSET_TYPE_MODEL,
    LRG_ASSET_TYPE_AUDIO,
    LRG_ASSET_TYPE_FONT,
    LRG_ASSET_TYPE_SCRIPT,
    LRG_ASSET_TYPE_LEVEL,
    LRG_ASSET_TYPE_PREFAB,
    LRG_ASSET_TYPE_TILESET,
    LRG_ASSET_TYPE_SCENE,
    LRG_ASSET_TYPE_CAD
} LrgAssetType;

LRG_AVAILABLE_IN_ALL
GType lrg_asset_type_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_ASSET_TYPE (lrg_asset_type_get_type ())

/* ==========================================================================
 * Reel Module (programmatic video creation)
 * ========================================================================== */

/**
 * LrgReelExtrapolate:
 * @LRG_REEL_EXTRAPOLATE_EXTEND: linearly extend the first/last segment beyond
 *   the input range.
 * @LRG_REEL_EXTRAPOLATE_CLAMP: clamp to the first/last output value.
 * @LRG_REEL_EXTRAPOLATE_IDENTITY: return the input value unchanged.
 * @LRG_REEL_EXTRAPOLATE_WRAP: wrap the input around the input range (modulo).
 *
 * Controls how lrg_reel_interpolate() behaves for inputs outside the supplied
 * input range, independently for the left (below) and right (above) ends.
 *
 * Since: 1.0
 */
typedef enum
{
    LRG_REEL_EXTRAPOLATE_EXTEND,
    LRG_REEL_EXTRAPOLATE_CLAMP,
    LRG_REEL_EXTRAPOLATE_IDENTITY,
    LRG_REEL_EXTRAPOLATE_WRAP
} LrgReelExtrapolate;

LRG_AVAILABLE_IN_ALL
GType lrg_reel_extrapolate_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_REEL_EXTRAPOLATE (lrg_reel_extrapolate_get_type ())

/**
 * LrgReelSequenceMode:
 * @LRG_REEL_SEQUENCE_MODE_SHIFT: time-shift children by the sequence's
 *   from-frame and bound them to its duration window.
 * @LRG_REEL_SEQUENCE_MODE_SERIES: play children back-to-back, each consuming
 *   its own duration of the timeline.
 * @LRG_REEL_SEQUENCE_MODE_LOOP: repeat the children every loop-frames, for an
 *   optional number of times.
 * @LRG_REEL_SEQUENCE_MODE_FREEZE: lock children to a single fixed frame.
 *
 * Selects how an #LrgReelSequence maps the parent's relative frame onto the
 * frame its children observe.
 *
 * Since: 1.0
 */
typedef enum
{
    LRG_REEL_SEQUENCE_MODE_SHIFT,
    LRG_REEL_SEQUENCE_MODE_SERIES,
    LRG_REEL_SEQUENCE_MODE_LOOP,
    LRG_REEL_SEQUENCE_MODE_FREEZE
} LrgReelSequenceMode;

LRG_AVAILABLE_IN_ALL
GType lrg_reel_sequence_mode_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_REEL_SEQUENCE_MODE (lrg_reel_sequence_mode_get_type ())

/**
 * LrgReelImageFormat:
 * @LRG_REEL_IMAGE_FORMAT_PNG: lossless PNG.
 * @LRG_REEL_IMAGE_FORMAT_JPEG: lossy JPEG.
 *
 * Output image format for the image-sequence exporter.
 *
 * Since: 1.0
 */
typedef enum
{
    LRG_REEL_IMAGE_FORMAT_PNG,
    LRG_REEL_IMAGE_FORMAT_JPEG
} LrgReelImageFormat;

LRG_AVAILABLE_IN_ALL
GType lrg_reel_image_format_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_REEL_IMAGE_FORMAT (lrg_reel_image_format_get_type ())

/**
 * LrgReelVideoCodec:
 * @LRG_REEL_VIDEO_CODEC_H264: H.264 video in an MP4 container.  The encoder
 *   is the first that ffmpeg has and can run of libx264, libopenh264,
 *   h264_nvenc, h264_qsv and h264_vaapi.
 * @LRG_REEL_VIDEO_CODEC_VP9: VP9 video in a WebM container (libvpx-vp9).
 * @LRG_REEL_VIDEO_CODEC_H265: H.265/HEVC video in an MP4 container (libx265).
 * @LRG_REEL_VIDEO_CODEC_PRORES: Apple ProRes 422 in a MOV container (prores_ks).
 * @LRG_REEL_VIDEO_CODEC_PRORES_ALPHA: ProRes 4444 with an alpha channel (MOV).
 * @LRG_REEL_VIDEO_CODEC_VP9_ALPHA: VP9 with alpha (yuva420p) in a WebM container.
 *
 * Video codec/container selection for the ffmpeg-backed video exporter.  The
 * `*_ALPHA` codecs preserve the composition's transparency.
 *
 * Since: 1.0
 */
typedef enum
{
    LRG_REEL_VIDEO_CODEC_H264,
    LRG_REEL_VIDEO_CODEC_VP9,
    LRG_REEL_VIDEO_CODEC_H265,
    LRG_REEL_VIDEO_CODEC_PRORES,
    LRG_REEL_VIDEO_CODEC_PRORES_ALPHA,
    LRG_REEL_VIDEO_CODEC_VP9_ALPHA,
    LRG_REEL_VIDEO_CODEC_AV1
} LrgReelVideoCodec;

LRG_AVAILABLE_IN_ALL
GType lrg_reel_video_codec_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_REEL_VIDEO_CODEC (lrg_reel_video_codec_get_type ())

/**
 * LrgReelAudioFormat:
 * @LRG_REEL_AUDIO_FORMAT_WAV: uncompressed PCM WAV.
 * @LRG_REEL_AUDIO_FORMAT_MP3: MP3 (libmp3lame).
 * @LRG_REEL_AUDIO_FORMAT_AAC: AAC in an M4A container.
 * @LRG_REEL_AUDIO_FORMAT_FLAC: FLAC lossless.
 * @LRG_REEL_AUDIO_FORMAT_OGG: Ogg Vorbis (0.10.0).
 * @LRG_REEL_AUDIO_FORMAT_OPUS: Ogg Opus at 48 kHz (0.10.0).
 *
 * Output format for the audio-only exporter.
 *
 * Since: 1.0
 */
typedef enum
{
    LRG_REEL_AUDIO_FORMAT_WAV,
    LRG_REEL_AUDIO_FORMAT_MP3,
    LRG_REEL_AUDIO_FORMAT_AAC,
    LRG_REEL_AUDIO_FORMAT_FLAC,
    LRG_REEL_AUDIO_FORMAT_OGG,
    LRG_REEL_AUDIO_FORMAT_OPUS
} LrgReelAudioFormat;

LRG_AVAILABLE_IN_ALL
GType lrg_reel_audio_format_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_REEL_AUDIO_FORMAT (lrg_reel_audio_format_get_type ())

/**
 * LrgReelTransitionDirection:
 * @LRG_REEL_TRANSITION_DIRECTION_LEFT: travels toward the left edge.
 * @LRG_REEL_TRANSITION_DIRECTION_RIGHT: travels toward the right edge.
 * @LRG_REEL_TRANSITION_DIRECTION_UP: travels toward the top edge.
 * @LRG_REEL_TRANSITION_DIRECTION_DOWN: travels toward the bottom edge.
 *
 * Direction for directional reel transitions (wipe, slide).
 *
 * Since: 1.0
 */
typedef enum
{
    LRG_REEL_TRANSITION_DIRECTION_LEFT,
    LRG_REEL_TRANSITION_DIRECTION_RIGHT,
    LRG_REEL_TRANSITION_DIRECTION_UP,
    LRG_REEL_TRANSITION_DIRECTION_DOWN
} LrgReelTransitionDirection;

LRG_AVAILABLE_IN_ALL
GType lrg_reel_transition_direction_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_REEL_TRANSITION_DIRECTION (lrg_reel_transition_direction_get_type ())

/**
 * LrgReelBlendMode:
 * @LRG_REEL_BLEND_NORMAL: standard source-over compositing.
 * @LRG_REEL_BLEND_MULTIPLY: multiply (darken).
 * @LRG_REEL_BLEND_SCREEN: screen (lighten).
 * @LRG_REEL_BLEND_OVERLAY: overlay (multiply + screen).
 * @LRG_REEL_BLEND_SOFT_LIGHT: soft light.
 * @LRG_REEL_BLEND_ADD: additive (linear dodge).
 * @LRG_REEL_BLEND_COLOR_DODGE: color dodge.
 * @LRG_REEL_BLEND_COLOR_BURN: color burn.
 *
 * Per-clip layer blend mode used when a reel clip is composited onto the frame.
 * Maps onto graylib's #GrlLayerBlendMode.
 *
 * Since: 1.0
 */
typedef enum
{
    LRG_REEL_BLEND_NORMAL,
    LRG_REEL_BLEND_MULTIPLY,
    LRG_REEL_BLEND_SCREEN,
    LRG_REEL_BLEND_OVERLAY,
    LRG_REEL_BLEND_SOFT_LIGHT,
    LRG_REEL_BLEND_ADD,
    LRG_REEL_BLEND_COLOR_DODGE,
    LRG_REEL_BLEND_COLOR_BURN
} LrgReelBlendMode;

LRG_AVAILABLE_IN_ALL
GType lrg_reel_blend_mode_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_REEL_BLEND_MODE (lrg_reel_blend_mode_get_type ())

/**
 * LrgReelFit:
 * @LRG_REEL_FIT_FILL: stretch to fill the box, ignoring aspect ratio.
 * @LRG_REEL_FIT_CONTAIN: scale to fit inside the box (letterbox), keep aspect.
 * @LRG_REEL_FIT_COVER: scale to cover the box (crop), keep aspect.
 * @LRG_REEL_FIT_STRETCH: alias of fill.
 * @LRG_REEL_FIT_NONE: draw at native size, top-left aligned.
 *
 * How an image or video is fitted into its destination box.
 *
 * Since: 1.0
 */
typedef enum
{
    LRG_REEL_FIT_FILL,
    LRG_REEL_FIT_CONTAIN,
    LRG_REEL_FIT_COVER,
    LRG_REEL_FIT_STRETCH,
    LRG_REEL_FIT_NONE
} LrgReelFit;

LRG_AVAILABLE_IN_ALL
GType lrg_reel_fit_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_REEL_FIT (lrg_reel_fit_get_type ())

/**
 * LrgReelShapeKind:
 * @LRG_REEL_SHAPE_RECT: axis-aligned rectangle.
 * @LRG_REEL_SHAPE_ROUNDED_RECT: rounded rectangle.
 * @LRG_REEL_SHAPE_CIRCLE: circle.
 * @LRG_REEL_SHAPE_ELLIPSE: ellipse.
 * @LRG_REEL_SHAPE_TRIANGLE: triangle.
 * @LRG_REEL_SHAPE_STAR: n-pointed star.
 * @LRG_REEL_SHAPE_LINE: straight line.
 * @LRG_REEL_SHAPE_POLYGON: arbitrary polygon.
 * @LRG_REEL_SHAPE_PATH: arbitrary #GrlPath.
 *
 * The kind of shape drawn by an #LrgReelShapeClip.
 *
 * Since: 1.0
 */
typedef enum
{
    LRG_REEL_SHAPE_RECT,
    LRG_REEL_SHAPE_ROUNDED_RECT,
    LRG_REEL_SHAPE_CIRCLE,
    LRG_REEL_SHAPE_ELLIPSE,
    LRG_REEL_SHAPE_TRIANGLE,
    LRG_REEL_SHAPE_STAR,
    LRG_REEL_SHAPE_LINE,
    LRG_REEL_SHAPE_POLYGON,
    LRG_REEL_SHAPE_PATH
} LrgReelShapeKind;

LRG_AVAILABLE_IN_ALL
GType lrg_reel_shape_kind_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_REEL_SHAPE_KIND (lrg_reel_shape_kind_get_type ())

/**
 * LrgReelTextAlign:
 * @LRG_REEL_TEXT_ALIGN_LEFT: left-aligned; text-x is the left edge.
 * @LRG_REEL_TEXT_ALIGN_CENTER: centered; without a max-width, centered on
 *   text-x.
 * @LRG_REEL_TEXT_ALIGN_RIGHT: right-aligned; without a max-width, ending at
 *   text-x.
 *
 * Horizontal text alignment for an #LrgReelTextClip.  With a max-width the
 * lines are aligned inside the box [text-x, text-x + max-width].
 *
 * Since: 1.0
 */
typedef enum
{
    LRG_REEL_TEXT_ALIGN_LEFT,
    LRG_REEL_TEXT_ALIGN_CENTER,
    LRG_REEL_TEXT_ALIGN_RIGHT
} LrgReelTextAlign;

LRG_AVAILABLE_IN_ALL
GType lrg_reel_text_align_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_REEL_TEXT_ALIGN (lrg_reel_text_align_get_type ())

/* ==========================================================================
 * Progression, Profession and Collection (MMO character growth)
 * ========================================================================== */

/**
 * LRG_PROGRESSION_ERROR:
 *
 * Error domain for quest availability, progression, profession and
 * collection errors.
 */
#define LRG_PROGRESSION_ERROR (lrg_progression_error_quark ())

LRG_AVAILABLE_IN_ALL
GQuark lrg_progression_error_quark (void);

/**
 * LrgResetPeriod:
 * @LRG_RESET_PERIOD_DAILY: Resets once per day at the reset hour
 * @LRG_RESET_PERIOD_WEEKLY: Resets once per week on the reset weekday
 *
 * Reset cadence used by #LrgResetSchedule.
 */
typedef enum
{
    LRG_RESET_PERIOD_DAILY,
    LRG_RESET_PERIOD_WEEKLY
} LrgResetPeriod;

LRG_AVAILABLE_IN_ALL
GType lrg_reset_period_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_RESET_PERIOD (lrg_reset_period_get_type ())

/**
 * LrgQuestRepeat:
 * @LRG_QUEST_REPEAT_NONE: Quest can be completed once
 * @LRG_QUEST_REPEAT_DAILY: Quest can be completed once per daily reset period
 * @LRG_QUEST_REPEAT_WEEKLY: Quest can be completed once per weekly reset period
 *
 * How often a quest may be completed again.
 */
typedef enum
{
    LRG_QUEST_REPEAT_NONE,
    LRG_QUEST_REPEAT_DAILY,
    LRG_QUEST_REPEAT_WEEKLY
} LrgQuestRepeat;

LRG_AVAILABLE_IN_ALL
GType lrg_quest_repeat_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_QUEST_REPEAT (lrg_quest_repeat_get_type ())

/**
 * LrgProgressionError:
 * @LRG_PROGRESSION_ERROR_FAILED: Generic failure
 * @LRG_PROGRESSION_ERROR_INVALID: Malformed or out-of-range input
 * @LRG_PROGRESSION_ERROR_NOT_FOUND: Referenced definition does not exist
 * @LRG_PROGRESSION_ERROR_REQUIREMENT: A level, prerequisite, skill or ownership requirement is unmet
 * @LRG_PROGRESSION_ERROR_LIMIT: A capacity or allowance limit was reached
 * @LRG_PROGRESSION_ERROR_DUPLICATE: The entry is already known, owned or active
 * @LRG_PROGRESSION_ERROR_NOT_READY: A cooldown or reset period has not elapsed
 *
 * Error codes shared by the quest, progression, profession and collection modules.
 */
typedef enum
{
    LRG_PROGRESSION_ERROR_FAILED,
    LRG_PROGRESSION_ERROR_INVALID,
    LRG_PROGRESSION_ERROR_NOT_FOUND,
    LRG_PROGRESSION_ERROR_REQUIREMENT,
    LRG_PROGRESSION_ERROR_LIMIT,
    LRG_PROGRESSION_ERROR_DUPLICATE,
    LRG_PROGRESSION_ERROR_NOT_READY
} LrgProgressionError;

LRG_AVAILABLE_IN_ALL
GType lrg_progression_error_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_PROGRESSION_ERROR (lrg_progression_error_get_type ())

/**
 * LrgAbilityLearnSource:
 * @LRG_ABILITY_LEARN_SOURCE_AUTO: Granted automatically on reaching its level
 * @LRG_ABILITY_LEARN_SOURCE_TRAINER: Purchased from a class trainer
 * @LRG_ABILITY_LEARN_SOURCE_QUEST: Granted by a quest reward
 * @LRG_ABILITY_LEARN_SOURCE_TALENT: Granted by a talent node
 * @LRG_ABILITY_LEARN_SOURCE_ITEM: Taught by consuming an item
 *
 * Where a character learns an ability.
 */
typedef enum
{
    LRG_ABILITY_LEARN_SOURCE_AUTO,
    LRG_ABILITY_LEARN_SOURCE_TRAINER,
    LRG_ABILITY_LEARN_SOURCE_QUEST,
    LRG_ABILITY_LEARN_SOURCE_TALENT,
    LRG_ABILITY_LEARN_SOURCE_ITEM
} LrgAbilityLearnSource;

LRG_AVAILABLE_IN_ALL
GType lrg_ability_learn_source_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_ABILITY_LEARN_SOURCE (lrg_ability_learn_source_get_type ())

/**
 * LrgAuraKind:
 * @LRG_AURA_KIND_BUFF: Beneficial effect
 * @LRG_AURA_KIND_DEBUFF: Harmful effect
 *
 * Whether an aura helps or harms its bearer.
 */
typedef enum
{
    LRG_AURA_KIND_BUFF,
    LRG_AURA_KIND_DEBUFF
} LrgAuraKind;

LRG_AVAILABLE_IN_ALL
GType lrg_aura_kind_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_AURA_KIND (lrg_aura_kind_get_type ())

/**
 * LrgAuraApplyResult:
 * @LRG_AURA_APPLY_RESULT_ADDED: A new aura was added
 * @LRG_AURA_APPLY_RESULT_REFRESHED: An existing aura had its duration refreshed
 * @LRG_AURA_APPLY_RESULT_STACKED: An existing aura gained a stack and was refreshed
 * @LRG_AURA_APPLY_RESULT_REJECTED: The set was full or the aura was invalid
 *
 * Outcome of lrg_aura_set_apply().
 */
typedef enum
{
    LRG_AURA_APPLY_RESULT_ADDED,
    LRG_AURA_APPLY_RESULT_REFRESHED,
    LRG_AURA_APPLY_RESULT_STACKED,
    LRG_AURA_APPLY_RESULT_REJECTED
} LrgAuraApplyResult;

LRG_AVAILABLE_IN_ALL
GType lrg_aura_apply_result_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_AURA_APPLY_RESULT (lrg_aura_apply_result_get_type ())

/**
 * LrgProfessionKind:
 * @LRG_PROFESSION_KIND_PRIMARY: Counts against the primary profession limit
 * @LRG_PROFESSION_KIND_SECONDARY: Available to every character without a limit
 *
 * Profession slot kind.
 */
typedef enum
{
    LRG_PROFESSION_KIND_PRIMARY,
    LRG_PROFESSION_KIND_SECONDARY
} LrgProfessionKind;

LRG_AVAILABLE_IN_ALL
GType lrg_profession_kind_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_PROFESSION_KIND (lrg_profession_kind_get_type ())

/**
 * LrgProfessionCategory:
 * @LRG_PROFESSION_CATEGORY_GATHERING: Harvests resources from gather nodes
 * @LRG_PROFESSION_CATEGORY_CRAFTING: Turns reagents into products through recipes
 * @LRG_PROFESSION_CATEGORY_SERVICE: Provides a service such as cooking, triage or fishing
 *
 * What a profession does.
 */
typedef enum
{
    LRG_PROFESSION_CATEGORY_GATHERING,
    LRG_PROFESSION_CATEGORY_CRAFTING,
    LRG_PROFESSION_CATEGORY_SERVICE
} LrgProfessionCategory;

LRG_AVAILABLE_IN_ALL
GType lrg_profession_category_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_PROFESSION_CATEGORY (lrg_profession_category_get_type ())

/**
 * LrgRecipeSource:
 * @LRG_RECIPE_SOURCE_STARTER: Known when the profession is learned
 * @LRG_RECIPE_SOURCE_TRAINER: Purchased from a profession trainer
 * @LRG_RECIPE_SOURCE_DROP: Taught by a looted item
 * @LRG_RECIPE_SOURCE_VENDOR: Sold by a (possibly reputation-gated) vendor
 * @LRG_RECIPE_SOURCE_QUEST: Granted by a quest reward
 * @LRG_RECIPE_SOURCE_DISCOVERY: Discovered while crafting
 *
 * Where a recipe is learned.
 */
typedef enum
{
    LRG_RECIPE_SOURCE_STARTER,
    LRG_RECIPE_SOURCE_TRAINER,
    LRG_RECIPE_SOURCE_DROP,
    LRG_RECIPE_SOURCE_VENDOR,
    LRG_RECIPE_SOURCE_QUEST,
    LRG_RECIPE_SOURCE_DISCOVERY
} LrgRecipeSource;

LRG_AVAILABLE_IN_ALL
GType lrg_recipe_source_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_RECIPE_SOURCE (lrg_recipe_source_get_type ())

/**
 * LrgSkillDifficulty:
 * @LRG_SKILL_DIFFICULTY_UNAVAILABLE: Skill is below the requirement
 * @LRG_SKILL_DIFFICULTY_ORANGE: Always grants a skill point
 * @LRG_SKILL_DIFFICULTY_YELLOW: Usually grants a skill point
 * @LRG_SKILL_DIFFICULTY_GREEN: Rarely grants a skill point
 * @LRG_SKILL_DIFFICULTY_GREY: Never grants a skill point
 *
 * Skill-up colour band for a recipe or gather node.
 */
typedef enum
{
    LRG_SKILL_DIFFICULTY_UNAVAILABLE,
    LRG_SKILL_DIFFICULTY_ORANGE,
    LRG_SKILL_DIFFICULTY_YELLOW,
    LRG_SKILL_DIFFICULTY_GREEN,
    LRG_SKILL_DIFFICULTY_GREY
} LrgSkillDifficulty;

LRG_AVAILABLE_IN_ALL
GType lrg_skill_difficulty_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_SKILL_DIFFICULTY (lrg_skill_difficulty_get_type ())

/**
 * LrgCollectibleKind:
 * @LRG_COLLECTIBLE_KIND_MOUNT: A rideable mount
 * @LRG_COLLECTIBLE_KIND_PET: A companion pet
 * @LRG_COLLECTIBLE_KIND_TITLE: A character title
 * @LRG_COLLECTIBLE_KIND_TOY: A cosmetic toy
 * @LRG_COLLECTIBLE_KIND_APPEARANCE: A wearable appearance (a look of an
 *   armour, weapon or garment, collected for transmogrification)
 *
 * Kind of collectible.
 */
typedef enum
{
    LRG_COLLECTIBLE_KIND_MOUNT,
    LRG_COLLECTIBLE_KIND_PET,
    LRG_COLLECTIBLE_KIND_TITLE,
    LRG_COLLECTIBLE_KIND_TOY,
    LRG_COLLECTIBLE_KIND_APPEARANCE
} LrgCollectibleKind;

LRG_AVAILABLE_IN_ALL
GType lrg_collectible_kind_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_COLLECTIBLE_KIND (lrg_collectible_kind_get_type ())

/**
 * LrgCollectibleRarity:
 * @LRG_COLLECTIBLE_RARITY_COMMON: Common
 * @LRG_COLLECTIBLE_RARITY_UNCOMMON: Uncommon
 * @LRG_COLLECTIBLE_RARITY_RARE: Rare
 * @LRG_COLLECTIBLE_RARITY_EPIC: Epic
 * @LRG_COLLECTIBLE_RARITY_LEGENDARY: Legendary
 *
 * Rarity tier of a collectible.
 */
typedef enum
{
    LRG_COLLECTIBLE_RARITY_COMMON,
    LRG_COLLECTIBLE_RARITY_UNCOMMON,
    LRG_COLLECTIBLE_RARITY_RARE,
    LRG_COLLECTIBLE_RARITY_EPIC,
    LRG_COLLECTIBLE_RARITY_LEGENDARY
} LrgCollectibleRarity;

LRG_AVAILABLE_IN_ALL
GType lrg_collectible_rarity_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_COLLECTIBLE_RARITY (lrg_collectible_rarity_get_type ())

/**
 * LrgCompanionKind:
 * @LRG_COMPANION_KIND_VANITY: Cosmetic follower that never fights
 * @LRG_COMPANION_KIND_COMBAT: Fights alongside its owner
 *
 * Whether a companion fights.
 */
typedef enum
{
    LRG_COMPANION_KIND_VANITY,
    LRG_COMPANION_KIND_COMBAT
} LrgCompanionKind;

LRG_AVAILABLE_IN_ALL
GType lrg_companion_kind_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_COMPANION_KIND (lrg_companion_kind_get_type ())

/**
 * LrgCompanionStance:
 * @LRG_COMPANION_STANCE_PASSIVE: Never attacks; only follows
 * @LRG_COMPANION_STANCE_DEFENSIVE: Attacks whatever attacks the owner or the companion
 * @LRG_COMPANION_STANCE_ASSIST: Attacks the owner's current target
 * @LRG_COMPANION_STANCE_AGGRESSIVE: Assists and also engages hostiles within leash range
 *
 * Combat behaviour of a companion.
 */
typedef enum
{
    LRG_COMPANION_STANCE_PASSIVE,
    LRG_COMPANION_STANCE_DEFENSIVE,
    LRG_COMPANION_STANCE_ASSIST,
    LRG_COMPANION_STANCE_AGGRESSIVE
} LrgCompanionStance;

LRG_AVAILABLE_IN_ALL
GType lrg_companion_stance_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_COMPANION_STANCE (lrg_companion_stance_get_type ())

/**
 * LrgCompanionAction:
 * @LRG_COMPANION_ACTION_IDLE: Stay in place
 * @LRG_COMPANION_ACTION_FOLLOW: Move toward the follow point
 * @LRG_COMPANION_ACTION_TELEPORT: Snap to the follow point because the owner is too far away
 * @LRG_COMPANION_ACTION_ATTACK: Attack the chosen target
 * @LRG_COMPANION_ACTION_RETURN: Break off combat and return to the owner
 *
 * Intent returned by lrg_companion_brain_think().
 */
typedef enum
{
    LRG_COMPANION_ACTION_IDLE,
    LRG_COMPANION_ACTION_FOLLOW,
    LRG_COMPANION_ACTION_TELEPORT,
    LRG_COMPANION_ACTION_ATTACK,
    LRG_COMPANION_ACTION_RETURN
} LrgCompanionAction;

LRG_AVAILABLE_IN_ALL
GType lrg_companion_action_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_COMPANION_ACTION (lrg_companion_action_get_type ())


/* ==========================================================================
 * glTF Inspection
 * ========================================================================== */

/**
 * LRG_GLTF_ERROR:
 *
 * Error domain for glTF / GLB inspection errors.
 */
#define LRG_GLTF_ERROR (lrg_gltf_error_quark ())

LRG_AVAILABLE_IN_ALL
GQuark lrg_gltf_error_quark (void);

/**
 * LrgGltfError:
 * @LRG_GLTF_ERROR_INVALID_CONTAINER: Not a GLB/glTF file, bad magic, or a
 *   truncated / inconsistent GLB header or chunk
 * @LRG_GLTF_ERROR_UNSUPPORTED_VERSION: GLB container version other than 2
 * @LRG_GLTF_ERROR_INVALID_JSON: The JSON chunk does not parse or its
 *   top-level structure has the wrong types
 * @LRG_GLTF_ERROR_INVALID_REFERENCE: An index (mesh, accessor, material) is
 *   out of range or not an integer
 * @LRG_GLTF_ERROR_INVALID_DATA: Geometry data is inconsistent: an accessor
 *   or buffer view overruns its buffer, a buffer is missing or shorter than
 *   declared, attribute counts differ, or an index exceeds the vertex count
 *   (#LrgGltfGeometry)
 * @LRG_GLTF_ERROR_UNSUPPORTED: The file needs a feature the reader does not
 *   implement (Draco compression, sparse accessors, an external file
 *   without a base directory) (#LrgGltfGeometry)
 *
 * Error codes for lrg_gltf_info_new_from_file(),
 * lrg_gltf_geometry_new_from_file() and friends.
 */
typedef enum
{
    LRG_GLTF_ERROR_INVALID_CONTAINER,
    LRG_GLTF_ERROR_UNSUPPORTED_VERSION,
    LRG_GLTF_ERROR_INVALID_JSON,
    LRG_GLTF_ERROR_INVALID_REFERENCE,
    LRG_GLTF_ERROR_INVALID_DATA,
    LRG_GLTF_ERROR_UNSUPPORTED
} LrgGltfError;

LRG_AVAILABLE_IN_ALL
GType lrg_gltf_error_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_GLTF_ERROR (lrg_gltf_error_get_type ())

/**
 * LrgGltfAlphaMode:
 * @LRG_GLTF_ALPHA_MODE_OPAQUE: alpha is ignored ("OPAQUE", the default)
 * @LRG_GLTF_ALPHA_MODE_MASK: texels below the material's alpha cutoff are
 *   discarded ("MASK")
 * @LRG_GLTF_ALPHA_MODE_BLEND: alpha blends ("BLEND")
 *
 * A glTF material's "alphaMode" (#LrgGltfGeometry).
 */
typedef enum
{
    LRG_GLTF_ALPHA_MODE_OPAQUE,
    LRG_GLTF_ALPHA_MODE_MASK,
    LRG_GLTF_ALPHA_MODE_BLEND
} LrgGltfAlphaMode;

LRG_AVAILABLE_IN_ALL
GType lrg_gltf_alpha_mode_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_GLTF_ALPHA_MODE (lrg_gltf_alpha_mode_get_type ())


/**
 * LrgTextureSampling:
 * @LRG_TEXTURE_SAMPLING_POINT: nearest texel, no mipmaps (crisp, shimmers
 *   when minified)
 * @LRG_TEXTURE_SAMPLING_POINT_MIPMAPPED: nearest texel within a mipmap
 *   level, blended between levels (crisp up close, calm at a distance)
 * @LRG_TEXTURE_SAMPLING_BILINEAR: bilinear, no mipmaps
 * @LRG_TEXTURE_SAMPLING_TRILINEAR: bilinear with mipmaps
 *
 * How a texture is sampled; see lrg_texture_set_sampling().
 */
typedef enum
{
    LRG_TEXTURE_SAMPLING_POINT,
    LRG_TEXTURE_SAMPLING_POINT_MIPMAPPED,
    LRG_TEXTURE_SAMPLING_BILINEAR,
    LRG_TEXTURE_SAMPLING_TRILINEAR
} LrgTextureSampling;

LRG_AVAILABLE_IN_ALL
GType lrg_texture_sampling_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_TEXTURE_SAMPLING (lrg_texture_sampling_get_type ())

/**
 * LrgHudAnchor:
 * @LRG_HUD_ANCHOR_TOP_LEFT: the canvas' top-left corner
 * @LRG_HUD_ANCHOR_TOP: the middle of the top edge
 * @LRG_HUD_ANCHOR_TOP_RIGHT: the top-right corner
 * @LRG_HUD_ANCHOR_LEFT: the middle of the left edge
 * @LRG_HUD_ANCHOR_CENTER: the centre
 * @LRG_HUD_ANCHOR_RIGHT: the middle of the right edge
 * @LRG_HUD_ANCHOR_BOTTOM_LEFT: the bottom-left corner
 * @LRG_HUD_ANCHOR_BOTTOM: the middle of the bottom edge
 * @LRG_HUD_ANCHOR_BOTTOM_RIGHT: the bottom-right corner
 *
 * The point of the canvas a HUD piece is pinned to (#LrgHudLayout): the
 * same point of the piece sits there, moved by the piece's offset.  The
 * values run row by row, so value % 3 is the column (0 left, 1 middle,
 * 2 right) and value / 3 the row (0 top, 1 middle, 2 bottom).
 */
typedef enum
{
    LRG_HUD_ANCHOR_TOP_LEFT,
    LRG_HUD_ANCHOR_TOP,
    LRG_HUD_ANCHOR_TOP_RIGHT,
    LRG_HUD_ANCHOR_LEFT,
    LRG_HUD_ANCHOR_CENTER,
    LRG_HUD_ANCHOR_RIGHT,
    LRG_HUD_ANCHOR_BOTTOM_LEFT,
    LRG_HUD_ANCHOR_BOTTOM,
    LRG_HUD_ANCHOR_BOTTOM_RIGHT
} LrgHudAnchor;

LRG_AVAILABLE_IN_ALL
GType lrg_hud_anchor_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_HUD_ANCHOR (lrg_hud_anchor_get_type ())

/**
 * LrgAchievementScope:
 * @LRG_ACHIEVEMENT_SCOPE_ACCOUNT: earned once for the player's account,
 *   whatever character or save earned it
 * @LRG_ACHIEVEMENT_SCOPE_CHARACTER: earned by one character, kept with
 *   that character's saves
 *
 * Where an achievement's progress lives (#LrgAchievementManager saves
 * each scope's state separately).
 */
typedef enum
{
    LRG_ACHIEVEMENT_SCOPE_ACCOUNT,
    LRG_ACHIEVEMENT_SCOPE_CHARACTER
} LrgAchievementScope;

LRG_AVAILABLE_IN_ALL
GType lrg_achievement_scope_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_ACHIEVEMENT_SCOPE (lrg_achievement_scope_get_type ())

/* ==========================================================================
 * DDS images
 * ========================================================================== */

/**
 * LRG_DDS_ERROR:
 *
 * Error domain for #LrgDdsImage.
 */
#define LRG_DDS_ERROR (lrg_dds_error_quark ())

LRG_AVAILABLE_IN_ALL
GQuark lrg_dds_error_quark (void);

/**
 * LrgDdsError:
 * @LRG_DDS_ERROR_INVALID: not a DDS file, an impossible header, or a
 *   mip level that does not exist
 * @LRG_DDS_ERROR_TRUNCATED: the file ends before level 0's pixels
 * @LRG_DDS_ERROR_UNSUPPORTED: a valid DDS in a format the decoder does
 *   not handle (BC4 .. BC6H, floating point, volume textures)
 *
 * Error codes of lrg_dds_image_new_from_bytes() and lrg_dds_image_decode().
 */
typedef enum
{
    LRG_DDS_ERROR_INVALID,
    LRG_DDS_ERROR_TRUNCATED,
    LRG_DDS_ERROR_UNSUPPORTED
} LrgDdsError;

LRG_AVAILABLE_IN_ALL
GType lrg_dds_error_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_DDS_ERROR (lrg_dds_error_get_type ())

/**
 * LrgDdsFormat:
 * @LRG_DDS_FORMAT_DXT1: BC1 blocks, opaque or with 1-bit alpha
 * @LRG_DDS_FORMAT_DXT3: BC2 blocks, explicit 4-bit alpha
 * @LRG_DDS_FORMAT_DXT5: BC3 blocks, interpolated alpha
 * @LRG_DDS_FORMAT_RGB: uncompressed colour without alpha (bit masks)
 * @LRG_DDS_FORMAT_RGBA: uncompressed colour with alpha (bit masks)
 * @LRG_DDS_FORMAT_LUMINANCE: uncompressed luminance
 * @LRG_DDS_FORMAT_LUMINANCE_ALPHA: uncompressed luminance with alpha
 * @LRG_DDS_FORMAT_ALPHA: uncompressed alpha only
 * @LRG_DDS_FORMAT_BC7: BC7 (BPTC) blocks, colour with optional alpha,
 *   read through the DX10 header (DXGI_FORMAT_BC7_UNORM / _SRGB)
 *
 * How an #LrgDdsImage stores its pixels.
 */
typedef enum
{
    LRG_DDS_FORMAT_DXT1,
    LRG_DDS_FORMAT_DXT3,
    LRG_DDS_FORMAT_DXT5,
    LRG_DDS_FORMAT_RGB,
    LRG_DDS_FORMAT_RGBA,
    LRG_DDS_FORMAT_LUMINANCE,
    LRG_DDS_FORMAT_LUMINANCE_ALPHA,
    LRG_DDS_FORMAT_ALPHA,
    LRG_DDS_FORMAT_BC7
} LrgDdsFormat;

LRG_AVAILABLE_IN_ALL
GType lrg_dds_format_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_DDS_FORMAT (lrg_dds_format_get_type ())

/**
 * LrgNavDoorState:
 * @LRG_NAV_DOOR_STATE_OPEN: open: walked through and seen through
 * @LRG_NAV_DOOR_STATE_CLOSED: closed: blocks sight; walked through only
 *   by agents that open doors
 * @LRG_NAV_DOOR_STATE_LOCKED: locked: blocks sight; walked through only
 *   by agents that unlock doors (pick or break them)
 * @LRG_NAV_DOOR_STATE_SEALED: held shut (by magic, by a bar on the other
 *   side): blocks sight and every walker that does not pass sealed doors
 *
 * The state of a door of an #LrgNavLevel, from the most open to the most
 * closed: a path query crosses a door whose state is at most the one its
 * agent passes.
 */
typedef enum
{
    LRG_NAV_DOOR_STATE_OPEN,
    LRG_NAV_DOOR_STATE_CLOSED,
    LRG_NAV_DOOR_STATE_LOCKED,
    LRG_NAV_DOOR_STATE_SEALED
} LrgNavDoorState;

LRG_AVAILABLE_IN_ALL
GType lrg_nav_door_state_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_NAV_DOOR_STATE (lrg_nav_door_state_get_type ())

/* ==========================================================================
 * Procedural Generation
 * ========================================================================== */

/**
 * LRG_PROCGEN_ERROR:
 *
 * Error domain for procedural generation errors.
 */
#define LRG_PROCGEN_ERROR (lrg_procgen_error_quark ())

LRG_AVAILABLE_IN_ALL
GQuark lrg_procgen_error_quark (void);

/**
 * LrgProcgenError:
 * @LRG_PROCGEN_ERROR_FAILED: generic failure
 * @LRG_PROCGEN_ERROR_INVALID_CONFIG: a generator parameter or a
 *   configuration document is invalid
 * @LRG_PROCGEN_ERROR_TOO_SMALL: the grid is too small for the generator
 * @LRG_PROCGEN_ERROR_CONTRADICTION: wave function collapse hit a
 *   contradiction on every attempt
 *
 * Error codes of the procedural generation module.
 */
typedef enum
{
    LRG_PROCGEN_ERROR_FAILED,
    LRG_PROCGEN_ERROR_INVALID_CONFIG,
    LRG_PROCGEN_ERROR_TOO_SMALL,
    LRG_PROCGEN_ERROR_CONTRADICTION
} LrgProcgenError;

LRG_AVAILABLE_IN_ALL
GType lrg_procgen_error_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_PROCGEN_ERROR (lrg_procgen_error_get_type ())

/**
 * LrgProcgenCell:
 * @LRG_PROCGEN_CELL_WALL: solid rock or wall
 * @LRG_PROCGEN_CELL_FLOOR: room or cave floor
 * @LRG_PROCGEN_CELL_CORRIDOR: corridor floor
 * @LRG_PROCGEN_CELL_DOOR: a doorway between a room and a corridor
 * @LRG_PROCGEN_CELL_WATER: water (not walkable by default)
 * @LRG_PROCGEN_CELL_VOID: nothing (outside the map, a chasm)
 * @LRG_PROCGEN_CELL_CUSTOM: the first tag value free for games; any
 *   value from here up to 255 may be stored in a grid
 *
 * The built-in cell tags of an #LrgProcgenGrid. A grid stores one tag
 * (0..255) per cell; these are the ones the generators produce.
 */
typedef enum
{
    LRG_PROCGEN_CELL_WALL     = 0,
    LRG_PROCGEN_CELL_FLOOR    = 1,
    LRG_PROCGEN_CELL_CORRIDOR = 2,
    LRG_PROCGEN_CELL_DOOR     = 3,
    LRG_PROCGEN_CELL_WATER    = 4,
    LRG_PROCGEN_CELL_VOID     = 5,
    LRG_PROCGEN_CELL_CUSTOM   = 16
} LrgProcgenCell;

LRG_AVAILABLE_IN_ALL
GType lrg_procgen_cell_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_PROCGEN_CELL (lrg_procgen_cell_get_type ())

/**
 * LrgProcgenAutotile:
 * @LRG_PROCGEN_AUTOTILE_NONE: one tile for every cell of the tag
 * @LRG_PROCGEN_AUTOTILE_CARDINAL: 16 variants: base tile + a 4-bit mask
 *   of the matching orthogonal neighbours (N = 1, E = 2, S = 4, W = 8)
 * @LRG_PROCGEN_AUTOTILE_BLOB: 47 variants ("blob" tileset): base tile +
 *   the index of the 8-bit neighbour mask (N = 1, NE = 2, E = 4, SE = 8,
 *   S = 16, SW = 32, W = 64, NW = 128, a corner kept only when both of
 *   its edges match) among the 47 such masks in ascending order
 *
 * How an #LrgProcgenTileRules rule picks a tile variant from a cell's
 * neighbours.
 */
typedef enum
{
    LRG_PROCGEN_AUTOTILE_NONE,
    LRG_PROCGEN_AUTOTILE_CARDINAL,
    LRG_PROCGEN_AUTOTILE_BLOB
} LrgProcgenAutotile;

LRG_AVAILABLE_IN_ALL
GType lrg_procgen_autotile_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_PROCGEN_AUTOTILE (lrg_procgen_autotile_get_type ())

/**
 * LrgProcgenDirection:
 * @LRG_PROCGEN_DIRECTION_UP: towards y - 1
 * @LRG_PROCGEN_DIRECTION_RIGHT: towards x + 1
 * @LRG_PROCGEN_DIRECTION_DOWN: towards y + 1
 * @LRG_PROCGEN_DIRECTION_LEFT: towards x - 1
 *
 * A grid direction, used by wave function collapse adjacency rules.
 */
typedef enum
{
    LRG_PROCGEN_DIRECTION_UP,
    LRG_PROCGEN_DIRECTION_RIGHT,
    LRG_PROCGEN_DIRECTION_DOWN,
    LRG_PROCGEN_DIRECTION_LEFT
} LrgProcgenDirection;

LRG_AVAILABLE_IN_ALL
GType lrg_procgen_direction_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_PROCGEN_DIRECTION (lrg_procgen_direction_get_type ())


/* ==========================================================================
 * UI framework (paint, motion, theme, layout)
 * ========================================================================== */

/**
 * LrgNavDirection:
 * @LRG_NAV_DIRECTION_NONE: no navigation
 * @LRG_NAV_DIRECTION_UP: move focus up
 * @LRG_NAV_DIRECTION_DOWN: move focus down
 * @LRG_NAV_DIRECTION_LEFT: move focus left
 * @LRG_NAV_DIRECTION_RIGHT: move focus right
 * @LRG_NAV_DIRECTION_NEXT: next widget in tab order
 * @LRG_NAV_DIRECTION_PREVIOUS: previous widget in tab order
 *
 * A focus-navigation request, from a gamepad, arrow keys or Tab.
 */
typedef enum
{
    LRG_NAV_DIRECTION_NONE,
    LRG_NAV_DIRECTION_UP,
    LRG_NAV_DIRECTION_DOWN,
    LRG_NAV_DIRECTION_LEFT,
    LRG_NAV_DIRECTION_RIGHT,
    LRG_NAV_DIRECTION_NEXT,
    LRG_NAV_DIRECTION_PREVIOUS
} LrgNavDirection;

LRG_AVAILABLE_IN_ALL
GType lrg_nav_direction_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_NAV_DIRECTION (lrg_nav_direction_get_type ())

/**
 * LrgWindowEdges:
 * @LRG_WINDOW_EDGE_NONE: no edge
 * @LRG_WINDOW_EDGE_TOP: the top edge
 * @LRG_WINDOW_EDGE_BOTTOM: the bottom edge
 * @LRG_WINDOW_EDGE_LEFT: the left edge
 * @LRG_WINDOW_EDGE_RIGHT: the right edge
 *
 * Edges of a window; two that meet are their corner.
 *
 * Since: 0.37.1
 */
typedef enum /*< flags >*/
{
    LRG_WINDOW_EDGE_NONE   = 0,
    LRG_WINDOW_EDGE_TOP    = 1 << 0,
    LRG_WINDOW_EDGE_BOTTOM = 1 << 1,
    LRG_WINDOW_EDGE_LEFT   = 1 << 2,
    LRG_WINDOW_EDGE_RIGHT  = 1 << 3
} LrgWindowEdges;

LRG_AVAILABLE_IN_ALL
GType lrg_window_edges_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_WINDOW_EDGES (lrg_window_edges_get_type ())

/**
 * LrgMotion:
 * @LRG_MOTION_NONE: no animation, values jump to their target
 * @LRG_MOTION_SNAPPY: quick and nearly critically damped (0.16 s, 0.90)
 * @LRG_MOTION_SMOOTH: critically damped, no overshoot (0.30 s, 1.0)
 * @LRG_MOTION_BOUNCY: visible overshoot (0.38 s, 0.52)
 * @LRG_MOTION_WOBBLY: playful, several oscillations (0.50 s, 0.32)
 *
 * A spring preset: how motion feels. Each preset is a (response time, damping ratio) pair; see #LrgSpring.
 */
typedef enum
{
    LRG_MOTION_NONE,
    LRG_MOTION_SNAPPY,
    LRG_MOTION_SMOOTH,
    LRG_MOTION_BOUNCY,
    LRG_MOTION_WOBBLY
} LrgMotion;

LRG_AVAILABLE_IN_ALL
GType lrg_motion_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_MOTION (lrg_motion_get_type ())

/**
 * LrgAlign:
 * @LRG_ALIGN_FILL: stretch to fill the slot
 * @LRG_ALIGN_START: left / top edge
 * @LRG_ALIGN_CENTER: centered
 * @LRG_ALIGN_END: right / bottom edge
 *
 * How a widget is placed inside the slot its parent gives it.
 */
typedef enum
{
    LRG_ALIGN_FILL,
    LRG_ALIGN_START,
    LRG_ALIGN_CENTER,
    LRG_ALIGN_END
} LrgAlign;

LRG_AVAILABLE_IN_ALL
GType lrg_align_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_ALIGN (lrg_align_get_type ())

/**
 * LrgAppear:
 * @LRG_APPEAR_NONE: no entrance animation
 * @LRG_APPEAR_FADE: fade in
 * @LRG_APPEAR_POP: fade in while scaling up from 85% with the widget's motion
 * @LRG_APPEAR_ZOOM: scale up from 50%
 * @LRG_APPEAR_FLY_UP: rise into place from below
 * @LRG_APPEAR_FLY_DOWN: drop into place from above
 * @LRG_APPEAR_FLY_LEFT: slide in from the right
 * @LRG_APPEAR_FLY_RIGHT: slide in from the left
 * @LRG_APPEAR_DROP: fall from above and settle with a bounce
 *
 * Entrance animation played when a widget is first painted or becomes visible. Applied after layout, so hit-testing sees the final position immediately.
 */
typedef enum
{
    LRG_APPEAR_NONE,
    LRG_APPEAR_FADE,
    LRG_APPEAR_POP,
    LRG_APPEAR_ZOOM,
    LRG_APPEAR_FLY_UP,
    LRG_APPEAR_FLY_DOWN,
    LRG_APPEAR_FLY_LEFT,
    LRG_APPEAR_FLY_RIGHT,
    LRG_APPEAR_DROP
} LrgAppear;

LRG_AVAILABLE_IN_ALL
GType lrg_appear_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_APPEAR (lrg_appear_get_type ())

/**
 * LrgWidgetState:
 * @LRG_WIDGET_STATE_NONE: no state
 * @LRG_WIDGET_STATE_HOVERED: the pointer is over the widget or one of its children
 * @LRG_WIDGET_STATE_PRESSED: a pointer button or activate key is held on the widget
 * @LRG_WIDGET_STATE_FOCUSED: the widget has keyboard / gamepad focus
 * @LRG_WIDGET_STATE_FOCUS_VISIBLE: focus was reached by keyboard or gamepad, so a focus ring should be drawn
 * @LRG_WIDGET_STATE_DISABLED: the widget is insensitive
 * @LRG_WIDGET_STATE_CHECKED: toggled on (check box, switch, radio, tab)
 * @LRG_WIDGET_STATE_SELECTED: selected (list rows, tabs)
 * @LRG_WIDGET_STATE_OPEN: a popup owned by the widget is open
 *
 * Interaction state of a widget. Style rules match against these flags.
 */
typedef enum /*< flags >*/
{
    LRG_WIDGET_STATE_NONE = 0,
    LRG_WIDGET_STATE_HOVERED = 1 << 0,
    LRG_WIDGET_STATE_PRESSED = 1 << 1,
    LRG_WIDGET_STATE_FOCUSED = 1 << 2,
    LRG_WIDGET_STATE_FOCUS_VISIBLE = 1 << 3,
    LRG_WIDGET_STATE_DISABLED = 1 << 4,
    LRG_WIDGET_STATE_CHECKED = 1 << 5,
    LRG_WIDGET_STATE_SELECTED = 1 << 6,
    LRG_WIDGET_STATE_OPEN = 1 << 7
} LrgWidgetState;

LRG_AVAILABLE_IN_ALL
GType lrg_widget_state_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_WIDGET_STATE (lrg_widget_state_get_type ())

/**
 * LrgUIPart:
 * @LRG_UI_PART_BOX: the widget's main body
 * @LRG_UI_PART_LABEL: text drawn by the widget
 * @LRG_UI_PART_TRACK: slider / progress / switch track
 * @LRG_UI_PART_FILL: filled portion of a track
 * @LRG_UI_PART_THUMB: draggable thumb
 * @LRG_UI_PART_KNOB: switch knob
 * @LRG_UI_PART_MARK: check mark or radio dot
 * @LRG_UI_PART_ARROW: disclosure / combo arrow
 * @LRG_UI_PART_POPUP: popup surface
 * @LRG_UI_PART_ITEM: row or entry inside a list or popup
 * @LRG_UI_PART_HEADER: header strip
 * @LRG_UI_PART_TAB: tab button
 * @LRG_UI_PART_INDICATOR: active-tab / selection indicator
 * @LRG_UI_PART_SCROLLBAR: scrollbar track
 * @LRG_UI_PART_SCROLL_THUMB: scrollbar thumb
 * @LRG_UI_PART_TOOLTIP: tooltip surface
 * @LRG_UI_PART_FOCUS: focus ring
 * @LRG_UI_PART_VEIL: modal backdrop
 * @LRG_UI_PART_HANDLE: draggable divider between panes (splitters)
 *
 * A named, separately styled piece of a widget. Style rules can target a part, e.g. the knob of a slider.
 */
typedef enum
{
    LRG_UI_PART_BOX,
    LRG_UI_PART_LABEL,
    LRG_UI_PART_TRACK,
    LRG_UI_PART_FILL,
    LRG_UI_PART_THUMB,
    LRG_UI_PART_KNOB,
    LRG_UI_PART_MARK,
    LRG_UI_PART_ARROW,
    LRG_UI_PART_POPUP,
    LRG_UI_PART_ITEM,
    LRG_UI_PART_HEADER,
    LRG_UI_PART_TAB,
    LRG_UI_PART_INDICATOR,
    LRG_UI_PART_SCROLLBAR,
    LRG_UI_PART_SCROLL_THUMB,
    LRG_UI_PART_TOOLTIP,
    LRG_UI_PART_FOCUS,
    LRG_UI_PART_VEIL,
    LRG_UI_PART_HANDLE
} LrgUIPart;

LRG_AVAILABLE_IN_ALL
GType lrg_ui_part_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_UI_PART (lrg_ui_part_get_type ())

/**
 * LRG_UI_PART_COUNT:
 *
 * Number of #LrgUIPart values.
 */
#define LRG_UI_PART_COUNT (LRG_UI_PART_HANDLE + 1)

/**
 * LrgThemeColor:
 * @LRG_THEME_COLOR_WINDOW: app / game background behind all UI
 * @LRG_THEME_COLOR_PANEL: panels and cards
 * @LRG_THEME_COLOR_SURFACE: raised surfaces inside panels
 * @LRG_THEME_COLOR_BORDER: hairline borders and separators
 * @LRG_THEME_COLOR_TEXT: primary text
 * @LRG_THEME_COLOR_TEXT_MUTED: secondary text, placeholders
 * @LRG_THEME_COLOR_TEXT_ON_ACCENT: text drawn on top of the accent colour
 * @LRG_THEME_COLOR_ACCENT: brand / primary action colour
 * @LRG_THEME_COLOR_ACCENT_HOVER: accent under the pointer
 * @LRG_THEME_COLOR_ACCENT_PRESSED: accent while pressed
 * @LRG_THEME_COLOR_CONTROL: button and control body
 * @LRG_THEME_COLOR_CONTROL_HOVER: control body under the pointer
 * @LRG_THEME_COLOR_CONTROL_PRESSED: control body while pressed
 * @LRG_THEME_COLOR_INPUT: text-entry background
 * @LRG_THEME_COLOR_FOCUS: focus ring
 * @LRG_THEME_COLOR_SELECTION: selected rows and text selection
 * @LRG_THEME_COLOR_TRACK: slider / progress track
 * @LRG_THEME_COLOR_HANDLE: slider thumb, switch knob
 * @LRG_THEME_COLOR_POPUP: popup and menu surface
 * @LRG_THEME_COLOR_TOOLTIP: tooltip surface
 * @LRG_THEME_COLOR_SHADOW: drop-shadow colour (alpha sets strength)
 * @LRG_THEME_COLOR_VEIL: modal backdrop dimming
 * @LRG_THEME_COLOR_SUCCESS: positive status
 * @LRG_THEME_COLOR_WARNING: warning status
 * @LRG_THEME_COLOR_DANGER: destructive / error status
 * @LRG_THEME_COLOR_LINK: hyperlinks
 * @LRG_THEME_COLOR_DISABLED: disabled foreground
 *
 * A colour role in an #LrgTheme. Widgets ask for roles instead of hard-coding colours.
 */
typedef enum
{
    LRG_THEME_COLOR_WINDOW,
    LRG_THEME_COLOR_PANEL,
    LRG_THEME_COLOR_SURFACE,
    LRG_THEME_COLOR_BORDER,
    LRG_THEME_COLOR_TEXT,
    LRG_THEME_COLOR_TEXT_MUTED,
    LRG_THEME_COLOR_TEXT_ON_ACCENT,
    LRG_THEME_COLOR_ACCENT,
    LRG_THEME_COLOR_ACCENT_HOVER,
    LRG_THEME_COLOR_ACCENT_PRESSED,
    LRG_THEME_COLOR_CONTROL,
    LRG_THEME_COLOR_CONTROL_HOVER,
    LRG_THEME_COLOR_CONTROL_PRESSED,
    LRG_THEME_COLOR_INPUT,
    LRG_THEME_COLOR_FOCUS,
    LRG_THEME_COLOR_SELECTION,
    LRG_THEME_COLOR_TRACK,
    LRG_THEME_COLOR_HANDLE,
    LRG_THEME_COLOR_POPUP,
    LRG_THEME_COLOR_TOOLTIP,
    LRG_THEME_COLOR_SHADOW,
    LRG_THEME_COLOR_VEIL,
    LRG_THEME_COLOR_SUCCESS,
    LRG_THEME_COLOR_WARNING,
    LRG_THEME_COLOR_DANGER,
    LRG_THEME_COLOR_LINK,
    LRG_THEME_COLOR_DISABLED
} LrgThemeColor;

LRG_AVAILABLE_IN_ALL
GType lrg_theme_color_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_THEME_COLOR (lrg_theme_color_get_type ())

/**
 * LRG_THEME_COLOR_COUNT:
 *
 * Number of #LrgThemeColor values.
 */
#define LRG_THEME_COLOR_COUNT (LRG_THEME_COLOR_DISABLED + 1)

/**
 * LrgThemeMetric:
 * @LRG_THEME_METRIC_FONT_SIZE: body text size
 * @LRG_THEME_METRIC_FONT_SIZE_SMALL: captions
 * @LRG_THEME_METRIC_FONT_SIZE_LARGE: headings
 * @LRG_THEME_METRIC_FONT_SIZE_TITLE: titles
 * @LRG_THEME_METRIC_CORNER_RADIUS: control corner radius
 * @LRG_THEME_METRIC_BORDER_WIDTH: border thickness
 * @LRG_THEME_METRIC_CONTROL_HEIGHT: default height of buttons, entries, combos
 * @LRG_THEME_METRIC_PADDING_X: horizontal padding inside controls
 * @LRG_THEME_METRIC_PADDING_Y: vertical padding inside controls
 * @LRG_THEME_METRIC_SPACING: gap between siblings
 * @LRG_THEME_METRIC_ROW_HEIGHT: list row height
 * @LRG_THEME_METRIC_POPUP_RADIUS: corner radius of popups, dialogs, toasts
 * @LRG_THEME_METRIC_SHADOW_BLUR: default elevation blur
 * @LRG_THEME_METRIC_SHADOW_OFFSET_Y: default elevation vertical offset
 * @LRG_THEME_METRIC_FOCUS_RING_WIDTH: focus ring thickness
 * @LRG_THEME_METRIC_SCROLLBAR_SIZE: scrollbar thickness
 * @LRG_THEME_METRIC_CHECK_SIZE: check box / radio size
 * @LRG_THEME_METRIC_HANDLE_SIZE: slider thumb diameter
 *
 * A size in an #LrgTheme, in canvas units.
 */
typedef enum
{
    LRG_THEME_METRIC_FONT_SIZE,
    LRG_THEME_METRIC_FONT_SIZE_SMALL,
    LRG_THEME_METRIC_FONT_SIZE_LARGE,
    LRG_THEME_METRIC_FONT_SIZE_TITLE,
    LRG_THEME_METRIC_CORNER_RADIUS,
    LRG_THEME_METRIC_BORDER_WIDTH,
    LRG_THEME_METRIC_CONTROL_HEIGHT,
    LRG_THEME_METRIC_PADDING_X,
    LRG_THEME_METRIC_PADDING_Y,
    LRG_THEME_METRIC_SPACING,
    LRG_THEME_METRIC_ROW_HEIGHT,
    LRG_THEME_METRIC_POPUP_RADIUS,
    LRG_THEME_METRIC_SHADOW_BLUR,
    LRG_THEME_METRIC_SHADOW_OFFSET_Y,
    LRG_THEME_METRIC_FOCUS_RING_WIDTH,
    LRG_THEME_METRIC_SCROLLBAR_SIZE,
    LRG_THEME_METRIC_CHECK_SIZE,
    LRG_THEME_METRIC_HANDLE_SIZE
} LrgThemeMetric;

LRG_AVAILABLE_IN_ALL
GType lrg_theme_metric_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_THEME_METRIC (lrg_theme_metric_get_type ())

/**
 * LRG_THEME_METRIC_COUNT:
 *
 * Number of #LrgThemeMetric values.
 */
#define LRG_THEME_METRIC_COUNT (LRG_THEME_METRIC_HANDLE_SIZE + 1)

/**
 * LrgPaintGradientKind:
 * @LRG_PAINT_GRADIENT_NONE: solid colour
 * @LRG_PAINT_GRADIENT_LINEAR: linear gradient along an angle
 * @LRG_PAINT_GRADIENT_RADIAL: radial gradient from a centre point
 *
 * Gradient type for an #LrgPaintGradient.
 */
typedef enum
{
    LRG_PAINT_GRADIENT_NONE,
    LRG_PAINT_GRADIENT_LINEAR,
    LRG_PAINT_GRADIENT_RADIAL
} LrgPaintGradientKind;

LRG_AVAILABLE_IN_ALL
GType lrg_paint_gradient_kind_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_PAINT_GRADIENT_KIND (lrg_paint_gradient_kind_get_type ())

/**
 * LrgPopupPlacement:
 * @LRG_POPUP_PLACEMENT_BELOW: under the anchor, left edges aligned
 * @LRG_POPUP_PLACEMENT_ABOVE: over the anchor
 * @LRG_POPUP_PLACEMENT_RIGHT: to the right of the anchor
 * @LRG_POPUP_PLACEMENT_LEFT: to the left of the anchor
 * @LRG_POPUP_PLACEMENT_CENTER: centred on the canvas (dialogs)
 * @LRG_POPUP_PLACEMENT_AT_POINTER: at the pointer position (context menus)
 *
 * Where a popup opens relative to its anchor. Placements flip to the opposite side when they would leave the canvas.
 */
typedef enum
{
    LRG_POPUP_PLACEMENT_BELOW,
    LRG_POPUP_PLACEMENT_ABOVE,
    LRG_POPUP_PLACEMENT_RIGHT,
    LRG_POPUP_PLACEMENT_LEFT,
    LRG_POPUP_PLACEMENT_CENTER,
    LRG_POPUP_PLACEMENT_AT_POINTER
} LrgPopupPlacement;

LRG_AVAILABLE_IN_ALL
GType lrg_popup_placement_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_POPUP_PLACEMENT (lrg_popup_placement_get_type ())

/**
 * LrgToastMode:
 * @LRG_TOAST_MODE_REPLACE: a new toast replaces the visible one
 * @LRG_TOAST_MODE_SEQUENCE: toasts are shown one after another
 * @LRG_TOAST_MODE_STACK: toasts stack up to a maximum count
 *
 * How an #LrgToastQueue shows several messages.
 */
typedef enum
{
    LRG_TOAST_MODE_REPLACE,
    LRG_TOAST_MODE_SEQUENCE,
    LRG_TOAST_MODE_STACK
} LrgToastMode;

LRG_AVAILABLE_IN_ALL
GType lrg_toast_mode_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_TOAST_MODE (lrg_toast_mode_get_type ())

/**
 * LrgCheckboxStyle:
 * @LRG_CHECKBOX_STYLE_CHECK: square box with a check mark
 * @LRG_CHECKBOX_STYLE_RADIO: round box with a dot
 * @LRG_CHECKBOX_STYLE_SWITCH: sliding switch with a knob
 *
 * Visual style of an #LrgCheckbox.
 */
typedef enum
{
    LRG_CHECKBOX_STYLE_CHECK,
    LRG_CHECKBOX_STYLE_RADIO,
    LRG_CHECKBOX_STYLE_SWITCH
} LrgCheckboxStyle;

LRG_AVAILABLE_IN_ALL
GType lrg_checkbox_style_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_CHECKBOX_STYLE (lrg_checkbox_style_get_type ())

/**
 * LrgSelectionMode:
 * @LRG_SELECTION_MODE_NONE: no selection
 * @LRG_SELECTION_MODE_SINGLE: at most one item
 * @LRG_SELECTION_MODE_MULTIPLE: any number of items (Ctrl / Shift click)
 *
 * How many items of an #LrgListView can be selected.
 */
typedef enum
{
    LRG_SELECTION_MODE_NONE,
    LRG_SELECTION_MODE_SINGLE,
    LRG_SELECTION_MODE_MULTIPLE
} LrgSelectionMode;

LRG_AVAILABLE_IN_ALL
GType lrg_selection_mode_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_SELECTION_MODE (lrg_selection_mode_get_type ())

/**
 * LrgPaintPrim:
 * @LRG_PAINT_PRIM_RECT: rounded rectangle with optional border and gradient
 * @LRG_PAINT_PRIM_SHADOW: soft blurred rounded rectangle
 * @LRG_PAINT_PRIM_LINE: line segment with round caps
 * @LRG_PAINT_PRIM_IMAGE: textured rounded rectangle (images and glyphs)
 * @LRG_PAINT_PRIM_TRIANGLE: filled triangle (arrows, chevrons, carets)
 * @LRG_PAINT_PRIM_BLUR: rounded rectangle showing the blurred backdrop
 * @LRG_PAINT_PRIM_GLASS: rounded glass slab over the backdrop (frost,
 *   refraction, rim light)
 * @LRG_PAINT_PRIM_EFFECT: rounded rectangle filled by an animated effect
 * @LRG_PAINT_PRIM_CURVE: cubic Bezier stroke with gradient, glow and pulses
 * @LRG_PAINT_PRIM_GLYPH: one glyph of an SDF font atlas, with optional
 *   outline, glow and softness
 *
 * Shape drawn by one #LrgPaintInstance.
 */
typedef enum
{
    LRG_PAINT_PRIM_RECT,
    LRG_PAINT_PRIM_SHADOW,
    LRG_PAINT_PRIM_LINE,
    LRG_PAINT_PRIM_IMAGE,
    LRG_PAINT_PRIM_TRIANGLE,
    LRG_PAINT_PRIM_BLUR,
    LRG_PAINT_PRIM_GLASS,
    LRG_PAINT_PRIM_EFFECT,
    LRG_PAINT_PRIM_CURVE,
    LRG_PAINT_PRIM_GLYPH
} LrgPaintPrim;

LRG_AVAILABLE_IN_ALL
GType lrg_paint_prim_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_PAINT_PRIM (lrg_paint_prim_get_type ())

/**
 * LrgPaintCommandKind:
 * @LRG_PAINT_COMMAND_INSTANCES: a batch of instances drawn in one call
 * @LRG_PAINT_COMMAND_CALLBACK: a user callback drawing with raw graylib
 * @LRG_PAINT_COMMAND_BACKDROP: a batch of instances that starts with
 *   blur or glass instances; the renderer captures and blurs what was
 *   drawn so far before issuing it
 *
 * Kind of entry in an #LrgPaintList command stream.
 */
typedef enum
{
    LRG_PAINT_COMMAND_INSTANCES,
    LRG_PAINT_COMMAND_CALLBACK,
    LRG_PAINT_COMMAND_BACKDROP
} LrgPaintCommandKind;

LRG_AVAILABLE_IN_ALL
GType lrg_paint_command_kind_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_PAINT_COMMAND_KIND (lrg_paint_command_kind_get_type ())

/**
 * LrgPaintMaterial:
 * @LRG_PAINT_MATERIAL_NONE: plain fill (background or gradient)
 * @LRG_PAINT_MATERIAL_BLUR: the backdrop, blurred, under the glass tint
 * @LRG_PAINT_MATERIAL_GLASS: clear glass: light frost, refraction at the
 *   rim and a specular rim light
 * @LRG_PAINT_MATERIAL_FROSTED: glass with full frost
 * @LRG_PAINT_MATERIAL_TINTED: frosted glass tinted by the look's
 *   background colour
 *
 * Surface material of a widget part (#LrgPartLook). Every material but
 * %LRG_PAINT_MATERIAL_NONE samples what was drawn behind the part.
 */
typedef enum
{
    LRG_PAINT_MATERIAL_NONE,
    LRG_PAINT_MATERIAL_BLUR,
    LRG_PAINT_MATERIAL_GLASS,
    LRG_PAINT_MATERIAL_FROSTED,
    LRG_PAINT_MATERIAL_TINTED
} LrgPaintMaterial;

LRG_AVAILABLE_IN_ALL
GType lrg_paint_material_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_PAINT_MATERIAL (lrg_paint_material_get_type ())

/**
 * LrgIcon:
 * @LRG_ICON_NONE: no icon (draws nothing)
 * @LRG_ICON_CHECK: check mark
 * @LRG_ICON_CROSS: diagonal cross
 * @LRG_ICON_CHEVRON_UP: chevron pointing up
 * @LRG_ICON_CHEVRON_DOWN: chevron pointing down
 * @LRG_ICON_CHEVRON_LEFT: chevron pointing left
 * @LRG_ICON_CHEVRON_RIGHT: chevron pointing right
 * @LRG_ICON_PLUS: plus sign
 * @LRG_ICON_MINUS: minus sign
 * @LRG_ICON_SEARCH: magnifying glass
 * @LRG_ICON_MENU: three horizontal bars (hamburger)
 * @LRG_ICON_GEAR: cog wheel
 * @LRG_ICON_STAR: filled star
 * @LRG_ICON_STAR_HALF: star, left half filled
 * @LRG_ICON_STAR_OUTLINE: star outline
 * @LRG_ICON_HEART: filled heart
 * @LRG_ICON_PLAY: play triangle
 * @LRG_ICON_PAUSE: two pause bars
 * @LRG_ICON_STOP: stop square
 * @LRG_ICON_INFO: "i" in a circle
 * @LRG_ICON_WARNING: "!" in a triangle
 * @LRG_ICON_CLOSE: cross in a circle
 * @LRG_ICON_ARROW_LEFT: arrow pointing left
 * @LRG_ICON_ARROW_RIGHT: arrow pointing right
 * @LRG_ICON_FOLDER: folder
 * @LRG_ICON_FILE: document with a folded corner
 * @LRG_ICON_EYE: eye
 * @LRG_ICON_LOCK: padlock
 * @LRG_ICON_HOME: house
 * @LRG_ICON_TRASH: bin
 * @LRG_ICON_EDIT: pencil
 * @LRG_ICON_REFRESH: circular arrow
 * @LRG_ICON_DOWNLOAD: arrow down onto a tray
 * @LRG_ICON_UPLOAD: arrow up from a tray
 * @LRG_ICON_CALENDAR: calendar page
 * @LRG_ICON_CLOCK: clock face
 * @LRG_ICON_USER: head and shoulders
 *
 * Built-in vector icons drawn by lrg_paint_list_icon() from SDF shapes
 * (no textures). The nick of each value ("check", "chevron-up" ...) is
 * its name for lrg_paint_icon_from_name().
 */
typedef enum
{
    LRG_ICON_NONE,
    LRG_ICON_CHECK,
    LRG_ICON_CROSS,
    LRG_ICON_CHEVRON_UP,
    LRG_ICON_CHEVRON_DOWN,
    LRG_ICON_CHEVRON_LEFT,
    LRG_ICON_CHEVRON_RIGHT,
    LRG_ICON_PLUS,
    LRG_ICON_MINUS,
    LRG_ICON_SEARCH,
    LRG_ICON_MENU,
    LRG_ICON_GEAR,
    LRG_ICON_STAR,
    LRG_ICON_STAR_HALF,
    LRG_ICON_STAR_OUTLINE,
    LRG_ICON_HEART,
    LRG_ICON_PLAY,
    LRG_ICON_PAUSE,
    LRG_ICON_STOP,
    LRG_ICON_INFO,
    LRG_ICON_WARNING,
    LRG_ICON_CLOSE,
    LRG_ICON_ARROW_LEFT,
    LRG_ICON_ARROW_RIGHT,
    LRG_ICON_FOLDER,
    LRG_ICON_FILE,
    LRG_ICON_EYE,
    LRG_ICON_LOCK,
    LRG_ICON_HOME,
    LRG_ICON_TRASH,
    LRG_ICON_EDIT,
    LRG_ICON_REFRESH,
    LRG_ICON_DOWNLOAD,
    LRG_ICON_UPLOAD,
    LRG_ICON_CALENDAR,
    LRG_ICON_CLOCK,
    LRG_ICON_USER
} LrgIcon;

LRG_AVAILABLE_IN_ALL
GType lrg_icon_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_ICON (lrg_icon_get_type ())

/**
 * LrgWidgetDirection:
 * @LRG_WIDGET_DIRECTION_INHERIT: use the parent's direction (the
 *   canvas default at the root)
 * @LRG_WIDGET_DIRECTION_LTR: lay out left to right
 * @LRG_WIDGET_DIRECTION_RTL: lay out right to left: containers mirror
 *   their children horizontally and START/END alignment swap sides
 *
 * Layout direction of a widget subtree (see
 * lrg_widget_get_effective_direction()). Distinct from
 * #LrgTextDirection, which is about shaping text runs.
 */
typedef enum
{
    LRG_WIDGET_DIRECTION_INHERIT,
    LRG_WIDGET_DIRECTION_LTR,
    LRG_WIDGET_DIRECTION_RTL
} LrgWidgetDirection;

LRG_AVAILABLE_IN_ALL
GType lrg_widget_direction_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_WIDGET_DIRECTION (lrg_widget_direction_get_type ())

/* ==========================================================================
 * GLSL dialects (graphics/lrg-glsl.h)
 * ========================================================================== */

/**
 * LrgGlslDialect:
 * @LRG_GLSL_DIALECT_AUTO: the build's own dialect (GLSL ES 3.00 on
 *   Android, GLSL 3.30 elsewhere); only meaningful as an argument to
 *   lrg_glsl_set_dialect()
 * @LRG_GLSL_DIALECT_GLSL_330: desktop OpenGL 3.3, `#version 330`
 * @LRG_GLSL_DIALECT_GLSL_ES_300: OpenGL ES 3, `#version 300 es` plus
 *   default precisions
 *
 * The GLSL dialect lrg_glsl_prepare_source() writes shaders in.
 */
typedef enum
{
    LRG_GLSL_DIALECT_AUTO,
    LRG_GLSL_DIALECT_GLSL_330,
    LRG_GLSL_DIALECT_GLSL_ES_300
} LrgGlslDialect;

LRG_AVAILABLE_IN_ALL
GType lrg_glsl_dialect_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_GLSL_DIALECT (lrg_glsl_dialect_get_type ())

/* ==========================================================================
 * Compressed textures (graphics/lrg-texture-codec.h, lrg-gpu-caps.h,
 * lrg-texture-upload.h)
 * ========================================================================== */

/**
 * LRG_TEXTURE_ERROR:
 *
 * Error domain of the texture codecs and upload helpers.
 */
#define LRG_TEXTURE_ERROR (lrg_texture_error_quark ())

LRG_AVAILABLE_IN_ALL
GQuark lrg_texture_error_quark (void);

/**
 * LrgTextureError:
 * @LRG_TEXTURE_ERROR_INVALID: an impossible size, mip count or argument
 * @LRG_TEXTURE_ERROR_TRUNCATED: the data ends before the chain it claims
 * @LRG_TEXTURE_ERROR_UNSUPPORTED: a format the CPU codecs do not handle,
 *   or a compressed format the GPU lacks and nothing can decode
 * @LRG_TEXTURE_ERROR_UPLOAD: no window, an unreadable file, or GL
 *   refused the texture
 *
 * Error codes in the %LRG_TEXTURE_ERROR domain.
 */
typedef enum
{
    LRG_TEXTURE_ERROR_INVALID,
    LRG_TEXTURE_ERROR_TRUNCATED,
    LRG_TEXTURE_ERROR_UNSUPPORTED,
    LRG_TEXTURE_ERROR_UPLOAD
} LrgTextureError;

LRG_AVAILABLE_IN_ALL
GType lrg_texture_error_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_TEXTURE_ERROR (lrg_texture_error_get_type ())

/**
 * LrgTextureCompression:
 * @LRG_TEXTURE_COMPRESSION_S3TC: S3TC / DXT1, DXT3, DXT5 (BC1 .. BC3)
 * @LRG_TEXTURE_COMPRESSION_ETC2: ETC2 RGB and EAC RGBA
 * @LRG_TEXTURE_COMPRESSION_ASTC: ASTC LDR (4x4, 8x8)
 *
 * A family of compressed texture formats a GPU supports as a whole
 * (lrg_gpu_caps_has_texture_compression()).
 */
typedef enum
{
    LRG_TEXTURE_COMPRESSION_S3TC,
    LRG_TEXTURE_COMPRESSION_ETC2,
    LRG_TEXTURE_COMPRESSION_ASTC
} LrgTextureCompression;

LRG_AVAILABLE_IN_ALL
GType lrg_texture_compression_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_TEXTURE_COMPRESSION (lrg_texture_compression_get_type ())

/**
 * LrgGpuCapOverride:
 * @LRG_GPU_CAP_OVERRIDE_AUTO: ask the GL context
 * @LRG_GPU_CAP_OVERRIDE_SUPPORTED: answer "supported"
 * @LRG_GPU_CAP_OVERRIDE_UNSUPPORTED: answer "not supported"
 *
 * A forced capability answer (lrg_gpu_caps_set_override()).
 */
typedef enum
{
    LRG_GPU_CAP_OVERRIDE_AUTO,
    LRG_GPU_CAP_OVERRIDE_SUPPORTED,
    LRG_GPU_CAP_OVERRIDE_UNSUPPORTED
} LrgGpuCapOverride;

LRG_AVAILABLE_IN_ALL
GType lrg_gpu_cap_override_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_GPU_CAP_OVERRIDE (lrg_gpu_cap_override_get_type ())

/**
 * LrgTextureFallbackFormat:
 * @LRG_TEXTURE_FALLBACK_DEFAULT: the process default
 *   (lrg_texture_get_default_fallback())
 * @LRG_TEXTURE_FALLBACK_RGBA8: 8 bits per channel, exact
 * @LRG_TEXTURE_FALLBACK_RGB565: 16-bit 5:6:5, no alpha
 * @LRG_TEXTURE_FALLBACK_RGBA4444: 16-bit 4:4:4:4
 * @LRG_TEXTURE_FALLBACK_RGBA5551: 16-bit 5:5:5:1, 1-bit alpha
 *
 * What a compressed texture the GPU cannot sample is decoded to before
 * the upload (lrg-texture-upload.h).
 */
typedef enum
{
    LRG_TEXTURE_FALLBACK_DEFAULT,
    LRG_TEXTURE_FALLBACK_RGBA8,
    LRG_TEXTURE_FALLBACK_RGB565,
    LRG_TEXTURE_FALLBACK_RGBA4444,
    LRG_TEXTURE_FALLBACK_RGBA5551
} LrgTextureFallbackFormat;

LRG_AVAILABLE_IN_ALL
GType lrg_texture_fallback_format_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_TEXTURE_FALLBACK_FORMAT (lrg_texture_fallback_format_get_type ())

/**
 * LrgResampleFilter:
 * @LRG_RESAMPLE_FILTER_BOX: Box filter: the plain average of each
 *   factor x factor block.  Sharpest footprint, no ringing, slight
 *   aliasing of fine periodic detail.
 * @LRG_RESAMPLE_FILTER_MITCHELL: Mitchell-Netravali cubic (B = C = 1/3),
 *   two output pixels of support: soft, almost no ringing; a good default
 *   for photographic content.
 * @LRG_RESAMPLE_FILTER_LANCZOS3: Lanczos windowed sinc with three lobes:
 *   the sharpest result for line art and text.  Its negative lobes ring
 *   near hard edges; lrg_image_downsample() clamps the overshoot.
 *
 * The reconstruction filter lrg_image_downsample() and
 * lrg_image_canvas_resolve() shrink an image with.  All filters run in
 * linear light on premultiplied alpha.
 *
 * Since: 0.14
 */
typedef enum
{
    LRG_RESAMPLE_FILTER_BOX,
    LRG_RESAMPLE_FILTER_MITCHELL,
    LRG_RESAMPLE_FILTER_LANCZOS3
} LrgResampleFilter;

LRG_AVAILABLE_IN_ALL
GType lrg_resample_filter_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_RESAMPLE_FILTER (lrg_resample_filter_get_type ())

/**
 * LrgFrameSide:
 * @LRG_FRAME_SIDE_ABOVE: above the other box (its bottom edge @gap above
 *   the other's top edge)
 * @LRG_FRAME_SIDE_BELOW: below the other box
 * @LRG_FRAME_SIDE_LEFT: left of the other box
 * @LRG_FRAME_SIDE_RIGHT: right of the other box
 *
 * Which side of another box lrg_frame_layout_add_box_relative() puts a
 * box on (#LrgFrameLayout).
 *
 * Since: 0.14
 */
typedef enum
{
    LRG_FRAME_SIDE_ABOVE,
    LRG_FRAME_SIDE_BELOW,
    LRG_FRAME_SIDE_LEFT,
    LRG_FRAME_SIDE_RIGHT
} LrgFrameSide;

LRG_AVAILABLE_IN_ALL
GType lrg_frame_side_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_FRAME_SIDE (lrg_frame_side_get_type ())

/**
 * LrgFrameAlign:
 * @LRG_FRAME_ALIGN_START: the left edges (above or below) or the top edges
 *   (left or right) line up
 * @LRG_FRAME_ALIGN_CENTER: the centres line up
 * @LRG_FRAME_ALIGN_END: the right edges (above or below) or the bottom
 *   edges (left or right) line up
 *
 * How a box placed beside another lines up with it along the shared side
 * (lrg_frame_layout_add_box_relative()).
 *
 * Since: 0.14
 */
typedef enum
{
    LRG_FRAME_ALIGN_START,
    LRG_FRAME_ALIGN_CENTER,
    LRG_FRAME_ALIGN_END
} LrgFrameAlign;

LRG_AVAILABLE_IN_ALL
GType lrg_frame_align_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_FRAME_ALIGN (lrg_frame_align_get_type ())

/**
 * LrgViseme:
 * @LRG_VISEME_REST: mouth closed and relaxed (silence)
 * @LRG_VISEME_A: open mouth, jaw down ("father", "cat")
 * @LRG_VISEME_E: mid-open, lips spread ("bed", "say")
 * @LRG_VISEME_I: narrow opening, lips spread wide ("see", "sit")
 * @LRG_VISEME_O: rounded open lips ("go", "law")
 * @LRG_VISEME_U: small rounded, pushed-forward lips ("boot", "book")
 * @LRG_VISEME_MBP: lips pressed together (m, b, p)
 * @LRG_VISEME_FV: lower lip under the upper teeth (f, v)
 * @LRG_VISEME_L: open with the tongue tip up behind the teeth (l, th)
 * @LRG_VISEME_WQ: small tight round pucker (w, "queen")
 * @LRG_VISEME_CDGKNRSTYZ: teeth nearly closed, lips relaxed (most
 *   consonants: c, d, g, k, n, r, s, t, y, z, ch, sh)
 *
 * The mouth shapes of the standard shape sheet (lrg-shape-sheet.h).
 * lrg_viseme_get_shape_name() gives the blend-shape name each one drives.
 *
 * Since: 0.14
 */
typedef enum
{
    LRG_VISEME_REST,
    LRG_VISEME_A,
    LRG_VISEME_E,
    LRG_VISEME_I,
    LRG_VISEME_O,
    LRG_VISEME_U,
    LRG_VISEME_MBP,
    LRG_VISEME_FV,
    LRG_VISEME_L,
    LRG_VISEME_WQ,
    LRG_VISEME_CDGKNRSTYZ
} LrgViseme;

LRG_AVAILABLE_IN_ALL
GType lrg_viseme_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_VISEME (lrg_viseme_get_type ())

/**
 * LrgShapeCategory:
 * @LRG_SHAPE_CATEGORY_MOUTH: the visemes (#LrgViseme)
 * @LRG_SHAPE_CATEGORY_EYES: blinks, squint, wide and gaze
 * @LRG_SHAPE_CATEGORY_BROWS: eyebrow poses
 * @LRG_SHAPE_CATEGORY_MOOD: whole-face expressions
 * @LRG_SHAPE_CATEGORY_BODY: squash, stretch and breathing
 *
 * The groups of the standard shape sheet (lrg_shape_sheet_list()).
 *
 * Since: 0.14
 */
typedef enum
{
    LRG_SHAPE_CATEGORY_MOUTH,
    LRG_SHAPE_CATEGORY_EYES,
    LRG_SHAPE_CATEGORY_BROWS,
    LRG_SHAPE_CATEGORY_MOOD,
    LRG_SHAPE_CATEGORY_BODY
} LrgShapeCategory;

LRG_AVAILABLE_IN_ALL
GType lrg_shape_category_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_SHAPE_CATEGORY (lrg_shape_category_get_type ())

/**
 * LrgLipSyncError:
 * @LRG_LIP_SYNC_ERROR_PARSE: the text is not valid YAML or CSV, or a
 *   value has the wrong type
 * @LRG_LIP_SYNC_ERROR_INVALID: the data is well formed but wrong: a
 *   missing or unknown key, a negative time, an end before its start
 * @LRG_LIP_SYNC_ERROR_IO: a file could not be read
 *
 * Errors of #LrgLipSync loaders (domain %LRG_LIP_SYNC_ERROR).
 *
 * Since: 0.14
 */
typedef enum
{
    LRG_LIP_SYNC_ERROR_PARSE,
    LRG_LIP_SYNC_ERROR_INVALID,
    LRG_LIP_SYNC_ERROR_IO
} LrgLipSyncError;

LRG_AVAILABLE_IN_ALL
GType lrg_lip_sync_error_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_LIP_SYNC_ERROR (lrg_lip_sync_error_get_type ())

G_END_DECLS



